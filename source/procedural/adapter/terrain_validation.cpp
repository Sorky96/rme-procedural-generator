// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/main.h"
#include "procedural/adapter/terrain_validation.h"
#include "procedural/adapter/ground_resolver.h"

#include "app/managers/version_manager.h"
#include "map/map.h"

#include <wx/thread.h>
#include <chrono>
#include <coroutine>
#include <string_view>

namespace rme::procedural {
namespace {

constexpr size_t cancelInterval = 4096;

bool sameConfig(const GenerationConfig& a, const GenerationConfig& b) noexcept { return a == b; }

std::unexpected<PreparedValidationError> fail(PreparedValidationError error) noexcept {
	return std::unexpected(error);
}

// Everything before the source-map and preview scans: thread, client, assets, request, shape, masks and provenance.
// currentAssets is the catalog fingerprint when the caller already computed it; otherwise it is computed here.
std::expected<void, PreparedValidationError> checkPreparedRequest(
    const PreparedTerrain& prepared, const GenerationConfig& currentConfig, const GroundProfile& currentProfile,
    std::span<const uint8_t> currentMask, const std::stop_token& stop, std::optional<uint64_t> currentAssets = std::nullopt
)
{
    if (!wxIsMainThread()) {
        return fail(PreparedValidationError::WrongThread);
    }
    if (stop.stop_requested()) {
        return fail(PreparedValidationError::Cancelled);
    }
    if (!g_version.IsVersionLoaded() || !g_version.getLoadedVersion()) {
        return fail(PreparedValidationError::NoClient);
    }

    const auto& snapshot = prepared.snapshot;
    const auto& input = snapshot.input;
    const auto& plan = prepared.plan;

    // Loaded client and asset epoch (allocation-free view, no string copy).
    const uint64_t assetRevision = g_version.GetAssetRevision();
    if (input.assetRevision != assetRevision || plan.assetRevision != assetRevision
        || std::string_view(plan.client) != g_version.GetCurrentVersionIDView()) {
        return fail(PreparedValidationError::StaleAssets);
    }
    // Compare current catalog values before any source access can follow cached
    // definition links. A missing owner or changed covered value invalidates it.
    const auto assets = currentAssets ? std::expected<bool, AssetFingerprintError>(prepared.preview.matchesAssets(*currentAssets))
                                      : prepared.preview.matchesAssets(stop);
    if (!assets) {
        return fail(
            assets.error() == AssetFingerprintError::Cancelled ? PreparedValidationError::Cancelled : PreparedValidationError::StaleAssets
        );
    }
    if (!*assets) {
        return fail(PreparedValidationError::StaleAssets);
    }

    // Request: explicit config fields and exact profile names against both captured copies.
    // Preparation derives rock passability from the client (iteration 44); derive it the same way here.
    const auto expected = withRockPassability(currentConfig, currentProfile);
    if (!sameConfig(expected, input.config) || !sameConfig(expected, plan.config) || !(currentProfile == plan.profile)) {
        return fail(PreparedValidationError::StaleRequest);
    }

    // Captured shape: plan items, captured mask and protection all cover the same rectangle.
    const auto& region = input.config.region;
    const uint64_t cells = plan.items.size();
    if (uint64_t(region.width) * region.height != cells || input.mask.size() != cells || input.protection.size() != cells) {
        return fail(PreparedValidationError::InvalidPrepared);
    }

    // Captured data must still pass the same geometry/mask validation preparation used.
    if (const auto captured = validateGeneration(input.config, input.extent, {cells, UINT64_MAX}, input.mask, input.protection, stop);
        !captured) {
        return fail(
            captured.error() == GenerationError::Cancelled ? PreparedValidationError::Cancelled : PreparedValidationError::InvalidPrepared
        );
    }

    // The current request against the same extent and the captured (already valid) protection; the
    // config equals the captured one, so only the current mask can fail here. Empty = all ones.
    if (!currentMask.empty() && currentMask.size() != cells) {
        return fail(PreparedValidationError::StaleRequest);
    }
    if (const auto current = validateGeneration(currentConfig, input.extent, {cells, UINT64_MAX}, currentMask, input.protection, stop);
        !current) {
        return fail(
            current.error() == GenerationError::Cancelled ? PreparedValidationError::Cancelled : PreparedValidationError::StaleRequest
        );
    }

    // The request mask must equal the captured mask, including protection-excluded bits.
    for (size_t i = 0; i < input.mask.size(); ++i) {
        if (i % cancelInterval == 0 && stop.stop_requested()) {
            return fail(PreparedValidationError::Cancelled);
        }
        const uint8_t requested = currentMask.empty() ? uint8_t(1) : currentMask[i];
        if (input.mask[i] != requested) {
            return fail(PreparedValidationError::StaleRequest);
        }
    }

    // Provenance: snapshot and plan are the ones this preview was built from.
    if (stop.stop_requested()) {
        return fail(PreparedValidationError::Cancelled);
    }
    if (!prepared.preview.matchesSource(snapshot, plan)) {
        return fail(PreparedValidationError::InvalidPrepared);
    }
    return {};
}

// The shape of the upper floors before they are validated, or the absence of plateau ramps without them.
std::expected<void, PreparedValidationError> checkPlateau(const PreparedTerrain& prepared, const GenerationConfig& currentConfig)
{
    const auto& plan = prepared.plan;
    if (plan.plateauFloor.empty()) {
        uint32_t levels = 0;
        for (auto* p = prepared.plateau.get(); p; p = p->plateau.get()) {
            if (++levels > currentConfig.surface.plateauLevels || levels > 3) {
                return fail(PreparedValidationError::InvalidPrepared);
            }
        }
    }
    if (!prepared.plateau) {
        return plan.plateauRamps.empty() ? std::expected<void, PreparedValidationError> {} : fail(PreparedValidationError::InvalidPrepared);
    }
    if (currentConfig.region.z - 1 < 0 || prepared.plateau->cave || prepared.plateau->plan.plateauFloor.empty()) {
        return fail(PreparedValidationError::InvalidPrepared);
    }
    return {};
}

// The shape of the cave floor before it is validated, or the absence of entrances without it.
std::expected<void, PreparedValidationError> checkCave(const PreparedTerrain& prepared)
{
    if (!prepared.cave) {
        return prepared.plan.entrances.empty() ? std::expected<void, PreparedValidationError> {}
                                               : fail(PreparedValidationError::InvalidPrepared);
    }
    if (prepared.cave->cave || prepared.cave->plan.caveFloor.empty()) {
        return fail(PreparedValidationError::InvalidPrepared);
    }
    return {};
}

} // namespace

uint64_t locationRegistersFingerprint(const Map& map) noexcept
{
    uint64_t hash = 0xcbf29ce484222325ULL;
    const auto add = [&](uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            hash = (hash ^ ((value >> (8 * i)) & 0xff)) * 0x100000001b3ULL;
        }
    };
    const auto addPosition = [&](const Position& position) {
        add((uint64_t(uint32_t(position.x)) << 32) | uint32_t(position.y));
        add(uint64_t(position.z));
    };
    for (const auto& [name, waypoint] : map.waypoints.waypoints) {
        for (const char c : name) {
            add(uint8_t(c));
        }
        addPosition(waypoint->pos);
        const auto* location = map.getTileL(waypoint->pos);
        add(location ? location->getWaypointCount() : 0);
    }
    add(0x1);
    for (const auto& [id, town] : map.towns) {
        add(id);
        addPosition(town->getTemplePosition());
        const auto* location = map.getTileL(town->getTemplePosition());
        add(location ? location->getTownCount() : 0);
    }
    add(0x2);
    for (const auto& [id, house] : map.houses) {
        add(id);
        addPosition(house->getExit());
        const auto* location = map.getTileL(house->getExit());
        const auto* exits = location ? location->getHouseExits() : nullptr;
        add(exits ? exits->size() : 0);
    }
    add(0x3);
    for (const auto& position : map.spawns) {
        addPosition(position);
        const auto* tile = map.getTile(position);
        add(tile && tile->spawn ? uint64_t(uint32_t(tile->spawn->getSize())) : 0);
    }
    return hash;
}

std::expected<void, PreparedValidationError> validatePreparedTerrain(
    const Map& map, const PreparedTerrain& prepared, const GenerationConfig& currentConfig, const GroundProfile& currentProfile,
    std::span<const uint8_t> currentMask, std::stop_token stop
)
{
    if (const auto request = checkPreparedRequest(prepared, currentConfig, currentProfile, currentMask, stop); !request) {
        return request;
    }
    const auto& snapshot = prepared.snapshot;

    // Source map: instance, revision, header and every captured tile/location (does not poll stop).
    if (stop.stop_requested()) {
        return fail(PreparedValidationError::Cancelled);
    }
    if (!snapshotMatchesMap(map, snapshot)) {
        return fail(PreparedValidationError::StaleMap);
    }

    // Preview buffer still holds exactly the payload it was fingerprinted with (does not poll stop).
    if (stop.stop_requested()) {
        return fail(PreparedValidationError::Cancelled);
    }
    const auto fingerprint = prepared.preview.currentFingerprint();
    if (!fingerprint || *fingerprint != prepared.preview.getFingerprint()) {
        return fail(PreparedValidationError::InvalidPrepared);
    }

    if (const auto plateau = checkPlateau(prepared, currentConfig); !plateau) {
        return plateau;
    }
    if (prepared.plateau) {
        auto upperConfig = currentConfig;
        --upperConfig.region.z;
        const auto upper = validatePreparedTerrain(map, *prepared.plateau, upperConfig, currentProfile, currentMask, stop);
        if (!upper) {
            return upper;
        }
    }
    if (const auto cave = checkCave(prepared); !cave) {
        return cave;
    }
    if (prepared.cave) {
        auto lowerConfig = currentConfig;
        ++lowerConfig.region.z;
        const auto lower = validatePreparedTerrain(map, *prepared.cave, lowerConfig, currentProfile, currentMask, stop);
        if (!lower) {
            return lower;
        }
    }
    if (stop.stop_requested()) {
        return fail(PreparedValidationError::Cancelled);
    }
    return {};
}

static PreparedValidationSteps floorSteps(
    const Map& map, const PreparedTerrain& prepared, GenerationConfig currentConfig, const GroundProfile& currentProfile,
    std::span<const uint8_t> currentMask, std::stop_token stop, uint64_t currentAssets
);

PreparedValidationSteps validatePreparedTerrainSteps(
    const Map& map, const PreparedTerrain& prepared, GenerationConfig currentConfig, const GroundProfile& currentProfile,
    std::span<const uint8_t> currentMask, std::stop_token stop
)
{
    if (!wxIsMainThread()) {
        co_return fail(PreparedValidationError::WrongThread);
    }
    if (stop.stop_requested()) {
        co_return fail(PreparedValidationError::Cancelled);
    }
    if (!g_version.IsVersionLoaded() || !g_version.getLoadedVersion()) {
        co_return fail(PreparedValidationError::NoClient);
    }
    const auto catalog = [&]() -> std::expected<uint64_t, PreparedValidationError> {
        const auto assets = fingerprintGenerationAssets(stop);
        if (!assets) {
            return fail(
                assets.error() == AssetFingerprintError::Cancelled ? PreparedValidationError::Cancelled
                                                                   : PreparedValidationError::StaleAssets
            );
        }
        return *assets;
    };
    // The catalog fingerprint costs about 12 ms whatever the area size, so it is a step of its own, shared by every
    // floor, and computed again as the last step: an edit while suspended that leaves the asset epoch unchanged is seen
    // there.
    const auto assets = catalog();
    if (!assets) {
        co_return fail(assets.error());
    }
    const auto& snapshot = prepared.snapshot;
    // After every resume, before any register or row is read: stop, then the map and client stamps, then the registers
    // (rows compared before a suspension are not compared again, and some register edits do not advance the revision).
    const auto resumed = [&](std::optional<uint64_t> locations) -> std::expected<void, PreparedValidationError> {
        if (stop.stop_requested()) {
            return fail(PreparedValidationError::Cancelled);
        }
        if (!snapshotHeaderMatchesMap(map, snapshot, snapshot.input.mapRevision)) {
            return fail(PreparedValidationError::StaleMap);
        }
        if (locations && locationRegistersFingerprint(map) != *locations) {
            return fail(PreparedValidationError::StaleMap);
        }
        return {};
    };
    co_await std::suspend_always {};
    if (const auto stamps = resumed(std::nullopt); !stamps) {
        co_return stamps;
    }
    const auto locations = locationRegistersFingerprint(map);
    auto floors = floorSteps(map, prepared, currentConfig, currentProfile, currentMask, stop, *assets);
    for (auto result = floors.advance();; result = floors.advance()) {
        if (result) {
            if (!*result) {
                co_return *result;
            }
            break;
        }
        co_await std::suspend_always {};
        if (const auto stamps = resumed(locations); !stamps) {
            co_return stamps;
        }
    }
    co_await std::suspend_always {};
    if (const auto stamps = resumed(locations); !stamps) {
        co_return stamps;
    }
    const auto again = catalog();
    if (!again) {
        co_return fail(again.error());
    }
    if (*again != *assets) {
        co_return fail(PreparedValidationError::StaleAssets);
    }
    co_return std::expected<void, PreparedValidationError> {};
}

static PreparedValidationSteps floorSteps(
    const Map& map, const PreparedTerrain& prepared, GenerationConfig currentConfig, const GroundProfile& currentProfile,
    std::span<const uint8_t> currentMask, std::stop_token stop, uint64_t currentAssets
)
{
    using Clock = std::chrono::steady_clock;
    constexpr auto slice = std::chrono::milliseconds(8);
    if (const auto request = checkPreparedRequest(prepared, currentConfig, currentProfile, currentMask, stop, currentAssets); !request) {
        co_return request;
    }
    const auto& snapshot = prepared.snapshot;
    const auto revision = snapshot.input.mapRevision;
    if (!snapshotHeaderMatchesMap(map, snapshot, revision)) {
        co_return fail(PreparedValidationError::StaleMap);
    }
    auto deadline = Clock::now() + slice;

    // Source map, a few rows at a time; the stamps are rechecked after every suspension.
    constexpr uint32_t rowsPerCheck = 16;
    for (uint32_t row = 0; row < snapshot.context.height; row += rowsPerCheck) {
        if (Clock::now() >= deadline) {
            co_await std::suspend_always {};
            deadline = Clock::now() + slice;
            if (stop.stop_requested()) {
                co_return fail(PreparedValidationError::Cancelled);
            }
            if (!snapshotHeaderMatchesMap(map, snapshot, revision)) {
                co_return fail(PreparedValidationError::StaleMap);
            }
        }
        if (!snapshotRowsMatchMap(map, snapshot, row, rowsPerCheck)) {
            co_return fail(PreparedValidationError::StaleMap);
        }
    }

    // Preview buffer against its fingerprint; continueFingerprint() rechecks the client revision itself.
    auto scan = prepared.preview.beginFingerprint();
    if (!scan) {
        co_return fail(PreparedValidationError::InvalidPrepared);
    }
    while (scan->next < prepared.preview.getChanges().size()) {
        if (Clock::now() >= deadline) {
            co_await std::suspend_always {};
            deadline = Clock::now() + slice;
            if (stop.stop_requested()) {
                co_return fail(PreparedValidationError::Cancelled);
            }
            if (!snapshotHeaderMatchesMap(map, snapshot, revision)) {
                co_return fail(PreparedValidationError::StaleMap);
            }
        }
        if (!prepared.preview.continueFingerprint(*scan, 1024)) {
            co_return fail(PreparedValidationError::InvalidPrepared);
        }
    }
    if (scan->hash != prepared.preview.getFingerprint()) {
        co_return fail(PreparedValidationError::InvalidPrepared);
    }

    // Upper and lower floors, each as nested steps.
    const auto floor = [&](const PreparedTerrain& level, GenerationConfig config) {
        return floorSteps(map, level, config, currentProfile, currentMask, stop, currentAssets);
    };
    if (const auto plateau = checkPlateau(prepared, currentConfig); !plateau) {
        co_return plateau;
    }
    if (prepared.plateau) {
        auto upperConfig = currentConfig;
        --upperConfig.region.z;
        auto upper = floor(*prepared.plateau, upperConfig);
        for (auto result = upper.advance();; result = upper.advance()) {
            if (result) {
                if (!*result) {
                    co_return *result;
                }
                break;
            }
            co_await std::suspend_always {};
        }
    }
    if (const auto cave = checkCave(prepared); !cave) {
        co_return cave;
    }
    if (prepared.cave) {
        auto lowerConfig = currentConfig;
        ++lowerConfig.region.z;
        auto lower = floor(*prepared.cave, lowerConfig);
        for (auto result = lower.advance();; result = lower.advance()) {
            if (result) {
                if (!*result) {
                    co_return *result;
                }
                break;
            }
            co_await std::suspend_always {};
        }
    }
    if (stop.stop_requested()) {
        co_return fail(PreparedValidationError::Cancelled);
    }
    // Nothing changed since the first stamp check: the map revision and client revision are still the captured ones.
    if (!snapshotHeaderMatchesMap(map, snapshot, revision)) {
        co_return fail(PreparedValidationError::StaleMap);
    }
    co_return std::expected<void, PreparedValidationError> {};
}

} // namespace rme::procedural

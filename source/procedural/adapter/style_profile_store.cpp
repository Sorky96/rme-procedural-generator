// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/main.h"
#include "procedural/adapter/style_profile_store.h"

#include "app/client_version.h"
#include "app/managers/version_manager.h"
#include "brushes/brush.h"
#include "rendering/core/graphics.h"
#include "util/file_system.h"
#include "item_definitions/core/item_definition_store.h"
#include "procedural/core/reference_header.h"

#include <fstream>
#include <vector>

namespace rme::procedural {
namespace {

std::filesystem::path toPath(const wxString& text) { return std::filesystem::path(std::wstring(text.wc_str())); }

ProfileAssetLookup loadedAssets()
{
    return {
        g_graphics.getItemSpriteMaxID(),
        [](uint16_t id) -> std::optional<uint32_t> {
            const auto item = g_item_definitions.get(id);
            if (!item || item.isMetaItem()) {
                return std::nullopt;
            }
            return item.clientId();
        },
        [](std::string_view name) { return g_brushes.getBrush(name) != nullptr; }
    };
}

std::optional<std::string> sha256OfFile(const std::filesystem::path& file) {
	std::ifstream in(file, std::ios::binary);
	if (!in) return std::nullopt;
	Sha256 hash;
	std::vector<char> buffer(1u << 20);
	while (in) {
		in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
		const auto got = static_cast<size_t>(in.gcount());
		if (got) hash.update(std::as_bytes(std::span<const char>(buffer.data(), got)));
	}
	if (!in.eof()) return std::nullopt;
	return Sha256::hex(hash.finish());
}

} // namespace

std::optional<ClientAssetIds> loadedClientAssetIds() {
	if (!g_version.IsVersionLoaded()) return std::nullopt;
	const ClientVersion* version = g_version.getLoadedVersion();
	if (!version) return std::nullopt;
	const wxString modular = g_version.GetModularDataPath();
	if (modular.empty()) return std::nullopt;
	const auto otb = sha256OfFile(toPath(modular + "items.otb"));
	const auto dat = sha256OfFile(toPath(version->getMetadataPath().GetFullPath()));
	if (!otb || !dat) return std::nullopt;
	return ClientAssetIds { std::string(g_version.GetCurrentVersionIDView()), *otb, *dat };
}

std::filesystem::path styleProfileDirectory() {
	return toPath(FileSystem::GetLocalDataDirectory()) / "procedural" / "styles";
}

void offerStyleHistory(ProfileOffer& offer, const StyleHistory& history, const ClientAssetIds& ids) {
	for (auto& p : offer.offered) p.baseId = styleIdentity(p.profile);
    const auto assets = loadedAssets();
    for (const auto& v : history.versions) {
        if (checkProfile(v.profile, ids.client, ids.otbSha256, ids.datSha256, 7) != ProfileCompatibility::Compatible) {
            continue;
        }
        const auto name = "Local " + v.id.substr(0, 8) + (v.parent.empty() ? " (base)" : " <- " + v.parent.substr(0, 8));
        if (auto problem = profileAssetProblem(v.profile, assets)) {
            offer.problems.push_back(name + ": " + *problem);
            ++offer.notUsable;
            continue;
        }
        offer.offered.push_back({name, v.profile, v.id, v.base, v.adjustment});
    }
}

StyleProfileFolder scanStyleProfiles(const std::filesystem::path& folder, const ClientAssetIds& ids, size_t maxFiles, size_t maxFileBytes) {
    return scanStyleProfiles(folder, ids.client, ids.otbSha256, ids.datSha256, loadedAssets(), maxFiles, maxFileBytes);
}

} // namespace rme::procedural

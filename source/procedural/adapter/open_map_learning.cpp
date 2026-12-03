// SPDX-License-Identifier: GPL-3.0-or-later
#include "procedural/adapter/open_map_learning.h"
#include "app/main.h"
#include "brushes/carpet/carpet_brush.h"
#include "brushes/doodad/doodad_brush.h"
#include "brushes/ground/ground_brush.h"
#include "brushes/wall/wall_brush.h"
#include "game/item.h"
#include "map/map.h"
#include "map/tile.h"
#include <wx/thread.h>
#include <algorithm>
#include <array>
#include <string_view>
#include <typeinfo>
#include <vector>
#include "procedural/adapter/decor_source.h"
#include "procedural/adapter/surface_resolver.h"
#include "procedural/core/doodad_class.h"
namespace rme::procedural {
namespace {
// A piece of a wall laid without a wall brush, by its client name.
bool namedAsWall(std::string_view name) {
    return std::ranges::any_of(std::array<std::string_view, 4> {"wall", "pillar", "column", "railing"},
        [&](std::string_view word) { return name.find(word) != std::string_view::npos; });
}
// What one walks against: Blocking for an unpassable item, FloorChange for stairs, ladders, ramps and holes.
uint32_t walkTraits(const Item& item) {
    if (!item.typeExists() || item.isInvalidOTBMItem()) return 0;
    const auto definition = item.getDefinition();
    uint32_t traits = item.isBlocking() ? bit(Trait::Blocking) : 0;
    for (const auto flag : {ItemFlag::FloorChange, ItemFlag::FloorChangeDown, ItemFlag::FloorChangeNorth, ItemFlag::FloorChangeSouth,
        ItemFlag::FloorChangeEast, ItemFlag::FloorChangeWest}) {
        if (definition.hasFlag(flag)) { traits |= bit(Trait::FloorChange); break; }
    }
    return traits;
}
} // namespace
std::expected<void, std::string> readLearningRow(const Map& source, SemanticMap& destination, SampleCounts& counts, int row) try {
    auto& [doodads, items, overlays, walls, placed, carpets, grounds, groundDecor, decoratedCells, decorNames, walkwayKeys, walkwayItems, exemplar, exemplarGrounds, exemplarLabels]
        = counts;
    if (!wxIsMainThread() || destination.floors().size() != 1) return std::unexpected("Invalid map read context.");
    const auto b = destination.floors().front().bounds;
    if (b.z < 0 || b.z > 7 || b.width > 512 || b.height > 512 || row < 0 || row >= b.height
        || b.x0 < 0 || b.y0 < 0 || b.x0 + b.width > source.getWidth() || b.y0 + b.height > source.getHeight())
        return std::unexpected("Rectangle must be inside the map, up to 512 x 512, floor 0-7.");
    grounds.resize(size_t(b.width) * size_t(b.height), 0);
    walkwayItems.resize(grounds.size());
    exemplar.width = uint16_t(b.width);
    exemplar.height = uint16_t(b.height);
    exemplar.cells.resize(grounds.size());
    for (int x = b.x0; x < b.x0 + b.width; ++x) {
        const auto* tile = source.getTile(x, b.y0 + row, b.z);
        if (!tile || tile->empty()) continue;
        const uint32_t cell = uint32_t(row) * uint32_t(b.width) + uint32_t(x - b.x0);
        uint16_t key = noGroundKey;
        uint32_t traits = 0;
        if (tile->hasOptionalBorder()) traits |= bit(Trait::OptionalBorder);
        if (tile->ground) {
            traits |= bit(Trait::HasGround) | walkTraits(*tile->ground);
            if (!tile->ground->typeExists() || tile->ground->isInvalidOTBMItem()) {
                traits |= bit(Trait::Unknown);
            } else {
                grounds[cell] = tile->ground->getID();
                // A ground with no ground brush is keyed by its item name, as reference import does, so it can be
                // mapped (e.g. a plain "grass" item placed without the brush) instead of counting as no ground. One the
                // client does not let creatures walk on is marked, so the mapping can tell bog water from land.
                const auto* brush = tile->ground->getGroundBrush();
                const auto name = brush
                    ? brush->getName()
                    : "item " + std::string(tile->ground->getDefinition().name()) + (tile->ground->isBlocking() ? " (unpassable)" : "");
                auto interned = destination.internGroundKey(name);
                if (!interned) {
                    return std::unexpected("Too many ground names.");
                }
                key = *interned;
                if (!tile->isHouseTile() && exampleItemPlaceable(*tile->ground, true)) {
                    const auto id = uint16_t(tile->ground->getID());
                    const auto [ground, newGround] = exemplarGrounds.try_emplace({key, brush ? uint16_t(0) : id});
                    if (newGround) {
                        if (exemplar.grounds.size() == maxExemplarEntries) {
                            return std::unexpected("Too many exemplar grounds.");
                        }
                        exemplar.grounds.push_back(
                            {brush ? name : "item " + std::string(tile->ground->getDefinition().name()), id, brush != nullptr}
                        );
                        ground->second = uint16_t(exemplar.grounds.size());
                    }
                    ExemplarStack stack {};
                    size_t n = 0;
                    for (const auto& item : tile->items) {
                        if (!exampleItemPlaceable(*item, false)) {
                            continue;
                        }
                        if (n == stack.size()) {
                            return std::unexpected("An exemplar tile exceeds the 16-item stack limit.");
                        }
                        stack[n++] = item->getID();
                    }
                    const auto [label, newLabel] = exemplarLabels.try_emplace({ground->second, stack});
                    if (newLabel) {
                        if (exemplar.labels.size() == maxExemplarEntries) {
                            return std::unexpected("Too many exemplar labels.");
                        }
                        exemplar.labels.push_back({ground->second, stack});
                        label->second = uint16_t(exemplar.labels.size());
                    }
                    exemplar.cells[cell] = label->second;
                }
                if (!brush && !name.ends_with(" (unpassable)")) {
                    const auto [entry, added] = walkwayKeys.try_emplace(key, false);
                    if (added && name.size() > 5) {
                        entry->second = resolveBridgeBrush(std::string_view(name).substr(5)).has_value();
                    }
                }
            }
        }
        std::vector<std::string> tileOverlays;
        std::vector<const std::string*> tileDecor;
        // The whole stack, for the walls and the structures: kept when it holds no door, no vegetation and only plain items
        // (a container, teleport, depot or podium carries state the generator does not place).
        PlacedStack stack {cell};
        bool blocking = false, door = false, natural = false, special = false;
        const auto walkway = walkwayKeys.find(key);
        stack.plainWall = true;
        for (const auto& item : tile->items) {
            if (!item->typeExists() || item->isInvalidOTBMItem()) continue;
            traits |= walkTraits(*item);
            if (walkway != walkwayKeys.end() && walkway->second && (!item->getAttributesView() || item->getAttributesView()->empty())
                && groundDecorItemPlaceable(item->getID())) {
                walkwayItems[cell] = item->getID();
            }
            // A wall piece one can walk through (spider webs are a wall brush) is decoration, learned as an overlay.
            if (item->isDoor()) { traits |= bit(Trait::Door); door = true; continue; }
            if (item->isWall() && item->isBlocking()) {
                traits |= bit(Trait::Wall);
                const auto* wall = item->getWallBrush();
                if (wall) ++walls[{key, wall->getName()}];
                stack.items.push_back(item->getID());
                stack.plainWall = stack.plainWall && wall;
                blocking = true;
                continue;
            }
            if (item->isCarpet()) {
                if (const auto* carpet = item->getCarpetBrush()) ++carpets[{key, carpet->getName()}];
                continue;
            }
            if (item->isTable() || item->isBorder()) continue;
            special = special || typeid(*item) != typeid(Item);
            stack.items.push_back(item->getID());
            stack.plainWall = false;
            blocking = blocking || item->isBlocking();
            const auto* doodad = item->getDoodadBrush();
            auto& seen = items[item->getID()];
            if (!seen.count++) { seen.name = item->getName(); if (doodad) seen.brush = doodad->getName(); }
            stack.wallLike = stack.wallLike || (item->isBlocking() && namedAsWall(seen.name));
            // The item's own client name decides its kind when it says one; otherwise the brush that placed it does
            // ("frog leaf" of "swamp plants" is a bush). Vegetation keeps the brush as its source when the brush is of
            // the same kind, for its variants; anything else is learned as that one item.
            DecorKind kind = classifyDoodadBrush(seen.name);
            if (kind == DecorKind::None && doodad) kind = classifyDoodadBrush(doodad->getName());
            if (key != noGroundKey && !stack.wallLike && (!item->getAttributesView() || item->getAttributesView()->empty())) {
                const auto [cached, added] = decorNames.try_emplace(item->getID());
                if (added && groundDecorItemPlaceable(item->getID())) {
                    cached->second = rawDecorName(item->getID(), kind);
                    if (const auto* brush = doodad ? doodad->as<DoodadBrush>() : nullptr; brush && !brush->hasCompositeObjects(0)) {
                        const auto brushName = doodad->getName();
                        if (checkGroundDecorBrush(brushName)) {
                            cached->second = brushName;
                        }
                    }
                }
                if (!cached->second.empty()) {
                    tileDecor.push_back(&cached->second);
                }
            }
            natural = natural || kind != DecorKind::None;
            const bool brushSource = doodad && kind != DecorKind::None && classifyDoodadBrush(doodad->getName()) == kind;
            auto name = brushSource ? std::string(doodad->getName()) : rawDecorName(item->getID(), kind);
            // Only plain items one can walk through make overlays (see decorItemPlaceable, decorItemPassable).
            if (kind == DecorKind::None) {
                if (typeid(*item) != typeid(Item)) continue;
                if (!item->isBlocking()) tileOverlays.push_back(std::move(name));
                continue;
            }
            traits |= decorTraitBit(kind);
            ++doodads[{key, std::move(name)}];
        }
        stack.blocking = blocking;
        if (!tileDecor.empty() && !stack.wallLike && !(traits & (bit(Trait::Door) | bit(Trait::Wall) | bit(Trait::FloorChange)))) {
            decoratedCells.resize(destination.groundKeys().size());
            ++decoratedCells[key];
            const auto nameOf = [](const std::string* name) -> const std::string& { return *name; };
            std::ranges::sort(tileDecor, {}, nameOf);
            const auto repeated = std::ranges::unique(tileDecor, {}, nameOf);
            for (const auto* name : std::ranges::subrange(tileDecor.begin(), repeated.begin())) {
                ++groundDecor[{key, *name}];
            }
        }
        if (!stack.items.empty() && !door && !natural && !special) placed.push_back(std::move(stack));
        // Items under something blocking belong to that structure, not to the open land.
        if (blocking) tileOverlays.clear();
        for (auto& name : tileOverlays) {
            auto& counts = overlays[{key, std::move(name)}];
            ++((traits & bit(Trait::TreeDoodad)) ? counts.first : counts.second);
        }
        if (!destination.set(x, b.y0 + row, b.z, key, traits)) return std::unexpected("Invalid sample cell.");
    }
    decoratedCells.resize(destination.groundKeys().size());
    return {};
} catch (const std::bad_alloc&) { return std::unexpected("Not enough memory to read the sample."); }

std::optional<Exemplar> learningExemplar(const SampleCounts& counts, const SemanticMap& sample, std::span<const KeyMapEntry> mapping)
{
    if (!validExemplar(counts.exemplar)) {
        return std::nullopt;
    }
    auto exemplar = counts.exemplar;
    for (const auto& [key, index] : counts.exemplarGrounds) {
        const auto mapped = std::ranges::find(mapping, sample.groundKeys()[key.first], &KeyMapEntry::key);
        if (mapped != mapping.end() && size_t(mapped->kind) < naturalKindCount) {
            exemplar.grounds[index - 1].naturalClass = uint8_t(mapped->kind);
        }
    }
    return exemplar;
}
}

// SPDX-License-Identifier: GPL-3.0-or-later
#include "procedural/adapter/open_map_learning.h"
#include "app/main.h"
#include "brushes/carpet/carpet_brush.h"
#include "brushes/doodad/doodad_brush.h"
#include "brushes/ground/ground_border_calculator.h"
#include "brushes/ground/ground_brush.h"
#include "brushes/wall/wall_brush.h"
#include "game/item.h"
#include "map/map.h"
#include "map/tile.h"
#include "rendering/core/game_sprite.h"
#include <wx/thread.h>
#include <algorithm>
#include <array>
#include <numeric>
#include <set>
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

bool learnFootprints(Exemplar& sample)
{
    const uint32_t width = sample.width, height = sample.height;
    std::vector<uint32_t> parents(sample.cells.size());
    std::iota(parents.begin(), parents.end(), 0);
    std::vector<uint8_t> member(parents.size());
    const auto root = [&](uint32_t i) {
        while (parents[i] != i) {
            i = parents[i] = parents[parents[i]];
        }
        return i;
    };
    const auto join = [&](uint32_t a, uint32_t b) {
        member[a] = member[b] = 1;
        const auto first = root(a), second = root(b);
        parents[std::max(first, second)] = std::min(first, second);
    };
    const auto labelOf = [&](uint32_t i) -> const ExemplarLabel& { return sample.labels[sample.cells[i] - 1]; };
    const auto groundOf = [&](uint32_t i) -> const ExemplarGround& { return sample.grounds[labelOf(i).ground - 1]; };
    struct CompositeAnchor {
        const CompositeTileList* tiles;
        Position position;
    };
    std::map<uint16_t, std::vector<CompositeAnchor>> composites;
    std::set<const DoodadBrush*> brushes;
    std::set<uint16_t> singleVariants;
    for (const auto& label : sample.labels) {
        for (const auto id : label.items) {
            if (!id) {
                break;
            }
            const auto* brush = g_item_definitions.get(id).editorData().doodad_brush;
            const auto* doodad = brush ? brush->as<DoodadBrush>() : nullptr;
            if (!doodad || !brushes.insert(doodad).second) {
                continue;
            }
            for (int v = 0; v < doodad->getTotalVariants(); ++v) {
                const auto variant = doodad->getVariant(v);
                if (variant.single_item) {
                    singleVariants.insert(variant.single_item->getID());
                }
                const auto* composite = variant.composite;
                if (!composite) {
                    continue;
                }
                for (const auto& [position, items] : *composite) {
                    for (const auto& item : items) {
                        if (composite->size() > 1) {
                            composites[item->getID()].push_back({composite, position});
                        } else {
                            singleVariants.insert(item->getID());
                        }
                    }
                }
            }
        }
    }

    // Undeclared raw scenery pieces share a client name. Restrict this fallback to
    // natural scenery and different IDs, so a grove of identical trees stays separate.
    // Brush border pieces are outlines, not objects: a mountain's whole rim shares one
    // name and would chain into a footprint no synthesis window can hold. The synthesis
    // keeps each manual border stack next to the grounds it was learned beside.
    const auto rawScenery = [](uint16_t id) -> std::string_view {
        const auto definition = g_item_definitions.get(id);
        if (definition.hasFlag(ItemFlag::IsBorder)) {
            return {};
        }
        const auto name = definition.name();
        const auto kind = classifyDoodadBrush(name);
        return kind == DecorKind::Tree || kind == DecorKind::Stone
                || std::ranges::any_of(
                    std::array {"log", "mountain", "rock", "slab", "boulder", "willow", "poplar", "stump"},
                    [&](std::string_view word) { return name.find(word) != std::string_view::npos; }
                )
            ? name
            : std::string_view {};
    };
    std::vector<std::vector<std::pair<uint16_t, std::string_view>>> raw(sample.labels.size());
    for (size_t i = 0; i < sample.labels.size(); ++i) {
        for (const auto id : sample.labels[i].items) {
            if (!id) {
                break;
            }
            if (const auto name = rawScenery(id); !name.empty()) {
                raw[i].emplace_back(id, name);
            }
        }
    }
    const auto mountain = [](const ExemplarGround& ground) { return g_item_definitions.get(ground.item).name().ends_with("mountain"); };
    std::vector<uint16_t> clippedParts(sample.cells.size());
    for (uint32_t i = 0; i < sample.cells.size(); ++i) {
        if (!sample.cells[i]) {
            continue;
        }
        const auto& ground = groundOf(i);
        member[i] |= ground.walkway;
        for (size_t slot = 0; slot < exemplarStackSize; ++slot) {
            const auto id = labelOf(i).items[slot];
            if (!id) {
                break;
            }
            const auto found = composites.find(id);
            if (found == composites.end()) {
                continue;
            }
            bool complete = false;
            for (const auto& [tiles, anchor] : found->second) {
                const int x = int(i % width) - anchor.x, y = int(i / width) - anchor.y;
                const auto matches = [&](const auto& entry) {
                    const auto& [pos, items] = entry;
                    const int nx = x + pos.x, ny = y + pos.y;
                    if (pos.z != anchor.z || nx < 0 || ny < 0 || nx >= int(width) || ny >= int(height)) {
                        return false;
                    }
                    const auto next = uint32_t(ny) * width + nx;
                    return sample.cells[next] && groundOf(next).walkway == ground.walkway
                        && std::ranges::all_of(items, [&](const auto& part) {
                               return std::ranges::find(labelOf(next).items, part->getID()) != labelOf(next).items.end();
                           });
                };
                if (std::ranges::all_of(*tiles, matches)) {
                    complete = true;
                    for (const auto& [pos, items] : *tiles) {
                        join(i, uint32_t(y + pos.y) * width + x + pos.x);
                    }
                }
            }
            if (!complete && !singleVariants.contains(id)) {
                clippedParts[i] |= uint16_t(1u << slot);
            }
        }
        for (const auto [dx, dy] : {std::pair {1, 0}, std::pair {-1, 1}, std::pair {0, 1}, std::pair {1, 1}}) {
            const int nx = int(i % width) + dx, ny = int(i / width) + dy;
            if (nx < 0 || nx >= int(width) || ny >= int(height)) {
                continue;
            }
            const auto next = uint32_t(ny) * width + nx;
            if (!sample.cells[next] || ground.walkway != groundOf(next).walkway) {
                continue;
            }
            if (ground.walkway) {
                if (!dx || !dy) {
                    join(i, next);
                }
                continue;
            }
            const auto& left = raw[sample.cells[i] - 1];
            const auto& right = raw[sample.cells[next] - 1];
            // Mountain ground stays ordinary terrain: a massif outgrows any synthesis window, and the
            // quilting keeps its edges through the learned ground pairs and manual border stacks.
            if (std::ranges::any_of(left, [&](const auto& a) {
                    return std::ranges::any_of(right, [&](const auto& b) { return a.first != b.first && a.second == b.second; });
                })) {
                join(i, next);
            }
        }
    }
    // Small built structures (a stone bridge: its deck and the railings beside it) are placed whole. A cell is built when
    // its ground is no natural class nor walkway, or when it holds a wall-like item; 8-connected built cells form one
    // structure, kept only up to maxStructureCells so a town floor stays ordinary terrain.
    constexpr size_t maxStructureCells = 128;
    const auto built = [&](uint32_t i) {
        if (!sample.cells[i]) {
            return false;
        }
        const auto& ground = groundOf(i);
        if (!ground.walkway && !mountain(ground) && ground.naturalClass == 255) {
            return true;
        }
        return std::ranges::any_of(labelOf(i).items, [](uint16_t id) {
            const auto definition = g_item_definitions.get(id);
            return id && definition.hasFlag(ItemFlag::Unpassable) && namedAsWall(definition.name());
        });
    };
    std::vector<uint32_t> structure(sample.cells.size());
    std::iota(structure.begin(), structure.end(), 0);
    const auto structureRoot = [&](uint32_t i) {
        while (structure[i] != i) {
            i = structure[i] = structure[structure[i]];
        }
        return i;
    };
    const auto joinStructure = [&](uint32_t a, uint32_t b) {
        const auto first = structureRoot(a), second = structureRoot(b);
        structure[std::max(first, second)] = std::min(first, second);
    };
    std::vector<uint8_t> isBuilt(sample.cells.size());
    for (uint32_t i = 0; i < sample.cells.size(); ++i) {
        isBuilt[i] = built(i);
    }
    for (uint32_t i = 0; i < sample.cells.size(); ++i) {
        if (!isBuilt[i]) {
            continue;
        }
        for (const auto [dx, dy] : {std::pair {1, 0}, std::pair {-1, 1}, std::pair {0, 1}, std::pair {1, 1}}) {
            const int nx = int(i % width) + dx, ny = int(i / width) + dy;
            if (nx < 0 || nx >= int(width) || ny >= int(height) || !isBuilt[uint32_t(ny) * width + nx]) {
                continue;
            }
            joinStructure(i, uint32_t(ny) * width + nx);
        }
    }
    std::vector<uint32_t> structureSize(sample.cells.size());
    for (uint32_t i = 0; i < sample.cells.size(); ++i) {
        structureSize[structureRoot(i)] += isBuilt[i];
    }
    for (uint32_t i = 0; i < sample.cells.size(); ++i) {
        const auto top = structureRoot(i);
        if (isBuilt[i] && top != i && structureSize[top] <= maxStructureCells) {
            join(i, top);
        }
    }

    // A multi-tile sprite is anchored at its southeast tile. Learn companion
    // items at fixed offsets within its visual footprint when they recur together.
    // This also covers raw objects whose pieces have different names or brushes.
    std::iota(structure.begin(), structure.end(), 0);
    std::ranges::fill(structureSize, 0);
    struct SpriteFootprint {
        int width = 0, height = 0;
        std::vector<uint32_t> anchors;
    };
    std::map<uint16_t, SpriteFootprint> footprints;
    for (uint32_t i = 0; i < sample.cells.size(); ++i) {
        if (!sample.cells[i] || groundOf(i).walkway) {
            continue;
        }
        for (size_t slot = 0; slot < exemplarStackSize && labelOf(i).items[slot]; ++slot) {
            if (clippedParts[i] & (1u << slot)) {
                continue;
            }
            const auto id = labelOf(i).items[slot];
            const auto [entry, added] = footprints.try_emplace(id);
            auto& shape = entry->second;
            if (added) {
                const auto item = Item::Create(id);
                if (!item->isMoveable() && !item->isBorder()) {
                    if (const auto* sprite = item->getSprite()) {
                        shape.width = sprite->width;
                        shape.height = sprite->height;
                    }
                }
            }
            if (shape.width > 0 && shape.height > 0 && (shape.width > 1 || shape.height > 1) && int(i % width) >= shape.width - 1
                && int(i / width) >= shape.height - 1) {
                shape.anchors.push_back(i);
            }
        }
    }
    for (const auto& [id, shape] : footprints) {
        if (shape.anchors.empty()) {
            continue;
        }
        const auto definition = g_item_definitions.get(id);
        for (int dy = 1 - shape.height; dy <= 0; ++dy) {
            for (int dx = 1 - shape.width; dx <= 0; ++dx) {
                if (!dx && !dy) {
                    continue;
                }
                const auto companion = [&](uint32_t anchor) { return uint32_t(int(anchor) + dy * int(width) + dx); };
                const auto first = companion(shape.anchors.front());
                if (!sample.cells[first] || groundOf(first).walkway) {
                    continue;
                }
                const auto hasPiece = [&](uint32_t anchor, uint16_t piece) {
                    const auto i = companion(anchor);
                    if (!sample.cells[i] || groundOf(i).walkway) {
                        return false;
                    }
                    for (size_t slot = 0; slot < exemplarStackSize && labelOf(i).items[slot]; ++slot) {
                        if (labelOf(i).items[slot] == piece && !(clippedParts[i] & (1u << slot))) {
                            return true;
                        }
                    }
                    return false;
                };
                for (const auto piece : labelOf(first).items) {
                    if (!piece) {
                        break;
                    }
                    if (piece == id) {
                        continue;
                    }
                    if (shape.anchors.size() == 1) {
                        // A single instance needs stronger evidence: two adjacent,
                        // fixed blocking pieces within the visible shape of the anchor.
                        const auto part = g_item_definitions.get(piece);
                        if (dx < -1 || dy < -1 || !definition.hasFlag(ItemFlag::Unpassable) || !part.hasFlag(ItemFlag::Unpassable)
                            || part.hasFlag(ItemFlag::Moveable)) {
                            continue;
                        }
                    }
                    if (std::ranges::all_of(shape.anchors, [&](uint32_t anchor) { return hasPiece(anchor, piece); })) {
                        for (const auto anchor : shape.anchors) {
                            joinStructure(anchor, companion(anchor));
                        }
                        break;
                    }
                }
            }
        }
    }
    // Repeated scenery across a whole area can also have stable offsets. Keep
    // only bounded components so those patterns can still be quilted as terrain.
    for (uint32_t i = 0; i < sample.cells.size(); ++i) {
        ++structureSize[structureRoot(i)];
    }
    for (uint32_t i = 0; i < sample.cells.size(); ++i) {
        const auto top = structureRoot(i);
        if (top != i && structureSize[top] <= maxStructureCells) {
            join(i, top);
        }
    }
    if (std::ranges::any_of(member, [](uint8_t value) { return value != 0; })) {
        sample.groups.resize(sample.cells.size());
        for (uint32_t i = 0; i < sample.cells.size(); ++i) {
            if (member[i]) {
                sample.groups[i] = root(i) + 1;
            }
        }
    }
    // A known composite can extend outside the learning rectangle or onto a tile that
    // cannot be sampled. Drop its unmatched parts while keeping the rest of the stack.
    std::map<std::pair<uint16_t, uint16_t>, uint16_t> filteredLabels;
    for (size_t i = 0; i < sample.cells.size(); ++i) {
        if (!clippedParts[i]) {
            continue;
        }
        const auto [entry, added] = filteredLabels.try_emplace({sample.cells[i], clippedParts[i]});
        if (added) {
            if (sample.labels.size() == maxExemplarEntries) {
                return false;
            }
            const auto& original = labelOf(uint32_t(i));
            ExemplarLabel label {original.ground};
            size_t count = 0;
            for (size_t slot = 0; slot < exemplarStackSize && original.items[slot]; ++slot) {
                if (clippedParts[i] & (1u << slot)) {
                    continue;
                }
                const auto id = original.items[slot];
                const auto item = Item::Create(id);
                label.items[count++] = id;
                label.blocking |= item->isBlocking();
                label.manualBorder |= item->isBorder();
            }
            sample.labels.push_back(label);
            entry->second = uint16_t(sample.labels.size());
        }
        sample.cells[i] = entry->second;
    }
    return true;
}
} // namespace
std::expected<void, std::string> readLearningRow(const Map& source, SemanticMap& destination, SampleCounts& counts, int row) try {
    auto& [doodads, items, overlays, walls, placed, carpets, grounds, groundDecor, decoratedCells, decorNames, walkwayKeys, walkwayItems, exemplar, exemplarGrounds, exemplarLabels, autoBorders, shownBorders]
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
                if (!brush && !name.ends_with(" (unpassable)")) {
                    const auto [entry, added] = walkwayKeys.try_emplace(key, false);
                    if (added && name.size() > 5) {
                        entry->second = resolveBridgeBrush(std::string_view(name).substr(5)).has_value();
                    }
                }
                if (!tile->isHouseTile() && exampleItemPlaceable(*tile->ground, true)) {
                    // A border the brush draws as ground (a shoreline piece) stands for the brush's base ground;
                    // the border pass picks the piece again from the generated neighbourhood.
                    const auto base = brush ? tile->ground->borderBaseGroundId() : uint16_t(0);
                    const auto id = base ? base : uint16_t(tile->ground->getID());
                    const auto [ground, newGround] = exemplarGrounds.try_emplace({key, brush ? uint16_t(0) : id});
                    if (newGround) {
                        if (exemplar.grounds.size() == maxExemplarEntries) {
                            return std::unexpected("Too many exemplar grounds.");
                        }
                        exemplar.grounds.push_back(
                            {brush ? name : "item " + std::string(tile->ground->getDefinition().name()), id, brush != nullptr, 255,
                             walkwayKeys.contains(key) && walkwayKeys.at(key), tile->ground->isBlocking()}
                        );
                        ground->second = uint16_t(exemplar.grounds.size());
                    }
                    std::optional<Tile> automatic;
                    if (x > b.x0 && x + 1 < b.x0 + b.width && row > 0 && row + 1 < b.height) {
                        automatic.emplace(x, b.y0 + row, b.z);
                        automatic->ground = Item::Create(id);
                        GroundBorderCalculator::calculate(&source, &*automatic, true);
                        for (const auto& item : automatic->items) {
                            auto& [shown, missing] = autoBorders[uint16_t(item->getID())];
                            const bool own = tile->ground->getID() == item->getID()
                                || std::ranges::any_of(tile->items, [&](const auto& other) { return other->getID() == item->getID(); });
                            ++(own ? shown : missing);
                        }
                    }
                    // Borders beside a tile without ground edge the drawn area, not the terrain; the output never has such a
                    // neighbour, so they are not learned.
                    bool besideVoid = false;
                    for (int dy = -1; dy <= 1 && !besideVoid; ++dy) {
                        for (int dx = -1; dx <= 1 && !besideVoid; ++dx) {
                            const auto* around = source.getTile(x + dx, b.y0 + row + dy, b.z);
                            besideVoid = (dx || dy) && (!around || !around->ground);
                        }
                    }
                    ExemplarStack stack {};
                    size_t n = 0;
                    bool stackBlocking = false, manualBorder = false;
                    for (const auto& item : tile->items) {
                        if (!exampleItemPlaceable(*item, false) || (besideVoid && item->isBorder())) {
                            continue;
                        }
                        if (item->isBorder() && automatic) {
                            const auto regenerated = std::ranges::find(automatic->items, item->getID(), &Item::getID);
                            if (regenerated != automatic->items.end()) {
                                automatic->items.erase(regenerated);
                                shownBorders.push_back({cell, uint8_t(n), uint16_t(item->getID()), item->isBlocking()});
                                continue;
                            }
                        }
                        if (n == stack.size()) {
                            return std::unexpected("An exemplar tile exceeds the 16-item stack limit.");
                        }
                        stack[n++] = item->getID();
                        stackBlocking |= item->isBlocking();
                        manualBorder |= item->isBorder();
                    }
                    const auto [label, newLabel] = exemplarLabels.try_emplace({ground->second, stack});
                    if (newLabel) {
                        if (exemplar.labels.size() == maxExemplarEntries) {
                            return std::unexpected("Too many exemplar labels.");
                        }
                        exemplar.labels.push_back({ground->second, stack, stackBlocking, manualBorder});
                        label->second = uint16_t(exemplar.labels.size());
                    }
                    exemplar.cells[cell] = label->second;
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
    // An auto-border the sample leaves out at most boundaries (ground laid without its brush, e.g. bog water, or a
    // mountain wall drawn only towards a plateau) is not drawn in the output either.
    for (const auto& [id, seen] : counts.autoBorders) {
        if (seen.second >= 4 && seen.second > seen.first) {
            exemplar.bareBorders.push_back(id);
        }
    }
    // Where the sample does show such a piece, its stack keeps it, so the synthesis places it only in the
    // neighbourhoods the sample shows it in. Pieces of one cell are listed together, in stack order.
    auto labels = counts.exemplarLabels;
    uint32_t previous = 0;
    size_t restored = 0;
    for (const auto& shown : counts.shownBorders) {
        if (!std::ranges::binary_search(exemplar.bareBorders, shown.id)) {
            continue;
        }
        restored = shown.cell == previous ? restored : 0;
        previous = shown.cell;
        auto& cell = exemplar.cells[shown.cell];
        auto label = exemplar.labels[cell - 1];
        const size_t slot = shown.slot + restored;
        if (label.items.back() || slot >= label.items.size()) {
            continue;
        }
        std::shift_right(label.items.begin() + slot, label.items.end(), 1);
        label.items[slot] = shown.id;
        label.blocking = label.blocking || shown.blocking;
        label.manualBorder = true;
        const auto [entry, added] = labels.try_emplace({label.ground, label.items}, uint16_t(exemplar.labels.size() + 1));
        if (added) {
            if (exemplar.labels.size() == maxExemplarEntries) {
                return std::nullopt;
            }
            exemplar.labels.push_back(label);
        }
        cell = entry->second;
        ++restored;
    }
    return learnFootprints(exemplar) && validExemplar(exemplar) ? std::optional(std::move(exemplar)) : std::nullopt;
}
}

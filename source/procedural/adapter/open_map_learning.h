// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "procedural/core/semantic_map.h"
#include "procedural/core/style_learning.h"
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>
class Map;
namespace rme::procedural {
// Stacked items per (ground key of the sample, doodad brush name), summed over the rows read so far.
using DoodadItemCounts = std::map<std::pair<uint16_t, std::string>, uint64_t>;
// Every stacked item of the sample (blocking walls, doors, tables, carpets and borders aside) by server ID: how many,
// its client name and the doodad brush it belongs to (empty when it has none, e.g. placed from the RAW palette).
struct SampleItem { uint64_t count = 0; std::string name, brush; };
using SampleItemCounts = std::map<uint16_t, SampleItem>;
// Overlay items (not a tree, bush or stone) per (ground key, doodad brush name or "raw:item:<id>"): how many stand on a
// tile that also holds a tree, and how many on the other tiles.
using OverlayItemCounts = std::map<std::pair<uint16_t, std::string>, std::pair<uint64_t, uint64_t>>;
// Everything counted while reading a sample; walls are blocking wall pieces per (ground key, wall brush name).
struct SampleCounts {
    DoodadItemCounts doodads;
    SampleItemCounts items;
    OverlayItemCounts overlays;
    DoodadItemCounts walls;
    std::vector<PlacedStack> placed; // stacks of the tiles with items, no door and no vegetation (see PlacedStack)
    DoodadItemCounts carpets;       // carpet pieces per (ground key, carpet brush name)
    std::vector<uint16_t> grounds;  // ground item per cell of the sample rectangle, row-major (0 = none)
    DoodadItemCounts groundDecor;
    std::vector<uint64_t> decoratedCells; // by ground key, once per tile
    std::map<uint16_t, std::string> decorNames; // cached palette eligibility and name by item ID
    std::map<uint16_t, bool> walkwayKeys; // bridge brush eligibility by unbrushed ground key
    std::vector<uint16_t> walkwayItems; // one plain eligible item per walkway tile, last in stack
    Exemplar exemplar;
    std::map<std::pair<uint16_t, uint16_t>, uint16_t> exemplarGrounds;
    std::map<std::pair<uint16_t, ExemplarStack>, uint16_t> exemplarLabels;
    // Per auto-border item: boundary tiles where the sample shows it, and where the ground brushes would draw it but the
    // sample does not.
    std::map<uint16_t, std::pair<uint32_t, uint32_t>> autoBorders;
    // Auto-border pieces the sample shows but leaves out of their exemplar stack, because the border pass draws them
    // again: the cell, the stack slot they would take and the item. A piece the output leaves bare is put back.
    struct ShownBorder {
        uint32_t cell = 0;
        uint8_t slot = 0;
        uint16_t id = 0;
        bool blocking = false;
    };
    std::vector<ShownBorder> shownBorders;
};
// GUI-thread read only. One row (at most 512 cells) per call; never holds tile/brush pointers.
// A tile holding a tree, bush or stone doodad gets the matching decor trait (classifyDoodadBrush); a tile with a
// blocking wall piece gets Trait::Wall, one with a door Trait::Door.
std::expected<void, std::string> readLearningRow(const Map& source, SemanticMap& destination, SampleCounts& counts, int row);
std::optional<Exemplar> learningExemplar(const SampleCounts& counts, const SemanticMap& sample, std::span<const KeyMapEntry> mapping);
}

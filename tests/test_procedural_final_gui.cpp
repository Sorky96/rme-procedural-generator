// SPDX-License-Identifier: GPL-3.0-or-later
// G9 E1-E3: a private application-entry probe that generates a 1000x1000 multi-floor area from the shipped sample
// profile and multi-floor preset, in a new map and inside a copy of an existing map. Each case previews three
// candidates, places the recommended one, undoes and redoes it, saves, reopens the saved file and checks that the
// area survived the round trip, that no existing tile or record changed (E2), and that an independent walker reaches
// every point of interest from one start (E3). The per-floor counts feed the BlackTek loader probe (E4).
#include "app/main.h"
#include "app/managers/version_manager.h"
#include "app/settings.h"
#include "editor/action_queue.h"
#include "editor/editor.h"
#include "editor/persistence/map_load_options.h"
#include "map/tile.h"
#include "map/tile_operations.h"
#include "item_definitions/core/item_definition_store.h"
#include "procedural/adapter/snapshot_equal.h"
#include "procedural/adapter/style_profile_store.h"
#include "procedural_g1_dialog_driver.h"

#include <wx/listctrl.h>
#include <wx/module.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {
    using namespace procedural_gui_probe;
    namespace driver = procedural_g1_dialog_driver;
    namespace fs = std::filesystem;

    constexpr int side = 1000;
    constexpr int candidates = 3;
    constexpr int firstFloor = 0, lastFloor = 15;

    // waitFor allows five minutes; three 1000x1000 multi-floor candidates can take longer.
    template <class Predicate>
    void waitLong(Predicate done, std::chrono::minutes limit)
    {
        const auto deadline = Clock::now() + limit;
        while (!done()) {
            check(Clock::now() < deadline, "GUI operation timed out");
            wxYieldIfNeeded();
            std::this_thread::sleep_for(1ms);
        }
    }

    struct Area {
        int x = 0, y = 0;
        int width = side;
        bool contains(int px, int py) const
        {
            return px >= x && px < x + width && py >= y && py < y + width;
        }
    };

    // Copy the shipped sample profiles and presets where the generator dialog looks for them.
    void installSamples()
    {
        const auto styles = rme::procedural::styleProfileDirectory();
        fs::create_directories(styles / "presets");
        const fs::path samples = "samples";
        for (const auto& entry : fs::directory_iterator(samples)) {
            if (entry.path().extension() == ".profile") {
                fs::copy_file(entry, styles / entry.path().filename(), fs::copy_options::overwrite_existing);
            }
        }
        fs::copy(samples / "presets", styles / "presets", fs::copy_options::overwrite_existing);
    }

    // Spawn payloads live on tiles and are compared there.
    std::vector<std::string> records(const Map& map)
    {
        std::vector<std::string> lines;
        for (const auto& [id, house] : map.houses) {
            const auto exit = house->getExit();
            lines.push_back(
                std::format(
                    "house {} {} town={} rent={} guild={} exit={},{},{} tiles={}", id, house->name, house->townid, house->rent,
                    house->guildhall, exit.x, exit.y, exit.z, house->size()
                )
            );
        }
        for (const auto& [id, town] : map.towns) {
            const auto& temple = town->getTemplePosition();
            lines.push_back(std::format("town {} {} temple={},{},{}", id, town->getName(), temple.x, temple.y, temple.z));
        }
        for (const auto& [key, waypoint] : map.waypoints) {
            lines.push_back(std::format("waypoint {} {},{},{}", waypoint->name, waypoint->pos.x, waypoint->pos.y, waypoint->pos.z));
        }
        for (const auto& zone : map.zones) {
            lines.push_back(std::format("zone {} {}", zone.id, zone.name));
        }
        lines.push_back(std::format("spawns {}", map.spawns.size()));
        std::ranges::sort(lines);
        return lines;
    }

    // Inside an existing map: building storeys need an empty floor above the whole area (an intended refusal), so take
    // the area on a 50-tile grid whose floor 6 is empty and which holds the most existing surface tiles.
    Area existingArea(const Map& map)
    {
        const int width = int(map.getWidth()), height = int(map.getHeight());
        check(width >= side && height >= side, std::format("The map is smaller than the area: {}x{}", width, height));
        // Prefix sums of occupied tiles on floors 6 and 7.
        std::vector<uint32_t> upper(size_t(width + 1) * (height + 1)), surface(upper.size());
        const auto at = [&](int x, int y) { return size_t(y) * (width + 1) + size_t(x); };
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                upper[at(x + 1, y + 1)]
                    = upper[at(x, y + 1)] + upper[at(x + 1, y)] - upper[at(x, y)] + (map.getTile(Position(x, y, 6)) != nullptr);
                surface[at(x + 1, y + 1)]
                    = surface[at(x, y + 1)] + surface[at(x + 1, y)] - surface[at(x, y)] + (map.getTile(Position(x, y, 7)) != nullptr);
            }
        }
        const auto sum = [&](const std::vector<uint32_t>& table, int x, int y) {
            return table[at(x + side, y + side)] - table[at(x, y + side)] - table[at(x + side, y)] + table[at(x, y)];
        };
        std::optional<Area> best;
        uint32_t bestTiles = 0;
        for (int y = 0; y + side <= height; y += 50) {
            for (int x = 0; x + side <= width; x += 50) {
                if (sum(upper, x, y) == 0 && sum(surface, x, y) > bestTiles) {
                    best = Area {x, y};
                    bestTiles = sum(surface, x, y);
                }
            }
        }
        check(best.has_value(), "No 1000x1000 area with existing surface tiles and an empty floor above");
        return *best;
    }

    // E1: preview three candidates of the multi-floor preset, place the recommended one.
    std::vector<Position> generate(Editor& editor, const Area& area, std::ostream& out)
    {
        TerrainGeneratorDialog dialog(g_gui.root);
        std::vector<Position> plannedDoors;
        auto& preset = field<wxChoice>(dialog, "terrain-preset");
        const int index = preset.FindString("multi-floor");
        check(index != wxNOT_FOUND, "The multi-floor sample preset is not offered");
        preset.SetSelection(index);
        command(preset, wxEVT_CHOICE);
        check(
            field<wxChoice>(dialog, "terrain-profile").GetStringSelection() == "sample-temperate",
            "The preset did not select sample-temperate"
        );
        driver::setScope(dialog, false);
        setSpin(dialog, "terrain-x", area.x);
        setSpin(dialog, "terrain-y", area.y);
        setSpin(dialog, "terrain-z", 7);
        driver::setSide(dialog, side);
        driver::setSeed(dialog, "1729");
        setSpin(dialog, "terrain-candidate-count", candidates);
        wxTheApp->CallAfter([&] {
            try {
                wxYieldIfNeeded();
                const auto previewStarted = Clock::now();
                click(dialog, "terrain-preview");
                waitLong([&] { return button(dialog, "terrain-preview").IsEnabled(); }, 30min);
                out << std::format(
                    "TIMING\tpreview_ms={}\n", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - previewStarted).count()
                );
                auto& list = field<wxListCtrl>(dialog, "terrain-candidates");
                const auto status = field<wxWindow>(dialog, "terrain-status").GetLabel().ToStdString();
                check(list.GetItemCount() == candidates, "Gallery did not list three candidates: " + status);
                long recommended = 0;
                while (recommended < list.GetItemCount() && !list.GetItemText(recommended).Contains("Recommended")) {
                    ++recommended;
                }
                check(recommended < list.GetItemCount(), "Gallery has no Recommended candidate: " + status);
                list.SetItemState(recommended, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
                waitLong([&] { return !driver::previewRunning(dialog); }, 10min);
                check(
                    driver::previewReady(dialog),
                    "Recommended candidate is not placeable: " + field<wxWindow>(dialog, "terrain-status").GetLabel().ToStdString()
                );
                out << std::format("CANDIDATES\t{}\tRECOMMENDED\t{}\n", list.GetItemCount(), recommended);
                plannedDoors = TerrainBenchmarkProbe::plannedDoors(dialog);
                click(dialog, "terrain-place");
            } catch (const std::exception& failure) {
                out << "FAILED\t" << failure.what() << '\n';
            }
            if (dialog.IsShown() && dialog.GetReturnCode() != wxID_OK) {
                dialog.EndModal(wxID_CANCEL);
            }
        });
        const auto opened = Clock::now();
        check(dialog.ShowModal() == wxID_OK, "Place did not apply");
        out << std::format(
            "TIMING\tdialog_to_place_ms={}\n", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - opened).count()
        );
        check(editor.actionQueue->getSize() == 1, "Place did not add exactly one Undo step");
        return plannedDoors;
    }

    void report(std::ostream& out, const Map& map, const Area& area)
    {
        for (int z = firstFloor; z <= lastFloor; ++z) {
            uint64_t tiles = 0, ground = 0, items = 0;
            for (int y = area.y; y < area.y + side; ++y) {
                for (int x = area.x; x < area.x + side; ++x) {
                    if (const auto* tile = map.getTile(Position(x, y, z))) {
                        ++tiles;
                        ground += tile->ground != nullptr;
                        items += tile->items.size();
                    }
                }
            }
            if (tiles) {
                out << std::format("FLOOR\t{}\t{}\t{}\t{}\n", z, tiles, ground, items);
            }
        }
    }

    void captureArea(Map& map, const Area& area, BaseMap& snapshot)
    {
        for (const auto& location : map.tiles()) {
            const auto* tile = location.get();
            if (tile && area.contains(tile->getX(), tile->getY())) {
                (void)snapshot.setTile(tile->getPosition(), TileOperations::deepCopy(tile, snapshot));
            }
        }
    }

    void checkArea(Map& map, const Area& area, const BaseMap& snapshot, std::string_view stage, bool persisted = false)
    {
        const auto equal = persisted ? rme::procedural::snapshotTileContentsEqual : rme::procedural::snapshotTilesEqual;
        uint64_t compared = 0;
        for (const auto& location : map.tiles()) {
            const auto* tile = location.get();
            if (!tile || !area.contains(tile->getX(), tile->getY())) {
                continue;
            }
            if (!equal(tile, snapshot.getTile(tile->getPosition()))) {
                throw std::runtime_error(std::format("{} changed tile at {},{},{}", stage, tile->getX(), tile->getY(), tile->getZ()));
            }
            ++compared;
        }
        check(compared == snapshot.size(), std::format("{} lost tiles inside the window", stage));
    }

    void reportCoverage(Map& map, const Area& area, std::ostream& out)
    {
        std::set<uint32_t> houses;
        std::set<uint16_t> zones;
        uint64_t spawns = 0, surface = 0, tiles = 0, towns = 0, waypoints = 0;
        for (const auto& location : map.tiles()) {
            const auto* tile = location.get();
            if (!tile || !area.contains(tile->getX(), tile->getY())) {
                continue;
            }
            ++tiles;
            surface += tile->getZ() == 7;
            if (tile->getHouseID()) {
                houses.insert(tile->getHouseID());
            }
            spawns += tile->spawn != nullptr;
            const auto zoneIds = tile->getZoneIds();
            zones.insert(zoneIds.begin(), zoneIds.end());
        }
        for (const auto& [id, town] : map.towns) {
            const auto& position = town->getTemplePosition();
            towns += area.contains(position.x, position.y);
        }
        for (const auto& [key, waypoint] : map.waypoints) {
            waypoints += area.contains(waypoint->pos.x, waypoint->pos.y);
        }
        out << std::format("EXISTING\ttiles={}\tinside={}\tsurface={}\n", map.getTileCount(), tiles, surface);
        out << std::format(
            "FIXTURE_IN_WINDOW\thouses={}\tspawns={}\tzones={}\ttowns={}\twaypoints={}\n", houses.size(), spawns, zones.size(), towns,
            waypoints
        );
    }

    // E2: every tile of the map before generation is unchanged, and outside the area no tile was added.
    void checkNonDestruction(Map& before, Map& after, const Area& area, std::ostream& out)
    {
        uint64_t compared = 0;
        for (const auto& location : before.tiles()) {
            const auto* tile = location.get();
            if (!tile) {
                continue;
            }
            const auto& position = tile->getPosition();
            check(
                rme::procedural::snapshotTilesEqual(tile, after.getTile(position)),
                std::format("Existing tile changed at {},{},{}", position.x, position.y, position.z)
            );
            ++compared;
        }
        for (const auto& location : after.tiles()) {
            const auto* tile = location.get();
            if (!tile || before.getTile(tile->getPosition())) {
                continue;
            }
            const auto& position = tile->getPosition();
            check(
                area.contains(position.x, position.y),
                std::format("New tile outside the area at {},{},{}", position.x, position.y, position.z)
            );
        }
        const auto kept = records(before);
        check(kept == records(after), "House, town, waypoint, zone or spawn records differ");
        out << std::format("E2_NON_DESTRUCTION_PASS\ttiles={}\trecords={}\n", compared, kept.size());
    }

    // E3 walks the placed coordinates using the client's item flags and BlackTek's floor-change offsets.
    class Walker {
    public:
        Walker(const BaseMap& map, const Area& area) : map_(map), area_(area) { }

        bool walkable(int x, int y, int z) const
        {
            if (!area_.contains(x, y) || z < firstFloor || z > lastFloor) {
                return false;
            }
            const auto* tile = map_.getTile(Position(x, y, z));
            if (!tile || !tile->ground) {
                return false;
            }
            if (tile->ground->getDefinition().hasFlag(ItemFlag::Unpassable)) {
                return false;
            }
            for (const auto& item : tile->items) {
                // Doors open; anything else that blocks closes the tile.
                if (item->getDefinition().hasFlag(ItemFlag::Unpassable) && !item->isDoor()) {
                    return false;
                }
            }
            return true;
        }

        static bool has(const Tile& tile, ItemFlag flag)
        {
            if (tile.ground && tile.ground->getDefinition().hasFlag(flag)) {
                return true;
            }
            for (const auto& item : tile.items) {
                if (item->getDefinition().hasFlag(flag)) {
                    return true;
                }
            }
            return false;
        }

        static constexpr std::array floorFlags {
            ItemFlag::FloorChangeDown, ItemFlag::FloorChangeNorth, ItemFlag::FloorChangeSouth, ItemFlag::FloorChangeEast,
            ItemFlag::FloorChangeWest
        };

        static bool floorChange(const Tile& tile)
        {
            return std::ranges::any_of(floorFlags, [&](ItemFlag flag) { return has(tile, flag); });
        }

        static std::optional<ItemFlag> direction(const Tile& tile)
        {
            std::optional<ItemFlag> result;
            for (const auto flag : floorFlags) {
                if (!has(tile, flag)) {
                    continue;
                }
                if (result) {
                    throw std::runtime_error(
                        std::format("Unsupported combined floor change at {},{},{}", tile.getX(), tile.getY(), tile.getZ())
                    );
                }
                result = flag;
            }
            return result;
        }

        // One resolution step. BlackTek stays on the current tile if the target tile does not exist.
        std::optional<Position> destination(const Position& position) const
        {
            const auto& [x, y, z] = position;
            const auto flag = direction(*map_.getTile(position));
            if (flag == ItemFlag::FloorChangeDown) {
                Position landing(x, y, z + 1);
                if (const auto* below = tileAt(landing)) {
                    const auto offset = direction(*below);
                    if (offset == ItemFlag::FloorChangeNorth) {
                        ++landing.y;
                    } else if (offset == ItemFlag::FloorChangeSouth) {
                        --landing.y;
                    } else if (offset == ItemFlag::FloorChangeEast) {
                        --landing.x;
                    } else if (offset == ItemFlag::FloorChangeWest) {
                        ++landing.x;
                    }
                }
                return landing;
            }
            if (flag == ItemFlag::FloorChangeNorth) {
                return Position(x, y - 1, z - 1);
            }
            if (flag == ItemFlag::FloorChangeSouth) {
                return Position(x, y + 1, z - 1);
            }
            if (flag == ItemFlag::FloorChangeEast) {
                return Position(x + 1, y, z - 1);
            }
            if (flag == ItemFlag::FloorChangeWest) {
                return Position(x - 1, y, z - 1);
            }
            return std::nullopt;
        }

        size_t index(const Position& position) const
        {
            const auto& [x, y, z] = position;
            return (size_t(z) * area_.width + size_t(y - area_.y)) * area_.width + size_t(x - area_.x);
        }

        struct Visit {
            bool point = false;
            bool standing = false;
            bool link = false;
        };

        struct Walk {
            std::vector<Visit> visited;
            uint64_t links = 0, badLandings = 0, cycles = 0;
        };

        Walk walk(Position start, std::ostream& out) const
        {
            Walk result {std::vector<Visit>(size_t(lastFloor + 1) * area_.width * area_.width)};
            std::deque<Position> queue {start};
            result.visited[index(start)] = {.point = true, .standing = true};
            std::vector<Position> chain;
            while (!queue.empty()) {
                const auto at = queue.front();
                queue.pop_front();
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        Position step(at.x + dx, at.y + dy, at.z);
                        if ((!dx && !dy) || !walkable(step.x, step.y, step.z)) {
                            continue;
                        }
                        chain.clear();
                        while (true) {
                            auto& visited = result.visited[index(step)];
                            visited.point = true;
                            if (visited.standing) {
                                break;
                            }
                            const auto landing = destination(step);
                            if (landing && !visited.link) {
                                visited.link = true;
                                ++result.links;
                            }
                            if (!landing || !tileAt(*landing)) {
                                visited.standing = true;
                                queue.push_back(step);
                                break;
                            }
                            if (!walkable(landing->x, landing->y, landing->z)) {
                                ++result.badLandings;
                                out << std::format(
                                    "BAD_LANDING\t{},{},{}\t{},{},{}\n", step.x, step.y, step.z, landing->x, landing->y, landing->z
                                );
                                break;
                            }
                            if (std::ranges::find(chain, step) != chain.end()) {
                                ++result.cycles;
                                out << std::format("LINK_CYCLE\t{},{},{}\n", step.x, step.y, step.z);
                                break;
                            }
                            chain.push_back(step);
                            step = *landing;
                        }
                    }
                }
            }
            return result;
        }

        struct Point {
            Position position;
            std::string_view kind;
        };

        void run(const std::vector<Point>& expected, std::ostream& out) const
        {
            // Start on the walkable surface tile closest to the centre.
            std::optional<Position> start;
            const int cx = area_.x + side / 2, cy = area_.y + side / 2;
            for (int y = area_.y; y < area_.y + side; ++y) {
                for (int x = area_.x; x < area_.x + side; ++x) {
                    if (!walkable(x, y, 7)) {
                        continue;
                    }
                    const auto* tile = map_.getTile(Position(x, y, 7));
                    if (floorChange(*tile)) {
                        continue;
                    }
                    if (!start || std::abs(x - cx) + std::abs(y - cy) < std::abs(start->x - cx) + std::abs(start->y - cy)) {
                        start = Position(x, y, 7);
                    }
                }
            }
            check(start.has_value(), "No walkable surface tile to start from");
            const auto result = walk(*start, out);
            uint64_t reached = 0;
            std::array<uint64_t, lastFloor + 1> perFloor {}, reachedPerFloor {};
            for (const auto& [position, kind] : expected) {
                const auto& [x, y, z] = position;
                ++perFloor[size_t(z)];
                const auto& visited = result.visited[index(position)];
                const auto landing = kind == "floor-change" && visited.link ? destination(position) : std::nullopt;
                if (visited.point && (kind != "floor-change" || (landing && tileAt(*landing)))) {
                    ++reached;
                    ++reachedPerFloor[size_t(z)];
                } else {
                    out << std::format("UNREACHED\t{},{},{}\t{}\n", x, y, z, kind);
                }
            }
            for (int z = firstFloor; z <= lastFloor; ++z) {
                if (perFloor[size_t(z)]) {
                    out << std::format("E3_FLOOR\t{}\t{}\t{}\n", z, reachedPerFloor[size_t(z)], perFloor[size_t(z)]);
                }
            }
            out << std::format(
                "E3_WALK\tstart={},{},{}\tpoints={}\treached={}\tlinks={}\tbadLandings={}\tcycles={}\n", start->x, start->y, start->z,
                expected.size(), reached, result.links, result.badLandings, result.cycles
            );
            for (const int z : {6, 7, 8}) {
                check(perFloor[size_t(z)] > 0, std::format("No generated point of interest on floor {}", z));
            }
            check(result.links > 0, "No floor change was followed");
            check(
                reached == expected.size() && result.badLandings == 0 && result.cycles == 0,
                "The walker did not reach every point of interest"
            );
            out << "E3_WALK_PASS\n";
        }

    private:
        const Tile* tileAt(const Position& position) const
        {
            return position.isValid() ? map_.getTile(position) : nullptr;
        }

        const BaseMap& map_;
        Area area_;
    };

    bool hasDoor(const Tile& tile)
    {
        return std::ranges::any_of(tile.items, [](const auto& item) { return item->isDoor(); });
    }

    std::vector<Walker::Point> placedPoints(BaseMap& placed, const BaseMap& before, const std::vector<Position>& plannedDoors)
    {
        std::vector<Walker::Point> points;
        for (const auto& location : placed.tiles()) {
            const auto* tile = location.get();
            if (!tile || before.getTile(tile->getPosition())) {
                continue;
            }
            if (hasDoor(*tile)) {
                points.push_back({tile->getPosition(), "door"});
            }
            if (Walker::floorChange(*tile)) {
                points.push_back({tile->getPosition(), "floor-change"});
            }
        }
        for (const auto& position : plannedDoors) {
            const auto* tile = placed.getTile(position);
            check(tile != nullptr, "Place omitted a planned entrance");
            if (!hasDoor(*tile)) {
                check(!tile->getWall(), "A planned entrance has neither a door nor a gap");
                points.push_back({position, "gap"});
            }
        }
        return points;
    }

    void checkWalker(std::ostream& out)
    {
        std::ostringstream diagnostics;
        const auto findItem = [](const auto& matches) -> uint16_t {
            for (const auto id : g_item_definitions.allIds()) {
                const auto item = g_item_definitions.get(id);
                if (item && item.clientId() && !item.hasFlag(ItemFlag::Unpassable) && matches(item)) {
                    return id;
                }
            }
            throw std::runtime_error("Missing walker fixture item");
        };
        const auto ground = findItem([](const auto& item) {
            return item.isGroundTile() && std::ranges::none_of(Walker::floorFlags, [&](ItemFlag flag) { return item.hasFlag(flag); });
        });
        const auto linkItem = [&](ItemFlag wanted) {
            return findItem([&](const auto& item) {
                return std::ranges::all_of(Walker::floorFlags, [&](ItemFlag flag) { return item.hasFlag(flag) == (flag == wanted); });
            });
        };
        const auto east = linkItem(ItemFlag::FloorChangeEast), north = linkItem(ItemFlag::FloorChangeNorth);
        const auto down = linkItem(ItemFlag::FloorChangeDown);
        const auto add = [&](BaseMap& map, Position position, uint16_t link = 0) {
            auto* tile = map.getOrCreateTile(position);
            tile->setGround(Item::Create(ground));
            if (link) {
                tile->items.push_back(Item::Create(link));
            }
            return tile;
        };
        const Area area {1, 1, 10};
        const Position start(4, 4, 7), entry(5, 4, 7);
        {
            BaseMap map;
            const Position intermediate(6, 4, 6), terminal(6, 3, 5), sideOfLink(6, 5, 6), sideOfLanding(7, 3, 5);
            add(map, start);
            add(map, entry, east);
            add(map, intermediate, north);
            add(map, sideOfLink);
            add(map, terminal);
            add(map, sideOfLanding);
            const Walker walker(map, area);
            const auto result = walker.walk(start, diagnostics);
            const auto& middle = result.visited[walker.index(intermediate)];
            check(
                middle.point && middle.link && !middle.standing && !result.visited[walker.index(sideOfLink)].point
                    && result.visited[walker.index(terminal)].standing && result.visited[walker.index(sideOfLanding)].point
                    && result.links == 2,
                "Walker exposed intermediate neighbours or missed the terminal landing"
            );
        }
        {
            BaseMap map;
            const Position offset(5, 4, 8), loop(5, 5, 8);
            add(map, start);
            add(map, entry, down);
            auto* below = add(map, offset, north);
            add(map, loop, north);
            const Walker walker(map, area);
            const auto result = walker.walk(start, diagnostics);
            check(
                result.cycles == 1 && result.links == 2 && result.visited[walker.index(loop)].point
                    && !result.visited[walker.index(entry)].standing && !result.visited[walker.index(loop)].standing,
                "Walker did not stop the floor-change cycle"
            );
            below->items.push_back(Item::Create(east));
            bool rejected = false;
            try {
                (void)walker.walk(start, diagnostics);
            } catch (const std::runtime_error& failure) {
                rejected = std::string_view(failure.what()).starts_with("Unsupported combined floor change");
            }
            check(rejected, "Walker accepted combined flags on the lower offset tile");
        }
        {
            BaseMap map;
            const Position sideOfLanding(6, 4, 7), descent(4, 5, 7), lower(4, 5, 8), ramp(4, 4, 8);
            add(map, start);
            add(map, entry, east);
            add(map, sideOfLanding);
            add(map, descent, down);
            add(map, lower);
            add(map, ramp, east);
            const Walker walker(map, area);
            const auto result = walker.walk(start, diagnostics);
            // The missing upper tile makes BlackTek return the link tile itself as the terminal landing.
            // The route through the lower ramp also lands on that tile.
            const auto& reachedBothWays = result.visited[walker.index(entry)];
            check(
                reachedBothWays.point && reachedBothWays.link && reachedBothWays.standing && result.links == 3
                    && result.visited[walker.index(sideOfLanding)].point,
                "Walker did not explore a terminal tile already visited as a link"
            );
        }
        out << "WALKER_CHECKS_PASS\n";
    }

    void runCase(const std::string& name, const std::optional<fs::path>& source, std::ostream& out)
    {
        out << std::format("CASE\t{}\n", name);
        MapLoadOptions options;
        options.selected_client_id = "1098-BlackTek";
        if (source) {
            check(g_gui.LoadMap(FileName(wxString(source->wstring())), options), "Open the map copy");
        } else {
            check(g_gui.NewMap(), "Create a new map");
        }
        auto* editor = g_gui.GetCurrentEditor();
        check(editor != nullptr, "Editor missing");
        Area area {100, 100};
        if (source) {
            area = existingArea(editor->map);
        }
        out << std::format("ORIGIN\t{}\t{}\t{}\t{}\n", area.x, area.y, side, side);
        reportCoverage(editor->map, area, out);
        const auto initialTiles = editor->map.getTileCount();
        BaseMap before, placed;
        captureArea(editor->map, area, before);

        const auto plannedDoors = generate(*editor, area, out);
        const auto placedTiles = editor->map.getTileCount();
        check(placedTiles > initialTiles, "Place wrote nothing");
        captureArea(editor->map, area, placed);
        const auto expected = placedPoints(placed, before, plannedDoors);
        out << std::format("ENTRANCES\tgaps={}\n", std::ranges::count(expected, std::string_view("gap"), &Walker::Point::kind));
        check(editor->actionQueue->undo() && editor->map.getTileCount() == initialTiles, "Undo did not restore the map");
        checkArea(editor->map, area, before, "Undo");
        check(editor->actionQueue->redo() && editor->map.getTileCount() == placedTiles, "Redo did not restore the terrain");
        checkArea(editor->map, area, placed, "Redo");
        out << "E1_UNDO_REDO_PASS\n";
        report(out, editor->map, area);

        fs::create_directory(name);
        const auto saved = fs::absolute(fs::path(name) / "generated.otbm");
        check(g_gui.SaveCurrentMap(FileName(wxString(saved.wstring())), false), "Save the generated map");
        editor->map.clearChanges();
        check(g_gui.CloseAllEditors(), "Close the generated map");
        check(g_gui.LoadMap(FileName(wxString(saved.wstring())), options), "Reopen the generated map");
        auto* reopened = g_gui.GetCurrentEditor();
        check(reopened != nullptr, "Reopened map editor missing");
        check(reopened->map.getTileCount() == placedTiles, "Reopened tile count differs");
        checkArea(reopened->map, area, placed, "Reopen", true);
        out << "E1_ROUNDTRIP_PASS" << '\n';

        if (source) {
            check(g_gui.LoadMap(FileName(wxString(source->wstring())), options), "Reopen the original map copy");
            auto* original = g_gui.GetCurrentEditor();
            check(original && original != reopened, "Original map editor missing");
            checkNonDestruction(original->map, reopened->map, area, out);
            original->map.clearChanges();
        } else {
            Map empty;
            checkNonDestruction(empty, reopened->map, area, out);
        }
        Walker(reopened->map, area).run(expected, out);
        reopened->map.clearChanges();
        check(g_gui.CloseAllEditors(), "Close the maps");
        out << std::format("CASE_PASS\t{}\n", name);
    }

    void run()
    {
        if (!fs::is_regular_file(".g9-final")) {
            std::cerr << "Private final-test marker required\n";
            std::_Exit(9);
        }
        std::ofstream out("final.tsv");
        out << std::unitbuf;
        try {
            wxString error;
            std::vector<std::string> warnings;
            check(g_version.LoadVersion("1098-BlackTek", error, warnings), "Load client: " + error.ToStdString());
            checkWalker(out);
            if (fs::is_regular_file(".g9-walker-only")) {
                out.close();
                std::_Exit(0);
            }
            g_settings.setInteger(Config::UNDO_MEM_SIZE, 8192);
            g_settings.setInteger(Config::UNDO_SIZE, 400);
            installSamples();
            runCase("new", std::nullopt, out);
            runCase("existing", fs::absolute(fs::path("source") / "existing.otbm"), out);
            out << "DONE\n";
            out.close();
            std::_Exit(0);
        } catch (const std::exception& failure) {
            out << "FAILED\t" << failure.what() << '\n';
            out.close();
            std::_Exit(9);
        }
    }

    class FinalModule final : public wxModule {
    public:
        bool OnInit() override
        {
            wxTheApp->Bind(wxEVT_IDLE, &FinalModule::idle, this);
            return true;
        }
        void OnExit() override { }
        void idle(wxIdleEvent& event)
        {
            event.Skip();
            if (dismissStartupWarningsDialog()) {
                return;
            }
            if (!g_gui.root || !wxApp::IsMainLoopRunning() || !g_gui.root->IsEnabled()) {
                return;
            }
            wxTheApp->Unbind(wxEVT_IDLE, &FinalModule::idle, this);
            wxTheApp->CallAfter([] { run(); });
        }

    private:
        wxDECLARE_DYNAMIC_CLASS(FinalModule);
    };
    wxIMPLEMENT_DYNAMIC_CLASS(FinalModule, wxModule);
} // namespace

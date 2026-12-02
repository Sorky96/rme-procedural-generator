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
#include "item_definitions/core/item_definition_store.h"
#include "procedural/adapter/snapshot_equal.h"
#include "procedural/adapter/style_profile_store.h"
#include "procedural_g1_dialog_driver.h"

#include <wx/listctrl.h>
#include <wx/module.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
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
        bool contains(int px, int py) const
        {
            return px >= x && px < x + side && py >= y && py < y + side;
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

    // House, town and waypoint records field by field, and the spawn count (spawns live on tiles, compared there).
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
        lines.push_back(std::format("spawns {}", map.spawns.size()));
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
    void generate(Editor& editor, const Area& area, std::ostream& out)
    {
        TerrainGeneratorDialog dialog(g_gui.root);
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

    // Ground, items with their subtype, action and unique ids, house id and map flags of every tile in the area, so
    // the reopened file can be compared with the placed map after that map was closed.
    uint64_t digest(const Map& map, const Area& area)
    {
        uint64_t hash = 1469598103934665603ULL;
        const auto mix = [&](uint64_t value) { hash = (hash ^ value) * 1099511628211ULL; };
        for (int z = firstFloor; z <= lastFloor; ++z) {
            for (int y = area.y; y < area.y + side; ++y) {
                for (int x = area.x; x < area.x + side; ++x) {
                    const auto* tile = map.getTile(Position(x, y, z));
                    mix(tile != nullptr);
                    if (!tile) {
                        continue;
                    }
                    mix(tile->getHouseID());
                    mix(tile->getMapFlags());
                    mix(tile->ground ? tile->ground->getID() : 0);
                    mix(tile->items.size());
                    for (const auto& item : tile->items) {
                        mix(item->getID());
                        mix(item->getSubtype());
                        mix(item->getActionID());
                        mix(item->getUniqueID());
                    }
                }
            }
        }
        return hash;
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
        check(kept == records(after), "House, town, waypoint or spawn records differ");
        out << std::format("E2_NON_DESTRUCTION_PASS\ttiles={}\trecords={}\n", compared, kept.size());
    }

    // E3: an independent walker. It uses only item flags from the client data (Unpassable and the floor-change
    // directions), not the generator's reachability code. A step onto a floor-change tile moves as the server moves a
    // creature: down to the same x, y one floor deeper (then off a ramp landing), or up one floor and one tile in the
    // ramp's direction.
    class Walker {
    public:
        Walker(const Map& map, const Area& area, const std::vector<uint8_t>& existed) : map_(map), area_(area), existed_(existed) { }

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

        bool floorChange(const Tile& tile) const
        {
            for (const auto flag :
                 {ItemFlag::FloorChangeDown, ItemFlag::FloorChangeNorth, ItemFlag::FloorChangeSouth, ItemFlag::FloorChangeEast,
                  ItemFlag::FloorChangeWest}) {
                if (has(tile, flag)) {
                    return true;
                }
            }
            return false;
        }

        // Where a creature ends up after stepping onto (x, y, z); nullopt when nothing changes floors there.
        std::optional<Position> destination(int x, int y, int z) const
        {
            const auto* tile = map_.getTile(Position(x, y, z));
            if (!tile) {
                return std::nullopt;
            }
            // Only one direction per tile is modelled; a combined flag would need the server's alternate offsets.
            int directions = 0;
            for (const auto flag :
                 {ItemFlag::FloorChangeDown, ItemFlag::FloorChangeNorth, ItemFlag::FloorChangeSouth, ItemFlag::FloorChangeEast,
                  ItemFlag::FloorChangeWest}) {
                directions += has(*tile, flag);
            }
            check(directions <= 1, std::format("Unsupported combined floor change at {},{},{}", x, y, z));
            if (has(*tile, ItemFlag::FloorChangeDown)) {
                Position landing(x, y, z + 1);
                if (const auto* below = map_.getTile(landing)) {
                    if (has(*below, ItemFlag::FloorChangeNorth)) {
                        ++landing.y;
                    } else if (has(*below, ItemFlag::FloorChangeSouth)) {
                        --landing.y;
                    } else if (has(*below, ItemFlag::FloorChangeEast)) {
                        --landing.x;
                    } else if (has(*below, ItemFlag::FloorChangeWest)) {
                        ++landing.x;
                    }
                }
                return landing;
            }
            if (has(*tile, ItemFlag::FloorChangeNorth)) {
                return Position(x, y - 1, z - 1);
            }
            if (has(*tile, ItemFlag::FloorChangeSouth)) {
                return Position(x, y + 1, z - 1);
            }
            if (has(*tile, ItemFlag::FloorChangeEast)) {
                return Position(x + 1, y, z - 1);
            }
            if (has(*tile, ItemFlag::FloorChangeWest)) {
                return Position(x - 1, y, z - 1);
            }
            return std::nullopt;
        }

        // Points of interest: every generated floor-change tile and door in the area. Tiles that existed before
        // generation are protected and unchanged (E2); their stairs may lead out of the area.
        bool point(int x, int y, int z, bool& door) const
        {
            const auto* tile = map_.getTile(Position(x, y, z));
            if (!tile || existed_[index(x, y, z)]) {
                return false;
            }
            door = std::ranges::any_of(tile->items, [](const auto& item) { return item->isDoor(); });
            return door || floorChange(*tile);
        }

        using Counts = std::array<uint64_t, lastFloor + 1>;

        Counts points() const
        {
            Counts counts {};
            bool door = false;
            for (int z = firstFloor; z <= lastFloor; ++z) {
                for (int y = area_.y; y < area_.y + side; ++y) {
                    for (int x = area_.x; x < area_.x + side; ++x) {
                        counts[size_t(z)] += point(x, y, z, door);
                    }
                }
            }
            return counts;
        }

        size_t index(int x, int y, int z) const
        {
            return (size_t(z) * side + size_t(y - area_.y)) * side + size_t(x - area_.x);
        }

        void run(const Counts& expected, std::ostream& out)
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
            std::vector<uint8_t> seen(size_t(lastFloor + 1) * side * side, 0), stepped(seen.size(), 0);
            std::deque<Position> queue {*start};
            seen[index(start->x, start->y, start->z)] = 1;
            uint64_t links = 0, badLandings = 0;
            while (!queue.empty()) {
                const auto at = queue.front();
                queue.pop_front();
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!dx && !dy) {
                            continue;
                        }
                        const int x = at.x + dx, y = at.y + dy;
                        if (!walkable(x, y, at.z)) {
                            continue;
                        }
                        // Stepping onto a floor change moves the creature, however the tile was reached before (a
                        // landing on it does not use it), so each link is followed once from a step.
                        if (const auto landing = destination(x, y, at.z)) {
                            seen[index(x, y, at.z)] = 1;
                            if (stepped[index(x, y, at.z)]) {
                                continue;
                            }
                            stepped[index(x, y, at.z)] = 1;
                            ++links;
                            if (!walkable(landing->x, landing->y, landing->z)) {
                                ++badLandings;
                                out << std::format("BAD_LANDING\t{},{},{}\t{},{},{}\n", x, y, at.z, landing->x, landing->y, landing->z);
                                continue;
                            }
                            if (!seen[index(landing->x, landing->y, landing->z)]) {
                                seen[index(landing->x, landing->y, landing->z)] = 1;
                                queue.push_back(*landing);
                            }
                            continue;
                        }
                        if (seen[index(x, y, at.z)]) {
                            continue;
                        }
                        seen[index(x, y, at.z)] = 1;
                        queue.push_back(Position(x, y, at.z));
                    }
                }
            }
            uint64_t points = 0, reached = 0;
            std::array<uint64_t, lastFloor + 1> perFloor {}, reachedPerFloor {};
            for (int z = firstFloor; z <= lastFloor; ++z) {
                for (int y = area_.y; y < area_.y + side; ++y) {
                    for (int x = area_.x; x < area_.x + side; ++x) {
                        bool door = false;
                        if (!point(x, y, z, door)) {
                            continue;
                        }
                        ++points;
                        ++perFloor[size_t(z)];
                        if (seen[index(x, y, z)]) {
                            ++reached;
                            ++reachedPerFloor[size_t(z)];
                        } else if (points - reached <= 20) {
                            out << std::format("UNREACHED\t{},{},{}\t{}\n", x, y, z, door ? "door" : "floor-change");
                        }
                    }
                }
            }
            for (int z = firstFloor; z <= lastFloor; ++z) {
                if (perFloor[size_t(z)]) {
                    out << std::format("E3_FLOOR\t{}\t{}\t{}\n", z, reachedPerFloor[size_t(z)], perFloor[size_t(z)]);
                }
            }
            out << std::format(
                "E3_WALK\tstart={},{},{}\tpoints={}\treached={}\tlinks={}\tbadLandings={}\n", start->x, start->y, start->z, points, reached,
                links, badLandings
            );
            // The saved file holds the points the placed map had, and the preset's floors all have some: the surface
            // (doors, cave entrances), the storeys above and the cave and dungeons below.
            check(perFloor == expected, "The reopened map has other points of interest than the placed map");
            for (const int z : {6, 7, 8}) {
                check(perFloor[size_t(z)] > 0, std::format("No generated point of interest on floor {}", z));
            }
            check(links > 0, "No floor change was followed");
            check(reached == points && badLandings == 0, "The walker did not reach every point of interest");
            out << "E3_WALK_PASS\n";
        }

    private:
        const Map& map_;
        Area area_;
        const std::vector<uint8_t>& existed_; // tiles there before generation: their doors and stairs are not the generator's
    };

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
        uint64_t existingInside = 0;
        for (const auto& location : editor->map.tiles()) {
            if (const auto* tile = location.get(); tile && area.contains(tile->getPosition().x, tile->getPosition().y)) {
                ++existingInside;
            }
        }
        out << std::format("EXISTING\ttiles={}\tinside={}\n", editor->map.getTileCount(), existingInside);
        const auto initialTiles = editor->map.getTileCount();
        std::vector<uint8_t> existed(size_t(lastFloor + 1) * side * side, 0);
        for (const auto& location : editor->map.tiles()) {
            const auto* tile = location.get();
            if (tile && area.contains(tile->getPosition().x, tile->getPosition().y)) {
                const auto& position = tile->getPosition();
                existed[(size_t(position.z) * side + size_t(position.y - area.y)) * side + size_t(position.x - area.x)] = 1;
            }
        }

        generate(*editor, area, out);
        const auto placedTiles = editor->map.getTileCount();
        check(placedTiles > initialTiles, "Place wrote nothing");
        check(editor->actionQueue->undo() && editor->map.getTileCount() == initialTiles, "Undo did not restore the map");
        check(editor->actionQueue->redo() && editor->map.getTileCount() == placedTiles, "Redo did not restore the terrain");
        out << "E1_UNDO_REDO_PASS\n";
        report(out, editor->map, area);

        const auto placedDigest = digest(editor->map, area);
        const auto expected = Walker(editor->map, area, existed).points();
        const auto saved = fs::absolute(name + "-generated.otbm");
        check(g_gui.SaveCurrentMap(FileName(wxString(saved.wstring())), false), "Save the generated map");
        editor->map.clearChanges();
        check(g_gui.CloseAllEditors(), "Close the generated map");
        check(g_gui.LoadMap(FileName(wxString(saved.wstring())), options), "Reopen the generated map");
        auto* reopened = g_gui.GetCurrentEditor();
        check(reopened != nullptr, "Reopened map editor missing");
        check(reopened->map.getTileCount() == placedTiles, "Reopened tile count differs");
        check(digest(reopened->map, area) == placedDigest, "The reopened area differs from the placed area");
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
        Walker(reopened->map, area, existed).run(expected, out);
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
            g_settings.setInteger(Config::UNDO_MEM_SIZE, 8192);
            g_settings.setInteger(Config::UNDO_SIZE, 400);
            installSamples();
            runCase("new", std::nullopt, out);
            runCase("existing", fs::absolute("existing.otbm"), out);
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

// SPDX-License-Identifier: GPL-3.0-or-later
// G8 S2: a private application-entry probe that generates a 500x500 several-floor area on a copy of a server map,
// places it, saves the map, reloads the saved file and compares the area tile by tile. It reports per-floor counts
// for the server-side loader probe and one ground position per floor for a client check.
#include "app/main.h"
#include "app/managers/version_manager.h"
#include "app/settings.h"
#include "editor/action_queue.h"
#include "editor/editor.h"
#include "editor/persistence/map_load_options.h"
#include "map/tile.h"
#include "procedural/adapter/snapshot_equal.h"
#include "ui/dialogs/terrain_generator_dialog.h"
#include "ui/gui.h"
#include "ui/main_frame.h"
#include "procedural_gui_probe.h"
#include "procedural_probe_warnings.h"

#include <wx/choice.h>
#include <wx/module.h>
#include <wx/textctrl.h>

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>

namespace {
    using namespace procedural_gui_probe;

    constexpr int side = 500;
    constexpr int firstFloor = 0, lastFloor = 15;

    constexpr int margin = 10;

    bool areaEmpty(const Map& map, int x, int y, int size)
    {
        for (int z = firstFloor; z <= lastFloor; ++z) {
            for (int dy = 0; dy < size; ++dy) {
                for (int dx = 0; dx < size; ++dx) {
                    if (map.getTile(Position(x + dx, y + dy, z))) {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    // The first free square on a 50-tile grid, with a full 10-tile margin so no existing border touches the area.
    std::optional<Position> freeArea(const Map& map)
    {
        const int width = int(map.getWidth()), height = int(map.getHeight());
        for (int y = margin; y + side + margin <= height; y += 50) {
            for (int x = margin; x + side + margin <= width; x += 50) {
                if (areaEmpty(map, x - margin, y - margin, side + 2 * margin)) {
                    return Position(x, y, 7);
                }
            }
        }
        return std::nullopt;
    }

    bool insideArea(const Position& position, const Position& origin)
    {
        return position.x >= origin.x && position.x < origin.x + side && position.y >= origin.y
            && position.y < origin.y + side;
    }

    // Every tile outside the generated area must be the same in the saved file as in the untouched server map.
    void checkOutsideUnchanged(Map& original, Map& saved, const Position& origin)
    {
        const auto compare = [&](Map& from, const Map& to) {
            for (const auto& location : from.tiles()) {
                const auto* tile = location.get();
                if (!tile || insideArea(tile->getPosition(), origin)) {
                    continue;
                }
                const auto& position = tile->getPosition();
                check(
                    rme::procedural::snapshotTilesEqual(tile, to.getTile(position)),
                    std::format("Tile outside the area differs at {},{},{}", position.x, position.y, position.z)
                );
            }
        };
        compare(original, saved);
        compare(saved, original);
    }

    void report(std::ostream& out, const Map& map, const Position& origin)
    {
        for (int z = firstFloor; z <= lastFloor; ++z) {
            uint64_t tiles = 0, ground = 0, items = 0;
            std::optional<Position> sample;
            for (int dy = 0; dy < side; ++dy) {
                for (int dx = 0; dx < side; ++dx) {
                    const Position position(origin.x + dx, origin.y + dy, z);
                    const auto* tile = map.getTile(position);
                    if (!tile) {
                        continue;
                    }
                    ++tiles;
                    ground += tile->ground != nullptr;
                    items += tile->items.size();
                    // The ground tile closest to the centre, for the client check.
                    if (tile->ground && !tile->ground->isBlocking() && tile->items.empty()) {
                        const auto distance = [&](const Position& p) {
                            return std::abs(p.x - origin.x - side / 2) + std::abs(p.y - origin.y - side / 2);
                        };
                        if (!sample || distance(position) < distance(*sample)) {
                            sample = position;
                        }
                    }
                }
            }
            if (tiles) {
                out << std::format("FLOOR\t{}\t{}\t{}\t{}\n", z, tiles, ground, items);
                if (sample) {
                    out << std::format("VISIT\t{}\t{}\t{}\n", sample->x, sample->y, sample->z);
                }
            }
        }
    }

    void exportArea(std::ostream& out)
    {
        wxString error;
        std::vector<std::string> warnings;
        check(g_version.LoadVersion("1098-BlackTek", error, warnings), "Load client: " + error.ToStdString());
        MapLoadOptions options;
        options.selected_client_id = "1098-BlackTek";
        check(g_gui.LoadMap(FileName("source.otbm"), options), "Open the server map copy");
        auto* editor = g_gui.GetCurrentEditor();
        check(editor != nullptr, "Editor missing");
        const auto origin = freeArea(editor->map);
        check(origin.has_value(), "No free 500x500 area on the map");
        out << std::format("ORIGIN\t{}\t{}\t{}\t{}\n", origin->x, origin->y, side, side);
        const auto initialTiles = editor->map.getTileCount();
        g_settings.setInteger(Config::UNDO_MEM_SIZE, 8192);
        g_settings.setInteger(Config::UNDO_SIZE, 400);

        TerrainGeneratorDialog dialog(g_gui.root);
        auto& style = field<wxChoice>(dialog, "terrain-style");
        style.SetSelection(1);
        command(style, wxEVT_CHOICE);
        setSpin(dialog, "terrain-candidate-count", 1);
        setSpin(dialog, "terrain-x", origin->x);
        setSpin(dialog, "terrain-y", origin->y);
        setSpin(dialog, "terrain-width", side);
        setSpin(dialog, "terrain-height", side);
        setSpin(dialog, "terrain-plateau-percent", 0);
        setSpin(dialog, "terrain-path-length", 40);
        setSpin(dialog, "terrain-building-density", 30);
        setSpin(dialog, "terrain-cave-entrances", 4);
        setCheck(dialog, "terrain-walls", true);
        setCheck(dialog, "terrain-building-storeys", true);
        setCheck(dialog, "terrain-repair", true);
        field<wxTextCtrl>(dialog, "terrain-seed").SetValue("1729");
        wxTheApp->CallAfter([&] {
            try {
                wxYieldIfNeeded();
                click(dialog, "terrain-preview");
                waitFor([&] { return button(dialog, "terrain-preview").IsEnabled(); });
                check(button(dialog, "terrain-place").IsEnabled(), "Preview refused");
                click(dialog, "terrain-place");
            } catch (const std::exception& failure) {
                out << "FAILED\t" << failure.what() << '\n';
            }
            if (dialog.IsShown() && dialog.GetReturnCode() != wxID_OK) {
                dialog.EndModal(wxID_CANCEL);
            }
        });
        check(dialog.ShowModal() == wxID_OK, "Place did not apply");
        check(editor->actionQueue->getSize() == 1 && editor->map.getTileCount() > initialTiles, "Place wrote nothing");
        report(out, editor->map, *origin);

        check(g_gui.SaveCurrentMap(FileName("generated.otbm"), false), "Save generated.otbm");
        out << "SAVED\n";
        check(g_gui.LoadMap(FileName("generated.otbm"), options), "Reopen generated.otbm");
        auto* reloaded = g_gui.GetCurrentEditor();
        check(reloaded && reloaded != editor, "Reloaded map editor missing");
        check(reloaded->map.getTileCount() == editor->map.getTileCount(), "Reloaded tile count differs");
        for (int z = firstFloor; z <= lastFloor; ++z) {
            for (int dy = 0; dy < side; ++dy) {
                for (int dx = 0; dx < side; ++dx) {
                    const Position position(origin->x + dx, origin->y + dy, z);
                    check(
                        rme::procedural::snapshotTilesEqual(editor->map.getTile(position), reloaded->map.getTile(position)),
                        std::format("Reloaded tile differs at {},{},{}", position.x, position.y, position.z)
                    );
                }
            }
        }
        check(g_gui.LoadMap(FileName("source.otbm"), options), "Reopen the server map copy");
        auto* original = g_gui.GetCurrentEditor();
        check(original && original != editor && original != reloaded, "Original map editor missing");
        checkOutsideUnchanged(original->map, reloaded->map, *origin);
        out << "ROUNDTRIP_PASS\n";
        editor->map.clearChanges();
        reloaded->map.clearChanges();
        original->map.clearChanges();
    }

    void run()
    {
        if (!std::filesystem::is_regular_file(".g8-ots-export")) {
            std::cerr << "Private export marker required\n";
            std::_Exit(9);
        }
        std::ofstream out("ots-export.tsv");
        out << std::unitbuf;
        try {
            exportArea(out);
            out << "DONE\n";
            out.close();
            std::_Exit(0);
        } catch (const std::exception& failure) {
            out << "FAILED\t" << failure.what() << '\n';
            out.close();
            std::_Exit(9);
        }
    }

    class ExportModule final : public wxModule {
    public:
        bool OnInit() override
        {
            wxTheApp->Bind(wxEVT_IDLE, &ExportModule::idle, this);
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
            wxTheApp->Unbind(wxEVT_IDLE, &ExportModule::idle, this);
            wxTheApp->CallAfter([] { run(); });
        }

    private:
        wxDECLARE_DYNAMIC_CLASS(ExportModule);
    };
    wxIMPLEMENT_DYNAMIC_CLASS(ExportModule, wxModule);
} // namespace

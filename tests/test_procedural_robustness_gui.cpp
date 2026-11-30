// SPDX-License-Identifier: GPL-3.0-or-later
// G8 I71: GUI robustness scenarios R1, R3, R4, R5, R9 and R11 (docs/procedural/G8_METRICS.md).
// Private application-entry probe; the scenario name is read from robustness-case.txt.
#include "app/main.h"
#include "app/managers/version_manager.h"
#include "app/settings.h"
#include "brushes/doodad/doodad_brush.h"
#include "brushes/ground/ground_brush.h"
#include "brushes/managers/brush_manager.h"
#include "editor/action_queue.h"
#include "editor/editor.h"
#include "editor/operations/draw_operations.h"
#include "ui/dialogs/terrain_generator_dialog.h"
#include "ui/gui.h"
#include "ui/main_frame.h"
#include "procedural/adapter/snapshot_equal.h"
#include "procedural_gui_probe.h"
#include "procedural_probe_warnings.h"

#include <wx/choice.h>
#include <wx/gauge.h>
#include <wx/module.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <semaphore>
#include <string>

namespace rme::procedural::testing {
    void setSurfaceWorkerCompletionProbe(void (*probe)(std::stop_token));
} // namespace rme::procedural::testing

// The dialog declares this name a friend so private probes can read the finished series.
struct TerrainBenchmarkProbe {
    static std::string fingerprint(const TerrainGeneratorDialog& dialog)
    {
        std::string text;
        for (const auto value : dialog.candidates_.at(0).fingerprints) {
            text += std::format("{:016x}:", value);
        }
        return text;
    }

    static const rme::procedural::PreparedTerrain& prepared(const TerrainGeneratorDialog& dialog)
    {
        return *dialog.prepared_;
    }
};

namespace {
    using namespace procedural_gui_probe;

    // A sentinel tile outside every generated area: its content must survive every scenario.
    constexpr int sentinelX = 40, sentinelY = 40, sentinelZ = 7;

    struct Fixture {
        Editor* editor = nullptr;
        size_t tiles = 0;
        uint64_t revision = 0;
        std::unique_ptr<Tile> sentinel;
    };

    Fixture openMap(int side)
    {
        wxString error;
        std::vector<std::string> warnings;
        if (!g_version.IsVersionLoaded()) {
            check(g_version.LoadVersion("1098-BlackTek", error, warnings), "Load client: " + error.ToStdString());
        }
        check(g_gui.NewMap(), "Open map");
        auto* editor = g_gui.GetCurrentEditor();
        check(editor != nullptr, "Editor missing");
        editor->map.setWidth(std::max(512, side) + 200);
        editor->map.setHeight(std::max(512, side) + 200);
        g_settings.setInteger(Config::UNDO_MEM_SIZE, 8192);
        g_settings.setInteger(Config::UNDO_SIZE, 400);
        auto sentinel = editor->map.createTile(sentinelX, sentinelY, sentinelZ)->deepCopy();
        editor->map.clearChanges();
        return {editor, editor->map.getTileCount(), editor->map.getChangeTracker().getGeneration(), std::move(sentinel)};
    }

    bool sentinelKept(const Fixture& fixture)
    {
        return rme::procedural::snapshotTilesEqual(fixture.editor->map.getTile(sentinelX, sentinelY, sentinelZ), fixture.sentinel.get());
    }

    void unchanged(const Fixture& fixture, const char* where)
    {
        check(
            fixture.editor->map.getTileCount() == fixture.tiles && fixture.editor->actionQueue->getSize() == 0
                && fixture.editor->map.getChangeTracker().getGeneration() == fixture.revision && sentinelKept(fixture),
            std::format("{}: map, sentinel or Undo changed", where)
        );
    }

    void configure(TerrainGeneratorDialog& dialog, int side, bool several, int candidates = 1)
    {
        auto& style = field<wxChoice>(dialog, "terrain-style");
        style.SetSelection(1);
        command(style, wxEVT_CHOICE);
        setSpin(dialog, "terrain-candidate-count", candidates);
        setSpin(dialog, "terrain-x", 100);
        setSpin(dialog, "terrain-y", 100);
        setSpin(dialog, "terrain-width", side);
        setSpin(dialog, "terrain-height", side);
        setSpin(dialog, "terrain-plateau-percent", 0);
        setSpin(dialog, "terrain-path-length", several ? 40 : 0);
        setSpin(dialog, "terrain-building-density", several ? 30 : 0);
        setSpin(dialog, "terrain-cave-entrances", several ? 4 : 0);
        setCheck(dialog, "terrain-walls", several);
        setCheck(dialog, "terrain-building-storeys", several);
        setCheck(dialog, "terrain-repair", true);
        field<wxTextCtrl>(dialog, "terrain-seed").SetValue("1729");
    }

    void setSeed(wxWindow& dialog, uint64_t seed)
    {
        auto& text = field<wxTextCtrl>(dialog, "terrain-seed");
        text.SetValue(wxString::FromUTF8(std::to_string(seed)));
        command(text, wxEVT_TEXT);
    }

    std::string status(wxWindow& dialog)
    {
        return field<wxStaticText>(dialog, "terrain-status").GetLabel().ToStdString();
    }
    bool previewIdle(wxWindow& dialog)
    {
        return button(dialog, "terrain-preview").IsEnabled();
    }
    // EndModal sets the return code at once; IsModal() stays true until the modal loop returns.
    bool placed(const wxDialog& dialog)
    {
        return dialog.GetReturnCode() == wxID_OK;
    }

    double previewMs(wxWindow& dialog)
    {
        const auto start = Clock::now();
        click(dialog, "terrain-preview");
        waitFor([&] { return previewIdle(dialog); });
        check(button(dialog, "terrain-place").IsEnabled(), "Preview did not finish placeable: " + status(dialog));
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }

    // A manual edit through the normal brush entry: the grass ground brush drawn by DrawOperations on one tile.
    void manualDraw(Editor& editor, const Position& at)
    {
        auto* brush = g_brushes.getBrush("grass");
        check(brush && brush->is<GroundBrush>(), "Manual draw fixture requires grass");
        g_gui.SelectBrushInternal(brush);
        check(g_gui.GetCurrentBrush() == brush, "Grass brush not selected");
        const PositionVector tiles {at};
        PositionVector borders {at};
        DrawOperations::draw(editor, tiles, borders, false, true);
        const auto* tile = editor.map.getTile(at);
        check(tile && tile->ground, "Manual draw placed no ground");
    }

    void pause(double ms)
    {
        const auto until = Clock::now() + std::chrono::duration<double, std::milli>(ms);
        while (Clock::now() < until) {
            wxYieldIfNeeded();
            std::this_thread::sleep_for(1ms);
        }
    }

    // Starts Preview with a new seed (an unchanged series is reused, I65), cancels after `delay` ms. Returns true when the cancel hit a
    // running Preview.
    bool cancelAfter(wxWindow& dialog, double delay, uint64_t seed)
    {
        setSeed(dialog, seed);
        click(dialog, "terrain-preview");
        pause(delay);
        const bool running = !previewIdle(dialog);
        if (running) {
            click(dialog, "terrain-cancel");
        }
        waitFor([&] { return previewIdle(dialog); });
        if (running) {
            check(status(dialog).starts_with("Preview cancelled."), "Cancel status: " + status(dialog));
            check(!button(dialog, "terrain-place").IsEnabled(), "Place enabled after Cancel");
        }
        return running;
    }

    size_t privateBytes()
    {
        Memory memory;
        check(sample(memory), "Process memory unavailable");
        return memory.privateBytes;
    }

    // Runs `scenario` inside the modal dialog. The scenario ends the dialog itself when it places.
    void modal(TerrainGeneratorDialog& dialog, std::ostream& report, const std::function<void()>& scenario)
    {
        wxTheApp->CallAfter([&] {
            try {
                wxYieldIfNeeded();
                scenario();
            } catch (const std::exception& failure) {
                report << "FAILED\t" << failure.what() << '\n';
            }
            if (dialog.IsShown() && !placed(dialog)) {
                dialog.EndModal(wxID_CANCEL);
            }
        });
        dialog.ShowModal();
    }

    // R1: cancel a 1000x1000 several-floor Preview at five points of its duration; the next Preview gives the same result.
    void cancelStages(std::ostream& report)
    {
        const auto fixture = openMap(1000);
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 1000, true);
        modal(dialog, report, [&] {
            const double full = previewMs(dialog);
            const auto reference = TerrainBenchmarkProbe::fingerprint(dialog);
            report << std::format("R1_FULL_MS\t{:.0f}\n", full);
            uint64_t seed = 1730;
            for (const double share : {0.05, 0.25, 0.5, 0.75, 0.95}) {
                const bool hit = cancelAfter(dialog, full * share, seed++);
                unchanged(fixture, "R1");
                report << std::format("R1_CANCEL\t{:.2f}\t{}\n", share, hit ? "cancelled" : "finished-first");
                check(hit, std::format("The cancel at {:.0f} % did not reach a running Preview", share * 100));
            }
            setSeed(dialog, 1729);
            previewMs(dialog);
            check(TerrainBenchmarkProbe::fingerprint(dialog) == reference, "Preview after Cancel differs");
            unchanged(fixture, "R1");
            report << "R1_CANCEL_STAGES_PASS\n";
        });
    }

    // R3: close the dialog during a 1000x1000 Preview, switch the map tab during another; nothing is applied.
    void closeDuring(std::ostream& report)
    {
        const auto fixture = openMap(1000);
        {
            TerrainGeneratorDialog dialog(g_gui.root);
            configure(dialog, 1000, true);
            modal(dialog, report, [&] {
                click(dialog, "terrain-preview");
                pause(1500);
                check(!previewIdle(dialog), "Preview finished before the close");
                dialog.Close();
                check(!dialog.IsShown() && dialog.GetReturnCode() == wxID_CANCEL, "Close during Preview did not end the dialog");
            });
            unchanged(fixture, "R3 close");
            report << "R3_CLOSE_PASS\n";
        }
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 500, false);
        modal(dialog, report, [&] {
            click(dialog, "terrain-preview");
            pause(300);
            check(!previewIdle(dialog), "Preview finished before the tab switch");
            check(g_gui.NewMap(), "Second map");
            auto* second = g_gui.GetCurrentEditor();
            check(second && second != fixture.editor, "The new map tab is not active");
            const auto secondTiles = second->map.getTileCount();
            waitFor([&] { return previewIdle(dialog); });
            click(dialog, "terrain-place");
            check(!placed(dialog) && !button(dialog, "terrain-place").IsEnabled(), "Place applied after the tab switch");
            check(second->map.getTileCount() == secondTiles && second->actionQueue->getSize() == 0, "The second map changed");
            unchanged(fixture, "R3 tab");
            report << "R3_TAB_SWITCH_PASS\t" << status(dialog) << '\n';
        });
        unchanged(fixture, "R3 tab");
    }

    // R4: 50 Preview+Cancel cycles at 500x500; private bytes after cycle 50 within 64 MiB of cycle 5.
    void cancelCycles(std::ostream& report)
    {
        const auto fixture = openMap(500);
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 500, false);
        modal(dialog, report, [&] {
            const double full = previewMs(dialog);
            // Samples follow the 5th and the 50th confirmed cancel, so no finished preview is held.
            size_t atFive = 0;
            int hits = 0, attempts = 0;
            while (hits < 50) {
                check(++attempts <= 60, "Too many cycles finished before Cancel");
                if (!cancelAfter(dialog, full * 0.5, 2000 + attempts)) {
                    continue;
                }
                if (++hits == 5) {
                    atFive = privateBytes();
                }
            }
            const auto atFifty = privateBytes();
            unchanged(fixture, "R4");
            const auto grown = atFifty > atFive ? atFifty - atFive : 0;
            report << std::format("R4_PRIVATE\t{}\t{}\t{}\tcancelled 50 of {} attempts\n", atFive, atFifty, grown, attempts);
            check(grown <= 64u << 20, "Private bytes grew more than 64 MiB");
            report << "R4_CANCEL_CYCLES_PASS\n";
        });
    }

    // R5: the area is limited to 2000 x 2000 (2000x2000 several floors itself is measured by the I70 benchmark).
    void areaLimit(std::ostream& report)
    {
        const auto fixture = openMap(100);
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 100, false);
        modal(dialog, report, [&] {
            for (const auto* name : {"terrain-width", "terrain-height"}) {
                auto& spin = field<wxSpinCtrl>(dialog, name);
                spin.SetValue(2001);
                command(spin, wxEVT_TEXT);
                check(spin.GetValue() == 2000, std::format("{} accepted {}", name, spin.GetValue()));
            }
            unchanged(fixture, "R5");
            report << "R5_AREA_LIMIT_PASS\n";
        });
    }

    void progress(std::ostream& report)
    {
        const auto fixture = openMap(1000);
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 1000, true, 3);
        modal(dialog, report, [&] {
            auto& gauge = field<wxGauge>(dialog, "terrain-candidate-progress");
            click(dialog, "terrain-preview");
            check(gauge.GetRange() == 3 && gauge.GetValue() == 0 && !previewIdle(dialog), "Progress did not start at 0/3");
            // The gauge advances once per finished candidate, in a separate GUI tick. Each observed value must be the
            // previous one or the next one, so every step 0, 1, 2, 3 is seen and no decrease can hide between samples.
            std::vector<int> seen {0};
            waitFor([&] {
                const int current = gauge.GetValue();
                check(
                    current == seen.back() || current == seen.back() + 1,
                    std::format("Candidate progress jumped from {} to {}", seen.back(), current)
                );
                if (current != seen.back()) {
                    seen.push_back(current);
                }
                return previewIdle(dialog);
            });
            const int advances = int(seen.size()) - 1;
            check(
                seen == std::vector<int> {0, 1, 2, 3} && gauge.GetValue() == gauge.GetRange()
                    && button(dialog, "terrain-place").IsEnabled(),
                "Scale preview did not report every candidate step: " + status(dialog)
            );
            const auto& prepared = TerrainBenchmarkProbe::prepared(dialog);
            const auto& region = prepared.snapshot.input.config.region;
            check(
                region.width == 1000 && region.height == 1000 && !prepared.preview.getChanges().empty() && prepared.plateau
                    && !prepared.plateau->preview.getChanges().empty() && prepared.cave && !prepared.cave->preview.getChanges().empty(),
                "Scale preview did not produce surface, upper and lower floors"
            );
            unchanged(fixture, "I77 progress");
            report << "I77_PREVIEW_PROGRESS_PASS\t" << advances << " advances\n";
        });
    }

    // Scenario 3 and 9. Every occupied tile is protected as a whole (generation_input.cpp, protectedLocation), so the
    // control first shows that both fixture positions are written while empty; then an AID on a plain item and an AID on
    // the ground of a ground-only tile keep them out of Preview, Place, Undo and Redo. Cancel and Close requests queued
    // before Place starts and while it applies must not run before Place returns.
    void atomicPlace(std::ostream& report)
    {
        const auto fixture = openMap(100);
        auto& map = fixture.editor->map;
        auto& queue = *fixture.editor->actionQueue;
        const Position itemAt(150, 150, 7), groundAt(160, 150, 7);
        const auto* tuftBrush = g_brushes.getBrush("grass tufts");
        const auto* tufts = tuftBrush ? tuftBrush->as<DoodadBrush>() : nullptr;
        check(tufts && tufts->getPlacementItemId(0), "AID fixture requires a grass tuft item");
        const auto* grassBrush = g_brushes.getBrush("grass");
        check(grassBrush && grassBrush->is<GroundBrush>(), "AID fixture requires grass");
        std::unique_ptr<Tile> itemOriginal, groundOriginal;
        size_t baseline = 0;
        const auto kept = [&] {
            const auto* item = map.getTile(itemAt);
            const auto* ground = map.getTile(groundAt);
            return item && ground && rme::procedural::snapshotTilesEqual(item, itemOriginal.get()) && item->items.size() == 1
                && !item->ground && item->items.front()->getActionID() == 6001 && !item->items.front()->getUniqueID() && !item->house_id
                && !item->mapflags && !item->spawn && rme::procedural::snapshotTilesEqual(ground, groundOriginal.get()) && ground->ground
                && ground->items.empty() && ground->ground->getActionID() == 6002 && !ground->ground->getUniqueID() && !ground->house_id
                && !ground->mapflags && !ground->spawn;
        };
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 100, false);
        int queued = 0;
        int delivered = 0;
        bool deliveredDuringPlace = false;
        bool completed = false;
        std::vector<std::pair<Position, std::unique_ptr<Tile>>> expected;
        modal(dialog, report, [&] {
            // Control: both positions are empty and inside the generated area, so Preview writes them.
            check(!map.getTile(itemAt) && !map.getTile(groundAt), "AID fixture positions must start empty");
            previewMs(dialog);
            {
                const auto changes = TerrainBenchmarkProbe::prepared(dialog).preview.getChanges();
                check(
                    std::ranges::find(changes, itemAt) != changes.end() && std::ranges::find(changes, groundAt) != changes.end(),
                    "Control Preview does not write the empty fixture positions"
                );
            }
            auto* itemTile = map.createTile(itemAt.x, itemAt.y, itemAt.z);
            auto item = Item::Create(tufts->getPlacementItemId(0));
            check(item && item->typeExists() && !item->isGroundTile(), "AID fixture item missing");
            item->setActionID(6001);
            itemTile->addItem(std::move(item));
            auto* groundTile = map.createTile(groundAt.x, groundAt.y, groundAt.z);
            groundTile->setGround(Item::Create(grassBrush->as<GroundBrush>()->getPlacementItemId()));
            check(groundTile->ground != nullptr, "AID fixture ground missing");
            groundTile->ground->setActionID(6002);
            map.getChangeTracker().markTileDirty(itemAt.x, itemAt.y, itemAt.z);
            map.getChangeTracker().markTileDirty(groundAt.x, groundAt.y, groundAt.z);
            itemOriginal = itemTile->deepCopy();
            groundOriginal = groundTile->deepCopy();
            baseline = map.getTileCount();
            check(kept(), "AID fixtures have other protected content");

            const auto revision = map.getChangeTracker().getGeneration();
            previewMs(dialog);
            const auto& prepared = TerrainBenchmarkProbe::prepared(dialog);
            const auto changes = prepared.preview.getChanges();
            check(
                kept() && map.getTileCount() == baseline && queue.getSize() == 0 && map.getChangeTracker().getGeneration() == revision
                    && std::ranges::find(changes, itemAt) == changes.end() && std::ranges::find(changes, groundAt) == changes.end(),
                "Preview changed or included an AID tile"
            );
            check(!changes.empty(), "Place fixture has no changes");
            // The next UI tick may invalidate the dialog's preview after Place advances the map revision.
            expected.reserve(changes.size());
            for (const auto& at : changes) {
                expected.emplace_back(at, prepared.preview.getBuffer().getTile(at)->deepCopy());
            }

            const auto request = [&](bool close) {
                ++queued;
                wxTheApp->CallAfter([&, close] {
                    ++delivered;
                    if (dialog.IsShown()) {
                        deliveredDuringPlace = true;
                        if (close) {
                            dialog.Close();
                        } else {
                            click(dialog, "terrain-cancel");
                        }
                    }
                });
            };
            // Earliest point: queued before Place starts, so any event loop pumped inside Place would run them.
            request(false);
            request(true);
            // During apply: the tracker notifies while ActionQueue still owns the terrain transition.
            bool requestedDuringApply = false;
            bool historyWasBusy = false;
            const auto listener = map.getChangeTracker().addListener([&](const auto&) {
                if (requestedDuringApply) {
                    return;
                }
                requestedDuringApply = true;
                historyWasBusy = !queue.undo();
                request(false);
                request(true);
            });
            click(dialog, "terrain-place");
            map.getChangeTracker().removeListener(listener);
            completed = requestedDuringApply && historyWasBusy && delivered == 0 && placed(dialog);
        });
        waitFor([&] { return delivered == queued; });
        check(completed, "Place did not complete synchronously before the queued requests: " + status(dialog));
        check(queued == 4, "The apply listener did not queue its Cancel and Close requests");
        check(
            !deliveredDuringPlace && placed(dialog) && queue.getSize() == 1 && queue.getCurrentIndex() == 1,
            "Deferred request disturbed the completed Place"
        );
        const auto matchesPreview = [&] {
            return map.getTileCount() == baseline + expected.size() && std::ranges::all_of(expected, [&](const auto& entry) {
                       return rme::procedural::snapshotTilesEqual(map.getTile(entry.first), entry.second.get());
                   });
        };
        check(kept() && matchesPreview(), "Place changed an AID tile or applied a partial result");
        check(
            queue.undo() && queue.getCurrentIndex() == 0 && kept() && sentinelKept(fixture) && map.getTileCount() == baseline
                && std::ranges::none_of(expected, [&](const auto& entry) { return map.getTile(entry.first) != nullptr; }),
            "One Undo did not restore the exact fixture"
        );
        check(
            queue.redo() && queue.getCurrentIndex() == 1 && kept() && matchesPreview() && sentinelKept(fixture),
            "Redo differs from Preview or changed an AID tile"
        );
        report << "I77_AID_PREVIEW_PLACE_UNDO_REDO_PASS\n";
        report << "I77_PLACE_CANCEL_CLOSE_DEFERRED_PASS\n";
    }

    // R9: a controlled apply failure. Place refused by the Undo memory limit, then Place within the limit gives one Undo.
    // Prepare failures and faults during apply are covered by the G1 allocator-injection probes
    // (test_procedural_dialog_refusals.cpp, test_procedural_preview.cpp).
    void controlledFailures(std::ostream& report)
    {
        const auto fixture = openMap(500);
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 500, true);
        modal(dialog, report, [&] {
            previewMs(dialog);
            g_settings.setInteger(Config::UNDO_MEM_SIZE, 1);
            click(dialog, "terrain-place");
            check(!placed(dialog), "Place passed the 1 MiB Undo limit");
            check(status(dialog).starts_with("Undo history refused this change."), "Unexpected refusal: " + status(dialog));
            unchanged(fixture, "R9 apply");
            report << "R9_APPLY_REFUSED_PASS\t" << status(dialog) << '\n';
            g_settings.setInteger(Config::UNDO_MEM_SIZE, 8192);
            const Position at(150, 150, 7);
            auto& queue = *fixture.editor->actionQueue;
            auto& map = fixture.editor->map;
            manualDraw(*fixture.editor, at);
            check(
                queue.getSize() == 1 && queue.getCurrentIndex() == 1 && map.getTile(at) && map.getTile(at)->ground && sentinelKept(fixture),
                "Manual edit was not the sole change after failed Place"
            );
            check(
                queue.undo() && queue.getCurrentIndex() == 0 && queue.getSize() == 1 && !(map.getTile(at) && map.getTile(at)->ground)
                    && sentinelKept(fixture),
                "Undo after failed Place touched more than the manual edit"
            );
            report << "I77_FAILED_PLACE_MANUAL_UNDO_PASS\n";
            report << std::format("R9_AFTER_REFUSAL\tplace enabled {}\n", button(dialog, "terrain-place").IsEnabled());
            if (!button(dialog, "terrain-place").IsEnabled()) {
                previewMs(dialog);
            }
            click(dialog, "terrain-place");
            if (!placed(dialog)) {
                report << "R9_RETRY_STATUS\t" << status(dialog) << '\n';
            }
        });
        check(dialog.GetReturnCode() == wxID_OK, "Place after the refusal failed");
        check(fixture.editor->actionQueue->getSize() == 1, "Place after the refusal must add exactly one Undo step");
        check(fixture.editor->actionQueue->undo(), "Undo failed");
        check(fixture.editor->map.getTileCount() == fixture.tiles && sentinelKept(fixture), "Undo did not restore the map");
        report << "R9_RETRY_ONE_UNDO_PASS\n";
    }

    // R11: a client reload after Preview makes the result stale, and so does a tile changed inside the area.
    void stale(std::ostream& report)
    {
        const auto fixture = openMap(100);
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 100, false);
        modal(dialog, report, [&] {
            previewMs(dialog);
            const auto assets = g_version.GetAssetRevision();
            wxString error;
            std::vector<std::string> warnings;
            check(g_version.LoadVersion("1098-BlackTek", error, warnings, true), "Reload client: " + error.ToStdString());
            check(g_version.GetAssetRevision() != assets, "Client reload did not advance the asset revision");
            check(fixture.editor->map.getChangeTracker().getGeneration() == fixture.revision, "Client reload changed the map revision");
            click(dialog, "terrain-place");
            check(!placed(dialog) && !button(dialog, "terrain-place").IsEnabled(), "Preview placed after a client reload");
            check(status(dialog).starts_with("Map, selection or client data changed."), "Unexpected status: " + status(dialog));
            unchanged(fixture, "R11 reload");
            report << "R11_ASSET_RELOAD_PASS\n";
            previewMs(dialog);
            auto& map = fixture.editor->map;
            map.createTile(150, 150, 7);
            map.getChangeTracker().markTileDirty(150, 150, 7);
            check(map.getChangeTracker().getGeneration() != fixture.revision, "Tile edit did not change the map revision");
            const auto tiles = map.getTileCount();
            click(dialog, "terrain-place");
            check(!placed(dialog) && !button(dialog, "terrain-place").IsEnabled(), "Stale Preview was placed");
            check(status(dialog).starts_with("Map, selection or client data changed."), "Unexpected status: " + status(dialog));
            check(map.getTileCount() == tiles && fixture.editor->actionQueue->getSize() == 0, "Stale Place changed the map");
            report << "R11_STALE_PASS\t" << status(dialog) << '\n';
        });
    }

    void staleHistory(std::ostream& report)
    {
        const auto fixture = openMap(100);
        auto& map = fixture.editor->map;
        auto& queue = *fixture.editor->actionQueue;
        const Position at(150, 150, 7);
        manualDraw(*fixture.editor, at);
        const auto original = map.getTile(at)->deepCopy();
        const auto baseline = map.getTileCount();
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 100, false);
        modal(dialog, report, [&] {
            previewMs(dialog);
            const auto revision = map.getChangeTracker().getGeneration();
            check(queue.undo() && queue.getCurrentIndex() == 0 && !(map.getTile(at) && map.getTile(at)->ground), "Manual edit Undo failed");
            check(
                queue.redo() && queue.getCurrentIndex() == 1 && rme::procedural::snapshotTilesEqual(map.getTile(at), original.get()),
                "Manual edit Redo failed"
            );
            const auto redoneRevision = map.getChangeTracker().getGeneration();
            check(redoneRevision != revision, "Undo and Redo did not advance the map revision");
            click(dialog, "terrain-place");
            check(
                !placed(dialog) && !button(dialog, "terrain-place").IsEnabled()
                    && status(dialog).starts_with("Map, selection or client data changed."),
                "Place was not refused as stale: " + status(dialog)
            );
            check(
                map.getTileCount() == baseline && queue.getSize() == 1 && queue.getCurrentIndex() == 1
                    && map.getChangeTracker().getGeneration() == redoneRevision && sentinelKept(fixture)
                    && rme::procedural::snapshotTilesEqual(map.getTile(at), original.get()),
                "Stale Place changed the redone map or history"
            );
            report << "I77_UNDO_REDO_STALE_PASS\n";
        });
    }

    void cancelledOrdering(std::ostream& report)
    {
        static std::atomic_bool ready = false;
        static std::atomic_bool finished = false;
        static std::binary_semaphore stopped(0);
        static std::binary_semaphore release(0);
        static std::atomic_bool workerTimedOut = false;
        static std::atomic_bool stopSignalled = false;
        const auto fixture = openMap(100);
        TerrainGeneratorDialog dialog(g_gui.root);
        configure(dialog, 100, false);
        modal(dialog, report, [&] {
            previewMs(dialog);
            const auto first = TerrainBenchmarkProbe::fingerprint(dialog);
            setSeed(dialog, 1730);
            rme::procedural::testing::setSurfaceWorkerCompletionProbe(+[](std::stop_token token) {
                const std::stop_callback signal(token, [] {
                    stopSignalled.store(true);
                    stopped.release();
                });
                ready.store(true);
                workerTimedOut.store(!release.try_acquire_for(30s));
                // A finishes well after its release, so a Cancel that returned without joining A sees it unfinished.
                std::this_thread::sleep_for(500ms);
                finished.store(true);
            });
            click(dialog, "terrain-preview");
            waitFor([&] { return ready.load(); });
            check(!finished.load() && !previewIdle(dialog), "A escaped the completion gate");

            // Static: the queued callback must not borrow locals of a scenario that may unwind first.
            static std::atomic_bool bStarted = false;
            static std::atomic_bool aFinishedBeforeB = false;
            wxTheApp->CallAfter([&dialog] {
                aFinishedBeforeB = finished.load();
                setSeed(dialog, 1729);
                click(dialog, "terrain-preview");
                bStarted = true;
            });
            std::jthread unblock([] {
                if (stopped.try_acquire_for(10s)) {
                    release.release();
                }
            });
            click(dialog, "terrain-cancel");
            // Read before the helper is joined: only a Cancel that joined A can see A finished here.
            const bool drainedAtCancel
                = finished.load() && !workerTimedOut.load() && !bStarted && status(dialog).starts_with("Preview cancelled.");
            unblock.join();
            waitFor([&] { return bStarted && previewIdle(dialog); });
            // The order "A delivers after B was published" cannot occur: Cancel requests stop on A's worker (the gate
            // saw the stop token), joins it before returning, and B is a new preparation that does not share A's task.
            check(drainedAtCancel && stopSignalled.load(), "Cancel did not stop and join A before returning to the event loop");
            check(
                aFinishedBeforeB && button(dialog, "terrain-place").IsEnabled() && TerrainBenchmarkProbe::fingerprint(dialog) == first,
                "Cancelled A replaced B"
            );
            // Keep the event loop and preview timer running after B is published: nothing from A may arrive later.
            const auto published = TerrainBenchmarkProbe::fingerprint(dialog);
            pause(3000);
            check(
                previewIdle(dialog) && button(dialog, "terrain-place").IsEnabled()
                    && TerrainBenchmarkProbe::fingerprint(dialog) == published && status(dialog).find("cancelled") == std::string::npos,
                "B changed after it was published"
            );
            unchanged(fixture, "I77 ordering");
            report << "I77_CANCELLED_PREVIEW_ORDER_PASS\n";
        });
        rme::procedural::testing::setSurfaceWorkerCompletionProbe(nullptr);
    }

    void run()
    {
        std::ofstream report("robustness-probe.tsv");
        report << std::unitbuf;
        try {
            check(std::filesystem::is_regular_file(".g8-robustness-probe"), "Private robustness marker required");
            std::string scenario;
            check(bool(std::ifstream("robustness-case.txt") >> scenario), "Missing robustness case");
            const std::array<std::pair<const char*, void (*)(std::ostream&)>, 10> scenarios {{
                {"R1", cancelStages},
                {"R3", closeDuring},
                {"R4", cancelCycles},
                {"R5", areaLimit},
                {"R9", controlledFailures},
                {"R11", stale},
                {"I77-progress", progress},
                {"I77-place", atomicPlace},
                {"I77-stale-history", staleHistory},
                {"I77-ordering", cancelledOrdering},
            }};
            const auto found = std::ranges::find(scenarios, scenario, [](const auto& entry) { return std::string(entry.first); });
            check(found != scenarios.end(), "Unknown robustness case " + scenario);
            found->second(report);
            if (auto* editor = g_gui.GetCurrentEditor()) {
                editor->map.clearChanges();
            }
            report << "DONE\n";
            g_gui.root->Close(true);
        } catch (const std::exception& error) {
            report << "FAILED\t" << error.what() << '\n';
            report.close();
            std::_Exit(9);
        }
    }

    class RobustnessModule final : public wxModule {
    public:
        bool OnInit() override
        {
            wxTheApp->Bind(wxEVT_IDLE, &RobustnessModule::idle, this);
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
            wxTheApp->Unbind(wxEVT_IDLE, &RobustnessModule::idle, this);
            wxTheApp->CallAfter([] { run(); });
        }

    private:
        wxDECLARE_DYNAMIC_CLASS(RobustnessModule);
    };
    wxIMPLEMENT_DYNAMIC_CLASS(RobustnessModule, wxModule);
} // namespace

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ui/dialogs/terrain_generator_dialog.h"
#include "ui/gui.h"
#include "ui/gui_ids.h"
#include "ui/main_frame.h"
#include "ui/main_menubar.h"
#include "procedural_gui_probe.h"
#include "procedural_probe_warnings.h"

#include <wx/choice.h>
#include <wx/textctrl.h>
#include <cstdlib>
#include <fstream>

// Reuse the existing private probe access to observe the exact selected diff size.
struct TerrainBenchmarkProbe {
    static size_t changedTiles(const TerrainGeneratorDialog& dialog)
    {
        return dialog.prepared_.value().preview.getChanges().size();
    }

    static std::vector<Position> plannedDoors(const TerrainGeneratorDialog& dialog)
    {
        std::vector<Position> doors;
        const auto append = [&](const auto& self, const rme::procedural::PreparedTerrain& prepared) -> void {
            const auto& plan = prepared.plan;
            const auto& region = plan.config.region;
            for (size_t i = 0; i < plan.doors.size(); ++i) {
                if (plan.doors[i]) {
                    doors.emplace_back(region.x + int(i % region.width), region.y + int(i / region.width), region.z);
                }
            }
            for (const auto* floor : {prepared.cave.get(), prepared.plateau.get()}) {
                if (floor) {
                    self(self, *floor);
                }
            }
        };
        append(append, dialog.prepared_.value());
        return doors;
    }
};

namespace procedural_g1_dialog_driver {
    using procedural_gui_probe::click;
    using procedural_gui_probe::field;
    using procedural_gui_probe::setSpin;

    inline void menu(int action)
    {
        auto* frame = g_gui.root;
        const int id = MAIN_FRAME_MENU + action;
        auto* item = frame->GetMenuBar()->FindItem(id);
        procedural_gui_probe::check(item != nullptr, std::format("Missing menu command {}", id));
        wxCommandEvent event(wxEVT_MENU, id);
        event.SetEventObject(frame->GetMenuBar());
        frame->GetEventHandler()->ProcessEvent(event);
    }

    // Let the observer timer return before entering the menu handler's modal loop.
    inline void openGenerator()
    {
        wxTheApp->CallAfter([] {
            try {
                menu(MenuBar::PROCEDURAL_TERRAIN);
            } catch (const std::exception& error) {
                std::ofstream("dialog-probe.log", std::ios::app) << "FAILED\t" << error.what() << '\n';
                std::_Exit(8);
            }
        });
    }

    inline TerrainGeneratorDialog* activeDialog()
    {
        for (auto* window : wxTopLevelWindows) {
            if (auto* dialog = dynamic_cast<TerrainGeneratorDialog*>(window); dialog && dialog->IsShown()) {
                return dialog;
            }
        }
        return nullptr;
    }

    inline bool previewRunning(wxWindow& dialog)
    {
        const auto status = field<wxWindow>(dialog, "terrain-status").GetLabel();
        return !procedural_gui_probe::button(dialog, "terrain-preview").IsEnabled()
            && (status.StartsWith("Generating candidate ") || status.StartsWith("Loading candidate "));
    }

    inline bool previewReady(wxWindow& dialog)
    {
        return procedural_gui_probe::button(dialog, "terrain-place").IsEnabled()
            && field<wxWindow>(dialog, "terrain-status").GetLabel().StartsWith("Selected #");
    }

    inline void setSide(wxWindow& dialog, int side)
    {
        setSpin(dialog, "terrain-width", side);
        setSpin(dialog, "terrain-height", side);
    }

    inline void setScope(wxWindow& dialog, bool selection)
    {
        auto& scope = field<wxChoice>(dialog, "terrain-scope");
        scope.SetSelection(selection ? 1 : 0);
        procedural_gui_probe::command(scope, wxEVT_CHOICE);
    }

    inline void setSeed(wxWindow& dialog, const wxString& seed)
    {
        auto& control = field<wxTextCtrl>(dialog, "terrain-seed");
        control.ChangeValue(seed);
        procedural_gui_probe::command(control, wxEVT_TEXT);
    }
} // namespace procedural_g1_dialog_driver

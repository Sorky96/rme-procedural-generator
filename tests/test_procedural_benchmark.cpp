// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/main.h"
#include "app/managers/version_manager.h"
#include "app/settings.h"
#include "editor/action_queue.h"
#include "editor/editor.h"
#include "editor/persistence/map_load_options.h"
#include "procedural_probe_warnings.h"
#include "ui/dialogs/style_learning_dialog.h"
#include "ui/dialogs/terrain_generator_dialog.h"
#include "ui/gui.h"
#include "ui/main_frame.h"

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/module.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <thread>

struct TerrainBenchmarkProbe {
    static void previewMetrics(const TerrainGeneratorDialog& dialog, std::ostream& report, bool several, bool reference) {
        const auto& candidate = dialog.candidates_.at(0);
        const auto& prepared = dialog.prepared_.value();
        // These are the two I61 log values, for collection and the selected candidate's rebuild.
        const auto rebuildMs = std::chrono::duration_cast<std::chrono::milliseconds>(dialog.preview_longest_step_).count();
        std::bitset<16> levels;
        const auto collect = [&](const auto& floor) {
            for (const auto& pos : floor.preview.getChanges()) levels.set(pos.z);
        };
        collect(prepared);
        if (prepared.cave) collect(*prepared.cave);
        for (auto* floor = prepared.plateau.get(); floor; floor = floor->plateau.get()) collect(*floor);
        if ((!several && levels.count() != 1) || (several && (!levels[6] || !levels[7] || !levels[8])))
            throw std::runtime_error(std::format("Unexpected written floors: {}", levels.to_string()));
        if (reference && !prepared.preserved.tiles)
            throw std::runtime_error("Reference rectangle did not preserve occupied content");
        report << std::format("result\t{}\t{}\t{}\t{}\t{}\t", prepared.memory.totalBytes, levels.count(),
            std::max(candidate.longestStepMs, uint64_t(rebuildMs)), candidate.seed, candidate.attempts);
        for (size_t i = 0; i < candidate.fingerprints.size(); ++i)
            report << std::format("{}{:016x}", i ? ":" : "", candidate.fingerprints[i]);
        report << '\n';
    }
};

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template<class T>
T& field(wxWindow& window, const char* name) {
    auto* control = dynamic_cast<T*>(wxWindow::FindWindowByName(name, &window));
    check(control != nullptr, std::format("Missing control {}", name));
    return *control;
}

void command(wxWindow& control, wxEventType type) {
    wxCommandEvent event(type, control.GetId());
    event.SetEventObject(&control);
    control.GetEventHandler()->ProcessEvent(event);
}

wxButton& button(wxWindow& window, const char* name) { return field<wxButton>(window, name); }
void click(wxWindow& window, const char* name) { command(button(window, name), wxEVT_BUTTON); }

void setSpin(wxWindow& window, const char* name, int value) {
    auto& spin = field<wxSpinCtrl>(window, name);
    spin.SetValue(value);
    command(spin, wxEVT_TEXT);
}

void setCheck(wxWindow& window, const char* name, bool value) {
    auto& checkbox = field<wxCheckBox>(window, name);
    checkbox.SetValue(value);
    command(checkbox, wxEVT_CHECKBOX);
}

template<class Predicate>
void waitFor(Predicate done) {
    const auto deadline = Clock::now() + 5min;
    while (!done()) {
        check(Clock::now() < deadline, "GUI operation timed out");
        wxYieldIfNeeded();
        std::this_thread::sleep_for(1ms);
    }
}

struct Memory {
    size_t workingSet = 0;
    size_t privateBytes = 0;
    size_t lifetimeWorkingSet = 0;
};

bool sample(Memory& memory) {
    PROCESS_MEMORY_COUNTERS_EX counters {};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)))
        return false;
    memory = {counters.WorkingSetSize, counters.PrivateUsage, counters.PeakWorkingSetSize};
    return true;
}

template<class Operation>
void measure(std::ostream& report, const char* phase, Operation operation) {
    Memory baseline, peak;
    bool sampled = true;
    std::jthread sampler([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            Memory reading;
            sampled &= sample(reading);
            peak.workingSet = std::max(peak.workingSet, reading.workingSet);
            peak.privateBytes = std::max(peak.privateBytes, reading.privateBytes);
            std::this_thread::sleep_for(1ms);
        }
    });
    check(sample(baseline), "Process memory baseline unavailable");
    const auto start = Clock::now();
    operation();
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    Memory end;
    const bool endpoint = sample(end);
    sampler.request_stop();
    sampler.join();
    check(sampled && endpoint, "Process memory sample unavailable");
    const auto newHigh = end.lifetimeWorkingSet > baseline.lifetimeWorkingSet ? end.lifetimeWorkingSet : 0;
    report << std::format("phase\t{}\t{:.3f}\t{}\t{}\n", phase, ms,
        std::max({baseline.workingSet, peak.workingSet, end.workingSet, newHigh}) - baseline.workingSet,
        std::max({baseline.privateBytes, peak.privateBytes, end.privateBytes}) - baseline.privateBytes);
}

void learn(std::ostream& report, int x, int y) {
    StyleLearningDialog dialog(g_gui.root);
    setSpin(dialog, "learn-x", x);
    setSpin(dialog, "learn-y", y);
    setSpin(dialog, "learn-width", 512);
    setSpin(dialog, "learn-height", 512);
    setCheck(dialog, "learn-permission", true);
    dialog.Show();
    measure(report, "learn", [&] {
        click(dialog, "learn-read");
        waitFor([&] { return button(dialog, "learn-read").IsEnabled(); });
        check(button(dialog, "learn-analyze").IsEnabled(),
            field<wxStaticText>(dialog, "learn-status").GetLabel().ToStdString());
        click(dialog, "learn-analyze");
        waitFor([&] { return button(dialog, "learn-read").IsEnabled(); });
    });
    check(button(dialog, "learn-save").IsEnabled(), field<wxStaticText>(dialog, "learn-status").GetLabel().ToStdString());
}

void benchmark(std::ostream& report) {
    int side = 0, seed = 0, x = 0, y = 0;
    bool several = false, reference = false;
    check(bool(std::ifstream("benchmark-case.txt") >> side >> seed >> several >> reference >> x >> y), "Invalid benchmark case");
    wxString error;
    std::vector<std::string> warnings;
    check(g_version.LoadVersion("1098-BlackTek", error, warnings), "Load client: " + error.ToStdString());
    MapLoadOptions options;
    options.selected_client_id = "1098-BlackTek";
    check(reference ? g_gui.LoadMap(FileName("reference.otbm"), options) : g_gui.NewMap(), "Open benchmark map");
    auto* editor = g_gui.GetCurrentEditor();
    check(editor != nullptr, "Benchmark editor missing");
    if (!reference) {
        editor->map.setWidth(std::max(512, side) + 200);
        editor->map.setHeight(std::max(512, side) + 200);
    } else {
        // M06 has a dense surface. Straddle a surface edge so Place can write
        // and the protection path also has existing tiles to preserve.
        const auto width = int(editor->map.getWidth()), height = int(editor->map.getHeight());
        y = (height - side) / 2;
        check(y >= 0 && width >= side, "M06 is smaller than the benchmark rectangle");
        const auto occupied = [&](int column) { return editor->map.getTile(Position(column, y + side / 2, 7)) != nullptr; };
        for (int column = side / 2; column < width - side / 2; ++column) {
            if (occupied(column) != occupied(column - 1)) {
                x = column - side / 2;
                break;
            }
        }
        check(x >= 0, "No M06 surface boundary in the benchmark row");
    }
    report << std::format("origin\t{}\t{}\n", x, y);
    const auto initialCount = editor->map.getTileCount();
    const auto initialRevision = editor->map.getChangeTracker().getGeneration();
    check(editor->actionQueue->getSize() == 0, "Expected fresh Undo history");
    g_settings.setInteger(Config::UNDO_MEM_SIZE, 8192);
    g_settings.setInteger(Config::UNDO_SIZE, 400);

    TerrainGeneratorDialog dialog(g_gui.root);
    auto& style = field<wxChoice>(dialog, "terrain-style");
    style.SetSelection(1);
    command(style, wxEVT_CHOICE);
    setSpin(dialog, "terrain-candidate-count", 1);
    setSpin(dialog, "terrain-x", x);
    setSpin(dialog, "terrain-y", y);
    setSpin(dialog, "terrain-width", side);
    setSpin(dialog, "terrain-height", side);
    setSpin(dialog, "terrain-plateau-percent", 0);
    setSpin(dialog, "terrain-path-length", several ? 40 : 0);
    setSpin(dialog, "terrain-building-density", several ? 30 : 0);
    // This density is per 65,536 cells and rounds down. Give 100x100
    // enough density to request an entrance as well.
    setSpin(dialog, "terrain-cave-entrances", several ? (side == 100 ? 10 : 4) : 0);
    setCheck(dialog, "terrain-walls", several);
    setCheck(dialog, "terrain-building-storeys", several);
    setCheck(dialog, "terrain-repair", true);
    field<wxTextCtrl>(dialog, "terrain-seed").SetValue(wxString::FromUTF8(std::to_string(seed)));

    wxTheApp->CallAfter([&] {
        const auto status = [&] { return field<wxStaticText>(dialog, "terrain-status").GetLabel().ToStdString(); };
        const auto unchanged = [&] {
            check(editor->map.getTileCount() == initialCount && editor->actionQueue->getSize() == 0 &&
                editor->map.getChangeTracker().getGeneration() == initialRevision, "Preview or refusal changed map/history");
        };
        try {
            wxYieldIfNeeded();
            measure(report, "preview", [&] {
                click(dialog, "terrain-preview");
                waitFor([&] { return button(dialog, "terrain-preview").IsEnabled(); });
            });
            unchanged();
            if (!button(dialog, "terrain-place").IsEnabled()) {
                const auto message = status();
                if (side == 2000 && (message.contains("too large") || message.contains("memory"))) {
                    report << "REFUSED\t" << message << '\n';
                    dialog.EndModal(wxID_CANCEL);
                    return;
                }
                throw std::runtime_error(message);
            }
            TerrainBenchmarkProbe::previewMetrics(dialog, report, several, reference);
            measure(report, "place", [&] { click(dialog, "terrain-place"); });
            if (dialog.GetReturnCode() != wxID_OK) {
                unchanged();
                const auto message = status();
                if (side == 2000 && (message.contains("too large") || message.contains("memory"))) {
                    report << "REFUSED\t" << message << '\n';
                    dialog.EndModal(wxID_CANCEL);
                    return;
                }
                throw std::runtime_error(message);
            }
        } catch (const std::exception& failure) {
            report << "FAILED\t" << failure.what() << '\n';
            if (dialog.IsModal()) dialog.EndModal(wxID_CANCEL);
        }
    });
    if (dialog.ShowModal() != wxID_OK) {
        editor->map.clearChanges();
        return;
    }
    check(editor->actionQueue->getSize() == 1, "Place must add exactly one Undo step");
    const auto placedCount = editor->map.getTileCount();
    measure(report, "undo", [&] { check(editor->actionQueue->undo(), "Undo failed"); });
    check(editor->map.getTileCount() == initialCount, "Undo tile count differs from input");
    measure(report, "redo", [&] { check(editor->actionQueue->redo(), "Redo failed"); });
    check(editor->map.getTileCount() == placedCount, "Redo tile count differs from Place");
    learn(report, std::min(x, int(editor->map.getWidth()) - 512), std::min(y, int(editor->map.getHeight()) - 512));
    editor->map.clearChanges();
    report << "PASS\n";
}

void run() {
    std::ofstream report("benchmark-probe.tsv");
    report << std::unitbuf;
    try {
        check(std::filesystem::is_regular_file(".g8-benchmark-probe"), "Private benchmark marker required");
        benchmark(report);
        g_gui.root->Close(true);
    } catch (const std::exception& error) {
        report << "FAILED\t" << error.what() << '\n';
        report.close();
        std::_Exit(9);
    }
}

class BenchmarkModule final : public wxModule {
public:
    bool OnInit() override { wxTheApp->Bind(wxEVT_IDLE, &BenchmarkModule::idle, this); return true; }
    void OnExit() override {}
    void idle(wxIdleEvent& event) {
        event.Skip();
        if (dismissStartupWarningsDialog()) return;
        if (!g_gui.root || !wxApp::IsMainLoopRunning() || !g_gui.root->IsEnabled()) return;
        wxTheApp->Unbind(wxEVT_IDLE, &BenchmarkModule::idle, this);
        wxTheApp->CallAfter([] { run(); });
    }
private:
    wxDECLARE_DYNAMIC_CLASS(BenchmarkModule);
};
wxIMPLEMENT_DYNAMIC_CLASS(BenchmarkModule, wxModule);
} // namespace

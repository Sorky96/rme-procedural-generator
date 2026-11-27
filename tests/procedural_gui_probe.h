// SPDX-License-Identifier: GPL-3.0-or-later
// Shared helpers for private application-entry probes that drive the Generate Area dialog.
#pragma once

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/spinctrl.h>
#include <wx/window.h>

// <windows.h> must come before <psapi.h>.
#include <windows.h>

#include <psapi.h>
#pragma comment(lib, "psapi.lib")

#include <algorithm>
#include <chrono>
#include <format>
#include <ostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace procedural_gui_probe {
    using Clock = std::chrono::steady_clock;
    using namespace std::chrono_literals;

    void check(bool condition, const std::string& message)
    {
        if (!condition) {
            throw std::runtime_error(message);
        }
    }

    template <class T>
    T& field(wxWindow& window, const char* name)
    {
        auto* control = dynamic_cast<T*>(wxWindow::FindWindowByName(name, &window));
        check(control != nullptr, std::format("Missing control {}", name));
        return *control;
    }

    void command(wxWindow& control, wxEventType type)
    {
        wxCommandEvent event(type, control.GetId());
        event.SetEventObject(&control);
        control.GetEventHandler()->ProcessEvent(event);
    }

    wxButton& button(wxWindow& window, const char* name)
    {
        return field<wxButton>(window, name);
    }
    void click(wxWindow& window, const char* name)
    {
        command(button(window, name), wxEVT_BUTTON);
    }

    void setSpin(wxWindow& window, const char* name, int value)
    {
        auto& spin = field<wxSpinCtrl>(window, name);
        spin.SetValue(value);
        command(spin, wxEVT_TEXT);
    }

    void setCheck(wxWindow& window, const char* name, bool value)
    {
        auto& checkbox = field<wxCheckBox>(window, name);
        checkbox.SetValue(value);
        command(checkbox, wxEVT_CHECKBOX);
    }

    template <class Predicate>
    void waitFor(Predicate done)
    {
        const auto deadline = Clock::now() + 5min;
        while (!done()) {
            check(Clock::now() < deadline, "GUI operation timed out");
            wxYieldIfNeeded();
            std::this_thread::sleep_for(1ms);
        }
        check(Clock::now() < deadline, "GUI operation timed out");
    }

    struct Memory {
        size_t workingSet = 0;
        size_t privateBytes = 0;
        size_t lifetimeWorkingSet = 0;
    };

    bool sample(Memory& memory)
    {
        PROCESS_MEMORY_COUNTERS_EX counters {};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) {
            return false;
        }
        memory = {counters.WorkingSetSize, counters.PrivateUsage, counters.PeakWorkingSetSize};
        return true;
    }

    template <class Operation>
    void measure(std::ostream& report, const char* phase, Operation operation)
    {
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
        report << std::format(
            "phase\t{}\t{:.3f}\t{}\t{}\n", phase, ms,
            std::max({baseline.workingSet, peak.workingSet, end.workingSet, newHigh}) - baseline.workingSet,
            std::max({baseline.privateBytes, peak.privateBytes, end.privateBytes}) - baseline.privateBytes
        );
    }
} // namespace procedural_gui_probe

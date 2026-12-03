// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/main.h"
#include "app/managers/version_manager.h"
#include "brushes/ground/ground_brush.h"
#include "editor/editor.h"
#include "editor/persistence/editor_persistence.h"
#include "game/item.h"
#include "map/tile.h"
#include "ui/dialogs/style_learning_dialog.h"
#include "ui/dialogs/terrain_generator_dialog.h"
#include "ui/gui.h"
#include "ui/main_frame.h"
#include "procedural/adapter/style_profile_store.h"
#include "procedural/core/copy_guard.h"
#include "procedural/core/terrain_preset.h"
#include "procedural_gui_probe.h"
#include "procedural_probe_warnings.h"

#include <wx/choice.h>
#include <wx/listbox.h>
#include <wx/listctrl.h>
#include <wx/module.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>

// This probe is linked separately from the benchmark and uses the same read-only access.
struct TerrainBenchmarkProbe {
    static void record(const TerrainGeneratorDialog& dialog, std::ostream& report, uint64_t seed)
    {
        const auto& candidate = dialog.candidates_.at(dialog.selected_candidate_.value());
        report << std::format("seed\t{}\t{}\tfingerprint\t", candidate.initialSeed, candidate.seed);
        for (const auto value : candidate.fingerprints) {
            report << std::format("{:016x}", value);
        }
        report << '\n';
        procedural_gui_probe::check(candidate.initialSeed == seed, "Wrong requested seed");
    }
};

namespace {
    using namespace procedural_gui_probe;
    using namespace rme::procedural;
    namespace fs = std::filesystem;

    constexpr auto Client = "1098-BlackTek";
    constexpr int Origin = 100;
    constexpr int Surface = 7;
    constexpr int DemoSide = 256;
    constexpr int SourceSide = 512;
    constexpr int SampleSide = 128;
    constexpr std::array Biomes {"Temperate", "Snow", "Desert", "Jungle", "Swamp"};
    constexpr std::array Presets {"temperate", "snow", "desert", "jungle", "swamp", "multi-floor"};
    constexpr std::array Profiles {"sample-temperate", "sample-snow"};

    std::string status(wxWindow& dialog, const char* name = "terrain-status")
    {
        return field<wxStaticText>(dialog, name).GetLabel().ToStdString();
    }

    void choose(wxWindow& dialog, const char* name, const char* value)
    {
        auto& choice = field<wxChoice>(dialog, name);
        check(choice.SetStringSelection(value), std::format("{} does not offer {}", name, value));
        command(choice, wxEVT_CHOICE);
    }

    Editor& editor()
    {
        auto* current = g_gui.GetCurrentEditor();
        check(current != nullptr, "Editor missing");
        return *current;
    }

    void newMap()
    {
        check(g_gui.NewMap(), "New map failed");
        editor().map.setWidth(1024);
        editor().map.setHeight(1024);
    }

    void closeMap()
    {
        editor().map.clearChanges();
        g_gui.CloseCurrentEditor();
    }

    void classifySnow(std::vector<KeyMapEntry>& mapping)
    {
        for (auto& entry : mapping) {
            if (entry.key == "snow") {
                entry.kind = StyleKind::Grass;
                entry.rule = "snow";
            }
        }
    }

    size_t groundRaster(const fs::path& output, int x, int y, int z, int side, bool snow = false)
    {
        const FloorBounds bounds {z, x, y, side, side};
        auto area = SemanticMap::create(std::span(&bounds, 1), {SourceSide * SourceSide});
        check(area.has_value(), "Cannot allocate ground raster");
        size_t count = 0;
        const auto& map = editor().map;
        for (int ty = y; ty < y + side; ++ty) {
            for (int tx = x; tx < x + side; ++tx) {
                const auto* tile = map.getTile(tx, ty, z);
                if (!tile || tile->empty()) {
                    continue;
                }
                ++count;
                auto key = noGroundKey;
                const auto* ground = tile->ground.get();
                if (ground && ground->typeExists() && !ground->isInvalidOTBMItem()) {
                    if (const auto* brush = ground->getGroundBrush()) {
                        const auto interned = area->internGroundKey(brush->getName());
                        check(interned.has_value(), "Cannot intern ground brush");
                        key = *interned;
                    }
                }
                check(area->set(tx, ty, z, key, 0).has_value(), "Invalid ground raster cell");
            }
        }
        if (count == 0) {
            return 0;
        }
        auto mapping = proposeKeyMap(area->groundKeys(), defaultKeyRules());
        if (snow) {
            classifySnow(mapping);
        }
        const auto raster = sampleClassRaster(*area, mapping);
        check(raster.has_value(), "Cannot project I53 ground classes");
        std::ofstream file(output, std::ios::binary);
        file << std::format("i53-raster/1 {} {}\n", side, side);
        file.write(reinterpret_cast<const char*>(raster->data()), std::streamsize(raster->size()));
        file.close();
        check(bool(file), "Cannot write ground raster");
        return count;
    }

    void openDemo()
    {
        MapLoadOptions options;
        options.selected_client_id = Client;
        check(g_gui.LoadMap(FileName(wxString(fs::absolute("demo.otbm").wstring())), options), "Saved demo failed to open");
    }

    void fingerprintDemoInputs(std::ostream& report)
    {
        const auto& map = editor().map;
        report << std::format("OTBM\t{}\t{}\t{}\n", int(map.getVersion().otbm), map.getWidth(), map.getHeight());
        for (int z = 0; z < 16; ++z) {
            const auto path = std::format("demo-z{:02}.raster", z);
            if (const auto count = groundRaster(path, Origin, Origin, z, DemoSide)) {
                report << std::format("FLOOR\t{}\t{}\n", z, count);
            }
        }
    }

    void area(TerrainGeneratorDialog& dialog, int side, const char* seed)
    {
        setSpin(dialog, "terrain-x", Origin);
        setSpin(dialog, "terrain-y", Origin);
        setSpin(dialog, "terrain-z", Surface);
        setSpin(dialog, "terrain-width", side);
        setSpin(dialog, "terrain-height", side);
        field<wxTextCtrl>(dialog, "terrain-seed").SetValue(seed);
    }

    void configure(TerrainGeneratorDialog& dialog, const char* biome, int side, const char* seed, bool multiFloor = false)
    {
        auto& style = field<wxChoice>(dialog, "terrain-style");
        style.SetSelection(1);
        command(style, wxEVT_CHOICE);
        choose(dialog, "terrain-biome", biome);
        check(status(dialog).starts_with(std::format("Biome {} applied", biome)), status(dialog));
        area(dialog, side, seed);
        setSpin(dialog, "terrain-candidate-count", 1);
        setSpin(dialog, "terrain-plateau-percent", 0);
        setSpin(dialog, "terrain-path-length", 40);
        setSpin(dialog, "terrain-building-density", 30);
        setSpin(dialog, "terrain-cave-entrances", multiFloor ? 10 : 0);
        setCheck(dialog, "terrain-walls", multiFloor);
        setCheck(dialog, "terrain-doors", multiFloor);
        setCheck(dialog, "terrain-building-storeys", multiFloor);
        setCheck(dialog, "terrain-building-dungeons", multiFloor);
        setCheck(dialog, "terrain-repair", true);
        if (multiFloor) {
            setSpin(dialog, "terrain-upper-floor-percent", 60);
            setSpin(dialog, "terrain-dungeon-percent", 60);
        }
    }

    bool preview(TerrainGeneratorDialog& dialog, std::ostream& report, uint64_t seed)
    {
        click(dialog, "terrain-preview");
        waitFor([&] { return button(dialog, "terrain-preview").IsEnabled(); });
        report << status(dialog) << '\n';
        if (!button(dialog, "terrain-place").IsEnabled()) {
            const auto& warnings = field<wxListCtrl>(dialog, "terrain-warnings");
            for (long row = 0; row < warnings.GetItemCount(); ++row) {
                if (warnings.GetItemText(row) == "Blocking") {
                    report << "BLOCKING\t" << warnings.GetItemText(row, 1).ToStdString() << '\n';
                }
            }
            return false;
        }
        TerrainBenchmarkProbe::record(dialog, report, seed);
        return true;
    }

    void findPlaceableSettings(TerrainGeneratorDialog& dialog, std::ostream& report, uint64_t seed, bool multiFloor)
    {
        struct Settings {
            int pathLength;
            int density;
            int fordLength;
        };
        constexpr std::array choices {
            Settings {40, 30, 0},    Settings {40, 30, 24},   Settings {80, 30, 64},
            Settings {160, 20, 128}, Settings {320, 12, 256}, Settings {400, 6, 256},
        };
        for (const auto& [length, density, ford] : choices) {
            // Keep the requested seed and biome. Increase access across water and rock
            // or reduce the number of buildings if the original density is unreachable.
            setSpin(dialog, "terrain-path-length", length);
            setSpin(dialog, "terrain-building-density", multiFloor ? std::max(density, 20) : density);
            setSpin(dialog, "terrain-ford-length", ford);
            setCheck(dialog, "terrain-rock-passes", ford > 0);
            if (preview(dialog, report, seed)) {
                report << std::format(
                    "SETTINGS\t{}\t{}\t{}\t{}\n", length, field<wxSpinCtrl>(dialog, "terrain-building-density").GetValue(), ford, ford > 0
                );
                return;
            }
        }
        throw std::runtime_error("No placeable settings at the fixed seed: " + status(dialog));
    }

    void generate(TerrainGeneratorDialog& dialog, std::ostream& report, uint64_t seed, bool source)
    {
        std::exception_ptr error;
        wxTheApp->CallAfter([&] {
            try {
                if (source) {
                    findPlaceableSettings(dialog, report, seed, false);
                } else {
                    check(preview(dialog, report, seed), "Demo preview refused");
                }
                click(dialog, "terrain-place");
                check(dialog.GetReturnCode() == wxID_OK, "Place refused: " + status(dialog));
            } catch (...) {
                error = std::current_exception();
                if (dialog.IsModal()) {
                    dialog.EndModal(wxID_CANCEL);
                }
            }
        });
        const auto result = dialog.ShowModal();
        if (error) {
            std::rethrow_exception(error);
        }
        check(result == wxID_OK, "Place did not accept the dialog");
    }

    void learn(const fs::path& styles, const char* name, bool snow)
    {
        StyleLearningDialog dialog(g_gui.root);
        std::exception_ptr error;
        wxTheApp->CallAfter([&] {
            try {
                setCheck(dialog, "learn-permission", true);
                setCheck(dialog, "learn-protect", false);
                setSpin(dialog, "learn-z", Surface);
                setSpin(dialog, "learn-width", SampleSide);
                setSpin(dialog, "learn-height", SampleSide);
                for (const int offset : {0, 2 * SampleSide}) {
                    setSpin(dialog, "learn-x", Origin + offset);
                    setSpin(dialog, "learn-y", Origin + offset);
                    click(dialog, "learn-read");
                    waitFor([&] { return button(dialog, "learn-read").IsEnabled(); });
                    check(button(dialog, "learn-add-sample").IsEnabled(), "Read failed: " + status(dialog, "learn-status"));
                    if (snow) {
                        // In the Snow biome, walkable snow occupies the primary land class.
                        auto& text = field<wxTextCtrl>(dialog, "learn-mapping");
                        auto mapping = parseKeyMap(text.GetValue().ToStdString());
                        check(mapping.has_value(), "Cannot parse the proposed snow mapping");
                        classifySnow(*mapping);
                        const auto serialized = serializeKeyMap(*mapping);
                        check(serialized.has_value(), "Cannot serialize the snow mapping");
                        text.SetValue(wxstr(*serialized));
                    }
                    click(dialog, "learn-add-sample");
                }
                check(field<wxListBox>(dialog, "learn-samples").GetCount() == 2, "Expected two samples");
                click(dialog, "learn-analyze");
                waitFor([&] { return button(dialog, "learn-analyze").IsEnabled(); });
                check(button(dialog, "learn-save").IsEnabled(), "Analyze failed: " + status(dialog, "learn-status"));
                field<wxTextCtrl>(dialog, "learn-name").SetValue(name);
                click(dialog, "learn-save");
                check(fs::is_regular_file(styles / (std::string(name) + ".profile")), "Save failed: " + status(dialog, "learn-status"));
                if (dialog.IsModal()) {
                    dialog.EndModal(wxID_OK);
                }
            } catch (...) {
                error = std::current_exception();
                if (dialog.IsModal()) {
                    dialog.EndModal(wxID_CANCEL);
                }
            }
        });
        dialog.ShowModal();
        if (error) {
            std::rethrow_exception(error);
        }
        // The published samples predate ground-class palettes and exemplars. Reproduce their original inputs
        // after exercising the current Learn and Save workflow on the synthetic sources.
        const auto path = styles / (std::string(name) + ".profile");
        std::ifstream input(path, std::ios::binary);
        const std::string text(std::istreambuf_iterator<char> {input}, {});
        input.close();
        auto profile = parseProfile(text);
        check(profile && profile->exemplar, "Cannot read the learned sample profile and its exemplar");
        profile->exemplar.reset();
        profile->groundDecor = {};
        const auto legacy = serializeProfile(*profile);
        check(legacy.has_value(), "Cannot serialize the published profile inputs");
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(legacy->data(), std::streamsize(legacy->size()));
        output.close();
        check(output.good(), "Cannot write the published profile inputs");
    }

    void loadPreset(TerrainGeneratorDialog& dialog, const fs::path& styles, const char* name)
    {
        const auto filename = std::string(name) + std::string(terrainPresetExtension);
        check(readTerrainPreset(styles / "presets" / filename).has_value(), std::format("Core refused preset {}", name));
        choose(dialog, "terrain-preset", name);
        check(status(dialog) == std::format("Preset \"{}\" loaded. Press Preview to generate.", name), status(dialog));
    }

    void loadProfile(TerrainGeneratorDialog& dialog, const char* name)
    {
        choose(dialog, "terrain-profile", name);
        check(field<wxChoice>(dialog, "terrain-profile").GetStringSelection() == name, status(dialog));
        check(status(dialog).find("Not usable") == std::string::npos, status(dialog));
    }

    void savePresets(std::ostream& report)
    {
        newMap();
        for (size_t i = 0; i < Presets.size(); ++i) {
            TerrainGeneratorDialog dialog(g_gui.root);
            dialog.Show();
            const bool multiFloor = i == Biomes.size();
            configure(dialog, multiFloor ? Biomes.front() : Biomes[i], DemoSide, "1729", multiFloor);
            if (multiFloor) {
                loadProfile(dialog, Profiles.front());
                // Applying a learned profile may change the construction settings.
                setSpin(dialog, "terrain-building-density", 30);
                setSpin(dialog, "terrain-ruin-percent", 0);
                setCheck(dialog, "terrain-walls", true);
            }
            report << "SAVE_PRESET\t" << Presets[i] << '\n';
            findPlaceableSettings(dialog, report, 1729, multiFloor);
            field<wxTextCtrl>(dialog, "terrain-preset-name").SetValue(Presets[i]);
            click(dialog, "terrain-preset-save");
            check(status(dialog).starts_with(std::format("Preset \"{}\" saved", Presets[i])), status(dialog));
        }
        closeMap();
    }

    using TileState = std::vector<uint32_t>;

    TileState tileState(const Tile* tile)
    {
        if (!tile || tile->empty()) {
            return {};
        }
        check(!tile->creature && !tile->spawn, "Unexpected creature or spawn in generated area");
        TileState state {tile->getMapFlags(), tile->getHouseID()};
        const auto append = [&](const Item* item) {
            if (!item) {
                state.push_back(0);
                return;
            }
            check(!item->isComplex(), "Unexpected item attributes in generated area");
            state.push_back(item->getID());
            state.push_back(item->getSubtype());
        };
        append(tile->ground.get());
        for (const auto& item : tile->items) {
            append(item.get());
        }
        return state;
    }

    void forDemoArea(auto visit)
    {
        for (int z = 0; z < 16; ++z) {
            for (int y = Origin; y < Origin + DemoSide; ++y) {
                for (int x = Origin; x < Origin + DemoSide; ++x) {
                    visit(Position(x, y, z));
                }
            }
        }
    }

    void demo(const fs::path& styles, std::ostream& report)
    {
        newMap();
        {
            TerrainGeneratorDialog dialog(g_gui.root);
            loadPreset(dialog, styles, Presets.back());
            check(field<wxChoice>(dialog, "terrain-profile").GetStringSelection() == Profiles.front(), "Demo preset lost the profile");
            area(dialog, DemoSide, "1729");
            report << "DEMO\n";
            generate(dialog, report, 1729, false);
        }

        std::vector<TileState> before;
        std::array<size_t, 16> floors {};
        forDemoArea([&](const Position& p) {
            before.push_back(tileState(editor().map.getTile(p)));
            floors[p.z] += !before.back().empty();
        });
        check(floors[6] && floors[7] && floors[8], "Demo must write a storey, surface and cave floor");
        const auto filename = FileName(wxString(fs::absolute("demo.otbm").wstring()));
        check(EditorPersistence::saveMap(editor(), filename, false), "Demo save failed");
        closeMap();
        openDemo();
        size_t index = 0;
        forDemoArea([&](const Position& p) {
            if (before[index++] != tileState(editor().map.getTile(p))) {
                throw std::runtime_error(std::format("Demo round-trip mismatch at {},{},{}", p.x, p.y, p.z));
            }
        });
        report << std::format("ROUNDTRIP\t{}\t{}\t{}\n", floors[6], floors[7], floors[8]);
        fingerprintDemoInputs(report);
        closeMap();
    }

    void verifyInstalled(const fs::path& styles, const ClientAssetIds& ids, std::ostream& report)
    {
        const auto scan = scanStyleProfiles(styles, ids);
        check(
            scan.exists && !scan.unreadable && !scan.offer.otherClient && !scan.offer.otherAssets && !scan.offer.notUsable
                && scan.offer.problems.empty() && scan.offer.offered.size() == Profiles.size(),
            "Installed styles were not offered cleanly"
        );
        newMap();
        for (const auto* name : Presets) {
            TerrainGeneratorDialog dialog(g_gui.root);
            dialog.Show();
            for (const auto* profile : Profiles) {
                loadProfile(dialog, profile);
            }
            choose(dialog, "terrain-profile", "Built-in (manual settings)");
            loadPreset(dialog, styles, name);
            setSpin(dialog, "terrain-x", Origin);
            setSpin(dialog, "terrain-y", Origin);
            setSpin(dialog, "terrain-z", Surface);
            report << "PRESET\t" << name << '\n';
            check(preview(dialog, report, 1729), std::format("Installed preset {} refused", name));
        }
        closeMap();
    }

    void run()
    {
        std::ofstream report("samples-probe.tsv");
        report << std::unitbuf;
        try {
            check(fs::is_regular_file(".g9-samples-probe"), "Private sample marker required");
            wxString error;
            std::vector<std::string> warnings;
            const bool loaded = g_version.LoadVersion(Client, error, warnings);
            check(loaded, "Load client: " + error.ToStdString());
            const auto ids = loadedClientAssetIds();
            check(ids && ids->client == Client, "Expected 10.98 client assets");
            report << std::format("ASSETS\t{}\t{}\t{}\n", ids->client, ids->otbSha256, ids->datSha256);
            g_settings.setInteger(Config::UNDO_MEM_SIZE, 8192);
            const auto styles = styleProfileDirectory();
            if (fs::is_regular_file(".g9-check-map")) {
                openDemo();
                fingerprintDemoInputs(report);
                closeMap();
            } else if (fs::is_regular_file(".g9-verify-installed")) {
                verifyInstalled(styles, *ids, report);
            } else {
                check(!fs::exists(styles), "Generation requires an empty private styles folder");
                for (size_t i = 0; i < Profiles.size(); ++i) {
                    const char* seed = i == 0 ? "1729" : "1730";
                    report << "SOURCE\t" << Profiles[i] << '\n';
                    newMap();
                    {
                        TerrainGeneratorDialog dialog(g_gui.root);
                        configure(dialog, Biomes[i], SourceSide, seed);
                        generate(dialog, report, 1729 + i, true);
                    }
                    const bool snow = i == 1;
                    learn(styles, Profiles[i], snow);
                    for (size_t sample = 0; sample < 2; ++sample) {
                        const int coordinate = Origin + int(sample) * 2 * SampleSide;
                        check(
                            groundRaster(
                                std::format("{}-{}.raster", Profiles[i], sample + 1), coordinate, coordinate, Surface, SampleSide, snow
                            ) > 0,
                            "Empty learning sample"
                        );
                    }
                    closeMap();
                }
                if (!fs::is_regular_file(".g9-sources-only")) {
                    savePresets(report);
                    demo(styles, report);
                }
            }
            report << "DONE\n";
            g_gui.root->Close(true);
        } catch (const std::exception& error) {
            report << "FAILED\t" << error.what() << '\n';
            report.close();
            std::_Exit(9);
        }
    }

    class SamplesModule final : public wxModule {
    public:
        bool OnInit() override
        {
            wxTheApp->Bind(wxEVT_IDLE, &SamplesModule::idle, this);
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
            wxTheApp->Unbind(wxEVT_IDLE, &SamplesModule::idle, this);
            wxTheApp->CallAfter([] { run(); });
        }
        wxDECLARE_DYNAMIC_CLASS(SamplesModule);
    };

    wxIMPLEMENT_DYNAMIC_CLASS(SamplesModule, wxModule);
} // namespace

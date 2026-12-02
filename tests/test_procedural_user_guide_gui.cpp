/* SPDX-License-Identifier: GPL-3.0-or-later */
// Linked into a private RME executable by g9_user_guide_dry_run.py.
#include "app/main.h"
#include "app/managers/version_manager.h"
#include "app/settings.h"
#include "editor/editor.h"
#include "game/item.h"
#include "map/tile.h"
#include "ui/welcome/startup_button.h"
#include "ui/welcome/startup_list_box.h"
#include "ui/welcome_dialog.h"
#include "procedural_g1_dialog_driver.h"

#include <wx/bookctrl.h>
#include <wx/dcmemory.h>
#include <wx/dcscreen.h>
#include <wx/imagpng.h>
#include <wx/listctrl.h>
#include <wx/modalhook.h>
#include <wx/module.h>
#include <wx/msgdlg.h>
#include <wx/propgrid/propgrid.h>
#include <wx/tooltip.h>
#include <wx/treectrl.h>

#include <dwmapi.h>
#include <filesystem>
#include <optional>
#include <png.h>
#include <vector>
#pragma comment(lib, "dwmapi.lib")

namespace {
    using namespace procedural_gui_probe;
    namespace driver = procedural_g1_dialog_driver;
    namespace fs = std::filesystem;
    constexpr int Origin = 500;
    constexpr int Side = 192;
    constexpr int CandidateCount = 3;
    constexpr auto FrameInterval = 500ms;

    void fail(std::string_view message)
    {
        std::ofstream("user-guide.tsv", std::ios::app) << "FAIL\t" << message << '\n';
        std::_Exit(9);
    }

    void stage(std::string_view label)
    {
        std::ofstream("user-guide.tsv", std::ios::app) << label << '\n';
    }

    Map& map()
    {
        auto* editor = g_gui.GetCurrentEditor();
        check(editor != nullptr, "No current map");
        return editor->map;
    }

    wxBitmap screenBitmap(const RECT& bounds)
    {
        DwmFlush();
        wxBitmap bitmap(bounds.right - bounds.left, bounds.bottom - bounds.top, 24);
        wxMemoryDC dc(bitmap);
        wxScreenDC screen;
        check(dc.Blit(0, 0, bitmap.GetWidth(), bitmap.GetHeight(), &screen, bounds.left, bounds.top), "Cannot capture editor window");
        dc.SelectObject(wxNullBitmap);
        return bitmap;
    }

    RECT captureBounds(HWND window)
    {
        RECT bounds {};
        check(
            SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))), "Cannot measure editor window"
        );
        InflateRect(&bounds, -6, -6); // Exclude the transparent rounded corners.
        return bounds;
    }

    void redactWindow(wxImage& image, const RECT& bounds, const wxWindow& window)
    {
        const auto area = window.GetScreenRect();
        const wxRect target(area.x - bounds.left, area.y - bounds.top, area.width, area.height);
        const auto colour = window.GetBackgroundColour();
        image.SetRGB(target.Intersect(wxRect(0, 0, image.GetWidth(), image.GetHeight())), colour.Red(), colour.Green(), colour.Blue());
    }

    // Windows in `redact` are painted over with their background colour, so machine-local paths stay out of the guide.
    void capture(HWND hwnd, const char* name, bool native = false, std::initializer_list<wxWindow*> redact = {})
    {
        if (!native) {
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            SetActiveWindow(hwnd);
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            // Wait for the Windows show animation to finish before copying the window.
            std::this_thread::sleep_for(350ms);
        }
        const auto bounds = captureBounds(hwnd);
        auto bitmap = screenBitmap(bounds);
        if (!native) {
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        auto image = bitmap.ConvertToImage();
        for (auto* window : redact) {
            redactWindow(image, bounds, *window);
        }
        const auto* pixels = image.GetData();
        check(
            pixels
                && std::any_of(
                    pixels + 3, pixels + 3 * image.GetWidth() * image.GetHeight(),
                    [first = pixels[0]](unsigned char color) { return color != first; }
                ),
            "Captured a blank dialog"
        );
        image.SetOption(wxIMAGE_OPTION_PNG_COMPRESSION_LEVEL, 9);
        check(
            image.SaveFile(wxString::FromUTF8(std::format("screenshots/{}.png", name)), wxBITMAP_TYPE_PNG),
            std::format("Cannot save {}", name)
        );
    }

    void capture(wxWindow& window, const char* name, std::initializer_list<wxWindow*> redact = {})
    {
        window.Update();
        capture(static_cast<HWND>(window.GetHandle()), name, false, redact);
    }

    bool releaseCapture()
    {
        return fs::is_regular_file(".g9-release-media");
    }

    // Sample the main window and its visible dialogs during each safe workflow step.
    // The native file pickers and the client-path edit are skipped because they show local paths.
    void record(std::string_view caption, const wxWindow* dialog = nullptr, const wxWindow* redact = nullptr)
    {
        if (!releaseCapture()) {
            return;
        }
        static auto frame = std::distance(fs::directory_iterator("release-frames"), fs::directory_iterator());
        const wxWindow& window = dialog ? *dialog : *g_gui.root;
        const auto handle = static_cast<HWND>(window.GetHandle());
        constexpr UINT KeepGeometry = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
        check(SetWindowPos(handle, HWND_TOPMOST, 0, 0, 0, 0, KeepGeometry), "Cannot raise recording window");
        MONITORINFO monitor {sizeof(MONITORINFO)};
        check(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor), "Cannot measure recording viewport");
        const auto windowBounds = captureBounds(handle);
        RECT bounds {};
        check(IntersectRect(&bounds, &windowBounds, &monitor.rcWork), "Editor window is outside the recording viewport");
        auto next = Clock::now() + FrameInterval;
        for (int sample = 0; sample < 5; ++sample, next += FrameInterval) {
            waitFor([&] { return Clock::now() >= next; });
            auto image = screenBitmap(bounds).ConvertToImage();
            if (redact) {
                redactWindow(image, bounds, *redact);
            }
            constexpr int Width = 896;
            constexpr int Height = 540;
            constexpr int Footer = 36;
            const double scale = std::min(double(Width) / image.GetWidth(), double(Height - Footer) / image.GetHeight());
            const wxBitmap scaled(
                image.Scale(static_cast<int>(image.GetWidth() * scale), static_cast<int>(image.GetHeight() * scale), wxIMAGE_QUALITY_HIGH),
                24
            );
            wxBitmap output(Width, Height, 24);
            wxMemoryDC dc(output);
            dc.SetBackground(*wxBLACK_BRUSH);
            dc.Clear();
            dc.DrawBitmap(scaled, (Width - scaled.GetWidth()) / 2, (Height - Footer - scaled.GetHeight()) / 2);
            dc.SetTextForeground(*wxWHITE);
            dc.SetFont(wxFontInfo(13).Bold());
            dc.DrawText(wxString::FromUTF8(caption.data(), caption.size()), 16, Height - Footer + 6);
            dc.SelectObject(wxNullBitmap);
            auto rendered = output.ConvertToImage();
            rendered.SetOption(wxIMAGE_OPTION_PNG_FILTER, PNG_FILTER_NONE);
            check(
                rendered.SaveFile(wxString::FromUTF8(std::format("release-frames/{:04}.png", frame++)), wxBITMAP_TYPE_PNG),
                "Cannot save recording frame"
            );
        }
        check(SetWindowPos(handle, HWND_NOTOPMOST, 0, 0, 0, 0, KeepGeometry), "Cannot restore recording window order");
    }

    template <class Control>
    Control& child(wxWindow& window, int index = 0)
    {
        for (auto* element : window.GetChildren()) {
            if (auto* candidate = dynamic_cast<Control*>(element); candidate && index-- == 0) {
                return *candidate;
            }
        }
        throw std::runtime_error(std::format("Missing control in {}", window.GetLabel().ToStdString()));
    }

    void clickId(wxWindow& window, int id)
    {
        auto* target = window.FindWindow(id);
        check(target && target->IsEnabled(), std::format("Button {} is missing or disabled", id));
        command(*target, wxEVT_BUTTON);
    }

    void choose(wxChoice& control, const wxString& value)
    {
        check(control.SetStringSelection(value), "Missing choice " + value.ToStdString());
        command(control, wxEVT_CHOICE);
    }

    void page(wxBookCtrlBase& book, const wxString& title)
    {
        for (size_t i = 0; i < book.GetPageCount(); ++i) {
            if (book.GetPageText(i) == title) {
                book.SetSelection(i);
                return;
            }
        }
        throw std::runtime_error("Missing page " + title.ToStdString());
    }

    wxDialog& visibleDialog(const wxString& title)
    {
        for (auto* window : wxTopLevelWindows) {
            if (auto* dialog = dynamic_cast<wxDialog*>(window); dialog && dialog->IsShown() && dialog->GetTitle() == title) {
                return *dialog;
            }
        }
        throw std::runtime_error("Missing dialog " + title.ToStdString());
    }

    // Schedule input inside the same modal loop used by the normal menu or button.
    void driveModal(const wxString& title, auto input, auto open)
    {
        bool driven = false;
        wxTheApp->CallAfter([&] {
            try {
                input(visibleDialog(title));
                driven = true;
            } catch (const std::exception& error) {
                fail(error.what());
            }
        });
        open();
        check(driven, "Did not drive " + title.ToStdString());
    }

    template <class Control>
    Control* descendant(wxWindow& window, auto matches)
    {
        if (auto* control = dynamic_cast<Control*>(&window); control && matches(*control)) {
            return control;
        }
        for (auto* element : window.GetChildren()) {
            if (auto* control = descendant<Control>(*element, matches)) {
                return control;
            }
        }
        return nullptr;
    }

    template <class Control>
    Control* descendant(wxWindow& window)
    {
        return descendant<Control>(window, [](const auto&) { return true; });
    }

    wxTreeItemId findClient(wxTreeCtrl& tree, wxTreeItemId item)
    {
        if (item != tree.GetRootItem() && tree.GetItemText(item) == "1098-BlackTek") {
            return item;
        }
        wxTreeItemIdValue position;
        for (auto child = tree.GetFirstChild(item, position); child.IsOk(); child = tree.GetNextChild(item, position)) {
            if (auto found = findClient(tree, child); found.IsOk()) {
                return found;
            }
        }
        return {};
    }

    void preferences(wxDialog& dialog)
    {
        auto& book = child<wxBookCtrlBase>(dialog);
        page(book, "Client Version");
        auto* panel = book.GetCurrentPage();
        auto* choices = descendant<wxChoice>(*panel);
        check(choices, "Missing default client choice");
        choose(*choices, "1098-BlackTek");
        auto* tree = descendant<wxTreeCtrl>(*panel);
        check(tree, "Missing client tree");
        const auto client = findClient(*tree, tree->GetRootItem());
        check(client.IsOk(), "Missing 1098-BlackTek client entry");
        tree->EnsureVisible(client);
        tree->SelectItem(client);
        auto* properties = descendant<wxPropertyGrid>(*panel);
        check(properties && properties->GetProperty("clientPath"), "Missing Client Path");
        capture(dialog, "client-version");
        record("02  Select client 1098-BlackTek in Preferences", &dialog);
        const auto path = wxString((fs::absolute("client").wstring() + L"\\"));
        check(properties->ChangePropertyValue("clientPath", path), "Client Path was not accepted");
        check(
            properties->GetPropertyValueAsString("metadataFile") == "Tibia.dat"
                && properties->GetPropertyValueAsString("spritesFile") == "Tibia.spr",
            "Unexpected client asset filenames"
        );
        clickId(dialog, wxID_OK);
        check(!dialog.IsShown(), "Preferences did not close");
    }

    void newMapFromWelcome()
    {
        auto* welcome = descendant<WelcomeDialog>(visibleDialog("OTAcademy Map Editor"));
        check(welcome, "Welcome screen did not open");
        capture(*welcome, "welcome");
        record("01  Launch Remere's Map Editor Redux", welcome);
        driveModal("Preferences", preferences, [&] { clickId(*welcome, wxID_PREFERENCES); });
        clickId(*welcome, wxID_NEW);
        waitFor([] {
            dismissStartupWarningsDialog();
            return g_gui.GetCurrentEditor() != nullptr;
        });
    }

    void installSamples()
    {
        const auto styles = fs::absolute("data/user/data/procedural/styles");
        driveModal(
            "Generate Terrain",
            [&](wxDialog& dialog) {
                page(field<wxBookCtrlBase>(dialog, "terrain-sections"), "Reference Style");
                const auto* tip = field<wxChoice>(dialog, "terrain-profile").GetToolTip();
                check(
                    tip && tip->GetTip().Contains(wxString(styles.generic_wstring())),
                    "Style profile tooltip does not show the local folder"
                );
                click(dialog, "terrain-cancel");
            },
            [] { driver::menu(MenuBar::PROCEDURAL_TERRAIN); }
        );
        const fs::path samples = "data/procedural/samples";
        fs::create_directories(styles / "presets");
        for (const auto& entry : fs::directory_iterator(samples)) {
            if (entry.path().extension() == ".profile") {
                fs::copy_file(entry, styles / entry.path().filename());
            }
        }
        fs::copy(samples / "presets", styles / "presets");
    }

    void importDemo()
    {
        driveModal(
            "Import Map",
            [](wxDialog& dialog) {
                auto& box = child<wxStaticBox>(dialog);
                child<wxTextCtrl>(box).ChangeValue("data/procedural/samples/demo.otbm");
                auto& offset = child<wxStaticBox>(dialog, 1);
                child<wxSpinCtrl>(offset).SetValue(0);
                child<wxSpinCtrl>(offset, 1).SetValue(0);
                choose(child<wxChoice>(child<wxStaticBox>(dialog, 2)), "Smart Merge");
                choose(child<wxChoice>(child<wxStaticBox>(dialog, 3)), "Merge");
                capture(dialog, "import-map");
                record("03  Import the shipped demo into a new map", &dialog);
                clickId(dialog, wxID_OK);
            },
            [] { driver::menu(MenuBar::IMPORT_MAP); }
        );
        check(map().getTile(Position(100, 100, 7)), "Imported demo surface is missing");
    }

    void learn(bool saveProfile)
    {
        driveModal(
            "Generate Terrain",
            [saveProfile](wxDialog& generator) {
                page(field<wxBookCtrlBase>(generator, "terrain-sections"), "Reference Style");
                driveModal(
                    "Learn from open map",
                    [saveProfile](wxDialog& dialog) {
                        setSpin(dialog, "learn-x", saveProfile ? Origin : 100);
                        setSpin(dialog, "learn-y", saveProfile ? Origin : 100);
                        setSpin(dialog, "learn-z", 7);
                        setSpin(dialog, "learn-width", saveProfile ? Side : 128);
                        setSpin(dialog, "learn-height", saveProfile ? Side : 128);
                        setCheck(dialog, "learn-permission", true);
                        click(dialog, "learn-read");
                        waitFor([&] { return button(dialog, "learn-read").IsEnabled(); });
                        check(!field<wxTextCtrl>(dialog, "learn-mapping").IsEmpty(), "Ground mapping is empty");
                        if (!saveProfile) {
                            capture(dialog, "learn-from-open-map");
                            record("04  Read a reference area from the shipped demo", &dialog);
                            clickId(dialog, wxID_CANCEL);
                            return;
                        }
                        field<wxTextCtrl>(dialog, "learn-name").SetValue("user-guide-style");
                        click(dialog, "learn-analyze");
                        waitFor([&] { return button(dialog, "learn-read").IsEnabled(); });
                        check(button(dialog, "learn-save").IsEnabled(), field<wxWindow>(dialog, "learn-status").GetLabel().ToStdString());
                        record("14  Analyze the reopened map and save a reusable style profile", &dialog);
                        click(dialog, "learn-save");
                        check(!dialog.IsShown(), "Save profile did not close the learning dialog");
                    },
                    [&] { click(generator, "terrain-learn"); }
                );
                if (saveProfile) {
                    check(
                        field<wxChoice>(generator, "terrain-profile").FindString("user-guide-style") != wxNOT_FOUND,
                        "The saved profile is missing from Style profile"
                    );
                }
                click(generator, "terrain-cancel");
            },
            [] { driver::menu(MenuBar::PROCEDURAL_TERRAIN); }
        );
    }

    // Record ground and item stacks, including empty cells, on each generated floor.
    std::vector<uint32_t> terrain()
    {
        std::vector<uint32_t> state;
        auto& current = map();
        for (int z : {6, 7, 8}) {
            for (int y = Origin; y < Origin + Side; ++y) {
                for (int x = Origin; x < Origin + Side; ++x) {
                    const auto* tile = current.getTile(Position(x, y, z));
                    state.push_back(tile && tile->ground ? tile->ground->getID() : 0);
                    state.push_back(tile ? static_cast<uint32_t>(tile->items.size()) : 0);
                    if (tile) {
                        for (const auto& item : tile->items) {
                            state.push_back(item->getID());
                        }
                    }
                }
            }
        }
        return state;
    }

    void generate(const std::vector<uint32_t>& before)
    {
        driveModal(
            "Generate Terrain",
            [&](wxDialog& dialog) {
                choose(field<wxChoice>(dialog, "terrain-preset"), "multi-floor");
                check(
                    field<wxChoice>(dialog, "terrain-profile").GetStringSelection() == "sample-temperate",
                    "Preset did not select the shipped style profile"
                );
                driver::setScope(dialog, false);
                setSpin(dialog, "terrain-x", Origin);
                setSpin(dialog, "terrain-y", Origin);
                setSpin(dialog, "terrain-z", 7);
                driver::setSide(dialog, Side);
                driver::setSeed(dialog, "1729");
                page(field<wxBookCtrlBase>(dialog, "terrain-sections"), "Advanced");
                setSpin(dialog, "terrain-candidate-count", CandidateCount);
                record("05  Configure the shipped multi-floor preset and sample-temperate profile", &dialog);
                click(dialog, "terrain-preview");
                record("05  Run Preview with three candidates", &dialog);
                waitFor([&] { return button(dialog, "terrain-preview").IsEnabled(); });

                auto& list = field<wxListCtrl>(dialog, "terrain-candidates");
                check(list.GetItemCount() == CandidateCount, field<wxWindow>(dialog, "terrain-status").GetLabel().ToStdString());
                long recommended = 0;
                while (recommended < list.GetItemCount() && !list.GetItemText(recommended).Contains("Recommended")) {
                    ++recommended;
                }
                check(recommended < list.GetItemCount(), "Gallery has no Recommended candidate");
                list.SetItemState(recommended, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
                list.EnsureVisible(recommended);
                waitFor([&] { return !driver::previewRunning(dialog); });
                check(driver::previewReady(dialog), field<wxWindow>(dialog, "terrain-status").GetLabel().ToStdString());
                auto& compare = field<wxChoice>(dialog, "terrain-compare");
                check(compare.GetCount() == CandidateCount, "Compare with did not list the other candidates");
                choose(compare, compare.GetString(1));
                capture(dialog, "generate-area");
                record("06  Compare the recommended candidate with another seed", &dialog);
                choose(compare, "None");
                check(terrain() == before, "Preview changed the map before Place");
                record("07  Place the recommended candidate on the map", &dialog);
                click(dialog, "terrain-place");
                check(!dialog.IsShown(), field<wxWindow>(dialog, "terrain-status").GetLabel().ToStdString());
            },
            [] { driver::menu(MenuBar::PROCEDURAL_TERRAIN); }
        );
    }

    void goToGeneratedArea()
    {
        driveModal(
            "Go To Position",
            [](wxDialog& dialog) {
                auto& box = child<wxStaticBox>(dialog);
                field<wxTextCtrl>(box, "X").ChangeValue("596");
                field<wxTextCtrl>(box, "Y").ChangeValue("596");
                field<wxTextCtrl>(box, "Z").ChangeValue("7");
                capture(dialog, "go-to-position");
                clickId(dialog, wxID_OK);
            },
            [] { driver::menu(MenuBar::GOTO_POSITION); }
        );
    }

    void captureFloors()
    {
        if (!releaseCapture()) {
            return;
        }
        g_settings.setInteger(Config::SHOW_ALL_FLOORS, 0);
        g_settings.setInteger(Config::HIDE_ITEMS_WHEN_ZOOMED, 0);
        constexpr int Center = Origin + Side / 2;
        std::optional<Position> storey;
        int closest = Side * Side;
        const auto& current = map();
        for (int y = Origin; y < Origin + Side; ++y) {
            for (int x = Origin; x < Origin + Side; ++x) {
                const int distance = (x - Center) * (x - Center) + (y - Center) * (y - Center);
                const Position position(x, y, 6);
                if (const auto* tile = current.getTile(position); distance < closest && tile && tile->ground) {
                    storey = position;
                    closest = distance;
                }
            }
        }
        check(storey.has_value(), "No upper storey to capture");
        for (int z : {6, 7, 8}) {
            g_gui.SetScreenCenterPosition(z == 6 ? *storey : Position(Center, Center, z));
            g_gui.SetCurrentZoom(z == 6 ? 0.75 : 7.0);
            const auto deadline = Clock::now() + FrameInterval;
            waitFor([&] { return Clock::now() >= deadline; });
            capture(*g_gui.root, std::format("floor-{}", z).c_str());
            record(std::format("08  Inspect the generated result on floor {}", z));
        }
        g_gui.SetScreenCenterPosition(Position(Center, Center, 7));
    }

    HWND nativeWindow(const wchar_t* title)
    {
        struct Search {
            std::wstring_view title;
            HWND result = nullptr;
        } search {title};
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM data) -> BOOL {
                auto& search = *reinterpret_cast<Search*>(data);
                wchar_t caption[128] {};
                GetWindowTextW(window, caption, std::size(caption));
                if (IsWindowVisible(window) && search.title == caption) {
                    search.result = window;
                    return FALSE;
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&search)
        );
        return search.result;
    }

    // Let the modal loop repaint the moved native dialog in front of its owner.
    bool readyForCapture(HWND window, Clock::time_point& captureAt)
    {
        if (captureAt == Clock::time_point {}) {
            MONITORINFO monitor {sizeof(MONITORINFO)};
            check(GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor), "Cannot find dialog monitor");
            check(
                SetWindowPos(
                    window, HWND_TOPMOST, monitor.rcWork.left + 24, monitor.rcWork.top + 24, 0, 0,
                    SWP_NOSIZE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW
                ),
                "Cannot position Windows dialog for capture"
            );
            captureAt = Clock::now() + 550ms;
        }
        return Clock::now() >= captureAt;
    }

    // The Windows picker owns a native message loop. The thread timer drives its
    // filename field and default button without global input or foreground focus.
    class FilePicker final {
    public:
        void pick(const wxString& expectedTitle, const fs::path& path, const char* image, auto open)
        {
            title = expectedTitle;
            file = fs::absolute(path);
            screenshot = image;
            accepted = false;
            deadline = Clock::now() + 10s;
            captureAt = {};
            active = this;
            check(SetTimer(nullptr, 0, 100, &FilePicker::tick) != 0, "Cannot start native dialog timer");
            open();
            active = nullptr;
            check(accepted, "File picker did not accept " + file.filename().string());
        }

    private:
        static void CALLBACK tick(HWND, UINT, UINT_PTR id, DWORD)
        {
            if (!active) {
                KillTimer(nullptr, id);
                return;
            }
            if (Clock::now() >= active->deadline) {
                fail("Timed out driving the Windows file picker");
            }
            try {
                if (const auto window = nativeWindow(active->title.wc_str()); window && !active->accepted) {
                    if (const auto ok = GetDlgItem(window, IDOK); ok && readyForCapture(window, active->captureAt)) {
                        HWND filename = nullptr;
                        EnumChildWindows(
                            window,
                            [](HWND child, LPARAM result) -> BOOL {
                                wchar_t className[32] {};
                                GetClassNameW(child, className, std::size(className));
                                if (IsWindowVisible(child) && std::wstring_view(className) == L"Edit") {
                                    *reinterpret_cast<HWND*>(result) = child;
                                    return FALSE;
                                }
                                return TRUE;
                            },
                            reinterpret_cast<LPARAM>(&filename)
                        );
                        check(filename && SetWindowTextW(filename, active->file.c_str()), "Cannot fill the picker File name");
                        UpdateWindow(filename);
                        if (active->screenshot) {
                            capture(window, active->screenshot, true);
                        }
                        active->accepted = true;
                        PostMessageW(window, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), reinterpret_cast<LPARAM>(ok));
                    }
                }
            } catch (const std::exception& error) {
                fail(error.what());
            }
        }

        static inline FilePicker* active = nullptr;
        wxString title;
        fs::path file;
        const char* screenshot = nullptr;
        Clock::time_point deadline;
        Clock::time_point captureAt;
        bool accepted = false;
    };

    class ExpectedMessages final : public wxModalDialogHook {
    public:
        ExpectedMessages()
        {
            Register();
        }
        ~ExpectedMessages() override
        {
            Unregister();
        }

        int Enter(wxDialog* dialog) override
        {
            if (dialog->GetTitle() == "Warnings") {
                stage("CLIENT_WARNINGS");
                drivePrompt(L"Warnings", wxID_OK, "client-load-warnings", dialog);
            }
            if (const auto* message = dynamic_cast<wxMessageDialog*>(dialog)) {
                if (message->GetTitle() == "Success" && message->GetMessage().Contains("0 tiles were discarded")) {
                    stage("IMPORT_SUCCESS");
                    drivePrompt(L"Success", IDOK, "import-success");
                } else if (message->GetTitle() == "Missing creatures") {
                    stage("DECLINED_CREATURE_IMPORT");
                    drivePrompt(L"Missing creatures", IDNO, "missing-creatures");
                } else {
                    fail(message->GetTitle().ToStdString() + ": " + message->GetMessage().ToStdString());
                }
            }
            return wxID_NONE;
        }

    private:
        static void drivePrompt(const wchar_t* caption, int button, const char* image, wxDialog* wxWindow = nullptr)
        {
            title = caption;
            answer = button;
            screenshot = image;
            wxPrompt = wxWindow;
            deadline = Clock::now() + 10s;
            captureAt = {};
            check(
                SetTimer(
                    nullptr, 0, 100,
                    [](HWND, UINT, UINT_PTR id, DWORD) {
                        if (Clock::now() >= deadline) {
                            fail("Timed out driving the Windows message dialog");
                        }
                        try {
                            if (const auto window = nativeWindow(title); window && readyForCapture(window, captureAt)) {
                                KillTimer(nullptr, id);
                                capture(window, screenshot, true);
                                if (wxPrompt) {
                                    clickId(*wxPrompt, answer);
                                } else if (const auto target = GetDlgItem(window, answer)) {
                                    PostMessageW(window, WM_COMMAND, MAKEWPARAM(answer, BN_CLICKED), reinterpret_cast<LPARAM>(target));
                                } else {
                                    // wxWidgets can use TaskDialogIndirect instead of MessageBox.
                                    constexpr UINT clickTaskDialogButton = WM_USER + 102;
                                    PostMessageW(window, clickTaskDialogButton, answer, 0);
                                }
                            }
                        } catch (const std::exception& error) {
                            fail(error.what());
                        }
                    }
                ) != 0,
                "Cannot start native message dialog timer"
            );
        }

        static inline const wchar_t* title = nullptr;
        static inline const char* screenshot = nullptr;
        static inline int answer = 0;
        static inline Clock::time_point deadline;
        static inline Clock::time_point captureAt;
        static inline wxDialog* wxPrompt = nullptr;
    };

    void resumeExport()
    {
        stage("REOPEN");
        auto& welcome = visibleDialog("OTAcademy Map Editor");
        FilePicker picker;
        picker.pick("Open map file", "user-guide.otbm", nullptr, [&] { clickId(welcome, wxID_OPEN); });
        auto* clients = descendant<StartupListBox>(welcome, [](const auto& list) {
            return list.GetItemCount() == 1 && list.GetItem(0)->primary_text == "1098-BlackTek";
        });
        check(clients, "Welcome screen did not show 1098-BlackTek as a configured client");
        clients->SetSelection(0);
        command(*clients, wxEVT_LISTBOX);
        auto* load = descendant<StartupButton>(welcome, [](const auto& button) { return button.GetLabel() == "Load Map"; });
        check(load && load->IsEnabled(), "Load Map is disabled for 1098-BlackTek");
        auto* recent = descendant<StartupListBox>(welcome, [](const auto& list) {
            return list.GetItemCount() > 0 && list.GetItem(0)->primary_text.Contains(".otbm");
        });
        check(recent, "Welcome screen did not list the saved map under Recent Maps");
        capture(welcome, "welcome-load", {recent});
        record("12  Reopen the saved OTBM with 1098-BlackTek", &welcome, recent);
        command(*load, wxEVT_BUTTON);
        waitFor([] { return g_gui.GetCurrentEditor() != nullptr; });
        const auto reopened = terrain();
        std::vector<uint32_t> placed(reopened.size());
        std::ifstream saved("placed-terrain.bin", std::ios::binary);
        check(
            saved.read(reinterpret_cast<char*>(placed.data()), placed.size() * sizeof(uint32_t)).good() && saved.peek() == EOF
                && placed == reopened && map().getTile(Position(100, 100, 7)),
            "Reopened terrain differs from saved map"
        );
        goToGeneratedArea();
        record("13  Check the reopened terrain against the saved result");
        stage("LEARN_FROM_GENERATED_MAP");
        learn(true);
        driver::menu(MenuBar::CLOSE);
        stage("G9_USER_GUIDE_GUI_PASS");
    }

    void run()
    {
        try {
            check(fs::is_regular_file(".g9-user-guide-probe"), "Private run marker missing");
            fs::create_directory("screenshots");
            if (releaseCapture()) {
                wxToolTip::Enable(false);
                g_gui.root->Maximize();
            }
            wxSetAssertHandler([](const wxString& file, int line, const wxString&, const wxString& condition, const wxString& message) {
                fail(std::format("{}:{}: {}: {}", file.ToStdString(), line, condition.ToStdString(), message.ToStdString()));
            });
            ExpectedMessages messages;
            if (fs::is_regular_file(".g9-user-guide-reopen")) {
                resumeExport();
                g_gui.root->Close(true);
                return;
            }
            stage("LAUNCH");
            newMapFromWelcome();
            check(
                map().getVersion().client == CLIENT_VERSION_1098 && g_version.GetCurrentVersionIDView() == "1098-BlackTek",
                "New Map did not open a 1098-BlackTek map"
            );
            installSamples();
            stage("IMPORT");
            importDemo();
            stage("LEARNING_DIALOG");
            learn(false);
            stage("GENERATE");
            const auto before = terrain();
            generate(before);
            const auto placed = terrain();
            check(placed != before, "Place produced no terrain");
            goToGeneratedArea();
            captureFloors();
            driver::menu(MenuBar::UNDO);
            check(terrain() == before && map().getTile(Position(100, 100, 7)), "Undo did not remove only generated terrain");
            record("09  Undo removes the generation in one step");
            driver::menu(MenuBar::REDO);
            check(terrain() == placed, "Redo did not restore placed terrain");
            record("10  Redo restores all generated floors");
            stage("EXPORT");
            FilePicker picker;
            picker.pick("Save...", "user-guide.otbm", nullptr, [] { driver::menu(MenuBar::SAVE); });
            for (const auto* name : {"user-guide.otbm", "user-guide-house.xml", "user-guide-spawn.xml"}) {
                check(fs::is_regular_file(name) && fs::file_size(name) > 0, std::format("Missing export {}", name));
            }
            record("11  Save user-guide.otbm with its house and spawn files");
            driver::menu(MenuBar::CLOSE);
            check(!g_gui.GetCurrentEditor(), "File > Close did not close the saved map");
            std::ofstream saved("placed-terrain.bin", std::ios::binary);
            saved.write(reinterpret_cast<const char*>(placed.data()), placed.size() * sizeof(uint32_t));
            saved.close();
            check(saved.good(), "Cannot record terrain for reopen verification");
            stage("G9_USER_GUIDE_GUI_SAVED");
            g_gui.root->Close(true);
        } catch (const std::exception& error) {
            fail(error.what());
        }
    }

    class UserGuideModule final : public wxModule {
    public:
        bool OnInit() override
        {
            if (fs::is_regular_file(".g9-user-guide-probe")) {
                wxTheApp->Bind(wxEVT_IDLE, &UserGuideModule::idle, this);
            }
            return true;
        }

        void OnExit() override { }

    private:
        void idle(wxIdleEvent& event)
        {
            event.Skip();
            if (dismissStartupWarningsDialog() || !g_gui.root || !wxApp::IsMainLoopRunning() || !g_gui.root->IsEnabled()) {
                return;
            }
            wxTheApp->Unbind(wxEVT_IDLE, &UserGuideModule::idle, this);
            wxTheApp->CallAfter([] { run(); });
        }

        wxDECLARE_DYNAMIC_CLASS(UserGuideModule);
    };

    wxIMPLEMENT_DYNAMIC_CLASS(UserGuideModule, wxModule);
} // namespace

// In-process UI regression tests: only windows owned by this test's UI thread
// are inspected. No input is injected into the user's desktop or other apps.
#include "application.h"
#include <objbase.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <exception>

namespace vpn {
// The bridge below invokes these operations on this test's UI thread. It lets
// the regression control persistence ordering without a real VPN connection.
struct ApplicationTestAccess {
    static PreferencesWriter &writer(Application &application) {
        return application.preferences_writer_;
    }
    static void queue(Application &application, const Preferences &preferences) {
        application.preferences_ = preferences;
        application.save_preferences();
    }
    static bool reload(Application &application, const std::string &selected = {}) {
        return application.reload(selected);
    }
    static bool flush(Application &application, std::wstring &error) {
        return application.flush_preferences(error);
    }
    static void hold_session(Application &application) {
        Profile profile;
        profile.name = L"Shutdown fixture";
        profile.gateway = L"https://vpn.example.test";
        Session::Options options;
        options.authentication_only = true;
        // Deliberately do not start a worker: cancellation cannot finish this
        // controlled session or destroy the window before the assertion.
        application.connection_.session_ = std::make_unique<Session>(
            std::move(profile), &application.store_, Language::Chinese, [](Event) {}, options);
    }
    static void finish_shutdown(Application &application) {
        application.connection_.session_.reset();
        DestroyWindow(application.handle());
    }
};
} // namespace vpn

using namespace vpn;
using namespace vpn::ui;
namespace {
unsigned passed = 0;
DWORD ui_thread = 0;
constexpr UINT TestTaskMessage = WM_APP + 120;
WNDPROC main_procedure = nullptr;
struct UITask {
    std::function<void()> run;
    std::exception_ptr error;
};
LRESULT CALLBACK test_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == TestTaskMessage) {
        auto &task = *reinterpret_cast<UITask *>(lparam);
        try {
            task.run();
        } catch (...) {
            task.error = std::current_exception();
        }
        return 0;
    }
    return CallWindowProcW(main_procedure, window, message, wparam, lparam);
}
void on_ui(HWND window, std::function<void()> action) {
    UITask task{std::move(action), {}};
    SendMessageW(window, TestTaskMessage, 0, reinterpret_cast<LPARAM>(&task));
    if (task.error)
        std::rethrow_exception(task.error);
}
void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
    ++passed;
}
void install_bridge(HWND window) {
    main_procedure = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC));
    check(main_procedure != nullptr, "Could not install this process's UI regression bridge");
    check(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(test_procedure)) != 0,
          "Could not attach this process's UI regression bridge");
}
class TestStoreLease {
public:
    explicit TestStoreLease(const ProfileStore &store)
        : mutex_(CreateMutexW(
              nullptr, FALSE,
              (local_object_name(L"ProfileStore", store.directory()) + L".preferences").c_str())) {
        const DWORD result = mutex_ ? WaitForSingleObject(mutex_.get(), 5000) : WAIT_FAILED;
        check(result == WAIT_OBJECT_0 || result == WAIT_ABANDONED, "Could not hold the test store lease");
    }
    ~TestStoreLease() {
        ReleaseMutex(mutex_.get());
    }

private:
    Handle mutex_;
};
HWND find_window(const wchar_t *type) {
    struct Search {
        const wchar_t *type;
        HWND window = nullptr;
        static BOOL CALLBACK visit(HWND window, LPARAM parameter) {
            auto *search = reinterpret_cast<Search *>(parameter);
            wchar_t type[128]{};
            GetClassNameW(window, type, 128);
            if (wcscmp(type, search->type) == 0) {
                search->window = window;
                return FALSE;
            }
            return TRUE;
        }
    } search{type};
    EnumThreadWindows(ui_thread, Search::visit, reinterpret_cast<LPARAM>(&search));
    return search.window;
}
template <class Predicate> void wait_for(Predicate predicate, const char *description) {
    for (unsigned i = 0; i < 500; ++i) {
        if (predicate())
            return;
        Sleep(20);
    }
    throw std::runtime_error(description);
}
HWND await_window(const wchar_t *type) {
    HWND result = nullptr;
    wait_for(
        [&] {
            result = find_window(type);
            return result && IsWindowVisible(result);
        },
        "Expected test window did not open");
    return result;
}
void command(HWND window, int id) {
    // Saving now finishes with an asynchronous metadata reload. A real user
    // cannot click the disabled owner while that operation is still running.
    wait_for([&] { return IsWindowEnabled(window) != FALSE; }, "Command owner remained disabled");
    PostMessageW(window, WM_COMMAND, static_cast<WPARAM>(id), 0);
}
void set(HWND window, int id, const wchar_t *value) {
    SendMessageW(GetDlgItem(window, id), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(value));
}
std::wstring get(HWND window, int id) {
    return read_window_text(GetDlgItem(window, id));
}
void snapshot(HWND window, const std::filesystem::path &destination) {
    SendMessageW(window, WM_PAINT, 0, 0);
    RECT rect{};
    GetWindowRect(window, &rect);
    int width = rect.right - rect.left, height = rect.bottom - rect.top;
    HDC screen = GetDC(window), memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    HGDIOBJ previous = SelectObject(memory, bitmap);
    bool captured = PrintWindow(window, memory, 0) != FALSE;
    if (captured) {
        BITMAPFILEHEADER header{};
        header.bfType = 0x4d42;
        header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
        DWORD size = static_cast<DWORD>(width * height * 4);
        header.bfSize = header.bfOffBits + size;
        std::ofstream file(destination, std::ios::binary);
        file.write(reinterpret_cast<const char *>(&header), sizeof(header));
        file.write(reinterpret_cast<const char *>(&info.bmiHeader), sizeof(BITMAPINFOHEADER));
        file.write(static_cast<const char *>(pixels), size);
        captured = file.good();
    }
    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(window, screen);
    check(captured, "Could not capture test window");
}
void controls_fit(HWND window) {
    RECT bounds{};
    GetClientRect(window, &bounds);
    struct Check {
        HWND parent;
        RECT bounds;
        bool fits = true;
        static BOOL CALLBACK visit(HWND child, LPARAM parameter) {
            auto *state = reinterpret_cast<Check *>(parameter);
            if (GetParent(child) != state->parent || !IsWindowVisible(child))
                return TRUE;
            RECT rect{};
            GetWindowRect(child, &rect);
            MapWindowPoints(nullptr, state->parent, reinterpret_cast<POINT *>(&rect), 2);
            if (rect.left < 0 || rect.top < 0 || rect.right > state->bounds.right + 1 ||
                rect.bottom > state->bounds.bottom + 1)
                state->fits = false;
            return TRUE;
        }
    } state{window, bounds};
    EnumChildWindows(window, Check::visit, reinterpret_cast<LPARAM>(&state));
    check(state.fits, "A visible control falls outside its window");
}
} // namespace
int wmain(int argc, wchar_t **argv) {
    if (argc != 2)
        return 2;
    SetDllDirectoryW(L"");
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&controls);
    WSADATA sockets{};
    WSAStartup(MAKEWORD(2, 2), &sockets);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (openconnect_init_ssl() != 0)
        return 2;
    const auto root = std::filesystem::absolute(argv[1]) / wide(random_id());
    std::filesystem::create_directories(root);
    ui_thread = GetCurrentThreadId();
    std::string failure;
    try {
        Application application(root / L"data");
        std::thread actions([&] {
            try {
                HWND main = await_window(L"Lansyra.Main");
                install_bridge(main);
                check(read_window_text(main) == Product, "Main window product name is incorrect");
                check(get(main, Connect) == L"连接" && !IsWindowEnabled(GetDlgItem(main, Connect)),
                      "Empty gateway cannot connect");
                controls_fit(main);
                check((GetMenuState(GetMenu(main), AutoConnect, MF_BYCOMMAND) & MF_GRAYED) != 0,
                      "Automatic connection was enabled without a profile");
                SendMessageW(main, WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
                SendMessageW(main, WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
                check(get(main, Status) == L"未连接", "Wake created an unsolicited connection");
                snapshot(main, root / L"main-zh.bmp");
                command(main, NewProfile);
                HWND profile = await_window(L"Lansyra.Profile");
                set(profile, ProfileName, L"办公 VPN（测试）");
                set(profile, ProfileGateway, L"vpn.example.test:10443");
                controls_fit(profile);
                snapshot(profile, root / L"quick-profile-zh.bmp");
                command(profile, IDOK);
                wait_for([&] { return !IsWindow(profile); }, "Quick profile did not save");
                wait_for([&] { return SendMessageW(GetDlgItem(main, Servers), CB_GETCOUNT, 0, 0) == 1; },
                         "Profile list did not refresh");
                check(IsWindowEnabled(GetDlgItem(main, Connect)) != FALSE, "Saved profile can connect");
                // Hold the store lease from a different thread while the UI
                // changes settings. Neither the first nor a superseding
                // preference update may wait for the disk writer.
                ProfileStore store(root / L"data");
                Handle preference_lease(CreateMutexW(
                    nullptr, TRUE, local_object_name(L"ProfileStore", store.directory()).c_str()));
                command(main, RetryFailed);
                wait_for(
                    [&] {
                        return (GetMenuState(GetMenu(main), RetryFailed, MF_BYCOMMAND) & MF_CHECKED) != 0;
                    },
                    "Retry preference was not enabled");
                Sleep(350);
                command(main, Chinese);
                DWORD_PTR response = 0;
                const bool responsive =
                    SendMessageTimeoutW(main, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 250, &response) != 0;
                ReleaseMutex(preference_lease.get());
                check(responsive, "Preference saving blocked the UI on the store lease");
                command(main, EditSelected);
                profile = await_window(L"Lansyra.Profile");
                check(get(profile, ProfileName) == L"办公 VPN（测试）",
                      "Unicode profile name did not round-trip");
                check(get(profile, ProfileGateway) == L"https://vpn.example.test:10443",
                      "Gateway did not normalize");
                check(SendMessageW(GetDlgItem(profile, ui::TokenType), CB_GETCOUNT, 0, 0) >= 4,
                      "HOTP/TOTP/STOKEN choices are missing");
                set(profile, ReconnectTimeout, L"601");
                set(profile, DTLSPeriod, L"17");
                SendMessageW(GetDlgItem(profile, DisableUDP), BM_SETCHECK, BST_CHECKED, 0);
                controls_fit(profile);
                snapshot(profile, root / L"advanced-profile-zh.bmp");
                command(profile, IDOK);
                wait_for([&] { return !IsWindow(profile); }, "Advanced profile did not save");
                std::vector<Profile> profiles;
                Preferences preferences;
                std::wstring error;
                check(store.load(profiles, preferences, error) && profiles.size() == 1 &&
                          profiles[0].reconnect_timeout == 601 && profiles[0].dtls_period == 17 &&
                          profiles[0].disable_udp,
                      "Advanced settings were not persisted");
                command(main, EditSelected);
                profile = await_window(L"Lansyra.Profile");
                set(profile, ProfileName, L"must-not-save");
                command(profile, IDCANCEL);
                wait_for([&] { return !IsWindow(profile); }, "Cancel did not close editor");
                check(store.load(profiles, preferences, error) && profiles[0].name == L"办公 VPN（测试）",
                      "Cancel changed the saved profile");
                SendMessageW(GetDlgItem(main, Tabs), TCM_SETCURSEL, 1, 0);
                NMHDR notification{GetDlgItem(main, Tabs), Tabs, TCN_SELCHANGE};
                SendMessageW(main, WM_NOTIFY, Tabs, reinterpret_cast<LPARAM>(&notification));
                check(!IsWindowVisible(GetDlgItem(main, Servers)) && IsWindowVisible(GetDlgItem(main, 540)),
                      "VPN Info page did not switch");
                controls_fit(main);
                snapshot(main, root / L"vpn-info-zh.bmp");
                command(main, ShowLog);
                HWND log = await_window(L"Lansyra.Log");
                check(get(log, LogAutoScroll) == L"自动滚动", "Log controls were not translated");
                check(get(log, ExportDiagnostics) == L"导出诊断",
                      "Diagnostic export is missing from the log window");
                controls_fit(log);
                snapshot(log, root / L"log-zh.bmp");
                command(log, IDCANCEL);
                wait_for([&] { return !IsWindowVisible(log); }, "Log did not hide");
                command(main, English);
                wait_for([&] { return get(main, Connect) == L"Connect"; }, "Language did not switch");
                check(read_window_text(main) == Product, "Language switch changed the product name");
                SendMessageW(GetDlgItem(main, Tabs), TCM_SETCURSEL, 0, 0);
                SendMessageW(main, WM_NOTIFY, Tabs, reinterpret_cast<LPARAM>(&notification));
                snapshot(main, root / L"main-en.bmp");
                command(main, EditSelected);
                profile = await_window(L"Lansyra.Profile");
                check(read_window_text(profile) == L"Edit profile", "Editor did not switch to English");
                controls_fit(profile);
                snapshot(profile, root / L"advanced-profile-en.bmp");
                command(profile, IDCANCEL);
                wait_for([&] { return !IsWindow(profile); }, "English editor did not close");
                command(main, Minimize);
                wait_for([&] { return !IsWindowVisible(main) || IsIconic(main); }, "Minimize did not work");
                command(main, Restore);
                wait_for([&] { return IsWindowVisible(main) && !IsIconic(main); }, "Restore did not work");
                wait_for(
                    [&] {
                        return store.load(profiles, preferences, error) &&
                               preferences.language == Language::English && preferences.retry_failed &&
                               preferences.auto_connect.empty();
                    },
                    "Language preference was not saved");
                on_ui(main, [&] {
                    auto &writer = ApplicationTestAccess::writer(application);
                    check(writer.flush(error), "Could not settle settings before the reload regressions");
                    check(store.load_metadata(profiles, preferences, error) && profiles.size() == 1,
                          "Could not load the reload regression fixture");
                    const auto original_id = profiles.front().id;
                    Profile added;
                    added.name = L"Reload order fixture";
                    added.gateway = L"https://reload.example.test";
                    {
                        TestStoreLease lease(store);
                        ApplicationTestAccess::queue(application, preferences);
                        check(store.save(added, error), "Could not create the new selected profile");
                    }
                    // Complete the older snapshot after the profile transaction
                    // but before reload samples pending(). Its selection is old.
                    check(writer.flush(error) && store.load_metadata(profiles, preferences, error) &&
                              preferences.selected == original_id,
                          "The stale completed snapshot fixture did not reproduce the ordering");
                    check(ApplicationTestAccess::reload(application, added.id) && writer.flush(error) &&
                              store.load_metadata(profiles, preferences, error) &&
                              preferences.selected == added.id,
                          "Reload failed to persist the final selection after an older snapshot completed");
                    {
                        TestStoreLease lease(store);
                        preferences.auto_connect = added.id;
                        ApplicationTestAccess::queue(application, preferences);
                        check(store.remove(added.id, error),
                              "Could not remove the obsolete automatic profile");
                    }
                    check(writer.flush(error),
                          "Independent preferences failed to save after profile deletion");
                    writer.take_result();
                    check(ApplicationTestAccess::reload(application) && writer.flush(error) &&
                              store.load_metadata(profiles, preferences, error) && profiles.size() == 1 &&
                              preferences.auto_connect.empty() && preferences.selected == original_id,
                          "Reload retained an obsolete automatic-profile reference");
                    std::string intact_store;
                    const auto path = store.directory() / L"preferences.json";
                    check(read_file(path, intact_store, error) && write_atomic(path, "{invalid", error),
                          "Could not create the temporary preference-save failure");
                    ApplicationTestAccess::queue(application, preferences);
                    check(!writer.flush(error), "The temporary preference-save failure did not occur");
                    writer.take_result();
                    check(write_atomic(path, intact_store, error), "Could not restore the preference store");
                    check(ApplicationTestAccess::flush(application, error),
                          "A critical preference flush did not retry after the store became writable again");
                });
                command(main, LogDebug);
                command(main, Quit); // Exit must flush this still-debounced update.
            } catch (const std::exception &exception) {
                failure = exception.what();
                // Close only windows owned by the current test thread.
                if (HWND profile = find_window(L"Lansyra.Profile"))
                    command(profile, IDCANCEL);
                if (HWND main = find_window(L"Lansyra.Main"))
                    command(main, Quit);
            }
        });
        int status = application.run(SW_SHOWNORMAL, {});
        actions.join();
        if (status || !failure.empty())
            throw std::runtime_error(failure.empty() ? "UI event loop failed" : failure);
        std::vector<Profile> saved_profiles;
        Preferences saved_preferences;
        std::wstring save_error;
        check(ProfileStore(root / L"data").load_metadata(saved_profiles, saved_preferences, save_error) &&
                  saved_preferences.log_level == 2,
              "Application exit dropped a still-debounced preference update");
        Application ending_application(root / L"end-session");
        failure.clear();
        std::thread ending_actions([&] {
            try {
                HWND main = await_window(L"Lansyra.Main");
                install_bridge(main);
                on_ui(main, [&] {
                    ApplicationTestAccess::hold_session(ending_application);
                    SendMessageW(main, WM_COMMAND, LogTrace, 0);
                    SendMessageW(main, WM_ENDSESSION, FALSE, 0);
                    check(ApplicationTestAccess::writer(ending_application).ready(),
                          "A cancelled Windows end-session notification stopped preference saving");
                    SendMessageW(main, WM_ENDSESSION, TRUE, 0);
                    check(IsWindow(main) != FALSE,
                          "The shutdown fixture did not retain its still-disconnecting session");
                    check(ProfileStore(root / L"end-session")
                                  .load_metadata(saved_profiles, saved_preferences, save_error) &&
                              saved_preferences.log_level == 3,
                          "Windows end-session returned before persisting preferences of an active session");
                    ApplicationTestAccess::finish_shutdown(ending_application);
                });
            } catch (const std::exception &exception) {
                failure = exception.what();
                if (HWND main = find_window(L"Lansyra.Main"))
                    on_ui(main, [&] { ApplicationTestAccess::finish_shutdown(ending_application); });
            }
        });
        status = ending_application.run(SW_SHOWNORMAL, {});
        ending_actions.join();
        if (status || !failure.empty())
            throw std::runtime_error(failure.empty() ? "Windows end-session event loop failed" : failure);
        std::cout << "{\"passed\":" << passed << ",\"screenshots\":\"" << utf8(root.generic_wstring())
                  << "\"}\n";
    } catch (const std::exception &exception) {
        std::cerr << "UI regression failed: " << exception.what() << "\n";
        return 1;
    }
    CoUninitialize();
    WSACleanup();
    return 0;
}

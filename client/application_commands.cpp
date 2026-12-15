#include "application.h"
#include <shellapi.h>
#include <algorithm>

namespace vpn {
using namespace ui;
namespace {
constexpr wchar_t ProfileFilter[] = L"VPN profiles / VPN 配置 (*.vpn)\0*.vpn\0All files / 所有文件\0*.*\0\0";
} // namespace

void Application::save_preferences() {
    std::wstring reason;
    if (!preferences_writer_.request(preferences_, reason))
        error(window_, reason);
    else
        update_timer();
}
bool Application::flush_preferences(std::wstring &reason) {
    // A critical operation also provides one explicit retry after an earlier
    // save failure. Ordinary background completion never retries on its own.
    if (preferences_writer_.ready() && !preferences_writer_.request(preferences_, reason))
        return false;
    return run_storage(
        window_, preferences_.language,
        [this](std::wstring &error) { return preferences_writer_.flush(error); }, reason);
}
void Application::preferences_saved() {
    if (auto result = preferences_writer_.take_result(); result && !result->success)
        error(window_, result->error.empty() ? t(L"保存偏好时发生错误。", L"Could not save preferences.")
                                             : result->error);
}
void Application::toggle_auto_connect() {
    // The registry startup command and its profile binding form one operation.
    // Drain ordinary async settings before the synchronous commit/rollback.
    std::wstring reason;
    if (!flush_preferences(reason)) {
        preferences_writer_.take_result();
        error(window_, reason);
        return;
    }
    const auto previous = preferences_.auto_connect;
    const auto *profile = selected();
    if (previous.empty() && !profile)
        return;
    preferences_.auto_connect = previous.empty() ? profile->id : "";
    const auto updated = preferences_;
    if (!run_storage(
            window_, preferences_.language,
            [this, updated](std::wstring &error) { return store_.save_preferences(updated, error); },
            reason)) {
        preferences_.auto_connect = previous;
        error(window_, reason);
        return;
    }
    if (!set_login_startup(store_.directory(), !preferences_.auto_connect.empty(), reason)) {
        preferences_.auto_connect = previous;
        std::wstring rollback_error;
        const auto restored = preferences_;
        if (!run_storage(
                window_, preferences_.language,
                [this, restored](std::wstring &error) { return store_.save_preferences(restored, error); },
                rollback_error))
            reason += L"\n" + rollback_error;
        error(window_, reason);
    }
    rebuild_menu();
    update_controls();
}
void Application::export_diagnostics() {
    auto path = choose_file(window_, true, L"Diagnostics / 诊断信息 (*.json)\0*.json\0\0", L"json",
                            L"Lansyra-diagnostics.json");
    if (!path)
        return;
    auto status = status_;
    status.state = state_;
    std::wstring reason;
    const auto report = diagnostic_report(status, statistics_, log_.content(), connection_.dropped_logs());
    if (!run_storage(
            window_, preferences_.language,
            [path, report](std::wstring &error) { return write_atomic(*path, report, error); }, reason))
        error(window_, reason);
}
void Application::command(int id) {
    if (storage_pending())
        return;
    if (id == Quit) {
        shutdown();
        return;
    }
    if (id == Connect) {
        if (busy())
            disconnect();
        else
            connect();
        return;
    }
    if (id == ViewLog || id == ShowLog) {
        log_.show(window_, preferences_.language);
        return;
    }
    if (id == ExportDiagnostics) {
        export_diagnostics();
        return;
    }
    if (id == AutoConnect && !closing_) {
        toggle_auto_connect();
        return;
    }
    if (id == Restore) {
        restore();
        return;
    }
    if (id == Minimize) {
        minimize();
        return;
    }
    if (id == About || id == License) {
        show_about(window_, preferences_.language, id == License);
        return;
    }
    if (id == Updates || id == Website || id == ReportIssue) {
        const wchar_t *url = id == Updates   ? L"https://github.com/sck03/ocserv-openwrt/releases"
                             : id == Website ? L"https://www.infradead.org/openconnect/"
                                             : L"https://github.com/sck03/ocserv-openwrt/issues";
        auto result = ShellExecuteW(window_, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32)
            error(window_, t(L"无法打开浏览器。", L"Could not open the browser."));
        return;
    }
    if (id >= MinimizeToTray && id <= LogTrace) {
        if (closing_)
            return;
        if (id == MinimizeToTray)
            preferences_.minimize_to_tray = !preferences_.minimize_to_tray;
        else if (id == MinimizeOnClose)
            preferences_.minimize_instead_of_close = !preferences_.minimize_instead_of_close;
        else if (id == StartMinimized)
            preferences_.start_minimized = !preferences_.start_minimized;
        else if (id == SingleInstance)
            preferences_.single_instance = !preferences_.single_instance;
        else if (id == RetryFailed) {
            if (busy() || closing_)
                return;
            preferences_.retry_failed = !preferences_.retry_failed;
        } else if (id == Chinese || id == English)
            preferences_.language = id == Chinese ? Language::Chinese : Language::English;
        else if (id >= LogError && id <= LogTrace) {
            preferences_.log_level = id - LogError;
            connection_.set_log_level(preferences_.log_level);
        }
        save_preferences();
        translate();
        return;
    }
    if (busy() || closing_)
        return;
    const Profile *profile = selected();
    if (id == NewProfile || id == NewAdvanced || id == EditProfile || id == EditSelected) {
        bool edit = id == EditProfile || id == EditSelected;
        if (edit && !profile)
            return;
        DisabledOwner disabled(window_);
        Profile value = edit ? *profile : Profile{};
        if (edit_profile(window_, store_, value, preferences_.language, edit || id == NewAdvanced))
            reload(value.id);
    } else if (id == RemoveSelected && profile) {
        std::wstring text =
            std::wstring(t(L"删除配置“", L"Remove profile “")) + profile->name + t(L"”？", L"”?");
        if (MessageBoxW(window_, text.c_str(), Product, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) ==
            IDYES) {
            std::wstring reason;
            bool remove_startup = preferences_.auto_connect == profile->id;
            const auto id = profile->id;
            if (!run_storage(
                    window_, preferences_.language,
                    [this, id](std::wstring &error) { return store_.remove(id, error); }, reason))
                error(window_, reason);
            else {
                reload();
                if (remove_startup && !set_login_startup(store_.directory(), false, reason))
                    error(window_, reason);
            }
        }
    } else if (id == ImportProfile) {
        auto path = choose_file(window_, false, ProfileFilter);
        if (!path)
            return;
        Profile value;
        std::wstring reason;
        if (!run_storage(
                window_, preferences_.language,
                [&](std::wstring &error) { return store_.import_connection(*path, value, error, supported_protocols()); }, reason))
            error(window_, reason);
        else
            reload(value.id);
    } else if (id == ExportProfile && profile) {
        auto path = choose_file(window_, true, ProfileFilter, L"vpn", profile_file_name(profile->name));
        if (!path)
            return;
        std::wstring reason;
        const auto snapshot = *profile;
        if (!run_storage(
                window_, preferences_.language,
                [this, path, snapshot](std::wstring &error) {
                    return store_.export_connection(*path, snapshot, error);
                },
                reason))
            error(window_, reason);
    }
}
void Application::connect() {
    if (busy() || closing_ || storage_pending())
        return;
    Profile profile;
    if (auto *existing = selected())
        profile = *existing;
    else {
        std::wstring gateway;
        if (!normalize_gateway(value(Servers), gateway)) {
            error(window_, t(L"请输入有效的 HTTPS 网关地址。", L"Enter a valid HTTPS gateway."));
            return;
        }
        profile.gateway = gateway;
        profile.name = gateway.substr(8);
        if (profile.name.size() > 100)
            profile.name.resize(100);
        auto base = profile.name;
        int suffix = 2;
        while (std::any_of(profiles_.begin(), profiles_.end(), [&](const auto &p) {
            return CompareStringOrdinal(p.name.c_str(), -1, profile.name.c_str(), -1, TRUE) == CSTR_EQUAL;
        }))
            profile.name = base + L" (" + std::to_wstring(suffix++) + L")";
        std::wstring reason;
        if (!run_storage(
                window_, preferences_.language,
                [&](std::wstring &error) { return store_.save(profile, error); }, reason)) {
            error(window_, reason);
            return;
        }
        reload(profile.id);
    }
    preferences_.selected = profile.id;
    save_preferences();
    if (!administrator()) {
        std::vector<wchar_t> module(32768);
        GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
        std::wstring args = L"--data-dir " + quote_argument(store_.directory().wstring()) + L" --connect " +
                            quote_argument(wide(profile.id));
        SHELLEXECUTEINFOW execute{};
        execute.cbSize = sizeof(execute);
        execute.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        execute.hwnd = window_;
        execute.lpVerb = L"runas";
        execute.lpFile = module.data();
        execute.lpParameters = args.c_str();
        execute.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&execute)) {
            if (execute.hProcess)
                CloseHandle(execute.hProcess);
            shutdown();
        } else if (GetLastError() != ERROR_CANCELLED)
            error(window_, system_error(GetLastError()));
        return;
    }
    active_gateway_ = profile.gateway;
    active_minimize_ = profile.minimize_on_connect;
    int level = profile.log_level >= 0 ? profile.log_level : preferences_.log_level;
    Session::Options options;
    options.retry_failed = preferences_.retry_failed;
    status_ = {};
    state_ = State::Connecting;
    show_statistics({});
    log_.append(t(L"开始连接。", L"Starting connection."));
    if (!connection_.start(std::move(profile), preferences_.language, options, level)) {
        state_ = State::Failed;
        status_.error = ErrorCategory::Internal;
        status_.terminal = true;
        error(window_, t(L"无法启动连接线程。", L"Could not start the connection worker."));
    }
    status_.session_id = connection_.id();
    update_controls();
}
void Application::disconnect() {
    if (!connection_.active())
        return;
    state_ = State::Disconnecting;
    network_change_at_ = 0;
    connection_.cancel();
    update_controls();
}
} // namespace vpn

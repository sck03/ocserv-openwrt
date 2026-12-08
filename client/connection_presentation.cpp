#include "connection_presentation.h"
#include "ui.h"

namespace vpn {
ConnectionPresentation present_connection(State state, const SessionStatus &status, bool active, Language language) {
    const auto text = [language](const wchar_t *zh, const wchar_t *en) { return tr(language, zh, en); };
    ConnectionPresentation view;
    view.action = active ? (state == State::Connected || state == State::Reconnecting
                               ? text(L"断开连接", L"Disconnect") : text(L"取消", L"Cancel"))
                         : text(L"连接", L"Connect");
    view.status = ui::state_text(state, language);
    if (state == State::RetryWait)
        view.detail = std::to_wstring(status.retry_seconds) + text(L" 秒后重试（", L" seconds until retry (") +
                      std::to_wstring(status.attempt) + L"/" + std::to_wstring(RetryLimit) + L")";
    else if (state == State::Failed)
        view.detail = error_text(status.error, language);
    else if (state == State::Suspended)
        view.detail = text(L"系统唤醒后恢复当前会话；可随时取消。", L"This session will resume on wake; you can cancel at any time.");
    else if (state == State::Reconnecting)
        view.detail = text(L"正在恢复网络连接，请稍候。", L"Restoring the network connection. Please wait.");
    return view;
}
std::array<std::wstring, 7> present_statistics(const Statistics &stats, Language language) {
    const auto dtls = !stats.dtls_cipher.empty() ? stats.dtls_cipher :
        stats.tls_cipher.empty() ? std::wstring() : stats.udp_disabled
            ? tr(language, L"已关闭，使用 TLS/TCP", L"Disabled; using TLS/TCP")
            : tr(language, L"未建立，使用 TLS/TCP", L"Not established; using TLS/TCP");
    std::array<std::wstring, 7> values = {stats.ipv4, stats.ipv6, stats.dns, stats.tls_cipher, dtls,
                                         ui::bytes(stats.downloaded), ui::bytes(stats.uploaded)};
    for (auto &value : values) if (value.empty()) value = L"—";
    return values;
}
} // namespace vpn

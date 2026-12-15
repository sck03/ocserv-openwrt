#include "profile.h"
#include "connection_file.h"
#include "store_lease.h"
#include "hotp_counter.h"
#include "vendor/json.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <set>
#include <unordered_set>

namespace vpn {
using Json = nlohmann::json;
namespace {
bool identifier(const std::string &value) {
    return value.size() == 32 && std::all_of(value.begin(), value.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
std::string context(const Profile &p, const char *kind) {
    std::wstring normalized, origin;
    normalize_gateway(p.gateway, normalized, &origin);
    return "Lansyra/1/" + p.id + "/" + kind + "/" + utf8(origin);
}
std::wstring text(const Json &value, const char *key, size_t maximum = 4 * 32760) {
    auto item = value.find(key);
    if (item == value.end())
        return {};
    if (!item->is_string())
        throw std::runtime_error("Invalid string field");
    auto result = item->get<std::string>();
    if (result.size() > maximum || result.find('\0') != std::string::npos)
        throw std::runtime_error("Invalid string length");
    return wide(result);
}
bool same_name(const std::wstring &a, const std::wstring &b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
bool less_name(const std::wstring &a, const std::wstring &b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
}
Json encode_profile(const Profile &p, std::wstring &error) {
    std::string password, token;
    if (p.batch_mode) {
        if (p.password.empty() && p.secret_unavailable)
            password = p.password_blob;
        else if (!protect_secret(p.password, context(p, "password"), password, error))
            return {};
    }
    if (p.token.empty() && p.secret_unavailable)
        token = p.token_blob;
    else if (!protect_secret(p.token, context(p, "token"), token, error))
        return {};
    return {{"id", p.id},
            {"name", utf8(p.name)},
            {"gateway", utf8(p.gateway)},
            {"protocol", p.protocol},
            {"username", p.username},
            {"group", p.group},
            {"password_dpapi", password},
            {"token_dpapi", token},
            {"ca_file", utf8(p.ca_file)},
            {"certificate_file", utf8(p.certificate_file)},
            {"key_file", utf8(p.key_file)},
            {"server_pin", p.server_pin},
            {"fixed_pin", p.fixed_pin},
            {"token_type", p.token_type},
            {"interface_name", utf8(p.interface_name)},
            {"script", utf8(p.script)},
            {"reconnect_timeout", p.reconnect_timeout},
            {"dtls_period", p.dtls_period},
            {"log_level", p.log_level},
            {"minimize_on_connect", p.minimize_on_connect},
            {"batch_mode", p.batch_mode},
            {"disable_udp", p.disable_udp},
            {"use_proxy", p.use_proxy}};
}
Profile decode_profile(const Json &j, const std::filesystem::path &directory, bool decrypt) {
    if (!j.is_object())
        throw std::runtime_error("Invalid profile");
    Profile p;
    p.id = utf8(text(j, "id", 32));
    p.name = text(j, "name", 512);
    p.gateway = text(j, "gateway", 4 * 4096);
    p.protocol = j.value("protocol", std::string("anyconnect"));
    p.username = utf8(text(j, "username", 8192));
    p.group = utf8(text(j, "group", 8192));
    p.ca_file = text(j, "ca_file");
    p.certificate_file = text(j, "certificate_file");
    p.key_file = text(j, "key_file");
    p.server_pin = utf8(text(j, "server_pin", 128));
    p.fixed_pin = j.value("fixed_pin", false);
    p.token_type = j.value("token_type", -1);
    p.interface_name = text(j, "interface_name", 512);
    p.script = text(j, "script");
    for (auto *field : {&p.ca_file, &p.certificate_file, &p.key_file, &p.script}) {
        if (field->empty() || field->rfind(L"system:", 0) == 0 || field->rfind(L"pkcs11:", 0) == 0)
            continue;
        if (std::filesystem::path(*field).is_relative())
            *field = (directory / *field).lexically_normal().wstring();
    }
    p.reconnect_timeout = j.value("reconnect_timeout", 300);
    p.dtls_period = j.value("dtls_period", 25);
    p.log_level = j.value("log_level", -1);
    p.minimize_on_connect = j.value("minimize_on_connect", false);
    p.batch_mode = j.value("batch_mode", false);
    p.disable_udp = j.value("disable_udp", false);
    p.use_proxy = j.value("use_proxy", false);
    p.password_blob = utf8(text(j, "password_dpapi", 65536));
    p.token_blob = utf8(text(j, "token_dpapi", 65536));
    if (decrypt) {
        p.secret_unavailable = !unprotect_secret(p.password_blob, context(p, "password"), p.password);
        if (!unprotect_secret(p.token_blob, context(p, "token"), p.token))
            p.secret_unavailable = true;
    } else
        p.secret_unavailable = true; // Preserve opaque blobs during unrelated updates.
    std::wstring error;
    if (!identifier(p.id) || !validate_profile(p, error))
        throw std::runtime_error("Invalid profile data");
    return p;
}
} // namespace
bool validate_profile(Profile &p, std::wstring &error) {
    p.name = trim(p.name);
    if (p.name.empty() || p.name.size() > 128 || p.name.find_first_of(L"\r\n\t") != std::wstring::npos) {
        error = L"请填写 1–128 个字符的配置名称。 / Enter a profile name of 1–128 characters.";
        return false;
    }
    std::wstring normalized;
    if (!normalize_gateway(p.gateway, normalized)) {
        error = L"请输入有效的 HTTPS 网关地址。 / Enter a valid HTTPS gateway.";
        return false;
    }
    p.gateway = normalized;
    if (p.protocol.empty() || p.protocol.size() > 32 ||
        !std::all_of(p.protocol.begin(), p.protocol.end(),
                     [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; })) {
        error = L"VPN 协议无效。 / Invalid VPN protocol.";
        return false;
    }
    if (!valid_pin(p.server_pin)) {
        error = L"请填写完整的 pin-sha256 指纹。 / Enter a complete pin-sha256 fingerprint.";
        return false;
    }
    if (!p.server_pin.empty() && !p.ca_file.empty()) {
        error = L"请选择固定指纹或 CA 证书中的一种。 / Choose either a server pin or a CA certificate.";
        return false;
    }
    if (p.reconnect_timeout < 0 || p.reconnect_timeout > 86400 || p.dtls_period < 0 || p.dtls_period > 3600 ||
        p.log_level < -1 || p.log_level > 3 ||
        (p.token_type != -1 && p.token_type != 1 && p.token_type != 2 && p.token_type != 3)) {
        error = L"连接时间或认证选项无效。 / Invalid connection or authentication option.";
        return false;
    }
    for (const auto *value : {&p.username, &p.group, &p.password, &p.token}) {
        if (value->size() > 8192 || value->find('\0') != std::string::npos) {
            error = L"认证字段过长或包含无效字符。 / Invalid authentication field.";
            return false;
        }
    }
    if (p.interface_name.size() > 128 ||
        p.interface_name.find_first_of(L"\r\n\"&|<>^") != std::wstring::npos ||
        p.script.find_first_of(L"\r\n\"") != std::wstring::npos) {
        error = L"接口名称或脚本路径无效。 / Invalid interface name or script path.";
        return false;
    }
    for (const auto *field :
         {&p.name, &p.gateway, &p.interface_name, &p.script, &p.ca_file, &p.certificate_file, &p.key_file}) {
        if (field->size() > 32760 || field->find(L'\0') != std::wstring::npos) {
            error = L"配置包含无效字符。 / Invalid configuration characters.";
            return false;
        }
    }
    if (p.fixed_pin && p.server_pin.empty())
        p.fixed_pin = false;
    return true;
}
bool validate_profile_edit(Profile &candidate, const Profile *previous, ProfileEdits edits,
                           std::wstring &error) {
    if (previous) {
        std::wstring old_origin, new_origin, normalized;
        normalize_gateway(previous->gateway, normalized, &old_origin);
        normalize_gateway(candidate.gateway, normalized, &new_origin);
        if (old_origin != new_origin) {
            if (!edits.password)
                erase(candidate.password);
            if (!edits.token)
                erase(candidate.token);
            candidate.password_blob.clear();
            candidate.token_blob.clear();
            if (!edits.username)
                candidate.username.clear();
            if (!edits.group)
                candidate.group.clear();
            if (!edits.pin || !candidate.fixed_pin) {
                candidate.server_pin.clear();
                candidate.fixed_pin = false;
            }
            if (!edits.ca)
                candidate.ca_file.clear();
            if (!edits.certificate)
                candidate.certificate_file.clear();
            if (!edits.key)
                candidate.key_file.clear();
            candidate.secret_unavailable = false;
        }
    }
    return validate_profile(candidate, error);
}
ProfileStore::ProfileStore(std::filesystem::path directory)
    : directory_(directory.empty() ? executable_directory() / L"data" : std::move(directory)) {
    directory_ = std::filesystem::absolute(directory_).lexically_normal();
    mutex_name_ = local_object_name(L"ProfileStore", directory_);
}
bool ProfileStore::load(std::vector<Profile> &profiles, Preferences &preferences, std::wstring &error) const {
    return read(profiles, preferences, error, true);
}
bool ProfileStore::load_metadata(std::vector<Profile> &profiles, Preferences &preferences,
                                 std::wstring &error) const {
    return read(profiles, preferences, error, false);
}
void ProfileStore::unlock(Profile &profile) {
    profile.secret_unavailable = false;
    if (profile.password.empty() &&
        !unprotect_secret(profile.password_blob, context(profile, "password"), profile.password))
        profile.secret_unavailable = true;
    if (profile.token.empty() &&
        !unprotect_secret(profile.token_blob, context(profile, "token"), profile.token))
        profile.secret_unavailable = true;
}
bool ProfileStore::read(std::vector<Profile> &profiles, Preferences &preferences, std::wstring &error,
                        bool decrypt) const {
    if (!read_profiles(profiles, error, decrypt) || !read_preferences(preferences, error))
        return false;
    auto exists = [&](const std::string &id) {
        return std::any_of(profiles.begin(), profiles.end(), [&](const auto &p) { return p.id == id; });
    };
    if (!exists(preferences.selected))
        preferences.selected = profiles.empty() ? "" : profiles.front().id;
    if (!exists(preferences.auto_connect))
        preferences.auto_connect.clear();
    return true;
}
bool ProfileStore::read_profiles(std::vector<Profile> &profiles, std::wstring &error, bool decrypt) const {
    profiles.clear();
    auto path = directory_ / L"profiles.json";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND)
        return true;
    if (!std::filesystem::exists(directory_))
        return true;
    std::string raw;
    if (!read_file(path, raw, error, MaxFileBytes))
        return false;
    try {
        Json data = Json::parse(raw);
        if (!data.is_object() || data.value("schema", 0) != 3 || !data.contains("profiles") ||
            !data["profiles"].is_array() || data["profiles"].size() > 512)
            throw std::runtime_error("Unsupported configuration");
        std::set<std::wstring, decltype(&less_name)> names(&less_name);
        std::unordered_set<std::string> ids;
        profiles.reserve(data["profiles"].size());
        for (const auto &entry : data["profiles"]) {
            auto profile = decode_profile(entry, directory_, decrypt);
            if (!ids.insert(profile.id).second || !names.insert(profile.name).second)
                throw std::runtime_error("Duplicate profile");
            profiles.push_back(std::move(profile));
        }
        return true;
    } catch (...) {
        error =
            L"配置文件无效，未覆盖原文件。 / Invalid profile file; the original has not been overwritten.";
        return false;
    }
}
bool ProfileStore::write(const std::vector<Profile> &profiles, std::wstring &error) const {
    Json data{{"schema", 3}, {"profiles", Json::array()}};
    for (const auto &profile : profiles) {
        Profile portable = profile;
        for (auto *field :
             {&portable.ca_file, &portable.certificate_file, &portable.key_file, &portable.script}) {
            if (field->empty() || field->rfind(L"system:", 0) == 0 || field->rfind(L"pkcs11:", 0) == 0)
                continue;
            auto relative = std::filesystem::path(*field).lexically_relative(directory_);
            if (!relative.empty() && *relative.begin() != L"..")
                *field = relative.generic_wstring();
        }
        Json item = encode_profile(portable, error);
        if (item.is_null())
            return false;
        data["profiles"].push_back(std::move(item));
    }
    auto serialized = data.dump(2) + '\n';
    if (serialized.size() > MaxFileBytes) {
        error = L"配置总大小超过 8 MiB，原文件已保留。 / Profiles exceed 8 MiB; the original was preserved.";
        return false;
    }
    const auto path = directory_ / L"profiles.json";
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::string previous;
        if (!read_file(path, previous, error, MaxFileBytes))
            return false;
        if (previous == serialized)
            return true;
    }
    return write_atomic(path, serialized, error);
}
void ProfileStore::prune_certificates(const std::vector<Profile> &profiles) const {
    const auto directory = directory_ / L"certificates";
    DWORD attributes = GetFileAttributesW(directory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return;
    std::set<std::wstring, decltype(&less_name)> references(&less_name);
    for (const auto &profile : profiles)
        if (!profile.ca_file.empty())
            references.insert(std::filesystem::path(profile.ca_file).lexically_normal().wstring());
    std::error_code ec;
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        const auto path = it->path();
        const auto name = utf8(path.filename().wstring());
        if (name.size() != 39 || name.substr(32) != "-ca.pem" || !identifier(name.substr(0, 32)))
            continue;
        attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            continue;
        const bool used = references.find(path.lexically_normal().wstring()) != references.end();
        if (!used)
            DeleteFileW(path.c_str());
    }
}
bool ProfileStore::update(const std::function<bool(std::vector<Profile> &, std::wstring &)> &change,
                          std::wstring &error, bool prune) {
    StoreLease lease(mutex_name_, error);
    if (!lease)
        return false;
    std::vector<Profile> profiles;
    if (!read_profiles(profiles, error, false) || !change(profiles, error))
        return false;
    if (!write(profiles, error))
        return false;
    if (prune)
        prune_certificates(profiles);
    return true;
}
bool ProfileStore::save(Profile &profile, std::wstring &error, ProfileEdits edits) {
    Profile candidate = profile;
    if (candidate.id.empty())
        candidate.id = random_id();
    if (!identifier(candidate.id)) {
        error = L"配置标识无效。 / Invalid profile identifier.";
        return false;
    }
    const bool saved = update(
        [&](auto &profiles, auto &message) {
            auto found = std::find_if(profiles.begin(), profiles.end(),
                                      [&](const auto &item) { return item.id == candidate.id; });
            if (!validate_profile_edit(candidate, found == profiles.end() ? nullptr : &*found, edits,
                                       message))
                return false;
            for (const auto &existing : profiles) {
                if (existing.id != candidate.id && same_name(existing.name, candidate.name)) {
                    message = L"配置名称已存在。 / Profile name already exists.";
                    return false;
                }
            }
            if (found != profiles.end()) {
                *found = candidate;
                return true;
            }
            if (profiles.size() >= 512) {
                message = L"配置数量已达上限。 / Too many profiles.";
                return false;
            }
            profiles.push_back(candidate);
            return true;
        },
        error, true);
    if (saved)
        profile = std::move(candidate);
    return saved;
}
bool ProfileStore::remove(const std::string &id, std::wstring &error) {
    return update(
        [&](auto &profiles, auto &message) {
            auto it =
                std::find_if(profiles.begin(), profiles.end(), [&](const auto &p) { return p.id == id; });
            if (it == profiles.end()) {
                message = L"配置已不存在。 / Profile no longer exists.";
                return false;
            }
            profiles.erase(it);
            return true;
        },
        error, true);
}
bool ProfileStore::update_secrets(const std::string &id, const std::wstring &gateway,
                                  const std::function<void(Profile &)> &change, std::wstring &error) {
    return update(
        [&](auto &profiles, auto &message) {
            std::wstring expected, unused;
            normalize_gateway(gateway, unused, &expected);
            for (auto &p : profiles)
                if (p.id == id) {
                    std::wstring current;
                    normalize_gateway(p.gateway, unused, &current);
                    if (current != expected) {
                        message = L"服务器地址已更改，未保存旧会话的凭据。 / Gateway changed; credentials "
                                  L"were not saved.";
                        return false;
                    }
                    change(p);
                    return validate_profile(p, message);
                }
            message = L"配置已删除，未重新创建。 / Profile was removed; it was not recreated.";
            return false;
        },
        error);
}
bool ProfileStore::reserve_hotp(const std::string &id, const std::wstring &gateway,
                                const std::string &expected, const std::string &next, std::wstring &error) {
    std::string calculated;
    if (!next_hotp_counter(expected, calculated) || calculated != next) {
        error = L"HOTP 计数无效。 / Invalid HOTP counter.";
        return false;
    }
    return update(
        [&](auto &profiles, auto &message) {
            for (auto &profile : profiles) {
                if (profile.id != id)
                    continue;
                std::wstring wanted, actual, normalized;
                normalize_gateway(gateway, normalized, &wanted);
                normalize_gateway(profile.gateway, normalized, &actual);
                ProfileSecrets secret;
                if (wanted != actual || profile.token_type != 3 ||
                    !unprotect_secret(profile.token_blob, context(profile, "token"), secret.token) ||
                    secret.token != expected)
                    break;
                profile.token = next;
                profile.token_blob.clear();
                return true;
            }
            message = L"HOTP 配置或计数已改变，认证已停止。 / HOTP profile or counter changed; "
                      L"authentication stopped.";
            return false;
        },
        error);
}
bool ProfileStore::import_connection(const std::filesystem::path &path, Profile &profile,
                                     std::wstring &error, const std::vector<Protocol> &protocols) {
    std::string raw;
    if (!read_file(path, raw, error, lansyra::ConnectionFile::MaxBytes))
        return false;
    if (raw.find('\0') != std::string::npos || utf8(wide(raw)) != raw) {
        error = L"配置文件编码无效。 / Invalid profile encoding.";
        return false;
    }
    lansyra::ConnectionFile connection;
    try {
        connection = lansyra::ConnectionFile::parse(raw);
    } catch (...) {
        error = L"公共配置格式无效；请重新导出版本 1 的 .vpn 文件。 / Invalid version 1 public profile.";
        return false;
    }
    if (std::none_of(protocols.begin(), protocols.end(), [&](const Protocol &protocol) {
            return protocol.name == connection.protocol;
        })) {
        error = L"当前客户端不支持此 VPN 协议。 / Unsupported VPN protocol for this client.";
        return false;
    }
    Profile candidate;
    candidate.name = connection.name.empty() ? path.stem().wstring() : wide(connection.name);
    candidate.gateway = wide(connection.server);
    candidate.protocol = connection.protocol;
    candidate.server_pin = connection.pin;
    candidate.fixed_pin = !connection.pin.empty();
    const auto &ca = connection.ca;
    if (!validate_profile(candidate, error))
        return false;
    candidate.id = random_id();
    if (!identifier(candidate.id)) {
        error = L"无法创建配置标识。 / Could not create a profile identifier.";
        return false;
    }
    std::filesystem::path imported_certificate;
    std::string certificate;
    if (!ca.empty()) {
        if (!unbase64(ca, certificate) || base64(certificate)!=ca || !valid_public_ca(certificate, error)) {
            if (error.empty())
                error = L"CA 证书无效。 / Invalid CA certificate.";
            return false;
        }
        auto destination = directory_ / L"certificates" / (wide(candidate.id) + L"-ca.pem");
        imported_certificate = destination;
        candidate.ca_file = destination.wstring();
    }
    // Windows mutex leases are recursive for their owner. Keep the outer lease
    // through installation, save()/collection and failure cleanup as one unit.
    StoreLease lease(mutex_name_, error);
    if (!lease)
        return false;
    if (!imported_certificate.empty() && !write_atomic(imported_certificate, certificate, error))
        return false;
    if (!save(candidate, error)) {
        if (!imported_certificate.empty())
            DeleteFileW(imported_certificate.c_str());
        return false;
    }
    profile = std::move(candidate);
    return true;
}
bool ProfileStore::export_connection(const std::filesystem::path &path, const Profile &profile,
                                     std::wstring &error) const {
    Profile p = profile;
    if (!validate_profile(p, error))
        return false;
    lansyra::ConnectionFile connection;
    connection.name = utf8(p.name);
    connection.server = utf8(p.gateway);
    connection.protocol = p.protocol;
    if (!p.server_pin.empty()) {
        connection.trust = "pin";
        connection.pin = p.server_pin;
    } else if (!p.ca_file.empty()) {
        std::string ca;
        if (!read_file(p.ca_file, ca, error, 65536))
            return false;
        if (!valid_public_ca(ca, error))
            return false;
        connection.trust = "ca";
        connection.ca = base64(ca);
    }
    try {
        return write_atomic(path, connection.encode(), error);
    } catch (...) {
        error = L"无法导出公共配置，请检查连接字段。 / Invalid public connection fields.";
        return false;
    }
}
} // namespace vpn

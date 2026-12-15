#include "profile.h"
#include "certificate_lease.h"
#include "preferences_writer.h"
#include "hotp_counter.h"
#include "vendor/json.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace vpn;
namespace {
int passed = 0;
void check(bool result, const char *message) {
    if (!result)
        throw std::runtime_error(message);
    ++passed;
}
} // namespace
int main(int argc, char **argv) {
    const std::vector<Protocol> protocols{{"anyconnect", L"AnyConnect"}};
    if (argc == 3 && std::string(argv[1]) == "--probe-ca-lease") {
        const auto path = wide(argv[2]);
        const bool blocked = !DeleteFileW(path.c_str()) && GetLastError() == ERROR_SHARING_VIOLATION;
        Handle writer(CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        return blocked && !writer && GetLastError() == ERROR_SHARING_VIOLATION ? 0 : 1;
    }
    if (argc != 3) {
        std::cerr << "Supply a temporary directory and the public-profile corpus\n";
        return 2;
    }
    const auto root = std::filesystem::absolute(argv[1]) / wide(random_id());
    std::filesystem::create_directories(root);
    try {
        std::wstring error, normalized, origin;
        {
            ProfileStore imports(root / L"corpus");
            Profile imported;
            const std::filesystem::path corpus(argv[2]);
            check(!imports.import_connection(corpus / "pinned.vpn.fixture", imported, error, {{"gp", L"GP"}}),
                  "reject unsupported protocol before storing a profile");
            check(imports.import_connection(corpus / "pinned.vpn.fixture", imported, error, protocols) &&
                      imported.fixed_pin,
                  "shared pinned profile");
            check(imports.import_connection(corpus / "prompt.vpn.fixture", imported, error, protocols) &&
                      imported.server_pin.empty(),
                  "shared first-connection profile");
            check(!imports.import_connection(corpus / "ambiguous.vpn.fixture", imported, error, protocols),
                  "shared ambiguous policy");
            for (const char *name : {"ca", "ca-chain", "ca-der", "ca-junk", "ca-private", "ca-broken"}) {
                bool accepted = imports.import_connection(corpus / (std::string(name)+".vpn.fixture"), imported, error, protocols);
                check(accepted == (std::string(name)=="ca" || std::string(name)=="ca-chain"), "shared CA corpus");
                if (accepted) {
                    check(imports.export_connection(root / L"ca-roundtrip.vpn", imported, error), "CA export roundtrip");
                    Profile roundtrip;
                    ProfileStore destination(root / wide(std::string("roundtrip-")+name));
                    check(destination.import_connection(root / L"ca-roundtrip.vpn", roundtrip, error, protocols), "CA import roundtrip");
                }
            }
            const auto leased = root / L"leased-ca.pem";
            check(write_atomic(leased, "public trust", error), "create lease fixture");
            {
                auto lease = retain_certificate(leased.wstring());
                check(static_cast<bool>(lease), "retain active CA");
                wchar_t executable[32768];
                check(GetModuleFileNameW(nullptr, executable, 32768)>0, "lease child executable");
                std::wstring command = L"\"" + std::wstring(executable) + L"\" --probe-ca-lease \"" + leased.wstring() + L"\"";
                STARTUPINFOW startup{}; startup.cb=sizeof(startup);
                PROCESS_INFORMATION child{};
                check(CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                                     nullptr, nullptr, &startup, &child), "start CA lease child");
                Handle process(child.hProcess), thread(child.hThread);
                DWORD code=1;
                check(WaitForSingleObject(process.get(), 10000)==WAIT_OBJECT_0 &&
                      GetExitCodeProcess(process.get(), &code) && code==0, "other process cannot replace or remove active CA");
                check(!DeleteFileW(leased.c_str()) && GetLastError()==ERROR_SHARING_VIOLATION, "active CA cannot be deleted");
                check(!write_atomic(leased, "replacement", error), "active CA cannot be replaced");
                std::string contents;
                check(read_file(leased, contents, error) && contents=="public trust", "active CA remains readable");
            }
            check(DeleteFileW(leased.c_str()), "released CA can be collected");
        }
        check(normalize_gateway(L"192.168.19.253:10443", normalized, &origin) &&
                  normalized == L"https://192.168.19.253:10443",
              "plain gateway normalization");
        check(normalize_gateway(L"https://vpn.example.com/group", normalized, &origin) &&
                  origin == L"https://vpn.example.com:443",
              "gateway group path");
        check(!normalize_gateway(L"http://vpn.example.com", normalized) &&
                  !normalize_gateway(L"https://user:pass@vpn.example.com", normalized),
              "insecure gateway rejection");
        for (const auto &entry : std::vector<std::pair<std::wstring, std::wstring>>{
                 {L"VPN.Example.COM:10443", L"https://vpn.example.com:10443"},
                 {L"https://vpn.example.com:443", L"https://vpn.example.com"},
                 {L"例子.测试:10443", L"https://xn--fsqu00a.xn--0zwm56d:10443"},
                 {L"[2001:db8::1]:10443", L"https://[2001:db8::1]:10443"},
                 {L"https://[::1]/group", L"https://[::1]/group"},
                 {L"vpn_host.lan", L"https://vpn_host.lan"},
                 {L"vpn.example.com.", L"https://vpn.example.com."},
                 {L"vpn.example.com/group?key=value", L"https://vpn.example.com/group?key=value"}}) {
            check(normalize_gateway(entry.first, normalized) && normalized == entry.second,
                  "domain, IDN and IPv6 gateway normalization");
        }
        for (const auto &invalid : std::vector<std::wstring>{
                 L"vpn..example.com", L".vpn.example.com", L"-vpn.example.com", L"vpn-.example.com",
                 L"999.1.1.1", L"192.168.01.1", L"vpn.example.com:", L"vpn.example.com:65536",
                 L"https://@vpn.example.com", L"https://[2001:db8:::1]", L"https://[fe80::1%12]",
                 std::wstring(64, L'a') + L".example.com"}) {
            check(!normalize_gateway(invalid, normalized), "malformed gateway rejected before connection");
        }
        check(!normalize_gateway(L"vpn.example.com/" + std::wstring(4080, L'a'), normalized),
              "normalization expanded a gateway beyond its persistent limit");
        check(wide(utf8(L"中文配置")) == L"中文配置", "Unicode conversion");
        std::string encoded, decoded;
        check(protect_secret("Synthetic fixture password", "fixture-A", encoded, error) &&
                  unprotect_secret(encoded, "fixture-A", decoded) && decoded == "Synthetic fixture password",
              "DPAPI round trip");
        check(!unprotect_secret(encoded, "fixture-B", decoded), "DPAPI context isolation");
        Profile credential_source;
        credential_source.name = L"Credential value semantics";
        credential_source.password = "short-secret";
        credential_source.token = std::string(128, 't');
        credential_source.password_blob = "opaque-password";
        credential_source.token_blob = "opaque-token";
        Profile credential_target;
        credential_target.password = std::string(128, 'p');
        credential_target.token = "old-token";
        credential_target = credential_source;
        check(credential_target.password == credential_source.password &&
                  credential_target.token == credential_source.token &&
                  credential_target.name == credential_source.name,
              "credential copy assignment changed profile value semantics");
        const auto short_size = credential_source.password.size();
        const char *short_storage = credential_source.password.data();
        Profile credential_moved = std::move(credential_source);
        check(credential_moved.password == "short-secret" &&
                  credential_moved.token == std::string(128, 't') && credential_source.password.empty() &&
                  credential_source.token.empty(),
              "credential move did not transfer and clear the source");
        if (credential_source.password.data() == short_storage) {
            check(std::all_of(short_storage, short_storage + short_size,
                              [](char value) { return value == '\0'; }),
                  "short-string move left credential bytes in the source");
        }
        credential_target = std::move(credential_moved);
        credential_target = credential_target;
        check(credential_target.password == "short-secret" &&
                  credential_target.password_blob == "opaque-password" &&
                  credential_target.token_blob == "opaque-token" && credential_moved.password.empty(),
              "credential move/self assignment lost values");

        ProfileStore async_store(root / L"async-preferences");
        PreferencesWriter writer(async_store);
        Preferences unavailable_preferences;
        check(!writer.request(unavailable_preferences, error) && writer.flush(error),
              "an unstarted preference writer accepted work that could not complete");
        writer.start({});
        Handle preference_lease(CreateMutexW(
            nullptr, TRUE,
            (local_object_name(L"ProfileStore", async_store.directory()) + L".preferences").c_str()));
        Preferences async_preferences;
        async_preferences.language = Language::English;
        check(writer.request(async_preferences, error), "preference request was rejected");
        Sleep(350); // Hold the store lease beyond the debounce interval.
        async_preferences.log_level = 3;
        async_preferences.retry_failed = true;
        const auto request_at = GetTickCount64();
        check(writer.request(async_preferences, error), "preference request was rejected");
        const bool request_fast = GetTickCount64() - request_at < 100;
        const bool request_pending = writer.pending();
        ReleaseMutex(preference_lease.get());
        check(request_fast && request_pending && writer.flush(error),
              "queued preferences blocked on the cross-process store lease");
        std::vector<Profile> async_profiles;
        Preferences saved_preferences;
        check(async_store.load_metadata(async_profiles, saved_preferences, error) &&
                  saved_preferences.language == Language::English && saved_preferences.log_level == 3 &&
                  saved_preferences.retry_failed,
              "a newer pending preference snapshot was lost");
        for (int level = 0; level < 4; ++level) {
            async_preferences.log_level = level;
            check(writer.request(async_preferences, error), "preference request was rejected");
        }
        writer.stop();
        check(!writer.request(async_preferences, error), "a stopped preference writer accepted more work");
        check(async_store.load_metadata(async_profiles, saved_preferences, error) &&
                  saved_preferences.log_level == 3,
              "writer shutdown dropped the last queued preferences");
        check(write_atomic(async_store.directory() / L"preferences.json", "{corrupt", error),
              "asynchronous failure fixture creation");
        writer.start({});
        check(writer.request(async_preferences, error), "preference request was rejected");
        check(!writer.flush(error) && !error.empty(), "asynchronous save failure was not reported");
        auto failed_save = writer.take_result();
        check(failed_save && !failed_save->success && !failed_save->error.empty(),
              "save failure completion was lost");
        check(!writer.flush(error), "consuming a notification forgot the last save failure");
        writer.stop();
        unsigned save_attempts = 0;
        PreferencesWriter throwing_writer([&](const Preferences &, std::wstring &) {
            if (++save_attempts == 1)
                throw std::runtime_error("synthetic save exception");
            return true;
        });
        throwing_writer.start([] { throw std::runtime_error("synthetic notification exception"); });
        check(throwing_writer.request(async_preferences, error) && !throwing_writer.flush(error),
              "a persistence exception did not become a completed failed save");
        check(throwing_writer.request(async_preferences, error) && throwing_writer.flush(error),
              "the writer did not recover after a persistence or notification exception");
        throwing_writer.stop();
        ProfileStore store(root / L"中文便携数据");
        std::vector<Profile> profiles;
        Preferences preferences;
        check(store.load(profiles, preferences, error) && profiles.empty() &&
                  preferences.language == Language::Chinese && !preferences.retry_failed &&
                  preferences.auto_connect.empty(),
              "fresh portable store defaults to Chinese");
        Profile first;
        first.name = L"测试网关";
        first.gateway = L"127.0.0.1:10443";
        first.username = "fixture-user";
        first.password = "Synthetic fixture password";
        first.batch_mode = true;
        first.token = "base32:TESTFIXTURE";
        first.token_type = 2;
        check(store.save(first, error) && first.id.size() == 32, "new profile save");
        std::string raw;
        check(read_file(store.directory() / L"profiles.json", raw, error) &&
                  raw.find(first.password) == std::string::npos && raw.find(first.token) == std::string::npos,
              "profile secrets are not plaintext");
        check(store.load(profiles, preferences, error) && profiles.size() == 1 &&
                  profiles[0].password == first.password && profiles[0].name == first.name,
              "portable profile load");
        Profile second;
        second.name = L"Second gateway";
        second.gateway = L"vpn.example.com/group";
        check(store.save(second, error) && store.load(profiles, preferences, error) && profiles.size() == 2,
              "multiple profiles");
        Profile duplicate = second;
        duplicate.id.clear();
        duplicate.name = L"SECOND GATEWAY";
        check(!store.save(duplicate, error), "duplicate display names rejected");
        preferences.language = Language::English;
        preferences.start_minimized = true;
        preferences.auto_connect = second.id;
        preferences.retry_failed = true;
        check(read_file(store.directory() / L"profiles.json", raw, error),
              "could not inspect stored credentials");
        auto encrypted_before = nlohmann::json::parse(raw)["profiles"][0]["password_dpapi"];
        check(store.save_preferences(preferences, error) && store.load(profiles, preferences, error) &&
                  profiles.size() == 2 && preferences.language == Language::English &&
                  preferences.retry_failed && preferences.auto_connect == second.id,
              "preferences preserve profiles");
        check(read_file(store.directory() / L"profiles.json", raw, error) &&
                  nlohmann::json::parse(raw)["profiles"][0]["password_dpapi"] == encrypted_before,
              "a preference update re-encrypted unchanged credentials");
        FILETIME marker{12345, 30000000};
        {
            Handle file(CreateFileW((store.directory() / L"profiles.json").c_str(), FILE_WRITE_ATTRIBUTES,
                                    FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
            check(file && SetFileTime(file.get(), nullptr, nullptr, &marker),
                  "could not mark unchanged fixture");
        }
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        check(store.save_preferences(preferences, error) &&
                  GetFileAttributesExW((store.directory() / L"profiles.json").c_str(), GetFileExInfoStandard,
                                       &attributes) &&
                  CompareFileTime(&marker, &attributes.ftLastWriteTime) == 0,
              "identical preferences rewrote the file");
        {
            Handle locked(CreateFileW((store.directory() / L"profiles.json").c_str(), GENERIC_READ, 0,
                                      nullptr, OPEN_EXISTING, 0, nullptr));
            check(locked.get() != INVALID_HANDLE_VALUE, "could not exclusively lock the profile fixture");
            preferences.log_level = 2;
            check(store.save_preferences(preferences, error),
                  "preference updates tried to read the exclusively locked profile file");
        }
        auto invalid_preferences = preferences;
        invalid_preferences.auto_connect = "invalid-id";
        check(!store.save_preferences(invalid_preferences, error) &&
                  store.load(profiles, preferences, error) && preferences.auto_connect == second.id,
              "invalid automatic profile overwrote valid preferences");
        check(store.update_secrets(
                  first.id, first.gateway, [](Profile &p) { p.password = "New fixture password"; }, error),
              "session credentials update");
        check(!store.update_secrets(
                  first.id, L"other.example.com", [](Profile &p) { p.password = "Wrong origin password"; },
                  error),
              "old origin cannot update credentials");
        check(store.export_connection(root / L"fixture.vpn", first, error), "public profile export");
        check(read_file(root / L"fixture.vpn", raw, error) && raw.find("fixture-user") == std::string::npos &&
                  raw.find("password") == std::string::npos,
              "export excludes credentials");
        ProfileStore imported(root / L"imported");
        Profile imported_profile;
        check(imported.import_connection(root / L"fixture.vpn", imported_profile, error, protocols) &&
                  imported_profile.gateway == L"https://127.0.0.1:10443",
              "public vpn import");
        ProfileStore concurrent(root / L"concurrent-import");
        Profile base;
        base.name = L"Existing";
        base.gateway = L"https://base.example.com";
        check(concurrent.save(base, error), "concurrent import fixture");
        auto ca_import = root / L"public-ca.vpn";
        check(write_atomic(
                  ca_import,
                  "[VPN]\nVersion=1\nTrust=ca\nName=Imported "
                  "CA\nServer=https://"
                  "fixture.example.com\nCABase64="
                  "LS0tLS1CRUdJTiBDRVJUSUZJQ0FURS0tLS0tCk1JSUNxekNDQVpPZ0F3SUJBZ0lCQVRBTkJna3Foa2lHOXcwQkFRc0"
                  "ZBREFaTVJjd0ZRWURWUVFEREE1eVpYWnAKWlhjdFptbDRkSFZ5WlRBZUZ3MHlOakV3TWpNeU1ERTROVFJhRncweU5q"
                  "RXdNalV5TURFNE5UUmFNQmt4RnpBVgpCZ05WQkFNTURuSmxkbWxsZHkxbWFYaDBkWEpsTUlJQklqQU5CZ2txaGtpRz"
                  "l3MEJBUUVGQUFPQ0FROEFNSUlCCkNnS0NBUUVBc3luZk1jU0Q0TStCTHJ5ZEJDZmxuTVRaYzFSRkZ1ZTQzR09QY3lV"
                  "bmNVaGNzZFYzYk50bXhLU0gKNUVrVWxMQnVSUzJIeFNFNEFqeUdwNGZrNGdBMXF3MVZ4ZmszU3N5VTdXTkZobVd0d1"
                  "M3UEFVaGF5YlBZemE1QwoybjMvS21LRXQza25aV24vTGl1RXR5NUM4c3plcTdYYXMrYi9RSzd4aUxQV3N0NXM4MUlv"
                  "ZWRTK1FjbnFVejZ4CjhMWmthQnZwSGd4RTN5M3JSNHdQcUhUVVZOKzF4V25TN2d5WmFqVytjc1d2V2xBOGJZQ3ZEWU"
                  "5acytucVcwRzkKRkFNcEpQSVhucUpVVnlVaVBNZ2hBYWxiZDlVVFFRWVBleXBYNnpyMWFHR0o4ZmxzbEtmcDNEdXF3"
                  "SXBPL2E5dwpuVG1Zc0xsemNQRzRPdVV5enJYamlKWVVKb1lyeXdJREFRQUJNQTBHQ1NxR1NJYjNEUUVCQ3dVQUE0SU"
                  "JBUUIwCk1xZ1BoYS9PUy9sSnRXWjF5aVpHQ1pmK3BoSlVnelQ3L21QeEFOaFFwK1BKTS9rSGc4L2JtSENMbThVM0s3"
                  "a3IKQVFrTVJyYWpCT2xGQkNRNmxjczlYWXBDbUpValFkczV0bEtkTW05ckcxZjArMmZGMWZ0N1lSU2lFMGltd1ZJYQ"
                  "pWUi9lM1M0dU1pREptTG5OczU3a1Z4dkpNNmthMVNjWlpMZmRNWlduZ0RWOFFjQ2hsMXlkS0xSNE5IMW1LWDZECndF"
                  "Y2VRZU16N3RHQ0kvWkg2MFN2cnVVV0lGWVl1cjhjNm1iNUdaNW14Y1F5VXpnR0Zjbjl5Zk02V3NjY3hCbHQKd0VaN2"
                  "dkQVJ2QVNCY3VPU1pueXd4aXdHTmt5TVRaczMyZmordkRvNktabjQrM3d1bUtja3JHblVHaVk2dW1hZgplbU82a1dH"
                  "enRHby9MeWFSbFJnbAotLS0tLUVORCBDRVJUSUZJQ0FURS0tLS0tCg==\n",
                  error),
              "public CA import fixture");
        Handle lease(
            CreateMutexW(nullptr, TRUE, local_object_name(L"ProfileStore", concurrent.directory()).c_str()));
        Handle entered(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        Profile imported_ca;
        bool import_ok = false;
        std::wstring import_error;
        std::thread importer([&] {
            SetEvent(entered.get());
            import_ok = concurrent.import_connection(ca_import, imported_ca, import_error, protocols);
        });
        WaitForSingleObject(entered.get(), 2000);
        // Let an unlocked import stage its CA, then run the competing collector.
        Sleep(200);
        const bool saved = concurrent.save(base, error);
        ReleaseMutex(lease.get());
        importer.join();
        check(saved && import_ok && std::filesystem::exists(imported_ca.ca_file),
              "a concurrent save collected the CA of a successful import");
        Profile rejected_import;
        const bool rejected = !concurrent.import_connection(ca_import, rejected_import, error, protocols);
        size_t certificate_count = 0;
        for (const auto &entry :
             std::filesystem::directory_iterator(concurrent.directory() / L"certificates"))
            if (entry.is_regular_file())
                ++certificate_count;
        check(rejected && certificate_count == 1 && std::filesystem::exists(imported_ca.ca_file),
              "failed import left an orphan or removed another profile's CA");
        check(store.load_metadata(profiles, preferences, error) && profiles.front().password.empty() &&
                  !profiles.front().password_blob.empty(),
              "metadata refresh decrypted stored credentials");
        ProfileStore::unlock(profiles.front());
        check(profiles.front().password == "New fixture password" && !profiles.front().secret_unavailable,
              "selected metadata credentials could not be unlocked");
        check(store.remove(second.id, error) && store.load(profiles, preferences, error) &&
                  profiles.size() == 1 && preferences.auto_connect.empty(),
              "profile deletion");
        check(!store.update_secrets(
                  second.id, second.gateway, [](Profile &p) { p.password = "do-not-recreate"; }, error),
              "late session cannot recreate a removed profile");
        first = profiles.front();
        first.username = std::string(8192, 'u');
        first.group = std::string(8192, 'g');
        check(store.save(first, error) && store.load(profiles, preferences, error) &&
                  profiles.front().username == first.username && profiles.front().group == first.group,
              "maximum accepted authentication fields survive reopening the store");
        first.username.push_back('u');
        check(!store.save(first, error), "oversized authentication fields cannot corrupt the store");
        first = profiles.front();
        first.gateway = L"different.example.com";
        check(store.save(first, error) && first.password.empty(), "changed gateway clears saved password");
        const auto explicit_pin = "pin-sha256:" + std::string(43, 'A') + "=";
        first.gateway = L"new-pinned.example.com";
        first.server_pin = explicit_pin;
        first.fixed_pin = true;
        ProfileEdits pin_edit;
        pin_edit.pin = true;
        check(store.save(first, error, pin_edit) && store.load(profiles, preferences, error) &&
                  profiles.front().fixed_pin && profiles.front().server_pin == explicit_pin,
              "explicit pin for replacement gateway survives reopening");
        first.gateway = L"other.example.com";
        check(store.save(first, error) && !first.fixed_pin && first.server_pin.empty(),
              "changing gateway without an explicit pin clears inherited trust");
        first.gateway = L"explicit-credentials.example.com";
        first.username = "new-user";
        first.group = "new-group";
        first.token_type = 3;
        first.token = "base32:JBSWY3DPEHPK3PXP,4";
        ProfileEdits credential_edit;
        credential_edit.username = credential_edit.group = credential_edit.token = true;
        check(store.save(first, error, credential_edit) && store.load(profiles, preferences, error) &&
                  profiles.front().username == "new-user" && profiles.front().group == "new-group" &&
                  profiles.front().token == first.token,
              "new explicit credentials survive an origin change");
        std::string next_token;
        check(next_hotp_counter(first.token, next_token) && next_token == "base32:JBSWY3DPEHPK3PXP,5",
              "HOTP next counter");
        check(store.reserve_hotp(first.id, first.gateway, first.token, next_token, error) &&
                  !store.reserve_hotp(first.id, first.gateway, first.token, next_token, error),
              "HOTP reservation rejects a reused counter");
        check(store.load(profiles, preferences, error) && profiles.front().token == next_token,
              "HOTP reservation is durable before authentication");
        std::string after_token;
        check(next_hotp_counter(next_token, after_token), "next HOTP test counter");
        const auto token_file = store.directory() / L"profiles.json";
        check(SetFileAttributesW(token_file.c_str(), FILE_ATTRIBUTE_READONLY), "read-only HOTP fixture");
        const bool reserved = store.reserve_hotp(first.id, first.gateway, next_token, after_token, error);
        SetFileAttributesW(token_file.c_str(), FILE_ATTRIBUTE_NORMAL);
        check(!reserved && store.load(profiles, preferences, error) && profiles.front().token == next_token,
              "a failed HOTP write preserves the previous counter and reports failure");
        for (const auto &invalid :
             {"base32:SECRET", "base32:SECRET,-1", "base32:SECRET,2147483647",
              "otpauth://hotp/test?counter=1&counter=2", "otpauth://hotp/test?counter=x"})
            check(!next_hotp_counter(invalid, after_token), "invalid HOTP counters rejected");
        check(next_hotp_counter("otpauth://hotp/test?secret=ABC&counter=9&issuer=Fixture", after_token) &&
                  after_token == "otpauth://hotp/test?secret=ABC&counter=10&issuer=Fixture",
              "HOTP URI preserves other fields");
        auto path = store.directory() / L"profiles.json";
        check(write_atomic(path, "{invalid fixture JSON", error), "write corrupt fixture");
        check(!store.load(profiles, preferences, error) && store.save_preferences(preferences, error),
              "independent preferences do not depend on corrupt profile data");
        check(read_file(path, raw, error) && raw == "{invalid fixture JSON", "corrupt original retained");
        ProfileStore bounded(root / L"bounded");
        nlohmann::json large{{"schema", 3}, {"profiles", nlohmann::json::array()}};
        for (unsigned i = 0; i < 490; ++i) {
            auto id = random_id();
            large["profiles"].push_back({{"id", id},
                                         {"name", "Boundary " + std::to_string(i)},
                                         {"gateway", "https://vpn.example.com"},
                                         {"username", std::string(8192, 'u')},
                                         {"group", std::string(8192, 'g')}});
        }
        check(write_atomic(bounded.directory() / L"profiles.json", large.dump(), error) &&
                  bounded.load(profiles, preferences, error),
              "bounded fixture could not load");
        check(bounded.save_preferences(preferences, error), "valid aggregate configuration rejected");
        check(read_file(bounded.directory() / L"profiles.json", raw, error),
              "could not retain bounded original");
        auto expanded = profiles.front();
        expanded.ca_file = expanded.certificate_file = expanded.key_file = expanded.script =
            std::wstring(32760, L'a');
        check(!bounded.save(expanded, error), "aggregate configuration exceeded its own read limit");
        std::string retained;
        check(read_file(bounded.directory() / L"profiles.json", retained, error) && retained == raw &&
                  bounded.load(profiles, preferences, error),
              "aggregate rejection damaged the original");

        ProfileStore certificates(root / L"managed-certificates");
        Profile ca_profile;
        ca_profile.name = L"Managed CA";
        ca_profile.gateway = L"vpn.example.com";
        check(certificates.save(ca_profile, error), "CA fixture profile save");
        auto ca_path = certificates.directory() / L"certificates" / (wide(ca_profile.id) + L"-ca.pem");
        check(write_atomic(ca_path, "synthetic public CA", error), "CA fixture creation");
        ca_profile.ca_file = ca_path.wstring();
        check(certificates.save(ca_profile, error) && std::filesystem::exists(ca_path),
              "referenced CA was removed");
        auto external = certificates.directory() / L"certificates" / L"administrator.pem";
        check(write_atomic(external, "administrator-owned public CA", error), "external CA fixture creation");
        Profile shared_ca = ca_profile;
        shared_ca.id.clear();
        shared_ca.name = L"Shared CA";
        check(certificates.save(shared_ca, error) && certificates.remove(ca_profile.id, error) &&
                  std::filesystem::exists(ca_path),
              "removing a profile deleted another profile's CA");
        check(certificates.remove(shared_ca.id, error) && !std::filesystem::exists(ca_path) &&
                  std::filesystem::exists(external),
              "CA cleanup escaped program-managed orphan files");
        ProfileStore unicode(root / L"unicode-contracts");
        Profile unicode_profile;
        unicode_profile.name = L"Unicode round trip";
        unicode_profile.gateway = L"https://vpn.example.com/" + std::wstring(3000, L'路');
        unicode_profile.ca_file = (unicode.directory() / std::wstring(20000, L'证')).wstring();
        unicode_profile.certificate_file = unicode_profile.key_file = unicode_profile.script =
            unicode_profile.ca_file;
        check(unicode.save(unicode_profile, error) && unicode.load(profiles, preferences, error) &&
                  profiles.front().gateway == unicode_profile.gateway &&
                  profiles.front().ca_file == unicode_profile.ca_file &&
                  profiles.front().script == unicode_profile.script,
              "valid UTF-16 fields exceeded the JSON UTF-8 read limits");
        std::cout
            << "{\"passed\":" << passed
            << ",\"boundary\":\"Synthetic portable profiles and current-user DPAPI; no VPN connection\"}\n";
        return 0;
    } catch (const std::exception &exception) {
        std::cerr << "Profile regression failed: " << exception.what() << "\n";
        return 1;
    }
}

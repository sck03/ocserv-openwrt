#include "profile_repository.h"
#include "profile_editor.h"
#include "credentials.h"
#include <utility>

namespace lansyra {
namespace {
struct Operation {
    NMClient *client;
    std::string id, ca;
    std::shared_ptr<ImportedProfile> imported;
    ProfileCompletion completed;
    ~Operation() { g_object_unref(client); }
    void finish(bool ok) {
        std::unique_ptr<Operation> owner(this);
        if (ok) {
            if (imported) imported->retained = true;
            prune_profile_certificates(nm_client_get_connections(client), id, ca);
        }
        completed(ok, id);
    }
};
} // namespace

void save_profile(NMClient *client, NMRemoteConnection *existing, const ProfileDraft &draft,
                  std::shared_ptr<ImportedProfile> imported, ProfileCompletion completed) {
    auto *candidate = profile_candidate(existing ? NM_CONNECTION(existing) : nullptr, draft.name,
                                        draft.server, draft.username, draft.ca, draft.intent);
    const char *configuredCA = nm_setting_vpn_get_data_item(nm_connection_get_setting_vpn(candidate), "cacert");
    const std::string ca = configuredCA ? configuredCA : "";
    if (imported && ca != imported->ca) imported.reset();
    auto *operation = new Operation{NM_CLIENT(g_object_ref(client)), nm_connection_get_uuid(candidate),
                                    ca, std::move(imported), std::move(completed)};
    if (existing) g_object_ref(existing);
    auto persist = [candidate, existing, operation]() {
      if (existing) {
        // Never mutate NetworkManager's cached connection before authorization succeeds.
        GVariant *settings = nm_connection_to_dbus(candidate, NM_CONNECTION_SERIALIZE_ALL);
        nm_remote_connection_update2(existing, settings, NM_SETTINGS_UPDATE2_FLAG_TO_DISK, nullptr, nullptr,
            [](GObject *object, GAsyncResult *result, gpointer data) {
                GError *failure = nullptr;
                GVariant *reply = nm_remote_connection_update2_finish(NM_REMOTE_CONNECTION(object), result, &failure);
                const bool ok = reply != nullptr;
                if (reply) g_variant_unref(reply);
                g_clear_error(&failure);
                static_cast<Operation *>(data)->finish(ok);
            }, operation);
        g_variant_unref(settings);
      } else {
        nm_client_add_connection_async(operation->client, candidate, TRUE, nullptr,
            [](GObject *object, GAsyncResult *result, gpointer data) {
                GError *failure = nullptr;
                auto *profile = nm_client_add_connection_finish(NM_CLIENT(object), result, &failure);
                const bool ok = profile != nullptr;
                g_clear_object(&profile);
                g_clear_error(&failure);
                static_cast<Operation *>(data)->finish(ok);
            }, operation);
      }
      if (existing) g_object_unref(existing);
      g_object_unref(candidate);
    };
    if (profile_source_changed(existing ? NM_CONNECTION(existing) : nullptr, draft.server)) {
        // Clear the helper's persistent keyring before publishing a different origin.
        // A failed update may require reauthentication, but cannot reuse the old password.
        clear_credentials(operation->id.c_str(), [persist, candidate, existing, operation](GError *error) {
            if (!error) { persist(); return; }
            g_object_unref(candidate);
            g_object_unref(existing);
            operation->finish(false);
        });
    } else persist();
}

void delete_profile(NMClient *client, NMRemoteConnection *profile, ProfileCompletion completed) {
    auto *operation = new Operation{NM_CLIENT(g_object_ref(client)), nm_connection_get_uuid(NM_CONNECTION(profile)),
                                    {}, {}, std::move(completed)};
    g_object_ref(profile);
    clear_credentials(operation->id.c_str(), [profile, operation](GError *error) {
      if (error) { g_object_unref(profile); operation->finish(false); return; }
      nm_remote_connection_delete_async(profile, nullptr,
        [](GObject *object, GAsyncResult *result, gpointer data) {
            GError *failure = nullptr;
            const bool ok = nm_remote_connection_delete_finish(NM_REMOTE_CONNECTION(object), result, &failure);
            g_clear_error(&failure);
            static_cast<Operation *>(data)->finish(ok);
        }, operation);
      g_object_unref(profile);
    });
}
} // namespace lansyra

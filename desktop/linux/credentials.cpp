#include "credentials.h"
#include <libsecret/secret.h>
#include <memory>
#include <utility>

namespace lansyra {
void clear_credentials(const char *uuid, std::function<void(GError *)> completed) {
    static const SecretSchema schema = [] {
        SecretSchema value{};
        value.name = "org.freedesktop.NetworkManager.openconnect";
        value.flags = SECRET_SCHEMA_DONT_MATCH_NAME;
        value.attributes[0] = {"vpn_uuid", SECRET_SCHEMA_ATTRIBUTE_STRING};
        return value;
    }();
    auto *callback = new std::function<void(GError *)>(std::move(completed));
    secret_password_clear(&schema, nullptr,
        [](GObject *, GAsyncResult *result, gpointer data) {
            std::unique_ptr<std::function<void(GError *)>> callback(
                static_cast<std::function<void(GError *)> *>(data));
            GError *error = nullptr;
            secret_password_clear_finish(result, &error);
            (*callback)(error);
            g_clear_error(&error);
        }, callback, "vpn_uuid", uuid, nullptr);
}
}

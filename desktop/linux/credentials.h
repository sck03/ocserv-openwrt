#pragma once
#include <glib.h>
#include <functional>

namespace lansyra {
// The authentication helper owns passwords under this connection UUID.
// Completion runs on the GLib main context; an absent item is success.
void clear_credentials(const char *uuid, std::function<void(GError *)> completed);
}

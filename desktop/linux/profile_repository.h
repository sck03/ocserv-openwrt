#pragma once
#include "profile_settings.h"
#include <functional>
#include <memory>

namespace lansyra {
struct ProfileDraft;
using ProfileCompletion = std::function<void(bool, const std::string &)>;
// Callbacks run on the GLib main context. The caller keeps its UI operation alive until completion.
void save_profile(NMClient *client, NMRemoteConnection *existing, const ProfileDraft &draft,
                  std::shared_ptr<ImportedProfile> imported, ProfileCompletion completed);
void delete_profile(NMClient *client, NMRemoteConnection *profile, ProfileCompletion completed);
} // namespace lansyra

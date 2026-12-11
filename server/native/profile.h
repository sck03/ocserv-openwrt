/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_PROFILE_H
#define LANSYRA_PROFILE_H
#include "policy.h"

typedef enum { PROFILE_PIN, PROFILE_CA, PROFILE_ADDRESS } ProfileMode;
typedef struct { char *url; char host[254]; const char *platform; ProfileMode mode; } ClientProfile;
const char *client_profile_mode(ProfileMode);
J *client_targets(void);
bool client_profile_validate(J *,J *,const char *,const char *,const char *,ClientProfile *,Error *);
char *client_profile_encode(const ClientProfile *,const char *value);
void client_profile_free(ClientProfile *);
#endif

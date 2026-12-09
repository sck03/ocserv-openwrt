/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_SESSION_STORE_H
#define LANSYRA_SESSION_STORE_H
#include "system.h"
#define SESSION_LIMIT 8192
typedef struct { const char *root; size_t count; } SessionStore;
typedef bool (*BindingRevoker)(J *,void *,Error *);
/* Callers hold the access lease, separate from the management lease. Rebuilds
 * update ownership metadata only and never authorize network traffic. */
bool sessions_open(SessionStore *,const char *,Error *);
J *sessions_get(SessionStore *,const char *,Error *);
J *sessions_all(SessionStore *,Error *);
bool sessions_add(SessionStore *,J *,Error *);
bool sessions_remove(SessionStore *,J *,BindingRevoker,void *,Error *);
bool sessions_clear(SessionStore *,Error *);
#endif

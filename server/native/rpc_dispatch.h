/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_RPC_DISPATCH_H
#define LANSYRA_RPC_DISPATCH_H
#include "backend.h"

#define RPC_PAYLOAD_LIMIT ((size_t)65536)
#define RPC_MESSAGE_LIMIT (RPC_PAYLOAD_LIMIT*6+4096)
#define RPC_REPLY_LIMIT ((size_t)4194304)

typedef struct {
    const char *session,*peer; /* From an authenticated, local HTTP adapter. */
    bool read;
    BackendPermissions permissions;
} RpcIdentity;
typedef struct {
    J *(*query)(const char *,J *,const BackendPermissions *,const char *,Error *);
    J *(*action)(J *,const char *,Error *);
    J *(*submit)(J *,const char *,Error *);
    J *(*operation)(const char *,const char *,Error *);
} RpcBackend;

/* Browser payload cannot define its own session, permission or peer. */
J *rpc_dispatch(const RpcBackend *,const RpcIdentity *,const char *method,J *parameters,const char *raw_action,Error *);
J *rpc_reply(J *owned_result,const Error *);
bool rpc_session_id(const char *);
#endif

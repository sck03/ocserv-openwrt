/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_RPC_LOCAL_H
#define LANSYRA_RPC_LOCAL_H
#include "rpc_dispatch.h"

/* Only the privileged LuCI bridge owns the anonymous input descriptor.
 * Nothing here registers a directly callable ubus method or HTTP listener. */
bool rpc_local(int fd,const RpcBackend *,Error *);
#endif

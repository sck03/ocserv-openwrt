/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_READ_MODEL_H
#define LANSYRA_READ_MODEL_H
#include "backend.h"

typedef struct {
    const char *version,*ui_version,*mptcp;
    bool terminate,autostart,installation_pending;
} ReadCapabilities;

/* The result owns its fields and contains only projected UI data. Callers
 * supply permissions already verified by the transport, not JSON input. */
J *project_configuration(Snapshot *,const BackendPermissions *,const ReadCapabilities *);
/* Root CLI, not an RPC route. Project only health metadata, never accounts
 * or raw configuration. Observations are passed in for fixture testing. */
J *project_diagnostics(Snapshot *,const ReadCapabilities *,bool running);
J *backend_diagnostics(Error *);
bool read_package_version(const char *path,char [65]);
const char *mptcp_policy(const char *,size_t);
#endif

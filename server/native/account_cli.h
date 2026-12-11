/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_ACCOUNT_CLI_H
#define LANSYRA_ACCOUNT_CLI_H
#include "backend.h"
#include <stdio.h>

J *account_cli_request(const Snapshot *,const char *name,const char *mode,const char *password,Error *);
bool account_cli(const char *command,const char *name,const char *mode,FILE *input,Error *);
#endif

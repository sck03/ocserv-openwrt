/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_LOG_H
#define LANSYRA_GUARD_LOG_H
#include "system.h"

/* Bounded, volatile diagnostics; logging failures never interrupt recovery. */
J *guard_log_project(J *rows,int64_t now);
J *guard_log_read(void);
void guard_log_prune(void);
void guard_log_event(const char *step,const char *code);
#endif

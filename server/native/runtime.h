/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_RUNTIME_H
#define LANSYRA_RUNTIME_H
#include "backend.h"
typedef int (*RuntimeCommand)(const char *const [],unsigned,Text *,void *);
typedef struct { RuntimeCommand execute; void *context; } RuntimeRunner;
bool runtime_check_at(const char *,const char *,const char *,RuntimeRunner *,Error *);
#endif

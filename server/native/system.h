/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_SYSTEM_H
#define LANSYRA_SYSTEM_H
#include "policy.h"
#include "posix_io.h"
bool file_json_write(const char *path, J *value, size_t limit, Error *error);
J *file_json_read(const char *path, size_t limit, Error *error);
#endif

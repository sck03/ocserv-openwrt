/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_CERTIFICATE_MATERIAL_H
#define LANSYRA_CERTIFICATE_MATERIAL_H
#include "certificate.h"
#include "posix_io.h"

bool certificate_material_read(const char *,File *);
void certificate_key_free(File *);
/* The caller owns both buffers, including after failure. */
bool certificate_pair_read(const char *,const char *,File *,File *,char [56],Error *);
#endif

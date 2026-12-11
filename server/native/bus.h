/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_BUS_H
#define LANSYRA_BUS_H
#include "system.h"
/* Queries only: no automatic retries of mutations, including after timeout. */
J *bus_call(const char *,const char *,J *,unsigned,Error *);
J *bus_call_socket(const char *,const char *,const char *,J *,unsigned,Error *);
#endif

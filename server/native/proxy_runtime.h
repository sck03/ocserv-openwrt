/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_PROXY_RUNTIME_H
#define LANSYRA_PROXY_RUNTIME_H
#include "service.h"
bool proxy_process_running(J *,const char *);
bool proxy_target_ports(J *,const char *,unsigned *,size_t,size_t *);
bool proxy_proc_port_line(const char *,unsigned *,char[3]);
#endif

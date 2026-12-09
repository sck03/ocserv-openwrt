/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_PROXY_CONFIG_H
#define LANSYRA_PROXY_CONFIG_H
#include "network_config.h"
typedef bool (*FileReader)(const char *,size_t,File *,void *,Error *);
extern const char *const proxy_names[7];
const char *proxy_select(Config *,J *,Error *);
char *proxy_template(const char *,bool,Error *);
J *proxy_plan(Config *,J *,FileReader,void *,Error *);
bool proxy_matches(Config *,J *);
bool proxy_apply(Config *,J *,Error *);
#endif

/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_CONFIG_H
#define LANSYRA_CONFIG_H
#include "system.h"
struct uci_context;
typedef struct { struct uci_context *context; } Config;
bool config_open(Config *, Error *);
void config_close(Config *);
bool config_import(Config *,const char *,const File *,Error *);
bool config_load(Config *,const char *,Error *);
bool config_export(Config *,const char *,File *,Error *);
J *config_sections(Config *,const char *,const char *);
J *config_section(Config *,const char *,const char *);
bool config_anonymous(Config *,const char *,const char *);
const char *config_get(Config *,const char *,const char *,const char *,const char *);
bool config_set(Config *,const char *,const char *,const char *,J *,Error *);
bool config_string(Config *,const char *,const char *,const char *,const char *,Error *);
bool config_delete(Config *,const char *,const char *,const char *,Error *);
bool config_add(Config *,const char *,const char *,char **,Error *);
bool config_reorder(Config *,const char *,const char *,unsigned,Error *);
bool config_replace(Config *,const char *,const char *,J *,Error *);
bool config_pending(const char *,Error *);
#endif

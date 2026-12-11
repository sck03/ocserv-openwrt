/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_SERVICE_H
#define LANSYRA_SERVICE_H
#include "backend.h"
typedef int (*ServiceCommand)(const char *const [],unsigned,Text *,void *);
typedef struct {
    const char *init_dir,*pid_file,*proc_root;
    ServiceCommand execute;
    void (*pause)(unsigned,void *);
    void *context;
} ServiceRuntime;
bool service_running_at(const ServiceRuntime *);
bool service_wait_at(ServiceRuntime *,bool,unsigned,unsigned,const char *,Error *);
bool service_command_at(ServiceRuntime *,const char *,unsigned,const char *,Error *);
bool service_version_parse(const char *,char [64]);
bool service_version_supported(const char *);
bool service_version(char [64],Error *);
J *service_action_at(ServiceRuntime *,J *,void (*invalidate)(void *),Error *);
#endif

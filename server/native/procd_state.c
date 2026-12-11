/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "posix_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Also usable before the native backend is installed and after removal. */
ProcdState procd_state(const char *name,ProcdCommand execute) {
    size_t length=strlen(name);
    if(!length || length>40 || length!=strspn(name,"abcdefghijklmnopqrstuvwxyz0123456789-")) return PROCD_UNKNOWN;
    char request[64]; snprintf(request,sizeof(request),"{\"name\":\"%s\"}",name);
    const CommandOptions budget={.timeout_ms=3000,.limit=32768};
    const char *const lookup[]={"/bin/ubus","-S","-t","2","call","service","list",request,NULL};
    Text output={0},flags={0}; ProcdState state=PROCD_UNKNOWN;
    if(execute(lookup,&budget,&output) || !output.length || output.data[0]!='{' || strlen(output.data)!=output.length) goto done;
    char field[80]; snprintf(field,sizeof(field),"@['%s'].instances.*.running",name);
    const char *const filter[]={"/usr/bin/jsonfilter","-s",output.data,"-e",field,NULL};
    int result=execute(filter,&budget,&flags);
    if(result==1 && !flags.length) state=PROCD_STOPPED;
    else if(!result && flags.length) {
        bool running=false; size_t offset=0;
        while(offset<flags.length) {
            if(flags.length-offset>=5 && !memcmp(flags.data+offset,"true\n",5)) { running=true; offset+=5; }
            else if(flags.length-offset>=6 && !memcmp(flags.data+offset,"false\n",6)) offset+=6;
            else goto done;
        }
        state=running ? PROCD_RUNNING : PROCD_STOPPED;
    }
done:
    free(output.data); free(flags.data); return state;
}

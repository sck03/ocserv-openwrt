/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Called only inside a temporary Linux network namespace. */
#include "route_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int run(const char *const argv[],unsigned timeout,Text *out,void *context) {
    (void)context;
    if(!str_eq(argv[1],"-N")) puts("mutate");
    CommandOptions options={.timeout_ms=timeout,.limit=1024*1024}; return command_run(argv,&options,out);
}
static bool gate(void *context,Error *error) {
    const char *const command[]={"/usr/sbin/nft","-f",context,NULL};
    CommandOptions options={.timeout_ms=3000,.limit=COMMAND_LIMIT};
    puts("gate"); return command_run(command,&options,NULL)==0 || fail(error,"access_apply_failed");
}
int main(int argc,char **argv) {
    if(argc!=4 || (strcmp(argv[1],"apply") && strcmp(argv[1],"clear"))) return 2;
    RouteRuntime runtime={.state_path=argv[2],.execute=run,.gate=gate,.context=argv[3]};
    Error error={0}; bool ok;
    if(str_eq(argv[1],"apply")) {
        J *settings=settings_defaults();
        put_string(settings,"account_policy","1"); put_string(settings,"home_network","192.168.19.0/24");
        put_string(settings,"direct_gateway","192.168.19.1"); put_string(settings,"direct_dns","192.168.19.1");
        ok=routes_apply(&runtime,settings,"br-lan","192.168.19.2",&error); json_object_put(settings);
    } else ok=routes_clear(&runtime,&error);
    if(!ok) fprintf(stderr,"%s\n",error.code ? error.code : "internal_error");
    return ok ? 0 : 1;
}

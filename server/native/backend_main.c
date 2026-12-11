/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "account_cli.h"
#include "backend.h"
#include "certificate.h"
#include "guard_runtime.h"
#include "guard_watch.h"
#include "maintenance_network.h"
#include "operation.h"
#include "proxy_lifecycle.h"
#include "read_model.h"
#include "rpc_local.h"
#include <limits.h>
#include <stdio.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>

static J *run_action(J *request,Error *error,void *context) {
    (void)context; return backend_action(request,NULL,error);
}
static const Operation operations={.execute=run_action};
static J *submit(J *request,const char *session,Error *error) {
    bool launch=false; J *receipt=operation_submit(&operations,request,session,&launch,error);
    if(receipt && launch) {
        const char *const argv[]={"/etc/init.d/ocserv-easy-operation","start",string_value(member(receipt,"id")),NULL};
        const CommandOptions opts={.timeout_ms=5000,.limit=8192};
        /* A launch timeout doesn't prove procd failed to accept it. Keep the
         * same receipt and let it advance or expire, never resend the action. */
        if(command_run(argv,&opts,NULL)) syslog(LOG_WARNING,"ocserv-easy: operation launch not confirmed");
    }
    return receipt;
}
static J *operation(const char *id,const char *session,Error *error) {
    return operation_status(&operations,id,session,error);
}
static bool certificate_pair(const char *certificate,const char *key,Error *error) {
    File cert={0},priv={0}; char pin[56];
    bool ok=file_read(certificate,CERTIFICATE_LIMIT,&cert,error) && file_read(key,CERTIFICATE_LIMIT,&priv,error);
    if(ok) ok=(cert.exists && priv.exists) || fail(error,"missing_certificate");
    if(ok) ok=certificate_pin(cert.data,cert.length,priv.data,priv.length,pin,error);
    file_free(&cert); file_free(&priv); return ok;
}
int main(int argc,char **argv) {
    if(argc==2 && str_eq(argv[1],"--version")) { printf("lansyra-backend API %d\n",API_VERSION); return 0; }
    if(geteuid()!=0) { fputs("forbidden\n",stderr); return 1; }
    umask(077);
    Error error={0}; bool ok=false;
    if(argc==3 && str_eq(argv[1],"rpc")) {
        uint64_t fd;
        const RpcBackend backend={.query=backend_query,.action=backend_action,.submit=submit,.operation=operation};
        ok=decimal(argv[2],INT_MAX,&fd) && rpc_local((int)fd,&backend,&error);
    } else if(argc==2 && str_eq(argv[1],"diagnose")) {
        J *diagnostics=backend_diagnostics(&error);
        if(diagnostics) {
            ok=puts(json_object_to_json_string_ext(diagnostics,JSON_C_TO_STRING_PRETTY))>=0 && !fflush(stdout);
            json_object_put(diagnostics);
            if(!ok) fail(&error,"reply_failed");
        }
    } else if(argc==3 && str_eq(argv[1],"operation")) ok=operation_work(&operations,argv[2],&error);
    else if(argc==2 && (str_eq(argv[1],"guard-step") || str_eq(argv[1],"guard-boot"))) ok=guard_runtime_step(str_eq(argv[1],"guard-boot"),&error);
    else if(argc==2 && str_eq(argv[1],"guard-watch")) ok=guard_watch(&error);
    else if(argc==2 && str_eq(argv[1],"boot-ready")) ok=maintenance_can_start(true,&error);
    else if(argc==2 && str_eq(argv[1],"start-ready")) ok=maintenance_can_start(false,&error);
    else if(argc==4 && str_eq(argv[1],"install-network")) ok=install_network_stage(argv[2],argv[3],&error);
    else if(argc==3 && str_eq(argv[1],"uninstall-network")) ok=uninstall_network_stage(argv[2],&error);
    else if(argc==2 && str_eq(argv[1],"proxy-sync")) ok=proxy_lifecycle_sync(&error);
    else if(argc==2 && str_eq(argv[1],"render")) ok=runtime_start(&error);
    else if(argc==3 && str_eq(argv[1],"access") && str_eq(argv[2],"prepare")) ok=access_prepare(&error);
    else if(argc==3 && str_eq(argv[1],"access") && str_eq(argv[2],"stop")) ok=access_stop(&error);
    else if(argc==3 && str_eq(argv[1],"access") && str_eq(argv[2],"cleanup")) ok=access_cleanup(&error);
    else if(argc==3 && str_eq(argv[1],"access") && str_eq(argv[2],"event")) ok=access_event(&error);
    else if(argc==4 && str_eq(argv[1],"certcheck")) ok=certificate_pair(argv[2],argv[3],&error);
    else if((argc==4 || argc==5) && str_eq(argv[1],"account")) ok=account_cli(argv[2],argv[3],argc==5 ? argv[4] : NULL,stdin,&error);
    else { fputs("usage: lansyra-backend <diagnose|rpc|operation|guard-step|guard-boot|guard-watch|boot-ready|start-ready|install-network|uninstall-network|proxy-sync|render|access|certcheck|account>\n",stderr); return 2; }
    if(!ok) {
        const char *code=error.code ? error.code : "bad_request";
        syslog(LOG_ERR,"ocserv-easy: native command failed: %s",code); fprintf(stderr,"%s\n",code);
    }
    return ok ? 0 : 1;
}

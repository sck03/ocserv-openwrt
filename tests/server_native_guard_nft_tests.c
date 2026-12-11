/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "guard_nft.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <sched.h>
#endif

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr,"%d: %s\n",__LINE__,#expr); exit(1); } } while(0)
static const char owner[]="0123456789abcdef0123456789abcdef";
static const char marked[]="{\"table\":{\"family\":\"inet\",\"name\":\"lansyra_guard\",\"handle\":19,"
    "\"comment\":\"lansyra-guard:0123456789abcdef0123456789abcdef\"}}";
static const char foreign[]="{\"table\":{\"family\":\"inet\",\"name\":\"lansyra_guard\",\"handle\":14}}";
static const char incomplete[]="{\"table\":{\"family\":\"inet\",\"name\":\"lansyra_guard\"}}";

typedef struct {
    const char *table;
    unsigned calls,created,deleted;
    bool fail_list,foreign_after_delete,hooks;
} Fake;
static int execute(const char *const *args,unsigned timeout,Text *output,void *context) {
    Fake *fixture=context; fixture->calls++;
    CHECK(timeout==10000 && str_eq(args[0],"/usr/sbin/nft"));
    if(str_eq(args[1],"create")) {
        CHECK(str_eq(args[2],"table") && str_eq(args[3],"inet") && str_eq(args[4],GUARD_TABLE));
        CHECK(str_eq(args[5],"{") && str_eq(args[6],"comment") && str_eq(args[7],"\"lansyra-guard:0123456789abcdef0123456789abcdef\""));
        CHECK(str_eq(args[8],";") && str_eq(args[9],"}") && args[10]==NULL);
        if(fixture->table) return 1; /* kernel's exclusive create */
        fixture->table=marked; fixture->created++;
    } else if(str_eq(args[1],"delete")) {
        CHECK(str_eq(args[2],"table") && str_eq(args[3],"inet") && str_eq(args[4],"handle") && str_eq(args[5],"19") && !args[6]);
        fixture->deleted++; fixture->table=fixture->foreign_after_delete ? foreign : NULL;
    } else {
        CHECK(str_eq(args[1],"-j") && str_eq(args[2],"-a") && str_eq(args[3],"list"));
        if(fixture->fail_list) return 1;
        bool scoped=str_eq(args[4],"table");
        CHECK(scoped ? str_eq(args[5],"inet") && str_eq(args[6],GUARD_TABLE) && !args[7] : str_eq(args[4],"tables") && !args[5]);
        text_add(output,"{\"nftables\":[{\"metainfo\":{\"json_schema_version\":1}}");
        if(fixture->table) text_format(output,",%s",fixture->table);
        if(scoped && fixture->table && fixture->hooks) {
            const char *names[]={"reject_unauthenticated_transit","before_proxy","nat_vpn_to_main_router"};
            for(unsigned i=0;i<3;i++) text_format(output,",{\"chain\":{\"family\":\"inet\",\"table\":\"lansyra_guard\",\"name\":\"%s\",\"hook\":\"%s\"}}",
                names[i],i==2 ? "postrouting" : "prerouting");
            text_add(output,",{\"rule\":{\"family\":\"inet\",\"table\":\"lansyra_guard\",\"expr\":[{\"drop\":null}]}}");
        }
        text_add(output,"]}");
    }
    return 0;
}
static void fixtures(void) {
    Fake fixture={0}; Error error={0}; RuntimeRunner runner={.execute=execute,.context=&fixture};
    CHECK(guard_nft_available(&runner,&error));
    CHECK(guard_nft_remove(&runner,owner,&error) && !fixture.deleted);
    fixture.table=foreign;
    CHECK(!guard_nft_available(&runner,&error) && str_eq(error.code,"guard_section_conflict")); error=(Error){0};
    CHECK(!guard_nft_remove(&runner,owner,&error) && !fixture.deleted); error=(Error){0};
    CHECK(!guard_nft_claim(&runner,owner,&error) && !fixture.created && fixture.table==foreign); error=(Error){0};
    fixture.table=incomplete;
    CHECK(!guard_nft_remove(&runner,owner,&error) && str_eq(error.code,"guard_firewall_failed") && !fixture.deleted); error=(Error){0};
    fixture.table=NULL; fixture.fail_list=true;
    CHECK(!guard_nft_remove(&runner,owner,&error) && str_eq(error.code,"guard_firewall_failed") && !fixture.deleted); error=(Error){0};
    fixture.fail_list=false;
    CHECK(guard_nft_claim(&runner,owner,&error) && fixture.created==1);
    CHECK(!guard_nft_verify(&runner,owner,&error) && str_eq(error.code,"guard_firewall_failed")); error=(Error){0};
    fixture.hooks=true;
    CHECK(guard_nft_verify(&runner,owner,&error));
    CHECK(!guard_nft_remove(&runner,NULL,&error) && !fixture.deleted); error=(Error){0};
    CHECK(guard_nft_remove(&runner,owner,&error) && fixture.deleted==1 && !fixture.table);
    CHECK(guard_nft_claim(&runner,owner,&error)); fixture.foreign_after_delete=true;
    CHECK(!guard_nft_remove(&runner,owner,&error) && fixture.deleted==2 && fixture.table==foreign);
    error=(Error){0}; unsigned previous=fixture.calls;
    CHECK(!guard_nft_claim(&runner,"not an owner",&error) && fixture.calls==previous);
}
#ifdef __linux__
static void kernel(void) {
    /* Never install test policy in the host namespace, even as root. */
    CHECK(unshare(CLONE_NEWNET)==0);
    Error error={0}; CommandOptions options={.timeout_ms=5000,.limit=8192};
    CHECK(guard_nft_available(NULL,&error) && guard_nft_claim(NULL,owner,&error));
    CHECK(!guard_nft_claim(NULL,owner,&error)); error=(Error){0};
    const char *const chain1[]={"/usr/sbin/nft","add","chain","inet",GUARD_TABLE,"reject_unauthenticated_transit","{ type filter hook prerouting priority -310; policy accept; }",NULL};
    const char *const chain2[]={"/usr/sbin/nft","add","chain","inet",GUARD_TABLE,"before_proxy","{ type filter hook prerouting priority -190; policy accept; }",NULL};
    const char *const chain3[]={"/usr/sbin/nft","add","chain","inet",GUARD_TABLE,"nat_vpn_to_main_router","{ type nat hook postrouting priority srcnat; policy accept; }",NULL};
    const char *const verdict[]={"/usr/sbin/nft","add","rule","inet",GUARD_TABLE,"before_proxy","counter","drop",NULL};
    CHECK(!command_run(chain1,&options,NULL) && !command_run(chain2,&options,NULL) && !command_run(chain3,&options,NULL));
    CHECK(!command_run(verdict,&options,NULL) && guard_nft_verify(NULL,owner,&error));
    CHECK(guard_nft_remove(NULL,owner,&error) && guard_nft_available(NULL,&error));
    const char *const foreign_table[]={"/usr/sbin/nft","create","table","inet",GUARD_TABLE,NULL};
    CHECK(!command_run(foreign_table,&options,NULL));
    CHECK(!guard_nft_remove(NULL,owner,&error) && str_eq(error.code,"guard_section_conflict")); error=(Error){0};
    CHECK(!guard_nft_available(NULL,&error) && str_eq(error.code,"guard_section_conflict"));
}
#endif
int main(int argc,char **argv) {
#ifdef __linux__
    if(argc==2 && str_eq(argv[1],"--kernel")) { kernel(); return 0; }
#else
    (void)argv;
#endif
    CHECK(argc==1); fixtures();
    return 0;
}

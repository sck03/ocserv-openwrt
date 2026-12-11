/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "backend.h"
#include "service.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Staging-only, read-only executable. Do not register it as an RPC object,
 * init hook, or production installer dependency. */
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--version")) {
        printf("lansyra-native-check API %d (read-only)\n",API_VERSION); return 0;
    }
    if(argc!=2 || strcmp(argv[1],"--check")) { fputs("usage: lansyra-native-check --version|--check\n",stderr); return 2; }
    if(geteuid()!=0) { fputs("forbidden\n",stderr); return 1; }
    Error error={0}; Snapshot snapshot={0};
    if(!snapshot_open(&snapshot,&error)) { fprintf(stderr,"%s\n",error.code); return 1; }
    char version[64]; bool known=service_version(version,&error);
    J *out=distribution_status(&snapshot,&error);
    put_bool(out,"running",service_running()); put_string(out,"version",known ? version : "unknown");
    put_bool(out,"supported",known && service_version_supported(version));
    put_bool(out,"settings_supported",(!member(snapshot.config,"auth") || field_eq(snapshot.config,"auth","plain")) && !field_eq(snapshot.config,"proxy_arp","1"));
    puts(json_object_to_json_string_ext(out,JSON_C_TO_STRING_PLAIN));
    json_object_put(out); snapshot_close(&snapshot); return 0;
}

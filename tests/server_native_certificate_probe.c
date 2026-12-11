/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "certificate.h"
#include "profile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *read_bytes(const char *path,size_t *size) {
    FILE *stream=fopen(path,"rb"); if(!stream) return NULL;
    char *data=allocate(CERTIFICATE_LIMIT+1,1);
    *size=fread(data,1,CERTIFICATE_LIMIT,stream);
    bool ok=fgetc(stream)==EOF && !ferror(stream);
    if(fclose(stream)) ok=false;
    if(!ok) { free(data); return NULL; }
    return data;
}
int main(int argc,char **argv) {
    if(argc<2) return 2;
    Error error={0}; bool ok=false; const char *command=argv[1];
    if(!strcmp(command,"paths") && argc==3) {
        size_t length; char *data=read_bytes(argv[2],&length); CertificatePaths paths={0};
        if((ok=certificate_paths(data,&paths,&error))) printf("%s\n%s\n",paths.certificate,paths.key);
        certificate_paths_free(&paths); free(data);
    } else if(!strcmp(command,"pin") && argc==4) {
        size_t n=0,m=0; char *cert=read_bytes(argv[2],&n),*key=read_bytes(argv[3],&m),pin[56];
        if((ok=certificate_pin(cert,n,key,m,pin,&error))) puts(pin);
        free(cert); free(key);
    } else if(!strcmp(command,"verify") && (argc==4 || argc==5)) {
        size_t n=0,m=0; char *cert=read_bytes(argv[2],&n),*ca=read_bytes(argv[3],&m);
        if((ok=certificate_trust(cert,n,ca,m,argc==5 ? argv[4] : NULL,&error))) puts("verified");
        free(cert); free(ca);
    } else if(!strcmp(command,"base64") && argc==3) {
        size_t n=0; char *data=read_bytes(argv[2],&n),*encoded=certificate_base64(data,n,&error);
        if((ok=encoded!=NULL)) puts(encoded);
        free(encoded); free(data);
    } else if(!strcmp(command,"profile") && argc==7) {
        J *dns=json_object_new_array(),*row=json_object_new_object(); put_string(row,"ip",argv[5]); json_object_array_add(dns,row);
        ClientProfile profile={0};
        if((ok=client_profile_validate(NULL,dns,argv[2],argv[3],argv[4],&profile,&error))) {
            char *encoded=client_profile_encode(&profile,argv[6]); fputs(encoded,stdout); free(encoded);
        }
        client_profile_free(&profile); json_object_put(dns);
    } else if(!strcmp(command,"targets") && argc==2) {
        J *targets=client_targets(); puts(json_object_to_json_string_ext(targets,JSON_C_TO_STRING_PLAIN)); json_object_put(targets); ok=true;
    }
    if(!ok) fprintf(stderr,"%s\n",error.code ? error.code : "bad_request");
    return ok ? 0 : 1;
}

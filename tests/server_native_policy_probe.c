/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include "profile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *fixture_hash(const char *password,Error *error) {
    (void)password; (void)error;
    return copy_string("$6$fixtureSalt$aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
}

int main(void) {
    char *line=allocate(1,262146);
    while(fgets(line,262146,stdin)) {
        Error error={0};J *request=parse_json(line,strlen(line),true,&error),*data=NULL;
        const char *method=string_member(request,"method","");J *input=member(request,"input");
        if(!error.code) {
            if(!strcmp(method,"settings")) data=settings_validate(input,&error);
            else if(!strcmp(method,"defaults")) data=settings_defaults();
            else if(!strcmp(method,"settings_read")) data=settings_read(member(input,"config"),member(input,"dns"),member(input,"routes"));
            else if(!strcmp(method,"settings_impact")) data=settings_impact(member(input,"previous"),member(input,"proposed"),
                flag(input,"running"),flag(input,"proxy_changed"),flag(input,"firewall_aligned"),member(input,"offloading"),NULL,&error);
            else if(!strcmp(method,"targets")) data=client_targets();
            else if(!strcmp(method,"client_profile")) {
                ClientProfile profile={0};
                J *server=member(input,"server"),*mode=member(input,"kind"),*platform=member(input,"platform");
                if(client_profile_validate(member(input,"config"),member(input,"dns"),string_value(server),string_value(mode),string_value(platform),&profile,&error)) {
                    data=json_object_new_object(); put_string(data,"server",profile.url); put_string(data,"host",profile.host);
                    char *content=client_profile_encode(&profile,string_member(input,"material",""));
                    put_string(data,"content",content); free(content);
                }
                client_profile_free(&profile);
            }
            else if(!strcmp(method,"users")) data=public_users(input);
            else if(!strcmp(method,"passwd")) { char *value=password_file(input,&error);if(value) { data=json_object_new_string(value);free(value); } }
            else if(!strcmp(method,"capacity")) data=capacity_describe(input,&error);
            else if(!strcmp(method,"bandwidth")) data=bandwidth_plan(input,&error);
            else if(!strcmp(method,"url")) { char host[254];char *value=server_url(string_value(input),host,true,&error);if(value) { data=json_object_new_array();json_object_array_add(data,json_object_new_string(value));json_object_array_add(data,json_object_new_string(host));free(value); } }
            else if(!strcmp(method,"change_user")) data=users_change(member(input,"users"),member(input,"request"),fixture_hash,NULL,&error);
            else if(!strcmp(method,"firewall")) data=firewall_sections(input,&error);
            else if(!strcmp(method,"standard_auth")) data=json_object_new_boolean(standard_auth(string_member(input,"runtime","")));
            else if(!strcmp(method,"render") || !strcmp(method,"profile") || !strcmp(method,"nft")) {
                char *value=NULL;
                if(!strcmp(method,"render")) value=config_render(string_member(input,"template",""),string_member(input,"extra",""),member(input,"config"),member(input,"dns"),member(input,"routes"),string_member(input,"domain",""),&error);
                else if(!strcmp(method,"profile")) value=access_profile(member(input,"settings"),member(input,"user"),member(input,"dns"),&error);
                else value=access_nft(member(input,"settings"),string_member(input,"device",""),&error);
                if(value) { data=json_object_new_string(value); free(value); }
            }
            else if(!strcmp(method,"revision")) {
                uint32_t hash[3]={1,7,0};char value[25];
                for(size_t i=0;i<json_object_array_length(input);i++) { J *part=json_object_array_get_idx(input,i);revision_update(hash,json_object_get_string(part),(size_t)json_object_get_string_len(part)); }
                revision_text(hash,value);data=json_object_new_string(value);
            } else if(!strcmp(method,"parse")) { const char *text=string_value(input);data=parse_json(text ? text : "",text ? strlen(text) : 0,false,&error); }
            else fail(&error,"bad_request");
        }
        J *reply=json_object_new_object();put_bool(reply,"ok",!error.code);
        if(error.code) put_string(reply,"error",error.code);else json_object_object_add(reply,"data",data);
        puts(json_object_to_json_string_ext(reply,JSON_C_TO_STRING_PLAIN));fflush(stdout);
        if(error.code) json_object_put(data);
        json_object_put(reply);json_object_put(request);
    }
    free(line);return ferror(stdin) ? 1 : 0;
}

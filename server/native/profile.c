/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "profile.h"
#include <stdlib.h>

static const char *modes[]={"pin","profile","address"};
static const struct { const char *id,*label; unsigned modes; } targets[]={
    {"windows","Windows",7}, {"android","Android",7}, {"macos","macOS",1}, {"ios","iOS",1}, {"linux","Linux",6}
};
const char *client_profile_mode(ProfileMode mode) { return modes[mode]; }
J *client_targets(void) {
    J *out=json_object_new_array();
    for(size_t i=0;i<sizeof(targets)/sizeof(targets[0]);i++) {
        J *row=json_object_new_object(),*supported=json_object_new_array();
        put_string(row,"id",targets[i].id); put_string(row,"label",targets[i].label);
        for(unsigned j=0;j<3;j++) if(targets[i].modes&(1u<<j)) json_object_array_add(supported,json_object_new_string(modes[j]));
        json_object_object_add(row,"modes",supported); json_object_array_add(out,row);
    }
    return out;
}
void client_profile_free(ClientProfile *profile) { free(profile->url); *profile=(ClientProfile){0}; }
bool client_profile_validate(J *config,J *dns,const char *server,const char *mode,const char *platform,ClientProfile *profile,Error *error) {
    *profile=(ClientProfile){0};
    profile->url=server_url(server,profile->host,true,error); if(!profile->url) return false;
    unsigned index=0;
    while(index<3 && !str_eq(modes[index],mode)) index++;
    if(index==3) { fail(error,"invalid_cert_mode"); goto invalid; }
    profile->mode=(ProfileMode)index;
    if(!platform) platform="windows";
    size_t target=0;
    while(target<sizeof(targets)/sizeof(targets[0]) && !str_eq(targets[target].id,platform)) target++;
    if(target==sizeof(targets)/sizeof(targets[0])) { fail(error,"unsupported_client_profile"); goto invalid; }
    J *read=settings_read(config,dns,NULL);
    J *values=dns_validate(profile->url,string_member(read,"ip6addr",""),member(read,"dns"),error);
    json_object_put(read); if(!values) goto invalid; json_object_put(values);
    if(!(targets[target].modes&(1u<<index))) { fail(error,"unsupported_client_profile"); goto invalid; }
    profile->platform=targets[target].id; return true;
invalid:
    client_profile_free(profile); return false;
}
char *client_profile_encode(const ClientProfile *profile,const char *value) {
    static const char *trust[]={"pin","ca","prompt"};
    Text out={0}; text_format(&out,"[VPN]\nVersion=1\nServer=%s\nProtocol=anyconnect\nTrust=%s\n",profile->url,trust[profile->mode]);
    if(profile->mode!=PROFILE_ADDRESS) text_format(&out,"%s=%s\n",profile->mode==PROFILE_PIN ? "ServerPin" : "CABase64",value);
    return text_take(&out);
}

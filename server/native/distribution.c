/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _XOPEN_SOURCE 700
#include "backend.h"
#include "certificate.h"
#include "profile.h"
#include "transaction.h"
#include <stdlib.h>
#include <string.h>

#define CA_PATH "/etc/ocserv/ca.pem"
typedef struct { CertificatePaths paths; File crt,key,ca; char pin[56]; } Material;

static void key_free(File *file) {
    volatile unsigned char *cursor=(unsigned char *)file->data;
    for(size_t i=0;i<file->length;i++) cursor[i]=0;
    file_free(file);
}
static void material_free(Material *value) {
    certificate_paths_free(&value->paths); file_free(&value->crt); key_free(&value->key); file_free(&value->ca);
}
/* Administrators can configure managed certificate symlinks. The resolved
 * target must still open as a bounded regular file, and we re-resolve before
 * returning data so a change in the served certificate is never hidden. */
static bool read_material(const char *path,File *file) {
    char *resolved=realpath(path,NULL); if(!resolved) return false;
    Error ignored={0}; bool ok=file_read(resolved,CERTIFICATE_LIMIT,file,&ignored) && file->exists && file->length;
    free(resolved); return ok;
}
static bool same_file(const char *path,File *before,bool private) {
    File after={0}; bool ok=read_material(path,&after) && file_equal(before,&after);
    if(private) key_free(&after); else file_free(&after);
    return ok;
}
static bool verify_pair(Snapshot *s,Material *value,Error *error) {
    char *rendered=snapshot_render(s,error); if(!rendered) return false;
    bool ok=certificate_paths(rendered,&value->paths,error); free(rendered);
    if(!ok) return false;
    if(!read_material(value->paths.certificate,&value->crt) || !read_material(value->paths.key,&value->key)) return fail(error,"certificate_pair_invalid");
    return certificate_pin(value->crt.data,value->crt.length,value->key.data,value->key.length,value->pin,error);
}
static bool verify_ca(Material *value,const char *host,Error *error) {
    return (read_material(CA_PATH,&value->ca) || fail(error,"ca_unavailable")) &&
        certificate_trust(value->crt.data,value->crt.length,value->ca.data,value->ca.length,host,error);
}
static bool material_current(Snapshot *s,Material *value,Error *error) {
    return (same_file(value->paths.certificate,&value->crt,false) && same_file(value->paths.key,&value->key,true) &&
        (!value->ca.exists || same_file(CA_PATH,&value->ca,false)) && snapshot_current(s,error)) || fail(error,"stale_revision");
}
static bool profile_input(Snapshot *s,J *request,const char *mode,ClientProfile *profile,Error *error) {
    J *platform_value=member(request,"platform");
    const char *platform=string_value(platform_value);
    if(platform_value && !platform) return fail(error,"unsupported_client_profile");
    return client_profile_validate(s->config,s->dns,string_value(member(request,"server")),mode,platform,profile,error);
}
static J *availability(bool available,const char *error) {
    J *out=json_object_new_object(); put_bool(out,"available",available);
    if(!available) put_string(out,"error",error ? error : "certificate_pair_invalid");
    return out;
}
J *distribution_status(Snapshot *s,Error *error) {
    (void)error;
    Error pair_error={0},ca_error={0}; Material value={0};
    bool pair=verify_pair(s,&value,&pair_error),ca=pair && verify_ca(&value,NULL,&ca_error);
    // A missing/invalid CA must not make pin or address mode unavailable.
    if(!ca) file_free(&value.ca);
    if(pair && !material_current(s,&value,&pair_error)) pair=ca=false;
    J *out=json_object_new_object(),*trust=json_object_new_object();
    json_object_object_add(trust,"pin",availability(pair,pair_error.code));
    json_object_object_add(trust,"address",availability(pair,pair_error.code));
    json_object_object_add(trust,"profile",availability(ca,pair ? ca_error.code : pair_error.code));
    put_int(out,"api_version",API_VERSION); put_string(out,"revision",s->revision); put_bool(out,"certificates_ready",pair);
    json_object_object_add(out,"client_trust",trust); material_free(&value); return out;
}
J *distribution_export(Snapshot *s,J *request,Error *error) {
    const char *kind=string_value(member(request,"kind")); bool raw=str_eq(kind,"ca");
    if(!raw && !str_eq(kind,"pin") && !str_eq(kind,"profile") && !str_eq(kind,"address")) { fail(error,"bad_request"); return NULL; }
    Material value={0}; ClientProfile profile={0}; J *result=NULL;
    if(!raw && !profile_input(s,request,kind,&profile,error)) goto done;
    if(!verify_pair(s,&value,error) || ((raw || profile.mode==PROFILE_CA) && !verify_ca(&value,raw ? NULL : profile.host,error)) ||
       !material_current(s,&value,error)) goto done;
    char *content=NULL;
    if(raw) content=copy_string(value.ca.data);
    else if(profile.mode==PROFILE_CA) {
        char *base64=certificate_base64(value.ca.data,value.ca.length,error);
        if(base64) content=client_profile_encode(&profile,base64);
        free(base64);
    } else content=client_profile_encode(&profile,value.pin);
    if(content) {
        result=json_object_new_object(); put_string(result,"content",content);
        put_string(result,"filename",raw ? "ca.pem" : "Lansyra.vpn"); free(content);
    }
done:
    material_free(&value); client_profile_free(&profile); return result;
}
J *distribution_save(Snapshot *s,J *request,Error *error) {
    ClientProfile profile={0}; Material value={0}; J *result=NULL;
    if(!profile_input(s,request,string_value(member(request,"cert_mode")),&profile,error) || !verify_pair(s,&value,error) ||
       (profile.mode==PROFILE_CA && !verify_ca(&value,profile.host,error)) || !material_current(s,&value,error)) goto done;
    const char *mode=client_profile_mode(profile.mode),*effect="unchanged";
    if(!str_eq(profile.url,string_member(s->config,"easy_public_url","")) ||
       !str_eq(mode,string_member(s->config,"easy_cert_mode","pin")) ||
       !str_eq(profile.platform,string_member(s->config,"easy_client_platform","windows"))) {
        if(!transaction_begin(s,service_running(),false,error)) goto done;
        bool ok=config_string(&s->uci,"ocserv","config","easy_public_url",profile.url,error) &&
            config_string(&s->uci,"ocserv","config","easy_cert_mode",mode,error) &&
            config_string(&s->uci,"ocserv","config","easy_client_platform",profile.platform,error) &&
            transaction_commit_config(s,"ocserv",&s->source,error);
        if(!ok) { transaction_abort(s,error); goto done; }
        if(!transaction_finish(s,error)) goto done;
        effect="profile_settings_saved";
    }
    result=json_object_new_object(); put_string(result,"effect",effect);
done:
    material_free(&value); client_profile_free(&profile); return result;
}

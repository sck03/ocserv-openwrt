/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _XOPEN_SOURCE 700
#include "certificate_material.h"
#include <stdlib.h>

/* Allow administrator-managed certificate links, but still open only bounded
 * regular files, without following a substituted final component. */
bool certificate_material_read(const char *path,File *out) {
    char *resolved=realpath(path,NULL);
    if(!resolved) return false;
    Error ignored={0};
    bool ok=file_read(resolved,CERTIFICATE_LIMIT,out,&ignored) && out->exists && out->length;
    free(resolved); return ok;
}
void certificate_key_free(File *key) {
    volatile unsigned char *bytes=(unsigned char *)key->data;
    for(size_t i=0;i<key->length;i++) bytes[i]=0;
    file_free(key);
}
bool certificate_pair_read(const char *cert_path,const char *key_path,File *cert,File *key,char pin[56],Error *error) {
    if(!certificate_material_read(cert_path,cert) || !certificate_material_read(key_path,key))
        return fail(error,"certificate_pair_invalid");
    return certificate_pin(cert->data,cert->length,key->data,key->length,pin,error);
}

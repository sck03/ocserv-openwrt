/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "certificate.h"
#include <gnutls/abstract.h>
#include <gnutls/crypto.h>
#include <gnutls/x509.h>
#include <stdlib.h>
#include <string.h>

static bool space(char value) { return value==' ' || value=='\t' || value=='\r'; }
static bool pem_space(char value) { return space(value) || value=='\n'; }
static gnutls_datum_t bytes(const char *data,size_t length) {
    return (gnutls_datum_t){.data=(unsigned char *)data,.size=(unsigned)length};
}
static bool bounded(const char *raw,size_t size) { return raw && size && size<=CERTIFICATE_LIMIT; }

void certificate_paths_free(CertificatePaths *paths) {
    free(paths->certificate); free(paths->key); *paths=(CertificatePaths){0};
}
bool certificate_paths(const char *rendered,CertificatePaths *paths,Error *error) {
    *paths=(CertificatePaths){0};
    for(const char *line=rendered;line && *line;) {
        const char *end=strchr(line,'\n'); if(!end) end=line+strlen(line);
        const char *begin=line; while(begin<end && space(*begin)) begin++;
        if((size_t)(end-begin)>=7 && !memcmp(begin,"[vhost:",7)) goto invalid;
        const char *names[]={"server-cert","server-key"};
        char **values[]={&paths->certificate,&paths->key};
        for(size_t i=0;i<2;i++) {
            size_t length=strlen(names[i]);
            if((size_t)(end-begin)<=length || memcmp(begin,names[i],length)) continue;
            const char *val=begin+length,*finish=end;
            while(val<end && space(*val)) val++;
            if(val==end || *val!='=') continue;
            val++; while(val<end && space(*val)) val++;
            while(finish>val && space(finish[-1])) finish--;
            if(finish-val>=2 && *val=='"' && finish[-1]=='"') { val++; finish--; }
            size_t size=(size_t)(finish-val);
            if(*values[i] || !size || size>4095 || *val!='/') goto invalid;
            *values[i]=allocate(size+1,1); memcpy(*values[i],val,size);
            if(!plain_text(*values[i],4095)) goto invalid;
        }
        line=*end ? end+1 : end;
    }
    if(paths->certificate && paths->key) return true;
invalid:
    certificate_paths_free(paths); return fail(error,"pin_unavailable");
}

bool certificate_pin(const char *cert,size_t cert_length,const char *key,size_t key_length,char pin[56],Error *error) {
    if(!bounded(cert,cert_length) || !bounded(key,key_length)) return fail(error,"certificate_pair_invalid");
    gnutls_datum_t crt=bytes(cert,cert_length),raw_key=bytes(key,key_length),from_cert={0},from_key={0},encoded={0};
    gnutls_x509_crt_t leaf=NULL; gnutls_privkey_t private=NULL; gnutls_pubkey_t pub=NULL;
    unsigned char hash[32]; gnutls_datum_t digest={.data=hash,.size=sizeof(hash)};
    if(gnutls_global_init()<0) return fail(error,"certificate_pair_invalid");
    bool ok=gnutls_x509_crt_init(&leaf)>=0 && gnutls_x509_crt_import(leaf,&crt,GNUTLS_X509_FMT_PEM)>=0 &&
        gnutls_privkey_init(&private)>=0 && gnutls_privkey_import_x509_raw(private,&raw_key,GNUTLS_X509_FMT_PEM,"",0)>=0 &&
        gnutls_pubkey_init(&pub)>=0 && gnutls_pubkey_import_x509(pub,leaf,0)>=0 &&
        gnutls_pubkey_export2(pub,GNUTLS_X509_FMT_DER,&from_cert)>=0 &&
        gnutls_pubkey_import_privkey(pub,private,0,0)>=0 && gnutls_pubkey_export2(pub,GNUTLS_X509_FMT_DER,&from_key)>=0 &&
        from_cert.size && from_cert.size==from_key.size && !memcmp(from_cert.data,from_key.data,from_cert.size) &&
        gnutls_hash_fast(GNUTLS_DIG_SHA256,from_cert.data,from_cert.size,hash)>=0 &&
        gnutls_base64_encode2(&digest,&encoded)>=0 && encoded.size==44;
    if(ok) { memcpy(pin,"pin-sha256:",11); memcpy(pin+11,encoded.data,44); pin[55]=0; }
    gnutls_free(encoded.data); gnutls_free(from_key.data); gnutls_free(from_cert.data);
    if(pub) gnutls_pubkey_deinit(pub);
    if(private) gnutls_privkey_deinit(private);
    if(leaf) gnutls_x509_crt_deinit(leaf);
    gnutls_global_deinit(); return ok || fail(error,"certificate_pair_invalid");
}

enum { MAX_CERTIFICATES=64 };
typedef struct { gnutls_x509_crt_t item[MAX_CERTIFICATES]; unsigned count; } Chain;
static void chain_free(Chain *chain) {
    for(unsigned i=0;i<chain->count;i++) gnutls_x509_crt_deinit(chain->item[i]);
}
static bool pem_character(char c) {
    return (c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='+' || c=='/' || c=='=' || c=='\r' || c=='\n';
}
static bool base64_matches(const char *raw,const char *end,const gnutls_datum_t *encoded) {
    unsigned offset=0;
    for(;raw<end;raw++) {
        if(*raw=='\r' || *raw=='\n') continue;
        if(offset==encoded->size || (unsigned char)*raw!=encoded->data[offset++]) return false;
    }
    return offset==encoded->size;
}
/* Do not export data a permissive PEM/DER parser would silently skip. */
static bool public_chain(const char *raw,size_t size,Chain *chain) {
    static const char begin[]="-----BEGIN CERTIFICATE-----",end[]="-----END CERTIFICATE-----";
    if(!bounded(raw,size)) return false;
    const char *cursor=raw,*limit=raw+size;
    while(cursor<limit) {
        while(cursor<limit && pem_space(*cursor)) cursor++;
        if(cursor==limit) break;
        if(chain->count==MAX_CERTIFICATES || (size_t)(limit-cursor)<sizeof(begin)-1 || memcmp(cursor,begin,sizeof(begin)-1)) return false;
        const char *start=cursor; cursor+=sizeof(begin)-1;
        const char *body=cursor; while(cursor<limit && pem_character(*cursor)) cursor++;
        if(cursor==body || (size_t)(limit-cursor)<sizeof(end)-1 || memcmp(cursor,end,sizeof(end)-1)) return false;
        const char *body_end=cursor; cursor+=sizeof(end)-1;
        gnutls_datum_t pem=bytes(start,(size_t)(cursor-start)),decoded={0},canonical={0},encoded={0};
        gnutls_x509_crt_t crt=NULL;
        bool ok=gnutls_pem_base64_decode2("CERTIFICATE",&pem,&decoded)>=0 &&
            gnutls_x509_crt_init(&crt)>=0 && gnutls_x509_crt_import(crt,&decoded,GNUTLS_X509_FMT_DER)>=0 &&
            gnutls_x509_crt_export2(crt,GNUTLS_X509_FMT_DER,&canonical)>=0 &&
            decoded.size && canonical.size==decoded.size && !memcmp(canonical.data,decoded.data,decoded.size) &&
            gnutls_base64_encode2(&decoded,&encoded)>=0 && base64_matches(body,body_end,&encoded);
        gnutls_free(decoded.data); gnutls_free(canonical.data); gnutls_free(encoded.data);
        if(!ok) { if(crt) gnutls_x509_crt_deinit(crt); return false; }
        chain->item[chain->count++]=crt;
    }
    return chain->count!=0;
}
bool certificate_trust(const char *cert,size_t cert_length,const char *ca,size_t ca_length,const char *host,Error *error) {
    if(gnutls_global_init()<0) return fail(error,"ca_unavailable");
    gnutls_x509_trust_list_t list=NULL; Chain anchors={0},leaf={0};
    const char *code="ca_unavailable";
    if(!public_chain(ca,ca_length,&anchors)) goto done;
    code="ca_certificate_mismatch";
    if(!public_chain(cert,cert_length,&leaf) || gnutls_x509_trust_list_init(&list,0)<0 ||
       gnutls_x509_trust_list_add_cas(list,anchors.item,anchors.count,0)!=(int)anchors.count) goto done;

    unsigned status=0; char purpose[]=GNUTLS_KP_TLS_WWW_SERVER;
    gnutls_typed_vdata_st data[2]={{.type=GNUTLS_DT_KEY_PURPOSE_OID,.data=(unsigned char *)purpose,.size=sizeof(purpose)-1}};
    if(host) data[1]=(gnutls_typed_vdata_st){.type=GNUTLS_DT_DNS_HOSTNAME,.data=(unsigned char *)host,.size=(unsigned)strlen(host)};
    if(gnutls_x509_trust_list_verify_crt2(list,leaf.item,leaf.count,data,host ? 2 : 1,0,&status,NULL)>=0 && !status) code=NULL;
done:
    if(list) gnutls_x509_trust_list_deinit(list,0);
    chain_free(&leaf); chain_free(&anchors); gnutls_global_deinit();
    return !code || fail(error,code);
}
char *certificate_base64(const char *raw,size_t size,Error *error) {
    if(!bounded(raw,size) || gnutls_global_init()<0) { fail(error,"internal_error"); return NULL; }
    gnutls_datum_t data=bytes(raw,size),encoded={0}; char *out=NULL;
    if(gnutls_base64_encode2(&data,&encoded)>=0) {
        out=allocate((size_t)encoded.size+1,1); memcpy(out,encoded.data,encoded.size);
    } else fail(error,"internal_error");
    gnutls_free(encoded.data); gnutls_global_deinit(); return out;
}

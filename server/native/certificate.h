/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_CERTIFICATE_H
#define LANSYRA_CERTIFICATE_H
#include "policy.h"

#define CERTIFICATE_LIMIT ((size_t)65536)
typedef struct { char *certificate,*key; } CertificatePaths;
bool certificate_paths(const char *rendered,CertificatePaths *,Error *);
void certificate_paths_free(CertificatePaths *);
bool certificate_pin(const char *cert,size_t cert_length,const char *key,size_t key_length,char pin[56],Error *);
bool certificate_trust(const char *cert,size_t cert_length,const char *ca,size_t ca_length,const char *host,Error *);
char *certificate_base64(const char *,size_t,Error *);
#endif

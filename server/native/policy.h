/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_POLICY_H
#define LANSYRA_POLICY_H
#include "base.h"
#include <json-c/json.h>
typedef struct json_object J;
typedef struct { uint32_t first, last; unsigned prefix; char address[16], cidr[20]; } Pool;
void *allocate(size_t count, size_t size);
char *copy_string(const char *value);
J *member(J *object, const char *key); /* Borrowed; missing is NULL. */
const char *string_value(J *value); /* NULL for non-string or embedded NUL. */
const char *string_member(J *object, const char *key, const char *fallback);
J *json_clone(J *value); /* Owned result; returned J values are owned unless stated. */
J *parse_json(const char *text, size_t length, bool nullable, Error *error);
/* For external data projections only: discard this top-level member, including repeats.
 * Other members (including nested ones) must still be unique. No null values. */
J *parse_json_omitting_member(const char *text,size_t length,const char *name,Error *error);
bool array_limit(J *value, size_t max);
bool plain_text(const char *value, size_t max);
bool decimal(const char *value, uint64_t max, uint64_t *result);
void put_string(J *object, const char *key, const char *value);
void put_bool(J *object, const char *key, bool value);
void put_int(J *object, const char *key, int64_t value);
void text_add(Text *text, const char *value);
void text_format(Text *text, const char *format, ...);
void text_free(Text *text);
char *text_take(Text *text);
bool ipv4(const char *value, uint32_t *result);
bool ipv6(const char *value, uint8_t result[16]);
bool unicast6(const uint8_t address[16]);
bool network6(const uint8_t address[16], unsigned prefix);
bool prefix4(const char *value, unsigned *result);
void mask4(unsigned prefix, char output[16]);
bool domain_name(const char *value);
char *server_url(const char *value, char host[254], Error *error);
bool address_equal(const char *first, const char *second);
bool pool4(const char *address, const char *mask, Pool *pool, Error *error);
bool pool_contains(const Pool *pool, const char *address);
bool pools_overlap(const Pool *a, const Pool *b);
bool username_valid(const char *value);
bool group_valid(const char *value);
bool password_valid(const char *value);
bool password_hash_valid(const char *value);
J *user_status(J *user);
J *public_users(J *users);
char *password_file(J *users, Error *error);
typedef char *(*PasswordHasher)(const char *password,Error *error);
/* If requested, the caller owns the verified file. Never include it in a reply. */
J *users_change(J *users,J *request,PasswordHasher hasher,char **passwords,Error *error);
bool str_eq(const char *a,const char *b);
bool field_eq(J *object,const char *key,const char *text);
bool flag(J *object,const char *key);
char *config_render(const char *template,const char *extra,J *config,J *dns,J *routes,const char *domain,Error *error);
bool standard_auth(const char *runtime);
char *access_profile(J *settings,J *user,J *dns,Error *error);
char *access_nft(J *settings,const char *device,Error *error);
J *firewall_sections(J *settings,Error *error);
J *settings_defaults(void);
J *settings_read(J *config, J *dns, J *routes);
J *settings_validate(J *input, Error *error);
J *settings_validate_plan(J *input,J *plan,Error *error);
bool settings_confirm_restart(J *,bool,char **,Error *);
J *settings_impact(J *,J *,bool,bool,bool,J *,bool *,Error *);
J *dns_validate(const char *host, const char *ipv6_pool, J *addresses, Error *error);
enum { SETTINGS_DNS_LIMIT = 3, SETTINGS_ROUTE_LIMIT = 128 };
J *capacity_describe(J *settings, Error *error);
J *bandwidth_plan(J *settings, Error *error);
bool access_validate(J *settings, const char *route_mode, Pool pools[3], Error *error);
void revision_update(uint32_t hash[3], const void *bytes, size_t length);
void revision_text(const uint32_t hash[3], char output[25]);
#endif

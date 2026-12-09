/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <limits.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool fail(Error *error, const char *code) { if (error && !error->code) error->code=code; return false; }
bool str_eq(const char *a,const char *b) { return a && b ? !strcmp(a,b) : a==b; }
bool field_eq(J *object,const char *key,const char *text) { return str_eq(string_value(member(object,key)),text); }
bool flag(J *object,const char *key) { J *value=member(object,key); return json_object_is_type(value,json_type_boolean) && json_object_get_boolean(value); }
void *allocate(size_t count, size_t size) {
    void *value = count && size <= SIZE_MAX / count ? calloc(count, size) : NULL;
    if (!value) { fputs("lansyra: allocation failed\n", stderr); exit(70); }
    return value;
}
char *copy_string(const char *value) { size_t n=strlen(value)+1; char *out=allocate(n,1); memcpy(out,value,n); return out; }
J *member(J *object, const char *key) {
    J *value=NULL;
    if (json_object_is_type(object,json_type_object)) json_object_object_get_ex(object,key,&value);
    return value;
}
const char *string_value(J *value) {
    if (!json_object_is_type(value,json_type_string)) return NULL;
    const char *text=json_object_get_string(value);
    return strlen(text)==(size_t)json_object_get_string_len(value) ? text : NULL;
}
const char *string_member(J *object,const char *key,const char *fallback) {
    const char *value=string_value(member(object,key)); return value ? value : fallback;
}
J *clone(J *value) {
    J *result=NULL;
    if (value && json_object_deep_copy(value,&result,NULL)) { fputs("lansyra: clone failed\n",stderr); exit(70); }
    return result;
}
static bool contains_null(J *value) {
    if (!value) return true;
    if (json_object_is_type(value,json_type_array)) {
        for(size_t i=0;i<json_object_array_length(value);i++) if(contains_null(json_object_array_get_idx(value,i))) return true;
    } else if(json_object_is_type(value,json_type_object)) {
        json_object_object_foreach(value,key,child) { (void)key; if(contains_null(child)) return true; }
    } else if(json_object_is_type(value,json_type_string) && !string_value(value)) return true;
    return false;
}
/* json-c replaces duplicate keys. Reject them before decoding a privileged
 * request or recovery journal, including equivalent escaped spellings. */
typedef struct { const char *text; size_t length,position; } JsonScan;
static void scan_space(JsonScan *s) { while(s->position<s->length && strchr(" \t\r\n",s->text[s->position])) s->position++; }
static J *scan_string(JsonScan *s) {
    size_t start=s->position++;
    while(s->position<s->length) {
        unsigned char ch=(unsigned char)s->text[s->position++];
        if(ch=='\\') { if(s->position>=s->length) return NULL; s->position++; }
        else if(ch=='"') {
            size_t count=s->position-start;
            struct json_tokener *t=json_tokener_new_ex(2); if(!t) return NULL;
            json_tokener_set_flags(t,JSON_TOKENER_STRICT|JSON_TOKENER_VALIDATE_UTF8);
            J *key=json_tokener_parse_ex(t,s->text+start,(int)count);
            if(json_tokener_get_error(t)==json_tokener_continue)
                key=json_tokener_parse_ex(t,"",1);
            bool ok=json_tokener_get_error(t)==json_tokener_success; json_tokener_free(t);
            if(!ok) { json_object_put(key); return NULL; }
            return key;
        } else if(ch<32) return NULL;
    }
    return NULL;
}
static bool scan_value(JsonScan *s,unsigned depth) {
    scan_space(s); if(s->position>=s->length || depth>=32) return false;
    char ch=s->text[s->position];
    if(ch=='"') { J *value=scan_string(s); bool ok=value!=NULL; json_object_put(value); return ok; }
    if(ch!='{' && ch!='[') {
        size_t start=s->position;
        while(s->position<s->length && !strchr(" \t\r\n,]}",s->text[s->position])) s->position++;
        if(s->position==start) return false;
        char first=s->text[start]; return first=='t'||first=='f'||first=='n'||first=='-'||isdigit((unsigned char)first);
    }
    bool object=ch=='{'; char close=object ? '}' : ']'; s->position++; scan_space(s);
    J *seen=object ? json_object_new_object() : NULL; bool ok=false;
    if(s->position<s->length && s->text[s->position]==close) { s->position++; ok=true; goto done; }
    for(;;) {
        if(object) {
            if(s->position>=s->length || s->text[s->position]!='"') break;
            J *key=scan_string(s); const char *name=string_value(key);
            if(!name || member(seen,name)) { json_object_put(key); break; }
            put_bool(seen,name,true); json_object_put(key); scan_space(s);
            if(s->position>=s->length || s->text[s->position++]!=':') break;
        }
        if(!scan_value(s,depth+1)) break;
        scan_space(s); if(s->position>=s->length) break;
        char next=s->text[s->position++]; if(next==close) { ok=true; break; }
        if(next!=',') break;
        scan_space(s);
    }
done:
    json_object_put(seen); return ok;
}
J *parse_json(const char *text,size_t length,bool nullable,Error *error) {
    if(!text || length>=INT_MAX || memchr(text,0,length)) { fail(error,"bad_request"); return NULL; }
    JsonScan scan={text,length,0};
    if(!scan_value(&scan,0)) { fail(error,"bad_request"); return NULL; }
    scan_space(&scan); if(scan.position!=length) { fail(error,"bad_request"); return NULL; }
    struct json_tokener *parser=json_tokener_new_ex(32);
    if(!parser) { fail(error,"internal_error"); return NULL; }
    json_tokener_set_flags(parser,JSON_TOKENER_STRICT|JSON_TOKENER_VALIDATE_UTF8);
    J *value=json_tokener_parse_ex(parser,text,(int)length);
    if(json_tokener_get_error(parser)==json_tokener_continue) {
        J *end=json_tokener_parse_ex(parser,"",1);
        if(end) value=end;
    }
    bool valid=json_tokener_get_error(parser)==json_tokener_success;
    json_tokener_free(parser);
    if(!valid || (!nullable && contains_null(value))) { json_object_put(value); fail(error,"bad_request"); return NULL; }
    return value;
}
bool array_limit(J *value,size_t max) { return json_object_is_type(value,json_type_array) && json_object_array_length(value)<=max; }
bool plain_text(const char *value,size_t max) {
    if(!value || strlen(value)>max) return false;
    for(const unsigned char *p=(const unsigned char *)value;*p;p++) if(*p<32||*p==127) return false;
    return true;
}
bool decimal(const char *value,uint64_t max,uint64_t *result) {
    if(!value||!*value) return false;
    uint64_t out=0;
    for(const unsigned char *p=(const unsigned char *)value;*p;p++) {
        if(*p<'0'||*p>'9'||out>max/10||(out==max/10 && (uint64_t)(*p-'0')>max%10)) return false;
        out=out*10+*p-'0';
    }
    if(result) *result=out;
    return true;
}
void put_string(J *object,const char *key,const char *value) { json_object_object_add(object,key,json_object_new_string(value)); }
void put_bool(J *object,const char *key,bool value) { json_object_object_add(object,key,json_object_new_boolean(value)); }
void put_int(J *object,const char *key,int64_t value) { json_object_object_add(object,key,json_object_new_int64(value)); }
static void reserve(Text *text,size_t extra) {
    if(extra>SIZE_MAX-text->length-1) { fputs("lansyra: text limit\n",stderr); exit(70); }
    size_t need=text->length+extra+1;
    if(need<=text->capacity) return;
    size_t capacity=text->capacity ? text->capacity : 256;
    while(capacity<need) { if(capacity>SIZE_MAX/2) { capacity=need; break; } capacity*=2; }
    char *data=realloc(text->data,capacity);
    if(!data) { fputs("lansyra: allocation failed\n",stderr); exit(70); }
    text->data=data; text->capacity=capacity;
}
void text_add(Text *text,const char *value) { size_t n=strlen(value); reserve(text,n); memcpy(text->data+text->length,value,n+1); text->length+=n; }
void text_format(Text *text,const char *format,...) {
    va_list args,copy; va_start(args,format); va_copy(copy,args);
    int n=vsnprintf(NULL,0,format,copy); va_end(copy);
    if(n<0) { va_end(args); fputs("lansyra: format failed\n",stderr); exit(70); }
    reserve(text,(size_t)n); vsnprintf(text->data+text->length,(size_t)n+1,format,args); va_end(args); text->length+=(size_t)n;
}
void text_free(Text *text) { free(text->data); memset(text,0,sizeof(*text)); }
char *text_take(Text *text) { char *out=text->data ? text->data : copy_string(""); memset(text,0,sizeof(*text)); return out; }
void revision_update(uint32_t hash[3],const void *bytes,size_t length) {
    const uint8_t *data=bytes;
    for(size_t i=0;i<length;i++) { hash[0]=hash[0]*131+data[i]; hash[1]=hash[1]*65599+data[i]; }
    hash[2]+=(uint32_t)length;
}
void revision_text(const uint32_t hash[3],char output[25]) { snprintf(output,25,"%08x%08x%08x",(unsigned)hash[0],(unsigned)hash[1],(unsigned)hash[2]); }

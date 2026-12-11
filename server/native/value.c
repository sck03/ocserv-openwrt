/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <limits.h>
#include <math.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
J *json_clone(J *value) {
    J *result=NULL;
    if (value && json_object_deep_copy(value,&result,NULL)) { fputs("lansyra: clone failed\n",stderr); exit(70); }
    return result;
}
static bool invalid_value(J *value,bool nullable) {
    if (!value) return !nullable;
    if (json_object_is_type(value,json_type_array)) {
        for(size_t i=0;i<json_object_array_length(value);i++) if(invalid_value(json_object_array_get_idx(value,i),nullable)) return true;
    } else if(json_object_is_type(value,json_type_object)) {
        json_object_object_foreach(value,key,child) { (void)key; if(invalid_value(child,nullable)) return true; }
    } else if(json_object_is_type(value,json_type_string) && !nullable && !string_value(value)) return true;
    else if(json_object_is_type(value,json_type_double) && !isfinite(json_object_get_double(value))) return true;
    return false;
}
/* json-c replaces duplicate keys. Reject them before decoding a privileged
 * request or recovery journal, including equivalent escaped spellings. */
typedef struct { const char *text,*omit_member; size_t length,position; bool nullable; } JsonScan;
static void scan_space(JsonScan *s) { while(s->position<s->length && strchr(" \t\r\n",s->text[s->position])) s->position++; }
static bool scan_hex(JsonScan *s,unsigned *value) {
    if(s->length-s->position<4) return false;
    *value=0;
    for(unsigned i=0;i<4;i++) {
        unsigned char ch=(unsigned char)s->text[s->position++]; unsigned digit;
        if(ch>='0' && ch<='9') digit=ch-'0';
        else if(ch>='a' && ch<='f') digit=ch-'a'+10;
        else if(ch>='A' && ch<='F') digit=ch-'A'+10;
        else return false;
        *value=*value*16+digit;
    }
    return true;
}
static bool scan_utf8(JsonScan *s,unsigned char first) {
    unsigned extra,point,minimum;
    if(first>=0xc2 && first<=0xdf) { extra=1; point=first&0x1f; minimum=0x80; }
    else if(first>=0xe0 && first<=0xef) { extra=2; point=first&0x0f; minimum=0x800; }
    else if(first>=0xf0 && first<=0xf4) { extra=3; point=first&7; minimum=0x10000; }
    else return false;
    if(s->length-s->position<extra) return false;
    for(unsigned i=0;i<extra;i++) { unsigned char ch=(unsigned char)s->text[s->position++]; if((ch&0xc0)!=0x80) return false; point=point*64+(ch&0x3f); }
    return point>=minimum && point<=0x10ffff && !(point>=0xd800 && point<=0xdfff);
}
static bool scan_string(JsonScan *s,J **decoded) {
    size_t start=s->position++; bool has_escape=false;
    while(s->position<s->length) {
        unsigned char ch=(unsigned char)s->text[s->position++];
        if(ch=='\\') {
            has_escape=true;
            if(s->position>=s->length) return false;
            char escaped=s->text[s->position++];
            if(escaped=='u') {
                unsigned point; if(!scan_hex(s,&point)) return false;
                if(point>=0xd800 && point<=0xdbff) {
                    if(s->length-s->position<6 || s->text[s->position++]!='\\' || s->text[s->position++]!='u' ||
                       !scan_hex(s,&point) || point<0xdc00 || point>0xdfff) return false;
                } else if(point>=0xdc00 && point<=0xdfff) return false;
            } else if(!strchr("\"\\/bfnrt",escaped)) return false;
        }
        else if(ch=='"') {
            size_t count=s->position-start;
            if(!decoded) return true;
            if(!has_escape) { *decoded=json_object_new_string_len(s->text+start+1,(int)count-2); return *decoded!=NULL; }
            struct json_tokener *t=json_tokener_new_ex(2); if(!t) return false;
            json_tokener_set_flags(t,JSON_TOKENER_VALIDATE_UTF8);
            J *key=json_tokener_parse_ex(t,s->text+start,(int)count);
            if(json_tokener_get_error(t)==json_tokener_continue)
                key=json_tokener_parse_ex(t,"",1);
            bool ok=json_tokener_get_error(t)==json_tokener_success; json_tokener_free(t);
            if(!ok) { json_object_put(key); return false; }
            *decoded=key; return true;
        } else if(ch<32 || (ch>=128 && !scan_utf8(s,ch))) return false;
    }
    return false;
}
static bool scan_number(const char *value,size_t length) {
    size_t i=0; if(i<length && value[i]=='-') i++;
    if(i==length) return false;
    if(value[i]=='0') i++;
    else {
        if(value[i]<'1' || value[i]>'9') return false;
        while(i<length && value[i]>='0' && value[i]<='9') i++;
    }
    if(i<length && value[i]=='.') {
        size_t start=++i; while(i<length && value[i]>='0' && value[i]<='9') i++;
        if(i==start) return false;
    }
    if(i<length && (value[i]=='e' || value[i]=='E')) {
        i++; if(i<length && (value[i]=='+' || value[i]=='-')) i++;
        size_t start=i; while(i<length && value[i]>='0' && value[i]<='9') i++;
        if(i==start) return false;
    }
    return i==length;
}
static bool scan_value(JsonScan *s,unsigned depth) {
    scan_space(s); if(s->position>=s->length || depth>=32) return false;
    char ch=s->text[s->position];
    if(ch=='"') return scan_string(s,NULL);
    if(ch!='{' && ch!='[') {
        size_t start=s->position;
        while(s->position<s->length && !strchr(" \t\r\n,]}",s->text[s->position])) s->position++;
        if(s->position==start) return false;
        size_t length=s->position-start; const char *value=s->text+start;
        return (length==4 && (!memcmp(value,"true",4) || (s->nullable && !memcmp(value,"null",4)))) ||
            (length==5 && !memcmp(value,"false",5)) || scan_number(value,length);
    }
    bool object=ch=='{'; char close=object ? '}' : ']'; s->position++; scan_space(s);
    J *seen=object ? json_object_new_object() : NULL; bool ok=false;
    if(s->position<s->length && s->text[s->position]==close) { s->position++; ok=true; goto done; }
    for(;;) {
        if(object) {
            if(s->position>=s->length || s->text[s->position]!='"') break;
            J *key=NULL; if(!scan_string(s,&key)) break;
            const char *name=string_value(key);
            bool omitted=!depth && s->omit_member && str_eq(name,s->omit_member);
            if(!name || (!omitted && member(seen,name))) { json_object_put(key); break; }
            if(!omitted) put_bool(seen,name,true);
            json_object_put(key); scan_space(s);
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
static J *decode_json(const char *text,size_t length,bool nullable,const char *omit_member,Error *error) {
    if(!text || length>=INT_MAX || memchr(text,0,length)) { fail(error,"bad_request"); return NULL; }
    JsonScan scan={.text=text,.length=length,.omit_member=omit_member,.nullable=nullable};
    if(!scan_value(&scan,0)) { fail(error,"bad_request"); return NULL; }
    scan_space(&scan); if(scan.position!=length) { fail(error,"bad_request"); return NULL; }
    struct json_tokener *parser=json_tokener_new_ex(32);
    if(!parser) { fail(error,"internal_error"); return NULL; }
    /* The scanner enforces JSON grammar, Unicode and duplicate-key rules.
     * json-c 0.18 STRICT misclassifies non-ASCII bytes on signed-char targets;
     * use json-c for decoding only, with the same scanner on every version. */
    json_tokener_set_flags(parser,JSON_TOKENER_VALIDATE_UTF8);
    J *value=json_tokener_parse_ex(parser,text,(int)length);
    if(json_tokener_get_error(parser)==json_tokener_continue) {
        J *end=json_tokener_parse_ex(parser,"",1);
        if(end) value=end;
    }
    bool valid=json_tokener_get_error(parser)==json_tokener_success;
    json_tokener_free(parser);
    if(!valid || invalid_value(value,nullable)) { json_object_put(value); fail(error,"bad_request"); return NULL; }
    if(omit_member && json_object_is_type(value,json_type_object)) json_object_object_del(value,omit_member);
    return value;
}
J *parse_json(const char *text,size_t length,bool nullable,Error *error) {
    return decode_json(text,length,nullable,NULL,error);
}
J *parse_json_omitting_member(const char *text,size_t length,const char *name,Error *error) {
    return decode_json(text,length,false,name,error);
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

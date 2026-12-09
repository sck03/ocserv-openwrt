/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "policy.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

static bool alnum_ascii(unsigned char c) { return (c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z'); }
bool ipv4(const char *value,uint32_t *result) {
    if(!value||strlen(value)>15) return false;
    uint32_t address=0;
    for(unsigned part=0;part<4;part++) {
        const char *start=value; unsigned number=0,count=0;
        while(*value>='0'&&*value<='9') { number=number*10+(unsigned)(*value++-'0'); if(++count>3) return false; }
        if(!count||number>255||(count>1&&*start=='0')||(part<3 ? *value!='.' : *value!='\0')) return false;
        address=address*256+number;
        if(part<3) value++;
    }
    if(result) *result=address;
    return true;
}
bool ipv6(const char *value,uint8_t result[16]) {
    if(!plain_text(value,39)||!strchr(value,':')) return false;
    for(const char *p=value;*p;p++) if(!strchr("0123456789abcdefABCDEF:",*p)) return false;
    uint8_t temporary[16];
    return inet_pton(AF_INET6,value,result ? result : temporary)==1;
}
bool unicast6(const uint8_t address[16]) {
    bool zero=true; for(unsigned i=0;i<15;i++) if(address[i]) zero=false;
    return !(zero&&address[15]<=1) && address[0]!=0xff && !(address[0]==0xfe&&(address[1]&0xc0)==0x80);
}
bool network6(const uint8_t address[16],unsigned prefix) {
    if(prefix>128) return false;
    for(unsigned i=prefix;i<128;i++) if(address[i/8]&(1u<<(7-i%8))) return false;
    return true;
}
bool prefix4(const char *value,unsigned *result) {
    uint64_t number;
    if(decimal(value,32,&number)) { *result=(unsigned)number; return true; }
    uint32_t mask;
    if(!ipv4(value,&mask)) return false;
    for(unsigned p=0;p<=32;p++) if(mask==(p ? UINT32_MAX<<(32-p) : 0)) { *result=p; return true; }
    return false;
}
void mask4(unsigned prefix,char output[16]) {
    uint32_t n=prefix ? UINT32_MAX<<(32-prefix) : 0;
    snprintf(output,16,"%u.%u.%u.%u",(unsigned)(n>>24),(unsigned)((n>>16)&255),(unsigned)((n>>8)&255),(unsigned)(n&255));
}
bool domain_name(const char *value) {
    if(!plain_text(value,253)||!*value) return false;
    const char *start=value;
    for(const char *p=value;;p++) {
        if(!*p||*p=='.') {
            size_t length=(size_t)(p-start);
            if(!length||length>63||!alnum_ascii((unsigned char)*start)||!alnum_ascii((unsigned char)p[-1])) return false;
            if(!*p) return true;
            start=p+1;
        } else if(!alnum_ascii((unsigned char)*p)&&*p!='-') return false;
    }
}
char *server_url(const char *value,char host[254],bool add_scheme,Error *error) {
    if(!plain_text(value,512)) { fail(error,"invalid_url"); return NULL; }
    Text full={0};
    if(add_scheme&&!strstr(value,"://")) text_add(&full,"https://");
    text_add(&full,value);
    char *out=text_take(&full);size_t n=strlen(out);
    if(n&&out[n-1]=='/') out[--n]=0;
    bool valid=!strncmp(out,"https://",8);const char *port=NULL;
    if(valid) {
        const char *authority=out+8;
        if(*authority=='[') {
            const char *end=strchr(authority,']');
            size_t size=end ? (size_t)(end-authority-1) : 254;
            valid=size<254;
            if(valid) {
                memcpy(host,authority+1,size);host[size]=0;
                valid=ipv6(host,NULL)&&(!end[1]||end[1]==':');
                if(end[1]==':') port=end+2;
            }
        } else {
            const char *colon=strchr(authority,':');size_t size=colon ? (size_t)(colon-authority) : strlen(authority);
            valid=size<254;
            if(valid) {
                memcpy(host,authority,size);host[size]=0;valid=domain_name(host);
                if(valid&&strspn(host,"0123456789.")==size) valid=ipv4(host,NULL);
                if(colon) port=colon+1;
            }
        }
    }
    if(port) { uint64_t number;valid=valid&&strlen(port)<=5&&decimal(port,65535,&number)&&number>=1; }
    if(!valid) { free(out);fail(error,"invalid_url");return NULL; }
    return out;
}
bool address_equal(const char *first,const char *second) {
    if(!first||!second) return false;
    uint32_t a,b;uint8_t a6[16],b6[16];
    if(ipv4(first,&a)&&ipv4(second,&b)) return a==b;
    if(ipv6(first,a6)&&ipv6(second,b6)) return !memcmp(a6,b6,16);
    return !strcmp(first,second);
}
bool pool4(const char *address,const char *mask,Pool *pool,Error *error) {
    uint32_t ip;unsigned prefix;
    if(!ipv4(address,&ip)||!ip||ip>=UINT32_C(0xe0000000)||(ip>>24)==127||!prefix4(mask,&prefix)||prefix<8||prefix>30) return fail(error,"invalid_pool");
    uint32_t last=(UINT32_C(1)<<(32-prefix))-1;
    if(ip&last) return fail(error,"pool_not_network");
    pool->first=ip;pool->last=ip+last;pool->prefix=prefix;
    snprintf(pool->address,sizeof(pool->address),"%s",address);
    snprintf(pool->cidr,sizeof(pool->cidr),"%s/%u",address,prefix);
    return true;
}
bool pool_contains(const Pool *pool,const char *address) { uint32_t ip;return ipv4(address,&ip)&&ip>pool->first&&ip<pool->last; }
bool pools_overlap(const Pool *a,const Pool *b) { return a->first<=b->last&&b->first<=a->last; }

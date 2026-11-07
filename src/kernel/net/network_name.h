/* RFC 1001/1002 scoped NetBIOS question. Private to the redirector.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETWORK_NAME_H
#define CIUKI_NETWORK_NAME_H
#include <stdint.h>
#include <string.h>
#include "../../../sdk/libciuki/name_wire.h"
static inline unsigned network_name_query(uint8_t query[128],uint16_t id,const char *name,const char *scope)
{
    unsigned bytes=(unsigned)cu_nbns_query(query,id,name,0x20);
    if(!bytes || !scope[0])return bytes;
    unsigned at=45;const char *p=scope;
    while(*p) {
        const char *end=p;while(*end && *end!='.')end++;
        unsigned n=(unsigned)(end-p);
        if(!n || n>63 || at+n+6>128)return 0;
        query[at++]=(uint8_t)n;memcpy(query+at,p,n);at+=n;
        p=*end ? end+1 : end;if(!*p && *end)return 0;
    }
    query[at++]=0;query[at++]=0;query[at++]=32;query[at++]=0;query[at++]=1;
    return at;
}
#endif

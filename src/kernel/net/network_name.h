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
/* fx-bc-nw6: name query targets in the node type's order (1 b-node:
 * broadcast; 2 p-node: WINS; 4 m-node: broadcast, then WINS; 8 h-node:
 * WINS, then broadcast). `broadcast` is the broadcast address value. */
static inline unsigned network_name_order(unsigned node,const uint32_t *wins,unsigned servers,uint32_t broadcast,uint32_t targets[13])
{
    unsigned n=0;if(servers>12)servers=12;
    if(node==1 || node==4 || (node!=2 && !servers))targets[n++]=broadcast;
    if(node!=1)for(unsigned i=0;i<servers;i++)targets[n++]=wins[i];
    if(node==8 && servers)targets[n++]=broadcast;
    return n;
}
#endif

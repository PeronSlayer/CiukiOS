/* Shared HKCR download activation policy. Failures retain confirmation.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOWNLOAD_POLICY_H
#define CIUKI_DOWNLOAD_POLICY_H
#include "../../sdk/win32/include/w32/server.h"
#include <stdlib.h>
#include <string.h>
typedef uint32_t (*desk_registry_transport)(const void *,uint32_t,void *,uint32_t,uint32_t *);
static inline int desk_download_rpc(desk_registry_transport exchange,unsigned op,uint32_t key,
                                    const char *path,const char *name,struct w32r_reply *r,uint8_t *data,unsigned cap) {
    size_t p=strlen(path)+1,n=strlen(name)+1;
    size_t bytes=sizeof(struct w32r_request)+p+n;
    uint8_t *wire=malloc(bytes),*reply=malloc(sizeof(*r)+cap);
    if(!wire || !reply) { free(wire);free(reply);return -1; }
    struct w32r_request a={.version=1,.op=op,.key=key,.access=0x20019,.path_bytes=(uint32_t)p,.name_bytes=(uint32_t)n};
    memcpy(wire,&a,sizeof(a));memcpy(wire+sizeof(a),path,p);memcpy(wire+sizeof(a)+p,name,n);
    uint32_t used=0;uint32_t error=exchange(wire,(uint32_t)bytes,reply,sizeof(*r)+cap,&used);
    free(wire);
    if(!error && used>=sizeof(*r)) {
        memcpy(r,reply,sizeof(*r));
        if(r->version!=1 || r->error || r->name_bytes || r->data_bytes>cap || used!=sizeof(*r)+r->data_bytes)error=13;
        else if(r->data_bytes)memcpy(data,reply+sizeof(*r),r->data_bytes);
    } else error=13;
    free(reply);return error?-1:0;
}
static inline int desk_download_confirm(const char *path,desk_registry_transport exchange) {
    if(!path || !exchange)return 1;
    const char *base=path,*ext=NULL;
    for(const char *p=path;*p;p++) {
        if(*p=='/' || *p=='\\') {base=p+1;ext=NULL;}
        else if(*p=='.')ext=p;
    }
    if(!ext || ext==base || !ext[1] || strlen(ext)>=64)return 1;
    struct w32r_reply r={0};uint8_t data[522];uint32_t key=0,flags=0;
    if(desk_download_rpc(exchange,W32R_OPEN,W32R_HKCR,ext,"",&r,data,sizeof(data)))return 1;
    key=r.key;int e=desk_download_rpc(exchange,W32R_QUERY,key,"","",&r,data,sizeof(data));
    unsigned length=r.data_bytes;unsigned type=r.type;
    struct w32r_reply closed;uint8_t unused[1];
    desk_download_rpc(exchange,W32R_CLOSE,key,"","",&closed,unused,sizeof(unused));
    if(e || type!=1 || length<4 || length>520 || (length&1) || data[length-1] || data[length-2])return 1;
    char cls[260];unsigned at=0;
    /* ProgID identifiers are registry path components, conventionally ASCII.
     * Refuse malformed/non-ASCII identifiers without weakening confirmation. */
    for(unsigned i=0;i+2<length;i+=2) {
        if(!data[i] || data[i+1] || data[i]=='\\' || data[i]=='/')return 1;
        cls[at++]=(char)data[i];
    }
    cls[at]=0;
    if(!at || desk_download_rpc(exchange,W32R_OPEN,W32R_HKCR,cls,"",&r,data,sizeof(data)))return 1;
    key=r.key;e=desk_download_rpc(exchange,W32R_QUERY,key,"","EditFlags",&r,data,sizeof(data));
    if(!e && (r.type==3 || r.type==4) && r.data_bytes==4)
        flags=data[0]|(uint32_t)data[1]<<8|(uint32_t)data[2]<<16|(uint32_t)data[3]<<24;
    desk_download_rpc(exchange,W32R_CLOSE,key,"","",&closed,unused,sizeof(unused));
    return e || !(flags&0x10000u) || (flags&0x20000u);
}
#endif

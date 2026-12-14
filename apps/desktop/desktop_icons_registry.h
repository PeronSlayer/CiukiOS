/* SPDX-License-Identifier: MIT
 * Private worker-only adapter to the existing HKCU broker; no new ABI. */
#ifndef CIUKI_DESKTOP_ICONS_REGISTRY_H
#define CIUKI_DESKTOP_ICONS_REGISTRY_H
#include "desktop_icons.h"
#include "../../sdk/win32/include/w32/server.h"
#include <errno.h>
#include <string.h>
typedef uint32_t (*cfg_icon_exchange)(const void *,uint32_t,void *,uint32_t,uint32_t *);
static inline int cfg_icon_registry_error(uint32_t error)
{
    switch(error) {
    case 0:return 0; case 2:case 3:return ENOENT; case 5:return EACCES;
    case 8:return ENOMEM; case 13:case 87:return EINVAL; case 112:return ENOSPC;
    case 234:return EOVERFLOW; case 1062:return EPIPE; default:return EIO;
    }
}
static inline int cfg_icon_registry_value(cfg_icon_exchange exchange, unsigned op, uint32_t *key, const char *path,
                                          const char *name, int *value)
{
    unsigned char input[512], output[sizeof(struct w32r_reply)+4];
    size_t p=strlen(path)+1,n=strlen(name)+1;
    struct w32r_request request={.version=W32R_VERSION,.op=op,.key=*key,
        .access=op==W32R_CREATE ? 0x2001f : 0x20019,.type=op==W32R_SET ? 4 : 0,.path_bytes=(uint32_t)p,
        .name_bytes=(uint32_t)n,.data_bytes=op==W32R_SET ? 4 : 0};
    size_t size=sizeof(request)+p+n+request.data_bytes;
    if(size>sizeof(input)) return EOVERFLOW;
    memcpy(input,&request,sizeof(request)); memcpy(input+sizeof(request),path,p);
    memcpy(input+sizeof(request)+p,name,n);
    if(request.data_bytes) { unsigned char *d=input+sizeof(request)+p+n; d[0]=(unsigned char)!!*value; d[1]=d[2]=d[3]=0; }
    uint32_t used=0,error=exchange(input,(uint32_t)size,output,sizeof(output),&used);
    if(error) return cfg_icon_registry_error(error);
    if(used<sizeof(struct w32r_reply)) return EIO;
    struct w32r_reply reply; memcpy(&reply,output,sizeof(reply));
    if(reply.error) return cfg_icon_registry_error(reply.error);
    if(reply.version!=W32R_VERSION) return EIO;
    if(op==W32R_OPEN || op==W32R_CREATE) *key=reply.key;
    if(op==W32R_INFO) *value=reply.disposition>0x7fffffffu ? 0x7fffffff : (int)reply.disposition;   /* the value count */
    if(op==W32R_QUERY) {
        if(reply.type!=4 || reply.data_bytes!=4 || reply.name_bytes || used!=sizeof(reply)+4) return EINVAL;
        const unsigned char *d=output+sizeof(reply);
        if(d[0]>1 || d[1] || d[2] || d[3]) return EINVAL;
        *value=d[0];
    }
    return 0;
}
static inline int cfg_icons_registry(int hidden[CFG_SYSTEM_ICONS], cfg_icon_exchange exchange, int writing)
{
    static const char *const branches[]={
        "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\HideDesktopIcons\\ClassicStartMenu",
        "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\HideDesktopIcons\\NewStartPanel"};
    static const char *const clsids[]={"{20D04FE0-3AEA-1069-A2D8-08002B30309D}",
        "{59031A47-3F72-44A7-89C5-5595FE6B30EE}","{645FF040-5081-101B-9F08-00AA002F954E}",
        "{3ADD1653-EB32-4CB0-BBD7-DFA0ABB5ACCA}","{208D2C60-3AEA-1069-A2D7-08002B30309D}"};
    if(!exchange) return 0;
    unsigned found=0;
    for(unsigned b=0;b<2;b++) {
        uint32_t key=W32R_HKCU; int dummy=0;
        int e=cfg_icon_registry_value(exchange,writing ? W32R_CREATE : W32R_OPEN,&key,branches[b],"",&dummy);
        if(e==ENOENT && !writing) continue;
        if(e) return e;
        /* fx-uiperf round 2: a key without values (the usual case: no icon hidden) answers every query "absent";
         * RegQueryInfoKey's value count says so in one request instead of five (Files reads this on each
         * window's first scan and each 1 s media scan: 2 x (open, 5 queries, close) = 14 requests before). */
        int values=1;
        if(!writing && !cfg_icon_registry_value(exchange,W32R_INFO,&key,"","",&values) && !values) {
            int closed=cfg_icon_registry_value(exchange,W32R_CLOSE,&key,"","",&dummy);
            if(closed) return closed;
            continue;
        }
        for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) {
            if(!writing && (found&(1u<<i))) continue;
            int value=hidden[i];
            e=cfg_icon_registry_value(exchange,writing ? W32R_SET : W32R_QUERY,&key,"",clsids[i],&value);
            if(!e && !writing) { hidden[i]=value; found|=1u<<i; }
            if(e && (writing || (e!=ENOENT && e!=EINVAL))) break;
            e=0;
        }
        int closed=cfg_icon_registry_value(exchange,W32R_CLOSE,&key,"","",&dummy);
        if(e || closed) return e ? e : closed;
        if(!writing && found==((1u<<CFG_SYSTEM_ICONS)-1u)) break;
    }
    return 0;
}
#endif

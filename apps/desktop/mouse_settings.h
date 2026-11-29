/* HKCU mouse settings: decimal REG_SZ, as Wine sysparams.c. The caller runs
 * registry I/O on a worker. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKTOP_MOUSE_SETTINGS_H
#define CIUKI_DESKTOP_MOUSE_SETTINGS_H
#include "explorer_settings.h"
#include <stdio.h>
#include <limits.h>
static inline const char *desk_mouse_value_name(unsigned i)
{
    static const char *const names[]={"MouseThreshold1","MouseThreshold2","MouseSpeed","MouseSensitivity"};
    return names[i];
}
static inline int desk_mouse_value_valid(unsigned i,uint32_t v)
{ return i<2 ? v<=INT32_MAX : i==2 ? v<=2 : v>=1 && v<=20; }
static inline int desk_mouse_registry_read(desk_explorer_exchange x,uint32_t values[4],unsigned *present)
{
    uint32_t key; *present=0;
    int e=desk_explorer_key(x,W32R_OPEN,"Control Panel\\Mouse",&key);   /* l10n-ignore: HKCU registry key */
    if(e==-ENOENT) return 0;
    if(e) return e;
    for(unsigned i=0;i<4;i++) {
        uint8_t bytes[16]; unsigned got=0; uint32_t type=0;
        e=desk_explorer_value(x,key,desk_mouse_value_name(i),bytes,sizeof(bytes),&got,&type);
        if(e<0) break;
        if(e || type!=1 || got<2 || got>11 || bytes[got-1]) {e=0;continue;}
        uint32_t value=0; unsigned k=0;
        for(;k+1<got;k++) {
            if(bytes[k]<'0' || bytes[k]>'9' || value>(UINT32_MAX-(bytes[k]-'0'))/10) break;
            value=value*10+bytes[k]-'0';
        }
        if(k+1==got && desk_mouse_value_valid(i,value)) { values[i]=value; *present|=1u<<i; }
    }
    desk_explorer_close(x,key); return e<0 ? e : 0;
}
static inline int desk_mouse_registry_write(desk_explorer_exchange x,const uint32_t values[4],unsigned mask)
{
    if(!(mask&15u)) return 0;
    uint32_t key;
    int e=desk_explorer_key(x,W32R_CREATE,"Control Panel\\Mouse",&key);   /* l10n-ignore: HKCU registry key */
    if(e) return e;
    for(unsigned i=0;i<4 && !e;i++) if(mask&(1u<<i)) {
        char text[12]; int n=snprintf(text,sizeof(text),"%u",values[i]);
        e=desk_explorer_set(x,key,desk_mouse_value_name(i),1,text,(unsigned)n+1);
    }
    desk_explorer_close(x,key); return e;
}
#endif

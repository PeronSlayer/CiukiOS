/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKTOP_ICONS_H
#define CIUKI_DESKTOP_ICONS_H
#include <string.h>
#define CFG_SYSTEM_ICONS 5
enum { CFG_ICON_COMPUTER, CFG_ICON_DOCUMENTS, CFG_ICON_BIN, CFG_ICON_PICTURES, CFG_ICON_NETWORK };
static inline const char *cfg_system_icon(unsigned id, int alternate, int full)
{
    static const char *const normal[CFG_SYSTEM_ICONS]={"ciuki-computer","user-home","user-trash","folder","network-workgroup"};
    static const char *const other[CFG_SYSTEM_ICONS]={"ciuki-computer","folder","edit-delete","image-x-generic","network-server"};
    if(id>=CFG_SYSTEM_ICONS) return "folder";
    return alternate ? other[id] : id==CFG_ICON_BIN && full ? "user-trash-full" : normal[id];
}
/* Bounded settings-line reader for Files, which does not link the settings model. */
static inline int cfg_system_icon_flag(const char *text,const char *key)
{
    int value=0; size_t n=strlen(key);
    for(const char *p=text;*p;) {
        const char *end=strchr(p,'\n'); size_t len=end ? (size_t)(end-p) : strlen(p);
        if(len==n+2 && !strncmp(p,key,n) && p[n]=='=' && (p[n+1]=='0' || p[n+1]=='1')) value=p[n+1]=='1';
        p+=len; if(*p) p++;
    }
    return value;
}
#endif

/* Win16 registration API over the same native registry, with DWORD keys.
 * The Windows 3.1 HKEY_CLASSES_ROOT value is 1. SPDX-License-Identifier: MIT */
#include "internal.h"
int w16ui_shell_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                         struct w16ui_scope *s,uintptr_t *out) {
    uint32_t key=a[0]==1?0x80000000u:a[0],result=0;
    const char *path=e->ordinal==3 || e->ordinal==7?0:w16ui_scope_string(c,s,a[1],0);
    if(e->ordinal!=3 && e->ordinal!=7 && a[1] && !path)return 0;
    const char *symbols[]={"","RegOpenKeyA","RegCreateKeyA","RegCloseKey","RegDeleteKeyA",
        "RegSetValueA","RegQueryValueA","RegEnumKeyA"};
    if(e->ordinal<1 || e->ordinal>7)return w16ui_fail(c,50,"win16-shell-export");
    uintptr_t address=c->ops.resolve(c->opaque,"advapi32.dll",symbols[e->ordinal]);
    if(!address)return w16ui_fail(c,127,"win16-shell-native-export-missing");
    if(e->ordinal<=2) {
        typedef uint32_t (W32API *fn)(uint32_t,const char *,uint32_t *);
        *out=((fn)address)(key,path,&result);
        return *out || w16ui_write(c,a[2],&result,4);
    }
    if(e->ordinal==3){typedef uint32_t (W32API *fn)(uint32_t);*out=((fn)address)(key);return 1;}
    if(e->ordinal==4){typedef uint32_t (W32API *fn)(uint32_t,const char *);*out=((fn)address)(key,path);return 1;}
    if(e->ordinal==5) {
        const char *value=w16ui_scope_string(c,s,a[3],0);if(a[3] && !value)return 0;
        typedef uint32_t (W32API *fn)(uint32_t,const char *,uint32_t,const char *,uint32_t);
        *out=((fn)address)(key,path,a[2],value,a[4]);return 1;
    }
    if(e->ordinal==6) {
        uint32_t count;if(!w16ui_read(c,a[3],&count,4))return 0;
        if(count>65536)return w16ui_fail(c,87,"win16-registry-buffer-size");
        char *value=a[2]?w16ui_scope_block(c,s,count):0;
        if(a[2] && !value)return 0;
        typedef uint32_t (W32API *fn)(uint32_t,const char *,char *,uint32_t *);
        uint32_t capacity=count;*out=((fn)address)(key,path,value,&count);
        if(!w16ui_write(c,a[3],&count,4))return 0;
        return *out || !a[2] || w16ui_write(c,a[2],value,count<capacity?count:capacity);
    }
    /* RegEnumKey's second parameter is an index, not a string. */
    if(a[3]>65536)return w16ui_fail(c,87,"win16-registry-buffer-size");
    char *value=w16ui_scope_block(c,s,a[3]);if(!value)return 0;
    typedef uint32_t (W32API *fn)(uint32_t,uint32_t,char *,uint32_t);
    *out=((fn)address)(key,a[1],value,a[3]);
    return *out || w16ui_write(c,a[2],value,a[3]);
}

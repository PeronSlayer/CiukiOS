/* Win16 registration API over the same native registry, with DWORD keys: SHELL.1-7 (Windows 3.1) and, since
 * fx-win16beta, KERNEL.216-227 (Windows 95/98's KRNL386 registry functions, which Windows 98's own 16-bit
 * programs import). Both follow Wine 10.0 dlls/krnl386.exe16/registry.c, where the SHELL entries are the same
 * functions: a key of 0 or 1 is HKEY_CLASSES_ROOT (fix_win16_hkey), RegQueryValue16 takes only the low word of the
 * size, RegSetValueEx16 measures a REG_SZ given with size 0. SPDX-License-Identifier: MIT */
#include "internal.h"
enum { OPEN, CREATE, CLOSE, DELETE_KEY, SET_VALUE, QUERY_VALUE, ENUM_KEY, DELETE_VALUE, ENUM_VALUE, QUERY_VALUE_EX,
       SET_VALUE_EX, FLUSH, OPERATIONS };
static const char *const symbols[OPERATIONS]={"RegOpenKeyA","RegCreateKeyA","RegCloseKey","RegDeleteKeyA",
    "RegSetValueA","RegQueryValueA","RegEnumKeyA","RegDeleteValueA","RegEnumValueA","RegQueryValueExA",
    "RegSetValueExA","RegFlushKey"};
static int operation(const struct w16ui_export *e) {
    static const uint8_t kernel[12]={ENUM_KEY,OPEN,CREATE,DELETE_KEY,CLOSE,SET_VALUE,DELETE_VALUE,ENUM_VALUE,
                                     QUERY_VALUE,QUERY_VALUE_EX,SET_VALUE_EX,FLUSH};   /* KERNEL.216 .. 227 */
    if(e->module[0]=='K')return e->ordinal>=216 && e->ordinal<=227?kernel[e->ordinal-216]:-1;
    return e->ordinal>=1 && e->ordinal<=7?(int)e->ordinal-1:-1;
}
/* A guest DWORD that sizes a buffer: read, bounded by the buffer's segment when the buffer is given. */
static int size_of(struct w16ui *c,uint32_t pointer,uint32_t buffer,uint32_t *size) {
    *size=0;
    if(!pointer)return 1;
    if(!w16ui_read(c,pointer,size,4))return 0;
    if(buffer && *size>65536u-(buffer&65535u))*size=65536u-(buffer&65535u);
    if(*size>65536u)return w16ui_fail(c,87,"win16-registry-buffer-size");
    return 1;
}
static int write_back(struct w16ui *c,uint32_t pointer,const void *value,uint32_t bytes) {
    return !pointer || !bytes || w16ui_write(c,pointer,value,bytes);
}
int w16ui_registry16(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    int op=operation(e);
    if(op<0)return w16ui_fail(c,50,"win16-shell-export");
    uint32_t key=a[0]<=1?0x80000000u:a[0],result=0;
    /* the second argument is a name except for an index (RegEnumKey, RegEnumValue) or nothing (close, flush) */
    int named=op!=CLOSE && op!=ENUM_KEY && op!=ENUM_VALUE && op!=FLUSH;
    const char *path=named && a[1]?w16ui_scope_string(c,s,a[1],0):0;
    if(named && a[1] && !path)return 0;
    uintptr_t address=c->ops.resolve(c->opaque,"advapi32.dll",symbols[op]);
    if(!address)return w16ui_fail(c,127,"win16-shell-native-export-missing");
    switch(op) {
    case OPEN: case CREATE: {
        typedef uint32_t (W32API *fn)(uint32_t,const char *,uint32_t *);
        *out=((fn)address)(key,path,&result);
        return *out || w16ui_write(c,a[2],&result,4);
    }
    case CLOSE: case FLUSH:{typedef uint32_t (W32API *fn)(uint32_t);*out=((fn)address)(key);return 1;}
    case DELETE_KEY: case DELETE_VALUE:{typedef uint32_t (W32API *fn)(uint32_t,const char *);*out=((fn)address)(key,path);return 1;}
    case SET_VALUE: {
        const char *value=a[3]?w16ui_scope_string(c,s,a[3],0):0;if(a[3] && !value)return 0;
        typedef uint32_t (W32API *fn)(uint32_t,const char *,uint32_t,const char *,uint32_t);
        *out=((fn)address)(key,path,a[2],value,a[4]);return 1;
    }
    case QUERY_VALUE: {
        uint32_t count;if(!w16ui_read(c,a[3],&count,4))return 0;
        count&=0xffffu;
        char *value=a[2]?w16ui_scope_block(c,s,count+1u):0;
        if(a[2] && !value)return 0;
        typedef uint32_t (W32API *fn)(uint32_t,const char *,char *,uint32_t *);
        uint32_t capacity=count;*out=((fn)address)(key,path,value,&count);
        if(!w16ui_write(c,a[3],&count,4))return 0;
        return *out || !a[2] || w16ui_write(c,a[2],value,count<capacity?count:capacity);
    }
    case ENUM_KEY: {
        if(a[3]>65536)return w16ui_fail(c,87,"win16-registry-buffer-size");
        char *value=w16ui_scope_block(c,s,a[3]);if(!value)return 0;
        typedef uint32_t (W32API *fn)(uint32_t,uint32_t,char *,uint32_t);
        *out=((fn)address)(key,a[1],value,a[3]);
        return *out || w16ui_write(c,a[2],value,a[3]);
    }
    case ENUM_VALUE: { /* (key, index, name, name size, reserved, type, data, data size) */
        uint32_t name_size,data_size,type=0;
        if(!size_of(c,a[3],a[2],&name_size) || !size_of(c,a[7],a[6],&data_size))return 0;
        char *name=w16ui_scope_block(c,s,name_size+1u);uint8_t *data=a[6]?w16ui_scope_block(c,s,data_size+1u):0;
        if(!name || (a[6] && !data))return 0;
        uint32_t name_capacity=name_size,data_capacity=data_size;
        typedef uint32_t (W32API *fn)(uint32_t,uint32_t,char *,uint32_t *,uint32_t *,uint32_t *,uint8_t *,uint32_t *);
        *out=((fn)address)(key,a[1],name,&name_size,0,a[5]?&type:0,data,a[7]?&data_size:0);
        if(!*out && !write_back(c,a[2],name,name_size+1u<=name_capacity?name_size+1u:name_capacity))return 0;
        if(!*out && !write_back(c,a[6],data,data_size<data_capacity?data_size:data_capacity))return 0;
        return write_back(c,a[3],&name_size,4) && write_back(c,a[5],&type,4) && write_back(c,a[7],&data_size,4);
    }
    case QUERY_VALUE_EX: { /* (key, name, reserved, type, data, data size) */
        uint32_t data_size,type=0;
        if(!size_of(c,a[5],a[4],&data_size))return 0;
        uint8_t *data=a[4]?w16ui_scope_block(c,s,data_size+1u):0;if(a[4] && !data)return 0;
        uint32_t capacity=data_size;
        typedef uint32_t (W32API *fn)(uint32_t,const char *,uint32_t *,uint32_t *,uint8_t *,uint32_t *);
        *out=((fn)address)(key,path,0,a[3]?&type:0,data,a[5]?&data_size:0);
        if(!*out && !write_back(c,a[4],data,data_size<capacity?data_size:capacity))return 0;
        return write_back(c,a[3],&type,4) && write_back(c,a[5],&data_size,4);
    }
    case SET_VALUE_EX: { /* (key, name, reserved, type, data, size) */
        uint32_t size=a[5];const uint8_t *data=0;
        if(a[4] && !size && a[3]==1) {   /* REG_SZ of size 0: its strlen */
            const char *text=w16ui_scope_string(c,s,a[4],0);if(!text)return 0;
            while(text[size])size++;data=(const uint8_t *)text;
        } else if(a[4] && size) {
            if(size>65536u-(a[4]&65535u))return w16ui_fail(c,87,"win16-registry-buffer-size");
            uint8_t *copy=w16ui_scope_block(c,s,size);if(!copy || !w16ui_read(c,a[4],copy,size))return 0;
            data=copy;
        }
        typedef uint32_t (W32API *fn)(uint32_t,const char *,uint32_t,uint32_t,const uint8_t *,uint32_t);
        *out=((fn)address)(key,path,a[2],a[3],data,size);return 1;
    }
    }
    return w16ui_fail(c,50,"win16-shell-export");
}
int w16ui_shell_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                         struct w16ui_scope *s,uintptr_t *out) {
    return w16ui_registry16(c,e,a,s,out);
}

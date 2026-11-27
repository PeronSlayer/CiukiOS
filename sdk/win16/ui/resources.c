/* Bounded NE resource conversion; ANSI resource text becomes UTF-16 in
 * the Win32 template format. SPDX-License-Identifier: MIT */
#include "internal.h"

struct cursor {
    const uint8_t *in;
    uint8_t *out;
    uint32_t size,capacity,read,written,bad;
};
static unsigned take(struct cursor *c,unsigned n) {
    if(n>c->size-c->read) {c->bad=1;return 0;}
    unsigned v=0;
    for(unsigned i=0;i<n;i++)v|=(unsigned)c->in[c->read++]<<(8*i);
    return v;
}
static void emit(struct cursor *c,unsigned v,unsigned n) {
    if(n>c->capacity-c->written) {c->bad=1;return;}
    for(unsigned i=0;i<n;i++)c->out[c->written++]=(uint8_t)(v>>(8*i));
}
static unsigned unicode(unsigned b) {
    static const uint16_t cp1252[32]={0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
        0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,0x90,0x2018,0x2019,0x201c,
        0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
    return b>=0x80 && b<0xa0?cp1252[b-0x80]:b;
}
static void name(struct cursor *c,int atom,int control) {
    unsigned b=take(c,1);
    if(control && b>=0x80) {
        if(b>0x85)c->bad=1;
        emit(c,0xffff,2);emit(c,b,2);return;
    }
    if(atom && b==0xff) {emit(c,0xffff,2);emit(c,take(c,2),2);return;}
    for(;;) {
        emit(c,unicode(b),2);
        if(!b || c->bad)return;
        b=take(c,1);
    }
}
int w16ui_dialog_template(const uint8_t *in,uint32_t size,uint8_t *out,uint32_t cap,uint32_t *written) {
    if(!in || !out || !written || size>65536 || cap>65536)return 0;
    struct cursor c={in,out,size,cap,0,0,0};
    unsigned style=take(&c,4),items=take(&c,1);
    emit(&c,style,4);emit(&c,0,4);emit(&c,items,2);
    for(unsigned i=0;i<4;i++)emit(&c,take(&c,2),2);
    name(&c,1,0);name(&c,0,0);name(&c,0,0);
    if(style&0x40) {emit(&c,take(&c,2),2);name(&c,0,0);}
    for(unsigned item=0;item<items && !c.bad;item++) {
        while(!c.bad && (c.written&3))emit(&c,0,1);
        unsigned xy[4];
        for(unsigned i=0;i<4;i++)xy[i]=take(&c,2);
        unsigned id=take(&c,2),item_style=take(&c,4);
        emit(&c,item_style,4);emit(&c,0,4);
        for(unsigned i=0;i<4;i++)emit(&c,xy[i],2);
        emit(&c,id,2);name(&c,0,1);name(&c,1,0);
        unsigned extra=take(&c,1);
        /* Native USER passes a pointer to the size word. The callback
         * adapter copies only the payload into scoped guest selectors. */
        emit(&c,extra,2);
        for(unsigned i=0;i<extra && !c.bad;i++)emit(&c,take(&c,1),1);
    }
    if(c.bad)return 0;
    *written=c.written;return 1;
}
static int menu_items(struct cursor *c,unsigned depth,unsigned *items) {
    if(depth==32)return 0;
    for(;;) {
        if((*items)++==1024 || c->bad)return 0;
        unsigned flags=take(c,2);
        emit(c,flags,2);
        if(!(flags&0x10))emit(c,take(c,2),2);
        name(c,0,0);
        if(flags&0x10 && !menu_items(c,depth+1,items))return 0;
        if(flags&0x80)return !c->bad;
    }
}
int w16ui_menu_template(const uint8_t *in,uint32_t size,uint8_t *out,uint32_t cap,uint32_t *written) {
    if(!in || !out || !written || size>65536 || cap>65536)return 0;
    struct cursor c={in,out,size,cap,0,0,0};
    unsigned version=take(&c,2),offset=take(&c,2),items=0;
    if(version || offset>c.size-c.read)return 0;
    c.read+=offset;
    emit(&c,0,2);emit(&c,0,2);
    if(!menu_items(&c,0,&items) || c.bad)return 0;
    *written=c.written;return 1;
}
int w16ui_template_handle(struct w16ui *c,struct w16ui_scope *s,uint16_t instance,
                          uint32_t name,int from_global,uintptr_t *result) {
    const uint8_t *bytes=0;uint32_t size=0;
    s->copy_limit=3*W16UI_COPY_LIMIT+2048;
    if(from_global) {
        uint32_t p;
        if(!c->ops.global_lock || !c->ops.global_unlock || !c->ops.global_lock(c->opaque,instance,&p,&size))
            return w16ui_fail(c,6,"win16-common-template-handle");
        if(size>65536)size=65536;
        uint8_t *copy=w16ui_scope_block(c,s,size);
        int ok=copy && w16ui_read(c,p,copy,size);
        c->ops.global_unlock(c->opaque,instance);
        if(!ok)return 0;bytes=copy;
    } else if(!c->ops.resource || !c->ops.resource(c->opaque,instance,5,name,&bytes,&size))
        return w16ui_fail(c,1814,"win16-common-template-resource");
    uint8_t *converted=w16ui_scope_block(c,s,65536);uint32_t n;
    if(!converted || !w16ui_dialog_template(bytes,size,converted,65536,&n))return w16ui_fail(c,1814,"win16-common-template-format");
    uintptr_t alloc=c->ops.resolve(c->opaque,"kernel32.dll","GlobalAlloc");
    uintptr_t lock=c->ops.resolve(c->opaque,"kernel32.dll","GlobalLock");
    uintptr_t unlock=c->ops.resolve(c->opaque,"kernel32.dll","GlobalUnlock");
    uintptr_t release=c->ops.resolve(c->opaque,"kernel32.dll","GlobalFree");
    if(!alloc || !lock || !unlock || !release)return w16ui_fail(c,127,"win16-common-template-native-heap");
    if(s->native_global_count==2)return w16ui_fail(c,8,"win16-common-template-count");
    typedef HANDLE (W32API *alloc_fn)(unsigned,uint32_t);
    typedef void *(W32API *lock_fn)(HANDLE);
    typedef HANDLE (W32API *free_fn)(HANDLE);
    HANDLE h=((alloc_fn)alloc)(0x42,n);if(!h)return w16ui_fail(c,8,"win16-common-template-allocation");
    uint8_t *p=((lock_fn)lock)(h);
    if(!p){((free_fn)release)(h);return w16ui_fail(c,8,"win16-common-template-lock");}
    for(unsigned i=0;i<n;i++)p[i]=converted[i];
    unsigned index=s->native_global_count++;
    s->native_global_unlock=unlock;s->native_global_free=release;
    s->native_globals[index].handle=(uintptr_t)h;s->native_globals[index].bytes=p;s->native_globals[index].size=n;
    *result=(uintptr_t)h;return 1;
}
int w16ui_resource_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                          struct w16ui_scope *scope,uintptr_t *result) {
    int indirect=e->ordinal==218 || e->ordinal==219 || e->ordinal==220 || e->ordinal==240 || e->ordinal==242;
    /* A template conversion can hold both bounded encodings. This is a
     * resource operation, not a synchronous message's 64 KiB payload. */
    scope->copy_limit=2*W16UI_COPY_LIMIT;
    if(!c->ops.resource && !indirect)return w16ui_fail(c,50,"win16-resource-manager-unbound");
    unsigned type=e->ordinal==176?6:e->ordinal==150?4:e->ordinal==177?9:5;
    uint32_t name=e->ordinal==176?(a[1]>>4)+1:a[1];
    const uint8_t *bytes=0;
    uint32_t size=0;
    if(indirect) {
        type=e->ordinal==220?4:5;
        uint32_t p=e->ordinal==220?a[0]:a[1];uint16_t locked=0;
        if(e->ordinal==218 || e->ordinal==240) {
            locked=(uint16_t)p;
            if(!c->ops.global_lock || !c->ops.global_unlock || !c->ops.global_lock(c->opaque,locked,&p,&size))
                return w16ui_fail(c,6,"win16-dialog-template-handle");
        } else size=c->ops.extent?c->ops.extent(c->opaque,p):0;
        if(size>65536)size=65536;
        uint8_t *copy=size?w16ui_scope_block(c,scope,size):0;
        int ok=copy && w16ui_read(c,p,copy,size);
        if(locked)c->ops.global_unlock(c->opaque,locked);
        if(!ok)return w16ui_fail(c,487,"win16-indirect-template-range");
        bytes=copy;
    } else if(!c->ops.resource(c->opaque,(uint16_t)a[0],(uint16_t)type,name,&bytes,&size) || !bytes) {
        /* fx-is5win16: a resource the module does not have is the API's
         * failure value, not a fault of the task. Wine 10.0 user.exe16
         * (LoadString16, LoadMenu16, LoadAccelerators16, DialogBoxParam16,
         * CreateDialogParam16): FindResource16 fails, the call returns 0.
         * Setup stubs probe optional strings and dialogs this way. */
        *result=0;return 1;
    } else if(size>65536)
        return w16ui_fail(c,1814,"win16-resource-not-found-or-size");
    if(type==6) {
        uint32_t at=0;
        for(unsigned i=0;i<=(a[1]&15);i++) {
            if(at>=size)return w16ui_fail(c,1814,"win16-string-resource-bounds");
            unsigned n=bytes[at++];
            if(n>size-at)return w16ui_fail(c,1814,"win16-string-resource-bounds");
            if(i==(a[1]&15)) {
                int cap=(int16_t)a[3];
                if(!a[2]){*result=n;return 1;}   /* Wine LoadString16: a NULL buffer gives the length */
                if(cap<=0) {*result=0;return 1;}
                if(n>=(unsigned)cap)n=(unsigned)cap-1;
                uint8_t *copy=w16ui_scope_block(c,scope,n+1);
                if(!copy)return 0;
                for(unsigned j=0;j<n;j++)copy[j]=bytes[at+j];copy[n]=0;
                if(n+1>65536u-(a[2]&65535) || !c->ops.write || !c->ops.write(c->opaque,a[2],copy,n+1))
                    return w16ui_fail(c,487,"win16-loadstring-output");
                *result=n;return 1;
            }
            at+=n;
        }
        return 0;
    }
    uintptr_t instance=0;
    if(e->ordinal!=220 && !w16ui_handle32(c,W16UI_INSTANCE,(uint16_t)a[0],&instance))return 0;
    if(type==9) {
        /* The table ends at the entry whose fVirt has 80h set (Wine 10.0
         * dlls/user.exe16/user.c TranslateAccelerator16 walks to it); resource
         * compilers pad the resource to its allocated size (InstallShield 3's
         * _INST16 has a 512-byte table of four entries), so the bytes after
         * it are ignored. */
        if(size<5 || size/5>1024)return w16ui_fail(c,1814,"win16-accelerator-resource-bounds");
        unsigned count=size/5;
        for(unsigned i=0;i<size/5;i++)if(bytes[i*5]&0x80){count=i+1;break;}
        ACCEL *native=w16ui_scope_block(c,scope,count*sizeof(*native));
        if(!native)return 0;
        for(unsigned i=0;i<count;i++) {
            native[i].fVirt=bytes[i*5]&0x7f;
            native[i].key=(uint16_t)(bytes[i*5+1]|bytes[i*5+2]<<8);
            native[i].cmd=(uint16_t)(bytes[i*5+3]|bytes[i*5+4]<<8);
        }
        typedef HACCEL (W32API *function)(const ACCEL *,int);
        uintptr_t address=c->ops.resolve(c->opaque,"user32.dll","CreateAcceleratorTableA");
        if(!address)return w16ui_fail(c,127,"win16-native-export-missing");
        uint16_t guest;
        if(!w16ui_handle16(c,W16UI_GLOBAL,(uintptr_t)((function)address)(native,(int)count),&guest))return 0;
        *result=guest;return 1;
    }
    uint8_t *converted=w16ui_scope_block(c,scope,65536);
    if(!converted)return 0;
    uint32_t length=0;
    if(!(type==4?w16ui_menu_template(bytes,size,converted,65536,&length):
        w16ui_dialog_template(bytes,size,converted,65536,&length)))
        return w16ui_fail(c,1814,"win16-ui-resource-format");
    (void)length;
    if(type==4) {
        typedef HMENU (W32API *function)(const void *);
        uintptr_t address=c->ops.resolve(c->opaque,"user32.dll","LoadMenuIndirectA");
        if(!address)return w16ui_fail(c,127,"win16-native-export-missing");
        uint16_t guest;
        if(!w16ui_handle16(c,W16UI_MENU,(uintptr_t)((function)address)(converted),&guest))return 0;
        *result=guest;return 1;
    }
    uintptr_t parent,procedure;
    if(!w16ui_handle32(c,W16UI_WINDOW,(uint16_t)a[2],&parent) || !w16ui_callback32_as(c,a[3],(uint16_t)a[0],W16UI_PROC_DIALOG,&procedure))return 0;
    int modal=e->ordinal==87 || e->ordinal==239 || e->ordinal==218 || e->ordinal==240;
    uintptr_t address=c->ops.resolve(c->opaque,"user32.dll",modal?"DialogBoxIndirectParamA":"CreateDialogIndirectParamA");
    if(!address)return w16ui_fail(c,127,"win16-native-export-missing");
    LPARAM parameter=e->ordinal==239 || e->ordinal==241 || e->ordinal==240 || e->ordinal==242?(LPARAM)a[4]:0;
    struct w16ui_resource_scope lease={c->resource_scope,converted,length};
    c->resource_scope=&lease;
    if(modal) {
        typedef intptr_t (W32API *function)(HINSTANCE,const DLGTEMPLATE *,HWND,DLGPROC,LPARAM);
        *result=(uint16_t)((function)address)((HINSTANCE)instance,(const DLGTEMPLATE *)converted,(HWND)parent,(DLGPROC)procedure,parameter);
    } else {
        typedef HWND (W32API *function)(HINSTANCE,const DLGTEMPLATE *,HWND,DLGPROC,LPARAM);
        HWND window=((function)address)((HINSTANCE)instance,(const DLGTEMPLATE *)converted,(HWND)parent,(DLGPROC)procedure,parameter);
        uint16_t guest;
        if(!w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)window,&guest)){c->resource_scope=lease.previous;return 0;}
        if(window)c->handles[guest].win16=1;
        *result=guest;
    }
    c->resource_scope=lease.previous;
    return 1;
}

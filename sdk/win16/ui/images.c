/* NE icon/cursor groups and bitmap resources. SPDX-License-Identifier: MIT */
#include "internal.h"
static unsigned word(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static uint32_t dword(const uint8_t *p){return word(p)|(uint32_t)word(p+2)<<16;}
/* An icon or cursor group (Windows 3.1 resource formats: the directory, then the image closest to 32x32) to a native
 * handle through USER32 CreateIconFromResourceEx. */
static int group_image32(struct w16ui *c,uint16_t module,unsigned type,const uint8_t *bytes,uint32_t size,uintptr_t *native) {
    if(size<6 || word(bytes) || word(bytes+2)!=(type==14?1:2))return w16ui_fail(c,1814,"win16-icon-group-header");
    unsigned count=word(bytes+4);
    if(!count || count>(size-6)/14)return w16ui_fail(c,1814,"win16-icon-group-count");
    unsigned selected=0,best=UINT32_MAX;
    for(unsigned i=0;i<count;i++) {
        const uint8_t *entry=bytes+6+i*14;
        unsigned w=type==14?(entry[0]?entry[0]:256):word(entry);
        unsigned h=type==14?(entry[1]?entry[1]:256):word(entry+2)/2;
        unsigned distance=(w>32?w-32:32-w)+(h>32?h-32:32-h);
        if(distance<best){best=distance;selected=i;}
    }
    unsigned id=word(bytes+6+selected*14+12);
    if(!c->ops.resource(c->opaque,module,type==14?3:1,id,&bytes,&size) || size<40 || size>0x00ff0000u)
        return w16ui_fail(c,1814,"win16-icon-image-resource");
    uintptr_t address=c->ops.resolve(c->opaque,"user32.dll","CreateIconFromResourceEx");
    if(!address)return w16ui_fail(c,127,"win16-icon-native-export");
    typedef HANDLE (W32API *fn)(uint8_t *,uint32_t,int,uint32_t,int,int,unsigned);
    *native=(uintptr_t)((fn)address)((uint8_t *)bytes,size,type==14,0x00030000,0,0,0);
    return 1;
}
int w16ui_image_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                       struct w16ui_scope *scope,uintptr_t *out) {
    unsigned kind=e->ordinal==173?W16UI_CURSOR:e->ordinal==174?W16UI_ICON:W16UI_GDI;
    uintptr_t native=0;
    if(!a[0]) {
        const char *name=w16ui_scope_string(c,scope,a[1],1);
        if(a[1] && !name)return 0;
        const char *symbol=e->ordinal==173?"LoadCursorA":e->ordinal==174?"LoadIconA":"LoadBitmapA";
        uintptr_t address=c->ops.resolve(c->opaque,"user32.dll",symbol);
        if(!address)return w16ui_fail(c,127,"win16-system-image-export");
        typedef HANDLE (W32API *fn)(HINSTANCE,const char *);
        native=(uintptr_t)((fn)address)(0,name);
    } else {
        const uint8_t *bytes;uint32_t size;
        unsigned type=e->ordinal==173?12:e->ordinal==174?14:2;
        if(!c->ops.resource)return w16ui_fail(c,50,"win16-resource-manager-unbound");
        /* fx-is5win16: an icon, cursor or bitmap the module does not have is
         * a 0 handle: Wine 10.0 user.exe16 LoadIcon16, LoadCursor16 and
         * LoadBitmap16 go through LoadImage16, which returns 0 when
         * FindResource16 fails. */
        if(!c->ops.resource(c->opaque,(uint16_t)a[0],type,a[1],&bytes,&size)){*out=0;return 1;}
        if(type==2) {
            if(size<40 || dword(bytes)!=40)return w16ui_fail(c,1814,"win16-bitmap-resource-header");
            unsigned bpp=word(bytes+14),colors=dword(bytes+32);
            if(!colors && bpp<=8)colors=1u<<bpp;
            uint32_t table=40+colors*4+(dword(bytes+16)==3?12:0);
            if(colors>256 || table>size)return w16ui_fail(c,1814,"win16-bitmap-resource-palette");
            /* The native API has no resource-length argument: validate all
             * uncompressed pixel rows before giving it the bounded blob. */
            int32_t width=(int32_t)dword(bytes+4),height=(int32_t)dword(bytes+8);
            if(width<=0 || !height || height==INT32_MIN || word(bytes+12)!=1 ||
               (bpp!=1 && bpp!=4 && bpp!=8 && bpp!=16 && bpp!=24 && bpp!=32) || dword(bytes+16)>3)
                return w16ui_fail(c,1814,"win16-bitmap-resource-format");
            uint64_t pixels=(((uint64_t)(uint32_t)width*bpp+31)/32)*4*(uint32_t)(height<0?-height:height);
            if(dword(bytes+16)==1 || dword(bytes+16)==2)pixels=dword(bytes+20);
            if(!pixels || pixels>size-table)return w16ui_fail(c,1814,"win16-bitmap-resource-pixels");
            uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll","CreateDIBitmap");
            if(!address)return w16ui_fail(c,127,"win16-bitmap-native-export");
            typedef uint32_t (W32API *fn)(uint32_t,const void *,uint32_t,const void *,const void *,unsigned);
            native=((fn)address)(0,bytes,4,bytes+table,bytes,0);
        } else if(!group_image32(c,(uint16_t)a[0],type,bytes,size,&native))return 0;
    }
    uint16_t guest;
    if(!w16ui_handle16(c,kind,native,&guest))return 0;
    *out=guest;return 1;
}
/* fx-pointprint c33: a module's icon (type 14) or cursor (12) as a native handle, as LoadIcon16/LoadCursor16 find it
 * (above); *native 0 when the module has no such resource. The caller owns the handle (DestroyIcon/DestroyCursor). */
int w16ui_module_image32(struct w16ui *c,uint16_t module,uint32_t name,unsigned type,uintptr_t *native) {
    const uint8_t *bytes;uint32_t size;
    *native=0;
    if(!c->ops.resource)return w16ui_fail(c,50,"win16-resource-manager-unbound");
    if(!module || !c->ops.resource(c->opaque,module,type,name,&bytes,&size))return 1;
    return group_image32(c,module,type,bytes,size,native);
}

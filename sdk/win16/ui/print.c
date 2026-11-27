/* PRINTDLG16 and its global-memory outputs. Native comdlg32 owns the dialog.
 * SPDX-License-Identifier: MIT */
#include "internal.h"
#if defined(__i386__)
#pragma pack(push,1)
#endif
struct print_dialog {
    uint32_t size;HWND owner;HANDLE devmode,devnames;HDC dc;uint32_t flags;
    uint16_t from_page,to_page,minimum_page,maximum_page,copies;
    HINSTANCE instance;LPARAM custom_data;uintptr_t print_hook,setup_hook;
    const char *print_name,*setup_name;HANDLE print_template,setup_template;
};
#if defined(__i386__)
#pragma pack(pop)
_Static_assert(sizeof(struct print_dialog)==66,"native PRINTDLGA size");
_Static_assert(offsetof(struct print_dialog,instance)==34,"native PRINTDLGA instance");
_Static_assert(offsetof(struct print_dialog,print_hook)==42,"native PRINTDLGA hook");
#endif
struct print_state {struct w16ui_dialog_state base;struct w16_printdlg guest;struct print_dialog native;};
static int sync(struct w16ui *c,struct w16ui_dialog_state *base,int from_guest) {
    struct print_state *s=(void *)base;struct w16_printdlg *g=&s->guest;struct print_dialog *n=&s->native;
    if(from_guest) {
        struct w16_printdlg changed;if(!w16ui_read(c,base->guest,&changed,sizeof(changed)))return 0;
        n->flags=(changed.flags&~0x3c000u)|(n->flags&0x3c000);
        n->from_page=changed.from_page;n->to_page=changed.to_page;n->minimum_page=changed.minimum_page;
        n->maximum_page=changed.maximum_page;n->copies=changed.copies;n->custom_data=(int32_t)changed.custom_data;return 1;
    }
    g->flags=(n->flags&~0x3c000u)|(g->flags&0x3c000);g->from_page=n->from_page;g->to_page=n->to_page;
    g->minimum_page=n->minimum_page;g->maximum_page=n->maximum_page;g->copies=n->copies;
    return w16ui_write(c,base->guest,g,sizeof(*g));
}
struct heap {
    HANDLE (W32API *allocate)(unsigned,uint32_t);
    void *(W32API *lock)(HANDLE);
    int (W32API *unlock)(HANDLE);
    HANDLE (W32API *release)(HANDLE);
    uint32_t (W32API *size)(HANDLE);
};
static int from16(struct w16ui *c,const struct heap *heap,uint16_t guest,HANDLE *out) {
    if(!guest){*out=0;return 1;}
    uint32_t p,size;
    if(!c->ops.global_lock || !c->ops.global_unlock || !c->ops.global_lock(c->opaque,guest,&p,&size))
        return w16ui_fail(c,6,"win16-print-global-input");
    if(size>65536){c->ops.global_unlock(c->opaque,guest);return w16ui_fail(c,87,"win16-print-global-size");}
    HANDLE h=heap->allocate(0x42,size);void *bytes=h?heap->lock(h):0;
    int ok=bytes && w16ui_read(c,p,bytes,size);
    c->ops.global_unlock(c->opaque,guest);
    if(bytes)heap->unlock(h);
    if(!ok){if(h)heap->release(h);return w16ui_fail(c,8,"win16-print-global-copy");}
    *out=h;return 1;
}
static int to16(struct w16ui *c,const struct heap *heap,HANDLE native,uint16_t *guest) {
    if(!native)return 1;
    uint32_t size=heap->size(native),h=0,p=0,actual=0;
    if(!size || size>65536 || !c->ops.kernel || !c->ops.global_lock || !c->ops.global_unlock)
        return w16ui_fail(c,87,"win16-print-global-output-size");
    uint32_t args[]={0x42,size,0};
    if(!c->ops.kernel(c->opaque,15,args,&h) || !h)return w16ui_fail(c,8,"win16-print-guest-allocation");
    *guest=(uint16_t)h;
    if(!c->ops.global_lock(c->opaque,*guest,&p,&actual))return w16ui_fail(c,6,"win16-print-guest-output");
    if(actual<size){c->ops.global_unlock(c->opaque,*guest);return w16ui_fail(c,6,"win16-print-guest-output");}
    const void *bytes=heap->lock(native);int ok=bytes && w16ui_write(c,p,bytes,size);
    if(bytes)heap->unlock(native);c->ops.global_unlock(c->opaque,*guest);return ok;
}
int w16ui_print_export(struct w16ui *c,uint32_t guest,struct w16ui_scope *scope,uintptr_t *out) {
    struct print_state state={.base={.previous=c->dialog,.guest=guest,.sync=sync}};
    struct w16_printdlg *g=&state.guest;struct print_dialog *n=&state.native;
    if(!w16ui_read(c,guest,g,sizeof(*g)))return 0;
    if(g->size!=sizeof(*g))return w16ui_fail(c,87,"win16-printdlg-size");
    struct heap heap={0};
#define RESOLVE(field,name) heap.field=(void *)c->ops.resolve(c->opaque,"kernel32.dll",name);if(!heap.field)return w16ui_fail(c,127,"win16-print-native-heap")
    RESOLVE(allocate,"GlobalAlloc");RESOLVE(lock,"GlobalLock");RESOLVE(unlock,"GlobalUnlock");RESOLVE(release,"GlobalFree");RESOLVE(size,"GlobalSize");
#undef RESOLVE
    uintptr_t owner,instance;
    if(!w16ui_handle32(c,W16UI_WINDOW,g->owner,&owner) || !w16ui_handle32(c,W16UI_INSTANCE,g->instance,&instance))return 0;
    n->size=sizeof(*n);n->owner=(HWND)owner;n->instance=(HINSTANCE)instance;n->flags=g->flags;
    n->from_page=g->from_page;n->to_page=g->to_page;n->minimum_page=g->minimum_page;n->maximum_page=g->maximum_page;
    n->copies=g->copies;n->custom_data=(int32_t)g->custom_data;
    int ok=from16(c,&heap,g->devmode,&n->devmode) && from16(c,&heap,g->devnames,&n->devnames);
    if(ok && (g->flags&0x1000))ok=w16ui_callback32_as(c,g->print_hook,g->instance,W16UI_PROC_DIALOG,&n->print_hook);
    if(ok && (g->flags&0x2000))ok=w16ui_callback32_as(c,g->setup_hook,g->instance,W16UI_PROC_DIALOG,&n->setup_hook);
    if(ok && (g->flags&0x14000)) {
        uintptr_t h;ok=w16ui_template_handle(c,scope,(g->flags&0x10000)?g->print_template:g->instance,g->print_name,(g->flags&0x10000)!=0,&h);
        if(ok){n->print_template=(HANDLE)h;n->flags=(n->flags&~0x4000u)|0x10000;}
    }
    if(ok && (g->flags&0x28000)) {
        uintptr_t h;ok=w16ui_template_handle(c,scope,(g->flags&0x20000)?g->setup_template:g->instance,g->setup_name,(g->flags&0x20000)!=0,&h);
        if(ok){n->setup_template=(HANDLE)h;n->flags=(n->flags&~0x8000u)|0x20000;}
    }
    uintptr_t address=c->ops.resolve(c->opaque,"comdlg32.dll","PrintDlgA");
    uintptr_t delete_dc=c->ops.resolve(c->opaque,"gdi32.dll","DeleteDC");
    if(ok && !delete_dc)ok=w16ui_fail(c,127,"win16-print-native-delete-dc");
    if(ok && !address)ok=w16ui_fail(c,127,"win16-print-native-export");
    *out=0;
    uint16_t old_mode=g->devmode,old_names=g->devnames,new_mode=0,new_names=0,mapped_dc=0;
    if(ok) {
        typedef int (W32API *fn)(void *);
        struct w16ui_resource_scope leases[2];
        struct w16ui_resource_scope *previous=c->resource_scope;
        for(unsigned i=0;i<scope->native_global_count;i++) {
            leases[i]=(struct w16ui_resource_scope){c->resource_scope,scope->native_globals[i].bytes,scope->native_globals[i].size};
            c->resource_scope=&leases[i];
        }
        state.base.native=n;c->dialog=&state.base;*out=((fn)address)(n);c->dialog=state.base.previous;c->resource_scope=previous;
        if(c->dying)ok=0;
        if(ok && *out) {
            ok=to16(c,&heap,n->devmode,&new_mode) && to16(c,&heap,n->devnames,&new_names) &&
                w16ui_handle16(c,W16UI_DC,(uintptr_t)n->dc,&mapped_dc);
            if(ok){g->devmode=new_mode;g->devnames=new_names;g->dc=mapped_dc;ok=sync(c,&state.base,0);}
        }
    }
    if(c->ops.kernel) {
        uint32_t ignored,args[3]={0};
        uint16_t release[2]={ok && *out?old_mode:new_mode,ok && *out?old_names:new_names};
        for(unsigned i=0;i<2;i++)if(release[i] && (!i || release[i]!=release[0])) {
            args[0]=release[i];c->ops.kernel(c->opaque,17,args,&ignored);
        }
    }
    if(!ok && n->dc && delete_dc) {
        typedef int (W32API *fn)(uint32_t);((fn)delete_dc)((uint32_t)(uintptr_t)n->dc);
        if(mapped_dc && !c->dying)w16ui_forget(c,W16UI_DC,mapped_dc);
    }
    if(n->devmode)heap.release(n->devmode);if(n->devnames)heap.release(n->devnames);
    return ok;
}

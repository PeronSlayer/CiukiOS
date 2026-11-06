/* Retained FINDREPLACE buffers; lifetime ends after native window destruction
 * and unwinding of its owner callback. SPDX-License-Identifier: MIT */
#include "internal.h"
struct find_dialog {
    uint32_t size;HWND owner;HINSTANCE instance;uint32_t flags;
    char *find,*replace;uint16_t find_capacity,replace_capacity;
    LPARAM custom_data;uintptr_t hook;const char *template_name;
};
struct find_state {
    struct w16ui_dialog_state base;struct w16ui_scope scope;
    struct w16_findreplace guest;struct find_dialog native;
};
static int sync(struct w16ui *c,struct w16ui_dialog_state *base,int from_guest) {
    struct find_state *s=(void *)base;struct w16_findreplace *g=&s->guest;struct find_dialog *n=&s->native;
    if(from_guest) {
        struct w16_findreplace changed;
        if(!w16ui_read(c,base->guest,&changed,sizeof(changed)))return 0;
        n->flags=(changed.flags&~0x2200u)|(n->flags&0x2200);n->custom_data=(int32_t)changed.custom_data;
    } else {g->flags=(n->flags&~0x2200u)|(g->flags&0x2200);}
    uint32_t pointers[]={g->find,g->replace},sizes[]={g->find_capacity,g->replace_capacity};
    char *buffers[]={n->find,n->replace};
    for(unsigned i=0;i<2;i++)if(sizes[i] && !(from_guest?w16ui_read(c,pointers[i],buffers[i],sizes[i]):
        w16ui_write(c,pointers[i],buffers[i],sizes[i])))return 0;
    return from_guest || w16ui_write(c,base->guest,g,sizeof(*g));
}
int w16ui_modeless_collect(struct w16ui *c) {
    if(c->depth)return 1;
    uintptr_t address=c->ops.resolve(c->opaque,"user32.dll","IsWindow");
    if(!address)return w16ui_fail(c,127,"win16-modeless-iswindow-export");
    typedef int (W32API *fn)(HWND);
    struct w16ui_dialog_state **p=&c->retained_dialogs;
    while(*p) {
        struct w16ui_dialog_state *base=*p;
        if(((fn)address)((HWND)base->window)){p=&base->next_retained;continue;}
        *p=base->next_retained;
        struct find_state *s=(void *)base;w16ui_cancel(c,&s->scope);c->ops.release(c->opaque,s);
    }
    return 1;
}
int w16ui_modeless_stop(struct w16ui *c) {
    if(!c->retained_dialogs)return 1;
    uintptr_t address=c->ops.resolve(c->opaque,"user32.dll","DestroyWindow");
    if(!address)return w16ui_fail(c,127,"win16-modeless-destroy-export");
    typedef int (W32API *fn)(HWND);
    int ok=1;
    for(struct w16ui_dialog_state *p=c->retained_dialogs;p;p=p->next_retained)
        if(!((fn)address)((HWND)p->window))ok=0;
    return ok && w16ui_modeless_collect(c);
}
int w16ui_find_dialog(struct w16ui *c,unsigned ordinal,uint32_t guest,uintptr_t *out) {
    if(!c->ops.allocate || !c->ops.release)return w16ui_fail(c,50,"win16-modeless-allocator");
    unsigned count=0;for(struct w16ui_dialog_state *p=c->retained_dialogs;p;p=p->next_retained)count++;
    if(count==16)return w16ui_fail(c,8,"win16-modeless-dialog-limit");
    struct find_state *s=c->ops.allocate(c->opaque,sizeof(*s));if(!s)return w16ui_fail(c,8,"win16-modeless-allocation");
    *s=(struct find_state){.base={.previous=c->dialog,.guest=guest,.sync=sync}};
    struct w16_findreplace *g=&s->guest;struct find_dialog *n=&s->native;const struct w16ui_message empty={0};
    if(!w16ui_begin(c,&s->scope,&empty,0,0)){c->ops.release(c->opaque,s);return 0;}
    int ok=w16ui_read(c,guest,g,sizeof(*g));uintptr_t owner=0,instance=0;
    if(ok && g->size!=sizeof(*g))ok=w16ui_fail(c,87,"win16-findreplace-size");
    if(ok && (!g->owner || !g->find || !g->find_capacity || (ordinal==12 && (!g->replace || !g->replace_capacity))))
        ok=w16ui_fail(c,87,"win16-findreplace-buffers");
    if(ok)ok=w16ui_handle32(c,W16UI_WINDOW,g->owner,&owner) &&
        w16ui_handle32(c,W16UI_INSTANCE,(g->flags&0x2000)?0:g->instance,&instance);
    n->size=sizeof(*n);n->owner=(HWND)owner;n->instance=(HINSTANCE)instance;n->flags=g->flags;
    n->find_capacity=g->find_capacity;n->replace_capacity=g->replace_capacity;n->custom_data=(int32_t)g->custom_data;
    if(ok) {
        n->find=w16ui_scope_block(c,&s->scope,g->find_capacity);
        if(g->replace_capacity)n->replace=w16ui_scope_block(c,&s->scope,g->replace_capacity);
        ok=n->find && (!g->replace_capacity || n->replace) && sync(c,&s->base,1);
    }
    if(ok && (g->flags&0x2200)) {
        uintptr_t h;ok=w16ui_template_handle(c,&s->scope,g->instance,g->template_name,(g->flags&0x2000)!=0,&h);
        if(ok){n->instance=(HINSTANCE)h;n->flags=(n->flags&~0x200u)|0x2000;}
    }
    if(ok && (g->flags&0x100))ok=w16ui_callback32_as(c,g->hook,g->instance,W16UI_PROC_DIALOG,&n->hook);
    uintptr_t address=c->ops.resolve(c->opaque,"comdlg32.dll",ordinal==11?"FindTextA":"ReplaceTextA");
    if(ok && !address)ok=w16ui_fail(c,127,"win16-findreplace-native-export");
    HWND window=0;
    if(ok) {
        struct w16ui_resource_scope lease={.previous=c->resource_scope};
        if(s->scope.native_global_count){lease.bytes=s->scope.native_globals[0].bytes;lease.size=s->scope.native_globals[0].size;c->resource_scope=&lease;}
        s->base.native=n;c->dialog=&s->base;
        typedef HWND (W32API *fn)(void *);window=((fn)address)(n);
        c->dialog=s->base.previous;c->resource_scope=lease.previous;
        ok=!c->dying;
    }
    if(ok && window) {
        uint16_t h;
        ok=w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)window,&h);
        if(ok) {
            *out=h;s->base.window=(uintptr_t)window;s->base.next_retained=c->retained_dialogs;c->retained_dialogs=&s->base;
            /* The buffers survive; retained ownership is not call depth. */
            s->scope.active=2;c->depth--;return 1;
        }
    }
    if(window) {
        uintptr_t destroy=c->ops.resolve(c->opaque,"user32.dll","DestroyWindow");
        typedef int (W32API *fn)(HWND);
        if(!destroy || !((fn)destroy)(window)) {
            /* Retain a failed creation's buffers until teardown can remove
             * its native producer; never free under a live dialog. */
            s->base.window=(uintptr_t)window;s->base.next_retained=c->retained_dialogs;c->retained_dialogs=&s->base;
            s->scope.active=2;c->depth--;*out=0;return 0;
        }
    }
    *out=0;w16ui_cancel(c,&s->scope);c->ops.release(c->opaque,s);return ok;
}

/* DDE execute: retain an independent native HGLOBAL through its ACK.
 * Atom identities are the shared system atom table. No guest address is
 * passed to USER. Other data-bearing DDE protocols keep named refusals.
 * SPDX-License-Identifier: MIT */
#include "internal.h"
static uintptr_t function(struct w16ui *c,const char *module,const char *name) {
    uintptr_t f=c->ops.resolve?c->ops.resolve(c->opaque,module,name):0;
    if(!f)w16ui_fail(c,127,"win16-dde-native-export");return f;
}
static void free_block(struct w16ui *c,uintptr_t block) {
    uintptr_t f=function(c,"kernel32.dll","GlobalFree");
    if(f){typedef HANDLE(W32API *fn)(HANDLE);((fn)f)((HANDLE)block);}
}
int w16ui_dde32(struct w16ui *c,const struct w16ui_message *m,struct w16ui_call *out) {
    uintptr_t sender;if(!w16ui_handle32(c,W16UI_WINDOW,m->wparam,&sender))return 0;
    out->wparam=sender;
    if(m->message==0x3e0 || m->message==0x3e1 || m->message==0x3e3 || m->message==0x3e6)return 1;
    if(m->message==0x3e4) {
        unsigned slot;for(slot=0;slot<64;slot++)if(c->dde_execute[slot].live && c->dde_execute[slot].guest==(uint16_t)(m->lparam>>16))break;
        if(slot==64)return 1; /* INITIATE ACK contains two atoms. */
        uintptr_t f=function(c,"user32.dll","PackDDElParam");if(!f)return 0;
        typedef intptr_t(W32API *fn)(unsigned,uintptr_t,uintptr_t);
        out->lparam=((fn)f)(0x3e4,m->lparam&65535,c->dde_execute[slot].native);return out->lparam!=0;
    }
    if(m->message!=0x3e8)return w16ui_fail(c,50,"win16-dde-data-protocol-unimplemented");
    uint16_t guest=m->lparam>>16;
    for(unsigned i=0;i<64;i++)if(c->dde_execute[i].live && c->dde_execute[i].guest==guest) {
        out->lparam=(intptr_t)c->dde_execute[i].native;return 1;
    }
    unsigned slot;for(slot=0;slot<64;slot++)if(!c->dde_execute[slot].live)break;
    if(slot==64 || !c->ops.global_lock || !c->ops.global_unlock)return w16ui_fail(c,8,"win16-dde-execute-ledger");
    uint32_t pointer,bytes;if(!c->ops.global_lock(c->opaque,guest,&pointer,&bytes))return 0;
    typedef HANDLE(W32API *alloc_fn)(unsigned,uint32_t);typedef void *(W32API *lock_fn)(HANDLE);typedef int(W32API *unlock_fn)(HANDLE);
    uintptr_t a=function(c,"kernel32.dll","GlobalAlloc"),l=function(c,"kernel32.dll","GlobalLock"),u=function(c,"kernel32.dll","GlobalUnlock");
    HANDLE h=0;int ok=0;
    if(a && l && u && bytes && bytes<=65536){h=((alloc_fn)a)(0x42,bytes);void *data=h?((lock_fn)l)(h):0;
        if(data){ok=w16ui_read(c,pointer,data,bytes) && ((char *)data)[bytes-1]==0;((unlock_fn)u)(h);}}
    c->ops.global_unlock(c->opaque,guest);
    if(!ok){if(h)free_block(c,(uintptr_t)h);return w16ui_fail(c,487,"win16-dde-execute-block");}
    c->dde_execute[slot].sender=out->wparam;c->dde_execute[slot].peer=(uintptr_t)out->hwnd;
    c->dde_execute[slot].live=1;c->dde_execute[slot].guest=guest;c->dde_execute[slot].native=(uintptr_t)h;
    out->lparam=(intptr_t)h;return 1;
}
int w16ui_dde16(struct w16ui *c,const struct w16ui_call *a,struct w16ui_message *m) {
    if(!w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)a->hwnd,&m->hwnd) ||
       !w16ui_handle16(c,W16UI_WINDOW,a->wparam,&m->wparam))return 0;
    m->message=(uint16_t)a->message;m->lparam=(uint32_t)a->lparam;
    if(a->message==0x3e0 || a->message==0x3e1 || a->message==0x3e3 || a->message==0x3e6)return 1;
    if(a->message!=0x3e4)return w16ui_fail(c,50,"win16-dde-data-protocol-unimplemented");
    uintptr_t lo,hi,f=function(c,"user32.dll","UnpackDDElParam");if(!f)return 0;
    typedef int(W32API *fn)(unsigned,intptr_t,uintptr_t *,uintptr_t *);
    if(!((fn)f)(0x3e4,a->lparam,&lo,&hi))return 0;
    for(unsigned i=0;i<64;i++)if(c->dde_execute[i].live && c->dde_execute[i].native==hi &&
        c->dde_execute[i].sender==(uintptr_t)a->hwnd && c->dde_execute[i].peer==a->wparam) {
        m->lparam=(lo&65535)|((uint32_t)c->dde_execute[i].guest<<16);return 1;
    }
    m->lparam=(lo&65535)|((uint32_t)(hi&65535)<<16);return hi<=65535;
}
void w16ui_dde_finish(struct w16ui *c,const struct w16ui_call *a) {
    if(a->message!=0x3e4)return;
    uintptr_t lo=0,hi=0,f=function(c,"user32.dll","UnpackDDElParam");
    typedef int(W32API *fn)(unsigned,intptr_t,uintptr_t *,uintptr_t *);
    if(f && ((fn)f)(0x3e4,a->lparam,&lo,&hi))for(unsigned i=0;i<64;i++)if(c->dde_execute[i].live && c->dde_execute[i].native==hi &&
        c->dde_execute[i].sender==(uintptr_t)a->hwnd && c->dde_execute[i].peer==a->wparam) {
        free_block(c,hi);c->dde_execute[i].live=0;break;
    }
    f=function(c,"user32.dll","FreeDDElParam");if(f){typedef int(W32API *free_fn)(unsigned,intptr_t);((free_fn)f)(0x3e4,a->lparam);}
}
void w16ui_dde_shutdown(struct w16ui *c) {
    for(unsigned i=0;i<64;i++)if(c->dde_execute[i].live){free_block(c,c->dde_execute[i].native);c->dde_execute[i].live=0;}
}

void w16ui_dde_dequeue(struct w16ui *c,const struct w16ui_call *a) {
    if(a->message!=0x3e4)return;
    uintptr_t f=function(c,"user32.dll","FreeDDElParam");
    if(f){typedef int(W32API *fn)(unsigned,intptr_t);((fn)f)(0x3e4,a->lparam);}
}

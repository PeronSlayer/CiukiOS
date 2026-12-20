/* fx-inst-win16: the 16-bit exports that Windows 3.1 installer engines
 * import (InstallShield 3 _INST16/_SETUP.LIB, the Microsoft Setup Toolkit
 * MS*STF.DLL and _MSTEST, Wise 16-bit, 16-bit self-extractors;
 * docs/validation/fx-inst-win16.md), each ported from Wine 10.0's 16-bit
 * modules (https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0):
 *   - DDEML: dlls/ddeml.dll16/ddeml.c, the whole module (26 exports), as
 *     thin wrappers of the native DDEML with 16-bit records converted;
 *   - USER: dlls/user.exe16/user.c, window.c, dialog.c, comm.c, and hook.c (the Windows 3.x hooks:
 *     SetWindowsHook[Ex], UnhookWindowsHook[Ex], CallNextHookEx, DefHookProc, CallMsgFilter);
 *   - GDI: dlls/gdi.exe16/gdi.c.
 * Records are widened/narrowed the way Wine does it; no raw segmented
 * pointer reaches the native side and every guest copy is bounded by its
 * segment. A native export the image lacks fails by name.
 * Deviation, recorded in the validation document: Wine pushes the DDEML
 * callback's uType and uFmt as DWORDs (32 bytes); the Windows 3.1 DDEML.H
 * (Open Watcom 1.9 h/win/ddeml.h: FNCALLBACK(UINT, UINT, HCONV, HSZ, HSZ,
 * HDDEDATA, DWORD, DWORD)) declares them as 16-bit UINTs, so 28 bytes are
 * pushed here, which a Pascal callee compiled from that header pops.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "gdi_types.h"

#define NATIVE(dll,symbol,ret,params) \
    uintptr_t address=c->ops.resolve(c->opaque,dll,symbol); \
    if(!address)return w16ui_fail(c,127,"win16-native-export-missing"); \
    typedef ret (W32API *function) params; function call=(function)address

static void w16ui_zero_bytes(void *p,uint32_t n){uint8_t *b=p;while(n--)*b++=0;}
static void w16ui_copy_bytes(void *d,const void *p,uint32_t n){uint8_t *b=d;const uint8_t *q=p;while(n--)*b++=*q++;}
static int bounded(struct w16ui *c,uint32_t p,uint32_t n) {
    if(!p || n>65536u-(p&65535u))return w16ui_fail(c,487,"win16-inst16-span");
    return 1;
}

/* ---------------------------------------------------------------- DDEML */
/* Wine ddeml.c keeps one thunk per DDEML instance (MAX_THUNKS 32) that
 * carries the 16-bit callback; here each slot is its own native function. */
#define DDE_SLOTS 16u
static struct {struct w16ui *ui;uint32_t procedure;uint32_t instance;uint8_t used;} dde_slots[DDE_SLOTS];
struct conv_context16 {uint16_t cb,flags,country;int16_t code_page;uint32_t language,security;};
struct conv_context32 {uint32_t cb,flags,country;int32_t code_page;uint32_t language,security;uint32_t qos[3];};
static uintptr_t dde_invoke(unsigned slot,unsigned type,unsigned format,uintptr_t conv,uintptr_t hsz1,uintptr_t hsz2,
                            uintptr_t data,uintptr_t data1,uintptr_t data2) {
    struct w16ui *c=dde_slots[slot].ui;
    if(!dde_slots[slot].used || !c || c->dying || !c->ops.invoke_words)return 0;
    uint32_t d1=(uint32_t)data1,far=0,result=0;
    /* XTYP_CONNECT (0x1062) / XTYP_WILDCONNECT (0x20E2): CONVCONTEXT16. */
    if((type==0x1062u || type==0x20e2u) && data1) {
        const struct conv_context32 *n=(const void *)data1;
        struct conv_context16 g={sizeof(g),(uint16_t)n->flags,(uint16_t)n->country,(int16_t)n->code_page,n->language,n->security};
        if(!c->ops.temporary || !c->ops.temporary(c->opaque,sizeof(g),&far) || !w16ui_write(c,far,&g,sizeof(g)))return 0;
        d1=far;
    }
    uint16_t words[14]={(uint16_t)type,(uint16_t)format,(uint16_t)(conv>>16),(uint16_t)conv,(uint16_t)(hsz1>>16),(uint16_t)hsz1,
                        (uint16_t)(hsz2>>16),(uint16_t)hsz2,(uint16_t)(data>>16),(uint16_t)data,(uint16_t)(d1>>16),(uint16_t)d1,
                        (uint16_t)((uint32_t)data2>>16),(uint16_t)data2};
    int ok=c->ops.invoke_words(c->opaque,dde_slots[slot].procedure,0,words,14,1,&result);
    if(far && c->ops.free_temporary)c->ops.free_temporary(c->opaque,far);
    return ok?result:0;
}
#define DDE_SLOT(n) static uintptr_t W32API dde_callback##n(unsigned t,unsigned f,uintptr_t v,uintptr_t a,uintptr_t b, \
    uintptr_t d,uintptr_t x,uintptr_t y){return dde_invoke(n,t,f,v,a,b,d,x,y);}
DDE_SLOT(0) DDE_SLOT(1) DDE_SLOT(2) DDE_SLOT(3) DDE_SLOT(4) DDE_SLOT(5) DDE_SLOT(6) DDE_SLOT(7)
DDE_SLOT(8) DDE_SLOT(9) DDE_SLOT(10) DDE_SLOT(11) DDE_SLOT(12) DDE_SLOT(13) DDE_SLOT(14) DDE_SLOT(15)
typedef uintptr_t (W32API *dde_callback)(unsigned,unsigned,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
static const dde_callback dde_callbacks[DDE_SLOTS]={dde_callback0,dde_callback1,dde_callback2,dde_callback3,dde_callback4,
    dde_callback5,dde_callback6,dde_callback7,dde_callback8,dde_callback9,dde_callback10,dde_callback11,dde_callback12,
    dde_callback13,dde_callback14,dde_callback15};
static void context32(const struct conv_context16 *g,struct conv_context32 *n) {
    w16ui_zero_bytes(n,sizeof(*n));
    n->cb=sizeof(*n);n->flags=g->flags;n->country=g->country;n->code_page=g->code_page;n->language=g->language;n->security=g->security;
}
/* Guest bytes of a DDE data argument (DdeClientTransaction with
 * cbData != -1, DdeCreateDataHandle, DdeAddData). */
static void *dde_bytes(struct w16ui *c,struct w16ui_scope *s,uint32_t p,uint32_t n) {
    if(!p)return 0;
    if(!bounded(c,p,n))return 0;
    void *bytes=w16ui_scope_block(c,s,n?n:1);
    if(bytes && n && !w16ui_read(c,p,bytes,n))return 0;
    return bytes;
}
/* DdeAccessData16 (Wine: MapLS of the native pointer). The native block
 * is copied into a guest global block, which DdeUnaccessData16 copies
 * back before the native unaccess, so the guest never sees host memory. */
#define DDE_ACCESS 16u
static struct {struct w16ui *ui;uint32_t data,far,bytes;void *native;uint8_t used;} dde_access[DDE_ACCESS];
static int ddeml(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    switch(e->ordinal) {
    case 2: { /* DdeInitialize(LPDWORD pidInst, PFNCALLBACK16, DWORD afCmd, DWORD ulRes) */
        uint32_t id;if(!w16ui_read(c,a[0],&id,4))return 0;
        unsigned slot=DDE_SLOTS;
        for(unsigned n=0;n<DDE_SLOTS;n++)if(dde_slots[n].used && dde_slots[n].ui==c && dde_slots[n].instance==id && id){slot=n;break;}
        if(slot==DDE_SLOTS)for(unsigned n=0;n<DDE_SLOTS;n++)if(!dde_slots[n].used){slot=n;break;}
        if(slot==DDE_SLOTS){*out=0x400fu;return 1;}                 /* DMLERR_SYS_ERROR */
        w16ui_inst16_shutdown_hook=w16ui_inst16_shutdown;
        int fresh=!dde_slots[slot].used;
        dde_slots[slot].ui=c;dde_slots[slot].procedure=a[1];dde_slots[slot].used=1;
        NATIVE("user32.dll","DdeInitializeA",unsigned,(uint32_t *,dde_callback,uint32_t,uint32_t));
        unsigned r=call(&id,dde_callbacks[slot],a[2],a[3]);
        if(!r){dde_slots[slot].instance=id;if(!w16ui_write(c,a[0],&id,4))return 0;}
        else if(fresh)dde_slots[slot].used=0;
        *out=(uint16_t)r;return 1;
    }
    case 3: { /* DdeUninitialize */
        NATIVE("user32.dll","DdeUninitialize",int,(uint32_t));
        if(!call(a[0])){*out=0;return 1;}
        for(unsigned n=0;n<DDE_SLOTS;n++)if(dde_slots[n].used && dde_slots[n].ui==c && dde_slots[n].instance==a[0])dde_slots[n].used=0;
        *out=1;return 1;
    }
    case 4: case 7: { /* DdeConnectList / DdeConnect with CONVCONTEXT16 */
        uint32_t context=e->ordinal==4?a[4]:a[3];struct conv_context16 g;struct conv_context32 n,*pc=0;
        if(context){if(!w16ui_read(c,context,&g,sizeof(g)))return 0;context32(&g,&n);pc=&n;}
        if(e->ordinal==4) {
            NATIVE("user32.dll","DdeConnectList",uintptr_t,(uint32_t,uintptr_t,uintptr_t,uintptr_t,struct conv_context32 *));
            *out=(uint32_t)call(a[0],a[1],a[2],a[3],pc);
        } else {
            NATIVE("user32.dll","DdeConnect",uintptr_t,(uint32_t,uintptr_t,uintptr_t,struct conv_context32 *));
            *out=(uint32_t)call(a[0],a[1],a[2],pc);
        }
        return 1;
    }
    case 5: {NATIVE("user32.dll","DdeQueryNextServer",uintptr_t,(uintptr_t,uintptr_t));*out=(uint32_t)call(a[0],a[1]);return 1;}
    case 6: {NATIVE("user32.dll","DdeDisconnectList",int,(uintptr_t));*out=call(a[0])!=0;return 1;}
    case 8: {NATIVE("user32.dll","DdeDisconnect",int,(uintptr_t));*out=call(a[0])!=0;return 1;}
    case 9: { /* DdeQueryConvInfo: CONVINFO -> CONVINFO16 (cb bytes of it) */
        struct {uint32_t cb;uintptr_t user,partner,service_partner,service_request,topic,item;uint32_t format,type,status,state,error;
                uintptr_t list;struct conv_context32 context;uintptr_t window,window_partner;} n;
        w16ui_zero_bytes(&n,sizeof(n));n.cb=sizeof(n);n.context.cb=sizeof(n.context);
        uint32_t cb;if(!w16ui_read(c,a[2],&cb,4))return 0;
        NATIVE("user32.dll","DdeQueryConvInfo",unsigned,(uintptr_t,uint32_t,void *));
        if(!call(a[0],a[1],&n)){*out=0;return 1;}
        uint8_t g[58];uint32_t v;
        w16ui_zero_bytes(g,sizeof(g));
        v=cb;w16ui_copy_bytes(g,&v,4);
        uintptr_t longs[6]={n.user,n.partner,n.service_partner,n.service_request,n.topic,n.item};
        for(unsigned k=0;k<6;k++){v=(uint32_t)longs[k];w16ui_copy_bytes(g+4+k*4,&v,4);}
        uint16_t words[5]={(uint16_t)n.format,(uint16_t)n.type,(uint16_t)n.status,(uint16_t)n.state,(uint16_t)n.error};
        w16ui_copy_bytes(g+28,words,10);v=(uint32_t)n.list;w16ui_copy_bytes(g+38,&v,4);
        struct conv_context16 x={sizeof(x),(uint16_t)n.context.flags,(uint16_t)n.context.country,(int16_t)n.context.code_page,
                                 n.context.language,n.context.security};
        w16ui_copy_bytes(g+42,&x,sizeof(x));
        if(cb>sizeof(g))cb=sizeof(g);
        if(cb && !w16ui_write(c,a[2],g,cb))return 0;
        *out=(uint16_t)cb;return 1;
    }
    case 10: {NATIVE("user32.dll","DdeSetUserHandle",int,(uintptr_t,uint32_t,uintptr_t));*out=call(a[0],a[1],a[2])!=0;return 1;}
    case 11: { /* DdeClientTransaction: pData linear unless cbData == -1 (a data handle). */
        void *data=(void *)(uintptr_t)a[0];
        if(a[1]!=0xffffffffu){data=a[0]?dde_bytes(c,s,a[0],a[1]):0;if(a[0] && !data)return 0;}
        uint32_t result=0;
        NATIVE("user32.dll","DdeClientTransaction",uintptr_t,(void *,uint32_t,uintptr_t,uintptr_t,unsigned,unsigned,uint32_t,uint32_t *));
        *out=(uint32_t)call(data,a[1],a[2],a[3],(uint16_t)a[4],(uint16_t)a[5],a[6],a[7]?&result:0);
        if(a[7] && !w16ui_write(c,a[7],&result,4))return 0;
        return 1;
    }
    case 12: {NATIVE("user32.dll","DdeAbandonTransaction",int,(uint32_t,uintptr_t,uint32_t));*out=call(a[0],a[1],a[2])!=0;return 1;}
    case 13: {NATIVE("user32.dll","DdePostAdvise",int,(uint32_t,uintptr_t,uintptr_t));*out=call(a[0],a[1],a[2])!=0;return 1;}
    case 14: { /* DdeCreateDataHandle(idInst, pSrc, cb, cbOff, hszItem, wFmt, afCmd) */
        void *data=a[1]?dde_bytes(c,s,a[1],a[2]):0;if(a[1] && !data)return 0;
        NATIVE("user32.dll","DdeCreateDataHandle",uintptr_t,(uint32_t,const void *,uint32_t,uint32_t,uintptr_t,unsigned,unsigned));
        *out=(uint32_t)call(a[0],data,a[2],a[3],a[4],(uint16_t)a[5],(uint16_t)a[6]);return 1;
    }
    case 15: {
        void *data=a[1]?dde_bytes(c,s,a[1],a[2]):0;if(a[1] && !data)return 0;
        NATIVE("user32.dll","DdeAddData",uintptr_t,(uintptr_t,const void *,uint32_t,uint32_t));
        *out=(uint32_t)call(a[0],data,a[2],a[3]);return 1;
    }
    case 16: { /* DdeGetData(hData, pDst, cbMax, cbOff); pDst NULL gives the size */
        void *data=0;
        if(a[1]){if(!bounded(c,a[1],a[2]))return 0;data=w16ui_scope_block(c,s,a[2]?a[2]:1);if(!data)return 0;}
        NATIVE("user32.dll","DdeGetData",uint32_t,(uintptr_t,void *,uint32_t,uint32_t));
        uint32_t n=call(a[0],data,a[1]?a[2]:0,a[3]);
        if(a[1] && n){if(n>a[2])n=a[2];if(!w16ui_write(c,a[1],data,n))return 0;}
        *out=n;return 1;
    }
    case 17: { /* DdeAccessData(hData, LPDWORD pcbDataSize) */
        uint32_t size=0;
        NATIVE("user32.dll","DdeAccessData",void *,(uintptr_t,uint32_t *));
        void *native=call(a[0],&size);
        if(!native){*out=0;return 1;}
        if(a[1] && !w16ui_write(c,a[1],&size,4))return 0;
        unsigned slot=DDE_ACCESS;for(unsigned n=0;n<DDE_ACCESS;n++)if(!dde_access[n].used){slot=n;break;}
        uint32_t far=0;
        if(slot==DDE_ACCESS || size>65536u || !c->ops.temporary || !c->ops.temporary(c->opaque,size?size:1,&far) ||
           (size && !w16ui_write(c,far,native,size)))return w16ui_fail(c,8,"win16-dde-access-copy");
        dde_access[slot].ui=c;dde_access[slot].data=a[0];dde_access[slot].far=far;dde_access[slot].bytes=size;
        dde_access[slot].native=native;dde_access[slot].used=1;*out=far;return 1;
    }
    case 18: {
        for(unsigned n=0;n<DDE_ACCESS;n++)if(dde_access[n].used && dde_access[n].ui==c && dde_access[n].data==a[0]) {
            if(dde_access[n].bytes && !w16ui_read(c,dde_access[n].far,dde_access[n].native,dde_access[n].bytes))return 0;
            if(c->ops.free_temporary)c->ops.free_temporary(c->opaque,dde_access[n].far);
            dde_access[n].used=0;break;
        }
        NATIVE("user32.dll","DdeUnaccessData",int,(uintptr_t));*out=call(a[0])!=0;return 1;
    }
    case 19: {NATIVE("user32.dll","DdeFreeDataHandle",int,(uintptr_t));*out=call(a[0])!=0;return 1;}
    case 20: {NATIVE("user32.dll","DdeGetLastError",unsigned,(uint32_t));*out=(uint16_t)call(a[0]);return 1;}
    case 21: { /* DdeCreateStringHandle: code page 0 is CP_WINANSI (1004) */
        const char *text=w16ui_scope_string(c,s,a[1],0);if(!text)return 0;
        NATIVE("user32.dll","DdeCreateStringHandleA",uintptr_t,(uint32_t,const char *,int));
        *out=(uint32_t)call(a[0],text,(int16_t)a[2]?(int16_t)a[2]:1004);return 1;
    }
    case 22: {NATIVE("user32.dll","DdeFreeStringHandle",int,(uint32_t,uintptr_t));*out=call(a[0],a[1])!=0;return 1;}
    case 23: { /* DdeQueryString(idInst, hsz, lpsz, cchMax, codepage) */
        char *text=0;uint32_t max=a[3];
        if(a[2]){if(max>65536u-(a[2]&65535u))max=65536u-(a[2]&65535u);text=w16ui_scope_block(c,s,max?max:1);if(!text)return 0;}
        NATIVE("user32.dll","DdeQueryStringA",uint32_t,(uint32_t,uintptr_t,char *,uint32_t,int));
        uint32_t n=call(a[0],a[1],text,a[2]?max:0,(int16_t)a[4]?(int16_t)a[4]:1004);
        if(a[2] && max){uint32_t bytes=n+1<=max?n+1:max;if(!w16ui_write(c,a[2],text,bytes))return 0;}
        *out=n;return 1;
    }
    case 24: {NATIVE("user32.dll","DdeKeepStringHandle",int,(uint32_t,uintptr_t));*out=call(a[0],a[1])!=0;return 1;}
    case 26: {NATIVE("user32.dll","DdeEnableCallback",int,(uint32_t,uintptr_t,unsigned));*out=call(a[0],a[1],(uint16_t)a[2])!=0;return 1;}
    case 27: {NATIVE("user32.dll","DdeNameService",uintptr_t,(uint32_t,uintptr_t,uintptr_t,unsigned));*out=(uint32_t)call(a[0],a[1],a[2],(uint16_t)a[3]);return 1;}
    case 36: {NATIVE("user32.dll","DdeCmpStringHandles",int,(uintptr_t,uintptr_t));*out=(uint16_t)(int16_t)call(a[0],a[1]);return 1;}
    case 37: {NATIVE("user32.dll","DdeReconnect",uintptr_t,(uintptr_t));*out=(uint32_t)call(a[0]);return 1;}
    }
    return w16ui_fail(c,50,"win16-special-export-unimplemented");
}
static void hook16_shutdown(struct w16ui *);
/* A bridge that dies drops its DDEML callbacks, accessed blocks and hooks. */
void w16ui_inst16_shutdown(struct w16ui *c) {
    for(unsigned n=0;n<DDE_SLOTS;n++)if(dde_slots[n].ui==c)dde_slots[n].used=0;
    for(unsigned n=0;n<DDE_ACCESS;n++)if(dde_access[n].ui==c)dde_access[n].used=0;
    hook16_shutdown(c);
}


/* ----------------------------------------------------------------- hooks */
/* Windows 3.x hooks (Wine 10.0 dlls/user.exe16/hook.c, whole file): at most
 * one hook per type and task (Wine's "Multiple hooks for the same task not
 * supported yet" refusal), installed as a thread hook of the task's native
 * thread; the native procedure of its type converts the arguments to the
 * Win16 records, calls the Win16 procedure (call_hook_16: code, wParam and
 * lParam as Pascal words, LOWORD of the result except for
 * WH_JOURNALPLAYBACK) and converts changes back. CallNextHookEx16 converts
 * the other way for the hook type that is running. Types Wine refuses
 * (journal, sysmsgfilter, hardware, debug) fail the same way. Deviations:
 * WH_CALLWNDPROC reaches the Win16 procedure for the scalar messages of the
 * bridge's own packing (Wine routes every message through its window
 * procedure thunks); the owner instance of SetWindowsHook's far pointer
 * (FarGetOwner) is not read, the prolog-patched export loads its own DS. */
#define H16_FIRST (-1)
#define H16_TYPES 12
#define H16_TASKS 8
struct hook16_task {
    struct w16ui *ui;uint32_t tid;int active;uint8_t used;
    uintptr_t native[H16_TYPES];uint32_t procedure[H16_TYPES];uint16_t instance[H16_TYPES];
};
static struct hook16_task hook16_tasks[H16_TASKS];
static uint32_t (W32API *hook16_tid)(void);
static struct hook16_task *hook16_task_for(uint32_t tid,int create) {
    struct hook16_task *free_slot=0;
    for(unsigned n=0;n<H16_TASKS;n++) {
        if(hook16_tasks[n].used && hook16_tasks[n].tid==tid)return &hook16_tasks[n];
        if(!hook16_tasks[n].used && !free_slot)free_slot=&hook16_tasks[n];
    }
    if(!create || !free_slot)return 0;
    w16ui_zero_bytes(free_slot,sizeof(*free_slot));free_slot->used=1;free_slot->tid=tid;return free_slot;
}
static unsigned hook16_strlen(const char *p){unsigned n=0;while(p[n])n++;return n;}
static uint16_t hook16_handle16(struct w16ui *c,unsigned kind,uintptr_t native) {
    uint16_t guest=0;
    if(!native || !w16ui_handle16(c,kind,native,&guest))return 0;
    return guest;
}
static uintptr_t hook16_handle32(struct w16ui *c,unsigned kind,uint16_t guest) {
    uintptr_t native=0;
    if(!guest || !w16ui_handle32(c,kind,guest,&native))return 0;
    return native;
}
struct msg16 {uint16_t hwnd,message,wparam;uint32_t lparam,time;int16_t x,y;} __attribute__((packed));
struct cwp16 {uint32_t lparam;uint16_t wparam,message,hwnd;} __attribute__((packed));
struct mouse16 {int16_t x,y;uint16_t hwnd,hit;uint32_t extra;} __attribute__((packed));
struct createstruct16 {uint32_t params;uint16_t instance,menu,parent;int16_t cy,cx,y,x;uint32_t style,name,klass,exstyle;} __attribute__((packed));
struct cbt_create16 {uint32_t lpcs;uint16_t after;} __attribute__((packed));
struct hook_msg {HWND hwnd;unsigned message;uintptr_t wparam;intptr_t lparam;uint32_t time;POINT pt;};
static void msg_to16(struct w16ui *c,const struct hook_msg *m,struct msg16 *g) {
    g->hwnd=hook16_handle16(c,W16UI_WINDOW,(uintptr_t)m->hwnd);g->message=(uint16_t)m->message;g->wparam=(uint16_t)m->wparam;
    g->lparam=(uint32_t)m->lparam;g->time=m->time;g->x=(int16_t)m->pt.x;g->y=(int16_t)m->pt.y;
}
static void msg_to32(struct w16ui *c,const struct msg16 *g,struct hook_msg *m) {
    m->hwnd=(HWND)hook16_handle32(c,W16UI_WINDOW,g->hwnd);m->message=g->message;m->wparam=g->wparam;m->lparam=(int32_t)g->lparam;
    m->time=g->time;m->pt.x=g->x;m->pt.y=g->y;
}
/* call_hook_16: the Win16 procedure of hook ID with code, wParam, lParam. */
static intptr_t hook16_call(struct hook16_task *t,int id,int code,uint16_t wparam,uint32_t lparam) {
    struct w16ui *c=t->ui;unsigned index=(unsigned)(id-H16_FIRST);uint32_t result=0;
    if(!c || c->dying || !c->ops.invoke_words || !t->procedure[index])return 0;
    uint16_t words[4]={(uint16_t)code,wparam,(uint16_t)(lparam>>16),(uint16_t)lparam};
    int previous=t->active;t->active=id;
    int ok=c->ops.invoke_words(c->opaque,t->procedure[index],t->instance[index],words,4,1,&result);
    t->active=previous;
    if(!ok)return 0;
    return id==1?(intptr_t)(int32_t)result:(intptr_t)(uint16_t)result;      /* LOWORD except WH_JOURNALPLAYBACK */
}
/* The guest block a record is built in: one temporary, freed after the call. */
static int hook16_block(struct w16ui *c,uint32_t bytes,uint32_t *far) {
    return c->ops.temporary && c->ops.free_temporary && bytes<=65536u && c->ops.temporary(c->opaque,bytes,far);
}
static intptr_t hook16_native(int id,int code,uintptr_t wp,intptr_t lp) {
    if(!hook16_tid)return 0;
    struct hook16_task *t=hook16_task_for(hook16_tid(),0);
    if(!t || !t->ui)return 0;
    struct w16ui *c=t->ui;uint32_t far=0;intptr_t result=0;
    switch(id) {
    case -1:case 3: { /* WH_MSGFILTER, WH_GETMESSAGE: MSG16, copied back for GETMESSAGE */
        struct hook_msg *m=(void *)lp;struct msg16 g;
        if(!m || !hook16_block(c,sizeof(g),&far))return 0;
        msg_to16(c,m,&g);
        if(!w16ui_write(c,far,&g,sizeof(g))){c->ops.free_temporary(c->opaque,far);return 0;}
        result=hook16_call(t,id,code,(uint16_t)wp,far);
        if(id==3 && w16ui_read(c,far,&g,sizeof(g)))msg_to32(c,&g,m);
        c->ops.free_temporary(c->opaque,far);return result;
    }
    case 2: case 10: return hook16_call(t,id,code,(uint16_t)wp,(uint32_t)lp);
    case 4: { /* WH_CALLWNDPROC: CWPSTRUCT16, scalar messages only */
        struct {intptr_t lparam;uintptr_t wparam;unsigned message;HWND hwnd;} *w=(void *)lp;
        struct w16ui_call call={.hwnd=w?w->hwnd:0,.message=w?w->message:0,.wparam=w?w->wparam:0,.lparam=w?w->lparam:0};
        struct w16ui_message packed;
        /* fx-syscolor: WM_SETTINGCHANGE (WM_WININICHANGE, 1Ah) with its section string ("intl",
         * "WindowMetrics", ...): the string is copied after the CWPSTRUCT16 in the same temporary
         * block and lParam is its 16:16 address, as Wine 10.0 user.exe16 WINPROC_CallProc32ATo16
         * MapLS-es it for the 16-bit side; scalar messages as before. */
        const char *section=w && w->message==0x1a && w->lparam ? (const char *)w->lparam : 0;
        uint32_t length=0;
        while(section && length<4096 && section[length])length++;
        if(section && section[length])return 0;
        if(section)call.lparam=0;
        /* fx-pointprint c35: WM_HELP's HELPINFO likewise, as the 18-byte Win16 record (records.c w16ui_helpinfo16)
         * after the CWPSTRUCT16, the form the window procedure itself receives (callback.c). */
        uint8_t help[W16UI_HELPINFO16];
        int helpinfo=w && w->message==0x53 && w->lparam;
        if(helpinfo) {
            if(!w16ui_helpinfo16(c,(const HELPINFO *)w->lparam,help))return 0;
            call.lparam=0;length=sizeof(help)-1;
        }
        if(!w || !hook16_block(c,sizeof(struct cwp16)+(section || helpinfo?length+1:0),&far))return 0;
        if(w->message>0xffffu || !w16ui_pack16(c,&call,&packed)){c->ops.free_temporary(c->opaque,far);return 0;}
        if(section || helpinfo) {
            packed.lparam=far+sizeof(struct cwp16);
            if(!w16ui_write(c,packed.lparam,section?(const void *)section:help,length+1)){c->ops.free_temporary(c->opaque,far);return 0;}
        }
        struct cwp16 g={packed.lparam,packed.wparam,packed.message,packed.hwnd};
        if(!w16ui_write(c,far,&g,sizeof(g))){c->ops.free_temporary(c->opaque,far);return 0;}
        result=hook16_call(t,4,code,(uint16_t)wp,far);
        c->ops.free_temporary(c->opaque,far);return result;
    }
    case 7: { /* WH_MOUSE: MOUSEHOOKSTRUCT16 */
        struct {POINT pt;HWND hwnd;unsigned hit;uintptr_t extra;} *m=(void *)lp;struct mouse16 g;
        if(!m || !hook16_block(c,sizeof(g),&far))return 0;
        g=(struct mouse16){(int16_t)m->pt.x,(int16_t)m->pt.y,hook16_handle16(c,W16UI_WINDOW,(uintptr_t)m->hwnd),(uint16_t)m->hit,(uint32_t)m->extra};
        if(!w16ui_write(c,far,&g,sizeof(g))){c->ops.free_temporary(c->opaque,far);return 0;}
        result=hook16_call(t,7,code,(uint16_t)wp,far);
        c->ops.free_temporary(c->opaque,far);return result;
    }
    case 5: { /* WH_CBT */
        uint16_t w=(uint16_t)wp;uint32_t l=(uint32_t)lp;
        if(code==0 || code==1 || code==3 || code==4 || code==5 || code==9)w=hook16_handle16(c,W16UI_WINDOW,wp); /* wParam is a window */
        if(code==9)l=hook16_handle16(c,W16UI_WINDOW,(uintptr_t)lp);              /* the window losing focus */
        if(code==3) { /* HCBT_CREATEWND: CBT_CREATEWND16 {CREATESTRUCT16 *, hwndInsertAfter} */
            struct {const CREATESTRUCTA *cs;HWND after;} *cbt=(void *)lp;
            if(!cbt || !cbt->cs)return 0;
            const CREATESTRUCTA *cs=cbt->cs;
            unsigned name_bytes=((uintptr_t)cs->lpszName>>16)?hook16_strlen(cs->lpszName)+1u:0;
            unsigned class_bytes=((uintptr_t)cs->lpszClass>>16)?hook16_strlen(cs->lpszClass)+1u:0;
            uint32_t total=sizeof(struct cbt_create16)+sizeof(struct createstruct16)+name_bytes+class_bytes;
            if(name_bytes>256u || class_bytes>256u || !hook16_block(c,total,&far))return 0;
            uint32_t cs_at=far+sizeof(struct cbt_create16),name_at=cs_at+sizeof(struct createstruct16),class_at=name_at+name_bytes;
            struct createstruct16 g={(uint32_t)(uintptr_t)cs->lpCreateParams,hook16_handle16(c,W16UI_INSTANCE,(uintptr_t)cs->hInstance),
                hook16_handle16(c,W16UI_MENU,(uintptr_t)cs->hMenu),hook16_handle16(c,W16UI_WINDOW,(uintptr_t)cs->hwndParent),
                (int16_t)cs->cy,(int16_t)cs->cx,(int16_t)cs->y,(int16_t)cs->x,(uint32_t)cs->style,
                name_bytes?name_at:(uint32_t)(uintptr_t)cs->lpszName,class_bytes?class_at:(uint32_t)(uintptr_t)cs->lpszClass,cs->dwExStyle};
            struct cbt_create16 b={cs_at,hook16_handle16(c,W16UI_WINDOW,(uintptr_t)cbt->after)};
            if(!w16ui_write(c,far,&b,sizeof(b)) || !w16ui_write(c,cs_at,&g,sizeof(g)) ||
               (name_bytes && !w16ui_write(c,name_at,cs->lpszName,name_bytes)) ||
               (class_bytes && !w16ui_write(c,class_at,cs->lpszClass,class_bytes))){c->ops.free_temporary(c->opaque,far);return 0;}
            result=hook16_call(t,5,code,w,far);
            if(w16ui_read(c,far,&b,sizeof(b)))cbt->after=(HWND)hook16_handle32(c,W16UI_WINDOW,b.after);
            c->ops.free_temporary(c->opaque,far);return result;
        }
        if(code==5) { /* HCBT_ACTIVATE: CBTACTIVATESTRUCT16 {fMouse, hWndActive} */
            struct {int mouse;HWND active;} *a=(void *)lp;uint16_t g[2];
            if(!a || !hook16_block(c,sizeof(g),&far))return 0;
            g[0]=(uint16_t)a->mouse;g[1]=hook16_handle16(c,W16UI_WINDOW,(uintptr_t)a->active);
            if(!w16ui_write(c,far,g,sizeof(g))){c->ops.free_temporary(c->opaque,far);return 0;}
            result=hook16_call(t,5,code,w,far);c->ops.free_temporary(c->opaque,far);return result;
        }
        if(code==6) { /* HCBT_CLICKSKIPPED: MOUSEHOOKSTRUCT16 */
            struct {POINT pt;HWND hwnd;unsigned hit;uintptr_t extra;} *m=(void *)lp;struct mouse16 g;
            if(!m || !hook16_block(c,sizeof(g),&far))return 0;
            g=(struct mouse16){(int16_t)m->pt.x,(int16_t)m->pt.y,hook16_handle16(c,W16UI_WINDOW,(uintptr_t)m->hwnd),(uint16_t)m->hit,(uint32_t)m->extra};
            if(!w16ui_write(c,far,&g,sizeof(g))){c->ops.free_temporary(c->opaque,far);return 0;}
            result=hook16_call(t,5,code,w,far);c->ops.free_temporary(c->opaque,far);return result;
        }
        if(code==0) { /* HCBT_MOVESIZE: RECT16 */
            const RECT *r=(const RECT *)lp;struct w16_rect g;
            if(!r || !hook16_block(c,sizeof(g),&far))return 0;
            g.left=(int16_t)r->left;g.top=(int16_t)r->top;g.right=(int16_t)r->right;g.bottom=(int16_t)r->bottom;
            if(!w16ui_write(c,far,&g,sizeof(g))){c->ops.free_temporary(c->opaque,far);return 0;}
            result=hook16_call(t,5,code,w,far);c->ops.free_temporary(c->opaque,far);return result;
        }
        if(code==2 || code==1 || code==4 || code==7 || code==8 || code==9)return hook16_call(t,5,code,w,l);
        return 0;                          /* Wine's call_WH_CBT: other codes return 0 */
    }
    }
    return 0;
}
#define HOOK16_NATIVE(n,id) static intptr_t W32API hook16_native_##n(int code,uintptr_t wp,intptr_t lp){return hook16_native(id,code,wp,lp);}
HOOK16_NATIVE(0,-1) HOOK16_NATIVE(3,2) HOOK16_NATIVE(4,3) HOOK16_NATIVE(5,4) HOOK16_NATIVE(6,5)
HOOK16_NATIVE(8,7) HOOK16_NATIVE(11,10)
typedef intptr_t (W32API *hook16_proc)(int,uintptr_t,intptr_t);
static hook16_proc hook16_procs[H16_TYPES]={hook16_native_0,0,0,hook16_native_3,hook16_native_4,hook16_native_5,hook16_native_6,0,
                                              hook16_native_8,0,0,hook16_native_11};
static int hook16_set(struct w16ui *c,int id,uint32_t procedure,uint16_t instance,uintptr_t *out) {
    *out=0;
    if(id<H16_FIRST || id>10)return 1;
    unsigned index=(unsigned)(id-H16_FIRST);
    if(!hook16_procs[index] || !procedure)return 1;                  /* "hook type %d broken in Win16" */
    NATIVE("user32.dll","SetWindowsHookExA",uintptr_t,(int,hook16_proc,uintptr_t,uint32_t));
    uintptr_t tid_address=c->ops.resolve(c->opaque,"kernel32.dll","GetCurrentThreadId");
    if(!tid_address)return w16ui_fail(c,127,"win16-native-export-missing");
    hook16_tid=(uint32_t (W32API *)(void))tid_address;w16ui_inst16_shutdown_hook=w16ui_inst16_shutdown;
    uint32_t tid=hook16_tid();
    struct hook16_task *t=hook16_task_for(tid,1);
    if(!t || t->native[index])return 1;                              /* more than one hook of a type per task */
    uintptr_t hook=call(id,hook16_procs[index],0,tid);
    if(!hook)return 1;
    t->ui=c;t->native[index]=hook;t->procedure[index]=procedure;t->instance[index]=instance;
    *out=hook;return 1;
}
static void hook16_shutdown(struct w16ui *c) {
    for(unsigned n=0;n<H16_TASKS;n++)if(hook16_tasks[n].ui==c)hook16_tasks[n].used=0;
}
static void hook16_clear(struct hook16_task *t,unsigned index) {
    t->native[index]=0;t->procedure[index]=0;t->instance[index]=0;
}
static struct hook16_task *hook16_find(uint32_t tid,uintptr_t hook,unsigned *index) {
    struct hook16_task *t=hook16_task_for(tid,0);
    for(unsigned n=0;t && n<H16_TYPES;n++)if(t->native[n]==hook){*index=n;return t;}
    return 0;
}
static int hook16_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    (void)s;uint32_t tid=hook16_tid?hook16_tid():0;
    switch(e->ordinal) {
    case 121: return hook16_set(c,(int16_t)a[0],a[1],0,out);                                       /* SetWindowsHook16 */
    case 291: return hook16_set(c,(int16_t)a[0],a[1],(uint16_t)a[2],out);                          /* SetWindowsHookEx16 */
    case 234: { /* UnhookWindowsHook16: by type and procedure */
        int id=(int16_t)a[0];*out=0;
        if(id<H16_FIRST || id>10)return 1;
        struct hook16_task *t=hook16_task_for(tid,0);unsigned index=(unsigned)(id-H16_FIRST);
        if(!t || t->procedure[index]!=a[1])return 1;
        NATIVE("user32.dll","UnhookWindowsHookEx",int,(uintptr_t));
        if(!call(t->native[index]))return 1;
        hook16_clear(t,index);*out=1;return 1;
    }
    case 292: { /* UnhookWindowsHookEx16 */
        unsigned index;struct hook16_task *t=hook16_find(tid,a[0],&index);*out=0;
        if(!t)return 1;
        NATIVE("user32.dll","UnhookWindowsHookEx",int,(uintptr_t));
        hook16_clear(t,index);*out=call(a[0])!=0;return 1;
    }
    case 235: case 293: { /* DefHookProc16(code, wParam, lParam, HHOOK *), CallNextHookEx16(HHOOK, code, wParam, lParam) */
        uint32_t hook=0;int code;uint16_t wparam;uint32_t lparam;
        if(e->ordinal==235) {
            code=(int16_t)a[0];wparam=(uint16_t)a[1];lparam=a[2];
            if(!w16ui_read(c,a[3],&hook,4))return 0;
        } else {hook=a[0];code=(int16_t)a[1];wparam=(uint16_t)a[2];lparam=a[3];}
        struct hook16_task *t=hook16_task_for(tid,0);*out=0;
        if(!t)return 1;
        NATIVE("user32.dll","CallNextHookEx",intptr_t,(uintptr_t,int,uintptr_t,intptr_t));
        int id=t->active;uintptr_t w=wparam;intptr_t l=(intptr_t)lparam;
        if(id==-1 || id==3) { /* WH_MSGFILTER, WH_GETMESSAGE: MSG16 -> MSG, GETMESSAGE copies back */
            struct msg16 g;struct hook_msg m;
            if(!w16ui_read(c,lparam,&g,sizeof(g)))return 0;
            msg_to32(c,&g,&m);
            *out=(uint32_t)call(hook,code,w,(intptr_t)&m);
            if(id==3){msg_to16(c,&m,&g);if(!w16ui_write(c,lparam,&g,sizeof(g)))return 0;}
            return 1;
        }
        if(id==4) { /* WH_CALLWNDPROC: CWPSTRUCT16, scalar messages */
            struct cwp16 g;struct {intptr_t lparam;uintptr_t wparam;unsigned message;HWND hwnd;} w32;
            if(!w16ui_read(c,lparam,&g,sizeof(g)))return 0;
            w32.lparam=(int32_t)g.lparam;w32.wparam=g.wparam;w32.message=g.message;w32.hwnd=(HWND)hook16_handle32(c,W16UI_WINDOW,g.hwnd);
            *out=(uint32_t)call(hook,code,w,(intptr_t)&w32);return 1;
        }
        if(id==7) { /* WH_MOUSE */
            struct mouse16 g;struct {POINT pt;HWND hwnd;unsigned hit;uintptr_t extra;} m;
            if(!w16ui_read(c,lparam,&g,sizeof(g)))return 0;
            m.pt.x=g.x;m.pt.y=g.y;m.hit=(unsigned)(int)(int16_t)g.hit;m.extra=g.extra;m.hwnd=(HWND)hook16_handle32(c,W16UI_WINDOW,g.hwnd);
            *out=(uint32_t)call(hook,code,w,(intptr_t)&m);return 1;
        }
        if(id==5) { /* WH_CBT */
            if(code==3) {
                struct cbt_create16 b;struct createstruct16 g;
                if(!w16ui_read(c,lparam,&b,sizeof(b)) || !w16ui_read(c,b.lpcs,&g,sizeof(g)))return 0;
                const char *name=(g.name>>16)?w16ui_scope_string(c,s,g.name,0):(const char *)(uintptr_t)g.name;
                const char *klass=(g.klass>>16)?w16ui_scope_string(c,s,g.klass,0):(const char *)(uintptr_t)g.klass;
                if(((g.name>>16) && !name) || ((g.klass>>16) && !klass))return 0;
                CREATESTRUCTA cs={(void *)(uintptr_t)g.params,(HINSTANCE)hook16_handle32(c,W16UI_INSTANCE,g.instance),
                    (HMENU)hook16_handle32(c,W16UI_MENU,g.menu),(HWND)hook16_handle32(c,W16UI_WINDOW,g.parent),g.cy,g.cx,g.y,g.x,
                    (LONG)g.style,name,klass,g.exstyle};
                struct {CREATESTRUCTA *cs;HWND after;} cbt={&cs,(HWND)hook16_handle32(c,W16UI_WINDOW,b.after)};
                if(code==3 && wparam)w=hook16_handle32(c,W16UI_WINDOW,wparam);
                *out=(uint32_t)call(hook,code,w,(intptr_t)&cbt);
                b.after=hook16_handle16(c,W16UI_WINDOW,(uintptr_t)cbt.after);
                if(!w16ui_write(c,lparam,&b,sizeof(b)))return 0;
                return 1;
            }
            if(code==0 || code==1 || code==4 || code==5 || code==9)w=hook16_handle32(c,W16UI_WINDOW,wparam);
            if(code==5) {
                uint16_t g[2];struct {int mouse;HWND active;} a2;
                if(!w16ui_read(c,lparam,g,sizeof(g)))return 0;
                a2.mouse=g[0];a2.active=(HWND)hook16_handle32(c,W16UI_WINDOW,g[1]);
                *out=(uint32_t)call(hook,code,w,(intptr_t)&a2);return 1;
            }
            if(code==6) {
                struct mouse16 g;struct {POINT pt;HWND hwnd;unsigned hit;uintptr_t extra;} m;
                if(!w16ui_read(c,lparam,&g,sizeof(g)))return 0;
                m.pt.x=g.x;m.pt.y=g.y;m.hit=(unsigned)(int)(int16_t)g.hit;m.extra=g.extra;m.hwnd=(HWND)hook16_handle32(c,W16UI_WINDOW,g.hwnd);
                *out=(uint32_t)call(hook,code,w,(intptr_t)&m);return 1;
            }
            if(code==0) {
                struct w16_rect g;RECT r;
                if(!w16ui_read(c,lparam,&g,sizeof(g)))return 0;
                r.left=g.left;r.top=g.top;r.right=g.right;r.bottom=g.bottom;
                *out=(uint32_t)call(hook,code,w,(intptr_t)&r);return 1;
            }
            if(code==9)l=(intptr_t)hook16_handle32(c,W16UI_WINDOW,(uint16_t)lparam);
            *out=(uint32_t)call(hook,code,w,l);return 1;
        }
        /* WH_KEYBOARD, WH_SHELL and the types Wine does not translate pass their words. */
        *out=(uint32_t)call(hook,code,w,l);return 1;
    }
    case 123: { /* CallMsgFilter16(MSG16 *, code): CallMsgFilter32_16 without the high word of wParam */
        struct msg16 g;struct hook_msg m;
        if(!w16ui_read(c,a[0],&g,sizeof(g)))return 0;
        msg_to32(c,&g,&m);
        NATIVE("user32.dll","CallMsgFilterA",int,(struct hook_msg *,int));
        *out=call(&m,(int16_t)a[1])!=0;
        msg_to16(c,&m,&g);
        return w16ui_write(c,a[0],&g,sizeof(g));
    }
    }
    return w16ui_fail(c,50,"win16-hook-export-unimplemented");
}

/* ---------------------------------------------------------------- USER */
static int rect32(struct w16ui *c,uint32_t p,RECT *r) {
    struct w16_rect g;if(!w16ui_read(c,p,&g,sizeof(g)))return 0;
    r->left=g.left;r->top=g.top;r->right=g.right;r->bottom=g.bottom;return 1;
}
struct enum_windows {struct w16ui *ui;uint32_t procedure,data;int failed;};
static int W32API enum_window(HWND window,intptr_t parameter) {
    struct enum_windows *e=(void *)parameter;struct w16ui *c=e->ui;uint16_t guest;uint32_t result=0;
    if(e->failed || c->dying || !w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)window,&guest)){e->failed=1;return 0;}
    uint16_t words[3]={guest,(uint16_t)(e->data>>16),(uint16_t)e->data};
    if(!c->ops.invoke_words(c->opaque,e->procedure,0,words,3,0,&result)){e->failed=1;return 0;}
    return (uint16_t)result!=0;
}
/* USER.483 SystemParametersInfo16 (user.c): 16-bit BOOL/INT/WORD, LOGFONT16,
 * NONCLIENTMETRICS16 and RECT16 results; strings for the wallpaper/pattern
 * setters. fx-win16beta: the Windows 95/98 actions too. Their BOOL, INT and UINT
 * answers are 16-bit for a 16-bit caller like the 3.1 ones; SPI_GET/SETMOUSE take
 * three INTs (Windows 3.1 SDK), SPI_SETWORKAREA a RECT16, SPI_SETICONTITLELOGFONT a
 * LOGFONT16, SPI_GETDESKWALLPAPER uParam characters. A structure that starts with
 * cbSize and holds no pointer reaches USER32 as Wine passes it (the default case,
 * the 32-bit layout; Windows 95 WINFILE gives NONCLIENTMETRICS that way, cbSize 340),
 * and a cbSize USER32 does not know is FALSE, as USER32 answers it. */
struct spi_raw {uint16_t get,set,size;};
static const struct spi_raw spi_raw_actions[]={
    {0x2b,0x2c,20},   /* MINIMIZEDMETRICS: cbSize, iWidth, iHorzGap, iVertGap, iArrange */
    {0x2d,0x2e,76},   /* ICONMETRICSA: cbSize, three INTs, LOGFONTA */
    {0x32,0x33,24},   /* FILTERKEYS */
    {0x34,0x35,8},    /* TOGGLEKEYS */
    {0x36,0x37,28},   /* MOUSEKEYS */
    {0x3a,0x3b,8},    /* STICKYKEYS */
    {0x3c,0x3d,12},   /* ACCESSTIMEOUT */
    {0x48,0x49,8},    /* ANIMATIONINFO */
};
static void nonclient16(const uint8_t *g,unsigned lf,int32_t *metrics,struct ui_logfont *fonts) {
    /* NONCLIENTMETRICS16 (Wine winuser16.h) to the 32-bit fields: border, scroll w/h, caption w/h, caption font,
     * small caption w/h, small font, menu w/h, menu/status/message fonts */
    unsigned at=2;int16_t v;struct w16_logfont f;
    for(unsigned k=0;k<5;k++,at+=2){w16ui_copy_bytes(&v,g+at,2);metrics[k]=v;}
    w16ui_copy_bytes(&f,g+at,lf);w16ui_font32(&f,&fonts[0]);at+=lf;
    for(unsigned k=5;k<7;k++,at+=2){w16ui_copy_bytes(&v,g+at,2);metrics[k]=v;}
    w16ui_copy_bytes(&f,g+at,lf);w16ui_font32(&f,&fonts[1]);at+=lf;
    for(unsigned k=7;k<9;k++,at+=2){w16ui_copy_bytes(&v,g+at,2);metrics[k]=v;}
    for(unsigned k=2;k<5;k++,at+=lf){w16ui_copy_bytes(&f,g+at,lf);w16ui_font32(&f,&fonts[k]);}
}
static int spi(struct w16ui *c,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    unsigned action=(uint16_t)a[0],param=(uint16_t)a[1],ini=(uint16_t)a[3];uint32_t p=a[2];
    NATIVE("user32.dll","SystemParametersInfoA",int,(unsigned,unsigned,void *,unsigned));
    switch(action) {
    case 1: case 16: case 25: case 27: case 35: case 38: /* GETBEEP SCREENSAVEACTIVE ICONTITLEWRAP MENUDROPALIGNMENT FASTTASKSWITCH DRAGFULLWINDOWS */
    /* fx-win16beta: GETSHOWSOUNDS GETKEYBOARDPREF GETSCREENREADER GETFONTSMOOTHING GETLOWPOWERACTIVE GETPOWEROFFACTIVE
     * GETSNAPTODEFAULTBUTTON SETSCREENSAVERRUNNING (the previous state) GETSCREENSAVERRUNNING: BOOL */
    case 0x38: case 0x44: case 0x46: case 0x4a: case 0x53: case 0x54: case 0x5f: case 0x61: case 0x72: {
        int32_t v=0;int r=call(action,param,p?&v:0,ini);int16_t g=(int16_t)v;
        if(r && p && !w16ui_write(c,p,&g,2))return 0;*out=r!=0;return 1;
    }
    case 5: case 13: case 14: case 18: case 22: case 24: /* GETBORDER ICONHSPACING SCREENSAVETIMEOUT GRIDGRANULARITY KEYBOARDDELAY ICONVSPACING */
    case 0x4f: case 0x50: case 0x5e: case 0x70: { /* fx-win16beta: GETLOWPOWERTIMEOUT GETPOWEROFFTIMEOUT GETMOUSETRAILS GETMOUSESPEED: INT */
        int32_t v=0;int r=call(action,param,p?&v:0,ini);int16_t g=(int16_t)v;
        if(r && p && !w16ui_write(c,p,&g,2))return 0;*out=r!=0;return 1;
    }
    case 10: case 0x62: case 0x64: case 0x66: /* GETKEYBOARDSPEED MOUSEHOVERWIDTH/HEIGHT/TIME */
    case 0x68: case 0x6a: { /* fx-win16beta: GETWHEELSCROLLLINES GETMENUSHOWDELAY: UINT */
        uint32_t v=0;int r=call(action,param,p?&v:0,ini);uint16_t g=(uint16_t)v;
        if(r && p && !w16ui_write(c,p,&g,2))return 0;*out=r!=0;return 1;
    }
    case 3: { /* fx-win16beta: SPI_GETMOUSE, three INTs (thresholds, acceleration) */
        int32_t v[3]={0,0,0};int r=call(action,param,p?v:0,ini);
        if(r && p){int16_t g[3]={(int16_t)v[0],(int16_t)v[1],(int16_t)v[2]};if(!w16ui_write(c,p,g,sizeof(g)))return 0;}
        *out=r!=0;return 1;
    }
    case 4: { /* fx-win16beta: SPI_SETMOUSE */
        int16_t g[3]={0,0,0};int32_t v[3];if(p && !w16ui_read(c,p,g,sizeof(g)))return 0;
        for(unsigned k=0;k<3;k++)v[k]=g[k];
        *out=call(action,param,p?v:0,ini)!=0;return 1;
    }
    case 31: { /* SPI_GETICONTITLELOGFONT */
        struct ui_logfont n;w16ui_zero_bytes(&n,sizeof(n));int r=call(action,param,p?&n:0,ini);
        if(r && p){struct w16_logfont g;w16ui_font16(&n,&g);if(!w16ui_write(c,p,&g,sizeof(g)))return 0;}
        *out=r!=0;return 1;
    }
    case 0x22: { /* fx-win16beta: SPI_SETICONTITLELOGFONT, a LOGFONT16 */
        struct w16_logfont g;struct ui_logfont n;w16ui_zero_bytes(&n,sizeof(n));
        if(p){if(!w16ui_read(c,p,&g,sizeof(g)))return 0;w16ui_font32(&g,&n);}
        *out=call(action,param,p?&n:0,ini)!=0;return 1;
    }
    case 48: { /* SPI_GETWORKAREA */
        RECT n={0,0,0,0};int r=call(action,param,p?&n:0,ini);
        if(r && p){struct w16_rect g={(int16_t)n.left,(int16_t)n.top,(int16_t)n.right,(int16_t)n.bottom};if(!w16ui_write(c,p,&g,sizeof(g)))return 0;}
        *out=r!=0;return 1;
    }
    case 0x2f: { /* fx-win16beta: SPI_SETWORKAREA, a RECT16 */
        struct w16_rect g;RECT n={0,0,0,0};
        if(p){if(!w16ui_read(c,p,&g,sizeof(g)))return 0;n.left=g.left;n.top=g.top;n.right=g.right;n.bottom=g.bottom;}
        *out=call(action,param,p?&n:0,ini)!=0;return 1;
    }
    case 0x73: { /* fx-win16beta: SPI_GETDESKWALLPAPER, at most uParam characters with the NUL */
        char *text=p && param?w16ui_scope_block(c,s,param+1u):0;if(p && param && !text)return 0;
        if(text)text[0]=0;
        int r=call(action,param,text,ini);
        if(r && text){unsigned n=0;while(n+1u<param && text[n])n++;text[n]=0;if(!w16ui_write(c,p,text,n+1u))return 0;}
        *out=r!=0;return 1;
    }
    case 41: case 0x2a: { /* SPI_GET/SETNONCLIENTMETRICS: NONCLIENTMETRICS16 (winuser16.h), or the 32-bit form */
        enum {LF=sizeof(struct w16_logfont),SIZE16=2+10+LF+4+LF+4+3*LF};
        struct {uint32_t size;int32_t border,scroll_width,scroll_height,caption_width,caption_height;struct ui_logfont caption;
                int32_t small_width,small_height;struct ui_logfont small;int32_t menu_width,menu_height;
                struct ui_logfont menu,status,message;} n;
        _Static_assert(sizeof(n)==340,"NONCLIENTMETRICSA");
        uint32_t cb=0;if(!p){*out=call(action,param,0,ini)!=0;return 1;}
        if(!w16ui_read(c,p,&cb,2))return 0;
        if(cb!=SIZE16 && (cb!=340u || !w16ui_read(c,p,&cb,4) || cb!=340u)){*out=0;return 1;}   /* USER32: an unknown cbSize */
        w16ui_zero_bytes(&n,sizeof(n));
        if(cb==340u && !w16ui_read(c,p,&n,sizeof(n)))return 0;
        if(cb==SIZE16 && action==0x2a) {
            uint8_t g[SIZE16];if(!w16ui_read(c,p,g,sizeof(g)))return 0;
            int32_t metrics[9];struct ui_logfont fonts[5];nonclient16(g,LF,metrics,fonts);
            n.border=metrics[0];n.scroll_width=metrics[1];n.scroll_height=metrics[2];n.caption_width=metrics[3];n.caption_height=metrics[4];
            n.small_width=metrics[5];n.small_height=metrics[6];n.menu_width=metrics[7];n.menu_height=metrics[8];
            n.caption=fonts[0];n.small=fonts[1];n.menu=fonts[2];n.status=fonts[3];n.message=fonts[4];
        }
        n.size=sizeof(n);
        int r=call(action,param,&n,ini);
        if(r && action==41 && cb==340u){if(!w16ui_write(c,p,&n,sizeof(n)))return 0;}
        else if(r && action==41) {
            uint8_t g[SIZE16];unsigned at=2;uint16_t cb16=(uint16_t)cb;w16ui_copy_bytes(g,&cb16,2);
            int32_t first[5]={n.border,n.scroll_width,n.scroll_height,n.caption_width,n.caption_height};
            for(unsigned k=0;k<5;k++,at+=2){int16_t v=(int16_t)first[k];w16ui_copy_bytes(g+at,&v,2);}
            struct w16_logfont f;w16ui_font16(&n.caption,&f);w16ui_copy_bytes(g+at,&f,LF);at+=LF;
            int16_t v=(int16_t)n.small_width;w16ui_copy_bytes(g+at,&v,2);at+=2;v=(int16_t)n.small_height;w16ui_copy_bytes(g+at,&v,2);at+=2;
            w16ui_font16(&n.small,&f);w16ui_copy_bytes(g+at,&f,LF);at+=LF;
            v=(int16_t)n.menu_width;w16ui_copy_bytes(g+at,&v,2);at+=2;v=(int16_t)n.menu_height;w16ui_copy_bytes(g+at,&v,2);at+=2;
            const struct ui_logfont *last[3]={&n.menu,&n.status,&n.message};
            for(unsigned k=0;k<3;k++,at+=LF){w16ui_font16(last[k],&f);w16ui_copy_bytes(g+at,&f,LF);}
            if(!w16ui_write(c,p,g,sizeof(g)))return 0;
        }
        *out=r!=0;return 1;
    }
    case 20: case 21: { /* SPI_SETDESKWALLPAPER / SETDESKPATTERN: a string */
        const char *text=p?w16ui_scope_string(c,s,p,0):0;if(p && !text)return 0;
        *out=call(action,param,(void *)text,ini)!=0;return 1;
    }
    }
    for(unsigned k=0;k<sizeof(spi_raw_actions)/sizeof(spi_raw_actions[0]);k++) {
        const struct spi_raw *r=&spi_raw_actions[k];
        if(action!=r->get && action!=r->set)continue;
        uint32_t cb=0;if(!p){*out=call(action,param,0,ini)!=0;return 1;}
        if(!w16ui_read(c,p,&cb,4))return 0;
        if(cb!=r->size){*out=0;return 1;}   /* USER32 checks cbSize */
        uint32_t block[19];_Static_assert(sizeof(block)>=76,"largest raw SPI record");
        if(!w16ui_read(c,p,block,r->size))return 0;
        int ok=call(action,param,block,ini)!=0;
        if(ok && action==r->get && !w16ui_write(c,p,block,r->size))return 0;
        *out=ok;return 1;
    }
    /* SERIALKEYS, SOUNDSENTRY and HIGHCONTRAST hold string pointers USER32 would follow; DEFAULTINPUTLANG an HKL:
     * no Windows 98 16-bit layout for them is in the sources at hand. */
    if(p)return w16ui_fail(c,50,"win16-spi-pointer-unsupported");
    *out=call(action,param,0,ini)!=0;return 1;
}
static int user(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t window=0;
    switch(e->ordinal) {
    case 7: case 246: { /* ExitWindows16, ExitWindowsExec16 (Wine 10.0 user.exe16/user.c: ExitWindowsEx(EWX_LOGOFF, 0xffffffff)).
         * fx-inst-win16: EW_REBOOTSYSTEM (0x43, Windows 3.1 SDK ExitWindows) is the restart request of a
         * Windows installer (InstallShield 3 SdFinishReboot BootOption 3): it becomes EWX_REBOOT, which the
         * desktop serves as the virtual restart of the personality with RunOnce, as for a Win32 installer
         * (docs/design/desktop-shell.md); EW_RESTARTWINDOWS (0x42) and 0 keep EWX_LOGOFF. A request that was
         * accepted does not return: the host ends the calling task (run.c). */
        NATIVE("user32.dll","ExitWindowsEx",int,(unsigned,uint32_t));
        *out=call(e->ordinal==7 && (a[0]&0xffffu)==0x43u?2u:0u,0xffffffffu)!=0;return 1;
    }
    case 54: { /* EnumWindows16 (window.c) */
        if(!a[0] || !c->ops.invoke_words)return w16ui_fail(c,487,"win16-enumwindows-procedure");
        struct enum_windows state={c,a[0],a[1],0};
        NATIVE("user32.dll","EnumWindows",int,(int (W32API *)(HWND,intptr_t),intptr_t));
        int r=call(enum_window,(intptr_t)&state);
        if(state.failed)return 0;*out=r!=0;return 1;
    }
    case 76: { /* PtInRect16(const RECT16 *, POINT16) */
        struct w16_rect r;if(!w16ui_read(c,a[0],&r,sizeof(r)))return 0;
        int16_t x=(int16_t)a[1],y=(int16_t)(a[1]>>16);
        *out=x>=r.left && x<r.right && y>=r.top && y<r.bottom;return 1;
    }
    case 101: { /* SendDlgItemMessage16 (dialog.c): GetDlgItem16, then SendMessage16 */
        if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
        NATIVE("user32.dll","GetDlgItem",HWND,(HWND,int));
        HWND item=call((HWND)window,(int16_t)a[1]);uint16_t guest;
        if(!item){*out=0;return 1;}
        if(!w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)item,&guest))return 0;
        struct w16ui_message m={guest,(uint16_t)a[2],(uint16_t)a[3],a[4]};uint32_t value;
        if(!w16ui_send(c,&m,0,0,&value))return 0;*out=value;return 1;
    }
    case 129: case 130: { /* Get/SetClassWord16 (window.c): icon/cursor slots convert handles */
        if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
        int16_t offset=(int16_t)a[1];
        if(offset==-12 || offset==-14 || offset==-34) { /* GCL_HCURSOR GCL_HICON GCL_HICONSM */
            unsigned kind=offset==-12?W16UI_CURSOR:W16UI_ICON;uintptr_t value=0;uint16_t guest=0;
            if(e->ordinal==130 && !w16ui_handle32(c,kind,(uint16_t)a[2],&value))return 0;
            if(e->ordinal==129){NATIVE("user32.dll","GetClassLongA",uint32_t,(HWND,int));value=call((HWND)window,offset);}
            else {NATIVE("user32.dll","SetClassLongA",uint32_t,(HWND,int,uint32_t));value=call((HWND)window,offset,(uint32_t)value);}
            if(!w16ui_handle16(c,kind,value,&guest))return 0;*out=guest;return 1;
        }
        if(offset==-10) { /* GCW_HBRBACKGROUND: a brush handle or COLOR_*+1 */
            NATIVE("user32.dll",e->ordinal==129?"GetClassLongA":"SetClassLongA",uint32_t,(HWND,int,uint32_t));
            uintptr_t brush=(uint16_t)a[2];uint16_t guest;
            if(e->ordinal==130 && (uint16_t)a[2]>31 && !w16ui_handle32(c,W16UI_GDI,(uint16_t)a[2],&brush))return 0;
            uint32_t value=call((HWND)window,offset,(uint32_t)brush);
            if(value<32){*out=value;return 1;}
            if(!w16ui_handle16(c,W16UI_GDI,value,&guest))return 0;*out=guest;return 1;
        }
        /* Other offsets: the class's extra bytes or style words, as USER32 GetClassWord. */
        if(e->ordinal==129){NATIVE("user32.dll","GetClassLongA",uint32_t,(HWND,int));*out=(uint16_t)call((HWND)window,offset);return 1;}
        NATIVE("user32.dll","SetClassLongA",uint32_t,(HWND,int,uint32_t));
        if(offset>=0) {
            /* A WORD inside the class extra bytes: read-modify-write of its DWORD. */
            uintptr_t get=c->ops.resolve(c->opaque,"user32.dll","GetClassLongA");
            if(!get)return w16ui_fail(c,127,"win16-native-export-missing");
            int base=offset&~3,shift=(offset&3)*8;
            if(shift>16)return w16ui_fail(c,87,"win16-classword-alignment");
            uint32_t old=((uint32_t (W32API *)(HWND,int))get)((HWND)window,base);
            uint32_t merged=(old&~(0xffffu<<shift))|((uint32_t)(uint16_t)a[2]<<shift);
            call((HWND)window,base,merged);*out=(uint16_t)(old>>shift);return 1;
        }
        *out=(uint16_t)call((HWND)window,offset,(uint16_t)a[2]);return 1;
    }
    case 171: { /* WinHelp16: dwData is a far pointer for the string and record commands */
        if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
        const char *file=a[1]?w16ui_scope_string(c,s,a[1],0):0;if(a[1] && !file)return 0;
        unsigned command=(uint16_t)a[2];uintptr_t data=a[3];
        if(command==0x0101u || command==0x0105u || command==0x0102u || command==0x0201u) { /* KEY, PARTIALKEY, COMMAND, MULTIKEY(string part) */
            data=(uintptr_t)(a[3]?w16ui_scope_string(c,s,a[3],0):0);if(a[3] && !data)return 0;
        } else if(command==0x0202u) return w16ui_fail(c,50,"win16-winhelp-setwinpos");
        NATIVE("user32.dll","WinHelpA",int,(HWND,const char *,unsigned,uintptr_t));
        *out=call((HWND)window,file,command,data)!=0;return 1;
    }
    case 121: case 123: case 234: case 235: case 291: case 292: case 293: return hook16_export(c,e,a,s,out);
    case 224: { /* GetWindowTask16: the task of the window's thread, 0 for a thread with no Win16 task */
        if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
        NATIVE("user32.dll","GetWindowThreadProcessId",uint32_t,(HWND,uint32_t *));
        uint32_t tid=call((HWND)window,0);uint16_t task=0;
        if(tid && c->ops.identity16 && !c->ops.identity16(c->opaque,W16UI_TASK,tid,&task))task=0;
        *out=task;return 1;
    }
    case 290: { /* RedrawWindow16 */
        if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
        RECT r,*area=0;uintptr_t region=0;
        if(a[1]){if(!rect32(c,a[1],&r))return 0;area=&r;}
        if((uint16_t)a[2] && !w16ui_handle32(c,W16UI_GDI,(uint16_t)a[2],&region))return 0;
        NATIVE("user32.dll","RedrawWindow",int,(HWND,const RECT *,uintptr_t,unsigned));
        *out=call((HWND)window,area,region,(uint16_t)a[3])!=0;return 1;
    }
    case 410: case 411: case 414: { /* InsertMenu16/AppendMenu16/ModifyMenu16 (user.c) */
        uintptr_t menu=0;if(!w16ui_handle32(c,W16UI_MENU,(uint16_t)a[0],&menu))return 0;
        int append=e->ordinal==411;
        unsigned position=append?0xffffu:(uint16_t)a[1],flags=(uint16_t)a[append?1:2];
        uint32_t id=(uint16_t)a[append?2:3],data=a[append?3:4];
        if(append)flags|=0x400u;                                   /* AppendMenu16: InsertMenu16(-1, MF_BYPOSITION) */
        uintptr_t where=position;
        if(e->ordinal!=414 && position==0xffffu && (flags&0x400u))where=(uintptr_t)(unsigned)-1;
        uintptr_t item=data,identifier=id;
        if(flags&0x10u) { /* MF_POPUP: the id is an HMENU16 */
            if(!w16ui_handle32(c,W16UI_MENU,(uint16_t)id,&identifier))return 0;
        }
        if(!(flags&(0x4u|0x100u|0x800u))) { /* IS_MENU_STRING_ITEM: MapSL of the string */
            item=data?(uintptr_t)w16ui_scope_string(c,s,data,0):0;if(data && !item)return 0;
        } else if(flags&0x4u) { /* MF_BITMAP: HBITMAP_32(LOWORD(data)) */
            if(!w16ui_handle32(c,W16UI_GDI,(uint16_t)data,&item))return 0;
        }
        NATIVE("user32.dll",e->ordinal==414?"ModifyMenuA":"InsertMenuA",int,(uintptr_t,unsigned,unsigned,uintptr_t,uintptr_t));
        *out=call(menu,(unsigned)where,flags,identifier,item)!=0;return 1;
    }
    case 55: { /* EnumChildWindows16 (window.c) */
        if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
        if(!a[1] || !c->ops.invoke_words)return w16ui_fail(c,487,"win16-enumwindows-procedure");
        struct enum_windows state={c,a[1],a[2],0};
        NATIVE("user32.dll","EnumChildWindows",int,(HWND,int (W32API *)(HWND,intptr_t),intptr_t));
        int r=call((HWND)window,enum_window,(intptr_t)&state);
        if(state.failed)return 0;*out=r!=0;return 1;
    }
    case 65: { /* GetScrollRange16: INT16 results */
        if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
        int minimum=0,maximum=0;
        NATIVE("user32.dll","GetScrollRange",int,(HWND,int,int *,int *));
        int r=call((HWND)window,(int16_t)a[1],&minimum,&maximum);
        int16_t g[2]={(int16_t)minimum,(int16_t)maximum};
        if(a[2] && !w16ui_write(c,a[2],&g[0],2))return 0;
        if(a[3] && !w16ui_write(c,a[3],&g[1],2))return 0;
        *out=r!=0;return 1;
    }
    case 126: { /* InvalidateRgn16: RedrawWindow16(hwnd, NULL, hrgn, RDW_INVALIDATE | (erase ? RDW_ERASE : 0)) */
        if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
        uintptr_t region=0;if((uint16_t)a[1] && !w16ui_handle32(c,W16UI_GDI,(uint16_t)a[1],&region))return 0;
        NATIVE("user32.dll","RedrawWindow",int,(HWND,const RECT *,uintptr_t,unsigned));
        call((HWND)window,0,region,0x1u|((uint16_t)a[2]?0x4u:0));*out=0;return 1;
    }
    case 247: { /* GetCursor16 */
        NATIVE("user32.dll","GetCursor",uintptr_t,(void));
        uint16_t guest;if(!w16ui_handle16(c,W16UI_CURSOR,call(),&guest))return 0;*out=guest;return 1;
    }
    case 512: { /* WNetGetConnection16 (network.c): remote drives give their label */
        const char *local=w16ui_scope_string(c,s,a[0],0);if(!local)return 0;
        uint16_t size=0;if(!w16ui_read(c,a[2],&size,2))return 0;
        NATIVE("kernel32.dll","GetDriveTypeA",unsigned,(const char *));
        unsigned type=call(local);
        if(type==4) { /* DRIVE_REMOTE */
            uintptr_t volume=c->ops.resolve(c->opaque,"kernel32.dll","GetVolumeInformationA");
            if(!volume)return w16ui_fail(c,127,"win16-native-export-missing");
            char label[32]={0};
            ((int (W32API *)(const char *,char *,uint32_t,uint32_t *,uint32_t *,uint32_t *,char *,uint32_t))volume)(local,label,sizeof(label),0,0,0,0,0);
            uint16_t n=0;while(label[n])n++;
            if(n+1u>size){size=(uint16_t)(n+1u);if(!w16ui_write(c,a[2],&size,2))return 0;*out=0x0003;return 1;} /* WN16_MORE_DATA */
            if(!w16ui_write(c,a[1],label,n+1u))return 0;size=(uint16_t)(n+1u);if(!w16ui_write(c,a[2],&size,2))return 0;
            *out=0;return 1;                                          /* WN16_SUCCESS */
        }
        *out=type==2 || type==3 || type==5?0x0030:0x0033;return 1;   /* WN16_NOT_CONNECTED / WN16_BAD_LOCALNAME (winnet16.h) */
    }
    case 421: { /* wvsprintf16(LPSTR, LPCSTR, VA_LIST16): wsprintf with a far argument list */
        uint32_t args[16]={a[0],a[1]};args[15]=a[2];
        return w16ui_wsprintf(c,args,s,out);
    }
    case 483: return spi(c,a,s,out);
    }
    return w16ui_fail(c,50,"win16-special-export-unimplemented");
}

/* ----------------------------------------------------------------- GDI */
/* The mapping-mode family of gdi.c: the Windows 3.0 forms return the old
 * value as MAKELONG(x, y) (0 on failure), the Windows 3.1 "Ex" forms
 * (GDI.465-486) write a POINT16/SIZE16 when the pointer is not NULL. */
struct mapping {uint16_t ordinal;const char *native;uint8_t kind,bitmap,shorts,out;};
/* kind: 0 set/offset (dc,x,y,old), 1 scale (dc,xn,xd,yn,yd,old), 2 get (dc,p) */
static const struct mapping mappings[]={
    {15,"OffsetWindowOrgEx",0,0,2,0},{16,"ScaleWindowExtEx",1,0,4,0},{17,"OffsetViewportOrgEx",0,0,2,0},
    {18,"ScaleViewportExtEx",1,0,4,0},{163,"SetBitmapDimensionEx",0,1,2,0},
    {468,"GetBitmapDimensionEx",2,1,0,1},{469,"GetBrushOrgEx",2,0,0,1},{470,"GetCurrentPositionEx",2,0,0,1},
    {472,"GetViewportExtEx",2,0,0,1},{473,"GetViewportOrgEx",2,0,0,1},{474,"GetWindowExtEx",2,0,0,1},
    {475,"GetWindowOrgEx",2,0,0,1},{476,"OffsetViewportOrgEx",0,0,2,1},{477,"OffsetWindowOrgEx",0,0,2,1},
    {478,"SetBitmapDimensionEx",0,1,2,1},{479,"SetViewportExtEx",0,0,2,1},{480,"SetViewportOrgEx",0,0,2,1},
    {481,"SetWindowExtEx",0,0,2,1},{482,"SetWindowOrgEx",0,0,2,1},{484,"ScaleViewportExtEx",1,0,4,1},
    {485,"ScaleWindowExtEx",1,0,4,1},{486,"GetAspectRatioFilterEx",2,0,0,1}};
static int mapping(struct w16ui *c,const struct mapping *m,const uint32_t *a,uintptr_t *out) {
    uintptr_t object=0;
    if(!w16ui_handle32(c,m->bitmap?W16UI_GDI:W16UI_DC,(uint16_t)a[0],&object))return 0;
    uintptr_t address=c->ops.resolve(c->opaque,"gdi32.dll",m->native);
    if(!address)return w16ui_fail(c,127,"win16-native-export-missing");
    POINT p={0,0};int ok;
    if(m->kind==0)ok=((int (W32API *)(uint32_t,int,int,POINT *))address)((uint32_t)object,(int16_t)a[1],(int16_t)a[2],&p);
    else if(m->kind==1)ok=((int (W32API *)(uint32_t,int,int,int,int,POINT *))address)((uint32_t)object,(int16_t)a[1],(int16_t)a[2],
                                                                                         (int16_t)a[3],(int16_t)a[4],&p);
    else ok=((int (W32API *)(uint32_t,POINT *))address)((uint32_t)object,&p);
    if(!m->out){*out=ok?((uint32_t)(uint16_t)p.y<<16)|(uint16_t)p.x:0;return 1;}
    uint32_t where=a[m->kind==2?1:1u+m->shorts];
    if(ok && where){struct w16_point g={(int16_t)p.x,(int16_t)p.y};if(!w16ui_write(c,where,&g,sizeof(g)))return 0;}
    *out=ok!=0;return 1;
}
/* GDI.128 MulDiv16 (gdi.c): rounded, -32768 on overflow or a zero divisor. */
static int16_t muldiv16(int16_t a,int16_t b,int16_t d) {
    if(!d)return -32768;
    if(d<0){a=(int16_t)-a;d=(int16_t)-d;}
    int32_t r=((a<0 && b<0) || (a>=0 && b>=0))?((int32_t)a*b+d/2)/d:((int32_t)a*b-d/2)/d;
    return r>32767 || r<-32767?(int16_t)-32768:(int16_t)r;
}
static int gdi(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t dc=0;
    for(unsigned n=0;n<sizeof(mappings)/sizeof(*mappings);n++)if(mappings[n].ordinal==e->ordinal)return mapping(c,&mappings[n],a,out);
    switch(e->ordinal) {
    case 128:*out=(uint16_t)muldiv16((int16_t)a[0],(int16_t)a[1],(int16_t)a[2]);return 1;
    case 119: { /* AddFontResource16: AddFontResourceA (a far string; a module handle is not a file) */
        if(!(a[0]>>16))return w16ui_fail(c,50,"win16-addfontresource-module");
        const char *file=w16ui_scope_string(c,s,a[0],0);if(!file)return 0;
        NATIVE("gdi32.dll","AddFontResourceA",int,(const char *));*out=(uint16_t)call(file);return 1;
    }
    case 310: { /* CreateScalableFontResource16 */
        const char *names[3];
        for(unsigned n=0;n<3;n++){names[n]=a[n+1]?w16ui_scope_string(c,s,a[n+1],0):0;if(a[n+1] && !names[n])return 0;}
        NATIVE("gdi32.dll","CreateScalableFontResourceA",int,(uint32_t,const char *,const char *,const char *));
        *out=call((uint16_t)a[0],names[0],names[1],names[2])!=0;return 1;
    }
    case 465: { /* RectVisible16 */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        struct w16_rect g;if(!w16ui_read(c,a[1],&g,sizeof(g)))return 0;
        RECT r={g.left,g.top,g.right,g.bottom};
        NATIVE("gdi32.dll","RectVisible",int,(uint32_t,const RECT *));*out=call((uint32_t)dc,&r)!=0;return 1;
    }
    case 11: case 12: case 13: case 14: case 148: { /* Set*Org/Ext16, SetBrushOrg16: MAKELONG(old) */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        static const char *const names[]={"SetWindowOrgEx","SetWindowExtEx","SetViewportOrgEx","SetViewportExtEx"};
        const char *name=e->ordinal==148?"SetBrushOrgEx":names[e->ordinal-11];
        NATIVE("gdi32.dll",name,int,(uint32_t,int,int,POINT *));
        POINT old={0,0};
        if(!call((uint32_t)dc,(int16_t)a[1],(int16_t)a[2],&old)){*out=0;return 1;}
        *out=((uint32_t)(uint16_t)old.y<<16)|(uint16_t)old.x;return 1;
    }
    case 78: case 94: case 95: case 96: case 97: case 149: { /* Get*16: MAKELONG(x, y) */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        const char *name=e->ordinal==78?"GetCurrentPositionEx":e->ordinal==94?"GetViewportExtEx":e->ordinal==95?"GetViewportOrgEx":
                         e->ordinal==96?"GetWindowExtEx":e->ordinal==97?"GetWindowOrgEx":"GetBrushOrgEx";
        NATIVE("gdi32.dll",name,int,(uint32_t,POINT *));
        POINT p={0,0};
        if(!call((uint32_t)dc,&p)){*out=0;return 1;}
        *out=((uint32_t)(uint16_t)p.y<<16)|(uint16_t)p.x;return 1;
    }
    case 162: { /* GetBitmapDimension16 */
        uintptr_t bitmap;if(!w16ui_handle32(c,W16UI_GDI,(uint16_t)a[0],&bitmap))return 0;
        NATIVE("gdi32.dll","GetBitmapDimensionEx",int,(uint32_t,POINT *));
        POINT p={0,0};if(!call((uint32_t)bitmap,&p)){*out=0;return 1;}
        *out=((uint32_t)(uint16_t)p.y<<16)|(uint16_t)p.x;return 1;
    }
    case 353: { /* GetAspectRatioFilter (Windows 3.1): MAKELONG of GetAspectRatioFilterEx */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        NATIVE("gdi32.dll","GetAspectRatioFilterEx",int,(uint32_t,POINT *));
        POINT p={0,0};if(!call((uint32_t)dc,&p)){*out=0;return 1;}
        *out=((uint32_t)(uint16_t)p.y<<16)|(uint16_t)p.x;return 1;
    }
    case 53: case 153: { /* CreateDC16/CreateIC16: DEVMODEA has the same layout in both */
        const char *driver=a[0]?w16ui_scope_string(c,s,a[0],0):0,*device=a[1]?w16ui_scope_string(c,s,a[1],0):0,
                   *output=a[2]?w16ui_scope_string(c,s,a[2],0):0;
        if((a[0] && !driver) || (a[1] && !device) || (a[2] && !output))return 0;
        if(driver && e->ordinal==53) {
            /* Wine's "dib"/"dirdib" driver (DIB.DRV) builds a DC over
             * the caller's packed DIB through D3DKMT; not ported. */
            char name[8]={0};unsigned n=0;for(;n<7 && driver[n];n++)name[n]=(char)(driver[n]|32);
            if(!driver[n] && ((n==3 && name[0]=='d' && name[1]=='i' && name[2]=='b') ||
                              (n==6 && name[0]=='d' && name[1]=='i' && name[2]=='r' && name[3]=='d' && name[4]=='i' && name[5]=='b')))
                return w16ui_fail(c,50,"win16-createdc-dib-driver");
        }
        void *mode=0;
        if(a[3]) { /* DEVMODEA: dmSize at 36, dmDriverExtra at 38 */
            uint16_t sizes[2];if(!w16ui_read(c,a[3]+36,sizes,4))return 0;
            uint32_t bytes=(uint32_t)sizes[0]+sizes[1];
            mode=dde_bytes(c,s,a[3],bytes);if(!mode)return 0;
        }
        NATIVE("gdi32.dll",e->ordinal==53?"CreateDCA":"CreateICA",uint32_t,(const char *,const char *,const char *,const void *));
        uint16_t guest;if(!w16ui_handle16(c,W16UI_DC,call(driver,device,output,mode),&guest))return 0;
        *out=guest;return 1;
    }
    case 366: { /* UpdateColors16: TRUE */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        NATIVE("gdi32.dll","UpdateColors",int,(uint32_t));call((uint32_t)dc);*out=1;return 1;
    }
    case 330: return w16ui_gdi_extra(c,e,a,s,out);
    }
    return w16ui_fail(c,50,"win16-special-export-unimplemented");
}

int w16ui_inst16_owned(const struct w16ui_export *e) {
    static const uint16_t user[]={7,54,55,65,76,101,121,123,126,129,130,171,224,234,235,246,247,290,291,292,293,410,411,414,421,483,512};
    static const uint16_t gdi_ordinals[]={11,12,13,14,15,16,17,18,53,78,94,95,96,97,119,128,148,149,153,162,163,310,330,353,366,
        465,468,469,470,472,473,474,475,476,477,478,479,480,481,482,484,485,486};
    if(e->module[0]=='D')return 1;
    const uint16_t *list=e->module[0]=='U'?user:e->module[0]=='G' && e->module[1]=='D'?gdi_ordinals:0;
    unsigned count=list==user?sizeof(user)/sizeof(*user):list?sizeof(gdi_ordinals)/sizeof(*gdi_ordinals):0;
    for(unsigned n=0;n<count;n++)if(list[n]==e->ordinal)return 1;
    return 0;
}
int w16ui_inst16_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    if(e->module[0]=='D')return ddeml(c,e,a,s,out);
    if(e->module[0]=='U')return user(c,e,a,s,out);
    return gdi(c,e,a,s,out);
}

/* ------------------------------------------------- Setup Toolkit / ACME */
/* fx-inst-win16 (instwin16b lane): the exports that the 16-bit ACME setup
 * (ACMSETUP.EXE, MSSETUP.DLL, MSCPYDIS.DLL, the product's own TRANS16.DLL)
 * and its DIB.DRV/OLE2 redistributables import beyond the shared set,
 * each ported from Wine 10.0 (tag wine-10.0):
 *   USER.24/25/26 RemoveProp/GetProp/SetProp, 131 GetClassLong,
 *   166/167 HideCaret/ShowCaret, 236 GetCapture, 238 ExcludeUpdateRgn:
 *     dlls/user.exe16/window.c, one native call with handles widened;
 *   USER.517/518 WNetAddConnection/WNetCancelConnection:
 *     dlls/user.exe16/network.c (stubs: WN_NET_ERROR 2, WN_NOT_SUPPORTED 1);
 *   GDI.38 Escape, 104 RectVisibleOld, 154 GetNearestColor,
 *   156 CreateDiscardableBitmap, 313 GetRasterizerCaps: dlls/gdi.exe16/gdi.c.
 * fx-win16beta: USER.132 SetClassLong, and GCL_WNDPROC/GCL_MENUNAME of both (class_menu).
 * Deviations: Escape handles the Wine cases whose records are
 * widened (the INT16-in group, the POINT16-out group, NEXTBAND, SET_BOUNDS,
 * SET_CLIP_BOX) and answers 0 ("not implemented", the GDI contract) for the
 * others; GetRasterizerCaps answers the TrueType status Wine's GDI32 gives
 * (TT_AVAILABLE|TT_ENABLED). */
int w16ui_inst16b_owned(const struct w16ui_export *e) {
    if(e->module[0]=='U')return e->ordinal==24 || e->ordinal==25 || e->ordinal==26 || e->ordinal==131 || e->ordinal==132 || e->ordinal==166 ||
        e->ordinal==167 || e->ordinal==236 || e->ordinal==238 || e->ordinal==517 || e->ordinal==518;
    return e->module[0]=='G' && e->module[1]=='D' && (e->ordinal==38 || e->ordinal==104 || e->ordinal==154 ||
        e->ordinal==156 || e->ordinal==313);
}
/* A property name: an atom (high word 0) or a guest string. */
static int prop_name(struct w16ui *c,struct w16ui_scope *s,uint32_t far,uintptr_t *name) {
    if(!(far>>16)){*name=(uint16_t)far;return 1;}
    const char *text=w16ui_scope_string(c,s,far,0);if(!text)return 0;
    *name=(uintptr_t)text;return 1;
}
/* GCL_MENUNAME of a Win16 class (fx-win16beta). RegisterClass16 gives USER32 no menu name: the bridge keeps the
 * class's menu (special.c class_menus) and loads it from the module's resources at CreateWindow. GetClassLong16 answers
 * the integer resource or the far pointer the program registered (Windows 3.1 answers a pointer to USER's copy of the
 * same text; Wine 10.0 a MapLS of USER32's copy); SetClassLong16 replaces the ledger's menu and answers the previous
 * value, as SetClassLongA answers the previous name. */
static int class_menu(struct w16ui *c,uintptr_t window,int set,uint32_t value,struct w16ui_scope *s,uintptr_t *out) {
    NATIVE("user32.dll","GetClassLongA",uint32_t,(HWND,int));
    uint16_t atom=(uint16_t)call((HWND)window,-32);   /* GCW_ATOM */
    unsigned slot=64,free_slot=64;
    for(unsigned k=0;k<64;k++){if(atom && c->class_menus[k].atom==atom){slot=k;break;}if(!c->class_menus[k].atom && free_slot==64)free_slot=k;}
    uint32_t previous=slot<64?(c->class_menus[slot].menu_id?c->class_menus[slot].menu_id:c->class_menus[slot].menu_far):0;
    if(set) {
        const char *text=value>>16?w16ui_scope_string(c,s,value,0):0;if((value>>16) && !text)return 0;
        if(slot==64 && value) {
            if(!atom || free_slot==64)return w16ui_fail(c,8,"win16-class-menu-table");
            slot=free_slot;c->class_menus[slot].atom=atom;c->class_menus[slot].name[0]=0;c->class_menus[slot].instance=0;
            uintptr_t names=c->ops.resolve(c->opaque,"user32.dll","GetClassNameA");
            if(!names)return w16ui_fail(c,127,"win16-native-export-missing");
            ((int (W32API *)(HWND,char *,int))names)((HWND)window,c->class_menus[slot].name,256);
            /* the menu is loaded from the window's module, as CreateWindow loads a class menu from its hInstance */
            uintptr_t longs=c->ops.resolve(c->opaque,"user32.dll","GetWindowLongA");
            if(!longs)return w16ui_fail(c,127,"win16-native-export-missing");
            uintptr_t instance=(uint32_t)((LONG (W32API *)(HWND,int))longs)((HWND)window,-6);   /* GWL_HINSTANCE */
            uint16_t guest=0;if(instance && !w16ui_handle16(c,W16UI_INSTANCE,instance,&guest))return 0;
            c->class_menus[slot].instance=guest;
        }
        if(slot<64) {
            c->class_menus[slot].menu_far=value;c->class_menus[slot].menu_id=text?0:(uint16_t)value;c->class_menus[slot].menu[0]=0;
            if(text){unsigned n=0;while(text[n] && n<255){c->class_menus[slot].menu[n]=text[n];n++;}c->class_menus[slot].menu[n]=0;}
        }
    }
    *out=previous;return 1;
}
int w16ui_inst16b_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t window=0,dc=0;
    if(e->module[0]=='U') {
        switch(e->ordinal) {
        case 24: case 25: case 26: {
            uintptr_t name;
            if(!w16ui_window32(c,(uint16_t)a[0],&window) || !prop_name(c,s,a[1],&name))return 0;
            if(e->ordinal==24){NATIVE("user32.dll","RemovePropA",uintptr_t,(HWND,uintptr_t));*out=(uint16_t)call((HWND)window,name);}
            else if(e->ordinal==25){NATIVE("user32.dll","GetPropA",uintptr_t,(HWND,uintptr_t));*out=(uint16_t)call((HWND)window,name);}
            else {NATIVE("user32.dll","SetPropA",int,(HWND,uintptr_t,uintptr_t));*out=call((HWND)window,name,(uint16_t)a[2])!=0;}
            return 1;
        }
        case 131: case 132: { /* GetClassLong16 / SetClassLong16 (window.c): the icon and cursor slots are 16-bit
                                * handles, GCL_WNDPROC a 16-bit procedure (WINPROC_GetProc16 / WINPROC_AllocProc16),
                                * GCL_MENUNAME what the program registered (fx-win16beta: class_menu below) */
            if(!w16ui_window32(c,(uint16_t)a[0],&window))return 0;
            int16_t offset=(int16_t)a[1];
            if(offset==-8)return class_menu(c,window,e->ordinal==132,a[2],s,out);
            uintptr_t value=a[2];unsigned kind=offset==-12?W16UI_CURSOR:W16UI_ICON;
            int icon=offset==-12 || offset==-14 || offset==-34;   /* GCL_HCURSOR GCL_HICON GCL_HICONSM */
            if(e->ordinal==132) {
                if(offset==-24 && !w16ui_callback32(c,a[2],0,&value))return 0;
                if(icon){value=0;if((uint16_t)a[2] && !w16ui_handle32(c,kind,(uint16_t)a[2],&value))return 0;}
                if(value>UINT32_MAX)return w16ui_fail(c,50,"win16-procedure-outside-pe32");
            }
            uint32_t result;
            if(e->ordinal==131){NATIVE("user32.dll","GetClassLongA",uint32_t,(HWND,int));result=call((HWND)window,offset);}
            else {NATIVE("user32.dll","SetClassLongA",uint32_t,(HWND,int,uint32_t));result=call((HWND)window,offset,(uint32_t)value);}
            if(offset==-24){uint32_t farproc=0;if(result && !w16ui_callback16(c,result,&farproc))return 0;result=farproc;}
            if(icon){uint16_t guest=0;if(result && !w16ui_handle16(c,kind,result,&guest))return 0;result=guest;}
            *out=result;return 1;
        }
        case 166: case 167: { /* HideCaret16/ShowCaret16 (window.c): WIN_Handle32(0) is 0 */
            if(a[0] && !w16ui_window32(c,(uint16_t)a[0],&window))return 0;
            if(e->ordinal==166){NATIVE("user32.dll","HideCaret",int,(HWND));call((HWND)window);}
            else {NATIVE("user32.dll","ShowCaret",int,(HWND));call((HWND)window);}
            *out=0;return 1;
        }
        case 236: { /* GetCapture16 */
            NATIVE("user32.dll","GetCapture",HWND,(void));
            HWND native=call();uint16_t guest=0;
            if(native && !w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)native,&guest))return 0;
            *out=guest;return 1;
        }
        case 238: { /* ExcludeUpdateRgn16 (hdc, hwnd) */
            if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc) || !w16ui_window32(c,(uint16_t)a[1],&window))return 0;
            NATIVE("user32.dll","ExcludeUpdateRgn",int,(uintptr_t,HWND));
            *out=(uint16_t)call(dc,(HWND)window);return 1;
        }
        case 517: *out=2;return 1;  /* WNetAddConnection16: WN16_NET_ERROR (network.c) */
        case 518: *out=1;return 1;  /* WNetCancelConnection16: WN16_NOT_SUPPORTED */
        }
        return w16ui_fail(c,50,"win16-special-export-unimplemented");
    }
    switch(e->ordinal) {
    case 154: { /* GetNearestColor16 (hdc, COLORREF) */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        NATIVE("gdi32.dll","GetNearestColor",uint32_t,(uintptr_t,uint32_t));
        *out=call(dc,a[1]);return 1;
    }
    case 156: { /* CreateDiscardableBitmap16 (hdc, width, height) */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        NATIVE("gdi32.dll","CreateDiscardableBitmap",uintptr_t,(uintptr_t,int,int));
        uintptr_t bitmap=call(dc,(int16_t)a[1],(int16_t)a[2]);uint16_t guest=0;
        if(bitmap && !w16ui_handle16(c,W16UI_GDI,bitmap,&guest))return 0;
        *out=guest;return 1;
    }
    case 104: { /* RectVisibleOld16 (hdc, LPRECT16) */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        int16_t g[4];RECT r;
        if(!w16ui_read(c,a[1],g,sizeof(g)))return 0;
        r.left=g[0];r.top=g[1];r.right=g[2];r.bottom=g[3];
        NATIVE("gdi32.dll","RectVisible",int,(uintptr_t,const RECT *));
        *out=call(dc,&r)!=0;return 1;
    }
    case 313: { /* GetRasterizerCaps16 (LPRASTERIZER_STATUS, cb): {nSize, wFlags, nLanguageID} */
        uint16_t status[3]={6,3,0};uint32_t bytes=(uint16_t)a[1];
        if(bytes>sizeof(status))bytes=sizeof(status);
        *out=bytes>=sizeof(status) && w16ui_write(c,a[0],status,bytes);return 1;
    }
    case 38: { /* Escape16 (hdc, escape, in_count, in_data, out_data): gdi.c Escape16 */
        if(!w16ui_handle32(c,W16UI_DC,(uint16_t)a[0],&dc))return 0;
        unsigned escape=(uint16_t)a[1];
        NATIVE("gdi32.dll","Escape",int,(uintptr_t,int,int,const char *,void *));
        union {int32_t i;} in={0};
        union {POINT p;RECT r;} result;
        w16ui_zero_bytes(&result,sizeof(result));
        /* INT16-in group: CLIP_TO_PATH 4097, DRAFTMODE 7, ENUMPAPERBINS 31, EPSPRINTING 33, EXT_DEVICE_CAPS 4099,
         * GETCOLORTABLE 5, MOUSETRAILS 39, POSTSCRIPT_IGNORE 4117, QUERYESCSUPPORT 8, SET_ARC_DIRECTION 4102,
         * SET_POLY_MODE 4104, SET_SCREEN_ANGLE 4105, SET_SPREAD 4106 */
        if(escape==4097 || escape==7 || escape==31 || escape==33 || escape==4099 || escape==5 || escape==39 || escape==4117 ||
           escape==8 || escape==4102 || escape==4104 || escape==4105 || escape==4106) {
            int16_t value;if(!w16ui_read(c,a[3],&value,sizeof(value)))return 0;
            in.i=value;
            /* the optional out_data of these escapes is a guest buffer of unknown size: not forwarded */
            *out=(uint16_t)call(dc,(int)escape,sizeof(in.i),(const char *)&in.i,0);return 1;
        }
        /* GETPHYSPAGESIZE 12, GETPRINTINGOFFSET 13, GETSCALINGFACTOR 14 */
        if(escape==12 || escape==13 || escape==14) {
            int ret=call(dc,(int)escape,0,0,&result.p);
            int16_t g[2]={(int16_t)result.p.x,(int16_t)result.p.y};
            if(a[4] && !w16ui_write(c,a[4],g,sizeof(g)))return 0;
            *out=(uint16_t)ret;return 1;
        }
        if(escape==3) { /* NEXTBAND */
            int ret=call(dc,(int)escape,0,0,&result.r);
            int16_t g[4]={(int16_t)result.r.left,(int16_t)result.r.top,(int16_t)result.r.right,(int16_t)result.r.bottom};
            if(a[4] && !w16ui_write(c,a[4],g,sizeof(g)))return 0;
            *out=(uint16_t)ret;return 1;
        }
        /* SET_CLIP_BOX 4108, SET_BOUNDS 4109 */
        if(escape==4108 || escape==4109) {
            int16_t g[4];RECT r;if(!w16ui_read(c,a[3],g,sizeof(g)))return 0;
            r.left=g[0];r.top=g[1];r.right=g[2];r.bottom=g[3];
            *out=(uint16_t)call(dc,(int)escape,sizeof(r),(const char *)&r,0);return 1;
        }
        /* ABORTDOC 2, FLUSHOUTPUT 6, ENDDOC 11, NEWFRAME 1, BEGIN_PATH 4096, SAVE_CTM 4101, RESTORE_CTM 4100 with no
         * data are passed unmodified to the 32-bit function (gdi.c "pass it unmodified"). */
        if((escape==1 || escape==2 || escape==6 || escape==11 || escape==4096 || escape==4100 || escape==4101) &&
           !(uint16_t)a[2] && !a[3] && !a[4]){*out=(uint16_t)call(dc,(int)escape,0,0,0);return 1;}
        *out=0;return 1;   /* an escape the driver does not implement answers 0 (Windows 3.1 SDK, Escape) */
    }
    }
    return w16ui_fail(c,50,"win16-special-export-unimplemented");
}

/* i686 ANSI callback entries and checked reverse-procedure INT F0 stubs.
 * All segmented execution remains behind the runtime's P4 invoke service.
 * SPDX-License-Identifier: MIT */
#include "runtime_binding.h"
#define PROC_STRIDE 64u
#define PROC_BYTES (PROC_STRIDE*W16_PROC_THUNKS_MAX)
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
int w16ui_runtime_callback_target(struct w16ui_binding *b,uint32_t token,unsigned kind,uint16_t instance,uint32_t *target) {
    if(!b || !b->ui || b->ui->dying || !token || token>b->procedure_count)return 0;
    unsigned i=token-1;
    if(!b->procedures[i].live || b->procedures[i].kind!=kind || b->procedures[i].instance!=instance)return 0;
    *target=b->procedures[i].procedure;return 1;
}
int w16ui_runtime_emit_callback(uint8_t *p,uint32_t binding,uint32_t procedure,uint16_t instance,uint32_t relay) {
    if(!p || !binding || !procedure || !relay)return 0;
    for(unsigned i=0;i<PROC_STRIDE;i++)p[i]=0xcc;
    /* EBP gives fixed argument locations despite the seven pushes. The
     * stdcall relay pops its 28 bytes; RET 16 pops the native USER frame. */
    static const uint8_t head[]={0x55,0x89,0xe5,0xff,0x75,0x14,0xff,0x75,0x10,
        0xff,0x75,0x0c,0xff,0x75,0x08,0x68};
    for(unsigned i=0;i<sizeof(head);i++)p[i]=head[i];
    put32(p+16,instance);p[20]=0x68;put32(p+21,procedure);p[25]=0x68;put32(p+26,binding);
    p[30]=0xb8;put32(p+31,relay);p[35]=0xff;p[36]=0xd0;p[37]=0xc9;p[38]=0xc2;p[39]=0x10;p[40]=0;
    return 1;
}
int w16ui_runtime_emit_abort(uint8_t *p,uint32_t binding,uint32_t procedure,uint16_t instance,uint32_t relay) {
    if(!p || !binding || !procedure || !relay)return 0;
    for(unsigned i=0;i<PROC_STRIDE;i++)p[i]=0xcc;
    static const uint8_t head[]={0x55,0x89,0xe5,0xff,0x75,0x0c,0xff,0x75,0x08,0x68};
    for(unsigned i=0;i<sizeof(head);i++)p[i]=head[i];
    put32(p+10,instance);p[14]=0x68;put32(p+15,procedure);p[19]=0x68;put32(p+20,binding);
    p[24]=0xb8;put32(p+25,relay);p[29]=0xff;p[30]=0xd0;p[31]=0xc9;p[32]=0xc2;p[33]=8;p[34]=0;return 1;
}
/* fx-pointprint c34: a MSGBOXCALLBACK entry, stdcall with one argument (the HELPINFO pointer), as USER32 calls
 * MSGBOXPARAMS.lpfnMsgBoxCallback; RET 4 pops it. */
int w16ui_runtime_emit_help(uint8_t *p,uint32_t binding,uint32_t procedure,uint16_t instance,uint32_t relay) {
    if(!p || !binding || !procedure || !relay)return 0;
    for(unsigned i=0;i<PROC_STRIDE;i++)p[i]=0xcc;
    static const uint8_t head[]={0x55,0x89,0xe5,0xff,0x75,0x08,0x68};
    for(unsigned i=0;i<sizeof(head);i++)p[i]=head[i];
    put32(p+7,instance);p[11]=0x68;put32(p+12,procedure);p[16]=0x68;put32(p+17,binding);
    p[21]=0xb8;put32(p+22,relay);p[26]=0xff;p[27]=0xd0;p[28]=0xc9;p[29]=0xc2;p[30]=4;p[31]=0;return 1;
}
static int relay_abort_locked(struct w16ui_binding *b,uint32_t proc,uint32_t instance,uint32_t dc,int code) {
    if(!w16ui_runtime_callback_target(b,proc,W16UI_PROC_ABORT,(uint16_t)instance,&proc))return 0;
    uint16_t guest;
    if(!w16ui_handle16(b->ui,W16UI_DC,dc,&guest))return 0;
    struct w16_callback_frame frame={.words={guest,(uint16_t)code},.count=2,.returns=W16_RET_WORD,.kind=W16_CB_CUSTOM,.target=proc};
    uint32_t result=0;return w16ui_runtime_invoke_callback(b,&frame,(uint16_t)instance,&result)?(int16_t)result:0;
}
static LRESULT relay_locked(struct w16ui_binding *b,uint32_t proc,uint32_t instance,unsigned kind,
                       HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
    if(!w16ui_runtime_callback_target(b,proc,kind,(uint16_t)instance,&proc))return 0;
    if(kind==W16UI_PROC_WORDBREAK) {
        if(wp>65535 || (!hwnd && wp))return 0;
        struct w16ui_scope scope;const struct w16ui_message empty={0};
        if(!w16ui_begin(b->ui,&scope,&empty,0,0))return 0;
        uint32_t text=0,result=0;int ok=b->ui->ops.temporary(b,(uint32_t)wp+1,&text);
        if(ok) {
            uint8_t zero=0;
            ok=w16ui_write(b->ui,text,(const void *)hwnd,(uint32_t)wp) && w16ui_write(b->ui,text+(uint32_t)wp,&zero,1);
            struct w16_callback_frame frame={.words={(uint16_t)(text>>16),(uint16_t)text,(uint16_t)message,(uint16_t)wp,(uint16_t)lp},
                .count=5,.returns=W16_RET_WORD,.kind=W16_CB_CUSTOM,.target=proc};
            if(ok)ok=w16ui_runtime_invoke_callback(b,&frame,(uint16_t)instance,&result);
            b->ui->ops.free_temporary(b,text);
        }
        w16ui_cancel(b->ui,&scope);return ok?(int16_t)result:0;
    }
    if(kind==W16UI_PROC_TIMER) {
        struct w16ui_message m={0,(uint16_t)message,(uint16_t)wp,(uint32_t)lp};uint32_t ignored;
        if(!w16ui_handle16(b->ui,W16UI_WINDOW,(uintptr_t)hwnd,&m.hwnd))return 0;
        b->ui->ops.enter16_typed(b,proc,(uint16_t)instance,kind,&m,&ignored);return 0;
    }
    const struct w16ui_call call={hwnd,message,wp,lp};intptr_t result=0;
    return w16ui_call16_as(b->ui,proc,(uint16_t)instance,kind,&call,&result)?result:0;
}
static int W32API relay_abort(struct w16ui_binding *b,uint32_t proc,uint32_t instance,uint32_t dc,int code) {
    int acquired=b->native_enter?b->native_enter(b->invoke_cookie):0;if(acquired<0)return 0;
    int result=relay_abort_locked(b,proc,instance,dc,code);
    if(b->native_leave)b->native_leave(b->invoke_cookie,acquired);return result;
}
/* fx-pointprint c34 (used by special.c USER.827 through relay_help): a help event of a Win16 program's message box reaches its MSGBOXCALLBACK as Windows 95/98 calls
 * it: void CALLBACK MsgBoxCallback(LPHELPINFO lpHelpInfo), CALLBACK = FAR PASCAL in the 16-bit SDK, so one far pointer
 * (segment pushed first) and no result; the procedure pops its 4 bytes. The Win16 HELPINFO (Windows 95 SDK 16-bit
 * WINUSER.H, WINVER 0x0400: DWORD cbSize; int iContextType; int iCtrlId; HANDLE hItemHandle; DWORD dwContextId;
 * POINT MousePos; with the 16-bit int, HANDLE and POINT: 18 bytes, every field at its natural 2-byte alignment) is
 * built in a guest temporary for the call: cbSize 18, the context type and control id truncated to 16 bits, the item's
 * 16-bit window (HELPINFO_WINDOW) or menu (HELPINFO_MENUITEM) handle (0 when it has none), the box's context id and
 * the pointer position as 16-bit coordinates. Microsoft, HELPINFO and MSGBOXCALLBACK; Wine 10.0 has no 16-bit form
 * (MessageBoxIndirect16 passes the procedure unconverted). */
int w16ui_help16(struct w16ui *c, uint32_t proc, uint16_t instance, const HELPINFO *hi) {
    if (!c->ops.temporary || !c->ops.free_temporary || !c->ops.invoke_words)
        return w16ui_fail(c,50,"win16-help-callback-unbound");
    uint16_t item = 0;
    if (hi->hItemHandle &&
        !w16ui_handle16(c,hi->iContextType == HELPINFO_MENUITEM ? W16UI_MENU : W16UI_WINDOW,(uintptr_t)hi->hItemHandle,&item))
        item = 0;                                           /* no 16-bit handle: the item is left out, as a NULL one */
    uint8_t g[18];
    uint32_t context = (uint32_t)hi->dwContextId;
    g[0] = 18; g[1] = g[2] = g[3] = 0;
    g[4] = (uint8_t)hi->iContextType; g[5] = (uint8_t)((unsigned)hi->iContextType >> 8);
    g[6] = (uint8_t)hi->iCtrlId; g[7] = (uint8_t)((unsigned)hi->iCtrlId >> 8);
    g[8] = (uint8_t)item; g[9] = (uint8_t)(item >> 8);
    for (unsigned i = 0; i < 4; i++) g[10 + i] = (uint8_t)(context >> (8 * i));
    g[14] = (uint8_t)hi->MousePos.x; g[15] = (uint8_t)((unsigned)hi->MousePos.x >> 8);
    g[16] = (uint8_t)hi->MousePos.y; g[17] = (uint8_t)((unsigned)hi->MousePos.y >> 8);
    struct w16ui_scope scope; const struct w16ui_message empty = {0};
    if (!w16ui_begin(c,&scope,&empty,0,0)) return 0;
    uint32_t block = 0, ignored = 0;
    int ok = c->ops.temporary(c->opaque,sizeof(g),&block) && block;
    if (ok) {
        const uint16_t words[2] = {(uint16_t)(block >> 16),(uint16_t)block};
        ok = w16ui_write(c,block,g,sizeof(g)) && c->ops.invoke_words(c->opaque,proc,instance,words,2,0 /* W16_RET_VOID */,&ignored);
        c->ops.free_temporary(c->opaque,block);
    } else w16ui_fail(c,8,"win16-help-callback-memory");
    w16ui_cancel(c,&scope);
    return ok;
}
/* fx-pointprint c34: USER32's message box calls the Win16 MSGBOXCALLBACK with its HELPINFO (w16ui_help16 above gives the
 * 16-bit procedure the Win16 HELPINFO in guest memory). */
static void W32API relay_help(struct w16ui_binding *b,uint32_t proc,uint32_t instance,const HELPINFO *hi) {
    int acquired=b->native_enter?b->native_enter(b->invoke_cookie):0;if(acquired<0)return;
    if(hi && w16ui_runtime_callback_target(b,proc,W16UI_PROC_HELP,(uint16_t)instance,&proc))
        (void)w16ui_help16(b->ui,proc,(uint16_t)instance,hi);
    if(b->native_leave)b->native_leave(b->invoke_cookie,acquired);
}
static LRESULT relay_as(struct w16ui_binding *b,uint32_t proc,uint32_t instance,unsigned kind,
                       HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
    int acquired=b->native_enter?b->native_enter(b->invoke_cookie):0;if(acquired<0)return 0;
    LRESULT result=relay_locked(b,proc,instance,kind,hwnd,message,wp,lp);
    if(b->native_leave)b->native_leave(b->invoke_cookie,acquired);return result;
}
#define RELAY(name,kind) static LRESULT W32API name(struct w16ui_binding *b,uint32_t p,uint32_t i,HWND h,UINT m,WPARAM w,LPARAM l) { \
    return relay_as(b,p,i,kind,h,m,w,l); }
RELAY(relay_window,W16UI_PROC_WINDOW)
RELAY(relay_dialog,W16UI_PROC_DIALOG)
RELAY(relay_timer,W16UI_PROC_TIMER)
RELAY(relay_wordbreak,W16UI_PROC_WORDBREAK)
#undef RELAY
int w16ui_runtime_make_callback(void *opaque,uint32_t proc,uint16_t instance,uintptr_t *out) {
    return w16ui_runtime_make_callback_as(opaque,proc,instance,W16UI_PROC_WINDOW,out);
}
int w16ui_runtime_make_callback_as(void *opaque,uint32_t proc,uint16_t instance,unsigned kind,uintptr_t *out) {
    struct w16ui_binding *b=opaque;
    if(kind>W16UI_PROC_HELP)return 0;
    uintptr_t relay=kind==W16UI_PROC_WINDOW?(uintptr_t)relay_window:kind==W16UI_PROC_DIALOG?(uintptr_t)relay_dialog:
        kind==W16UI_PROC_TIMER?(uintptr_t)relay_timer:kind==W16UI_PROC_WORDBREAK?(uintptr_t)relay_wordbreak:
        kind==W16UI_PROC_ABORT?(uintptr_t)relay_abort:(uintptr_t)relay_help;
    const struct w16_selector *entry=w16_sel_entry(b->selectors,proc>>16);
    if(!entry || !(entry->flags&W16_SELF_CODE) || !(entry->flags&W16_SELF_PRESENT) ||
       (proc&65535)>=entry->bytes || b->procedure_count==W16_PROC_THUNKS_MAX || b->ui->dying)return 0;
    /* This is executable i686 code, never a native-host pointer truncation. */
    if((uintptr_t)b>UINT32_MAX || relay>UINT32_MAX)return 0;
    if(!b->procedure_code) {
        uintptr_t address=b->ui->ops.resolve(b,"kernel32.dll","VirtualAlloc");
        uintptr_t free_address=b->ui->ops.resolve(b,"kernel32.dll","VirtualFree");
        if(!address || !free_address)return 0;
        typedef void *(W32API *fn)(void *,uint32_t,uint32_t,uint32_t);
        b->procedure_code=((fn)address)(0,PROC_BYTES,0x3000,0x40);
        if(!b->procedure_code)return 0;
        if((uintptr_t)b->procedure_code>UINT32_MAX) {
            typedef int (W32API *free_fn)(void *,uint32_t,uint32_t);
            ((free_fn)free_address)(b->procedure_code,0,0x8000);b->procedure_code=0;return 0;
        }
    }
    unsigned i=b->procedure_count++;uint8_t *p=b->procedure_code+i*PROC_STRIDE;
    int emitted=kind==W16UI_PROC_ABORT?w16ui_runtime_emit_abort(p,(uint32_t)(uintptr_t)b,i+1,instance,(uint32_t)relay):
        kind==W16UI_PROC_HELP?w16ui_runtime_emit_help(p,(uint32_t)(uintptr_t)b,i+1,instance,(uint32_t)relay):
        w16ui_runtime_emit_callback(p,(uint32_t)(uintptr_t)b,i+1,instance,(uint32_t)relay);
    if(!emitted)return 0;
    b->procedures[i].procedure=proc;b->procedures[i].instance=instance;b->procedures[i].live=1;b->procedures[i].kind=(uint8_t)kind;
    /* Intel SDM self-modifying-code rule: serialize before the new entry
     * can be handed to USER. These targets are i686, with CPUID. */
#if defined(__i386__) || defined(__x86_64__)
    uint32_t cpu=0;
    __asm__ volatile("cpuid" : "+a"(cpu) : : "ebx","ecx","edx","memory");
#endif
    *out=(uintptr_t)p;return 1;
}
void w16ui_runtime_revoke_callback(void *opaque,uintptr_t native) {
    struct w16ui_binding *b=opaque;
    uintptr_t base=(uintptr_t)b->procedure_code;
    if(native<base || native-base>=PROC_BYTES || (native-base)%PROC_STRIDE)return;
    /* Leave the instruction bytes in place for a native callback already
     * dispatched by USER. Its relay sees the revoked ledger entry. */
    b->procedures[(native-base)/PROC_STRIDE].live=0;
}
static uint32_t native_invoke(struct w16ui *c,const struct w16_export *e,uint32_t stack,uint32_t *out) {
    struct w16ui_binding *b=c->opaque;unsigned index;
    for(index=0;index<b->native_count;index++)if(e==&b->native_exports[index])break;
    if(index==b->native_count || !b->native_procedures[index] || c->dying)return 6;
    uint8_t bytes[10];if(!w16ui_read(c,stack,bytes,sizeof(bytes)))return c->error;
    uint32_t lp=(uint32_t)w16_get16(bytes)|(uint32_t)w16_get16(bytes+2)<<16;
    struct w16ui_message message={w16_get16(bytes+8),w16_get16(bytes+6),w16_get16(bytes+4),lp};
    if(!w16ui_send(c,&message,(WNDPROC)b->native_procedures[index],0,out))return c->error;
    return 0;
}
int w16ui_runtime_make_stub(void *opaque,uintptr_t native,uint32_t *out) {
    struct w16ui_binding *b=opaque;
    if(!native || !b->stubs || b->native_count==W16_PROC_THUNKS_MAX || b->ui->dying)return 0;
    unsigned i=b->native_count++;
    b->native_exports[i]=(struct w16_export){.module="W16NAT",.name="",.ordinal=(uint16_t)(i+1),
        .kind=W16_EXPORT_STUB,.convention=W16_CC_PASCAL,.arg_bytes=10,.returns=W16_RET_LONG,.implementation=(void *)native_invoke};
    if(w16_stubs_bind(b->stubs,0xfffe,&b->native_exports[i],out)) {
        b->native_count--;return 0;
    }
    b->native_procedures[i]=native;return 1;
}
void w16ui_runtime_revoke_stub(void *opaque,uint32_t far) {
    struct w16ui_binding *b=opaque;
    if(!b->stubs)return;
    int32_t index=w16_stubs_lookup(b->stubs,far>>16,(uint16_t)far);
    if(index<0)return;
    const struct w16_export *e=b->stubs->entries[index].export_entry;
    for(unsigned i=0;i<b->native_count;i++)if(e==&b->native_exports[i]) {
        b->native_procedures[i]=0;b->native_exports[i].kind=W16_EXPORT_REFUSED;return;
    }
}
int w16ui_runtime_dispose_callbacks(struct w16ui_binding *b) {
    if(!b || !b->ui || !b->ui->dying || b->ui->depth)return 0;
    for(unsigned i=0;i<b->procedure_count;i++)if(b->procedures[i].live)return 0;
    if(b->procedure_code) {
        uintptr_t address=b->ui->ops.resolve(b,"kernel32.dll","VirtualFree");
        if(!address)return 0;
        typedef int (W32API *fn)(void *,uint32_t,uint32_t);
        if(!((fn)address)(b->procedure_code,0,0x8000))return 0;
        b->procedure_code=0;
    }
    return 1;
}

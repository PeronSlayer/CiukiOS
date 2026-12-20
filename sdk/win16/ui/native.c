/* The sole USER backend is the existing ANSI USER32. SPDX-License-Identifier: MIT */
#include "internal.h"
/* Loader exports are also used by the Win32 DLL builders, whose import
 * libraries supply these declarations at their linking boundary. */
HANDLE W32API GetModuleHandleA(const char *);
HANDLE W32API LoadLibraryA(const char *);
void *W32API GetProcAddress(HANDLE,const char *);

static uint32_t native_style(void *opaque, uintptr_t hwnd) {
    (void)opaque;
    return (uint32_t)GetWindowLongA((HWND)hwnd,-16);
}
static int native_text_length(void *opaque, uintptr_t hwnd, unsigned message, unsigned item) {
    (void)opaque;
    return (int)SendMessageA((HWND)hwnd,message,item,0);
}
static uintptr_t native_resolve(void *opaque, const char *module, const char *symbol) {
    (void)opaque;
    HANDLE library = GetModuleHandleA(module);
    if (!library) library = LoadLibraryA(module);
    return library ? (uintptr_t)GetProcAddress(library,symbol) : 0;
}

int w16ui_bind_controls(struct w16ui *c) {
    static const char *names[] = {"BUTTON","STATIC","EDIT","LISTBOX","COMBOBOX","SCROLLBAR","ComboLBox"};
    for (unsigned i = 0; i < W16UI_CONTROLS; i++) {
        WNDCLASSA wc;
        if (!GetClassInfoA(0,names[i],&wc) || !wc.lpfnWndProc)
            return w16ui_fail(c,50,"win16-predefined-control-unavailable");
        c->controls[i] = (uintptr_t)wc.lpfnWndProc;
    }
    if (!c->ops.window_style) c->ops.window_style = native_style;
    if (!c->ops.control_text_length) c->ops.control_text_length = native_text_length;
    if (!c->ops.resolve) c->ops.resolve = native_resolve;
    return 1;
}
int w16ui_send(struct w16ui *c, const struct w16ui_message *m, WNDPROC procedure, int post, uint32_t *result) {
    struct w16ui_scope scope;
    uintptr_t target = (uintptr_t)procedure;
    if (!target && m->message >= 0x400) {
        uintptr_t native;
        if (!w16ui_handle32(c,W16UI_WINDOW,m->hwnd,&native)) return 0;
        target = (uintptr_t)(uint32_t)GetWindowLongA((HWND)native,-4);
    }
    unsigned control=w16ui_control32(c,target,m->message);
    if(control==0xbc || control==0xbd) {
        if(post)return w16ui_fail(c,1159,"win16-post-edit-buffer");
        uintptr_t hwnd;uint16_t local=m->wparam;
        if(!w16ui_handle32(c,W16UI_WINDOW,m->hwnd,&hwnd))return 0;
        if(!c->ops.edit_handle || !c->ops.edit_handle(c->opaque,hwnd,control==0xbc,&local))
            return w16ui_fail(c,6,"win16-edit-local-handle");
        if(result)*result=control==0xbd?local:0;
        return 1;
    }
    if (!w16ui_begin(c,&scope,m,target,post)) return 0;
    if (scope.declined) {   /* win16fix: messages.c prepare(): not deliverable from 16-bit code */
        w16ui_cancel(c,&scope);
        if (result) *result = 0;
        return 1;
    }
    struct w16ui_call *a = &scope.call;
    intptr_t value;
    if (post) {
        if(c->ops.post_allowed && !c->ops.post_allowed(c->opaque,(uintptr_t)a->hwnd)) {
            w16ui_dde_posted(c,a,0);
            w16ui_cancel(c,&scope);
            w16ui_fail(c,1816,"win16-task-queue-full");
            if(result)*result=0;
            return 1;
        }
        value = PostMessageA(a->hwnd,a->message,a->wparam,a->lparam);
        w16ui_dde_posted(c,a,value!=0);
    }
    else if (procedure) value = CallWindowProcA(procedure,a->hwnd,a->message,a->wparam,a->lparam);
    else value = SendMessageA(a->hwnd,a->message,a->wparam,a->lparam);
    return w16ui_finish(c,&scope,value,result);
}
int w16ui_dispatch(struct w16ui *c,const struct w16_msg *m,uint32_t *result) {
    struct w16ui_scope scope;
    const struct w16ui_message input={m->hwnd,m->message,m->wparam,m->lparam};
    uintptr_t target=0;
    if(m->message>=0x400) {
        uintptr_t hwnd;
        if(!w16ui_handle32(c,W16UI_WINDOW,m->hwnd,&hwnd))return 0;
        target=(uint32_t)GetWindowLongA((HWND)hwnd,-4);
    }
    /* A dispatched DDE message was posted: its ACK lParam is packed. */
    c->dde_dispatch=1;int begun=w16ui_begin(c,&scope,&input,target,0);c->dde_dispatch=0;
    if(!begun)return 0;
    if(scope.declined){w16ui_cancel(c,&scope);if(result)*result=0;return 1;}   /* win16fix */
    struct w16ui_call *a=&scope.call;
    MSG native={a->hwnd,a->message,a->wparam,a->lparam,m->time,{m->point.x,m->point.y}};
    intptr_t value=DispatchMessageA(&native);
    return w16ui_finish(c,&scope,value,result);
}
int w16ui_get_message(struct w16ui *c, uint32_t output, uint16_t hwnd, uint16_t first,
                     uint16_t last, unsigned flags, int peek, void (*yield)(void *), int *result) {
    uintptr_t native;
    MSG msg;
    if (c->dying || !c->ops.write || !w16ui_handle32(c,W16UI_WINDOW,hwnd,&native)) return 0;
    int ret;
again:
    ret = peek ? PeekMessageA(&msg,(HWND)native,first,last,flags) : GetMessageA(&msg,(HWND)native,first,last);
    if(ret>0 && !msg.hwnd && msg.message==W16UI_WAKE_MESSAGE && msg.wParam==W16UI_WAKE_PARAM && !msg.lParam) {
        if(peek && !(flags&1))PeekMessageA(&msg,0,W16UI_WAKE_MESSAGE,W16UI_WAKE_MESSAGE,1);
        if(c->ops.poll && !c->ops.poll(c->opaque))return 0;
        /* fx-win16beta round 2: the wake of a task that must end (TOOLHELP TerminateApp) or escape returns to the host */
        if(c->ops.escaping && c->ops.escaping(c->opaque))return w16ui_fail(c,50,"win16-callback-escaped");
        goto again;
    }
    if (ret < 0) return w16ui_fail(c,GetLastError(),"win16-getmessage-backend");
    if (peek && !ret) {
        if (!(flags & 2) && yield) yield(c->opaque); /* PM_NOYIELD */
        *result = 0;
        return 1;
    }
    /* win16fix: a Win32-only message (a wheel, a layout or device change broadcast)
     * is removed and passed over, never a failure of GetMessage/PeekMessage. */
    if (ret > 0 && !w16ui_deliverable16(msg.message)) {
        if (peek && !(flags & 1)) PeekMessageA(&msg,msg.hwnd,msg.message,msg.message,1);
        goto again;
    }
    struct w16ui_call call = {msg.hwnd,msg.message,msg.wParam,msg.lParam};
    struct w16ui_message converted;
    if (!w16ui_pack16(c,&call,&converted)) return 0;
    if(!peek || (flags&1))w16ui_dde_dequeue(c,&call);
    struct w16_msg guest = {converted.hwnd,converted.message,converted.wparam,converted.lparam,
        msg.time,{(int16_t)msg.pt.x,(int16_t)msg.pt.y}};
    if (sizeof(guest) > 65536u-(output&0xffffu) || !c->ops.write(c->opaque,output,&guest,sizeof(guest)))
        return w16ui_fail(c,487,"win16-msg-output");
    *result = ret;
    return 1;
}

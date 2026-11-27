/* Per-instance MCI broker: native channel, USER owner-thread dispatch.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/user32.h>
#include <ciuki/abi.h>
#include "media.h"
extern HANDLE W32API GetModuleHandleA(const char *);
extern void W32API ExitProcess(uint32_t);
extern HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *,DWORD,DWORD(W32API *)(void *),void *,DWORD,DWORD *);
extern HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *,BOOL,BOOL,const char *);
extern BOOL W32API SetEvent(HANDLE);
extern uint32_t W32API mciSendCommandA(uint32_t,uint32_t,uint32_t,uintptr_t);
extern void W32API CiukiMediaActive(uint32_t);
static HWND window;
static HANDLE consumed;
static struct ciuki_message incoming;
static struct mp_session session;
static int native(uint32_t n,uintptr_t a,uintptr_t b,uintptr_t c)
{
    int r;__asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c):"memory","cc");return r;  /* l10n-ignore */
}
static uint32_t send(void *ctx,uint32_t id,uint32_t msg,uint32_t flags,void *p)
{ (void)ctx;return mciSendCommandA(id,msg,flags,(uintptr_t)p); }
static DWORD W32API receiver(void *ctx)
{
    (void)ctx;uint32_t peer=0;
    for(;;){
        int n=native(CIUKI_SYS_CHANNEL_RECV,3,(uintptr_t)&incoming,0);
        if(n!=1){PostMessageA(window,WM_CLOSE,0,0);return 0;}
        if(incoming.fd_count || incoming.length!=sizeof(struct mp_request) ||
           (peer && peer!=incoming.sender_pid)){PostMessageA(window,WM_CLOSE,0,0);return 0;}
        peer=incoming.sender_pid;
        if(!PostMessageA(window,0x8001,0,0))return 0;
        if(WaitForSingleObject(consumed,0xffffffffu))return 0;
    }
}
static LRESULT W32API procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp)
{
    if(msg==0x8001){
        struct mp_request *q=(void *)incoming.data;struct mp_reply r;
        CiukiMediaActive(1);
        mp_session_command(&session,q,&r);
        CiukiMediaActive(r.mode==MP_PLAYING);
        struct ciuki_message reply={.length=sizeof(r)};
        unsigned char *d=reply.data,*s=(void *)&r;
        for(unsigned i=0;i<sizeof(r);i++)d[i]=s[i];
        int sent=native(CIUKI_SYS_CHANNEL_SEND,3,(uintptr_t)&reply,0);
        uint32_t operation=q->operation;
        SetEvent(consumed);
        if(operation==MP_CLOSE || sent<0)PostMessageA(h,WM_CLOSE,0,0);
        return 0;
    }
    if(msg==WM_CLOSE){
        CiukiMediaActive(1);
        struct mp_request q={.version=1,.operation=MP_CLOSE};struct mp_reply r;
        mp_session_command(&session,&q,&r);DestroyWindow(h);return 0;
    }
    if(msg==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcA(h,msg,wp,lp);
}
void W32API entry(void)
{
    HANDLE instance=GetModuleHandleA(0);
    WNDCLASSA wc={.lpfnWndProc=procedure,.hInstance=instance,.lpszClassName="CiukiMediaBroker"};
    if(!RegisterClassA(&wc))ExitProcess(1);
    window=CreateWindowExA(0,wc.lpszClassName,"Media Player",0,0,0,1,1,0,0,instance,0);  /* l10n-ignore: hidden broker window */
    consumed=CreateEventA(0,0,0,0);session.command=send;
    CiukiMediaActive(0);
    if(!window || !consumed || !CreateThread(0,65536,receiver,0,0,0))ExitProcess(1);
    MSG m;while(GetMessageA(&m,0,0,0)>0){TranslateMessage(&m);DispatchMessageA(&m);}
    ExitProcess(0);
}

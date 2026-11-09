/* One private PE process per native Control Panel request. Drivers execute
 * on this Win32 owner thread, including their modal configuration dialogs.
 * SPDX-License-Identifier: MIT */
#include <w32/user32.h>
#include <ciuki/abi.h>
#include "codecs.h"
extern HANDLE W32API GetModuleHandleA(const char *);
extern void W32API ExitProcess(uint32_t);
static struct cpc_result result;
static int native(uint32_t n,uintptr_t a,uintptr_t b,uintptr_t c){int r;__asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c):"memory","cc");return r;} /* l10n-ignore: inline asm and hidden window name */
static LRESULT W32API procedure(HWND h,UINT m,WPARAM w,LPARAM l){return DefWindowProcA(h,m,w,l);}
void W32API entry(void){
    struct ciuki_message m;struct cpc_request q;uint32_t peer=0;
    for(unsigned part=0;part<CPC_REQUEST_FRAGMENTS;part++){
        if(native(CIUKI_SYS_CHANNEL_RECV,3,(uintptr_t)&m,0)!=1 || m.fd_count ||
           (part && m.sender_pid!=peer) || !cpc_request_fragment(&q,part,m.data,m.length))ExitProcess(1);
        peer=m.sender_pid;
    }
    HANDLE instance=GetModuleHandleA(0);
    WNDCLASSA wc={.lpfnWndProc=procedure,.hInstance=instance,.lpszClassName="CiukiCodecProperties"};
    if(!RegisterClassA(&wc))ExitProcess(1);
    HWND owner=CreateWindowExA(0,wc.lpszClassName,"Multimedia Codecs",0,0,0,1,1,0,0,instance,0); /* l10n-ignore: inline asm and hidden window name */
    if(!owner)ExitProcess(1);
    cpc_execute(&q,&result,(uintptr_t)owner);
    if(!result.count){result.rows[0]=(struct cpc_row){.version=1,.serial=q.serial,.error=result.error,.flags=result.flags};}
    unsigned count=result.count?result.count:1;
    for(unsigned i=0;i<count;i++){
        struct ciuki_message reply={.length=sizeof(struct cpc_row)};
        for(unsigned n=0;n<sizeof(struct cpc_row);n++)reply.data[n]=((unsigned char *)&result.rows[i])[n];
        if(native(CIUKI_SYS_CHANNEL_SEND,3,(uintptr_t)&reply,0)<0)break;
    }
    DestroyWindow(owner);ExitProcess(0);
}

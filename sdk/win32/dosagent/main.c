/* fx-dosfromwin: /System/Win32/dosagent.exe, the process a Win32 or Win16
 * caller holds for an MS-DOS program (Windows 98's WINOLDAP role, Wine's
 * winevdm). It names the program, its arguments, the caller's current
 * directory, show state and (when the caller redirected them to pipes) its
 * standard descriptors to the desktop (DESK_DOS_RUN), which opens the DOS
 * window; it answers the desktop's PINGs and exits with the program's exit
 * code when that window's DOS Box ends. agent.h holds the rules.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shell.h>
#include <w32/console.h>
#include <w32/services.h>
#include <ciuki/w32_transport.h>
#include "agent.h"
extern char *W32API GetCommandLineA(void);
extern DWORD W32API GetCurrentDirectoryA(DWORD,char *);
extern DWORD W32API GetShortPathNameA(const char *,char *,DWORD);
extern void W32API GetStartupInfoA(struct shell_startup *);
extern HANDLE W32API GetStdHandle(DWORD);
extern void W32API ExitProcess(DWORD);
static uint32_t native(uint32_t op,uint32_t a,uint32_t b,uint32_t c)
{
    uint32_t result;
    __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
        : "=a"(result) : "a"(op),"b"(a),"c"(b),"d"(c),"S"(0),"D"(0) : "memory","cc");
    return result;
}
#define PTR(p) ((uint32_t)(uintptr_t)(p))
static int native_fd(HANDLE h)
{
    uint32_t v=(uint32_t)(uintptr_t)h;
    if(v<W32_NATIVE_STD_BASE || (v-W32_NATIVE_STD_BASE)%4 || (v-W32_NATIVE_STD_BASE)/4>=W32_NATIVE_FD_MAX)return -1;
    return (int)((v-W32_NATIVE_STD_BASE)/4);
}
static void ascii_path(char *path,unsigned cap)
{
    /* A long or non-ASCII name goes to the desktop as its 8.3 alias. */
    int plain=dosagent_len(path)<=96;
    for(const char *q=path;*q;q++)if((unsigned char)*q<32 || (unsigned char)*q>126)plain=0;
    if(plain)return;
    char alias[DOSAGENT_PATH];DWORD n=GetShortPathNameA(path,alias,sizeof(alias));
    if(n && n<sizeof(alias) && n<cap){for(DWORD i=0;i<=n;i++)path[i]=alias[i];}
}
static void finish(const char *why,uint32_t code)
{
    w32_diag("dosagent",why,code==255 ? "failed" : "ended");
    ExitProcess(code);
}
void W32API entry(void)
{
    static struct dosagent_request request;
    int error=dosagent_parse(GetCommandLineA(),&request);
    if(error)finish(error==DOSAGENT_TOO_LONG ? "command-line-too-long" : "command-line",255);
    DWORD n=GetCurrentDirectoryA(sizeof(request.directory),request.directory);
    if(!n || n>=sizeof(request.directory))request.directory[0]=0;
    if(!(request.flags&DESK_DOS_RUN_SHELL))ascii_path(request.program,sizeof(request.program));
    ascii_path(request.directory,sizeof(request.directory));
    struct shell_startup startup={.size=sizeof(startup)};GetStartupInfoA(&startup);
    request.show=dosagent_show(startup.flags,startup.show);
    /* Standard input and output on the caller's pipes (STARTF_USESTDHANDLES
     * over native descriptors, or a console parent's shared ones): the DOS
     * program reads and writes them (Microsoft KB Q150956: Windows 95 lets
     * an MS-DOS child inherit redirected standard handles). */
    int fds[3]={native_fd(GetStdHandle((DWORD)-10)),native_fd(GetStdHandle((DWORD)-11)),native_fd(GetStdHandle((DWORD)-12))};
    if(fds[2]<0)fds[2]=fds[1];
    if(fds[0]>=0 && fds[1]>=0)request.flags|=DESK_DOS_RUN_STDIO;
    struct ciuki_w32_service_args service={.header={1,sizeof(service),W32_SERVICE,0},.action=W32_SVC_CONNECT,.service=W32_SERVICE_DESKTOP};
    if(w32_ciuki_call(&service,sizeof(service)) || service.error || !service.result)finish("desktop-connect",255);
    int channel=(int)service.endpoint;
    static struct ciuki_message m;
    for(unsigned i=0;i<sizeof(m);i++)((uint8_t *)&m)[i]=0;
    m.length=dosagent_hello(m.data);
    if((int32_t)native(CIUKI_SYS_CHANNEL_SEND,(uint32_t)channel,PTR(&m),0)<0)finish("desktop-hello",255);
    const uint32_t serial=1;
    for(unsigned i=0;i<sizeof(m);i++)((uint8_t *)&m)[i]=0;
    m.length=dosagent_message(&request,serial,m.data);
    if(!m.length)finish("request-too-long",255);
    if(request.flags&DESK_DOS_RUN_STDIO){m.fd_count=3;for(unsigned i=0;i<3;i++)m.fds[i]=fds[i];}
    if((int32_t)native(CIUKI_SYS_CHANNEL_SEND,(uint32_t)channel,PTR(&m),0)<0)finish("desktop-request",255);
    int started=0;
    for(;;){
        static struct ciuki_message in;
        int32_t got=(int32_t)native(CIUKI_SYS_CHANNEL_RECV,(uint32_t)channel,PTR(&in),0);
        if(got==-4)continue;                                   /* EINTR */
        if(got<=0)finish(started ? "desktop-gone" : "desktop-closed",255);
        for(unsigned i=0;i<in.fd_count && i<4;i++)if(in.fds[i]>=0)native(CIUKI_SYS_CLOSE,(uint32_t)in.fds[i],0,0);
        int32_t value=0;int kind=dosagent_reply(in.data,in.length,serial,&value);
        if(kind==3) {
            for(unsigned i=0;i<sizeof(m);i++)((uint8_t *)&m)[i]=0;
            m.length=8;m.data[0]=DESK_SHELL_VERSION;m.data[1]=DESK_PONG;dosagent_put32(m.data+4,(uint32_t)value);
            native(CIUKI_SYS_CHANNEL_SEND,(uint32_t)channel,PTR(&m),1);
        } else if(kind==1) {
            if(value<=0)finish("dos-window-refused",255);
            started=1;
        } else if(kind==2) finish("program",dosagent_exit_code(value));
    }
}

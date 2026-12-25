/* Authored Winsock completeness probe; no commercial client required.
 * SPDX-License-Identifier: MIT */
#include "winsock2.h"
#include "wsipx.h"
#include "wsnwlink.h"
#include "winuser.h"
#include "common.h"
static void exports(void)
{
    HMODULE old=LoadLibraryA("wsock32.dll"),new=LoadLibraryA("ws2_32.dll");
    static const char *names[]={"WSAAsyncSelect","WSAAsyncGetHostByAddr","WSAAsyncGetHostByName",
        "WSAAsyncGetProtoByNumber","WSAAsyncGetProtoByName","WSAAsyncGetServByPort","WSAAsyncGetServByName",
        "WSACancelAsyncRequest","WSASetBlockingHook","WSAUnhookBlockingHook","WSAGetLastError","WSASetLastError",
        "WSACancelBlockingCall","WSAIsBlocking","WSAStartup","WSACleanup"};
    require(old && new,"FAIL Winsock DLL load\r\n");
    for(unsigned i=0;i<16;i++) {
        FARPROC p=GetProcAddress(old,names[i]);
        require(p && p==GetProcAddress(old,(const char *)(uintptr_t)(101+i)) &&
            p==GetProcAddress(new,names[i]) && p==GetProcAddress(new,(const char *)(uintptr_t)(101+i)),"FAIL Winsock name/ordinal/shared forwarding\r\n");
    }
}
static void catalogue(void)
{
    WSAPROTOCOL_INFOA records[5];DWORD bytes=0;
    require(WSAEnumProtocolsA(NULL,NULL,&bytes)==SOCKET_ERROR && WSAGetLastError()==WSAENOBUFS && bytes==sizeof(records),"FAIL protocol size query\r\n");
    require(WSAEnumProtocolsA(NULL,records,&bytes)==5,"FAIL protocol enumeration\r\n");
    for(unsigned i=0;i<5;i++) {
        WSAPROTOCOL_INFOA *p=&records[i];
        require(!(p->dwServiceFlags1&(XP1_QOS_SUPPORTED|XP1_SUPPORT_MULTIPOINT)) && p->ProtocolChain.ChainLen==1,"FAIL protocol capabilities\r\n");
        SOCKET listener=WSASocketA(FROM_PROTOCOL_INFO,FROM_PROTOCOL_INFO,FROM_PROTOCOL_INFO,p,0,WSA_FLAG_OVERLAPPED);
        SOCKET sender=WSASocketA(FROM_PROTOCOL_INFO,FROM_PROTOCOL_INFO,FROM_PROTOCOL_INFO,p,0,0),receiver=listener;
        require(listener!=INVALID_SOCKET && sender!=INVALID_SOCKET,"FAIL protocol-info creation\r\n");
        union { SOCKADDR_IN ip;SOCKADDR_IPX ipx; } a;memset(&a,0,sizeof(a));
        a.ip.sin_family=(short)p->iAddressFamily;if(p->iAddressFamily==AF_INET)a.ip.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        require(!bind(listener,(SOCKADDR *)&a,p->iMinSockAddr),"FAIL catalogue bind\r\n");
        int n=sizeof(a);require(!getsockname(listener,(SOCKADDR *)&a,&n),"FAIL catalogue address\r\n");
        if(p->iSocketType==SOCK_DGRAM)require(sendto(sender,"catalog",7,0,(SOCKADDR *)&a,n)==7,"FAIL catalogue datagram send\r\n");
        else {
            require(!listen(listener,1) && !connect(sender,(SOCKADDR *)&a,n),"FAIL catalogue connection\r\n");
            receiver=accept(listener,NULL,NULL);require(receiver!=INVALID_SOCKET && send(sender,"catalog",7,0)==7,"FAIL catalogue stream send\r\n");
        }
        char text[16];require(recv(receiver,text,sizeof(text),0)==7 && !memcmp(text,"catalog",7),"FAIL catalogue receive\r\n");
        if(p->iAddressFamily==AF_IPX && p->iSocketType!=SOCK_DGRAM) {
            struct linger zero={1,0};require(!setsockopt(sender,SOL_SOCKET,SO_LINGER,(char *)&zero,sizeof(zero)) &&
                !setsockopt(receiver,SOL_SOCKET,SO_LINGER,(char *)&zero,sizeof(zero)),"FAIL SPX close policy\r\n");
        }
        require(!closesocket(sender) && !closesocket(receiver) && (receiver==listener || !closesocket(listener)),"FAIL catalogue close\r\n");
    }
    records[0].ProviderId.Data1^=1;
    require(WSASocketA(-1,-1,-1,records,0,0)==INVALID_SOCKET && WSAGetLastError()==WSAEINVAL,"FAIL fabricated provider rejection\r\n");
    log_line("PASS WINSOCK catalogue traffic TCP UDP IPX SPX\r\n");
}
static void wide_catalogue(void)
{
    WSAPROTOCOL_INFOW p[1];int filter[]={IPPROTO_UDP,0};DWORD bytes=sizeof(p);
    require(WSAEnumProtocolsW(filter,p,&bytes)==1 && bytes==sizeof(p) && p[0].iProtocol==IPPROTO_UDP && p[0].szProtocol[0]=='C',"FAIL wide catalogue/filter\r\n");
    SOCKET s=WSASocketW(-1,-1,-1,p,0,0);require(s!=INVALID_SOCKET && !closesocket(s),"FAIL wide protocol-info creation\r\n");
}
static void options(void)
{
    SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);require(s!=INVALID_SOCKET,"FAIL options socket\r\n");
    const int options[]={SO_SNDBUF,SO_RCVBUF,SO_KEEPALIVE};
    for(unsigned i=0;i<3;i++) {
        int v=i==2?1:8192,n=sizeof(v);require(!setsockopt(s,SOL_SOCKET,options[i],(char *)&v,n),"FAIL game option set\r\n");
        /* The fixed effective budgets (src/kernel/net/lwip/sockets.c): SO_SNDBUF is TCP_SND_BUF (11680),
         * SO_RCVBUF the receive window TCP_WND (65535 since fx-acc26), as tests/host/lwip/winsock_suite.inc. */
        v=0;require(!getsockopt(s,SOL_SOCKET,options[i],(char *)&v,&n) && v==(i==2?1:i==0?11680:65535),"FAIL effective option budget\r\n");
    }
    struct linger a={1,1},b={0};int n=sizeof(b);
    require(!setsockopt(s,SOL_SOCKET,SO_LINGER,(char *)&a,sizeof(a)) && !getsockopt(s,SOL_SOCKET,SO_LINGER,(char *)&b,&n) &&
        b.l_onoff==1 && b.l_linger==1 && n==4,"FAIL Winsock linger layout\r\n");
    require(!closesocket(s),"FAIL option close\r\n");
}
static DWORD WINAPI resolver(void *unused)
{
    (void)unused;struct hostent *h=gethostbyname("127.0.0.2");
    return !h || h->h_addrtype!=AF_INET || (unsigned char)h->h_addr_list[0][3]!=2;
}
static void churn(void)
{
    for(unsigned i=0;i<96;i++) {
        HANDLE t=CreateThread(NULL,0,resolver,NULL,0,NULL);DWORD code=1;
        require(t && WaitForSingleObject(t,5000)==WAIT_OBJECT_0 && GetExitCodeThread(t,&code) && !code && CloseHandle(t),"FAIL resolver worker churn\r\n");
    }
    log_line("PASS WINSOCK resolver thread churn 96\r\n");
}
static BOOL WINAPI cancel_hook(void)
{
    require(WSAIsBlocking(),"FAIL hook blocking ownership\r\n");
    require(socket(AF_INET,SOCK_DGRAM,0)==INVALID_SOCKET && WSAGetLastError()==WSAEINPROGRESS,"FAIL hook reentrancy\r\n");
    require(!WSACancelBlockingCall(),"FAIL hook cancellation\r\n");return FALSE;
}
struct job { SOCKET socket;unsigned kind;volatile LONG blocked;int result,error;HANDLE self_handle; };
static struct job jobs[4];static DWORD job_tls;
static BOOL WINAPI wait_hook(void)
{ struct job *j=TlsGetValue(job_tls);if(j)InterlockedExchange(&j->blocked,1);return FALSE; }
static DWORD WINAPI blocked_call(void *arg)
{
    struct job *j=arg;TlsSetValue(job_tls,j);WSASetBlockingHook((FARPROC)wait_hook);char b;
    if(!j->kind)j->result=recv(j->socket,&b,1,0);
    if(j->kind==1)j->result=(int)accept(j->socket,NULL,NULL);
    if(j->kind==2) {
        SOCKADDR_IPX peer;memset(&peer,0,sizeof(peer));peer.sa_family=AF_IPX;peer.sa_nodenum[0]=2;peer.sa_nodenum[5]=(char)254;peer.sa_socket=htons(0x4349);
        j->result=connect(j->socket,(SOCKADDR *)&peer,sizeof(peer));
    }
    if(j->kind==3) { fd_set read;FD_ZERO(&read);FD_SET(j->socket,&read);j->result=select(0,&read,NULL,NULL,NULL); }
    j->error=WSAGetLastError();return 0;
}
static void cancellation(void)
{
    HANDLE threads[4];WSADATA data;job_tls=TlsAlloc();require(job_tls!=TLS_OUT_OF_INDEXES,"FAIL cancellation TLS\r\n");
    SOCKET hooked=socket(AF_INET,SOCK_DGRAM,0);SOCKADDR_IN local;memset(&local,0,sizeof(local));local.sin_family=AF_INET;
    require(hooked!=INVALID_SOCKET && !bind(hooked,(SOCKADDR *)&local,sizeof(local)),"FAIL hook socket\r\n");
    FARPROC previous=WSASetBlockingHook((FARPROC)cancel_hook);char b;
    require(previous && recv(hooked,&b,1,0)==SOCKET_ERROR && WSAGetLastError()==WSAEINTR && !WSAIsBlocking(),"FAIL cancelled hook result\r\n");
    require(!WSAUnhookBlockingHook() && !closesocket(hooked),"FAIL hook restore\r\n");
    require(!WSAStartup(MAKEWORD(2,2),&data),"FAIL extra startup reference\r\n");
    for(unsigned i=0;i<4;i++) {
        jobs[i].kind=i;jobs[i].socket=socket(i==2?AF_IPX:AF_INET,i==1 || i==2?SOCK_STREAM:SOCK_DGRAM,i==2?NSPROTO_SPX:0);
        require(jobs[i].socket!=INVALID_SOCKET,"FAIL retained-call socket\r\n");
        if(i!=2)require(!bind(jobs[i].socket,(SOCKADDR *)&local,sizeof(local)),"FAIL retained-call bind\r\n");
        if(i==1)require(!listen(jobs[i].socket,1),"FAIL retained accept listen\r\n");
        threads[i]=CreateThread(NULL,0,blocked_call,&jobs[i],0,NULL);require(threads[i]!=NULL,"FAIL retained-call thread\r\n");
    }
    DWORD start=GetTickCount();unsigned ready;
    do { ready=0;for(unsigned i=0;i<4;i++)ready+=jobs[i].blocked!=0;if(ready<4)Sleep(1); }while(ready<4 && GetTickCount()-start<5000);
    require(ready==4,"FAIL four calls did not block\r\n");
    require(!WSACleanup() && WaitForMultipleObjects(4,threads,FALSE,0)==WAIT_TIMEOUT,"FAIL intermediate cleanup cancelled work\r\n");
    require(!WSACleanup() && !WSAStartup(MAKEWORD(2,2),&data),"FAIL final cleanup/restart\r\n");
    require(WaitForMultipleObjects(4,threads,TRUE,5000)==WAIT_OBJECT_0,"FAIL cleanup did not drain calls\r\n");
    for(unsigned i=0;i<4;i++)require(jobs[i].result==SOCKET_ERROR && jobs[i].error==WSAEINTR && CloseHandle(threads[i]),"FAIL stale call completion\r\n");
    require(TlsFree(job_tls),"FAIL TLS cleanup\r\n");log_line("PASS WINSOCK blocked recv accept connect select cleanup restart\r\n");
}
static void terminated_calls(void)
{
    WSADATA data;job_tls=TlsAlloc();require(job_tls!=TLS_OUT_OF_INDEXES,"FAIL termination TLS\r\n");
    for(unsigned i=0;i<4;i++) {
        struct job *j=&jobs[i];memset(j,0,sizeof(*j));j->kind=i;
        j->socket=socket(i==2?AF_IPX:AF_INET,i==1 || i==2?SOCK_STREAM:SOCK_DGRAM,i==2?NSPROTO_SPX:0);
        SOCKADDR_IN local;memset(&local,0,sizeof(local));local.sin_family=AF_INET;
        require(j->socket!=INVALID_SOCKET,"FAIL terminated-call socket\r\n");
        if(i!=2)require(!bind(j->socket,(SOCKADDR *)&local,sizeof(local)),"FAIL terminated-call bind\r\n");
        if(i==1)require(!listen(j->socket,1),"FAIL terminated-call listen\r\n");
        HANDLE t=CreateThread(NULL,0,blocked_call,j,0,NULL);require(t!=NULL,"FAIL terminated-call thread\r\n");
        DWORD start=GetTickCount();while(!j->blocked && GetTickCount()-start<5000)Sleep(1);
        require(j->blocked!=0,"FAIL terminated call did not block\r\n");Sleep(20);
        require(TerminateThread(t,42) && WaitForSingleObject(t,5000)==WAIT_OBJECT_0 && CloseHandle(t),"FAIL blocked worker termination\r\n");
        require(!WSACleanup() && !WSAStartup(MAKEWORD(2,2),&data),"FAIL terminated worker cleanup/restart\r\n");
    }
    require(TlsFree(job_tls),"FAIL termination TLS cleanup\r\n");
    log_line("PASS WINSOCK terminated recv accept connect select cleanup restart\r\n");
}
static BOOL WINAPI self_terminate_hook(void)
{
    struct job *j=TlsGetValue(job_tls);require(j && WSAIsBlocking(),"FAIL self hook ownership\r\n");
    require(DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&j->self_handle,0,FALSE,DUPLICATE_SAME_ACCESS) &&
        j->self_handle && j->self_handle!=GetCurrentThread(),"FAIL duplicate self handle\r\n");
    InterlockedExchange(&j->blocked,1);TerminateThread(j->self_handle,42);
    require(0,"FAIL self termination returned\r\n");return FALSE;
}
static DWORD WINAPI self_terminated_call(void *arg)
{
    struct job *j=arg;TlsSetValue(job_tls,j);
    require(WSASetBlockingHook((FARPROC)self_terminate_hook)!=NULL,"FAIL self hook install\r\n");
    if(j->kind==4)gethostbyname("self-terminated-winsock.test");
    else { char b;recv(j->socket,&b,1,0); }
    require(0,"FAIL self call did not terminate\r\n");return 1;
}
static void self_terminated_calls(void)
{
    WSADATA data;job_tls=TlsAlloc();require(job_tls!=TLS_OUT_OF_INDEXES,"FAIL self termination TLS\r\n");
    for(unsigned kind=0;kind<=4;kind+=4) {
        struct job j;memset(&j,0,sizeof(j));j.kind=kind;
        if(!kind) {
            SOCKADDR_IN a;memset(&a,0,sizeof(a));a.sin_family=AF_INET;j.socket=socket(AF_INET,SOCK_DGRAM,0);
            require(j.socket!=INVALID_SOCKET && !bind(j.socket,(SOCKADDR *)&a,sizeof(a)),"FAIL self recv socket\r\n");
        }
        HANDLE t=CreateThread(NULL,0,self_terminated_call,&j,0,NULL);DWORD code=0;
        require(t && WaitForSingleObject(t,5000)==WAIT_OBJECT_0 && GetExitCodeThread(t,&code) && code==42 && j.blocked,
            "FAIL real self handle termination\r\n");
        require(CloseHandle(j.self_handle) && CloseHandle(t),"FAIL self handle release\r\n");
        require(!WSACleanup() && !WSAStartup(MAKEWORD(2,2),&data),"FAIL self cleanup restart\r\n");
    }
    require(TlsFree(job_tls),"FAIL self TLS release\r\n");
    log_line("PASS WINSOCK duplicated self handle recv DNS cleanup restart\r\n");
}
static void idle_reset(void)
{
    for(unsigned sent=0;sent<2;sent++) {
        SOCKET l=socket(AF_INET,SOCK_STREAM,0),s=socket(AF_INET,SOCK_STREAM,0);
        SOCKADDR_IN a;memset(&a,0,sizeof(a));a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        require(l!=INVALID_SOCKET && s!=INVALID_SOCKET && !bind(l,(SOCKADDR *)&a,sizeof(a)) && !listen(l,1),"FAIL idle reset listen\r\n");
        int n=sizeof(a);require(!getsockname(l,(SOCKADDR *)&a,&n) && !connect(s,(SOCKADDR *)&a,n),"FAIL idle reset connect\r\n");
        SOCKET peer=accept(l,NULL,NULL);char b;DWORD timeout=2000;
        require(peer!=INVALID_SOCKET && !setsockopt(peer,SOL_SOCKET,SO_RCVTIMEO,(char *)&timeout,sizeof(timeout)),"FAIL idle reset peer\r\n");
        if(sent) { require(send(s,"a",1,0)==1 && recv(peer,&b,1,0)==1,"FAIL idle reset data\r\n");Sleep(500); }
        struct linger zero={1,0};require(!setsockopt(s,SOL_SOCKET,SO_LINGER,(char *)&zero,sizeof(zero)) && !closesocket(s),"FAIL idle abortive close\r\n");
        require(recv(peer,&b,1,0)==SOCKET_ERROR && WSAGetLastError()==WSAECONNRESET,"FAIL idle close became EOF\r\n");
        require(!closesocket(peer) && !closesocket(l),"FAIL idle reset release\r\n");
    }
    log_line("PASS WINSOCK idle and acknowledged abortive reset\r\n");
}
static volatile unsigned completions;static WPARAM completion_token;static LPARAM completion_payload;
static LRESULT CALLBACK window_proc(HWND w,UINT m,WPARAM p,LPARAM l)
{ if(m==WM_USER+1) { completions++;completion_token=p;completion_payload=l;return 0; }return DefWindowProcA(w,m,p,l); }
static void pump(DWORD ms)
{ DWORD start=GetTickCount();do { MSG m;while(PeekMessageA(&m,NULL,0,0,PM_REMOVE)) { TranslateMessage(&m);DispatchMessageA(&m); }Sleep(1); }while(GetTickCount()-start<ms); }
static void asynchronous(void)
{
    WNDCLASSA c;memset(&c,0,sizeof(c));c.lpfnWndProc=window_proc;c.lpszClassName="CiukiWinsockProbe";c.hInstance=GetModuleHandleA(NULL);
    require(RegisterClassA(&c)!=0,"FAIL async window class\r\n");
    HWND w=CreateWindowExA(0,c.lpszClassName,"Winsock probe",0,0,0,32,32,NULL,NULL,c.hInstance,NULL);require(w!=NULL,"FAIL async window\r\n");
    char buffer[1025];ULONG ip=htonl(INADDR_LOOPBACK);
    for(unsigned i=0;i<5;i++) {
        HANDLE token;unsigned before=completions;
        if(!i)token=WSAAsyncGetHostByAddr(w,WM_USER+1,(char *)&ip,4,AF_INET,buffer+1,1024);
        else if(i==1)token=WSAAsyncGetProtoByNumber(w,WM_USER+1,6,buffer+1,1024);
        else if(i==2)token=WSAAsyncGetProtoByName(w,WM_USER+1,"udp",buffer+1,1024);
        else if(i==3)token=WSAAsyncGetServByPort(w,WM_USER+1,htons(53),"udp",buffer+1,1024);
        else token=WSAAsyncGetServByName(w,WM_USER+1,"http","tcp",buffer+1,1024);
        require(token!=NULL,"FAIL async admission\r\n");
        DWORD start=GetTickCount();while(completions==before && GetTickCount()-start<5000)pump(1);
        require(completions==before+1 && completion_token==(WPARAM)token && !HIWORD(completion_payload) && LOWORD(completion_payload)>0,"FAIL async completion payload\r\n");
    }
    require(DestroyWindow(w),"FAIL async window destruction\r\n");
    log_line("PASS WINSOCK legacy async message pump\r\n");
}
int WINAPI entry(void)
{
    WSADATA data;exports();require(!WSAStartup(MAKEWORD(2,2),&data),"FAIL startup\r\n");
    options();catalogue();wide_catalogue();churn();asynchronous();idle_reset();cancellation();terminated_calls();self_terminated_calls();
    require(!WSACleanup(),"FAIL final cleanup\r\n");
    log_line("PASS WINSOCK beta completeness\r\n");ExitProcess(0);return 0;
}

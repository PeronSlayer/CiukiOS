#include <sys/stat.h>
/* Included by the existing production USER/kernel-queue harness. */
#include "../../../../apps/w32srv/shell.h"
extern uintptr_t W32API DdeCreateStringHandleA(DWORD,const char *,int);
extern UINT W32API DdeInitializeA(DWORD *,void *(W32API *)(UINT,UINT,void *,uintptr_t,uintptr_t,void *,uintptr_t,uintptr_t),DWORD,DWORD);
extern uintptr_t W32API DdeConnect(DWORD,uintptr_t,uintptr_t,void *);
extern uintptr_t W32API DdeClientTransaction(void *,DWORD,uintptr_t,uintptr_t,UINT,UINT,DWORD,DWORD *);
extern BOOL W32API DdeDisconnect(uintptr_t),DdeUninitialize(DWORD),DdeFreeStringHandle(DWORD,uintptr_t),DdeFreeDataHandle(uintptr_t);
extern DWORD W32API DdeGetData(uintptr_t,void *,DWORD,DWORD);
extern void *W32API DdeAccessData(uintptr_t,DWORD *);
extern BOOL W32API DdeUnaccessData(uintptr_t);
extern LPARAM W32API PackDDElParam(UINT,uintptr_t,uintptr_t);
extern BOOL W32API UnpackDDElParam(UINT,LPARAM,uintptr_t *,uintptr_t *),FreeDDElParam(UINT,LPARAM);
static void *W32API shell_callback(UINT a,UINT b,void *c,uintptr_t d,uintptr_t e,void *f,uintptr_t g,uintptr_t h)
{(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;return 0;}
extern UINT W32API DdeGetLastError(DWORD);
static DWORD dde_modal_ms,dde_modal_instance,dde_modal_other,dde_modal_logs;
static uintptr_t dde_modal_conv,dde_modal_other_conv;
static HWND dde_modal_window;
static unsigned dde_modal_order,dde_modal_nested,dde_modal_pings,dde_modal_sent;
void u32_host_dde_log(const char *line)
{CHECK(strstr(line,"[dde] wait topic=") && strstr(line," ms=") && strstr(line," result="));dde_modal_logs++;}
/* The USER seam waits deterministically; the separate DDE transport test
 * runs the real ntdll nonblocking packet state machine and production server. */
DWORD w32r_exchange_modal(const void *in,DWORD n,void *out,DWORD cap,DWORD *used,int (*pump)(void *),void *context)
{
    DWORD delay=dde_modal_ms;dde_modal_ms=0;
    DWORD started=u32_ticks(),last_ping=0;
    while((DWORD)(u32_ticks()-started)<delay){
        if(!last_ping || (DWORD)(u32_ticks()-last_ping)>=100){
            struct u32_window *w=u32_window(dde_modal_window);CHECK(w);
            UINT token[]={0xdde0+dde_modal_pings++};event(w,DESK_PING,token,1);last_ping=u32_ticks();
        }
        if(pump(context))return 1460;
    }
    return u32_backend.rpc(in,n,out,cap,used);
}
static HWND dde_server;
static unsigned dde_ack,dde_terminated;
static int dde_initiating,session_answer=1,session_ended=-1;
static unsigned session_queries,session_ends;
static char dde_text[4096];
/* G11 WM_POWERBROADCAST: power_deny = the message number that answers
 * BROADCAST_QUERY_DENY, -2 lets DefWindowProc answer. */
static unsigned power_messages;
static int power_deny=-1;
static WPARAM power_wparam;
static LPARAM power_lparam;
static LRESULT W32API shell_client(HWND h,UINT m,WPARAM wp,LPARAM lp)
{
    if(m==0x804au){CHECK(!dde_modal_order);dde_modal_sent++;return 0;}
    if(m==0x8049u){
        CHECK(wp==++dde_modal_order);
        if(wp==1){
            char command[]="[CreateGroup(NestedMustFail)]";DWORD status=99;
            CHECK(!DdeClientTransaction(command,sizeof(command),dde_modal_conv,0,0,0x4050,1000,&status));
            CHECK(!status && DdeGetLastError(dde_modal_instance)==0x400d);
            CHECK(!DdeClientTransaction(command,sizeof(command),dde_modal_other_conv,0,0,0x4050,1000,&status));
            CHECK(DdeGetLastError(dde_modal_other)==0x400d);dde_modal_nested++;
        }
        return 0;
    }
    if(m==0x11){session_queries++;return session_answer || session_queries!=8;}
    if(m==0x218){
        power_messages++;power_wparam=wp;power_lparam=lp;
        if(power_deny==-2)return DefWindowProcA(h,m,wp,lp);
        return power_deny>=0 && power_messages==(unsigned)power_deny ? (LRESULT)0x424D5144 : 1;
    }
    if(m==0x16){session_ends++;session_ended=(int)wp;return 0;}
    if(m==0x3e4){
        if(dde_initiating){dde_server=(HWND)wp;return 0;}
        uintptr_t lo,hi;CHECK(UnpackDDElParam(m,lp,&lo,&hi));dde_ack=(unsigned)lo;
        CHECK(FreeDDElParam(m,lp));return 0;
    }
    if(m==0x3e5){
        uintptr_t lo,hi;CHECK(UnpackDDElParam(m,lp,&lo,&hi));uint8_t *p=GlobalLock((HANDLE)lo);
        CHECK(p && w32_u16(p)==0x3000 && w32_u16(p+2)==1);
        CHECK(strlen((char *)p+4)<sizeof(dde_text));strcpy(dde_text,(char *)p+4);
        GlobalUnlock((HANDLE)lo);GlobalFree((HANDLE)lo);FreeDDElParam(m,lp);return 0;
    }
    if(m==0x3e1){dde_terminated++;return 0;}
    return DefWindowProcA(h,m,wp,lp);
}
static void shell_dispatch(void)
{MSG m;for(unsigned i=0;i<100 && PeekMessageA(&m,0,0,0,1);i++)DispatchMessageA(&m);}
static ATOM shell_atom(const char *name)
{struct w32r_reply r;CHECK(u32_directory(W32R_ATOM_ADD,0,0,0,0,name,0,0,&r,0,0));return (ATOM)r.key;}
static void session_action(unsigned action,unsigned flags,struct w32r_reply *r)
{
    struct {struct w32r_request r;char empty[2];} a={.r={.version=1,.op=W32R_ENDSESSION,.index=action,.flags=flags,.path_bytes=1,.name_bytes=1}};
    size_t used=0;CHECK(!wr_dispatch(&server,99,&a,sizeof(a.r)+2,r,sizeof(*r),&used)&&used==sizeof(*r)&&!r->error);
}
static void power_action(unsigned action,unsigned event,unsigned lparam,struct w32r_reply *r)
{
    struct {struct w32r_request r;char empty[2];} a={.r={.version=1,.op=W32R_ENDSESSION,.index=action,.type=event,.flags=lparam,.path_bytes=1,.name_bytes=1}};
    size_t used=0;CHECK(!wr_dispatch(&server,99,&a,sizeof(a.r)+2,r,sizeof(*r),&used)&&used==sizeof(*r)&&!r->error);
}
static void power_drain(unsigned expected)
{
    struct w32r_reply status;
    for(unsigned i=0;i<570;i++){
        u32_session_pump();ui_kernel_pause(1);
        power_action(W32R_POWER_STATUS,0,0,&status);if(status.key)break;
    }
    CHECK(power_messages==expected);
}
static void shell_clients(const char *directory)
{
    char cwd[1024],path[2048],programs[2048],exe[2200];CHECK(getcwd(cwd,sizeof(cwd)));
    /* directory is relative to the working directory, or absolute (CIUKI_USER32_STATE_ROOT). */
    if(directory[0]=='/')snprintf(path,sizeof(path),"%s",directory);else snprintf(path,sizeof(path),"%s/%s",cwd,directory);
    snprintf(programs,sizeof(programs),"%s/Programs",path);CHECK(!mkdir(programs,0700));
    snprintf(exe,sizeof(exe),"%s/tool.exe",path);FILE *f=fopen(exe,"wb");CHECK(f&&fputs("MZ",f)>=0&&!fclose(f));
    struct ws_fs fs;ws_posix_fs(&fs);struct ws_config config={programs,path};
    struct ws_shell *svc=ws_create(&fs,&config,&server);CHECK(svc);server.shell=svc;server.shell_call=ws_call;server.shell_exit=ws_exit;
    WNDCLASSA cls={.lpfnWndProc=shell_client,.lpszClassName="DDE client"};CHECK(RegisterClassA(&cls));
    HWND client=CreateWindowExA(0,cls.lpszClassName,"",WS_POPUP,0,0,32,32,0,0,0,0);CHECK(client);
    ATOM app=shell_atom("PROGMAN"),topic=shell_atom("PROGMAN");dde_initiating=1;
    SendMessageA((HWND)(uintptr_t)0xffff,0x3e0,(WPARAM)client,(LPARAM)((DWORD)app|((DWORD)topic<<16)));
    dde_initiating=0;CHECK(dde_server);
    DWORD id=0;CHECK(!DdeInitializeA(&id,shell_callback,0x10,0));
    uintptr_t service=DdeCreateStringHandleA(id,"Shell",1004),subject=DdeCreateStringHandleA(id,"AppProperties",1004);
    uintptr_t conv=DdeConnect(id,service,subject,0);CHECK(conv);
    char add[4096];snprintf(add,sizeof(add),"[AddItem(\"%s -arg\",Tool)][DeleteItem(Tool)]",exe);
    const char *commands[]={"[CreateGroup(Test)][ShowGroup(Test,1)]",add,"[Reload(Test)][ExitProgman(0)]","[ReplaceItem(missing)]","[ShowGroup(Test)]","[CreateGroup(\"bad)]","[DeleteGroup(Test)]"};
    const unsigned answers[]={0x8000,0x8000,0x8000,0,0,0,0x8000};
    for(unsigned i=0;i<sizeof(commands)/sizeof(*commands);i++){
        HANDLE block=GlobalAlloc(2,(DWORD)strlen(commands[i])+1);CHECK(block);strcpy(GlobalLock(block),commands[i]);GlobalUnlock(block);
        dde_ack=0xffff;CHECK(PostMessageA(dde_server,0x3e8,(WPARAM)client,(LPARAM)block));shell_dispatch();CHECK(dde_ack==answers[i]);GlobalFree(block);
        DWORD status=0;
        if(i==6){char again[]="[CreateGroup(Test)]";CHECK(DdeClientTransaction(again,sizeof(again),conv,0,0,0x4050,1000,&status));}
        uintptr_t result=DdeClientTransaction((void *)commands[i],(DWORD)strlen(commands[i])+1,conv,0,0,0x4050,1000,&status);
        CHECK((!!result)==(!!answers[i]) && status==answers[i]);
        printf("TRANSCRIPT raw+DDEML command=%s ack=%04x\n",commands[i],answers[i]);
    }
    DWORD status;char create[]="[CreateGroup(Request)]";CHECK(DdeClientTransaction(create,sizeof(create),conv,0,0,0x4050,1000,&status));
    uintptr_t item=DdeCreateStringHandleA(id,"Groups",1004);
    uintptr_t data=DdeClientTransaction(0,0,conv,item,1,0x20b0,1000,&status);CHECK(data && status==0x8000);
    char got[4096];DWORD n=DdeGetData(data,got,sizeof(got),0);CHECK(n && !strcmp(got,"Request\r\n"));DWORD size;
    CHECK(DdeAccessData(data,&size) && size==n && DdeUnaccessData(data));CHECK(DdeFreeDataHandle(data));
    ATOM raw_item=shell_atom("Groups");dde_text[0]=0;CHECK(PostMessageA(dde_server,0x3e6,(WPARAM)client,PackDDElParam(0x3e6,1,raw_item)));shell_dispatch();CHECK(!strcmp(got,dde_text));
    char remove[]="[DeleteGroup(Request)]";CHECK(DdeClientTransaction(remove,sizeof(remove),conv,0,0,0x4050,1000,&status));
    /* Slow service: posted window order and owner-thread pongs continue;
     * reentrancy is task-wide, including a second DDEML instance. */
    dde_modal_instance=id;dde_modal_conv=conv;dde_modal_window=client;
    CHECK(!DdeInitializeA(&dde_modal_other,shell_callback,0x10,0));
    dde_modal_other_conv=DdeConnect(dde_modal_other,service,subject,0);CHECK(dde_modal_other_conv);
    discard();unsigned before_pongs=outgoing_count,logs=dde_modal_logs;
    ui_kernel_switch(1);CHECK(SendNotifyMessageA(client,0x804au,0,0));ui_kernel_switch(0);
    CHECK(PostThreadMessageA(u32_tid(),0x804bu,123,0)); /* must stay for the outer loop */
    CHECK(PostMessageA(client,0x8049u,1,0) && PostMessageA(client,0x8049u,2,0));
    char slow[]="[CreateGroup(Slow)][DeleteGroup(Slow)]";
    dde_modal_ms=600;DWORD began=u32_ticks();
    CHECK(DdeClientTransaction(slow,sizeof(slow),conv,0,0,0x4050,2000,&status));
    CHECK(u32_ticks()-began==600 && dde_modal_order==2 && dde_modal_nested==1 && dde_modal_sent==1 && dde_modal_logs==logs+1);
    MSG thread_message;CHECK(PeekMessageA(&thread_message,(HWND)(intptr_t)-1,0,0,PM_REMOVE));
    CHECK(thread_message.message==0x804bu && thread_message.wParam==123);
    unsigned pongs=0;for(unsigned k=before_pongs;k<outgoing_count;k++)pongs+=outgoing[k].data[1]==DESK_PONG;
    CHECK(pongs==dde_modal_pings && pongs>=6 && !u32_window(client)->ping);
    /* Timeout is retained for EXECUTE and REQUEST, with documented errors. */
    dde_modal_ms=1000;began=u32_ticks();
    CHECK(!DdeClientTransaction(slow,sizeof(slow),conv,0,0,0x4050,20,&status));
    CHECK(u32_ticks()-began==20 && !status && DdeGetLastError(id)==0x4005);
    dde_modal_ms=1000;began=u32_ticks();
    CHECK(!DdeClientTransaction(0,0,conv,item,1,0x20b0,20,&status));
    CHECK(u32_ticks()-began==20 && DdeGetLastError(id)==0x4002);
    CHECK(dde_modal_logs==logs+1); /* same kind suppressed within one second */
    CHECK(DdeDisconnect(dde_modal_other_conv) && DdeUninitialize(dde_modal_other));
    char raw_slow[]="[CreateGroup(RawSlow)][DeleteGroup(RawSlow)]";
    HANDLE raw_block=GlobalAlloc(2,sizeof(raw_slow));CHECK(raw_block);
    strcpy(GlobalLock(raw_block),raw_slow);GlobalUnlock(raw_block);
    before_pongs=outgoing_count;dde_modal_ms=600;began=u32_ticks();dde_ack=0xffff;
    CHECK(PostMessageA(dde_server,0x3e8,(WPARAM)client,(LPARAM)raw_block));shell_dispatch();
    CHECK(dde_ack==0x8000 && u32_ticks()-began==600);GlobalFree(raw_block);
    pongs=0;for(unsigned k=before_pongs;k<outgoing_count;k++)pongs+=outgoing[k].data[1]==DESK_PONG;
    CHECK(pongs>=6 && !u32_window(client)->ping);
    puts("PASS fx-q3resp raw PROGMAN modal: slow service, owner pongs, ordered ACK");
    puts("PASS fx-q3resp DDE modal: slow PROGMAN pongs, posted order, cross-instance reentrancy, execute/request timeouts, diagnostic budget");
    CHECK(DdeDisconnect(conv)&&DdeFreeStringHandle(id,item)&&DdeFreeStringHandle(id,service)&&DdeFreeStringHandle(id,subject)&&DdeUninitialize(id));
    CHECK(PostMessageA(dde_server,0x3e1,(WPARAM)client,0));shell_dispatch();CHECK(dde_terminated==1);
    server.compat_writer_pid=99;wr_client_join(&server,u32_pid());
    HWND more[7];
    for(unsigned i=0;i<7;i++){
        more[i]=CreateWindowExA(0,cls.lpszClassName,"session",WS_POPUP,0,0,32,32,0,0,0,0);CHECK(more[i]);
    }
    /* Notification-driven session delivery on one USER thread. */
    for(unsigned force=0;force<3;force++){
        struct w32r_reply status;session_answer=force==2;session_ended=-1;
        session_queries=session_ends=0;
        u32_session_pump();ui_kernel_pause(20u);u32_session_pump();
        DWORD begin=u32_ticks();
        session_action(W32R_SESSION_BEGIN,force==1?4:0,&status);
        for(unsigned i=0;i<570 && session_ends<8;i++){
            u32_session_pump();ui_kernel_pause(1);
        }
        session_action(W32R_SESSION_STATUS,0,&status);
        CHECK(status.key==(force==0?2u:1u) && session_ended==(force!=0) && session_queries==8 && session_ends==8);
        CHECK(u32_ticks()-begin<=8*2*20u+250u);
        printf("TRACE USER 8 windows query/end case=%u ticks=%u\n",force,u32_ticks()-begin);
        session_action(W32R_SESSION_RESET,0,&status);
    }
    /* Neither repeated pumps nor elapsed idle time cause a session RPC. */
    u32_session_pump();ui_kernel_pause(20u);u32_session_pump();
    unsigned polls=session_polls,allocs=allocation_calls;
    for(unsigned i=0;i<1000;i++)u32_session_pump();
    CHECK(session_polls==polls && allocation_calls==allocs);
    for(unsigned i=0;i<1000;i++){ui_kernel_pause(1);u32_session_pump();}
    CHECK(session_polls==polls && allocation_calls==allocs);
    puts("PASS USER idle zero session RPCs and zero allocations, notified session drain");
    {   /* G11 (docs/design/power-policy.md): WM_POWERBROADCAST on the owning
         * USER thread through the same pump, eight top-level windows. */
        struct w32r_reply status;
        power_messages=0;power_deny=-1;power_action(W32R_POWER_BEGIN,10,0,&status);   /* PBT_APMPOWERSTATUSCHANGE */
        power_drain(8);power_action(W32R_POWER_STATUS,0,0,&status);
        CHECK(status.key==1 && status.count==8 && power_wparam==10 && power_lparam==0);
        power_messages=0;power_deny=3;power_action(W32R_POWER_BEGIN,0,1,&status);    /* PBT_APMQUERYSUSPEND, UI allowed */
        power_drain(3);power_action(W32R_POWER_STATUS,0,0,&status);
        CHECK(status.key==2 && status.count==2 && power_wparam==0 && power_lparam==1);
        power_messages=0;power_deny=-2;power_action(W32R_POWER_BEGIN,0,0,&status);   /* DefWindowProc grants */
        power_drain(8);power_action(W32R_POWER_STATUS,0,0,&status);
        CHECK(status.key==1 && status.count==8);
        power_action(W32R_POWER_RESET,0,0,&status);power_deny=-1;
        puts("PASS USER WM_POWERBROADCAST: every window on its thread, BROADCAST_QUERY_DENY stops a query, DefWindowProc grants");
    }
    for(unsigned i=0;i<7;i++)CHECK(DestroyWindow(more[i]));
    puts("PASS USER owning-thread WM_QUERYENDSESSION WM_ENDSESSION accept veto force");
    CHECK(DestroyWindow(client)&&UnregisterClassA(cls.lpszClassName,0));
    struct w32r_reply r;u32_directory(W32R_ATOM_DELETE,(HWND)(uintptr_t)raw_item,0,0,0,"",0,0,&r,0,0);
    u32_directory(W32R_ATOM_DELETE,(HWND)(uintptr_t)app,0,0,0,"",0,0,&r,0,0);u32_directory(W32R_ATOM_DELETE,(HWND)(uintptr_t)topic,0,0,0,"",0,0,&r,0,0);
    server.shell=NULL;server.shell_call=NULL;server.shell_exit=NULL;ws_destroy(svc);unlink(exe);rmdir(programs);
    puts("PASS PROGMAN raw-message and DDEML clients production USER queues RPC effects");
}

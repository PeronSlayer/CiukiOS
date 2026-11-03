/* Production ntdll packets + w32srv, deterministic slow service.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/ntdll.h>
#include <ciuki/abi.h>
#include "../../../apps/w32srv/registry.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* fx-cdclose: ntdll's transport-lock wait record (server.c). */
void w32_diag(const char *event,const char *module,const char *symbol){(void)event;(void)module;(void)symbol;}
_Thread_local struct w32_teb *w32_model_teb;
extern uint32_t w32_server_exchange_modal(const void *,uint32_t,void *,uint32_t,uint32_t *,int (*)(void *),void *);
static struct wr_server server;
static struct wr_session session={.pid=10};
static struct ciuki_message response;
static uint32_t clock_ms,ready,delay,deadline,effects,pumps,locked,queued,send_blocks,recv_blocks;
static unsigned observed[8];
static uint8_t request[1024];static uint32_t request_bytes;
static int nested,broken,broken_send;
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *p){assert(p&&!locked);locked=1;return 0;}
BOOLEAN W32API RtlTryEnterCriticalSection(RTL_CRITICAL_SECTION *p){assert(p);if(locked)return 0;locked=1;return 1;}
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *p){assert(p&&locked);locked=0;return 0;}
void *W32API RtlAllocateHeap(void *p,ULONG flags,uint32_t n){(void)p;(void)flags;return malloc(n);}
BOOLEAN W32API RtlFreeHeap(void *p,ULONG flags,void *v){(void)p;(void)flags;free(v);return 1;}
static int absent(void *p,const char *n,uint8_t **b,size_t *len){(void)p;(void)n;(void)b;(void)len;return 0;}
static int write_noop(void *p,const char *n,const void *v,size_t len){(void)p;(void)n;(void)v;(void)len;return 0;}
static int patch_noop(void *p,const char *n,size_t at,const void *v,size_t len){(void)at;return write_noop(p,n,v,len);}
static int sync_noop(void *p,const char *n){(void)p;(void)n;return 0;}
static void log_noop(void *p,const char *n){(void)p;(void)n;}
static uint32_t shell(void *p,uint32_t pid,const struct w32r_request *r,const char *path,const char *name,struct w32r_reply *out,uint8_t *bytes,size_t cap)
{
    (void)p;(void)path;(void)name;(void)bytes;(void)cap;
    assert(pid==10 && r->op==W32R_PROGMAN_EXECUTE && session.caller_tid==77);
    assert(effects<8);observed[effects++]=r->index;out->key=0x8000;return 0;
}
uint32_t w32r_host_gate(uint32_t op,uintptr_t a,uintptr_t b,uintptr_t c)
{
    assert(locked);
    if(op==CIUKI_SYS_W32){struct w32r_service *s=(void *)a;s->endpoint=7;s->result=1;return 0;}
    if(op==CIUKI_SYS_FCNTL){assert(a==7);return 8;}
    if(op==CIUKI_SYS_CLOSE){assert(a==8);queued=0;wr_session_close(&session);session.pid=10;return 0;}
    if(op==CIUKI_SYS_SLEEP_MS){clock_ms+=(uint32_t)a;return 0;}
    assert(a==8 && c<=1);
    struct ciuki_message *m=(void *)b;
    if(op==CIUKI_SYS_CHANNEL_SEND){
        if(broken_send){broken_send=0;return (uint32_t)-32;}
        if(send_blocks){send_blocks--;return (uint32_t)-11;}
        assert(!queued && m->length==256 && !m->fd_count);
        struct w32r_packet in,out;memcpy(&in,m->data,256);assert(!wr_packet(&server,&session,&in,&out));
        memset(&response,0,sizeof(response));memcpy(response.data,&out,256);response.length=256;queued=1;
        ready=clock_ms;
        if((in.kind==W32R_BEGIN||in.kind==W32R_WRITE) && in.total==out.offset && session.op==W32R_PROGMAN_EXECUTE){ready+=delay;delay=0;}
        return 0;
    }
    assert(op==CIUKI_SYS_CHANNEL_RECV && queued);
    if(broken){broken=0;return 0;}
    if(clock_ms<ready){recv_blocks++;return (uint32_t)-11;}
    *m=response;queued=0;return 1;
}
static int pump(void *p)
{
    (void)p;pumps++;
    if(nested){
        nested=0;struct w32r_reply out;uint32_t used=99;
        struct w32_teb *caller=w32_model_teb,peer=*caller;peer.ClientId.UniqueThread=(void *)88;
        w32_model_teb=&peer;
        assert(w32_server_exchange(request,request_bytes,&out,sizeof(out),&used)==170 && !used);
        w32_model_teb=caller;used=99;
        assert(w32_server_exchange(request,request_bytes,&out,sizeof(out),&used)==170 && !used);
    }
    if(clock_ms>=deadline)return 1;
    clock_ms++;return clock_ms>=deadline;
}
static void prepare(unsigned id)
{
    memset(request,0,sizeof(request));
    struct w32r_request r={.version=1,.op=W32R_PROGMAN_EXECUTE,.index=id,.path_bytes=601,.name_bytes=1};
    memcpy(request,&r,sizeof(r));memset(request+sizeof(r),'a',600);request_bytes=sizeof(r)+602;
}
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    struct w32_peb peb={.ProcessHeap=(void *)1,.FastPebLock=(void *)2};
    struct w32_teb teb={.ProcessEnvironmentBlock=&peb};teb.ClientId.UniqueThread=(void *)77;w32_model_teb=&teb;
    struct wr_io io={NULL,absent,write_noop,patch_noop,sync_noop,log_noop};assert(wr_init(&server,&io,0));server.shell_call=shell;
    struct w32r_reply out;uint32_t used;
    prepare(1);delay=600;deadline=2000;nested=1;send_blocks=3;
    assert(!w32_server_exchange_modal(request,request_bytes,&out,sizeof(out),&used,pump,NULL));
    assert(used==sizeof(out)&&out.key==0x8000&&effects==1&&observed[0]==1&&clock_ms==603&&pumps>=603&&recv_blocks==600);
    prepare(2);delay=600;deadline=clock_ms+20;
    assert(w32_server_exchange_modal(request,request_bytes,&out,sizeof(out),&used,pump,NULL)==1460 && !used);
    assert(effects==2 && observed[1]==2);
    /* Caller storage expires at timeout; mutate it before the old reply is
     * drained. The old transaction is neither resent nor mistaken for #3. */
    prepare(3);deadline=clock_ms+2000;
    assert(!w32_server_exchange_modal(request,request_bytes,&out,sizeof(out),&used,pump,NULL));
    assert(effects==3 && observed[2]==3 && used==sizeof(out));
    prepare(4);delay=100;deadline=clock_ms+1;
    assert(w32_server_exchange_modal(request,request_bytes,&out,sizeof(out),&used,pump,NULL)==1460);
    prepare(5);assert(!w32_server_exchange(request,request_bytes,&out,sizeof(out),&used));
    assert(effects==5 && observed[3]==4 && observed[4]==5);
    prepare(6);broken=1;deadline=clock_ms+2000;
    assert(w32_server_exchange_modal(request,request_bytes,&out,sizeof(out),&used,pump,NULL)==1062);
    assert(effects==5); /* broken prelude: no execute reached the server */
    prepare(7);assert(!w32_server_exchange(request,request_bytes,&out,sizeof(out),&used) && effects==6 && observed[5]==7);
    prepare(8);broken_send=1;
    assert(!w32_server_exchange(request,request_bytes,&out,sizeof(out),&used) && effects==7 && observed[6]==8);
    wr_session_close(&session);wr_destroy(&server);
    puts("PASS DDE transport: nonblocking send/receive, modal nested RPC busy, exact deadline, detached timeout buffers, ordered drain, no replay, caller TID");
}

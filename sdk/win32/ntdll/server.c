/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/server.h>
#include <w32/ntdll.h>
#include <ciuki/abi.h>
/* Uses the frozen builtin gate, not a Linux host syscall or kernel pointer. */
static uint32_t serial;
static uint32_t endpoint=UINT32_MAX,connected;
/* fx-w32first: the caller TID this connection last announced (W32R_CALLER).
 * w32srv keeps it across transactions, so only a change of calling thread
 * (or a new connection) costs the extra exchange. */
static uint32_t announced;
#ifdef W32_HOST_MODEL
/* Host tests count channel operations per RPC (fx-w32first). */
uint32_t w32_server_packets;
#define COUNT_PACKET() (w32_server_packets++)
#else
#define COUNT_PACKET() ((void)0)
#endif
static uint32_t w32r_gate(uint32_t op,uintptr_t a,uintptr_t b,uintptr_t c) {
#ifdef W32_HOST_MODEL
    extern uint32_t w32r_host_gate(uint32_t,uintptr_t,uintptr_t,uintptr_t) __attribute__((weak));
    return w32r_host_gate?w32r_host_gate(op,a,b,c):(uint32_t)-38;
#else
    uint32_t result;
    __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
        : "=a"(result) : "a"(op),"b"(a),"c"(b),"d"(c),"S"(0),"D"(0) : "memory","cc");
    return result;
#endif
}
#include "registry_broker.h"
static void registry_handles_reset(void);
#include "registry_cache.h"
#include "registry_handles.h"
static void disconnect(void)
{
    if(endpoint!=UINT32_MAX)w32r_gate(CIUKI_SYS_CLOSE,endpoint,0,0);
    endpoint=UINT32_MAX;connected=0;announced=0;
}
/* One ordered channel per process. A timeout detaches the caller's buffers,
 * not the in-flight mutation: finish/drain it before sending the next RPC.
 * No replay, no helper thread, no pointers into an expired modal stack. */
struct pending_rpc {
    uint32_t id,n,cap,at,total,reading,sent,hello,caller,tid;
    uint8_t bytes[];
};
static struct pending_rpc *pending;
static struct w32_teb *active;
static int unsent,modal_active;
static uint32_t transport_lock(RTL_CRITICAL_SECTION *lock,int (*pump)(void *),void *context)
{
    if(__atomic_load_n(&active,__ATOMIC_ACQUIRE)==NtCurrentTeb())return 170;
    /* fx-cdclose: FastPebLock is the loader lock. A wait of about a second
     * here is a lock-order fault (or a stalled transaction), so name it once. */
    unsigned spins=0;
    while(!RtlTryEnterCriticalSection(lock)){
        if(!pump && ++spins==1000)w32_diag("warning","ntdll.dll","server-transport-lock-wait");
        /* A GUI peer may own USER while asking for this channel. It must not
         * sleep on our modal transaction while our pump needs USER back. */
        if(__atomic_load_n(&modal_active,__ATOMIC_ACQUIRE))return 170;
        if(pump){if(pump(context))return 1460;}
        else w32r_gate(CIUKI_SYS_SLEEP_MS,1,0,0);
    }
    return 0;
}
static void retire(void)
{
    if(pending)RtlFreeHeap(NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap,0,pending);
    pending=NULL;
}
static uint32_t start(const void *input,uint32_t n,uint32_t cap,uint32_t hello)
{
    void *heap=NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap;
    pending=RtlAllocateHeap(heap,0,sizeof(*pending)+n+cap);
    if(!pending)return 8;
    w32_fill(pending,0,sizeof(*pending));pending->n=n;pending->cap=cap;pending->hello=hello;
    pending->tid=(uint32_t)(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread;
    pending->id=++serial;if(!pending->id)pending->id=++serial;
    pending->caller=pending->tid && pending->tid==announced;
    w32_copy(pending->bytes,input,n);return 0;
}
static uint32_t progress(int (*pump)(void *),void *context)
{
    struct pending_rpc *p=pending;
    for(;;){
        struct w32r_packet in,out;w32_fill(&in,0,sizeof(in));
        in.version=W32R_PACKET_INLINE;in.id=p->id;in.total=p->reading?p->total:p->n;in.offset=p->at;
        in.kind=p->reading?W32R_READ:p->at?W32R_WRITE:W32R_BEGIN;
        if(!p->caller && p->tid){in.kind=W32R_CALLER;in.total=0;in.offset=p->tid;}
        uint32_t chunk=in.total-p->at;if(chunk>232)chunk=232;
        if(in.kind!=W32R_CALLER && !p->reading)w32_copy(in.bytes,p->bytes+p->at,chunk);
        struct ciuki_message m;w32_fill(&m,0,sizeof(m));m.length=256;w32_copy(m.data,&in,256);
        int32_t r=(int32_t)w32r_gate(p->sent?CIUKI_SYS_CHANNEL_RECV:CIUKI_SYS_CHANNEL_SEND,endpoint,(uintptr_t)&m,pump?1:0);
        if(r>=0)COUNT_PACKET();
        if(r==-11 || r==-4){
            if(pump){if(pump(context))return 1460;}
            else w32r_gate(CIUKI_SYS_SLEEP_MS,1,0,0);
            continue;
        }
        if(r<0 || (p->sent && (r!=1 || m.length!=256 || m.fd_count)))return 1062;
        if(!p->sent){p->sent=1;continue;}
        w32_copy(&out,m.data,256);p->sent=0;
        if(out.version!=in.version || out.id!=in.id || out.kind!=in.kind)return 13;
        if(out.error)return out.error;
        if(in.kind==W32R_CALLER){if(out.offset!=p->tid)return 13;p->caller=1;announced=p->tid;continue;}
        if(out.offset!=p->at+chunk)return 13;
        if(p->reading){
            if(out.total!=p->total)return 13;
            w32_copy(p->bytes+p->n+p->at,out.bytes,chunk);p->at+=chunk;
            if(p->at==p->total)return 0;
        }else{
            p->at+=chunk;
            if(p->at==p->n){
                if(out.total<sizeof(struct w32r_reply) || out.total>p->cap)return 13;
                p->total=out.total;p->reading=1;
                /* fx-w32first: the completing answer carries the first
                 * reply bytes (W32R_PACKET_INLINE); READ only the rest. */
                p->at=out.total<sizeof(out.bytes)?out.total:(uint32_t)sizeof(out.bytes);
                w32_copy(p->bytes+p->n,out.bytes,p->at);
                if(p->at==p->total)return 0;
            }
        }
    }
}
static uint32_t drive(int (*pump)(void *),void *context)
{
    unsent=0;
    uint32_t e=progress(pump,context);
    if(e==1062 && !pending->hello && !pending->reading && !pending->at && !pending->sent)unsent=1;
    if(!e && pending->hello){
        struct w32r_reply reply;w32_copy(&reply,pending->bytes+pending->n,sizeof(reply));
        e=pending->total==sizeof(reply)&&reply.version==1?reply.error:13;
    }
    if(e && e!=1460){retire();disconnect();}
    return e;
}
static uint32_t server_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used,
                               int (*pump)(void *),void *context)
{
    if(!in || !out || !used || n<sizeof(struct w32r_request)+2 || n>W32R_MAX)return 87;
    *used=0;if(cap>W32R_MAX)cap=W32R_MAX;
    /* The modal callback may call ordinary USER APIs. Never interleave their
     * packets with this request or recursively wait on its own channel. */
    if(__atomic_load_n(&active,__ATOMIC_ACQUIRE)==NtCurrentTeb())return 170;
    RTL_CRITICAL_SECTION *lock=NtCurrentTeb()->ProcessEnvironmentBlock->FastPebLock;
    uint32_t e=transport_lock(lock,pump,context);if(e)return e;
    __atomic_store_n(&modal_active,pump!=NULL,__ATOMIC_RELEASE);
    __atomic_store_n(&active,NtCurrentTeb(),__ATOMIC_RELEASE);
    unsigned attempts=0;
    const struct w32r_request *request=in;
    /* fx-xf5: W32R_HIVE goes to the registry broker as the key calls do. */
    /* fx-ndis round 13: the co-installer capture's JOIN/PHASE as well. */
    if(request->op<=W32R_FLUSH || request->op==W32R_COMPAT || request->op==W32R_HIVE || request->op==W32R_DRIVER_CAPTURE)
        {e=registry_handle_exchange(in,n,out,cap,used);goto done;}
    if(pending){
        e=drive(pump,context);if(e)goto done;
        if(pending->hello)connected=1;
        retire();
    }
retry:
    if(!connected){
        struct w32r_service a={.version=1,.size=40,.operation=0x200,.action=2,.service=2};
        e=w32r_gate(CIUKI_SYS_W32,(uintptr_t)&a,sizeof(a),0);
        if(e || a.error || !a.result){e=a.error?a.error:1062;goto done;}
        endpoint=w32r_gate(CIUKI_SYS_FCNTL,a.endpoint,F_DUPFD_CLOEXEC,0);
        if((int32_t)endpoint<0){endpoint=UINT32_MAX;e=8;goto done;}
        struct {struct w32r_request r;char empty[2];} hello={.r={.version=1,.op=W32R_CLIENT,.path_bytes=1,.name_bytes=1}};
        e=start(&hello,sizeof(hello.r)+2,sizeof(struct w32r_reply),1);if(e){disconnect();goto done;}
        e=drive(pump,context);if(e)goto done;
        struct w32r_reply reply;w32_copy(&reply,pending->bytes+pending->n,sizeof(reply));
        e=pending->total==sizeof(reply)&&reply.version==1?reply.error:13;
        retire();if(e){disconnect();goto done;}connected=1;
    }
    e=start(in,n,cap,0);if(e)goto done;
    e=drive(pump,context);if(e){if(unsent && !attempts++){goto retry;}goto done;}
    w32_copy(out,pending->bytes+pending->n,pending->total);*used=pending->total;retire();
done:
    __atomic_store_n(&active,NULL,__ATOMIC_RELEASE);__atomic_store_n(&modal_active,0,__ATOMIC_RELEASE);
    RtlLeaveCriticalSection(lock);return e;
}
uint32_t w32_server_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{return server_exchange(in,n,out,cap,used,NULL,NULL);}
/* fx-xf5 round 3: ADVAPI32's RegLoadKey/RegUnLoadKey request with the open
 * hive file (files[0]) and its log (files[1]; 0: none), Win32 handles of
 * this process, opened with its own rights. They are handed to the broker
 * over this process's REGISTRY link (call 101 CIUKI_SECURITY_SERVICE_FILE,
 * both slots, an empty one cleared) and the W32R_HIVE request follows on the
 * same link under the same transport lock, so no other request of this
 * process comes between; the broker takes them while it serves it. */
uint32_t w32_registry_hive_exchange(const uint32_t files[2],const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    if(!files||!in||!out||!used||n<sizeof(struct w32r_request)+2||n>W32R_MAX||((const struct w32r_request *)in)->op!=W32R_HIVE)return 87;
    *used=0;if(cap>W32R_MAX)cap=W32R_MAX;
    if(__atomic_load_n(&active,__ATOMIC_ACQUIRE)==NtCurrentTeb())return 170;
    RTL_CRITICAL_SECTION *lock=NtCurrentTeb()->ProcessEnvironmentBlock->FastPebLock;
    uint32_t e=transport_lock(lock,NULL,NULL);if(e)return e;
    __atomic_store_n(&active,NtCurrentTeb(),__ATOMIC_RELEASE);
    /* A link the broker no longer serves refuses the hand-over: reconnect
     * once (nothing of the request has been sent yet). */
    for(unsigned attempt=0;attempt<2;attempt++){
        e=broker_connect();
        for(unsigned slot=0;!e&&slot<CIUKI_SECURITY_FILE_SLOTS;slot++)e=broker_give(slot,files[slot]);
        if(e!=1062)break;
        broker_close();
    }
    if(!e)e=registry_handle_exchange(in,n,out,cap,used);
    __atomic_store_n(&active,NULL,__ATOMIC_RELEASE);
    RtlLeaveCriticalSection(lock);return e;
}
/* fx-exitproc: ExitProcess takes the loader lock before it terminates the
 * other threads (Wine 10.0 RtlExitUserProcess; ReactOS kernel32 ExitProcess
 * takes the PEB lock, which is this lock: FastPebLock), so no peer dies in
 * the middle of a w32srv transaction or a DllMain. A non-modal holder
 * releases it when its reply arrives. A modal transaction holds it while
 * its pump runs a dialog for as long as the user keeps it open, so ExitProcess
 * does not wait for it: the holder is terminated and its transaction is
 * abandoned below. Returns 1 when the caller holds the lock. */
int w32_server_exit_lock(void)
{
    RTL_CRITICAL_SECTION *lock=NtCurrentTeb()->ProcessEnvironmentBlock->FastPebLock;
    if(!lock)return 0;
    unsigned spins=0;
    while(!RtlTryEnterCriticalSection(lock)){
        struct w32_teb *holder=__atomic_load_n(&active,__ATOMIC_ACQUIRE);
        if(holder && holder!=NtCurrentTeb() && __atomic_load_n(&modal_active,__ATOMIC_ACQUIRE))return 0;
        if(++spins==1000)w32_diag("warning","ntdll.dll","exit-loader-lock-wait");
        w32r_gate(CIUKI_SYS_SLEEP_MS,1,0,0);
    }
    return 1;
}
/* After the peers are terminated: a transaction another thread left in
 * flight can never complete for it, and draining it could wait on a dialog
 * nobody answers. Close the channel (w32srv retires the client as it does
 * for a terminated process); the next request reconnects. */
void w32_server_exit_abandon(void)
{
    struct w32_teb *holder=__atomic_load_n(&active,__ATOMIC_ACQUIRE);
    if(!holder || holder==NtCurrentTeb())return;
    retire();disconnect();
    __atomic_store_n(&modal_active,0,__ATOMIC_RELEASE);
    __atomic_store_n(&active,NULL,__ATOMIC_RELEASE);
}
/* Private builtin seam; deliberately not a new public SDK contract. */
uint32_t w32_server_exchange_modal(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used,
                                   int (*pump)(void *),void *context)
{return server_exchange(in,n,out,cap,used,pump,context);}
/* --- sec-user-05: ADVAPI32's token/SID facade reads the protected
 * per-install machine SID (RB_MACHINE_ID, empty request, 32-byte reply:
 * version, A, B, C, volume u64, account generation u64) over this process's
 * one REGISTRY link, serialized with the registry transaction. It carries no
 * caller authority: the broker answers from its own protected state. --- */
uint32_t w32_registry_machine(uint32_t out[8])
{
    if(!out)return 87;
    RTL_CRITICAL_SECTION *lock=NtCurrentTeb()->ProcessEnvironmentBlock->FastPebLock;
    uint32_t lock_error=transport_lock(lock,NULL,NULL);if(lock_error)return lock_error;
    uint8_t reply[32];uint32_t used=0;
    uint32_t e=broker_rpc(RB_MACHINE_ID,NULL,0,reply,sizeof(reply),&used);
    RtlLeaveCriticalSection(lock);
    if(!e&&(used!=sizeof(reply)||br32(reply)!=1))e=13;
    if(!e)for(unsigned i=0;i<8;i++)out[i]=br32(reply+i*4);
    return e;
}
/* --- end sec-user-05 --- */

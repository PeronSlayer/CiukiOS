/* G26 Winsock IPv4 facade over the native socket ABI.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/ntdll.h>
#include <w32/user32.h>
#include <ciuki/abi.h>
#include "../../libciuki/hosts.h"
#include "../../libciuki/name_wire.h"
#ifndef WP
#define WP(p) ((uint32_t)(uintptr_t)(p))
#endif
#define WS_INVALID (~(uintptr_t)0)
#define WS_SLOTS CIUKI_SOCKET_PROCESS_MAX
struct ws_slot {
    uintptr_t handle;
    int fd,type,family;
    HWND window;
    HANDLE event;
    UINT message;
    unsigned mask,armed,recorded;
    int errors[6];
    int connecting,listening,nonblocking,overlapped;
    unsigned send_ms,receive_ms;
    uintptr_t close_owner,close_tid;
    uint64_t close_serial;
};
static void async_cleanup(void);
static unsigned async_pending(void);
static void async_rearm(uintptr_t,unsigned);
static void async_connect(uintptr_t,int);
static void async_inherit(uintptr_t,uintptr_t);
static struct ws_slot sockets[WS_SLOTS];
static volatile uint32_t guard;
static uint32_t starts, generation, draining, creating, next_handle = 0x10000;
struct ws_data { uint16_t version, high; char description[257], status[129]; uint16_t max_sockets, max_udp; uint32_t vendor; };
struct ws_set { uint32_t count; uintptr_t socket[64]; };
struct ws_timeval { int32_t seconds, microseconds; };
struct ws_hostent { char *name, **aliases; int16_t family, length; char **addresses; };
struct ws_servent { char *name, **aliases; int16_t port; char *protocol; };
struct ws_protoent { char *name, **aliases; int16_t protocol; };
struct ws_thread { uintptr_t owner,tid; uint32_t generation,dns_token; int resolving,cancelled,blocked; BOOL (W32API *hook)(void); struct ws_hostent host; char name[254], text[16]; uint32_t address; char *aliases[1], *addresses[2]; struct ws_servent service; struct ws_protoent protocol; };
static struct ws_thread *threads[64];
static uint32_t thread_generation;
struct ws_buffer { uint32_t length; char *buffer; };
struct ws_addrinfo { int flags, family, socktype, protocol; uint32_t length; char *canonname; void *address; struct ws_addrinfo *next; };
struct ws_answer { struct ws_addrinfo info; struct ciuki_sockaddr_in address; };
static int native(uint32_t op, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) {
#ifdef W32_HOST_MODEL
    extern int32_t ws_native_model(uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
    return ws_native_model(op,a,b,c,d);
#else
    int32_t result;
    __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
        : "=a"(result) : "a"(op),"b"(a),"c"(b),"d"(c),"S"(d),"D"(0) : "memory","cc");
    return result;
#endif
}
/* fx-exitproc: WSACleanup from a DLL detach or atexit handler after
 * ExitProcess terminated a peer inside this section takes it over. */
static __attribute__((noinline)) void lock(void) { while (__atomic_exchange_n(&guard,1,__ATOMIC_ACQUIRE)) { if (w32_exit_takeover()) break; } }
static void unlock(void) { __atomic_store_n(&guard,0,__ATOMIC_RELEASE); }
/* fx-dplaylan round 4: a failing call is recorded through the kernel's W32
 * diagnostic ("[win32] winsock pid= tid= site=FUNCTION error=N"), 64 per
 * process. Wine's ERR output is discarded on CiukiOS, so a call a service
 * provider saw refused (dpwsockx's receive thread ended on one) left no
 * trace. The expected outcomes of nonblocking and overlapped calls
 * (WSAEWOULDBLOCK, WSA_IO_PENDING, WSA_IO_INCOMPLETE) are not failures. */
static uint32_t failure_records;
static __attribute__((noinline)) void failure_record(int error,const char *site)
{
    if(error==10035 || error==997 || error==996 || __atomic_fetch_add(&failure_records,1,__ATOMIC_RELAXED)>64)return;
    struct ciuki_w32_diagnostic a={.header=K32_HEADER(W32_DIAGNOSTIC,a),.kind=1};
    static const char head[]="winsock check=",tail[]=" module=wsock32.dll";
    char *p=(char *)a.payload,digits[12];unsigned n=0,v=error<0?0u:(unsigned)error;
    w32_copy(p,head,sizeof(head)-1);p+=sizeof(head)-1;
    for(unsigned i=0;site[i] && i<64;i++)*p++=site[i];
    *p++=':';do { digits[n++]=(char)('0'+v%10);v/=10; } while(v);
    while(n)*p++=digits[--n];
    w32_copy(p,tail,sizeof(tail));
    (void)w32_ciuki_call(&a,sizeof(a));
}
static __attribute__((noinline)) int fail_at(int error,const char *site)
{ NtCurrentTeb()->CoreSocketError=(ULONG)error;failure_record(error,site);return -1; }
#define fail(error) fail_at((error),__func__)
static int win_error(int e) {
    switch(e) {
    case EINTR:return 10004; case EACCES:case EPERM:return 10013; case EFAULT:return 10014;
    case EINVAL:return 10022; case EMFILE:case ENFILE:return 10024; case EAGAIN:return 10035;
    case EINPROGRESS:return 10035; case EALREADY:return 10037; case EBADF:case ENOTSOCK:return 10038;
    case EDESTADDRREQ:return 10039; case EMSGSIZE:return 10040; case EPROTOTYPE:return 10041;
    case ENOPROTOOPT:return 10042; case EPROTONOSUPPORT:return 10043; case ESOCKTNOSUPPORT:return 10044;
    case EOPNOTSUPP:case ENOSYS:return 10045; case EAFNOSUPPORT:return 10047; case EADDRINUSE:return 10048;
    case EADDRNOTAVAIL:return 10049; case ENETDOWN:case ENODEV:return 10050; case ENETUNREACH:return 10051;
    case ECONNABORTED:return 10053; case ECONNRESET:case EPIPE:return 10054; case ENOBUFS:case ENOMEM:return 10055;
    case EISCONN:return 10056; case ENOTCONN:return 10057; case ETIMEDOUT:return 10060;
    case ECONNREFUSED:return 10061; case EHOSTUNREACH:return 10065; case ECANCELED:return 10004;
    default:return 10022;
    }
}
static __attribute__((noinline)) int result_at(int r,const char *site) { return r<0 ? fail_at(win_error(-r),site) : r; }
#define result(r) result_at((r),__func__)
static int blocking_current(void);
static __attribute__((noinline)) int initialized(void) { lock(); int error=!starts?10093:blocking_current()?10036:0; unlock(); return error ? (fail(error),0) : 1; }
static void thread_free(unsigned i) {
    const struct w32_services *s=w32_get_services();
    s->free(s->opaque,threads[i],sizeof(*threads[i]));threads[i]=0;
}
static __attribute__((noinline)) struct ws_thread *thread_data(void) {
    uintptr_t owner=(uintptr_t)NtCurrentTeb(),tid=(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread;
    struct ws_thread *found=0; lock();
    if(draining) { unlock();fail(10093);return 0; }
    for(unsigned i=0;i<64;i++) if(threads[i] && threads[i]->owner==owner) {
        if(threads[i]->tid==tid)found=threads[i];
        else if(!threads[i]->resolving)thread_free(i);
        break;
    }
    if(!found && thread_generation!=UINT32_MAX)for(unsigned i=0;i<64;i++) if(!threads[i]) {
        const struct w32_services *s=w32_get_services();
        if(s && s->alloc && s->free)found=s->alloc(s->opaque,sizeof(*found));
        if(found) { w32_fill(found,0,sizeof(*found));found->owner=owner;found->tid=tid;found->generation=++thread_generation;threads[i]=found; }
        break;
    }
    if(found)found->resolving++;
    unlock(); if(!found) fail(10055); return found;
}
static void thread_done(struct ws_thread *t) { lock();t->resolving--;unlock(); }
#include "wssync.inc"
static __attribute__((noinline)) int acquire(uintptr_t socket_,int *type) {
    int fd=-1, error=10038; lock();
    if(!starts) error=10093;
    else if(blocking_current())error=10036;
    else for(unsigned i=0;i<WS_SLOTS;i++) if(sockets[i].handle && sockets[i].handle==socket_) {
        /* Close may still refuse linger or be cancelled. Retry pending I/O
         * until it restores the fd or commits by removing the handle. */
        if(sockets[i].fd<0) { error=10035;break; }
        fd=native(CIUKI_SYS_FCNTL,(uintptr_t)sockets[i].fd,F_DUPFD_CLOEXEC,0,0);
        if(fd<0) { error=win_error(-fd); fd=-1; }
        else { lease_add(fd,sockets[i].nonblocking,socket_);if(type) *type=sockets[i].type; }
        break;
    }
    unlock(); if(fd<0) fail(error); return fd;
}
static __attribute__((noinline)) int release(int fd) {
    lock();int cancelled=leases[fd].used && (leases[fd].cancelled || leases[fd].generation!=generation);
    (void)native(CIUKI_SYS_CLOSE,(uintptr_t)fd,0,0,0);leases[fd].used=0;unlock();return cancelled;
}
static __attribute__((noinline)) int finish(int fd,int r) { return release(fd)?-EINTR:r; }
/* fx-q3net2 (wssync.inc ws_pin): the descriptor a call uses. HOLD_PIN: the
 * call makes one native call that cannot wait, the socket's own descriptor
 * is pinned (no native call). HOLD_TRANSFER: pinned when the socket is
 * nonblocking (its transfer cannot wait), otherwise a duplicated lease.
 * HOLD_LEASE: always the duplicated lease. A full pin table falls back to
 * the lease, which is always correct. One guard section; the slot's type,
 * family and blocking mode come with it. */
enum { HOLD_LEASE, HOLD_PIN, HOLD_TRANSFER };
struct ws_hold { int fd,pin,type,family,nonblocking; };
static __attribute__((noinline)) int hold(uintptr_t socket_,struct ws_hold *h,int mode) {
    int fd=-1,error=10038; lock();
    *h=(struct ws_hold){.fd=-1,.pin=-1,.family=AF_INET};
    if(!starts) error=10093;
    else if(blocking_current())error=10036;
    else for(unsigned i=0;i<WS_SLOTS;i++) if(sockets[i].handle && sockets[i].handle==socket_) {
        /* A close in progress owns the descriptor (acquire). */
        if(sockets[i].fd<0) { error=10035;break; }
        h->type=sockets[i].type;h->family=sockets[i].family;h->nonblocking=sockets[i].nonblocking;
        if(mode==HOLD_PIN || (mode==HOLD_TRANSFER && h->nonblocking)) {
            for(unsigned p=0;p<WS_PINS;p++) if(!pins[p].used) {
                pins[p]=(struct ws_pin){.owner=(uintptr_t)NtCurrentTeb(),.tid=(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread,
                    .socket=socket_,.generation=generation,.used=1};
                h->pin=(int)p;fd=sockets[i].fd;break;
            }
#ifdef W32_HOST_MODEL
            if(h->pin<0)pin_fallbacks++;
            else { unsigned n=0;for(unsigned p=0;p<WS_PINS;p++)n+=pins[p].used;if(n>pin_peak)pin_peak=n; }
#endif
        }
        if(h->pin<0) {
            fd=native(CIUKI_SYS_FCNTL,(uintptr_t)sockets[i].fd,F_DUPFD_CLOEXEC,0,0);
            if(fd<0) { error=win_error(-fd); fd=-1; }
            else lease_add(fd,sockets[i].nonblocking,socket_);
        }
        break;
    }
    unlock(); if(fd<0) fail(error); h->fd=fd; return fd;
}
static __attribute__((noinline)) int hold_cancelled(const struct ws_hold *h) {
    if(h->pin<0)return lease_cancelled(h->fd);
    lock();int yes=!starts || pins[h->pin].cancelled || pins[h->pin].generation!=generation;unlock();
    return yes;
}
/* The pin's or lease's end; nonzero: a close, cleanup or cancellation
 * overtook the call (WSAEINTR). */
static __attribute__((noinline)) int unhold(const struct ws_hold *h) {
    if(h->pin<0)return release(h->fd);
    lock();struct ws_pin *p=&pins[h->pin];
    int cancelled=p->used && (p->cancelled || p->generation!=generation);
    p->used=0;unlock();return cancelled;
}
static int hold_finish(const struct ws_hold *h,int r) { return unhold(h)?-EINTR:r; }
/* closesocket and final WSACleanup: the descriptor of `socket_` (0: of
 * every socket) is closed only after the pinned calls on it returned.
 * Those calls make one nonblocking native call, so the wait is bounded by
 * it; a terminated pinner is dropped by thread_cleanup. */
static __attribute__((noinline)) void close_pins_wait(uintptr_t socket_) {
    for(;;) {
        lock();unsigned busy=0;
        for(unsigned p=0;p<WS_PINS;p++)busy+=pins[p].used && (!socket_ || pins[p].socket==socket_);
        unlock();if(!busy)return;
        (void)native(CIUKI_SYS_SLEEP_MS,1,0,0,0);
    }
}
static int create_native(int family,int type,int protocol) {
    lock();if(!starts) { unlock();return -EINTR; }creating++;unlock();
    int fd=native(CIUKI_SYS_SOCKET,(uintptr_t)family,(uintptr_t)type|SOCK_NONBLOCK,(uintptr_t)protocol,0);
    lock();if(fd>=0) { lease_add(fd,1,0);leases[fd].cancelled=!starts; }creating--;unlock();return fd;
}
static uintptr_t adopt(int fd,int type,int family) {
    uintptr_t handle=WS_INVALID; int error=10024; lock();
    if(!starts || (leases[fd].used && (leases[fd].cancelled || leases[fd].generation!=generation))) error=10004;
    else if(next_handle<0x7fffffffU) for(unsigned i=0;i<WS_SLOTS;i++) if(!sockets[i].handle && !sockets[i].close_serial) {
        handle=next_handle++; sockets[i]=(struct ws_slot){.handle=handle,.fd=fd,.type=type,.family=family,.overlapped=1};leases[fd].used=0;break;
    }
    unlock(); if(handle==WS_INVALID) { release(fd); fail(error); } return handle;
}
int W32API WSAGetLastError(void) { return (int)NtCurrentTeb()->CoreSocketError; }
void W32API WSASetLastError(int e) { NtCurrentTeb()->CoreSocketError=(ULONG)e; }
int W32API WSAStartup(uint16_t version,void *out) {
    unsigned major=version&255,minor=version>>8; if(!out) return 10014; if(!major) return 10092;
    uint16_t negotiated=major>2 ? 0x0202 : major==2 ? (uint16_t)(2|((minor>2?2:minor)<<8)) : (uint16_t)(1|((minor?1:0)<<8));
    struct ws_data data={.version=negotiated,.high=0x0202,.max_sockets=WS_SLOTS,.max_udp=CIUKI_UDP_MAX};
    static const char description[]="CiukiOS IPv4 and IPX sockets",status[]="Running";
    w32_copy(data.description,description,sizeof(description)); w32_copy(data.status,status,sizeof(status));
    lock(); if(draining || blocking_current()) { unlock();return 10036; }
    if(starts==UINT32_MAX || (!starts && generation==UINT32_MAX)) { unlock(); return 10067; }
    if(!starts)generation++;starts++; unlock(); w32_copy(out,&data,sizeof(data)); return 0;
}
int W32API WSACleanup(void) {
    int fds[WS_SLOTS]; unsigned count=0; lock();
    if(!starts) { unlock(); return fail(10093); }
    if(blocking_current()) { unlock();return fail(10036); }
    if(!--starts) {
        draining=1;
        for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)if(leases[i].used)leases[i].cancelled=1;
        for(unsigned i=0;i<WS_PINS;i++)if(pins[i].used)pins[i].cancelled=1;   /* fx-q3net2 */
        for(unsigned i=0;i<64;i++)if(threads[i])threads[i]->cancelled=1;
        /* ExitProcess has already terminated peers without thread detach.
         * Their private leases and cache references cannot unwind. */
        if(w32_exit_takeover()) {
            for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)if(leases[i].used) {
                (void)native(CIUKI_SYS_CLOSE,i,0,0,0);leases[i].used=0;
            }
            for(unsigned i=0;i<WS_PINS;i++)pins[i].used=0;
            for(unsigned i=0;i<64;i++)if(threads[i])threads[i]->resolving=threads[i]->blocked=0;
            for(unsigned i=0;i<WS_SLOTS;i++)sockets[i].close_serial=0;
            creating=0;
        }
        async_cleanup();
        for(unsigned i=0;i<WS_SLOTS;i++) if(sockets[i].handle) {
            /* A close operation may already own the original descriptor. */
            if(sockets[i].fd>=0)fds[count++]=sockets[i].fd;
            sockets[i].handle=0;
        }
    } else { unlock();return 0; }
    unlock();
    /* fx-q3net2: no descriptor is closed under a pinned call (no new pin
     * starts: starts is 0). */
    close_pins_wait(0);
    for(unsigned i=0;i<count;i++) {
        struct ciuki_socket_linger abortive={1,0};
        struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fds[i],.operation=1,.level=SOL_SOCKET,
            .name=SO_LINGER,.value=WP(&abortive),.length=sizeof(abortive)};
        (void)native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0);release(fds[i]);
    }
    for(;;) {
        lock();unsigned active=async_pending()+creating;
        for(unsigned i=0;i<WS_SLOTS;i++)active+=sockets[i].close_serial!=0;
        for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)active+=leases[i].used;
        for(unsigned i=0;i<WS_PINS;i++)active+=pins[i].used;
        for(unsigned i=0;i<64;i++)if(threads[i])active+=threads[i]->resolving!=0;
        if(!active) { for(unsigned i=0;i<64;i++)if(threads[i])thread_free(i);draining=0;unlock();break; }
        unlock();(void)native(CIUKI_SYS_SLEEP_MS,1,0,0,0);
    }
    return 0;
}
uintptr_t W32API socket(int family,int type,int protocol) {
    if(!initialized()) return WS_INVALID;
    if(family!=AF_INET && family!=AF_IPX) return (uintptr_t)fail(10047);
    if(type!=SOCK_STREAM && type!=SOCK_DGRAM && type!=3 && !(family==AF_IPX && type==SOCK_SEQPACKET)) return (uintptr_t)fail(10044);
    int fd=create_native(family,type,protocol);
    return fd<0 ? (uintptr_t)result(fd) : adopt(fd,type,family);
}
static __attribute__((noinline)) int close_finish(uintptr_t socket_,int fd,int r,int restore,int wait_udp) {
    lock();int cancelled=leases[fd].cancelled || leases[fd].generation!=generation;
    uint32_t epoch=leases[fd].generation;uint64_t serial=leases[fd].serial;
    struct ws_slot *closing_slot=0;
    /* Thread-local hook cancellation leaves an uncommitted close available
     * for retry. Process cleanup invalidates the generation/handle instead. */
    restore=restore && starts && leases[fd].generation==generation;
    for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].close_serial==serial) {
        if(restore) { sockets[i].fd=fd;sockets[i].close_serial=0; }
        else {
            sockets[i].handle=0;closing_slot=&sockets[i];
        }
        break;
    }
    if(!restore) {
        for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)if(leases[i].used && leases[i].socket==socket_ && i!=(unsigned)fd)leases[i].cancelled=1;
        for(unsigned i=0;i<WS_PINS;i++)if(pins[i].used && pins[i].socket==socket_)pins[i].cancelled=1;   /* fx-q3net2 */
        if(cancelled) {
            struct ciuki_socket_linger abortive={1,0};
            struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fd,.operation=1,.level=SOL_SOCKET,
                .name=SO_LINGER,.value=WP(&abortive),.length=sizeof(abortive)};
            (void)native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0);
        }
        unlock();
        /* fx-q3net2: calls that pinned this descriptor return first; the
         * handle is gone, so no new pin starts. */
        close_pins_wait(socket_);
        /* UDP deletion may sleep. Other handles must progress through the
         * facade while the native fd can already be reused by their leases. */
        int closed;
        if(wait_udp) {
            struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fd,
                .operation=CIUKI_SOCKOPT_CLOSE_WAIT_UDP};
            closed=native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0);
        } else closed=native(CIUKI_SYS_CLOSE,(uintptr_t)fd,0,0,0);
        if(!r)r=closed;
        lock();
        cancelled|=!starts || epoch!=generation;
        if(closing_slot && closing_slot->close_serial==serial)closing_slot->close_serial=0;
    }
    if(leases[fd].generation==epoch && leases[fd].serial==serial) {
        cancelled|=leases[fd].cancelled;leases[fd].used=0;
    }
    unlock();return result(cancelled?-EINTR:r);
}
int W32API closesocket(uintptr_t socket_) {
    /* Transfer the table's fd, reserving the slot for a possible nonblocking
     * linger refusal. Releasing resources must work with a full native table. */
    int fd=-1,type=0,ipv4=0,error=10038;lock();
    if(!starts)error=10093;
    else if(blocking_current())error=10036;
    else for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==socket_ && socket_ && sockets[i].fd>=0) {
        fd=sockets[i].fd;type=sockets[i].type;ipv4=sockets[i].family==AF_INET;
        lease_add(fd,sockets[i].nonblocking,socket_);sockets[i].fd=-1;
        sockets[i].close_serial=leases[fd].serial;sockets[i].close_owner=leases[fd].owner;sockets[i].close_tid=leases[fd].tid;break;
    }
    unlock();if(fd<0)return fail(error);
    if(ipv4 && type==SOCK_STREAM) {
        struct ciuki_socket_linger linger={0};unsigned bytes=sizeof(linger);
        struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fd,.level=SOL_SOCKET,.name=SO_LINGER,.value=WP(&linger),.length=WP(&bytes)};
        if(!native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0) && linger.on && linger.seconds) {
            uint64_t deadline=sync_now()+(uint64_t)linger.seconds*1000;
            for(;;) {
                unsigned pending=0;bytes=4;q.name=SO_TX_BYTES;q.value=WP(&pending);
                int r=native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0);
                if(r<0 || !pending)break;
                if(leases[fd].nonblocking)return close_finish(socket_,fd,-EAGAIN,1,0);
                r=sync_pause(fd,deadline);
                if(r==-ETIMEDOUT) {
                    linger.seconds=0;q.name=SO_LINGER;q.value=WP(&linger);q.operation=1;q.length=sizeof(linger);
                    (void)native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0);break;
                }
                if(r)return close_finish(socket_,fd,r,1,0);
            }
        }
    }
    return close_finish(socket_,fd,0,0,ipv4 && type==SOCK_DGRAM);
}
static int family_of(uintptr_t s) {
    int family=AF_INET; lock();
    for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==s) { family=sockets[i].family;break; }
    unlock();return family;
}
static int address_in(void *out,const void *address,int length,int family) {
    int need=family==AF_IPX?14:16;
    if(!address)return -EFAULT;
    if(length<need)return -EFAULT;
    /* fx-q3net: Winsock's IPv4 sin_zero is padding, while the native ABI
     * requires zero reserved bytes. Quake III's default-interface bind and
     * SOCKS connect initialize only family/port/address. Convert those fields
     * into a zeroed carrier; IPX has 14 meaningful bytes. Larger application
     * buffers are allowed, but never copied past the family's address. */
    w32_fill(out,0,16);w32_copy(out,address,family==AF_IPX?14:8);return 0;
}
static int addressed(uint32_t op,uintptr_t socket_,const void *address,int length) {
    int fd=acquire(socket_,0); if(fd<0) return -1;
    struct ciuki_sockaddr_in carrier;
    int r=address_in(&carrier,address,length,family_of(socket_));
    if(!r)r=native(op,(uintptr_t)fd,(uintptr_t)&carrier,16,0);
    if(op==CIUKI_SYS_CONNECT && (r==-EINPROGRESS || r==-EAGAIN) && !leases[fd].nonblocking) {
        r=sync_ready(fd,POLLOUT,sync_deadline(socket_,1));
        if(!r) {
            int error=0;unsigned bytes=4;
            struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fd,.level=SOL_SOCKET,.name=SO_ERROR,.value=WP(&error),.length=WP(&bytes)};
            r=native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0);if(!r && error)r=-error;
        }
    }
    return result(finish(fd,r));
}
int W32API bind(uintptr_t s,const void *a,int n) { return addressed(CIUKI_SYS_BIND,s,a,n); }
int W32API connect(uintptr_t s,const void *a,int n) { int r=addressed(CIUKI_SYS_CONNECT,s,a,n);async_connect(s,r);return r; }
int W32API listen(uintptr_t s,int backlog) { struct ws_hold h;int fd=hold(s,&h,HOLD_PIN); if(fd<0)return -1; int r=native(CIUKI_SYS_LISTEN,(uintptr_t)fd,(uintptr_t)backlog,0,0); (void)unhold(&h);if(r>=0) { lock();for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==s)sockets[i].listening=1;unlock(); }return result(r); }
uintptr_t W32API accept(uintptr_t s,void *a,int *n) {
    int type=0,fd=acquire(s,&type); if(fd<0)return WS_INVALID;
    int family=family_of(s),need=family==AF_IPX?14:16,cap=16;
    struct ciuki_sockaddr_in carrier;
    int r=(a && !n) || (!a && n) ? -EFAULT : n && *n<need ? -EFAULT : 0;
    if(!r) {
        uint64_t deadline=sync_deadline(s,0);
        for(;;) {
            r=native(CIUKI_SYS_ACCEPT,(uintptr_t)fd,a?(uintptr_t)&carrier:0,n?(uintptr_t)&cap:0,0);
            if(r>=0) { lock();lease_add(r,1,0);leases[r].cancelled=leases[fd].cancelled || !starts;unlock(); }
            if(r!=-EAGAIN || leases[fd].nonblocking)break;
            r=sync_ready(fd,POLLIN,deadline);if(r)break;
        }
    }
    if(lease_cancelled(fd)) { if(r>=0)release(r);r=-EINTR; }
    if(r>=0 && a) { w32_copy(a,&carrier,(uint32_t)need);*n=need; }
    int cancelled=release(fd);async_rearm(s,8);if(cancelled) { if(r>=0)release(r);r=-EINTR; }if(r<0)return (uintptr_t)result(r);
    int flags=native(CIUKI_SYS_FCNTL,(uintptr_t)r,F_GETFL,0,0);
    if(flags>=0)(void)native(CIUKI_SYS_FCNTL,(uintptr_t)r,F_SETFL,(unsigned)flags|O_NONBLOCK,0);
    uintptr_t child=adopt(r,type,family);if(child!=WS_INVALID)async_inherit(s,child);return child;
}
int W32API shutdown(uintptr_t s,int how) { struct ws_hold h;int fd=hold(s,&h,HOLD_PIN); if(fd<0)return -1; int r=native(CIUKI_SYS_SHUTDOWN,(uintptr_t)fd,(uintptr_t)how,0,0); (void)unhold(&h); return result(r); }
static int name_call(uintptr_t s,int peer,void *a,int *n) {
    struct ws_hold h;int fd=hold(s,&h,HOLD_PIN); if(fd<0)return -1;
    int need=h.family==AF_IPX?14:16,cap=16;struct ciuki_sockaddr_in carrier;
    int r=!a||!n||*n<need ? -EFAULT : native(CIUKI_SYS_SOCKNAME,(uintptr_t)fd,(uintptr_t)peer,(uintptr_t)&carrier,(uintptr_t)&cap);
    if(r>=0) { w32_copy(a,&carrier,(uint32_t)need);*n=need; }
    (void)unhold(&h); return result(r);
}
int W32API getsockname(uintptr_t s,void *a,int *n) { return name_call(s,0,a,n); }
int W32API getpeername(uintptr_t s,void *a,int *n) { return name_call(s,1,a,n); }
static int transfer_ex(uintptr_t s,void *data,int64_t n,int flags,void *address,intptr_t length,int sending,unsigned extra,unsigned *moved,unsigned *received_flags,const struct ws_buffer *buffers,unsigned count) {
    /* fx-q3net2: a transfer that cannot wait (nonblocking socket, or an
     * overlapped worker's MSG_DONTWAIT attempt) pins the socket's descriptor:
     * one native call, as Wine 10.0's sock_recv/sock_send use the cached
     * unix fd (dlls/ntdll/unix/socket.c try_recv/try_send). */
    struct ws_hold h;int fd=hold(s,&h,extra&MSG_DONTWAIT?HOLD_PIN:HOLD_TRANSFER); if(fd<0)return -1; int r;
    int type=h.type,nonblocking=h.nonblocking;
    int ipx=h.family==AF_IPX,need=ipx?14:16,capacity=16; intptr_t original_length=length;
    void *original_address=address;struct ciuki_sockaddr_in carrier;
    if(n<0) r=-EINVAL;
    else if(flags&~(sending?1:3)) r=-EOPNOTSUPP; /* MSG_OOB, MSG_PEEK */
    else if((n && !data)||(!address && length)||(address && !length)) r=-EFAULT;
    else if(address && sending && length<need) r=-EFAULT;
    else if(address && !sending && *(int *)length<need) r=-EFAULT;
    else if(sending && type!=SOCK_STREAM && (unsigned)n>CIUKI_SOCKET_IO_MAX) r=-EMSGSIZE;
    else {
        if(address && sending) {
            /* The same application/native conversion as bind and connect. */
            r=address_in(&carrier,address,(int)length,ipx?AF_IPX:AF_INET);
            if(r)return result(hold_finish(&h,r));
            address=&carrier;length=16;
        } else if(ipx && address) {
            length=(intptr_t)&capacity;
            address=&carrier;
        }
        /* fx-cxwssend: blocking streams consume the complete buffer with one
         * lease and one deadline. Receives, datagrams, nonblocking calls and
         * overlapped worker attempts still perform one native transfer. */
        unsigned consumed=0;
        int whole=sending && type==SOCK_STREAM && !(extra&MSG_DONTWAIT) && !nonblocking;
        uint32_t output_flags=0;
        struct ciuki_socket_io io={.size=sizeof(io),.version=CIUKI_SOCKET_IO_V2,.fd=fd,.flags=(uint32_t)flags|(sending?MSG_NOSIGNAL:0)|extra,.address=WP(address),.address_length=sending?(uint32_t)length:WP((void *)length),.reserved={sending?0:WP(&output_flags),0}};
        io.flags|=MSG_DONTWAIT;
        uint64_t deadline=h.pin<0?sync_deadline(s,sending):UINT64_MAX;
        for(;;) {
            if(hold_cancelled(&h)) { r=-EINTR;break; }
            if(whole && sync_now()>=deadline) { r=-ETIMEDOUT;break; }
            unsigned bytes=(unsigned)n-consumed;
            if(bytes>CIUKI_SOCKET_IO_MAX)bytes=CIUKI_SOCKET_IO_MAX;
            if(buffers) {
                /* Gather only this chunk, retaining the bounded scratch
                 * buffer even for DWORD-sized WSASend vector totals. */
                unsigned skip=consumed,at=0;
                for(unsigned i=0;i<count && at<bytes;i++) {
                    unsigned size=buffers[i].length;
                    if(skip>=size) { skip-=size;continue; }
                    size-=skip;if(size>bytes-at)size=bytes-at;
                    w32_copy((char *)data+at,buffers[i].buffer+skip,size);at+=size;skip=0;
                }
            }
            io.buffer=WP(buffers?data:consumed?(char *)data+consumed:data);io.bytes=bytes;
            r=native(sending?CIUKI_SYS_SENDTO:CIUKI_SYS_RECVFROM,(uintptr_t)&io,0,0,0);
            if(r>=0) {
                consumed+=(unsigned)r;
                if(!whole || consumed==(unsigned)n)break;
                if(r)continue;
                /* No progress is a wait, never a successful short send. */
                r=sync_pause(fd,deadline);if(r)break;continue;
            }
            /* (only a duplicated lease gets here: a pin is never blocking) */
            if(r!=-EAGAIN || extra&MSG_DONTWAIT || nonblocking)break;
            r=sync_ready(fd,sending?POLLOUT:flags&MSG_OOB?POLLPRI:POLLIN,deadline);if(r)break;
        }
        if(r>=0 && ipx && original_address && !sending) {
            w32_copy(original_address,&carrier,14);*(int *)original_length=14;
        }
        if(moved)*moved=consumed;
        if(r>=0) { if(received_flags)*received_flags=output_flags;r=buffers?0:(int)consumed; }
        if(r>=0 && (output_flags&MSG_TRUNC))r=-EMSGSIZE;
    }
    r=hold_finish(&h,r);if(!sending)async_rearm(s,flags&MSG_OOB?4:1);else if(r==-EAGAIN)async_rearm(s,2);return result(r);
}
static int transfer(uintptr_t s,void *data,int n,int flags,void *address,intptr_t length,int sending)
{ return transfer_ex(s,data,n,flags,address,length,sending,0,0,0,0,0); }
int W32API send(uintptr_t s,const char *p,int n,int f) { return transfer(s,(void *)p,n,f,0,0,1); }
int W32API recv(uintptr_t s,char *p,int n,int f) { return transfer(s,p,n,f,0,0,0); }
int W32API sendto(uintptr_t s,const char *p,int n,int f,const void *a,int len) { return transfer(s,(void *)p,n,f,(void *)a,len,1); }
int W32API recvfrom(uintptr_t s,char *p,int n,int f,void *a,int *len) { return transfer(s,p,n,f,a,(intptr_t)len,0); }
int W32API ioctlsocket(uintptr_t s,int command,ULONG *arg) {
    /* fx-q3net2: FIONBIO makes no native call, FIONREAD/SIOCATMARK one
     * (Wine 10.0 IOCTL_AFD_WINE_FIONREAD: the cached fd and one ioctl). */
    struct ws_hold h;int fd=hold(s,&h,HOLD_PIN); if(fd<0)return -1; int r;
    if(!arg) r=-EFAULT;
    else if((uint32_t)command==0x8004667eU && !*arg) {
        int selected=0;lock();for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==s && sockets[i].mask)selected=1;unlock();
        if(selected)r=-EINVAL;
        else { lock();for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==s)sockets[i].nonblocking=0;unlock();r=0; }
    }
    else if((uint32_t)command==0x8004667eU) {
        lock();for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==s)sockets[i].nonblocking=1;unlock();r=0;
    } else if((uint32_t)command==0x40047307U || (uint32_t)command==0x4004667fU) {
        /* SIOCATMARK is TRUE unless OOB data waits (never with SO_OOBINLINE,
         * where the kernel reports none); FIONREAD the readable bytes. */
        int mark=(uint32_t)command==0x40047307U;uint32_t value=0,bytes=4;
        struct ciuki_socket_option o={.size=sizeof(o),.version=1,.fd=fd,.level=SOL_SOCKET,
            .name=mark?SO_OOB_PENDING:SO_RX_BYTES,.value=WP(&value),.length=WP(&bytes)};
        r=native(CIUKI_SYS_SOCKOPT,(uintptr_t)&o,0,0,0);
        if(mark) { if(r==-ENOPROTOOPT)r=-EINVAL;value=!value; }
        if(!r)*arg=value;
    } else r=-EOPNOTSUPP;
    (void)unhold(&h); return result(r);
}
static int option_map(int *level,int name) {
    if(*level==0xffff) { *level=SOL_SOCKET; switch(name) {
        case 4:return SO_REUSEADDR; case 0x20:return SO_BROADCAST; case 0x1007:return SO_ERROR;
        case 0x1008:return SO_TYPE; case 0x1005:return SO_SNDTIMEO; case 0x1006:return SO_RCVTIMEO;
        case 0x1001:return SO_SNDBUF;case 0x1002:return SO_RCVBUF;case 8:return SO_KEEPALIVE;case 0x100:return SO_OOBINLINE;default:return -1;
    }}
    if(*level==IPPROTO_TCP && name==1)return TCP_NODELAY;
    if(*level==IPPROTO_IP && name==4)return IP_TTL;
    return -1;
}
static int socket_option(uintptr_t s,int level,int option,void *value,intptr_t length,int setting) {
    struct ws_hold h;int fd=hold(s,&h,HOLD_PIN); if(fd<0)return -1;
    if(h.family==AF_IPX && (level==NSPROTO_IPX || level==NSPROTO_SPX)) {
        int n=setting?(int)length:length?*(int *)length:0;
        unsigned need=option==IPX_ADDRESS?24:(option==IPX_GETNETINFO || option==IPX_GETNETINFO_NORIP)?20:4;
        int r;
        if(!value || (!setting&&!length) || n<(int)need)r=-EFAULT;
        else {
            unsigned cap=(unsigned)n;
            struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fd,.operation=(unsigned)setting,
                .level=level,.name=option,.value=WP(value),.length=setting?(unsigned)n:WP(&cap)};
            r=native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0);if(r>=0&&!setting)*(int *)length=(int)cap;
        }
        (void)unhold(&h);return result(r);
    }
    if(level==0xffff && option==0x80) {
        int n=setting?(int)length:length?*(int *)length:0,r;uint16_t shorts[2]={0};
        if(!value || n<4)r=-EFAULT;
        else {
            if(setting)w32_copy(shorts,value,4);
            struct ciuki_socket_linger linger={!!shorts[0],shorts[1]};unsigned cap=sizeof(linger);
            struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fd,.operation=(unsigned)setting,
                .level=SOL_SOCKET,.name=SO_LINGER,.value=WP(&linger),.length=setting?cap:WP(&cap)};
            r=native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0);
            if(r>=0&&!setting) { shorts[0]=(uint16_t)linger.on;shorts[1]=(uint16_t)linger.seconds;w32_copy(value,shorts,4);*(int *)length=4; }
        }
        (void)unhold(&h);return result(r);
    }
    int name=option_map(&level,option),r;
    int n=setting ? (int)length : length ? *(int *)length : 0;
    if(name<0) r=-ENOPROTOOPT;
    else if(!value||(!setting&&!length)||n<4) r=-EFAULT;
    else {
        struct ciuki_socket_timeval time={0}; int v=0; unsigned bytes=4;
        int timeout=level==SOL_SOCKET && (name==SO_SNDTIMEO||name==SO_RCVTIMEO);
        if(setting) {
            w32_copy(&v,value,4);
            if(timeout) { time.seconds=(uint32_t)v/1000; time.microseconds=(int32_t)((uint32_t)v%1000)*1000; bytes=sizeof(time); }
            else if(level==SOL_SOCKET && (name==SO_REUSEADDR||name==SO_BROADCAST||name==SO_KEEPALIVE||name==SO_OOBINLINE)) v=!!v;
        } else if(timeout) bytes=sizeof(time);
        struct ciuki_socket_option request={.size=sizeof(request),.version=1,.fd=fd,.operation=(uint32_t)setting,.level=level,.name=name,.value=timeout?WP(&time):WP(&v),.length=setting?bytes:WP(&bytes)};
        r=native(CIUKI_SYS_SOCKOPT,(uintptr_t)&request,0,0,0);
        if(r>=0 && setting && timeout) {
            lock();for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==s) {
                if(name==SO_SNDTIMEO)sockets[i].send_ms=(unsigned)v;else sockets[i].receive_ms=(unsigned)v;
            }
            unlock();
        }
        if(r>=0&&!setting) {
            if(timeout) v=(int)(time.seconds*1000+time.microseconds/1000);
            else if(level==SOL_SOCKET && name==SO_ERROR && v) v=win_error(v<0?-v:v);
            w32_copy(value,&v,4); *(int *)length=4;
        }
    }
    (void)unhold(&h); return result(r);
}
int W32API setsockopt(uintptr_t s,int l,int o,const char *v,int n) { return socket_option(s,l,o,(void *)v,n,1); }
int W32API getsockopt(uintptr_t s,int l,int o,char *v,int *n) { return socket_option(s,l,o,v,(intptr_t)n,0); }
int W32API __WSAFDIsSet(uintptr_t s,const struct ws_set *set) { if(!set||set->count>64)return 0; for(unsigned i=0;i<set->count;i++)if(set->socket[i]==s)return 1; return 0; }
int W32API select(int ignored,struct ws_set *read,struct ws_set *write,struct ws_set *except,const struct ws_timeval *timeout) {
    (void)ignored; if(!initialized())return -1;
    struct ws_set *sets[3]={read,write,except}; struct ciuki_pollfd pollfds[WS_SLOTS]; uintptr_t handles[WS_SLOTS]; unsigned count=0; int ms=-1,error=0;
    struct ws_hold holds[WS_SLOTS];
    if(timeout) {
        if(timeout->seconds<0||timeout->seconds>INT32_MAX/1000||timeout->microseconds<0||timeout->microseconds>=1000000)return fail(10022);
        int64_t value=(int64_t)timeout->seconds*1000+(timeout->microseconds+999)/1000;
        if(value>INT32_MAX)return fail(10022); ms=(int)value;
    }
    for(unsigned set=0;set<3&&!error;set++) if(sets[set]) {
        if(sets[set]->count>64) { error=10022; break; }
        for(unsigned i=0;i<sets[set]->count;i++) {
            uintptr_t h=sets[set]->socket[i]; unsigned j=0; for(;j<count;j++)if(handles[j]==h)break;
            if(j==count) {
                if(count==WS_SLOTS) { error=10055; break; }
                /* fx-q3net2: a zero timeout polls once (pins); a select
                 * that may wait keeps the duplicated leases it waits on. */
                int fd=hold(h,&holds[count],ms?HOLD_LEASE:HOLD_PIN); if(fd<0) { error=WSAGetLastError(); break; }
                handles[count]=h; pollfds[count++]=(struct ciuki_pollfd){.fd=fd};
            }
            pollfds[j].events|=(int16_t)(set==0?POLLIN:set==1?POLLOUT:POLLERR|POLLPRI);
        }
    }
    if(!error&&!count) error=10022;
    int ready=0;
    if(!error) {
        /* fx-q3net2: a zero timeout polls once and reads no clock. */
        uint64_t deadline=ms<0?UINT64_MAX:!ms?0:sync_now()+(unsigned)ms;
        for(;;) {
            int r=0;for(unsigned i=0;i<count;i++)if(hold_cancelled(&holds[i]))r=-EINTR;
            if(!r)r=native(CIUKI_SYS_POLL,(uintptr_t)pollfds,count,0,0);
            if(r<0) { error=win_error(-r);break; }
            if(r || !ms || sync_now()>=deadline)break;
            r=sync_pause(pollfds[0].fd,deadline);
            if(r) { if(r!=-ETIMEDOUT)error=win_error(-r);break; }
        }
    }
    if(!error) for(unsigned i=0;i<count;i++) if(pollfds[i].revents&POLLNVAL) { error=10038; break; }
    if(!error) for(unsigned set=0;set<3;set++) if(sets[set]) {
        unsigned out=0;
        for(unsigned i=0;i<sets[set]->count;i++) {
            uintptr_t h=sets[set]->socket[i]; unsigned j=0; for(;j<count;j++)if(handles[j]==h)break;
            int mask=set==0 ? (POLLIN|POLLHUP|POLLERR) : set==1 ? POLLOUT : (POLLERR|POLLPRI); /* exceptfds: OOB data */
            if(j<count && (pollfds[j].revents&mask) && (set!=1 || !(pollfds[j].revents&POLLERR))) { sets[set]->socket[out++]=h; ready++; }
        }
        sets[set]->count=out;
    }
    for(unsigned i=0;i<count;i++)if(unhold(&holds[i]))error=10004;
    return error ? fail(error) : ready;
}
uint16_t W32API htons(uint16_t v) { return (uint16_t)((v<<8)|(v>>8)); }
uint16_t W32API ntohs(uint16_t v) { return htons(v); }
ULONG W32API htonl(ULONG v) { return ((v&255)<<24)|((v&0xff00)<<8)|((v>>8)&0xff00)|(v>>24); }
ULONG W32API ntohl(ULONG v) { return htonl(v); }
ULONG W32API inet_addr(const char *text) {
    if(!text)return ~0u;
    while(*text==' '||*text=='\t'||*text=='\r'||*text=='\n')text++;
    /* Windows 98/XP accept an empty address as INADDR_ANY. */
    if(!*text)return 0;
    uint32_t parts[4]; unsigned count=0;
    for(;;) {
        unsigned base=10,digits=0; uint32_t value=0;
        if(*text=='0') { base=8; text++; digits=1; if(*text=='x'||*text=='X') { base=16; text++; digits=0; } }
        for(;;) {
            unsigned digit;
            if(*text>='0'&&*text<='9')digit=(unsigned)(*text-'0');
            else if(*text>='a'&&*text<='f')digit=(unsigned)(*text-'a')+10;
            else if(*text>='A'&&*text<='F')digit=(unsigned)(*text-'A')+10;
            else break;
            if(digit>=base||value>(UINT32_MAX-digit)/base)return ~0u;
            value=value*base+digit; digits++; text++;
        }
        if(!digits||count==4)return ~0u; parts[count++]=value;
        if(*text!='.')break;
        text++;
    }
    while(*text==' '||*text=='\t'||*text=='\r'||*text=='\n')text++;
    if(*text)return ~0u;
    uint32_t address=parts[count-1];
    unsigned last_bits=32-(count-1)*8;
    if(last_bits<32 && address>(((uint32_t)1<<last_bits)-1))return ~0u;
    for(unsigned i=0;i+1<count;i++) { if(parts[i]>255)return ~0u; address|=parts[i]<<(24-i*8); }
    return htonl(address);
}
static char *decimal(char *p,unsigned n) { if(n>=100)*p++=(char)('0'+n/100); if(n>=10)*p++=(char)('0'+n/10%10); *p++=(char)('0'+n%10); return p; }
char *W32API inet_ntoa(ULONG address) { struct ws_thread *t=thread_data(); if(!t)return 0; char *p=t->text; for(unsigned i=0;i<4;i++) { p=decimal(p,(address>>(i*8))&255); *p++=i==3?0:'.'; } char *out=t->text;thread_done(t);return out; }
struct hosts_reader { int fd; unsigned at,count; char buffer[128]; };
static int hosts_next(void *opaque) {
    struct hosts_reader *r=opaque; if(r->at==r->count) { int n=native(CIUKI_SYS_READ,(uintptr_t)r->fd,(uintptr_t)r->buffer,sizeof(r->buffer),0); if(n<=0)return -1; r->count=(unsigned)n; r->at=0; } return (unsigned char)r->buffer[r->at++];
}
/* fx-resolvqual: the NET_INFO record of adapter `index` (its configured
 * host name is the DNS Configuration tab's Host), strings terminated. */
static int ws_interface(unsigned index,struct ciuki_net_control *c)
{
    *c=(struct ciuki_net_control){.size=sizeof(*c),.version=1,.index=index};
    if(native(CIUKI_SYS_NET_INFO,CIUKI_NET_INFO_CONFIG,(uintptr_t)c,sizeof(*c),0)<0)return 0;
    c->config.hostname[sizeof(c->config.hostname)-1]=0;c->config.domain[sizeof(c->config.domain)-1]=0;return 1;
}
/* Microsoft TCP/IP host name resolution (KB 172218): "The client checks to
 * see if the name queried is its own" before HOSTS, DNS and NetBIOS (MSTCP
 * LocalPriority 499 < HostsPriority 500 < DNSPriority 2000 < NetbtPriority
 * 2001). The own name is an adapter's host name, alone or with its domain. */
static int ws_local_host(const char *name,uint32_t *address)
{
    struct ciuki_net_control c;if(!ws_interface(0,&c))return 0;
    unsigned count=c.count;
    for(unsigned i=0;i<count;i++) {
        if((i && !ws_interface(i,&c)) || !c.address || !c.config.hostname[0])continue;
        unsigned n=w32_strlen(c.config.hostname);
        int same=!w32_stricmp(name,c.config.hostname);
        if(!same && c.config.domain[0] && w32_strlen(name)>n && name[n]=='.') {
            char host[64];w32_copy(host,name,n);host[n]=0;
            same=!w32_stricmp(host,c.config.hostname) && !w32_stricmp(name+n+1,c.config.domain);
        }
        if(same) { *address=c.address;return 1; }
    }
    return 0;
}
/* canonical (optional): the official name of a HOSTS entry, the first name
 * after its address (Microsoft Learn, hostent). */
static int resolve_local_name(const char *name,uint32_t *address,char *canonical,unsigned cap) {
    if(!name||!*name)name="localhost";
    unsigned bytes=0; while(bytes<254&&name[bytes])bytes++; if(!bytes||bytes==254)return 0;
    uint32_t numeric=inet_addr(name); if(numeric!=~0u||!w32_strcmp(name,"255.255.255.255")) { *address=numeric; return 1; }
    if(bytes<128 && ws_local_host(name,address))return 1;
    struct hosts_reader reader={.fd=native(CIUKI_SYS_OPEN,(uintptr_t)"/system/settings/HOSTS",O_RDONLY|O_CLOEXEC,0,0)};
    if(reader.fd>=0) { int found=cu_hosts_lookup_name(hosts_next,&reader,name,address,canonical,cap); release(reader.fd); if(found)return 1; }
    if(!w32_stricmp(name,"localhost")) { *address=0x0100007f; return 1; }
    return 0;
}
static int resolve_local(const char *name,uint32_t *address) { return resolve_local_name(name,address,0,0); }
static __attribute__((noinline)) int ws_name_exchange(const unsigned char *query,unsigned bytes,uint32_t server,unsigned port,uint32_t *address,char *hostname,unsigned capacity)
{
    int fd=create_native(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(fd<0)return 0;
    struct ciuki_sockaddr_in peer={.family=AF_INET,.port=(uint16_t)((port<<8)|(port>>8)),.address=server};
    if(native(CIUKI_SYS_CONNECT,(uintptr_t)fd,(uintptr_t)&peer,16,0)<0) { release(fd);return 0; }
    for(unsigned attempt=0;attempt<3;attempt++) {
        if(lease_cancelled(fd)) { release(fd);return 0; }
        struct ciuki_socket_io io={.size=sizeof(io),.version=1,.fd=fd,.buffer=WP(query),.bytes=bytes,.flags=MSG_NOSIGNAL};
        if(native(CIUKI_SYS_SENDTO,(uintptr_t)&io,0,0,0)<0)break;
        uint64_t deadline=sync_now()+500;
        while(sync_now()<deadline) {
            if(lease_cancelled(fd)) { release(fd);return 0; }
            struct ciuki_pollfd p={fd,POLLIN,0};int r=native(CIUKI_SYS_POLL,(uintptr_t)&p,1,0,0);
            if(r<0) { release(fd);return 0; }
            if(!r) { r=sync_pause(fd,deadline);if(r)break;continue; }
            unsigned char packet[1536];struct ciuki_sockaddr_in from;unsigned length=16;
            io=(struct ciuki_socket_io){.size=sizeof(io),.version=1,.fd=fd,.buffer=WP(packet),.bytes=sizeof(packet),.flags=MSG_DONTWAIT,.address=WP(&from),.address_length=WP(&length)};
            r=native(CIUKI_SYS_RECVFROM,(uintptr_t)&io,0,0,0);
            if(r<0)continue;
            if(length!=16 || from.family!=AF_INET || from.port!=peer.port || from.address!=server)continue;
            if(cu_name_answer(packet,(unsigned)r,query,bytes,address,hostname,capacity)) { release(fd);return 1; }
            /* fx-resolvqual: a negative answer ends this server's attempts;
             * a Name Error (RCODE 3) ends the lookup (-1). */
            unsigned rcode=cu_name_negative(packet,(unsigned)r,query,bytes);
            if(rcode) { release(fd);return rcode==3 ? -1 : 0; }
        }
    }
    release(fd);return 0;
}
static uint16_t name_transaction(void)
{ static uint32_t serial;return (uint16_t)(__atomic_add_fetch(&serial,1,__ATOMIC_RELAXED)^(uintptr_t)NtCurrentTeb()); }
/* fx-resolvqual: LMHOSTS #INCLUDE targets (Windows 98 Resource Kit,
 * Appendix F): a UNC \\server\share\file through the network redirector
 * (//server/share/file), C:\path on the system drive, another drive letter
 * its /mnt/<letter> mount, as the native resolver (sdk/libciuki/names.c). */
struct ws_lmhosts { struct hosts_reader reader[CU_LMHOSTS_DEPTH]; unsigned used; };
static void *ws_lmhosts_open(void *ctx,const char *dos)
{
    struct ws_lmhosts *l=ctx;if(l->used==CU_LMHOSTS_DEPTH)return 0;
    char path[300];unsigned n=0;
    if(dos[0] && dos[1]==':' && ((dos[0]|32)>='a' && (dos[0]|32)<='z')) {
        if((dos[0]|32)!='c') { w32_copy(path,"/mnt/",5);path[5]=(char)(dos[0]|32);n=6; }
        dos+=2;
    }
    for(;*dos && !cu_name_space((unsigned char)*dos) && *dos!='#' && n+1<sizeof(path);dos++)path[n++]=*dos=='\\'?'/':*dos;
    if(!n || (*dos && !cu_name_space((unsigned char)*dos) && *dos!='#'))return 0;
    path[n]=0;
    int fd=native(CIUKI_SYS_OPEN,(uintptr_t)path,O_RDONLY|O_CLOEXEC,0,0);if(fd<0)return 0;
    struct hosts_reader *r=&l->reader[l->used++];*r=(struct hosts_reader){.fd=fd};return r;
}
static void ws_lmhosts_close(void *ctx,void *file)
{ struct ws_lmhosts *l=ctx;struct hosts_reader *r=file;release(r->fd);if(l->used)l->used--; }
/* fx-bc-nw6: after DNS, Windows 98 resolves through NetBIOS: the name cache,
 * WINS and broadcast in the node type's order (b/p/m/h, DHCP option 46,
 * Resource Kit "Changing TCP/IP Node Types"), then LMHOSTS. The kernel
 * engine (CIUKI_NETBIOS_RESOLVE) owns cache, WINS, node type and scope. */
static int ws_netbios(const char *name,uint32_t *address)
{
    unsigned char query[50];if(!cu_nbns_query(query,0,name,0x20))return 0;
    uint32_t found[8];
    struct ciuki_netbios_ncb q={.version=CIUKI_NETBIOS_VERSION,.size=sizeof(q),.buffer=WP(found),.length=sizeof(found),.command=CIUKI_NETBIOS_RESOLVE};
    w32_fill(q.callname,' ',15);
    for(unsigned i=0;name[i] && i<15;i++)q.callname[i]=(uint8_t)(name[i]>='a' && name[i]<='z'?name[i]-32:name[i]);
    q.callname[15]=0x20;
    int fd=native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/net",O_CLOEXEC,0,0);
    if(fd>=0) {
        int r=native(CIUKI_SYS_DEVCTL,(uintptr_t)fd,NET_NETBIOS,(uintptr_t)&q,sizeof(q));release(fd);
        if(r>=0 && !q.retcode && q.length>=4) { *address=found[0];return 1; }
    }
    struct hosts_reader reader={.fd=native(CIUKI_SYS_OPEN,(uintptr_t)"/system/settings/LMHOSTS",O_RDONLY|O_CLOEXEC,0,0)};
    if(reader.fd>=0) {
        struct ws_lmhosts includes={.used=0};struct cu_lmhosts_io io={hosts_next,ws_lmhosts_open,ws_lmhosts_close,&includes};
        int hit=cu_lmhosts_scan(&io,&reader,name,0x20,address,0,0);release(reader.fd);if(hit)return 1;
    }
    return 0;
}
static int ws_reverse(uint32_t address,char *name,unsigned cap)
{
    struct hosts_reader reader={.fd=native(CIUKI_SYS_OPEN,(uintptr_t)"/system/settings/HOSTS",O_RDONLY|O_CLOEXEC,0,0)};
    if(reader.fd>=0) { int found=cu_hosts_reverse(hosts_next,&reader,address,name,cap);release(reader.fd);if(found)return 1; }
    if(address==0x0100007f && cap>=10) { w32_copy(name,"localhost",10);return 1; }
    unsigned char query[90];unsigned bytes=(unsigned)cu_ptr_query(query,name_transaction(),address);
    struct ciuki_net_control c={.size=sizeof(c),.version=1};
    if(native(CIUKI_SYS_NET_INFO,CIUKI_NET_INFO_CONFIG,(uintptr_t)&c,sizeof(c),0)<0)return 0;
    unsigned count=c.count;for(unsigned i=0;i<count;i++) {
        c=(struct ciuki_net_control){.size=sizeof(c),.version=1,.index=i};
        if(native(CIUKI_SYS_NET_INFO,CIUKI_NET_INFO_CONFIG,(uintptr_t)&c,sizeof(c),0)<0)continue;
        /* Windows 98 asks the next DNS server only when one does not
         * respond (Resource Kit, "Using DNS for Name Resolution"). */
        for(unsigned d=0;d<3;d++)if(c.dns[d]) { int r=ws_name_exchange(query,bytes,c.dns[d],53,0,name,cap);if(r)return r>0; }
    }
    return 0;
}
static int resolve_pending(const char *name,uint32_t *address,struct ws_thread *t,char *canonical,unsigned cap) {
    if(!name||!*name)name="localhost";
    unsigned bytes=0;while(bytes<254 && name[bytes])bytes++;if(!bytes || bytes==254)return 11001;
    if(resolve_local_name(name,address,canonical,cap))return 0;
    struct ciuki_resolve_query q={.size=sizeof(q),.version=2,.action=CIUKI_RESOLVE_START,.name=WP(name),.name_bytes=bytes+1};
    int r=native(CIUKI_SYS_RESOLVE4,(uintptr_t)&q,0,0,0);if(r<0)return win_error(-r);
    lock();t->dns_token=q.token;unlock();
    q.name=q.name_bytes=0;
    while(q.status==4) {
        lock();int cancelled=t->cancelled || !starts;t->blocked=1;unlock();
        if(cancelled || call_hook(t,-1)) { q.action=CIUKI_RESOLVE_CANCEL;(void)native(CIUKI_SYS_RESOLVE4,(uintptr_t)&q,0,0,0);return 10004; }
        (void)native(CIUKI_SYS_SLEEP_MS,1,0,0,0);
        q.action=CIUKI_RESOLVE_POLL;r=native(CIUKI_SYS_RESOLVE4,(uintptr_t)&q,0,0,0);
        if(r<0) { q.action=CIUKI_RESOLVE_CANCEL;(void)native(CIUKI_SYS_RESOLVE4,(uintptr_t)&q,0,0,0);return win_error(-r); }
    }
    if(q.status) { if(!cu_name_equal(name,"localhost") && ws_netbios(name,address))return 0;return q.status==1?11001:q.status==2?11002:11003; }
    *address=q.address;return 0;
}
static int resolve_named(const char *name,uint32_t *address,char *canonical,unsigned cap)
{
    struct ws_thread *t=thread_data();if(!t)return 10055;
    lock();if(starts)t->cancelled=0;unlock();
    int error=resolve_pending(name,address,t,canonical,cap);
    lock();if(t->cancelled || !starts)error=10004;t->blocked=0;t->dns_token=0;unlock();thread_done(t);return error;
}
static int resolve(const char *name,uint32_t *address) { return resolve_named(name,address,0,0); }
void *W32API gethostbyname(const char *name) {
    if(!initialized())return 0; struct ws_thread *t=thread_data(); if(!t)return 0; uint32_t address;
    char canonical[254];canonical[0]=0;
    int error=resolve_named(name,&address,canonical,sizeof(canonical)); if(error) { thread_done(t);fail(error); return 0; }
    if(!name||!*name)name="localhost"; if(canonical[0])name=canonical; unsigned length=w32_strlen(name); w32_copy(t->name,name,length+1);
    t->address=address; t->aliases[0]=0; t->addresses[0]=(char *)&t->address; t->addresses[1]=0;
    t->host=(struct ws_hostent){t->name,t->aliases,AF_INET,4,t->addresses}; void *out=&t->host;thread_done(t);return out;
}
/* fx-resolvqual: the standard host name of the computer (Microsoft Learn,
 * gethostname): the first adapter's configured host name, "CiukiOS" without one. */
int W32API gethostname(char *out,int length)
{
    if(!initialized())return -1;
    struct ciuki_net_control c;const char *name=ws_interface(0,&c) && c.count && c.config.hostname[0] ? c.config.hostname : "CiukiOS";
    unsigned n=w32_strlen(name)+1;if(!out||length<(int)n)return fail(10014);w32_copy(out,name,n);return 0;
}
void *W32API getprotobyname(const char *name)
{
    if(!initialized())return 0;
    if(!name) { fail(10014);return 0; }
    int number=!w32_stricmp(name,"tcp")?IPPROTO_TCP:!w32_stricmp(name,"udp")?IPPROTO_UDP:!w32_stricmp(name,"icmp")?IPPROTO_ICMP:0;
    if(!number) { fail(11004);return 0; }
    struct ws_thread *t=thread_data();if(!t)return 0;
    const char *canonical=number==IPPROTO_TCP?"tcp":number==IPPROTO_UDP?"udp":"icmp";
    w32_copy(t->name,canonical,w32_strlen(canonical)+1);t->aliases[0]=0;
    t->protocol=(struct ws_protoent){t->name,t->aliases,(int16_t)number};void *out=&t->protocol;thread_done(t);return out;
}
void *W32API getprotobynumber(int number)
{
    if(number==IPPROTO_TCP)return getprotobyname("tcp");
    if(number==IPPROTO_UDP)return getprotobyname("udp");
    if(number==IPPROTO_ICMP)return getprotobyname("icmp");
    fail(initialized()?11004:10093);return 0;
}
static struct { const char *name; unsigned port; } const service_names[]={{"http",80},{"https",443},{"ftp",21},{"telnet",23},{"domain",53}};
void *W32API getservbyname(const char *name,const char *protocol)
{
    if(!initialized())return 0;if(!name) { fail(10014);return 0; }
    if(protocol && w32_stricmp(protocol,"tcp") && w32_stricmp(protocol,"udp")) { fail(11004);return 0; }
    for(unsigned i=0;i<sizeof(service_names)/sizeof(*service_names);i++)if(!w32_stricmp(name,service_names[i].name)) {
        if(protocol && !w32_stricmp(protocol,"udp") && service_names[i].port!=53)break;
        struct ws_thread *t=thread_data();if(!t)return 0;
        w32_copy(t->name,service_names[i].name,w32_strlen(service_names[i].name)+1);t->aliases[0]=0;
        t->service=(struct ws_servent){t->name,t->aliases,(int16_t)htons((uint16_t)service_names[i].port),
            (char *)(protocol && !w32_stricmp(protocol,"udp")?"udp":"tcp")};void *out=&t->service;thread_done(t);return out;
    }
    fail(11004);return 0;
}
void *W32API getservbyport(int port,const char *protocol)
{
    for(unsigned i=0;i<sizeof(service_names)/sizeof(*service_names);i++)if((uint16_t)port==htons((uint16_t)service_names[i].port))return getservbyname(service_names[i].name,protocol);
    fail(initialized()?11004:10093);return 0;
}
void *W32API gethostbyaddr(const char *address,int length,int family)
{
    if(!initialized())return 0;
    if(!address || length!=4 || family!=AF_INET) { fail(family!=AF_INET?10047:10014);return 0; }
    struct ws_thread *t=thread_data();if(!t)return 0;uint32_t ip;w32_copy(&ip,address,4);
    lock();if(starts)t->cancelled=0;unlock();
    int found=ws_reverse(ip,t->name,sizeof(t->name));
    lock();int cancelled=t->cancelled || !starts;unlock();
    if(!found || cancelled) { thread_done(t);fail(cancelled?10004:11004);return 0; }
    t->address=ip;t->aliases[0]=0;t->addresses[0]=(char *)&t->address;t->addresses[1]=0;
    t->host=(struct ws_hostent){t->name,t->aliases,AF_INET,4,t->addresses};void *out=&t->host;thread_done(t);return out;
}
#include "wscatalog.inc"
int W32API WSAConnect(uintptr_t s,const void *a,int n,void *caller,void *callee,void *sqos,void *gqos) { if(caller||callee||sqos||gqos)return fail(10045); return connect(s,a,n); }
uintptr_t W32API WSAJoinLeaf(uintptr_t s,const void *a,int n,void *caller,void *callee,void *sqos,void *gqos,unsigned flags) { (void)s;(void)a;(void)n;(void)caller;(void)callee;(void)sqos;(void)gqos;(void)flags; return fail(10045); }
static int overlapped_io(uintptr_t,struct ws_buffer *,unsigned,ULONG *,ULONG *,unsigned,void *,intptr_t,void *,void *,int);
/* fx-dplaylan round 4: the total of a vector, its NULL buffers refused
 * (WSAEFAULT); a datagram above one native transfer is WSAEMSGSIZE. */
static int vector_size(uintptr_t s,const struct ws_buffer *buffers,unsigned count,int sending,uint32_t *total)
{
    uint64_t n=0;
    for(unsigned i=0;i<count;i++) { if(buffers[i].length && !buffers[i].buffer)return 10014;n+=buffers[i].length; }
    if(n>UINT32_MAX)return 10055;
    if(sending && n>CIUKI_SOCKET_IO_MAX) {
        int stream=0;lock();for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==s) { stream=sockets[i].type==SOCK_STREAM;break; }unlock();
        if(!stream)return 10040;
    }
    *total=(uint32_t)n;return 0;
}
static int vector_io(uintptr_t s,struct ws_buffer *buffers,unsigned count,ULONG *done,ULONG *receive_flags,unsigned send_flags,void *address,intptr_t length,void *overlapped,void *completion,int sending) {
    if(!initialized())return -1; if(overlapped)return overlapped_io(s,buffers,count,done,receive_flags,send_flags,address,length,overlapped,completion,sending);
    if(completion)return fail(10022);
    if(!buffers||!count||count>16||!done||(!sending&&!receive_flags))return fail(10014);
    /* Receives need one chunk; blocking stream sends gather successive
     * chunks of the complete vector in transfer_ex, without a total-sized
     * allocation or a separate deadline/lease for each vector entry. */
    uint32_t total=0,bytes;int error=vector_size(s,buffers,count,sending,&total);if(error)return fail(error);
    bytes=total>CIUKI_SOCKET_IO_MAX?CIUKI_SOCKET_IO_MAX:total;
    const struct w32_services *services=w32_get_services(); if(!services||!services->alloc||!services->free)return fail(10055);
    char *data=services->alloc(services->opaque,bytes?bytes:1); if(!data)return fail(10055);
    unsigned at=0;
    unsigned moved=0,received=0;
    int r=transfer_ex(s,data,sending?total:bytes,(int)(sending?send_flags:*receive_flags),address,length,sending,0,&moved,&received,sending?buffers:0,count);
    if(r>=0 || (!sending && WSAGetLastError()==10040)) {
        *done=moved;
        if(!sending) { at=0;for(unsigned i=0;i<count && at<moved;i++) { unsigned n=buffers[i].length;if(n>moved-at)n=moved-at;w32_copy(buffers[i].buffer,data+at,n);at+=n; }*receive_flags=(received&MSG_TRUNC)?0x8000u:0; }
    }
    services->free(services->opaque,data,bytes?bytes:1); return r<0?-1:0;
}
int W32API WSASend(uintptr_t s,struct ws_buffer *b,unsigned n,ULONG *done,unsigned flags,void *ov,void *completion) { return vector_io(s,b,n,done,0,flags,0,0,ov,completion,1); }
int W32API WSARecv(uintptr_t s,struct ws_buffer *b,unsigned n,ULONG *done,ULONG *flags,void *ov,void *completion) { return vector_io(s,b,n,done,flags,0,0,0,ov,completion,0); }
int W32API WSASendTo(uintptr_t s,struct ws_buffer *b,unsigned n,ULONG *done,unsigned flags,const void *a,int length,void *ov,void *completion) { return vector_io(s,b,n,done,0,flags,(void *)a,length,ov,completion,1); }
int W32API WSARecvFrom(uintptr_t s,struct ws_buffer *b,unsigned n,ULONG *done,ULONG *flags,void *a,int *length,void *ov,void *completion) { return vector_io(s,b,n,done,flags,0,a,(intptr_t)length,ov,completion,0); }
static int addrinfo_query(const char *node,const char *service,const struct ws_addrinfo *hints,struct ws_addrinfo **out) {
    if(!initialized())return 10093; if(!out)return 10014; *out=0;
    struct ws_addrinfo h={0}; if(hints)h=*hints;
    if(h.flags&~(1|4|8))return 10022; if(h.family!=0&&h.family!=AF_INET)return 10047;
    if(h.socktype&&h.socktype!=SOCK_STREAM&&h.socktype!=SOCK_DGRAM)return 10044;
    if(h.protocol&&h.protocol!=IPPROTO_TCP&&h.protocol!=IPPROTO_UDP)return 10043;
    if((h.socktype==SOCK_STREAM&&h.protocol==IPPROTO_UDP)||(h.socktype==SOCK_DGRAM&&h.protocol==IPPROTO_TCP))return 10041;
    if(!node&&!service)return 11001; unsigned port=0;
    if(service) { if(!*service)return 10109; for(const char *p=service;*p;p++) { if(*p<'0'||*p>'9')return 10109; port=port*10+(unsigned)(*p-'0'); if(port>65535)return 10109; } }
    uint32_t address=(h.flags&1)?0:0x0100007f;
    if(node) { if(h.flags&4) { address=inet_addr(node); if(address==~0u&&w32_strcmp(node,"255.255.255.255"))return 11001; } else { int error=resolve(node,&address); if(error)return error; } }
    const struct w32_services *services=w32_get_services(); if(!services||!services->alloc||!services->free)return 10055;
    struct ws_answer *answer=services->alloc(services->opaque,sizeof(*answer)); if(!answer)return 10055; w32_fill(answer,0,sizeof(*answer));
    int type=h.socktype?h.socktype:h.protocol==IPPROTO_UDP?SOCK_DGRAM:SOCK_STREAM;
    answer->address=(struct ciuki_sockaddr_in){.family=AF_INET,.port=htons((uint16_t)port),.address=address};
    answer->info=(struct ws_addrinfo){.flags=h.flags,.family=AF_INET,.socktype=type,.protocol=type==SOCK_DGRAM?IPPROTO_UDP:IPPROTO_TCP,.length=16,.address=&answer->address};
    *out=&answer->info; return 0;
}
void W32API freeaddrinfo(struct ws_addrinfo *);
int W32API getaddrinfo(const char *node,const char *service,const struct ws_addrinfo *hints,struct ws_addrinfo **out) {
    if(!initialized())return 10093;if(!out)return 10014;*out=0;
    struct ws_thread *t=thread_data();if(!t)return WSAGetLastError();
    lock();if(starts)t->cancelled=0;unlock();
    int error=addrinfo_query(node,service,hints,out);
    lock();int cancelled=t->cancelled || !starts;unlock();
    if(cancelled) { if(!error && *out) { freeaddrinfo(*out);*out=0; }error=10004; }
    thread_done(t);return error;
}
void W32API freeaddrinfo(struct ws_addrinfo *info) { const struct w32_services *services=w32_get_services(); if(!services||!services->free)return; while(info) { struct ws_addrinfo *next=info->next; services->free(services->opaque,info,sizeof(struct ws_answer)); info=next; } }

#include "wsasync.inc"

/* WinINet's Unicode resolver imports share the existing native IPv4 path. */
int W32API GetAddrInfoW(const WCHAR *node,const WCHAR *service,const struct ws_addrinfo *hints,struct ws_addrinfo **out) {
  char n[254],s[32];
  if(out) *out=0;
  if(node) {unsigned i=0;for(;node[i] && i<sizeof(n)-1;i++) {if(node[i]>127)return 11001;n[i]=(char)node[i];}if(node[i])return 11001;n[i]=0;}
  if(service) {unsigned i=0;for(;service[i] && i<sizeof(s)-1;i++) {if(service[i]>127)return 10109;s[i]=(char)service[i];}if(service[i])return 10109;s[i]=0;}
  /* This resolver does not return a canonical-name allocation, so the wide
   * and narrow record layouts and allocation ownership are identical. */
  return getaddrinfo(node ? n : 0,service ? s : 0,hints,out);
}
void W32API FreeAddrInfoW(struct ws_addrinfo *info) {freeaddrinfo(info);}
const char *W32API inet_ntop(int family,const void *address,char *out,uint32_t cap) {
  if(family!=AF_INET) {fail(10047);return 0;}
  if(!address || !out) {fail(10014);return 0;}
  const uint8_t *a=address;char text[16],*p=text;
  for(unsigned i=0;i<4;i++) {p=decimal(p,a[i]);*p++=i==3 ? 0 : '.';}
  unsigned n=(unsigned)(p-text);if(cap<n) {fail(10014);return 0;}
  w32_copy(out,text,n);return out;
}
static int nameinfo_query(const struct ciuki_sockaddr_in *address,int bytes,char *host,uint32_t hostcap,char *service,uint32_t servicecap,int flags) {
  if(!initialized()) return 10093;
  if(!address || bytes<16 || (host && !hostcap) || (service && !servicecap) || (!host && !service)) return 10014;
  if(address->family!=AF_INET) return 10047;
  if(flags&~31) return 10022;
  char name[254],port[32];
  if(host) {
    if(!(flags&2) && ws_reverse(address->address,name,sizeof(name))) {
      if(flags&1) for(unsigned i=0;name[i];i++) if(name[i]=='.') {name[i]=0;break;}
    } else {
      if(flags&4) return 11001;
      if(!inet_ntop(AF_INET,&address->address,name,sizeof(name))) return 10014;
    }
    if(w32_strlen(name)>=hostcap) return 10014;
  }
  if(service) {
    const char *protocol=(flags&16) ? "udp" : "tcp";
    struct ws_servent *s=(flags&8) ? 0 : getservbyport(address->port,protocol);
    if(s) w32_copy(port,s->name,w32_strlen(s->name)+1);
    else *decimal(port,ntohs(address->port))=0;
    if(w32_strlen(port)>=servicecap) return 10014;
  }
  if(host) w32_copy(host,name,w32_strlen(name)+1);
  if(service) w32_copy(service,port,w32_strlen(port)+1);
  return 0;
}

/* Hold the result lifetime through final output publication, including a
 * reverse query which releases its private UDP lease before formatting. */
int W32API getnameinfo(const struct ciuki_sockaddr_in *address,int bytes,char *host,uint32_t hostcap,char *service,uint32_t servicecap,int flags) {
    if(!initialized())return 10093;
    struct ws_thread *t=thread_data();if(!t)return WSAGetLastError();
    lock();if(starts)t->cancelled=0;unlock();
    int error=nameinfo_query(address,bytes,host,hostcap,service,servicecap,flags);
    lock();if(t->cancelled || !starts)error=10004;unlock();thread_done(t);return error;
}

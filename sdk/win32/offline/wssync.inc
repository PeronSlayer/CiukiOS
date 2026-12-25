/* Retained native descriptors never outlive final cleanup. Native sockets
 * always use O_NONBLOCK; public blocking mode belongs to the Winsock handle.
 * Every transport wait returns to this cancellation boundary. */
struct ws_lease {
    uintptr_t owner,tid,socket;
    uint32_t generation;
    uint64_t serial;
    uint8_t used,cancelled,blocked,nonblocking;
};
static struct ws_lease leases[CIUKI_OPEN_MAX];
static uint64_t lease_serial;
/* fx-q3net2: a call that makes exactly one native call and never waits
 * (a nonblocking transfer, FIONREAD/FIONBIO, a zero-timeout select, the
 * option, name and shutdown calls) pins the socket's own descriptor
 * instead of duplicating it, as Wine 10.0 uses its cached unix fd
 * (dlls/ntdll/unix/server.c server_get_unix_fd/get_cached_fd) and Windows
 * references the handle's object inside the one system call. The pin keeps
 * the descriptor number from being closed, and so from being reused for
 * another socket, until the call returns: closesocket and final WSACleanup
 * wait for the pins of a descriptor before closing it (close_pins_wait),
 * and a pinned call that a close or cleanup overtook returns WSAEINTR, as a
 * duplicated lease did (close_finish, WSACleanup mark both). A terminated
 * thread's pins are dropped by thread_cleanup. Calls that may wait keep the
 * duplicated lease: their wait is the cancellation boundary. */
#define WS_PINS 64u
struct ws_pin {
    uintptr_t owner,tid,socket;
    uint32_t generation;
    uint8_t used,cancelled;
};
static struct ws_pin pins[WS_PINS];
#ifdef W32_HOST_MODEL
static unsigned pin_peak,pin_fallbacks;
#endif
static void *async_proc(const char *,const char *);
/* Share these repeated wait/ownership boundaries to retain wsock32's 64 KiB
 * image slot at the production -O1 setting. */
static __attribute__((noinline)) void lease_add(int fd,int nonblocking,uintptr_t socket_)
{
    leases[fd]=(struct ws_lease){.owner=(uintptr_t)NtCurrentTeb(),
        .tid=(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread,.generation=generation,
        .serial=++lease_serial,.used=1,.nonblocking=(uint8_t)nonblocking,.socket=socket_};
}
static int blocking_current(void)
{
    uintptr_t owner=(uintptr_t)NtCurrentTeb(),tid=(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread;
    for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)if(leases[i].used && leases[i].blocked &&
        leases[i].owner==owner && leases[i].tid==tid)return 1;
    for(unsigned i=0;i<64;i++)if(threads[i] && threads[i]->owner==owner && threads[i]->tid==tid && threads[i]->blocked)return 1;
    return 0;
}
static __attribute__((noinline)) uint64_t sync_now(void)
{
    struct ciuki_timespec t={0};
    (void)native(CIUKI_SYS_CLOCK_GETTIME,CLOCK_MONOTONIC,(uintptr_t)&t,0,0);
    return (uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;
}
static int lease_cancelled(int fd)
{
    lock();int yes=!starts || leases[fd].cancelled || leases[fd].generation!=generation;unlock();
    return yes;
}
/* Win32 is preemptive: its default wait does not dispatch messages. A
 * callable no-op represents that default when clients save/restore a hook. */
static BOOL W32API default_hook(void) { return 0; }
static __attribute__((noinline)) int call_hook(struct ws_thread *t,int fd)
{
    BOOL (W32API *hook)(void)=t->hook?t->hook:default_hook;
    for(;;) {
        lock();int cancelled=!starts || t->cancelled || (fd>=0 && leases[fd].cancelled);unlock();
        if(cancelled)return -EINTR;
        if(!hook())break;
    }
    return 0;
}
static int sync_pause(int fd,uint64_t deadline)
{
    if(lease_cancelled(fd))return -EINTR;
    if(sync_now()>=deadline)return -ETIMEDOUT;
    struct ws_thread *t=thread_data();if(!t)return -ENOBUFS;
    lock();if(!leases[fd].blocked && starts && !leases[fd].cancelled)t->cancelled=0;leases[fd].blocked=1;unlock();
    /* Keep blocked set until release, including between callbacks. A hook
     * can cancel its own call, but cannot enter another blocking API. */
    int r=call_hook(t,fd);thread_done(t);if(r)return r;
    if(lease_cancelled(fd))return -EINTR;
    (void)native(CIUKI_SYS_SLEEP_MS,1,0,0,0);return 0;
}
static uint64_t sync_deadline(uintptr_t h,int sending)
{
    unsigned ms=0;lock();for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==h)
        { ms=sending?sockets[i].send_ms:sockets[i].receive_ms;break; }
    unlock();
    return ms?sync_now()+ms:UINT64_MAX;
}
static int sync_ready(int fd,int events,uint64_t deadline)
{
    for(;;) {
        if(lease_cancelled(fd))return -EINTR;
        struct ciuki_pollfd p={fd,(int16_t)events,0};
        int r=native(CIUKI_SYS_POLL,(uintptr_t)&p,1,0,0);
        if(r<0)return r;if(r)return 0;
        r=sync_pause(fd,deadline);if(r)return r;
    }
}
BOOL W32API WSAIsBlocking(void)
{ lock();int yes=blocking_current();unlock();return yes; }
int W32API WSACancelBlockingCall(void)
{
    lock();if(!starts) { unlock();return fail(10093); }
    uintptr_t owner=(uintptr_t)NtCurrentTeb(),tid=(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread;
    int found=0;for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)if(leases[i].used && leases[i].blocked &&
        leases[i].owner==owner && leases[i].tid==tid) { leases[i].cancelled=1;found=1; }
    for(unsigned i=0;i<64;i++)if(threads[i] && threads[i]->owner==owner && threads[i]->tid==tid && (threads[i]->blocked || found)) { threads[i]->cancelled=1;found=1; }
    unlock();return found?0:fail(10022);
}
void *W32API WSASetBlockingHook(void *hook)
{
    if(!initialized())return 0;if(!hook) { fail(10014);return 0; }
    struct ws_thread *t=thread_data();if(!t)return 0;
    void *old=t->hook?(void *)t->hook:(void *)default_hook;t->hook=hook;thread_done(t);return old;
}
int W32API WSAUnhookBlockingHook(void)
{
    if(!initialized())return -1;struct ws_thread *t=thread_data();if(!t)return -1;t->hook=0;thread_done(t);return 0;
}
static void thread_cleanup(uintptr_t owner,uintptr_t tid)
{
    lock();
    /* A committed close may have detached/reused its native fd. Its slot
     * still accounts for cleanup, independently of the current fd lease. */
    for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].close_serial &&
        (!owner || sockets[i].close_owner==owner) && sockets[i].close_tid==tid)sockets[i].close_serial=0;
    for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)if(leases[i].used && (!owner || leases[i].owner==owner) && leases[i].tid==tid) {
        for(unsigned j=0;j<WS_SLOTS;j++)if(sockets[j].handle==leases[i].socket && sockets[j].fd<0)sockets[j].handle=0;
        (void)native(CIUKI_SYS_CLOSE,i,0,0,0);leases[i].used=0;
    }
    /* fx-q3net2: a pin owns no descriptor; dropping it lets a waiting
     * closesocket or WSACleanup close the socket's own one. */
    for(unsigned i=0;i<WS_PINS;i++)if(pins[i].used && (!owner || pins[i].owner==owner) && pins[i].tid==tid)pins[i].used=0;
    for(unsigned i=0;i<64;i++)if(threads[i] && (!owner || threads[i]->owner==owner) && threads[i]->tid==tid) {
        if(threads[i]->dns_token) {
            struct ciuki_resolve_query q={.size=sizeof(q),.version=2,.action=CIUKI_RESOLVE_CANCEL,.token=threads[i]->dns_token};
            (void)native(CIUKI_SYS_RESOLVE4,(uintptr_t)&q,0,0,0);
        }
        thread_free(i);break;
    }
    unlock();
}
void W32API CiukiWinsockThreadExit(void)
{
    thread_cleanup((uintptr_t)NtCurrentTeb(),(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread);
}
/* kernel32 calls this only after the native victim has stopped (or just
 * before self-termination). Its TEB may already be unmapped; never read it. */
void W32API CiukiWinsockThreadCleanup(DWORD tid)
{
    thread_cleanup(0,tid);
}

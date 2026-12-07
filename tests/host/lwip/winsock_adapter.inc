/* Actual facade/native adapter, no Linux socket substitutions. */
extern void *ws_test_pointer(uint32_t);
static void (*facade_close_option)(void);
void ws_test_close_probe(void (*probe)(void)) { facade_close_option=probe; }
/* fx-q3net2: native calls the facade made, by syscall number, and a probe
 * that runs inside a selected thread's next receive (before the transfer). */
static _Atomic unsigned ws_native_counts[128];
static void (*_Atomic ws_receive_probe)(void);
static _Atomic uintptr_t ws_receive_probe_thread;
static void ws_native_counts_clear(void) { for(unsigned i=0;i<128;i++)atomic_store(&ws_native_counts[i],0); }
static unsigned ws_native_total(void) { unsigned n=0;for(unsigned i=0;i<128;i++)n+=atomic_load(&ws_native_counts[i]);return n; }
int32_t ws_native_model(uint32_t op,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d)
{
    if(op<128 && op!=CIUKI_SYS_SLEEP_MS)atomic_fetch_add(&ws_native_counts[op],1);
    if(op==CIUKI_SYS_RECVFROM && atomic_load(&ws_receive_probe) && atomic_load(&ws_receive_probe_thread)==(uintptr_t)pthread_self()) {
        void (*probe)(void)=atomic_exchange(&ws_receive_probe,NULL);probe();
    }
    if(op==CIUKI_SYS_SLEEP_MS) { cu_sleep((unsigned)a);return 0; }
    if(op==CIUKI_SYS_CLOCK_GETTIME) {
        struct ciuki_timespec *t=(void *)b;uint64_t now=cu_now();
        *t=(struct ciuki_timespec){.tv_sec=(int64_t)(now/1000),.tv_nsec=(int)(now%1000)*1000000};return 0;
    }
    if(op==CIUKI_SYS_SOCKET)return net_socket_create(&client,(int)a,(int)b,(int)c);
    if(op==CIUKI_SYS_CLOSE)return file_close(&client,(int)a);
    if(op==CIUKI_SYS_OPEN)return -ENOENT;
    if(op==CIUKI_SYS_FCNTL) {
        sys_prot_t f=sys_arch_protect();struct proc_object *o=file_fd_object(&client,(int)a);int r=-EBADF;
        unsigned *flags=o?net_socket_flags(o):0;
        if(flags) {
            if(b==F_DUPFD_CLOEXEC) {
                r=file_fd_slot(&client,0);
                if(r>=0) { o->retain(o);client.fds[r]=(struct proc_fd){o,FD_CLOEXEC};net_fd_changed(&client,(unsigned)r); }
            } else if(b==F_GETFL)r=(int)*flags;
            else if(b==F_SETFL) { *flags=(unsigned)c;r=0; }
        }
        sys_arch_unprotect(f);return r;
    }
    if(op==CIUKI_SYS_BIND)return net_socket_bind(&client,(int)a,(void *)b,NULL);
    if(op==CIUKI_SYS_CONNECT)return net_socket_connect(&client,(int)a,(void *)b,NULL);
    if(op==CIUKI_SYS_LISTEN)return net_socket_listen(&client,(int)a,(int)b,NULL);
    if(op==CIUKI_SYS_ACCEPT) { int fd=net_socket_accept(&client,(int)a,(void *)b,NULL);if(fd>=0 && c)*(unsigned *)c=16;return fd; }
    if(op==CIUKI_SYS_SHUTDOWN)return net_socket_shutdown(&client,(int)a,(unsigned)b,NULL);
    if(op==CIUKI_SYS_SOCKNAME) { int r=net_socket_name(&client,(int)a,(unsigned)b,(void *)c,NULL);if(!r)*(unsigned *)d=16;return r; }
    if(op==CIUKI_SYS_SOCKOPT) {
        struct ciuki_socket_option *q=(void *)a;
        if(q->operation==CIUKI_SOCKOPT_CLOSE_WAIT_UDP)return file_socket_close_wait_udp(&client,q->fd);
        unsigned n=q->operation?q->length:*(unsigned *)ws_test_pointer(q->length);
        int r=net_socket_option(&client,q->fd,q->operation,q->level,q->name,ws_test_pointer(q->value),&n,NULL);
        if(!q->operation && q->name==SO_TX_BYTES && facade_close_option) {
            void (*probe)(void)=facade_close_option;facade_close_option=NULL;probe();
        }
        if(!r && !q->operation)*(unsigned *)ws_test_pointer(q->length)=n;return r;
    }
    if(op==CIUKI_SYS_SENDTO || op==CIUKI_SYS_RECVFROM) {
        struct ciuki_socket_io *q=(void *)a;void *buffer=ws_test_pointer(q->buffer),*addr=ws_test_pointer(q->address);unsigned flags=0;
        int r=op==CIUKI_SYS_SENDTO?net_socket_io(&client,q->fd,buffer,q->bytes,q->flags,addr,true,NULL):
            net_socket_receive(&client,q->fd,buffer,q->bytes,q->flags,addr,NULL,&flags);
        if(r>=0 && op==CIUKI_SYS_RECVFROM) {
            if(q->reserved[0])*(unsigned *)ws_test_pointer(q->reserved[0])=flags;
            if(addr)*(unsigned *)ws_test_pointer(q->address_length)=16;
        }
        return r;
    }
    if(op==CIUKI_SYS_POLL)return net_poll(&client,(void *)a,(unsigned)b,(int)c,NULL);
    if(op==CIUKI_SYS_RESOLVE4) {
        struct ciuki_resolve_query *q=(void *)a;
        return net_resolve_query(&client,q,q->action==CIUKI_RESOLVE_START?ws_test_pointer(q->name):NULL);
    }
    if(op==CIUKI_SYS_NET_INFO) {
        struct ciuki_net_control *q=(void *)b;
        int r=net_stack_config(q->index,CIUKI_NETCTL_GET,q);
        if(!r)q->count=1;
        return r;
    }
    CHECK(false);return -ENOSYS;
}

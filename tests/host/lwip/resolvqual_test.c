/* fx-resolvqual: the CiukiOS endpoint for the independent-peer name
 * resolution qualification (tests/host/net/test_resolvqual.py).
 *
 * Production units on the pinned lwIP 2.2.1 stack (resolvqual_build.py):
 * the Ethernet port, DHCP client and DNS server wiring (stack.c), the kernel
 * resolver (sockets.c net_resolve / net_resolve_query), the settings
 * transactions (control.c, NET_INFO), the NetBIOS engine and its lwIP
 * binding (netbios.c, netbios_runtime.c: UDP 137/138 through the IP input
 * hook, the DOS-VM submission path) and the Win32 Winsock facade
 * (sdk/win32/offline/wsock.c). The Ethernet port is a TAP device on a
 * bridge inside a private network namespace; the peers are the host
 * distribution's dnsmasq (DHCP and DNS) and Samba nmbd (WINS, broadcast).
 *
 * Fixtures (stated in docs/validation/fx-resolvqual.md): the process and
 * descriptor model of stack_test.c, network_name_policy_node (a copy of
 * src/kernel/fs/network_runtime.c over a fixture WINS setting instead of the
 * machine VFS), the NIC driver's interface count for NET_INFO, and the
 * settings folder (RESOLVQUAL_ROOT on the host).
 *
 * Commands (one per line; every answer ends with a line DONE or ERR ...):
 *   attach <hostname> | wait-lease <ms> | show | renew | release
 *   static <ip> <mask> <gw> <dns1,dns2,dns3> <domain|-> | dhcp
 *   resolve <name>            kernel net_resolve (synchronous v1)
 *   resolveq <name>           kernel net_resolve_query (asynchronous v2)
 *   ws-name <name> | ws-addr <ip> | ws-ai <name> | ws-ni <ip> | ws-host
 *   nb <name> <suffix-hex>    NB_RESOLVE in the engine (cache, WINS, broadcast)
 *   nb-preload <path|->       LMHOSTS #PRE lines -> NB_PRELOAD (names.c logic); - purges
 *   nb-add <name> <suffix>    NCB ADDNAME (registered with WINS by node type)
 *   nb-astat <name>           NCB ASTAT of a remote name (node status)
 *   wins <mode> [w1] [w2]     0 DHCP, 1 manual, 2 disabled (Network applet)
 *   clock <ms>                advance the monotonic clock (cache expiry)
 *   counters                  DNS and NBNS frames sent since the last call
 *   quit
 * SPDX-License-Identifier: MIT */
#include "lwip/api.h"
#include "lwip/tcpip.h"
#include "lwip/dns.h"
#include "lwip/dhcp.h"
#include "../../../src/kernel/net/lwip/workspace.h"
#include "../../../src/kernel/net/netbios.h"
#include "../../../src/kernel/net/netbios_runtime.h"
#include "../../../sdk/libciuki/name_wire.h"
#include <ciuki/net_stack.h>
#include <ciuki/net_control.h>
#include <ciuki/files.h>
#include <ciuki/desktop.h>
#include <ciuki/signal.h>
#include "../security/subject_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>
#define CHECK(e) do { if (!(e)) { fprintf(stderr,"FAIL line %u: %s\n",__LINE__,#e); abort(); } } while (0)
int tap_open(const char *);int tap_read(int,void *,unsigned,int);int tap_write(int,const void *,unsigned);
int command_line(char *,unsigned);void say(const char *);
int host_open(const char *);int host_read(int,void *,unsigned);void host_close(int);void quit_now(int);

/* ---- process and descriptor model (as tests/host/lwip/stack_test.c) ------ */
struct task *g_current;
struct desktop_ledger desktop_objects;
void *cu_test_calloc(size_t count, size_t bytes) { return calloc(count, bytes); }
static struct process client;
static struct proc_fd fds[CIUKI_OPEN_MAX];
static _Thread_local struct proc_thread thread;
bool desktop_object_is_channel(const struct proc_object *o) { (void)o; return false; }
struct proc_thread *proc_thread_for(const struct task *t) { (void)t; thread.process=&client; return &thread; }
struct process *proc_current(void) { return &client; }
bool proc_signal_caught(struct proc_thread *t) { return t->pending; }
void proc_signal_pipe(struct proc_thread *t) { (void)t; }
struct proc_object *file_fd_object(const struct process *p,int32_t fd) { return fd<0 || fd>=CIUKI_OPEN_MAX ? NULL : p->fds[fd].object; }
int file_fd_slot(const struct process *p,unsigned start) { for (unsigned i=start;i<CIUKI_OPEN_MAX;i++) if (!p->fds[i].object) return (int)i; return -EMFILE; }
static void reserved_ref(struct proc_object *o) { (void)o; }
static struct proc_object reserved={reserved_ref,reserved_ref,false};
int file_fd_reserve(struct process *p) { int fd=file_fd_slot(p,0);if(fd>=0)p->fds[fd]=(struct proc_fd){&reserved,0};return fd; }
int file_fd_publish(struct process *p,int fd,struct proc_object *o,uint32_t flags) { if(p->state==PROC_STOPPING||p->fds[fd].object!=&reserved)return -EBADF;p->fds[fd]=(struct proc_fd){o,flags};net_fd_changed(p,(unsigned)fd);return fd; }
void file_fd_cancel(struct process *p,int fd) { if(p->fds[fd].object==&reserved)p->fds[fd]=(struct proc_fd){0}; }
struct file_description *file_fd(const struct process *p,int32_t fd) { (void)p;(void)fd;return NULL; }
struct desktop_description *desktop_fd(const struct process *p,int32_t fd) { (void)p;(void)fd;return NULL; }
uint32_t file_description_count(void) { return 0; }
int file_close(struct process *p,int32_t fd)
{
    struct proc_object *o=file_fd_object(p,fd); if (!o) return -EBADF;
    p->fds[fd]=(struct proc_fd){0}; net_fd_changed(p,(unsigned)fd); o->release(o); return 0;
}
int file_socket_close_wait_udp(struct process *p,int32_t fd)
{
    sys_prot_t f=sys_arch_protect();struct proc_object *o=file_fd_object(p,fd);
    int error=!o?-EBADF:!net_socket_object(o)?-ENOTSOCK:0;
    if(!error) { p->fds[fd]=(struct proc_fd){0};net_fd_changed(p,(unsigned)fd); }
    sys_arch_unprotect(f);return error?error:net_socket_close_wait_udp(o);
}
void input_snapshot(struct input_stats *out) { memset(out,0,sizeof(*out)); }
int copy_from_user(void *out,uint32_t pointer,uint32_t bytes) { (void)out;(void)pointer;(void)bytes; return -EFAULT; }
int copy_to_user(uint32_t pointer,const void *in,uint32_t bytes) { (void)pointer;(void)in;(void)bytes; return -EFAULT; }
int ua_pin(struct uaddr *space,struct ua_pin *pin,uint32_t pointer,uint32_t bytes,bool write)
{ (void)space;(void)pin;(void)pointer;(void)bytes;(void)write; return -EFAULT; }
void ua_unpin(struct uaddr *space,struct ua_pin *pin) { (void)space; (void)pin; }
/* netbios_runtime.c's kernel allocators. */
void *(kzalloc)(size_t n) { return calloc(1, n); }
void kfree(void *p) { free(p); }
/* fs_contig_alloc/fs_contig_free (FS_HOST declarations): resolvqual_posix.c. */

/* ---- the NIC: a TAP device ------------------------------------------------- */
static int tap = -1;
static uint8_t mac[6] = {0x02, 0xc1, 0x0c, 0x05, 0x00, 0x01};
static _Atomic unsigned dns_sent[256], nbns_unicast[256], nbns_broadcast, dhcp_sent;
static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
int net_stack_transmit(unsigned index, const void *data, unsigned bytes)
{
    if (index) return -ENODEV;
    const uint8_t *f = data;
    if (bytes >= 42 && be16(f + 12) == 0x800 && f[23] == 17) {
        unsigned hl = (f[14] & 15u) * 4u, port = be16(f + 14 + hl + 2);
        if (port == 53) dns_sent[f[33]]++;
        if (port == 137) { if (f[33] == 255) nbns_broadcast++; else nbns_unicast[f[33]]++; }
        if (port == 67) dhcp_sent++;
    }
    return tap_write(tap, data, bytes) ? -EIO : 0;
}
static void *tap_reader(void *unused)
{
    (void)unused; static uint8_t frame[2048];
    for (;;) {
        int n = tap_read(tap, frame, sizeof(frame), 100);
        if (n >= 14 && n <= 1514) net_stack_input(0, frame, (unsigned)n);
        net_stack_watch(); net_stack_link(0, true);
    }
    return NULL;
}
/* Boot settings of the adapter (net/settings.c in the kernel). */
static struct ciuki_net_config boot;
void net_settings_get(unsigned index, struct ciuki_net_config *out) { if (!index) *out = boot; }
int net_settings_save(unsigned index, const struct ciuki_net_config *in) { if (!index) boot = *in; return 0; }

/* ---- the Network applet's WINS setting and network_name_policy_node -------
 * Copy of src/kernel/fs/network_runtime.c network_name_policy_node with the
 * machine VFS router replaced by these three fields. */
static unsigned wins_mode;           /* 0 DHCP, 1 manual, 2 disabled */
static uint32_t wins_manual[2];
static char wins_scope[64];
unsigned net_stack_netbios(uint32_t *,char *,unsigned *);
unsigned network_name_policy_node(uint32_t wins[12],char scope[64],unsigned *node)
{
    *node=1;memcpy(scope,wins_scope,64);
    if(wins_mode==2)return 0;
    if(wins_mode==1) {unsigned n=0;for(unsigned i=0;i<2;i++)if(wins_manual[i])wins[n++]=wins_manual[i];*node=n ? 8 : 1;return n;}
    char acquired[64]={0};unsigned dhcp=0,count=net_stack_netbios(wins,acquired,&dhcp);
    if(!scope[0])memcpy(scope,acquired,64);
    *node=dhcp ? dhcp : count ? 4 : 1;return count;
}

/* ---- the native call boundary of the Winsock facade ----------------------- */
extern void *ws_test_pointer(uint32_t);
/* Files and /dev/net take reserved slots of the process descriptor table,
 * as kernel descriptors do: 0 none, -1 /dev/net, n > 0 the host fd + 1. */
static int file_map[CIUKI_OPEN_MAX];
static int netbios_call(struct ciuki_netbios_ncb *q, void *buffer);
int32_t ws_native_model(uint32_t op,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d)
{
    if(op==CIUKI_SYS_SLEEP_MS) { cu_sleep((unsigned)a);return 0; }
    if(op==CIUKI_SYS_CLOCK_GETTIME) {
        struct ciuki_timespec *t=(void *)b;uint64_t now=cu_now();
        *t=(struct ciuki_timespec){.tv_sec=(int64_t)(now/1000),.tv_nsec=(int)(now%1000)*1000000};return 0;
    }
    if(op==CIUKI_SYS_SOCKET)return net_socket_create(&client,(int)a,(int)b,(int)c);
    if(op==CIUKI_SYS_OPEN) {
        const char *path=(const char *)a;bool device=!strcmp(path,"/dev/net");
        int host=device ? 0 : host_open(path);if(host<0)return -ENOENT;
        sys_prot_t f=sys_arch_protect();int fd=file_fd_reserve(&client);if(fd>=0)file_map[fd]=device ? -1 : host+1;sys_arch_unprotect(f);
        if(fd<0 && !device)host_close(host);
        return fd;
    }
    if(op==CIUKI_SYS_READ && a<CIUKI_OPEN_MAX && file_map[a]>0)return host_read(file_map[a]-1,(void *)b,(unsigned)c);
    if(op==CIUKI_SYS_CLOSE && a<CIUKI_OPEN_MAX && file_map[a]) {
        if(file_map[a]>0)host_close(file_map[a]-1);
        sys_prot_t f=sys_arch_protect();file_map[a]=0;file_fd_cancel(&client,(int)a);sys_arch_unprotect(f);return 0;
    }
    if(op==CIUKI_SYS_DEVCTL && a<CIUKI_OPEN_MAX && file_map[a]==-1 && b==NET_NETBIOS && d==sizeof(struct ciuki_netbios_ncb)) {
        struct ciuki_netbios_ncb *q=(void *)c;return netbios_call(q,ws_test_pointer(q->buffer));
    }
    if(op==CIUKI_SYS_CLOSE) { sys_prot_t f=sys_arch_protect();int r=file_close(&client,(int)a);sys_arch_unprotect(f);return r; }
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
    if(op==CIUKI_SYS_SOCKOPT) {
        struct ciuki_socket_option *q=(void *)a;
        if(q->operation==CIUKI_SOCKOPT_CLOSE_WAIT_UDP)return file_socket_close_wait_udp(&client,q->fd);
        unsigned n=q->operation?q->length:*(unsigned *)ws_test_pointer(q->length);
        int r=net_socket_option(&client,q->fd,q->operation,q->level,q->name,ws_test_pointer(q->value),&n,NULL);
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
    if(op==CIUKI_SYS_NET_INFO && a==CIUKI_NET_INFO_CONFIG) {
        /* syscalls.c NET_INFO: net_control(GET); the NIC layer (absent
         * here) reports the adapter count. */
        struct ciuki_net_control *q=(void *)b;unsigned index=q->index;
        memset(q,0,sizeof(*q));q->version=1;q->size=sizeof(*q);q->index=index;
        int e=net_control(CIUKI_NETCTL_GET,q);q->count=1;return e;
    }
    fprintf(stderr,"unexpected native call %u\n",op);abort();
}

/* ---- NetBIOS engine requests (DOS-VM submission path of netbios_runtime) -- */
static struct nb_client *nb;
struct nb_wait { struct nb_request r; _Atomic int done; };
static void nb_done(struct nb_request *r) { atomic_store(&((struct nb_wait *)r->context)->done,1);cu_changed(); }
static int netbios_call(struct ciuki_netbios_ncb *q, void *buffer)
{
    if(!nb && netbios_vm_open(&nb))return -ENODEV;
    struct nb_wait *w=calloc(1,sizeof(*w));if(!w)return -ENOMEM;
    w->r=(struct nb_request){.command=q->command,.lana=q->lana,.lsn=q->lsn,.num=q->num,.rto=q->rto,.sto=q->sto,
        .buffer=buffer,.length=q->length,.client=nb,.complete=nb_done,.context=w,
        .privileged=q->command==NB_RESOLVE || q->command==NB_PRELOAD};
    memcpy(w->r.callname,q->callname,16);memcpy(w->r.name,q->name,16);
    int e=netbios_vm_submit(&w->r);
    while(!e && !atomic_load(&w->done)) { unsigned seq=cu_change_snapshot();if(!atomic_load(&w->done))cu_wait_change(seq,cu_now()+50); }
    if(!e) { q->retcode=w->r.retcode;q->length=w->r.out_length; }
    free(w);return e;
}

/* ---- Winsock facade entry points ---------------------------------------- */
extern void ws_test_enter(void),ws_test_exit(void);
extern int ws_test_startup(void),WSAGetLastError(void);
extern void *ws_gethostbyname(const char *),*ws_gethostbyaddr(const char *,int,int);
extern int ws_getaddrinfo(const char *,const char *,const void *,void **);
extern void ws_freeaddrinfo(void *);
extern int ws_gethostname(char *,int);
extern int ws_getnameinfo(const void *,int,char *,uint32_t,char *,uint32_t,int);
struct facade_host { char *name,**aliases;int16_t family,length;char **addresses; };
struct facade_ai { int flags,family,socktype,protocol;uint32_t length;char *canonname;struct ciuki_sockaddr_in *address;struct facade_ai *next; };

/* ---- commands ------------------------------------------------------------- */
static char text[2048];
static const char *dotted(uint32_t a,char out[16])
{ const uint8_t *b=(const void *)&a;snprintf(out,16,"%u.%u.%u.%u",b[0],b[1],b[2],b[3]);return out; }
static uint32_t parse_ip(const char *s) { ip4_addr_t a;return s && ip4addr_aton(s,&a) ? ip4_addr_get_u32(&a) : 0; }
static void show(void)
{
    struct ciuki_net_control r={.version=1,.size=sizeof(r)};
    int e=net_control(CIUKI_NETCTL_GET,&r);
    char ip[16],mask[16],gw[16],d0[16],d1[16],d2[16],w0[16],w1[16],domain[128];
    uint32_t wins[12]={0};char scope[64]={0};unsigned node=0,count=net_stack_netbios(wins,scope,&node);
    uint32_t pw[12]={0};char ps[64];unsigned pnode=0,pcount=network_name_policy_node(pw,ps,&pnode);
    net_stack_search_domain(domain);
    snprintf(text,sizeof(text),"CONFIG error=%d dhcp=%u address=%s mask=%s gateway=%s dns=%s,%s,%s lease=%u remaining=%u "
        "search=%s dhcp_wins=%u:%s,%s dhcp_node=%u scope=%s policy_node=%u policy_wins=%u hostname=%s",e,r.config.dhcp,
        dotted(r.address,ip),dotted(r.mask,mask),dotted(r.gateway,gw),dotted(r.dns[0],d0),dotted(r.dns[1],d1),dotted(r.dns[2],d2),
        r.lease_seconds,r.lease_remaining,domain[0]?domain:"-",count,dotted(wins[0],w0),dotted(wins[1],w1),node,scope[0]?scope:"-",
        pnode,pcount,r.config.hostname);
    say(text);
}
static int set_config(struct ciuki_net_config *c,unsigned operation)
{
    struct ciuki_net_control r={.version=1,.size=sizeof(r)};
    int e=net_control(CIUKI_NETCTL_GET,&r);if(e)return e;
    if(c)r.config=*c;
    return net_control(operation,&r);
}
static void print_host(const char *tag,struct facade_host *h,uint64_t began)
{
    char ip[16];int n=snprintf(text,sizeof(text),"%s ok=%d error=%d elapsed_ms=%llu",tag,h!=NULL,h?0:WSAGetLastError(),
        (unsigned long long)(cu_now()-began));
    if(h) {
        n+=snprintf(text+n,sizeof(text)-(size_t)n," name=%s addresses=",h->name);
        for(unsigned i=0;h->addresses[i];i++) { uint32_t a;memcpy(&a,h->addresses[i],4);n+=snprintf(text+n,sizeof(text)-(size_t)n,"%s%s",i?",":"",dotted(a,ip)); }
        n+=snprintf(text+n,sizeof(text)-(size_t)n," aliases=");
        for(unsigned i=0;h->aliases[i];i++)n+=snprintf(text+n,sizeof(text)-(size_t)n,"%s%s",i?",":"",h->aliases[i]);
    }
    say(text);
}
static void nb_name(uint8_t out[16],const char *name,unsigned suffix)
{
    memset(out,' ',15);
    for(size_t i=0;name[i] && i<15;i++) { unsigned c=(unsigned char)name[i];out[i]=(uint8_t)(c>='a' && c<='z'?c-32:c); }
    out[15]=(uint8_t)suffix;
}
static void nb_command(const char *name,unsigned suffix)
{
    uint32_t found[8]={0};struct ciuki_netbios_ncb q={.version=CIUKI_NETBIOS_VERSION,.size=sizeof(q),.length=sizeof(found),.command=NB_RESOLVE};
    nb_name(q.callname,name,suffix);
    uint64_t began=cu_now();int e=netbios_call(&q,found);
    char a[16];int n=snprintf(text,sizeof(text),"NB error=%d retcode=0x%02x elapsed_ms=%llu addresses=",e,q.retcode,(unsigned long long)(cu_now()-began));
    for(unsigned i=0;!e && !q.retcode && i<q.length/4;i++)n+=snprintf(text+n,sizeof(text)-(size_t)n,"%s%s",i?",":"",dotted(found[i],a));
    say(text);
}
struct preload_list { struct ciuki_netbios_preload record[CIUKI_NETBIOS_PRELOAD_MAX]; unsigned count; };
static int preload_line(void *ctx,const char *line)
{
    struct preload_list *l=ctx;unsigned char names[3][16];int group[3];uint32_t address;
    unsigned n=cu_lmhosts_pre_records(line,names,&address,group);
    for(unsigned i=0;i<n && l->count<CIUKI_NETBIOS_PRELOAD_MAX;i++) {
        struct ciuki_netbios_preload *r=&l->record[l->count++];memcpy(r->name,names[i],16);r->address=address;r->group=(uint32_t)group[i];
    }
    return 0;
}
struct reader { int fd; unsigned at,count; char buffer[256]; };
static int reader_next(void *p)
{ struct reader *r=p;if(r->at==r->count) { int n=host_read(r->fd,r->buffer,sizeof(r->buffer));if(n<=0)return -1;r->count=(unsigned)n;r->at=0; }return (unsigned char)r->buffer[r->at++]; }
static void counters(void)
{
    int n=snprintf(text,sizeof(text),"COUNTERS dhcp=%u nbns_broadcast=%u",atomic_exchange(&dhcp_sent,0),atomic_exchange(&nbns_broadcast,0));
    for(unsigned i=0;i<256;i++) { unsigned v=atomic_exchange(&dns_sent[i],0);if(v)n+=snprintf(text+n,sizeof(text)-(size_t)n," dns_%u=%u",i,v); }
    for(unsigned i=0;i<256;i++) { unsigned v=atomic_exchange(&nbns_unicast[i],0);if(v)n+=snprintf(text+n,sizeof(text)-(size_t)n," nbns_%u=%u",i,v); }
    say(text);
}
static int run(char *line)
{
    char *word[8]={0};unsigned count=0;
    for(char *s=strtok(line," ");s && count<8;s=strtok(NULL," "))word[count++]=s;
    if(!count)return 0;
    const char *cmd=word[0];char a[16];
    if(!strcmp(cmd,"attach") && count==2) {
        net_config_default(&boot);boot.enabled=1;boot.dhcp=1;snprintf(boot.hostname,sizeof(boot.hostname),"%s",word[1]);
        return net_stack_attach(0,mac,true);
    }
    if(!strcmp(cmd,"wait-lease") && count==2) {
        uint64_t end=cu_now()+strtoul(word[1],0,10);uint32_t address=0;
        while(cu_now()<end && !address) { net_stack_address(0,&address);if(!address)cu_sleep(50); }
        snprintf(text,sizeof(text),"LEASE address=%s",dotted(address,a));say(text);return address?0:-ETIMEDOUT;
    }
    if(!strcmp(cmd,"show")) { show();return 0; }
    if(!strcmp(cmd,"renew"))return set_config(NULL,CIUKI_NETCTL_RENEW);
    if(!strcmp(cmd,"release"))return set_config(NULL,CIUKI_NETCTL_RELEASE);
    if(!strcmp(cmd,"dhcp")) {
        struct ciuki_net_config c=boot;c.dhcp=1;c.address=c.mask=c.gateway=0;memset(c.dns,0,sizeof(c.dns));c.domain[0]=0;
        return set_config(&c,CIUKI_NETCTL_SET);
    }
    if(!strcmp(cmd,"static") && count==6) {
        struct ciuki_net_config c=boot;c.dhcp=0;c.address=parse_ip(word[1]);c.mask=parse_ip(word[2]);c.gateway=parse_ip(word[3]);
        memset(c.dns,0,sizeof(c.dns));unsigned n=0;
        for(char *s=strtok(word[4],",");s && n<3;s=strtok(NULL,","))c.dns[n++]=parse_ip(s);
        snprintf(c.domain,sizeof(c.domain),"%s",strcmp(word[5],"-")?word[5]:"");
        return set_config(&c,CIUKI_NETCTL_SET);
    }
    if(!strcmp(cmd,"resolve") && count==2) {
        uint32_t address=0;int status=-1;uint64_t began=cu_now();int e=net_resolve(&client,word[1],&address,&status);
        snprintf(text,sizeof(text),"RESOLVE error=%d status=%d address=%s elapsed_ms=%llu",e,status,dotted(address,a),(unsigned long long)(cu_now()-began));
        say(text);return 0;
    }
    if(!strcmp(cmd,"resolveq") && count==2) {
        struct ciuki_resolve_query q={.size=sizeof(q),.version=2,.action=CIUKI_RESOLVE_START};uint64_t began=cu_now();
        int e=net_resolve_query(&client,&q,word[1]);
        while(!e && q.status==CIUKI_RESOLVE_PENDING) { cu_sleep(5);q.action=CIUKI_RESOLVE_POLL;e=net_resolve_query(&client,&q,NULL); }
        snprintf(text,sizeof(text),"RESOLVEQ error=%d status=%u address=%s elapsed_ms=%llu",e,q.status,dotted(q.address,a),(unsigned long long)(cu_now()-began));
        say(text);return 0;
    }
    if(!strcmp(cmd,"ws-name") && count==2) { uint64_t b=cu_now();print_host("WSNAME",ws_gethostbyname(word[1]),b);return 0; }
    if(!strcmp(cmd,"ws-addr") && count==2) {
        uint32_t ip=parse_ip(word[1]);uint64_t b=cu_now();print_host("WSADDR",ws_gethostbyaddr((const char *)&ip,4,2),b);return 0;
    }
    if(!strcmp(cmd,"ws-ai") && count==2) {
        struct facade_ai *ai=NULL;uint64_t b=cu_now();int e=ws_getaddrinfo(word[1],"80",NULL,(void **)&ai);
        int n=snprintf(text,sizeof(text),"WSAI result=%d elapsed_ms=%llu addresses=",e,(unsigned long long)(cu_now()-b));
        for(struct facade_ai *i=ai;i;i=i->next)n+=snprintf(text+n,sizeof(text)-(size_t)n,"%s%s:%u",i==ai?"":",",dotted(i->address->address,a),
            (unsigned)((i->address->port>>8)|((i->address->port&255)<<8)));
        if(ai)ws_freeaddrinfo(ai);say(text);return 0;
    }
    if(!strcmp(cmd,"ws-ni") && count==2) {
        struct ciuki_sockaddr_in s={.family=2,.port=PP_HTONS(80),.address=parse_ip(word[1])};char host[256]="",service[32]="";
        int e=ws_getnameinfo(&s,16,host,sizeof(host),service,sizeof(service),0);
        snprintf(text,sizeof(text),"WSNI result=%d host=%s service=%s",e,host,service);say(text);return 0;
    }
    if(!strcmp(cmd,"ws-host")) { char name[256]="";int r=ws_gethostname(name,sizeof(name));snprintf(text,sizeof(text),"WSHOST result=%d name=%s",r,name);say(text);return 0; }
    if(!strcmp(cmd,"nb") && count==3) { nb_command(word[1],(unsigned)strtoul(word[2],0,16));return 0; }
    if(!strcmp(cmd,"nb-preload") && count==2) {
        static struct preload_list l;memset(&l,0,sizeof(l));
        if(strcmp(word[1],"-")) {
            struct reader r={.fd=host_open(word[1])};if(r.fd<0)return -ENOENT;
            struct cu_lmhosts_io io={reader_next,0,0,0};cu_lmhosts_walk(&io,&r,0,preload_line,&l);host_close(r.fd);
        }
        struct ciuki_netbios_ncb q={.version=CIUKI_NETBIOS_VERSION,.size=sizeof(q),.length=l.count*(uint32_t)sizeof(l.record[0]),.command=NB_PRELOAD};
        int e=netbios_call(&q,l.record);
        snprintf(text,sizeof(text),"PRELOAD error=%d retcode=0x%02x records=%u",e,q.retcode,l.count);say(text);return e;
    }
    if(!strcmp(cmd,"nb-add") && count==3) {
        uint8_t byte=0;struct ciuki_netbios_ncb q={.version=CIUKI_NETBIOS_VERSION,.size=sizeof(q),.length=1,.command=NB_ADDNAME};
        nb_name(q.name,word[1],(unsigned)strtoul(word[2],0,16));uint64_t began=cu_now();int e=netbios_call(&q,&byte);
        snprintf(text,sizeof(text),"NBADD error=%d retcode=0x%02x elapsed_ms=%llu",e,q.retcode,(unsigned long long)(cu_now()-began));say(text);return e;
    }
    if(!strcmp(cmd,"nb-astat") && count==2) {
        static uint8_t status[1024];memset(status,0,sizeof(status));
        struct ciuki_netbios_ncb q={.version=CIUKI_NETBIOS_VERSION,.size=sizeof(q),.length=sizeof(status),.command=NB_ASTAT};
        nb_name(q.callname,word[1],0);int e=netbios_call(&q,status);
        int n=snprintf(text,sizeof(text),"NBASTAT error=%d retcode=0x%02x mac=%02x:%02x:%02x:%02x:%02x:%02x names=",e,q.retcode,
            status[0],status[1],status[2],status[3],status[4],status[5]);
        unsigned names=q.length>=NB_ADAPTER_STATUS?(unsigned)(status[58]|status[59]<<8):0;
        for(unsigned i=0;i<names && NB_ADAPTER_STATUS+(i+1)*NB_NAME_BUFFER<=q.length;i++) {
            const uint8_t *r=status+NB_ADAPTER_STATUS+i*NB_NAME_BUFFER;char nm[16];memcpy(nm,r,15);nm[15]=0;
            for(int k=14;k>=0 && nm[k]==' ';k--)nm[k]=0;
            n+=snprintf(text+n,sizeof(text)-(size_t)n,"%s%s<%02x>%s",i?",":"",nm,r[15],r[17]&0x80?"G":"");
        }
        say(text);return 0;
    }
    if(!strcmp(cmd,"wins") && count>=2) {
        wins_mode=(unsigned)strtoul(word[1],0,10);wins_manual[0]=count>2?parse_ip(word[2]):0;wins_manual[1]=count>3?parse_ip(word[3]):0;return 0;
    }
    if(!strcmp(cmd,"clock") && count==2) {
        static uint64_t offset;offset+=strtoull(word[1],0,10);cu_host_clock_offset(offset);cu_changed();return 0;
    }
    if(!strcmp(cmd,"counters")) { counters();return 0; }
    return -EINVAL;
}
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    client=(struct process){.pid=1,.state=PROC_LIVE,.fds=fds};
    security_fixture_identity(&client,1000,1,true,0);
    const char *device=getenv("RESOLVQUAL_TAP");tap=tap_open(device?device:"ciuki0");
    if(tap<0) { say("ERR tap");return 1; }
    ciuki_lwip_seed(0x52455351);CHECK(!net_stack_init());CHECK(!netbios_start());
    ws_test_enter();CHECK(!ws_test_startup());
    pthread_t reader;CHECK(!pthread_create(&reader,NULL,tap_reader,NULL));pthread_detach(reader);
    say("READY");
    char line[512];
    while(command_line(line,sizeof(line))) {
        if(!strcmp(line,"quit"))break;
        int e=run(line);
        if(e)snprintf(text,sizeof(text),"ERR %d",e);else snprintf(text,sizeof(text),"DONE");
        say(text);
    }
    say("BYE");quit_now(0);
}

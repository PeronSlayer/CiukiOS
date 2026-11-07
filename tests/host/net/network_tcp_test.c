/* The complete production transport with deterministic lwIP completions.
 * Exercises async connect ownership, rather than an imitation of its loop.
 * SPDX-License-Identifier: MIT */
#include "../../../src/kernel/net/network_tcp.c"
#include <assert.h>
#include <stdio.h>

static uint64_t clock_ms;
static unsigned attempts,deleted,live,allocations;
static uint16_t ports[2];
static struct netconn *active;
static unsigned finish_at[2];
static err_t outcome[2];
static uint64_t started;
static int cancelled_at;
static unsigned session_bytes;
uint64_t cu_now(void) { return clock_ms; }
void task_sleep_ms(uint32_t ms)
{
    clock_ms+=ms;
    if(active && clock_ms-started>=finish_at[attempts-1]) {
        active->flags&=(u8_t)~NETCONN_FLAG_IN_NONBLOCKING_CONNECT;
        active->pending_err=outcome[attempts-1];
    }
}
sys_prot_t sys_arch_protect(void) { return 0; }
void sys_arch_unprotect(sys_prot_t key) { (void)key; }
const struct vfs_request *fs_request_current(void) { return 0; }
int vfs_request_check(const struct vfs_request *r)
{ (void)r;unsigned stop=(unsigned)(cancelled_at<0?-cancelled_at:cancelled_at);
  return cancelled_at&&clock_ms>=stop ? cancelled_at<0?-VFS_ETIMEOUT:-VFS_ECANCELLED : 0; }
int px_error(int e) { return e; }
void *fs_contig_alloc(size_t n) { allocations++;return calloc(1,n); }
void fs_contig_free(void *p,size_t n) { (void)n;if(p) { assert(allocations);allocations--;free(p); } }
struct process *proc_supervisor(void) { return 0; }
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive)
{ (void)v;(void)t;(void)drive;assert(0);return -1; }
void vfs_table_destroy(struct vfs_table *t) { (void)t;assert(0); }
int vfs_open(struct vfs_table *t,const char *p,unsigned flags,enum vfs_share share,uint8_t attr)
{ (void)t;(void)p;(void)flags;(void)share;(void)attr;assert(0);return -1; }
int vfs_close(struct vfs_table *t,int h) { (void)t;(void)h;assert(0);return -1; }
int vfs_read(struct vfs_table *t,int h,void *p,size_t n,size_t *done)
{ (void)t;(void)h;(void)p;(void)n;(void)done;assert(0);return -1; }
int entropy_get(void *p,size_t n) { memset(p,42,n);return 0; }
uint16_t path_upper(uint16_t c) { return c>='a'&&c<='z' ? c-32 : c; }
int ip4addr_aton(const char *s,ip4_addr_t *ip) { (void)s;ip->addr=1;return 1; }
struct netconn *netconn_new_with_proto_and_callback(enum netconn_type type,u8_t proto,netconn_callback cb)
{ (void)proto;(void)cb;assert(type==NETCONN_TCP);live++;return calloc(1,sizeof(struct netconn)); }
err_t netconn_connect(struct netconn *conn,const ip_addr_t *ip,u16_t port)
{
    (void)ip;assert(attempts<2);ports[attempts++]=port;active=conn;started=clock_ms;
    if(!finish_at[attempts-1])return conn->pending_err=outcome[attempts-1];
    conn->flags|=NETCONN_FLAG_IN_NONBLOCKING_CONNECT;return ERR_INPROGRESS;
}
err_t netconn_err(struct netconn *conn) { return conn->pending_err; }
err_t netconn_delete(struct netconn *conn)
{ assert(live);live--;deleted++;if(conn==active)active=0;free(conn);return ERR_OK; }
err_t netconn_write_partly(struct netconn *conn,const void *p,size_t n,u8_t flags,size_t *done)
{
    (void)flags;assert(conn==active&&!(conn->flags&NETCONN_FLAG_IN_NONBLOCKING_CONNECT));
    assert(ports[attempts-1]==139&&n==72&&((const unsigned char *)p)[0]==0x81);
    session_bytes+=(unsigned)n;*done=n;return ERR_OK;
}
err_t netconn_recv(struct netconn *conn,struct netbuf **out)
{
    assert(conn==active);struct netbuf *b=calloc(1,sizeof(*b));assert(b);
    b->p=calloc(1,sizeof(*b->p));assert(b->p);b->p->tot_len=4;
    *out=b;return ERR_OK;
}
u16_t pbuf_copy_partial(const struct pbuf *b,void *out,u16_t n,u16_t offset)
{ (void)b;static const uint8_t reply[]={0x82,0,0,0};assert(n+offset<=4);memcpy(out,reply+offset,n);return n; }
void netbuf_delete(struct netbuf *b) { free(b->p);free(b); }
/* Name-service paths are unreachable for this numeric-address fixture. */
err_t sys_sem_new(sys_sem_t *s,u8_t n) { (void)s;(void)n;assert(0);return ERR_MEM; }
void sys_sem_free(sys_sem_t *s) { (void)s;assert(0); }
void sys_sem_signal(sys_sem_t *s) { (void)s;assert(0); }
u32_t sys_arch_sem_wait(sys_sem_t *s,u32_t n) { (void)s;(void)n;assert(0);return 0; }
err_t tcpip_callback(tcpip_callback_fn cb,void *arg) { (void)cb;(void)arg;assert(0);return ERR_MEM; }
struct netbuf *netbuf_new(void) { assert(0);return 0; }
err_t netbuf_ref(struct netbuf *b,const void *p,u16_t n) { (void)b;(void)p;(void)n;assert(0);return ERR_MEM; }
err_t netconn_sendto(struct netconn *c,struct netbuf *b,const ip_addr_t *ip,u16_t port)
{ (void)c;(void)b;(void)ip;(void)port;assert(0);return ERR_MEM; }
err_t netconn_gethostbyname(const char *name,ip_addr_t *ip) { (void)name;(void)ip;assert(0);return ERR_MEM; }
/* fx-bc-cp adapter bindings: both adapters bound, no interface attached,
 * so the transport never pins a connection to an interface here. */
struct netif *netif_list;
uint32_t network_binding_mask(void) { return 3; }
err_t tcpip_callback_wait(tcpip_callback_fn fn,void *ctx) { fn(ctx);return ERR_OK; }
struct netif *ip4_route(const ip4_addr_t *dest) { (void)dest;return 0; }
err_t netconn_bind_if(struct netconn *conn,u8_t index) { (void)conn;(void)index;assert(0);return ERR_ARG; }
static void run(unsigned delay0,err_t result0,unsigned delay1,err_t result1,int cancel,int expected,unsigned count)
{
    clock_ms=attempts=deleted=session_bytes=0;cancelled_at=cancel;
    finish_at[0]=delay0;outcome[0]=result0;finish_at[1]=delay1;outcome[1]=result1;
    struct smb_path path={.server="192.0.2.1"};struct smb_io io={0};void *owner=0;
    int e=network_tcp_transport.open(0,&path,&io,&owner);
    assert(e==expected&&attempts==count&&ports[0]==445);
    if(!e) {
        assert(owner&&active&&!(active->flags&NETCONN_FLAG_IN_NONBLOCKING_CONNECT));
        assert(clock_ms>=(delay0>10000?10000:delay0)+(count==2?delay1:0));
        if(count==2)assert(ports[1]==139&&session_bytes==72);
        network_tcp_transport.close(0,owner);
    } else assert(!owner&&!io.ctx);
    assert(!live&&!allocations&&deleted==attempts);
}
int main(void)
{
    setvbuf(stdout,0,_IOLBF,0);
    run(3,ERR_RST,4,ERR_OK,0,0,2); /* reviewed delayed 445 refusal */
    run(7,ERR_OK,0,ERR_OK,0,0,1); /* delayed direct-hosted success */
    run(0,ERR_OK,0,ERR_OK,0,0,1);
    run(0,ERR_MEM,0,ERR_OK,0,-ENOMEM,1);
    run(0,ERR_RST,5,ERR_OK,0,0,2);
    run(4,ERR_RST,6,ERR_RST,0,-ECONNRESET,2);
    run(20001,ERR_OK,3,ERR_OK,0,0,2); /* each transport gets its deadline */
    run(20001,ERR_OK,20001,ERR_OK,0,-ETIMEDOUT,2);
    run(20,ERR_OK,0,ERR_OK,2,-EINTR,1); /* cancelled requests never fall back */
    run(2,ERR_OK,0,ERR_OK,2,-EINTR,1); /* cancellation wins completion */
    run(20,ERR_OK,0,ERR_OK,-2,-ETIMEDOUT,1); /* caller deadline never starts port 139 */
    puts("PASS production SMB TCP: delayed 445/139 completion, fallback, deadlines, cancellation and ownership");
}

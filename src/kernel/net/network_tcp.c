/* Kernel SMB transport: lwIP sequential API, owned by the redirector.
 * SPDX-License-Identifier: MIT */
#include "lwip/api.h"
#include "lwip/ip_addr.h"
#include "lwip/tcpip.h"
#include "lwip/udp.h"
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/entropy.h>
#include <ciuki/system_settings.h>
#include "../fs/network_smb.h"
#include "../fs/network_runtime.h"
#include "lwip/ip4.h"
#include "../../../sdk/libciuki/hosts.h"
#include "network_name.h"
struct tcp_owner { struct netconn *conn; struct netbuf *rx; uint32_t offset; uint64_t deadline; };
static int error(err_t e)
{
    switch(e) {
    case ERR_OK: return 0;
    case ERR_MEM: case ERR_BUF: return -ENOMEM;
    case ERR_TIMEOUT: return -ETIMEDOUT;
    case ERR_RTE: return -ENETUNREACH;
    case ERR_WOULDBLOCK: case ERR_INPROGRESS: return -EAGAIN;
    case ERR_RST: return -ECONNRESET;
    case ERR_ABRT: return -ECONNABORTED;
    case ERR_CLSD: return -ENOTCONN;
    default: return -EIO;
    }
}
static int deadline(struct tcp_owner *t)
{
    int e=vfs_request_check(fs_request_current());
    if(e==-VFS_ECANCELLED)return -EINTR;
    if(e==-VFS_ETIMEOUT)return -ETIMEDOUT;
    return e ? px_error(e) : cu_now()>=t->deadline ? -ETIMEDOUT : 0;
}
static int send_bytes(void *ctx,const void *p,size_t n)
{
    struct tcp_owner *t=ctx;
    for(;;) {
        int e=deadline(t); if(e) return e;
        size_t done=0; e=error(netconn_write_partly(t->conn,p,n,NETCONN_COPY|NETCONN_DONTBLOCK,&done));
        if(done) return (int)done;
        if(e!=-EAGAIN) return e;
        task_sleep_ms(1);
    }
}
static int receive_bytes(void *ctx,void *p,size_t n)
{
    struct tcp_owner *t=ctx;
    for(;;) {
        int e=deadline(t); if(e) return e;
        if(t->rx) {
            unsigned available=netbuf_len(t->rx)-t->offset;
            unsigned take=n<available ? (unsigned)n : available;
            netbuf_copy_partial(t->rx,p,(uint16_t)take,(uint16_t)t->offset); t->offset+=take;
            if(t->offset==netbuf_len(t->rx)) { netbuf_delete(t->rx); t->rx=0; t->offset=0; }
            if(take) return (int)take;
        }
        err_t r=netconn_recv(t->conn,&t->rx);
        if(r==ERR_CLSD) return 0;
        if(r!=ERR_TIMEOUT && r!=ERR_WOULDBLOCK) { if(r) return error(r); }
        if(r==ERR_TIMEOUT || r==ERR_WOULDBLOCK) task_sleep_ms(1);
    }
}
static void close_tcp(void *ctx,void *owner)
{
    (void)ctx; struct tcp_owner *t=owner;
    if(t->rx) netbuf_delete(t->rx);
    if(t->conn) netconn_delete(t->conn);
    fs_contig_free(t,sizeof(*t));
}
static void begin_tcp(void *ctx,void *owner)
{ (void)ctx; struct tcp_owner *t=owner; t->deadline=(uint64_t)cu_now()+10000; }
struct name_file { struct vfs_table *t; int h; unsigned at,n; uint8_t buffer[512]; };
static int next_byte(void *arg)
{
    struct name_file *f=arg;
    if(f->at==f->n) { size_t n=0; if(vfs_read(f->t,f->h,f->buffer,sizeof(f->buffer),&n) || !n) return -1;
        f->n=(unsigned)n; f->at=0; }
    return f->buffer[f->at++];
}
static int local_name(const char *name,ip_addr_t *ip)
{
    struct process *p=proc_supervisor(); struct px_node *cwd=p ? p->cwd : 0; if(!cwd) return 0;
    /* fx-folderids: HOSTS and LMHOSTS live in the SETTINGS folder (ID 50). */
    char hosts[64],lmhosts[64];
    if(!system_settings_path(hosts,sizeof(hosts),"C:","HOSTS") || !system_settings_path(lmhosts,sizeof(lmhosts),"C:","LMHOSTS")) return 0;
    struct vfs_table *t=fs_contig_alloc(sizeof(*t)); if(!t) return 0;
    int found=0,e=vfs_table_init(cwd->space->vfs,t,2); uint32_t address=0;
    if(!e) {
        int h=vfs_open(t,hosts,VFS_READ,VFS_DENY_NONE,0);
        if(h>=0) { struct name_file f={.t=t,.h=h}; found=cu_hosts_lookup(next_byte,&f,name,&address); vfs_close(t,h); }
        if(!found) {
            h=vfs_open(t,lmhosts,VFS_READ,VFS_DENY_NONE,0);
            if(h>=0) { struct name_file f={.t=t,.h=h}; found=cu_lmhosts_lookup(next_byte,&f,name,0x20,&address); vfs_close(t,h); }
        }
        vfs_table_destroy(t);
    }
    fs_contig_free(t,sizeof(*t));
    if(found) { ip_addr_set_zero(ip); ip4_addr_set_u32(ip_2_ip4(ip),address); }
    return found;
}
static void encode_name(uint8_t out[34],const char *name,unsigned suffix)
{
    out[0]=32; unsigned n=(unsigned)strlen(name);
    for(unsigned i=0;i<16;i++) { unsigned c=i==15 ? suffix : i<n ? path_upper((uint8_t)name[i]) : ' ';
        out[1+2*i]=(uint8_t)('A'+(c>>4)); out[2+2*i]=(uint8_t)('A'+(c&15)); }
    out[33]=0;
}
struct broadcast_option { struct netconn *conn; sys_sem_t done; };
static void allow_broadcast(void *arg)
{
    struct broadcast_option *o=arg;
    if(o->conn->pcb.udp) ip_set_option(o->conn->pcb.udp,SOF_BROADCAST);
    sys_sem_signal(&o->done);
}
struct binding_request {uint32_t mask;ip_addr_t address;unsigned index;};
static void select_binding(void *arg)
{
    struct binding_request *q=arg;struct netif *preferred=ip4_route(ip_2_ip4(&q->address));
    struct netif *n;
    NETIF_FOREACH(n) {
        if(n->name[0]!='e' || n->name[1]!='n' || n->num>=2 || !(q->mask&(1u<<n->num)) || !netif_is_up(n) || !netif_is_link_up(n))continue;
        if(!q->index || n==preferred)q->index=netif_get_index(n);
        if(n==preferred)break;
    }
}
static int netbios_name(const char *name,ip_addr_t *ip)
{
    uint8_t query[128];uint32_t wins[12]={0},targets[13];char scope[64]={0};unsigned node=1,servers=network_name_policy_node(wins,scope,&node);
    /* fx-bc-nw6: WINS and broadcast in the node type's order. */
    unsigned steps=network_name_order(node,wins,servers,0xffffffffu,targets);
    uint16_t id=(uint16_t)(cu_now()^(uintptr_t)name);
    unsigned query_bytes=network_name_query(query,id,name,scope);if(!query_bytes)return -EINVAL;
    struct netconn *conn=netconn_new(NETCONN_UDP); if(!conn) return -ENOMEM;
    struct broadcast_option option={.conn=conn};
    int e=error(sys_sem_new(&option.done,0));
    if(e) { netconn_delete(conn); return e; }
    e=error(tcpip_callback(allow_broadcast,&option));
    if(!e) (void)sys_arch_sem_wait(&option.done,0);
    sys_sem_free(&option.done);
    netconn_set_nonblocking(conn,1);
    ip_addr_t broadcast; ip_addr_set_ip4_u32(&broadcast,0xffffffffu);
    uint8_t *reply=fs_contig_alloc(1536); if(!reply && !e) e=-ENOMEM;
    for(unsigned attempt=0;!e && attempt<3*steps;attempt++) {
        unsigned which=attempt/3;ip_addr_t target=broadcast;bool flood=targets[which]==0xffffffffu;
        if(!flood) {ip_addr_set_ip4_u32(&target,targets[which]);query[3]&=(uint8_t)~0x10u;}else query[3]|=0x10u;
        struct binding_request binding={.mask=network_binding_mask(),.address=target};
        e=error(tcpip_callback_wait(select_binding,&binding));if(!e && binding.mask!=3 && !binding.index)e=-ENETDOWN;
        if(!e && binding.index)e=error(netconn_bind_if(conn,(u8_t)binding.index));if(e)break;
        struct netbuf *packet=netbuf_new(); if(!packet) { e=-ENOMEM; break; }
        e=error(netbuf_ref(packet,query,(u16_t)query_bytes));
        if(!e) e=error(netconn_sendto(conn,packet,&target,137)); netbuf_delete(packet);
        if(e) break;
        uint64_t end=cu_now()+500;
        while(cu_now()<end) {
            e=px_error(vfs_request_check(fs_request_current())); if(e) break;
            struct netbuf *response=0; err_t r=netconn_recv(conn,&response);
            if(r==ERR_WOULDBLOCK) { task_sleep_ms(1); continue; }
            if(r) { e=error(r); break; }
            unsigned bytes=netbuf_len(response); uint32_t address=0;
            bool valid=netbuf_fromport(response)==137 && bytes<=1536 && (flood || ip_addr_cmp(netbuf_fromaddr(response),&target));
            bool negative=false;
            if(valid) { netbuf_copy(response,reply,(uint16_t)bytes);
                negative=!flood && cu_name_negative(reply,bytes,query,query_bytes)!=0;
                valid=cu_name_answer(reply,bytes,query,query_bytes,&address,0,0)!=0; }
            netbuf_delete(response);
            if(valid) { ip_addr_set_ip4_u32(ip,address); fs_contig_free(reply,1536); netconn_delete(conn); return 0; }
            /* fx-resolvqual: a WINS negative answer (RFC 1002 4.2.14): the
             * node type's next step at once (KB 119493). */
            if(negative) { attempt=which*3+2; break; }
        }
    }
    fs_contig_free(reply,1536); netconn_delete(conn); return e ? e : -ENOENT;
}
static int exact(struct tcp_owner *t,uint8_t *p,unsigned n,bool send)
{
    while(n) { int r=send ? send_bytes(t,p,n) : receive_bytes(t,p,n); if(r<=0) return r ? r : -ECONNRESET;
        p+=r; n-=(unsigned)r; }
    return 0;
}
static int open_tcp(void *ctx,const struct smb_path *path,struct smb_io *io,void **owner)
{
    (void)ctx; ip_addr_t ip; int e=0;
    uint32_t bindings=network_binding_mask();if(!bindings)return -ENETDOWN;
    if(!ipaddr_aton(path->server,&ip) && !local_name(path->server,&ip)) {
        e=netbios_name(path->server,&ip);
        if(e==-ENOENT) e=error(netconn_gethostbyname(path->server,&ip));
    }
    if(e) return e;
    struct tcp_owner *t=fs_contig_alloc(sizeof(*t)); if(!t) return -ENOMEM;
    memset(t,0,sizeof(*t)); t->deadline=(uint64_t)cu_now()+10000;
    for(unsigned attempt=0;attempt<2;attempt++) {
        e=deadline(t); if(e) break;
        t->conn=netconn_new(NETCONN_TCP); if(!t->conn) { e=-ENOMEM; break; }
        struct binding_request binding={.mask=bindings,.address=ip};
        e=error(tcpip_callback_wait(select_binding,&binding));
        if(!e && bindings!=3 && !binding.index)e=-ENETDOWN;
        if(!e && binding.index)e=error(netconn_bind_if(t->conn,(u8_t)binding.index));
        if(e)break;
        netconn_set_nonblocking(t->conn,1);
        e=error(netconn_connect(t->conn,&ip,(uint16_t)(attempt ? 139 : 445)));
        while(e==-EAGAIN) {
            int stop=deadline(t); if(stop) { e=stop; break; }
            sys_prot_t key=sys_arch_protect();
            bool pending=netconn_is_flag_set(t->conn,NETCONN_FLAG_IN_NONBLOCKING_CONNECT)!=0;
            sys_arch_unprotect(key);
            if(pending) { task_sleep_ms(1); continue; }
            err_t last=netconn_err(t->conn);
            if(last==ERR_OK) { e=0; break; }
            e=error(last);
        }
        if(!e && attempt) {
            uint8_t request[72]={0x81,0,0,68};
            encode_name(request+4,path->server,0x20); encode_name(request+38,"CIUKIOS",0);
            e=exact(t,request,sizeof(request),true);
            uint8_t response[4]; if(!e) e=exact(t,response,sizeof(response),false);
            if(!e && (response[0]!=0x82 || response[1] || response[2] || response[3])) e=-ECONNREFUSED;
        }
        if(!e) break;
        netconn_delete(t->conn); t->conn=0;
        if(e==-EINTR || e==-ENOMEM) break;
        if(attempt==0) t->deadline=(uint64_t)cu_now()+10000;
    }
    if(e) { close_tcp(0,t); return e; }
    *io=(struct smb_io){t,send_bytes,receive_bytes}; *owner=t; return 0;
}
static int random_bytes(void *ctx,void *out,size_t bytes)
{ (void)ctx;return entropy_get(out,bytes); }
struct np_smb_transport network_tcp_transport={0,open_tcp,close_tcp,begin_tcp,random_bytes};

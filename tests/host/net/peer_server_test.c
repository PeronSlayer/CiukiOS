/* fx-peerqual: the production File and Printer Sharing daemon (apps/netshare,
 * ns_daemon and every module it links) on a real IPv4 interface of an
 * isolated network namespace, for an independent Samba peer (smbclient,
 * nmblookup, nmbd as WINS) driven by tests/host/net/test_peerqual.py.
 *
 * Only the host branch's interface list is substituted: on CiukiOS the
 * daemon asks the kernel for every bound adapter; the host branch of
 * daemon.c names 127.0.0.1/8. PEER_LINK=a.b.c.d/len makes it name the
 * namespace's veth address, mask and directed broadcast instead. Sockets,
 * framing, SMB, RAP, NetBIOS name/datagram service, the spooler and the
 * share configuration store are the production code.
 *
 *   peer-server setup <dir>     write <dir>/sharing.cfg, the password list
 *                               (NS_TEST_SECURITY) and the spooler queue
 *   peer-server serve <dir>     run ns_daemon until SIGTERM
 *   peer-server deliver <dir>   run the spooler once per queued job
 *
 * SPDX-License-Identifier: MIT */
#include <arpa/inet.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>
#include "../../../apps/netshare/share.h"
static in_addr_t peer_inet_addr(const char *literal);
/* PEER_TRACE=1 (diagnosis only): stderr lines for socket closes by daemon.c
 * source line (listening sockets, refused accepts, client disconnects) and
 * for every NetBIOS registration answer that changes a name's state. */
static int peer_trace(void) { static int t=-1; if (t<0) t=getenv("PEER_TRACE") && *getenv("PEER_TRACE")=='1'; return t; }
static int peer_close(int fd,int line) { if (peer_trace()) fprintf(stderr,"trace close fd %d at daemon.c:%d\n",fd,line); return close(fd); }
static int peer_registration_reply(struct ns_registration *r,const struct ns_config *c,const uint8_t *p,size_t n,uint32_t from,uint64_t now)
{
    uint8_t conflict=r->conflict,registered=r->registered,server=r->server;int e=ns_registration_reply(r,c,p,n,from,now);
    if (peer_trace() && e && (conflict!=r->conflict || registered!=r->registered || server!=r->server || (n>3 && (p[3]&15))))
        fprintf(stderr,"trace registration <%02x> from %08x rcode %u: conflict %u->%u registered %u->%u server %u->%u\n",
                r->suffix,(unsigned)ntohl(from),n>3 ? p[3]&15u : 0u,conflict,r->conflict,registered,r->registered,server,r->server);
    return e;
}
static int peer_dispatch(const struct ns_config *c,struct ns_browser *b,struct ns_session *s,const uint8_t *p,size_t n,uint8_t *out,size_t cap)
{
    int r=ns_dispatch(c,b,s,p,n,out,cap);
    if (peer_trace())
        fprintf(stderr,"trace dispatch cmd %02x words %u bytes %zu -> %d status %02x%02x%02x%02x\n",n>4 ? p[4] : 0,n>32 ? p[32] : 0,n,r,
                r>=9 ? out[8] : 0,r>=9 ? out[7] : 0,r>=9 ? out[6] : 0,r>=9 ? out[5] : 0);
    return r;
}
static ssize_t peer_recv(int fd,void *b,size_t n,int flags,int line)
{
    ssize_t r=recv(fd,b,n,flags);
    if (peer_trace() && r<=0 && !(r<0 && (errno==EAGAIN || errno==EWOULDBLOCK))) fprintf(stderr,"trace recv fd %d -> %zd errno %d at daemon.c:%d\n",fd,r,r<0 ? errno : 0,line);
    if (peer_trace() && r>0 && n<=4) { const uint8_t *h=b;fprintf(stderr,"trace recv header %zd:",r);for (ssize_t i=0;i<r;i++) fprintf(stderr," %02x",h[i]);fputc('\n',stderr); }
    return r;
}
#include <poll.h>
static ssize_t peer_send(int fd,const void *b,size_t n,int flags,int line)
{
    ssize_t r=send(fd,b,n,flags);
    if (peer_trace() && r<=0 && !(r<0 && (errno==EAGAIN || errno==EWOULDBLOCK))) fprintf(stderr,"trace send fd %d -> %zd errno %d at daemon.c:%d\n",fd,r,r<0 ? errno : 0,line);
    return r;
}
static int peer_poll(struct pollfd *f,nfds_t n,int timeout)
{
    int r=poll(f,n,timeout);
    if (peer_trace() && r>0) for (nfds_t i=4;i<n;i++) if (f[i].fd>=0 && (f[i].revents&(POLLERR|POLLHUP|POLLNVAL)))
        fprintf(stderr,"trace poll slot %u fd %d revents %#x\n",(unsigned)(i-4),f[i].fd,(unsigned)f[i].revents);
    return r;
}
static size_t peer_session_reply(const struct ns_config *c,const char called[16],uint32_t local,uint8_t out[10],int *good)
{
    size_t r=ns_session_reply(c,called,local,out,good);
    if (peer_trace()) fprintf(stderr,"trace session request called %.15s<%02x> good %d\n",called,(unsigned char)called[15],*good);
    return r;
}
#define ns_session_reply peer_session_reply
#define send(fd,b,n,f) peer_send(fd,b,n,f,__LINE__)
#define poll(f,n,t) peer_poll(f,n,t)
#define inet_addr peer_inet_addr
#define close(fd) peer_close(fd,__LINE__)
#define ns_dispatch peer_dispatch
#define recv(fd,b,n,f) peer_recv(fd,b,n,f,__LINE__)
#define ns_registration_reply peer_registration_reply
#include "../../../apps/netshare/daemon.c"
#undef ns_registration_reply
#undef ns_dispatch
#undef ns_session_reply
#undef recv
#undef send
#undef poll
#undef close
#undef inet_addr
#include "../../../apps/libprint/print.h"
#include <assert.h>
#include <errno.h>
#include <limits.h>

/* The daemon's three host literals, mapped onto PEER_LINK. */
static in_addr_t peer_inet_addr(const char *literal)
{
    const char *link = getenv("PEER_LINK");
    char text[32]; unsigned bits = 0;
    if (!link || strlen(link) >= sizeof(text)) return inet_addr(literal);
    strcpy(text, link); char *slash = strchr(text, '/');
    if (!slash) return inet_addr(literal);
    *slash = 0; bits = (unsigned)atoi(slash + 1);
    if (!bits || bits > 30) return inet_addr(literal);
    in_addr_t address = inet_addr(text), mask = htonl(0xffffffffu << (32 - bits));
    if (!strcmp(literal, "127.0.0.1")) return address;
    if (!strcmp(literal, "255.0.0.0")) return mask;
    if (!strcmp(literal, "127.255.255.255")) return address | ~mask;
    return inet_addr(literal);
}

static void share(struct ns_config *c, unsigned i, const char *name, const char *path, unsigned type, unsigned access,
                  const char *read, const char *full, const char *comment)
{
    struct ns_share *s = &c->shares[i];
    *s = (struct ns_share){ .present = 1, .type = (uint8_t)type, .access = (uint8_t)access };
    strcpy(s->name, name); strcpy(s->path, path); strcpy(s->comment, comment);
    if (read) { s->read_set = 1; assert(!ns_lm_hash(read, s->read_hash)); }
    if (full) { s->full_set = 1; assert(!ns_lm_hash(full, s->full_hash)); }
}

static int setup(const char *dir)
{
    char path[NS_PATH], data[NS_PATH], port[CP_PATH];
    assert(!setenv("NS_TEST_SECURITY", dir, 1));
    struct ns_config c; ns_defaults(&c);
    strcpy(c.computer, "CIUKIPC"); strcpy(c.workgroup, "CIUKINET"); strcpy(c.comment, "CiukiOS peer");
    c.files = 1; c.printers = 1; c.browse = 1;
    const char *wins = getenv("PEER_WINS");
    if (wins && *wins) c.wins[0] = inet_addr(wins);
    snprintf(data, sizeof(data), "%s/shared", dir);
    if (mkdir(data, 0700) && errno != EEXIST) return 1;
    /* Windows 98 share-level access types (Resource Kit ch. 18): Full,
     * Read-Only and Depends on Password, each with its own password. */
    share(&c, 0, "PUBLIC", data, NS_DISK, NS_FULL, NULL, "fullpw", "Full access");
    share(&c, 1, "READONLY", data, NS_DISK, NS_READ, "readpw", NULL, "Read-only access");
    share(&c, 2, "DEPENDS", data, NS_DISK, NS_PASSWORD, "readpw", "fullpw", "Depends on password");
    share(&c, 3, "OPEN", data, NS_DISK, NS_FULL, NULL, NULL, "No password");
    share(&c, 4, "LASER", "/", NS_PRINTER, NS_FULL, NULL, "printpw", "Shared printer");
    c.shares[4].printer = 0;
    assert(ns_config_valid(&c));
    snprintf(path, sizeof(path), "%s/sharing.cfg", dir);
    if (ns_save(path, &c)) { perror("ns_save"); return 1; }
    /* The shared printer's port is a file: the FILE: witness of RAW data. */
    if (cp_init(NULL)) { perror("cp_init"); return 1; }
    snprintf(port, sizeof(port), "%s/printed.raw", dir);
    struct cp_config q;
    if (cp_config_load(NULL, &q)) { perror("cp_config_load"); return 1; }
    strcpy(q.printers[0].port, port);
    if (!q.printers[0].present || cp_config_save(NULL, &q)) { perror("cp_config_save"); return 1; }
    puts("PASS server setup: share-level PUBLIC/READONLY/DEPENDS/OPEN and printer LASER saved through ns_save");
    return 0;
}

static int deliver(void)
{
    unsigned ids[CP_JOBS]; int jobs = cp_job_ids(NULL, ids), rounds = 0;
    if (jobs < 0) { perror("cp_job_ids"); return 1; }
    printf("queued %d\n", jobs);
    while (cp_job_ids(NULL, ids) > 0 && rounds++ < 1000)
        if (cp_service_step(NULL) < 0) { perror("cp_service_step"); return 1; }
    return cp_job_ids(NULL, ids) ? 1 : 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 3) return 2;
    if (chdir(argv[2])) { perror("chdir"); return 1; }
    if (!strcmp(argv[1], "setup")) return setup(argv[2]);
    if (!strcmp(argv[1], "deliver")) return deliver();
    if (!strcmp(argv[1], "serve")) {
        assert(!setenv("NS_TEST_SECURITY", argv[2], 1));
        char path[NS_PATH]; snprintf(path, sizeof(path), "%s/sharing.cfg", argv[2]);
        return ns_daemon(path);
    }
    return 2;
}

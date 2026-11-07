/* fx-netprint: spooler -> network print provider -> kernel network router ->
 * SMB1 client -> the CiukiOS SMB server (apps/netshare, nw2) in process.
 * Every byte crosses the production client and server encoders/parsers;
 * the transport is an in-memory NetBIOS session with fault injection.
 * SPDX-License-Identifier: MIT */
#include "../../../src/kernel/fs/network_smb.h"
#include "../../../apps/netshare/share.h"
#include "../../../apps/libprint/print.h"
#include "../../../apps/libprint/provider.h"
#ifndef NETPRINT_OLD
#include "../../../apps/libprint/netprint.h"
#endif
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef NP_PRINT
#define NP_PRINT 8u
#endif
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"%s:%d: CHECK failed: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)

void *fs_contig_alloc(size_t n) { return calloc(1,n); }
void fs_contig_free(void *p,size_t n) { (void)n; free(p); }

/* Server peer: production ns_dispatch behind in-memory NBT sessions, one
 * per client connection, as the daemon's accepted sockets. */
static struct ns_config config;
static struct ns_browser browser;
struct wire {
    int connected, broken;
    struct ns_session session;
    uint8_t tx[NS_PACKET+8], rx[NS_PACKET+8];
    size_t tx_used, rx_used, rx_at;
};
#define WIRES 4
static struct wire wires[WIRES];
static struct {
    int down;
    unsigned cut_after_writes, writes;
    unsigned commands[256], lpt1_trees, disk_trees;
} peer;
static const uint8_t challenge[8]={1,2,3,4,5,6,7,8};
static int send_bytes(void *ctx,const void *data,size_t n)
{
    struct wire *w=ctx;
    if(w->broken || !w->connected) return -ECONNRESET;
    if(n>sizeof(w->tx)-w->tx_used) return -EMSGSIZE;
    memcpy(w->tx+w->tx_used,data,n); w->tx_used+=n;
    if(w->tx_used<4) return (int)n;
    size_t frame=(size_t)w->tx[1]<<16|(size_t)w->tx[2]<<8|w->tx[3];
    if(w->tx_used<4+frame) return (int)n;
    CHECK(w->tx_used==4+frame && w->tx[0]==0);
    const uint8_t *q=w->tx+4; unsigned cmd=q[4]; peer.commands[cmd]++;
    if(cmd==0x75) {
        /* The OEM service string ends the request. */
        size_t end=frame; while(end && !q[end-1]) end--;
        const char *service=(const char *)q+end; while(service>(const char *)q && service[-1]) service--;
        if(!strcmp(service,"LPT1:")) peer.lpt1_trees++; else if(!strcmp(service,"A:")) peer.disk_trees++;
    }
    if(cmd==0x2f && peer.cut_after_writes && ++peer.writes>peer.cut_after_writes) {
        /* The link drops before the server answers this write. */
        w->broken=1; ns_session_close(&w->session); w->tx_used=0; return -ECONNRESET;
    }
    int k=ns_dispatch(&config,&browser,&w->session,w->tx+4,frame,w->rx+4,NS_PACKET);
    CHECK(k>=35);
    w->rx[0]=0; w->rx[1]=(uint8_t)(k>>16); w->rx[2]=(uint8_t)(k>>8); w->rx[3]=(uint8_t)k;
    w->rx_used=4+(size_t)k; w->rx_at=0; w->tx_used=0; return (int)n;
}
static int recv_bytes(void *ctx,void *out,size_t n)
{
    struct wire *w=ctx;
    if(w->broken || w->rx_at==w->rx_used) return -ECONNRESET;
    if(n>w->rx_used-w->rx_at) n=w->rx_used-w->rx_at;
    memcpy(out,w->rx+w->rx_at,n); w->rx_at+=n; return (int)n;
}
static int transport_open(void *ctx,const struct smb_path *p,struct smb_io *io,void **owner)
{
    (void)ctx; CHECK(!strcmp(p->server,"CIUKIOS"));
    if(peer.down) return -EHOSTUNREACH;
    struct wire *w=0; for(unsigned i=0;i<WIRES && !w;i++) if(!wires[i].connected) w=&wires[i];
    CHECK(w);
    ns_session_init(&w->session,challenge); w->connected=1; w->broken=0; w->tx_used=w->rx_used=w->rx_at=0;
    *io=(struct smb_io){w,send_bytes,recv_bytes}; *owner=w; return 0;
}
/* Connection teardown: the server closes the session, discarding any
 * unfinished spool file (apps/netshare handle_close). */
static void transport_close(void *ctx,void *owner)
{ (void)ctx; struct wire *w=owner; CHECK(w->connected); ns_session_close(&w->session); w->connected=0; w->broken=0; }
static int transport_random(void *ctx,void *out,size_t n) { (void)ctx; memset(out,0x5a,n); return 0; }
static unsigned connected(void) { unsigned n=0; for(unsigned i=0;i<WIRES;i++) n+=wires[i].connected; return n; }
static struct np_smb_transport transport={&peer,transport_open,transport_close,NULL,transport_random};
static struct np_router router;
static const struct np_identity who={1000,7};

#ifndef NETPRINT_OLD
/* The redirector backend over the same kernel router the native open(2)
 * path uses (network_native.inc): position bookkeeping as a descriptor. */
static uint64_t position[NP_HANDLES];
static int router_open(void *ctx,const char *target)
{
    (void)ctx; struct np_info info; int h=np_open(&router,who,target,O_WRONLY|O_CREAT|O_TRUNC,&info);
    if(h<0) { errno=-h; return -1; } position[(unsigned)h%NP_HANDLES]=0; return h;
}
static int router_write(void *ctx,int h,const void *data,size_t n)
{
    (void)ctx; int k=np_io(&router,who,h,position[(unsigned)h%NP_HANDLES],(void *)data,(unsigned)n,true);
    if(k<0) { errno=-k; return -1; } position[(unsigned)h%NP_HANDLES]+=(unsigned)k; return k;
}
static int router_close(void *ctx,int h) { (void)ctx; int e=np_close(&router,who,h); if(e) { errno=-e; return -1; } return 0; }
static void router_abort(void *ctx,int h,const char *target,int lost)
{ (void)ctx; if(!lost) (void)np_cancel_name(&router,who,target,NP_FORCE); (void)np_close(&router,who,h); }
static const struct cp_net_backend backend={NULL,router_open,router_write,router_close,router_abort};
static void install(void) { cp_network_backend(&backend); }
#else
static void install(void) {}
#endif

#define CLIENT "client"
#define TARGET "\\\\CIUKIOS\\LASER"
static unsigned printer;
static unsigned char document[9000];
static void setup(const char *password)
{
    CHECK(!setenv("TMPDIR",".",1));
    ns_defaults(&config); config.printers=1; config.files=1;
    config.shares[0]=(struct ns_share){.present=1,.type=NS_PRINTER,.access=NS_FULL,.printer=0};
    strcpy(config.shares[0].name,"LASER"); strcpy(config.shares[0].path,"/");
    if(password) { config.shares[0].full_set=1; CHECK(!ns_lm_hash(password,config.shares[0].full_hash)); }
    config.shares[1]=(struct ns_share){.present=1,.type=NS_DISK,.access=NS_FULL};
    strcpy(config.shares[1].name,"PUBLIC"); CHECK(!mkdir("public",0700)); CHECK(realpath("public",config.shares[1].path));
    CHECK(!cp_init(NULL));               /* the server's own queue, srvspool */
    CHECK(!cp_init(CLIENT));
    CHECK(!cp_add_printer(CLIENT,"Laser on CIUKIOS",TARGET,CP_TEXT,&printer));
    for(unsigned i=0;i<sizeof(document);i++) document[i]=(unsigned char)(i*131u+(i>>7)); /* binary, includes 0x00/0x1a/CRLF */
    np_init(&router,(struct np_host){0});
    CHECK(!np_smb_register(&router,&transport));
    install();
}
static int submit(size_t bytes,unsigned copies)
{
    struct cp_page page; cp_page_default(&page); page.copies=copies;
    int id=cp_submit_raw(CLIENT,printer,"Quarterly report",document,bytes,&page,NULL); CHECK(id>0); return id;
}
/* One worker pass per call, as apps/printers/spool.c. */
static int step(unsigned *offline) { unsigned o=0; int r=cp_service_next(CLIENT,&o); if(offline) *offline=o; return r; }
static void drain(void) { for(unsigned i=0;i<200;i++) { unsigned o; int r=step(&o); CHECK(r>=0); if(!r) { CHECK(!o); return; } } CHECK(!"spooler did not finish"); }
static unsigned queued(const char *root) { unsigned ids[CP_JOBS]; int n=cp_job_ids(root,ids); CHECK(n>=0); return (unsigned)n; }
/* Every job in the server's queue holds exactly the document. */
static void server_jobs(unsigned expected,size_t bytes)
{
    unsigned ids[CP_JOBS]; int n=cp_job_ids(NULL,ids); CHECK(n==(int)expected);
    for(int k=0;k<n;k++) {
        struct cp_job j; CHECK(!cp_job_read(NULL,ids[k],&j)); CHECK(j.bytes==bytes && j.printer==0);
        char p[64]; snprintf(p,sizeof(p),"srvspool/j%03u/data",ids[k]);
        FILE *f=fopen(p,"rb"); CHECK(f); unsigned char *got=malloc(bytes+1); CHECK(got);
        CHECK(fread(got,1,bytes+1,f)==bytes && !memcmp(got,document,bytes)); free(got); fclose(f);
    }
}
static unsigned print_handles(void)
{
    unsigned n=0;
    for(unsigned w=0;w<WIRES;w++) for(unsigned i=0;i<NS_HANDLES;i++) if(wires[w].connected && wires[w].session.handles[i].id && wires[w].session.handles[i].print) n++;
    return n;
}
static struct cp_job client_job(int id) { struct cp_job j; CHECK(!cp_job_read(CLIENT,(unsigned)id,&j)); return j; }

/* A job printed to \\host\printer reaches the share's queue intact, one
 * remote job per copy, over a printer tree and a spool file. */
static void test_deliver(void)
{
    setup(NULL); submit(sizeof(document),2); drain();
    CHECK(!queued(CLIENT)); server_jobs(2,sizeof(document));
    CHECK(peer.lpt1_trees==1 && !peer.disk_trees && peer.commands[0xc0]==2 && peer.commands[0x04]==2 && !peer.commands[0xa2]);
    CHECK(peer.commands[0x2f]==2*((sizeof(document)+1023)/1024) && !print_handles());
    /* A disk tree on the printer, or a printer tree on a disk share, is
     * refused as a wrong device type (MS-CIFS 3.3.5.45). */
    struct np_info info; CHECK(np_stat(&router,who,"\\\\CIUKIOS\\LASER\\x",&info)==-ENODEV);
    struct np_mapping disk={.target="\\\\CIUKIOS\\PUBLIC",.flags=NP_PRINT};
    CHECK(np_map(&router,who,&disk,"")==-ENODEV);
    puts("PASS deliver: two copies over LPT1: tree, OPEN_PRINT_FILE, WRITE_ANDX and CLOSE reach the server queue byte-exact");
}
/* Cancel while the remote spool file is half written: the server never
 * queues the partial document and later jobs still print. */
static void test_cancel(void)
{
    setup(NULL); int id=submit(sizeof(document),1);
    for(unsigned i=0;i<3;i++) CHECK(step(NULL)==1);
    CHECK(client_job(id).offset==3072 && print_handles()==1 && !queued(NULL));
    CHECK(!cp_job_control(CLIENT,(unsigned)id,CP_CANCEL)); CHECK(step(NULL)==1);
    CHECK(!queued(CLIENT) && !queued(NULL) && !print_handles());
    submit(4000,1); drain(); server_jobs(1,4000);
    puts("PASS cancel: a half-sent job is withdrawn without printing; the next job prints intact");
}
/* Use Printer Offline keeps jobs on this computer; online resumes. */
static void test_offline(void)
{
    setup(NULL); CHECK(!cp_printer_offline(CLIENT,printer,1));
    int id=submit(sizeof(document),1); unsigned offline=9;
    CHECK(step(&offline)==0 && offline==0 && client_job(id).state==CP_OFFLINE);
    CHECK(!peer.commands[0x75] && !peer.commands[0x72]);
    CHECK(!cp_printer_offline(CLIENT,printer,0)); drain();
    CHECK(!queued(CLIENT)); server_jobs(1,sizeof(document));
    puts("PASS offline: deferred job stays local without network traffic and prints after Use Printer Online");
}
/* Server down: the job stays queued Offline and resumes. A link lost in
 * mid-document resends the whole copy on the reconnected session. */
static void test_server_down(void)
{
    setup(NULL); peer.down=1; int id=submit(sizeof(document),1);
    for(unsigned i=0;i<3;i++) { unsigned offline=0; CHECK(step(&offline)==0 && offline==1); }
    struct cp_job j=client_job(id); CHECK(j.state==CP_OFFLINE && !j.offset && !strcmp(j.target,TARGET));
    peer.down=0; drain(); CHECK(!queued(CLIENT)); server_jobs(1,sizeof(document));
    CHECK(!system("rm -rf srvspool/j*"));
    peer.cut_after_writes=4; peer.writes=0; id=submit(sizeof(document),1);
    unsigned offline=0; int r=0;
    for(unsigned i=0;i<6 && !offline;i++) r=step(&offline);
    CHECK(r==0 && offline==1 && client_job(id).state==CP_OFFLINE && client_job(id).offset==4096);
    CHECK(!queued(NULL) && !print_handles() && !connected());
    peer.cut_after_writes=0; drain();
    CHECK(!queued(CLIENT)); server_jobs(1,sizeof(document));
    puts("PASS server down: job kept Offline while unreachable, resumed when the server returns; a mid-document loss resends the copy once");
}
/* A password-protected printer: the session's printer connection (the
 * Add Printer connect, WNetAddConnection2 RESOURCETYPE_PRINT) supplies
 * the password, and an implicit reconnect after a lost link reuses it. */
static void test_credentials(void)
{
    setup("secret"); int id=submit(sizeof(document),1);
    unsigned offline=0; CHECK(step(&offline)==0 && offline==1 && client_job(id).state==CP_OFFLINE);
    struct np_mapping map={.target=TARGET,.flags=NP_PRINT};
    CHECK(np_map(&router,who,&map,"wrong")==-EACCES);
    CHECK(!np_map(&router,who,&map,"secret"));
    peer.cut_after_writes=2; peer.writes=0; offline=0;
    for(unsigned i=0;i<6 && !offline;i++) step(&offline);
    CHECK(offline==1 && client_job(id).offset==2048 && !queued(NULL) && !connected());
    peer.cut_after_writes=0; drain(); server_jobs(1,sizeof(document));
    puts("PASS credentials: printer connection password used for the job and for implicit reconnection after a lost link");
}
#ifndef NETPRINT_OLD
/* A worker stopping in mid-document withdraws the unfinished spool file
 * instead of letting exit close (queue) it; the next worker resends it. */
static void test_worker_stop(void)
{
    setup(NULL); int id=submit(sizeof(document),1);
    for(unsigned i=0;i<4;i++) CHECK(step(NULL)==1);
    CHECK(client_job(id).offset==4096 && print_handles()==1);
    cp_network_abandon(); CHECK(!print_handles() && !queued(NULL) && !connected());
    drain(); CHECK(!queued(CLIENT)); server_jobs(1,sizeof(document));
    puts("PASS worker stop: a half-sent copy is withdrawn, not queued, and the next pass resends it whole");
}
#else
static void test_worker_stop(void) { setup(NULL); exit(3); }
#endif
int main(int argc,char **argv)
{
    CHECK(argc==2);
    if(!strcmp(argv[1],"deliver")) test_deliver();
    else if(!strcmp(argv[1],"cancel")) test_cancel();
    else if(!strcmp(argv[1],"offline")) test_offline();
    else if(!strcmp(argv[1],"server-down")) test_server_down();
    else if(!strcmp(argv[1],"credentials")) test_credentials();
    else if(!strcmp(argv[1],"worker-stop")) test_worker_stop();
    else return 2;
    np_destroy(&router); return 0;
}

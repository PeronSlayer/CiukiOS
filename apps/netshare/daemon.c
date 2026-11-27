/* SPDX-License-Identifier: MIT
 * One bounded, nonblocking event loop. Never runs on the desktop input thread. */
#include "share.h"
#include "browse_client.h"
#include <arpa/inet.h>
#ifdef __CIUKIOS__
#include <ciuki/net.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define CLIENTS 4
struct client {
    int fd,netbios,session_ready,waiting,closing;
    uint32_t local;
    struct ns_session session;
    uint8_t input[NS_PACKET+4],output[NS_PACKET+4];
    size_t received,target,sent,pending;
    uint64_t touched;
};
static volatile sig_atomic_t running=1;
static void stop(int sig) { (void)sig;running=0; }
static uint64_t now_ms(void)
{ struct timespec t={0};clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000; }
static int endpoint(unsigned port,int udp)
{
    int fd=socket(AF_INET,(udp ? SOCK_DGRAM : SOCK_STREAM)|SOCK_NONBLOCK,0);if (fd<0) return -1;
    int one=1;setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
    if (udp) setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&one,sizeof(one));
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr={.s_addr=INADDR_ANY}};
    if (bind(fd,(const void *)&a,sizeof(a)) || (!udp && listen(fd,CLIENTS))) { close(fd);return -1; }return fd;
}
#define INTERFACES 8
struct link {
    uint32_t address,mask,broadcast;
    struct ns_registration names[4];
    struct ns_election election;
    unsigned master_registered;
    uint64_t master_next,announce,backup_next;
    uint32_t backup_token,master_address;
    char master_name[16];
    int backup;
    /* fx-peerqual: send one AnnouncementRequest with the next announcement
     * (set on becoming local master browser, MS-BRWS 2.2.2/3.3.6). */
    int request;
};
/* fx-peerqual: MS-BRWS 3.2.5.1, a server answers an AnnouncementRequest
 * after a random delay in [0, 30] s, so a segment's servers do not answer at
 * once (and a request never triggers an immediate answer). */
static uint64_t announcement_delay(uint64_t now)
{ uint32_t r=0;if (getentropy(&r,sizeof(r))) r=(uint32_t)now*2654435761u;return r%30001u; }
/* fx-net-scope (review MEDIUM 2): a Direct Cable Connection is a sharing
 * link of its own, as the Windows 98 DCC host shares over its cable. It is
 * added only while a cable session (not an ISP dial-up or a VPN tunnel,
 * whose Dial-Up adapter Windows 98 leaves unbound from File and Printer
 * Sharing) is connected and both ends are in 169.254.55.0/30. Its "subnet"
 * is that /30 and its broadcast target is the peer itself. Addresses are in
 * network byte order. */
static int cable_address(uint32_t address) { return (ntohl(address)&0xfffffffcu)==0xa9fe3700u; }
static __attribute__((unused)) int cable_link(int connected_cable,uint32_t address,uint32_t peer,struct link *out)
{
    if (!connected_cable || !cable_address(address) || !cable_address(peer) || address==peer) return 0;
    *out=(struct link){.address=address,.mask=htonl(0xfffffffcu),.broadcast=peer};return 1;
}
#ifdef __CIUKIOS__
/* fx-bc-nw6: Network > TCP/IP -> adapter > Bindings. File and printer
 * sharing serves only adapters whose TCP/IP binding includes it (bit i);
 * without the version 2 record (older kernel) every adapter is bound. */
static unsigned sharing_bindings(void)
{
    struct ciuki_network_admin2 q={.head={.version=CIUKI_NETWORK_ADMIN_VERSION2,.size=sizeof(q),.operation=CIUKI_NETWORK_ADMIN_GET}};
    int fd=open("/dev/net",O_RDONLY|O_CLOEXEC);if (fd<0) return 3;
    int r=ciuki_devctl(fd,NET_PROVIDER_ADMIN,&q,sizeof(q));close(fd);
    return r ? 3 : q.sharing_bindings;
}
#endif
static unsigned local_addresses(struct link *out)
{
#ifdef __CIUKIOS__
    struct ciuki_net_control c={.version=1,.size=sizeof(c)};
    if (ciuki_net_info(CIUKI_NET_INFO_CONFIG,&c,sizeof(c))) return 0;
    unsigned count=c.count,n=0,bound=sharing_bindings();
    for (unsigned i=0;i<count && n<INTERFACES;i++) {
        if (i<32 && !(bound&(1u<<i))) continue;
        c=(struct ciuki_net_control){.version=1,.size=sizeof(c),.index=i};
        if (!ciuki_net_info(CIUKI_NET_INFO_CONFIG,&c,sizeof(c)) && c.address && c.mask && c.config.enabled && c.link) out[n++]=(struct link){.address=c.address,.mask=c.mask,.broadcast=c.address|~c.mask};
    }
    /* The serial slot only (never the tunnel slot): a connected DCC session. */
    struct ciuki_dialup d={.version=CIUKI_DUN_VERSION,.size=sizeof(d)};
    if (n<INTERFACES && !ciuki_dialup_control(CIUKI_DUN_GET,&d) && !(d.flags&CIUKI_DUN_VPN) &&
        cable_link(d.state==CIUKI_DUN_CONNECTED && (d.flags&(CIUKI_DUN_CABLE_HOST|CIUKI_DUN_CABLE_GUEST|CIUKI_DUN_ANSWER)),d.address,d.peer,&out[n])) n++;
    return n;
#else
    out[0]=(struct link){.address=inet_addr("127.0.0.1"),.mask=inet_addr("255.0.0.0"),.broadcast=inet_addr("127.255.255.255")};return 1;
#endif
}
static struct link *link_for(struct link *links,unsigned n,uint32_t address)
{
    for (unsigned i=0;i<n;i++) if ((address&links[i].mask)==(links[i].address&links[i].mask)) return &links[i];
    return n ? &links[0] : NULL;
}
static void datagram(int fd,unsigned port,uint32_t address,const uint8_t *p,size_t n)
{
    if (fd<0 || !n) return;
    struct sockaddr_in target={.sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr={.s_addr=address}};
    (void)sendto(fd,p,n,0,(const void *)&target,sizeof(target));
}
static void disconnect(struct client *c)
{ if (c->fd>=0) close(c->fd);ns_session_close(&c->session);memset(c,0,sizeof(*c));c->fd=-1; }
static int dispatch_record(struct client *c,const struct ns_config *config,struct ns_browser *b)
{
    size_t bytes=c->target-4;
    int length=ns_dispatch(config,b,&c->session,c->input+4,bytes,c->output+4,NS_PACKET);
    if (length==-2) { c->waiting=1;return 0; }
    c->waiting=0;if (length<0) return -1;
    if (length) { c->output[0]=0;c->output[1]=0;c->output[2]=(uint8_t)((unsigned)length>>8);c->output[3]=(uint8_t)length;c->pending=(size_t)length+4; }
    c->received=c->target=c->sent=0;return 0;
}
static int receive(struct client *c,const struct ns_config *config,struct ns_browser *b)
{
    if (c->pending || c->waiting) return 0;
    if (!c->target) c->target=4;
    ssize_t n=recv(c->fd,c->input+c->received,c->target-c->received,0);
    if (n<0) return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR ? 0 : -1;
    if (!n) return -1;c->received+=(size_t)n;c->touched=now_ms();
    if (c->received<4) return 0;
    size_t bytes=(size_t)c->input[1]<<16|(size_t)c->input[2]<<8|c->input[3];
    if (bytes>NS_PACKET || (c->input[1]&0xfe)) return -1;
    c->target=4+bytes;if (c->received<c->target) return 0;
    if (c->input[0]==0x85 && !bytes && c->netbios && c->session_ready) { c->received=c->target=0;return 0; }
    if (c->input[0]==0x81 && c->netbios && !c->session_ready) {
        char called[17],calling[17];
        if (bytes!=68 || ns_nb_decode(c->input+4,68,called) || ns_nb_decode(c->input+38,34,calling)) return -1;
        /* fx-bc-nw3: names other than the server's are retargeted to the
         * kernel NetBIOS engine (NCB LISTEN), then this connection ends. */
        int good=0;c->pending=ns_session_reply(config,called,c->local,c->output,&good);c->session_ready=good;c->closing=!good;
    } else if (c->input[0]==0 && (!c->netbios || c->session_ready)) {
        return dispatch_record(c,config,b);
    } else return -1;
    c->received=c->target=c->sent=0;return 0;
}
static int transmit(struct client *c)
{
    ssize_t n=send(c->fd,c->output+c->sent,c->pending-c->sent,MSG_NOSIGNAL);
    if (n<0) return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR ? 0 : -1;
    if (!n) return -1;c->sent+=(size_t)n;c->touched=now_ms();if (c->sent==c->pending) { c->sent=c->pending=0;if (c->closing) return -1; }return 0;
}
/* fx-netshare-io: the published view is replaced atomically (sibling file
 * and rename) so a reader never sees a partial list, but it is not fsynced:
 * like the Windows 98 browse list it is runtime state that a restart
 * rebuilds from announcements. Every call site only marks the view; one
 * write happens when the coalesced view differs from the last one written. */
static int publish_write(const struct ns_browser *b)
{
    char tmp[NS_PATH];snprintf(tmp,sizeof(tmp),"%s.tmp",ns_cache_path());
    FILE *f=fopen(tmp,"wb");if (!f) return -1;
    int e=fwrite(b,1,sizeof(*b),f)!=sizeof(*b);if (fclose(f)) e=1;
    if (!e && rename(tmp,ns_cache_path())) e=1;
    if (e) unlink(tmp);return e ? -1 : 0;
}
static void publish_restore(struct ns_publish *p)
{
    /* The view already on disk (from the previous session) is the baseline:
     * an unchanged empty list is not rewritten at every start. */
    FILE *f=fopen(ns_cache_path(),"rb");
    int ok=f && fread(&p->view,1,sizeof(p->view),f)==sizeof(p->view) && fgetc(f)==EOF;
    if (f) fclose(f);
    ns_publish_init(p,ok ? &p->view : NULL);
}
static void publish_tick(struct ns_publish *p,const struct ns_browser *b,uint64_t now)
{ const struct ns_browser *view=ns_publish_due(p,b,now);if (view) ns_publish_done(p,publish_write(view),now); }
/* fx-gap61 round 3 NW-6/NW-12: the Browser half of LMHOSTS #DOM. The domain master browser's <domain>[0x1B]
 * name is resolved off the event loop (the h-node resolver may wait for WINS and broadcast retries while this
 * loop serves files); one lookup at a time, polled by the loop. The host build has no resolver unless a test
 * installs ns_dmb_resolver. */
struct dmb_state { int purpose, asking; char group[16], name[16]; uint64_t next; uint32_t token, address; };
static int (*ns_dmb_resolver)(const char *,unsigned,uint32_t *)
#ifdef __CIUKIOS__
    =ciuki_netbios_resolve
#endif
    ;
#ifdef __CIUKIOS__
#include <pthread.h>
static pthread_mutex_t dmb_lock=PTHREAD_MUTEX_INITIALIZER;
static int dmb_busy,dmb_result;static char dmb_query[16];static unsigned dmb_suffix;static uint32_t dmb_answer;
static void *dmb_worker(void *unused)
{
    (void)unused;char name[16];unsigned suffix;uint32_t address=0;
    pthread_mutex_lock(&dmb_lock);memcpy(name,dmb_query,sizeof(name));suffix=dmb_suffix;pthread_mutex_unlock(&dmb_lock);
    int found=!ns_dmb_resolver(name,suffix,&address) && address;
    pthread_mutex_lock(&dmb_lock);dmb_answer=address;dmb_result=found ? 1 : -1;pthread_mutex_unlock(&dmb_lock);return NULL;
}
static int dmb_lookup_start(const char *name,unsigned suffix)
{
    pthread_mutex_lock(&dmb_lock);int busy=dmb_busy;
    if (!busy) { dmb_busy=1;dmb_result=0;snprintf(dmb_query,sizeof(dmb_query),"%s",name);dmb_suffix=suffix; }
    pthread_mutex_unlock(&dmb_lock);if (busy) return 0;
    pthread_t thread;pthread_attr_t attributes;int e=pthread_attr_init(&attributes);
    if (!e) { (void)pthread_attr_setdetachstate(&attributes,PTHREAD_CREATE_DETACHED);e=pthread_create(&thread,&attributes,dmb_worker,NULL);pthread_attr_destroy(&attributes); }
    if (e) { pthread_mutex_lock(&dmb_lock);dmb_busy=0;pthread_mutex_unlock(&dmb_lock);return 0; }
    return 1;
}
/* 1 with *address, -1 not found, 0 still running. */
static int dmb_lookup_poll(uint32_t *address)
{
    pthread_mutex_lock(&dmb_lock);int r=dmb_result;if (r) { *address=dmb_answer;dmb_busy=0;dmb_result=0; }pthread_mutex_unlock(&dmb_lock);return r;
}
#else
static int dmb_pending;static uint32_t dmb_pending_address;
static int dmb_lookup_start(const char *name,unsigned suffix)
{ dmb_pending=ns_dmb_resolver && !ns_dmb_resolver(name,suffix,&dmb_pending_address) && dmb_pending_address ? 1 : -1;return 1; }
static int dmb_lookup_poll(uint32_t *address) { int r=dmb_pending;dmb_pending=0;if (r>0) *address=dmb_pending_address;return r; }
#endif
static int own_address(const struct link *links,unsigned count,uint32_t address)
{ for (unsigned i=0;i<count;i++) if (links[i].address==address) return 1;return 0; }
/* Sync the domain-wide server and domain lists from the domain master browser (or the backup it named). */
static void dmb_sync(struct dmb_state *d,struct ns_sync *s,const struct ns_config *config,struct ns_config *scratch,uint32_t address,const char *name,uint64_t now)
{
    *scratch=*config;strcpy(scratch->workgroup,d->group);
    if (s->fd>=0) return;                                       /* a sync is running: the next timer round retries */
    s->next=0;(void)ns_sync_start(s,address,name,scratch,now);
}
static void dmb_tick(struct dmb_state *d,const struct ns_browser *browser,const struct ns_config *config,struct ns_config *scratch,
                     const char *selected,struct link *links,unsigned count,struct ns_sync *syncs,int fd,uint16_t *sequence,uint64_t now)
{
    char group[16];
    int purpose=ns_dmb_target(browser,config,selected,links[0].election.master && links[0].master_registered>=3,group);
    if (purpose!=d->purpose || !ns_equal(group,d->group)) { memset(d,0,sizeof(*d));d->purpose=purpose;strcpy(d->group,group); }
    if (!purpose) return;
    if (!d->asking && now>=d->next && dmb_lookup_start(group,0x1b)) {
        d->asking=1;d->next=now+(purpose==NS_DMB_REMOTE ? NS_DMB_RETRY : NS_DMB_PERIOD);
    }
    if (!d->asking) return;
    uint32_t address=0;int r=dmb_lookup_poll(&address);if (!r) return;
    int step=d->asking;d->asking=0;
    if (r<0 || own_address(links,count,address)) return;
    if (step==2) { dmb_sync(d,&syncs[0],config,scratch,address,d->name,now);return; }
    uint8_t packet[512];d->address=address;d->token=((uint32_t)*sequence<<16)^(uint32_t)now^0x1b1b0000u;if (!d->token) d->token=1;
    size_t n=ns_backup_request(config,links[0].address,(*sequence)++,group,d->token,packet,sizeof(packet));datagram(fd,138,address,packet,n);
}
/* GetBackupListResponse from the domain master browser: announce this segment's master to the PDC (segment
 * master browser) and pull the domain-wide lists from the responder or the backup browser it named. */
static int dmb_response(struct dmb_state *d,const uint8_t *payload,size_t bytes,const char *source,uint32_t from,const struct ns_config *config,
                        struct ns_config *scratch,struct link *l,struct ns_sync *syncs,int fd,uint16_t *sequence,uint8_t *out,uint64_t now)
{
    char chosen[16];
    if (!d->token || from!=d->address || !ns_backup_response(payload,bytes,d->token,source,chosen)) return 0;
    d->token=0;d->next=now+NS_DMB_PERIOD;                       /* answered: the 12-minute NetServerEnum2 timer */
    if (d->purpose==NS_DMB_SEGMENT) { size_t n=ns_master_announcement(config,l->address,(*sequence)++,source,out,2048);datagram(fd,138,from,out,n); }
    if (ns_equal(chosen,source)) dmb_sync(d,&syncs[0],config,scratch,from,source,now);
    else { strcpy(d->name,chosen);if (dmb_lookup_start(chosen,0x20)) d->asking=2; }
    return 1;
}
int ns_daemon(const char *path)
{
    struct sigaction action;memset(&action,0,sizeof(action));action.sa_handler=stop;sigemptyset(&action.sa_mask);
    if (sigaction(SIGTERM,&action,NULL) || sigaction(SIGINT,&action,NULL)) return 1;
    struct client *clients=calloc(CLIENTS,sizeof(*clients));struct ns_browser *browser=calloc(1,sizeof(*browser));
    struct ns_config *configs=calloc(2,sizeof(*configs)),*config=configs,*next=configs ? configs+1 : NULL;
    struct link *links=calloc(INTERFACES*2,sizeof(*links)),*observed=links ? links+INTERFACES : NULL;
    struct ns_sync *syncs=calloc(INTERFACES,sizeof(*syncs));
    struct ns_publish *publish=malloc(sizeof(*publish));
    uint8_t *datagrams=malloc(4096);
    if (!clients || !browser || !configs || !datagrams || !links || !syncs || !publish) { free(clients);free(browser);free(configs);free(datagrams);free(links);free(syncs);free(publish);return 1; }
    publish_restore(publish);
    for (unsigned i=0;i<CLIENTS;i++) clients[i].fd=-1;
    for (unsigned i=0;i<INTERFACES;i++) ns_sync_init(&syncs[i]);
    struct ns_session *peers[CLIENTS];for (unsigned i=0;i<CLIENTS;i++) peers[i]=&clients[i].session;
    struct dmb_state dmb;memset(&dmb,0,sizeof(dmb));
    char selected[16]="";ns_defaults(config);int fd[4]={-1,-1,-1,-1};uint64_t refresh=0;uint16_t sequence=1;unsigned count=0;
    while (running) {
        uint64_t now=now_ms();
        if (now>=refresh) {
            refresh=now+2000;if (ns_load(path,next)) ns_defaults(next);
            unsigned seen=local_addresses(observed);int changed=seen!=count || memcmp(next,config,sizeof(*config));
            for (unsigned i=0;!changed && i<seen;i++) changed=observed[i].address!=links[i].address || observed[i].mask!=links[i].mask;
            if (changed) {
                for (unsigned i=0;i<INTERFACES;i++) ns_sync_close(&syncs[i]);
                for (unsigned i=0;i<CLIENTS;i++) disconnect(&clients[i]);
                for (unsigned i=0;i<count;i++) for (unsigned j=0;j<4;j++) { uint8_t p[80];size_t n=ns_registration_release(&links[i].names[j],config,sequence++,p);datagram(fd[0],137,links[i].names[j].destination,p,n); }
                for (unsigned i=0;i<4;i++) if (fd[i]>=0) { close(fd[i]);fd[i]=-1; }
                *config=*next;count=seen;memset(browser,0,sizeof(*browser));ns_publish_mark(publish,now);
                for (unsigned i=0;i<count;i++) {
                    links[i]=observed[i];ns_election_init(&links[i].election,now);
                    for (unsigned j=0;j<4;j++) ns_registration_init(&links[i].names[j],links[i].address,links[i].broadcast,j==0 ? 0 : j==1 ? 0x20 : j==2 ? 0x1e : 0x1d,now);
                    for (unsigned j=0;j<4;j++) links[i].names[j].multihomed=count>1;
                }
            }
            char requested[16]={0},request_path[NS_PATH+16];snprintf(request_path,sizeof(request_path),"%s.request",ns_cache_path());
            FILE *request=fopen(request_path,"rb");if (request) { if (fread(requested,1,16,request)!=16 || fgetc(request)!=EOF || !memchr(requested,0,16) || !ns_name_valid(requested,15)) requested[0]=0;fclose(request); }
            if (!requested[0]) strcpy(requested,config->workgroup);
            if (!ns_equal(selected,requested)) { strcpy(selected,requested);for (unsigned i=0;i<INTERFACES;i++) { ns_sync_close(&syncs[i]);syncs[i].next=0; } }
            if (strcmp(browser->selected,selected)) { strcpy(browser->selected,selected);ns_publish_mark(publish,now); }
            if (ns_browser_expire(browser,now)) ns_publish_mark(publish,now);
            if (count && (config->files || config->printers || config->browse)) { if (fd[0]<0) fd[0]=endpoint(137,1);if (fd[1]<0) fd[1]=endpoint(138,1); }
        }
        publish_tick(publish,browser,now);
        int available=0;
        for (unsigned i=0;i<count;i++) {
            struct link *l=&links[i];uint8_t packet[2048],payload[80];
            if (ns_sync_step(&syncs[i],browser,now)>0) ns_publish_mark(publish,now);
            if (config->browse && syncs[i].fd<0) {
                if (ns_equal(selected,config->workgroup)) { if (l->master_address && !l->election.master) (void)ns_sync_start(&syncs[i],l->master_address,l->master_name,config,now); }
                else for (unsigned g=0;g<NS_PEERS;g++) if (ns_equal(browser->groups[g].name,selected) && browser->groups[g].address) {
                    struct ns_config *browse=next;*browse=*config;strcpy(browse->workgroup,selected);(void)ns_sync_start(&syncs[i],browser->groups[g].address,browser->groups[g].comment,browse,now);break;
                }
            }
            int conflict=l->names[0].conflict || l->names[1].conflict;
            if (fd[0]>=0 && !conflict) for (unsigned j=0;j<4;j++) {
                if ((j==1 && !(config->files || config->printers || config->browse)) || (j>=2 && !config->browse) || (j==3 && !l->election.master)) continue;
                size_t n=ns_registration_tick(&l->names[j],config,now,sequence,packet);if (n) sequence++;datagram(fd[0],137,l->names[j].destination,packet,n);
            }
            if (conflict || !l->names[0].registered || !l->names[1].registered) continue;
            if (config->files || config->printers || config->browse) available=1;
            if (fd[1]<0 || !config->browse) continue;
            size_t bytes=ns_election_tick(&l->election,config,now,payload);
            if (bytes && payload[0]==8) { size_t n=ns_browser_emit(config,l->address,sequence++,config->workgroup,0x1e,payload,bytes,packet,sizeof(packet),0);datagram(fd[1],138,l->broadcast,packet,n); }
            if (l->names[3].conflict) {
                l->election.master=0;l->election.rounds=0;l->election.next=now+180000;l->master_registered=0;
                ns_registration_init(&l->names[3],l->address,l->broadcast,0x1d,now);
            }
            if (l->election.master && l->names[3].registered && !l->master_registered) { l->announce=0;l->request=1; }
            l->master_registered=l->names[3].registered ? 3 : 0;
            if (now>=l->backup_next && !l->election.master) {
                uint8_t ask[6]={9,3};l->backup_token=((uint32_t)sequence<<16)^(uint32_t)now;
                for (unsigned j=0;j<4;j++) ask[2+j]=(uint8_t)(l->backup_token>>(8*j));
                size_t n=ns_browser_emit(config,l->address,sequence++,config->workgroup,0x1d,ask,6,packet,sizeof(packet),0);datagram(fd[1],138,l->broadcast,packet,n);l->backup_next=now+30000;
            }
            if (now>=l->announce) {
                size_t n=ns_announce(config,l->address,sequence++,packet,sizeof(packet),0);
                if (l->backup) packet[194]|=2;
                if (l->election.master) packet[194]|=4;
                packet[194]|=1; /* potential/backup/master browser type bits */
                datagram(fd[1],138,l->broadcast,packet,n);
                ns_announcement(browser,config,packet,n,l->address,now);
                if (l->election.master && l->master_registered>=3) {
                    packet[168]=0x0f;packet[194]|=4;ns_nb_name(packet+48,config->workgroup,0x1e);datagram(fd[1],138,l->broadcast,packet,n);
                    uint8_t domain[80]={12};domain[2]=0x60;domain[3]=0xea;strcpy((char *)domain+6,config->workgroup);domain[22]=4;domain[23]=10;domain[27]=0x80;domain[28]=15;domain[29]=1;domain[30]=0x55;domain[31]=0xaa;strcpy((char *)domain+32,config->computer);
                    n=ns_browser_emit(config,l->address,sequence++,"\1\2__MSBROWSE__\2",1,domain,33+strlen(config->computer),packet,sizeof(packet),0);datagram(fd[1],138,l->broadcast,packet,n);ns_announcement(browser,config,packet,n,l->address,now);
                }
                if (l->election.master && l->master_registered>=3) {
                    unsigned servers=0,backups=0;for (unsigned j=0;j<NS_PEERS;j++) if (browser->peers[j].name[0] && ns_equal(browser->peers[j].group,config->workgroup)) { servers++;backups+=!!(browser->peers[j].types&0x20000); }
                    unsigned need=(servers+31)/32;if (!need) need=1;
                    for (unsigned j=0;j<NS_PEERS && backups<need;j++) { const struct ns_peer *peer=&browser->peers[j];
                        if (!ns_equal(peer->group,config->workgroup) || !(peer->types&0x10000) || peer->types&0x60000 || !peer->address || ns_equal(peer->name,config->computer)) continue;
                        uint8_t promote[17]={11};strcpy((char *)promote+1,peer->name);size_t length=ns_browser_emit(config,l->address,sequence++,peer->name,0,promote,2+strlen(peer->name),packet,sizeof(packet),1);datagram(fd[1],138,peer->address,packet,length);backups++;
                    }
                }
                /* fx-peerqual: the AnnouncementRequest is a new local master
                 * browser's discovery request (MS-BRWS 2.2.2, 3.3.6), not part
                 * of every periodic announcement. */
                if (l->request) { n=ns_announce(config,l->address,sequence++,packet,sizeof(packet),1);datagram(fd[1],138,l->broadcast,packet,n);l->request=0; }
                ns_publish_mark(publish,now);l->announce=now+60000;
            }
        }
        if (count && fd[1]>=0 && config->browse) dmb_tick(&dmb,browser,config,next,selected,links,count,syncs,fd[1],&sequence,now);
        if (available) { if (fd[2]<0) fd[2]=endpoint(139,0);if (fd[3]<0) fd[3]=endpoint(445,0); }
        else { for (unsigned i=0;i<CLIENTS;i++) disconnect(&clients[i]);for (unsigned i=2;i<4;i++) if (fd[i]>=0) { close(fd[i]);fd[i]=-1; } }
        struct pollfd fds[4+CLIENTS];for (unsigned i=0;i<4;i++) fds[i]=(struct pollfd){.fd=fd[i],.events=POLLIN};
        for (unsigned i=0;i<CLIENTS;i++) fds[4+i]=(struct pollfd){.fd=clients[i].fd,.events=clients[i].waiting ? 0 : clients[i].pending ? POLLOUT : POLLIN};
        int polled=poll(fds,4+CLIENTS,100);if (polled<0 && errno!=EINTR) break;
        for (unsigned i=0;i<2;i++) if (fd[i]>=0 && fds[i].revents&POLLIN) {
            uint8_t *in=datagrams,*out=datagrams+2048;struct sockaddr_in from;socklen_t size=sizeof(from);ssize_t n=recvfrom(fd[i],in,2048,0,(void *)&from,&size);
            if (n<=0 || size!=sizeof(from) || from.sin_family!=AF_INET) continue;
            struct link *l=link_for(links,count,from.sin_addr.s_addr);if (!l) continue;
            if (i==0) {
                /* Resolvers can query from ephemeral ports. Registration
                 * replies still come from the name-service port. */
                if (from.sin_port==htons(137)) for (unsigned a=0;a<count;a++) for (unsigned j=0;j<4;j++) (void)ns_registration_reply(&links[a].names[j],config,in,(size_t)n,from.sin_addr.s_addr,now);
                int own=0;for (unsigned a=0;a<count;a++) own|=from.sin_addr.s_addr==links[a].address;
                if (!own) { int bytes=ns_nb_reply(config,l->address,l->election.master && l->master_registered>=3,in,(size_t)n,out,2048);if (bytes>0) datagram(fd[0],ntohs(from.sin_port),from.sin_addr.s_addr,out,(size_t)bytes); }
            } else if (i==1 && from.sin_port==htons(138) && config->browse) {
                if (ns_announcement(browser,config,in,(size_t)n,from.sin_addr.s_addr,now)) ns_publish_mark(publish,now);
                const uint8_t *payload;size_t bytes;char source[17];
                if (ns_browser_data(config,in,(size_t)n,from.sin_addr.s_addr,&payload,&bytes,source) && bytes) {
                    if (payload[0]==0x0f && bytes>=33 && memchr(payload+6,0,16) && ns_name_valid((const char *)payload+6,15) && !ns_equal((const char *)payload+6,config->computer)) {
                        l->master_address=from.sin_addr.s_addr;strcpy(l->master_name,(const char *)payload+6);
                    }
                    if (payload[0]==0x0a && dmb_response(&dmb,payload,bytes,source,from.sin_addr.s_addr,config,next,l,syncs,fd[1],&sequence,out,now)) {}
                    else if (payload[0]==0x0a && bytes>=7 && payload[1] && payload[1]<=NS_PEERS) {
                        uint32_t token=(uint32_t)payload[2]|(uint32_t)payload[3]<<8|(uint32_t)payload[4]<<16|(uint32_t)payload[5]<<24;
                        if (token==l->backup_token) {
                            size_t offset=6;char chosen[16]="";uint32_t ip=0;
                            for (unsigned j=0;j<payload[1] && offset<bytes;j++) { const uint8_t *end=memchr(payload+offset,0,bytes-offset);if (!end || !ns_name_valid((const char *)payload+offset,15)) { chosen[0]=0;break; }
                                if (!chosen[0]) { const char *name=(const char *)payload+offset;if (ns_equal(name,source)) { strcpy(chosen,name);ip=from.sin_addr.s_addr; }
                                    else for (unsigned k=0;k<NS_PEERS;k++) if (ns_equal(browser->peers[k].name,name) && ns_equal(browser->peers[k].group,config->workgroup) && browser->peers[k].address) { strcpy(chosen,name);ip=browser->peers[k].address;break; }
                                }offset=(size_t)(end-payload)+1;
                            }
                            if (chosen[0] && offset==bytes) (void)ns_sync_start(&syncs[l-links],ip,chosen,config,now);
                        }
                    }
                    if (payload[0]==11 && bytes>=2 && memchr(payload+1,0,bytes-1) && ns_equal((const char *)payload+1,config->computer) && from.sin_addr.s_addr==l->master_address) { l->backup=1;l->announce=0;syncs[l-links].next=0; }
                    int lost=ns_election_receive(&l->election,config,payload,bytes,now);
                    if (lost<0) { size_t length=ns_nb_register(config,l->address,0x1d,sequence++,out);out[2]=0x30;out[3]=0x10;memset(out+56,0,4);datagram(fd[0],137,l->broadcast,out,length);l->master_registered=0;ns_registration_init(&l->names[3],l->address,l->broadcast,0x1d,now);l->announce=0; }
                    /* fx-peerqual: its own broadcast request comes back on Linux
                     * and other stacks that loop broadcasts; answering it at once
                     * made an AnnouncementRequest/HostAnnouncement storm. */
                    if (payload[0]==2 && bytes>=3 && memchr(payload+2,0,bytes-2) && from.sin_addr.s_addr!=l->address) {
                        uint64_t due=now+announcement_delay(now);if (due<l->announce) l->announce=due;
                    }
                    if (payload[0]==9 && bytes==6 && payload[1] && l->election.master && l->master_registered>=3) {
                        uint8_t answer[1030]={0x0a,0};memcpy(answer+2,payload+2,4);size_t used=6;unsigned limit=payload[1];if (limit>NS_PEERS) limit=NS_PEERS;
                        for (unsigned j=0;j<NS_PEERS && answer[1]<limit;j++) { const struct ns_peer *peer=&browser->peers[j];if (!peer->name[0] || !ns_equal(peer->group,config->workgroup) || !(peer->types&0x20000) || peer->types&0x40000) continue;size_t n=strlen(peer->name)+1;if (used+n>sizeof(answer)) break;memcpy(answer+used,peer->name,n);used+=n;answer[1]++; }
                        if (!answer[1]) { strcpy((char *)answer+6,config->computer);used=7+strlen(config->computer);answer[1]=1; }
                        size_t length=ns_browser_emit(config,l->address,sequence++,source,0,answer,used,out,2048,1);datagram(fd[1],138,from.sin_addr.s_addr,out,length);
                    }
                }
            }
        }
        for (unsigned i=2;i<4;i++) if (fd[i]>=0 && fds[i].revents&POLLIN) {
            struct sockaddr_in from;socklen_t length=sizeof(from);int accepted=accept(fd[i],(void *)&from,&length);if (accepted<0) continue;
            struct sockaddr_in local;socklen_t local_size=sizeof(local);struct link *l=NULL;
            if (!getsockname(accepted,(void *)&local,&local_size) && local_size==sizeof(local) && local.sin_family==AF_INET) for (unsigned k=0;k<count;k++) if (links[k].address==local.sin_addr.s_addr) { l=&links[k];break; }
            unsigned slot=0;while (slot<CLIENTS && clients[slot].fd>=0) slot++;
            uint8_t challenge[8];
            if (!l || l->names[0].conflict || l->names[1].conflict || slot==CLIENTS || fcntl(accepted,F_SETFL,O_NONBLOCK) || getentropy(challenge,sizeof(challenge))) { close(accepted);continue; }
            struct client *c=&clients[slot];c->fd=accepted;c->local=l->address;c->netbios=i==2;c->touched=now;ns_session_init(&c->session,challenge);c->session.peers=peers;c->session.peer_count=CLIENTS;
        }
        for (unsigned i=0;i<CLIENTS;i++) {
            struct client *c=&clients[i];if (c->fd<0) continue;
            struct link *bound=NULL;for (unsigned k=0;k<count;k++) if (links[k].address==c->local) { bound=&links[k];break; }
            if (!bound || bound->names[0].conflict || bound->names[1].conflict) { disconnect(c);continue; }
            int e=c->waiting ? dispatch_record(c,config,browser) : 0;if (fds[i+4].revents&(POLLERR|POLLHUP|POLLNVAL)) e=-1;
            if (!e && fds[i+4].revents&POLLIN) e=receive(c,config,browser);
            if (!e && fds[i+4].revents&POLLOUT && c->pending) e=transmit(c);
            /* fx-peerqual: receive()/transmit() stamp touched with a fresh
             * now_ms(), later than this pass's now; the unsigned difference
             * then wrapped and dropped a live session whenever the clock
             * ticked between the two reads (found against Samba smbclient). */
            if (e || (now>c->touched && now-c->touched>120000)) disconnect(c);
        }
    }
    for (unsigned i=0;i<count;i++) for (unsigned j=0;j<4;j++) { uint8_t p[80];size_t n=ns_registration_release(&links[i].names[j],config,sequence++,p);datagram(fd[0],137,links[i].names[j].destination,p,n); }
    for (unsigned i=0;i<CLIENTS;i++) disconnect(&clients[i]);for (unsigned i=0;i<4;i++) if (fd[i]>=0) close(fd[i]);
    /* No service holds the list any more: publish it empty (one write, and
     * none when it already is). */
    memset(browser,0,sizeof(*browser));ns_publish_mark(publish,now_ms());publish_tick(publish,browser,UINT64_MAX);free(publish);
    ns_wipe(configs,2*sizeof(*configs));for (unsigned i=0;i<INTERFACES;i++) ns_sync_close(&syncs[i]);
    free(datagrams);free(configs);free(clients);free(browser);free(links);free(syncs);return 0;
}

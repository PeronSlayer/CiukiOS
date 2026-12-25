/* Framing is bounded independently of kernel framing; no operation starts
 * until its whole logical request has validated. SPDX-License-Identifier: MIT */
#include "server.h"
#include "../accounts/kernel_sys.h"
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static void clear(struct rb_client *c){if(c->body){memset(c->body,0,c->total);free(c->body);}c->body=NULL;c->received=c->total=c->op=0;c->request=c->expected=c->deadline=0;}
/* fx-gamesquit: one record per link for every RB_COST_BATCH requests and at
 * its end when it made RB_COST_MIN or more: requests, Win32 requests, the
 * milliseconds this service spent on them (frame complete to reply sent),
 * the longest, the ACCOUNTS lookups made for them (two per request until
 * fx-gamesquit round 2; now none after the link's opening check) and the
 * kernel QUERY_PEER checks (the per-request liveness of the link). The
 * client's own wait (its [win32] activity IPCReceive figures) minus
 * service_ms is the transport and scheduling share. */
#define RB_COST_BATCH 256u
#define RB_COST_MIN 16u
static void link_cost(const struct rb_client *c,const char *why)
{
    fprintf(stderr,"[registry] link-cost endpoint=%u pid=%u why=%s requests=%u win32=%u service_ms=%llu max_ms=%llu account_calls=%llu account_ms=%llu peer_checks=%llu\n",
            c->endpoint,c->pid,why,c->requests,c->win32_requests,(unsigned long long)c->service_ms,(unsigned long long)c->max_ms,
            (unsigned long long)c->account_calls,(unsigned long long)c->account_ms,(unsigned long long)c->peer_checks);
}
static void cost_reset(struct rb_client *c){c->requests=c->win32_requests=0;c->service_ms=c->max_ms=c->account_calls=c->account_ms=c->peer_checks=0;}
static void close_client(struct rb_server *s,struct rb_client *c)
{if(c->lease&&c->requests>=RB_COST_MIN)link_cost(c,"end");
 if(c->lease){rb_disconnect(&s->broker,c->slot);rb_kernel_retire(&s->kernel,c->lease);}clear(c);memset(c,0,sizeof(*c));c->fd=-1;}
int rb_server_init(struct rb_server *s,const struct rb_storage *storage,struct wr_server *win32,
                   int (*account)(void *,uint32_t,struct rb_identity *,int *),void *context)
{
    if(!s||!account)return -EINVAL;memset(s,0,sizeof(*s));struct rb_authority a;
    int e=rb_kernel_init(&s->kernel,&a);if(e)return e;s->kernel.account=account;s->kernel.context=context;
    for(unsigned i=0;i<RB_LINK_MAX;i++)s->clients[i].fd=-1;
    e=rb_init(&s->broker,&a,storage,win32);
    if(!e) { rb_kernel_ndp_init(&s->kernel,&s->driver_store);s->broker.ndp=&s->driver_store; }
    return e;
}
static int answer(struct rb_server *s,struct rb_client *c,int status,const uint8_t *body,size_t n)
{
    if(status)n=0;size_t at=0;
    do{
        int live=rb_kernel_live(&s->kernel,c->lease);
        if(live==-ESRCH){   /* fx-w32fix round 2: the client hung up before its answer (its own deadline, its exit) */
            fprintf(stderr,"[registry] reply dropped op=%u endpoint=%u pid=%u: client closed the link\n",c->op,c->endpoint,c->pid);return -ESRCH;}
        if(live){fprintf(stderr,"[registry] reply refused check=lease op=%u endpoint=%u error=%d\n",c->op,c->endpoint,live);return -ESRCH;}
        struct ciuki_message m={0};uint8_t *p=m.data;size_t take=n-at;if(take>192)take=192;
        rb_put32(p,0x31435343);rb_put32(p+4,1);rb_put32(p+8,64);rb_put32(p+12,4);
        rb_put32(p+16,c->op);rb_put32(p+20,2);rb_put64(p+24,c->request);rb_put32(p+32,c->endpoint);
        rb_put32(p+36,(uint32_t)take);rb_put32(p+48,(uint32_t)status);rb_put32(p+52,(uint32_t)n);rb_put32(p+56,(uint32_t)at);
        if(n>=32&&c->op<RB_WIN32)rb_put64(p+40,rb_get64(body+16));
        if(take)memcpy(p+64,body+at,take);m.length=(uint32_t)(64+take);
        int e=acct_sys_channel_send(c->fd,&m);
        if(e){   /* fx-upd12xfails round 2: the link failed under the send (EPIPE once the
                  * client's end closed; SIGPIPE is ignored, main.c); the caller closes it */
            fprintf(stderr,"[registry] reply-failed op=%u endpoint=%u pid=%u error=%d\n",c->op,c->endpoint,c->pid,-e);return e;}
        at+=take;
    }while(at<n);return 0;
}
/* fx-q3ping: a request that held the service for 100 ms or more names what
 * it spent in ACCOUNTS lookups (rb_account_current, accounts.c), at most one
 * record a second. Fixtures that link no account reader leave it weak. */
#pragma weak rb_account_stats
static uint64_t slow_logged;
static void slow_request(const struct rb_client *c,uint64_t started,const struct rb_account_stats *before,int error)
{
    uint64_t now=acct_sys_monotonic_ms(),elapsed=now-started;
    if(elapsed<100||(slow_logged&&now-slow_logged<1000))return;
    struct rb_account_stats after={0};if(rb_account_stats)rb_account_stats(&after);
    slow_logged=now;
    fprintf(stderr,"[registry] slow-request op=%u ms=%llu account_calls=%llu account_ms=%llu account_connects=%u endpoint=%u error=%d\n",
            c->op,(unsigned long long)elapsed,(unsigned long long)(after.calls-before->calls),
            (unsigned long long)(after.ms-before->ms),after.connects-before->connects,c->endpoint,error);
}
static int frame(struct rb_server *s,struct rb_client *c,const struct ciuki_message *m)
{
    if(m->length<64||m->fd_count)return -EINVAL;const uint8_t *p=m->data;
    uint32_t bytes=rb_get32(p+36),total=rb_get32(p+52),offset=rb_get32(p+56),op=rb_get32(p+16);uint64_t id=rb_get64(p+24),expected=rb_get64(p+40);
    if(rb_get32(p)!=0x31435343||rb_get32(p+4)!=1||rb_get32(p+8)!=64||rb_get32(p+12)!=4||rb_get32(p+20)!=1||
       !id||id<=c->last||rb_get32(p+32)!=c->endpoint||bytes>192||m->length!=64+bytes||rb_get32(p+48)||rb_get32(p+60)||
       total>RB_BODY_MAX||offset>total||bytes>total-offset||(!bytes&&total))return -EINVAL;
    if(!c->body){
        if(offset)return -EINVAL;c->body=malloc(total?total:1);if(!c->body)return -ENOMEM;
        c->op=op;c->request=id;c->total=total;c->expected=expected;c->deadline=acct_sys_monotonic_ms()+5000;
    }
    if(op!=c->op||id!=c->request||total!=c->total||expected!=c->expected||offset!=c->received)return -EINVAL;
    if(bytes)memcpy(c->body+offset,p+64,bytes);c->received+=bytes;
    if(c->received<c->total)return 0;
    uint8_t *reply=malloc(RB_BODY_MAX);if(!reply)return -ENOMEM;size_t n=0;
    int e=0;if(c->op<RB_WIN32&&c->total>=32&&rb_get64(c->body+16)!=expected)e=-EINVAL;
    struct rb_account_stats before={0};if(rb_account_stats)rb_account_stats(&before);
    uint64_t peers_before=s->kernel.peer_queries,started=acct_sys_monotonic_ms();
    if(!e)e=rb_exchange(&s->broker,c->slot,c->op,c->body,c->total,reply,RB_BODY_MAX,&n);
    slow_request(c,started,&before,e);
    if(e==-EINPROGRESS){
        /* fx-w32fix round 3 (lead decision 2): parked behind the Registry
         * Checker backup job; resume_parked answers it. No stream deadline:
         * the client waits with its own (REG_RPC_BACKGROUND_MS for backups). */
        c->parked=1;c->parked_at=started;c->last=c->request;
        memset(c->body,0,c->total);free(c->body);c->body=NULL;c->received=c->total=0;c->expected=0;c->deadline=0;
        memset(reply,0,RB_BODY_MAX);free(reply);return 0;
    }
    if(e&&c->op>=RB_CHECKER_LIST&&c->op<=RB_CHECKER_STATUS)
        fprintf(stderr,"[registry] checker refused op=%u endpoint=%u error=%d\n",c->op,c->endpoint,e);
    int sent=answer(s,c,e,reply,n);memset(reply,0,RB_BODY_MAX);free(reply);c->last=c->request;
    {   /* fx-gamesquit: the link's cost (link_cost) */
        uint64_t spent=acct_sys_monotonic_ms()-started;struct rb_account_stats after={0};if(rb_account_stats)rb_account_stats(&after);
        c->requests++;if(c->op>=RB_WIN32)c->win32_requests++;c->service_ms+=spent;if(spent>c->max_ms)c->max_ms=spent;
        c->account_calls+=after.calls-before.calls;c->account_ms+=after.ms-before.ms;c->peer_checks+=s->kernel.peer_queries-peers_before;
        if(c->requests>=RB_COST_BATCH){link_cost(c,"batch");cost_reset(c);}
    }
    clear(c);
    if(s->broker.links[c->slot].stage||s->broker.links[c->slot].reply||s->broker.links[c->slot].snapshot)c->deadline=acct_sys_monotonic_ms()+5000;
    return sent;
}
/* fx-w32fix round 3 (lead decision 2): the parked Registry Checker requests
 * that can proceed (the finished backup's own request, then the queued ones
 * in arrival order) are answered here, at the start of a pass, so a backup
 * never holds the other links (acc-desktop-cd: 5682 ms, acc-hl-install:
 * 6600 ms inside one request). fx-w32fix round 4: also System Backup's export
 * BEGIN (RB_SNAPSHOT_BEGIN), built by the same worker. */
static void resume_parked(struct rb_server *s)
{
    for(unsigned guard=0;guard<2*RB_LINK_MAX;guard++){
        int slot=rb_parked_next(&s->broker);if(slot<0)return;
        struct rb_client *c=NULL;
        for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease&&s->clients[i].parked&&s->clients[i].slot==(unsigned)slot)c=s->clients+i;
        uint8_t *reply=malloc(RB_BODY_MAX);if(!reply)return;   /* retried at the next pass */
        size_t n=0;int e=rb_resume(&s->broker,(unsigned)slot,reply,RB_BODY_MAX,&n);
        if(e==-EINPROGRESS||!c){memset(reply,0,RB_BODY_MAX);free(reply);continue;}   /* it started the next job */
        if(e)fprintf(stderr,"[registry] checker refused op=%u endpoint=%u error=%d\n",c->op,c->endpoint,e);
        int sent=answer(s,c,e,reply,n);memset(reply,0,RB_BODY_MAX);free(reply);
        uint64_t spent=acct_sys_monotonic_ms()-c->parked_at;
        c->requests++;c->service_ms+=spent;if(spent>c->max_ms)c->max_ms=spent;
        c->parked=0;clear(c);
        /* fx-w32fix round 4: a resumed export BEGIN leaves a snapshot to page
         * (RB_SNAPSHOT_READ): the pending-stream deadline, as frame() sets it. */
        if(!sent&&(s->broker.links[slot].stage||s->broker.links[slot].reply||s->broker.links[slot].snapshot))c->deadline=acct_sys_monotonic_ms()+5000;
        if(sent)close_client(s,c);
    }
}
void rb_server_step(struct rb_server *s,unsigned idle_ms)
{
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease){
        struct rb_client *c=s->clients+i;int live=rb_kernel_live(&s->kernel,c->lease);
        int expired=c->deadline&&acct_sys_monotonic_ms()>=c->deadline;
        /* fx-w32fix round 2 (lead decision 3): -ESRCH is an ordinary close by
         * the client (kernel_adapter.c peer), not a refused lease. */
        if(live==-ESRCH)fprintf(stderr,"[registry] link closed by client endpoint=%u pid=%u\n",c->endpoint,c->pid);
        else if(live||expired)fprintf(stderr,"[registry] link retired check=%s endpoint=%u error=%d\n",live?"lease":"stream_deadline",c->endpoint,live);
        if(live||expired)close_client(s,c);
    }
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(!s->clients[i].lease){
        uintptr_t lease=0;int fd=-1;uint32_t generation=0;int e=rb_kernel_accept(&s->kernel,&lease,&fd,&generation);if(e)break;
        unsigned slot;e=rb_connect(&s->broker,lease,&slot);if(e){rb_kernel_retire(&s->kernel,lease);continue;}
        s->clients[i]=(struct rb_client){.lease=lease,.fd=fd,.endpoint=generation,.slot=slot,.pid=rb_kernel_peer_pid(&s->kernel,lease)};
    }
    rb_background_step(&s->broker);   /* fx-w32fix round 4: System Recovery's registry copy */
    resume_parked(s);   /* fx-w32fix round 3 */
    int fds[RB_LINK_MAX+1];unsigned count=0;
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease){
        struct rb_client *c=s->clients+i;
        for(unsigned burst=0;burst<64&&c->lease;burst++){
            struct ciuki_message m={0};int r=acct_sys_channel_recv(c->fd,&m,0);if(r==-EAGAIN)break;
            if(r<=0){close_client(s,c);break;}
            if(c->parked){close_client(s,c);break;}   /* fx-w32fix round 3: nothing may come before its answer */
            if(m.fd_count){for(unsigned j=0;j<m.fd_count;j++)acct_sys_close(m.fds[j]);close_client(s,c);break;}
            if(frame(s,c,&m)){close_client(s,c);break;}
            /* fx-acc12: one whole request per link per step. A program the
             * reply wakes first (a foreground Win32 process outranks this
             * service) has its next request queued before this receive; the
             * burst then served it whole requests in a row while the other
             * links' 5 s client deadline ran out (acc-uninstall-win32: the
             * Control Panel's key check got 1062/-EPIPE behind Au_.exe).
             * The fragments of one request still drain in this loop. */
            if(!c->body)break;
        }
        if(c->lease)fds[count++]=c->fd;
    }
    /* fx-acceptwake: the listening descriptor joins the wait set while a link
     * slot is free, so a new connection ends the wait and the next pass (at
     * once, accept before serve) takes it; with every slot in use it stays
     * out and a pending link cannot spin the loop. Without one (LISTEN
     * refused), new links are taken by polling every RB_ACCEPT_RETRY_MS. */
    if(rb_server_slot_free(s)){
        int listener=rb_kernel_listen(&s->kernel);
        if(listener>=0)fds[count++]=listener;else if(idle_ms>RB_ACCEPT_RETRY_MS)idle_ms=RB_ACCEPT_RETRY_MS;
    }
    /* A request in this pass can start a backup, dirty a hive or leave a
     * partial stream. Its timer did not exist when main chose idle_ms.
     * Recheck immediately before sleeping; workers do not signal a channel.
     * Keep main's outer bound and failed-commit backoff. */
    unsigned current=rb_server_wait_ms(s,acct_sys_monotonic_ms(),s->commit_not_before);
    if(current<idle_ms)idle_ms=current;
    acct_sys_wait_readable(fds,count,idle_ms);
}
int rb_server_slot_free(const struct rb_server *s)
{
    int client=0,link=0;
    for(unsigned i=0;i<RB_LINK_MAX;i++){if(!s->clients[i].lease)client=1;if(!s->kernel.links[i].refs)link=1;}
    return client&&link;
}
/* fx-acceptwake: the lazy commits rb_tick performs (wr_tick: the window
 * directory, and the hives unless session_only, each 2000 ms after it became
 * dirty). Only these deadlines: wr_deadline also names w32srv's session-end
 * and power deadlines, which rb_tick never advances, so a past one would turn
 * the wait into a zero-time loop. */
static uint64_t commit_deadline(struct wr_server *w)
{
    uint64_t due=wr_directory_deadline(w);
    if(!w->session_only){uint64_t hives=wr_hive_deadline(w);if(hives<due)due=hives;}   /* fx-sshchk round 3: mounted user hives too */
    return due;
}
/* fx-acceptwake: the earliest own timer of the service, as a wait bound:
 * a stream's 5 s deadline (close_client in rb_server_step) and the lazy hive
 * and directory commits of rb_tick (commit_deadline). A commit deadline before
 * not_before (the retry time after a failed tick) waits for not_before.
 * RB_WAIT_FOREVER when nothing is due: only readiness wakes it. */
unsigned rb_server_wait_ms(const struct rb_server *s,uint64_t now,uint64_t not_before)
{
    uint64_t due=UINT64_MAX;
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease&&s->clients[i].deadline&&s->clients[i].deadline<due)due=s->clients[i].deadline;
    if(s->broker.win32&&!s->broker.faulted){
        uint64_t commit=commit_deadline(s->broker.win32);
        if(commit!=UINT64_MAX&&commit<not_before)commit=not_before;
        if(commit<due)due=commit;
    }
    if(rb_parked_waiting(&s->broker)&&now+RB_JOB_POLL_MS<due)due=now+RB_JOB_POLL_MS;   /* fx-w32fix round 3: a backup job */
    if(due==UINT64_MAX)return RB_WAIT_FOREVER;
    if(due<=now)return 0;
    return due-now>=RB_WAIT_FOREVER?RB_WAIT_FOREVER-1:(unsigned)(due-now);
}
void rb_server_destroy(struct rb_server *s){for(unsigned i=0;i<RB_LINK_MAX;i++)close_client(s,s->clients+i);rb_destroy(&s->broker);rb_kernel_shutdown(&s->kernel);}

#include "../boot_buffers_fixture.h"
/* Real call-101 endpoints and production REGISTRY server; only account and
 * disk metadata are hardware/storage boundary fakes. SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_DESKTOP_HOST_MAIN registry_unused_desktop_main
#include "../proc/desktop_test.c"
#include "../../../apps/registry/server.h"
#include "../../../apps/registry/checker.h"
#include "../../../apps/sysrecovery/recovery.h"
#define U_ARGS (CIUKI_IMAGE_BASE+PAGE_SIZE+0x100)
#define U_OUT (U_ARGS+0x100)
#define U_IN (U_ARGS+0x200)
#define U_MSG (U_ARGS+0x300)
static struct proc_thread *acting;
static struct process *current(void){desktop_select(acting);return acting->process;}
int acct_sys_security(struct ciuki_security_args *a,const void *in,uint32_t in_bytes,void *out,uint32_t out_bytes)
{
    struct process *p=current();struct ciuki_security_args copy=*a;
    if(in){CHECK(!ua_write(p->memory,U_IN,in,in_bytes));copy.spawn_address=U_IN;}
    if(out){copy.output_address=U_OUT;copy.output_bytes=out_bytes;}
    CHECK(!ua_write(p->memory,U_ARGS,&copy,64));struct trap_frame tf={.eax=101,.ebx=U_ARGS,.ecx=64};int e=proc_syscall(&tf);if(e)return e;
    CHECK(!ua_read(p->memory,&copy,U_ARGS,64));copy.spawn_address=a->spawn_address;copy.output_address=a->output_address;copy.output_bytes=a->output_bytes;*a=copy;
    if(out)CHECK(!ua_read(p->memory,out,U_OUT,out_bytes));return 0;
}
/* fx-acc12: a client woken by the server's reply that runs before the
 * server's next receive (test_fairness); NULL elsewhere. */
static void (*reply_sent)(int fd);
int acct_sys_channel_send(int fd,const struct ciuki_message *m){struct process *p=current();CHECK(!ua_write(p->memory,U_MSG,m,sizeof(*m)));
    int e=channel_send(p,fd,U_MSG,DONTWAIT);if(!e&&reply_sent)reply_sent(fd);return e;}
int acct_sys_channel_recv(int fd,struct ciuki_message *m,int wait){(void)wait;struct process *p=current();int r=channel_recv(p,fd,U_MSG,DONTWAIT);if(r==1)CHECK(!ua_read(p->memory,m,U_MSG,sizeof(*m)));return r;}
int acct_sys_close(int fd){return desktop_close(current(),fd);}
/* fx-acceptwake: a native poll() model for the service loop measurement
 * (see adapter_test.c): kernel readiness of the REGISTRY process's fds,
 * time passes only in waits, a scheduled client arrives inside one, and a
 * wait that finds the measured caller's reply ends the measurement. */
static int poll_model;
static uint64_t model_until,arrival_tick,reply_tick;
static void (*arrival)(void);
static unsigned model_wakes;
static struct proc_thread *model_server;
static int caller_waiting(void);
static int model_wait(const int *fds,unsigned n,unsigned ms)
{
    struct process *p=model_server->process;
    if(caller_waiting()){reply_tick=g_ticks;return 0;}
    uint64_t end=g_ticks+ms;if(end>model_until)end=model_until;
    for(;;){
        int ready=0;
        for(unsigned i=0;i<n;i++){
            struct desktop_description *d=desktop_fd(p,fds[i]);CHECK(d);
            int events=d->kind==DESKTOP_LISTEN?channel_listen_poll_events(p,d):channel_poll_events(d);
            ready+=(events&(POLLIN|POLLHUP))!=0;
        }
        if(ready){model_wakes++;return ready;}
        if(arrival&&arrival_tick<end){
            if(arrival_tick>g_ticks)g_ticks=arrival_tick;
            void (*f)(void)=arrival;arrival=0;struct proc_thread *saved=acting;f();acting=saved;current();continue;
        }
        if(end>g_ticks)g_ticks=end;
        if(g_ticks<model_until)model_wakes++;
        return 0;
    }
}
int acct_sys_wait_readable(const int *fds,unsigned n,unsigned ms){if(poll_model)return model_wait(fds,n,ms);(void)fds;g_ticks+=ms;return (int)n;}
uint64_t acct_sys_monotonic_ms(void){return g_ticks;}
uint32_t acct_sys_pid(void){return acting->process->pid;}
static struct proc_thread *thread_of(struct process *p){for(unsigned i=0;i<CIUKI_THREAD_MAX;i++){struct proc_thread *t=proc_thread_slot(i);if(t&&t->process==p)return t;}CHECK(false);return NULL;}
static struct proc_thread *registry_role_fixture(unsigned role,struct process **out)
{
    CHECK(!proc_prepare(proc_supervisor(),out));CHECK(!security_role_prepare(proc_supervisor(),*out,role,security_role_image(role)));
    struct ciuki_file f=fixture_file();struct proc_strings *s=proc_strings_new();CHECK(s&&!proc_strings_add(s,"role",5,false));
    CHECK(!prepare_image(*out,&f,s,0));proc_strings_free(s);proc_publish(*out,0);return thread_of(*out);
}
static unsigned account_lookups; /* fx-gamesquit round 2: ACCOUNTS op-1 lookups the adapter made */
static int account(void *p,uint32_t uid,struct rb_identity *out,int *enabled){(void)p;account_lookups++;*out=(struct rb_identity){.uid=uid,.machine_sid={1,2,3},.volume=31,.account_generation=1};*enabled=1;return 0;}
static struct ciuki_security_args cache_call(struct proc_thread *thread,unsigned op,int fd,unsigned flags,int error)
{
    acting=thread;
    struct ciuki_security_args a={.version=1,.size=64,.operation=op,.endpoint_fd=fd,.flags=flags};
    CHECK(acct_sys_security(&a,NULL,0,NULL,0)==error);return a;
}
static void test_registry_cache_stamp(struct proc_thread *registry,struct proc_thread *client,
                                      const struct ciuki_security_link *link)
{
    const unsigned query=CIUKI_SECURITY_REGISTRY_CACHE_QUERY,publish=CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH;
    CHECK(!cache_call(client,query,link->endpoint_fd,0,0).result);
    cache_call(client,publish,0,1,-EPERM);
    cache_call(registry,publish,0,2,-EINVAL);
    cache_call(client,query,-1,0,-EBADF);
    cache_call(registry,publish,0,1,0);cache_call(registry,publish,0,1,-EBUSY);
    cache_call(registry,publish,0,0,0);
    CHECK(!cache_call(client,query,link->endpoint_fd,0,0).result); /* ACCOUNT not ready */
    struct process *account_process;
    struct proc_thread *account_thread=registry_role_fixture(CIUKI_SECURITY_ROLE_ACCOUNT,&account_process);
    cache_call(account_thread,publish,0,1,0);cache_call(account_thread,publish,0,0,0);
    struct ciuki_security_args a=cache_call(client,query,link->endpoint_fd,0,0);
    uint32_t before=a.result;CHECK(before&&a.state==link->endpoint_generation);
    cache_call(account_thread,publish,0,1,0);
    CHECK(!cache_call(client,query,link->endpoint_fd,0,0).result);
    cache_call(account_thread,publish,0,0,0);
    CHECK(cache_call(client,query,link->endpoint_fd,0,0).result>before);
    /* Account death makes cached authorization unusable even if REGISTRY's
     * client channel remains live. Stop also clears an abandoned writer. */
    cache_call(account_thread,publish,0,1,0);
    uint32_t account_pid=account_process->pid;
    g_current=&controller;stop_collect(account_process);CHECK(!proc_find(account_pid));
    CHECK(!cache_call(client,query,link->endpoint_fd,0,0).result);
    account_thread=registry_role_fixture(CIUKI_SECURITY_ROLE_ACCOUNT,&account_process);
    cache_call(account_thread,publish,0,1,0);cache_call(account_thread,publish,0,0,0);
    CHECK(cache_call(client,query,link->endpoint_fd,0,0).result>before);
    /* Exhaustion disables caching permanently, without a wrap or panic. */
    registry_cache_epoch=UINT32_MAX;
    cache_call(account_thread,publish,0,1,0);cache_call(account_thread,publish,0,0,0);
    CHECK(!cache_call(client,query,link->endpoint_fd,0,0).result);
    account_pid=account_process->pid;
    g_current=&controller;stop_collect(account_process);CHECK(!proc_find(account_pid));
    acting=client;
    puts("PASS fx-hlmode kernel cache stamp: live endpoint generation, sealed publishers, pending writes, account restart and wrap fence");
}
static int read_root(void *p,unsigned root,char **out,size_t *n){(void)p;CHECK(root==1);static const char text[]="; ciuki-registry generation=1\n[System]\n";*n=sizeof(text)-1;*out=malloc(*n);CHECK(*out);memcpy(*out,text,*n);return 0;}
static int write_root(void *p,unsigned root,const char *v,size_t n,uint64_t g){(void)p;(void)root;(void)v;(void)n;(void)g;CHECK(false);return -EIO;}
struct rt;struct rt *reg_hardware(uint64_t previous){(void)previous;return NULL;}
/* The checker engine/files have a separate production test. Here the real
 * kernel lease and server must still dispatch after a DOS-window child has
 * opened its resources and exited. */
static unsigned checker_calls;
int rb_checker_exchange(struct rb_checker *k,const struct rb_identity *c,unsigned op,const uint8_t *in,size_t n,
                        uint8_t *out,size_t cap,size_t *used)
{
    CHECK(k && !c->uid && c->process_generation && n==32+(op==RB_CHECKER_BACKUP ? RC_COMMENT : 0) && rb_get32(in)==1 && cap>=32);
    CHECK(op==RB_CHECKER_DAILY || op==RB_CHECKER_BACKUP);checker_calls++;
    memset(out,0,32);rb_put32(out,1);*used=32;return 0;
}
/* fx-w32fix round 3 (lead decision 2): the backup job's seam (checker.h).
 * This server has no Win32 hive, so no image is passed. fake_hold keeps the
 * job running; otherwise it is finished as soon as it starts, and its
 * request is still answered by the next pass (resume_parked). */
static int fake_job,fake_hold;static unsigned fake_finishes,fake_dropped;
int rb_checker_begin(struct rb_checker *k,const struct rb_identity *c,unsigned op,const uint8_t *in,size_t n,
                     int hive_given,uint8_t *hive,size_t hive_bytes,unsigned hive_slot)
{
    (void)hive_bytes;(void)hive_slot;free(hive);
    CHECK(k && !c->uid && c->process_generation && n==32+(op==RB_CHECKER_BACKUP ? RC_COMMENT : 0) && rb_get32(in)==1);
    CHECK((op==RB_CHECKER_DAILY || op==RB_CHECKER_BACKUP) && !hive_given && !fake_job);
    checker_calls++;fake_job=fake_hold?1:2;return -EINPROGRESS;
}
int rb_checker_job(const struct rb_checker *k){(void)k;return fake_job;}
int rb_checker_finish(struct rb_checker *k,uint8_t *out,size_t cap,size_t *used)
{
    (void)k;CHECK(fake_job==2);fake_job=0;fake_finishes++;if(used)*used=0;
    if(!out){fake_dropped++;return 0;}
    CHECK(cap>=32);memset(out,0,32);rb_put32(out,1);*used=32;return 0;
}
static void checker_send(struct proc_thread *client,const struct ciuki_security_link *link,unsigned op,uint64_t id)
{
    uint32_t bytes=32+(op==RB_CHECKER_BACKUP ? RC_COMMENT : 0);
    struct proc_thread *was=acting;acting=client;struct ciuki_message m={.length=64+bytes};uint8_t *h=m.data;
    rb_put32(h,0x31435343);rb_put32(h+4,1);rb_put32(h+8,64);rb_put32(h+12,4);rb_put32(h+16,op);rb_put32(h+20,1);
    rb_put64(h+24,id);rb_put32(h+32,link->endpoint_generation);rb_put32(h+36,bytes);rb_put32(h+52,bytes);rb_put32(h+64,1);
    CHECK(!acct_sys_channel_send(link->endpoint_fd,&m));acting=was;
}
static void checker_request(struct rb_server *s,struct proc_thread *server,struct proc_thread *client,
                             const struct ciuki_security_link *link,unsigned op,uint64_t id)
{
    checker_send(client,link,op,id);acting=server;rb_server_step(s,0);acting=client;
    struct ciuki_message m;CHECK(acct_sys_channel_recv(link->endpoint_fd,&m,0)==-EAGAIN);   /* parked: answered by the next pass */
    acting=server;rb_server_step(s,0);acting=client;
    CHECK(acct_sys_channel_recv(link->endpoint_fd,&m,0)==1);
    CHECK(m.length==96 && !rb_get32(m.data+48) && rb_get32(m.data+64)==1 && rb_get32(m.data+16)==op && rb_get64(m.data+24)==id);
}
/* fx-acc12 A: a link whose program sends its next request as soon as the
 * reply wakes it (a foreground Win32 uninstaller outranks the service) must
 * not keep the server for a burst of whole requests: the other links' 5 s
 * client deadline (libreg transport) expired behind it, and Add/Remove
 * Programs ended a removal with -EPIPE. One complete request per link per
 * step; the fragments of one request still drain together. */
static void fairness_read(struct proc_thread *t,const struct ciuki_security_link *l,uint64_t id)
{
    struct proc_thread *was=acting;acting=t;struct ciuki_message m={.length=96};uint8_t *h=m.data;
    rb_put32(h,0x31435343);rb_put32(h+4,1);rb_put32(h+8,64);rb_put32(h+12,4);rb_put32(h+16,RB_NATIVE_READ);rb_put32(h+20,1);
    rb_put64(h+24,id);rb_put32(h+32,l->endpoint_generation);rb_put32(h+36,32);rb_put32(h+52,32);
    rb_put32(h+64,1);rb_put32(h+68,1);CHECK(!acct_sys_channel_send(l->endpoint_fd,&m));acting=was;
}
static unsigned fairness_replies(struct proc_thread *t,const struct ciuki_security_link *l)
{
    struct proc_thread *was=acting;acting=t;unsigned n=0;struct ciuki_message m;
    while(acct_sys_channel_recv(l->endpoint_fd,&m,0)==1){CHECK(rb_get32(m.data+20)==2&&!rb_get32(m.data+48));n++;}
    acting=was;return n;
}
/* The busy program: takes each reply at once and sends its next request
 * before the server reads again, as many times as the test allows. */
struct busy_link {struct proc_thread *server,*client;struct ciuki_security_link link;int server_fd;unsigned replies,left;uint64_t id;};
static struct busy_link busy;
static void busy_reply(int fd)
{
    if(acting!=busy.server||fd!=busy.server_fd)return;
    void (*hook)(int)=reply_sent;reply_sent=NULL;
    busy.replies+=fairness_replies(busy.client,&busy.link);
    if(busy.left){busy.left--;fairness_read(busy.client,&busy.link,++busy.id);}
    reply_sent=hook;
}
static void test_fairness(struct rb_server *s,struct proc_thread *server)
{
    struct process *users[2];struct proc_thread *threads[2];struct ciuki_security_link links[2];
    for(unsigned w=0;w<2;w++){
        threads[w]=make_process(proc_supervisor(),&users[w]);acting=threads[w];
        struct ciuki_security_link in={.version=1,.size=64,.service=4};
        struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT};
        CHECK(!acct_sys_security(&a,&in,64,&links[w],64));
    }
    acting=server;rb_server_step(s,0);
    busy=(struct busy_link){.server=server,.client=threads[0],.link=links[0],.server_fd=-1,.left=8,.id=1};
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease&&s->clients[i].endpoint==links[0].endpoint_generation)busy.server_fd=s->clients[i].fd;
    CHECK(busy.server_fd>=0);
    fairness_read(threads[0],&links[0],1);fairness_read(threads[1],&links[1],1);
    reply_sent=busy_reply;
    acting=server;rb_server_step(s,0);
    unsigned other=fairness_replies(threads[1],&links[1]);
    if(busy.replies!=1||other!=1)printf("fx-acc12 fairness: first step served busy=%u other=%u\n",busy.replies,other);
    CHECK(busy.replies==1&&other==1);
    /* Each later step serves the busy link's next request, once. */
    for(unsigned step=2;step<=4;step++){acting=server;rb_server_step(s,0);CHECK(busy.replies==step);}
    /* fx-gamesquit: each link counts its served requests and names its
     * process for the link-cost record. */
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease){
        const struct rb_client *c=s->clients+i;
        if(c->endpoint==links[0].endpoint_generation)CHECK(c->requests==busy.replies&&c->pid==users[0]->pid);
        if(c->endpoint==links[1].endpoint_generation)CHECK(c->requests==1&&c->pid==users[1]->pid);
    }
    reply_sent=NULL;
    for(unsigned w=0;w<2;w++){acting=threads[w];CHECK(!acct_sys_close(links[w].endpoint_fd));}
    acting=server;rb_server_step(s,0);
    for(unsigned w=0;w<2;w++){g_current=&controller;stop_collect(users[w]);}
    puts("fx-acc12 registry fairness: one whole request per link per step, a busy link never holds the others PASS");
}
/* fx-w32fix round 3 (lead decision 2): while a backup job runs, its request
 * waits parked and every other link is served; the finished job is answered
 * at the next pass (the wait polls at RB_JOB_POLL_MS meanwhile); a requester
 * that leaves only drops the reply. */
static struct rb_client *client_of(struct rb_server *s,const struct ciuki_security_link *l)
{ for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease&&s->clients[i].endpoint==l->endpoint_generation)return s->clients+i; return NULL; }
static void test_parked_reply(struct rb_server *s,struct proc_thread *server)
{
    struct process *users[2];struct proc_thread *threads[2];struct ciuki_security_link links[2];
    for(unsigned w=0;w<2;w++){
        threads[w]=make_process(proc_supervisor(),&users[w]);acting=threads[w];
        struct ciuki_security_link in={.version=1,.size=64,.service=4};
        struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT};
        CHECK(!acct_sys_security(&a,&in,64,&links[w],64));
    }
    acting=server;rb_server_step(s,0);
    struct rb_client *a=client_of(s,&links[0]),*b=client_of(s,&links[1]);CHECK(a&&b);
    fake_hold=1;unsigned finishes=fake_finishes,dropped=fake_dropped;
    checker_send(threads[0],&links[0],RB_CHECKER_BACKUP,7);acting=server;rb_server_step(s,0);
    CHECK(a->parked&&!a->body&&!a->deadline&&fake_job==1&&fairness_replies(threads[0],&links[0])==0);
    CHECK(rb_server_wait_ms(s,acct_sys_monotonic_ms(),0)<=RB_JOB_POLL_MS);
    /* The other link is served while the job runs, pass after pass. */
    for(uint64_t id=1;id<=3;id++){
        fairness_read(threads[1],&links[1],id);acting=server;rb_server_step(s,0);
        CHECK(fairness_replies(threads[1],&links[1])==1&&a->parked);
    }
    struct ciuki_message m;acting=threads[0];CHECK(acct_sys_channel_recv(links[0].endpoint_fd,&m,0)==-EAGAIN);
    fake_job=2;acting=server;rb_server_step(s,0);acting=threads[0];
    CHECK(acct_sys_channel_recv(links[0].endpoint_fd,&m,0)==1&&m.length==96&&rb_get32(m.data+16)==RB_CHECKER_BACKUP&&
          rb_get64(m.data+24)==7&&!rb_get32(m.data+48)&&rb_get32(m.data+64)==1);
    CHECK(!a->parked&&a->requests==1&&fake_finishes==finishes+1&&!fake_job);
    CHECK(rb_server_wait_ms(s,acct_sys_monotonic_ms(),0)==RB_WAIT_FOREVER);
    /* A parked client cannot send another request before its answer: the
     * kernel channel refuses it (the server would close such a link). */
    checker_send(threads[1],&links[1],RB_CHECKER_DAILY,9);acting=server;rb_server_step(s,0);CHECK(b->parked);
    {acting=threads[1];struct ciuki_message x={.length=96};uint8_t *h=x.data;
     rb_put32(h,0x31435343);rb_put32(h+4,1);rb_put32(h+8,64);rb_put32(h+12,4);rb_put32(h+16,RB_NATIVE_READ);rb_put32(h+20,1);
     rb_put64(h+24,10);rb_put32(h+32,links[1].endpoint_generation);rb_put32(h+36,32);rb_put32(h+52,32);rb_put32(h+64,1);rb_put32(h+68,1);
     int sent=acct_sys_channel_send(links[1].endpoint_fd,&x);printf("fx-w32fix round 3 REGISTRY: a second request on a parked link: send=%d\n",sent);
     CHECK(sent<0);acting=server;rb_server_step(s,0);CHECK(client_of(s,&links[1])==b&&b->parked);}
    acting=threads[1];CHECK(!acct_sys_close(links[1].endpoint_fd));acting=server;rb_server_step(s,0);
    CHECK(!client_of(s,&links[1])&&!s->broker.job_link&&fake_job==1);
    fake_job=2;acting=server;rb_server_step(s,0);CHECK(fake_dropped==dropped+1&&!fake_job);
    /* A requester that leaves: the job goes on, its reply is dropped. */
    checker_send(threads[0],&links[0],RB_CHECKER_DAILY,8);acting=server;rb_server_step(s,0);CHECK(a->parked);
    acting=threads[0];CHECK(!acct_sys_close(links[0].endpoint_fd));acting=server;rb_server_step(s,0);
    CHECK(!client_of(s,&links[0])&&fake_job==1);
    fake_job=2;acting=server;rb_server_step(s,0);CHECK(fake_dropped==dropped+2&&!fake_job&&fake_finishes==finishes+3);
    fake_hold=0;
    for(unsigned w=0;w<2;w++){g_current=&controller;stop_collect(users[w]);}
    puts("fx-w32fix round 3 REGISTRY parked backup: other links served while the job runs, its request answered at the next pass, 50 ms poll bound, a leaving requester drops only the reply PASS");
}
/* fx-xf5 round 3: call 101 CIUKI_SECURITY_SERVICE_FILE (operation 22)
 * through the real dispatcher (security.c service_file_call), the link's
 * slots (channel.c) and the production REGISTRY kernel adapter's TAKE
 * (kernel_adapter.c take_file, the broker's authority.take_file). The
 * client's descriptors are counted harness file objects; the production
 * source check (fdtable.c file_handover_object) runs on real FAT files in
 * tests/host/proc/files_test.c (test_handover_source). */
struct handed_file { struct proc_object object; unsigned refs; uint32_t access; int regular; };
static struct handed_file handed_files[3];
static void handed_retain(struct proc_object *o){((struct handed_file *)(void *)o)->refs++;}
static void handed_release(struct proc_object *o){struct handed_file *f=(struct handed_file *)(void *)o;CHECK(f->refs);f->refs--;}
int file_handover_object(struct process *p,uint32_t file,bool win32,struct proc_object **out,uint32_t *access)
{
    if(win32||file>=CIUKI_OPEN_MAX||!p->fds[file].object)return -EBADF;   /* no Win32 personality here */
    for(unsigned i=0;i<3;i++)if(p->fds[file].object==&handed_files[i].object){
        if(!handed_files[i].regular)return -EINVAL;
        handed_retain(&handed_files[i].object);*out=&handed_files[i].object;*access=handed_files[i].access;return 0;
    }
    return -EBADF;
}
#define FILE_RECORD(act,fl,ep,sl,fi) ((struct ciuki_security_file){.version=CIUKI_SECURITY_FILE_VERSION,.size=32,.action=(act),\
    .flags=(fl),.endpoint_fd=(ep),.slot=(sl),.file=(fi)})
static void file_call(struct proc_thread *t,struct ciuki_security_file r,int error,struct ciuki_security_file *out)
{
    acting=t;struct ciuki_security_file o={0};struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_FILE};
    int e=acct_sys_security(&a,&r,sizeof(r),&o,sizeof(o));
    if(e!=error)printf("CIUKI_SECURITY_SERVICE_FILE action=%u slot=%u file=%u: %d, want %d\n",r.action,r.slot,r.file,e,error);
    CHECK(e==error);if(out)*out=o;
    if(!e&&r.action==CIUKI_SECURITY_FILE_TAKE)CHECK(a.result==o.file);
}
static void test_service_file(struct rb_server *s,struct proc_thread *server)
{
    struct process *user,*other;struct proc_thread *t=make_process(proc_supervisor(),&user);
    struct proc_thread *o=make_process(proc_supervisor(),&other);acting=t;
    struct ciuki_security_link link,in={.version=1,.size=64,.service=4};
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT};
    CHECK(!acct_sys_security(&a,&in,64,&link,64));
    acting=server;rb_server_step(s,0);
    uintptr_t lease=0;int server_fd=-1;
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease&&s->clients[i].endpoint==link.endpoint_generation){lease=s->clients[i].lease;server_fd=s->clients[i].fd;}
    CHECK(lease&&server_fd>=0&&s->broker.authority.take_file);
    int fds[3];
    for(unsigned i=0;i<3;i++){
        handed_files[i]=(struct handed_file){{handed_retain,handed_release,true},1,i==1?O_RDONLY:O_RDWR,i!=2};
        fds[i]=desktop_fd_slot(user,0);CHECK(fds[i]>=0);user->fds[fds[i]]=(struct proc_fd){&handed_files[i].object,0};
    }
    struct ciuki_security_file r;const unsigned GIVE=CIUKI_SECURITY_FILE_GIVE,TAKE=CIUKI_SECURITY_FILE_TAKE;
    /* the client end hands its files: the link holds a reference each */
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,0,(uint32_t)fds[0]),0,&r);CHECK(r.file==(uint32_t)fds[0]&&!r.access);
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,1,(uint32_t)fds[1]),0,NULL);
    CHECK(handed_files[0].refs==2&&handed_files[1].refs==2);
    /* refused: the record, the source, the caller, the link */
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,0,(uint32_t)fds[2]),-EINVAL,NULL);   /* not a regular file */
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,0,77),-EBADF,NULL);                  /* no such descriptor */
    file_call(t,FILE_RECORD(GIVE,CIUKI_SECURITY_FILE_WIN32,link.endpoint_fd,0,(uint32_t)fds[0]),-EBADF,NULL);
    file_call(t,FILE_RECORD(GIVE,2,link.endpoint_fd,0,(uint32_t)fds[0]),-EINVAL,NULL);
    file_call(t,FILE_RECORD(GIVE,CIUKI_SECURITY_FILE_WIN32,link.endpoint_fd,0,CIUKI_SECURITY_FILE_NONE),-EINVAL,NULL);
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,CIUKI_SECURITY_FILE_SLOTS,(uint32_t)fds[0]),-EINVAL,NULL);
    file_call(t,FILE_RECORD(3,0,link.endpoint_fd,0,0),-EINVAL,NULL);
    file_call(t,FILE_RECORD(TAKE,0,link.endpoint_fd,0,1),-EINVAL,NULL);
    {struct ciuki_security_file bad=FILE_RECORD(GIVE,0,link.endpoint_fd,0,(uint32_t)fds[0]);bad.version=2;file_call(t,bad,-EOPNOTSUPP,NULL);
     bad.version=1;bad.size=28;file_call(t,bad,-EINVAL,NULL);bad.size=32;bad.access=2;file_call(t,bad,-EINVAL,NULL);}
    file_call(t,FILE_RECORD(GIVE,0,-1,0,(uint32_t)fds[0]),-EBADF,NULL);
    file_call(t,FILE_RECORD(GIVE,0,fds[0],0,(uint32_t)fds[0]),-EBADF,NULL);              /* not a channel */
    file_call(t,FILE_RECORD(TAKE,0,link.endpoint_fd,0,0),-EACCES,NULL);                   /* the client end cannot take */
    file_call(server,FILE_RECORD(GIVE,0,server_fd,0,CIUKI_SECURITY_FILE_NONE),-EACCES,NULL);   /* nor the server end give */
    {   /* an ordinary channel carries no file */
        acting=t;int32_t pair[2];CHECK(!channel_pair(user,pair));
        file_call(t,FILE_RECORD(GIVE,0,pair[0],0,(uint32_t)fds[0]),-EACCES,NULL);
        acting=t;CHECK(!acct_sys_close(pair[0])&&!acct_sys_close(pair[1]));
    }
    file_call(o,FILE_RECORD(GIVE,0,link.endpoint_fd,0,(uint32_t)fds[0]),-EBADF,NULL);     /* another process holds no such end */
    {   /* argument record: only the two record addresses */
        acting=t;struct ciuki_security_file rr=FILE_RECORD(GIVE,0,link.endpoint_fd,0,(uint32_t)fds[0]),oo;
        struct ciuki_security_args b={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_FILE,.flags=1};
        CHECK(acct_sys_security(&b,&rr,32,&oo,32)==-EINVAL);
        memset(&b,0,sizeof(b));b.version=1;b.size=64;b.operation=CIUKI_SECURITY_SERVICE_FILE;
        CHECK(acct_sys_security(&b,&rr,32,&oo,16)==-EINVAL);
        CHECK(acct_sys_security(&b,NULL,0,&oo,32)==-EINVAL);
    }
    CHECK(handed_files[0].refs==2&&handed_files[1].refs==2&&handed_files[2].refs==1);   /* no refusal kept a reference */
    /* the server takes them through the production adapter: same objects,
     * close-on-exec, their access modes; a slot is taken once */
    acting=server;uint32_t access=9;
    int f0=s->broker.authority.take_file(&s->kernel,lease,0,&access);
    CHECK(f0>=0&&access==O_RDWR&&server->process->fds[f0].object==&handed_files[0].object&&(server->process->fds[f0].flags&FD_CLOEXEC));
    CHECK(handed_files[0].refs==2&&s->broker.authority.take_file(&s->kernel,lease,0,&access)==-ENOENT);
    int f1=s->broker.authority.take_file(&s->kernel,lease,1,&access);
    CHECK(f1>=0&&access==O_RDONLY&&server->process->fds[f1].object==&handed_files[1].object);
    CHECK(!acct_sys_close(f0)&&!acct_sys_close(f1)&&handed_files[0].refs==1&&handed_files[1].refs==1);
    /* a slot's earlier file is released when it is replaced or emptied */
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,0,(uint32_t)fds[1]),0,NULL);
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,0,(uint32_t)fds[0]),0,NULL);
    CHECK(handed_files[0].refs==2&&handed_files[1].refs==1);
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,0,CIUKI_SECURITY_FILE_NONE),0,NULL);
    CHECK(handed_files[0].refs==1);
    acting=server;CHECK(s->broker.authority.take_file(&s->kernel,lease,0,&access)==-ENOENT);
    /* no free descriptor: EMFILE, and the file stays in its slot */
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,0,(uint32_t)fds[0]),0,NULL);
    acting=server;unsigned filled=0;static struct handed_file filler;filler=(struct handed_file){{handed_retain,handed_release,true},0,0,0};
    for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)if(!server->process->fds[i].object){server->process->fds[i]=(struct proc_fd){&filler.object,0};filler.refs++;filled++;}
    CHECK(s->broker.authority.take_file(&s->kernel,lease,0,&access)==-EMFILE&&handed_files[0].refs==2);
    for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)if(server->process->fds[i].object==&filler.object){server->process->fds[i]=(struct proc_fd){0};filler.refs--;}
    CHECK(filled&&!filler.refs);
    /* pending files are released when the link closes */
    file_call(t,FILE_RECORD(GIVE,0,link.endpoint_fd,1,(uint32_t)fds[1]),0,NULL);
    CHECK(handed_files[0].refs==2&&handed_files[1].refs==2);
    acting=t;CHECK(!acct_sys_close(link.endpoint_fd));
    CHECK(handed_files[0].refs==1&&handed_files[1].refs==1);
    acting=server;rb_server_step(s,0);
    for(unsigned i=0;i<3;i++){user->fds[fds[i]]=(struct proc_fd){0};handed_files[i].refs--;CHECK(!handed_files[i].refs);}
    g_current=&controller;stop_collect(user);stop_collect(other);
    puts("fx-xf5 CIUKI_SECURITY_SERVICE_FILE: the client end hands its own regular files to two slots, the server end takes them "
         "through the production adapter (same object, close-on-exec, access mode), replaced/emptied/closed links release them, "
         "EMFILE keeps them, every other caller, link, record and source refused without a reference PASS");
}
/* fx-gamesquit round 2 (lead decision 2): one link's registry requests
 * through the production server, kernel adapter and kernel QUERY_PEER,
 * counted as the link-cost record counts them (peer_checks) plus the
 * adapter's account lookups: the per-call identity check (authority.live
 * absent, the old broker) against the link token. */
struct token_cost { unsigned requests,lookups; uint64_t peer_checks; };
static struct token_cost token_replay(struct rb_server *s,struct proc_thread *server,int keep_token)
{
    struct process *user;struct proc_thread *t=make_process(proc_supervisor(),&user);acting=t;
    struct ciuki_security_link link;struct ciuki_security_link in={.version=1,.size=64,.service=4};
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT};
    CHECK(!acct_sys_security(&a,&in,64,&link,64));
    int (*live)(void *,uintptr_t)=s->broker.authority.live;if(!keep_token)s->broker.authority.live=NULL;
    unsigned lookups=account_lookups;
    acting=server;rb_server_step(s,0);
    struct token_cost c={0};
    for(uint64_t id=1;id<=200;id++){
        fairness_read(t,&link,id);acting=server;rb_server_step(s,0);CHECK(fairness_replies(t,&link)==1);c.requests++;
    }
    for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease&&s->clients[i].endpoint==link.endpoint_generation){
        CHECK(s->clients[i].requests==c.requests);c.peer_checks=s->clients[i].peer_checks;
    }
    c.lookups=account_lookups-lookups;
    acting=t;CHECK(!acct_sys_close(link.endpoint_fd));acting=server;rb_server_step(s,0);
    s->broker.authority.live=live;g_current=&controller;stop_collect(user);
    return c;
}
static void test_token(struct rb_server *s,struct proc_thread *server)
{
    CHECK(s->broker.authority.live);   /* the production adapter provides it */
    struct token_cost before=token_replay(s,server,0),after=token_replay(s,server,1);
    printf("COST fx-gamesquit REGISTRY link (production server/adapter, kernel QUERY_PEER): %u requests; per-call check: "
           "account lookups=%u peer_checks=%llu -> link token: account lookups=%u (the opening check) peer_checks=%llu\n",
           before.requests,before.lookups,(unsigned long long)before.peer_checks,after.lookups,(unsigned long long)after.peer_checks);
    /* Per request: before, inspect's QUERY_PEER pair and one lookup, plus the
     * reply's lease check (server.c answer); after, the live check and the
     * reply's lease check. */
    CHECK(before.lookups==before.requests+1&&before.peer_checks==3*before.requests);
    CHECK(after.lookups==1&&after.peer_checks==2*after.requests);
    puts("fx-gamesquit REGISTRY token: one account lookup per link (was one per request), two QUERY_PEER per request (was three) PASS");
}
/* fx-gamesquit round 3 (lead decision 2): a client that dies during its
 * request never stops the REGISTRY service. Production server, kernel
 * adapter, kernel QUERY_PEER and w32srv registry; the client process is
 * killed (stop_collect) at two points inside its admitted request: at the
 * mutation's cache barrier (before the operation runs) and at the first
 * hive write of its W32R_FLUSH. The operation completes, the service is not
 * faulted, the dead link alone is retired (its handles closed, the hives
 * committed), and a new client reads what the dead ones wrote. Before the
 * fix the post-dispatch liveness check faulted the broker (main.c then tore
 * the service down; the dirty hives were never committed) and the per-I/O
 * check refused the flush half-way. */
static struct {char path[160];uint8_t *bytes;size_t size;} dead_files[8];
static unsigned dead_writes;static int kill_armed;static struct process *kill_victim;
static unsigned dead_file(const char *name,int create)
{
    for(unsigned i=0;i<8;i++)if(!strcmp(dead_files[i].path,name))return i;
    if(create)for(unsigned i=0;i<8;i++)if(!dead_files[i].path[0]){CHECK(strlen(name)<160);strcpy(dead_files[i].path,name);return i;}
    return 8;
}
static void kill_client(void)
{
    struct proc_thread *was=acting;uint32_t pid=kill_victim->pid;
    g_current=&controller;stop_collect(kill_victim);CHECK(!proc_find(pid));kill_victim=NULL;acting=was;current();
}
int rb_cache_barrier(int begin){if(begin&&kill_armed==1){kill_armed=0;kill_client();}return 0;}
static int dead_read(void *p,const char *name,uint8_t **out,size_t *n){(void)p;unsigned i=dead_file(name,0);if(i==8)return 0;
    *n=dead_files[i].size;*out=malloc(*n?*n:1);CHECK(*out);memcpy(*out,dead_files[i].bytes,*n);return 1;}
static int dead_write(void *p,const char *name,const void *v,size_t n)
{
    (void)p;if(kill_armed==2){kill_armed=0;kill_client();}
    unsigned i=dead_file(name,1);CHECK(i<8);uint8_t *copy=malloc(n?n:1);CHECK(copy);memcpy(copy,v,n);
    free(dead_files[i].bytes);dead_files[i].bytes=copy;dead_files[i].size=n;dead_writes++;return 0;
}
/* fx-w32fix round 2: an existing hive slot is rewritten in place from offset
 * 0 (it may grow); a missing file cannot be patched. */
static int dead_patch(void *p,const char *name,size_t at,const void *v,size_t n){(void)p;unsigned i=dead_file(name,0);
    if(i==8)return -1;
    CHECK(at<=dead_files[i].size);
    if(n>dead_files[i].size-at){CHECK(!at);uint8_t *grown=realloc(dead_files[i].bytes,n);CHECK(grown);dead_files[i].bytes=grown;dead_files[i].size=n;}
    if(!at)dead_writes++;
    memcpy(dead_files[i].bytes+at,v,n);return 0;}
static int dead_sync(void *p,const char *name){(void)p;(void)name;return 0;}
static void dead_log(void *p,const char *line){(void)p;(void)line;}
static int dead_has(const char *text)
{
    size_t n=strlen(text);
    for(unsigned f=0;f<8;f++)for(size_t i=0;i+n<=dead_files[f].size;i++)if(!memcmp(dead_files[f].bytes+i,text,n))return 1;
    return 0;
}
static uint64_t dead_id;
/* One RB_WIN32 request (fragments of 192 bytes) from t on l. */
static void dead_send(struct proc_thread *t,const struct ciuki_security_link *l,uint32_t op,uint32_t key,const char *path,uint32_t access)
{
    uint8_t body[256]={0};size_t p=strlen(path)+1,n=sizeof(struct w32r_request)+p+1;CHECK(n<=sizeof(body));
    struct w32r_request q={.version=1,.op=op,.key=key,.access=access,.path_bytes=(uint32_t)p,.name_bytes=1};
    memcpy(body,&q,sizeof(q));memcpy(body+sizeof(q),path,p);
    struct proc_thread *was=acting;acting=t;dead_id++;
    for(size_t at=0;at<n;){
        size_t take=n-at;if(take>192)take=192;
        struct ciuki_message m={.length=(uint32_t)(64+take)};uint8_t *h=m.data;
        rb_put32(h,0x31435343);rb_put32(h+4,1);rb_put32(h+8,64);rb_put32(h+12,4);rb_put32(h+16,RB_WIN32);rb_put32(h+20,1);
        rb_put64(h+24,dead_id);rb_put32(h+32,l->endpoint_generation);rb_put32(h+36,(uint32_t)take);
        rb_put32(h+52,(uint32_t)n);rb_put32(h+56,(uint32_t)at);memcpy(h+64,body+at,take);
        CHECK(!acct_sys_channel_send(l->endpoint_fd,&m));at+=take;
    }
    acting=was;
}
/* The reply's w32r_reply (status 0 expected). */
static struct w32r_reply dead_reply(struct proc_thread *t,const struct ciuki_security_link *l)
{
    struct proc_thread *was=acting;acting=t;struct ciuki_message m;
    CHECK(acct_sys_channel_recv(l->endpoint_fd,&m,0)==1);acting=was;
    CHECK(rb_get32(m.data+20)==2&&!rb_get32(m.data+48)&&rb_get32(m.data+36)>=sizeof(struct w32r_reply));
    struct w32r_reply r;memcpy(&r,m.data+64,sizeof(r));return r;
}
static struct proc_thread *dead_connect(struct rb_server *s,struct proc_thread *server,struct process **p,struct ciuki_security_link *l)
{
    struct proc_thread *t=make_process(proc_supervisor(),p);acting=t;
    struct ciuki_security_link in={.version=1,.size=64,.service=4};
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT};
    CHECK(!acct_sys_security(&a,&in,64,l,64));acting=server;rb_server_step(s,0);
    unsigned found=0;for(unsigned i=0;i<RB_LINK_MAX;i++)found+=s->clients[i].lease&&s->clients[i].endpoint==l->endpoint_generation;
    CHECK(found==1);return t;
}
static unsigned live_links(const struct rb_server *s)
{
    unsigned n=0;for(unsigned i=0;i<RB_LINK_MAX;i++)n+=s->clients[i].lease!=0||s->broker.links[i].retained!=0||s->kernel.links[i].refs!=0;
    return n;
}
static void test_dead_client(struct rb_server *s,struct proc_thread *server)
{
    CHECK(!live_links(s));
    acting=server;struct rb_authority a=s->broker.authority;struct rb_storage st=s->broker.storage;struct rb_checker *checker=s->broker.checker;
    struct wr_server *w=calloc(1,sizeof(*w));CHECK(w);
    struct wr_io io={NULL,dead_read,dead_write,dead_patch,dead_sync,dead_log};CHECK(wr_init_secure(w,&io,0));
    rb_destroy(&s->broker);CHECK(!rb_init(&s->broker,&a,&st,w));s->broker.checker=checker;
    /* 1: killed after its CREATE was admitted, at its publication (fx-hlperf:
     * a create that adds a key is published after it ran, before its reply). */
    struct process *victim;struct ciuki_security_link vl;struct proc_thread *vt=dead_connect(s,server,&victim,&vl);
    dead_send(vt,&vl,W32R_CREATE,W32R_HKLM,"Software\\DeadClient",0xf003f);
    kill_victim=victim;kill_armed=1;unsigned writes=dead_writes;
    acting=server;rb_server_step(s,0);
    CHECK(!kill_armed&&!kill_victim&&!s->broker.faulted);
    CHECK(wr_walk(w,0,"Software\\DeadClient"));               /* the operation ran */
    /* fx-w32fix round 2 (lead decision 2): the dead link's exit commits
     * nothing; the lazy flush commits the change 2000 ms after it was made */
    CHECK(w->hive[0].dirty&&dead_writes==writes);
    CHECK(!rb_tick(&s->broker,w->hive[0].dirty_since+2000));
    CHECK(!w->hive[0].dirty&&dead_writes>writes&&dead_has("DeadClient"));
    acting=server;rb_server_step(s,0);CHECK(!live_links(s));
    /* 2: killed at the first hive write of its W32R_FLUSH (inside the
     * operation): the commit completes. */
    vt=dead_connect(s,server,&victim,&vl);
    dead_send(vt,&vl,W32R_CREATE,W32R_HKLM,"Software\\DeadFlush\\Key",0xf003f);acting=server;rb_server_step(s,0);
    struct w32r_reply r=dead_reply(vt,&vl);CHECK(!r.error&&w->hive[0].dirty&&!dead_has("DeadFlush"));
    dead_send(vt,&vl,W32R_FLUSH,W32R_HKLM,"",0);
    kill_victim=victim;kill_armed=2;writes=dead_writes;
    acting=server;rb_server_step(s,0);
    CHECK(!kill_armed&&!kill_victim&&!s->broker.faulted);
    CHECK(!w->hive[0].dirty&&dead_writes>writes&&dead_has("DeadFlush"));
    acting=server;rb_server_step(s,0);CHECK(!live_links(s));
    /* 3: the service goes on: a new client reads both keys. */
    struct process *reader;struct ciuki_security_link rl;struct proc_thread *rt=dead_connect(s,server,&reader,&rl);
    dead_send(rt,&rl,W32R_OPEN,W32R_HKLM,"Software\\DeadClient",0x20019);acting=server;rb_server_step(s,0);
    r=dead_reply(rt,&rl);CHECK(!r.error);
    dead_send(rt,&rl,W32R_OPEN,W32R_HKLM,"Software\\DeadFlush\\Key",0x20019);acting=server;rb_server_step(s,0);
    r=dead_reply(rt,&rl);CHECK(!r.error);
    acting=rt;CHECK(!acct_sys_close(rl.endpoint_fd));acting=server;rb_server_step(s,0);CHECK(!live_links(s));
    g_current=&controller;stop_collect(reader);acting=server;current();
    rb_destroy(&s->broker);wr_destroy(w);free(w);
    CHECK(!rb_init(&s->broker,&a,&st,NULL));s->broker.checker=checker;
    for(unsigned i=0;i<8;i++)free(dead_files[i].bytes);memset(dead_files,0,sizeof(dead_files));
    puts("fx-gamesquit REGISTRY dead client: killed at the barrier and inside its flush, the operation completes, "
         "the broker is not faulted, the dead link alone is retired (its change committed by the lazy flush, fx-w32fix round 2), a new client reads both keys PASS");
}
#ifdef CIUKI_POLICY_COVERAGE
/* ---- sec-k08 H13 (tests/host/security/test_policy_coverage.py): the
 * call-101 channels and the libreg/registry broker frontend. A Standard
 * user (uid 1007) and Guest, each in a session, try the SYSTEM-only
 * services (AUTH, OWNER, LOGON), unknown services and operations (kernel
 * max_op), and every registry broker mutation of the machine and Users
 * roots plus unknown broker operations; every attempt is refused and four
 * repetitions leave no fd, channel, description, message, page, heap block
 * or subject reference behind. No write reaches storage (write_root fails
 * the test). ---- */
static unsigned h13_cases;
struct h13_state { unsigned pages,heap,fds,channels,descriptions,messages,refs; };
static void h13_snapshot(struct process *p,struct h13_state *s)
{
    unsigned fds=0;for(int i=0;i<CIUKI_OPEN_MAX;i++)fds+=!!p->fds[i].object;
    *s=(struct h13_state){pages_used,heap_blocks,fds,desktop_objects.channels,desktop_objects.descriptions,desktop_objects.messages,p->subject->refs};
}
static void h13_same(const char *what,struct process *p,const struct h13_state *b)
{
    struct h13_state e;h13_snapshot(p,&e);
    if(memcmp(b,&e,sizeof(e)))printf("H13 leak in %s: pages %u/%u heap %u/%u fds %u/%u channels %u/%u descriptions %u/%u messages %u/%u refs %u/%u\n",what,
        b->pages,e.pages,b->heap,e.heap,b->fds,e.fds,b->channels,e.channels,b->descriptions,e.descriptions,b->messages,e.messages,b->refs,e.refs);
    CHECK(!memcmp(b,&e,sizeof(e)));
}
static int h13_connect(uint32_t service,struct ciuki_security_link *out)
{
    struct ciuki_security_link in={.version=1,.size=64,.service=service};
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT};
    return acct_sys_security(&a,&in,64,out,64);
}
static uint64_t h13_id=100;
static int h13_send(int fd,uint32_t service,uint32_t op,uint32_t generation,const uint8_t *body,uint32_t n)
{
    struct ciuki_message m={.length=64+n};uint8_t *h=m.data;
    rb_put32(h,0x31435343);rb_put32(h+4,1);rb_put32(h+8,64);rb_put32(h+12,service);rb_put32(h+16,op);rb_put32(h+20,1);
    rb_put64(h+24,++h13_id);rb_put32(h+32,generation);rb_put32(h+36,n);rb_put32(h+52,n);if(n)memcpy(h+64,body,n);
    if(service==4&&op<RB_WIN32&&n>=32)rb_put64(h+40,rb_get64(body+16));   /* the broker's expected generation */
    return acct_sys_channel_send(fd,&m);
}
/* One broker exchange; the reply's status word (negative errno or 0). */
static int32_t h13_broker(struct rb_server *s,struct proc_thread *server,struct proc_thread *client,
                          const struct ciuki_security_link *l,uint32_t op,const uint8_t *body,uint32_t n)
{
    acting=client;int e=h13_send(l->endpoint_fd,4,op,l->endpoint_generation,body,n);if(e)return e;
    acting=server;rb_server_step(s,0);acting=client;
    struct ciuki_message m;CHECK(acct_sys_channel_recv(l->endpoint_fd,&m,0)==1);
    CHECK(m.length>=64&&rb_get32(m.data+20)==2);return (int32_t)rb_get32(m.data+48);
}
static void h13_channels(struct rb_server *s,struct proc_thread *server,struct process *account_server)
{
    (void)account_server;
    struct process *users[2];struct proc_thread *threads[2];
    static const uint32_t uid[2]={1007,501},gid[2]={545,546};
    for(unsigned w=0;w<2;w++){
        threads[w]=make_process(proc_supervisor(),&users[w]);struct ciuki_credential *c=&users[w]->subject->credential;
        c->uid=uid[w];c->primary_gid=gid[w];c->group_count=1;c->groups[0]=gid[w];c->session_id=200+w;c->flags=CIUKI_CRED_INTERACTIVE;
    }
    for(unsigned w=0;w<2;w++){
        struct process *p=users[w];struct proc_thread *t=threads[w];acting=t;struct ciuki_security_link out;
        /* SYSTEM-only services and unknown services: refused at CONNECT. */
        static const struct {uint32_t service;int e;} refused[]={{CIUKI_SECURITY_SERVICE_AUTH,-EPERM},
            {CIUKI_SECURITY_SERVICE_OWNER,-EPERM},{CIUKI_SECURITY_SERVICE_LOGON,-EPERM},{0,-EINVAL},
            {CIUKI_SECURITY_SERVICE_DESKTOP,-EACCES} /* fx-sshcmd: no console session of this user */,{CIUKI_SECURITY_SERVICE_PRINT,-EACCES} /* fx-pointprint: no live session record */,{9,-EINVAL},{0xffffffffu,-EINVAL}};
        for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++){
            CHECK(h13_connect(refused[i].service,&out)==refused[i].e);
            struct h13_state b;h13_snapshot(p,&b);
            for(unsigned k=0;k<3;k++)CHECK(h13_connect(refused[i].service,&out)==refused[i].e);
            h13_same("service connect",p,&b);h13_cases++;
        }
        /* W32SRV: only the caller's own session's server (none here). */
        CHECK(h13_connect(CIUKI_SECURITY_SERVICE_W32SRV,&out)==-ESRCH);h13_cases++;
        /* ACCOUNTS: anyone connects; operations outside 1..9 never reach the service. */
        struct ciuki_security_link accounts;CHECK(!h13_connect(CIUKI_SECURITY_SERVICE_ACCOUNTS,&accounts));
        uint8_t body[32]={0};
        static const uint32_t bad_ops[]={0,10,11,0x7fffffffu,0xffffffffu};
        for(unsigned i=0;i<sizeof(bad_ops)/sizeof(*bad_ops);i++){
            CHECK(h13_send(accounts.endpoint_fd,2,bad_ops[i],accounts.endpoint_generation,body,32)==-EOPNOTSUPP);
            struct h13_state b;h13_snapshot(p,&b);
            for(unsigned k=0;k<3;k++)CHECK(h13_send(accounts.endpoint_fd,2,bad_ops[i],accounts.endpoint_generation,body,32)==-EOPNOTSUPP);
            h13_same("ACCOUNTS operation",p,&b);h13_cases++;
        }
        /* A frame naming another service on this link is malformed. */
        CHECK(h13_send(accounts.endpoint_fd,1,1,accounts.endpoint_generation,body,32)==-EINVAL);h13_cases++;
        acting=t;CHECK(!acct_sys_close(accounts.endpoint_fd));
        /* REGISTRY: the broker refuses every machine/Users mutation. */
        struct ciuki_security_link reg;acting=t;CHECK(!h13_connect(CIUKI_SECURITY_SERVICE_REGISTRY,&reg));
        acting=server;rb_server_step(s,0);
        static const uint32_t roots[]={RB_SYSTEM,RB_PROGRAMS,RB_USERS};
        for(unsigned r=0;r<3;r++){
            uint8_t q[32]={0};rb_put32(q,1);rb_put32(q+4,roots[r]);rb_put32(q+12,32);rb_put64(q+16,1);
            CHECK(h13_broker(s,server,t,&reg,RB_NATIVE_BEGIN,q,32)==-EACCES);
            struct h13_state b;h13_snapshot(p,&b);
            for(unsigned k=0;k<3;k++)CHECK(h13_broker(s,server,t,&reg,RB_NATIVE_BEGIN,q,32)==-EACCES);
            h13_same("registry BEGIN",p,&b);h13_cases++;
            uint8_t part[64]={0};memcpy(part,q,32);rb_put32(part+12,32);
            CHECK(h13_broker(s,server,t,&reg,RB_NATIVE_PART,part,64)==-EACCES);h13_cases++;
            rb_put32(q+12,32);CHECK(h13_broker(s,server,t,&reg,RB_NATIVE_COMMIT,q,32)==-EACCES);h13_cases++;
        }
        /* Unknown broker operations (the kernel passes REGISTRY frames through). */
        static const uint32_t unknown[]={8,9,15,21,31,38,64,0xffffu,0x7fffffffu};
        for(unsigned i=0;i<sizeof(unknown)/sizeof(*unknown);i++){
            uint8_t q[32]={0};rb_put32(q,1);rb_put32(q+4,RB_SYSTEM);
            int32_t e=h13_broker(s,server,t,&reg,unknown[i],q,32);
            if(e!=-EOPNOTSUPP&&e!=-EINVAL)printf("H13 broker op %u: %d\n",unknown[i],e);
            CHECK(e==-EOPNOTSUPP||e==-EINVAL);h13_cases++;
        }
        acting=t;CHECK(h13_send(reg.endpoint_fd,4,0,reg.endpoint_generation,body,32)==-EOPNOTSUPP);h13_cases++;
        acting=t;CHECK(!acct_sys_close(reg.endpoint_fd));acting=server;rb_server_step(s,0);
    }
    for(unsigned w=0;w<2;w++){g_current=&controller;stop_collect(users[w]);}
    printf("H13 channels: %u refusals (Standard user and Guest: AUTH/OWNER/LOGON connect, unknown services, ACCOUNTS operations outside max_op, cross-service frames, registry broker machine/Users mutations and unknown broker operations) without fd/channel/description/message/page/heap/subject leaks PASS\n",h13_cases);
}
/* ---- end sec-k08 ---- */
#endif
/* fx-acceptwake: time per fresh REGISTRY link (a Win32 process's first
 * registry call, every native libreg client) and idle wakeups of the
 * production loop: main.c waited 20 ms per pass; now it waits for its own
 * timers (rb_server_wait_ms) and the listening descriptor. */
static struct proc_thread *caller;
static struct ciuki_security_link caller_link;
static int caller_sent;
static void caller_arrives(void)
{
    acting=caller;struct ciuki_security_link in={.version=1,.size=64,.service=4};
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT};
    CHECK(!acct_sys_security(&a,&in,64,&caller_link,64));
    struct ciuki_message m={.length=96};uint8_t *h=m.data;
    rb_put32(h,0x31435343);rb_put32(h+4,1);rb_put32(h+8,64);rb_put32(h+12,4);rb_put32(h+16,RB_NATIVE_READ);rb_put32(h+20,1);
    rb_put64(h+24,1);rb_put32(h+32,caller_link.endpoint_generation);rb_put32(h+36,32);rb_put32(h+52,32);
    rb_put32(h+64,1);rb_put32(h+68,1);CHECK(!acct_sys_channel_send(caller_link.endpoint_fd,&m));
    caller_sent=1;
}
static int caller_waiting(void)
{
    if(!caller_sent)return 0;
    struct desktop_description *d=desktop_fd(caller->process,caller_link.endpoint_fd);
    return d&&(channel_poll_events(d)&POLLIN);
}
static unsigned main_wait(struct rb_server *s)
{
#ifdef RB_WAIT_FOREVER
    return rb_server_wait_ms(s,g_ticks,0);
#else
    (void)s;return 20; /* the old main.c rb_server_step(&server,20): the "before" measurement */
#endif
}
static void measure_accept_wake(struct rb_server *s,struct proc_thread *server_thread,struct proc_thread *client_thread)
{
    caller=client_thread;model_server=server_thread;poll_model=1;
    static const unsigned offsets[]={1,2,5,8,10,12,15,18,19,3};
    uint64_t total=0,worst=0;unsigned calls=sizeof(offsets)/sizeof(offsets[0]);
    for(unsigned i=0;i<calls;i++){
        caller_sent=0;reply_tick=0;arrival=caller_arrives;arrival_tick=g_ticks+offsets[i];model_until=g_ticks+10000;
        for(unsigned pass=0;pass<8&&!reply_tick;pass++){acting=server_thread;rb_server_step(s,main_wait(s));}
        CHECK(reply_tick);uint64_t ms=reply_tick-arrival_tick;total+=ms;if(ms>worst)worst=ms;
        acting=client_thread;struct ciuki_message m;CHECK(acct_sys_channel_recv(caller_link.endpoint_fd,&m,0)==1&&!rb_get32(m.data+48));
        CHECK(!acct_sys_close(caller_link.endpoint_fd));caller_sent=0;
        model_until=g_ticks+1;acting=server_thread;rb_server_step(s,main_wait(s)); /* retire the closed link */
    }
    model_until=g_ticks+60000;model_wakes=0;
    while(g_ticks<model_until){acting=server_thread;rb_server_step(s,main_wait(s));}
    poll_model=0;
    unsigned mean10=(unsigned)(total*10/calls);
    printf("fx-acceptwake REGISTRY measurement: fresh-link call mean=%u.%u ms max=%llu ms over %u arrivals; idle wakeups=%u in 60 s (%u.%02u/s)\n",
           mean10/10,mean10%10,(unsigned long long)worst,calls,model_wakes,model_wakes/60,model_wakes*100/60%100);
    CHECK(worst==0&&model_wakes==0);
    puts("fx-acceptwake REGISTRY: a fresh link is answered in the pass its connection ends the wait; no 20 ms accept poll, no idle wakeups PASS");
}
/* fx-acceptwake: main.c's wait bound covers only the timers rb_tick drives
 * (directory and hive commits 2000 ms after dirty; after a failed tick not
 * before not_before). A w32srv session-end deadline (struct wr_end, which the
 * registry never advances) must not bound it: a past one made the old bound,
 * wr_deadline, return 0 on every pass, a zero-time loop. The head below
 * mirrors apps/w32srv/session_impl.h's struct wr_end; wr_deadline reads only
 * these fields. */
struct fake_end_head{uint32_t flags,count,at,stage,veto,hold,decided;uint64_t deadline;};
static void check_wait_bounds(struct rb_server *s)
{
    struct wr_server *w=calloc(1,sizeof(*w));CHECK(w);s->broker.win32=w;
    uint64_t now=100000;
    CHECK(rb_server_wait_ms(s,now,0)==RB_WAIT_FOREVER);
    w->hive[1].dirty=1;w->hive[1].dirty_since=now-500;
    CHECK(rb_server_wait_ms(s,now,0)==1500);
    CHECK(rb_server_wait_ms(s,now,now+2000)==2000); /* a failed tick: not before the retry */
    w->session_only=1;CHECK(rb_server_wait_ms(s,now,0)==RB_WAIT_FOREVER); /* wr_tick leaves session_only hives */
    w->session_only=0;w->hive[1].dirty=0;
    struct fake_end_head *e=calloc(1,sizeof(*e));CHECK(e);
    e->count=1;e->deadline=now-1;w->ending=(struct wr_end *)e;
    CHECK(rb_server_wait_ms(s,now,0)==RB_WAIT_FOREVER);
    w->ending=NULL;free(e);s->broker.win32=NULL;free(w);
    puts("fx-acceptwake REGISTRY wait bound: commit deadlines only, retry honoured, no session-end deadline PASS");
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;g_current=&controller;proc_init();
    struct process *service,*client;struct proc_thread *server_thread=registry_role_fixture(CIUKI_SECURITY_ROLE_REGISTRY,&service);
    struct proc_thread *client_thread=make_process(proc_supervisor(),&client);acting=server_thread;
    struct rb_server *s=calloc(1,sizeof(*s));CHECK(s);struct rb_storage store={.read=read_root,.write=write_root};
    CHECK(!rb_server_init(s,&store,NULL,account,NULL));
    acting=client_thread;struct ciuki_security_link in={.version=1,.size=64,.service=4},out;
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT};
    CHECK(!acct_sys_security(&a,&in,64,&out,64));
    test_registry_cache_stamp(server_thread,client_thread,&out);
    acting=server_thread;rb_server_step(s,0);unsigned occupied=0;
    for(unsigned i=0;i<RB_LINK_MAX;i++)occupied+=s->clients[i].lease!=0;CHECK(occupied==1);
    acting=client_thread;struct ciuki_message m={.length=96};uint8_t *h=m.data;
    rb_put32(h,0x31435343);rb_put32(h+4,1);rb_put32(h+8,64);rb_put32(h+12,4);rb_put32(h+16,RB_NATIVE_READ);rb_put32(h+20,1);
    rb_put64(h+24,1);rb_put32(h+32,out.endpoint_generation);rb_put32(h+36,32);rb_put32(h+52,32);
    rb_put32(h+64,1);rb_put32(h+68,1);CHECK(!acct_sys_channel_send(out.endpoint_fd,&m));
    acting=server_thread;rb_server_step(s,0);acting=client_thread;CHECK(acct_sys_channel_recv(out.endpoint_fd,&m,0)==1);
    CHECK(m.length==96&&rb_get32(m.data+20)==2&&!rb_get32(m.data+48)&&rb_get64(m.data+80)==1);
    struct rb_checker checker={0};s->broker.checker=&checker;
    checker_request(s,server_thread,client_thread,&out,RB_CHECKER_DAILY,2);
    acting=client_thread;current();struct process *dos_window;
    struct proc_thread *dos_thread=make_process(client,&dos_window);desktop_select(dos_thread);
    int32_t window_pair[2];CHECK(!channel_pair(dos_window,window_pair));
    CHECK(surface_create(dos_window,320,200,1)>=0);
    g_current=&controller;stop_collect(dos_window);CHECK(!proc_reap(client,dos_window));
    /* Past a service deadline, idle links remain valid; child death cannot
     * revoke its parent's registry lease. */
    g_ticks+=30000;checker_request(s,server_thread,client_thread,&out,RB_CHECKER_BACKUP,3);
    CHECK(checker_calls==2);
    puts("fx-accfix5 registry: startup backup, DOS-window channel/surface create and exit, later backup dispatched PASS");
    test_fairness(s,server_thread);test_parked_reply(s,server_thread);test_token(s,server_thread);
    test_service_file(s,server_thread);acting=client_thread;   /* fx-xf5 round 3 */
    uintptr_t retained=0;for(unsigned i=0;i<RB_LINK_MAX;i++)if(s->clients[i].lease)retained=s->clients[i].lease;
    acting=server_thread;struct rb_identity identity;CHECK(!s->broker.authority.inspect(&s->kernel,retained,&identity)&&!identity.uid&&identity.volume==31&&identity.machine_sid[2]==3);
    acting=client_thread;CHECK(!acct_sys_close(out.endpoint_fd));acting=server_thread;
    CHECK(rb_kernel_live(&s->kernel,retained)==-ESRCH);rb_server_step(s,0);
    for(unsigned i=0;i<RB_LINK_MAX;i++)CHECK(!s->kernel.links[i].refs&&!s->broker.links[i].retained);
    /* A complete BEGIN does not let an abandoned staged root keep a lease
     * forever: the production server expires the stream between RPCs. */
    acting=client_thread;memset(&a,0,sizeof(a));a.version=1;a.size=64;a.operation=CIUKI_SECURITY_SERVICE_CONNECT;
    CHECK(!acct_sys_security(&a,&in,64,&out,64));acting=server_thread;rb_server_step(s,0);
    acting=client_thread;memset(&m,0,sizeof(m));m.length=96;h=m.data;
    rb_put32(h,0x31435343);rb_put32(h+4,1);rb_put32(h+8,64);rb_put32(h+12,4);rb_put32(h+16,RB_NATIVE_BEGIN);rb_put32(h+20,1);
    rb_put64(h+24,1);rb_put32(h+32,out.endpoint_generation);rb_put32(h+36,32);rb_put64(h+40,1);rb_put32(h+52,32);
    rb_put32(h+64,1);rb_put32(h+68,1);rb_put32(h+76,32);rb_put64(h+80,1);
    CHECK(!acct_sys_channel_send(out.endpoint_fd,&m));acting=server_thread;rb_server_step(s,0);
    acting=client_thread;CHECK(acct_sys_channel_recv(out.endpoint_fd,&m,0)==1&&!rb_get32(m.data+48));
    acting=server_thread;g_ticks+=5001;rb_server_step(s,0);
    for(unsigned i=0;i<RB_LINK_MAX;i++)CHECK(!s->kernel.links[i].refs&&!s->broker.links[i].stage);
    test_dead_client(s,server_thread);
    /* fx-w32fix round 2 (lead decision 2): the user-hive lifetime check asks
     * the kernel as the registry service (SYSTEM, SESSION_QUERY): a session
     * that was never issued is not active (0), never a refusal. */
    acting=server_thread;CHECK(s->broker.authority.session_live&&s->broker.authority.session_live(&s->kernel,4000000u)==0);
    puts("fx-w32fix REGISTRY session check: SESSION_QUERY as SYSTEM, an unknown session is not active PASS");
#ifdef CIUKI_POLICY_COVERAGE
    {struct process *accounts_role;struct proc_thread *accounts_thread=registry_role_fixture(CIUKI_SECURITY_ROLE_ACCOUNT,&accounts_role);
     (void)accounts_thread;h13_channels(s,server_thread,accounts_role);g_current=&controller;proc_discard(accounts_role);proc_collect();} /* sec-k08 */
#endif
    measure_accept_wake(s,server_thread,client_thread);
    check_wait_bounds(s);
    rb_server_destroy(s);free(s);g_current=&controller;proc_discard(client);proc_discard(service);proc_collect();
    CHECK(!desktop_objects.channels&&!desktop_objects.descriptions&&!desktop_objects.messages);
    CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);kfree(supervisor_task);supervisor_task=NULL;CHECK(!heap_blocks);free(ram);
    puts("H07 production adapter: real role/connect/accept/QUERY_PEER generations, CSC1 server, revocation, zero fd/subject/page leak PASS");return 0;
}

/* Actual channel syscalls, scheduler and sync graph; fake CPU/user-memory
 * boundaries from the native-poll fixture. No timing claim about hardware.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdint.h>
#include <setjmp.h>
static void *ipc_page(uint32_t page);
#define P2V(p) ipc_page(p)
#define CIUKI_CHANNEL_DONATION_TEST
#include "control_display_wait_test.c"

static struct task accounts, background, disk;
static uint8_t frame_pages[2][PAGE_SIZE];
static bool frame_used[2];
static void *ipc_page(uint32_t page)
{ CHECK(page==PAGE_SIZE || page==2*PAGE_SIZE); CHECK(frame_used[page/PAGE_SIZE-1]);return frame_pages[page/PAGE_SIZE-1]; }
uint32_t pmm_alloc(void)
{
    for(unsigned i=0;i<2;i++) if(!frame_used[i]) { frame_used[i]=true;return (i+1)*PAGE_SIZE; }
    return 0;
}
void pmm_free(uint32_t page)
{ (void)ipc_page(page);frame_used[page/PAGE_SIZE-1]=false; }
/* Credential admission is covered by H01. These endpoints are reached only
 * by the ACCEPT arm of the real service syscall in this scheduling fixture. */
bool security_same(const struct process *a,const struct process *b) { return a==b; }
bool security_system(const struct process *p) { (void)p; CHECK(false); return false; }
uint32_t security_role(const struct process *p) { (void)p; return 1; }
uint32_t security_role_generation(const struct process *p) { (void)p; return 1; }
int security_service_allowed(const struct process *p,uint32_t s) { (void)p;(void)s;CHECK(false);return -EPERM; }
uint32_t security_subject_role(const struct security_subject *s) { (void)s;return 1; }
bool security_subject_ssh_profile(const struct security_subject *s) { (void)s; return false; }
uint32_t security_subject_process_generation(const struct security_subject *s) { (void)s;return 1; }
const struct ciuki_credential *security_subject_credential(const struct security_subject *s)
{ (void)s; static const struct ciuki_credential cred={.session_id=1};return &cred; }

static void select_task(struct task *t)
{
    if (g_current && g_current != t && g_current->state == T_RUNNING)
        g_current->state = T_BLOCKED;
    if (t->state == T_READY) rq_remove(t);
    t->state = T_RUNNING; g_current = t; priority_init(t);
}
static void ipc_setup(void)
{
    setup(); latency_switch_hook = 0;
    /* Finish the native-poll fixture's ordinary handshake before exercising
     * independent service exchanges. */
    select_task(&normal); CHECK(!channel_send(&client,pair[1],4096,0));
    select_task(&ui); CHECK(channel_recv(&client,pair[0],8192,DONTWAIT)==1);
    accounts = (struct task){.id=10,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED};
    background = (struct task){.id=11,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED};
    disk = (struct task){.id=12,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED};
    strcpy(accounts.name,"accounts"); strcpy(background.name,"installer"); strcpy(disk.name,"disk");
    ui.all_next=&accounts; accounts.all_next=&background; background.all_next=&disk;
    strcpy(ui.name,"files"); strcpy(normal.name,"registry");
    task_set_share_group(&ui,true);
}
static struct channel *service_pair(int32_t ends[2], struct task *server)
{
    CHECK(!channel_pair(&client,ends));
    struct channel *c=desktop_fd(&client,ends[0])->u.endpoint.channel;
    c->service=CIUKI_SECURITY_SERVICE_ACCOUNTS; c->accepted=true;
    /* Register the actual receiving task through the ordinary syscall. */
    struct task *saved=g_current; select_task(server);
    CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==-EAGAIN);
    select_task(saved);
    if (server->state==T_BLOCKED) task_start(server);
    return c;
}
static void send_fragment(int fd, unsigned side, uint64_t id,unsigned total,unsigned offset,unsigned bytes)
{
    struct channel *c=desktop_fd(&client,fd)->u.endpoint.channel;
    uint32_t h[16]={0x31435343,1,64,c->service,1,side?2u:1u,
        (uint32_t)id,(uint32_t)(id>>32),c->generation[side],bytes,0,0,0,total,offset};
    user_messages[0]=(struct ciuki_message){.length=64+bytes};
    memcpy(user_messages[0].data,h,sizeof(h));
    CHECK(!channel_send(&client,fd,4096,0));
}
static void send_frame(int fd, unsigned side, uint64_t id)
{ send_fragment(fd,side,id,0,0,0); }
static void request(int32_t ends[2], uint64_t id)
{
    send_frame(ends[0],0,id);
    CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
}
static void receive_request(int32_t ends[2])
{ CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==1); }
static void reply(int32_t ends[2], uint64_t id)
{ send_frame(ends[1],1,id); }
static void receive_reply(int32_t ends[2])
{ CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1); }

static void nested_polling(void)
{
    ipc_setup(); int32_t reg[2], acct[2];
    service_pair(reg,&normal); service_pair(acct,&accounts);
    request(reg,1);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9 && normal.share_lent);
    struct ciuki_pollfd probe={reg[0],POLLIN,0};
    CHECK(!net_poll(&client,&probe,1,0,NULL) && ui.depends_on==&normal);
    select_task(&normal); receive_request(reg);
    select_task(&accounts); CHECK(channel_recv(&client,reg[1],8192,DONTWAIT)==-EAGAIN);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9 && !accounts.inherited_priority);
    select_task(&normal); request(acct,1);
    CHECK(normal.depends_on==&accounts && accounts.effective_priority==9 && accounts.share_lent);
    select_task(&accounts); receive_request(acct);
    ksync_depend(&disk,&disk,KSYNC_DEPEND_DRIVE);
    CHECK(disk.effective_priority==9 && disk.share_lent);
    task_input_delivered(&ui);
    CHECK(ui.effective_priority==11 && normal.effective_priority==11 &&
          accounts.effective_priority==11 && disk.effective_priority==11);
    for(unsigned i=0;i<20;i++) run_tick(0);
    CHECK(ui.effective_priority==9 && normal.effective_priority==9 &&
          accounts.effective_priority==9 && disk.effective_priority==9);
    select_task(&disk); ksync_depend_release(&disk);
    CHECK(disk.effective_priority==7 && !disk.share_lent);
    select_task(&accounts); reply(acct,1);
    CHECK(!normal.depends_on && accounts.effective_priority==7 && !accounts.share_lent);
    select_task(&normal); receive_reply(acct); reply(reg,1);
    CHECK(!ui.depends_on && normal.effective_priority==7 && !normal.share_lent);
    select_task(&ui); receive_reply(reg);
    CHECK(!dependents && !owned_queues);
    finish();
    puts("IPC polling: Files -> registry -> accounts -> VFS, share lending, input expiry and immediate reply withdrawal PASS");
}

static void multiple_waiters_and_lifetimes(void)
{
    for(unsigned end=0;end<5;end++) {
        ipc_setup(); int32_t high[2], low[2];
        service_pair(high,&normal); service_pair(low,&normal);
        select_task(&accounts); task_set_base(&accounts,P_NORMAL,8); request(low,1);
        select_task(&ui); request(high,1);
        CHECK(normal.effective_priority==9);
        /* Complete one request while another client still waits. */
        select_task(&normal); receive_request(high); reply(high,1);
        CHECK(normal.effective_priority==8 && !normal.share_lent && !ui.depends_on);
        select_task(&ui); receive_reply(high);
        if(end==0) { /* cancellation */
            struct channel *c=desktop_fd(&client,low[0])->u.endpoint.channel;
            struct ciuki_security_link in={.service=c->service,.endpoint_fd=low[0],
                .endpoint_generation=c->generation[0],.request_id_lo=1};
            uint32_t cancelled=0;
            CHECK(!channel_security_link(&client,CIUKI_SECURITY_SERVICE_CANCEL,&in,NULL,&cancelled) && cancelled);
        } else if(end==1) { /* unadmitted transport deadline */
            struct channel *c=desktop_fd(&client,low[0])->u.endpoint.channel;
            g_ticks=c->deadline; channel_security_timeout(c);
        } else if(end==2) { CHECK(!file_close(&client,low[0])); }
        else if(end==3) { ksync_task_exit(&accounts); accounts.state=T_ZOMBIE; }
        else { ksync_task_exit(&normal); normal.state=T_ZOMBIE; }
        CHECK(!accounts.depends_on);
        if(end!=4) CHECK(!normal.inherited_priority && !normal.share_lent);
        finish(); CHECK(!owned_queues && !dependents);
    }
    puts("IPC highest waiter: 9 -> 8 -> 7; cancel, deadline, close, client/server exit remove donations PASS");
}

static int32_t blocking_ends[2];
static bool blocking_done;
static void blocking_dispatch(void)
{
    if(blocking_done) return;
    blocking_done=true;
    CHECK(g_current==&normal && ui.state==T_BLOCKED && normal.effective_priority==9);
    CHECK(ui.waiting_on && normal.share_lent);
    receive_request(blocking_ends);
    send_fragment(blocking_ends[1],1,1,2,0,1);
    CHECK(ui.state==T_BLOCKED && normal.effective_priority==9 && normal.share_lent);
    send_fragment(blocking_ends[1],1,1,2,1,1);
    CHECK(normal.effective_priority==7 && !normal.share_lent && ui.state==T_READY);
    schedule(); CHECK(g_current==&ui);
}
static void blocking_and_cycle(void)
{
    ipc_setup(); service_pair(blocking_ends,&normal); send_frame(blocking_ends[0],0,1);
    blocking_done=false; latency_switch_hook=blocking_dispatch;
    CHECK(channel_recv(&client,blocking_ends[0],8192,0)==1 && blocking_done);
    CHECK(!ui.waiting_on && !ui.sync_waiter && !waiters && !frame_used[0] && !frame_used[1]);
    finish();

    ipc_setup(); int32_t a[2],b[2];service_pair(a,&normal);service_pair(b,&ui);
    request(a,1);select_task(&normal);request(b,1);
    CHECK(ui.depends_on==&normal && !normal.depends_on && normal.effective_priority==9);
    finish(); CHECK(!dependents && !owned_queues);
    puts("IPC blocking receive: real kwait donation/reply wake; nested cycle refused without panic PASS");
}

static void handler_identity(void)
{
    ipc_setup(); int32_t ends[2]; CHECK(!channel_pair(&client,ends));
    struct channel *c=desktop_fd(&client,ends[0])->u.endpoint.channel;
    c->service=CIUKI_SECURITY_SERVICE_ACCOUNTS;
    request(ends,1);
    CHECK(!ui.depends_on && normal.effective_priority==7); /* ambiguous peer */
    struct process other={0}; ui_thread.process=&other;
    CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9); /* sole peer */
    ui_thread.process=&client;
    select_task(&normal);
    struct ciuki_security_link in={.service=c->service},out;
    CHECK(!channel_security_link(&client,CIUKI_SECURITY_SERVICE_ACCEPT,&in,&out,NULL));
    CHECK(out.endpoint_fd==ends[1] && ui.depends_on==&normal);
    /* Another thread takes the request; polling waiters transfer immediately. */
    select_task(&accounts); receive_request(ends);
    CHECK(ui.depends_on==&accounts && accounts.effective_priority==9 && accounts.share_lent);
    CHECK(normal.effective_priority==7 && !normal.share_lent);
    reply(ends,1);select_task(&ui);receive_reply(ends);
    /* An exited handler's reused task ID is insufficient (generation differs).
     * With an ambiguous process, only a new actual receive binds its handler. */
    select_task(&normal);CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==-EAGAIN);
    ksync_task_exit(&normal);normal.state=T_ZOMBIE;
    normal=(struct task){.id=2,.generation=2,.prio=P_NORMAL,.state=T_BLOCKED,.all_next=&hog};
    strcpy(normal.name,"replacement");
    select_task(&ui);request(ends,2);CHECK(!ui.depends_on && !normal.inherited_priority);
    select_task(&normal);receive_request(ends);
    CHECK(normal.effective_priority==7); /* no polling edge existed to transfer */
    select_task(&ui);CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9);
    select_task(&normal);reply(ends,2);select_task(&ui);receive_reply(ends);
    finish(); CHECK(!dependents && !owned_queues);
    puts("IPC handler identity: ambiguous peer refused, sole-task pre-accept donation, ACCEPT, handler transfer and generation reuse PASS");
}

static struct kwait coexist_queue;
static bool coexist_done;
static unsigned coexist_case;
static jmp_buf coexist_abandoned;
static int32_t coexist_forward[2], coexist_reverse[2];
static bool coexist_ready(void *arg) { (void)arg; return coexist_done; }
static void coexist_dispatch(void)
{
    if (coexist_done) return;
    CHECK(ui.state==T_BLOCKED && ui.waiting_on==&coexist_queue && ui.depends_on==&normal);
    select_task(&normal); request(coexist_reverse,1);
    CHECK(!normal.depends_on); /* reverse edge must see BOTH of ui's edges */
    task_input_delivered(&ui);
    CHECK(normal.effective_priority==11 && disk.effective_priority==11);
    for (unsigned i=0;i<20;i++) run_tick(0);
    CHECK(normal.effective_priority==9 && disk.effective_priority==9);
    task_focus(0);
    CHECK(ui.base_priority==7 && normal.effective_priority==7 && disk.effective_priority==7);
    if (coexist_case==1) {
        struct channel *c=desktop_fd(&client,coexist_forward[0])->u.endpoint.channel;
        struct ciuki_security_link in={.service=c->service,.endpoint_fd=coexist_forward[0],
            .endpoint_generation=c->generation[0],.request_id_lo=1};
        uint32_t cancelled=0;
        CHECK(!channel_security_link(&client,CIUKI_SECURITY_SERVICE_CANCEL,&in,NULL,&cancelled) && cancelled);
    } else if (coexist_case==2) CHECK(!file_close(&client,coexist_forward[0]));
    else if (coexist_case==3) { ksync_task_exit(&normal); normal.state=T_ZOMBIE; }
    else if (coexist_case==4) {
        coexist_done=true; ksync_task_exit(&ui); ui.state=T_ZOMBIE;
        CHECK(!ui.depends_on && !ui.waiting_on && !normal.donors && !disk.donors);
        longjmp(coexist_abandoned,1); /* a killed stack never resumes its wait */
    }
    if (coexist_case) CHECK(!ui.depends_on && !normal.donors);
    coexist_done=true; kwait_wake_all(&coexist_queue);
    CHECK(!disk.inherited_priority);
    select_task(&ui);
}
static void polling_and_owned_wait(void)
{
    for (coexist_case=0;coexist_case<5;coexist_case++) {
        ipc_setup(); service_pair(coexist_forward,&normal); service_pair(coexist_reverse,&ui);
        request(coexist_forward,1);
        kwait_init(&coexist_queue); coexist_queue.owner_preemptible=true;
        kwait_set_owner(&coexist_queue,&disk);
        coexist_done=false; latency_switch_hook=coexist_dispatch;
        if (!setjmp(coexist_abandoned)) CHECK(kwait_wait_until(&coexist_queue,coexist_ready,NULL,UINT64_MAX));
        else { CHECK(coexist_case==4); flags=0x200; }
        CHECK(!ui.waiting_on && !ui.sync_waiter && !disk.inherited_priority);
        kwait_set_owner(&coexist_queue,NULL);
        finish(); CHECK(!dependents && !owned_queues);
    }
    puts("IPC plus owned VFS wait: reverse cycle refused; both edges propagate input expiry/focus loss; cancel/close/client or server crash clean up PASS");
}

static unsigned poll_case;
static bool poll_dispatched;
static int32_t poll_ends[2];
static void poll_dispatch(void)
{
    if (poll_dispatched) return;
    poll_dispatched=true;
    CHECK(ui.state==T_BLOCKED && ui.depends_on==&normal && normal.effective_priority==9);
    select_task(&normal);
    if (poll_case==0) { receive_request(poll_ends); reply(poll_ends,1); }
    else if (poll_case==1) { g_ticks+=5; ktimer_tick(g_ticks); while (ktimer_run_one()) { } }
    else if (poll_case==2) proc_signal_post(&client,&ui_thread,SIGUSR1,client.pid);
    else CHECK(!file_close(&client,poll_ends[1]));
    select_task(&ui);
}
static void send_then_poll(void)
{
    for (unsigned ordinary=0;ordinary<2;ordinary++) for (poll_case=0;poll_case<4;poll_case++) {
        ipc_setup();
        if (ordinary) {
            CHECK(!channel_pair(&client,poll_ends)); select_task(&normal);
            CHECK(channel_recv(&client,poll_ends[1],8192,DONTWAIT)==-EAGAIN);
            select_task(&ui); user_messages[0]=(struct ciuki_message){.length=1};
            CHECK(!channel_send(&client,poll_ends[0],4096,0));
        } else { service_pair(poll_ends,&normal); send_frame(poll_ends[0],0,1); }
        if (ordinary && poll_case==1) {
            select_task(&accounts); task_set_base(&accounts,P_NORMAL,8);
            CHECK(!channel_send(&client,poll_ends[0],4096,0));
            CHECK(channel_recv(&client,poll_ends[0],8192,DONTWAIT)==-EAGAIN);
            select_task(&ui);
        }
        struct ciuki_pollfd fd={poll_ends[0],POLLIN,0};
        CHECK(!net_poll(&client,&fd,1,0,NULL) && !ui.depends_on &&
              normal.effective_priority==(ordinary && poll_case==1 ? 8u : 7u));
        poll_dispatched=false; latency_switch_hook=poll_dispatch;
        int rc=net_poll(&client,&fd,1,poll_case==1 ? 5 : -1,NULL);
        CHECK(poll_dispatched && rc==(poll_case==1 ? 0 : poll_case==2 ? -EINTR : 1));
        CHECK(!ui.depends_on && !normal.share_lent);
        if (ordinary && poll_case==1) CHECK(accounts.depends_on==&normal && normal.effective_priority==8);
        else CHECK(!normal.inherited_priority);
        if (!poll_case) receive_reply(poll_ends);
        finish(); CHECK(!dependents && !owned_queues);
    }
    puts("IPC framed/ordinary send -> poll(POLLIN) -> receive: donation; timeout=0 query, deadline, interruption and peer close withdraw PASS");
}

static void ordinary_turns(void)
{
    ipc_setup(); int32_t ends[2]; CHECK(!channel_pair(&client,ends));
    user_messages[0]=(struct ciuki_message){.length=1};
    /* A notification has no implied reply. The subsequent client send must
     * remain eligible for donation even though its peer sent previously. */
    select_task(&normal); CHECK(!channel_send(&client,ends[1],4096,0));
    select_task(&ui); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1);
    CHECK(!channel_send(&client,ends[0],4096,0));
    CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9);
    select_task(&normal); CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==1);
    CHECK(!channel_send(&client,ends[1],4096,0)); /* callback OR reply */
    CHECK(!ui.depends_on && normal.effective_priority==7); /* data satisfies this read, not an inferred RPC reply */
    CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==-EAGAIN);
    CHECK(normal.depends_on==&ui); /* the callback waits in the reverse direction */
    select_task(&ui); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1);
    CHECK(!ui.depends_on && normal.effective_priority==7);
    CHECK(!channel_send(&client,ends[0],4096,0)); /* callback response */
    CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9);
    select_task(&normal); CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==1);
    CHECK(!channel_send(&client,ends[1],4096,0)); /* final response */
    select_task(&ui); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1);
    CHECK(!ui.depends_on && !normal.inherited_priority);
    /* Two queued requests can be dequeued before either reply. */
    CHECK(!channel_send(&client,ends[0],4096,0)); CHECK(!channel_send(&client,ends[0],4096,0));
    select_task(&normal);
    CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==1); CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==1);
    CHECK(!channel_send(&client,ends[1],4096,0));
    select_task(&ui); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1);
    CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9);
    select_task(&normal); CHECK(!channel_send(&client,ends[1],4096,0));
    select_task(&ui); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1);
    CHECK(!ui.depends_on && !normal.inherited_priority);
    finish(); CHECK(!dependents && !owned_queues);
    puts("IPC ordinary: notification -> RPC, queued requests and duplex callback waits donate in each read direction and retire on readable data PASS");
}

static void explicit_reply_idle_server(void)
{
    ipc_setup(); int32_t ends[2]; CHECK(!channel_pair(&client,ends));
    struct channel *c=desktop_fd(&client,ends[0])->u.endpoint.channel;
    select_task(&normal); CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==-EAGAIN);
    select_task(&ui);
    user_messages[0]=(struct ciuki_message){.length=1};
    for (unsigned turn=0;turn<3;turn++) {
        task_set_inherited(&ui,15);
        CHECK(!channel_send(&client,ends[0],4096,0));
        CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
        CHECK(normal.inherited_priority==15);
        select_task(&normal); CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==1);
        CHECK(!channel_send(&client,ends[1],4096,DONTWAIT|CIUKI_CHANNEL_REPLY));
        CHECK(!ui.depends_on && !normal.inherited_priority && !c->outbound[0] && !c->outbound[1]);
        /* The old unmarked reply made this idle read boost the game to 15. */
        task_set_inherited(&ui,0);
        task_set_inherited(&normal,15);
        CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==-EAGAIN);
        CHECK(!normal.depends_on && !ui.inherited_priority && ui.effective_priority==9);
        select_task(&ui); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1);
        task_set_inherited(&normal,0);
    }
    /* A reply already enqueued retires its own credit only. Receiving it
     * must not consume a newer request's credit (two overlapping turns). */
    CHECK(!channel_send(&client,ends[0],4096,0));
    select_task(&normal); CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==1);
    CHECK(!channel_send(&client,ends[1],4096,DONTWAIT|CIUKI_CHANNEL_REPLY));
    select_task(&ui); CHECK(!channel_send(&client,ends[0],4096,0));
    CHECK(c->outbound[0]==1);
    CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1 && c->outbound[0]==1);
    CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN && ui.depends_on==&normal);
    select_task(&normal); CHECK(channel_recv(&client,ends[1],8192,DONTWAIT)==1);
    CHECK(!channel_send(&client,ends[1],4096,DONTWAIT|CIUKI_CHANNEL_REPLY) && !c->outbound[0]);
    select_task(&ui); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==1 && !ui.depends_on);
    task_set_inherited(&ui,0); finish(); CHECK(!dependents && !owned_queues);
    puts("fx-savage2dq ordinary reply: live level-15 request, enqueue retires credit, idle w32srv read cannot donate back to game PASS");
}
static void boost_decay_and_admitted_end(void)
{
    ipc_setup(); int32_t reg[2],acct[2];service_pair(reg,&normal);service_pair(acct,&accounts);
    request(reg,1); select_task(&normal); receive_request(reg); request(acct,1);
    /* The real producer registration can raise the client to 16, but IPC
     * and the nested VFS donor must lend at most 15. */
    sched_audio_producer(&ui,&ui,SCHED_PRODUCER_WRITER); sched_audio_lead(&ui,true);
    CHECK(ui.effective_priority==16 && normal.effective_priority==15 && accounts.effective_priority==15);
    sched_audio_source_end(&ui); CHECK(normal.effective_priority==9 && accounts.effective_priority==9);
    task_io_completed(&ui); CHECK(normal.effective_priority==10 && accounts.effective_priority==10);
    /* Charge the client's ten service ticks through production sched_tick. */
    select_task(&ui); for(unsigned i=0;i<10;i++) run_tick(0x400000);
    CHECK(!ui.io_priority && normal.effective_priority==9 && accounts.effective_priority==9);
    ui.boosted=true; priority_update(&ui);
    CHECK(normal.effective_priority==15 && accounts.effective_priority==15);
    run_tick(0x400000); /* sched_tick retires the starvation boost */
    CHECK(!ui.boosted && normal.effective_priority==9 && accounts.effective_priority==9);
    select_task(&accounts); receive_request(acct);
    struct channel *c=desktop_fd(&client,acct[0])->u.endpoint.channel;
    struct ciuki_security_link in={.service=c->service,.endpoint_fd=acct[0],
        .endpoint_generation=c->generation[0],.request_id_lo=1}; uint32_t cancelled=1;
    CHECK(!channel_security_link(&client,CIUKI_SECURITY_SERVICE_CANCEL,&in,NULL,&cancelled) && !cancelled);
    CHECK(!normal.depends_on && !accounts.inherited_priority);
    service_pair(acct,&accounts); select_task(&normal); request(acct,1);
    select_task(&accounts); receive_request(acct);
    c=desktop_fd(&client,acct[0])->u.endpoint.channel;
    send_fragment(acct[1],1,1,2,0,1);
    CHECK(accounts.effective_priority==9 && normal.depends_on==&accounts);
    g_ticks=c->deadline; channel_security_timeout(c);
    CHECK(!normal.depends_on && !accounts.inherited_priority && !frame_used[0] && !frame_used[1]);
    service_pair(acct,&accounts); select_task(&normal); request(acct,1);
    select_task(&accounts); receive_request(acct);
    /* The real process-stop path revokes both levels of the nested service
     * graph before descriptor cleanup; this is not just ksync_task_exit. */
    proc_stop(&client,1,0);
    CHECK(client.state==PROC_STOPPING && !ui.depends_on && !normal.depends_on &&
          !normal.inherited_priority && !accounts.inherited_priority);
    finish(); CHECK(!dependents && !owned_queues);
    puts("IPC chain: audio cap 15, I/O/starvation decay, admitted CANCEL, partial reply timeout and production proc_stop cleanup PASS");
}

enum { IPC_STRESS = CIUKI_THREAD_MAX-2 };
static struct task stress[IPC_STRESS], sleeping[1360];
static struct proc_thread stress_threads[IPC_STRESS];
static struct cost_probe ipc_cost;
static void cost_begin(void)
{ memset(&ipc_cost,0,sizeof(ipc_cost)); ipc_slot_visits=0; }
static void cost_end(const char *name)
{
    /* Explicit software model at the reference 1 GHz class, not wall time:
     * 10 us fixed bookkeeping, 100 ns per graph node/donor visit, 125 ns
     * per constant-time thread-slot lookup. All counts come from production
     * graph walks or the real lookup boundary. The fixed term includes a
     * worst-case proc_thread_for scan of 256 slots. Cold caches and firmware
     * remain hardware evidence, not an assertion of this host fixture. */
    uint64_t ns=10000+100ull*(ipc_cost.donation_nodes+ipc_cost.donations+ipc_cost.donation_scans)+125ull*ipc_slot_visits;
    printf("IPC IRQ-off model %s: graph=%u donors=%u scans=%u slots=%u charged_ns=%llu limit_ns=100000\n",
        name,ipc_cost.donation_nodes,ipc_cost.donations,ipc_cost.donation_scans,ipc_slot_visits,(unsigned long long)ns);
    CHECK(ns<=100000);
}
static void stress_setup(void)
{
    ipc_setup();
    for (unsigned i=0;i<IPC_STRESS;i++) {
        stress[i]=(struct task){.id=100+i,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED,.cost=&ipc_cost};
        snprintf(stress[i].name,sizeof(stress[i].name),"ipc-%u",i);
        stress_threads[i]=(struct proc_thread){.task=&stress[i],.process=&client,.slot=i+2};
        ipc_threads[i+2]=&stress_threads[i];
        stress[i].all_next=i+1<IPC_STRESS ? &stress[i+1] : sleeping;
        priority_init(&stress[i]);
    }
    for (unsigned i=0;i<ARRAY_SIZE(sleeping);i++)
        sleeping[i]=(struct task){.id=1000+i,.generation=1,.prio=P_DEVICE,.state=T_BLOCKED,
            .all_next=i+1<ARRAY_SIZE(sleeping) ? &sleeping[i+1] : 0};
    disk.all_next=stress;
    ui.cost=normal.cost=&ipc_cost;
}
static void stress_finish(void)
{
    select_task(&ui); finish();
    for (unsigned i=0;i<IPC_STRESS;i++) {
        ksync_task_exit(&stress[i]);
        CHECK(!stress[i].donors && !stress[i].depends_on && !stress[i].sync_queued);
    }
    memset(ipc_threads,0,sizeof(ipc_threads));
    CHECK(!dependents && !owned_queues);
}
static void maximum_graph_costs(void)
{
    stress_setup();
    /* Longest native chain, plus 1360 unrelated sleeping kernel tasks. */
    for (unsigned i=0;i+1<IPC_STRESS;i++) {
        select_task(&stress[i]); ksync_depend(&stress[i+1],&stress[i],KSYNC_DEPEND_CHANNEL);
    }
    select_task(&stress[IPC_STRESS-1]); ksync_depend(&normal,&stress[IPC_STRESS-1],KSYNC_DEPEND_CHANNEL);
    select_task(&ui); cost_begin(); ksync_depend(&stress[0],&ui,KSYNC_DEPEND_CHANNEL); cost_end("255-hop install");
    CHECK(stress[IPC_STRESS-1].effective_priority==9);
    cost_begin(); task_input_delivered(&ui); cost_end("255-hop input raise");
    CHECK(stress[IPC_STRESS-1].effective_priority==11);
    cost_begin(); task_focus(0); cost_end("255-hop input/focus withdrawal");
    CHECK(stress[IPC_STRESS-1].effective_priority==7);
    cost_begin(); ksync_depend(0,0,0); cost_end("255-hop revoke");
    stress_finish();

    stress_setup(); int32_t ends[2]; service_pair(ends,&normal); request(ends,1);
    for (unsigned i=0;i<IPC_STRESS;i++) {
        select_task(&stress[i]); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
    }
    CHECK(normal.effective_priority==9);
    /* With every thread slot occupied, replacing a cached native handler
     * does not scan 1360 tasks or perform a nested thread-table lookup. */
    select_task(&ui); cost_begin(); receive_request(ends); cost_end("255 waiter retarget/cycle refusal");
    CHECK(!ui.depends_on && normal.effective_priority==7);
    for (unsigned i=0;i<IPC_STRESS;i++) CHECK(stress[i].depends_on==&ui);
    const void *object=stress[0].depend_object;
    cost_begin(); ksync_depend_revoke(&ui,object);
    cost_end("254 waiter revoke");
    CHECK(!ui.donors);
    for (unsigned i=0;i<IPC_STRESS;i++) {
        select_task(&stress[i]); CHECK(channel_recv(&client,ends[0],8192,DONTWAIT)==-EAGAIN);
    }
    select_task(&normal);
    cost_begin(); CHECK(!file_close(&client,ends[0])); cost_end("endpoint cleanup with 254 active waiters");
    for (unsigned i=0;i<IPC_STRESS;i++) CHECK(!stress[i].depends_on);
    stress_finish();

    /* Fan-in followed by a chain: a per-client cycle walk used to make
     * retargeting quadratic. The batch reachability walk must stay linear. */
    stress_setup();
    for (unsigned i=128;i+1<IPC_STRESS;i++) {
        select_task(&stress[i]); ksync_depend(&stress[i+1],&stress[i],KSYNC_DEPEND_CHANNEL);
    }
    for (unsigned i=0;i<128;i++) {
        select_task(&stress[i]); ksync_depend(&normal,&normal,KSYNC_DEPEND_CHANNEL);
    }
    select_task(&ui); cost_begin(); ksync_depend_retarget(&normal,&stress[128],&normal);
    cost_end("128 waiters retarget into 126-hop chain");
    for (unsigned i=0;i<128;i++) CHECK(stress[i].depends_on==&stress[128]);
    cost_begin(); ksync_task_exit(&stress[128]); cost_end("nested owner teardown");
    for (unsigned i=0;i<128;i++) CHECK(!stress[i].depends_on);
    stress_finish();
    puts("IPC maximum graph/handler model: 256 native slots, 1360 unrelated sleepers, longest chain, fan-in retarget/revoke/cleanup <=100 us PASS");
}

/* Four account lookups per Files/registry request, each with 1 ms of assumed
 * server CPU. A foreground installer at 9 alternates CPU with a modelled
 * disk completion. The scheduler and channel path are production code. */
static unsigned rpc_replay(bool loaded, bool donate)
{
    ipc_setup(); int32_t reg[2],acct[2];service_pair(reg,&normal);service_pair(acct,&accounts);
    task_set_base(&background,P_NORMAL,9);
    if(loaded) task_start(&background);
    request(reg,1);
    if(!donate) ksync_depend(0,0,0);
    select_task(&normal); receive_request(reg);
    uint64_t started=g_ticks;
    for(unsigned i=1;i<=4;i++) {
        request(acct,i);
        if(!donate) ksync_depend(0,0,0);
        normal.state=T_BLOCKED;ui.state=T_BLOCKED;
        task_start(&accounts);g_current=&idle;schedule();
        unsigned spins=0;
        while(g_current!=&accounts) {
            CHECK(++spins<1000);run_tick(0x400000);
            if(loaded && g_current==&background && !(g_ticks%8)) {
                ktimer_wait_task(&background,g_ticks+1);background.state=T_BLOCKED;
            }
            schedule();
        }
        receive_request(acct);run_tick(0x400000);reply(acct,i);
        select_task(&normal);receive_reply(acct);
    }
    reply(reg,1);select_task(&ui);receive_reply(reg);
    unsigned elapsed=(unsigned)(g_ticks-started);
    finish(); CHECK(!dependents && !owned_queues);
    return elapsed;
}
/* fx-nsresponsive round 4 (lead decision 2026-11-19, T23 da2b6d17: "inherit
 * from=desktop#47 to=netsurf#134 level=9 reason=channel count=1897"): the
 * desktop forwards input and acknowledges frames with unmarked sends, then
 * polls; each send was a request credit, so the compositor's level-9 poll
 * lifted the browser's below-normal step back to 9. A notification
 * (CIUKI_CHANNEL_NOTIFY) earns no credit: the compositor lends its level
 * only while it waits for a reply to a request. */
static int32_t notify_ends[2];
static bool notify_dispatched;
static void notify_dispatch(void)
{
    if (notify_dispatched) return;
    notify_dispatched=true;
    /* the compositor is blocked in poll(POLLIN) after notifications only */
    CHECK(ui.state==T_BLOCKED && !ui.depends_on && !normal.inherited_priority && normal.effective_priority==7);
    g_ticks+=5; ktimer_tick(g_ticks); while (ktimer_run_one()) { }
    select_task(&ui);
}
static void compositor_notifications(void)
{
    ipc_setup(); CHECK(!channel_pair(&client,notify_ends));
    struct channel *c=desktop_fd(&client,notify_ends[0])->u.endpoint.channel;
    select_task(&normal); CHECK(channel_recv(&client,notify_ends[1],8192,DONTWAIT)==-EAGAIN);
    select_task(&ui); user_messages[0]=(struct ciuki_message){.length=1};
    /* invalid uses: with REPLY, on a framed service, unknown bits */
    CHECK(channel_send(&client,notify_ends[0],4096,DONTWAIT|CIUKI_CHANNEL_NOTIFY|CIUKI_CHANNEL_REPLY)==-EINVAL);
    CHECK(channel_send(&client,notify_ends[0],4096,DONTWAIT|64u)==-EINVAL);
    /* input events and frame acknowledgements: no credit, no donation */
    for (unsigned i=0;i<3;i++) CHECK(!channel_send(&client,notify_ends[0],4096,DONTWAIT|CIUKI_CHANNEL_NOTIFY));
    CHECK(!c->outbound[0] && !c->outbound[1]);
    CHECK(channel_recv(&client,notify_ends[0],8192,DONTWAIT)==-EAGAIN);
    CHECK(!ui.depends_on && !normal.inherited_priority && normal.effective_priority==7);
    struct ciuki_pollfd fd={notify_ends[0],POLLIN,0};
    notify_dispatched=false; latency_switch_hook=notify_dispatch;
    CHECK(net_poll(&client,&fd,1,5,NULL)==0 && notify_dispatched);
    latency_switch_hook=0;
    CHECK(!ui.depends_on && !normal.inherited_priority);
    /* The negative control: the same three sends unmarked (the code before
     * round 4) make the same poll lend level 9 to the client. */
    for (unsigned i=0;i<3;i++) CHECK(!channel_send(&client,notify_ends[0],4096,DONTWAIT));
    CHECK(c->outbound[0]==3);
    CHECK(channel_recv(&client,notify_ends[0],8192,DONTWAIT)==-EAGAIN);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9);
    /* The client reads everything and answers the three requests. */
    select_task(&normal);
    for (unsigned i=0;i<6;i++) CHECK(channel_recv(&client,notify_ends[1],8192,DONTWAIT)==1);
    for (unsigned i=0;i<3;i++) CHECK(!channel_send(&client,notify_ends[1],4096,DONTWAIT|CIUKI_CHANNEL_REPLY));
    CHECK(!c->outbound[0] && !c->outbound[1] && !ui.depends_on && !normal.inherited_priority);
    select_task(&ui);
    for (unsigned i=0;i<3;i++) CHECK(channel_recv(&client,notify_ends[0],8192,DONTWAIT)==1);
    /* A real request after notifications still lends while the reply is
     * awaited (the existing guarantee), and the reply ends it. */
    CHECK(!channel_send(&client,notify_ends[0],4096,DONTWAIT|CIUKI_CHANNEL_NOTIFY));
    CHECK(!channel_send(&client,notify_ends[0],4096,DONTWAIT));
    CHECK(c->outbound[0]==1);
    CHECK(channel_recv(&client,notify_ends[0],8192,DONTWAIT)==-EAGAIN);
    CHECK(ui.depends_on==&normal && normal.effective_priority==9);
    select_task(&normal);
    CHECK(channel_recv(&client,notify_ends[1],8192,DONTWAIT)==1 && channel_recv(&client,notify_ends[1],8192,DONTWAIT)==1);
    CHECK(!channel_send(&client,notify_ends[1],4096,DONTWAIT|CIUKI_CHANNEL_REPLY));
    CHECK(!ui.depends_on && !normal.inherited_priority && !c->outbound[0]);
    /* The client's own notification earns no reverse credit either. */
    CHECK(!channel_send(&client,notify_ends[1],4096,DONTWAIT|CIUKI_CHANNEL_NOTIFY));
    CHECK(channel_recv(&client,notify_ends[1],8192,DONTWAIT)==-EAGAIN && !normal.depends_on);
    select_task(&ui); CHECK(channel_recv(&client,notify_ends[0],8192,DONTWAIT)==1);
    CHECK(channel_recv(&client,notify_ends[0],8192,DONTWAIT)==1);
    /* framed services keep their explicit boundary */
    int32_t svc[2]; service_pair(svc,&normal);
    CHECK(channel_send(&client,svc[0],4096,DONTWAIT|CIUKI_CHANNEL_NOTIFY)==-EPERM);
    finish(); CHECK(!dependents && !owned_queues);
    puts("fx-nsresponsive notify: compositor poll after notifications lends nothing (unmarked sends: level 9), a request still lends until its reply, REPLY|NOTIFY and services refused PASS");
}
int main(int argc,char **argv)
{
    /* fx-pollherd: the i8042 fixture's backing (fx-bootmap3 moved it out of
     * BSS); control_display_wait_test.c's setup() clears its queue. */
    CHECK(!i8042_buffers_reserve());
    CHECK(!proc_signal_init()); /* fx-bootmap: proc_init's signal table */
    CHECK(!i8042_buffers_reserve()); /* fx-bootmap3: kmain's native controller storage */
    if(argc==2 && !strcmp(argv[1],"--notify")) { compositor_notifications(); return 0; }
    if(argc==2 && !strcmp(argv[1],"--coexist")) { polling_and_owned_wait(); return 0; }
    if(argc==2 && !strcmp(argv[1],"--poll")) { send_then_poll(); return 0; }
    if(argc==2 && !strcmp(argv[1],"--ordinary")) { ordinary_turns(); return 0; }
    if(argc==2 && !strcmp(argv[1],"--cost")) { maximum_graph_costs(); return 0; }
    if(argc==2 && !strcmp(argv[1],"--replay")) {
        unsigned idle_ms=rpc_replay(false,true),loaded_ms=rpc_replay(true,true);
        printf("IPC replay idle=%u ms CPU/disk-background=%u ms (model costs)\n",idle_ms,loaded_ms);
        return 0;
    }
    nested_polling();multiple_waiters_and_lifetimes();blocking_and_cycle();handler_identity();
    polling_and_owned_wait();send_then_poll();ordinary_turns();explicit_reply_idle_server();compositor_notifications();boost_decay_and_admitted_end();
    maximum_graph_costs();
    unsigned idle_ms=rpc_replay(false,true),loaded_ms=rpc_replay(true,true),without_ms=rpc_replay(true,false);
    CHECK(idle_ms==4 && loaded_ms<=idle_ms+4 && without_ms>=3*loaded_ms);
    printf("IPC Files/registry 4 accounts RPCs: idle=%u ms, CPU/disk-background=%u ms, donation withdrawn=%u ms (model costs) PASS\n",idle_ms,loaded_ms,without_ms);
    return 0;
}

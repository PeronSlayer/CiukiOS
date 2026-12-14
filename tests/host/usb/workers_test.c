/* Replay native worker orchestration while one controller's bind sleeps.
 * USB packet engines and HID completion timing have their separate register
 * replay in latency_test.c. No scheduler/worker loop is replaced here.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include <ciuki/kernel.h>
#include <ciuki/usb.h>
#include <ciuki/task.h>
#include <ciuki/smi.h> /* f1-94: the worker loops mark usb-hid turns (weak hook) */
volatile uint64_t g_ticks;
struct ciuki_boot_info g_boot;
struct task *g_current;
static struct usb_host hosts[USB_HOST_MAX];
static unsigned host_count=2, created, started, scans, polls, gap_max, host_turns;
static unsigned current_worker;
static uint64_t last_poll;
static struct { struct task task; void (*fn)(void *); void *arg; uint64_t due; } workers[3];
static struct kwait *waiting[3];
static jmp_buf turn_done[3];
static bool slow_binding, quiet_irq;
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { (void)f; }
/* fx-usbstick round 2: records kept for the stuck-worker checks. */
static char records[4096];
void klog(const char *fmt,...)
{
    va_list a;va_start(a,fmt);size_t at=strlen(records);
    if(at+256<sizeof(records)) { vsnprintf(records+at,sizeof(records)-at,fmt,a);strcat(records,"\n"); }
    va_end(a);
}
static unsigned record_count(const char *prefix)
{
    unsigned n=0;
    for(const char *p=records;(p=strstr(p,prefix));p++) n++;
    return n;
}
struct task *task_create_kernel(const char *n,void (*fn)(void *),void *arg,enum task_prio p)
{
    assert(created<3 && p==P_DEVICE && fn);
    unsigned i=created++;
    /* fx-usbstick round 2: one worker name per controller's PCI function. */
    assert(!strcmp(n,i==2?"usb-hid":i==0?"usb-00:1d.0":"usb-00:1d.1"));
    assert(arg==(i<2?&hosts[i]:NULL));
    workers[i].fn=fn;workers[i].arg=arg;workers[i].task.state=T_BLOCKED;
    snprintf(workers[i].task.name,sizeof(workers[i].task.name),"%s",n);workers[i].task.id=10+i;
    return &workers[i].task;
}
void task_start(struct task *t) { assert(t->state==T_BLOCKED);t->state=T_READY;started++; }
void task_kill(struct task *t,int code) { (void)t;(void)code;assert(!"no creation fails in this model"); }
void task_reap(struct task *t) { (void)t;assert(!"no creation fails in this model"); }
void task_sleep_ms(uint32_t ms) { workers[current_worker].due=g_ticks+ms;longjmp(turn_done[current_worker],1); }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks+ms; }
bool kwait_wait_until(struct kwait *q,kwait_cond_fn condition,void *arg,uint64_t deadline)
{
    waiting[current_worker]=q;
    if(!condition(arg)) { workers[current_worker].due=deadline;longjmp(turn_done[current_worker],1); }
    return true;
}
static uint64_t worker_now(void *arg) { (void)arg;return g_ticks; }
static bool host_pending(void *arg) { return ((struct usb_host *)arg)->irq_pending; }
static bool input_pending;
static struct kwait input_changed;
static bool hid_pending(void *arg) { (void)arg;return input_pending; }
void usb_host_quarantine(struct usb_host *h,const char *why) { (void)h;(void)why;assert(0); }
/* fx-usbstick round 2: worker phases, the stuck-worker check and the hang
 * reporter are the real usb_core.c functions (extracted with the loops). */
int ksnprintf(char *b,size_t n,const char *f,...) { va_list a;va_start(a,f);int r=vsnprintf(b,n,f,a);va_end(a);return r; }
static int (*usb_reporter)(char *,size_t,bool);
void hangdiag_usb_reporter(int (*r)(char *,size_t,bool)) { usb_reporter=r; }
/* fx-usbstick: the root-hub poll timer, armed by start_services on the next
 * 250 ms boundary for every controller, re-armed by its callback. */
static struct { struct ktimer *timer; uint64_t deadline; void *owner; const uint32_t *generation; ktimer_fn fn; } arms[8];
static unsigned arm_count, rh_polls, rh_wakes;
static uint32_t rh_pending_mask;
static struct task *deadline_task; static uint64_t deadline_tick;
void ktimer_arm(struct ktimer *t,uint64_t deadline,unsigned kind,void *owner,const uint32_t *generation,ktimer_fn fn)
{
    assert(arm_count<8 && !kind && generation && *generation && fn);
    arms[arm_count++]=(__typeof__(arms[0])){t,deadline,owner,generation,fn};
}
bool usb_rh_poll(struct usb_host *h) { rh_polls++;return (rh_pending_mask>>(h==&hosts[1]))&1; }
void task_device_deadline(struct task *t,uint64_t deadline) { deadline_task=t;deadline_tick=deadline; }
void kwait_wake_irq(struct kwait *q,bool io) { assert(io);rh_wakes++;for(unsigned n=0;n<3;n++) if(waiting[n]==q) workers[n].due=g_ticks; }
void usb_hid_service(struct usb_host *h)
{
    if(h!=&hosts[0]) return;
    if(polls && g_ticks-last_poll>gap_max) gap_max=(unsigned)(g_ticks-last_poll);
    last_poll=g_ticks;polls++;
    assert(slow_binding); /* independent HID service while host 1 is reserved */
}
static void dispatch(unsigned i)
{
    if(g_ticks<workers[i].due) return;
    struct task *previous=g_current; /* a nested turn (host 1's bind) returns to its caller */
    current_worker=i;g_current=&workers[i].task; /* the scheduler's current task */
    if(!setjmp(turn_done[i])) workers[i].fn(workers[i].arg);
    g_current=previous;
}
void usb_step(struct usb_host *h)
{
    if(h==&hosts[0]) {
        assert(slow_binding);
        host_turns++;
        if(g_ticks>=h->next_scan) { scans++;h->next_scan=g_ticks+250; }
    } else {
        assert(h==&hosts[1]);h->busy=true;slow_binding=true;
        for(unsigned i=0;i<500;i++) {
            /* Two actual completion notifications, no frame heartbeat. */
            if(hosts[0].irq_attached && !quiet_irq && (i==100 || i==300)) {
                hosts[0].irq_pending=input_pending=true;
                for(unsigned n=0;n<3;n++) if(waiting[n]==&hosts[0].changed || waiting[n]==&input_changed)
                    workers[n].due=g_ticks;
            }
            dispatch(0);dispatch(2);g_ticks++;
        }
        slow_binding=false;h->busy=false;
        /* End the host-1 service turn at its actual outer sleep. */
        current_worker=1;
    }
}
#include "usb_worker_replay.inc"
int main(void)
{
    for(unsigned i=0;i<host_count;i++) {
        hosts[i].ready=true;hosts[i].io.now=worker_now;fs_lock_init(&hosts[i].transfer_lock);
        hosts[i].pci.dev=0x1d;hosts[i].pci.fn=(uint8_t)i;
    }
    hosts[0].device_count=1;
    hosts[0].devices[0].present=hosts[0].devices[0].configured=true;
    hosts[0].devices[0].hid[0].active=true;hosts[0].devices[0].hid[0].pipe_state=1;
    for(unsigned mode=0;mode<3;mode++) {
        memset(workers,0,sizeof(workers));memset(waiting,0,sizeof(waiting));
        created=started=scans=polls=gap_max=host_turns=0;g_ticks=last_poll=0;
        hosts[0].next_scan=hosts[1].next_scan=0;hosts[0].irq_attached=mode!=0;
        quiet_irq=mode==2;
        start_services();assert(created==3 && started==3);dispatch(1);
        assert(scans==2 && polls==(mode==0 ? 125u:mode==1 ? 3u:1u) && g_ticks==500);
        assert(host_turns==(mode==1 ? 4u:2u));
        /* Between turns each worker sleeps in phase "idle". */
        assert(hosts[0].worker_phase && !strcmp(hosts[0].worker_phase,"idle"));
        assert(hosts[1].worker_phase && !strcmp(hosts[1].worker_phase,"idle"));
    }
    /* fx-usbstick: every controller's poll timer is armed on a 250 ms boundary
     * by start_services; a poll that sees a pending root-port change wakes
     * that controller's worker with a device service deadline, a quiet poll
     * wakes nobody, and each callback re-arms on the next boundary. */
    memset(workers,0,sizeof(workers));memset(waiting,0,sizeof(waiting));arm_count=0;
    created=started=0;g_ticks=1234;hosts[0].irq_attached=hosts[1].irq_attached=true;
    static const struct usb_hc_ops poll_ops;
    for(unsigned i=0;i<host_count;i++) hosts[i].ops=&poll_ops;
    start_services();assert(arm_count==host_count);
    for(unsigned i=0;i<host_count;i++) {
        assert(arms[i].owner==&hosts[i] && arms[i].deadline==1250 && hosts[i].rh_worker==&workers[i].task);
    }
    waiting[0]=&hosts[0].changed;workers[0].due=UINT64_MAX; /* worker 0 sleeps on its controller */
    g_ticks=1250;hosts[0].irq_pending=false;rh_pending_mask=0;
    arms[0].fn(arms[0].owner,*arms[0].generation,0);
    assert(rh_polls==1 && !rh_wakes && !hosts[0].irq_pending && arm_count==host_count+1 && arms[host_count].deadline==1500);
    rh_pending_mask=1;arms[0].fn(arms[0].owner,*arms[0].generation,0);
    assert(rh_wakes==1 && hosts[0].irq_pending && deadline_task==&workers[0].task && deadline_tick==1250 && workers[0].due==1250);
    hosts[0].rh_generation++;unsigned before=rh_polls;
    arms[0].fn(arms[0].owner,*arms[0].generation-1,0);assert(rh_polls==before); /* stale generation */
    /* fx-usbstick round 2: a worker that stays in one non-idle phase for
     * USB_WORKER_STUCK_MS is named by the poll timer once, again every
     * USB_WORKER_STUCK_REPEAT_MS while it lasts; an idle worker never. The
     * hang reporter (registered with the hang diagnostics) spells out the
     * waiting worker and counts the idle ones. */
    assert(usb_reporter==usb_worker_report);
    snprintf(hosts[0].owner,sizeof(hosts[0].owner),"usb-1");snprintf(hosts[1].owner,sizeof(hosts[1].owner),"usb-2");
    hosts[0].rh_generation=1;arms[0].generation=&hosts[0].rh_generation;
    records[0]=0;g_ticks=100000;
    hosts[0].worker_phase="idle";hosts[0].worker_since=0;
    arms[0].fn(arms[0].owner,hosts[0].rh_generation,0);assert(!record_count("[usb] worker stuck"));
    hosts[0].worker_phase="reservation";hosts[0].worker_since=g_ticks;hosts[0].worker_wait_site=0x1234;
    hosts[0].worker_stuck_reported=0;hosts[0].busy=true;hosts[0].busy_site=0x5678;
    hosts[1].worker_phase="idle";hosts[1].busy=false;hosts[1].rh_pending=0;hosts[1].suspended=false;
    g_ticks+=USB_WORKER_STUCK_MS-1;arms[0].fn(arms[0].owner,hosts[0].rh_generation,0);
    assert(!record_count("[usb] worker stuck"));
    g_ticks++;arms[0].fn(arms[0].owner,hosts[0].rh_generation,0);
    assert(record_count("[usb] worker stuck")==1);
    assert(strstr(records,"[usb] worker stuck controller=usb-1 task=usb-00:1d.0 id=10 state=") &&
           strstr(records,"depends_on=none phase=reservation phase_ms=30000 wait_site=00001234 busy=1 busy_site=00005678 ") &&
           strstr(records," count=1"));
    g_ticks+=USB_WORKER_STUCK_REPEAT_MS-1;usb_worker_watch(&hosts[0]);assert(record_count("[usb] worker stuck")==1);
    g_ticks++;usb_worker_watch(&hosts[0]);assert(record_count("[usb] worker stuck")==2 && strstr(records," count=2"));
    char report[200];
    int n=usb_reporter(report,sizeof(report),false);
    assert(n==(int)strlen(report) && n<(int)sizeof(report));
    assert(!strncmp(report,"usb-1 task=usb-00:1d.0 id=10 ",29) && strstr(report,"phase=reservation ms=150000 wait=00001234 busy=1 site=00005678 susp=0 pend=0; idle=1/2"));
    char small[24];n=usb_reporter(small,sizeof(small),false);assert(n==(int)strlen(small) && n==23);
    hosts[0].busy=false;hosts[0].worker_phase="idle";
    assert(usb_reporter(report,sizeof(report),false)>0 && !strcmp(report,"idle=2/2"));
    for(unsigned i=0;i<host_count;i++) fs_lock_destroy(&hosts[i].transfer_lock);
    puts("USB workers fx-usbstick: root-hub poll timer per controller on 250 ms boundaries, change wakes its worker with a device deadline, quiet poll wakes nobody PASS");
    puts("USB workers fx-usbstick round 2: per-controller worker names, idle phase between turns, stuck worker named by the poll timer after 30 s (repeat 120 s), hang reporter registered and bounded PASS");
    puts("USB workers: real tasks, 500 ms bind on host 1; host 0 has 2 scan turns + 2 completion turns; bounded 4 ms fallback only without IRQ PASS");
    puts("USB workers idle IRQ host: 4 topology scan deadlines/s, zero periodic HID wakes, zero interrupts PASS");
}

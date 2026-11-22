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
void klog(const char *fmt,...) { (void)fmt; }
struct task *task_create_kernel(const char *n,void (*fn)(void *),void *arg,enum task_prio p)
{
    assert(created<3 && p==P_DEVICE && fn);
    unsigned i=created++;
    assert(!strcmp(n,i==2?"usb-hid":"usb-host"));
    assert(arg==(i<2?&hosts[i]:NULL));
    workers[i].fn=fn;workers[i].arg=arg;workers[i].task.state=T_BLOCKED;
    return &workers[i].task;
}
void task_start(struct task *t) { assert(t->state==T_BLOCKED);t->state=T_READY;started++; }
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
    current_worker=i;
    if(!setjmp(turn_done[i])) workers[i].fn(workers[i].arg);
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
    for(unsigned i=0;i<host_count;i++) fs_lock_destroy(&hosts[i].transfer_lock);
    puts("USB workers fx-usbstick: root-hub poll timer per controller on 250 ms boundaries, change wakes its worker with a device deadline, quiet poll wakes nobody PASS");
    puts("USB workers: real tasks, 500 ms bind on host 1; host 0 has 2 scan turns + 2 completion turns; bounded 4 ms fallback only without IRQ PASS");
    puts("USB workers idle IRQ host: 4 topology scan deadlines/s, zero periodic HID wakes, zero interrupts PASS");
}

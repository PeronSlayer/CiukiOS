/* Banked UART hardware model, production COM service. No guest evidence.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CIUKI_CPU_H
#include <ciuki/kernel.h>
#include "security/subject_fixture.h"
#include <ciuki/com.h>
#include <ciuki/desktop.h>
#include <ciuki/task.h>
#include <ciuki/work.h>
#include <ciuki/input.h>
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
static uint32_t flags=0x200;
static uint32_t irq_save(void) { uint32_t old=flags; flags=0; return old; }
static void irq_restore(uint32_t f) { flags=f; }
struct ciuki_boot_info g_boot;
static bool logger_present, fail_work, fail_alloc, cancel_wait, fail_activation;
static unsigned logger_calls, reads, writes, allocations;
static void *ppp_wipe_object, *ppp_wipe_record;
static unsigned ppp_wipe_bytes, ppp_wipes;
static unsigned fifo_reset_writes;
volatile uint64_t g_ticks;
static unsigned serial_buttons, serial_packets;
void input_serial_event(uint16_t t,uint16_t c,int32_t value,gen_t g,uint64_t tick)
{
    (void)tick; assert(g);
    if (t==INPUT_BTN) { if (value) serial_buttons|=1u<<c; else serial_buttons&=~(1u<<c); }
    if (t==INPUT_REL) serial_packets++;
}
static irq_handler_t handlers[16];
struct model {
    unsigned base, chip, head, used, tx_used, depth_override;
    uint8_t regs[8], divisor[2], efr, fcr, error, modem, rx[128], tx[65536];
    bool absent, stuck, clone64, bad_divisor, timed_out;
} models[8];
static unsigned capacity(struct model *m)
{
    if (!(m->fcr&1)) return 1;
    if (m->depth_override) return m->depth_override;
    switch (m->chip) {
    case CIUKI_COM_16550A: return 16;
    case CIUKI_COM_16650: return 32;
    case CIUKI_COM_16750: return m->fcr&0x20 ? 64 : 16;
    default: return 1;
    }
}
static void receive(struct model *m, uint8_t b)
{
    if (m->used>=capacity(m)) { m->error|=2; return; }
    m->rx[(m->head+m->used)%128]=b; m->used++;
}
static struct model *find_model(uint16_t port, unsigned *r)
{
    for (unsigned i=0;i<8;i++) if (models[i].base && port>=models[i].base && port<models[i].base+8) {
        *r=port-models[i].base; return &models[i];
    }
    assert(!"unexpected port I/O"); return 0;
}
static unsigned fifo_trigger(struct model *m)
{
    static const unsigned regular[]={1,4,8,14}, enhanced[]={8,16,24,28}, large[]={1,16,32,56};
    if (!(m->fcr&1) || capacity(m)==1) return 1;
    unsigned k=m->fcr>>6;
    return m->chip==CIUKI_COM_16650 ? enhanced[k] : capacity(m)==64 ? large[k] : regular[k];
}
static uint8_t inb(uint16_t port)
{
    unsigned r; struct model *m=find_model(port,&r); reads++;
    if (m->absent) return 0xff;
    if (r==2) {
        if (m->regs[3]==0xbf && m->chip==CIUKI_COM_16650) return m->efr;
        unsigned fifo=0;
        if (m->fcr&1) {
            if (m->chip==CIUKI_COM_16550) fifo=0x80;
            if (m->chip>=CIUKI_COM_16550A) fifo=0xc0;
            if (m->chip==CIUKI_COM_16750 && (m->fcr&0x20)) fifo|=0x20;
        }
        unsigned cause=1;
        if ((m->regs[1]&4) && m->error) cause=6;
        else if ((m->regs[1]&1) && m->used>=fifo_trigger(m)) cause=4;
        else if ((m->regs[1]&1) && m->used && m->timed_out) cause=12;
        else if (m->regs[1]&2) cause=2;
        else if ((m->regs[1]&8) && (m->modem&15)) cause=0;
        return (uint8_t)(fifo|cause);
    }
    if ((m->regs[3]&0x80) && r<2) return m->divisor[r];
    if (r==0) {
        assert(m->used); uint8_t b=m->rx[m->head]; m->head=(m->head+1)%128; m->used--; return b;
    }
    if (r==5) { uint8_t l=(m->stuck ? 0 : 0x60)|m->error|(m->used ? 1 : 0); m->error=0; return l; }
    if (r==6) {
        if (m->regs[4]&0x10) return (uint8_t)(((m->regs[4]&2)<<3)|((m->regs[4]&1)<<5)|
            ((m->regs[4]&4)<<4)|((m->regs[4]&8)<<4));
        uint8_t v=m->modem; m->modem&=0xf0; return v;
    }
    if (r==7 && m->chip==CIUKI_COM_8250) return 0xff;
    return m->regs[r];
}
static void outb(uint16_t port, uint8_t b)
{
    unsigned r; struct model *m=find_model(port,&r); writes++;
    if (m->absent) return;
    if (r==2) {
        if (m->regs[3]==0xbf && m->chip==CIUKI_COM_16650) { m->efr=b; return; }
        if(b&6) fifo_reset_writes++;
        if (b&2) { m->head=m->used=0; m->error=0; }
        if (m->chip==CIUKI_COM_16750 && !(m->regs[3]&0x80) && !m->clone64) b=(b&~0x20)|(m->fcr&0x20);
        m->fcr=b&~6u; return;
    }
    if ((m->regs[3]&0x80) && r<2) { if (!m->bad_divisor) m->divisor[r]=b; return; }
    if (r==0) {
        if (m->regs[4]&0x10) receive(m,b);
        else { assert(m->tx_used<sizeof(m->tx)); m->tx[m->tx_used++]=b; }
        return;
    }
    if (r==7 && m->chip==CIUKI_COM_8250) return;
    m->regs[r]=b;
}
static void pause_io(void *c) { (void)c; }
static uint8_t fake_read(void *c,uint16_t p) { (void)c; return inb(p); }
static void fake_write(void *c,uint16_t p,uint8_t b) { (void)c; outb(p,b); }
static const struct com_io io={fake_read,fake_write,pause_io,0};
void task_sleep_ms(uint32_t ms) { (void)ms; }
void *(kzalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; if (fail_alloc) return 0; allocations++; return calloc(1,n); }
void kfree(void *p) {
    if (p) {
        if (p==ppp_wipe_object) {
            const uint8_t *bytes=ppp_wipe_record;
            for (unsigned i=0;i<ppp_wipe_bytes;i++) assert(!bytes[i]);
            ppp_wipe_object=ppp_wipe_record=0; ppp_wipe_bytes=0; ppp_wipes++;
        }
        assert(allocations); allocations--; free(p);
    }
}
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ assert(bytes==2*CIUKI_COM_QUEUE && owner==MM_IO_REQUEST); if (fail_alloc) return 0; void *p=calloc(1,bytes); if (p) allocations++; return p; }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ assert(bytes==2*CIUKI_COM_QUEUE && owner==MM_IO_REQUEST); kfree(p); }
void klog(const char *fmt,...) { (void)fmt; }
#ifndef COM_WITH_LOGGER
bool serial_present(void) { return logger_present; }
unsigned serial_fifo_size(void) { return 16; }
#endif
void irq_set_handler(unsigned irq,irq_handler_t h) { assert(irq<16); handlers[irq]=h; }
void pic_unmask(unsigned irq) { assert(irq<16); }
/* fx-cardbus round 2: the PC Card UART line (com_pccard_*). */
static unsigned pic_masks;
void pic_mask(unsigned irq) { assert(irq<16); pic_masks++; }
bool irq_handler_present(unsigned irq) { assert(irq<16); return handlers[irq]!=0; }
void kwait_init(struct kwait *w) { memset(w,0,sizeof(*w)); }
void kwait_wake_irq(struct kwait *w,bool io_wake) { (void)w; (void)io_wake; }
static void (*wait_hook)(void);
uint64_t deadline_after_ms(uint32_t ms) { return ms; }
bool kwait_wait_until(struct kwait *w,kwait_cond_fn cond,void *arg,uint64_t deadline)
{ (void)w; assert(deadline); if (wait_hook) wait_hook(); return cond(arg); }
/* fx-w32wake round 3: the UART continuation is a latch of the device work
 * queue (ciuki/work.h kwork_latch_raise). ring_ran counts the ring entries
 * the ring-full cases queue themselves (ring_fill). */
static unsigned ring_ran;
static void ring_entry(void *arg) { (void)arg; ring_ran++; }
#ifndef COM_PRODUCTION_WORK
/* The harness's model of the queue: one FIFO, ring entries that fail_work
 * refuses and latches that nothing refuses (their raised bit is cleared
 * before the callback, as core/work.c does). com_work_test.c builds this
 * file on the production queue instead. */
static kwork_fn work[256]; static void *args[256]; static struct kwork_latch *latched[256];
static unsigned work_head, work_used;
bool kwork_queue(kwork_fn fn,void *arg) {
    if (fail_work) return false;
    assert(work_used<256); unsigned i=(work_head+work_used++)%256; work[i]=fn; args[i]=arg; latched[i]=0; return true;
}
void kwork_latch_raise(struct kwork_latch *l) {
    assert(l && l->fn);
    if (l->raised) return;
    assert(work_used<256); l->raised=true;
    unsigned i=(work_head+work_used++)%256; work[i]=l->fn; args[i]=l->arg; latched[i]=l;
}
static bool work_turn(void) {
    if (!work_used) return false;
    unsigned i=work_head; work_head=(work_head+1)%256; work_used--;
    if (latched[i]) latched[i]->raised=false;
    work[i](args[i]); return true;
}
static void ring_fill(void) { while (work_turn()) {} ring_ran=0; fail_work=true; assert(!kwork_queue(ring_entry,0)); }
static void ring_release(void) { fail_work=false; while (work_turn()) {} }
#else
/* The production queue (core/work.c): its 64-slot ring, its raised list and
 * its worker turn; only the scheduler boundary is the harness's. */
static uint32_t read_eflags(void) { return flags; }
static struct task work_task, work_boot_task;
struct task *task_create_kernel(const char *name,void (*fn)(void *),void *arg,enum task_prio prio)
{ assert(!strcmp(name,"device-work") && fn && !arg && prio==P_DEVICE); work_task.state=T_BLOCKED; return &work_task; }
void task_start(struct task *t) { assert(t==&work_task); }
void task_yield(void) {}
void kwait_wake_all(struct kwait *w) { (void)w; }
_Noreturn void panic(const char *fmt,...) { printf("panic: %s\n",fmt); abort(); }
uint64_t ktime_cycles(void) { return 0; }
#include <ciuki/timing.h>
bool g_cpu_tsc; uint64_t g_tsc_per_ms;
#include "../../src/kernel/core/work.c"
static bool work_turn(void) {
    struct task *old=g_current;
    if (!g_current) g_current=&work_boot_task;
    assert(!kwork_init());
    g_current=&work_task; work_task.state=T_RUNNING;
    bool ran=kwork_run_one();
    g_current=old; return ran;
}
static void ring_fill(void) {
    while (work_turn()) {}
    ring_ran=0;
    struct kwork_stats before,after; kwork_snapshot(&before);
    uint32_t f=irq_save();
    for (unsigned i=0;i<KWORK_CAPACITY;i++) assert(kwork_queue(ring_entry,(void *)(uintptr_t)(i+1)));
    assert(!kwork_queue(ring_entry,0));              /* full: one more entry is refused and counted */
    irq_restore(f);
    kwork_snapshot(&after);
    assert(after.pending==KWORK_CAPACITY && after.lost==before.lost+1 && !after.latch_pending);
}
static void ring_release(void) {
    while (work_turn()) {}
    struct kwork_stats st; kwork_snapshot(&st);
    assert(ring_ran==KWORK_CAPACITY && !st.pending && !st.latch_pending && st.latched==st.latch_completed);
}
#endif
static void drain_work(void) { unsigned passes=0; while (work_turn()) assert(++passes<1000); }
static struct resource claims[64]; static unsigned claim_count;
static irq_chain_handler_t chain[8]; static const char *chain_names[8]; static unsigned chain_count;
unsigned registry_count(void) { return claim_count; }
const struct resource *registry_get(unsigned i) { assert(i<claim_count); return &claims[i]; }
int registry_claim(enum res_type t,uint32_t s,uint32_t e,const char *owner,bool share)
{
    for (unsigned i=0;i<claim_count;i++) {
        struct resource *r=&claims[i];
        if (r->state!=RS_RELEASED && r->type==t && s<r->end && r->start<e && !(share && r->shareable)) return -EBUSY;
    }
    assert(claim_count<64); unsigned i=claim_count++;
    claims[i]=(struct resource){t,s,e,owner,i+1,RS_CLAIMED,share}; return (int)i;
}
int registry_activate(int h,gen_t g) { assert(claims[h].generation==g && claims[h].state==RS_CLAIMED); if (fail_activation) return -EIO; claims[h].state=RS_ACTIVE; return 0; }
bool registry_valid(int h,gen_t g) { return h>=0 && (unsigned)h<claim_count && claims[h].generation==g && claims[h].state!=RS_RELEASED && claims[h].state!=RS_QUARANTINED; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ assert(registry_valid(h,g) && claims[h].state==RS_ACTIVE); claims[h].state=RS_QUIESCING; return proof(h,g) ? 0 : -EIO; }
int registry_release(int h,gen_t g) { assert(claims[h].generation==g &&
    (claims[h].state==RS_CLAIMED || claims[h].state==RS_QUIESCING)); claims[h].state=RS_RELEASED; return 0; }
int registry_quarantine(int h,gen_t g) { assert(claims[h].generation==g); claims[h].state=RS_QUARANTINED; return 0; }
void registry_snapshot(struct registry_stats *s) { memset(s,0,sizeof(*s)); }
int irq_chain_add(unsigned irq,irq_chain_handler_t fn,const char *owner)
{ assert(irq<16 && chain_count<8); chain[chain_count]=fn; chain_names[chain_count++]=owner; return 0; }
static unsigned chain_removals;
int irq_chain_remove(unsigned irq,irq_chain_handler_t fn,const char *owner)
{
    assert(irq<16);
    for (unsigned i=0;i<chain_count;i++) if (chain[i]==fn && chain_names[i]==owner) {
        chain[i]=chain[--chain_count]; chain_names[i]=chain_names[chain_count]; chain_removals++; return 0;
    }
    return -ENOENT;
}
unsigned pci_count(void) { return 0; }
const struct pci_func *pci_get(unsigned i) { (void)i; return 0; }
bool pci_irq_routed(const struct pci_func *f) { return f->irq_pin==1 && f->irq_line==11; }
#include "../../src/kernel/drivers/com.c"
#include <ciuki/files.h>
#include <ciuki/signal.h>
struct task *g_current;
static struct process user_process;
static struct proc_thread user_thread;
static struct uaddr user_memory;
static struct file_description *user_description;
static uint8_t user_bytes[4096];
static unsigned user_pins;
static bool user_fault, user_signal, user_read_only;
static bool user_pin_fault, user_copyin_fault, user_copyout_fault, user_retire_on_copy, ppp_testing;
static unsigned user_pin_calls, user_unpin_calls, user_copyin_calls, user_copyout_calls;
static bool user_pin_write;
struct process *proc_current(void) { return &user_process; }
struct proc_thread *proc_thread_for(const struct task *t) { (void)t; return &user_thread; }
bool proc_signal_caught(struct proc_thread *t) { assert(t==&user_thread); return user_signal; }
struct file_description *file_fd(const struct process *p,int32_t fd) { assert(p==&user_process); return fd==5 ? user_description : 0; }
int ua_pin(struct uaddr *u,struct ua_pin *pin,uint32_t base,uint32_t bytes,bool write)
{
    assert(u==&user_memory); (void)pin; user_pin_calls++; user_pin_write=write;
    if (user_fault || user_pin_fault || (write && user_read_only) || base<0x1000 || base>0x2000 || bytes>0x2000-base) return -EFAULT;
    user_pins++; return 0;
}
void ua_unpin(struct uaddr *u,struct ua_pin *pin) { assert(u==&user_memory && user_pins); (void)pin; user_pins--; user_unpin_calls++; }
int copy_from_user(void *dst,uint32_t src,uint32_t bytes)
{
    user_copyin_calls++;
    if (ppp_testing) {
        assert(user_pins==1 && user_thread.operation && user_description->references==2);
        ppp_wipe_object=user_thread.operation; ppp_wipe_record=dst; ppp_wipe_bytes=bytes;
    }
    if (user_fault || user_copyin_fault || src<0x1000 || src>0x2000 || bytes>0x2000-src) return -EFAULT;
    memcpy(dst,user_bytes+src-0x1000,bytes);
    if (user_retire_on_copy) user_process.subject=0;
    return 0;
}
int copy_to_user(uint32_t dst,const void *src,uint32_t bytes)
{
    user_copyout_calls++;
    if (user_fault || user_copyout_fault || user_read_only || dst<0x1000 || dst>0x2000 || bytes>0x2000-dst) return -EFAULT;
    memcpy(user_bytes+dst-0x1000,src,bytes); return 0;
}
static void user_retain(struct proc_object *o) { ((struct file_description *)o)->references++; }
static void user_release(struct proc_object *o) { assert(((struct file_description *)o)->references>1); ((struct file_description *)o)->references--; }
#include "../../src/kernel/drivers/com_native.c"
/* Only the production native/user boundary is under test here. These are
 * endpoints, not a second PPP stack; UART ownership remains production COM. */
static unsigned ppp_init_calls, ppp_control_calls, ppp_detach_calls, ppp_detached;
static int ppp_init_error, ppp_control_error;
static const void *ppp_owner;
static uint32_t ppp_token=0x70100000u;
static struct ciuki_ppp_config ppp_config_seen;
static struct ciuki_ppp_data ppp_input_seen;
static unsigned ppp_outer_value;
static void ppp_outer_cleanup(void *arg) { (void)arg; assert(!"outer cleanup was invoked by nested devctl"); }
static void ppp_boundary_held(const void *owner)
{
    const struct file_description *d=owner;
    struct ciuki_com_owner lease;
    assert(ppp_testing && d==user_description && d->references==2 && user_pins==1);
    assert(user_thread.cleanup==ppp_user_free && user_thread.operation && allocations==2);
    assert(com_owner_snapshot(d->node->drive,&lease));
    assert(lease.kind==CIUKI_COM_OWNER_NATIVE && lease.id==user_process.pid && lease.generation==d->com_generation);
}
int net_stack_init(void)
{
    ppp_boundary_held(user_description); ppp_init_calls++; return ppp_init_error;
}
int net_ppp_control(const void *owner,unsigned operation,void *record,unsigned bytes)
{
    ppp_boundary_held(owner); ppp_control_calls++;
    assert(record==&((struct ppp_user *)user_thread.operation)->record);
    assert(record!=(void *)user_bytes);
    const uint32_t *header=record;
    if (header[0]!=CIUKI_PPP_VERSION || header[1]!=bytes) return -EINVAL;
    if (ppp_control_error) return ppp_control_error;
    if (operation==COM_PPP_START) {
        assert(bytes==sizeof(struct ciuki_ppp_config));
        struct ciuki_ppp_config *c=record;
        if (ppp_owner) return -EBUSY;
        ppp_config_seen=*c; c->token=++ppp_token; ppp_owner=owner;
        return 0;
    }
    if (ppp_owner!=owner || header[2]!=ppp_token) return -ENODEV;
    if (operation==COM_PPP_INPUT) {
        assert(bytes==sizeof(struct ciuki_ppp_data));
        struct ciuki_ppp_data *data=record;
        if (data->length>sizeof(data->data)) return -EINVAL;
        ppp_input_seen=*data; return 0;
    }
    if (operation==COM_PPP_OUTPUT) {
        static const uint8_t framed[]={0x7e,0,0x7d,0x23,0xff,0x7e};
        assert(bytes==sizeof(struct ciuki_ppp_data));
        struct ciuki_ppp_data *data=record;
        memcpy(data->data,framed,sizeof(framed)); data->length=sizeof(framed); return 0;
    }
    assert((operation==COM_PPP_STATUS || operation==COM_PPP_STOP) && bytes==sizeof(struct ciuki_ppp_status));
    struct ciuki_ppp_status *status=record;
    status->state=operation==COM_PPP_STOP ? CIUKI_PPP_CLOSING : CIUKI_PPP_CONNECTED;
    status->address=0x0200000au; status->peer=0x0100000au;
    status->received=0x100000002ull; status->transmitted=0x200000003ull;
    if (operation==COM_PPP_STOP) ppp_owner=0;
    return 0;
}
void net_ppp_detach(const void *owner)
{
    ppp_detach_calls++;
    if (owner==ppp_owner) { ppp_owner=0; ppp_detached++; }
}
static void reset(void)
{
    drain_work();
    for (unsigned i=0;i<CIUKI_COM_MAX;i++) if (ports[i].queues) com_close(i,ports[i].status.generation);
    assert(!allocations); memset(ports,0,sizeof(ports)); memset(models,0,sizeof(models));
    memset(irq_owned,0,sizeof(irq_owned)); memset(legacy_attached,0,sizeof(legacy_attached));
    memset(log_handler,0,sizeof(log_handler)); memset(handlers,0,sizeof(handlers));
    memset(&g_boot,0,sizeof(g_boot)); claim_count=chain_count=logger_calls=reads=writes=0;
    memset(pccard_line_users,0,sizeof(pccard_line_users));
    logger_present=fail_work=fail_alloc=cancel_wait=fail_activation=false;
}
static void make_model(unsigned i,unsigned base,unsigned chip)
{
    models[i]=(struct model){.base=base,.chip=chip,.regs={0,0,0,3,0,0,0,0x37},.divisor={3,0}};
}
static int admit(unsigned model,unsigned number,unsigned irq,unsigned origin)
{
    struct com_resource r={number,models[model].base,irq,origin,1843200,1,true};
    return com_admit(&r,&io);
}
static void interrupt(unsigned irq)
{
    for (unsigned i=0;i<8;i++) models[i].timed_out=true;
    struct trap_frame f={.vector=0x20+irq}; assert(handlers[irq]);
    unsigned before=reads+writes; handlers[irq](&f);
    assert(reads+writes-before<=170); /* 1 us/access host budget model */
    drain_work();
}
static void logger(struct trap_frame *tf) { assert(tf); logger_calls++; }
static bool cancelled(void) { return cancel_wait; }
static void generations(void)
{
    for (unsigned chip=CIUKI_COM_8250;chip<=CIUKI_COM_16750;chip++) {
        reset(); make_model(0,0x2f8,chip);
        struct model original=models[0]; assert(admit(0,2,3,CIUKI_COM_BDA)==1);
        assert(ports[1].status.flags==CIUKI_COM_READY && ports[1].status.chip==chip);
        assert(ports[1].status.fifo_depth==(chip<=CIUKI_COM_16550 ? 1u : chip==CIUKI_COM_16550A ? 16u : chip==CIUKI_COM_16650 ? 32u : 64u));
        assert(!memcmp(original.regs,models[0].regs,8) && !memcmp(original.divisor,models[0].divisor,2));
        assert(!models[0].fcr && !models[0].efr && !models[0].tx_used);
        uint32_t g=0; assert(!com_open(1,&g) && g); assert(com_open(1,&g)==-EBUSY);
        struct ciuki_com_line l=default_line();
        for (unsigned trigger=0;trigger<4;trigger++) {
            l.rx_trigger=trigger;
            assert(!com_control(1,g,COM_SET_LINE,&l,sizeof(l),true));
            unsigned n=capacity(&models[0])>1 ? fifo_trigger(&models[0]) : 1;
            models[0].timed_out=false;
            for (unsigned k=0;k+1<n;k++) receive(&models[0],(uint8_t)(k+17));
            assert((inb((uint16_t)(models[0].base+2))&15)==1);
            receive(&models[0],(uint8_t)(n-1+17));
            assert((inb((uint16_t)(models[0].base+2))&15)==4);
            interrupt(3); uint8_t data[64]; assert(com_transfer(1,g,data,sizeof(data),false)==(int)n);
            for (unsigned k=0;k<n;k++) assert(data[k]==k+17);
        }
        uint8_t data[1024]; memset(data,0xa7,sizeof(data));
        assert(com_transfer(1,g,data,sizeof(data),true)==1024);
        assert(com_transfer(1,g,data,1,true)==-EAGAIN);
        for (unsigned k=0;ports[1].status.tx_queued;k++) { assert(k<=1024); interrupt(3); }
        assert(models[0].tx_used==1024 && !memcmp(models[0].tx,data,1024));
        models[0].error=0x1e; interrupt(3); assert(ports[1].status.errors==0x1e);
        for (unsigned k=0;k<1100;k++) { receive(&models[0],0x33); interrupt(3); }
        assert(ports[1].status.rx_queued==1024 && ports[1].status.dropped==76);
        com_close(1,g); assert(com_transfer(1,g,data,1,false)==-ENODEV);
        for (unsigned k=0;k<20;k++) { uint32_t next; assert(!com_open(1,&next) && next!=g); com_close(1,next); }
    }
    puts("PASS COM six generations, restoration, triggers, IRQ RX/TX, line errors, overflow, open/close and stale generations");
}
static void arbitration(void)
{
    for (unsigned irq=3;irq<=4;irq++) {
        reset(); unsigned base=irq==3 ? 0x2f8 : 0x3f8;
        make_model(0,base,CIUKI_COM_16550A); make_model(1,base-0x10,CIUKI_COM_16650);
        logger_present=true; g_boot.uart_base=base;
        assert(registry_claim(RES_PORT,base,base+8,"uart",false)>=0);
        assert(registry_claim(RES_IRQ,irq,irq+1,"uart",false)>=0);
        assert(com_legacy_attach(irq,logger));
        assert(admit(0,1,irq,CIUKI_COM_BDA)==0 && !reads && !writes);
        uint32_t g; assert(com_open(0,&g)==-EBUSY && !reads && !writes);
        assert(admit(1,2,irq,CIUKI_COM_BDA)==1 && !com_open(1,&g));
        uint8_t c=0x42; receive(&models[1],c); assert(com_transfer(1,g,&c,1,true)==1);
        interrupt(irq); assert(logger_calls==1 && models[1].used==0);
        interrupt(irq); assert(models[1].tx_used==1 && models[1].tx[0]==c);
        assert(!models[0].tx_used && !models[0].fcr && models[0].regs[3]==3);
        com_close(1,g);
    }
    reset(); make_model(0,0x3f8,CIUKI_COM_16550A); make_model(1,0x3e8,CIUKI_COM_16550A);
    assert(admit(0,1,4,CIUKI_COM_BDA)==0 && admit(1,3,4,CIUKI_COM_BDA)==2);
    uint32_t a,b; assert(!com_open(0,&a) && !com_open(2,&b));
    receive(&models[0],11); receive(&models[1],22); interrupt(4);
    uint8_t c; assert(com_transfer(0,a,&c,1,false)==1 && c==11);
    assert(com_transfer(2,b,&c,1,false)==1 && c==22);
    puts("PASS COM aggregate IRQ3/4 with logger and two native ports, logger registers/bytes untouched");
}
static void faults_and_abi(void)
{
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); assert(admit(0,2,3,CIUKI_COM_PNP)==1);
    uint32_t g; fail_alloc=true; assert(com_open(1,&g)==-ENOMEM); fail_alloc=false; assert(!com_open(1,&g));
    assert(com_wait(1,g,false,0,cancelled)==-EAGAIN);
    assert(com_wait(1,g,false,1,cancelled)==-ETIMEDOUT);
    cancel_wait=true; assert(com_wait(1,g,false,60000,cancelled)==-EINTR); cancel_wait=false;
    struct ciuki_com_line l=default_line(); l.baud=12345;
    assert(com_control(1,g,COM_SET_LINE,&l,sizeof(l),true)==-EINVAL);
    l=default_line(); assert(com_control(1,g,COM_SET_LINE,&l,sizeof(l),false)==-EACCES);
    assert(com_control(1,g,COM_SET_LINE,&l,sizeof(l)-1,true)==-EINVAL);
    l.version=2; assert(com_control(1,g,COM_SET_LINE,&l,sizeof(l),true)==-EINVAL); l.version=1;
    unsigned before_config=fifo_reset_writes;
    for (unsigned parity=0;parity<=4;parity++) for (unsigned bits=5;bits<=8;bits++) {
        l.parity=parity; l.data_bits=bits; l.stop_bits=2;
        assert(!com_control(1,g,COM_SET_LINE,&l,sizeof(l),true));
        unsigned expected=bits-5 | 4 | (parity ? 8 | ((parity-1)<<4) : 0);
        assert(models[0].regs[3]==expected);
        assert(fifo_reset_writes==before_config);
    }
    struct ciuki_com_modem modem={1,sizeof(modem),CIUKI_COM_DTR|CIUKI_COM_BREAK,0};
    assert(!com_control(1,g,COM_SET_MODEM,&modem,sizeof(modem),true));
    assert(models[0].regs[4]==9 && (models[0].regs[3]&0x40));
    models[0].modem=0x93; interrupt(3);
    struct ciuki_com_status s={.version=1,.size=sizeof(s)};
    assert(!com_control(1,g,COM_GET_STATUS,&s,sizeof(s),false) && s.modem==0x93);
    ports[1].status.errors=14;
    assert(!com_control(1,g,COM_CLEAR_ERRORS,&s,sizeof(s),false) && s.errors==14);
    assert(!com_control(1,g,COM_GET_STATUS,&s,sizeof(s),false) && !s.errors);
    assert(com_control(1,g,0,0,0,true)==-ENOTTY);
    uint8_t c=1; assert(com_transfer(1,g,&c,1,true)==1);
    assert(com_control(1,g,COM_SET_LINE,&l,sizeof(l),true)==-EBUSY); interrupt(3);
    models[0].stuck=true; com_close(1,g); assert(com_open(1,&g)==-ENODEV);
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); models[0].fcr=0xc1;
    assert(admit(0,2,3,CIUKI_COM_BDA)==1 && (ports[1].status.flags&CIUKI_COM_QUARANTINED) && models[0].fcr==0xc1);
    reset(); make_model(0,0x2f8,CIUKI_COM_16750); models[0].clone64=true;
    assert(admit(0,2,3,CIUKI_COM_BDA)==1 && ports[1].status.chip==CIUKI_COM_16550A && ports[1].status.fifo_depth==16);
    reset(); make_model(0,0x2f8,CIUKI_COM_16650); models[0].depth_override=16;
    assert(admit(0,2,3,CIUKI_COM_BDA)==1 && ports[1].status.chip==CIUKI_COM_16550A && ports[1].status.fifo_depth==16);
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); models[0].absent=true;
    assert(admit(0,2,3,CIUKI_COM_BDA)==1 && !ports[1].status.flags);
    assert(claim_count==2 && claims[0].state==RS_RELEASED && claims[1].state==RS_RELEASED);
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); fail_activation=true;
    assert(admit(0,2,3,CIUKI_COM_BDA)==1 && !ports[1].status.flags && !reads && !writes);
    assert(claim_count==2 && claims[0].state==RS_RELEASED && claims[1].state==RS_RELEASED);
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); models[0].bad_divisor=true;
    assert(admit(0,2,3,CIUKI_COM_BDA)==1 && (ports[1].status.flags&CIUKI_COM_QUARANTINED) && models[0].divisor[0]==3 && models[0].regs[3]==3);
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A);
    assert(registry_claim(RES_IRQ,3,4,"other-device",false)>=0);
    assert(admit(0,2,3,CIUKI_COM_BDA)==1 && !ports[1].status.flags && !reads && !writes);
    assert(claims[1].state==RS_RELEASED && ports[1].claim<0);
    reset(); make_model(0,0x2f8,CIUKI_COM_16650); models[0].efr=0xd0;
    assert(admit(0,2,3,CIUKI_COM_BDA)==1 && models[0].efr==0xd0 && !com_open(1,&g) && !models[0].efr);
    com_close(1,g);
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); assert(admit(0,2,3,CIUKI_COM_BDA)==1 && !com_open(1,&g));
    /* fx-w32wake round 3: a work ring that refuses every entry no longer
     * costs the port (before: "IRQ continuation unavailable", quarantine). */
    ring_fill(); receive(&models[0],1); interrupt(3);
    assert((ports[1].status.flags&(CIUKI_COM_READY|CIUKI_COM_QUARANTINED))==CIUKI_COM_READY);
    assert(ports[1].status.rx_queued==1 && !ports[1].deferred && models[0].regs[1]==ports[1].ier);
    ring_release();
    com_close(1,g);
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); assert(admit(0,2,3,CIUKI_COM_BDA)==1 && !com_open(1,&g));
    registry_quarantine(ports[1].claim,ports[1].claim_generation);
    unsigned before=writes;
    assert(com_transfer(1,g,&c,1,true)==-ENODEV && writes==before);
    struct ciuki_com_status revoked; assert(com_snapshot(1,&revoked,0) && (revoked.flags&CIUKI_COM_QUARANTINED));
    com_close(1,g); assert(com_open(1,&g)==-ENODEV);
    puts("PASS COM ABI validation, modem/break, rights, timeouts/cancellation, faults, clone fallback and quarantine");
}
/* Exercise the production queues, IRQ gating and hysteresis, not app polling. */
static void flow_control(void)
{
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); assert(admit(0,2,3,CIUKI_COM_PNP)==1);
    uint32_t g; assert(!com_open(1,&g));
    struct ciuki_com_modem m={1,sizeof(m),CIUKI_COM_DTR|CIUKI_COM_RTS_CTS,0};
    assert(!com_control(1,g,COM_SET_MODEM,&m,sizeof(m),true));
    assert(models[0].regs[4]&2);
    uint8_t data[1024], got[1024]; for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)i;
    unsigned start=models[0].tx_used;
    assert(com_transfer(1,g,data,sizeof(data),true)==sizeof(data));
    interrupt(3); assert(ports[1].status.tx_queued==1024 && models[0].tx_used==start && !(ports[1].ier&2));
    models[0].modem=0x11; interrupt(3); /* CTS rises: modem IRQ restarts THRE */
    assert(ports[1].status.tx_queued<1024);
    models[0].modem=1; interrupt(3); /* drops between two queued chunks */
    unsigned left=ports[1].status.tx_queued, sent=models[0].tx_used;
    interrupt(3); assert(ports[1].status.tx_queued==left && models[0].tx_used==sent);
    models[0].modem=0x11;
    struct ciuki_com_status status={.version=1,.size=sizeof(status)};
    assert(!com_control(1,g,COM_GET_STATUS,&status,sizeof(status),false));
    assert(ports[1].ier&2); /* status polling may acknowledge the CTS delta */
    interrupt(3);
    for (unsigned i=0;i<200 && ports[1].status.tx_queued;i++) interrupt(3);
    assert(!ports[1].status.tx_queued && models[0].tx_used-start==sizeof(data));
    assert(!memcmp(models[0].tx+start,data,sizeof(data)));
    /* Fill the input queue through real hardware/IRQ reads, then drain it. */
    for (unsigned i=0;i<800;i++) { receive(&models[0],(uint8_t)i); interrupt(3); }
    assert(!(models[0].regs[4]&2));
    assert(com_transfer(1,g,got,200,false)==200 && !(models[0].regs[4]&2));
    m.outputs=CIUKI_COM_RTS_CTS|CIUKI_COM_RTS; /* DTR change cannot release RTS early */
    assert(!com_control(1,g,COM_SET_MODEM,&m,sizeof(m),true) && !(models[0].regs[4]&2));
    assert(com_transfer(1,g,got,88,false)==88 && !(models[0].regs[4]&2));
    assert(com_transfer(1,g,got,1,false)==1 && (models[0].regs[4]&2));
    /* Disabling flow resumes output even with CTS low; close resets policy. */
    models[0].modem=0; assert(com_transfer(1,g,data,32,true)==32);
    m.outputs=CIUKI_COM_DTR|CIUKI_COM_RTS;
    assert(!com_control(1,g,COM_SET_MODEM,&m,sizeof(m),true));
    for (unsigned i=0;i<8 && ports[1].status.tx_queued;i++) interrupt(3);
    assert(!ports[1].status.tx_queued);
    com_close(1,g); assert(!com_open(1,&g) && !ports[1].rts_cts); com_close(1,g);
    puts("PASS COM CTS pause/resume preserves bytes, RTS hysteresis and lease reset");
}
static void aggregate_budget(void)
{
    reset(); uint32_t generations[8]; uint8_t data[32]; memset(data,0x65,sizeof(data));
    for (unsigned i=0;i<8;i++) {
        make_model(i,0x1000+i*8,CIUKI_COM_16650);
        assert(admit(i,i+1,4,CIUKI_COM_PNP)==(int)i && !com_open(i,&generations[i]));
        assert(com_transfer(i,generations[i],data,sizeof(data),true)==sizeof(data));
        for (unsigned k=0;k<32;k++) receive(&models[i],(uint8_t)k);
    }
    interrupt(4);
    for (unsigned i=0;i<8;i++) assert(ports[i].status.rx_queued==32 && ports[i].status.transmitted==16);
    interrupt(4);
    for (unsigned i=0;i<8;i++) assert(ports[i].status.transmitted==32);
    receive(&models[0],0x44);
    struct trap_frame tf={.vector=0x24}; handlers[4](&tf);
    assert(ports[0].deferred); com_close(0,generations[0]);
    uint32_t next; assert(com_open(0,&next)==-EBUSY); drain_work();
    assert(!com_open(0,&next) && next!=generations[0] && !ports[0].status.rx_queued);
    puts("PASS COM eight-port aggregate <=170 register accesses per hard IRQ, full-duplex progress and stale deferred-close isolation");
}
/* fx-w32wake round 3: the continuation of a serviced interrupt cannot be
 * refused. service() masks the UART (IER=0) and leaves the drain and the
 * re-arm to service_deferred; that was a ring entry (kwork_queue), and a
 * full device work ring at one interrupt quarantined the port: a serial
 * mouse's held buttons were released and the mouse was gone until the next
 * boot. Every step below runs with the ring refusing further entries; on
 * the production queue (com_work_test.c) that is its 64 slots really full. */
static unsigned continuation_turn(void)
{
    /* Worker turns until the port's continuation has run once; returns the
     * ring entries that went before it (never more than one: work.h). */
    unsigned before=ring_ran;
    for (unsigned n=0;n<3;n++) { unsigned seen=ring_ran; assert(work_turn()); if (ring_ran==seen) return seen-before; }
    assert(!"the continuation waited behind more than one ring entry"); return 0;
}
static void continuation_ring_full(void)
{
    struct trap_frame tf={.vector=0x24}; const char *why=0;
    /* 1. A Microsoft serial mouse on COM1. The packet is decoded in the
     * interrupt; the port stays READY with its re-arm latched. */
    reset(); make_model(0,0x3f8,CIUKI_COM_16550A); assert(admit(0,1,4,CIUKI_COM_BDA)==0);
    assert(!com_mouse_attach(0,CIUKI_SERIAL_MOUSE_MICROSOFT,&why));
    serial_buttons=serial_packets=0;
    ring_fill();
    receive(&models[0],0x60); receive(&models[0],1); receive(&models[0],2);      /* left button down, 1 right, 2 down */
    models[0].timed_out=true; handlers[4](&tf);
    assert(serial_buttons==1 && serial_packets==2);
    assert((ports[0].status.flags&(CIUKI_COM_READY|CIUKI_COM_QUARANTINED))==CIUKI_COM_READY);
    assert(ports[0].deferred && continuation[0].raised && !models[0].regs[1]);   /* masked until the thread re-arms it */
    /* The release arrives while the UART is masked: no interrupt serves it,
     * the continuation drains it. It is the last packet of the gesture. */
    receive(&models[0],0x40); receive(&models[0],0); receive(&models[0],0);
    handlers[4](&tf); assert(serial_buttons==1);                                 /* deferred: the interrupt path does nothing */
    assert(continuation_turn()==0);                                              /* the worker's next turn, ring still full */
    assert(!serial_buttons && !ports[0].deferred && !continuation[0].raised);
    assert(ports[0].ier && models[0].regs[1]==ports[0].ier);                     /* re-armed */
    /* The port lives on: the next packet's interrupt is served as before. */
    receive(&models[0],0x60); receive(&models[0],3); receive(&models[0],0);
    handlers[4](&tf);
    assert(serial_buttons==1 && serial_packets==3 && ports[0].deferred && continuation[0].raised);
#ifdef COM_PRODUCTION_WORK
    assert(continuation_turn()==1);          /* one entry that waited through the first latch turn goes first */
#else
    assert(continuation_turn()==0);
#endif
    assert(!ports[0].deferred && models[0].regs[1]==ports[0].ier);
    ring_release();
    com_mouse_detach(0); assert(!serial_buttons);
    serial_packets=0;                        /* the harness's counters, as the later cases expect them */

    /* 2. A 32-byte burst on an open port: 8 in the interrupt, 16 in the
     * continuation, which raises its own latch for the rest (a new turn:
     * the bit was cleared before the callback). That second request was a
     * ring entry too ("RX continuation unavailable"). */
    uint32_t g;
    reset(); make_model(0,0x3f8,CIUKI_COM_16650); assert(admit(0,1,4,CIUKI_COM_BDA)==0 && !com_open(0,&g));
    ring_fill();
    for (unsigned k=0;k<32;k++) receive(&models[0],(uint8_t)(0x80+k));
    models[0].timed_out=true; handlers[4](&tf);
    assert(ports[0].status.rx_queued==8 && ports[0].deferred && continuation[0].raised && !models[0].regs[1]);
    assert(continuation_turn()==0);
    assert(ports[0].status.rx_queued==24 && ports[0].deferred && continuation[0].raised && !models[0].regs[1]);
    assert((ports[0].status.flags&(CIUKI_COM_READY|CIUKI_COM_QUARANTINED))==CIUKI_COM_READY);
#ifdef COM_PRODUCTION_WORK
    assert(continuation_turn()==1);
#else
    assert(continuation_turn()==0);
#endif
    assert(ports[0].status.rx_queued==32 && !ports[0].deferred && !continuation[0].raised && models[0].regs[1]==ports[0].ier);
    uint8_t burst[32]; assert(com_transfer(0,g,burst,sizeof(burst),false)==32);
    for (unsigned k=0;k<32;k++) assert(burst[k]==0x80+k);
    /* 3. A close while the continuation is latched: the port is busy until
     * the worker has run it, then opens with a new generation and no data. */
    receive(&models[0],0x44); models[0].timed_out=true; handlers[4](&tf);
    assert(ports[0].deferred && continuation[0].raised);
    com_close(0,g);
    uint32_t next; assert(com_open(0,&next)==-EBUSY);
    (void)continuation_turn();
    assert(!ports[0].deferred && !com_open(0,&next) && next!=g && !ports[0].status.rx_queued);
    com_close(0,next);
    ring_release();
    puts("PASS COM fx-w32wake round 3 continuation latch (work ring refusing every entry: serial mouse packet and "
         "release, 32-byte burst with the continuation's own re-raise, close while latched; no port quarantined)");
}
static void discovery(void)
{
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A);
    assert(admit(0,2,3,CIUKI_COM_BDA)==1);
    unsigned prior=writes; assert(com_pnp_assigned("PNP0501",0x2f8,8,4)==1);
    assert(writes==prior && ports[1].status.irq==4 && ports[1].status.number==2);
    uint32_t assigned; assert(!com_open(1,&assigned)); receive(&models[0],0x43); interrupt(4);
    uint8_t assigned_byte; assert(com_transfer(1,assigned,&assigned_byte,1,false)==1 && assigned_byte==0x43);
    reset(); make_model(0,0x2f8,CIUKI_COM_16450); uint16_t bda[]={0,0x2f8,0xffff,0x2f8};
    com_bda_discover(bda); assert(!ports[0].present && ports[1].present && !ports[2].present && !ports[3].present);
    unsigned before=writes;
    assert(com_pnp_assigned("PNP0501",0x2f8,8,3)==1 && writes==before);
    assert(com_pnp_assigned("PNP0501",0x2fc,8,3)==-EBUSY && writes==before);
    assert(com_pnp_assigned("PNP0400",0x378,8,7)==-EINVAL);
    struct com_resource r={0,0x1234,0,CIUKI_COM_BDA,1843200,1,false};
    assert(com_admit(&r,&io)==0 && !ports[0].status.flags && writes==before);
    r.base=0xfffc; assert(com_admit(&r,&io)==-EINVAL); r.base=0x3f8; r.stride=4;
    assert(com_admit(&r,&io)==-EINVAL); r.stride=1; r.clock=0; assert(com_admit(&r,&io)==-EINVAL);
    make_model(1,0x1234,CIUKI_COM_16550A);
    assert(com_pnp_assigned("PNP0501",0x1234,8,3)==0 && (ports[0].status.flags&CIUKI_COM_READY) && ports[0].status.number==1);
    reset(); for (unsigned i=0;i<4;i++) make_model(i,0x1000+i*8,CIUKI_COM_16550A);
    struct pci_func pci={.vendor=0x1415,.device=0x9501,.class_code=7,.irq_line=11,.irq_pin=1,.command=1,.bar={0x1001}};
    com_pci_discover(&pci); assert(chain_count==4);
    for (unsigned i=0;i<4;i++) assert(ports[i].status.flags==CIUKI_COM_READY && ports[i].resource.origin==CIUKI_COM_PCI);
    uint32_t g; assert(!com_open(2,&g)); receive(&models[2],0x55);
    for (unsigned i=0;i<chain_count;i++) (void)chain[i](11,chain_names[i]); drain_work();
    uint8_t c; assert(com_transfer(2,g,&c,1,false)==1 && c==0x55);
    reset(); pci.irq_pin=0; com_pci_discover(&pci); assert(!writes && ports[0].present && !ports[0].status.flags);
    reset(); pci.irq_pin=1; pci.sub_vendor=0x131f; com_pci_discover(&pci); assert(!writes && !ports[0].present);
    for (unsigned id=2;id<=4;id++) {
        reset(); unsigned count=1u<<(id-2);
        for (unsigned i=0;i<count;i++) make_model(i,0x1000+i*8,CIUKI_COM_16550A);
        pci=(struct pci_func){.vendor=0x1b36,.device=id,.class_code=7,.subclass=id==2 ? 0 : 2,
            .irq_line=11,.irq_pin=1,.command=1,.bar={0x1001}};
        com_pci_discover(&pci); assert(chain_count==count);
        for (unsigned i=0;i<count;i++) assert(ports[i].status.flags==CIUKI_COM_READY);
    }
    printf("PASS COM BDA/PnP/PCI resource validation, qualified shared PCI, metadata=%zu open_queues=%u bytes\n",sizeof(ports),2*CIUKI_COM_QUEUE);
}
static void wait_receive(void) { receive(&models[0],0x77); interrupt(3); }
static void native(void)
{
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); assert(admit(0,2,3,CIUKI_COM_BDA)==1);
    struct px_node node={.kind=PX_COM,.drive=1};
    struct file_description d={.node=&node,.flags=O_RDWR,.references=1,.object={user_retain,user_release,false}};
    user_description=&d; user_process.memory=&user_memory; user_process.pid=42; user_thread.process=&user_process;
    assert(com_device_open(&d,O_RDWR|O_APPEND)==-EINVAL && !d.com_generation);
    assert(!com_device_open(&d,O_RDWR));
    assert(com_rw_user(&d,0x1000,1,false)==-EAGAIN);
    user_fault=true; unsigned before=writes;
    assert(com_rw_user(&d,0x1000,1,true)==-EFAULT && writes==before);
    assert(com_devctl(&user_process,5,COM_SET_LINE,0x1000,sizeof(struct ciuki_com_line))==-EFAULT && writes==before);
    user_fault=false;
    struct ciuki_com_line line=default_line(); line.read_timeout_ms=30;
    memcpy(user_bytes,&line,sizeof(line));
    assert(!com_devctl(&user_process,5,COM_SET_LINE,0x1000,sizeof(line)));
    assert(com_rw_user(&d,0x1000,1,false)==-ETIMEDOUT);
    wait_hook=wait_receive; assert(com_rw_user(&d,0x1000,1,false)==1 && user_bytes[0]==0x77); wait_hook=0;
    user_signal=true; assert(com_rw_user(&d,0x1000,1,true)==-EINTR); user_signal=false;
    d.flags=O_RDONLY; assert(com_rw_user(&d,0x1000,1,true)==-EBADF);
    memcpy(user_bytes,&line,sizeof(line)); assert(com_devctl(&user_process,5,COM_SET_LINE,0x1000,sizeof(line))==-EACCES);
    d.flags=O_WRONLY; assert(com_rw_user(&d,0x1000,1,false)==-EBADF); d.flags=O_RDWR|O_NONBLOCK;
    memset(user_bytes,0x61,sizeof(user_bytes)); assert(com_rw_user(&d,0x1000,1500,true)==1024);
    assert(com_rw_user(&d,0x1000,1,true)==-EAGAIN);
    while (ports[1].status.tx_queued) interrupt(3);
    struct ciuki_com_status s={.version=1,.size=sizeof(s)}; memcpy(user_bytes,&s,sizeof(s));
    assert(!com_devctl(&user_process,5,COM_GET_STATUS,0x1000,sizeof(s)));
    memcpy(&s,user_bytes,sizeof(s)); assert(s.transmitted==1024 && s.generation==d.com_generation);
    ports[1].status.errors=14;s=(struct ciuki_com_status){.version=1,.size=sizeof(s)};
    memcpy(user_bytes,&s,sizeof(s));user_read_only=true;
    assert(com_devctl(&user_process,5,COM_CLEAR_ERRORS,0x1000,sizeof(s))==-EFAULT && ports[1].status.errors==14);
    user_read_only=false;
    assert(!com_devctl(&user_process,5,COM_CLEAR_ERRORS,0x1000,sizeof(s)) && !ports[1].status.errors);
    memcpy(&s,user_bytes,sizeof(s));assert(s.errors==14 && !user_pins);
    struct ciuki_com_owner owner={1,sizeof(owner),0,0,0,0}; memcpy(user_bytes,&owner,sizeof(owner));
    assert(!com_devctl(&user_process,5,COM_GET_OWNER,0x1000,sizeof(owner)));
    memcpy(&owner,user_bytes,sizeof(owner)); assert(owner.kind==CIUKI_COM_OWNER_NATIVE && owner.id==42 && owner.generation==d.com_generation);
    struct ciuki_com_mouse mouse={1,sizeof(mouse),CIUKI_SERIAL_MOUSE_LOGITECH,0};
    memcpy(user_bytes,&mouse,sizeof(mouse));
    unsigned mouse_writes=writes;
    security_fixture_identity(&user_process,1001,1,false,0);
    assert(com_devctl(&user_process,5,COM_SET_MOUSE,0x1000,sizeof(mouse))==-EPERM && writes==mouse_writes);
    security_fixture_identity(&user_process,501,1,false,0);
    assert(com_devctl(&user_process,5,COM_SET_MOUSE,0x1000,sizeof(mouse))==-EPERM && writes==mouse_writes);
    security_fixture_identity(&user_process,500,1,true,0);
    assert(!com_devctl(&user_process,5,COM_SET_MOUSE,0x1000,sizeof(mouse)));
    mouse.protocol=0; memcpy(user_bytes,&mouse,sizeof(mouse));
    assert(!com_devctl(&user_process,5,COM_SET_MOUSE,0x1000,sizeof(mouse)));
    assert(com_devctl(&user_process,6,COM_GET_STATUS,0x1000,sizeof(s))==-EBADF);
    assert(!user_pins && d.references==1 && !user_thread.cleanup && allocations==1);
    struct ciuki_com_modem outputs={1,sizeof(outputs),CIUKI_COM_BREAK,0};
    assert(!com_control(1,d.com_generation,COM_SET_MODEM,&outputs,sizeof(outputs),true));
    com_device_close(&d); assert(!d.com_generation && !allocations); com_device_close(&d);
    assert(!com_device_open(&d,O_RDWR) && models[0].regs[3]==3); com_device_close(&d);
    puts("PASS COM native checked buffers/pins, short I/O, rights, devctl, finite waits, signal cancellation and cleanup");
}
static int ppp_request_at(unsigned operation,const void *record,unsigned record_bytes,uint32_t address,unsigned bytes)
{
    assert(record_bytes<=sizeof(user_bytes)); memset(user_bytes,0xa5,sizeof(user_bytes));
    memcpy(user_bytes,record,record_bytes);
    int e=com_devctl(&user_process,5,operation,address,bytes);
    assert(!user_pins && user_description->references==1 && allocations==1);
    assert(user_thread.cleanup==ppp_outer_cleanup && user_thread.operation==&ppp_outer_value);
    assert(!ppp_wipe_object && !ppp_wipe_record && !ppp_wipe_bytes);
    return e;
}
static int ppp_request(unsigned operation,const void *record,unsigned bytes)
{ return ppp_request_at(operation,record,bytes,0x1000,bytes); }
static void ppp_blocked(unsigned operation,const void *record,unsigned record_bytes,
    uint32_t address,unsigned bytes,int error,bool reaches_pin)
{
    unsigned inits=ppp_init_calls, calls=ppp_control_calls, closes=ppp_detach_calls;
    unsigned pins=user_pin_calls, copies=user_copyin_calls, outs=user_copyout_calls, uart=writes;
    assert(ppp_request_at(operation,record,record_bytes,address,bytes)==error);
    assert(ppp_init_calls==inits && ppp_control_calls==calls && ppp_detach_calls==closes && writes==uart);
    if (!reaches_pin) assert(user_pin_calls==pins && user_copyin_calls==copies);
    assert(user_copyout_calls==outs);
}
static void ppp_native(void)
{
    reset(); make_model(0,0x3f8,CIUKI_COM_16550A); assert(admit(0,1,4,CIUKI_COM_BDA)==0);
    struct px_node node={.kind=PX_COM,.drive=0};
    struct file_description d={.node=&node,.flags=O_RDWR,.references=1,.object={user_retain,user_release,false}};
    user_description=&d; user_process.memory=&user_memory; user_process.pid=42; user_process.state=PROC_LIVE;
    security_fixture_identity(&user_process,1000,1,false,0); user_thread.process=&user_process;
    user_thread.cleanup=ppp_outer_cleanup; user_thread.operation=&ppp_outer_value;
    user_fault=user_signal=user_read_only=user_pin_fault=user_copyin_fault=user_copyout_fault=user_retire_on_copy=false;
    ppp_init_calls=ppp_control_calls=ppp_detach_calls=ppp_detached=0; ppp_init_error=ppp_control_error=0;
    ppp_owner=0; ppp_testing=true; assert(!com_device_open(&d,O_RDWR));
    struct ciuki_ppp_config config={.version=CIUKI_PPP_VERSION,.size=sizeof(config),
        .flags=CIUKI_PPP_DEFAULT_ROUTE|CIUKI_PPP_PEER_DNS,.authentication=CIUKI_PPP_AUTH_CHAP,
        .username="native account",.password="private copied password"};
    struct ciuki_ppp_status status={.version=CIUKI_PPP_VERSION,.size=sizeof(status)};
    struct ciuki_ppp_data data={.version=CIUKI_PPP_VERSION,.size=sizeof(data)};
    static const unsigned operations[]={COM_PPP_START,COM_PPP_STATUS,COM_PPP_INPUT,COM_PPP_OUTPUT,COM_PPP_STOP};
    for (unsigned i=0;i<sizeof(operations)/sizeof(*operations);i++) {
        unsigned op=operations[i], bytes=op==COM_PPP_START ? sizeof(config) :
            op==COM_PPP_STATUS || op==COM_PPP_STOP ? sizeof(status) : sizeof(data);
        const void *record=op==COM_PPP_START ? (const void *)&config :
            op==COM_PPP_STATUS || op==COM_PPP_STOP ? (const void *)&status : (const void *)&data;
        d.flags=O_RDONLY; ppp_blocked(op,record,bytes,0x1000,bytes,-EBADF,false);
        d.flags=O_WRONLY; ppp_blocked(op,record,bytes,0x1000,bytes,-EBADF,false); d.flags=O_RDWR;
        g_boot.flags=CBI_F_SAFE_MODE; ppp_blocked(op,record,bytes,0x1000,bytes,-ENETDOWN,false); g_boot.flags=0;
        ppp_blocked(op,record,bytes,0x1000,bytes-1,-EINVAL,false);
        ppp_blocked(op,record,bytes,0x1000,bytes+1,-EINVAL,false);
        security_fixture_identity(&user_process,1000,0,false,0);
        ppp_blocked(op,record,bytes,0x1000,bytes,-EACCES,false);
        security_fixture_identity(&user_process,1000,1,false,0);
        struct security_subject *live=user_process.subject; user_process.subject=0;
        ppp_blocked(op,record,bytes,0x1000,bytes,-EACCES,false); user_process.subject=live;
    }
    unsigned before=ppp_control_calls;
    assert(com_devctl(&user_process,6,COM_PPP_START,0x1000,sizeof(config))==-EBADF);
    node.kind=PX_FILE; assert(com_devctl(&user_process,5,COM_PPP_START,0x1000,sizeof(config))==-EBADF); node.kind=PX_COM;
    assert(ppp_control_calls==before && !ppp_init_calls);
    fail_alloc=true; ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-ENOMEM,false); fail_alloc=false;
    ppp_blocked(COM_PPP_START,&config,sizeof(config),0,sizeof(config),-EFAULT,true);
    ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1fff,sizeof(config),-EFAULT,true);
    ppp_blocked(COM_PPP_START,&config,sizeof(config),0xfffffff0u,sizeof(config),-EFAULT,true);
    user_pin_fault=true; ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-EFAULT,true); user_pin_fault=false;
    user_read_only=true; ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-EFAULT,true); user_read_only=false;
    unsigned unpins=user_unpin_calls, wipes=ppp_wipes;
    user_copyin_fault=true; ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-EFAULT,true); user_copyin_fault=false;
    assert(user_unpin_calls==unpins+1 && ppp_wipes==wipes+1);
    user_signal=true; ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-EINTR,true); user_signal=false;
    user_process.state=PROC_STOPPING;
    ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-EINTR,true); user_process.state=PROC_LIVE;
    struct security_subject *live=user_process.subject; user_retire_on_copy=true;
    ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-EINTR,true);
    user_retire_on_copy=false; user_process.subject=live;
    ppp_init_error=-ENETDOWN; before=ppp_control_calls;
    assert(ppp_request(COM_PPP_START,&config,sizeof(config))==-ENETDOWN && ppp_control_calls==before); ppp_init_error=0;
    ppp_control_error=-EIO; unsigned outs=user_copyout_calls;
    assert(ppp_request(COM_PPP_START,&config,sizeof(config))==-EIO && !ppp_owner && user_copyout_calls==outs); ppp_control_error=0;
    uint32_t generation=d.com_generation; d.com_generation=generation+1;
    ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-ENODEV,false); d.com_generation=generation;

    /* The native layer must copy the complete configuration, retain the
     * exclusive description and return the backend generation through a pin. */
    assert(!ppp_request(COM_PPP_START,&config,sizeof(config)) && user_pin_write && ppp_owner==&d);
    assert(!memcmp(&ppp_config_seen,&config,sizeof(config)));
    memcpy(&config,user_bytes,sizeof(config)); assert(config.token==ppp_token && config.token);
    status.token=data.token=config.token;
    assert(!ppp_request(COM_PPP_STATUS,&status,sizeof(status)) && user_pin_write);
    memcpy(&status,user_bytes,sizeof(status));
    assert(status.state==CIUKI_PPP_CONNECTED && status.peer==0x0100000au && status.address==0x0200000au);
    assert(status.received==0x100000002ull && status.transmitted==0x200000003ull);
    data.length=CIUKI_PPP_CHUNK;
    for (unsigned i=0;i<data.length;i++) data.data[i]=(uint8_t)(i*37u);
    user_read_only=true; outs=user_copyout_calls;
    assert(!ppp_request(COM_PPP_INPUT,&data,sizeof(data)) && !user_pin_write && user_copyout_calls==outs);
    assert(!memcmp(&ppp_input_seen,&data,sizeof(data)) && !memcmp(user_bytes,&data,sizeof(data))); user_read_only=false;
    data.length=0;
    assert(!ppp_request(COM_PPP_OUTPUT,&data,sizeof(data)) && user_pin_write);
    memcpy(&data,user_bytes,sizeof(data));
    static const uint8_t framed[]={0x7e,0,0x7d,0x23,0xff,0x7e};
    assert(data.length==sizeof(framed) && !memcmp(data.data,framed,sizeof(framed)));
    status.state=CIUKI_PPP_IDLE; user_copyout_fault=true; before=ppp_control_calls; unpins=user_unpin_calls;
    assert(ppp_request(COM_PPP_STATUS,&status,sizeof(status))==-EFAULT);
    assert(ppp_control_calls==before+1 && user_unpin_calls==unpins+1 && !memcmp(user_bytes,&status,sizeof(status)));
    user_copyout_fault=false; ppp_control_error=-EIO; outs=user_copyout_calls;
    assert(ppp_request(COM_PPP_OUTPUT,&data,sizeof(data))==-EIO && user_copyout_calls==outs); ppp_control_error=0;
    status.token++; assert(ppp_request(COM_PPP_STATUS,&status,sizeof(status))==-ENODEV); status.token--;
    assert(!ppp_request(COM_PPP_STOP,&status,sizeof(status)) && !ppp_owner);
    memcpy(&status,user_bytes,sizeof(status)); assert(status.state==CIUKI_PPP_CLOSING);

    /* A successful START whose final copyout faults still belongs to the
     * retained description; final close must detach that exact owner. */
    config.token=0; user_copyout_fault=true;
    assert(ppp_request(COM_PPP_START,&config,sizeof(config))==-EFAULT && ppp_owner==&d); user_copyout_fault=false;
    before=ppp_detach_calls; com_device_close(&d);
    assert(ppp_detach_calls==before+1 && ppp_detached==1 && !ppp_owner && !d.com_generation && !allocations);
    com_device_close(&d); assert(ppp_detach_calls==before+1);

    /* A stale description must neither enter PPP nor close a replacement COM
     * lease; detach is owner keyed even when a new owner uses the same port. */
    assert(!com_device_open(&d,O_RDWR)); generation=d.com_generation; com_close(0,generation);
    struct file_description replacement={.node=&node,.flags=O_RDWR,.references=1,.object={user_retain,user_release,false}};
    assert(!com_device_open(&replacement,O_RDWR) && replacement.com_generation!=generation);
    ppp_blocked(COM_PPP_START,&config,sizeof(config),0x1000,sizeof(config),-ENODEV,false);
    user_description=&replacement; assert(!ppp_request(COM_PPP_START,&config,sizeof(config)) && ppp_owner==&replacement);
    com_device_close(&d); struct ciuki_com_owner owner;
    assert(ppp_owner==&replacement && !d.com_generation && com_owner_snapshot(0,&owner) && owner.generation==replacement.com_generation);
    com_device_close(&replacement); assert(!ppp_owner && ppp_detached==2 && !allocations);
    assert(!user_pins && user_thread.cleanup==ppp_outer_cleanup && user_thread.operation==&ppp_outer_value);
    user_thread.cleanup=0; user_thread.operation=0; user_description=0; ppp_testing=false;
    puts("PASS COM PPP native fd/credential/generation checks, copied pinned records, backend errors, nested cleanup and final detach");
}
static void peripheral_leases(void)
{
    reset(); make_model(0,0x3f8,CIUKI_COM_16550A); assert(admit(0,1,4,CIUKI_COM_BDA)==0);
    uint32_t g=0, other=0; const char *why=0; struct ciuki_com_owner owner;
    assert(!com_lease_open(0,CIUKI_COM_OWNER_VM,7,&g,&why));
    ports[0].status.errors=0x1e;
    assert(com_vm_line_errors(0,g)==0x1e && com_vm_line_errors(0,g)==0);
    assert(com_owner_snapshot(0,&owner) && owner.kind==CIUKI_COM_OWNER_VM && owner.id==7);
    assert(com_open(0,&other)==-EBUSY);
    assert(com_lease_open(0,CIUKI_COM_OWNER_VM,8,&other,&why)==-EBUSY && strstr(why,"DOS VM"));
    assert(com_mouse_attach(0,CIUKI_SERIAL_MOUSE_MICROSOFT,&why)==-EBUSY);
    com_close(0,g); assert(!com_open(0,&other)); com_close(0,g);
    assert(com_owner_snapshot(0,&owner) && owner.generation==other); com_close(0,other);
    assert(!com_mouse_attach(0,CIUKI_SERIAL_MOUSE_MICROSOFT,&why));
    assert(com_owner_snapshot(0,&owner) && owner.kind==CIUKI_COM_OWNER_MOUSE);
    assert(com_open(0,&other)==-EBUSY);
    receive(&models[0],0x60); receive(&models[0],1); receive(&models[0],2); interrupt(4);
    assert(serial_buttons==1 && serial_packets==2);
    com_mouse_detach(0); assert(!serial_buttons);
    assert(!com_open(0,&g));
    struct ciuki_com_mouse m={1,sizeof(m),CIUKI_SERIAL_MOUSE_SYSTEMS,0};
    assert(com_control(0,g,COM_SET_MOUSE,&m,sizeof(m),false)==-EACCES);
    assert(!com_control(0,g,COM_SET_MOUSE,&m,sizeof(m),true));
    uint8_t c; assert(com_transfer(0,g,&c,1,false)==-EBUSY);
    com_close(0,g);
    struct ciuki_firmware_record r={.origin=CIUKI_FIRMWARE_ACPI,.state=CIUKI_FIRMWARE_ROUTING_UNQUALIFIED,
        .hid="PNP0501",.resource_count=2,.resources={{RES_PORT,0,0x3f8,0x400},{RES_IRQ,7,4,5}}};
    initialized=false; assert(com_firmware_assigned(&r)==-ENODEV); initialized=true;
    unsigned before=reads+writes; assert(com_firmware_assigned(&r)==0); assert(reads+writes==before);
    r.resources[1].flags=0; assert(com_firmware_assigned(&r)==-EINVAL);
    r.resources[1].flags=7; r.resources[0].start=0x100003f8ull; r.resources[0].end=r.resources[0].start+8;
    assert(com_firmware_assigned(&r)==-EINVAL && reads+writes==before);
    r.resources[0].start=0x3f8; r.resources[0].end=0x400; r.flags=CIUKI_FIRMWARE_TRUNCATED;
    assert(com_firmware_assigned(&r)==-EINVAL);
    r.flags=0; assert(!com_open(0,&g)); assert(com_firmware_assigned(&r)==-EBUSY); com_close(0,g);
    printf("COM peripheral leases, firmware routes and input: PASS\n");
}
/* fx-gap61 w32r2: WaitCommEvent history, SetCommMask, PurgeComm and
 * TransmitCommChar on the production driver (serial.sys semantics). */
static uint32_t event_generation;
static unsigned purge_flags;
static void event_receive(void) { receive(&models[0],0x41); interrupt(3); }
static void event_mask_change(void)
{
    struct ciuki_com_event m={1,sizeof(m),CIUKI_COM_EV_TXEMPTY,0,0,0};
    assert(!com_control(1,event_generation,COM_SET_EVENTS,&m,sizeof(m),true));
}
static void event_purge(void)
{
    struct ciuki_com_purge q={1,sizeof(q),purge_flags,0};
    assert(!com_control(1,event_generation,COM_PURGE,&q,sizeof(q),true));
}
static struct ciuki_com_event *fresh(struct ciuki_com_event *e) { e->epoch=0; return e; }
static void win32_comm_events(void)
{
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); assert(admit(0,2,3,CIUKI_COM_PNP)==1);
    uint32_t g; assert(!com_open(1,&g)); event_generation=g;
    struct ciuki_com_event e={1,sizeof(e),0,0,0,0};
    assert(com_wait_event(1,g,fresh(&e),0)==-EINVAL);                 /* no mask: nothing to wait for */
    struct ciuki_com_event m={1,sizeof(m),0x2000,0,0,0};
    assert(com_control(1,g,COM_SET_EVENTS,&m,sizeof(m),true)==-EINVAL);
    m.mask=CIUKI_COM_EV_RXCHAR|CIUKI_COM_EV_TXEMPTY|CIUKI_COM_EV_CTS|CIUKI_COM_EV_ERR|CIUKI_COM_EV_BREAK;
    assert(!com_control(1,g,COM_SET_EVENTS,&m,sizeof(m),true));
    assert(com_wait_event(1,g,fresh(&e),0)==-EAGAIN);
    e.timeout_ms=5; assert(com_control(1,g,COM_WAIT_EVENT,&e,sizeof(e),false)==-EINVAL); /* never blocks */
    e.timeout_ms=0; assert(com_control(1,g,COM_WAIT_EVENT,&e,sizeof(e),false)==-EAGAIN);
    receive(&models[0],0x41); interrupt(3);
    assert(!com_wait_event(1,g,fresh(&e),0) && e.events==CIUKI_COM_EV_RXCHAR);
    assert(com_wait_event(1,g,fresh(&e),0)==-EAGAIN);                 /* the history was consumed */
    e.timeout_ms=CIUKI_COM_WAIT_FOREVER; wait_hook=event_receive;
    assert(!com_wait_event(1,g,fresh(&e),cancelled) && e.events==CIUKI_COM_EV_RXCHAR);
    e.timeout_ms=30; wait_hook=0; assert(com_wait_event(1,g,fresh(&e),cancelled)==-ETIMEDOUT);
    cancel_wait=true; assert(com_wait_event(1,g,fresh(&e),cancelled)==-EINTR); cancel_wait=false;
    /* A bounded wait that timed out carries its epoch: a SetCommMask before
     * the re-issued wait ends that one at once with no events. */
    e.epoch=0; e.timeout_ms=30; assert(com_wait_event(1,g,&e,cancelled)==-ETIMEDOUT && e.epoch==ports[1].event_epoch);
    { uint32_t carried=e.epoch; struct ciuki_com_event again=m; again.events=again.timeout_ms=0;
      assert(!com_control(1,g,COM_SET_EVENTS,&again,sizeof(again),true));
      e.timeout_ms=CIUKI_COM_WAIT_FOREVER; e.epoch=carried;
      assert(!com_wait_event(1,g,&e,cancelled) && !e.events && e.epoch==carried); }
    /* SetCommMask during a wait ends it with no events. */
    e.timeout_ms=CIUKI_COM_WAIT_FOREVER; wait_hook=event_mask_change;
    assert(!com_wait_event(1,g,fresh(&e),0) && !e.events); wait_hook=0;
    receive(&models[0],0x42); interrupt(3);                    /* EV_RXCHAR is outside the new mask */
    e.timeout_ms=0; assert(com_wait_event(1,g,fresh(&e),0)==-EAGAIN);
    uint8_t data[8]="abcdefg"; unsigned start=models[0].tx_used;
    assert(com_transfer(1,g,data,7,true)==7);
    for (unsigned i=0;i<8 && ports[1].status.tx_queued;i++) interrupt(3);
    assert(!com_wait_event(1,g,fresh(&e),0) && e.events==CIUKI_COM_EV_TXEMPTY);
    /* Modem deltas and line status. */
    m.mask=CIUKI_COM_EV_CTS|CIUKI_COM_EV_DSR|CIUKI_COM_EV_RING|CIUKI_COM_EV_RLSD|CIUKI_COM_EV_ERR|CIUKI_COM_EV_BREAK;
    assert(!com_control(1,g,COM_SET_EVENTS,&m,sizeof(m),true));
    models[0].modem=0x11|0x22|0x08; interrupt(3);
    assert(!com_wait_event(1,g,fresh(&e),0) && e.events==(CIUKI_COM_EV_CTS|CIUKI_COM_EV_DSR|CIUKI_COM_EV_RLSD));
    models[0].modem=0x04; interrupt(3);
    assert(!com_wait_event(1,g,fresh(&e),0) && e.events==CIUKI_COM_EV_RING);
    models[0].error=0x10|0x04; receive(&models[0],0x43); interrupt(3);
    assert(!com_wait_event(1,g,fresh(&e),0) && e.events==(CIUKI_COM_EV_ERR|CIUKI_COM_EV_BREAK));
    /* PurgeComm: clear both queues and FIFOs; abort a pending read. */
    struct ciuki_com_purge q={1,sizeof(q),16,0};
    assert(com_control(1,g,COM_PURGE,&q,sizeof(q),true)==-EINVAL);
    for (unsigned i=0;i<5;i++) receive(&models[0],(uint8_t)('0'+i));
    interrupt(3); assert(ports[1].status.rx_queued>=5);
    m.mask=0; assert(!com_control(1,g,COM_SET_EVENTS,&m,sizeof(m),true));
    struct ciuki_com_modem flow={1,sizeof(flow),CIUKI_COM_DTR|CIUKI_COM_RTS_CTS,0};
    models[0].modem=0; assert(!com_control(1,g,COM_SET_MODEM,&flow,sizeof(flow),true)); /* CTS low holds output */
    assert(com_transfer(1,g,data,7,true)==7); interrupt(3); assert(ports[1].status.tx_queued==7);
    unsigned resets=fifo_reset_writes;
    q.flags=CIUKI_COM_PURGE_TXCLEAR|CIUKI_COM_PURGE_RXCLEAR;
    assert(!com_control(1,g,COM_PURGE,&q,sizeof(q),true));
    assert(!ports[1].status.tx_queued && !ports[1].status.rx_queued && fifo_reset_writes==resets+1);
    purge_flags=CIUKI_COM_PURGE_RXABORT; wait_hook=event_purge;
    assert(com_wait(1,g,false,30,cancelled)==-EINTR);          /* ERROR_OPERATION_ABORTED */
    purge_flags=CIUKI_COM_PURGE_TXABORT;
    assert(com_wait(1,g,false,30,cancelled)==-ETIMEDOUT);      /* a write abort leaves reads alone */
    wait_hook=0;
    /* TransmitCommChar: ahead of queued output, one at a time, writers only. */
    flow.outputs=CIUKI_COM_DTR|CIUKI_COM_RTS; assert(!com_control(1,g,COM_SET_MODEM,&flow,sizeof(flow),true));
    struct ciuki_com_immediate c={1,sizeof(c),'Z',0};
    assert(com_control(1,g,COM_IMMEDIATE,&c,sizeof(c),false)==-EACCES);
    c.character=256; assert(com_control(1,g,COM_IMMEDIATE,&c,sizeof(c),true)==-EINVAL); c.character='Z';
    start=models[0].tx_used; ports[1].ier&=~2u; wr(&ports[1],1,ports[1].ier);
    ports[1].status.tx_queued=0;
    for (unsigned k=0;k<7;k++) ports[1].queues[CIUKI_COM_QUEUE+(ports[1].tx_head+k)%CIUKI_COM_QUEUE]=data[k];
    ports[1].status.tx_queued=7;                               /* queued, THRE not yet enabled */
    assert(!com_control(1,g,COM_IMMEDIATE,&c,sizeof(c),true));
    assert(com_control(1,g,COM_IMMEDIATE,&c,sizeof(c),true)==-EBUSY);
    assert(!com_transmitter_idle(1,g));
    m.mask=CIUKI_COM_EV_TXEMPTY; assert(!com_control(1,g,COM_SET_EVENTS,&m,sizeof(m),true));
    for (unsigned i=0;i<8 && (ports[1].status.tx_queued || ports[1].immediate);i++) interrupt(3);
    assert(models[0].tx_used-start==8 && models[0].tx[start]=='Z' && !memcmp(models[0].tx+start+1,data,7));
    assert(!com_wait_event(1,g,fresh(&e),0) && e.events==CIUKI_COM_EV_TXEMPTY);
    /* fx-gap61 w32r3: DCB EvtChar raises EV_RXFLAG (serial.sys SET_CHARS); XON/XOFF are
     * stored and returned. Defaults of a new lease: event 0, XON 0x11, XOFF 0x13. */
    struct ciuki_com_chars ch={1,sizeof(ch),0,0,0,0};
    assert(!com_control(1,g,COM_GET_CHARS,&ch,sizeof(ch),false) && !ch.event_char && ch.xon_char==0x11 && ch.xoff_char==0x13);
    ch=(struct ciuki_com_chars){1,sizeof(ch),'!',0x21,0x22,0};
    assert(com_control(1,g,COM_SET_CHARS,&ch,sizeof(ch),false)==-EACCES);   /* COM_SET_CHARS::-EACCES */
    ch.xon_char=256; assert(com_control(1,g,COM_SET_CHARS,&ch,sizeof(ch),true)==-EINVAL); ch.xon_char=0x21;
    ch.reserved=1; assert(com_control(1,g,COM_SET_CHARS,&ch,sizeof(ch),true)==-EINVAL); ch.reserved=0;
    assert(!com_control(1,g,COM_SET_CHARS,&ch,sizeof(ch),true));
    struct ciuki_com_chars back={1,sizeof(back),0,0,0,0};
    assert(!com_control(1,g,COM_GET_CHARS,&back,sizeof(back),false) && back.event_char=='!' && back.xon_char==0x21 && back.xoff_char==0x22);
    m.mask=CIUKI_COM_EV_RXFLAG; assert(!com_control(1,g,COM_SET_EVENTS,&m,sizeof(m),true));
    receive(&models[0],'a'); interrupt(3);
    assert(com_wait_event(1,g,fresh(&e),0)==-EAGAIN);                  /* not the event character */
    receive(&models[0],'!'); interrupt(3);
    assert(!com_wait_event(1,g,fresh(&e),0) && e.events==CIUKI_COM_EV_RXFLAG);
    m.mask=CIUKI_COM_EV_RXCHAR; assert(!com_control(1,g,COM_SET_EVENTS,&m,sizeof(m),true));
    receive(&models[0],'!'); interrupt(3);                             /* RXFLAG outside the mask: not recorded */
    assert(!com_wait_event(1,g,fresh(&e),0) && e.events==CIUKI_COM_EV_RXCHAR);
    /* A new lease starts with no mask, history or pending character. */
    com_close(1,g); assert(!com_open(1,&g));
    assert(!com_control(1,g,COM_GET_CHARS,&back,sizeof(back),false) && !back.event_char && back.xon_char==0x11 && back.xoff_char==0x13);
    assert(com_wait_event(1,g,fresh(&e),0)==-EINVAL && !ports[1].immediate && !ports[1].events);
    com_close(1,g);
    puts("PASS COM WaitCommEvent history/mask/cancel, PurgeComm clear+abort, TransmitCommChar ahead of the queue");
}
/* fx-gap61 w32r4: COM_TRANSFER (one bounded step of an overlapped or
 * COMMTIMEOUTS-timed ReadFile/WriteFile) and COM_CANCEL (CancelIo,
 * CloseHandle) on the production driver and the checked user boundary. */
static void step_cancel(void)
{
    struct ciuki_com_purge q={1,sizeof(q),0,0};
    assert(!com_control(1,event_generation,COM_CANCEL,&q,sizeof(q),false));   /* COM_CANCEL needs no write access */
}
static void win32_comm_transfer(void)
{
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); assert(admit(0,2,3,CIUKI_COM_PNP)==1);
    uint32_t g; assert(!com_open(1,&g)); event_generation=g;
    uint8_t buf[CIUKI_COM_QUEUE+8];
    struct ciuki_com_transfer t={1,sizeof(t),0,0,4,0,0,0,7,0};
    t.reserved=1; assert(com_transfer_step(1,g,&t,buf,0)==-EINVAL); t.reserved=0;
    t.flags=4; assert(com_transfer_step(1,g,&t,buf,0)==-EINVAL); t.flags=0;
    t.timeout_ms=60001; assert(com_transfer_step(1,g,&t,buf,0)==-EINVAL); t.timeout_ms=0;
    t.bytes=CIUKI_COM_QUEUE+1; assert(com_transfer_step(1,g,&t,buf,0)==-EINVAL); t.bytes=4;
    assert(com_transfer_step(1,g+1,&t,buf,0)==-ENODEV);
    /* A poll moves nothing, is no error and returns both epochs. */
    assert(!com_transfer_step(1,g,&t,buf,0) && !t.result && t.abort==ports[1].rx_abort && t.cancel==ports[1].cancel_epoch);
    /* A wait ends as soon as a byte arrives; an expired wait is a success with nothing moved. */
    t.timeout_ms=30; wait_hook=event_receive;
    assert(!com_transfer_step(1,g,&t,buf,cancelled) && t.result==1 && buf[0]==0x41); wait_hook=0;
    assert(!com_transfer_step(1,g,&t,buf,cancelled) && !t.result);
    cancel_wait=true; assert(com_transfer_step(1,g,&t,buf,cancelled)==-EINTR); cancel_wait=false;
    /* COM_CANCEL during the wait: -ECANCELED (ERROR_CANCELLED), nothing moved, the new epoch returned. */
    struct ciuki_com_purge bad={1,sizeof(bad),1,0};
    assert(com_control(1,g,COM_CANCEL,&bad,sizeof(bad),true)==-EINVAL);
    uint32_t old_cancel=t.cancel;
    t.flags=CIUKI_COM_TRANSFER_EPOCHS; wait_hook=step_cancel;
    assert(com_transfer_step(1,g,&t,buf,cancelled)==-ECANCELED && !t.result && t.cancel==old_cancel+1); wait_hook=0;
    /* A stale cancel epoch ends the next step at once and leaves received bytes queued. */
    receive(&models[0],'x'); interrupt(3); assert(ports[1].status.rx_queued==1);
    t.cancel=old_cancel; assert(com_transfer_step(1,g,&t,buf,cancelled)==-ECANCELED && ports[1].status.rx_queued==1);
    /* PurgeComm(PURGE_RXABORT) since the issue: ERROR_OPERATION_ABORTED before any byte moves. */
    uint32_t old_abort=t.abort; purge_flags=CIUKI_COM_PURGE_RXABORT; event_purge();
    assert(com_transfer_step(1,g,&t,buf,cancelled)==-EINTR && ports[1].status.rx_queued==1 && t.abort==old_abort+1);
    assert(!com_transfer_step(1,g,&t,buf,cancelled) && t.result==1 && buf[0]=='x');   /* the current epochs move it */
    wait_hook=event_purge; t.timeout_ms=30;
    assert(com_transfer_step(1,g,&t,buf,cancelled)==-EINTR && !t.result); wait_hook=0;
    purge_flags=CIUKI_COM_PURGE_TXABORT; event_purge();                  /* a write abort leaves reads alone */
    assert(!com_transfer_step(1,g,&t,buf,cancelled) && !t.result);
    /* Writes: at most the free output queue moves, the rest waits for room. */
    t=(struct ciuki_com_transfer){1,sizeof(t),CIUKI_COM_TRANSFER_WRITE,0,CIUKI_COM_QUEUE,0,0,0,0,0};
    memset(buf,'w',sizeof(buf));
    struct ciuki_com_modem flow={1,sizeof(flow),CIUKI_COM_DTR|CIUKI_COM_RTS_CTS,0};
    models[0].modem=0; assert(!com_control(1,g,COM_SET_MODEM,&flow,sizeof(flow),true));   /* CTS low holds output */
    assert(!com_transfer_step(1,g,&t,buf,0) && t.result==CIUKI_COM_QUEUE && t.abort==ports[1].tx_abort);
    t.bytes=4; t.timeout_ms=30; t.flags|=CIUKI_COM_TRANSFER_EPOCHS;
    assert(!com_transfer_step(1,g,&t,buf,cancelled) && !t.result);          /* WriteTotalTimeout expiry */
    wait_hook=event_purge; assert(com_transfer_step(1,g,&t,buf,cancelled)==-EINTR && !t.result); wait_hook=0;
    t.abort=ports[1].tx_abort; purge_flags=CIUKI_COM_PURGE_TXCLEAR; event_purge();
    assert(!com_transfer_step(1,g,&t,buf,cancelled) && t.result==4);
    flow.outputs=CIUKI_COM_DTR|CIUKI_COM_RTS; assert(!com_control(1,g,COM_SET_MODEM,&flow,sizeof(flow),true));
    for (unsigned i=0;i<8 && ports[1].status.tx_queued;i++) interrupt(3);
    /* COM_CANCEL also ends a WaitCommEvent wait once (CancelIo, CloseHandle). */
    struct ciuki_com_event m={1,sizeof(m),CIUKI_COM_EV_RXCHAR,0,0,0};
    assert(!com_control(1,g,COM_SET_EVENTS,&m,sizeof(m),true));
    struct ciuki_com_event e={1,sizeof(e),0,0,CIUKI_COM_WAIT_FOREVER,0};
    wait_hook=step_cancel; assert(com_wait_event(1,g,&e,cancelled)==-ECANCELED); wait_hook=0;
    wait_hook=event_receive; assert(!com_wait_event(1,g,fresh(&e),cancelled) && e.events==CIUKI_COM_EV_RXCHAR); wait_hook=0;
    com_close(1,g);
    t=(struct ciuki_com_transfer){1,sizeof(t),0,0,4,0,0,0,0,0};
    assert(com_transfer_step(1,g,&t,buf,0)==-ENODEV);
    /* The checked user boundary: pinned buffer, rights by direction, bounce of one queue. */
    reset(); make_model(0,0x2f8,CIUKI_COM_16550A); assert(admit(0,2,3,CIUKI_COM_BDA)==1);
    struct px_node node={.kind=PX_COM,.drive=1};
    struct file_description d={.node=&node,.flags=O_RDWR,.references=1,.object={user_retain,user_release,false}};
    user_description=&d; user_process.memory=&user_memory; user_process.pid=42; user_thread.process=&user_process;
    assert(!com_device_open(&d,O_RDWR)); event_generation=d.com_generation;
    t=(struct ciuki_com_transfer){1,sizeof(t),0,0x1000,3,0,0,0,0,0};
    assert(!com_transfer_user(&d,&t,cancelled) && !t.result);
    for (unsigned i=0;i<3;i++) receive(&models[0],(uint8_t)('a'+i));
    interrupt(3);
    memset(user_bytes,0,sizeof(user_bytes)); user_read_only=true;
    assert(com_transfer_user(&d,&t,cancelled)==-EFAULT && ports[1].status.rx_queued==3);   /* pinned first: nothing lost */
    user_read_only=false;
    assert(!com_transfer_user(&d,&t,cancelled) && t.result==3 && !memcmp(user_bytes,"abc",3));
    t.flags=CIUKI_COM_TRANSFER_WRITE; memcpy(user_bytes,"xyz",3);
    unsigned start=models[0].tx_used;
    assert(!com_transfer_user(&d,&t,cancelled) && t.result==3);
    for (unsigned i=0;i<8 && ports[1].status.tx_queued;i++) interrupt(3);
    assert(models[0].tx_used-start==3 && !memcmp(models[0].tx+start,"xyz",3));
    d.flags=O_RDONLY; assert(com_transfer_user(&d,&t,cancelled)==-EBADF); d.flags=O_RDWR;
    t.bytes=CIUKI_IO_MAX+1; assert(com_transfer_user(&d,&t,cancelled)==-EINVAL);
    assert(!user_pins && d.references==1 && !user_thread.cleanup);
    com_device_close(&d);
    puts("PASS COM_TRANSFER bounded steps (poll, arrival, expiry, abort/cancel epochs, writes) and COM_CANCEL of transfer and event waits");
}
/* fx-cardbus round 2: UARTs of a 16-bit PC Card (serial_cs through the PC
 * Card port's serial8250 glue). The I/O window is the PC Card port's lease
 * (borrowed: never claimed again, released or quarantined here); an ISA
 * line gets one exclusive "com-pcc" claim and this driver's handler for all
 * the card's UARTs (UPF_SHARE_IRQ), masked with the last one; the socket's
 * PCI line goes through the chain. Removal stops the handler at once, an
 * open owner sees -ENODEV and the slot is freed at its close; standby
 * reprograms an open port after the card lost power. */
static int pccard_lease(unsigned base, gen_t *g)
{
    int h=registry_claim(RES_PORT,base,base+8,"pccard-pcmcia_socket1",false); assert(h>=0);
    *g=claims[h].generation; assert(!registry_activate(h,*g)); return h;
}
static void pccard_uart(void)
{
    reset(); make_model(0,0x2e8,CIUKI_COM_16550A); make_model(1,0x2f0,CIUKI_COM_16550A);
    gen_t g0,g1; int l0=pccard_lease(0x2e8,&g0),l1=pccard_lease(0x2f0,&g1);
    int a=com_pccard_add(0x2e8,5,false,1843200,l0,g0), b=com_pccard_add(0x2f0,5,false,1843200,l1,g1);
    assert(a==0 && b==1 && (ports[0].status.flags&CIUKI_COM_READY) && (ports[1].status.flags&CIUKI_COM_READY));
    assert(ports[0].status.origin==CIUKI_COM_PCCARD && handlers[5] && pccard_line_users[5]==2);
    unsigned pcc=0; for (unsigned i=0;i<claim_count;i++) pcc+=claims[i].type==RES_IRQ && claims[i].start==5 &&
        !strcmp(claims[i].owner,"com-pcc") && claims[i].state==RS_ACTIVE;
    assert(pcc==1 && claims[l0].state==RS_ACTIVE);       /* the borrowed lease is untouched */
    /* overlap with a listed port; a line another driver handles */
    gen_t g2; int l2=pccard_lease(0x3e8,&g2);
    assert(com_pccard_add(0x2ea,5,false,1843200,l0,g0)==-EBUSY);
    handlers[7]=logger; make_model(2,0x3e8,CIUKI_COM_16550A);
    int c=com_pccard_add(0x3e8,7,false,1843200,l2,g2);
    assert(c==2 && (ports[2].status.flags&CIUKI_COM_QUARANTINED) && claims[l2].state==RS_ACTIVE);
    com_pccard_remove(2); assert(!ports[2].present && handlers[7]==logger); handlers[7]=0;
    /* service on the ISA line */
    uint32_t g; assert(!com_open(0,&g));
    receive(&models[0],0x5a); interrupt(5);
    uint8_t byte=0; assert(com_transfer(0,g,&byte,1,false)==1 && byte==0x5a);
    /* standby: the card loses power, the open port gets its settings back */
    com_pccard_suspend(0); assert(!models[0].regs[1] && ports[0].suspended);
    models[0].divisor[0]=models[0].divisor[1]=0; models[0].regs[3]=0; models[0].regs[4]=0;
    assert(!com_pccard_resume(0) && models[0].divisor[0]==3 && !models[0].divisor[1] && models[0].regs[1]==ports[0].ier &&
           (models[0].regs[3]&3)==3 && !ports[0].suspended);
    /* removal of the closed UART: slot free, the line stays for the other */
    com_pccard_remove(1); assert(!ports[1].present && handlers[5] && pccard_line_users[5]==1);
    /* removal of the open one: no service, -ENODEV, slot freed at close */
    unsigned masks=pic_masks;
    com_pccard_remove(0);
    assert(ports[0].present && ports[0].removed && !(ports[0].status.flags&CIUKI_COM_READY) && !handlers[5] && pic_masks==masks+1);
    assert(com_transfer(0,g,&byte,1,false)==-ENODEV && claims[l0].state==RS_ACTIVE);
    for (unsigned i=0;i<claim_count;i++) if (claims[i].type==RES_IRQ && claims[i].start==5) assert(claims[i].state==RS_RELEASED);
    unsigned gone_io=reads+writes;
    com_close(0,g); assert(!ports[0].present && reads+writes==gone_io);
    /* the socket's PCI line: a shared claim and a chain member */
    make_model(0,0x2e8,CIUKI_COM_16550A);
    a=com_pccard_add(0x2e8,11,true,1843200,l0,g0);
    assert(a==0 && (ports[0].status.flags&CIUKI_COM_READY) && chain_count==1 && !strcmp(chain_names[0],"com1") && !handlers[11]);
    assert(!com_open(0,&g)); receive(&models[0],0x77);
    for (unsigned i=0;i<8;i++) models[i].timed_out=true;
    assert(chain[0](11,"com1")); drain_work();
    assert(com_transfer(0,g,&byte,1,false)==1 && byte==0x77);
    com_close(0,g);
    com_pccard_remove(0); assert(!ports[0].present && !chain_count && chain_removals==1);
    /* the lease is gone (the card was already released): listed, not probed */
    unsigned before=reads;
    assert(!registry_quiesce(l0,g0,pccard_idle) && !registry_release(l0,g0));
    a=com_pccard_add(0x2e8,5,false,1843200,l0,g0);
    assert(a==0 && !(ports[0].status.flags&CIUKI_COM_READY) && reads==before && ports[0].claim==-1);
    com_pccard_remove(0); assert(!ports[0].present);
    assert(com_pccard_add(0x2e8,2,false,1843200,l1,g1)==-EINVAL && com_pccard_add(0x80,5,false,1843200,l1,g1)==-EINVAL);
    puts("PASS COM PC Card UARTs: borrowed I/O lease, shared ISA line and its mask, PCI chain line, removal closed/open, standby reprogram");
}
int main(void) { security_fixture_identity(&user_process,1000,1,true,0); setvbuf(stdout,0,_IONBF,0); generations(); arbitration(); faults_and_abi(); aggregate_budget(); continuation_ring_full(); flow_control(); discovery(); native(); ppp_native(); peripheral_leases(); win32_comm_events(); win32_comm_transfer(); pccard_uart(); reset(); return 0; }

#include "../boot_buffers_fixture.h"
/* Production controller, IRQ capture, decoders and merged queue. Only the
 * privileged bus/PIC, lease storage and scheduler boundaries are modelled.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
#include <ciuki/work.h>
#include <ciuki/task.h>
#include <ciuki/biosvm.h>
#include <ciuki/timing.h>
#include <assert.h>
#define CIUKI_CPU_H
static uint32_t flags = 0x200;
static uint64_t ps2_us;
static irq_handler_t ps2_handlers[16];
static bool ps2_masked[16];
static struct kwork_latch *ps2_work;
static struct {
    uint8_t data[64], status[64], config, command;
    unsigned head, count, writes, irqs;
    bool aux, config_next, loop_kbd, loop_aux, parameter, absent;
} ps2;
static void ps2_deliver(void);
static void ps2_drain_work(void);
static uint32_t read_eflags(void) { return flags; }
static uint32_t irq_save(void) { uint32_t f=flags;flags=0;return f; }
static void irq_restore(uint32_t f) { flags=f; }
static void ps2_push(bool aux,uint8_t byte)
{
    assert(ps2.count<64);unsigned at=(ps2.head+ps2.count++)%64;
    ps2.data[at]=byte;ps2.status[at]=aux?0x21:1;
}
static uint8_t inb(uint16_t port)
{
    assert(port==0x60 || port==0x64);
    if(ps2.absent)return 0xff;
    if(port==0x64)return ps2.count?ps2.status[ps2.head]:0;
    assert(ps2.count);uint8_t b=ps2.data[ps2.head];ps2.head=(ps2.head+1)%64;ps2.count--;return b;
}
static void outb(uint16_t port,uint8_t byte)
{
    ps2.writes++;if(ps2.absent)return;
    if(port==0x64) {
        switch(byte) {
        case 0x20:ps2_push(false,ps2.config);break;
        case 0x60:ps2.config_next=true;break;
        case 0xaa:ps2.config=0x73;ps2_push(false,0x55);break;
        case 0xab:case 0xa9:ps2_push(false,0);break;
        case 0xad:ps2.config|=0x10;break;
        case 0xa7:ps2.config|=0x20;break;
        case 0xae:ps2.config&=~0x10;break;
        case 0xa8:ps2.config&=~0x20;break;
        case 0xd4:ps2.aux=true;break;
        case 0xd2:ps2.loop_kbd=true;break;
        case 0xd3:ps2.loop_aux=true;break;
        default:assert(!"unexpected controller command");
        }
        return;
    }
    assert(port==0x60);
    if(ps2.config_next) {ps2.config=byte;ps2.config_next=false;return;}
    if(ps2.loop_kbd || ps2.loop_aux) {
        ps2_push(ps2.loop_aux,byte);ps2.loop_kbd=ps2.loop_aux=false;ps2_deliver();return;
    }
    bool aux=ps2.aux;ps2.aux=false;ps2_push(aux,0xfa);
    if(ps2.parameter) {ps2.parameter=false;return;}
    if(aux && byte==0xf2)ps2_push(true,0); /* standard PS/2, not IntelliMouse */
    if(aux && byte==0xe9) {ps2_push(true,0);ps2_push(true,0);ps2_push(true,100);}
    if(aux && byte==0xeb) {ps2_push(true,8);ps2_push(true,0);ps2_push(true,0);}
    ps2.parameter=byte==0xe8 || byte==0xf3 || (!aux && byte==0xf0);
}
int udelay(uint32_t us) { ps2_us+=us;ps2_deliver();ps2_drain_work();return 0; }
uint64_t ktime_cycles(void) { return ++ps2_us; }
static uint64_t ps2_deadline(uint32_t ms) { return ps2_us/1000+ms; }
static gen_t ps2_generation;
static gen_t ps2_gen_alloc(void) {return ps2_generation==UINT32_MAX?0:++ps2_generation;}
#define gen_alloc ps2_gen_alloc
static struct resource ps2_leases[4];
static unsigned ps2_nleases;
static unsigned ps2_registry_count(void) {return ps2_nleases;}
static const struct resource *ps2_registry_get(unsigned h) {return h<ps2_nleases?&ps2_leases[h]:NULL;}
static bool ps2_registry_valid(int h,gen_t g) {return h>=0 && (unsigned)h<ps2_nleases && ps2_leases[h].generation==g && ps2_leases[h].state==RS_ACTIVE;}
static int ps2_registry_claim(enum res_type t,uint32_t s,uint32_t e,const char *o,bool share)
{
    unsigned h;for(h=0;h<ps2_nleases;h++)if(ps2_leases[h].state==RS_RELEASED)break;
    assert(h<4);if(h==ps2_nleases)ps2_nleases++;
    ps2_leases[h]=(struct resource){t,s,e,o,gen_alloc(),RS_CLAIMED,share};return (int)h;
}
static int ps2_registry_activate(int h,gen_t g) {assert(ps2_leases[h].generation==g);ps2_leases[h].state=RS_ACTIVE;return 0;}
static int ps2_registry_claim_reserved(int h,gen_t g,const char *o) {(void)h;(void)g;(void)o;assert(0);return -EINVAL;}
static int ps2_registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof) {assert(ps2_registry_valid(h,g) && proof(h,g));ps2_leases[h].state=RS_QUIESCING;return 0;}
static int ps2_registry_release(int h,gen_t g) {assert(ps2_leases[h].generation==g);ps2_leases[h].state=RS_RELEASED;return 0;}
static int ps2_registry_quarantine(int h,gen_t g) {assert(ps2_leases[h].generation==g);ps2_leases[h].state=RS_QUARANTINED;return 0;}
static void ps2_pic_mask(unsigned irq) {assert(irq<16);ps2_masked[irq]=true;}
static void ps2_pic_unmask(unsigned irq) {assert(irq<16);ps2_masked[irq]=false;if(irq>=8)ps2_masked[2]=false;}
static void ps2_irq_set_handler(unsigned irq,irq_handler_t fn) {assert(irq<16);ps2_handlers[irq]=fn;}
static void ps2_latch_raise(struct kwork_latch *latch) {assert(!ps2_work || ps2_work==latch);ps2_work=latch;latch->raised=true;}
static bool ps2_gen_matches(gen_t current,gen_t supplied) {return current && current==supplied;}
#define gen_matches ps2_gen_matches
static void ps2_yield(void) {assert(flags&0x200);ps2_us+=1000;ps2_deliver();ps2_drain_work();}
/* fx-vmps2 (01815dc48): a long PS/2 BAT wait sleeps in 1 ms steps with IF set;
 * the model clock advances one millisecond per step, as one ps2_yield does. */
static void ps2_sleep_ms(uint32_t ms) {for(uint32_t n=0;n<ms;n++)ps2_yield();}
static void ps2_mutex_init(struct kmutex *m) {memset(m,0,sizeof(*m));}
static void ps2_mutex_lock(struct kmutex *m) {assert(g_current && !m->owner);m->owner=g_current;}
static void ps2_mutex_unlock(struct kmutex *m) {assert(m->owner==g_current);m->owner=NULL;}
static enum biosvm_backend ps2_bios_state(void) {return BIOSVM_OFF;}
/* Existing kernel invariant failures remain fatal at the host boundary. */
__attribute__((noreturn)) static void ps2_fatal(const char *fmt,...) {(void)fmt;assert(!"i8042 invariant violated in host model");__builtin_trap();}
static const uint64_t ps2_clock_rate=1000; /* ktime_cycles: one cycle/us */
#define panic ps2_fatal
#define g_tsc_per_ms ps2_clock_rate
#define task_yield ps2_yield
#define task_sleep_ms ps2_sleep_ms
#define kmutex_init ps2_mutex_init
#define kmutex_lock ps2_mutex_lock
#define kmutex_unlock ps2_mutex_unlock
#define biosvm_backend_state ps2_bios_state
#define registry_count ps2_registry_count
#define registry_get ps2_registry_get
#define registry_valid ps2_registry_valid
#define registry_claim ps2_registry_claim
#define registry_activate ps2_registry_activate
#define registry_claim_reserved ps2_registry_claim_reserved
#define registry_quiesce ps2_registry_quiesce
#define registry_release ps2_registry_release
#define registry_quarantine ps2_registry_quarantine
#define pic_mask ps2_pic_mask
#define pic_unmask ps2_pic_unmask
#define irq_set_handler ps2_irq_set_handler
#define kwork_latch_raise ps2_latch_raise
#define deadline_after_ms ps2_deadline
#include "../../../src/kernel/drivers/i8042.c"
#undef deadline_after_ms
#undef g_tsc_per_ms
bool drivers_input_native_first(void) {return true;}
static void ps2_deliver(void)
{
    if(!ps2.count || !(flags&0x200))return;
    unsigned line=(ps2.status[ps2.head]&0x20)?12:1;
    if(!ps2_handlers[line] || ps2_masked[line] || (line==12 && ps2_masked[2]) || !(ps2.config&(line==12?2:1)))return;
    uint32_t saved=irq_save();struct trap_frame tf={.vector=0x20+line};ps2.irqs++;
    ps2_handlers[line](&tf);irq_restore(saved);
}
static void ps2_drain_work(void)
{
    unsigned turns=0;
    while(ps2_work && ps2_work->raised) {assert(++turns<100);ps2_work->raised=false;ps2_work->fn(ps2_work->arg);}
}
void isodevices_ps2_start(void)
{
    assert(native_storage && !native_storage->stats.active);
    memset(&ps2,0,sizeof(ps2));ps2.config=0x73;
    /* A prior absent-controller case was another simulated cold boot. */
    if(native_storage->stats.handback)native_storage->initialized=false;
    assert(!i8042_init());
    struct i8042_stats s;i8042_snapshot(&s);
    assert(s.active && !s.quarantined && ps2.writes && ps2_handlers[1] && ps2_handlers[12]);
}
void isodevices_ps2_stop(void)
{
    assert(!i8042_stop(native_storage->stats.generation));ps2_drain_work();
    assert(!native_storage->stats.active && !ps2_handlers[1] && !ps2_handlers[12]);
}
void isodevices_ps2_byte(bool mouse,uint8_t byte,uint64_t tick)
{
    assert(native_storage->stats.active && !native_storage->stats.quarantined);
    if(ps2_us<tick*1000)ps2_us=tick*1000;unsigned before=ps2.irqs;ps2_push(mouse,byte);ps2_deliver();
    assert(ps2.irqs==before+1 && !ps2.count);ps2_drain_work();
}

/* USB-only boots still run the real native-first absence probe and unwind. */
void isodevices_ps2_probe_absent(void)
{
    assert(native_storage && !native_storage->stats.active);
    memset(&ps2,0,sizeof(ps2));ps2.absent=true;
    native_storage->initialized=false; /* independent cold-boot fixture */
    assert(i8042_init()==-I8042_ENODEV);
    struct i8042_stats s;i8042_snapshot(&s);
    assert(!s.active && !s.quarantined && s.handback && !ps2.writes);
    for(unsigned i=0;i<ps2_nleases;i++)assert(ps2_leases[i].state==RS_RELEASED);
}

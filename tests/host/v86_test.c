#include "boot_buffers_fixture.h"
/* T0: production V86 monitor, firmware adapter and worker with fake CPU,
 * scheduler, physical pages and ports. No second decoder/state machine.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/registry.h>
#include <ciuki/biosvm.h>
#include <ciuki/panel.h>
#include <ciuki/fwinput.h>
#include "../../src/kernel/core/apm.h"
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/process.h>
#undef CLOCKS_PER_SEC
#include <time.h>

static unsigned checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #c); failures++; } } while (0)
static uint8_t ram[4 * 1024 * 1024];
static uint8_t physical[65536];
static bool cmos_model;
static uint8_t cmos_index, cmos_values[128];
static unsigned cmos_data_reads, cmos_data_writes, cmos_nmi_cycles;
static unsigned hw_reads, hw_writes, enters;
static uint64_t fake_cycles, fake_us;
static bool biosfast_clock;
static uint32_t flags = V86_IF, cr3, esp0, alloc_page = 0x200000;
static struct task caller, worker_fake, native_fake, adapter_fake;
static unsigned proc_switches, vm_preemptions;
static bool native_tls;
static irq_handler_t irq_fake[16];
static unsigned execution_fault;
static uint32_t apm_queue_delay;
static jmp_buf leave_env;
static char diagnostic[128][240];
static unsigned diagnostic_count, diagnostic_max;
static gen_t next_generation;
static bool fail_alloc, fail_task;
static uint32_t unreserved_page=UINT32_MAX;
static bool fail_low_pt, reject_queue;
static uint32_t cr4_fake, setup_ticks, completion_delay;
static int mouse_error_function = -1;
static uint16_t mouse_error_ax, mouse_error_flags;
static unsigned mouse_calls;
static bool video_rom;
static uint16_t video_probe_port; /* fx-e500vid: 4F00h reads this port first */
static unsigned video_probes;
/* fx-e500vid round 2: a replacement body for 4F00h (the probe's place),
 * the upper CMOS bank (72h/73h), and PCI configuration space behind
 * CF8h/CFCh for up to four functions (bus/dev/fn, 256 bytes each). */
static const uint8_t *video_probe_body;
static unsigned video_probe_bytes;
static uint8_t cmos_upper_index, cmos_upper[128];
static unsigned cmos_upper_cycles;
static uint32_t cfg_latch;
static struct { uint8_t bus, dev, fn, used; uint8_t space[256]; } cfg_fn[4];
static unsigned cfg_cycles, cfg_writes;
static uint8_t *cfg_byte(unsigned offset)
{
    if (!(cfg_latch & 0x80000000u)) return 0;
    for (unsigned i = 0; i < 4; i++)
        if (cfg_fn[i].used && cfg_fn[i].bus == (uint8_t)(cfg_latch >> 16) && cfg_fn[i].dev == (cfg_latch >> 11 & 31u) &&
            cfg_fn[i].fn == (cfg_latch >> 8 & 7u)) return &cfg_fn[i].space[((cfg_latch & 0xFCu) + offset) & 255u];
    return 0;
}
static void cfg_set(unsigned slot, uint8_t bus, uint8_t dev, uint8_t fn, unsigned reg, uint32_t value)
{
    cfg_fn[slot].used = 1; cfg_fn[slot].bus = bus; cfg_fn[slot].dev = dev; cfg_fn[slot].fn = fn;
    for (unsigned i = 0; i < 4; i++) cfg_fn[slot].space[(reg + i) & 255u] = (uint8_t)(value >> (8 * i));
}
static unsigned dpms_caps=5, dpms_set;
static bool dpms_set_failure;
static uint16_t video_fail_ax, video_current_mode;
static uint16_t video_fault_ax, video_set_bx;
static uint16_t video_calls[2048];
static unsigned video_call_count;
/* fx-vesaddx: the modes of this BIOS (VBE 3.0, linear frame buffer). */
struct video_mode { uint16_t number, width, height; uint8_t bpp; bool windowed; };
static const struct video_mode video_modes[]={
    {0x101,640,480,8,false},{0x105,1024,768,8,false},{0x111,640,480,16,false},{0x112,640,480,32,false},{0x118,1024,768,32,false},
    {0x103,800,600,8,true},{0x130,640,480,8,true}}; /* the last one has no linear frame buffer */
static uint8_t video_vram[1u<<20];
static unsigned video_bank,video_granularity=65536,video_window_number,video_window_start=0xA0000;
static const struct video_mode *video_mode(unsigned number)
{
    for (unsigned i=0;i<sizeof(video_modes)/sizeof(*video_modes);i++)
        if (video_modes[i].number==number) return &video_modes[i];
    return 0;
}
static bool video_fail_sticky, video_dac8;
static unsigned video_dac_bits=6, video_vbe_version=0x300;
static uint16_t video_readback;
static uint8_t video_palette[1024];
static unsigned video_calls_of(unsigned ax)
{
    unsigned n=0;
    for (unsigned i=0;i<video_call_count;i++) if (video_calls[i]==ax) n++;
    return n;
}
static unsigned video_state_blocks=16;
static unsigned video_checkpoints;
static int video_checkpoint_error;
static unsigned video_records;
static bool video_preempt_io;
static unsigned video_native_io;
/* fx-apm2: ICH APM_CNT software-SMI model. A byte write to B2h with
 * APMC_EN raises an SMI that saves the state of whichever context executed
 * the OUT; the BIOS's SMI handler finds its request there (AL = command)
 * and writes the result back into that saved state (coreboot
 * southbridge/intel/common/smihandler.c smi_apmc_find_state_save, Intel
 * SDM vol. 3C ch. 32). The T23 BIOS then waits with JP $ (7A FE, f000:677b
 * in the trial log of fx-powerdisp) for the handler to clear PF. */
static bool smi_model;
static uint8_t smi_command = 0x81;
static unsigned smi_guest, smi_monitor, apm_native_io;
#define FAKE_PF 0x4u
/* fx-panelbios: a mobile Savage flat panel behind the VGA index/data ports
 * (CR6B bit 1 LCD active, SR31 bit 4 its output) and the T23 video BIOS's
 * own panel state, which every one of its mode sets programs into SR31. */
static bool panel_model;
static uint8_t panel_sr[256],panel_cr[256],panel_si,panel_ci;
static int panel_lcd_on;
static unsigned panel_devices,panel_records;
static uint16_t panel_refuse;
static char panel_phase[32];
static struct ciuki_panel_fix panel_fix;
void display_panel_record(const char *phase,const struct ciuki_panel_fix *f)
{ CHECK(phase && f); panel_records++; snprintf(panel_phase,sizeof(panel_phase),"%s",phase); panel_fix=*f; }
/* fx-duke3dperf round 2: the T23's video BIOS as boot 93 recorded it seven
 * times: every mode set leaves SR31 bit 4 clear although its device set
 * names the LCD, and 4F14h/0003h answers 004Fh and leaves it clear too
 * (`panel_power ... sr31=00->10 ... method=register devices=02->02
 * bios_ax=004f bios_error=-5`; at the boot sync sr31=10->10). */
static bool panel_bios_darkens;
static void panel_bios_mode_set(void)
{ if (panel_model) panel_sr[0x31]=(uint8_t)(panel_lcd_on && !panel_bios_darkens ? panel_sr[0x31]|0x10 : panel_sr[0x31]&~0x10); }
/* fx-duke3dperf round 2: firmware time per video BIOS call on the T23,
 * boot 93 (build/codex/boot93-duke3d-s1.log / -s2.log, fullscreen_step
 * ticks between bios-call and bios-return, fullscreen_exec elapsed_ms):
 * 4F02h 386/448/457/553 ms (s1 2074456-2074842, 2075259-2075707; s2
 * 2147837-2148294, 2379963-2380516), INT 10h AH=00h 13h/3 462/411/672 ms,
 * 4F04h DL=01h 110/190 ms, DL=02h 30/42 ms, DL=00h 6 ms; 4F14h/0003h: the
 * 364-536 ms between a mode set's return and the next step, which held
 * only the panel repair (s1 2074842-2075224, s2 2148294-2148710). The rest
 * (4F00h, 4F01h, 4F03h, 0F00h) took 0-1 ms. In the model every call adds
 * its time to the tick clock. */
static bool t23_timing;
static unsigned t23_call_ms(unsigned ax, unsigned bx, unsigned dx)
{
    if (ax==0x4F02 || ax<=0x13) return 450;
    if (ax==0x4F04) return (dx&255)==1 ? 150 : (dx&255)==2 ? 36 : 6;
    if (ax==0x4F14) return bx==0x0003 ? 380 : 5;
    return 1;
}
int display_fullscreen_record(const char *step,int result)
{ (void)result;CHECK(step);video_records++;return 0; }
int display_fullscreen_checkpoint(const char *step,int result)
{
    (void)result;
    CHECK(step && (flags&V86_IF)); video_checkpoints++;
    return video_checkpoint_error;
}
static uint16_t video_saved_mode;
static uint32_t video_normalized_clock;
static uint8_t video_crtc[59];
static bool worker_until_idle;
static jmp_buf worker_idle_env;
static unsigned worker_waits, worker_sleeps, reflection_ticks;

struct task *g_current;
volatile uint64_t g_ticks;
volatile bool g_need_resched;
struct ciuki_boot_info g_boot;
bool probes_operator_mode;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;

#define CIUKI_CPU_H
#define P2V(p) ((void *)(ram + (p)))
#define V2P(p) ((uint32_t)((uint8_t *)(p) - ram))
static uint32_t read_eflags(void) { return flags; }
static uint32_t irq_save(void) { uint32_t f = flags; flags = 0; return f; }
static void irq_restore(uint32_t f) { flags = f; }
static void cli(void) { flags = 0; }
static void sti(void) { flags = V86_IF; }
void crit_end(void) { if(biosfast_clock)fake_cycles+=2000; }
static uint32_t read_cr3(void) { return cr3; }
static void write_cr3(uint32_t x) { cr3 = x; }
static uint32_t read_cr4(void) { return cr4_fake; }
#include "../../src/kernel/arch/io_permissions.h"
static uint8_t firmware_bitmap[ARCH_IO_BYTES];
void arch_io_install(const struct arch_io_range *ports,unsigned count)
{ CHECK(!flags);CHECK(arch_io_bitmap(firmware_bitmap,ports,count)); }
void arch_vme_install(const uint8_t *map, bool enabled)
{
    CHECK(!map && !enabled); /* firmware never uses DOS VME policy */
    cr4_fake &= ~3u;
}
static uint32_t read_cr2(void) { return 0xDEAD000; }
static uint8_t inb(uint16_t p) {
    hw_reads++;
    if(biosfast_clock && p==0x3da)fake_cycles+=1000;
    if (panel_model) switch (p) {
    case 0x3cc: return 1;
    case 0x3c4: return panel_si;
    case 0x3c5: return panel_sr[panel_si];
    case 0x3d4: return panel_ci;
    case 0x3d5: return panel_cr[panel_ci];
    default: break;
    }
    if (cmos_model && (p==0x70 || p==0x71)) {
        CHECK(!(flags&V86_IF) && p==0x71);
        cmos_data_reads++;
        return cmos_values[cmos_index&0x7F];
    }
    if (cmos_model && (p==0x72 || p==0x73)) {
        CHECK(!(flags&V86_IF) && p==0x73);
        cmos_upper_cycles++;
        return cmos_upper[cmos_upper_index&0x7F];
    }
    if (p>=0xCFC && p<=0xCFF) { CHECK(!(flags&V86_IF)); cfg_cycles++; uint8_t *b=cfg_byte(p-0xCFC); return b ? *b : 0xFF; }
    return physical[p];
}
static void outb(uint16_t p, uint8_t b)
{
    hw_writes++;
    if (panel_model && (p==0x3c4 || p==0x3c5 || p==0x3d4 || p==0x3d5)) {
        if (p==0x3c4) panel_si=b; else if (p==0x3c5) panel_sr[panel_si]=b;
        else if (p==0x3d4) panel_ci=b; else panel_cr[panel_ci]=b;
        return;
    }
    if (cmos_model && (p==0x70 || p==0x71)) {
        CHECK(!(flags&V86_IF));
        if (p==0x70) { cmos_index=b; cmos_nmi_cycles+=!!(b&0x80); }
        else { cmos_values[cmos_index&0x7F]=b; cmos_data_writes++; }
        return;
    }
    if (cmos_model && (p==0x72 || p==0x73)) {
        CHECK(!(flags&V86_IF));
        if (p==0x72) cmos_upper_index=b; else { cmos_upper[cmos_upper_index&0x7F]=b; cmos_upper_cycles++; }
        return;
    }
    if (p>=0xCFC && p<=0xCFF) {
        CHECK(!(flags&V86_IF)); cfg_cycles++; cfg_writes++;
        uint8_t *at=cfg_byte(p-0xCFC); if (at) *at=b;
        return;
    }
    /* Status-only readback is a latch, not PIT reprogramming. */
    if (p == 0x43 && b == 0xE2) return;
    /* The monitor's own OUT: the SMI saves the kernel's registers; the
     * handler's result never reaches the BIOS VM. */
    if (smi_model && p == 0xb2) smi_monitor++;
    physical[p] = b;
}
static uint16_t cpu_inw(uint16_t p)
{
    if (p>=0xCFC && p<=0xCFE) return (uint16_t)(inb(p)|(uint16_t)inb((uint16_t)(p+1))<<8);
    hw_reads++; return physical[p] | (uint16_t)physical[p + 1] << 8;
}
static void cpu_outw(uint16_t p, uint16_t v)
{
    if (p>=0xCFC && p<=0xCFE) { outb(p,(uint8_t)v); outb((uint16_t)(p+1),(uint8_t)(v>>8)); return; }
    hw_writes++; physical[p] = v; physical[p + 1] = v >> 8;
}
/* fx-e500vid: only the adapter's I/O BAR (2000h-20FFh) and (round 2) the
 * PCI configuration mechanism (CF8h address, CFCh data) are read or written
 * as dwords; any other doubleword port access is a test failure. */
static uint32_t inl(uint16_t p)
{
    if (p==0xCF8) { CHECK(!(flags&V86_IF)); return cfg_latch; }
    if (p==0xCFC) return inb(0xCFC)|(uint32_t)inb(0xCFD)<<8|(uint32_t)inb(0xCFE)<<16|(uint32_t)inb(0xCFF)<<24;
    CHECK(p>=0x2000 && p<=0x20FC); hw_reads++; return physical[p]|(uint32_t)physical[p+1]<<8|(uint32_t)physical[p+2]<<16|(uint32_t)physical[p+3]<<24;
}
static void outl(uint16_t p, uint32_t value)
{
    if (p==0xCF8) { CHECK(!(flags&V86_IF)); cfg_latch=value; return; }
    if (p==0xCFC) { for (unsigned i=0;i<4;i++) outb((uint16_t)(0xCFC+i),(uint8_t)(value>>(8*i))); return; }
    CHECK(p>=0x2000 && p<=0x20FC); hw_writes++; for (unsigned i=0;i<4;i++) physical[p+i]=(uint8_t)(value>>(8*i));
}

void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    unsigned slot = diagnostic_count++ % ARRAY_SIZE(diagnostic);
    int n = vsnprintf(diagnostic[slot], sizeof(diagnostic[slot]), fmt, ap);
    va_end(ap);
    CHECK(n >= 0 && n < 240);
    if (n > 0 && (unsigned)n > diagnostic_max) diagnostic_max = (unsigned)n;
}
static bool logged(const char *text)
{
    for (unsigned i = 0; i < ARRAY_SIZE(diagnostic); i++)
        if (strstr(diagnostic[i], text)) return true;
    return false;
}
void panic(const char *fmt, ...) { (void)fmt; CHECK(false); exit(2); }
void stackprot_init(void) {}
gen_t gen_alloc(void) { return next_generation == UINT32_MAX ? 0 : ++next_generation; }
bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
uint64_t ktime_cycles(void) { return fake_cycles; }
static uint64_t fake_clock(void) { return fake_us; }
bool ktime_elapsed_us(uint64_t start, uint32_t us) { (void)start; (void)us; return false; }
int kwork_init(void) { return 0; }
void kwork_yield(void) { CHECK(false); }
bool kwork_queue(void (*fn)(void *), void *arg) { (void)fn; (void)arg; CHECK(false); return false; }
struct kwork_latch;
void kwork_latch_raise(struct kwork_latch *latch) { (void)latch; CHECK(false); }   /* fx-irqchain: registry.c's chain latches, unused here */
/* fx-irqchain round 2: registry.c's poll timer of a disabled line, unused here. */
struct ktimer;
void ktimer_arm(struct ktimer *t, uint64_t deadline, unsigned kind, void *owner, const uint32_t *generation,
                void (*fn)(void *, uint32_t, unsigned))
{ (void)t; (void)deadline; (void)kind; (void)owner; (void)generation; (void)fn; CHECK(false); }

void tss_set_kernel_stack(uint32_t x) { esp0 = x; }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
bool deadline_passed(uint64_t d) { return g_ticks - d < (1ull << 63); }
void kwait_init(struct kwait *q) { q->head = 0; }
void kwait_wake_all(struct kwait *q) { (void)q; }
void kmutex_init(struct kmutex *m) { m->owner = 0; }
void kmutex_lock(struct kmutex *m) { CHECK(flags & V86_IF); CHECK(!m->owner); m->owner = g_current; }
bool kmutex_lock_until(struct kmutex *m, uint64_t end)
{
    if (deadline_passed(end)) return false;
    /* Combined round (VID-1): another holder that never releases. The
     * waiter sleeps until its deadline (the fake clock jumps there). */
    if (m->owner && m->owner != g_current) { g_ticks = end + 1; return false; }
    kmutex_lock(m); return true;
}
void kmutex_unlock(struct kmutex *m) { CHECK(m->owner == g_current); m->owner = 0; }
/* The real process/TLS hook is exercised by proc_test. This scheduler fake
 * checks its composition with the real BIOS VM hooks across both directions
 * of a preemption, including the suspended worker's continuation stack. */
void proc_task_switch(struct task *next)
{
    proc_switches++;
    native_tls = next == &native_fake;
    CHECK(cr3 == biosvm_task_cr3(next, next->user ? next->as.pd_phys : 0));
    CHECK(esp0 == biosvm_task_esp0(next, (uint32_t)(uintptr_t)next->kstack + KSTACK_SIZE));
}
static void switch_fake(struct task *next)
{
    g_current = next;
    write_cr3(biosvm_task_cr3(next, next->user ? next->as.pd_phys : 0));
    tss_set_kernel_stack(biosvm_task_esp0(next, (uint32_t)(uintptr_t)next->kstack + KSTACK_SIZE));
    uint32_t saved_flags=irq_save();
    arch_io_install(NULL,0);biosvm_task_switch(next);irq_restore(saved_flags);
    if (next==&native_fake || next==&caller || next==&adapter_fake)
        for (unsigned p=0;p<sizeof(firmware_bitmap);p++) CHECK(firmware_bitmap[p]==255);
    proc_task_switch(next);
}
void schedule(void)
{
    CHECK(flags & V86_IF);
    struct task *old = g_current;
    uint32_t old_cr3 = cr3, old_esp0 = esp0;
    switch_fake(&native_fake);
    if(biosfast_clock)fake_cycles+=5000;
    CHECK(native_tls && cr3 == native_fake.as.pd_phys);
    CHECK(esp0 == (uint32_t)(uintptr_t)native_fake.kstack + KSTACK_SIZE);
    switch_fake(old);
    CHECK(!native_tls && cr3 == old_cr3 && esp0 == old_esp0);
    vm_preemptions++;
    g_need_resched = false;
}
uint32_t pmm_alloc(void)
{
    if (fail_alloc || (fail_low_pt && alloc_page == 0x201000)) return 0;
    uint32_t p = alloc_page; alloc_page += PAGE_SIZE; CHECK(alloc_page < sizeof(ram)); return p;
}
void pmm_free(uint32_t p) { CHECK(p >= 0x200000 && p < alloc_page); }
bool pmm_is_reserved(uint32_t p) { return p < 0x100000 && p != unreserved_page; }
int as_create(struct aspace *as) { as->pd_phys = pmm_alloc(); if (!as->pd_phys) return -ENOMEM; memset(P2V(as->pd_phys), 0, PAGE_SIZE); return 0; }
struct task *task_create_kernel(const char *n, void (*fn)(void *), void *a, enum task_prio p)
{
    (void)fn; (void)a;
    if (fail_task) return 0;
    struct task *t = !strcmp(n, "firmware-queue") ? &adapter_fake : &worker_fake;
    *t = (struct task){.state = T_BLOCKED, .prio = p, .kstack = (void *)(uintptr_t)0xF0001000};
    return t;
}
void task_start(struct task *t) { CHECK(t->state == T_BLOCKED); t->state = T_READY; }
void task_kill(struct task *t, int c) { (void)c; t->state = T_ZOMBIE; }
void task_reap(struct task *t) { CHECK(t->state == T_ZOMBIE); }
void irq_set_handler(unsigned n, irq_handler_t h) { CHECK(n < 16); irq_fake[n] = h; }
void pic_unmask(unsigned n)
{
    CHECK(irq_fake[n] != 0);
    physical[n < 8 ? 0x21 : 0xA1] &= (uint8_t)~(1u << (n & 7));
    if (n >= 8) physical[0x21] &= (uint8_t)~4u;
}
void pic_mask(unsigned n) { CHECK(n < 16); }
void panic_frame(struct trap_frame *tf, const char *s) { (void)tf; fprintf(stderr, "PANIC %s\n", s); exit(2); }
__asm__(".pushsection .rodata\n.globl biosvm_mouse_stub, biosvm_mouse_stub_end\nbiosvm_mouse_stub:\n.byte 0xcb\nbiosvm_mouse_stub_end:\n.popsection\n");

static uint64_t read_tsc_serialized(void) { return ktime_cycles(); }
#include "../../src/kernel/core/irq_budget.c"
#include "../../src/kernel/core/registry.c"
#include "../../src/kernel/vm/dosvm_pic.c"
#include "../../src/kernel/vm/v86.c"
#include "../../src/kernel/fs/fs_cmos.inc"
#include "../../src/kernel/vm/biosvm.c"
/* fx-ndis: biosvm.c's PnP BIOS family (biosvm_pnp_call, tests/host/acpi/pnpbios_test.c)
 * scopes its port I/O through acpi/device.c. This self-test never calls the PnP BIOS:
 * any use of the port scope is a failure, never a granted port. */
int fw_device_ports_begin(void) { CHECK(!"PnP BIOS port scope opened"); return -ENODEV; }
void fw_device_ports_end(bool committed) { (void)committed; CHECK(!"PnP BIOS port scope closed"); }
bool fw_device_port(uint64_t port, unsigned bits) { (void)port; (void)bits; CHECK(!"PnP BIOS port granted"); return false; }
/* Combined round, VID-3: the inventory's FADT blocks (acpi/events.c). */
#include <ciuki/apm_ports.h>
static bool fadt_fixture;
static struct apm_pm_blocks fadt_blocks;
int acpi_pm_blocks(struct apm_pm_blocks *out)
{
    if (!out || !fadt_fixture) return -2;
    *out = fadt_blocks; return 0;
}
void *(kmalloc)(size_t n) { return malloc(n); }
void kfree(void *p) { free(p); }
uint32_t pmm_alloc_contig(uint32_t pages) { uint32_t p=alloc_page; alloc_page+=pages*PAGE_SIZE; CHECK(alloc_page<sizeof(ram)); return p; }
/* fx-i915 round 12: biosvm_video_rom keeps its option-ROM copy in a NORMAL run. */
uint32_t pmm_alloc_normal_run(uint32_t pages) { return pmm_alloc_contig(pages); }
int kvsnprintf(char *buf,size_t size,const char *fmt,va_list ap) { return vsnprintf(buf,size,fmt,ap); }
static bool fake_accel_live;
bool fbdev_firmware_ready(void) { return !fake_accel_live; }
/* fx-hlplay round 4: a present lease on a linear mode without an accelerator. */
static bool flip_ready;
bool fbdev_flip_firmware_ready(void) { return flip_ready && !fake_accel_live; }
static unsigned video_start_bx, video_start_cx, video_start_dx;
#include "../../src/kernel/core/apm_ports.c"
#include "../../src/kernel/vm/fwinput.c"

/* Exercise the real boot/adapter/safe path. Only the public input queue and
 * unrelated storage/display boundaries are fake; i8042_test covers the queue. */
#include <ciuki/input.h>
#include <ciuki/i8042.h>
#include <ciuki/fbdev.h>
#include <ciuki/storage.h>
static struct i8042_stats public_input;
static unsigned public_events;
static struct fwinput_event public_delivered[16];
static bool safe_input, safe_backend, safe_pass;
void task_sleep_ms(uint32_t ms) { g_ticks += ms; if (worker_until_idle) worker_sleeps++; }
bool input_firmware_begin(gen_t gen)
{
    CHECK(gen && !public_input.active);
    if (reject_queue) return false;
    public_input = (struct i8042_stats){.active = true, .firmware = true, .generation = gen};
    return true;
}
void input_firmware_event(const struct fwinput_event *e, gen_t gen)
{
    CHECK(e && gen == public_input.generation);
    if (public_events < ARRAY_SIZE(public_delivered)) public_delivered[public_events] = *e;
    public_events++;
}
void input_firmware_loss(uint64_t lost) { (void)lost; }
void input_firmware_disable(gen_t gen)
{ CHECK(gen == public_input.generation); public_input.active = false; public_input.quarantined = true; }
void i8042_snapshot(struct i8042_stats *out) { *out = public_input; }
static unsigned native_attempts;
int i8042_init(void)
{
    native_attempts++;
    CHECK(!drivers_input_firmware());
    if (family_disabled(BIOS_INPUT)) return -V86_EIO;
    CHECK(!input_enabled && !lease_count && !irq_fake[1] && !irq_fake[12]);
    public_input = (struct i8042_stats){.active = true, .generation = gen_alloc()};
    return 0;
}
int fbdev_init(void) { CHECK(false); return -ENOSYS; }
const struct fb_device *fbdev_get(void) { static struct fb_device fb; return &fb; }
int ata_init(void) { CHECK(false); return -ENOSYS; }
struct ata_device *ata_device_get(unsigned c, unsigned u) { (void)c; (void)u; CHECK(false); return 0; }
void storage_init(void) {}
bool storage_probe_readonly(const char *selector,unsigned length)
{ (void)selector;(void)length;return false; }
void storage_boot_services_start(struct storage *s,bool disk_log,bool paging)
{ (void)s;(void)disk_log;(void)paging; }
struct storage *storage_get(void) { static struct storage s; return &s; }
/* init.c since fx-shutdownL (b50911069); the fixture's storage is never ready. */
void file_clock_start(int64_t epoch, bool qualified) { (void)epoch; (void)qualified; }
int files_bootstrap(struct vfs *vfs) { CHECK(vfs); return 0; }
void console_write(const char *s, size_t n) { CHECK(s && n); }
int probe_bootlog(void) { CHECK(false); return 1; }
void rec_emit(const char *probe, const char *event, const char *fmt, ...)
{
    char line[240];
    va_list ap;
    va_start(ap, fmt);
    int n = fmt ? vsnprintf(line, sizeof(line), fmt, ap) : 0;
    va_end(ap);
    CHECK(n >= 0 && n < 240 && !strcmp(probe, "safe"));
    if (!fmt) return;
    safe_input |= strstr(line, "input_works=1") != 0;
    safe_backend |= strstr(line, "input=1 backend=firmware") != 0;
    safe_pass |= !strcmp(event, "END") && strstr(line, "status=PASS") != 0;
}
#include "../../src/kernel/drivers/fwinput_adapter.c"
#include "../../src/kernel/core/init.c"
#include "../../src/kernel/probes/safe_probe.c"

void v86_leave(uint32_t saved)
{
    CHECK(saved == 0x12345678);
    longjmp(leave_env, 1);
}

void v86_enter(const struct v86_frame *initial, uint32_t *saved)
{
    CHECK(g_current == vm_thread);
    CHECK(request_mutex.owner != g_current);
    CHECK(cr3 == vm_as.pd_phys);
    for (unsigned p=0;p<65536;p++) {
        bool direct=(fullscreen_io || xddx_native_io) && video_active && !synthetic &&
            (ciuki_vga_port(p) || (fullscreen_io &&
             ((video_dispi && p>=0x1CE && p<0x1D2) || video_bar_port((uint16_t)p,1))));
        for (unsigned i=0;apm_call_running && !synthetic && i<apm_native_count;i++)
            direct=direct || p==apm_native[i];
        CHECK(!!(firmware_bitmap[p/8]&(1u<<(p%8)))!=direct);
    }
    CHECK(firmware_bitmap[8192]==255);
    enters++;
    *saved = 0x12345678;
    tss_set_kernel_stack(*saved);
    g_need_resched = true;
    struct v86_frame live = *initial;
    unsigned function = initial->tf.eax & 0xFF;
    bool mouse_setup_call = initial->tf.cs == 0xF000 && initial->tf.eip == 0x400 &&
                            (initial->tf.eax & 0xFF00) == 0xC200;
    if (mouse_setup_call) mouse_calls++;
    if (video_rom && initial->tf.cs == 0xF000 && initial->tf.eip == 0x700) {
        unsigned ax = initial->tf.eax & 0xFFFF, bl = initial->tf.ebx & 255, bh = (initial->tf.ebx >> 8) & 255;
        CHECK(video_active && firmware.max_call_ms == 2000u && request_ms > 0 && request_ms <= 2000);
        CHECK(vm_memory(0, 0xA0000, 0x20000, true) == ram + 0xA0000);
        CHECK(video_call_count < ARRAY_SIZE(video_calls));
        if (video_call_count < ARRAY_SIZE(video_calls)) video_calls[video_call_count++] = (uint16_t)ax;
        if (t23_timing) g_ticks += t23_call_ms(ax, initial->tf.ebx & 0xFFFF, initial->tf.edx & 0xFFFF);
        if (video_fault_ax && ax==video_fault_ax) execution_fault=2;
        live.tf.eax = ax == video_fail_ax ? 0x014F : 0x004F;
        /* fx-vesaddx: the driver's buffers are its real-mode pages; the
         * client pass-through keeps the private scratch. */
        uint32_t buffer_at = ((uint32_t)initial->es << 4) + (initial->tf.edi & 0xFFFF);
        bool driver_page = buffer_at >= BIOSVM_VIDEO_STATE && buffer_at < BIOSVM_VIDEO_STATE + BIOSVM_VIDEO_STATE_SIZE;
        uint8_t *buffer = ram + buffer_at;
        if (ax == video_fail_ax) { if (!video_fail_sticky) video_fail_ax = 0; }
        else if (ax==0x4F00) {
            if (video_probe_body) {
                memcpy(ram+0xF0780,video_probe_body,video_probe_bytes); live.tf.eip=0x780; video_probes++;
            } else if (video_probe_port) {
                /* fx-e500vid: the Rage Mobility BIOS body of 4F00h reads its
                 * chip ID first (c000:2112 in ax,dx with DX=20E0h, boot 138):
                 * mov dx,port; in ax,dx; mov ax,004Fh; iret. */
                const uint8_t probe[]={0xBA,(uint8_t)video_probe_port,(uint8_t)(video_probe_port>>8),0xED,0xB8,0x4F,0x00,0xCF};
                memcpy(ram+0xF0780,probe,sizeof(probe)); live.tf.eip=0x780; video_probes++;
            }
            CHECK((driver_page || buffer_at==BIOSVM_SCRATCH+0x800) && !memcmp(buffer,"VBE2",4));
            memset(buffer,0,512); memcpy(buffer,"VESA",4); putword(buffer+4,2,video_vbe_version);
            putword(buffer+6,4,0xF0000800u); buffer[10]=video_dac8 ? 1 : 0;
            putword(buffer+14,4,0xF0000900u); putword(buffer+18,2,64);
            putword(buffer+22,4,0xF0000800u); putword(buffer+26,4,0xF0000800u); putword(buffer+30,4,0xF0000800u);
        } else if (ax==0x4F04) {
            CHECK(initial->tf.ecx==15);
            unsigned sub=initial->tf.edx&255;
            if (!sub) live.tf.ebx=video_state_blocks;
            else {
                uint32_t at=((uint32_t)initial->es<<4)+(initial->tf.ebx&0xFFFF);
                unsigned bytes=video_state_blocks*64u;
                CHECK(at>=BIOSVM_VIDEO_STATE && at+bytes<=BIOSVM_VIDEO_STATE+BIOSVM_VIDEO_STATE_SIZE);
                uint8_t *state=bytes ? vm_memory(0,at,bytes,true) : 0;
                CHECK(!bytes || state!=0);
                for (unsigned i=0;state && i<bytes;i++) {
                    uint8_t expected=(uint8_t)((i*37u+i/256u)^0x5Au);
                    if (sub==1) state[i]=expected;
                    else CHECK(sub==2 && state[i]==expected);
                }
                if (sub==1) video_saved_mode=video_current_mode;
                else video_current_mode=video_saved_mode;
            }
        } else if (ax==0x0F00) { live.tf.eax=0x5000|video_current_mode; }
        else if (ax<=0x13) { video_current_mode=ax; panel_bios_mode_set(); }
        else if (ax == 0x4f10) {
            /* VBEDPMSSet: BL=01h, BH=state. No capability query upstream. */
            CHECK(bl==1);
            if (!dpms_caps) live.tf.eax=0x0100;
            else if (dpms_set_failure) live.tf.eax=0x014f;
            else dpms_set=bh;
        }
        else if (ax == 0x4F0B) {
            CHECK(!bl);
            live.tf.ecx=video_normalized_clock ? video_normalized_clock : initial->tf.ecx;
        }
        else if (ax == 0x4F02) {
            unsigned number=initial->tf.ebx&0x1FF;
            CHECK(!(initial->tf.ebx & 0x3600));
            if (number>=0x100 && (!video_mode(number) || (video_mode(number)->windowed && (initial->tf.ebx&0x4000)))) live.tf.eax=0x014F;
            else {
                if(initial->tf.ebx&0x800) { CHECK(driver_page || (initial->es==BIOSVM_SCRATCH>>4 && initial->tf.edi==0x900)); memcpy(video_crtc,buffer,59); }
                video_set_bx = (uint16_t)initial->tf.ebx;
                video_current_mode = (uint16_t)number;
                panel_bios_mode_set();
                video_dac_bits = 6; video_bank = 0;
            }
        } else if (ax == 0x4F01) {
            const struct video_mode *v=video_mode(initial->tf.ecx&0x1FF);
            CHECK(driver_page || (initial->es == BIOSVM_SCRATCH >> 4 && (initial->tf.edi == 0x800 || initial->tf.edi == 0x900)));
            uint8_t *m = vm_memory(0, buffer_at, 256, true);
            CHECK(m != 0);
            if (!v || !m) live.tf.eax=0x014F;
            else {
                memset(m, 0, 256); m[0] = v->windowed ? 0x1B : 0x9B; m[2]=7; m[24] = 1; m[25] = v->bpp; m[27] = v->bpp==8 ? 4 : 6;
                putword(m+4,2,video_granularity/1024); putword(m+6,2,64);
                m[2]=video_window_number ? 0 : 7;m[2+video_window_number]=7;
                putword(m+8+2*video_window_number,2,video_window_start>>4);
                unsigned pitch=v->width*(v->bpp/8u);
                putword(m + 16, 2, pitch); putword(m + 18, 2, v->width); putword(m + 20, 2, v->height); putword(m + 50, 2, pitch);
                if (v->bpp==16) { m[31]=5;m[32]=11;m[33]=6;m[34]=5;m[35]=5; }
                if (v->bpp==32) { m[31]=8;m[32]=16;m[33]=8;m[34]=8;m[35]=8;m[37]=8;m[38]=24; }
                memcpy(m+54,m+31,8);
                if (!v->windowed) putword(m + 40, 4, 0xE0000000);
            }
        } else if (ax==0x4F06) { live.tf.ebx=640;live.tf.ecx=640;live.tf.edx=1024; }
        else if (ax==0x4F07) {
            if (initial->tf.ebx==0x80) g_ticks+=17;
            video_start_bx=initial->tf.ebx&0xFFFF; video_start_cx=initial->tf.ecx&0xFFFF; video_start_dx=initial->tf.edx&0xFFFF;
        }
        else if (ax==0x4F08) {
            if (!bl) video_dac_bits=video_dac8 && bh>=8 ? 8 : 6;
            live.tf.ebx=video_dac_bits<<8;
        }
        else if (ax==0x4f09) {
            unsigned count=initial->tf.ecx&0xFFFF, first=initial->tf.edx&0xFFFF;
            CHECK(count<=256 && first<=256-count);
            if (count<=256 && first<=256-count) {
                if (bl==1) memcpy(buffer,video_palette+first*4,count*4);
                else { CHECK(bl==0 || bl==0x80); memcpy(video_palette+first*4,buffer,count*4); }
            }
        }
        else if (ax==0x4F05) {
            /* The window size is independent of its positioning unit. */
            CHECK((initial->tf.ebx&0xFFFF)==video_window_number);
            unsigned bank=initial->tf.edx&0xFFFF;
            CHECK(bank*video_granularity+65536<=sizeof(video_vram));
            memcpy(video_vram+video_bank*video_granularity,ram+video_window_start,65536);
            video_bank=bank;
            memcpy(ram+video_window_start,video_vram+video_bank*video_granularity,65536);
        }
        else if (ax==0x4F11 || ax==0x4F15) live.tf.eax=0x0100; /* no PanelID, no DDC in this BIOS */
        else if (ax==0x4F14) {
            /* fx-panelbios: S3 get/set active display (savage_vbe.h). */
            unsigned bx=initial->tf.ebx&0xFFFF;
            CHECK(panel_model && (bx==0x0103 || bx==0x0003));
            if (bx==panel_refuse) live.tf.eax=0x014F;
            else if (bx==0x0103) live.tf.ecx=0xA0|panel_devices;
            else {
                panel_devices=initial->tf.ecx&0xF; panel_lcd_on=!!(initial->tf.ecx&2);
                if (panel_lcd_on && !panel_bios_darkens) panel_sr[0x31]|=0x10;
                else if (panel_bios_darkens) panel_sr[0x31]&=~0x10;
            }
        }
        else if (ax == 0x4F03) live.tf.ebx = video_readback ? video_readback :
            video_current_mode | (video_mode(video_current_mode) && video_mode(video_current_mode)->windowed ? 0 : 0x4000);
        else CHECK(false);
    }
    if (setjmp(leave_env)) {
        if (video_native_io) ram[0xF0700]=0xCF;
        sti();
        return;
    }
    for (unsigned steps = 0; steps < 1000; steps++) {
        uint8_t *code = vm_memory(0, (live.tf.cs << 4) + live.tf.eip, 2, false);
        CHECK(code != 0);
        if (!code)
            exit(2);
        if (code[0] == 0xCF && !request_regs.interrupt)
            g_ticks += reflection_ticks;
        if (mouse_setup_call && code[0] == 0xCF) {
            g_ticks += setup_ticks;
            if ((int)function == mouse_error_function) {
                live.tf.eax = mouse_error_ax;
                uint8_t *saved_flags = vm_memory(0, (live.tf.user_ss << 4) + live.tf.user_esp + 4, 2, true);
                CHECK(saved_flags);
                putword(saved_flags, 2, getword(saved_flags, 2) | mouse_error_flags);
            }
        }
        if (execution_fault == 1) {
            live.tf.vector = 14;
        } else if (execution_fault == 3) {
            live.tf.vector = 6;
        } else if (execution_fault == 2) {
            /* Non-trapping CLI/JMP-style firmware overrun: timer catches it. */
            g_ticks = firmware.deadline;
            live.tf.vector = 0x20;
        } else if (code[0] == 0xB0) {
            live.tf.eax = (live.tf.eax & ~0xFFu) | code[1];
            live.tf.eip += 2;
            continue;
        } else if (code[0] == 0x24) {
            live.tf.eax = (live.tf.eax & ~255u) | ((live.tf.eax & 255u) & code[1]);
            live.tf.eip += 2;
            continue;
        } else if (code[0] >= 0xB8 && code[0] <= 0xBB) {
            uint32_t *regs[] = {&live.tf.eax, &live.tf.ecx, &live.tf.edx, &live.tf.ebx};
            uint32_t *reg = regs[code[0] - 0xB8];
            *reg = (*reg & ~0xFFFFu) | getword(code + 1, 2);
            live.tf.eip += 3;
            continue;
        } else if (code[0] == 0x8E && code[1] == 0xD8) {
            live.ds = (uint16_t)live.tf.eax;
            live.tf.eip += 2;
            continue;
        } else if (code[0] == 0xA3) {
            /* Ordinary guest MOV [moffs16],AX; the V86 CPU executes this
             * without a trap. Use the production VM mapping permission. */
            uint8_t *p = vm_memory(0, (live.ds << 4) + getword(code + 1, 2), 2, true);
            CHECK(p != 0);
            if (!p) exit(2);
            putword(p, 2, live.tf.eax);
            live.tf.eip += 3;
            continue;
        } else if (code[0] == 0x80 && code[1] == 0xFC) {
            live.tf.eflags &= ~V86_ZF;
            if (((live.tf.eax >> 8) & 0xFF) == code[2]) live.tf.eflags |= V86_ZF;
            live.tf.eip += 3;
            continue;
        } else if (code[0] == 0x74) {
            live.tf.eip += 2;
            if (live.tf.eflags & V86_ZF) live.tf.eip += (int8_t)code[1];
            continue;
        } else if (code[0] == 0xCA || code[0] == 0xCB) {
            /* fx-25: RETF / RETF imm16 run natively in V86 mode (not
             * IOPL-sensitive): pop IP and CS, then discard imm16 bytes. */
            uint8_t *st = vm_memory(0, (live.tf.user_ss << 4) + (uint16_t)live.tf.user_esp, 4, false);
            CHECK(st != 0); if (!st) exit(2);
            uint16_t extra = code[0] == 0xCA ? (uint16_t)getword(code + 1, 2) : 0;
            live.tf.eip = getword(st, 2); live.tf.cs = getword(st + 2, 2);
            live.tf.user_esp = (uint16_t)(live.tf.user_esp + 4 + extra);
            continue;
        } else if (code[0] == 0xF8 || code[0] == 0xF9) {
            live.tf.eflags = (live.tf.eflags & ~1u) | (code[0] == 0xF9);
            live.tf.eip++;
            continue;
        } else if (code[0]>=0xEC && code[0]<=0xEF &&
                   !(firmware_bitmap[(uint16_t)live.tf.edx/8]&(1u<<(live.tf.edx%8))) &&
                   (code[0]==0xEC || code[0]==0xEE ||
                    !(firmware_bitmap[((uint16_t)live.tf.edx+1)/8]&(1u<<((live.tf.edx+1)%8))))) {
            unsigned width=code[0]&1 ? 2 : 1;
            if (code[0]&2) {
                if (width==1) outb((uint16_t)live.tf.edx,(uint8_t)live.tf.eax);
                else cpu_outw((uint16_t)live.tf.edx,(uint16_t)live.tf.eax);
            } else {
                uint32_t value=width==1 ? inb((uint16_t)live.tf.edx) : cpu_inw((uint16_t)live.tf.edx);
                live.tf.eax=(live.tf.eax&~(width==1 ? 255u : 65535u))|value;
            }
            video_native_io++;
            if (video_preempt_io) { video_preempt_io=false;sti();schedule(); }
            live.tf.eip++;continue;
        } else if (code[0]>=0xE4 && code[0]<=0xE7 &&
                   !(firmware_bitmap[code[1]/8]&(1u<<(code[1]%8))) &&
                   (!(code[0]&1) || !(firmware_bitmap[(code[1]+1u)/8]&(1u<<((code[1]+1u)%8))))) {
            /* fx-apm2: IN/OUT imm8 the TSS bitmap admits run natively. */
            unsigned width=code[0]&1 ? 2 : 1;
            if (code[0]&2) {
                if (smi_model && code[1]==0xb2 && width==1) {
                    hw_writes++; physical[0xb2]=(uint8_t)live.tf.eax;
                    if ((live.tf.eax&255u)==smi_command) {
                        /* Handler: request found in the guest's saved state;
                         * AH=00h, CF and PF cleared on RSM. */
                        smi_guest++;
                        live.tf.eax&=~0xFF00u;
                        live.tf.eflags&=~(1u|FAKE_PF);
                    }
                } else if (width==1) outb(code[1],(uint8_t)live.tf.eax);
                else cpu_outw(code[1],(uint16_t)live.tf.eax);
            } else {
                uint32_t value=width==1 ? inb(code[1]) : cpu_inw(code[1]);
                live.tf.eax=(live.tf.eax&~(width==1 ? 255u : 65535u))|value;
            }
            apm_native_io++;
            live.tf.eip+=2;continue;
        } else if (code[0] == 0x0C) {
            /* OR AL,imm8: ZF and PF from the result (CF/OF cleared). */
            uint8_t al=(uint8_t)(live.tf.eax|code[1]);
            live.tf.eax=(live.tf.eax&~255u)|al;
            live.tf.eflags&=~(1u|FAKE_PF|V86_ZF);
            if (!al) live.tf.eflags|=V86_ZF;
            if (!(__builtin_popcount(al)&1)) live.tf.eflags|=FAKE_PF;
            live.tf.eip+=2;
            continue;
        } else if (code[0] == 0x7A && (live.tf.eflags & FAKE_PF) && (int8_t)code[1] == -2) {
            /* JP $ with PF set: spins until the timer reaches the deadline. */
            g_ticks = firmware.deadline;
            live.tf.vector = 0x20;
        } else if (code[0] == 0x7A) {
            live.tf.eip += 2;
            if (live.tf.eflags & FAKE_PF) live.tf.eip += (int8_t)code[1];
            continue;
        } else if (code[0] == 0x90) {
            live.tf.eip++;
            if (!firmware.shadow)
                continue;
            live.tf.vector = 1;
        } else {
            live.tf.vector = 13;
        }
        biosvm_trap(&live.tf);
        if (!execution_fault && code[0] == 0xE4)
            CHECK((live.tf.eax & 0xFF) == ((code[1]==0x80 || code[1]==0xED) ? 255 :
                cmos_model && code[1]==0x71 ? cmos_values[firmware.rtc_index&0x7F] :
                cmos_model && code[1]==0x73 ? cmos_upper[apm_cmos_upper_index&0x7F] : physical[code[1]]));
        sti();
    }
    CHECK(false);
    exit(2);
}

bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t d)
{
    CHECK(flags & V86_IF);
    if (q == &wake && worker_until_idle) {
        CHECK(++worker_waits <= 4); /* stuck readiness must fail, not hang */
        if (worker_waits > 4) exit(2);
        if (!cond(arg)) longjmp(worker_idle_env, 1);
        return true;
    }
    if (q == &completion && request_pending) {
        struct task *old = g_current;
        switch_fake(vm_thread);
        if (apm_deadline_active) { g_ticks += apm_queue_delay; apm_queue_delay = 0; }
        request_result = run_vm(&request_regs, request_ms, request_test);
        request_pending = false;
        request_done = true;
        switch_fake(old);
        if (request_regs.interrupt == 0x15) g_ticks += completion_delay;
    } else if (!cond(arg)) {
        g_ticks = d;
    }
    return cond(arg);
}

/* Decoder tests use a memory policy unrelated to the runtime's layout. */
static uint8_t permissions[256];
static void *test_memory(void *arg, uint32_t linear, unsigned n, bool write)
{
    (void)arg;
    if (!n || linear >= 0x100000 || n > 0x100000 - linear)
        return 0;
    for (unsigned p = linear / PAGE_SIZE; p <= (linear + n - 1) / PAGE_SIZE; p++)
        if (!(permissions[p] & 1) || (write && !(permissions[p] & 2)))
            return 0;
    return ram + linear;
}
static uint8_t test_in(void *arg, uint16_t p) { (void)arg; return inb(p); }
static void test_out(void *arg, uint16_t p, uint8_t b) { (void)arg; outb(p, b); }
static struct v86 v;
static struct v86_frame f;
static void fixture(const uint8_t *code, unsigned n)
{
    memset(ram, 0, 0x100000);
    memset(permissions, 3, sizeof(permissions));
    const struct v86_ops ops = {test_memory, test_in, test_out, 0};
    v86_init(&v, &ops);
    CHECK(v86_begin(&v, 0, 100) == 0);
    f = (struct v86_frame){.tf = {.cs = 0x2000, .eip = 0x100, .eflags = V86_VM | V86_IF | 2,
                                    .user_ss = 0x3000, .user_esp = 0x1000}, .ds = 0x4000, .es = 0x5000, .fs = 0x6000, .gs = 0x7000};
    memcpy(ram + 0x20100, code, n);
    hw_writes = hw_reads = 0;
}
#define FIX(...) do { const uint8_t c[] = {__VA_ARGS__}; fixture(c, sizeof(c)); } while (0)
static void ivt(unsigned vector, uint16_t cs, uint16_t ip)
{
    ram[vector * 4] = (uint8_t)ip; ram[vector * 4 + 1] = ip >> 8;
    ram[vector * 4 + 2] = (uint8_t)cs; ram[vector * 4 + 3] = cs >> 8;
}

static void test_flags_interrupts(void)
{
    FIX(0xFA, 0xFB, 0x9C, 0x9D);
    CHECK(v86_emulate(&v, &f) == 0 && !v.vif && (f.tf.eflags & V86_IF));
    CHECK(v86_emulate(&v, &f) == 0 && v.vif && v.shadow && (f.tf.eflags & V86_TF));
    CHECK(v86_emulate(&v, &f) == 0 && !v.shadow && !(f.tf.eflags & V86_TF));
    CHECK(f.tf.user_esp == 0xFFE && getword(ram + 0x30FFE, 2) == 0x202);
    putword(ram + 0x30FFE, 2, 0xFFFF);
    CHECK(v86_emulate(&v, &f) == 0 && v.vif && !(f.tf.eflags & (0x3000 | 0x4000 | V86_TF)));
    FIX(0x66, 0x9C, 0x66, 0x9D);
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.user_esp == 0xFFC);
    CHECK(getword(ram + 0x30FFC, 4) == 0x202);
    putword(ram + 0x30FFC, 4, UINT32_MAX & ~V86_IF);
    CHECK(v86_emulate(&v, &f) == 0 && !v.vif && (f.tf.eflags & V86_IF));
    FIX(0xCD, 0x16);
    ivt(0x16, 0xF000, 0x1234);
    v.sentinel_cs = 0x2000; v.sentinel_ip = 0x102; v.sentinel_ss = 0x3000; v.sentinel_sp = 0x1000;
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.cs == 0xF000 && f.tf.eip == 0x1234 && !v.vif);
    CHECK(f.tf.user_esp == 0xFFA && getword(ram + 0x30FFA, 2) == 0x102);
    CHECK(getword(ram + 0x30FFC, 2) == 0x2000 && getword(ram + 0x30FFE, 2) == 0x202);
    ram[0xF1234] = 0xCF;
    CHECK(v86_emulate(&v, &f) == 1 && v.state == V86_DONE && f.tf.user_esp == 0x1000);
    FIX(0xCD, 0x16); ivt(0x16, 0xF000, 0x1234); f.tf.user_esp = 4;
    CHECK(!v86_emulate(&v, &f) && f.tf.user_esp == 0xFFFE);
    CHECK(getword(ram + 0x3FFFE, 2) == 0x102 && getword(ram + 0x30000, 2) == 0x2000);
    ram[0xF1234] = 0xCF;
    CHECK(!v86_emulate(&v, &f) && f.tf.user_esp == 4 && f.tf.cs == 0x2000 && f.tf.eip == 0x102);
    FIX(0x66, 0xCF);
    putword(ram + 0x31000, 4, 0x888); putword(ram + 0x31004, 4, 0x1234);
    putword(ram + 0x31008, 4, 0xFFFFFFFF);
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.cs == 0x1234 && f.tf.eip == 0x888 && f.tf.user_esp == 0x100C);
    CHECK((f.tf.eflags & (0x3000 | 0x4000 | V86_TF)) == 0);
    FIX(0xCC); ivt(3, 0xF000, 0x222);
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.eip == 0x222);
    FIX(0xCE); ivt(4, 0xF000, 0x333);
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.eip == 0x101);
    f.tf.eip = 0x100; f.tf.eflags |= 0x800;
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.eip == 0x333);
    FIX(0xFA, 0xFB, 0xFB);
    CHECK(!v86_emulate(&v, &f)); CHECK(!v86_emulate(&v, &f));
    CHECK(!v86_emulate(&v, &f) && !v.shadow && !(f.tf.eflags & V86_TF));
    FIX(0xFA, 0xFB);
    CHECK(!v86_emulate(&v, &f)); CHECK(!v86_emulate(&v, &f));
    CHECK(!v86_debug_step(&v, &f) && !v.shadow);
    /* fx-acc27: PMODE/W 1.33 reads CR0 in V86 under every host and writes
     * the same value back at termination (img26 acc-dos-extenders: #GP at
     * 1350:0544, 0F 20 C0). Reads give one stable value; only that value
     * may be written; other control registers and changes still fault. */
    FIX(0x0F, 0x20, 0xC0);
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.eax == 0x80000033u && f.tf.eip == 0x103);
    FIX(0x66, 0x0F, 0x20, 0xC6); f.tf.esi = 0x12345678;
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.esi == 0x80000033u && f.tf.eip == 0x104);
    FIX(0x0F, 0x22, 0xC3); f.tf.ebx = 0x80000033u;
    CHECK(v86_emulate(&v, &f) == 0 && f.tf.eip == 0x103);
    FIX(0x0F, 0x22, 0xC0); f.tf.eax = 0x80000032u;
    CHECK(v86_emulate(&v, &f) == -EFAULT && f.tf.eip == 0x100);
    FIX(0x0F, 0x20, 0xD8);
    CHECK(v86_emulate(&v, &f) == -EFAULT && f.tf.eip == 0x100);
    FIX(0x0F, 0x09);
    CHECK(v86_emulate(&v, &f) == -EFAULT && v.fault.cs == 0x2000 && v.fault.ip == 0x100 && v.fault.bytes[0] == 0x0F);
    FIX(0xF0, 0xFA);
    CHECK(v86_emulate(&v, &f) == -EFAULT);
    FIX(0x66, 0xCF); putword(ram + 0x31000, 4, 0x10000);
    CHECK(v86_emulate(&v, &f) == -EFAULT);
    FIX(0xCD, 9); ivt(9, 0xF000, 1); permissions[0x30] = 1;
    CHECK(v86_emulate(&v, &f) == -EFAULT && f.tf.user_esp == 0x1000);
    uint8_t prefixes[16]; memset(prefixes, 0x66, sizeof(prefixes)); prefixes[15] = 0xFA;
    fixture(prefixes, sizeof(prefixes));
    CHECK(v86_emulate(&v, &f) == -EFAULT);
}

static void test_io_decoder(void)
{
    static const uint8_t ops[] = {0xE4,0xE5,0xE6,0xE7,0xEC,0xED,0xEE,0xEF};
    for (unsigned k = 0; k < ARRAY_SIZE(ops); k++) {
        for (unsigned size = 0; size < 2; size++) {
            uint8_t code[] = {0x66, ops[k], 0x60};
            fixture(code + !size, sizeof(code) - !size);
            f.tf.edx = 0x60; f.tf.eax = 0xABCDEF7B; physical[0x60] = 0x55;
            int rc = v86_emulate(&v, &f);
            if (ops[k] & 1) {
                CHECK(rc == -V86_EPERM && !hw_reads && !hw_writes);
            } else {
                CHECK(rc == 0);
                CHECK((ops[k] & 2) ? hw_writes == 1 && physical[0x60] == 0x7B :
                                      hw_reads == 1 && f.tf.eax == 0xABCDEF55);
                CHECK(f.tf.eip == 0x100 + size + (ops[k] < 0xE8 ? 2u : 1u));
            }
        }
    }
    static const uint8_t prefixes[] = {0x26,0x2E,0x36,0x3E,0x64,0x65};
    static const uint32_t bases[] = {0x50000,0x20000,0x30000,0x40000,0x60000,0x70000};
    for (unsigned k = 0; k < ARRAY_SIZE(prefixes); k++) {
        uint8_t code[] = {prefixes[k], 0xF3, 0x6E}; fixture(code, sizeof(code));
        f.tf.esi = 0x20; f.tf.ecx = 2; f.tf.edx = 0x64;
        ram[bases[k] + 0x20] = 0x11; ram[bases[k] + 0x21] = 0x22;
        CHECK(!v86_emulate(&v, &f) && f.tf.eip == 0x100 && f.tf.ecx == 1 && physical[0x64] == 0x11);
        CHECK(!v86_emulate(&v, &f) && f.tf.eip == 0x103 && f.tf.ecx == 0 && physical[0x64] == 0x22);
    }
    FIX(0x67, 0xF2, 0x26, 0x6C);
    f.tf.edx = 0x60; f.tf.edi = 0x33; f.tf.ecx = 2; physical[0x60] = 0xAB;
    f.tf.eflags |= 0x400;
    CHECK(!v86_emulate(&v, &f) && ram[0x50033] == 0xAB && f.tf.edi == 0x32);
    CHECK(!v86_emulate(&v, &f) && ram[0x50032] == 0xAB && f.tf.ecx == 0);
    FIX(0xF3, 0x6C); f.tf.ecx = 0; f.tf.edi = UINT32_MAX;
    CHECK(!v86_emulate(&v, &f) && !hw_reads && f.tf.eip == 0x102);
    FIX(0x67, 0x6C); f.tf.edx = 0x60; f.tf.edi = 0x10000;
    CHECK(v86_emulate(&v, &f) == -EFAULT && !hw_reads);
    FIX(0x6C); f.tf.edx = 0x60; permissions[0x50] = 1;
    CHECK(v86_emulate(&v, &f) == -EFAULT && !hw_reads);
    FIX(0x6D); f.tf.edx = 0x60;
    CHECK(v86_emulate(&v, &f) == -V86_EPERM && !hw_reads);
    FIX(0x66, 0x6F); f.tf.edx = 0x60;
    CHECK(v86_emulate(&v, &f) == -V86_EPERM && !hw_writes);
    FIX(0x6E); f.tf.edx = 0x60; f.tf.esi = 0xFFFF; ram[0x4FFFF] = 0x12;
    CHECK(!v86_emulate(&v, &f) && (uint16_t)f.tf.esi == 0 && physical[0x60] == 0x12);
}

/* F3 copies may span discontiguous private physical pages. A validator
 * pointer is never permission to dereference a whole range. */
static unsigned copied, private_io;
static uint32_t private_value;
static void *paged_memory(void *arg, uint32_t linear, unsigned n, bool write)
{ return test_memory(arg,linear,n,write) ? ram + (linear ^ 0x1000) : 0; }
static int paged_copy(void *arg, uint32_t linear, void *buffer, unsigned n, bool write)
{
    if (!paged_memory(arg,linear,n,write)) return -EFAULT;
    uint8_t *b=buffer;
    for (unsigned i=0;i<n;i++) {
        if (write) ram[(linear+i)^0x1000]=b[i];
        else b[i]=ram[(linear+i)^0x1000];
    }
    copied++; return 0;
}
static int private_port(void *arg, uint16_t port, unsigned width, bool write, uint32_t *value)
{
    (void)arg; CHECK(port==0x300 && width==4); private_io++;
    if (write) private_value=*value; else *value=0x12345678;
    return 0;
}
static int private_interrupt(void *arg, struct v86_frame *frame, uint8_t vector)
{ (void)arg; CHECK(vector==0xFE); frame->tf.eax=0x1234; return 0; }
static void paged_fixture(const uint8_t *code, unsigned n)
{
    fixture(code,n); memcpy(ram+0x21100,code,n);
    v.ops.memory=paged_memory; v.copy=paged_copy; v.io=private_port;
    copied=private_io=0;
}
static void test_dos_private_decode(void)
{
    static const uint8_t flags_code[]={0x66,0x9C,0x66,0x9D};
    paged_fixture(flags_code,sizeof(flags_code)); f.tf.user_esp=0x1002;
    CHECK(!v86_emulate(&v,&f) && f.tf.user_esp==0xFFE && copied==1);
    uint8_t value[4]; CHECK(!paged_copy(0,0x30FFE,value,4,false) && getword(value,4)==0x202);
    CHECK(!v86_emulate(&v,&f) && f.tf.user_esp==0x1002 && v.vif);
    static const uint8_t out_code[]={0xF3,0x66,0x67,0x64,0x6F};
    paged_fixture(out_code,sizeof(out_code)); f.tf.edx=0x300; f.tf.ecx=2; f.tf.esi=0xFFF;
    putword(value,4,0xABCDEF12); CHECK(!paged_copy(0,0x60FFF,value,4,true));
    CHECK(!v86_emulate(&v,&f) && private_value==0xABCDEF12 && private_io==1 && f.tf.esi==0x1003 && f.tf.ecx==1 && f.tf.eip==0x100);
    permissions[0x61]=0;
    CHECK(v86_emulate(&v,&f)==-EFAULT && private_io==1 && f.tf.esi==0x1003 && f.tf.ecx==1);
    static const uint8_t in_code[]={0xF2,0x66,0x67,0x6D};
    paged_fixture(in_code,sizeof(in_code)); f.tf.edx=0x300; f.tf.edi=0xFFF; f.tf.ecx=1;
    CHECK(!v86_emulate(&v,&f) && private_io==1 && f.tf.edi==0x1003 && !f.tf.ecx && f.tf.eip==0x104);
    CHECK(!paged_copy(0,0x50FFF,value,4,false) && getword(value,4)==0x12345678);
    paged_fixture(in_code,sizeof(in_code)); f.tf.edx=0x300; f.tf.edi=0xFFFD; f.tf.ecx=1;
    CHECK(v86_emulate(&v,&f)==-EFAULT && !private_io && f.tf.edi==0xFFFD && f.tf.ecx==1);
    static const uint8_t int_code[]={0xFA,0xFB,0xCD,0xFE};
    paged_fixture(int_code,sizeof(int_code)); v.interrupt=private_interrupt;
    CHECK(!v86_emulate(&v,&f)); CHECK(!v86_emulate(&v,&f) && v.shadow);
    CHECK(!v86_emulate(&v,&f) && f.tf.eax==0x1234 && f.tf.eip==0x104 && !v.shadow && !(f.tf.eflags&V86_TF));
    /* Invalid IRET targets cannot change SP or the frame, even when all
     * stack words are valid and span physical pages. */
    static const uint8_t iret_code[]={0x66,0xCF};
    paged_fixture(iret_code,sizeof(iret_code)); f.tf.user_esp=0xFFF;
    uint8_t words[12]; putword(words,4,0x123); putword(words+4,4,0x6000); putword(words+8,4,0x202);
    CHECK(!paged_copy(0,0x30FFF,words,12,true)); permissions[0x60]=0;
    CHECK(v86_emulate(&v,&f)==-EFAULT && f.tf.user_esp==0xFFF && f.tf.eip==0x100);
}

static void port_write(unsigned p, unsigned x) { uint32_t value = x; CHECK(!v86_io(&v, (uint16_t)p, 1, true, &value)); }
static unsigned port_read(unsigned p) { uint32_t value = 0; CHECK(!v86_io(&v, (uint16_t)p, 1, false, &value)); return value; }
static void test_devices_deadline(void)
{
    FIX(0xF4);
    ivt(9, 0xF000, 0x100); ivt(0x74, 0xF000, 0x200);
    v86_irq_raise(&v, 12); v86_irq_raise(&v, 1);
    CHECK(v86_irq_deliver(&v, &f) == 1 && f.tf.eip == 0x100 && v.pic[0].isr == 2);
    v.vif = true;
    CHECK(v86_irq_deliver(&v, &f) == 0); /* IRQ1 in service blocks IRQ2 */
    port_write(0x20, 0x0B); CHECK(port_read(0x20) == 2);
    port_write(0x20, 0x61);
    CHECK(v86_irq_deliver(&v, &f) == 1 && f.tf.eip == 0x200 && v.pic[0].isr == 4 && v.pic[1].isr == 16);
    port_write(0xA0, 0x20); CHECK(!v.pic[1].isr && v.pic[0].isr == 4);
    port_write(0x20, 0x62); CHECK(!v.pic[0].isr);
    port_write(0x21, 0xFF); CHECK(port_read(0x21) == 0xFF);
    v86_irq_raise(&v, 1); v.vif = true;
    CHECK(!v86_irq_deliver(&v, &f));
    port_write(0x20, 0x0A); CHECK(port_read(0x20) & 2);
    port_write(0x20, 0x11); port_write(0x21, 0x28); port_write(0x21, 4); port_write(0x21, 1);
    CHECK(v.pic[0].base == 0x28 && !v.pic[0].init && !v.pic[0].auto_eoi);
    port_write(0x20, 0xC1); CHECK(v.pic[0].priority == 1);
    port_write(0x20, 0x0C); v86_irq_raise(&v, 3);
    CHECK(port_read(0x20) == 0x83 && v.pic[0].isr == 8);
    port_write(0x20, 0xE3); CHECK(!v.pic[0].isr && v.pic[0].priority == 3);
    /* No clock_us: whole ticks (100 ms = 119318 PIT clocks). */
    v.ticks = 100; uint16_t expected = (uint16_t)(0u - 119318u);
    port_write(0x43, 0); v.ticks = 500;
    CHECK(port_read(0x40) == (expected & 0xFF)); CHECK(port_read(0x40) == expected >> 8);
    port_write(0x43, 0x36); port_write(0x40, 0x12); port_write(0x61, 0xFF);
    CHECK((port_read(0x61) & 0xCF) == 0x0F && !hw_writes); /* virtual bits 0-3 only */
    v.rtc_valid = true; v.rtc[0x12] = 0x56;
    port_write(0x70, 0x92); port_write(0x71, 0xAA);
    CHECK(port_read(0x70) == 0x92 && port_read(0x71) == 0x56 && !hw_writes && !hw_reads);
    uint32_t val = 0;
    CHECK(v86_io(&v, 0x80, 1, true, &val) == -V86_EPERM && v.stats.disallowed_io == 1);
    CHECK(v86_io(&v, 0xFFFF, 4, false, &val) == -V86_EPERM && !hw_writes);
    FIX(0xF4);
    CHECK(v86_emulate(&v, &f) == 2 && v.state == V86_HALTED);
    ivt(9, 0xF000, 0x100); v86_irq_raise(&v, 1);
    CHECK(v86_irq_deliver(&v, &f) == 1 && v.state == V86_RUNNING);
    CHECK(!v86_check_deadline(&v, 99));
    CHECK(v86_check_deadline(&v, 100) == -V86_ETIMEDOUT && v.state == V86_DISABLED);
    CHECK(v86_check_deadline(&v, 101) == -V86_ETIMEDOUT && v.stats.timeouts == 1);
    CHECK(v86_begin(&v, 102, 100) == -V86_EIO);
    v.state = V86_IDLE;
    CHECK(!v86_begin(&v, UINT64_MAX - 10, 20));
    CHECK(!v86_check_deadline(&v, UINT64_MAX)); CHECK(v86_check_deadline(&v, 9) == -V86_ETIMEDOUT);
    /* Exhaustive byte-port policy: no other port can reach hardware,
     * irrespective of the virtual device's current register state. */
    FIX(0xFA);
    v.rtc_valid = true;
    for (unsigned port = 0; port < 65536; port++) {
        unsigned before = hw_writes;
        val = 0;
        int rc = v86_io(&v, (uint16_t)port, 1, true, &val);
        bool pass = port == 0x60 || port == 0x64;
        bool modeled = port == 0x20 || port == 0x21 || port == 0xA0 || port == 0xA1 ||
                       (port >= 0x40 && port <= 0x43) || port == 0x61 || port == 0x70 || port == 0x71;
        CHECK(hw_writes == before + pass && rc == (pass || modeled ? 0 : -V86_EPERM));
    }
    CHECK(hw_writes == 2);
    FIX(0xFA, 0xFB, 0xF4); ivt(9, 0xF000, 0x55);
    CHECK(!v86_emulate(&v, &f)); v86_irq_raise(&v, 1);
    CHECK(!v86_irq_deliver(&v, &f));
    CHECK(!v86_emulate(&v, &f) && v.shadow);
    CHECK(!v86_irq_deliver(&v, &f));
    CHECK(v86_emulate(&v, &f) == 2 && !v.shadow);
    CHECK(v86_irq_deliver(&v, &f) == 1 && f.tf.eip == 0x55);
}

static void test_input_decoders(void)
{
    struct fwinput_decoder d = {0};
    struct fwinput_event ev[FWINPUT_CAPACITY + 1];
    fwinput_decode_scan(&d, 0x1E, 1); fwinput_decode_scan(&d, 0x1E, 2);
    fwinput_decode_bios(&d, 0x1E61, 2); fwinput_decode_scan(&d, 0x9E, 3);
    CHECK(fwinput_decode_poll(&d, ev, 10) == 3);
    CHECK(ev[0].type == FWINPUT_KEY && ev[0].code == 0x1E && ev[0].value == 1);
    CHECK(ev[1].type == FWINPUT_TEXT && ev[1].value == 'a');
    CHECK(ev[2].type == FWINPUT_KEY && ev[2].value == 0 && ev[2].tick == 3);
    fwinput_decode_scan(&d, 0xE0, 4); fwinput_decode_scan(&d, 0x1D, 4);
    fwinput_decode_scan(&d, 0xE0, 5); fwinput_decode_scan(&d, 0x9D, 5);
    CHECK(fwinput_decode_poll(&d, ev, 10) == 2 && ev[0].code == 0x11D && ev[1].value == 0);
    static const uint8_t pause[] = {0xE1,0x1D,0x45,0xE1,0x9D,0xC5};
    for (unsigned i = 0; i < sizeof(pause); i++) fwinput_decode_scan(&d, pause[i], 6);
    CHECK(fwinput_decode_poll(&d, ev, 10) == 2 && ev[0].code == 0x145 && ev[1].value == 0);
    /* G4 (KB-12): the firmware's set-1 Windows and Application keys, E0 5B, E0 5C, E0 5D. */
    static const uint8_t windows[] = {0xE0,0x5B,0xE0,0xDB,0xE0,0x5C,0xE0,0xDC,0xE0,0x5D,0xE0,0xDD};
    for (unsigned i = 0; i < sizeof(windows); i++) fwinput_decode_scan(&d, windows[i], 6);
    CHECK(fwinput_decode_poll(&d, ev, 10) == 6 && ev[0].code == 0x15B && ev[0].value == 1 && ev[1].code == 0x15B &&
          ev[1].value == 0 && ev[2].code == 0x15C && ev[4].code == 0x15D && ev[5].value == 0);
    fwinput_decode_scan(&d, 0xFA, 7); fwinput_decode_scan(&d, 0xFE, 7);
    fwinput_decode_scan(&d, 0xE0, 7); fwinput_decode_scan(&d, 0x2A, 7);
    fwinput_decode_bios(&d, 0x8500, 7); fwinput_decode_bios(&d, 0x48E0, 7);
    CHECK(!fwinput_decode_poll(&d, ev, 10)); /* no fabricated BIOS breaks */
    fwinput_decode_mouse(&d, 0, 8);
    fwinput_decode_mouse(&d, 0x29, 8); fwinput_decode_mouse(&d, 2, 8); fwinput_decode_mouse(&d, 0xFF, 8);
    CHECK(fwinput_decode_poll(&d, ev, 10) == 3);
    CHECK(ev[0].code == FWINPUT_X && ev[0].value == 2);
    CHECK(ev[1].code == FWINPUT_Y && ev[1].value == 1);
    CHECK(ev[2].type == FWINPUT_BUTTON && ev[2].value == 1);
    fwinput_decode_mouse(&d, 8, 9); fwinput_decode_mouse(&d, 200, 9); fwinput_decode_mouse(&d, 128, 9);
    CHECK(fwinput_decode_poll(&d, ev, 10) == 3 && ev[0].value == 200 && ev[1].value == -128 && ev[2].value == 0);
    fwinput_decode_mouse(&d, 0xC8, 10); fwinput_decode_mouse(&d, 0, 10); fwinput_decode_mouse(&d, 0, 10);
    CHECK(fwinput_decode_poll(&d, ev, 10) == 1 && ev[0].type == FWINPUT_RESYNC);
    CHECK(d.stats.loss == 1 && d.stats.malformed == 2);
    for (unsigned i = 0; i < FWINPUT_CAPACITY + 1; i++) fwinput_decode_bios(&d, 0x1E61, 11);
    CHECK(d.stats.loss == FWINPUT_CAPACITY + 1);
    CHECK(fwinput_decode_poll(&d, ev, FWINPUT_CAPACITY + 1) == 2 && ev[0].type == FWINPUT_RESYNC);
    for (unsigned i = 0; i < FWINPUT_CAPACITY; i++) fwinput_decode_bios(&d, 0x1E61, 12);
    fwinput_decode_scan(&d, 0x1E, 13); fwinput_decode_scan(&d, 0x9E, 14);
    CHECK(fwinput_decode_poll(&d, ev, 10) == 3 && ev[0].type == FWINPUT_RESYNC &&
          ev[0].tick == 13 && ev[1].value == 1 && ev[2].value == 0);
    uint64_t matched = d.stats.text_matched;
    fwinput_decode_bios(&d, 0x1E61, 15);
    CHECK(d.stats.text_matched == matched + 1); /* make survived event overflow */
    d.pending_makes[0x1E] = UINT16_MAX;
    fwinput_decode_scan(&d, 0x1E, 16);
    CHECK(d.pending_makes[0x1E] == UINT16_MAX && d.stats.agreement_overflow == 1);
}

static void firmware_byte(uint8_t status, uint8_t byte, unsigned irq)
{
    /* Execute the production reflection/trap path: one firmware status read,
     * one data read, then virtual EOI and IRET. No observer-side port read. */
    static const uint8_t key[] = {0xE4,0x64,0xE4,0x60,0xB0,0x20,0xE6,0x20,0xCF};
    static const uint8_t aux[] = {0xE4,0x64,0xE4,0x60,0xB0,0x20,0xE6,0xA0,0xE6,0x20,0xCF};
    memcpy(ram + 0xF0200, key, sizeof(key));
    memcpy(ram + 0xF0300, aux, sizeof(aux));
    ivt(9, 0xF000, 0x200); ivt(0x74, 0xF000, 0x300);
    physical[0x64] = status; physical[0x60] = byte;
    struct trap_frame input = {.vector = 0x20 + irq};
    irq_fake[irq](&input);
    struct task *old = g_current;
    switch_fake(vm_thread);
    unsigned reads = hw_reads, writes = hw_writes;
    struct biosvm_regs r = {0};
    CHECK(!run_vm(&r, 100, 0));
    CHECK(hw_reads == reads + 2 && hw_writes == writes);
    CHECK(!firmware.pic[0].isr && !firmware.pic[1].isr);
    switch_fake(old);
}

static void test_observed_input(void)
{
    struct fwinput_event ev[FWINPUT_CAPACITY + 1];
    memset(&decoder, 0, sizeof(decoder));
    g_ticks = 200;
    firmware_byte(1, 0x1E, 1);
    firmware_byte(1, 0x1E, 1); /* typematic make: one transition, two texts */
    firmware_byte(1, 0x9E, 1);
    firmware_byte(1, 0xE0, 1);
    firmware_byte(0x21, 0x1E, 12); /* AUX must neither produce keys nor lose E0 */
    firmware_byte(1, 0x1D, 1);
    firmware_byte(1, 0xE0, 1);
    firmware_byte(1, 0x9D, 1);
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 4);
    CHECK(ev[0].type == FWINPUT_KEY && ev[0].code == 0x1E && ev[0].value == 1 && ev[0].tick == 200);
    CHECK(ev[1].code == 0x1E && ev[1].value == 0);
    CHECK(ev[2].code == 0x11D && ev[2].value == 1 && ev[3].code == 0x11D && !ev[3].value);
    fwinput_decode_bios(&decoder, 0x1E61, 201);
    fwinput_decode_bios(&decoder, 0x1E61, 201);
    fwinput_decode_bios(&decoder, 0x3062, 201); /* unmatched BIOS text stays visible */
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 3 && ev[0].value == 'a' && ev[2].value == 'b');
    struct fwinput_stats stats;
    fwinput_stats(&stats);
    CHECK(stats.observed_bytes == 8 && stats.aux_bytes == 1 && stats.scan_bytes == 7);
    CHECK(stats.makes == 3 && stats.keys == 4 && stats.text_matched == 2 && stats.text_unmatched == 1);
    CHECK(!stats.loss && !stats.resyncs && !stats.packets && !stats.agreement_overflow);

    /* Normal command polling (no IRQ1 in service) must not generate keys,
     * including reply data that looks like a scan or Shift break. */
    static const uint8_t read[] = {0xE4,0x64,0xE4,0x60,0xCF};
    memcpy(ram + 0xF0100, read, sizeof(read));
    static const uint8_t replies[] = {0xFA,0xFE,0xAA,0x1E};
    for (unsigned i = 0; i < sizeof(replies); i++) {
        physical[0x64] = 1; physical[0x60] = replies[i];
        struct biosvm_regs r = {.eax = 0x1100, .interrupt = 0x16};
        unsigned reads = hw_reads;
        CHECK(!biosvm_call(&r, 100) && hw_reads == reads + 2);
    }
    CHECK(!fwinput_poll(ev, ARRAY_SIZE(ev)) && decoder.stats.scan_bytes == 7);
    ram[0xF0100] = 0xCF;

    /* E0 keypad Enter uses BIOS AH=E0; compare its raw position, not AH. */
    firmware_byte(1, 0xE0, 1); firmware_byte(1, 0x1C, 1);
    firmware_byte(1, 0xE0, 1); firmware_byte(1, 0x9C, 1);
    fwinput_decode_bios(&decoder, 0xE00D, 202);
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 3 && ev[0].code == 0x11C && ev[2].value == '\r');
    CHECK(decoder.stats.text_matched == 3);

    /* AUX bytes that resemble key/error/ACK bytes do not enter the scan or
     * mouse decoder. Publish one callback packet, and consume it only once. */
    firmware_byte(0x21, 0xFA, 12);
    firmware_byte(0x21, 0x29, 12); firmware_byte(0x21, 2, 12); firmware_byte(0x21, 0xFF, 12);
    CHECK(!fwinput_poll(ev, ARRAY_SIZE(ev)) && !decoder.stats.packets);
    volatile struct biosvm_mouse_ring *ring = P2V(BIOSVM_SCRATCH + BIOSVM_MOUSE_RING);
    ring->packets[0][0] = 0x29; ring->packets[0][1] = 2; ring->packets[0][2] = 0xFF;
    ring->head = 1;
    backend.mouse = true;
    switch_fake(vm_thread);
    service_input();
    service_input();
    switch_fake(&caller);
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 3 && decoder.stats.packets == 1);
    CHECK(ev[0].type == FWINPUT_REL && ev[0].value == 2 && ev[1].value == 1 && ev[2].type == FWINPUT_BUTTON);
    /* fx-e500in: BIOS-framed packets without bit 3: button bits with zero
     * motion are published (right pressed, left released, then right
     * released); motion without bit 3 is rejected and recorded. */
    static const uint8_t framed[3][3] = { {0x02, 0, 0}, {0x01, 5, 0}, {0x00, 0, 0} };
    for (unsigned i = 0; i < 3; i++)
        for (unsigned j = 0; j < 3; j++) ring->packets[1 + i][j] = framed[i][j];
    ring->head = 4;
    switch_fake(vm_thread);
    service_input();
    service_input();
    switch_fake(&caller);
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 3 && decoder.stats.packets == 3);
    CHECK(ev[0].type == FWINPUT_BUTTON && ev[0].code == 0 && !ev[0].value);
    CHECK(ev[1].type == FWINPUT_BUTTON && ev[1].code == 1 && ev[1].value == 1);
    CHECK(ev[2].type == FWINPUT_BUTTON && ev[2].code == 1 && !ev[2].value);
    CHECK(decoder.stats.nobit3_packets == 2 && decoder.stats.rejected_packets == 1 && decoder.stats.last_rejected == 0x000501);
    CHECK(logged("[fwinput] mouse packet rejected bytes=01,05,00 count=1 nobit3_accepted=1"));
    backend.mouse = false;

    /* Status errors and malformed sequences reset held state; a fresh make
     * is delivered after the explicit resync. Overflow is observable too. */
    firmware_byte(1, 0xE1, 1); firmware_byte(1, 0x20, 1);
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 1 && ev[0].type == FWINPUT_RESYNC);
    firmware_byte(0x81, 0x1E, 1);
    firmware_byte(1, 0x1E, 1); firmware_byte(1, 0x9E, 1);
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 3 && ev[0].type == FWINPUT_RESYNC && ev[1].value == 1 && !ev[2].value);
    CHECK(decoder.stats.resyncs == 2 && decoder.stats.loss == 2);
    for (unsigned i = 0; i < FWINPUT_CAPACITY + 2; i++)
        firmware_byte(1, i & 1 ? 0x9E : 0x1E, 1);
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 3 && ev[0].type == FWINPUT_RESYNC);
    CHECK(decoder.stats.loss == FWINPUT_CAPACITY + 2);

    /* Missing/freshly consumed status must not reuse an old AUX decision. */
    memcpy(ram + 0xF0200, (uint8_t[]){0xE4,0x60,0xB0,0x20,0xE6,0x20,0xCF}, 7);
    pending_irqs = 2;
    switch_fake(vm_thread);
    struct biosvm_regs r = {0};
    CHECK(!run_vm(&r, 100, 0));
    switch_fake(&caller);
    CHECK(fwinput_poll(ev, ARRAY_SIZE(ev)) == 1 && ev[0].type == FWINPUT_RESYNC);
    CHECK(decoder.stats.resyncs == 4);
}

static void test_runtime_mappings(void)
{
    const uint32_t *pt = P2V(low_pt), *pd = P2V(vm_as.pd_phys);
    CHECK(pd[0] == (low_pt | PTE_P | PTE_U | PTE_W));
    for (unsigned i = 0; i < 1024; i++) {
        bool rw = i == 0 || (i >= 0x10 && i < 0x16) || i == 0x9F || (i >= 0xC0 && i < 0xF0);
        bool ro = i >= 0xF0 && i < 0x100;
        uint32_t expected = rw || ro ? i * PAGE_SIZE | PTE_P | PTE_U | (rw ? PTE_W : 0) : 0;
        if (i >= 0xC0 && i < 0x100)
            expected |= PTE_PCD | PTE_PWT;
        CHECK(pt[i] == expected);
    }
    CHECK(vm_memory(0, 0xC0000, 0x30000, true) == ram + 0xC0000);
    CHECK(!vm_memory(0, 0xEFFFF, 2, true) && vm_memory(0, 0xEFFFF, 2, false));
    CHECK(vm_memory(0, 0xFFFFF, 1, false) && !vm_memory(0, 0xFFFFF, 1, true));
    struct biosvm_selftest_report report;
    CHECK(check_mappings(&report));
    ((uint32_t *)pd)[0] &= ~PTE_W;
    CHECK(!check_mappings(&report));
    ((uint32_t *)pd)[0] |= PTE_W;
    CHECK(report.mappings[4].start == 0xC0000 && report.mappings[4].end == 0xF0000 &&
          (report.mappings[4].flags & PTE_W) && !(report.mappings[5].flags & PTE_W));
    ((uint32_t *)pt)[0xF0] |= PTE_W;
    CHECK(!check_mappings(&report));
    ((uint32_t *)pt)[0xF0] &= ~PTE_W;
    ((uint32_t *)pt)[0xC0] |= 0x60;
    CHECK(check_mappings(&report)); /* accessed/dirty are normal hardware state */
}

static void test_worker(void)
{
    memset(ram, 0, sizeof(ram));
    putword(ram + 0x40E, 2, 0x9FC0); putword(ram + 0x413, 2, 639); ram[0x9FC00] = 1;
    putword(ram + 0x41A, 2, 0x1E); putword(ram + 0x41C, 2, 0x20);
    ivt(0x16, 0xF000, 0x100); ram[0xF0100] = 0xCF;
    ivt(0x15, 0xF000, 0x100); ivt(9, 0xF000, 0x100); ivt(0x74, 0xF000, 0x100);
    g_current = &caller; caller.state = T_RUNNING; flags = V86_IF;
    caller.kstack = (void *)(uintptr_t)0xE0001000;
    native_fake = (struct task){.user = true, .as = {.pd_phys = 0x330000},
                                .kstack = (void *)(uintptr_t)0xD0001000};
    g_boot.e820_count = 1;
    g_boot.e820[0] = (struct ciuki_e820){0, 0x9FC00, CBI_E820_RAM, 1};
    registry_init();
    CHECK(biosvm_init() == -V86_EPERM);
    g_boot.input_policy = CBI_INPUT_FIRMWARE;
    CHECK(biosvm_init() == -V86_EPERM); /* policy alone has no provenance */
    g_boot.flags |= CBI_F_INPUT_DETECTED;
    CHECK(biosvm_init() == -V86_EPERM); /* fx-e500in: a platform match probes native first */
    g_boot.flags |= CBI_F_INPUT_FORCED;
    CHECK(!biosvm_init() && biosvm_backend_state() == BIOSVM_READY);
    test_runtime_mappings();
    CHECK(vm_memory(0, 0, 4, true) == ram);
    CHECK(!vm_memory(0, 0x16000, 1, false) && !vm_memory(0, 0xF0000, 1, true));
    CHECK(vm_memory(0, 0x9FC00, 1, true) == ram + 0x9FC00);
    CHECK(!vm_memory(0, 0xFFFFF, 2, false));
    struct biosvm_regs r = {.eax = 0x1100, .interrupt = 0x16};
    CHECK(!biosvm_call(&r, 100) && !request_mutex.owner && !continuation && cr3 == 0);
    CHECK(biosvm_call(&r, 101) == -V86_EPERM);
    r.interrupt = 0x13; CHECK(biosvm_call(&r, 100) == -V86_EPERM);
    r.interrupt = 0x16; r.eax = 0x1000; putword(ram + 0x41C, 2, 0x1E);
    unsigned previous = enters; CHECK(biosvm_call(&r, 100) == -EINVAL && enters == previous);
    CHECK(biosvm_task_cr3(&caller, 123) == 123 && biosvm_task_esp0(&caller, 456) == 456);
    continuation = 0xABC;
    CHECK(biosvm_task_cr3(vm_thread, 0) == vm_as.pd_phys && biosvm_task_esp0(vm_thread, 0) == 0xABC);
    continuation = 0;
    /* Kernel initiation still rejects these services; the same INT inside
     * an allowed call reflects and returns through the IVT. */
    r.interrupt = 0x15; r.eax = 0x4F00;
    previous = enters;
    CHECK(biosvm_call(&r, 100) == -V86_EPERM && enters == previous);
    static const uint8_t internal[] = {0xB8,0x00,0x4F,0xCD,0x15,0xCD,0x13,0xCF};
    memcpy(ram + 0xF0100, internal, sizeof(internal));
    ivt(0x15, 0xF000, 0x400); ivt(0x13, 0xF000, 0x400); ram[0xF0400] = 0xCF;
    r.interrupt = 0x16; r.eax = 0x1100;
    uint64_t ints = firmware.stats.insn[V86_INT];
    CHECK(!biosvm_call(&r, 100) && firmware.stats.insn[V86_INT] == ints + 2 && r.eax == 0x4F00);
    ram[0xF0100] = 0xCF;
    ivt(0x15, 0xF000, 0x100);
    static const char selector[] = "f1:input-fault run=12345678 platform=e500";
    memcpy(g_boot.test_request, selector, sizeof(selector)); g_boot.test_request_len = sizeof(selector) - 1;
    g_boot.flags = CBI_F_SMBIOS_QEMU | CBI_F_TEST_REQUEST | CBI_F_INPUT_FORCED;
    struct biosvm_selftest_report report;
    physical[0x40] = 0x34; physical[0x21] = 0xF9; physical[0xA1] = 0xEF;
    struct v86_pic saved_pic[2];
    memcpy(saved_pic, firmware.pic, sizeof(saved_pic));
    uint16_t saved_latch[3];
    uint8_t saved_phase[3], saved_latched[3];
    memcpy(saved_latch, firmware.pit_latch, sizeof(saved_latch));
    memcpy(saved_phase, firmware.pit_phase, sizeof(saved_phase));
    memcpy(saved_latched, firmware.pit_latched, sizeof(saved_latched));
    uint8_t saved_physical[sizeof(physical)];
    memcpy(saved_physical, physical, sizeof(physical));
    uint32_t saved_vector;
    memcpy(&saved_vector, ram + 0x1C * 4, sizeof(saved_vector));
    unsigned reads = hw_reads, writes = hw_writes, entries = enters;
    CHECK(!biosvm_selftest(&report));
    CHECK(report.policy_result == 0 && report.denied_result == -V86_EPERM &&
          report.timeout_result == -V86_ETIMEDOUT && report.later_result == -V86_EIO);
    CHECK(report.pic_unchanged && report.pit_unchanged && report.pic_before[0] == 0xF9 &&
          report.pic_before[1] == 0xEF && report.pit_before == 0x34);
    CHECK(!memcmp(saved_pic, firmware.pic, sizeof(saved_pic)));
    CHECK(!memcmp(saved_latch, firmware.pit_latch, sizeof(saved_latch)));
    CHECK(!memcmp(saved_phase, firmware.pit_phase, sizeof(saved_phase)));
    CHECK(!memcmp(saved_latched, firmware.pit_latched, sizeof(saved_latched)));
    CHECK(!memcmp(saved_physical, physical, sizeof(physical)));
    CHECK(!memcmp(&saved_vector, ram + 0x1C * 4, sizeof(saved_vector)));
    CHECK(hw_reads == reads + 6 && hw_writes == writes + 2 && enters == entries + 3);
    CHECK(report.disabled && report.timeouts == 1 && report.disallowed == 1 && !counters.quarantines);
    CHECK(report.mappings_ok && report.mappings[4].end == 0xF0000);
    CHECK(biosvm_backend_state() == BIOSVM_READY);
    printf("biosvm synthetic fault report: PASS (0/-1/-110/-5, PIC/physical ports/IVT restored, 6 reads/2 status latches)\n");
    CHECK(!fwinput_init()); /* fake BIOS returns unsupported C205 */
    struct fwinput_backend_state state;
    fwinput_backend_state(&state);
    CHECK(state.keyboard && !state.mouse && state.key_releases && state.setup_error == -ENOSYS);
    test_observed_input();
    /* #PF and #UD terminate only a synthetic execution. Real faults below
     * retain all four leases and cannot be reset through the test hook. */
    synthetic = true;
    /* Internal reflection never widens I/O permissions or the deadline. */
    memcpy(ram + 0xF0100, internal, sizeof(internal));
    ivt(0x15, 0xF000, 0x400); ram[0xF0400] = 0xE4; ram[0xF0401] = 0x81;
    r.interrupt = 0x16; r.eax = 0x1100;
    CHECK(biosvm_call(&r, 100) == -V86_EPERM && firmware.fault.cs == 0xF000 && firmware.fault.ip == 0x400);
    CHECK(!biosvm_reset_for_test());
    ram[0xF0400] = 0xF4;
    r.eax = 0x1100;
    CHECK(biosvm_call(&r, 100) == -V86_ETIMEDOUT);
    CHECK(!biosvm_reset_for_test());
    ram[0xF0100] = 0xCF;
    execution_fault = 1; r.eax = 0x1100;
    CHECK(biosvm_call(&r, 100) == -EFAULT && firmware.fault.address == 0xDEAD000);
    CHECK(!biosvm_reset_for_test());
    execution_fault = 3;
    CHECK(biosvm_call(&r, 100) == -EFAULT && firmware.fault.vector == 6);
    CHECK(!biosvm_reset_for_test());
    execution_fault = 0;
    ram[0xF0100] = 0x0F; ram[0xF0101] = 0x0B;
    CHECK(biosvm_call(&r, 100) == -EFAULT && firmware.fault.bytes[0] == 0x0F);
    CHECK(!biosvm_reset_for_test());
    ram[0xF0100] = 0xCF;
    synthetic = false;
    execution_fault = 2; r.eax = 0x1100;
    CHECK(biosvm_call(&r, 100) == -V86_ETIMEDOUT && counters.quarantines == 4);
    previous = enters;
    CHECK(biosvm_call(&r, 100) == -V86_EIO && enters == previous);
    CHECK(biosvm_backend_state() == BIOSVM_DISABLED_BACKEND && biosvm_reset_for_test() == -V86_EPERM);
    struct fwinput_event event;
    CHECK(fwinput_poll(&event, 1) == 1 && event.type == FWINPUT_RESYNC && !fwinput_poll(&event, 1));
    for (unsigned i = 0; i < 4; i++) CHECK(registry_get(leases[i].handle)->state == RS_QUARANTINED);
    CHECK(firmware.fault.cs == 0xF000 && firmware.fault.ip == 0x100);
    CHECK(esp0 == 0xE0001000 + KSTACK_SIZE && proc_switches > 0 && vm_preemptions > 0 && !native_tls);
    fwinput_backend_state(&state);
    CHECK(state.disabled && !state.keyboard && !state.mouse && !state.key_releases);
}

static void boot_fixture(bool irq_reservations)
{
    /* fx-vesaddx: a fresh adapter and driver for every fixture; the driver's
     * large allocations live in the fixture RAM cleared below. */
    if (ddx_opened) vesa_ddx_shutdown();
    memset(ram, 0, sizeof(ram));
    memset(&firmware, 0, sizeof(firmware));
    memset(&decoder, 0, sizeof(decoder));
    logged_rejections = 0;
    memset(&backend, 0, sizeof(backend));
    memset(&state, 0, sizeof(state));
    memset(&public_input, 0, sizeof(public_input));
    memset(diagnostic, 0, sizeof(diagnostic));
    memset(&delivery, 0, sizeof(delivery));
    memset(irq_fake, 0, sizeof(irq_fake));
    memset(public_delivered, 0, sizeof(public_delivered));
    physical[0x21] = physical[0xA1] = 0xFF;
    cmos_model=false; rtc_index_shadow=rtc_saved_index=cmos_index=0;
    cmos_upper_index=0; cmos_upper_cycles=0; memset(cmos_upper,0,sizeof(cmos_upper)); apm_cmos_upper_index=0;
    cmos_data_reads=cmos_data_writes=cmos_nmi_cycles=0;
    memset(cmos_values,0,sizeof(cmos_values));
    input_wait = 0; input_reflections = 0;
    reflected_seen = loss_seen = poll_deadline = budget_violations = 0;
    adapter_wakes = adapter_polls = adapter_drains = adapter_events = 0;
    worker_until_idle = false;
    worker_waits = worker_sleeps = reflection_ticks = 0;
    diagnostic_count = 0;
    safe_input = safe_backend = safe_pass = false;
    initialized = quarantined = synthetic = started = false;
    memset(family_quarantined, 0, sizeof(family_quarantined));
    video_recovering = false; video_recoveries = 0; fake_accel_live = false;
    input_enabled = video_active = video_claimed = video_dispi = false;
    video_lease_count = 0; fullscreen_video=false; video_state_blocks=16;
    fullscreen_io=video_direct_running=video_preempt_io=false;
    memset(&fullscreen_window,0,sizeof(fullscreen_window));fullscreen_dac_bits=6;
    memset(firmware_bitmap,255,sizeof(firmware_bitmap));video_records=video_native_io=0;
    ddx_opened=false; ddx_pages=0; ddx_desktop_mode=0; ddx_desktop_timed=false; power_video_left=false;
    ddx_panel_width=ddx_panel_height=0; memset(&video_state,0,sizeof(video_state));
    panel_bios_dark=false; memset(&video_tx,0,sizeof(video_tx)); t23_timing=panel_bios_darkens=false; /* fx-duke3dperf */
    video_fail_sticky=video_dac8=false; video_dac_bits=6; video_vbe_version=0x300; video_readback=0;
    video_normalized_clock=0; memset(video_palette,0,sizeof(video_palette));
    video_bank=video_window_number=0;video_granularity=65536;video_window_start=0xA0000;
    video_rom = false; video_fail_ax = video_fault_ax = video_current_mode = 0; video_call_count = 0;
    request_pending = request_done = controller_status_valid = false;
    vm_thread = adapter = 0;
    input_service = 0; input_observer = 0;
    low_pt = vm_as.pd_phys = continuation = 0;
    lease_count = pending_irqs = mouse_lost = generation = 0;
    activation_count = execution_fault = public_events = native_attempts = 0;
    alloc_page = 0x200000;
    fail_alloc = fail_task = false;
    unreserved_page=UINT32_MAX;
    fail_low_pt = reject_queue = false;
    cr4_fake = setup_ticks = completion_delay = mouse_calls = next_generation = 0;
    mouse_error_function = -1;
    mouse_error_ax = mouse_error_flags = 0;
    flags = V86_IF; g_ticks = 100; g_current = &caller;
    g_boot = (struct ciuki_boot_info){.input_policy = CBI_INPUT_FIRMWARE,
        .flags = CBI_F_SAFE_MODE | CBI_F_TEXT_MODE | CBI_F_SMBIOS_QEMU |
                 CBI_F_TEST_REQUEST | CBI_F_INPUT_FORCED, .e820_count = 1};
    g_boot.e820[0] = (struct ciuki_e820){0, 0x9FC00, CBI_E820_RAM, 1};
    static const char selector[] = "f1:safe run=12345678 platform=e500 safe=1";
    memcpy(g_boot.test_request, selector, sizeof(selector));
    g_boot.test_request_len = sizeof(selector) - 1;
    putword(ram + 0x40E, 2, 0x9FC0); putword(ram + 0x413, 2, 639); ram[0x9FC00] = 1;
    putword(ram + 0x41A, 2, 0x1E); putword(ram + 0x41C, 2, 0x1E);
    ivt(0x16, 0xF000, 0x100); ram[0xF0100] = 0xCF;
    /* The SeaBIOS timer_read I/O used by PS/2 reply waits, then success.
     * This executes monitor traps, not the complete SeaBIOS ROM. */
    static const uint8_t mouse[] = {0xBA,0x08,0x06,0x66,0xED,0xB8,0,0,0xCF};
    ivt(0x15, 0xF000, 0x400); memcpy(ram + 0xF0400, mouse, sizeof(mouse));
    registry_init();
    if (irq_reservations) {
        CHECK(claim(RES_IRQ, 1, 2, "input", false, RS_FIRMWARE) >= 0);
        CHECK(claim(RES_IRQ, 12, 13, "input", false, RS_FIRMWARE) >= 0);
    }
    hw_reads = hw_writes = enters = 0;
}

static void test_firmware_boot(void)
{
    for (unsigned reserved = 0; reserved < 2; reserved++) {
        boot_fixture(reserved);
        unsigned count = registry_count();
        drivers_init();
        CHECK(logged("[init] input"));
        CHECK(!state.input_error && public_input.active);
        CHECK(registry_count() == count + (reserved ? 0 : 2));
        CHECK(!counters.conflicts && !hw_reads && !hw_writes);
        CHECK(!probe_safe() && safe_input && safe_backend && safe_pass);
        if (state.input_error) {
            printf("firmware boot reproduction: IRQ reservations=%u input_error=%d VM result=%d\n",
                   reserved, state.input_error, firmware.result);
            continue;
        }
        CHECK(backend.mouse && backend.keyboard && !backend.setup_error);
        CHECK(mouse_calls == 5 && firmware.stats.io[V86_PMTIMER] == 5);
        CHECK(decoder.stats.mouse_functions == ((1u << 5) | (1u << 2) | (1u << 3) | (1u << 7) | 1));
        for (unsigned i = 0; i < 4; i++) {
            const struct resource *r = registry_get(leases[i].handle);
            CHECK(r->state == RS_ACTIVE && !strcmp(r->owner, "firmware-input") && !r->shareable);
        }
        unsigned before = enters;
        drivers_init();
        CHECK(enters == before);
        firmware_byte(1, 0x1E, 1); firmware_byte(1, 0x9E, 1);
        CHECK(fwinput_adapter_step() == 2 && public_events == 2);
    }
    printf("firmware boot/safe: input_works=1 backend=firmware (current registry and reserved IRQs)\n");
}

static void test_retained_irq(void)
{
    boot_fixture(true);
    CHECK(!fwinput_adapter_init());
    /* Both edges arrive before the worker runs. IRQ1 wins fixed priority;
     * its IRET must not strand IRQ12 already captured into the virtual PIC. */
    static const uint8_t key[] = {0xB0,0x20,0xE6,0x20,0xCF};
    static const uint8_t aux[] = {0xB0,0x20,0xE6,0xA0,0xE6,0x20,0xCF};
    ivt(9, 0xF000, 0x200); memcpy(ram + 0xF0200, key, sizeof(key));
    ivt(0x74, 0xF000, 0x300); memcpy(ram + 0xF0300, aux, sizeof(aux));
    struct trap_frame irq = {.vector = 0x21};
    irq_fake[1](&irq);
    irq.vector = 0x2C; irq_fake[12](&irq);
    CHECK(worker_ready(0));
    switch_fake(vm_thread);
    struct biosvm_regs r = {0};
    CHECK(!run_vm(&r, 100, 0));
    CHECK(!pending_irqs && (firmware.pic[1].irr & 0x10));
    CHECK(worker_ready(0));
    CHECK(!run_vm(&r, 100, 0));
    CHECK(!firmware.pic[1].irr && !firmware.pic[0].isr && !firmware.pic[1].isr);
    CHECK(!worker_ready(0));
    /* Masking either the slave source or the master cascade parks it.
     * Eligibility ignores a finished call's VIF but retains IMR/ISR rules. */
    v86_irq_raise(&firmware, 12);
    firmware.pic[1].imr |= 0x10;
    CHECK(!worker_ready(0) && (firmware.pic[1].irr & 0x10));
    firmware.pic[1].imr &= ~0x10u; firmware.pic[0].imr |= 4;
    CHECK(!worker_ready(0));
    firmware.pic[0].imr &= ~4u; firmware.pic[0].isr |= 2;
    CHECK(!worker_ready(0));
    firmware.pic[0].isr = 0; firmware.vif = false;
    CHECK(worker_ready(0));
    /* Exercise the real worker loop, including a >1ms first ISR and its
     * mandatory block before the retained slave reflection. */
    pending_irqs = 2;
    reflection_ticks = 2;
    request_regs.interrupt = 0;
    worker_until_idle = true;
    if (!setjmp(worker_idle_env)) worker_main(0);
    worker_until_idle = false;
    CHECK(worker_waits == 2 && worker_sleeps == 1 && delivery.budget_yields == 1);
    CHECK(delivery.entries[0] == 2 && delivery.entries[1] == 2);
    CHECK(delivery.done[0] == 2 && delivery.done[1] == 2 && !worker_ready(0));
    switch_fake(&caller);
}

static void fake_physical_irq(unsigned irq)
{
    /* Dispatcher boundary fake: device handler before specific physical EOI.
     * Production trap.c is inspected/build-tested; CPU entry is not emulated. */
    struct trap_frame tf = {.vector = 0x20 + irq};
    uint32_t saved = irq_save();
    biosvm_account_irq(irq, false, irq_fake[irq] != 0);
    if (irq_fake[irq]) irq_fake[irq](&tf);
    if (irq >= 8) outb(0xA0, 0x60 | (irq - 8));
    outb(0x20, 0x60 | (irq >= 8 ? 2 : irq));
    biosvm_account_irq(irq, true, irq_fake[irq] != 0);
    irq_restore(saved);
}

static void test_irq_bda_delivery(void)
{
    boot_fixture(true);
    CHECK(!fwinput_adapter_init());
    CHECK(!(physical[0x21] & 6) && !(physical[0xA1] & 0x10));
    /* Scripted ISR consumes port60 through the production #GP path, writes
     * the actual BDA buffer/producer, EOIs only the virtual PIC, and IRETs. */
    static const uint8_t key[] = {
        0xE4,0x64,0xE4,0x60,0xB8,0x40,0,0x8E,0xD8,
        0xB8,0x61,0x1E,0xA3,0x1E,0,0xB8,0x20,0,0xA3,0x1C,0,
        0xB0,0x20,0xE6,0x20,0xCF,
    };
    /* AH=11 returns the word; AH=10 additionally advances the BDA head.
     * Neither function reads the physical controller. */
    static const uint8_t keyboard[] = {
        0x80,0xFC,0x11,0x74,0x0B,0xB8,0x40,0,0x8E,0xD8,
        0xB8,0x20,0,0xA3,0x1A,0,0xB8,0x61,0x1E,0xCF,
    };
    ivt(9, 0xF000, 0x200); memcpy(ram + 0xF0200, key, sizeof(key));
    memcpy(ram + 0xF0100, keyboard, sizeof(keyboard));
    physical[0x64] = 1; physical[0x60] = 0x1E;
    fake_physical_irq(1);
    CHECK(pending_irqs == 2 && !biosvm_keyboard_pending());
    unsigned writes = hw_writes, reads = hw_reads, before = enters;
    switch_fake(vm_thread);
    struct biosvm_regs r = {0};
    CHECK(!run_vm(&r, 100, 0));
    CHECK(biosvm_keyboard_pending() && getword(ram + 0x41E, 2) == 0x1E61);
    CHECK(getword(ram + 0x41A, 2) == 0x1E && getword(ram + 0x41C, 2) == 0x20);
    service_input();
    CHECK(!biosvm_keyboard_pending() && enters == before + 3);
    CHECK(hw_reads == reads + 2 && hw_writes == writes && physical[0x20] == 0x61);
    switch_fake(&caller);
    CHECK(adapter_ready(0) && fwinput_adapter_step() == 2 && public_events == 2);
    CHECK(public_delivered[0].type == FWINPUT_KEY && public_delivered[0].code == 0x1E &&
          public_delivered[0].value == 1);
    CHECK(public_delivered[1].type == FWINPUT_TEXT && public_delivered[1].value == 'a');
    CHECK(decoder.stats.text_matched == 1 && !decoder.stats.loss);
    before = enters;
    switch_fake(vm_thread); service_input(); switch_fake(&caller);
    CHECK(enters == before && !fwinput_adapter_step());
    struct biosvm_input_diag d;
    biosvm_input_snapshot(&d);
    CHECK(d.arrivals[0] == 1 && d.dispatched[0] == 1 && d.eois[0] == 1 && d.queued[0] == 1);
    CHECK(d.reflected[0] == 1 && d.entries[0] == 1 && d.done[0] == 1 && d.port60 == 1);
    CHECK(d.bda_head == 0x20 && d.bda_tail == 0x20 && !d.disabled && !d.active);
    CHECK(d.last_status == 1 && d.last_byte == 0x1E && adapter_events == 2 && adapter_drains == 1);
    /* Diagnostics do not consume data, enter firmware or mutate either PIC. */
    writes = hw_writes; reads = hw_reads;
    fwinput_adapter_log_delivery();
    CHECK(hw_reads == reads + 2 && hw_writes == writes && enters == before);
    CHECK(logged("irq=1 arrivals=1 dispatched=1 eoi=1 queued=1") && logged("drains=1 events=2"));
    /* Even the largest counter values fit the bounded klog line size. */
    memset(&delivery, 0xFF, sizeof(delivery));
    memset(&decoder.stats, 0xFF, sizeof(decoder.stats));
    adapter_wakes = adapter_polls = adapter_drains = adapter_events = budget_violations = UINT64_MAX;
    fwinput_adapter_log_delivery();
    printf("firmware IRQ delivery: PASS (physical IRQ1 -> trapped IN -> BDA -> INT16 -> adapter key/text)\n");
}

static void test_setup_failures(void)
{
    static const unsigned functions[] = {5, 2, 3, 7, 0};
    for (unsigned i = 0; i < ARRAY_SIZE(functions); i++) {
        for (unsigned carry = 0; carry < 2; carry++) {
            boot_fixture(true);
            mouse_error_function = (int)functions[i];
            mouse_error_ax = carry ? 0 : 0x0400;
            mouse_error_flags = carry ? V86_CF : 0;
            drivers_init();
            CHECK(!state.input_error && backend.keyboard && !backend.mouse && backend.setup_error == -ENOSYS);
            CHECK(mouse_calls == i + 1 && !counters.quarantines && biosvm_backend_state() == BIOSVM_READY);
            CHECK(!probe_safe() && safe_input && safe_backend && safe_pass);
            CHECK(logged("step=mouse_service") && logged("regs=in int=15") && logged("regs=out int=15"));
            firmware_byte(1, 0x1E, 1); firmware_byte(1, 0x9E, 1);
            CHECK(fwinput_adapter_step() == 2 && public_events == 2);
        }
    }
    boot_fixture(true);
    setup_ticks = 101; /* one total 500-tick budget, never 500 per function */
    drivers_init();
    CHECK(state.input_error == -V86_EIO && backend.setup_error == -V86_ETIMEDOUT && mouse_calls == 5);
    CHECK(counters.quarantines == 4 && probe_safe() == 1 && !safe_input && !safe_pass);
    CHECK(logged("error=-110 vector=13") && logged("deadline_ms=96") && logged("elapsed=101"));
    unsigned before = enters;
    CHECK(fwinput_init() == -V86_EIO && biosvm_init() == -V86_EIO && enters == before);
    CHECK(logged("step=already_disabled") && logged("step=input_quarantined"));

    boot_fixture(true);
    completion_delay = 500; /* completed call, then scheduling consumes budget */
    drivers_init();
    CHECK(!state.input_error && backend.setup_error == -V86_ETIMEDOUT && !backend.mouse && mouse_calls == 1);
    CHECK(!counters.quarantines && !probe_safe() && safe_input);
    CHECK(logged("step=setup_budget") && logged("elapsed=500"));

    boot_fixture(true);
    g_boot.flags &= ~CBI_F_SMBIOS_QEMU;
    drivers_init();
    CHECK(state.input_error == -V86_EIO && counters.quarantines == 4 && !hw_reads && !hw_writes);
    CHECK(logged("port=0608 width=4 write=0") && logged("cs=f000 ip=0403") && logged("regs=in int=15 eax=0000c205"));
    CHECK(!public_input.active && !safe_input && probe_safe() == 1);

    boot_fixture(true);
    fail_task = true;
    CHECK(fwinput_adapter_init() == -ENOMEM && logged("step=worker_create"));
    boot_fixture(true);
    CHECK(!fwinput_init());
    next_generation = UINT32_MAX;
    CHECK(fwinput_adapter_init() == -ENOSPC && logged("step=generation") && !adapter && !generation);
    boot_fixture(true);
    reject_queue = true;
    CHECK(fwinput_adapter_init() == -EINVAL && logged("step=queue_begin") && !adapter && !generation);
    CHECK(biosvm_backend_state() == BIOSVM_READY); /* leases never released on adapter failure */
    boot_fixture(true);
    g_boot.input_policy = CBI_INPUT_NATIVE; g_boot.flags &= ~(CBI_F_INPUT_FORCED | CBI_F_SAFE_MODE);
    CHECK(fwinput_adapter_init() == -ENOSYS && logged("step=input_policy") && !enters);
}

static void test_lease_failures(void)
{
    for (unsigned resource = 0; resource < 4; resource++) {
        for (unsigned bad = 0; bad < 5; bad++) {
            boot_fixture(true);
            unsigned h = resource < 2 ? 6 + resource : nres - 4 + resource;
            CHECK(res[h].type == (resource < 2 ? RES_PORT : RES_IRQ));
            if (!bad) res[h].owner = "native-owner";
            if (bad == 1) res[h].state = RS_ACTIVE;
            if (bad == 2) res[h].state = RS_QUARANTINED;
            if (bad == 3) res[h].shareable = true;
            if (bad == 4) res[h].end++;
            struct resource saved[MAX_RES];
            memcpy(saved, res, sizeof(saved));
            CHECK(biosvm_init() == -V86_EPERM && !lease_count);
            CHECK(!memcmp(saved, res, sizeof(saved)) && !hw_reads && !hw_writes && !enters);
            CHECK(logged("step=lease_conflict") && !vm_thread && !low_pt && !vm_as.pd_phys);
        }
    }
    boot_fixture(true);
    next_generation = UINT32_MAX - 1; /* first transfer succeeds, next fails */
    CHECK(biosvm_init() == -ENOSPC && lease_count == 1 && counters.quarantines == 1);
    CHECK(registry_get(leases[0].handle)->state == RS_QUARANTINED && !enters);
    CHECK(logged("step=lease_transfer") && logged("result=-28"));
    boot_fixture(true);
    res[6].state = RS_RELEASED;
    CHECK(fwinput_init() == -V86_EPERM && !lease_count && !enters);
    CHECK(logged("step=input_reservations_missing") && logged("[fwinput] step=biosvm_init"));

    boot_fixture(true);
    gen_t old = res[6].generation;
    CHECK(!biosvm_init());
    CHECK(registry_claim_reserved(6, old, "intruder") == -EINVAL && !strcmp(res[6].owner, "firmware-input"));
    CHECK(registry_claim(RES_IRQ, 12, 13, "intruder", false) == -EINVAL && !enters);

    boot_fixture(true);
    flags = 0;
    CHECK(biosvm_init() == -V86_EPERM && logged("step=thread_context"));
    CHECK(fwinput_adapter_init() == -EINVAL && logged("[fwinput-adapter] step=thread_context"));
    flags = V86_IF; cr4_fake = 2;
    CHECK(biosvm_init() == -V86_EPERM && logged("step=vme_pvi"));
    boot_fixture(true);
    cr4_fake = 1;
    CHECK(!biosvm_init()); /* boot-enabled VME is safe before the worker runs */
    boot_fixture(true);
    g_boot.e820_count = 0;
    CHECK(biosvm_init() == -EFAULT && logged("step=scratch_reservation"));
    boot_fixture(true);
    ram[0x40F] = 0;
    CHECK(biosvm_init() == -EFAULT && logged("step=ebda_base"));
    boot_fixture(true);
    ram[0x9FC00] = 0;
    CHECK(!biosvm_init() && logged("step=ebda_size fallback=lowmem start=0009fc00 end=000a0000"));
    boot_fixture(true);
    fail_alloc = true;
    CHECK(biosvm_init() == -ENOMEM && logged("step=address_space"));
    boot_fixture(true);
    fail_low_pt = true;
    CHECK(biosvm_init() == -ENOMEM && logged("step=page_table"));
    boot_fixture(true);
    fail_task = true;
    CHECK(biosvm_init() == -ENOMEM && logged("step=worker_create"));
    CHECK(!low_pt && !vm_as.pd_phys && !lease_count);
}

static void test_ebda_extents(void)
{
    static const struct { uint16_t segment, kib; uint8_t size; bool fallback; } cases[] = {
        {0x9FC0, 639, 0, true}, {0x9FC0, 639, 1, false},
        {0x9F00, 636, 4, false}, {0x9FC0, 639, 4, true},
        {0x9F00, 636, 1, true}, {0x9F00, 636, 255, true},
        {0x9FC0, 636, 1, false}, {0x9000, 576, 0, true},
        {0x9FC0, 511, 0, true}, {0x9FC0, 128, 0, true},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) {
        boot_fixture(true);
        putword(ram + 0x40E, 2, cases[i].segment);
        putword(ram + 0x413, 2, cases[i].kib);
        ram[(uint32_t)cases[i].segment << 4] = cases[i].size;
        CHECK(!biosvm_init());
        CHECK(mappings[3].start == PAGE_ALIGN_DOWN(cases[i].kib * 1024u));
        CHECK(mappings[3].end == 0xA0000);
        CHECK(logged("step=ebda_size fallback=lowmem") == cases[i].fallback);
        const uint32_t *pt = P2V(low_pt);
        for (uint32_t p = mappings[3].start; p < 0xA0000; p += PAGE_SIZE)
            CHECK(pt[p >> 12] == (p | PTE_P | PTE_W | PTE_U));
        CHECK(!pt[0xA0] && !pt[(mappings[3].start >> 12) - 1]);
        CHECK(!hw_reads && !hw_writes && !enters);
    }
    static const struct { uint16_t segment, kib; } bad[] = {
        {0, 639}, {0x7FFF, 511}, {0xA000, 640},
        {0x9FC0, 0}, {0x9FC0, 127}, {0x9FC0, 640}, {0x9FC0, 641},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(bad); i++) {
        boot_fixture(true);
        putword(ram + 0x40E, 2, bad[i].segment);
        putword(ram + 0x413, 2, bad[i].kib);
        CHECK(biosvm_init() == -EFAULT && logged("step=ebda_base"));
        CHECK(!low_pt && !vm_as.pd_phys && !lease_count && !enters);
    }
    puts("EBDA: zero/1/4/short/overrun size, lowmem tail, invalid BDA and mapping boundaries PASS");
}

static void test_input_fallback(void)
{
    boot_fixture(true);
    CHECK(!biosvm_init());
    unsigned writes = hw_writes, reads = hw_reads;
    CHECK(!biosvm_input_fallback() && !lease_count && !input_enabled);
    CHECK(!irq_fake[1] && !irq_fake[12] && !input_service && !input_observer && !input_wait);
    CHECK(!hw_writes && !hw_reads && hw_writes == writes && hw_reads == reads);
    CHECK(biosvm_backend_state() == BIOSVM_READY); /* video dependency retained */
    CHECK(biosvm_init() == -V86_EPERM);           /* no input reactivation */
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        CHECK(strcmp(r->owner, "firmware-input") || r->state == RS_RELEASED);
    }
    boot_fixture(true);
    reject_queue = true;           /* adapter fails after actual firmware calls */
    drivers_init();
    CHECK(state.input_fallback && !state.firmware && !state.input_error && state.firmware_error == -EINVAL);
    CHECK(native_attempts == 1 && !lease_count && public_input.active && !public_input.firmware);
    CHECK(!input_service && !input_observer && !input_wait && !irq_fake[1] && !irq_fake[12]);
    CHECK(!strcmp(drivers_activation_get(1)->reason, "firmware_failed_native_fallback"));
    CHECK(!hw_reads && !hw_writes && !counters.quarantines);

    boot_fixture(true);
    CHECK(!biosvm_init());
    continuation = 1;
    CHECK(biosvm_input_fallback() == -EBUSY && lease_count == 4 && counters.quarantines == 4);
    CHECK(!input_enabled && !irq_fake[1] && !irq_fake[12] && !hw_reads && !hw_writes);
    continuation = 0;
    CHECK(biosvm_input_fallback() == -V86_EIO && lease_count == 4);
    puts("BIOS input fallback: clean software lease release, adapter failure and busy/quarantined refusal PASS");
}

/* fx-e500in: the native-first driver (i8042.c handback) transferred the
 * exact "input" reservations and released them after a native failure. The
 * firmware fallback then claims the ports and IRQs anew; without a handback
 * the missing reservations still refuse the lease. */
static void native_handback_release(void)
{
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (r->state != RS_FIRMWARE || strcmp(r->owner, "input")) continue;
        CHECK(!registry_claim_reserved((int)i, r->generation, "i8042"));
        CHECK(!registry_release((int)i, registry_get(i)->generation));
    }
}
static void test_native_first_handback(void)
{
    boot_fixture(true);
    native_handback_release();
    state.initialized = state.firmware = true;          /* init.c after the handback */
    CHECK(biosvm_init() == -V86_EPERM && logged("input_reservations_missing") && !lease_count);
    boot_fixture(true);
    native_handback_release();
    state.initialized = state.firmware = state.native_first = state.input_handback = true;
    CHECK(!biosvm_init() && lease_count == 4 && input_enabled && logged("step=lease_claim type=0 start=60"));
    CHECK(logged("step=lease_claim type=0 start=64") && irq_fake[1] && irq_fake[12]);
    unsigned owned = 0;
    for (unsigned i = 0; i < registry_count(); i++)
        if (!strcmp(registry_get(i)->owner, "firmware-input")) { owned++; CHECK(registry_get(i)->state == RS_ACTIVE); }
    CHECK(owned == 4 && !counters.quarantines);
    puts("BIOS input after a native-first handback: fresh port/IRQ leases, refusal without a handback PASS");
}

/* fx-e500in: the E500 APM BIOS (5300) selects index 78h in the upper CMOS
 * bank; the monitor keeps that index private and serializes the data cycle
 * through the native accessor, as for 70h/71h. Combined round: the same
 * upper-bank model as test_apm_e500_upper_cmos (one model, both tests). */
static void test_apm_cmos_bank2(void)
{
    boot_fixture(true);
    cmos_model = true; cmos_upper[0x78] = 0x5A;
    uint32_t v = 0x78;
    unsigned writes = hw_writes;
    CHECK(!apm_io(0, 0x72, 1, true, &v) && apm_cmos_upper_index == 0x78 && hw_writes == writes);
    v = 0;
    CHECK(!apm_io(0, 0x73, 1, false, &v) && v == 0x5A && cmos_upper_cycles == 1 && cmos_upper_index == 0x78);
    v = 0x33;
    CHECK(!apm_io(0, 0x73, 1, true, &v) && cmos_upper[0x78] == 0x33 && cmos_upper_cycles == 2);
    v = 0;
    CHECK(!apm_io(0, 0x72, 1, false, &v) && v == 0x78 && (flags & V86_IF));
    CHECK(apm_io(0, 0x72, 2, false, &v) == -ENOSYS);      /* byte pair only, no window */
    cmos_model = false;
    puts("APM CMOS upper bank: private 72h index, 73h data through the native accessor PASS");
}

/* fx-e500in: fwinput_decode_packet, the BIOS-framed packet form. */
static void test_framed_packets(void)
{
    struct fwinput_decoder d = {0};
    struct fwinput_event ev[8];
    static const uint8_t press[3] = {0x01, 0, 0}, release[3] = {0, 0, 0}, moving[3] = {0x01, 5, 0};
    static const uint8_t signed_hdr[3] = {0x11, 0, 0}, normal[3] = {0x2A, 3, 0xFE}, overflow[3] = {0x48, 0, 0};
    fwinput_decode_mouse(&d, 0x08, 1);                     /* a stale partial stream */
    fwinput_decode_packet(&d, press, 2);
    CHECK(!d.mouse_count && fwinput_decode_poll(&d, ev, 8) == 1 && ev[0].type == FWINPUT_BUTTON && !ev[0].code && ev[0].value == 1);
    fwinput_decode_packet(&d, release, 3);
    CHECK(fwinput_decode_poll(&d, ev, 8) == 1 && !ev[0].code && !ev[0].value && d.stats.nobit3_packets == 2);
    fwinput_decode_packet(&d, moving, 4);
    fwinput_decode_packet(&d, signed_hdr, 4);
    CHECK(!fwinput_decode_poll(&d, ev, 8) && d.stats.rejected_packets == 2 && d.stats.last_rejected == 0x11);
    CHECK(d.stats.malformed == 2 && !d.stats.loss);
    fwinput_decode_packet(&d, normal, 5);
    CHECK(fwinput_decode_poll(&d, ev, 8) == 3 && ev[0].code == FWINPUT_X && ev[0].value == 3);
    CHECK(ev[1].code == FWINPUT_Y && ev[1].value == 2 && ev[2].type == FWINPUT_BUTTON && ev[2].code == 1);
    fwinput_decode_packet(&d, overflow, 6);
    CHECK(fwinput_decode_poll(&d, ev, 8) == 1 && ev[0].type == FWINPUT_RESYNC && d.stats.rejected_packets == 3);
    puts("firmware framed mouse packets: button-only without bit 3, motion/sign without bit 3 rejected, overflow loss PASS");
}

static void test_pm_timer(void)
{
    FIX(0x66,0xED);
    f.tf.edx = 0x608;
    CHECK(v86_emulate(&v, &f) == -V86_EPERM && !hw_reads && !hw_writes);
    FIX(0x66,0xED);
    f.tf.edx = 0x608; v.qemu_pmtimer = true; v.ticks = 123;
    CHECK(!v86_emulate(&v, &f) && f.tf.eax == 146761u * 3u && !hw_reads && !hw_writes);
    uint32_t value = 0;
    /* fx-port61: 3 PM cycles per PIT clock of the monitor's us clock. */
    fake_us = 1000000u; v.clock_us = fake_clock;
    CHECK(!v86_io(&v, 0x608, 4, false, &value) && value == ((1193182u * 3u) & 0xFFFFFFu));
    fake_us += 1;
    CHECK(!v86_io(&v, 0x608, 4, false, &value) && value == ((1193183u * 3u) & 0xFFFFFFu));
    fake_us = 0; v.clock_us = 0; v.ticks = 0;
    CHECK(!v86_io(&v, 0x608, 4, false, &value) && !value);
    CHECK(v86_io(&v, 0x608, 1, false, &value) == -V86_EPERM);
    CHECK(v86_io(&v, 0x608, 2, false, &value) == -V86_EPERM);
    CHECK(v86_io(&v, 0x608, 4, true, &value) == -V86_EPERM);
    CHECK(v86_io(&v, 0x609, 4, false, &value) == -V86_EPERM);
    CHECK(v86_io(&v, 0x604, 2, true, &value) == -V86_EPERM);
    CHECK(!hw_reads && !hw_writes);
}

static void video_fixture(void);
static void video_inventory(void);
/* fx-vesaddx: which upstream entry points the last operations ran. */
static bool ddx_ran(enum vesa_ddx_entry entry)
{
    uint8_t trace[64];
    unsigned n=vesa_ddx_trace(trace,sizeof(trace));
    for (unsigned i=0;i<n;i++) if (trace[i]==entry) return true;
    return false;
}
static void test_dpms(void)
{
    video_fixture();
    dpms_caps=5; dpms_set=99; dpms_set_failure=false;
    /* The first use initializes the screen on the loader's mode
     * (VESAScreenInit), then VESADisplayPowerManagementSet: one 4F10h. */
    CHECK(!biosvm_video_dpms(4) && dpms_set==4 && video_calls_of(0x4f10)==1);
    CHECK(ddx_ran(VESA_DDX_SCREENINIT) && ddx_ran(VESA_DDX_DPMS) && video_set_bx==0xC118);
    CHECK(!video_active && !video_claimed && !firmware.io && !firmware.max_call_ms);
    unsigned sets=video_calls_of(0x4f02);
    CHECK(!biosvm_video_dpms(0) && dpms_set==0);
    CHECK(!biosvm_video_dpms(1) && dpms_set==1);
    CHECK(video_calls_of(0x4f02)==sets && video_calls_of(0x4f10)==3);
    CHECK(biosvm_video_dpms(3)==-EINVAL);
    dpms_caps=0; dpms_set=99;
    CHECK(biosvm_video_dpms(4)==-EOPNOTSUPP && dpms_set==99);
    CHECK(!video_active && !video_claimed);
    dpms_caps=5; dpms_set_failure=true;
    CHECK(biosvm_video_dpms(4)==-EIO && !video_active && !video_claimed);
    dpms_set_failure=false;
    video_fail_ax=0x4f10;
    CHECK(biosvm_video_dpms(4)==-EIO && !video_active && !video_claimed);
    printf("PASS G10 real BIOS VM DPMS through the VESA driver: screen initialized once, on/standby/off registers, unsupported and failed set, VGA lease and aperture cleanup\n");
}
/* fx-hlplay round 4: the page flip of a present lease without an
 * accelerator is the VESA driver's AdjustFrame through the BIOS VM: one
 * 4F07h with BL=80h, CX=0, DX=the page's first scan line; refused while an
 * accelerator runs, before the screen is active, or for a bad start. */
static void test_display_start(void)
{
    video_fixture();
    flip_ready=true;
    unsigned before=video_calls_of(0x4f07);
    CHECK(biosvm_video_display_start(0,480)==-EBUSY && video_calls_of(0x4f07)==before); /* no active screen yet */
    CHECK(!biosvm_video_dpms(0)); /* VESAScreenInit on the loader's mode */
    before=video_calls_of(0x4f07);
    CHECK(!biosvm_video_display_start(0,480) && video_calls_of(0x4f07)==before+1);
    CHECK(video_start_bx==0x80 && video_start_cx==0 && video_start_dx==480 && ddx_ran(VESA_DDX_ADJUSTFRAME));
    CHECK(!video_active && !video_claimed && !firmware.io && !firmware.max_call_ms);
    CHECK(!biosvm_video_display_start(0,0) && video_start_dx==0 && video_calls_of(0x4f07)==before+2);
    fake_accel_live=true;
    CHECK(biosvm_video_display_start(0,480)==-EBUSY && video_calls_of(0x4f07)==before+2);
    fake_accel_live=false; flip_ready=false;
    CHECK(biosvm_video_display_start(0,480)==-EBUSY && video_calls_of(0x4f07)==before+2);
    flip_ready=true;
    CHECK(biosvm_video_display_start(0,0x10000)==-EINVAL);
    flip_ready=false;
    printf("PASS fx-hlplay real BIOS VM display start through VESAAdjustFrame: one 4F07h BL=80h CX=0 DX=row, refused with an accelerator, without the lease admission or an active screen\n");
}
static void test_video_calls(void)
{
    for (unsigned native = 0; native < 2; native++) {
        video_fixture();
        if (native) {
            g_boot.input_policy = CBI_INPUT_NATIVE;
            g_boot.flags &= ~(CBI_F_INPUT_FORCED | CBI_F_SAFE_MODE);
        }
        uint8_t m[256];
        CHECK(!biosvm_video_switch(0x111, m));
        /* Desktop mode = VESAPreInit + VESAScreenInit of the 16-bit screen. */
        CHECK(ddx_ran(VESA_DDX_PREINIT) && ddx_ran(VESA_DDX_SCREENINIT) && !ddx_ran(VESA_DDX_SWITCHMODE));
        CHECK(video_calls_of(0x4F02) == 1 && video_calls_of(0x4F00) == 3 && video_calls[video_call_count-2] == 0x4F03 && video_calls[video_call_count-1] == 0x4F01);
        CHECK(video_set_bx == 0xC111); /* fx-q3vbe: LFB, display memory preserved (D15) */
        CHECK((m[0] & 0x91) == 0x91 && getword(m + 18, 2) == 640 && getword(m + 50, 2) == 1280 && m[25] == 16);
        CHECK(!video_lease_count && !video_claimed && !video_active && !firmware.io && !firmware.max_call_ms);
        for (unsigned i=0;i<registry_count();i++)
            if (!strcmp(registry_get(i)->owner,"firmware-video")) CHECK(registry_get(i)->state==RS_RELEASED);
        CHECK(!vm_memory(0, 0xA0000, 1, false));
        CHECK(input_enabled == !native && lease_count == (native ? 0u : 4u));
        if (native) CHECK(!irq_fake[1] && !irq_fake[12]);
        struct biosvm_regs denied = {.interrupt = 0x10, .eax = 0x4F02, .ebx = 0x4111};
        unsigned before = enters;
        CHECK(biosvm_call(&denied, 100) == -V86_EPERM && enters == before);
        /* A completed VBE error: the BIOS refuses every mode set. */
        video_fail_ax = 0x4F02; video_fail_sticky = true; vesa_ddx_trace_reset();
        CHECK(biosvm_video_switch(0x112, m) == -V86_EIO);
        CHECK(!quarantined && !video_active && !vm_memory(0, 0xA0000, 1, false));
        CHECK(!video_claimed && !video_lease_count); /* completed VBE error also releases */
        video_fail_ax = 0; video_fail_sticky = false;
        CHECK(!biosvm_video_switch(0x111, m) && video_current_mode == 0x111 && video_set_bx == 0xC111);
        /* Application/desktop change within the screen is VESASwitchMode. */
        video_call_count = 0; vesa_ddx_trace_reset();
        g_boot.display.modes[5]=(struct ciuki_boot_display_mode){0x114,800,600,16,1600,1,0}; g_boot.display.mode_count=6;
        CHECK(biosvm_video_switch(0x114, m) == -V86_EIO); /* inventory entry the BIOS does not have */
        CHECK(!biosvm_video_switch(0x111, m) && ddx_ran(VESA_DDX_SWITCHMODE) && ddx_ran(VESA_DDX_ADJUSTFRAME));
        CHECK(!video_calls_of(0x4F00) && !video_calls_of(0x4F04));
        video_active = true;
        uint32_t value = 0x1234;
        CHECK(!video_io(0, 0x1CE, 2, true, &value));
        value = 0; CHECK(!video_io(0, 0x1CE, 2, false, &value) && value == 0x1234);
        /* Outside a broker video transaction (no claim) configuration
         * ports stay refused (fx-e500vid round 2 emulates them inside one). */
        CHECK(video_io(0, 0xCF8, 4, true, &value) == -ENOSYS);
        CHECK(logged("fullscreen_port_fault port=0cf8 width=4 write=1"));
        if (native) CHECK(video_io(0, 0x60, 1, false, &value) == -V86_EPERM);
        /* The driver's own VGA access is confined to the leased VGA ports. */
        uint8_t byte=0;
        CHECK(ddx_port_read(0,0x3C5,&byte)==0 && ddx_port_read(0,0x60,&byte)==-V86_EPERM && ddx_port_write(0,0xCF8,0)==-V86_EPERM);
        video_active = false;
        CHECK(ddx_port_read(0,0x3C5,&byte)==-V86_EPERM);
        execution_fault = 2;
        /* fx-q3vbe: a running timeout keeps the leases and arms one recovery;
         * the recovery timing out as well is the permanent quarantine. */
        before = enters;
        CHECK(biosvm_video_switch(0x112, m) == -V86_EIO && !family_quarantined[BIOS_VIDEO] && video_recovering);
        CHECK(enters == before + 1); /* nothing follows the faulted call */
        CHECK(video_claimed && video_lease_count == 4 && logged("step=video_recovery state=armed reason=timeout count=1 budget=2"));
        for (unsigned i = 0; i < video_lease_count; i++) CHECK(registry_get(video_leases[i].handle)->state == RS_ACTIVE);
        before = enters;
        CHECK(biosvm_video_switch(0x112, m) == -V86_EIO && family_quarantined[BIOS_VIDEO] && !quarantined);
        CHECK(enters == before + 1 && !video_recovering && logged("step=video_recovery state=failed reason=timeout"));
        before = enters;
        CHECK(biosvm_video_switch(0x111, m) == -V86_EIO && enters == before);
        CHECK(!video_active && !vm_memory(0, 0xA0000, 1, false));
        for (unsigned i = 0; i < video_lease_count; i++) CHECK(registry_get(video_leases[i].handle)->state == RS_QUARANTINED);
        CHECK(video_lease_count==4 && video_claimed);
        /* fx-1: firmware video holds 3B0h-3BBh and 3C0h-3DFh, never 3BCh-3BFh (LPT). */
        { bool lo=false,hi=false;
          for (unsigned i=0;i<video_lease_count;i++) { const struct resource *r=registry_get(video_leases[i].handle);
              if (r->type!=RES_PORT) continue;
              CHECK(r->end<=0x3BC || r->start>=0x3C0 || r->start==0x1CE);
              lo|=r->start==0x3B0 && r->end==0x3BC; hi|=r->start==0x3C0 && r->end==0x3E0; }
          CHECK(lo && hi); }
        struct vesa_ddx_status st; vesa_ddx_status(&st);
        CHECK(st.state==VESA_DDX_IDLE && !ddx_pages); /* a faulted screen is forgotten, its pages returned */
    }
    /* Preparation may run while Savage owns the same VGA ports. It performs
     * no video claim or firmware call; switch is invoked only after stop. */
    video_fixture(); g_boot.input_policy=CBI_INPUT_NATIVE; npci=0;
    int h=registry_claim(RES_PORT,0x3c0,0x3e0,"savage-vga",false);
    CHECK(h>=0); gen_t gen=registry_get(h)->generation;
    CHECK(!registry_activate(h,gen));
    unsigned before=enters;
    CHECK(!biosvm_video_prepare() && enters==before && !video_claimed && !video_lease_count);
    CHECK(registry_get(h)->state==RS_ACTIVE && registry_get(h)->generation==gen);
    CHECK(!registry_quiesce(h,gen,video_idle) && !registry_release(h,gen));
    /* No PCI display function: the entity is configured without PCI data. */
    uint8_t m[256]; CHECK(!biosvm_video_switch(0x111,m) && !video_claimed && !video_lease_count);
    CHECK(logged("[vesa] driver=xf86-video-vesa-2.3.0") && logged("pci_match=0"));
    h=registry_claim(RES_PORT,0x3c0,0x3e0,"savage-vga",false);
    CHECK(h>=0); /* firmware released the port interval for the next accelerator */
    puts("PASS biosvm video through the VESA driver: ScreenInit/SwitchMode 4F02(LFB, D15), read-back, VBE error and restore, temporary aperture/leases, driver port confinement, native-input isolation, timeout quarantine");
}

/* fx-chromerec Part 9 (review r6 finding 5): the common layer's check that a
 * retained owner's failed return left the legacy VGA decode free covers
 * every range claim_video claims: MONO and COLOUR ports, the A0000h-BFFFFh
 * window and, under QEMU, the Bochs DISPI ports (dispi_present). A held
 * range refuses; DISPI counts only where the broker would claim it. */
static void test_video_vga_free(void)
{
    video_fixture(); g_boot.input_policy=CBI_INPUT_NATIVE;
    g_boot.flags|=CBI_F_SMBIOS_QEMU;
    CHECK(dispi_present() && biosvm_video_vga_free());
    static const struct { enum res_type type; uint32_t start,end; } held[]={
        {RES_PORT,0x3b0,0x3bc},{RES_PORT,0x3c0,0x3e0},{RES_MMIO,0xa0000,0xb0000},
        {RES_MMIO,0xb8000,0xc0000},{RES_PORT,0x1ce,0x1d0}};
    for (unsigned i=0;i<ARRAY_SIZE(held);i++) {
        int h=registry_claim(held[i].type,held[i].start,held[i].end,"native-vga",false);
        CHECK(h>=0); gen_t gen=registry_get(h)->generation;
        CHECK(!biosvm_video_vga_free());
        if (held[i].type==RES_PORT && held[i].start==0x1ce) {
            g_boot.flags&=~CBI_F_SMBIOS_QEMU;
            CHECK(!dispi_present() && biosvm_video_vga_free());
            g_boot.flags|=CBI_F_SMBIOS_QEMU;
        }
        CHECK(!registry_release(h,gen) && biosvm_video_vga_free());
    }
    CHECK(!video_claimed && !video_lease_count && !video_call_count);
    puts("PASS biosvm_video_vga_free: MONO/COLOUR ports, the A0000h and B8000h window ranges and the QEMU DISPI ports each refuse while another owner holds them; DISPI only under QEMU");
}

static void test_fullscreen_calls(void)
{
    video_fixture();
    CHECK(!biosvm_video_prepare());
    video_checkpoint_error=-EIO;
    CHECK(biosvm_video_fullscreen_begin(0x13,NULL)==-EIO && !video_claimed && !video_call_count);
    video_checkpoint_error=0;
    unsigned checkpoints=video_checkpoints;
    /* Exclusive lease in a standard VGA mode: the desktop screen is
     * initialized (its snapshot) and leaves without VESALeaveVT's restore
     * (fx-duke3dperf round 2), then the client's own AH=00h/0Fh requests. */
    CHECK(!biosvm_video_fullscreen_begin(0x13,NULL));
    CHECK(video_checkpoints>checkpoints);
    CHECK(ddx_ran(VESA_DDX_SCREENINIT) && !ddx_ran(VESA_DDX_LEAVEVT));
    CHECK(fullscreen_video && video_claimed && video_lease_count==4);
    CHECK(!video_active && !firmware.io && !vm_memory(0,0xA0000,1,false));
    CHECK(video_current_mode==0x13 && video_calls[video_call_count-2]==0x13 && video_calls[video_call_count-1]==0x0F00);
    CHECK(video_state.queries==1 && video_state.saves==2 && !video_state.restores && video_state.bytes==1024);
    CHECK(video_calls_of(0x4F02)==1 && logged("fullscreen_begin mode=13 screen=init"));
    CHECK(!video_state.query_result && !video_state.save_result && !video_state.restore_result);
    uint8_t info[256];
    CHECK(biosvm_video_switch(0x111,info)==-EBUSY);
    video_checkpoint_error=-EIO; /* recovery continues despite a failed log sink */
    g_boot.flags&=~CBI_F_SMBIOS_QEMU;
    video_call_count=0; vesa_ddx_trace_reset();
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    CHECK(logged("step=fullscreen regs=in int=10 eax=00004f02"));
    g_boot.flags|=CBI_F_SMBIOS_QEMU;
    video_checkpoint_error=0;
    /* Return = VESAEnterVT: a mode set, viewport, read-back. No 4F04. */
    CHECK(ddx_ran(VESA_DDX_ENTERVT) && video_set_bx==0xC118);
    CHECK(video_current_mode==0x118 && !fullscreen_video && !video_claimed && !video_lease_count);
    CHECK(video_call_count==4 && video_calls[0]==0x4F02 && video_calls[1]==0x4F07 && video_calls[2]==0x4F03 && video_calls[3]==0x4F01);
    CHECK(biosvm_video_fullscreen_begin(0xFF,NULL)==-EINVAL);
    CHECK(!biosvm_video_fullscreen_begin(1,NULL)); video_fail_ax=0x4F02; video_fail_sticky=true;
    CHECK(biosvm_video_fullscreen_end(0x118,info)==-V86_EIO && !video_claimed && !fullscreen_video);
    /* A state larger than the driver's pages is not saved: upstream then
     * restores by mode number, and the lease still works. */
    video_fixture(); video_state_blocks=BIOSVM_VIDEO_STATE_MAX/64+1;
    CHECK(!biosvm_video_fullscreen_begin(3,NULL) && video_current_mode==3 && !video_state.saves && !video_state.restores);
    CHECK(video_state.queries==1 && video_state.bytes==BIOSVM_VIDEO_STATE_MAX+64);
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && video_current_mode==0x118);
    /* DOS packed modes leave the desktop once and use the firmware ID
     * directly. The desktop driver never adopts a guest screen/depth. */
    video_fixture();
    CHECK(biosvm_video_fullscreen_begin(0x101,NULL)==-EINVAL);
    CHECK(biosvm_video_fullscreen_begin(0x1F0,info)==-EINVAL && !video_call_count);
    CHECK(!biosvm_video_fullscreen_begin(0x101,info) && fullscreen_video && video_current_mode==0x101);
    CHECK(video_set_bx==0x4101 && info[25]==8 && getword(info+18,2)==640);
    CHECK(ddx_ran(VESA_DDX_SCREENINIT) && !ddx_ran(VESA_DDX_LEAVEVT));
    unsigned saves=video_state.saves;
    vesa_ddx_trace_reset();
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && video_current_mode==0x118 && !video_claimed);
    CHECK(ddx_ran(VESA_DDX_ENTERVT) && !ddx_ran(VESA_DDX_CLOSESCREEN) && video_state.saves==saves && video_set_bx==0xC118);
    video_call_count=0; video_fail_ax=0x4F02; video_fail_sticky=true;
    CHECK(biosvm_video_fullscreen_begin(0x101,info)==-V86_EIO && fullscreen_video);
    video_fail_ax=0; video_fail_sticky=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && !video_claimed && video_current_mode==0x118);
    vesa_ddx_trace_reset(); video_call_count=0;
    CHECK(!biosvm_video_fullscreen_begin(0x112,info) && video_set_bx==0x4112);
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && video_set_bx==0xC118);
    CHECK(!ddx_ran(VESA_DDX_LEAVEVT) && ddx_ran(VESA_DDX_ENTERVT) && !ddx_ran(VESA_DDX_SWITCHMODE));
    CHECK(logged("fullscreen_begin mode=112 screen=kept") && logged("bios_calls=3 desktop_sets=0 panel_calls=0 client_sets=1"));
    puts("PASS biosvm full-screen: desktop leaves without its LeaveVT restore (ScreenInit snapshot once) and returns by EnterVT, direct DOS VBE ID/depth, persistent snapshot/leases, oversized state and failed-set return");
}
/* fx-e500vid (Compaq Armada E500, Rage Mobility 1002:4C4Dh, boot 138): the
 * video BIOS's INT 10h 4F00h reads CONFIG_CHIP_ID through its Mach64 block
 * I/O BAR1 (2000h + E0h, atiregs.h IOPortTag(1Bh, 38h), ATIIOPort with
 * CPIOBase = PCI BAR1, atiprobe.c). The broker leases the adapter's own I/O
 * BARs with the VGA ranges: the read reaches the hardware, the transaction
 * completes, the family stays healthy. Another device's I/O BAR (a NIC at
 * 3000h) is still refused, as is the adapter's BAR when the PCI function's
 * I/O decode is off or two VGA functions make the owner ambiguous. */
static void e500_fixture(void)
{
    video_fixture();
    memset(pci_bar_size,0,sizeof(pci_bar_size)); memset(pci_bar_flag,0,sizeof(pci_bar_flag));
    pci[0]=(struct pci_func){.bus=1,.vendor=0x1002,.device=0x4c4d,.class_code=3,.command=7,
        .bar={0x40000000,0x2001,0x41000000}};
    pci[1]=(struct pci_func){.dev=9,.vendor=0x8086,.device=0x1229,.class_code=2,.command=7,.bar={0x41100000,0x3001}};
    npci=2;
    pci_bar_size[0][0]=0x1000000; pci_bar_flag[0][0]=PCI_RES_MEM;
    pci_bar_size[0][1]=256; pci_bar_flag[0][1]=PCI_RES_IO;
    pci_bar_size[0][2]=4096; pci_bar_flag[0][2]=PCI_RES_MEM;
    pci_bar_size[1][1]=64; pci_bar_flag[1][1]=PCI_RES_IO;
    physical[0x20e0]=0x4d; physical[0x20e1]=0x4c; physical[0x3000]=0x5a;
    video_probes=0; diagnostic_count=0; memset(diagnostic,0,sizeof(diagnostic));
    video_probe_body=0; video_probe_bytes=0; memset(cfg_fn,0,sizeof(cfg_fn)); cfg_latch=0; cfg_cycles=cfg_writes=0;
}
static void test_e500_adapter_io(void)
{
    uint8_t info[256];
    e500_fixture(); video_probe_port=0x20e0;
    unsigned reads=hw_reads;
    CHECK(!biosvm_video_fullscreen_begin(0x13,info) && video_probes>=1 && hw_reads>reads);
    CHECK(!family_disabled(BIOS_VIDEO) && fullscreen_video && video_claimed);
    CHECK(video_bar_count==1 && video_bars[0].first==0x2000 && video_bars[0].end==0x2100);
    CHECK(logged("step=adapter_io bdf=01:00.0 id=1002:4c4d bar=1 port=2000-20ff result=leased"));
    CHECK(!logged("fullscreen_port_fault port=20e0") && !logged("reason=port_denied"));
    bool leased=false;
    for (unsigned i=0;i<registry_count();i++) {
        const struct resource *r=registry_get(i);
        if (r->type==RES_PORT && r->start==0x2000 && r->end==0x2100 && r->state==RS_ACTIVE &&
            !strcmp(r->owner,"firmware-video")) leased=true;
        CHECK(!(r->type==RES_PORT && r->start==0x3000 && r->state!=RS_RELEASED && !strcmp(r->owner,"firmware-video")));
    }
    CHECK(leased);
    /* Every width inside the BAR reaches the adapter; an access that runs
     * past its end, or any other device's port, does not. */
    video_active=true;
    uint32_t value=0;
    CHECK(!video_io(0,0x20e0,2,false,&value) && value==0x4c4d);
    value=0x11223344; CHECK(!video_io(0,0x20f0,4,true,&value) && physical[0x20f0]==0x44 && physical[0x20f3]==0x11);
    value=0; CHECK(!video_io(0,0x20f0,4,false,&value) && value==0x11223344);
    value=0; CHECK(!video_io(0,0x20ff,1,false,&value));
    CHECK(video_io(0,0x20fe,4,false,&value)==-ENOSYS && logged("fullscreen_port_fault port=20fe width=4"));
    CHECK(video_io(0,0x3000,1,false,&value)==-ENOSYS && logged("fullscreen_port_fault port=3000 width=1"));
    video_active=false;
    /* The DOS mode chain keeps the BAR natively in the TSS bitmap (the
     * v86_enter fixture checks the bitmap on every entry). */
    CHECK(!biosvm_video_fullscreen_set_mode(0x13,info));
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && !video_claimed && !video_bar_count && !video_lease_count);
    for (unsigned i=0;i<registry_count();i++)
        if (registry_get(i)->type==RES_PORT && registry_get(i)->start==0x2000) CHECK(registry_get(i)->state==RS_RELEASED);
    printf("PASS fx-e500vid biosvm: INT 10h 4F00h reads the Rage Mobility's CONFIG_CHIP_ID at BAR1+E0h (20E0h) through the leased adapter I/O BAR, all widths inside it, released at the return\n");
    /* Another device's port stays refused: the old E500 failure, now only
     * for a port that is not the adapter's. */
    e500_fixture(); video_probe_port=0x3000;
    CHECK(biosvm_video_fullscreen_begin(0x13,info)<0 && family_disabled(BIOS_VIDEO));
    CHECK(logged("fullscreen_port_fault port=3000 width=2") && logged("reason=port_denied"));
    CHECK(logged("step=free_io port=3000-3001 result=pci_bar"));
    /* no mode set, no port write: the desktop mode is in force; read once */
    CHECK(!biosvm_video_fullscreen_reapply() && logged("reason=untouched result=0"));
    CHECK(biosvm_video_fullscreen_reapply()==-EINVAL);
    /* I/O decode off, or two VGA functions: no BAR is lent. */
    e500_fixture(); pci[0].command=6; video_probe_port=0x20e0;
    CHECK(biosvm_video_fullscreen_begin(0x13,info)<0 && logged("fullscreen_port_fault port=20e0 width=2"));
    e500_fixture(); video_probe_port=0x20e0;
    pci[2]=(struct pci_func){.bus=2,.vendor=0x5333,.device=0x8a22,.class_code=3,.command=7,.bar={0x50000000,0x4001}};
    pci_bar_size[2][1]=256; pci_bar_flag[2][1]=PCI_RES_IO; npci=3;
    CHECK(biosvm_video_fullscreen_begin(0x13,info)<0 && logged("step=adapter_io adapters=2 result=ambiguous"));
    /* A BAR still held by another owner is skipped; the family is not
     * quarantined for it (the BIOS then faults as before). */
    e500_fixture(); video_probe_port=0;
    int held=registry_claim(RES_PORT,0x2000,0x2100,"mach64",false); CHECK(held>=0);
    CHECK(!biosvm_video_fullscreen_begin(0x13,info) && !video_bar_count && logged("port=2000-20ff result=busy"));
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    CHECK(!registry_release(held,registry_get((unsigned)held)->generation));
    video_probe_port=0; npci=1; pci[0]=(struct pci_func){.vendor=0x1234,.device=0x1111,.class_code=3};
    memset(pci_bar_size,0,sizeof(pci_bar_size)); memset(pci_bar_flag,0,sizeof(pci_bar_flag));
    printf("PASS fx-e500vid biosvm: another device's I/O BAR, a function without I/O decode, two VGA owners and a BAR another owner holds stay refused; a refused entry without writes reports the desktop mode in force once\n");
}
/* fx-e500vid round 2 (lead decision: follow Windows 9x and the X server).
 * A video BIOS reaches every port at or above 100h that no registry owner
 * holds and no other PCI function decodes (Trident's MCLK/VCLK port 43C6h,
 * which no BAR describes); a port another driver claimed stays refused;
 * configuration mechanism #1 is emulated as X's int10 does, with real
 * cycles only for the BIOS's own card; with two cards the boot card is the
 * BIOS's (firmware framebuffer, else the legacy VGA route); a failed entry
 * that wrote only journaled VGA registers is put back by the kernel. */
static void test_e500_round2(void)
{
    uint8_t info[256];
    uint32_t value=0;
    /* Unclaimed fixed port (Trident 43C6h shape): leased by 4-port block. */
    e500_fixture(); video_probe_port=0x43c6; physical[0x43c6]=0x12; physical[0x43c7]=0x34;
    CHECK(!biosvm_video_fullscreen_begin(0x13,info) && video_probes>=1 && !family_disabled(BIOS_VIDEO));
    CHECK(logged("step=free_io port=43c4-43c7 result=leased") && !logged("fullscreen_port_fault port=43c6"));
    bool held=false;
    for (unsigned i=0;i<registry_count();i++) {
        const struct resource *r=registry_get(i);
        if (r->type==RES_PORT && r->start==0x43c4 && r->end==0x43c8 && r->state==RS_ACTIVE && !strcmp(r->owner,"firmware-video")) held=true;
    }
    CHECK(held && video_free_count==1);
    video_active=true;
    value=0x5a; CHECK(!video_io(0,0x43c8,1,true,&value) && physical[0x43c8]==0x5a && logged("port=43c8-43cb result=leased"));
    value=0; CHECK(!video_io(0,0x43c6,2,false,&value) && value==0x3412);
    /* the motherboard range keeps its virtual devices: no lease below 100h */
    value=0; CHECK(video_io(0,0xb2,1,true,&value)==-ENOSYS && !logged("step=free_io port=00b0"));
    video_active=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && !video_free_count && !video_claimed);
    for (unsigned i=0;i<registry_count();i++)
        if (registry_get(i)->type==RES_PORT && (registry_get(i)->start==0x43c4 || registry_get(i)->start==0x43c8))
            CHECK(registry_get(i)->state==RS_RELEASED);
    printf("PASS fx-e500vid round 2 biosvm: an unclaimed fixed port (Trident 43C6h) is leased to the video BIOS for the transaction and released at the return; the motherboard range is not\n");
    /* A port another driver claimed stays refused (ATA 1F0h). */
    e500_fixture(); video_probe_port=0x1f0;
    int ata=registry_claim(RES_PORT,0x1f0,0x1f8,"ata",false); CHECK(ata>=0);
    CHECK(biosvm_video_fullscreen_begin(0x13,info)<0 && family_disabled(BIOS_VIDEO));
    CHECK(logged("step=free_io port=01f0-01f1 result=claimed") && logged("fullscreen_port_fault port=01f0 width=2"));
    CHECK(!biosvm_video_fullscreen_reapply());
    CHECK(!registry_release(ata,registry_get((unsigned)ata)->generation));
    /* Configuration mechanism #1: the BIOS's own card only, X's latch. */
    e500_fixture(); video_probe_port=0;
    cfg_set(0,1,0,0,0x00,0x4c4d1002u); cfg_set(0,1,0,0,0x04,0x02000007u); cfg_set(1,0,9,0,0x00,0x12298086u);
    cfg_set(0,1,0,0,0x10,0x40000008u); cfg_set(0,1,0,0,0x14,0x00002001u);
    CHECK(!biosvm_video_fullscreen_begin(0x13,info) && video_card.valid && video_cfg_snapshot_valid);
    CHECK(video_cfg_saved[0]==0x02000007u && video_cfg_saved[1]==0x40000008u && video_cfg_saved[2]==0x2001u);
    video_active=true;
    uint32_t addr=0x80010000u, latch=cfg_latch; unsigned cycles=cfg_cycles, writes=cfg_writes;
    CHECK(!video_io(0,0xcf8,4,true,&addr) && cfg_latch==latch && cfg_cycles==cycles);
    value=0; CHECK(!video_io(0,0xcf8,4,false,&value) && value==0x80010000u);
    value=0; CHECK(!video_io(0,0xcfc,4,false,&value) && value==0x4c4d1002u && cfg_cycles==cycles+4 && cfg_latch==0x80010000u);
    value=0; CHECK(!video_io(0,0xcfe,2,false,&value) && value==0x4c4d);
    value=0; CHECK(!video_io(0,0xcfe,1,false,&value) && value==0x4d);
    addr=0x80010004u; CHECK(!video_io(0,0xcf8,4,true,&addr));
    value=0x0003; CHECK(!video_io(0,0xcfc,2,true,&value) && cfg_fn[0].space[4]==3 && logged("step=pci_config bdf=01:00.0 reg=04 width=2 write=1 value=00000003 result=own"));
    /* Combined round VID-4: the BIOS's write to its own command register
     * (and BAR0) is put back after the call from the claim-time snapshot,
     * logged; the status half (06h, write-one-to-clear) is not written. */
    CHECK(video_cfg_dirty);
    addr=0x80010010u; CHECK(!video_io(0,0xcf8,4,true,&addr));
    value=0x50000000u; CHECK(!video_io(0,0xcfc,4,true,&value) && cfg_fn[0].space[0x13]==0x50);
    writes=cfg_writes;
    CHECK(video_cfg_check()==2 && cfg_fn[0].space[4]==7 && cfg_fn[0].space[6]==0 && cfg_fn[0].space[7]==2);
    CHECK(cfg_fn[0].space[0x10]==8 && cfg_fn[0].space[0x13]==0x40 && cfg_writes>writes && !video_cfg_dirty);
    CHECK(logged("step=pci_config_restored bdf=01:00.0 reg=04 was=00000007 bios=00000003 now=00000007 result=restored"));
    CHECK(logged("step=pci_config_restored bdf=01:00.0 reg=10 was=40000008 bios=50000000 now=40000008 result=restored"));
    CHECK(video_cfg_check()==0); /* nothing written since: no cycle */
    /* another function present in the inventory (the NIC at 00:09.0):
     * reads reach it, as X int10 does; writes are dropped, no cycle */
    addr=0x80004800u; CHECK(!video_io(0,0xcf8,4,true,&addr));
    cycles=cfg_cycles; writes=cfg_writes;
    value=0; CHECK(!video_io(0,0xcfc,4,false,&value) && value==0x12298086u && cfg_cycles>cycles);
    value=0; CHECK(!video_io(0,0xcfe,2,false,&value) && value==0x1229u);
    value=0; CHECK(!video_io(0,0xcfc,4,true,&value) && cfg_writes==writes && cfg_fn[1].space[0]==0x86 && !video_cfg_dirty);
    /* a function absent from the inventory: all ones, no cycle */
    addr=0x80008800u; CHECK(!video_io(0,0xcf8,4,true,&addr));
    cycles=cfg_cycles;
    value=0; CHECK(!video_io(0,0xcfc,4,false,&value) && value==0xffffffffu && cfg_cycles==cycles);
    CHECK(logged("step=pci_config_restored") && video_cfg_logged==4);
    /* a byte at 0CF9h (Intel reset control) is the emulated latch's byte 1 */
    physical[0xcf9]=0; value=0x06; CHECK(!video_io(0,0xcf9,1,true,&value) && video_cfg_addr==0x80000600u && !physical[0xcf9]);
    CHECK(video_io(0,0xcfb,2,false,&value)==-ENOSYS); /* straddles the latch and the data port */
    video_active=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    printf("PASS fx-e500vid round 2 biosvm: PCI configuration mechanism #1 emulated as X int10 (private CONFIG_ADDRESS, all widths), own-card writes only, reads for every inventoried function, absent elsewhere, own command/BARs put back after the call (VID-4), 0CF9h never reaches the chipset\n");
    /* Two cards. The firmware framebuffer's card is the BIOS's. */
    uint32_t fb=g_boot.fb_phys, boot_flags=g_boot.flags;
    e500_fixture(); video_probe_port=0x20e0;
    pci[2]=(struct pci_func){.bus=2,.vendor=0x5333,.device=0x8a22,.class_code=3,.command=7,.bar={0x50000000,0x4001}};
    pci_bar_size[2][0]=0x1000000; pci_bar_flag[2][0]=PCI_RES_MEM; pci_bar_size[2][1]=256; pci_bar_flag[2][1]=PCI_RES_IO; npci=3;
    g_boot.fb_phys=0x40000000u; g_boot.flags&=~CBI_F_TEXT_MODE;
    CHECK(!biosvm_video_fullscreen_begin(0x13,info) && !family_disabled(BIOS_VIDEO));
    CHECK(logged("adapters=2 bdf=01:00.0 id=1002:4c4d result=boot_card how=firmware_fb") && logged("bar=1 port=2000-20ff result=leased"));
    video_active=true;
    value=0; CHECK(video_io(0,0x4000,1,false,&value)==-ENOSYS && logged("step=free_io port=4000-4000 result=pci_bar"));
    video_active=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    /* No framebuffer: the first legacy VGA device, whose bridges forward
     * VGA (here the second card behind 00:1E.0; 00:01.0 does not forward). */
    e500_fixture(); video_probe_port=0;
    pci[2]=(struct pci_func){.bus=2,.vendor=0x5333,.device=0x8a22,.class_code=3,.command=7,.bar={0x50000000,0x4001}};
    pci[3]=(struct pci_func){.dev=1,.vendor=0x8086,.device=0x7191,.class_code=6,.subclass=4,.header_type=1,.command=7};
    pci[4]=(struct pci_func){.dev=0x1e,.vendor=0x8086,.device=0x244e,.class_code=6,.subclass=4,.header_type=1,.command=7};
    pci_bar_size[2][0]=0x1000000; pci_bar_flag[2][0]=PCI_RES_MEM; pci_bar_size[2][1]=256; pci_bar_flag[2][1]=PCI_RES_IO; npci=5;
    cfg_set(0,0,1,0,0x18,0x00010100u); cfg_set(0,0,1,0,0x3c,0);
    cfg_set(1,0,0x1e,0,0x18,0x00020200u); cfg_set(1,0,0x1e,0,0x3c,8u<<16);
    g_boot.fb_phys=0;
    CHECK(!biosvm_video_fullscreen_begin(0x13,info));
    CHECK(logged("adapters=2 bdf=02:00.0 id=5333:8a22 result=boot_card how=legacy_vga") && logged("bar=1 port=4000-40ff result=leased"));
    video_active=true;
    value=0; CHECK(!video_io(0,0x4010,1,false,&value));
    value=0; CHECK(video_io(0,0x20e0,2,false,&value)==-ENOSYS && logged("step=free_io port=20e0-20e1 result=pci_bar"));
    video_active=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    g_boot.fb_phys=fb; g_boot.flags=boot_flags;
    printf("PASS fx-e500vid round 2 biosvm: with two VGA cards the boot card's BIOS gets its BARs (firmware framebuffer first, else the VGA route), the other card's ports stay refused\n");
    /* Recovery: SR01 written (screen off), then a refused port. The journal
     * puts SR01 and the sequencer index back; the desktop mode is in force. */
    e500_fixture(); g_boot.panel_source=0;
    panel_model=true; memset(panel_sr,0,sizeof(panel_sr)); memset(panel_cr,0,sizeof(panel_cr));
    panel_sr[1]=0x01; panel_si=0x02;
    static const uint8_t blank_then_fault[]={0xBA,0xC4,0x03,0xB0,0x01,0xEE,0xBA,0xC5,0x03,0xB0,0x21,0xEE,
                                             0xBA,0xF0,0x01,0xED,0xB8,0x4F,0x00,0xCF};
    video_probe_body=blank_then_fault; video_probe_bytes=sizeof(blank_then_fault);
    ata=registry_claim(RES_PORT,0x1f0,0x1f8,"ata",false); CHECK(ata>=0);
    CHECK(biosvm_video_fullscreen_begin(0x13,info)<0 && panel_sr[1]==0x21 && panel_si==1);
    CHECK(logged("port_writes=2 untouched=0 journal=2 reapply=yes"));
    CHECK(!biosvm_video_fullscreen_reapply() && panel_sr[1]==0x01 && panel_si==0x02 && logged("reason=replayed result=0"));
    CHECK(biosvm_video_fullscreen_reapply()==-EINVAL);
    /* An extended index or an adapter register is not put back. */
    e500_fixture(); panel_model=true; memset(panel_sr,0,sizeof(panel_sr)); panel_si=0;
    ata=registry_claim(RES_PORT,0x1f0,0x1f8,"ata",false); CHECK(ata>=0);
    static const uint8_t unlock_then_fault[]={0xBA,0xC4,0x03,0xB0,0x0B,0xEE,0xBA,0xC5,0x03,0xB0,0x21,0xEE,
                                              0xBA,0xF0,0x01,0xED,0xB8,0x4F,0x00,0xCF};
    video_probe_body=unlock_then_fault; video_probe_bytes=sizeof(unlock_then_fault);
    CHECK(biosvm_video_fullscreen_begin(0x13,info)<0 && logged("reapply=extended"));
    CHECK(biosvm_video_fullscreen_reapply()==-EIO && logged("port=03c5 reason=extended result=-5") && panel_sr[0x0b]==0x21);
    e500_fixture(); panel_model=false;
    ata=registry_claim(RES_PORT,0x1f0,0x1f8,"ata",false); CHECK(ata>=0);
    static const uint8_t chip_then_fault[]={0xBA,0xE0,0x20,0xB0,0x01,0xEE,0xBA,0xF0,0x01,0xED,0xB8,0x4F,0x00,0xCF};
    video_probe_body=chip_then_fault; video_probe_bytes=sizeof(chip_then_fault);
    CHECK(biosvm_video_fullscreen_begin(0x13,info)<0 && physical[0x20e0]==1);
    CHECK(biosvm_video_fullscreen_reapply()==-EIO && logged("port=20e0 reason=register result=-5"));
    CHECK(!registry_release(ata,registry_get((unsigned)ata)->generation));
    panel_model=false; video_probe_body=0; video_probe_bytes=0;
    video_probe_port=0; npci=1; pci[0]=(struct pci_func){.vendor=0x1234,.device=0x1111,.class_code=3};
    memset(pci_bar_size,0,sizeof(pci_bar_size)); memset(pci_bar_flag,0,sizeof(pci_bar_flag)); memset(cfg_fn,0,sizeof(cfg_fn));
    printf("PASS fx-e500vid round 2 biosvm: a failed entry that wrote only journaled VGA registers is put back by the kernel and read back (mode in force); an extended index or an adapter register write is not reapplicable\n");
}
/* Combined round, review VID-3: an APM-only machine (no ACPI owner, nothing
 * claims the power ports). The video BIOS still may not reach PM1_CNT, the
 * PM timer, the GPE block, an SMI command port at or above 100h (VIA
 * PMBASE+2Fh shape: 402Fh) or ELCR 4D0h-4D1h; an unclaimed fixed port
 * elsewhere (Trident 43C6h) is still lent. The APM broker's installed
 * window is honoured the same way. */
static void test_video_power_ports(void)
{
    uint8_t info[256];
    e500_fixture(); video_probe_port=0; apm_window_set=false;
    fadt_fixture=true;
    fadt_blocks=(struct apm_pm_blocks){.pm1a_evt=0x1000,.pm1a_cnt=0x1004,.pm_tmr=0x1008,.gpe0=0x1028,.smi_cmd=0x402f,
                                       .pm1_evt_len=4,.pm1_cnt_len=2,.pm_tmr_len=4,.gpe0_len=8};
    CHECK(!biosvm_video_fullscreen_begin(0x13,info) && !family_disabled(BIOS_VIDEO));
    video_active=true;
    uint32_t value=0x2001;
    CHECK(video_io(0,0x1004,2,true,&value)==-ENOSYS && logged("step=free_io port=1004-1005 result=power"));
    value=0; CHECK(video_io(0,0x1008,4,false,&value)==-ENOSYS);
    value=0; CHECK(video_io(0,0x102a,1,true,&value)==-ENOSYS);
    value=0x55; CHECK(video_io(0,0x402f,1,true,&value)==-ENOSYS && logged("step=free_io port=402f-402f result=power"));
    value=0; CHECK(video_io(0,0x4d0,1,true,&value)==-ENOSYS && logged("step=free_io port=04d0-04d0 result=power"));
    value=0; CHECK(video_io(0,0x4d1,1,false,&value)==-ENOSYS);
    /* a block that only touches the window's edge is not lent as a whole */
    value=0; CHECK(video_io(0,0x402c,1,false,&value)==0 && logged("step=free_io port=402c-402c result=leased"));
    value=0x5a; CHECK(!video_io(0,0x43c6,1,true,&value) && physical[0x43c6]==0x5a);
    for (unsigned i=0;i<registry_count();i++) {
        const struct resource *r=registry_get(i);
        if (r->type==RES_PORT && !strcmp(r->owner,"firmware-video") && r->state==RS_ACTIVE)
            CHECK(!(r->start<0x100c && r->end>0x1000) && !(r->start<0x4030 && r->end>0x402f) && !(r->start<0x4d2 && r->end>0x4d0));
    }
    video_active=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    /* No FADT at all: ELCR still refused; the APM broker's own window (a
     * chipset PMBASE at 8000h) when it is installed. */
    fadt_fixture=false;
    struct apm_port_window w; apm_port_window_build(&w,NULL,0x8000,128);
    CHECK(!biosvm_apm_set_window(&w));
    e500_fixture(); video_probe_port=0;
    CHECK(!biosvm_video_fullscreen_begin(0x13,info));
    video_active=true;
    value=0; CHECK(video_io(0,0x8004,2,true,&value)==-ENOSYS && logged("step=free_io port=8004-8005 result=power"));
    value=0; CHECK(video_io(0,0x4d0,1,true,&value)==-ENOSYS);
    value=0; CHECK(video_io(0,0x8080,1,false,&value)==0);
    video_active=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    apm_window_set=false; memset(&apm_window,0,sizeof(apm_window));
    printf("PASS combined VID-3: on an APM-only machine the video BIOS cannot reach PM1_CNT, PM_TMR, GPE0, SMI_CMD 402Fh or ELCR 4D0h-4D1h (unclaimed but power-owned); the APM broker's window is honoured; other free ports still leased\n");
}
/* Combined round, review VID-1: a broker holder that never releases. The
 * DOS return times out after its bound (fx-q3lease item 6) and the
 * mode-in-force step that follows it is bounded the same way, so the
 * display reaches its restore() fallback; neither waits forever.
 * Review VID-2: an entry that fails with the family still enabled is
 * followed by the return's BIOS desktop set (unjournaled); the entry's
 * journal is then void and the replay is refused (reason=end), so a
 * stale read-back cannot report a verified mode in force. */
static void test_fullscreen_return_bounds(void)
{
    uint8_t info[256];
    video_fixture();
    CHECK(!biosvm_video_fullscreen_begin(0x101,info) && fullscreen_video);
    struct task *saved=g_current;
    request_mutex.owner=&worker_fake; diagnostic_count=0; memset(diagnostic,0,sizeof(diagnostic));
    uint64_t start=g_ticks;
    CHECK(biosvm_video_fullscreen_end(0x118,info)==-V86_ETIMEDOUT && logged("step=fullscreen_end state=broker-timeout"));
    CHECK(g_ticks-start<=FULLSCREEN_END_LOCK_MS+1u);
    start=g_ticks;
    CHECK(biosvm_video_fullscreen_reapply()==-V86_ETIMEDOUT && logged("step=mode_in_force state=broker-timeout"));
    CHECK(g_ticks-start<=FULLSCREEN_END_LOCK_MS+1u && g_current==saved);
    request_mutex.owner=0;
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && !fullscreen_video && !video_claimed);
    printf("PASS combined VID-1: a held broker bounds both the DOS return and the mode-in-force step (%u ms each), no unbounded wait before the display's fallback\n",
           FULLSCREEN_END_LOCK_MS);
    /* VID-2 */
    video_fixture(); video_call_count=0; video_fail_ax=0x4F02; video_fail_sticky=true;
    CHECK(biosvm_video_fullscreen_begin(0x101,info)==-V86_EIO && fullscreen_video && !family_disabled(BIOS_VIDEO));
    CHECK(fullscreen_failed);
    /* The fixture's ScreenInit writes the attribute controller (3C0h), so
     * this entry is already non-reapplicable; make it the strongest case
     * the review names: an entry recorded as untouched with a clean
     * journal, whose verdict the return's BIOS set must void. */
    fullscreen_untouched=true; video_undo_why=0; video_undo_count=0;
    CHECK(biosvm_video_fullscreen_end(0x118,info)==-V86_EIO && !fullscreen_video);
    CHECK(biosvm_video_fullscreen_reapply()==-EIO && logged("reason=end result=-5"));
    CHECK(!logged("reason=replayed result=0") && !logged("reason=untouched result=0"));
    CHECK(biosvm_video_fullscreen_reapply()==-EINVAL);
    video_fail_ax=0; video_fail_sticky=false;
    /* A failed entry with the family quarantined skips the return's BIOS:
     * its journal stays valid (the E500 untouched case, unchanged). */
    printf("PASS combined VID-2: after a failed entry the return's unjournaled BIOS set voids the journal; the replay is refused (reason=end) and the display's restore() runs\n");
}
/* fx-e500vid round 2: the Armada E500's APM BIOS (INT 15h 5300h at
 * F000:72AE..72BE, boot 138: out 72h,al; out EDh,al x2; in al,73h) reads
 * the PIIX4 upper CMOS bank. 72h is its private index, 73h one serialized
 * cycle through the CMOS owner, the standard index restored after it. */
static void test_apm_e500_upper_cmos(void)
{
    boot_fixture(true); CHECK(!biosvm_init()); cmos_model=true;
    memset(cmos_upper,0,sizeof(cmos_upper)); cmos_upper_index=0; cmos_upper_cycles=0; apm_cmos_upper_index=0;
    cmos_upper[0x78]=0xA5;
    uint32_t f=irq_save(); rtc_select(0x09); irq_restore(f);
    const uint8_t code[]={0xB0,0x78,0xE6,0x72,0xE6,0xED,0xE6,0xED,0xE4,0x73,0xCF};
    ivt(0x15,0xF000,0x72AE); memcpy(ram+0xF72AE,code,sizeof(code));
    struct biosvm_regs r={.interrupt=0x15,.eax=0x5300};
    CHECK(!biosvm_apm_call(&r,2000));
    CHECK((uint8_t)r.eax==0xA5 && cmos_upper_cycles==1 && apm_cmos_upper_index==0x78 && cmos_upper_index==0x78);
    CHECK(cmos_index==0x09 && rtc_index_shadow==0x09);
    CHECK(!family_quarantined[BIOS_APM] && !logged("port=0072"));
    uint32_t value=0x10; CHECK(!apm_io(0,0x72,1,true,&value));
    value=0x3c; CHECK(!apm_io(0,0x73,1,true,&value) && cmos_upper[0x10]==0x3c);
    value=0; CHECK(!apm_io(0,0x72,1,false,&value) && value==0x10);
    value=0; CHECK(!apm_io(0,0x73,1,false,&value) && value==0x3c);
    CHECK(apm_io(0,0x73,2,false,&value)==-ENOSYS);
    /* fx-e500in combined round: ACPI AML's CMOS reads take the same upper
     * accessor (fs_cmos_read_bank), index bit 7 masked on both banks, the
     * standard 70h index restored after the upper cycle. */
    cmos_upper[0x01]=0x5e; cmos_values[0x30]=0x77; cmos_upper_cycles=0;
    f=irq_save(); rtc_select(0x0b); irq_restore(f);
    CHECK(fs_cmos_read_bank(1,0x81)==0x5e && cmos_upper_index==0x01 && cmos_upper_cycles==1);
    CHECK(cmos_index==0x0b && rtc_index_shadow==0x0b);
    CHECK(fs_cmos_read_bank(0,0xb0)==0x77 && cmos_index==0x0b);
    cmos_model=false;
    printf("PASS fx-e500vid round 2 APM: INT 15h 5300h reads the upper CMOS bank (72h private index, 73h one serialized cycle, standard index restored); no port fault, APM not quarantined\n");
}
static void test_fullscreen_mode_chain(void)
{
    video_fixture();
    uint8_t info[256];
    CHECK(!biosvm_video_fullscreen_begin(0x13,info));
    CHECK(video_saved_mode==0x118);
    unsigned leases=video_lease_count,saves=video_state.saves,restores=video_state.restores;
    unsigned checkpoints=video_checkpoints,records=video_records;
    const uint16_t modes[]={0x101,0x13,0x101,0x112,0x13};
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        CHECK(!biosvm_video_fullscreen_set_mode(modes[i],info));
        CHECK(fullscreen_video && video_claimed && video_lease_count==leases);
        CHECK(video_current_mode==modes[i]);
        CHECK(!video_active && !firmware.io && !vm_memory(0,0xA0000,1,false));
    }
    CHECK(!video_state.query_result && !video_state.save_result && !video_state.restore_result);
    CHECK(video_state.saves==saves && video_state.restores==restores);
    CHECK(video_checkpoints==checkpoints && video_records>records);
    /* Real option-ROM I/O executes natively after a task switch; PIC/PIT,
     * LPT and RTC remain denied in the TSS bitmap. */
    uint8_t code[270]={0xBA,0xD4,0x03,0xB8,0x38,0x48,0xEF,0xBA,0xDA,0x03};
    memset(code+10,0xEC,256);code[266]=0xCF;
    memcpy(ram+0xF0700,code,267);video_preempt_io=true;
    uint64_t io=firmware.stats.insn[V86_IN]+firmware.stats.insn[V86_OUT];
    CHECK(!biosvm_video_fullscreen_set_mode(0x13,info));
    CHECK(video_native_io>=257 && firmware.stats.insn[V86_IN]+firmware.stats.insn[V86_OUT]==io);
    for (unsigned p=0;p<65536;p++) CHECK(firmware_bitmap[p/8]&(1u<<(p%8)));
    ram[0xF0700]=0xCF;
    /* A banked mode absent from the desktop driver's screen still works. */
    CHECK(!biosvm_video_fullscreen_set_mode(0x130,info) && video_set_bx==0x130);
    video_fail_ax=0x4F02; video_fail_sticky=true;
    CHECK(biosvm_video_fullscreen_set_mode(0x101,info)==-V86_EIO && fullscreen_video && video_claimed);
    video_fail_ax=0; video_fail_sticky=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && video_current_mode==0x118 && !video_claimed);
    CHECK(video_set_bx==0xC118 && ddx_pages);
    puts("PASS fx-dosfsmode firmware: retained claims through 13h/101h/13h/112h/13h, one desktop VT leave across all DOS modes, bounded firmware failure and return to the desktop mode");
}
static void test_fullscreen_vbe_services(void)
{
    video_fixture(); video_dac8=true;
    uint8_t info[256];CHECK(!biosvm_video_fullscreen_begin(0x101,info));
    /* The DOS mode retains the firmware default, independently of DDX. */
    CHECK(biosvm_video_dac_bits()==6 && video_dac_bits==6);
    unsigned leases=video_lease_count;
    struct biosvm_regs r={.eax=0x4F01,.ecx=0x101,.es=0xDEAD,.edi=0xFFFFFFFF};
    CHECK(!biosvm_video_fullscreen_vbe(&r,info,256) && (uint16_t)r.eax==0x004F);
    r=(struct biosvm_regs){.eax=0x4F06,.ebx=1};
    CHECK(!biosvm_video_fullscreen_vbe(&r,NULL,0) && r.ebx==640 && r.edx==1024);
    uint64_t before=g_ticks;r=(struct biosvm_regs){.eax=0x4F07,.ebx=0x80,.edx=480};
    CHECK(!biosvm_video_fullscreen_vbe(&r,NULL,0) && g_ticks>=before+17);
    r=(struct biosvm_regs){.eax=0x4F08,.ebx=0x800};
    CHECK(!biosvm_video_fullscreen_vbe(&r,NULL,0) && r.ebx==0x800);
    uint8_t timing[59]={0};
    putword(timing,2,800);putword(timing+2,2,656);putword(timing+4,2,752);
    putword(timing+6,2,525);putword(timing+8,2,490);putword(timing+10,2,492);
    timing[12]=12;putword(timing+13,4,25175000);putword(timing+17,2,5994);
    /* DOS timing uses checked private scratch and D11 without changing
     * the desktop driver's Modeline. */
    CHECK(!biosvm_video_fullscreen_timing(0x101,timing,info) && !memcmp(video_crtc,timing,59));
    CHECK(video_set_bx==0x4901 && !video_calls_of(0x4F0B));
    r=(struct biosvm_regs){.eax=0x4F0B,.edx=0x118,.ecx=25175000};
    CHECK(!biosvm_video_fullscreen_vbe(&r,NULL,0) && r.ecx==25175000);
    CHECK(fullscreen_video && video_lease_count==leases && !video_active && !firmware.io);
    unsigned calls=video_call_count;
    r=(struct biosvm_regs){.eax=0x4F02};CHECK(biosvm_video_fullscreen_vbe(&r,NULL,0)==-EINVAL);
    r=(struct biosvm_regs){.eax=0x4F01,.ecx=0x1FF};CHECK(biosvm_video_fullscreen_vbe(&r,info,256)==-EOPNOTSUPP);
    r=(struct biosvm_regs){.eax=0x4F09,.ecx=257};CHECK(biosvm_video_fullscreen_vbe(&r,info,256)==-EINVAL);
    CHECK(video_call_count==calls);
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    r=(struct biosvm_regs){.eax=0x4F06,.ebx=1};CHECK(biosvm_video_fullscreen_vbe(&r,NULL,0)==-V86_EIO);
    puts("PASS fx-dosvesa firmware: private scratch, actual BIOS retrace wait, retained leases, bounded VBE service allowlist, direct DOS CRTC timing, no calls after end");
}
static void test_fullscreen_large_state(void)
{
    const unsigned sizes[]={1,0x3B,BIOSVM_VIDEO_STATE_MAX/64-1};
    for (unsigned n=0;n<ARRAY_SIZE(sizes);n++) {
        video_fixture();
        CHECK(!biosvm_video_prepare());
        CHECK(mappings[6].start==BIOSVM_VIDEO_STATE &&
            mappings[6].end==BIOSVM_VIDEO_STATE+BIOSVM_VIDEO_STATE_SIZE);
        CHECK(!vm_memory(0,BIOSVM_VIDEO_STATE+BIOSVM_VIDEO_STATE_SIZE,1,true));
        memset(ram+BIOSVM_SCRATCH+0x500,0xA7,0x300);
        video_state_blocks=sizes[n];
        uint8_t info[256];
        CHECK(!biosvm_video_fullscreen_begin(0x13,info));
        CHECK(video_state.bytes==sizes[n]*64 && video_state.saves==2 && !video_state.restores && fullscreen_video && video_claimed);
        CHECK(!biosvm_video_fullscreen_end(0x118,info));
        /* Intervening firmware may alter the real-mode pages: the driver
         * reloads every byte from its own copy (pstate) before a restore,
         * which the BIOS model checks byte by byte. Since fx-duke3dperf
         * round 2 a DOS full screen leaves without that restore; suspend
         * (VESALeaveVT) still makes it. */
        memset(ram+BIOSVM_VIDEO_STATE+PAGE_SIZE,0xCC,BIOSVM_VIDEO_STATE_SIZE-PAGE_SIZE);
        memset(ram+BIOSVM_SCRATCH+0x800,0xDE,0x800);
        CHECK(!biosvm_video_power_state(false) && video_state.restores==1 && !video_state.restore_result);
        CHECK(!biosvm_video_power_state(true) && video_current_mode==0x118);
        CHECK(!biosvm_video_fullscreen_begin(0x13,info) && video_state.restores==1 && !video_state.restore_result);
        CHECK(!biosvm_video_fullscreen_end(0x118,info));
        CHECK(video_current_mode==0x118 && !video_claimed && !fullscreen_video);
        for (unsigned i=0x500;i<0x800;i++) CHECK(ram[BIOSVM_SCRATCH+i]==0xA7);
    }
    for (unsigned n=0;n<2;n++) {
        /* No state (zero or absurd size): no save, restore by mode number. */
        video_fixture();
        video_state_blocks=n ? 0xFFFF : 0;
        uint8_t info[256];
        CHECK(!biosvm_video_fullscreen_begin(0x13,0) && video_current_mode==0x13 && fullscreen_video);
        if (n) CHECK(!video_state.saves && !video_state.restores);
        CHECK(!biosvm_video_fullscreen_end(0x118,info) && video_current_mode==0x118 && !video_claimed);
    }
    boot_fixture(true);
    g_boot.e820[0].length=BIOSVM_VIDEO_STATE+BIOSVM_VIDEO_STATE_SIZE-PAGE_SIZE;
    CHECK(biosvm_video_prepare()==-EFAULT && !initialized && !low_pt);
    for (unsigned page=0;page<BIOSVM_VIDEO_STATE_SIZE/PAGE_SIZE;page++) {
        boot_fixture(true); unreserved_page=BIOSVM_VIDEO_STATE+page*PAGE_SIZE;
        CHECK(biosvm_video_prepare()==-EFAULT && !initialized && !low_pt);
    }
    puts("PASS fx-biosvm2 VBE: BX=0001/003B/007F state round trips from the driver's copy (suspend's LeaveVT; a DOS full screen leaves without it), isolated scratch/stack, zero/oversize state restored by mode, reservation refusal");
}

static void test_apm_cmos(void)
{
    boot_fixture(true); CHECK(!biosvm_init()); cmos_model=true;
    cmos_values[0x6B]=0x59; cmos_values[0x60]=7;
    /* Native selection, including the policy's NMI bit, must survive each
     * firmware data cycle and an interleaved EC/calendar read. */
    uint32_t f=irq_save(); rtc_select(0x09); irq_restore(f);
    CHECK(fs_cmos_read(0x60)==7 && cmos_index==0x09 && (flags&V86_IF));
    f=irq_save(); rtc_write(0,0x0B,6); rtc_select(0x09); irq_restore(f);
    /* Exact T23 fault bytes at F000:4633: IN AL,71h; OUT EDh,AL.
     * Earlier code selects 6Bh with NMI disabled. */
    const uint8_t code[]={0xB0,0xEB,0xE6,0x70,0x90,0x90,0xE4,0x71,0xE6,0xED,0xCF};
    ivt(0x15,0xF000,0x462D); memcpy(ram+0xF462D,code,sizeof(code));
    struct biosvm_regs r={.interrupt=0x15,.eax=0x5301};
    unsigned before=cmos_data_reads;
    CHECK(!firmware.rtc_valid && !biosvm_apm_call(&r,2000));
    CHECK((uint8_t)r.eax==0x59 && cmos_data_reads==before+1 && cmos_nmi_cycles);
    CHECK(cmos_index==0x09 && rtc_index_shadow==0x09 && firmware.rtc_index==0xEB);
    CHECK(!family_quarantined[BIOS_APM] && !quarantined && !firmware.io);
    struct biosvm_failure failure; biosvm_last_failure(&failure); CHECK(!failure.error);
    /* Virtual OUT70 survives a native access before IN71; both NMI
     * states, CMOS writes, and entry with physical IF already clear. */
    for (unsigned nmi=0;nmi<2;nmi++) {
        uint32_t value=0x6B|(nmi<<7);
        CHECK(!apm_io(0,0x70,1,true,&value));
        CHECK(fs_cmos_read(0x60)==7 && cmos_index==0x09);
        value=0; CHECK(!apm_io(0,0x70,1,false,&value) && value==(0x6Bu|(nmi<<7)));
        value=0x42+nmi; f=irq_save();
        CHECK(!apm_io(0,0x71,1,true,&value) && !flags && cmos_index==0x09);
        value=0; CHECK(!apm_io(0,0x71,1,false,&value) && value==0x42+nmi && !flags);
        irq_restore(f);
    }
    f=irq_save(); rtc_select(0x89); irq_restore(f);
    CHECK(fs_cmos_read(0x60)==7 && cmos_index==0x89 && rtc_index_shadow==0x89);
    CHECK(fs_cmos_bios_data(0x6B,false,0)==0x43 && cmos_index==0x89);
    /* The APM callback alone widens CMOS; ordinary firmware retains its
     * explicit cache requirement and wide cycles retain generic refusal. */
    uint32_t value=0;
    CHECK(v86_io(&firmware,0x71,1,false,&value)==-V86_EIO);
    CHECK(apm_io(0,0x71,2,false,&value)==-ENOSYS);
    CHECK(v86_io(&firmware,0x71,2,false,&value)==-V86_EPERM);
    puts("PASS fx-biosvm2 CMOS: T23 E4 71 E6 ED, no cache/quarantine, RTC/EC interleaving, index/NMI/IF restoration, byte-only APM policy");
}
/* fx-q3vbe (T23 712f000a): a Quake III lease return's 4F02(118h) ran out of
 * its 2 s at C000:01BF and the family quarantine left the desktop and every
 * DOS full screen without mode sets. A running timeout arms one recovery:
 * the display's immediate restore (or the full screen's state restore) is
 * the proof; a failed proof, a fault or a spent budget stays permanent. */
static void video_inventory(void)
{
    /* The loader's inventory of the BIOS modes and its boot mode. */
    g_boot.version=3;
    g_boot.display.tag=CBI_DISPLAY_TAG; g_boot.display.size=sizeof(g_boot.display);
    g_boot.display.vbe_version=0x300; g_boot.display.vram_bytes=4u<<20;
    g_boot.display.mode_count=sizeof(video_modes)/sizeof(*video_modes);
    for (unsigned i=0;i<g_boot.display.mode_count;i++)
        g_boot.display.modes[i]=(struct ciuki_boot_display_mode){video_modes[i].number,video_modes[i].width,
            video_modes[i].height,video_modes[i].bpp,(uint16_t)(video_modes[i].width*(video_modes[i].bpp/8u)),!video_modes[i].windowed,0};
    g_boot.vbe_mode=0x118;
    strcpy((char *)ram+0xF0800,"Model VBE BIOS");
    for (unsigned i=0;i<g_boot.display.mode_count;i++) putword(ram+0xF0900+i*2,2,video_modes[i].number);
    putword(ram+0xF0900+g_boot.display.mode_count*2,2,0xFFFF);
}
static void video_fixture(void)
{
    boot_fixture(true);
    pci[0]=(struct pci_func){.vendor=0x1234,.device=0x1111,.class_code=3}; npci=1;
    video_rom=true; ivt(0x10,0xF000,0x700); ram[0xF0700]=0xCF;
    video_current_mode=0x118;
    video_inventory();
    vesa_ddx_trace_reset();
}
/* fx-panelbios: the production broker (ddx_int10 guard, panel_s3 through
 * video_call, biosvm_video_panel_sync) against the T23-like BIOS above. */
static void panel_fixture(int lcd_on,uint8_t sr31)
{
    video_fixture();
    panel_model=true;memset(panel_sr,0,sizeof(panel_sr));memset(panel_cr,0,sizeof(panel_cr));
    panel_cr[0x38]=0x12;panel_cr[0x39]=0x34;panel_sr[8]=0x56;panel_cr[0x6b]=2;panel_sr[0x31]=sr31;
    panel_si=7;panel_ci=9;panel_lcd_on=lcd_on;panel_devices=lcd_on ? 2 : 0;panel_refuse=0;
    panel_records=0;panel_phase[0]=0;g_boot.panel_source=CBI_PANEL_SAVAGE;
}
static void test_video_panel(void)
{
    uint8_t m[256];
    /* Boot 77: the BIOS has the panel off; a desktop mode set darkens the
     * lit panel, the guard tells the BIOS (get 00, set 02, get 02). */
    panel_fixture(0,0x1c);
    CHECK(!biosvm_video_switch(0x111,m) && (panel_sr[0x31]&0x10) && panel_lcd_on && panel_devices==2);
    CHECK(video_calls_of(0x4F14)==3 && panel_records==1 && !strcmp(panel_phase,"firmware-vbe"));
    CHECK(panel_fix.method==CIUKI_PANEL_METHOD_BIOS && panel_fix.power.action==CIUKI_PANEL_ENABLED &&
          panel_fix.devices_old==0 && panel_fix.devices_new==2);
    CHECK(panel_cr[0x38]==0x12 && panel_cr[0x39]==0x34 && panel_sr[8]==0x56); /* locks given back (indexes: edid_test) */
    CHECK(!video_active && !video_claimed && !video_lease_count);
    /* The BIOS now keeps it: the next mode set needs nothing. */
    unsigned calls=video_calls_of(0x4F14);
    CHECK(!biosvm_video_switch(0x112,m) && (panel_sr[0x31]&0x10) && video_calls_of(0x4F14)==calls && panel_records==1);
    /* The BIOS refuses the set: SR31 register fallback, recorded. */
    panel_fixture(0,0x1c);panel_refuse=0x0003;
    CHECK(!biosvm_video_switch(0x111,m) && (panel_sr[0x31]&0x10) && !panel_lcd_on);
    CHECK(panel_records==1 && panel_fix.method==CIUKI_PANEL_METHOD_REGISTER && panel_fix.bios_ax==0x014F);
    /* Dark before the mode set (DPMS off): nothing called, left dark. */
    panel_fixture(0,0x0c);
    CHECK(!biosvm_video_switch(0x111,m) && !(panel_sr[0x31]&0x10) && !video_calls_of(0x4F14) && !panel_records);
    /* A DOS full screen and its return through the same transport. */
    panel_fixture(0,0x1c);uint8_t info[256];
    CHECK(!biosvm_video_fullscreen_begin(0x112,info) && (panel_sr[0x31]&0x10) && !strcmp(panel_phase,"dos-fullscreen"));
    panel_lcd_on=0; /* the BIOS lost it again */
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && (panel_sr[0x31]&0x10) && !strcmp(panel_phase,"dos-return"));
    /* The boot's BIOS synchronization: lit by register, the BIOS told. */
    panel_fixture(0,0x1c);struct ciuki_panel_fix fix;
    CHECK(!biosvm_video_panel_sync(true,&fix) && fix.method==CIUKI_PANEL_METHOD_BIOS && fix.power.action==CIUKI_PANEL_ON);
    CHECK(fix.devices_old==0 && fix.devices_new==2 && panel_lcd_on && video_calls_of(0x4F14)==3);
    CHECK(!video_active && !video_claimed && !video_lease_count);
    CHECK(!biosvm_video_switch(0x111,m) && (panel_sr[0x31]&0x10) && video_calls_of(0x4F14)==3); /* kept since */
    /* Refused: the register light stands, the error is returned in the record. */
    panel_fixture(0,0x1c);panel_refuse=0x0103;
    CHECK(!biosvm_video_panel_sync(true,&fix) && fix.method==CIUKI_PANEL_METHOD_REGISTER && fix.bios_error==-5 && (panel_sr[0x31]&0x10));
    /* No Savage panel: the broker never asks. */
    panel_fixture(0,0x1c);g_boot.panel_source=0;
    CHECK(biosvm_video_panel_sync(true,&fix)==-EOPNOTSUPP && !video_calls_of(0x4F14));
    CHECK(!biosvm_video_switch(0x111,m) && !video_calls_of(0x4F14) && !panel_records);
    panel_model=false;g_boot.panel_source=0;
    puts("PASS fx-panelbios real BIOS VM: a mode set that darkens a lit Savage panel is answered by 4F14h 0103h/0003h (desktop, DOS full screen and return), SR31 on refusal, dark panels and other adapters untouched; boot sync tells the BIOS");
}
/* fx-panelbios round 2 (Codex design review findings 1, 2 and 4) on the
 * production broker. A Savage driver lease for the borrowed DDX path:
 * mono/colour VGA ports, the legacy aperture and a register aperture. */
static void panel_xddx_lease(struct xddx_bios_lease *l)
{
    *l=(struct xddx_bios_lease){0};
    const enum res_type type[XDDX_BIOS_LEASES]={RES_PORT,RES_PORT,RES_MMIO,RES_MMIO};
    const uint32_t first[XDDX_BIOS_LEASES]={CIUKI_VGA_MONO_FIRST,CIUKI_VGA_COLOR_FIRST,0xA0000,0xE1000000};
    const uint32_t end[XDDX_BIOS_LEASES]={CIUKI_VGA_MONO_END,CIUKI_VGA_COLOR_END,0xC0000,0xE1080000};
    for (unsigned i=0;i<XDDX_BIOS_LEASES;i++) {
        int h=registry_claim(type[i],first[i],end[i],"savage-test",false);
        CHECK(h>=0);
        gen_t gen=registry_get(h)->generation;
        CHECK(!registry_activate(h,gen));
        l->handles[i]=h; l->generations[i]=gen;
    }
    l->deadline_ms=deadline_after_ms(3000);
}
static void test_video_panel_round2(void)
{
    uint8_t m[256],info[256];
    struct ciuki_panel_fix fix;
    /* Finding 1: the boot sync told the BIOS (LCD in its set), then the
     * screen blanking/DPMS cleared SR31 alone. The BIOS mode set lights it
     * from its own state; the guard switches it off again by register. */
    panel_fixture(1,0x0c);
    CHECK(!biosvm_video_switch(0x111,m) && !(panel_sr[0x31]&0x10) && !video_calls_of(0x4F14));
    CHECK(panel_records==1 && !strcmp(panel_phase,"firmware-vbe") && panel_fix.power.action==CIUKI_PANEL_DISABLED &&
          panel_fix.method==CIUKI_PANEL_METHOD_REGISTER && panel_fix.power.sr31==0x1c && panel_fix.power.sr31_after==0x0c);
    CHECK(!biosvm_video_switch(0x112,m) && !(panel_sr[0x31]&0x10) && panel_records>=2 && panel_fix.power.action==CIUKI_PANEL_DISABLED);
    /* A DOS full screen is an "on" path: the client's own validated mode
     * set (fullscreen_set_mode, outside ddx_int10) lights the panel from
     * the BIOS state, as dosvm_fullscreen.c's fx-dosblack rule (panel_guard)
     * switches it on after every guest mode set; the return keeps it lit. */
    CHECK(!biosvm_video_fullscreen_begin(0x112,info) && (panel_sr[0x31]&0x10));
    unsigned records=panel_records;
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && (panel_sr[0x31]&0x10) && panel_records==records);
    CHECK(!video_active && !video_claimed && !video_lease_count && !family_disabled(BIOS_VIDEO));
    /* A lit panel stays lit with the BIOS told: no call, no record. */
    panel_fixture(1,0x1c);
    CHECK(!biosvm_video_switch(0x111,m) && (panel_sr[0x31]&0x10) && !video_calls_of(0x4F14) && !panel_records);
    /* Finding 4 on the broker: the read-back is recorded apart. */
    panel_fixture(0,0x1c);
    CHECK(!biosvm_video_switch(0x111,m) && (panel_sr[0x31]&0x10) && panel_fix.method==CIUKI_PANEL_METHOD_BIOS);
    CHECK(panel_fix.bios_ax==0x004F && !panel_fix.bios_error && panel_fix.readback_ax==0x004F && !panel_fix.readback_error &&
          panel_fix.devices_new==2 && !panel_fix.transport_error);
    /* Finding 2: the repair's 4F14h does not complete (the firmware runs
     * past its deadline). The register relights the panel, and the mode
     * set's transaction fails as for a timed-out 4F02h: one recovery
     * armed, leases kept, the next complete transaction proves it. */
    panel_fixture(0,0x1c);video_fault_ax=0x4F14;
    CHECK(biosvm_video_switch(0x111,m)==-V86_EIO && (panel_sr[0x31]&0x10) && video_calls_of(0x4F14)==1);
    CHECK(video_recovering && video_claimed && !family_disabled(BIOS_VIDEO));
    CHECK(panel_records==1 && panel_fix.method==CIUKI_PANEL_METHOD_REGISTER && panel_fix.transport_error<0 &&
          panel_fix.bios_error==panel_fix.transport_error);
    execution_fault=0;video_fault_ax=0;
    CHECK(!biosvm_video_switch(0x112,m) && !video_recovering && !video_claimed && (panel_sr[0x31]&0x10));
    /* A BIOS status refusal stays an ordinary, successful mode set. */
    panel_fixture(0,0x1c);panel_refuse=0x0003;
    CHECK(!biosvm_video_switch(0x111,m) && (panel_sr[0x31]&0x10) && !video_recovering && !video_claimed);
    CHECK(panel_fix.method==CIUKI_PANEL_METHOD_REGISTER && panel_fix.bios_error==-5 && !panel_fix.transport_error);
    /* The boot synchronization returns the transport failure (the caller
     * records no success); the register light stands. */
    panel_fixture(0,0x1c);video_fault_ax=0x4F14;
    CHECK(biosvm_video_panel_sync(true,&fix)<0 && fix.transport_error<0 && fix.method==CIUKI_PANEL_METHOD_REGISTER);
    CHECK((panel_sr[0x31]&0x10) && video_recovering && !video_active);
    execution_fault=0;video_fault_ax=0;
    CHECK(!biosvm_video_switch(0x111,m) && !video_recovering && !video_claimed && (panel_sr[0x31]&0x10));
    panel_fixture(0,0x1c);panel_refuse=0x0103;
    CHECK(!biosvm_video_panel_sync(true,&fix) && !fix.transport_error && fix.bios_error==-5 && !video_recovering);
    /* The Savage DDX's borrowed calls (biosvm_xddx_call): Quake III's
     * ScreenInit 4F02h darkens the lit panel; the BIOS relights it. */
    struct xddx_bios_lease lease;struct xddx_services sv;
    panel_fixture(0,0x1c);CHECK(!biosvm_video_prepare());panel_xddx_lease(&lease);biosvm_xddx_services(&lease,&sv);
    struct xddx_regs x={.ax=0x4F02,.bx=0x4111,.num=0x10};
    CHECK(!sv.int10(sv.ctx,&x) && (x.ax&0xFFFF)==0x004F && (panel_sr[0x31]&0x10) && !strcmp(panel_phase,"savage-ddx"));
    CHECK(panel_fix.method==CIUKI_PANEL_METHOD_BIOS && !family_disabled(BIOS_VIDEO));
    for (unsigned i=0;i<XDDX_BIOS_LEASES;i++) CHECK(registry_get(lease.handles[i])->state==RS_ACTIVE);
    /* ... and when the repair's 4F14h does not complete, the borrowed call
     * fails and takes its executed-error quarantine (family and leases). */
    panel_fixture(0,0x1c);CHECK(!biosvm_video_prepare());panel_xddx_lease(&lease);biosvm_xddx_services(&lease,&sv);video_fault_ax=0x4F14;
    x=(struct xddx_regs){.ax=0x4F02,.bx=0x4111,.num=0x10};
    CHECK(sv.int10(sv.ctx,&x)<0 && (panel_sr[0x31]&0x10) && panel_fix.transport_error<0);
    CHECK(family_quarantined[BIOS_VIDEO] && logged("family=video reason=ddx_firmware_failed"));
    for (unsigned i=0;i<XDDX_BIOS_LEASES;i++) CHECK(registry_get(lease.handles[i])->state==RS_QUARANTINED);
    execution_fault=0;video_fault_ax=0;
    /* A refusal through the borrowed path: register fallback, no quarantine. */
    panel_fixture(0,0x1c);CHECK(!biosvm_video_prepare());panel_xddx_lease(&lease);biosvm_xddx_services(&lease,&sv);panel_refuse=0x0003;
    x=(struct xddx_regs){.ax=0x4F02,.bx=0x4111,.num=0x10};
    CHECK(!sv.int10(sv.ctx,&x) && (panel_sr[0x31]&0x10) && panel_fix.method==CIUKI_PANEL_METHOD_REGISTER && !family_disabled(BIOS_VIDEO));
    /* Keeping a dark panel dark must not keep a failure's leftover: a
     * desktop 4F02h that darkens the lit panel and then runs past its
     * deadline gives the panel back by register before the error returns
     * (no firmware call after the failed one); the recovery keeps it lit. */
    panel_fixture(0,0x1c);video_fault_ax=0x4F02;
    CHECK(biosvm_video_switch(0x111,m)==-V86_EIO && video_recovering && (panel_sr[0x31]&0x10) && !video_calls_of(0x4F14));
    CHECK(panel_records==1 && panel_fix.method==CIUKI_PANEL_METHOD_REGISTER && panel_fix.power.action==CIUKI_PANEL_ENABLED);
    execution_fault=0;video_fault_ax=0;
    CHECK(!biosvm_video_switch(0x112,m) && !video_recovering && !video_claimed && (panel_sr[0x31]&0x10));
    /* The resume's desktop restore (VESAEnterVT, phase power): a panel the
     * resume left dark is the hardware's state, not an OS choice; the BIOS
     * restore's light stands (no record). */
    panel_fixture(1,0x1c);
    CHECK(!biosvm_video_power_state(false) && (panel_sr[0x31]&0x10));
    panel_sr[0x31]=0x0c;unsigned resume_records=panel_records;
    CHECK(!biosvm_video_power_state(true) && (panel_sr[0x31]&0x10) && panel_records==resume_records);
    /* ... and a lit panel the restore darkens is relit as after any mode set. */
    panel_fixture(0,0x1c);
    CHECK(!biosvm_video_power_state(false) && (panel_sr[0x31]&0x10));
    panel_lcd_on=0; /* the resume lost the BIOS's panel state */
    CHECK(!biosvm_video_power_state(true) && (panel_sr[0x31]&0x10) && !strcmp(panel_phase,"power") &&
          panel_fix.method==CIUKI_PANEL_METHOD_BIOS);
    panel_model=false;g_boot.panel_source=0;
    puts("PASS fx-panelbios round 2 real BIOS VM: a dark panel stays dark across desktop mode sets after the BIOS was told (a DOS full screen still lights it, fx-dosblack); a 4F14h repair that does not complete fails the transaction (desktop recovery armed, boot sync error, borrowed Savage call quarantined) while a BIOS refusal stays non-fatal; a failed mode set gives the panel back by register; the resume restore keeps round-1 behaviour; read-back recorded apart");
}
/* fx-duke3dperf round 2: Duke Nukem 3D's DOS full-screen entries and
 * returns of T23 boot 93 on the production broker and VESA driver, with
 * the T23's firmware time per call (t23_call_ms) and its panel behaviour
 * (panel_bios_darkens). Boot 93: first entry (s1, mode 13h) vm-park to
 * fullscreen=1 2604 ms, VM parked 2637 ms; later entry (s2, mode 3)
 * 1495 ms, parked 1544 ms; return (s2) firmware-restore to desktop-restored
 * 1095 ms. Before this round the model gives 2.5 s, 1.3 s and 0.9 s of
 * firmware time for the same calls (CIUKI_V86_T23_REPORT=1 prints them). */
static void test_fullscreen_t23_timing(void)
{
    uint8_t info[256];
    struct ciuki_panel_fix fix;
    bool report=getenv("CIUKI_V86_T23_REPORT")!=0;
    /* Boot: the loader's mode 118h lit by register (boot 93 line 343); the
     * boot sync asks the BIOS once: 004Fh, SR31 dark, the register again
     * (line 626). From then on the panel route is the register. */
    panel_fixture(1,0x1c); panel_bios_darkens=true; t23_timing=true;
    CHECK(!biosvm_video_panel_sync(true,&fix) && fix.method==CIUKI_PANEL_METHOD_REGISTER && fix.bios_ax==0x004F &&
          fix.bios_error==-5 && (panel_sr[0x31]&0x10));
    CHECK(panel_bios_dark && logged("[display] panel_route bios=dark phase=boot-bios"));
    unsigned s3=video_calls_of(0x4F14), sets=video_calls_of(0x4F02);
    /* First entry of the boot (s1): the driver's first screen takes the
     * desktop snapshot (ScreenInit: one save pair, one 4F02h of 118h); no
     * VESALeaveVT restore, no second 118h, the panel by register. */
    uint64_t t0=g_ticks;
    CHECK(!biosvm_video_fullscreen_begin(0x13,info) && fullscreen_video && video_current_mode==0x13);
    uint64_t first=g_ticks-t0;
    panel_sr[0x31]|=0x10; /* dosvm_fullscreen.c panel_guard (fx-dosblack) after the client's mode set */
    CHECK(video_state.saves==2 && !video_state.restores && video_calls_of(0x4F02)==sets+1 && video_calls_of(0x4F14)==s3);
    CHECK(logged("fullscreen_begin mode=13 screen=init") && logged("desktop_sets=1 panel_calls=0 client_sets=1 panel_bios=dark result=0"));
    CHECK(panel_records>=1 && panel_fix.method==CIUKI_PANEL_METHOD_REGISTER && panel_fix.bios_error==-95 &&
          !strcmp(panel_phase,"dos-fullscreen"));
    CHECK(first<=1300);
    /* Its return: EnterVT sets 118h, the register relights the panel. */
    unsigned records=panel_records; t0=g_ticks;
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    uint64_t back=g_ticks-t0;
    CHECK(video_current_mode==0x118 && (panel_sr[0x31]&0x10));
    CHECK(video_calls_of(0x4F02)==sets+2 && video_calls_of(0x4F14)==s3 && panel_records==records+1 &&
          !strcmp(panel_phase,"dos-return") && panel_fix.bios_error==-95);
    CHECK(logged("fullscreen_end mode=118") && logged("desktop_sets=1 panel_calls=0 panel_bios=dark result=0"));
    CHECK(back<=500);
    /* A later entry (s2, mode 3): the driver's screen leaves without a
     * firmware call; the client's mode set is the entry's only one. */
    unsigned calls=video_call_count; t0=g_ticks;
    CHECK(!biosvm_video_fullscreen_begin(3,NULL) && video_current_mode==3);
    uint64_t later=g_ticks-t0;
    panel_sr[0x31]|=0x10; /* fx-dosblack, as above */
    CHECK(video_call_count==calls+2 && video_calls[calls]==0x0003 && video_calls[calls+1]==0x0F00);
    CHECK(video_state.saves==2 && !video_state.restores && logged("fullscreen_begin mode=3 screen=kept"));
    CHECK(logged("bios_calls=2 desktop_sets=0 panel_calls=0 client_sets=1 panel_bios=dark result=0"));
    CHECK(later<=460);
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && video_current_mode==0x118 && (panel_sr[0x31]&0x10));
    if (report) printf("t23 model ms: first entry %llu, return %llu, later entry %llu\n",
                       (unsigned long long)first,(unsigned long long)back,(unsigned long long)later);
    /* Suspend still leaves through VESALeaveVT (the ScreenInit snapshot,
     * restored from the driver's copy) and a resume asks the BIOS again. */
    CHECK(!biosvm_video_power_state(false) && video_state.restores==1 && !video_state.restore_result && panel_bios_dark);
    CHECK(video_calls_of(0x4F14)==s3);
    CHECK(!biosvm_video_power_state(true) && video_current_mode==0x118 && (panel_sr[0x31]&0x10));
    CHECK(video_calls_of(0x4F14)==s3+3 && panel_bios_dark && logged("[display] panel_route bios=dark phase=power"));
    /* A BIOS that lights the panel keeps being asked (fx-panelbios round 1). */
    panel_fixture(0,0x1c); t23_timing=true;
    CHECK(!biosvm_video_fullscreen_begin(0x13,info) && !panel_bios_dark && panel_fix.method==CIUKI_PANEL_METHOD_BIOS);
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && !panel_bios_dark);
    panel_model=false; g_boot.panel_source=0; t23_timing=panel_bios_darkens=false;
    puts("PASS fx-duke3dperf round 2 real BIOS VM on the T23 firmware model: a DOS full screen leaves the VESA screen without its LeaveVT restore (no 4F04h DL=02h, no second 4F02h of the desktop mode; the first entry of a boot still takes the ScreenInit snapshot), the panel route is probed once per boot and resume (004Fh with SR31 dark: register at once), entry/return summary records");
}
static void test_video_vmvbe(void)
{
    for (unsigned failure=0;failure<7;failure++) {
        video_fixture();video_vbe_version=0x200;g_boot.display.vbe_version=0x200;
        g_boot.vbe_ctrl[20]=3;
        strcpy(g_boot.display.oem,"VirtualBox VESA BIOS");
        video_readback=0x118; /* VBox 7.2's exact 4F03h omission */
        if (failure==1) strcpy(g_boot.display.oem,"Other VESA BIOS");
        if (failure==2) strcat(g_boot.display.oem,"!");
        if (failure==3) g_boot.vbe_ctrl[20]=4;
        if (failure==4) g_boot.display.vbe_version=0x300;
        if (failure==5) video_readback=0x111;
        if (failure==6) video_readback=0x4118; /* conforming echo also works */
        uint8_t info[256];int e=biosvm_video_switch(0x118,info);
        CHECK((e==0)==(failure==0 || failure==6));
        if (!e) CHECK((info[0]&0x91)==0x91 && info[25]==32);
        CHECK(!video_active && !video_claimed);
    }
    puts("PASS fx-vmvbe kernel VESA readback: exact VirtualBox VBE 2/revision-3 OEM exception; other OEM, suffix, revision, version and mode mismatch refused, conforming D14 accepted");
}
static void test_video_indexed(void)
{
    for (unsigned dac8=0;dac8<2;dac8++) for (unsigned failure=0;failure<2;failure++) {
        video_fixture();video_dac8=dac8!=0;
        /* Upstream VESALoadPalette ignores a refused 4F09h: the mode stays. */
        if (failure) { video_fail_ax=0x4f09; video_fail_sticky=true; }
        uint8_t info[256];int e=biosvm_video_switch(0x105,info);
        CHECK(!e && info[25]==8 && video_set_bx==0xC105);
        CHECK(video_calls_of(0x4f08)==dac8 && video_calls_of(0x4f09)==2); /* savedPal read, colormap load */
        CHECK(video_calls[video_call_count-1]==0x4f09 && ddx_ran(VESA_DDX_LOADPALETTE));
        const uint8_t *p=video_palette;
        unsigned full=dac8 ? 255 : 63;
        if (!failure) CHECK(p[3*4]==full && p[0x1c*4+1]==full && p[0xe0*4+2]==full && !p[255*4+3] && p[1*4]==(dac8 ? 85 : 21));
        CHECK(biosvm_video_dac_bits()==(dac8 ? 8u : 6u));
        CHECK(!video_active && !video_claimed);
    }
    puts("PASS fx-edid BIOS indexed mode through the VESA driver: 4F08 only with a switchable DAC, RGB332 colormap at 6 or 8 bits, refused palette load, lease cleanup");
}
/* fx-ddraw8: the palette of an 8-bpp present lease set by the video BIOS
 * (T23 upd12f, mode 101h 640x480x8): IDirectDrawPalette::SetEntries goes to
 * the DAC through VESALoadPalette, one 4F09h, scaled to the DAC precision;
 * refused before the screen is active and on a direct-colour screen. */
static void test_video_lease_palette(void)
{
    for (unsigned dac8=0;dac8<2;dac8++) {
        video_fixture();video_dac8=dac8!=0;
        uint8_t game[256*4];
        for (unsigned i=0;i<256;i++){game[i*4]=(uint8_t)i;game[i*4+1]=(uint8_t)(255-i);game[i*4+2]=(uint8_t)(i*7);game[i*4+3]=0;}
        unsigned before=video_calls_of(0x4f09);
        CHECK(biosvm_video_palette(0,256,game)==-EBUSY && video_calls_of(0x4f09)==before); /* no active screen */
        uint8_t info[256];
        CHECK(!biosvm_video_switch(0x101,info) && info[25]==8 && video_set_bx==0xC101);
        before=video_calls_of(0x4f09);
        CHECK(!biosvm_video_palette(0,256,game) && video_calls_of(0x4f09)==before+1);
        unsigned to=dac8 ? 255 : 63;
        for (unsigned i=0;i<256;i++)
            for (unsigned c=0;c<3;c++) CHECK(video_palette[i*4+c]==(game[i*4+c]*to+127)/255);
        CHECK(!biosvm_video_palette(16,2,game+64*4) && video_calls_of(0x4f09)==before+2);
        CHECK(video_palette[16*4]==(64*to+127)/255 && video_palette[17*4]==(65*to+127)/255 && video_palette[18*4]==(game[18*4]*to+127)/255);
        CHECK(biosvm_video_palette(255,2,game)==-EINVAL && biosvm_video_palette(0,0,game)==-EINVAL);
        CHECK(!video_active && !video_claimed && !firmware.io && !firmware.max_call_ms);
        CHECK(!biosvm_video_switch(0x112,info) && info[25]==32);
        before=video_calls_of(0x4f09);
        CHECK(biosvm_video_palette(0,256,game)==-ENODEV && video_calls_of(0x4f09)==before);
        CHECK(!video_active && !video_claimed);
    }
    puts("PASS fx-ddraw8 8-bpp lease palette through VESALoadPalette: one 4F09h per update at 6/8-bit DAC precision, refused without an active or with a direct-colour screen");
}
/* Exercise the production BIOS transaction, including the 4F0B result,
 * rather than only the EDID encoder or an imitation of its range checks. */
static void test_video_timing_limits(void)
{
    video_fixture();
    uint8_t *e=g_boot.edid;
    memset(e,0,128);for(unsigned i=1;i<7;i++)e[i]=255;
    e[8]=0x4c;e[9]=0x2d;e[18]=1;e[19]=3;
    uint8_t *d=e+54;
    putword(d,2,6480);d[3]=0x46;d[4]=0x41;d[6]=32;d[7]=0x30;
    d[8]=24;d[9]=136;d[10]=0x36;d[17]=0x18; /* 1350 x 800 totals, 60 Hz/48 kHz */
    uint8_t *range=e+72;range[3]=0xfd;range[5]=50;range[6]=75;range[7]=30;range[8]=48;range[9]=7;
    unsigned sum=0;for(unsigned i=0;i<127;i++)sum+=e[i];e[127]=(uint8_t)-sum;
    uint8_t crtc[59],info[256];uint32_t rate=60000;
    CHECK(vbe_timing_edid(e,1024,768,rate,crtc));
    video_normalized_clock=65000000;
    CHECK(biosvm_video_switch_timing(0x118,crtc,info,&rate)==-EOPNOTSUPP);
    /* The driver asked the BIOS for its clock (VBEGetPixelClock); the
     * monitor limits refuse it before any mode is set. */
    CHECK(video_calls_of(0x4F0B)==1 && !video_calls_of(0x4F02) && video_current_mode==0x118);
    CHECK(!video_active && !video_claimed && !firmware.io && !firmware.max_call_ms);
    CHECK(!vm_memory(0,0xA0000,1,false));
    uint8_t base[128];memcpy(base,e,128);
    const struct {uint32_t requested,normalized;uint8_t hmin,hmax,vmin,vmax,maxclock,cvt,offsets;bool allowed;} cases[]={
        {64800000,64800000,48,48,60,60,7,0,0,true},
        {64800000,64799999,48,49,50,75,7,0,0,false},
        {64800000,64800001,30,48,50,75,7,0,0,false},
        {64800000,64800001,30,49,50,60,7,0,0,false},
        {64800000,64799999,30,49,60,75,7,0,0,false},
        {69900000,70100000,30,70,50,75,7,0,0,false},
        {64800000,65100000,30,70,50,75,7,20,0,false}, /* CVT max 65 MHz */
        {64800000,65000000,30,70,50,75,7,20,0,true},
        {64800000,65000000,30,1,50,75,7,0,8,true}, /* EDID 1.4 hmax +255 */
        {64800000,66000000,30,70,50,75,9,0,0,false}, /* BIOS clock more than 1 % off the request */
    };
    for(unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        video_fixture();e=g_boot.edid;memcpy(e,base,128);
        d=e+54;range=e+72;
        putword(d,2,cases[i].requested/10000);e[19]=cases[i].cvt || cases[i].offsets ? 4 : 3;
        range[4]=cases[i].offsets;range[5]=cases[i].vmin;range[6]=cases[i].vmax;
        range[7]=cases[i].hmin;range[8]=cases[i].hmax;range[9]=cases[i].maxclock;
        range[10]=cases[i].cvt ? 4 : 0;range[12]=cases[i].cvt<<2;
        sum=0;for(unsigned j=0;j<127;j++)sum+=e[j];e[127]=(uint8_t)-sum;
        uint32_t request=(uint32_t)(((uint64_t)cases[i].requested*1000+540000)/1080000);
        CHECK(vbe_timing_edid(e,1024,768,request,crtc));rate=request;
        video_normalized_clock=cases[i].normalized;
        int result=biosvm_video_switch_timing(0x118,crtc,info,&rate);
        CHECK(result==(cases[i].allowed ? 0 : -EOPNOTSUPP));
        CHECK(video_calls_of(0x4F02)==(cases[i].allowed ? 1u : 0u) && video_calls_of(0x4F0B)==1);
        if(cases[i].allowed) {
            CHECK(vbe_timing_u32(video_crtc+13)==cases[i].normalized && video_set_bx==0xc918);
            CHECK(!memcmp(video_crtc,crtc,13)); /* totals, sync and polarity of the request */
            CHECK(rate==(uint32_t)(((uint64_t)cases[i].normalized*1000+540000)/1080000));
        } else CHECK(rate==request);
        CHECK(!video_active && !video_claimed && !firmware.io && !firmware.max_call_ms);
        CHECK(!vm_memory(0,0xA0000,1,false));
    }
    /* "Some cards do not like setting the clock": upstream retries without
     * the CRTC block, and the reported refresh is the firmware default. */
    video_fixture();e=g_boot.edid;memcpy(e,base,128);
    CHECK(vbe_timing_edid(e,1024,768,60000,crtc));rate=60000;
    video_fail_ax=0x4F02; /* the first set (with D11) fails once */
    CHECK(!biosvm_video_switch_timing(0x118,crtc,info,&rate) && rate==0 && video_set_bx==0xc118 && video_calls_of(0x4F02)==2);
    /* VBE 2.0 has no CRTC block: refused before the driver runs. */
    video_fixture();g_boot.display.vbe_version=0x200;rate=60000;
    CHECK(biosvm_video_switch_timing(0x118,crtc,info,&rate)==-EOPNOTSUPP && !video_call_count);
    video_normalized_clock=0;
    puts("PASS VBE timing through the VESA driver: BIOS clock in the CRTC block, H/V/clock bounds, one-Hz edges, CVT precision, EDID 1.4 offsets, 1 % rule; rejected before 4F02, retry without CRTC, leases/aperture released");
}
static void test_video_power_transactions(void)
{
    for(unsigned failure=0;failure<6;failure++) {
        video_fixture();
        if(failure==1)video_state_blocks=BIOSVM_VIDEO_STATE_MAX/64+1;
        if(failure==2){video_fail_ax=0x4f03;video_fail_sticky=true;}
        /* Suspend = VESALeaveVT on the initialized screen. */
        int saved=biosvm_video_power_state(false);
        CHECK(saved==(failure==2 ? -EOPNOTSUPP : 0));
        video_fail_ax=0;video_fail_sticky=false;
        if(!saved) {
            CHECK(ddx_ran(VESA_DDX_SCREENINIT) && ddx_ran(VESA_DDX_LEAVEVT) && power_video_left);
            if(failure==3){video_fail_ax=0x4f02;video_fail_sticky=true;}
            if(failure==4)video_readback=0x4111; /* wrong mode after the return */
            if(failure==5)video_fault_ax=0x4f02;
            vesa_ddx_trace_reset();
            /* Resume = VESAEnterVT. */
            int result=biosvm_video_power_state(true);
            CHECK(result==(failure>=3 ? -V86_EIO : 0));
            if(failure<3) CHECK(ddx_ran(VESA_DDX_ENTERVT) && video_current_mode==0x118 && video_set_bx==0xC118);
            video_fail_ax=0;video_fail_sticky=false;video_readback=0;
            if(failure==5) {
                CHECK(video_recovering && video_claimed);
                execution_fault=0;video_fault_ax=0;uint8_t info[256];
                CHECK(!biosvm_video_switch(0x118,info)); /* bounded display fallback */
            }
        } else CHECK(biosvm_video_power_state(true)==-EOPNOTSUPP); /* the display service reprograms the mode */
        CHECK(!power_video_left && !video_active && !video_claimed && !request_mutex.owner);
        CHECK(!firmware.io && !firmware.max_call_ms && !vm_memory(0,0xA0000,1,false));
    }
    puts("PASS video sleep transactions through the VESA driver: LeaveVT/EnterVT, unsaved state, unusable driver state, failed/wrong/timeout return and bounded recovery clean all mappings and leases");
}
/* fx-vesaddx: an adapter without a linear frame buffer. fbdev's window task
 * presents its RAM shadow through this transaction. */
static void test_window_sync(void)
{
    static uint8_t frame[800*600];
    uint8_t m[256];
    uint32_t written=1;
    for (unsigned i=0;i<sizeof(frame);i++) frame[i]=(uint8_t)(i*13+(i>>10));
    video_fixture();
    memset(video_vram,0,sizeof(video_vram));
    CHECK(biosvm_video_window_sync(frame,sizeof(frame),&written)==-EBUSY && !written && !video_call_count); /* no screen yet */
    CHECK(!biosvm_video_switch(0x103,m) && video_set_bx==0x8103 && !(m[0]&0x80) && m[25]==8); /* no D14 */
    video_call_count=0;
    /* After a mode set the adapter's memory is unknown: everything is written. */
    CHECK(!biosvm_video_window_sync(frame,sizeof(frame),&written) && written==sizeof(frame));
    memcpy(video_vram+video_bank*0x10000u,ram+0xA0000,0x10000);
    CHECK(!memcmp(video_vram,frame,sizeof(frame)) && video_calls_of(0x4F05)==8 && video_calls_of(0x4F05)==video_call_count && !video_bank);
    uint32_t aperture=0;unsigned calls=video_call_count;
    flags=0;
    CHECK(biosvm_video_window_panic(&aperture)==ram+0xA0000 && aperture==65536 && video_call_count==calls);
    flags=V86_IF;
    CHECK(!video_active && !video_claimed && !video_lease_count && !firmware.io && !vm_memory(0,0xA0000,1,false));
    /* An unchanged frame costs no BIOS call; a change costs its blocks. */
    video_call_count=0;
    CHECK(!biosvm_video_window_sync(frame,sizeof(frame),&written) && !written && !video_call_count);
    memset(frame+70000,0xA5,100);
    CHECK(!biosvm_video_window_sync(frame,sizeof(frame),&written) && written>=100 && written<=612 && video_call_count==2 && !video_bank);
    memcpy(video_vram+video_bank*0x10000u,ram+0xA0000,0x10000);
    CHECK(!memcmp(video_vram,frame,sizeof(frame)));
    CHECK(biosvm_video_window_sync(frame,sizeof(frame)-1,&written)==-V86_EIO && !video_claimed);
    fake_accel_live=true;
    CHECK(!biosvm_video_window_sync(frame,sizeof(frame),&written)); /* nothing to present: no firmware needed */
    frame[5]^=1;
    CHECK(biosvm_video_window_sync(frame,sizeof(frame),&written)==-EBUSY);
    fake_accel_live=false;
    CHECK(!biosvm_video_window_sync(frame,sizeof(frame),&written) && written==256);
    /* A VGA lease owns the adapter; the return rewrites the whole frame. */
    CHECK(!biosvm_video_fullscreen_begin(0x13,NULL));
    CHECK(biosvm_video_window_sync(frame,sizeof(frame),&written)==-EBUSY && !written);
    CHECK(!biosvm_video_fullscreen_end(0x103,m) && video_set_bx==0x8103 && !video_claimed);
    memset(video_vram,0,sizeof(video_vram)); memset(ram+0xA0000,0,0x10000);
    CHECK(!biosvm_video_window_sync(frame,sizeof(frame),&written) && written==sizeof(frame));
    memcpy(video_vram+video_bank*0x10000u,ram+0xA0000,0x10000);
    CHECK(!memcmp(video_vram,frame,sizeof(frame)));
    /* A returned BIOS refusal leaves the old bank selected. The server
     * latch prevents a bus write there, and the next round retries all. */
    memset(frame+70000,0x23,512);video_fail_ax=0x4F05;
    CHECK(biosvm_video_window_sync(frame,sizeof(frame),&written)==-V86_EIO);
    CHECK(!biosvm_video_window_sync(frame,sizeof(frame),&written) && written==sizeof(frame));
    memcpy(video_vram+video_bank*65536,ram+0xA0000,65536);
    CHECK(!memcmp(video_vram,frame,sizeof(frame)));
    /* A transport fault forgets the screen; the next rounds wait for a mode set. */
    memset(frame+70000,0x11,4096); execution_fault=2;
    CHECK(biosvm_video_window_sync(frame,sizeof(frame),&written)==-V86_EIO);
    execution_fault=0;
    struct vesa_ddx_status st; vesa_ddx_status(&st);
    CHECK(st.state==VESA_DDX_IDLE);
    puts("PASS biosvm windowed frame buffer: full write after a mode set, no call for an unchanged frame, changed blocks only, lease exclusion, forced rewrite after the return, fault containment");
}
static void test_windowed_fullscreen(void)
{
    uint8_t info[256],pixels[4096];uint32_t aperture;
    memset(pixels,0x6d,sizeof(pixels));video_fixture();
    CHECK(!biosvm_video_switch(0x103,info));
    CHECK(!biosvm_video_fullscreen_begin(0x103,info) && video_set_bx==0x0103 && fullscreen_video);
    CHECK(!biosvm_video_window_panic(&aperture));
    memset(video_vram,0xa5,sizeof(video_vram));memset(ram+0xA0000,0xa5,65536);
    CHECK(!biosvm_video_fullscreen_write(0,NULL,800*600));
    memcpy(video_vram+video_bank*65536,ram+0xA0000,65536);
    for (unsigned i=0;i<800*600;i++) CHECK(!video_vram[i]);
    CHECK(!biosvm_video_fullscreen_write(65536-128,pixels,sizeof(pixels)));
    memcpy(video_vram+video_bank*65536,ram+0xA0000,65536);
    CHECK(!memcmp(video_vram+65536-128,pixels,sizeof(pixels)));
    /* Offscreen VRAM; a guest bank change cannot alter the device bank. */
    CHECK(!biosvm_video_fullscreen_write(900000,pixels,sizeof(pixels)));
    struct biosvm_regs r={.eax=0x4F05,.ebx=0,.edx=9};
    CHECK(biosvm_video_fullscreen_vbe(&r,NULL,0)==-EINVAL); /* guest bank stays virtual */
    CHECK(!biosvm_video_fullscreen_write(0,pixels,sizeof(pixels)) && !video_bank);
    CHECK(!memcmp(ram+0xA0000,pixels,sizeof(pixels)));
    CHECK(biosvm_video_fullscreen_write(4u<<20,pixels,1)==-EINVAL);
    CHECK(!video_active && video_claimed && !firmware.io && !vm_memory(0,0xA0000,1,false));
    CHECK(!biosvm_video_fullscreen_set_mode(0x13,NULL));
    CHECK(biosvm_video_fullscreen_write(0,pixels,1)==-ENODEV);
    CHECK(!biosvm_video_fullscreen_set_mode(0x103,info) && video_set_bx==0x0103);
    CHECK(!biosvm_video_fullscreen_end(0x103,info) && !video_claimed && !fullscreen_video);
    CHECK(biosvm_video_window_panic(&aperture)==ram+0xA0000 && aperture==65536);
    CHECK(biosvm_video_fullscreen_write(0,pixels,1)==-V86_EIO);
    CHECK(!biosvm_video_fullscreen_begin(0x103,info));execution_fault=1;
    CHECK(biosvm_video_fullscreen_write(65536,pixels,sizeof(pixels))==-V86_EIO);
    CHECK(family_disabled(BIOS_VIDEO) && !biosvm_video_window_panic(&aperture) && !video_active);
    CHECK(biosvm_video_fullscreen_end(0x103,info)==-V86_EIO && !fullscreen_video);
    boot_fixture(false);
    puts("PASS biosvm banked DOS lease: D14 clear, VRAM clear/cross-bank/offscreen writes, guest bank changes, VGA chains, bounds, lease-only access, desktop panic aperture and transport quarantine");
}
static void test_dos_banked_granularity(void)
{
    video_fixture();uint8_t info[256],pixels[50000];
    CHECK(!biosvm_video_fullscreen_begin(0x13,NULL));
    /* The raw DOS mode can use writable window B at B000h, with a 16 KiB
     * position unit and a 64 KiB aperture. Desktop DDX admission is separate. */
    video_granularity=16384;video_window_number=1;video_window_start=0xB0000;
    CHECK(!biosvm_video_fullscreen_set_mode(0x130,info) && video_set_bx==0x130);
    for (unsigned i=0;i<sizeof(pixels);i++) pixels[i]=(uint8_t)(i*17);
    unsigned calls=video_calls_of(0x4F05);
    CHECK(!biosvm_video_fullscreen_write(65000,pixels,sizeof(pixels)));
    CHECK(video_calls_of(0x4F05)==calls+2 && video_bank==7);
    memcpy(video_vram+video_bank*video_granularity,ram+video_window_start,65536);
    CHECK(!memcmp(video_vram+65000,pixels,sizeof(pixels)));
    CHECK(!biosvm_video_fullscreen_write(115000,pixels,16) && video_calls_of(0x4F05)==calls+2);
    video_fail_ax=0x4F05;
    CHECK(biosvm_video_fullscreen_write(0,pixels,1)==-V86_EIO && !fullscreen_window.valid);
    CHECK(!biosvm_video_fullscreen_write(0,pixels,1) && fullscreen_window.valid && !video_bank);
    CHECK(biosvm_video_fullscreen_write(UINT32_MAX,pixels,2)==-EINVAL);
    /* Restore the model's desktop window before the DDX re-enters it. */
    video_granularity=65536;video_window_number=0;video_window_start=0xA0000;
    CHECK(!biosvm_video_fullscreen_end(0x118,info));
    puts("PASS DOS firmware bank writer: 16 KiB granularity/64 KiB window B at B000h, cross-window data, cached bank, refusal/retry and bounds");
}
static void test_video_timeout_recovery(void)
{
    uint8_t m[256];
    video_fixture();
    /* The failure record's port notes: values after the access, virtual
     * devices (61h) counted with their pending result, 8 distinct ports. */
    CHECK(!biosvm_video_prepare());
    video_active=true; video_port_count=video_port_dropped=0; physical[0x3da]=0x09;
    uint32_t v=0x0a; CHECK(!video_io(0,0x3d4,1,true,&v));
    v=0; CHECK(!video_io(0,0x3da,1,false,&v) && v==0x09); CHECK(!video_io(0,0x3da,1,false,&v));
    CHECK(video_io(0,0x61,1,false,&v)==-ENOSYS);
    CHECK(video_port_count==3 && video_ports[1].count==2 && video_ports[1].last==0x09 && !video_ports[1].result);
    CHECK(video_ports[2].port==0x61 && video_ports[2].result==-ENOSYS && video_ports[2].last==UINT32_MAX);
    for (uint16_t p=0x3c4;p<0x3cc;p++) { v=0; (void)video_io(0,p,1,true,&v); }
    CHECK(video_port_count==8 && video_port_dropped==3);
    video_active=false;
    /* The trial order: 4F02 times out, the restore to the previous mode
     * completes 4F02/4F01/4F03 with the mode read back. */
    video_fault_ax=0x4F02;
    CHECK(biosvm_video_switch(0x118,m)==-V86_EIO && video_recovering && video_claimed && !family_disabled(BIOS_VIDEO));
    CHECK(logged("step=fault_window cs=f000 ip=0700") && logged("step=fault_ports distinct="));
    CHECK(!video_active && !firmware.io && !vm_memory(0,0xA0000,1,false));
    unsigned before=enters, dpms=video_call_count;
    CHECK(biosvm_video_dpms(4)==-EBUSY && enters==before && video_call_count==dpms); /* the recovery comes first */
    CHECK(biosvm_video_fullscreen_begin(0x13,NULL)==-EBUSY && enters==before);
    execution_fault=0; video_fault_ax=0;
    CHECK(!biosvm_video_switch(0x112,m) && video_current_mode==0x112 && !video_recovering);
    CHECK(!video_claimed && !video_lease_count && logged("step=video_recovery state=recovered count=1 budget=2"));
    CHECK(!family_disabled(BIOS_VIDEO) && !biosvm_video_switch(0x118,m)); /* desktop mode sets work again */
    /* A second timeout recovers once more; the third is permanent. */
    video_fault_ax=0x4F01;
    CHECK(biosvm_video_switch(0x112,m)==-V86_EIO && video_recovering && video_recoveries==2);
    execution_fault=0; video_fault_ax=0;
    CHECK(!biosvm_video_switch(0x118,m) && !video_recovering && !video_claimed);
    video_fault_ax=0x4F02;
    CHECK(biosvm_video_switch(0x112,m)==-V86_EIO && family_quarantined[BIOS_VIDEO] && !video_recovering);
    CHECK(video_claimed && video_lease_count==4);
    for (unsigned i=0;i<video_lease_count;i++) CHECK(registry_get(video_leases[i].handle)->state==RS_QUARANTINED);
    execution_fault=0; video_fault_ax=0;
    /* A completed VBE error during a recovery is a failed proof too. */
    video_fixture(); video_fault_ax=0x4F03;
    CHECK(biosvm_video_switch(0x118,m)==-V86_EIO && video_recovering);
    execution_fault=0; video_fault_ax=0; video_fail_ax=0x4F02;
    CHECK(biosvm_video_switch(0x112,m)==-V86_EIO && family_quarantined[BIOS_VIDEO] && !video_recovering);
    CHECK(logged("step=video_recovery state=failed error=") && video_claimed);
    /* A fault (not a running timeout) never arms a recovery. */
    video_fixture(); execution_fault=1;
    CHECK(biosvm_video_switch(0x118,m)==-V86_EIO && family_quarantined[BIOS_VIDEO] && !video_recoveries);
    execution_fault=0;
    /* Full screen: a timeout entering the game's mode keeps the saved state;
     * leaving restores it, which is the proof. */
    video_fixture(); video_fault_ax=0x4F02;
    uint8_t info[256];
    CHECK(biosvm_video_fullscreen_begin(0x101,info)==-V86_EIO && fullscreen_video && video_recovering);
    execution_fault=0; video_fault_ax=0;
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && video_current_mode==0x118);
    CHECK(!video_recovering && !video_claimed && !fullscreen_video && !family_disabled(BIOS_VIDEO));
    CHECK(!biosvm_video_fullscreen_begin(0x13,NULL) && !biosvm_video_fullscreen_end(0x118,info));
    puts("PASS fx-q3vbe biosvm: running video timeout arms one recovery (leases kept, DPMS/full screen wait), restore proves it, budget 2/boot, failed proof/fault/VBE error stay quarantined");
}
/* fx-q3vbe: every firmware video entry refuses while an accelerator is live
 * (fbdev_firmware_ready), before claiming leases or entering firmware. */
static void test_video_accelerator_live(void)
{
    uint8_t m[256];
    video_fixture(); fake_accel_live=true;
    unsigned before=enters;
    CHECK(biosvm_video_switch(0x112,m)==-EBUSY && biosvm_video_dpms(4)==-EBUSY);
    CHECK(biosvm_video_fullscreen_begin(0x13,NULL)==-EBUSY && enters==before && !video_claimed && !video_lease_count);
    CHECK(logged("step=video_refused call=switch reason=accelerator_live") && !family_disabled(BIOS_VIDEO));
    fake_accel_live=false;
    CHECK(!biosvm_video_fullscreen_begin(0x13,NULL));
    uint8_t info[256]; fake_accel_live=true;
    CHECK(biosvm_video_fullscreen_end(0x118,info)==-EBUSY && fullscreen_video && video_claimed);
    fake_accel_live=false;
    CHECK(!biosvm_video_fullscreen_end(0x118,info) && !video_claimed);
    puts("PASS fx-q3vbe biosvm: firmware video refused while an accelerator is live, no lease or firmware entry");
}
static void test_fullscreen_fault_apm(void)
{
    /* Fail after the state save, while entering the game's physical mode,
     * or later during desktop restoration. Never reset registry quarantine. */
    const uint16_t faults[]={0x4F02,0x4F03,0x4F01,0x4F04};
    for (unsigned input=0;input<2;input++) for (unsigned n=0;n<ARRAY_SIZE(faults);n++) {
        boot_fixture(true);
        video_recoveries=VIDEO_RECOVERIES; /* fx-q3vbe: budget spent, the permanent path */
        g_boot.input_policy=input ? CBI_INPUT_FIRMWARE : CBI_INPUT_NATIVE;
        pci[0]=(struct pci_func){.vendor=0x1234,.device=0x1111,.class_code=3}; npci=1;
        video_rom=true; ivt(0x10,0xF000,0x700); ram[0xF0700]=0xCF;
        ivt(0x15,0xF000,0x400); ram[0xF0400]=0xCF;
        video_current_mode=0x118; video_inventory();
        uint8_t info[256]; struct biosvm_regs r;
        if (faults[n]==0x4F04) {
            CHECK(!biosvm_video_fullscreen_begin(0x101,info));
            unsigned before=enters;
            CHECK(biosvm_apm_probe(&r)==-EAGAIN && enters==before);   /* fx-rclick: live video, nothing ran */
            video_fault_ax=0x4F02; /* EnterVT programs the desktop, rather than restoring 4F04 */
            CHECK(biosvm_video_fullscreen_end(0x118,info)==-V86_EIO);
        } else {
            video_fault_ax=faults[n];
            CHECK(biosvm_video_fullscreen_begin(0x101,info)==-V86_EIO);
        }
        CHECK(family_quarantined[BIOS_VIDEO] && !family_disabled(BIOS_APM) && !quarantined);
        CHECK(!fullscreen_video && video_claimed && video_lease_count==4);
        CHECK(!video_active && !firmware.io && !firmware.max_call_ms && !continuation && !request_pending);
        CHECK(!vm_memory(0,0xA0000,1,false));
        unsigned before=enters;
        CHECK(biosvm_video_fullscreen_end(0x118,info)==-V86_EIO && enters==before);
        CHECK(!fullscreen_video);
        execution_fault=0; /* fake CPU fault injection ends; quarantine stays */
        CHECK(!biosvm_apm_probe(&r) && enters==before+1);
        CHECK(!family_disabled(BIOS_APM) && family_quarantined[BIOS_VIDEO]);
        CHECK(video_claimed && video_lease_count==4);
        for (unsigned i=0;i<video_lease_count;i++)
            CHECK(registry_get(video_leases[i].handle)->state==RS_QUARANTINED);
        before=enters;
        CHECK(biosvm_video_fullscreen_begin(0x101,info)==-V86_EIO && enters==before);
    }
    puts("PASS fx-biosvm review 2: fatal full-screen entry/restore, cleanup keeps quarantined leases, healthy APM admitted; live video still busy (EAGAIN)");
}
/* fx-18: the T23 APM BIOS installation check as executed in the trial of
 * e831e685 (f000:4ccf: IN AL,DX with DX=1004h), followed by the
 * software SMI (OUT B2h) and a POST/delay write (OUT 80h). Without the
 * window the read faults and quarantines the VM (the trial); with the T23
 * window it reads PM1_CNT once, writes APM_CNT once, absorbs port 80h. */
static void test_apm_t23_window(void)
{
    /* TEST AL,1 is omitted: the host decoder models only the trapping
     * instructions and simple moves; the read itself is what faulted. */
    static const uint8_t t23[] = {0xba,0x04,0x10, 0xec, 0xe6,0xb2, 0xe6,0x80,
                                  0xb8,0x02,0x01, 0xbb,0x4d,0x50, 0xb9,0x03,0x00, 0xcf};
    struct biosvm_regs r;
    boot_fixture(false); g_boot.flags = 0; apm_window_set = false;
    ivt(0x15, 0xf000, 0x400); memcpy(ram + 0xf0400, t23, sizeof(t23));
    CHECK(biosvm_apm_probe(&r) == -V86_EPERM && family_quarantined[BIOS_APM] && !quarantined && !hw_reads && !hw_writes);
    boot_fixture(false); g_boot.flags = 0;
    ivt(0x15, 0xf000, 0x400); memcpy(ram + 0xf0400, t23, sizeof(t23));
    const struct apm_pm_blocks fadt = {.pm1a_evt = 0x1000, .pm1a_cnt = 0x1004, .pm_tmr = 0x1008, .gpe0 = 0x1028,
        .gpe1 = 0x102c, .smi_cmd = 0xb2, .pm1_evt_len = 4, .pm1_cnt_len = 2, .pm_tmr_len = 4, .gpe0_len = 4, .gpe1_len = 4};
    struct apm_port_window w; apm_port_window_build(&w, &fadt, 0x1000, 128);
    CHECK(!biosvm_apm_set_window(&w));
    physical[0x1004] = 0; physical[0x80] = 0x5a; hw_reads = hw_writes = 0;
    struct biosvm_apm_io io0; biosvm_apm_io_snapshot(&io0);
    CHECK(!biosvm_apm_probe(&r) && !quarantined);
    CHECK(r.eax == 0x0102 && r.ebx == 0x504d && r.ecx == 3 && hw_reads == 1 && hw_writes == 1);
    CHECK(physical[0xb2] == 0x00 && physical[0x80] == 0x5a); /* AL from PM1_CNT; 80h absorbed */
    struct biosvm_apm_io io; biosvm_apm_io_snapshot(&io);
    /* fx-apm2: APM_CNT is written natively (TSS bitmap), not by the monitor:
     * only the PM1_CNT read and the 80h absorb pass through apm_io. */
    CHECK(io.allowed == io0.allowed + 1 && io.writes == io0.writes && io.absorbed == io0.absorbed + 1 && io.denied == io0.denied);
    /* The same window never reaches outside an APM call: a DOS/input call
     * reading 1004h is still the generic policy denial. */
    static const uint8_t sci[] = {0xba,0x04,0x10, 0xb0,0x01, 0xee, 0xcf}; /* OUT DX,AL with SCI_EN */
    memcpy(ram + 0xf0400, sci, sizeof(sci)); hw_writes = 0;
    CHECK(biosvm_apm_probe(&r) == -V86_EPERM && !hw_writes && family_quarantined[BIOS_APM] && !quarantined);
    boot_fixture(false); apm_window_set = false;
    puts("PASS APM T23 window: trial fault reproduced without it; PM1_CNT read, APM_CNT write, 80h absorbed; SCI_EN write denied");
}
/* fx-apm2: the T23 APM BIOS's Connect (5301h) in the trial log of
 * fx-powerdisp: IN 1004h (PM1_CNT), IN/OUT 1030h (SMI_EN write-back 23h),
 * OUT B2h (APM_CNT), then JP $ (7A FE at f000:677b, PF set) until the SMI
 * handler clears PF in the saved state of the context that executed the
 * OUT. The monitor emulated that OUT in ring 0, so the SMI saved the
 * kernel's registers and the BIOS spun to the 2 s deadline (error -110,
 * family quarantine). Fixed: APM_CNT runs natively during APM calls. */
static const uint8_t t23_connect[] = {
    0xba,0x04,0x10, 0xec,                 /* MOV DX,1004h; IN AL,DX     */
    0xba,0x30,0x10, 0xec, 0xb0,0x23, 0xee, /* IN AL,DX (1030h); MOV AL,23h; OUT DX,AL */
    0xb0,0x81, 0x0c,0x00,                 /* MOV AL,81h; OR AL,0 -> PF=1 */
    0xe6,0xb2,                            /* OUT B2h,AL (software SMI)  */
    0x7a,0xfe,                            /* JP $ (until the SMI clears PF) */
    0xcf};
static void t23_connect_fixture(const uint8_t *code, unsigned n)
{
    boot_fixture(false); g_boot.flags = 0;
    ivt(0x15, 0xf000, 0x400); memcpy(ram + 0xf0400, code, n);
    const struct apm_pm_blocks fadt = {.pm1a_evt = 0x1000, .pm1a_cnt = 0x1004, .pm_tmr = 0x1008, .gpe0 = 0x1028,
        .gpe1 = 0x102c, .smi_cmd = 0xb2, .pm1_evt_len = 4, .pm1_cnt_len = 2, .pm_tmr_len = 4, .gpe0_len = 4, .gpe1_len = 4};
    struct apm_port_window w; apm_port_window_build(&w, &fadt, 0x1000, 128);
    apm_port_window_smi_en(&w, 0x1000, 0x4023);
    CHECK(!biosvm_apm_set_window(&w));
    physical[0x1004] = 0; physical[0x1030] = 0x23; physical[0xb2] = physical[0xb3] = 0;
    smi_model = true; smi_guest = smi_monitor = apm_native_io = 0; hw_writes = 0;
}
static void test_apm_t23_smi_context(void)
{
    struct biosvm_regs r = {.interrupt = 0x15, .eax = 0x5301};
    struct biosvm_failure x;
    /* The window's native set: APM_CNT alone (APM_STS B3h stays trapped). */
    t23_connect_fixture(t23_connect, sizeof(t23_connect));
    CHECK(apm_native_count == 1 && apm_native[0] == 0xb2);
    CHECK(apm_port_smi_command(&apm_window, 0xb2) && !apm_port_smi_command(&apm_window, 0xb3) &&
          !apm_port_smi_command(&apm_window, 0x1004));
    /* Connect completes: the SMI saw the BIOS's own registers. */
    CHECK(!biosvm_apm_call(&r, 2000) && !quarantined && !family_quarantined[BIOS_APM]);
    CHECK(smi_guest == 1 && !smi_monitor && apm_native_io == 1 && physical[0xb2] == 0x81);
    CHECK(!(r.flags & 1) && !((r.eax >> 8) & 0xff));
    CHECK(physical[0x1030] == 0x23); /* SMI_EN write-back still through the bounded rule */
    biosvm_last_failure(&x); CHECK(!x.error);
    /* No grant outside APM calls: the entry assertion in v86_enter checks
     * every bit; an input call afterwards sees B2h trapped again. */
    CHECK(!apm_call_running && !apm_direct_running);
    /* A word write to APM_CNT still traps (B3h is not granted) and the
     * width rule refuses it; no SMI from either context. */
    static const uint8_t word[] = {0xba,0xb2,0x00, 0xb8,0x81,0x00, 0xef, 0xcf};
    t23_connect_fixture(word, sizeof(word));
    r = (struct biosvm_regs){.interrupt = 0x15, .eax = 0x5301};
    CHECK(biosvm_apm_call(&r, 2000) == -V86_EPERM && family_quarantined[BIOS_APM] && !smi_guest && !smi_monitor);
    biosvm_last_failure(&x); CHECK(!strcmp(x.reason, "port_denied") && x.port == 0xb2 && x.width == 2 && x.write);
    /* APM_STS (B3h) is a data register: trapped and emulated, no SMI. */
    static const uint8_t sts[] = {0xb0,0x5a, 0xe6,0xb3, 0xe4,0xb3, 0xcf};
    t23_connect_fixture(sts, sizeof(sts));
    r = (struct biosvm_regs){.interrupt = 0x15, .eax = 0x5301};
    CHECK(!biosvm_apm_call(&r, 2000) && physical[0xb3] == 0x5a && (r.eax & 0xff) == 0x5a && !smi_guest && !smi_monitor);
    /* The pre-fx-apm2 execution model (no native grant): the trapped
     * APM_CNT write is refused instead of raising the SMI in the monitor's
     * context, so the call fails at once with an exact record rather than
     * spinning on JP $ for 2 s with the handler's result in the kernel. */
    t23_connect_fixture(t23_connect, sizeof(t23_connect));
    apm_native_count = 0;
    r = (struct biosvm_regs){.interrupt = 0x15, .eax = 0x5301};
    CHECK(biosvm_apm_call(&r, 2000) == -V86_EPERM && family_quarantined[BIOS_APM] && !smi_guest && !smi_monitor);
    biosvm_last_failure(&x); CHECK(!strcmp(x.reason, "port_denied") && x.port == 0xb2 && x.width == 1 && x.write);
    /* A BIOS that waits for an SMI that never comes still ends at the
     * deadline with the loop's bytes on record (the safety net). */
    t23_connect_fixture(t23_connect, sizeof(t23_connect));
    smi_command = 0x82; /* handler ignores the request: PF stays set */
    r = (struct biosvm_regs){.interrupt = 0x15, .eax = 0x5301};
    CHECK(biosvm_apm_call(&r, 2000) == -V86_ETIMEDOUT && family_quarantined[BIOS_APM] && !smi_guest && !smi_monitor);
    biosvm_last_failure(&x); CHECK(!strcmp(x.reason, "timeout") && x.cs == 0xf000 && x.ip == 0x400 + 17);
    smi_command = 0x81; smi_model = false;
    /* Native set rules: FADT SMI_CMD elsewhere is granted too; a neighbour
     * of a granted byte never is (a word access must keep trapping). */
    struct apm_port_window w; uint16_t n[APM_NATIVE_PORTS];
    const struct apm_pm_blocks other = {.smi_cmd = 0xb0}, next = {.smi_cmd = 0xb1};
    apm_port_window_build(&w, &other, 0, 0);
    CHECK(apm_port_window_native(&w, n, APM_NATIVE_PORTS) == 2 && n[0] == 0xb2 && n[1] == 0xb0);
    apm_port_window_build(&w, &next, 0, 0);
    CHECK(apm_port_window_native(&w, n, APM_NATIVE_PORTS) == 1 && n[0] == 0xb2);
    CHECK(apm_port_window_native(0, n, 2) == 0 && apm_port_window_native(&w, 0, 2) == 0);
    boot_fixture(false); apm_window_set = false;
    puts("PASS fx-apm2 T23 Connect: APM_CNT native, SMI result in the BIOS context; word write and monitor-context SMI refused; B3h emulated; JP $ timeout recorded");
}
/* fx-25: the T23 APM BIOS (trial of f441c5bd) completes 5300h and returns
 * by a far return, not IRET: the registers were AX=0102h BX=504Dh CX=0003h
 * with CF clear, then the sentinel's HLT (1000:0001) waited for the
 * deadline (error -110) and the VM was quarantined. */
static void t23_handler(const uint8_t *tail, unsigned n)
{
    static const uint8_t head[] = {0xba,0x04,0x10, 0xec, 0xb8,0x02,0x01, 0xbb,0x4d,0x50, 0xb9,0x03,0x00};
    boot_fixture(false); g_boot.flags = 0;
    ivt(0x15, 0xf000, 0x400); memcpy(ram + 0xf0400, head, sizeof(head)); memcpy(ram + 0xf0400 + sizeof(head), tail, n);
    const struct apm_pm_blocks fadt = {.pm1a_cnt = 0x1004, .pm1_cnt_len = 2, .smi_cmd = 0xb2};
    struct apm_port_window w; apm_port_window_build(&w, &fadt, 0x1000, 128);
    CHECK(!biosvm_apm_set_window(&w));
}
static void test_apm_t23_retf(void)
{
    struct biosvm_regs r; struct biosvm_failure x;
    static const uint8_t retf2[] = {0xf8, 0xca,0x02,0x00};   /* CLC; RETF 2 */
    t23_handler(retf2, sizeof(retf2)); unsigned far = firmware.far_returns;
    CHECK(!biosvm_apm_probe(&r) && !quarantined && firmware.far_returns == far + 1);
    CHECK(r.eax == 0x0102 && r.ebx == 0x504d && r.ecx == 3 && !(r.flags & 1));
    biosvm_last_failure(&x); CHECK(!x.error);
    static const uint8_t retf[] = {0xf9, 0xcb};               /* STC; RETF (saved FLAGS left) */
    t23_handler(retf, sizeof(retf));
    CHECK(!biosvm_apm_probe(&r) && !quarantined && (r.flags & 1) && r.eax == 0x0102);
    /* Any other stack at the sentinel is not a return: an exact record. */
    static const uint8_t retf4[] = {0xca,0x04,0x00};
    t23_handler(retf4, sizeof(retf4));
    CHECK(biosvm_apm_probe(&r) == -V86_ETIMEDOUT && family_quarantined[BIOS_APM] && !quarantined);
    biosvm_last_failure(&x);
    CHECK(x.error == -V86_ETIMEDOUT && !strcmp(x.reason, "halted_at_sentinel") && x.cs == 0x1000 && x.ip == 1 &&
          x.sp == 0x1002 && x.budget_ms == 100 && x.function == 0x5300 && x.interrupt == 0x15);
    /* A BIOS that halts by itself, and a denied port, name where. */
    static const uint8_t hlt[] = {0xf4};
    t23_handler(hlt, sizeof(hlt));
    CHECK(biosvm_apm_probe(&r) == -V86_ETIMEDOUT && family_quarantined[BIOS_APM] && !quarantined);
    biosvm_last_failure(&x);
    CHECK(!strcmp(x.reason, "halted") && x.cs == 0xf000 && x.ip == 0x040e);
    static const uint8_t port[] = {0xe4,0x62};                /* IN AL,62h (EC data) */
    t23_handler(port, sizeof(port));
    CHECK(biosvm_apm_probe(&r) == -V86_EPERM && family_quarantined[BIOS_APM] && !quarantined);
    biosvm_last_failure(&x);
    CHECK(!strcmp(x.reason, "port_denied") && x.port == 0x62 && x.width == 1 && !x.write && x.cs == 0xf000 && x.ip == 0x040d);
    boot_fixture(false); apm_window_set = false;
    puts("PASS APM T23 RETF: RETF 2/RETF to the sentinel complete with the handler's flags; halt/port failures recorded exactly");
}
static void test_apm_probe(void)
{
    for (unsigned native = 0; native < 2; native++) {
        boot_fixture(false);
        g_boot.flags = native ? 0 : CBI_F_INPUT_FORCED;
        static const uint8_t apm[] = {0xb8,0x02,0x01,0xbb,0x4d,0x50,0xb9,0x03,0,0xcf};
        ivt(0x15, 0xf000, 0x400); memcpy(ram + 0xf0400, apm, sizeof(apm));
        struct biosvm_regs r;
        CHECK(!biosvm_apm_probe(&r));
        CHECK(r.eax == 0x0102 && r.ebx == 0x504d && r.ecx == 3 && !(r.flags & 1));
        CHECK(input_enabled == !native && !hw_reads && !hw_writes && request_ms == 100);
        CHECK(!firmware.io && !request_mutex.owner && !continuation && !cr3);
        unsigned before = enters;
        for (unsigned fn = 0x5300; fn <= 0x5313; fn++) {
            r = (struct biosvm_regs){.interrupt=0x15, .eax=fn};
            CHECK(biosvm_call(&r, 100) == -V86_EPERM && enters == before);
        }
        /* Dedicated kernel real-mode allowlist; input/DOS stay unchanged. */
        for (unsigned fn = 0x5300; fn <= 0x530f; fn++) {
            r = (struct biosvm_regs){.interrupt=0x15, .eax=fn};
            int e = biosvm_apm_call(&r, 25);
            if (fn == 0x5302 || fn == 0x5303) CHECK(e == -V86_EPERM);
            else CHECK(!e && request_ms == 25);
        }
        r = (struct biosvm_regs){.interrupt=0x15, .eax=0x5380, .ebx=0x7f00};
        CHECK(!biosvm_apm_call(&r, 100));
        before = enters;
        r = (struct biosvm_regs){.interrupt=0x15, .eax=0x5380};
        CHECK(biosvm_apm_call(&r,100) == -V86_EPERM && enters == before);
        r.ebx = 0x8000;
        CHECK(biosvm_apm_call(&r,100) == -V86_EPERM && enters == before);
        /* G11b: 5310h (Get Capabilities) is allowed for the standby qualification. */
        r = (struct biosvm_regs){.interrupt=0x15, .eax=0x5310};
        CHECK(!biosvm_apm_call(&r, 25) && request_ms == 25);
        /* T23 56e58374: probe succeeded, but the real backend's 2000 ms
         * connect was rejected by v86_begin's ordinary 500 ms ceiling.
         * Use the production broker/monitor, not the backend-only mock. */
        const unsigned power_functions[] = {0x5301, 0x5307};
        for (unsigned i=0;i<ARRAY_SIZE(power_functions);i++) {
            r=(struct biosvm_regs){.interrupt=0x15,.eax=power_functions[i]};
            unsigned entered=enters;
            uint64_t deadline=g_ticks+2000;
            CHECK(!biosvm_apm_call(&r,2000) && enters==entered+1);
            CHECK(firmware.deadline==deadline && !firmware.max_call_ms && !firmware.io);
        }
        before = enters;
        const unsigned denied[] = {0x52ff,0x5311,0x537f,0x5381,0x15300};
        for (unsigned i=0; i<sizeof(denied)/sizeof(denied[0]); i++) {
            r = (struct biosvm_regs){.interrupt=0x15, .eax=denied[i]};
            CHECK(biosvm_apm_call(&r,100) == -V86_EPERM && enters == before);
        }
        r = (struct biosvm_regs){.interrupt=0x16, .eax=0x5301};
        CHECK(biosvm_apm_call(&r,100) == -V86_EPERM && enters == before);
        r.interrupt = 0x15;
        CHECK(biosvm_apm_call(&r,0) == -EINVAL && enters == before);
        CHECK(biosvm_apm_call(&r,2001) == -EINVAL && enters == before);
        /* Queue latency is charged to the same deadline; an expired call
         * never enters firmware or poisons an otherwise healthy VM.
         * fx-rclick: it ran nothing, so the caller retries (-EAGAIN), as on
         * the trial machine where 530Bh expired behind a display call and
         * APM stopped for the session. */
        r = (struct biosvm_regs){.interrupt=0x15, .eax=0x530b};
        apm_queue_delay = 101;
        CHECK(biosvm_apm_call(&r,100) == -EAGAIN && enters == before && !quarantined && !family_quarantined[BIOS_APM]);
        CHECK(!apm_deadline_active && !request_mutex.owner && !request_pending);
        r = (struct biosvm_regs){.interrupt=0x15, .eax=0x530b};
        apm_queue_delay = 25; uint64_t end_tick = g_ticks + 100;
        CHECK(!biosvm_apm_call(&r,100) && firmware.deadline == end_tick);
        before = enters;
        if (!native) {
            struct timespec start, end;
            const unsigned samples = 1000;
            CHECK(!clock_gettime(CLOCK_MONOTONIC,&start));
            for (unsigned i=0; i<samples; i++) {
                g_ticks += 1000;
                r = (struct biosvm_regs){.interrupt=0x15, .eax=0x530b};
                CHECK(!biosvm_apm_call(&r,100));
            }
            CHECK(!clock_gettime(CLOCK_MONOTONIC,&end));
            double us=(double)(end.tv_sec-start.tv_sec)*1000000.0 +
                      (double)(end.tv_nsec-start.tv_nsec)/1000.0;
            printf("APM V86 host model: %u one-second event polls, %.3f us/call (broker + monitor)\n",samples,us/samples);
            before = enters;
        }
        CHECK(biosvm_apm_probe(NULL) == -EINVAL && enters == before);
        flags = 0; CHECK(biosvm_apm_probe(&r) == -V86_EPERM && enters == before); flags = V86_IF;
        video_claimed = true;
        CHECK(biosvm_apm_probe(&r) == -EAGAIN && enters == before); video_claimed = false;
        if (native) {
            /* An installation routine cannot steal the native controller. */
            static const uint8_t bad[] = {0xe4,0x60,0xcf};
            memcpy(ram + 0xf0400, bad, sizeof(bad));
            CHECK(biosvm_apm_probe(&r) == -V86_EPERM && !hw_reads && !hw_writes);
            CHECK(family_quarantined[BIOS_APM] && !quarantined && !firmware.io);
            before = enters;
            CHECK(biosvm_apm_probe(&r) == -V86_EIO && enters == before);
        }
    }
    boot_fixture(false); g_boot.flags = 0;
    execution_fault = 2;
    struct biosvm_regs r;
    CHECK(biosvm_apm_probe(&r) == -V86_ETIMEDOUT && family_quarantined[BIOS_APM] && !quarantined && !firmware.io);
    puts("PASS APM BIOS VM: fixed 5300, native/firmware input, unchanged allowlist, native I/O denial, timeout quarantine");
}
/* Replay the failing instruction at the trial's exact firmware address. */
static unsigned t23_connects,t23_versions,t23_offs,t23_proofs;
static bool t23_stopped;
static int t23_power_call(void *ctx,struct biosvm_regs *r,uint32_t ms)
{
    (void)ctx;
    uint16_t fn=(uint16_t)r->eax;
    uint8_t code[32]; unsigned n=0;
    if (fn==0x5300) {
        const uint8_t probe[]={0xB8,0x02,0x01,0xBB,0x4D,0x50,0xB9,0x03,0x00};
        memcpy(code,probe,sizeof(probe)); n=sizeof(probe);
    } else if (fn==0x5301) {
        CHECK(!r->ebx && !r->ecx); t23_connects++;
        const uint8_t connect[]={0xB0,0x6B,0xE6,0x70,0x90,0x90,
            0xE4,0x71,0xE6,0xED,0x24,0x7F,0xE6,0x80};
        memcpy(code,connect,sizeof(connect)); n=sizeof(connect);
    } else if (fn==0x530E) {
        CHECK(!r->ebx && r->ecx==0x0102); t23_versions++;
        const uint8_t version[]={0xB8,0x02,0x01};
        memcpy(code,version,sizeof(version)); n=sizeof(version);
    } else if (fn==0x5310) {
        CHECK(!r->ebx); code[n++]=0xB9; code[n++]=0; code[n++]=0;
    } else if (fn==0x5307) {
        CHECK(r->ebx==1 && r->ecx==3 && t23_stopped && t23_proofs); t23_offs++;
        const uint8_t off[]={0xBA,0x04,0x10,0xB8,0x00,0x3C,0xEF};
        memcpy(code,off,sizeof(off)); n=sizeof(off);
    } else CHECK(fn==0x5304); /* returned Off must disconnect and report failure */
    code[n++]=0xF8; code[n++]=0xCA; code[n++]=2; code[n++]=0; /* CLC; RETF 2 */
    ivt(0x15,0xF000,0x462D); memcpy(ram+0xF462D,code,n);
    int e=biosvm_apm_call(r,ms);
    CHECK(!e && !family_quarantined[BIOS_APM] && !quarantined);
    return e;
}
static bool t23_power_acpi(void *ctx) { (void)ctx; return false; }
static int t23_power_reserve(void *ctx) { (void)ctx; return 0; }
static void t23_power_release(void *ctx,bool uncertain) { (void)ctx; CHECK(!uncertain); }
static uint64_t t23_power_now(void *ctx) { (void)ctx; return g_ticks; }
static int t23_power_step(void *ctx,enum apm_stage stage,uint64_t deadline)
{ (void)ctx; (void)stage; CHECK(deadline>g_ticks); return 0; }
static int t23_power_resume(void *ctx,uint16_t event,uint16_t info)
{ (void)ctx; (void)event; (void)info; return 0; }
static void t23_power_publish(void *ctx,const struct apm_status *status)
{ (void)ctx; CHECK(status!=0); }
static int t23_power_proof(void *ctx,uint64_t deadline)
{ (void)ctx; CHECK(deadline>g_ticks); t23_proofs++; return t23_stopped ? 0 : -EAGAIN; }
static void test_t23_power_sequence(void)
{
    boot_fixture(true); g_boot.flags=0;
    cmos_model=true; cmos_values[0x6B]=0x59;
    physical[0xED]=0x12; physical[0x80]=0x34;
    t23_connects=t23_versions=t23_offs=t23_proofs=0; t23_stopped=false;
    const struct apm_pm_blocks fadt={.pm1a_cnt=0x1004,.pm1_cnt_len=2,.smi_cmd=0xB2};
    struct apm_port_window w; apm_port_window_build(&w,&fadt,0x1000,128);
    CHECK(!biosvm_apm_set_window(&w));
    struct apm_backend backend;
    const struct apm_ops ops={.real_call=t23_power_call,.acpi_present=t23_power_acpi,
        .reserve=t23_power_reserve,.release=t23_power_release,.now_ms=t23_power_now,
        .step=t23_power_step,.resume=t23_power_resume,.publish=t23_power_publish,.orderly_shutdown=t23_power_proof};
    apm_backend_init(&backend,&ops);
    CHECK(!apm_backend_probe(&backend) && !apm_backend_connect(&backend));
    CHECK(backend.state==APM_CONNECTED && t23_connects==1 && t23_versions==1);
    CHECK(hw_writes==2 && cmos_data_reads==1 && !cmos_index);
    CHECK(physical[0xED]==0x12 && physical[0x80]==0x34); /* both delays absorbed */
    CHECK(apm_backend_off(&backend)==-EAGAIN && !t23_offs);
    t23_stopped=true;
    CHECK(apm_backend_off(&backend)==-EIO && t23_offs==1 && hw_writes==3);
    CHECK(backend.state==APM_FAILED && !backend.transport_error && !family_quarantined[BIOS_APM]);
    CHECK(physical[0x1004]==0); /* 3C00h, SCI_EN remains clear */
    puts("PASS Review round 1/fx-biosvm2 APM: production backend + BIOS VM + V86, T23 5301 CMOS IN71/OUT ED/80, 530E 1.2, shutdown proof then 5307 BX=1 CX=3 and PM1_CNT write; returned Off is EIO, no quarantine");
}
static void test_delay_and_family_isolation(void)
{
    for (unsigned input = 0; input < 2; input++) {
        boot_fixture(true);
        if (!input) g_boot.input_policy = CBI_INPUT_NATIVE;
        g_boot.flags &= ~CBI_F_SMBIOS_QEMU;
        apm_window_set = false;
        ivt(0x15, 0xF000, 0x462D);
        static const uint8_t connect[] = {0xE6,0xED,0x24,0x7F,0xE6,0x80,0xE4,0xED,0xCF};
        memcpy(ram + 0xF462D, connect, sizeof(connect));
        struct biosvm_regs r = {.interrupt=0x15,.eax=0x5301};
        unsigned reads=hw_reads, writes=hw_writes;
        CHECK(!biosvm_apm_call(&r, 2000) && (r.eax&255)==255);
        CHECK(!family_quarantined[BIOS_APM] && !quarantined && hw_reads==reads && hw_writes==writes);
        struct biosvm_failure failure; biosvm_last_failure(&failure); CHECK(!failure.error);
        uint32_t value=0;
        CHECK(!delay_io(0,0x80,1,false,&value) && value==255);
        CHECK(delay_io(0,0xED,2,true,&value)==-ENOSYS);
        /* A genuine denied access still disables only the APM family. */
        static const uint8_t denied[] = {0xE6,0x81,0xCF};
        memcpy(ram + 0xF462D, denied, sizeof(denied));
        r=(struct biosvm_regs){.interrupt=0x15,.eax=0x5301};
        CHECK(biosvm_apm_call(&r,100)==-V86_EPERM && family_quarantined[BIOS_APM]);
        unsigned before=enters;
        CHECK(biosvm_apm_call(&r,100)==-V86_EIO && enters==before);
        video_rom=true; ivt(0x10,0xF000,0x700); ram[0xF0700]=0xCF; video_inventory();
        uint8_t info[256];
        CHECK(!biosvm_video_switch(0x111,info) && !family_quarantined[BIOS_VIDEO]);
        CHECK(biosvm_backend_state()==BIOSVM_READY);
        if (input) {
            for (unsigned i=0;i<lease_count;i++) CHECK(registry_get(leases[i].handle)->state==RS_ACTIVE);
            r=(struct biosvm_regs){.interrupt=0x16,.eax=0x1100};
            CHECK(!biosvm_call(&r,100));
        }
    }
    /* A video timeout retains only video leases; APM and input still run. */
    boot_fixture(true); CHECK(!biosvm_init());
    video_rom=true; ivt(0x10,0xF000,0x700); ram[0xF0700]=0xCF;
    uint8_t info[256]; execution_fault=2;
    /* fx-q3vbe: the first running timeout arms a recovery; video keeps its
     * leases, so APM waits (live video) while input still runs. */
    CHECK(biosvm_video_switch(0x111,info)==-V86_EIO && video_recovering && !family_quarantined[BIOS_VIDEO]);
    struct biosvm_regs r; execution_fault=0;
    CHECK(biosvm_apm_probe(&r)==-EAGAIN);
    r=(struct biosvm_regs){.interrupt=0x16,.eax=0x1100}; CHECK(!biosvm_call(&r,100));
    execution_fault=2;
    CHECK(biosvm_video_switch(0x111,info)==-V86_EIO && family_quarantined[BIOS_VIDEO]);
    execution_fault=0;
    CHECK(!biosvm_apm_probe(&r));
    r=(struct biosvm_regs){.interrupt=0x16,.eax=0x1100}; CHECK(!biosvm_call(&r,100));
    /* An unsafe input execution pins only its input resources. Neither
     * APM nor video may reach that controller through a different family. */
    boot_fixture(true); CHECK(!biosvm_init());
    static const uint8_t bad_input[]={0xE4,0x81,0xCF};
    memcpy(ram+0xF0100,bad_input,sizeof(bad_input));
    r=(struct biosvm_regs){.interrupt=0x16,.eax=0x1100};
    CHECK(biosvm_call(&r,100)==-V86_EPERM && family_quarantined[BIOS_INPUT] && !quarantined);
    for (unsigned i=0;i<lease_count;i++) CHECK(registry_get(leases[i].handle)->state==RS_QUARANTINED);
    CHECK(!biosvm_apm_probe(&r));
    video_rom=true; ivt(0x10,0xF000,0x700); ram[0xF0700]=0xCF; video_inventory();
    CHECK(!biosvm_video_switch(0x111,info));
    uint32_t value=0;
    CHECK(apm_io(0,0x60,1,false,&value)==-V86_EPERM);
    video_active=true; CHECK(video_io(0,0x64,1,false,&value)==-V86_EPERM); video_active=false;
    puts("PASS fx-biosvm: T23 5301 OUT ED/80 absorbed, neutral reads, adjacent/wide policy unchanged; APM/video faults isolated, affected leases retained, healthy input continues");
}
/* fx-port61: a modelled BIOS delay that counts 61h bit 4 changes (IBM PC AT
 * BIOS WAITF: CX x 15.085737 us) and polls at a trap cost of poll_us. With
 * whole ticks only (the pre-fx-port61 behaviour) bit 4 changes once per ms. */
static double waitf_us(unsigned count, double poll_us, bool tsc)
{
    double t = 1000.0;
    fake_us = 1000; v.ticks = 1; v.clock_us = tsc ? fake_clock : 0;
    unsigned ah = port_read(0x61) & 0x10;
    while (count) {
        t += poll_us; fake_us = (uint64_t)t; v.ticks = fake_us / 1000;
        unsigned al = port_read(0x61) & 0x10;
        if (al != ah) { ah = al; count--; }
    }
    return t - 1000.0 - poll_us;
}
static void test_port61_refresh(void)
{
    FIX(0xF4);
    const double nominal = 15.085737;
    double before = waitf_us(66, 2, false), after = waitf_us(66, 2, true);
    double before200 = waitf_us(13258, 2, false), after200 = waitf_us(13258, 2, true);
    printf("fx-port61 WAITF(66) 1 ms nominal %.1f us: ticks %.1f us (x%.1f), TSC %.1f us (x%.3f)\n",
           66 * nominal, before, before / (66 * nominal), after, after / (66 * nominal));
    printf("fx-port61 WAITF(13258) 200 ms nominal: ticks %.0f ms (x%.1f), TSC %.2f ms (x%.3f)\n",
           before200 / 1000, before200 / (13258 * nominal), after200 / 1000, after200 / (13258 * nominal));
    CHECK(before / (66 * nominal) > 60 && before / (66 * nominal) < 70);
    CHECK(before200 / (13258 * nominal) > 60);
    CHECK(after >= 66 * nominal * 0.9 && after <= 66 * nominal * 1.1);
    CHECK(after200 >= 13258 * nominal * 0.9 && after200 <= 13258 * nominal * 1.1);
    for (double poll = 0.25; poll <= 15; poll *= 2) {
        double t = waitf_us(1000, poll, true);
        printf("fx-port61 WAITF(1000) poll %.2f us: x%.3f\n", poll, t / (1000 * nominal));
        CHECK(t >= 1000 * nominal * 0.9 && t <= 1000 * nominal * 1.1);
    }
    /* Never faster: a fast or slow poller sees at most one change per
     * elapsed refresh period and at most one per read. */
    for (double poll = 0.1; poll < 100; poll *= 3) {
        fake_us = 5000000; v.clock_us = fake_clock;
        unsigned last = port_read(0x61) & 0x10, changes = 0, reads = 0;
        for (double t = 0; t < 10000; t += poll) {
            fake_us = 5000000 + (uint64_t)t; reads++;
            unsigned b = port_read(0x61) & 0x10; changes += b != last; last = b;
        }
        CHECK(changes <= 10000 / nominal + 1 && changes <= reads);
        if (poll < 15) CHECK(changes >= 10000 / nominal - 2);
    }
    /* Counter 0 read-back: us granularity and the 8254 read-back latch. */
    fake_us = 2000000; port_write(0x43, 0xD2); fake_us += 500;
    unsigned lo = port_read(0x40), hi = port_read(0x40);
    CHECK((lo | hi << 8) == (uint16_t)(0u - 2386364u));
    unsigned a = port_read(0x40); a |= port_read(0x40) << 8;
    fake_us += 10; unsigned b = port_read(0x40); b |= port_read(0x40) << 8;
    CHECK((uint16_t)(a - b) >= 11 && (uint16_t)(a - b) <= 13);
    /* Channel 2 one-shot (mode 0, 1193 clocks = 1 ms) gated by 61h bit 0:
     * bit 5 rises after the programmed time, never earlier. */
    fake_us = 3000000; port_write(0x61, 0); port_write(0x43, 0xB0);
    port_write(0x42, 1193 & 0xFF); port_write(0x42, 1193 >> 8);
    CHECK(!(port_read(0x61) & 0x20));
    fake_us += 500; CHECK(!(port_read(0x61) & 0x20)); /* gate low: held */
    port_write(0x61, 1); uint64_t start = fake_us;
    while (!(port_read(0x61) & 0x20) && fake_us < start + 10000) fake_us += 3;
    CHECK(fake_us - start >= 999 && fake_us - start <= 1005 && !hw_writes);
    port_write(0x43, 0x80); fake_us += 100;
    lo = port_read(0x42); hi = port_read(0x42);
    CHECK(hi == 0xFF && lo >= 0xF0); /* latched mode-0 count wrapped past 0 */
    /* Mode 3 square wave at 1193 clocks: OUT high for the first half. */
    port_write(0x43, 0xB6); port_write(0x42, 1193 & 0xFF); port_write(0x42, 1193 >> 8);
    start = fake_us; unsigned changes = 0, last = port_read(0x61) & 0x20;
    while (fake_us < start + 10000) { fake_us += 7; unsigned bit = port_read(0x61) & 0x20; changes += bit != last; last = bit; }
    CHECK(changes >= 19 && changes <= 21);
    port_write(0x61, 0); CHECK(port_read(0x61) & 0x20); /* gate low: OUT high */
    /* Unprogrammed channel 2: the shared free-running 65536 count. */
    FIX(0xF4); v.clock_us = fake_clock; fake_us = 0;
    CHECK(port_read(0x61) & 0x20); fake_us = 30000; CHECK(!(port_read(0x61) & 0x20));
    v.clock_us = 0; fake_us = 0;
    /* Firmware clock source: calibrated TSC, whole ticks without one. */
    g_ticks = 7; CHECK(firmware_clock_us() == 7000);
    g_cpu_tsc = true; g_tsc_per_ms = 1000000; fake_cycles = 1234567890123ull;
    CHECK(firmware_clock_us() == 1234567890ull);
    /* 40:6C advances per 65536 PIT clocks while a call runs; midnight flag. */
    uint32_t count = 0x1800AF; memcpy(ram + 0x46C, &count, 4); ram[0x470] = 0;
    struct v86 saved = firmware; firmware.clock_us = firmware_clock_us;
    fake_cycles = 0; bda_clock_at = v86_pit_clocks(&firmware);
    fake_cycles = 54000000; bda_tick(); memcpy(&count, ram + 0x46C, 4);
    CHECK(count == 0x1800AF && !ram[0x470]);
    fake_cycles = 55000000; bda_tick(); memcpy(&count, ram + 0x46C, 4);
    CHECK(count == 0 && ram[0x470] == 1);
    fake_cycles = 1000000000; bda_tick(); memcpy(&count, ram + 0x46C, 4);
    CHECK(count == 17); /* 1 s = 18.2 ticks; the first one wrapped at midnight */
    firmware = saved; g_cpu_tsc = false; g_tsc_per_ms = 0; fake_cycles = 0; g_ticks = 0;
    memset(ram + 0x46C, 0, 5);
    puts("fx-port61: refresh toggle at 15.085 us, us PIT/PM counters, virtual channel 2, 40:6C PASS");
}

/* fx-biosfast: the actual borrowed broker, monitor, TSS bitmap and scheduler.
 * A ROM polling 3DAh 128 times must perform 128 hardware reads without 128
 * monitor exits; PIT/61h and INT 15h still take their existing policy paths.
 * This is an exit-count regression, not a model of T23 panel delays. */
static void test_biosfast(void)
{
    unsigned errors=failures;
    uint8_t body[160];unsigned n=0;
    body[n++]=0xba;body[n++]=0xda;body[n++]=3; /* DX=3DAh */
    for(unsigned i=0;i<128;i++)body[n++]=0xec;
    const uint8_t tail[]={0xba,0x61,0,0xec,0xba,0x40,0,0xec,
        0xb9,1,0,0xba,0x45,0x23,0xb8,0,0x86,0xcd,0x15,0xb8,0x4f,0,0xcf};
    memcpy(body+n,tail,sizeof(tail));n+=sizeof(tail);
    video_fixture();CHECK(!biosvm_video_prepare());
    struct xddx_bios_lease lease;panel_xddx_lease(&lease);
    struct xddx_bios_cost cost={0};lease.cost=&cost;
    struct xddx_services svc;biosvm_xddx_services(&lease,&svc);
    video_probe_body=body;video_probe_bytes=n;ivt(0x15,0xf000,0xd00);ram[0xf0d00]=0xcf;
    /* A virtual clock assigns 1 us per hardware poll, 2 us per monitor
     * exit and 5 us per scheduled-away interval. Verify the partition, not
     * T23 latency. The first emulated IN schedules the intervening task. */
    biosfast_clock=g_cpu_tsc=true;g_tsc_per_ms=1000000;fake_cycles=0;
    video_preempt_io=false;
    uint64_t io=firmware.stats.insn[V86_IN];unsigned native=video_native_io;
    struct xddx_regs r={.num=0x10,.ax=0x4f00};uint8_t info[XDDX_VBE_INFO_BYTES];
    CHECK(!svc.int10_data(svc.ctx,&r,info,sizeof(info)) && r.ax==0x4f);
    printf("fx-biosfast borrowed poll: native_io=%u trapped_in=%llu\n",video_native_io-native,
        (unsigned long long)(firmware.stats.insn[V86_IN]-io));
    CHECK(video_native_io-native==128 && firmware.stats.insn[V86_IN]-io==2);
    CHECK(cost.native && cost.vga_traps==0 && cost.io_traps==2 && cost.timer_io==2);
    CHECK(cost.ints==1 && cost.int_count==1 && cost.int_vector[0]==0x15 && cost.int_ax[0]==0x8600);
    CHECK(cost.int_cx[0]==1 && cost.int_dx[0]==0x2345);
    CHECK(cost.exits>=4 && cost.exits<10 && cost.hlts==0);
    CHECK(cost.guest_us==128 && cost.monitor_us==cost.exits*2 && cost.off_us==5);
    CHECK(cost.run_us==cost.guest_us+cost.monitor_us+cost.off_us && cost.wall_us==cost.run_us && !cost.queue_us);
    CHECK(cost.resched==1);
    printf("fx-biosfast clock: wall_us=%u run_us=%u guest_us=%u monitor_us=%u off_us=%u exits=%u resched=%u\n",
        cost.wall_us,cost.run_us,cost.guest_us,cost.monitor_us,cost.off_us,cost.exits,cost.resched);
    CHECK(!video_active && !video_direct_running && !family_disabled(BIOS_VIDEO));
    for(unsigned i=0;i<sizeof(firmware_bitmap);i++)CHECK(firmware_bitmap[i]==255);
    /* A stale generation must refuse before firmware entry and clear an old
     * result, rather than reporting the preceding call's successful meter. */
    unsigned before=enters;lease.generations[0]++;
    r=(struct xddx_regs){.num=0x10,.ax=0x4f14,.bx=0x0103};
    CHECK(svc.int10(svc.ctx,&r)==-EINVAL && enters==before && !cost.native && !cost.exits);
    video_probe_body=NULL;video_probe_bytes=0;
    biosfast_clock=g_cpu_tsc=false;g_tsc_per_ms=0;fake_cycles=0;
    if(failures==errors)puts("PASS fx-biosfast borrowed VGA polls bypass emulation; PIT/61h/INT15 policy, task revocation and stale-lease refusal preserved");
}

int main(int argc,char **argv)
{
    if(argc==2) {
        if(!strcmp(argv[1],"biosfast")){test_biosfast();return failures ? 1 : 0;}
        CHECK(!strcmp(argv[1],"refresh"));test_video_timing_limits();
        fflush(stdout);
        return failures ? 1 : 0;
    }
    test_flags_interrupts();
    test_io_decoder();
    test_dos_private_decode();
    test_devices_deadline();
    test_input_decoders();
    test_worker();
    test_biosfast();
    test_firmware_boot();
    test_retained_irq();
    test_irq_bda_delivery();
    test_setup_failures();
    test_lease_failures();
    test_ebda_extents();
    test_input_fallback();
    test_native_first_handback();
    test_framed_packets();
    test_apm_cmos_bank2();
    test_pm_timer();
    test_port61_refresh();
    test_dpms();
    test_video_vga_free();
    test_display_start();
    test_video_calls();
    test_video_timing_limits();test_video_panel();test_video_panel_round2();test_fullscreen_t23_timing();test_video_vmvbe();test_video_indexed();test_video_lease_palette();test_dos_banked_granularity();
    test_video_power_transactions();
    test_fullscreen_calls();
    test_fullscreen_mode_chain();
    test_e500_adapter_io();
    test_e500_round2();
    test_fullscreen_vbe_services();
    test_fullscreen_large_state();
    test_window_sync();
    test_windowed_fullscreen();
    test_fullscreen_fault_apm();
    test_video_timeout_recovery();
    test_video_accelerator_live();
    test_apm_probe();
    test_delay_and_family_isolation();
    test_t23_power_sequence();
    test_apm_cmos();
    test_apm_e500_upper_cmos();
    test_fullscreen_return_bounds();
    test_video_power_ports();
    test_apm_t23_window();
    test_apm_t23_retf();
    test_apm_t23_smi_context();
    printf("firmware diagnostics: max=%u bytes (strictly below 240)\n", diagnostic_max);
    printf("v86/firmware host tests: %s (%u checks, %u failures)\n", failures ? "FAIL" : "PASS", checks, failures);
    fflush(stdout);
    return failures ? 1 : 0;
}

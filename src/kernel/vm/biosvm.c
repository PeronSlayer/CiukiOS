/* Serialized F1 firmware worker. Caller owns the request mutex while
 * sleeping; the separate VM thread enters firmware with NO mutex held.
 * Intel V86 entry/return and software IF: SDM Vol. 3B ch. 23,
 * https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf
 * Firmware input dependencies (not copied code):
 * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/kbd.c
 * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/hw/ps2port.c
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/indexed_palette.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/registry.h>
#include <ciuki/vga_ports.h>
#include <ciuki/biosvm.h>
#include <ciuki/selftest.h>
#include <ciuki/abi.h>
#include <ciuki/display.h>
#include <ciuki/panel.h>
#include <ciuki/init.h>
#include <ciuki/apm_ports.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/vbe_timing.h>
#include <ciuki/sync.h>
#include <ciuki/timing.h>
#include <ciuki/kpages.h>
#include "../fs/fs_port.h"
#include "../arch/io_permissions.h"
#include "../drivers/video/xddx/include/bios.h" /* fx-biosfast: struct xddx_bios_cost */
#include "pnpbios.h"
#include "../acpi/device.h"
#include "../drivers/video/xddx/include/ddc_broker.h"

extern void v86_enter(const struct v86_frame *f, uint32_t *continuation);
extern void v86_leave(uint32_t continuation) __attribute__((noreturn));
extern const uint8_t biosvm_mouse_stub[], biosvm_mouse_stub_end[];

static struct v86 firmware;
static struct v86_frame frame;
static struct task *vm_thread;
static struct aspace vm_as;
static uint32_t low_pt, continuation;
static struct kmutex request_mutex;
static struct kwait wake, completion;
static volatile uint16_t pending_irqs;
static bool initialized, quarantined, synthetic, input_enabled, video_active, video_claimed;
static bool input_power_paused, input_power_running;
int biosvm_input_power_pause(bool pause)
{
    if(!initialized || !input_enabled)return 0;
    uint32_t flags=irq_save();input_power_paused=pause;irq_restore(flags);
    uint64_t end=deadline_after_ms(200);
    while(__atomic_load_n(&input_power_running,__ATOMIC_ACQUIRE)) {
        if(deadline_passed(end)){input_power_paused=false;return -V86_ETIMEDOUT;}
        task_sleep_ms(1);
    }
    if(!pause)kwait_wake_all(&wake);
    return 0;
}
/* Execution faults are terminal for their service, not the shared broker.
 * quarantined above is reserved for invalid shared initialization/ownership. */
enum bios_family { BIOS_INPUT, BIOS_APM, BIOS_VIDEO, BIOS_PNP, BIOS_FAMILIES };
static bool family_quarantined[BIOS_FAMILIES];
static bool video_resetting;
static bool fullscreen_video;
static bool fullscreen_io, video_direct_running, video_dispi;
/* fx-biosfast (T23 boot 162): a borrowed Savage DDX call (biosvm_xddx_call)
 * runs its driver's claimed VGA ports through the TSS I/O permission bitmap
 * too, as the DOS full-screen client calls do since fx-dosvideo. Every VGA
 * IN/OUT of the video BIOS trapped into the monitor before: the same S3
 * BIOS's no-clear 4F02h took 781-986 ms there (panel-return records).
 * That log has no per-call exit split: measure the native path on the next
 * trial. The Windows VDD does not trap the ports of the VM that owns
 * the display (Microsoft Q75008; Windows 95 DDK Disable_Local_Trapping);
 * X's int10 forwards every port to the hardware (fx-e500vid sources);
 * Intel SDM vol. 1, virtual-8086 I/O permission bitmap.
 * Only the two VGA ranges the lease holds (xddx_leases_valid); the PIT,
 * 61h, PIC and every other port stay with the monitor. */
static bool xddx_native_io;
/* fx-biosfast: the monitor's accounting of the running video call, read
 * into the borrowed call's xddx_bios_cost (video_meter_end). Monitor and
 * off-CPU time come from the exits (biosvm_trap), run time from the V86
 * entries (run_vm_body), VGA exits from video_io_policy and the software
 * interrupts from the INT observer (video_int_observer). */
#define VIDEO_METER_INTS 4u
static struct {
    bool on, native_seen;
    uint64_t start_us, run_us, monitor_us, off_us;
    uint64_t io0, timer0, ints0, hlts0;
    uint32_t exits, irqs, vga_traps, resched;
    uint16_t int_ax[VIDEO_METER_INTS];
    uint16_t int_cx[VIDEO_METER_INTS], int_dx[VIDEO_METER_INTS];
    uint8_t int_vector[VIDEO_METER_INTS], int_count;
} video_meter;
/* fx-e500vid: the I/O BARs of the display adapter whose video BIOS runs in
 * this VM, leased with the VGA ranges for every video transaction
 * (claim_video, video_io_policy). The Compaq Armada E500's Rage Mobility
 * BIOS reads its Mach64 block I/O register CONFIG_CHIP_ID at BAR1 + E0h
 * (in ax,20E0h) inside INT 10h 4F00h; refusing it quarantined the whole
 * video family (boot 138).
 * Round 2 (lead decision): the video BIOS reaches every I/O port no other
 * owner holds, as under Windows 9x and the X server. Windows 98's VMM passes
 * every port no VxD traps to the hardware (IOPM clear at VMM init, Microsoft
 * KB 100947; a trap is an explicit Install_IO_Handler, Win95 DDK). The X
 * server's int10 (xorg-server 1.7.7 hw/xfree86/int10/helper_exec.c
 * x_inb..x_outl) forwards every port to inb(ioBase + port) after iopl(3),
 * except PIT channel 0 reads (emulated) and PCI configuration mechanism #1
 * (pciCfg1in/pciCfg1out, emulated through libpciaccess). Here:
 * - VGA ranges and the BIOS's own card's I/O BARs as in round 1;
 * - any other port at or above 100h that no registry owner holds and no
 *   other PCI function decodes in an I/O BAR, leased to firmware-video for
 *   the transaction (video_free, at most VIDEO_FREE_RANGES ranges);
 * - 0CF8h-0CFFh emulated as X does, real cycles only for the BIOS's own
 *   card (video_pci_config);
 * - ports below 100h keep the monitor's virtual devices: the motherboard
 *   range (PIC, PIT, DMA, i8042, RTC, the APM SMI command port) belongs to
 *   their owners, as Windows 9x's VPICD/VTD/VDMAD/VKD trap them.
 * docs/validation/fx-e500vid.md. */
#define VIDEO_BAR_RANGES 2u
#define VIDEO_FREE_RANGES 8u
static struct arch_io_range video_bars[VIDEO_BAR_RANGES];
static unsigned video_bar_count;
static struct arch_io_range video_free[VIDEO_FREE_RANGES];
static unsigned video_free_count;
/* The card whose BIOS runs (video_adapter), for its configuration cycles. */
static struct { uint8_t bus, dev, fn; bool valid; } video_card;
static uint32_t video_cfg_addr; /* X's PciCfg1Addr: the emulated CONFIG_ADDRESS */
static unsigned video_cfg_logged;
/* fx-e500vid containment: what the current full-screen entry did to the
 * adapter: port writes that reached it, and whether a call ran with the
 * native VGA bitmap (writes unseen). */
static uint32_t video_hw_writes;
static bool video_native_seen;
static bool video_bar_port(uint16_t port, unsigned width)
{
    for (unsigned i=0;i<video_bar_count;i++)
        if (port>=video_bars[i].first && (uint32_t)port+width<=video_bars[i].end) return true;
    return false;
}
static bool video_free_port(uint16_t port, unsigned width)
{
    for (unsigned i=0;i<video_free_count;i++)
        if (port>=video_free[i].first && (uint32_t)port+width<=video_free[i].end) return true;
    return false;
}
/* fx-e500vid round 2, recovery: the prior value of every register a
 * full-screen entry wrote, so that a failed entry can put the desktop's
 * mode in force back natively (biosvm_video_fullscreen_reapply), without
 * the BIOS. Only registers whose prior value reads back without side
 * effects are journaled: the VGA index registers (3C4h, 3CEh, 3B4h/3D4h),
 * the standard sequencer (SR00-04), graphics (GR00-08) and CRTC (CR00-18)
 * data registers and the Miscellaneous Output register (written at 3C2h,
 * read at 3CCh) (FreeVGA, http://www.osdever.net/FreeVGA/vga/vga.htm: the
 * sequencer, graphics, CRT controller and external registers; the IBM VGA
 * register set ends at SR04, GR08 and CR18). Any other write (attribute controller, DAC,
 * extended indices, adapter BAR, unclaimed or configuration ports), a call
 * with the native VGA bitmap or an overflow makes the entry
 * non-reapplicable: the display then uses the firmware restore. */
#define VIDEO_UNDO 48u
enum { UNDO_INDEX, UNDO_DATA, UNDO_MISC };
static struct { uint16_t port; uint8_t kind, index, value; } video_undo[VIDEO_UNDO];
static unsigned video_undo_count;
static bool video_journal;
static uint16_t video_undo_port;
static const char *video_undo_why;
static void undo_lose(uint16_t port, const char *why)
{
    if (video_journal && !video_undo_why) { video_undo_why=why; video_undo_port=port; }
}
static bool undo_have(uint8_t kind, uint16_t port, uint8_t index)
{
    for (unsigned i=0;i<video_undo_count;i++)
        if (video_undo[i].kind==kind && video_undo[i].port==port && video_undo[i].index==index) return true;
    return false;
}
static void undo_add(uint8_t kind, uint16_t port, uint8_t index, uint8_t value)
{
    if (!video_journal || video_undo_why || undo_have(kind,port,index)) return;
    if (video_undo_count==VIDEO_UNDO) { undo_lose(port,"overflow"); return; }
    video_undo[video_undo_count++]=(__typeof__(video_undo[0])){port,kind,index,value};
}
static unsigned undo_standard_last(uint16_t data_port)
{
    return data_port==0x3C5 ? 0x04u : data_port==0x3CF ? 0x08u : 0x18u;
}
/* Before a write of width 1 or 2 to a VGA port reaches the adapter. */
static void undo_note_vga(uint16_t port, unsigned width, uint32_t value)
{
    if (!video_journal || video_undo_why) return;
    bool index_port=port==0x3C4 || port==0x3CE || port==0x3B4 || port==0x3D4;
    if (index_port) {
        undo_add(UNDO_INDEX,port,0,inb(port));
        if (width==2) { /* out dx,ax: index in AL, data in AH */
            uint8_t index=(uint8_t)value;
            if (index>undo_standard_last(port+1)) { undo_lose(port,"extended"); return; }
            if (!undo_have(UNDO_DATA,port+1,index)) { outb(port,index); undo_add(UNDO_DATA,port+1,index,inb(port+1)); }
        }
        return;
    }
    bool data_port=port==0x3C5 || port==0x3CF || port==0x3B5 || port==0x3D5;
    if (data_port && width==1) {
        uint8_t index=inb(port-1);
        if (index>undo_standard_last(port)) { undo_lose(port,"extended"); return; }
        if (!undo_have(UNDO_DATA,port,index)) undo_add(UNDO_DATA,port,index,inb(port));
        return;
    }
    if (port==0x3C2 && width==1) { undo_add(UNDO_MISC,0x3C2,0,inb(0x3CC)); return; }
    undo_lose(port,"register");
}
/* fx-apm2: the APM BIOS's software-SMI command ports run natively during an
 * APM call (apm_port_window_native): the SMI must save and return to the
 * BIOS's own V86 context, as on bare metal, under DOS with EMM386 and under
 * Linux's protected-mode APM calls. apm_call_running spans the call;
 * apm_direct_running only the V86 entry, like video_direct_running. */
static uint16_t apm_native[APM_NATIVE_PORTS];
static unsigned apm_native_count;
static bool apm_call_running, apm_direct_running;
/* fx-rclick: whether the current APM request reached the V86 entry. A call
 * that waited for the broker (another BIOS transaction, a video lease) and
 * expired never ran: the caller sees -EAGAIN and retries on its next turn,
 * as for a busy EC hold. Seen on the trial machine: Get PM Event (530Bh)
 * expired in the broker's queue behind a display transaction at desktop
 * start, `[apm] call fn=530b error=-110 reason=broker`, and the backend
 * treated that as a firmware failure and stopped APM for the session. */
static bool apm_entered;
/* The firmware owns all registers in its claimed VGA ranges, including S3
 * extensions. This grant is deliberately separate from the guest VDD grant.
 * The scheduler clears the complete bitmap before calling this hook. */
void biosvm_task_switch(const struct task *t)
{
    if (t!=vm_thread || (!video_direct_running && !apm_direct_running)) return;
    struct arch_io_range ports[3+VIDEO_BAR_RANGES+APM_NATIVE_PORTS];
    unsigned n=0;
    if (video_direct_running) {
        ports[n++]=(struct arch_io_range){CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END};
        ports[n++]=(struct arch_io_range){CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END};
        /* fx-biosfast: a borrowed DDX call holds only its driver's VGA
         * leases; DISPI and the adapter's BARs belong to the broker's own
         * full-screen transaction (claim_video). */
        if (fullscreen_io) {
            if (video_dispi) ports[n++]=(struct arch_io_range){0x1CE,0x1D2};
            /* fx-e500vid: the adapter's own I/O BARs run natively too. */
            for (unsigned i=0;i<video_bar_count;i++) ports[n++]=video_bars[i];
        }
    }
    if (apm_direct_running)
        for (unsigned i=0;i<apm_native_count;i++)
            ports[n++]=(struct arch_io_range){apm_native[i],(uint32_t)apm_native[i]+1u};
    arch_io_install(ports,n);
}
/* fx-q3vbe (T23 712f000a: one 4F02 timeout in a Quake III lease return left
 * the desktop and every DOS full screen without mode sets). A video call
 * that only ran out of time (firmware still executing: no denied port,
 * fault or HLT) keeps its leases and arms one recovery: the next complete,
 * read-back transaction. Any other failure, a failed recovery or a spent
 * per-boot budget keeps the permanent family quarantine. */
#define VIDEO_RECOVERIES 2u
static bool video_recovering;
static unsigned video_recoveries;
static bool family_disabled(enum bios_family family)
{
    return quarantined || family_quarantined[family] || (family==BIOS_VIDEO && video_resetting) ||
        (synthetic && firmware.state == V86_DISABLED);
}
/* Firmware only: do not widen the generic monitor or DOS I/O policy. */
static int delay_io(void *arg, uint16_t port, unsigned width, bool write, uint32_t *value)
{
    (void)arg;
    if ((port != 0x80 && port != 0xED) || width != 1) return -ENOSYS;
    /* See docs/validation/fx-biosvm.md: never forward POST/delay cycles. */
    if (!write) *value = 0xFF;
    return 0;
}
/* fx-port61: the monitor's microsecond clock for 61h, the PIT counters and
 * the QEMU PM timer: the calibrated TSC, whole ticks without one. */
static uint64_t firmware_clock_us(void)
{
    if (!g_cpu_tsc || !g_tsc_per_ms) return g_ticks * 1000u;
    uint64_t c = ktime_cycles();
    return c / g_tsc_per_ms * 1000u + c % g_tsc_per_ms * 1000u / g_tsc_per_ms;
}
/* fx-biosfast: the software interrupts a metered video call makes (the
 * T23 S3 BIOS's own INT 10h/15h/1Ah use, if any), observed only: -ENOSYS
 * lets v86_emulate reflect it through the IVT exactly as before. */
static int video_int_observer(void *arg, struct v86_frame *f, uint8_t vector)
{
    (void)arg;
    if (!video_meter.on) return -ENOSYS;
    uint16_t ax = (uint16_t)f->tf.eax;
    for (unsigned i = 0; i < video_meter.int_count; i++)
        if (video_meter.int_vector[i] == vector && video_meter.int_ax[i] == ax) return -ENOSYS;
    if (video_meter.int_count < VIDEO_METER_INTS) {
        video_meter.int_vector[video_meter.int_count] = vector;
        video_meter.int_ax[video_meter.int_count] = ax;
        video_meter.int_cx[video_meter.int_count] = (uint16_t)f->tf.ecx;
        video_meter.int_dx[video_meter.int_count++] = (uint16_t)f->tf.edx;
    }
    return -ENOSYS;
}
/* Clamp a 64-bit count into a record field. */
static uint32_t meter_u32(uint64_t v) { return v > UINT32_MAX ? UINT32_MAX : (uint32_t)v; }
static void video_meter_begin(void)
{
    video_meter = (__typeof__(video_meter)){0};
    video_meter.io0 = firmware.stats.insn[V86_IN] + firmware.stats.insn[V86_OUT] +
        firmware.stats.insn[V86_INS] + firmware.stats.insn[V86_OUTS];
    video_meter.timer0 = firmware.stats.io[V86_PIT];
    video_meter.ints0 = firmware.stats.insn[V86_INT];
    video_meter.hlts0 = firmware.stats.insn[V86_HLT];
    video_meter.start_us = firmware_clock_us();
    video_meter.on = true;
}
static void video_meter_end(struct xddx_bios_cost *out)
{
    video_meter.on = false;
    if (!out) return;
    uint64_t io = firmware.stats.insn[V86_IN] + firmware.stats.insn[V86_OUT] +
        firmware.stats.insn[V86_INS] + firmware.stats.insn[V86_OUTS];
    uint64_t overhead = video_meter.monitor_us + video_meter.off_us;
    *out = (struct xddx_bios_cost){
        .wall_us = meter_u32(firmware_clock_us() - video_meter.start_us),
        .run_us = meter_u32(video_meter.run_us), .monitor_us = meter_u32(video_meter.monitor_us),
        .guest_us = meter_u32(video_meter.run_us > overhead ? video_meter.run_us - overhead : 0),
        .off_us = meter_u32(video_meter.off_us), .exits = video_meter.exits, .irqs = video_meter.irqs,
        .io_traps = meter_u32(io - video_meter.io0), .vga_traps = video_meter.vga_traps,
        .timer_io = meter_u32(firmware.stats.io[V86_PIT] - video_meter.timer0),
        .ints = meter_u32(firmware.stats.insn[V86_INT] - video_meter.ints0),
        .hlts = meter_u32(firmware.stats.insn[V86_HLT] - video_meter.hlts0),
        .resched = video_meter.resched, .int_count = video_meter.int_count,
        .native = video_meter.native_seen};
    for (unsigned i = 0; i < video_meter.int_count && i < XDDX_BIOS_COST_INTS; i++) {
        out->int_vector[i] = video_meter.int_vector[i]; out->int_ax[i] = video_meter.int_ax[i];
        out->int_cx[i] = video_meter.int_cx[i]; out->int_dx[i] = video_meter.int_dx[i];
    }
}
/* The kernel owns IRQ0, so firmware INT 08h never runs and 40:6C would stay
 * frozen for a BIOS that waits on it. During a call, every trap (the 1 ms
 * timer included) advances it per 65536 PIT clocks with the 40:70 midnight
 * flag at 1800B0h, as the IBM PC AT BIOS TIMER_INT does. */
static uint64_t bda_clock_at;
static void bda_tick(void)
{
    uint64_t clocks = v86_pit_clocks(&firmware), n = (clocks - bda_clock_at) >> 16;
    if (!n || clocks - bda_clock_at >= (1ull << 63)) return;
    bda_clock_at += n << 16;
    uint32_t count; memcpy(&count, P2V(0x46C), 4);
    count += (uint32_t)n;
    if (count >= 0x1800B0u) { count %= 0x1800B0u; *(uint8_t *)P2V(0x470) = 1; }
    memcpy(P2V(0x46C), &count, 4);
}
static struct { int handle; gen_t generation; } video_leases[4+VIDEO_BAR_RANGES+VIDEO_FREE_RANGES]; /* VGA, A0000h, DISPI, adapter I/O BARs, unclaimed ports */
static unsigned video_lease_count;
static bool request_pending, request_done;
static unsigned request_test;
static struct biosvm_regs request_regs;
static uint32_t request_ms;
static uint64_t apm_deadline;
static bool apm_deadline_active;
static int request_result;
static void (*input_service)(void);
static void (*input_observer)(uint8_t status, uint8_t byte, bool keyboard_irq);
static uint8_t controller_status;
static bool controller_status_valid;
static struct biosvm_mapping mappings[BIOSVM_MAP_COUNT];
static struct { int handle; gen_t generation; } leases[4];
static unsigned lease_count;
static uint16_t mouse_lost;
static struct kwait *input_wait;
static uint64_t input_reflections;
static struct biosvm_input_diag delivery;
static int submit(struct biosvm_regs *regs, uint32_t ms, unsigned test);
static unsigned video_cfg_check(void);   /* combined round, VID-4 */
static void video_cfg_snapshot(void);

static void notify_input(void)
{
    if (input_wait) {
        delivery.signals++;
        kwait_wake_all(input_wait);
    }
}

static int reflect_input_irq(struct v86_frame *f)
{
    if (family_disabled(BIOS_INPUT) && !synthetic) return 0;
    int irq = v86_irq_pending(&firmware);
    int rc = v86_irq_deliver(&firmware, f);
    if (rc > 0 && !synthetic && (irq == 1 || irq == 12)) {
        delivery.reflected[irq == 12]++;
        input_reflections++;
        notify_input();
    }
    return rc;
}

static int init_error(const char *step, int error)
{
    klog("[biosvm] step=%s error=%d leases=%u", step, error, lease_count);
    return error;
}

static void log_regs(const char *step, const char *direction, const struct biosvm_regs *r)
{
    klog("[biosvm] step=%s regs=%s int=%02x eax=%08x ebx=%08x ecx=%08x edx=%08x flags=%04x",
         step, direction, r->interrupt, r->eax, r->ebx, r->ecx, r->edx, r->flags);
    klog("[biosvm] step=%s regs=%s esi=%08x edi=%08x ebp=%08x ds=%04x es=%04x fs=%04x gs=%04x",
         step, direction, r->esi, r->edi, r->ebp, r->ds, r->es, r->fs, r->gs);
}

static void *vm_memory(void *arg, uint32_t linear, unsigned bytes, bool write)
{
    (void)arg;
    if (!bytes || linear >= 0x100000 || bytes > 0x100000u - linear || !low_pt)
        return 0;
    const uint32_t *pt = P2V(low_pt);
    for (uint32_t p = linear >> 12; p <= (linear + bytes - 1) >> 12; p++) {
        uint32_t entry = pt[p];
        if ((entry & (PTE_P | PTE_U)) != (PTE_P | PTE_U) || (write && !(entry & PTE_W)))
            return 0;
        if ((entry & ~0xFFFu) != p * PAGE_SIZE)
            return 0;
    }
    return P2V(linear);
}

static uint8_t vm_in(void *arg, uint16_t port)
{
    (void)arg;
    uint8_t byte = inb(port);
    if (port == 0x64) {
        controller_status = byte;
        controller_status_valid = true;
    } else if (port == 0x60) {
        if (!synthetic) {
            delivery.port60++;
            delivery.last_status = controller_status_valid ? controller_status : 0;
            delivery.last_byte = byte;
        }
        if (input_observer && !synthetic)
            input_observer(controller_status_valid ? controller_status : 0, byte,
                           !!(firmware.pic[0].isr & (1u << 1)));
        controller_status_valid = false;
    }
    return byte;
}

static void vm_out(void *arg, uint16_t port, uint8_t value)
{
    (void)arg;
    controller_status_valid = false;
    outb(port, value);
}

static void quarantine(void)
{
    if (quarantined)
        return;
    quarantined = true;
    /* Do not touch PIC/PIT here: physical dispatcher retains EOI ownership.
     * Disabled callbacks consume nothing and the lease stays pinned. */
    for (unsigned i = 0; i < video_lease_count; i++)
        registry_quarantine(video_leases[i].handle, video_leases[i].generation);
    for (unsigned i = 0; i < lease_count; i++) {
        int rc = registry_quarantine(leases[i].handle, leases[i].generation);
        klog("[biosvm] step=quarantine handle=%d generation=%u result=%d",
             leases[i].handle, leases[i].generation, rc);
    }
}

static void quarantine_family(enum bios_family family, const char *reason)
{
    if (family_quarantined[family]) return;
    family_quarantined[family] = true;
    klog("[biosvm] step=family_quarantine family=%s reason=%s",
         family == BIOS_INPUT ? "input" : family == BIOS_APM ? "apm" : family==BIOS_PNP ? "pnp" : "video", reason);
    /* APM has no broker-owned hardware lease. Never reclaim an affected
     * input/video lease without reset, even though other services may run. */
    if (family == BIOS_INPUT)
        for (unsigned i = 0; i < lease_count; i++)
            registry_quarantine(leases[i].handle, leases[i].generation);
    if (family == BIOS_VIDEO)
        for (unsigned i = 0; i < video_lease_count; i++)
            registry_quarantine(video_leases[i].handle, video_leases[i].generation);
}

static void capture_pending(void)
{
    uint32_t f = irq_save();
    uint16_t bits = pending_irqs;
    pending_irqs = 0;
    irq_restore(f);
    for (unsigned i = 0; i < 16; i++)
        if (bits & (1u << i))
            v86_irq_raise(&firmware, i);
}

static bool vm_woken(void *arg)
{
    (void)arg;
    return pending_irqs != 0 || firmware.state == V86_DISABLED;
}

static void irq_input(struct trap_frame *tf)
{
    if (!initialized || !input_enabled || family_disabled(BIOS_INPUT) || synthetic)
        return;
    unsigned irq = tf->vector - 0x20;
    delivery.queued[irq == 12]++;
    pending_irqs |= 1u << irq;
    kwait_wake_all(&wake);
}

uint32_t biosvm_task_cr3(const struct task *t, uint32_t normal)
{
    return t == vm_thread && continuation ? vm_as.pd_phys : normal;
}

uint32_t biosvm_task_esp0(const struct task *t, uint32_t normal)
{
    return t == vm_thread && continuation ? continuation : normal;
}

void biosvm_trap(struct trap_frame *tf)
{
    if (g_current != vm_thread || !continuation)
        panic_frame(tf, "unowned_v86_frame");
    struct v86_frame *f = (struct v86_frame *)tf;
    /* fx-biosfast: every exit of a metered video call (video_meter). */
    bool metered = video_meter.on;
    uint64_t meter_at = metered ? firmware_clock_us() : 0, meter_off = 0;
    if (metered) {
        video_meter.exits++;
        if (tf->vector >= 0x20 && tf->vector < 0x30) video_meter.irqs++;
    }
    /* isr.asm has already saved every register. All monitor work is
     * preemptible by physical IRQs; only the ring-3 return is scheduled. */
    crit_end();
    sti();
    int rc = v86_check_deadline(&firmware, deadline_after_ms(0));
    if (!rc && firmware.state == V86_RUNNING) bda_tick();
    if (rc < 0)
        v86_abort(&firmware, f, rc);
    if (!rc) {
        if (tf->vector == 13) {
            rc = v86_emulate(&firmware, f);
        } else if (tf->vector == 1 && firmware.shadow) {
            rc = v86_debug_step(&firmware, f);
        } else if (tf->vector == 3 || tf->vector == 4) {
            /* INT3/INTO are traps: saved IP already names the next insn. */
            rc = v86_reflect(&firmware, f, (uint8_t)tf->vector);
        } else if (tf->vector < 0x20 || tf->vector >= 0x30) {
            if (video_active) {
                klog("[biosvm] fullscreen_fault vector=%u cs=%04x ip=%04x address=%08x",
                    tf->vector,tf->cs,tf->eip,tf->vector==14 ? read_cr2() : 0);
                display_fullscreen_checkpoint("bios-fault",-EFAULT);
            }
            rc = v86_abort(&firmware, f, -EFAULT);
            if (tf->vector == 14)
                firmware.fault.address = read_cr2();
        }
    }
    while (rc >= 0 && firmware.state != V86_DONE) {
        capture_pending();
        rc = v86_check_deadline(&firmware, deadline_after_ms(0));
        if (rc < 0) {
            v86_abort(&firmware, f, rc);
            break;
        }
        rc = reflect_input_irq(f);
        if (rc < 0 || firmware.state != V86_HALTED)
            break;
        uint64_t wait_at = metered ? firmware_clock_us() : 0;
        kwait_wait_until(&wake, vm_woken, 0, firmware.deadline);
        if (metered) meter_off += firmware_clock_us() - wait_at;
    }
    if (metered) {
        uint64_t spent = firmware_clock_us() - meter_at;
        video_meter.off_us += meter_off;
        video_meter.monitor_us += spent > meter_off ? spent - meter_off : 0;
    }
    if (rc < 0 || firmware.state == V86_DONE) {
        frame = *f;
        cli();
        v86_leave(continuation);
    }
    if (g_need_resched) {
        uint64_t at = metered ? firmware_clock_us() : 0;
        schedule();
        if (metered) { video_meter.resched++; video_meter.off_us += firmware_clock_us() - at; }
    }
    cli();
}

static bool reserved_ram(uint32_t start, uint32_t end)
{
    for (uint32_t p = start; p < end; p += PAGE_SIZE)
        if (!pmm_is_reserved(p))
            return false;
    for (unsigned i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (e->type == CBI_E820_RAM && start >= e->base && (uint64_t)end <= e->base + e->length)
            return true;
    }
    return false;
}

static int map_firmware(void)
{
    /* boot-memory.md dedicates 10000-1FFFF physically to BIOS calls. The
     * PMM already excludes ALL low pages; no general LOW allocation exists.
     * Scratch, stack and VBE state use six pages, never allocator RAM. */
    if (!reserved_ram(BIOSVM_SCRATCH, BIOSVM_VIDEO_STATE + BIOSVM_VIDEO_STATE_SIZE))
        return init_error("scratch_reservation", -EFAULT);
    uint16_t ebda_seg, conventional_kib;
    memcpy(&ebda_seg, P2V(0x40E), 2);
    memcpy(&conventional_kib, P2V(0x413), 2);
    uint32_t ebda = (uint32_t)ebda_seg << 4;
    uint32_t lowmem = (uint32_t)conventional_kib * 1024;
    if (ebda < 0x80000 || ebda >= 0xA0000 || lowmem < 0x20000 || lowmem > ebda) {
        klog("[biosvm] step=ebda_base error=%d segment=%04x conventional_kib=%u", -EFAULT, ebda_seg, conventional_kib);
        return -EFAULT;
    }
    /* RBIL BDA 40:0E / INT15 C1: the byte is KiB, not an authority for
     * reservation. Linux arch/x86/kernel/ebda.c preserves the lowmem tail
     * without using it. Keep the whole BDA-reserved extent mapped even if
     * the byte is zero, too small, or extends into the VGA aperture. */
    uint32_t claimed_end = ebda + *(const uint8_t *)P2V(ebda) * 1024u;
    uint32_t end = 0xA0000;
    if (claimed_end != end)
        klog("[biosvm] step=ebda_size fallback=lowmem start=%08x end=%08x", lowmem, end);
    int rc = as_create(&vm_as);
    if (rc)
        return init_error("address_space", rc);
    low_pt = pmm_alloc();
    mm_claim(low_pt,1,MM_TABLE);
    if (!low_pt) {
        mm_free(vm_as.pd_phys,MM_TABLE);
        vm_as.pd_phys = 0;
        return init_error("page_table", -ENOMEM);
    }
    uint32_t *pt = P2V(low_pt), *pd = P2V(vm_as.pd_phys);
    memset(pt, 0, PAGE_SIZE);
    pd[0] = low_pt | PTE_P | PTE_W | PTE_U;
    /* Page granularity exposes 500-FFF too. These remain reserved firmware
     * state, not user/allocator data. Ordinary tasks never get this PDE. */
    uint32_t rw = PTE_P | PTE_W | PTE_U, rom = PTE_P | PTE_U | PTE_PCD | PTE_PWT;
    mappings[0] = (struct biosvm_mapping){0, PAGE_SIZE, rw};
    mappings[1] = (struct biosvm_mapping){BIOSVM_SCRATCH, BIOSVM_SCRATCH + PAGE_SIZE, rw};
    mappings[2] = (struct biosvm_mapping){BIOSVM_STACK, BIOSVM_STACK + PAGE_SIZE, rw};
    mappings[3] = (struct biosvm_mapping){PAGE_ALIGN_DOWN(lowmem), PAGE_ALIGN_UP(end), rw};
    /* f1-07b: SeaBIOS VARLOW/extra stack are reserved firmware workspace.
     * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/Kconfig
     * Only this private PDE exposes their physical identity as user RW. */
    mappings[4] = (struct biosvm_mapping){0xC0000, 0xF0000, rom | PTE_W};
    mappings[5] = (struct biosvm_mapping){0xF0000, 0x100000, rom};
    mappings[6] = (struct biosvm_mapping){BIOSVM_VIDEO_STATE,
        BIOSVM_VIDEO_STATE + BIOSVM_VIDEO_STATE_SIZE, rw};
    for (unsigned i = 0; i < BIOSVM_MAP_COUNT; i++)
        for (uint32_t p = mappings[i].start; p < mappings[i].end; p += PAGE_SIZE)
            pt[p >> 12] = p | mappings[i].flags;
    memset(P2V(BIOSVM_SCRATCH), 0, PAGE_SIZE);
    memset(P2V(BIOSVM_STACK), 0, PAGE_SIZE);
    memset(P2V(BIOSVM_VIDEO_STATE), 0, BIOSVM_VIDEO_STATE_SIZE);
    size_t stub_bytes = (size_t)(biosvm_mouse_stub_end - biosvm_mouse_stub);
    if (stub_bytes > BIOSVM_MOUSE_RING - BIOSVM_MOUSE_OFFSET)
        return init_error("mouse_stub_size", -EFAULT);
    memcpy(P2V(BIOSVM_SCRATCH + BIOSVM_MOUSE_OFFSET), biosvm_mouse_stub, stub_bytes);
    *(uint8_t *)P2V(BIOSVM_SCRATCH) = 0xF4;
    return 0;
}

/* fx-e500in: weak so fixtures without the activation owner keep the rule. */
extern bool drivers_input_handback(void) __attribute__((weak));

static int claim_input(void)
{
    static const struct { enum res_type type; uint32_t start; } wanted[] = {
        {RES_PORT, 0x60}, {RES_PORT, 0x64}, {RES_IRQ, 1}, {RES_IRQ, 12},
    };
    int handles[4] = {-1, -1, -1, -1};
    gen_t generations[4] = {0};
    /* Preflight all resources before transferring anything. Firmware IRQ
     * reservations, when published, belong to the same input parent lease.
     * registry_init currently publishes only the two port reservations;
     * absent IRQs still require a new claim, never an overlapping claim. */
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (r->state == RS_RELEASED)
            continue;
        for (unsigned n = 0; n < ARRAY_SIZE(wanted); n++) {
            uint32_t start = wanted[n].start;
            if (r->type == wanted[n].type && r->start <= start && r->end > start) {
                if (r->state != RS_FIRMWARE || r->start != start || r->end != start + 1 ||
                    r->shareable || !r->owner || strncmp(r->owner, "input", 6) || handles[n] >= 0) {
                    klog("[biosvm] step=lease_conflict error=%d owner=firmware-input type=%u start=%x end=%x handle=%u state=%u",
                         -V86_EPERM, r->type, r->start, r->end, i, r->state);
                    char owner[64];
                    unsigned j = 0;
                    if (r->owner)
                        for (; j < sizeof(owner) - 1 && r->owner[j]; j++) owner[j] = r->owner[j];
                    owner[j] = 0;
                    klog("[biosvm] step=lease_conflict held_by=%s generation=%u", owner, r->generation);
                    return -V86_EPERM;
                }
                handles[n] = (int)i;
                generations[n] = r->generation;
            }
        }
    }
    /* fx-e500in: a native-first attempt that failed released the transferred
     * port reservations (i8042 handback); only then are they claimed anew. */
    bool handback = drivers_input_handback && drivers_input_handback();
    if ((handles[0] < 0 || handles[1] < 0) && !(handback && handles[0] < 0 && handles[1] < 0))
        return init_error("input_reservations_missing", -V86_EPERM);
    for (unsigned n = 0; n < ARRAY_SIZE(wanted); n++) {
        int h = handles[n], rc;
        if (h >= 0) {
            rc = registry_claim_reserved(h, generations[n], "firmware-input");
        } else {
            uint32_t start = wanted[n].start;
            h = registry_claim(wanted[n].type, start, start + 1, "firmware-input", false);
            rc = h < 0 ? h : 0;
        }
        klog("[biosvm] step=lease_%s type=%u start=%x handle=%d old_generation=%u result=%d",
             handles[n] >= 0 ? "transfer" : "claim", wanted[n].type, wanted[n].start, h, generations[n], rc);
        if (rc)
            return rc;
        leases[lease_count].handle = h;
        leases[lease_count++].generation = registry_get(h)->generation;
        rc = registry_activate(h, registry_get(h)->generation);
        klog("[biosvm] step=lease_activate handle=%d generation=%u result=%d", h, registry_get(h)->generation, rc);
        if (rc)
            return rc;
    }
    return 0;
}

static void load_regs(const struct biosvm_regs *r)
{
    memset(&frame, 0, sizeof(frame));
    frame.tf.eax = r->eax; frame.tf.ebx = r->ebx; frame.tf.ecx = r->ecx;
    frame.tf.edx = r->edx; frame.tf.esi = r->esi; frame.tf.edi = r->edi; frame.tf.ebp = r->ebp;
    frame.ds = r->ds; frame.es = r->es; frame.fs = r->fs; frame.gs = r->gs;
    frame.tf.cs = firmware.sentinel_cs = BIOSVM_SCRATCH >> 4;
    frame.tf.eip = firmware.sentinel_ip = 0;
    frame.tf.user_ss = firmware.sentinel_ss = BIOSVM_STACK >> 4;
    frame.tf.user_esp = firmware.sentinel_sp = PAGE_SIZE;
    frame.tf.eflags = V86_VM | V86_IF | 2 | (r->flags & 0xCD5);
}

static void save_regs(struct biosvm_regs *r)
{
    r->eax = frame.tf.eax; r->ebx = frame.tf.ebx; r->ecx = frame.tf.ecx;
    r->edx = frame.tf.edx; r->esi = frame.tf.esi; r->edi = frame.tf.edi; r->ebp = frame.tf.ebp;
    r->ds = frame.ds; r->es = frame.es; r->fs = frame.fs; r->gs = frame.gs;
    r->flags = (uint16_t)((frame.tf.eflags & ~V86_IF) | (v86_vif(&firmware) ? V86_IF : 0));
}

/* fx-q3vbe: what a failed video call was waiting for. The T23 record kept
 * only 4 of 15 fault bytes (83 c2 02 f7 at C000:01BF) and no port. Each
 * call notes its first distinct ports (all of them pass video_io first,
 * virtual PIT/61h ones included); a failure logs them with the option-ROM
 * bytes around the stop (private boot log only, never a tracked file). */
#define VIDEO_PORTS 8u
static struct { uint16_t port; uint8_t width, write; uint32_t count, last; int result; } video_ports[VIDEO_PORTS];
static unsigned video_port_count, video_port_dropped;
static void video_port_note(uint16_t port, unsigned width, bool write, uint32_t value, int result)
{
    for (unsigned i = 0; i < video_port_count; i++)
        if (video_ports[i].port == port && video_ports[i].write == write) {
            video_ports[i].count++; video_ports[i].last = value; video_ports[i].width = (uint8_t)width;
            video_ports[i].result = result; return;
        }
    if (video_port_count == VIDEO_PORTS) { video_port_dropped++; return; }
    video_ports[video_port_count++] = (__typeof__(video_ports[0])){port, (uint8_t)width, write, 1, value, result};
}
static void fault_window_record(void)
{
    static const char hex[] = "0123456789abcdef";
    char text[2 * 48 + 1];
    uint32_t at = (firmware.fault.cs << 4) + firmware.fault.ip, from = at >= 16 ? at - 16 : 0;
    unsigned n = 0;
    for (; n < 48; n++) {
        const uint8_t *b = vm_memory(0, from + n, 1, false);
        if (!b) break;
        text[2 * n] = hex[*b >> 4]; text[2 * n + 1] = hex[*b & 15];
    }
    text[2 * n] = 0;
    klog("[biosvm] step=fault_window cs=%04x ip=%04x from=%05x bytes=%s",
         firmware.fault.cs, firmware.fault.ip, from, text);
}
static void video_fault_record(void)
{
    fault_window_record();
    for (unsigned i = 0; i < video_port_count; i++)
        klog("[biosvm] step=fault_port port=%04x width=%u write=%u count=%u last=%08x result=%d",
             video_ports[i].port, video_ports[i].width, video_ports[i].write, video_ports[i].count,
             video_ports[i].last, video_ports[i].result);
    klog("[biosvm] step=fault_ports distinct=%u dropped=%u", video_port_count, video_port_dropped);
}

/* fx-25: one exact record per failed call: why, where, which port, and
 * the time actually used against the caller's budget. */
static struct biosvm_failure last_failure;
static uint32_t call_budget_ms;
static const char *failure_reason(int rc)
{
    if (rc == -V86_EPERM && firmware.denied) return "port_denied";
    if (rc == -V86_ETIMEDOUT) {
        if (firmware.abort_state != V86_HALTED) return "timeout";
        bool sentinel = firmware.fault.cs == firmware.sentinel_cs &&
                        firmware.fault.ip == (uint32_t)firmware.sentinel_ip + 1;
        return sentinel ? "halted_at_sentinel" : "halted";
    }
    if (rc == -EFAULT && firmware.fault.vector == 14) return "page_fault";
    if (rc == -EFAULT && firmware.fault.vector == 13) return "emulation";
    if (rc == -EFAULT) return "cpu_fault";
    return "error";
}
static void record_failure(const struct biosvm_regs *regs, int rc, uint32_t elapsed, uint32_t ms)
{
    last_failure = (struct biosvm_failure){
        .error = rc, .function = (uint16_t)regs->eax, .interrupt = regs->interrupt, .reason = failure_reason(rc),
        .cs = (uint16_t)firmware.fault.cs, .ip = (uint16_t)firmware.fault.ip, .ss = firmware.abort_ss,
        .sp = firmware.abort_sp, .vector = (uint8_t)firmware.fault.vector,
        .port = firmware.denied ? firmware.denied_port : 0, .width = firmware.denied ? firmware.denied_width : 0,
        .write = firmware.denied && firmware.denied_write, .elapsed_ms = elapsed, .deadline_ms = ms,
        .budget_ms = call_budget_ms ? call_budget_ms : ms};
    const struct biosvm_failure *x = &last_failure;
    klog("[biosvm] step=failure int=%02x fn=%04x error=%d reason=%s cs=%04x ip=%04x ss=%04x sp=%04x vector=%u "
         "port=%04x width=%u write=%u elapsed_ms=%u deadline_ms=%u budget_ms=%u",
         x->interrupt, x->function, x->error, x->reason, x->cs, x->ip, x->ss, x->sp, x->vector,
         x->port, x->width, (unsigned)x->write, x->elapsed_ms, x->deadline_ms, x->budget_ms);
}
void biosvm_last_failure(struct biosvm_failure *out)
{
    if (out) *out = last_failure;
}
static void apm_fault_record(void);
static uint8_t pnp_stub[40];
static unsigned pnp_stub_bytes;
static int run_vm_body(struct biosvm_regs *regs, uint32_t ms, unsigned test)
{
    int entry_irq = -1;
    struct biosvm_regs input = *regs;
    uint64_t start = deadline_after_ms(0);
    if (!test && regs->interrupt == 0x16 && ((regs->eax >> 8) & 0xFF) == 0x10) {
        uint16_t head, tail;
        memcpy(&head, P2V(0x41A), 2);
        memcpy(&tail, P2V(0x41C), 2);
        if (head == tail) {
            klog("[biosvm] step=keyboard_empty int=16 function=10 error=%d", -EINVAL);
            return -EINVAL; /* recheck at execution, after mailbox scheduling */
        }
    }
    int rc = v86_begin(&firmware, deadline_after_ms(0), ms);
    if (rc) {
        log_regs("begin", "in", regs);
        return init_error("begin", rc);
    }
    bda_clock_at = v86_pit_clocks(&firmware);
    load_regs(regs);
    if (test) {
        /* Separate scripted entries: a refusal terminates that call, so the
         * deadline cannot be tested later in the same instruction stream. */
        static const uint8_t policy[] = {0xFA, 0xFB, 0x90, 0xB0, 0xFF, 0xE6, 0x21,
                                         0xB0, 0x36, 0xE6, 0x43, 0xCD, 0x1C, 0xCF};
        static const uint8_t denied[] = {0xB0, 0, 0xE6, 0x81, 0xCF};
        static const uint8_t timeout[] = {0xFA, 0xF4, 0xEB, 0xFD};
        const uint8_t *code = test==4?pnp_stub:test == 1 ? policy : test == 2 ? denied : timeout;
        unsigned size = test==4?pnp_stub_bytes:test == 1 ? sizeof(policy) : test == 2 ? sizeof(denied) : sizeof(timeout);
        memcpy(P2V(BIOSVM_SCRATCH + 0x200), code, size);
        uint8_t *stack = P2V(BIOSVM_STACK + PAGE_SIZE - 6);
        uint16_t initial[] = {0, BIOSVM_SCRATCH >> 4, 0x202};
        memcpy(stack, initial, sizeof(initial));
        frame.tf.user_esp -= 6;
        frame.tf.eip = 0x200;
    } else if (regs->interrupt) {
        rc = v86_reflect(&firmware, &frame, regs->interrupt);
    } else {
        capture_pending();
        entry_irq = v86_irq_pending(&firmware);
        rc = reflect_input_irq(&frame);
        if (!rc) {
            firmware.state = V86_DONE;
            return 0;
        }
    }
    if (rc >= 0) {
        if (!synthetic && (entry_irq == 1 || entry_irq == 12))
            delivery.entries[entry_irq == 12]++;
        uint32_t old_cr3 = read_cr3();
        arch_vme_install(0, false); /* firmware keeps its software-IF monitor */
        write_cr3(vm_as.pd_phys);
        cli();
        /* fx-biosfast: a borrowed Savage DDX call too (xddx_native_io);
         * the journal's "native" verdict stays the full-screen client's. */
        video_direct_running=(fullscreen_io || xddx_native_io) && video_active && !synthetic;
        if (video_direct_running && fullscreen_io) video_native_seen=true;
        apm_direct_running=apm_call_running && apm_native_count && !synthetic;
        biosvm_task_switch(vm_thread);
        uint64_t entered = video_meter.on ? firmware_clock_us() : 0;
        if (video_meter.on && video_direct_running) video_meter.native_seen=true;
        v86_enter(&frame, &continuation);
        cli();
        if (video_meter.on) video_meter.run_us += firmware_clock_us() - entered;
        video_direct_running=false;
        apm_direct_running=false;
        arch_io_install(0,0);
        continuation = 0;
        write_cr3(old_cr3);
        tss_set_kernel_stack((uint32_t)(uintptr_t)vm_thread->kstack + KSTACK_SIZE);
        sti();
        rc = firmware.result;
        if (!synthetic && firmware.state == V86_DONE && (entry_irq == 1 || entry_irq == 12))
            delivery.done[entry_irq == 12]++;
    }
    save_regs(regs);
    if (rc < 0) {
        uint64_t elapsed = deadline_after_ms(0) - start;
        log_regs("execute", "in", &input);
        log_regs("execute", "out", regs);
        klog("[biosvm] step=execute error=%d vector=%u cs=%04x ip=%04x address=%08x elapsed=%llu deadline_ms=%u",
             rc, firmware.fault.vector, firmware.fault.cs, firmware.fault.ip, firmware.fault.address,
             elapsed, ms);
        klog("[biosvm] step=fault bytes=%02x%02x%02x%02x count=%u state=%u",
             firmware.fault.bytes[0], firmware.fault.bytes[1], firmware.fault.bytes[2], firmware.fault.bytes[3],
             firmware.fault.count, firmware.state);
        record_failure(&input, rc, (uint32_t)elapsed, ms);
        if (video_active) video_fault_record();
        else if (apm_call_running) apm_fault_record();
    } else last_failure = (struct biosvm_failure){0};
    return rc;
}

/* fx-18: the APM BIOS's chipset window (core/apm_ports.c), installed by
 * the APM worker before its first call. Only APM calls see it. */
static struct apm_port_window apm_window;
static bool apm_window_set;
static uint16_t apm_function;
static struct biosvm_apm_io apm_io_stats;
static uint16_t apm_logged[16];
static unsigned apm_logged_count, apm_denials_logged;
int biosvm_apm_set_window(const struct apm_port_window *w)
{
    if (!w || w->count > APM_PORT_RANGES) return -EINVAL;
    /* Only the APM worker sets it, and its calls are synchronous: no APM
     * call can be reading the window while it changes. */
    uint16_t native[APM_NATIVE_PORTS];
    unsigned count = apm_port_window_native(w, native, APM_NATIVE_PORTS);
    uint32_t f = irq_save();
    apm_window = *w; apm_window_set = true;
    memcpy(apm_native, native, sizeof(native)); apm_native_count = count;
    irq_restore(f);
    klog("[apm] native count=%u port0=%04x port1=%04x reason=smi_caller_context",
         count, count > 0 ? native[0] : 0, count > 1 ? native[1] : 0);
    return 0;
}
void biosvm_apm_io_snapshot(struct biosvm_apm_io *out)
{
    if (!out) return;
    uint32_t f = irq_save(); *out = apm_io_stats; irq_restore(f);
}
/* fx-apm2: the last trapped APM port accesses of the current call, with
 * values and repeats (a polling loop shows as one entry with its count),
 * logged when the call fails, with the code bytes around CS:IP. */
#define APM_TRACE 8u
static struct { uint16_t port; uint8_t width, write, kind; int8_t verdict; uint32_t value, count; } apm_trace[APM_TRACE];
static unsigned apm_trace_head, apm_trace_total;
static void apm_trace_note(uint16_t port, unsigned width, bool write, uint32_t value, uint8_t kind, int verdict)
{
    if (apm_trace_total) {
        unsigned last = (apm_trace_head + APM_TRACE - 1) % APM_TRACE;
        if (apm_trace[last].port == port && apm_trace[last].write == write && apm_trace[last].value == value &&
            apm_trace[last].width == width && apm_trace[last].verdict == verdict) {
            apm_trace[last].count++;
            return;
        }
    }
    apm_trace[apm_trace_head] = (__typeof__(apm_trace[0])){port, (uint8_t)width, write, kind, (int8_t)verdict, value, 1};
    apm_trace_head = (apm_trace_head + 1) % APM_TRACE;
    apm_trace_total++;
}
static void apm_fault_record(void)
{
    fault_window_record();
    unsigned n = apm_trace_total < APM_TRACE ? apm_trace_total : APM_TRACE;
    for (unsigned i = 0; i < n; i++) {
        unsigned at = (apm_trace_head + APM_TRACE - n + i) % APM_TRACE;
        klog("[apm] trace fn=%04x n=%u port=%04x width=%u write=%u value=%08x count=%u kind=%s verdict=%d",
             apm_function, i, apm_trace[at].port, apm_trace[at].width, apm_trace[at].write, apm_trace[at].value,
             apm_trace[at].count, apm_port_kind_name(apm_trace[at].kind), apm_trace[at].verdict);
    }
    klog("[apm] trace fn=%04x entries=%u native=%u port0=%04x flags=%04x eax=%08x",
         apm_function, apm_trace_total, apm_native_count, apm_native_count ? apm_native[0] : 0,
         (uint16_t)frame.tf.eflags, frame.tf.eax);
}
static void apm_note(uint16_t port, unsigned width, bool write, uint8_t kind)
{
    for (unsigned i = 0; i < apm_logged_count; i++) if (apm_logged[i] == port) return;
    if (apm_logged_count == sizeof(apm_logged) / sizeof(apm_logged[0])) return;
    apm_logged[apm_logged_count++] = port;
    klog("[apm] io port=%04x width=%u write=%u fn=%04x kind=%s", port, width, (unsigned)write,
         apm_function, apm_port_kind_name(kind));
}
static uint8_t apm_cmos_upper_index;
static int apm_io(void *arg, uint16_t port, unsigned width, bool write, uint32_t *value)
{
    (void)arg;
    /* APM has no physical resource claim of its own.
     * Native i8042 ownership must not be bypassed by the firmware monitor's
     * input port rules. PIC/PIT remain virtual. CMOS data is serialized
     * through the native RTC owner; the firmware index remains private.
     * fx-18: the chipset
     * power-management window the APM BIOS needs is admitted, bounded and
     * logged; every other port stays denied. */
    if ((!input_enabled || family_disabled(BIOS_INPUT)) && (port == 0x60 || port == 0x64)) return -V86_EPERM;
    if (width == 1 && (port == 0x70 || port == 0x71)) {
        firmware.stats.io[V86_RTC]++;
        if (port == 0x70) {
            if (write) firmware.rtc_index = (uint8_t)*value;
            else *value = firmware.rtc_index;
        } else *value = fs_cmos_bios_data(firmware.rtc_index, write, (uint8_t)*value);
        return 0;
    }
    /* fx-e500vid round 2: the upper CMOS bank (72h index, 73h data) through
     * the same owner, with its own private firmware index. Compaq Armada
     * E500 boot 138: INT 15h 5300h wrote 72h (F000:72B6) and the refusal
     * quarantined APM (no battery status, no suspend). */
    if (width == 1 && (port == 0x72 || port == 0x73)) {
        firmware.stats.io[V86_RTC]++;
        if (port == 0x72) {
            if (write) apm_cmos_upper_index = (uint8_t)*value;
            else *value = apm_cmos_upper_index;
        } else *value = fs_cmos_bios_upper(apm_cmos_upper_index, write, (uint8_t)*value);
        return 0;
    }
    if (!delay_io(arg, port, width, write, value)) {
        apm_io_stats.absorbed++;
        return 0;
    }
    if (!apm_window_set) return -ENOSYS;
    uint8_t kind = APM_PORT_NONE; const char *reason = "outside_window";
    enum apm_port_verdict v = apm_port_check(&apm_window, port, width, write, *value, apm_function, &kind, &reason);
    if (kind == APM_PORT_NONE) return -ENOSYS; /* virtual devices, then the generic denial */
    /* fx-apm2: an APMC byte write that still traps (no native grant for
     * this port) is refused: a software SMI raised from the monitor would
     * save the monitor's registers, not the BIOS's request, and the SMI
     * handler would write its result into the kernel. */
    if (v == APM_PORT_ALLOW && write && apm_port_smi_command(&apm_window, port)) {
        v = APM_PORT_DENY; reason = "apmc_monitor";
    }
    if (v == APM_PORT_DENY) {
        apm_trace_note(port, width, write, *value, kind, (int)v);
        apm_io_stats.denied++; firmware.stats.disallowed_io++;
        firmware.denied = true; firmware.denied_port = port; firmware.denied_width = (uint8_t)width;
        firmware.denied_write = write;
        if (apm_denials_logged < 8) {
            apm_denials_logged++;
            klog("[apm] io denied port=%04x width=%u write=%u value=%08x fn=%04x kind=%s reason=%s",
                 port, width, (unsigned)write, *value, apm_function, apm_port_kind_name(kind), reason);
        }
        return -V86_EPERM;
    }
    apm_note(port, width, write, kind);
    if (v == APM_PORT_ABSORB) {
        apm_io_stats.absorbed++;
        if (!write) *value = width == 1 ? 0xffu : width == 2 ? 0xffffu : 0xffffffffu;
        apm_trace_note(port, width, write, *value, kind, (int)v);
        return 0;
    }
    apm_io_stats.allowed++;
    if (write) {
        apm_io_stats.writes++;
        if (width == 1) outb(port, (uint8_t)*value);
        else if (width == 2) cpu_outw(port, (uint16_t)*value);
        else outl(port, *value);
    } else *value = width == 1 ? inb(port) : width == 2 ? cpu_inw(port) : inl(port);
    apm_trace_note(port, width, write, *value, kind, (int)v);
    return 0;
}

static int pnp_io(void *arg,uint16_t port,unsigned width,bool write,uint32_t *value)
{
    if(port==0x20 || port==0x21 || port==0xa0 || port==0xa1 ||
       (port>=0x40 && port<=0x43) || port==0x61) return -ENOSYS; /* virtual PIC/PIT */
    if(port==0x80) return delay_io(arg,port,width,write,value);
    if(!fw_device_port(port,width*8u)) return -V86_EPERM;
    if(write) { if(width==1) outb(port,*value);else if(width==2) cpu_outw(port,*value);else outl(port,*value); }
    else *value=width==1?inb(port):width==2?cpu_inw(port):inl(port);
    return 0;
}
static int run_vm(struct biosvm_regs *regs, uint32_t ms, unsigned test)
{
    bool apm = regs->interrupt == 0x15 &&
               ((regs->eax >= 0x5300 && regs->eax <= 0x5310) || regs->eax == 0x5380);
    enum bios_family family = test==4?BIOS_PNP:apm ? BIOS_APM : video_active ? BIOS_VIDEO : BIOS_INPUT;
    if (family_disabled(family)) return -V86_EIO;
    if (apm && firmware.io) return -EBUSY;
    if (apm && apm_deadline_active) {
        uint64_t now = deadline_after_ms(0);
        if (deadline_passed(apm_deadline)) return -V86_ETIMEDOUT;
        apm_entered = true;   /* fx-rclick: from here the BIOS runs */
        uint64_t left = apm_deadline - now;
        if (left < ms) ms = (uint32_t)left;
    }
    uint32_t saved_limit = firmware.max_call_ms;
    if(test==4) {
        int scope=fw_device_ports_begin();if(scope) return scope;
        firmware.io=pnp_io;firmware.max_call_ms=2000;
    }
    if (apm) {
        apm_function = (uint16_t)regs->eax; firmware.io = apm_io;
        apm_call_running = true; apm_trace_head = apm_trace_total = 0;
        /* The dedicated broker admits <=2000 ms, including connect/off.
         * Scope that ceiling here; generic input keeps its 500 ms bound.
         * ms above already excludes time spent in the request queue. */
        firmware.max_call_ms = 2000;
    }
    /* v86_abort stops one execution. A healthy family may start only here,
     * after the previous worker entry returned. No hardware lease is reset. */
    if (firmware.state == V86_DISABLED) firmware.state = V86_IDLE;
    struct v86_pic saved_pic[2];
    memcpy(saved_pic, firmware.pic, sizeof(saved_pic));
    if (!firmware.io) firmware.io = delay_io;
    video_port_count = video_port_dropped = 0;
    int e = run_vm_body(regs, ms, test);
    if (firmware.io == delay_io) firmware.io = 0;
    if (firmware.state == V86_DISABLED && !synthetic) {
        bool running = e == -V86_ETIMEDOUT && firmware.abort_state != V86_HALTED;
        if (family == BIOS_VIDEO && running && !video_recovering && video_recoveries < VIDEO_RECOVERIES) {
            video_recovering = true; video_recoveries++;
            klog("[biosvm] step=video_recovery state=armed reason=%s count=%u budget=%u",
                 failure_reason(e), video_recoveries, VIDEO_RECOVERIES);
        } else {
            if (family == BIOS_VIDEO && video_recovering) {
                klog("[biosvm] step=video_recovery state=failed reason=%s", failure_reason(e));
                video_recovering = false;
            }
            quarantine_family(family, failure_reason(e));
        }
        if (family != BIOS_INPUT) {
            /* Discard a failed service's virtual masks/in-service state;
             * preserve queued IRQ edges for the healthy input family. */
            for (unsigned i = 0; i < 2; i++) {
                saved_pic[i].irr |= firmware.pic[i].irr;
                firmware.pic[i] = saved_pic[i];
            }
        }
    }
    if (apm) { firmware.io = 0; firmware.max_call_ms = saved_limit; apm_call_running = false; }
    if(test==4) { firmware.io=0;firmware.max_call_ms=saved_limit;fw_device_ports_end(!e); }
    return e;
}

static bool input_irq_pending(void)
{
    /* capture_pending transfers edges into the virtual PIC. At an ISR's
     * IRET to the sentinel another line can still be waiting there, even
     * though the physical mailbox is empty. Honor IMR/ISR/cascade priority;
     * checking raw IRR would spin forever on a firmware-masked request.
     * SeaBIOS rel-1.16.3 src/hw/ps2port.c: handle_09/74 issue virtual EOIs. */
    return pending_irqs || v86_irq_pending(&firmware) >= 0;
}

static bool worker_ready(void *arg)
{
    (void)arg;
    return request_pending || (input_enabled && !input_power_paused && !family_disabled(BIOS_INPUT) && !synthetic && input_irq_pending());
}

static void worker_main(void *arg)
{
    (void)arg;
    uint64_t poll = deadline_after_ms(10);
    for (;;) {
        bool input_irq = false;
        uint64_t reflected = firmware.stats.reflected_irqs;
        if (request_pending) {
            request_result = run_vm(&request_regs, request_ms, request_test);
            request_pending = false;
            request_done = true;
            kwait_wake_all(&completion);
        }
        uint32_t input_flags=irq_save();
        bool input_turn=input_enabled && !input_power_paused && !family_disabled(BIOS_INPUT) && !synthetic;
        input_power_running=input_turn;irq_restore(input_flags);
        if (input_turn && input_irq_pending()) {
            struct biosvm_regs r = {0};
            run_vm(&r, 100, 0);
            input_irq = true;
        }
        input_irq |= firmware.stats.reflected_irqs != reflected;
        if (input_turn && input_service && (input_irq || deadline_passed(poll))) {
            input_service();
            notify_input();
            poll = deadline_after_ms(10);
        }
        __atomic_store_n(&input_power_running,false,__ATOMIC_RELEASE);
        if (deadline_passed(poll))
            poll = deadline_after_ms(10);
        /* Bound each batch to one standalone reflection. Even a stream of
         * individually short ISRs must let lower priorities run. Firmware
         * calls retain their own deadline; backlog blocks for one tick. */
        if (input_enabled && !input_power_paused && !family_disabled(BIOS_INPUT) && !synthetic && input_irq_pending()) {
            delivery.budget_yields++;
            task_sleep_ms(1);
        }
        /* fx-doomwin: the 10 ms poll serves the firmware input service
         * only. A worker without it (native PS/2/USB input; trial 6c3b7800:
         * "[input] ... firmware=0") waits for a request, whose submit wakes
         * it, instead of 100 empty P_DEVICE turns a second. */
        bool polling = !family_disabled(BIOS_INPUT) && ((input_enabled && !input_power_paused) || synthetic);
        kwait_wait_until(&wake, worker_ready, 0, polling ? poll : deadline_after_ms(1000));
    }
}

static int biosvm_init_for(bool input)
{
    if (quarantined)
        return init_error("already_quarantined", -V86_EIO);
    if (initialized)
        return input && !input_enabled ? -V86_EPERM : 0;
    if (!g_current || !(read_eflags() & V86_IF))
        return init_error("thread_context", -V86_EPERM);
    if (input && !drivers_input_firmware())
        return init_error("input_policy", -V86_EPERM);
    if (read_cr4() & 2)
        return init_error("vme_pvi", -V86_EPERM); /* no alternate VME/PVI monitor path */
    const struct v86_ops ops = {vm_memory, vm_in, vm_out, 0};
    v86_init(&firmware, &ops);
    firmware.qemu_pmtimer = !!(g_boot.flags & CBI_F_SMBIOS_QEMU);
    firmware.clock_us = firmware_clock_us;
    firmware.interrupt = video_int_observer; /* fx-biosfast: observes only */
    int rc = map_firmware();
    if (rc)
        goto failed;
    vm_thread = task_create_kernel("bios-input", worker_main, 0, P_DEVICE);
    if (!vm_thread) {
        rc = init_error("worker_create", -ENOMEM);
        goto failed;
    }
    kmutex_init(&request_mutex);
    if (input) {
        rc = claim_input();
        if (rc) goto failed;
    }
    kwait_init(&wake);
    kwait_init(&completion);
    uint32_t f = irq_save();
    initialized = true;
    input_enabled = input;
    if (input) { irq_set_handler(1, irq_input); irq_set_handler(12, irq_input); }
    task_start(vm_thread);
    if (input) { pic_unmask(1); pic_unmask(12); }
    irq_restore(f);
    klog("[biosvm] step=ready leases=%u qemu_pmtimer=%u", lease_count, firmware.qemu_pmtimer);
    return 0;
failed:
    /* No firmware ran. Free only privately allocated pages, not borrowed
     * IVT/BDA/ROM. Failed lease transfers stay quarantined. */
    if (lease_count)
        quarantine();
    if (vm_thread) {
        task_kill(vm_thread, rc);
        task_reap(vm_thread);
        vm_thread = 0;
    }
    if (low_pt)
        mm_free(low_pt,MM_TABLE);
    if (vm_as.pd_phys)
        mm_free(vm_as.pd_phys,MM_TABLE);
    low_pt = vm_as.pd_phys = 0;
    return rc;
}

int biosvm_init(void)
{
    if (family_disabled(BIOS_INPUT)) return init_error("input_quarantined", -V86_EIO);
    return biosvm_init_for(true);
}

int biosvm_apm_call(struct biosvm_regs *regs, uint32_t ms)
{
    if (!regs || !ms || ms > 2000) return -EINVAL;
    uint32_t fn = regs->eax;
    if (regs->interrupt != 0x15 ||
        !((fn >= 0x5300 && fn <= 0x5310) || fn == 0x5380) ||
        fn == 0x5302 || fn == 0x5303 ||
        (fn == 0x5380 && ((regs->ebx >> 8) & 0xff) != 0x7f)) return -V86_EPERM;
    if (!g_current || !(read_eflags() & V86_IF)) return -V86_EPERM;
    uint64_t end = deadline_after_ms(ms);
    int e = biosvm_init_for(drivers_input_firmware());
    if (e) return e;
    if (g_current == vm_thread) return -EBUSY;
    if (!kmutex_lock_until(&request_mutex, end)) return -EAGAIN;   /* fx-rclick: nothing ran */
    if (family_disabled(BIOS_APM)) e = -V86_EIO;
    /* Quarantined video leases stay pinned, but their returned worker is
     * no longer an active video transaction and must not block APM.
     * fx-rclick: a busy broker or an expired wait ran nothing: -EAGAIN. */
    else if (((video_claimed || fullscreen_video) && !family_disabled(BIOS_VIDEO)) || firmware.io) e = -EAGAIN;
    else if (deadline_passed(end)) e = -EAGAIN;
    else {
        /* The worker subtracts queue time before entering V86. Expired
         * requests never execute; live faults/timeouts retain quarantine. */
        apm_deadline = end;
        apm_deadline_active = true;
        apm_entered = false;
        call_budget_ms = ms;
        e = submit(regs, ms, 0);
        call_budget_ms = 0;
        apm_deadline_active = false;
        if (e == -V86_ETIMEDOUT && !apm_entered) e = -EAGAIN;
    }
    kmutex_unlock(&request_mutex);
    return e;
}

/* fx-brightset: a native firmware trigger (the ThinkPad \CMOS SMI through
 * port 0B2h) with no BIOS VM request in flight. Every V86 firmware call
 * (APM, which issues its own 0B2h SMIs through the admitted port window,
 * video, input) runs whole under request_mutex, so holding it means no
 * firmware code is between its own port writes. Before the first
 * initialization no V86 code can have run: interrupts off for fn instead. */
int biosvm_firmware_exclusive(int (*fn)(void *), void *arg, uint32_t ms)
{
    if (!fn || !ms || ms > 2000) return -EINVAL;
    if (vm_thread && g_current == vm_thread) return -EBUSY;
    uint32_t f = irq_save();
    if (!initialized) { int r = fn(arg); irq_restore(f); return r; }
    irq_restore(f);
    if (!kmutex_lock_until(&request_mutex, deadline_after_ms(ms))) return -EAGAIN;
    int r = fn(arg);
    kmutex_unlock(&request_mutex);
    return r;
}

int biosvm_apm_probe(struct biosvm_regs *out)
{
    if (!out) return -EINVAL;
    *out = (struct biosvm_regs){.interrupt = 0x15, .eax = 0x5300};
    return biosvm_apm_call(out, 100);
}

/* PnP BIOS 1.0A 4.1-4.3: real-mode far call, word arguments in C order,
 * BIOS AX status, caller removes arguments. Reuse the reserved real-mode
 * video work area only while request_mutex excludes every video sequence,
 * and restore its bytes before releasing the broker. */
int biosvm_pnp_call(const struct pnpbios_entry *entry,unsigned function,uint8_t *node,uint8_t *buffer,unsigned bytes,bool current)
{
    if(!entry || !buffer || function>4 || (!node && (function==1 || function==2)) ||
       (!function && bytes<4) || (function>=3 && bytes<2)) return -EINVAL;
    uint32_t address=(uint32_t)entry->segment*16u+entry->offset;
    if(address<0xc0000 || address>=0x100000 || !g_current || !(read_eflags()&V86_IF)) return -V86_EPERM;
    if(bytes>BIOSVM_VIDEO_STATE_SIZE) return -ENOMEM;
    int e=biosvm_init_for(drivers_input_firmware());if(e) return e;
    if(g_current==vm_thread || synthetic) return -EBUSY;
    if(!kmutex_lock_until(&request_mutex,deadline_after_ms(2000))) return -EAGAIN;
    if(family_disabled(BIOS_PNP) || firmware.io || video_claimed || fullscreen_video) { kmutex_unlock(&request_mutex);return -EBUSY; }
    uint8_t *saved=kpages_alloc_owner(BIOSVM_VIDEO_STATE_SIZE,MM_NET);
    if(!saved) { kmutex_unlock(&request_mutex);return -ENOMEM; }
    memcpy(saved,P2V(BIOSVM_VIDEO_STATE),BIOSVM_VIDEO_STATE_SIZE);
    memset(P2V(BIOSVM_VIDEO_STATE),0,BIOSVM_VIDEO_STATE_SIZE);
    if(function==2) memcpy(P2V(BIOSVM_VIDEO_STATE),buffer,bytes);
    uint16_t *value=P2V(BIOSVM_SCRATCH+0x600);value[0]=node?*node:0;value[1]=0;
    uint16_t args[7];unsigned words;
    if(!function) {
        uint16_t init[]={0,0x600,BIOSVM_SCRATCH>>4,0x602,BIOSVM_SCRATCH>>4,entry->data_segment};
        memcpy(args,init,sizeof(init));words=6;
    } else if(function==1) {
        uint16_t init[]={1,0x600,BIOSVM_SCRATCH>>4,0,BIOSVM_VIDEO_STATE>>4,current?1u:2u,entry->data_segment};
        memcpy(args,init,sizeof(init));words=7;
    } else if(function==2) {
        uint16_t init[]={2,*node,0,BIOSVM_VIDEO_STATE>>4,current?1u:2u,entry->data_segment};
        memcpy(args,init,sizeof(init));words=6;
    } else if(function==3) {
        uint16_t init[]={3,0x600,BIOSVM_SCRATCH>>4,entry->data_segment};
        memcpy(args,init,sizeof(init));words=4;
        value[0]=0xffff; /* AX may report event 4's reason while the message is valid. */
    } else {
        uint16_t message=(uint16_t)buffer[0]|((uint16_t)buffer[1]<<8);
        uint16_t init[]={4,message,entry->data_segment};
        memcpy(args,init,sizeof(init));words=3;
    }
    unsigned at=0;
    for(unsigned i=words;i--;) { pnp_stub[at++]=0x68;memcpy(pnp_stub+at,&args[i],2);at+=2; }
    pnp_stub[at++]=0x9a;memcpy(pnp_stub+at,&entry->offset,2);at+=2;memcpy(pnp_stub+at,&entry->segment,2);at+=2;
    pnp_stub[at++]=0x83;pnp_stub[at++]=0xc4;pnp_stub[at++]=(uint8_t)(words*2);pnp_stub[at++]=0xcf;pnp_stub_bytes=at;
    struct biosvm_regs regs={.ds=entry->data_segment};
    e=submit(&regs,2000,4);
    if(!e) {
        e=(int)(regs.eax&65535u);
        if(function==3) memcpy(buffer,value,2);
        if(!e) {
            if(!function) memcpy(buffer,value,4);
            else if(function==1) { *node=(uint8_t)value[0];memcpy(buffer,P2V(BIOSVM_VIDEO_STATE),bytes); }
        }
    }
    memcpy(P2V(BIOSVM_VIDEO_STATE),saved,BIOSVM_VIDEO_STATE_SIZE);
    kpages_free_owner(saved,BIOSVM_VIDEO_STATE_SIZE,MM_NET);
    kmutex_unlock(&request_mutex);return e;
}

static bool input_fallback_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    /* No PS/2 DMA. Detached software producers cannot access the ports;
     * native init performs its existing inhibit/drain before replies. */
    return !input_enabled && !continuation && !request_pending;
}

int biosvm_input_fallback(void)
{
    if (!g_current || !(read_eflags() & V86_IF)) return -EINVAL;
    if (!lease_count) return 0;       /* mapping/preflight failed before ownership */
    kmutex_lock(&request_mutex);
    uint32_t f = irq_save();
    input_enabled = false;
    irq_set_handler(1, 0);
    irq_set_handler(12, 0);
    input_service = 0;
    input_observer = 0;
    input_wait = 0;
    pending_irqs = 0;
    bool busy = continuation || request_pending;
    if (!busy) {
        firmware.pic[0].irr = firmware.pic[0].isr = 0;
        firmware.pic[1].irr = firmware.pic[1].isr = 0;
    }
    irq_restore(f);
    int rc = family_disabled(BIOS_INPUT) ? -V86_EIO : busy ? -EBUSY : 0;
    for (unsigned i = 0; !rc && i < lease_count; i++)
        rc = registry_quiesce(leases[i].handle, leases[i].generation, input_fallback_idle);
    for (unsigned i = 0; !rc && i < lease_count; i++)
        rc = registry_release(leases[i].handle, leases[i].generation);
    if (!rc) lease_count = 0;
    else quarantine_family(BIOS_INPUT, "input_lease_transfer");
    kmutex_unlock(&request_mutex);
    klog("[biosvm] step=input_fallback error=%d leases=%u", rc, lease_count);
    return rc;
}

static bool finished(void *arg)
{
    (void)arg;
    return request_done;
}

static int submit(struct biosvm_regs *regs, uint32_t ms, unsigned test)
{
    request_regs = *regs;
    request_ms = ms;
    request_test = test;
    request_done = false;
    request_pending = true;
    kwait_wake_all(&wake);
    /* Register storage is pinned in the mailbox. Only the worker publishes
     * completion, including timeout; no pointer to a caller stack survives. */
    while (!kwait_wait_until(&completion, finished, 0, deadline_after_ms(1000)))
        ;
    *regs = request_regs;
    if (video_active) (void)video_cfg_check(); /* combined round, VID-4 */
    return request_result;
}

static int reject_call(const char *step, const struct biosvm_regs *regs, int rc)
{
    if (regs)
        log_regs(step, "in", regs);
    klog("[biosvm] step=%s error=%d state=%u quarantined=%u", step, rc, firmware.state, quarantined);
    return rc;
}

int biosvm_call(struct biosvm_regs *regs, uint32_t deadline_ms)
{
    if (!initialized || family_disabled(BIOS_INPUT))
        return reject_call("call_disabled", regs, -V86_EIO);
    if (!regs || !g_current || !(read_eflags() & V86_IF) || !deadline_ms)
        return reject_call("call_context", regs, -EINVAL);
    uint8_t ah = regs->eax >> 8;
    bool keyboard = regs->interrupt == 0x16 && (ah == 0x10 || ah == 0x11);
    bool mouse = regs->interrupt == 0x15 && ah == 0xC2 && (regs->eax & 0xFF) <= 7;
    if (!input_enabled || (!keyboard && !mouse) || deadline_ms > (mouse ? 500u : 100u))
        return reject_call("call_policy", regs, -V86_EPERM);
    if (g_current != vm_thread)
        kmutex_lock(&request_mutex);
    int rc;
    if (family_disabled(BIOS_INPUT)) {
        rc = reject_call("call_quarantined", regs, -V86_EIO);
        goto done;
    }
    if (keyboard && ah == 0x10) {
        /* AH=10 is intrinsically blocking. The serialized sole consumer
         * may use it only while the real BDA has a queued word. */
        uint16_t head, tail;
        memcpy(&head, P2V(0x41A), 2);
        memcpy(&tail, P2V(0x41C), 2);
        if (head == tail) {
            rc = reject_call("call_keyboard_empty", regs, -EINVAL);
            goto done;
        }
    }
    if (g_current == vm_thread)
        return run_vm(regs, deadline_ms, 0);
    rc = submit(regs, deadline_ms, 0);
done:
    if (g_current != vm_thread)
        kmutex_unlock(&request_mutex);
    return rc;
}

enum biosvm_backend biosvm_backend_state(void)
{
    return family_disabled(BIOS_INPUT) ? BIOSVM_DISABLED_BACKEND :
           initialized ? BIOSVM_READY : BIOSVM_OFF;
}

void biosvm_stats(struct v86_stats *out)
{
    uint32_t f = irq_save();
    *out = firmware.stats;
    irq_restore(f);
}

int biosvm_set_rtc_cache(const uint8_t values[128])
{
    if (!initialized || !values || continuation)
        return -EINVAL;
    memcpy(firmware.rtc, values, 128);
    firmware.rtc_valid = true;
    return 0;
}

void biosvm_set_input_service(void (*service)(void)) { input_service = service; }

void biosvm_set_input_wait(struct kwait *wait) { input_wait = wait; }

uint64_t biosvm_input_reflections(void)
{
    uint32_t f = irq_save();
    uint64_t count = input_reflections;
    irq_restore(f);
    return count;
}

void biosvm_account_irq(unsigned irq, bool eoi, bool handled)
{
    if (irq != 1 && irq != 12) return;
    unsigned slot = irq == 12;
    if (eoi) delivery.eois[slot]++;
    else {
        delivery.arrivals[slot]++;
        if (handled) delivery.dispatched[slot]++;
    }
}

void biosvm_input_snapshot(struct biosvm_input_diag *out)
{
    uint32_t f = irq_save();
    *out = delivery;
    out->pending = pending_irqs;
    out->state = firmware.state;
    out->active = continuation != 0;
    out->disabled = family_disabled(BIOS_INPUT);
    for (unsigned i = 0; i < 2; i++) {
        out->imr[i] = firmware.pic[i].imr;
        out->irr[i] = firmware.pic[i].irr;
        out->isr[i] = firmware.pic[i].isr;
        out->base[i] = firmware.pic[i].base;
    }
    out->physical_imr[0] = inb(0x21);
    out->physical_imr[1] = inb(0xA1);
    if (initialized) {
        out->bda_head = *(volatile uint16_t *)P2V(0x41A);
        out->bda_tail = *(volatile uint16_t *)P2V(0x41C);
        volatile struct biosvm_mouse_ring *r = P2V(BIOSVM_SCRATCH + BIOSVM_MOUSE_RING);
        out->mouse_head = r->head; out->mouse_tail = r->tail; out->mouse_lost = r->lost;
    }
    irq_restore(f);
}

bool biosvm_keyboard_pending(void)
{
    if (!initialized || family_disabled(BIOS_INPUT)) return false;
    /* Same borrowed physical BDA page as run_vm, with volatile loads because
     * the firmware producer writes it outside the C abstract machine. */
    volatile uint16_t *head = P2V(0x41A), *tail = P2V(0x41C);
    return *head != *tail;
}

bool biosvm_mouse_pending(void)
{
    if (!initialized || family_disabled(BIOS_INPUT)) return false;
    volatile struct biosvm_mouse_ring *r = P2V(BIOSVM_SCRATCH + BIOSVM_MOUSE_RING);
    return r->head != r->tail || r->lost != mouse_lost ||
           r->head >= BIOSVM_MOUSE_CAP || r->tail >= BIOSVM_MOUSE_CAP;
}

void biosvm_set_input_observer(void (*observer)(uint8_t status, uint8_t byte, bool keyboard_irq))
{
    input_observer = observer;
}

static bool check_mappings(struct biosvm_selftest_report *r)
{
    memcpy(r->mappings, mappings, sizeof(mappings));
    const uint32_t *pd = P2V(vm_as.pd_phys);
    if ((pd[0] & ~0x20u) != (low_pt | PTE_P | PTE_U | PTE_W))
        return false;
    const uint32_t *pt = P2V(low_pt);
    for (unsigned page = 0; page < 1024; page++) {
        uint32_t address = page * PAGE_SIZE, expected = 0;
        for (unsigned i = 0; i < BIOSVM_MAP_COUNT; i++)
            if (address >= mappings[i].start && address < mappings[i].end)
                expected = address | mappings[i].flags;
        /* Hardware sets accessed/dirty; neither changes the permissions. */
        if ((pt[page] & ~0x60u) != expected)
            return false;
    }
    return true;
}

unsigned biosvm_mouse_packets(uint8_t (*out)[3], unsigned max, unsigned *lost)
{
    if (!initialized || g_current != vm_thread)
        return 0;
    volatile struct biosvm_mouse_ring *r = P2V(BIOSVM_SCRATCH + BIOSVM_MOUSE_RING);
    unsigned n = 0;
    *lost = (uint16_t)(r->lost - mouse_lost);
    mouse_lost = r->lost;
    if (r->head >= BIOSVM_MOUSE_CAP || r->tail >= BIOSVM_MOUSE_CAP) {
        (*lost)++;
        r->head = r->tail = 0;
        return 0;
    }
    while (n < max && r->tail != r->head) {
        unsigned t = r->tail;
        for (unsigned i = 0; i < 3; i++)
            out[n][i] = r->packets[t][i];
        n++;
        r->tail = (t + 1) % BIOSVM_MOUSE_CAP;
    }
    return n;
}

static bool test_selected(void)
{
    static const char selector[] = "f1:input-fault ";
    return (g_boot.flags & (CBI_F_SMBIOS_QEMU | CBI_F_TEST_REQUEST | CBI_F_INPUT_FORCED)) ==
           (CBI_F_SMBIOS_QEMU | CBI_F_TEST_REQUEST | CBI_F_INPUT_FORCED) &&
           g_boot.test_request_len >= sizeof(selector) - 1 &&
           !strncmp(g_boot.test_request, selector, sizeof(selector) - 1);
}

int biosvm_reset_for_test(void)
{
    if (!test_selected() || !synthetic || quarantined || continuation || request_pending)
        return -V86_EPERM;
    firmware.state = V86_IDLE;
    firmware.result = 0;
    return 0;
}

static uint8_t pit_status(void)
{
    /* 8254 read-back STATUS only: output/count changes are not configuration
     * changes. Command E2 latches channel 0 status without reprogramming it. */
    uint32_t f = irq_save();
    outb(0x43, 0xE2);
    uint8_t status = inb(0x40) & 0x3F;
    irq_restore(f);
    return status;
}

int biosvm_selftest(struct biosvm_selftest_report *r)
{
    if (!r || !test_selected() || !initialized || quarantined || g_current == vm_thread)
        return -V86_EPERM;
    kmutex_lock(&request_mutex);
    memset(r, 0, sizeof(*r));
    r->mappings_ok = check_mappings(r);
    /* Synthetic code never consumes the controller or calls real firmware.
     * INT1C temporarily targets a private IRET; restore the physical IVT.
     * No registry reset is involved; production faults still quarantine. */
    synthetic = true;
    uint32_t old_vector;
    memcpy(&old_vector, P2V(0x1C * 4), 4);
    uint32_t vector = ((BIOSVM_SCRATCH >> 4) << 16) | 0x300;
    *(uint8_t *)P2V(BIOSVM_SCRATCH + 0x300) = 0xCF;
    memcpy(P2V(0x1C * 4), &vector, 4);
    struct v86_pic saved_pic[2];
    memcpy(saved_pic, firmware.pic, sizeof(saved_pic));
    firmware.pic[0].imr = firmware.pic[1].imr = 0xFF;
    r->pic_before[0] = inb(0x21); r->pic_before[1] = inb(0xA1);
    r->pit_before = pit_status();
    uint64_t denied = firmware.stats.disallowed_io, timeouts = firmware.stats.timeouts;
    struct biosvm_regs regs = {0};
    r->policy_result = submit(&regs, 100, 1);
    r->denied_result = submit(&regs, 100, 2);
    biosvm_reset_for_test();
    r->timeout_result = submit(&regs, 10, 3);
    r->disabled = firmware.state == V86_DISABLED;
    r->later_result = biosvm_call(&regs, 100);
    r->disallowed = (uint32_t)(firmware.stats.disallowed_io - denied);
    r->timeouts = (uint32_t)(firmware.stats.timeouts - timeouts);
    r->pic_after[0] = inb(0x21); r->pic_after[1] = inb(0xA1);
    r->pit_after = pit_status();
    r->pic_unchanged = !memcmp(r->pic_before, r->pic_after, 2);
    r->pit_unchanged = r->pit_before == r->pit_after;
    biosvm_reset_for_test();
    memcpy(firmware.pic, saved_pic, sizeof(saved_pic));
    memcpy(P2V(0x1C * 4), &old_vector, 4);
    synthetic = false;
    kmutex_unlock(&request_mutex);
    return !r->policy_result && r->denied_result == -V86_EPERM &&
           r->timeout_result == -V86_ETIMEDOUT && r->later_result == -V86_EIO &&
           r->pic_unchanged && r->pit_unchanged && r->disabled && r->mappings_ok &&
           r->disallowed == 1 && r->timeouts == 1 ? 0 : -EFAULT;
}

/* PCI configuration mechanism #1 (PCI Local Bus Specification 3.0,
 * 3.2.2.3.2), one cycle with interrupts off as the kernel's other users
 * do it (core/pci_rom.c config_read). */
static uint32_t video_cfg_read(uint8_t bus, uint8_t dev, uint8_t fn, unsigned reg)
{
    uint32_t f = irq_save();
    outl(0xCF8, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)dev << 11 | (uint32_t)fn << 8 | (reg & 0xFCu));
    uint32_t value = inl(0xCFC);
    irq_restore(f);
    return value;
}
/* Every PCI-PCI bridge between the function and the host forwards the
 * legacy VGA ranges (Bridge Control bit 3, VGA Enable; PCI-to-PCI Bridge
 * Architecture Specification 1.2, 3.2.5.18). */
static bool video_vga_routed(const struct pci_func *p)
{
    unsigned bus = p->bus;
    for (unsigned depth = 0; bus; depth++) {
        if (depth == 8) return false;
        const struct pci_func *parent = 0;
        for (unsigned i = 0; i < pci_count(); i++) {
            const struct pci_func *b = pci_get(i);
            if (!b || b->vendor == 0xffff || (b->header_type & 0x7f) != 1) continue;
            if (((video_cfg_read(b->bus, b->dev, b->fn, 0x18) >> 8) & 255u) == bus) { parent = b; break; }
        }
        if (!parent || parent->bus >= bus) return false;
        uint32_t control = video_cfg_read(parent->bus, parent->dev, parent->fn, 0x3C);
        if (control == UINT32_MAX || !(control & (8u << 16))) return false;
        bus = parent->bus;
    }
    return true;
}
static bool video_framebuffer_bar(const struct pci_func *p)
{
    if (!g_boot.fb_phys || (g_boot.flags & CBI_F_TEXT_MODE)) return false;
    for (unsigned b = 0; b < 6; b++) {
        uint32_t bytes = pci_bar_bytes(p, b), flags = pci_bar_flags(p, b), base = p->bar[b] & ~15u;
        if (!bytes || !(flags & PCI_RES_MEM) || (flags & (PCI_RES_DISABLED | PCI_RES_UNSET)) || (p->bar[b] & 1u)) continue;
        if (base && g_boot.fb_phys >= base && (uint64_t)g_boot.fb_phys < (uint64_t)base + bytes) return true;
    }
    return false;
}
/* fx-e500vid: the adapter the video BIOS at C0000h belongs to, among the PCI
 * VGA-compatible functions (class 03h subclass 00h, normal header) that
 * decode I/O. One: that one. Round 2 (lead decision: follow the boot card,
 * never refuse every port): with several, the boot VGA device as Linux's
 * VGA arbiter picks it (drivers/pci/vgaarb.c v6.1 vga_is_boot_device): the
 * firmware framebuffer's device first (vga_is_firmware_default: the boot
 * framebuffer, here the loader's VBE linear frame buffer set by this BIOS,
 * lies in one of its memory BARs), else the first legacy VGA device (I/O
 * and memory decode on, every bridge above it with VGA Enable). None of
 * them: no card is the BIOS's (no adapter BAR, no configuration cycles);
 * the unclaimed-port rule still applies. */
static const struct pci_func *video_adapter(unsigned *candidates, const char **how)
{
    const struct pci_func *only = 0, *legacy = 0, *firmware_fb = 0;
    unsigned n = 0, fb = 0;
    *how = "none";
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (!p || p->vendor == 0xffff || p->class_code != 3 || p->subclass != 0 ||
            (p->header_type & 0x7f) || !(p->command & 1u)) continue;
        only = p; n++;
    }
    *candidates = n;
    if (n == 1) { *how = "unique"; return only; }
    if (!n) return 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (!p || p->vendor == 0xffff || p->class_code != 3 || p->subclass != 0 ||
            (p->header_type & 0x7f) || !(p->command & 1u)) continue;
        if (video_framebuffer_bar(p)) { firmware_fb = p; fb++; }
        if (!legacy && (p->command & 3u) == 3u && video_vga_routed(p)) legacy = p;
    }
    if (fb == 1) { *how = "firmware_fb"; return firmware_fb; }
    if (legacy) { *how = "legacy_vga"; return legacy; }
    return 0;
}
static bool vga_range_overlap(uint32_t first, uint32_t end)
{
    return (first < CIUKI_VGA_MONO_END && end > CIUKI_VGA_MONO_FIRST) ||
           (first < CIUKI_VGA_COLOR_END && end > CIUKI_VGA_COLOR_FIRST) || (first < 0x1D2 && end > 0x1CE);
}
/* Each I/O BAR the registry sized (Linux __pci_read_base: IORESOURCE_IO,
 * neither disabled nor unset), exactly its decoded extent, above the
 * motherboard range 0-FFh and away from the VGA ranges. A BAR another
 * owner still holds (an accelerator's application-mode lease) is skipped:
 * the BIOS then faults on it exactly as before, the family is not touched.
 * An activation failure is a registry fault, quarantined like the VGA. */
static void video_power_capture(void);
static int claim_video_bars(void)
{
    video_bar_count = 0;
    video_free_count = 0;
    video_card.valid = false;
    video_cfg_addr = 0; video_cfg_logged = 0;
    video_power_capture(); /* combined round, VID-3 */
    unsigned candidates = 0;
    const char *how;
    const struct pci_func *p = video_adapter(&candidates, &how);
    if (!p) {
        if (candidates > 1) klog("[biosvm] step=adapter_io adapters=%u result=ambiguous", candidates);
        return 0;
    }
    video_card.bus = p->bus; video_card.dev = p->dev; video_card.fn = p->fn; video_card.valid = true;
    video_cfg_snapshot(); /* combined round, VID-4 */
    if (candidates > 1)
        klog("[biosvm] step=adapter_io adapters=%u bdf=%02x:%02x.%u id=%04x:%04x result=boot_card how=%s",
             candidates, p->bus, p->dev, p->fn, p->vendor, p->device, how);
    for (unsigned b = 0; b < 6; b++) {
        uint32_t flags = pci_bar_flags(p, b), bytes = pci_bar_bytes(p, b), base = p->bar[b] & ~3u;
        if (!(flags & PCI_RES_IO) || (flags & (PCI_RES_DISABLED | PCI_RES_UNSET)) || !(p->bar[b] & 1u) || !bytes || !base)
            continue;
        uint32_t end = base + bytes;
        const char *why = 0;
        int h = -1;
        if (base < 0x100 || end > 0x10000 || end <= base) why = "range";
        else if (vga_range_overlap(base, end)) why = "vga_overlap";
        else if (video_bar_count == VIDEO_BAR_RANGES || video_lease_count == ARRAY_SIZE(video_leases)) why = "limit";
        else if ((h = registry_claim(RES_PORT, base, end, "firmware-video", false)) < 0) why = "busy";
        if (!why) {
            gen_t gen = registry_get((unsigned)h)->generation;
            video_leases[video_lease_count].handle = h;
            video_leases[video_lease_count++].generation = gen;
            if (registry_activate(h, gen)) { quarantine_family(BIOS_VIDEO, "video_lease_claim"); return -V86_EIO; }
            video_bars[video_bar_count++] = (struct arch_io_range){base, end};
        }
        klog("[biosvm] step=adapter_io bdf=%02x:%02x.%u id=%04x:%04x bar=%u port=%04x-%04x result=%s",
             p->bus, p->dev, p->fn, p->vendor, p->device, b, base, end - 1, why ? why : "leased");
    }
    return 0;
}
/* Runtime video gets exclusive leases only after fbdev stops acceleration.
 * Release after the serialized call and temporary aperture are inactive;
 * other devices' BAR and chipset I/O stays denied (fx-e500vid: the
 * adapter's own I/O BARs are leased, claim_video_bars).
 * QEMU std VGA uses Bochs DISPI index/data words at 1CEh/1CFh. */
/* fx-chromerec Part 9 (review r6 finding 5): the DISPI test claim_video
 * uses, split out so the VGA guard checks the same ranges it claims. */
static bool dispi_present(void)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->class_code == 3 && p->vendor == 0x1234 && p->device == 0x1111 &&
            (g_boot.flags & CBI_F_SMBIOS_QEMU)) return true;
    }
    return false;
}
static int claim_video(void)
{
    if (video_claimed) return 0;
    if (dispi_present()) video_dispi = true;
    /* VGA I/O as two ranges (Windows assignment): 3BCh-3BFh is a parallel port. */
    const enum res_type types[] = {RES_PORT, RES_PORT, RES_MMIO, RES_PORT};
    const uint32_t start[] = {CIUKI_VGA_MONO_FIRST, CIUKI_VGA_COLOR_FIRST, 0xA0000, 0x1CE};
    const uint32_t end[] = {CIUKI_VGA_MONO_END, CIUKI_VGA_COLOR_END, 0xC0000, 0x1D2};
    for (unsigned i = 0; i < (video_dispi ? 4u : 3u); i++) {
        int h = registry_claim(types[i], start[i], end[i], "firmware-video", false);
        if (h < 0) { quarantine_family(BIOS_VIDEO, "video_lease_claim"); return h; }
        gen_t gen = registry_get((unsigned)h)->generation;
        video_leases[video_lease_count].handle = h;
        video_leases[video_lease_count++].generation = gen;
        if (registry_activate(h, gen)) { quarantine_family(BIOS_VIDEO, "video_lease_claim"); return -V86_EIO; }
    }
    int e = claim_video_bars();
    if (e) return e;
    video_claimed = true;
    return 0;
}

/* fx-q3vbe (T23 712f000a): firmware video runs only inside a display change
 * whose begin stopped the bound accelerator, for every accelerated family:
 * the video BIOS polls registers that driver had programmed. */
extern bool fbdev_firmware_ready(void) __attribute__((weak));
extern bool fbdev_flip_firmware_ready(void) __attribute__((weak));
static int video_owner(const char *call)
{
    if (!fbdev_firmware_ready || fbdev_firmware_ready()) return 0;
    klog("[biosvm] step=video_refused call=%s reason=accelerator_live", call);
    return -EBUSY;
}

int biosvm_video_prepare(void)
{
    if (!g_current || g_current == vm_thread || !(read_eflags() & V86_IF)) return -EINVAL;
    int e = biosvm_init_for(drivers_input_firmware());
    if (e) return e;
    kmutex_lock(&request_mutex);
    /* Display preparation precedes fbdev_change_begin: Savage may still own
     * the VGA ports. Only prepare the VM here; switch claims after stop. */
    e = family_disabled(BIOS_VIDEO) ? -V86_EIO : 0;
    kmutex_unlock(&request_mutex);
    return e;
}
const void *biosvm_video_rom(uint32_t *bytes)
{
    static uint8_t *copy;
    static uint32_t size;
    if (!bytes) return 0;
    *bytes=0;
    if (!copy) {
        const uint8_t *image=P2V(0xc0000);
        uint32_t n=(uint32_t)image[2]*512u;
        if (image[0]!=0x55 || image[1]!=0xaa || !n || n>0x30000u) return 0;
        uint32_t phys=pmm_alloc_normal_run(PAGE_ALIGN_UP(n)/PAGE_SIZE);
        if (!phys) return 0;
        mm_claim(phys,PAGE_ALIGN_UP(n)/PAGE_SIZE,MM_DEVICE);
        copy=P2V(phys);
        memcpy(copy,image,n);
        size=n;
    }
    *bytes=size;
    return copy;
}
/* fx-vesaddx: hardware was programmed outside the VESA driver. */
static void ddx_hardware_changed(void);
static bool video_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    /* request_mutex held, worker returned, callback and VGA mappings revoked. */
    return !video_active && !request_pending && !firmware.io;
}
static int release_video(void)
{
    if (family_disabled(BIOS_VIDEO)) return -V86_EIO;
    for (unsigned i = 0; i < video_lease_count; i++) {
        int h = video_leases[i].handle;
        gen_t gen = video_leases[i].generation;
        if (registry_quiesce(h, gen, video_idle) || registry_release(h, gen)) {
            quarantine_family(BIOS_VIDEO, "video_lease_release");
            return -V86_EIO;
        }
    }
    video_claimed = false;
    video_lease_count = 0;
    video_bar_count = 0;
    video_free_count = 0;
    video_card.valid = false;
    return 0;
}

/* A reset lends CPU port access, never a GPU target or running VM. The
 * existing takeover primitive preserves the old quarantine until the exact
 * successor consumes it with a fresh generation. request_mutex is held. */
static bool video_reset_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    if (continuation || request_pending || video_active || firmware.io) return false;
    uint32_t *pt=P2V(low_pt);
    for (uint32_t p=0xA0000;p<0xC0000;p+=PAGE_SIZE)
        if (pt[p>>12]) return false;
    return true;
}
static unsigned video_hardware_resets;
int biosvm_video_reset(const char *successor, int (*reset)(void), bool *reset_done)
{
    if (reset_done) *reset_done=false;
    if (!successor || !*successor || !reset || !g_current || g_current==vm_thread ||
        !(read_eflags() & V86_IF)) return -EINVAL;
    int e=biosvm_init_for(drivers_input_firmware());
    if (e) return e;
    if (!kmutex_lock_until(&request_mutex,deadline_after_ms(2000))) return -V86_ETIMEDOUT;
    if (quarantined || synthetic || fullscreen_video || video_resetting || !video_reset_idle(0,0)) { e=-EBUSY; goto done_reset; }
    if (video_hardware_resets>=2) { e=-EAGAIN; goto done_reset; }
    /* Check every retained generation before transferring any access. */
    struct resource saved[ARRAY_SIZE(video_leases)];
    for (unsigned i=0;i<video_lease_count;i++) {
        const struct resource *r=registry_get(video_leases[i].handle);
        if (!r || r->generation!=video_leases[i].generation || !r->owner ||
            strncmp(r->owner,"firmware-video",sizeof("firmware-video")) ||
            (r->state!=RS_ACTIVE && r->state!=RS_QUARANTINED)) { e=-EIO; goto done_reset; }
        saved[i]=*r;
    }
    bool disabled=family_quarantined[BIOS_VIDEO];
    unsigned count=video_lease_count;
    video_hardware_resets++;
    for (unsigned i=0;i<count;i++) {
        if (saved[i].type!=RES_PORT || saved[i].start!=CIUKI_VGA_COLOR_FIRST ||
            saved[i].end!=CIUKI_VGA_COLOR_END) continue;
        e=registry_offer_takeover(video_leases[i].handle,video_leases[i].generation,successor,video_reset_idle);
        if (e) goto restore_reset_leases;
    }
    /* Do not nest the BIOS mutex over the presenter: their address order
     * is not an interface. Gate every video entry while reset owns VGA;
     * input/APM retain their own non-video leases and may keep scheduling. */
    video_resetting=true;
    kmutex_unlock(&request_mutex);
    e=reset();
    ddx_hardware_changed();
    if (reset_done) *reset_done=!e;
    if (!kmutex_lock_until(&request_mutex,deadline_after_ms(2000))) {
        /* Leave the video gate and retained leases in place. The broker
         * could not prove its other worker stopped; no firmware retry. */
        klog("[biosvm] step=video_hardware_reset state=broker-timeout error=%d",-V86_ETIMEDOUT);
        return -V86_ETIMEDOUT;
    }
restore_reset_leases:
    /* Reclaim only our exact CPU leases, after the reset callback returned.
     * A failed callback that retained access makes this claim fail safely. */
    for (unsigned i=0;i<count;i++) {
        int h=video_leases[i].handle;
        const struct resource *r=registry_get(h);
        if (r && r->generation==video_leases[i].generation && r->state==RS_ACTIVE) continue;
        if (r && r->generation==video_leases[i].generation && r->state==RS_QUARANTINED) {
            int offered=registry_offer_takeover(h,video_leases[i].generation,"firmware-video",video_reset_idle);
            if (offered) { if (!e) e=offered; continue; }
        }
        h=registry_claim(saved[i].type,saved[i].start,saved[i].end,"firmware-video",false);
        if (h<0) { if (!e) e=h; continue; }
        video_leases[i].handle=h; video_leases[i].generation=registry_get(h)->generation;
        int activated=registry_activate(h,video_leases[i].generation);
        if (activated && !e) e=activated;
    }
    video_resetting=false;
    if (!e) {
        family_quarantined[BIOS_VIDEO]=false;
        video_recovering=true; /* full VBE/text readback must finish it */
    } else if (disabled) {
        for (unsigned i=0;i<count;i++) registry_quarantine(video_leases[i].handle,video_leases[i].generation);
    } else if (release_video()) {
        quarantine_family(BIOS_VIDEO,"reset_access_release");
    }
    klog("[biosvm] step=video_hardware_reset count=%u budget=2 result=%d",video_hardware_resets,e);
done_reset:
    kmutex_unlock(&request_mutex);
    return e;
}

/* End of a video transaction, aperture revoked. recovery: the transaction
 * started with an armed recovery. Its success is the proof (the video BIOS
 * set and read back a complete mode or restored its saved state). */
static int video_finish(int e, bool recovery)
{
    if (family_disabled(BIOS_VIDEO)) return e;
    if (recovery && e) {
        klog("[biosvm] step=video_recovery state=failed error=%d", e);
        video_recovering = false;
        quarantine_family(BIOS_VIDEO, "recovery_failed");
        return e;
    }
    if (recovery) {
        video_recovering = false;
        klog("[biosvm] step=video_recovery state=recovered count=%u budget=%u", video_recoveries, VIDEO_RECOVERIES);
    } else if (video_recovering) return e; /* armed by this call: leases stay */
    return release_video() ? -V86_EIO : e;
}

static int video_io_policy(void *arg, uint16_t port, unsigned width, bool write, uint32_t *value);
/* fx-e500vid round 2: a port at or above 100h that no registry owner holds
 * (firmware, discovered and driver reservations alike) and no other PCI
 * function decodes in a sized I/O BAR. The 4-port block around the access
 * is leased when it is free as a whole (Trident's 43C6h-43C9h, S3's
 * 42E8h-42EBh one lease each), else the access alone; the lease ends with
 * the transaction's other leases (release_video). Returns 0 when the access
 * may reach the hardware. */
static bool video_other_bar(uint32_t first, uint32_t end)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (!f || f->vendor == 0xffff || (f->header_type & 0x7f)) continue;
        if (video_card.valid && f->bus == video_card.bus && f->dev == video_card.dev && f->fn == video_card.fn) continue;
        for (unsigned b = 0; b < 6; b++) {
            uint32_t bytes = pci_bar_bytes(f, b), flags = pci_bar_flags(f, b), base = f->bar[b] & ~3u;
            if (!(f->bar[b] & 1u) || !bytes || !base || !(flags & PCI_RES_IO)) continue;
            if (first < base + bytes && base < end) return true;
        }
    }
    return false;
}
/* Combined round (review VID-3): the power owner's ports are never "free"
 * for the video BIOS, whether or not ACPI has claimed them yet (ACPI claims
 * its ports lazily, acpi/platform.c claim_port; on an APM machine nothing
 * claims them at all). The window is the APM broker's own (core/apm_ports.c,
 * fx-18: PM1 event/control, PM2, PM_TMR, GPE, the FADT SMI_CMD, the
 * qualified chipset PMBASE block and SMI_EN), built from the same sources
 * when APM has not installed it: the inventory's FADT blocks
 * (acpi_pm_blocks), else the power code's own FADT read (once per boot),
 * and the chipset SMI snapshot. ELCR 4D0h-4D1h (the PIC edge/level
 * registers, written by pci_irq.c and arch/sleep.c) is never lent either.
 * A software SMI raised by a trapped OUT to an SMI command port at or above
 * 100h (VIA 686/8235: PMBASE+2Fh) would let the SMM handler read and write
 * the kernel's save state (fx-apm2). Snapshot at each claim_video, in task
 * context, before any BIOS instruction runs. */
int acpi_pm_blocks(struct apm_pm_blocks *) __attribute__((weak));
int power_firmware_pm_blocks(struct apm_pm_blocks *) __attribute__((weak));
static struct apm_port_window video_power;
static struct apm_pm_blocks video_power_fadt;
static bool video_power_fadt_read, video_power_fadt_valid;
static void video_power_capture(void)
{
    uint32_t f = irq_save();
    bool apm = apm_window_set;
    if (apm) video_power = apm_window;
    irq_restore(f);
    if (apm) return;
    struct apm_pm_blocks blocks;
    bool fadt = acpi_pm_blocks && !acpi_pm_blocks(&blocks);
    if (!fadt && !video_power_fadt_read) {
        video_power_fadt_read = true;
        video_power_fadt_valid = power_firmware_pm_blocks && !power_firmware_pm_blocks(&video_power_fadt);
    }
    if (!fadt && video_power_fadt_valid) { blocks = video_power_fadt; fadt = true; }
    struct registry_smi chip;
    bool have_chip = registry_smi_snapshot(&chip) && chip.decoded && chip.base;
    apm_port_window_build(&video_power, fadt ? &blocks : NULL, have_chip ? chip.base : 0, have_chip ? 128 : 0);
    if (have_chip) apm_port_window_smi_en(&video_power, chip.base, chip.smi_en);
}
static bool video_power_port(uint32_t first, uint32_t end)
{
    if (first < 0x4D2 && end > 0x4D0) return true; /* ELCR */
    for (unsigned i = 0; i < video_power.count && i < APM_PORT_RANGES; i++) {
        const struct apm_port_range *r = &video_power.ranges[i];
        if (r->kind == APM_PORT_DELAY) continue;
        if (first <= r->last && r->first < end) return true;
    }
    return false;
}
static bool video_free_candidate(uint32_t first, uint32_t end)
{
    return first >= 0x100 && end <= 0x10000 && !vga_range_overlap(first, end) &&
           registry_port_free(first, end, 0) && !video_other_bar(first, end) && !video_power_port(first, end);
}
static int video_free_claim(uint16_t port, unsigned width)
{
    if (!video_claimed) return -V86_EPERM;
    uint32_t first = port & ~3u, end = first + 4u;
    if ((uint32_t)port + width > end || !video_free_candidate(first, end)) { first = port; end = (uint32_t)port + width; }
    const char *why = 0;
    int h = -1;
    if (first < 0x100 || end > 0x10000 || vga_range_overlap(first, end)) why = "range";
    else if (video_power_port(first, end)) why = "power";
    else if (!registry_port_free(first, end, 0)) why = "claimed";
    else if (video_other_bar(first, end)) why = "pci_bar";
    else if (video_free_count == VIDEO_FREE_RANGES || video_lease_count == ARRAY_SIZE(video_leases)) why = "limit";
    else if ((h = registry_claim(RES_PORT, first, end, "firmware-video", false)) < 0) why = "claimed";
    if (!why) {
        gen_t gen = registry_get((unsigned)h)->generation;
        video_leases[video_lease_count].handle = h;
        video_leases[video_lease_count++].generation = gen;
        if (registry_activate(h, gen)) { quarantine_family(BIOS_VIDEO, "video_lease_claim"); return -V86_EIO; }
        video_free[video_free_count++] = (struct arch_io_range){first, end};
    }
    klog("[biosvm] step=free_io port=%04x-%04x result=%s", first, end - 1, why ? why : "leased");
    return why ? -V86_EPERM : 0;
}
static uint32_t video_port_in(uint16_t port, unsigned width)
{ return width == 1 ? inb(port) : width == 2 ? cpu_inw(port) : inl(port); }
static void video_port_out(uint16_t port, unsigned width, uint32_t value)
{
    if (width == 1) outb(port, (uint8_t)value);
    else if (width == 2) cpu_outw(port, (uint16_t)value);
    else outl(port, value);
}
/* fx-e500vid round 2: PCI configuration mechanism #1 for the video BIOS,
 * emulated as the X server's int10 does it (helper_exec.c pciCfg1in,
 * pciCfg1out and their byte/word forms): 0CF8h-0CFBh are a private copy of
 * CONFIG_ADDRESS that any width updates, never the chipset's (so a byte
 * write to 0CF9h, the reset control register of Intel chipsets, resets
 * nothing); 0CFCh-0CFFh reach the configuration space of the addressed
 * function. CiukiOS issues the real cycle only for the BIOS's own card
 * (directive), with interrupts off, and answers any other function as an
 * absent device: reads all ones, writes dropped (PCI 3.0 3.2.2.3.2: a
 * master abort returns all ones).
 * Combined round (lead decision VID-4): reads reach every function the
 * PCI inventory holds, as X's int10 reaches every existing function
 * (xserver hw/xfree86/int10/helper_exec.c pci_device_for_cfg_address):
 * integrated-graphics BIOSes of the 1998-2004 targets read the host bridge
 * (i810/i815/i830 GMCH stolen-memory control, SiS 630/730, VIA). Writes
 * reach only the BIOS's own card. Its command register, BARs and ROM BAR
 * are snapshot when the transaction claims the card and put back after any
 * BIOS call that wrote one of them, so the frame buffer and register
 * apertures under the kernel's mappings and leases cannot move; every
 * difference is logged (step=pci_config_restored). Functions absent from
 * the inventory still read as all ones, with no cycle. */
static const uint8_t video_cfg_regs[8] = {0x04, 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x30};
static uint32_t video_cfg_saved[8];
static bool video_cfg_snapshot_valid, video_cfg_dirty;
static void video_cfg_write(uint8_t bus, uint8_t dev, uint8_t fn, unsigned reg, unsigned width, uint32_t value)
{
    uint32_t f = irq_save();
    outl(0xCF8, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)dev << 11 | (uint32_t)fn << 8 | (reg & 0xFCu));
    if (width == 2) cpu_outw((uint16_t)(0xCFC + (reg & 2u)), (uint16_t)value);
    else outl(0xCFC, value);
    irq_restore(f);
}
static void video_cfg_snapshot(void)
{
    video_cfg_dirty = false;
    video_cfg_snapshot_valid = video_card.valid;
    for (unsigned i = 0; video_card.valid && i < 8; i++)
        video_cfg_saved[i] = video_cfg_read(video_card.bus, video_card.dev, video_card.fn, video_cfg_regs[i]);
}
/* After a BIOS call (submit), request_mutex held, the VM not running. */
static unsigned video_cfg_check(void)
{
    if (!video_cfg_dirty) return 0;
    video_cfg_dirty = false;
    if (!video_cfg_snapshot_valid || !video_card.valid) return 0;
    unsigned restored = 0;
    for (unsigned i = 0; i < 8; i++) {
        unsigned reg = video_cfg_regs[i];
        uint32_t now = video_cfg_read(video_card.bus, video_card.dev, video_card.fn, reg);
        uint32_t mask = reg == 0x04 ? 0xFFFFu : ~0u; /* 06h status is write-one-to-clear: never written back */
        if ((now & mask) == (video_cfg_saved[i] & mask)) continue;
        video_cfg_write(video_card.bus, video_card.dev, video_card.fn, reg, reg == 0x04 ? 2u : 4u, video_cfg_saved[i] & mask);
        uint32_t back = video_cfg_read(video_card.bus, video_card.dev, video_card.fn, reg);
        restored++;
        klog("[biosvm] step=pci_config_restored bdf=%02x:%02x.%u reg=%02x was=%08x bios=%08x now=%08x result=%s",
             video_card.bus, video_card.dev, video_card.fn, reg, video_cfg_saved[i] & mask, now & mask, back & mask,
             (back & mask) == (video_cfg_saved[i] & mask) ? "restored" : "mismatch");
    }
    return restored;
}
static bool video_cfg_present(uint8_t bus, uint8_t dev, uint8_t fn)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (f && f->vendor != 0xffff && f->bus == bus && f->dev == dev && f->fn == fn) return true;
    }
    return false;
}
static int video_pci_config(uint16_t port, unsigned width, bool write, uint32_t *value)
{
    unsigned off = port & 3u;
    if (off + width > 4u) return -ENOSYS;
    uint32_t mask = width == 4 ? ~0u : ((1u << (8 * width)) - 1u);
    if (port < 0xCFC) {
        if (write) video_cfg_addr = (video_cfg_addr & ~(mask << (8 * off))) | ((*value & mask) << (8 * off));
        else *value = (video_cfg_addr >> (8 * off)) & mask;
        return 0;
    }
    uint32_t a = video_cfg_addr;
    uint8_t bus = (uint8_t)(a >> 16), dev = (uint8_t)(a >> 11 & 31u), fn = (uint8_t)(a >> 8 & 7u);
    bool own = (a & 0x80000000u) && video_card.valid && bus == video_card.bus && dev == video_card.dev && fn == video_card.fn;
    bool present = own || ((a & 0x80000000u) && video_cfg_present(bus, dev, fn));
    const char *result = own ? "own" : !present ? "absent" : write ? "dropped" : "read";
    if (own || (present && !write)) {
        uint32_t f = irq_save();
        outl(0xCF8, (a & 0x80FFFFFCu));
        if (write) video_port_out((uint16_t)(0xCFC + off), width, *value);
        else *value = video_port_in((uint16_t)(0xCFC + off), width);
        irq_restore(f);
        if (write) {
            unsigned reg = (a & 0xFCu) + off;
            video_hw_writes++; undo_lose(port, "config");
            if ((reg < 0x08 && reg + width > 0x04) || (reg < 0x28 && reg + width > 0x10) || (reg < 0x34 && reg + width > 0x30))
                video_cfg_dirty = true;
        }
    } else if (!write) *value = mask;
    if ((write || !own) && video_cfg_logged < 4) {
        video_cfg_logged++;
        klog("[biosvm] step=pci_config bdf=%02x:%02x.%u reg=%02x width=%u write=%u value=%08x result=%s",
             bus, dev, fn, (unsigned)((a & 0xFCu) + off), width, (unsigned)write, *value & mask, result);
    }
    return 0;
}
static int video_io(void *arg, uint16_t port, unsigned width, bool write, uint32_t *value)
{
    int rc = video_io_policy(arg, port, width, write, value);
    /* -ENOSYS: a virtual device (PIC/PIT/61h) answers later; count only. */
    if (video_active) video_port_note(port, width, write, rc == -ENOSYS ? 0xFFFFFFFFu : *value, rc);
    return rc;
}
static int video_io_policy(void *arg, uint16_t port, unsigned width, bool write, uint32_t *value)
{
    (void)arg;
    if (!video_active) return -ENOSYS;
    if (!delay_io(arg, port, width, write, value)) return 0;
    if (port == 0x500 && width == 1 && write) return 0; /* VGA ROM diagnostic sink */
    bool vga = width <= 2 && ciuki_vga_port_span(port, width);
    bool dispi = video_dispi && (port == 0x1CE || port == 0x1CF || port == 0x1D0) && width == 2;
    if (vga || dispi) {
        if (video_meter.on && vga) video_meter.vga_traps++;
        if (write) {
            if (vga) undo_note_vga(port, width, *value); else undo_lose(port, "register");
            if (width == 1) outb(port, (uint8_t)*value); else cpu_outw(port, (uint16_t)*value);
            video_hw_writes++;
        } else *value = width == 1 ? inb(port) : cpu_inw(port);
        return 0;
    }
    bool sized = width == 1 || width == 2 || width == 4;
    /* fx-e500vid round 2: configuration mechanism #1, emulated (X int10),
     * in the broker's own video transactions (a borrowed Savage DDX call
     * runs on that driver's leases and keeps the old refusal). */
    if (sized && video_claimed && port >= 0xCF8 && (uint32_t)port + width <= 0xD00) {
        int rc = video_pci_config(port, width, write, value);
        if (rc != -ENOSYS) return rc;
    }
    /* fx-e500vid: the adapter's own I/O BARs, any width, whole access inside;
     * round 2: any port no other owner holds (video_free_claim). */
    if (sized && (video_bar_port(port, width) || video_free_port(port, width) ||
                  (port >= 0x100 && (uint32_t)port + width <= 0x10000 && !video_free_claim(port, width)))) {
        if (write) {
            undo_lose(port, "register");
            video_port_out(port, width, *value);
            video_hw_writes++;
        } else *value = video_port_in(port, width);
        return 0;
    }
    /* Native input remains its sole consumer, even during INT10. */
    bool allowed=width==1;
    if ((!input_enabled || family_disabled(BIOS_INPUT)) && (port==0x60 || port==0x64)) allowed=false;
    else {
        bool rule=false;
        for (unsigned i=0;i<firmware.nports;i++)
            if (port>=firmware.ports[i].first && port<=firmware.ports[i].last) rule=true;
        allowed&=rule;
    }
    if (firmware.qemu_pmtimer && port==0x608 && width==4 && !write) allowed=true;
    if (!allowed) {
        klog("[biosvm] fullscreen_port_fault port=%04x width=%u write=%u value=%08x",
            port,width,(unsigned)write,*value);
        display_fullscreen_checkpoint("bios-port-fault",-V86_EPERM);
        if ((!input_enabled || family_disabled(BIOS_INPUT)) && (port==0x60 || port==0x64)) return -V86_EPERM;
    }
    return -ENOSYS; /* PIC/PIT remain virtual; unknown dependencies fault */
}

/* fx-vesaddx: generic VBE mode setting is the ported X.Org VESA driver
 * (xf86-video-vesa 2.3.0 with the xorg-server 1.7.7 VBE module, see
 * drivers/video/vesa/ddx.c and docs/design/vesa-ddx-port.md). This file keeps
 * the firmware transaction (leases, aperture, deadlines, recovery and
 * quarantine) and lends the driver its INT 10h transport, the VGA ports and
 * the real-mode pages. It issues no VBE mode-setting call of its own: the
 * remaining direct calls are an exclusive client's validated mode/bank
 * requests and VBE pass-through, and the VGA text console. */
#include "../drivers/video/vesa/ddx.h"
#include "../drivers/video/xddx/include/bios.h"
#define DDX_BUDGET_MS 6000u /* firmware time of one transaction, PreInit included */
#define DDX_CALL_MS 2000u   /* one BIOS call, as before */
#define DDX_PAGES (BIOSVM_VIDEO_STATE_SIZE / PAGE_SIZE)
/* fx-selftest: what the driver's 4F04 query/save/restore calls reported. */
static struct biosvm_video_state video_state;
static unsigned fullscreen_dac_bits=6;
static uint32_t ddx_budget;
static bool ddx_logged, ddx_lenient, ddx_opened, ddx_transport_failed;
static uint8_t ddx_pages; /* real-mode pages lent to the driver, one bit each */
static uint16_t ddx_desktop_mode; /* last desktop mode set; at boot the loader's */
static bool ddx_desktop_timed;
static uint8_t ddx_desktop_crtc[59];
static uint16_t ddx_panel_width, ddx_panel_height;
static uint8_t ddx_palette[1024];
static bool ddx_window_stale;
static bool power_video_left;
static void *ddx_panic_window;
static uint32_t ddx_panic_bytes;
_Static_assert(BIOSVM_VIDEO_STATE >= BIOSVM_STACK + PAGE_SIZE &&
    BIOSVM_VIDEO_STATE + BIOSVM_VIDEO_STATE_SIZE <= 0x20000u && DDX_PAGES <= 8u,
    "the driver's real-mode pages must fit the BIOS reservation and one segment");

static void video_aperture(bool active)
{
    uint32_t *pt = P2V(low_pt);
    for (uint32_t p=0xA0000;p<0xC0000;p+=PAGE_SIZE)
        pt[p>>12]=active ? p|PTE_P|PTE_U|PTE_W|PTE_PCD|PTE_PWT : 0;
    video_active=active;
    if (!active) fullscreen_io=false;
    firmware.io=active ? video_io : 0;
    firmware.max_call_ms=active ? DDX_CALL_MS : 0;
}
/* logged: durable checkpoints around the calls that change the mode (the
 * full-screen transactions); lenient: a logging failure never stops them. */
static void ddx_enter(bool logged, bool lenient)
{
    __atomic_store_n(&ddx_panic_window,0,__ATOMIC_RELEASE);
    video_aperture(true);
    ddx_budget=DDX_BUDGET_MS; ddx_logged=logged; ddx_lenient=lenient; ddx_transport_failed=false;
}
static const char *ddx_panel_phase; /* fx-panelbios: the path of the open transaction */
/* fx-panelbios round 2: the resume's desktop restore. A panel dark before
 * it is the hardware's state after the resume, not an OS choice (the
 * monitor was awake at the suspend, display_power_suspend): what the BIOS
 * restore programs stands, as before round 2. */
static bool ddx_panel_resume;
static void ddx_leave(void)
{
    video_aperture(false);
    ddx_budget=0; ddx_logged=false; ddx_panel_phase=0; ddx_panel_resume=false;
}
/* fx-duke3dperf round 2: the firmware work of one DOS full-screen entry or
 * return, for its summary record (biosvm_video_fullscreen_begin/_end):
 * every video BIOS call, the mode sets among them (ciuki_panel_mode_call:
 * 4F02h, AH=00h, 4F04h DL=02h) made for the desktop driver, the S3 panel
 * calls (4F14h) and the client's own mode sets (fullscreen_call). */
static struct { uint32_t calls, desktop_sets, panel, client_sets; } video_tx;
static void video_tx_count(const struct biosvm_regs *r, bool client)
{
    uint16_t ax=(uint16_t)r->eax;
    video_tx.calls++;
    if (ax==CIUKI_PANEL_S3_EXTBIOS) video_tx.panel++;
    else if (ciuki_panel_mode_call(r->interrupt,ax,(uint16_t)r->edx)) {
        if (client) video_tx.client_sets++; else video_tx.desktop_sets++;
    }
}
/* One BIOS call against the transaction budget. Negative errno. */
static int video_call(struct biosvm_regs *r, bool durable)
{
    int e=0;
    if (!video_active) return -V86_EIO;
    video_tx_count(r,false);
    if (durable) {
        if (!(g_boot.flags&CBI_F_SMBIOS_QEMU)) log_regs("fullscreen","in",r);
        e=display_fullscreen_checkpoint("bios-call",0);
        if (e && !ddx_lenient) return e>0 ? -e : e;
    }
    if (!ddx_budget) return -V86_ETIMEDOUT;
    /* Durable logging is outside the firmware's cumulative budget. */
    uint64_t begin=deadline_after_ms(0);
    e=submit(r,ddx_budget<DDX_CALL_MS ? ddx_budget : DDX_CALL_MS,0);
    uint64_t elapsed=deadline_after_ms(0)-begin;
    ddx_budget=elapsed>=ddx_budget ? 0 : ddx_budget-(uint32_t)elapsed;
    if (durable) {
        if (!(g_boot.flags&CBI_F_SMBIOS_QEMU)) log_regs("fullscreen","out",r);
        int logged=display_fullscreen_checkpoint("bios-return",e);
        if (!e && !ddx_lenient) e=logged;
    }
    return e>0 ? -e : e;
}
/* fx-panelbios: the flat panel across a video BIOS mode set. Every kernel
 * firmware video call (the VESA driver's desktop, DPMS, power and DOS
 * full-screen transactions, and the Savage DDX's borrowed calls through
 * biosvm_xddx_call: ScreenInit/SwitchMode/LeaveVT and its firmware desktop
 * restore) runs here with the VGA ports leased to the transaction. A mode
 * set that turned a lit panel dark (T23 boot 77: Quake III's mode 276
 * through SavageSetVESAMode, and the native return) is answered the upstream
 * way first (4F14h, SavageSetPanelEnabled, ciuki/panel.h) and by the SR31
 * register when the BIOS refuses; a panel that was dark before the call is
 * left alone. */
static uint8_t panel_port_in(void *ctx, uint16_t port) { (void)ctx; return inb(port); }
static void panel_port_out(void *ctx, uint16_t port, uint8_t value) { (void)ctx; undo_note_vga(port,1,value); outb(port,value); }
static int panel_s3(void *ctx, uint16_t function, uint16_t *cx, uint16_t *ax)
{
    (void)ctx;
    struct biosvm_regs r={.interrupt=0x10,.eax=CIUKI_PANEL_S3_EXTBIOS,.ebx=function,.ecx=*cx};
    int e=video_call(&r,false);
    if (e) { ddx_transport_failed=true; return e; }
    *cx=(uint16_t)r.ecx; *ax=(uint16_t)r.eax;
    return 0;
}
static const struct ciuki_panel_io panel_io={0,panel_port_in,panel_port_out};
static bool panel_guarded(unsigned interrupt, uint16_t ax, uint16_t dx)
{ return g_boot.panel_source==CBI_PANEL_SAVAGE && video_active && ciuki_panel_mode_call(interrupt,ax,dx); }
/* fx-panelbios round 2: a dark panel is kept dark too (ciuki_panel_guard_end),
 * and every change is recorded. The result is the transport failure of a
 * 4F14h call of the repair (0 otherwise; a BIOS status refusal is not one,
 * the SR31 fallback answers it): ddx_int10 returns it, so the transaction
 * sees a failed firmware call exactly as for the mode set itself (the VESA
 * driver's failed request and vesa_ddx_forget, the Savage DDX's borrowed
 * executed-error quarantine, video_finish's recovery/quarantine). */
/* fx-duke3dperf round 2: the BIOS route is probed once and its answer kept.
 * T23 boot 93 recorded it seven times out of seven (boot sync, two Savage
 * DDX leases, three DOS full-screen entries, two returns): 4F14h/0003h
 * returned 004Fh with the LCD already in the BIOS's device set (devices
 * 02->02) and SR31 bit 4 was clear after it (bios_error=-5), so the SR31
 * register lit the panel every time; and each try cost 360-540 ms of panel
 * sequencing between the mode set's return and the transaction's next step
 * (s1 2074842->2075224, s2 2148294->2148710 and 2380516->2381052). Linux
 * savagefb_blank lights a panel by SR31 alone, no BIOS call (fx-panelbios
 * sources). Once this boot's BIOS has answered 004Fh and left SR31 dark, the
 * repairs that follow use the register at once (method=register,
 * bios_error=-95: no firmware service asked). A resume asks the BIOS again
 * (its panel state may differ after the power transition). */
static bool panel_bios_dark;
static void panel_bios_learn(const struct ciuki_panel_fix *f, const char *phase)
{
    if (panel_bios_dark || f->transport_error || f->bios_ax!=0x004F || f->bios_error!=-5) return;
    panel_bios_dark=true;
    klog("[display] panel_route bios=dark phase=%s sr31=%02x->%02x devices=%02x->%02x method=%s",
         phase ? phase : "-",f->power.sr31,f->power.sr31_after,f->devices_old,f->devices_new,
         ciuki_panel_method_name(f->method));
}
static int panel_restore(const struct ciuki_panel_guard *g, bool bios, const char *phase)
{
    struct ciuki_panel_fix fix;
    const struct ciuki_panel_bios s3={0,panel_s3};
    unsigned action=ciuki_panel_guard_end(&panel_io,bios && !panel_bios_dark ? &s3 : 0,g,&fix);
    panel_bios_learn(&fix,phase);
    if (ciuki_panel_guard_changed(g,action)) display_panel_record(phase ? phase : "vbe",&fix);
    return fix.transport_error;
}
static int ddx_int10(void *ctx, struct xddx_regs *x)
{
    (void)ctx;
    struct biosvm_regs r={.interrupt=x->num,.eax=x->ax,.ebx=x->bx,.ecx=x->cx,.edx=x->dx,
        .esi=x->si,.edi=x->di,.es=x->es};
    unsigned function=(uint16_t)x->ax, state=x->dx&0xff;
    struct ciuki_panel_guard panel={0};
    bool guarded=panel_guarded(x->num,(uint16_t)x->ax,(uint16_t)x->dx);
    if (guarded) ciuki_panel_guard_begin(&panel_io,&panel);
    if (guarded && ddx_panel_resume && !panel.armed) guarded=false;
    int e=video_call(&r,ddx_logged && (function==0x4F02 || function==0x4F04));
    if (function==0x4F04) {
        int result=e ? e : (uint16_t)r.eax==0x004F ? 0 : -EOPNOTSUPP;
        if (state==0) { video_state.queries++; video_state.query_result=result; if (!result) video_state.bytes=(uint16_t)r.ebx*64u; }
        else if (state==1) { video_state.saves++; video_state.save_result=result; }
        else if (state==2) { video_state.restores++; video_state.restore_result=result; }
    }
    /* fx-panelbios round 2: a mode set that did not complete may have
     * changed the panel before it stopped; the panel is still given back
     * as it was before the call, by its register only (no further firmware
     * call after a failed one), so no failure leaves a state the next
     * guard would take for the OS's choice. */
    if (e) { ddx_transport_failed=true; if (guarded) (void)panel_restore(&panel,false,ddx_panel_phase); return e; }
    /* panel_s3 has set ddx_transport_failed for a failed 4F14h repair call. */
    if (guarded && (e=panel_restore(&panel,true,ddx_panel_phase))) return e;
    x->ax=r.eax; x->bx=r.ebx; x->cx=r.ecx; x->dx=r.edx; x->si=r.esi; x->di=r.edi; x->es=r.es;
    return 0;
}
static void *ddx_real_alloc(void *ctx, unsigned pages, uint32_t *linear)
{
    (void)ctx;
    for (unsigned first=0;pages && pages<=DDX_PAGES && first+pages<=DDX_PAGES;first++) {
        uint8_t mask=(uint8_t)(((1u<<pages)-1)<<first);
        if (ddx_pages&mask) continue;
        ddx_pages|=mask;
        *linear=BIOSVM_VIDEO_STATE+first*PAGE_SIZE;
        void *base=P2V(*linear);
        memset(base,0,pages*PAGE_SIZE);
        return base;
    }
    return 0;
}
static void ddx_real_free(void *ctx, void *base, unsigned pages)
{
    (void)ctx;
    uintptr_t first=((uintptr_t)base-(uintptr_t)P2V(BIOSVM_VIDEO_STATE))/PAGE_SIZE;
    if (first<DDX_PAGES && pages<=DDX_PAGES-first) ddx_pages&=(uint8_t)~(((1u<<pages)-1)<<first);
}
static const void *ddx_real_view(void *ctx, uint32_t linear)
{
    (void)ctx;
    if (linear>=0x100000u) return 0;
    return vm_memory(0,linear,0x100000u-linear<1024u ? 0x100000u-linear : 1024u,false);
}
/* Under the firmware-video leases of the open transaction only. */
static int ddx_port_read(void *ctx, uint16_t port, uint8_t *value)
{
    (void)ctx;
    if (!video_active || !ciuki_vga_port_span(port,1)) return -V86_EPERM;
    *value=inb(port);
    return 0;
}
static int ddx_port_write(void *ctx, uint16_t port, uint8_t value)
{
    (void)ctx;
    if (!video_active || !ciuki_vga_port_span(port,1)) return -V86_EPERM;
    undo_note_vga(port,1,value); /* fx-e500vid round 2: the driver's own writes too */
    outb(port,value);
    return 0;
}
/* fbdev owns every linear frame-buffer mapping and lease: the driver gets
 * an address token it never dereferences. The legacy window is the alias
 * the firmware VM already uses while the aperture is mapped. */
static int ddx_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **mapped)
{
    (void)ctx;
    *mapped=0;
    if (physical>UINT32_MAX) return -V86_EIO;
    if (kind==XDDX_MAP_FRAMEBUFFER) *mapped=(void *)(uintptr_t)physical;
    else if (kind==XDDX_MAP_VGA && physical==0xA0000u && bytes==0x10000u)
        *mapped=vm_memory(0,(uint32_t)physical,bytes,true);
    return *mapped ? 0 : -V86_EIO;
}
static void ddx_unmap(void *ctx, enum xddx_map_kind kind, void *mapped, uint32_t bytes)
{ (void)ctx;(void)kind;(void)mapped;(void)bytes; }
static void *ddx_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    if (bytes<=KHEAP_MAX_REQUEST) return (kmalloc)(bytes);
    uint32_t pages=PAGE_ALIGN_UP(bytes)/PAGE_SIZE, phys=pmm_alloc_contig(pages);
    if (!phys) return 0;
    mm_claim(phys,pages,MM_HEAP);
    return P2V(phys);
}
static void ddx_free(void *ctx, void *p, size_t bytes)
{
    (void)ctx;
    if (bytes<=KHEAP_MAX_REQUEST) { kfree(p); return; }
    uint32_t pages=PAGE_ALIGN_UP(bytes)/PAGE_SIZE, phys=(uint32_t)((uintptr_t)p-(uintptr_t)P2V(0));
    for (uint32_t i=0;i<pages;i++) mm_free(phys+i*PAGE_SIZE,MM_HEAP);
}
static void ddx_log(void *ctx, const char *format, va_list ap)
{
    (void)ctx;
    char line[160];
    int n=kvsnprintf(line,sizeof(line),format,ap);
    if (n<=0) return;
    if ((unsigned)n>=sizeof(line)) n=sizeof(line)-1;
    while (n && (line[n-1]=='\n' || line[n-1]==' ')) line[--n]=0;
    if (n) klog("[vesa] %s",line);
}
/* The display service admits each request against the monitor catalogue
 * before it reaches the driver (listed(), fullscreen_admitted()), and that
 * catalogue can change after PreInit (ACPI _DDC). The cached mode pool is
 * therefore not filtered a second time. */
static bool ddx_mode_allowed(void *ctx, unsigned width, unsigned height)
{ (void)ctx;(void)width;(void)height; return true; }
/* Monitor protection of an explicit refresh request (EDID range limits
 * apply to the clock the BIOS really programs, and that clock must stay
 * within one percent of the request): refused before any mode set. */
static uint32_t ddx_requested_clock;
static bool ddx_timing_limits; /* desktop requests only: a client's own timing is its choice */
static bool ddx_timing_allowed(void *ctx, uint32_t clock, unsigned htotal, unsigned vtotal)
{
    (void)ctx;
    uint32_t requested=ddx_requested_clock;
    if (!ddx_timing_limits) return true;
    if (requested && (clock<requested-requested/100 || clock>requested+requested/100)) return false;
    return vbe_timing_limits(g_boot.edid,clock,htotal,vtotal)!=0;
}
static void ddx_panel(void *ctx, unsigned width, unsigned height)
{
    (void)ctx;
    if (ddx_panel_width!=width || ddx_panel_height!=height)
        klog("[vesa] panel=%ux%u source=vbe-panelid",width,height);
    ddx_panel_width=(uint16_t)width; ddx_panel_height=(uint16_t)height;
}
bool biosvm_video_panel(unsigned *width, unsigned *height)
{
    if (!ddx_panel_width || !ddx_panel_height) return false;
    *width=ddx_panel_width; *height=ddx_panel_height;
    return true;
}
unsigned biosvm_video_dac_bits(void)
{
    if (fullscreen_video) return fullscreen_dac_bits;
    struct vesa_ddx_status st;
    vesa_ddx_status(&st);
    return st.dac_bits==8 ? 8 : 6;
}
static void ddx_hardware_changed(void) { if (ddx_opened) vesa_ddx_forget(); }
static int ddx_open(void)
{
    static const struct xddx_services services={
        .int10=ddx_int10,.real_alloc=ddx_real_alloc,.real_free=ddx_real_free,.real_view=ddx_real_view,
        .port_read=ddx_port_read,.port_write=ddx_port_write,.map=ddx_map,.unmap=ddx_unmap,
        .alloc=ddx_alloc,.free=ddx_free,.log=ddx_log,.mode_allowed=ddx_mode_allowed,.timing_allowed=ddx_timing_allowed,.panel=ddx_panel};
    if (ddx_opened) return 0;
    struct vesa_ddx_pci pci={0};
    for (unsigned i=0;i<pci_count() && !pci.present;i++) {
        const struct pci_func *p=pci_get(i);
        if (p && p->class_code==3)
            pci=(struct vesa_ddx_pci){true,p->vendor,p->device,
                (uint32_t)p->class_code<<16|(uint32_t)p->subclass<<8|p->prog_if};
    }
    int e=vesa_ddx_open(&services,&pci);
    if (e) return e;
    ddx_opened=true;
    struct vesa_ddx_status st;
    vesa_ddx_status(&st);
    klog("[vesa] driver=xf86-video-vesa-2.3.0 vbe=xorg-server-1.7.7 pci=%04x:%04x class=%06x pci_match=%u",
        pci.vendor,pci.device,pci.class24,(unsigned)st.pci_matched);
    return 0;
}
/* The firmware inventory tuple of a mode number selects the X screen. */
static bool ddx_request(uint16_t mode, const uint8_t *crtc, struct vesa_ddx_request *q)
{
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) {
        const struct ciuki_boot_display_mode *m=&g_boot.display.modes[i];
        if (m->id!=mode) continue;
        *q=(struct vesa_ddx_request){mode,m->width,m->height,(uint8_t)m->bpp,m->linear!=0,crtc};
        return true;
    }
    const struct dos_video_mode *legacy=dos_video_native_legacy(mode) ? dos_video_mode(mode) : 0;
    if (!legacy) return false;
    *q=(struct vesa_ddx_request){mode,legacy->width,legacy->height,legacy->bpp,true,crtc};
    return true;
}
/* Desktop or application mode through the driver: ScreenInit, SwitchMode,
 * EnterVT or a regeneration, as vesa_ddx_set_mode decides. */
static int ddx_mode(uint16_t mode, const uint8_t *crtc, struct vesa_ddx_result *result)
{
    struct vesa_ddx_request q;
    if (ddx_open() || !ddx_request(mode,crtc,&q)) return -V86_EIO;
    ddx_transport_failed=false;
    ddx_requested_clock=crtc ? vbe_timing_u32(crtc+13) : 0;
    int e=vesa_ddx_set_mode(&q,result);
    /* After a transport fault the adapter state is unknown: the next
     * request starts from a fresh ScreenInit. */
    if (ddx_transport_failed) vesa_ddx_forget();
    if (e) klog("[vesa] set_mode mode=%x result=%d transport=%u",mode,e,(unsigned)ddx_transport_failed);
    /* An explicit timing the monitor or the BIOS does not take is a refusal. */
    if (e==-EOPNOTSUPP && crtc && !ddx_transport_failed) return e;
    return e ? -V86_EIO : 0;
}
/* A desktop mode: verify the read-back and load the indexed palette the
 * desktop uses (the server reloads its colormap after a mode switch). */
static int ddx_park_window(void)
{
    void *window=0;
    uint32_t bytes=0;
    int e=vesa_ddx_window_park(&window,&bytes);
    if (!e) {
        ddx_panic_bytes=bytes;
        __atomic_store_n(&ddx_panic_window,window,__ATOMIC_RELEASE);
    }
    return e;
}
static int ddx_desktop(uint16_t mode, const uint8_t *crtc, unsigned mask, struct vesa_ddx_result *result)
{
    int e=ddx_mode(mode,crtc,result);
    /* fx-vmvbe: VBox's BIOS stores BX & 01FFh and 4F03h returns that
     * BDA word without D14. Keep the flag check for every other BIOS and
     * every other readback mismatch. 4F02h and the mode decoder still
     * have to succeed, with a linear ModeInfoBlock. */
    bool vbox = g_boot.display.vbe_version == 0x200 &&
        (g_boot.vbe_ctrl[20] | (unsigned)g_boot.vbe_ctrl[21] << 8) == 3 &&
        !memcmp(g_boot.display.oem,"VirtualBox VESA BIOS",sizeof("VirtualBox VESA BIOS"));
    if (!e) {
        /* A windowed mode is set and read back without D14. */
        unsigned expected=mode|(result->linear ? 0x4000u : 0u);
        if (vbox && result->linear && result->current == mode) expected=mode;
        if ((result->current&mask)!=expected) e=-V86_EIO;
    }
    if (!e && !result->linear) ddx_window_stale=true; /* the adapter's memory no longer matches the shadow */
    if (!e && result->info[25]==8) {
        ciuki_indexed_palette(ddx_palette);
        if (vesa_ddx_palette(0,256,ddx_palette,6)) e=-V86_EIO;
        if (ddx_transport_failed) vesa_ddx_forget();
    }
    if (!e && !result->linear)
        e=ddx_park_window();
    if (!e) {
        ddx_desktop_mode=mode; ddx_desktop_timed=crtc!=0;
        if (crtc) memcpy(ddx_desktop_crtc,crtc,59);
    }
    return e;
}
/* LeaveVT and DPMS act on an initialized screen. The loader set the boot
 * mode before the kernel: the first use runs ScreenInit on that mode. */
static int ddx_ensure(void)
{
    struct vesa_ddx_status st;
    struct vesa_ddx_result result;
    if (ddx_open()) return -V86_EIO;
    vesa_ddx_status(&st);
    if (st.state==VESA_DDX_ACTIVE) return 0;
    uint16_t mode=ddx_desktop_mode ? ddx_desktop_mode : g_boot.vbe_mode;
    return ddx_desktop(mode,ddx_desktop_timed ? ddx_desktop_crtc : 0,0x77FF,&result);
}
static int ddx_leave_vt(void)
{
    ddx_transport_failed=false;
    int e=vesa_ddx_leave_vt();
    if (ddx_transport_failed) vesa_ddx_forget();
    return e ? -V86_EIO : 0;
}

/* fx-q3lease item 6: a full-screen return and its desktop restore fallback
 * wait for the broker at most this long (the trial machine froze in a DOS
 * return with no record after desktop-restore). A holder that never releases
 * becomes a logged refusal and the machine keeps running. */
#define FULLSCREEN_END_LOCK_MS (DDX_BUDGET_MS+2000u) /* longer than any legitimate holder: one bounded DDX transaction */
int biosvm_video_switch_timing(uint16_t mode,const uint8_t crtc[59],uint8_t info[256],uint32_t *rate)
{
    if (!info || mode < 0x100 || mode >= 0x200 || !g_current || g_current == vm_thread ||
        !(read_eflags() & V86_IF)) return -EINVAL;
    int e = biosvm_init_for(drivers_input_firmware());
    if (e) return e;
    /* fx-q3lease item 6: also the desktop restore fallback of a full-screen
     * return; never an unbounded wait on the display worker. */
    if (!kmutex_lock_until(&request_mutex,deadline_after_ms(FULLSCREEN_END_LOCK_MS))) {
        klog("[biosvm] step=switch state=broker-timeout mode=%x error=%d bound_ms=%u",mode,-V86_ETIMEDOUT,FULLSCREEN_END_LOCK_MS);
        return -V86_ETIMEDOUT;
    }
    if (fullscreen_video) { e=-EBUSY; goto done; }
    if (family_disabled(BIOS_VIDEO)) { e = -V86_EIO; goto done; }
    if ((e = video_owner("switch")) || (e = claim_video())) goto done;
    bool recovery = video_recovering;
    struct vesa_ddx_result result;
    ddx_enter(false,false); ddx_panel_phase="firmware-vbe";
    /* Desktop mode: VESAScreenInit the first time, then VESASwitchMode.
     * The driver keeps display memory (D15) and selects the linear frame
     * buffer (D14); fbdev clears the new mode itself (fx-q3vbe). */
    if (crtc && (!rate || g_boot.display.vbe_version<0x300)) e=-EOPNOTSUPP;
    else {
        ddx_timing_limits=crtc!=0;
        e=ddx_desktop(mode,crtc,0x77FF,&result);
        ddx_timing_limits=false;
    }
    if (!e) memcpy(info,result.info,256);
    ddx_leave();
    e = video_finish(e, recovery);
    if(!e && crtc)*rate=result.refresh_millihz;
done:
    kmutex_unlock(&request_mutex);
    return e;
}

int biosvm_video_switch(uint16_t mode,uint8_t info[256])
{ return biosvm_video_switch_timing(mode,NULL,info,NULL); }

/* Last-resort VGA console. Use the same serialized VM, port leases and
 * deadline as VBE; never resurrect a quarantined firmware family. */
int biosvm_video_text(void)
{
    if (!g_current || g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    /* VBE controller capabilities D1 means the controller is not VGA compatible. */
    if (!(g_boot.flags&CBI_F_VBE_CTRL_VALID) || (g_boot.vbe_ctrl[10]&2)) return -EOPNOTSUPP;
    int e=biosvm_init_for(drivers_input_firmware());
    if (e) return e;
    kmutex_lock(&request_mutex);
    if (fullscreen_video || family_disabled(BIOS_VIDEO)) { e=-V86_EIO; goto done_text; }
    if ((e=video_owner("text")) || (e=claim_video())) goto done_text;
    bool recovery=video_recovering;
    uint32_t *pt=P2V(low_pt);
    for (uint32_t p=0xA0000;p<0xC0000;p+=PAGE_SIZE) pt[p>>12]=p|PTE_P|PTE_U|PTE_W|PTE_PCD|PTE_PWT;
    video_active=true; firmware.io=video_io; firmware.max_call_ms=2000;
    ddx_hardware_changed();
    uint64_t deadline=deadline_after_ms(2000);
    struct biosvm_regs r={.interrupt=0x10,.eax=3};
    /* fx-panelbios: the last-resort console keeps the panel lit too (its
     * register; the text path runs outside a DDX budget). */
    struct ciuki_panel_guard panel={0};
    bool guarded=panel_guarded(0x10,3,0);
    if (guarded) ciuki_panel_guard_begin(&panel_io,&panel);
    e=submit(&r,2000,0);
    if (!e && guarded) panel_restore(&panel,false,"text");
    if (!e && !deadline_passed(deadline)) {
        r=(struct biosvm_regs){.interrupt=0x10,.eax=0x0f00};
        e=submit(&r,(uint32_t)(deadline-deadline_after_ms(0)),0);
        if (!e && ((r.eax&0x7f)!=3 || ((r.eax>>8)&255)!=80 || ((r.ebx>>8)&255)!=0)) e=-V86_EIO;
    } else if (!e) e=-V86_ETIMEDOUT;
    video_active=false; firmware.io=0; firmware.max_call_ms=0;
    for (uint32_t p=0xA0000;p<0xC0000;p+=PAGE_SIZE) pt[p>>12]=0;
    e=video_finish(e,recovery);
done_text:
    kmutex_unlock(&request_mutex);
    return e;
}

/* G10: caller has stopped acceleration and suspended scanout ownership.
 * VESADisplayPowerManagementSet (VBE/PM 4F10h BL=01h) on the active screen. */
int biosvm_video_dpms(unsigned state)
{
    if (state!=0 && state!=1 && state!=4) return -EINVAL;
    int e=biosvm_video_prepare();
    if (e) return e;
    kmutex_lock(&request_mutex);
    if (fullscreen_video || video_recovering) { e=-EBUSY; goto done; }
    if ((e=video_owner("dpms")) || (e=claim_video())) goto done;
    ddx_enter(false,false); ddx_panel_phase="dpms";
    e=ddx_ensure();
    if (!e) {
        ddx_transport_failed=false;
        e=vesa_ddx_dpms(state==4 ? 3 : state); /* X DPMSModeOn/Standby/Off */
        struct vesa_ddx_status st;
        struct vesa_ddx_request q;
        vesa_ddx_status(&st);
        if (!e && !state && ddx_request(st.mode,NULL,&q) && !q.linear) e=ddx_park_window();
        if (ddx_transport_failed) vesa_ddx_forget();
        if (e && e!=-EOPNOTSUPP) e=-EIO;
    } else e=-EIO;
    ddx_leave();
    if (video_finish(0,false)) e=-EIO;
done:
    kmutex_unlock(&request_mutex); return e;
}

/* fx-panelbios: the boot's BIOS synchronization. The boot found the Savage
 * panel dark and lit it by its register before this broker existed (T23
 * boots 77-78: sr31=00->10); the video BIOS still has the panel off, and
 * every later mode set it performs turns it off again. Tell the BIOS the
 * upstream way (SavageSetPanelEnabled, ciuki/panel.h), the register
 * standing as the fallback. Same leases and gates as biosvm_video_text:
 * the caller (display_panel_boot_sync) holds a fbdev change transaction. */
int biosvm_video_panel_sync(bool stale, struct ciuki_panel_fix *out)
{
    if (!out || !g_current || g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    if (g_boot.panel_source!=CBI_PANEL_SAVAGE) return -EOPNOTSUPP;
    int e=biosvm_init_for(drivers_input_firmware());
    if (e) return e;
    if (!kmutex_lock_until(&request_mutex,deadline_after_ms(FULLSCREEN_END_LOCK_MS))) return -V86_ETIMEDOUT;
    if (fullscreen_video || video_recovering) { e=-EBUSY; goto done_panel; }
    if (family_disabled(BIOS_VIDEO)) { e=-V86_EIO; goto done_panel; }
    if ((e=video_owner("panel")) || (e=claim_video())) goto done_panel;
    ddx_enter(false,false); ddx_panel_phase="boot-bios";
    const struct ciuki_panel_bios s3={0,panel_s3};
    (void)ciuki_panel_savage_sync(&panel_io,&s3,stale,out);
    panel_bios_learn(out,"boot-bios"); /* fx-duke3dperf round 2 */
    ddx_leave();
    ddx_hardware_changed(); /* the VESA driver re-reads the screen at its next use */
    /* fx-panelbios round 2: a 4F14h call that did not complete (fault,
     * timeout, spent budget) is this transaction's failure: video_finish
     * keeps an armed recovery's leases, a quarantined family stays so, and
     * the caller records no success. A BIOS refusal is in out->bios_error. */
    e=video_finish(out->transport_error,false);
done_panel:
    kmutex_unlock(&request_mutex);
    return e;
}

/* fx-vesaddx: present the RAM shadow of a windowed (banked) desktop. fbdev
 * calls this from its window task; the driver writes only what differs from
 * the adapter's content, through VESAWindowWindowed/VESABankSwitch (one
 * 4F05h per granularity step). An exclusive lease, a recovery in progress or
 * a busy accelerator skip the round (-EBUSY); the next one catches up. */
int biosvm_video_window_sync(const void *surface, uint32_t bytes, uint32_t *written)
{
    if (written) *written=0;
    if (!surface || !bytes || !g_current || g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    int e=biosvm_video_prepare();
    if (e) return e;
    kmutex_lock(&request_mutex);
    if (fullscreen_video || video_claimed || video_recovering || family_disabled(BIOS_VIDEO)) { e=-EBUSY; goto done_sync; }
    struct vesa_ddx_status st;
    vesa_ddx_status(&st);
    if (!ddx_opened || st.state!=VESA_DDX_ACTIVE) { e=-EBUSY; goto done_sync; }
    /* An unchanged frame costs a comparison: no lease, no firmware entry. */
    if (!ddx_window_stale && !vesa_ddx_shadow_changed(surface,bytes)) { e=0; goto done_sync; }
    if ((e=video_owner("window")) || (e=claim_video())) goto done_sync;
    ddx_enter(false,false);
    bool force=ddx_window_stale;
    e=vesa_ddx_shadow_sync(surface,bytes,force,written);
    if (!e) e=ddx_park_window();
    if (e && e!=-EINVAL) ddx_window_stale=true; /* the copied shadow may precede a refused bank */
    if (ddx_transport_failed) vesa_ddx_forget();
    else if (!e) ddx_window_stale=false;
    ddx_leave();
    e=video_finish(e ? -V86_EIO : 0,false);
done_sync:
    kmutex_unlock(&request_mutex);
    return e;
}

/* fx-hlplay round 4: the page flip of a present lease on an adapter with
 * no accelerator (fbdev_flip_show): the VESA driver's AdjustFrame, upstream
 * VBESetDisplayStart(.., TRUE), VBE 4F07h BL=80h. fbdev calls it without
 * its presenter. Only while the VESA driver's screen is active and no
 * accelerator, full-screen session, recovery or other video claim owns the
 * adapter (fbdev_flip_firmware_ready); otherwise -EBUSY and the lease keeps
 * the page it shows. */
int biosvm_video_display_start(uint32_t x, uint32_t y)
{
    if (!g_current || g_current==vm_thread || !(read_eflags()&V86_IF) || x>0xffff || y>0xffff) return -EINVAL;
    int e=biosvm_video_prepare();
    if (e) return e;
    kmutex_lock(&request_mutex);
    struct vesa_ddx_status st;
    vesa_ddx_status(&st);
    if (fullscreen_video || video_claimed || video_recovering || family_disabled(BIOS_VIDEO) ||
        !ddx_opened || st.state!=VESA_DDX_ACTIVE || !fbdev_flip_firmware_ready || !fbdev_flip_firmware_ready()) {
        e=-EBUSY; goto done_start;
    }
    if ((e=claim_video())) goto done_start;
    ddx_enter(false,false);
    e=vesa_ddx_adjust_frame((int)x,(int)y);
    if (ddx_transport_failed) vesa_ddx_forget();
    ddx_leave();
    e=video_finish(e ? -V86_EIO : 0,false);
done_start:
    kmutex_unlock(&request_mutex);
    return e;
}

/* fx-ddraw8: the palette of an 8-bpp present lease set by the video BIOS
 * (T23 upd12f: Worms Armageddon, mode 101h 640x480x8, path firmware-vbe).
 * Windows 98 loads a palettised primary's IDirectDrawPalette::SetEntries
 * into the DAC; X does the same for a PseudoColor screen through the
 * driver's LoadPalette (xf86cmap.c CMapRefreshColors -> VESALoadPalette,
 * xf86-video-vesa 2.3.0: VBESetGetPaletteData, VBE 3.0 function 09h with
 * BL=80h "during vertical retrace"). Same admission as the page flip: the
 * VESA screen must be active and no accelerator, full-screen session,
 * recovery or other video claim may own the adapter. */
int biosvm_video_palette(unsigned first, unsigned count, const uint8_t *bgr0)
{
    if (!bgr0 || !count || first>255 || count>256-first) return -EINVAL;
    if (!g_current || g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    int e=biosvm_video_prepare();
    if (e) return e;
    kmutex_lock(&request_mutex);
    struct vesa_ddx_status st;
    vesa_ddx_status(&st);
    if (fullscreen_video || video_claimed || video_recovering || family_disabled(BIOS_VIDEO) ||
        !ddx_opened || st.state!=VESA_DDX_ACTIVE) {
        e=-EBUSY; goto done_palette;
    }
    if ((e=claim_video())) goto done_palette;
    ddx_enter(false,false);
    e=vesa_ddx_palette(first,count,bgr0,8);
    bool indexed=e!=-ENODEV; /* vesa_ddx_palette: not an indexed screen (XDDX_ENODEV) */
    if (ddx_transport_failed) vesa_ddx_forget();
    ddx_leave();
    e=video_finish(e ? -V86_EIO : 0,false);
    if (!indexed) e=-ENODEV;
done_palette:
    kmutex_unlock(&request_mutex);
    return e;
}

void *biosvm_video_window_panic(uint32_t *bytes)
{
    *bytes=0;
    if (video_active || fullscreen_video || video_recovering || family_disabled(BIOS_VIDEO) || power_video_left)
        return 0;
    void *window=__atomic_load_n(&ddx_panic_window,__ATOMIC_ACQUIRE);
    if (window) *bytes=ddx_panic_bytes;
    return window;
}

/* Suspend and resume are a VT switch of the driver: VESALeaveVT restores
 * the state ScreenInit saved, VESAEnterVT sets the desktop mode again. */
int biosvm_video_power_state(bool restore)
{
    int e=biosvm_video_prepare();if(e)return e;
    kmutex_lock(&request_mutex);
    if(fullscreen_video || video_claimed || family_disabled(BIOS_VIDEO)){e=-EBUSY;goto out_power;}
    if((e=video_owner("power-state")) || (e=claim_video()))goto out_power;
    ddx_enter(false,false); ddx_panel_phase="power";
    if(!restore){
        power_video_left=false;
        e=ddx_ensure();
        if(!e)e=ddx_leave_vt();
        if(!e)power_video_left=true;
        /* Without a usable driver state the display service reprograms
         * the mode on resume; only an execution fault refuses the suspend. */
        else if(!ddx_transport_failed)e=-EOPNOTSUPP;
    }else if(!power_video_left)e=-EOPNOTSUPP;
    else {
        struct vesa_ddx_result result;
        uint16_t mode=ddx_desktop_mode ? ddx_desktop_mode : g_boot.vbe_mode;
        ddx_panel_resume=true; /* fx-panelbios round 2 (ddx_int10) */
        panel_bios_dark=false; /* fx-duke3dperf round 2: ask the BIOS again after the power transition */
        e=ddx_desktop(mode,ddx_desktop_timed ? ddx_desktop_crtc : 0,0x77FF,&result);
        power_video_left=false;
    }
    ddx_leave();
    e=video_finish(e,false);
out_power:
    kmutex_unlock(&request_mutex);return e;
}
void biosvm_video_state_snapshot(struct biosvm_video_state *out)
{
    /* Small diagnostic copy; the mutex may never have been initialized. */
    uint32_t flags=irq_save();
    *out=video_state;
    irq_restore(flags);
}

/* f3-20/fx-biosvm2: persistent display ownership for an exclusive client,
 * no guest forwarding. The VGA leases stay claimed between begin and end. */
/* DOS inventory and mode setting are separate from the desktop driver's
 * filtered X screen. The DDX leaves the desktop once per lease (no restore:
 * ddx_hand_over) and EnterVT sets it again at the end; DOS modes in between
 * retain its snapshot and the existing VGA claims. */
static bool fullscreen_known(uint16_t mode, bool *packed)
{
    bool standard=mode<=3 || mode==0x0D || mode==0x0E || mode==0x10 || mode==0x11 || mode==0x12 || mode==0x13;
    *packed=dos_video_native_legacy(mode);
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++)
        if (g_boot.display.modes[i].id==mode) *packed=true;
    return standard || *packed;
}
static struct {
    unsigned granularity, size, number, offset, bank, bytes;
    bool configured, valid;
} fullscreen_window;
/* Queue evidence on a retained lease. Entry and recovery remain durable;
 * neither logging nor disk draining consumes the firmware's 2 s budget. */
static int fullscreen_call(struct biosvm_regs *r, bool vbe)
{
    bool retained=fullscreen_video;
    int e=retained ? display_fullscreen_record("bios-call",0) : display_fullscreen_checkpoint("bios-call",0);
    if (e) return e;
    if (!ddx_budget) return -V86_ETIMEDOUT;
    if (!(g_boot.flags&CBI_F_SMBIOS_QEMU)) log_regs("fullscreen","in",r);
    uint64_t begin=deadline_after_ms(0);
    uint64_t io=firmware.stats.insn[V86_IN]+firmware.stats.insn[V86_OUT]+
        firmware.stats.insn[V86_INS]+firmware.stats.insn[V86_OUTS];
    unsigned function=(uint16_t)r->eax;
    video_tx_count(r,true);
    e=submit(r,ddx_budget<DDX_CALL_MS ? ddx_budget : DDX_CALL_MS,0);
    uint64_t elapsed=deadline_after_ms(0)-begin;
    ddx_budget=elapsed>=ddx_budget ? 0 : ddx_budget-(uint32_t)elapsed;
    if (!e && vbe && (uint16_t)r->eax!=0x004F) e=-V86_EIO;
    if (!(g_boot.flags&CBI_F_SMBIOS_QEMU)) log_regs("fullscreen","out",r);
    klog("[biosvm] fullscreen_exec fn=%04x elapsed_ms=%llu io_traps=%llu result=%d",function,elapsed,
        firmware.stats.insn[V86_IN]+firmware.stats.insn[V86_OUT]+
        firmware.stats.insn[V86_INS]+firmware.stats.insn[V86_OUTS]-io,e);
    /* fx-duke3dperf round 2: which ports the BIOS trapped on (VGA ports are
     * lent and never trap): virtual PIT/61h delay loops or other devices.
     * Boot 93: 633 traps in mode 13h's 462 ms, 558 in 4F02h 103h's 1111 ms,
     * not named. The three most trapped of the call's first VIDEO_PORTS
     * distinct ports (port, r/w, count; 0000-0: none). */
    if (elapsed>=100 && video_port_count) {
        unsigned top[3]={VIDEO_PORTS,VIDEO_PORTS,VIDEO_PORTS};
        for (unsigned i=0;i<video_port_count;i++)
            for (unsigned k=0;k<3;k++)
                if (top[k]==VIDEO_PORTS || video_ports[i].count>video_ports[top[k]].count) {
                    for (unsigned j=2;j>k;j--) top[j]=top[j-1];
                    top[k]=i; break;
                }
        uint16_t p[3]; char w[3]; uint32_t n[3];
        for (unsigned k=0;k<3;k++) {
            bool on=top[k]<VIDEO_PORTS;
            p[k]=on ? video_ports[top[k]].port : 0; n[k]=on ? video_ports[top[k]].count : 0;
            w[k]=!on ? '-' : video_ports[top[k]].write ? 'w' : 'r';
        }
        klog("[biosvm] fullscreen_ports fn=%04x distinct=%u dropped=%u top=%04x%c%u,%04x%c%u,%04x%c%u",function,
             video_port_count,video_port_dropped,p[0],w[0],n[0],p[1],w[1],n[1],p[2],w[2],n[2]);
    }
    int logged=retained ? display_fullscreen_record("bios-return",e) : display_fullscreen_checkpoint("bios-return",e);
    return e ? e : logged;
}
static void fullscreen_window_configure(const uint8_t info[256])
{
    if (info[0]&0x80) return;
    unsigned gran=info[4]|(unsigned)info[5]<<8, size=info[6]|(unsigned)info[7]<<8;
    unsigned bank=(info[2]&5)==5 ? 0 : 1;
    unsigned start=(info[8+2*bank]|(unsigned)info[9+2*bank]<<8)<<4;
    unsigned bytes=g_boot.display.vram_bytes;
    if (bytes>DOS_VBE_BYTES) bytes=DOS_VBE_BYTES;
    if ((info[0]&0x19)!=0x19 || (info[2+bank]&5)!=5 || !gran || gran>size || size>64 ||
        start<0xA0000 || start+size*1024>0xC0000 || !bytes) return;
    fullscreen_window.granularity=gran*1024;fullscreen_window.size=size*1024;
    fullscreen_window.number=bank;fullscreen_window.offset=start;
    fullscreen_window.bytes=bytes;fullscreen_window.configured=true;
}
static int fullscreen_set_mode(uint16_t mode, bool packed, const uint8_t crtc[59], uint8_t info[256])
{
    if (crtc && (!packed || g_boot.display.vbe_version<0x300)) return -EOPNOTSUPP;
    memset(&fullscreen_window,0,sizeof(fullscreen_window));
    bool linear=true;
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++)
        if (g_boot.display.modes[i].id==mode) linear=g_boot.display.modes[i].linear;
    unsigned model=linear ? 0x4000 : 0;
    struct biosvm_regs r={.interrupt=0x10,.eax=packed ? 0x4F02 : mode,.ebx=packed ? mode|model : 0};
    if (crtc) {
        memcpy(P2V(BIOSVM_SCRATCH+0x900),crtc,59);
        r.ebx|=0x800;r.es=BIOSVM_SCRATCH>>4;r.edi=0x900;
    }
    /* Only these validated client calls lend the native VGA I/O bitmap.
     * The shared desktop DDX transport keeps its ordinary policy. */
    fullscreen_io=true;ddx_budget=DDX_CALL_MS;
    int e=fullscreen_call(&r,packed);
    fullscreen_dac_bits=6; /* VBE mode setting resets DAC precision */
    if (!e) {
        r=(struct biosvm_regs){.interrupt=0x10,.eax=packed ? 0x4F03 : 0x0F00};
        e=fullscreen_call(&r,packed);
        if (!e && (packed ? (r.ebx&0x7FFF)!=(mode|model) : (r.eax&0x7F)!=mode)) e=-V86_EIO;
    }
    if (!e && packed) {
        memset(P2V(BIOSVM_SCRATCH+0x800),0,256);
        r=(struct biosvm_regs){.interrupt=0x10,.eax=0x4F01,.ecx=mode,.es=BIOSVM_SCRATCH>>4,.edi=0x800};
        e=fullscreen_call(&r,true);
        if (!e) { memcpy(info,P2V(BIOSVM_SCRATCH+0x800),256);fullscreen_window_configure(info); }
    }
    return e;
}
/* fx-duke3dperf round 2: the desktop screen's part of a DOS full-screen
 * entry. Windows 98 disables the display driver and lets the DOS VM's own
 * INT 10h set its mode (Windows 3.1 DDK Virtual Device Adaptation Guide:
 * the VDD saves the VM's video state and the display driver repaints at
 * the return); the X server's VT switch (VESALeaveVT) instead restores the
 * console state ScreenInit saved, here the desktop mode itself, with a
 * 4F04h DL=02h and a second 4F02h of mode 118h that the client's mode set
 * overwrites in the next call: T23 boot 93 s2, 42 + 457 ms of BIOS time
 * and 416 ms of panel repair before mode 3. The screen now leaves without
 * that restore (vesa_ddx_release, no hardware access); the return's
 * EnterVT sets the desktop mode as before. A screen not initialized yet
 * (the first entry of a boot: the loader set the boot mode, the boot's
 * panel sync forgot the driver's screen) still runs ScreenInit, which
 * takes the desktop snapshot that suspend (VESALeaveVT) and CloseScreen
 * restore. Returns which: "init", "kept" or "away" (already released). */
static int ddx_hand_over(const char **screen)
{
    struct vesa_ddx_status st;
    *screen="-";
    if (ddx_open()) return -V86_EIO;
    vesa_ddx_status(&st);
    if (st.state==VESA_DDX_AWAY) { *screen="away"; return 0; }
    *screen=st.state==VESA_DDX_ACTIVE ? "kept" : "init";
    int e=st.state==VESA_DDX_ACTIVE ? 0 : ddx_ensure();
    if (!e && vesa_ddx_release()) e=-V86_EIO;
    return e;
}
/* fx-e500vid containment: the last full-screen entry failed and left the
 * adapter exactly as the desktop had it: no mode set, state restore or
 * panel call was issued (video_tx), no port write reached the adapter
 * (video_io_policy) and no call ran with the native VGA bitmap. The mode in
 * force is then still the desktop's.
 * Round 2 (lead decision: the decisive criterion is that the mode in force
 * can be re-applied through the native path): a failed entry whose every
 * write is in the journal (undo_note_vga) gets its registers put back by
 * the kernel itself, newest first (so a CR11 protection bit or a Misc
 * Output I/O-select change is undone after the registers written under
 * it), then read back. fullscreen_failed: the last entry failed and its
 * record has not been consumed. */
static bool fullscreen_untouched, fullscreen_failed;
static int undo_replay(void)
{
    for (unsigned i=video_undo_count;i--;) {
        uint16_t port=video_undo[i].port;
        if (video_undo[i].kind==UNDO_DATA) { outb((uint16_t)(port-1),video_undo[i].index); outb(port,video_undo[i].value); }
        else outb(port,video_undo[i].value);
    }
    bool colour=inb(0x3CC)&1u;
    int e=0;
    for (unsigned i=0;i<video_undo_count && !e;i++) {
        uint16_t port=video_undo[i].port;
        if (video_undo[i].kind==UNDO_MISC) { if (inb(0x3CC)!=video_undo[i].value) e=-EIO; continue; }
        if (video_undo[i].kind!=UNDO_DATA || (port==0x3B5 && colour) || (port==0x3D5 && !colour)) continue;
        outb((uint16_t)(port-1),video_undo[i].index);
        if (inb(port)!=video_undo[i].value) e=-EIO;
    }
    for (unsigned i=video_undo_count;i--;) /* the read-back moved the index registers */
        if (video_undo[i].kind==UNDO_INDEX) outb(video_undo[i].port,video_undo[i].value);
    return e;
}
/* Every VGA range is free or still held by firmware-video (its leases,
 * quarantined ones included): nobody else programs the adapter yet. */
static bool undo_owner_clear(void)
{
    return registry_port_free(CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END,"firmware-video") &&
           registry_port_free(CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END,"firmware-video");
}
/* fx-chromerec Part 8 (review r5 finding 2): claim_video quarantines the
 * video family for the boot when another owner still holds a VGA range.
 * A caller that may run beside such an owner (the held DOS session's text
 * step and its firmware return) asks first and keeps the family usable.
 * Part 9 (review r6 finding 5): every range claim_video claims, so also the
 * A0000h-BFFFFh window and, under QEMU, the Bochs DISPI ports 1CEh-1D1h.
 * undo_owner_clear (the ports only) stays the mode-in-force rule. */
bool biosvm_video_vga_free(void)
{
    return undo_owner_clear() && registry_range_free(RES_MMIO,0xA0000,0xC0000,"firmware-video") &&
           (!dispi_present() || registry_range_free(RES_PORT,0x1CE,0x1D2,"firmware-video"));
}
int biosvm_video_fullscreen_reapply(void)
{
    /* Combined round (review VID-1): the same bound as the DOS return
     * (fx-q3lease item 6). The display calls this right after
     * biosvm_video_fullscreen_end failed; when a holder never releases the
     * broker, an unbounded wait here froze the display thread before its
     * restore() fallback. On timeout the step is skipped and logged. */
    if (!kmutex_lock_until(&request_mutex,deadline_after_ms(FULLSCREEN_END_LOCK_MS))) {
        struct task *holder=request_mutex.owner;
        klog("[biosvm] step=mode_in_force state=broker-timeout error=%d bound_ms=%u holder=%s",
             -V86_ETIMEDOUT,FULLSCREEN_END_LOCK_MS,holder ? holder->name : "-");
        return -V86_ETIMEDOUT;
    }
    int e=-EIO;
    const char *how;
    if (!fullscreen_failed || fullscreen_video) { e=-EINVAL; how="no_failed_entry"; }
    else if (fullscreen_untouched) { e=0; how="untouched"; }
    else if (video_undo_why) how=video_undo_why;
    else if (!undo_owner_clear()) how="vga_owner";
    else { e=undo_replay(); how=e ? "readback" : "replayed"; }
    klog("[biosvm] step=mode_in_force writes=%u journal=%u port=%04x reason=%s result=%d",
         video_hw_writes,video_undo_count,video_undo_why ? video_undo_port : 0,how,e);
    fullscreen_failed=fullscreen_untouched=false;
    video_undo_count=0; video_undo_why=0;
    kmutex_unlock(&request_mutex);
    return e;
}
int biosvm_video_fullscreen_begin(uint16_t mode, uint8_t info[256])
{
    bool packed;
    if (!fullscreen_known(mode,&packed) || (packed && !info) || !g_current || g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    int e=biosvm_video_prepare();
    if (e) return e;
    kmutex_lock(&request_mutex);
    const char *screen="-";
    uint64_t began=g_ticks;
    memset(&video_tx,0,sizeof(video_tx));
    video_hw_writes=0; video_native_seen=false; fullscreen_untouched=false; fullscreen_failed=false;
    video_undo_count=0; video_undo_why=0; video_undo_port=0;
    if (fullscreen_video || video_claimed || family_disabled(BIOS_VIDEO)) { e=-EBUSY; goto done_fs; }
    if ((e=video_owner("fullscreen_begin"))) goto done_fs;
    if ((e=display_fullscreen_checkpoint("video-claim",0))) goto done_fs;
    if ((e=claim_video())) goto done_fs;
    video_journal=true; /* fx-e500vid round 2: every write of this entry */
    ddx_enter(true,false); ddx_panel_phase="dos-fullscreen";
    /* Leave the desktop for VGA and VBE clients alike. No guest mode
     * becomes a driver screen or overwrites its desktop snapshot. */
    e=ddx_hand_over(&screen);
    if (!e) {
        e=fullscreen_set_mode(mode,packed,NULL,info);
    }
    /* Driver initialization can touch hardware too. Retain the same
     * claims for rollback after any recoverable entry failure. */
    fullscreen_video=!family_disabled(BIOS_VIDEO);
    ddx_leave();
    if (!fullscreen_video && !family_disabled(BIOS_VIDEO) && release_video()) e=-V86_EIO;
    if (video_native_seen) undo_lose(0,"native");
    video_journal=false;
    fullscreen_untouched=e && !video_tx.desktop_sets && !video_tx.client_sets && !video_tx.panel &&
        !video_hw_writes && !video_native_seen;
    fullscreen_failed=e!=0;
    klog("[biosvm] fullscreen_begin mode=%x screen=%s ms=%llu bios_calls=%u desktop_sets=%u panel_calls=%u client_sets=%u panel_bios=%s result=%d port_writes=%u untouched=%u journal=%u reapply=%s",
         mode,screen,g_ticks-began,video_tx.calls,video_tx.desktop_sets,video_tx.panel,video_tx.client_sets,
         panel_bios_dark ? "dark" : "asked",e,video_hw_writes,(unsigned)fullscreen_untouched,video_undo_count,
         video_undo_why ? video_undo_why : "yes");
done_fs:
    kmutex_unlock(&request_mutex);
    return e;
}
int biosvm_video_fullscreen_timing(uint16_t mode, const uint8_t crtc[59], uint8_t info[256])
{
    bool packed;
    if (!fullscreen_known(mode,&packed) || (packed && !info) || !g_current ||
        g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    kmutex_lock(&request_mutex);
    int e=-V86_EIO;
    if (family_disabled(BIOS_VIDEO) || video_recovering) goto done_mode;
    if (!fullscreen_video || !video_claimed) goto done_mode;
    if ((e=video_owner("fullscreen_set_mode"))) goto done_mode;
    ddx_enter(true,false); ddx_panel_phase="dos-fullscreen";
    e=fullscreen_set_mode(mode,packed,crtc,info);
    ddx_leave();
    /* A fault retains/quarantines the same claims; the caller uses the
     * existing end/recovery path. */
done_mode:
    kmutex_unlock(&request_mutex);
    return e;
}
int biosvm_video_fullscreen_set_mode(uint16_t mode, uint8_t info[256])
{ return biosvm_video_fullscreen_timing(mode,NULL,info); }

int biosvm_video_fullscreen_write(uint32_t offset, const void *data, uint32_t bytes)
{
    if (!g_current || g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    kmutex_lock(&request_mutex);
    int e=-V86_EIO;
    if (!fullscreen_video || !video_claimed || video_recovering || family_disabled(BIOS_VIDEO)) goto done_write;
    if ((e=video_owner("fullscreen_write"))) goto done_write;
    if (!fullscreen_window.configured) { e=-ENODEV;goto done_write; }
    if (offset>fullscreen_window.bytes || bytes>fullscreen_window.bytes-offset) { e=-EINVAL;goto done_write; }
    ddx_enter(false,false);fullscreen_io=true;ddx_budget=DDX_CALL_MS;
    const uint8_t *src=data;
    e=0;
    while (bytes) {
        unsigned bank=offset/fullscreen_window.granularity,at=offset%fullscreen_window.granularity;
        if (!fullscreen_window.valid || fullscreen_window.bank!=bank) {
            struct biosvm_regs r={.interrupt=0x10,.eax=0x4F05,.ebx=fullscreen_window.number,.edx=bank};
            e=fullscreen_call(&r,true);
            if (e) { fullscreen_window.valid=false;break; }
            fullscreen_window.bank=bank;fullscreen_window.valid=true;
        }
        unsigned n=fullscreen_window.size-at;if (n>bytes) n=bytes;
        volatile uint8_t *dst=vm_memory(0,fullscreen_window.offset+at,n,true);
        if (!dst) { e=-V86_EIO;break; }
        for (unsigned i=0;i<n;i++) dst[i]=src ? src[i] : 0;
        offset+=n;if (src) src+=n;bytes-=n;
    }
    ddx_leave();
    if (e) e=-V86_EIO;
done_write:
    kmutex_unlock(&request_mutex);
    return e;
}
/* The exclusive client's own VBE requests (DOS VBE pass-through of the
 * services that do not set a mode). This entry never accepts a guest
 * address or opens a new device lease. Keep AH failures as BIOS status;
 * transport faults use the existing ordered full-screen recovery, and never
 * introduce a panic path. */
int biosvm_video_fullscreen_vbe(struct biosvm_regs *r,void *data,unsigned bytes)
{
    if (!r || !g_current || g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    unsigned ax=(uint16_t)r->eax,bl=r->ebx&255;
    bool output=false;
    switch (ax) {
    case 0x4F01:
        if (bytes!=256 || !data) return -EINVAL;
        output=true;
        break;
    case 0x4F05: if (fullscreen_window.configured || r->ebx>1 || bytes) return -EINVAL; break;
    case 0x4F06: if (bl>3 || bytes) return -EINVAL; break;
    case 0x4F07:
        if ((r->ebx&0xFF00) || (bl>6 && bl!=0x80 && bl!=0x82 && bl!=0x83) || bytes) return -EINVAL;
        break;
    case 0x4F08: if (bl>1 || bytes) return -EINVAL; break;
    case 0x4F09:
        if ((bl>3 && bl!=0x80) || r->ecx>256 || r->edx>256-r->ecx || bytes!=r->ecx*4 || (bytes && !data)) return -EINVAL;
        output=bl==1 || bl==3;
        break;
    case 0x4F0B: if (bl || bytes) return -EINVAL; break;
    default: return -EINVAL;
    }
    if (ax==0x4F01 || ax==0x4F0B) {
        unsigned mode=(uint16_t)(ax==0x4F01 ? r->ecx : r->edx);
        bool found=dos_video_native_legacy(mode);
        for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++)
            if (g_boot.display.modes[i].id==mode) found=true;
        if (!found) return -EOPNOTSUPP;
    }
    kmutex_lock(&request_mutex);
    int e=-V86_EIO;
    if (!fullscreen_video || !video_claimed || family_disabled(BIOS_VIDEO) || video_recovering) goto done_vbe;
    if ((e=video_owner("fullscreen_vbe"))) goto done_vbe;
    struct biosvm_regs call=*r;
    call.interrupt=0x10; call.ds=call.es=call.fs=call.gs=0;
    if (bytes) {
        if (output) memset(P2V(BIOSVM_SCRATCH+0x900),0,bytes);
        else memcpy(P2V(BIOSVM_SCRATCH+0x900),data,bytes);
        call.es=BIOSVM_SCRATCH>>4; call.edi=0x900;
    }
    video_aperture(true);fullscreen_io=true;
    /* submit's deadline contains a BIOS retrace wait, including broken or
     * disconnected displays. Do not replace it with a synthetic timer. */
    e=submit(&call,2000,0);
    video_aperture(false);
    if (ax==0x4F05) fullscreen_window.valid=false;
    if (!e) {
        if (ax==0x4F08 && (uint16_t)call.eax==0x004F) fullscreen_dac_bits=(call.ebx>>8)&255;
        r->eax=call.eax; r->ebx=call.ebx; r->ecx=call.ecx; r->edx=call.edx;
        if (output && (uint16_t)call.eax==0x004F && bytes) memcpy(data,P2V(BIOSVM_SCRATCH+0x900),bytes);
    }
done_vbe:
    kmutex_unlock(&request_mutex);
    return e;
}
/* Kernel display driver firmware calls borrow the owner's exact active VGA,
 * aperture and register leases. The caller pins its display transaction and
 * has stopped command producers. No registry owner or guest permission changes. */
static bool xddx_leases_valid(const struct xddx_bios_lease *l)
{
    if (!l) return false;
    bool mono=false,color=false,aperture=false,registers=false;
    for (unsigned i=0;i<XDDX_BIOS_LEASES;i++) {
        const struct resource *r=l->handles[i]>=0 ? registry_get(l->handles[i]) : NULL;
        if (!r || r->generation!=l->generations[i] || r->state!=RS_ACTIVE) return false;
        if (r->type==RES_PORT && r->start==CIUKI_VGA_MONO_FIRST && r->end==CIUKI_VGA_MONO_END) mono=true;
        else if (r->type==RES_PORT && r->start==CIUKI_VGA_COLOR_FIRST && r->end==CIUKI_VGA_COLOR_END) color=true;
        else if (r->type==RES_MMIO && r->start==0xa0000 && r->end==0xc0000) aperture=true;
        else if (r->type==RES_MMIO && r->start>=0x100000 && r->end>r->start) registers=true;
        else return false;
    }
    return mono && color && aperture && registers;
}
int biosvm_xddx_quarantine(const struct xddx_bios_lease *lease)
{
    if(!initialized || !lease || !g_current || g_current==vm_thread)return -EINVAL;
    if(!kmutex_lock_until(&request_mutex,deadline_after_ms(100)))return -V86_ETIMEDOUT;
    int e=0;
    for(unsigned i=0;i<XDDX_BIOS_LEASES;i++) {
        const struct resource *r=lease->handles[i]>=0?registry_get(lease->handles[i]):NULL;
        if(!r || r->generation!=lease->generations[i] || r->state==RS_RELEASED){e=-V86_EIO;break;}
    }
    if(!e){
        quarantine_family(BIOS_VIDEO,"ddx_restore_failed");
        for(unsigned i=0;i<XDDX_BIOS_LEASES;i++)registry_quarantine(lease->handles[i],lease->generations[i]);
    }
    kmutex_unlock(&request_mutex);return e;
}
static int biosvm_xddx_call(const struct xddx_bios_lease *lease,struct biosvm_regs *r,void *data,unsigned bytes)
{
    uint64_t requested=firmware_clock_us();
    if (lease && lease->cost) *lease->cost=(struct xddx_bios_cost){0};
    if (!xddx_bios_request(r,bytes) || (bytes && !data) || !g_current ||
        g_current==vm_thread || !(read_eflags()&V86_IF) || !initialized ||
        !xddx_leases_valid(lease)) return -EINVAL;
    uint64_t now=deadline_after_ms(0);
    if (lease->deadline_ms<=now || lease->deadline_ms-now>5000) return -V86_ETIMEDOUT;
    if (!kmutex_lock_until(&request_mutex,lease->deadline_ms)) {
        if (lease->cost) {
            lease->cost->wall_us=meter_u32(firmware_clock_us()-requested);
            lease->cost->queue_us=lease->cost->wall_us;
        }
        return -V86_ETIMEDOUT;
    }
    uint32_t queue_us=meter_u32(firmware_clock_us()-requested);
    int e=-V86_EIO;
    if (fullscreen_video || video_claimed || video_active || family_disabled(BIOS_VIDEO) ||
        video_recovering || !xddx_leases_valid(lease)) goto xddx_done;
    bool executed=false;
    struct biosvm_regs call=*r;
    call.ds=call.es=call.fs=call.gs=0;
    if (bytes) {
        memset(P2V(BIOSVM_SCRATCH+0x800),0,1026);
        if ((uint16_t)call.eax==0x4f00) memcpy(P2V(BIOSVM_SCRATCH+0x800),"VBE2",4);
        if ((uint16_t)call.eax==0x4f09 && ((call.ebx&255)!=1 && (call.ebx&255)!=3))
            memcpy(P2V(BIOSVM_SCRATCH+0x800),data,bytes);
        call.es=BIOSVM_SCRATCH>>4;call.edi=0x800;
    }
    ddx_enter(false,false); ddx_panel_phase="savage-ddx";
    now=deadline_after_ms(0);
    if (now>=lease->deadline_ms) e=-V86_ETIMEDOUT;
    else {
        uint64_t left=lease->deadline_ms-now;
        executed=true;ddx_budget=(uint32_t)(left>2000 ? 2000 : left);
        struct xddx_regs x={.num=call.interrupt,.ax=call.eax,.bx=call.ebx,.cx=call.ecx,.dx=call.edx,.si=call.esi,.di=call.edi,.es=call.es};
        /* fx-biosfast: the leased VGA ports run natively for this call
         * (xddx_native_io), and its cost is metered for the caller. */
        xddx_native_io=true; video_meter_begin();
        e=ddx_int10(NULL,&x);
        video_meter_end(lease->cost); xddx_native_io=false;
        call.eax=x.ax;call.ebx=x.bx;call.ecx=x.cx;call.edx=x.dx;call.esi=x.si;call.edi=x.di;call.es=x.es;
    }
    ddx_leave();
    if(executed)ddx_hardware_changed(); /* Savage may have changed the VESA screen state. */
    if (!xddx_leases_valid(lease) && !e) e=-V86_EIO;
    if (!e && bytes && (uint16_t)call.eax==0x004f) {
        uint8_t *buffer=P2V(BIOSVM_SCRATCH+0x800);
        if ((uint16_t)r->eax==0x4f00) {
            uint32_t far;memcpy(&far,buffer+14,4);
            uint32_t physical=(far>>16)*16+(far&65535);
            unsigned count=0;
            while (count<=256) {
                uint32_t p=physical+count*2;
                if (p<0x400 || p>0xffffe || !(((uint32_t *)P2V(low_pt))[p>>12]&PTE_P)) { e=-V86_EIO;break; }
                uint16_t mode;memcpy(&mode,P2V(p),2);memcpy(buffer+512+count*2,&mode,2);
                if (mode==0xffff) break;
                if (count++==256) { e=-V86_EIO;break; }
            }
            /* Never export a firmware pointer to the kernel DDX adapter. */
            memset(buffer+6,0,4);memset(buffer+14,0,4);memset(buffer+22,0,12);
        }
        if (!e) memcpy(data,buffer,bytes);
    }
    if (!e) { *r=call;r->ds=r->es=r->fs=r->gs=0; }
    else if (executed) {
        quarantine_family(BIOS_VIDEO,"ddx_firmware_failed");
        for (unsigned i=0;i<XDDX_BIOS_LEASES;i++) registry_quarantine(lease->handles[i],lease->generations[i]);
    }
xddx_done:
    if (lease->cost) {
        lease->cost->wall_us=meter_u32(firmware_clock_us()-requested);
        lease->cost->queue_us=queue_us;
    }
    kmutex_unlock(&request_mutex);
    return e;
}

/* Borrow the canonical X server broker with exact resource generations. No
 * second VM endpoint or independent interrupt executor is created. */
static int ddx_borrowed_data(void *ctx,struct xddx_regs *x,void *data,unsigned bytes)
{
    struct biosvm_regs r={.interrupt=x->num,.eax=x->ax,.ebx=x->bx,.ecx=x->cx,.edx=x->dx,.esi=x->si,.edi=x->di,.es=x->es};
    int e=biosvm_xddx_call(ctx,&r,data,bytes);
    if(!e){x->ax=r.eax;x->bx=r.ebx;x->cx=r.ecx;x->dx=r.edx;x->si=r.esi;x->di=r.edi;x->es=r.es;}
    return e;
}
static int ddx_borrowed_int10(void *ctx,struct xddx_regs *x)
{ return ddx_borrowed_data(ctx,x,NULL,0); }
void biosvm_xddx_services(const struct xddx_bios_lease *lease,struct xddx_services *out)
{ *out=(struct xddx_services){.ctx=(void *)lease,.int10=ddx_borrowed_int10,.int10_data=ddx_borrowed_data}; }

/* Native VBEExtendedInit/vbeDoEDID use a retained real-mode page. Marshal
 * only their read-only queries through the normalized borrowed broker;
 * firmware pointers are never exposed to the DDX. */
static void *ddx_ddc_page(void *ctx,uint32_t linear,unsigned bytes)
{
    (void)ctx;
    if (!bytes || bytes>PAGE_SIZE || linear<BIOSVM_VIDEO_STATE || linear>=BIOSVM_VIDEO_STATE+DDX_PAGES*PAGE_SIZE ||
        (linear&4095) || !(ddx_pages&(1u<<((linear-BIOSVM_VIDEO_STATE)/PAGE_SIZE)))) return NULL;
    return P2V(linear);
}
static int ddx_ddc_int10(void *ctx,struct xddx_regs *x)
{ return xddx_ddc_broker(ctx,x,ddx_borrowed_data,ddx_ddc_page); }
static const void *ddx_ddc_view(void *ctx,uint32_t linear)
{
    const uint8_t *base=ddx_ddc_page(ctx,linear&~4095u,PAGE_SIZE);
    return base ? base+(linear&4095u) : NULL;
}
void biosvm_xddx_ddc_services(const struct xddx_bios_lease *lease,struct xddx_services *out)
{
    *out=(struct xddx_services){.ctx=(void *)lease,.int10=ddx_ddc_int10,
        .real_alloc=ddx_real_alloc,.real_free=ddx_real_free,.real_view=ddx_ddc_view};
}

/* Return to the desktop through VESAEnterVT after the client lease. */
int biosvm_video_fullscreen_end(uint16_t mode, uint8_t info[256])
{
    if (!info || !g_current || g_current==vm_thread || !(read_eflags()&V86_IF)) return -EINVAL;
    if (!kmutex_lock_until(&request_mutex,deadline_after_ms(FULLSCREEN_END_LOCK_MS))) {
        struct task *holder=request_mutex.owner;
        klog("[biosvm] step=fullscreen_end state=broker-timeout error=%d bound_ms=%u holder=%s",
             -V86_ETIMEDOUT,FULLSCREEN_END_LOCK_MS,holder ? holder->name : "-");
        return -V86_ETIMEDOUT;
    }
    int e=-V86_EIO;
    if (family_disabled(BIOS_VIDEO)) {
        /* Execution returned and revoked its aperture. Drop transaction
         * metadata only; quarantined leases must never be reclaimed. */
        fullscreen_video=false;
        goto done_restore;
    }
    if (!fullscreen_video) goto done_restore;
    if ((e=video_owner("fullscreen_end"))) goto done_restore;
    memset(&fullscreen_window,0,sizeof(fullscreen_window));
    bool recovery=video_recovering;
    struct vesa_ddx_result result;
    uint64_t began=g_ticks;
    /* Combined round (review VID-2): a failed entry that left the family
     * enabled is followed by this BIOS desktop mode set (EnterVT), whose
     * writes are not journaled. From here on the entry's journal no longer
     * describes the adapter and the "untouched" verdict no longer holds: a
     * replay could read back the standard registers and report a verified
     * mode in force over the return's own writes, skipping the display's
     * mediated restore() fallback. Refuse that replay (reason=end). */
    if (fullscreen_failed) {
        fullscreen_untouched=false;
        if (!video_undo_why) { video_undo_why="end"; video_undo_port=0; }
    }
    memset(&video_tx,0,sizeof(video_tx));
    ddx_enter(true,true); ddx_panel_phase="dos-return";
    e=ddx_desktop(mode,ddx_desktop_timed && mode==ddx_desktop_mode ? ddx_desktop_crtc : 0,0x7FFF,&result);
    if (!e) memcpy(info,result.info,256);
    ddx_leave();
    fullscreen_video=false;
    e=video_finish(e,recovery);
    /* fx-duke3dperf round 2: the return's firmware work (EnterVT: one 4F02h). */
    klog("[biosvm] fullscreen_end mode=%x ms=%llu bios_calls=%u desktop_sets=%u panel_calls=%u panel_bios=%s result=%d",
         mode,g_ticks-began,video_tx.calls,video_tx.desktop_sets,video_tx.panel,panel_bios_dark ? "dark" : "asked",e);
done_restore:
    kmutex_unlock(&request_mutex);
    return e;
}
int biosvm_video_handoff_finish(uint16_t mode)
{
    uint8_t info[256];
    if (fullscreen_video) return biosvm_video_fullscreen_end(mode,info);
    kmutex_lock(&request_mutex);
    int e=family_disabled(BIOS_VIDEO) || video_active || request_pending || firmware.io ? -V86_EIO :
        video_claimed ? release_video() : 0;
    kmutex_unlock(&request_mutex);
    return e;
}

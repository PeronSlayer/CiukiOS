/* Private DOS lifecycle, software virtual IF and checked guest memory.
 * Research/decisions: docs/design/f3-acceptance.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/probe.h>
#include <ciuki/input.h>
#include <ciuki/abi.h>
#include <ciuki/timing.h>
#include <ciuki/cpustat.h>
#include <ciuki/work.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include "dosvm_internal.h"
#pragma weak dosvm_game_ports_apply
#pragma weak dosvm_game_ports_close
#pragma weak dosvm_lpt_stop
#pragma weak dosvm_print_service
#pragma weak dosvm_print_flush
#pragma weak proc_notify
/* fx-4 refusal record: zone figures and the inventory step. Weak only so the
 * guest-CPU harness, which links neither, keeps its fixture seams. */
#pragma weak pmm_zone_free
#pragma weak dosvm_game_program_checked
#include "dosvm_network.h"
#include "dosvm_netbios.h"
/* VM host fixtures link no NetBIOS runtime. */
#pragma weak dosvm_netbios_interrupt
#pragma weak dosvm_netbios_dispatch
#pragma weak dosvm_netbios_detach

extern void v86_enter(const struct v86_frame *, uint32_t *);
extern void v86_leave(uint32_t) __attribute__((noreturn));
/* f4-05 DOS VM audio output (audio/vm_source.c): one mixer source per VM
 * while a backend is ready. Weak: host harnesses link the VM without F4. */
extern int audio_vm_attach(struct dosvm_key) __attribute__((weak));
extern void audio_vm_detach(struct dosvm_key) __attribute__((weak));
extern void audio_vm_kick(void) __attribute__((weak));
/* f5-19b P1: the Win16 host LDT of a host thread (proc/win32/win16.c). */
extern const void *w32_win16_ldt(const struct task *, unsigned *) __attribute__((weak));
/* Weak: host harnesses of the DOS VM provide arch_ldt_load only. */
extern void arch_ldt_load_plain(const void *, unsigned) __attribute__((weak));
static struct dosvm *slots;
_Static_assert(_Alignof(struct dosvm) <= PAGE_SIZE, "DOS VM slot backing alignment");
/* fx-lowmem: 808 target pages formerly occupied the 16 MiB boot map.
 * Boot owns initialization before scheduling/IRQs; published backing is
 * permanent, resident and page-aligned, including all embedded buffers. */
int dosvm_init(void)
{
    if (slots) return 0;
    uint32_t pages = PAGE_ALIGN_UP(sizeof(*slots) * DOSVM_LIMIT) / PAGE_SIZE;
    uint32_t phys = pmm_alloc_normal_run(pages);
    if (!phys) return -ENOMEM;
    mm_claim(phys, pages, MM_KERNEL);
    struct dosvm *storage = P2V(phys);
    memset(storage, 0, pages * PAGE_SIZE);
    slots = storage;
    klog("[dosvm] slot storage phys=%08x pages=%u zone=NORMAL", phys, pages);
    return 0;
}
/* Admission remains visible while an unpublished slot is cleared a page
 * at a time. Other creators cannot reuse it or spend its commitment. */
static uint32_t initializing[DOSVM_LIMIT];
#define POOL_PINS 7u
static struct mm_pin pool_pins[DOSVM_LIMIT][POOL_PINS];
static void pool_unpin(struct dosvm *v)
{
    unsigned slot=v->info.key.id-1;
    if (slot>=DOSVM_LIMIT) return;
    if (mm_unpin) for (unsigned i=0;i<POOL_PINS;i++) if (pool_pins[slot][i].ticket)
        (void)mm_unpin(&pool_pins[slot][i],v->info.key.generation);
    memset(pool_pins[slot],0,sizeof(pool_pins[slot]));
}
static int pool_pin(struct dosvm *v)
{
    /* f3-46: only the locked (eager, resident) pool is pinned as a whole;
     * a paged pool pins exactly its device/model/DMA/DPMI-locked pages. */
    if (!mm_pin || !v->memory.quota || !v->memory.pool.locked) return 0;
    unsigned slot=v->info.key.id-1, index=0;
    const uint32_t *pd=P2V(v->as.pd_phys);
    uint32_t end=VM_POOL_BASE+v->memory.quota;
    for (uint32_t va=VM_POOL_BASE;va<end;) {
        if (index>=POOL_PINS) return -ENOMEM;
        uint32_t entries=1024u-((va/PAGE_SIZE)&1023u), pages=(end-va)/PAGE_SIZE;
        if (entries>pages) entries=pages;
        struct mm_pin *pin=&pool_pins[slot][index++];
        *pin=(struct mm_pin){.generation=v->info.key.generation,
            .first_pfn=as_lookup(&v->as,va,0)/PAGE_SIZE,.pages=entries,
            .address_mask=UINT32_MAX,.alignment=PAGE_SIZE,.direction=MM_PIN_CPU,
            .pfn_table=pd[va>>22]&~4095u,.first_entry=(va/PAGE_SIZE)&1023u};
        int e=mm_pin(pin); if (e) return e;
        va+=entries*PAGE_SIZE;
    }
    return 0;
}
static struct dosvm_key input_focus;
static struct dosvm *owner(const struct task *t);

/* A 200-byte polled UART record at 38400 baud costs about one BIOS tick.
 * Printing inside a guest IRQ that sends early EOI then STI can manufacture
 * recursive IRQ0s. DMX exhausts its private IRQ stacks after four such
 * entries and returns without EOI (f3-12 validation). Snapshot now, print
 * only outside the whole IRQ chain, including its real calls/callbacks.
 * Formatting must never change virtual IF, device time or the guest's EOI. */
static bool dosvm_in_irq(const struct dosvm *v)
{
    for (unsigned i = 0; i < v->dpmi.depth; i++)
        if ((v->dpmi.rec[i].flags & DPMI_RF_HWINT) && !v->dpmi.rec[i].isr_expired) return true;
    return false;
}

#include "dosvm_perf.inc"
#include "dosvm_irq.inc"
static bool lean_fetch(struct dosvm *, const struct v86_frame *, const struct dpmi_seg *, unsigned, uint8_t *);
#include "dosvm_protect.inc" /* fx-bc-dos3: page-level Protected (before vme_return) */
#include "dosvm_vme.inc"
#include "dosvm_io_burst.inc"
#include "dosvm_clipboard.inc"
/* fx-claude-exitcost: optional step marks on the ordinary exit route, for
 * the host exit bench's per-step instruction/cycle breakdown
 * (tests/host/dosvm_exit_bench.c defines DOSVM_EXIT_PROBE). The kernel
 * build defines nothing: every mark compiles to no code. */
#ifndef DOSVM_EXIT_PROBE
#define DOSVM_EXIT_PROBE(step) ((void)0)
#endif

/* ---- fx-27 lean port exits ----
 * A trapped IN/OUT to a hot emulated port (the VGA register file, PIT,
 * PIC, AdLib/OPL and the DMA controllers) is a VM's most frequent
 * exit: DOOM's Mode Y selects the plane of every column with an OUT to
 * 3C5h (about 950 per frame), Quake loads 768 DAC bytes per palette change
 * and reads the PIT and DMA counters several thousand times a second. The
 * T23 trials measured 14-22 us for each such exit (vm_perf_cost vga_io,
 * pit_pic, io) against 11-12 us for a V86 CLI; nearly all of it is the
 * monitor's per-exit housekeeping rather than the device emulation.
 * An exit is lean when, before it, the VM has no boundary obligation that
 * this exit must serve (no STI/MOV SS shadow, single-step, IF-image or
 * return tracking, CLI-seed demand, return to an interrupted context, idle
 * poll, mouse/IPX event, full-screen hold) and, after the emulated
 * instruction (with the same
 * handler and bursts as the ordinary path), no virtual IRQ is pending, no
 * reschedule is due and no EXEC/launch frame was reached. Then everything
 * else the ordinary path does at an exit is periodic (UART/IPX service,
 * present sampling, heartbeats, reports, audio log) and runs at the next
 * ordinary exit, at most one host tick later: the host timer interrupt
 * itself always takes the ordinary path. When an obligation appears
 * after the instruction, the exit continues through the ordinary tail
 * without emulating again, so delivery and scheduling are unchanged. */
static bool lean_port(const struct dosvm *v, uint16_t port, unsigned width)
{
    if ((port >= 0x3C0 && port <= 0x3CF) || port == 0x3D4 || port == 0x3D5 || port == 0x3DA ||
        port == 0x3B4 || port == 0x3B5 || port == 0x3BA)
        return width <= 2 && dosvm_vga_ports_batchable(v);
    if (width != 1) return false;
    /* t23-dosperf: the Sound Blaster's own OPL3 ports (base+0..3, base+8/9)
     * reach the same dosvm_opl_io as 388h-38Bh (dosvm_sb16.c sb_io).
     * Warcraft II's music writes them through 220h/222h: 4,400 exits per
     * second at 12.8 us in trial c42f556e (bank n=3), never lean. */
    uint16_t sb = v->audio.sb.base;
    if (sb && ((port >= sb && port <= sb + 3) || port == sb + 8 || port == sb + 9)) return true;
    /* fx-gameport: retain FFh for empty axes and the connected RC handler;
     * id-engine detection bounds its polls with an instruction countdown. */
    return (port >= 0x40 && port <= 0x43) || port == 0x20 || port == 0x21 || port == 0xA0 ||
        port == 0xA1 || port == 0x201 || (port >= 0x388 && port <= 0x38B) || port <= 0x0F ||
        (port >= 0x80 && port <= 0x8F) || (port >= 0xC0 && port <= 0xDF);
}
/* fx-wc2-pmflags: the Sound Blaster DSP's status and data reads (base+0Ah
 * read data, +0Ch write-buffer status, +0Eh read-buffer status and 8-bit
 * IRQ acknowledge, +0Fh 16-bit acknowledge), the DSP-ready polls before
 * and after every command byte. The lean route only: the handler is the
 * ordinary exit's (dosvm_audio_port through the registry) and lean_after
 * hands any obligation the read leaves (a pending virtual IRQ, DMA pins
 * to settle) to the ordinary tail. Command writes (+0Ch) keep the
 * ordinary route: they start and stop transfers. DOSBox answers these
 * ports without a trap (src/hardware/sblaster.cpp read_sb); Windows 9x
 * gives the owning VM its ports untrapped (Disable_Local_Trapping). */
static bool lean_dsp_read(const struct dosvm *v, uint16_t port, unsigned width, bool write)
{
    uint16_t sb = v->audio.sb.base;
    return !write && width == 1 && sb &&
        (port == sb + 0xA || port == sb + 0xC || port == sb + 0xE || port == sb + 0xF);
}
/* fx-descent2: the MPU-401's data (330h) and status (331h) reads under the
 * same rule. The handler is the ordinary exit's (mpu_byte through the
 * registry): a status read only counts itself, a data read consumes the
 * pending ACK, and neither raises an IRQ or touches DMA, so lean_after
 * finds no obligation the read made. Command and data writes (reset, Enter
 * UART, MIDI bytes) keep the ordinary route. HMI SOS's mpu401.com polls
 * 331h up to 262,143 times at exit and 65,537 at start-up, 20-23 us each on
 * the T23's ordinary route (docs/validation/fx-descent2.md). */
static bool lean_mpu_read(uint16_t port, unsigned width, bool write)
{
    return !write && width == 1 && (port == DOSVM_MPU_BASE || port == DOSVM_MPU_BASE + 1);
}
/* fx-exitcost: the byte ports dosvm_trap_fast retires (with the VGA
 * selects), and the imm8 sites where lean_io met one. */
static bool fast_port(const struct dosvm *v, uint16_t port)
{
    uint16_t sb = v->audio.sb.base;
    return (port >= 0x388 && port <= 0x38B) || (sb && ((port >= sb && port <= sb + 3) || port == sb + 8 ||
        port == sb + 9)) || port == 0x20 || port == 0x21 || port == 0xA0 || port == 0xA1 ||
        (port >= 0x40 && port <= 0x43);
}
static unsigned fast_slot(uint16_t cs, uint32_t eip) { return (eip ^ (eip >> 4) ^ cs) & 15u; }
static bool fast_site_known(const struct dosvm *v, bool pm, uint16_t cs, uint32_t eip)
{
    unsigned i = fast_slot(cs, eip);
    return v->fast_site[i].eip == eip && v->fast_site[i].cs == cs && v->fast_site[i].pm == pm;
}
static void fast_site_learn(struct dosvm *v, bool pm, uint16_t cs, uint32_t eip)
{
    unsigned i = fast_slot(cs, eip);
    v->fast_site[i].eip = eip; v->fast_site[i].cs = cs; v->fast_site[i].pm = pm;
}
static bool lean_fetch(struct dosvm *v, const struct v86_frame *f, const struct dpmi_seg *cs,
                       unsigned at, uint8_t *byte)
{
    uint32_t linear;
    if (cs) {
        uint32_t off = f->tf.eip + at;
        if (!cs->big) off &= 0xFFFF;
        if (off > cs->limit) return false;
        linear = cs->base + off;
    } else {
        if (f->tf.cs > 0xFFFF || f->tf.eip + at > 0xFFFF) return false;
        linear = (f->tf.cs << 4) + f->tf.eip + at;
    }
    if (linear >= 0xA0000 && linear < 0xC0000) return false;
    uint32_t pte = 0, phys = as_lookup(&v->as, linear, &pte);
    /* Not resident: the ordinary path. Nor a borrowed page: a VBE full
     * screen's direct LFB lease (dosvm_vbe_direct_enter) puts the provider's
     * physical framebuffer in the VM's PTEs, which P2V does not map (T23
     * BAR E8000000h); the ordinary monitor reads it through the provider
     * alias (monitor_memory, transfer). Codex review of 1bb063bd0, P1. */
    if (!phys || !(pte & PTE_U) || (pte & PTE_BORROWED)) return false;
    *byte = *(const uint8_t *)P2V(phys);
    return true;
}
/* fx-claude-exitcost ledger (dosvm_internal.h): a refusal records its
 * reason; the exit's final route commits it (route_commit). */
static bool lean_refuse(struct dosvm *v, enum dosvm_lean_refusal reason)
{
    v->route_reason = (uint8_t)(reason + 1);
    return false;
}
static void route_candidate(struct dosvm *v)
{
    if (v->route_counted) return;
    v->route_counted = true; v->perf.pm_flags.lean_checks++;
}
/* The exit ends on the ordinary tail: one reason for one candidate. */
static void route_commit(struct dosvm *v)
{
    if (!v->route_counted) return;
    unsigned reason = v->route_reason ? v->route_reason - 1u : (unsigned)DOSVM_LEAN_ERROR;
    v->perf.pm_flags.lean_refused[reason]++;
    v->route_counted = false; v->route_reason = 0;
}
static void route_reset(struct dosvm *v) { v->route_counted = false; v->route_reason = 0; }
static bool lean_before(struct dosvm *v, const struct v86_frame *f)
{
    /* fx-doomfs2: only VGA ports depend on display ownership. OPL, PIC,
     * PIT, DMA and PM flags stay virtualized in a VGA full screen too;
     * gating them on modeled VGA cost DOOM 0.8-1.3 s per 5 s under load
     * on the T23. Keep all transition and interrupt obligations below. */
    if (v->info.state >= DOSVM_STOPPING || !v->info.dos_ready || v->monitor.state == V86_HALTED)
        return lean_refuse(v, DOSVM_LEAN_STATE);
    if (v->fullscreen_hold || v->fullscreen_suspended) return lean_refuse(v, DOSVM_LEAN_HOLD);
    if (v->idle.depth) return lean_refuse(v, DOSVM_LEAN_IDLE);
    if (v->network_attached) return lean_refuse(v, DOSVM_LEAN_NETWORK);
    if (v->audio.sb.irq_entry_ready) return lean_refuse(v, DOSVM_LEAN_SB_IRQ);
    if (g_need_resched) return lean_refuse(v, DOSVM_LEAN_RESCHED);
    if (v->dpmi.active && !dpmi_lean_eligible(v, f)) return lean_refuse(v, DOSVM_LEAN_DPMI);
    if (v->mouse.pending_mask && v->mouse.mask && !v->mouse.active) return lean_refuse(v, DOSVM_LEAN_MOUSE);
    if (v->frame_pm) return true;
    if (v->monitor.shadow || (f->tf.eflags & V86_TF)) return lean_refuse(v, DOSVM_LEAN_SHADOW);
    return true;
}
/* fx-acc28: an INT 21h/4B00h EXEC completes when the IRET that pops the
 * caller's INT 21h frame returns to the caller's SS:SP. DOS returns from a
 * terminated child through the INT 22h terminate address held in the child's
 * PSP at offset 0Ah (RBIL INT 22h; FreeDOS task.c return_user: irp->CS:IP =
 * ps_isv22, FLAGS = 200h, on the parent's saved stack). EXEC stores the
 * caller's return address there, but a child may install its own handler:
 * PMODE/W 1.33 (pmodewe.asm) stores pmcode16:_termhandler at PSP:0Ah, and
 * after its cleanup far-jumps to the saved address, so the parent resumes
 * without a second IRET. CS:IP is therefore not part of the completion; the
 * parent's stack is idle while its child runs, and only the completing IRET
 * restores exactly the recorded SS:SP. */
static bool exec_frame_popped(const struct dosvm *v, const struct v86_frame *f, unsigned top)
{
    return f->tf.user_ss == v->exec_frame[top].ss && (uint16_t)f->tf.user_esp == v->exec_frame[top].sp;
}
/* lean_after's conditions without its phase mark (fx-oplpoll checks them
 * at each boundary of a retired status-read run). */
static bool lean_quiet(struct dosvm *v, const struct v86_frame *f)
{
    dosvm_pit_sync(v); /* elapsed I/O time may require the IRQ injection tail */
    /* A DMA channel just programmed (or completed) is pinned at the
     * ordinary settle point (f3-46 dosvm_pool_settle), never later. */
    if (v->info.state >= DOSVM_STOPPING || v->monitor.state == V86_HALTED)
        return lean_refuse(v, DOSVM_LEAN_STATE);
    if (g_need_resched) return lean_refuse(v, DOSVM_LEAN_RESCHED);
    if (v->audio.sb.irq_entry_ready) return lean_refuse(v, DOSVM_LEAN_SB_IRQ);
    if (v->memory.pool.dma_dirty && v->memory.pool.pages) return lean_refuse(v, DOSVM_LEAN_DMA);
    dosvm_pic_cascade(&v->monitor);
    if (dosvm_pic_pending(&v->monitor) >= 0) return lean_refuse(v, DOSVM_LEAN_PENDING);
    if (v->dpmi.active && !dpmi_lean_quiet(v, f)) return lean_refuse(v, DOSVM_LEAN_RETURN);
    if (v->mouse.pending_mask && v->mouse.mask && !v->mouse.active) return lean_refuse(v, DOSVM_LEAN_MOUSE);
    if (v->frame_pm) return true;
    if (v->launch_exec && f->tf.cs == v->launch_cs && f->tf.eip == v->launch_ip &&
        f->tf.user_ss == v->launch_ss && (uint16_t)f->tf.user_esp == v->launch_sp)
        return lean_refuse(v, DOSVM_LEAN_FRAME);
    if (v->exec_pending && exec_frame_popped(v, f, v->exec_pending - 1u))
        return lean_refuse(v, DOSVM_LEAN_FRAME);
    return true;
}
/* IF clear: nothing may become pending between this check and IRET. */
static bool lean_after(struct dosvm *v, const struct v86_frame *f)
{
    dosvm_perf_mark(v, DOSVM_PH_RETURN);
    return lean_quiet(v, f);
}
#include "dosvm_opl_poll.inc"
#include "dosvm_mpu_poll.inc"
/* fx-wc2-ems: an INT 67h the EMM answers (dosvm_ems_direct: the guest's
 * vector is the F100:0000 stub's own; in protected mode the client's
 * vector is the host default and the function register-only) retires on
 * the lean return, as a port exit does, for the mapping and query
 * functions (dosvm_ems_lean_ok): page-table aliasing only, no copy, no
 * wait for a pool page. The others answer on the ordinary tail of the same
 * exit (interrupt_dispatch, dpmi_default_int).
 * Windows 98 answers the call in the V86MMGR's breakpoint handler in ring
 * 0 and resumes the VM; Jemm's Int67_Entry serves it in the INT's own
 * ring-0 entry. Before: the INT 67h trap reflected to the stub, whose INT
 * FEh took a second ordinary exit (third: its IRET without VME); a mapping
 * call cost 14,856 host instructions, about 78 us on the T23 model
 * (docs/validation/fx-wc2-ems.md). Same return values as lean_io. */
static int lean_ems(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs, int *error)
{
    *error = 0;
    uint8_t op, imm;
    uint16_t ax = (uint16_t)f->tf.eax;
    enum dosvm_ems_route route = cs ? DOSVM_EMS_PM : DOSVM_EMS_RM;
    if (!dosvm_ems_lean_ok(ax) || !lean_fetch(v, f, cs, 0, &op) || op != 0xCD ||
        !lean_fetch(v, f, cs, 1, &imm) || imm != 0x67) return 0;
    if (cs) {
        /* A client hook, or IF clear (the CLI-trace proof is the ordinary
         * route's, fast_control), keeps the ordinary route. */
        struct dpmi_vec h = v->dpmi.vec[0x67];
        if (!v->dpmi.active || h.sel != DPMI_HOST_CS || h.off != DPMI_PM_INT + 0x67 || !v86_vif(&v->monitor)) return 0;
    }
    if (!dosvm_ems_direct_ok(v, ax, route)) return 0;
    route_candidate(v);
    if (!lean_before(v, f)) return 0;
    v->perf.cause = cs ? DOSVM_COST_PM_INT : DOSVM_COST_RM_INT;
    uint64_t begin = perf_monitor_stamp(v);
    int e = dosvm_ems_direct(v, f, route);
    perf_vector_end(v, cs ? 2 : 0, 0x67, ax, begin);
    if (e) {
        *error = cs ? (e < 0 ? e : -EFAULT) : v86_abort(&v->monitor, f, e);
        lean_refuse(v, DOSVM_LEAN_ERROR);
        return 2;
    }
    f->tf.eip += 2;
    if (!cs || !cs->big) f->tf.eip &= 0xFFFF;
    if (cs) { v->perf.soft_valid = true; dpmi_lean_retire(v, f); }
    else {
        v->monitor.stats.insn[V86_INT]++;
        if (v->dpmi.active) v->dpmi.if_steps = 0; /* dpmi_deliver's if_recovery_end */
    }
    cli();
    if (lean_after(v, f)) { v->perf.lean_exits++; return 1; }
    sti();
    return 2;
}
/* Returns 0 when the exit is not lean (nothing was done), 1 when the
 * instruction retired and the exit can return now (IF clear on return),
 * 2 when it retired and the ordinary tail must run (*error set). */
static int lean_io(struct dosvm *v, struct v86_frame *f, int *error)
{
    *error = 0;
    /* t23-dosperf: a PM STI shadow covers one instruction; pm_trap ends it
     * at every later trap that is not a physical IRQ (or an owned execute
     * fault) at the shadowed address, so at every #GP(0). End it here the
     * same way, so the exit after a lean STI can be lean too (Warcraft II:
     * STI, then the next CLI). A pending IRQ is still delivered on the
     * ordinary tail (lean_after). */
    if (v->frame_pm) v->dpmi.shadow = false;
    /* The ordinary #GP path's first step for V86 (dosvm_trap): a software
     * STI/MOV SS shadow ends at any boundary other than its own. */
    else v86_retire_shadow(&v->monitor, f);
    /* fx-claude-exitcost: decode first (no side effects), so the ledger
     * counts exactly the route candidates: a decoded hot port access, a
     * CLI/STI, or a decode failure (segment, client code page not resident
     * or not user-mapped), which a session could otherwise suffer on every
     * exit in silence. Other #GPs (INT, IRET, flags images) are no
     * candidates and count nothing. */
    struct dpmi_seg seg, *cs = 0;
    if (v->frame_pm) {
        if (!dpmi_seg(v, (uint16_t)f->tf.cs, &seg) || !seg.code || !seg.present)
            return route_candidate(v), lean_refuse(v, DOSVM_LEAN_DECODE), 0;
        cs = &seg;
    }
    uint8_t op, imm;
    unsigned len = 1, width = cs && cs->big ? 4 : 2;
    if (!lean_fetch(v, f, cs, 0, &op)) return route_candidate(v), lean_refuse(v, DOSVM_LEAN_DECODE), 0;
    if (op == 0x66) {
        width = width == 4 ? 2 : 4;
        if (!lean_fetch(v, f, cs, len++, &op)) return route_candidate(v), lean_refuse(v, DOSVM_LEAN_DECODE), 0;
    }
    bool flags_insn = (op == 0xFA || op == 0xFB) && len == 1;
    bool port_insn = op >= 0xE4 && op <= 0xEF && (op <= 0xE7 || op >= 0xEC);
    if (op == 0xCD && len == 1 && !cs) return lean_ems(v, f, 0, error); /* fx-wc2-ems: V86 INT 67h */
    if (!flags_insn && !port_insn) return 0;
    uint16_t port = (uint16_t)f->tf.edx;
    if (port_insn) {
        if (op < 0xE8) {
            if (!lean_fetch(v, f, cs, len++, &imm)) return route_candidate(v), lean_refuse(v, DOSVM_LEAN_DECODE), 0;
            port = imm;
            if (len == 2 && fast_port(v, port)) fast_site_learn(v, v->frame_pm, (uint16_t)f->tf.cs, f->tf.eip);
        }
        if (!(op & 1)) width = 1;
        if (!lean_port(v, port, width) && !lean_dsp_read(v, port, width, op & 2) &&
            !lean_mpu_read(port, width, op & 2))
            return 0; /* not a hot port: no candidate */
    }
    route_candidate(v);
    if (!lean_before(v, f)) return 0;
    /* t23-dosperf: an unprefixed PM CLI/STI (DOS/4GW and Watcom clients:
     * Warcraft II, 10,143 per second in trial c42f556e bank n=4) takes the
     * same lean return as a port exit (V86 CLI/STI: below). */
    if (flags_insn && cs) {
        bool quiet = dpmi_lean_flags(v, f, cs, op);
        cli();
        if (quiet && lean_after(v, f)) { v->perf.lean_exits++; return 1; }
        sti();
        return 2;
    }
    /* fx-doswin3: an unprefixed V86 CLI/STI (Wolfenstein 3-D's VGAMAPMASK,
     * VGAREADMAP and VGAWRITEMODE macros, ID_VL.H: cli; mov dx,..; out dx,ax;
     * sti around every plane select of its menus, text and fizzle fade; T23
     * trial 5bb73dba bank n=6: 36,206 CLI and 35,923 STI exits at 7.9 and
     * 8.9 us on the ordinary path). The instruction is v86_emulate's own,
     * with its virtual IF, STI shadow and TF rules; lean_before already
     * required no shadow or TF before it, and lean_after requires no
     * pending virtual IRQ after it, so the ordinary tail would deliver
     * nothing here either (an STI that enables a pending IRQ, or any other
     * obligation, continues through the ordinary tail without emulating
     * again). The cause and IF-enable records are the ordinary path's. */
    if (flags_insn && !cs) {
        bool was_vif = v86_vif(&v->monitor);
        int e = v86_emulate(&v->monitor, f);
        v->perf.cause = op == 0xFA ? DOSVM_COST_RM_CLI : DOSVM_COST_RM_STI;
        if (e) { *error = e; lean_refuse(v, DOSVM_LEAN_ERROR); return 2; }
        if (!was_vif && v86_vif(&v->monitor)) v->perf.if_enable[DOSVM_IF_STI]++;
        if (v->dpmi.active) v->dpmi.if_steps = 0; /* dpmi_deliver's if_recovery_end */
        cli();
        if (lean_after(v, f)) { v->perf.lean_exits++; return 1; }
        sti();
        return 2;
    }
    bool write = op & 2;
    uint32_t value = f->tf.eax, entry_eax = f->tf.eax, site = f->tf.eip;
    int e = 0;
    /* The same dispatch as dosvm_io_fast: the cached PIT/OPL handlers,
     * then the port registry (dosvm_io). */
    if (!dosvm_io_hot(v, port, width, write, &value, &e)) e = v86_io(&v->monitor, port, width, write, &value);
    if (e) {
        *error = v->frame_pm ? (e < 0 ? e : -EFAULT) : v86_abort(&v->monitor, f, e);
        lean_refuse(v, DOSVM_LEAN_ERROR);
        return 2;
    }
    if (!write) {
        uint32_t mask = width == 4 ? UINT32_MAX : (1u << (width * 8)) - 1;
        f->tf.eax = (f->tf.eax & ~mask) | (value & mask);
    }
    f->tf.eip += len;
    if (!cs || !cs->big) f->tf.eip &= 0xFFFF;
    if (!v->frame_pm) v->monitor.stats.insn[write ? V86_OUT : V86_IN]++;
    /* fx-descent2 round 3: an MPU-401 status-poll loop (HMI SOS) retired
     * in this exit once a pass of it is proven (dosvm_mpu_poll.inc). */
    if (op == 0xEC && len == 1 && port == DOSVM_MPU_BASE + 1) dosvm_mpu_poll(v, f, cs, site, entry_eax);
    /* fx-oplpoll: the status-read delay that follows, in this exit;
     * fx-wc2-pmflags: after an index or data write as well. */
    if (width == 1 && opl_poll_port(v, port)) {
        e = dosvm_opl_poll(v, f, cs);
        if (e) {
            *error = v->frame_pm ? (e < 0 ? e : -EFAULT) : v86_abort(&v->monitor, f, e);
            lean_refuse(v, DOSVM_LEAN_ERROR);
            return 2;
        }
    }
    uint8_t next;
    if ((v->perf.cause == DOSVM_COST_VGA_IO || (v->perf.cause == DOSVM_COST_PIT_PIC &&
        v->perf.io_port >= 0x40 && v->perf.io_port <= 0x43)) &&
        (v->video_dac_burst || !lean_fetch(v, f, cs, 0, &next) || io_burst_candidate(next))) {
        e = dosvm_port_bursts(v, f);
        if (e) { *error = e; lean_refuse(v, DOSVM_LEAN_ERROR); return 2; }
    }
    v->video_dac_burst = false;
    if (v->frame_pm) dpmi_lean_retire(v, f);
    else if (v->dpmi.active) v->dpmi.if_steps = 0; /* dpmi_deliver's if_recovery_end */
    cli();
    if (lean_after(v, f)) { v->perf.lean_exits++; return 1; }
    sti();
    return 2;
}

/* fx-doomwin: a plane select (OUT DX,AL/AX to the sequencer or graphics
 * controller, dosvm_vga_select_fast) retired at trap entry, before
 * trap_dispatch's per-exit accounting and dosvm_trap's frame copy. DOOM's
 * planar renderer selects a plane for every wall column and four times
 * per span (25,000-30,000 OUT DX,AL to 3C5h per second in a window); on
 * the T23 each took 5.4-5.9 us on fx-27's lean path (trial 6c3b7800, bank
 * n=4: 132,973 exits, 761 ms per 5 s), of which about 2 us was the 16-PTE
 * plane exchange and the rest the generic exit around a one-byte register
 * store. Here physical IF stays clear from the gate to the IRET: one
 * IRQ-off section (crit_begin here, crit_end in isr.asm), no frame copy,
 * no per-exit task stamps (cpu_trap_enter/cpu_user_return) and the exit's
 * two boundary stamps only (dosvm_perf_stamp). Taken only where fx-27's
 * lean path would retire the exit with nothing left to do: lean_before
 * (state, full-screen holds, DPMI obligations, mouse, reschedule) and no
 * STI or MOV SS shadow; the instruction is decoded exactly (EE, EF or
 * 66 EF, no other prefix, its operand size from the code segment). After
 * it, dpmi_lean_retire leaves the DPMI boundary state the lean exit does,
 * and lean_after decides: any obligation (a pending virtual IRQ, a
 * reschedule, an interrupted context's return point, EXEC/launch frames)
 * hands the retired instruction to dosvm_trap's ordinary tail
 * (fast_retired), exactly as lean_io's result 2. For everything else it is
 * false with no VM state changed (at most the monitor's entry stamp taken),
 * and trap_dispatch continues as before.
 * fx-exitcost: the same route for the byte ports Win9x VxDs answer
 * without a VM switch (VPICD, VTD, the sound VxDs' I/O trap handlers): the
 * OPL aliases (388h-38Bh, SB base+0..3, +8/9; Duke Nukem 3D's status polls
 * of 220h/222h, 45,000 exits and 440 ms per 5 s at 8-10 us each in T23
 * trial 93d20d3f), the PICs (EOI, IMR) and the PIT's counter reads and
 * latch commands, as IN/OUT AL,DX or AL,imm8. They go through
 * dosvm_io_hot, the handler dispatch lean_io uses (its hint checks refuse
 * anything else with no state changed). A PIT access followed by an
 * instruction dosvm_port_bursts could retire stays on lean_io, which
 * retires the run in one exit. Only a likely port access is decoded (DX
 * names a hot port, or lean_io met a hot imm8 access at this CS:EIP), so a
 * #GP that is none (INT, IRET, flags) leaves after a few compares; the
 * first imm8 access at a site takes the lean path once. */
/* fx-img25-a: a VGA full-screen owner's standard indexed word write uses
 * this same entry route and dosvm_fullscreen_port's physical/shadow policy.
 * Extension indexes retain the filtered lean/ordinary route. */
static struct dosvm *owner(const struct task *t);
/* Finish an instruction retired on the entry frame. An obligation hands
 * the already retired instruction to the ordinary tail, exactly once. */
static bool fast_finish(struct dosvm *v, struct v86_frame *f, uint16_t port)
{
    bool pm = !(f->tf.eflags & V86_VM);
    /* The successor must be safe for kernel IRET, including CS.limit.
     * Keep a failed check retired: the ordinary tail contains the fault
     * without repeating a time/mouse service or consuming the wheel twice. */
    if (pm && !dpmi_frame_check(v, f)) lean_refuse(v, DOSVM_LEAN_ERROR);
    if ((pm && !dpmi_frame_check(v, f)) || !lean_after(v, f)) {
        v->perf.fast_hooked = false;
        v->fast_retired = true; v->fast_port = port; v->fast_cause = (uint8_t)v->perf.cause;
        (void)dosvm_io_clock(v);
        v->perf.trap_active = false; v->perf.io_valid = false;
        return false;
    }
    if (!pm) v86_prepare_return(&v->monitor, f);
    vme_return(v, f);
    v->perf.exits[0]++;
    if (pm) v->perf.exits[5]++;
    v->perf.lean_exits++; v->perf.fast_exits++; /* lean_exits includes the entry route (vm_perf_remap) */
    if (pm && v->perf.cause == DOSVM_COST_PM_FLAGS) v->perf.control_fast[0]++;
    if (pm && v->perf.cause == DOSVM_COST_PM_INT)
        v->perf.control_fast[v->perf.fast_hooked ? 9 : f->tf.err == (0x33u << 3 | 2) ? 2 : 1]++;
    v->perf.fast_hooked = false;
    v->perf.phase_route = DOSVM_ROUTE_FAST;
    route_reset(v);
    perf_exit_end(v);
    perf_guest_return(v, f);
    return true;
}
/* img18: Warcraft II's PM21 time polls took ~29 us per exit on the T23,
 * although dosvm_dos_time already answered them without a reflection.
 * PM CLI/STI took ~5 us. Use the existing service/IF emulators at the
 * entry frame, preserving all lean eligibility and tail obligations.
 * Duke's default PM33 position polls also avoid the V86 mouse stub.
 * CR4.PVI alone cannot replace CLI-time flags-image tracking: PM POPFD
 * does not restore VIF (Intel SDM 23.4). */
static bool fast_control(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs,
                         uint8_t op, unsigned len)
{
    bool call = f->tf.err != 0, hooked = false;
    uint8_t vector = (uint8_t)(f->tf.err >> 3);
    if (call) {
        uint8_t imm;
        struct dpmi_vec h = v->dpmi.vec[vector];
        uint8_t ah = (uint8_t)(f->tf.eax >> 8);
        /* fx-dosvideo: Warcraft II's intro and menu (T23 5aa45cc4) still
         * showed control_fast time=0 with ~6400 calls/s on the 31 us
         * ordinary route and no lean refusal: count the silent gates of a
         * candidate service call so the record names the one in effect. */
        /* fx-dosarea: a vector the client hooked (DOS/4GW hooks INT 21h)
         * goes to the client's handler for every function, as the
         * ordinary route's software_int does: Warcraft II's AH=2Ch polls
         * (T23 da2b6d17: ~8,500/s, control_refused hooked=42422 per 5 s,
         * 30 us each on the ordinary route) reach the hook here. */
        hooked = h.sel != DPMI_HOST_CS || h.off != DPMI_PM_INT + vector;
        if (!hooked && (vector == 0x21 ? ah != 0x2C : vector == 0x1A ? ah != 0 : (uint16_t)f->tf.eax != 3)) return false;
        if (!cs || len != 1 || op != 0xCD || !lean_fetch(v, f, cs, 1, &imm) || imm != vector) {
            v->perf.control_fast[7]++; return false;
        }
        if (hooked && (h.sel == DPMI_HOST_CS || !dpmi_handler_live(v, h))) { v->perf.control_fast[6]++; return false; }
    } else {
        if (!cs || len != 1) return false;
        if (op != 0xFA && op != 0xFB) return false;
        /* Same retirement of the preceding STI shadow as lean_io's
         * #GP(0) entry. Live TF/restore obligations still refuse below. */
        v->dpmi.shadow = false;
    }
    route_candidate(v);
    if (!lean_before(v, f)) return false;
    /* fx-claude-dosperf: a call with virtual IF clear (Warcraft II polls
     * AH=2Ch inside its own CLI region, img23 04876b555: every call was
     * refused here and took the 28 us ordinary route). The ordinary route
     * validates the plain-CLI proof at entry (if_trace_exit) and, with
     * no IRQ pending, re-marks it at the return frame (if_recovery_prepare);
     * a pending IRQ would arm IF recovery there, so it keeps that route. */
    bool traced = false;
    if (call && !v86_vif(&v->monitor)) {
        dosvm_pic_cascade(&v->monitor);
        if (dosvm_pic_pending(&v->monitor) >= 0) return lean_refuse(v, DOSVM_LEAN_PENDING);
        traced = dpmi_lean_trace_holds(v, f);
    }
    if (!call) {
        /* The ordinary emulator may resolve guest pages while proving a
         * flags save. Entry cannot: admit only a CLI known not to save
         * flags and an STI with no pending IRQ/step to decode. */
        dosvm_pic_cascade(&v->monitor);
        if (dosvm_pic_pending(&v->monitor) >= 0) return lean_refuse(v, DOSVM_LEAN_PENDING);
        if (op == 0xFA && v86_vif(&v->monitor)) {
            uint8_t previous;
            if (!f->tf.eip) return lean_refuse(v, DOSVM_LEAN_DECODE);
            struct v86_frame before = *f; before.tf.eip--;
            if (!lean_fetch(v, &before, cs, 0, &previous) || previous == 0x9C ||
                (previous >= 0x58 && previous <= 0x5F)) return lean_refuse(v, DOSVM_LEAN_DECODE);
        }
    }
    perf_io_begin(v, true);
    v->perf.trap_active = true; v->perf.trap_cycles = 0; v->perf.io_valid = false;
    if (call) {
        uint16_t ax = (uint16_t)f->tf.eax;
        uint64_t begin = perf_monitor_stamp(v);
        if (hooked) {
            struct v86_frame n = *f;
            n.tf.eip = (n.tf.eip + 2) & (cs->big ? UINT32_MAX : 0xFFFFu);
            if (!dpmi_pm_interrupt_fast(v, &n, vector)) {
                v->perf.trap_active = false; v->perf.control_fast[6]++; return false;
            }
            *f = n;
        } else {
            bool handled = vector == 0x21 ? dosvm_dos_time(v, f) :
                vector == 0x1A ? dosvm_bios_time(v, f) : dosvm_mouse_query(v, f);
            if (!handled) { v->perf.trap_active = false; return lean_refuse(v, DOSVM_LEAN_DECODE); }
            f->tf.eip = (f->tf.eip + 2) & (cs->big ? UINT32_MAX : 0xFFFFu);
        }
        v->perf.cause = DOSVM_COST_PM_INT; v->perf.soft_valid = true;
        dpmi_lean_retire(v, f);
        /* The client resumes after the INT with IF still clear: the proof
         * continues from there, as if_recovery_prepare marks it after the
         * PM-served AH=2Ch and INT 33h AX=0003h (Codex review P2). The
         * ordinary INT 1Ah is a real-mode reflection, whose V86 boundary
         * drops the proof: drop it here as well. */
        if (traced && (hooked || vector != 0x1A) && !v86_vif(&v->monitor)) dpmi_lean_trace_resume(v, f);
        perf_vector_end(v, 2, vector, ax, begin);
    } else dpmi_entry_flags(v, f, cs, op);
    v->perf.fast_hooked = hooked;
    return fast_finish(v, f, 0);
}
/* ---- fx-dosvideo round 2: trap-entry PIT runs ----
 * T23 5aa45cc4, Warcraft II intro (full screen, 110 s): about 7000 timer
 * reads a second, each an OUT 43h latch command and two IN 40h reads.
 * The latch retired alone at trap entry (8 us, vm_perf_port 0043h) and the
 * reads took the ordinary exit and its lean burst (24 us, 0040h): 1.1-1.2 s
 * of monitor time in every 5 s window, with the guest at 14 % of the CPU.
 * The 8254 latch command freezes the count until both bytes are read
 * (Intel 231164-005, "Counter Latch Command"), so the whole read is pure
 * device-model work. A run continues at trap entry through PIT accesses
 * (40h reads, 43h latch commands: dosvm_io_hot's own admission) and the
 * register-only instructions that join them in timer-read code: MOV AL,imm8,
 * MOV AH,AL, XCHG AH,AL, XOR AL,AL / XOR (E)AX,(E)AX, MOV (E)DX,imm, NOP and
 * the AT I/O-recovery JMP $+2. Setup retires only together with a following
 * port cycle (the io_burst rule). The burst's stop conditions are checked
 * before every further instruction; a run whose successor the lean burst
 * could continue (another hot port, string I/O) keeps that route. */
enum { PIT_STEP_STOP, PIT_STEP_SETUP, PIT_STEP_IO };
#define PIT_RUN_MAX 12u
struct pit_step {
    uint8_t kind, len, op, modrm;
    uint16_t port;
    uint32_t imm;
};
static void pit_step_decode(struct dosvm *v, const struct v86_frame *f, const struct dpmi_seg *cs,
                            unsigned at, uint16_t dx, struct pit_step *s)
{
    uint8_t b[5] = {0};
    bool big = cs && cs->big;
    *s = (struct pit_step){PIT_STEP_STOP, 0, 0, 0, 0, 0};
    if (!lean_fetch(v, f, cs, at, &b[0])) return;
    s->op = b[0];
    switch (b[0]) {
    case 0x90: s->kind = PIT_STEP_SETUP; s->len = 1; return;
    case 0xEB: case 0xB0:
        if (!lean_fetch(v, f, cs, at + 1, &b[1]) || (b[0] == 0xEB && b[1])) return;
        s->imm = b[1]; s->kind = PIT_STEP_SETUP; s->len = 2; return;
    case 0x88: case 0x8A: case 0x86: case 0x30: case 0x31: case 0x32: case 0x33:
        if (!lean_fetch(v, f, cs, at + 1, &b[1])) return;
        if (((b[0] == 0x88 || b[0] == 0x86) && b[1] == 0xC4) || ((b[0] == 0x8A || b[0] == 0x86) && b[1] == 0xE0) ||
            (b[0] >= 0x30 && b[0] <= 0x33 && b[1] == 0xC0)) {
            s->modrm = b[1]; s->kind = PIT_STEP_SETUP; s->len = 2;
        }
        return;
    case 0xBA: {
        unsigned bytes = big ? 4 : 2;
        for (unsigned i = 0; i < bytes; i++) {
            if (!lean_fetch(v, f, cs, at + 1 + i, &b[1 + i])) return;
            s->imm |= (uint32_t)b[1 + i] << (8 * i);
        }
        s->kind = PIT_STEP_SETUP; s->len = (uint8_t)(1 + bytes); return;
    }
    case 0xE4: case 0xE6:
        if (!lean_fetch(v, f, cs, at + 1, &b[1])) return;
        s->port = b[1]; s->len = 2; break;
    case 0xEC: case 0xEE: s->port = dx; s->len = 1; break;
    default: return;
    }
    if (s->port == 0x40 || s->port == 0x43) s->kind = PIT_STEP_IO;
    else s->len = 0;
}
/* The run after a first PIT access of length len: true when the trap-entry
 * route keeps it (its first stop is not an instruction the lean burst
 * could continue with). */
static bool pit_run_plan(struct dosvm *v, const struct v86_frame *f, const struct dpmi_seg *cs, unsigned len)
{
    uint16_t dx = (uint16_t)f->tf.edx;
    unsigned at = len;
    for (unsigned n = 0; n < PIT_RUN_MAX; n++) {
        struct pit_step s;
        pit_step_decode(v, f, cs, at, dx, &s);
        if (s.kind == PIT_STEP_STOP) {
            uint8_t next;
            return lean_fetch(v, f, cs, at, &next) && !io_burst_candidate(next);
        }
        if (s.op == 0xBA) dx = (uint16_t)s.imm;
        at += s.len;
    }
    return true; /* the budget ends the run; the rest traps again */
}
static bool pit_run_blocked(const struct dosvm *v, const struct v86_frame *f)
{
    return v->info.state >= DOSVM_STOPPING || g_need_resched || (f->tf.eflags & V86_TF) ||
        v->dpmi.dr7 || v->dpmi.return_steps || v->monitor.shadow || v->dpmi.shadow ||
        (v86_vif(&v->monitor) && v86_irq_pending(&v->monitor) >= 0);
}
static void pit_run_setup(struct v86_frame *n, const struct pit_step *s, bool big)
{
    uint32_t a = n->tf.eax;
    switch (s->op) {
    case 0xB0: a = (a & ~0xFFu) | s->imm; break;
    case 0x88: case 0x8A: a = (a & ~0xFF00u) | ((a & 0xFFu) << 8); break;  /* MOV AH,AL */
    case 0x86: a = (a & ~0xFFFFu) | ((a & 0xFFu) << 8) | ((a >> 8) & 0xFFu); break; /* XCHG AH,AL */
    case 0x30: case 0x32: case 0x31: case 0x33:
        if (s->op == 0x30 || s->op == 0x32) a &= ~0xFFu;      /* XOR AL,AL */
        else a = big ? 0 : a & ~0xFFFFu;                       /* XOR (E)AX,(E)AX */
        /* XOR r,r: OF=CF=SF=0, ZF=PF=1; AF undefined (Intel SDM 2B XOR), kept. */
        n->tf.eflags = (n->tf.eflags & ~0x8C5u) | 0x44u;
        break;
    case 0xBA:
        n->tf.edx = big ? s->imm : (n->tf.edx & ~0xFFFFu) | (uint16_t)s->imm; break;
    default: break; /* NOP, JMP $+2 */
    }
    n->tf.eax = a;
}
/* Retire the run that follows the first, already retired PIT access. */
static void fast_pit_run(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs)
{
    bool big = cs && cs->big, pm = !(f->tf.eflags & V86_VM);
    struct v86_frame n = *f;
    unsigned at = 0;
    for (unsigned steps = 0; steps < PIT_RUN_MAX && !pit_run_blocked(v, f); steps++) {
        struct pit_step s;
        pit_step_decode(v, f, cs, at, (uint16_t)n.tf.edx, &s);
        if (s.kind == PIT_STEP_STOP) return;
        if (s.kind == PIT_STEP_SETUP) {
            pit_run_setup(&n, &s, big);
            at += s.len;
            continue;
        }
        bool write = s.op == 0xE6 || s.op == 0xEE;
        uint32_t value = n.tf.eax;
        int e = 0;
        /* Refused before any device state changed (a programming write):
         * the setup and this cycle stay for the next exit. */
        if (!dosvm_io_hot(v, s.port, 1, write, &value, &e) || e) return;
        if (!write) n.tf.eax = (n.tf.eax & ~0xFFu) | (value & 0xFFu);
        n.tf.eip += at + s.len;
        if (!big) n.tf.eip &= 0xFFFF;
        *f = n; at = 0;
        if (!pm) v->monitor.stats.insn[write ? V86_OUT : V86_IN]++;
        v->perf.batched++; v->cad.w[v->cad.bank].pit_run++;
    }
}
/* The IRQ-off part of dosvm_trap_fast; its I/O time on the phase clock. */
static bool fast_retire(struct dosvm *v, struct trap_frame *tf, const struct dpmi_seg *cs,
                        uint8_t op, unsigned len, uint16_t port, bool select)
{
    struct v86_frame *f = (struct v86_frame *)tf;
    bool pm = !(tf->eflags & V86_VM);
    perf_io_begin(v, true);
    route_candidate(v);
    if (pm ? v->dpmi.shadow : v->monitor.shadow) return lean_refuse(v, DOSVM_LEAN_SHADOW);
    if (!lean_before(v, f)) return false;
    if (v->monitor.io != dosvm_io) return lean_refuse(v, DOSVM_LEAN_DECODE);
    bool write = op == 0xEE || op == 0xEF || op == 0xE6;
    unsigned width = op == 0xEF ? 2 : 1;
    if (select) {
        unsigned video = v->port_hint[2];
        if (video >= DOSVM_PORTS || v->ports[video].handler != dosvm_vga_port ||
            port < v->ports[video].first || port > v->ports[video].last) return false;
        if (!dosvm_vga_select_ok(v, port, width, tf->eax)) return lean_refuse(v, DOSVM_LEAN_DECODE);
    }
    v->perf.trap_active = true; v->perf.trap_cycles = 0;
    v->perf.io_valid = false;
    if (select) {
        v->perf.cause = DOSVM_COST_VGA_IO;
        v->perf.io_port = port; v->perf.io_valid = true;
        v->perf.io_dispatches++;
        dosvm_perf_mark(v, DOSVM_PH_HANDLER);
        dosvm_vga_select_fast(v, port, width, tf->eax);
        dosvm_perf_mark(v, DOSVM_PH_DISPATCH);
    } else {
        uint32_t value = tf->eax;
        int e = 0;
        if (!dosvm_io_hot(v, port, 1, write, &value, &e)) {
            /* Refused before any device state changed (a hint, a PIT
             * programming write): the ordinary exit decodes it again. */
            v->perf.trap_active = false; v->perf.io_valid = false;
            return false;
        }
        if (e) {
            /* A device error: lean_io's result 2, reported by the tail. */
            lean_refuse(v, DOSVM_LEAN_ERROR);
            v->fast_retired = true; v->fast_error = e;
            v->fast_port = port; v->fast_cause = (uint8_t)v->perf.cause;
            (void)dosvm_io_clock(v);
            v->perf.trap_active = false; v->perf.io_valid = false;
            return false;
        }
        if (!write) tf->eax = (tf->eax & ~0xFFu) | (value & 0xFFu);
    }
    tf->eip += len;
    if (!cs || !cs->big) tf->eip &= 0xFFFF;
    if (!select && (port == 0x40 || port == 0x43)) fast_pit_run(v, f, cs); /* fx-dosvideo r2 */
    /* fx-oplpoll: a status read retires the delay that follows with it;
     * fx-wc2-pmflags: an index or data write too (the register write's
     * delays and its second OUT, dosvm_opl_poll.inc). */
    if (!select && opl_poll_port(v, port)) {
        int e = dosvm_opl_poll(v, f, cs);
        if (e) {
            /* A device error at a later read: reported by the tail. */
            lean_refuse(v, DOSVM_LEAN_ERROR);
            v->fast_retired = true; v->fast_error = e;
            v->fast_port = port; v->fast_cause = (uint8_t)v->perf.cause;
            (void)dosvm_io_clock(v);
            v->perf.trap_active = false; v->perf.io_valid = false;
            return false;
        }
    }
    if (pm) dpmi_lean_retire(v, f);
    else {
        v->monitor.stats.insn[write ? V86_OUT : V86_IN]++;
        if (v->dpmi.active) v->dpmi.if_steps = 0; /* dpmi_deliver's if_recovery_end */
    }
    return fast_finish(v, f, port);
}
bool dosvm_trap_fast(struct trap_frame *tf)
{
    if (tf->vector != 13 || (tf->err && tf->err != (0x21u << 3 | 2) && tf->err != (0x33u << 3 | 2) &&
                             tf->err != (0x1Au << 3 | 2))) return false;
    struct dosvm *v = owner(g_current);
    if (!v || !v->continuation) return false;
    if (v->fast_retired) {
        if (tf->err && !(tf->eflags & V86_VM)) v->perf.control_fast[8]++;
        return false;
    }
    vme_import(v, (const struct v86_frame *)tf);
    bool pm = !(tf->eflags & V86_VM);
    if (tf->err && !pm) return false;
    /* trap_dispatch hands a ring-3 frame to the monitor only for a running
     * DPMI client (dosvm_client); anything else keeps its ordinary route. */
    if (pm != v->frame_pm || (pm && !v->dpmi.active)) {
        if (tf->err && pm) v->perf.control_fast[8]++;
        return false;
    }
    /* V86 decodes only a likely hot port access. PM additionally offers
     * CLI/STI and the selected IDT faults for register-only services. */
    uint16_t dx = (uint16_t)tf->edx;
    bool likely_port = dx == 0x3C4 || dx == 0x3C5 || dx == 0x3CE || dx == 0x3CF || fast_port(v, dx) ||
        fast_site_known(v, pm, (uint16_t)tf->cs, tf->eip);
    if (!pm && !likely_port) return false; /* most V86 #GPs: INT/IRET/flags, not counted */
    /* The monitor's time starts here, refused or not: dosvm_perf_enter
     * and dosvm_trap find phase 2 and keep this stamp (or, as dosvm_trap,
     * an earlier monitor stamp still pending). */
    if (v->perf.phase != 2) perf_exit_begin(v);
    struct v86_frame *f = (struct v86_frame *)tf;
    struct dpmi_seg seg, *cs = 0;
    if (pm) {
        if (!dpmi_seg(v, (uint16_t)tf->cs, &seg) || !seg.code || !seg.present)
            return route_candidate(v), lean_refuse(v, DOSVM_LEAN_DECODE);
        cs = &seg;
    }
    uint8_t op;
    unsigned len = 1;
    bool wide = cs && cs->big;
    if (!lean_fetch(v, f, cs, 0, &op)) return route_candidate(v), lean_refuse(v, DOSVM_LEAN_DECODE);
    if (op == 0x66) {
        wide = !wide;
        if (!lean_fetch(v, f, cs, len++, &op)) return route_candidate(v), lean_refuse(v, DOSVM_LEAN_DECODE);
    }
    if (tf->err || (pm && (op == 0xFA || op == 0xFB))) {
        crit_begin();
        if (crit_label) crit_label("dosvm_control");
        dosvm_perf_mark(v, DOSVM_PH_DISPATCH);
        v->perf.io_raw = true;
        bool retired = fast_control(v, f, cs, op, len);
        v->perf.io_raw = false;
        if (!retired) dosvm_perf_mark(v, DOSVM_PH_ENTRY);
        return retired;
    }
    if (!likely_port) return false;
    uint16_t port = (uint16_t)tf->edx;
    bool select = (op == 0xEE || (op == 0xEF && !wide)) &&
        (port == 0x3C4 || port == 0x3C5 || port == 0x3CE || port == 0x3CF);
    if (!select) {
        uint8_t imm;
        if (len != 1 || (op != 0xEC && op != 0xEE && op != 0xE4 && op != 0xE6)) return false;
        if (op < 0xE8) {
            if (!lean_fetch(v, f, cs, len++, &imm)) return false;
            port = imm;
        }
        if (!fast_port(v, port)) return false;
        if (port >= 0x40 && port <= 0x43 && !pit_run_plan(v, f, cs, len)) return false;
    }
    /* fx-dosvideo r2 (vm_perf_site): the code at a PIT access that retires
     * alone, once per window (T23 5aa45cc4: 7000 latch/read pairs a second
     * took two exits each in the Warcraft II intro). */
    if (!select && port >= 0x40 && port <= 0x43) {
        struct dosvm_cad_window *cw = &v->cad.w[v->cad.bank];
        cw->site_hits++;
        if (!cw->site_len) {
            unsigned n = 0;
            while (n < sizeof(cw->site_bytes) && lean_fetch(v, f, cs, n, &cw->site_bytes[n])) n++;
            cw->site_len = (uint8_t)n; cw->site_port = port; cw->site_pm = pm;
            cw->site_cs = (uint16_t)tf->cs; cw->site_eip = tf->eip;
        }
    }
    crit_begin();
    if (crit_label) crit_label("dosvm_fast");
    dosvm_perf_mark(v, DOSVM_PH_DISPATCH);
    v->perf.io_raw = true;
    bool retired = fast_retire(v, tf, cs, op, len, port, select);
    v->perf.io_raw = false;
    if (!retired) dosvm_perf_mark(v, DOSVM_PH_ENTRY);  /* trap_dispatch's route follows */
    return retired;
}

void dosvm_launch_video(struct dosvm *v)
{
    dosvm_fullscreen_video(v);
    if (v->launch_armed && v->launch_exec && !v->launch_failed && !v->launch_ready) {
        v->launch_ready = true;
        dosvm_present_notify(v);
    }
}
void dosvm_console_byte(struct dosvm *v, uint8_t byte)
{
    if (!v->info.dos_ready && v->boot_log_count < sizeof(v->boot_log))
        v->boot_log[v->boot_log_count++] = (char)byte;
    if (byte == '\r' || byte == '\n') {
        v->console_length = 0; v->console_sequence++;
        dosvm_present_notify(v); return;
    }
    if (byte >= 32 && byte < 127 && v->console_length < sizeof(v->console_line) - 1) {
        v->console_line[v->console_length++] = (char)byte;
        v->console_line[v->console_length] = 0;
    }
}

static void dosvm_trace_flush(struct dosvm *v)
{
    uint32_t flags = irq_save(); irq_restore(flags);
    if (!(flags & V86_IF) || (dosvm_in_irq(v) && v->info.state != DOSVM_STOPPING)) return;
    uint64_t begin = v->deferred_trace.count || v->deferred_trace.dropped || v->rte200_log.count ? dosvm_perf_clock() : 0;
    if (!v->memory.pool.hold && (!v->irq.rm_active || v->info.state == DOSVM_STOPPING)) {
        for (unsigned i = 0; i < v->rte200_log.count; i++)
            klog("[dosvm] compat rte200 %04x:%04x vm=%u gen=%u", v->rte200_log.event[i].cs,
                 v->rte200_log.event[i].ip, v->info.key.id, v->info.key.generation);
        v->rte200_log.count = 0;
    }
    for (unsigned i = 0; i < v->deferred_trace.count; i++)
        rec_diag(dosvm_probe(v), "%s", v->deferred_trace.line[i]);
    v->deferred_trace.count = 0;
    if (v->deferred_trace.dropped) {
        rec_diag(dosvm_probe(v), "group=vm_trace_drop vm=%u gen=%u count=%u",
                 v->info.key.id, v->info.key.generation, v->deferred_trace.dropped);
        v->deferred_trace.dropped = 0;
    }
    if (begin) v->perf.log_cycles += dosvm_perf_clock() - begin;
}

void dosvm_diag(struct dosvm *v, const char *fmt, ...)
{
    if (!(g_boot.flags & CBI_F_VERBOSE)) return;
    uint32_t flags = irq_save(); irq_restore(flags);
    bool defer = !(flags & V86_IF) || (dosvm_in_irq(v) && v->info.state != DOSVM_STOPPING);
    if (defer && v->deferred_trace.count == ARRAY_SIZE(v->deferred_trace.line)) {
        if (v->deferred_trace.dropped != UINT32_MAX) v->deferred_trace.dropped++;
        return;
    }
    char line[240];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (defer) {
        memcpy(v->deferred_trace.line[v->deferred_trace.count++], line, strlen(line) + 1);
    } else {
        dosvm_trace_flush(v);
        uint64_t begin = dosvm_perf_clock();
        rec_diag(dosvm_probe(v), "%s", line);
        v->perf.log_cycles += dosvm_perf_clock() - begin;
    }
}

/* Called only with physical IF enabled in the worker, never from the timer
 * hook. Ages come from INTA, including PIC poll acknowledgements. Sampling
 * ISR alone cannot distinguish an EOI and reinjection in the same trap. */
static void dosvm_pic_stall(struct dosvm *v, const struct v86_frame *f)
{
    if (!(g_boot.flags & CBI_F_VERBOSE) || v->info.state >= DOSVM_STOPPING ||
        v->trace.pic_stalls >= DOSVM_PIC_STALL_LIMIT) return;
    struct {
        uint64_t age;
        uint8_t chip, irq, isr, irr, imr, ae, sm;
    } sample[16];
    unsigned count = 0;
    uint32_t flags = irq_save();
    uint64_t tick = g_ticks;
    for (unsigned chip = 0; chip < 2; chip++) {
        struct v86_pic *p = &v->monitor.pic[chip];
        uint8_t pending = p->isr & ~p->stall_reported;
        if (!pending) continue;
        for (unsigned irq = 0; irq < 8; irq++) {
            uint8_t bit = 1u << irq;
            if (!(pending & bit) || v->trace.pic_stalls >= DOSVM_PIC_STALL_LIMIT) continue;
            uint64_t age = tick - p->service_tick[irq];
            if (age <= DOSVM_PIC_STALL_TICKS) continue;
            p->stall_reported |= bit;
            sample[count].age = age; sample[count].chip = chip; sample[count].irq = irq + chip * 8;
            sample[count].isr = p->isr; sample[count].irr = p->irr; sample[count].imr = p->imr;
            sample[count].ae = p->auto_eoi; sample[count].sm = p->special_mask;
            count++;
            v->trace.pic_stalls++;
        }
    }
    irq_restore(flags);
    for (unsigned i = 0; i < count; i++) {
        klog("[dosvm] event=pic_stall vm=%u gen=%u pic=%u irq=%u ms=%llu cs=%04x eip=%08x isr=%02x irr=%02x imr=%02x vec=%02x to=%04x:%08x boundary=%s at=%04x:%08x pm=%u depth=%u ae=%u sm=%u",
             v->info.key.id, v->info.key.generation, sample[i].chip, sample[i].irq, sample[i].age,
             f->tf.cs & 0xFFFF, f->tf.eip, sample[i].isr, sample[i].irr, sample[i].imr,
             v->monitor.stats.last_vector & 255, v->trace.injected_cs, v->trace.injected_eip,
             v->trace.boundary ? v->trace.boundary : "none", v->trace.boundary_cs, v->trace.boundary_eip,
             !(f->tf.eflags & V86_VM), v->dpmi.depth, sample[i].ae, sample[i].sm);
    }
}

/* f3-10: sample the interrupted guest, before emulation or IRQ injection can
 * replace CS:EIP with a handler's entry. Device time keeps advancing while
 * virtual IF is clear. Only this preemptible path prints, never the IRQ hook.
 * Start with graphics, so a slow WAD load cannot use the menu's budget. */
static void dosvm_heartbeat(struct dosvm *v, const struct v86_frame *f)
{
    if (!(g_boot.flags & CBI_F_VERBOSE) || v->info.state >= DOSVM_STOPPING ||
        v->trace.heartbeats >= DOSVM_HEARTBEAT_LIMIT) return;
    uint32_t flags = irq_save();
    uint64_t tick = g_ticks; /* coherent on i686, including the low-word wrap */
    irq_restore(flags);
    if (!v->trace.heartbeat_started) {
        if (!(v->vga.gc[6] & 1)) return;
        v->trace.heartbeat_started = true;
        v->trace.heartbeat_tick = tick;
        return;
    }
    if (tick - v->trace.heartbeat_tick < DOSVM_HEARTBEAT_TICKS) return;
    /* The timer IRQ mutates PIT, PIC and DSP counters. Copy a single coherent
     * sample before the first UART write, without copying the large queues. */
    struct {
        uint64_t tick, edges, lost;
        struct v86_pic pic[2];
        struct dosvm_pit_channel pit;
        struct dosvm_dma_channel dma;
        struct dosvm_sb_transfer x;
        uint32_t irq0, irq1, sb_irqs, kq, kr, units, sb_edges, services;
        uint32_t frames, starts, linear, planes, faults;
        uint32_t harvests, pages, direct, chain;
        uint64_t harvest_cycles, remap_cycles, present_cycles;
        uint32_t port_remaps, burst_insn;
        uint8_t kcmd, sb_irq, causes, error;
    } r;
    flags = irq_save();
    r.tick = g_ticks; r.edges = v->pit.edges; r.lost = v->pit.dropped_ticks;
    memcpy(r.pic, v->monitor.pic, sizeof(r.pic)); r.pit = v->pit.channel[0];
    r.irq0 = v->monitor.stats.delivered[0]; r.irq1 = v->monitor.stats.delivered[1];
    r.kq = v->kbd.count; r.kr = v->kbd.reads; r.kcmd = v->kbd.command;
    const struct dosvm_sb16 *sb = &v->audio.sb;
    r.x = sb->x; r.dma = v->audio.dma.ch[r.x.channel & 7];
    r.units = sb->units; r.sb_edges = sb->irq_edges; r.services = sb->services;
    r.sb_irq = sb->irq; r.sb_irqs = v->monitor.stats.delivered[sb->irq & 15];
    r.causes = sb->causes; r.error = sb->last_error;
    r.frames = v->video_frames; r.starts = v->video_starts;
    r.linear = v->video_linear_harvests; r.planes = v->video_flushes; r.faults = v->video_faults;
    r.harvests = v->perf.harvests; r.pages = v->perf.direct_pages;
    r.harvest_cycles = v->perf.harvest_cycles;
    r.port_remaps = v->perf.port_remaps; r.remap_cycles = v->perf.remap_cycles;
    r.present_cycles = v->perf.present_cycles; r.burst_insn = v->perf.burst_insn;
    r.direct = v->video_direct; r.chain = !!(v->vga.seq[4] & 8);
    v->trace.heartbeat_tick = r.tick;
    unsigned n = ++v->trace.heartbeats;
    irq_restore(flags);
    unsigned id = v->info.key.id, gen = v->info.key.generation;
    dosvm_diag(v, "group=vm_heartbeat vm=%u gen=%u n=%u tick=%llu pm=%u cs=%04x eip=%08x if=%u vif=%u arm=%u sh=%u depth=%u",
             id, gen, n, r.tick, !(f->tf.eflags & V86_VM), f->tf.cs & 0xFFFF, f->tf.eip,
             !!(f->tf.eflags & V86_IF), v86_vif(&v->monitor), v->dpmi.if_armed,
             v->monitor.shadow || v->dpmi.shadow, v->dpmi.depth);
    dosvm_diag(v, "group=vm_beat_irq vm=%u gen=%u n=%u irr=%02x%02x isr=%02x%02x imr=%02x%02x irq0=%u irq1=%u kq=%u kr=%u kcmd=%02x",
             id, gen, n, r.pic[1].irr, r.pic[0].irr, r.pic[1].isr, r.pic[0].isr,
             r.pic[1].imr, r.pic[0].imr, r.irq0, r.irq1, r.kq, r.kr, r.kcmd);
    dosvm_diag(v, "group=vm_beat_pit vm=%u gen=%u n=%u edges=%llu lost=%llu reload=%u pending=%u mode=%u run=%u gate=%u",
             id, gen, n, r.edges, r.lost, r.pit.reload, r.pit.pending, r.pit.mode, r.pit.running, r.pit.gate);
    dosvm_diag(v, "group=vm_beat_sb vm=%u gen=%u n=%u ch=%u addr=%04x count=%04x units=%u edges=%u irq=%u hits=%u ack=%u a=%u p=%u w=%u m=%u cause=%02x err=%u",
             id, gen, n, r.x.channel, r.dma.address, r.dma.count, r.units, r.sb_edges, r.sb_irq, r.sb_irqs,
             r.services, r.x.active, r.x.paused, r.x.waiting, r.dma.masked, r.causes, r.error);
    dosvm_diag(v, "group=vm_beat_vga vm=%u gen=%u n=%u frames=%u flips=%u linear=%u planes=%u faults=%u direct=%u chain=%u",
             id, gen, n, r.frames, r.starts, r.linear, r.planes, r.faults, r.direct, r.chain);
    /* Split wide counters to respect the 240-byte record envelope. */
    dosvm_diag(v, "group=vm_beat_vga vm=%u gen=%u n=%u part=fast faults=%u port_remaps=%u burst_insn=%u",
             id, gen, n, r.faults, r.port_remaps, r.burst_insn);
    dosvm_diag(v, "group=vm_beat_vga vm=%u gen=%u n=%u part=time remap_us=%llu present_us=%llu",
             id, gen, n, perf_us(r.remap_cycles), perf_us(r.present_cycles));
    dosvm_diag(v, "group=vm_beat_vga_mem vm=%u gen=%u n=%u harvests=%u dirty_pages=%u harvest_us=%llu",
             id, gen, n, r.harvests, r.pages, perf_us(r.harvest_cycles));
}

/* Runtime diagnostics live here to keep record ownership in the lifecycle
 * service. Call only from the preemptible monitor, never dosvm_tick or an
 * IF-disabled device transaction (polled UART writes can lose PIT ticks). */
static const char *dosvm_step_owner(const struct dosvm *v, const struct v86_frame *f, uint32_t dr6)
{
    const struct dpmi *d = &v->dpmi;
    if (!(f->tf.eflags & V86_VM) && d->return_steps && d->return_slot < DPMI_WATCH &&
        !d->watch[d->return_slot].used && (dr6 & (1u << d->return_slot))) return "pm_checkpoint";
    if (!(dr6 & (1u << 14))) return "client";
    if (f->tf.eflags & V86_VM) {
        if (v->monitor.shadow) return "rm_ss";
        return v86_vif(&v->monitor) && v86_irq_pending(&v->monitor) >= 0 ? "rm_irq" : "rm_tf";
    }
    if (d->if_step) return "pm_if";
    if (d->if_armed) return "pm_flags";
    if (d->return_step && (uint16_t)f->tf.cs == d->return_step_target_cs && (uint16_t)f->tf.user_ss == d->return_ss &&
        d->depth == d->return_depth && d->clients == d->return_client) return "pm_return";
    if (d->shadow_step) return "pm_shadow";   /* fx-doomwin: t23-dosperf's STI-shadow step */
    return "client";
}

void dosvm_trace(struct dosvm *v, enum dosvm_trace_kind kind, const struct v86_frame *f,
                 uint32_t a, uint32_t b, uint32_t c)
{
    static const uint8_t limits[DOSVM_TRACE_COUNT] = {32, 24, 10, 32, 8, 64, 10, 1};
    if (kind != DOSVM_TRACE_FAULT && !(g_boot.flags & CBI_F_VERBOSE)) return;
    if (kind == DOSVM_TRACE_FLAGS) dosvm_boundary(v, f, a ? "if_restore" : b ? "if_arm" : "cli");
    if (kind == DOSVM_TRACE_FLAGS && !v->trace.timer_programmed && !a && !v->dpmi.if_armed) {
        struct dpmi_seg cs;
        /* Extender initialization contains many 16-bit CLI/STI pairs.
         * Keep the sample budget for the application's flat code. */
        if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || !cs.big) return;
    }
    if (kind == DOSVM_TRACE_VECTOR && (a >> 8) == 0x0205 && (uint8_t)a == v->monitor.pic[0].base &&
        v->trace.irq_epochs < 4) {
        v->trace.irq_epochs++;
        v->trace.used[DOSVM_TRACE_IRQ0] = 0;
    }
    /* DOS/4GW can spend seconds loading the WAD before the application's
     * PIT setup. Reserve clock samples for the programmed guest timer. */
    if (kind == DOSVM_TRACE_PIT && a == 0x40 && !v->pit.channel[0].write_phase &&
        v->pit.channel[0].pending && !v->trace.timer_programmed) {
        v->trace.timer_programmed = true;
        v->trace.used[DOSVM_TRACE_DB_PM] = v->trace.used[DOSVM_TRACE_FLAGS] = 0;
        if (v->trace.irq_epochs < 4) {
            v->trace.irq_epochs++;
            v->trace.used[DOSVM_TRACE_IRQ0] = 0;
        }
    }
    if (v->trace.used[kind] >= limits[kind]) return;
    if (kind == DOSVM_TRACE_TIMER) {
        if (!v->trace.timer_programmed) return;
        if (v->trace.used[kind] && g_ticks - v->trace.timer_tick < 250) return;
        v->trace.timer_tick = g_ticks;
    }
    unsigned n = ++v->trace.used[kind];
    bool pm = !(f->tf.eflags & V86_VM);
    switch (kind) {
    case DOSVM_TRACE_VECTOR:
        dosvm_diag(v, "group=vm_vec vm=%u gen=%u n=%u api=%04x vec=%02x sel=%04x off=%08x pm=%u cs=%04x eip=%08x",
                 v->info.key.id, v->info.key.generation, n, a >> 8, a & 255, b, c, pm,
                 f->tf.cs & 0xFFFF, f->tf.eip);
        break;
    case DOSVM_TRACE_PIT: {
        unsigned ch = a == 0x43 ? b >> 6 : a - 0x40;
        const struct dosvm_pit_channel *p = &v->pit.channel[ch];
        dosvm_diag(v, "group=vm_pit vm=%u gen=%u n=%u port=%02x byte=%02x ch=%u mode=%u access=%u reload=%u pending=%u half=%u cs=%04x eip=%08x vif=%u armed=%u",
                 v->info.key.id, v->info.key.generation, n, a, b, ch, p->mode, p->access,
                 p->reload, p->pending, p->write_phase, f->tf.cs & 0xFFFF, f->tf.eip, v86_vif(&v->monitor), v->dpmi.if_armed);
        break;
    }
    case DOSVM_TRACE_IRQ0:
        dosvm_diag(v, "group=vm_irq0 vm=%u gen=%u epoch=%u n=%u pm=%u cs=%04x eip=%08x if=%u vif=1 tf=%u vec=%02x to_pm=%u sel=%04x off=%08x",
                 v->info.key.id, v->info.key.generation, v->trace.irq_epochs, n, pm, f->tf.cs & 0xFFFF,
                 f->tf.eip, !!(f->tf.eflags & V86_IF), !!(f->tf.eflags & V86_TF), a, v->frame_pm, b, c);
        break;
    case DOSVM_TRACE_DB_PM: case DOSVM_TRACE_DB_RM:
        dosvm_diag(v, "group=vm_db vm=%u gen=%u n=%u pm=%u cs=%04x eip=%08x dr6=%08x cause=%08x tf=%u if=%u vif=%u armed=%u step=%s hits=%u",
                 v->info.key.id, v->info.key.generation, n, pm, f->tf.cs & 0xFFFF, f->tf.eip, a, b,
                 !!(f->tf.eflags & V86_TF), !!(f->tf.eflags & V86_IF), v86_vif(&v->monitor), v->dpmi.if_armed,
                 dosvm_step_owner(v, f, b), v->perf.return_hits);
        break;
    case DOSVM_TRACE_FLAGS:
        dosvm_diag(v, "group=vm_if vm=%u gen=%u n=%u restore=%u matched=%u cs=%04x eip=%08x vif=%u armed=%u seed=%u seed_cs=%04x seed_ip=%08x",
                 v->info.key.id, v->info.key.generation, n, a, b, f->tf.cs & 0xFFFF, f->tf.eip,
                 v86_vif(&v->monitor), v->dpmi.if_armed, v->dpmi.decode_valid, v->dpmi.decode_cs, v->dpmi.decode_eip);
        break;
    case DOSVM_TRACE_TIMER: {
        uint32_t flags = irq_save();
        uint64_t tick = g_ticks, clocks = v->pit.clocks, edges = v->pit.edges;
        uint32_t delivered = v->monitor.stats.delivered[0];
        struct v86_pic pic = v->monitor.pic[0];
        irq_restore(flags);
        dosvm_diag(v, "group=vm_clock vm=%u gen=%u n=%u tick=%llu clocks=%llu edges=%llu delivered=%u reload=%u",
                 v->info.key.id, v->info.key.generation, n, tick, clocks, edges, delivered, v->pit.channel[0].reload);
        dosvm_diag(v, "group=vm_gate vm=%u gen=%u n=%u pm=%u cs=%04x eip=%08x if=%u vif=%u armed=%u shadow=%u irr=%02x isr=%02x imr=%02x",
                 v->info.key.id, v->info.key.generation, n, pm, f->tf.cs & 0xFFFF, f->tf.eip,
                 !!(f->tf.eflags & V86_IF), v86_vif(&v->monitor), v->dpmi.if_armed,
                 v->monitor.shadow || v->dpmi.shadow, pic.irr, pic.isr, pic.imr);
        break;
    }
    case DOSVM_TRACE_FAULT: {
        const struct dpmi_record *r = v->dpmi.depth ? &v->dpmi.rec[v->dpmi.depth - 1] : 0;
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_fault_pc vm=%u gen=%u pm=%u vec=%u cs=%04x eip=%08x linear=%08x address=%08x error=%x depth=%u kind=%u flags=%x",
                 v->info.key.id, v->info.key.generation, pm, v->info.fault_vector,
                 f->tf.cs & 0xFFFF, f->tf.eip, v->info.fault_eip, v->info.fault_address, v->info.fault_error,
                 v->dpmi.depth, r ? r->kind : 0, r ? r->flags : 0);
        break;
    }
    default: break;
    }
}

bool dosvm_admit(uint64_t free_bytes, uint64_t reserved, uint64_t resident,
                 uint32_t request, struct dosvm_admission *out)
{
    uint64_t outstanding = reserved >= resident ? reserved - resident : UINT64_MAX;
    bool ok = request >= DOSVM_LOW_CAP && request <= DOSVM_RESIDENT_CAP &&
              !(request & (PAGE_SIZE - 1)) && outstanding <= free_bytes &&
              (uint64_t)request + DOSVM_HEADROOM <= free_bytes - outstanding;
    if (out) *out = (struct dosvm_admission){free_bytes, reserved, resident,
        outstanding, request, DOSVM_HEADROOM, ok};
    return ok;
}

struct dosvm *dosvm_lookup(struct dosvm_key key)
{
    if (!slots || !key.id || key.id > DOSVM_LIMIT || !key.generation) return 0;
    struct dosvm *v = &slots[key.id - 1];
    return gen_matches(v->info.key.generation, key.generation) ? v : 0;
}
struct dosvm_key dosvm_key(const struct dosvm *v) { return v->info.key; }
bool dosvm_valid(struct dosvm_key key)
{
    struct dosvm *v = dosvm_lookup(key);
    return v && v->info.state < DOSVM_STOPPING;
}
void dosvm_info(const struct dosvm *v, struct dosvm_info *out)
{
    *out = v->info;
    out->pool_resident = v->memory.pool.resident * PAGE_SIZE;
    out->pool_swapped = v->memory.pool.swapped * PAGE_SIZE;
    out->pool_pinned = v->memory.pool.pinned * PAGE_SIZE;
}
void dosvm_snapshot(struct dosvm_ledger *out)
{
    memset(out, 0, sizeof(*out));
    if (!slots) return;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct dosvm *v = &slots[i];
        if (initializing[i]) {
            out->vms++; out->reserved += initializing[i];
            continue;
        }
        if (!v->info.key.generation || v->info.state == DOSVM_DEAD) continue;
        out->vms++;
        out->tasks += v->task != 0;
        /* Count owned backing once, including unmapped EMS-window backing.
         * f3-46: pool frames only while resident, plus the object records. */
        const struct vm_pool *pool = &v->memory.pool;
        if (v->as.pd_phys) out->pages += DOSVM_PAGES + pool->resident + pool->dir_pages + v->as.tables + 1;
        out->pages += v->audio.q.page_count; /* f3-05 PCM/event queues */
        out->pages += v->read_pages + v->save.index_pages + v->save.buffer_pages;
        out->committed += pool->commit; out->swapped += pool->swapped;
        out->pinned += pool->pinned; out->cache += v->read_pages;
        out->overlay_rows += v->sector_count;
        out->handles += v->base_open + v->overlay_open;
        out->devices += 4; /* authoritative PIC, PIT, text/input service and VGA adapter */
        out->reserved += v->info.commitment;
        out->resident += v->info.resident;
    }
}

/* The VM worker owns monitor/VGA transactions. Only independent callers
 * (creation, controller copies/text snapshots) may schedule inside a copy.
 * Disk gate holders must finish seek/transfer/cache publication first. */
static bool copy_preemptible(const struct dosvm *v)
{ return g_current && g_current != v->task && !v->disk_busy; }

bool dosvm_range(const struct dosvm *v, uint32_t linear, unsigned bytes, bool write)
{
    uint32_t end=VM_POOL_BASE+v->memory.quota;
    bool low=linear<DOSVM_LINEAR_END && bytes<=DOSVM_LINEAR_END-linear;
    bool pool=linear>=VM_POOL_BASE && linear<=end && bytes<=end-linear;
    if ((!low && !pool) || !v->as.pd_phys)
        return false;
    unsigned pages = 0;
    while (bytes) {
        unsigned n = PAGE_SIZE - (linear & (PAGE_SIZE - 1));
        if (n > bytes) n = bytes;
        /* f3-46: a committed pool page or a mapped EMS-window alias is
         * valid whether or not it is resident now; a present translation
         * keeps its own permission check. */
        /* fx-bc-dos3: a store into a Protected page is the VMM's own write. */
        if (!(linear >= 0xA0000 && linear < 0xC0000) &&
            !as_range_ok(&v->as, linear, n, write && !dosvm_protect_covers(v, linear)) &&
            !(dosvm_pool_candidate(&v->memory.pool, linear) && dosvm_pool_range(v, linear, 0) &&
              !as_lookup(&v->as, linear, 0))) return false;
        linear += n; bytes -= n;
        if (!(++pages & 15u) && copy_preemptible(v)) kpreempt_point();
    }
    return true;
}
/* f3-46: a pool or EMS-window page without a present translation, and
 * every pool page a kernel write stores into, resolves through the pool
 * object, one page at a time, immediately before that page's bytes move (no
 * yield in between). wait=false (virtual DMA in the clock work) never
 * materializes: a page that is not resident returns -EAGAIN with nothing
 * copied from it. */
static int64_t guest_frame(struct dosvm *v, uint32_t linear, bool write, bool wait)
{
    /* Returns the frame address, or -EAGAIN / -EFAULT (no address-taken
     * local on the callers' present-translation fast path). */
    uint32_t phys = 0;
    int e = dosvm_pool_candidate(&v->memory.pool, linear) ? dosvm_pool_frame(v, linear, write, wait, &phys) : -ENOENT;
    if (e == -ENOENT) { phys = as_lookup(&v->as, linear, 0); return phys ? (int64_t)phys : -EFAULT; }
    return e == -EAGAIN ? e : e ? -EFAULT : (int64_t)phys;
}
static int transfer(struct dosvm *v, uint32_t linear, void *buffer, unsigned bytes, bool write, bool wait)
{
    if (!dosvm_range(v, linear, bytes, write)) return -EFAULT;
    uint8_t *b = buffer;
    while (bytes) {
        unsigned n = PAGE_SIZE - (linear & (PAGE_SIZE - 1));
        if (n > bytes) n = bytes;
        uint32_t window;
        /* Range test inline: DMA and other low-memory copies skip the call
         * (IRQ budget of the per-VM audio clock). */
        if (linear >= 0xA0000 && linear < 0xB0000 && dosvm_vbe_window(v, linear, &window)) {
            /* war2vbe: a windowed VBE mode's A0000h-AFFFFh is 64 KiB of the
             * VBE buffer (4F05h bank). Bank and page boundaries coincide, so
             * this page-bounded span is one buffer page; a kernel store sets
             * no PTE D bit, so mark the page for the presenter. */
            int e = transfer(v, window, b, n, write, wait);
            if (e) return e;
            if (write) dosvm_vbe_mark(v, (window - v->vbe_buffer.base) / PAGE_SIZE, 1);
            b += n; linear += n; bytes -= n; continue;
        }
        /* The VBE buffer is a pool allocation. Conventional-memory DMA
         * never names it, even while a direct framebuffer is active. */
        if (linear >= VM_POOL_BASE && v->vbe_direct.pages) {
            int direct=dosvm_vbe_direct_transfer(v,linear,b,n,write);
            if (direct<0) return direct;
            if (direct) {
                b+=n; linear+=n; bytes-=n;
                if (bytes && copy_preemptible(v)) kpreempt_point();
                continue;
            }
        }
        if (linear >= 0xA0000 && linear < 0xC0000) {
            /* fx-22: only the adapter's owner continuation or the switch
             * service touches the physical aperture; its writes are dirty. */
            if (v->fullscreen && !v->vbe_mode && !v->fullscreen_model &&
                dosvm_fullscreen_aperture(v, linear, n, write)) {
                volatile uint8_t *aperture = P2V(linear);
                for (unsigned i=0;i<n;i++) {
                    if (write) aperture[i]=b[i]; else b[i]=aperture[i];
                    if (!((i + 1) & 255u) && copy_preemptible(v)) kpreempt_point();
                }
                b+=n; linear+=n; bytes-=n; continue;
            }
            if (write) { v->perf.trapped_bytes += n; dosvm_launch_video(v); }
            dosvm_vga_model(v); /* f3-07: harvest before model peeks/stores */
            /* Kernel reads peek (no latch load); guest cycles use the VGA bus. */
            for (unsigned i = 0; i < n; i++) {
                if (write) cvga_write_vram(&v->vga, linear + i, b[i]);
                else b[i] = cvga_peek_vram(&v->vga, linear + i);
                if (!((i + 1) & 255u) && copy_preemptible(v)) kpreempt_point();
            }
            b += n; linear += n; bytes -= n; continue;
        }
        /* A present translation names the current frame (no yield before
         * the copy). A pool write still goes through the object: the dirty
         * version must advance (a kernel store sets no PTE D bit) before a
         * clean copy could be reused. */
        uint32_t phys = as_lookup(&v->as, linear, 0);
        if (write ? dosvm_pool_candidate(&v->memory.pool, linear)
                  : !phys && dosvm_pool_candidate(&v->memory.pool, linear)) {
            int64_t r = guest_frame(v, linear, write, wait);
            if (r < 0) return (int)r;
            phys = (uint32_t)r;
            /* Pool resolution can yield to the display worker. Recheck
             * before borrowing RAM; entry may now have mapped the LFB.
             * The resident path above cannot yield, so its first check
             * remains authoritative (notably for clock-task DMA reads). */
            int direct=v->vbe_direct.pages ? dosvm_vbe_direct_transfer(v,linear,b,n,write) : 0;
            if (direct<0) return direct;
            if (direct) {
                b+=n; linear+=n; bytes-=n;
                if (bytes && copy_preemptible(v)) kpreempt_point();
                continue;
            }
        }
        if (!phys) return -EFAULT;
        if (write) memcpy(P2V(phys), b, n);
        else memcpy(b, P2V(phys), n);
        b += n; linear += n; bytes -= n;
        if ((bytes || n == PAGE_SIZE) && copy_preemptible(v)) kpreempt_point();
    }
    return 0;
}
int dosvm_read(struct dosvm *v, uint32_t linear, void *b, unsigned n) { return transfer(v, linear, b, n, false, true); }
int dosvm_write(struct dosvm *v, uint32_t linear, const void *b, unsigned n) { return transfer(v, linear, (void *)b, n, true, true); }
int dosvm_read_resident(struct dosvm *v, uint32_t linear, void *b, unsigned n)
{ return transfer(v, linear, b, n, false, false); }
int dosvm_write_resident(struct dosvm *v, uint32_t linear, const void *b, unsigned n)
{ return transfer(v, linear, (void *)b, n, true, false); }
static int monitor_copy(void *arg, uint32_t linear, void *b, unsigned n, bool write)
{ return transfer(arg, linear, b, n, write, true); }
static void *monitor_memory(void *arg, uint32_t linear, unsigned n, bool write)
{
    struct dosvm *v = arg;
    /* The monitor only dereferences one-byte fetches itself. Larger ranges
     * use monitor_copy; this pointer is solely its validation token. The
     * fetch precedes the instruction's effects: a pool alias may resolve. */
    if (!dosvm_range(v, linear, n, write)) return 0;
    if (v->vbe_direct.pages && linear-v->vbe_direct.base<v->vbe_direct.pages*PAGE_SIZE) {
        /* Never lend an MMIO pointer across a possible ownership change.
         * Only byte fetches dereference this token; actual data transfers
         * use monitor_copy's per-page, IRQ-excluded provider access. */
        return dosvm_vbe_direct_transfer(v,linear,&v->vbe_direct.fetch,1,false)==1 ? &v->vbe_direct.fetch : 0;
    }
    if (linear >= 0xA0000 && linear < 0xC0000) return P2V(as_lookup(&v->as, linear, 0));
    int64_t phys = guest_frame(v, linear, write, true);
    return phys < 0 ? 0 : P2V((uint32_t)phys);
}
static uint8_t absent_in(void *arg, uint16_t port) { (void)arg; (void)port; return 0xFF; }
static void absent_out(void *arg, uint16_t port, uint8_t value) { (void)arg; (void)port; (void)value; }

int dosvm_set_a20(struct dosvm *v, bool enabled)
{
    if (!v->as.pd_phys) return -EFAULT;
    for (unsigned i = 0; i < 16; i++) {
        /* fx-bc-dos3: the wrapped alias of a Protected page keeps its state. */
        int e = as_map(&v->as, 0x100000 + i * PAGE_SIZE,
                       v->frames[enabled ? 256 + i : i], enabled ? PTE_U | PTE_W : dosvm_protect_alias_flags(v, i));
        if (e) return e; /* table already exists: no allocation here */
    }
    v->a20 = enabled;
    if (v->unified) v->unified->a20_off = !enabled; /* fx-kfix-r7: Protected sees the wrap */
    return 0;
}

/* fx-claude-exitcost: the worker-to-VM map in one cache line. The slots
 * are 800 KiB apart, so the former scan touched four pages (four data TLB
 * entries of the P-III's 64) three to five times per exit (dosvm_vme_enter,
 * dosvm_trap_fast, dosvm_client, dosvm_perf_enter, dosvm_trap). */
static struct { const struct task *task; struct dosvm *vm; } owner_cache[DOSVM_LIMIT];
static void owner_publish(struct dosvm *v, struct task *t)
{
    v->task = t;
    owner_cache[v - slots].task = t; owner_cache[v - slots].vm = t ? v : 0;
}
static struct dosvm *owner(const struct task *t)
{
    if (!t) return 0;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++)
        if (owner_cache[i].task == t) return owner_cache[i].vm;
    return 0;
}
/* Policy and source notes: validation/2026-10-14-f3-17-host.md. An idle
 * indication removes the focus reservation, including its event handling
 * tail, but expires promptly if the guest starts doing useful work again. */
static bool idle_recent(const struct dosvm *v)
{
    return v->idle.sleeping || (v->idle.seen && g_ticks - v->idle.last_tick < DOSVM_IDLE_WINDOW);
}
/* f3-04 scheduler hook: the incoming worker's LDT and watchpoints, or none. */
void dosvm_task_switch(const struct task *t)
{
    dosvm_fullscreen_switch(t);
    struct dosvm *v = owner(t);
    arch_vme_install(v && v->vme_live ? v->int_redirection : 0, v && v->vme_live);
    if (v && v->pvi_live) arch_pvi_install(true);
    perf_switch_by(v, t);
    /* fx-kfix-r7: Protected's return breakpoint (v->wp.bp_dr7) also lives
     * in a VM without a DPMI client; both sets load with the worker. */
    uint32_t dr7 = v ? v->dpmi.dr7 | v->wp.bp_dr7 : 0;
    uint32_t address[4] = {0};
    if (dr7) for (unsigned i = 0; i < DPMI_WATCH; i++) address[i] = v->dpmi.watch[i].addr;
    if (v && v->dpmi.active) {
        /* Native #DB signal handling need not inspect DR6. Its sticky BS
         * must not become this VM's next breakpoint cause (SDM 18.2.3).
         * A VM trap captures its DR6 before STI/scheduling, so clearing at
         * the incoming context boundary cannot discard that trap's cause. */
        arch_debug_take();
        arch_ldt_load(v->dpmi.ldt, DPMI_LDT_ENTRIES);
        arch_debug_load(address, dr7);
    } else {
        /* f5-19b P1: a thread of a Win16 host gets the host LDT; everything
         * else a null LDTR (execution-abi.md, Win16 amendment). */
        unsigned entries = 0;
        const void *ldt = w32_win16_ldt ? w32_win16_ldt(t, &entries) : 0;
        if (ldt && arch_ldt_load_plain) arch_ldt_load_plain(ldt, entries);   /* selector 40h stays null */
        else arch_ldt_load(ldt, entries);
        if (dr7) arch_debug_take();
        arch_debug_load(address, dr7);
    }
}
uint32_t dosvm_task_quantum(const struct task *t, uint32_t normal)
{
    struct dosvm *v = owner(t);
    if (!v || !v->owner_pid || !v->window_input) return normal;
    if (idle_recent(v)) return normal < 1u ? normal : 1u;
    /* Native VGA removes most I/O/page-fault exits. Keep a busy audio guest's
     * dispatch bounded while the P_DEVICE refill worker and IRQ delivery
     * share the CPU; the physical timer still owns virtual DMA progress. */
    if (v->fullscreen && (v->audio.sb.x.active || v->audio.q.event_count))
        return normal < 2u ? normal : 2u;
    bool focused = input_focus.id == v->info.key.id && input_focus.generation == v->info.key.generation;
    if (focused) return normal < 8u ? normal : 8u;
    return normal < 4u ? normal : 4u;
}
/* fx-doswin3: the VM's own presenter has been woken for a frame and has not
 * yet run (present_ready, wait_present). Bounded: a presenter that does not
 * run within DOSVM_PRESENT_DISPATCH_MS no longer counts. Only a windowed VM
 * has a waiting presenter. Not while a guest hardware-interrupt handler is
 * visibly in progress: an open DPMI hardware-interrupt record, or an
 * in-service bit on the virtual PIC (a real-mode handler before its EOI).
 * A handler that sends its EOI early and re-enables interrupts (DMX's
 * timer service) would be re-entered by the IRQ0 edges of a longer absence
 * (f3-12: DMX returns without EOI once its private IRQ stacks are
 * exhausted); a V86 handler after its own EOI is not visible here. Nor
 * while any virtual IRQ is requested and unmasked (dosvm_pic_pending):
 * dosvm_task_irq makes only the timer and SB IRQs urgent, so a pending
 * keyboard or UART request would otherwise wait behind the presenter. */
static bool present_pending(const struct dosvm *v)
{
    return v->present_dispatch && v->present_waiter && !v->fullscreen &&
           g_ticks - v->present_dispatch_tick < DOSVM_PRESENT_DISPATCH_MS;
}
/* fx-war2cur: the INT33 event handler is the guest's mouse interrupt work
 * (Windows 98's VMOUSE calls it from the mouse IRQ). A report the VM has
 * made pending, or a handler still running, keeps the presenter waiting as
 * an in-service IRQ handler does, so pointer motion reaches the game at the
 * report rate rather than behind a frame copy. */
static bool present_guards(const struct dosvm *v)
{
    return !dosvm_in_irq(v) && !v->monitor.pic[0].isr && !v->monitor.pic[1].isr &&
           dosvm_pic_pending(&v->monitor) < 0 && !v->mouse.active &&
           !(v->mouse.pending_mask & v->mouse.mask);
}
const struct task *dosvm_task_focus(void)
{
    struct dosvm *v = dosvm_lookup(input_focus);
    return v && v->owner_pid && v->window_input && v->info.state < DOSVM_STOPPING &&
           v->info.state != DOSVM_BLOCKED && !v->window_marking && !v->fullscreen_suspended && !idle_recent(v) ?
           v->task : 0;
}
const struct task *dosvm_task_foreground(void)
{
    struct dosvm *v = dosvm_lookup(input_focus);
    return v && (v->fullscreen || v->exclusive_foreground) && !v->fullscreen_hold &&
           !v->fullscreen_parked && dosvm_task_focus() == v->task ? v->task : 0;
}
/* IF is physically clear in rq_pop. Consume the host dispatch token only
 * when the VM is runnable; virtual eligibility is still checked on entry.
 * Background VMs have the same hardware-IRQ right as the focused one. */
const struct task *dosvm_task_audio_irq(void)
{
    if (!slots) return 0;
    struct dosvm *due = 0;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct dosvm *v = &slots[i];
        const struct dosvm_sb16 *s = &v->audio.sb;
        if (!v->started || !dosvm_valid(v->info.key) || !v->task || v->task->state != T_READY ||
            v->fullscreen_hold || v->fullscreen_parked || v->fullscreen_suspended ||
            v->window_marking || !s->irq_entry_pending || !v->sb_irq_dispatch_pending) continue;
        unsigned line = 1u << (s->irq & 7u);
        const struct v86_pic *pic = &v->monitor.pic[s->irq >> 3];
        if ((pic->imr & line) || (s->irq >= 8 && (v->monitor.pic[0].imr & 4u)) ||
            (!(pic->irr & line) && !(v->irq.owed & (1u << s->irq)))) continue;
        if (!due || s->irq_tick < due->audio.sb.irq_tick ||
            (s->irq_tick == due->audio.sb.irq_tick && s->irq_tsc < due->audio.sb.irq_tsc)) due = v;
    }
    if (!due) return 0;
    due->sb_irq_dispatch_pending = false;
    return due->task;
}
/* fx-doswin3 round 3: the presenter the scheduler may run ahead of the
 * focused VM's preference (task.c rq_pop), for at most PRESENT_SLICE ticks;
 * the VM stays the focus, so every other task picked while it is ready
 * keeps its 2-tick cap, and a pending virtual timer/SB IRQ still wins
 * (dosvm_task_irq is asked first). */
const struct task *dosvm_task_present(void)
{
    struct dosvm *v = dosvm_lookup(input_focus);
    if (!v) return 0;
    /* fx-war2cur: a full screen's copy transport is its presenter. The
     * guest guards are evaluated only for an actual candidate. */
    const struct task *t = present_pending(v) ? v->present_waiter :
                           v->fullscreen ? dosvm_fullscreen_presenter(v) : 0;
    return t && present_guards(v) ? t : 0;
}
const struct task *dosvm_task_irq(void)
{
    struct dosvm *v = dosvm_lookup(input_focus);
    if (!v || !v->owner_pid || !v->window_input || v->info.state >= DOSVM_STOPPING ||
        v->info.state == DOSVM_BLOCKED)
        return 0;
    /* Dispatch also helps the guest finish CLI/STI-shadow/IRQ-handler work.
     * This is only a scheduling hint: virtual IF and acknowledgement rules
     * still belong entirely to the monitor's existing delivery path. */
    int irq = dosvm_pic_pending(&v->monitor);
    return irq == 0 || irq == v->audio.sb.irq ? v->task : 0;
}
bool dosvm_client(const struct task *t)
{
    struct dosvm *v = owner(t);
    return v && v->continuation && v->dpmi.active;
}
bool dosvm_dpmi_info(struct dosvm_key key, struct dpmi_info *out)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!out || !v || !v->info.key.generation || v->info.state == DOSVM_DEAD) return false;
    dpmi_info_fill(v, out);
    return true;
}
uint32_t dosvm_task_cr3(const struct task *t, uint32_t normal)
{
    struct dosvm *v = owner(t);
    /* Startup diagnostics can yield before the first v86_enter sets the
     * continuation. The worker owns this directory until it is reaped,
     * before as_destroy; only ESP0 depends on a live entry continuation. */
    return v ? v->as.pd_phys : normal;
}
uint32_t dosvm_task_esp0(const struct task *t, uint32_t normal)
{
    struct dosvm *v = owner(t);
    return v && v->continuation ? v->continuation : normal;
}
/* f3-61: Windows 9x closes an MS-DOS Prompt whose COMMAND.COM waits at its
 * prompt without the "still active" warning (the close-aware shell, RBIL
 * INT 2Fh/168Fh); only a running program is terminated with possible data
 * loss. Here: DOS ready, no DPMI client, no V86 EXEC frame outstanding and
 * the worker blocked in (or just back from) its input wait. A device HLT,
 * a cooperative yield or the keyboard-peek count between batch lines does
 * not finish the batch (idle.input_wait, idle_wait_since).
 * fx-batchpause: nor does a key wait of the shell inside a batch (PAUSE, a
 * (Y/N) question) or of one of its own commands. A shell that announces its
 * state (shell.aware, dosvm_shell_state) is idle only while the prompt it
 * announced is the wait in progress. */
static bool shell_level(const struct dosvm *v)
{
    return !v->exec_pending && !v->exec_overflow && !v->dpmi.active && !v->dpmi.clients;
}
static bool shell_prompt(const struct dosvm *v) { return !v->shell.aware || v->shell.prompt; }
bool dosvm_shell_idle(const struct dosvm *v)
{
    return v->info.state < DOSVM_STOPPING && v->info.dos_ready && shell_level(v) && v->idle.input_wait &&
        shell_prompt(v) && (v->idle.sleeping || (v->idle.seen && g_ticks - v->idle.last_tick < 250));
}
/* fx-batchpause: the session shell tells the monitor what it is doing (INT
 * 2Fh AX=C149h BX=4853h CX=2 from interrupt_dispatch; the CiukiDOS FreeCOM
 * fork, third_party/freedos/unified/ciuki/patches/0003-freecom-shell-state.patch).
 * CiukiOS keeps one interactive shell per DOS session and types the launched
 * command at its prompt, so "the launched command has ended" is "that shell
 * waits at its own prompt again". DOS cannot say that: the prompt, PAUSE and
 * every (Y/N) question of a batch are the same character input call with the
 * same INT 28h. Windows 98 has no such question: the window belongs to the
 * command it was opened for and closes when that command is complete ("after
 * the batch file has finished", Resource Kit chapter 25, Close on exit;
 * "closes automatically when the command is complete", chapter 18), so a
 * PAUSE keeps the window open until its key.
 * Only the session shell is heard: a COMMAND.COM running as somebody's child
 * (an EXEC record or a DPMI client outstanding) describes itself, not the
 * session, and its parent's EXEC record already says "program running". */
void dosvm_shell_state(struct dosvm *v, unsigned state, unsigned batch)
{
    if (!shell_level(v) || state > DOSVM_SHELL_BATCH) return;
    if (!v->shell.aware)
        klog("[dosvm] shell vm=%u generation=%u aware=1 state=%u batch=%u", v->info.key.id, v->info.key.generation,
             state, batch);
    v->shell.aware = true; v->shell.announces++;
    v->shell.batch = (uint8_t)batch;
    v->shell.prompt = state == DOSVM_SHELL_PROMPT;
    bool launched = v->launch_armed && v->launch_enter_consumed;
    /* The armed command line turned out to be a batch file. */
    if (state == DOSVM_SHELL_BATCH && batch && launched && !v->launch_exec) v->shell.launch_batch = true;
    if (state != DOSVM_SHELL_PROMPT || !launched || v->launch_exec) return;
    /* Back at the prompt after an armed command line that ran no program
     * (an EXEC that happened speaks for itself: its record's return, or its
     * error). A batch file, or a command of the shell that asked for a key
     * and was shown, has ended like a program that returned; no EXEC record
     * exists to say so, and no exit code. Anything else did not start: an
     * unknown name. A silent shell gets the same answer from the prompt's
     * INT 28h (launch_input_wait), where its prompt text has already made a
     * program that drew nothing "ready" (dosvm_launch_video); here the
     * prompt is not printed yet, so a program that ran is not judged. */
    if (v->shell.launch_batch || v->launch_ready) {
        if (!v->launch_returned) {
            v->launch_returned = true; v->launch_returned_tick = g_ticks; v->launch_exit_valid = false;
            dosvm_present_notify(v);
        }
    } else v->launch_failed = true;
}
/* The armed command line was consumed and something now waits for a key
 * with no first frame yet (INT 28h or a blocking BIOS read). A shell that
 * says nothing: that is its prompt again, the command did not start. An
 * announcing shell decides that at its prompt (dosvm_shell_state); every
 * other wait is the launched command asking for a key (PAUSE before the
 * batch's first program, a (Y/N) question, a program that reads before it
 * draws), and the DOS Box must show the screen that asks. */
static void launch_input_wait(struct dosvm *v)
{
    if (!v->launch_enter_consumed || v->launch_ready) return;
    /* An EXEC child waiting before its first draw is already running.
     * Only a wait at the silent shell itself can mean unknown command. */
    if (!v->shell.aware && shell_level(v)) { v->launch_failed = true; return; }
    if (shell_level(v) && v->shell.prompt) return;
    if (!v->launch_armed || v->launch_failed) return;
    v->launch_ready = true;
    klog("[dosvm] launch vm=%u generation=%u shown=input-wait exec=%u batch=%u", v->info.key.id,
         v->info.key.generation, v->launch_exec, v->shell.batch);
    dosvm_present_notify(v);
}
/* The two STATUS facts /Programs/dosbox ends a command on (close on exit,
 * pipes, waited programs): the armed EXEC returned to its shell with no
 * program above it, and that shell is blocked for input with empty guest
 * key queues. One definition for STATUS and for the host replay. */
bool dosvm_program_returned(const struct dosvm *v)
{
    return v->launch_returned && !v->exec_pending && !v->exec_overflow;
}
bool dosvm_shell_ready(const struct dosvm *v)
{
    return dosvm_shell_idle(v) && v->idle.sleeping && !v->key_count && !v->kbd.count;
}
int dosvm_stop(struct dosvm_key key, enum dosvm_reason reason)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!v) return -EINVAL;
    if (v->info.state >= DOSVM_STOPPING) return 0;
    /* fx-sessionr3 A: a stop while CREATING also cancels the boot that the
     * creating call may still be running (dosvm_boot commit check). */
    if (v->info.state == DOSVM_CREATING) v->boot_cancelled = true;
    v->info.reason = reason;
    dosvm_input_audit_end(v); /* fx-stuckfire: held keys/buttons before any release */
    v->info.state = DOSVM_STOPPING;
    if (dosvm_lpt_stop) dosvm_lpt_stop(v);
    dosvm_present_notify(v);
    dosvm_fullscreen_stopping(v);
    dosvm_vga_sync(v, true);
    v->mouse.mask = v->mouse.pending_mask = 0;
    v->mouse.active = false;
    if (input_focus.id == key.id && input_focus.generation == key.generation) input_focus = (struct dosvm_key){0};
    /* No new callback/port/input work can now validate this key. */
    kwait_wake_all(&v->wake);
    kwait_wake_all(&v->clipboard.wait);
    if (v->task && !v->started) task_kill(v->task, reason);
    return 0;
}

static bool wake_condition(void *arg)
{
    struct dosvm *v = arg;
    return v->info.state == DOSVM_STOPPING ||
           (v86_vif(&v->monitor) && !v->monitor.shadow && !v->dpmi.shadow &&
            (v86_irq_pending(&v->monitor) >= 0 || (!v->mouse.active && v->mouse.pending_mask)));
}
void dosvm_idle_wake(struct dosvm *v)
{
    uint32_t flags = irq_save();
    v->idle.events++;
    kwait_wake_all(&v->wake);
    irq_restore(flags);
}
struct idle_wait {
    struct dosvm *v;
    uint32_t events;
    bool halt;
};
static bool idle_event(void *arg)
{
    struct idle_wait *w = arg;
    struct dosvm *v = w->v;
    return v->info.state >= DOSVM_STOPPING || v->idle.events != w->events ||
           (w->halt ? wake_condition(v) :
            (v86_irq_pending(&v->monitor) >= 0 || (!v->mouse.active && v->mouse.pending_mask) ||
             v->key_count || dosvm_kbd_irq_ready(v)));
}
static uint64_t idle_deadline(const struct dosvm *v)
{
    const struct dosvm_pit_channel *c = &v->pit.channel[0];
    uint32_t clocks = 65536;
    if (c->running && c->gate) {
        if (c->reload && c->phase < c->reload) clocks = c->reload - c->phase;
        if (c->pending && c->pending < clocks) clocks = c->pending;
        if (c->load) clocks = c->pending + 1; /* count transfer consumes a CLK */
    }
    uint32_t ms = ((uint64_t)clocks * 1000u + DOSVM_PIT_HZ - 1) / DOSVM_PIT_HZ;
    if (!ms) ms = 1;
    if (ms > 55) ms = 55;
    uint64_t until = g_ticks + ms;
    if (!v->info.dos_ready && v->boot_deadline - g_ticks < ms) until = v->boot_deadline;
    return until;
}
static void idle_wait_since(struct dosvm *v, enum dosvm_idle_reason reason, const uint32_t *events, bool peeks);
/* img41: an ordinary idle wait samples the event count after the input poll,
 * as before fx-kfix-r7 (sampling first let every poll-delivered event end the
 * wait at once). DOSVM_IDLE_16 here is a blocking BIOS keyboard read. */
static void idle_wait(struct dosvm *v, enum dosvm_idle_reason reason) { idle_wait_since(v, reason, 0, false); }
/* The count of empty INT 16h 01h/11h peeks reached its threshold
 * (idle_poll_return): the same statistics row, but not an input wait. */
static void idle_wait_peeks(struct dosvm *v) { idle_wait_since(v, DOSVM_IDLE_16, 0, true); }
/* fx-kfix-r7 (review P2-4): a VMM service the guest polls in a loop (the
 * NetBIOS wait-NCB poll stub, STI / INT FEh / JNZ) blocks like HLT until its
 * completion (dosvm_idle_wake after `events` was sampled), a virtual IRQ or
 * the next PIT deadline, instead of spinning through INT FEh on its share
 * of the CPU. Outside an interruptible point it only yields, as before. */
uint32_t dosvm_idle_events(const struct dosvm *v) { return __atomic_load_n(&v->idle.events, __ATOMIC_ACQUIRE); }
static bool idle_safe(const struct dosvm *v);
void dosvm_idle_block(struct dosvm *v, uint32_t events)
{
    if (idle_safe(v) && v->info.state < DOSVM_STOPPING) idle_wait_since(v, DOSVM_IDLE_HLT, &events, false);
    else if (read_eflags() & 0x200) kpreempt_point();
}
static void idle_wait_since(struct dosvm *v, enum dosvm_idle_reason reason, const uint32_t *events, bool peeks)
{
    /* fx-pmwvesa: the caller waits for keyboard input when DOS says so with
     * INT 28h, which its character input functions 01h-0Ch issue while they
     * wait (RBIL INT 28h; FreeDOS kernel/chario.c read_char_sft_dev,
     * Do_DosIdle_loop), or when it blocks in the BIOS keyboard read
     * (dosvm_wait). HLT, INT 2Fh/1680h and the count of empty INT 16h
     * 01h/11h peeks are scheduling hints and say nothing about input: with
     * BREAK ON, the FreeDOS default (kernel.asm _break_ena), the kernel
     * peeks the console at the entry of every INT 21h call (inthndlr.c,
     * break.c check_handle_break), so the DOS calls FreeCOM makes between
     * two lines of a batch reach the count and sleep here. Run acc-t23
     * a6d9e315: that sleep after GWPROOF.EXE was reported as SHELL_READY and
     * the "close on exit" DOS Box closed before PMWPROOF.EXE started. */
    bool input = reason == DOSVM_IDLE_28 || (reason == DOSVM_IDLE_16 && !peeks);
    /* fx-b2acc: something waits for the keyboard before the guest's DOS
     * reported ready (a question its boot asks): the keys typed so far are
     * its answer. After DOSREADY the type-ahead is open already. */
    if (input) dosvm_kbd_ahead_open(v);
    /* fx-duke3daudio: an observed EXEC return may still be an extender's
     * termination handler or an intermediate batch/launcher return. Only
     * the final shell input boundary retires the devices. HLT/1680h and the
     * peek count are also reached by running applications and batches and
     * cannot establish completion. fx-batchpause: nor can a PAUSE between
     * two programs of a batch; an announcing shell retires them at its
     * prompt (shell_prompt). */
    if (v->audio.reset_pending && input && shell_prompt(v) &&
        v->info.dos_ready && !v->exec_pending && !v->exec_overflow &&
        !v->dpmi.active && !v->dpmi.clients &&
        (!v->audio.reset_psp || (dosvm_file_current_psp &&
         dosvm_file_current_psp(v) == v->audio.reset_psp)))
        dosvm_audio_reset(v);
    if (dosvm_print_service && (read_eflags()&0x200)) dosvm_print_service(v);
    /* COMMAND now announces an empty prompt with INT 28h rather than a
     * BIOS read. Preserve the launch gate's detection of returning to input
     * without ever producing the requested program's first frame. */
    if (reason == DOSVM_IDLE_28) launch_input_wait(v);
    dosvm_input_poll(v);
    uint32_t flags = irq_save();
    struct idle_wait w = {v, events ? *events : v->idle.events, reason == DOSVM_IDLE_HLT};
    /* A hint leaves the announced state as it is: the prompt's own peeks
     * and a TSR's HLT inside INT 28h do not end the shell's input wait. It
     * ends at the next DOS call or EXEC boundary (interrupt_dispatch and
     * the EXEC record's retirement). */
    if (input) v->idle.input_wait = true;
    uint64_t until = idle_deadline(v);
    bool block = !idle_event(&w);
    bool clock_wait = block && !v->pit.halted;
    if (block) {
        /* fx-acc19: a monitor input/idle wait is the BIOS's IRQ wait
         * (SeaBIOS dequeue_key/yield_toirq), not a runnable VM losing its
         * CPU slice. Keep devices running as for HLT so pending device
         * interrupts can wake the BIOS input wait.
         * Preserve an architectural HLT's existing interval. */
        if (clock_wait) dosvm_pit_halt(v, true);
        until = idle_deadline(v);
        v->idle.seen = v->idle.sleeping = true;
        v->idle.last_tick = g_ticks;
        v->idle.blocks++; v->idle.reasons |= 1u << reason; v->idle.count[reason]++;
        v->info.state = DOSVM_BLOCKED;
    }
    irq_restore(flags);
    if (!block) return;
    /* kwait atomically rechecks both pending state and the event sequence
     * while registering: no input/IRQ is lost between this test and sleep.
     * f3-46: a blocked guest is a published continuation; its pages are
     * pageable while it sleeps (memory accessed later resolves again). */
    uint32_t hold = v->memory.pool.hold;
    v->memory.pool.hold = 0;
    kwait_wait_until(&v->wake, idle_event, &w, until);
    v->memory.pool.hold = hold;
    flags = irq_save();
    if (clock_wait) dosvm_pit_halt(v, false);
    v->idle.sleeping = false;
    v->idle.last_tick = g_ticks;
    if (v->info.state == DOSVM_BLOCKED)
        v->info.state = v->info.dos_ready ? DOSVM_RUNNABLE : DOSVM_BOOTING;
    irq_restore(flags);
    dosvm_clipboard_checkpoint(v);
}
static bool idle_safe(const struct dosvm *v)
{
    return v86_vif(&v->monitor) && !v->monitor.shadow && !v->dpmi.shadow &&
           !dosvm_in_irq(v) && !v->monitor.pic[0].isr && !v->monitor.pic[1].isr;
}
static void idle_track_poll(struct dosvm *v, const struct v86_frame *f, bool pm)
{
    unsigned fn = (uint8_t)(f->tf.eax >> 8);
    if ((fn != 1 && fn != 0x11) || v->idle.depth == ARRAY_SIZE(v->idle.poll)) return;
    unsigned i = v->idle.depth++;
    v->idle.poll[i].cs = f->tf.cs; v->idle.poll[i].ip = f->tf.eip;
    v->idle.poll[i].ss = f->tf.user_ss;
    v->idle.poll[i].sp = pm ? f->tf.user_esp : (uint16_t)f->tf.user_esp;
    v->idle.poll[i].pm = pm;
    /* fx-t26: VME may execute a 16-bit IRET without an exit. The poll's
     * returned ZF must pass idle_poll_return before the caller runs on:
     * otherwise this record survives forever and refuses every lean/fast
     * game exit as "idle". A PM reflection returns via its host trampoline;
     * only the real-mode caller needs the existing VME return observer. */
    if (!pm) dosvm_observe_arm(v, f, false);
}
/* Consume the result before dispatch can replace its frame. True requests
 * an idle wait after pending IRQs/upcalls have had their boundary. */
static bool idle_poll_return(struct dosvm *v, const struct v86_frame *f)
{
    for (unsigned n = v->idle.depth; n; n--) {
        unsigned i = n - 1;
        if (v->frame_pm != v->idle.poll[i].pm || f->tf.cs != v->idle.poll[i].cs || f->tf.eip != v->idle.poll[i].ip ||
            f->tf.user_ss != v->idle.poll[i].ss ||
            (v->frame_pm ? f->tf.user_esp : (uint16_t)f->tf.user_esp) != v->idle.poll[i].sp) continue;
        v->idle.depth = i;
        if (!(f->tf.eflags & V86_ZF)) { v->idle.polls = 0; return false; }
        if (!idle_safe(v)) return false;
        /* A windowed command interpreter may take more than a host tick
         * between peeks under desktop load. Count its consecutive empty
         * returns across that interval; games retain the per-tick heuristic
         * and all configured sensitivity thresholds remain unchanged. */
        bool prompt = v->info.dos_ready && v->window_input && !v->fullscreen && !v->dpmi.active &&
                      !v->vbe_mode && !(v->vga.gc[6] & 1) &&
                      !v->exec_pending && !v->exec_overflow;
        if (g_ticks - v->idle.poll_tick > (prompt ? 55u : 0u)) v->idle.polls = 0;
        v->idle.poll_tick = g_ticks;
        unsigned threshold=v->window_idle ? 1u+(101u-v->window_idle)*15u/100u : DOSVM_IDLE_POLLS;
        if (++v->idle.polls >= threshold) {
            v->idle.polls = 0;
            return true;
        }
        return false;
    }
    return false;
}
#pragma weak input_read_domain /* sec-k07 */
void dosvm_input_poll(struct dosvm *v)
{
    if (v->owner_pid || v->window_input || !dosvm_valid(v->info.key) || input_focus.id != v->info.key.id ||
        !gen_matches(input_focus.generation, v->info.key.generation)) return;
    struct input_event event;
    unsigned budget = 32;
    /* sec-k07: an owner-less VM never reads the trusted logon domain. */
    while (budget-- && v->key_count < ARRAY_SIZE(v->keyboard) &&
           (input_read_domain ? input_read_domain(&event, false) : input_read(&event))) {
        if (event.tick - v->input_since >= (1ull << 63)) continue;
        if (event.type == INPUT_TEXT && event.code && event.code < 128)
            dosvm_keyboard(v->info.key, event.code);
    }
}
int dosvm_wait(struct dosvm *v, bool keyboard, uint64_t deadline)
{
    if (keyboard) launch_input_wait(v);
    if (keyboard) {
        if (dosvm_keyboard_refresh(v)) return -EFAULT;
        idle_wait(v, DOSVM_IDLE_16);
        dosvm_fullscreen_checkpoint(v);
        return v->info.state == DOSVM_STOPPING ? -V86_EIO : 0;
    }
    v->info.state = DOSVM_BLOCKED;
    while (v->info.state != DOSVM_STOPPING) {
        if (deadline_passed(deadline)) break;
        if (!v->info.dos_ready && deadline_passed(v->boot_deadline)) {
            dosvm_stop(v->info.key, DOSVM_TIMEOUT);
            break;
        }
        /* INT 15h timed wait; keyboard waits use the event queue above. */
        dosvm_fullscreen_checkpoint(v);
        uint32_t hold = v->memory.pool.hold;
        v->memory.pool.hold = 0;
        task_sleep_ms(1);
        v->memory.pool.hold = hold;
    }
    if (v->info.state == DOSVM_STOPPING) return -V86_EIO;
    v->info.state = v->info.dos_ready ? DOSVM_RUNNABLE : DOSVM_BOOTING;
    return 0;
}

/* Every trap of the worker's guest, V86 or (f3-04) a ring-3 DPMI client.
 * The hardware frame is copied into v->frame, the single working copy all
 * emulation, dispatch and mode switches use; it goes back to the stack when
 * the mode is unchanged, otherwise the worker re-enters with the new frame
 * (a PM trap_frame and a V86 frame differ in size on the same TSS stack). */
/* The physical IRQ handler runs before dosvm_trap. End guest time at its
 * entry so DMA/PIT/device work is not billed as native guest execution. */
void dosvm_perf_enter(void)
{
    struct dosvm *v = owner(g_current);
    if (v && v->continuation && v->perf.phase == 1) perf_exit_begin(v);
}

/* f3-46: IRQ arbitration and frame construction run with physical IF clear
 * (one bounded transaction, dpmi_deliver/v86_irq_deliver) and may push on
 * the guest's current stack: a nested DPMI handler's own stack (f3-23
 * flat-stack ISRs) or a V86 stack inside an EMS window. Resolve that page
 * first, while blocking is still allowed; no yield separates the two. */
static void stack_prefault(struct dosvm *v, const struct v86_frame *f)
{
    if (!v->memory.pool.pages) return;
    uint32_t top;
    if (v->frame_pm) {
        struct dpmi_seg seg;
        if (!dpmi_seg(v, (uint16_t)f->tf.user_ss, &seg)) return;
        top = seg.base + (seg.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp);
    } else top = ((f->tf.user_ss & 0xFFFFu) << 4) + (uint16_t)f->tf.user_esp;
    uint32_t low = top >= 64 ? top - 64 : 0;
    if (top > low) (void)dosvm_pool_prefault(v, low, top - low, false);
}
/* Commit at eligible monitor boundaries, including the final IF-clear
 * return after scheduling/reporting. Physical PIC programming is unchanged. */
int dosvm_deliver_irq(struct dosvm *v, struct v86_frame *f)
{
    if (v->monitor.state == V86_HALTED && !v->pit.halted) dosvm_pit_halt(v, true);
    /* fx-claude-exitcost: the UART, printer and network services are
     * periodic (they take the host tick), and lean exits never run them;
     * on the ordinary tail they ran at every exit (about 250 host
     * instructions, img25: 20,000 exits per second). Once per host tick. */
    if (v->uart_tick != g_ticks) { v->uart_tick = g_ticks; dosvm_uart_service(v,g_ticks); }
    /* The printer and network services need physical IF on: an IRQ-off
     * delivery leaves their tick unclaimed, so the next IF-on delivery of
     * the same tick runs them (Codex review P2). */
    if ((read_eflags() & 0x200) && v->service_tick != g_ticks) {
        v->service_tick = g_ticks;
        if (dosvm_print_service) dosvm_print_service(v);
        dosvm_network_service(v, g_ticks);
    }
    DOSVM_EXIT_PROBE(11); /* uart/print/network service */
    stack_prefault(v, f);
    DOSVM_EXIT_PROBE(12); /* stack prefault */
    /* fx-tfleak: a loaded saved image's TF is retired before a callback or
     * IRQ frame can save it (dpmi_dispatch.c dpmi_flags_boundary). */
    if (v->dpmi.active) dpmi_flags_boundary(v, f);
    uint64_t delivered = v->monitor.stats.reflected_irqs;
    DOSVM_EXIT_PROBE(13); /* DPMI flags boundary */
    uint32_t sb_delivered = v->monitor.stats.delivered[v->audio.sb.irq & 15];
    int e = 0;
    uint32_t flags = irq_save();
    dosvm_kbd_settle(v); /* fx-dosvm-beta1: the next 8042 byte after IRQ 1's handler */
    e = dosvm_network_dispatch(v, f);
    if (!e && dosvm_netbios_dispatch) e = dosvm_netbios_dispatch(v, f); /* fx-bc-nw3: NCB post routines */
    if (!e) e = dosvm_mouse_dispatch(v, f);
    if (!v->dpmi.active && !e) {
    DOSVM_EXIT_PROBE(14); /* kbd settle, network/mouse dispatch */
        dosvm_irq_release(v);
        e = dosvm_rm_irq_deliver(v, f);
    }
    irq_restore(flags);
    if (v->dpmi.active && !e) e = dpmi_deliver(v, f);
    if (v->monitor.stats.delivered[v->audio.sb.irq & 15] != sb_delivered)
        v->audio.sb.irq_entry_ready = v->audio.sb.irq_entry_pending;
    if (v->monitor.stats.reflected_irqs != delivered) {
        v->trace.injected_cs = (uint16_t)f->tf.cs;
        v->trace.injected_eip = f->tf.eip;
    }
    if (v->pit.halted && v->monitor.state != V86_HALTED) dosvm_pit_halt(v, false);
    DOSVM_EXIT_PROBE(15); /* PIC/DPMI delivery */
    return e;
}

/* fx-rte200: TP/BP7 CRT's 16-bit Delay calibration, including BP7's PM
 * CRT. Host #DE resolution only; never a general DIV fix or a code patch.
 * TPPATCH saturates DelayCnt on overflow. Research/signature and timing
 * limits: docs/validation/fx-rte200.md. */
bool dosvm_compat_rte200(struct dosvm *v, struct v86_frame *f)
{
    uint32_t ip = f->tf.eip, linear;
    uint8_t code[19];
    static const uint8_t setup[] = {0xB8, 0xE4, 0xFF, 0x99, 0xE8};
    static const uint8_t calibration[] = {0xF7, 0xD0, 0xF7, 0xD2, 0xB9, 0x37, 0x00, 0xF7, 0xF1, 0xA3};
    if (f->tf.vector || f->tf.err || ip < 14 || ip > 0xFFFB ||
        (uint16_t)f->tf.ecx != 55 || (uint16_t)f->tf.edx < 55) return false;
    if (f->tf.eflags & V86_VM) {
        if (f->tf.cs > 0xFFFF) return false;
        linear = (f->tf.cs << 4) + ip - 14;
    } else {
        struct dpmi_seg cs;
        /* Instruction fetch does not require the descriptor's data-read
         * permission (Intel SDM 3A 3.4.5.1). Keep segment bounds and page
         * ownership checks, including wrap of base + offset. */
        if (!v->dpmi.active || !dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || !cs.present ||
            !cs.code || cs.big || ip + 4 > cs.limit || cs.base > UINT32_MAX - (ip + 4)) return false;
        linear = cs.base + ip - 14;
        if (!dosvm_range(v, linear, sizeof(code), false)) return false;
    }
    if (dosvm_read(v, linear, code, sizeof(code)) ||
        memcmp(code, setup, sizeof(setup)) ||
        memcmp(code + 7, calibration, sizeof(calibration))) return false;
    /* Capture before retiring DIV, but publish only at the settled trap
     * tail, after any eligible IRQ and its complete guest handler. If the
     * mandatory record cannot be retained, preserve normal INT 0 instead
     * of blocking, overwriting an event or applying an unlogged clamp. */
    if (v->rte200_log.count == ARRAY_SIZE(v->rte200_log.event)) return false;
    unsigned slot = v->rte200_log.count++;
    v->rte200_log.event[slot].cs = (uint16_t)f->tf.cs;
    v->rte200_log.event[slot].ip = (uint16_t)ip;
    f->tf.eax = (f->tf.eax & 0xFFFF0000u) | 0xFFFFu;
    f->tf.eip = ip + 2;             /* retire DIV CX; the guest stores DelayCnt */
    return true;
}

static void dosvm_clock_inline(struct dosvm *v);
/* A DPMI client's V86 watchpoints in a #DB (Intel SDM Vol. 3B 18.2.3: only
 * its allocated, enabled slots count): recorded for 0B02h; an execute
 * watchpoint sets RF so the instruction runs on the restart. */
static void v86_client_watch(struct dosvm *v, struct v86_frame *f, uint32_t dr6)
{
    dr6 = dpmi_debug_status(v, dr6);
    if (!(dr6 & 15)) return;
    dpmi_watch_hits(v, dr6);
    for (unsigned i = 0; i < DPMI_WATCH; i++)
        if ((dr6 & (1u << i)) && v->dpmi.watch[i].type == 0) f->tf.eflags |= 1u << 16;
}
bool dosvm_trap(struct trap_frame *tf)
{
    struct dosvm *v = owner(g_current);
    if (!v || !v->continuation) return false;
    vme_import(v, (const struct v86_frame *)tf);
    crit_begin();
    DOSVM_EXIT_PROBE(0); /* entry */
    if (crit_label) crit_label("dosvm_entry");
    bool pm = !(tf->eflags & V86_VM);
    if (v->perf.phase != 2) perf_exit_begin(v);
    /* fx-dosvm-beta1: a PM software interrupt (#GP with an IDT selector, or
     * the INT 80h gate) is timed like a V86 sensitive instruction. */
    perf_io_begin(v, (tf->vector == 13 && (!tf->err || (pm && (tf->err & 3) == 2))) || (pm && tf->vector == 0x80));
    v->perf.trap_active = true; v->perf.trap_cycles = 0; v->perf.io_valid = false;
    v->perf.cause = tf->vector == 1 ? DOSVM_COST_DB : tf->vector == 0x20 ? DOSVM_COST_TIMER :
        tf->vector > 0x20 && tf->vector < 0x30 ? DOSVM_COST_HOST_IRQ : DOSVM_COST_OTHER;
    unsigned cause = tf->vector == 13 ? 0 : tf->vector == 14 ? 1 : tf->vector == 1 ? 2 : tf->vector == 0x20 ? 3 : 4;
    v->perf.exits[cause]++;
    if (pm) v->perf.exits[5]++;
    /* CR2/DR6 belong to this trap only while interrupts stay off. */
    uint32_t cr2 = tf->vector == 14 ? read_cr2() : 0;
    uint32_t dr6 = tf->vector == 1 ? arch_debug_take() : 0;
    if (tf->vector == 14 && cr2 >= 0xA0000 && cr2 < 0xC0000) v->perf.cause = DOSVM_COST_VGA_PF;
    unsigned size = pm ? sizeof(struct trap_frame) : sizeof(struct v86_frame);
    struct v86_frame *f = &v->frame;
    memcpy(f, tf, size);
    v->frame_pm = pm;
    v->video_dac_burst = false;
    crit_end();
    sti();
    dosvm_perf_mark(v, DOSVM_PH_DISPATCH);
    DOSVM_EXIT_PROBE(1); /* frame copied, IF on */
    int lean_error = 0, lean = 0;
    if (v->fast_retired) {
        /* dosvm_trap_fast retired the instruction already. */
        v->fast_retired = false;
        lean = 2;
        v->perf.cause = v->fast_cause;
        v->perf.io_port = v->fast_port;
        v->perf.io_valid = v->fast_cause != DOSVM_COST_PM_FLAGS && v->fast_cause != DOSVM_COST_PM_INT;
        v->perf.soft_valid = v->fast_cause == DOSVM_COST_PM_INT;
        if (v->fast_error) {
            int e = v->fast_error;
            v->fast_error = 0;
            lean_error = pm ? (e < 0 ? e : -EFAULT) : v86_abort(&v->monitor, f, e);
        }
    } else if (tf->vector == 13 && !tf->err) lean = lean_io(v, f, &lean_error);
    else if (pm && tf->vector == 13 && tf->err == (0x67u << 3 | 2)) {
        /* fx-wc2-ems: PM INT 67h, register-only EMS (lean_ems). */
        struct dpmi_seg seg;
        v->dpmi.shadow = false; /* as lean_io: a #GP that is not the shadowed address */
        if (dpmi_seg(v, (uint16_t)f->tf.cs, &seg) && seg.code && seg.present) lean = lean_ems(v, f, &seg, &lean_error);
    }
    DOSVM_EXIT_PROBE(2); /* lean decision */
    if (lean != 1) route_commit(v); /* ledger: the candidate ends on the ordinary tail */
    if (lean == 1) {
        route_reset(v);
        /* fx-27: the ordinary return sequence below, IF already clear. */
        if (!v->frame_pm) v86_prepare_return(&v->monitor, f);
        vme_return(v, f);
        v->perf.phase_route = DOSVM_ROUTE_LEAN;
        perf_exit_end(v);
        perf_guest_return(v, f);
        crit_begin();
        if (crit_label) crit_label("dosvm_return");
        memcpy(tf, f, size);
        return true;
    }
    /* f3-46: a not-present fault on a pool page or EMS-window alias is
     * resolved here, at the published continuation (the faulting
     * instruction restarts; nothing was emulated), before the transaction
     * hold: the wait for a frame may reclaim this VM's own cold pages. */
    int pool_fault = tf->vector == 14 && v->info.state != DOSVM_STOPPING ?
        dosvm_pool_fault(v, cr2, tf->err) : -ENOENT;
    dosvm_pool_hold(v, true);
    if (dosvm_file_deadline) dosvm_file_deadline(v);
    dpmi_irq_resync(v, f);
    dosvm_fullscreen_checkpoint(v);
    dosvm_fullscreen_progress(v,f->tf.cs,f->tf.eip);
    dosvm_pic_stall(v, f);
    dosvm_heartbeat(v, f);
    if (tf->vector == 1)
        dosvm_trace(v, pm ? DOSVM_TRACE_DB_PM : DOSVM_TRACE_DB_RM, f, dr6, dpmi_debug_status(v, dr6), 0);
    DOSVM_EXIT_PROBE(3); /* pre-dispatch checks */
    int e = pool_fault == -ENOENT ? 0 : pool_fault ? -EFAULT : 0;
    if (lean) e = lean_error;           /* retired above: only the tail runs */
    /* fx-bc-dos3: a write to a Protected page, before the DPMI client's
     * exception handlers and the V86 fault paths see it. */
    bool wp_fault = !lean && pool_fault == -ENOENT && tf->vector == 14 && v->info.state != DOSVM_STOPPING &&
        dosvm_protect_fault(v, f, cr2, tf->err, pm) != -ENOENT;
    if (!lean && !wp_fault && pool_fault == -ENOENT && v->info.state != DOSVM_STOPPING) {
        if (pm) {
            bool eligible = idle_safe(v);
            unsigned depth = v->dpmi.depth;
            bool soft = tf->vector == 0x80 || (tf->vector == 13 && (tf->err & 3) == 2);
            uint8_t vector = tf->vector == 0x80 ? 0x80 : (uint8_t)(tf->err >> 3);
            if (tf->vector == 0x80) v->perf.cause = DOSVM_COST_PM_INT;
            uint16_t ax = f->tf.eax;
            uint64_t begin = soft ? perf_monitor_stamp(v) : 0;
            /* fx-dosvm-beta1: the PIT keeps running while the host serves
             * or reflects the INT (a reflection may leave this stack). */
            if (soft) v->perf.soft_valid = true;
            e = dpmi_pm_trap(v, f, cr2, dr6);
            if (soft) {
                perf_vector_end(v, 2, vector, ax, begin);
                if (vector == 0x31 && v->perf.cause == DOSVM_COST_PM_INT)
                    v->perf.cause = DOSVM_COST_DPMI;
            }
            /* Default PM INTs reflect straight to the IVT, without passing
             * interrupt_service. Observe the committed reflection record;
             * keep the f3-15 decoder/dispatch and its frames unchanged. */
            if (e >= 0 && eligible && !v->frame_pm && v->dpmi.depth == depth + 1) {
                const struct dpmi_record *r = &v->dpmi.rec[depth];
                if (r->kind == DPMI_REC_REFLECT && !(r->flags & DPMI_RF_HWINT)) {
                    if (r->vector == 0x28 || (r->vector == 0x2F && (uint16_t)r->saved.tf.eax == 0x1680))
                        idle_wait(v, r->vector == 0x28 ? DOSVM_IDLE_28 : DOSVM_IDLE_2F);
                    if (r->vector == 0x16) idle_track_poll(v, &r->saved, true);
                }
            }
        }
        else if (tf->vector == 13) {
            bool was_vif = v86_vif(&v->monitor);
            uint64_t iret_count = v->monitor.stats.insn[V86_IRET];
            uint64_t popf_count = v->monitor.stats.insn[V86_POPF];
            uint64_t sti_count = v->monitor.stats.insn[V86_STI];
            v86_retire_shadow(&v->monitor, f);
            if (!dosvm_io_fast(v, f, 0, &e)) {
                uint64_t ints = v->monitor.stats.insn[V86_INT], irets = v->monitor.stats.insn[V86_IRET];
                uint16_t iret_ss = (uint16_t)f->tf.user_ss, iret_sp = (uint16_t)f->tf.user_esp;
                uint64_t flags_insn[4] = {0}, hlts = 0;
                {
                    for (unsigned i = 0; i < 4; i++) flags_insn[i] = v->monitor.stats.insn[V86_PUSHF + i];
                    hlts = v->monitor.stats.insn[V86_HLT];
                }
                v->perf.cause = DOSVM_COST_RM_FLAGS;
                e = v86_emulate(&v->monitor, f);
                if (e >= 0 && v->monitor.stats.insn[V86_IRET] != irets)
                    dosvm_rm_irq_return(v, iret_ss, iret_sp);
                if (v->monitor.stats.insn[V86_INT] != ints) v->perf.cause = DOSVM_COST_RM_INT;
                if (v->monitor.stats.insn[V86_IRET] != irets) v->perf.cause = DOSVM_COST_RM_IRET;
                {
                    for (unsigned i = 0; i < 4; i++) if (v->monitor.stats.insn[V86_PUSHF + i] != flags_insn[i])
                        v->perf.cause = DOSVM_COST_RM_PUSHF + i;
                    if (v->monitor.stats.insn[V86_HLT] != hlts) v->perf.cause = DOSVM_COST_RM_HLT;
                }
                /* fx-dosvm-beta1: like trapped I/O (fx-irq0poll), the time
                 * the monitor spends retiring INT n, IRET or a flags
                 * instruction is guest time for the PIT. A loop of INT 33h
                 * calls otherwise ran the 560 Hz timer at a seventh of its
                 * rate (Keen 4, b2c2b47c). HLT keeps its own idle rules. */
                if (v->perf.cause == DOSVM_COST_RM_INT || v->perf.cause == DOSVM_COST_RM_IRET ||
                    (v->perf.cause >= DOSVM_COST_RM_PUSHF && v->perf.cause <= DOSVM_COST_RM_STI))
                    v->perf.soft_valid = true;
            }
            if (!was_vif && v86_vif(&v->monitor)) {
                if (v->monitor.stats.insn[V86_IRET] != iret_count) v->perf.if_enable[DOSVM_IF_IRET]++;
                else if (v->monitor.stats.insn[V86_POPF] != popf_count) v->perf.if_enable[DOSVM_IF_POPF]++;
                else if (v->monitor.stats.insn[V86_STI] != sti_count) v->perf.if_enable[DOSVM_IF_STI]++;
            }
            if (v->monitor.stats.insn[V86_IRET]!=iret_count && dosvm_file_return &&
                !(v->dpmi.depth && f->tf.cs==0xf000 && f->tf.eip==DPMI_RM_RETURN))
                dosvm_file_return(v,f);
            if (!e && v->monitor.stats.insn[V86_IRET] != iret_count)
                e = dpmi_chain_return(v, f);
            if (!e && !v->frame_pm && (v->perf.cause == DOSVM_COST_VGA_IO ||
                (v->perf.cause == DOSVM_COST_PIT_PIC && v->perf.io_port >= 0x40 &&
                 v->perf.io_port <= 0x43))) e = dosvm_port_bursts(v, f);
        }
        else if (tf->vector == 1 && dosvm_protect_debug(v, f, &dr6)) {
            /* fx-kfix-r7 (review P2-1): the application reached the return
             * point of its DOS call; the pages closed. A single step that
             * came with this #DB keeps its own handling. fx-kfix2 (review
             * P2-2): so does a DPMI client's watchpoint that hit in the same
             * #DB (its B-bit, without Protected's, is recorded for 0B02h). */
            if (v->monitor.shadow || v->monitor.track_boundaries) {
                v86_client_watch(v, f, dr6);
                if (dr6 & (1u << 14)) {
                    e = v86_debug_step(&v->monitor, f);
                    dosvm_boundary(v, f, v->monitor.shadow ? "rm_ss" : "rm_step");
                }
            }
        }
        else if (tf->vector == 1 && (v->monitor.shadow || v->monitor.track_boundaries)) {
            v86_client_watch(v, f, dr6);
            e = v86_debug_step(&v->monitor, f);
            dosvm_boundary(v, f, v->monitor.shadow ? "rm_ss" : "rm_step");
        }
        else if (tf->vector == 14 && cr2 >= 0xA0000 && cr2 < 0xC0000) {
            if (!dosvm_vga_retry(v, cr2, (f->tf.cs << 4) + f->tf.eip, false)) {
                e = dosvm_vga_fault(v, f);
                if (!e) dosvm_vga_burst(v, f);   /* f3-06: the rest of a store run */
            }
        }
        else if (tf->vector == 7) fpu_handle_nm();
        else if (tf->vector == 0) {
            if (!dosvm_compat_rte200(v, f)) e = v86_reflect(&v->monitor, f, 0);
        }
        else if (tf->vector == 3 || tf->vector == 4) e = v86_reflect(&v->monitor, f, tf->vector);
        else if (tf->vector < 0x20 || tf->vector >= 0x30) e = -EFAULT;
    }
    if (!v->frame_pm) v86_retire_shadow(&v->monitor, f);
    dosvm_perf_mark(v, DOSVM_PH_TAIL);
    DOSVM_EXIT_PROBE(4); /* instruction emulated */
    /* Observe the completed DOS IRET before IRQ construction replaces this
     * return frame. No stepping or guest patching. */
    if (!v->frame_pm && v->launch_exec && f->tf.cs == v->launch_cs && f->tf.eip == v->launch_ip &&
        f->tf.user_ss == v->launch_ss && (uint16_t)f->tf.user_esp == v->launch_sp && (f->tf.eflags & V86_CF)) {
        v->launch_failed = true; v->launch_error = f->tf.eax & 0xFFFF;
    }
    if (!v->frame_pm && v->exec_pending) {
        const uint8_t top = v->exec_pending - 1;
        if (exec_frame_popped(v, f, top)) {
            v->exec_pending = top;
            /* fx-pmwvesa: an input wait the child announced (INT 28h, also
             * reflected from a DPMI client) is not its parent's. */
            v->idle.input_wait = false;
            observe_retire_seq(v, v->exec_frame[top].seq); /* the child's frames are gone with it */
            /* fx-descent2: the child's INT 21h/4Dh word is still in the
             * kernel's SDA at this IRET (fx-bc-dospipe). Termination type 1
             * (Ctrl-C) or 2 (critical-error Abort) at any depth marks the
             * chain (RBIL INT 21h/AH=4Dh; K2043 kernel.asm _term_type). */
            uint16_t term_word;
            if (!(f->tf.eflags & V86_CF) && dosvm_file_return_code && !dosvm_file_return_code(v, &term_word) &&
                ((term_word >> 8) == 1 || (term_word >> 8) == 2))
                v->audio.abnormal_term = (uint8_t)(term_word >> 8);
            /* Stack retirement is observation, not device destruction.
             * The shell confirms the end of the full chain at input. */
            if (!top) {
                uint8_t abnormal = v->audio.abnormal_term, in_irq = v->audio.abnormal_irq;
                v->audio.abnormal_term = v->audio.abnormal_irq = 0;
                if (!(f->tf.eflags & V86_CF) && !v->exec_overflow) {
                    v->audio.reset_pending = true;
                    v->audio.reset_psp = v->exec_frame[top].psp;
                    /* An abnormal end ran no shutdown code: the batch's next
                     * line must not inherit UART mode or a running transfer
                     * (fx-descent2). Round 3: so did a DPMI client that ended
                     * inside its own IRQ handler (dpmi_terminate's
                     * exit_in_irq, whatever its termination type). A
                     * remaining DPMI client keeps the deferred rule, as at
                     * the shell's input boundary. */
                    if ((abnormal || in_irq) && !v->dpmi.active && !v->dpmi.clients)
                        dosvm_audio_abnormal_reset(v, abnormal, in_irq);
                }
            }
            /* The armed command's own EXEC record (the same call site and
             * stack: a batch runs each line from one FreeCOM site), returned
             * without CF wherever the terminate address pointed. */
            if (v->launch_exec && !(f->tf.eflags & V86_CF) && v->exec_frame[top].cs == v->launch_cs &&
                v->exec_frame[top].ip == v->launch_ip && v->exec_frame[top].ss == v->launch_ss &&
                v->exec_frame[top].sp == v->launch_sp) {
                v->launch_returned = true; v->launch_returned_tick = g_ticks;
                /* fx-bc-dospipe: the child's INT 21h/4Ch (or 00h/31h, INT 20h,
                 * Ctrl+C) stored its word in the kernel's SDA+14h; the shell's
                 * INT 21h/4Dh has not read (and cleared) it yet at this IRET. */
                v->launch_exit_valid = dosvm_file_return_code && !dosvm_file_return_code(v, &v->launch_exit);
                dosvm_present_notify(v);
            }
        }
    }
    /* fx-t26: consume the poll result at the returned caller frame before
     * IRQ/mouse/network delivery can replace it. Defer any idle wait until
     * after delivery, preserving the audio/interrupt boundary below. */
    bool poll_yield = e >= 0 && v->info.state < DOSVM_STOPPING && idle_poll_return(v, f);
    /* Restored IF can expose an audio edge now. Commit it before any idle
     * wait, preemption point or UART/report work. */
    bool delivered = false;
    uint32_t switched = v->perf.switched_out;
    if (!e && v->info.state < DOSVM_STOPPING && v->monitor.state != V86_HALTED) {
        e = dosvm_deliver_irq(v, f);
        delivered = !e;
    }
    if (!e && poll_yield && v->info.state < DOSVM_STOPPING && idle_safe(v)) {
        idle_wait_peeks(v);
        delivered = false;
    }
    DOSVM_EXIT_PROBE(5); /* first IRQ delivery */
    /* f3-46: the instruction is complete. Virtual DMA pins follow the
     * device state just programmed; then the VM's pages are pageable again. */
    if (v->info.state < DOSVM_STOPPING) dosvm_pool_settle(v);
    dosvm_pool_hold(v, false);
    if (__atomic_load_n(&v->clock_inline, __ATOMIC_ACQUIRE)) dosvm_clock_inline(v); /* fx-t34-dos */
    dosvm_present_checkpoint(v);
    dosvm_clipboard_checkpoint(v);
    kpreempt_point(); /* complete emulation transaction, before diagnostics */
    dosvm_trace_flush(v);
    if (!dosvm_in_irq(v)) dosvm_audio_log(v);
    DOSVM_EXIT_PROBE(6); /* settle, checkpoints, preemption point */
    if (e < 0) {
        v->info.fault_vector = tf->vector;
        v->info.fault_eip = pm ? dpmi_fault_linear(v, (const struct v86_frame *)tf) : (tf->cs << 4) + tf->eip;
        v->info.fault_address = cr2;
        v->info.fault_error = tf->err;
        dosvm_trace(v, DOSVM_TRACE_FAULT, (const struct v86_frame *)tf, 0, 0, 0);
        dosvm_stop(v->info.key, DOSVM_FAULT);
    }
    if (!v->info.dos_ready && deadline_passed(v->boot_deadline))
        dosvm_stop(v->info.key, DOSVM_TIMEOUT);
    while (v->info.state != DOSVM_STOPPING) {
        if (!v->info.dos_ready && deadline_passed(v->boot_deadline)) {
            dosvm_stop(v->info.key, DOSVM_TIMEOUT);
            break;
        }
        /* fx-exitcost: the delivery above already ran at this boundary
         * (about 900 host instructions: UART/print/network service, stack
         * prefault, flags boundary, keyboard, IPX, mouse, PIC) unless the
         * VM left the CPU, waited for input or halted since; the IF-clear
         * return below still delivers any virtual IRQ raised meanwhile. */
        e = delivered && v->perf.switched_out == switched && v->monitor.state != V86_HALTED ?
            0 : dosvm_deliver_irq(v, f);
        delivered = false;
        if (e < 0) {
            v->info.fault_vector = tf->vector;
            v->info.fault_eip = dpmi_fault_linear(v, f);
            dosvm_trace(v, DOSVM_TRACE_FAULT, f, 0, 0, 0);
            dosvm_stop(v->info.key, DOSVM_FAULT);
            break;
        }
        if (v->monitor.state != V86_HALTED) break;
        v->info.state = DOSVM_BLOCKED;
        if (v86_vif(&v->monitor)) idle_wait(v, DOSVM_IDLE_HLT);
        else kwait_wait_until(&v->wake, wake_condition, v, deadline_after_ms(10));
        dosvm_pic_stall(v, f);
        dosvm_heartbeat(v, f); /* a guest HLT with IF clear also needs samples */
        dosvm_startup_report(v, false);
        if (!dosvm_in_irq(v)) dosvm_audio_log(v);
    }
    dosvm_fullscreen_checkpoint(v);
    /* A protected-mode frame must let the kernel IRET succeed. */
    DOSVM_EXIT_PROBE(7); /* HLT loop (second delivery skipped) */
    if (v->info.state != DOSVM_STOPPING && v->frame_pm && !dpmi_frame_check(v, f)) {
        v->info.fault_vector = 13;
        v->info.fault_eip = dpmi_fault_linear(v, f);
        v->dpmi.stats.faults++;
        dosvm_trace(v, DOSVM_TRACE_FAULT, f, 0, 0, 0);
        dosvm_stop(v->info.key, DOSVM_FAULT);
    }
stop_return:
    if (v->info.state == DOSVM_STOPPING) {
        dosvm_trace_flush(v);
        if (v->frame_pm != pm) v->perf.cause = DOSVM_COST_SWITCH;
        perf_exit_end(v);
        cli();
        crit_begin();
        if (crit_label) crit_label("dosvm_leave");
        v86_leave(v->continuation);
    }
    if (v->info.state == DOSVM_BLOCKED)
        v->info.state = v->info.dos_ready ? DOSVM_RUNNABLE : DOSVM_BOOTING;
    if (tf->vector == 0x20 && v->dpmi.active)
        dosvm_trace(v, DOSVM_TRACE_TIMER, f, 0, 0, 0);
    DOSVM_EXIT_PROBE(16); /* full-screen checkpoint, PM frame check */
    if (g_need_resched) schedule();
    dosvm_startup_report(v, false);
    dosvm_perf_report(v); dosvm_kbd_report(v);
    DOSVM_EXIT_PROBE(17); /* scheduler, reports */
    if (v86_vif(&v->monitor)) stack_prefault(v, f);
    DOSVM_EXIT_PROBE(8); /* second stack prefault */
    cli();
    dosvm_perf_mark(v, DOSVM_PH_RETURN);
    /* A tick may have arrived in a checkpoint, scheduler or report above.
     * With physical IF clear there is no new gap between this and IRET. */
    dosvm_pit_sync(v);
    e = v86_vif(&v->monitor) && dosvm_pic_pending(&v->monitor) >= 0 ? dosvm_deliver_irq(v, f) : 0;
    dosvm_cad_irq_check(v); /* fx-dosvideo r2: any acceptance during this exit */
    if (e < 0) {
        sti();
        v->info.fault_vector = tf->vector;
        v->info.fault_eip = dpmi_fault_linear(v, f);
        dosvm_trace(v, DOSVM_TRACE_FAULT, f, 0, 0, 0);
        dosvm_stop(v->info.key, DOSVM_FAULT);
        goto stop_return;
    }
    DOSVM_EXIT_PROBE(19); /* IF-clear PIT sync and delivery check */
    if (!v->frame_pm) v86_prepare_return(&v->monitor, f);
    vme_return(v, f);
    DOSVM_EXIT_PROBE(20); /* prepare return, VME return */
    if (v->frame_pm != pm) v->perf.cause = DOSVM_COST_SWITCH;
    perf_exit_end(v);
    DOSVM_EXIT_PROBE(9); /* exit end */
    /* fx-acc21: v86_leave returns to kernel code and enables physical IF.
     * Its bridge (including a possible task switch) is still monitor time;
     * the worker opens guest time only after preparing the next entry. */
    if (v->frame_pm == pm) perf_guest_return(v, f);
    /* A mode-changing frame re-enters through worker after v86_leave's STI.
     * Keep its timestamp pending across any scheduling in that interval. */
    if (v->frame_pm == pm && v->audio.sb.irq_entry_ready)
        dosvm_audio_irq_enter(v, v->audio.sb.irq);
    crit_begin();
    if (crit_label) crit_label("dosvm_return");
    if (v->frame_pm != pm) v86_leave(v->continuation);
    memcpy(tf, f, size);
    DOSVM_EXIT_PROBE(10); /* frame restored */
    return true;
}

static int interrupt_dispatch(void *arg, struct v86_frame *f, uint8_t vector)
{
    struct dosvm *v = arg;
    /* fx-pmwvesa: a DOS call outside character I/O ends the input wait DOS
     * announced with INT 28h: its caller runs again (the shell took its
     * line, or reads the next line of a batch). Functions 01h-0Ch announce
     * their own wait again when they block; an INT 28h handler may only
     * call functions above 0Ch, and the kernel's wait loop then issues INT
     * 28h again. Before every fast answer below. */
    if (vector == 0x21 && (uint8_t)(f->tf.eax >> 8) >= 0x0D) v->idle.input_wait = false;
    /* Fast ROM emulation bypasses only our unchanged private BIOS stub.
     * A TSR's INT 10h hook always gets the original interrupt, and the
     * compatibility path executes the stub/IRET with the original frame. */
    if (vector==0x10 && !v->slow_video) {
        uint32_t entry=0;
        if (!dosvm_read(v,0x10*4,&entry,4) && entry==0xf0000100u)
            return dosvm_bios(v,f,vector);
    }
    /* fx-wc2-ems: LIM EMS at this trap while the vector is the EMM stub's
     * own (dosvm_ems_direct): one exit per call instead of the INT 67h
     * trap, the reflection to F100:0000 and the stub's INT FEh exit. */
    if (vector==0x67) {
        int ems=dosvm_ems_direct(v,f,DOSVM_EMS_RM);
        if (ems!=-ENOSYS) return ems;
    }
    /* fx-10: MSCDEX (AH=15h) before the guest's INT 2Fh chain, whose
     * FreeDOS handler leaves BX=0 ("MSCDEX not loaded"). */
    if (vector==0x2f) {
        int windows=dosvm_windows_multiplex(v,f);
        if (windows!=-ENOSYS) return windows;
        int clip=dosvm_clipboard_interrupt(v,f);
        if (clip!=-ENOSYS) return clip;
    }
    if (vector == 0x2f && dosvm_cdaudio_interrupt) {
        int cd = dosvm_cdaudio_interrupt(v, f);
        if (cd != -ENOSYS) return cd;
    }
    if (vector == 0x2f || vector == 0x7a || vector == 0xfc) {
        int network = dosvm_network_interrupt(v, f, vector);
        if (network != -ENOSYS) return network;
    }
    /* fx-t34-dos: a real-mode program's handle read/seek on the bound
     * kernel's IFS, answered here instead of entering the kernel (dos_file_vm.c
     * dosvm_file_fast21; Windows 98 IFSMgr's V86 INT 21h hook). */
    if (vector==0x21 && dosvm_file_fast21 && ((uint8_t)(f->tf.eax>>8)==0x3f || (uint8_t)(f->tf.eax>>8)==0x42)) {
        struct dosvm_fast21 q={(uint8_t)(f->tf.eax>>8),(uint8_t)f->tf.eax,(uint16_t)f->tf.ebx,
            ((uint32_t)(uint16_t)f->ds<<4)+(uint16_t)f->tf.edx,(uint16_t)f->tf.ecx,
            ((uint32_t)(uint16_t)f->tf.ecx<<16)|(uint16_t)f->tf.edx,0};
        if (dosvm_file_fast21(v,&q)) {
            f->tf.eax=(f->tf.eax&0xFFFF0000u)|(q.result&0xFFFFu);
            if (q.ah==0x42) f->tf.edx=(f->tf.edx&0xFFFF0000u)|(q.result>>16);
            f->tf.eflags&=~V86_CF;
            return 0;
        }
    }
    /* fx-bc-nw3: INT 5Ch wait-command poll loop and NCB post return. */
    if (vector == 0xFE && dosvm_netbios_interrupt && f->tf.cs == 0xF000 &&
        (f->tf.eip == DOSVM_NETBIOS_POLL + 3 || f->tf.eip == DOSVM_NETBIOS_RETURN + 2))
        return dosvm_netbios_interrupt(v, f, 0xFE);
    if (dosvm_file_interrupt && (vector==0x21 || vector==0x2f || vector==0xfe)) {
        int file=dosvm_file_interrupt(v,f,vector,0); /* DOS_FILE_V86 */
        if (file!=-ENOSYS) return file;
    }
    if ((vector == 0x28 || vector == 0x2F || vector == 0x16) && idle_safe(v)) {
        if (vector == 0x28 || (vector == 0x2F && (uint16_t)f->tf.eax == 0x1680))
            idle_wait(v, vector == 0x28 ? DOSVM_IDLE_28 : DOSVM_IDLE_2F);
        if (vector == 0x16) idle_track_poll(v, f, false);
    }
    if (vector == 0x21 && (f->tf.eax & 0xFFFF) == 0x4B00 && v->launch_armed && !v->launch_exec) {
        v->launch_exec = true;
        v->launch_cs = (uint16_t)f->tf.cs; v->launch_ip = f->tf.eip;
        v->launch_ss = (uint16_t)f->tf.user_ss; v->launch_sp = (uint16_t)f->tf.user_esp;
    }
    if (vector == 0x21 && (f->tf.eax & 0xFFFF) == 0x4B00 && v->info.dos_ready) {
        /* f3-61: a program now runs above its parent until the kernel's IRET
         * completes this frame; a later EXEC means the armed program's return
         * no longer leaves only the shell running. Boot-time EXECs (the
         * kernel's own load of its shell, which never returns, and AUTOEXEC
         * programs before DOS ready) are not user programs. */
        if (v->exec_pending < ARRAY_SIZE(v->exec_frame)) {
            v->exec_frame[v->exec_pending].cs = (uint16_t)f->tf.cs; v->exec_frame[v->exec_pending].ip = f->tf.eip;
            v->exec_frame[v->exec_pending].ss = (uint16_t)f->tf.user_ss;
            v->exec_frame[v->exec_pending].sp = (uint16_t)f->tf.user_esp;
            v->exec_frame[v->exec_pending].psp = dosvm_file_current_psp ? dosvm_file_current_psp(v) : 0;
            v->exec_frame[v->exec_pending].seq = ++v->observed_seq; /* fx-claude-vme: retire order */
            v->exec_pending++;
        } else v->exec_overflow = true;
        v->launch_returned = false; v->launch_exit_valid = false;
        v->shell.prompt = false; /* fx-batchpause: a program runs above the shell */
        v->vbe_set_refused = false; /* fx-vbefull: a new program asks the adapter afresh */
    }
    /* XMS 3.0 installation check and control-function address (2Fh/4300h,
     * 4310h) in front of the guest's INT 2Fh chain, as HIMEM.SYS hooks INT 2Fh
     * after the DOS kernel and Windows 98's V86MMGR serves XMS in every VM.
     * The FreeDOS kernel's handler returns AH=43h unchained (int2f.asm
     * Int2f?iret), so the ROM default answer was unreachable: no program saw
     * XMS and the XMS-swap FreeCOM stayed resident (tests/host/dos/dos_memory.py). */
    if (vector == 0x2F) {
        /* CIUKISH startup query, before its first EXEC. A read-only local
         * protocol: no pointer or kernel address crosses into the guest. */
        if ((uint16_t)f->tf.eax==0xc149 && (uint16_t)f->tf.ebx==0x4853 && (uint16_t)f->tf.ecx==1) {
            f->tf.eax&=0xffff0000u;
            f->tf.ecx=(f->tf.ecx&0xffff0000u)|(v->environment_bytes ? v->environment_bytes : 1024u);
            /* fx-l10n: DX = the guest's country (1, or 39 for Italian:
             * CIUKISH then starts FreeCOM's Italian build). */
            f->tf.edx=(f->tf.edx&0xffff0000u)|(v->country==39 ? 39u : 1u);
            return 0;
        }
        /* fx-batchpause: the shell's state, same private family (CX=2):
         * DH=state, DL=batch files in progress. AX=0 says the monitor
         * heard it; nothing else is returned and no guest memory is read. */
        if ((uint16_t)f->tf.eax==0xc149 && (uint16_t)f->tf.ebx==0x4853 && (uint16_t)f->tf.ecx==2) {
            dosvm_shell_state(v,(uint8_t)(f->tf.edx>>8),(uint8_t)f->tf.edx);
            f->tf.eax&=0xffff0000u;
            return 0;
        }
        int xms = dosvm_xms_multiplex(v, f);
        if (xms != -ENOSYS) return xms;
    }
    if (vector == 0xFD) return dosvm_mouse_return(v, f);
    if (vector != 0xFE) return dpmi_v86_int(v, f, vector);
    int stub = dpmi_v86_stub(v, f);
    if (stub != -ENOSYS) return stub;
    if (f->tf.cs == VM_XMS_SEG && f->tf.eip == 4) return dosvm_xms(v, f);
    if (f->tf.cs == VM_XMS_SEG && f->tf.eip == 18) return dosvm_ems_return(v, f);
    /* Only synthetic ROM stubs may enter the private firmware service.
     * Original INT already pushed its own FLAGS/CS/IP; no second INT frame. */
    uint8_t service;
    if (f->tf.cs == 0xF100 && f->tf.eip == 2) service = 0x67; /* EMS stub page */
    else if (f->tf.cs != 0xF000 || (f->tf.eip & 15) != 2 || f->tf.eip >= 0x1000) return -V86_EPERM;
    else service = (uint8_t)(f->tf.eip >> 4);
    /* Simulated interrupts and PM reflection arrive through the IVT's
     * synthetic INT FEh; leave their original IRET frame intact. */
    /* fx-bc-nw3: NetBIOS (INT 5Ch) for every VM, as Windows 98 VNETBIOS. */
    if (service == 0x5c && dosvm_netbios_interrupt) return dosvm_netbios_interrupt(v, f, 0x5c);
    if (service == 0x2f || service == 0x7a) {
        int network = dosvm_network_interrupt(v, f, service);
        if (network != -ENOSYS) return network;
    }
    uint32_t off = (uint16_t)f->tf.user_esp;
    if (off > 0xFFFA || f->tf.user_ss > 0xFFFF) return -EFAULT;
    uint32_t linear = (f->tf.user_ss << 4) + off + 4;
    uint16_t saved;
    if (dosvm_read(v, linear, &saved, 2)) return -EFAULT;
    f->tf.eflags = (f->tf.eflags & ~(V86_CF | V86_ZF)) | (saved & (V86_CF | V86_ZF));
    uint16_t ax = f->tf.eax;
    uint64_t begin = perf_monitor_stamp(v);
    int e = dosvm_bios(v, f, service);
    perf_vector_end(v, 1, service, ax, begin);
    if (e) return e;
    saved = (saved & ~(V86_CF | V86_ZF)) | (f->tf.eflags & (V86_CF | V86_ZF));
    return dosvm_write(v, linear, &saved, 2);
}

static int interrupt_service(void *arg, struct v86_frame *f, uint8_t vector)
{
    struct dosvm *v = arg;
    uint16_t ax = f->tf.eax;
    uint16_t cs=f->tf.cs,ip=f->tf.eip,ss=f->tf.user_ss,sp=f->tf.user_esp;
    uint64_t begin = perf_monitor_stamp(v);
    dosvm_protect_int(v, f, vector);    /* fx-kfix2 (review P2-3): only while Protected is armed */
    int e = interrupt_dispatch(arg, f, vector);
    /* fx-claude-vme: -ENOSYS reflects to the guest IVT (v86_emulate). A
     * DOS or multiplex call's return frame carries observers (EXEC/launch,
     * file API, failures); keep its IRET on the trapped route. */
    if (e == -ENOSYS && (vector == 0x21 || vector == 0x2F || vector == 0x23 || vector == 0x24)) {
        /* 23h/24h: the kernel may abort the program from these handlers.
         * Only 4B00h (load and execute) transfers to a child: 4B01h (load)
         * makes the loaded PSP current and still returns to its caller,
         * 4B03h (overlay) creates no PSP (FreeDOS task.c DosExec). */
        dosvm_observe_arm(v, f, vector == 0x21 && ax == 0x4B00);
        bool termination = vector == 0x20 || vector == 0x27 || vector == 0x23 || vector == 0x24 ||
            (vector == 0x21 && ((ax >> 8) == 0x4C || (ax >> 8) == 0x00 || (ax >> 8) == 0x31));
        if (termination) dosvm_observe_termination(v);
    } else if (e == -ENOSYS && (vector == 0x20 || vector == 0x27)) dosvm_observe_termination(v);
    /* Native multiplex replies (notably DPMI 1687h) return directly from
     * the monitor, without an IRET. Close only a completed original frame;
     * reflected/handler/mode-changing calls keep their existing return edge. */
    if (!e && vector==0x2f && dosvm_file_return &&
        f->tf.cs==cs && f->tf.eip==ip && (uint16_t)f->tf.user_ss==ss && (uint16_t)f->tf.user_esp==sp)
        dosvm_file_return(v,f);
    /* fx-claude-vme: for the private INT FEh the guest AX identifies
     * nothing; record the stub offset (return address) instead, so a
     * vm_perf_vector row names the DPMI/hook/BIOS stub (img24: "int fe"
     * rows of 100 us per call could not be attributed). */
    perf_vector_end(v, 0, vector, vector == 0xFE ? ip : ax, begin);
    return e;
}

static void worker(void *arg)
{
    struct dosvm *v = arg;
    write_cr3(v->as.pd_phys);
    dosvm_startup_report(v, true);
    /* f3-04: a mode switch leaves the trap stack and re-enters here with
     * the new frame; only a stopping VM ends the loop. */
    for (;;) {
        stack_prefault(v, &v->frame);
        cli();
        /* v86_leave enables IF on a mode switch. A newly raised audio
         * request in that worker interval must also get this boundary. */
        if (v->audio.sb.irq_entry_pending && !v->audio.sb.irq_entry_ready && v86_vif(&v->monitor) &&
            dosvm_deliver_irq(v, &v->frame) < 0) {
            sti();
            v->info.fault_vector = v->frame.tf.vector;
            v->info.fault_eip = dpmi_fault_linear(v, &v->frame);
            dosvm_stop(v->info.key, DOSVM_FAULT);
            break;
        }
        if (v->audio.sb.irq_entry_ready) dosvm_audio_irq_enter(v, v->audio.sb.irq);
        if (!v->frame_pm) v86_prepare_return(&v->monitor, &v->frame);
        vme_return(v, &v->frame);
        perf_phase(v, 1); /* IF clear: preparation cannot count as application progress */
        perf_guest_return(v, &v->frame);
        v86_enter(&v->frame, &v->continuation);
        perf_phase(v, 2);
        if (v->info.state == DOSVM_STOPPING) break;
    }
    v->continuation = 0;
    dosvm_startup_report(v, true); /* retain a short-lived startup failure */
    if (v->dpmi.active) {
        arch_ldt_load(0, 0);
        arch_debug_load((const uint32_t[4]){0}, 0);
    }
    write_cr3(vmm_kernel_pd());
    tss_set_kernel_stack((uint32_t)v->task->kstack + KSTACK_SIZE);
    dosvm_trace_flush(v); /* retain compat evidence if stopped during a guest IRQ */
    dosvm_protect_report(v); /* fx-bc-dos3 */
    klog("[dosvm] lifecycle stage=stop vm=%u generation=%u reason=%u vector=%u eip=%08x",
         v->info.key.id,v->info.key.generation,v->info.reason,v->info.fault_vector,v->info.fault_eip);
    uint8_t code[8] = {0};
    if (v->info.reason == DOSVM_FAULT) {
        /* Also cover worker-side delivery failures without a trap trace. */
        dosvm_trace(v, DOSVM_TRACE_FAULT, &v->frame, 0, 0, 0);
        dosvm_read(v, v->info.fault_eip, code, sizeof(code));
    }
    if (rec_active()) rec_emit(dosvm_probe(v), "DATA", "group=vm_stop vm=%u generation=%u reason=%u vector=%u eip=%08x address=%08x error=%x code=%02x%02x%02x%02x%02x%02x%02x%02x",
             v->info.key.id, v->info.key.generation, v->info.reason,
             v->info.fault_vector, v->info.fault_eip, v->info.fault_address, v->info.fault_error,
             code[0], code[1], code[2], code[3], code[4], code[5], code[6], code[7]);
    if (v->info.reason != DOSVM_EXIT) {
        /* Guest registers and stack top of the last frame: the INT frame
         * and return addresses name the DOS path without a build-time trace. */
        const struct v86_frame *s = &v->frame;
        char row[240];
        /* A DPMI frame shows selectors and the protected-mode CS:EIP. */
        ksnprintf(row, sizeof(row), "group=vm_fault pm=%u ax=%04x bx=%04x cx=%04x dx=%04x si=%04x di=%04x bp=%04x ds=%04x es=%04x ss=%04x sp=%04x cs=%04x ip=%08x",
                 v->frame_pm, s->tf.eax & 0xFFFF, s->tf.ebx & 0xFFFF, s->tf.ecx & 0xFFFF, s->tf.edx & 0xFFFF,
                 s->tf.esi & 0xFFFF, s->tf.edi & 0xFFFF, s->tf.ebp & 0xFFFF,
                 (v->frame_pm ? s->tf.ds : s->ds) & 0xFFFF, (v->frame_pm ? s->tf.es : s->es) & 0xFFFF,
                 s->tf.user_ss & 0xFFFF, s->tf.user_esp & 0xFFFF, s->tf.cs & 0xFFFF, s->tf.eip);
        if (v->info.reason == DOSVM_FAULT) rec_diag_disk_bootlog(dosvm_probe(v), "%s", row);
        else if (rec_active()) rec_emit(dosvm_probe(v), "DATA", "%s", row);
        uint32_t top = ((s->tf.user_ss & 0xFFFF) << 4) + (s->tf.user_esp & 0xFFFF);
        struct dpmi_seg stack;
        if (v->frame_pm && dpmi_seg(v, (uint16_t)s->tf.user_ss, &stack))
            top = stack.base + (stack.big ? s->tf.user_esp : (s->tf.user_esp & 0xFFFF));
        for (unsigned part = 0; part < 3; part++) {
            uint16_t w[16] = {0};
            dosvm_read(v, top + part * sizeof(w), w, sizeof(w));
            ksnprintf(row, sizeof(row), "group=vm_stack part=%u words=%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x,%04x",
                     part, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], w[12], w[13], w[14], w[15]);
            if (!part && v->info.reason == DOSVM_FAULT) rec_diag_disk_bootlog(dosvm_probe(v), "%s", row);
            else if (rec_active()) rec_emit(dosvm_probe(v), "DATA", "%s", row);
        }
    }
    task_exit(v->info.reason);
}

static bool destroying[DOSVM_LIMIT];

/* The transaction's own task cannot wait for itself. */
static int fullscreen_pin_wait(const struct dosvm *v)
{
    if (dosvm_fullscreen_service()) return -EBUSY;
    uint64_t until = deadline_after_ms(DOSVM_FULLSCREEN_PIN_WAIT_MS);
    while (dosvm_fullscreen_pinned(v) && !deadline_passed(until)) task_sleep_ms(1);
    return dosvm_fullscreen_pinned(v) ? -EBUSY : 0;
}
static int fullscreen_release(const struct dosvm *v, struct dosvm_key key)
{
    for (unsigned attempt = 0; attempt < 3; attempt++) {
        int e = dosvm_fullscreen_leave(key, false);
        if (e != -EBUSY) return e;
        int pinned = fullscreen_pin_wait(v);
        if (pinned) return pinned;
    }
    return -EBUSY;
}
int dosvm_destroy(struct dosvm_key key, bool forced)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!v) return -EINVAL;
    if (v->info.state == DOSVM_DEAD) return v->info.cleanup_error;
    /* fx-22: a switch pins the VM and its address space. The return is
     * bounded (supersavage-fullscreen.md, fx-22): wait for it before any
     * side effect, rather than reap and close devices and then fail at the
     * display step (T23 f441c5bd: Quake closing during Alt+Enter). */
    if (v->task == g_current) return -V86_EPERM;
    if (dosvm_fullscreen_pinned(v)) {
        int pinned = fullscreen_pin_wait(v);
        if (pinned) return pinned;
        if (v->info.state == DOSVM_DEAD) return v->info.cleanup_error;
    }
    unsigned slot=key.id-1;
    if (destroying[slot]) return -EBUSY;
    destroying[slot]=true;
    dosvm_stop(key, forced ? DOSVM_TERMINATE : DOSVM_EXIT);
    uint64_t until = deadline_after_ms(6000);
    /* Stop prevents new lazy admissions. A supervisor flush may be asleep
     * in native storage; retain its FAT mount/table until it returns. */
    while (v->save_lazy_busy) {
        if (deadline_passed(until)) { destroying[slot]=false; return -EBUSY; }
        task_sleep_ms(1);
    }
    while (v->task && task_alive(v->task)) {
        if (deadline_passed(until)) {
            klog("[dosvm] failure stage=destroy-wait vm=%u generation=%u result=%d fallback=retain",
                 key.id,key.generation,-EBUSY);
            destroying[slot]=false;
            return -16; /* retain resources until quiescent */
        }
        task_sleep_ms(1);
    }
    /* The stop above requests the return (dosvm_fullscreen_stopping); the
     * display worker may already run it while the task ends. Finish or wait
     * for it (bounded) before reaping and closing anything, never close
     * devices underneath it and then fail at the display step. */
    int video_error = fullscreen_release(v, key);
    if (video_error) {
        klog("[dosvm] failure stage=destroy-display vm=%u generation=%u result=%d fallback=retain",
             key.id,key.generation,video_error);
        destroying[slot]=false;
        return video_error;
    }
    if (v->task) { task_reap(v->task); owner_publish(v, 0); }
    dosvm_uart_close(v);
    /* Keep the host VFS table and buffered output for an explicit retry. */
    int capture_error=dosvm_print_flush ? dosvm_print_flush(v,true) : 0;
    if (capture_error) {
        v->info.cleanup_error=capture_error;
        destroying[slot]=false;
        return capture_error;
    }
    int printer_cleanup=dosvm_game_ports_close ? dosvm_game_ports_close(v) : 0;
    int network_error = dosvm_network_detach(v);
    if (network_error) { destroying[slot] = false; return network_error; }
    if (dosvm_netbios_detach) dosvm_netbios_detach(v); /* fx-bc-nw3: cancel NCBs, release names and sessions */
    if (dosvm_cdaudio_close) dosvm_cdaudio_close(v); /* fx-10: stop its CD stream */
    int file_cleanup=0;
    v->save_discarding=v->save_discarding || forced || v->info.reason!=DOSVM_EXIT;
    if (dosvm_file_destroy) {
        /* A completed retry supersedes the previous admission/cancellation
         * failure. Preserve device failures and errors from this attempt. */
        if (!fs_error_device(v->info.cleanup_error)) v->info.cleanup_error=0;
        int file_error=dosvm_file_destroy(v);
        if (file_error) {
            v->info.cleanup_error=file_error;
            if (v->save_discarding || fs_error_device(file_error)) v->info.data_loss=v->info.dirty;
            destroying[slot]=false; return file_error;
        }
        file_cleanup=v->info.cleanup_error;
    }
    dosvm_perf_dump(v);
    dosvm_input_audit_report(v); /* fx-stuckfire */
    if (dosvm_stdio_release) dosvm_stdio_release(v); /* fx-bc-dospipe: no IFS transfer is left */
    v->info.data_loss = printer_cleanup || (v->info.dirty && (forced || v->info.reason != DOSVM_EXIT));
    int floppy_error=dosvm_floppy_close(v);
    if (floppy_error) { destroying[slot]=false; return floppy_error; }
    int e = dosvm_disk_close(v, forced || v->info.reason != DOSVM_EXIT || (v->persistent && file_cleanup));
    if (e && v->overlay_open) {
        /* A retryable orderly seal still owns acknowledged records. Keep
         * their VM commitment and identity alive until close can finish. */
        v->info.cleanup_error=e; destroying[slot]=false; return e;
    }
    if (!e) e=file_cleanup;
    if (!e) e=printer_cleanup;
    if (e && v->info.dirty) v->info.data_loss = true;
    if (audio_vm_detach) audio_vm_detach(key); /* f4-05: revoke the mixer source first */
    dosvm_audio_close(v);
    if (v->as.pd_phys) {
        /* f3-06: window PTEs may name the model's plane pages (kernel memory);
         * restore the VM's own frames before the address space frees them. */
        dosvm_vga_sync(v, true);
        dpmi_close(v);
        pool_unpin(v);
        dosvm_memory_close(v);
        as_destroy(&v->as);
    }
    memset(v->frames, 0, sizeof(v->frames));
    memset(v->ports, 0, sizeof(v->ports));
    v->key_count = v->line_length = 0;
    if (v->info.commitment && ledger_promise) ledger_promise(MM_VM_PRIVATE,
        -(int32_t)(v->info.commitment/PAGE_SIZE),-(int32_t)(v->info.commitment/PAGE_SIZE));
    v->info.commitment = v->info.resident = 0;
    v->info.cleanup_error = e;
    /* A failed unlink retains the generation/table for retry, never reuses
     * a slot while its private scratch file still exists. */
    v->info.state = v->overlay_created ? DOSVM_STOPPING : DOSVM_DEAD;
    /* A retained scratch overlay is unlinked later as the same identity. */
    if (v->info.state == DOSVM_DEAD) dos_identity_release(&v->identity);
    klog("[dosvm] lifecycle stage=cleanup vm=%u generation=%u result=%d data_loss=%u retained=%u",
         key.id,key.generation,e,v->info.data_loss,v->overlay_created);
    if (rec_active()) rec_emit(dosvm_probe(v), "DATA", "group=vm_cleanup vm=%u generation=%u data_loss=%u error=%d",
             key.id, key.generation, v->info.data_loss, e);
    if (ledger_record) ledger_record("vm-teardown");
    destroying[slot]=false;
    return e;
}

/* A game creation keeps its reservation across every sleeping admission/open.
 * Removal holds the opposite reservation through FAT and COW cleanup. Include
 * stopped/retained VMs: their overlay can remain open until destruction ends. */
static unsigned game_creating[CIUKI_DOSVM_GAME_COUNT+1];
static bool game_removing[CIUKI_DOSVM_GAME_COUNT+1];
int dosvm_game_remove_reserve(unsigned game)
{
    if(game>CIUKI_DOSVM_GAME_COUNT)return -EINVAL;
    uint32_t flags=irq_save();
    bool busy=game_removing[game] || game_creating[game];
    for(unsigned i=0;slots && i<DOSVM_LIMIT;i++)
        if(slots[i].info.key.generation && slots[i].info.state!=DOSVM_DEAD && slots[i].game==game)busy=true;
    if(!busy)game_removing[game]=true;
    irq_restore(flags);return busy ? -EBUSY : 0;
}
void dosvm_game_remove_release(unsigned game)
{
    uint32_t flags=irq_save();game_removing[game]=false;irq_restore(flags);
}
/* fx-4 (T23 trial 9a60215f): the window ABI folds most creation errors into
 * EIO (dosvm_client.c closed_error), and DOOM/Quake failed with error=-5 and
 * no other record. Every refused creation now leaves one record naming the
 * stage, the internal error and step, and for a memory refusal the shortage:
 * admission arithmetic and free pages per zone. */
struct create_trace {
    const char *stage, *step, *detail;
    struct dosvm_admission admission;
    bool admission_known;
};
static const char *refusal_reason(int e)
{
    switch (e) {
    case -ENOMEM: return "memory";
    case -ENOSPC: return "vm-slots";
    case -EINTR: return "owner-gone";
    case -EBUSY: return "busy";
    case -ENOENT: return "not-installed";
    case -EINVAL: return "invalid";
    case -EIO: return "io";
    case -EROFS: return "read-only";
    default: return "error";
    }
}
static void create_refused(const struct dosvm_config *config, int e, const struct create_trace *t)
{
    unsigned game = config ? config->game : 0;
    uint32_t dma = pmm_zone_free ? pmm_zone_free(ZONE_DMA) : 0;
    uint32_t normal = pmm_zone_free ? pmm_zone_free(ZONE_NORMAL) : pmm_free_count();
    if (t->admission_known) {
        const struct dosvm_admission *a = &t->admission;
        klog("[dosvm] create refused stage=%s error=%d game=%u reason=%s free_kib=%llu outstanding_kib=%llu request_kib=%u headroom_kib=%u dma_free_pages=%u normal_free_pages=%u",
             t->stage, e, game, refusal_reason(e), (unsigned long long)(a->free_bytes >> 10),
             (unsigned long long)(a->outstanding_bytes >> 10), a->requested_bytes >> 10,
             a->headroom_bytes >> 10, dma, normal);
    } else {
        klog("[dosvm] create refused stage=%s error=%d game=%u reason=%s step=%s detail=%s dma_free_pages=%u normal_free_pages=%u",
             t->stage, e, game, refusal_reason(e), t->step, t->detail, dma, normal);
    }
}
static int game_create(const struct dosvm_config *,struct dosvm **,struct create_trace *);
static int create_checked(const struct dosvm_config *config,struct dosvm **out,struct create_trace *trace)
{
    if(out)*out=0;
    trace->stage="config";
    if (config && config->kernel && config->kernel!=CIUKI_DOSVM_UNIFIED) return -EINVAL;
    if (config) {
        if (config->environment_bytes && (config->environment_bytes<CIUKI_DOSVM_ENVIRONMENT_MIN ||
            config->environment_bytes>CIUKI_DOSVM_ENVIRONMENT_MAX || (config->environment_bytes&15))) return -EINVAL;
        if (config->port_routes&0xffff0000u) return -EINVAL;
        for (unsigned i=0;i<4;i++) if (config->serial[i]>8 || ((config->port_routes>>(4*i))&15)>CIUKI_DOSVM_COM_MAX) return -EINVAL;
    }
    /* fx-pif CREATE limits (ciuki/abi.h ciuki_dosvm_limits): zero is Auto. */
    if (config && ((config->conventional_kb && (config->conventional_kb<CIUKI_DOSVM_CONVENTIONAL_MIN ||
                                                config->conventional_kb>CIUKI_DOSVM_CONVENTIONAL_MAX)) ||
                   (config->ems_kb>CIUKI_DOSVM_LIMIT_MAX && config->ems_kb!=CIUKI_DOSVM_LIMIT_NONE) ||
                   (config->xms_kb>CIUKI_DOSVM_LIMIT_MAX && config->xms_kb!=CIUKI_DOSVM_LIMIT_NONE) ||
                   config->dpmi_kb>CIUKI_DOSVM_LIMIT_MAX)) return -EINVAL;
    unsigned game=config ? config->game : 0;
    if(game>CIUKI_DOSVM_GAME_COUNT)return -EINVAL;
    trace->stage="game-reservation";
    uint32_t flags=irq_save();
    if(game_removing[game]){irq_restore(flags);return -EBUSY;}
    game_creating[game]++;
    irq_restore(flags);
    uint32_t bytes=0;
    trace->stage="game-inventory";
    int e=!game ? 0 : dosvm_game_program_checked ?
        dosvm_game_program_checked(game,false,&bytes,&trace->step,&trace->detail) :
        dosvm_game_program(game,false,&bytes);
    if(e>0){e=-ENOENT;trace->step="pending-removal";} /* a pending removal cannot be relaunched */
    if(!e)e=game_create(config,out,trace);
    flags=irq_save();game_creating[game]--;irq_restore(flags);
    return e;
}
int dosvm_create(const struct dosvm_config *config,struct dosvm **out)
{
    struct create_trace trace={.stage="request",.step="none",.detail="none"};
    int e=create_checked(config,out,&trace);
    if (e) create_refused(config,e,&trace);
    return e;
}

extern void joystick_default_route(struct joystick_route *) __attribute__((weak));
static int game_create(const struct dosvm_config *config, struct dosvm **out, struct create_trace *trace)
{
    trace->stage = "request"; trace->step = trace->detail = "none";
    if (!out) return -EINVAL;
    *out = 0;
    if (!slots) { trace->stage = "slot-storage"; return -ENOMEM; }
    trace->stage = "admission";
    uint32_t commitment = config && config->commitment ? config->commitment : DOSVM_RESIDENT_CAP;
    struct dosvm_ledger ledger;
    struct dosvm_admission admission;
    dosvm_snapshot(&ledger);
    bool admit = dosvm_admit((uint64_t)pmm_free_count() * PAGE_SIZE,
                             ledger.reserved, ledger.resident, commitment, &admission);
    if (rec_active()) rec_emit(config && config->probe ? config->probe : "vm-boot", "DATA", "group=admission free=%llu reserved=%llu resident=%llu outstanding=%llu request=%u headroom=%u admitted=%u",
             admission.free_bytes, admission.reserved_bytes, admission.resident_bytes,
             admission.outstanding_bytes, commitment, DOSVM_HEADROOM, admit);
    if (!admit) { trace->admission = admission; trace->admission_known = true; return -ENOMEM; }
    trace->stage = "slot";
    struct dosvm *v = 0;
    unsigned slot;
    for (slot = 0; slot < DOSVM_LIMIT; slot++)
        if (!destroying[slot] && !initializing[slot] && (!slots[slot].info.key.generation || slots[slot].info.state == DOSVM_DEAD)) {
            v = &slots[slot]; break;
        }
    if (!v) return -ENOSPC;
    uint32_t generation = gen_alloc();
    if (!generation) return -ENOSPC;
    if (ledger_promise) ledger_promise(MM_VM_PRIVATE,commitment/PAGE_SIZE,commitment/PAGE_SIZE);
    initializing[slot] = commitment;
    for (size_t at = 0; at < sizeof(*v); at += PAGE_SIZE) {
        size_t bytes = sizeof(*v) - at;
        if (bytes > PAGE_SIZE) bytes = PAGE_SIZE;
        memset((uint8_t *)v + at, 0, bytes);
        kpreempt_point();
    }
    v->info.key = (struct dosvm_key){slot + 1, generation};
    v->info.state = DOSVM_CREATING;
    /* sec-k05: the credential is fixed before any storage, device or guest
     * work and is never replaced; destroy releases it once DEAD. */
    if (config && config->identity) {
        int identity_error = dos_identity_copy(&v->identity, config->identity);
        if (identity_error) {
            v->info.key = (struct dosvm_key){0, 0}; v->info.state = DOSVM_DEAD;
            initializing[slot] = 0;
            if (ledger_promise) ledger_promise(MM_VM_PRIVATE,-(int32_t)(commitment/PAGE_SIZE),-(int32_t)(commitment/PAGE_SIZE));
            trace->stage = "identity";
            return identity_error;
        }
    } else dos_identity_internal(&v->identity);
    dos_identity_gate(&v->identity, &v->file_gate);
    v->conventional_kb = CIUKI_DOSVM_CONVENTIONAL_MAX;
    v->environment_bytes=config && config->environment_bytes ? (uint16_t)config->environment_bytes : 1024;
    v->country=config && config->country==39 ? 39 : 1;
    v->no_hma=config && config->no_hma;
    v->slow_video=config && config->slow_video;
    v->retain_video=config && config->retain_video;
    v->protect=config && config->protect;
    if (config) {
        v->disable_file_bridge=config->disable_file_bridge || config->kernel!=0;
        v->game=config->game; v->kernel=config->kernel;
        v->record_observer=config->record_observer; v->record_arg=config->record_arg;
        /* fx-pif: the PIF conventional total, read by the DOS kernel at boot
         * through INT 12h (FreeDOS init_oem) and kept in 0040:0013. */
        if (config->conventional_kb) v->conventional_kb=(uint16_t)config->conventional_kb;
    }
    /* Internal probes without a fixture use the same sole image as windows.
     * Explicit fixture bases retain the host bridge testing seam. */
    if (!config || !config->base || !strncmp(config->base,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",sizeof("C:\\SYSTEM\\DOS\\UNIFIED.IMG"))) { v->kernel=CIUKI_DOSVM_UNIFIED; v->disable_file_bridge=true; }
    v->info.commitment = commitment;
    v->info.resident = sizeof(*v);
    initializing[slot] = 0;
    v->base = v->overlay = -1;
    v->a20 = true;
    v->probe = config ? config->probe : 0;
    v->perf.report_tick = v->perf.serial.tick = g_ticks;
    v->dpmi_enabled = config && config->dpmi;
    v->return_tracker_tf = (g_boot.flags & CBI_F_SMBIOS_QEMU) != 0;
    kwait_init(&v->wake);
    kwait_init(&v->present_wait);
    kwait_init(&v->clipboard.wait);
    v->present_wait.owner_preemptible = true;
    v->present_due_us = v->present_sample_due_us = g_ticks * 1000u;
    kwait_init(&v->disk_wait); v->disk_busy = false;
    trace->stage = "address-space";
    int e = as_create(&v->as);
    if (e) goto fail;
    v->as.owner=MM_VM_PRIVATE; v->as.pool_base=VM_POOL_BASE;
    trace->stage = "low-memory";
    for (unsigned i = 0; i < DOSVM_PAGES; i++) {
        uint32_t phys = pmm_alloc_zone(ZONE_NORMAL);
        if (!phys) { e = -ENOMEM; goto fail; }
        mm_claim(phys,1,MM_VM_PRIVATE);
        memset(P2V(phys), 0, PAGE_SIZE);
        e = as_map(&v->as, i * PAGE_SIZE, phys, dosvm_low_flags(i));
        if (e) { mm_free(phys,MM_VM_PRIVATE); goto fail; }
        v->frames[i] = phys;
        v->info.resident += PAGE_SIZE;
        kpreempt_point(); /* page initialized and mapping/accounting published */
    }
    v->info.resident += (v->as.tables + 1) * PAGE_SIZE;
    const struct v86_ops ops = {monitor_memory, absent_in, absent_out, v};
    v86_init(&v->monitor, &ops);
    v->monitor.copy = monitor_copy;
    v->monitor.io = dosvm_io;
    v->monitor.interrupt = interrupt_service;
    v->monitor.track_boundaries = true;
    vme_bitmap(v);
    /* Lead amendment fx-vme: native PUSHF/INT report IOPL=3 and POPF
     * ignores IOPL writes. Only the per-program compatibility setting
     * selects the legacy flags contract on a VME-capable CPU. */
    v->vme_allowed = !config || !config->disable_vme;
    v->monitor.vme = g_cpu_vme && v->vme_allowed;
    v->monitor.pic[0].imr = 0xF8; /* timer and cascade, no physical input IRQ */
    v->monitor.pic[1].imr = 0xFF;
    dosvm_pit_init(v); dosvm_kbd_init(v); dosvm_mouse_init(v);
    if (joystick_default_route) joystick_default_route(&v->joystick.route);
    kpreempt_point();
    trace->stage = "devices";
    if ((e = dosvm_port_register(v->info.key, 0x40, 0x43, dosvm_pit_port, 0)) ||
        (e = dosvm_port_register(v->info.key, 0x61, 0x61, dosvm_pit_port, 0)) ||
        (e = dosvm_port_register(v->info.key, 0x60, 0x60, dosvm_kbd_port, 0)) ||
        (e = dosvm_port_register(v->info.key, 0x64, 0x64, dosvm_kbd_port, 0)) ||
        (dosvm_joystick_port && (e = dosvm_port_register(v->info.key,0x201,0x201,dosvm_joystick_port,0))) ||
        (e = dosvm_audio_init(v)) || (e = dosvm_floppy_init(v))) goto fail; /* virtual devices only */
    kpreempt_point();
    trace->stage = "bios";
    e = dosvm_bios_init(v);
    if (e) goto fail;
    trace->stage = "serial";
    if ((e=dosvm_uart_init(v))) goto fail;
    if (config) for (unsigned i=0;i<4;i++) if (config->serial[i]) {
        const char *reason=0;
        e=dosvm_uart_bind(v->info.key,i,config->serial[i]-1,&reason);
        if (e) { klog("[dosvm] COM%u lease refused: %s (%d)",i+1,reason,e); goto fail; }
    }
    kpreempt_point();
    trace->stage = "memory";
    e = dosvm_memory_init(v, config);
    if (e) goto fail;
    kpreempt_point();
    trace->stage = "pool-pin";
    e = pool_pin(v);
    if (e) goto fail;
    trace->stage = "vga";
    e = dosvm_vga_init(v);
    if (e) goto fail;
    trace->stage = "dpmi-rom";
    if ((e = dpmi_rom_init(v))) goto fail;
    kpreempt_point();
    /* The cold base identity hash can take seconds on a 1 GHz machine
     * (about 20 s for the 27.7 MB unified base on the T23 trial); an owner
     * that stops meanwhile ends it with EINTR instead of waiting it out. */
    trace->stage = "disk";
    if (config) { v->create_cancelled = config->cancelled; v->create_cancel_arg = config->cancel_arg; }
    e = dosvm_disk_open_step(v, config ? config->base : 0, &trace->step);
    v->create_cancelled = 0; v->create_cancel_arg = 0;
    if (e) goto fail;
    trace->stage = "game-ports";
    if (v->game && dosvm_game_ports_apply && (e=dosvm_game_ports_apply(v))) goto fail;
    if (config && config->port_routes && (e=dosvm_uart_routes(v,config->port_routes))) goto fail;
    if (v->game || v->kernel)
        rec_diag_disk_bootlog(dosvm_probe(v),"group=game_launch game=%u kernel=%s base_sha256=%s generation=%u bridge=%u cached=%u source=%s",
                      v->game,v->kernel==2 ? "unified" : "fixture",v->base_sha256,
                      v->info.key.generation,!v->disable_file_bridge,v->base_cached,
                      v->base_source ? v->base_source : "none");
    kpreempt_point();
    trace->stage = "clock";
    /* fx-9: the shared vm-clock task, created once with the first VM. */
    if ((e = dosvm_clock_start())) goto fail;
    trace->stage = "worker";
    owner_publish(v, task_create_kernel("dosvm", worker, v, P_NORMAL));
    if (!v->task) { e = -ENOMEM; goto fail; }
    trace->stage = "resident-bound";
    v->info.resident += KSTACK_SIZE + PAGE_SIZE + sizeof(struct task);
    /* The image cache has its own charged backing inside the commitment;
     * retain the low/device/table bound independently of that cache. */
    if ((uint64_t)v->info.resident > (uint64_t)v->memory.quota +
            v->read_pages * PAGE_SIZE + DOSVM_LOW_CAP ||
        v->info.resident > commitment) { e = -ENOMEM; goto fail; }
    /* f4-05: the VM's SB16/OPL output joins the mixer when a backend is
     * ready; without one f3-05 keeps discarding with its counter. */
    v->audio.diag.attach_error = audio_vm_attach ? audio_vm_attach(v->info.key) : -ENODEV;
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_start vm=%u gen=%u tracker=%s",
                         v->info.key.id, v->info.key.generation, v->return_tracker_tf ? "tf" : "breakpoint");
    *out = v;
    if (ledger_record) ledger_record("maximum-vm-created");
    return 0;
fail:
    dosvm_destroy(v->info.key, true);
    return e;
}

int dosvm_boot(struct dosvm *v)
{
    if (v->info.state != DOSVM_CREATING || !v->task) return -EINVAL;
    int e = dosvm_disk_read(v, 0, v->sector);
    if (e || v->sector[510] != 0x55 || v->sector[511] != 0xAA) return -V86_EIO;
    if ((e = dosvm_write(v, 0x7C00, v->sector, 512))) return e;
    kpreempt_point(); /* boot sector copied; no monitor transaction started */
    memset(&v->frame, 0, sizeof(v->frame));
    v->frame.tf.eip = 0x7C00;
    v->frame.tf.edx = 0x80;
    v->frame.tf.user_esp = 0x7C00;
    v->frame.tf.eflags = V86_VM | V86_IF | 2;
    /* fx-sessionr3 A: the disk read and the preemption point above may
     * sleep, and the VM's session may end meanwhile (dosvm_client.c
     * binding_contain) or the VM may be stopped (dosvm_stop). The commit to
     * BOOTING is checked with interrupts off: no guest of an ended session
     * ever starts, and it never takes the input focus. */
    uint32_t commit = irq_save();
    bool live = dos_identity_live(&v->identity);
    if (v->boot_cancelled || !live || v->info.state != DOSVM_CREATING || !v->task) {
        irq_restore(commit);
        klog("[dosvm] boot cancelled vm=%u generation=%u reason=%s",v->info.key.id,v->info.key.generation,
             v->boot_cancelled ? "cancelled" : !live ? "session-ended" : "stopped");
        return -EINTR;
    }
    v->monitor.state = V86_RUNNING;
    v86_set_vif(&v->monitor, true);
    v->boot_deadline = deadline_after_ms(30000);
    v->ticks = g_ticks;
    v->input_since = g_ticks;
    v->info.state = DOSVM_BOOTING;
    v->kbd.ahead_open = false;   /* fx-b2acc: keys typed while this DOS boots wait for it (dosvm_kbd.c) */
    v->save_lazy_next = g_ticks + DOSVM_SAVE_INTERVAL_MS;
    v->started = true;
    if (!dosvm_valid(input_focus)) input_focus = v->info.key;
    irq_restore(commit);
    v86_prepare_return(&v->monitor, &v->frame);
    task_start(v->task);
    return 0;
}

bool dosvm_irq_raise(struct dosvm_key key, unsigned irq)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!v || !dosvm_valid(key) || irq >= 16) return false;
    uint32_t flags = irq_save();
    dosvm_cad_irq_request(v, irq, dosvm_perf_stamp()); /* fx-dosvideo r2: held time included */
    if (dosvm_irq_held(v, irq)) { v->irq.owed |= 1u << irq; v->irq.owed_pulse |= 1u << irq; }
    else v86_irq_raise(&v->monitor, irq);
    irq_restore(flags);
    dosvm_idle_wake(v);
    return true;
}
/* fx-dukeirq: one transition of a level device output. Only the wired-OR
 * line's edges reach the PIC: a second source on a high line adds no edge
 * (8259A edge mode: "the IR input can remain high without generating
 * another interrupt"), and the request disappears only when every source
 * has dropped (VPICD_Clear_Int_Request on a shared IRQ). */
void dosvm_irq_line(struct dosvm *v, unsigned irq, unsigned source, bool high)
{
    if (irq >= 16 || !source) return;
    uint16_t bit = (uint16_t)(1u << irq);
    bool woke = false;
    uint32_t flags = irq_save();
    uint8_t was = v->irq.line[irq];
    v->irq.line[irq] = high ? (uint8_t)(was | source) : (uint8_t)(was & ~source);
    if (!was && v->irq.line[irq] && v->info.state < DOSVM_STOPPING) { /* as dosvm_irq_raise */
        dosvm_cad_irq_request(v, irq, dosvm_perf_stamp());
        if (dosvm_irq_held(v, irq)) v->irq.owed |= bit;
        else v86_irq_request(&v->monitor, irq);
        woke = true;
    } else if (was && !v->irq.line[irq]) {
        if (!(v->irq.owed_pulse & bit)) v->irq.owed &= (uint16_t)~bit;
        v86_irq_withdraw(&v->monitor, irq);
    }
    irq_restore(flags);
    if (woke) dosvm_idle_wake(v);
}
int dosvm_keyboard_refresh(struct dosvm *v)
{
    uint16_t pos[2];
    if (dosvm_read(v, 0x41A, pos, sizeof(pos))) return -EFAULT;
    if ((pos[0] & 1) || (pos[1] & 1) || pos[0] < 0x1E || pos[0] >= 0x3E || pos[1] < 0x1E || pos[1] >= 0x3E) return -EFAULT;
    v->key_head = (pos[0] - 0x1E) / 2;
    v->key_count = ((pos[1] - pos[0] + 32) % 32) / 2;
    return dosvm_read(v, 0x41E, v->keyboard, 32);
}
bool dosvm_keyboard(struct dosvm_key key, uint16_t bios_key)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!v || !dosvm_valid(key)) return false;
    uint32_t flags = irq_save();
    if (dosvm_keyboard_refresh(v) || v->key_count == 15) { irq_restore(flags); return false; }
    unsigned tail = (v->key_head + v->key_count) % 16;
    uint16_t next = 0x1E + ((tail + 1) % 16) * 2;
    bool ok = !dosvm_write(v, 0x41E + tail * 2, &bios_key, 2) && !dosvm_write(v, 0x41C, &next, 2);
    if (ok) { v->keyboard[tail] = bios_key; v->key_count++; dosvm_idle_wake(v); }
    irq_restore(flags); return ok;
}
/* fx-9: one bounded turn of the VM clock, run by the vm-clock task
 * (dosvm_clock.c), never by the shared device worker. The generation pins
 * the VM across the service's preemption points: gen_alloc() never reuses
 * a value, so a stopped or reused slot ends the service. Only permanent slot
 * headers are examined until the generation and live-state checks pass. */
bool dosvm_clock_turn(unsigned slot, uint32_t *generation)
{
    if (!slots || slot >= DOSVM_LIMIT) return false;
    struct dosvm *v = &slots[slot];
    if (*generation && v->info.key.generation != *generation) return false;
    if (!v->started || !dosvm_valid(v->info.key)) return false;
    *generation = v->info.key.generation;
    dosvm_uart_service(v,g_ticks); /* wakes a halted COM client, no hard-IRQ I/O */
    v->monitor.ticks = g_ticks;
    uint64_t elapsed = g_ticks - v->ticks;
    v->clock_ms += elapsed; /* BIOS/DOS wall time also runs while parked */
    /* fx-16: a VM parked at its full-screen checkpoint (the switch, or a
     * background full-screen VM suspended by its settings) is a suspended
     * VM: VPICD simulates no interrupt into it (Win95 DDK,
     * VPICD_Set_Int_Request) and its devices do not advance. Before, the
     * PIT and the SB16 DSP kept running for the whole switch (T23 trial
     * e831e685: parked=808 ms, merged=102, underruns=94): the unrefilled
     * auto-init buffer replayed as a buzz and the game resumed 0.9 s later
     * with its timer ticks merged away. Parked time is discarded. */
    if (v->fullscreen_parked && elapsed) {
        v->parked_ms += elapsed;
        v->ticks = g_ticks;
        elapsed = 0;
    }
    v->perf.if_samples_ms += elapsed;
    if (!v86_vif(&v->monitor)) {
        v->perf.if_clear_ms += elapsed;
        if (!dosvm_in_irq(v)) v->perf.if_outside_ms += elapsed;
    }
    dosvm_pool_irq_sample(v, elapsed);
    v->ticks = g_ticks;
    uint64_t begin = dosvm_perf_clock();
    if (g_tsc_per_ms) dosvm_pit_sync(v);
    else if (elapsed) dosvm_pit_advance(v, elapsed);
    dosvm_bios_clock(v);
    irq_release(v, g_tsc_per_ms != 0); /* fx-duke3dperf round 2: synced just above */
    uint64_t audio = dosvm_perf_clock();
    bool pending = dosvm_audio_advance(v, elapsed);
    uint64_t end = dosvm_perf_clock();
    if (elapsed) v->perf.ticks++;
    v->perf.audio_cycles += end - audio;
    v->perf.timer_cycles += end - begin;
    if (audio_vm_kick && (v->audio.q.seg_count || v->audio.q.event_count)) audio_vm_kick();
    dosvm_present_checkpoint(v);
    return pending;
}
/* The provider owns per-VM write-behind scheduling as well as its gate.
 * Keep slot-lifetime validation here; host fixtures exercise the same worker. */
void dosvm_disk_poll(void)
{
    if (!slots) return;
    for (unsigned i=0;i<DOSVM_LIMIT;i++)
        if (dosvm_valid(slots[i].info.key)) dosvm_disk_poll_one(&slots[i]);
}
/* PIT top half (task.c sched_tick, IF clear). fx-9: no VM state advances
 * here. Per started VM it samples which task the tick interrupted while the
 * SB16 entry is pending (the cadence record's descheduled/if_clear/parked
 * milliseconds; R1/D1: host-ready wait recorded apart from guest IF), then
 * wakes the vm-clock task in O(1). From f0-46 to fx-9 this ran on the
 * shared worker, where g_current was always the worker: every pending
 * millisecond read as descheduled and if_clear could never count. */
void dosvm_tick(void)
{
    if (!slots) return;
    unsigned started = 0;
    struct dosvm *own = 0;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct dosvm *v = &slots[i];
        if (!v->started || !dosvm_valid(v->info.key)) continue;
        dosvm_audio_sample(v, g_current == v->task);
        dosvm_disk_tick_one(v);
        if (g_current == v->task) own = v;
        started++;
    }
    /* fx-t34-dos: the tick interrupted the only started VM's own worker
     * (guest code or its monitor). That worker runs the clock turn at its
     * exit boundary (dosvm_trap, dosvm_clock_inline), as Windows 9x runs a
     * VM's VTD/VPICD timer work in that VM's context: no switch to the
     * vm-clock task and back on every tick (T23 img34 play: vm-clock 46
     * permille, its turn 13+7 us a tick, the rest dispatch). A turn still
     * pending from the previous tick, another VM, or another task on the
     * CPU keep the vm-clock wake, so the clock never waits more than one
     * tick for the worker. */
    if (started == 1 && own && !own->clock_inline_off && !__atomic_load_n(&own->clock_inline, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&own->clock_inline, true, __ATOMIC_RELEASE);
        own->clock_inline_ticks++;
        return;
    }
    for (unsigned i = 0; started && i < DOSVM_LIMIT; i++)
        if (slots[i].started && dosvm_valid(slots[i].info.key)) slots[i].clock_signal_ticks++;
    if (started) dosvm_clock_signal();
}
/* fx-t34-dos: the worker's own clock turn for the tick that interrupted it
 * (dosvm_tick). Thread context, IF enabled, no pool hold: the same state
 * the vm-clock task's service runs in. */
static void dosvm_clock_inline(struct dosvm *v)
{
    if (!__atomic_exchange_n(&v->clock_inline, false, __ATOMIC_ACQ_REL)) return;
    dosvm_clock_service_slot((unsigned)(v - slots));
}
const uint16_t *dosvm_text(const struct dosvm *v, unsigned *cursor)
{
    dosvm_read((struct dosvm *)v, 0xB8000, (void *)v->text, sizeof(v->text));
    dosvm_mouse_text((struct dosvm *)v);
    uint16_t pos = 0;
    dosvm_read((struct dosvm *)v, 0x450, &pos, 2);
    if (cursor) *cursor = v->mouse.visible >= 0 && v->mouse.text_type == 1 && v->mouse.x < 640 && v->mouse.y < 200 ?
        (unsigned)(v->mouse.y / 8) * 80 + v->mouse.x / 8 : (unsigned)(pos >> 8) * 80 + (pos & 255);
    return v->text;
}
int dosvm_port_register(struct dosvm_key key, uint16_t first, uint16_t last,
                        dosvm_port_handler handler, void *arg)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!v || !dosvm_valid(key) || first > last || !handler) return -EINVAL;
    /* These fixed ranges belong to the core. */
    static const uint16_t reserved[][2] = {{0x20,0x21},
        {0x70,0x71},{0x92,0x92},{0xA0,0xA1},{DOSVM_RECORD_PORT,DOSVM_CONTROL_PORT},
        {DOSVM_FAULT_PORT,DOSVM_FAULT_PORT}};
    for (unsigned i = 0; i < ARRAY_SIZE(reserved); i++)
        if (first <= reserved[i][1] && last >= reserved[i][0]) return -16;
    unsigned slot = DOSVM_PORTS;
    for (unsigned i = 0; i < DOSVM_PORTS; i++) {
        if (!v->ports[i].handler) { slot = i; continue; }
        if (first <= v->ports[i].last && last >= v->ports[i].first) return -16;
    }
    if (slot == DOSVM_PORTS) return -ENOSPC;
    v->ports[slot].first = first; v->ports[slot].last = last;
    v->ports[slot].arg = arg; v->ports[slot].handler = handler;
    if (first==0x40 && last>=0x43 && handler==dosvm_pit_port) v->port_hint[0]=(uint8_t)slot;
    if (first==0x388 && last>=0x389 && handler==dosvm_audio_port) v->port_hint[3]=(uint8_t)slot;
    return 0;
}
int dosvm_port_unregister(struct dosvm_key key, uint16_t first)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!v || !dosvm_valid(key)) return -EINVAL;
    for (unsigned i = 0; i < DOSVM_PORTS; i++) if (v->ports[i].handler && v->ports[i].first == first) {
        memset(&v->ports[i], 0, sizeof(v->ports[i])); return 0;
    }
    return -EINVAL;
}

/* Trusted window transport hook. No native syscall or VM-id authority is
 * granted here; f3-02 supplies the owner-bound adapter. */
bool dosvm_input_focus(struct dosvm_key key, bool focused)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!v || !dosvm_valid(key)) return false;
    uint32_t flags = irq_save();
    struct dosvm *previous = dosvm_lookup(input_focus), *lost = 0;
    if (focused && previous && previous != v && dosvm_valid(input_focus)) {
        task_input_withdraw(previous->task);
        dosvm_input_release(previous, DOSVM_RELEASE_FOCUS);
        previous->pointer_known = false;
        previous->mouse_captured = false;
        if (previous->fullscreen_pause && !previous->fullscreen) previous->fullscreen_suspended=true;
        lost = previous;
    }
    v->window_input = true;
    bool resumed = focused && v->fullscreen_suspended;
    if (focused) {
        input_focus = key;
        if (previous != v) {
            v->pointer_known = false; v->mouse_captured=false;
            /* fx-stuckfire r2: the window input returns with the physical
             * shift state (VKD); a full-screen VM got it from the hook. */
            if (!dosvm_fullscreen_active(key)) dosvm_input_shift_sync(v);
        }
        v->fullscreen_suspended=false;
    }
    else if (input_focus.id == key.id && input_focus.generation == key.generation) {
        task_input_withdraw(v->task);
        dosvm_input_release(v, DOSVM_RELEASE_FOCUS);
        v->pointer_known = false; input_focus = (struct dosvm_key){0};
        v->mouse_captured = false;
        if (v->fullscreen_pause && !v->fullscreen) v->fullscreen_suspended=true;
        lost = v;
    }
    if (resumed) kwait_wake_all(&v->wake); /* fx-22: a parked VM blocks on it */
    if (previous && previous != v) dosvm_client_priority(previous);
    dosvm_client_priority(v);
    g_need_resched = true;
    irq_restore(flags);
    /* fx-stuckfire r2: the session's input record up to this focus loss. */
    if (lost) dosvm_input_audit_checkpoint(lost, DOSVM_RELEASE_FOCUS);
    return true;
}
struct dosvm_key dosvm_focused_key(void) { return input_focus; }
static bool window_key_held(const struct dosvm *v, unsigned code)
{ return v->kbd.held[code >> 3] & (1u << (code & 7)); }
static void window_mouse_release(struct dosvm *v)
{
    v->mouse_captured=false;
    v->pointer_known=false;
    v->input_audit.forcing=true;
    dosvm_mouse_event(v,0,0,0);
    v->input_audit.forcing=false;
}
/* fx-stuckfire: an event the desktop routed (it carries the kernel input
 * queue's source, sequence and time, or the desktop's own time for an edge
 * its shell held back) rather than one the DOS Box program typed itself
 * (autorun, paste: a zeroed command record). */
static bool window_event_relayed(const struct ciuki_input_event *e)
{ return e->source || e->sequence || e->monotonic_ns; }
bool dosvm_input_event(struct dosvm_key key, const struct ciuki_input_event *e)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!e || !v || !dosvm_valid(key) || !v->window_input ||
        input_focus.id != key.id || input_focus.generation != key.generation) {
        /* A focus change released the VM's buttons first; a refused release
         * of a button still held would be a stuck button (counted). */
        if (e && v && e->type == CIUKI_INPUT_BUTTON && !e->value && e->code >= 1 && e->code <= 3 &&
            (v->mouse.buttons & (1u << (e->code - 1)))) v->input_audit.refused[e->code - 1]++;
        return false;
    }
    uint32_t flags = irq_save(); bool ok = true;
    /* fx-stuckfire: a full-screen VM takes every physical event from the
     * merged input queue, in order, before the desktop sees it
     * (dosvm_fullscreen_input). The hook gives the desktop Ctrl and Alt
     * edges as well (its shortcut state) and a RESYNC, and the desktop's
     * focused DOS Box forwarded them here again: a Ctrl tap's late copy
     * pressed Ctrl (Duke Nukem 3D's Fire) a second time after the real
     * release, and a copy whose release came late or never left it held.
     * While the hook owns the VM's input, desktop copies are not applied;
     * the DOS Box program's own keys (autorun, paste) still are. */
    if (dosvm_fullscreen_active(key) && window_event_relayed(e)) {
        v->input_audit.relay_ignored++;
        irq_restore(flags);
        return true;
    }
    /* fx-stuckfire r2: a re-synchronised modifier whose physical release
     * the desktop kept ends before this later event. */
    if (e->source) dosvm_input_shift_settle(v, e->sequence);
    switch (e->type) {
    case CIUKI_INPUT_KEY:
        ok = dosvm_kbd_event(v, e->code, e->value);
        if (ok && e->value && !v->fullscreen) {
            bool alt=window_key_held(v,0x38) || window_key_held(v,0x138);
            bool ctrl=window_key_held(v,0x1D) || window_key_held(v,0x11D);
            if (alt && (ctrl || e->code==0x0F)) window_mouse_release(v);
        }
        break;
    case CIUKI_INPUT_TEXT: break; /* KEY already supplies the guest keyboard */
    case CIUKI_INPUT_WHEEL:
        if (e->value<-127 || e->value>127) { ok=false; break; }
        if (v->mouse_captured || v->fullscreen) dosvm_mouse_wheel(v,-e->value);
        break;
    case CIUKI_INPUT_MOTION:
        if (v->pointer_known && (v->mouse_captured || v->fullscreen)) {
            int64_t dx = (int64_t)e->value - v->input_x, dy = (int64_t)e->value2 - v->input_y;
            if (dx < INT32_MIN || dx > INT32_MAX || dy < INT32_MIN || dy > INT32_MAX) { ok = false; break; }
            dosvm_mouse_event(v, dx, dy, v->mouse.buttons);
        }
        if (v->mouse_captured || v->fullscreen) dosvm_mouse_absolute(v,e->value,e->value2);
        v->input_x = e->value; v->input_y = e->value2; v->pointer_known = true; break;
    case CIUKI_INPUT_BUTTON:
        if (e->code < 1 || e->code > 3 || (e->value != 0 && e->value != 1)) { ok = false; break; }
        if (!v->mouse_captured && !v->fullscreen) {
            /* fx-stuckfire: a release always reaches a button the VM holds. */
            if (!e->value && (v->mouse.buttons & (1u << (e->code - 1)))) {
                dosvm_mouse_event(v, 0, 0, v->mouse.buttons & ~(1u << (e->code - 1)));
                break;
            }
            if (!e->value || !v->pointer_known || v->input_x<0 || v->input_y<0 ||
                (unsigned)v->input_x>=DOSVM_VIDEO_WIDTH || (unsigned)v->input_y>=DOSVM_VIDEO_HEIGHT) break;
            v->mouse_captured=true;
            dosvm_mouse_absolute(v,v->input_x,v->input_y);
        }
        dosvm_mouse_event(v, 0, 0, e->value ? v->mouse.buttons | (1u << (e->code - 1)) :
                         v->mouse.buttons & ~(1u << (e->code - 1))); break;
    case CIUKI_INPUT_RESYNC:
        dosvm_input_release(v, DOSVM_RELEASE_RESYNC);
        dosvm_input_shift_sync(v);   /* fx-stuckfire r2: the VM keeps the input */
        v->mouse_captured = false; v->pointer_known = false; break;
    default: ok = false;
    }
    if (ok && e->type != CIUKI_INPUT_TEXT) dosvm_idle_wake(v);
    irq_restore(flags);
    return ok;
}
bool dosvm_device_info(struct dosvm_key key, struct dosvm_device_info *out)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!out || !v || !dosvm_valid(key)) return false;
    uint32_t flags = irq_save(); memset(out, 0, sizeof(*out));
    out->host_ticks = v->clock_ms; out->pit_clocks = v->pit.clocks; out->pit_edges = v->pit.edges;
    out->pit_dropped_ticks = v->pit.dropped_ticks; out->key_overflows = v->kbd.overflows;
    out->queued_bytes = v->kbd.count; out->buttons = v->mouse.buttons;
    for (unsigned i = 0; i < sizeof(v->kbd.held); i++)
        for (unsigned bit = 0; bit < 8; bit++) out->held_keys += !!(v->kbd.held[i] & (1u << bit));
    for (unsigned i = 0; i < 2; i++) {
        out->irr[i] = v->monitor.pic[i].irr; out->isr[i] = v->monitor.pic[i].isr; out->imr[i] = v->monitor.pic[i].imr;
        out->pic_base[i] = v->monitor.pic[i].base;
    }
    out->last_vector = v->monitor.stats.last_vector;
    for (unsigned i = 0; i < 16; i++) { out->delivered[i] = v->monitor.stats.delivered[i];
    }
    irq_restore(flags); return true;
}

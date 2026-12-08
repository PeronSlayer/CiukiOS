/* Private implementation shared by the three F3-00 components.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOSVM_INTERNAL_H
#define CIUKI_DOSVM_INTERNAL_H
#include <ciuki/dosvm.h>
#include <ciuki/display_driver.h>
#include <ciuki/task.h>
#include <ciuki/storage.h>
#include <ciuki/sync.h>
#include "dosvm_devices.h"
#include "dosvm_caret.h"
#include "dosvm_lpt.h"
#include "virtual_vga_bios.h"
#include "vga_hardware.h" /* fx-egavideo round 2: struct vga_written */
#include "dosvm_audio_state.h"
#include "dos_save_store.h"
#include "dos_identity.h"
#include "dosvm_floppy.h"
#include "dosvm_uart.h"
#include "dosvm_area.h"
#include <ciuki/dos_video_modes.h>
int dosvm_game_remove_reserve(unsigned game);
void dosvm_game_remove_release(unsigned game);
int dosvm_game_program(unsigned game, bool remove, uint32_t *size);
/* The same check naming the failed step and the FAT mount diagnostic
 * (static strings) for the launch refusal record (fx-4). */
int dosvm_game_program_checked(unsigned game, bool remove, uint32_t *size,
                               const char **step, const char **detail);
struct ciuki_dosvm_command;
int dosvm_game_data(unsigned game,unsigned op,struct ciuki_dosvm_command *,const struct dos_identity *);
#define DOSVM_PAGES 272u
#define DOSVM_SECTORS 262144u /* Base recipe default, never a runtime I/O bound */
/* Managed FAT16 boot media retain the qualified 16/63 CHS translation. */
#define DOSVM_MAX_SECTORS (1024u * 16u * 63u)
#define DOSVM_OVERLAY_SECTORS 1024u
void dosvm_client_priority(struct dosvm *);
/* A base image may stop before the geometry's end (owner decision
 * 2026-10-12, the bundled shareware games disk): trailing all-zero sectors
 * are cut by scripts/build_games_disk.py and read back as zeros. It must
 * still hold the boot sector, loader area, both FATs and the root directory
 * of the private FAT16 geometry (scripts/build_dos_image.py DATA_LBA). */
#define DOSVM_BASE_MIN_SECTORS 361u
/* Integrated legacy frontends need 23 disjoint ranges: four core, five
 * audio/DMA, joystick, three FDC, three LPT, four COM, two VGA and one NIC.
 * Eight extra descriptors occupy existing page-alignment padding (96 bytes
 * on i686); the VM allocation, memory quotas and number of VMs are unchanged. */
#define DOSVM_PORTS 27u
_Static_assert(DOSVM_PORTS >= 27, "integrated peripheral port ranges including NE2000 and ECP");
/* f3-02 presenter: fixed 640x480 XRGB window surface, integer scale only.
 * Graphics follows completion writes or the guest's programmed refresh;
 * unchanged pages do not trigger harvest. */
#define DOSVM_VIDEO_WIDTH 640u
#define DOSVM_VIDEO_HEIGHT 480u
#define DOSVM_VIDEO_BAND 8u
#define DOSVM_CURSOR_TICKS 250u
#define DOSVM_BLINK_TICKS 500u
/* fx-doswin3: a guest that changed its CRTC start address within its flip
 * hold (twice its last flip gap, at least one refresh, at most this many ms;
 * dosvm_vga.c flip_hold_ms) is page flipping; its presenter wakes on the
 * displayed page (flip, display registers, palette), not on every
 * back-buffer store. 50 ms: Windows 9x's default WindowUpdateTime. */
#define DOSVM_FLIP_HOLD_MS 50u
/* fx-doswin3: the longest a woken presenter may be run ahead of its
 * focused VM (dosvm_task_present) before it has run. */
#define DOSVM_PRESENT_DISPATCH_MS 20u
#define DOSVM_HEARTBEAT_TICKS 2000u
#define DOSVM_HEARTBEAT_LIMIT 60u
#define DOSVM_PIC_STALL_TICKS 1000u
#define DOSVM_PIC_STALL_LIMIT 32u
#define DOSVM_IDLE_POLLS 8u
#define DOSVM_IDLE_WINDOW 10u
enum dosvm_idle_reason { DOSVM_IDLE_2F, DOSVM_IDLE_28, DOSVM_IDLE_16, DOSVM_IDLE_HLT, DOSVM_IDLE_REASONS };
/* f3-61: the end of a full-screen session. A hotkey (Alt+Enter/Alt+Tab) and a
 * guest mode change are ordinary; the others leave the VM running in its
 * window with a message, except STOPPING, where the VM itself stopped. */
enum dosvm_fullscreen_cause {
    DOSVM_FS_NONE, DOSVM_FS_HOTKEY, DOSVM_FS_BACKGROUND, DOSVM_FS_MODE_CHANGE, DOSVM_FS_PRESENT_ERROR,
    DOSVM_FS_STOPPING, DOSVM_FS_FIRST_FRAME_TIMEOUT, DOSVM_FS_PROGRESS_TIMEOUT, DOSVM_FS_OWNER_LOST,
    DOSVM_FS_REQUEST, DOSVM_FS_CAUSES
};
#include "dosvm_memory.h"
#include "dpmi_internal.h"
#include "dos_conformance_fixture.h"
void rec_sequence_ledger(const char *) __attribute__((weak));
void rec_dos_trace(const char *,const char *) __attribute__((weak));
void dosvm_file_trace_close(struct dosvm *,unsigned);
enum dosvm_trace_kind { DOSVM_TRACE_VECTOR, DOSVM_TRACE_PIT, DOSVM_TRACE_IRQ0,
    DOSVM_TRACE_DB_PM, DOSVM_TRACE_DB_RM, DOSVM_TRACE_FLAGS, DOSVM_TRACE_TIMER,
    DOSVM_TRACE_FAULT, DOSVM_TRACE_COUNT };
enum dosvm_perf_cause {
    DOSVM_COST_RM_INT, DOSVM_COST_RM_IRET, DOSVM_COST_RM_FLAGS,
    DOSVM_COST_PM_INT, DOSVM_COST_PM_FLAGS, DOSVM_COST_SWITCH,
    DOSVM_COST_VGA_IO, DOSVM_COST_VGA_PF, DOSVM_COST_PIT_PIC,
    DOSVM_COST_KBD, DOSVM_COST_IO, DOSVM_COST_DB, DOSVM_COST_TIMER,
    DOSVM_COST_OTHER, DOSVM_COST_RM_PUSHF, DOSVM_COST_RM_POPF,
    DOSVM_COST_RM_CLI, DOSVM_COST_RM_STI, DOSVM_COST_RM_HLT,
    DOSVM_COST_PM_HLT, DOSVM_COST_DPMI, DOSVM_COST_HOST_IRQ, DOSVM_COST_COUNT
};
#define DOSVM_PERF_INTERVAL 5000u
#define DOSVM_SERIAL_INTERVAL 2000u
/* fx-t23logs D2 (lead decision 2026-11-22): outside evidence collection
 * (rec_active(): a selected run that has begun) a VM's five-second banks are
 * published for its first DOSVM_PERF_LOG_FIRST windows and then one window a
 * minute, its two-second "[dosvm] perf" rows likewise. Trial upd12n boot 58:
 * about 50 rows per 5 s per VM, 43 % of a DOS session's boot-log bytes, and
 * the 2.6 MiB ring held 13 minutes of play. Calibrations and the
 * conformance battery select a run and keep every window. fx-accdos: the
 * cadence is the boot log's only; the serial wire gets every 2 s row (the
 * acceptance suite boots as a normal PC, without a selected run, and waits
 * on those rows), see klog_wire. */
#define DOSVM_PERF_LOG_FIRST 4u
#define DOSVM_PERF_LOG_EVERY 12u
#define DOSVM_SERIAL_LOG_FIRST 10u
#define DOSVM_SERIAL_LOG_EVERY 30u
#define DOSVM_PERF_TOP 5u
#define DOSVM_PERF_PORTS 256u
#define DOSVM_SERIAL_VECTORS 32u
enum dosvm_if_path { DOSVM_IF_TRAMPOLINE, DOSVM_IF_STI, DOSVM_IF_IRET,
    DOSVM_IF_POPF, DOSVM_IF_API, DOSVM_IF_FORCED, DOSVM_IF_PATHS };
struct dosvm_isr_cost {
    uint64_t us, ms;
    uint32_t count, max_us, max_ms, bins[8];
    uint8_t vector;
};
struct dosvm_hot_cost {
    uint64_t cycles;
    uint32_t count;
    uint16_t id;
    uint16_t ax; /* vectors: AX of the window's latest call (padding otherwise) */
};
enum dosvm_vga_reg { DOSVM_VGA_SR_INDEX, DOSVM_VGA_SR_MASK, DOSVM_VGA_SR_OTHER,
    DOSVM_VGA_GC_INDEX, DOSVM_VGA_GC_READ, DOSVM_VGA_GC_MODE, DOSVM_VGA_GC_OTHER,
    DOSVM_VGA_CRTC, DOSVM_VGA_DAC, DOSVM_VGA_OTHER, DOSVM_VGA_REGS };
/* fx-oplpoll: exits that retired an OPL status-read run, the reads they
 * retired without an exit, and the instructions (reads included);
 * fx-wc2-pmflags: the OPL index/data writes retired in the same runs. */
struct dosvm_oplpoll_count { uint32_t runs, reads, insns, writes; };
/* fx-wc2-ems: LIM EMS 4.0 work (dosvm_ems.c), cumulative per VM. calls:
 * every INT 67h function served; rm/pm/call: those answered by the monitor
 * at the first trap of a V86 INT 67h, of a PM INT 67h and of DPMI
 * 0300h/0302h (no reflection, no ROM stub exit); the rest came through the
 * F100:0000 stub (a hooked vector, Alter Page Map and Jump/Call). maps:
 * functions that changed the mapping request; windows/ptes: 16 KiB windows
 * and 4 KiB page-table entries rewritten; same: windows a request named
 * with the mapping they already had (no PTE write, no INVLPG); moves and
 * move_bytes: Function 23 (57h) copies; cycles: TSC in the service. */
struct dosvm_ems_count {
    uint32_t calls, rm, pm, call, maps, windows, ptes, same, moves;
    uint64_t move_bytes, cycles;
};
/* Retired software PM flag instructions and guarded hardware windows.
 * Returns and GP entries are observations, never avoided-exit counts. */
enum dosvm_pvi_refusal {
    DOSVM_PVI_CONFIG, DOSVM_PVI_STATE, DOSVM_PVI_IF_ON, DOSVM_PVI_PENDING,
    DOSVM_PVI_RECOVERY, DOSVM_PVI_OWNERSHIP, DOSVM_PVI_PREFIX,
    DOSVM_PVI_NONRESIDENT, DOSVM_PVI_NO_STI, DOSVM_PVI_SS_LOAD,
    DOSVM_PVI_RESTORE, DOSVM_PVI_LENGTH, DOSVM_PVI_NO_CLI, DOSVM_PVI_REFUSALS
};
/* fx-claude-exitcost: why a #GP exit left the lean/trap-entry routes for
 * the ordinary tail (T23 img25: lean=0 fast=0 in every window of Duke
 * Nukem 3D, every exit on the 15 us ordinary tail, no record said why).
 * One count per refused decision, at the first failing predicate. */
enum dosvm_lean_refusal {
    DOSVM_LEAN_STATE,      /* stopping, DOS not ready, HLT */
    DOSVM_LEAN_HOLD,       /* full-screen hold or suspension */
    DOSVM_LEAN_IDLE,       /* an idle poll record is open */
    DOSVM_LEAN_NETWORK,    /* IPX/NE2000 attached */
    DOSVM_LEAN_SB_IRQ,     /* Sound Blaster IRQ entry pending */
    DOSVM_LEAN_RESCHED,    /* g_need_resched */
    DOSVM_LEAN_DPMI,       /* dpmi_lean_eligible: obligation, seed, tracker */
    DOSVM_LEAN_MOUSE,      /* mouse callback pending */
    DOSVM_LEAN_SHADOW,     /* STI/MOV SS shadow or TF */
    DOSVM_LEAN_PENDING,    /* lean_quiet: a virtual IRQ became pending */
    DOSVM_LEAN_DMA,        /* lean_quiet: DMA pins to settle */
    DOSVM_LEAN_RETURN,     /* lean_quiet: an interrupted context's return point */
    DOSVM_LEAN_FRAME,      /* lean_quiet: EXEC/launch frame reached */
    DOSVM_LEAN_DECODE,     /* segment, client code page or service not decodable/applicable */
    DOSVM_LEAN_ERROR,      /* device error or frame fault on the retired instruction */
    DOSVM_LEAN_REFUSALS
};
/* Ledger semantics (vm_perf_lean): checks counts each exit once when it is
 * a route candidate (a decoded hot port access, a PM CLI/STI, an offered
 * register-only PM INT service, or a decode failure of one); a candidate
 * that ends on the ordinary tail is attributed to exactly one reason, the
 * one that refused last (route_reason, committed in dosvm_trap); lean
 * counts the lean route only and fast the trap-entry route, disjoint, so
 * checks == lean + fast + refused for every window. Burst-boundary checks
 * inside one exit (opl_poll_quiet) count nothing. */
struct dosvm_pm_flags_count {
    uint32_t cli, sti, cli_off, cli_armed, pvi_returns, pvi_gp;
    /* One outcome per PM return decision, not per retired instruction. */
    uint32_t pvi_checks, pvi_refused[DOSVM_PVI_REFUSALS];
    /* fx-claude-exitcost: lean/trap-entry decisions (both modes). */
    uint32_t lean_checks, lean_refused[DOSVM_LEAN_REFUSALS];
};
struct dosvm_perf_sample {
    uint32_t vga_mode; /* low 16: VBE mode (0: VGA), bit 16: fullscreen at snapshot */
    uint32_t return_hits, return_segmented, return_fallbacks;
    uint32_t return_armed, return_expired, return_reacquired;
    uint32_t ms, frames, flips, harvests, pages, trapped, converted, rows, present_rate;
    uint32_t exits[6], irqs[16];
    uint64_t guest_us, monitor_us, present_us, harvest_us, log_us, edges, insn[V86_INSNS];
    uint32_t cost_count[DOSVM_COST_COUNT], batched, lean_exits, dac_batched, dac_counted, linear_direct;
    uint32_t fast_exits;            /* fx-doomwin: plane selects retired at trap entry */
    /* PM flags/time/mouse; VME returns/IF minimum/VIP GP; fx-dosvideo:
     * time/mouse calls the entry route refused at a gate that has no lean
     * refusal reason: [6] the PM vector names a host offset that is not its
     * default handler, or a stale client handler, [7] instruction form
     * (prefix, opcode, immediate), [8] frame state at trap entry.
     * fx-dosarea: [9] INT 21h/1Ah/33h delivered at trap entry to the
     * client's own protected-mode handler (DOS/4GW's INT 21h hook). */
    uint32_t control_fast[10];
    struct dosvm_pm_flags_count pm_flags;
    struct dosvm_oplpoll_count oplpoll; /* fx-oplpoll: window deltas */
    uint64_t cost_us[DOSVM_COST_COUNT];
    uint32_t idle_blocks, idle_reasons, idle_count[DOSVM_IDLE_REASONS], busy_permille;
    uint32_t port_remaps, burst_insn, latch_read_windows;
    uint64_t remap_us;
    uint32_t port_count[DOSVM_VGA_REGS], port_exits[DOSVM_VGA_REGS];
    uint64_t port_us[DOSVM_VGA_REGS], port_exit_us[DOSVM_VGA_REGS];
    struct dosvm_hot_cost top_port[DOSVM_PERF_TOP], top_vector[DOSVM_PERF_TOP];
    uint32_t port_overflow, ticks;
    uint64_t timer_us, audio_us;
    /* t23-dosperf: presenter samples, VIDEO wakes and their dispatch delay. */
    uint32_t present_samples, present_waits;
    uint64_t present_wait_us, present_wait_max_us;
};
/* Raw cumulative scalars captured with the interval tables detached. Only
 * the reporter reads this bank; producers use the other bank after IF restore. */
struct dosvm_perf_raw {
    uint32_t vga_mode;
    uint32_t present_rate;
    uint32_t return_hits, return_segmented, return_fallbacks;
    uint32_t return_armed, return_expired, return_reacquired;
    uint32_t ms, frames, starts, harvests, direct_pages, trapped_bytes, converted_bytes, rows;
    uint32_t port_remaps, burst_insn, latch_read_windows, batched, port_overflow, ticks;
    uint32_t lean_exits, dac_batched, dac_counted, linear_direct, fast_exits;
    uint32_t control_fast[10];
    struct dosvm_pm_flags_count pm_flags;
    struct dosvm_oplpoll_count oplpoll;  /* read after the IRQ-off capture */
    uint32_t present_samples, present_waits;
    uint64_t present_wait_cycles, present_wait_max_cycles;
    uint32_t exits[6], irqs[16], cost_count[DOSVM_COST_COUNT];
    uint32_t port_count[DOSVM_VGA_REGS], port_exits[DOSVM_VGA_REGS];
    uint32_t idle_blocks, idle_count[DOSVM_IDLE_REASONS];
    uint64_t guest_cycles, monitor_cycles, present_cycles, harvest_cycles, log_cycles, edges;
    uint64_t remap_cycles, timer_cycles, audio_cycles, insn[V86_INSNS];
    uint64_t cost_cycles[DOSVM_COST_COUNT];
    uint64_t port_cycles[DOSVM_VGA_REGS], port_exit_cycles[DOSVM_VGA_REGS];
};
/* Interval-local disk counters; regions are exact over the private geometry. */
struct dosvm_disk_cost {
    uint64_t bytes;
    uint32_t reads, writes, hits, misses, regions, latency[5];
    uint8_t touched[DOSVM_MAX_SECTORS / 128u / 8u]; /* one bit per 64 KiB */
};
struct dosvm_memory_cost {
    uint32_t queries, first_largest, first_total, largest, total;
    uint32_t allocations, requested, after_largest, after_total;
};
/* fx-exitcost: where a sampled exit's monitor time goes. entry: the trap
 * boundary stamp to the dispatch (frame copy, IF restore; for a host IRQ
 * exit, the kernel's interrupt handler); dispatch: decoding, emulation and
 * bursts outside the device handlers; handler: inside port handlers; tail:
 * the ordinary path after the instruction (virtual IRQ delivery,
 * checkpoints, preemption point, reports); return: the IF-clear return
 * (PIT sync, last delivery, frame restore). One exit in DOSVM_PHASE_EVERY,
 * routes: trap entry (dosvm_trap_fast), lean, ordinary. */
enum dosvm_exit_phase { DOSVM_PH_ENTRY, DOSVM_PH_DISPATCH, DOSVM_PH_HANDLER,
    DOSVM_PH_TAIL, DOSVM_PH_RETURN, DOSVM_PHASES };
enum dosvm_exit_route { DOSVM_ROUTE_FAST, DOSVM_ROUTE_LEAN, DOSVM_ROUTE_ORDINARY, DOSVM_ROUTES };
#define DOSVM_PHASE_EVERY 8u
#define DOSVM_PHASE_ROWS 3u
struct dosvm_phase_cost {
    uint32_t exits[DOSVM_ROUTES];
    uint64_t cycles[DOSVM_PHASES];
};
struct dosvm_perf_interval {
    struct dosvm_perf_raw raw;
    struct dosvm_disk_cost disk;
    struct dosvm_hot_cost ports[DOSVM_PERF_PORTS], vectors[3][256];
    struct dosvm_phase_cost phase[DOSVM_COST_COUNT]; /* fx-exitcost: sampled exits by cause */
};
struct dosvm_vector_cost {
    uint64_t cycles, max_cycles;
    uint32_t count;
    uint16_t ax;
};
#define DOSVM_READ_SECTORS 128u
#define DOSVM_READ_BLOCKS 256u /* at most 16 MiB, sized to the base image */
#define DOSVM_READ_FALLBACK_BLOCKS 32u
#define DOSVM_READ_PAGES (DOSVM_READ_SECTORS * 512u / PAGE_SIZE)
struct dos_file;
struct dos_file_ops;
struct vm_cache_block;
struct dos_file_volume;
struct dos_unified;
#include <ciuki/joystick.h>
struct dosvm_irq_delivery {
    uint32_t hist[4];
    uint32_t over_2ms;
};
/* fx-bc-dos3: page-level PIF "Protected" (dosvm_protect.inc). The pages
 * that lie wholly inside the DOS system ranges the DFV2 final bind records
 * (kernel data, kernel text, CIUKIDF) are read-only for ring-3 guest code
 * while application code runs. system[] is the code allowed to write them
 * (the kernel image below the first MCB and the DOS-owned "SD" arena
 * blocks, where FreeDOS loads DEVICE= drivers); a write fault from there
 * opens the pages, a write fault from anywhere else is a violation. */
#define DOSVM_WP_SPANS 8u
#define DOSVM_WP_RANGES 3u
enum dosvm_wp_class { DOSVM_WP_APP, DOSVM_WP_SYSTEM, DOSVM_WP_NEUTRAL };
enum dosvm_wp_state { DOSVM_WP_CLOSED, DOSVM_WP_DATA, DOSVM_WP_ALL };
struct dosvm_wp_span { uint32_t first, end; };
struct dosvm_wp_map {
    struct dosvm_wp_span system[DOSVM_WP_SPANS];
    struct dosvm_wp_span range[DOSVM_WP_RANGES];
    struct dosvm_wp_span stack;          /* the kernel's stack segment (DGROUP): code on it is system */
    bool text[DOSVM_WP_RANGES];          /* text ranges stay closed until a system write */
    const char *name[DOSVM_WP_RANGES];   /* static structure names for the record */
    unsigned systems, ranges;
};
/* fx-kfix-r7 (review P2-1): application return points of the DOS calls in
 * progress (a far RET, e.g. INT 25h/26h, does not trap like IRET). */
#define DOSVM_WP_RETURNS 8u
struct dosvm_wp {
    bool armed;
    uint8_t state;                       /* enum dosvm_wp_state */
    uint32_t page[8], data[8];           /* protected low pages; the subset opened on DOS entry */
    unsigned pages, data_pages;
    struct dosvm_wp_map map;
    uint32_t opens, closes, system_faults, violations;
    uint32_t last_code, last_store;      /* the latest system write fault: CS:IP and CR2, linear */
    /* Linear CS*16+IP (unwrapped, as the CPU's breakpoint compares) the
     * application resumes at after each DOS call it entered, oldest first.
     * While the pages are open the newest one is an instruction breakpoint
     * (bp_linear in debug slot bp_slot, bp_dr7 its enable bit; 0 none),
     * loaded beside the DPMI client's watchpoints by dpmi_reload_debug. */
    uint32_t ret[DOSVM_WP_RETURNS];
    uint8_t returns, bp_slot;
    /* fx-kfix2 (review P2-3): the return point of the latest DOS vector INT
     * (20h-2Fh) trapped from application code, whatever handler the IVT
     * names (a TSR hook chaining with PUSHF/CALL FAR is no DOS entry). The
     * next opening of the pages for system code (a DOS entry or a system
     * write fault) commits it to ret[] when no entry recorded it; ret_fault
     * marks such records (bit i: ret[i]): a return to application code
     * elsewhere while the pages are open hands the newest back here. */
    uint32_t int_ret;
    uint8_t ret_fault;
    uint32_t bp_linear, bp_dr7;
    uint32_t return_hits, return_dropped, return_unarmed;
    uint32_t refused;                    /* VMM-served writes refused (dosvm_user_buffer) */
};
/* fx-dosvideo round 2: the stutter records of a 5 s window (dosvm_perf.inc
 * perf_cadence_live). Producers write the active bank with IF clear; the
 * reporter detaches it by flipping cad.bank (f3-31: no clear, copy or
 * division with IF clear) and reads and clears it with IF set. Cycle sums
 * and maxima on the TSC; histogram bins in the record's order. */
#define DOSVM_CAD_BINS 5u
struct dosvm_cad_hist {
    uint32_t count, bins[DOSVM_CAD_BINS];
    uint64_t sum, max;
};
#define DOSVM_CAD_FRAME_BINS 6u
#define DOSVM_CAD_MOUSE_BINS 5u
#define DOSVM_PRE_REASONS 16u
#define DOSVM_PRE_TASKS 8u
_Static_assert(SCHED_PICKS <= DOSVM_PRE_REASONS, "vm_perf_preempt reasons");
struct dosvm_pre_task { uint64_t wait; uint32_t count; uint16_t id; uint8_t reason; char name[9]; };
struct dosvm_cad_window {
    /* vm_perf_sched: on-CPU share of the closed one-second buckets (the
     * lowest, the highest, their sum; run and length in TSC/1024), the
     * preemptions with the ready wait until the VM ran again (<1,1-5,5-20,
     * 20-50,>=50 ms) and the task that ran at the longest, and voluntary
     * blocks (HLT/idle sleep, I/O) with the longest. */
    uint32_t buckets, blocks;
    uint64_t min_run, min_len, max_run, max_len, sum_run, sum_len, block_max;
    struct dosvm_cad_hist ready;
    char by_name[9];
    uint16_t by_id;
    /* fx-duke3dperf round 3 vm_perf_preempt(_by): every such preemption by
     * the scheduler's reason for the incoming task (task.h enum sched_pick),
     * and per incoming task (the first DOSVM_PRE_TASKS of the window) its
     * count, last reason and summed ready wait; the rest in pre_other. */
    uint32_t pre_reason[DOSVM_PRE_REASONS], pre_other;
    struct dosvm_pre_task pre_task[DOSVM_PRE_TASKS];
    /* vm_perf_irqlat: request (IRQ 0: the 8254 OUT edge; other lines: the
     * device's raise) to the guest's acceptance, <0.5,0.5-2,2-5,5-20,>=20 ms;
     * [0] IRQ 0, [1] the Sound Blaster line. */
    struct dosvm_cad_hist irq[2];
    /* vm_perf_ifs: monitor-served INT 21h 3Fh (dosvm_file_fast21) service
     * time per request (<0.1,0.1-1,1-5,5-20,>=20 ms), declines and their time. */
    struct dosvm_cad_hist ifs;
    uint64_t ifs_bytes, ifs_declined_cycles;
    uint32_t ifs_declined;
    /* vm_perf_frames: full-screen display updates seen by the watchdog's
     * aperture/LFB dirty samples (about every 10 ms). A frame starts at a
     * dirty sample after a clean one; intervals between frame starts
     * <50,50-84,84-134,134-250,250-500,>=500 ms. */
    uint64_t frame_gap_max, frame_int_max, frame_int_sum;
    uint32_t frame_samples, frame_updates, frames, frame_intervals, frame_bins[DOSVM_CAD_FRAME_BINS];
    /* vm_perf_site: the code bytes at the window's first trapped PIT access
     * offered to trap entry, the window's such accesses, and the PIT cycles
     * the trap-entry runs retired after a first access (pit_run). */
    uint32_t site_eip, site_hits, pit_run;
    uint16_t site_cs, site_port;
    uint8_t site_bytes[12], site_len;
    bool site_pm;
    /* fx-war2cur vm_perf_mouse: pointer reports that changed the VM's INT33
     * state (the X, Y and button records of one hardware report arrive
     * within DOSVM_MOUSE_REPORT_US and count once), reports folded into a
     * callback another report had already made pending, event-handler
     * calls dispatched, INT33 position/counter reads, the first-report-to-
     * dispatch latency and the longest handler run (TSC), and the intervals
     * between successive reports and between successive dispatches
     * (<4,4-10,10-20,20-50,50-250 ms; a longer interval is a pause). */
    uint32_t mouse_reports, mouse_merged, mouse_callbacks, mouse_polls, mouse_lat_count;
    uint64_t mouse_lat_sum, mouse_lat_max, mouse_cb_max;
    uint32_t mouse_in_bins[DOSVM_CAD_MOUSE_BINS], mouse_out_bins[DOSVM_CAD_MOUSE_BINS];
};
struct dosvm_cadence {
    /* Switch state: the open run interval, the open bucket and the last
     * switch-out (ready or blocked, and the incoming task). */
    uint64_t run_at, run_cycles, bucket_at, bucket_run, out_at;
    bool running, out_ready;
    uint16_t out_by;
    char out_name[9];
    uint8_t out_slot, out_bank;   /* fx-duke3dperf r3: pre_task slot of the last preemption */
    /* The oldest outstanding request per line; deliveries seen. */
    uint64_t irq_request[16], irq0_owed_at;
    uint32_t irq_seen[16];
    uint64_t frame_sample_at, frame_start_at;
    bool frame_dirty;
    /* fx-war2cur: the last report, the last dispatch, the report that made
     * a callback pending, the running handler's dispatch (TSC, 0: none). */
    uint64_t mouse_in_at, mouse_out_at, mouse_pending_at, mouse_cb_at;
    unsigned bank;
    struct dosvm_cad_window w[2];
};
struct desktop_description;
struct dosvm {
    struct dosvm_info info;
    struct aspace as;
    uint32_t frames[DOSVM_PAGES];
    struct task *task;
    struct v86 monitor;
    uint8_t int_redirection[32];
    /* fx-claude-exitcost: int_redirection is rebuilt only when the PIC
     * bases it depends on change (vme_bitmap), not at every return. */
    uint8_t vme_map_base[2]; bool vme_map_valid;
    bool vme_allowed, vme_live; /* session compatibility; CPU owns VIF until entry */
    bool pvi_live; /* guarded PM CPU frame owns VIF until trap entry */
    /* fx-dospic: IRQ completion is independent of an early PIC EOI.
     * DPMI already owns records; V86 owns the exact reflected IRET frame. */
    struct {
        struct { uint64_t tick; uint16_t ss, sp; bool active; } rm[16];
        uint16_t rm_active; /* constant-time foreground/ISR accounting */
        uint16_t owed; /* non-PIT requests retain one latched request/line */
        /* fx-dukeirq: owed bits a pulse source deferred (dosvm_irq_raise);
         * a level withdrawal keeps them, as v86_pic.pulse does in IRR. */
        uint16_t owed_pulse;
        /* fx-dukeirq: wired-OR device lines, one DOSVM_IRQ_* bit per
         * level source holding the IR input high (dosvm_irq_line). */
        uint8_t line[16];
    } irq;
    /* fx-claude-vme: observed real-mode frames. A reflected INT 21h/2Fh/
     * 23h/24h (file observers, EXEC/launch, termination and abort returns)
     * is recorded with the caller's SS:SP; while one is outstanding, or an
     * irq.rm[] record is live, the session keeps the software flags route
     * so the handler's IRET traps exactly as before (CR4.VME=0: SDM
     * 23.2.7). A record ends only when its frame is consumed or provably
     * unwound (same SS, SP at or above the caller's, wrap-aware), when the
     * EXEC it belongs to completes (sequence order keeps live ancestors),
     * or with the VM. An EXEC record is dormant while its child runs
     * (the kernel's current PSP changed); the child's termination arms the
     * parent frame again. No time or count expiry. */
    struct dosvm_observed { uint16_t ss, sp, psp; uint32_t seq; bool exec, dormant; } observed[16];
    uint8_t observed_count;
    bool observed_overflow; /* a frame could not be recorded: keep the route until drained */
    uint32_t observed_seq;
    struct v86_frame frame;  /* working copy of the trapped frame (f3-04) */
    /* fx-exitcost: the fields every exit reads sit beside the frame, in the
     * first pages of this 800 KiB block (a P-III has 64 data TLB entries
     * for 4 KiB pages and the kernel maps no global pages): the port
     * registry, the trap-entry flags and the launch/EXEC return points. */
    struct {
        uint16_t first, last;
        dosvm_port_handler handler;
        void *arg;
    } ports[DOSVM_PORTS];
    uint8_t port_hint[4]; /* checked slot hints: PIT, keyboard, VGA, other */
    uint64_t service_tick;     /* fx-claude-exitcost: host tick of the last printer/network service (IF on) */
    uint64_t uart_tick;        /* host tick of the last UART service (any IF) */
    uint8_t route_reason;      /* 1 + enum dosvm_lean_refusal of the last refusal in this exit, 0 none */
    bool route_counted;        /* this exit was counted in lean_checks */
    bool video_dac_burst;      /* DAC OUT or modeled status IN retired here */
    /* fx-doomwin: dosvm_trap_fast retired this exit's plane select (since
     * fx-exitcost, or hot port access) but an obligation appeared
     * (lean_after); dosvm_trap runs only the tail, with that port as the
     * exit's cause. */
    bool fast_retired;
    uint8_t fast_cause;        /* the retired instruction's cost cause */
    int fast_error;            /* fx-exitcost: a hot port's device error, for the tail */
    uint16_t fast_port;
    /* fx-exitcost: IN/OUT AL,imm8 sites of hot ports seen by lean_io, so
     * dosvm_trap_fast decodes only where a port access is expected. */
    struct { uint32_t eip; uint16_t cs; bool pm; } fast_site[16];
    /* fx-descent2 round 3 (dosvm_mpu_poll.inc): the boundary after the last
     * lean MPU-401 status read at an IN AL,DX (registers, flags, its site and
     * answer) and the exit count it was taken at. */
    struct { uint32_t r[8], site, cs, flags, exit; uint8_t status; bool valid, pm; } mpu_seen;
    bool network_attached;     /* fx-27: IPX/NE2000 events are dispatched at exits */
    void *netbios;             /* fx-bc-nw3: INT 5Ch state (dosvm_netbios.c), lazily created */
    /* Owner-armed command launch. The prompt never arms this gate. */
    bool launch_armed, launch_enter_consumed, launch_exec, launch_ready, launch_failed;
    uint16_t launch_cs, launch_ss, launch_sp;
    uint32_t launch_ip, launch_error;
    /* f3-61: the armed program returned to its shell (completed IRET of the
     * EXEC frame without CF), and V86 INT 21h/4B00h frames still running
     * (LIFO; an overflow is never treated as an idle shell). */
    bool launch_returned, exec_overflow;
    uint64_t launch_returned_tick;
    /* fx-batchpause: what the session shell (no EXEC record above it) last
     * announced with INT 2Fh AX=C149h BX=4853h CX=2, DH=state, DL=batch
     * files in progress (the CiukiDOS FreeCOM fork, patch 0003
     * ciukiShellState). aware: it has announced, so its prompt is the
     * announced one and no other key wait; prompt: it waits for an
     * interactive command line; batch: DL of the last announcement;
     * launch_batch: the armed command started a batch file. A shell that
     * never announces keeps the fx-pmwvesa rule (every announced input
     * wait of the shell is its prompt). */
    struct { bool aware, prompt, launch_batch; uint8_t batch; uint32_t announces; } shell;
    /* fx-bc-dospipe: the DOS kernel's return code (SDA+14h, the INT 21h/4Dh
     * word) when the armed EXEC completed; valid only with launch_returned. */
    uint16_t launch_exit; bool launch_exit_valid;
    /* fx-bc-dospipe: CREATE with CIUKI_DOSVM_BOOT_STDIO: the owner's pipe ends
     * (0 standard input, 1 standard output), retained until VM teardown. */
    struct desktop_description *stdio[2];
    uint8_t exec_pending;
    struct { uint16_t cs, ss, sp, psp; uint32_t ip, seq; } exec_frame[4]; /* seq: observed-frame order */
    struct dos_file *files; /* published only after f3-50's checked BIND */
    struct dos_file_volume *file_volume;
    struct v86_frame file_saved;
    uint32_t file_phys,file_bytes;
    struct dos_unified *unified; /* f3-56 DFV2 state: unified profile only */
    struct v86_frame unified_saved;
    uint32_t unified_phys,unified_bytes;
    bool unified_logged;
    bool frame_pm;           /* frame is a ring-3 DPMI client trap_frame */
    bool dpmi_enabled;       /* INT 2Fh/1687h answered for this VM */
    bool return_tracker_tf;  /* immutable platform choice, survives DPMI reset */
    struct vm_memory memory;
    struct dosvm_pit pit;
    struct dosvm_kbd kbd;
    struct dosvm_mouse mouse;
    struct dosvm_input_audit input_audit; /* fx-stuckfire: [dosvm] input-audit */
    struct dosvm_uart uart[4];
    bool uart_irq[2]; /* aggregate level: IRQ3 and IRQ4 */
    struct joystick_virtual joystick;
    struct dosvm_audio audio; /* f3-05: SB16 DSP/mixer, OPL3, 8237 and F4 queues */
    struct dosvm_floppy floppy;
    bool window_input;
    int32_t input_x, input_y;
    bool pointer_known, mouse_captured;
    bool fullscreen, fullscreen_hold, fullscreen_parked, fullscreen_pause, fullscreen_model;
    uint16_t fullscreen_transfer_ax; /* fx-acc4: INT 10h AX of the last full-screen BIOS transfer (0: kernel copy) */
    uint16_t fullscreen_transfer_bx, fullscreen_transfer_cx; /* fx-egavideo: its BX/CX (DAC entries read back) */
    uint64_t fullscreen_park_tick; /* frozen IRQ-guard clock while parked */
    bool fullscreen_suspended;
    bool window_marking;
    uint8_t window_idle; /* zero: default; otherwise sensitivity + 1 */
    struct dosvm_area area_runtime; /* content-free self-test observations */
    /* fx-pif: POLICY guest_keys (CIUKI_DOSVM_KEY_*), the Windows shortcut keys
     * this program receives; and the CREATE conventional total in KB (640
     * unless limited), reported by INT 12h and 0040:0013. */
    uint16_t guest_keys;
    bool detect_windows;
    uint16_t conventional_kb;
    uint16_t environment_bytes;
    uint16_t country; /* fx-l10n: 1 or 39, CIUKISH startup query DX and the NLS service */
    bool no_hma;
    bool slow_video, retain_video;
    bool protect;                       /* fx-bc-dos2: PIF Protected, armed at the DFV2 final bind */
    bool protect_logged;                /* one violation record per VM */
    struct dosvm_wp wp;                 /* fx-bc-dos3: page-level Protected, armed after the bind */
    bool wp_tried;                      /* fx-bc-dos3: one arming attempt per VM */
    bool file_fast_off;                 /* fx-t34-dos: host A/B replay of the kernel-only route; never set by the kernel */
    bool clock_inline;                  /* fx-t34-dos: the tick interrupted this worker; its exit runs the clock turn */
    bool clock_inline_off;              /* fx-t34-dos: host A/B replay of the vm-clock-only route; never set by the kernel */
    uint32_t clock_inline_ticks, clock_signal_ticks; /* fx-t34-dos: ticks served inline / by the vm-clock task */
    struct dosvm_cadence cad;           /* fx-dosvideo r2: stutter records (vm_perf_sched/irqlat/ifs/frames/site) */
    uint32_t fullscreen_ip, fullscreen_cs;
    uint64_t fullscreen_progress;
    int fullscreen_error;
    bool fullscreen_retry; /* watchdog return: a new mode/store may rearm auto entry */
    /* f3-61: why the last full-screen session ended (enum dosvm_fullscreen_cause),
     * kept until the next entry for STATUS/probe evidence. */
    uint8_t fullscreen_cause;
    /* fx-dosfull: the last full-screen entry or return was the user's
     * Alt+Enter (STATUS CIUKI_DOSVM_FULLSCREEN_HOTKEY). The DOS Box remembers
     * that choice per program, as Windows 98 does; its own requests, a mode
     * change, Alt+Tab and a watchdog return are not a choice. */
    bool fullscreen_hotkey;
    /* f3-61: per-second frame evidence of the current session: seconds
     * sampled and seconds in which the guest stored to the scanout (aperture
     * PTE dirty bits, or a VBE frame flush). Reset at each entry. */
    uint32_t fullscreen_seconds, fullscreen_frame_seconds;
    /* f3-61c: full-screen entries refused with the windowed continuation and
     * the last reason (negative errno), e.g. the QEMU std-VGA readback (f3-29). */
    uint32_t fullscreen_refusals;
    int fullscreen_refusal;
    /* fx-vbefull: the running program's last VESA mode set (4F02h) was
     * refused the full screen with the windowed continuation. Its next VBE
     * discovery is VGA only (dosvm_vga_vbe.c); cleared by an entry and when
     * a program starts (INT 21h 4B00h). */
    bool vbe_set_refused;
    uint32_t continuation;
    struct kwait wake;
    struct kwait present_wait; /* request dependency on the VM worker */
    uint64_t present_due_us, present_sample_due_us;
    uint32_t console_sequence, present_vbe_changes, present_samples;
    /* t23-dosperf: when the waiting presenter's VIDEO event became true
     * (VM context, present_ready), consumed by its WAIT_PRESENT return. */
    uint64_t present_ready_tsc;
    /* fx-doswin3: tick of that wake while the presenter has not yet run;
     * the scheduler may run that presenter (present_waiter, the task inside
     * WAIT_PRESENT) ahead of the focused VM meanwhile (dosvm_task_present,
     * task.c PRESENT_SLICE), bounded by DOSVM_PRESENT_DISPATCH_MS. */
    uint64_t present_dispatch_tick;
    const struct task *present_waiter;
    bool present_dispatch;
    struct {
        bool sleeping, seen, input_wait;
        uint64_t last_tick, poll_tick;
        uint32_t events, blocks, reasons, count[DOSVM_IDLE_REASONS], polls, busy_permille;
        /* Observe the real INT 16h return, including guest IVT hooks. Fixed
         * depth; excess nesting simply does not participate in detection. */
        struct { uint32_t cs, ip, ss, sp; bool pm; } poll[4];
        unsigned depth;
    } idle;
    /* Private-disk gate for the sector index and each VFS seek/transfer
     * pair. A kwait gate, not a kmutex: the VFS and ATA mutexes it nests
     * have lower addresses than this slot, which the address-ordered mutex
     * rule forbids; nobody takes this gate while holding those mutexes. */
    bool disk_busy; struct kwait disk_wait;
    /* fx-dosc-commit: supervisor task owns lazy I/O; PIT only notifies it.
     * Teardown waits for busy before unmounting the private FAT view. */
    uint64_t save_lazy_next;
    uint64_t save_defer_next[3]; /* capacity, unfinished publication, idle deadline */
    bool save_lazy_notified, save_lazy_busy, save_flush_debt;
    bool save_view_busy; /* mount/unmount has not published a stable FAT view */
    uint32_t save_lazy_logged; /* g_ticks of the last lazy-run record */
    uint32_t save_writeback_ms; /* cumulative snapshot I/O + retirement time */
    uint64_t (*save_progress_clock)(void *); /* same epoch as the unified IFS wall clock */
    uint64_t save_progress_time;
    uint32_t save_progress_sequence;
    uint64_t boot_deadline, input_since, ticks, timer_cycles, clock_ms, record_window;
    uint64_t parked_ms;              /* fx-16: virtual time discarded while parked */
    int64_t time_offset;             /* G1: DOS TIME/DATE set inside this VM, seconds */
    uint8_t cmos_index;              /* G1: last port 70h index (clock registers) */
    uint32_t bios_ticks, record_lines;
    uint64_t bios_tick_at;
    uint32_t bios_fraction; /* wall oscillator numerator, denominator 1000 */
    uint64_t bios_wall_clocks, bios_guest_pending, bios_elapsed_ticks;
    bool started, a20, table_ready, base_open, overlay_open, overlay_created;
    /* fx-sessionr3 A: the guest must never boot (its session ended, or it
     * was stopped while CREATING). dosvm_boot re-checks it, with the
     * identity's liveness, with interrupts off at its commit point. */
    bool boot_cancelled;
    uint8_t midnight, disk_status;
    struct dosvm_lpt_state lpt[3];
    struct dosvm_print_capture print_capture;
    struct dosvm_print_capture print_capture_extra[2];
    uint32_t ports_changed;
    int printer_fd;
    bool printer_open;
    const char *probe;
    bool disable_file_bridge;
    struct d48_media conformance_media; /* controller configures before boot */
    uint64_t file_trace_exported;
    bool file_trace_busy;
    uint8_t game, kernel;
    void (*record_observer)(struct dosvm *,const char *,unsigned,void *);
    void *record_arg;
    char base_sha256[65];
    bool base_cached; /* f3-51c: base_sha256 reused from the session digest cache */
    const char *base_source; /* fx-4b: session, stamp, background or hash */
    /* fx-4: dosvm_config.cancelled while dosvm_create opens the disk only. */
    bool (*create_cancelled)(void *arg);
    void *create_cancel_arg;
    struct vfs_table disk_table;
    int base, overlay;
    uint32_t base_sectors;   /* sectors the base image holds; zeros after them */
    uint32_t disk_sectors;   /* logical capacity from the validated BPB/MBR */
    /* Private 64 KiB LRU blocks, merging base and authoritative overlay.
     * Buffers are PMM-owned MM_VM_PRIVATE pages inside the VM commitment.
     * f3-46: each block is a clean, reclaimable page of the f0-48 global
     * replacement (track); a reclaimed block has phys 0 and regrows on a
     * miss without pressure. Never guest-visible. */
    struct {
        uint32_t lba, count, phys;
        unsigned previous, next;
        struct vm_cache_block *track;
    } read_cache[DOSVM_READ_BLOCKS];
    uint32_t read_reclaimed, read_regrown;
    unsigned read_recent, read_oldest, read_capacity, read_pages;
    char overlay_path[DOS_IDENTITY_PATH];
    /* sec-k05: creator identity, fixed before guest boot (dos_identity.h);
     * file_gate is the D:/E: host-view gate built from it. */
    struct dos_identity identity;
    struct dos_host_gate file_gate;
    bool persistent, save_discarding;
    struct dos_save save;
    struct dos_save_file save_file;
    struct { uint32_t lba, offset; } sectors[DOSVM_OVERLAY_SECTORS];
    unsigned sector_count;
    uint8_t sector[512];
    uint16_t text[80 * 25], keyboard[32];
    unsigned cursor, key_head, key_count;
    /* f3-02 virtual VGA and window presenter (dosvm_vga.c, dosvm_client.c). */
    cvga_state vga __attribute__((aligned(4096))); /* planes page-aligned: f3-06 direct window */
    cvbios video_bios;
    uint16_t vbe_mode;
    /* war2vbe (2026-10-25): a VBE mode set without D14 uses the windowed
     * model: window A at A0000h shows 64 KiB of vbe_buffer at vbe_bank
     * (4F05h); vbe_bank_mapped is the bank whose frames the open window
     * PTEs hold (video_direct VIDEO_BANK). video_bios_active: the synthetic
     * VGA BIOS is running, its A0000h cycles address the VGA model. */
    bool vbe_linear, video_bios_active;
    uint16_t vbe_bank, vbe_bank_mapped;
    uint32_t vbe_pitch, vbe_start, vbe_pending_start;
    uint64_t vbe_flip_due_us;
    bool vbe_flip_pending, vbe_copy_scanout, vbe_scanout_dirty;
    bool vbe_hardware, vbe_custom_crtc, vbe_stereo;
    uint8_t vbe_crtc[59], vbe_hw_info[256];
    uint32_t vbe_hw_bytes, vbe_right_start, vbe_frame_us;
    struct vm_block vbe_buffer;
    uint32_t vbe_bytes; /* admitted inventory extent, allocated lazily */
    uint32_t vbe_modes[8]; /* snapshot of IDs 100h..1FFh in the ROM list */
    uint8_t vbe_pixels[8192]; /* one maximum-width row, per VM across yields */
    /* fx-doswin: the two most recent horizontally filtered 800-wide source
     * rows of one 800x600 window present (vbe_coverage_h); row -1 = empty. */
    uint32_t vbe_cover_rb[2][DOSVM_VIDEO_WIDTH];
    uint16_t vbe_cover_g[2][DOSVM_VIDEO_WIDTH];
    int32_t vbe_cover_row[2];
    struct {
        struct display_lfb lfb;
        uint32_t saved[DOS_VBE_BYTES/PAGE_SIZE];
        uint32_t base;
        unsigned pages;
        bool revoking, copying;
        uint8_t fetch;
    } vbe_direct;
    bool vbe_mapped[DPMI_CLIENTS];
    uint8_t vbe_map_reports; /* bounded first-aperture diagnostics per VM */
    uint32_t vbe_map_address[DPMI_CLIENTS][8],vbe_map_refs[DPMI_CLIENTS][8];
    cvx_bus video_bus;
    bool video_bus_fault, video_presented;
    uint8_t video_hsync;
    unsigned video_blank;      /* read index in the vertical blank, 0 outside */
    uint64_t video_vblank_us;  /* host time (us) the next vertical blank is due */
    /* fx-egavideo: the window's CRTC latch (virtual_vga.h cvga_latch). The
     * start address and byte pan are taken when the guest's Input Status 1
     * polls enter vertical retrace, the pel pan when they leave it;
     * video_latch_us is the host time (us) of the last start latch (0 none).
     * The presenter draws with it while it is recent (dosvm_vga.c
     * video_scan_latch), otherwise with the live registers. video_shown
     * is the latch of the last presented frame. */
    cvga_latch video_latch, video_shown;
    uint64_t video_latch_us;
    /* Display changes made by the guest's own start-address and pel-pan
     * writes (counted by dosvm_vga_port), and the count the presenter has
     * seen: with a polled latch they show only at the next retrace. */
    uint32_t video_latched_writes, video_latched_writes_seen;
    /* Advanced when the window's latch changes (a new start or pan to show):
     * a presenter wake (dosvm_client.c present_events), as a start write is. */
    uint32_t video_latch_seq;
    /* fx-egavideo round 2: the register bits and DAC entries the guest
     * programmed since its last BIOS mode set (vga_hardware.h vga_written);
     * a full-screen entry loads only these over the real BIOS's mode set.
     * video_written_before: the registers before a synthetic BIOS service
     * or a capture of the adapter, whose changes are marked. */
    struct vga_written video_written;
    struct vga_hardware_regs video_written_before;
    uint64_t video_tick;
    struct dosvm_caret_clock caret_clock;
    uint64_t video_due_us, video_period_us;
    uint64_t video_flip_us;
    /* fx-doswin3: host tick of the last write that changed the CRTC start
     * address (a page flip), merged or not into video_flip_us. */
    uint64_t video_flip_tick;
    unsigned video_flip_hold_ms; /* that flip's hold (dosvm_vga.c flip_hold_ms) */
    unsigned video_flip_run, video_present_rate;
    bool video_flip_seen;
    uint32_t video_display, video_changes, video_phase, owner_pid;
    uint32_t video_faults, video_frames;
    /* f3-06/07: direct window (0 none, 1..4 plane + 1, 5 linear, 6 VBE
     * bank). A0000h-AFFFFh maps a model plane, the VM's own linear backing
     * or 64 KiB of the VBE buffer user-writable; sync closes it before the
     * VM's low-page restoration (dosvm_vga.c). */
    unsigned video_direct;
    bool video_read_window, video_writable;
    uint16_t video_pending[4]; /* dirty plane pages deferred by PTE swaps */
    /* fx-27: linear (chain-4) pages whose stores are not yet deinterleaved
     * into the planes, and the pages the presenter has not consumed yet. */
    uint16_t video_linear_stale, video_linear_damage;
    bool video_index_linear;   /* video_indexes rows hold x-ordered linear bytes */
    bool video_linear_rows;    /* every chain-4 row base is dword aligned */
    bool video_row_proven;     /* the row being written differs from the last frame */
    uint32_t video_pm_faults, video_starts, video_maps, video_flushes, video_burst;
    uint32_t video_linear_maps, video_linear_harvests;
    uint32_t video_seen_start, video_lut_display;
    bool video_lut_valid;
    uint32_t video_lut[256];
    uint64_t video_bands; /* destination 8-line bands written by the last present */
    uint32_t video_rows[15]; /* exact destination scanlines, PRESENT_BANDS opt-in */
    struct {
        uint32_t harvests, direct_pages, trapped_bytes, converted_bytes, rows;
        uint32_t port_remaps, burst_insn, latch_read_windows;
        uint64_t remap_cycles;
        unsigned vga_reg;
        uint32_t port_count[DOSVM_VGA_REGS], port_exits[DOSVM_VGA_REGS];
        uint64_t port_cycles[DOSVM_VGA_REGS], port_exit_cycles[DOSVM_VGA_REGS];
        uint32_t last_port_count[DOSVM_VGA_REGS], last_port_exits[DOSVM_VGA_REGS];
        uint64_t last_port_cycles[DOSVM_VGA_REGS], last_port_exit_cycles[DOSVM_VGA_REGS];
        uint32_t last_port_remaps, last_burst_insn, last_latch_read_windows;
        uint64_t last_remap;
        uint32_t exits[6]; /* #GP, #PF, #DB, host timer, other, protected-mode total */
        uint64_t guest_cycles, monitor_cycles, present_cycles, harvest_cycles, log_cycles;
        uint32_t ifs_fast_seen;         /* fx-t34-dos: served+declined at the last ifs_fast row */
        uint32_t clock_seen;            /* fx-t34-dos: inline+signalled ticks at the last clock row */
        /* Scheduled trapped-I/O execution belongs to device time too, but
         * retains its monitor performance attribution. fx-dosvm-beta1:
         * so does a trap that retired a software interrupt or its return
         * (INT n, IRET, PUSHF/POPF/CLI/STI, a PM INT); soft_valid marks it. */
        uint64_t io_cycles, io_stamp;
        bool io_timed, io_foreground, soft_valid;
        bool io_raw;    /* fx-exitcost: I/O time from the phase clock (dosvm_trap_fast) */
        uint64_t stamp, report_tick;
        /* fx-exitcost: the per-exit scalars ahead of the 8 KiB serial
         * window and the 35 KiB interval banks. */
        unsigned phase; /* 0 suspended, 1 guest, 2 monitor */
        unsigned resume_phase;
        /* fx-acc21: keyboard progress cannot use an unconfirmed IRET tail.
         * Total guest/PIT CPU accounting remains independent of this filter. */
        struct trap_frame return_frame;
        uint64_t return_pending_cycles, return_unproven_cycles;
        bool return_pending, return_watch; /* guest make until confirmed progress */
        bool trap_active;
        unsigned cause;
        uint64_t trap_cycles, cost_cycles[DOSVM_COST_COUNT], last_cost_cycles[DOSVM_COST_COUNT];
        bool io_valid, reporting;
        uint32_t io_dispatches, io_fast_cycles;
        uint16_t io_port;
        unsigned active_interval;
        uint32_t cost_count[DOSVM_COST_COUNT], last_cost_count[DOSVM_COST_COUNT];
        /* fx-27: exits retired on the lean port path, OUTs batched by the DAC
         * burst, chain-4 pages presented without a plane deinterleave. */
        uint32_t lean_exits, last_lean_exits, dac_batched, last_dac_batched;
        /* fx-doomwin: the subset of lean_exits retired by dosvm_trap_fast
         * (sequencer/graphics-controller selects at trap entry). */
        uint32_t fast_exits, last_fast_exits;
        uint32_t control_fast[10], last_control_fast[10];
        bool fast_hooked; /* fx-dosarea: the entry route's INT went to a client handler */
        struct dosvm_pm_flags_count pm_flags, last_pm_flags;
        /* fx-oplpoll: cumulative counts (dosvm_opl_poll.inc). */
        struct dosvm_oplpoll_count oplpoll, last_oplpoll;
        struct dosvm_ems_count ems, last_ems; /* fx-wc2-ems: vm_perf_ems */
        /* fx-exitcost: the sampled exit's open phase, its start stamp and
         * the cycles of each phase so far (dosvm_perf.inc perf_mark). */
        uint32_t phase_seq;
        bool phase_on;
        uint8_t phase_now, phase_route;
        uint64_t phase_at, phase_cycles[DOSVM_PHASES];
        uint32_t switched_out;  /* fx-exitcost: task switches away from this VM */
        /* Independent UART window: leave every existing disk family at 5s. */
        struct {
            uint64_t tick, guest, monitor, cost_cycles[DOSVM_COST_COUNT];
            uint32_t exits[6], idle[DOSVM_IDLE_REASONS], cost_count[DOSVM_COST_COUNT];
            struct dosvm_hot_cost ports[2][DOSVM_PERF_PORTS];
            /* fx-dosvm-beta1: software interrupts of the window (path*256+
             * vector, open addressing) for the perf_cost row; irq0 baseline. */
            struct dosvm_hot_cost vectors[2][DOSVM_SERIAL_VECTORS];
            uint32_t irq0;
            unsigned active, windows;   /* windows: fx-t23logs D2 cadence */
            bool reporting;
        } serial;
        struct dosvm_perf_interval interval[2]; /* preallocated producer/reporter banks */
        uint32_t port_overflow, ticks, last_ticks;
        uint64_t timer_cycles, audio_cycles, last_timer, last_audio;
        uint32_t return_hits, return_segmented, return_fallbacks;
        uint32_t return_armed, return_expired, return_reacquired;
        uint32_t last_return_hits, last_return_segmented, last_return_fallbacks;
        uint32_t last_return_armed, last_return_expired, last_return_reacquired;
        uint32_t batched, last_batched;
        uint32_t dac_counted, last_dac_counted;
        uint32_t linear_direct, last_linear_direct;
        /* t23-dosperf: WAIT_PRESENT returns with a VIDEO event and the
         * cycles from the event becoming true to that return (the
         * presenter's dispatch delay behind the VM and other tasks). */
        uint32_t present_waits, last_present_waits, last_present_samples;
        uint64_t present_wait_cycles, last_present_wait_cycles, present_wait_max_cycles;
        uint32_t last_frames, last_starts, last_harvests, last_pages, last_trapped, last_converted, last_rows;
        uint32_t last_exits[6], last_irqs[16];
        uint64_t last_guest, last_monitor, last_present, last_harvest, last_log, last_edges;
        uint64_t last_insn[V86_INSNS];
        uint32_t sample_count;
        uint32_t last_idle_blocks, last_idle_count[DOSVM_IDLE_REASONS];
        struct dosvm_perf_sample sample[16]; /* first four + latest twelve intervals */
        struct dosvm_vector_cost vector[3][256]; /* RM dispatch, synthetic BIOS, PM INT */
        uint64_t disk_bytes;
        uint32_t disk_reads, disk_max, disk_hits, disk_misses;
        struct dosvm_memory_cost memory;
        struct dosvm_isr_cost isr[16];
        uint64_t if_samples_ms, if_clear_ms, if_outside_ms;
        uint32_t if_enable[DOSVM_IF_PATHS], isr_max_depth;
        uint32_t isr_retired, isr_expired, isr_late_return;
        uint64_t isr_late_tick;
        bool isr_late_logged;
    } perf;
    struct {
        uint64_t tick;
        uint32_t number;
        bool started, busy;
        uint16_t text[80 * 25];
    } startup;
    uint16_t boot_log_count;
    char boot_log[2048], console_line[81];
    unsigned console_length;
    cvga_geometry video_geometry;
    bool video_modex, video_chain4;
    /* fx-accept: the last windowed video layout recorded ([dosvm-window]
     * video), at most DOSVM_WINDOW_VIDEO_RECORDS per VM. */
    uint64_t window_video_key;
    uint8_t window_video_records;
    bool clipboard_mark, clipboard_screen;
    struct {
        struct kwait wait;
        uint32_t serial, op, format, bytes;
        uint8_t *data;
        int result;
        bool pending, done;
    } clipboard;
    uint8_t video_dac_mask;
    uint16_t video_row_base[DOSVM_VIDEO_HEIGHT];
    uint8_t video_row_pan[DOSVM_VIDEO_HEIGHT];
    uint8_t video_taken[4][CVGA_DIRTY_BYTES];
    uint8_t video_row[DOSVM_VIDEO_WIDTH];
    /* Exact previous indexed scanout, independent of page dirt and flips. */
    uint8_t video_indexes[DOSVM_VIDEO_HEIGHT][DOSVM_VIDEO_WIDTH];
    uint8_t video_index_pan[DOSVM_VIDEO_HEIGHT];
    uint32_t video_pixels[DOSVM_VIDEO_WIDTH];
    char name[32];
    char line[81];
    char verdict_name[12];
    /* f3-06: the text screen latched when the verdict line arrives, before
     * the shell runs again (the CiukiOS shell redraws its row-0 title bar
     * before its prompt, over a child's last output line). */
    uint16_t verdict_text[80 * 25];
    bool verdict_text_valid;
    unsigned line_length;
    bool line_bad;
    struct dpmi dpmi;        /* f3-04 kernel DPMI host, idle until the first entry */
    struct dpmi_fail_log dpmi_fail;
    /* f3-12: routine UART diagnostics wait for the outermost guest IRQ to
     * return. Fixed storage, independent of guest memory and PIC state. */
    struct {
        char line[8][240];
        uint32_t dropped;
        uint8_t count;
    } deferred_trace;
    /* Mandatory compatibility records have their own bounded storage, so
     * verbose trace pressure cannot discard them. Never wait in #DE. */
    struct {
        struct { uint16_t cs, ip; } event[8];
        uint8_t count;
    } rte200_log;
    /* f3-09: fixed lifetime budgets, with at most four IRQ0 hook epochs. */
    struct {
        uint8_t used[DOSVM_TRACE_COUNT], irq_epochs;
        bool timer_programmed;
        uint64_t timer_tick;
        bool heartbeat_started;
        uint8_t heartbeats;
        uint64_t heartbeat_tick;
        uint8_t pic_stalls;
        const char *boundary;
        uint16_t boundary_cs, injected_cs;
        uint32_t boundary_eip, injected_eip;
    } trace;
    /* Keep cold scheduling evidence outside the hot PIT/perf field layout. */
    uint64_t pit_coalesced; /* oscillator/BDA time, not replayed handlers */
    bool exclusive_foreground;
    bool sb_irq_dispatch_pending; /* one bounded host preference per rising edge */
    struct dosvm_irq_delivery irq_delivery, irq_delivery_snapshot;
};
/* Weak only for existing standalone monitor fixtures, which deliberately do
 * not link storage. The kernel links the production adapter unconditionally. */
int dosvm_file_interrupt(struct dosvm *,struct v86_frame *,uint8_t,unsigned) __attribute__((weak));
int dosvm_file_reflect(struct dosvm *,struct v86_frame *,uint8_t,unsigned,uint16_t) __attribute__((weak));
void dosvm_file_return(struct dosvm *,const struct v86_frame *) __attribute__((weak));
void dosvm_file_reflected_return(struct dosvm *,const struct v86_frame *,bool) __attribute__((weak));
int dosvm_file_destroy(struct dosvm *) __attribute__((weak));
void dosvm_file_dump(struct dosvm *) __attribute__((weak));
void dosvm_file_deadline(struct dosvm *) __attribute__((weak));
int dosvm_file_disk(struct dosvm *,uint32_t,void *,bool) __attribute__((weak));
int dosvm_file_flush(struct dosvm *) __attribute__((weak));
/* f3-61: kernel=unified binding evidence (vm-game probe); false without one. */
struct dosvm_unified_info {
    bool active; uint32_t owned, requests, opens, closes, reads, failed, critical, expired, refusals, held, start;
    uint64_t read_bytes;
    uint32_t fast_reads, fast_seeks, fast_declined; uint64_t fast_bytes;   /* fx-t34-dos */
    struct { uint16_t fn, error; char name[13]; } failure[8];   /* f3-61c: first min(failed, 8) */
};
bool dosvm_file_unified_info(const struct dosvm *,struct dosvm_unified_info *) __attribute__((weak));
/* fx-t34-dos: INT 21h AH=3Fh/42h on a handle of the bound unified kernel's
 * IFS, answered by the monitor at the point the real-mode INT 21h would be
 * entered (V86 INT 21h, DPMI 0300h/0302h, the host's PM INT 21h handler),
 * as Windows 98's IFSMgr V86 INT 21h hook answers them. Only while IVT 21h
 * is still the kernel's own entry and ErrorMode is 0 (no real-mode hook
 * would miss the call). buffer is a VM linear address; count may exceed
 * 64 KiB from the PM handler. true: result holds AX (3Fh) or DX:AX (42h),
 * CF clear; false: run the kernel's INT 21h as before. */
struct dosvm_fast21 { uint8_t ah, al; uint16_t handle; uint32_t buffer, count, offset, result; };
bool dosvm_file_fast21(struct dosvm *, struct dosvm_fast21 *) __attribute__((weak));
/* fx-10 MSCDEX (dosvm_cdaudio.c): INT 2Fh AH=15h from V86 code and from
 * DPMI 0300h. -ENOSYS for other calls or a VM without a CD slot. Weak for
 * the standalone monitor fixtures that do not link the CD audio task. */
int dosvm_clipboard_interrupt(struct dosvm *,struct v86_frame *);
int dosvm_clipboard_reflect(struct dosvm *,struct v86_frame *,uint16_t);
int dosvm_windows_multiplex(struct dosvm *,struct v86_frame *);
int dosvm_windows_reflect(struct dosvm *,struct v86_frame *,uint16_t);
int dosvm_clipboard_client(struct dosvm *,unsigned,struct ciuki_dosvm_command *);
void dosvm_clipboard_checkpoint(struct dosvm *);
int dosvm_cdaudio_interrupt(struct dosvm *,struct v86_frame *) __attribute__((weak));
int dosvm_cdaudio_reflect(struct dosvm *,struct v86_frame *,uint16_t image) __attribute__((weak));
int dosvm_cdaudio_open(struct dosvm *) __attribute__((weak));
void dosvm_cdaudio_close(struct dosvm *) __attribute__((weak));
void dosvm_disk_provider_init(struct dosvm *,struct blkdev *);
#define DOSVM_SAVE_INTERVAL_MS 3000u
int dosvm_disk_flush(struct dosvm *);
void dosvm_disk_bind_volume(struct dosvm *,struct dos_file_volume *);
int dosvm_disk_write_ready(struct dosvm *);
uint32_t dosvm_disk_write_progress(struct dosvm *,uint64_t *);
bool dosvm_disk_view_enter(struct dosvm *);
void dosvm_disk_view_leave(struct dosvm *,bool);
void dosvm_disk_poll(void);
void dosvm_disk_poll_one(struct dosvm *);
void dosvm_disk_tick_one(struct dosvm *);
int dosvm_disk_gate_enter(struct dosvm *);
void dosvm_disk_gate_leave(struct dosvm *);
void dosvm_file_rom_init(struct dosvm *) __attribute__((weak));
void dosvm_file_ops_init(struct dosvm *,struct dos_file_ops *);
uint64_t dosvm_file_monitor_us(void *);
static inline void dosvm_boundary(struct dosvm *v, const struct v86_frame *f, const char *event)
{
    if (!(g_boot.flags & CBI_F_VERBOSE)) return;
    v->trace.boundary = event;
    v->trace.boundary_cs = (uint16_t)f->tf.cs;
    v->trace.boundary_eip = f->tf.eip;
}
void dosvm_trace(struct dosvm *, enum dosvm_trace_kind, const struct v86_frame *,
                 uint32_t a, uint32_t b, uint32_t c);
void dosvm_diag(struct dosvm *, const char *fmt, ...);
void dosvm_console_byte(struct dosvm *, uint8_t);
void dosvm_launch_video(struct dosvm *);
uint32_t dosvm_task_quantum(const struct task *, uint32_t normal);
const struct task *dosvm_task_focus(void);
const struct task *dosvm_task_foreground(void);
const struct task *dosvm_task_audio_irq(void);
const struct task *dosvm_task_irq(void);
const struct task *dosvm_task_present(void);
int dosvm_io_burst(struct dosvm *, struct v86_frame *);
/* fx-27: dosvm_io_burst, then the DAC palette burst after a DAC write. */
int dosvm_port_bursts(struct dosvm *, struct v86_frame *);
int dosvm_vga_dac_burst(struct dosvm *, struct v86_frame *);
bool dosvm_fullscreen_dac_write(struct dosvm *, uint16_t, uint8_t);
/* fx-dosvesa: the linear (VBE) owner's directly held status/DAC ports: a
 * trapped access passes to the adapter; a DAC service reads it back first. */
bool dosvm_fullscreen_linear_port(struct dosvm *, unsigned port, bool write, uint8_t *byte);
void dosvm_fullscreen_linear_reclaim(struct dosvm *);
int dosvm_fullscreen_prepare_power(void);
void dosvm_fullscreen_finish_power(void);
bool dosvm_io_fast(struct dosvm *, struct v86_frame *, const struct dpmi_seg *, int *);
uint64_t dosvm_perf_clock(void);
uint64_t dosvm_perf_stamp(void);   /* fx-doomwin: exit boundary stamp, RDTSC without CPUID */
/* fx-exitcost: a sampled exit enters a phase (enum dosvm_exit_phase); one
 * test on the other exits. */
void dosvm_perf_phase_mark(struct dosvm *, unsigned phase);
static inline void dosvm_perf_mark(struct dosvm *v, unsigned phase)
{ if (v->perf.phase_on) dosvm_perf_phase_mark(v, phase); }
uint64_t dosvm_perf_task_clock(void);
void dosvm_vif_restore(struct dosvm *, bool, enum dosvm_if_path);
static inline void dosvm_context_save(struct dosvm *v, struct v86_frame *to, const struct v86_frame *from)
{
    *to = *from;
    v86_flags_export(&v->monitor, to, v86_irq_pending(&v->monitor) >= 0);
}
static inline void dosvm_context_restore(struct dosvm *v, struct v86_frame *to, const struct v86_frame *saved)
{
    *to = *saved;
    v86_flags_import(&v->monitor, to);
    /* The monitor now owns IF. A CPU return exports fresh pending state;
     * a direct host caller retains its original public register image. */
    to->tf.eflags &= ~(V86_VIF | V86_VIP);
}
void dosvm_vme_enter(struct trap_frame *); /* IF=0, before physical IRQ dispatch */
/* fx-claude-vme: record an observed reflected frame before v86_reflect
 * pushes it (f holds the caller's SS:SP); exec: an INT 21h/4Bh call whose
 * child runs on its own stack. dosvm_observe_termination re-arms the
 * parent's EXEC frame on every termination path (V86 INT, DPMI TERMCHECK,
 * protected-mode termination, file-API abort). No-ops on the software policy. */
void dosvm_observe_arm(struct dosvm *, const struct v86_frame *, bool exec);
void dosvm_observe_termination(struct dosvm *);
void dosvm_isr_begin(struct dosvm *, struct dpmi_record *, unsigned irq);
/* fx-dosvideo round 2 (dosvm_perf.inc): stutter records. */
void dosvm_cad_irq_request(struct dosvm *, unsigned irq, uint64_t at);
void dosvm_cad_irq_check(struct dosvm *);
void dosvm_cad_ifs(struct dosvm *, uint64_t cycles, uint32_t bytes, bool served);
void dosvm_cad_frame_sample(struct dosvm *, bool dirty);
void dosvm_cad_frame_reset(struct dosvm *);
/* fx-war2cur: the full-screen copy transport's scanout worker when its
 * frame copy is due (dosvm_task_present), or 0. IF clear, no locks. */
const struct task *dosvm_fullscreen_presenter(const struct dosvm *);
void dosvm_isr_end(struct dosvm *, const struct dpmi_record *);
void dosvm_irq_complete(struct dosvm *, const struct dpmi_record *);
bool dosvm_irq_held(const struct dosvm *, unsigned irq);
void dosvm_irq_release(struct dosvm *);
int dosvm_rm_irq_deliver(struct dosvm *, struct v86_frame *);
/* fx-dukeirq: level device outputs on the virtual ISA IRQ lines. A line is
 * the OR of its sources. Its rising edge requests the IRQ (deferred like
 * dosvm_irq_raise while that IRQ's handler is held); its fall before INTA
 * withdraws the request, IRR and deferred alike (8259A request latch,
 * VPICD_Clear_Int_Request). Pulse sources keep using dosvm_irq_raise.
 * Research: docs/validation/fx-dukeirq.md. */
enum {
    DOSVM_IRQ_SB = 1u << 0,      /* SB16 DSP 8/16-bit causes, mixer 82h */
    DOSVM_IRQ_UART = 1u << 1,    /* 16550 INTR gated by OUT2 */
    DOSVM_IRQ_NE2000 = 1u << 2,  /* DP8390 INT: ISR & IMR */
    DOSVM_IRQ_KBD = 1u << 3,     /* 8042 OBF with the command byte's INT */
    DOSVM_IRQ_FDC = 1u << 4,     /* 82077AA INT gated by DOR DMAGATE */
};
void dosvm_irq_line(struct dosvm *, unsigned irq, unsigned source, bool high);
void dosvm_perf_report(struct dosvm *);
void dosvm_fullscreen_io_progress(struct dosvm *);
void dosvm_fullscreen_video(struct dosvm *);
void dosvm_perf_dump(struct dosvm *);
void dosvm_startup_report(struct dosvm *, bool force);
struct dosvm *dosvm_lookup(struct dosvm_key);
int dosvm_vga_init(struct dosvm *);
void cvbios_init_point(const cvbios *);
int dosvm_vga_port(struct dosvm *, uint16_t, unsigned, bool, uint32_t *, void *);
int dosvm_vga_bios(struct dosvm *, struct v86_frame *);
struct ciuki_rect;
void dosvm_vbe_init(struct dosvm *);
bool dosvm_vbe_backing(struct dosvm *);
int dosvm_vbe_bios(struct dosvm *, struct v86_frame *);
/* fx-dosvesa2: the 4F0Ah entries, reached from the host stubs DPMI_PM_VBE_*. */
int dosvm_vbe_pm_window(struct dosvm *, struct v86_frame *);
int dosvm_vbe_pm_start(struct dosvm *, struct v86_frame *);
int dosvm_vbe_pm_palette(struct dosvm *, struct v86_frame *);
bool dosvm_fullscreen_palette_ports(const struct dosvm *, bool refused);
bool dosvm_fullscreen_vbe_status(struct dosvm *, uint8_t *);
void dosvm_vbe_update(struct dosvm *);
int dosvm_vbe_fullscreen_restore(struct dosvm *, bool restore_crtc);
int dosvm_fullscreen_vbe_begin(struct dosvm *);
void dosvm_fullscreen_vbe_end(struct dosvm *, int acquired);
int dosvm_vbe_map(struct dosvm *, struct v86_frame *, unsigned);
bool dosvm_vbe_dirty(struct dosvm *, bool clear);
bool dosvm_vbe_direct_enter(struct dosvm *);
void dosvm_vbe_direct_withdraw(struct dosvm *);
/* False means another continuation still owns copy-back/PTE restoration. */
bool dosvm_vbe_direct_revoke(struct dosvm *);
/* One page at a time, with no yield while borrowing the provider alias.
 * 0: outside direct range, 1: copied, negative: withdrawing, retry later. */
int dosvm_vbe_direct_transfer(struct dosvm *, uint32_t, void *, unsigned, bool);
int dosvm_vbe_flush(struct dosvm *, bool force);
int dosvm_vbe_present(struct dosvm *, int (*)(void *, unsigned, const void *, unsigned),
                      void *, uint64_t, struct ciuki_rect *);
/* war2vbe: VBE windowed model. dosvm_vbe_window() translates a guest
 * A0000h-AFFFFh address to the VBE buffer while a windowed VBE mode is set
 * (false otherwise, and while the VGA BIOS runs); dosvm_vbe_frame() is the
 * physical frame of a buffer page (0 if absent); dosvm_vbe_mark() sets the
 * D bit of buffer pages written through the window or by the kernel;
 * dosvm_vga_bank_collect() moves the open window's D bits to the buffer. */
#define DOSVM_VBE_WINDOW_FUNCTION 0x0104u /* F000:0104, 4F01h WinFuncPtr */
#define DOSVM_VBE_PM_TABLE 0x3D00u        /* F000:3D00, beyond the complete mode list */
#define DOSVM_VBE_FIRMWARE_TEXT 0x3E00u   /* F000:3E00, four 64-byte firmware strings (fx-vbefull) */
bool dosvm_vbe_window(const struct dosvm *, uint32_t linear, uint32_t *buffer);
uint32_t dosvm_vbe_frame(struct dosvm *, unsigned page);
void dosvm_vbe_mark(struct dosvm *, unsigned page, uint32_t pages);
void dosvm_vga_bank_collect(struct dosvm *);
int dosvm_vbe_capture(struct dosvm *, int (*)(void *, unsigned, const void *, unsigned),
                      void *, uint64_t, struct ciuki_rect *);
#define DOSVM_VBE_MODE_RETRY_MS 750u
int dosvm_fullscreen_mode_begin(struct dosvm *);
void dosvm_fullscreen_mode_changed(struct dosvm *);
void dosvm_fullscreen_view_changed(struct dosvm *);
/* fx-22: true when the calling task may use the physical aperture for this
 * full-screen owner now (its continuation before the revoke, or the switch
 * service); a write marks the pages it touches dirty. */
bool dosvm_fullscreen_aperture(struct dosvm *, uint32_t linear, unsigned bytes, bool write);
/* fx-22: a switch transaction holds this VM (entry/return in progress). */
bool dosvm_fullscreen_pinned(const struct dosvm *);
/* A runnable VGA owner whose physical lease permits optional port replay. */
bool dosvm_fullscreen_vga_lease(const struct dosvm *);
/* fx-22: the calling task is running the switch transaction itself. */
bool dosvm_fullscreen_service(void);
#define DOSVM_FULLSCREEN_PIN_WAIT_MS 3000u
bool dosvm_shell_idle(const struct dosvm *);
/* fx-batchpause: the shell-state announcement (DH of the INT 2Fh call). */
#define DOSVM_SHELL_BUSY 0u    /* a command line was taken and runs */
#define DOSVM_SHELL_PROMPT 1u  /* waiting for an interactive command line */
#define DOSVM_SHELL_BATCH 2u   /* a batch file started or ended */
void dosvm_shell_state(struct dosvm *, unsigned state, unsigned batch);
bool dosvm_program_returned(const struct dosvm *);
bool dosvm_shell_ready(const struct dosvm *);
bool dosvm_compat_rte200(struct dosvm *, struct v86_frame *);
int dosvm_vga_fault(struct dosvm *, struct v86_frame *);
void dosvm_vga_burst(struct dosvm *, struct v86_frame *);
/* f3-06: a ring-3 DPMI client's access to the supervisor-only window. */
int dosvm_vga_fault_pm(struct dosvm *, struct v86_frame *);
/* f3-06: open, move or close the direct plane window for the current VGA
 * state; sync harvests stored pages for the presenter (and closes the
 * window, restoring the VM's own frames, if unmap). */
void dosvm_vga_direct(struct dosvm *);
/* fx-doomwin: plane selects retired by dosvm_trap_fast (dosvm_vga.c). */
bool dosvm_vga_select_ok(const struct dosvm *, uint16_t port, unsigned width, uint32_t value);
void dosvm_vga_select_fast(struct dosvm *, uint16_t port, unsigned width, uint32_t value);
void dosvm_vga_sync(struct dosvm *, bool unmap);
/* Close only the linear window before a consumer uses/modifies the planes. */
void dosvm_vga_model(struct dosvm *);
/* Eligible protection fault: open the linear window and retry the CPU cycle. */
bool dosvm_vga_retry(struct dosvm *, uint32_t address, uint32_t instruction, bool pm);
/* Writes changed rows of the 640x480 frame through row(arg, y, pixels, bytes).
 * Returns 1 with *damage set when rows changed, 0 when nothing changed or the
 * frame period has not elapsed, or the negative row-writer error. */
struct ciuki_rect;
/* Row callback: negative error, zero written, positive already identical. */
int dosvm_vga_present(struct dosvm *, int (*row)(void *, unsigned, const void *, unsigned),
                      void *, uint64_t tick, struct ciuki_rect *damage);
/* Same complete scan as frame_digest, optionally retaining those exact rows. */
int dosvm_frame_capture(struct dosvm *, uint64_t, struct dosvm_frame *,
                        int (*row)(void *,unsigned,const void *,unsigned),void *);
uint8_t dosvm_vga_status(struct dosvm *, uint64_t tick);
/* fx-war2ret: VR/DE of a trapped status read in a VGA full screen. */
void dosvm_fullscreen_status(struct dosvm *, uint16_t port, unsigned width, uint32_t *value);
int dosvm_disk_open(struct dosvm *, const char *base);
/* fx-4: the same, naming the failed step (a static string) for the
 * creation refusal record. */
int dosvm_disk_open_step(struct dosvm *, const char *base, const char **step);
/* fx-relbeta2: v->disk_sectors from the open base's BPB/MBR (v->base,
 * v->base_sectors and v->disk_table set); -EINVAL for any other layout. */
int dosvm_disk_base_geometry(struct dosvm *);
/* Fallible orderly preparation; retains all files and provider ownership. */
int dosvm_disk_seal(struct dosvm *);
int dosvm_disk_close(struct dosvm *, bool forced);
#include "dosvm_image.h" /* fx-4b */
int dosvm_bios_init(struct dosvm *);
void dosvm_bios_clock(struct dosvm *);
/* fx-fsload: INT 21h AH=2Ch for a protected-mode caller, answered from the
 * virtual BIOS clock (dosvm_bios.c); false: reflect to real mode. */
bool dosvm_dos_time(struct dosvm *, struct v86_frame *);
bool dosvm_bios_time(struct dosvm *, struct v86_frame *);
bool dosvm_mouse_query(struct dosvm *, struct v86_frame *);
/* fx-fsload: the bound unified kernel's own INT 21h entry (dos_file_vm.c). */
bool dosvm_file_kernel_int21(const struct dosvm *, uint32_t vector) __attribute__((weak));
int dosvm_io(void *, uint16_t, unsigned, bool, uint32_t *);
bool dosvm_io_hot(struct dosvm *,uint16_t,unsigned,bool,uint32_t *,int *);
void dosvm_putchar(struct dosvm *, uint8_t, uint8_t);
int dosvm_wait(struct dosvm *, bool keyboard, uint64_t deadline);
void dosvm_input_poll(struct dosvm *);
void dosvm_idle_wake(struct dosvm *);
/* fx-kfix-r7: sample the idle event count, then block like HLT until an
 * event after that sample, a virtual IRQ or the PIT deadline. */
uint32_t dosvm_idle_events(const struct dosvm *);
void dosvm_idle_block(struct dosvm *, uint32_t events);
void dosvm_present_notify(struct dosvm *);
void dosvm_present_checkpoint(struct dosvm *);
/* fx-doswin3: whether VGA stores and register writes (vga.changes) alone
 * wake the presenter: not while a graphics-mode guest is page flipping,
 * when only the displayed page's own changes do (dosvm_client.c
 * present_events). Text modes (hardware scrolling) keep the store wake. */
static inline bool dosvm_present_store_wake(const struct dosvm *v, uint64_t tick)
{
    return !(v->video_flip_seen && !v->vbe_mode && !v->video_geometry.text &&
             tick - v->video_flip_tick <= v->video_flip_hold_ms);
}
#include "dosvm_clock.h" /* fx-9 VM clock task */
_Static_assert(DOSVM_CLOCK_SLOTS == DOSVM_LIMIT, "vm-clock serves every VM slot");
_Static_assert(DOSVM_CLOCK_TURNS == DOSVM_AUDIO_SLICE / DOSVM_AUDIO_TURN + 2u, "vm-clock turns per tick");
unsigned dosvm_vga_period_ms(struct dosvm *);
uint64_t dosvm_vga_period_us(struct dosvm *, uint64_t tick);
uint64_t dosvm_vga_next_due(uint64_t due_us, uint64_t period_us, uint64_t tick);
/* fx-egavideo: the window's polled CRTC latch expired with a start or pan
 * change not yet shown (dosvm_vga.c); a presenter wake. */
bool dosvm_vga_latch_expired(const struct dosvm *, uint64_t tick);
int dosvm_keyboard_refresh(struct dosvm *);
static inline const char *dosvm_probe(const struct dosvm *v)
{ return v->probe ? v->probe : "vm-boot"; }
/* The VM's trapped VGA ports reach the VGA model: in the window, and in a
 * VBE full screen, whose scanout is the kernel's copy of the VM's buffer
 * and palette (dosvm_fullscreen.c linear transport). Only a VGA-mode full
 * screen sends standard cycles to the adapter through the trapped shadow
 * (dosvm_vga_port -> dosvm_fullscreen_port); only read-only aliases pass
 * the I/O bitmap. Its live owner can use the same bounded port batching:
 * every access still validates the lease and updates hardware/shadow.
 * fx-acc19: the old !fullscreen guard left these newly trapped accesses
 * on the ordinary path, slowing fades and changing menu/input timing.
 * T23 c42f556e
 * (docs/validation/t23-war2-fullscreen-2026-10-25.md): the fx-27 lean exits
 * and DAC bursts, gated on !fullscreen, left every 3C9h OUT of Warcraft II
 * in 101h full screen on the ordinary exit path (21.8 us against 4.6 us). */
static inline bool dosvm_vga_ports_batchable(const struct dosvm *v)
{
    return !v->fullscreen || v->vbe_mode || dosvm_fullscreen_vga_lease(v);
}
/* Low page protection: the VGA window A0000h-BFFFFh is supervisor-only so
 * every guest access faults into the f3-02 model; ROM/stub pages read-only;
 * DPMI MS-DOS translation buffer and real-mode host stack pages
 * (C2000h-C7FFFh, fx-dpmi21) writable. Shared by creation and EMS teardown. */
static inline uint32_t dosvm_low_flags(unsigned page)
{
    if (page >= 0xA0 && page < 0xC0) return PTE_W; /* guest #PF -> model */
    if (page >= DPMI_TLB_PAGE && page < DPMI_RSTACK_PAGE + DPMI_RSTACK_PAGES) return PTE_U | PTE_W;
    if ((page >= 0xC0 && page < 0xC9) || (page >= 0xF0 && page < 0x100)) return PTE_U;
    return PTE_U | PTE_W;
}
/* fx-bc-dos3 (dosvm_protect.inc): install the page-level Protected map
 * once, after the DFV2 final bind; every protected page starts read-only.
 * 0, or -EINVAL for a map without a protected page or system span. */
int dosvm_protect_arm(struct dosvm *, const struct dosvm_wp_map *);
/* Shared DPMI helpers (one translation unit in the host harness). */
static inline unsigned dpmi_width(const struct dosvm *v) { return v->dpmi.bits32 ? 4 : 2; }
static inline uint8_t dpmi_id(const struct dosvm *v) { return (uint8_t)v->dpmi.clients; }
static inline void dpmi_gprs(struct v86_frame *dst, const struct v86_frame *src)
{
    dst->tf.eax = src->tf.eax; dst->tf.ebx = src->tf.ebx; dst->tf.ecx = src->tf.ecx;
    dst->tf.edx = src->tf.edx; dst->tf.esi = src->tf.esi; dst->tf.edi = src->tf.edi;
    dst->tf.ebp = src->tf.ebp;
}
/* dpmi.c entry points used by the monitor */
int dpmi_v86_int(struct dosvm *, struct v86_frame *, uint8_t vector);
int dpmi_v86_stub(struct dosvm *, struct v86_frame *);
int dpmi_pm_trap(struct dosvm *, struct v86_frame *, uint32_t cr2, uint32_t dr6);
bool dpmi_lean_eligible(const struct dosvm *, const struct v86_frame *);
bool dpmi_lean_quiet(const struct dosvm *, const struct v86_frame *);
void dpmi_lean_retire(struct dosvm *, const struct v86_frame *);
bool dpmi_lean_trace_holds(const struct dosvm *, const struct v86_frame *);
void dpmi_lean_trace_resume(struct dosvm *, const struct v86_frame *);
bool dpmi_pm_interrupt_fast(struct dosvm *, struct v86_frame *, uint8_t vector);
bool dpmi_lean_flags(struct dosvm *, struct v86_frame *, const struct dpmi_seg *, uint8_t op);
void dpmi_entry_flags(struct dosvm *, struct v86_frame *, const struct dpmi_seg *, uint8_t op);
int dpmi_io_repeat(struct dosvm *, struct v86_frame *);
int dpmi_deliver(struct dosvm *, struct v86_frame *);
void dpmi_flags_boundary(struct dosvm *, struct v86_frame *);  /* fx-tfleak: before a callback/IRQ frame */
void dpmi_close(struct dosvm *);
void dpmi_watch_hits(struct dosvm *, uint32_t dr6);
uint32_t dpmi_debug_status(const struct dosvm *, uint32_t dr6);
uint32_t dpmi_fault_linear(struct dosvm *, const struct v86_frame *);
int dpmi_rom_init(struct dosvm *);
void dpmi_info_fill(struct dosvm *, struct dpmi_info *);
int dosvm_game_ports_apply(struct dosvm *);
int dosvm_game_ports_close(struct dosvm *);
int dosvm_game_printer_bios(struct dosvm *, unsigned, uint8_t);
int dosvm_file_session(struct dosvm *,char *,unsigned,uint32_t *) __attribute__((weak));
/* fx-bc-dospipe: the bound unified kernel's return code (SDA+14h). */
int dosvm_file_return_code(struct dosvm *,uint16_t *) __attribute__((weak));
uint16_t dosvm_file_current_psp(struct dosvm *) __attribute__((weak));
/* fx-bc-dospipe: drop the owner's retained pipe ends (dosvm_client.c). */
void dosvm_stdio_release(struct dosvm *) __attribute__((weak));
#endif

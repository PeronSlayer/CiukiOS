/* Per-VM VGA bus, synthetic INT 10h, guarded A0000-BFFFF faults and the
 * window presenter. Windowed operation never uses physical VGA or firmware;
 * the full-screen adapter synchronizes hardware around synthetic INT 10h.
 * Sources/decisions: docs/design/f3-acceptance.md#f3-02.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/abi.h>
#include <ciuki/sha256.h>
#include <ciuki/vga_ports.h>
#include "dosvm_internal.h"
#include "vga_presenter.h"

#define VIDEO_LINEAR 5u
#define VIDEO_BANK 6u      /* war2vbe: 64 KiB of the VBE buffer (window A) */
static void video_direct(struct dosvm *, bool port_timed);
static void video_collect(struct dosvm *, bool planes);

static bool vram(uint32_t address) { return address >= 0xA0000 && address < 0xC0000; }

/* Guest-originated cycles: aperture reads load the VGA latches, exactly as a
 * CPU read does on hardware. Kernel-side dosvm_read() peeks instead. */
static int video_read(void *arg, uint32_t address, uint8_t *value)
{
    struct dosvm *v = arg;
    uint32_t window;
    /* war2vbe: a windowed VBE mode's A0000h-AFFFFh cycles address the VBE
     * buffer (dosvm_read translates them), not the VGA planes. */
    if (vram(address) && !dosvm_vbe_window(v, address, &window)) {
        dosvm_vga_model(v);
        *value = cvga_read_vram(&v->vga, address); return 0;
    }
    int e = dosvm_read(v, address, value, 1);
    if (e) v->video_bus_fault = true;
    return e;
}
static int video_write(void *arg, uint32_t address, uint8_t value)
{
    struct dosvm *v = arg;
    int e = dosvm_write(v, address, &value, 1);
    if (e) v->video_bus_fault = true;
    return e;
}
static int video_fetch(void *arg, uint32_t address, uint8_t *value)
{
    if (vram(address)) return -EFAULT; /* no instruction fetch from the aperture */
    return video_read(arg, address, value);
}

/* Input status 1 (3BAh/3DAh). Bit 0 is the inverted display enable (set in
 * horizontal and vertical blanking), bit 3 the vertical sync (FreeVGA, Input
 * Status #1). Each frame of the programmed timing ends with the vertical
 * non-display region: display disabled before the sync, the sync, display
 * disabled after it. id's VL_SetScreen (Wolf3D ID_VL_A.ASM) leaves its loop
 * only on five successive reads with bit 0 set and bit 3 clear (the bottom
 * of the screen) when its TimeCount escape cannot fire, as in SignonScreen
 * before SD_Startup; the former model (sync in the last 3 of every 33 host
 * ticks, bit 0 alternating otherwise) never gave two such reads in a row and
 * Wolf3D spun at VW_SetScreen(0x8000,0) (wolf3d-qemu-t23, 2026-10-12).
 * The frame schedule follows the host tick (1 kHz, independent of the
 * guest's IF): one frame per programmed vertical total (CR06, CR07 bits 0
 * and 5, plus 2) at the 31.469 kHz line rate of every standard VGA mode,
 * i.e. 70.09 Hz for 449-line modes (text, 13h, Mode Y) and 59.94 Hz for
 * 525-line modes (12h, Mode X). The model's 8-dot text clocks are a
 * presenter choice (dosvm_vga_bios), so the dot clock is not used. Each
 * region of the vertical blank lasts a minimum number of reads, so any
 * poller sees it whatever the trap cost. In the active period bit 0
 * alternates on successive reads, standing in for horizontal blanking. */
#define VGA_BLANK_TOP 16u
#define VGA_BLANK_SYNC 4u
#define VGA_BLANK_BOTTOM 16u
#define VGA_LINE_HZ 31469u
static uint64_t vga_frame_us(const cvga_state *g)
{
    uint64_t lines = (uint64_t)g->crtc[6] + ((g->crtc[7] & 1u) << 8) + ((g->crtc[7] & 0x20u) << 4) + 2;
    if (lines < 262) lines = 449;                 /* unprogrammed or nonsensical: 70 Hz */
    return lines * 1000000u / VGA_LINE_HZ;
}
/* fx-doswin3 round 3: how long after a CRTC start-address change only the
 * displayed page wakes the presenter (dosvm_present_store_wake): twice the
 * gap since the previous change, at least one refresh, at most
 * DOSVM_FLIP_HOLD_MS (Windows 9x refreshed a windowed DOS display every
 * WindowUpdateTime, 50 ms by default). A first or single change holds for
 * one refresh; fizzles, menus and pause screens that draw into the shown
 * page without a flip appear after at most that hold. */
static unsigned flip_hold_ms(uint64_t gap_us, uint64_t period_us)
{
    uint64_t hold = gap_us > DOSVM_FLIP_HOLD_MS * 1000u ? DOSVM_FLIP_HOLD_MS * 1000u : 2 * gap_us;
    if (hold < period_us) hold = period_us;
    if (hold > DOSVM_FLIP_HOLD_MS * 1000u) hold = DOSVM_FLIP_HOLD_MS * 1000u;
    return ((uint32_t)hold + 999u) / 1000u;
}
/* fx-egavideo: a latch that changed what the window shows wakes the
 * presenter, as the start write it latches did (dosvm_client.c). */
static void video_latch_changed(struct dosvm *v, const cvga_latch *was)
{
    if (was->start == v->video_latch.start && was->pel_pan == v->video_latch.pel_pan &&
        was->byte_pan == v->video_latch.byte_pan) return;
    v->video_latch_seq++;
    dosvm_present_notify(v);
}
uint8_t dosvm_vga_status(struct dosvm *v, uint64_t tick)
{
    uint8_t physical;
    if (dosvm_fullscreen_vbe_status(v,&physical)) return physical;
    if (!v->fullscreen || !v->vbe_hardware) dosvm_vbe_update(v);
    uint64_t now = tick * 1000u;
    if (v->video_blank || now >= v->video_vblank_us) {
        unsigned step = v->video_blank++;
        if (step < VGA_BLANK_TOP) return 1;
        /* fx-egavideo: the CRTC latches the start address at the start of
         * vertical retrace and the pel pan at its end (virtual_vga.h
         * cvga_latch): the frame the window shows next uses these. A pel
         * pan the guest writes while these reads report retrace is taken
         * too (dosvm_vga_port): it precedes the retrace's end. */
        if (step == VGA_BLANK_TOP) {
            cvga_latch was = v->video_latch;
            cvga_scan_latch(&v->vga, &v->video_latch);
            v->video_latch_us = now ? now : 1;
            video_latch_changed(v, &was);
        }
        if (step == VGA_BLANK_TOP + VGA_BLANK_SYNC) {
            cvga_latch was = v->video_latch;
            v->video_latch.pel_pan = (uint8_t)(v->vga.attr[19] & 15);
            video_latch_changed(v, &was);
        }
        if (step < VGA_BLANK_TOP + VGA_BLANK_SYNC) return 9;
        if (step < VGA_BLANK_TOP + VGA_BLANK_SYNC + VGA_BLANK_BOTTOM) return 1;
        /* Next frame's blank: one period after this one was due, or the
         * next due time after now when polling stopped for longer. */
        v->video_blank = 0;
        const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
        uint64_t period = m ? (v->vbe_frame_us ? v->vbe_frame_us : dos_video_frame_us(m)) : vga_frame_us(&v->vga);
        uint64_t next = v->video_vblank_us + period;
        v->video_vblank_us = next > now ? next : now + period - (now - next) % period;
    }
    return (v->video_hsync++ & 1) ? 1 : 0;
}

static unsigned video_register(const cvga_state *v, unsigned p)
{
    if (p == 0x3C4) return DOSVM_VGA_SR_INDEX;
    if (p == 0x3C5) return v->seq_index == 2 ? DOSVM_VGA_SR_MASK : DOSVM_VGA_SR_OTHER;
    if (p == 0x3CE) return DOSVM_VGA_GC_INDEX;
    if (p == 0x3CF) return v->gc_index == 4 ? DOSVM_VGA_GC_READ :
                           v->gc_index == 5 ? DOSVM_VGA_GC_MODE : DOSVM_VGA_GC_OTHER;
    if (p == 0x3D5 || p == 0x3B5) return DOSVM_VGA_CRTC;
    if (p >= 0x3C6 && p <= 0x3C9) return DOSVM_VGA_DAC;
    return DOSVM_VGA_OTHER;
}
/* f3-19: a map-mask (SR02), read-map-select (GR04) or graphics-mode (GR05)
 * data write: the register update and, when the CPU's plane window changes,
 * one 16-PTE exchange. Shared by dosvm_vga_port and dosvm_vga_select_fast. */
static void video_select(struct dosvm *v, unsigned p, uint8_t byte)
{
    uint8_t data = byte & (p == 0x3C5 ? 15 : v->vga.gc_index == 4 ? 3 : 0x7B);
    uint8_t old = p == 0x3C5 ? v->vga.seq[2] : v->vga.gc[v->vga.gc_index];
    bool was_read = v->video_read_window;
    vga_written_port(&v->video_written, &v->vga, (uint16_t)p, data); /* fx-egavideo round 2 */
    if (p == 0x3C5) v->video_read_window = false;
    else if (v->vga.gc_index == 4 && cvga_direct_read_plane(&v->vga) >= 0)
        v->video_read_window = true;
    if (data != old || was_read != v->video_read_window) {
        dosvm_vga_model(v); /* linear backing uses the OLD memory state */
        cvga_write_port(&v->vga, (uint16_t)p, data);
        video_direct(v, true);
    }
}
/* fx-doomwin: the plane selects dosvm_trap_fast retires at trap entry,
 * physical IF clear for the whole exit. An unchained planar VGA in the
 * window (not a full screen, not VBE, chain-4 off, the CPU window closed
 * or on one plane) takes only sequencer/graphics-controller index writes
 * and the f3-19 data writes above: an OUT DX,AL to 3C4h/3CEh, to 3C5h with
 * index 2, to 3CFh with index 4 or 5, or an OUT DX,AX to 3C4h with AL=2 or
 * to 3CEh with AL=4/5. With chain-4 off cvga_direct_linear is false (it
 * requires SR04 bits 1-3), so the window never becomes the linear backing
 * here: no harvest or 64 KiB chain-4 seed (up to 512 us, dosvm_vga_sync),
 * only the bounded 16-entry exchange (vmm.c as_replace_pages). The state
 * reached is exactly dosvm_vga_port's for the same bytes;
 * dosvm_vga_select_ok decides, without changing anything. Windows 3.x/9x's
 * VDD likewise traps the ports of a windowed VM, keeps their values and
 * maps the video pages its virtual controller state selects (Windows 3.0
 * DDK, Virtual Device Adaptation Guide, 18.1.3 "VDD I/O Trapping and Hooked
 * Pages"); DOSBox (vga_seq.cpp write_p3c5) and QEMU (vga.c
 * vga_ioport_write) also only store SR02 and apply it at each emulated
 * store. */
bool dosvm_vga_select_ok(const struct dosvm *v, uint16_t port, unsigned width, uint32_t value)
{
    if (v->vbe_mode || !v->as.pd_phys || (v->launch_exec && !v->launch_ready)) return false;
    uint8_t low = (uint8_t)value;
    /* fx-img25-a: Duke's OUT DX,AX still traps at the index port. A live
     * VGA owner can retire its standard pair at entry, through the SAME
     * physical handler as the lean exit. Never mask an extension index
     * into a standard register; it keeps the ordinary extension filter.
     * Sources/decision: docs/validation/fx-25-duke3c4.md. */
    if (v->fullscreen)
        return width == 2 && v->task == g_current && dosvm_fullscreen_vga_lease(v) &&
            ((port == 0x3C4 && low < ARCH_VGA_SEQ_STANDARD) ||
             (port == 0x3CE && low < ARCH_VGA_GC_STANDARD));
    if (v->video_direct >= VIDEO_LINEAR || (v->vga.seq[4] & 8)) return false;
    return width == 1 ? port == 0x3C4 || port == 0x3CE ||
        (port == 0x3C5 && v->vga.seq_index == 2) ||
        (port == 0x3CF && (v->vga.gc_index == 4 || v->vga.gc_index == 5)) :
        width == 2 && ((port == 0x3C4 && (low & 7) == 2) ||
                       (port == 0x3CE && ((low & 15) == 4 || (low & 15) == 5)));
}
void dosvm_vga_select_fast(struct dosvm *v, uint16_t port, unsigned width, uint32_t value)
{
    if (v->fullscreen) {
        /* The lease was checked with physical IF clear. Preserve the
         * shadow, index/data order and immediate data-port permissions;
         * capture reads direct data writes back exactly as before. */
        (void)dosvm_fullscreen_port(port, width, true, &value);
        return;
    }
    uint64_t begin = dosvm_perf_stamp();
    unsigned remaps = v->perf.port_remaps, reg = 0;
    for (unsigned i = 0; i < width; i++) {
        unsigned p = port + i;
        uint8_t byte = (uint8_t)(value >> (8 * i));
        reg = video_register(&v->vga, p);
        v->perf.vga_reg = reg; v->perf.port_count[reg]++;
        if (p == 0x3C4 || p == 0x3CE) cvga_write_port(&v->vga, (uint16_t)p, byte);
        else video_select(v, p, byte);
    }
    uint64_t elapsed = dosvm_perf_stamp() - begin;
    v->perf.port_cycles[reg] += elapsed;
    if (v->perf.port_remaps != remaps) v->perf.remap_cycles += elapsed;
}
int dosvm_vga_port(struct dosvm *v, uint16_t port, unsigned width,
                      bool write, uint32_t *value, void *arg)
{
    (void)arg;
    uint32_t result = 0;
    if (v->fullscreen && !v->vbe_mode) {
        int e = dosvm_fullscreen_port(port,width,write,value);
        if (!e && !write) dosvm_fullscreen_status(v,port,width,value); /* fx-war2ret */
        if (!e && ((port >= 0x3C6 && port <= 0x3C9) ||
            (!write && (port == 0x3DA || port == 0x3BA)))) v->video_dac_burst = true;
        return e;
    }
    /* Indexed OUTW/OUTD address consecutive ports, low byte first. Bytes past
     * the registered 3B0h-3DFh range belong to no device: all ones/ignored. */
    bool window = false;
    for (unsigned i = 0; i < width; i++) {
        unsigned p = port + i;
        uint8_t byte = 0xFF;
        if (p <= 0x3DF) {
            /* fx-dosvesa: a port the VBE owner holds goes to the adapter. */
            if (v->fullscreen && (p == 0x3BA || p == 0x3DA || (p >= 0x3C6 && p <= 0x3C9))) {
                byte = (uint8_t)(*value >> (8 * i));
                if (dosvm_fullscreen_linear_port(v, p, write, &byte)) {
                    result |= (uint32_t)byte << (8 * i);
                    continue;
                }
                byte = 0xFF;
            }
            if (write) {
                unsigned reg = video_register(&v->vga, p);
                if (p == 0x3C8 || p == 0x3C9) v->video_dac_burst = true; /* fx-27 */
                if (p==0x3C6 || p==0x3C8 || p==0x3C9) {
                    /* No paging, geometry lookup or pair of serialized
                     * clocks for each palette component. The enclosing
                     * exit still measures the whole burst's actual cost. */
                    v->perf.vga_reg=reg; v->perf.port_count[reg]++;
                    uint8_t data=(uint8_t)(*value>>(8*i));
                    uint32_t before=v->vga.display_changes;
                    if (!dosvm_fullscreen_dac_write(v,(uint16_t)p,data)) {
                        vga_written_port(&v->video_written,&v->vga,(uint16_t)p,data); /* fx-egavideo round 2 */
                        cvga_write_port(&v->vga,(uint16_t)p,data);
                    }
                    if (v->fullscreen_retry && before!=v->vga.display_changes) {
                        const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
                        if (m && m->bpp==8) dosvm_fullscreen_video(v);
                    }
                    continue;
                }
                uint64_t begin = dosvm_perf_task_clock();
                v->perf.vga_reg = reg; v->perf.port_count[reg]++;
                /* f3-19: the common data-port path. A single-plane change
                 * runs just the register update and one PTE batch. Indexed
                 * OUTW arrives here low byte first through the same loop. */
                bool fast = (p == 0x3C5 && v->vga.seq_index == 2) ||
                    (p == 0x3CF && (v->vga.gc_index == 4 || v->vga.gc_index == 5));
                if (fast && (!v->launch_exec || v->launch_ready)) {
                    unsigned remaps = v->perf.port_remaps;
                    video_select(v, p, (uint8_t)(*value >> (8 * i)));
                    uint64_t elapsed = dosvm_perf_task_clock() - begin;
                    v->perf.port_cycles[reg] += elapsed;
                    /* Share the enclosing clock pair: remap attribution
                     * includes register update/selection on this path. */
                    if (v->perf.port_remaps != remaps) v->perf.remap_cycles += elapsed;
                    continue;
                }
                /* f3-07: harvest using the OLD memory state. DAC and CRTC
                 * start-address writes remain ordinary trapped port cycles. */
                uint8_t data = (uint8_t)(*value >> (8 * i));
                bool crtc = p == 0x3D5 || p == 0x3B5;
                bool flip = crtc && (v->vga.crtc_index == 0x0C || v->vga.crtc_index == 0x0D);
                unsigned old_start = (unsigned)v->vga.crtc[0x0C] * 256u + v->vga.crtc[0x0D];
                bool mode = crtc && v->vga.crtc_index < ARRAY_SIZE(v->vga.crtc) &&
                    v->vga.crtc_index != 0x0C && v->vga.crtc_index != 0x0D &&
                    data != v->vga.crtc[v->vga.crtc_index];
                bool access = (p == 0x3C2 && data != v->vga.misc) ||
                    (p == 0x3C3 && (data & 1) != v->vga.enable) ||
                    (p == 0x3C5 && v->vga.seq_index < ARRAY_SIZE(v->vga.seq) && data != v->vga.seq[v->vga.seq_index]) ||
                    (p == 0x3CF && v->vga.gc_index < ARRAY_SIZE(v->vga.gc) && data != v->vga.gc[v->vga.gc_index]);
                if (mode || access) dosvm_vga_model(v);
                /* Completion must publish the last plane's D pages even
                 * before the native presenter next polls. Keep the window
                 * writable, including a redundant start-address write. */
                if (flip && v->video_direct == VIDEO_LINEAR && v->as.pd_phys) video_collect(v, false);
                /* Mode X/Y flips select the source without collecting D. */
                /* f3-06: a CRTC start-address-high store is a page flip
                 * (DOOM's I_FinishUpdate, Wolf3D's VW_UpdateScreen). */
                if ((p == 0x3D5 || p == 0x3B5) && v->vga.crtc_index == 0x0C) v->video_starts++;
                window |= access || mode;
                uint32_t display_before=v->vga.display_changes;
                bool pel_pan = p == 0x3C0 && v->vga.attr_data_phase && (v->vga.attr_index & 31) == 19;
                vga_written_port(&v->video_written, &v->vga, (uint16_t)p, data); /* fx-egavideo round 2 */
                cvga_write_port(&v->vga, (uint16_t)p, data);
                /* fx-egavideo: a pel pan written inside the virtual retrace
                 * belongs to the frame whose start was latched at its start. */
                if (pel_pan && v->video_blank > VGA_BLANK_TOP && v->video_blank <= VGA_BLANK_TOP + VGA_BLANK_SYNC) {
                    cvga_latch was = v->video_latch;
                    v->video_latch.pel_pan = (uint8_t)(v->vga.attr[19] & 15);
                    video_latch_changed(v, &was);
                }
                /* fx-egavideo: display changes that only a later latch shows. */
                if ((flip || pel_pan) && v->vga.display_changes != display_before) v->video_latched_writes++;
                /* Match the VBE full-screen first-frame rule: an effective
                 * 8-bit palette store is drawing; CRTC churn is not. */
                if (v->fullscreen_retry && (p==0x3C6 || p==0x3C9) &&
                    v->vga.display_changes!=display_before) {
                    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
                    if (m && m->bpp==8) dosvm_fullscreen_video(v);
                }
                if (flip && old_start != (unsigned)v->vga.crtc[0x0C] * 256u + v->vga.crtc[0x0D]) {
                    uint64_t now = g_ticks * 1000u, period = vga_frame_us(&v->vga);
                    v->video_flip_tick = g_ticks;
                    /* Low/high writes within half a refresh form one change.
                     * Two refresh-spaced transitions establish fast flipping;
                     * repeated writes of the same address never do. */
                    if (!v->video_flip_seen || now - v->video_flip_us >= period / 2) {
                        uint64_t gap = now - v->video_flip_us;
                        v->video_flip_run = v->video_flip_seen && gap >= period / 2 && gap <= period * 3 / 2 ?
                            v->video_flip_run + (v->video_flip_run < 2) : 0;
                        v->video_flip_hold_ms = flip_hold_ms(v->video_flip_seen ? gap : 0, period);
                        v->video_flip_us = now; v->video_flip_seen = true;
                    }
                }
                v->perf.port_cycles[reg] += dosvm_perf_task_clock() - begin;
            }
            /* Only input status 1 reads advance the status sequence (not
             * DAC, CRTC or other reads in the same range). */
            else {
                v->perf.vga_reg = video_register(&v->vga, p);
                /* Warcraft's VBE retrace waits dominate the non-DAC VGA
                 * exits in windows 5/6. The same bounded, read-only decoder
                 * can retire their TEST/branch/IN loop without a new #GP. */
                if (p==0x3DA || p==0x3BA) v->video_dac_burst=true;
                byte = cvga_read_port(&v->vga, (uint16_t)p,
                                      p == 0x3DA || p == 0x3BA ? dosvm_vga_status(v, g_ticks) : 0);
            }
        }
        result |= (uint32_t)byte << (8 * i);
    }
    if (!write) *value = result;
    /* Misc, sequencer and graphics-controller stores decide whether CPU
     * writes are a plain store into one plane (cvga_direct_plane). */
    if (window) dosvm_vga_direct(v);
    if (write && v->launch_exec && !v->launch_ready) {
        cvga_geometry geometry;
        if (cvga_get_geometry(&v->vga, &geometry) && !geometry.text) dosvm_launch_video(v);
    }
    return 0;
}

/* ---- f3-06 direct plane window ----
 * A protected-mode game (DOOM's I_UpdateBox: map mask 1/2/4/8, write mode
 * 0, 16-bit stores; Wolf3D's wall posts: one map-mask write per column)
 * stores each Mode X/Y plane tens of thousands of times per frame; one #PF
 * per store is far too slow. When cvga_direct_plane() reports that a CPU
 * write stores its byte unchanged into exactly one plane, the window pages
 * A0000h-AFFFFh map that plane of the VM's own model (cvga_state.plane,
 * page-aligned in struct dosvm) user-writable: stores land in the model's
 * memory, so the presenter, INT 10h and the emulator need no copy. A plane
 * switch only rewrites the 16 window PTEs. The CPU sets the dirty bit of
 * each stored page (Intel SDM Vol. 3A, 4.8); it is harvested into the
 * pending page bitmap when the window moves and into presenter granules
 * once per frame. Reads
 * through an open window return the mapped plane without loading the
 * latches: exact while read map select equals the mapped plane; a latch
 * copy (write mode 1), set/reset, logical operation, bit mask, read mode or
 * memory-map change closes the window first (all are port writes). */
#define DOSVM_PTE_DIRTY 0x040u
#define VIDEO_WINDOW_PAGE 0xA0u
#define VIDEO_WINDOW_PAGES 16u
_Static_assert(CVGA_PLANE_SIZE == VIDEO_WINDOW_PAGES * PAGE_SIZE, "one plane per window");
static uint32_t plane_frame(struct dosvm *v, unsigned plane, unsigned page)
{
    return V2P(&v->vga.plane[plane][page * PAGE_SIZE]) & ~0xFFFu;
}
static uint32_t video_frame(struct dosvm *v, unsigned want, unsigned page)
{
    if (want == VIDEO_BANK) return dosvm_vbe_frame(v, v->vbe_bank * VIDEO_WINDOW_PAGES + page);
    return want == VIDEO_LINEAR ? v->frames[VIDEO_WINDOW_PAGE + page] : plane_frame(v, want - 1, page);
}
/* war2vbe: every page of the selected bank is a resident buffer frame. */
static bool video_bank_ready(struct dosvm *v)
{
    if (!v->vbe_buffer.used || (v->vbe_bank + 1u) * VIDEO_WINDOW_PAGES > v->vbe_buffer.pages) return false;
    for (unsigned page = 0; page < VIDEO_WINDOW_PAGES; page++)
        if (!video_frame(v, VIDEO_BANK, page)) return false;
    return true;
}
/* Reuse the VM's own aperture pages, which normally stay supervisor-only.
 * The model uses physical offsets: chain-4 clears A0/A1 without shifting. */
/* F0-44 indivisible transaction envelope: the aperture is 16 * 4096
 * bytes regardless of VM quota. Scalar chain-4 conversion is charged at
 * 4x ordinary RAM copy (32 us/page), <=512 us per seed/harvest. A combined
 * harvest + seed + 64 mask updates + 32 PTE checks/updates is <=1280 us.
 * This is a host cost model, not physical qualification. Never yield while
 * plane state, dirty bits and window PTEs describe different generations. */
_Static_assert(VIDEO_WINDOW_PAGES == 16 && PAGE_SIZE == 4096, "VGA transaction bound");
static void video_linear_seed(struct dosvm *v)
{
    for (unsigned page = 0; page < VIDEO_WINDOW_PAGES; page++) {
        uint8_t *bytes = P2V(v->frames[VIDEO_WINDOW_PAGE + page]);
        for (unsigned i = 0; i < PAGE_SIZE; i++)
            bytes[i] = v->vga.plane[i & 3][(page * PAGE_SIZE + i) & ~3u];
    }
}
/* Dirty window pages -> model/presenter granules; clears D. Plane mappings
 * still store directly into the model; linear mappings deinterleave first. */
/* A plane switch records only page bits; it never copies or walks damage
 * granules. The next presenter/sync merges these with the currently open
 * plane. Stores already landed in the exact plane shadow. */
static uint32_t video_exchange(struct dosvm *v, unsigned want)
{
    uint32_t frames[VIDEO_WINDOW_PAGES], dirty = 0, accessed = 0;
    for (unsigned i = 0; i < VIDEO_WINDOW_PAGES; i++)
        frames[i] = want ? video_frame(v, want, i) : v->frames[VIDEO_WINDOW_PAGE + i];
    int e = as_replace_pages(&v->as, VIDEO_WINDOW_PAGE * PAGE_SIZE, frames,
                              VIDEO_WINDOW_PAGES, want ? PTE_U | (v->video_writable ? PTE_W : 0) : dosvm_low_flags(VIDEO_WINDOW_PAGE),
                              &dirty, &accessed);
    if (e) panic("dosvm: missing video window table");
    if (v->video_direct && v->video_direct < VIDEO_LINEAR)
        v->video_pending[v->video_direct - 1] |= (uint16_t)dirty;
    if (v->video_direct == VIDEO_BANK && dirty)
        dosvm_vbe_mark(v, v->vbe_bank_mapped * VIDEO_WINDOW_PAGES, dirty);
    if (v->video_direct && v->video_direct != VIDEO_BANK && !want && (accessed & ~dirty)) v->perf.latch_read_windows++;
    v->video_direct = want;
    if (want == VIDEO_BANK) v->vbe_bank_mapped = v->vbe_bank;
    return dirty;
}
/* fx-27: chain-4 stores stay in the linear backing until a model consumer
 * needs the planes. A collection only records the D pages: as "stale" (the
 * planes lack them) and as presenter damage. The presenter converts chained
 * rows straight from the linear backing, as DOSBox renders mode 13h from its
 * linear fastmem copy (vga_memory.cpp VGA_ChainedVGA_Handler writeCache).
 * Every consumer of the planes (dosvm_vga_model/sync, a window switch, the
 * presenter's planar path, snapshots) deinterleaves the stale pages first. */
static void video_linear_flush(struct dosvm *v)
{
    uint16_t stale = v->video_linear_stale;
    v->video_linear_stale = 0;
    for (unsigned i = 0; i < VIDEO_WINDOW_PAGES; i++) if (stale & (1u << i)) {
        cvga_store_chain4_span(&v->vga, i * PAGE_SIZE,
                               P2V(v->frames[VIDEO_WINDOW_PAGE + i]), PAGE_SIZE);
        v->perf.direct_pages++; v->video_linear_harvests++;
    }
}
static void video_collect(struct dosvm *v, bool planes)
{
    uint64_t begin = dosvm_perf_task_clock();
    uint32_t dirty = 0;
    if (v->video_direct) {
        if (as_replace_pages(&v->as, VIDEO_WINDOW_PAGE * PAGE_SIZE, 0,
                             VIDEO_WINDOW_PAGES, 0, &dirty, 0)) panic("dosvm: missing video window table");
        if (v->video_direct == VIDEO_BANK) {
            /* war2vbe: window stores are VBE buffer stores (presenter damage). */
            if (dirty) dosvm_vbe_mark(v, v->vbe_bank_mapped * VIDEO_WINDOW_PAGES, dirty);
            dirty = 0;
        }
        else if (v->video_direct < VIDEO_LINEAR)
            v->video_pending[v->video_direct - 1] |= (uint16_t)dirty;
        else if (dirty) {
            v->video_linear_stale |= (uint16_t)dirty;
            v->video_linear_damage |= (uint16_t)dirty;
            v->vga.changes++;
        }
    }
    if (planes) video_linear_flush(v);
    bool harvested = dirty != 0;
    for (unsigned plane = 0; plane < 4; plane++) {
        uint32_t pending = v->video_pending[plane];
        harvested |= pending != 0;
        for (unsigned i = 0; i < VIDEO_WINDOW_PAGES; i++) if (pending & (1u << i)) {
            memset(&v->vga.dirty[plane][i * (PAGE_SIZE / CVGA_DIRTY_GRANULE / 8)], 0xFF,
                   PAGE_SIZE / CVGA_DIRTY_GRANULE / 8);
            v->video_flushes++; v->perf.direct_pages++; v->vga.changes++;
        }
        v->video_pending[plane] = 0;
    }
    if (harvested) { v->perf.harvests++; dosvm_launch_video(v); }
    dosvm_present_notify(v);
    v->perf.harvest_cycles += dosvm_perf_task_clock() - begin;
}
/* Every page is published to the planes (the pre-fx-27 harvest). */
static void video_harvest(struct dosvm *v) { video_collect(v, true); }
void dosvm_vga_sync(struct dosvm *v, bool unmap)
{
    /* A VBE bank window may stay open in a linear (VBE) full screen. */
    if (v->fullscreen && v->video_direct != VIDEO_BANK) return;
    if (!v->as.pd_phys) return;
    /* VGA state/PTEs are thread-owned on this UP kernel. No scheduling
     * point in harvest/seed/exchange: the guest cannot run, while timer
     * and device IRQs can. In particular the 64 KiB chain-4 conversion
     * must never be enclosed in an IRQ lock. */
    video_harvest(v);
    if (unmap && v->video_direct) video_exchange(v, 0);
}
static void video_direct(struct dosvm *v, bool port_timed)
{
    /* war2vbe: a windowed VBE mode maps its bank in the window and in a
     * linear (VBE) full screen, whose aperture stays VM RAM; never while a
     * full-screen switch holds the VM (the switch restores the PTEs). */
    bool bank_mode = v->vbe_mode && !v->vbe_linear;
    if (v->fullscreen && (!bank_mode || v->fullscreen_hold)) return;
    if (!v->as.pd_phys || v->info.state >= DOSVM_STOPPING) return;
    unsigned want;
    bool writable;
    if (v->vbe_mode) {
        want = bank_mode && video_bank_ready(v) ? VIDEO_BANK : 0;
        writable = want != 0;
        if (want == v->video_direct && (want != VIDEO_BANK || v->vbe_bank_mapped == v->vbe_bank)) return;
    } else {
        int write_plane = cvga_direct_plane(&v->vga);
        int plane = v->video_read_window ? cvga_direct_read_plane(&v->vga) : write_plane;
        want = plane < 0 ? (cvga_direct_linear(&v->vga) ? VIDEO_LINEAR : 0) : (unsigned)plane + 1;
        writable = want && (!v->video_read_window || plane == write_plane || want == VIDEO_LINEAR);
        if (want == v->video_direct && writable == v->video_writable) return;
    }
    uint64_t begin = port_timed ? 0 : dosvm_perf_task_clock();
    /* Chained backing needs deinterleaving before memory state changes.
     * Single planes need only their D bitmap carried across the swap. */
    if (v->video_direct == VIDEO_LINEAR) video_harvest(v);
    if (want == VIDEO_LINEAR) video_linear_seed(v);
    v->video_writable = writable;
    video_exchange(v, want);
    v->perf.port_remaps++;
    if (want == VIDEO_LINEAR) v->video_linear_maps++;
    else if (want) v->video_maps++;
    if (!port_timed) v->perf.remap_cycles += dosvm_perf_task_clock() - begin;
}
void dosvm_vga_direct(struct dosvm *v) { video_direct(v, false); }
void dosvm_vga_model(struct dosvm *v)
{
    if (v->video_direct == VIDEO_LINEAR) dosvm_vga_sync(v, true);
}
/* war2vbe: the open bank window's D pages -> VBE buffer D bits, for the
 * presenter, the present sampler and the linear full-screen flush. */
void dosvm_vga_bank_collect(struct dosvm *v)
{
    if (v->video_direct != VIDEO_BANK || !v->as.pd_phys) return;
    uint32_t dirty = 0;
    if (as_replace_pages(&v->as, VIDEO_WINDOW_PAGE * PAGE_SIZE, 0, VIDEO_WINDOW_PAGES, 0, &dirty, 0))
        panic("dosvm: missing video window table");
    if (dirty) dosvm_vbe_mark(v, v->vbe_bank_mapped * VIDEO_WINDOW_PAGES, dirty);
}
bool dosvm_vga_retry(struct dosvm *v, uint32_t address, uint32_t instruction, bool pm)
{
    if (v->vbe_mode) {
        /* war2vbe: a windowed VBE mode opens its bank window on the first
         * guest access (and after a full-screen switch restored the PTEs);
         * linear VBE modes keep A0000h on the VGA model, as before. */
        if (v->vbe_linear || address < 0xA0000 || address >= 0xB0000 || vram(instruction) ||
            !v->as.pd_phys || v->info.state >= DOSVM_STOPPING) return false;
        if (v->video_direct == VIDEO_BANK) {
            uint32_t pte = 0;
            unsigned page = (address >> 12) - VIDEO_WINDOW_PAGE;
            as_lookup(&v->as, address & ~0xFFFu, &pte);
            if ((pte & PTE_U) && (pte & ~0xFFFu) == dosvm_vbe_frame(v, v->vbe_bank_mapped * VIDEO_WINDOW_PAGES + page))
                return false;
            v->vbe_bank_mapped = UINT16_MAX;
        }
        dosvm_vga_direct(v);
        if (v->video_direct != VIDEO_BANK) return false;
        v->video_faults++;
        if (pm) v->video_pm_faults++;
        return true;
    }
    if (v->video_direct || address < 0xA0000 || address >= 0xB0000 || vram(instruction) ||
        !cvga_direct_linear(&v->vga) || !v->as.pd_phys || v->info.state >= DOSVM_STOPPING) return false;
    dosvm_vga_direct(v);
    if (v->video_direct != VIDEO_LINEAR) return false;
    v->video_faults++;
    if (pm) v->video_pm_faults++;
    return true;
}

/* fx-dosvesa2: INT 10h services that neither read nor write the DAC nor
 * set a mode (which reloads it). A full-screen VBE owner holding its DAC
 * and Input Status 1 (Windows 98 VDD: the full-screen application owns the
 * adapter) keeps them across these. Before, every service but 4F07h took
 * them back: the DAC was read back and the ports trapped again on each
 * reflected display start or bank switch, and after FS_LINEAR_DAC_RECLAIMS
 * the session kept 03C9h/03DAh trapped (img55 trial: ~320 03C9h exits of
 * ~670 us each per 5 s window under policy=linear dac=hardware). */
static bool vga_bios_keeps_dac(unsigned ax)
{
    unsigned ah = ax >> 8, al = ax & 255;
    if (ah == 0x4F) return al == 0x00 || al == 0x01 || al == 0x03 || al == 0x05 || al == 0x06 ||
                           al == 0x07 || al == 0x0A || al == 0x0B || al == 0x15;
    return ah == 0x02 || ah == 0x03 || ah == 0x0F;   /* cursor position, cursor read, mode read */
}

int dosvm_vga_bios(struct dosvm *v, struct v86_frame *f)
{
    /* Only full-screen BIOS operations synchronize the physical device;
     * the f3-19 windowed register/direct-window paths are unchanged. */
    bool hardware_mode=v->fullscreen;
    unsigned function = (f->tf.eax >> 8) & 255;
    if (!function) { v->video_read_window = false; v->video_latch_us = 0; } /* fx-egavideo: a new mode's live scanout */
    if (function == 0x0E) dosvm_console_byte(v, (uint8_t)f->tf.eax);
    /* fx-dosvesa: a VBE owner holding the DAC gives it back to the model
     * before a service that uses it (fx-dosvesa2: not before the display
     * start, bank, scan line, query or cursor services). */
    if (hardware_mode && v->vbe_mode && !vga_bios_keeps_dac((uint16_t)f->tf.eax)) dosvm_fullscreen_linear_reclaim(v);
    dosvm_vga_model(v);                          /* before any BIOS mutation, including VBE */
    /* fx-egavideo round 2: what a service other than a mode set changes in
     * the registers is the guest's programming, as a VGA BIOS writes it
     * for the program (vga_hardware.h vga_written); a mode set starts over. */
    vga_hardware_regs_save(&v->video_written_before, &v->vga);
    if ((f->tf.eax & 0xFF00) == 0x4F00) {
        bool set = (uint16_t)f->tf.eax == 0x4F02;
        int e = dosvm_vbe_bios(v,f);
        if (!set) vga_written_changes(&v->video_written, &v->video_written_before, &v->vga);
        /* A standard VGA mode through 4F02h is the AH=00h set below
         * (dosvm_vga_vbe.c), which starts over itself. */
        else if ((uint16_t)f->tf.eax == 0x004F && v->vbe_mode) memset(&v->video_written, 0, sizeof(v->video_written));
        return e;
    }
    bool linear_mode=v->vbe_mode!=0;
    unsigned ax = f->tf.eax & 0xFFFF, bytes = 0, offset = 0;
    bool output = false;
    if (ax == 0x1012 || ax == 0x1017) {           /* DAC block ES:DX, CX entries */
        bytes = (uint16_t)f->tf.ecx * 3u; offset = (uint16_t)f->tf.edx;
        output = ax == 0x1017;
    } else if (ax == 0x1002 || ax == 0x1009) {    /* 17 palette bytes at ES:DX */
        bytes = 17; offset = (uint16_t)f->tf.edx; output = ax == 0x1009;
    } else if ((ax & 0xFFEF) == 0x1100) {         /* user font ES:BP, CX x BH */
        bytes = (uint16_t)f->tf.ecx * ((f->tf.ebx >> 8) & 255); offset = (uint16_t)f->tf.ebp;
    } else if ((ax >> 8) == 0x13) {               /* string ES:BP, CX cells */
        bytes = (uint16_t)f->tf.ecx * ((ax & 2) ? 2u : 1u); offset = (uint16_t)f->tf.ebp;
    }
    /* The complete guest buffer is checked before any register or VRAM change. */
    if (bytes && (bytes > 65536 || offset > 65536 - bytes || f->es > 0xFFFF ||
        !dosvm_range(v, (f->es << 4) + offset, bytes, output) ||
        (output && !dosvm_user_buffer(v, (f->es << 4) + offset, bytes)))) return -EFAULT;
    bool mode_change=hardware_mode && !function && cvga_find_mode(ax&0x7F);
    if (mode_change) {
        int e=dosvm_fullscreen_mode_begin(v);
        if (e) { dosvm_fullscreen_mode_changed(v); return e; }
    }
    if (hardware_mode && !linear_mode && !mode_change) {
        v->fullscreen_transfer_ax = (uint16_t)ax;
        v->fullscreen_transfer_bx = (uint16_t)f->tf.ebx; v->fullscreen_transfer_cx = (uint16_t)f->tf.ecx;
        dosvm_fullscreen_model_begin(v);
    }
    cvbios_regs r = {f->tf.eax, f->tf.ebx, f->tf.ecx, f->tf.edx,
                     f->tf.esi, f->tf.edi, f->tf.ebp, (uint16_t)f->es, (uint16_t)f->ds};
    v->video_bus_fault = false;
    v->video_bios_active = true;   /* war2vbe: BIOS A0000h cycles reach the VGA model */
    int handled = cvbios_int10(&v->video_bios, &r);
    v->video_bios_active = false;
    if (!function && handled) memset(&v->video_written, 0, sizeof(v->video_written)); /* fx-egavideo round 2 */
    if (!function && handled) {
        /* war2vbe review (P2): harvest and close the VBE bank window before
         * the VBE state goes. In a linear (VBE) full screen video_direct()
         * below returns early and neither the mode-change revocation nor
         * the full-screen exit touches A0000h (map_aperture leaves the VBE
         * transport alone), so A0000h would keep aliasing the old bank. */
        if (v->video_direct == VIDEO_BANK) dosvm_vga_sync(v, true);
        v->vbe_mode=0; v->vbe_linear=false; v->vbe_bank=0; v->video_presented=false;
        v->vbe_flip_pending=false; v->vbe_copy_scanout=false; v->vbe_start=0; v->vbe_hardware=false; v->vbe_custom_crtc=false; v->vbe_stereo=false;
    }
    if (handled && (!function || function == 0x0E || function == 9 || function == 0x0A || function == 0x13))
        dosvm_launch_video(v);
    dosvm_vga_direct(v);                          /* f3-06: the mode set may close the window */
    if (v->video_bus_fault) {
        if (mode_change) dosvm_fullscreen_mode_changed(v);
        else if (hardware_mode && !linear_mode) dosvm_fullscreen_model_end(v);
        return -EFAULT;
    }
    f->tf.eax = r.eax; f->tf.ebx = r.ebx; f->tf.ecx = r.ecx; f->tf.edx = r.edx;
    if ((ax >> 8) == 0) { v->video_flip_seen = false; v->video_flip_run = 0; }
    f->tf.esi = r.esi; f->tf.edi = r.edi; f->tf.ebp = r.ebp; f->es = r.es; f->ds = r.ds;
    if ((ax >> 8) == 0 && (ax & 0x7F) <= 3) {
        /* The ROM font has eight-dot glyphs: select 8-dot character clocks
         * (SR01 bit 0), giving 640-pixel text rows without a ninth column.
         * fx-egavideo round 3: a presenter choice of this VM BIOS, not the
         * guest's programming (video_written keeps it unmarked), so a
         * full-screen entry keeps the card BIOS's nine-dot clock, as the
         * hardware and Windows 98 show DOS text (vga_written_adopt); the
         * window draws nine-dot rows that a return brings back with eight
         * dots per cell (video_drawn_width). */
        cvga_write_port(&v->vga, 0x3C4, 1);
        cvga_write_port(&v->vga, 0x3C5, v->vga.seq[1] | 1);
    }
    uint16_t pos;
    if (!dosvm_read(v, 0x450, &pos, 2)) v->cursor = (pos >> 8) * 80 + (pos & 255);
    if (mode_change) dosvm_fullscreen_mode_changed(v);
    else if (hardware_mode && !linear_mode) dosvm_fullscreen_model_end(v);
    /* After the transfer's end: its internal-palette placeholders are back
     * (dosvm_fullscreen.c transfer_restore). */
    if (function) vga_written_changes(&v->video_written, &v->video_written_before, &v->vga);
    return 0;
}

/* Complete native CP437/850 bitmaps; shared by presenter and BIOS ROM loads.
 * Provenance and BIOS contract: docs/design/dos-cp437-fonts.md. */
#include "cp437_font.inc"
#include "cp850_font.inc"
static uint8_t glyph_row(unsigned c, unsigned y, unsigned height, bool italian)
{
    if (italian) {
        if (height==8) return cp850_8x8[c][y];
        if (height==14) return cp850_8x14[c][y];
        return cp850_8x16[c][y];
    }
    if (height == 8) return cp437_8x8[c][y];
    if (height == 14) return cp437_8x14[c][y];
    return cp437_8x16[c][y];
}

void cvbios_init_point(const cvbios *b)
{
    if (!b->bus || b->bus->write != video_write) return;
    const struct dosvm *v = b->bus->context;
    if (v->info.state == DOSVM_CREATING && !v->started) kpreempt_point();
}
int dosvm_vga_init(struct dosvm *v)
{
    /* The unpublished slot was already cleared in page-sized chunks by
     * dosvm_create. Avoid a second uninterrupted 267 KiB zero here. */
    v->vga.dac_mask = 255;
    cvga_set_bios_mode(&v->vga, 3, 1);
    v->video_bus = (cvx_bus){.read=video_read, .write=video_write, .fetch=video_fetch, .context=v};
    v->video_bios.vga = &v->vga; v->video_bios.bus = &v->video_bus;
    static const unsigned heights[] = {8, 14, 16};
    static const unsigned addresses[] = {0xF3000, 0xF4000, 0xF2000};
    for (unsigned which = 0; which < 3; which++) {
        unsigned height = heights[which], address = addresses[which];
        for (unsigned c = 0; c < 256; c++) {
            for (unsigned y = 0; y < height; y++) {
                unsigned at = address + c * height + y;
                ((uint8_t *)P2V(v->frames[at / PAGE_SIZE]))[at % PAGE_SIZE] = glyph_row(c, y, height, v->country==39);
            }
            if (!(c & 15)) kpreempt_point();
        }
    }
    v->video_bios.font[CVBIOS_FONT_8X16] = 0xF0002000;
    v->video_bios.font[CVBIOS_FONT_8X8] = 0xF0003000;
    v->video_bios.font[CVBIOS_FONT_8X8_HIGH] = 0xF0003400;
    v->video_bios.font[CVBIOS_FONT_8X14] = 0xF0004000;
    video_write(v, 0x1F * 4, 0x00);
    video_write(v, 0x1F * 4 + 1, 0x34);
    video_write(v, 0x1F * 4 + 2, 0x00);
    video_write(v, 0x1F * 4 + 3, 0xF0);
    dosvm_vbe_init(v);
    /* Dynamic allocation remains the default. The compatibility choice
     * admits and pins the same bounded backing before the guest starts. */
    if (v->retain_video && !dosvm_vbe_backing(v)) return -ENOMEM;
    struct v86_frame f = {0}; f.tf.eax = 3;
    int e = dosvm_vga_bios(v, &f);
    /* 3BCh..3BEh are the monochrome adapter's printer port, not VGA.
     * Keep them available to the separately registered virtual LPT3. */
    if (!e) e=dosvm_port_register(v->info.key,0x3B0,0x3BB,dosvm_vga_port,0);
    return e ? e : dosvm_port_register(v->info.key,0x3BF,0x3DF,dosvm_vga_port,0);
}

/* Guest #PF on a supervisor-only A0000-BFFFF page: emulate the faulting
 * instruction through the VGA bus. REP strings resume after the budget, as an
 * interrupted REP does on hardware; unsupported forms fault the VM locally.
 * V86 frames use segment:offset bases; a DPMI client frame (f3-06) uses its
 * descriptors' bases and the code segment's D bit, looked up on first use. */
#define VIDEO_STRING_BUDGET 4096u
/* f3-06 (wolf3d-qemu-t23, 2026-10-12): a Wolf3D wall strip wider than one
 * pixel sets a multi-plane map mask (WL_SCALE.C mapmasks1-3: 3, 7, 15, 6,
 * 14, 12), which no single-plane window can carry, and its compiled scaler
 * (WL_SCALE.C BuildCompScale) is a straight run of "mov al,[si+d8]" and
 * "mov es:[di+d16],al" ending in RETF: one #PF per stored byte, about 1.1
 * million in the 7 s play stage. After a V86 aperture fault the monitor
 * therefore keeps emulating following instructions in V86 or PM with the
 * same decoder while they keep touching the aperture/VGA ports (at most
 * VIDEO_BURST_IDLE in a row without), up to VIDEO_BURST instructions.
 * Register ALU/setup and short branches can connect planar runs. It stops
 * before any instruction it does not decode (stack/far transfers, FPU),
 * any store outside the aperture (those stay native), a guest or monitor
 * single-step (TF), an open STI/MOV SS shadow and a deliverable interrupt,
 * so the guest observes exactly the sequential result, only sooner. */
#define VIDEO_BURST 1024u
#define VIDEO_BURST_IDLE 8u /* INC/INC/LOOP plus the next RAM load must reach its VGA store. */
/* t23-dosperf (dos-dpmi-contract.md, amendment of 2026-10-25): an armed
 * fx-16 flags image does not stop a burst. The image (a stack slot or a
 * register holding TF) only acts when POPF/IRET loads it; this decoder
 * executes neither (nor POP, RET or any stack transfer) and stores only to
 * the aperture, so a burst can neither load nor change the image. Its
 * ownership, however, is also decided by stack observations: armed_observe
 * marks an image popped when an exit finds ESP above it, and armed_live
 * drops it then. So, while an image is armed, the burst decoders refuse
 * every instruction that writes SP/ESP (cvx_cpu.lock_sp: MOV, INC/DEC,
 * ADD/SUB and the other ALU, XCHG, shift, NEG and IMUL forms with ESP as
 * destination) before executing it; the CPU runs it natively and the next
 * exit observes the stack as it would after native execution (Codex review
 * 2026-10-25: a batch across `out; add esp,4; out; sub esp,4; out` hid the
 * pop and left a stale owner that delayed a pending IRQ). Palette loops
 * leave ESP alone and keep batching. Warcraft II keeps one such image
 * owned for its whole run (an enclosing DOS/4GW region), which kept every
 * palette load at 768 exits (T23 trial c42f556e: vm_perf_remap dac=0 in
 * every bank, 184,514 DAC exits per 5 s in the window). Return tracking
 * (execute breakpoints), watchpoints and IF-recovery steps still stop it. */
static bool video_run_blocked(const struct dosvm *v, const struct v86_frame *f)
{
    return (f->tf.eflags & V86_TF) || g_need_resched || v->monitor.shadow || v->dpmi.shadow ||
        v->dpmi.dr7 || v->dpmi.return_steps || v->dpmi.if_step ||
        v->dpmi.if_restore_step || v->info.state >= DOSVM_STOPPING ||
        (v86_vif(&v->monitor) && v86_irq_pending(&v->monitor) >= 0);
}
static int pm_validate(void *arg, uint16_t sel, uint32_t offset, unsigned size, int write)
{
    uint32_t linear;
    return dpmi_ptr(arg, sel, offset, size, write != 0, &linear) ? 0 : -EFAULT;
}
/* A full bounded REP is one exit. Validate both spans before plane changes;
 * RAM may be physically discontiguous, so feed runs from each backing page. */
static int video_string_run(void *arg, uint32_t source, uint32_t dest, unsigned size,
                         uint32_t count, int back, int move, uint32_t value, bool preflight)
{
    struct dosvm *v = arg;
    /* war2vbe: a windowed VBE mode's window is the VBE buffer, not the
     * planes; its rare emulated strings go bytewise through the bus. */
    if (v->vbe_mode && !v->vbe_linear) return 0;
    /* The fast plane copier accepts RAM source pointers only. A VBE owner
     * can still address the virtual VGA aperture; use the ordinary monitor
     * transfer so a borrowed LFB source never becomes a RAM direct-map read. */
    if (v->vbe_direct.pages) return 0;
    unsigned bytes = count * size, tail = (count - 1) * size;
    uint32_t low = back ? dest - tail : dest, src_low = back ? source - tail : source;
    if (low < 0xA0000 || low > 0xB0000 || bytes > 0xB0000 - low ||
        (move && (!dosvm_range(v, src_low, bytes, false) ||
                   (src_low < 0xC0000 && src_low + bytes > 0xA0000 &&
                    (src_low < 0xA0000 || src_low + bytes > 0xB0000))))) return 0;
    unsigned mode = v->vga.gc[5] & 3;
    if ((v->vga.seq[4] & 0x0e) != 6 || !v->vga.enable || !(v->vga.misc & 2) ||
        (v->vga.gc[6] & 0x0e) != 4 || (v->vga.gc[5] & 0x18) || mode > 1 ||
        (!mode && (v->vga.gc[1] || v->vga.gc[3] || v->vga.gc[8] != 255)) ||
        (mode && (!move || !vram(source) || size != 1))) return 0;
    /* f3-46: a RAM source is made resident before any plane changes. A
     * burst preflight never blocks: a source not resident ends the burst,
     * and the CPU repeats the instruction natively (its fault resolves). */
    if (move && !vram(source) &&
        (preflight ? dosvm_pool_resident(v, src_low, bytes) : dosvm_pool_prefault(v, src_low, bytes, false)))
        return 0;
    if (preflight) return 1;
    if (!move || vram(source)) {
        if (!cvga_planar_run(&v->vga, dest - 0xA0000, 0, source - 0xA0000,
                             size, count, back, move, value)) return 0;
    } else {
        unsigned remaining = count;
        while (remaining) {
            unsigned off = source & (PAGE_SIZE - 1);
            unsigned run = back ? off / size + 1 : (PAGE_SIZE - off) / size;
            if (run > remaining) run = remaining;
            uint8_t element[4];
            const uint8_t *p;
            uint32_t phys = 0;
            int frame = off + size > PAGE_SIZE ? -EFAULT : dosvm_pool_frame(v, source, false, false, &phys);
            if (frame == -ENOENT) phys = as_lookup(&v->as, source, 0);
            else if (frame) phys = 0;
            if (!phys) {
                /* Crossing a page, or (never, after the prefault above and
                 * under the transaction hold) a pool page not resident. */
                if (dosvm_read(v, source, element, size)) panic("dosvm: validated REP source");
                p = element; run = 1;
            } else p = P2V(phys);
            if (!cvga_planar_run(&v->vga, dest - 0xA0000, p, 0, size, run, back, true, value))
                panic("dosvm: validated planar REP");
            remaining -= run;
            if (remaining) { unsigned n = run * size; dest += back ? 0u - n : n; source += back ? 0u - n : n; }
        }
    }
    v->perf.trapped_bytes += bytes; dosvm_launch_video(v);
    return 1;
}
static int video_string(void *arg, uint32_t src, uint32_t dst, unsigned size,
                         uint32_t count, int back, int move, uint32_t value)
{ return video_string_run(arg, src, dst, size, count, back, move, value, false); }
static uint32_t pm_segment_base(void *arg, uint16_t selector);
/* fx-doswin3: byte values remain live; only resident RAM translations and
 * immutable selectors are cached during this non-yielding burst, as in the
 * DAC decoder. Ports invalidate translations before another instruction;
 * the next host tick ends the burst. Nothing is retained in the VM. */
struct video_cache {
    struct dosvm *v;
    uint32_t page[2];               /* cached resident linear pages (code, data) */
    const uint8_t *host[2];
    /* Descriptors decoded once per burst: the decoder loads no selector. */
    struct { uint16_t sel; bool valid; struct dpmi_seg seg; } seg[3];
    unsigned next_seg;
};
static int video_cache_byte(struct video_cache *b, unsigned slot, uint32_t address, uint8_t *value)
{
    if (vram(address)) return -EFAULT;  /* a VGA memory read loads the latches */
    uint32_t page = address & ~0xFFFu;
    if (!b->host[slot] || b->page[slot] != page) {
        uint32_t pte = 0, phys = as_lookup(&b->v->as, address, &pte);
        /* Never pages in; never reads a borrowed (direct LFB lease) page,
         * which is provider MMIO outside P2V (lean_fetch, dosvm.c). */
        if (!phys || !(pte & PTE_U) || (pte & PTE_BORROWED)) return -EFAULT;
        b->page[slot] = page; b->host[slot] = P2V(phys & ~0xFFFu);
    }
    *value = b->host[slot][address & 0xFFFu];
    return 0;
}
/* dpmi_ptr's segment checks on a per-burst descriptor cache; the page
 * check is video_cache_byte's (resident user pages only, stricter than
 * dosvm_range), so no per-byte page-table walk. */
static int video_cache_validate(struct video_cache *b, uint16_t sel, uint32_t off, unsigned size, int write)
{
    const struct dpmi_seg *s = 0;
    for (unsigned i = 0; i < 3 && !s; i++) if (b->seg[i].valid && b->seg[i].sel == sel) s = &b->seg[i].seg;
    if (!s) {
        unsigned i = b->next_seg++ % 3;
        b->seg[i].valid = dpmi_seg(b->v, sel, &b->seg[i].seg);
        if (!b->seg[i].valid) return -EFAULT;
        b->seg[i].sel = sel; s = &b->seg[i].seg;
    }
    if (!size || !s->present || (write ? !s->writable : !s->readable)) return -EFAULT;
    uint32_t last = off + size - 1;
    if (last < off) return -EFAULT;
    if (s->down) {
        if (off <= s->limit || last > (s->big ? 0xFFFFFFFFu : 0xFFFFu)) return -EFAULT;
    } else if (last > s->limit) return -EFAULT;
    return s->base + off + size - 1 < s->base + off ? -EFAULT : 0;
}
struct video_burst_bus {
    struct dosvm *v;
    bool vram, preflight, cached, replay;
    struct video_cache cache;
    unsigned writes;
    struct { uint32_t address; uint8_t value; } store[4];
};
static int burst_read(void *arg, uint32_t address, uint8_t *value)
{
    struct video_burst_bus *b = arg;
    if (b->cached && !vram(address)) return video_cache_byte(&b->cache, 1, address, value);
    if (b->preflight) {
        if (vram(address)) {
            b->replay = true; /* a real read must load the VGA latches */
            *value = cvga_peek_vram(&b->v->vga, address); return 0;
        }
        /* f3-46: never page in between burst instructions; a pool page that
         * is not resident ends the burst before this instruction commits. */
        return dosvm_read_resident(b->v, address, value, 1);
    }
    if (vram(address)) b->vram = true;
    return video_read(b->v, address, value);
}
static int burst_write(void *arg, uint32_t address, uint8_t value)
{
    struct video_burst_bus *b = arg;
    if (!vram(address)) return -EFAULT;             /* refused before any byte moves */
    if (b->preflight) {
        if (b->writes < ARRAY_SIZE(b->store)) {
            b->store[b->writes].address = address;
            b->store[b->writes++].value = value;
        } else b->replay = true;
        if (b->v->vbe_mode) b->replay = true;
        return 0;
    }
    b->vram = true;
    if (b->cached && !b->v->vbe_mode) {
        /* Preflight already checked the complete instruction. The byte bus
         * has no range to walk, RAM to page in, or physical adapter to write. */
        dosvm_vga_model(b->v);
        b->v->perf.trapped_bytes++;
        dosvm_launch_video(b->v);
        cvga_write_vram(&b->v->vga, address, value);
        return 0;
    }
    return video_write(b->v, address, value);
}
static int burst_fetch(void *arg, uint32_t address, uint8_t *value)
{
    struct video_burst_bus *b = arg;
    return b->cached ? video_cache_byte(&b->cache, 0, address, value) : video_fetch(b->v, address, value);
}
static uint32_t burst_base(void *arg, uint16_t sel)
{ return pm_segment_base(((struct video_burst_bus *)arg)->v, sel); }
static int burst_validate(void *arg, uint16_t sel, uint32_t off, unsigned size, int write)
{
    struct video_burst_bus *b = arg;
    return b->cached ? video_cache_validate(&b->cache, sel, off, size, write) :
        pm_validate(b->v, sel, off, size, write);
}
static int burst_string(void *arg, uint32_t src, uint32_t dst, unsigned size,
                         uint32_t count, int back, int move, uint32_t value)
{
    struct video_burst_bus *b = arg;
    /* The same full-span checks run twice; only the committed call writes
     * planes. Unsupported string modes use the bytewise preflight. */
    b->replay = true; /* the checked bulk copier has its own transaction */
    int done = video_string_run(b->v, src, dst, size, count, back, move, value, b->preflight);
    if (done && !b->preflight) b->vram = true;
    return done;
}
static int burst_port(void *arg, uint16_t port, unsigned size, int write, uint32_t *value)
{
    struct video_burst_bus *b = arg;
    /* Restrict to the VGA register file. Unknown/other devices stay native.
     * Preflight reads peek a copied register file (DAC/status side effects
     * cannot escape). The status clock is advanced only when committed. */
    if (port < 0x3B0 || port + size - 1 > 0x3DF ||
        (port<=0x3BE && port+size>0x3BC)) return -EFAULT;
    if (b->preflight) {
        b->replay = true; /* status/DAC reads and register writes have effects */
        if (!write) *value = 0; /* IN has no access-dependent side effects in this instruction. */
        return 0;
    }
    b->vram = true;
    /* A sequencer/GC port can exchange the aperture or deinterleave it.
     * Do not carry a cached translation across any committed port. */
    b->cache.host[0] = b->cache.host[1] = 0;
    return dosvm_vga_port(b->v, port, size, write != 0, value, 0);
}
static void video_burst(struct dosvm *v, struct v86_frame *f, const cvx_cpu *first)
{
    struct video_burst_bus ctx = {.v=v, .cached=!v->fullscreen && !v->fullscreen_hold,
                                  .cache={.v=v}};
    const cvx_bus bus = {.read=burst_read, .write=burst_write, .fetch=burst_fetch, .context=&ctx,
        .segment_base=v->frame_pm ? burst_base : 0, .validate=v->frame_pm ? burst_validate : 0,
        .string=burst_string, .port=burst_port};
    cvx_cpu c = *first;
    c.lock_sp = v->dpmi.if_armed != 0;   /* no SP/ESP write beside an owned stack image */
    c.gpr[0] = f->tf.eax; c.gpr[1] = f->tf.ecx; c.gpr[2] = f->tf.edx; c.gpr[3] = f->tf.ebx;
    c.gpr[4] = f->tf.user_esp; c.gpr[5] = f->tf.ebp; c.gpr[6] = f->tf.esi; c.gpr[7] = f->tf.edi;
    c.eip = f->tf.eip; c.eflags = f->tf.eflags;
    unsigned idle = 0;
    uint64_t tick = g_ticks;
    for (unsigned n = 0; n < VIDEO_BURST && idle < VIDEO_BURST_IDLE; n++) {
        if (ctx.cached && g_ticks != tick) break;
        if (video_run_blocked(v, f)) break;
        cvx_cpu next = c;
        cvx_result result;
        /* Same decoder and bounded REP budget, but reads only peek and
         * writes only validate. Validate every access before any latch or
         * plane changes, including all bytes of an element and both DF
         * directions. Memory callbacks cannot yield; committed VGA ports may
         * swap mappings, just as a scalar port instruction does. */
        ctx.preflight = true;
        ctx.replay = false; ctx.writes = 0;
        int e = cvx_execute(&next, &bus, VIDEO_STRING_BUDGET, &result);
        ctx.preflight = false;
        if (e != CVX_DONE && e != CVX_PARTIAL) break;
        ctx.vram = false;
        v->video_bus_fault = false;
        if (ctx.cached && !ctx.replay) {
            /* Register/RAM-only operations have no bus side effects. For
             * a scalar store, preflight already decoded every byte and
             * validated every segment/access. Commit its at most four
             * VGA bytes in order and reuse the computed register state.
             * Latch reads, ports and bulk strings keep the two-pass path. */
            for (unsigned i=0; i<ctx.writes; i++)
                burst_write(&ctx, ctx.store[i].address, ctx.store[i].value);
        } else {
            /* Bulk strings and VBE transfers can enter existing paging or
             * scheduling paths. Their committed pass uses the original
             * resolver; no cached RAM alias may survive such a call, even
             * if a voluntary service point returns within the same tick. */
            bool cached = ctx.cached;
            ctx.cached = false;
            ctx.cache.host[0] = ctx.cache.host[1] = 0;
            next = c;
            e = cvx_execute(&next, &bus, VIDEO_STRING_BUDGET, &result);
            ctx.cached = cached;
        }
        if ((e != CVX_DONE && e != CVX_PARTIAL) || v->video_bus_fault) {
            v->video_bus_fault = false;              /* nothing moved: the CPU repeats it natively */
            break;
        }
        /* PARTIAL: a REP string moved its budget; its count/index registers
         * are committed and EIP stays on it, as after an interrupted REP. */
        c = next;
        idle = ctx.vram ? 0 : idle + 1;
        v->video_burst++; v->perf.burst_insn++;
        f->tf.eax = c.gpr[0]; f->tf.ecx = c.gpr[1]; f->tf.edx = c.gpr[2]; f->tf.ebx = c.gpr[3];
        f->tf.user_esp = c.gpr[4]; f->tf.ebp = c.gpr[5]; f->tf.esi = c.gpr[6]; f->tf.edi = c.gpr[7];
        f->tf.eip = c.eip; f->tf.eflags = c.eflags;
        if (e == CVX_PARTIAL) break;
    }
}
static int video_emulate(struct dosvm *v, struct v86_frame *f, cvx_cpu *c, const cvx_bus *bus, bool pm)
{
    c->gpr[0] = f->tf.eax; c->gpr[1] = f->tf.ecx; c->gpr[2] = f->tf.edx; c->gpr[3] = f->tf.ebx;
    c->gpr[4] = f->tf.user_esp; c->gpr[5] = f->tf.ebp; c->gpr[6] = f->tf.esi; c->gpr[7] = f->tf.edi;
    c->eip = f->tf.eip; c->eflags = f->tf.eflags;
    cvx_result result;
    v->video_bus_fault = false;
    int e = cvx_execute(c, bus, VIDEO_STRING_BUDGET, &result);
    /* DIV/IDIV by a VRAM operand: the architectural #DE, through the guest's
     * INT 0 vector (V86) or the client's exception 0 (DPMI), at the
     * unchanged faulting instruction. */
    if (e == CVX_DIVIDE_ERROR && !v->video_bus_fault)
        return pm ? dpmi_exception(v, f, 0, 0) : v86_reflect(&v->monitor, f, 0);
    if (e != CVX_DONE && e != CVX_PARTIAL) return -EFAULT;
    if (v->video_bus_fault) return -EFAULT;
    v->video_faults++;
    if (pm) v->video_pm_faults++;
    f->tf.eax = c->gpr[0]; f->tf.ecx = c->gpr[1]; f->tf.edx = c->gpr[2]; f->tf.ebx = c->gpr[3];
    f->tf.user_esp = c->gpr[4]; f->tf.ebp = c->gpr[5]; f->tf.esi = c->gpr[6]; f->tf.edi = c->gpr[7];
    f->tf.eip = c->eip; f->tf.eflags = c->eflags;
    if (!pm && e == CVX_DONE && v->monitor.shadow) return v86_debug_step(&v->monitor, f);
    return 0;
}
int dosvm_vga_fault(struct dosvm *v, struct v86_frame *f)
{
    cvx_cpu c = {0};
    uint32_t segments[] = {f->es, f->tf.cs, f->tf.user_ss, f->ds, f->fs, f->gs};
    for (unsigned i = 0; i < 6; i++) {
        if (segments[i] > 65535) return -EFAULT;
        c.sreg[i] = (uint16_t)segments[i]; c.seg_base[i] = segments[i] << 4;
    }
    cvx_bus bus = v->video_bus;
    bus.string = video_run_blocked(v, f) ? 0 : video_string;
    return video_emulate(v, f, &c, &bus, false);
}
/* The trap path's continuation of a V86 aperture fault (dosvm_trap); the
 * instruction-level entry above stays one instruction. */
void dosvm_vga_burst(struct dosvm *v, struct v86_frame *f)
{
    if (v->frame_pm) return;
    cvx_cpu c = {0};
    uint32_t segments[] = {f->es, f->tf.cs, f->tf.user_ss, f->ds, f->fs, f->gs};
    for (unsigned i = 0; i < 6; i++) {
        if (segments[i] > 65535) return;
        c.sreg[i] = (uint16_t)segments[i]; c.seg_base[i] = segments[i] << 4;
    }
    video_burst(v, f, &c);
}
/* ---- fx-27 DAC palette burst ----
 * A DAC load is 768 OUTs to 3C9h (DOOM I_SetPalette, Quake VGA_SetPalette:
 * movzx/sar/mov edx,3C9h/out/inc/cmp/jng per byte), each a monitor exit:
 * 17 ms per palette change on the T23 (trial f441c5bd vga_io 21.8 us per
 * 3C9h exit). After a trapped DAC write the monitor decodes ahead, on a
 * copy, at most DAC_LOOKAHEAD instructions for the next VGA DAC or status
 * port access. Only instructions with no memory store and no VGA memory
 * read (latch loads) qualify: register setup/ALU, shifts, short branches
 * and loads from resident RAM. If such an access is found, the copy's state
 * is exactly what the CPU would have produced for those instructions, so it
 * is committed and the port instruction is executed through the VGA port
 * callback; otherwise nothing is committed and the CPU continues natively.
 * The burst stops on TF, watchpoints, IF-image/return tracking, STI/MOV SS
 * shadows, a deliverable IRQ, a reschedule, a host tick, any instruction
 * the decoder does not support and after DAC_BURST_INSN instructions, so
 * the guest observes the sequential result, sooner. One exit per palette
 * load; DOSBox (render.cpp RENDER_SetPal/Check_Palette) and QEMU (vga.c
 * update_palette256) likewise apply a whole palette change at the next
 * frame rather than per entry. */
#define DAC_LOOKAHEAD 8u
#define DAC_BURST_INSN 8192u
struct dac_bus { struct video_cache cache; bool detect, found, physical; };
static bool dac_replay_allowed(const struct dac_bus *b, const struct v86_frame *f, uint64_t tick)
{
    const struct dosvm *v=b->cache.v;
    /* Losing a physical lease must end this invocation even if the VM
     * has already become windowed while its continuation was preempted. */
    return g_ticks==tick && (b->physical ? dosvm_fullscreen_vga_lease(v) : dosvm_vga_ports_batchable(v)) &&
        !v->fullscreen_hold && !video_run_blocked(v,f);
}
static bool dac_port_ok(uint16_t port, unsigned size, int write)
{
    if (size > 2) return false;
    if (port >= 0x3C6 && port <= 0x3C9) return true;   /* DAC mask, indexes, data */
    return !write && size == 1 && (port == 0x3DA || port == 0x3BA);
}
static int dac_read(void *arg, uint32_t address, uint8_t *value) { return video_cache_byte(&((struct dac_bus *)arg)->cache, 1, address, value); }
static int dac_fetch(void *arg, uint32_t address, uint8_t *value) { return video_cache_byte(&((struct dac_bus *)arg)->cache, 0, address, value); }
static int dac_write(void *arg, uint32_t address, uint8_t value)
{ (void)arg; (void)address; (void)value; return -EFAULT; }
static uint32_t dac_base(void *arg, uint16_t sel) { return pm_segment_base(((struct dac_bus *)arg)->cache.v, sel); }
static int dac_validate(void *arg, uint16_t sel, uint32_t off, unsigned size, int write)
{ return video_cache_validate(&((struct dac_bus *)arg)->cache, sel, off, size, write); }
static int dac_port(void *arg, uint16_t port, unsigned size, int write, uint32_t *value)
{
    struct dac_bus *b = arg;
    if (!dac_port_ok(port, size, write)) return -EFAULT;
    if (b->detect) { b->found = true; return -EAGAIN; }  /* unsupported: no effect */
    return dosvm_vga_port(b->cache.v, port, size, write != 0, value, 0);
}
/* A counted resident-byte DAC loop, after its OUT:
 *   jmp $+2; mov al,[ebx/esi/edi]; inc ebx/esi/edi; out dx,al;
 *   dec ecx; jnz loop
 * All six intervening instructions used to be decoded by the lookahead
 * for every component. Recognize live bytes, validate the next source,
 * and retire the known INC directly (including its exact flags).
 * DEC's flags are overwritten by INC; CF is preserved by both. The final
 * DEC/JNZ stays native, as when ordinary lookahead finds no further OUT.
 * This is a byte-loop optimization, independent of the guest executable. */
static unsigned dac_counted_run(struct dosvm *v, struct v86_frame *f, cvx_cpu *c,
                                struct dac_bus *b, const cvx_bus *bus,
                                unsigned budget, uint64_t tick)
{
    (void)bus;
    if (!dosvm_vga_ports_batchable(v) || v->fullscreen_hold || !c->code32 || c->eip < 6 ||
        (c->gpr[CVX_EDX] & 0xFFFFu) != 0x3C9) return 0;
    uint8_t code[9];
    for (unsigned i=0; i<sizeof(code); i++) {
        uint32_t off=c->eip-6+i;
        if (off<c->eip-6 || video_cache_validate(&b->cache,c->sreg[CVX_CS],off,1,0) ||
            dac_fetch(b,c->seg_base[CVX_CS]+off,&code[i])) return 0;
    }
    unsigned reg=code[3]&7u;
    if (code[0]!=0xEB || code[1] || code[2]!=0x8A ||
        (reg!=CVX_EBX && reg!=CVX_ESI && reg!=CVX_EDI) || code[3]!=reg ||
        code[4]!=0x40u+reg || code[5]!=0xEE || code[6]!=0x49 ||
        code[7]!=0x75 || code[8]!=0xF7) return 0;
    unsigned done=0;
    uint32_t ip=c->eip;
    uint32_t base=pm_segment_base(v,c->sreg[CVX_DS]);
    while (done<budget && c->gpr[CVX_ECX]>1 && dac_replay_allowed(b,f,tick)) {
        uint32_t off=c->gpr[reg]; uint8_t value;
        if (video_cache_validate(&b->cache,c->sreg[CVX_DS],off,1,0)) break;
        if (dac_read(b,base+off,&value)) break;
        cvx_cpu next=*c;
        next.gpr[CVX_ECX]--; /* taken JNZ; JMP $+2 and MOV leave flags alone */
        next.gpr[CVX_EAX]=(next.gpr[CVX_EAX]&~0xFFu)|value;
        /* fx-war2lag: the live-byte check above proved INC r32, with
         * EBX/ESI/EDI as destination. Re-entering the general decoder for
         * every component added fetch/segment/decode work to palette fades.
         * Intel SDM Vol. 2A INC: CF is preserved; OF/SF/ZF/AF/PF change.
         * The same flags as vga_x86.c's ADD-by-one with CF restored. */
        uint32_t incremented=off+1u;
        unsigned parity=incremented&255u;
        parity^=parity>>4; parity^=parity>>2; parity^=parity>>1;
        uint32_t fl=(incremented&0x80000000u ? 0x80u : 0) |
            (!incremented ? 0x40u : 0) | (!(parity&1u) ? 4u : 0) |
            ((off^incremented)&0x10u) | (incremented==0x80000000u ? 0x800u : 0);
        next.gpr[reg]=incremented;
        next.eflags=(next.eflags&~0x8D4u)|fl;
        uint32_t output=value;
        b->detect=false;
        uint32_t flags=irq_save();
        if (!dac_replay_allowed(b,f,tick) || dac_port(b,0x3C9,1,1,&output)) {
            irq_restore(flags); break;
        }
        next.eip=ip; *c=next; done++;
        irq_restore(flags);
    }
    return done;
}
int dosvm_vga_dac_burst(struct dosvm *v, struct v86_frame *f)
{
    if (!dosvm_vga_ports_batchable(v) || v->fullscreen_hold || video_run_blocked(v, f)) return 0;
    cvx_cpu c = {0};
    c.lock_sp = v->dpmi.if_armed != 0;   /* no SP/ESP write beside an owned stack image */
    struct dac_bus ctx = {.cache = {.v = v}, .physical=v->fullscreen && !v->vbe_mode};
    cvx_bus bus = {.read = dac_read, .write = dac_write, .fetch = dac_fetch, .context = &ctx, .port = dac_port};
    if (v->frame_pm) {
        struct dpmi_seg cs;
        if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || !cs.code || !cs.present) return 0;
        uint32_t selectors[] = {f->tf.es, f->tf.cs, f->tf.user_ss, f->tf.ds, f->tf.fs, f->tf.gs};
        for (unsigned i = 0; i < 6; i++) c.sreg[i] = (uint16_t)selectors[i];
        c.code32 = cs.big; c.seg_base[CVX_CS] = cs.base; c.base_valid = 1u << CVX_CS;
        bus.segment_base = dac_base; bus.validate = dac_validate;
    } else {
        uint32_t segments[] = {f->es, f->tf.cs, f->tf.user_ss, f->ds, f->fs, f->gs};
        for (unsigned i = 0; i < 6; i++) {
            if (segments[i] > 65535) return 0;
            c.sreg[i] = (uint16_t)segments[i]; c.seg_base[i] = segments[i] << 4;
        }
    }
    c.gpr[0] = f->tf.eax; c.gpr[1] = f->tf.ecx; c.gpr[2] = f->tf.edx; c.gpr[3] = f->tf.ebx;
    c.gpr[4] = f->tf.user_esp; c.gpr[5] = f->tf.ebp; c.gpr[6] = f->tf.esi; c.gpr[7] = f->tf.edi;
    c.eip = f->tf.eip; c.eflags = f->tf.eflags;
    uint64_t tick = g_ticks;
    unsigned executed = 0, ports = 0;
    while (executed < DAC_BURST_INSN && dac_replay_allowed(&ctx,f,tick)) {
        unsigned count=dac_counted_run(v,f,&c,&ctx,&bus,(DAC_BURST_INSN-executed)/6,tick);
        if (count) {
            executed+=count*6; ports+=count; v->perf.dac_counted+=count;
            continue;
        }
        if (!dac_replay_allowed(&ctx,f,tick)) break;
        cvx_cpu ahead = c;
        unsigned pure = 0;
        ctx.detect = true; ctx.found = false; v->video_bus_fault = false;
        while (pure < DAC_LOOKAHEAD) {
            cvx_cpu next = ahead;
            cvx_result result;
            if (cvx_execute(&next, &bus, 1, &result) != CVX_DONE || v->video_bus_fault) break;
            ahead = next; pure++;
        }
        if (!ctx.found || v->video_bus_fault) break;
        cvx_cpu next = ahead;
        cvx_result result;
        ctx.detect = false;
        /* Lookahead is speculative. A request/IRQ during its resident
         * reads must stop before the port and all preceding pure work.
         * Check and commit one bounded port instruction atomically. */
        uint32_t flags=irq_save();
        if (!dac_replay_allowed(&ctx,f,tick)) { irq_restore(flags); break; }
        int e=cvx_execute(&next, &bus, 1, &result);
        irq_restore(flags);
        if (e != CVX_DONE || v->video_bus_fault) {
            v->video_bus_fault = false;
            c = ahead;                  /* the CPU executes the port instruction itself */
            executed += pure;
            break;
        }
        c = next; executed += pure + 1; ports++;
        f->tf.eax = c.gpr[0]; f->tf.ecx = c.gpr[1]; f->tf.edx = c.gpr[2]; f->tf.ebx = c.gpr[3];
        f->tf.user_esp = c.gpr[4]; f->tf.ebp = c.gpr[5]; f->tf.esi = c.gpr[6]; f->tf.edi = c.gpr[7];
        f->tf.eip = c.eip; f->tf.eflags = c.eflags;
    }
    f->tf.eax = c.gpr[0]; f->tf.ecx = c.gpr[1]; f->tf.edx = c.gpr[2]; f->tf.ebx = c.gpr[3];
    f->tf.user_esp = c.gpr[4]; f->tf.ebp = c.gpr[5]; f->tf.esi = c.gpr[6]; f->tf.edi = c.gpr[7];
    f->tf.eip = c.eip; f->tf.eflags = c.eflags;
    v->video_bus_fault = false;
    v->perf.dac_batched += ports; v->perf.burst_insn += executed; v->video_burst += executed;
    return 0;
}
/* Selector base for the decoder. A selector the client could not have
 * loaded (null, absent) makes the access a bus fault: the VM stops with
 * the diagnostic instead of the emulator using base 0. */
static uint32_t pm_segment_base(void *arg, uint16_t selector)
{
    struct dosvm *v = arg;
    struct dpmi_seg s;
    if ((selector & ~3u) && dpmi_seg(v, selector, &s) && s.present) return s.base;
    v->video_bus_fault = true;
    return 0;
}
int dosvm_vga_fault_pm(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi_seg cs;
    if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || !cs.code || !cs.present) return -EFAULT;
    cvx_cpu c = {0};
    uint32_t selectors[] = {f->tf.es, f->tf.cs, f->tf.user_ss, f->tf.ds, f->tf.fs, f->tf.gs};
    for (unsigned i = 0; i < 6; i++) c.sreg[i] = (uint16_t)selectors[i];
    c.code32 = cs.big;
    c.seg_base[CVX_CS] = cs.base;
    c.base_valid = 1u << CVX_CS;
    cvx_bus bus = v->video_bus;
    bus.segment_base = pm_segment_base; bus.validate = pm_validate;
    bus.string = video_run_blocked(v, f) ? 0 : video_string;
    uint32_t fault_ip = f->tf.eip;
    int e = video_emulate(v, f, &c, &bus, true);
    if (!e && f->tf.eip != fault_ip && v->frame_pm && !(f->tf.eflags & V86_VM) &&
        f->tf.cs == c.sreg[CVX_CS]) video_burst(v, f, &c);
    return e;
}

bool dosvm_video_info(struct dosvm_key key, struct dosvm_video_info *out)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!out || !v || !v->info.key.generation || v->info.state == DOSVM_DEAD || !v->as.pd_phys) return false;
    memset(out, 0, sizeof(*out));
    uint8_t mode = 0;
    dosvm_read(v, 0x449, &mode, 1);
    out->mode = v->vbe_mode ? v->vbe_mode : mode;
    if (v->vbe_mode) {
        const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
        out->width=m->width; out->height=m->height; out->frames=v->video_frames;
        return true;
    }
    out->unchained = (v->vga.seq[4] & 0x0C) == 0x04;
    cvga_geometry g;
    if (cvga_get_geometry(&v->vga, &g)) { out->width = g.width; out->height = g.height; }
    out->faults = v->video_faults; out->pm_faults = v->video_pm_faults;
    out->starts = v->video_starts; out->maps = v->video_maps; out->flushes = v->video_flushes;
    out->frames = v->video_frames; out->burst = v->video_burst;
    out->linear_maps = v->video_linear_maps; out->linear_harvests = v->video_linear_harvests;
    return true;
}

/* Row-based form of the retained vga_presenter logic: the same dirty
 * dependency queries and six-bit DAC expansion, written into the
 * noncontiguous surface one 640-pixel row at a time. */
static uint32_t rgb(const cvga_state *g, uint8_t index)
{
    const uint8_t *p = g->dac[index];
    if (g->dac_bits==8) return ((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2];
    uint32_t r = (p[0] << 2) | (p[0] >> 4), gr = (p[1] << 2) | (p[1] >> 4), b = (p[2] << 2) | (p[2] >> 4);
    return (r << 16) | (gr << 8) | b;
}
/* Retain the actual displayed indexed bytes, grouped by plane. Mode X/Y
 * spans are contiguous; chain-4 uses every fourth byte in each plane.
 * The total of the four spans is exactly width, including partial dots
 * from pan. Do not confuse a dirty PTE with changed pixels, or a CRTC flip
 * with changed palette/geometry. fx-27: 0 unchanged, 1 redrawn because
 * forced (palette, geometry, pan, layout), 2 displayed bytes differ. */
static unsigned video_planar_changed(struct dosvm *v, const cvga_state *scan, unsigned y, unsigned width, bool force)
{
    unsigned base = v->video_row_base[y], pan = v->video_row_pan[y];
    uint8_t *previous = v->video_indexes[y];
    bool forced = force || v->video_index_pan[y] != (pan & 3), differs = false;
    v->video_index_pan[y] = (uint8_t)(pan & 3);
    for (unsigned p = 0; p < 4; p++) {
        unsigned first = (p + 4 - (pan & 3)) & 3;
        if (first >= width) continue;
        unsigned count = (width - first + 3) / 4;
        if (v->video_chain4) {
            unsigned at = (base + ((pan + first) / 4) * 4) & 0xffffu;
            for (unsigned x = 0; x < count; x++, at = (at + 4) & 0xffffu) {
                uint8_t index = scan->plane[p][at];
                differs |= previous[x] != index;
                previous[x] = index;
            }
            previous += count;
            continue;
        }
        unsigned at = (base + (pan + first) / 4) & 0xffffu;
        unsigned n = CVGA_PLANE_SIZE - at;
        if (n > count) n = count;
        if (!forced && !differs && (memcmp(previous, &scan->plane[p][at], n) ||
            (n < count && memcmp(previous + n, scan->plane[p], count - n)))) differs = true;
        memcpy(previous, &scan->plane[p][at], n);
        if (n < count) memcpy(previous + n, scan->plane[p], count - n);
        previous += count;
    }
    return differs ? 2 : forced ? 1 : 0;
}
/* fx-27: chain-4 scanout read from the linear backing while the linear
 * window is open. With a dword-aligned row base (video_linear_rows) dot x
 * of row y is linear byte (base + pan + x) & FFFFh: plane (dot & 3) at
 * plane offset base + (dot / 4) * 4, which is where the window stores CPU
 * byte o (plane o & 3, offset o & FFFCh). The 16 backing pages are not
 * contiguous; rows are taken page by page. video_indexes keeps x order. */
static const uint8_t *video_linear_span(const struct dosvm *v, unsigned at, unsigned *n)
{
    unsigned off = at & (PAGE_SIZE - 1);
    if (*n > PAGE_SIZE - off) *n = PAGE_SIZE - off;
    return (const uint8_t *)P2V(v->frames[VIDEO_WINDOW_PAGE + (at >> 12)]) + off;
}
static unsigned video_linear_changed(struct dosvm *v, unsigned y, unsigned width, bool force)
{
    unsigned pan = v->video_row_pan[y], start = (v->video_row_base[y] + pan) & 0xffffu;
    uint8_t *previous = v->video_indexes[y];
    bool forced = force || v->video_index_pan[y] != (pan & 3), differs = false;
    v->video_index_pan[y] = (uint8_t)(pan & 3);
    for (unsigned x = 0; x < width;) {
        unsigned n = width - x;
        const uint8_t *src = video_linear_span(v, (start + x) & 0xffffu, &n);
        if (!differs && memcmp(previous + x, src, n)) differs = true;
        memcpy(previous + x, src, n);
        x += n;
    }
    return differs ? 2 : forced ? 1 : 0;
}
static void video_linear_row32(const struct dosvm *v, unsigned y, unsigned width, unsigned scale,
                               const uint32_t lut[256], uint32_t *dest)
{
    unsigned start = (v->video_row_base[y] + v->video_row_pan[y]) & 0xffffu;
    uint8_t mask = v->vga.dac_mask;
    for (unsigned x = 0; x < width;) {
        unsigned n = width - x;
        const uint8_t *src = video_linear_span(v, (start + x) & 0xffffu, &n);
        if (scale == 2) for (unsigned i = 0; i < n; i++) {
            uint32_t c = lut[src[i] & mask];
            dest[0] = c; dest[1] = c; dest += 2;
        } else for (unsigned i = 0; i < n; i++) {
            uint32_t c = lut[src[i] & mask];
            for (unsigned k = 0; k < scale; k++) *dest++ = c;
        }
        x += n;
    }
}
/* Rows of [start, start + width) that lie in a damaged backing page. */
static bool video_linear_damaged(unsigned start, unsigned width, uint16_t damage)
{
    if (!damage || !width) return false;
    unsigned first = start >> 12, last = ((start + width - 1) & 0xffffu) >> 12;
    for (unsigned page = first;; page = (page + 1) & 15) {
        if (damage & (1u << page)) return true;
        if (page == last) return false;
    }
}
/* One cadence policy for the wait, dirty sampler and presenter. Keep the
 * microsecond phase internally; only the public timeout is rounded up. */
uint64_t dosvm_vga_period_us(struct dosvm *v, uint64_t tick)
{
    uint64_t period = vga_frame_us(&v->vga);
    const struct dos_video_mode *mode = dos_video_mode(v->vbe_mode);
    cvga_geometry g = {0};
    if (mode) period = v->vbe_frame_us ? v->vbe_frame_us : dos_video_frame_us(mode);
    else if (cvga_get_geometry(&v->vga, &g) && !g.text && (v->vga.gc[5] & 0x40) &&
             !(v->video_flip_run >= 2 && tick * 1000u - v->video_flip_us <= period * 2)) period *= 2;
    return period;
}
unsigned dosvm_vga_period_ms(struct dosvm *v)
{
    uint64_t period = dosvm_vga_period_us(v, g_ticks);
    unsigned ms = (unsigned)((period + 999) / 1000);
    return ms > CIUKI_DOSVM_WAIT_MAX_MS ? CIUKI_DOSVM_WAIT_MAX_MS : ms ? ms : 1;
}

uint64_t dosvm_vga_next_due(uint64_t due_us, uint64_t period, uint64_t tick)
{
    uint64_t next = due_us + period;
    return next / 1000u > tick ? next : tick * 1000u + period;
}

void dosvm_present_notify(struct dosvm *v)
{
    if (v->present_wait.head) kwait_wake_ready(&v->present_wait);
}

void dosvm_present_checkpoint(struct dosvm *v)
{
    if (!v->present_wait.head) return;
    /* Deferred/VM thread context only. The predicate never walks PTEs or
     * converts pixels. Observe direct stores even without a trapped OUT. */
    if (deadline_passed(v->present_sample_due_us / 1000u) && v->info.state < DOSVM_STOPPING &&
        !v->fullscreen && !v->fullscreen_hold) {
        v->present_sample_due_us = dosvm_vga_next_due(v->present_sample_due_us, dosvm_vga_period_us(v, g_ticks), g_ticks);
        /* fx-27: observe D pages only; the presenter reads chained pages
         * from the linear backing, so no deinterleave per sample. */
        if (!v->fullscreen && v->as.pd_phys) video_collect(v, false);
        if (v->vbe_mode && dosvm_vbe_dirty(v, false)) {
            v->present_vbe_changes++; dosvm_launch_video(v);
        }
    }
    dosvm_present_notify(v);
}

/* fx-accept: one record per change of the windowed layout, also in quiet
 * boots: the acceptance suite (tests/suites/acc-t23.json) and the T23
 * captures see a DOS game leave the text prompt for its graphics mode (the
 * demo loop or gameplay follows). vbe is the VBE mode number (0 for the VGA
 * model), width/height the presented geometry, text 1 for a text mode. The
 * prefix is not "[dosvm]" on purpose: the f3 records keep their counts. */
#define DOSVM_WINDOW_VIDEO_RECORDS 32u
static void window_video_record(struct dosvm *v, unsigned vbe, unsigned width, unsigned height, unsigned text)
{
    /* bit 63 set: never 0, the value of a new VM */
    uint64_t key = 1ull << 63 | (uint64_t)(vbe & 0xffffu) << 32 | (uint64_t)(width & 0x7fffu) << 16 |
                   (uint64_t)(height & 0x7fffu) << 1 | (text ? 1u : 0u);
    if (key == v->window_video_key) return;
    v->window_video_key = key;
    if (v->window_video_records >= DOSVM_WINDOW_VIDEO_RECORDS) return;
    v->window_video_records++;
    klog("[dosvm-window] video vm=%u gen=%u vbe=%x width=%u height=%u text=%u",
         v->info.key.id, v->info.key.generation, vbe, width, height, text);
}

/* fx-egavideo: the CRTC latch the window draws with (virtual_vga.h
 * cvga_latch). The one the guest's retrace polls took (dosvm_vga_status)
 * while it is at most VIDEO_LATCH_PERIODS refreshes old: a guest that
 * polls Input Status 1 every frame sees its start address and pel pan
 * take effect together, at the retrace, as on a VGA. A guest that never
 * polls, or stopped polling, is drawn with the live registers. */
#define VIDEO_LATCH_PERIODS 2u
static bool video_scan_latch(const struct dosvm *v, uint64_t tick, cvga_latch *out)
{
    uint64_t now = tick * 1000u, refresh = vga_frame_us(&v->vga);
    if (v->video_latch_us && now >= v->video_latch_us &&
        now - v->video_latch_us <= VIDEO_LATCH_PERIODS * refresh + 1000u) {
        *out = v->video_latch;
        return true;
    }
    cvga_scan_latch(&v->vga, out);
    return false;
}
static bool latch_same(const cvga_latch *a, const cvga_latch *b)
{ return a->start == b->start && a->pel_pan == b->pel_pan && a->byte_pan == b->byte_pan; }
/* fx-egavideo: the polled latch expired (the guest stopped reading Input
 * Status 1) while the live start address or pan differ from the frame on
 * screen. A VGA latches them at every vertical retrace, polled or not, so
 * the last flip before a guest goes idle (a start written after its final
 * poll) must reach the window: dosvm_client.c present_events, which the
 * presenter's 33 ms wait re-evaluates, wakes it to draw the live registers.
 * Not in a VBE mode, whose frames do not use the VGA latch. */
bool dosvm_vga_latch_expired(const struct dosvm *v, uint64_t tick)
{
    cvga_latch live;
    if (!v->video_presented || !v->video_latch_us || v->vbe_mode) return false;
    if (video_scan_latch(v, tick, &live)) return false;
    return !latch_same(&live, &v->video_shown);
}
/* fx-egavideo: per-axis integer factors that keep the physical raster's
 * aspect. A row clocked at half the dot rate (SR01 bit 3: mode 0Dh, the
 * 40-column text modes) or in 256-colour shift mode shows each dot twice,
 * and a returned geometry row stands for scan_repeat scanlines (IBM VGA
 * Technical Reference 2-49 Clocking Mode, 2-84 Graphics Mode, 2-74
 * Maximum Scan Line); the largest whole multiple of that raster that fits
 * the window is drawn. Mode 0Eh (640x200 double-scanned) is 640x400 and
 * 40-column text or a 320x400 raster 640x400, as a VGA monitor shows
 * them, not a half-height or half-width image. A raster wider or taller
 * than the window keeps the former uniform factor. */
/* fx-egavideo round 3: the width of a row as the window draws it. Text
 * with nine-dot character clocks (Clocking Mode bit 0 clear), which a card
 * BIOS's text mode set programs (720x400 for 80 columns) and a full-screen
 * return brings back, is drawn with eight dots per cell when its raster is
 * wider than the window (cvga_render_row8_at CVGA_TEXT_8DOT): 80 columns
 * become 640 dots and 40 columns 320 doubled dots, the same cells and the
 * same 4:3 picture as eight-dot text. Any other row is drawn as it is. */
static unsigned video_drawn_width(const cvga_state *s, const cvga_geometry *g)
{
    unsigned dots = (s->seq[1] & 8) ? 2u : 1u;
    if (g->text && g->char_width == 9 && g->width * dots > DOSVM_VIDEO_WIDTH &&
        g->width / 9u * 8u * dots <= DOSVM_VIDEO_WIDTH) return g->width / 9u * 8u;
    return g->width;
}
static void video_scale(const cvga_state *s, const cvga_geometry *g, unsigned *xs, unsigned *ys)
{
    unsigned dots = ((s->seq[1] & 8) ? 2u : 1u) * (!g->text && ((s->gc[5] >> 5) & 3) >= 2 ? 2u : 1u);
    unsigned drawn = video_drawn_width(s, g);
    unsigned pw = drawn * dots, ph = g->height * g->scan_repeat, k = 0;
    if (pw && ph && pw <= DOSVM_VIDEO_WIDTH && ph <= DOSVM_VIDEO_HEIGHT) {
        k = DOSVM_VIDEO_WIDTH / pw;
        if (DOSVM_VIDEO_HEIGHT / ph < k) k = DOSVM_VIDEO_HEIGHT / ph;
    }
    if (k) { *xs = dots * k; *ys = g->scan_repeat * k; return; }
    k = DOSVM_VIDEO_WIDTH / drawn;
    if (DOSVM_VIDEO_HEIGHT / g->height < k) k = DOSVM_VIDEO_HEIGHT / g->height;
    *xs = *ys = k;
}

int dosvm_vga_present(struct dosvm *v, int (*row)(void *, unsigned, const void *, unsigned),
                      void *arg, uint64_t tick, struct ciuki_rect *damage)
{
    memset(damage, 0, sizeof(*damage));
    v->video_bands = 0;
    memset(v->video_rows,0,sizeof(v->video_rows));
    if (v->fullscreen || v->fullscreen_hold) return 0;
    if (v->launch_armed && !v->launch_ready) return 0;
    if (v->vbe_mode) {
        const struct dos_video_mode *m = dos_video_mode(v->vbe_mode);
        if (m) window_video_record(v, v->vbe_mode, m->width, m->height, 0);
        return dosvm_vbe_present(v,row,arg,tick,damage);
    }
    uint64_t period = dosvm_vga_period_us(v, tick);
    cvga_geometry current = {0};
    cvga_get_geometry(&v->vga, &current);
    window_video_record(v, 0, current.width, current.height, current.text ? 1u : 0u);
    v->video_present_rate = (unsigned)((1000000u + period / 2) / period);
    if (!v->video_presented || v->video_period_us != period) {
        v->video_due_us = v->video_presented ? v->video_tick * 1000u + period : tick * 1000u;
        v->video_period_us = period;
    }
    /* Check before harvest/dirty consumption, including palette and CRTC
     * changes. A completion write cannot bypass the per-VM cap. */
    if (v->video_presented && !current.text && tick < v->video_due_us / 1000u) return 0;
    v->present_samples++;
    /* Quantize the deadline to the host tick, retaining its fractional
     * phase: ceil(14.268 ms) on every frame would turn 70 Hz into 66 Hz.
     * Drop missed deadlines instead of accumulating a catch-up burst. */
    v->video_due_us = dosvm_vga_next_due(v->video_due_us, period, tick);
    uint64_t begin = dosvm_perf_task_clock();
    /* fx-27: collect D pages (including dirt carried by earlier plane
     * switches) without deinterleaving the chain-4 backing; the granules
     * are taken below, once the chained source is known. */
    video_collect(v, false);
    uint32_t display = v->vga.display_changes, changes = v->vga.changes;
    uint8_t dac_mask = v->vga.dac_mask;
    uint32_t starts = v->video_starts;
    unsigned phase = ((tick / DOSVM_BLINK_TICKS) & 1 ? 0 : CVGA_BLINK_VISIBLE) |
                     ((tick / DOSVM_CURSOR_TICKS) & 1 ? 0 : CVGA_CURSOR_VISIBLE);
    phase=dosvm_caret_phase(&v->caret_clock,&v->vga,tick,current.text,v->fullscreen,phase);
    /* fx-egavideo: with a polled latch, the guest's own start-address and
     * pel-pan writes (dosvm_vga_port video_latched_writes) change nothing
     * shown until the next retrace latch; any other scanout change does. */
    cvga_latch latch;
    bool polled = video_scan_latch(v, tick, &latch);
    uint32_t latched_writes = v->video_latched_writes;
    bool display_changed = polled ?
        display - v->video_display != latched_writes - v->video_latched_writes_seen :
        display != v->video_display;
    if (v->video_presented && !display_changed && latch_same(&latch, &v->video_shown)) {
        v->video_display = display; v->video_latched_writes_seen = latched_writes;
    }
    if (v->video_presented && !display_changed && latch_same(&latch, &v->video_shown) && changes == v->video_changes &&
        !memcmp(&current, &v->video_geometry, sizeof(current)) && (!current.text || phase == v->video_phase)) {
        v->video_tick = tick; v->video_phase = phase; v->video_seen_start = starts;
        v->perf.present_cycles += dosvm_perf_task_clock() - begin;
        return 0; /* unchanged models do not scan rows */
    }
    /* Scan live planes across row-group yields. Window tearing is allowed:
     * stores can appear in this sample or the next. New dirt/change counters
     * remain pending; exact comparison re-samples the previous scanout bytes
     * next time, without copying all four planes for every sample. */
    const cvga_state *scan = &v->vga;
    cvga_geometry g = {0};
    bool supported = cvga_get_geometry(scan, &g) && g.width && g.height &&
                     video_drawn_width(scan, &g) <= DOSVM_VIDEO_WIDTH && g.height <= DOSVM_VIDEO_HEIGHT;
    /* fx-egavideo round 3: drawn is the row width the window converts;
     * g keeps the raster (720 for nine-dot 80-column text). */
    unsigned xscale = 1, yscale = 1, width = 0, height = 0, left = 0, top = 0;
    unsigned drawn = supported ? video_drawn_width(scan, &g) : 0;
    unsigned text_flags = drawn != g.width ? CVGA_TEXT_8DOT : 0;
    if (supported) {
        video_scale(scan, &g, &xscale, &yscale);
        width = drawn * xscale; height = g.height * yscale;
        left = (DOSVM_VIDEO_WIDTH - width) / 2; top = (DOSVM_VIDEO_HEIGHT - height) / 2;
    } else memset(&g, 0, sizeof(g)); /* custom scanout: a black frame, VM keeps running */
    bool full = !v->video_presented || display_changed || !latch_same(&latch, &v->video_shown) ||
                memcmp(&g, &v->video_geometry, sizeof(g));
    bool borders = !v->video_presented || memcmp(&g, &v->video_geometry, sizeof(g));
    bool planar_cached = (v->video_modex || v->video_chain4) && v->video_presented;
    if (full) {
        unsigned base, pan;
        v->video_chain4 = supported && cvga_chain4_row_at(scan, &latch, 0, &base, &pan);
        v->video_modex = supported && !v->video_chain4;
        for (unsigned y = 0; y < g.height && (v->video_modex || v->video_chain4); y++) {
            bool valid = v->video_chain4 ? cvga_chain4_row_at(scan, &latch, y, &base, &pan) :
                                          cvga_modex_row_at(scan, &latch, y, &base, &pan);
            if (!valid) { v->video_modex = v->video_chain4 = false; break; }
            v->video_row_base[y] = base; v->video_row_pan[y] = (uint8_t)pan;
            if (!(y & 3)) kpreempt_point();
        }
        v->video_linear_rows = v->video_chain4;
        for (unsigned y = 0; y < g.height && v->video_linear_rows; y++)
            v->video_linear_rows = !(v->video_row_base[y] & 3u);
    }
    /* fx-27: while the chain-4 window is open, its linear backing is the
     * complete chained image; any other scanout reads planes made current
     * first. Take and clear the dirty granules atomically with respect to
     * the VM worker: a store after this point stays marked for the next
     * frame (granules, or a D page for the next collection). */
    bool linear = supported && v->video_chain4 && v->video_linear_rows && v->video_direct == VIDEO_LINEAR;
    if (!linear) video_linear_flush(v);
    memcpy(v->video_taken, v->vga.dirty, sizeof(v->video_taken));
    memset(v->vga.dirty, 0, sizeof(v->vga.dirty));
    uint16_t linear_damage = v->video_linear_damage;
    v->video_linear_damage = 0;
    /* video_indexes keeps the layout of the source that filled it; a
     * change of source compares every row again (recorded below, once rows
     * are actually compared). */
    bool layout = v->video_index_linear != linear;
    bool indexed = v->video_modex || v->video_chain4;
    if (g.text) for (unsigned i = 0; i < CVGA_DIRTY_BYTES && !full; i++) full = v->video_taken[2][i] != 0;
    if (!full && changes == v->video_changes && (!g.text || phase == v->video_phase)) {
        v->video_tick = tick; v->video_phase = phase;
        v->video_seen_start = starts;
        v->perf.present_cycles += dosvm_perf_task_clock() - begin;
        return 0; /* an idle prompt/game never scans every row at the poll rate */
    }
    v->video_index_linear = linear;
    /* 101-b: one palette delta per sampled frame. Retained source indexes
     * let an unused DAC entry produce no conversion or surface traffic. */
    bool palette_changed = false;
    uint32_t palette_delta[8] = {0};
    if (!v->video_lut_valid || v->video_lut_display != display) {
        for (unsigned i = 0; i < 256; i++) {
            uint32_t color = rgb(scan, (uint8_t)i);
            if (!v->video_lut_valid || color != v->video_lut[i]) {
                palette_delta[i/32] |= 1u << (i%32);
                palette_changed = true;
            }
            v->video_lut[i] = color;
        }
        v->video_lut_display = display; v->video_lut_valid = true;
    }
    uint8_t bands[DOSVM_VIDEO_HEIGHT / DOSVM_VIDEO_BAND] = {0};
    uint8_t dirty_rows[DOSVM_VIDEO_HEIGHT] = {0};
    /* Text shares the retained index rows with the graphics fast paths.
     * Compare actual dots before RGB conversion. Cursor-register writes
     * advance display_changes, but only the old/new cursor cells differ;
     * page dirt, repeated stores and an unused font edit need no repaint.
     * A palette change still converts equal indexes to their new RGB. */
    bool text_cached = g.text && v->video_presented && v->video_geometry.text && !borders;
    if (supported) for (unsigned y = 0; y < g.height; y++) {
        if (!(y & 3)) kpreempt_point();
        unsigned band = y / DOSVM_VIDEO_BAND;
        if (g.text) {
            if (!full && !cvga_row_reads_dirty_at(scan, &latch, y, v->video_taken) &&
                !((phase ^ v->video_phase) && cvga_row_phase_sensitive(scan, y))) continue;
            if (cvga_render_row8_at(scan, &latch, y, v->video_row, sizeof(v->video_row),
                                    phase | text_flags) != drawn) {
                v->video_presented = false;
                return 0;
            }
            if (!text_cached || palette_changed || memcmp(v->video_indexes[y], v->video_row, drawn)) {
                memcpy(v->video_indexes[y], v->video_row, drawn);
                dirty_rows[y] = 1;
            }
            continue;
        }
        if ((indexed || !bands[band]) && (full || layout || (v->video_chain4 ?
            cvga_chain4_dirty(v->video_row_base[y], v->video_row_pan[y], g.width, v->video_taken) ||
            (linear && video_linear_damaged((v->video_row_base[y] + v->video_row_pan[y]) & 0xffffu,
                                            g.width, linear_damage)) : v->video_modex ?
            cvga_modex_dirty(v->video_row_base[y], v->video_row_pan[y], g.width, v->video_taken) :
            cvga_row_reads_dirty_at(scan, &latch, y, v->video_taken)) ||
            (g.text && (phase ^ v->video_phase) && cvga_row_phase_sensitive(scan, y)))) {
            bool force = !planar_cached || borders || g.blank || layout ||
                v->video_geometry.blank != g.blank || v->video_dac_mask != scan->dac_mask;
            unsigned changed = !indexed ? 1 : linear ? video_linear_changed(v, y, g.width, force) :
                video_planar_changed(v, scan, y, g.width, force);
            if (!changed && indexed && palette_changed) {
                for (unsigned x=0;x<g.width;x++) {
                    unsigned index=v->video_indexes[y][x] & dac_mask;
                    if (palette_delta[index/32] & (1u << (index%32))) {
                        changed=2; /* equal indexes, provably different RGB */
                        break;
                    }
                }
            }
            if (changed) {
                bands[band] = 1; dirty_rows[y] = (uint8_t)changed;
            }
        }
    }
    unsigned first = DOSVM_VIDEO_HEIGHT, last = 0, rendered = UINT32_MAX;
    bool restart = false;
    for (unsigned y = 0; y < DOSVM_VIDEO_HEIGHT; y++) {
        if (!(y & 3)) kpreempt_point();
        if (v->vbe_mode || v->fullscreen || v->fullscreen_hold ||
            v->info.state >= DOSVM_STOPPING) { restart = true; break; }
        bool inside = supported && y >= top && y < top + height;
        unsigned source = inside ? (y - top) / yscale : 0;
        bool dirty = inside ? (indexed || g.text ? dirty_rows[source] : full || bands[source / DOSVM_VIDEO_BAND]) : borders;
        if (!dirty) continue;
        if (!inside) memset(v->video_pixels, 0, sizeof(v->video_pixels));
        else if (source != rendered) {
            /* Conversion overwrites the complete image span. Clear only
             * its horizontal borders, avoiding a second 640-pixel store
             * pass for the usual full-width Mode X/Y output. */
            if (left) memset(v->video_pixels, 0, left * sizeof(uint32_t));
            if (left + width < DOSVM_VIDEO_WIDTH)
                memset(v->video_pixels + left + width, 0,
                       (DOSVM_VIDEO_WIDTH - left - width) * sizeof(uint32_t));
            if (g.text) {
                memcpy(v->video_row, v->video_indexes[source], drawn);
            } else if (linear && !g.blank) {
                video_linear_row32(v, source, g.width, xscale, v->video_lut, v->video_pixels + left);
                v->perf.linear_direct++;
            } else if (v->video_chain4 && !g.blank) {
                cvp_chain4_row32(scan, v->video_row_base[source], v->video_row_pan[source],
                                 g.width, xscale, v->video_lut, v->video_pixels + left);
            } else if (v->video_modex && !g.blank) {
                cvp_modex_row32(scan, v->video_row_base[source], v->video_row_pan[source],
                                g.width, xscale, v->video_lut, v->video_pixels + left);
            } else if (cvga_render_row8_at(scan, &latch, source, v->video_row, sizeof(v->video_row), phase) != g.width) {
                /* The guest changed scanout during this frame: redraw it whole. */
                restart = true;
                break;
            }
            if (!indexed || g.blank) for (unsigned x = 0, dest = left; x < drawn; x++) {
                uint32_t pixel = g.blank ? 0 : v->video_lut[v->video_row[x]];
                for (unsigned copy = 0; copy < xscale; copy++) v->video_pixels[dest++] = pixel;
            }
            v->perf.converted_bytes += drawn;
            rendered = source;
        }
        /* fx-27: an exact index difference proves the row changed; the
         * surface writer then needs no comparison with its old contents. */
        v->video_row_proven = inside && indexed && !g.blank && dirty_rows[source] == 2;
        int e = row(arg, y, v->video_pixels, sizeof(v->video_pixels));
        v->video_row_proven = false;
        if (e<0) {
            v->perf.present_cycles += dosvm_perf_task_clock() - begin;
            v->video_presented = false; return e;
        } /* retry whole after a partial write */
        if (e>0) continue; /* destination already contains this scanline */
        v->perf.rows++;
        v->video_bands |= 1ull << (y / DOSVM_VIDEO_BAND);
        v->video_rows[y/32] |= 1u<<(y%32);
        if (y < first) first = y;
        last = y + 1;
    }
    v->video_tick = tick; v->video_phase = phase; v->video_display = display;
    v->video_latched_writes_seen = latched_writes;
    v->video_shown = latch;
    v->video_changes = changes;
    v->video_seen_start = starts;
    v->video_geometry = g;
    /* A mask change across a yield must stay pending with its display
     * generation, even if some live rows already used the new mask. */
    v->video_dac_mask = dac_mask;
    v->video_presented = !restart;
    v->perf.present_cycles += dosvm_perf_task_clock() - begin;
    if (!last) return 0;
    v->video_frames++;
    *damage = (struct ciuki_rect){0, (int32_t)first, 0, (int32_t)first, DOSVM_VIDEO_WIDTH, last - first};
    return 1;
}

/* Probe/host digest sink: the complete frame, every row in order. */
struct frame_sink {
    struct sha256_ctx sha; unsigned next;
    int (*row)(void *,unsigned,const void *,unsigned); void *arg;
};
static int hash_row(void *arg, unsigned y, const void *pixels, unsigned bytes)
{
    struct frame_sink *sink = arg;
    if (y != sink->next || bytes != DOSVM_VIDEO_WIDTH * 4) return -EINVAL;
    if (sink->row) {
        int error=sink->row(sink->arg,y,pixels,bytes);
        if (error) return error;
    }
    sha256_update(&sink->sha, pixels, bytes);
    sink->next++;
    return 0;
}
int dosvm_frame_capture(struct dosvm *v, uint64_t tick, struct dosvm_frame *out,
                       int (*row)(void *,unsigned,const void *,unsigned),void *arg)
{
    /* This scanout consumer only reads the model. Publish pending pages but
     * retain the writable aperture; closing it strands a planar stream until
     * a changed map mask, since the old fault retry only admits chain-4. */
    dosvm_vga_sync(v, false);
    struct frame_sink sink = {.next = 0,.row=row,.arg=arg};
    struct ciuki_rect damage;
    sha256_init(&sink.sha);
    v->video_presented = false;                   /* every row, borders included */
    int e = v->vbe_mode ? dosvm_vbe_capture(v,hash_row,&sink,tick,&damage) :
        dosvm_vga_present(v, hash_row, &sink, tick, &damage);
    v->video_presented = false;                   /* a window redraws its surface whole */
    if (e < 0) return e;
    if (sink.next != DOSVM_VIDEO_HEIGHT) return -EAGAIN; /* scanout changed mid-frame */
    sha256_final(&sink.sha, out->digest);
    const cvga_geometry *g = &v->video_geometry;
    out->width = g->width; out->height = g->height; out->text = g->text;
    /* fx-egavideo: the horizontal factor (video_scale); equal to the
     * former uniform one for every raster that kept its aspect before. */
    unsigned xscale = 0, yscale = 0;
    if (g->width && g->height) video_scale(&v->vga, g, &xscale, &yscale);
    out->scale = xscale;
    uint8_t mode = 0;
    dosvm_read(v, 0x449, &mode, 1);
    out->mode = v->vbe_mode ? v->vbe_mode : mode;
    return 0;
}
int dosvm_frame_digest(struct dosvm *v,uint64_t tick,struct dosvm_frame *out)
{ return dosvm_frame_capture(v,tick,out,0,0); }

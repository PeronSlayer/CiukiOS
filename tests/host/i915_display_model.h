/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 11 (port plan P4a; docs/design/f7-family-intel-gen2-gen3.md
 * section 22): the display half of the gen2/gen3 host model
 * (tests/host/i915_gpu_model.h includes it before its register lease).
 *
 * What a firmware leaves and what the Linux v6.1.100 i915 display units
 * read and write on these chips, to the depth the functional gates of plan
 * P4.12a need (not a register-exact simulation):
 *  - pipes A/B: timings, PIPECONF, the scan-line counter (PIPEDSL) and on
 *    gen3 the frame counter (PIPEFRAME/PIPEFRAMEPIXEL) running from the
 *    model clock while the pipe and its DPLL are enabled, stopped otherwise
 *    (display/intel_display.c intel_wait_for_pipe_scanline_stopped/moving);
 *  - PIPESTAT (status bits written to clear, enable bits in the high
 *    half) and the interrupt registers (ISR -> IMR -> IIR, IIR written to
 *    clear, IER never set by the port's polled mode): a vertical blank
 *    sets the pipe's vblank status and, when enabled and unmasked, its
 *    pipe-event bit in IIR, whether or not IER is set (the polled handler
 *    reads IIR);
 *  - the panel power sequencer (PP_STATUS follows PP_CONTROL's target);
 *  - GMBUS: an EDID at 0x50 on the pins that have a monitor (index reads
 *    and plain reads, four bytes per GMBUS3 read), NAK elsewhere; the GPIO
 *    lines of the bit-banged buses read back released (no slave: NAK), so
 *    DVO transmitter probing and the i830's bit-banged DDC find nothing;
 *  - CRT hotplug on the chips that have it (PORT_HOTPLUG_EN's forced
 *    detection completes at once and latches the monitor sense in
 *    PORT_HOTPLUG_STAT, whose status bits are written to clear; plugging or
 *    unplugging the monitor with the interrupt enabled raises the display
 *    port interrupt: display/intel_crt.c intel_crt_detect_hotplug,
 *    i915_irq.c i9xx_hpd_irq_ack);
 *  - the legacy VGA sequencer and miscellaneous-output ports;
 *  - a video BIOS image with a VBT for the owner's ROM hook.
 * Everything else reads back what was written (the model's register array).
 * The state lives apart from struct model (DM) and is reset with it. */
#ifndef CIUKI_I915_DISPLAY_MODEL_H
#define CIUKI_I915_DISPLAY_MODEL_H

#define D_GPIO_FIRST 0x5010u
#define D_GPIO_LAST 0x502cu
#define D_GMBUS0 0x5100u
#define D_GMBUS1 0x5104u
#define D_GMBUS2 0x5108u
#define D_GMBUS3 0x510cu
#define D_GMBUS5 0x5120u
#define D_DPLL(p) (0x6014u + 4u * (p))
#define D_FP0(p) (0x6040u + 8u * (p))
#define D_FP1(p) (0x6044u + 8u * (p))
#define D_IER 0x20a0u
#define D_IIR 0x20a4u
#define D_IMR 0x20a8u
#define D_ISR 0x20acu
#define D_HTOTAL(p) (0x60000u + 0x1000u * (p))
#define D_HBLANK(p) (0x60004u + 0x1000u * (p))
#define D_HSYNC(p) (0x60008u + 0x1000u * (p))
#define D_VTOTAL(p) (0x6000cu + 0x1000u * (p))
#define D_VBLANK(p) (0x60010u + 0x1000u * (p))
#define D_VSYNC(p) (0x60014u + 0x1000u * (p))
#define D_PIPESRC(p) (0x6001cu + 0x1000u * (p))
#define D_ADPA 0x61100u
#define D_HOTPLUG_EN 0x61110u
#define D_HOTPLUG_STAT 0x61114u
#define D_SDVOB 0x61140u
#define D_SDVOC 0x61160u
#define D_LVDS 0x61180u
#define D_PP_STATUS 0x61200u
#define D_PP_CONTROL 0x61204u
#define D_BLC_PWM_CTL 0x61254u
#define D_TV_CTL 0x68000u
#define D_TV_DAC 0x68004u
#define D_PIPEDSL(p) (0x70000u + 0x1000u * (p))
#define D_PIPECONF(p) (0x70008u + 0x1000u * (p))
#define D_PIPESTAT(p) (0x70024u + 0x1000u * (p))
#define D_PIPEFRAME(p) (0x70040u + 0x1000u * (p))
#define D_PIPEFRAMEPIXEL(p) (0x70044u + 0x1000u * (p))
#define D_DSPCNTR(pl) (0x70180u + 0x1000u * (pl))
#define D_DSPADDR(pl) (0x70184u + 0x1000u * (pl))
#define D_DSPSTRIDE(pl) (0x70188u + 0x1000u * (pl))
#define D_DSPSIZE(pl) (0x70190u + 0x1000u * (pl))
#define D_VGACNTRL 0x71400u
#define D_SWF0 0x71410u

#define D_PIPE_ENABLE (1u << 31)
#define D_DPLL_VCO (1u << 31)
#define D_VBLANK_STATUS ((1u << 1) | (1u << 2))     /* PIPE_VBLANK_INTERRUPT_STATUS, PIPE_START_VBLANK_INTERRUPT_STATUS */
#define D_IRQ_USER (1u << 1)
#define D_IRQ_PIPE_A_EVENT (1u << 6)
#define D_IRQ_PIPE_B_EVENT (1u << 4)
#define D_IRQ_PIPE_A_VBLANK (1u << 7)
#define D_IRQ_PIPE_B_VBLANK (1u << 5)
#define D_IRQ_DISPLAY_PORT (1u << 17)                /* I915_DISPLAY_PORT_INTERRUPT */
#define D_CRT_HOTPLUG_FORCE_DETECT (1u << 3)         /* PORT_HOTPLUG_EN */
#define D_CRT_HOTPLUG_INT_EN (1u << 9)
#define D_CRT_HOTPLUG_MONITOR (3u << 8)              /* PORT_HOTPLUG_STAT: CRT_HOTPLUG_MONITOR_COLOR */
#define D_CRT_HOTPLUG_INT_STATUS (1u << 11)

struct display_pipe { uint64_t started; uint64_t frames_seen; bool running; };
struct display_model {
    bool on;                               /* the owner lent the display (the scenario's cfg.display) */
    struct display_pipe pipe[2];
    uint32_t iir, pipestat[2];             /* latched status */
    /* GMBUS */
    uint8_t edid[2][128];                  /* [0] the VGA DDC pin (2), [1] the panel pin (3) */
    bool has_edid[2];
    bool crt_load;                         /* a monitor loads the VGA DAC (load detection senses it) */
    uint32_t hotplug_stat;                 /* PORT_HOTPLUG_STAT: latched status */
    unsigned hotplug_irqs;                 /* display port interrupts raised by a plug or unplug */
    uint32_t gmbus_data;                   /* what the next GMBUS3 read answers */
    uint32_t gmbus_status;                 /* GMBUS2 bits */
    const uint8_t *gmbus_src;              /* the device's bytes of the running read */
    uint32_t gmbus_at, gmbus_left;
    unsigned gmbus_reads, gmbus_naks, gpio_reads;
    /* the legacy VGA ports */
    uint8_t vga_sr_index, vga_sr[8], vga_msr;
    unsigned vga_port_reads, vga_port_writes;
    /* the video BIOS image */
    uint8_t rom[4096];
    uint32_t rom_bytes;
    unsigned rom_maps;
    /* counters for the scenarios */
    unsigned vblanks[2], iir_reads, pipe_enables, pipe_disables, ier_nonzero;
};
static struct display_model DM;

static bool dm_pipe_running(unsigned p)
{
    return (M.regs[D_PIPECONF(p) / 4] & D_PIPE_ENABLE) && (M.regs[D_DPLL(p) / 4] & D_DPLL_VCO);
}
static uint64_t dm_line_ns(unsigned p);
static uint32_t dm_htotal(unsigned p) { return ((M.regs[D_HTOTAL(p) / 4] >> 16) & 0x1fffu) + 1u; }
static uint32_t dm_vtotal(unsigned p) { return ((M.regs[D_VTOTAL(p) / 4] >> 16) & 0x1fffu) + 1u; }
static uint32_t dm_vblank_start(unsigned p) { return (M.regs[D_VBLANK(p) / 4] & 0x1fffu) + 1u; }
static unsigned dm_ffs(uint32_t v) { unsigned n = 0; while (v) { n++; if (v & 1u) return n; v >>= 1; } return 0; }
/* The pipe's dot clock in kHz from its DPLL, as the hardware derives it
 * (display/intel_display.c i9xx_crtc_clock_get 3048-3125, intel_dpll.c
 * i9xx_calc_dpll_params: dot = ref * (5 * (m1 + 2) + (m2 + 2)) / (n + 2) /
 * (p1 * p2); gen2: 48 MHz reference, gen3: 96 MHz). The vertical-blank
 * timestamps the DRM core computes from the scan line assume the frame
 * lasts htotal * vtotal / dot clock, so the model's pipe must run at it. */
static uint32_t dm_dotclock(unsigned p)
{
    uint32_t dpll = M.regs[D_DPLL(p) / 4], fp = M.regs[((dpll & (1u << 8)) ? D_FP1(p) : D_FP0(p)) / 4];
    uint32_t n = (fp >> 16) & 0x3fu, m1 = (fp >> 8) & 0x3fu, m2 = fp & 0x3fu, p1, p2, ref;
    if (!M.gen3) {
        uint32_t lvds = M.device == 0x3577 ? 0 : M.regs[D_LVDS / 4];
        ref = 48000;
        if (p == 1 && (lvds & (1u << 31))) {
            p1 = dm_ffs((dpll >> 16) & 0x3fu);
            p2 = (lvds & (3u << 4)) == (3u << 4) ? 7 : 14;
        } else {
            p1 = (dpll & (1u << 21)) ? 2 : ((dpll >> 16) & 0x3fu) + 2;
            p2 = (dpll & (1u << 23)) ? 4 : 2;
        }
    } else {
        ref = 96000;
        p1 = dm_ffs((dpll >> 16) & 0xffu);
        if (((dpll >> 26) & 3u) == 2) p2 = (dpll & (1u << 24)) ? 7 : 14;
        else p2 = (dpll & (1u << 24)) ? 5 : 10;
    }
    if (!p1) return 0;
    return ref * (5u * (m1 + 2u) + (m2 + 2u)) / (n + 2u) / (p1 * p2);
}
static uint64_t dm_line_ns(unsigned p)
{
    uint32_t dot = dm_dotclock(p);
    return dot ? (uint64_t)dm_htotal(p) * 1000000u / dot : 0;
}
static uint64_t dm_frame_ns(unsigned p) { return dm_line_ns(p) * dm_vtotal(p); }

/* ISR -> IMR -> IIR: an event latches in IIR when its IMR bit is clear,
 * with or without IER (gen2: 16-bit registers at the same offsets). */
static void dm_raise(uint32_t bits)
{
    DM.iir |= bits & ~M.regs[D_IMR / 4];
}

/* Advance the pipes to the model clock: each frame that passed its vertical
 * blank start latches the vblank status; with the status enabled (the high
 * half of PIPESTAT) the pipe's event reaches IIR. */
static void dm_tick(void)
{
    if (!DM.on) return;
    for (unsigned p = 0; p < 2; p++) {
        struct display_pipe *s = &DM.pipe[p];
        bool running = dm_pipe_running(p) && dm_line_ns(p) != 0;
        if (running && !s->running) { s->started = M.clock; s->frames_seen = 0; DM.pipe_enables++; }
        if (!running && s->running) DM.pipe_disables++;
        s->running = running;
        if (!running) continue;
        uint64_t frame = dm_frame_ns(p), elapsed = M.clock - s->started;
        /* frames whose vblank start (line vblank_start of the frame) passed */
        uint64_t vbl = (uint64_t)dm_vblank_start(p) * dm_line_ns(p);
        uint64_t seen = elapsed >= vbl ? (elapsed - vbl) / frame + 1u : 0;
        if (seen != s->frames_seen) {
            DM.vblanks[p] += (unsigned)(seen - s->frames_seen);   /* several when the clock jumped past them */
            s->frames_seen = seen;
            DM.pipestat[p] |= D_VBLANK_STATUS;
            uint32_t enabled = M.regs[D_PIPESTAT(p) / 4] >> 16;
            if (enabled & D_VBLANK_STATUS) dm_raise(p ? D_IRQ_PIPE_B_EVENT : D_IRQ_PIPE_A_EVENT);
            dm_raise(p ? D_IRQ_PIPE_B_VBLANK : D_IRQ_PIPE_A_VBLANK);
        }
    }
}
static uint32_t dm_scanline(unsigned p)
{
    struct display_pipe *s = &DM.pipe[p];
    if (!s->running) return M.regs[D_PIPEDSL(p) / 4];            /* a stopped pipe keeps its last line */
    uint32_t line = (uint32_t)(((M.clock - s->started) / dm_line_ns(p)) % dm_vtotal(p));
    M.regs[D_PIPEDSL(p) / 4] = line;
    return line;
}

/* ---- GMBUS ------------------------------------------------------------------ */
#define D_GMBUS_SW_RDY (1u << 30)
#define D_GMBUS_CYCLE_INDEX (2u << 25)
#define D_GMBUS_CYCLE_STOP (4u << 25)
#define D_GMBUS_HW_RDY (1u << 11)
#define D_GMBUS_SATOER (1u << 10)
static const uint8_t *dm_gmbus_device(uint32_t addr)
{
    uint32_t pin = M.regs[D_GMBUS0 / 4] & 7u;
    if (addr != 0x50) return NULL;
    if (pin == 2 && DM.has_edid[0]) return DM.edid[0];
    if (pin == 3 && DM.has_edid[1]) return DM.edid[1];
    return NULL;
}
#define D_GMBUS_HW_WAIT_PHASE (1u << 14)
/* The next up to four bytes of the running read into GMBUS3; gmbus_left
 * counts the bytes not yet handed to the CPU, this chunk included. */
static void dm_gmbus_load(void)
{
    DM.gmbus_data = 0;
    for (unsigned i = 0; i < 4 && i < DM.gmbus_left; i++)
        DM.gmbus_data |= (uint32_t)(DM.gmbus_src ? DM.gmbus_src[(DM.gmbus_at + i) & 127u] : 0xffu) << (8u * i);
}
/* GMBUS3 was read: the chunk is consumed; more data keeps HW_RDY, the end
 * of the cycle's bytes leaves the controller in its wait phase (the
 * driver's gmbus_wait(GMBUS_HW_WAIT_PHASE) after every message,
 * display/intel_gmbus.c do_gmbus_xfer). */
static uint32_t dm_gmbus3(void)
{
    uint32_t v = DM.gmbus_data, n = DM.gmbus_left < 4 ? DM.gmbus_left : 4;
    DM.gmbus_left -= n;
    DM.gmbus_at += n;
    if (DM.gmbus_left) dm_gmbus_load();
    else DM.gmbus_status = (DM.gmbus_status & ~D_GMBUS_HW_RDY) | D_GMBUS_HW_WAIT_PHASE;
    return v;
}
static void dm_gmbus1(uint32_t v)
{
    if (v & (1u << 31)) { DM.gmbus_status &= ~D_GMBUS_SATOER; return; }      /* GMBUS_SW_CLR_INT */
    if (!(v & D_GMBUS_SW_RDY)) return;
    uint32_t count = (v >> 16) & 0x1ffu, addr = (v >> 1) & 0x7fu;
    bool read = v & 1u;
    if (!count) { DM.gmbus_status &= ~(D_GMBUS_HW_RDY | D_GMBUS_HW_WAIT_PHASE); return; }   /* a bare stop: idle */
    const uint8_t *dev = dm_gmbus_device(addr);
    if (!dev) {
        DM.gmbus_status |= D_GMBUS_SATOER;
        DM.gmbus_status &= ~(D_GMBUS_HW_RDY | D_GMBUS_HW_WAIT_PHASE);
        DM.gmbus_naks++;
        return;
    }
    if (read) {
        DM.gmbus_src = dev;
        if ((v & (7u << 25)) & D_GMBUS_CYCLE_INDEX) DM.gmbus_at = (v >> 8) & 0xffu;
        DM.gmbus_left = count;
        dm_gmbus_load();
        DM.gmbus_reads++;
        DM.gmbus_status = (DM.gmbus_status & ~D_GMBUS_HW_WAIT_PHASE) | D_GMBUS_HW_RDY;
    } else {
        /* A write: the first byte is the EDID offset (GMBUS3 was written
         * before GMBUS1, display/intel_gmbus.c gmbus_xfer_write_chunk);
         * the bytes are taken at once and the cycle waits. */
        DM.gmbus_at = M.regs[D_GMBUS3 / 4] & 0xffu;
        DM.gmbus_status |= D_GMBUS_HW_RDY | D_GMBUS_HW_WAIT_PHASE;
    }
}

/* A GPIO register of a bit-banged bus (display/intel_gmbus.c get_clock/
 * get_data, set_clock/set_data): the lines are open drain, low only while
 * the chip drives them low; no slave answers. */
static uint32_t dm_gpio_read(uint32_t off)
{
    uint32_t v = M.regs[off / 4] & ~((1u << 4) | (1u << 12));
    bool scl_low = (v & (1u << 1)) && !(v & (1u << 3));
    bool sda_low = (v & (1u << 9)) && !(v & (1u << 11));
    DM.gpio_reads++;
    return v | (scl_low ? 0 : 1u << 4) | (sda_low ? 0 : 1u << 12);
}
static void dm_gpio_write(uint32_t off, uint32_t v)
{
    uint32_t r = M.regs[off / 4];
    if (v & (1u << 0)) r = (r & ~(1u << 1)) | (v & (1u << 1));       /* clock direction */
    if (v & (1u << 2)) r = (r & ~(1u << 3)) | (v & (1u << 3));       /* clock value */
    if (v & (1u << 8)) r = (r & ~(1u << 9)) | (v & (1u << 9));       /* data direction */
    if (v & (1u << 10)) r = (r & ~(1u << 11)) | (v & (1u << 11));    /* data value */
    M.regs[off / 4] = r;
}

/* ---- the register hooks (called by the model's mmio_read/mmio_write) --------- */
static bool dm_read(uint32_t off, unsigned bytes, uint32_t *out)
{
    if (!DM.on) return false;
    uint32_t reg = off & ~3u, v;
    /* A register read costs bus time: upstream's raw polling loops
     * (display/intel_crt.c intel_crt_load_detect watches the scan line
     * without a delay) end because time passes while they read. */
    M.clock += 300;
    dm_tick();
    if (reg >= D_GPIO_FIRST && reg <= D_GPIO_LAST) v = dm_gpio_read(reg);
    else if (reg == D_GMBUS2) v = DM.gmbus_status;
    else if (reg == D_GMBUS3) v = dm_gmbus3();
    else if (reg == D_IIR) { v = DM.iir; DM.iir_reads++; }
    else if (reg == D_ISR) v = 0;
    else if (reg == D_PIPEDSL(0) || reg == D_PIPEDSL(1)) v = dm_scanline(reg == D_PIPEDSL(1));
    else if (reg == D_PIPESTAT(0) || reg == D_PIPESTAT(1)) {
        unsigned p = reg == D_PIPESTAT(1);
        v = (M.regs[reg / 4] & 0xffff0000u) | (DM.pipestat[p] & 0xffffu);
    } else if (reg == D_PIPEFRAME(0) || reg == D_PIPEFRAME(1) || reg == D_PIPEFRAMEPIXEL(0) || reg == D_PIPEFRAMEPIXEL(1)) {
        unsigned p = (reg >> 12) & 1u;
        struct display_pipe *s = &DM.pipe[p];
        uint64_t frame = s->running ? (M.clock - s->started) / dm_frame_ns(p) : 0;
        uint64_t pixel = s->running ? ((M.clock - s->started) % dm_frame_ns(p)) * dm_htotal(p) / dm_line_ns(p) : 0;
        v = (reg & 0xfffu) == 0x40u ? (uint32_t)((frame >> 8) & 0xffffu)
                                    : (uint32_t)(((frame & 0xffu) << 24) | (pixel & 0xffffffu));
    } else if (reg == D_TV_DAC) {
        /* No TV set attached: the three DAC sense bits read set (a load
         * pulls its bit low; display/intel_tv.c intel_tv_detect_type). */
        v = M.regs[reg / 4] | (7u << 28);
    } else if (reg == 0x3c0u) {
        /* The VGA miscellaneous output/status byte at BAR offset 0x3c2
         * (display/intel_crt.c intel_crt_load_detect reads ST00 there):
         * bit 4, the monitor sense comparator, with a load on the DAC. */
        v = M.regs[reg / 4] | (DM.crt_load ? (1u << 4) << 16 : 0);
    } else if (reg == D_HOTPLUG_STAT) {
        v = DM.hotplug_stat;
    } else if (reg == D_PP_STATUS) {
        /* PP_ON follows the power target; the sequencer is idle at once. */
        v = (M.regs[D_PP_CONTROL / 4] & 1u) ? (1u << 31) : 0;
    } else return false;
    v >>= (off & 3u) * 8u;
    *out = bytes == 4 ? v : bytes == 2 ? (v & 0xffffu) : (v & 0xffu);
    return true;
}
static bool dm_write(uint32_t off, uint32_t value, unsigned bytes)
{
    if (!DM.on) return false;
    uint32_t reg = off & ~3u;
    (void)bytes;
    dm_tick();
    if (reg >= D_GPIO_FIRST && reg <= D_GPIO_LAST) { dm_gpio_write(reg, value); return true; }
    if (reg == D_GMBUS1) { M.regs[reg / 4] = value; dm_gmbus1(value); return true; }
    if (reg == D_GMBUS0) { M.regs[reg / 4] = value; if (!value) DM.gmbus_status = 0; return true; }
    if (reg == D_IIR) { DM.iir &= ~value; return true; }                          /* written to clear */
    if (reg == D_HOTPLUG_STAT) { DM.hotplug_stat &= ~value; return true; }          /* status: written to clear */
    if (reg == D_HOTPLUG_EN) {
        /* A forced detection completes at once: the monitor sense is latched
         * and the bit reads back clear. */
        if (value & D_CRT_HOTPLUG_FORCE_DETECT)
            DM.hotplug_stat = (DM.hotplug_stat & ~D_CRT_HOTPLUG_MONITOR) | (DM.crt_load ? D_CRT_HOTPLUG_MONITOR : 0);
        M.regs[reg / 4] = value & ~D_CRT_HOTPLUG_FORCE_DETECT;
        return true;
    }
    if (reg == D_IER) { if (value) DM.ier_nonzero++; return false; }
    if (reg == D_PIPESTAT(0) || reg == D_PIPESTAT(1)) {
        unsigned p = reg == D_PIPESTAT(1);
        DM.pipestat[p] &= ~(value & 0xffffu);                                      /* status: written to clear */
        M.regs[reg / 4] = value & 0x7fff0000u;                                     /* enables (bit 31: the FIFO underrun
                                                                                    * status, never raised by the model) */
        return true;
    }
    return false;
}
/* The monitor on the VGA connector is plugged in or pulled: its EDID and
 * its load on the DAC come or go; with the CRT hotplug interrupt enabled
 * (the chips with has_hotplug) the status latches and the display port
 * interrupt is raised. */
static void dm_make_edid(uint8_t *e, bool digital);
static void dm_crt_plug(bool present)
{
    if (present) dm_make_edid(DM.edid[0], false);
    DM.has_edid[0] = present;
    DM.crt_load = present;
    if (M.regs[D_HOTPLUG_EN / 4] & D_CRT_HOTPLUG_INT_EN) {
        DM.hotplug_stat |= D_CRT_HOTPLUG_INT_STATUS;
        dm_raise(D_IRQ_DISPLAY_PORT);
        DM.hotplug_irqs++;
    }
}
/* MI_USER_INTERRUPT executed by the command streamer. */
static void dm_user_interrupt(void) { if (DM.on) dm_raise(D_IRQ_USER); }

/* ---- the owner's VGA ports and ROM (i915_port_io port_read/port_write/rom) --- */
static uint8_t dm_port_read(void *ctx, uint16_t port)
{
    (void)ctx;
    DM.vga_port_reads++;
    if (port == 0x3c4) return DM.vga_sr_index;
    if (port == 0x3c5) return DM.vga_sr[DM.vga_sr_index & 7u];
    if (port == 0x3cc) return DM.vga_msr;
    return 0xff;
}
static void dm_port_write(void *ctx, uint16_t port, uint8_t value)
{
    (void)ctx;
    DM.vga_port_writes++;
    if (port == 0x3c4) DM.vga_sr_index = value;
    else if (port == 0x3c5) DM.vga_sr[DM.vga_sr_index & 7u] = value;
    else if (port == 0x3c2) DM.vga_msr = value;
}
static const void *dm_rom(void *ctx, uint32_t *bytes)
{
    (void)ctx;
    DM.rom_maps++;
    *bytes = DM.rom_bytes;
    return DM.rom_bytes ? DM.rom : NULL;
}

/* ---- what a firmware leaves -------------------------------------------------- */
/* An EDID 1.3 block of an analog (or, digital: a panel) 1024x768@60 display
 * with one detailed timing (VESA DMT 0x10: 65 MHz, 1344 x 806 total). */
static void dm_make_edid(uint8_t *e, bool digital)
{
    static const uint8_t head[8] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
    static const uint8_t dtd[18] = {
        0x64, 0x19,             /* 65.00 MHz */
        0x00, 0x40, 0x41,       /* hactive 1024, hblank 320 */
        0x00, 0x26, 0x30,       /* vactive 768, vblank 38 */
        0x18, 0x88, 0x36, 0x00, /* hsync +24/136, vsync +3/6 */
        0x30, 0xe4, 0x10,       /* 304 x 228 mm */
        0x00, 0x00, 0x18,       /* separate sync, both negative */
    };
    memset(e, 0, 128);
    memcpy(e, head, 8);
    e[8] = 0x0d; e[9] = 0x2b;                       /* manufacturer "CIK" */
    e[10] = 0x15; e[11] = 0x09;                     /* product */
    e[16] = 1; e[17] = 16;                          /* week 1, 2006 */
    e[18] = 1; e[19] = 3;                           /* EDID 1.3 */
    e[20] = digital ? 0x80 : 0x0e;                  /* input */
    e[21] = 30; e[22] = 23; e[23] = 0x78; e[24] = 0x0a;
    e[35] = 0x21; e[36] = 0x08; e[37] = 0x00;       /* established: 640x480@60, 800x600@60, 1024x768@60 */
    for (unsigned i = 38; i < 54; i++) e[i] = 0x01; /* no further standard timings */
    if (!digital) { e[38] = 0x81; e[39] = 0x80; }   /* a monitor: 1280x1024@60 (5:4) as a standard timing */
    memcpy(e + 54, dtd, 18);
    e[72 + 3] = 0xfc;                               /* monitor name */
    memcpy(e + 72 + 5, "CiukiModel\n  ", 13);
    e[90 + 3] = 0xfd;                               /* range limits: 50-75 Hz, 30-70 kHz, 110 MHz */
    e[90 + 5] = 50; e[90 + 6] = 75; e[90 + 7] = 30; e[90 + 8] = 70; e[90 + 9] = 11; e[90 + 10] = 0;
    e[90 + 11] = 0x0a; memset(e + 90 + 12, 0x20, 6);
    e[108 + 3] = 0x10;                              /* dummy descriptor */
    uint8_t sum = 0;
    for (unsigned i = 0; i < 127; i++) sum = (uint8_t)(sum + e[i]);
    e[127] = (uint8_t)(0u - sum);
}
/* A video BIOS image whose VBT has a BDB header and a general-features
 * block (display/intel_vbt_defs.h: vbt_header 48 bytes, bdb_header 22,
 * BDB_GENERAL_FEATURES 1, struct bdb_general_features 7 bytes whose fifth
 * holds int_crt_support in bit 0 and int_tv_support in bit 1). */
static void dm_make_rom(bool tv, bool crt)
{
    uint8_t *r = DM.rom;
    memset(r, 0, sizeof(DM.rom));
    r[0] = 0x55; r[1] = 0xaa;
    uint8_t *vbt = r + 0x40, *bdb = vbt + 48, *blk = bdb + 22;
    const uint16_t feat = 7, blocks = 3 + feat, bdb_size = 22 + blocks, vbt_size = 48 + bdb_size;
    memcpy(vbt, "$VBT CIUKI-MODEL    ", 20);
    vbt[20] = 100; vbt[22] = 48;                                   /* version, header_size */
    vbt[24] = (uint8_t)vbt_size; vbt[25] = (uint8_t)(vbt_size >> 8);
    vbt[28] = 48;                                                  /* bdb_offset */
    memcpy(bdb, "BIOS_DATA_BLOCK ", 16);
    bdb[16] = 155; bdb[18] = 22;                                   /* BDB version, header_size */
    bdb[20] = (uint8_t)bdb_size; bdb[21] = (uint8_t)(bdb_size >> 8);
    blk[0] = 1; blk[1] = (uint8_t)feat; blk[2] = 0;                /* BDB_GENERAL_FEATURES */
    blk[3 + 4] = (uint8_t)((crt ? 0x01 : 0) | (tv ? 0x02 : 0));    /* int_crt_support, int_tv_support */
    DM.rom_bytes = 0x400;
}
static void dm_set_timings(unsigned p)
{
    M.regs[D_HTOTAL(p) / 4] = (1024u - 1) | ((1344u - 1) << 16);
    M.regs[D_HBLANK(p) / 4] = (1024u - 1) | ((1344u - 1) << 16);
    M.regs[D_HSYNC(p) / 4] = (1048u - 1) | ((1184u - 1) << 16);
    M.regs[D_VTOTAL(p) / 4] = (768u - 1) | ((806u - 1) << 16);
    M.regs[D_VBLANK(p) / 4] = (768u - 1) | ((806u - 1) << 16);
    M.regs[D_VSYNC(p) / 4] = (771u - 1) | ((777u - 1) << 16);
    M.regs[D_PIPESRC(p) / 4] = ((1024u - 1) << 16) | (768u - 1);
}
/* The firmware's mode: 1024x768, 32 bpp linear at GGTT 0 (stolen 1:1), on
 * the CRT through pipe A, or (lvds) on the panel through pipe B with plane
 * A selecting pipe B, as the mobile firmwares do. PLL dividers inside the
 * chip's limits (display/intel_dpll.c i8xx/i9xx limits):
 *   gen2 DAC  48 MHz * 130 / 6 / 16 = 65.000 MHz (n 4, m1 22, m2 8, p1 4, p2 4)
 *   gen2 LVDS 48 MHz * 133 / 7 / 14 = 65.143 MHz (n 5, m1 23, m2 6, p1 1, p2 14)
 *   gen3 DAC  96 MHz * 81 / 4 / 30  = 64.800 MHz (n 2, m1 13, m2 4, p1 3, p2 10)
 *   gen3 LVDS 96 MHz * 76 / 4 / 28  = 65.143 MHz (n 2, m1 12, m2 4, p1 2, p2 14) */
static void dm_firmware(bool lvds, uint32_t pitch)
{
    unsigned p = lvds ? 1 : 0;
    DM.on = true;
    dm_set_timings(p);
    if (!M.gen3) {
        M.regs[D_FP0(p) / 4] = M.regs[D_FP1(p) / 4] = lvds ? (5u << 16) | (23u << 8) | 6u : (4u << 16) | (22u << 8) | 8u;
        M.regs[D_DPLL(p) / 4] = D_DPLL_VCO | (1u << 28) | (lvds ? (1u << 16) : (2u << 16) | (1u << 23));
    } else {
        M.regs[D_FP0(p) / 4] = M.regs[D_FP1(p) / 4] = lvds ? (2u << 16) | (12u << 8) | 4u : (2u << 16) | (13u << 8) | 4u;
        M.regs[D_DPLL(p) / 4] = D_DPLL_VCO | (1u << 28) | (lvds ? (2u << 26) | (2u << 16) : (1u << 26) | (4u << 16));
    }
    M.regs[D_PIPECONF(p) / 4] = D_PIPE_ENABLE;
    M.regs[D_DSPCNTR(0) / 4] = (1u << 31) | (6u << 26) | ((uint32_t)p << 24);      /* enabled, BGRX8888, pipe select */
    M.regs[D_DSPADDR(0) / 4] = 0;
    M.regs[D_DSPSTRIDE(0) / 4] = pitch;
    M.regs[D_DSPSIZE(0) / 4] = ((768u - 1) << 16) | (1024u - 1);
    M.regs[D_VGACNTRL / 4] = 1u << 31;                                              /* VGA plane disabled */
    if (lvds) {
        M.regs[D_LVDS / 4] = (1u << 31) | (1u << 30) | (3u << 8);                   /* port on, pipe B, A0-A2 + CLKA up */
        M.regs[D_PP_CONTROL / 4] = (0xabcdu << 16) | 1u;                            /* unlocked, power target on */
        M.regs[D_BLC_PWM_CTL / 4] = (0x1000u << 17) | 0x0800u;                      /* modulation frequency, duty */
        M.regs[D_ADPA / 4] = 0;
    } else {
        M.regs[D_ADPA / 4] = (1u << 31);                                            /* DAC on, pipe A, DPMS on */
    }
    M.regs[D_TV_CTL / 4] = 0;
    DM.vga_sr[1] = 0x01;
    DM.vga_msr = 0x67;
    dm_tick();
}
static void dm_reset(void) { memset(&DM, 0, sizeof(DM)); }
#endif

/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 2: an independent register model of the VIA Chrome9 HD
 * in the VX900 system processor (PCI 1106:7122), for the host qualification
 * of the whole rxrbln/via-chrome9 f27a5925 DRM module on the shared Linux
 * DRM layer (tests/host/chrome9_port_test.c, test_chrome9_port.py).
 *
 * It is written from the upstream research notes and the vendor manual rows
 * they quote, not from the driver's own code paths (docs/research of the
 * pinned commit, kept in third_party/via-chrome9-f27a5925/docs/research):
 *
 *  - chrome9-hd-hardware.md: identity (1106:7122, D0F3 1106:3410 A0
 *    framebuffer size), BAR0/BAR1 16 MiB register apertures, BAR2 frame
 *    buffer, the GART at the end of VRAM addressed by SR6A/SR6B/SR6C bit 0,
 *    PTE format (bits 29:0 page frame, bit 25 snooped), 0x80000000 invalid;
 *    engine writes through BAR1 only (a BAR0 CR write hard-stalled the
 *    target).
 *  - cr-pause-stop-lifecycle.md "Exact 0444 decoding" and "Documented PID
 *    behavior": 0444 bit 31 is PID00 PAUSE only (60000000 while active,
 *    80000000/c0000000 at PAUSE); PID00 resumes after the old PAUSE when the
 *    pause address changes, PID10 STOP finishes fetching and restarts only
 *    on A68 bit 0; A60/A62/A64/A66 ignore address bits 3:0; at least two
 *    quadwords between old and new pause; A60-A63 and A66-A68 never change
 *    while the reader is active or at PID00 PAUSE; 0400 bit 4 may stay set
 *    at an owned PAUSE (live snapshot 0444=60000000 0400=00000010), and the
 *    full 00101ff3 mask is idle only after PID10.
 *  - monotonic-command-ring.md / fe33-persistent-ring-production.md: the
 *    reader fetches up to 0x220 bytes beyond its cursor; bytes it fetched
 *    must not change before it executes them (modelled exactly: the
 *    read-ahead window is captured at PAUSE and compared on resume);
 *    FE33 0004 writes the 32-bit ID to the 16-byte aligned system address
 *    of its record, bit pattern 0x22 also raises the CR interrupt.
 *  - chrome9-fence-irq-re.md: 0x200 bit 31 global gate, enables f7ff0800,
 *    write-1-to-clear status 0800f3fd; 0x204 bit 5 CR interrupt (RW1C);
 *    0x1280 bits 13/11/9 internal DP status raise the line without an
 *    enable bit and are acknowledged by writing them back.
 *  - chrome9-gart-flush-timeout.md: SR6F bit 7 is set by software and reset
 *    by the GTI; a request may be dropped (re-request) or complete only
 *    when the engine generates traffic.
 *  - Command headers (the H5S2VP1 "invi" headers the notes quote): every
 *    header starts a 16-byte unit; H0 fe000000 count pairs; H2
 *    fe02xxxx (transspace) uncounted, ending at the next 16-byte aligned
 *    FE-prefixed dword; H3 fe03043c counted; FE43 four-dword SF fetch;
 *    cc000000 padding and the ccccccc0/ddd00000 dummy pair.
 *
 * fx-chromeh6 part 3 adds the display side for the fixed_iga1 KMS path
 * (section "Display" below, with its sources): IGA1 timing, PLL and raster,
 * the LUT, the DVP1 output and its SR31 DDC bus, the hardware icon and the
 * integrated HDMI transmitter with its DDC master, from the further notes
 * chrome9-kms-bringup.md, display-flip-vblank.md, iga1-sf-register-sequence.md,
 * direct-sf-scanout-review.md ("Measured static-SF result": 0214[28:0] =
 * the SF byte address >> 1, CR48 0x40), vx900-dvp1-dvi-kms.md,
 * chrome9-hdmi-cursor.md and chrome9-local-fb-placement.md ("CPU access to
 * SL through BAR2": SL is reached through BAR2 without CPU cache lines, so
 * the cursor image in VRAM needs no flush, while SF pages behind plain PTEs
 * go through the cache model above). A scenario without display state
 * (c9m_display_boot not called) keeps the timing generator in reset and the
 * display registers inert, as before.
 *
 * Everything the model sees is checked: a protocol violation (a write the
 * notes forbid, an undecodable command, a GPU access to an unmapped page)
 * records the first `fault` text and counts; the scenarios require none. */
#ifndef CHROME9_VX900_MODEL_H
#define CHROME9_VX900_MODEL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C9M_REG_BYTES 0x01000000u
#define C9M_GART_BYTES 0x10000u
#define C9M_GART_ENTRIES (C9M_GART_BYTES / 4u)
#define C9M_READ_AHEAD 0x220u
#define C9M_DMA 8192u

/* MMIO registers (chrome9-hd-hardware.md "Engine registers"). */
#define C9M_2D_DST_POS 0x0010u
#define C9M_IRQ_GATE 0x0200u
#define C9M_IRQ_STATUS 0x0204u
#define C9M_ENGINE_STATUS 0x0400u
#define C9M_ENGINE_ERROR 0x040cu
#define C9M_CR_TRANSSET 0x041cu
#define C9M_CR_TRANSPACE 0x0420u
#define C9M_FE_TRANSSET 0x043cu
#define C9M_FE_TRANSPACE 0x0440u
#define C9M_CR_STATUS 0x0444u
#define C9M_CURRENT_FENCE 0x0494u
#define C9M_DP_STATUS 0x1280u
#define C9M_SEQ_INDEX 0x83c4u
#define C9M_SEQ_DATA 0x83c5u

enum c9m_reader { C9M_IDLE, C9M_RUN, C9M_PAUSED, C9M_STOPPED };
enum c9m_flush { C9M_FLUSH_NORMAL, C9M_FLUSH_DROP_FIRST, C9M_FLUSH_TRAFFIC, C9M_FLUSH_STUCK };
enum c9m_decode { C9M_D_CMD, C9M_D_H0, C9M_D_H2, C9M_D_H3 };

struct c9m_dma { uint64_t bus; void *virt; size_t bytes; bool live; };

/* fx-chromeh6 part 3: the display side (see "Display" below). */
enum c9m_i2c_state { C9M_I2C_IDLE, C9M_I2C_RX, C9M_I2C_RX_ACK, C9M_I2C_TX, C9M_I2C_TX_ACK };
struct c9m_i2c {                  /* the SR31 bit-banged DDC bus and its EDID EEPROM at 0x50 */
    int scl, sda, slave_sda;      /* master outputs (1 released), the slave's SDA output */
    enum c9m_i2c_state state;
    unsigned bits;
    uint8_t byte, tx, offset;
    bool address_phase, read, nacked;
    unsigned starts, stops, acks, naks, bytes_out;
};
struct c9m_ddc_master {           /* the HDMI hardware DDC master (0xC000, 0xC0B4-0xC0C4) */
    enum { C9M_DDC_IDLE, C9M_DDC_ADDRESS, C9M_DDC_WRITE, C9M_DDC_READ } phase;
    bool addressed, offset_set, rx_pending, rx_ready;
    uint32_t last, busy;
    uint64_t busy_until;
    uint8_t rx, offset;
    unsigned starts, stops, bytes_in, bytes_out, stalled_commands;
};
struct c9m_display {
    bool present;                 /* c9m_display_boot ran: the firmware's display state */
    uint8_t cr_boot[256], misc_boot;
    uint8_t attr[0x20], attr_boot[0x20], attr_index;
    bool attr_ff, attr_pas, attr_pas_boot;
    uint8_t gfx_index, gfx[16], gfx_boot[16];
    uint8_t dac_mask, dac_mask_boot, dac_widx, dac_ridx, dac_wc, dac_rc;
    uint8_t lut[2][256][3], lut_boot[2][256][3];
    bool running;                 /* CR17 bit 7: the timing generator out of reset */
    uint64_t timing_start_ns;
    uint8_t pll[3];               /* SR44-SR46 as latched at the release of SR40 bit 1 */
    uint32_t base214_hi, base_pending_value;
    bool base_pending;
    uint64_t base_write_ns;
    uint32_t cursor[8], cursor_boot[8];
    uint32_t hdmi[0x800 / 4], hdmi_boot[0x800 / 4];
    struct c9m_ddc_master ddc;
    struct c9m_i2c i2c;
    uint8_t dvi_edid[256], hdmi_edid[256];
    bool dvi_sink, hdmi_sink;
    /* records */
    unsigned cr_protected_writes, pll_latches, pll_unreset_writes, timing_resets, timing_starts;
    unsigned cursor_base_while_on, cursor_sf_fetches, hdmi_range_while_running, hdmi_calibrations;
    unsigned hdmi_pll_restarts, sr2b_clears, base_latches;
    unsigned long lut_writes[2];
};

struct c9_model {
    uint64_t clock_ns;
    /* identity: configuration space of the GPU (00:01.0) and of the
     * north-bridge functions D0F0, D0F2, D0F3 */
    uint8_t cfg[4][256];
    unsigned gpu_devfn;
    uint32_t vram_bytes;
    uint8_t *vram;
    /* VGA */
    uint8_t seq_index, sr[256], misc, crtc_index, cr[256];
    uint8_t sr_boot[256];
    /* registers */
    uint32_t r2d[0x80 / 4];
    uint32_t gate, irq_status, dp_status, current_fence, fe_transset, cr_select;
    uint32_t t10[256], t11[256];
    unsigned fe_writes, cr_misc_writes;
    /* the command reader */
    enum c9m_reader reader;
    uint32_t pos, start, end, target, pid;
    uint32_t prev_pause;
    enum c9m_decode decode;
    uint32_t remaining, h2_space, h2_set, h2_type;
    uint32_t ahead_base, ahead_len, ahead[C9M_READ_AHEAD / 4 + 4];
    /* GART */
    uint32_t tlb[C9M_GART_ENTRIES];
    bool flush_pending, flush_dropped;
    enum c9m_flush flush_mode;
    unsigned flush_traffic;
    /* interrupts */
    unsigned foreign_line;
    unsigned blits, flushes_by_traffic;
    /* the memory behind non-snooped GART pages (c9m_dram) */
    struct c9m_shadow **shadow;
    uint64_t shadow_base;
    uint32_t shadow_pages;
    unsigned shadow_live, shadow_first_touch, shadow_writebacks, shadow_invalidates, shadow_stale_reads;
    /* speed: command units per microsecond and per wait step */
    unsigned rate, step_units;
    /* faults to inject */
    bool hang;                    /* the reader stops executing (stays active) */
    unsigned hang_at_fe33;        /* hang before the n-th FE33 record (1-based) */
    unsigned hang_at_trigger;     /* hang at the n-th A68 trigger (1: the prime) */
    bool ignore_irq_flag;
    /* records */
    unsigned triggers, pauses, stops, resumes, end_returns, executed_units;
    unsigned h0, h2, h3, fe43, fe33, fe33_irq, pads, dummies, cookies, h0_other;
    uint32_t last_fe33_id, last_fe33_address, last_cookie;
    unsigned flushes, flush_requests, sr6c_unprotected_flush;
    unsigned violations, bar0_engine_writes, irq_raised;
    unsigned mmio_reads, mmio_writes, writes_after_revoke;
    bool revoked;
    char fault[200];
    struct c9m_dma dma[C9M_DMA];
    unsigned ndma;
    struct c9m_display disp;      /* fx-chromeh6 part 3: the display side */
    /* fx-chromeh6 part 6: called when the reader reaches its target (every
     * command before it has executed, before the platform sees the pause
     * or stop): the e2e harness's reference evaluator does the 3D work of
     * the draws submitted up to there, which the model does not rasterize. */
    void (*reached_target)(struct c9_model *m);
};

static void c9m_violation(struct c9_model *m, const char *what, uint32_t a, uint32_t b)
{
    m->violations++;
    if (!m->fault[0]) snprintf(m->fault, sizeof(m->fault), "%s (%08x %08x) at reader %08x", what, a, b, m->pos);
}

/* ---- guest memory: the DMA registry of the platform's page service ------- */
static void *c9m_bus_ptr(struct c9_model *m, uint64_t bus, size_t bytes)
{
    for (unsigned i = 0; i < m->ndma; i++) {
        struct c9m_dma *d = &m->dma[i];
        if (d->live && bus >= d->bus && bus + bytes <= d->bus + d->bytes)
            return (char *)d->virt + (bus - d->bus);
    }
    return NULL;
}

/* ---- non-snooped GART pages: memory behind a write-back CPU cache --------- *
 * chrome9-hd-hardware.md "GART": PTE bit 25 selects a snooped access; a
 * plain PTE reads and writes memory without probing the CPU caches, so the
 * CPU must CLFLUSH what it wrote before the GPU reads it and what the GPU
 * wrote before it reads it (x86 CLFLUSH: a dirty line is written back, the
 * line is invalidated either way; Intel SDM vol. 2A "CLFLUSH").
 *
 * The harness memory is the CPU's view. For each page the GPU reaches
 * through a plain PTE the model keeps `dram` (what memory holds) and
 * `synced` (the line contents at the last flush): a line whose CPU view
 * differs from `synced` is dirty in the cache, otherwise the CPU still holds
 * the clean copy it had at the flush. Lines stay cached until flushed (a
 * deterministic worst case of a real cache, which may also evict). A page's
 * memory starts as its CPU view at its first CLFLUSH or first plain GPU
 * access (counted: shadow_first_touch), and is dropped when the platform
 * frees the page. */
struct c9m_shadow { uint8_t dram[4096], synced[4096]; };
#define C9M_LINE 64u

static void c9m_shadow_window(struct c9_model *m, uint64_t bus, uint32_t pages)
{
    m->shadow = calloc(pages, sizeof(*m->shadow));
    if (!m->shadow) { fprintf(stderr, "model: no memory for the shadow window\n"); exit(1); }
    m->shadow_base = bus;
    m->shadow_pages = pages;
}

static struct c9m_shadow *c9m_shadow_get(struct c9_model *m, uint64_t bus, bool gpu)
{
    uint64_t page = (bus - m->shadow_base) >> 12;
    if (!m->shadow || bus < m->shadow_base || page >= m->shadow_pages) {
        if (gpu) c9m_violation(m, "plain GART access outside the modelled memory", (uint32_t)bus, 0);
        return NULL;
    }
    struct c9m_shadow *s = m->shadow[page];
    if (s) return s;
    const uint8_t *cpu = c9m_bus_ptr(m, bus & ~0xfffull, 4096);
    if (!cpu) {
        if (gpu) c9m_violation(m, "plain GART access to memory the platform did not give out", (uint32_t)bus, 0);
        return NULL;
    }
    s = malloc(sizeof(*s));
    if (!s) { fprintf(stderr, "model: no memory for a shadow page\n"); exit(1); }
    memcpy(s->dram, cpu, 4096);
    memcpy(s->synced, cpu, 4096);
    m->shadow[page] = s;
    m->shadow_live++;
    if (gpu) m->shadow_first_touch++;
    return s;
}

/* The bytes a plain GPU access reaches. */
static void *c9m_dram(struct c9_model *m, uint64_t bus)
{
    struct c9m_shadow *s = c9m_shadow_get(m, bus, true);
    if (!s) return NULL;
    const uint8_t *cpu = c9m_bus_ptr(m, bus & ~(uint64_t)(C9M_LINE - 1), C9M_LINE);
    unsigned line = (unsigned)(bus & 0xfffu) & ~(C9M_LINE - 1);
    if (cpu && memcmp(cpu, s->dram + line, C9M_LINE)) m->shadow_stale_reads++;
    return s->dram + (bus & 0xfffu);
}

/* CLFLUSH of the line holding `bus`. */
static void c9m_clflush_line(struct c9_model *m, uint64_t bus)
{
    struct c9m_shadow *s = c9m_shadow_get(m, bus, false);
    if (!s) return;
    uint8_t *cpu = c9m_bus_ptr(m, bus & ~(uint64_t)(C9M_LINE - 1), C9M_LINE);
    if (!cpu) return;
    unsigned line = (unsigned)(bus & 0xfffu) & ~(C9M_LINE - 1);
    if (memcmp(cpu, s->synced + line, C9M_LINE)) {
        memcpy(s->dram + line, cpu, C9M_LINE);          /* dirty: written back */
        m->shadow_writebacks++;
    } else if (memcmp(cpu, s->dram + line, C9M_LINE)) {
        memcpy(cpu, s->dram + line, C9M_LINE);          /* clean: the next read misses */
        m->shadow_invalidates++;
    }
    memcpy(s->synced + line, cpu, C9M_LINE);
}

static void c9m_shadow_drop(struct c9_model *m, uint64_t bus, uint32_t pages)
{
    for (uint32_t i = 0; i < pages; i++) {
        uint64_t b = bus + (uint64_t)i * 4096u;
        if (!m->shadow || b < m->shadow_base) return;
        uint64_t page = (b - m->shadow_base) >> 12;
        if (page >= m->shadow_pages || !m->shadow[page]) continue;
        free(m->shadow[page]);
        m->shadow[page] = NULL;
        m->shadow_live--;
    }
}

static uint32_t c9m_gart_base(const struct c9_model *m)
{
    /* chrome9-hd-hardware.md "GART": SR6A = base >> 12, SR6B = base >> 20,
     * SR6C bit 0 = base >> 28 (VRAM offset of the 64 KiB table). */
    return (uint32_t)m->sr[0x6a] << 12 | (uint32_t)m->sr[0x6b] << 20 | (uint32_t)(m->sr[0x6c] & 1) << 28;
}

/* The GTI's translation: the table as of the last completed SR6F flush. */
static void c9m_flush_complete(struct c9_model *m)
{
    uint32_t base = c9m_gart_base(m);
    m->flush_pending = false;
    m->sr[0x6f] &= 0x7f;
    m->flushes++;
    if ((uint64_t)base + C9M_GART_BYTES > m->vram_bytes) {
        c9m_violation(m, "GART base outside VRAM", base, m->vram_bytes);
        return;
    }
    /* Every entry the flush makes visible maps memory the platform gave
     * out (bits 24:0 the page frame, bit 25 the snoop attribute) or is the
     * invalid pattern. */
    for (unsigned i = 0; i < C9M_GART_ENTRIES; i++) {
        uint32_t pte;
        memcpy(&pte, m->vram + base + 4u * i, 4);
        if (pte == m->tlb[i]) continue;
        if (!(pte & 0x80000000u) && !c9m_bus_ptr(m, (uint64_t)(pte & 0x01ffffffu) << 12, 4096))
            c9m_violation(m, "GART entry maps memory the platform did not give out", i, pte);
        m->tlb[i] = pte;
    }
}

/* One dword of the reader's address space: SF (system frame buffer,
 * translated by the GART) when the ring's A60 location bit 0 is set,
 * otherwise SL (local VRAM). */
static bool c9m_sf_ptr(struct c9_model *m, uint32_t address, size_t bytes, void **out)
{
    uint32_t pte = m->tlb[(address >> 12) % C9M_GART_ENTRIES];
    if ((address >> 12) >= C9M_GART_ENTRIES || (pte & 0x80000000u)) {
        c9m_violation(m, "SF access through an invalid GART entry", address, pte);
        return false;
    }
    uint64_t bus = (uint64_t)(pte & 0x01ffffffu) << 12 | (address & 0xfffu);
    void *p = c9m_bus_ptr(m, bus, bytes);
    if (!p) {
        c9m_violation(m, "SF access to memory the platform did not give out", address, (uint32_t)bus);
        return false;
    }
    if (!(pte & (1u << 25)) && !(p = c9m_dram(m, bus))) return false;
    *out = p;
    return true;
}

static bool c9m_fetch(struct c9_model *m, uint32_t address, uint32_t *word)
{
    void *p;
    if (!(m->t10[0x60] & 1)) {
        if (address + 4 > m->vram_bytes) { c9m_violation(m, "SL fetch beyond VRAM", address, 0); return false; }
        memcpy(word, m->vram + address, 4);
        return true;
    }
    if (!c9m_sf_ptr(m, address, 4, &p)) return false;
    memcpy(word, p, 4);
    return true;
}

/* A dword the reader fetched ahead before an owned PAUSE: what it executes
 * after the resume is the fetched value; a CPU write in between is a
 * read-ahead violation (the driver must keep [PAUSE, PAUSE + 0x220)). */
static bool c9m_word(struct c9_model *m, uint32_t address, uint32_t *word)
{
    if (!c9m_fetch(m, address, word)) return false;
    if (m->ahead_len && address >= m->ahead_base && address - m->ahead_base < m->ahead_len) {
        uint32_t fetched = m->ahead[(address - m->ahead_base) / 4];
        if (fetched != *word) c9m_violation(m, "ring bytes changed inside the reader's read-ahead", address, *word);
        *word = fetched;
    }
    return true;
}

static void c9m_capture_ahead(struct c9_model *m)
{
    m->ahead_base = m->pos;
    m->ahead_len = 0;
    for (uint32_t a = m->pos; a < m->pos + C9M_READ_AHEAD && a < m->end; a += 4) {
        uint32_t w;
        if (!c9m_fetch(m, a, &w)) break;
        m->ahead[(a - m->pos) / 4] = w;
        m->ahead_len += 4;
    }
}

static bool c9m_line(const struct c9_model *m)
{
    if (m->foreign_line) return true;
    if (!(m->gate & 0x80000000u)) return false;
    return (m->irq_status & 0x20u) || (m->dp_status & 0x2a00u);
}

/* ---- the command decoder ---------------------------------------------------- */
/* One pixel (32 bpp) of a 2D surface. Location codes follow
 * chrome9-hd-hardware.md "GART": 00b SL (an SL-relative VRAM offset), 01b
 * SF (through the GART). The pitch register carries the destination's code
 * in bits 31:30 and the source's in bits 13:12, the place texture level
 * entries carry theirs (bits 31:30); pitches are in 8-byte units
 * (openchrome via_exa_h6.c viaExaCopy_H6: dst << 16 | src). */
static uint32_t *c9m_pixel(struct c9_model *m, unsigned location, uint32_t base, uint32_t pitch,
                           uint32_t x, uint32_t y)
{
    uint32_t address = base + y * pitch + x * 4u;
    void *p;
    if (location == 0) {
        if ((uint64_t)address + 4 > m->vram_bytes) { c9m_violation(m, "2D SL access beyond VRAM", address, 0); return NULL; }
        return (uint32_t *)(m->vram + address);
    }
    if (location != 1) { c9m_violation(m, "2D surface location code not SL or SF", address, location); return NULL; }
    return c9m_sf_ptr(m, address, 4, &p) ? p : NULL;
}

/* The H6 2D engine (openchrome via_regs.h *_M1, chrome9-hd-hardware.md
 * "Command Regulator": mode 04, pitch 08, dimension 0c, destination
 * position 10, destination base 14, source position 18, source base 1c,
 * pattern foreground 58, command 00). BitBLT (command bit 0) with ROP
 * SRCCOPY (cc) or, with the fixed-colour pattern bit 13, PATCOPY (f0);
 * register 48 bits 31:28 inhibit the writes of pixel bytes 3..0. */
static void c9m_2d_command(struct c9_model *m, uint32_t cmd)
{
    uint32_t mode = m->r2d[0x04 / 4], pitch = m->r2d[0x08 / 4], dim = m->r2d[0x0c / 4];
    uint32_t dpos = m->r2d[0x10 / 4], spos = m->r2d[0x18 / 4];
    uint32_t dbase = m->r2d[0x14 / 4] << 3, sbase = m->r2d[0x1c / 4] << 3;
    uint32_t dpitch = (pitch >> 16 & 0xfffu) << 3, spitch = (pitch & 0xfffu) << 3;
    unsigned dloc = pitch >> 30, sloc = pitch >> 12 & 3u;
    uint32_t inhibit = m->r2d[0x48 / 4] >> 28, fg = m->r2d[0x58 / 4];
    uint32_t rop = cmd >> 24;
    bool fill = rop == 0xf0u && cmd == 0xf0002001u, copy = rop == 0xccu && cmd == 0xcc000001u;
    m->blits++;
    if (mode != 0x300u) { c9m_violation(m, "2D mode other than 32 bpp", 0x04, mode); return; }
    if (!fill && !copy) { c9m_violation(m, "2D command the model does not implement", 0x00, cmd); return; }
    uint32_t w = (dim & 0xffffu) + 1, h = (dim >> 16) + 1;
    uint32_t dx = dpos & 0xffffu, dy = dpos >> 16, sx = spos & 0xffffu, sy = spos >> 16;
    if ((uint64_t)w * h > (1u << 22)) { c9m_violation(m, "2D rectangle larger than the model runs", dim, cmd); return; }
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            uint32_t value = fg;
            if (copy) {
                uint32_t *src = c9m_pixel(m, sloc, sbase, spitch, sx + x, sy + y);
                if (!src) return;
                value = *src;
            }
            uint32_t *dst = c9m_pixel(m, dloc, dbase, dpitch, dx + x, dy + y);
            if (!dst) return;
            uint8_t *d = (uint8_t *)dst, *v = (uint8_t *)&value;
            for (unsigned b = 0; b < 4; b++)
                if (!(inhibit >> b & 1u)) d[b] = v[b];
        }
}

static void c9m_reg_write(struct c9_model *m, uint32_t reg, uint32_t value)
{
    if (reg < 0x80) {
        m->r2d[reg / 4] = value;
        if (reg == C9M_2D_DST_POS) { m->cookies++; m->last_cookie = value; }
        else if (reg == 0x00) c9m_2d_command(m, value);
        else m->h0_other++;
        return;
    }
    c9m_violation(m, "H0 write outside the 2D register file", reg, value);
}

static void c9m_fe33(struct c9_model *m, const uint32_t rec[4])
{
    uint32_t id = (rec[2] & 0x00ffffffu) << 8 | rec[1] >> 24;
    uint32_t address = rec[3] << 12 | (rec[2] >> 24) << 4;
    m->fe33++;
    if (m->hang_at_fe33 && m->fe33 >= m->hang_at_fe33) { m->hang = true; return; }
    void *slot = c9m_bus_ptr(m, address, 4);
    if (!slot) { c9m_violation(m, "FE33 write to memory the platform did not give out", address, id); return; }
    memcpy(slot, &id, 4);
    m->last_fe33_id = id;
    m->last_fe33_address = address;
    m->current_fence = id;
    if ((rec[0] & 0x22u) == 0x22u && !m->ignore_irq_flag) {
        m->fe33_irq++;
        m->irq_status |= 0x20u;
    }
}

/* Execute one command unit at the cursor; false: the reader cannot go on. */
static bool c9m_execute(struct c9_model *m)
{
    uint32_t w;
    if (!c9m_word(m, m->pos, &w)) return false;
    switch (m->decode) {
    case C9M_D_H0: {
        uint32_t v;
        if (!c9m_word(m, m->pos + 4, &v)) return false;
        c9m_reg_write(m, w, v);
        m->pos += 8;
        if (!--m->remaining) m->decode = C9M_D_CMD;
        return true;
    }
    case C9M_D_H3:
        m->pos += 4;
        if (!--m->remaining) m->decode = C9M_D_CMD;
        return true;
    case C9M_D_H2:
        if (!(m->pos & 15) && (w >> 24) == 0xfe) { m->decode = C9M_D_CMD; return true; }
        if (m->h2_space == C9M_CR_TRANSPACE && m->h2_set == C9M_CR_TRANSSET && (m->h2_type >> 16 & 0xff) == 0x10)
            c9m_violation(m, "ring stream writes its own T10 ring registers", m->h2_type, w);
        m->pos += 4;
        return true;
    case C9M_D_CMD:
        break;
    }
    if (w == 0xcc000000u) { m->pads++; m->pos += 4; return true; }
    if (w == 0xccccccc0u && !(m->pos & 7)) {
        uint32_t v;
        if (!c9m_word(m, m->pos + 4, &v)) return false;
        if (v != 0xddd00000u) { c9m_violation(m, "broken dummy pair", w, v); return false; }
        m->dummies++;
        m->pos += 8;
        return true;
    }
    if ((m->pos & 15) || (w >> 24) != 0xfe) { c9m_violation(m, "undecodable command word", w, m->pos); return false; }
    uint32_t h[4];
    h[0] = w;
    for (unsigned i = 1; i < 4; i++)
        if (!c9m_word(m, m->pos + 4 * i, &h[i])) return false;
    m->executed_units++;
    switch (w >> 16 & 0xff) {
    case 0x00:
        if (w != 0xfe000000u || h[2] || h[3] != 0xcc000000u || !h[1]) { c9m_violation(m, "bad H0 header", w, h[1]); return false; }
        m->h0++;
        m->pos += 16;
        m->decode = C9M_D_H0;
        m->remaining = h[1];
        return true;
    case 0x02:
        if (h[3] != 0xcc000000u) { c9m_violation(m, "bad H2 header", w, h[3]); return false; }
        m->h2++;
        m->h2_space = w & 0xffff;
        m->h2_set = h[1];
        m->h2_type = h[2];
        m->pos += 16;
        m->decode = C9M_D_H2;
        return true;
    case 0x03:
        if (w != 0xfe03043cu || h[3] != 0xcc000000u) { c9m_violation(m, "bad H3 header", w, h[3]); return false; }
        m->h3++;
        m->pos += 16;
        if (h[1]) { m->decode = C9M_D_H3; m->remaining = h[1]; }
        return true;
    case 0x33:
        if ((w & ~0x22u) != 0xfe330004u) { c9m_violation(m, "bad FE33 record", w, h[1]); return false; }
        m->pos += 16;
        c9m_fe33(m, h);
        return !m->hang;
    case 0x43: {
        void *p;
        m->fe43++;
        for (uint32_t a = h[2] & ~0xfffu; a < h[2] + h[1]; a += 4096)
            if (!c9m_sf_ptr(m, a, 1, &p)) return false;
        m->pos += 16;
        return true;
    }
    default:
        c9m_violation(m, "unknown command header", w, h[1]);
        return false;
    }
}

/* Run the reader for `units` command units (time-sliced by the platform). */
static void c9m_run(struct c9_model *m, unsigned units)
{
    while (units-- && m->reader == C9M_RUN && !m->hang) {
        if (m->pos == m->target + 16) {
            if (m->reached_target) m->reached_target(m);
            if (m->pid == 0) {
                m->reader = C9M_PAUSED;
                m->pauses++;
                c9m_capture_ahead(m);
            } else {
                m->reader = C9M_STOPPED;
                m->stops++;
                m->ahead_len = 0;
            }
            return;
        }
        if (m->pos >= m->end) {               /* END: back to A60/A61 */
            m->end_returns++;
            m->pos = m->start;
            m->ahead_len = 0;
        }
        if (!c9m_execute(m)) { m->hang = true; return; }
        if (m->flush_pending && m->flush_mode == C9M_FLUSH_TRAFFIC && ++m->flush_traffic >= 1) {
            m->flushes_by_traffic++;
            c9m_flush_complete(m);
        }
    }
}

/* ---- T10 ring registers ------------------------------------------------------ */
static uint32_t c9m_addr(uint32_t lo, uint32_t hi) { return (hi & 0xff) << 24 | (lo & 0x00fffff0u); }

static void c9m_t10(struct c9_model *m, uint32_t value)
{
    unsigned index = value >> 24;
    bool live = m->reader == C9M_RUN || m->reader == C9M_PAUSED;
    if ((index >= 0x60 && index <= 0x63) || index == 0x66 || index == 0x67 || index == 0x68) {
        if (live) c9m_violation(m, "A60-A63/A66-A68 written while the reader is active or at PID00 PAUSE", value,
                                m->reader);
    }
    m->t10[index] = value & 0x00ffffffu;
    if (index == 0x65) {
        uint32_t pause = c9m_addr(m->t10[0x64], m->t10[0x65]);
        uint32_t pid = value >> 8 & 3;
        if (m->reader == C9M_PAUSED || m->reader == C9M_RUN) {
            if (pause <= m->prev_pause || pause - m->prev_pause < 0x20)
                c9m_violation(m, "new pause not two quadwords beyond the old one", pause, m->prev_pause);
            if (pause >= m->end) c9m_violation(m, "pause at or beyond A62/A63 end", pause, m->end);
            if (pid == 1) c9m_violation(m, "PID01 JUMP used", pause, 0);
            m->target = pause;
            m->pid = pid;
            m->prev_pause = pause;
            if (m->reader == C9M_PAUSED) { m->reader = C9M_RUN; m->resumes++; }
        }
    } else if (index == 0x68) {
        if (!(value & 1)) return;
        m->triggers++;
        m->start = c9m_addr(m->t10[0x60], m->t10[0x61]);
        m->end = c9m_addr(m->t10[0x62], m->t10[0x63]);
        m->target = c9m_addr(m->t10[0x64], m->t10[0x65]);
        m->pid = m->t10[0x65] >> 8 & 3;
        m->prev_pause = m->target;
        if (m->end <= m->start || m->target < m->start || m->target >= m->end)
            c9m_violation(m, "A68 with inconsistent start/end/pause", m->start, m->end);
        m->pos = m->start;
        m->decode = C9M_D_CMD;
        m->ahead_len = 0;
        m->reader = C9M_RUN;
        if (m->hang_at_trigger && m->triggers >= m->hang_at_trigger) m->hang = true;
    }
}

/* ---- Display (fx-chromeh6 part 3) ---------------------------------------------- *
 * IGA1, its PLL, the DVP1 output with the SR31 DDC bus, the IGA1 hardware
 * icon (cursor) and the integrated HDMI transmitter, written from these
 * sources (not from the driver's code paths):
 *
 *  - Standard VGA (IBM VGA Technical Reference; FreeVGA "CRT Controller
 *    Registers", "Attribute Controller Registers", "DAC Operation"): CR11
 *    bit 7 protects CR00-CR07 except CR07 bit 4; the attribute controller's
 *    index/data flip-flop at 3C0, reset by an Input Status 1 read (3DA, bit 0
 *    display inactive, bit 3 vertical retrace), index bit 5 the palette
 *    address source (0: screen blank); the DAC's 3C8/3C7 write/read index
 *    with three colour reads/writes per entry at 3C9 and the 3C6 mask.
 *  - chrome9-kms-bringup.md "Exact next IGA1 1024x768@60 sequence" and
 *    "Live fixed-mode validation": CR47 bit 4 the VX900 timing protection
 *    (with CR11 bit 7); the VIA extension bits (CR33, CR35, CR36, CR45); the
 *    IGA1 start address in two-byte units in CR0D/CR0C/CR34/CR48[4:0]; pitch
 *    CR13 + CR35[7:5] in 8-byte units; fetch count SR1C/SR1D[1:0] =
 *    hdisplay * 4 / 16 + 4; SR15 0xae the 32 bpp, 8-bit LUT, extended image;
 *    the PLL SR44 multiplier, SR45 rshift << 2, SR46 divisor on 14.31818 MHz,
 *    written while SR40 bit 1 holds it in reset (the clock changes at the
 *    release); CR17 bit 7 holds the timing generator in reset; MMIO 0214
 *    mirrors the start address (0x06000000 base read back 03000000).
 *  - display-flip-vblank.md "Direct scanout-base registers" and "Vsync
 *    interrupt and blank-status matrix": MMIO 0200 bit 1 the IGA1 vertical
 *    blank level, 0204 bit 1 the start-address update pending after an 0214
 *    write (read only; cleared when the address is taken), 0214[28:0] the
 *    two-byte address with [31:29] preserved; CR48[7:6] 00 SL, 01 SF.
 *  - iga1-sf-register-sequence.md "Exact static-enable image": the SF base
 *    and 4096-byte pitch encoding; direct-sf-scanout-review.md: the display
 *    fetches SF pages through the GART like the engine (the same PTEs).
 *  - vx900-dvp1-dvi-kms.md: DVP1 fed by IGA1 on the target, its pads on
 *    SR1E[5:4], CR91 0x80 (LVDS data path off), CR9B[6:4] sync polarity and
 *    IGA1 source with the board's required [3:0] = 0xa clock skew (0 gives
 *    swapped colours), CR36[5:4] the CRT DAC; the SR31 bus (outputs bit 5
 *    SCL / bit 4 SDA, inputs bit 3 / bit 2, bit 0 the I2C enable) with the
 *    EDID EEPROM at 0x50.
 *  - chrome9-hdmi-cursor.md: changing the TMDS range C740[31:30] while the
 *    PHY PLL runs (C740[26:25] set) loses the signal, so the PLL is stopped,
 *    the range set and the PLL restarted, then the C744 calibration pulse;
 *    CR79 bit 0 (LCD scaling, left on by the VBIOS) drops the last line on
 *    DVP1; the hardware icon does not fetch its ARGB image from SF (base
 *    bit 29): the image is a plain VRAM offset in 0x2F4 (control 0x2F0 bits
 *    2 and 0 enable it, 0x2F8 x << 16 | y, 0x2FC the origin inside the 64x64
 *    image).
 *  - T2 SDE xf86-video-openchrome vx900-hdmi.patch (rxrbln/t2sde, blob
 *    92fc941b955a35c6098841d7d7c47a7cf9ec7489, from the VT3410 VBIOS I2C
 *    engine at ROM 0xBA55): the hardware DDC master, 0xC000 bit 0 enable,
 *    0xC0B4 TX [23:16] / RX [15:8], 0xC0B8 commands INIT 01, START 11 then
 *    19 (busy 0x18), XFER 09 (busy 0x08), STOP 21 then 29 (busy 0x828), bit 7
 *    the received byte latched, written back clear to continue; 0xC0C4
 *    [25:23] = 001; and the PHY registers (C280 enable bits 1 and 6, C618,
 *    C640, C740, C744, C748, C74C bit 6 output). The master is clocked by the
 *    PHY PLL (C740 bit 0 and the lock bits 0x06000006): without it no command
 *    completes.
 *  - LCD/scaler, IGA2, TV and the vsync interrupt are not modelled. */
#define C9M_DISPLAY_STATUS 0x0200u
#define C9M_BASE_UPDATE 0x0204u
#define C9M_IGA1_BASE 0x0214u
#define C9M_HDMI_FIRST 0xc000u
#define C9M_HDMI_DDC_ENABLE 0xc000u
#define C9M_HDMI_DDC_DATA 0xc0b4u
#define C9M_HDMI_DDC_CMD 0xc0b8u
#define C9M_HDMI_DDC_CFG 0xc0c4u
#define C9M_HDMI_CONTROL 0xc280u
#define C9M_HDMI_PHY_CFG 0xc618u
#define C9M_HDMI_PLL_AUX 0xc640u
#define C9M_HDMI_CLOCK 0xc740u
#define C9M_HDMI_PATTERN 0xc744u
#define C9M_HDMI_BIAS 0xc748u
#define C9M_HDMI_OUTPUT 0xc74cu
#define C9M_HDMI_END 0xc800u
#define C9M_HDMI(m, reg) ((m)->disp.hdmi[((reg) - C9M_HDMI_FIRST) / 4])

static const uint16_t c9m_cursor_regs[8] = { 0x2e4, 0x2e8, 0x2ec, 0x2f0, 0x2f4, 0x2f8, 0x2fc, 0x120c };
enum { C9M_CUR_BG, C9M_CUR_MODE, C9M_CUR_KEY, C9M_CUR_CONTROL, C9M_CUR_BASE, C9M_CUR_POSITION, C9M_CUR_ORIGIN,
       C9M_CUR_MASK };
static int c9m_cursor_slot(uint32_t offset)
{
    for (int i = 0; i < 8; i++) if (c9m_cursor_regs[i] == offset) return i;
    return -1;
}

/* The IGA1 mode the registers describe (standard VGA fields plus the VIA
 * extensions of chrome9-kms-bringup.md). */
struct c9m_timing {
    uint32_t htotal, hdisplay, hblank_start, hblank_end, hsync_start, hsync_end;
    uint32_t vtotal, vdisplay, vblank_start, vblank_end, vsync_start, vsync_end;
    bool nhsync, nvsync;
    uint32_t clock_hz, pitch, base, fetch;
    unsigned location, bpp;
};
static void c9m_timing(const struct c9_model *m, struct c9m_timing *t)
{
    const uint8_t *cr = m->cr, *sr = m->sr;
    uint32_t ht = cr[0x00] | (uint32_t)(cr[0x36] >> 3 & 1) << 8;
    t->htotal = (ht + 5) * 8;
    t->hdisplay = (cr[0x01] + 1u) * 8;
    uint32_t hbs = cr[0x02] | (uint32_t)(cr[0x45] >> 2 & 1) << 8;
    uint32_t hbe = (cr[0x03] & 0x1fu) | (uint32_t)(cr[0x05] >> 7 & 1) << 5 | (uint32_t)(cr[0x33] >> 5 & 1) << 6;
    t->hblank_start = hbs * 8;
    t->hblank_end = (hbs + ((hbe - hbs) & 0x7fu) + 1) * 8;          /* 7-bit end compare */
    uint32_t hss = cr[0x04] | (uint32_t)(cr[0x33] >> 4 & 1) << 8;
    t->hsync_start = hss * 8;
    t->hsync_end = (hss + (((cr[0x05] & 0x1fu) - hss) & 0x1fu) + 1) * 8;   /* 5-bit end compare */
    uint8_t c7 = cr[0x07];
    t->vtotal = (cr[0x06] | (uint32_t)(c7 & 1) << 8 | (uint32_t)(c7 >> 5 & 1) << 9 | (uint32_t)(cr[0x35] & 1) << 10) + 2;
    t->vdisplay = (cr[0x12] | (uint32_t)(c7 >> 1 & 1) << 8 | (uint32_t)(c7 >> 6 & 1) << 9 |
                   (uint32_t)(cr[0x35] >> 2 & 1) << 10) + 1;
    t->vsync_start = cr[0x10] | (uint32_t)(c7 >> 2 & 1) << 8 | (uint32_t)(c7 >> 7 & 1) << 9 |
                     (uint32_t)(cr[0x35] >> 1 & 1) << 10;
    t->vsync_end = t->vsync_start + (((cr[0x11] & 0x0fu) - t->vsync_start) & 0x0fu) + 1;   /* 4-bit end compare */
    t->vblank_start = cr[0x15] | (uint32_t)(c7 >> 3 & 1) << 8 | (uint32_t)(cr[0x09] >> 5 & 1) << 9 |
                      (uint32_t)(cr[0x35] >> 3 & 1) << 10;
    t->vblank_end = t->vblank_start + ((cr[0x16] - t->vblank_start) & 0xffu) + 1;      /* 8-bit end compare */
    t->nhsync = m->misc >> 6 & 1;
    t->nvsync = m->misc >> 7 & 1;
    uint32_t divisor = (uint32_t)m->disp.pll[2] << (m->disp.pll[1] >> 2 & 7);
    t->clock_hz = divisor ? (uint32_t)(14318180ull * m->disp.pll[0] / divisor) : 0;
    t->pitch = (cr[0x13] | (uint32_t)(cr[0x35] >> 5) << 8) * 8;
    t->base = ((uint32_t)cr[0x0d] | (uint32_t)cr[0x0c] << 8 | (uint32_t)cr[0x34] << 16 | (uint32_t)(cr[0x48] & 0x1f) << 24) * 2;
    t->location = cr[0x48] >> 6;
    t->bpp = (sr[0x15] >> 2 & 3) == 3 ? 32 : (sr[0x15] >> 2 & 3) == 1 ? 16 : 8;
    t->fetch = sr[0x1c] | (uint32_t)(sr[0x1d] & 3) << 8;
}

/* The raster: the generator counts from its release out of reset at the
 * latched pixel clock; false while held in reset. */
static bool c9m_raster(const struct c9_model *m, uint32_t *line, uint64_t *frame_ns, uint64_t at)
{
    if (!m->disp.running || !(m->cr[0x17] & 0x80)) return false;
    struct c9m_timing t;
    c9m_timing(m, &t);
    if (!t.clock_hz || !t.vtotal || !t.htotal) return false;
    uint64_t frame = (uint64_t)t.htotal * t.vtotal * 1000000000ull / t.clock_hz;
    if (!frame) return false;
    uint64_t pos = (at - m->disp.timing_start_ns) % frame;
    *line = (uint32_t)(pos * t.vtotal / frame);
    if (frame_ns) *frame_ns = frame;
    return true;
}
static bool c9m_in_vblank(const struct c9_model *m)
{
    uint32_t line;
    struct c9m_timing t;
    if (!c9m_raster(m, &line, NULL, m->clock_ns)) return false;
    c9m_timing(m, &t);
    return line >= t.vblank_start && line < t.vblank_end;
}
/* Vertical blank starts in [timing start, at]. */
static uint64_t c9m_vblank_starts(const struct c9_model *m, uint64_t at)
{
    uint32_t line;
    uint64_t frame;
    struct c9m_timing t;
    if (at < m->disp.timing_start_ns || !c9m_raster(m, &line, &frame, at)) return 0;
    c9m_timing(m, &t);
    uint64_t first = frame * t.vblank_start / t.vtotal;
    uint64_t span = at - m->disp.timing_start_ns;
    return span < first ? 0 : (span - first) / frame + 1;
}
/* An 0214 write is taken at the next vertical blank start. */
static void c9m_base_update(struct c9_model *m)
{
    if (!m->disp.base_pending || c9m_vblank_starts(m, m->clock_ns) <= c9m_vblank_starts(m, m->disp.base_write_ns))
        return;
    uint32_t v = m->disp.base_pending_value & 0x1fffffffu;
    m->cr[0x0d] = (uint8_t)v;
    m->cr[0x0c] = (uint8_t)(v >> 8);
    m->cr[0x34] = (uint8_t)(v >> 16);
    m->cr[0x48] = (uint8_t)((m->cr[0x48] & 0xe0) | (v >> 24 & 0x1f));
    m->disp.base_pending = false;
    m->disp.base_latches++;
}

/* CRTC writes: CR11 bit 7 / CR47 bit 4 protection, CR17 bit 7 reset. */
static void c9m_crtc_write(struct c9_model *m, uint8_t i, uint8_t v)
{
    if (i <= 0x07 && ((m->cr[0x11] & 0x80) || (m->cr[0x47] & 0x10))) {
        m->disp.cr_protected_writes++;
        if (i == 0x07) m->cr[0x07] = (uint8_t)((m->cr[0x07] & ~0x10) | (v & 0x10));
        return;
    }
    if (i == 0x17) {
        bool was = m->cr[0x17] & 0x80, now = v & 0x80;
        if (was && !now) { m->disp.running = false; m->disp.timing_resets++; }
        if (!was && now) { m->disp.running = true; m->disp.timing_start_ns = m->clock_ns; m->disp.timing_starts++; }
    }
    m->cr[i] = v;
}

/* SR31: the DVP1 DDC bus; an I2C EEPROM at 0x50 holding the sink's EDID
 * (absent: every address is not acknowledged). */
static void c9m_i2c_lines(struct c9_model *m, int scl, int sda)
{
    struct c9m_i2c *b = &m->disp.i2c;
    int old_scl = b->scl, old_line = b->sda & b->slave_sda;
    b->scl = scl;
    b->sda = sda;
    int line = b->sda & b->slave_sda;
    if (old_scl && scl) {
        if (old_line && !line && !sda) {                    /* START (or repeated START) */
            b->starts++;
            b->state = C9M_I2C_RX;
            b->bits = 0;
            b->byte = 0;
            b->address_phase = true;
            b->slave_sda = 1;
        } else if (!old_line && line && sda) {              /* STOP */
            b->stops++;
            b->state = C9M_I2C_IDLE;
            b->slave_sda = 1;
        }
        return;
    }
    if (!old_scl && scl) {                                  /* rising edge: the receiver samples */
        if (b->state == C9M_I2C_RX) { b->byte = (uint8_t)(b->byte << 1 | (line & 1)); b->bits++; }
        else if (b->state == C9M_I2C_TX_ACK) b->nacked = line;
        return;
    }
    if (!(old_scl && !scl)) return;                         /* falling edge: the transmitter changes */
    switch (b->state) {
    case C9M_I2C_RX:
        if (b->bits < 8) return;
        if (b->address_phase) {
            if ((b->byte >> 1) != 0x50 || !m->disp.dvi_sink) { b->naks++; b->state = C9M_I2C_IDLE; return; }
            b->read = b->byte & 1;
        } else {
            b->offset = b->byte;                            /* the word address (writes are not stored) */
        }
        b->acks++;
        b->slave_sda = 0;
        b->state = C9M_I2C_RX_ACK;
        return;
    case C9M_I2C_RX_ACK:
        b->slave_sda = 1;
        if (b->address_phase && b->read) {
            b->tx = m->disp.dvi_edid[b->offset++];
            b->bytes_out++;
            b->bits = 0;
            b->slave_sda = b->tx >> 7 & 1;
            b->state = C9M_I2C_TX;
        } else {
            b->state = C9M_I2C_RX;
            b->bits = 0;
            b->byte = 0;
        }
        b->address_phase = false;
        return;
    case C9M_I2C_TX:
        if (++b->bits < 8) { b->slave_sda = b->tx >> (7 - b->bits) & 1; return; }
        b->slave_sda = 1;
        b->state = C9M_I2C_TX_ACK;
        return;
    case C9M_I2C_TX_ACK:
        if (b->nacked) { b->state = C9M_I2C_IDLE; return; }
        b->tx = m->disp.dvi_edid[b->offset++];
        b->bytes_out++;
        b->bits = 0;
        b->slave_sda = b->tx >> 7 & 1;
        b->state = C9M_I2C_TX;
        return;
    default:
        return;
    }
}

/* Display-side SEQ writes (after the value is stored). */
static void c9m_display_sr(struct c9_model *m, uint8_t i, uint8_t old, uint8_t v)
{
    if (!m->disp.present) return;
    if (i == 0x31) {                                       /* bits 3:2 are the line inputs: read only */
        m->sr[0x31] = (uint8_t)(v & 0xf3);
        if (v & 1) c9m_i2c_lines(m, v >> 5 & 1, v >> 4 & 1);
    }
    if (i == 0x40 && (old & 0x02) && !(v & 0x02)) {         /* PLL reset released: the new clock */
        m->disp.pll[0] = m->sr[0x44];
        m->disp.pll[1] = m->sr[0x45];
        m->disp.pll[2] = m->sr[0x46];
        m->disp.pll_latches++;
    }
    if ((i == 0x44 || i == 0x45 || i == 0x46) && !(m->sr[0x40] & 0x02)) m->disp.pll_unreset_writes++;
    if (i == 0x2b && (v & 0x40)) { m->sr[0x2b] = (uint8_t)(v & ~0x40); m->disp.sr2b_clears++; }  /* W1C sense status */
}
static uint8_t c9m_display_sr_read(const struct c9_model *m, uint8_t i)
{
    if (i == 0x31 && m->disp.present) {
        const struct c9m_i2c *b = &m->disp.i2c;
        return (uint8_t)((m->sr[0x31] & 0xf3) | (b->scl & 1) << 3 | (b->sda & b->slave_sda & 1) << 2);
    }
    return m->sr[i];
}

/* The HDMI DDC master and PHY. */
static bool c9m_hdmi_pll_running(const struct c9_model *m)
{
    uint32_t clock = C9M_HDMI(m, C9M_HDMI_CLOCK);
    return (clock & 1) && (clock & 0x06000006u) == 0x06000006u;
}
static void c9m_ddc_settle(struct c9_model *m)
{
    struct c9m_ddc_master *d = &m->disp.ddc;
    if (!d->busy || m->clock_ns < d->busy_until) return;
    d->busy = 0;
    if (d->rx_pending) { d->rx_pending = false; d->rx_ready = true; d->bytes_out++; }
}
static uint32_t c9m_ddc_status(struct c9_model *m)
{
    c9m_ddc_settle(m);
    struct c9m_ddc_master *d = &m->disp.ddc;
    return (d->last & 0x01) | d->busy | (d->rx_ready ? 0x80u : 0);
}
static void c9m_ddc_command(struct c9_model *m, uint32_t v)
{
    struct c9m_ddc_master *d = &m->disp.ddc;
    c9m_ddc_settle(m);
    d->last = v;
    if (!(v & 0x38)) { d->rx_ready = false; return; }        /* INIT, or bit 7 written back clear */
    if (v == 0x11 || v == 0x21) return;                     /* START/STOP preparation */
    bool clocked = (C9M_HDMI(m, C9M_HDMI_DDC_ENABLE) & 1) && c9m_hdmi_pll_running(m) &&
                   (C9M_HDMI(m, C9M_HDMI_DDC_CFG) & 0x03800000u) == 0x00800000u;
    uint32_t busy = v == 0x19 ? 0x18u : v == 0x29 ? 0x828u : 0x08u;
    d->busy = busy;
    if (!clocked) { d->busy_until = UINT64_MAX; d->stalled_commands++; return; }
    d->busy_until = m->clock_ns + (v == 0x09 ? 90000u : 20000u);   /* a byte at 100 kHz */
    if (v == 0x19) { d->starts++; d->phase = C9M_DDC_ADDRESS; d->addressed = false; return; }
    if (v == 0x29) { d->stops++; d->phase = C9M_DDC_IDLE; d->offset_set = false; return; }
    if (v != 0x09) { d->busy = 0; return; }
    uint8_t tx = (uint8_t)(C9M_HDMI(m, C9M_HDMI_DDC_DATA) >> 16);
    switch (d->phase) {
    case C9M_DDC_ADDRESS:
        d->addressed = m->disp.hdmi_sink && (tx >> 1) == 0x50;
        d->phase = (tx & 1) ? C9M_DDC_READ : C9M_DDC_WRITE;
        d->bytes_in++;
        return;
    case C9M_DDC_WRITE:
        if (d->addressed) { d->offset = tx; d->offset_set = true; }
        d->bytes_in++;
        return;
    case C9M_DDC_READ:
        if (d->addressed) { d->rx = m->disp.hdmi_edid[d->offset++]; d->rx_pending = true; }
        return;
    default:
        return;
    }
}
static uint32_t c9m_hdmi_read(struct c9_model *m, uint32_t offset)
{
    if (offset == C9M_HDMI_DDC_CMD) return c9m_ddc_status(m);
    if (offset == C9M_HDMI_DDC_DATA) {
        c9m_ddc_settle(m);
        return (C9M_HDMI(m, offset) & ~0x0000ff00u) | (uint32_t)m->disp.ddc.rx << 8;
    }
    return C9M_HDMI(m, offset);
}
static void c9m_hdmi_write(struct c9_model *m, uint32_t offset, uint32_t v)
{
    if (offset == C9M_HDMI_DDC_CMD) { c9m_ddc_command(m, v); return; }
    uint32_t old = C9M_HDMI(m, offset);
    if (offset == C9M_HDMI_CLOCK) {
        if ((old & 0x06000000u) == 0x06000000u && (v & 0x06000000u) == 0x06000000u && ((old ^ v) & 0xc0000000u))
            m->disp.hdmi_range_while_running++;
        if ((old & 0x06000000u) != 0x06000000u && (v & 0x06000000u) == 0x06000000u) m->disp.hdmi_pll_restarts++;
    }
    if (offset == C9M_HDMI_PATTERN && (v >> 24) == 0x55 && (old >> 24) != 0x55) m->disp.hdmi_calibrations++;
    C9M_HDMI(m, offset) = v;
}

/* What the attached monitor receives. */
static bool c9m_dvp1_ready(const struct c9_model *m)
{
    struct c9m_timing t;
    c9m_timing(m, &t);
    return m->disp.running && (m->cr[0x17] & 0x80) && !(m->sr[0x01] & 0x20) && m->disp.attr_pas &&
           (m->sr[0x1e] & 0x30) == 0x30 && t.bpp == 32 && t.clock_hz;
}
/* DVI on DVP1 (vx900-dvp1-dvi-kms.md): IGA1 source, the board skew, the
 * mode's polarity, the LVDS data path off. NULL or the first reason not. */
static const char *c9m_dvi_signal(const struct c9_model *m)
{
    struct c9m_timing t;
    c9m_timing(m, &t);
    if (!c9m_dvp1_ready(m)) return "IGA1/DVP1 not running (reset, blank, palette access, pads off, depth or clock)";
    if ((m->cr[0x91] & 0xe0) != 0x80) return "CR91 not 0x80 in [7:5]";
    if ((m->cr[0x9b] & 0x1f) != 0x0a) return "CR9B[4:0] not IGA1 with the board's 0xa skew";
    if (((m->cr[0x9b] >> 5 & 1) != t.nhsync) || ((m->cr[0x9b] >> 6 & 1) != t.nvsync)) return "CR9B polarity differs from the mode";
    return NULL;
}
/* HDMI (chrome9-hdmi-cursor.md, vx900-hdmi.patch): the transmitter on, its
 * PLL locked at the TMDS range of the pixel clock and calibrated after the
 * last restart, IGA1 the TMDS source. */
static unsigned c9m_tmds_range(uint32_t khz)
{
    return khz > 135000 ? 0 : khz > 67500 ? 1 : khz > 33750 ? 2 : 3;
}
static const char *c9m_hdmi_signal(const struct c9_model *m)
{
    struct c9m_timing t;
    c9m_timing(m, &t);
    if (!c9m_dvp1_ready(m)) return "IGA1/DVP1 not running";
    if ((C9M_HDMI(m, C9M_HDMI_CONTROL) & 0x42u) != 0x42u) return "C280 enable bits off";
    if (!(C9M_HDMI(m, C9M_HDMI_OUTPUT) & 0x40u)) return "C74C output off";
    if (!c9m_hdmi_pll_running(m)) return "PHY PLL not running/locked";
    if ((C9M_HDMI(m, C9M_HDMI_PLL_AUX) & 0x09u) != 0x09u) return "C640 PLL output stage off";
    if ((C9M_HDMI(m, C9M_HDMI_CLOCK) >> 30) != c9m_tmds_range(t.clock_hz / 1000)) return "TMDS range differs from the pixel clock";
    if (m->disp.hdmi_range_while_running) return "TMDS range changed while the PLL ran";
    if (m->cr[0x99] & 0x10) return "CR99 bit 4: TMDS source not IGA1";
    if (((m->cr[0x97] >> 5 & 1) != t.nhsync) || ((m->cr[0x97] >> 6 & 1) != t.nvsync)) return "CR97 polarity differs from the mode";
    return NULL;
}
/* One displayed pixel (0x00RRGGBB through the IGA1 LUT); false outside
 * the image, on a line DVP1 drops (CR79 bit 0 on the last line) or on a
 * fetch the model refuses (recorded as a violation). */
static bool c9m_scanout(struct c9_model *m, uint32_t x, uint32_t y, uint32_t *rgb)
{
    struct c9m_timing t;
    c9m_timing(m, &t);
    if (x >= t.hdisplay || y >= t.vdisplay) return false;
    if ((m->cr[0x79] & 1) && y == t.vdisplay - 1) return false;
    uint32_t address = t.base + y * t.pitch + x * 4u, pixel;
    if (t.location == 0) {
        if ((uint64_t)address + 4 > m->vram_bytes) { c9m_violation(m, "IGA1 SL fetch beyond VRAM", address, 0); return false; }
        memcpy(&pixel, m->vram + address, 4);
    } else if (t.location == 1) {
        void *p;
        if (!c9m_sf_ptr(m, address, 4, &p)) return false;
        memcpy(&pixel, p, 4);
    } else {
        c9m_violation(m, "IGA1 location code reserved", address, t.location);
        return false;
    }
    unsigned shift = (m->sr[0x15] & 0x80) ? 0 : 2;          /* 6-bit DAC without SR15 bit 7 */
    const uint8_t (*lut)[3] = m->disp.lut[0];
    uint8_t mask = m->disp.dac_mask;
    uint32_t r = (uint32_t)(lut[(pixel >> 16 & 0xff) & mask][0] << shift) & 0xff;
    uint32_t g = (uint32_t)(lut[(pixel >> 8 & 0xff) & mask][1] << shift) & 0xff;
    uint32_t b = (uint32_t)(lut[(pixel & 0xff) & mask][2] << shift) & 0xff;
    *rgb = r << 16 | g << 8 | b;
    return true;
}
/* The hardware icon at screen (x, y): the ARGB texel of its VRAM image or
 * false where it does not cover the pixel. */
static bool c9m_cursor_texel(struct c9_model *m, uint32_t x, uint32_t y, uint32_t *argb)
{
    const uint32_t *c = m->disp.cursor;
    if ((c[C9M_CUR_CONTROL] & 5u) != 5u) return false;
    if (c[C9M_CUR_BASE] & (1u << 29)) { m->disp.cursor_sf_fetches++; c9m_violation(m, "hardware icon fetched from SF", c[C9M_CUR_BASE], 0); return false; }
    uint32_t px = c[C9M_CUR_POSITION] >> 16, py = c[C9M_CUR_POSITION] & 0xffff;
    uint32_t ox = c[C9M_CUR_ORIGIN] >> 16, oy = c[C9M_CUR_ORIGIN] & 0xffff;
    if (x < px || y < py || x - px + ox >= 64 || y - py + oy >= 64) return false;
    uint32_t address = (c[C9M_CUR_BASE] & 0x1fffffffu) + ((y - py + oy) * 64 + (x - px + ox)) * 4;
    if ((uint64_t)address + 4 > m->vram_bytes) { c9m_violation(m, "hardware icon beyond VRAM", address, 0); return false; }
    memcpy(argb, m->vram + address, 4);
    return true;
}

/* Legacy VGA ports of the display side. */
static uint8_t c9m_is1(struct c9_model *m)
{
    m->disp.attr_ff = false;
    uint32_t line;
    struct c9m_timing t;
    if (!c9m_raster(m, &line, NULL, m->clock_ns)) return 0x01;
    c9m_timing(m, &t);
    bool retrace = line >= t.vsync_start && line < t.vsync_end;
    return (uint8_t)((retrace ? 0x08 : 0) | (line >= t.vdisplay ? 0x01 : 0));
}
static uint8_t c9m_dac_read(struct c9_model *m)
{
    struct c9m_display *d = &m->disp;
    uint8_t v = d->lut[m->sr[0x1a] & 1][d->dac_ridx][d->dac_rc];
    if (++d->dac_rc == 3) { d->dac_rc = 0; d->dac_ridx++; }
    return v;
}
static void c9m_dac_write(struct c9_model *m, uint8_t v)
{
    struct c9m_display *d = &m->disp;
    unsigned bank = m->sr[0x1a] & 1;
    d->lut[bank][d->dac_widx][d->dac_wc] = v;
    d->lut_writes[bank]++;
    if (++d->dac_wc == 3) { d->dac_wc = 0; d->dac_widx++; }
}
static void c9m_attr_write(struct c9_model *m, uint8_t v)
{
    struct c9m_display *d = &m->disp;
    if (!d->attr_ff) { d->attr_index = v & 0x1f; d->attr_pas = v & 0x20; }
    else d->attr[d->attr_index] = v;
    d->attr_ff = !d->attr_ff;
}

/* The firmware's display at power-on of a display scenario: VBE 1024x768
 * 32 bpp at 60 Hz on DVP1 (the 65 MHz timing of chrome9-kms-bringup.md in
 * openchrome's encoding, CR9B 0x6a), scanned out of SL offset 0 with a
 * 4096-byte pitch; the VBIOS's CR79 0xcf; the firmware's 6-bit palette in
 * IGA1's LUT and IGA2's LUT selected last (SR1A bit 0); the hardware icon
 * off; the HDMI PHY off. Every value a driver changes and must give back
 * is copied to the *_boot fields. */
static void c9m_display_boot(struct c9_model *m)
{
    static const uint8_t cr[][2] = {
        {0x00, 0xa3}, {0x01, 0x7f}, {0x02, 0x80}, {0x03, 0x87}, {0x04, 0x83}, {0x05, 0x93}, {0x06, 0x24},
        {0x07, 0xfd}, {0x08, 0x00}, {0x09, 0x60}, {0x0a, 0x0d}, {0x0b, 0x0e}, {0x0c, 0x00}, {0x0d, 0x00},
        {0x0e, 0x00}, {0x0f, 0x00}, {0x10, 0x03}, {0x11, 0x88}, {0x12, 0xff}, {0x13, 0x00}, {0x14, 0x00},
        {0x15, 0x00}, {0x16, 0x25}, {0x17, 0xe3}, {0x18, 0xff}, {0x32, 0x00}, {0x33, 0x06}, {0x34, 0x00},
        {0x35, 0x50}, {0x36, 0x01}, {0x45, 0x00}, {0x47, 0x00}, {0x48, 0x00}, {0x69, 0x00}, {0x6a, 0x00},
        {0x6b, 0x00}, {0x6c, 0x00}, {0x79, 0xcf}, {0x88, 0x40}, {0x89, 0x00}, {0x8a, 0x88}, {0x91, 0x80},
        {0x96, 0x00}, {0x97, 0x00}, {0x99, 0x00}, {0x9b, 0x6a}, {0xd2, 0xff}, {0xd4, 0x81},
    };
    static const uint8_t sr[][2] = {
        {0x01, 0x01}, {0x02, 0x0f}, {0x03, 0x00}, {0x04, 0x0e}, {0x10, 0x01}, {0x13, 0x00}, {0x15, 0xae},
        {0x16, 0x90}, {0x17, 0xc7}, {0x18, 0x90}, {0x1a, 0x01}, {0x1b, 0xf0}, {0x1c, 0x04}, {0x1d, 0x01},
        {0x1e, 0x31}, {0x22, 0x08}, {0x2a, 0x00}, {0x2b, 0x00}, {0x2d, 0xe0}, {0x31, 0x30}, {0x40, 0x00},
        {0x44, 0x6d}, {0x45, 0x0c}, {0x46, 0x03}, {0x58, 0x00}, {0x5a, 0x00}, {0x65, 0x00},
    };
    static const uint8_t attr[0x15] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0x41, 0x00, 0x0f, 0x00, 0x00 };
    static const uint8_t gfx[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x05, 0x0f, 0xff };
    struct c9m_display *d = &m->disp;
    for (size_t i = 0; i < sizeof(cr) / sizeof(cr[0]); i++) m->cr[cr[i][0]] = cr[i][1];
    for (size_t i = 0; i < sizeof(sr) / sizeof(sr[0]); i++) m->sr[sr[i][0]] = sr[i][1];
    m->misc = 0xef;
    memcpy(d->attr, attr, sizeof(attr));
    d->attr_pas = true;
    memcpy(d->gfx, gfx, sizeof(gfx));
    d->dac_mask = 0xff;
    for (unsigned i = 0; i < 256; i++)
        for (unsigned c = 0; c < 3; c++) { d->lut[0][i][c] = (uint8_t)(i >> 2); d->lut[1][i][c] = (uint8_t)(i ^ 0x55); }
    d->pll[0] = 0x6d; d->pll[1] = 0x0c; d->pll[2] = 0x03;
    d->running = true;
    d->timing_start_ns = m->clock_ns;
    static const uint32_t cursor[8] = { 0x11, 0, 0x22, 0x36000000u, 0x00120000u, 0x00400040u, 0, 0x33 };
    memcpy(d->cursor, cursor, sizeof(cursor));
    C9M_HDMI(m, C9M_HDMI_CLOCK) = 0x40000000u;              /* range 1, PLL off */
    C9M_HDMI(m, C9M_HDMI_BIAS) = 0x00001234u;
    C9M_HDMI(m, C9M_HDMI_PHY_CFG) = 0xc0030006u;
    d->i2c = (struct c9m_i2c){ .scl = 1, .sda = 1, .slave_sda = 1 };
    d->present = true;
    memcpy(m->sr_boot, m->sr, sizeof(m->sr));
    memcpy(d->cr_boot, m->cr, sizeof(m->cr));
    d->misc_boot = m->misc;
    memcpy(d->attr_boot, d->attr, sizeof(d->attr));
    d->attr_pas_boot = d->attr_pas;
    memcpy(d->gfx_boot, d->gfx, sizeof(d->gfx));
    d->dac_mask_boot = d->dac_mask;
    memcpy(d->lut_boot, d->lut, sizeof(d->lut));
    memcpy(d->cursor_boot, d->cursor, sizeof(d->cursor));
    memcpy(d->hdmi_boot, d->hdmi, sizeof(d->hdmi));
}

/* A 128-byte EDID 1.3 block for a digital sink whose preferred mode is the
 * detailed timing given (VESA E-EDID 1.3, section 3.10.2), plus the
 * established 1024x768@60 bit; the rest of the 256-byte EEPROM reads 0xff. */
struct c9m_dtd { uint32_t khz; uint16_t h, hss, hse, ht, v, vss, vse, vt; bool phsync, pvsync; };
static void c9m_edid(uint8_t e[256], const struct c9m_dtd *t, const char *name)
{
    memset(e, 0xff, 256);
    memset(e, 0, 128);
    static const uint8_t header[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    memcpy(e, header, 8);
    e[8] = 0x0d; e[9] = 0x29;                               /* "CIK" */
    e[10] = 0x09; e[11] = 0x00;
    e[16] = 1; e[17] = 36;                                  /* week 1 of 2026 */
    e[18] = 1; e[19] = 3;                                   /* EDID 1.3 */
    e[20] = 0x80;                                           /* digital input */
    e[21] = 52; e[22] = 32; e[23] = 120;                    /* 52x32 cm, gamma 2.2 */
    e[24] = 0x0a;                                           /* RGB, preferred timing in the first descriptor */
    static const uint8_t chroma[10] = { 0xee, 0x91, 0xa3, 0x54, 0x4c, 0x99, 0x26, 0x0f, 0x50, 0x54 };
    memcpy(e + 25, chroma, 10);
    e[36] = 0x08;                                           /* established 1024x768@60 */
    for (unsigned i = 38; i < 54; i++) e[i] = 0x01;         /* no standard timings */
    uint8_t *d = e + 54;
    uint32_t hb = t->ht - t->h, vb = t->vt - t->v, hfp = t->hss - t->h, hsw = t->hse - t->hss;
    uint32_t vfp = t->vss - t->v, vsw = t->vse - t->vss;
    d[0] = (uint8_t)(t->khz / 10); d[1] = (uint8_t)((t->khz / 10) >> 8);
    d[2] = (uint8_t)t->h; d[3] = (uint8_t)hb; d[4] = (uint8_t)((t->h >> 8) << 4 | (hb >> 8));
    d[5] = (uint8_t)t->v; d[6] = (uint8_t)vb; d[7] = (uint8_t)((t->v >> 8) << 4 | (vb >> 8));
    d[8] = (uint8_t)hfp; d[9] = (uint8_t)hsw; d[10] = (uint8_t)((vfp & 15) << 4 | (vsw & 15));
    d[11] = (uint8_t)((hfp >> 8) << 6 | (hsw >> 8) << 4 | (vfp >> 4) << 2 | (vsw >> 4));
    d[12] = 0x08; d[13] = 0x40; d[14] = 0x21;               /* 520x320 mm */
    d[17] = (uint8_t)(0x18 | (t->pvsync ? 4 : 0) | (t->phsync ? 2 : 0));   /* digital separate sync */
    d = e + 72;                                             /* monitor name */
    d[3] = 0xfc;
    size_t n = strlen(name);
    for (unsigned i = 0; i < 13; i++) d[5 + i] = i < n ? (uint8_t)name[i] : i == n ? 0x0a : 0x20;
    d = e + 90;                                             /* range limits */
    d[3] = 0xfd; d[5] = 50; d[6] = 75; d[7] = 30; d[8] = 82; d[9] = 17; d[10] = 0x00; d[11] = 0x0a;
    for (unsigned i = 12; i < 18; i++) d[i] = 0x20;
    d = e + 108;                                            /* dummy */
    d[3] = 0x10;
    uint8_t sum = 0;
    for (unsigned i = 0; i < 127; i++) sum = (uint8_t)(sum + e[i]);
    e[127] = (uint8_t)(0x100 - sum);
}

/* ---- SEQ registers (ports 3c4/3c5 and the MMIO alias 83c4/83c5) --------------- */
static uint8_t c9m_seq_read(struct c9_model *m)
{
    uint8_t i = m->seq_index;
    /* a request the GTI took completes before the next read; after a
     * dropped one (DROP_FIRST) the re-request completes the same way */
    if (i == 0x6f && m->flush_pending &&
        (m->flush_mode == C9M_FLUSH_NORMAL || m->flush_mode == C9M_FLUSH_DROP_FIRST))
        c9m_flush_complete(m);
    return c9m_display_sr_read(m, i);
}

static void c9m_seq_write(struct c9_model *m, uint8_t value)
{
    uint8_t i = m->seq_index;
    if (i == 0x6f) {
        m->sr[0x6f] = (m->sr[0x6f] & 0x80) | (value & 0x7f);
        if (value & 0x80) {
            m->flush_requests++;
            if (m->sr[0x6c] & 0x80) m->sr6c_unprotected_flush++;    /* recorded; the VIA mapper re-protects after */
            if (m->flush_mode == C9M_FLUSH_DROP_FIRST && !m->flush_dropped) {
                m->flush_dropped = true;                 /* the GTI did not take it: bit 7 stays set */
                m->sr[0x6f] |= 0x80;
                return;
            }
            m->sr[0x6f] |= 0x80;
            m->flush_pending = true;
            m->flush_traffic = 0;
        }
        return;
    }
    uint8_t old = m->sr[i];
    m->sr[i] = value;
    c9m_display_sr(m, i, old, value);
}

/* ---- MMIO (BAR0/BAR1, the owner's accessor windows) ---------------------------- */
static uint32_t c9m_mmio_read(struct c9_model *m, unsigned bar, uint32_t offset, unsigned bytes)
{
    m->mmio_reads++;
    if (offset == C9M_SEQ_INDEX && bytes == 1) return m->seq_index;
    if (offset == C9M_SEQ_DATA && bytes == 1) return c9m_seq_read(m);
    if (bytes != 4 || (offset & 3)) { (void)bar; return 0; }
    if (offset >= C9M_HDMI_FIRST && offset < C9M_HDMI_END) return m->disp.present ? c9m_hdmi_read(m, offset) : 0;
    if (c9m_cursor_slot(offset) >= 0) return m->disp.cursor[c9m_cursor_slot(offset)];
    if (m->disp.present) c9m_base_update(m);
    switch (offset) {
    case C9M_IRQ_GATE: return m->gate | (c9m_in_vblank(m) ? 0x2u : 0);   /* bit 1: IGA1 vertical blank */
    case C9M_IRQ_STATUS: return m->irq_status | (m->disp.base_pending ? 0x2u : 0);
    case C9M_IGA1_BASE:
        return (m->disp.base214_hi & 0xe0000000u) |
               ((uint32_t)m->cr[0x0d] | (uint32_t)m->cr[0x0c] << 8 | (uint32_t)m->cr[0x34] << 16 |
                (uint32_t)(m->cr[0x48] & 0x1f) << 24);
    case C9M_DP_STATUS: return m->dp_status;
    case C9M_ENGINE_STATUS:
        if (m->reader == C9M_RUN) return 0x00000012u;
        return m->reader == C9M_PAUSED ? 0x00000010u : 0;
    case C9M_ENGINE_ERROR: return 0;
    case C9M_CR_STATUS:
        if (m->reader == C9M_RUN) return 0x60000000u;
        return m->reader == C9M_PAUSED ? 0x80000000u : 0;
    case C9M_FE_TRANSSET: return m->pos;          /* the command reader's current address */
    case C9M_CURRENT_FENCE: return m->current_fence;
    case C9M_CR_TRANSSET: return m->cr_select;
    default:
        if (offset < 0x80) return m->r2d[offset / 4];
        return 0;
    }
}

static void c9m_mmio_write(struct c9_model *m, unsigned bar, uint32_t offset, uint32_t value, unsigned bytes)
{
    m->mmio_writes++;
    if (m->revoked) m->writes_after_revoke++;
    if (offset == C9M_SEQ_INDEX && bytes == 1) { m->seq_index = (uint8_t)value; return; }
    if (offset == C9M_SEQ_DATA && bytes == 1) { c9m_seq_write(m, (uint8_t)value); return; }
    if (bytes != 4 || (offset & 3)) return;
    if (bar == 0 && offset >= C9M_CR_TRANSSET && offset <= C9M_FE_TRANSPACE) {
        m->bar0_engine_writes++;
        c9m_violation(m, "engine register written through BAR0 (hard stall)", offset, value);
        m->hang = true;
        return;
    }
    if (offset >= C9M_HDMI_FIRST && offset < C9M_HDMI_END) { if (m->disp.present) c9m_hdmi_write(m, offset, value); return; }
    if (c9m_cursor_slot(offset) >= 0) {
        int slot = c9m_cursor_slot(offset);
        if (slot == C9M_CUR_BASE && (m->disp.cursor[C9M_CUR_CONTROL] & 5u)) m->disp.cursor_base_while_on++;
        m->disp.cursor[slot] = value;
        return;
    }
    switch (offset) {
    case C9M_IGA1_BASE:
        if (m->disp.present) c9m_base_update(m);
        m->disp.base214_hi = value & 0xe0000000u;
        m->disp.base_pending_value = value;
        m->disp.base_pending = true;
        m->disp.base_write_ns = m->clock_ns;
        return;
    case C9M_IRQ_GATE:
        m->gate = value & 0xf7ff0800u;
        return;
    case C9M_IRQ_STATUS:
        m->irq_status &= ~value;
        return;
    case C9M_DP_STATUS:
        m->dp_status &= ~(value & 0x2a00u);
        return;
    case C9M_CR_TRANSSET:
        m->cr_select = value;
        return;
    case C9M_CR_TRANSPACE:
        if ((m->cr_select >> 16 & 0xff) == 0x10) c9m_t10(m, value);
        else if ((m->cr_select >> 16 & 0xff) == 0x11) m->t11[value >> 24] = value & 0xffffff;
        else m->cr_misc_writes++;
        return;
    case C9M_FE_TRANSSET:
        m->fe_transset = value;
        return;
    case C9M_FE_TRANSPACE:
        m->fe_writes++;
        return;
    default:
        if (offset < 0x80) m->r2d[offset / 4] = value;
        return;
    }
}

/* ---- legacy VGA ports ----------------------------------------------------------- */
static uint32_t c9m_port_read(struct c9_model *m, uint16_t port, unsigned bytes)
{
    (void)bytes;
    switch (port) {
    case 0x3c0: return (uint32_t)m->disp.attr_index | (m->disp.attr_pas ? 0x20u : 0);
    case 0x3c1: return m->disp.attr[m->disp.attr_index];
    case 0x3c4: return m->seq_index;
    case 0x3c5: return c9m_seq_read(m);
    case 0x3c6: return m->disp.dac_mask;
    case 0x3c9: return c9m_dac_read(m);
    case 0x3cc: return m->misc;
    case 0x3ce: return m->disp.gfx_index;
    case 0x3cf: return m->disp.gfx[m->disp.gfx_index & 15];
    case 0x3d4: return m->crtc_index;
    case 0x3d5: return m->cr[m->crtc_index];
    case 0x3da: return c9m_is1(m);
    default: return 0xff;
    }
}

static void c9m_port_write(struct c9_model *m, uint16_t port, uint32_t value, unsigned bytes)
{
    if (bytes == 2 && (port == 0x3c4 || port == 0x3d4 || port == 0x3ce)) {   /* outw index/data pairs */
        c9m_port_write(m, port, value & 0xff, 1);
        c9m_port_write(m, (uint16_t)(port + 1), value >> 8 & 0xff, 1);
        return;
    }
    switch (port) {
    case 0x3c4: m->seq_index = (uint8_t)value; return;
    case 0x3c5: c9m_seq_write(m, (uint8_t)value); return;
    case 0x3c2: m->misc = (uint8_t)value; return;
    case 0x3c0: c9m_attr_write(m, (uint8_t)value); return;
    case 0x3c6: m->disp.dac_mask = (uint8_t)value; return;
    case 0x3c7: m->disp.dac_ridx = (uint8_t)value; m->disp.dac_rc = 0; return;
    case 0x3c8: m->disp.dac_widx = (uint8_t)value; m->disp.dac_wc = 0; return;
    case 0x3c9: c9m_dac_write(m, (uint8_t)value); return;
    case 0x3ce: m->disp.gfx_index = (uint8_t)value; return;
    case 0x3cf: m->disp.gfx[m->disp.gfx_index & 15] = (uint8_t)value; return;
    case 0x3d4: m->crtc_index = (uint8_t)value; return;
    case 0x3d5: c9m_crtc_write(m, m->crtc_index, (uint8_t)value); return;
    default: return;
    }
}

/* ---- PCI configuration space -------------------------------------------------- */
static int c9m_cfg_index(const struct c9_model *m, unsigned devfn)
{
    if (devfn == m->gpu_devfn) return 0;
    if (devfn == 0) return 1;                    /* 00:00.0 host bridge */
    if (devfn == 2) return 2;                    /* 00:00.2 */
    if (devfn == 3) return 3;                    /* 00:00.3 DRAM controller */
    return -1;
}

static int c9m_pci_read(struct c9_model *m, unsigned devfn, unsigned where, uint32_t *value, unsigned bytes)
{
    int i = c9m_cfg_index(m, devfn);
    if (i < 0 || where + bytes > 256) { *value = ~0u; return 0; }
    uint32_t v = 0;
    for (unsigned b = 0; b < bytes; b++) v |= (uint32_t)m->cfg[i][where + b] << (8 * b);
    *value = v;
    return 0;
}

static int c9m_pci_write(struct c9_model *m, unsigned devfn, unsigned where, uint32_t value, unsigned bytes)
{
    int i = c9m_cfg_index(m, devfn);
    if (i < 0 || where + bytes > 256) return -1;
    for (unsigned b = 0; b < bytes; b++) m->cfg[i][where + b] = (uint8_t)(value >> (8 * b));
    return 0;
}

static void c9m_put(uint8_t *cfg, unsigned where, uint32_t value, unsigned bytes)
{
    for (unsigned b = 0; b < bytes; b++) cfg[where + b] = (uint8_t)(value >> (8 * b));
}

/* VX900 at power-on of the scenario: the firmware's GART (SR6A-SR6C, its
 * table filled with the invalid pattern), UMA size in D0F3 A0, the 2D
 * cookie register holding a firmware value, the reader idle. */
static void c9m_init(struct c9_model *m, uint32_t vram_bytes, uint8_t revision)
{
    uint8_t *vram = m->vram;
    memset(m, 0, sizeof(*m));
    m->vram = vram;
    m->vram_bytes = vram_bytes;
    m->gpu_devfn = 1u << 3;                      /* 00:01.0 */
    c9m_put(m->cfg[0], 0x00, 0x71221106u, 4);
    c9m_put(m->cfg[0], 0x04, 0x0003u, 2);        /* I/O and memory decode, no bus master */
    c9m_put(m->cfg[0], 0x08, 0x03000000u | revision, 4);
    c9m_put(m->cfg[0], 0x2c, 0x71221106u, 4);
    c9m_put(m->cfg[0], 0x3c, 10, 1);
    m->cfg[0][0xb0] = 0x01;
    m->cfg[0][0xb2] = vram_bytes == (128u << 20) ? 0x60 : vram_bytes == (64u << 20) ? 0x70 : 0x78;
    c9m_put(m->cfg[1], 0x00, 0x04101106u, 4);    /* D0F0 */
    c9m_put(m->cfg[2], 0x00, 0x24101106u, 4);    /* D0F2 */
    c9m_put(m->cfg[3], 0x00, 0x34101106u, 4);    /* D0F3 */
    unsigned code = 0;
    while (code < 8 && (4u << 20) << code != vram_bytes) code++;
    c9m_put(m->cfg[3], 0xa0, 0x8000u | (code & 7) << 12, 2);
    /* SEQ: firmware GART 1 MiB below the end, sizes, revision, clocks */
    uint32_t fw_gart = vram_bytes - (1u << 20);
    m->sr[0x14] = vram_bytes == (128u << 20) ? 0xc0 : vram_bytes == (64u << 20) ? 0xe0 : 0xf0;
    m->sr[0x68] = m->sr[0x14];
    m->sr[0x6a] = (uint8_t)(fw_gart >> 12);
    m->sr[0x6b] = (uint8_t)(fw_gart >> 20);
    m->sr[0x6c] = (uint8_t)(0x80 | (fw_gart >> 28 & 1));
    m->sr[0x6d] = 0x00;
    m->sr[0x6e] = 0x01;
    m->sr[0x6f] = 0x00;
    m->sr[0x3b] = 0x01;
    m->sr[0x3f] = 0xff;
    m->sr[0x4f] = 0x00;
    m->sr[0x59] = 0x00;
    m->sr[0x7b] = 0x20;
    memcpy(m->sr_boot, m->sr, sizeof(m->sr));
    m->r2d[C9M_2D_DST_POS / 4] = 0x00050005u;    /* a firmware value the driver restores */
    m->gate = 0x00000800u;                       /* a firmware enable bit, global gate off */
    for (unsigned i = 0; i < C9M_GART_ENTRIES; i++) m->tlb[i] = 0x80000000u;
    /* the firmware GART and the driver's final 64 KiB table hold the invalid pattern */
    for (uint32_t a = vram_bytes - (1u << 20); a < vram_bytes; a += 4) memcpy(vram + a, &(uint32_t){0x80000000u}, 4);
    m->reader = C9M_IDLE;
    m->rate = 8;
    m->step_units = 512;
}

#endif

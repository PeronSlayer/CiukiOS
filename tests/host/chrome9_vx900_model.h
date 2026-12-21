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

/* ---- SEQ registers (ports 3c4/3c5 and the MMIO alias 83c4/83c5) --------------- */
static uint8_t c9m_seq_read(struct c9_model *m)
{
    uint8_t i = m->seq_index;
    /* a request the GTI took completes before the next read; after a
     * dropped one (DROP_FIRST) the re-request completes the same way */
    if (i == 0x6f && m->flush_pending &&
        (m->flush_mode == C9M_FLUSH_NORMAL || m->flush_mode == C9M_FLUSH_DROP_FIRST))
        c9m_flush_complete(m);
    return m->sr[i];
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
    m->sr[i] = value;
}

/* ---- MMIO (BAR0/BAR1, the owner's accessor windows) ---------------------------- */
static uint32_t c9m_mmio_read(struct c9_model *m, unsigned bar, uint32_t offset, unsigned bytes)
{
    m->mmio_reads++;
    if (offset == C9M_SEQ_INDEX && bytes == 1) return m->seq_index;
    if (offset == C9M_SEQ_DATA && bytes == 1) return c9m_seq_read(m);
    if (bytes != 4 || (offset & 3)) { (void)bar; return 0; }
    switch (offset) {
    case C9M_IRQ_GATE: return m->gate;
    case C9M_IRQ_STATUS: return m->irq_status;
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
    switch (offset) {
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
    case 0x3c4: return m->seq_index;
    case 0x3c5: return c9m_seq_read(m);
    case 0x3cc: return m->misc;
    case 0x3d4: return m->crtc_index;
    case 0x3d5: return m->cr[m->crtc_index];
    default: return 0xff;
    }
}

static void c9m_port_write(struct c9_model *m, uint16_t port, uint32_t value, unsigned bytes)
{
    if (bytes == 2 && (port == 0x3c4 || port == 0x3d4)) {   /* outw index/data pairs */
        c9m_port_write(m, port, value & 0xff, 1);
        c9m_port_write(m, (uint16_t)(port + 1), value >> 8 & 0xff, 1);
        return;
    }
    switch (port) {
    case 0x3c4: m->seq_index = (uint8_t)value; return;
    case 0x3c5: c9m_seq_write(m, (uint8_t)value); return;
    case 0x3c2: m->misc = (uint8_t)value; return;
    case 0x3d4: m->crtc_index = (uint8_t)value; return;
    case 0x3d5: m->cr[m->crtc_index] = (uint8_t)value; return;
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

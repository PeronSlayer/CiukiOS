/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 1: host fixture of the Linux v6.1.100 i915 port
 * (src/kernel/drivers/video/intel2d/i915). A model of the gen2/gen3 render command
 * streamer stands for the hardware behind the lease: MMIO registers, the GTT,
 * the physically addressed status page (HWS_PGA), the chipset write-buffer
 * flush (I830_HIC), the ring (START/HEAD/TAIL/CTL), MI_FLUSH,
 * MI_STORE_DWORD_INDEX, MI_USER_INTERRUPT, MI_BATCH_BUFFER_START/END and the
 * two blits the i830 CS-TLB workaround emits (COLOR_BLT, SRC_COPY_BLT).
 * Command encodings: Linux v6.1.100 gt/intel_gpu_commands.h; ring registers:
 * gt/intel_engine_regs.h; GTT and HIC: drivers/char/agp/intel-agp.h. The
 * model is the evidence boundary of round 1: it proves the port's command
 * sequence, ordering, publication and hand-back, not silicon behaviour. */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/intel2d/i915/i915_port.h"
#include "../../src/kernel/drivers/video/intel2d/intel2d.h"   /* the owner that hands over */

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define MMIO_BYTES 0x80000u
#define APERTURE (128u << 20)
#define ENTRIES (APERTURE / 4096u)
#define WINDOW_FIRST 0x6000u          /* GTT entry of the leased window (96 MiB) */
#define WINDOW_PAGES 160u             /* 640 KiB: ring, HWS, 256 KiB scratch, batches */
#define WINDOW_BUS 0x07a00000u
#define OWNER_PAGES INTEL_DMA_PAGES       /* the 2D owner's ring, HWS and scratch follow the window */
#define SCAN_BUS 0x00100000u              /* the firmware scanout behind GTT entries 0..0x1ff */
#define SCAN_BYTES (0x200u * 4096u)
#define MMIO_BUS 0xfeb80000u
#define GMADR_BUS 0xd8000000u
#define GTT_BUS 0xfeb00000u           /* gen3 GTTADR */
#define RING_BASE 0x2000u
#define R_TAIL (RING_BASE + 0x30)
#define R_HEAD (RING_BASE + 0x34)
#define R_START (RING_BASE + 0x38)
#define R_CTL (RING_BASE + 0x3c)
#define R_HWS_PGA 0x2080u
#define R_HWSTAM (RING_BASE + 0x98)
#define R_MI_MODE (RING_BASE + 0x9c)
#define R_HIC 0x70u
#define R_PGETBL 0x2020u
#define OWNER_HWS 0x07fff000u         /* the owner's own HWS_PGA value */
#define OWNER_HWSTAM 0xfffeu

struct blit { uint32_t op, dst, src, width, height, dpitch, spitch, color; };
struct model {
    uint16_t device, bridge;
    bool gen3;
    uint32_t regs[MMIO_BYTES / 4];
    uint32_t gtt[ENTRIES];
    uint8_t *window;                  /* the leased pages, then the 2D owner's 25 (4 KiB aligned) */
    uint8_t *scan;                    /* the scanout */
    uint64_t clock;
    bool hic_stuck, hang, lost;
    int hic_reads_left;
    unsigned wbinvd, clflush, hic_flushes;
    unsigned flushes_at_tail_check, wbinvd_at_tail_check;
    unsigned tail_writes, unpublished_tails, pte_writes, gtt_outside;
    unsigned batches, mi_flush, user_irq, stores;
    uint32_t batch_start[16];
    struct blit blits[32];
    unsigned nblits;
    unsigned allocs, frees;
    unsigned long relaxes;
    char lastlog[256];
    unsigned logs;
    const char *error;
};
static struct model M;

static uint8_t *bus_ptr(uint32_t bus, uint32_t bytes)
{
    if (bus >= SCAN_BUS && bus + (uint64_t)bytes <= SCAN_BUS + (uint64_t)SCAN_BYTES) return M.scan + (bus - SCAN_BUS);
    if (bus < WINDOW_BUS || bus + (uint64_t)bytes > WINDOW_BUS + (uint64_t)(WINDOW_PAGES + OWNER_PAGES) * 4096u) return NULL;
    return M.window + (bus - WINDOW_BUS);
}
static uint8_t *gpu_ptr(uint32_t gpu, uint32_t bytes)
{
    uint32_t e = gpu >> 12;
    if (e >= ENTRIES || !(M.gtt[e] & 1u)) return NULL;
    if (((gpu & 4095u) + bytes) > 4096u) {           /* contiguous pages only (identity window) */
        uint32_t last = (gpu + bytes - 1) >> 12;
        for (uint32_t i = e; i <= last; i++)
            if (!(M.gtt[i] & 1u) || (M.gtt[i] & ~4095u) != (M.gtt[e] & ~4095u) + (i - e) * 4096u) return NULL;
    }
    return bus_ptr((M.gtt[e] & ~4095u) + (gpu & 4095u), bytes);
}
static uint32_t rd32(uint32_t gpu) { uint8_t *p = gpu_ptr(gpu, 4); if (!p) { M.error = "gpu read fault"; return 0; } uint32_t v; memcpy(&v, p, 4); return v; }
static void hws_store(uint32_t offset, uint32_t v)
{
    uint8_t *p = bus_ptr((M.regs[R_HWS_PGA / 4] & ~4095u) + offset, 4);
    if (!p) { M.error = "HWS outside the window"; return; }
    memcpy(p, &v, 4);
    M.stores++;
}
static void blit_exec(const struct blit *b)
{
    if (M.nblits < 32) M.blits[M.nblits++] = *b;
    for (uint32_t y = 0; y < b->height; y++) {
        uint8_t *d = gpu_ptr(b->dst + y * b->dpitch, b->width);
        if (!d) { M.error = "blit destination fault"; return; }
        if (b->op == 0x40) for (uint32_t x = 0; x < b->width; x += 4) memcpy(d + x, &b->color, 4);
        else { uint8_t *s = gpu_ptr(b->src + y * b->spitch, b->width); if (!s) { M.error = "blit source fault"; return; } memmove(d, s, b->width); }
    }
}
/* Executes one command at *at (a GGTT address); returns its length in
 * dwords, 0 at MI_BATCH_BUFFER_END, -1 on an unknown command. */
static int exec_batch(uint32_t start);
static int command(uint32_t at, bool in_batch)
{
    uint32_t dw0 = rd32(at), type = dw0 >> 29;
    if (type == 0) {
        switch ((dw0 >> 23) & 0x3f) {
        case 0x00: return 1;                                           /* MI_NOOP */
        case 0x02: M.user_irq++; return 1;                             /* MI_USER_INTERRUPT */
        case 0x04: M.mi_flush++; return 1;                             /* MI_FLUSH */
        case 0x0a: return in_batch ? 0 : -1;                           /* MI_BATCH_BUFFER_END */
        case 0x21: hws_store(rd32(at + 4), rd32(at + 8)); return 3;    /* MI_STORE_DWORD_INDEX */
        case 0x31: {                                                   /* MI_BATCH_BUFFER_START */
            if (in_batch || !(dw0 & (2u << 6))) return -1;
            uint32_t a = rd32(at + 4);
            if (!(a & 1u)) { M.error = "secure batch"; return -1; }    /* non-secure expected */
            if (M.batches < 16) M.batch_start[M.batches] = a & ~3u;
            M.batches++;
            return exec_batch(a & ~3u) ? -1 : 2;
        }
        }
        return -1;
    }
    if (type == 2) {
        uint32_t op = (dw0 >> 22) & 0x7f;
        struct blit b = { .op = op };
        if (op == 0x40) { b.dpitch = rd32(at + 4) & 0xffff; uint32_t hw = rd32(at + 8); b.height = hw >> 16; b.width = hw & 0xffff; b.dst = rd32(at + 12); b.color = rd32(at + 16); blit_exec(&b); return 5; }
        if (op == 0x43) { b.dpitch = rd32(at + 4) & 0xffff; uint32_t hw = rd32(at + 8); b.height = hw >> 16; b.width = hw & 0xffff; b.dst = rd32(at + 12); b.spitch = rd32(at + 16); b.src = rd32(at + 20); blit_exec(&b); return 6; }
        /* The 2D owner's XY_COLOR_BLT (0x50) and XY_SRC_COPY_BLT (0x53),
         * 32 bpp: intel2d/engine.c fill/copy_packet. */
        if (op == 0x50 || op == 0x53) {
            uint32_t pitch = rd32(at + 4) & 0xffff, tl = rd32(at + 8), br = rd32(at + 12), base = rd32(at + 16);
            uint32_t x1 = tl & 0xffff, y1 = tl >> 16, x2 = br & 0xffff, y2 = br >> 16;
            b.op = op; b.dst = base + y1 * pitch + x1 * 4; b.dpitch = pitch; b.width = (x2 - x1) * 4; b.height = y2 - y1;
            if (op == 0x50) { b.op = 0x40; b.color = rd32(at + 20); blit_exec(&b); return 6; }
            uint32_t stl = rd32(at + 20); b.spitch = rd32(at + 24) & 0xffff;
            b.src = rd32(at + 28) + (stl >> 16) * b.spitch + (stl & 0xffff) * 4; b.op = 0x43;
            blit_exec(&b); return 8;
        }
    }
    return -1;
}
static int exec_batch(uint32_t start)
{
    for (uint32_t at = start, n = 0; n < 4096; n++) {
        int len = command(at, true);
        if (len == 0) return 0;
        if (len < 0) { M.error = "unknown batch command"; return -1; }
        at += (uint32_t)len * 4u;
    }
    M.error = "runaway batch"; return -1;
}
/* One step of the command streamer: everything between HEAD and TAIL. */
static void cs_step(void)
{
    uint32_t ctl = M.regs[R_CTL / 4];
    if (M.hang || !(ctl & 1u)) return;
    uint32_t size = (ctl & 0x1ff000u) + 4096u, start = M.regs[R_START / 4];
    uint32_t head = M.regs[R_HEAD / 4] & 0x1ffffcu, tail = M.regs[R_TAIL / 4] & 0x1ffff8u;
    while (head != tail && !M.error) {
        int len = command(start + head, false);
        if (len < 0) { if (!M.error) M.error = "unknown ring command"; break; }
        head = (head + (uint32_t)len * 4u) % size;
    }
    M.regs[R_HEAD / 4] = head;
}

/* ---- the lease ------------------------------------------------------------ */
static uint32_t mmio_read(void *ctx, uint32_t off, unsigned bytes)
{
    if (off >= MMIO_BYTES) { M.error = "mmio read beyond the BAR"; return 0; }
    if (off == R_HIC && (M.regs[R_HIC / 4] & (1u << 31)) && !M.hic_stuck && M.hic_reads_left-- <= 0) {
        M.regs[R_HIC / 4] &= ~(1u << 31);               /* the chipset completes the flush */
        M.hic_flushes++;
    }
    if (off == R_MI_MODE) {                              /* gen3: idle once stopped and empty */
        uint32_t v = M.regs[off / 4] & 0xffff;
        if ((v & (1u << 8)) && (M.regs[R_HEAD / 4] & 0x1ffffcu) == (M.regs[R_TAIL / 4] & 0x1ffff8u)) v |= 1u << 9;
        return v;
    }
    uint32_t v = M.regs[(off & ~3u) / 4] >> ((off & 3u) * 8);
    return bytes == 4 ? v : bytes == 2 ? (v & 0xffff) : (v & 0xff);
}
static void mmio_write(void *ctx, uint32_t off, uint32_t value, unsigned bytes)
{
    if (off >= MMIO_BYTES) { M.error = "mmio write beyond the BAR"; return; }
    if (off == R_TAIL && (value & 0x1ffff8u) != (M.regs[R_HEAD / 4] & 0x1ffffcu)) {
        M.tail_writes++;
        /* Publication rule: a completed chipset flush and a cache write-back
         * since the previous TAIL that started work (gen2 HIC). */
        if (!M.gen3 && (M.hic_flushes == M.flushes_at_tail_check || M.wbinvd == M.wbinvd_at_tail_check)) M.unpublished_tails++;
        M.flushes_at_tail_check = M.hic_flushes; M.wbinvd_at_tail_check = M.wbinvd;
    }
    if (off == R_HIC && (value & (1u << 31))) M.hic_reads_left = 2;
    if (off == R_MI_MODE) {                              /* masked register */
        uint32_t mask = value >> 16, v = M.regs[off / 4];
        M.regs[off / 4] = (v & ~mask) | (value & mask & 0xffff);
        return;
    }
    if (bytes == 2) M.regs[(off & ~3u) / 4] = (M.regs[(off & ~3u) / 4] & ~(0xffffu << ((off & 2u) * 8))) | ((value & 0xffff) << ((off & 2u) * 8));
    else M.regs[off / 4] = value;
}
static int pci_read(void *ctx, unsigned function, unsigned where, uint32_t *value, unsigned bytes)
{
    uint32_t v = 0;
    if (function == 1 && where == 0x52) v = 0x0030;      /* GMCH_CTRL: 128 MiB aperture (bit 0 clear) */
    if (function == 0 && where == 0x00) v = 0x8086u | ((uint32_t)M.device << 16);
    if (function == 1 && where == 0x00) v = 0x8086u | ((uint32_t)M.bridge << 16);
    *value = bytes == 4 ? v : bytes == 2 ? (v & 0xffff) : (v & 0xff);
    return 0;
}
static uint32_t pte_read(void *ctx, unsigned index) { return index < ENTRIES ? M.gtt[index] : 0; }
static void pte_write(void *ctx, unsigned index, uint32_t pte)
{
    if (index >= ENTRIES) { M.error = "pte beyond the table"; return; }
    if (index < WINDOW_FIRST || index >= WINDOW_FIRST + WINDOW_PAGES) M.gtt_outside++;
    M.gtt[index] = pte; M.pte_writes++;
}
static void wbinvd(void *ctx) { M.wbinvd++; }
static void clflush(void *ctx, void *address, unsigned long bytes) { M.clflush++; }
static uint64_t now_ns(void *ctx) { return M.clock; }
/* One wait step: 10 us of model time and the command streamer runs. A
 * wait that never ends is a test failure with a stack (ASan/UBSan report
 * the trap), never a hang. */
static void relax(void *ctx)
{
    M.clock += 10000; cs_step();
    if (++M.relaxes > 20000000u) { fprintf(stderr, "model: runaway wait\n"); __builtin_trap(); }
}
static void *xalloc(void *ctx, size_t bytes) { M.allocs++; return calloc(1, bytes); }
static void xfree(void *ctx, void *p) { M.frees++; free(p); }
static void xlog(void *ctx, const char *line) { snprintf(M.lastlog, sizeof(M.lastlog), "%s", line); M.logs++; if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "%s", line); }
static bool valid(void *ctx) { return !M.lost; }
static const struct i915_port_io IO = {
    .mmio_read = mmio_read, .mmio_write = mmio_write, .pci_read = pci_read, .pte_read = pte_read, .pte_write = pte_write,
    .wbinvd = wbinvd, .clflush = clflush, .now_ns = now_ns, .relax = relax, .alloc = xalloc, .free = xfree, .log = xlog,
    .valid = valid,
};

static void model_reset(uint16_t device, uint16_t bridge, bool gen3)
{
    uint8_t *w = M.window, *scan = M.scan;
    uint64_t clock = M.clock;                            /* time never runs backwards */
    memset(&M, 0, sizeof(M));
    M.window = w; M.scan = scan; M.clock = clock; memset(M.window, 0xa5, (WINDOW_PAGES + OWNER_PAGES) * 4096u);
    M.regs[0x2090 / 4] = 0x01ffffc0u;                    /* INSTDONE: idle */
    M.device = device; M.bridge = bridge; M.gen3 = gen3;
    M.regs[R_PGETBL / 4] = 0x1ff00001u;                  /* firmware-enabled GTT */
    M.regs[R_HWS_PGA / 4] = OWNER_HWS;
    M.regs[R_HWSTAM / 4] = OWNER_HWSTAM;
    for (unsigned i = 0; i < 0x200; i++) M.gtt[i] = SCAN_BUS + i * 4096u + 1u;   /* the firmware's scanout */
}
static struct i915_port_config config(uint16_t device, uint16_t bridge, bool gen3)
{
    return (struct i915_port_config){
        .pci_device = device, .bridge_device = bridge, .revision = 2,
        .mmio_bus = MMIO_BUS, .aperture_bus = GMADR_BUS, .aperture_bytes = APERTURE, .gtt_bus = gen3 ? GTT_BUS : 0,
        .gtt_first = WINDOW_FIRST, .gtt_count = WINDOW_PAGES, .pages_cpu = M.window, .pages_bus = WINDOW_BUS,
        .hws_pga = OWNER_HWS, .hwstam = OWNER_HWSTAM,
    };
}
/* gen3 GTT reads/writes go through the GTTADR map; the model keeps one
 * table for both generations. */

static void check_handback(void)
{
    for (unsigned i = 0; i < WINDOW_PAGES; i++) CHECK(M.gtt[WINDOW_FIRST + i] == 0);
    for (unsigned i = 0; i < 0x200; i++) CHECK(M.gtt[i] == SCAN_BUS + i * 4096u + 1u);
    CHECK(!(M.regs[R_CTL / 4] & 1u));
    CHECK(!(M.regs[R_HEAD / 4] & 0x1ffffcu) && !M.regs[R_TAIL / 4]);
    CHECK(M.regs[R_HWS_PGA / 4] == OWNER_HWS);
    CHECK((M.regs[R_HWSTAM / 4] & 0xffff) == OWNER_HWSTAM);
    CHECK(!M.gtt_outside);
    CHECK(M.allocs == M.frees);
}

/* A client batch: a 16x1 COLOR_BLT into its own page at +0x800, then END. */
static const struct i915_port_reloc SELF = { 12, 0x800 };   /* dword 3 = own address + 0x800 */
static unsigned batch_words(uint32_t *b, uint32_t self, uint32_t color)
{
    unsigned n = 0;
    b[n++] = (2u << 29) | (0x40u << 22) | (3u << 20) | 3u;
    b[n++] = (3u << 24) | (0xf0u << 16) | 64u;
    b[n++] = (1u << 16) | 64u;
    b[n++] = self;                                      /* relocated */
    b[n++] = color;
    b[n++] = 0x0a << 23;                                /* MI_BATCH_BUFFER_END */
    return n;
}

static void scenario_submit(uint16_t device, uint16_t bridge, bool i830_wa, const char *platform)
{
    model_reset(device, bridge, false);
    struct i915_port_config cfg = config(device, bridge, false);
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create %04x: %d (%s) %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e && p);
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    CHECK(st.graphics_ver == 2 && st.hws_physical && st.i830_cs_workaround == i830_wa);
    CHECK(!strcmp(st.platform, platform));
    CHECK(st.ring_bytes == 16384);
    CHECK(M.regs[R_CTL / 4] == ((16384u - 4096u) | 1u));                 /* RING_CTL_SIZE(16K) | RING_VALID */
    uint32_t ring = M.regs[R_START / 4];
    CHECK(ring >= WINDOW_FIRST * 4096u && ring < (WINDOW_FIRST + WINDOW_PAGES) * 4096u);
    uint32_t hws = M.regs[R_HWS_PGA / 4];
    CHECK(hws >= WINDOW_BUS && hws < WINDOW_BUS + WINDOW_PAGES * 4096u && !(hws & 4095u));
    CHECK((M.regs[R_HWSTAM / 4] & 0xffff) == (0xffffu & ~(1u << 1)));    /* set_hwstam: all but I915_USER_INTERRUPT */
    CHECK(!M.error && !M.gtt_outside);
    for (unsigned round = 0; round < 3; round++) {
        uint32_t words[16], seqno = 0, batch = 0;
        /* The batch's GPU address is known only after the object exists:
         * submit a probe word count, then patch through the model memory. */
        unsigned n = batch_words(words, 0, 0x5a5a0000u | round);
        bool pinned = round == 2;
        unsigned before_batches = M.batches, before_blits = M.nblits;
        /* Build the batch for the address the port will choose: the first
         * free window run; the port reports it after submission. */
        e = i915_port_submit(p, words, n, &SELF, 1, pinned, &seqno);
        CHECK(!e && seqno == round + 1);
        CHECK(!i915_port_batch_address(p, seqno, &batch));
        e = i915_port_wait(p, seqno, 100000000ull);
        if (e) fprintf(stderr, "wait %04x: %d (%s)\n", device, e, M.error ? M.error : "");
        CHECK(!e && !M.error);
        CHECK(M.batches == before_batches + 1);
        uint32_t executed = M.batch_start[before_batches];
        if (i830_wa && !pinned) {
            /* gen2_engine_cs.c i830_emit_bb_start: evict the TLB on the
             * scratch (COLOR_BLT 2 rows x 4 bytes, 0xdeadbeef), copy the
             * batch to the scratch (SRC_COPY_BLT, 4096-byte rows), execute
             * it there. */
            CHECK(M.nblits >= before_blits + 3);
            struct blit *evict = &M.blits[before_blits], *copy = &M.blits[before_blits + 1];
            CHECK(evict->op == 0x40 && evict->color == 0xdeadbeefu && evict->height == 2 && evict->width == 4 && evict->dpitch == 4096);
            CHECK(copy->op == 0x43 && copy->src == batch && copy->dst == evict->dst && copy->width == 4096 && copy->height == 1);
            CHECK(executed == evict->dst && executed != batch);
        } else if (i830_wa) {
            CHECK(M.blits[before_blits].op == 0x40 && M.blits[before_blits].color == 0xdeadbeefu);
            CHECK(executed == batch);                  /* I915_DISPATCH_PINNED: no copy */
        } else {
            CHECK(executed == batch);                  /* gen3_emit_bb_start */
        }
        /* The batch's own blit ran, at the relocated address. */
        struct blit *own = &M.blits[M.nblits - 1];
        CHECK(own->op == 0x40 && own->dst == batch + 0x800u && own->color == (0x5a5a0000u | round));
        uint32_t got; memcpy(&got, M.window + (batch - WINDOW_FIRST * 4096u) + 0x800u, 4);
        CHECK(got == (0x5a5a0000u | round));
    }
    i915_port_stats(p, &st);
    CHECK(st.requests == 3 && st.retired == 3 && st.faults == 0);
    CHECK(M.user_irq >= 3 && M.stores >= 3 * 24);                            /* gen3_emit_breadcrumb: 16 + 8 stores */
    CHECK(M.tail_writes == 3 && M.unpublished_tails == 0);
    /* Ring wrap: many requests through the 16 KiB ring. */
    for (unsigned i = 0; i < 64; i++) {
        uint32_t words[16], seqno = 0;
        unsigned n = batch_words(words, 0, i);
        CHECK(!i915_port_submit(p, words, n, &SELF, 1, false, &seqno));
        CHECK(!i915_port_wait(p, seqno, 100000000ull));
    }
    CHECK(!M.error && M.unpublished_tails == 0);
    i915_port_stats(p, &st);
    CHECK(st.requests == 67 && st.retired == 67 && st.pages_used < WINDOW_PAGES);
    CHECK(!i915_port_destroy(p));
    check_handback();
    printf("PASS i915 port %04x (%s): create/resume, %s, 67 requests, ring wrap, hand-back\n", device, platform,
           i830_wa ? "i830_emit_bb_start CS-TLB copy and pinned path" : "gen3_emit_bb_start");
}

static void scenario_faults(void)
{
    uint32_t words[16], seqno;
    unsigned n = batch_words(words, 0, 1);
    struct i915_port *p;
    /* A chipset flush that never completes: no request starts (the TAIL
     * write is refused), the destroy keeps everything. */
    model_reset(0x3582, 0x3580, false);
    struct i915_port_config cfg = config(0x3582, 0x3580, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    M.hic_stuck = true;
    unsigned tails = M.tail_writes;
    CHECK(i915_port_submit(p, words, n, &SELF, 1, false, &seqno) == -EIO);
    CHECK(M.tail_writes == tails && M.batches == 0);
    struct i915_port_stats st; i915_port_stats(p, &st);
    CHECK(st.faults && !strcmp(st.fault, "chipset_flush_unproven"));
    CHECK(i915_port_submit(p, words, n, &SELF, 1, false, &seqno) == -EIO);
    M.hic_stuck = false;
    /* The faulted port stops (the request never reached the hardware: the
     * engine is idle at the last TAIL it got), hands back, reports -EIO. */
    int e = i915_port_destroy(p);
    CHECK(e == -EIO);
    check_handback();
    printf("PASS i915 port fault: stuck HIC flush refused the TAIL write; unsubmitted request cancelled, hand-back, -EIO\n");
    /* A hung engine: the wait times out, the destroy refuses and keeps it. */
    model_reset(0x2562, 0x2560, false);
    cfg = config(0x2562, 0x2560, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    M.hang = true;
    CHECK(!i915_port_submit(p, words, n, &SELF, 1, false, &seqno));
    CHECK(i915_port_wait(p, seqno, 5000000ull) == -ETIME);
    CHECK(i915_port_destroy(p) == -EBUSY);
    CHECK(M.regs[R_CTL / 4] & 1u);                       /* nothing was torn down beneath it */
    M.hang = false;
    CHECK(!i915_port_wait(p, seqno, 100000000ull));
    CHECK(!i915_port_destroy(p));
    check_handback();
    printf("PASS i915 port fault: hung engine kept (destroy -EBUSY), recovered when it retired\n");
    /* A window entry already in use is refused before any write. */
    model_reset(0x3582, 0x3580, false);
    M.gtt[WINDOW_FIRST + 7] = WINDOW_BUS + 7 * 4096u + 1u;
    cfg = config(0x3582, 0x3580, false);
    CHECK(i915_port_create(&IO, &cfg, &p) == -EBUSY);
    if (M.pte_writes || M.allocs != M.frees) fprintf(stderr, "pte_writes=%u allocs=%u frees=%u\n", M.pte_writes, M.allocs, M.frees);
    CHECK(M.pte_writes == 0 && M.allocs == M.frees);
    /* Not a gen2/gen3 device of the upstream table. */
    model_reset(0x2a42, 0x2a40, false);
    cfg = config(0x2a42, 0x2a40, false);
    CHECK(i915_port_create(&IO, &cfg, &p) == -ENODEV);
    CHECK(M.pte_writes == 0 && M.allocs == M.frees);
    /* A window too small for the 256 KiB i830 scratch. */
    model_reset(0x3577, 0x3575, false);
    cfg = config(0x3577, 0x3575, false); cfg.gtt_count = 32;
    e = i915_port_create(&IO, &cfg, &p);
    CHECK(e == -ENOSPC);
    CHECK(M.allocs == M.frees);
    for (unsigned i = 0; i < WINDOW_PAGES; i++) CHECK(M.gtt[WINDOW_FIRST + i] == 0);
    /* The lease lost mid-flight: writes stop, the wait reports it. */
    model_reset(0x3582, 0x3580, false);
    cfg = config(0x3582, 0x3580, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    M.hang = true;
    CHECK(!i915_port_submit(p, words, n, &SELF, 1, false, &seqno));
    M.lost = true;
    unsigned writes = M.pte_writes;
    CHECK(i915_port_wait(p, seqno, 100000000ull) == -EIO);
    CHECK(i915_port_destroy(p) == -ENODEV);
    CHECK(!i915_port_abandon(p));
    CHECK(M.pte_writes == writes && M.allocs == M.frees);  /* nothing touched, everything freed */
    printf("PASS i915 port refusals: used window entry, non-gen2/3 device, small window, lost lease\n");
}

static void scenario_gen3(void)
{
    model_reset(0x2582, 0x2580, true);
    struct i915_port_config cfg = config(0x2582, 0x2580, true);
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create 2582: %d (%s) %s\n", e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    struct i915_port_stats st; i915_port_stats(p, &st);
    CHECK(st.graphics_ver == 3 && st.hws_physical && !st.i830_cs_workaround && !strcmp(st.platform, "I915G"));
    CHECK(M.regs[R_CTL / 4] == ((16384u - 4096u) | 1u));
    CHECK(!i915_port_destroy(p));
    CHECK(M.regs[R_MI_MODE / 4] & (1u << 8));            /* intel_engine_stop_cs: STOP_RING */
    check_handback();
    printf("PASS i915 port 2582 (I915G): create/resume and stop (STOP_RING, MODE_IDLE), hand-back\n");
}

/* The 2D owner's lease callbacks on the same model (drivers/video/intel2d
 * driver.c read_reg/write_reg/read_pte/write_pte/publish/status/now). */
static struct intel_io owner_io;
static uint32_t o_read(void *c, uint32_t reg) { return mmio_read(c, reg, 4); }
static void o_write(void *c, uint32_t reg, uint32_t v) { mmio_write(c, reg, v, 4); }
static uint32_t o_pte(void *c, unsigned i) { return pte_read(c, i); }
static void o_set_pte(void *c, unsigned i, uint32_t v) { pte_write(c, i, v); }
static uint64_t o_now(void *c) { return M.clock / 1000u; }        /* microseconds */
static int o_publish(void *c, const void *p, unsigned bytes, struct intel_wait *w)
{ M.wbinvd++; return intel_hic_flush(&owner_io, w, NULL, NULL); }
static uint32_t o_status(void *c, volatile uint32_t *p) { return *p; }
static void o_relax(void *c) { relax(c); }
static bool o_valid(void *c) { return !M.lost; }

static void scenario_handover(void)
{
    model_reset(0x3582, 0x3580, false);
    M.regs[R_HWS_PGA / 4] = 0x07000000u;                 /* firmware values the owner saves */
    static struct intel_engine engine;
    static uint32_t saved[WINDOW_PAGES];
    memset(&engine, 0, sizeof(engine));
    struct fb_device d = {.width = 64, .height = 16, .pitch = 256, .size = 4096, .phys = GMADR_BUS, .mapped = M.scan,
        .bpp = 32, .present = true, .handle = 1, .generation = 42, .red_size = 8, .red_pos = 16, .green_size = 8,
        .green_pos = 8, .blue_size = 8};
    owner_io = (struct intel_io){0, o_read, o_write, o_pte, o_set_pte, o_publish, o_status, o_now, o_relax, o_valid};
    CHECK(!intel_reserve(&engine, &d, &owner_io, (uint32_t *)(M.window + WINDOW_PAGES * 4096u),
                         WINDOW_BUS + WINDOW_PAGES * 4096u, ENTRIES, 0x3582));
    CHECK(!intel_engine_heap(&engine, WINDOW_BUS, WINDOW_PAGES, saved));
    CHECK(!intel_engine_start(&engine));
    CHECK(!intel_engine_selfcheck(&engine, o_now(0) + INTEL_WAIT_US));
    struct fb_rect r = {0, 0, 8, 4};
    CHECK(!engine.ops.fill_rect(&engine, &r, 0x00ff00ffu));
    uint32_t px; memcpy(&px, M.scan, 4); CHECK(px == 0x00ff00ffu);
    /* Hand-over: the 2D ring stops, everything it changed is put back. */
    struct intel_handover h;
    CHECK(!intel_engine_handover(&engine, &h));
    CHECK(h.heap_pages == WINDOW_PAGES && h.heap_physical == WINDOW_BUS && h.hws == 0x07000000u);
    CHECK(!(M.regs[R_CTL / 4] & 1u) && M.regs[R_HWS_PGA / 4] == 0x07000000u);
    struct i915_port_config cfg = config(0x3582, 0x3580, false);
    cfg.gtt_first = h.heap_gpu / 4096u; cfg.gtt_count = h.heap_pages; cfg.pages_cpu = M.window;
    cfg.pages_bus = h.heap_physical; cfg.hws_pga = h.hws; cfg.hwstam = h.hwstam;
    struct i915_port *p = NULL;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(engine.ops.fill_rect(&engine, &r, 0) != 0);     /* the 2D path refuses while handed */
    for (unsigned i = 0; i < 8; i++) {
        uint32_t words[16], seqno = 0, batch = 0;
        unsigned n = batch_words(words, 0, 0x77000000u | i);
        CHECK(!i915_port_submit(p, words, n, &SELF, 1, false, &seqno));
        CHECK(!i915_port_batch_address(p, seqno, &batch));
        CHECK(!i915_port_wait(p, seqno, 100000000ull));
        uint32_t got; memcpy(&got, M.window + (batch - cfg.gtt_first * 4096u) + 0x800u, 4);
        CHECK(got == (0x77000000u | i));
    }
    CHECK(!M.error && !M.unpublished_tails);
    CHECK(!i915_port_destroy(p));
    /* Take-back: the window, HWS_PGA and HWSTAM are as the owner left them;
     * the 2D ring starts again and passes its self-check. */
    CHECK(!intel_engine_takeback(&engine, o_now(0) + INTEL_WAIT_US));
    CHECK(engine.active && !engine.quarantined && !engine.handed);
    CHECK(!engine.ops.fill_rect(&engine, &r, 0x0000ff00u));
    memcpy(&px, M.scan, 4); CHECK(px == 0x0000ff00u);
    CHECK(!intel_engine_stop(&engine));
    for (unsigned i = 0; i < WINDOW_PAGES + OWNER_PAGES; i++) CHECK(M.gtt[h.heap_gpu / 4096u + i] == 0);
    CHECK(M.regs[R_HWS_PGA / 4] == 0x07000000u && !(M.regs[R_CTL / 4] & 1u));
    CHECK(!M.error && M.allocs == M.frees);
    printf("PASS i915 port hand-over: intel2d ring -> stop/restore -> port create, 8 batches, destroy -> take-back, 2D self-check and fill\n");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    M.window = aligned_alloc(4096, (WINDOW_PAGES + OWNER_PAGES) * 4096u);
    M.scan = aligned_alloc(4096, SCAN_BYTES);
    uint8_t *w = M.window, *scan = M.scan;
    scenario_submit(0x3577, 0x3575, true, "I830");
    scenario_submit(0x2562, 0x2560, true, "I845G");
    scenario_submit(0x3582, 0x3580, false, "I85X");
    scenario_submit(0x2572, 0x2570, false, "I865G");
    scenario_faults();
    scenario_gen3();
    scenario_handover();
    free(w); free(scan);
    printf("PASS i915 port: all scenarios\n");
    return 0;
}

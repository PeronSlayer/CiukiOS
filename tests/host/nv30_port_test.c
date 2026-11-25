/* SPDX-License-Identifier: MIT
 * fx-nv30 rounds 1-2: the unmodified Linux v6.1.100 nvkm/nvif units of the
 * NV30/NV40 port (src/kernel/drivers/video/nv2d/nouveau61), built for the
 * host by tests/host/test_nv30_port.py, driven on the NV40 and NV34 chips
 * of tests/host/nv40_gpu_model.h through the port seam (nv61.h).
 *
 * Round 2 adds the VBIOS, devinit, clock, GPIO, I2C, thermal, voltage,
 * MPEG and PM subdevices: the board shows a VBIOS image (built below from
 * the format the nvkm parsers read) through the PROM window, the owner's
 * PCI ROM copy or the platform shadow, and its VGA CRTC registers say the
 * board was POSTed.
 *
 * Expected values are computed here from the cited upstream lines, not
 * read back from nvkm's own structures. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "nv61.h"
#include "nv40_gpu_model.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct host {
    struct nv40gm g;
    long mallocs, pages;
    uint32_t next_bus;
    int verbose, errors_logged;
    uint32_t config_reads;
    char log[16384];        /* round 2: nvkm's log, for the VBIOS source and version lines */
    size_t log_bytes;
    const uint8_t *pci_rom, *platform_rom;   /* the owner's ROM copies (struct nv61_io rom) */
    size_t rom_bytes;
    unsigned rom_calls;
};

static void *h_alloc(void *c, size_t n) { struct host *h = c; h->mallocs++; return malloc(n); }
static void h_free(void *c, void *p) { struct host *h = c; if (p) h->mallocs--; free(p); }

static uint32_t h_read(void *c, int bar, uint32_t off)
{
    struct host *h = c;
    uint32_t v = 0;
    if (bar == 0) return nv40gm_read(&h->g, off);
    if (bar == 1 && off <= h->g.vram_bytes - 4) { memcpy(&v, h->g.vram + off, 4); return v; }
    if (bar == 2) return nv40gm_ri32(&h->g, off);
    nv40gm_fail(&h->g, "read on an unexpected BAR", (uint32_t)bar, off);
    return 0;
}

static void h_write(void *c, int bar, uint32_t off, uint32_t v)
{
    struct host *h = c;
    if (bar == 0) { nv40gm_write(&h->g, off, v); return; }
    if (bar == 1 && off <= h->g.vram_bytes - 4) { memcpy(h->g.vram + off, &v, 4); return; }
    if (bar == 2) { nv40gm_wi32(&h->g, off, v); return; }
    nv40gm_fail(&h->g, "write on an unexpected BAR", (uint32_t)bar, off);
}

static uint16_t h_read16(void *c, int bar, uint32_t off) { return (uint16_t)(h_read(c, bar, off & ~3u) >> ((off & 2) * 8)); }
static uint8_t h_read8(void *c, int bar, uint32_t off)
{
    struct host *h = c;
    uint8_t v;
    if (bar == 0 && nv40gm_read8(&h->g, off, &v))   /* VGA index/data ports */
        return v;
    return (uint8_t)(h_read(c, bar, off & ~3u) >> ((off & 3) * 8));
}
static void h_write16(void *c, int bar, uint32_t off, uint16_t v)
{
    uint32_t w = h_read(c, bar, off & ~3u), s = (off & 2) * 8;
    h_write(c, bar, off & ~3u, (w & ~(0xffffu << s)) | (uint32_t)v << s);
}
static void h_write8(void *c, int bar, uint32_t off, uint8_t v)
{
    struct host *h = c;
    if (bar == 0 && nv40gm_write8(&h->g, off, v))
        return;
    uint32_t w = h_read(c, bar, off & ~3u), s = (off & 3) * 8;
    h_write(c, bar, off & ~3u, (w & ~(0xffu << s)) | (uint32_t)v << s);
}

/* PCI configuration of a GeForce 6800 Ultra (10de:0040) on AGP: status bit
 * 4 (capability list), capability pointer 0x44, AGP capability (id 2). */
static int h_config_read(void *c, int where, uint32_t *val, int bytes)
{
    struct host *h = c;
    uint32_t dw = 0;
    h->config_reads++;
    switch (where & ~3) {
    case 0x00: dw = 0x004010de; break;
    case 0x04: dw = 0x02b00007; break;
    case 0x08: dw = 0x030000a1; break;
    case 0x2c: dw = 0x00000000; break;
    case 0x34: dw = 0x00000044; break;
    case 0x44: dw = 0x00300002; break;
    default: dw = 0; break;
    }
    *val = bytes == 4 ? dw : bytes == 2 ? (dw >> ((where & 2) * 8)) & 0xffff : (dw >> ((where & 3) * 8)) & 0xff;
    return 0;
}
static int h_config_write(void *c, int where, uint32_t val, int bytes) { (void)c; (void)where; (void)val; (void)bytes; return 0; }
static uint64_t h_now(void *c) { struct host *h = c; h->g.now_ns += 1000; return h->g.now_ns; }
static void h_delay(void *c, unsigned us) { struct host *h = c; h->g.now_ns += (uint64_t)us * 1000; }
static void *h_dma_alloc(void *c, uint32_t *bus)
{
    struct host *h = c;
    void *p = aligned_alloc(4096, 4096);
    if (!p) return NULL;
    h->pages++;
    *bus = 0x10000000u + h->next_bus;
    h->next_bus += 4096;
    return p;
}
static void h_dma_free(void *c, void *p, uint32_t bus) { struct host *h = c; (void)bus; if (p) h->pages--; free(p); }
static int h_bus_master(void *c, int on) { (void)c; (void)on; return 0; }
static void h_log(void *c, const char *text)
{
    struct host *h = c;
    if (strstr(text, "error") || strstr(text, "fail") || strstr(text, "WARNING") || strstr(text, "BUG"))
        h->errors_logged++;
    if (h->verbose || strstr(text, "WARNING") || strstr(text, "BUG"))
        printf("    log: %s\n", text);
    size_t n = strlen(text);
    if (h->log_bytes + n + 1 < sizeof(h->log)) {
        memcpy(h->log + h->log_bytes, text, n);
        h->log_bytes += n;
        h->log[h->log_bytes++] = '\n';
        h->log[h->log_bytes] = 0;
    }
}

/* The owner's copies of the board's ROM (nv61.h rom): platform 0 the PCI
 * expansion ROM, 1 the legacy 0xC0000 shadow. */
static const void *h_rom(void *c, int platform, size_t *bytes)
{
    struct host *h = c;
    const uint8_t *rom = platform ? h->platform_rom : h->pci_rom;
    h->rom_calls++;
    *bytes = rom ? h->rom_bytes : 0;
    return rom;
}

/* A VBIOS image in the layout the nvkm parsers read: PCI expansion ROM
 * header 0x55aa (bios/image.c nvbios_imagen), PCIR structure at the
 * offset in bytes 0x18-0x19 (bios/pcir.c: signature, vendor/device,
 * header length at +0x0a, class code, image length in 512-byte units at
 * +0x10, code type 0 at +0x14, last-image bit 7 at +0x15), no NPDE at the
 * next 16-byte boundary (bios/npde.c), a BIT table ("\xff\xb8BIT",
 * bios/base.c) whose header gives the entry size at +9 and count at +10
 * with entries from +12 (bios/bit.c: id, version, 16-bit length, 16-bit
 * offset), one 'i' entry holding the version bytes micro, minor, chip,
 * major, patch (bios/base.c), no DCB pointer at 0x36, and a byte sum of
 * zero (bios/shadow.c shadow_image: checksum). */
#define VBIOS_BYTES 4096u
static void vbios_build(uint8_t *rom, uint16_t device, const uint8_t version[5])
{
    memset(rom, 0, VBIOS_BYTES);
    rom[0] = 0x55; rom[1] = 0xaa; rom[2] = VBIOS_BYTES / 512;
    rom[0x18] = 0x40; rom[0x19] = 0x00;
    uint8_t *pcir = rom + 0x40;
    memcpy(pcir, "PCIR", 4);
    pcir[4] = 0xde; pcir[5] = 0x10;
    pcir[6] = (uint8_t)device; pcir[7] = (uint8_t)(device >> 8);
    pcir[0x0a] = 0x18; pcir[0x0c] = 0x00;
    pcir[0x0d] = 0x00; pcir[0x0e] = 0x00; pcir[0x0f] = 0x03;   /* class 03 00 00: VGA */
    pcir[0x10] = VBIOS_BYTES / 512; pcir[0x14] = 0x00; pcir[0x15] = 0x80;
    uint8_t *bit = rom + 0x100;
    memcpy(bit, "\xff\xb8" "BIT", 5);
    bit[6] = 0x01; bit[7] = 0x0c; bit[8] = 0x06; bit[9] = 6; bit[10] = 1;
    bit[12] = 'i'; bit[13] = 0; bit[14] = 0x10; bit[15] = 0; bit[16] = 0x00; bit[17] = 0x02;
    rom[0x200] = version[3]; rom[0x201] = version[2]; rom[0x202] = version[1]; rom[0x203] = version[0];
    rom[0x204] = version[4];
    uint8_t sum = 0;
    for (unsigned i = 0; i < VBIOS_BYTES - 1; i++)
        sum = (uint8_t)(sum + rom[i]);
    rom[VBIOS_BYTES - 1] = (uint8_t)-sum;
}

static struct nv61_io make_io(struct host *h)
{
    struct nv61_io io = {0};
    io.ctx = h;
    io.alloc = h_alloc; io.free = h_free;
    io.read = h_read; io.write = h_write; io.read16 = h_read16; io.write16 = h_write16;
    io.read8 = h_read8; io.write8 = h_write8;
    io.config_read = h_config_read; io.config_write = h_config_write;
    io.now_ns = h_now; io.delay_us = h_delay;
    io.dma_alloc = h_dma_alloc; io.dma_free = h_dma_free;
    io.bus_master = h_bus_master; io.log = h_log;
    io.rom = h_rom;
    return io;
}

#define VRAM (64u << 20)
static void *cookies;

static struct nv61_config make_config(void)
{
    struct nv61_config cfg = {0};
    cfg.vendor = 0x10de; cfg.device = 0x0040; cfg.subsystem_vendor = 0x10de; cfg.subsystem_device = 0x0000;
    cfg.revision = 0xa1; cfg.bus = 1; cfg.devfn = 0; cfg.agp = 1;
    cfg.bar_bus[0] = 0xd0000000u; cfg.bar_bytes[0] = NV40GM_BAR0_BYTES;     /* registers */
    cfg.bar_bus[1] = 0xc0000000u; cfg.bar_bytes[1] = VRAM;                  /* VRAM aperture */
    cfg.bar_bus[2] = 0xd1000000u; cfg.bar_bytes[2] = NV40GM_BAR2_BYTES;     /* RAMIN aperture */
    cfg.irq = 11;
    cfg.cookie_base = (uintptr_t)cookies;
    cfg.cookie_bytes = 96u << 20;
    return cfg;
}

static void test_refusals(void)
{
    static const uint32_t foreign[] = { 0x025000a1, 0x20004000, 0x20104000, 0x050000a2, 0xffffffffu };
    unsigned i;
    for (i = 0; i < sizeof(foreign) / sizeof(foreign[0]); i++) {
        struct host h = {0};
        struct nv61_io io;
        struct nv61_config cfg = make_config();
        struct nv61 *nv = (struct nv61 *)1;
        int ret;
        CHECK(nv40gm_init(&h.g, foreign[i], VRAM) == 0, "model");
        io = make_io(&h);
        ret = nv61_create(&io, &cfg, &nv);
        CHECK(ret == -19 && nv == NULL, "boot0 %08x: nv61_create = %d, want -ENODEV", foreign[i], ret);
        CHECK(h.g.reads == 1 && h.g.writes == 0 && h.config_reads == 0,
              "boot0 %08x: %u reads, %u writes, %u config reads before refusal (want 1/0/0)",
              foreign[i], h.g.reads, h.g.writes, h.config_reads);
        CHECK(h.mallocs == 0, "boot0 %08x: %ld allocations left", foreign[i], h.mallocs);
        nv40gm_free(&h.g);
    }
    printf("refusal: NV25, NV04, NV05, NV50 and a lost device are left to their owners before any write %s\n",
           failures ? "FAIL" : "PASS");
}

static uint32_t bits_of(uint32_t v) { uint32_t n = 0; while (v) { n += v & 1; v >>= 1; } return n; }

static int ramht_find(struct nv40gm *g, int chid, uint32_t handle, uint32_t *inst, uint32_t *engine)
{
    return nv40gm_ramht(g, chid, handle, inst, engine);
}

/* Per-chip expectations, each from the cited upstream lines. */
struct chip {
    const char *name;
    uint32_t boot0;
    uint16_t pci_device;
    uint32_t chipset, card_type, family;   /* engine/device/base.c, engine/device/user.c:135-150 */
    uint32_t reserved;                     /* instmem RAMIN reservation */
    uint32_t chan_class, user_base, user_stride;
    uint32_t ramht_reg, ramro_reg, ramfc_reg, ramfc_reg_value, ramfc_base, ramfc_size;
    uint32_t fetch;                        /* RAMFC DMA_FETCH word at creation */
    uint32_t fetch_offset;
    uint32_t cls3d, foreign3d;
    const char *const *excluded;
    unsigned nexcluded;
    uint8_t bios_version[5];               /* round 2: written into the VBIOS image */
    int32_t clk_core, clk_shader, clk_mem;  /* round 2: kHz from the POSTed PLLs, or -errno */
    int32_t temperature;
};

/* Round 2 compiles every NV30/NV40 chip-table unit but the display (round 4). */
static const char *const nv40_excluded[] = { "nv04_disp_new" };
static const char *const nv34_excluded[] = { "nv04_disp_new" };

/* Where the VBIOS comes from (bios/shadow.c nvbios_shadow order: PROM
 * first; PCIROM and PLATFORM only when nothing scored). */
enum rom_source { ROM_PROM, ROM_PCI, ROM_PLATFORM };
static const char *const rom_source_name[] = { "PROM", "PCIROM", "PLATFORM" };

static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

/* Round 3: a first rendered triangle through nvkm on the NV40/NV34 models.
 * The channel nvkm created and the 3D object bound on it (above) receive a
 * frame in the NV04 DMA format: render target and viewport state, a clear,
 * the vertex program "MOV o[HPOS], v0; MOV o[COL0], v1" in each chip's
 * encoding (the instruction words upstream emits: NV30 from nvfx_vertprog.c
 * as traced from the Mesa 21.3.9 driver on the NV34 fixture, NV40 from
 * nv30_transfer.c:91-100 and the same trace), the fragment program
 * "MOV H0, f[COL0]; END" (nvfx_fragprog.c encoding, nvfx_shader.h:177-249)
 * in VRAM, and three inline vertices (VERTEX_DATA) in clip space. The model
 * decodes nothing nvkm prepared from nvkm's structures: the DMA objects are
 * found through RAMHT and read from instance memory. */
static void triangle(struct host *h, const struct chip *c, struct nv61_chan *chan, int chid)
{
    int curie = c->cls3d >= 0x4097;
    struct gr3d *gr = calloc(1, sizeof(*gr));
    struct nv40gm_gr3d_ctx gx = {&h->g, chid};
    CHECK(gr != NULL, "%s: gr3d", c->name);
    gr3d_init(gr, curie, &gx, nv40gm_gr3d_dma);
    h->g.gr3d = gr;
    h->g.gr3d_chid = chid;
    const uint32_t fp[4] = {0x01003e81, 0x1c9dc801, 0x0001c800, 0x0001c800};
    memcpy(h->g.vram + 0x100000, fp, sizeof(fp));
    memset(h->g.vram + 0x200000, 0, 64 * 256);
    const uint32_t vp30[2][4] = {{0x001f38d8, 0x0080001b, 0x0836106c, 0x2000f800},
                                 {0x001f38d8, 0x0080021b, 0x0836106c, 0x2000f80d}};
    const uint32_t vp40[2][4] = {{0x401f9c6c, 0x0040000d, 0x8106c083, 0x6041ff80},
                                 {0x401f9c6c, 0x0040010d, 0x8106c083, 0x6041ef85}};
    const float pos[3][2] = {{-0.75f, -0.75f}, {0.75f, -0.75f}, {0.0f, 0.75f}};
    uint32_t w[200], n = 0;
#define M(mthd, cnt) (w[n++] = (uint32_t)(cnt) << 18 | 7u << 13 | (mthd))
    M(0x0000, 1); w[n++] = 0xbeef3097;
    M(0x0184, 1); w[n++] = 0xbeef0201;            /* DMA_TEXTURE0: the VRAM ctxdma (fragment program) */
    M(0x0194, 1); w[n++] = 0xbeef0201;            /* DMA_COLOR0 */
    M(0x0200, 3); w[n++] = 64u << 16; w[n++] = 64u << 16; w[n++] = 0x148; /* RT 64x64 linear A8R8G8B8 */
    M(0x020c, 1); w[n++] = curie ? 256u : 256u << 16 | 256u;
    M(0x0210, 1); w[n++] = 0x200000;
    M(0x0220, 1); w[n++] = 1;
    M(0x0a20, 8); w[n++] = fbits(32); w[n++] = fbits(32); w[n++] = fbits(0.5f); w[n++] = 0;
    w[n++] = fbits(32); w[n++] = fbits(-32); w[n++] = fbits(0.5f); w[n++] = 0;
    M(0x0a00, 2); w[n++] = 64u << 16; w[n++] = 64u << 16;
    M(0x08c0, 2); w[n++] = 4096u << 16; w[n++] = 4096u << 16;
    M(0x0324, 1); w[n++] = 0x01010101;
    M(0x1d90, 1); w[n++] = 0xff0080ffu;
    M(0x1d94, 1); w[n++] = 0xf0;
    M(0x1e9c, 1); w[n++] = 0;
    for (int i = 0; i < 2; i++) {
        M(0x0b80, 4);
        for (int k = 0; k < 4; k++)
            w[n++] = curie ? vp40[i][k] : vp30[i][k];
    }
    M(0x1ea0, 1); w[n++] = 0;
    if (curie) {
        M(0x1ff0, 2); w[n++] = 3; w[n++] = 1;     /* VP_ATTRIB_EN v0 v1, VP_RESULT_EN COL0 */
    }
    M(0x08e4, 1); w[n++] = 0x100000 | 1;          /* FP_ACTIVE_PROGRAM, DMA0 */
    M(0x1740, 16);
    for (int i = 0; i < 16; i++)
        w[n++] = i < 2 ? 0x42u : 0x02u;           /* VTXFMT: v0, v1 4 x V32_FLOAT */
    M(0x1808, 1); w[n++] = 5;
    w[n++] = 0x40000000u | 24u << 18 | 7u << 13 | 0x1818;
    for (int v = 0; v < 3; v++) {
        w[n++] = fbits(pos[v][0]); w[n++] = fbits(pos[v][1]); w[n++] = 0; w[n++] = fbits(1);
        for (int k = 0; k < 4; k++)
            w[n++] = fbits(k == v || k == 3 ? 1.0f : 0.0f);
    }
    M(0x1808, 1); w[n++] = 0;
#undef M
    uint32_t get0 = nv61_chan_get(chan);
    CHECK(nv61_chan_emit(chan, w, n) == 0 && nv61_chan_kick(chan) == 0, "%s: triangle submission", c->name);
    CHECK(nv61_chan_get(chan) == get0 + n * 4, "%s: GET %u, want %u (%s)", c->name, nv61_chan_get(chan), get0 + n * 4,
          h->g.error);
    CHECK(!gr->error[0] && gr->clears == 1 && gr->triangles == 1 && gr->vertices == 3, "%s: model %s (%u clears, %u triangles)",
          c->name, gr->error, gr->clears, gr->triangles);
    static const double vx[3] = {8, 56, 32}, vy[3] = {56, 56, 8};
    unsigned covered = 0;
    for (uint32_t y = 0; y < 64; y++)
        for (uint32_t x = 0; x < 64; x++) {
            double px = x + 0.5, py = y + 0.5, b[3];
            double area = (vx[1] - vx[0]) * (vy[2] - vy[0]) - (vx[2] - vx[0]) * (vy[1] - vy[0]);
            b[0] = ((vx[1] - px) * (vy[2] - py) - (vx[2] - px) * (vy[1] - py)) / area;
            b[1] = ((vx[2] - px) * (vy[0] - py) - (vx[0] - px) * (vy[2] - py)) / area;
            b[2] = 1.0 - b[0] - b[1];
            double mn = b[0] < b[1] ? (b[0] < b[2] ? b[0] : b[2]) : (b[1] < b[2] ? b[1] : b[2]);
            uint32_t v;
            memcpy(&v, h->g.vram + 0x200000 + y * 256 + x * 4, 4);
            if (mn < 0) {
                CHECK((v & 0xffffff) == 0x0080ff, "%s: pixel (%u,%u) = %08x outside", c->name, x, y, v);
                continue;
            }
            covered++;
            for (int ch = 0; ch < 3; ch++) {
                int got = (int)((v >> (16 - 8 * ch)) & 0xff), want = (int)(b[ch] * 255.0 + 0.5);
                CHECK(got - want <= 1 && want - got <= 1, "%s: pixel (%u,%u) = %08x channel %d want %d", c->name, x,
                      y, v, ch, want);
            }
        }
    CHECK(covered == 1152 && gr->pixels == 1152, "%s: %u pixels covered, model wrote %u", c->name, covered, gr->pixels);
    h->g.gr3d = NULL;
    free(gr);
}

static void test_chip(const struct chip *c, enum rom_source source)
{
    static uint8_t rom[VBIOS_BYTES];
    struct host h = {0};
    struct nv61_io io;
    struct nv61_config cfg = make_config();
    struct nv61 *nv = NULL;
    struct nv61_stats st;
    struct nv61_chan *chan = NULL;
    struct nv61_chan_info ci;
    uint32_t inst, engine, ramfc, grctx, push_inst, i, first, n;
    int ret, section = failures;

    h.verbose = getenv("NV30_VERBOSE") != NULL;
    cfg.device = c->pci_device;
    cfg.revision = (uint8_t)c->boot0;
    if (c->chipset < 0x40) {
        cfg.bar_bus[2] = 0; cfg.bar_bytes[2] = 0;   /* NV3x: no RAMIN BAR, PRAMIN in BAR0 */
    }
    CHECK(nv40gm_init(&h.g, c->boot0, VRAM) == 0, "model");
    /* Round 2: the board as the system BIOS left it. The VBIOS image is
     * visible through one source; the VGA CRTC holds the 80x25 text mode
     * (CR06 horizontal total 0x5f: devinit/nv04.c nv04_devinit_preinit
     * reads a non-zero total as "POSTed"), head 0 owns VGA (CR44 0,
     * engine/disp/vga.c nvkm_rdvgaowner). NV40 PLLs (clk/nv40.c): both
     * core and shader on source 3 (0xc040 = 0x33), the two-coefficient
     * PLL at 0x4000 enabled with N1/M1 = 0x94/0x0a, the memory PLL at
     * 0x4020 with 0xcb/0x0a, P = 0: 27000 kHz * N1 / M1. */
    vbios_build(rom, c->pci_device, c->bios_version);
    h.rom_bytes = VBIOS_BYTES;
    if (source == ROM_PROM) {
        h.g.prom = rom;
        h.g.prom_bytes = VBIOS_BYTES;
    } else if (source == ROM_PCI) {
        h.pci_rom = rom;
    } else {
        h.platform_rom = rom;
    }
    h.g.vga[0][0][0x06] = 0x5f;
    h.g.vga[0][0][0x44] = 0x00;
    h.g.regs[0x00c040 / 4] = 0x00000033;
    h.g.regs[0x004000 / 4] = 0x80000000; h.g.regs[0x004004 / 4] = 0x0000940a;
    h.g.regs[0x004020 / 4] = 0x80000000; h.g.regs[0x004024 / 4] = 0x0000cb0a;
    cfg.dbg = "bios=debug";
    io = make_io(&h);
    ret = nv61_create(&io, &cfg, &nv);
    CHECK(ret == 0 && nv, "%s (%s): nv61_create = %d", c->name, rom_source_name[source], ret);
    if (!nv) { nv40gm_free(&h.g); return; }
    nv61_get_stats(nv, &st);
    CHECK(st.chipset == c->chipset && st.chiprev == (c->boot0 & 0xff) && st.card_type == c->card_type,
          "%s: chipset %02x rev %02x type %02x", c->name, st.chipset, st.chiprev, st.card_type);
    CHECK(st.family == c->family, "%s: family %u, want %u", c->name, st.family, c->family);
    CHECK(st.ram_size == VRAM, "%s: ram_size %llu", c->name, (unsigned long long)st.ram_size);
    CHECK(st.ram_user == VRAM - c->reserved, "%s: ram_user %llx, want %x", c->name, (unsigned long long)st.ram_user,
          VRAM - c->reserved);
    CHECK(st.channels_max == 32, "%s: fifo channels %u", c->name, st.channels_max);
    {
        /* Round 2: the VBIOS (bios/shadow.c, bios/base.c), clocks, thermal. */
        char want[64];
        snprintf(want, sizeof(want), "using image from %s", rom_source_name[source]);
        CHECK(strstr(h.log, want) != NULL, "%s: nvkm did not take the VBIOS from %s", c->name, rom_source_name[source]);
        snprintf(want, sizeof(want), "bios: version %02x.%02x.%02x.%02x.%02x", c->bios_version[0], c->bios_version[1],
                 c->bios_version[2], c->bios_version[3], c->bios_version[4]);
        CHECK(strstr(h.log, want) != NULL, "%s: no '%s' in nvkm's log", c->name, want);
        CHECK(!memcmp(st.bios_version, c->bios_version, 5), "%s: VBIOS version %02x.%02x.%02x.%02x.%02x", c->name,
              st.bios_version[0], st.bios_version[1], st.bios_version[2], st.bios_version[3], st.bios_version[4]);
        CHECK(!strstr(h.log, "adaptor not initialised"), "%s: devinit took the POSTed board for an un-POSTed one",
              c->name);
        CHECK(source == ROM_PROM ? h.g.prom_reads > 0 : h.rom_calls > 0, "%s: the %s source was never read", c->name,
              rom_source_name[source]);
        CHECK(st.clk_core_khz == c->clk_core && st.clk_shader_khz == c->clk_shader && st.clk_mem_khz == c->clk_mem,
              "%s: clocks core %d shader %d memory %d kHz", c->name, st.clk_core_khz, st.clk_shader_khz,
              st.clk_mem_khz);
        CHECK(st.temperature == c->temperature, "%s: temperature %d", c->name, st.temperature);
        printf("%s round-2 subdevices (VBIOS from %s): version %02x.%02x.%02x.%02x.%02x, POSTed board kept, clocks "
               "core %d / shader %d / memory %d kHz, temperature %d, %u I2C adapters %s\n",
               c->name, rom_source_name[source], st.bios_version[0], st.bios_version[1], st.bios_version[2],
               st.bios_version[3], st.bios_version[4], st.clk_core_khz, st.clk_shader_khz, st.clk_mem_khz,
               st.temperature, st.i2c_adapters, failures == section ? "PASS" : "FAIL");
    }
    {
        unsigned k, total = 0;
        const char *name;
        for (k = 0; (name = nv61_excluded_name(nv, k)); k++) {
            unsigned j, ok = 0;
            total++;
            for (j = 0; j < c->nexcluded; j++)
                ok |= !strcmp(c->excluded[j], name);
            CHECK(ok, "%s: unexpected excluded entry point reached: %s", c->name, name);
        }
        CHECK(total == c->nexcluded && st.excluded_calls == c->nexcluded,
              "%s: %u excluded entry points / %u calls (want the %u deferred chip-table units)", c->name, total,
              st.excluded_calls, c->nexcluded);
    }
    CHECK(st.warnings == 0 && st.bugs == 0 && st.lock_faults == 0, "%s: warnings %llu bugs %llu lock faults %llu",
          c->name, (unsigned long long)st.warnings, (unsigned long long)st.bugs, (unsigned long long)st.lock_faults);
    /* nvkm initialises FIFO and PGRAPH on first use (core/engine.c
     * nvkm_engine_ref): nothing of either is programmed yet. */
    CHECK(h.g.regs[0x2210 / 4] == 0 && h.g.ucode_words == 0 && h.g.regs[0x400780 / 4] == 0,
          "%s: FIFO/PGRAPH programmed before first use", c->name);
    printf("%s bring-up: unmodified nvkm device/MC/timer/bus/PCI/FB/instmem/MMU via nvif, ram_user %llu KiB, "
           "%u deferred units reported absent %s\n", c->name, (unsigned long long)st.ram_user / 1024, c->nexcluded,
           failures == section ? "PASS" : "FAIL");
    section = failures;

    /* The channel of nouveau_channel_dma/nouveau_channel_init. */
    ret = nv61_chan_new(nv, 0xbeef0201, 0xbeef0202, &chan);
    CHECK(ret == 0 && chan, "%s: nv61_chan_new = %d", c->name, ret);
    if (!chan) goto out;
    nv61_chan_info(chan, &ci);
    CHECK(ci.chid == 0 && ci.oclass == c->chan_class, "%s: chid %d class %04x", c->name, ci.chid, ci.oclass);
    CHECK(ci.push_addr == st.ram_user - 0x10000, "%s: push buffer at %llx", c->name, (unsigned long long)ci.push_addr);
    CHECK(h.g.regs[0x2210 / 4] == c->ramht_reg, "%s: RAMHT %08x", c->name, h.g.regs[0x2210 / 4]);
    CHECK(h.g.regs[0x2218 / 4] == c->ramro_reg, "%s: RAMRO %08x", c->name, h.g.regs[0x2218 / 4]);
    CHECK(h.g.regs[c->ramfc_reg / 4] == c->ramfc_reg_value, "%s: RAMFC register %08x", c->name, h.g.regs[c->ramfc_reg / 4]);
    CHECK(h.g.regs[0x2500 / 4] == 1 && h.g.regs[0x3200 / 4] == 1 && h.g.regs[0x3250 / 4] == 1,
          "%s: PFIFO caches/push/pull not enabled", c->name);
    CHECK(h.g.regs[0x200 / 4] == 0xffffffffu, "%s: PMC_ENABLE %08x (mc/nv04.c:68)", c->name, h.g.regs[0x200 / 4]);
    ramfc = c->ramfc_base + c->ramfc_size * (uint32_t)ci.chid;
    CHECK(nv40gm_ri32(&h.g, ramfc + 0x00) == ci.push_addr && nv40gm_ri32(&h.g, ramfc + 0x04) == ci.push_addr,
          "%s: RAMFC PUT/GET %08x %08x", c->name, nv40gm_ri32(&h.g, ramfc), nv40gm_ri32(&h.g, ramfc + 4));
    CHECK(nv40gm_ri32(&h.g, ramfc + c->fetch_offset) == c->fetch, "%s: RAMFC DMA_FETCH %08x", c->name,
          nv40gm_ri32(&h.g, ramfc + c->fetch_offset));
    if (c->chipset >= 0x40)
        CHECK(nv40gm_ri32(&h.g, ramfc + 0x3c) == 0x0001ffffu, "%s: RAMFC timeslice %08x", c->name,
              nv40gm_ri32(&h.g, ramfc + 0x3c));
    push_inst = (nv40gm_ri32(&h.g, ramfc + 0x0c) & (c->chipset >= 0x40 ? ~0u : 0xffffu)) << 4;
    /* engine/dma/usernv04.c:83-88,104-127: NV_DMA_FROM_MEMORY (2) | VRAM (0x3000),
     * limit ram_user - 1, RDWR (2) | offset 0 */
    CHECK(nv40gm_ri32(&h.g, push_inst + 0) == 0x00003002u && nv40gm_ri32(&h.g, push_inst + 4) == st.ram_user - 1 &&
          nv40gm_ri32(&h.g, push_inst + 8) == 0x00000002u && nv40gm_ri32(&h.g, push_inst + 12) == 0x00000002u,
          "%s: push ctxdma %08x %08x %08x %08x", c->name, nv40gm_ri32(&h.g, push_inst), nv40gm_ri32(&h.g, push_inst + 4),
          nv40gm_ri32(&h.g, push_inst + 8), nv40gm_ri32(&h.g, push_inst + 12));
    CHECK(h.g.regs[0x2504 / 4] & 1u, "%s: PFIFO_MODE %08x: channel 0 not in DMA mode", c->name, h.g.regs[0x2504 / 4]);
    CHECK(ramht_find(&h.g, 0, 0xbeef0201, &inst, &engine) == 0 && engine == 0 &&
          nv40gm_ri32(&h.g, inst) == 0x0000303du, "%s: VRAM ctxdma 0xbeef0201 in RAMHT", c->name);
    CHECK(ramht_find(&h.g, 0, 0xbeef0202, &inst, &engine) == 0 && engine == 0, "%s: GART ctxdma 0xbeef0202 in RAMHT",
          c->name);

    /* nouveau_abi16_ioctl_grobj_alloc: null, M2MF and the chip's 3D class */
    CHECK(nv61_chan_object(chan, 0x00000000, 0x0030) == 0, "%s: NULL object", c->name);
    CHECK(nv61_chan_object(chan, 0xbeef3901, 0x0039) == 0, "%s: M2MF object", c->name);
    CHECK(nv61_chan_object(chan, 0xbeef3097, c->cls3d) == 0, "%s: 3D object %04x", c->name, c->cls3d);
    CHECK(nv61_chan_object(chan, 0xbeef9997, c->foreign3d) != 0, "%s: foreign 3D class %04x accepted", c->name,
          c->foreign3d);
    CHECK(ramht_find(&h.g, 0, 0xbeef3097, &inst, &engine) == 0 && engine == 1 && nv40gm_ri32(&h.g, inst) == c->cls3d,
          "%s: 3D object in RAMHT (engine %u, word0 %08x)", c->name, engine, nv40gm_ri32(&h.g, inst));
    grctx = nv40gm_grctx(&h.g, 0);
    if (c->chipset >= 0x40) {
        CHECK(h.g.ucode_words > 64, "%s: ctxprog upload %u words (gr/ctxnv40.c)", c->name, h.g.ucode_words);
        /* gr/nv40.c:75-87: the context's word 0 is its own address >> 4 */
        CHECK(grctx && nv40gm_ri32(&h.g, grctx) == grctx >> 4, "%s: graphics context %08x (word0 %08x)", c->name,
              grctx, nv40gm_ri32(&h.g, grctx));
    } else {
        /* gr/nv34.c:42: word 0x28 of the context holds 1 | chid << 24 */
        CHECK(h.g.regs[0x400780 / 4] && grctx && nv40gm_ri32(&h.g, grctx + 0x28) == 0x00000001u,
              "%s: channel context table %08x, context %08x (word 0x28 %08x)", c->name, h.g.regs[0x400780 / 4], grctx,
              grctx ? nv40gm_ri32(&h.g, grctx + 0x28) : 0);
    }

    /* Submission: bind the 3D object on subchannel 7, three incrementing
     * methods, a non-incrementing pair, the M2MF on subchannel 1, a FIFO
     * reference. */
    {
        const uint32_t words[] = {
            0x00040000u | 7u << 13 | 0x0000, 0xbeef3097,
            0x000c0000u | 7u << 13 | 0x0180, 0xbeef0201, 0xbeef0201, 0xbeef0202,
            0x40080000u | 7u << 13 | 0x1d70, 0x11111111, 0x22222222,
            0x00040000u | 1u << 13 | 0x0000, 0xbeef3901,
            0x00040000u | 1u << 13 | 0x0180, 0xbeef0202,
            0x00040000u | 0u << 13 | 0x0050, 0xcafe0001,
        };
        const struct nv40gm_method want[] = {
            {0, 7, c->cls3d, 0x0180, 0xbeef0201}, {0, 7, c->cls3d, 0x0184, 0xbeef0201},
            {0, 7, c->cls3d, 0x0188, 0xbeef0202}, {0, 7, c->cls3d, 0x1d70, 0x11111111},
            {0, 7, c->cls3d, 0x1d70, 0x22222222}, {0, 1, 0x0039, 0x0180, 0xbeef0202},
        };
        CHECK(nv61_chan_emit(chan, words, sizeof(words) / 4) == 0, "%s: emit", c->name);
        CHECK(h.g.nlog == 0, "%s: the model ran before the kick", c->name);
        CHECK(nv61_chan_kick(chan) == 0, "%s: kick", c->name);
        CHECK(h.g.nlog == 6, "%s: %u methods reached PGRAPH, want 6 (%s)", c->name, h.g.nlog, h.g.error);
        for (i = 0; i < 6 && i < h.g.nlog; i++)
            CHECK(!memcmp(&h.g.log[i], &want[i], sizeof(want[i])),
                  "%s: method %u: subc %u class %04x mthd %04x data %08x", c->name, i, h.g.log[i].subc,
                  h.g.log[i].grclass, h.g.log[i].mthd, h.g.log[i].data);
        CHECK(h.g.regs[0x3248 / 4] == 0xcafe0001u, "%s: reference counter %08x", c->name, h.g.regs[0x3248 / 4]);
        CHECK(nv61_chan_get(chan) == (32 + sizeof(words) / 4) * 4, "%s: GET %u", c->name, nv61_chan_get(chan));
        CHECK(h.g.binds == 2 && h.g.fifo_methods == 1 && h.g.errors == 0, "%s: binds %u fifo %u errors %u (%s)",
              c->name, h.g.binds, h.g.fifo_methods, h.g.errors, h.g.error);
    }
    printf("%s submission: nvif channel %04x (first class nvkm accepts of NV40/NV17/NV10/NV03_CHANNEL_DMA), FIFO/RAMFC/ctxdma/RAMHT and "
           "graphics context as nvkm wrote them, PUT through the mapped USER area, %u methods decoded %s\n", c->name,
           ci.oclass, h.g.nlog, failures == section ? "PASS" : "FAIL");
    section = failures;
    triangle(&h, c, chan, ci.chid);
    printf("%s triangle through nvkm: the channel's DMA pusher fed PGRAPH, the 3D model resolved DMA_COLOR0/TEXTURE0 "
           "through RAMHT and the VRAM ctxdma nvkm wrote, ran the vertex and fragment programs and rendered the "
           "interpolated triangle %s\n", c->name, failures == section ? "PASS" : "FAIL");
    section = failures;

    /* Ring wrap (nouveau_dma_wait: JMP to the start, PUT = SKIPS). */
    first = h.g.nlog;
    n = 0;
    for (i = 0; i < 120; i++) {
        uint32_t batch[256], k;
        batch[0] = 0x40000000u | 255u << 18 | 7u << 13 | 0x1d74;
        for (k = 1; k < 256; k++)
            batch[k] = n++;
        if (nv61_chan_emit(chan, batch, 256) || nv61_chan_kick(chan)) {
            CHECK(0, "%s: batch %u failed", c->name, i);
            break;
        }
    }
    CHECK(h.g.jumps >= 1, "%s: %u JMPs fetched after %u words", c->name, h.g.jumps, 120u * 256);
    CHECK(h.g.nlog - first == n, "%s: %u wrapped methods, want %u (%s)", c->name, h.g.nlog - first, n, h.g.error);
    for (i = 0; i < n && first + i < h.g.nlog; i++)
        if (h.g.log[first + i].data != i || h.g.log[first + i].mthd != 0x1d74) {
            CHECK(0, "%s: wrapped method %u: %04x %08x", c->name, i, h.g.log[first + i].mthd, h.g.log[first + i].data);
            break;
        }
    CHECK(h.g.errors == 0, "%s: model errors %u (%s)", c->name, h.g.errors, h.g.error);
    printf("%s ring: %u words through %u wraps in order %s\n", c->name, 120u * 256, h.g.jumps,
           failures == section ? "PASS" : "FAIL");
    section = failures;

    /* Two channels with the same object handles, interleaved: every kick
     * makes PFIFO leave one channel (RAMFC save) and load the other (RAMFC
     * restore), and the RAMHT lookup must use the channel id. */
    {
        struct nv61_chan *chan2 = NULL;
        struct nv61_chan_info ci2;
        struct nv61_chan *chans[2];
        uint32_t round, which, k, start = h.g.nlog, bad = 0;
        ret = nv61_chan_new(nv, 0xbeef0201, 0xbeef0202, &chan2);
        CHECK(ret == 0 && chan2, "%s: second channel = %d", c->name, ret);
        if (chan2) {
            nv61_chan_info(chan2, &ci2);
            CHECK(ci2.chid == 1 && ci2.push_addr == ci.push_addr - 0x10000, "%s: second channel %d at %llx", c->name,
                  ci2.chid, (unsigned long long)ci2.push_addr);
            CHECK(nv61_chan_object(chan2, 0xbeef3097, c->cls3d) == 0, "%s: 3D object on the second channel", c->name);
            CHECK(ramht_find(&h.g, 1, 0xbeef3097, &inst, &engine) == 0 && engine == 1 && nv40gm_grctx(&h.g, 1) &&
                  nv40gm_grctx(&h.g, 1) != nv40gm_grctx(&h.g, 0), "%s: second channel object/context", c->name);
            chans[0] = chan; chans[1] = chan2;
            for (round = 0; round < 4; round++)
                for (which = 0; which < 2; which++) {
                    uint32_t words[2 + 1 + 16], m = 0;
                    if (round == 0 && which == 1) {
                        words[m++] = 0x00040000u | 7u << 13 | 0x0000;
                        words[m++] = 0xbeef3097;
                    }
                    words[m++] = 0x40000000u | 16u << 18 | 7u << 13 | 0x1d78;
                    for (k = 0; k < 16; k++)
                        words[m++] = (which ? 0xb0000000u : 0xa0000000u) | round << 8 | k;
                    if (nv61_chan_emit(chans[which], words, m) || nv61_chan_kick(chans[which]))
                        bad++;
                }
            CHECK(!bad, "%s: %u interleaved submissions failed", c->name, bad);
            CHECK(h.g.nlog - start == 4 * 2 * 16, "%s: %u interleaved methods, want 128 (%s)", c->name,
                  h.g.nlog - start, h.g.error);
            for (i = 0; i < 128 && start + i < h.g.nlog; i++) {
                const struct nv40gm_method *mm = &h.g.log[start + i];
                uint32_t r = i / 32, w = (i / 16) % 2, kk = i % 16;
                uint32_t want = (w ? 0xb0000000u : 0xa0000000u) | r << 8 | kk;
                if (mm->chid != w || mm->grclass != c->cls3d || mm->mthd != 0x1d78 || mm->data != want) {
                    CHECK(0, "%s: interleaved method %u: chid %u class %04x mthd %04x data %08x (want chid %u data %08x)",
                          c->name, i, mm->chid, mm->grclass, mm->mthd, mm->data, w, want);
                    break;
                }
            }
            CHECK(nv61_chan_get(chan) == nv40gm_ri32(&h.g, ramfc + 0x00) - (uint32_t)ci.push_addr,
                  "%s: first channel GET %u after the switches (saved PUT %u)", c->name, nv61_chan_get(chan),
                  nv40gm_ri32(&h.g, ramfc + 0x00) - (uint32_t)ci.push_addr);
            CHECK((nv40gm_ri32(&h.g, ramfc + 0x0c) & 0xffff) == ((push_inst >> 4) & 0xffff),
                  "%s: first channel's DMA instance %08x corrupted by the RAMFC save", c->name,
                  nv40gm_ri32(&h.g, ramfc + 0x0c));
            CHECK(h.g.errors == 0, "%s: model errors %u (%s)", c->name, h.g.errors, h.g.error);
            nv61_chan_del(&chan2);
            CHECK(ramht_find(&h.g, 1, 0xbeef3097, &inst, &engine) != 0 && ramht_find(&h.g, 0, 0xbeef3097, &inst, &engine) == 0,
                  "%s: deleting channel 1 must remove only its own RAMHT entries", c->name);
        }
        printf("%s channels: two channels, same handles, 8 interleaved submissions with RAMFC save/restore %s\n",
               c->name, failures == section ? "PASS" : "FAIL");
        section = failures;
    }

    nv61_chan_del(&chan);
    /* engine/fifo/dmanv04.c nv04_fifo_dma_fini + core/ramht.c remove */
    CHECK(!(h.g.regs[0x2504 / 4] & 1u), "%s: channel 0 still in DMA mode after deletion", c->name);
    CHECK(ramht_find(&h.g, 0, 0xbeef3097, &inst, &engine) != 0 && ramht_find(&h.g, 0, 0xbeef0201, &inst, &engine) != 0,
          "%s: RAMHT entries survive the channel", c->name);
    CHECK((h.g.regs[0x3204 / 4] & 31) == 31, "%s: CACHE1_PUSH1 %08x: null channel not loaded", c->name,
          h.g.regs[0x3204 / 4]);
out:
    nv61_get_stats(nv, &st);
    CHECK(st.warnings == 0 && st.bugs == 0 && st.lock_faults == 0, "%s: after the run: warnings %llu bugs %llu lock faults %llu",
          c->name, (unsigned long long)st.warnings, (unsigned long long)st.bugs, (unsigned long long)st.lock_faults);
    CHECK(st.excluded_calls == c->nexcluded, "%s: excluded calls %u after the run (a deferred unit was reached)",
          c->name, st.excluded_calls);
    ret = nv61_destroy(nv);
    CHECK(ret == 0, "%s: nv61_destroy = %d (allocation or page leak, or quarantine)", c->name, ret);
    CHECK(h.mallocs == 0 && h.pages == 0, "%s: %ld allocations and %ld pages left on the host", c->name, h.mallocs,
          h.pages);
    CHECK(h.g.errors == 0, "%s: model errors %u (%s)", c->name, h.g.errors, h.g.error);
    printf("%s teardown: channel, objects, contexts, nvif client and nvkm device released, no allocation left %s\n",
           c->name, failures == section ? "PASS" : "FAIL");
    nv40gm_free(&h.g);
}

int main(void)
{
    cookies = mmap(NULL, 96u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (cookies == MAP_FAILED) {
        printf("FAIL: cannot reserve the cookie range\n");
        return 1;
    }
    {
        /* NV40: instmem/nv40.c:127-140 for chipset 0x40, vs = hweight8(0x1540 >> 8) = 6:
         * ((0x6aa0 * 6 + 16 KiB) * 32 + 512 KiB + 512 KiB) rounded to 4 KiB;
         * RAMHT 0x8000 at 0x10000 (bits 12), RAMRO at 0x18000, RAMFC fixed at
         * 0x20000 (fifo/nv40.c:96-108), DMA_FETCH 0x30000000 | 0x78 | 0x6000 |
         * 0x80000 (fifo/dmanv40.c:247-252, regsnv04.h:60,81,95). */
        uint32_t vs = bits_of((0x00003f0fu >> 8) & 0xff);
        const struct chip nv40 = {
            "NV40", 0x040000a1, 0x0040, 0x40, 0x40, 0x05,
            ((0x6aa0u * vs + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
            0x406e, 0xc00000, 0x1000,
            0x03030100, 0x18000 >> 8, 0x2220, 0x00030002, 0x20000, 128,
            0x30086078, 0x18, 0x4097, 0x4497, nv40_excluded, 1,
            /* round 2: a GeForce 6800-era VBIOS version; clocks from the
             * PLLs set above (27000 * 0x94 / 0x0a, 27000 * 0xcb / 0x0a);
             * NV40 has no internal sensor style in therm/nv40.c
             * nv40_sensor_style (only 0x43/0x44/0x47/0x4a old,
             * 0x46/0x49/0x4b/0x4c/0x4e/0x63/0x67/0x68 new): -ENODEV. */
            {0x05, 0x40, 0x02, 0x13, 0x01}, 399600, 399600, 548100, -19,
        };
        /* NV34: instmem/nv04.c reserves 512 KiB, RAMHT 0x8000 at 0x10000,
         * RAMFC 0x800 at 0x18000, RAMRO at 0x18800; NV03_PFIFO_RAMFC =
         * 0x18000 >> 8 | 64-byte entries (fifo/nv17.c:63-68); DMA_FETCH
         * 0x78 | 0x6000 | 0x80000 at +0x14 (fifo/dmanv17.c:81-87);
         * NV17_CHANNEL_DMA 0x176e; RANKINE family 4; rankine class 0x0697. */
        const struct chip nv34 = {
            "NV34", 0x034000a1, 0x0322, 0x34, 0x30, 0x04, 512 * 1024,
            0x176e, 0x800000, 0x10000,
            0x03030100, 0x18800 >> 8, 0x2214, (0x18000 >> 8) | 0x00010000, 0x18000, 64,
            0x00086078, 0x14, 0x0697, 0x4097, nv34_excluded, 1,
            /* round 2: clk/nv04.c reads no clock (-ENODEV); the NV34 chip
             * table has no thermal subdevice (-ENODEV). */
            {0x04, 0x34, 0x20, 0x56, 0x00}, -19, -19, -19, -19,
        };
        test_refusals();
        test_chip(&nv40, ROM_PROM);
        test_chip(&nv34, ROM_PROM);
        /* Round 2: the owner's sources when the PROM window shows nothing
         * (e.g. NV4C+, bios/shadowrom.c:52-53): the PCI ROM copy, else the
         * platform shadow. */
        test_chip(&nv40, ROM_PCI);
        test_chip(&nv34, ROM_PLATFORM);
    }
    munmap(cookies, 96u << 20);
    if (failures) {
        printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    printf("nv30 port: all checks PASS\n");
    return 0;
}

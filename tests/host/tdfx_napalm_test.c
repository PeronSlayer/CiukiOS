/* Upstream register-model fixtures for the complete VSA-100 board port. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "third_party/glide3x/ciuki/napalm.h"
struct fixture {
    uint32_t cfg[4][64], mmio[4][64], sli[4];
    uint8_t crtc[4][256], seq[4][256], index[4], seq_index[4];
    unsigned operations, fail_at, writes, reserves, chips;
    bool refuse, frozen, reverse;
    uint64_t time;
};
static int access(struct fixture *f) { return ++f->operations == f->fail_at ? -5 : 0; }
static int config_read(void *ctx, unsigned chip, unsigned off, uint32_t *v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && off < 256 && !(off & 3));
    if (access(f)) return -5;
    *v = f->cfg[chip][off / 4]; return 0;
}
static int config_write(void *ctx, unsigned chip, unsigned off, uint32_t v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && off < 256 && !(off & 3));
    if (access(f)) return -5;
    f->writes++; f->cfg[chip][off / 4] = v; return 0;
}
static int read_reg(void *ctx, unsigned chip, unsigned off, uint32_t *v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && off < 256 && !(off & 3));
    if (access(f)) return -5;
    *v = f->mmio[chip][off / 4]; return 0;
}
static int write_reg(void *ctx, unsigned chip, unsigned off, uint32_t v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && !(off & 3));
    if (access(f)) return -5;
    f->writes++;
    if (off == 0x20020c) f->sli[chip] = v;
    else { assert(off < 256); f->mmio[chip][off / 4] = v; }
    return 0;
}
static int port_read(void *ctx, unsigned chip, unsigned off, unsigned width, uint32_t *v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && off < 256 && width == 8);
    if (access(f)) return -5;
    *v = off == 0xd5 ? f->crtc[chip][f->index[chip]] : off == 0xc5 ? f->seq[chip][f->seq_index[chip]] : 0;
    return 0;
}
static int port_write(void *ctx, unsigned chip, unsigned off, unsigned width, uint32_t v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && off < 256 && (width == 8 || width == 16));
    if (access(f)) return -5;
    f->writes++;
    if (off == 0xd4) { f->index[chip] = v; if (width == 16) f->crtc[chip][v & 255] = v >> 8; }
    if (off == 0xc4) { f->seq_index[chip] = v; if (width == 16) f->seq[chip][v & 255] = v >> 8; }
    return 0;
}
static int reserve(void *ctx, unsigned chips, uint32_t regs, uint32_t fb, uint32_t slave_fb, uint32_t io)
{
    struct fixture *f = ctx;
    assert(!f->writes && chips == f->chips && regs == 0xd0000000 && fb == 0xe0000000 &&
            slave_fb == 0xe4000000 && io == 0xc000);
    f->reserves++;
    return f->refuse ? -16 : 0;
}
static uint64_t now(void *ctx)
{
    struct fixture *f = ctx;
    if (!f->frozen) f->time += f->reverse ? -1 : 1;
    return f->time;
}
static struct tdfx_napalm_io io(struct fixture *f)
{
    return (struct tdfx_napalm_io){f, config_read, config_write, read_reg, write_reg, port_read, port_write, reserve, now};
}
static void init(struct fixture *f, unsigned chips)
{
    memset(f, 0, sizeof(*f)); f->chips = chips;
    for (unsigned i = 0; i < chips; i++) {
        f->cfg[i][4] = 0xd0000000 + (i << 25);
        f->cfg[i][5] = i ? 0xe4000000 : 0xe0000000;
        f->cfg[i][6] = 0xc001;
        f->cfg[i][0x48/4] = 0x45; /* 32 MiB MMIO, 64 MiB framebuffer */
        f->cfg[i][1] = 3;
        f->mmio[i][0] = 31;
    }
    f->mmio[0][0x40/4] = 0x1234;
    f->mmio[0][0x44/4] = 0x5678;
    f->mmio[0][0x18/4] = 0x13572468;
    f->mmio[0][0x1c/4] = 0x24681357;
    for (unsigned i = 0; i < 256; i++) f->crtc[0][i] = i ^ 0x5a;
}
static struct tdfx_napalm_mode mode(unsigned chips)
{
    return (struct tdfx_napalm_mode){.chips = chips, .band_height = 16, .bpp = 32, .sli = true,
        .memory_bytes = 32u << 20, .aa_color = 16u << 20, .aa_depth = 20u << 20, .aa_depth_end = 24u << 20};
}
static void pair(void)
{
    struct fixture f; init(&f, 2);
    struct tdfx_napalm_io h = io(&f);
    assert(!tdfx_port_napalm_map(&h, 2) && f.reserves == 1);
    assert(f.cfg[1][4] == 0xd2000000 && f.cfg[1][5] == 0xe4000000 && f.cfg[1][6] == 0xc000);
    assert((f.cfg[1][1] & 3) == 2);
    struct tdfx_napalm_mode m = mode(2);
    assert(!tdfx_port_napalm_mode(&h, &m));
    assert(f.mmio[1][0x40/4] == 0x1234 && f.mmio[1][0x44/4] == 0x5678);
    assert(f.mmio[1][0x18/4] == 0x13572468 && f.mmio[1][0x1c/4] == 0x24681357);
    assert(f.mmio[1][0x34/4] == 0x37 && f.mmio[1][0x30/4] == 0x10d);
    assert(f.crtc[1][0] == f.crtc[0][0] && f.crtc[1][0x12] == f.crtc[0][0x12]);
    /* hwcSetSLIAAMode two-chip digital SLI: 16-line bands, log2=1,
     * CPU/dispatch/read enables, and slave compare bit 4. */
    assert(f.cfg[0][0x8c/4] == 0x1d0f0010 && f.cfg[1][0x8c/4] == 0x1d0f1010);
    assert((f.cfg[0][0x80/4] & 3) == 1 && (f.cfg[1][0x80/4] & 3) == 3);
    assert(!tdfx_port_napalm_render(&h, 2, 4, 1, 0, true));
    assert(f.sli[0] == 0x050f0010 && f.sli[1] == 0x050f1010);
    assert(!tdfx_port_napalm_render(&h, 2, 4, 1, 1u << 17, true));
    assert(f.sli[1] == 0x050f0010 && f.sli[0] == 0x050f1010);
    assert(!tdfx_port_napalm_render(&h, 2, 4, 1, 0, false) && !f.sli[0] && !f.sli[1]);
    m.sli = false;
    assert(!tdfx_port_napalm_mode(&h, &m));
    assert(!f.cfg[0][0x8c/4] && !f.cfg[1][0x8c/4]);
    assert(!f.cfg[0][0x80/4] && f.cfg[1][0x80/4] == 0x03000000);
}
static void variants(void)
{
    /* Each row names an actual mux branch of upstream hwcSetSLIAAMode,
     * followed by combinations without a corresponding hardware branch. */
    static const unsigned cases[][6] = {
        /* chips, SLI, AA, analog, sample-high, accepted */
        {1,0,1,0,0,1}, {1,0,1,1,0,1},
        {2,1,0,0,0,1}, {2,1,0,1,0,1},
        {2,0,1,0,0,1}, {2,0,1,1,0,1}, {2,0,1,0,1,1}, {2,0,1,1,1,1},
        {2,1,1,0,0,1}, {2,1,1,1,0,1},
        {4,1,0,0,0,1}, {4,1,0,1,0,1},
        {4,1,1,0,0,1}, {4,1,1,1,0,1}, {4,1,1,0,1,1}, {4,1,1,1,1,1},
        {4,0,1,1,1,1}, {4,0,1,1,2,1},
        {1,1,0,0,0,0}, {1,0,1,0,1,0}, {2,1,1,0,1,0},
        {4,0,1,0,1,0}, {4,1,1,1,2,0}, {4,0,1,1,0,0}
    };
    for (unsigned n = 0; n < sizeof(cases)/sizeof(*cases); n++) {
        const unsigned *a = cases[n];
        struct fixture f; init(&f, a[0]); struct tdfx_napalm_io h = io(&f);
        struct tdfx_napalm_mode m = mode(a[0]);
        m.sli = a[1]; m.aa = a[2]; m.analog = a[3]; m.aa_sample_high = a[4];
        int e = tdfx_port_napalm_mode(&h, &m);
        if (!a[5]) { assert(e == -22 && !f.operations); continue; }
        assert(!e);
        for (unsigned i = 1; i < m.chips; i++) {
            assert(f.mmio[i][0x44/4] == 0x5678);
            assert((f.cfg[i][1] & 3) == 2); /* master owns relocated VGA ports again */
        }
        assert(f.cfg[0][1] & 1);
    }
    struct fixture f; init(&f, 4); struct tdfx_napalm_io h = io(&f);
    assert(!tdfx_port_napalm_map(&h, 4));
    for (unsigned i = 1; i < 4; i++) {
        assert(f.cfg[i][4] == 0xd0000000u + i * (32u << 20));
        assert(f.cfg[i][5] == 0xe4000000u && !(f.cfg[i][1] & 1));
    }
}
static void failures(void)
{
    struct fixture f; init(&f, 2); struct tdfx_napalm_io h = io(&f);
    f.refuse = true;
    assert(tdfx_port_napalm_map(&h, 2) == -16 && !f.writes);
    init(&f, 2); struct tdfx_napalm_mode m = mode(2);
    assert(!tdfx_port_napalm_mode(&h, &m)); unsigned count = f.operations;
    for (unsigned n = 1; n <= count; n++) {
        init(&f, 2); f.fail_at = n;
        assert(tdfx_port_napalm_mode(&h, &m) == -5 && f.operations == n);
    }
    init(&f, 2); f.mmio[0][0] = 0; f.frozen = true;
    assert(tdfx_port_napalm_render(&h, 2, 4, 1, 0, true) == -110 && !f.writes);
    init(&f, 2); f.mmio[0][0] = 0; f.reverse = true; f.time = 100;
    assert(tdfx_port_napalm_render(&h, 2, 4, 1, 0, true) == -110 && !f.writes);
    init(&f, 2); m.band_height = 3;
    assert(tdfx_port_napalm_mode(&h, &m) == -22 && !f.operations);
}
int main(void)
{
    pair(); variants(); failures();
    puts("tdfx Napalm original slave init, SLI/AA, render masks, faults: PASS");
    return 0;
}

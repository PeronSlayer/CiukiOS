/* Upstream register-model fixtures for the complete VSA-100 board port. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "third_party/glide3x/ciuki/napalm.h"
struct fixture {
    uint32_t cfg[4][64], mmio[4][64], sli[4], aa[4], mask[4], fifo[4], fifo1[4], depth[4], depth1[4];
    uint8_t graphics[4][256], attr[4][32], gx[4], ax[4], misc[4], enable[4];
    bool attr_data[4];
    uint8_t crtc[4][256], seq[4][256], index[4], seq_index[4];
    unsigned operations, fail_at, writes, reserves, chips;
    bool refuse, frozen, reverse, persistent, failed;
    bool reset_stuck;
    uint64_t time;
};
static int access(struct fixture *f) {
    if (++f->operations == f->fail_at || (f->failed && f->persistent)) { f->failed = true; return -5; }
    return 0;
}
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
    f->writes++;
    if (off == 4) f->cfg[chip][off/4] = (f->cfg[chip][off/4] & 0xffff0000u) | (v & 0xffffu);
    else f->cfg[chip][off / 4] = v; return 0;
}
static int read_reg(void *ctx, unsigned chip, unsigned off, uint32_t *v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && !(off & 3));
    if (access(f)) return -5;
    if (off == 0x20020c) *v = f->sli[chip];
    else if (off == 0x200210) *v = f->aa[chip];
    else if (off == 0x200214) *v = f->mask[chip];
    else if (off == 0x80024) *v = f->fifo[chip];
    else if (off == 0x80054) *v = f->fifo1[chip];
    else if (off == 0x80044) *v = f->depth[chip];
    else if (off == 0x80074) *v = f->depth1[chip];
    else { assert(off < 256); *v = f->mmio[chip][off / 4]; }
    return 0;
}
static int write_reg(void *ctx, unsigned chip, unsigned off, uint32_t v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && !(off & 3));
    if (access(f)) return -5;
    f->writes++;
    if (off == 0x20020c) f->sli[chip] = v;
    else if (off == 0x200210) f->aa[chip] = v;
    else if (off == 0x200214) f->mask[chip] = v;
    else if (off == 0x80024) f->fifo[chip] = v;
    else {
        assert(off < 256); f->mmio[chip][off / 4] = v;
        if (off == 0x14 && (v & (1u << 19)) && !f->reset_stuck) {
            f->depth[chip] = 0;
            f->mmio[chip][0] = 31;
        }
    }
    return 0;
}
static int port_read(void *ctx, unsigned chip, unsigned off, unsigned width, uint32_t *v)
{
    struct fixture *f = ctx;
    assert(chip < f->chips && off < 256 && width == 8);
    if (access(f)) return -5;
    if (off == 0xda) f->attr_data[chip] = false;
    *v = off == 0xd5 ? f->crtc[chip][f->index[chip]] : off == 0xc5 ? f->seq[chip][f->seq_index[chip]] :
        off == 0xcf ? f->graphics[chip][f->gx[chip]] : off == 0xc1 ? f->attr[chip][f->ax[chip] & 31] :
        off == 0xd4 ? f->index[chip] : off == 0xc4 ? f->seq_index[chip] : off == 0xce ? f->gx[chip] :
        off == 0xc0 ? f->ax[chip] : off == 0xcc ? f->misc[chip] : off == 0xc3 ? f->enable[chip] : 0;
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
    if (off == 0xce) { f->gx[chip] = v; if (width == 16) f->graphics[chip][v & 255] = v >> 8; }
    if (off == 0xc2) f->misc[chip] = v;
    if (off == 0xc3) f->enable[chip] = v;
    if (off == 0xc0) {
        if (f->attr_data[chip]) f->attr[chip][f->ax[chip] & 31] = v;
        else f->ax[chip] = v;
        f->attr_data[chip] = !f->attr_data[chip];
    }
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
        f->cfg[i][1] = 0x12340003u;
        f->misc[i] = 0x63; f->enable[i] = 1;
        f->index[i] = 0x13; f->seq_index[i] = 2; f->gx[i] = 3; f->ax[i] = 0x20;
        for (unsigned j = 0; j < 256; j++) {
            f->crtc[i][j] = (j ^ (i + 0x5a)); f->seq[i][j] = j ^ i; f->graphics[i][j] = i + j;
        }
        for (unsigned j = 0; j < 21; j++) f->attr[i][j] = j ^ i;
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
static void equal_state(const struct fixture *, const struct fixture *);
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
        struct fixture original = f;
        struct tdfx_napalm_state state = {0};
        bool restored;
        int e = tdfx_port_napalm_begin(&h, &m, &state, &restored);
        if (!a[5]) { assert(e == -22 && !f.operations); continue; }
        assert(!e);
        for (unsigned i = 1; i < m.chips; i++) {
            assert(f.mmio[i][0x44/4] == 0x5678);
            assert((f.cfg[i][1] & 3) == 2); /* master owns relocated VGA ports again */
        }
        assert(f.cfg[0][1] & 1);
        assert(!tdfx_port_napalm_end(&h, &state, &restored) && restored);
        equal_state(&f, &original);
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
static void equal_state(const struct fixture *f, const struct fixture *original)
{
    for (unsigned c=0;c<f->chips;c++) for (unsigned r=0;r<64;r++) if(f->cfg[c][r]!=original->cfg[c][r]) {
        fprintf(stderr,"cfg mismatch chip=%u reg=%x got=%x expected=%x fail=%u ops=%u\n",c,r*4,f->cfg[c][r],original->cfg[c][r],f->fail_at,f->operations); assert(0); }
    /* Commands are deliberately not replayed. */
    for (unsigned chip = 0; chip < f->chips; chip++) {
        for (unsigned i = 0; i < 64; i++) if (i != 0x30/4 && i != 0x34/4)
            assert(f->mmio[chip][i] == original->mmio[chip][i]);
        assert(!memcmp(f->crtc[chip], original->crtc[chip], 32));
        assert(!memcmp(f->seq[chip], original->seq[chip], 5));
        assert(!memcmp(f->graphics[chip], original->graphics[chip], 9));
        assert(!memcmp(f->attr[chip], original->attr[chip], 21));
        assert(f->index[chip] == original->index[chip] && f->seq_index[chip] == original->seq_index[chip]);
        assert(f->gx[chip] == original->gx[chip] && f->ax[chip] == original->ax[chip]);
        assert(f->misc[chip] == original->misc[chip] && f->enable[chip] == original->enable[chip]);
        assert(f->sli[chip] == original->sli[chip] && f->aa[chip] == original->aa[chip] && f->mask[chip] == original->mask[chip]);
    }
}
static void transaction(void)
{
    struct fixture f, original;
    struct tdfx_napalm_state state = {0};
    bool restored;
    for (unsigned chips = 2; chips <= 4; chips *= 2) {
        init(&f, chips); original = f;
        struct tdfx_napalm_io h = io(&f); struct tdfx_napalm_mode m = mode(chips);
        assert(!tdfx_port_napalm_begin(&h, &m, &state, &restored) && !restored && state.valid);
        assert(f.cfg[1][0x8c/4]);
        assert(!tdfx_port_napalm_render(&h, chips, 4, 1, 0, true));
        assert(!tdfx_port_napalm_end(&h, &state, &restored) && restored && !state.valid);
        equal_state(&f, &original);
    }
    init(&f, 2); original = f; struct tdfx_napalm_io h = io(&f); struct tdfx_napalm_mode m = mode(2);
    assert(!tdfx_port_napalm_begin(&h, &m, &state, &restored));
    unsigned begin_count = f.operations;
    assert(!tdfx_port_napalm_end(&h, &state, &restored));
    for (unsigned fail = 1; fail <= begin_count; fail++) {
        init(&f, 2); state = (struct tdfx_napalm_state){0}; f.fail_at = fail;
        assert(tdfx_port_napalm_begin(&h, &m, &state, &restored) == -5);
        if (!restored || state.valid) fprintf(stderr,"rollback fail=%u ops=%u restored=%u valid=%u\n",fail,f.operations,restored,state.valid);
        assert(restored && !state.valid);
        equal_state(&f, &original);
    }
    init(&f, 2); state = (struct tdfx_napalm_state){0};
    assert(!tdfx_port_napalm_begin(&h, &m, &state, &restored));
    unsigned before = f.operations;
    assert(!tdfx_port_napalm_end(&h, &state, &restored));
    unsigned end_count = f.operations-before;
    for (unsigned fail = 1; fail <= end_count; fail++) {
        init(&f, 2); state = (struct tdfx_napalm_state){0};
        assert(!tdfx_port_napalm_begin(&h, &m, &state, &restored));
        f.fail_at = f.operations+fail;
        assert(tdfx_port_napalm_end(&h, &state, &restored)==-5 && !restored && state.valid);
        f.fail_at = 0;
        assert(!tdfx_port_napalm_end(&h, &state, &restored) && restored);
        equal_state(&f, &original);
    }
    init(&f, 2); state = (struct tdfx_napalm_state){0};
    assert(!tdfx_port_napalm_begin(&h, &m, &state, &restored));
    f.fifo[1] = 0x100;
    unsigned writes = f.writes;
    assert(tdfx_port_napalm_end(&h, &state, &restored) == -16 && !restored && state.valid && f.writes == writes);
    f.fifo[1] = 0;
    f.fail_at = f.operations + 30; f.persistent = true;
    assert(tdfx_port_napalm_end(&h, &state, &restored) == -5 && !restored && state.valid);
    f.persistent = false; f.fail_at = 0;
    assert(!tdfx_port_napalm_end(&h, &state, &restored)); equal_state(&f, &original);
    init(&f, 2); state = (struct tdfx_napalm_state){0}; m.band_height = 3;
    assert(tdfx_port_napalm_begin(&h, &m, &state, &restored) == -22 && !f.operations);
    printf("tdfx Napalm mode transaction: two/four-chip restore, %u begin fault positions, retained writer/failed rollback PASS\n", begin_count);
    init(&f, 2); state = (struct tdfx_napalm_state){0}; m = mode(2);
    f.mmio[1][0] = 1u<<9; f.frozen = true;
    assert(tdfx_port_napalm_begin(&h,&m,&state,&restored)==-110 && restored && !f.writes);
    init(&f, 2); f.mmio[1][0] = 1u<<9; f.reverse=true; f.time=100;
    assert(tdfx_port_napalm_begin(&h,&m,&state,&restored)==-110 && restored && !f.writes);
    printf("tdfx Napalm handback: %u end fault positions with independent retry, frozen/reversed clocks PASS\n",end_count);
}
static void board_idle(void)
{
    struct fixture f;
    struct tdfx_napalm_io h = io(&f);
    for (unsigned chips = 1; chips <= 4; chips *= 2) {
        init(&f, chips);
        assert(!tdfx_port_napalm_idle(&h, chips) && !f.writes);
        unsigned accesses = f.operations;
        for (unsigned failure = 1; failure <= accesses; failure++) {
            init(&f, chips); f.fail_at = failure;
            assert(tdfx_port_napalm_idle(&h, chips) == -5 && !f.writes);
        }
        for (unsigned chip = 0; chip < chips; chip++) {
            for (unsigned kind = 0; kind < 5; kind++) for (unsigned clock = 0; clock < 3; clock++) {
                init(&f, chips); f.frozen = clock == 1; f.reverse = clock == 2; f.time = 100;
                if (!kind) f.mmio[chip][0] |= 1u << 9;
                if (kind == 1) f.fifo[chip] = 0x100;
                if (kind == 2) f.fifo1[chip] = 0x100;
                if (kind == 3) f.depth[chip] = 1;
                if (kind == 4) f.depth1[chip] = 1;
                /* A reversed clock can terminate on an earlier healthy
                 * die before reaching the inherited FIFO under test. */
                int expected = (kind == 1 || kind == 2) && !(clock == 2 && chip) ? -16 : -110;
                assert(tdfx_port_napalm_idle(&h, chips) == expected);
                assert(!f.writes && f.operations < 5000100u);
            }
        }
    }
    init(&f, 4);
    assert(tdfx_port_napalm_idle(&h, 3) == -22 && !f.operations);
    puts("tdfx Napalm raw board idle: all dies/both FIFOs, per-read faults, advancing/frozen/reversed clocks PASS");
}
static void offscreen(void)
{
    struct fixture f, original;
    struct tdfx_napalm_io h = io(&f);
    unsigned operations = 0;
    for (unsigned chips = 2; chips <= 4; chips += 2) {
        init(&f, chips);
        for (unsigned chip = 0; chip < chips; chip++) f.mask[chip] = UINT32_MAX;
        original = f;
        struct tdfx_napalm_state state = {0}; bool restored;
        assert(!tdfx_port_napalm_offscreen_begin(&h, chips, &state, &restored) && state.valid && !restored);
        operations = f.operations;
        /* Offscreen init never enables a video mux or address snooping. */
        for (unsigned c = 0; c < chips; c++) for (unsigned r = 0x80/4; r <= 0x94/4; r++)
            assert(f.cfg[c][r] == original.cfg[c][r]);
        assert(!tdfx_port_napalm_end(&h, &state, &restored) && restored);
        equal_state(&f, &original);
    }
    for (unsigned fail = 1; fail <= operations; fail++) {
        init(&f, 4);
        for (unsigned chip = 0; chip < 4; chip++) f.mask[chip] = UINT32_MAX;
        original = f; f.fail_at = fail;
        struct tdfx_napalm_state state = {0}; bool restored;
        assert(tdfx_port_napalm_offscreen_begin(&h, 4, &state, &restored) == -5 && restored && !state.valid);
        equal_state(&f, &original);
    }
    for (unsigned chips = 2; chips <= 4; chips += 2) {
        uint32_t masks[4]; assert(!tdfx_port_napalm_masks(chips, 0, 0, masks));
        for (unsigned y = 0; y < 1024; y++) {
            unsigned owners = 0;
            for (unsigned chip = 0; chip < chips; chip++) owners += ((y&(masks[chip]&255)) == ((masks[chip] >> 8)&255));
            assert(owners == 1);
        }
    }
    printf("tdfx offscreen original slave init: reversible state, unchanged mux/snooping, %u access faults, one-line masks PASS\n", operations);
    for (unsigned chips = 2; chips <= 4; chips += 2) {
        init(&f, chips); f.mmio[chips-1][0] = 1u << 9; f.depth[chips-1] = 100;
        f.fifo[chips-1] = 0x100;
        assert(!tdfx_port_napalm_reset_slaves(&h, chips) && !f.depth[chips-1] && !f.fifo[chips-1]);
        unsigned count = f.operations;
        for (unsigned fail = 1; fail <= count; fail++) {
            init(&f, chips); f.fail_at = fail;
            assert(tdfx_port_napalm_reset_slaves(&h, chips) == -5);
        }
        init(&f, chips); f.mmio[chips-1][0] = 1u << 9; f.reset_stuck = true;
        assert(tdfx_port_napalm_reset_slaves(&h, chips) == -5);
        init(&f, chips); f.fifo1[chips-1] = 0x100;
        assert(tdfx_port_napalm_reset_slaves(&h, chips) == -5 && f.fifo1[chips-1] == 0x100);
    }
    puts("tdfx original offscreen slave reset: recovered queue, all access faults, persistent busy and inherited FIFO1 PASS");
}
int main(void)
{
    pair(); variants(); failures(); transaction(); board_idle(); offscreen();
    puts("tdfx Napalm original slave init, SLI/AA, render masks, faults: PASS");
    return 0;
}

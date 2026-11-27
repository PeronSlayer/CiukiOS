/* fx-vesaddx: host model of the ported X.Org VESA driver.
 *
 * The production translation unit (src/kernel/drivers/video/vesa/ddx.c: the
 * pristine xf86-video-vesa 2.3.0 and xorg-server 1.7.7 VBE sources plus the
 * server glue) runs against a VBE 3.0 BIOS, VGA register and banked-window
 * model. Every expected INT 10h and port sequence below is written from the
 * upstream source it names, not from the port's output.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../src/kernel/drivers/video/vesa/ddx.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); dump(); exit(1); } } while (0)

/* ---------------- BIOS, VGA and memory model ---------------- */
struct bios_mode { uint16_t number, width, height; uint8_t bpp, depth; bool lfb, usable, text, dual; };
static const struct bios_mode modes[] = {
    {0x101, 640, 480, 8, 8, true, true, false, false},   {0x103, 800, 600, 8, 8, true, true, false, false},
    {0x105, 1024, 768, 8, 8, true, true, false, false},  {0x110, 640, 480, 15, 15, true, true, false, false},
    {0x111, 640, 480, 16, 16, true, true, false, false}, {0x112, 640, 480, 32, 24, true, true, false, false},
    {0x114, 800, 600, 16, 16, true, true, false, false}, {0x115, 800, 600, 32, 24, true, true, false, false},
    {0x117, 1024, 768, 16, 16, true, true, false, false}, {0x118, 1024, 768, 32, 24, true, true, false, false},
    {0x11b, 1280, 1024, 24, 24, true, true, false, false}, {0x10c, 132, 60, 4, 4, false, true, true, false},
    {0x122, 1600, 1200, 32, 24, true, false, false, false}, /* listed, not supported by the hardware */
    {0x120, 640, 480, 8, 8, false, true, false, false},  {0x121, 800, 600, 8, 8, false, true, false, true},
    {0x123, 800, 600, 16, 16, false, true, false, false},
};
#define MODES (sizeof(modes) / sizeof(*modes))
#define LFB 0xe0000000u
#define GRANULARITY 16u /* KiB */
static uint8_t low[0x100000 + 4096], vram[4u << 20], saved_window[0x10000];
static struct {
    unsigned version, state_bytes, total_blocks;
    bool dac8, crtc_ok, dpms, panel, ddc, pixel_clock, no_state, edid_bad;
    bool refuse_bank, refuse_bank_b;
    uint16_t current;
    uint8_t dac_bits, power, palette[1024], crtc[59];
    unsigned bank[2], start_x, start_y, scan;
    bool cleared, crtc_used;
    /* VGA registers */
    uint8_t seq[8], seq_index, attr[32], attr_index, gr[16], gr_index, misc;
    bool attr_data;
} bios;
struct event { char kind; uint32_t a, b, c, d; };
static struct event events[4096];
static unsigned event_count, int10_count, port_count, fail_int10_at, fail_alloc_at, alloc_count, live_allocs;
static enum xddx_map_kind fail_map_kind;
static bool fail_map;
static unsigned real_pages, log_lines, panel_notices, panel_w, panel_h;
static bool reject_800;
static char last_log[256];

static void dump(void)
{
    for (unsigned i = event_count > 40 ? event_count - 40 : 0; i < event_count; i++)
        fprintf(stderr, "  %u %c %04x %04x %04x %04x\n", i, events[i].kind, events[i].a, events[i].b, events[i].c, events[i].d);
    fprintf(stderr, "  last log: %s\n", last_log);
}
static void record(char kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    assert(event_count < sizeof(events) / sizeof(*events));
    events[event_count++] = (struct event){kind, a, b, c, d};
}
static const struct bios_mode *find(unsigned number)
{
    for (unsigned i = 0; i < MODES; i++) if (modes[i].number == number) return &modes[i];
    return 0;
}
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }
static unsigned pitch_of(const struct bios_mode *m) { return m->width * ((m->bpp + 7u) / 8u); }
static void mode_info(const struct bios_mode *m, uint8_t *b)
{
    memset(b, 0, 256);
    put16(b, (m->usable ? 1 : 0) | 0x02 | 0x08 | (m->text ? 0 : 0x10) | (m->lfb ? 0x80 : 0));
    b[2] = 7; b[3] = m->dual ? 7 : 0;
    put16(b + 4, GRANULARITY); put16(b + 6, 64); put16(b + 8, 0xa000); put16(b + 10, m->dual ? 0xa000 : 0);
    put16(b + 16, pitch_of(m)); put16(b + 18, m->width); put16(b + 20, m->height);
    b[22] = 8; b[23] = 16; b[24] = 1; b[25] = m->bpp; b[26] = 1; b[27] = m->text ? 0 : m->bpp == 8 ? 4 : 6;
    unsigned r = m->depth == 24 ? 8 : 5, g = m->depth == 16 ? 6 : r;
    if (m->bpp > 8) {
        b[31] = (uint8_t)r; b[32] = (uint8_t)(g + r); b[33] = (uint8_t)g; b[34] = (uint8_t)r; b[35] = (uint8_t)r; b[36] = 0;
        if (m->bpp == 32) { b[37] = 8; b[38] = 24; }
        memcpy(b + 54, b + 31, 8);
    }
    if (m->lfb) put32(b + 40, LFB);
    put16(b + 50, pitch_of(m));
    put32(b + 62, 135000000);
}
static void window_sync(bool load)
{
    /* The final valid bank can expose less than a whole aperture. Bytes
     * beyond installed VRAM read as open bus and do not back host memory. */
    unsigned offset = bios.bank[0] * GRANULARITY * 1024u;
    CHECK(offset < sizeof(vram));
    unsigned bytes = sizeof(vram) - offset;
    if (bytes > 0x10000) bytes = 0x10000;
    if (load) {
        memset(low + 0xa0000, 0xff, 0x10000);
        memcpy(low + 0xa0000, vram + offset, bytes);
    } else memcpy(vram + offset, low + 0xa0000, bytes);
}
static void state_blob(uint8_t *p, bool load)
{
    if (load) {
        CHECK(!memcmp(p, "STATE", 5));
        bios.current = (uint16_t)(p[5] | p[6] << 8); bios.dac_bits = p[7];
        memcpy(bios.palette, p + 8, 64);
    } else {
        memset(p, 0x5a, bios.state_bytes);
        memcpy(p, "STATE", 5); p[5] = (uint8_t)bios.current; p[6] = (uint8_t)(bios.current >> 8); p[7] = bios.dac_bits;
        memcpy(p + 8, bios.palette, 64);
    }
}
static int bios_int10(void *ctx, struct xddx_regs *r)
{
    (void)ctx;
    CHECK(r->num == 0x10);
    record('I', r->ax & 0xffff, r->bx & 0xffff, r->cx, r->dx & 0xffff);
    if (++int10_count == fail_int10_at) return -ETIMEDOUT;
    unsigned ax = r->ax & 0xffff, bl = r->bx & 0xff, bh = (r->bx >> 8) & 0xff;
    uint8_t *buffer = low + r->es * 16u + (r->di & 0xffff);
    uint32_t ok = 0x004f, failed = 0x014f;
    if (ax >> 8 == 0x00) { bios.current = (uint16_t)(ax & 0x7f); r->ax = 0x20; return 0; }
    if (ax == 0x0f00) { r->ax = 0x5000 | (bios.current & 0x7f); r->bx = 0; return 0; }
    switch (ax) {
    case 0x4f00: {
        CHECK(!memcmp(buffer, "VBE2", 4));
        memset(buffer, 0, 512);
        memcpy(buffer, "VESA", 4); put16(buffer + 4, bios.version);
        put32(buffer + 6, 0xc0000100u); buffer[10] = bios.dac8 ? 1 : 0;
        put32(buffer + 14, 0xc0000200u); put16(buffer + 18, bios.total_blocks);
        put16(buffer + 20, 0x0102); put32(buffer + 22, 0xc0000110u); put32(buffer + 26, 0xc0000120u); put32(buffer + 30, 0xc0000130u);
        r->ax = ok; break; }
    case 0x4f01: {
        const struct bios_mode *m = find(r->cx & 0x1ff);
        if (!m) { r->ax = failed; break; }
        mode_info(m, buffer); r->ax = ok; break; }
    case 0x4f02: {
        const struct bios_mode *m = find(r->bx & 0x1ff);
        bios.crtc_used = false;
        if (!m || !m->usable || ((r->bx & 0x4000) && !m->lfb)) { r->ax = failed; break; }
        if (r->bx & 0x0800) {
            if (!bios.crtc_ok) { r->ax = failed; break; }
            memcpy(bios.crtc, buffer, 59); bios.crtc_used = true;
        }
        bios.current = (uint16_t)(r->bx & 0xc1ff); bios.dac_bits = 6; bios.start_x = bios.start_y = 0;
        bios.scan = m->width; bios.bank[0] = bios.bank[1] = 0;
        bios.cleared = !(r->bx & 0x8000);
        bios.attr[0x10] = m->text ? 0 : 1;
        if (bios.cleared) { memset(vram, 0, sizeof(vram)); memset(low + 0xa0000, 0, 0x10000); }
        r->ax = ok; break; }
    case 0x4f03: r->bx = bios.current; r->ax = ok; break;
    case 0x4f04: {
        uint8_t *state = low + r->es * 16u + (r->bx & 0xffff);
        if (bios.no_state) { r->ax = 0x0100; break; }
        CHECK((r->cx & 0xffff) == 0x000f);
        if ((r->dx & 0xff) == 0) r->bx = (bios.state_bytes + 63) / 64;
        else if ((r->dx & 0xff) == 1) state_blob(state, false);
        else if ((r->dx & 0xff) == 2) state_blob(state, true);
        else { r->ax = failed; break; }
        r->ax = ok; break; }
    case 0x4f05:
        CHECK(bh == 0 && bl <= 1);
        if (bios.refuse_bank || (bios.refuse_bank_b && bl==1)) { r->ax = failed; break; }
        if ((r->dx & 0xffff) >= sizeof(vram) / (GRANULARITY * 1024u)) { r->ax = failed; break; }
        if (bl == 0) { window_sync(false); bios.bank[0] = r->dx & 0xffff; window_sync(true); }
        else bios.bank[1] = r->dx & 0xffff;
        r->ax = ok; break;
    case 0x4f06: bios.scan = r->cx & 0xffff; r->ax = ok; break;
    case 0x4f07: bios.start_x = r->cx & 0xffff; bios.start_y = r->dx & 0xffff; r->ax = ok; break;
    case 0x4f08:
        if (bl == 0) { if (!bios.dac8) { r->ax = failed; break; } bios.dac_bits = bh >= 8 ? 8 : 6; }
        r->bx = (uint32_t)bios.dac_bits << 8; r->ax = ok; break;
    case 0x4f09: {
        unsigned count = r->cx & 0xffff, first = r->dx & 0xffff;
        CHECK(count <= 256 && first <= 256 - count);
        if (bl == 0 || bl == 0x80) memcpy(bios.palette + first * 4, buffer, count * 4);
        else if (bl == 1) memcpy(buffer, bios.palette + first * 4, count * 4);
        else { r->ax = failed; break; }
        r->ax = ok; break; }
    case 0x4f0b:
        if (!bios.pixel_clock) { r->ax = 0x0100; break; }
        r->cx = r->cx / 250000u * 250000u; r->ax = ok; break; /* the PLL step of this model */
    case 0x4f10:
        if (!bios.dpms) { r->ax = 0x0100; break; }
        if (bl == 0) r->bx = 0x0710; else { if (bh == 2) { r->ax = failed; break; } bios.power = (uint8_t)bh; }
        r->ax = ok; break;
    case 0x4f11:
        if (!bios.panel) { r->ax = 0x0100; break; }
        CHECK(bl == 1);
        memset(buffer, 0, 32); put16(buffer, 1024); put16(buffer + 2, 768);
        r->ax = ok; break;
    case 0x4f15:
        if (!bios.ddc) { r->ax = 0x0100; break; }
        if (bl == 0) r->bx = 0x0102;
        else {
            static const uint8_t header[8] = {0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0};
            unsigned sum = 0;
            memset(buffer, 0, 128); memcpy(buffer, header, 8); buffer[18] = 1; buffer[19] = 3;
            for (unsigned i = 0; i < 127; i++) sum += buffer[i];
            buffer[127] = (uint8_t)(0x100 - (sum & 0xff) + (bios.edid_bad ? 1 : 0));
        }
        r->ax = ok; break;
    default: r->ax = 0x0100; break;
    }
    return 0;
}
static int port_read(void *ctx, uint16_t port, uint8_t *value)
{
    (void)ctx; port_count++;
    switch (port) {
    case 0x3da: bios.attr_data = false; *value = 0; break;
    case 0x3c1: *value = bios.attr[bios.attr_index & 31]; break;
    case 0x3c5: *value = bios.seq[bios.seq_index & 7]; break;
    case 0x3cf: *value = bios.gr[bios.gr_index & 15]; break;
    case 0x3cc: *value = bios.misc; break;
    default: CHECK(!"unexpected port read");
    }
    record('R', port, *value, 0, 0);
    return 0;
}
static int port_write(void *ctx, uint16_t port, uint8_t value)
{
    (void)ctx; port_count++;
    record('W', port, value, 0, 0);
    switch (port) {
    case 0x3c0:
        if (!bios.attr_data) bios.attr_index = value; else bios.attr[bios.attr_index & 31] = value;
        bios.attr_data = !bios.attr_data; break;
    case 0x3c1: bios.attr[bios.attr_index & 31] = value; break; /* SaveFonts restores through 3C1h, as upstream writes it */
    case 0x3c4: bios.seq_index = value; break;
    case 0x3c5: bios.seq[bios.seq_index & 7] = value; break;
    case 0x3ce: bios.gr_index = value; break;
    case 0x3cf: bios.gr[bios.gr_index & 15] = value; break;
    case 0x3c2: bios.misc = value; break;
    default: CHECK(!"unexpected port write");
    }
    return 0;
}
static void *real_alloc(void *ctx, unsigned pages, uint32_t *linear)
{
    (void)ctx;
    for (unsigned first = 0; first + pages <= 4; first++) {
        unsigned mask = ((1u << pages) - 1) << first;
        if (real_pages & mask) continue;
        real_pages |= mask; *linear = 0x12000 + first * 4096;
        memset(low + *linear, 0, pages * 4096u);
        return low + *linear;
    }
    return 0;
}
static void real_free(void *ctx, void *base, unsigned pages)
{
    (void)ctx;
    unsigned first = (unsigned)(((uint8_t *)base - (low + 0x12000)) / 4096);
    unsigned mask = ((1u << pages) - 1) << first;
    CHECK(first + pages <= 4 && (real_pages & mask) == mask);
    real_pages &= ~mask;
}
static const void *real_view(void *ctx, uint32_t linear) { (void)ctx; return linear < 0x100000 ? low + linear : 0; }
static int map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **mapped)
{
    (void)ctx; (void)bytes;
    bool framebuffer = kind == XDDX_MAP_FRAMEBUFFER;
    record('M', physical, bytes, framebuffer, 0);
    *mapped = 0;
    if (fail_map && kind == fail_map_kind) return -EIO;
    if (framebuffer) { *mapped = (void *)(uintptr_t)physical; return 0; } /* opaque token */
    CHECK(kind == XDDX_MAP_VGA);
    CHECK(physical == 0xa0000 && bytes == 0x10000);
    *mapped = low + 0xa0000;
    return 0;
}
static void unmap(void *ctx, enum xddx_map_kind kind, void *mapped, uint32_t bytes)
{ (void)ctx; (void)kind; (void)mapped; (void)bytes; }
static void *test_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    if (++alloc_count == fail_alloc_at) return 0;
    live_allocs++;
    return malloc(bytes);
}
static void test_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; CHECK(live_allocs); live_allocs--; free(p); }
static void test_log(void *ctx, const char *format, va_list ap)
{
    (void)ctx; log_lines++;
    vsnprintf(last_log, sizeof(last_log), format, ap);
}
static bool allowed(void *ctx, unsigned width, unsigned height) { (void)ctx; (void)height; return !(reject_800 && width == 800); }
static void panel(void *ctx, unsigned width, unsigned height) { (void)ctx; panel_notices++; panel_w = width; panel_h = height; }
static const struct xddx_services services = {
    .int10 = bios_int10, .real_alloc = real_alloc, .real_free = real_free, .real_view = real_view,
    .port_read = port_read, .port_write = port_write, .map = map, .unmap = unmap,
    .alloc = test_alloc, .free = test_free, .log = test_log, .mode_allowed = allowed, .panel = panel};

static void machine(void)
{
    memset(&bios, 0, sizeof(bios)); memset(low, 0, sizeof(low)); memset(vram, 0, sizeof(vram));
    bios.version = 0x0300; bios.state_bytes = 960; bios.total_blocks = 64; /* 4 MiB */
    bios.crtc_ok = bios.dpms = bios.pixel_clock = true;
    bios.current = 0x4118; bios.dac_bits = 6; bios.attr[0x10] = 1; bios.seq[1] = 0x01; bios.misc = 0x63;
    strcpy((char *)low + 0xc0100, "Model VBE BIOS"); strcpy((char *)low + 0xc0110, "Vendor");
    strcpy((char *)low + 0xc0120, "Product"); strcpy((char *)low + 0xc0130, "1.0");
    for (unsigned i = 0; i < MODES; i++) put16(low + 0xc0200 + i * 2, modes[i].number);
    put16(low + 0xc0200 + MODES * 2, 0xffff);
    event_count = int10_count = port_count = fail_int10_at = fail_alloc_at = alloc_count = 0;
    fail_map = false;
    log_lines = panel_notices = panel_w = panel_h = 0; reject_800 = false; real_pages = 0;
}
static void start(uint32_t class24, bool pci)
{
    struct vesa_ddx_pci function = {pci, 0x1023, 0x9440, class24};
    machine();
    CHECK(!vesa_ddx_open(&services, &function));
}
static void stop(void)
{
    vesa_ddx_shutdown();
    CHECK(!live_allocs && !real_pages);
}
static struct vesa_ddx_request request(unsigned number)
{
    const struct bios_mode *m = find(number);
    return (struct vesa_ddx_request){(uint16_t)number, m->width, m->height, m->bpp, m->lfb, 0};
}
static int set(unsigned number, struct vesa_ddx_result *out)
{
    struct vesa_ddx_request q = request(number);
    return vesa_ddx_set_mode(&q, out);
}
/* Expected-sequence cursor over the recorded events. */
static unsigned cursor;
static void expect(char kind, uint32_t a, uint32_t b)
{
    CHECK(cursor < event_count);
    struct event *e = &events[cursor++];
    if (e->kind != kind || e->a != a || (b != ~0u && e->b != b)) {
        fprintf(stderr, "expected %c %04x %04x at %u\n", kind, a, b, cursor - 1);
        CHECK(!"sequence");
    }
}
static void expect_int(uint32_t ax, uint32_t bx) { expect('I', ax, bx); }
/* VBESaveRestore: 4F04h, CX = 000Fh, DL = 0 size / 1 save / 2 restore. */
static void expect_state(unsigned dl)
{
    expect('I', 0x4f04, ~0u);
    CHECK(events[cursor - 1].c == 0x000f && events[cursor - 1].d == dl);
}
static void expect_end(void) { CHECK(cursor == event_count); }
static void mark(void) { cursor = event_count; }
/* vesa.c ReadSeq/WriteSeq/SeqReset as VESASaveScreen issues them. */
static void expect_savescreen(bool on)
{
    expect('W', 0x3c4, 1); expect('R', 0x3c5, ~0u);
    expect('W', 0x3c4, 0); expect('W', 0x3c5, 1);
    expect('W', 0x3c4, 1); expect('W', 0x3c5, on ? 0x01 : 0x21);
    expect('W', 0x3c4, 0); expect('W', 0x3c5, 3);
}
/* VESAPreInit with Option "NoDDC"/"DefaultRefresh" (the default request). */
static void expect_preinit(void)
{
    expect_int(0x4f00, ~0u);                              /* VBEExtendedInit */
    expect_int(0x4f00, ~0u);                              /* VBEGetVBEInfo */
    for (unsigned i = 0; i < MODES; i++) expect_int(0x4f01, ~0u); /* VBEFindSupportedDepths */
    expect_int(0x4f11, 0x0001);                           /* VBEReadPanelID (no DDC monitor) */
    for (unsigned i = 0; i < MODES; i++) expect_int(0x4f01, ~0u); /* VBEGetModePool */
}
/* VESAScreenInit of a linear screen that starts in a graphics mode. */
static void expect_screeninit(unsigned number, bool indexed_dac8)
{
    expect_int(0x4f00, ~0u);                              /* VBEExtendedInit */
    expect('M', LFB, 64u * 65536u);                       /* VESAMapVidMem: frame buffer */
    expect('M', 0xa0000, 0x10000);                        /*                VGA window */
    expect_int(0x4f03, ~0u);                              /* VESASaveRestore: VBEGetVBEMode */
    expect('R', 0x3da, ~0u); expect('W', 0x3c0, 0x30); expect('R', 0x3c1, ~0u); /* SaveFonts: ReadAttr(0x10) */
    expect_state(0);                                      /* VBESaveRestore(MODE_SAVE), no buffer yet: size */
    expect_state(1);                                      /*   and save */
    expect_state(1);                                      /* VESASaveRestore's own save into that buffer */
    expect_int(0x4f09, 0x0001);                           /* savedPal */
    expect_int(0x4f02, number | 0xc000);                  /* VESASetMode: LFB, keep memory */
    if (indexed_dac8) expect_int(0x4f08, 0x0800);
    expect_int(0x4f07, 0x0080);                           /* VESAAdjustFrame */
    expect_savescreen(false);                             /* "Blank the screen for aesthetic reasons" */
    expect_savescreen(true);                              /* the server unblanks */
    expect_int(0x4f03, ~0u); expect_int(0x4f01, ~0u);     /* glue read-back through VBEGetVBEMode/VBEGetModeInfo */
}
static void trace_is(const uint8_t *want, unsigned count)
{
    uint8_t got[64];
    unsigned n = vesa_ddx_trace(got, sizeof(got));
    CHECK(n == count && !memcmp(got, want, count));
    vesa_ddx_trace_reset();
}
#define TRACE(...) do { const uint8_t t_[] = {__VA_ARGS__}; trace_is(t_, sizeof(t_)); } while (0)

/* ---------------- cases ---------------- */
static void test_desktop_and_switch(void)
{
    struct vesa_ddx_result out;
    struct vesa_ddx_status st;
    start(0x030000, true);
    vesa_ddx_status(&st);
    CHECK(st.state == VESA_DDX_IDLE && st.pci_matched && !st.int10_calls);
    CHECK(!set(0x118, &out));
    mark(); cursor = 0;
    expect_preinit(); expect_screeninit(0x118, false); expect_end();
    TRACE(VESA_DDX_PROBE, VESA_DDX_PREINIT, VESA_DDX_SCREENINIT, VESA_DDX_SAVESCREEN);
    CHECK(out.current == 0xc118 && out.linear && out.dac_bits == 6 && !out.refresh_millihz);
    CHECK(log_lines >= 3 && log_lines < 16); /* upstream messages reach the log, the per-mode dump does not */
    CHECK((out.info[0] & 0x91) == 0x91 && out.info[18] == 0x00 && out.info[19] == 0x04 && out.info[25] == 32);
    CHECK(bios.current == 0xc118 && !bios.cleared && !bios.crtc_used && !(bios.seq[1] & 0x20));
    vesa_ddx_status(&st);
    CHECK(st.state == VESA_DDX_ACTIVE && st.mode == 0x118 && st.vbe_version == 0x0300 && st.vram_bytes == 4u << 20 && st.preinits == 1);
    /* Application/desktop change within the screen: VESASwitchMode -> VESASetMode, then AdjustFrame. */
    mark();
    CHECK(!set(0x115, &out));
    expect_int(0x4f02, 0xc115); expect_int(0x4f07, 0x0080); expect_int(0x4f03, ~0u); expect_int(0x4f01, ~0u); expect_end();
    TRACE(VESA_DDX_SWITCHMODE, VESA_DDX_ADJUSTFRAME);
    CHECK(out.current == 0xc115 && out.info[18] == 0x20 && out.info[19] == 0x03 && bios.scan == 800);
    /* Every 32-bit mode of the pool, with no further PreInit and no 4F06. */
    static const unsigned all[] = {0x112, 0x118, 0x115, 0x112};
    for (unsigned i = 0; i < 4; i++) {
        mark();
        CHECK(!set(all[i], &out) && out.current == (0xc000 | all[i]) && bios.current == (0xc000 | all[i]));
        expect_int(0x4f02, 0xc000 | all[i]); expect_int(0x4f07, 0x0080); expect_int(0x4f03, ~0u); expect_int(0x4f01, ~0u); expect_end();
    }
    vesa_ddx_status(&st);
    CHECK(st.preinits == 1 && st.calls[VESA_DDX_SWITCHMODE] == 5);
    /* A mode the hardware does not support is not in the pool (VBE_MODE_USABLE). */
    CHECK(set(0x122, &out) == -EOPNOTSUPP && bios.current == 0xc112);
    stop();
    puts("PASS vesa ddx: probe, PreInit, ScreenInit and SwitchMode sequences match vesa.c/vbe.c for a linear 32-bit desktop");
}
static void test_vt_switch(void)
{
    struct vesa_ddx_result out;
    start(0x030000, true);
    CHECK(vesa_ddx_leave_vt() == -ENODEV);
    bios.current = 0x4117; /* the loader's mode */
    CHECK(!set(0x118, &out));
    vesa_ddx_trace_reset();
    memset(bios.palette, 0x11, 64);
    mark();
    CHECK(!vesa_ddx_leave_vt());
    /* VESALeaveVT -> VESASaveRestore(MODE_RESTORE): 4F04 restore, then the saved mode without D11. */
    expect_int(0x4f04, ~0u); expect_int(0x4f02, 0x4117); expect_end();
    CHECK(events[cursor - 2].d == 2 && bios.current == 0x4117 && bios.palette[0] == 0);
    TRACE(VESA_DDX_LEAVEVT);
    struct vesa_ddx_status st; vesa_ddx_status(&st);
    CHECK(st.state == VESA_DDX_AWAY && vesa_ddx_dpms(0) == -ENODEV && vesa_ddx_leave_vt() == -ENODEV);
    /* The exclusive client programs the adapter itself. */
    bios.current = 0x13; bios.attr[0x10] = 0x41;
    mark();
    CHECK(!set(0x118, &out));
    /* VESAEnterVT -> VESASetMode(currentMode), VESAAdjustFrame. */
    expect_int(0x4f02, 0xc118); expect_int(0x4f07, 0x0080); expect_int(0x4f03, ~0u); expect_int(0x4f01, ~0u); expect_end();
    TRACE(VESA_DDX_ENTERVT);
    /* Away, then return to another mode of the same screen: still EnterVT. */
    CHECK(!vesa_ddx_leave_vt());
    mark();
    CHECK(!set(0x112, &out) && out.current == 0xc112);
    expect_int(0x4f02, 0xc112); expect_int(0x4f07, 0x0080); expect_int(0x4f03, ~0u); expect_int(0x4f01, ~0u); expect_end();
    TRACE(VESA_DDX_LEAVEVT, VESA_DDX_ENTERVT);
    /* VESACloseScreen: restore state and mode, then the saved palette during retrace. */
    mark();
    CHECK(!vesa_ddx_close_screen());
    expect_int(0x4f04, ~0u); expect_int(0x4f02, 0x4117); expect_int(0x4f09, 0x0080); expect_end();
    vesa_ddx_status(&st);
    CHECK(st.state == VESA_DDX_IDLE && real_pages == 0 && bios.current == 0x4117);
    stop();
    puts("PASS vesa ddx: LeaveVT restores the ScreenInit state, EnterVT sets the mode again, CloseScreen restores state and palette");
}
static void test_regeneration_and_cache(void)
{
    struct vesa_ddx_result out;
    struct vesa_ddx_status st;
    start(0x030000, true);
    bios.dac8 = true;
    CHECK(!set(0x118, &out));
    vesa_ddx_trace_reset();
    mark();
    /* Another depth is another X screen. Its PreInit runs first (a failure
     * leaves the running screen untouched), then CloseScreen and ScreenInit. */
    CHECK(!set(0x101, &out));
    expect_preinit();
    expect_state(2); expect_int(0x4f02, 0x4118); expect_int(0x4f09, 0x0080); /* VESACloseScreen */
    expect_screeninit(0x101, true); expect_end();
    TRACE(VESA_DDX_PROBE, VESA_DDX_PREINIT, VESA_DDX_CLOSESCREEN, VESA_DDX_SCREENINIT, VESA_DDX_SAVESCREEN);
    CHECK(out.current == 0xc101 && out.dac_bits == 8 && out.info[25] == 8 && bios.dac_bits == 8);
    /* Back: the cached configuration needs no PreInit. */
    mark();
    CHECK(!set(0x118, &out));
    expect_int(0x4f04, ~0u); expect_int(0x4f02, 0x4118); expect_int(0x4f09, 0x0080);
    expect_screeninit(0x118, false); expect_end();
    vesa_ddx_status(&st);
    CHECK(st.preinits == 2 && out.dac_bits == 6);
    /* Four configurations with three slots: the least recently used idle one is rebuilt. */
    CHECK(!set(0x111, &out) && !set(0x110, &out) && out.current == 0xc110);
    vesa_ddx_status(&st);
    CHECK(st.preinits == 4);
    CHECK(!set(0x101, &out));
    vesa_ddx_status(&st);
    CHECK(st.preinits == 5 && st.state == VESA_DDX_ACTIVE && st.mode == 0x101);
    CHECK(!set(0x11b, &out) && out.info[25] == 24 && out.current == 0xc11b);
    stop();
    puts("PASS vesa ddx: a depth change regenerates (CloseScreen + ScreenInit), configurations are cached, 15/16/24/32-bit pools");
}
static void test_palette_and_dac(void)
{
    struct vesa_ddx_result out;
    uint8_t table[1024];
    for (unsigned i = 0; i < 256; i++) { table[i * 4] = (uint8_t)(i & 63); table[i * 4 + 1] = (uint8_t)(63 - (i & 63)); table[i * 4 + 2] = 63; table[i * 4 + 3] = 0; }
    start(0x030000, true);
    CHECK(vesa_ddx_palette(0, 256, table, 6) == -ENODEV);
    CHECK(!set(0x103, &out) && out.dac_bits == 6); /* Capabilities bit 0 clear: no 4F08, 6-bit colormap */
    for (unsigned i = 0; i < event_count; i++) CHECK(events[i].kind != 'I' || events[i].a != 0x4f08);
    mark();
    CHECK(!vesa_ddx_palette(0, 256, table, 6));
    /* VESALoadPalette: one VBESetGetPaletteData(set, wait for retrace) for the contiguous run. */
    expect_int(0x4f09, 0x0080); expect_end();
    CHECK(events[cursor - 1].c == 256 && events[cursor - 1].d == 0);
    CHECK(bios.palette[4 * 5] == 5 && bios.palette[4 * 5 + 1] == 58 && bios.palette[4 * 5 + 2] == 63 && bios.palette[4 * 5 + 3] == 0);
    mark();
    CHECK(!vesa_ddx_palette(16, 4, table, 6));
    expect_int(0x4f09, 0x0080); expect_end();
    CHECK(events[cursor - 1].c == 4 && events[cursor - 1].d == 16);
    CHECK(vesa_ddx_palette(250, 7, table, 6) == -EINVAL && vesa_ddx_palette(0, 1, table, 7) == -EINVAL);
    stop();
    start(0x030000, true);
    bios.dac8 = true;
    CHECK(!set(0x103, &out) && out.dac_bits == 8 && bios.dac_bits == 8);
    CHECK(!vesa_ddx_palette(0, 256, table, 6));
    /* xf86HandleColormaps was given 8 significant bits: entries are scaled. */
    CHECK(bios.palette[4 * 63] == 255 && bios.palette[4 * 63 + 1] == 0 && bios.palette[4 * 5] == 20 && bios.palette[4 * 5 + 2] == 255);
    CHECK(!set(0x118, &out) && out.dac_bits == 6 && vesa_ddx_palette(0, 1, table, 6) == -ENODEV);
    stop();
    puts("PASS vesa ddx: 4F08 only with a switchable DAC, VESALoadPalette runs, colormap scaled to the DAC precision");
}
static void test_refresh(void)
{
    struct vesa_ddx_result out;
    /* 800x600 at 72 Hz (VESA DMT): 50.000 MHz, 1040 x 666. */
    uint8_t crtc[59] = {0};
    put16(crtc, 1040); put16(crtc + 2, 856); put16(crtc + 4, 976); put16(crtc + 6, 666); put16(crtc + 8, 637); put16(crtc + 10, 643);
    crtc[12] = 0; put32(crtc + 13, 50123000); put16(crtc + 17, 7236);
    struct vesa_ddx_request q = request(0x115);
    q.crtc = crtc;
    start(0x030000, true);
    bios.ddc = true;
    CHECK(!vesa_ddx_set_mode(&q, &out));
    cursor = 0;
    expect_int(0x4f00, ~0u); expect_int(0x4f00, ~0u);
    for (unsigned i = 0; i < MODES; i++) expect_int(0x4f01, ~0u);
    expect_int(0x4f15, 0x0000); expect_int(0x4f15, 0x0001); /* vbeProbeDDC, vbeReadEDID: no PanelID with a DDC monitor */
    for (unsigned i = 0; i < MODES; i++) expect_int(0x4f01, ~0u);
    /* Strict validation: VESASetModeParameters asks the BIOS for the clock of the one 800x600 mode of this depth. */
    expect_int(0x4f0b, 0x0000);
    CHECK(events[cursor - 1].c == 50123000 && events[cursor - 1].d == 0x115);
    expect_int(0x4f00, ~0u); expect('M', LFB, ~0u); expect('M', 0xa0000, ~0u); expect_int(0x4f03, ~0u);
    expect('R', 0x3da, ~0u); expect('W', 0x3c0, 0x30); expect('R', 0x3c1, ~0u);
    expect_state(0); expect_state(1); expect_state(1); expect_int(0x4f09, 0x0001);
    expect_int(0x4f02, 0xc915);                           /* D11: the CRTC block follows */
    CHECK(bios.crtc_used && !memcmp(bios.crtc, crtc, 13));
    /* PixelClock is the BIOS answer (250 kHz steps), RefreshRate = 100 * clock / (HTotal * VTotal), truncated. */
    CHECK((bios.crtc[13] | bios.crtc[14] << 8 | bios.crtc[15] << 16 | (uint32_t)bios.crtc[16] << 24) == 50000000u);
    CHECK((bios.crtc[17] | bios.crtc[18] << 8) == 7218);
    CHECK(out.refresh_millihz == 72188 && out.current == 0xc115);
    struct vesa_ddx_status st; vesa_ddx_status(&st);
    CHECK(st.edid && !panel_notices);
    /* The same size at the default refresh is another configuration (no D11). */
    CHECK(!set(0x115, &out) && !bios.crtc_used && !out.refresh_millihz && (bios.current & 0x0800) == 0);
    stop();
    /* "Some cards do not like setting the clock": retry without the block. */
    start(0x030000, true);
    bios.ddc = true; bios.crtc_ok = false;
    CHECK(!vesa_ddx_set_mode(&q, &out) && !out.refresh_millihz && bios.current == 0xc115);
    unsigned sets = 0;
    for (unsigned i = 0; i < event_count; i++) if (events[i].kind == 'I' && events[i].a == 0x4f02) { CHECK(events[i].b == (sets ? 0xc115u : 0xc915u)); sets++; }
    CHECK(sets == 2);
    stop();
    /* DDC read fails in the driver: no strict list, the Modeline still sets the timing (VBESetModeParameters). */
    start(0x030000, true);
    bios.ddc = true; bios.edid_bad = true; bios.panel = true;
    CHECK(!vesa_ddx_set_mode(&q, &out) && bios.crtc_used && out.refresh_millihz == 72188);
    vesa_ddx_status(&st);
    CHECK(!st.edid && st.panel_width == 1024 && st.panel_height == 768 && panel_notices == 1 && panel_w == 1024);
    stop();
    /* A BIOS without 4F0B keeps the requested clock. */
    start(0x030000, true);
    bios.ddc = true; bios.pixel_clock = false;
    CHECK(!vesa_ddx_set_mode(&q, &out) && out.refresh_millihz == 72365);
    stop();
    puts("PASS vesa ddx: explicit refresh through DDC strict validation, 4F0B clock, CRTC block, retry without it, PanelID");
}
static void test_dpms_and_blank(void)
{
    struct vesa_ddx_result out;
    start(0x030000, true);
    CHECK(vesa_ddx_dpms(3) == -ENODEV && vesa_ddx_blank(true) == -ENODEV);
    CHECK(!set(0x117, &out));
    static const unsigned bx[] = {0x0001, 0x0101, 0x0201, 0x0401};
    for (unsigned level = 0; level < 4; level++) {
        mark();
        int e = vesa_ddx_dpms(level);
        expect_int(0x4f10, bx[level]); expect_end(); /* VBEDPMSSet */
        CHECK(level == 2 ? e == -EIO : (!e && bios.power == (bx[level] >> 8)));
    }
    CHECK(vesa_ddx_dpms(4) == -EINVAL);
    bios.dpms = false;
    CHECK(vesa_ddx_dpms(3) == -EOPNOTSUPP);
    mark();
    CHECK(!vesa_ddx_blank(true) && (bios.seq[1] & 0x20));
    expect_savescreen(false); expect_end();
    CHECK(!vesa_ddx_blank(false) && !(bios.seq[1] & 0x20));
    stop();
    puts("PASS vesa ddx: VESADisplayPowerManagementSet states 0/1/2/4, unsupported BIOS, VESASaveScreen sequencer writes");
}
/* fx-hlplay round 4: VESAAdjustFrame for a present lease's page flip:
 * one 4F07h with BL=80h (during vertical retrace), CX the first pixel, DX
 * the first scan line (VBE 3.0 function 07h); no screen, no call. */
static void test_adjust_frame(void)
{
    struct vesa_ddx_result out;
    start(0x030000, true);
    CHECK(vesa_ddx_adjust_frame(0, 480) == -ENODEV);
    CHECK(!set(0x111, &out));
    mark();
    CHECK(!vesa_ddx_adjust_frame(0, 480));
    expect_int(0x4f07, 0x0080); expect_end();
    CHECK(bios.start_x == 0 && bios.start_y == 480);
    mark();
    CHECK(!vesa_ddx_adjust_frame(0, 0));
    expect_int(0x4f07, 0x0080); expect_end();
    CHECK(bios.start_y == 0);
    CHECK(vesa_ddx_adjust_frame(-1, 0) == -EINVAL && vesa_ddx_adjust_frame(0, 0x10000) == -EINVAL);
    struct vesa_ddx_status st; vesa_ddx_status(&st);
    CHECK(st.state == VESA_DDX_ACTIVE && st.calls[VESA_DDX_ADJUSTFRAME] >= 2);
    stop();
    puts("PASS vesa ddx: VESAAdjustFrame page flip, 4F07h BL=80h with CX/DX, refused without a screen");
}
static void test_banked(void)
{
    struct vesa_ddx_result out;
    static uint8_t frame[800 * 600];
    for (unsigned i = 0; i < sizeof(frame); i++) frame[i] = (uint8_t)(i * 7 + (i >> 9));
    start(0x030000, true);
    CHECK(!set(0x120, &out) && !out.linear && out.current == 0x8120); /* no D14 for a windowed mode */
    CHECK(vesa_ddx_shadow_write(640 * 480, frame, 1) == -EINVAL);
    mark();
    CHECK(!vesa_ddx_shadow_write(0, frame, 640 * 480));
    window_sync(false);
    CHECK(!memcmp(vram, frame, 640 * 480));
    /* VESAWindowWindowed: one VBEBankSwitch per granularity step that a row enters. */
    unsigned switches = 0, last = 0;
    for (unsigned i = cursor; i < event_count; i++) {
        CHECK(events[i].kind == 'I' && events[i].a == 0x4f05 && events[i].b == 0);
        CHECK(events[i].d > last); last = events[i].d; switches++;
    }
    CHECK(switches == (640 * 480 - 1) / (GRANULARITY * 1024) && last == switches);
    /* A partial update in the middle of the frame. */
    memset(frame + 123456, 0xee, 4000);
    CHECK(!vesa_ddx_shadow_write(123456, frame + 123456, 4000));
    window_sync(false);
    CHECK(!memcmp(vram, frame, 640 * 480));
    /* Whole-surface sync (the kernel's window task): nothing is written
     * for an unchanged frame, only the changed blocks otherwise. */
    uint32_t written = 1;
    mark();
    CHECK(!vesa_ddx_shadow_sync(frame, 640 * 480, false, &written) && !written && cursor == event_count);
    CHECK(!vesa_ddx_shadow_changed(frame, 640 * 480) && vesa_ddx_shadow_changed(frame, 640 * 480 - 4) && vesa_ddx_shadow_changed(frame + 1, 640 * 480));
    memset(frame + 200000, 0x3c, 300);
    CHECK(!vesa_ddx_shadow_sync(frame, 640 * 480, false, &written) && written >= 300 && written <= 300 + 512);
    window_sync(false);
    CHECK(!memcmp(vram, frame, 640 * 480));
    memset(vram, 0, sizeof(vram)); window_sync(true); /* the adapter lost its memory behind the shadow */
    CHECK(!vesa_ddx_shadow_sync(frame, 640 * 480, false, &written) && !written);
    CHECK(!vesa_ddx_shadow_sync(frame, 640 * 480, true, &written) && written == 640 * 480);
    window_sync(false);
    CHECK(!memcmp(vram, frame, 640 * 480));
    CHECK(vesa_ddx_shadow_sync(frame, 640 * 480 - 1, false, &written) == -EINVAL && vesa_ddx_shadow_sync(0, 640 * 480, false, 0) == -EINVAL);
    /* Leave and return: RestoreFonts resets the bank only with saved fonts; the mode set does. */
    CHECK(!vesa_ddx_leave_vt() && !set(0x120, &out));
    CHECK(!vesa_ddx_shadow_write(0, frame, 640 * 480));
    window_sync(false);
    CHECK(!memcmp(vram, frame, 640 * 480));
    /* A dual-window mode switches window B as well (bankSwitchWindowB). */
    CHECK(!set(0x121, &out) && out.current == 0x8121);
    mark();
    CHECK(!vesa_ddx_shadow_write(0, frame, 800 * 600));
    window_sync(false);
    CHECK(!memcmp(vram, frame, 800 * 600));
    unsigned a = 0, b = 0;
    for (unsigned i = cursor; i < event_count; i++) { if (events[i].b == 0) a++; else if (events[i].b == 1) b++; }
    CHECK(a && a == b && bios.bank[1] == bios.bank[0]);
    struct vesa_ddx_status st; vesa_ddx_status(&st);
    CHECK(st.calls[VESA_DDX_SHADOWUPDATE] == 6);
    /* Exclusive clients can write every VRAM page, independent of the
     * desktop shadow size and the guest's changed logical scanline. */
    memset(frame,0x6b,4096);
    CHECK(!vesa_ddx_window_write(0x10000-128,frame,4096));window_sync(false);
    CHECK(!memcmp(vram+0x10000-128,frame,4096));
    CHECK(!vesa_ddx_window_write(sizeof(vram)-4096,frame,4096));window_sync(false);
    CHECK(!memcmp(vram+sizeof(vram)-4096,frame,4096));
    CHECK(vesa_ddx_window_write(UINT32_MAX,frame,2)==-EINVAL);
    CHECK(vesa_ddx_window_write(sizeof(vram),frame,1)==-EINVAL);
    CHECK(!vesa_ddx_window_write(0,NULL,800*600));window_sync(false);
    for (unsigned i=0;i<800*600;i++) CHECK(!vram[i]);
    void *parked=0;uint32_t aperture_bytes=0;
    CHECK(!vesa_ddx_window_park(&parked,&aperture_bytes) && parked==low+0xa0000 && aperture_bytes==65536);
    CHECK(!bios.bank[0] && !bios.bank[1]);
    bios.refuse_bank=true;
    uint8_t before=low[0xa0000];
    CHECK(vesa_ddx_window_write(70000,frame,4096)==-EIO && low[0xa0000]==before);
    bios.refuse_bank=false;CHECK(!vesa_ddx_window_write(70000,frame,4096));bios.refuse_bank=true;
    CHECK(vesa_ddx_window_park(&parked,&aperture_bytes)==-EIO && !parked && !aperture_bytes);
    bios.refuse_bank=false;CHECK(!vesa_ddx_window_park(&parked,&aperture_bytes));
    bios.refuse_bank_b=true;
    CHECK(vesa_ddx_window_write(70000,frame,4096)==-EIO && bios.bank[0]==4 && !bios.bank[1]);
    bios.refuse_bank_b=false;
    CHECK(!vesa_ddx_window_park(&parked,&aperture_bytes) && !bios.bank[0] && !bios.bank[1]);
    /* A linear screen has no shadow: the compositor owns the pixels. */
    CHECK(!set(0x101, &out) && vesa_ddx_shadow_write(0, frame, 16) == -ENODEV && vesa_ddx_shadow_sync(frame, 640 * 480, true, 0) == -ENODEV);
    stop();
    puts("PASS vesa ddx: windowed frame buffer through ShadowFB, VESAWindowWindowed and VESABankSwitch (windows A and B)");
}
static void test_text_fonts(void)
{
    struct vesa_ddx_result out;
    start(0x030000, true);
    /* The adapter starts in text mode 3: SaveFonts copies planes 2 and 3 through the VGA window. */
    bios.current = 3; bios.attr[0x10] = 0x0c; bios.seq[2] = 0x03; bios.seq[4] = 0x02; bios.gr[4] = 0; bios.gr[5] = 0x10; bios.gr[6] = 0x0e;
    for (unsigned i = 0; i < 0x10000; i++) low[0xa0000 + i] = (uint8_t)(i ^ (i >> 8));
    memcpy(saved_window, low + 0xa0000, 0x10000);
    CHECK(!set(0x118, &out));
    unsigned i = 0;
    while (i < event_count && !(events[i].kind == 'W' && events[i].a == 0x3c2)) i++;
    cursor = i;
    expect('W', 0x3c2, 0x63);                              /* WriteMiscOut(miscOut | 1) */
    expect('W', 0x3c4, 1); expect('R', 0x3c5, ~0u);        /* scrn = ReadSeq(1) | 0x20 */
    expect('W', 0x3c4, 0); expect('W', 0x3c5, 1);          /* SeqReset(TRUE) */
    expect('W', 0x3c4, 1); expect('W', 0x3c5, 0x21);
    expect('W', 0x3c4, 0); expect('W', 0x3c5, 3);          /* SeqReset(FALSE) */
    expect('R', 0x3da, ~0u); expect('W', 0x3c0, 0x30); expect('W', 0x3c0, 0x01); /* WriteAttr(0x10, 1) */
    expect('W', 0x3c4, 2); expect('W', 0x3c5, 4); expect('W', 0x3c4, 4); expect('W', 0x3c5, 6);
    expect('W', 0x3ce, 4); expect('W', 0x3cf, 2); expect('W', 0x3ce, 5); expect('W', 0x3cf, 0); expect('W', 0x3ce, 6); expect('W', 0x3cf, 5);
    expect('W', 0x3c4, 2); expect('W', 0x3c5, 8); expect('W', 0x3c4, 4); expect('W', 0x3c5, 6);
    expect('W', 0x3ce, 4); expect('W', 0x3cf, 3); expect('W', 0x3ce, 5); expect('W', 0x3cf, 0); expect('W', 0x3ce, 6); expect('W', 0x3cf, 5);
    CHECK(bios.seq[2] == 0x03 && bios.seq[4] == 0x02 && bios.gr[5] == 0x10 && bios.gr[6] == 0x0e && bios.misc == 0x63);
    /* LeaveVT: mode 3 again through 4F02, then RestoreFonts writes both planes back. */
    memset(low + 0xa0000, 0, 0x10000);
    mark();
    CHECK(!vesa_ddx_leave_vt());
    expect_int(0x4f04, ~0u); expect_int(0x4f02, 0x0003);
    CHECK(bios.current == 3 && !memcmp(low + 0xa0000, saved_window, 8192));
    CHECK(bios.seq[2] == 0x03 && bios.seq[4] == 0x02 && bios.gr[6] == 0x0e);
    stop();
    puts("PASS vesa ddx: SaveFonts/RestoreFonts register sequence and font planes for a text-mode start");
}
static void test_adapters(void)
{
    struct vesa_ddx_result out;
    struct vesa_ddx_status st;
    /* Upstream vesa_device_match: any vendor, class 0x030000 exactly. */
    static const struct { uint32_t class24; bool pci, match; } cases[] = {
        {0x030000, true, true}, {0x030001, true, false}, {0x038000, true, false}, {0x030100, true, false}, {0, false, false}};
    for (unsigned i = 0; i < 5; i++) {
        start(cases[i].class24, cases[i].pci);
        vesa_ddx_status(&st);
        CHECK(st.pci_matched == cases[i].match);
        /* Every adapter with a VBE BIOS is still driven (entity without PCI data). */
        CHECK(!set(0x118, &out) && out.current == 0xc118);
        stop();
    }
    /* VBE 1.2: no DDC and no state save (major <= 1), restore is the saved mode only. */
    start(0x030000, true);
    bios.version = 0x0102;
    CHECK(!set(0x118, &out));
    for (unsigned i = 0; i < event_count; i++) CHECK(events[i].kind != 'I' || (events[i].a != 0x4f04 && events[i].a != 0x4f15));
    mark();
    CHECK(!vesa_ddx_leave_vt());
    expect_int(0x4f02, 0x4118); expect_end();
    stop();
    /* A BIOS without 4F04, and one whose state does not fit the real-mode pages. */
    for (unsigned big = 0; big < 2; big++) {
        start(0x030000, true);
        if (big) bios.state_bytes = 9000; else bios.no_state = true;
        CHECK(!set(0x118, &out) && !vesa_ddx_leave_vt() && bios.current == 0x4118);
        CHECK(!set(0x117, &out) && out.current == 0xc117);
        stop();
    }
    /* The monitor section (display catalogue) prunes sizes; no usable mode is a clean refusal. */
    start(0x030000, true);
    reject_800 = true;
    CHECK(set(0x115, &out) == -EOPNOTSUPP && !set(0x118, &out));
    stop();
    start(0x030000, true);
    put16(low + 0xc0200, 0xffff); /* empty mode list */
    CHECK(set(0x118, &out) == -EOPNOTSUPP);
    vesa_ddx_status(&st);
    CHECK(st.state == VESA_DDX_IDLE);
    stop();
    start(0x030000, true);
    struct vesa_ddx_request bad = request(0x118);
    bad.bpp = 4;
    CHECK(vesa_ddx_set_mode(&bad, &out) == -EINVAL && vesa_ddx_set_mode(0, &out) == -EINVAL && !int10_count);
    stop();
    CHECK(set(0x118, &out) == -ENODEV);
    puts("PASS vesa ddx: PCI class match, non-PCI entity, VBE 1.2, missing or oversized 4F04 state, catalogue pruning, empty list");
}
static void test_faults(void)
{
    struct vesa_ddx_result out;
    struct vesa_ddx_status st;
    /* Both mapping kinds use the shared errno/out-pointer contract. A
     * refused map must stop subsequent BIOS/port access and remain retryable. */
    for (unsigned kind = XDDX_MAP_FRAMEBUFFER; kind <= XDDX_MAP_VGA; kind++) {
        start(0x030000, true);
        fail_map = true;
        fail_map_kind = (enum xddx_map_kind)kind;
        CHECK(set(0x118, &out) == -EIO);
        CHECK(events[event_count - 1].kind == 'M');
        unsigned calls = int10_count, ports = port_count;
        vesa_ddx_forget();
        CHECK(int10_count == calls && port_count == ports);
        fail_map = false;
        CHECK(!set(0x118, &out));
        stop();
    }
    /* Transport failure at every INT 10h call of first use, leave and return:
     * the error is returned and nothing else touches the hardware. */
    unsigned total = 0, tried = 0;
    start(0x030000, true);
    bios.dac8 = true;
    CHECK(!set(0x101, &out) && !vesa_ddx_leave_vt() && !set(0x103, &out) && !set(0x118, &out));
    total = int10_count;
    stop();
    for (unsigned at = 1; at <= total; at++) {
        start(0x030000, true);
        bios.dac8 = true;
        fail_int10_at = at;
        int e = set(0x101, &out);
        if (!e) e = vesa_ddx_leave_vt();
        if (!e) e = set(0x103, &out);
        if (!e) e = set(0x118, &out);
        CHECK(e == -ETIMEDOUT && int10_count == at);
        unsigned ports = port_count;
        /* The service reports the fault; the driver forgets the screen without hardware access. */
        vesa_ddx_forget();
        CHECK(int10_count == at && port_count == ports);
        vesa_ddx_status(&st);
        CHECK(st.state == VESA_DDX_IDLE);
        fail_int10_at = 0;
        CHECK(!set(0x118, &out) && out.current == 0xc118); /* a fresh ScreenInit works */
        stop();
        tried++;
    }
    CHECK(tried == total && total > 60);
    /* Allocation failure at every allocation: an error, never a crash or a leak. */
    start(0x030000, true);
    CHECK(!set(0x101, &out) && !set(0x118, &out));
    unsigned allocations = alloc_count, refused = 0;
    stop();
    for (unsigned at = 1; at <= allocations; at++) {
        start(0x030000, true);
        fail_alloc_at = at;
        int e = set(0x101, &out);
        if (!e) e = set(0x118, &out);
        if (e) { CHECK(e == -ENOMEM || e == -EIO || e == -EOPNOTSUPP); refused++; }
        fail_alloc_at = 0;
        vesa_ddx_forget();
        stop();
    }
    CHECK(refused > allocations / 2);
    puts("PASS vesa ddx: transport fault at each BIOS call and allocation failure at each allocation are contained");
}

static uint64_t monotonic_ns(void)
{
    struct timespec now;CHECK(!clock_gettime(CLOCK_MONOTONIC,&now));
    return (uint64_t)now.tv_sec*1000000000u+(unsigned)now.tv_nsec;
}
static void benchmark(void)
{
    /* Host CPU/model cost only. The BIOS callback copies RAM for a bank
     * change; it cannot model ISA/PCI wait states or real firmware time. */
    static uint8_t surface[800*600*2];
    const unsigned numbers[]={0x121,0x123};
    for (unsigned m=0;m<2;m++) {
        start(0x030000,true);struct vesa_ddx_result out;CHECK(!set(numbers[m],&out));
        unsigned bytes=800*600*(m+1),rounds=300;uint32_t written;
        memset(surface,0,bytes);CHECK(!vesa_ddx_shadow_sync(surface,bytes,true,&written));
        for (unsigned load=0;load<3;load++) {
            uint64_t total_written=0;unsigned calls=int10_count;
            uint64_t begin=monotonic_ns();
            for (unsigned i=0;i<rounds;i++) {
                event_count=0;
                if (load==1) surface[(i*4096u)%bytes]^=1;
                if (load==2) memset(surface,(int)i,bytes);
                bool changed=vesa_ddx_shadow_changed(surface,bytes);
                if (changed) {
                    CHECK(!vesa_ddx_shadow_sync(surface,bytes,false,&written));total_written+=written;
                    void *p;uint32_t n;CHECK(!vesa_ddx_window_park(&p,&n));
                }
            }
            uint64_t ns=monotonic_ns()-begin;
            printf("window sync model: bpp=%u load=%s rounds=%u ns_per_round=%llu cpu_pct_at_30hz=%.3f written_per_second=%llu bios_calls_per_second=%.1f\n",
                   (m+1)*8,load==0 ? "unchanged" : load==1 ? "256-byte" : "full",rounds,
                   (unsigned long long)(ns/rounds),(double)ns/rounds*30/10000000,
                   (unsigned long long)(total_written*30/rounds),(int10_count-calls)*30.0/rounds);
        }
        stop();
    }
}
int main(int argc,char **argv)
{
    if (argc==2) { CHECK(!strcmp(argv[1],"--benchmark"));benchmark();return 0; }
    /* Preserve the per-group evidence even when a sanitizer aborts at exit. */
    setvbuf(stdout, NULL, _IONBF, 0);
    test_desktop_and_switch();
    test_vt_switch();
    test_regeneration_and_cache();
    test_palette_and_dac();
    test_refresh();
    test_dpms_and_blank();
    test_adjust_frame();
    test_banked();
    test_text_fonts();
    test_adapters();
    test_faults();
    return 0;
}

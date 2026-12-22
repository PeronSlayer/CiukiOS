/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 2: real Glide3x sessions on the host. The Glide3x sst1
 * (Voodoo Graphics) or cvg (Voodoo2) client build of sdk/voodoo/glide
 * (recipe.py: the listed store seam and LFB window changes, the glue in
 * place of the init library), compiled -m32 with CIUKI_GLIDE_SST1 or
 * CIUKI_GLIDE_CVG, talks to the kernel owner (src/kernel/drivers/video/
 * voodoo/voodoo_{owner,verify,hw}.c) through voodoo_owner_control with a
 * copied record, as the kernel binding copies it, and the owner drives the
 * chip model of tests/host/voodoo_model.h. The board window is 32 MiB of
 * address space with only [2 MiB, 4 MiB) accessible (glue.h): the register
 * and texture apertures fault if Glide bypassed its store seam, and the
 * LFB aperture [4 MiB, 8 MiB) is the kernel's trapped range (fx-tdfxfin
 * Part 11): every access through grLfbLock's returned pointer faults and
 * the kernel executor (tests/host/user_trap_host.c, the kernel's trap path)
 * replays it on the board through the owner, one operand at a time.
 * Scenarios: fullscreen (relay, clear, flat triangles, swap, region read,
 * direct LFB write/read locks with deferred stores, aux lock, refused locks,
 * texture download and a textured triangle, gamma, ring wraps on Voodoo2,
 * close), windowed (no relay, the front-buffer copy of the windowed path).
 * Round 4: the chip model computes the pixel pipeline (voodoo_model.h), so
 * the Gouraud, lower-left-origin and textured triangles are checked pixel
 * by pixel against colours worked out from the vertices (xcheck). */
#include "voodoo_transport.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <glide.h>
#include <glideutl.h>
#include "glue.h"
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "user_trap_host.h"

#if defined(CIUKI_GLIDE_CVG)
#define CHIP_CVG 1
#define CHIP_NAME "cvg"
#else
#define CHIP_CVG 0
#define CHIP_NAME "sst1"
#endif
#define PID 77u

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct vm m;
static struct voodoo_owner owner;
struct desk { int acquires, releases, refuse; };
static struct desk desk;
static unsigned commands[32];
static int last_error;
/* Register stores the model counted outside the FIFO before the session's
 * streams started (the kernel owner's own OPEN sequence, not Glide's). */
static uint64_t open_fifo_violations;
static int desk_acquire(void *c) { struct desk *d = c; if (d->refuse) return -16; d->acquires++; return 0; }
static void desk_release(void *c) { struct desk *d = c; d->releases++; }

/* The kernel binding copies the record in and back (abi.h
 * CIUKI_DRM_VOODOO_TOKEN): the owner never sees the client's memory. */
static int transport(unsigned command, void *record, uint32_t bytes)
{
    void *k = NULL;
    if (command >= 0x50u && command < 0x70u) commands[command - 0x50u]++;
    if (bytes) {
        k = malloc(bytes);
        memcpy(k, record, bytes);
    }
    /* The kernel's own bring-up at OPEN renders anywhere (memory sizing);
     * the safety counters cover what follows it, Glide's streams. */
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI)) m.check = 0;
    int e = voodoo_host_control(&owner, PID, command, k, bytes);
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI) && !e) {
        m.check = 1;
        open_fifo_violations = m.fifo_violations;
    }
    if (bytes) {
        memcpy(record, k, bytes);
        free(k);
    }
    if (e && !last_error) {
        last_error = e;
        /* the refused submission, for the log: records with their
         * addresses, packets with their headers */
        const uint32_t *w = (const uint32_t *)record;
        fprintf(stderr, "  refused command 0x%x bytes %u error %d why=%s\n", command, bytes, e,
                owner.verifier.why ? owner.verifier.why : "-");
        if (command == CM_VOODOO_RECORDS && bytes >= 8u)
            for (uint32_t k = 0; k + 1u < w[0] && k < 4096u; k += 2u) {
                uint32_t at = w[2 + k] & 0xffffffu;
                if (at >= 0x800000u || at < 0x400000u)
                    fprintf(stderr, "    record %u: at=0x%06x%s value=0x%08x reg=0x%02x chip=%u\n", k / 2u, at,
                            (w[2 + k] >> 24) ? " (16-bit)" : "", w[3 + k], (at >> 2) & 0xffu, (at >> 10) & 0xfu);
            }
        if (command == CM_VOODOO_PACKETS && bytes >= 8u)
            for (uint32_t at = 0, n = 0; at < w[0]; at += n) {
                n = voodoo_packet_words(w + 2 + at, w[0] - at);
                uint32_t h = w[2 + at];
                if ((h & 7u) == 1u || (h & 7u) == 4u) {
                    fprintf(stderr, "    packet %u type %u reg=0x%02x chip=%u header=0x%08x:", at, h & 7u, (h >> 3) & 0xffu,
                            (h >> 11) & 0xfu, h);
                    for (uint32_t i = 0, k = 1; k < n && i < 64u; i++) {
                        if ((h & 7u) == 4u && !((h >> (15u + i)) & 1u)) { if (i >= 14u) break; continue; }
                        fprintf(stderr, " [0x%02x]=0x%08x", ((h >> 3) & 0xffu) + ((h & 7u) == 4u || (h & (1u << 15)) ? i : 0u),
                                w[2 + at + k]);
                        k++;
                    }
                    fprintf(stderr, "\n");
                } else fprintf(stderr, "    packet %u type %u header=0x%08x words=%u\n", at, h & 7u, h, n);
                if (!n) { fprintf(stderr, "    malformed at %u header 0x%08x\n", at, h); break; }
            }
    }
    return e;
}

static unsigned char *window_map(void)
{
    unsigned char *w = mmap(NULL, CM_VOODOO_GLIDE_WINDOW_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (w == MAP_FAILED) return NULL;
    if (mprotect(w + CM_VOODOO_GLIDE_RAM_FIRST, CM_VOODOO_GLIDE_RAM_END - CM_VOODOO_GLIDE_RAM_FIRST,
                 PROT_READ | PROT_WRITE)) return NULL;
    return w;
}

static uint32_t pixel(int buffer, uint32_t x, uint32_t y)
{
    uint32_t at;
    return vm_phys(&m, buffer, x, y, &at) ? vm_fb_load16(&m, at) : 0xdeadu;
}
/* front = what the monitor shows: buffer 0 of vm_phys is m.displayed. */
static int monitor_3d(void) { return (m.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU) != 0; }

typedef struct { float x, y; } xy_t;
typedef struct { float x, y, oow, sow, tow; } xyst_t;

static void setup(int fb, int tmus, int t0, int t1)
{
    vm_init(&m, CHIP_CVG, DAC_ICS, fb, tmus, t0, t1);
    struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    struct voodoo_display d = {&desk, desk_acquire, desk_release};
    memset(&desk, 0, sizeof(desk));
    memset(commands, 0, sizeof(commands));
    last_error = 0;
    CHECK(voodoo_owner_claim(&owner, &io, CHIP_CVG ? 0x0002 : 0x0001, 2, &d) == 0);
    user_trap_host_voodoo(&owner, PID);
}

static void safety(const char *when)
{
    const struct cm_voodoo_glide_stats *s = &cm_voodoo_glide_stats;
    CHECK(m.outside == 0);
    CHECK(m.fifo_hits == 0);
    CHECK(m.lock_violations == 0);
    CHECK(m.init_violations == 0);
    CHECK(m.fifo_violations == open_fifo_violations);
    CHECK(m.unknown_packets == 0);
    CHECK(owner.stats.refused == 0);
    CHECK(owner.verifier.stats.refused == 0);
    CHECK(s->stray == 0);
    CHECK(s->float_lvalues == 0);
    CHECK(cm_voodoo_glide_error() == 0);
    CHECK(last_error == 0);
    if (owner.verifier.why || last_error || cm_voodoo_glide_error())
        fprintf(stderr, "  %s %s: verifier=%s owner_error=%d glue_error=%d lost=%s\n", CHIP_NAME, when,
                owner.verifier.why ? owner.verifier.why : "-", last_error, cm_voodoo_glide_error(),
                owner.lost_reason ? owner.lost_reason : "-");
}

static void flat(float x0, float y0, float x1, float y1, float x2, float y2, GrColor_t argb)
{
    xy_t a = {x0, y0}, b = {x1, y1}, c = {x2, y2};
    grConstantColorValue(argb);
    grDrawTriangle(&a, &b, &c);
}

/* fx-voodoo12 round 4: expected pixels from the vertices and the chip's
 * documented arithmetic, not read back from the model. A pixel is judged
 * only when its centre lies at least 1 pixel inside every edge or outside
 * one (the edge fill rule does not enter). Its colour is the plane through
 * the vertex colours at the pixel centre (Glide always sets SST_PARMADJUST,
 * sst1 gglide.c:869, cvg gglide.c:1345, which moves the 12.12 iterators to
 * the first pixel centre), the iterator's 8-bit integer part, then RGB565 by
 * truncation (grDitherMode(GR_DITHER_DISABLE)). Vertices and colours are
 * chosen so every value is exact in binary. */
struct xtri { double x[3], y[3], c[3][3]; };
static int xside(const struct xtri *t, double px, double py)
{
    double area = (t->x[1] - t->x[0]) * (t->y[2] - t->y[0]) - (t->y[1] - t->y[0]) * (t->x[2] - t->x[0]);
    int in = 1;
    for (int k = 0; k < 3; k++) {
        int a = k, b = (k + 1) % 3;
        double ex = t->x[b] - t->x[a], ey = t->y[b] - t->y[a], len = sqrt(ex * ex + ey * ey);
        double d = (ex * (py - t->y[a]) - ey * (px - t->x[a])) / len * (area < 0 ? -1.0 : 1.0);
        if (d <= -1.0) return -1;
        if (d < 1.0) in = 0;
    }
    return in;
}
static uint32_t x565(const struct xtri *t, double px, double py)
{
    double det = (t->x[1] - t->x[0]) * (t->y[2] - t->y[0]) - (t->x[2] - t->x[0]) * (t->y[1] - t->y[0]);
    uint32_t c8[3];
    for (int c = 0; c < 3; c++) {
        double d1 = t->c[1][c] - t->c[0][c], d2 = t->c[2][c] - t->c[0][c];
        double ddx = (d1 * (t->y[2] - t->y[0]) - d2 * (t->y[1] - t->y[0])) / det;
        double ddy = (d2 * (t->x[1] - t->x[0]) - d1 * (t->x[2] - t->x[0])) / det;
        double v = floor(t->c[0][c] + ddx * (px - t->x[0]) + ddy * (py - t->y[0]));
        c8[c] = (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    return (c8[0] >> 3) << 11 | (c8[1] >> 2) << 5 | (c8[2] >> 3);
}
/* Screen rows [y0, y0 + h) of buffer `buf`; flip: drawn with
 * GR_ORIGIN_LOWER_LEFT (fbzMode Y origin, screen row = 479 - Glide y).
 * want(x, y) gives an inside pixel's colour (Glide coordinates). */
static unsigned xcheck(const char *what, int buf, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, const struct xtri *t,
                       uint32_t (*want)(const struct xtri *, double, double), uint32_t outside, int flip)
{
    unsigned inside = 0, bad = 0;
    for (uint32_t y = y0; y < y0 + h; y++)
        for (uint32_t x = x0; x < x0 + w; x++) {
            double px = x + 0.5, py = flip ? (double)(479u - y) + 0.5 : y + 0.5;
            int side = xside(t, px, py);
            uint32_t got = pixel(buf, x, y), exp;
            if (side > 0) { exp = want(t, px, py); inside++; }
            else if (side < 0) exp = outside;
            else continue;
            if (got != exp && bad++ < 4)
                fprintf(stderr, "  %s %s: (%u,%u) = 0x%04x, expected 0x%04x\n", CHIP_NAME, what, x, y, got, exp);
        }
    CHECK(bad == 0);
    return inside;
}
static uint32_t want_yellow(const struct xtri *t, double px, double py) { (void)t; (void)px; (void)py; return 0xffe0u; }
static uint16_t texels[64];
/* 8x8 texture over a 64-pixel leg with s, t 0..256: texel = pixel offset / 8
 * (Glide 3 window coordinates, point sampled: gsst.c:984 the default) */
static uint32_t want_texel(const struct xtri *t, double px, double py)
{
    return texels[(unsigned)((py - t->y[0]) / 8.0) * 8u + (unsigned)((px - t->x[0]) / 8.0)];
}

static void scenario_fullscreen(void)
{
    setup(CHIP_CVG ? 4 : 2, CHIP_CVG ? 2 : 1, CHIP_CVG ? 4 : 2, CHIP_CVG ? 4 : 0);
    unsigned char *w = window_map();
    CHECK(w != NULL);
    if (!w) return;
    memset(&cm_voodoo_glide_stats, 0, sizeof(cm_voodoo_glide_stats));
    struct cm_voodoo_glide_io gio = {transport, w, CM_VOODOO_OPEN_FULLSCREEN};
    cm_voodoo_glide_bind(&gio);

    grGlideInit();
    grSstSelect(0);
    FxI32 v = 0;
    CHECK(grGet(GR_NUM_BOARDS, sizeof(v), &v) == sizeof(v) && v == 1);
    CHECK(grGet(GR_NUM_TMU, sizeof(v), &v) == sizeof(v) && v == m.tmus);
    CHECK(grGet(GR_MEMORY_FB, sizeof(v), &v) == sizeof(v) && v == m.fb_mb << 20);
    CHECK(grGet(GR_MEMORY_TMU, sizeof(v), &v) == sizeof(v) && v == m.tmu_mb[0] << 20);
    const char *hw = grGetString(GR_HARDWARE);
    CHECK(hw && strstr(hw, CHIP_CVG ? "Voodoo2" : "Voodoo"));

    GrContext_t ctx = grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB,
                                   GR_ORIGIN_UPPER_LEFT, 2, 1);
    CHECK(ctx != 0);
    if (!ctx) { fprintf(stderr, "  %s: grSstWinOpen failed (owner error %d)\n", CHIP_NAME, last_error); return; }
    m.check = 1;
    open_fifo_violations = m.fifo_violations;
    CHECK(owner.state == VOODOO_SESSION && owner.fullscreen && monitor_3d());
    CHECK(desk.acquires == 1);
    /* round 3: QUERY reports the memory from the kernel's detection, no probe OPEN */
    CHECK(commands[CM_VOODOO_OPEN_VIDEO - 0x50] == 1 && cm_voodoo_glide_stats.probe_opens == 0);
    CHECK(owner.stats.detects == 1 && commands[CM_VOODOO_QUERY_VIDEO - 0x50] >= 1);

    /* flat triangles (Glide 3 vertex layout, constant colour) */
    grVertexLayout(GR_PARAM_XY, 0, GR_PARAM_ENABLE);
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT,
                   GR_COMBINE_OTHER_NONE, FXFALSE);
    grColorMask(FXTRUE, FXFALSE);
    grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
    grRenderBuffer(GR_BUFFER_BACKBUFFER);
    grBufferClear(0xff0000ffu, 0, 0xffff);                  /* blue */
    flat(100, 100, 300, 100, 100, 300, 0xff00ff00u);        /* green */
    flat(400, 300, 600, 300, 600, 450, 0xffff0000u);        /* red */
    grFinish();
    CHECK(pixel(1, 150, 150) == 0x07e0u);
    if (pixel(1, 150, 150) != 0x07e0u)
        fprintf(stderr, "  %s: pixel 0x%04x fbzColorPath=0x%08x color0=0x%08x color1=0x%08x fbzMode=0x%08x\n", CHIP_NAME,
                pixel(1, 150, 150), m.fbi[VR_FBZCOLORPATH], m.fbi[VR_C0], m.fbi[VR_C1], m.fbi[VR_FBZMODE]);
    CHECK(pixel(1, 580, 320) == 0xf800u);
    CHECK(pixel(1, 50, 50) == 0x001fu);
    CHECK(pixel(1, 639, 479) == 0x001fu);
    CHECK(m.draws >= 2);
    safety("triangles");

    /* round 4: a Gouraud triangle with exact colours: the iterated colour as
     * the local one (GR_COMBINE_FUNCTION_LOCAL, LOCAL_ITERATED: Glide's
     * SST_CC_ZERO_OTHER | SST_CC_ADD_CLOCAL), gradients 255/16, 255/32, 4 */
    {
        typedef struct { float x, y, r, g, b; } xyrgb_t;
        grVertexLayout(GR_PARAM_RGB, offsetof(xyrgb_t, r), GR_PARAM_ENABLE);
        grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_ITERATED,
                       GR_COMBINE_OTHER_NONE, FXFALSE);
        grDitherMode(GR_DITHER_DISABLE);
        xyrgb_t a = {300, 200, 0, 0, 0}, b = {316, 200, 255, 0, 0}, c = {300, 232, 0, 255, 128};
        grDrawTriangle(&a, &b, &c);
        grFinish();
        const struct xtri g = {{300, 316, 300}, {200, 200, 232}, {{0, 0, 0}, {255, 0, 0}, {0, 255, 128}}};
        CHECK(xcheck("gouraud", 1, 296, 196, 24, 40, &g, x565, 0x001fu, 0) > 100);
        /* (304,210): R 15.9375 * 4.5 = 71.7, G 7.96875 * 10.5 = 83.7, B 4 * 10.5 = 42 -> 8/20/5 */
        CHECK(pixel(1, 304, 210) == 0x4285u);
        grVertexLayout(GR_PARAM_RGB, 0, GR_PARAM_DISABLE);
        grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT,
                       GR_COMBINE_OTHER_NONE, FXFALSE);
        grDitherMode(GR_DITHER_4x4);
        /* orientation: GR_ORIGIN_LOWER_LEFT sets fbzMode's Y origin, the board
         * flips about fbiInit3 yOrigin (479 at 640x480): Glide y 400..440 is
         * screen rows 79..39 */
        grSstOrigin(GR_ORIGIN_LOWER_LEFT);
        flat(20, 400, 60, 400, 20, 440, 0xffffff00u);
        grSstOrigin(GR_ORIGIN_UPPER_LEFT);
        grFinish();
        const struct xtri o = {{20, 60, 20}, {400, 400, 440}, {{0}}};
        CHECK(xcheck("lower-left", 1, 16, 30, 48, 60, &o, want_yellow, 0x001fu, 1) > 600);
        CHECK(pixel(1, 25, 479 - 405) == 0xffe0u && pixel(1, 25, 405) == 0x001fu);
        CHECK(m.unmodelled == 0);
    }
    safety("gouraud");

    /* grLfbReadRegion of the back buffer: Glide's own read lock and its
     * loads from the board (through the store seam's GET, a copied
     * CM_VOODOO_LFB_ACCESS, or a plain dereference the kernel traps) */
    uint16_t row[64];
    uint64_t loads = owner.stats.lfb_loads;
    CHECK(grLfbReadRegion(GR_BUFFER_BACKBUFFER, 280, 150, 40, 1, sizeof(row), row));
    for (unsigned i = 0; i < 40; i++) CHECK(row[i] == pixel(1, 280 + i, 150));
    CHECK(owner.stats.lfb_loads >= loads + 20);

    /* direct LFB write locks (span style): each store through the returned
     * pointer faults, and the kernel executes it on the board at once, in
     * the program's order (fx-tdfxfin Part 11); the pixels are there before
     * any idle */
    uint64_t trapped = user_trap_host_stats.operands, stores = owner.stats.lfb_stores;
    for (unsigned span = 0; span < 4; span++) {
        GrLfbInfo_t info;
        info.size = sizeof(info);
        CHECK(grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE,
                        &info));
        uint16_t *p = (uint16_t *)((char *)info.lfbPtr + (20 + span) * info.strideInBytes);
        for (unsigned x = 10; x < 21; x++) p[x] = (uint16_t)(0xf81fu + span);
        CHECK(grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER));
    }
    CHECK(user_trap_host_stats.operands > trapped);
    CHECK(owner.stats.lfb_stores - stores == user_trap_host_stats.operands - trapped);
    CHECK(pixel(1, 10, 20) == 0xf81fu && pixel(1, 20, 23) == 0xf81fu + 3u);
    grFinish();
    for (unsigned span = 0; span < 4; span++)
        for (unsigned x = 9; x < 22; x++)
            CHECK(pixel(1, x, 20 + span) == ((x >= 10 && x < 21) ? 0xf81fu + span : 0x001fu));
    /* a read lock sees them */
    {
        GrLfbInfo_t info;
        info.size = sizeof(info);
        CHECK(grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_ANY, GR_ORIGIN_UPPER_LEFT, FXFALSE,
                        &info));
        const uint16_t *p = (const uint16_t *)((const char *)info.lfbPtr + 22 * info.strideInBytes);
        CHECK(p[15] == 0xf81fu + 2u && p[9] == 0x001fu && p[150 - 0] == pixel(1, 150, 22));
        CHECK(grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER));
    }
    /* aux (depth) write lock */
    {
        GrLfbInfo_t info;
        info.size = sizeof(info);
        CHECK(grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_AUXBUFFER, GR_LFBWRITEMODE_ZA16, GR_ORIGIN_UPPER_LEFT, FXFALSE,
                        &info));
        uint16_t *p = (uint16_t *)((char *)info.lfbPtr + 40 * info.strideInBytes);
        for (unsigned x = 0; x < 8; x++) p[x] = (uint16_t)(0x1234u + x);
        CHECK(grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_AUXBUFFER));
        grFinish();
        for (unsigned x = 0; x < 8; x++) CHECK(pixel(2, x, 40) == 0x1234u + x);
    }
    /* round 3: every other lock type is reproduced (scenario "locks") */
    safety("lfb");

    /* texture download (8x8 RGB565, one LOD) and a textured triangle */
    {
        for (unsigned i = 0; i < 64; i++) texels[i] = (uint16_t)(0x8000u | (i * 0x0101u));
        GrTexInfo ti;
        ti.smallLodLog2 = ti.largeLodLog2 = GR_LOD_LOG2_8;
        ti.aspectRatioLog2 = GR_ASPECT_LOG2_1x1;
        ti.format = GR_TEXFMT_RGB_565;
        ti.data = texels;
        FxU32 base = grTexMinAddress(GR_TMU0);
        uint64_t tex_words = owner.verifier.stats.texture_words, tex_writes = m.tex_writes;
        grTexDownloadMipMap(GR_TMU0, base, GR_MIPMAPLEVELMASK_BOTH, &ti);
        grTexSource(GR_TMU0, base, GR_MIPMAPLEVELMASK_BOTH, &ti);
        grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_LOCAL,
                     GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
        grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE, GR_COMBINE_LOCAL_NONE,
                       GR_COMBINE_OTHER_TEXTURE, FXFALSE);
        grVertexLayout(GR_PARAM_Q, offsetof(xyst_t, oow), GR_PARAM_ENABLE);
        grVertexLayout(GR_PARAM_ST0, offsetof(xyst_t, sow), GR_PARAM_ENABLE);
        xyst_t a = {200, 350, 1, 0, 0}, b = {264, 350, 1, 256, 0}, c = {200, 414, 1, 0, 256};
        uint64_t draws = m.draws;
        grDitherMode(GR_DITHER_DISABLE);       /* the texel's own 565 value comes back */
        grDrawTriangle(&a, &b, &c);
        grFinish();
        grDitherMode(GR_DITHER_4x4);
        /* round 4: the texels in their orientation (s right, t down), exact */
        const struct xtri tt = {{200, 264, 200}, {350, 350, 414}, {{0}}};
        CHECK(xcheck("textured", 1, 196, 346, 72, 72, &tt, want_texel, 0x001fu, 0) > 1500);
        CHECK(pixel(1, 203, 353) == texels[0] && pixel(1, 213, 353) == texels[1] && pixel(1, 203, 363) == texels[8]);
        CHECK(pixel(1, 250, 352) == texels[6] && pixel(1, 201, 405) == texels[48]);
        CHECK(m.tex_writes > tex_writes);
        CHECK(owner.verifier.stats.texture_words > tex_words || m.tex_writes >= tex_writes + 32);
        CHECK(m.draws > draws);
        /* the texels are in TMU 0 memory at the address the program gave
         * (round 5: the model lays every LOD out as the chip does, so the
         * 8x8 LOD starts at Glide's start address, rows of 8 texels) */
        uint32_t same = 0;
        for (unsigned t = 0; t < 8; t++)
            for (unsigned s = 0; s < 8; s++)
                same += vm_tex_load16(&m, 0, base + (t * 8u + s) * 2u) == texels[t * 8 + s];
        CHECK(same == 64);
        grVertexLayout(GR_PARAM_Q, 0, GR_PARAM_DISABLE);
        grVertexLayout(GR_PARAM_ST0, 0, GR_PARAM_DISABLE);
        grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT,
                       GR_COMBINE_OTHER_NONE, FXFALSE);
    }
    safety("texture");

    /* GammaTable carries points; scalar/RGB execute original kernel bodies. */
    {
        FxU32 r[32], g[32], b[32];
        for (unsigned i = 0; i < 32; i++) r[i] = g[i] = b[i] = i * 8u;
        unsigned before = commands[CM_VOODOO_GAMMA - 0x50];
        unsigned value_before = commands[CM_VOODOO_GAMMA_VALUE - 0x50];
        grLoadGammaTable(32, r, g, b);
        guGammaCorrectionRGB(1.0f, 1.0f, 1.0f);
        CHECK(commands[CM_VOODOO_GAMMA - 0x50] == before + 1);
        CHECK(commands[CM_VOODOO_GAMMA_VALUE - 0x50] == value_before + 1);
    }

    /* many frames: swaps, and on Voodoo2 the ring wraps */
    uint32_t shown = m.displayed;
    uint64_t swaps = m.swaps;
    for (unsigned frame = 0; frame < 6; frame++) {
        grBufferClear(0xff000000u | frame, 0, 0xffff);
        for (unsigned i = 0; i < 700; i++) {
            float x = (float)(i % 600), y = (float)((i * 7) % 440);
            flat(x, y, x + 30, y + 5, x + 3, y + 35, 0xff000000u | (i * 0x10203u));
        }
        grBufferSwap(0);
    }
    grFinish();
    CHECK(m.swaps == swaps + 6 && m.displayed == shown);      /* one swap per grBufferSwap */
    if (CHIP_CVG) {
        CHECK(cm_voodoo_glide_stats.wraps >= 1);
        CHECK(cm_voodoo_glide_stats.packet_submissions > 0);
        CHECK(cm_voodoo_glide_stats.direct_cvg_registers == 0);
        CHECK(cm_voodoo_glide_stats.direct_cvg_swaps == 6);     /* gglide.c:1031, one per grBufferSwap */
        if (cm_voodoo_glide_stats.direct_cvg_registers)
            fprintf(stderr, "  cvg: %llu direct register stores, last chip/register 0x%03x\n",
                    (unsigned long long)cm_voodoo_glide_stats.direct_cvg_registers, cm_voodoo_glide_stats.direct_cvg_last);
    } else {
        CHECK(cm_voodoo_glide_stats.record_submissions > 0);
    }
    safety("frames");
    fprintf(stderr, "  %s fullscreen: draws=%llu pixels=%llu swaps=%llu records=%llu/%llu packets=%llu/%llu wraps=%llu "
            "lfb locks=%llu seam_loads=%llu seam_stores=%llu sync_flushes=%llu traps=%llu trapped_operands=%llu "
            "refused=%llu probe_opens=%llu\n",
            CHIP_NAME, (unsigned long long)m.draws, (unsigned long long)m.pixels, (unsigned long long)m.swaps,
            (unsigned long long)cm_voodoo_glide_stats.record_submissions,
            (unsigned long long)cm_voodoo_glide_stats.record_words,
            (unsigned long long)cm_voodoo_glide_stats.packet_submissions,
            (unsigned long long)cm_voodoo_glide_stats.packet_words, (unsigned long long)cm_voodoo_glide_stats.wraps,
            (unsigned long long)cm_voodoo_glide_stats.lfb_locks, (unsigned long long)cm_voodoo_glide_stats.lfb_seam_loads,
            (unsigned long long)cm_voodoo_glide_stats.lfb_seam_stores,
            (unsigned long long)cm_voodoo_glide_stats.lfb_sync_flushes,
            (unsigned long long)user_trap_host_stats.faults, (unsigned long long)user_trap_host_stats.operands,
            (unsigned long long)cm_voodoo_glide_stats.lfb_refused,
            (unsigned long long)cm_voodoo_glide_stats.probe_opens);

    grSstWinClose(ctx);
    CHECK(owner.state == VOODOO_IDLE && !owner.fullscreen && !monitor_3d());
    CHECK(desk.acquires == 1 && desk.releases == 1);
    CHECK(commands[CM_VOODOO_CLOSE - 0x50] >= 1);
    grGlideShutdown();
    safety("close");
    cm_voodoo_glide_bind(NULL);
    munmap(w, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}

static void scenario_windowed(void)
{
    setup(CHIP_CVG ? 2 : 2, 1, 2, 0);
    unsigned char *w = window_map();
    CHECK(w != NULL);
    if (!w) return;
    memset(&cm_voodoo_glide_stats, 0, sizeof(cm_voodoo_glide_stats));
    struct cm_voodoo_glide_io gio = {transport, w, 0};
    cm_voodoo_glide_bind(&gio);
    grGlideInit();
    grSstSelect(0);
    GrContext_t ctx = grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB,
                                   GR_ORIGIN_UPPER_LEFT, 2, 1);
    CHECK(ctx != 0);
    if (!ctx) return;
    m.check = 1;
    open_fifo_violations = m.fifo_violations;
    CHECK(owner.state == VOODOO_SESSION && !owner.fullscreen && !monitor_3d() && desk.acquires == 0);
    grVertexLayout(GR_PARAM_XY, 0, GR_PARAM_ENABLE);
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT,
                   GR_COMBINE_OTHER_NONE, FXFALSE);
    grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
    grRenderBuffer(GR_BUFFER_BACKBUFFER);
    grBufferClear(0xff00ffffu, 0, 0xffff);
    flat(10, 10, 200, 10, 10, 200, 0xffffff00u);
    grBufferSwap(0);
    /* the windowed copy (xm_glide.c FXgetImage): the front buffer's rows */
    static uint16_t img[640 * 16];
    CHECK(cm_voodoo_glide_read(0, 0, 50, 640, 16, img) == 0);
    unsigned same = 0;
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 640; x++) same += img[y * 640 + x] == pixel(0, x, 50 + y);
    CHECK(same == 640 * 16);
    CHECK(img[60] == 0xffe0u && img[639] == 0x07ffu);
    /* the relay on request (grSstControl), then back */
    CHECK(cm_voodoo_glide_relay(1) == 0 && monitor_3d() && desk.acquires == 1);
    CHECK(cm_voodoo_glide_relay(0) == 0 && !monitor_3d() && desk.releases == 1);
    safety("windowed");
    grSstWinClose(ctx);
    CHECK(owner.state == VOODOO_IDLE);
    grGlideShutdown();
    cm_voodoo_glide_bind(NULL);
    munmap(w, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}

/* Glide's own splash at the first grSstWinOpen (gsst.c GLIDE_SPLASH: the
 * 3dfx logo animation through texture downloads, triangles and swaps) on
 * the same verified paths. */
static void scenario_splash(void)
{
    setup(CHIP_CVG ? 4 : 2, CHIP_CVG ? 2 : 1, CHIP_CVG ? 2 : 2, CHIP_CVG ? 2 : 0);
    unsigned char *w = window_map();
    CHECK(w != NULL);
    if (!w) return;
    memset(&cm_voodoo_glide_stats, 0, sizeof(cm_voodoo_glide_stats));
    struct cm_voodoo_glide_io gio = {transport, w, CM_VOODOO_OPEN_FULLSCREEN};
    cm_voodoo_glide_bind(&gio);
    grGlideInit();
    grSstSelect(0);
    GrContext_t ctx = grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB,
                                   GR_ORIGIN_UPPER_LEFT, 2, 1);
    CHECK(ctx != 0);
    if (!ctx) return;
    CHECK(m.draws > 0 && m.swaps > 0 && m.tex_writes > 0);
    safety("splash");
    fprintf(stderr, "  %s splash: draws=%llu pixels=%llu swaps=%llu tex_writes=%llu culled=%llu zfail=%llu afail=%llu "
            "unmodelled=%llu\n", CHIP_NAME, (unsigned long long)m.draws, (unsigned long long)m.pixels,
            (unsigned long long)m.swaps, (unsigned long long)m.tex_writes, (unsigned long long)m.culled,
            (unsigned long long)m.zfail, (unsigned long long)m.afail, (unsigned long long)m.unmodelled);
    grSstWinClose(ctx);
    grGlideShutdown();
    cm_voodoo_glide_bind(NULL);
    munmap(w, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}


/* fx-voodoo12 round 3: every LFB lock type Glide and fxMesa use, through
 * the returned pointer (fx-tdfxfin Part 11: each store trapped and executed
 * on the board), against the model's LFB write path (voodoo_model.h
 * vm_lfb_store_lanes): after each lock every pixel of the
 * back and aux buffers is compared with the expected image (untouched
 * pixels unchanged, written ones converted as the board converts them). */
#define LW 640u
#define LH 480u
static uint16_t expect_px[3][LH][LW];
static void snapshot(void)
{
    for (int b = 1; b < 3; b++)
        for (uint32_t y = 0; y < LH; y++)
            for (uint32_t x = 0; x < LW; x++) expect_px[b][y][x] = (uint16_t)pixel(b, x, y);
}
static void verify(const char *what)
{
    unsigned bad = 0;
    for (int b = 1; b < 3; b++)
        for (uint32_t y = 0; y < LH; y++)
            for (uint32_t x = 0; x < LW; x++)
                if (pixel(b, x, y) != expect_px[b][y][x]) {
                    if (bad < 4)
                        fprintf(stderr, "  %s %s: buffer %d (%u,%u) = 0x%04x, expected 0x%04x\n", CHIP_NAME, what, b, x, y,
                                pixel(b, x, y), expect_px[b][y][x]);
                    bad++;
                }
    if (bad) { fprintf(stderr, "  %s %s: %u pixels differ\n", CHIP_NAME, what, bad); failures++; }
}
static uint32_t w5(uint32_t v) { return (v << 3) | (v >> 2); }
static uint32_t w6(uint32_t v) { return (v << 2) | (v >> 4); }
static uint32_t hw565(uint32_t r8, uint32_t g8, uint32_t b8) { return ((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3); }
static int lock(GrBuffer_t buffer, GrLfbWriteMode_t mode, GrOriginLocation_t origin, FxBool pipe, GrLfbInfo_t *info)
{
    info->size = sizeof(*info);
    return grLfbLock(GR_LFB_WRITE_ONLY, buffer, mode, origin, pipe, info);
}

static void scenario_locks(void)
{
    setup(CHIP_CVG ? 4 : 2, 1, 2, 0);
    unsigned char *w = window_map();
    CHECK(w != NULL);
    if (!w) return;
    memset(&cm_voodoo_glide_stats, 0, sizeof(cm_voodoo_glide_stats));
    struct cm_voodoo_glide_io gio = {transport, w, CM_VOODOO_OPEN_FULLSCREEN, NULL};
    cm_voodoo_glide_bind(&gio);
    grGlideInit();
    grSstSelect(0);
    GrContext_t ctx = grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB,
                                   GR_ORIGIN_UPPER_LEFT, 2, 1);
    CHECK(ctx != 0);
    if (!ctx) return;
    m.check = 1;
    open_fifo_violations = m.fifo_violations;
    grVertexLayout(GR_PARAM_XY, 0, GR_PARAM_ENABLE);
    grDitherMode(GR_DITHER_DISABLE);
    grColorMask(FXTRUE, FXFALSE);
    grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
    grRenderBuffer(GR_BUFFER_BACKBUFFER);
    grBufferClear(0xff204060u, 0, 0x4321);
    grFinish();
    snapshot();
    GrLfbInfo_t info;

    /* 1. raw 555 (x555, ARGB lanes): 16-bit units, green widened */
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_555, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
    CHECK(info.strideInBytes == 2048);
    for (uint32_t x = 3; x < 40; x++) {
        uint32_t d = (x & 31u) << 10 | ((x * 3u) & 31u) << 5 | ((x * 7u) & 31u);
        ((uint16_t *)((char *)info.lfbPtr + 10 * info.strideInBytes))[x] = (uint16_t)d;
        expect_px[1][10][x] = (uint16_t)hw565(w5(d >> 10 & 31u), w5(d >> 5 & 31u), w5(d & 31u));
    }
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grFinish();
    verify("555");

    /* 2. raw 1555 with RGBA lanes (5551), alpha planes off: alpha ignored */
    grLfbWriteColorFormat(GR_COLORFORMAT_RGBA);
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_1555, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
    for (uint32_t x = 100; x < 108; x++) {
        uint32_t d = (31u << 11) | ((x & 31u) << 6) | (5u << 1) | (x & 1u);
        ((uint16_t *)((char *)info.lfbPtr + 12 * info.strideInBytes))[x] = (uint16_t)d;
        expect_px[1][12][x] = (uint16_t)hw565(w5(31), w5(x & 31u), w5(5));
    }
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grLfbWriteColorFormat(GR_COLORFORMAT_ARGB);
    grFinish();
    verify("1555 rgba");

    /* 3. raw 888 with ABGR lanes: 32-bit units, 4096-byte rows */
    grLfbWriteColorFormat(GR_COLORFORMAT_ABGR);
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_888, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
    CHECK(info.strideInBytes == 4096);
    for (uint32_t x = 200; x < 230; x++) {
        uint32_t r = x & 0xffu, g = (x * 5u) & 0xffu, b = (x * 11u) & 0xffu;
        ((uint32_t *)((char *)info.lfbPtr + 20 * info.strideInBytes))[x] = (b << 16) | (g << 8) | r;
        expect_px[1][20][x] = (uint16_t)hw565(r, g, b);
    }
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grLfbWriteColorFormat(GR_COLORFORMAT_ARGB);
    grFinish();
    verify("888 abgr");

    /* 4. raw 8888, lower-left origin (rows flipped about yOrigin) */
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_8888, GR_ORIGIN_LOWER_LEFT, FXFALSE, &info));
    for (uint32_t x = 300; x < 310; x++) {
        ((uint32_t *)((char *)info.lfbPtr + 5 * info.strideInBytes))[x] = 0x80ff8000u | x;
        expect_px[1][LH - 1u - 5u][x] = (uint16_t)hw565(0xff, 0x80, x & 0xffu);
    }
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grFinish();
    verify("8888 lower-left");

    /* 5. raw 565+depth: colour to the back buffer, depth to aux; a
     * half-word store writes only its half's fields */
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565_DEPTH, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
    for (uint32_t x = 400; x < 420; x++) {
        ((uint32_t *)((char *)info.lfbPtr + 30 * info.strideInBytes))[x] = (0x1000u + x) << 16 | 0xf800u;
        expect_px[1][30][x] = 0xf800u;
        expect_px[2][30][x] = (uint16_t)(0x1000u + x);
    }
    ((uint16_t *)((char *)info.lfbPtr + 31 * info.strideInBytes))[2u * 450u] = 0x07e0u;     /* colour half only */
    expect_px[1][31][450] = 0x07e0u;
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grFinish();
    verify("565 depth");

    /* 6. 565 with word swap (grLfbWriteColorSwizzle): pairs swapped */
    grLfbWriteColorSwizzle(FXFALSE, FXTRUE);
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
    ((uint32_t *)((char *)info.lfbPtr + 40 * info.strideInBytes))[50] = 0x001f07e0u;   /* pixels 100, 101 */
    expect_px[1][40][100] = 0x001fu;
    expect_px[1][40][101] = 0x07e0u;
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grLfbWriteColorSwizzle(FXFALSE, FXFALSE);
    grFinish();
    verify("565 swap16");

    /* 7. pixel pipeline, additive blending: the pixels written are blended,
     * the others never reach the board */
    uint64_t pipeline = m.lfb_pipeline;
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ONE, GR_BLEND_ZERO, GR_BLEND_ZERO);
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_LOWER_LEFT, FXTRUE, &info));
    for (uint32_t x = 0; x < 64; x += 3) {
        ((uint16_t *)((char *)info.lfbPtr + 100 * info.strideInBytes))[x] = 0x0841u;   /* 1,2,1 */
        uint32_t d = expect_px[1][LH - 1u - 100u][x];
        uint32_t r = w5(d >> 11) + w5(1), g = w6((d >> 5) & 63u) + w6(2), b = w5(d & 31u) + w5(1);
        expect_px[1][LH - 1u - 100u][x] = (uint16_t)hw565(r > 255u ? 255u : r, g > 255u ? 255u : g, b > 255u ? 255u : b);
    }
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO, GR_BLEND_ONE, GR_BLEND_ZERO);
    grFinish();
    verify("pipeline additive");
    CHECK(m.lfb_pipeline == pipeline + 22u);              /* exactly the stores made */

    /* 8. pixel pipeline with chroma keying (gbanner.c's shameless plug):
     * the stores of the key colour fail the board's chroma test */
    grChromakeyMode(GR_CHROMAKEY_ENABLE);
    grChromakeyValue(0x00ff00ffu);
    /* round 5: the model's pipeline honours Voodoo2's chromaRange, which the
     * OPEN's clock-delay check leaves with the range on (cvg util.c:1117-
     * 1130 sst1InitCheckTmuMemConst) and Glide3 rewrites only through
     * grGlideSetState or the range calls; gbanner.c:128-129 sets it with
     * grChromaRange before its keyed pipeline write, and so does this test */
    if (CHIP_CVG) {
        void (*range)(GrColor_t, GrColor_t, FxI32) = (void (*)(GrColor_t, GrColor_t, FxI32))(void *)grGetProcAddress("grChromaRangeExt");
        CHECK(range != NULL);
        if (range) range(0x00ff00ffu, 0x00ff00ffu, GR_CHROMARANGE_RGB_ALL_EXT);
    }
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXTRUE, &info));
    for (uint32_t x = 0; x < 32; x++) {
        uint16_t v = (x & 1u) ? 0xf81fu : 0x07ffu;
        ((uint16_t *)((char *)info.lfbPtr + 120 * info.strideInBytes))[x] = v;
        if (!(x & 1u)) expect_px[1][120][x] = 0x07ffu;
    }
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grChromakeyMode(GR_CHROMAKEY_DISABLE);
    grFinish();
    verify("pipeline chroma key");

    /* 9. pixel pipeline 8888, lower-left (fxMesa fxDDDrawPixels8888) */
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_8888, GR_ORIGIN_LOWER_LEFT, FXTRUE, &info));
    for (uint32_t x = 500; x < 520; x++) {
        ((uint32_t *)((char *)info.lfbPtr + 7 * info.strideInBytes))[x] = 0xff00ff00u | x;
        expect_px[1][LH - 1u - 7u][x] = (uint16_t)hw565(0x00, 0xff, x & 0xffu);
    }
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grFinish();
    verify("pipeline 8888");

    /* 10. a lock without stores sends nothing */
    uint64_t lfb_stores = owner.stats.lfb_stores, faults = user_trap_host_stats.faults;
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXTRUE, &info));
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_555, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grFinish();
    CHECK(owner.stats.lfb_stores == lfb_stores && user_trap_host_stats.faults == faults);
    verify("empty locks");

    /* 11. a read lock of the front buffer and a write lock of the back
     * buffer at once (upstream grants both: lfbMode selects the read and
     * write buffers independently, SST-1 specification 5.20): the same
     * returned address reads the front and writes the back */
    {
        GrLfbInfo_t r;
        r.size = sizeof(r);
        CHECK(grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_FRONTBUFFER, GR_LFBWRITEMODE_ANY, GR_ORIGIN_UPPER_LEFT, FXFALSE, &r));
        CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
        CHECK(r.lfbPtr == info.lfbPtr);
        const uint16_t *front = (const uint16_t *)((const char *)r.lfbPtr + 61 * r.strideInBytes);
        uint16_t *back = (uint16_t *)((char *)info.lfbPtr + 61 * info.strideInBytes);
        CHECK(front[12] == pixel(0, 12, 61));
        back[12] = 0x4321u;
        expect_px[1][61][12] = 0x4321u;
        CHECK(front[12] == pixel(0, 12, 61) && pixel(1, 12, 61) == 0x4321u);
        grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
        grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_FRONTBUFFER);
        verify("front read + back write locks");
        /* a write lock of the same buffer and origin as a held read lock works */
        CHECK(grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_ANY, GR_ORIGIN_UPPER_LEFT, FXFALSE, &r));
        CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
        uint16_t *p = (uint16_t *)((char *)info.lfbPtr + 60 * info.strideInBytes);
        CHECK(p[10] == expect_px[1][60][10]);
        p[10] = 0x1234u;
        expect_px[1][60][10] = 0x1234u;
        grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
        grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER);
        grFinish();
        verify("read+write lock");
    }
    safety("locks");
    fprintf(stderr, "  %s locks: locks=%llu traps=%llu trapped_operands=%llu owner_stores=%llu owner_loads=%llu "
            "pipeline_stores=%llu refused=%llu\n", CHIP_NAME, (unsigned long long)cm_voodoo_glide_stats.lfb_locks,
            (unsigned long long)user_trap_host_stats.faults, (unsigned long long)user_trap_host_stats.operands,
            (unsigned long long)owner.stats.lfb_stores, (unsigned long long)owner.stats.lfb_loads,
            (unsigned long long)m.lfb_pipeline, (unsigned long long)cm_voodoo_glide_stats.lfb_refused);
    grSstWinClose(ctx);
    if (CHIP_CVG) {
        /* 12. a 32-bit lock of an 800x600 screen: 600 rows of 4096 bytes,
         * beyond the 2 MiB a 16-bit window needs (glue.h LFB window) */
        ctx = grSstWinOpen(0, GR_RESOLUTION_800x600, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
        CHECK(ctx != 0);
        if (ctx) {
            grRenderBuffer(GR_BUFFER_BACKBUFFER);
            CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_8888, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
            ((uint32_t *)((char *)info.lfbPtr + 590 * info.strideInBytes))[790] = 0xff00ff00u;
            grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
            grFinish();
            CHECK(pixel(1, 790, 590) == 0x07e0u);
            safety("locks 800x600");
            grSstWinClose(ctx);
        }
    }
    /* 13. fx-tdfxfin Part 13 (review r1 finding 4): a store past the
     * screen's width through the returned pointer (what a full-stride
     * memset of the lock does) is dropped as on Windows 98: the program
     * keeps running, its other pixels arrive, the owner retires the operand
     * and grLfbUnlock reports the session failed (CM_VOODOO_LFB_CHECK) */
    ctx = grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
    CHECK(ctx != 0);
    if (ctx) {
        grRenderBuffer(GR_BUFFER_BACKBUFFER);
        uint64_t retired = owner.stats.lfb_retired, faults = user_trap_host_stats.faults;
        CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
        uint16_t *p = (uint16_t *)((char *)info.lfbPtr + 62 * info.strideInBytes);
        p[20] = 0x2222u;
        p[700] = 0x3333u;                                   /* x 700 >= 640: refused, retired */
        p[21] = 0x4444u;
        CHECK(owner.stats.lfb_retired == retired + 1u && user_trap_host_stats.faults > faults);
        CHECK(!cm_voodoo_glide_error());                    /* reported at the unlock */
        grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
        CHECK(cm_voodoo_glide_error() == -22);
        CHECK(pixel(1, 20, 62) == 0x2222u && pixel(1, 21, 62) == 0x4444u);
        grSstWinClose(ctx);
    }
    /* 14. fx-tdfxfin Part 13 (review r1 finding 18): grLfbWriteRegion's own
     * lock. sst1 marks it as cvg's fifoLfbP region path (patches 0003/0007):
     * the lock is not counted and its stores stay buffered instead of one
     * flush each; with an application read lock held they go out once at
     * the region's end, so the application's next trapped load reads them. */
    ctx = grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
    CHECK(ctx != 0);
    if (ctx) {
        grRenderBuffer(GR_BUFFER_BACKBUFFER);
        static uint16_t region[4][64];
        for (uint32_t y = 0; y < 4; y++)
            for (uint32_t x = 0; x < 64; x++) region[y][x] = (uint16_t)((0x0841u * (x + 3u * y)) ^ 0x1234u);
        uint64_t flushes = cm_voodoo_glide_stats.lfb_sync_flushes, locks = cm_voodoo_glide_stats.lfb_locks;
        CHECK(grLfbWriteRegion(GR_BUFFER_BACKBUFFER, 8, 70, GR_LFB_SRC_FMT_565, 64, 4, FXFALSE, 128, region));
        CHECK(cm_voodoo_glide_stats.lfb_sync_flushes == flushes && cm_voodoo_glide_stats.lfb_locks == locks);
        grFinish();
        unsigned wrong = 0;
        for (uint32_t y = 0; y < 4; y++)
            for (uint32_t x = 0; x < 64; x++) wrong += pixel(1, 8 + x, 70 + y) != region[y][x];
        CHECK(!wrong);
        if (!CHIP_CVG) {
            GrLfbInfo_t r;
            r.size = sizeof(r);
            CHECK(grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_ANY, GR_ORIGIN_UPPER_LEFT, FXFALSE, &r));
            locks = cm_voodoo_glide_stats.lfb_locks;
            for (uint32_t y = 0; y < 4; y++)
                for (uint32_t x = 0; x < 64; x++) region[y][x] ^= 0xffffu;
            flushes = cm_voodoo_glide_stats.lfb_sync_flushes;
            CHECK(grLfbWriteRegion(GR_BUFFER_BACKBUFFER, 8, 80, GR_LFB_SRC_FMT_565, 64, 4, FXFALSE, 128, region));
            CHECK(cm_voodoo_glide_stats.lfb_sync_flushes == flushes + 1u && cm_voodoo_glide_stats.lfb_locks == locks);
            const uint16_t *row = (const uint16_t *)((const char *)r.lfbPtr + 81 * r.strideInBytes);
            CHECK(row[8 + 5] == region[1][5] && row[8 + 63] == region[1][63]);
            grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER);
            grFinish();
            wrong = 0;
            for (uint32_t y = 0; y < 4; y++)
                for (uint32_t x = 0; x < 64; x++) wrong += pixel(1, 8 + x, 80 + y) != region[y][x];
            CHECK(!wrong);
        }
        fprintf(stderr, "  %s write region: one flush per region with an application lock, none without PASS\n",
                CHIP_NAME);
        grSstWinClose(ctx);
    }
    grGlideShutdown();
    cm_voodoo_glide_bind(NULL);
    munmap(w, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}


/* fx-voodoo12 round 3: Glide3x cvg's sst1InitGetenv order (init/parse.c
 * :1100-1145: environment, HKLM "Software\3Dfx Interactive\Voodoo2\Glide",
 * then "...\Voodoo2", the Voodoo2 control panel's keys) and the settings it
 * feeds: SSTV2_REFRESH_<res> and SSTV2_SCREENREFRESH in
 * sst1InitFindVideoTimingStruct (video.c:1021-1245) before the OPEN, and
 * SSTV2_*GAMMA in sst1InitGammaRGB (gamma.c:93-118). Voodoo Graphics
 * (initvg) has no registry path upstream: its glue never asks. */
struct reg_entry { const char *path, *name, *value; };
static const struct reg_entry *reg_table;
static unsigned reg_queries;
static unsigned fake_registry(const char *path, const char *name, char *value, unsigned bytes)
{
    reg_queries++;
    for (const struct reg_entry *e = reg_table; e && e->path; e++)
        if (!strcmp(e->path, path) && !strcmp(e->name, name)) {
            size_t n = strlen(e->value);
            if (n + 1u > bytes) return 0;
            memcpy(value, e->value, n + 1u);
            return (unsigned)n;
        }
    return 0;
}
static uint32_t open_refresh(GrScreenResolution_t res, GrScreenRefresh_t refresh)
{
    /* 1024x768 with an aux buffer does not fit 4 MiB (sst1InitVideoBuffers
     * refuses it too): two colour buffers only there */
    int naux = res == GR_RESOLUTION_1024x768 ? 0 : 1;
    GrContext_t ctx = grSstWinOpen(0, res, refresh, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, naux);
    CHECK(ctx != 0);
    if (!ctx) return 0;
    uint32_t hz = owner.board.mode ? owner.board.mode->refresh : 0u;
    grSstWinClose(ctx);
    return hz;
}
static void scenario_env(void)
{
    static const char glide_key[] = "Software\\3Dfx Interactive\\Voodoo2\\Glide";
    static const char v2_key[] = "Software\\3Dfx Interactive\\Voodoo2";
    static const struct reg_entry table[] = {
        {glide_key, "SSTV2_REFRESH_640x480", "75"},
        {v2_key, "SSTV2_REFRESH_640x480", "85"},           /* shadowed by the Glide key */
        {v2_key, "SSTV2_REFRESH_800x600", "85"},           /* only here */
        {glide_key, "FX_GLIDE_SWAPINTERVAL", "0"},
        {v2_key, "SSTV2_GAMMA", "2.6"},
        {NULL, NULL, NULL},
    };
    setup(4, 2, 2, 2);
    unsigned char *w = window_map();
    CHECK(w != NULL);
    if (!w) return;
    unsetenv("SSTV2_REFRESH_640x480"); unsetenv("SSTV2_REFRESH_800x600"); unsetenv("SSTV2_SCREENREFRESH");
    unsetenv("SSTV2_GAMMA"); unsetenv("FX_GLIDE_SWAPINTERVAL");
    reg_table = table;
    struct cm_voodoo_glide_io gio = {transport, w, CM_VOODOO_OPEN_FULLSCREEN, fake_registry};
    cm_voodoo_glide_bind(&gio);
    /* the order (cvg parse.c); initvg reads the environment and its own
     * file only (glue.c cm_voodoo_glide_getenv, since fx-tdfxops), so the
     * registry keys are invisible there */
    unsigned queries = reg_queries;
    const char *v = cm_voodoo_glide_getenv("SSTV2_REFRESH_640x480");
    CHECK(CHIP_CVG ? v && !strcmp(v, "75") : v == NULL);
    v = cm_voodoo_glide_getenv("SSTV2_REFRESH_800x600");
    CHECK(CHIP_CVG ? v && !strcmp(v, "85") : v == NULL);
    setenv("SSTV2_REFRESH_800x600", "60", 1);
    v = cm_voodoo_glide_getenv("SSTV2_REFRESH_800x600");
    CHECK(v && !strcmp(v, "60"));                           /* the environment first */
    unsetenv("SSTV2_REFRESH_800x600");
    CHECK(cm_voodoo_glide_getenv("SSTV2_REFRESH_1024x768") == NULL);
    if (!CHIP_CVG) CHECK(reg_queries == queries);
    grGlideInit();
    grSstSelect(0);
    if (CHIP_CVG) {
        /* the refresh settings before the OPEN */
        CHECK(open_refresh(GR_RESOLUTION_640x480, GR_REFRESH_60Hz) == 75);      /* Glide key */
        CHECK(open_refresh(GR_RESOLUTION_800x600, GR_REFRESH_60Hz) == 85);      /* Voodoo2 key */
        CHECK(open_refresh(GR_RESOLUTION_1024x768, GR_REFRESH_72Hz) == 60);     /* 72 Hz: the 60 Hz timing */
        setenv("SSTV2_SCREENREFRESH", "85", 1);
        CHECK(open_refresh(GR_RESOLUTION_1024x768, GR_REFRESH_60Hz) == 85);     /* global override */
        setenv("SSTV2_REFRESH_640x480", "60", 1);
        CHECK(open_refresh(GR_RESOLUTION_640x480, GR_REFRESH_75Hz) == 60);      /* per resolution wins */
        unsetenv("SSTV2_SCREENREFRESH"); unsetenv("SSTV2_REFRESH_640x480");
        /* SSTV2_GAMMA 2.6 from the Voodoo2 key scales Glide's request (1.3
         * at grSstWinOpen) to gamma 2.6: CLUT entry 16 = (128/255)^(1/2.6) */
        GrContext_t ctx = grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB,
                                       GR_ORIGIN_UPPER_LEFT, 2, 1);
        CHECK(ctx != 0);
        guGammaCorrectionRGB(1.3f, 1.3f, 1.3f);
        uint32_t want = (uint32_t)(pow((16u << 3) / 255.0F, 1.0F / 2.6F) * 255.0F + 0.5F);
        CHECK((m.clut[16] & 0xffu) == want && ((m.clut[16] >> 16) & 0xffu) == want);
        if ((m.clut[16] & 0xffu) != want) fprintf(stderr, "  cvg env: clut[16]=0x%06x want %u\n", m.clut[16], want);
        if (ctx) grSstWinClose(ctx);
    } else {
        /* initvg: environment only, and SST_* names; SSTV2_* is not read */
        unsigned before = reg_queries;
        CHECK(open_refresh(GR_RESOLUTION_640x480, GR_REFRESH_60Hz) == 60);
        CHECK(reg_queries == before);
    }
    safety("env");
    fprintf(stderr, "  %s env: registry queries=%u\n", CHIP_NAME, reg_queries);
    grGlideShutdown();
    cm_voodoo_glide_bind(NULL);
    reg_table = NULL;
    munmap(w, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}

/* fx-voodoo12 round 5 (item 6): fog, trilinear filtering and the LFB pixel
 * pipeline through Glide's own calls, checked against the documented
 * arithmetic (as tests/host/voodoo_model_test.c states it):
 *   - fog: grFogTable (cvg gglide.c:1915-1956, deltas in .2), grFogMode
 *     GR_FOG_WITH_TABLE_ON_W, a flat triangle at the W of table entry 20
 *     (guFogTableIndexToW(20) = 32, gu.c:96-101): Afog = (table[20] + 1) /
 *     256, colour = C + (F - C) * Afog (cvgdefs.h:580, sst.h:387);
 *   - trilinear in one pass over the two TMUs as fxMesa sets it up
 *     (fxsetup.c:377-401, 462-470: TMU0 the odd levels, BLEND with
 *     ONE_MINUS_LOD_FRACTION; TMU1 the even levels, LOCAL; grTexMipMapMode
 *     lodBlend, grTexLodBiasValue 0.5): LOD = log2(16) + 0.5 and
 *     log2(32) + 0.5, each level one colour;
 *   - LFB pipeline: a 565+depth lock through the pipeline is fogged by the
 *     store's depth (entry 20 at depth 0x5000); a 1555 lock with
 *     grAlphaTestFunction(GR_CMP_GREATER) keeps the alpha-1 stores only. */
static uint32_t to565(int32_t r, int32_t g, int32_t b) { return ((uint32_t)r >> 3) << 11 | ((uint32_t)g >> 2) << 5 | (uint32_t)b >> 3; }
static unsigned box(const char *what, int buf, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint32_t want)
{
    unsigned bad = 0;
    for (uint32_t y = y0; y < y0 + h; y++)
        for (uint32_t x = x0; x < x0 + w; x++)
            if (pixel(buf, x, y) != want && bad++ < 4)
                fprintf(stderr, "  %s %s: (%u,%u) = 0x%04x, expected 0x%04x\n", CHIP_NAME, what, x, y, pixel(buf, x, y), want);
    CHECK(bad == 0);
    return bad;
}
static int32_t ch565(uint32_t c, int k) { return (int32_t)(k == 0 ? w5(c >> 11) : k == 1 ? w6((c >> 5) & 63u) : w5(c & 31u)); }
static uint32_t fog565(const int32_t c[3], const int32_t f[3], int32_t blend)
{
    int32_t o[3];
    for (int k = 0; k < 3; k++) {
        o[k] = c[k] + (((f[k] - c[k]) * (blend + 1)) >> 8);
        o[k] = o[k] < 0 ? 0 : o[k] > 255 ? 255 : o[k];
    }
    return to565(o[0], o[1], o[2]);
}
static uint32_t mix565(uint32_t local, uint32_t other, uint32_t f)
{
    int32_t o[3];
    for (int k = 0; k < 3; k++) {
        int32_t l = ch565(local, k), t = ch565(other, k);
        o[k] = l + (((t - l) * (int32_t)(f + 1u)) >> 8);
        o[k] = o[k] < 0 ? 0 : o[k] > 255 ? 255 : o[k];
    }
    return to565(o[0], o[1], o[2]);
}
static void scenario_pipeline(void)
{
    setup(CHIP_CVG ? 4 : 2, 2, 2, 2);
    unsigned char *w = window_map();
    CHECK(w != NULL);
    if (!w) return;
    memset(&cm_voodoo_glide_stats, 0, sizeof(cm_voodoo_glide_stats));
    struct cm_voodoo_glide_io gio = {transport, w, CM_VOODOO_OPEN_FULLSCREEN, NULL};
    cm_voodoo_glide_bind(&gio);
    grGlideInit();
    grSstSelect(0);
    GrContext_t ctx = grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB,
                                   GR_ORIGIN_UPPER_LEFT, 2, 1);
    CHECK(ctx != 0);
    if (!ctx) return;
    m.check = 1;
    open_fifo_violations = m.fifo_violations;
    FxI32 tmus = 0, entries = 0;
    CHECK(grGet(GR_NUM_TMU, sizeof(tmus), &tmus) == sizeof(tmus) && tmus == 2);
    CHECK(grGet(GR_FOG_TABLE_ENTRIES, sizeof(entries), &entries) == sizeof(entries) && entries == 64);
    grDitherMode(GR_DITHER_DISABLE);
    grColorMask(FXTRUE, FXFALSE);
    grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
    grRenderBuffer(GR_BUFFER_BACKBUFFER);
    grBufferClear(0xff000000u, 0, 0xffff);

    /* fog */
    typedef struct { float x, y, oow, s0, t0, s1, t1; } v_t;
    grVertexLayout(GR_PARAM_XY, 0, GR_PARAM_ENABLE);
    grVertexLayout(GR_PARAM_Q, offsetof(v_t, oow), GR_PARAM_ENABLE);
    static GrFog_t fogt[64];
    for (unsigned i = 0; i < 64; i++) fogt[i] = (GrFog_t)(6u * i + 7u > 255u ? 255u : 6u * i + 7u);
    CHECK(fogt[20] == 127 && guFogTableIndexToW(20) == 32.0f);
    static const int32_t C[3] = {40, 80, 120}, F[3] = {200, 160, 120};
    grFogTable(fogt);
    grFogColorValue(0xffc8a078u);
    grFogMode(GR_FOG_WITH_TABLE_ON_W);
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT, GR_COMBINE_OTHER_NONE,
                   FXFALSE);
    grConstantColorValue(0xff285078u);
    {
        float q = 1.0f / guFogTableIndexToW(20);
        v_t a = {100, 100, q, 0, 0, 0, 0}, b = {300, 100, q, 0, 0, 0, 0}, c = {100, 300, q, 0, 0, 0, 0};
        grDrawTriangle(&a, &b, &c);
        grFinish();
    }
    CHECK(m.fbi[VR_FOGMODE] & 1u);
    box("fog table", 1, 110, 110, 40, 40, fog565(C, F, fogt[20]));
    CHECK(fog565(C, F, fogt[20]) == to565(120, 120, 120));
    safety("fog");

    /* trilinear: 32x32 RGB565, one colour per level (LOD 3..8) */
    static const uint16_t lv[9] = {0, 0, 0, 0xf800u, 0x07e0u, 0x001fu, 0xffffu, 0x0000u, 0x8410u};
    static uint16_t data[32 * 32 + 16 * 16 + 8 * 8 + 4 * 4 + 2 * 2 + 1];
    {
        unsigned at = 0;
        for (unsigned n = 3; n <= 8u; n++)
            for (unsigned k = 0; k < (256u >> n) * (256u >> n); k++) data[at++] = lv[n];
    }
    grFogMode(GR_FOG_DISABLE);
    GrTexInfo ti;
    ti.smallLodLog2 = GR_LOD_LOG2_1;
    ti.largeLodLog2 = GR_LOD_LOG2_32;
    ti.aspectRatioLog2 = GR_ASPECT_LOG2_1x1;
    ti.format = GR_TEXFMT_RGB_565;
    ti.data = data;
    FxU32 base0 = grTexMinAddress(GR_TMU0), base1 = grTexMinAddress(GR_TMU1);
    grTexDownloadMipMap(GR_TMU0, base0, GR_MIPMAPLEVELMASK_ODD, &ti);
    grTexDownloadMipMap(GR_TMU1, base1, GR_MIPMAPLEVELMASK_EVEN, &ti);
    for (int t = 0; t < 2; t++) {
        grTexClampMode(t ? GR_TMU1 : GR_TMU0, GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP);
        grTexFilterMode(t ? GR_TMU1 : GR_TMU0, GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED);
        grTexMipMapMode(t ? GR_TMU1 : GR_TMU0, GR_MIPMAP_NEAREST, FXTRUE);
    }
    grTexSource(GR_TMU0, base0, GR_MIPMAPLEVELMASK_ODD, &ti);
    grTexSource(GR_TMU1, base1, GR_MIPMAPLEVELMASK_EVEN, &ti);
    grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_BLEND, GR_COMBINE_FACTOR_ONE_MINUS_LOD_FRACTION, GR_COMBINE_FUNCTION_BLEND,
                 GR_COMBINE_FACTOR_ONE_MINUS_LOD_FRACTION, FXFALSE, FXFALSE);
    grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_LOCAL,
                 GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    grTexLodBiasValue(GR_TMU0, 0.5f);
    grTexLodBiasValue(GR_TMU1, 0.5f);
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE, GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE,
                   FXFALSE);
    grVertexLayout(GR_PARAM_ST0, offsetof(v_t, s0), GR_PARAM_ENABLE);
    grVertexLayout(GR_PARAM_ST1, offsetof(v_t, s1), GR_PARAM_ENABLE);
    for (int odd = 0; odd < 2; odd++) {
        float k = odd ? 32.0f : 16.0f;          /* Glide units (256 = the texture) per pixel: LOD 4 or 5 */
        uint32_t y0 = odd ? 250u : 20u;
        v_t a = {300, (float)y0, 1, 0, 0, 0, 0}, b = {500, (float)y0, 1, 200 * k, 0, 200 * k, 0},
            c = {300, (float)y0 + 200, 1, 0, 200 * k, 0, 200 * k};
        grDrawTriangle(&a, &b, &c);
        grFinish();
        /* LOD 4.5: TMU0 level 5 (odd), TMU1 level 4, factor 255 - 0x80;
         * LOD 5.5: TMU0 level 5, TMU1 level 6, odd: factor 0x80 */
        uint32_t want = odd ? mix565(lv[5], lv[6], 0x80u) : mix565(lv[5], lv[4], 0x7fu);
        box(odd ? "trilinear 5.5" : "trilinear 4.5", 1, 310, y0 + 10u, 40, 40, want);
    }
    CHECK((m.tmu[0][VR_TEXTUREMODE] & (1u << 30)) && (m.tmu[1][VR_TEXTUREMODE] & (1u << 30)));
    CHECK((m.tmu[0][VR_TLOD] & (3u << 18)) == (3u << 18) && (m.tmu[1][VR_TLOD] & (3u << 18)) == (1u << 19));
    CHECK(((m.tmu[0][VR_TLOD] >> 12) & 63u) == 2u);         /* bias 0.5 in 4.2 */
    grVertexLayout(GR_PARAM_ST0, 0, GR_PARAM_DISABLE);
    grVertexLayout(GR_PARAM_ST1, 0, GR_PARAM_DISABLE);
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT, GR_COMBINE_OTHER_NONE,
                   FXFALSE);
    safety("trilinear");

    /* LFB through the pipeline: fog by the store's depth, then the alpha test */
    GrLfbInfo_t info;
    uint32_t c565 = to565(40, 80, 120), below = pixel(1, 308, 400);
    int32_t wide[3] = {ch565(c565, 0), ch565(c565, 1), ch565(c565, 2)};
    grFogMode(GR_FOG_WITH_TABLE_ON_W);
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565_DEPTH, GR_ORIGIN_UPPER_LEFT, FXTRUE, &info));
    for (uint32_t x = 300; x < 308; x++) ((uint32_t *)((char *)info.lfbPtr + 400 * info.strideInBytes))[x] = 0x5000u << 16 | c565;
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grFinish();
    box("lfb fog", 1, 300, 400, 8, 1, fog565(wide, F, fogt[20]));
    CHECK(pixel(1, 308, 400) == below);
    grFogMode(GR_FOG_DISABLE);
    uint32_t kept = pixel(1, 311, 410);
    grAlphaTestFunction(GR_CMP_GREATER);
    grAlphaTestReferenceValue(0x80);
    CHECK(lock(GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_1555, GR_ORIGIN_UPPER_LEFT, FXTRUE, &info));
    ((uint16_t *)((char *)info.lfbPtr + 410 * info.strideInBytes))[310] = 0xfc00u;   /* alpha 1, red */
    ((uint16_t *)((char *)info.lfbPtr + 410 * info.strideInBytes))[311] = 0x7c00u;   /* alpha 0, red */
    grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    grFinish();
    CHECK(pixel(1, 310, 410) == 0xf800u && pixel(1, 311, 410) == kept);
    CHECK(kept != 0xf800u);
    CHECK(m.unmodelled == 0);
    safety("lfb pipeline");
    fprintf(stderr, "  %s pipeline: draws=%llu pixels=%llu pipeline_stores=%llu afail=%llu unmodelled=%llu\n", CHIP_NAME,
            (unsigned long long)m.draws, (unsigned long long)m.pixels, (unsigned long long)m.lfb_pipeline,
            (unsigned long long)m.afail, (unsigned long long)m.unmodelled);
    grSstWinClose(ctx);
    grGlideShutdown();
    cm_voodoo_glide_bind(NULL);
    munmap(w, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}

#include "voodoo_triple_session.inc"
int main(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "all";
    if (!strcmp(which, "splash")) {
        unsetenv("FX_GLIDE_NO_SPLASH");
        scenario_splash();
        fprintf(stderr, "voodoo-glide %s splash: %s\n", CHIP_NAME, failures ? "FAIL" : "PASS");
        return failures ? 1 : 0;
    }
    setenv("FX_GLIDE_NO_SPLASH", "1", 1);
    if (!strcmp(which,"triple")) {
        scenario_triple();
        fprintf(stderr,"voodoo-glide %s triple: %s\n",CHIP_NAME,failures ? "FAIL" : "PASS");
        return failures ? 1 : 0;
    }
    if (!strcmp(which, "all") || !strcmp(which, "fullscreen")) {
        scenario_fullscreen();
        fprintf(stderr, "voodoo-glide %s fullscreen: %s\n", CHIP_NAME, failures ? "FAIL" : "PASS");
    }
    if (!strcmp(which, "pipeline")) {                    /* round 5 */
        scenario_pipeline();
        fprintf(stderr, "voodoo-glide %s pipeline: %s\n", CHIP_NAME, failures ? "FAIL" : "PASS");
        return failures ? 1 : 0;
    }
    if (!strcmp(which, "env")) {
        scenario_env();
        fprintf(stderr, "voodoo-glide %s env: %s\n", CHIP_NAME, failures ? "FAIL" : "PASS");
        return failures ? 1 : 0;
    }
    if (!strcmp(which, "all") || !strcmp(which, "locks")) {
        int was = failures;
        scenario_locks();
        fprintf(stderr, "voodoo-glide %s locks: %s\n", CHIP_NAME, failures != was ? "FAIL" : "PASS");
    }
    int before = failures;
    if (!strcmp(which, "all") || !strcmp(which, "windowed")) {
        scenario_windowed();
        fprintf(stderr, "voodoo-glide %s windowed: %s\n", CHIP_NAME, failures != before ? "FAIL" : "PASS");
    }
    return failures ? 1 : 0;
}

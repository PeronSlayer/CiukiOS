/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 2: real Glide3x sessions on the host. The Glide3x sst1
 * (Voodoo Graphics) or cvg (Voodoo2) client build of sdk/voodoo/glide
 * (recipe.py: the listed store seam and LFB window changes, the glue in
 * place of the init library), compiled -m32 with CIUKI_GLIDE_SST1 or
 * CIUKI_GLIDE_CVG, talks to the kernel owner (src/kernel/drivers/video/
 * voodoo/voodoo_{owner,verify,hw}.c) through voodoo_owner_control with a
 * copied record, as the kernel binding copies it, and the owner drives the
 * chip model of tests/host/voodoo_model.h. The board window is 16 MiB of
 * address space with only [2 MiB, 6 MiB) accessible, so a Glide access that
 * bypassed the seam faults.
 * Scenarios: fullscreen (relay, clear, flat triangles, swap, region read,
 * direct LFB write/read locks with deferred stores, aux lock, refused locks,
 * texture download and a textured triangle, gamma, ring wraps on Voodoo2,
 * close), windowed (no relay, the front-buffer copy of the windowed path). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <glide.h>
#include <glideutl.h>
#include "glue.h"
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"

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
static unsigned commands[16];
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
    if (command >= 0x50u && command < 0x60u) commands[command - 0x50u]++;
    if (bytes) {
        k = malloc(bytes);
        memcpy(k, record, bytes);
    }
    /* The kernel's own bring-up at OPEN renders anywhere (memory sizing);
     * the safety counters cover what follows it, Glide's streams. */
    if (command == CM_VOODOO_OPEN) m.check = 0;
    int e = voodoo_owner_control(&owner, PID, command, k, bytes);
    if (command == CM_VOODOO_OPEN && !e) {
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
    struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay};
    struct voodoo_display d = {&desk, desk_acquire, desk_release};
    memset(&desk, 0, sizeof(desk));
    memset(commands, 0, sizeof(commands));
    last_error = 0;
    CHECK(voodoo_owner_claim(&owner, &io, CHIP_CVG ? 0x0002 : 0x0001, 2, &d) == 0);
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
    /* one OPEN, plus the glue's probe while the kernel answers QUERY before its bring-up */
    CHECK(commands[CM_VOODOO_OPEN - 0x50] == 1 + cm_voodoo_glide_stats.probe_opens);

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

    /* grLfbReadRegion of the back buffer: a read lock, the window filled
     * through CM_VOODOO_READ_BUFFER */
    uint16_t row[64];
    CHECK(grLfbReadRegion(GR_BUFFER_BACKBUFFER, 280, 150, 40, 1, sizeof(row), row));
    for (unsigned i = 0; i < 40; i++) CHECK(row[i] == pixel(1, 280 + i, 150));
    CHECK(cm_voodoo_glide_stats.lfb_fills >= 1);
    CHECK(commands[CM_VOODOO_READ_BUFFER - 0x50] >= 1);

    /* direct LFB write locks (span style): stores reach the board as
     * records, deferred across same-buffer locks */
    uint64_t flushes = cm_voodoo_glide_stats.lfb_flushes;
    for (unsigned span = 0; span < 4; span++) {
        GrLfbInfo_t info;
        info.size = sizeof(info);
        CHECK(grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE,
                        &info));
        uint16_t *p = (uint16_t *)((char *)info.lfbPtr + (20 + span) * info.strideInBytes);
        for (unsigned x = 10; x < 21; x++) p[x] = (uint16_t)(0xf81fu + span);   /* odd count: a 16-bit record */
        CHECK(grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER));
    }
    CHECK(cm_voodoo_glide_stats.lfb_flushes == flushes);    /* still deferred */
    grFinish();                                             /* an idle: the stores go out */
    CHECK(cm_voodoo_glide_stats.lfb_flushes == flushes + 1);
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
    /* locks the comparison cannot reproduce are refused before any store */
    {
        GrLfbInfo_t info;
        info.size = sizeof(info);
        uint64_t refused = cm_voodoo_glide_stats.lfb_refused, before = owner.stats.submits;
        CHECK(!grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_8888, GR_ORIGIN_UPPER_LEFT, FXFALSE,
                         &info));
        CHECK(!grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXTRUE,
                         &info));
        CHECK(cm_voodoo_glide_stats.lfb_refused == refused + 2);
        grFinish();
        (void)before;
    }
    safety("lfb");

    /* texture download (8x8 RGB565, one LOD) and a textured triangle */
    {
        static uint16_t texels[64];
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
        xyst_t a = {200, 350, 1, 0, 0}, b = {260, 350, 1, 255, 0}, c = {200, 410, 1, 0, 255};
        uint64_t draws = m.draws;
        grDrawTriangle(&a, &b, &c);
        grFinish();
        CHECK(m.tex_writes > tex_writes);
        CHECK(owner.verifier.stats.texture_words > tex_words || m.tex_writes >= tex_writes + 32);
        CHECK(m.draws > draws);
        /* the texels are in TMU 0 memory (the model lays an LOD out at
         * texBaseAddr + (t * 256 + s) * 2, voodoo_model.h vm_tex_store) */
        uint32_t tb = (m.tmu[0][VR_TEXBASEADDR] & 0x7ffffu) << 3, same = 0;
        for (unsigned t = 0; t < 8; t++)
            for (unsigned s = 0; s < 8; s++)
                same += vm_tex_load16(&m, 0, tb + (t * 256u + s) * 2u) == texels[t * 8 + s];
        CHECK(same == 64);
        grVertexLayout(GR_PARAM_Q, 0, GR_PARAM_DISABLE);
        grVertexLayout(GR_PARAM_ST0, 0, GR_PARAM_DISABLE);
        grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT,
                       GR_COMBINE_OTHER_NONE, FXFALSE);
    }
    safety("texture");

    /* gamma: the client computes the table, the kernel loads it */
    {
        FxU32 r[32], g[32], b[32];
        for (unsigned i = 0; i < 32; i++) r[i] = g[i] = b[i] = i * 8u;
        unsigned before = commands[CM_VOODOO_GAMMA - 0x50];
        grLoadGammaTable(32, r, g, b);
        guGammaCorrectionRGB(1.0f, 1.0f, 1.0f);
        CHECK(commands[CM_VOODOO_GAMMA - 0x50] == before + 2);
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
            "lfb locks=%llu fills=%llu cached=%llu flushes=%llu lfb_records=%llu refused=%llu probe_opens=%llu\n",
            CHIP_NAME, (unsigned long long)m.draws, (unsigned long long)m.pixels, (unsigned long long)m.swaps,
            (unsigned long long)cm_voodoo_glide_stats.record_submissions,
            (unsigned long long)cm_voodoo_glide_stats.record_words,
            (unsigned long long)cm_voodoo_glide_stats.packet_submissions,
            (unsigned long long)cm_voodoo_glide_stats.packet_words, (unsigned long long)cm_voodoo_glide_stats.wraps,
            (unsigned long long)cm_voodoo_glide_stats.lfb_locks, (unsigned long long)cm_voodoo_glide_stats.lfb_fills,
            (unsigned long long)cm_voodoo_glide_stats.lfb_fill_cached,
            (unsigned long long)cm_voodoo_glide_stats.lfb_flushes,
            (unsigned long long)cm_voodoo_glide_stats.lfb_records,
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
    fprintf(stderr, "  %s splash: draws=%llu pixels=%llu swaps=%llu tex_writes=%llu\n", CHIP_NAME,
            (unsigned long long)m.draws, (unsigned long long)m.pixels, (unsigned long long)m.swaps,
            (unsigned long long)m.tex_writes);
    grSstWinClose(ctx);
    grGlideShutdown();
    cm_voodoo_glide_bind(NULL);
    munmap(w, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}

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
    if (!strcmp(which, "all") || !strcmp(which, "fullscreen")) {
        scenario_fullscreen();
        fprintf(stderr, "voodoo-glide %s fullscreen: %s\n", CHIP_NAME, failures ? "FAIL" : "PASS");
    }
    int before = failures;
    if (!strcmp(which, "all") || !strcmp(which, "windowed")) {
        scenario_windowed();
        fprintf(stderr, "voodoo-glide %s windowed: %s\n", CHIP_NAME, failures != before ? "FAIL" : "PASS");
    }
    return failures ? 1 : 0;
}

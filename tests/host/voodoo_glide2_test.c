/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 3: real Glide2x sessions on the host, the Glide 2 API
 * that glide2x.dll gives Glide games. The Glide2x sst1 (Voodoo Graphics) or
 * cvg (Voodoo2) client build of sdk/voodoo/glide (recipe.py chips g2-sst1,
 * g2-cvg: the listed store seam and LFB window changes 0005-0008, the glue
 * in place of the init library), compiled -m32, talks to the kernel owner
 * (src/kernel/drivers/video/voodoo/voodoo_{owner,verify,hw}.c) through
 * voodoo_owner_control with a copied record, and the owner drives the chip
 * model (tests/host/voodoo_model.h). As tests/host/voodoo_glide_test.c, with
 * the Glide 2 entry points: grSstQueryHardware, grSstWinOpen (FxBool),
 * GrVertex triangles, grSstIdle, the Glide 2 GrTexInfo, LFB locks (raw and
 * through the pixel pipeline), grLfbReadRegion, grBufferSwap. */
#include "voodoo_transport.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <glide.h>
#include "glue.h"
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "user_trap_host.h"

#if defined(CIUKI_GLIDE_CVG)
#define CHIP_CVG 1
#define CHIP_NAME "g2-cvg"
#else
#define CHIP_CVG 0
#define CHIP_NAME "g2-sst1"
#endif
#define PID 78u

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct vm m;
static struct voodoo_owner owner;
static int acquires, releases, last_error;
static unsigned commands[32];
static uint64_t open_fifo_violations;
static int desk_acquire(void *c) { (void)c; acquires++; return 0; }
static void desk_release(void *c) { (void)c; releases++; }
static int transport(unsigned command, void *record, uint32_t bytes)
{
    void *k = NULL;
    if (command >= 0x50u && command < 0x70u) commands[command - 0x50u]++;
    if (bytes) { k = malloc(bytes); memcpy(k, record, bytes); }
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI)) m.check = 0;
    int e = voodoo_host_control(&owner, PID, command, k, bytes);
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI) && !e) { m.check = 1; open_fifo_violations = m.fifo_violations; }
    if (bytes) { memcpy(record, k, bytes); free(k); }
    if (e && !last_error) {
        last_error = e;
        fprintf(stderr, "  refused command 0x%x bytes %u error %d why=%s\n", command, bytes, e,
                owner.verifier.why ? owner.verifier.why : "-");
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
static void safety(const char *when)
{
    CHECK(m.outside == 0);
    CHECK(m.fifo_hits == 0);
    CHECK(m.lock_violations == 0);
    CHECK(m.init_violations == 0);
    CHECK(m.fifo_violations == open_fifo_violations);
    CHECK(m.unknown_packets == 0);
    CHECK(owner.stats.refused == 0 && owner.verifier.stats.refused == 0);
    CHECK(cm_voodoo_glide_stats.stray == 0 && cm_voodoo_glide_stats.float_lvalues == 0);
    CHECK(cm_voodoo_glide_error() == 0 && last_error == 0);
    if (owner.verifier.why || last_error || cm_voodoo_glide_error())
        fprintf(stderr, "  %s %s: verifier=%s owner_error=%d glue_error=%d\n", CHIP_NAME, when,
                owner.verifier.why ? owner.verifier.why : "-", last_error, cm_voodoo_glide_error());
}
static void vertex(GrVertex *v, float x, float y)
{
    memset(v, 0, sizeof(*v));
    v->x = x; v->y = y; v->oow = 1.0f;
}

static void scenario_session(void)
{
    vm_init(&m, CHIP_CVG, DAC_ICS, CHIP_CVG ? 4 : 2, CHIP_CVG ? 2 : 1, 2, CHIP_CVG ? 2 : 0);
    struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    struct voodoo_display d = {0, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, CHIP_CVG ? 0x0002 : 0x0001, 2, &d) == 0);
    user_trap_host_voodoo(&owner, PID);
    unsigned char *w = window_map();
    CHECK(w != NULL);
    if (!w) return;
    memset(&cm_voodoo_glide_stats, 0, sizeof(cm_voodoo_glide_stats));
    struct cm_voodoo_glide_io gio = {transport, w, CM_VOODOO_OPEN_FULLSCREEN, NULL};
    cm_voodoo_glide_bind(&gio);

    grGlideInit();
    GrHwConfiguration hw;
    memset(&hw, 0, sizeof(hw));
    CHECK(grSstQueryHardware(&hw));
    CHECK(hw.num_sst == 1);
    /* Glide2x cvg reports a Voodoo2 as GR_SSTTYPE_VOODOO "for backwards
     * compatability" unless FX_GLIDE_REPORT_REAL_HW is set (disst.c:143-155) */
    CHECK(hw.SSTs[0].type == GR_SSTTYPE_VOODOO);
    setenv("FX_GLIDE_REPORT_REAL_HW", "1", 1);
    {
        GrHwConfiguration real;
        CHECK(grSstQueryHardware(&real) && real.SSTs[0].type == (CHIP_CVG ? GR_SSTTYPE_Voodoo2 : GR_SSTTYPE_VOODOO));
    }
    unsetenv("FX_GLIDE_REPORT_REAL_HW");
    CHECK(hw.SSTs[0].sstBoard.VoodooConfig.fbRam == m.fb_mb);
    CHECK(hw.SSTs[0].sstBoard.VoodooConfig.nTexelfx == m.tmus);
    CHECK(hw.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRam == m.tmu_mb[0]);
    if (hw.SSTs[0].sstBoard.VoodooConfig.fbRam != m.fb_mb)
        fprintf(stderr, "  %s: type=%d fbRam=%d nTexelfx=%d tmuRam=%d\n", CHIP_NAME, (int)hw.SSTs[0].type,
                hw.SSTs[0].sstBoard.VoodooConfig.fbRam, hw.SSTs[0].sstBoard.VoodooConfig.nTexelfx,
                hw.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRam);
    CHECK(owner.stats.detects == 1 && commands[CM_VOODOO_OPEN_VIDEO - 0x50] == 0);   /* QUERY, no probe */
    grSstSelect(0);
    CHECK(grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1));
    if (owner.state != VOODOO_SESSION) { fprintf(stderr, "  %s: no session (error %d)\n", CHIP_NAME, last_error); return; }
    m.check = 1;
    open_fifo_violations = m.fifo_violations;
    CHECK(owner.fullscreen && acquires == 1);

    /* flat triangles with GrVertex */
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT,
                   GR_COMBINE_OTHER_NONE, FXFALSE);
    grDitherMode(GR_DITHER_DISABLE);
    grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
    grRenderBuffer(GR_BUFFER_BACKBUFFER);
    grBufferClear(0xff0000ffu, 0, 0xffff);
    GrVertex a, b, c;
    vertex(&a, 100, 100); vertex(&b, 300, 100); vertex(&c, 100, 300);
    grConstantColorValue(0xff00ff00u);
    grDrawTriangle(&a, &b, &c);
    vertex(&a, 400, 300); vertex(&b, 600, 300); vertex(&c, 600, 450);
    grConstantColorValue(0xffff0000u);
    grDrawTriangle(&a, &b, &c);
    grSstIdle();
    CHECK(pixel(1, 150, 150) == 0x07e0u);
    CHECK(pixel(1, 580, 320) == 0xf800u);
    CHECK(pixel(1, 50, 50) == 0x001fu);
    if (pixel(1, 150, 150) != 0x07e0u) fprintf(stderr, "  %s: pixel 0x%04x\n", CHIP_NAME, pixel(1, 150, 150));
    safety("triangles");

    /* texture download (Glide 2 GrTexInfo) and a textured triangle */
    {
        static uint16_t texels[64];
        for (unsigned i = 0; i < 64; i++) texels[i] = (uint16_t)(0x8000u | (i * 0x0101u));
        GrTexInfo ti;
        ti.smallLod = ti.largeLod = GR_LOD_8;
        ti.aspectRatio = GR_ASPECT_1x1;
        ti.format = GR_TEXFMT_RGB_565;
        ti.data = texels;
        FxU32 base = grTexMinAddress(GR_TMU0);
        uint64_t tex_writes = m.tex_writes, draws = m.draws;
        grTexDownloadMipMap(GR_TMU0, base, GR_MIPMAPLEVELMASK_BOTH, &ti);
        grTexSource(GR_TMU0, base, GR_MIPMAPLEVELMASK_BOTH, &ti);
        grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_LOCAL,
                     GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
        grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE, GR_COMBINE_LOCAL_NONE,
                       GR_COMBINE_OTHER_TEXTURE, FXFALSE);
        vertex(&a, 200, 350); vertex(&b, 260, 350); vertex(&c, 200, 410);
        b.tmuvtx[0].sow = 255.0f; c.tmuvtx[0].tow = 255.0f;
        a.tmuvtx[0].oow = b.tmuvtx[0].oow = c.tmuvtx[0].oow = 1.0f;
        grDrawTriangle(&a, &b, &c);
        grSstIdle();
        CHECK(m.tex_writes > tex_writes && m.draws > draws);
        /* round 5: the 8x8 LOD at Glide's start address, rows of 8 texels
         * (the model lays every LOD out as the chip does) */
        uint32_t same = 0;
        for (unsigned t = 0; t < 8; t++)
            for (unsigned s = 0; s < 8; s++) same += vm_tex_load16(&m, 0, base + (t * 8u + s) * 2u) == texels[t * 8 + s];
        CHECK(same == 64);
        grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT,
                       GR_COMBINE_OTHER_NONE, FXFALSE);
    }
    safety("texture");

    /* LFB: a raw 565 lock, a pixel-pipeline lock (only the stores made
     * reach the board), grLfbReadRegion */
    {
        GrLfbInfo_t info;
        info.size = sizeof(info);
        CHECK(grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info));
        uint16_t *p = (uint16_t *)((char *)info.lfbPtr + 20 * info.strideInBytes);
        for (unsigned x = 10; x < 21; x++) p[x] = 0xf81fu;
        CHECK(grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER));
        grSstIdle();
        for (unsigned x = 9; x < 22; x++) CHECK(pixel(1, x, 20) == ((x >= 10 && x < 21) ? 0xf81fu : 0x001fu));
        uint64_t pipe = m.lfb_pipeline;
        CHECK(grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_LOWER_LEFT, FXTRUE, &info));
        p = (uint16_t *)((char *)info.lfbPtr + 30 * info.strideInBytes);
        for (unsigned x = 0; x < 40; x += 4) p[x] = 0xffe0u;
        CHECK(grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER));
        grSstIdle();
        CHECK(m.lfb_pipeline == pipe + 10u);
        for (unsigned x = 0; x < 40; x++) CHECK(pixel(1, x, 479u - 30u) == ((x % 4u) ? 0x001fu : 0xffe0u));
        uint16_t row[40];
        CHECK(grLfbReadRegion(GR_BUFFER_BACKBUFFER, 0, 449, 40, 1, sizeof(row), row));
        for (unsigned x = 0; x < 40; x++) CHECK(row[x] == pixel(1, x, 449));
    }
    safety("lfb");

    /* frames: swaps (and on Voodoo2 the ring wraps) */
    uint64_t swaps = m.swaps;
    for (unsigned frame = 0; frame < 8; frame++) {
        grBufferClear(0xff000000u | frame, 0, 0xffff);
        for (unsigned i = 0; i < 700; i++) {
            float x = (float)(i % 600), y = (float)((i * 7) % 440);
            vertex(&a, x, y); vertex(&b, x + 30, y + 5); vertex(&c, x + 3, y + 35);
            grConstantColorValue(0xff000000u | (i * 0x10203u));
            grDrawTriangle(&a, &b, &c);
        }
        grBufferSwap(1);
    }
    grSstIdle();
    CHECK(m.swaps == swaps + 8);
    if (CHIP_CVG) CHECK(cm_voodoo_glide_stats.packet_submissions > 0 && cm_voodoo_glide_stats.direct_cvg_registers == 0);
    else CHECK(cm_voodoo_glide_stats.record_submissions > 0);
    safety("frames");
    fprintf(stderr, "  %s session: draws=%llu pixels=%llu swaps=%llu records=%llu packets=%llu wraps=%llu lfb_locks=%llu\n",
            CHIP_NAME, (unsigned long long)m.draws, (unsigned long long)m.pixels, (unsigned long long)m.swaps,
            (unsigned long long)cm_voodoo_glide_stats.record_submissions,
            (unsigned long long)cm_voodoo_glide_stats.packet_submissions,
            (unsigned long long)cm_voodoo_glide_stats.wraps, (unsigned long long)cm_voodoo_glide_stats.lfb_locks);
    grSstWinClose();
    CHECK(owner.state == VOODOO_IDLE && !owner.fullscreen && releases == 1);
    grGlideShutdown();
    safety("close");
    cm_voodoo_glide_bind(NULL);
    munmap(w, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}

#include "voodoo_triple_session.inc"
int main(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "session";
    if (!strcmp(which, "splash")) unsetenv("FX_GLIDE_NO_SPLASH");
    else setenv("FX_GLIDE_NO_SPLASH", "1", 1);
    if (!strcmp(which,"triple")) scenario_triple(); else scenario_session();
    fprintf(stderr, "voodoo-glide2 %s %s: %s\n", CHIP_NAME, which, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

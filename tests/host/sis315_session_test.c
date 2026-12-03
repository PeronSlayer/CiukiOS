/* SPDX-License-Identifier: GPL-2.0-only
 * fx-sis315 round 4: the SiS 315/330 3D session unit itself (src/kernel/drivers/video/sis/
 * sis315_3d_gl.c), compiled into this host program with a fake kernel (tests/host/sis315_session_fixture.h,
 * moved out of this file in fx-sis315win). Covered: the attempt marker, the first-use functional test (pass,
 * wrong pixels, hang; fx-sis315win: its 2D copy too), losing the 3D path only, a retained earlier marker,
 * copied streams and refusals, the idle barrier, pitch-aware plane transfers, the swap through the 2D
 * engine's plane copy (fx-sis315win: the one-rectangle case of the window present) and its CPU fallback and
 * fault, the provider's stop under the presenter and attempt_retire, both chip classes. One line per phase.
 * The windowed session: tests/host/sis315_window_present_test.c. */
#include "sis315_session_fixture.h"

/* ---- phases ------------------------------------------------------------------------------- */

static void session(uint16_t device)
{
    struct ciuki_drm_info info = {0}, plan;
    uint32_t handle;
    boot(device);
    /* QUERY plans and opens nothing. */
    struct ciuki_w32_render3d_args q = args(CIUKI_DRM_QUERY, 0, 0, sizeof(info));
    CHECK(!call(&q, &info, 50));
    CHECK(info.driver == SIS315_DRM_DRIVER_ID && info.chipset == device && info.width == W && info.height == H &&
          info.color_bits == 32 && info.depth_bits == 24 && info.front == 0 && info.color_pitch == PITCH &&
          info.back % PITCH == 0 && info.back >= PITCH * H && info.depth_pitch == 2432u && info.aperture_pitch == W * 4u);
    CHECK(!marker_exists && !rec && !view_maps && claim_handle < 0);
    plan = info;
    /* OPEN: the marker first (outside the presenter), then the session and its functional test. */
    CHECK(!open_client(&info, &handle) && !memcmp(&info, &plan, sizeof(info)) && handle);
    CHECK(marker_retained() && marker_held && STATE() == SIS315_3D_OPEN && view == vram && view_maps == 1);
    CHECK(claim_handle >= 0 && resources[claim_handle].state == RS_ACTIVE &&
          resources[claim_handle].start == FRAME + info.back && resources[claim_handle].end == FRAME + rec->layout.free_end);
    /* the self-test: its triangle and fill, then (fx-sis315win) its 2D copy of the fill quarter onto the triangle's */
    CHECK(model_runs == 1 && px(info.back, 12, 3) == 0xff0000ffu && px(info.back, 3, 7) == 0xffff0000u &&
          px(info.back, 8, 12) == 0xffff0000u && px(info.back, 3, 12) == 0xff0000ffu && px(info.back, 7, 15) == 0xff0000ffu);
    CHECK(copies == 1 && copy_rects == 1 && last_copy.src == info.back && last_copy.dst == info.back + 8u * PITCH &&
          last_copy.src_pitch == PITCH && last_copy.dst_pitch == PITCH && last_copy.bpp == 32 && last_copy.count == 1 &&
          last_copy.rect[0][0] == 8 && last_copy.rect[0][1] == 0 && last_copy.rect[0][2] == 0 && last_copy.rect[0][3] == 0 &&
          last_copy.rect[0][4] == 8 && last_copy.rect[0][5] == 8);
    CHECK(section_enters == section_leaves && !in_section && !lost3d && !sis315_fx_quarantines);
    struct ciuki_w32_render3d_args again = args(CIUKI_DRM_OPEN, 0x78, 0, sizeof(info));
    CHECK(call(&again, &info, 51) == -EBUSY);
    /* CONTROL SUBMIT: copied, verified, executed, proved idle. */
    unsigned n = client_stream(&info, device, 0xff102030u, 0xff00ff00u);
    struct ciuki_w32_render3d_args c = args(CIUKI_DRM_CONTROL, 0x77, handle, n * 4u);
    c.resource = SIS315_DRM_CMD_SUBMIT;
    CHECK(!call(&c, stream, 50) && model_runs == 2 && drm_model.controls == 1 && drm_model.copied == n * 4u);
    CHECK(px(info.back, 10, H - 10) == 0xff00ff00u && px(info.back, W - 10, 10) == 0xff102030u);
    /* A refused stream reaches nothing; foreign clients never reach the owner. */
    {
        uint32_t *bad = malloc(n * 4u);
        unsigned runs = model_runs, writes = queue_writes;
        memcpy(bad, stream, n * 4u);
        for (unsigned i = 0; i + 1 < n; ++i)
            if (bad[i] == (SIS315_W3D | 0x8b28u)) { bad[i + 1] ^= 0x00100000u; break; }   /* colour address moved */
        CHECK(call(&c, bad, 50) == -EINVAL && model_runs == runs && queue_writes == writes);
        free(bad);
    }
    CHECK(call(&c, stream, 51) == -EACCES);
    struct ciuki_w32_render3d_args f = c; f.bytes = n * 4u - 2u;
    CHECK(call(&f, stream, 50) == -EINVAL);
    f = c; f.resource = 99;
    CHECK(call(&f, stream, 50) == -ENOTTY);
    section_busy = true;
    CHECK(call(&c, stream, 50) == -EBUSY);
    section_busy = false;
    /* IDLE barrier. */
    struct ciuki_w32_render3d_args idle = args(CIUKI_DRM_CONTROL, 0x77, handle, 0);
    idle.resource = SIS315_DRM_CMD_IDLE;
    CHECK(!call(&idle, 0, 50));
    /* Transfers: the texture heap linearly, the planes as packed rows onto pitched surfaces. */
    {
        static uint8_t row[2u * W * 4u], back[2u * W * 4u];
        for (unsigned i = 0; i < sizeof row; ++i) row[i] = (uint8_t)(i * 13u + 5u);
        struct ciuki_w32_render3d_args up = args(CIUKI_DRM_UPLOAD, 0x77, handle, 256u);
        up.format = CIUKI_DRM_TEXTURE; up.resource = 64u;
        CHECK(!call(&up, row, 50) && !memcmp(vram + info.texture + 64u, row, 256u));
        struct ciuki_w32_render3d_args rd = up; rd.kind = CIUKI_DRM_READ;
        CHECK(!call(&rd, back, 50) && !memcmp(back, row, 256u));
        /* Depth: rows 2 and 3 packed (W * 4 bytes each) land on depth rows 2 and 3, 2432 apart. */
        up = args(CIUKI_DRM_UPLOAD, 0x77, handle, W * 4u + 40u);
        up.format = CIUKI_DRM_DEPTH; up.resource = 2u * W * 4u;
        CHECK(!call(&up, row, 50));
        CHECK(!memcmp(vram + info.depth + 2u * info.depth_pitch, row, W * 4u) &&
              !memcmp(vram + info.depth + 3u * info.depth_pitch, row + W * 4u, 40u) &&
              vram[info.depth + 2u * info.depth_pitch + W * 4u] == 0);                 /* the pitch gap untouched */
        rd = up; rd.kind = CIUKI_DRM_READ; memset(back, 0, sizeof back); rd.bytes = W * 4u;
        CHECK(!call(&rd, back, 50) && !memcmp(back, row, W * 4u));
        /* Back plane: the last packed row, and one byte past the plane is refused. */
        up = args(CIUKI_DRM_UPLOAD, 0x77, handle, W * 4u);
        up.format = CIUKI_DRM_BACK; up.resource = (H - 1u) * W * 4u;
        CHECK(!call(&up, row, 50) && !memcmp(vram + info.back + (H - 1u) * PITCH, row, W * 4u));
        up.resource = (H - 1u) * W * 4u + 1u;
        CHECK(call(&up, row, 50) == -EINVAL);
        up.format = 9; up.resource = 0;
        CHECK(call(&up, row, 50) == -EINVAL);
        CHECK(drains >= 3);
    }
    /* PRESENT: fx-sis315win, the 2D engine's plane copy of the back plane onto the scanout (the one-rectangle case
     * of the window present: sis315_3d_owner_present, xf86-video-sis sis310_accel.c SiSPrepareCopy/SiSCopy). */
    n = client_stream(&info, device, 0xff445566u, 0xffff8800u);
    CHECK(!call(&c, stream, 50));
    struct ciuki_w32_render3d_args pr = args(CIUKI_DRM_PRESENT, 0x77, handle, 0);
    unsigned syncs = sis315_fx_syncs;
    CHECK(!call(&pr, 0, 50) && copies == 2 && sis315_fx_syncs == syncs + 1);
    CHECK(last_copy.src == info.back && last_copy.src_pitch == PITCH && last_copy.dst == info.front &&
          last_copy.dst_pitch == PITCH && last_copy.bpp == 32 && last_copy.count == 1 && !last_copy.rect[0][0] &&
          !last_copy.rect[0][1] && !last_copy.rect[0][2] && !last_copy.rect[0][3] && last_copy.rect[0][4] == W &&
          last_copy.rect[0][5] == H);
    CHECK(px(0, 10, H - 10) == 0xffff8800u && px(0, W - 10, 10) == 0xff445566u);
    /* The DDX refuses the copy before its queue: the CPU copy through the kernel's view, no fault. */
    memset(vram, 0, PITCH * H);
    copy_mode = 1;
    CHECK(!call(&pr, 0, 50) && copies == 3 && !sis315_fx_quarantines);
    CHECK(px(0, 10, H - 10) == 0xffff8800u && px(0, W - 10, 10) == 0xff445566u && px(0, W - 1, H - 1) == px(info.back, W - 1, H - 1));
    copy_mode = 0;
    /* CLOSE: revoke, idle, hand-back, view, claim, then the marker outside the presenter. */
    struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, handle, 0);
    CHECK(call(&cl, 0, 51) == -EACCES && STATE() == SIS315_3D_OPEN);
    CHECK(!call(&cl, 0, 50) && STATE() == SIS315_3D_CLOSED && !view && view_revokes == 1 && resources_released());
    CHECK(!marker_held && marker_exists && !marker_size && !rec && section_enters == section_leaves);
    CHECK(call(&c, stream, 50) == -EACCES);
    /* The next client: a later session generation, a new marker. */
    CHECK(!open_client(&info, &handle) && rec->generation == 2 && marker_retained() && view_maps == 2);
    cl = args(CIUKI_DRM_CLOSE, 0x77, handle, 0);
    CHECK(!call(&cl, 0, 50) && !marker_size);
    printf("sis315 session class 0x%x: marker, first-use test, %u copied controls, refusals, idle, pitch-aware transfers, "
           "2D-engine plane copy and CPU-copy swap, close, next generation PASS\n", sis315_3d_class(device), drm_model.controls);
}

/* A failed first-use test: wrong pixels lose only the 3D path; a hang quarantines the provider. */
static void lost_paths(uint16_t device)
{
    struct ciuki_drm_info info = {0};
    uint32_t handle;
    /* Wrong pixels from an idle engine. */
    boot(device);
    chip_drops_stream = true;
    CHECK(open_client(&info, &handle) == -ENODEV);
    CHECK(lost3d && lose_logs == 1 && !sis315_fx_quarantines && !sis315_fx_engine.quarantined);
    CHECK(STATE() == SIS315_3D_CLOSED && !view && view_revokes == 1 && resources_released());
    CHECK(marker_retained() && marker_held);                       /* a retained 3D attempt */
    const struct render3d_backend *b = sis315_3d_backend();
    CHECK(!b->qualified(svc.device, GEN));
    struct ciuki_w32_render3d_args q = args(CIUKI_DRM_QUERY, 0, 0, sizeof(info));
    CHECK(call(&q, &info, 50) == -EACCES);                          /* the transport: backend unqualified */
    {
        struct sis315_3d_layout l;
        CHECK(plan(24, &l) == -EOPNOTSUPP);                         /* and plan() refuses for the boot */
    }
    CHECK(!sis315_3d_attempt_retire(&fs) && marker_retained());      /* never retired */
    CHECK(!sis315_3d_stop() && marker_retained());
    sis315_3d_module_release();
    CHECK(!rec && !marker_held && window_releases == 1 && marker_retained());  /* the file stays on disk */
    /* A hang in the test: the provider is quarantined (the shared queue is in an unknown state). */
    boot(device);
    chip_hang_on_stream = true;
    CHECK(open_client(&info, &handle) == -EIO);
    CHECK(sis315_fx_quarantines == 1 && sis315_fx_engine.quarantined && !strcmp(sis315_fx_reason, "sis315_3d_selftest_hang"));
    CHECK(marker_retained());
    chip_hang_on_stream = false;
    CHECK(!b->qualified(svc.device, GEN));
    /* An earlier boot's attempt that never ended: the 3D path stays out, no session is tried. */
    boot(device);
    marker_exists = true; marker_size = 20; strcpy(marker_text, "driver=sis315-3d\nx\n");
    CHECK(open_client(&info, &handle) == -EIO && lost3d && !rec && !view_maps && !queue_writes);
    CHECK(marker_size == 20 && !sis315_fx_quarantines);
    /* A marker that cannot be written: the same, nothing on the chip. */
    boot(device);
    fs_fail = -FS_EIO;
    CHECK(open_client(&info, &handle) == -FS_EIO && lost3d && !view_maps && !queue_writes);
    /* fx-sis315win: the self-test's 2D copy. A copy that moved nothing (an idle engine, wrong pixels) and a copy the
     * DDX refuses lose the 3D path only; an engine that never finishes the copy quarantines the provider. */
    boot(device);
    copy_mode = 4;
    CHECK(open_client(&info, &handle) == -ENODEV && copies == 1 && lost3d && !sis315_fx_quarantines);
    CHECK(STATE() == SIS315_3D_CLOSED && !view && resources_released() && marker_retained());
    boot(device);
    copy_mode = 1;
    CHECK(open_client(&info, &handle) == -ENODEV && copies == 1 && lost3d && !sis315_fx_quarantines);
    boot(device);
    copy_mode = 3;
    CHECK(open_client(&info, &handle) == -EIO && sis315_fx_quarantines == 1 &&
          !strcmp(sis315_fx_reason, "sis315_3d_selftest_copy_hang") && sis315_fx_engine.quarantined && marker_retained());
    copy_hang_pending = false;
    printf("sis315 session class 0x%x: wrong pixels lose the 3D path only (marker retained, plan refused, never "
           "retired), a hang quarantines, a retained or unwritable marker keeps the path out; the self-test's 2D copy: "
           "nothing moved or refused loses the 3D path, a copy that never completes quarantines PASS\n",
           sis315_3d_class(device));
}

/* The provider's stop under the presenter, attempt_retire outside it, and a faulting swap. */
static void stop_paths(uint16_t device)
{
    struct ciuki_drm_info info = {0};
    uint32_t handle;
    boot(device);
    CHECK(!open_client(&info, &handle));
    unsigned n = client_stream(&info, device, 0xff000000u, 0xffffffffu);
    struct ciuki_w32_render3d_args c = args(CIUKI_DRM_CONTROL, 0x77, handle, n * 4u);
    c.resource = SIS315_DRM_CMD_SUBMIT;
    CHECK(!call(&c, stream, 50));
    unsigned files = fs_calls;
    in_section = true;                         /* the provider's stop runs with the presenter held */
    CHECK(!sis315_3d_stop());
    in_section = false;
    CHECK(fs_calls == files && STATE() == SIS315_3D_CLOSED && !view && resources_released() && !client.open);
    CHECK(marker_retained() && marker_held && !plat.consumer && !svc.admission);     /* owed to attempt_retire */
    CHECK(!sis315_3d_attempt_retire(&fs) && !marker_held && !marker_size && !rec);
    CHECK(!sis315_3d_attempt_retire(&fs));     /* nothing owed: no file call */
    /* A retirement that cannot clear returns the error (display_driver.h: blocks the restart). */
    boot(device);
    CHECK(!open_client(&info, &handle));
    in_section = true; CHECK(!sis315_3d_stop()); in_section = false;
    fs_fail = -FS_EIO;
    CHECK(sis315_3d_attempt_retire(&fs) == -FS_EIO && marker_held && marker_retained());
    CHECK(!sis315_3d_attempt_retire(&fs) && !marker_held && !marker_size);
    /* An engine fault in the 2D copy of a swap (after its first queue write) quarantines the provider. */
    boot(device);
    CHECK(!open_client(&info, &handle));
    copy_mode = 2;
    struct ciuki_w32_render3d_args pr = args(CIUKI_DRM_PRESENT, 0x77, handle, 0);
    CHECK(call(&pr, 0, 50) == -EIO && sis315_fx_quarantines == 1 && !strcmp(sis315_fx_reason, "sis315_3d_present_failed") &&
          sis315_fx_engine.quarantined && plat.lost);
    CHECK(call(&pr, 0, 50) != 0);
    in_section = true; CHECK(!sis315_3d_stop()); in_section = false;
    CHECK(STATE() == SIS315_3D_CLOSED && resources_released());
    CHECK(!sis315_3d_attempt_retire(&fs) && marker_retained());     /* a quarantined engine keeps it */
    printf("sis315 session class 0x%x: stop under the presenter (no file I/O), attempt_retire (cleared, error "
           "returned, nothing owed), swap copy fault quarantines and keeps the marker PASS\n", sis315_3d_class(device));
}

int main(void)
{
    static const uint16_t devices[2] = {0x0325, 0x0330};
    vram = aligned_alloc(4096, VRAM);
    CHECK(vram);
    for (unsigned i = 0; i < 2; ++i) {
        session(devices[i]);
        lost_paths(devices[i]);
        stop_paths(devices[i]);
    }
    if (rec) kpages_free(rec, sizeof(*rec));
    free(window_cookie);
    free(vram);
    printf("sis315 session: all checks PASS\n");
    return 0;
}

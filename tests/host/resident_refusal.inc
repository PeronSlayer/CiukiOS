/* fx-gpuedges E2: the owner's off-screen query (driver.c offscreen) when the DDX refuses the resident rows.
 * Shared by trident_platform_test.c and s3virge_platform_test.c, which include their production driver.c
 * with registry models; RR_PORT(name) names the family's DDX port entry. The DDX port is a model here:
 * the rows call (refused on demand), the frame start (AdjustFrame) and the retrace wait.
 *
 * A heap the DDX accepted at an earlier query (published: offered to the presenter, possibly the
 * scanout of a flip) goes back only through resident_release: sync, the display homed to row 0, the
 * retrace, the DDX rows cleared, then the registry release, as upstream homes the frame before the
 * off-screen memory returns (xorg-server 1.7.7 hw/xfree86/common/xf86DGA.c xf86SetDGAMode: SetMode(NULL)
 * restores the frame, then EnableDisableFBAccess(TRUE)). A give-back that cannot be proved quarantines
 * the claim (never planned again). A heap claimed by the refused query itself was never published and
 * is released as before.
 * SPDX-License-Identifier: MIT */
static unsigned rr_rows_calls, rr_vblanks, rr_last_rows = ~0u, rr_frame = ~0u;
static int rr_refuse;   /* rr_sync_ok: the fixture's video_sync model succeeds */
int RR_PORT(resident_rows)(struct xddx *p, unsigned rows)
{ (void)p; rr_rows_calls++; rr_last_rows = rows; return rows && rr_refuse ? rr_refuse : 0; }
int RR_PORT(adjust_frame)(struct xddx *p, unsigned row) { (void)p; rr_frame = row; return 0; }
int RR_PORT(wait_vblank)(struct xddx *p) { (void)p; rr_vblanks++; return 0; }
void registry_inventory(struct registry_inventory_copy *out)
{
    memset(out, 0, sizeof(*out));
    for (unsigned i = 0; i < NCLAIMS; i++)
        if (resources[i].state != RS_RELEASED) out->resources[out->resource_count++] = resources[i];
}
static int rr_claim_state(void) { return state.resident.claim >= 0 ? (int)resources[state.resident.claim].state : -1; }
static void rr_owner(void)
{
    struct video_native *s = &state.native;
    s->ready = true; s->cpu_safe = true; s->quarantined = false;
    s->fb = (struct fb_device){.phys = 0xe0000000u, .pitch = 2048, .width = 1024, .height = 600,
                               .size = 2048u * 600u, .bpp = 16};
    state.ddx.port = (struct xddx *)(uintptr_t)1;
    resident_heap_init(&state.resident, &s->fb, 0x3fe000u, 2048, "rr-resident");
    rr_refuse = 0; rr_sync_ok = true; rr_rows_calls = rr_vblanks = 0; rr_last_rows = rr_frame = ~0u;
}
static void resident_refusal(const char *family)
{
    struct video_native *s = &state.native;
    uint32_t first = 0, end;
    /* 1. a heap refused by the query that claimed it: never published, plain release, scanout untouched */
    rr_owner(); rr_refuse = -EOPNOTSUPP;
    assert(!offscreen(s, &first) && !first && rr_rows_calls == 1);
    assert(state.resident.claim < 0 && rr_frame == ~0u && !rr_vblanks);
    for (unsigned i = 0; i < NCLAIMS; i++) assert(resources[i].state == RS_RELEASED);
    /* 2. a published heap holding the scanout, refused at a later query: homed, then released */
    rr_refuse = 0;
    end = offscreen(s, &first);
    assert(end > first && first >= s->fb.height && rr_claim_state() == RS_ACTIVE);
    const int claim = state.resident.claim;
    assert(!flip(s, first, false) && rr_frame == first);
    rr_refuse = -EOPNOTSUPP;
    assert(!offscreen(s, &first) && !first);
    assert(rr_frame == 0 && rr_vblanks == 1 && rr_last_rows == 0);   /* AdjustFrame(0), retrace, rows 0 */
    assert(state.resident.claim < 0 && resources[claim].state == RS_RELEASED);
    /* the next query plans and publishes the same band again */
    rr_refuse = 0;
    assert(offscreen(s, &first) == end && rr_claim_state() == RS_ACTIVE);
    /* 3. the give-back cannot be proved (sync fails): the claim is quarantined, the scanout is not
     * declared free, and the band is never planned again */
    assert(!flip(s, first, false) && rr_frame == first);
    rr_refuse = -EOPNOTSUPP; rr_sync_ok = false;
    const int held = state.resident.claim;
    assert(!offscreen(s, &first) && !first);
    assert(resources[held].state == RS_QUARANTINED && state.resident.claim == held);
    rr_refuse = 0; rr_sync_ok = true; s->cpu_safe = true;
    assert(!offscreen(s, &first) && !first && resources[held].state == RS_QUARANTINED);
    assert(flip(s, end - s->fb.height, false) == -EINVAL);   /* no flip into a quarantined band */
    rr_sync_ok = false;
    printf("fx-gpuedges E2 %s: a refused fresh heap released as before; a refused published heap homed (AdjustFrame 0, "
           "retrace, rows 0) before its release (before: released under the scanout); an unproved give-back "
           "quarantined, never planned again PASS\n", family);
}

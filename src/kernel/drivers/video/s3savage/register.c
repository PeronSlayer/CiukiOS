/* X.Org Savage DDX registration over CiukiOS resource/DRM owners.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/display_driver.h>
#include "savage2d.h"
#include "platform.h"
#include "../render3d.h"
extern const struct render3d_backend *savage3d_backend(void) __attribute__((weak));
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=2048,
    .backend=savage3d_backend
};
static const struct display_match matches[] = {
#define SAVAGE_DEVICE(id, chip) {0x5333,id,3,255},
#include "savage_ids.h"
#undef SAVAGE_DEVICE
};
static bool mode_adapter(const struct pci_func *p)
{ return savage2d_supported(p); }
static const struct display_mode_provider modes = {
    savage_display_supported, savage_display_prepare,
    savage_display_begin, savage_display_write,
    savage_display_end, savage_display_complete, savage_display_lfb,
    savage_display_publish, 8, /* packed setup verifies SR1B bit 4 */
    savage_display_set_mode, true, savage_display_set_timing, savage_display_vbe,
    savage_display_lease_prepare, savage_display_lease_palette, /* fx-ddraw8b */
    savage_display_lease_dac_bits, /* fx-gamesquit round 3 */
    savage_display_lease_gamma, /* fx-d3dsav round 2 */
    savage_display_lease_vblank, /* fx-wormsflick */
    NULL, NULL, /* optional retained console suspend/resume */
    savage_display_return_open, /* fx-modeset round 2 */
    NULL, NULL, NULL, /* fx-m64true: no native desktop modes */
    savage_display_switch_supported /* fx-modeseam round 2 */
};
static int selftest(uint64_t deadline, void (*line)(void *, const char *), void *ctx,
                    struct display_selftest_result *out)
{
    struct savage_sweep_result r = {.first=-1};
    int e = savage2d_hardware_sweep(deadline,line,ctx,&r);
    *out = (struct display_selftest_result){r.tried,r.passed,r.skipped,r.timeouts,r.completed,r.first,r.error,r.restored};
    return e;
}
static int cursor_test(const struct accel_ops *ops,uint64_t deadline,bool (*cancel)(void *),void *ctx)
{
    if (!ops || !ops->cursor_set || !ops->cursor_move || !ops->cursor_show) return -EOPNOTSUPP;
    /* The existing driver reads back cursor enable in SHOW and cursor base
     * in SET. MOVE currently supplies submission evidence only. No static
     * register accessor is referenced. Zero coverage is fully transparent. */
    struct accel_cursor transparent={0};
    int e=0;
    for (unsigned step=0;step<4 && !e;step++) {
        if (ktime_ticks()>=deadline || (cancel && cancel(ctx))) { e=ktime_ticks()>=deadline ? -ETIMEDOUT : -EINTR; break; }
        if (!step) e=ops->cursor_show(ops->ctx,false);
        else if (step==1) e=ops->cursor_set(ops->ctx,&transparent);
        else if (step==2) e=ops->cursor_move(ops->ctx,0,0);
        else e=ops->cursor_show(ops->ctx,true);
    }
    int hidden=ops->cursor_show(ops->ctx,false);
    return e ? e : hidden;
}
extern void savage3d_desktop_presented(uint32_t) __attribute__((weak));
extern void savage3d_qualification_report(struct display_3d_report *) __attribute__((weak));   /* fx-kmod K2 */
/* fx-kmod K2 (KM3, KM10.5, section 11): SAVAGE.CKM's exit gives back what this load reserved
 * once and kept across stops: the kernel MMIO windows of the 2D owner, the 3D owner and the DOS
 * full-screen window, and the permanent storage runs of the platform and the engine DDX. */
extern void savage2d_module_release(void), savage3d_module_release(void);
extern void savage_platform_module_release(void), savage_engine_ddx_module_release(void);
/* KM10.4 step 4.3, KM10.5 step 9: the 3D qualification worker has left and is reaped before
 * anything else (lane unbind's join; never under a guard, so no unload leaves a zombie task). */
extern int savage3d_probe_join(void);
void savage_module_exit(void)
{
    (void)savage3d_probe_join();
    savage2d_module_release();
    savage3d_module_release();
    savage_platform_module_release();
    savage_engine_ddx_module_release();
}
const struct display_driver s3savage_driver = {
    .dpms=savage_display_dpms, .power=savage_display_power,
    .desktop_presented=savage3d_desktop_presented,
    .qualification_report=savage3d_qualification_report,   /* fx-kmod K2, KM10.7.1 */
    .render3d=&render_family,
    .claim_prefix="savage", .claim_alias="savage2d",   /* fx-regrelease leak report */
    .id="s3savage", .attempt_files={"accel.cfg",
        "accel-3d-s3savage-5333-%04x.cfg", "accel-3d-savagefam-5333-%04x.cfg"},
    /* fx-q3lease3: the 3D owner's marker guards 3D only (fx-3dgate). Without
     * this bit a BEGIN left by a storage timeout vetoed every later 2D
     * activation, so no mode set after the boot probe had 2D or Mesa. */
    .attempt_3d_mask=6u, /* bits 1 and 2: probe and family session */
    .name="S3 Savage", .matches=matches,
    .match_count=sizeof(matches)/sizeof(matches[0]), .framebuffer_bar=1,
    .probe=savage2d_supported, .eligible=savage2d_eligible,
    .start=savage2d_init, .fallback=savage2d_fallback_ops,
    .attempt_begin=savage2d_attempt_begin, .attempt_end=savage2d_attempt_end,
    /* fx-q3cpu round 8: the shadow=1 status area's own attempt (owner.c). */
    .attempt_retire=savage2d_attempt_retire, .attempt_settle=savage2d_attempt_settle,
    .attempt_failed=savage2d_attempt_failed, .record=savage2d_record,
    .quarantine=savage2d_quarantine, .summary=savage2d_summary,
    .snapshot=savage2d_snapshot, .modes=&modes, .mode_adapter=mode_adapter,
    .check_begin=savage2d_check_begin, .selftest=selftest, .cursor_test=cursor_test,
    .framebuffer_bar_for=savage2d_framebuffer_bar,
    .recoverable=savage2d_recoverable, .recover=savage2d_recover,
    .evidence=savage2d_evidence,
    .reset_access="savage-vga", .display_reset=savage2d_display_reset
};

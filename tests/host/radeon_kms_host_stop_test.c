/* fx-gpuedges E5: radeon2d's KMS host (src/kernel/drivers/video/radeon2d/kms_host.c) reports a failed VRAM
 * give-back as the 2D stop's failure. The unit is included as it is; the KMS backend (kms_owner.c) and the
 * VRAM hold (kms_vram.c radeon_kms_vram_give) are models here, and every other kernel service it names is
 * left unresolved (the harness links with --unresolved-symbols=ignore-all; none of them runs).
 *
 * Before: radeon_kms_host_stop returned 0 whatever vram_release met, so radeon2d's stop went on to its own
 * releases and fbdev recorded a clean stop while the module's VRAM claim was kept (io still mapped) or
 * quarantined. Now the failure is returned once (-EIO), where the give-back failed: inside the backend's
 * stop (its last close) or in the host's own give-back of a hold whose module never loaded; the claim is
 * contained where it is (a mapped claim stays held: the next start refuses with vram_still_held).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../src/kernel/drivers/video/radeon2d/kms_host.c"

static int give_error, backend_stop_error, gives, backend_stops;
static bool backend_releases;   /* the backend's stop gives the VRAM back itself (its last close) */
int radeon_kms_vram_give(struct radeon_kms_vram_hold *h, const struct radeon_kms_vram_ops *ops)
{
    (void)ops;
    gives++;
    if (!h->held) return 0;
    if (give_error == -EBUSY) { h->reason = "io_live"; return give_error; }   /* kept, still mapped */
    h->held = false; h->handle = -1;
    return give_error;                                                         /* quarantined by release() */
}
static int model_stop(void)
{
    backend_stops++;
    if (backend_stop_error) return backend_stop_error;
    if (backend_releases && k.hold.held) vram_release(NULL);
    return 0;
}
const struct radeon_kms_backend_operations radeon_kms_backend_operations = {.stop = model_stop};
void klog(const char *fmt, ...) { (void)fmt; }

static void hold(void) { k.hold.held = true; k.hold.handle = 3; k.hold.generation = 7; }
int main(void)
{
    /* a clean stop: nothing held, nothing reported */
    assert(!radeon_kms_host_stop() && backend_stops == 1 && !gives);
    /* the host's own give-back of a hold whose module never loaded fails with the claim still mapped:
     * the stop fails once, the hold stays (the next start refuses with vram_still_held) */
    hold(); give_error = -EBUSY;
    assert(radeon_kms_host_stop() == -EIO && k.hold.held && gives == 1);
    assert(!strcmp(k.reason, "release_failed") && !k.release_error);
    /* the mapping went away: the next stop gives it back and succeeds */
    give_error = 0;
    assert(!radeon_kms_host_stop() && !k.hold.held && gives == 2 && !strcmp(k.reason, "released"));
    /* the backend's own stop gives the VRAM back (its last close) and the registry refuses the release:
     * the claim is quarantined by release(), the stop reports it once */
    hold(); backend_releases = true; give_error = -EIO;
    assert(radeon_kms_host_stop() == -EIO && !k.hold.held && gives == 3);
    assert(!radeon_kms_host_stop() && gives == 3);   /* reported once, nothing left to give */
    /* a give-back failed earlier, at a session's close inside the backend: owed to the next stop */
    hold(); vram_release(NULL);
    assert(!k.hold.held && k.release_error && gives == 4);
    assert(radeon_kms_host_stop() == -EIO && !k.release_error);
    /* a backend stop that fails is reported as before (-EBUSY kept, anything else -EIO) */
    backend_stop_error = -EBUSY; assert(radeon_kms_host_stop() == -EBUSY);
    backend_stop_error = -ENOMEM; assert(radeon_kms_host_stop() == -EIO);
    backend_stop_error = 0; assert(!radeon_kms_host_stop());
    puts("fx-gpuedges E5 radeon2d: a failed VRAM give-back (kept while mapped, or quarantined) fails the 2D stop "
         "once with -EIO (before: 0); a clean give-back and an empty stop succeed PASS");
    return 0;
}

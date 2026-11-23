/* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): a 3D owner
 * whose device was lost by a 3D fault takes its own quarantined heap lease
 * back once the 2D owner has proven the engine idle, and ends it.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * The registry forbids releasing a quarantined claim ("ordinary
 * release/reclaim cannot bypass it", registry.h). Its one explicit way out
 * is the f3-43 takeover (docs/design/device-firmware-ownership.md, "A
 * stopped CPU PORT/MMIO access lease can explicitly offer takeover to a
 * named successor after a separate proof revokes its aliases and
 * establishes safety. Only an exact type/range claim consumes the offer,
 * with a fresh generation"), already used by the Savage 2D owner
 * (owner.c release_access) and the firmware video broker (biosvm.c). Here
 * the successor is the owner itself (its pinned name): the offer runs the
 * owner's idle proof (engine idle as the 2D owner proved it, CPU aliases
 * revoked), the exact range is claimed again with a fresh generation and,
 * with no access, mapping or work under that claim, released as a CLAIMED
 * rollback. Linux v6.1.100 drm_lastclose always reaches
 * drm_client_dev_restore and X.Org savage SavageLeaveVT always writes the
 * saved mode back: a dead 3D client never keeps the console's memory, and
 * here a lost device's heap lease never keeps the next mode's framebuffer
 * (the trial upd12o: "[registry] conflict: fbdev wants 3:e8000000-e8300000
 * held by savage-3d").
 *
 * A lease that is not quarantined yet (a loss that did not reach the
 * owner's lost_notify) is quarantined by the offer itself first; a lease
 * already released (or whose slot carries another generation) has ended.
 * 0: the lease ended (*handle -1). Otherwise the error, the lease kept
 * quarantined (refused offer: -EFAULT without the idle proof, -EINVAL when
 * a renewed quarantine cancelled it), or, when the release of the fresh
 * claim failed, that claim quarantined in its place (*handle and
 * *generation name it). Thread context, IF=1, as every registry proof; no
 * lock held across the proof. */
#ifndef CIUKI_RENDER3D_LEASE_H
#define CIUKI_RENDER3D_LEASE_H
#include <ciuki/kernel.h>
#include <ciuki/registry.h>

static inline int render3d_lease_retire(int *handle, gen_t *generation, const char *owner,
                                        registry_idle_proof_fn proof)
{
    if (*handle < 0) return 0;
    const struct resource *r = registry_get((unsigned)*handle);
    if (!r || r->generation != *generation || r->state == RS_RELEASED) { *handle = -1; return 0; }
    const enum res_type type = r->type;
    const uint32_t start = r->start, end = r->end;
    int e = registry_offer_takeover(*handle, *generation, owner, proof);
    if (e) return e;
    int fresh = registry_claim(type, start, end, owner, false);
    if (fresh < 0) return fresh;
    const struct resource *n = registry_get((unsigned)fresh);
    gen_t g = n ? n->generation : 0;
    e = n ? registry_release(fresh, g) : -EINVAL;
    if (e) {
        (void)registry_quarantine(fresh, g);
        *handle = fresh; *generation = g;
        return e;
    }
    *handle = -1;
    return 0;
}
#endif

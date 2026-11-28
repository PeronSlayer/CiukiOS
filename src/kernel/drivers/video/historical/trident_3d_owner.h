/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 18: the Trident 3D owner's partition, kernel binding and providers (lead decision 4; the
 * runtime integration). Same contract as s3v_3d_owner.h with the differences of the family: gpuhist_trident_dma_submit
 * takes a KERNEL-owned binding per submission (trident_verify.h), so the owner's job is to build that binding
 * from the partition and the authenticated owner/generation (gpuhist_trident_3d_binding) rather than to pin
 * through the DMA core; the core's pin/unpin/verify/revoke providers (mandatory in the owner configuration)
 * are a token ledger, a refusal (the pair stream is verified by the submission itself, never through the
 * platform callback) and the alias proof. Only the i1 engine (device 8500) is offered 3D: the XP series has no
 * public specification (fx-tridentxp lane); hardware 3D is full screen and 16 or 32 bits per pixel. */
#ifndef CIUKI_GPUHIST_TRIDENT_3D_OWNER_H
#define CIUKI_GPUHIST_TRIDENT_3D_OWNER_H
#include <stdbool.h>
#include <stddef.h>
#include "../drm/dri1_dma.h"
#include "../trident/dri.h"
#include "dri_alias.h"
#include "dri_clip.h"
#include "trident_layout.h"
#include "trident_verify.h"

#define GPUHIST_TRIDENT_3D_PINS 2u
struct gpuhist_trident_3d_pin { bool used; unsigned serial, owner, generation; };
struct gpuhist_trident_3d {
    struct gpuhist_dri_physical physical;
    struct gpuhist_trident_layout layout;
    unsigned generation;
    struct gpuhist_dri_alias aliases;
    struct gpuhist_clip_set clip;   /* round 19: the window's boxes (inactive: the leased full screen) */
    struct gpuhist_trident_3d_pin pins[GPUHIST_TRIDENT_3D_PINS];
    unsigned serial, pinned, unpinned, revoked, bindings;
    bool planned;
};
/* -22 (a record in use, or impossible facts), -95 (not the i1 engine), -28 (the buffers do not fit below the
 * last page or overlap the front buffer); *s unchanged on error. */
int gpuhist_trident_3d_plan(struct gpuhist_trident_3d *, const struct gpuhist_dri_physical *);
/* The binding of one submission: colour surface the back buffer (back) or the front buffer, depth surface the
 * planned depth buffer, the whole surface as clip. Refuses another generation, owner 0 or an unplanned
 * session (-13 when the generation is stale). */
int gpuhist_trident_3d_binding(struct gpuhist_trident_3d *, unsigned owner, unsigned generation, bool back,
                               struct gpuhist_trident_binding *out);
/* Round 19 (decision 1): the desktop's visible boxes of the client's window; every binding built afterwards
 * carries them (trident_verify.h: the i1 clip registers of a screen-plane operation must lie inside one box).
 * Called under the display reservation before each windowed command request with the drawable lock held until
 * it returned (core/display_drawable.c). -22: a box outside the screen (the previous ones stay), -16 while a
 * pin is outstanding. count 0: nothing is visible and no screen write is admitted. */
int gpuhist_trident_3d_set_window(struct gpuhist_trident_3d *, const int32_t (*boxes)[4], unsigned count);
void gpuhist_trident_3d_set_fullscreen(struct gpuhist_trident_3d *);
void gpuhist_trident_3d_providers(struct gpuhist_trident_3d *, struct dri1_dma_platform *hardware);
int gpuhist_trident_3d_alias_add(struct gpuhist_trident_3d *, unsigned owner);
int gpuhist_trident_3d_alias_remove(struct gpuhist_trident_3d *, unsigned owner);
int gpuhist_trident_3d_release(struct gpuhist_trident_3d *);
/* The owner's pool budget: the core's SAREA map, buffers + 1 DMA allocations and one staging copy per buffer
 * (the Trident submission executes straight from the DMA buffer: no in-flight copy, no family record). Exact:
 * gpuhist_dma_pool_charge summed; the host test measures the real core against it. 0 when invalid. */
size_t gpuhist_trident_3d_budget(unsigned buffers, unsigned bytes);
#endif

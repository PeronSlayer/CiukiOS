/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 18: the ViRGE 3D owner's resources, pins and providers (decision 4 and the round's
 * runtime integration). One record per 3D session, under the display reservation, no allocation:
 *
 *  - the VRAM partition: front buffer (the display), back buffer, 16-bit depth buffer and texture heap,
 *    planned by s3v_layout.c from the live mode (never from a client record);
 *  - the providers the DRI1 owner requires and has no default for (dri_owner.h): pin_resources and
 *    unpin_resources (one pinned binding per submission, built from the partition and the authenticated
 *    owner/generation), verify (the DB019-B grammar of s3v_verify.c on exactly that binding) and revoke
 *    (every client alias of an owner proven gone, also after the display generation was lost);
 *  - the measured pool budget of the owner's storage (gpuhist_s3v_3d_budget).
 * Policy: 16 bits per pixel, one client at a time (the DRM lock). Round 18: full screen only. Round 19
 * (decision 1): a windowed client draws into its back buffer and onto the screen plane inside the boxes the
 * desktop published for its window (dri_clip.h), as DRI1 took cliprects from the X server's SAREA: the
 * verifier enforces them (s3v_verify.h gpuhist_s3v_binding.clip). */
#ifndef CIUKI_GPUHIST_S3V_3D_OWNER_H
#define CIUKI_GPUHIST_S3V_3D_OWNER_H
#include <stdbool.h>
#include <stddef.h>
#include "../drm/dri1_dma.h"
#include "dri_alias.h"
#include "dri_clip.h"
#include "s3v_layout.h"
#include "s3v_verify.h"

#define GPUHIST_S3V_3D_PINS 2u
/* Upper bound of the original module's one private record (allocated by s3v_dma_init through s3v_alloc): the
 * host test measures 152 bytes on x86-64 and asserts it stays below this. */
#define GPUHIST_S3V_3D_FAMILY_BYTES 256u
struct gpuhist_s3v_3d_pin {
    bool used;
    unsigned serial, owner, generation;
    struct gpuhist_s3v_binding binding;
};
struct gpuhist_s3v_3d {
    struct gpuhist_dri_physical physical; /* the borrowed snapshot the layout was planned from */
    struct gpuhist_s3v_layout layout;
    unsigned buffer_bytes;      /* one back or depth buffer (a page multiple) */
    unsigned generation;        /* the display registers generation planned for: pins refuse any other */
    struct gpuhist_dri_alias aliases;     /* the frontend's alias ledger and teardown (dri_alias.h) */
    struct gpuhist_clip_set clip;         /* round 19: the window's boxes (inactive: the leased full screen) */
    struct gpuhist_s3v_3d_pin pins[GPUHIST_S3V_3D_PINS];
    struct gpuhist_s3v_3d_pin *current; /* the pin verify() reads: the transaction in progress */
    unsigned serial;
    unsigned pinned, unpinned, verified, rejected, revoked;
    bool planned;
    int32_t origin_x, origin_y;           /* round 20: the window's screen position (the swap's source origin) */
    bool swap;                            /* round 20: the next transaction is the kernel's swap stream (swap_mode) */
};
/* Plans the partition from the snapshot. Starts from a zeroed record or one whose previous session was
 * released. -22 for a record in use or impossible facts, -19 for another chip than 5631, -28 when the
 * three buffers and the minimum heap do not fit (see gpuhist_s3v_layout_plan); *s is unchanged on error. */
int gpuhist_s3v_3d_plan(struct gpuhist_s3v_3d *, const struct gpuhist_dri_physical *, unsigned texture_bytes);
/* Fills hardware.ctx, verify, revoke, pin_resources and unpin_resources (every other member is the
 * caller's: live, idle, I/O). The record must outlive the owner (retained until close succeeded). */
void gpuhist_s3v_3d_providers(struct gpuhist_s3v_3d *, struct dri1_dma_platform *hardware);
/* Round 19 (decision 1): the desktop's visible boxes of the client's window, kept as the clip authority the
 * next pins carry into the verifier (dri_clip.h). Called under the display reservation before every windowed
 * command request, with the drawable lock held until the request returned (core/display_drawable.c), so the
 * boxes a stream is verified and executed against are the ones the desktop published. -22: a box outside the
 * screen (the previous boxes stay), -16 while a pin is outstanding (the verifier reads them). count 0: nothing
 * of the window is visible, every screen write is refused; the back buffer is still drawable. */
int gpuhist_s3v_3d_set_window(struct gpuhist_s3v_3d *, const int32_t (*boxes)[4], unsigned count);
/* Round 20 (decision 6): while on, the only stream a pin admits is the kernel-composed swap (s3v_verify.h
 * gpuhist_s3v_swap_compose): the back plane copied onto the screen inside the window's boxes (or the whole
 * screen). Called by the frontend under the display reservation around its one submission; -16 while a pin is
 * outstanding. A client can never set it: it has no path to this record. */
int gpuhist_s3v_3d_swap_mode(struct gpuhist_s3v_3d *, bool on);
/* The window's screen position: its back plane's 0,0 pixel lands there (the desktop's placement of the drawable,
 * render3d_window x,y). Set with the boxes, under the same rules as gpuhist_s3v_3d_set_window. */
int gpuhist_s3v_3d_set_origin(struct gpuhist_s3v_3d *, int32_t x, int32_t y);
/* The swap stream itself: one canonical BitBLT packet per visible box (the window's boxes when a clip is active, else
 * the whole screen), built from the session's own plan and clip, never from a client. Returns the words written
 * (a multiple of GPUHIST_S3V_SWAP_WORDS; 0 for a window with no visible box, which the caller skips), -ENOSPC when `capacity` is too small, -22 for facts the grammar refuses. */
int gpuhist_s3v_3d_swap_stream(const struct gpuhist_s3v_3d *, unsigned owner, uint32_t *words, unsigned capacity);
/* Back to the leased full screen (no window). */
void gpuhist_s3v_3d_set_fullscreen(struct gpuhist_s3v_3d *);
/* The frontend's alias ledger. add: -16 when the table is full. remove: -22 for an unknown alias. */
int gpuhist_s3v_3d_alias_add(struct gpuhist_s3v_3d *, unsigned owner);
int gpuhist_s3v_3d_alias_remove(struct gpuhist_s3v_3d *, unsigned owner);
/* End of the session after the owner closed: -16 while a pin or an alias is outstanding. */
int gpuhist_s3v_3d_release(struct gpuhist_s3v_3d *);
/* Bytes the owner's pool must be able to charge for a DMA configuration: the DRI1 core's SAREA map, the
 * buffers + 1 DMA allocations (the last is the kernel address table), one staging copy per buffer, the
 * family module's private record and the one copied submission (a buffer plus the SAREA snapshot) that can
 * be in flight. Exact: gpuhist_dma_pool_charge summed over those allocations; the host test measures the
 * real core and the original s3v module against it. 0 on an invalid configuration. */
size_t gpuhist_s3v_3d_budget(unsigned buffers, unsigned bytes, unsigned sarea_bytes, size_t family_bytes);
#endif

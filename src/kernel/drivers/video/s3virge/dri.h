/* SPDX-License-Identifier: MIT
 * Family-private entry to the embedded physical DRI transaction. No SDK ABI. */
#ifndef CIUKI_S3VIRGE_DRI_H
#define CIUKI_S3VIRGE_DRI_H
#include <stdbool.h>
#include "../historical/dri_physical.h"
struct gpuhist_s3v_layout { unsigned back, depth, texture, texture_bytes; };
/* CKM-owned native storage. Allocation-free; only the physical owner may
 * release it, AFTER successful transaction close (including rollback). */
int gpuhist_s3v_native_prepare(const struct gpuhist_dri_physical *, const struct gpuhist_s3v_layout *, void **);
int gpuhist_s3v_native_release(void *);
/* Native records are already configured for the current modern screen.
 * Preflight does not enter providers or change the borrowed screen. */
bool gpuhist_s3v_native_matches(void *, struct xddx *, unsigned device,
                                   unsigned bus, unsigned slot, unsigned function);
int gpuhist_s3v_native_attach(void *, struct dri1_server *, struct gpuhist_dri_transport *);
int gpuhist_s3v_native_detach(void *);
/* Existing display reservation held. Use this live predicate in
 * config.hardware.live; storage must be NULL (shared kernel provider),
 * budget measured by the caller. Open binds clock/delay/ordered exact-chip
 * MMIO/VGA/logging, full idle, upstream 2D restoration and PCI mastering.
 * hardware.ctx remains the full verify/revoke provider's context;
 * both providers remain mandatory, with no defaults. Only 5631 admits.
 * Failed open can retain the SAME embedded owner. Always call close before
 * releasing native/provider/resources, including after an open error.
 * current() is borrowed within this reservation, never a process handle. */
int s3virge_dri_live(void *, unsigned generation);
int s3virge_dri_describe(struct gpuhist_dri_physical *);
int s3virge_dri_open(const struct gpuhist_dri_owner_config *);
/* Same mandatory owner/services, using this CKM's immovable native record.
 * layout describes actually pinned resources; this entry allocates none.
 * Always use s3virge_dri_close, also after failed open. */
int s3virge_dri_open_native(const struct gpuhist_dri_owner_config *, const struct gpuhist_s3v_layout *);
int s3virge_dri_close(void);
struct gpuhist_dri_owner *s3virge_dri_current(void);
/* sizeof(XF86DRISAREARec) of the pinned DRI headers: the offset of the module-private SAREA. */
unsigned gpuhist_s3v_sarea_offset(void);
/* fx-gpuhist round 18: the production caller. Under the display reservation: describes the live mode, plans
 * the VRAM partition (s3v_layout.c; 16 bpp, at most 1024 wide, 2 or 4 MiB), builds the owner configuration
 * (measured pool budget, the verify/revoke/pin/unpin providers over that partition, the DMA and server
 * records from the plan) and opens the retained owner through s3virge_dri_open_native. The session record
 * stays until s3virge_3d_session_close succeeded, also after a failed open (the owner may be retained). */
struct gpuhist_s3v_3d;
int s3virge_3d_session_open(unsigned texture_bytes);
int s3virge_3d_session_close(void);
const struct gpuhist_s3v_3d *s3virge_3d_session(void);

/* ---- fx-gpuhist round 20: the platform entries of the DRM frontend (s3v_3d_drm.c) -----------------------------
 * dri_session.c (session facts) and driver.c (presenter section, VRAM view, 2D hand-back, fault) implement them;
 * the host test models them. Every one runs under the display reservation or the presenter section named. */
struct s3v_3d_mode {
    unsigned generation;                 /* the display generation the plan was made for */
    unsigned width, height, pitch;       /* the live mode (16 bits per pixel, 1555) */
    struct gpuhist_s3v_layout layout;    /* planned offsets (never from a client) */
    unsigned vram_bytes;                 /* the framebuffer extent of the exact-chip snapshot */
};
/* Plans the partition for the live mode without opening anything: -EOPNOTSUPP unless a 5631 in a mode the verifier
 * addresses, -ENOSPC when the buffers do not fit. No side effect. */
int s3virge_3d_query(struct s3v_3d_mode *out);
bool s3virge_3d_available(unsigned generation);
/* The presenter section of a request in the caller's thread (fbdev_render3d_enter/leave). */
int s3virge_3d_enter(unsigned generation);
void s3virge_3d_leave(void);
/* The kernel's own CPU view of the off-screen VRAM of the session (back, depth and texture planes): the client has
 * no mapping at all. begin after s3virge_3d_session_open, end inside s3virge_dri_close. FRONT is the display's own
 * mapping. region: CIUKI_DRM_TEXTURE..CIUKI_DRM_DEPTH; offsets relative to the region; bounded copies. */
int s3virge_3d_view_begin(void);
int s3virge_3d_transfer(unsigned region, unsigned offset, void *buffer, unsigned bytes, bool write);
/* Windowed sessions (round 20): the desktop keeps drawing around the window, so its 2D operations no longer end the
 * session; every windowed request ends by idling the engine and restoring the upstream 2D state (s3v_port_restore2d,
 * as the owner's close does) and gives the 2D accelerator back. */
void s3virge_3d_set_windowed(bool);
int s3virge_3d_handback2d(void);
/* A request left the engine in an unknown state: quarantine it for this boot (video_fault). */
void s3virge_3d_fault(int error);
/* The session's owner record (non-const) for the window clip and the swap mode, or NULL. */
int s3virge_3d_window(const int32_t (*boxes)[4], unsigned count);
int s3virge_3d_fullscreen(void);
int s3virge_3d_origin(int32_t x, int32_t y);
int s3virge_3d_swap_mode(bool on);
#endif

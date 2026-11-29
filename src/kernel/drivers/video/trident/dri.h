/* SPDX-License-Identifier: MIT
 * Family-private entry to the embedded physical DRI transaction. No SDK ABI. */
#ifndef CIUKI_TRIDENT_DRI_H
#define CIUKI_TRIDENT_DRI_H
#include <stdbool.h>
#include "../historical/dri_physical.h"
/* CKM-owned native storage. Allocation-free; only the physical owner may
 * release it, AFTER successful transaction close (including rollback). */
int gpuhist_trident_native_prepare(const struct gpuhist_dri_physical *, void **);
int gpuhist_trident_native_release(void *);
/* Native records are already configured for the current modern screen.
 * Preflight does not enter providers or change the borrowed screen. */
bool gpuhist_trident_native_matches(void *, struct xddx *, unsigned device,
                                   unsigned bus, unsigned slot, unsigned function);
int gpuhist_trident_native_attach(void *, struct dri1_server *, struct gpuhist_dri_transport *);
int gpuhist_trident_native_detach(void *);
/* Existing display reservation held. Use this live predicate in
 * config.hardware.live; storage must be NULL (shared kernel provider),
 * budget measured by the caller. Open binds clock/delay/ordered exact-chip
 * MMIO/logging, the engine's full idle (Blade status or the XP vendor DMA
 * idle), the XP bus-master service and upstream 2D restoration itself.
 * hardware.ctx remains the full verify/revoke provider's context. Those
 * providers remain mandatory, with no defaults. Blade-engine and XP-engine
 * IDs admit (fx-tridentxp round 3).
 * Failed open can retain the SAME embedded owner. Always call close before
 * releasing native/provider/resources, including after an open error.
 * current() is borrowed within this reservation, never a process handle. */
int trident_dri_live(void *, unsigned generation);
int trident_dri_describe(struct gpuhist_dri_physical *);
/* fx-tridentxp round 8: the green bits of the live mode the description above names (fb_device green_size). */
unsigned trident_dri_green_bits(void);
int trident_dri_open(const struct gpuhist_dri_owner_config *);
/* Same mandatory owner/services, using this CKM's immovable native record.
 * Always use trident_dri_close, also after failed open. */
int trident_dri_open_native(const struct gpuhist_dri_owner_config *);
int trident_dri_close(void);
struct gpuhist_dri_owner *trident_dri_current(void);
/* sizeof(XF86DRISAREARec) and sizeof(TRIDENTSAREAPriv) of the pinned DRI headers. */
unsigned gpuhist_trident_sarea_offset(void);
unsigned gpuhist_trident_sarea_bytes(void);
/* fx-gpuhist round 18: the production caller (see s3virge/dri.h s3virge_3d_session_open): describes the live
 * mode, plans the partition (trident_layout.c; i1 only, 16 or 32 bpp), builds the owner configuration
 * (measured pool budget, the providers over that partition, DMA and server records) and opens the retained
 * owner through trident_dri_open_native. The record stays until trident_3d_session_close succeeded. */
struct gpuhist_trident_3d;
int trident_3d_session_open(void);
int trident_3d_session_close(void);
const struct gpuhist_trident_3d *trident_3d_session(void);

/* ---- fx-tridentxp round 3: the platform entries of the DRM frontend (trident_3d_drm.c) -----------------------
 * One Trident owner for every 3D chip (Blade engine: register pairs; XP engine: command-DMA words). dri_session.c
 * (session facts, window clip) and driver.c (presenter section, VRAM view, swap, 2D hand-back, fault) implement
 * them; every one runs under the display reservation or the presenter section. */
#include "../historical/trident_layout.h"
struct trident_3d_mode {
    unsigned generation;                  /* the display generation the plan was made for */
    unsigned device, revision;            /* PCI device and revision of the adapter */
    unsigned width, height, pitch, cpp;   /* the live mode, 16 or 32 bits per pixel */
    struct gpuhist_trident_layout layout; /* planned offsets (never from a client) */
    unsigned vram_bytes;                  /* the framebuffer extent of the exact-chip snapshot */
    bool xp;                              /* XP engine (command DMA) rather than the Blade engine */
    unsigned green;                       /* fx-tridentxp round 8: the desktop's green bits (6 at R5G6B5, 5 at
                                           * X1R5G5B5, 8 at 32 bpp); the 3D buffers are R5G6B5 at 16 bpp */
};
/* Plans the partition for the live mode without opening anything: -EOPNOTSUPP unless a Trident 3D engine in a
 * mode its grammar addresses, -ENOSPC when the buffers do not fit. No side effect. */
int trident_3d_query(struct trident_3d_mode *out);
bool trident_3d_available(unsigned generation);
int trident_3d_enter(unsigned generation);
void trident_3d_leave(void);
/* The kernel's own CPU view of the session's off-screen VRAM (texture heap, back and depth planes); begin after
 * trident_3d_session_open, ended by trident_dri_close. region CIUKI_DRM_TEXTURE..CIUKI_DRM_DEPTH. */
int trident_3d_view_begin(void);
int trident_3d_transfer(unsigned region, unsigned offset, void *buffer, unsigned bytes, bool write);
/* The back plane into the screen (boxes NULL: the whole plane) or into each visible box of a window whose screen
 * position is (ox, oy); the engine must be idle. */
int trident_3d_swap(const int32_t (*boxes)[4], unsigned count, int32_t ox, int32_t oy);
void trident_3d_set_windowed(bool);
int trident_3d_handback2d(void);
void trident_3d_fault(int error);
int trident_3d_window(const int32_t (*boxes)[4], unsigned count);
int trident_3d_fullscreen(void);
/* The kernel binding of one submission of the DRI file `owner` (trident_3d_owner.c): front + back + depth (+ the
 * Blade texture heap), the window's boxes. */
struct gpuhist_trident_binding;
int trident_3d_binding(unsigned owner, struct gpuhist_trident_binding *out);
/* XP engine: enable PCI bus mastering through the retained server (dri1_server_bus_master); 0 on the Blade. */
int trident_3d_bus_master(void);
/* The durable 3D attempt marker (SETTINGS\accel-3d-trident-1023-<device>.cfg), outside the presenter section only: begin before the
 * first open of a session (-EIO/-EOPNOTSUPP: a marker of an earlier boot blocks 3D for this boot), end after the
 * session closed (-EBUSY while it lives; an owed marker is cleared by attempt_retire). */
int trident_3d_attempt_begin(void);
int trident_3d_attempt_end(void);
/* The DRI1 buffers the session grants (count, bytes): the XP stream plus its padding fits one buffer. */
#define TRIDENT_3D_BUFFERS 2u
#define TRIDENT_3D_BUFFER_BYTES 65536u
#endif

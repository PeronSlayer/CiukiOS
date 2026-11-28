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
#endif

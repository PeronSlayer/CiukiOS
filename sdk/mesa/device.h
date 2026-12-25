/* SPDX-License-Identifier: MIT
 * Shared copied-device adapter for native GL and WGL personalities. */
#ifndef CIUKI_MESA_DEVICE_H
#define CIUKI_MESA_DEVICE_H
#include "ciuki_mesa.h"
#ifdef CIUKI_MESA_PE
#define _WIN32 1
#endif
#include "../../src/kernel/include/ciuki/abi.h"
#ifdef CIUKI_MESA_PE
#undef _WIN32
#endif
struct cm_device;
typedef int (*cm_exchange)(void *,struct ciuki_w32_render3d_args *,void *);
struct cm_device *cm_device_open(cm_exchange,void *,const struct ciuki_w32_render3d_args *);
struct cm_device *cm_device_probe(cm_exchange,void *,const struct ciuki_w32_render3d_args *);
/* fx-anim3d: as cm_device_open for a native process that cannot afford the
 * RAM images' commitment (the desktop): the card-heap image is reserved only
 * from the texture heap on (Mesa writes texels there and nowhere else), the
 * span aperture only at the first software span access (savagespan.c
 * SpanRenderStart -> cm_span_access, before swrast touches it). Native
 * builds map them with mmap; the PE personality keeps calloc. */
struct cm_device *cm_device_open_lazy(cm_exchange,void *,const struct ciuki_w32_render3d_args *);
/* fx-anim3d: CIUKI_DRM_PRESENT_BOXES of the desktop's client: the plane
 * (CIUKI_DRM_FRONT/BACK) into `count` screen boxes (x1,y1,x2,y2), pairwise
 * disjoint; *copied (optional) the boxes the kernel copied. */
int cm_device_present_boxes(struct cm_device *,unsigned plane,const int32_t (*boxes)[4],unsigned count,unsigned *copied);
/* fx-anim3d round 3: the same with CIUKI_DRM_PRESENT_ASYNC (queued non-NULL):
 * *queued is 1 while the copies stay queued behind the frame's draw (the
 * retained ring: one frame in flight), 0 once they completed. count 0 is
 * the finish: everything queued completes and the engine goes back to the
 * 2D owner before the desktop's CPU presents (abi.h). */
int cm_device_present_boxes_async(struct cm_device *,unsigned plane,const int32_t (*boxes)[4],unsigned count,unsigned *copied,
                                  int *queued);
const struct ciuki_drm_info *cm_device_info(const struct cm_device *);
void cm_device_close(struct cm_device *);
struct cm_context *cm_device_context(struct cm_device *,struct cm_context *,int,unsigned,unsigned);
int cm_device_present(struct cm_device *);
/* fx-gtaperf: the Savage heap's texture frame; 0 for a raw cm_display (exported with the device API). */
unsigned cm_device_texture_frame(const struct cm_display *);
int cm_device_present_plane(struct cm_device *,unsigned);
int cm_device_present_window(struct cm_device *,unsigned,unsigned[4]);
int cm_device_lease_gamma(const struct cm_device *); /* fx-d3dsav round 2: cm_driver.lease_gamma */
int cm_device_window_present(const struct cm_device *); /* fx-d3dsav round 4: cm_driver.window_present */
int cm_device_matches(const struct cm_device *,const struct ciuki_w32_render3d_args *);
/* q3vid: follow the program's current lease. 1: the device's own lease;
 * 2: reopened on this new lease of the same layout, or on its own lease
 * after the kernel retired its client (fx-chromefin part 14) (textures
 * written again, the family told: cm_driver.rebound); 0: lost, operations are discarded
 * until a later call succeeds (the lease is still activating or gone);
 * -1: another drawable layout, the program must create a new context. */
int cm_device_follow(struct cm_device *,const struct ciuki_w32_render3d_args *);
struct cm_device_status { int lost,error; unsigned rebinds; uint32_t token,generation; uint64_t replayed_bytes; };
void cm_device_state(const struct cm_device *,struct cm_device_status *);
int cm_device_can_follow(const struct cm_device *);
/* fx-i740 round 5: bytes of the AGP heap's RAM image backed so far (the whole
 * heap for a family without cm_driver.agp_sparse); host tests and records. */
uint64_t cm_device_agp_backed(const struct cm_device *);
#endif

/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 16): the Utah-GLX NV03 client on the CiukiOS DRM
 * transport (the render3d exchange every family client uses: sdk/mesa/device.h
 * cm_exchange). Kernel side: src/kernel/drivers/video/riva128/nv3_3d_drm.c. */
#ifndef CIUKI_RIVA_DRM_H
#define CIUKI_RIVA_DRM_H
#include "riva_client.h"

struct ciuki_w32_render3d_args;
typedef int (*ciuki_riva_exchange)(void *ctx, struct ciuki_w32_render3d_args *args, void *data);

/* QUERY (kind CIUKI_DRM_QUERY): the layout a session would get, nothing opened. 0 or -errno
 * (-EOPNOTSUPP: not the 15 bpp full-screen mode of an active Riva 128 owner). */
int ciuki_riva_drm_query(ciuki_riva_exchange, void *ctx, unsigned width, unsigned height,
                         struct ciuki_riva_layout *out);
/* OPEN with the display lease (token, generation) of the process, then the client library
 * (shadow, first heap read); `out` is ready for ciuki_riva_register. A refused library
 * setup closes the DRM client again. One session per process. */
int ciuki_riva_drm_open(ciuki_riva_exchange, void *ctx, unsigned token, unsigned generation,
                        unsigned width, unsigned height, struct ciuki_riva_config *out);
/* Streams, planes and heap are idle and handed back (kernel CLOSE), the shadow is freed. */
int ciuki_riva_drm_close(void);
#endif

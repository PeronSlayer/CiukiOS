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
/* fx-gpuhist round 18: the lease the session was opened on was revoked (a mode change, another
 * program's activation): the kernel refuses every lease-bound request of the old session with -EACCES.
 * The first such refusal marks the session lost; while it is lost every request but CLOSE is accepted
 * and discarded (the program keeps running, its frames are dropped), as the other families' client
 * does (sdk/mesa/device.c exchange). 1 when lost, 0 otherwise. */
int ciuki_riva_drm_lost(void);
/* Another lease (token, generation) of the same display layout: OPEN on it, check the answer is the
 * layout this session was built for, move the client library to the new transport and replay (the
 * client library's rebind). 0 on success (not lost any more); -EBUSY/-ETIMEDOUT and the like from the
 * kernel while the new lease is still activating or the old session is still alive (nothing changes,
 * ask again); -ENODEV when the new session answers another layout (it is closed again); the replay's
 * -errno otherwise (the new session is closed, the old one stays lost). *replayed: bytes uploaded. */
int ciuki_riva_drm_rebind(unsigned token, unsigned generation, unsigned long long *replayed);
#endif

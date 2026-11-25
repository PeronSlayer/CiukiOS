/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3: the DRM vblank tracepoints of Linux v6.1.100
 * drivers/gpu/drm/drm_trace.h (drm_vblank_event, drm_vblank_event_queued,
 * drm_vblank_event_delivered) are registration (doc section 3:
 * tracepoints are not compiled); each is a no-op that still type-checks
 * its arguments. drm_vblank.c includes "drm_trace.h"; the vendored tree
 * has no such file, so the include path finds this one. */
#ifndef CIUKI_LINUXDRM_DRM_TRACE_H
#define CIUKI_LINUXDRM_DRM_TRACE_H
#include <ciuki_linuxdrm.h>
struct drm_file;
static inline void trace_drm_vblank_event(int crtc, unsigned int seq, ktime_t time, bool high_prec)
{ (void)crtc; (void)seq; (void)time; (void)high_prec; }
static inline void trace_drm_vblank_event_queued(struct drm_file *file, int crtc, unsigned int seq)
{ (void)file; (void)crtc; (void)seq; }
static inline void trace_drm_vblank_event_delivered(struct drm_file *file, int crtc, unsigned int seq)
{ (void)file; (void)crtc; (void)seq; }
#endif

/* Private presentation timing. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DRM_FRAME_PERF_H
#define CIUKI_DRM_FRAME_PERF_H
#include <stdint.h>
struct drm_frame_perf {
    uint64_t start,last,frames,intervals,sum_us,max_us;
};
static inline void drm_frame_perf_present(struct drm_frame_perf *p,uint64_t now)
{
    p->frames++;
    if (p->last && now>=p->last) {
        uint64_t elapsed=now-p->last;
        p->intervals++; p->sum_us+=elapsed;
        if (elapsed>p->max_us) p->max_us=elapsed;
    }
    p->last=now;
}
static inline void drm_frame_perf_reset(struct drm_frame_perf *p,uint64_t now)
{
    /* Keep the previous presentation across empty windows. */
    *p=(struct drm_frame_perf){.start=now,.last=p->last};
}
#endif

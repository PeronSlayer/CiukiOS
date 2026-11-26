/* Windows relative cursor ballistics. Raw input and absolute coordinates never
 * enter this helper. Microsoft mouse_event remarks: strict tests of the
 * original per-axis distance, then speed scaling. SPDX-License-Identifier: MIT */
#ifndef CIUKI_MOUSE_MOTION_H
#define CIUKI_MOUSE_MOTION_H
#include <stdint.h>
#include <limits.h>
/* The existing CiukiOS sensitivity curve; 10 is neutral. */
static inline uint32_t ciuki_mouse_numerator(unsigned speed)
{
    static const uint8_t n[10]={2,3,4,6,8,10,12,14,17,20};
    return speed>=1 && speed<=20 ? n[(speed-1)/2] : 8;
}
static inline int32_t ciuki_mouse_motion(int32_t delta, uint32_t threshold1,
    uint32_t threshold2, uint32_t acceleration, uint32_t numerator, int32_t *remainder)
{
    int64_t d=delta, magnitude=d<0 ? -d : d;
    if (acceleration && magnitude>threshold1) d*=2;
    if (acceleration==2 && magnitude>threshold2) d*=2;
    int64_t scaled=d*numerator+*remainder;
    d=scaled/8;
    *remainder=(int32_t)(scaled%8);
    return d<INT32_MIN ? INT32_MIN : d>INT32_MAX ? INT32_MAX : (int32_t)d;
}
#endif

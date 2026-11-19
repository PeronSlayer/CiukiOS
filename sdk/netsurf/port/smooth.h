/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the easing of smooth scrolling (frontends/framebuffer/gui.c).
 * Every frame covers 3/8 of the distance left, and at least one pixel, so
 * a scroll of n pixels ends in about 2.5 * ln(n) + 2 frames and never
 * overshoots. */
#ifndef CIUKI_NETSURF_SMOOTH_H
#define CIUKI_NETSURF_SMOOTH_H
#define CIUKI_SMOOTH_FRAME_MS 16
static inline int ciuki_smooth_step(int rest)
{
	int step = rest * 3 / 8;
	if (step == 0)
		step = rest > 0 ? 1 : rest < 0 ? -1 : 0;
	return step;
}
#endif

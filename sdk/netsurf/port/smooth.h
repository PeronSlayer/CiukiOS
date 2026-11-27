/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the easing of smooth scrolling (frontends/framebuffer/gui.c).
 *
 * fx-nsresponsive round 2: the easing is by time, not by frame count, as
 * Win32 ScrollWindowEx's SW_SMOOTHSCROLL takes the scroll's duration (the
 * high word of its flags): a step reaches its target CIUKI_SMOOTH_MS after
 * it began, quadratic ease-out (fast first, slowing to rest), with a frame
 * at most every CIUKI_SMOOTH_FRAME_MS. The first frame is shown at once with
 * the position one frame interval in. At 30 frames a second a step takes
 * four frames: 47 %, 80 %, 97 % and 100 % of the distance; a late frame
 * jumps to where the easing is by then, so a busy machine shows fewer
 * frames, never a longer scroll. Each frame copies the whole view in the
 * browser and on the desktop (DESK_SCROLL), so the frame count is the cost:
 * the 16 ms frames before (3/8 of the distance left per frame) took 12-16
 * frames for one 100-300 px wheel step. */
#ifndef CIUKI_NETSURF_SMOOTH_H
#define CIUKI_NETSURF_SMOOTH_H
#define CIUKI_SMOOTH_FRAME_MS 33
#define CIUKI_SMOOTH_MS 120
/* The offset from the start (0..distance, same sign) at `elapsed` ms. A
 * nonzero distance always moves at least one pixel on the first frame and
 * the result never passes the target. */
static inline int ciuki_smooth_offset(int distance, unsigned elapsed)
{
	unsigned t = elapsed > CIUKI_SMOOTH_MS ? CIUKI_SMOOTH_MS : elapsed;
	t += CIUKI_SMOOTH_FRAME_MS;
	if (t >= CIUKI_SMOOTH_MS || distance == 0)
		return distance;
	long long left = (long long) (CIUKI_SMOOTH_MS - t);
	long long whole = (long long) CIUKI_SMOOTH_MS * CIUKI_SMOOTH_MS;
	long long offset = (long long) distance * (whole - left * left) / whole;
	if (offset == 0)
		offset = distance > 0 ? 1 : -1;
	return (int) offset;
}
#endif

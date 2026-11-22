/* SPDX-License-Identifier: MIT
 * fx-animfluid: the logon screen's motion model (docs/design/window-animations.md
 * section 11, "Logon motion"). Header-only so every LOGON_UI harness links it
 * without new sources. Pure functions of time and pixels: the host tests drive
 * them with a scripted clock.
 *
 * A screen change (Welcome -> password, password -> Please wait, the lock
 * screen, the session-end screens and back) is one cross-dissolve of the card
 * content with a short vertical drift: the outgoing content rises and fades,
 * the incoming content rises into place from below (Back: both descend). The
 * card, the bars and the background never move: they are the same pixels on
 * both screens, so only the content changes. The first frame after the logon
 * takes the console (boot, lock, log off) shows the bare card at once and the
 * content dissolves in over the same curve, so the screen is never blank and
 * never waits for its content.
 */
#ifndef CIUKI_LOGON_MOTION_H
#define CIUKI_LOGON_MOTION_H
#include <stdint.h>

/* 13 frames at 60 Hz: long enough to read as motion, short enough that a
 * typed key is never held (input is processed during the dissolve). */
#define LUI_MOTION_US 216000u
#define LUI_MOTION_FRAME_US 16667u
/* fx-animfluid round 3: a frame presented late advances a dissolve by at
 * most two periods past the previous frame, so a dissolve slowed by the CPU
 * keeps at least LUI_MOTION_US / LUI_MOTION_CATCHUP_US + 1 frames (8)
 * instead of jumping to its end. */
#define LUI_MOTION_CATCHUP_US (2u * LUI_MOTION_FRAME_US)
/* Drift distance in design pixels (one quarter of the 30 px control row). */
#define LUI_MOTION_DRIFT 8
/* The indeterminate progress bar of the waiting screens: one sweep of the
 * segment across its track and back takes LUI_MARQUEE_MS. */
#define LUI_MARQUEE_MS 1600u
#define LUI_MARQUEE_W 240
#define LUI_MARQUEE_H 6
#define LUI_MARQUEE_SEG 72

enum { LUI_MOTION_NONE, LUI_MOTION_SCREEN, LUI_MOTION_SHOW };

/* Progress 0..256 of an animation elapsed_us into duration_us, cubic ease-out
 * (1-(1-t)^3): the change starts at once and lands softly. */
static inline unsigned lui_motion_ease(uint64_t elapsed_us, uint64_t duration_us)
{
    if (!duration_us || elapsed_us >= duration_us) return 256u;
    uint64_t r = 65536u - elapsed_us * 65536u / duration_us;   /* 1-t in 16.16 */
    uint64_t c = r * r >> 16;
    c = c * r >> 16;                                             /* (1-t)^3 */
    uint64_t e = (65536u - c) >> 8;
    return e > 256u ? 256u : (unsigned)e;
}
/* Vertical offsets (design pixels; positive = lower on the screen) of the
 * outgoing and incoming content at progress e (0..256). direction +1 is
 * forward (both rise), -1 back (both descend). */
static inline int lui_motion_out_offset(unsigned e, int direction)
{ return -direction * (int)((LUI_MOTION_DRIFT * e + 128u) >> 8); }
static inline int lui_motion_in_offset(unsigned e, int direction)
{ return direction * (int)((LUI_MOTION_DRIFT * (256u - e) + 128u) >> 8); }
/* dst[i] = a[i]*(256-alpha)/256 + b[i]*alpha/256 per channel, XRGB8888 (alpha
 * 0..256: 0 is a, 256 is b exactly). Two channels per multiply. */
static inline void lui_motion_blend(uint32_t *dst, const uint32_t *a, const uint32_t *b, int n, unsigned alpha)
{
    if (alpha >= 256u) { for (int i = 0; i < n; i++) dst[i] = b[i]; return; }
    if (!alpha) { for (int i = 0; i < n; i++) dst[i] = a[i]; return; }
    uint32_t na = 256u - alpha;
    for (int i = 0; i < n; i++) {
        uint32_t x = a[i], y = b[i];
        if (x == y) { dst[i] = x; continue; }
        uint32_t rb = ((x & 0xff00ffu) * na + (y & 0xff00ffu) * alpha) >> 8 & 0xff00ffu;
        uint32_t g = ((x & 0x00ff00u) * na + (y & 0x00ff00u) * alpha) >> 8 & 0x00ff00u;
        dst[i] = rb | g;
    }
}
/* Left edge (relative to the track) of the marquee segment at ms: the segment
 * glides from the left end to the right end and back with a smoothstep
 * velocity, so it slows at the ends instead of bouncing. */
static inline int lui_marquee_offset(uint64_t ms, int track, int segment)
{
    int span = track - segment;
    if (span <= 0) return 0;
    uint64_t half = LUI_MARQUEE_MS / 2u, p = ms % LUI_MARQUEE_MS;
    uint64_t t = (p < half ? p : LUI_MARQUEE_MS - p) * 1024u / half;   /* 0..1024 */
    uint64_t s = t * t * (3u * 1024u - 2u * t) >> 20;                   /* smoothstep, 0..1024 */
    return (int)((uint64_t)span * s / 1024u);
}
/* Frame timing of one animation, as the self-test reads it: frames presented,
 * the largest interval between two presented frames (the first counted from
 * the trigger) and the largest per-frame cost. */
struct lui_motion_stats {
    uint64_t start_us, last_us, end_us;
    uint32_t frames, frame_max_us, cost_max_us, damage_px_max;
};
static inline void lui_motion_begin(struct lui_motion_stats *s, uint64_t now_us)
{ *s = (struct lui_motion_stats){0}; s->start_us = s->last_us = now_us; }
static inline void lui_motion_frame(struct lui_motion_stats *s, uint64_t now_us, uint64_t cost_us, uint64_t damage_px)
{
    uint64_t gap = now_us > s->last_us ? now_us - s->last_us : 0;
    if (gap > s->frame_max_us) s->frame_max_us = gap > 0xffffffffu ? 0xffffffffu : (uint32_t)gap;
    if (cost_us > s->cost_max_us) s->cost_max_us = cost_us > 0xffffffffu ? 0xffffffffu : (uint32_t)cost_us;
    if (damage_px > s->damage_px_max) s->damage_px_max = damage_px > 0xffffffffu ? 0xffffffffu : (uint32_t)damage_px;
    s->frames++; s->last_us = s->end_us = now_us;
}
#endif

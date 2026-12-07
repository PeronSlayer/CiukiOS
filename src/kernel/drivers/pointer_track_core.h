/* fx-t31-ui: the pointer position the kernel keeps between desktop frames.
 *
 * Windows 98 moves the pointer when the mouse moves, not when a program
 * draws: the mouse driver's interrupt-time event procedure (mouse_event)
 * hands each motion to USER, which updates the cursor position and calls the
 * display driver's MoveCursor at once (Windows 3.1/95 DDK, display driver
 * MoveCursor: "called ... at interrupt time"; Win32 SDK mouse_event). ReactOS
 * does the same from its raw-input thread: co_MsqInsertMouseMessage
 * (win32ss/user/ntuser/msgqueue.c) updates gpsi->ptCursor and calls
 * GreMovePointer before any application reads the message. In CiukiOS the
 * desktop integrates the motion; on the T23 trial of img31c (3ad8ec67,
 * `[desktop] stall stage=render ... no_frame_ms=597/1101/1455`) the hardware
 * pointer stood still for the whole stall because only a desktop frame moved
 * it.
 *
 * The desktop publishes its position together with the input sequence it
 * includes, its Control Panel speed (numerator over 8, with its per-axis
 * remainders), its pointer clip rectangle and the hotspot of the loaded
 * shape. The kernel applies every relative motion it queues for the desktop
 * with the same integer arithmetic as the desktop (apps/desktop/shell.c
 * desk_shell_scale_motion, input.c axis and the DESK_V3_CLIP clamp), and
 * replays the logged motion the desktop had not read when it published, so
 * the two positions agree event for event. Pure functions, no locking; the
 * caller holds the producer exclusion. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_POINTER_TRACK_CORE_H
#define CIUKI_POINTER_TRACK_CORE_H
#include <stdbool.h>
#include <stdint.h>
#include <ciuki/mouse_motion.h>

/* fx-t31-ui review: 512 axis events, about 2 s of a 125 Hz mouse: the trial's
 * desktop stalls lasted 0.6-1.8 s (64 entries covered ~0.25 s). */
#define PTRACK_LOG 512u
struct ptrack_entry { uint32_t sequence; int32_t delta; uint8_t axis; };
struct ptrack {
    bool armed, clip;
    uint32_t generation, num, published, lost, serial;
    uint32_t threshold1, threshold2, acceleration;
    int32_t x, y, rx, ry, width, height, hot_x, hot_y;
    int32_t clip_x, clip_y, clip_w, clip_h;
    unsigned head, count;
    bool lost_valid;
    /* fx-gamecursor2: the desktop's space onto a scaled or centred lease
     * (abi.h CIUKI_POINTER_TRACK_MAP); width/height are then that space. */
    bool map;
    int32_t map_x, map_y, origin_x, origin_y, divisor, scale;
    struct ptrack_entry log[PTRACK_LOG];
};
struct ptrack_publish {
    bool armed, clip;
    uint32_t generation, sequence, num;
    uint32_t threshold1, threshold2, acceleration;
    int32_t x, y, rx, ry, hot_x, hot_y, width, height;
    int32_t clip_x, clip_y, clip_w, clip_h;
    bool map;   /* fx-gamecursor2 */
    int32_t map_x, map_y, origin_x, origin_y, divisor, scale;
    /* fx-hlmenu4: x/y are the full-screen lease route's own position (the
     * kernel's, proc/lease_input.c): taken as they are, no replay of the
     * desktop's unread motion (the route consumed it). */
    bool exact;
};

static inline int32_t ptrack_clamp(int64_t v, int32_t lo, int32_t hi)
{ return v < lo ? lo : v > hi ? hi : (int32_t)v; }
/* fx-usbhid: an absolute position (USB tablet), x | y << 16 on 0..65535,
 * scaled to the screen exactly as the desktop does (apps/desktop/input.c
 * CIUKI_INPUT_ABSOLUTE): no speed, the remainders stay. */
#ifndef PTRACK_ABSOLUTE
#define PTRACK_ABSOLUTE 2u
#endif
static inline int32_t ptrack_absolute_axis(uint32_t normalized, int32_t size)
{ return size > 1 ? (int32_t)((int64_t)(normalized & 0xffffu) * (size - 1) / 65535) : 0; }
/* One relative motion of one axis (0 x, 1 y), as the desktop applies it. */
static inline void ptrack_apply(struct ptrack *t, unsigned axis, int32_t delta)
{
    if (axis == PTRACK_ABSOLUTE) {
        t->x = ptrack_absolute_axis((uint32_t)delta, t->width);
        t->y = ptrack_absolute_axis((uint32_t)delta >> 16, t->height);
        if (t->clip) {
            t->x = ptrack_clamp(t->x, t->clip_x, t->clip_x + t->clip_w - 1);
            t->y = ptrack_clamp(t->y, t->clip_y, t->clip_y + t->clip_h - 1);
        }
        return;
    }
    int32_t d = ciuki_mouse_motion(delta,t->threshold1,t->threshold2,t->acceleration,
                                  t->num,axis ? &t->ry : &t->rx);
    if (axis) t->y = ptrack_clamp((int64_t)t->y + d, 0, t->height - 1);
    else t->x = ptrack_clamp((int64_t)t->x + d, 0, t->width - 1);
    t->x = ptrack_clamp(t->x, 0, t->width - 1);
    t->y = ptrack_clamp(t->y, 0, t->height - 1);
    if (t->clip) {
        t->x = ptrack_clamp(t->x, t->clip_x, t->clip_x + t->clip_w - 1);
        t->y = ptrack_clamp(t->y, t->clip_y, t->clip_y + t->clip_h - 1);
    }
}
static inline void ptrack_log(struct ptrack *t, unsigned axis, int32_t delta, uint32_t sequence)
{
    if (t->count == PTRACK_LOG) {
        t->lost = t->log[t->head].sequence; t->lost_valid = true;
        t->head = (t->head + 1) % PTRACK_LOG; t->count--;
    }
    t->log[(t->head + t->count) % PTRACK_LOG] = (struct ptrack_entry){ sequence, delta, (uint8_t)axis };
    t->count++;
}
/* A motion queued for the desktop. Returns true when the armed position
 * changed (the caller then moves the hardware pointer). */
static inline bool ptrack_motion(struct ptrack *t, unsigned axis, int32_t delta, uint32_t sequence)
{
    ptrack_log(t, axis, delta, sequence);
    if (!t->armed || (!delta && axis != PTRACK_ABSOLUTE)) return false;
    int32_t x = t->x, y = t->y;
    ptrack_apply(t, axis, delta);
    if (x == t->x && y == t->y) return false;
    t->serial++;
    return true;
}
static inline bool ptrack_after(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }
/* The desktop's position as of input `sequence`, advanced by the motion it
 * had not read yet. Without the complete log the desktop's own position
 * stands (the next publication catches up). */
/* fx-t31-ui review: when the log has lost motion the desktop had not read
 * (a stall longer than the log), the desktop's position is older than the
 * pointer the user sees. If the tracker was armed for this mode, its own
 * position already holds the old base plus every motion since: keep it and
 * take only the speed, clip, hotspot and screen (snapping back to the
 * desktop's stale position made the pointer jump back, then forward). */
static inline void ptrack_set(struct ptrack *t, const struct ptrack_publish *p)
{
    bool lost = !p->exact && t->lost_valid && ptrack_after(t->lost, p->sequence);
    bool keep = lost && t->armed && p->armed && t->generation == p->generation &&
                t->width == p->width && t->height == p->height;
    t->armed = p->armed; t->clip = p->clip && p->clip_w > 0 && p->clip_h > 0;
    t->generation = p->generation; t->num = p->num; t->published = p->sequence;
    t->threshold1=p->threshold1; t->threshold2=p->threshold2; t->acceleration=p->acceleration;
    t->hot_x = p->hot_x; t->hot_y = p->hot_y; t->width = p->width; t->height = p->height;
    t->clip_x = p->clip_x; t->clip_y = p->clip_y; t->clip_w = p->clip_w; t->clip_h = p->clip_h;
    t->map = p->map; t->map_x = p->map_x; t->map_y = p->map_y; t->origin_x = p->origin_x; t->origin_y = p->origin_y;
    t->divisor = p->divisor > 0 ? p->divisor : 1; t->scale = p->scale > 0 ? p->scale : 1;
    if (keep) {
        t->x = ptrack_clamp(t->x, 0, t->width - 1); t->y = ptrack_clamp(t->y, 0, t->height - 1);
        if (t->clip) {
            t->x = ptrack_clamp(t->x, t->clip_x, t->clip_x + t->clip_w - 1);
            t->y = ptrack_clamp(t->y, t->clip_y, t->clip_y + t->clip_h - 1);
        }
    } else {
        t->x = p->x; t->y = p->y; t->rx = p->rx; t->ry = p->ry;
        if (p->exact) {
            t->x = ptrack_clamp(t->x, 0, t->width - 1); t->y = ptrack_clamp(t->y, 0, t->height - 1);
            if (t->clip) {
                t->x = ptrack_clamp(t->x, t->clip_x, t->clip_x + t->clip_w - 1);
                t->y = ptrack_clamp(t->y, t->clip_y, t->clip_y + t->clip_h - 1);
            }
        } else if (t->armed && !lost)
            for (unsigned k = 0; k < t->count; k++) {
                const struct ptrack_entry *e = &t->log[(t->head + k) % PTRACK_LOG];
                if (ptrack_after(e->sequence, p->sequence) && (e->delta || e->axis == PTRACK_ABSOLUTE)) ptrack_apply(t, e->axis, e->delta);
            }
    }
    t->serial++;
}
/* fx-gamecursor2: the pointer's top-left on the screen: the position mapped
 * onto the leased mode as the desktop maps it (apps/desktop/compositor.c
 * lease_pointer_map: C integer division), minus the shape's hotspot. */
static inline void ptrack_top_left(const struct ptrack *t, int32_t *x, int32_t *y)
{
    int64_t px = t->x, py = t->y;
    if (t->map) {
        px = (int64_t)t->map_x + ((px - t->origin_x) / t->divisor) * t->scale;
        py = (int64_t)t->map_y + ((py - t->origin_y) / t->divisor) * t->scale;
    }
    *x = ptrack_clamp(px - t->hot_x, -65536, 65535);
    *y = ptrack_clamp(py - t->hot_y, -65536, 65535);
}
#endif

/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 19 (decision 1): the clip authority of windowed hardware 3D, as Windows 98 display drivers and
 * DRI1 have it. The desktop (the window manager owns the window rectangles) gives the display owner the visible
 * boxes of a window (core/display_drawable.c, struct render3d_window: screen pixels, already placed and clipped
 * to the screen); the family's 3D owner keeps them in one of these records and its command verifier enforces
 * them: a command stream that would write the SCREEN plane outside every box is refused whole, before any
 * hardware write. DRI1's X server published the same list in the SAREA (drm_clip_rect_t, x2/y2 exclusive); a
 * client never supplies it. Header-only (pure, bounded, no allocation, no pointer retained): the verifiers of
 * three families and their owners use it without any link dependency between modules. */
#ifndef CIUKI_GPUHIST_DRI_CLIP_H
#define CIUKI_GPUHIST_DRI_CLIP_H
#include <stdbool.h>
#include <stdint.h>

#define GPUHIST_CLIP_BOXES 32u /* R3D_WINDOW_BOXES */
struct gpuhist_clip_box {
    int32_t x1, y1, x2, y2; /* screen pixels, x2/y2 exclusive; non-empty */
};
struct gpuhist_clip_set {
    unsigned count;          /* 0 with `active` false: the whole surface (a leased full-screen client) */
    bool active;             /* a windowed client: only the boxes below may be written on the screen plane */
    struct gpuhist_clip_box box[GPUHIST_CLIP_BOXES];
};
/* Loads a window's boxes (`boxes` is count 4-tuples x1,y1,x2,y2). Every box must be non-empty and inside
 * [0,width) x [0,height); count 0 is a window with nothing visible (active, no box: nothing may be written);
 * count above GPUHIST_CLIP_BOXES is refused. -22 leaves *set unchanged. */
static inline int gpuhist_clip_load(struct gpuhist_clip_set *set, const int32_t (*boxes)[4], unsigned count,
                                    unsigned width, unsigned height)
{
    if (!set || !width || !height || count > GPUHIST_CLIP_BOXES || (count && !boxes)) return -22; /* EINVAL: no kernel header here, the verifiers also build in the client harness */
    for (unsigned i = 0; i < count; ++i)
        if (boxes[i][0] < 0 || boxes[i][1] < 0 || boxes[i][0] >= boxes[i][2] || boxes[i][1] >= boxes[i][3] ||
            (int64_t)boxes[i][2] > (int64_t)width || (int64_t)boxes[i][3] > (int64_t)height)
            return -22; /* EINVAL: no kernel header here, the verifiers also build in the client harness */
    struct gpuhist_clip_set next = {.count = count, .active = true};
    for (unsigned i = 0; i < count; ++i)
        next.box[i] = (struct gpuhist_clip_box){boxes[i][0], boxes[i][1], boxes[i][2], boxes[i][3]};
    *set = next;
    return 0;
}
/* The rectangle [x1,x2) x [y1,y2) (an empty or inverted one writes nothing: true) lies inside ONE box. A
 * rectangle that straddles two boxes is refused: DRI1 clients repeat a command per box (Mesa's per-cliprect
 * loops), so each rectangle they program is inside one. An inactive set admits everything (the caller checks
 * the surface). */
static inline bool gpuhist_clip_contains(const struct gpuhist_clip_set *set, int64_t x1, int64_t y1, int64_t x2,
                                         int64_t y2)
{
    if (!set) return false;
    if (!set->active || x1 >= x2 || y1 >= y2) return true;
    for (unsigned i = 0; i < set->count && i < GPUHIST_CLIP_BOXES; ++i)
        if (x1 >= set->box[i].x1 && y1 >= set->box[i].y1 && x2 <= set->box[i].x2 && y2 <= set->box[i].y2)
            return true;
    return false;
}
#endif

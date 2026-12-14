/* fx-resize: libdeskui's Windows 98 layout rules (du_span, du_share, the anchors as spans, the status bar's
 * size grip and its hiding while maximised). SPDX-License-Identifier: MIT */
#include "deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t *canvas(int w, int h) { uint32_t *p = calloc((size_t)w * (size_t)h, 4); assert(p); return p; }
static void eq(struct du_rect r, int x, int y, int w, int h, const char *what)
{
    if (r.x != x || r.y != y || r.w != w || r.h != h) {
        fprintf(stderr, "%s: {%d,%d,%d,%d} expected {%d,%d,%d,%d}\n", what, r.x, r.y, r.w, r.h, x, y, w, h);
        exit(1);
    }
}
int main(void)
{
    static struct du_ui u;
    uint32_t *p = canvas(400, 300), *q = NULL;
    du_init(&u, p, 400, 300);
    assert(u.design_width == 400 && u.design_height == 300);
    /* Two group boxes side by side inside a band from 12 to 388 (12 px margins), 8 px apart. */
    du_add(&u, DU_GROUP, 1, (struct du_rect){12, 10, 184, 80}, "Left");
    du_add(&u, DU_GROUP, 2, (struct du_rect){204, 10, 184, 80}, "Right");
    static const int pair[] = {1, 2};
    du_share(&u, DU_AXIS_X, pair, 2, 0, DU_SPAN_FULL);
    /* A label spanning the right group follows it; two labels share the left group's growth. */
    du_add(&u, DU_LABEL, 9, (struct du_rect){212, 30, 168, 14}, "Right label");
    du_follow(&u, 9, 2, DU_AXIS_X);
    du_add(&u, DU_LABEL, 10, (struct du_rect){20, 30, 80, 14}, "A");
    du_add(&u, DU_LABEL, 11, (struct du_rect){108, 30, 80, 14}, "B");
    static const int inner[] = {10, 11};
    du_share(&u, DU_AXIS_X, inner, 2, du_get(&u, 1)->span[0], du_get(&u, 1)->span[1]);
    /* A list filling, an OK button at the bottom right, a label stretching, a status bar along the bottom. */
    du_add(&u, DU_LISTVIEW, 3, (struct du_rect){12, 100, 376, 150}, "")->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_GROW_Y;
    du_add(&u, DU_BUTTON, 4, (struct du_rect){308, 256, 80, 22}, "OK")->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM;
    du_add(&u, DU_STATUS, 5, (struct du_rect){0, 280, 400, 20}, "Ready")->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_BOTTOM;
    /* The same rules as spans must give the same boxes as the anchors. */
    du_add(&u, DU_LISTVIEW, 6, (struct du_rect){12, 100, 376, 150}, "");
    du_span(du_get(&u, 6), 0, DU_SPAN_FULL, 0, DU_SPAN_FULL);
    du_add(&u, DU_BUTTON, 7, (struct du_rect){308, 256, 80, 22}, "OK");
    du_span(du_get(&u, 7), DU_SPAN_FULL, DU_SPAN_FULL, DU_SPAN_FULL, DU_SPAN_FULL);
    /* du_span with -1 keeps the axis' anchor rule. */
    du_add(&u, DU_EDIT, 8, (struct du_rect){12, 256, 100, 22}, "")->anchors = DU_ANCHOR_BOTTOM;
    du_span(du_get(&u, 8), 0, 500, -1, -1);
    assert(du_get(&u, 8)->span[2] == DU_SPAN_FULL && du_get(&u, 8)->span[3] == DU_SPAN_FULL);

    /* Grow by 400 x 100: each group takes half of the growth; the gap between them stays 8. */
    q = canvas(800, 400); du_resize(&u, q, 800, 400); free(p); p = q;
    eq(du_get(&u, 1)->box, 12, 10, 384, 80, "left group");
    eq(du_get(&u, 2)->box, 404, 10, 384, 80, "right group");
    eq(du_get(&u, 3)->box, 12, 100, 776, 250, "list");
    eq(du_get(&u, 4)->box, 708, 356, 80, 22, "OK");
    eq(du_get(&u, 5)->box, 0, 380, 800, 20, "status");
    eq(du_get(&u, 6)->box, du_get(&u, 3)->box.x, du_get(&u, 3)->box.y, du_get(&u, 3)->box.w, du_get(&u, 3)->box.h, "span list");
    eq(du_get(&u, 7)->box, 708, 356, 80, 22, "span OK");
    eq(du_get(&u, 8)->box, 12, 356, 300, 22, "half edit");
    eq(du_get(&u, 9)->box, 412, 30, 368, 14, "label in the right group");
    eq(du_get(&u, 10)->box, 20, 30, 180, 14, "first label in the left group");
    eq(du_get(&u, 11)->box, 208, 30, 180, 14, "second label in the left group");

    /* A drag of 1 px steps up and back never drifts (each step is the difference of offsets from du_init). */
    for (int w = 800; w >= 401; w--) { q = canvas(w, 400); du_resize(&u, q, w, 400); free(p); p = q; }
    for (int w = 401; w <= 999; w += 3) { q = canvas(w, 400); du_resize(&u, q, w, 400); free(p); p = q; }
    q = canvas(400, 300); du_resize(&u, q, 400, 300); free(p); p = q;
    eq(du_get(&u, 1)->box, 12, 10, 184, 80, "left group back");
    eq(du_get(&u, 2)->box, 204, 10, 184, 80, "right group back");
    eq(du_get(&u, 8)->box, 12, 256, 100, 22, "half edit back");
    /* An odd growth rounds each edge once: the halves differ by at most one pixel and still meet the margins. */
    q = canvas(401, 300); du_resize(&u, q, 401, 300); free(p); p = q;
    struct du_rect l = du_get(&u, 1)->box, r = du_get(&u, 2)->box;
    assert(l.x == 12 && r.x + r.w == 389 && r.x - (l.x + l.w) >= 8 && r.x - (l.x + l.w) <= 9);

    /* The size grip: a bottom status bar of a sizable window, hidden while maximised or when not sizable. */
    q = canvas(400, 300); du_resize(&u, q, 400, 300); free(p); p = q;
    struct du_widget *s = du_get(&u, 5);
    assert(!du_status_grip(&u, s).w);                 /* du_init: not sizable */
    u.sizable = 1;
    struct du_rect g = du_status_grip(&u, s);
    eq(g, 387, 287, 13, 13, "grip");
    u.zoomed = 1; assert(!du_status_grip(&u, s).w); u.zoomed = 0;
    s->box.w -= 1; assert(!du_status_grip(&u, s).w); s->box.w += 1;   /* the bar must reach the corner */
    du_render(&u);
    /* Wine DFCS_SCROLLSIZEGRIP: the highlight diagonal 12 px from the corner, shadow at 11 and 10. */
    assert(p[(size_t)299 * 400 + 399 - 12] == DU_HILITE && p[(size_t)(299 - 12) * 400 + 399] == DU_HILITE);
    assert(p[(size_t)299 * 400 + 399 - 11] == DU_SHADOW && p[(size_t)299 * 400 + 399 - 10] == DU_SHADOW);
    assert(p[(size_t)(299 - 6) * 400 + 399 - 6] == DU_HILITE);   /* the 12 diagonal passes through (6, 6) */
    u.zoomed = 1; du_invalidate(&u, s->box); du_render(&u);
    assert(p[(size_t)299 * 400 + 399 - 12] != DU_HILITE || p[(size_t)(299 - 12) * 400 + 399] != DU_HILITE);

    /* du_anchor drops a span. */
    du_anchor(&u, 1, DU_ANCHOR_RIGHT);
    assert(!du_get(&u, 1)->span_set && du_get(&u, 1)->anchors == DU_ANCHOR_RIGHT);
    du_anchor(&u, 999, DU_ANCHOR_RIGHT);   /* missing: no-op */
    du_release(&u);
    free(p);
    puts("resize-layout ok");
    return 0;
}

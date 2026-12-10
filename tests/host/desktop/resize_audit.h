/* fx-resize: the Windows 98 resize audit of a libdeskui window (docs/validation/fx-resize.md).
 *
 * A host harness builds a window's widget tree at its default client size and calls ra_run: the window is sized
 * to its minimum track size, to the client area it has maximised on a 1024x768 screen and back to its default,
 * as a user drags the sizing border or presses Maximize. At every size the audit checks, on the real widget tree:
 *   - nothing is cut: every shown widget lies inside the client area and keeps a positive size;
 *   - nothing overlaps: two shown controls (not containers: group boxes, tab frames, toolbars, canvases,
 *     separators) never share a pixel, unless the harness declares the pair (ra_allow);
 *   - nothing is stranded: a control that touches a container (group box, tab frame) at the default size stays
 *     inside it, and a control that hugs the right or bottom edge of the client area at the default size
 *     (within RA_EDGE pixels) still hugs it after the window grew (WM_SIZE layout in Windows 98: status bar,
 *     list views, OK/Cancel, the far pane);
 *   - the size grip of a bottom status bar shows unless the window is maximised (SBARS_SIZEGRIP);
 *   - the default size comes back pixel for pixel after the round trip.
 * Each size is rendered (du_render) and saved as <folder>/<name>-<size>.xrgb with its width and height in the
 * name, for the PNG review copies. Failures are printed and counted; ra_run returns their number.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_RESIZE_AUDIT_H
#define CIUKI_RESIZE_AUDIT_H
#include "deskui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The maximised client area at 1024x768, 96 dpi, default shell: desk_work_area {0, 24, 1024, 712} (top bar 24,
 * taskbar 32) minus the 3 px sizing border on each side and the 24 px caption band (appearance.h ap_caption_frame). */
#define RA_MAX_W 1018
#define RA_MAX_H 685
#define RA_EDGE 24
#define RA_ALLOW 32
#define RA_SKIP 32

struct ra_case {
    const char *name;
    int default_w, default_h, min_w, min_h;
    const char *folder;              /* NULL: no frames written */
    int allow[RA_ALLOW][2], allows;  /* widget id pairs that may overlap (an edit and its up-down buddy) */
    int skip[RA_SKIP], skips;        /* widget ids the stranding rule does not judge (a floating band) */
    int quiet;
    /* Optional: the window's own checks of what it paints (cards on a table, a painted preview), called at every
     * size after the widget checks; returns its number of failures. */
    int (*check)(struct du_ui *, const char *size, void *ctx);
    void *ctx;
    /* Optional: the maximised client area when not RA_MAX_W x RA_MAX_H (fx-resize round 2: 1274x941, maximised on a
     * 1280x1024 display, the 2002 desktop baseline's common mode). */
    int max_w, max_h;
};
static inline void ra_allow(struct ra_case *c, int a, int b)
{ if (c->allows < RA_ALLOW) { c->allow[c->allows][0] = a; c->allow[c->allows][1] = b; c->allows++; } }
static inline void ra_skip(struct ra_case *c, int id) { if (c->skips < RA_SKIP) c->skip[c->skips++] = id; }

static inline int ra_container(enum du_kind k)
{ return k == DU_GROUP || k == DU_TABS || k == DU_TOOLBAR || k == DU_CANVAS || k == DU_SEPARATOR; }
static inline int ra_shown(const struct du_widget *w) { return !w->hidden && w->box.w > 0 && w->box.h > 0; }
static inline int ra_inside(struct du_rect in, struct du_rect out)
{ return in.x >= out.x && in.y >= out.y && in.x + in.w <= out.x + out.w && in.y + in.h <= out.y + out.h; }
static inline int ra_meet(struct du_rect a, struct du_rect b)
{ return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
static int ra_allowed(const struct ra_case *c, int a, int b)
{
    for (int k = 0; k < c->allows; k++)
        if ((c->allow[k][0] == a && c->allow[k][1] == b) || (c->allow[k][0] == b && c->allow[k][1] == a)) return 1;
    return 0;
}
static int ra_skipped(const struct ra_case *c, int id)
{ for (int k = 0; k < c->skips; k++) if (c->skip[k] == id) return 1; return 0; }

struct ra_snapshot { unsigned count; int id[DU_WIDGETS]; struct du_rect box[DU_WIDGETS]; uint8_t shown[DU_WIDGETS]; int w, h; };
static void ra_take(const struct du_ui *u, struct ra_snapshot *s)
{
    s->count = u->count; s->w = u->canvas.width; s->h = u->canvas.height;
    for (unsigned i = 0; i < u->count; i++) {
        s->id[i] = u->widgets[i].id; s->box[i] = u->widgets[i].box; s->shown[i] = (uint8_t)ra_shown(&u->widgets[i]);
    }
}
static int ra_fail(const struct ra_case *c, const char *size, const char *what, int a, int b)
{
    fprintf(stderr, "resize-audit %s %s: %s (widget %d%s%.0d)\n", c->name, size, what, a, b ? " / " : "", b);
    return 1;
}
static void ra_save(const struct ra_case *c, struct du_ui *u, const char *size)
{
    if (!c->folder) return;
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s-%s-%dx%d.xrgb", c->folder, c->name, size, u->canvas.width, u->canvas.height);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    size_t n = (size_t)u->canvas.width * (size_t)u->canvas.height;
    if (fwrite(u->canvas.pixels, 4, n, f) != n) { perror(path); exit(2); }
    fclose(f);
}
/* The checks of one size against the default-size snapshot. */
static int ra_check(const struct ra_case *c, struct du_ui *u, const struct ra_snapshot *def, const char *size)
{
    int failures = 0, W = u->canvas.width, H = u->canvas.height;
    struct du_rect area = {0, 0, W, H};
    for (unsigned i = 0; i < u->count; i++) {
        const struct du_widget *w = &u->widgets[i];
        if (w->hidden) continue;
        if (i < def->count && def->id[i] == w->id && def->shown[i] && (w->box.w <= 0 || w->box.h <= 0))
            failures += ra_fail(c, size, "collapsed to no size", w->id, 0);
        if (!ra_shown(w)) continue;
        if (!ra_inside(w->box, area)) failures += ra_fail(c, size, "cut by the client area", w->id, 0);
        if (ra_container(w->kind)) continue;
        for (unsigned j = i + 1; j < u->count; j++) {
            const struct du_widget *o = &u->widgets[j];
            if (!ra_shown(o) || ra_container(o->kind) || ra_allowed(c, w->id, o->id)) continue;
            if (ra_meet(w->box, o->box)) failures += ra_fail(c, size, "overlaps", w->id, o->id);
        }
    }
    /* Stranding: against the default layout. */
    for (unsigned i = 0; i < u->count && i < def->count; i++) {
        const struct du_widget *w = &u->widgets[i];
        if (def->id[i] != w->id || !def->shown[i] || !ra_shown(w) || ra_skipped(c, w->id)) continue;
        if (W > def->w && def->w - (def->box[i].x + def->box[i].w) <= RA_EDGE &&
            W - (w->box.x + w->box.w) > def->w - (def->box[i].x + def->box[i].w) + 2)
            failures += ra_fail(c, size, "left behind by the right edge", w->id, 0);
        if (H > def->h && def->h - (def->box[i].y + def->box[i].h) <= RA_EDGE &&
            H - (w->box.y + w->box.h) > def->h - (def->box[i].y + def->box[i].h) + 2)
            failures += ra_fail(c, size, "left behind by the bottom edge", w->id, 0);
        for (unsigned k = 0; k < u->count && k < def->count; k++) {
            const struct du_widget *g = &u->widgets[k];
            if (k == i || def->id[k] != g->id || !def->shown[k] || !ra_shown(g) || (g->kind != DU_GROUP && g->kind != DU_TABS))
                continue;
            if (ra_inside(def->box[i], def->box[k]) && !ra_inside(w->box, g->box))
                failures += ra_fail(c, size, "left its group or tab frame", w->id, g->id);
        }
    }
    /* The size grip (SBARS_SIZEGRIP): shown by a bottom status bar of a sizable, not maximised window. */
    for (unsigned i = 0; i < u->count; i++) {
        const struct du_widget *w = &u->widgets[i];
        if (w->kind != DU_STATUS || !ra_shown(w) || w->box.y + w->box.h != H) continue;
        struct du_rect g = du_status_grip(u, w);
        if (u->sizable && !u->zoomed && w->box.x + w->box.w == W && !g.w) failures += ra_fail(c, size, "no size grip", w->id, 0);
        if (u->zoomed && g.w) failures += ra_fail(c, size, "size grip while maximised", w->id, 0);
    }
    if (c->check) failures += c->check(u, size, c->ctx);
    if (!c->quiet) printf("resize-audit %s %s %dx%d widgets=%u failures=%d\n", c->name, size, W, H, u->count, failures);
    return failures;
}
static int ra_size(const struct ra_case *c, struct du_ui *u, uint32_t **pixels, int w, int h, int zoomed,
                   const struct ra_snapshot *def, const char *size)
{
    uint32_t *next = calloc((size_t)w * (size_t)h, 4);
    if (!next) { perror("calloc"); exit(2); }
    u->zoomed = zoomed;
    du_resize(u, next, w, h);
    free(*pixels); *pixels = next;
    du_render(u);
    int failures = ra_check(c, u, def, size);
    ra_save(c, u, size);
    return failures;
}
/* *pixels is the canvas the ui was built on (malloc'ed, default_w x default_h); ra_run replaces it. The ui is
 * marked sizable (du_window_open_resizable's state) for the grip. */
static int ra_run(const struct ra_case *c, struct du_ui *u, uint32_t **pixels)
{
    struct ra_snapshot *def = calloc(1, sizeof(*def)), *back = calloc(1, sizeof(*back));
    if (!def || !back) { perror("calloc"); exit(2); }
    u->sizable = 1; u->zoomed = 0;
    du_render(u);
    if (u->canvas.width != c->default_w || u->canvas.height != c->default_h) {
        fprintf(stderr, "resize-audit %s: built at %dx%d, expected %dx%d\n", c->name, u->canvas.width, u->canvas.height,
                c->default_w, c->default_h);
        exit(2);
    }
    ra_take(u, def);
    int failures = ra_check(c, u, def, "default");
    ra_save(c, u, "default");
    failures += ra_size(c, u, pixels, c->min_w, c->min_h, 0, def, "minimum");
    failures += ra_size(c, u, pixels, c->max_w ? c->max_w : RA_MAX_W, c->max_h ? c->max_h : RA_MAX_H, 1, def, "maximised");
    failures += ra_size(c, u, pixels, c->default_w, c->default_h, 0, def, "restored");
    ra_take(u, back);
    for (unsigned i = 0; i < def->count && i < back->count; i++)
        if (def->id[i] == back->id[i] && def->shown[i] && memcmp(&def->box[i], &back->box[i], sizeof(def->box[i])))
            failures += ra_fail(c, "restored", "did not come back to its default place", def->id[i], 0);
    free(def); free(back);
    printf("resize-audit %s total failures=%d\n", c->name, failures);
    return failures;
}
#endif

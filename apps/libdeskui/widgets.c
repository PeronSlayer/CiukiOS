#include "../desktop/input_text.h"
#include "../desktop/personal_dir.h"
/* SPDX-License-Identifier: MIT
 * Widget registry, input dispatch, focus/release, timers and simple widgets. */
#include "internal.h"
#include "l10n.h"
#include "textarea.h"
#include "../../src/shared/caret_clock.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef __linux__
/* Host ABI headers also name the native sysconf selectors. */
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>

static void context_click(struct du_ui *);
static int help_key(struct du_ui *);

/* G5: the system clipboard (clipboard.c) when the program links it; the
 * file clipboard is the host fallback only. */
extern int du_system_clipboard_text_set(const char *, size_t) __attribute__((weak));
extern const char *du_system_clipboard_text_get(void) __attribute__((weak));
extern int du_clip_available(unsigned) __attribute__((weak));
extern int du_system_clipboard_text_error(void) __attribute__((weak));
int du_clipboard_paste_ready(void)
{
    int error=du_system_clipboard_text_error ? du_system_clipboard_text_error() : 0;
    return !error;
}
static char *clipboard;
static char clipboard_path[DU_TEXT_MAX] = "/system/settings/text.clip";
#ifndef __i386__
static unsigned clipboard_serial;
#endif
int du_clipboard_path(const char *path)
{
    if (!path) path = "/system/settings/text.clip";
    if (strlen(path) + 40 >= sizeof(clipboard_path)) return -1;
    strcpy(clipboard_path, path); free(clipboard); clipboard = NULL;
    return 0;
}
int du_clipboard_set_n(const char *s, size_t n)
{
    if (du_system_clipboard_text_set) {
        int e=du_system_clipboard_text_set(s,n);
#ifdef __i386__
        return e;
#else
        if (e!=-ENOSYS) return e;
#endif
    }
#ifdef __i386__
    return -ENOSYS;
#else
    if ((!s && n) || n > DU_CLIPBOARD_MAX || (n && memchr(s, 0, n))) return -1;
    char *next = malloc(n + 1);
    if (!next) return -1;
    if (n) memcpy(next, s, n);
    next[n] = 0;
    /* As with the file clipboard, publish a complete replacement. Keep a
     * local copy when storage is unavailable, including read-only sessions. */
    char temp[DU_TEXT_MAX + 40];
    int fd = -1;
    for (unsigned i = 0; i < 32; ++i) {
        snprintf(temp, sizeof(temp), "%s.%lu-%u.tmp", clipboard_path, (unsigned long)getpid(), ++clipboard_serial);
        fd = open(temp, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd >= 0 || errno != EEXIST) break;
    }
    struct stat previous;
    if (fd < 0 && !stat(clipboard_path, &previous)) { free(next); return -1; }
    if (fd >= 0) {
        size_t used = 0; int failed = 0;
        while (used < n) {
            ssize_t written = write(fd, next + used, n - used);
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) { failed = 1; break; }
            used += (size_t)written;
        }
        if (!failed && fsync(fd)) failed = 1;
        if (close(fd)) failed = 1;
        if (!failed && rename(temp, clipboard_path)) failed = 1;
        if (failed) { unlink(temp); free(next); return -1; }
    }
    free(clipboard); clipboard = next;
    return 0;
#endif
}
void du_clipboard_set(const char *s) { (void)du_clipboard_set_n(s, s ? strlen(s) : 0); }
const char *du_clipboard_get(void)
{
    if (du_system_clipboard_text_get) { const char *s=du_system_clipboard_text_get(); if (s) return s; }
#ifdef __i386__
    return "";
#else
    FILE *f = fopen(clipboard_path, "rb");
    if (f) {
        char *next = NULL; long size = -1;
        if (!fseek(f, 0, SEEK_END)) size = ftell(f);
        if (size >= 0 && (unsigned long)size <= DU_CLIPBOARD_MAX && !fseek(f, 0, SEEK_SET)) {
            next = malloc((size_t)size + 1);
            if (next && (fread(next, 1, (size_t)size, f) != (size_t)size || ferror(f) || memchr(next, 0, (size_t)size))) {
                free(next); next = NULL;
            }
        }
        if (fclose(f)) { free(next); next = NULL; }
        if (next) { next[size] = 0; free(clipboard); clipboard = next; }
    }
    return clipboard ? clipboard : "";
#endif
}

/* The shell's drag data object (apps/files/transfer.c fm_drag_save): "X",
 * then one "<D|F>/path" line per item. */
/* fx-settings-save-2: the data object is a per-user session file, in the
 * session's personal directory as Files writes it (apps/files/model.h,
 * personal_dir.h); empty here means "resolve it", a host test may name
 * another one. */
static char drop_source[DU_TEXT_MAX];
int du_drop_source(const char *path)
{
    if (!path || !*path || strlen(path) >= sizeof(drop_source)) return -1;
    strcpy(drop_source, path); return 0;
}
int du_drop_file(unsigned index, char *out, size_t size) { return du_drop_entry(index, out, size, NULL); }
int du_drop_entry(unsigned index, char *out, size_t size, int *folder)
{
    if (out && size) out[0] = 0;
    if (folder) *folder = 0;
    char resolved[DU_TEXT_MAX];
    const char *source = drop_source[0] ? drop_source :
        desk_session_path(resolved, sizeof(resolved), "files.drag") ? resolved : DESK_DRAG_FILE;
    int fd = open(source, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    char block[256], line[DU_TEXT_MAX + 2]; size_t used = 0; unsigned lines = 0; int result = 0;
    for (;;) {
        ssize_t got = read(fd, block, sizeof(block));
        if (got < 0) { if (errno == EINTR) continue; result = -errno; break; }
        if (!got) { if (used) result = -EINVAL; break; }
        for (ssize_t k = 0; k < got && !result; k++) {
            char c = block[k];
            if (c != '\n') { if (!c || used + 1 >= sizeof(line)) result = -EINVAL; else line[used++] = c; continue; }
            line[used] = 0;
            if (!lines) { if (strcmp(line, "X")) result = -EINVAL; }
            else if ((line[0] != 'D' && line[0] != 'F') || line[1] != '/') result = -EINVAL;
            else if (lines - 1 == index) { if (out && size) snprintf(out, size, "%s", line + 1); if (folder) *folder = line[0] == 'D'; }
            lines++; used = 0;
        }
        if (result) break;
    }
    close(fd);
    if (result) { if (out && size) out[0] = 0; return result; }
    return lines ? (int)(lines - 1) : -EINVAL;
}

void du_emit(struct du_ui *u, struct du_event e)
{
    if (!e.x && !e.y) { e.x = u->mouse_x; e.y = u->mouse_y; }
    if (!e.modifiers) e.modifiers = u->modifiers;
    /* fx-owned-dialogs: the application handles events in its main window's
     * view, also those raised by its owned dialog window. */
    int left = du_view_main(u);
    /* A timer notifies the application; only changed content needs paint.
     * Preserve any pending full, dialog-only or bounded invalidation. */
    if (e.type != DU_EV_TICK && e.type != DU_EV_POINTER && e.type != DU_EV_KEY && e.type != DU_EV_FOCUS)
    {
        struct du_widget *w=du_get(u,e.id);
        if (!(e.type==DU_EV_CHANGE && w && w->kind==DU_TEXTAREA)) du_invalidate_widget(u,e.id);
    }
    int parked = u->dialog_parked != NULL;
    if (u->event) u->event(u, &e, u->user);
    if (!parked) du_dialog_unpark(u);   /* fx-nestdlg round 2: a dialog the handler had refused goes with it */
    du_view_restore(u, left);
}

void du_post(struct du_ui *u, enum du_event_type type, int id, int index)
{ du_emit(u, (struct du_event){.type = type, .id = id, .index = index}); }

void du_init(struct du_ui *u, uint32_t *pixels, int width, int height)
{
    memset(u, 0, sizeof(*u));
    u->canvas = (struct du_canvas){pixels, width, height, {0, 0, width, height}};
    u->focus = u->capture = u->hover = u->menu = u->popup_owner = -1;
    u->input_double_ms=500;u->input_blink_ms=530;u->input_wheel_lines=3;u->input_caret_on=1;
    u->last_click_widget = -1; u->focused_window = 1; u->dirty = 1; u->help_tip.widget = -1;
    u->design_width = width; u->design_height = height;
}

/* fx-resize: how far an edge with a share of `pm` thousandths of the growth since du_init sits from where it was
 * built, for a client area `now` wide (or high). Rounded to the nearest pixel from the fixed reference, so a
 * sequence of resizes never accumulates rounding: each step moves the edge by the difference of two such offsets. */
static int span_offset(int pm, int now, int design)
{
    long long d = (long long)(now - design) * pm;
    return (int)(d >= 0 ? (d + DU_SPAN_FULL / 2) / DU_SPAN_FULL : -((-d + DU_SPAN_FULL / 2) / DU_SPAN_FULL));
}
static short anchor_span(unsigned anchors, unsigned low, unsigned high, int far)
{
    /* The plain anchors as shares: only the far side follows the window fully; both sides stretch. */
    if ((anchors & high) && (anchors & low)) return far ? DU_SPAN_FULL : 0;
    return (anchors & high) ? DU_SPAN_FULL : 0;
}
void du_span(struct du_widget *w, int left, int right, int top, int bottom)
{
    if (!w) return;
    int v[4] = {left, right, top, bottom};
    if (!w->span_set) {
        w->span[0] = anchor_span(w->anchors, DU_ANCHOR_LEFT, DU_ANCHOR_RIGHT, 0);
        w->span[1] = anchor_span(w->anchors, DU_ANCHOR_LEFT, DU_ANCHOR_RIGHT, 1);
        w->span[2] = anchor_span(w->anchors, DU_ANCHOR_TOP, DU_ANCHOR_BOTTOM, 0);
        w->span[3] = anchor_span(w->anchors, DU_ANCHOR_TOP, DU_ANCHOR_BOTTOM, 1);
    }
    for (int k = 0; k < 4; k++) {
        if (v[k] < 0) continue;
        w->span[k] = (short)(v[k] > DU_SPAN_FULL ? DU_SPAN_FULL : v[k]);
    }
    w->span_set = 1;
}
void du_share(struct du_ui *u, int axis, const int *ids, unsigned count, int from, int to)
{
    long long total = 0, before = 0;
    for (unsigned k = 0; k < count; k++) {
        const struct du_widget *w = du_get(u, ids[k]);
        if (w) total += axis == DU_AXIS_X ? w->box.w : w->box.h;
    }
    if (total <= 0) return;
    for (unsigned k = 0; k < count; k++) {
        struct du_widget *w = du_get(u, ids[k]);
        if (!w) continue;
        int size = axis == DU_AXIS_X ? w->box.w : w->box.h;
        int lo = from + (int)(((long long)(to - from) * before + total / 2) / total);
        before += size;
        int hi = from + (int)(((long long)(to - from) * before + total / 2) / total);
        if (axis == DU_AXIS_X) du_span(w, lo, hi, -1, -1);
        else du_span(w, -1, -1, lo, hi);
    }
}
void du_follow(struct du_ui *u, int id, int parent, int axis)
{
    struct du_widget *w = du_get(u, id), *p = du_get(u, parent);
    if (!w || !p) return;
    if (!p->span_set) du_span(p, -1, -1, -1, -1);   /* the parent's anchors as spans */
    if (axis == DU_AXIS_X) du_span(w, p->span[0], p->span[1], -1, -1);
    else du_span(w, -1, -1, p->span[2], p->span[3]);
}
void du_anchor(struct du_ui *u, int id, unsigned anchors)
{
    struct du_widget *w = du_get(u, id);
    if (w) { w->anchors = anchors; w->span_set = 0; }
}

/* The widgets' anchors and spans applied for a client area that goes from ow x oh to width x height. */
static void relayout(struct du_ui *u, int ow, int oh, int width, int height)
{
    int dx = width - ow, dy = height - oh, dw = u->design_width, dh = u->design_height;
    for (unsigned i = 0; i < u->count; i++) {
        struct du_widget *w = &u->widgets[i];
        if (w->span_set) {
            int l = span_offset(w->span[0], width, dw) - span_offset(w->span[0], ow, dw);
            int r = span_offset(w->span[1], width, dw) - span_offset(w->span[1], ow, dw);
            int t = span_offset(w->span[2], height, dh) - span_offset(w->span[2], oh, dh);
            int b = span_offset(w->span[3], height, dh) - span_offset(w->span[3], oh, dh);
            w->box.x += l; w->box.w += r - l; w->box.y += t; w->box.h += b - t;
            continue;
        }
        if (w->anchors & DU_ANCHOR_RIGHT) {
            if (w->anchors & DU_ANCHOR_LEFT) w->box.w += dx;
            else w->box.x += dx;
        }
        if (w->anchors & DU_ANCHOR_BOTTOM) {
            if (w->anchors & DU_ANCHOR_TOP) w->box.h += dy;
            else w->box.y += dy;
        }
    }
}
void du_relayout(struct du_ui *u, int from_w, int from_h)
{
    if (u) relayout(u, from_w, from_h, u->canvas.width, u->canvas.height);
}
static int auto_stretch_x(enum du_kind k)
{
    return k == DU_LABEL || k == DU_EDIT || k == DU_COMBO || k == DU_LISTVIEW || k == DU_TREE || k == DU_TEXTAREA ||
           k == DU_GROUP || k == DU_SEPARATOR || k == DU_PROGRESS || k == DU_TRACKBAR || k == DU_HEADER || k == DU_GRAPH ||
           k == DU_CHECKBOX || k == DU_RADIO || k == DU_CANVAS || k == DU_STATUS;
}
static int auto_stretch_y(enum du_kind k)
{ return k == DU_LISTVIEW || k == DU_TREE || k == DU_TEXTAREA || k == DU_GROUP || k == DU_CANVAS || k == DU_GRAPH; }
static int auto_inside(struct du_rect in, struct du_rect out)
{ return in.x >= out.x && in.y >= out.y && in.x + in.w <= out.x + out.w && in.y + in.h <= out.y + out.h; }
static int auto_grower(const struct du_ui *u, const struct du_widget *w)
{
    if (auto_stretch_y(w->kind) && w->kind != DU_GROUP) return 1;
    if (w->kind != DU_GROUP) return 0;
    for (unsigned k = 0; k < u->count; k++) {   /* a group box grows with a list, tree or text it holds */
        const struct du_widget *o = &u->widgets[k];
        if (o != w && !o->hidden && o->kind != DU_GROUP && auto_stretch_y(o->kind) && auto_inside(o->box, w->box)) return 1;
    }
    return 0;
}
/* A container's rule as plain anchors (a span counts when its edge follows the window fully). */
static unsigned auto_rule(const struct du_widget *c, const unsigned *rule, int index)
{
    if (index >= 0) return rule[index];
    if (!c->span_set) return c->anchors;
    unsigned a = 0;
    if (c->span[1] >= DU_SPAN_FULL) a |= c->span[0] >= DU_SPAN_FULL ? DU_ANCHOR_RIGHT : DU_ANCHOR_GROW_X;
    if (c->span[3] >= DU_SPAN_FULL) a |= c->span[2] >= DU_SPAN_FULL ? DU_ANCHOR_BOTTOM : DU_ANCHOR_GROW_Y;
    return a;
}
/* The share of the growth (thousandths) an edge at `e` takes inside a container spanning lo..hi whose edges take
 * cl and cr. */
static int auto_pm(int e, int lo, int hi, int cl, int cr)
{
    if (hi <= lo) return cl;
    long long f = ((long long)(e - lo) * DU_SPAN_FULL + (hi - lo) / 2) / (hi - lo);
    if (f < 0) f = 0;
    if (f > DU_SPAN_FULL) f = DU_SPAN_FULL;
    return cl + (int)(((long long)(cr - cl) * f + DU_SPAN_FULL / 2) / DU_SPAN_FULL);
}
static int auto_find(int *parent, int i) { while (parent[i] != i) i = parent[i] = parent[parent[i]]; return i; }
/* The bottom of a container, after the per-control rules (fx-resize review of the maximised Control Panel pages):
 *   - a bottom band (the controls within DU_AUTO_EDGE of the container's bottom and the rows stacked on them)
 *     that the page set apart from the content above it by at least two DU_AUTO_EDGE follows the bottom, as a
 *     page's lone Refresh under a short list does; a band touching the form stays with it;
 *   - a row moves together: a control level with one that follows the bottom (same top and bottom within 4 px,
 *     the Refresh beside a page's Advanced...) follows it too;
 *   - the controls inside a group box that now follows the bottom go with it.
 * Only the controls du_auto_anchor decides (todo) change; a container that does not grow keeps its band. */
#define AUTO_BAND_GAP (2 * DU_AUTO_EDGE)
/* Fixed-width controls this close (12 px, the widest button gap the native pages use) form one cluster. */
#define AUTO_CLUSTER 12
static unsigned auto_container_rule(const struct du_ui *u, int ci, unsigned fa, const uint8_t *known, const unsigned *rule)
{ return ci < 0 ? fa : known[ci] ? auto_rule(&u->widgets[ci], rule, -1) : rule[ci]; }
static void auto_bottom_rows(struct du_ui *u, const struct du_widget *frame, unsigned fa, const uint8_t *todo,
                             const uint8_t *pre, const uint8_t *known, const int *container, unsigned *rule)
{
    for (int ci = -1; ci < (int)u->count; ci++) {
        if (ci >= 0 && !(todo[ci] || pre[ci] || known[ci])) continue;
        if ((auto_container_rule(u, ci, fa, known, rule) & DU_ANCHOR_GROW_Y) != DU_ANCHOR_GROW_Y) continue;
        const struct du_widget *c = ci >= 0 ? &u->widgets[ci] : frame;
        int cbottom = c->box.y + c->box.h, top = INT_MAX;
        for (unsigned i = 0; i < u->count; i++) {
            const struct du_widget *w = &u->widgets[i];
            if ((todo[i] || pre[i]) && container[i] == ci && cbottom - (w->box.y + w->box.h) <= DU_AUTO_EDGE &&
                (rule[i] & DU_ANCHOR_GROW_Y) != DU_ANCHOR_GROW_Y && w->box.y < top) top = w->box.y;
        }
        if (top == INT_MAX) continue;
        for (int grew = 1; grew; ) {   /* the rows stacked on the band (within 8 px) belong to it */
            grew = 0;
            for (unsigned i = 0; i < u->count; i++) {
                const struct du_widget *w = &u->widgets[i];
                if ((todo[i] || pre[i]) && container[i] == ci && w->box.y < top && w->box.y + w->box.h > top - 8 &&
                    (rule[i] & DU_ANCHOR_GROW_Y) != DU_ANCHOR_GROW_Y) { top = w->box.y; grew = 1; }
            }
        }
        int above = c->box.y;
        for (unsigned i = 0; i < u->count; i++) {
            const struct du_widget *w = &u->widgets[i];
            if ((todo[i] || pre[i] || known[i]) && container[i] == ci && w->box.y < top && w->box.y + w->box.h > above)
                above = w->box.y + w->box.h;
        }
        if (top - above < AUTO_BAND_GAP) continue;
        for (unsigned i = 0; i < u->count; i++)
            if (todo[i] && container[i] == ci && u->widgets[i].box.y >= top) rule[i] = (rule[i] & DU_ANCHOR_GROW_X) | DU_ANCHOR_BOTTOM;
    }
    for (int changed = 1; changed; ) {
        changed = 0;
        for (unsigned k = 0; k < u->count; k++) {
            if (!todo[k] || (rule[k] & DU_ANCHOR_GROW_Y) == DU_ANCHOR_BOTTOM) continue;
            const struct du_widget *w = &u->widgets[k];
            int ck = container[k], move = 0;
            if (ck >= 0 && (todo[ck] || pre[ck]) && (rule[ck] & DU_ANCHOR_GROW_Y) == DU_ANCHOR_BOTTOM) move = 1;
            if ((rule[k] & DU_ANCHOR_GROW_Y) == 0)
                for (unsigned i = 0; i < u->count && !move; i++) {
                    const struct du_widget *o = &u->widgets[i];
                    if (i != k && (todo[i] || pre[i]) && container[i] == ck && (rule[i] & DU_ANCHOR_GROW_Y) == DU_ANCHOR_BOTTOM &&
                        abs(o->box.y - w->box.y) <= 4 && abs(o->box.y + o->box.h - w->box.y - w->box.h) <= 4) move = 1;
                }
            if (move) { rule[k] = (rule[k] & DU_ANCHOR_GROW_X) | DU_ANCHOR_BOTTOM; changed = 1; }
        }
    }
}
void du_auto_anchor(struct du_ui *u, int frame_id, unsigned first, unsigned mode)
{
    static struct du_widget client;   /* DU_AUTO_CLIENT: the client area itself, growing both ways */
    struct du_widget *frame = frame_id == DU_AUTO_CLIENT ? &client : du_get(u, frame_id);
    if (!frame) return;
    if (frame == &client) {
        memset(&client, 0, sizeof(client));
        client.kind = DU_CANVAS; client.box = (struct du_rect){0, 0, u->canvas.width, u->canvas.height};
        client.anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_GROW_Y;
    }
    int scale = (mode & DU_AUTO_SCALE) != 0;
    uint8_t decided[DU_WIDGETS] = {0}, todo[DU_WIDGETS] = {0}, pre[DU_WIDGETS] = {0}, known[DU_WIDGETS] = {0};
    unsigned rule[DU_WIDGETS] = {0};
    int container[DU_WIDGETS], xs[DU_WIDGETS][2], parent[DU_WIDGETS];
    for (unsigned i = 0; i < u->count; i++) {
        const struct du_widget *w = &u->widgets[i];
        int inside = i >= first && w != frame && !w->hidden && !w->span_set && auto_inside(w->box, frame->box);
        container[i] = -1; parent[i] = (int)i; xs[i][0] = xs[i][1] = 0;
        todo[i] = (uint8_t)(inside && !w->anchors);
        /* A control the page anchored itself keeps its rule; DU_AUTO_SCALE places it across with the others. */
        pre[i] = (uint8_t)(inside && w->anchors && scale);
        decided[i] = (uint8_t)!(todo[i] || pre[i]);
        /* A group box the page laid out with a span is a container with that share (du_span on the box). */
        if (i >= first && w != frame && !w->hidden && w->span_set && auto_inside(w->box, frame->box)) {
            known[i] = 1; xs[i][0] = w->span[0]; xs[i][1] = w->span[1];
        }
    }
    /* The band a page's content uses inside the frame: its margins stay as built. */
    int a = 0, b = 0, any = 0;
    for (unsigned i = 0; i < u->count; i++) {
        if (decided[i]) continue;
        const struct du_widget *w = &u->widgets[i];
        if (!any || w->box.x < a) a = w->box.x;
        if (!any || w->box.x + w->box.w > b) b = w->box.x + w->box.w;
        any = 1;
    }
    unsigned fa = auto_rule(frame, rule, -1);
    int fl = 0, fr = (fa & DU_ANCHOR_RIGHT) ? DU_SPAN_FULL : 0;
    if ((fa & DU_ANCHOR_RIGHT) && !(fa & DU_ANCHOR_LEFT)) fl = DU_SPAN_FULL;
    /* Group boxes first, the largest first; then the lists that grow; then the rest: each control finds its
     * innermost box, and the growing lists above it, already decided. */
    for (int pass = 0; pass < 3; pass++)
        for (;;) {
            int pick = -1; long long area = -1;
            for (unsigned i = 0; i < u->count; i++) {
                const struct du_widget *w = &u->widgets[i];
                if (decided[i]) continue;
                int kind = w->kind == DU_GROUP ? 0 : auto_grower(u, w) ? 1 : 2;
                if (kind != pass) continue;
                long long ar = (long long)w->box.w * w->box.h;
                if (ar > area) { area = ar; pick = (int)i; }
            }
            if (pick < 0) break;
            struct du_widget *w = &u->widgets[pick];
            const struct du_widget *c = frame; long long carea = -1; int ci = -1;
            for (unsigned k = 0; k < u->count; k++) {
                const struct du_widget *g = &u->widgets[k];
                if ((int)k == pick || g->kind != DU_GROUP || g->hidden || !auto_inside(w->box, g->box) || !auto_inside(g->box, frame->box)) continue;
                long long ar = (long long)g->box.w * g->box.h;
                if (ar <= (long long)w->box.w * w->box.h || ((todo[k] || pre[k]) && !decided[k])) continue;
                if (carea < 0 || ar < carea) { carea = ar; c = g; ci = (todo[k] || pre[k] || known[k]) ? (int)k : -1; }
            }
            container[pick] = ci;
            unsigned ca = ci >= 0 && !known[ci] ? (pre[ci] ? c->anchors : rule[ci]) : auto_rule(c, rule, -1), r = 0;
            int right = w->box.x + w->box.w, bottom = w->box.y + w->box.h, cright = c->box.x + c->box.w, cbottom = c->box.y + c->box.h;
            /* Across (DU_AUTO_EDGE rule): the control at the container's growing right edge moves with it or stretches. */
            if ((ca & DU_ANCHOR_RIGHT) && !(ca & DU_ANCHOR_LEFT)) r |= DU_ANCHOR_RIGHT;
            else if ((ca & DU_ANCHOR_RIGHT) && cright - right <= DU_AUTO_EDGE)
                r |= auto_stretch_x(w->kind) && w->box.x < c->box.x + c->box.w / 2 ? DU_ANCHOR_GROW_X : DU_ANCHOR_RIGHT;
            /* Down: a list, tree or text reaching the bottom takes the new height; the controls below it at the
             * bottom follow it down; a form without one keeps its rows together at the top. */
            if ((ca & DU_ANCHOR_BOTTOM) && !(ca & DU_ANCHOR_TOP)) r |= DU_ANCHOR_BOTTOM;
            else if ((ca & DU_ANCHOR_BOTTOM) && cbottom - bottom <= DU_AUTO_EDGE) {
                if (pass < 2 && auto_grower(u, w) && w->box.y < c->box.y + c->box.h / 2) r |= DU_ANCHOR_GROW_Y;
                /* A command button in the bottom right corner (a page's own OK, Cancel, Apply) stays there. */
                else if (w->kind == DU_BUTTON && w->box.x + w->box.w / 2 >= c->box.x + c->box.w / 2) r |= DU_ANCHOR_BOTTOM;
                else for (unsigned k = 0; k < u->count; k++) {
                    const struct du_widget *g = &u->widgets[k];
                    if (decided[k] && (todo[k] || pre[k]) && container[k] == ci && g->box.y + g->box.h <= w->box.y &&
                        ((pre[k] ? g->anchors : rule[k]) & DU_ANCHOR_GROW_Y) == DU_ANCHOR_GROW_Y) { r |= DU_ANCHOR_BOTTOM; break; }
                }
            }
            if (pre[pick]) r = (r & DU_ANCHOR_GROW_X) | (w->anchors & DU_ANCHOR_GROW_Y);   /* its own rule down */
            rule[pick] = r;
            /* DU_AUTO_SCALE, across: the control keeps its proportion inside its container (the page's band for
             * the frame), so a box the page keeps in place keeps its content in place. */
            int lo = ci >= 0 ? c->box.x : a, hi = ci >= 0 ? cright : b;
            int cl = ci >= 0 ? xs[ci][0] : fl, cr = ci >= 0 ? xs[ci][1] : fr;
            int l = auto_pm(w->box.x, lo, hi, cl, cr), rr = auto_pm(right, lo, hi, cl, cr);
            if (hi - right <= DU_AUTO_EDGE) rr = cr;             /* at the container's end: with its edge */
            unsigned across = pre[pick] ? w->anchors & DU_ANCHOR_GROW_X : 0;
            /* A caption as wide as its text ("Slow", "Fast" under a slider) is placed like a button. */
            int caption = w->kind == DU_LABEL && du_text_width(w->text) + 8 >= w->box.w;
            if (across == DU_ANCHOR_RIGHT) l = rr;               /* the page moves it with the edge: keep its width */
            else if (across == DU_ANCHOR_LEFT) rr = l;           /* the page keeps it in place */
            else if (across == DU_ANCHOR_GROW_X) {}              /* the page stretches it */
            else if (!auto_stretch_x(w->kind) || caption) {
                if (w->box.x + w->box.w / 2 >= (lo + hi) / 2) l = rr; else rr = l;
            }
            xs[pick][0] = l; xs[pick][1] = rr;
            decided[pick] = 1;
        }
    auto_bottom_rows(u, frame, fa, todo, pre, known, container, rule);
    if (!scale) {
        for (unsigned i = 0; i < u->count; i++) if (todo[i]) u->widgets[i].anchors = rule[i];
        return;
    }
    /* Fixed-width controls side by side or stacked within AUTO_CLUSTER px of each other in one container (a row of
     * buttons, colour swatches) move together, by the place of the cluster's nearer edge. */
    for (unsigned i = 0; i < u->count; i++)
        for (unsigned k = i + 1; k < u->count; k++) {
            if (decided[i] && !(todo[i] || pre[i])) break;
            if (!(todo[k] || pre[k]) || container[i] != container[k] || xs[i][0] != xs[i][1] || xs[k][0] != xs[k][1]) continue;
            struct du_rect p = u->widgets[i].box, q = u->widgets[k].box;
            if (p.x - AUTO_CLUSTER < q.x + q.w && q.x - AUTO_CLUSTER < p.x + p.w && p.y - AUTO_CLUSTER < q.y + q.h && q.y - AUTO_CLUSTER < p.y + p.h)
                parent[auto_find(parent, (int)i)] = auto_find(parent, (int)k);
        }
    for (unsigned i = 0; i < u->count; i++) {
        if (!(todo[i] || pre[i]) || xs[i][0] != xs[i][1]) continue;
        int root = auto_find(parent, (int)i), lo = 0, hi = 0, members = 0;
        for (unsigned k = 0; k < u->count; k++) {
            if (!(todo[k] || pre[k]) || auto_find(parent, (int)k) != root) continue;
            const struct du_widget *m = &u->widgets[k];
            if (!members || m->box.x < lo) lo = m->box.x;
            if (!members || m->box.x + m->box.w > hi) hi = m->box.x + m->box.w;
            members++;
        }
        if (members < 2) continue;
        int ci = container[i];
        const struct du_widget *c = ci >= 0 ? &u->widgets[ci] : frame;
        int clo = ci >= 0 ? c->box.x : a, chi = ci >= 0 ? c->box.x + c->box.w : b;
        int cl = ci >= 0 ? xs[ci][0] : fl, cr = ci >= 0 ? xs[ci][1] : fr;
        int at = (lo + hi) / 2 >= (clo + chi) / 2 ? auto_pm(hi, clo, chi, cl, cr) : auto_pm(lo, clo, chi, cl, cr);
        if (chi - hi <= DU_AUTO_EDGE && (lo + hi) / 2 >= (clo + chi) / 2) at = cr;
        xs[i][0] = xs[i][1] = at;
    }
    for (unsigned i = 0; i < u->count; i++) {
        if (!(todo[i] || pre[i])) continue;
        int top = (rule[i] & DU_ANCHOR_BOTTOM) && !(rule[i] & DU_ANCHOR_TOP) ? DU_SPAN_FULL : 0;
        int bot = rule[i] & DU_ANCHOR_BOTTOM ? DU_SPAN_FULL : 0;
        du_span(&u->widgets[i], xs[i][0], xs[i][1], top, bot);
    }
}
void du_resize(struct du_ui *u, uint32_t *pixels, int width, int height)
{
    int dx = width - u->canvas.width, dy = height - u->canvas.height;
    if (!pixels || width <= 0 || height <= 0) return;
    if (u->capture >= 0 && (unsigned)u->capture < u->count && u->widgets[u->capture].kind == DU_CANVAS)
        du_post(u, DU_EV_POINTER, u->widgets[u->capture].id, DU_POINTER_CANCEL);
    du_menu_close(u);
    if (u->combo_open) du_combo_drop(u,u->combo_open,0);
    du_tip_hide(u); du_help_tip_hide(u);
    u->capture = u->hover = -1;
    for (unsigned i = 0; i < u->count; i++) {
        struct du_widget *w = &u->widgets[i];
        w->pressed = w->hot = 0; w->drag = 0;
        if (w->kind == DU_TEXTAREA && w->data) du_ta_mouse_up(w->data);
    }
    relayout(u, u->canvas.width, u->canvas.height, width, height);
    (void)dx; (void)dy;
    u->canvas = (struct du_canvas){pixels, width, height, {0, 0, width, height}};
    if (u->layout) u->layout(u, u->user);
    /* Centre the modal panel on its resized owner, retaining its controls. */
    struct du_dialog *d = &u->dialog;
    if (d->kind) {
        int x = (width-d->box.w)/2, y = (height-d->box.h)/2;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        for (unsigned i = 0; i < d->count; i++) {
            d->items[i].box.x += x - d->box.x;
            d->items[i].box.y += y - d->box.y;
            d->items[i].pressed = 0; d->items[i].drag = 0;
        }
        d->box.x = x; d->box.y = y; d->dragging = 0; d->capture = -1;
    }
    u->dirty = 1;
}

struct du_widget *du_add(struct du_ui *u, enum du_kind kind, int id, struct du_rect r, const char *text)
{
    if (u->count == DU_WIDGETS || du_get(u, id)) return NULL;
    struct du_widget *w = &u->widgets[u->count++];
    memset(w, 0, sizeof(*w));
    w->kind = kind; w->id = id; w->box = r; w->vertical = 1; w->sort = -1; w->focus_rect = 1;
    du_set_text(w,text); du_invalidate(u,r);
    return w;
}

struct du_widget *du_get(struct du_ui *u, int id)
{
    for (unsigned i = 0; i < u->count; i++) if (u->widgets[i].id == id) return &u->widgets[i];
    return NULL;
}

void du_set_text(struct du_widget *w, const char *s)
{
    snprintf(w->text, sizeof(w->text), "%s", s ? s : "");
    w->cursor = w->anchor = strlen(w->text); w->offset = 0; w->edit_undo.kind=0;
    memset(&w->selection, 0, sizeof(w->selection));
    du_control_help(w);
}

/* Every toolkit control has a usable fallback, including controls created
 * later by dialogs. Application strings still take precedence. Text entries
 * never use the user's (possibly private) contents as their tooltip. */
void du_control_help(struct du_widget *w)
{
    const char *tip=_("Information"),*help=_("Shows information about this part of the program.");
    switch (w->kind) {
    case DU_BUTTON: case DU_TOOLBUTTON:
        tip=w->text[0] ? w->text : _("Action"); help=_("Carries out the action named on this button. A button ending in ... opens a dialog."); break;
    case DU_EDIT: tip=_("Text entry"); help=_("Type a value here. Use Left and Right to move, Shift to select, and Ctrl+C or Ctrl+V to copy or paste."); break;
    case DU_TEXTAREA: tip=_("Document text"); help=_("Read or select text here. Use the arrow keys or scroll bars to move through the document. Read-only documents cannot be edited."); break;
    case DU_LISTVIEW: tip=_("Items"); help=_("Select an item with the arrow keys or a click. Press Enter or double-click to open it. Use Ctrl or Shift to select several items where supported."); break;
    case DU_TREE: tip=_("Contents"); help=_("Select an item to view it. Use Right to expand a branch and Left to close it. Press Enter or double-click to open an item."); break;
    case DU_CHECKBOX: tip=w->text[0] ? w->text : _("Option"); help=_("Select or clear this option. Press Space to change the check mark."); break;
    case DU_RADIO: tip=w->text[0] ? w->text : _("Choice"); help=_("Select this choice. Only one choice in this group can be selected."); break;
    case DU_TABS: tip=_("Pages"); help=_("Select a tab to show its page. Use Left and Right to move between tabs."); break;
    case DU_SCROLLBAR: tip=_("Scroll"); help=_("Drag the thumb or click an arrow to move through the contents. Click beside the thumb to move a page."); break;
    case DU_SPLITTER: tip=_("Resize panes"); help=_("Drag this divider to change the size of the neighboring panes."); break;
    case DU_PROGRESS: tip=_("Progress"); help=_("Shows how much of the current operation has finished."); break;
    case DU_GRAPH: tip=_("History"); help=_("Shows how the measured value changes over time."); break;
    case DU_CANVAS: tip=_("Work area"); help=_("This is the program's work area. Press F1 for the program's tools and keyboard commands."); break;
    case DU_STATUS: tip=_("Status"); help=_("Shows the current selection, operation or program status."); break;
    case DU_HEADER: tip=w->text[0] ? w->text : _("Heading"); help=_("Names this column or group of controls."); break;
    default: break;
    }
    if (!w->tip[0]) snprintf(w->tip, sizeof(w->tip), "%.*s", (int)sizeof(w->tip) - 1, tip);
    if (!w->help) {
        char action[48]; unsigned at=0;
        for (const char *p=w->text;*p && at+1<sizeof(action);p++) if (*p!='&' && *p!='.') {
            unsigned c=(unsigned char)*p; action[at++]=(char)(c>='A' && c<='Z' ? c+32 : c);
        }
        action[at]=0;
        /* fx-l10n: a button is recognised by its English name or by its
         * translated label (the label without '&' and '.', lower case). */
        static const struct { const char *name,*label,*text; } actions[]={
            {"open",N_("Open"),N_("Opens the selected file, folder or item. A dialog lets you choose a file when needed.")},
            {"save",N_("Save"),N_("Writes the current document to disk. Save As lets you choose another name or location.")},
            {"save as",N_("Save As"),N_("Saves a copy of the current document with the name and location you choose.")}, /* l10n-ignore */
            {"cancel",N_("Cancel"),N_("Closes this dialog or cancels this operation without accepting further changes.")},
            {"ok","OK",N_("Accepts the values in this dialog and closes it.")},
            {"apply",N_("Apply"),N_("Applies the current settings while keeping this dialog open.")},
            {"delete",N_("Delete"),N_("Removes the selected item. Check the selection before confirming a deletion.")},
            {"copy",N_("Copy"),N_("Copies the selection to the clipboard so that it can be pasted elsewhere.")},
            {"paste",N_("Paste"),N_("Inserts compatible data from the clipboard at the current selection.")},
            {"back",N_("Back"),N_("Returns to the previous page or location.")},
            {"help",N_("Help"),N_("Opens Help for this program or dialog.")}
        };
        if (w->kind==DU_BUTTON || w->kind==DU_TOOLBUTTON)
            for (unsigned i=0;i<sizeof(actions)/sizeof(*actions);i++) {
                char shown[48]; unsigned k=0;
                for (const char *p=_(actions[i].label);*p && k+1<sizeof(shown);p++) if (*p!='&' && *p!='.') {
                    unsigned c=(unsigned char)*p; shown[k++]=(char)(c>='A' && c<='Z' ? c+32 : c);
                }
                shown[k]=0;
                if (!strcmp(action,actions[i].name) || !strcmp(action,shown)) { help=_(actions[i].text); break; }
            }
        w->help=help;
    }
}

int du_focusable(const struct du_widget *w)
{
    return !w->hidden && !w->disabled && (w->kind == DU_EDIT || w->kind == DU_LISTVIEW ||
           w->kind == DU_TREE || w->kind == DU_BUTTON || w->kind == DU_TOOLBUTTON || (w->kind == DU_TABS && w->count) || w->kind == DU_TEXTAREA ||
           w->kind == DU_CHECKBOX || w->kind == DU_RADIO || w->kind == DU_CANVAS ||
           w->kind == DU_COMBO || w->kind == DU_TRACKBAR);
}

/* Native tab order follows the layout, even when a footer was registered first.
 * Radio groups have one position and one entry point. No allocation or cached
 * indices: pages may rebuild their controls from inside an event callback. */
static int nav_before(const struct du_widget *items, int a, int b)
{
    if (items[a].box.y != items[b].box.y) return items[a].box.y < items[b].box.y;
    if (items[a].box.x != items[b].box.x) return items[a].box.x < items[b].box.x;
    return a < b;
}
static int nav_anchor(const struct du_widget *items, unsigned count, int at)
{
    if (items[at].kind != DU_RADIO) return at;
    int first = at;
    for (unsigned i = 0; i < count; i++)
        if (items[i].kind == DU_RADIO && items[i].total == items[at].total &&
            du_focusable(&items[i]) && nav_before(items, (int)i, first)) first = (int)i;
    return first;
}
static int nav_stop(const struct du_widget *items, unsigned count, unsigned at)
{
    if (!du_focusable(&items[at]) || items[at].no_tabstop) return 0;
    if (items[at].kind != DU_RADIO) return 1;
    int chosen = (int)at;
    for (unsigned i = 0; i < count; i++) {
        if (items[i].kind == DU_RADIO && items[i].total == items[at].total &&
            du_focusable(&items[i]) && !items[i].no_tabstop) {
            if (items[i].value) { chosen = (int)i; break; }
            if (nav_before(items,(int)i,chosen)) chosen = (int)i;
        }
    }
    return chosen == (int)at;
}
int du_nav_next(const struct du_widget *items, unsigned count, int focus, int back)
{
    int next = -1, wrap = -1;
    int from = focus >= 0 && (unsigned)focus < count ? nav_anchor(items, count, focus) : -1;
    for (unsigned i = 0; i < count; i++) {
        if (!nav_stop(items, count, i)) continue;
        int at = nav_anchor(items, count, (int)i);
        if (wrap < 0 || (back ? nav_before(items, nav_anchor(items,count,wrap), at) :
                               nav_before(items, at, nav_anchor(items,count,wrap)))) wrap = (int)i;
        if (from < 0 || (back ? nav_before(items, at, from) : nav_before(items, from, at)))
            if (next < 0 || (back ? nav_before(items, nav_anchor(items,count,next), at) :
                                   nav_before(items, at, nav_anchor(items,count,next)))) next = (int)i;
    }
    return next >= 0 ? next : wrap;
}
unsigned du_mnemonic(const char *text)
{
    for (; text && *text; text++) if (*text == '&') {
        if (text[1] == '&') { text++; continue; }
        unsigned ch = (unsigned char)text[1];
        return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
    }
    return 0;
}
int du_nav_mnemonic(const struct du_widget *items, unsigned count, int focus, unsigned ch)
{
    if (ch >= 'A' && ch <= 'Z') ch += 32;
    if (!ch) return -1;
    int start = focus >= 0 && (unsigned)focus < count ? focus : -1;
    for (unsigned k = 1; k <= count; k++) {
        unsigned at = (unsigned)(start + (int)k) % count;
        const struct du_widget *w = &items[at];
        if (w->hidden || w->disabled || du_mnemonic(w->text) != ch) continue;
        if (w->kind == DU_LABEL || w->kind == DU_GROUP) {
            if (w->buddy) {
                for (unsigned j = 0; j < count; j++)
                    if (items[j].id == w->buddy && du_focusable(&items[j])) return (int)j;
                continue;
            }
            for (unsigned j = at + 1; j < count; j++) if (nav_stop(items,count,j)) return (int)j;
        } else if (du_focusable(w)) return (int)at;
    }
    return -1;
}
void du_nav_select(struct du_widget *w)
{
    if (w->kind == DU_EDIT || (w->kind == DU_COMBO && w->editable)) {
        w->anchor = 0; w->cursor = strlen(w->text);
    }
}

int du_hit(const struct du_ui *u, int x, int y)
{
    for (unsigned i = u->count; i > 0; i--) {
        const struct du_widget *w = &u->widgets[i - 1];
        if (!w->hidden && du_contains(w->box, x, y)) return (int)i - 1;
    }
    return -1;
}
void du_cursor(struct du_ui *u, unsigned shape)
{ if (shape < DESK_CURSOR_COUNT) u->cursor = shape; }
static unsigned widget_cursor(const struct du_widget *w, const struct du_ui *u)
{
    /* Windows 98 shows the ordinary arrow over a disabled control; the slashed circle is for drag and drop only. */
    if (w->disabled) return w->kind == DU_EDIT || w->kind == DU_TEXTAREA ? DESK_CURSOR_TEXT : DESK_CURSOR_ARROW;
    if (w->pointer_cursor && w->pointer_cursor < DESK_CURSOR_COUNT)
        return !w->cursor_box.w || du_contains(w->cursor_box, u->mouse_x, u->mouse_y) ? w->pointer_cursor : DESK_CURSOR_ARROW;
    if (w->kind == DU_EDIT) return DESK_CURSOR_TEXT;
    if (w->kind == DU_COMBO && w->editable && u->mouse_x < w->box.x + w->box.w - 19) return DESK_CURSOR_TEXT;
    if (w->kind == DU_TEXTAREA && w->data) {
        const struct du_textarea *ta = w->data;
        if (ta->drag == DU_TA_DRAG_SELECT) return DESK_CURSOR_TEXT;
        if (ta->drag != DU_TA_DRAG_NONE) return DESK_CURSOR_ARROW;
        struct du_rect text = w->box; text.x += 2; text.y += 2; text.w -= DU_TA_BAR + 4;
        text.h -= 4 + (ta->wrap ? 0 : DU_TA_BAR);
        if (ta->line_numbers) { text.x += 42; text.w -= 42; }
        return du_contains(text, u->mouse_x, u->mouse_y) ? DESK_CURSOR_TEXT : DESK_CURSOR_ARROW;
    }
    if (w->kind == DU_SPLITTER) return w->vertical ? DESK_CURSOR_RESIZE_EW : DESK_CURSOR_RESIZE_NS;
    return u->cursor;
}
unsigned du_cursor_at(const struct du_ui *u)
{
    if (u->whats_this) return DESK_CURSOR_HELP;
    if (!du_contains((struct du_rect){0,0,u->canvas.width,u->canvas.height},u->mouse_x,u->mouse_y) && u->capture < 0) return DESK_CURSOR_ARROW;
    if (u->dialog.kind && u->dialog_shown && !u->dialog_view && !u->dialog.modeless && !u->dialog.popup) return DESK_CURSOR_ARROW;   /* a disabled owner */
    if (du_dialog_active(u)) {
        const struct du_dialog *d = &u->dialog;
        if (d->dragging) return DESK_CURSOR_MOVE;
        for (unsigned n = d->count; n > 0; --n)
            if (!d->items[n-1].hidden && du_contains(d->items[n-1].box,u->mouse_x,u->mouse_y)) return widget_cursor(&d->items[n-1],u);
        return DESK_CURSOR_ARROW;   /* outside a modal dialog Windows only beeps and flashes it: no slashed circle */
    }
    if (u->menu >= 0 || u->popup) return DESK_CURSOR_ARROW;
    int i = u->capture >= 0 ? u->capture : du_hit(u,u->mouse_x,u->mouse_y);
    return i >= 0 && (unsigned)i < u->count ? widget_cursor(&u->widgets[i],u) : u->cursor;
}

static void caret_damage(struct du_ui *u,struct du_rect r)
{
    if(r.w<=0 || r.h<=0)return;
    if(u->dialog_view) {if(!u->dialog_dirty)u->dialog_dirty=2;}
    else {
        int dialog_dirty=u->dialog_dirty,popup_dirty=u->popup_dirty;
        du_invalidate(u,r);
        u->dialog_dirty=dialog_dirty;u->popup_dirty=popup_dirty;
    }
}
void du_caret_restart(struct du_ui *u)
{
    if (!u->input_caret_on) {
        int view=u->dialog_shown && u->dialog_focused ? du_view_enter(u) : 0;
        caret_damage(u,du_active_text_caret(u));
        du_view_leave(u,view);
    }
    u->input_caret_on=1;u->input_caret_deadline=u->now ? du_caret_after(u->now,u->input_blink_ms) : 0;
}

void du_focus(struct du_ui *u, int id)
{
    for (unsigned i = 0; i < u->count; i++) if (u->widgets[i].id == id) {
        du_caret_restart(u);
        if (u->focus != (int)i) { if (u->focus>=0) du_invalidate(u,u->widgets[u->focus].box); u->focus=(int)i; du_invalidate(u,u->widgets[i].box); }
        return;
    }
}

int du_focused(const struct du_ui *u)
{ return u->focus >= 0 && (unsigned)u->focus < u->count ? u->widgets[u->focus].id : 0; }

void du_release(struct du_ui *u)
{
    memset(u->keys, 0, sizeof(u->keys));
    u->modifiers = 0;
    du_pointer_release(u);
}

void du_pointer_release(struct du_ui *u)
{
    u->input_dead=0;
    du_tip_hide(u); du_help_tip_hide(u); u->whats_this = 0;
    u->buttons = 0; u->menu_armed = 0;
    if (u->capture >= 0 && (unsigned)u->capture < u->count) {
        struct du_widget *w = &u->widgets[u->capture];
        if (w->kind == DU_CANVAS) du_post(u, DU_EV_POINTER, w->id, DU_POINTER_CANCEL);
        if (w->band) { w->band = 0; du_emit(u, (struct du_event){.type = DU_EV_MARQUEE, .id = w->id, .index = 2}); }
        w->pressed = 0; w->drag = 0; w->file_drag_pending = 0;
    }
    du_timer_stop(u, DU_TIMER_BAND);
    for (unsigned i = 0; i < u->count; i++) {
        struct du_widget *w = &u->widgets[i];
        w->selection.ns = 0;
        if (w->kind == DU_TEXTAREA && w->data) { du_ta_mouse_up(w->data); ((struct du_textarea *)w->data)->selection.ns = 0; }
    }
    for (unsigned i = 0; i < u->dialog.count; i++) {
        struct du_widget *w = &u->dialog.items[i]; w->pressed = 0; w->drag = 0; w->selection.ns = 0;
        if (w->kind == DU_TEXTAREA && w->data) du_ta_mouse_up(w->data);
    }
    u->dialog.dragging = 0;
    /* G16: an open list, a tooltip and a held repeat do not survive losing the pointer. */
    if (u->combo_open) du_combo_drop(u,u->combo_open,0);
    du_tip_hide(u);
    du_timer_stop(u,DU_TIMER_REPEAT);
    if (u->repeat.w) { u->repeat.w->pressed=0; u->repeat.w->drag=0; u->repeat.w=NULL; }
    if (u->capture>=0 && (unsigned)u->capture<u->count) du_invalidate(u,u->widgets[u->capture].box);
    u->capture=-1;
    if (u->dialog.kind) du_invalidate(u,u->dialog.box);
    if (u->focus>=0 && (unsigned)u->focus<u->count) du_invalidate(u,u->widgets[u->focus].box);
}

void du_window_focus(struct du_ui *u, int focused)
{
    if (!focused) { du_pointer_release(u); du_menu_close(u); }
    if (u->focused_window != focused) {
        u->focused_window = focused;
        du_caret_restart(u);
        du_post(u, DU_EV_FOCUS, 0, focused);
    }
    if (u->focus>=0 && (unsigned)u->focus<u->count) du_invalidate(u,u->widgets[u->focus].box);
    if (u->dialog.kind) du_invalidate(u,u->dialog.box);
}

unsigned du_key_char(const struct du_ui *u, unsigned code)
{
    if(u->input_text_ready)return u->input_text_count ? u->input_text[0] : 0;
    if ((u->modifiers&(DU_CTRL|DU_ALT)) && !u->keys[DU_KEY_RALT])return 0;
    return ciuki_input_char((int)u->input_layout,code,
        (u->modifiers&DU_SHIFT ? CIUKI_KEYMAP_SHIFT : 0) |
        (u->keys[0x138] ? CIUKI_KEYMAP_ALTGR : 0) | (u->caps ? CIUKI_KEYMAP_CAPS : 0));
}

/* ---- timers ---- */
int du_timer_start(struct du_ui *u, int id, uint64_t interval, int repeat)
{
    if (!interval || UINT64_MAX - u->now < interval) return -1;
    int slot = -1;
    for (int i = 0; i < DU_TIMERS; i++) {
        if (u->timers[i].active && u->timers[i].id == id) { slot = i; break; }
        if (!u->timers[i].active && slot < 0) slot = i;
    }
    if (slot < 0) return -1;
    u->timers[slot] = (struct du_timer){u->now + interval, interval, id, 1, repeat};
    return 0;
}

void du_timer_stop(struct du_ui *u, int id)
{ for (int i = 0; i < DU_TIMERS; i++) if (u->timers[i].id == id) u->timers[i].active = 0; }

static struct du_rect ta_caret(struct du_widget *w);
static struct du_rect caret_rect(struct du_ui *,int);
void du_tick(struct du_ui *u, uint64_t now)
{
    du_dialog_unpark(u);   /* fx-nestdlg round 2: a refused dialog's scratch ends here */
    if (now > u->now) u->now = now;
    if(u->menu_opened && (u->menu>=0 || u->popup) && u->now>=u->menu_opened) {
        unsigned step=(unsigned)((u->now-u->menu_opened)/20000000ull+1);
        if(step>6) step=6;
        if(step!=u->menu_animation_step) {
            /* fx-deskmotion: only the rows this step unrolls (each pixel drawn once), never
             * the whole canvas six times; the last step adds the drop-down's shadow. */
            struct du_rect box;
            if(du_menu_reveal_box(u,&box)) {
                int from=box.y+(int)u->menu_animation_step*box.h/6, to=box.y+(int)step*box.h/6;
                if(step==6) { box.x-=8; box.w+=16; to=box.y+box.h+8; }
                if(to>from) du_invalidate(u,(struct du_rect){box.x,from,box.w,to-from});
            }
            u->menu_animation_step=step;
        }
        if(step==6) u->menu_opened=0;
    }
    int caret_view=u->dialog_shown && u->dialog_focused ? du_view_enter(u) : 0;
    struct du_rect caret=du_active_text_caret(u);
    if (du_caret_step(u->now,u->input_blink_ms,caret.w>0 && caret.h>0,
                      &u->input_caret_on,&u->input_caret_deadline))
        caret_damage(u,caret);
    du_view_leave(u,caret_view);
    if (u->service) u->service(u,u->user);
    du_dialog_tick(u);
    du_tip_tick(u);
    for (int i = 0; i < DU_TIMERS; i++) {
        struct du_timer *t = &u->timers[i];
        if (!t->active || u->now < t->deadline) continue;
        int id = t->id;
        if (t->repeat) t->deadline = UINT64_MAX - u->now < t->interval ? UINT64_MAX : u->now + t->interval;
        else t->active = 0;
        if (id == DU_TIMER_REPEAT) { du_repeat_tick(u); continue; }
        if (id == DU_TIMER_BAND) {
            if (u->capture >= 0 && (unsigned)u->capture < u->count && u->widgets[u->capture].kind == DU_LISTVIEW)
                du_list_band_tick(u, &u->widgets[u->capture]);
            else t->active = 0;
            continue;
        }
        du_emit(u, (struct du_event){.type = DU_EV_TICK, .id = id});
    }
}

uint64_t du_next_deadline(const struct du_ui *u)
{
    uint64_t next = du_dialog_deadline(u), tip = du_tip_deadline(u);
    if (tip < next) next = tip;
    /* Logical geometry may fit a textarea; no phase or focus is changed. */
    struct du_rect caret=caret_rect((struct du_ui *)u,1);
    uint64_t blink=u->input_caret_deadline ? u->input_caret_deadline : u->now;
    if (u->input_blink_ms && caret.w>0 && caret.h>0 && blink<next) next=blink;
    for (int i = 0; i < DU_TIMERS; i++) if (u->timers[i].active && u->timers[i].deadline < next) next = u->timers[i].deadline;
    return next;
}

/* ---- edit ---- */
static size_t sel_lo(const struct du_widget *w) { return w->cursor < w->anchor ? w->cursor : w->anchor; }
static size_t sel_hi(const struct du_widget *w) { return w->cursor > w->anchor ? w->cursor : w->anchor; }

void du_edit_insert(struct du_widget *w, const char *s)
{
    size_t a = sel_lo(w), b = sel_hi(w), len = strlen(w->text), n = 0;
    while (s[n] && s[n] != '\n' && s[n] != '\r') n++;
    size_t limit=w->text_limit && w->text_limit<sizeof(w->text) ? w->text_limit : sizeof(w->text);
    if (len - (b - a) + n >= limit) return;
    memmove(w->text + a + n, w->text + b, len - b + 1);
    memcpy(w->text + a, s, n);
    w->cursor = w->anchor = a + n;
    if(w->text[w->cursor] && w->cursor) {
        size_t start=du_utf8_prev(w->text,w->cursor);
        size_t end=du_utf8_next(w->text,start);
        if(end>w->cursor) w->cursor=w->anchor=end;
    }
}

/* fx-renameedit round 2: a one-line label editor starts one pixel left of its label (du_label_edit_fit) and its
 * text three pixels inside the frame, where the label's own text was (draw_label: label + 2). */
static int text_x(const struct du_widget *w)
{ return w->box.x + (w->kind == DU_EDIT && w->wrap == DU_EDIT_LABEL ? 3 : 5) + (w->icon ? 20 : 0); }
/* fx-renameedit: a label editor draws in its label's own font when the owner set one (du_label_edit_font: big is
 * the font + 1, line the line pitch, lo the first line's capital top below the box's top; 0: the defaults). Every
 * other edit uses the toolkit UI font. */
static int edit_font(const struct du_widget *w)
{ return w->kind == DU_EDIT && w->wrap && w->big > 0 ? w->big - 1 : desk_theme->font_ui; }
static int edit_cap(const struct du_widget *w)
{ int f = edit_font(w); return f == desk_theme->font_ui ? DU_GLYPH_H : desk_font_cap(f); }
static size_t char_at(const char *s, size_t chars)
{ size_t at = 0; for (size_t n = 0; n < chars && s[at]; n++) at = du_utf8_next(s, at); return at; }

void du_edit_press(struct du_widget *w, int x, int extend)
{
    /* The character boundary nearest to x, from the scrolled first character. */
    int font = edit_font(w), pen = text_x(w);
    size_t at = char_at(w->text, w->offset);
    while (w->text[at]) {
        size_t used; int adv=desk_text_cluster_advance(font,w->text+at,&used);
        if (x < pen + adv / 2) break;
        pen += adv; at += used;
    }
    if (x < text_x(w) && w->offset) at = char_at(w->text, w->offset - 1);
    w->cursor = at;
    if (!extend) w->anchor = at;
}

static size_t le_key(struct du_widget *, unsigned code);
static int edit_word_class(unsigned char ch)
{
    if (ch==' ' || ch=='\t' || ch=='\r' || ch=='\n') return 0;
    return ch>=128 || (ch>='a' && ch<='z') || (ch>='A' && ch<='Z') ||
        (ch>='0' && ch<='9') || ch=='_' ? 1 : 2;
}
int du_edit_key(struct du_ui *u, struct du_widget *w, unsigned code)
{
    if (w->disabled) return 0;
    if (w->hotkey_capture) return du_hotkey_key(u,w,code);
    if (w->edit_up_down && (code==DU_KEY_UP || code==DU_KEY_DOWN)) return 0;
    w->selection.ns = 0;
    if (du_updown_buddy_key(u, w, code)) return 1;
    size_t len = strlen(w->text);
    int shift = (u->modifiers & DU_SHIFT) != 0, ctrl = (u->modifiers & DU_CTRL) != 0;
    unsigned ch = du_key_char(u, code);
    /* EM_UNDO: Ctrl+Z and Alt+Backspace; a second undo redoes. */
    if ((ctrl && !(u->modifiers & DU_ALT) && code == 0x2c) || ((u->modifiers & DU_ALT) && code == DU_KEY_BACKSPACE))
    { u->undo.w=NULL; if(!w->secret)du_edit_undo(u, w); return 1; }
    /* The state before an edit is kept for undo; typing and deleting runs count as one step. */
    char before[DU_TEXT_MAX]; size_t before_cursor = w->cursor, before_anchor = w->anchor; int kind = 0;
    if (ch) kind = 1;
    else if (code == DU_KEY_BACKSPACE || code == DU_KEY_DELETE) kind = 3;
    else if (ctrl && (code == 0x2d || code == 0x2f)) kind = 2;
    if (kind && !w->secret) snprintf(before, sizeof(before), "%s", w->text);
    if (ch) {
        unsigned count=u->input_text_ready ? u->input_text_count : 1;
        for(unsigned k=0;k<count;k++) {char text[5];ciuki_input_utf8(u->input_text_ready ? u->input_text[k] : ch,text);du_edit_insert(w,text);}
    }
    else if (ctrl && !(u->modifiers & DU_ALT) && code == 0x1e) { w->anchor = 0; w->cursor = len; }
    else if (ctrl && (code == 0x2e || code == 0x2d)) {
        size_t a = sel_lo(w), b = sel_hi(w);
        if (b > a && !w->secret) {
            char copy[DU_TEXT_MAX]; memcpy(copy, w->text + a, b - a); copy[b - a] = 0;
            if (!du_clipboard_set_n(copy, b - a) && code == 0x2d) du_edit_insert(w, "");
        }
    } else if (ctrl && code == 0x2f) {
        const char *text=du_clipboard_get();
        if(du_clipboard_paste_ready())du_edit_insert(w,text);
    }
    else if (code == DU_KEY_LEFT || code == DU_KEY_RIGHT) {
        if (ctrl) {
            size_t at=w->cursor;
            if (code==DU_KEY_LEFT) {
                while (at && !edit_word_class((unsigned char)w->text[du_utf8_prev(w->text,at)])) at=du_utf8_prev(w->text,at);
                int cls=at ? edit_word_class((unsigned char)w->text[du_utf8_prev(w->text,at)]) : 0;
                while (at && edit_word_class((unsigned char)w->text[du_utf8_prev(w->text,at)])==cls) at=du_utf8_prev(w->text,at);
            } else {
                int cls=at<len ? edit_word_class((unsigned char)w->text[at]) : 0;
                if (cls) while (at<len && edit_word_class((unsigned char)w->text[at])==cls) at=du_utf8_next(w->text,at);
                while (at<len && !edit_word_class((unsigned char)w->text[at])) at=du_utf8_next(w->text,at);
            }
            w->cursor=at;
        }
        else if (!shift && w->cursor != w->anchor) w->cursor = code == DU_KEY_LEFT ? sel_lo(w) : sel_hi(w);
        else w->cursor = code == DU_KEY_LEFT ? du_utf8_prev(w->text, w->cursor) : du_utf8_next(w->text, w->cursor);
        if (!shift) w->anchor = w->cursor;
    } else if (w->wrap == DU_EDIT_LABEL_WRAP && w->kind == DU_EDIT && !ctrl &&
               (code == DU_KEY_HOME || code == DU_KEY_END || code == DU_KEY_UP || code == DU_KEY_DOWN)) {
        w->cursor = le_key(w, code);   /* fx-renameedit: a wrapped label moves by line, as a multi-line edit */
        if (!shift) w->anchor = w->cursor;
    } else if (code == DU_KEY_HOME || code == DU_KEY_END || code == DU_KEY_UP || code == DU_KEY_DOWN) {
        w->cursor = code == DU_KEY_HOME || code == DU_KEY_UP ? 0 : len;
        if (!shift) w->anchor = w->cursor;
    } else if (code == DU_KEY_BACKSPACE || code == DU_KEY_DELETE) {
        if (w->cursor == w->anchor)
            w->anchor = code == DU_KEY_BACKSPACE ? du_utf8_prev(w->text, w->cursor) : du_utf8_next(w->text, w->cursor);
        du_edit_insert(w, "");
    } else if (code == DU_KEY_ENTER) { du_post(u, DU_EV_COMMIT, w->id, 0); return 1; }
    else if (code == DU_KEY_ESC) { du_post(u, DU_EV_CANCEL, w->id, 0); return 1; }
    else return 0;
    if (!kind) u->undo.w=NULL;
    if (kind && !w->secret && strcmp(before, w->text)) du_undo_note(u, w, before, before_cursor, before_anchor, kind);
    if (ch || code == DU_KEY_BACKSPACE || code == DU_KEY_DELETE || (ctrl && (code == 0x2d || code == 0x2f)))
        du_post(u, DU_EV_CHANGE, w->id, 0);
    du_invalidate(u,w->box);
    return 1;
}

/* The popup owns no text: commands reuse the editor's undo/clipboard paths. */
int du_text_menu(struct du_ui *u, struct du_widget *w, int keyboard, int x, int y)
{
    if (!w || w->disabled || w->hidden || w->hotkey_capture || (w->kind!=DU_EDIT && w->kind!=DU_TEXTAREA && !(w->kind==DU_COMBO && w->editable))) return 0;
    struct du_textarea *ta=w->kind==DU_TEXTAREA ? w->data : NULL;
    if (w->kind==DU_TEXTAREA && !ta) return 0;
    if (keyboard) {
        if (ta) { du_ta_fit(ta,w->box); struct du_rect r=du_ta_caret(ta,w->box); x=r.x; y=r.y+r.h; }
        else {
            size_t start=char_at(w->text,w->offset),end=w->cursor;
            x=text_x(w);
            for (size_t at=start;at<end && w->text[at];) {
                size_t used; x+=desk_text_cluster_advance(edit_font(w),w->text+at,&used); at+=used;
            }
            if (x>w->box.x+w->box.w-4) x=w->box.x+w->box.w-4;
            y=w->box.y+(w->box.h+DU_GLYPH_H)/2;
        }
    }
    /* Applications with an existing edit menu retain their commands and
     * accelerator labels; the toolkit supplies the standard default. */
    du_emit(u,(struct du_event){.type=DU_EV_CONTEXT,.id=w->id,.index=-1,.x=x,.y=y,.keyboard=keyboard});
    if (u->popup || u->menu>=0) return 1;
    int selected=ta ? du_ta_has_selection(ta) : w->cursor!=w->anchor;
    int readonly=ta && ta->readonly;
    int undo=ta ? du_ta_can_undo(ta) : w->edit_undo.kind!=0;
    static const char *const labels[]={NC_("menu:edit","&Undo"),NC_("menu:edit","Cu&t"),NC_("menu:edit","&Copy"),NC_("menu:edit","&Paste"),
                                       NC_("menu:edit","&Delete"),NC_("menu:edit","Select &All")};
    int available=du_clip_available ? du_clip_available(13) : -ENOSYS;
    int paste=available>=0 ? available>0 : du_clipboard_get()[0]!=0;
    int enabled[]={undo && !readonly && !w->secret,selected && !readonly && !w->secret,selected && !w->secret,
                   !readonly && paste,selected && !readonly,
                   ta ? ta->len!=0 : w->text[0]!=0};
    for (unsigned i=0;i<6;i++) u->text_menu[i]=(struct du_menu_item){.label=C_("menu:edit",labels[i]),.id=(int)i,
        .flags=enabled[i] ? 0 : DU_ITEM_DISABLED};
    u->text_menu_owner=w;
    du_popup(u,u->text_menu,6,x,y,w->id);
    u->menu_keyboard=keyboard;
    return 1;
}
void du_text_menu_command(struct du_ui *u, unsigned command)
{
    struct du_widget *w=u->text_menu_owner;
    u->text_menu_owner=NULL;
    if (!w || command>=6 || (u->text_menu[command].flags&DU_ITEM_DISABLED)) return;
    static const unsigned keys[]={0x2c,0x2d,0x2e,0x2f,DU_KEY_DELETE,0x1e};
    unsigned saved=u->modifiers; int ready=u->input_text_ready;
    u->modifiers=command==4 ? 0 : DU_CTRL; u->input_text_ready=0;
    if (du_dialog_active(u)) du_dialog_key(u,keys[command]);
    else du_widget_key(u,w,keys[command]);
    u->modifiers=saved; u->input_text_ready=ready;
    if (du_dialog_active(u)) du_invalidate(u,u->dialog.box);
}

static int draw_caret_visible=1;
/* ---- fx-renameedit: the in-place label editor ----
 * comctl32's label edit (Wine dlls/comctl32/listview.c LISTVIEW_EditLabelT,
 * LISTVIEW_Command EN_UPDATE): an opaque edit with a 1 px frame (WS_BORDER)
 * over the label, its text width plus two wide characters, resized on every
 * change. The wrapped form is the icon view's: the label's line breaks,
 * every line centred, growing downward. Its offset is the first shown line. */
#define LE_LINES 48
#define LE_INSET 3    /* frame and gap on each side */
#define LE_CARET 2    /* room for the caret after the widest line */
static int le_pitch(const struct du_widget *w)
{
    if (w->line > 0) return w->line;
    int p = DU_ROW - 4, cap = edit_cap(w);
    return p > cap + 2 ? p : cap + 2;
}
static size_t le_cells(const char *s, size_t from, size_t to)
{ size_t n = 0; for (size_t i = from; i < to && s[i]; i = du_utf8_next(s, i)) n++; return n; }
static int le_width(const struct du_widget *w, size_t from, size_t to)
{
    const char *s = w->text;
    while (to > from && s[to - 1] == ' ') to--;   /* a line's breaking spaces take no width */
    return desk_text_measure_n(edit_font(w), s + from, le_cells(s, from, to));
}
/* starts[0..n) begin the lines of the text broken at room pixels, starts[n] is the end. */
static unsigned le_break(const struct du_widget *w, int room, size_t *starts)
{
    const char *s = w->text;
    size_t len = strlen(s), at = 0; unsigned n = 0;
    starts[n++] = 0;
    while (at < len && n < LE_LINES) {
        size_t take = du_label_wrap_line(edit_font(w), s + at, room > 1 ? room : 1);
        size_t next = take ? at + take : du_utf8_next(s, at);
        while (s[next] == ' ') next++;
        if (next >= len) break;
        starts[n++] = next; at = next;
    }
    starts[n] = len;
    return n;
}
static int le_room(const struct du_widget *w) { int r = w->box.w - 2 * LE_INSET - LE_CARET; return r > 1 ? r : 1; }
/* The first line's top below the box's top: 2 (frame and gap), or where the label's own capital top puts it. */
static int le_top(const struct du_widget *w)
{ int t = w->lo > 0 ? w->lo - (le_pitch(w) - edit_cap(w)) / 2 : 2; return t > 1 ? t : 1; }
static int le_rows(const struct du_widget *w) { int r = (w->box.h - le_top(w) - 2) / le_pitch(w); return r > 0 ? r : 1; }
static unsigned le_line_of(const size_t *starts, unsigned n, size_t at)
{ unsigned i = 0; while (i + 1 < n && starts[i + 1] <= at) i++; return i; }
static int le_line_x(const struct du_widget *w, const size_t *starts, unsigned i)
{ return w->box.x + (w->box.w - le_width(w, starts[i], starts[i + 1])) / 2; }
static int le_line_y(const struct du_widget *w, unsigned i) { return w->box.y + le_top(w) + ((int)i - (int)w->offset) * le_pitch(w); }
/* The capital top of line i's text, centred in the line (at the label's own place when the owner gave it). */
static int le_text_y(const struct du_widget *w, unsigned i) { return le_line_y(w, i) + (le_pitch(w) - edit_cap(w)) / 2; }
/* The caret's line stays in view. */
static void le_scroll(struct du_widget *w, const size_t *starts, unsigned n)
{
    unsigned rows = (unsigned)le_rows(w), line = le_line_of(starts, n, w->cursor);
    if (w->offset > line) w->offset = line;
    if (line >= w->offset + rows) w->offset = line - rows + 1;
    if (w->offset + rows > n) w->offset = n > rows ? n - rows : 0;
}
/* The byte boundary of line i nearest to x; a line that wraps ends before its last character. */
static size_t le_hit(const struct du_widget *w, const size_t *starts, unsigned n, unsigned i, int x)
{
    int font = edit_font(w), pen = le_line_x(w, starts, i);
    size_t at = starts[i], end = i + 1 < n ? du_utf8_prev(w->text, starts[i + 1]) : starts[i + 1];
    while (at < end) {
        size_t used; int adv = desk_text_cluster_advance(font, w->text + at, &used);
        if (!used || x < pen + adv / 2) break;
        pen += adv; at += used;
    }
    return at;
}
static size_t le_key(struct du_widget *w, unsigned code)
{
    size_t starts[LE_LINES + 1]; unsigned n = le_break(w, le_room(w), starts), i = le_line_of(starts, n, w->cursor);
    if (code == DU_KEY_HOME) return starts[i];
    if (code == DU_KEY_END) return i + 1 < n ? du_utf8_prev(w->text, starts[i + 1]) : starts[n];
    if ((code == DU_KEY_UP && !i) || (code == DU_KEY_DOWN && i + 1 >= n)) return w->cursor;
    int x = le_line_x(w, starts, i) + desk_text_measure_n(edit_font(w), w->text + starts[i], le_cells(w->text, starts[i], w->cursor));
    return le_hit(w, starts, n, code == DU_KEY_UP ? i - 1 : i + 1, x);
}
static struct du_rect le_caret(struct du_widget *w)
{
    size_t starts[LE_LINES + 1]; unsigned n = le_break(w, le_room(w), starts);
    le_scroll(w, starts, n);
    unsigned i = le_line_of(starts, n, w->cursor);
    int x = le_line_x(w, starts, i) + desk_text_measure_n(edit_font(w), w->text + starts[i], le_cells(w->text, starts[i], w->cursor)) - 1;
    struct du_rect r = {x, le_line_y(w, i), 1, le_pitch(w)};
    return du_intersection(r, (struct du_rect){w->box.x + 2, w->box.y + 2, w->box.w - 4, w->box.h - 4});
}
void du_edit_press_at(struct du_widget *w, int x, int y, int extend)
{
    if (w->kind != DU_EDIT || w->wrap != DU_EDIT_LABEL_WRAP) { du_edit_press(w, x, extend); return; }
    size_t starts[LE_LINES + 1]; unsigned n = le_break(w, le_room(w), starts);
    le_scroll(w, starts, n);
    int dy = y - (w->box.y + le_top(w)), line = (int)w->offset + (dy < 0 ? -1 : dy / le_pitch(w));
    if (line < 0) line = 0;
    if (line >= (int)n) line = (int)n - 1;
    w->cursor = le_hit(w, starts, n, (unsigned)line, x);
    if (!extend) w->anchor = w->cursor;
}
struct du_rect du_label_edit_fit(struct du_widget *w, struct du_rect label, int wrap_width, struct du_rect area)
{
    struct du_rect old = w->box, b;
    int mode = wrap_width > 0 ? DU_EDIT_LABEL_WRAP : DU_EDIT_LABEL;
    if (w->wrap != mode) w->offset = 0;
    w->wrap = (uint8_t)mode;   /* first: the label font applies to a label editor only */
    int font = edit_font(w), wide = desk_text_measure(font, "W"), pitch = le_pitch(w);
    if (wide < 4) wide = 4;
    if (mode == DU_EDIT_LABEL_WRAP) {
        int room = wrap_width;
        if (area.w > 0 && room > area.w - 2 * LE_INSET - LE_CARET) room = area.w - 2 * LE_INSET - LE_CARET;
        if (room < wide) room = wide;
        size_t starts[LE_LINES + 1]; unsigned n = le_break(w, room, starts);
        int widest = wide;   /* an empty or one-letter name keeps room for the caret */
        for (unsigned i = 0; i < n; i++) { int lw = le_width(w, starts[i], starts[i + 1]); if (lw > widest) widest = lw; }
        if (widest > room) widest = room;
        b.w = widest + 2 * LE_INSET + LE_CARET; b.h = le_top(w) + (int)n * pitch + 2;
        /* The label's width parity: every centred line then starts on the label's own pixel column. */
        if ((b.w ^ label.w) & 1) b.w++;
        b.x = label.x + (label.w - b.w) / 2; b.y = label.y - 1;
    } else {
        /* One pixel left of the label rectangle: the frame starts just past the item's icon (Wine's left - 2
         * would cross the icon of a tree or a small-icon row by a pixel); the text keeps text_x's inset. */
        b.x = label.x - 1; b.w = desk_text_measure(font, w->text) + 2 * wide;
        b.h = pitch + 6; if (b.h < label.h + 2) b.h = label.h + 2;
        b.y = label.y + label.h / 2 - b.h / 2;
    }
    if (area.w > 0 && area.h > 0) {
        int right = area.x + area.w, bottom = area.y + area.h;
        if (b.x + b.w > right) {
            if (mode == DU_EDIT_LABEL_WRAP) b.x = right - b.w;
            else { b.w = right - b.x; if (b.w < 2 * wide) { b.w = 2 * wide; b.x = right - b.w; } }
        }
        if (b.x < area.x) b.x = area.x;
        if (b.x + b.w > right) b.w = right - b.x;
        if (b.y + b.h > bottom) b.y = bottom - b.h;
        if (b.y < area.y) b.y = area.y;
        if (b.y + b.h > bottom) b.h = bottom - b.y;
    }
    w->box = b;
    if (old.w <= 0 || old.h <= 0) return b;
    int x0 = old.x < b.x ? old.x : b.x, y0 = old.y < b.y ? old.y : b.y;
    int x1 = old.x + old.w > b.x + b.w ? old.x + old.w : b.x + b.w, y1 = old.y + old.h > b.y + b.h ? old.y + old.h : b.y + b.h;
    return (struct du_rect){x0, y0, x1 - x0, y1 - y0};
}
void du_label_edit_font(struct du_widget *w, int font, int pitch, int text_top)
{
    if (!w) return;
    w->big = font >= 0 ? font + 1 : 0; w->line = pitch > 0 ? pitch : 0; w->lo = text_top > 0 ? text_top : 0;
}
size_t du_label_edit_base(const char *name, int folder)
{
    const char *dot = folder ? NULL : strrchr(name, '.');
    return dot && dot != name && dot[1] ? (size_t)(dot - name) : strlen(name);
}
static void draw_edit_wrapped(struct du_canvas *c, struct du_widget *w, int focused)
{
    struct du_rect b = w->box;
    int pitch = le_pitch(w), font = edit_font(w);
    du_fill(c, b, DU_WINDOW); du_outline(c, b, DU_INK);
    size_t starts[LE_LINES + 1]; unsigned n = le_break(w, le_room(w), starts);
    le_scroll(w, starts, n);
    struct du_rect old = c->clip;   /* a pixel of ground inside the frame: a full-pitch selection or caret stops there */
    c->clip = du_intersection(old, (struct du_rect){b.x + 2, b.y + 2, b.w - 4, b.h - 4});
    size_t lo = sel_lo(w), hi = sel_hi(w);
    uint32_t ink = w->disabled ? DU_GRAY : DU_INK;
    for (unsigned i = (unsigned)w->offset; i < n; i++) {
        int top = le_line_y(w, i);
        if (top >= b.y + b.h - 1) break;
        size_t a = starts[i], e = starts[i + 1], cells = le_cells(w->text, a, e);
        int x = le_line_x(w, starts, i), ty = le_text_y(w, i);
        du_text_font_n(c, font, x, ty, w->text + a, cells, ink);
        size_t s0 = lo > a ? lo : a, s1 = hi < e ? hi : e;
        if (focused && s1 > s0) {
            int x0 = x + desk_text_measure_n(font, w->text + a, le_cells(w->text, a, s0));
            int x1 = x + desk_text_measure_n(font, w->text + a, le_cells(w->text, a, s1));
            struct du_rect r = {x0, top, x1 - x0, pitch};
            du_fill(c, r, DU_SELECT);
            struct du_rect keep = c->clip; c->clip = du_intersection(keep, r);
            du_text_font_n(c, font, x, ty, w->text + a, cells, DU_SELECT_INK);
            c->clip = keep;
        }
    }
    c->clip = old;
    if (focused && draw_caret_visible && w->cursor == w->anchor) { struct du_rect r = le_caret(w); if (r.w > 0 && r.h > 0) du_fill(c, du_intersection(r, old), DU_INK); }
}
static void draw_edit_visible(struct du_canvas *c, struct du_widget *w, int focused)
{
    struct du_rect b = w->box;
    int font = edit_font(w), cap = edit_cap(w), label = w->kind == DU_EDIT && w->wrap;
    if (label && w->wrap == DU_EDIT_LABEL_WRAP) { draw_edit_wrapped(c, w, focused); return; }
    if (label) { du_fill(c, b, DU_WINDOW); du_outline(c, b, DU_INK); }   /* fx-renameedit: the label editor's WS_BORDER */
    else if (w->def) { du_fill(c, b, DU_WINDOW); du_outline(c, b, DU_DARK); }
    else du_well(c, b, w->disabled ? DU_FACE : DU_WINDOW);
    if (focused && !w->def && !label && desk_theme->focus_style == DESK_FOCUS_RING) du_focus_ring(c, b);
    struct du_rect old = c->clip;
    c->clip = du_intersection(old, (struct du_rect){b.x + 2, b.y + 2, b.w - 4, b.h - 4});
    if (w->icon) du_icon_blit(c, b.x + 4, b.y + (b.h - 16) / 2, w->icon, 16, DU_ICON_NORMAL);
    int x = text_x(w), y = b.y + (b.h - cap) / 2, room = b.x + b.w - 4 - x;
    if (room < 4) room = 4;
    size_t cursor_chars = 0, chars = du_cells(w->text);
    for (size_t i = 0; i < w->cursor && w->text[i]; i = du_utf8_next(w->text, i)) cursor_chars++;
    if (cursor_chars < w->offset) w->offset = cursor_chars;
    while (w->offset < cursor_chars &&
           desk_text_measure_n(font, w->text + char_at(w->text, w->offset), cursor_chars - w->offset) > room - 1) w->offset++;
    /* fx-renameedit round 2: a label editor scrolls back once the text before the caret fits again (a shortened
     * name never leaves the box empty but for the caret). */
    while (label && w->offset > 0 &&
           desk_text_measure_n(font, w->text + char_at(w->text, w->offset - 1), chars - (w->offset - 1)) <= room - 1) w->offset--;
    if (w->offset > chars) w->offset = chars;
    size_t start = char_at(w->text, w->offset);
    size_t lo = 0, hi = 0, cells = 0;
    for (size_t i = 0; w->text[i]; i = du_utf8_next(w->text, i), cells++) {
        if (i == sel_lo(w)) lo = cells;
        if (i == sel_hi(w)) hi = cells;
    }
    if (sel_lo(w) >= strlen(w->text)) lo = cells;
    if (sel_hi(w) >= strlen(w->text)) hi = cells;
    uint32_t ink = w->disabled ? DU_GRAY : DU_INK;
    du_text_font_n(c, font, x, y, w->text + start, (size_t)-1, ink);
    if (focused && hi > lo) {
        size_t a = lo > w->offset ? lo : w->offset;
        if (hi > a) {
            int x0 = x + desk_text_measure_n(font, w->text + start, a - w->offset);
            int x1 = x + desk_text_measure_n(font, w->text + start, hi - w->offset);
            struct du_rect r = {x0, y - 3, x1 - x0, cap + 6};
            du_fill(c, r, DU_SELECT);
            struct du_rect keep = c->clip; c->clip = du_intersection(keep, r);
            du_text_font_n(c, font, x, y, w->text + start, (size_t)-1, DU_SELECT_INK);
            c->clip = keep;
        }
    }
    if (focused && draw_caret_visible && w->cursor == w->anchor) du_vline(c, x + desk_text_measure_n(font, w->text + start, cursor_chars - w->offset) - 1, y - 3, cap + 6, DU_INK);
    c->clip = old;
}
void du_draw_edit(struct du_canvas *c, struct du_widget *w, int focused)
{
    if(!w->secret) { draw_edit_visible(c,w,focused);return; }
    struct du_widget masked=*w;size_t n=du_cells(w->text);
    masked.cursor=masked.anchor=0;
    for(size_t i=0;w->text[i];i=du_utf8_next(w->text,i)) { if(i<w->cursor)masked.cursor++;if(i<w->anchor)masked.anchor++; }
    memset(masked.text,'*',n);masked.text[n]=0;
    draw_edit_visible(c,&masked,focused);w->offset=masked.offset;
    volatile unsigned char *p=(void *)&masked;for(size_t i=0;i<sizeof(masked);i++)p[i]=0;
}

/* ---- buttons, status, progress, scrollbars ---- */
/* Shared by native edits and application-owned masked edit canvases. */
struct du_rect du_edit_caret(struct du_widget *w)
{
    if ((w->kind!=DU_EDIT && !(w->kind==DU_COMBO && w->editable)) || w->cursor!=w->anchor) return (struct du_rect){0};
    if (w->kind==DU_EDIT && w->wrap==DU_EDIT_LABEL_WRAP) return le_caret(w);
    size_t chars=0,start=char_at(w->text,w->offset);
    for (size_t p=start;p<w->cursor && w->text[p];p=du_utf8_next(w->text,p)) chars++;
    char stars[DU_TEXT_MAX];const char *shown=w->text+start;
    if(w->secret) {memset(stars,'*',chars);stars[chars]=0;shown=stars;}
    int x=text_x(w)+desk_text_measure_n(edit_font(w),shown,chars)-1, cap=edit_cap(w);
    int y=w->box.y+(w->box.h-cap)/2-3;
    return du_intersection((struct du_rect){w->box.x+2,w->box.y+2,w->box.w-4-(w->kind==DU_COMBO ? 17 : 0),w->box.h-4},
        (struct du_rect){x,y,1,cap+6});
}

/* Logical active caret, independent of blink and paint suppression. */
static struct du_rect caret_rect(struct du_ui *u,int owned)
{
    struct du_rect hidden={0};
    int owned_view=owned && u->dialog_shown && u->dialog_focused;
    int dialog=du_dialog_active(u) || (owned_view && u->dialog.kind);
    int focused=owned_view && !u->dialog_view ? u->dialog_focused : u->focused_window;
    if (!focused || u->menu>=0 || u->popup) return hidden;
    int index=dialog ? u->dialog.focus : u->focus;
    unsigned count=dialog ? u->dialog.count : u->count;
    if (index<0 || (unsigned)index>=count) return hidden;
    struct du_widget *w=dialog ? &u->dialog.items[index] : &u->widgets[index];
    if (w->hidden || w->disabled) return hidden;
    if(w->kind==DU_CANVAS && w->secret) {
        int x=w->box.x+(int)w->offset+(int)w->cursor;
        if(x>w->box.x+w->box.w-4)x=w->box.x+w->box.w-4;
        return du_intersection(w->box,(struct du_rect){x,w->box.y+3,1,w->box.h-6});
    }
    if (w->kind==DU_CANVAS && u->text_caret)
        return du_intersection(w->box,u->text_caret(u,w,u->user));
    if (w->kind==DU_TEXTAREA && w->data) {
        struct du_textarea *ta=w->data;
        if (du_ta_has_selection(ta)) return hidden;
        du_ta_fit(ta,w->box); return du_ta_caret(ta,w->box);
    }
    return du_edit_caret(w);
}

struct du_rect du_active_text_caret(struct du_ui *u)
{ return caret_rect(u,0); }

void du_masked_field(struct du_widget *w,const char *mask,unsigned inset)
{
    w->secret=1;w->offset=inset;w->cursor=(size_t)desk_text_measure_n(desk_theme->font_ui,mask,du_cells(mask));
}
void du_draw_masked_caret(struct du_ui *u)
{
    int dialog=du_dialog_active(u),index=dialog ? u->dialog.focus : u->focus;
    unsigned count=dialog ? u->dialog.count : u->count;
    if(index<0 || (unsigned)index>=count || !u->input_caret_on)return;
    const struct du_widget *w=dialog ? &u->dialog.items[index] : &u->widgets[index];
    if(w->kind==DU_CANVAS && w->secret)du_fill(&u->canvas,du_active_text_caret(u),DU_INK);
}

void du_draw_button(struct du_canvas *c, const struct du_widget *w, int focused)
{
    struct du_rect b = w->box;
    int down = w->pressed && w->hot, platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    du_fill(c, b, DU_FACE);
    struct du_rect face = b;
    if (platinum && w->def) {
        /* Platinum default button: a dark rounded ring round the face. */
        du_fill(c, (struct du_rect){b.x + 1, b.y, b.w - 2, b.h}, desk_theme->outline);
        du_fill(c, (struct du_rect){b.x, b.y + 1, b.w, b.h - 2}, desk_theme->outline);
        face = (struct du_rect){b.x + 2, b.y + 2, b.w - 4, b.h - 4};
    } else if (!platinum && (w->def || focused) && !down) {
        du_outline(c, b, DU_DARK);
        face = (struct du_rect){b.x + 1, b.y + 1, b.w - 2, b.h - 2};
    }
    if (!platinum) {
        if (down) du_edge(c, face, DU_PRESSED); else du_edge(c, face, DU_BUTTON_EDGE);
    } else du_raised(c, face, down, w->hot && !w->disabled);
    int tw = du_label_width(w->text);
    int iw = w->icon ? w->icon_size + 4 : 0;
    int x, y;
    du_button_text_at(b, w->text, w->icon ? w->icon_size : 0, &x, &y);
    x += down - iw; y += down;
    if (tw + iw + 8 > b.w) DESK_TEXT_AUDIT("box:button", w->text, (size_t)-1, x, y, tw + iw + 8, b.h, b.x, b.y, b.w, b.h);
    /* f2-64: the ring goes under the label, so a focused default button
     * (inset by its default ring) keeps its mnemonic underline visible. */
    if (focused && desk_theme->focus_style == DESK_FOCUS_RING)
        du_focus_ring(c, (struct du_rect){face.x + 2, face.y + 2, face.w - 4, face.h - 4});
    if (w->icon) du_icon_blit(c, x, b.y + (b.h - w->icon_size) / 2 + down, w->icon, w->icon_size, w->disabled ? DU_ICON_DISABLED : DU_ICON_NORMAL);
    if (w->disabled) { if (du_emboss()) du_label(c, x + iw + 1, y + 1, w->text, DU_HILITE, 1); du_label(c, x + iw, y, w->text, DU_GRAY, 1); }
    else du_label(c, x + iw, y, w->text, DU_INK, 1);
    if (focused && desk_theme->focus_style != DESK_FOCUS_RING) du_dotted(c, (struct du_rect){b.x + 4, b.y + 4, b.w - 8, b.h - 8});
}

static void draw_toolbutton(struct du_canvas *c, const struct du_widget *w)
{
    struct du_rect b = w->box;
    int down = w->pressed && w->hot && !w->disabled;
    int split = w->dropdown > 0 ? w->dropdown : 0;
    int platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    struct du_rect main = {b.x, b.y, b.w - split, b.h};
    if (platinum) {
        if (down && w->drag != 2) du_raised(c, main, 1, 0);
        else if ((w->hot || w->drag == 2) && !w->disabled) du_raised(c, main, 0, 1);
    } else if (down && w->drag != 2) du_edge(c, main, DU_SUNKEN_THIN);
    else if ((w->hot || w->drag == 2) && !w->disabled) du_edge(c, main, DU_RAISED_THIN);
    if (split) {
        struct du_rect arrow = {b.x + b.w - split, b.y, split, b.h};
        if (platinum) { if (w->drag == 2 || (w->hot && !w->disabled)) du_raised(c, arrow, w->drag == 2, w->drag != 2); }
        else if (w->drag == 2) du_edge(c, arrow, DU_SUNKEN_THIN);
        else if (w->hot && !w->disabled) du_edge(c, arrow, DU_RAISED_THIN);
        du_triangle(c, arrow.x + split / 2, b.y + b.h / 2, 1, 3, w->disabled ? DU_GRAY : DU_INK);
    }
    int off = down && w->drag != 2;
    int size = w->icon_size ? w->icon_size : DU_ICON_TOOLBAR;
    int has_text = w->text[0] != 0;
    if (has_text && b.h <= size + 8) {
        /* fx-bc-fm1 round 2: a button too short for a label under its icon
         * (the Links toolbar) has the label on the right, as in Internet
         * Explorer's Links bar. */
        int tw = du_text_width(w->text), ty = b.y + (b.h - DU_GLYPH_H) / 2 + off;
        struct du_rect text = {main.x + 4 + off, b.y, main.w - 8, b.h};
        if (w->icon) {
            du_icon_blit(c, main.x + 4 + off, b.y + (b.h - size) / 2 + off, w->icon, size, w->disabled ? DU_ICON_DISABLED : DU_ICON_NORMAL);
            text.x += size + 4; text.w -= size + 4;
        } else if (tw <= main.w - 2) { text.x = main.x + (main.w - tw) / 2 + off; text.w = tw + 1; }
        if (w->disabled) du_text_disabled(c, text.x, ty, w->text);
        else du_text_fit(c, text.x, ty, text.w, w->text, DU_INK);
        return;
    }
    int ix = main.x + (main.w - size) / 2 + off, iy = has_text ? b.y + 3 + off : b.y + (b.h - size) / 2 + off;
    du_icon_blit(c, ix, iy, w->icon, size, w->disabled ? DU_ICON_DISABLED : DU_ICON_NORMAL);
    if (has_text) {
        int tx = main.x + (main.w - du_text_width(w->text)) / 2 + off, ty = b.y + size + 5 + off;
        if (du_text_width(w->text) + 2 > main.w) DESK_TEXT_AUDIT("box:toolbutton", w->text, (size_t)-1, tx, ty, du_text_width(w->text) + 2, b.h, main.x, b.y, main.w, b.h);
        if (w->disabled) du_text_disabled(c, tx, ty, w->text); else du_text(c, tx, ty, w->text, DU_INK);
    }
}

/* fx-l10nfit: the widths of the status-bar panels as drawn. A panel whose text does not fit
 * takes the room it needs from the panels that have room to spare (the flexible last panel
 * first), so a longer translation is not cut while another panel is half empty. Text that
 * fits leaves every panel at its designed width. */
static unsigned status_panels(const struct du_widget *w, int *width, const char **part, size_t *len)
{
    struct du_rect b = w->box; int x = b.x, need[4], spare[4]; unsigned n = 0;
    const char *s = w->text;
    for (; n < 4; n++) {
        width[n] = w->panels[n] > 0 ? w->panels[n] : b.x + b.w - x;
        if (width[n] <= 0) break;
        const char *end = strchr(s, '\t');
        part[n] = s; len[n] = end ? (size_t)(end - s) : strlen(s);
        x += width[n];
        if (!end || w->panels[n] <= 0) { n++; break; }
        s = end + 1;
    }
    int missing = 0, room = 0;
    for (unsigned i = 0; i < n; i++) {
        char text[256]; size_t k = len[i] < sizeof(text) - 1 ? len[i] : sizeof(text) - 1;
        memcpy(text, part[i], k); text[k] = 0;
        need[i] = k ? du_text_width(text) + 12 : 0;
        spare[i] = width[i] - need[i];
        if (spare[i] < 0) missing -= spare[i]; else room += spare[i];
    }
    if (!missing) return n;
    if (missing > room) missing = room;
    for (unsigned i = 0, give = (unsigned)missing; i < n && give; i++)
        if (spare[i] < 0) { unsigned g = (unsigned)-spare[i] < give ? (unsigned)-spare[i] : give; width[i] += (int)g; give -= g; }
    for (unsigned i = n, take = (unsigned)missing; i-- > 0 && take;)
        if (spare[i] > 0) { unsigned g = (unsigned)spare[i] < take ? (unsigned)spare[i] : take; width[i] -= (int)g; take -= g; }
    return n;
}
/* fx-resize: the size grip of a status bar (SBARS_SIZEGRIP). Windows Interface Guidelines (1995), chapter 6 "Size
 * Grip": "if you include a status bar in the window, display the size grip at the far corner of the status bar
 * instead. Never display the size grip in both locations at the same time." Wine 10.0 comctl32 status.c
 * (STATUSBAR_Refresh) draws it only while the parent is not maximised, in a box SM_CXVSCROLL + 1 wide; the drawing
 * is user32 uitools.c DFCS_SCROLLSIZEGRIP at 16 px: three ridges at 12, 8 and 4 pixels from the corner, each one
 * highlight diagonal and two shadow diagonals. The desktop's frame corner sizes the window under all of it
 * (apps/desktop DESK_CLIENT_GRIP must equal DU_GRIP). */
#define DU_GRIP 13
struct du_rect du_status_grip(const struct du_ui *u, const struct du_widget *w)
{
    struct du_rect none = {0, 0, 0, 0};
    if (!u || !w || w->kind != DU_STATUS || w->hidden || !u->sizable || u->zoomed) return none;
    struct du_rect b = w->box;
    if (b.x + b.w != u->canvas.width || b.y + b.h != u->canvas.height || b.w < 2 * DU_GRIP || b.h < 8) return none;
    int side = b.h - 2 < DU_GRIP ? b.h - 2 : DU_GRIP;
    return (struct du_rect){b.x + b.w - side, b.y + b.h - side, side, side};
}
static void draw_grip(struct du_canvas *c, struct du_rect g)
{
    int right = g.x + g.w - 1, bottom = g.y + g.h - 1;
    for (int ridge = 12; ridge >= 4; ridge -= 4)
        for (int k = 0; k < 3; k++) {
            int i = ridge - k;
            if (i >= g.w) continue;
            uint32_t ink = k ? DU_SHADOW : DU_HILITE;
            for (int dx = 0; dx <= i; dx++) {
                int x = right - dx, y = bottom - (i - dx);
                if (x >= c->clip.x && y >= c->clip.y && x < c->clip.x + c->clip.w && y < c->clip.y + c->clip.h &&
                    x >= 0 && y >= 0 && x < c->width && y < c->height && y >= g.y && x >= g.x)
                    c->pixels[(size_t)y * (size_t)c->width + (size_t)x] = ink;
            }
        }
}
static void draw_status(struct du_ui *u, struct du_canvas *c, const struct du_widget *w)
{
    struct du_rect b = w->box; int x = b.x;
    int platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    if (platinum) {
        struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
        desk_paint_vgradient(&p, b.x, b.y, b.w, b.h, desk_theme->face_top, desk_theme->face_bottom);
        du_hline(c, b.x, b.y, b.w, DU_SHADOW); du_hline(c, b.x, b.y + 1, b.w, DU_HILITE);
    } else du_fill(c, b, DU_FACE);
    int widths[4]; const char *parts[4]; size_t lens[4];
    unsigned count = status_panels(w, widths, parts, lens);
    for (unsigned i = 0; i < count; i++) {
        int width = widths[i];
        struct du_rect panel = {x, b.y + 2, width - 2, b.h - 2};
        if (platinum) { if (x > b.x) { du_vline(c, x - 1, b.y + 4, b.h - 7, DU_SHADOW); du_vline(c, x, b.y + 4, b.h - 7, DU_HILITE); } }
        else du_edge(c, panel, DU_SUNKEN_THIN);
        char part[256]; size_t n = lens[i];
        if (n >= sizeof(part)) n = sizeof(part) - 1;
        memcpy(part, parts[i], n); part[n] = 0;
        struct du_rect old = c->clip; c->clip = du_intersection(old, panel);
        du_text_fit(c, panel.x + 5, panel.y + (panel.h - DU_GLYPH_H) / 2, panel.w - 8, part, DU_INK);
        c->clip = old;
        x += width;
    }
    struct du_rect grip = du_status_grip(u, w);
    if (grip.w) draw_grip(c, grip);
}

static void draw_progress(struct du_canvas *c, const struct du_widget *w)
{ du_progress_paint(c,w->box,w->value,w->total,0); }

int du_sb_clamp(int value, int total, int page)
{
    int max = total > page ? total - page : 0;
    return value < 0 ? 0 : value > max ? max : value;
}

static unsigned active_wheel_lines=3;
int du_wheel_value(int value, int detents, int total, int page)
{
    int max=total>page ? total-page : 0;
    unsigned lines=active_wheel_lines==101 ? (unsigned)(page>0 ? page : 1) : active_wheel_lines;
    int64_t next=(int64_t)value-(int64_t)detents*lines;
    return next<0 ? 0 : next>max ? max : (int)next;
}

static void sb_parts(const struct du_sb *s, int *start, int *track, int *thumb, int *at)
{
    int length = s->vertical ? s->box.h : s->box.w, arrow = s->vertical ? s->box.w : s->box.h;
    if (arrow * 2 > length) arrow = length / 2;
    *start = arrow; *track = length - 2 * arrow;
    int total = s->total > 0 ? s->total : 1, page = s->page > 0 ? s->page : 1;
    *thumb = total > page ? (int)((int64_t)*track * page / total) : *track;
    if (*thumb < 8) *thumb = *track < 8 ? *track : 8;
    int range = total - page, value = du_sb_clamp(s->value, total, page);
    *at = range > 0 ? (int)((int64_t)(*track - *thumb) * value / range) : 0;
}

void du_sb_draw(struct du_canvas *c, const struct du_sb *s, int pressed)
{
    int start, track, thumb, at;
    sb_parts(s, &start, &track, &thumb, &at);
    struct du_rect b = s->box, dec, inc, tr, th;
    if (s->vertical) {
        dec = (struct du_rect){b.x, b.y, b.w, start}; inc = (struct du_rect){b.x, b.y + b.h - start, b.w, start};
        tr = (struct du_rect){b.x, b.y + start, b.w, track}; th = (struct du_rect){b.x, b.y + start + at, b.w, thumb};
    } else {
        dec = (struct du_rect){b.x, b.y, start, b.h}; inc = (struct du_rect){b.x + b.w - start, b.y, start, b.h};
        tr = (struct du_rect){b.x + start, b.y, track, b.h}; th = (struct du_rect){b.x + start + at, b.y, thumb, b.h};
    }
    int platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    if (platinum) {
        /* Platinum groove: darker at the leading edge, lighter towards the far one. */
        struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
        uint32_t g0 = desk_mix(DU_SHADOW, DU_FACE, 150), g1 = desk_mix(DU_SHADOW, DU_FACE, 60);
        if (s->vertical) desk_paint_hgradient(&p, tr.x, tr.y, tr.w, tr.h, g0, g1);
        else desk_paint_vgradient(&p, tr.x, tr.y, tr.w, tr.h, g0, g1);
    } else du_checker(c, tr, DU_HILITE, DU_FACE);
    uint32_t press = platinum ? desk_mix(DU_DARK, DU_SHADOW, 120) : DU_DARK;
    if (pressed == 2) du_fill(c, (struct du_rect){tr.x, tr.y, s->vertical ? tr.w : th.x - tr.x, s->vertical ? th.y - tr.y : tr.h}, press);
    if (pressed == 4) du_fill(c, s->vertical ? (struct du_rect){tr.x, th.y + th.h, tr.w, tr.y + tr.h - th.y - th.h}
                                             : (struct du_rect){th.x + th.w, tr.y, tr.x + tr.w - th.x - th.w, tr.h}, press);
    int enabled = s->total > s->page;
    struct du_rect arrows[2] = {dec, inc};
    for (int i = 0; i < 2; i++) {
        struct du_rect a = arrows[i];
        int off = pressed == (i ? 5 : 1);
        if (platinum) du_raised(c, a, off, 0);
        else { du_fill(c, a, DU_FACE); du_edge(c, a, off ? DU_PRESSED : DU_BUTTON_EDGE); }
        int dir = s->vertical ? (i ? 1 : 0) : (i ? 3 : 2);
        uint32_t ink = enabled ? DU_INK : DU_GRAY;
        if (!enabled && !platinum) du_triangle(c, a.x + a.w / 2 + 1, a.y + a.h / 2 + 1, dir, 4, DU_HILITE);
        du_triangle(c, a.x + a.w / 2 + off, a.y + a.h / 2 + off, dir, 4, ink);
    }
    if (enabled && track > 0) {
        if (platinum) {
            du_raised(c, th, 0, 0);
            /* Grip: three short ridges across the middle of the thumb. */
            int cx = th.x + th.w / 2, cy = th.y + th.h / 2;
            for (int k = -1; k <= 1 && (s->vertical ? th.h : th.w) > 14; k++) {
                if (s->vertical) { du_hline(c, cx - 3, cy + 2 * k - 1, 6, DU_HILITE); du_hline(c, cx - 3, cy + 2 * k, 6, DU_SHADOW); }
                else { du_vline(c, cx + 2 * k - 1, cy - 3, 6, DU_HILITE); du_vline(c, cx + 2 * k, cy - 3, 6, DU_SHADOW); }
            }
        } else { du_fill(c, th, DU_FACE); du_edge(c, th, DU_BUTTON_EDGE); }
    }
}

int du_sb_part(const struct du_sb *s, int x, int y)
{
    if (!du_contains(s->box, x, y)) return 0;
    int start, track, thumb, at;
    sb_parts(s, &start, &track, &thumb, &at);
    int p = s->vertical ? y - s->box.y : x - s->box.x;
    if (p < start) return 1;
    if (p >= start + track) return 5;
    if (s->total <= s->page) return 0;
    if (p < start + at) return 2;
    if (p < start + at + thumb) return 3;
    return 4;
}

int du_sb_apply(const struct du_sb *s, int part)
{
    int step = part == 1 ? -1 : part == 5 ? 1 : part == 2 ? -(s->page > 1 ? s->page - 1 : 1) : part == 4 ? (s->page > 1 ? s->page - 1 : 1) : 0;
    return du_sb_clamp(s->value + step, s->total, s->page);
}

int du_sb_grab(const struct du_sb *s, int x, int y)
{
    int start, track, thumb, at;
    sb_parts(s, &start, &track, &thumb, &at);
    return (s->vertical ? y - s->box.y : x - s->box.x) - start - at;
}

int du_sb_drag(const struct du_sb *s, int x, int y, int grab)
{
    int start, track, thumb, at;
    sb_parts(s, &start, &track, &thumb, &at);
    int p = (s->vertical ? y - s->box.y : x - s->box.x) - start - grab, room = track - thumb;
    if (room <= 0) return 0;
    if (p < 0) p = 0;
    if (p > room) p = room;
    return du_sb_clamp((int)((int64_t)p * (s->total - s->page) / room), s->total, s->page);
}

/* ---- f2-33: tab control, history graph, group frame ---- */
static int tab_padding(const struct du_widget *w)
{
    if (!w->count) return 18;
    int labels=0;
    for (unsigned i=0;i<w->count;i++)
        labels+=du_text_width_font(desk_theme->font_bold,w->items[i].text[0] ? w->items[i].text[0] : "");
    int padding=(w->box.w-6-labels)/(int)w->count;
    return padding<6 ? 6 : padding>18 ? 18 : padding;
}
/* fx-browser2-ui: closable tabs. A DU_TABS control whose `closable_tab_width` is set
 * (the widest tab in pixels) is a browser tab strip: tabs of equal width that
 * shrink to fit (never under TAB_CLOSABLE_MIN), the label cut with an
 * ellipsis, and a close box at the right of each tab. Pressing the box emits
 * DU_EV_CANCEL (id, index = the tab); `value` holds the tab whose box is under
 * the pointer plus one. Other tab controls are unchanged. */
#define TAB_CLOSABLE_MIN 56
#define TAB_CLOSE_ZONE 20
#define TAB_ICON 16   /* the page icon a closable tab may carry (items[i].icon16) */
static int tabs_closable(const struct du_widget *w) { return w->kind == DU_TABS && w->closable_tab_width > 0; }
static int closable_width(const struct du_widget *w)
{
    int n = w->count ? (int)w->count : 1, width = (w->box.w - 6) / n;
    if (width > w->closable_tab_width) width = w->closable_tab_width;
    return width < TAB_CLOSABLE_MIN ? TAB_CLOSABLE_MIN : width;
}
static int tab_width(const struct du_widget *w, unsigned i, int padding)
{
    if (tabs_closable(w)) return closable_width(w);
    return du_text_width_font(desk_theme->font_bold, w->items[i].text[0] ? w->items[i].text[0] : "") + padding;
}

int du_tabs_hit(const struct du_widget *w, int x, int y)
{
    if (w->kind != DU_TABS || y < w->box.y || y >= w->box.y + DU_TAB_H || x < w->box.x) return -1;
    int at = w->box.x + 2, padding=tab_padding(w);
    for (unsigned i = 0; i < w->count; i++) {
        int width = tab_width(w, i, padding);
        if (x >= at && x < at + width) return (int)i;
        at += width;
    }
    return -1;
}

int du_tabs_close_hit(const struct du_widget *w, int x, int y)
{
    int i = du_tabs_hit(w, x, y);
    if (i < 0 || !tabs_closable(w)) return -1;
    int at = w->box.x + 2 + i * closable_width(w);
    return x >= at + closable_width(w) - TAB_CLOSE_ZONE ? i : -1;
}

/* label cut at a character boundary with an ellipsis, in the given face */
static void tab_label_fit(struct du_canvas *c, int font, int x, int y, int width, const char *s, uint32_t ink)
{
    if (desk_text_measure(font, s) <= width) { du_text_font(c, font, x, y, s, ink); return; }
    static const char ellipsis[] = "\xe2\x80\xa6";
    int dots = desk_text_measure(font, ellipsis);
    size_t room = width > dots ? desk_text_fit_chars(font, s, width - dots) : 0, bytes = 0;
    char cut[132];
    for (size_t chars = 0; s[bytes] && bytes < 120; bytes++)
        if (((unsigned char)s[bytes] & 0xc0u) != 0x80u && chars++ == room) break;
    memcpy(cut, s, bytes);
    memcpy(cut + bytes, ellipsis, sizeof(ellipsis));
    du_text_font(c, font, x, y, cut, ink);
}

static void draw_tab_close(struct du_canvas *c, struct du_rect box, int hot, uint32_t ink)
{
    if (hot) {
        du_fill(c, box, desk_theme->hover);
        du_outline(c, box, desk_mix(desk_theme->outline, DU_FACE, 150));
    }
    for (int k = 0; k < 7; k++) {
        du_fill(c, (struct du_rect){box.x + 3 + k, box.y + 3 + k, 1, 1}, ink);
        du_fill(c, (struct du_rect){box.x + 3 + k, box.y + 9 - k, 1, 1}, ink);
        du_fill(c, (struct du_rect){box.x + 4 + k, box.y + 3 + k, 1, 1}, ink);
        du_fill(c, (struct du_rect){box.x + 4 + k, box.y + 9 - k, 1, 1}, ink);
    }
}

static void draw_tabs(struct du_canvas *c, const struct du_widget *w, int focused)
{
    struct du_rect b = w->box;
    /* fx-w98ui (design language, "Pages"): a tab control without tabs is the
     * bare page panel of a single-page sheet, so every Control Panel page
     * keeps the same framed body whether or not it has sibling pages. */
    int base = w->count ? b.y + DU_TAB_H - 1 : b.y, platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    struct du_rect page = {b.x, base, b.w, b.y + b.h - base};
    du_fill(c, page, DU_FACE);
    if (platinum) {
        du_outline(c, page, desk_mix(desk_theme->outline, DU_FACE, 150));
        du_hline(c, page.x + 1, page.y + 1, page.w - 2, DU_HILITE); du_vline(c, page.x + 1, page.y + 1, page.h - 2, DU_HILITE);
    } else {
        du_hline(c, page.x, page.y, page.w, DU_HILITE); du_vline(c, page.x, page.y, page.h, DU_HILITE);
        du_vline(c, page.x + page.w - 1, page.y, page.h, DU_DARK); du_vline(c, page.x + page.w - 2, page.y + 1, page.h - 2, DU_SHADOW);
        du_hline(c, page.x, page.y + page.h - 1, page.w, DU_DARK); du_hline(c, page.x + 1, page.y + page.h - 2, page.w - 2, DU_SHADOW);
    }
    {
        int strip = 0, pad = tab_padding(w);
        for (unsigned i = 0; i < w->count; i++) strip += tab_width(w, i, pad);
        if (w->count && strip > b.w - 4)
            DESK_TEXT_AUDIT("box:tabs", w->items[0].text[0] ? w->items[0].text[0] : "?", (size_t)-1, b.x, b.y, strip, DU_TAB_H, b.x, b.y, b.w - 4, DU_TAB_H);
    }
    int at = b.x + 2, padding=tab_padding(w);
    for (unsigned i = 0; i < w->count; i++) {
        int width = tab_width(w, i, padding), sel = i == w->active;
        struct du_rect r = {at - (sel ? 2 : 0), b.y + (sel ? 0 : 2), width + (sel ? 4 : 0), DU_TAB_H - (sel ? 0 : 2)};
        if (platinum) {
            struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
            desk_paint_vgradient(&p, r.x + 1, r.y + 1, r.w - 2, r.h - 1, sel ? desk_theme->face_top : desk_mix(DU_SHADOW, desk_theme->face_top, 50),
                                 sel ? DU_FACE : desk_mix(DU_SHADOW, desk_theme->face_bottom, 60));
            uint32_t edge = desk_mix(desk_theme->outline, DU_FACE, 150);
            du_hline(c, r.x + 2, r.y, r.w - 4, edge); du_vline(c, r.x, r.y + 2, r.h - 2, edge); du_vline(c, r.x + r.w - 1, r.y + 2, r.h - 2, edge);
            du_fill(c, (struct du_rect){r.x + 1, r.y + 1, 1, 1}, edge); du_fill(c, (struct du_rect){r.x + r.w - 2, r.y + 1, 1, 1}, edge);
            du_hline(c, r.x + 2, r.y + 1, r.w - 4, DU_HILITE); du_vline(c, r.x + 1, r.y + 2, r.h - 2, DU_HILITE);
            if (sel) { du_hline(c, r.x + 1, base, r.w - 2, DU_FACE); du_hline(c, r.x + 3, r.y + 1, r.w - 6, desk_theme->accent); }
        } else {
            du_fill(c, r, DU_FACE);
            du_hline(c, r.x + 2, r.y, r.w - 4, DU_HILITE); du_vline(c, r.x, r.y + 2, r.h - 2, DU_HILITE);
            du_fill(c, (struct du_rect){r.x + 1, r.y + 1, 1, 1}, DU_HILITE);
            du_vline(c, r.x + r.w - 1, r.y + 2, r.h - 2, DU_DARK); du_vline(c, r.x + r.w - 2, r.y + 1, r.h - 1, DU_SHADOW);
            if (sel) du_hline(c, r.x + 1, base, r.w - 3, DU_FACE);
        }
        const char *t = w->items[i].text[0] ? w->items[i].text[0] : "";
        int font = sel ? desk_theme->font_bold : desk_theme->font_ui;
        if (tabs_closable(w)) {
            int ty = r.y + (DU_TAB_H - 2 - DU_GLYPH_H) / 2 + (sel ? 1 : 0), tx = at + 8;
            struct du_rect box = {at + width - TAB_CLOSE_ZONE + 3, b.y + 3, 14, 14};
            /* items[i].icon16 (the page's icon, 16x16 ARGB) leads the label; items[i].ghost dims the label and the icon (a tab
             * whose page is not loaded, as Firefox shows an unloaded tab) */
            const uint32_t *icon = w->items[i].icon16;
            int lead = icon ? TAB_ICON + 3 : 0;
            if (icon) du_icon_blit(c, tx, r.y + (r.h - TAB_ICON) / 2, icon, TAB_ICON, w->items[i].ghost ? DU_ICON_GHOST : DU_ICON_NORMAL);
            tab_label_fit(c, font, tx + lead, ty, width - 8 - TAB_CLOSE_ZONE - lead, t, w->items[i].ghost ? DU_GRAY : DU_INK);
            draw_tab_close(c, box, w->value == (int)i + 1, sel ? DU_INK : DU_GRAY);
            if (sel && focused) du_dotted(c, (struct du_rect){tx - 3, ty - 3, width - TAB_CLOSE_ZONE - 2, DU_GLYPH_H + 7});
            at += width;
            continue;
        }
        int tw = du_text_width_font(font, t), tx = r.x + (r.w - tw) / 2, ty = r.y + (DU_TAB_H - 2 - DU_GLYPH_H) / 2 + (sel ? 1 : 0);
        du_text_font(c, font, tx, ty, t, DU_INK);
        if (sel && focused) du_dotted(c, (struct du_rect){tx - 3, ty - 3, tw + 6, DU_GLYPH_H + 7});
        at += width;
    }
}

static int graph_y(const struct du_widget *w, unsigned v)
{ if (v > 100) v = 100; return w->box.y + w->box.h - 2 - (int)((int64_t)(w->box.h - 4) * v / 100); }

static void draw_graph(struct du_canvas *c, const struct du_widget *w)
{
    struct du_rect b = w->box;
    du_fill(c, b, 0x000000u);
    for (int y = b.y + b.h - 1; y >= b.y; y -= 12) du_hline(c, b.x, y, b.w, 0x00573fu);
    for (int x = b.x + b.w - 1; x >= b.x; x -= 12) du_vline(c, x, b.y, b.h, 0x00573fu);
    unsigned capacity = w->total > 1 ? (unsigned)w->total : 2, n = w->sample_count < capacity ? w->sample_count : capacity;
    if (!w->samples || !n) return;
    /* Newest sample at the right edge; integer Bresenham segments. */
    for (unsigned i = 0; i < n; i++) {
        unsigned slot = capacity - n + i;
        int x1 = b.x + (int)((int64_t)(b.w - 1) * slot / (capacity - 1)), y1 = graph_y(w, w->samples[w->sample_count - n + i]);
        if (!i) { du_fill(c, (struct du_rect){x1, y1, 1, 1}, 0x00ff00u); continue; }
        int x0 = b.x + (int)((int64_t)(b.w - 1) * (slot - 1) / (capacity - 1)), y0 = graph_y(w, w->samples[w->sample_count - n + i - 1]);
        int dx = x1 - x0, dy = y1 > y0 ? y1 - y0 : y0 - y1, sy = y0 < y1 ? 1 : -1, err = dx - dy;
        for (;;) {
            du_fill(c, (struct du_rect){x0, y0, 1, 1}, 0x00ff00u);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 > -dy) { err -= dy; x0++; }
            if (e2 < dx) { err += dx; y0 += sy; }
        }
    }
}

static void draw_group(struct du_canvas *c, const struct du_widget *w)
{
    struct du_rect b = w->box;
    du_edge(c, (struct du_rect){b.x, b.y + DU_GLYPH_H / 2, b.w, b.h - DU_GLYPH_H / 2}, DU_ETCHED);
    if (w->text[0]) {
        int tw = du_label_width(w->text);
        du_fill(c, (struct du_rect){b.x + 6, b.y - 2, tw + 8, DU_GLYPH_H + 4}, DU_FACE);
        if (tw + 18 > b.w) DESK_TEXT_AUDIT("box:group", w->text, (size_t)-1, b.x + 10, b.y, tw + 18, b.h, b.x, b.y, b.w, b.h);
        du_label(c, b.x + 10, b.y, w->text, w->disabled ? DU_GRAY : DU_INK, 1);
    }
}

/* ---- ui-look: check boxes, radio buttons, tool-bar bands, headers ---- */
static const char *const radio_mask[12] = {
    "....####....", "..##oooo##..", ".#oooooooo#.", ".#oooooooo#.", "#oooooooooo#", "#oooooooooo#",
    "#oooooooooo#", "#oooooooooo#", ".#oooooooo#.", ".#oooooooo#.", "..##oooo##..", "....####...."};

/* A check box or option button wraps its label inside its box (Windows' BS_MULTILINE) when the box holds
 * two lines or more and one line is not enough; a mnemonic stays underlined (du_label_wrap). */
static int du_check_wraps(const struct du_widget *w)
{
    int size = desk_theme->control_style == DESK_CONTROLS_PLATINUM ? 12 : 13;
    return (w->kind == DU_CHECKBOX || w->kind == DU_RADIO) && w->box.h >= 2 * (desk_font_line(desk_theme->font_ui) + 1) &&
           !strchr(w->text, '\n') && size + 6 + du_label_width(w->text) > w->box.w;
}
static void draw_check(struct du_canvas *c, struct du_widget *w, int focused)
{
    struct du_rect b = w->box;
    int platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM, size = platinum ? 12 : 13;
    int bx = b.x, by = b.y + (b.h - size) / 2, down = w->pressed && w->hot;
    uint32_t ink = w->disabled ? DU_GRAY : DU_INK;
    if (w->kind == DU_CHECKBOX) {
        struct du_rect box = {bx, by, size, size};
        if (platinum) {
            struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
            du_outline(c, box, w->disabled ? DU_SHADOW : desk_theme->outline);
            desk_paint_vgradient(&p, bx + 1, by + 1, size - 2, size - 2, down ? DU_SHADOW : DU_FACE, down ? DU_FACE : DU_HILITE);
            if (!down) { du_hline(c, bx + 1, by + 1, size - 2, desk_mix(DU_SHADOW, DU_FACE, 120)); du_vline(c, bx + 1, by + 1, size - 2, desk_mix(DU_SHADOW, DU_FACE, 120)); }
        } else { du_fill(c, box, down || w->disabled ? DU_FACE : DU_WINDOW); du_edge(c, box, DU_SUNKEN); }
        if (w->value==2) {
            du_fill(c,(struct du_rect){bx+3,by+5,size-6,3},ink);
        } else if (w->value) {
            /* Tick: two strokes, two pixels thick. */
            static const int8_t tick[][2] = {{2,5},{3,6},{4,7},{5,6},{6,5},{7,4},{8,3},{9,2}};
            uint32_t mark = platinum && !w->disabled ? desk_theme->accent : ink;
            for (unsigned k = 0; k < sizeof(tick) / sizeof(tick[0]); k++)
                du_fill(c, (struct du_rect){bx + tick[k][0] + (platinum ? 0 : 1), by + tick[k][1] - 1 + (platinum ? 0 : 1), 1, 3}, mark);
        }
        if (focused && desk_theme->focus_style == DESK_FOCUS_RING) du_focus_ring(c, (struct du_rect){bx - 2, by - 2, size + 4, size + 4});
    } else {
        for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) {
            char k = radio_mask[y][x];
            if (k == '#') du_fill(c, (struct du_rect){bx + x, by + y, 1, 1},
                platinum ? (w->disabled ? DU_SHADOW : desk_theme->outline) : (y + x < 12 ? DU_SHADOW : DU_HILITE));
            else if (k == 'o') du_fill(c, (struct du_rect){bx + x, by + y, 1, 1},
                down || w->disabled ? DU_FACE : platinum ? desk_mix(DU_FACE, DU_HILITE, (unsigned)(y * 20)) : DU_WINDOW);
        }
        if (w->value) {
            uint32_t mark = platinum && !w->disabled ? desk_theme->accent : ink;
            du_fill(c, (struct du_rect){bx + 4, by + 3, 4, 6}, mark); du_fill(c, (struct du_rect){bx + 3, by + 4, 6, 4}, mark);
        }
        if (focused && desk_theme->focus_style == DESK_FOCUS_RING) du_focus_ring(c, (struct du_rect){bx - 2, by - 2, 16, 16});
    }
    int tx = bx + size + 6, ty = b.y + (b.h - DU_GLYPH_H) / 2;
    if (du_check_wraps(w)) {
        /* BS_MULTILINE: the label wraps inside the box, centred vertically like the button glyph. */
        int pitch = desk_font_line(desk_theme->font_ui) + 1;
        struct du_rect t = {tx, b.y, b.x + b.w - tx, b.h};
        int lines = du_label_wrap(NULL, t, w->text, 0, 0);
        if (lines * pitch < b.h) { t.y = b.y + (b.h - lines * pitch) / 2; t.h = lines * pitch; }
        if (w->disabled) {
            if (du_emboss()) du_label_wrap(c, (struct du_rect){t.x + 1, t.y + 1, t.w, t.h}, w->text, DU_HILITE, 1);
            du_label_wrap(c, t, w->text, DU_GRAY, 1);
        } else du_label_wrap(c, t, w->text, DU_INK, 1);
        if (focused && desk_theme->focus_style == DESK_FOCUS_DOTTED) du_dotted(c, (struct du_rect){t.x - 2, t.y - 2, t.w + 2, t.h + 4});
        return;
    }
    if (size + 6 + du_label_width(w->text) > b.w) DESK_TEXT_AUDIT("box:check", w->text, (size_t)-1, tx, ty, size + 6 + du_label_width(w->text), b.h, b.x, b.y, b.w, b.h);
    /* A disabled label keeps its mnemonic semantics: embossed, ampersand hidden, underline drawn. */
    if (w->disabled) { if (du_emboss()) du_label(c, tx + 1, ty + 1, w->text, DU_HILITE, 1); du_label(c, tx, ty, w->text, DU_GRAY, 1); }
    else du_label(c, tx, ty, w->text, DU_INK, 1);
    if (focused && desk_theme->focus_style == DESK_FOCUS_DOTTED)
        du_dotted(c, (struct du_rect){tx - 2, ty - 3, du_label_width(w->text) + 4, DU_GLYPH_H + 7});
}

static void draw_band(struct du_canvas *c, const struct du_widget *w)
{
    struct du_rect b = w->box;
    if (desk_theme->control_style == DESK_CONTROLS_PLATINUM) {
        struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
        desk_paint_vgradient(&p, b.x, b.y, b.w, b.h, desk_theme->face_top, desk_theme->face_bottom);
    } else du_fill(c, b, DU_FACE);
    du_hline(c, b.x, b.y, b.w, DU_HILITE);
    du_hline(c, b.x, b.y + b.h - 1, b.w, DU_SHADOW);
}

static void draw_header_box(struct du_canvas *c, const struct du_widget *w)
{
    if (desk_theme->control_style == DESK_CONTROLS_PLATINUM) {
        struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
        desk_paint_vgradient(&p, w->box.x, w->box.y, w->box.w, w->box.h, desk_theme->face_top, desk_theme->face_bottom);
        du_hline(c, w->box.x, w->box.y + w->box.h - 1, w->box.w, DU_SHADOW);
        du_hline(c, w->box.x, w->box.y, w->box.w, DU_HILITE);
    } else { du_fill(c, w->box, DU_FACE); du_edge(c, w->box, DU_RAISED_THIN); }
    du_text_font(c, desk_theme->font_bold, w->box.x + 6, w->box.y + (w->box.h - DU_GLYPH_H) / 2, w->text, DU_INK);
}

static void select_tab(struct du_ui *u, struct du_widget *w, int index)
{
    if (index < 0 || (unsigned)index >= w->count) return;
    w->active = (unsigned)index; du_invalidate(u,w->box);
    du_emit(u, (struct du_event){.type = DU_EV_SELECT, .id = w->id, .index = index});
}

static struct du_sb widget_sb(const struct du_widget *w)
{ return (struct du_sb){w->box, w->vertical, w->value, w->total, w->page}; }

static int du_label_wraps(const struct du_widget *w);
void du_draw_widget(struct du_ui *u, struct du_widget *w, int focused)
{
    struct du_canvas *c = &u->canvas;
    switch (w->kind) {
    case DU_CANVAS: break; /* the application's paint hook draws it */
    case DU_LABEL:
        /* fx-l10nfit: a static text taller than two lines wraps when one line does not hold it, as a
         * Windows static control does (SS_LEFT); text that fits one line is drawn as before. */
        if (du_label_wraps(w)) du_text_wrap(c, w->box, w->text, w->disabled ? DU_GRAY : DU_INK);
        else if (w->disabled) du_text_disabled(c, w->box.x, w->box.y + (w->box.h - DU_GLYPH_H) / 2, w->text);
        else du_label(c, w->box.x, w->box.y + (w->box.h - DU_GLYPH_H) / 2, w->text, DU_INK, 1);
        break;
    case DU_HEADER: draw_header_box(c, w); break;
    case DU_SEPARATOR:
        if (w->box.w <= 2) { du_vline(c, w->box.x, w->box.y, w->box.h, DU_SHADOW); du_vline(c, w->box.x + 1, w->box.y, w->box.h, DU_HILITE); }
        else { du_hline(c, w->box.x, w->box.y, w->box.w, DU_SHADOW); du_hline(c, w->box.x, w->box.y + 1, w->box.w, DU_HILITE); }
        break;
    case DU_BUTTON: du_draw_button(c, w, focused); break;
    case DU_TOOLBUTTON:
        draw_toolbutton(c,w);
        if (focused && u->focused_window) du_dotted(c,(struct du_rect){w->box.x+2,w->box.y+2,w->box.w-4,w->box.h-4});
        break;
    case DU_EDIT: draw_caret_visible=u->input_caret_on;du_draw_edit(c,w,focused && u->focused_window);draw_caret_visible=1;break;
    case DU_LISTVIEW: du_draw_list(c, w, focused, u->focused_window); break;
    case DU_TREE: du_draw_tree(c, w, focused, u->focused_window); break;
    case DU_SCROLLBAR: { struct du_sb s = widget_sb(w); du_sb_draw(c, &s, w->pressed && w->hot ? w->drag : 0); break; }
    case DU_STATUS: draw_status(u, c, w); break;
    case DU_SPLITTER: du_fill(c, w->box, DU_FACE); break;
    case DU_PROGRESS: draw_progress(c, w); break;
    case DU_TABS: draw_tabs(c, w, focused && u->focused_window); break;
    case DU_GRAPH: draw_graph(c, w); break;
    case DU_GROUP: draw_group(c, w); break;
    case DU_TEXTAREA:
        if(w->data)((struct du_textarea *)w->data)->caret_hidden=!u->input_caret_on;
        du_ta_draw(c,w->box,(struct du_textarea *)w->data,focused && u->focused_window);break;
    case DU_CHECKBOX: case DU_RADIO: draw_check(c, w, focused && u->focused_window); break;
    case DU_TOOLBAR: draw_band(c, w); break;
    case DU_COMBO: draw_caret_visible=u->input_caret_on;du_draw_combo(c, w, focused, u->focused_window);draw_caret_visible=1;break;
    case DU_TRACKBAR: du_draw_trackbar(c, w, focused && u->focused_window); break;
    case DU_UPDOWN: du_draw_updown(c, w); break;
    }
}

static struct du_rect covering(struct du_rect a, struct du_rect b)
{
    int x = a.x < b.x ? a.x : b.x, y = a.y < b.y ? a.y : b.y;
    int r = a.x+a.w > b.x+b.w ? a.x+a.w : b.x+b.w;
    int d = a.y+a.h > b.y+b.h ? a.y+a.h : b.y+b.h;
    return (struct du_rect){x,y,r-x,d-y};
}

/* Fixed storage, no allocation in the paint path. Keep distant widgets
 * separate; capacity pressure joins the pair with the least added area. */
void du_region_add(struct du_rect *rects, unsigned *count, struct du_rect r)
{
    if (r.w <= 0 || r.h <= 0) return;
    for (unsigned i=0; i<*count; i++) {
        struct du_rect a=rects[i];
        if (r.x>=a.x && r.y>=a.y && r.x+r.w<=a.x+a.w && r.y+r.h<=a.y+a.h) return;
        if (a.x>=r.x && a.y>=r.y && a.x+a.w<=r.x+r.w && a.y+a.h<=r.y+r.h) {
            rects[i]=rects[--*count]; i--; continue;
        }
    }
    if (*count == DU_REGIONS) {
        unsigned ai=0, bi=1; int64_t best=INT64_MAX;
        for (unsigned i=0; i<*count; i++) for (unsigned j=i+1; j<*count; j++) {
            struct du_rect box=covering(rects[i],rects[j]);
            int64_t cost=(int64_t)box.w*box.h-(int64_t)rects[i].w*rects[i].h-(int64_t)rects[j].w*rects[j].h;
            if (cost<best) { best=cost; ai=i; bi=j; }
        }
        rects[ai]=covering(rects[ai],rects[bi]); rects[bi]=rects[--*count];
    }
    rects[(*count)++]=r;
}

void du_invalidate(struct du_ui *u, struct du_rect r)
{
    /* fx-owned-dialogs: an owned dialog window repaints whole (it is small;
     * the glue presents only changed pixels); its own invalidations never
     * touch the main window's regions. */
    if (u->popup_windows) u->popup_dirty=1;   /* fx-owned-dialogs-2: a pop-up window may show it */
    if (u->dialog_shown) { u->dialog_dirty=1; if (u->dialog_view) return; }
    r=du_intersection(r,(struct du_rect){0,0,u->canvas.width,u->canvas.height});
    if (r.w<=0 || r.h<=0 || u->dirty==1) return;
    if (u->dirty!=3) {
        u->update_count=0;
        if (u->dirty==2 && u->dialog.kind && !u->dialog_owned) du_region_add(u->updates,&u->update_count,u->dialog.box);
    }
    du_region_add(u->updates,&u->update_count,r);
    u->invalid=u->update_count==1 ? r : covering(u->invalid,r); u->dirty=3;
}
void du_invalidate_widget(struct du_ui *u, int id)
{
    struct du_widget *w=du_get(u,id);
    if (w && !w->hidden) du_invalidate(u,w->box);
}

void du_scroll(struct du_ui *u, struct du_rect r, int dx, int dy)
{
    r=du_intersection(r,(struct du_rect){0,0,u->canvas.width,u->canvas.height});
    if (r.w<=0 || r.h<=0 || (!dx && !dy)) return;
    if (u->dirty==1 || u->dirty==2 || u->dialog.kind || u->menu>=0 || u->popup ||
        dx<=-r.w || dx>=r.w || dy<=-r.h || dy>=r.h) { du_invalidate(u,r); return; }
    for (unsigned i=0;i<u->update_count && u->dirty==3;i++) {
        struct du_rect q=du_intersection(r,u->updates[i]);
        if (q.w>0 && q.h>0) { du_invalidate(u,r); return; }
    }
    struct du_rect dest=du_intersection(r,(struct du_rect){r.x+dx,r.y+dy,r.w,r.h});
    for (int n=0;n<dest.h;n++) {
        int y=dy>0 ? dest.y+dest.h-1-n : dest.y+n;
        memmove(u->canvas.pixels+(size_t)y*u->canvas.width+dest.x,
                u->canvas.pixels+(size_t)(y-dy)*u->canvas.width+dest.x-dx,(size_t)dest.w*4);
    }
    du_region_add(u->copied,&u->copied_count,dest);
    if (u->scroll_note_count<DU_SCROLLS && !u->scroll_note_lost)
        u->scroll_notes[u->scroll_note_count++]=(struct du_scroll_note){dest,dx,dy};
    else u->scroll_note_lost=1;
    if (dy) du_invalidate(u,(struct du_rect){r.x,dy>0?r.y:r.y+r.h+dy,r.w,dy>0?dy:-dy});
    if (dx) du_invalidate(u,(struct du_rect){dx>0?r.x:r.x+r.w+dx,dest.y,dx>0?dx:-dx,dest.h});
}

/* fx-owned-dialogs-2: dialogs stacked below the current one, drawn inside
 * the window (no window glue, or the desktop refused their windows). */
static void draw_parents(struct du_ui *u)
{
    int focused=u->focused_window; unsigned flash=u->dialog_flash; struct du_rect clip=u->canvas.clip;
    u->dialog_flash=0;   /* fx-nestdlg: only the current dialog flashes */
    for (unsigned k=0;k<u->dialog_depth;k++) {
        du_dialog_level_swap(u,k);
        u->focused_window=0; u->canvas.clip=clip; du_draw_dialog(u);
        du_dialog_level_swap(u,k);
    }
    u->focused_window=focused; u->dialog_flash=flash; u->canvas.clip=clip;
}

/* ---- fx-l10nfit: controls sized from their measured label ----
 * A push button whose label is wider than its box, or a check box, radio
 * button or static label whose text runs past its box (du_render clips every
 * control to its box, so that text was cut), takes the room it needs, as a
 * Windows dialog template is resized by its localiser ("Extend static text
 * controls, check boxes, and radio buttons to the maximum width that will fit
 * in the layout", Windows UX guide, Layout). The control grows into free
 * space: to the right, or to the left for a button of a right-aligned row; a
 * neighbouring push button in the way is moved along while the row still
 * fits its group box, tab page, dialog or window. A caption stopped by its
 * own field ("Etichetta del volume:" before an edit box) moves the left edge
 * of that field, and of the fields aligned with it, to the right. A label
 * that already fits (every English label of the built-in layouts) leaves the
 * layout untouched. */
/* A static text wraps inside its box when the box holds two lines or more, one line is not
 * enough and the text has no mnemonic (du_text_wrap draws plain text). */
static int du_label_wraps(const struct du_widget *w)
{
    return w->kind == DU_LABEL && w->box.h >= 2 * (desk_font_line(desk_theme->font_ui) + 1) && !strchr(w->text, '&') &&
           !strchr(w->text, '\n') && du_text_width(w->text) > w->box.w;
}
#define FIT_EDGE 6      /* margin kept to the enclosing frame */
#define FIT_GAP 6       /* spacing kept to a neighbour, or the designed gap when that is smaller */
struct fit_set { struct du_widget *w; unsigned n; struct du_rect bounds; };
static int fit_container(enum du_kind k)
{ return k == DU_GROUP || k == DU_TABS || k == DU_TOOLBAR || k == DU_CANVAS || k == DU_SEPARATOR || k == DU_STATUS; }
static int fit_field(enum du_kind k) { return k == DU_EDIT || k == DU_COMBO || k == DU_TRACKBAR || k == DU_PROGRESS; }
static int fit_need(const struct du_widget *w)
{
    if (w->hidden || !w->text[0] || w->box.w <= 0 || strchr(w->text, '\n') || du_label_wraps(w) || du_check_wraps(w)) return 0;
    int tw = du_label_width(w->text);
    /* A push button keeps at least 4 px each side of its label; one that has less takes 7. */
    if (w->kind == DU_BUTTON) { int iw = w->icon ? w->icon_size + 4 : 0; return tw + iw + 8 > w->box.w ? tw + iw + 14 : 0; }
    if (w->kind == DU_CHECKBOX || w->kind == DU_RADIO) return tw + 19 > w->box.w ? tw + 20 : 0;
    if (w->kind == DU_LABEL) return tw > w->box.w ? tw : 0;      /* a control is clipped to its box */
    return 0;
}
static struct du_rect fit_extent(const struct du_widget *w)
{
    struct du_rect r = w->box;
    if ((w->kind == DU_LABEL || w->kind == DU_CHECKBOX || w->kind == DU_RADIO) && !strchr(w->text, '\n') && !du_check_wraps(w)) {
        int tw = du_label_width(w->text) + (w->kind == DU_LABEL ? 0 : 19);
        if (tw > r.w) r.w = tw;
    }
    return r;
}
static int fit_row(struct du_rect a, struct du_rect b) { return a.y < b.y + b.h && b.y < a.y + a.h; }
/* The frame round a control: the innermost group box or tab page holding it, else the window or dialog. */
static void fit_frame(const struct fit_set *s, unsigned i, int *left, int *right)
{
    struct du_rect b = s->w[i].box; int best = 0;
    *left = s->bounds.x + FIT_EDGE; *right = s->bounds.x + s->bounds.w - FIT_EDGE;
    for (unsigned j = 0; j < s->n; j++) {
        const struct du_widget *v = &s->w[j];
        if (j == i || v->hidden || (v->kind != DU_GROUP && v->kind != DU_TABS)) continue;
        if (b.x < v->box.x || b.y < v->box.y || b.x + b.w > v->box.x + v->box.w || b.y + b.h > v->box.y + v->box.h) continue;
        if (best && v->box.w >= best) continue;
        best = v->box.w; *left = v->box.x + FIT_EDGE; *right = v->box.x + v->box.w - FIT_EDGE;
    }
}
/* Pixels control i can extend (or be moved) towards dir (+1 right, -1 left); *stop: the control that limits it. */
static int fit_room(const struct fit_set *s, unsigned i, int dir, unsigned depth, int *stop)
{
    struct du_rect b = s->w[i].box; int left, right;      /* the box that grows; others count with their text */
    fit_frame(s, i, &left, &right);
    int room = dir > 0 ? right - (b.x + b.w) : b.x - left;
    if (stop) *stop = -1;
    for (unsigned j = 0; j < s->n; j++) {
        const struct du_widget *v = &s->w[j];
        if (j == i || v->hidden || fit_container(v->kind)) continue;
        struct du_rect o = fit_extent(v);
        if (!fit_row(b, o)) continue;
        int gap = dir > 0 ? o.x - (b.x + b.w) : b.x - (o.x + o.w);
        if (gap < 0) continue;      /* beside or behind, not ahead */
        int free = gap - (gap < FIT_GAP ? gap : FIT_GAP);
        if (v->kind == DU_BUTTON && depth < 8) free += fit_room(s, j, dir, depth + 1, NULL);
        if (free < room) { room = free; if (stop) *stop = (int)j; }
    }
    return room > 0 ? room : 0;
}
static void fit_push(const struct fit_set *s, unsigned i, int dir, int amount, unsigned depth)
{
    struct du_rect b = s->w[i].box;
    for (unsigned j = 0; j < s->n; j++) {
        struct du_widget *v = &s->w[j];
        if (j == i || v->hidden || v->kind != DU_BUTTON || depth >= 8) continue;
        struct du_rect o = fit_extent(v);
        if (!fit_row(b, o)) continue;
        int gap = dir > 0 ? o.x - (b.x + b.w) : b.x - (o.x + o.w);
        if (gap < 0) continue;
        int over = amount - (gap - (gap < FIT_GAP ? gap : FIT_GAP));
        if (over > 0) { fit_push(s, j, dir, over, depth + 1); v->box.x += dir * over; }
    }
}
/* Captions stopped by their own field: the column of fields starting at that x gives up its left
 * edge, as far as every field of the column keeps half its width and 48 px. */
static int fit_columns(const struct fit_set *s)
{
    int changed = 0;
    for (unsigned i = 0; i < s->n; i++) {
        const struct du_widget *w = &s->w[i];
        int need = w->kind == DU_LABEL ? fit_need(w) : 0, stop = -1;
        if (!need) continue;
        if (need - w->box.w <= fit_room(s, i, 1, 0, &stop) || stop < 0 || !fit_field(s->w[stop].kind)) continue;
        int x = s->w[stop].box.x, missing = w->box.x + need + FIT_GAP - x;      /* the caption, the gap, then the field */
        for (unsigned j = 0; j < s->n; j++) {
            const struct du_widget *v = &s->w[j];
            if (v->hidden || !fit_field(v->kind) || v->box.x != x) continue;
            int spare = v->box.w - (v->box.w / 2 > 48 ? v->box.w / 2 : 48);
            if (spare < missing) missing = spare;
        }
        if (missing <= 0) continue;
        for (unsigned j = 0; j < s->n; j++) {
            struct du_widget *v = &s->w[j];
            if (v->hidden || !fit_field(v->kind) || v->box.x != x) continue;
            v->box.x += missing; v->box.w -= missing; changed = 1;
        }
    }
    return changed;
}
static int fit_set_labels(const struct fit_set *s)
{
    int changed = fit_columns(s);
    for (unsigned i = 0; i < s->n; i++) {
        struct du_widget *w = &s->w[i];
        int need = fit_need(w);
        if (!need) continue;
        int extra = need - w->box.w, left, right;
        fit_frame(s, i, &left, &right);
        /* A button nearer the right edge of its frame belongs to a right-aligned row. */
        int first = w->kind == DU_BUTTON && (((w->anchors & DU_ANCHOR_RIGHT) && !(w->anchors & DU_ANCHOR_LEFT)) ||
                                             right - (w->box.x + w->box.w) < w->box.x - left) ? -1 : 1;
        for (int pass = 0; pass < 2 && extra > 0; pass++) {
            int dir = pass ? -first : first;
            if (dir < 0 && w->kind != DU_BUTTON) continue;     /* a check box keeps its mark where it is */
            int take = fit_room(s, i, dir, 0, NULL);
            if (take > extra) take = extra;
            if (take <= 0) continue;
            fit_push(s, i, dir, take, 0);
            if (dir < 0) w->box.x -= take;
            w->box.w += take; extra -= take; changed = 1;
        }
    }
    return changed;
}
int du_fit_labels(struct du_ui *u)
{
    struct fit_set window = {u->widgets, u->count, {0, 0, u->canvas.width, u->canvas.height}};
    int changed = fit_set_labels(&window);
    if (u->dialog.kind && u->dialog.count) {      /* the open dialog or property page */
        struct fit_set dialog = {u->dialog.items, u->dialog.count, u->dialog.box};
        if (fit_set_labels(&dialog)) { changed = 1; u->dialog_dirty = 1; }
    }
    return changed;
}

/* filesperf3: the face under the frame, except where a list or tree is: their du_well paints every pixel of
 * their box first (list.c), so filling it with the face too only doubled the write of the largest area of a
 * folder window (1 MB of a 760x520 Files frame). The pixels are the same. */
static void fill_face(struct du_canvas *c, struct du_rect r, const struct du_rect *holes, unsigned n)
{
    if (r.w <= 0 || r.h <= 0) return;
    if (!n) { du_fill(c, r, DU_FACE); return; }
    struct du_rect h = du_intersection(r, holes[0]);
    if (h.w <= 0 || h.h <= 0) { fill_face(c, r, holes + 1, n - 1); return; }
    fill_face(c, (struct du_rect){r.x, r.y, r.w, h.y - r.y}, holes + 1, n - 1);                         /* above */
    fill_face(c, (struct du_rect){r.x, h.y + h.h, r.w, r.y + r.h - h.y - h.h}, holes + 1, n - 1);       /* below */
    fill_face(c, (struct du_rect){r.x, h.y, h.x - r.x, h.h}, holes + 1, n - 1);                         /* left */
    fill_face(c, (struct du_rect){h.x + h.w, h.y, r.x + r.w - h.x - h.w, h.h}, holes + 1, n - 1);       /* right */
}
void du_render(struct du_ui *u)
{
    du_dialog_unpark(u);
    struct du_canvas *c=&u->canvas;
    if (du_fit_labels(u)) u->dirty=1;
#ifdef CIUKI_TEXT_AUDIT
    extern void ciuki_layout_audit(const struct du_widget *, unsigned, struct du_rect);
    ciuki_layout_audit(u->widgets,u->count,(struct du_rect){0,0,c->width,c->height});
#endif
    struct du_rect rects[DU_REGIONS]; unsigned count=0;
    if (u->dirty==3) {
        count=u->update_count; memcpy(rects,u->updates,count*sizeof(*rects));
        /* Compatibility with clients retaining only the old bounded field. */
        if (!count) rects[count++]=u->invalid;
    } else rects[count++]=u->dirty==2 && u->dialog.kind==DU_DLG_PROGRESS && !u->dialog_owned ? u->dialog.box :
        (struct du_rect){0,0,c->width,c->height};
    u->dirty=0; u->update_count=0; u->frame_count=0;
    for (unsigned i=0;i<u->copied_count;i++) du_region_add(u->frames,&u->frame_count,u->copied[i]);
    u->copied_count=0;
    /* fx-owned-dialogs: the dialog in its own window is painted by
     * du_render_dialog; the main window keeps its focus cue while a modeless
     * dialog is open and shows no menu or overlay of the dialog. */
    int owned=u->dialog_shown && !u->dialog_view;
    const struct du_menu_item *popup=u->popup; unsigned cascades=u->cascades;
    if (owned && u->popup_in_dialog) { u->popup=NULL; u->cascades=0; }
    for (unsigned n=0;n<count;n++) {
        struct du_rect repaint=rects[n];
        du_region_add(u->frames,&u->frame_count,repaint);
        struct du_rect holes[4]; unsigned hole_count=0;
        for (unsigned i=0;i<u->count && !u->dialog_only && hole_count<4;i++) {
            const struct du_widget *w=&u->widgets[i];
            if (!w->hidden && (w->kind==DU_LISTVIEW || w->kind==DU_TREE) && w->box.w>0 && w->box.h>0) holes[hole_count++]=w->box;
        }
        c->clip=repaint; fill_face(c,repaint,holes,hole_count);
        for (unsigned i=0;i<u->count && !u->dialog_only;i++) {
            struct du_widget *w=&u->widgets[i];
            if (w->hidden) continue;
            c->clip=du_intersection(repaint,w->box);
            if (c->clip.w>0 && c->clip.h>0) du_draw_widget(u,w,u->focus==(int)i && (!u->dialog.kind || owned));
        }
        c->clip=repaint;
        if (!u->dialog_only && u->paint) u->paint(u,u->user);
        c->clip=repaint; if (!u->dialog_only) du_draw_masked_caret(u);
        c->clip=repaint; if (!u->dialog_only) du_draw_menus(u);
        if (!u->dialog_owned) {
            /* fx-owned-dialogs-2: the dialogs below the current one first,
             * inactive, then the current one above them. */
            if (u->dialog_depth) { c->clip=repaint; draw_parents(u); }
            c->clip=repaint; du_draw_dialog(u);
            if (u->dialog.kind && u->popup) { c->clip=repaint; du_draw_menus(u); }
        }
        c->clip=repaint; du_draw_overlays(u);
    }
    u->popup=popup; u->cascades=cascades;
    u->rendered=(struct du_rect){0};
    for (unsigned i=0;i<u->frame_count;i++) u->rendered=i ? covering(u->rendered,u->frames[i]) : u->frames[i];
    c->clip=(struct du_rect){0,0,c->width,c->height};
    DESK_TEXT_AUDIT_CANVAS(c->pixels,c->width,c->height);
}

/* fx-owned-dialogs: the dialog's own window, whole (the glue presents only
 * the pixels that changed): its face, controls, its pop-up menu and its
 * overlays (open combo box list, tooltip, What's This? text). */
void du_render_dialog(struct du_ui *u)
{
    du_dialog_unpark(u);
    if (!u->dialog_shown) return;
    du_fit_labels(u);       /* fx-l10nfit: before the view's coordinates are entered */
    int entered=du_view_enter(u);
    struct du_canvas *c=&u->canvas;
    struct du_rect all={0,0,c->width,c->height};
    struct du_rect repaint=u->dialog_dirty==2 ? du_active_text_caret(u) : all;
    c->clip=repaint; du_fill(c,repaint,DU_FACE);
    if (u->dialog.kind) { c->clip=repaint; du_draw_dialog(u); }
    if (u->popup && u->popup_in_dialog && !u->popup_windows) {
        /* Only the pop-up: the menu bar belongs to the main window. */
        unsigned menus=u->menu_count; u->menu_count=0;
        c->clip=all; du_draw_menus(u); u->menu_count=menus;
    }
    c->clip=all; du_draw_overlays(u);
    c->clip=all;
    u->dialog_dirty=0;
    du_view_leave(u,entered);
}

/* fx-owned-dialogs-2: the window of dialog `level` below the current one:
 * that dialog alone, with its own active state, none of the current
 * dialog's menus or overlays. */
void du_render_dialog_level(struct du_ui *u, unsigned level)
{
    if (level>=u->dialog_depth) return;
    struct du_dialog_level *l=u->dialog_stack[level];
    if (!l->shown || !l->canvas.pixels) return;
    if (u->dialog_view) du_view_leave(u,1);
    struct du_widget *combo=u->combo_open; int tip=u->tip.visible, help=u->help_tip.visible;
    const struct du_menu_item *popup=u->popup; int popup_in=u->popup_in_dialog, help_in=u->help_tip_in_dialog;
    struct du_canvas canvas=u->dialog_canvas; int shown=u->dialog_shown, focused=u->dialog_focused, dirty=u->dialog_dirty;
    u->combo_open=NULL; u->tip.visible=0; u->help_tip.visible=0; u->popup=NULL; u->popup_in_dialog=u->help_tip_in_dialog=0;
    du_dialog_level_swap(u,level);
    u->dialog_canvas=l->canvas; u->dialog_shown=1; u->dialog_focused=l->focused;
    du_render_dialog(u);
    du_dialog_level_swap(u,level);
    u->dialog_canvas=canvas; u->dialog_shown=shown; u->dialog_focused=focused; u->dialog_dirty=dirty;
    u->combo_open=combo; u->tip.visible=tip; u->help_tip.visible=help; u->popup=popup;
    u->popup_in_dialog=popup_in; u->help_tip_in_dialog=help_in;
    l->dirty=0;
}

/* ---- per-widget input ---- */
static void toggle(struct du_ui *u, struct du_widget *w)
{
    if (w->kind == DU_RADIO) {
        struct du_widget *items = u->widgets; unsigned count = u->count;
        for (unsigned i = 0; i < u->dialog.count; i++) if (w == &u->dialog.items[i]) {
            items = u->dialog.items; count = u->dialog.count; break;
        }
        for (unsigned i = 0; i < count; i++)
            if (items[i].kind == DU_RADIO && items[i].total == w->total) { if (items[i].value) du_invalidate(u,items[i].box); items[i].value=0; }
        w->value = 1;
    } else w->value = !w->value;
    du_invalidate(u,w->box);
    du_post(u, DU_EV_CHANGE, w->id, w->value);
}

static struct du_rect ta_caret(struct du_widget *w)
{ du_ta_fit(w->data,w->box); return du_ta_caret(w->data,w->box); }
static void ta_changed(struct du_ui *u, struct du_widget *w, struct du_textarea before, struct du_rect caret)
{
    struct du_textarea *ta=w->data;
    struct du_rect body={w->box.x+DU_TA_PAD+(ta->line_numbers ? 42 : 0),w->box.y+DU_TA_PAD,
        w->box.w-2*DU_TA_PAD-DU_TA_BAR-(ta->line_numbers ? 42 : 0),
        w->box.h-2*DU_TA_PAD-(ta->wrap ? 0 : DU_TA_BAR)};
    if (ta->revision!=before.revision) { du_invalidate(u,w->box); return; }
    int selection=ta->cursor!=ta->anchor || before.cursor!=before.anchor;
    int moved=ta->cursor!=before.cursor || ta->anchor!=before.anchor;
    int scrolled=ta->top!=before.top || ta->left!=before.left;
    if (!moved && !scrolled) return;
    if (ta->top!=before.top || ta->left!=before.left) {
        int dx=((int)before.left-(int)ta->left)*DU_TA_CELL_W,dy=((int)before.top-(int)ta->top)*DU_TA_CELL_H;
        /* Padding and partial cells are fixed background, not retained text.
         * Moving them would copy glyph tails into the top/bottom margin. */
        struct du_rect cells=du_intersection(body,(struct du_rect){body.x+DU_TA_PAD,body.y+DU_TA_PAD,
            (int)ta->cols*DU_TA_CELL_W,(int)ta->rows*DU_TA_CELL_H});
        du_scroll(u,cells,dx,dy);
        du_invalidate(u,(struct du_rect){body.x,body.y,body.w,cells.y-body.y});
        du_invalidate(u,(struct du_rect){body.x,cells.y+cells.h,body.w,body.y+body.h-cells.y-cells.h});
        du_invalidate(u,(struct du_rect){body.x,cells.y,cells.x-body.x,cells.h});
        du_invalidate(u,(struct du_rect){cells.x+cells.w,cells.y,body.x+body.w-cells.x-cells.w,cells.h});
        caret.x+=dx; caret.y+=dy;
        du_invalidate(u,(struct du_rect){w->box.x+w->box.w-DU_TA_BAR-2,w->box.y,DU_TA_BAR+2,w->box.h});
        if (!ta->wrap) du_invalidate(u,(struct du_rect){w->box.x,w->box.y+w->box.h-DU_TA_BAR-2,w->box.w,DU_TA_BAR+2});
        if (ta->line_numbers) du_invalidate(u,(struct du_rect){w->box.x+2,w->box.y+2,42,body.h});
    }
    if (selection) {
        if (moved) {
            unsigned first=du_ta_visual_line_of(ta,ta->cursor,NULL),last=first;
            unsigned rows[]={du_ta_visual_line_of(ta,ta->anchor,NULL),du_ta_visual_line_of(&before,before.cursor,NULL),du_ta_visual_line_of(&before,before.anchor,NULL)};
            for (unsigned i=0;i<3;i++) { if(rows[i]<first)first=rows[i];if(rows[i]>last)last=rows[i]; }
            int y=w->box.y+4+((int)first-(int)ta->top-1)*DU_TA_CELL_H;
            du_invalidate(u,du_intersection(body,(struct du_rect){body.x,y,body.w,((int)last-(int)first+3)*DU_TA_CELL_H}));
        }
    } else {
        du_invalidate(u,du_intersection(caret,body));
        du_invalidate(u,du_intersection(ta_caret(w),body));
    }
}

int du_widget_wheel(struct du_ui *u, struct du_widget *w, int detents)
{
    active_wheel_lines=u->input_wheel_lines;
    if (w->disabled || w->hidden || !detents || !active_wheel_lines) return 0;
    int changed=0;
    switch (w->kind) {
    case DU_LISTVIEW: case DU_TREE: {
        int v=w->scroll,h=w->hscroll; changed=du_list_wheel(w,detents);
        if (changed) du_list_scrolled(u,w,v,h);
        return changed;
    }
    case DU_TEXTAREA:
        if (w->data) {
            struct du_rect caret=ta_caret(w); struct du_textarea before=*(struct du_textarea *)w->data;
            changed=du_ta_wheel(w->data,w->box,detents);
            if (changed) ta_changed(u,w,before,caret);
        }
        return changed;
    case DU_TRACKBAR: return du_trackbar_wheel(u,w,detents);
    case DU_CANVAS:
        if (!w->wheel_events) return 0;
        du_emit(u, (struct du_event){.type = DU_EV_POINTER, .id = w->id, .index = DU_POINTER_WHEEL, .x = detents, .y = u->mouse_y ? u->mouse_y : 1});
        return 1;
    case DU_SCROLLBAR: {
        int next=du_wheel_value(w->value,detents,w->total,w->page);
        changed=next!=w->value; w->value=next;
        if (changed) du_post(u,DU_EV_CHANGE,w->id,w->value);
        break;
    }
    default: break;
    }
    if (changed) du_invalidate(u,w->box);
    return changed;
}

int du_widget_hwheel(struct du_ui *u, struct du_widget *w, int detents)
{
    if (w->disabled || w->hidden || !detents) return 0;
    switch (w->kind) {
    case DU_LISTVIEW: case DU_TREE: {
        int v=w->scroll,h=w->hscroll,changed=du_list_hwheel(w,detents);
        if (changed) du_list_scrolled(u,w,v,h);
        return changed;
    }
    case DU_CANVAS:
        if (!w->wheel_events) return 0;
        du_emit(u, (struct du_event){.type = DU_EV_POINTER, .id = w->id, .index = DU_POINTER_HWHEEL, .x = detents, .y = u->mouse_y ? u->mouse_y : 1});
        return 1;
    default: return 0;
    }
}
int du_widget_key(struct du_ui *u, struct du_widget *w, unsigned code)
{
    if (w->disabled) return 0;
    if ((code==DU_KEY_MENU || (code==DU_KEY_F10 && u->modifiers==DU_SHIFT)) &&
        du_text_menu(u,w,1,0,0)) return 1;
    switch (w->kind) {
    case DU_EDIT: return du_edit_key(u, w, code);
    case DU_LISTVIEW: case DU_TREE: return du_list_key(u, w, code);
    case DU_TEXTAREA: {
        struct du_textarea *ta = w->data;
        if (!ta) return 0;
        du_ta_fit(ta, w->box);
        struct du_rect caret=ta_caret(w); struct du_textarea before=*ta;
        unsigned ch = du_key_char(u, code);
        int changed=0;
        if(ch) {unsigned count=u->input_text_ready ? u->input_text_count : 1;for(unsigned k=0;k<count;k++)changed|=du_ta_text(ta,u->input_text_ready ? u->input_text[k] : ch);}
        else changed=du_ta_key(ta,code,u->modifiers);
        if(!changed)return 0;
        ta_changed(u,w,before,caret);
        du_post(u, DU_EV_CHANGE, w->id, 0);
        return 1;
    }
    case DU_COMBO: return du_combo_key(u, w, code);
    case DU_TRACKBAR: return du_trackbar_key(u, w, code);
    case DU_BUTTON: case DU_TOOLBUTTON:
        if (code == DU_KEY_SPACE || code == DU_KEY_ENTER) { du_post(u, DU_EV_ACTIVATE, w->id, 0); return 1; }
        return 0;
    case DU_CHECKBOX: case DU_RADIO:
        if (w->kind == DU_RADIO && !(u->modifiers & (DU_CTRL | DU_ALT)) &&
            (code == DU_KEY_LEFT || code == DU_KEY_UP || code == DU_KEY_RIGHT || code == DU_KEY_DOWN)) {
            struct du_widget *items = u->widgets; unsigned count = u->count; int dialog = 0;
            for (unsigned i = 0; i < u->dialog.count; i++) if (&u->dialog.items[i] == w) {
                items = u->dialog.items; count = u->dialog.count; dialog = 1; break;
            }
            int at = (int)(w - items), next = -1, wrap = -1;
            int back = code == DU_KEY_LEFT || code == DU_KEY_UP;
            for (unsigned i = 0; i < count; i++) {
                if (items[i].kind != DU_RADIO || items[i].total != w->total || !du_focusable(&items[i])) continue;
                if (wrap < 0 || (back ? nav_before(items,wrap,(int)i) : nav_before(items,(int)i,wrap))) wrap = (int)i;
                if (back ? nav_before(items,(int)i,at) : nav_before(items,at,(int)i))
                    if (next < 0 || (back ? nav_before(items,next,(int)i) : nav_before(items,(int)i,next))) next = (int)i;
            }
            if (next < 0) next = wrap;
            if (next >= 0) {
                du_invalidate(u,w->box);
                if (dialog) u->dialog.focus = next; else du_focus(u,items[next].id);
                toggle(u,&items[next]);
            }
            return 1;
        }
        if (code != DU_KEY_SPACE) return 0;
        toggle(u, w); return 1;
    case DU_TABS:
        if (!w->count || (code != DU_KEY_LEFT && code != DU_KEY_RIGHT && code != DU_KEY_HOME && code != DU_KEY_END)) return 0;
        select_tab(u, w, code == DU_KEY_HOME ? 0 : code == DU_KEY_END ? (int)w->count - 1 :
                   (int)(w->active + (code == DU_KEY_LEFT ? w->count - 1 : 1)) % (int)w->count);
        return 1;
    default: return 0;
    }
}

int du_widget_press(struct du_ui *u, struct du_widget *w, int button, int x, int y)
{
    if (w->disabled) return 1;
    if (button==2 && du_text_menu(u,w,0,x,y)) return 1;
    switch (w->kind) {
    case DU_CANVAS:
        if (w->drag) return 1;
        w->drag = button;
        du_emit(u, (struct du_event){.type = DU_EV_POINTER, .id = w->id, .index = DU_POINTER_DOWN, .key = (unsigned)button, .x = x, .y = y});
        return 1;
    case DU_BUTTON: case DU_TOOLBUTTON: case DU_CHECKBOX: case DU_RADIO:
        if (button != 1) return 1;
        w->pressed = 1; w->hot = 1;
        w->drag = w->kind == DU_TOOLBUTTON && w->dropdown > 0 && x >= w->box.x + w->box.w - w->dropdown ? 2 : 1;
        if (w->drag == 2) { w->pressed = 0; du_post(u, DU_EV_CHANGE, w->id, 1); }
        return 1;
    case DU_EDIT:
        if (button == 1) {
            size_t anchor = w->anchor;
            du_edit_press_at(w, x, y, 1);
            du_select_click(&w->selection, w->text, w->cursor, (u->modifiers & DU_SHIFT) != 0,
                            u->now, x, y, &anchor, &w->cursor);
            w->anchor = anchor; w->drag = 1; du_invalidate(u,w->box);
        } else if (button == 2) du_emit(u, (struct du_event){.type = DU_EV_CONTEXT, .id = w->id, .index = -1, .x = x, .y = y});
        return 1;
    case DU_TEXTAREA:
        if (button == 2) du_emit(u, (struct du_event){.type = DU_EV_CONTEXT, .id = w->id, .index = -1, .x = x, .y = y});
        else if (button==1 && w->data) {
            struct du_rect caret=ta_caret(w); struct du_textarea before=*(struct du_textarea *)w->data;
            if (du_ta_mouse_down(w->data,w->box,x,y,u->modifiers,u->now)) { ta_changed(u,w,before,caret); du_post(u,DU_EV_CHANGE,w->id,0); }
        }
        return 1;
    case DU_LISTVIEW: case DU_TREE: return du_list_press(u, w, button, x, y);
    case DU_COMBO: return du_combo_press(u, w, button, x, y);
    case DU_TRACKBAR: return du_trackbar_press(u, w, button, x, y);
    case DU_UPDOWN: return du_updown_press(u, w, button, x, y);
    case DU_SCROLLBAR: {
        if (button != 1) return 1;
        struct du_sb s = widget_sb(w); int part = du_sb_part(&s, x, y);
        w->pressed = 1; w->hot = 1; w->drag = part;
        if (part == 3) w->drag_offset = du_sb_grab(&s, x, y);
        else if (part) { int v = du_sb_apply(&s, part); if (v != w->value) { w->value = v; du_post(u, DU_EV_CHANGE, w->id, v); } }
        return 1;
    }
    case DU_SPLITTER:
        if (button == 1) { w->drag = 1; w->drag_offset = (w->vertical ? x - w->box.x : y - w->box.y); }
        return 1;
    case DU_TABS:
        if (button == 1) {
            int closing = du_tabs_close_hit(w, x, y);
            if (closing >= 0) { du_emit(u, (struct du_event){.type = DU_EV_CANCEL, .id = w->id, .index = closing}); return 1; }
            select_tab(u, w, du_tabs_hit(w, x, y));
        }
        return 1;
    default: return 0;
    }
}

void du_widget_motion(struct du_ui *u, struct du_widget *w, int x, int y)
{
    switch (w->kind) {
    case DU_CANVAS:
        du_emit(u, (struct du_event){.type = DU_EV_POINTER, .id = w->id, .index = DU_POINTER_MOVE, .key = (unsigned)w->drag, .x = x, .y = y});
        break;
    case DU_BUTTON: case DU_TOOLBUTTON: case DU_CHECKBOX: case DU_RADIO: {
        int hot = du_contains(w->box, x, y);
        if (hot != w->hot) { w->hot = (uint8_t)hot; du_invalidate(u,w->box); }
        break;
    }
    case DU_TRACKBAR: du_trackbar_motion(u, w, x, y); break;
    case DU_UPDOWN: du_updown_motion(u, w, x, y); break;
    case DU_TABS: {
        int box = tabs_closable(w) ? du_tabs_close_hit(w, x, y) + 1 : 0;
        if (box != w->value) { w->value = box; du_invalidate(u, w->box); }
        break;
    }
    case DU_COMBO: case DU_EDIT: if (w->drag) {
        du_edit_press_at(w, x, y, 1);
        du_select_drag(&w->selection, w->text, w->cursor, &w->anchor, &w->cursor);
        du_invalidate(u,w->box);
    } break;
    case DU_TEXTAREA: if (w->data) {
        struct du_rect caret=ta_caret(w); struct du_textarea before=*(struct du_textarea *)w->data;
        if (du_ta_mouse_move(w->data,w->box,x,y)) { ta_changed(u,w,before,caret); du_post(u,DU_EV_CHANGE,w->id,0); }
    } break;
    case DU_LISTVIEW: case DU_TREE: du_list_motion(u, w, x, y); break;
    case DU_SCROLLBAR:
        if (w->drag == 3) {
            struct du_sb s = widget_sb(w); int v = du_sb_drag(&s, x, y, w->drag_offset);
            if (v != w->value) { w->value = v; du_post(u, DU_EV_CHANGE, w->id, v); }
        } else {
            unsigned hot=du_sb_part(&(struct du_sb){w->box,w->vertical,w->value,w->total,w->page},x,y)==w->drag;
            if (hot!=w->hot) { w->hot=(uint8_t)hot; du_invalidate(u,w->box); }
        }
        break;
    case DU_SPLITTER:
        if (w->drag) du_post(u, DU_EV_CHANGE, w->id, w->vertical ? x - w->drag_offset : y - w->drag_offset);
        break;
    default: break;
    }
}

void du_widget_release(struct du_ui *u, struct du_widget *w, int button, int x, int y)
{
    if (w->kind == DU_CANVAS) {
        if (w->drag != button) return;
        w->drag = 0;
        du_emit(u, (struct du_event){.type = DU_EV_POINTER, .id = w->id, .index = DU_POINTER_UP, .key = (unsigned)button, .x = x, .y = y});
        return;
    }
    if (button == 2 && (w->kind == DU_LISTVIEW || w->kind == DU_TREE)) {
        if (w->drag == 52 || w->drag == 53) du_list_release(u, w);
        return;
    }
    if (button != 1) return;
    if (w->kind == DU_TRACKBAR) { du_trackbar_release(u, w); return; }
    if (w->kind == DU_UPDOWN) { du_updown_release(u, w); return; }
    if (w->kind == DU_COMBO) { w->pressed = 0; w->drag = 0; du_invalidate(u, w->box); return; }
    int fire = (w->kind == DU_BUTTON || w->kind == DU_TOOLBUTTON) && w->pressed && w->drag == 1 && du_contains(w->box, x, y) && !w->disabled;
    int flip = (w->kind == DU_CHECKBOX || w->kind == DU_RADIO) && w->pressed && du_contains(w->box, x, y) && !w->disabled;
    if (w->kind == DU_LISTVIEW || w->kind == DU_TREE) du_list_release(u, w);
    if (w->kind == DU_TEXTAREA && w->data) du_ta_mouse_up(w->data);
    w->pressed = 0; w->drag = 0; w->hot = (uint8_t)du_contains(w->box, x, y);
    du_invalidate(u,w->box);
    if (fire) du_post(u, DU_EV_ACTIVATE, w->id, 0);
    if (flip) toggle(u, w);
}


/* ---- G15: What's This? and F1 help ----
 * Windows 98 (RK-vmm, RK-keys): F1 opens the program's help topic (WM_HELP);
 * Shift+F1 and the dialog "?" button turn the pointer into a question-mark
 * cursor and the next click shows the control's What's This? text. Hover
 * tooltips are the G16 tooltips of controls.c; du_tooltip sets their text. */
struct du_widget *du_tooltip(struct du_ui *u, int id, const char *tip)
{
    struct du_widget *w = du_get(u, id);
    if (w) du_set_tip(w, tip);
    return w;
}
void du_help_topic(struct du_ui *u, const char *topic) { if (u) u->help_topic = topic; }
int du_help(struct du_ui *u, const char *topic)
{
    if (!u || !u->help_open) return -ENOSYS;
    return u->help_open(u, topic ? topic : u->help_topic, u->help_ctx);
}
int du_about(struct du_ui *u, const char *name, const char *text)
{
    if (!u || !u->about_open) return -ENOSYS;
    return u->about_open(u, name, text, u->help_ctx);
}
void du_context_help(struct du_ui *u, int on)
{
    if (!u) return;
    on = on != 0;
    du_tip_hide(u); du_help_tip_hide(u);
    if (u->whats_this == on) return;
    u->whats_this = on; u->menu_armed = 0;
}

/* A click in What's This? mode: WM_HELP for the control (HELPINFO_WINDOW),
 * then its text in a popup unless the program handled it. */
static void context_click(struct du_ui *u)
{
    struct du_widget *w = du_dialog_active(u) ? du_dialog_item_at(u, u->mouse_x, u->mouse_y) :
        du_hit(u, u->mouse_x, u->mouse_y) >= 0 ? &u->widgets[du_hit(u, u->mouse_x, u->mouse_y)] : NULL;
    u->whats_this = 0; u->help_consumed = 0;
    du_emit(u, (struct du_event){.type=DU_EV_HELP,.id=w?w->id:0,.index=DU_HELP_CONTEXT,
                                 .x=u->mouse_x,.y=u->mouse_y,.text=w?w->help:NULL});
    if (!u->help_consumed && w && w->help && w->help[0]) du_help_tip_show(u, w->help);
}

/* F1 (WM_HELP from the keyboard): the focused control's id; the default
 * action opens the program's topic. Returns 0 when the program has no topic
 * and no handler, so F1 stays an ordinary key. */
static int help_key(struct du_ui *u)
{
    const struct du_widget *f = u->focus >= 0 && (unsigned)u->focus < u->count ? &u->widgets[u->focus] : NULL;
    if (!u->help_topic) return 0;
    if (du_dialog_active(u)) f = u->dialog.focus >= 0 && (unsigned)u->dialog.focus < u->dialog.count ? &u->dialog.items[u->dialog.focus] : NULL;
    u->help_consumed = 0;
    du_emit(u, (struct du_event){.type=DU_EV_HELP,.id=f?f->id:0,.index=DU_HELP_F1,.text=f?f->help:NULL});
    if (!u->help_consumed) (void)du_help(u, NULL);
    return 1;
}

/* ---- dispatch ---- */
static void focus_next(struct du_ui *u, int back)
{
    int next = du_nav_next(u->widgets,u->count,u->focus,back);
    if (next >= 0) {
        du_focus(u,u->widgets[next].id); du_nav_select(&u->widgets[next]);
        du_invalidate(u,u->widgets[next].box);
    }
}

static void key_down(struct du_ui *u, unsigned code)
{
    du_tip_hide(u); du_help_tip_hide(u);
    /* G15: What's This? waits for a click; Esc cancels, other keys are ignored. */
    if (u->whats_this) { if (code == DU_KEY_ESC) du_context_help(u, 0); return; }
    if (code == DU_KEY_F1 && !(u->modifiers & (DU_CTRL | DU_ALT))) {
        if (u->modifiers & DU_SHIFT) { du_context_help(u, 1); return; }
        if (help_key(u)) return;
    }
    /* fx-explorerkeys: the application's own translation first (deskui.h key_filter). */
    if (u->key_filter && u->key_filter(u, code, u->key_filter_ctx)) return;
    if (u->combo_open) { du_combo_overlay_key(u, code); return; }
    if (u->menu >= 0 || u->popup) {
        if (u->popup && du_dialog_active(u)) du_dialog_menu_key(u, code); else du_menu_key(u, code);
        return;
    }
    if (du_dialog_active(u)) { du_dialog_key(u, code); return; }
    if (code == DU_KEY_F10 && !(u->modifiers & ~DU_SHIFT)) {
        if (u->modifiers & DU_SHIFT) { /* Shift+F10: context menu of the focus */ }
        else { du_menu_open(u, 0, 1); return; }
    }
    if ((u->modifiers & DU_ALT) && !(u->modifiers & DU_CTRL) && !u->keys[DU_KEY_RALT]) {
        unsigned saved = u->modifiers; u->modifiers = 0;
        unsigned ch = du_key_char(u, code); u->modifiers = saved;
        if (ch && du_menu_mnemonic(u, ch)) return;
        int next = du_nav_mnemonic(u->widgets,u->count,u->focus,ch);
        if (next >= 0) {
            struct du_widget *b = &u->widgets[next];
            du_focus(u,b->id);
            du_nav_select(b);
            du_invalidate(u,b->box);
            if (b->kind == DU_BUTTON || b->kind == DU_TOOLBUTTON) du_post(u,DU_EV_ACTIVATE,b->id,0);
            else if (b->kind == DU_CHECKBOX || b->kind == DU_RADIO) toggle(u,b);
            return;
        }
    }
    struct du_widget *f = u->focus >= 0 && (unsigned)u->focus < u->count ? &u->widgets[u->focus] : NULL;
    if (f && (f->hidden || f->disabled)) f = NULL;
    if (code == DU_KEY_ENTER && !(u->modifiers & (DU_CTRL | DU_ALT)) &&
        !(f && (f->kind == DU_BUTTON || f->kind == DU_TOOLBUTTON || f->kind == DU_TEXTAREA || f->kind == DU_CANVAS))) {
        for (unsigned i = 0; i < u->count; i++) {
            struct du_widget *b = &u->widgets[i];
            if (b->kind == DU_BUTTON && b->def && du_focusable(b)) { du_post(u,DU_EV_ACTIVATE,b->id,0); return; }
        }
    }
    if (f && (code==DU_KEY_MENU || (code==DU_KEY_F10 && u->modifiers==DU_SHIFT)) && du_text_menu(u,f,1,0,0)) return;
    if (f && f->kind==DU_EDIT && du_edit_key(u,f,code)) return;
    if (f && f->kind==DU_COMBO && f->editable && du_combo_key(u,f,code)) return;
    if (f && code != DU_KEY_TAB && f->kind == DU_TEXTAREA && f->data && ((struct du_textarea *)f->data)->readonly &&
        du_widget_key(u, f, code)) return;
    if (code && du_menu_accelerator(u, code)) return;
    /* f2-33: Ctrl+Tab, Ctrl+Shift+Tab, Ctrl+PgDn/PgUp cycle the first visible tab control. */
    if ((u->modifiers & DU_CTRL) && !(u->modifiers & DU_ALT) && (code == DU_KEY_TAB || code == DU_KEY_PGUP || code == DU_KEY_PGDN))
        for (unsigned i = 0; i < u->count; i++) {
            struct du_widget *t = &u->widgets[i];
            if (t->kind != DU_TABS || t->hidden || t->disabled || !t->count) continue;
            int back = code == DU_KEY_PGUP || (code == DU_KEY_TAB && (u->modifiers & DU_SHIFT));
            select_tab(u, t, (int)(t->active + (back ? t->count - 1 : 1)) % (int)t->count);
            return;
        }
    if (code == DU_KEY_TAB && !(u->modifiers & (DU_CTRL | DU_ALT)) && !(f && f->accepts_tab && (f->kind == DU_TEXTAREA || f->kind == DU_CANVAS))) { focus_next(u, (u->modifiers & DU_SHIFT) != 0); return; }
    if (f && (code == DU_KEY_MENU || (code == DU_KEY_F10 && u->modifiers == DU_SHIFT)) && (f->kind == DU_LISTVIEW || f->kind == DU_TREE)) {
        struct du_rect r = f->count && f->active < f->count ? du_list_label(f, f->active) : du_list_body(f);
        du_emit(u, (struct du_event){.type = DU_EV_CONTEXT, .id = f->id, .index = f->count ? (int)f->active : -1,
                                     .x = r.x + 8, .y = r.y + r.h, .keyboard = 1});
        return;
    }
    if (f && du_widget_key(u, f, code)) return;
    unsigned characters=u->input_text_ready ? u->input_text_count : 1;
    for(unsigned k=0;k<characters;k++)
        du_emit(u,(struct du_event){.type=DU_EV_KEY,.id=f ? f->id : 0,.key=code,
            .ch=u->input_text_ready ? u->input_text[k] : du_key_char(u,code)});
}

void du_key_replay(struct du_ui *u, unsigned code, unsigned modifiers, int altgr, const unsigned *text, unsigned count)
{
    if (!u || code > 0x200 || count > 2 || (!code && !count)) return;
    unsigned saved_modifiers = u->modifiers, saved_ready = u->input_text_ready, saved_count = u->input_text_count;
    unsigned saved_text[2] = {u->input_text[0], u->input_text[1]};
    uint8_t saved_altgr = u->keys[DU_KEY_RALT];
    u->modifiers = modifiers & (DU_SHIFT | DU_CTRL | DU_ALT); u->keys[DU_KEY_RALT] = (uint8_t)(altgr != 0);
    u->input_text_ready = count != 0; u->input_text_count = count;
    for (unsigned k = 0; k < count; k++) u->input_text[k] = text[k];
    key_down(u, code);
    u->modifiers = saved_modifiers; u->keys[DU_KEY_RALT] = saved_altgr;
    u->input_text_ready = saved_ready; u->input_text_count = saved_count;
    u->input_text[0] = saved_text[0]; u->input_text[1] = saved_text[1];
}

void du_input(struct du_ui *u, const struct ciuki_input_event *e)
{
    du_dialog_unpark(u);
    if (e->monotonic_ns > u->now) u->now = e->monotonic_ns;
    if ((e->type==CIUKI_INPUT_KEY && e->value) || e->type==CIUKI_INPUT_TEXT ||
        (e->type==CIUKI_INPUT_BUTTON && e->value) || (e->type==CIUKI_INPUT_MOTION && u->buttons))
        du_caret_restart(u);
    if (e->type==CIUKI_INPUT_CONSUMER) {
        if (e->lost_count==CIUKI_HID_VERSION && e->value==1 &&
            (unsigned)e->code>=CIUKI_CONSUMER_PLAY_PAUSE && (unsigned)e->code<=CIUKI_CONSUMER_PREVIOUS)
            du_emit(u,(struct du_event){.type=DU_EV_CONSUMER,.key=(unsigned)e->code});
        return;
    }
    if (e->type == CIUKI_INPUT_RESYNC) { u->input_dead=0;du_release(u); return; }
    if (e->type == CIUKI_INPUT_KEY) {
        if (e->code < 0 || e->code > 0x200) return;
        unsigned code = (unsigned)e->code;
        u->keys[code] = (uint8_t)(e->value != 0);
        u->modifiers = (u->keys[DU_KEY_LSHIFT] || u->keys[DU_KEY_RSHIFT] ? DU_SHIFT : 0) |
                       (u->keys[DU_KEY_LCTRL] || u->keys[DU_KEY_RCTRL] ? DU_CTRL : 0) |
                       (u->keys[DU_KEY_LALT] || u->keys[DU_KEY_RALT] ? DU_ALT : 0);
        if (code == DU_KEY_RALT) return;
        if (code == DU_KEY_LALT) {
            if (e->value == 1) u->menu_armed = 1;
            else if (!e->value && u->menu_armed && !du_dialog_active(u)) {
                u->menu_armed = 0;
                if (u->menu >= 0 || u->popup) du_menu_close(u); else if (u->menu_count) du_menu_open(u, 0, 1);
            }
            return;
        }
        if (!e->value) return;
        u->menu_armed = 0; du_tip_hide(u);
        if (code == DU_KEY_CAPS && e->value == 1) { u->caps = !u->caps; return; }
        if (code == DU_KEY_LSHIFT || code == DU_KEY_RSHIFT || code == DU_KEY_LCTRL || code == DU_KEY_RCTRL) return;
        if (u->key_wait) {
            du_help_tip_hide(u); u->input_dead=0;
            du_emit(u,(struct du_event){.type=DU_EV_KEY,.id=du_focused(u),.key=code});
            return;
        }
        struct du_widget *hot=NULL;
        if (du_dialog_active(u) && u->dialog.focus>=0 && (unsigned)u->dialog.focus<u->dialog.count)
            hot=&u->dialog.items[u->dialog.focus];
        else if (u->focus>=0 && (unsigned)u->focus<u->count) hot=&u->widgets[u->focus];
        if (hot && hot->hotkey_capture && code!=DU_KEY_TAB && code!=DU_KEY_ENTER && code!=DU_KEY_ESC && code!=DU_KEY_SPACE) {
            if (du_dialog_active(u)) du_dialog_key(u,code); else du_hotkey_key(u,hot,code);
            return;
        }
        unsigned ch=du_key_char(u,code);
        u->input_text_count=ciuki_input_compose_layout((int)u->input_layout,&u->input_dead,ch,ciuki_input_dead((int)u->input_layout,code,(u->modifiers&DU_SHIFT ? CIUKI_KEYMAP_SHIFT : 0) | (u->keys[0x138] ? CIUKI_KEYMAP_ALTGR : 0) | (u->caps ? CIUKI_KEYMAP_CAPS : 0)),u->input_text);
        if(ch && !u->input_text_count)return;
        u->input_text_ready=ch!=0;
        key_down(u, code);u->input_text_ready=0;
        return;
    }
    if (e->type == CIUKI_INPUT_TEXT) {
        /* Ordinary text derives from KEY events. Committed numeric Alt and
         * injected Unicode have no printable key edge to derive from. */
        if (ciuki_input_committed(e->source,e->sequence,e->generation) && e->code>=32 && e->code!=127 && e->code<=0x10ffff &&
            !(e->code>=0xd800 && e->code<=0xdfff)) {
            u->input_text_ready=1; u->input_text_count=1; u->input_text[0]=(unsigned)e->code;
            u->input_dead=0; key_down(u,0); u->input_text_ready=0;
        }
        return;
    }
    if (e->type == CIUKI_INPUT_WHEEL) {
        du_tip_hide(u);
        if (u->combo_open) { du_combo_overlay_wheel(u,e->value); return; }
        if (du_dialog_active(u)) { du_dialog_wheel(u,e->value); return; }
        if (u->menu>=0 || u->popup || u->capture>=0) return;
        int hit=du_hit(u,u->mouse_x,u->mouse_y);
        if (hit>=0) du_widget_wheel(u,&u->widgets[hit],e->value);
        return;
    }
    if (e->type == CIUKI_INPUT_HWHEEL) {   /* fx-usbhid */
        du_tip_hide(u);
        if (u->combo_open || du_dialog_active(u) || u->menu>=0 || u->popup || u->capture>=0) return;
        int hit=du_hit(u,u->mouse_x,u->mouse_y);
        if (hit>=0) du_widget_hwheel(u,&u->widgets[hit],e->value);
        return;
    }
    if (e->type == CIUKI_INPUT_MOTION) {
        u->mouse_x = e->value; u->mouse_y = e->value2;
        if (u->combo_open) { du_combo_overlay_motion(u); return; }
        if (u->menu >= 0 || u->popup) { du_menu_motion(u); return; }
        if (u->capture >= 0 && (unsigned)u->capture < u->count) { du_widget_motion(u, &u->widgets[u->capture], u->mouse_x, u->mouse_y); return; }
        if (du_dialog_active(u)) { du_dialog_motion(u); return; }
        int hit = du_hit(u, u->mouse_x, u->mouse_y);
        if (!u->help_tip.visible) du_tip_motion(u, hit >= 0 ? &u->widgets[hit] : NULL);   /* What's This? stays until a click or key */
        if (hit != u->hover) {
            if (u->hover>=0 && (unsigned)u->hover<u->count) {
                struct du_widget *old=&u->widgets[u->hover];
                if (old->hot) { old->hot=0; du_invalidate(u,old->box); }
                /* Give an application canvas one leave motion to erase its
                 * own hover overlay without repainting the entire widget. */
                if ((old->kind==DU_CANVAS || tabs_closable(old)) && !old->disabled) du_widget_motion(u,old,u->mouse_x,u->mouse_y);
            }
            u->hover = hit;
        }
        if (hit >= 0 && (u->widgets[hit].kind == DU_TOOLBUTTON || u->widgets[hit].kind == DU_BUTTON) &&
            !u->widgets[hit].hot && !u->widgets[hit].disabled) { u->widgets[hit].hot = 1; du_invalidate(u,u->widgets[hit].box); }
        if (hit >= 0 && (u->widgets[hit].kind == DU_CANVAS || tabs_closable(&u->widgets[hit])) && !u->widgets[hit].disabled)
            du_widget_motion(u, &u->widgets[hit], u->mouse_x, u->mouse_y);
        return;
    }
    if (e->type != CIUKI_INPUT_BUTTON || e->code < 1 || e->code > 3) return;
    int button = e->code;
    unsigned bit = 1u << (button - 1);
    if (e->value) u->buttons |= bit; else u->buttons &= ~bit;
    du_tip_hide(u);
    if (e->value) { du_help_tip_hide(u); if (u->whats_this) { context_click(u); return; } }
    if (u->combo_open) { du_combo_overlay_button(u, button, e->value != 0); return; }
    if (u->popup && du_dialog_active(u)) { du_dialog_menu_button(u,button,e->value != 0); return; }
    if (du_dialog_active(u)) { if (e->value) du_dialog_press(u, button); else du_dialog_release(u, button); return; }
    if (e->value) {
        /* A second button cannot steal an application's drawing capture. */
        if (u->capture >= 0 && (unsigned)u->capture < u->count &&
            u->widgets[u->capture].kind == DU_CANVAS && u->widgets[u->capture].drag) return;
        if (du_menu_press(u, button)) return;
        int hit = du_hit(u, u->mouse_x, u->mouse_y);
        if (hit < 0) {
            if (button == 2) du_emit(u, (struct du_event){.type = DU_EV_CONTEXT, .id = 0, .index = -1});
            return;
        }
        struct du_widget *w = &u->widgets[hit];
        if (du_focusable(w) && w->kind != DU_TOOLBUTTON) { if (u->focus != hit) { if (u->focus>=0) du_invalidate(u,u->widgets[u->focus].box); du_invalidate(u,w->box); } u->focus = hit; }
        if (button == 1 || (w->kind == DU_CANVAS && !w->drag) ||
            (button == 2 && (w->kind == DU_LISTVIEW || w->kind == DU_TREE) && w->file_drag)) u->capture = hit;
        du_widget_press(u, w, button, u->mouse_x, u->mouse_y);
    } else {
        if (du_menu_release(u, button)) return;
        if (u->capture >= 0 && (unsigned)u->capture < u->count) {
            int captured = u->capture;
            const struct du_widget *cw = &u->widgets[captured];
            int list_right = button == 2 && (cw->kind == DU_LISTVIEW || cw->kind == DU_TREE) && cw->file_drag;
            if ((cw->kind == DU_CANVAS && cw->drag == button) || (cw->kind != DU_CANVAS && button == 1) || list_right) u->capture = -1;
            else if (button != 1 && cw->kind != DU_CANVAS) return;
            du_widget_release(u, &u->widgets[captured], button, u->mouse_x, u->mouse_y);
        }
    }
}

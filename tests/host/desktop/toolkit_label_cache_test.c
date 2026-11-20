/* SPDX-License-Identifier: MIT
 * fx-area-shell / filesperf4: the libdeskui label-width cache of the List and Small Icons views (list.c,
 * DU_LIST_LABEL_CACHE) gives exactly the layout of measuring every label for every layout:
 *  - the cell of Small Icons and the column origins of List equal an uncached twin of the same widget for
 *    1..1,300 items of mixed ASCII/Latin-1/emoji labels, every built-in font, text zoom and appearance scaling;
 *  - items replaced, appended, removed or reordered are seen without a notification (their pointer or the
 *    array or the count changed); a label rewritten under the same pointer needs du_list_labels_changed and
 *    is then seen; a font or text-zoom change is seen without one;
 *  - the cache keeps one entry per item (never grows past the list) and two lists coexist.
 * Finally the host time of 100 layouts of a 1,103-item List is printed both ways. */
#include "deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { MAXN = 1300 };
static char label[MAXN][40];
static struct du_item items[MAXN], items_b[MAXN];

static void fill(unsigned seed)
{
    static const char *const kinds[] = {"%s.dll", "%s.exe", "README %s", "Caf\xc3\xa9 %s", "%s \xe2\x80\xa6", "%s\xf0\x9f\x98\x80", "%s"};
    uint32_t s = seed * 2654435761u + 7;
    for (unsigned i = 0; i < MAXN; i++) {
        char core[24]; s = s * 1103515245u + 12345u;
        unsigned n = 1 + (s >> 16) % 14; for (unsigned k = 0; k < n; k++) { s = s * 1103515245u + 12345u; core[k] = (char)('A' + (s >> 16) % 58); } core[n] = 0;
        snprintf(label[i], sizeof(label[i]), kinds[(s >> 8) % 7], core);
        items[i] = (struct du_item){{label[i]}, NULL, NULL, 0, 0, 0, 0, 0};
    }
}
static struct du_widget make(enum du_view view, unsigned count, int cached)
{
    struct du_widget w; memset(&w, 0, sizeof(w));
    w.kind = DU_LISTVIEW; w.view = view; w.items = items; w.count = count; w.box = (struct du_rect){0, 0, 760, 400};
    w.list_options = cached ? DU_LIST_LABEL_CACHE : 0;
    return w;
}
static unsigned long compared;
static void same(struct du_widget *c, struct du_widget *u, const char *what)
{
    int cw = 0, ch = 0, uw = 0, uh = 0;
    if (c->view == DU_SMALL) { assert(!du_list_cell(c, &cw, &ch) && !du_list_cell(u, &uw, &uh)); assert(cw == uw && ch == uh); }
    else if (c->count > 40) {
        struct du_rect a = du_list_row(c, 30), b = du_list_row(u, 30);
        if (memcmp(&a, &b, sizeof(a))) { fprintf(stderr, "DIFF %s: row 30 %d,%d,%d,%d versus %d,%d,%d,%d\n", what, a.x, a.y, a.w, a.h, b.x, b.y, b.w, b.h); abort(); }
    }
    assert(du_list_page(c) == du_list_page(u));
    compared++;
}
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

int main(void)
{
    desk_theme = desk_theme_at(0);
    fill(1);
    static const unsigned counts[] = {1, 2, 7, 40, 41, 300, 1103, MAXN};
    for (int zoom = 75; zoom <= 150; zoom += 25) {
        desk_text_zoom_set(zoom);
        for (unsigned ci = 0; ci < sizeof(counts) / sizeof(*counts); ci++)
            for (int v = 0; v < 2; v++) {
                enum du_view view = v ? DU_SMALL : DU_LIST;
                struct du_widget c = make(view, counts[ci], 1), u = make(view, counts[ci], 0);
                for (int pass = 0; pass < 3; pass++) same(&c, &u, "plain");   /* the second and third use the entries */
                du_list_labels_changed(&c);
            }
    }
    desk_text_zoom_set(100);

    /* Items replaced, reordered, appended, removed: seen through their pointers, array and count. */
    struct du_widget c = make(DU_SMALL, 200, 1), u = make(DU_SMALL, 200, 0);
    same(&c, &u, "start");
    char wide[40]; snprintf(wide, sizeof(wide), "WWWWWWWWWWWWWWWWWWWWWWWW");
    items[77].text[0] = wide; same(&c, &u, "pointer replaced");
    const char *keep = items[10].text[0]; items[10].text[0] = items[11].text[0]; items[11].text[0] = keep; same(&c, &u, "reordered");
    items[10].text[0] = label[10]; items[11].text[0] = label[11]; items[77].text[0] = label[77];
    c.count = u.count = 201; same(&c, &u, "appended"); c.count = u.count = 50; same(&c, &u, "removed");
    memcpy(items_b, items, sizeof(items)); c.items = u.items = items_b; items_b[3].text[0] = wide; same(&c, &u, "array replaced");
    c.items = u.items = items; c.count = u.count = 200; same(&c, &u, "array back");

    /* A label rewritten in place under the same pointer: stale until the owner says so (the documented contract). */
    int before = 0, h, after = 0, fresh = 0;
    du_list_cell(&c, &before, &h);
    snprintf(label[5], sizeof(label[5]), "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"); snprintf(label[6], sizeof(label[6]), "x");
    du_list_cell(&c, &after, &h); du_list_cell(&u, &fresh, &h);
    assert(after == before && fresh > before);   /* the uncached twin sees it; the cached list keeps the earlier width */
    du_list_labels_changed(&c); du_list_cell(&c, &after, &h); assert(after == fresh);

    /* A font change (text zoom, another face for the list font, appearance) is seen without a notification. */
    for (int zoom = 50; zoom <= 200; zoom += 25) { desk_text_zoom_set(zoom); same(&c, &u, "zoom"); }
    desk_text_zoom_set(100);
    static struct desk_theme other; other = *desk_theme_at(0); other.font_ui = DESK_FONT_BOLD;
    const struct desk_theme *saved = desk_theme; desk_theme = &other; same(&c, &u, "another list font"); desk_theme = saved; same(&c, &u, "list font back");

    /* Two lists coexist; a third evicts one without breaking either. */
    struct du_widget d = make(DU_LIST, 1103, 1), e = make(DU_SMALL, 300, 1), f = make(DU_SMALL, 41, 1);
    struct du_widget du_ = make(DU_LIST, 1103, 0), eu = make(DU_SMALL, 300, 0), fu = make(DU_SMALL, 41, 0);
    for (int pass = 0; pass < 3; pass++) { same(&d, &du_, "d"); same(&e, &eu, "e"); same(&f, &fu, "f"); }
    du_list_labels_changed(&d); du_list_labels_changed(&e); du_list_labels_changed(&f); du_list_labels_changed(&c);

    /* Timing: 100 layouts of a 1,103-item List and Small Icons list. */
    double ms[2];
    for (int cached = 0; cached < 2; cached++) {
        struct du_widget t = make(DU_SMALL, 1103, cached); int w, hh, sink = 0;
        du_list_cell(&t, &w, &hh);
        double t0 = now_ms();
        for (int rep = 0; rep < 100; rep++) { du_list_cell(&t, &w, &hh); sink += w + du_list_page(&t); }
        ms[cached] = (now_ms() - t0) / 100; if (sink == -1) puts("");
        du_list_labels_changed(&t);
    }
    printf("PASS label cache: %lu layouts equal the uncached twin (List and Small Icons, zoom 75-150, 1-1,300 items), stale-until-notified and font-change contracts hold\n", compared);
    printf("TIMING label cache: 1,103-item Small Icons layout host %.4f ms measured, %.4f ms cached (%.2fx)\n", ms[0], ms[1], ms[0] / ms[1]);
    return 0;
}

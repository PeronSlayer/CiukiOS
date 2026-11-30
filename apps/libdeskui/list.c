/* SPDX-License-Identifier: MIT
 * List view (Details, Large Icons, Small Icons, List, Thumbnails) and tree view. */
#include "internal.h"
#include "../desktop/utf8_match.h"
#include <string.h>
#include <stdlib.h>

#define HEADER_H 18
#define CELL_W 76
#define CELL_H 68
#define THUMB_CELL 96
#define SB (desk_appearance_active ? desk_metric(AP_SCROLLBAR,16) : 16)
static int grid(enum du_view v) { return v == DU_ICONS || v == DU_THUMBS || v == DU_TILES; }
/* filesperf3: a virtual list's owner completes an item before its texts are read (du_widget.item_shown). */
static void shown(struct du_widget *w, unsigned i) { if ((w->kind == DU_LISTVIEW || w->kind == DU_TREE) && w->item_shown) w->item_shown(w, i, w->item_ctx); }
static size_t wrap_line(int font, const char *s, int room);
static int cell_w(const struct du_widget *w)
{
    if (w->view==DU_TILES) {
        /* Reserve the scrollbar before choosing columns: adding it must not
         * squeeze a translated caption or change the grid's column count. */
        int available=w->box.w-4-SB, need=240;
        if (available<4) available=4;
        for (unsigned i=0;i<w->count;i++) for (unsigned col=0;col<2;col++) {
            if (!col) shown((struct du_widget *)w,i);
            const char *text=w->items[i].text[col];
            int width=text ? du_text_width(text)+44 : 0;
            if (width>need) need=width;
        }
        int cols=available/need;
        return cols>1 ? available/cols : available;
    }
    if (w->view==DU_THUMBS) return THUMB_CELL;
    int width=CELL_W;
    /* Opt-in folder grids reserve two complete caption lines, including
     * translated applet names. Every cell keeps the same width and origin. */
    if (w->wrap && w->view==DU_ICONS) {
        for (unsigned i=0;i<w->count;i++) {
            const char *text=w->items[i].text[0];
            if (!text) continue;
            for (;;) {
                const char *p=text;
                for (int line=0;line<2 && *p;line++) {
                    p+=wrap_line(desk_theme->font_ui,p,width-12);
                    while (*p==' ') p++;
                }
                if (!*p || width>=w->box.w-4) break;
                width+=4;
            }
        }
    }
    return width;
}
static int cell_h(const struct du_widget *w) { return w->view == DU_TILES ? 48 : w->view == DU_THUMBS ? THUMB_CELL : CELL_H; }

struct layout {
    struct du_rect body, area, header;
    struct du_sb v, h;
    int has_v, has_h, rows, cols, visible, colw, gutter;
};

/* fx-w98ui (design language, "Lists"): a List, Small Icons or Details row
 * keeps the 16 px icon slot only when some item has a small icon. A list of
 * plain text (schemes, fonts, regions, sound events) starts its labels
 * under the column header caption instead of 20 px to its right. */
#define LIST_ICON_GUTTER 20
#define LIST_TEXT_GUTTER 4
static int owner_widest(const struct du_widget *w);
static int list_gutter(const struct du_widget *w)
{
    if (w->kind != DU_LISTVIEW) return LIST_ICON_GUTTER;
    if (owner_widest(w) >= 0) return LIST_ICON_GUTTER;   /* fx-bigfolders round 3: a virtual list's items are not all filled; its rows have icons */
    for (unsigned i = 0; i < w->count; i++) if (w->items[i].icon16) return LIST_ICON_GUTTER;
    return LIST_TEXT_GUTTER;
}

/* filesperf4: List and Small Icons need the widest label for every layout (render, hit test, scroll, page size).
 * A list whose owner opted in with DU_LIST_LABEL_CACHE keeps each label's width: an item's entry is valid while
 * its text pointer, the item array, the item count and the font's metrics key are unchanged; the owner calls
 * du_list_labels_changed when a label's text can change under the same pointer (a rename, a new language), as
 * Windows 98's list view keeps the widths it measured until LVM_SETITEMTEXT/LVM_UPDATE says otherwise.
 * Results are identical to measuring every label (label_cache_test.c). Per thread, two lists. */
#define LABEL_CACHE_SLOTS 2
#define LABEL_UNKNOWN 0xffffu
struct label_cache {
    const struct du_widget *widget; const struct du_item *items; unsigned count, capacity;
    int font; uint64_t key, tick;
    const char **text; uint16_t *width;
};
/* Per process: the host replay models processes with threads, so the host build keeps one copy per
 * thread (as client.c and clipboard.c); CiukiOS has no compiler TLS and each process has its own copy. */
#ifndef DU_PROCESS_LOCAL
#ifdef __linux__
#define DU_PROCESS_LOCAL _Thread_local
#else
#define DU_PROCESS_LOCAL
#endif
#endif
static DU_PROCESS_LOCAL struct label_cache label_caches[LABEL_CACHE_SLOTS];
static DU_PROCESS_LOCAL uint64_t label_tick;
static void label_cache_drop(struct label_cache *c)
{ free(c->text); free(c->width); memset(c, 0, sizeof(*c)); }
void du_list_labels_changed(const struct du_widget *w)
{
    for (unsigned i = 0; i < LABEL_CACHE_SLOTS; i++) if (label_caches[i].widget == w) label_cache_drop(&label_caches[i]);
}
static struct label_cache *label_cache_of(const struct du_widget *w)
{
    struct label_cache *free_slot = NULL, *oldest = &label_caches[0];
    for (unsigned i = 0; i < LABEL_CACHE_SLOTS; i++) {
        struct label_cache *c = &label_caches[i];
        if (c->widget == w) return c;
        if (!c->widget) free_slot = c;
        if (c->tick < oldest->tick) oldest = c;
    }
    struct label_cache *c = free_slot ? free_slot : oldest;
    label_cache_drop(c); c->widget = w;
    return c;
}
static int label_width(const char *text) { return text && text[0] ? du_text_width(text) : 0; }
static int widest_uncached(const struct du_widget *w)
{
    int widest = 0;
    for (unsigned i = 0; i < w->count; i++) { int t = label_width(w->items[i].text[0]); if (t > widest) widest = t; }
    return widest;
}
/* The widget's cache entry, rebuilt (all widths unknown) when its items, count, font or metrics key changed;
 * NULL when the list did not opt in or memory is short (the caller then measures every label). */
static struct label_cache *label_cache_ready(const struct du_widget *w)
{
    if (!(w->list_options & DU_LIST_LABEL_CACHE) || w->kind != DU_LISTVIEW || !w->count) return NULL;
    struct label_cache *c = label_cache_of(w);
    int font = desk_theme->font_ui; uint64_t key = desk_text_metrics_key(font);
    if (c->items != w->items || c->count != w->count || c->font != font || c->key != key) {
        if (c->capacity < w->count) {
            free(c->text); free(c->width); c->text = NULL; c->width = NULL; c->capacity = 0;
            c->text = calloc(w->count, sizeof(*c->text)); c->width = malloc(w->count * sizeof(*c->width));
            if (!c->text || !c->width) { label_cache_drop(c); return NULL; }
            c->capacity = w->count;
        } else memset(c->text, 0, w->count * sizeof(*c->text));
        for (unsigned i = 0; i < w->count; i++) c->width[i] = LABEL_UNKNOWN;
        c->widget = w; c->items = w->items; c->count = w->count; c->font = font; c->key = key;
    }
    c->tick = ++label_tick;
    return c;
}
/* fx-bigfolders round 3: the widest label an owner gave (du_list_labels_widest), per list; kept apart from the label
 * caches (two per thread, reused by other lists), so it is never lost while its list shows the same items. */
#define OWNER_WIDEST_SLOTS 8
struct owner_widest { const struct du_widget *widget; const struct du_item *items; unsigned count; int widest; uint64_t tick; };
static DU_PROCESS_LOCAL struct owner_widest owner_widths[OWNER_WIDEST_SLOTS];
void du_list_labels_widest(const struct du_widget *w, int widest)
{
    struct owner_widest *slot = NULL, *oldest = &owner_widths[0];
    for (unsigned i = 0; i < OWNER_WIDEST_SLOTS && !slot; i++) if (owner_widths[i].widget == w) slot = &owner_widths[i];
    if (widest < 0) { if (slot) memset(slot, 0, sizeof(*slot)); return; }
    for (unsigned i = 0; i < OWNER_WIDEST_SLOTS && !slot; i++) if (!owner_widths[i].widget) slot = &owner_widths[i];
    for (unsigned i = 0; i < OWNER_WIDEST_SLOTS; i++) if (owner_widths[i].tick < oldest->tick) oldest = &owner_widths[i];
    if (!slot) slot = oldest;
    *slot = (struct owner_widest){w, w->items, w->count, widest > 4000 ? 4000 : widest, ++label_tick};
}
/* Another font keeps the owner's value until it gives the new one: measuring instead would read labels the owner has
 * not completed. */
static int owner_widest(const struct du_widget *w)
{
    if (w->kind != DU_LISTVIEW) return -1;
    for (unsigned i = 0; i < OWNER_WIDEST_SLOTS; i++) {
        const struct owner_widest *o = &owner_widths[i];
        if (o->widget == w) return o->items == w->items && o->count == w->count ? o->widest : -1;
    }
    return -1;
}
/* fx-bigfolders round 4: freely positioned icons by row (DU_LIST_POSITIONS_INDEX): order lists the items by the row of
 * their top edge (a counting sort, index order within a row), row_start[r] the first of row r; rows is the lowest
 * bottom row (compute's extent). Valid while the list shows the same positions array, count and row unit, until the
 * owner says the positions changed. picked: the items near the shown rows, in index order (as the full walk visits
 * them: the same drawing order and hit priority). */
#define POSITION_INDEX_SLOTS 2
struct position_index {
    const struct du_widget *widget; const struct du_icon_position *positions; unsigned count; int unit, valid;
    unsigned rows, *order, *row_start, capacity, row_capacity, *picked, picked_capacity; uint64_t tick;
};
static DU_PROCESS_LOCAL struct position_index position_indexes[POSITION_INDEX_SLOTS];
void du_list_positions_changed(const struct du_widget *w)
{
    for (unsigned i = 0; i < POSITION_INDEX_SLOTS; i++) if (position_indexes[i].widget == w) position_indexes[i].valid = 0;
}
static int position_unit(const struct du_widget *w) { return w->view == DU_ICONS ? CELL_H : DU_ROW; }
static struct position_index *position_index(const struct du_widget *w)
{
    if (!(w->list_options & DU_LIST_POSITIONS_INDEX) || w->kind != DU_LISTVIEW || !w->icon_positions || !w->count ||
        (w->view != DU_ICONS && w->view != DU_SMALL)) return NULL;
    struct position_index *x = NULL, *oldest = &position_indexes[0];
    for (unsigned i = 0; i < POSITION_INDEX_SLOTS && !x; i++) if (position_indexes[i].widget == w) x = &position_indexes[i];
    for (unsigned i = 0; i < POSITION_INDEX_SLOTS && !x; i++) if (!position_indexes[i].widget) x = &position_indexes[i];
    for (unsigned i = 0; i < POSITION_INDEX_SLOTS; i++) if (position_indexes[i].tick < oldest->tick) oldest = &position_indexes[i];
    if (!x) { x = oldest; x->valid = 0; }
    x->tick = ++label_tick;
    int unit = position_unit(w);
    if (x->valid && x->widget == w && x->positions == w->icon_positions && x->count == w->count && x->unit == unit) return x;
    x->widget = w; x->valid = 0;
    unsigned n = w->count, rows = 0;
    for (unsigned i = 0; i < n; i++) { int y = w->icon_positions[i].y; unsigned r = y > 0 ? (unsigned)(y / unit) : 0u; if (r + 1 > rows) rows = r + 1; }
    if (n > x->capacity) {
        unsigned *v = realloc(x->order, (size_t)n * sizeof(*v)); if (!v) return NULL;
        x->order = v; x->capacity = n;
    }
    if (rows + 1 > x->row_capacity) {
        unsigned *v = realloc(x->row_start, (size_t)(rows + 1) * sizeof(*v)); if (!v) return NULL;
        x->row_start = v; x->row_capacity = rows + 1;
    }
    memset(x->row_start, 0, (size_t)(rows + 1) * sizeof(*x->row_start));
    for (unsigned i = 0; i < n; i++) { int y = w->icon_positions[i].y; x->row_start[(y > 0 ? (unsigned)(y / unit) : 0u) + 1]++; }
    for (unsigned r = 0; r < rows; r++) x->row_start[r + 1] += x->row_start[r];
    for (unsigned i = 0; i < n; i++) {   /* row_start[r] runs ahead while filling: restored below */
        int y = w->icon_positions[i].y; unsigned r = y > 0 ? (unsigned)(y / unit) : 0u;
        x->order[x->row_start[r]++] = i;
    }
    for (unsigned r = rows; r > 0; r--) x->row_start[r] = x->row_start[r - 1];
    x->row_start[0] = 0;
    x->positions = w->icon_positions; x->count = n; x->unit = unit; x->rows = rows; x->valid = 1;
    return x;
}
static int unsigned_order(const void *a, const void *b) { unsigned x = *(const unsigned *)a, y = *(const unsigned *)b; return x < y ? -1 : x > y; }
/* The items whose top row is in [from, to), in index order, into the index's picked array: their count, or -1 (no
 * index or no memory: the caller visits every item). */
static int position_pick(const struct du_widget *w, long from, long to)
{
    struct position_index *x = position_index(w);
    if (!x) return -1;
    if (from < 0) from = 0;
    if (to > (long)x->rows) to = (long)x->rows;
    if (to < from) to = from;
    unsigned a = x->row_start[from], b = x->row_start[to], m = b - a;
    if (m > x->picked_capacity) {
        unsigned *v = realloc(x->picked, (size_t)m * sizeof(*v)); if (!v) return -1;
        x->picked = v; x->picked_capacity = m;
    }
    if (m) memcpy(x->picked, x->order + a, (size_t)m * sizeof(*x->picked));
    if (m > 1) qsort(x->picked, m, sizeof(*x->picked), unsigned_order);
    return (int)m;
}
static const unsigned *position_picked(const struct du_widget *w)
{
    for (unsigned i = 0; i < POSITION_INDEX_SLOTS; i++) if (position_indexes[i].widget == w) return position_indexes[i].picked;
    return NULL;
}
static int widest_label(const struct du_widget *w)
{
    int owner = owner_widest(w);
    if (owner >= 0) return owner;
    struct label_cache *c = label_cache_ready(w);
    if (!c) return widest_uncached(w);
    int widest = 0;
    for (unsigned i = 0; i < w->count; i++) {
        const char *text = w->items[i].text[0];
        if (c->width[i] == LABEL_UNKNOWN || c->text[i] != text) {
            int t = label_width(text);
            c->text[i] = text; c->width[i] = (uint16_t)(t > 4000 ? 4000 : t);   /* the layout clamps far below this */
        }
        if (c->width[i] > widest) widest = c->width[i];
    }
    return widest;
}
/* filesperf5: the owner keeps widths with its own rows (Files: with a kept folder's rows), so a revisit does not
 * measure the labels again. The widths are only worth what they were measured with: a seed carries the metrics key
 * of its measurement and is refused when the font, size or appearance is another; the owner vouches for the text
 * of each item it gives a width for (Files compares a hash of the label). */
int du_list_labels_seed(const struct du_widget *w, uint64_t key, int (*width)(void *ctx, unsigned index, const char *text), void *ctx)
{
    if (!width || key != desk_text_metrics_key(desk_theme->font_ui)) return -1;
    struct label_cache *c = label_cache_ready(w);
    if (!c) return -1;
    int given = 0;
    for (unsigned i = 0; i < w->count; i++) {
        if (c->width[i] != LABEL_UNKNOWN && c->text[i] == w->items[i].text[0]) continue;
        const char *text = w->items[i].text[0];
        int t = width(ctx, i, text);
        if (t < 0) continue;
        c->text[i] = text; c->width[i] = (uint16_t)(t > 4000 ? 4000 : t); given++;
    }
    return given;
}
unsigned du_list_labels_export(const struct du_widget *w, uint64_t *key, void (*store)(void *ctx, unsigned index, const char *text, unsigned width), void *ctx)
{
    int font = desk_theme->font_ui; uint64_t now = desk_text_metrics_key(font); unsigned given = 0;
    if (!store || !(w->list_options & DU_LIST_LABEL_CACHE)) return 0;
    for (unsigned s = 0; s < LABEL_CACHE_SLOTS; s++) {
        const struct label_cache *c = &label_caches[s];
        if (c->widget != w || c->items != w->items || c->count != w->count || c->font != font || c->key != now || !c->width) continue;
        if (key) *key = now;   /* before the first store: the owner compares it with the key of the widths it holds */
        for (unsigned i = 0; i < w->count; i++) {
            if (c->width[i] == LABEL_UNKNOWN || c->text[i] != w->items[i].text[0]) continue;
            store(ctx, i, c->text[i], c->width[i]); given++;
        }
    }
    return given;
}
static int name_width(const struct du_widget *w)
{
    int widest = widest_label(w);
    widest += list_gutter(w) + 2 + 12;
    return widest < 90 ? 90 : widest > 240 ? 240 : widest;
}

/* fx-l10nfit: pixels the widest text of one column needs, so that a page
 * can size a list or a column from its (translated) items. */
int du_list_text_width(const struct du_widget *w, unsigned column)
{
    int widest = 0;
    for (unsigned i = 0; i < w->count && column < DU_COLUMNS; i++) {
        shown((struct du_widget *)w, i);   /* fx-bigfolders round 3: the label too (a virtual list completes items it shows) */
        int t = w->items[i].text[column] ? du_text_width(w->items[i].text[column]) : 0;
        if (t > widest) widest = t;
    }
    return widest;
}

static struct layout compute(const struct du_widget *w)
{
    struct layout l; memset(&l, 0, sizeof(l));
    l.body = (struct du_rect){w->box.x + 2, w->box.y + 2, w->box.w - 4, w->box.h - 4};
    l.area = l.body;
    l.gutter = list_gutter(w);
    int count = (int)w->count;
    if (w->kind == DU_LISTVIEW && w->view == DU_DETAILS) {
        l.header = (struct du_rect){l.body.x, l.body.y, l.body.w, HEADER_H};
        l.area.y += HEADER_H; l.area.h -= HEADER_H;
    }
    if (w->kind == DU_TREE || w->view == DU_DETAILS) {
        l.visible = l.area.h / DU_ROW; if (l.visible < 1) l.visible = 1;
        l.has_v = count > l.visible;
        if (l.has_v) { l.area.w -= SB; if (w->view == DU_DETAILS && w->kind == DU_LISTVIEW) l.header.w -= SB; }
        l.rows = count; l.cols = 1;
        l.v = (struct du_sb){{l.area.x + l.area.w, l.body.y, SB, l.body.h}, 1, w->scroll, count, l.visible};
    } else if (grid(w->view)) {
        l.cols = l.area.w / cell_w(w); if (l.cols < 1) l.cols = 1;
        int rows = (count + l.cols - 1) / l.cols;
        l.visible = l.area.h / cell_h(w); if (l.visible < 1) l.visible = 1;
        if (rows > l.visible) {
            l.has_v = 1; l.area.w -= SB;
            l.cols = l.area.w / cell_w(w); if (l.cols < 1) l.cols = 1;
            rows = (count + l.cols - 1) / l.cols;
        }
        l.rows = rows;
        if (w->view == DU_ICONS && w->icon_positions) {
            const struct position_index *x = position_index(w);   /* round 4: the lowest row from the index */
            if (x) { if ((int)x->rows > l.rows) l.rows = (int)x->rows; }
            else for (unsigned i=0;i<w->count;i++) {
                int bottom=w->icon_positions[i].y/cell_h(w)+1;
                if (bottom>l.rows) l.rows=bottom;
            }
            if (l.rows>l.visible && !l.has_v) { l.has_v=1; l.area.w-=SB; }
            rows=l.rows;
        }
        l.v = (struct du_sb){{l.area.x + l.area.w, l.body.y, SB, l.body.h}, 1, w->scroll, rows, l.visible};
    } else if (w->view == DU_SMALL) {
        /* Small Icons: List's cell (16 px icon, label to the right) laid out row by row, scrolled vertically. */
        l.colw = name_width(w);
        l.cols = l.area.w / l.colw; if (l.cols < 1) l.cols = 1;
        l.visible = l.area.h / DU_ROW; if (l.visible < 1) l.visible = 1;
        int rows = (count + l.cols - 1) / l.cols;
        if (rows > l.visible) {
            l.has_v = 1; l.area.w -= SB;
            l.cols = l.area.w / l.colw; if (l.cols < 1) l.cols = 1;
            rows = (count + l.cols - 1) / l.cols;
        }
        l.rows = rows;
        /* fx-explorer: freely positioned Small Icons (unscrolled pixel
         * positions, like Large Icons) extend the rows to the lowest item. */
        if (w->icon_positions) {
            const struct position_index *x = position_index(w);
            if (x) { if ((int)x->rows > l.rows) l.rows = (int)x->rows; }
            else for (unsigned i=0;i<w->count;i++) {
                int bottom=w->icon_positions[i].y/DU_ROW+1;
                if (bottom>l.rows) l.rows=bottom;
            }
            if (l.rows>l.visible && !l.has_v) { l.has_v=1; l.area.w-=SB; }
            rows=l.rows;
        }
        l.v = (struct du_sb){{l.area.x + l.area.w, l.body.y, SB, l.body.h}, 1, w->scroll, rows, l.visible};
    } else {
        l.colw = name_width(w);
        l.rows = l.area.h / DU_ROW; if (l.rows < 1) l.rows = 1;
        int cols = (count + l.rows - 1) / l.rows;
        if (cols * l.colw > l.area.w) {
            l.has_h = 1; l.area.h -= SB;
            l.rows = l.area.h / DU_ROW; if (l.rows < 1) l.rows = 1;
            cols = (count + l.rows - 1) / l.rows;
        }
        l.cols = cols;
        l.visible = l.area.w / l.colw; if (l.visible < 1) l.visible = 1;
        l.h = (struct du_sb){{l.body.x, l.area.y + l.area.h, l.body.w, SB}, 0, w->hscroll, cols, l.visible};
    }
    if (w->kind==DU_LISTVIEW && w->view==DU_DETAILS && (w->list_options & DU_LIST_SCROLL_COLUMNS)) {
        int total=0;
        for (unsigned c=0;c<w->column_count;c++) total+=w->columns[c].width;
        l.has_h=total>l.area.w;
        if (l.has_h) {
            l.area.h-=SB; l.visible=l.area.h/DU_ROW; if (l.visible<1) l.visible=1;
            if (count>l.visible && !l.has_v) { l.has_v=1; l.area.w-=SB; l.header.w-=SB; }
        }
        l.v=(struct du_sb){{l.area.x+l.area.w,l.body.y,SB,l.body.h-(l.has_h?SB:0)},1,w->scroll,count,l.visible};
        l.h=(struct du_sb){{l.body.x,l.area.y+l.area.h,l.area.w,SB},0,w->hscroll,total,l.area.w};
        l.colw=1;
    }
    if (w->kind==DU_TREE && (w->list_options&DU_LIST_SCROLL_COLUMNS)) {
        int total=0;
        for (unsigned i=0;i<w->count;i++) {
            int width=40+(int)w->items[i].depth*16+du_text_width(w->items[i].text[0] ? w->items[i].text[0] : "");
            if (width>total) total=width;
        }
        l.has_h=total>l.area.w;
        if (l.has_h) {
            l.area.h-=SB; l.visible=l.area.h/DU_ROW; if (l.visible<1) l.visible=1;
            if (count>l.visible && !l.has_v) { l.has_v=1; l.area.w-=SB; }
        }
        l.v=(struct du_sb){{l.area.x+l.area.w,l.body.y,SB,l.body.h-(l.has_h?SB:0)},1,w->scroll,count,l.visible};
        l.h=(struct du_sb){{l.area.x,l.area.y+l.area.h,l.area.w,SB},0,w->hscroll,total,l.area.w};
        l.colw=1;
    }
    return l;
}

struct du_rect du_list_body(const struct du_widget *w) { return compute(w).area; }
/* fx-renameedit: the list's in-place label editor (comctl32 LISTVIEW_EditLabelT: the edit over LVIR_LABEL, the
 * label left undrawn while it is open, LISTVIEW_DrawItemPart). Large Icons and Thumbnails wrap the text at the label's
 * line width (the icon-view edit of the Windows 98 shell); the other views and trees edit on one line. */
static struct du_rect cell(const struct du_widget *, const struct layout *, unsigned);
static struct du_rect label_rect(const struct du_widget *, const struct layout *, unsigned);
static struct du_rect select_bounds(const struct du_widget *, const struct layout *, unsigned);
struct du_rect du_list_label_edit(struct du_widget *w, int index, struct du_widget *edit)
{
    struct du_rect none = {0, 0, 0, 0};
    if (!w || (w->kind != DU_LISTVIEW && w->kind != DU_TREE)) return none;
    if (index < 0 || (unsigned)index >= w->count || !edit) {
        int was = w->tick; w->tick = 0;
        if (was <= 0 || (unsigned)was > w->count) return none;
        struct layout l = compute(w);
        struct du_rect r = select_bounds(w, &l, (unsigned)was - 1);
        return du_intersection(r, l.area);
    }
    du_list_ensure(w, (unsigned)index);
    w->tick = index + 1;
    struct layout l = compute(w);
    struct du_rect label = label_rect(w, &l, (unsigned)index);
    int width = w->kind == DU_LISTVIEW && (w->view == DU_ICONS || w->view == DU_THUMBS) ? cell_w(w) - 2 /* LABEL_PAD */ : 0;
    /* Round 2: the text stays where the label drew it (the list's font; in the icon views its 13 px lines from
     * the label's top + 2, the editor's top being the label's top - 1). */
    du_label_edit_font(edit, -1, width ? 13 : 0, width ? 3 : 0);
    if (width) {   /* the label's own block: its top and the cell's centre */
        struct du_rect r = cell(w, &l, (unsigned)index);
        label.x = r.x; label.w = cell_w(w);
    } else if (w->kind == DU_LISTVIEW && w->view == DU_TILES) {   /* the name line of a tile (drawn at r + 40, r + 5) */
        struct du_rect r = cell(w, &l, (unsigned)index);
        label = (struct du_rect){r.x + 38, r.y + 5 - (DU_ROW - 2 - DU_GLYPH_H) / 2, r.w - 42, DU_ROW - 2};
    }
    return du_label_edit_fit(edit, label, width, l.area);
}
/* fx-explorer: the positioning grid of Large/Small Icons (pixels). */
int du_list_cell(const struct du_widget *w, int *width, int *height)
{
    if (w->kind!=DU_LISTVIEW || (!grid(w->view) && w->view!=DU_SMALL)) return -1;
    if (w->view==DU_SMALL) { *width=name_width(w); *height=DU_ROW; }
    else { *width=cell_w(w); *height=cell_h(w); }
    return 0;
}

void du_list_scrolled(struct du_ui *u, struct du_widget *w, int old_v, int old_h)
{
    struct layout l=compute(w);
    if ((w->list_options & DU_LIST_SCROLL_COLUMNS) && w->view==DU_DETAILS && old_h!=w->hscroll) { du_invalidate(u,w->box); return; }
    int dy=(old_v-w->scroll)*(grid(w->view) && w->kind!=DU_TREE ? cell_h(w) : DU_ROW);
    int dx=(old_h-w->hscroll)*l.colw;
    if (!dx && !dy) return;
    du_scroll(u,l.area,dx,dy);
    if (l.has_v) du_invalidate(u,l.v.box);
    if (l.has_h) du_invalidate(u,l.h.box);
}

int du_list_wheel(struct du_widget *w, int detents)
{
    struct layout l=compute(w);
    int horizontal=w->kind==DU_LISTVIEW && l.has_h && w->view!=DU_DETAILS;
    int *offset=horizontal ? &w->hscroll : &w->scroll;
    int next=du_wheel_value(*offset,detents,horizontal ? l.cols : l.rows,l.visible);
    int changed=next!=*offset;
    *offset=next;
    return changed;
}

/* fx-usbhid: the horizontal wheel (WM_MOUSEHWHEEL in Windows Vista's list
 * view: positive scrolls right). List view moves by columns; details and
 * trees with scrolling columns by SPI_GETWHEELSCROLLCHARS (3) characters
 * of 8 pixels per detent. Nothing happens without a horizontal scroll bar. */
int du_list_hwheel(struct du_widget *w, int detents)
{
    struct layout l=compute(w);
    if (!l.has_h || !detents) return 0;
    int columns=w->kind==DU_LISTVIEW && w->view!=DU_DETAILS;
    int step=columns ? detents : detents*3*8;
    int next=du_sb_clamp(w->hscroll+step,l.h.total,l.h.page);
    int changed=next!=w->hscroll;
    w->hscroll=next;
    return changed;
}
int du_list_page(const struct du_widget *w)
{
    struct layout l = compute(w);
    if (w->kind == DU_TREE || w->view == DU_DETAILS) return l.visible;
    if (grid(w->view) || w->view == DU_SMALL) return l.visible * l.cols;
    return l.rows;
}

static struct du_rect cell(const struct du_widget *w, const struct layout *l, unsigned i)
{
    if (w->kind == DU_LISTVIEW && w->view == DU_DETAILS && (w->list_options & DU_LIST_SCROLL_COLUMNS))
        return (struct du_rect){l->area.x-w->hscroll,l->area.y+((int)i-w->scroll)*DU_ROW,l->h.total>l->area.w?l->h.total:l->area.w,DU_ROW};
    if (w->kind == DU_TREE || w->view == DU_DETAILS)
        return (struct du_rect){l->area.x, l->area.y + ((int)i - w->scroll) * DU_ROW, l->area.w, DU_ROW};
    if (w->view == DU_ICONS && w->icon_positions)
        return (struct du_rect){l->area.x+w->icon_positions[i].x,l->area.y+w->icon_positions[i].y-w->scroll*CELL_H,CELL_W,CELL_H};
    if (grid(w->view))
        return (struct du_rect){l->area.x + (int)i % l->cols * cell_w(w), l->area.y + ((int)i / l->cols - w->scroll) * cell_h(w), cell_w(w), cell_h(w)};
    if (w->view == DU_SMALL && w->icon_positions)
        return (struct du_rect){l->area.x+w->icon_positions[i].x,l->area.y+w->icon_positions[i].y-w->scroll*DU_ROW,l->colw,DU_ROW};
    if (w->view == DU_SMALL)
        return (struct du_rect){l->area.x + (int)i % l->cols * l->colw, l->area.y + ((int)i / l->cols - w->scroll) * DU_ROW, l->colw, DU_ROW};
    return (struct du_rect){l->area.x + ((int)i / l->rows - w->hscroll) * l->colw, l->area.y + (int)i % l->rows * DU_ROW, l->colw, DU_ROW};
}
/* fx-bigfolders: the items whose cells can meet the list area, [first, end): the scroll position and the page give
 * them for every flowed layout (rows of Details and the tree, rows of cells in the grids and Small Icons, columns of
 * List), with one row or column of margin each side; freely positioned icons (icon_positions) may be anywhere, so all
 * of them. Drawing and hit testing visit these instead of computing every cell: 50,000 cells per frame were most of a
 * frame's time in a 50,000-item folder (a virtual list view asks only for the rows it shows: LVN_GETDISPINFO). */
/* Round 4: the items to visit, [first, end) of picked (the positions index's items near the shown rows, in index
 * order) or of the item indices (picked NULL). */
struct visit { const unsigned *picked; unsigned first, end; };
static void visible_range(const struct du_widget *w, const struct layout *l, unsigned *first, unsigned *end);
static struct visit visible_items(const struct du_widget *w, const struct layout *l)
{
    struct visit v = {NULL, 0, 0};
    if ((w->view == DU_ICONS || w->view == DU_SMALL) && w->icon_positions && (w->list_options & DU_LIST_POSITIONS_INDEX)) {
        int m = position_pick(w, (long)w->scroll - 1, (long)w->scroll + l->visible + 2);
        if (m >= 0) { v.picked = position_picked(w); v.end = (unsigned)m; return v; }
    }
    visible_range(w, l, &v.first, &v.end);
    return v;
}
static unsigned visit_item(const struct visit *v, unsigned k) { return v->picked ? v->picked[k] : k; }
static void visible_range(const struct du_widget *w, const struct layout *l, unsigned *first, unsigned *end)
{
    unsigned count = w->count; long from = 0, to = (long)count;
    if (w->kind == DU_TREE || w->view == DU_DETAILS) { from = (long)w->scroll - 1; to = (long)w->scroll + l->visible + 2; }
    else if ((grid(w->view) && !(w->view == DU_ICONS && w->icon_positions)) || (w->view == DU_SMALL && !w->icon_positions)) {
        long cols = l->cols > 0 ? l->cols : 1;
        from = ((long)w->scroll - 1) * cols; to = ((long)w->scroll + l->visible + 2) * cols;
    } else if (w->view == DU_LIST) {
        long rows = l->rows > 0 ? l->rows : 1;
        from = ((long)w->hscroll - 1) * rows; to = ((long)w->hscroll + l->visible + 2) * rows;
    }
    if (from < 0) from = 0;
    if (to > (long)count) to = (long)count;
    if (to < from) to = from;
    *first = (unsigned)from; *end = (unsigned)to;
}
struct du_rect du_list_row(const struct du_widget *w, unsigned index)
{
    struct layout l=compute(w);
    if (index>=w->count) return (struct du_rect){0,0,0,0};
    return du_intersection(cell(w,&l,index),l.area);
}

/* ---- fx-19 rubber band, kept in scroll-independent "virtual" coordinates
 * (list body origin, unscrolled), so the anchor stays on its item while the
 * view auto-scrolls as in the Windows list view. */
static int vstep(const struct du_widget *w) { return w->kind != DU_TREE && grid(w->view) ? cell_h(w) : DU_ROW; }
static int virtual_dx(const struct du_widget *w, const struct layout *l)
{ return -l->area.x + (w->kind == DU_LISTVIEW && w->view == DU_LIST ? w->hscroll * l->colw : w->kind==DU_LISTVIEW && w->view==DU_DETAILS && (w->list_options & DU_LIST_SCROLL_COLUMNS)?w->hscroll:0); }
static int virtual_dy(const struct du_widget *w, const struct layout *l)
{ return -l->area.y + (w->kind == DU_LISTVIEW && w->view == DU_LIST ? 0 : w->scroll * vstep(w)); }
static struct du_rect band_screen(const struct du_widget *w, const struct layout *l)
{
    if (!w->band) return (struct du_rect){0, 0, 0, 0};
    int x0 = w->band_x0 < w->band_x1 ? w->band_x0 : w->band_x1, x1 = w->band_x0 < w->band_x1 ? w->band_x1 : w->band_x0;
    int y0 = w->band_y0 < w->band_y1 ? w->band_y0 : w->band_y1, y1 = w->band_y0 < w->band_y1 ? w->band_y1 : w->band_y0;
    return (struct du_rect){x0 - virtual_dx(w, l), y0 - virtual_dy(w, l), x1 - x0 + 1, y1 - y0 + 1};
}
struct du_rect du_list_band(const struct du_widget *w) { struct layout l = compute(w); return band_screen(w, &l); }


static int tree_x(const struct du_widget *w, const struct layout *l, unsigned depth)
{ return l->area.x + 9 + (int)depth * 16 - ((w->list_options&DU_LIST_SCROLL_COLUMNS)?w->hscroll:0); }

/* fx-cpwrap: Windows 98 large-icon label rules (LVS_ICON text is drawn with
 * DT_WORDBREAK in a rectangle as wide as the icon spacing). Lines are filled
 * greedily and break only at spaces; a single word wider than the cell is the
 * one case broken inside the word. An unselected label is limited to two
 * lines and the second ends with an ellipsis when text remains; a selected
 * (focused) label shows in full, up to DU_LABEL_LINES lines. */
#define DU_LABEL_LINES 6
#define LABEL_PAD 2
/* Bytes of s[0..limit) that start a new line: whole words up to `room`
 * pixels, else as many characters of the first word as fit (at least one). */
static size_t wrap_line(int font, const char *s, int room)
{
    if (desk_text_measure(font, s) <= room) return strlen(s);
    size_t at = 0, best = 0;
    for (;;) {
        size_t word = at;
        while (s[word] && s[word] != ' ') word++;
        size_t chars = 0;
        for (size_t k = 0; k < word; k = du_utf8_next(s, k)) chars++;
        if (!word || desk_text_measure_n(font, s, chars) > room) break;
        best = word;
        if (!s[word]) break;
        at = word + 1;
    }
    if (best) return best;
    size_t fit = desk_text_fit_chars(font, s, room), k = 0, n = 0;
    while (s[k] && n < fit) { k = du_utf8_next(s, k); n++; }
    return k ? k : du_utf8_next(s, 0);
}
size_t du_label_wrap_line(int font, const char *s, int room) { return wrap_line(font, s, room); }
static void wrap_copy(char *dst, const char *s, size_t n)
{
    size_t copy=0;
    while(copy<n) {
        size_t next=du_utf8_next(s,copy);
        if(next>n || next>63) break;
        copy=next;
    }
    memcpy(dst,s,copy);dst[copy]=0;
}
static unsigned wrap(const char *s, char lines[DU_LABEL_LINES][64], int width, int full)
{
    static const char dots[] = "\xe2\x80\xa6";
    int font = desk_theme->font_ui, room = width - LABEL_PAD, limit = full ? DU_LABEL_LINES : 2;
    unsigned n = 0;
    for (unsigned k = 0; k < DU_LABEL_LINES; k++) lines[k][0] = 0;
    while (*s == ' ') s++;
    while (*s && n < (unsigned)limit) {
        int last = n + 1 == (unsigned)limit;
        size_t len = wrap_line(font, s, room);
        const char *next = s + len;
        while (*next == ' ') next++;
        if (last && *next) {
            /* Text remains past the last allowed line: fit it with an ellipsis. */
            int space = room - desk_text_measure(font, dots);
            size_t fit = space > 0 ? desk_text_fit_chars(font, s, space) : 0, k = 0, m = 0;
            while (s[k] && m < fit && k < 56) {
                size_t next=du_utf8_next(s,k);
                if(next>sizeof(lines[n])-sizeof(dots)) break;
                k=next;m++;
            }
            memcpy(lines[n], s, k); strcpy(lines[n] + k, dots); n++; break;
        }
        wrap_copy(lines[n++], s, len);
        s = next;
    }
    if (!n) n = 1;
    return n;
}
/* Does item i show its whole label? Selected items do (the Explorer list
 * view's focused/selected label); the rest are limited to two lines. */
static int label_full(const struct du_widget *w, unsigned i)
{
    return w->items[i].selected || (!w->selection_external && w->selection_active && i == w->active);
}

static struct du_rect label_rect(const struct du_widget *w, const struct layout *l, unsigned i)
{
    shown((struct du_widget *)w, i);   /* fx-bigfolders round 3: a virtual list completes an item before its label is read */
    struct du_rect r = cell(w, l, i);
    const char *name = w->items[i].text[0] ? w->items[i].text[0] : "";
    int tw = du_text_width(name);
    if (w->kind == DU_TREE) {
        int x = tree_x(w, l, w->items[i].depth) + 8 + 16 + 3;
        int room=l->area.x+l->area.w-x;
        int width=tw+4;
        if (width>room) width=room;
        if (width<0) width=0;
        return (struct du_rect){x - 2, r.y + 1, width, DU_ROW - 2};
    }
    if (w->view==DU_TILES)
        return (struct du_rect){r.x+40,r.y+4,r.w-44,r.h-8};
    if (grid(w->view)) {
        char lines[DU_LABEL_LINES][64]; unsigned n = wrap(name, lines, cell_w(w), label_full(w, i));
        int lw = du_text_width(lines[0]); for (unsigned k = 1; k < n; k++) if (du_text_width(lines[k]) > lw) lw = du_text_width(lines[k]);
        return (struct du_rect){r.x + (cell_w(w) - lw) / 2 - 2, r.y + (w->view == DU_THUMBS ? 67 : 38), lw + 4, (int)n * 13 + 3};
    }
    int limit = (w->view == DU_DETAILS ? (w->column_count ? w->columns[0].width : r.w) : l->colw) - l->gutter - 6;
    if (tw > limit) tw = limit;
    return (struct du_rect){r.x + l->gutter, r.y + 1, tw + 4, DU_ROW - 2};
}

struct du_rect du_list_label(const struct du_widget *w, unsigned index)
{
    struct layout l = compute(w);
    if (index >= w->count) return (struct du_rect){l.area.x, l.area.y, 0, 0};
    return label_rect(w, &l, index);
}

/* The item's selectable bounds: icon and label, as the list view's
 * LVIR_SELECTBOUNDS; a band selects every item it touches. */
static struct du_rect select_bounds(const struct du_widget *w, const struct layout *l, unsigned i)
{
    struct du_rect r = cell(w, l, i), lab = label_rect(w, l, i);
    if (w->view==DU_TILES) return r;
    if (w->kind != DU_TREE && grid(w->view)) {
        int size = w->view == DU_THUMBS ? 64 : 32;
        struct du_rect icon = {r.x + (cell_w(w) - size) / 2, r.y + 4, size, size};
        int x0 = icon.x < lab.x ? icon.x : lab.x, x1 = icon.x + icon.w > lab.x + lab.w ? icon.x + icon.w : lab.x + lab.w;
        return (struct du_rect){x0, icon.y, x1 - x0, lab.y + lab.h - icon.y};
    }
    return (struct du_rect){r.x + 2, r.y, lab.x + lab.w - r.x - 2, DU_ROW};
}
int du_list_in_band(const struct du_widget *w, unsigned i)
{
    if (!w->band || i >= w->count) return 0;
    struct layout l = compute(w);
    struct du_rect b = band_screen(w, &l), r = select_bounds(w, &l, i);
    return r.x < b.x + b.w && b.x < r.x + r.w && r.y < b.y + b.h && b.y < r.y + r.h;
}
unsigned du_list_band_hits(const struct du_widget *w, uint8_t *hits)
{
    unsigned n = 0;
    if (!w->band) { memset(hits, 0, w->count); return 0; }
    struct layout l = compute(w);
    struct du_rect b = band_screen(w, &l);
    for (unsigned i = 0; i < w->count; i++) {
        struct du_rect r = select_bounds(w, &l, i);
        hits[i] = r.x < b.x + b.w && b.x < r.x + r.w && r.y < b.y + b.h && b.y < r.y + r.h;
        n += hits[i];
    }
    return n;
}
static int label_hit(const struct du_widget *w, const struct layout *l, unsigned i, int x, int y)
{ return du_contains(select_bounds(w, l, i), x, y); }

int du_list_hit(const struct du_widget *w, int x, int y)
{
    struct layout l = compute(w);
    if (!du_contains(l.area, x, y)) return -1;
    struct visit v = visible_items(w, &l);
    for (unsigned k = v.first; k < v.end; k++) {
        unsigned i = visit_item(&v, k);
        struct du_rect r = cell(w, &l, i);
        if (r.y > l.area.y + l.area.h || r.x > l.area.x + l.area.w) continue;
        if (!du_contains(r, x, y)) continue;
        if (w->kind == DU_TREE) return x >= tree_x(w, &l, w->items[i].depth) + 6 ? (int)i : -1;
        if (w->view==DU_TILES) return (int)i;
        if (grid(w->view)) {
            int size = w->view == DU_THUMBS ? 64 : 32;
            struct du_rect icon = {r.x + (cell_w(w) - size) / 2, r.y + 4, size, size};
            return du_contains(icon, x, y) || du_contains(label_rect(w, &l, i), x, y) ? (int)i : -1;
        }
        if (w->view == DU_LIST || w->view == DU_SMALL) { struct du_rect lab = label_rect(w, &l, i); return x < lab.x + lab.w + 4 ? (int)i : -1; }
        return (int)i;
    }
    return -1;
}

int du_tree_toggle_hit(const struct du_widget *w, int x, int y)
{
    if (w->kind != DU_TREE) return -1;
    struct layout l = compute(w);
    int i = -1; unsigned first, end; visible_range(w, &l, &first, &end);
    for (unsigned n = first; n < end; n++) if (du_contains(cell(w, &l, n), x, y) && du_contains(l.area, x, y)) i = (int)n;
    if (i < 0 || !w->items[i].children) return -1;
    struct du_rect r = cell(w, &l, (unsigned)i);
    int cx = tree_x(w, &l, w->items[i].depth), cy = r.y + DU_ROW / 2;
    return x >= cx - 6 && x <= cx + 6 && y >= cy - 6 && y <= cy + 6 ? i : -1;
}

int du_header_hit(const struct du_widget *w, int x, int y)
{
    if (w->kind != DU_LISTVIEW || w->view != DU_DETAILS) return -1;
    struct layout l = compute(w);
    if (!du_contains(l.header, x, y)) return -1;
    int at = l.header.x-((w->list_options & DU_LIST_SCROLL_COLUMNS)?w->hscroll:0);
    for (unsigned c = 0; c < w->column_count; c++) {
        if (x >= at && x < at + w->columns[c].width) return (int)c;
        at += w->columns[c].width;
    }
    return -1;
}

void du_list_ensure(struct du_widget *w, unsigned index)
{
    struct layout l = compute(w);
    if ((w->kind==DU_TREE || (w->kind==DU_LISTVIEW && w->view==DU_DETAILS)) && (w->list_options & DU_LIST_SCROLL_COLUMNS)) w->hscroll=du_sb_clamp(w->hscroll,l.h.total,l.h.page);
    if (index >= w->count) return;
    if (w->kind == DU_TREE || w->view == DU_DETAILS) {
        if ((int)index < w->scroll) w->scroll = (int)index;
        if ((int)index >= w->scroll + l.visible) w->scroll = (int)index - l.visible + 1;
        w->scroll = du_sb_clamp(w->scroll, (int)w->count, l.visible);
    } else if (grid(w->view) || w->view == DU_SMALL) {
        int row = w->view == DU_ICONS && w->icon_positions ? w->icon_positions[index].y/CELL_H :
                  w->view == DU_SMALL && w->icon_positions ? w->icon_positions[index].y/DU_ROW : (int)index / l.cols;
        if (row < w->scroll) w->scroll = row;
        if (row >= w->scroll + l.visible) w->scroll = row - l.visible + 1;
        w->scroll = du_sb_clamp(w->scroll, l.rows, l.visible);
    } else {
        int col = (int)index / l.rows;
        if (col < w->hscroll) w->hscroll = col;
        if (col >= w->hscroll + l.visible) w->hscroll = col - l.visible + 1;
        w->hscroll = du_sb_clamp(w->hscroll, l.cols, l.visible);
    }
}

/* fx-explorerkeys: keyboard navigation as the Windows 98 list and tree views (Windows 98 Keyboard Guide 1.6.1 and 1.6.2;
 * Wine comctl32 listview.c LISTVIEW_GetNextItem/LISTVIEW_KeyDown and treeview.c TREEVIEW_KeyDown):
 * - Details and trees: Up/Down by one row; Page Up/Down first to the top/bottom visible row, then a screen further.
 * - List (columns): Up/Down by one item, Left/Right by one column, no move where the next column has no such row.
 * - Large/Small Icons, Thumbnails, Tiles arranged in rows: Up/Down by one row and Left/Right within the row (no wrap,
 *   no move past the first or last row); freely positioned icons move to the nearest item in that direction
 *   (LVFI_NEARESTXY from the point one cell away). Page keys move by visible rows in the same column.
 * - Home/End: the first/last item. A list whose owner says no item has the focus (DU_LIST_NO_FOCUS) goes to the first
 *   item (End: the last). A key that cannot move returns -1 (*nav set): the selection is left alone, as GetNextItem -1.
 * - A key the list has no use for is not a navigation key (*nav clear) and reaches the application as DU_EV_KEY, as
 *   before fx-explorerkeys: any key on an empty list, and Left/Right in Details and trees (a tree's own Left/Right run
 *   before this; Files scrolls Details with DU_LIST_SCROLL_COLUMNS). Round 2: the audio player seeks 5 seconds with
 *   Left/Right while its playlist has the focus. */
static int nav_key(unsigned code)
{
    return code == DU_KEY_UP || code == DU_KEY_DOWN || code == DU_KEY_LEFT || code == DU_KEY_RIGHT ||
           code == DU_KEY_PGUP || code == DU_KEY_PGDN || code == DU_KEY_HOME || code == DU_KEY_END;
}
static int nearest_toward(const struct du_widget *w, unsigned from, unsigned code, int cw, int ch)
{
    const struct du_icon_position *p = w->icon_positions;
    int x0 = p[from].x, y0 = p[from].y;
    long tx = x0 + (code == DU_KEY_RIGHT ? cw : code == DU_KEY_LEFT ? -cw : 0);
    long ty = y0 + (code == DU_KEY_DOWN ? ch : code == DU_KEY_UP ? -ch : 0);
    int best = -1; long long best_d = 0;
    for (unsigned i = 0; i < w->count; i++) {
        if (i == from) continue;
        int dx = p[i].x - x0, dy = p[i].y - y0;
        if ((code == DU_KEY_UP && dy >= 0) || (code == DU_KEY_DOWN && dy <= 0) ||
            (code == DU_KEY_LEFT && dx >= 0) || (code == DU_KEY_RIGHT && dx <= 0)) continue;
        long long ex = p[i].x - tx, ey = p[i].y - ty, d = ex * ex + ey * ey;
        if (best < 0 || d < best_d) { best = (int)i; best_d = d; }
    }
    return best;
}
/* Freely positioned icons: the item in the rows (lo, hi] (Page Down) or [lo, hi) (Page Up) farthest from the start,
 * nearest in x; -1 when none. */
static int band_pick(const struct du_widget *w, unsigned from, long lo, long hi, int down)
{
    const struct du_icon_position *p = w->icon_positions;
    int best = -1;
    for (unsigned i = 0; i < w->count; i++) {
        if (i == from) continue;
        long y = p[i].y;
        if (down ? (y <= lo || y > hi) : (y < lo || y >= hi)) continue;
        if (best < 0) { best = (int)i; continue; }
        long by = p[best].y; int dx = abs(p[i].x - p[from].x), bdx = abs(p[best].x - p[from].x);
        if ((down ? y > by : y < by) || (y == by && dx < bdx)) best = (int)i;
    }
    return best;
}
static int list_navigate(const struct du_widget *w, unsigned code, int *nav)
{
    *nav = nav_key(code) && w->count &&
           !((w->kind == DU_TREE || w->view == DU_DETAILS) && (code == DU_KEY_LEFT || code == DU_KEY_RIGHT));
    if (!*nav) return -1;
    struct layout l = compute(w);
    int a = (int)w->active, last = (int)w->count - 1;
    if (a > last) a = last;
    if (code == DU_KEY_HOME) return 0;
    if (code == DU_KEY_END) return last;
    if (w->kind == DU_LISTVIEW && (w->list_options & DU_LIST_NO_FOCUS)) {
        /* No focused item: an arrow goes to the first item; Page Up and Page Down go to the top and bottom item on the
         * screen (Keyboard Guide 1.6.1; Wine LISTVIEW_KeyDown VK_PRIOR/VK_NEXT from nFocusedItem -1), so they start
         * from the first item shown. */
        if (code != DU_KEY_PGUP && code != DU_KEY_PGDN) return 0;
        int cols = l.cols > 0 ? l.cols : 1, rows = l.rows > 0 ? l.rows : 1;
        a = w->view == DU_DETAILS ? (w->scroll > 0 ? w->scroll : 0) :
            w->view == DU_LIST ? (w->hscroll > 0 ? w->hscroll : 0) * rows :
            (w->view == DU_ICONS || w->view == DU_SMALL) && w->icon_positions ? 0 : (w->scroll > 0 ? w->scroll : 0) * cols;
        if (a > last) a = last;
        if (code == DU_KEY_PGUP) return a;
    }
    int down = code == DU_KEY_DOWN || code == DU_KEY_PGDN;
    if (w->kind == DU_TREE || w->view == DU_DETAILS) {
        int page = l.visible > 1 ? l.visible - 1 : 1, top = w->scroll < 0 ? 0 : w->scroll;
        int bottom = top + l.visible - 1; if (bottom > last) bottom = last;
        int n = code == DU_KEY_UP ? a - 1 : code == DU_KEY_DOWN ? a + 1 :
                code == DU_KEY_PGDN ? (a < bottom ? bottom : a + page) : (a > top ? top : a - page);
        if (code == DU_KEY_PGDN && n > last) n = last;
        if (code == DU_KEY_PGUP && n < 0) n = 0;
        return n < 0 || n > last || n == a ? -1 : n;
    }
    if (w->view == DU_LIST) {
        int rows = l.rows > 0 ? l.rows : 1, screen = rows * (l.visible > 0 ? l.visible : 1);
        int first = (w->hscroll > 0 ? w->hscroll : 0) * rows, end = first + screen - 1; if (end > last) end = last;
        int n = code == DU_KEY_UP ? a - 1 : code == DU_KEY_DOWN ? a + 1 : code == DU_KEY_LEFT ? a - rows : code == DU_KEY_RIGHT ? a + rows :
                code == DU_KEY_PGDN ? (a < end ? end : a + screen) : (a > first ? first : a - screen);
        if (code == DU_KEY_PGDN && n > last) n = last;
        if (code == DU_KEY_PGUP && n < 0) n = 0;
        return n < 0 || n > last || n == a ? -1 : n;
    }
    /* Rows of cells: Large/Small Icons, Thumbnails, Tiles. */
    int positioned = (w->view == DU_ICONS || w->view == DU_SMALL) && w->icon_positions;
    int cw = 0, ch = 0;
    if (du_list_cell(w, &cw, &ch)) { cw = cell_w(w); ch = cell_h(w); }
    if (positioned) {
        if (code == DU_KEY_UP || code == DU_KEY_DOWN || code == DU_KEY_LEFT || code == DU_KEY_RIGHT) return nearest_toward(w, (unsigned)a, code, cw, ch);
        long y = w->icon_positions[a].y, top = (long)(w->scroll > 0 ? w->scroll : 0) * ch;
        long bottom = top + (long)(l.visible > 1 ? l.visible - 1 : 0) * ch, page = (long)(l.visible > 1 ? l.visible - 1 : 1) * ch;
        int n = down ? (y < bottom ? band_pick(w, (unsigned)a, y, bottom, 1) : -1) : (y > top ? band_pick(w, (unsigned)a, top, y, 0) : -1);
        if (n < 0) n = down ? band_pick(w, (unsigned)a, y, y + page, 1) : band_pick(w, (unsigned)a, y - page, y, 0);
        if (n < 0) n = down ? last : 0;   /* no row in the page: the end of the list (Wine clamps the page move) */
        return n == a ? -1 : n;
    }
    int cols = l.cols > 0 ? l.cols : 1, row = a / cols, column = a % cols;
    int top = w->scroll > 0 ? w->scroll : 0, bottom = top + (l.visible > 1 ? l.visible - 1 : 0), page = l.visible > 1 ? l.visible - 1 : 1;
    int n;
    switch (code) {
    case DU_KEY_UP: n = a - cols; break;
    case DU_KEY_DOWN: n = a + cols; break;
    case DU_KEY_LEFT: n = column ? a - 1 : -1; break;
    case DU_KEY_RIGHT: n = column < cols - 1 ? a + 1 : -1; break;
    case DU_KEY_PGDN: n = (row < bottom ? bottom : row + page) * cols + column; if (n > last) n = last; break;
    default: n = (row > top ? top : row - page) * cols + column; if (n < 0) n = 0; break;   /* a page past the first row: item 0, as Page Down's last */
    }
    return n < 0 || n > last || n == a ? -1 : n;
}
int du_list_target(const struct du_widget *w, unsigned code)
{
    int nav, n = list_navigate(w, code, &nav);
    return n >= 0 ? n : nav ? (int)(w->active < w->count ? w->active : w->count - 1) : -1;
}

/* ---- drawing ---- */
static void dotted_v(struct du_canvas *c, int x, int y0, int y1)
{ for (int y = y0; y < y1; y++) if (!(y & 1)) du_fill(c, (struct du_rect){x, y, 1, 1}, DU_SHADOW); }
static void dotted_h(struct du_canvas *c, int x0, int x1, int y)
{ for (int x = x0; x < x1; x++) if (!(x & 1)) du_fill(c, (struct du_rect){x, y, 1, 1}, DU_SHADOW); }

static void draw_label(struct du_canvas *c, struct du_rect lab, const char *text, int width, int selected, int active,
                       int focused, int window, int inactive, uint32_t ink)
{
    if (selected && focused && window) { du_fill(c, lab, DU_SELECT); ink = DU_SELECT_INK; }
    else if (selected && inactive) du_fill(c, lab, DU_FACE);
    du_text_fit(c, lab.x + 2, lab.y + (lab.h - DU_GLYPH_H) / 2, width, text, ink);
    if (active && focused && window) du_dotted(c, lab);
}

static void draw_header(struct du_canvas *c, const struct du_widget *w, const struct layout *l)
{
    int x = l->header.x-((w->list_options & DU_LIST_SCROLL_COLUMNS)?w->hscroll:0), platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    struct du_rect old = c->clip;
    c->clip = du_intersection(old, l->header);
    for (unsigned i = 0; i <= w->column_count; i++) {
        int width = i < w->column_count ? w->columns[i].width : l->header.x + l->header.w - x;
        if (width <= 0) break;
        struct du_rect b = {x, l->header.y, width, HEADER_H};
        if (platinum) {
            struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
            int sorted = w->sort == (int)i;
            desk_paint_vgradient(&p, b.x, b.y, b.w, b.h, sorted ? desk_mix(DU_ACCENT, desk_theme->face_top, 40) : desk_theme->face_top,
                                 sorted ? desk_mix(DU_ACCENT, desk_theme->face_bottom, 60) : desk_theme->face_bottom);
            du_hline(c, b.x, b.y + b.h - 1, b.w, DU_SHADOW);
            du_vline(c, b.x + b.w - 1, b.y + 3, b.h - 6, DU_SHADOW); du_vline(c, b.x, b.y + 3, b.h - 6, DU_HILITE);
        } else { du_fill(c, b, DU_FACE); du_edge(c, b, DU_BUTTON_EDGE); }
        if (i < w->column_count) {
            struct du_rect keep = c->clip; c->clip = du_intersection(keep, (struct du_rect){b.x + 2, b.y, b.w - 4, b.h});
            const char *t = w->columns[i].title ? w->columns[i].title : "";
            int tw = du_text_width(t), tx = w->columns[i].right ? b.x + b.w - 8 - tw : b.x + 6;
            du_text(c, tx, b.y + (HEADER_H - DU_GLYPH_H) / 2, t, DU_INK);
            if (w->sort == (int)i) {
                int ax = w->columns[i].right ? tx - 10 : tx + tw + 8;
                if (ax + 4 < b.x + b.w - 3) du_triangle(c, ax, b.y + 9, w->descending ? 1 : 0, 4, DU_SHADOW);
            }
            c->clip = keep;
        }
        x += width;
    }
    c->clip = old;
}

/* fx-ntfswrite round 4 (deskui.h du_tint_ink). Relative luminance with the
 * channels squared instead of the sRGB curve (integer only; within a few
 * percent of WCAG 2 for the colours compared here), scaled to 0..2,550,000. */
static uint32_t tint_luma(uint32_t c)
{
    uint32_t r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    return 2126u * (r * r / 255u) + 7152u * (g * g / 255u) + 722u * (b * b / 255u);
}
unsigned du_contrast_x100(uint32_t a, uint32_t b)
{
    uint32_t la = tint_luma(a), lb = tint_luma(b), hi = la > lb ? la : lb, lo = la > lb ? lb : la;
    return (unsigned)(((uint64_t)hi + 127500u) * 100u / ((uint64_t)lo + 127500u));
}
uint32_t du_tint_ink(unsigned tint, uint32_t paper)
{
    if (tint != DU_TINT_COMPRESSED && tint != DU_TINT_ENCRYPTED) return DU_INK;
    uint32_t xp = tint == DU_TINT_COMPRESSED ? 0x0000ffu : 0x008000u;
    if (du_contrast_x100(xp, paper) >= 450u) return xp;
    if (tint == DU_TINT_COMPRESSED && du_contrast_x100(DU_ACCENT, paper) >= 450u && du_contrast_x100(DU_ACCENT, DU_INK) >= 150u)
        return DU_ACCENT & 0xffffffu;
    /* Toward the ink (readable on this paper by the theme's design), in
     * steps, keeping as much of the hue as reads. */
    for (unsigned alpha = 224; alpha >= 32; alpha -= 32) {
        uint32_t mixed = desk_mix(xp, DU_INK, alpha);
        if (du_contrast_x100(mixed, paper) >= 450u) return mixed;
    }
    return DU_INK;
}
void du_draw_list(struct du_canvas *c, struct du_widget *w, int focused, int window)
{
    struct layout l = compute(w);
    if ((w->kind==DU_TREE || (w->kind==DU_LISTVIEW && w->view==DU_DETAILS)) && (w->list_options & DU_LIST_SCROLL_COLUMNS)) w->hscroll=du_sb_clamp(w->hscroll,l.h.total,l.h.page);
    du_well(c, w->box, DU_WINDOW);
    if (w->view == DU_DETAILS) draw_header(c, w, &l);
    struct du_rect old = c->clip;
    c->clip = du_intersection(old, l.area);
    /* fx-explorer: the folder background, tiled from the scrolled content
     * origin so a scroll blit (du_list_scrolled) stays exact. */
    const struct du_list_background *bg = w->kind == DU_LISTVIEW ? w->data : NULL;
    uint32_t base_ink = bg && bg->text_set ? bg->text : DU_INK;
    /* fx-ntfswrite round 4: tinted labels, read against the list's paper
     * (with a folder picture, the side its own text colour is not on). */
    uint32_t paper = bg && bg->text_set ? (tint_luma(bg->text) > 1275000u ? 0x000000u : 0xffffffu) : DU_WINDOW;
    uint32_t tints[3] = {base_ink, 0, 0}; int tints_ready = 0;
    if (bg && bg->pixels && bg->width > 0 && bg->height > 0) {
        int unit_y = grid(w->view) ? cell_h(w) : DU_ROW, ox = l.area.x, oy = l.area.y;
        if (w->view == DU_LIST) ox -= w->hscroll * l.colw;
        else if (w->view == DU_DETAILS && (w->list_options & DU_LIST_SCROLL_COLUMNS)) ox -= w->hscroll;
        if (w->view != DU_LIST) oy -= w->scroll * unit_y;
        struct du_rect area = c->clip;
        int x0 = ox + ((area.x - ox) / bg->width) * bg->width, y0 = oy + ((area.y - oy) / bg->height) * bg->height;
        if (x0 > area.x) x0 -= bg->width;
        if (y0 > area.y) y0 -= bg->height;
        for (int y = y0; y < area.y + area.h; y += bg->height)
            for (int row = y < area.y ? area.y - y : 0; row < bg->height && y + row < area.y + area.h; row++) {
                if (y + row < 0 || y + row >= c->height) continue;
                const uint32_t *src = bg->pixels + (size_t)row * (size_t)bg->width;
                for (int x = x0; x < area.x + area.w; x += bg->width) {
                    int from = x < area.x ? area.x - x : 0, to = bg->width;
                    if (x + to > area.x + area.w) to = area.x + area.w - x;
                    if (x + from < 0) from = -x;
                    if (x + to > c->width) to = c->width - x;
                    if (to > from) memcpy(c->pixels + (size_t)(y + row) * (size_t)c->width + x + from, src + from, (size_t)(to - from) * 4);
                }
            }
    }
    if (!w->count && w->text[0]) du_text(c, l.area.x + (l.area.w - du_text_width(w->text)) / 2, l.area.y + 12, w->text, bg && bg->text_set ? bg->text : DU_GRAY);
    struct visit v = visible_items(w, &l);
    for (unsigned k = v.first; k < v.end; k++) {
        unsigned i = visit_item(&v, k);
        struct du_rect r = cell(w, &l, i);
        if (r.y + r.h <= l.area.y || r.y >= l.area.y + l.area.h || r.x + r.w <= l.area.x || r.x >= l.area.x + l.area.w) continue;
        struct du_rect visible=du_intersection(r,c->clip);
        if (visible.w<=0 || visible.h<=0) continue;
        shown(w, i);
        const struct du_item *it = &w->items[i];
        int act = i == w->active && !(w->list_options & DU_LIST_NO_FOCUS);   /* fx-explorerkeys: no focused item, no focus rectangle */
        int sel = it->selected || (!w->selection_external && w->selection_active && act);
        unsigned tint = w->tints ? w->tints[i] : DU_TINT_NONE;
        if (tint && tint <= DU_TINT_ENCRYPTED && !tints_ready) {
            tints[DU_TINT_COMPRESSED] = du_tint_ink(DU_TINT_COMPRESSED, paper);
            tints[DU_TINT_ENCRYPTED] = du_tint_ink(DU_TINT_ENCRYPTED, paper); tints_ready = 1;
        }
        uint32_t item_ink = tint && tint <= DU_TINT_ENCRYPTED ? tints[tint] : base_ink;
        /* fx-19: a drop target shows the active selection colour whether or
         * not its window has the focus (Explorer's DROPHILITED state). */
        int drop = w->drop_hot == (int)i + 1, lit = drop || (sel && focused && window);
        enum du_icon_mode mode = it->ghost && !drop ? DU_ICON_GHOST : lit ? DU_ICON_SELECTED : DU_ICON_NORMAL;
        const char *name = it->text[0] ? it->text[0] : "";
        if (w->view==DU_TILES) {
            if(lit) du_fill(c,r,DU_SELECT);
            else if(sel && w->inactive_selection) du_fill(c,r,DU_FACE);
            int size=it->icon32 ? 32 : 16;
            du_icon_blit(c,r.x+4,r.y+(r.h-size)/2,it->icon32 ? it->icon32 : it->icon16,size,mode);
            if(w->tick!=(int)i+1) du_text_fit(c,r.x+40,r.y+5,r.w-44,name,lit ? DU_SELECT_INK : item_ink);   /* fx-renameedit */
            if(it->text[1]) du_text_fit(c,r.x+40,r.y+24,r.w-44,it->text[1],lit ? DU_SELECT_INK : DU_GRAY);
            if(act && focused && window) du_dotted(c,r);
            continue;
        }
        if (grid(w->view)) {
            const uint32_t *preview = w->view == DU_THUMBS && w->previews ? w->previews[i] : NULL;
            int size = preview ? 64 : it->icon32 ? 32 : 16;
            du_icon_blit(c, r.x + (cell_w(w) - size) / 2, r.y + 4 + (w->view == DU_THUMBS ? (64-size)/2 : 0),
                         preview ? preview : it->icon32 ? it->icon32 : it->icon16, size, mode);
            if (w->tick == (int)i + 1) continue;   /* fx-renameedit: the label under the in-place editor is not drawn */
            char lines[DU_LABEL_LINES][64]; unsigned n = wrap(name, lines, cell_w(w), label_full(w, i));
            struct du_rect lab = label_rect(w, &l, i);
            uint32_t ink = item_ink;
            if (lit) { du_fill(c, lab, DU_SELECT); ink = DU_SELECT_INK; }
            else if (sel && w->inactive_selection) du_fill(c, lab, DU_FACE);
            for (unsigned k = 0; k < n; k++)
                du_text(c, r.x + (cell_w(w) - du_text_width(lines[k])) / 2, lab.y + 2 + (int)k * 13, lines[k], ink);
            if (act && focused && window) du_dotted(c, lab);
            continue;
        }
        du_icon_blit(c, r.x + 2, r.y + (DU_ROW - 16) / 2, it->icon16, 16, mode);
        struct du_rect lab = label_rect(w, &l, i);
        int limit = (w->view == DU_DETAILS && w->column_count ? w->columns[0].width : l.colw) - l.gutter - 6;
        if (w->tick != (int)i + 1) draw_label(c, lab, name, limit, sel || drop, act, focused || drop, window || drop, w->inactive_selection, item_ink);
        if (w->view == DU_DETAILS) {
            int x = r.x;
            for (unsigned col = 0; col < w->column_count; col++) {
                int width = w->columns[col].width;
                if (col && it->text[col]) {
                    struct du_rect keep = c->clip;
                    c->clip = du_intersection(keep, (struct du_rect){x + 2, r.y, width - 4, r.h});
                    int tw = du_text_width(it->text[col]), room = width - 10;
                    if (tw > room) tw = room;
                    /* Round 4: a tinted row is tinted in every column, as
                     * Explorer's custom draw sets the item's text colour. */
                    du_text_fit(c, w->columns[col].right ? x + width - 6 - tw : x + 6, r.y + (DU_ROW - DU_GLYPH_H) / 2,
                                room, it->text[col], tint && tint <= DU_TINT_ENCRYPTED ? item_ink : DU_INK);
                    c->clip = keep;
                }
                x += width;
            }
        }
    }
    if (w->band) {
        /* The Windows 9x list-view marquee: a dotted (focus) rectangle. */
        struct du_rect b = band_screen(w, &l);
        if (b.w > 1 || b.h > 1) du_dotted(c, b);
    }
    c->clip = old;
    if (l.has_v) { l.v.value = w->scroll; du_sb_draw(c, &l.v, w->drag >= 10 && w->drag < 20 ? w->drag - 10 : 0); }
    if (l.has_h) { l.h.value = w->hscroll; du_sb_draw(c, &l.h, w->drag >= 20 && w->drag < 30 ? w->drag - 20 : 0); }
    if (focused && window && desk_theme->focus_style == DESK_FOCUS_RING) du_focus_ring(c, w->box);
}

static int sibling_below(const struct du_widget *w, unsigned i, unsigned level)
{
    /* Does the ancestor line at `level` continue below row i? */
    for (unsigned j = i + 1; j < w->count; j++) {
        if (w->items[j].depth < level + 1) return 0;
        if (w->items[j].depth == level + 1) return 1;
    }
    return 0;
}

void du_draw_tree(struct du_canvas *c, struct du_widget *w, int focused, int window)
{
    struct layout l = compute(w);
    if (w->list_options&DU_LIST_SCROLL_COLUMNS) w->hscroll=du_sb_clamp(w->hscroll,l.h.total,l.h.page);
    du_well(c, w->box, DU_WINDOW);
    struct du_rect old = c->clip;
    c->clip = du_intersection(old, l.area);
    uint32_t tints[3]={DU_INK,0,0}; int tints_ready=0;
    unsigned first, end; visible_range(w, &l, &first, &end);
    for (unsigned i = first; i < end; i++) {
        struct du_rect r = cell(w, &l, i);
        if (r.y + r.h <= l.area.y || r.y >= l.area.y + l.area.h) continue;
        struct du_rect visible=du_intersection(r,c->clip);
        if (visible.w<=0 || visible.h<=0) continue;
        shown(w,i);
        const struct du_item *it = &w->items[i];
        unsigned tint=w->tints ? w->tints[i] : DU_TINT_NONE;
        if (tint && tint<=DU_TINT_ENCRYPTED && !tints_ready) {
            tints[DU_TINT_COMPRESSED]=du_tint_ink(DU_TINT_COMPRESSED,DU_WINDOW);
            tints[DU_TINT_ENCRYPTED]=du_tint_ink(DU_TINT_ENCRYPTED,DU_WINDOW); tints_ready=1;
        }
        uint32_t ink=tint && tint<=DU_TINT_ENCRYPTED ? tints[tint] : DU_INK;
        int d = it->depth, cy = r.y + DU_ROW / 2, cx = tree_x(w, &l, (unsigned)d);
        if (desk_theme->control_style != DESK_CONTROLS_PLATINUM) {   /* Platinum trees have no connector lines */
            for (int k = 0; k + 1 < d; k++) if (sibling_below(w, i, (unsigned)k)) dotted_v(c, tree_x(w, &l, (unsigned)k), r.y, r.y + r.h);
            if (d > 0) {
                int px = tree_x(w, &l, (unsigned)d - 1);
                dotted_v(c, px, r.y, sibling_below(w, i, (unsigned)d - 1) ? r.y + r.h : cy + 1);
                dotted_h(c, px, cx + 6, cy);
            }
            if (it->expanded && it->children) dotted_v(c, cx + 16, cy + 8, r.y + r.h);
        }
        if (it->children && desk_theme->control_style == DESK_CONTROLS_PLATINUM) {
            /* Platinum disclosure triangle: right when closed, down when open. */
            du_fill(c, (struct du_rect){cx - 5, cy - 5, 11, 11}, DU_WINDOW);
            du_triangle(c, cx, cy, it->expanded ? 1 : 3, 4, desk_mix(DU_INK, DU_SHADOW, 140));
        } else if (it->children) {
            struct du_rect box = {cx - 4, cy - 4, 9, 9};
            du_fill(c, box, DU_WINDOW); du_outline(c, box, DU_SHADOW);
            du_hline(c, cx - 2, cy, 5, DU_INK);
            if (!it->expanded) du_vline(c, cx, cy - 2, 5, DU_INK);
        }
        int sel = it->selected || (!w->selection_external && w->selection_active && i == w->active);
        int drop = w->drop_hot == (int)i + 1;
        du_icon_blit(c, cx + 8, r.y + (DU_ROW - 16) / 2, it->icon16, 16, drop || (sel && focused && window) ? DU_ICON_SELECTED : DU_ICON_NORMAL);
        struct du_rect lab = label_rect(w, &l, i);
        if (w->tick != (int)i + 1)   /* fx-renameedit */
            draw_label(c, lab, it->text[0] ? it->text[0] : "", l.area.x + l.area.w - lab.x - 4, sel || drop, i == w->active && !drop, focused || drop, window || drop, 1, ink);
    }
    c->clip = old;
    if (l.has_v) { l.v.value = w->scroll; du_sb_draw(c, &l.v, w->drag >= 10 && w->drag < 20 ? w->drag - 10 : 0); }
    if (l.has_h) { l.h.value = w->hscroll; du_sb_draw(c, &l.h, w->drag >= 20 && w->drag < 30 ? w->drag - 20 : 0); }
    if (focused && window && desk_theme->focus_style == DESK_FOCUS_RING) du_focus_ring(c, w->box);
}

/* ---- input ---- */
static void select_event(struct du_ui *u, struct du_widget *w, int index, int keyboard, unsigned key)
{
    w->selection_active = index >= 0;
    du_emit(u, (struct du_event){.type = DU_EV_SELECT, .id = w->id, .index = index, .keyboard = (unsigned)keyboard, .key = key});
}

static int find_match(const struct du_widget *w,unsigned i)
{
    const char *text=w->items[i].text[0];
    return text && ciuki_match_prefix(text,w->find,w->find_len);
}
/* fx-uninst32: the item a search goes on from, or -1. `active` is never "none" (a new list has 0), so a list
 * without a selection would otherwise treat its first item as the current one and a typed letter would skip it.
 * Windows keeps the two apart: a list box without a selection (LB_ERR) and a list view without a focused item
 * (-1) search from the first item, which can itself match (Wine comctl32/tests/listbox.c test_keypresses: 'a'
 * in a sorted list box without a selection selects item 0 on Windows; comctl32/listview.c
 * LISTVIEW_ProcessLetterKeys: startidx = 0 unless nFocusedItem >= 0). The active item counts once the list
 * shows it selected: by the toolkit (selection_active) or by its owner (items[active].selected). */
static int find_origin(const struct du_widget *w)
{
    if (w->active >= w->count) return -1;
    return w->selection_active || w->items[w->active].selected ? (int)w->active : -1;
}
/* Windows 98 list type-ahead: a quick run of characters selects the first item that starts with the run (from
 * the current item on); one repeated letter cycles through the items starting with it, from the item after the
 * current one. A list without a current item searches from its first item. Returns the item or -1. */
static int list_find(struct du_ui *u, struct du_widget *w, unsigned ch)
{
    char encoded[5];unsigned bytes=ciuki_input_utf8(ch,encoded);
    if (!bytes) return -1;
    if (u->now-w->find_ns>1000000000ull || w->find_len+bytes>=sizeof(w->find)) w->find_len=0;
    w->find_ns=u->now;
    memcpy(w->find+w->find_len,encoded,bytes);w->find_len+=bytes;w->find[w->find_len]=0;
    unsigned saved=w->find_len;
    w->find_len=(unsigned)ciuki_match_repeated(w->find,w->find_len);
    int cycle=w->find_len==bytes;
    int origin = find_origin(w);
    unsigned start = origin < 0 ? 0 : (unsigned)origin + (cycle ? 1 : 0);
    int found = -1;
    for (unsigned n = 0; n < w->count && found < 0; n++) {
        unsigned i = (start + n) % w->count;
        if (find_match(w, i)) found = (int)i;
    }
    w->find_len = saved;
    return found;
}

int du_list_key(struct du_ui *u, struct du_widget *w, unsigned code)
{
    if (w->band && code==DU_KEY_ESC) {
        du_timer_stop(u,DU_TIMER_BAND); w->band=0; w->drag=0; u->capture=-1;
        du_emit(u,(struct du_event){.type=DU_EV_MARQUEE,.id=w->id,.index=-1});
        du_invalidate(u,w->box); return 1;
    }
    if (w->kind==DU_TREE && (u->modifiers&DU_CTRL) &&
        (code==DU_KEY_UP || code==DU_KEY_DOWN || code==DU_KEY_LEFT || code==DU_KEY_RIGHT ||
         code==DU_KEY_PGUP || code==DU_KEY_PGDN || code==DU_KEY_HOME || code==DU_KEY_END)) {
        /* Ctrl with the navigation keys scrolls without moving the selection (RK Appendix G; Wine TREEVIEW_ScrollKeyDown). */
        struct layout l=compute(w);
        if (code==DU_KEY_PGUP || code==DU_KEY_PGDN || code==DU_KEY_HOME || code==DU_KEY_END) {
            int page=l.visible>1 ? l.visible-1 : 1;
            int to=code==DU_KEY_HOME ? 0 : code==DU_KEY_END ? (int)w->count : w->scroll+(code==DU_KEY_PGUP ? -page : page);
            w->scroll=du_sb_clamp(to,(int)w->count,l.visible);
        } else if (code==DU_KEY_UP || code==DU_KEY_DOWN)
            w->scroll=du_sb_clamp(w->scroll+(code==DU_KEY_UP ? -1 : 1),(int)w->count,l.visible);
        else if (l.has_h) w->hscroll=du_sb_clamp(w->hscroll+(code==DU_KEY_LEFT ? -16 : 16),l.h.total,l.h.page);
        du_invalidate(u,w->box); return 1;
    }
    if (du_tree_command(u,w,code)) return 1;
    if (w->kind == DU_TREE && w->count && (code == DU_KEY_LEFT || code == DU_KEY_RIGHT || code == 0x4e || code == 0x4a)) {
        const struct du_item *it = &w->items[w->active];
        int expand = code == DU_KEY_RIGHT || code == 0x4e;
        if (it->children && it->expanded != expand) { du_emit(u, (struct du_event){.type = DU_EV_CHANGE, .id = w->id, .index = (int)w->active}); return 1; }
        if (code == DU_KEY_RIGHT && it->children && w->active + 1 < w->count) {
            w->active++; du_list_ensure(w, w->active); select_event(u, w, (int)w->active, 1, code); return 1;
        }
        if (code == DU_KEY_LEFT && it->depth) {
            unsigned p = w->active;
            while (p > 0 && w->items[p].depth >= it->depth) p--;
            w->active = p; du_list_ensure(w, p); select_event(u, w, (int)p, 1, code); return 1;
        }
        return 1;
    }
    if (w->kind==DU_LISTVIEW && w->view==DU_DETAILS && (w->list_options & DU_LIST_SCROLL_COLUMNS) &&
        (code==DU_KEY_LEFT || code==DU_KEY_RIGHT)) {
        /* fx-explorerkeys: Details has no columns of items; Left and Right scroll the window a small amount and leave
         * the focus and the selection alone (Windows 98 Keyboard Guide 1.6.1, arrow keys). */
        struct layout l=compute(w);
        if (l.has_h) {
            int old_v=w->scroll,old_h=w->hscroll;
            w->hscroll=du_sb_clamp(w->hscroll+(code==DU_KEY_LEFT ? -16 : 16),l.h.total,l.h.page);
            du_list_scrolled(u,w,old_v,old_h);
        }
        return 1;
    }
    int nav, target = list_navigate(w, code, &nav);
    if (target >= 0) {
        w->active = (unsigned)target; du_list_ensure(w, w->active);
        select_event(u, w, target, 1, code);
        return 1;
    }
    if (nav) { du_list_ensure(w, w->active); return 1; }   /* fx-explorerkeys: no move, the selection is kept */
    if (!w->count) return 0;
    if (!w->own_find && !(u->modifiers & (DU_CTRL | DU_ALT))) {
        unsigned ch = u->input_text_ready && u->input_text_count ? u->input_text[0] : du_key_char(u, code);
        if (ch > 32 && ch != 127 && ch<=0x10ffff) {
            int hit = list_find(u, w, ch);
            if (hit >= 0) { w->active = (unsigned)hit; du_list_ensure(w, w->active); select_event(u, w, hit, 1, code); }
            return 1;
        }
    }
    if (code == DU_KEY_ENTER && !(u->modifiers & DU_ALT)) { du_emit(u, (struct du_event){.type = DU_EV_OPEN, .id = w->id, .index = (int)w->active, .keyboard = 1}); return 1; }
    if (code == DU_KEY_SPACE && w->kind == DU_LISTVIEW && (w->list_options & DU_LIST_NO_FOCUS)) return 1;   /* fx-explorerkeys: no focused item to select */
    if (code == DU_KEY_SPACE && ((u->modifiers & DU_CTRL) || w->marquee)) { select_event(u, w, (int)w->active, 1, code); return 1; }
    return 0;
}

int du_list_press(struct du_ui *u, struct du_widget *w, int button, int x, int y)
{
    struct layout l = compute(w);
    int old_v=w->scroll,old_h=w->hscroll;
    if (button == 1 && l.has_v && du_contains(l.v.box, x, y)) {
        l.v.value = w->scroll; int part = du_sb_part(&l.v, x, y);
        w->drag = 10 + part;
        if (part == 3) w->drag_offset = du_sb_grab(&l.v, x, y); else w->scroll = du_sb_apply(&l.v, part);
        du_list_scrolled(u,w,old_v,old_h); du_invalidate(u,l.has_v && w->drag<20 ? l.v.box : l.h.box); return 1;
    }
    if (button == 1 && l.has_h && du_contains(l.h.box, x, y)) {
        l.h.value = w->hscroll; int part = du_sb_part(&l.h, x, y);
        w->drag = 20 + part;
        if (part == 3) w->drag_offset = du_sb_grab(&l.h, x, y); else w->hscroll = du_sb_apply(&l.h, part);
        du_list_scrolled(u,w,old_v,old_h); du_invalidate(u,l.has_v && w->drag<20 ? l.v.box : l.h.box); return 1;
    }
    if (w->kind == DU_LISTVIEW && w->view == DU_DETAILS && du_contains(l.header, x, y)) {
        int at = l.header.x-((w->list_options & DU_LIST_SCROLL_COLUMNS)?w->hscroll:0);
        for (unsigned c = 0; c < w->column_count; c++) {
            at += w->columns[c].width;
            if (button == 1 && x >= at - 3 && x <= at + 3) {
                int marker=-2-(int)c;
                int dbl=u->last_click_widget==w->id && u->last_click_index==marker &&
                    u->now-u->last_click_ns<(uint64_t)u->input_double_ms*1000000ull &&
                    abs(x-u->last_click_x)<=4 && abs(y-u->last_click_y)<=4;
                if (dbl && (w->list_options & DU_LIST_OWNER_FIT)) {   /* fx-bigfolders round 4: the owner measures */
                    u->last_click_widget=-1; w->drag=0;
                    du_emit(u,(struct du_event){.type=DU_EV_CHANGE,.id=w->id,.index=(int)c,.key=DU_LIST_FIT_REQUEST});
                } else if (dbl) {
                    int width=24;
                    for (unsigned i=0;i<w->count;i++) {
                        shown(w,i);   /* fx-bigfolders round 3: also before the label (column 0) */
                        int n=du_text_width(w->items[i].text[c]?w->items[i].text[c]:"")+(c?12:30);
                        if (n>width) width=n;
                    }
                    w->columns[c].width=width>16384?16384:width;
                    u->last_click_widget=-1; w->drag=0;
                    du_invalidate(u,w->box);
                    du_emit(u,(struct du_event){.type=DU_EV_CHANGE,.id=w->id,.index=(int)c});
                } else {
                    u->last_click_widget=w->id; u->last_click_index=marker; u->last_click_ns=u->now;
                    u->last_click_x=x; u->last_click_y=y;
                    w->drag=30+(int)c; w->drag_offset=x-w->columns[c].width;
                }
                return 1;
            }
        }
        int col = du_header_hit(w, x, y);
        if (button == 1 && col >= 0) du_emit(u, (struct du_event){.type = DU_EV_SORT, .id = w->id, .index = col});
        return 1;
    }
    int toggle = du_tree_toggle_hit(w, x, y);
    if (toggle >= 0 && button == 1) { du_emit(u, (struct du_event){.type = DU_EV_CHANGE, .id = w->id, .index = toggle}); return 1; }
    int index = du_list_hit(w, x, y);
    /* Windows 98 Explorer details view: only the icon and name select a
     * row; the rest of the row is empty space that starts a marquee. */
    if (index >= 0 && w->marquee && w->kind == DU_LISTVIEW && w->view == DU_DETAILS && !label_hit(w, &l, (unsigned)index, x, y)) index = -1;
    if (button == 2) {
        if (index >= 0 && w->file_drag) {
            /* Right press selects (keeping a selection that contains the item);
             * the context menu waits for the release so a right-drag can start. */
            w->active = (unsigned)index;
            select_event(u, w, index, 0, w->items[index].selected && !(u->modifiers & (DU_SHIFT | DU_CTRL)) ? DU_SELECT_PENDING : 0);
            w->drag = 52; w->file_drag_button = 2; w->file_drag_x = x; w->file_drag_y = y; w->file_drag_pending = 0;
            return 1;
        }
        if (index >= 0) w->active = (unsigned)index;
        du_emit(u, (struct du_event){.type = DU_EV_CONTEXT, .id = w->id, .index = index, .x = x, .y = y});
        return 1;
    }
    if (button != 1) return 1;
    if (index < 0 && w->marquee && w->kind == DU_LISTVIEW && du_contains(l.area, x, y)) {
        w->band = 1; w->drag = 60;
        w->band_x0 = w->band_x1 = x + virtual_dx(w, &l); w->band_y0 = w->band_y1 = y + virtual_dy(w, &l);
        u->last_click_widget = -1;
        du_emit(u, (struct du_event){.type = DU_EV_MARQUEE, .id = w->id, .index = 0, .x = x, .y = y});
        select_event(u, w, -1, 0, 0);
        du_timer_start(u, DU_TIMER_BAND, 50000000u, 1);
        du_invalidate(u, l.area);
        return 1;
    }
    int dbl = (!(w->list_options & DU_LIST_SINGLE_CLICK) || (u->modifiers&DU_ALT)) && index >= 0 && u->last_click_widget == w->id && u->last_click_index == index &&
              u->now - u->last_click_ns < ((uint64_t)u->input_double_ms*1000000ull) &&
              x - u->last_click_x <= 4 && u->last_click_x - x <= 4 && y - u->last_click_y <= 4 && u->last_click_y - y <= 4;
    if (index >= 0) w->active = (unsigned)index;
    /* fx-19: a press on a selected item (without Shift) keeps the selection
     * so it can be dragged; the click applies on release (Explorer). */
    int pending = w->file_drag && index >= 0 && !dbl && w->items[index].selected && !(u->modifiers & DU_SHIFT);
    select_event(u, w, index, 0, pending ? DU_SELECT_PENDING : 0);
    if (dbl) {
        u->last_click_widget = -1;
        du_emit(u, (struct du_event){.type = DU_EV_OPEN, .id = w->id, .index = index});
    } else {
        if ((w->file_drag || (w->list_options & DU_LIST_SINGLE_CLICK)) && index>=0) { w->drag=50; w->file_drag_button=1; w->file_drag_x=x; w->file_drag_y=y; w->file_drag_pending=pending; }
        u->last_click_widget = w->id; u->last_click_index = index; u->last_click_ns = u->now;
        u->last_click_x = x; u->last_click_y = y;
    }
    return 1;
}

static void band_update(struct du_ui *u, struct du_widget *w, int x, int y)
{
    struct layout l = compute(w);
    int ox = w->band_x1, oy = w->band_y1;
    int bx = x < l.area.x ? l.area.x : x >= l.area.x + l.area.w ? l.area.x + l.area.w - 1 : x;
    int by = y < l.area.y ? l.area.y : y >= l.area.y + l.area.h ? l.area.y + l.area.h - 1 : y;
    w->band_x1 = bx + virtual_dx(w, &l); w->band_y1 = by + virtual_dy(w, &l);
    if (ox == w->band_x1 && oy == w->band_y1) return;
    du_invalidate(u, l.area);
    du_emit(u, (struct du_event){.type = DU_EV_MARQUEE, .id = w->id, .index = 1, .x = x, .y = y});
}

void du_list_motion(struct du_ui *u, struct du_widget *w, int x, int y)
{
    struct layout l = compute(w);
    int old_v=w->scroll,old_h=w->hscroll;
    /* SM_CXDRAG/SM_CYDRAG (4): the drag begins once the pointer leaves the
     * square of 4 pixels on either side of the press point (DragDetect). */
    if ((w->drag==50 || w->drag==52) && (abs(x-w->file_drag_x)>4 || abs(y-w->file_drag_y)>4)) {
        w->drag++; u->last_click_widget=-1; w->file_drag_pending=0;
        if (w->file_drag) du_emit(u,(struct du_event){.type=DU_EV_DRAG,.id=w->id,.index=(int)w->active,.key=(unsigned)w->file_drag_button,
                                    .x=w->file_drag_x,.y=w->file_drag_y});
        return;
    }
    /* fx-browser2-ui: an internal drag (file_drag == DU_FILE_DRAG_INTERNAL, a drag of rows within this list)
     * marks the row under the pointer as the drop target; the release reports it (DU_DRAG_DROP). */
    if (w->drag == 51 && w->file_drag == DU_FILE_DRAG_INTERNAL) {
        int hit, hot;
        du_list_autoscroll(u, w, x, y);
        hit = du_list_hit(w, x, y);
        hot = hit >= 0 ? hit + 1 : 0;
        if (w->drop_hot != hot) { w->drop_hot = hot; du_invalidate(u, w->box); }
        return;
    }
    if (w->drag == 60) { du_list_autoscroll(u, w, x, y); band_update(u, w, x, y); return; }
    if (w->drag == 13 && l.has_v) { l.v.value = w->scroll; w->scroll = du_sb_drag(&l.v, x, y, w->drag_offset); du_list_scrolled(u,w,old_v,old_h); }
    else if (w->drag == 23 && l.has_h) { l.h.value = w->hscroll; w->hscroll = du_sb_drag(&l.h, x, y, w->drag_offset); du_list_scrolled(u,w,old_v,old_h); }
    else if (w->drag >= 30 && w->drag < 30 + DU_COLUMNS) {
        int width = x - w->drag_offset;
        w->columns[w->drag - 30].width = width < 24 ? 24 : width > 600 ? 600 : width;
        du_invalidate(u,w->box);
    }
}

void du_list_release(struct du_ui *u, struct du_widget *w)
{
    int drag=w->drag, pending=w->file_drag_pending; w->drag=0; w->file_drag_pending=0;
    struct layout l=compute(w);
    if (drag>=10 && drag<=13) du_invalidate(u,l.v.box);
    else if (drag>=20 && drag<=23) du_invalidate(u,l.h.box);
    if (drag>=30 && drag<30+DU_COLUMNS) {
        if (w->columns[drag-30].width!=u->last_click_x-w->drag_offset) u->last_click_widget=-1;
        du_emit(u,(struct du_event){.type=DU_EV_CHANGE,.id=w->id,.index=drag-30});
    }
    if (drag==51 && w->file_drag==DU_FILE_DRAG_INTERNAL) {
        int target=du_list_hit(w,u->mouse_x,u->mouse_y);
        w->drop_hot=0; du_invalidate(u,w->box);
        du_emit(u,(struct du_event){.type=DU_EV_DRAG,.id=w->id,.index=target,.key=DU_DRAG_DROP,.x=u->mouse_x,.y=u->mouse_y});
    }
    if (drag==50 && pending && w->active<w->count) select_event(u,w,(int)w->active,0,DU_SELECT_RELEASE);
    if (drag==50 && (w->list_options & DU_LIST_SINGLE_CLICK) && !(u->modifiers & (DU_CTRL|DU_SHIFT|DU_ALT)) &&
        w->active<w->count && du_list_hit(w,u->mouse_x,u->mouse_y)==(int)w->active) {
        u->last_click_widget=-1;
        du_emit(u,(struct du_event){.type=DU_EV_OPEN,.id=w->id,.index=(int)w->active});
    }
    if (drag==52) {
        if (pending && w->active<w->count) select_event(u,w,(int)w->active,0,DU_SELECT_RELEASE);
        du_emit(u,(struct du_event){.type=DU_EV_CONTEXT,.id=w->id,.index=(int)w->active,.x=u->mouse_x,.y=u->mouse_y});
    }
    if (drag==60) {
        du_timer_stop(u,DU_TIMER_BAND);
        du_emit(u,(struct du_event){.type=DU_EV_MARQUEE,.id=w->id,.index=2,.x=u->mouse_x,.y=u->mouse_y});
        w->band=0; du_invalidate(u,l.area);
    }
}

/* Auto-scroll (Windows list view and DoDragDrop targets): the edge zone is
 * the outer 16 pixels of the body, or anywhere outside it during a band. */
int du_list_autoscroll(struct du_ui *u, struct du_widget *w, int x, int y)
{
    struct layout l=compute(w);
    int zone=16, old_v=w->scroll, old_h=w->hscroll;
    int horizontal=w->kind==DU_LISTVIEW && w->view==DU_LIST;
    if (horizontal) {
        if (x<l.area.x+zone && w->hscroll>0) w->hscroll--;
        else if (x>=l.area.x+l.area.w-zone) w->hscroll=du_sb_clamp(w->hscroll+1,l.cols,l.visible);
    } else {
        int total=w->kind!=DU_TREE && (grid(w->view) || w->view==DU_SMALL) ? l.rows : (int)w->count;
        if (y<l.area.y+zone && w->scroll>0) w->scroll--;
        else if (y>=l.area.y+l.area.h-zone) w->scroll=du_sb_clamp(w->scroll+1,total,l.visible);
    }
    if (w->kind==DU_LISTVIEW && w->view==DU_DETAILS && l.has_h) {
        if (x<l.area.x+zone) w->hscroll=du_sb_clamp(w->hscroll-16,l.h.total,l.h.page);
        else if (x>=l.area.x+l.area.w-zone) w->hscroll=du_sb_clamp(w->hscroll+16,l.h.total,l.h.page);
    }
    if (old_v==w->scroll && old_h==w->hscroll) return 0;
    if (u) du_invalidate(u,w->box);
    return 1;
}

/* DU_TIMER_BAND: keep scrolling while a band rests outside the body. */
void du_list_band_tick(struct du_ui *u, struct du_widget *w)
{
    if (w->drag!=60) return;
    struct layout l=compute(w);
    if (du_contains((struct du_rect){l.area.x+16,l.area.y+16,l.area.w-32,l.area.h-32},u->mouse_x,u->mouse_y)) return;
    if (du_list_autoscroll(u,w,u->mouse_x,u->mouse_y)) band_update(u,w,u->mouse_x,u->mouse_y);
}

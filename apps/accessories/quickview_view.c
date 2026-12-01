/* SPDX-License-Identifier: MIT
 * Quick View window on libdeskui: menu bar, a painted preview pane, status bar.
 * Text uses the theme's monospace face (6 x 13 cells) at five integer font
 * steps; Page view wraps the text at 80 columns on a white page. */
#include "quickview.h"
#include "l10n.h"
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#include "../desktop/catalog.h"
#include "../desktop/font_codes.h"
#include "../desktop/theme.h"
#include "../libdeskui/textarea.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MENU_H 22
#define STATUS_H 20
#define PAD 2
#define CELL_W 6
#define CELL_H 13
#define IMAGE_BG 0x3c4b52u
#define PAGE_MARGIN 14

unsigned qv_font_percent(int font)
{
    static const unsigned steps[QV_FONT_STEPS] = { 100, 125, 150, 200, 300 };
    return steps[font < 0 ? 0 : font >= QV_FONT_STEPS ? QV_FONT_STEPS - 1 : font];
}
static int cell_w(const struct qv_app *a) { return (int)((CELL_W * qv_font_percent(a->font) + 50) / 100); }
static int cell_h(const struct qv_app *a) { return (int)((CELL_H * qv_font_percent(a->font) + 50) / 100); }

struct du_rect qv_area(const struct qv_app *a)
{
    const struct du_canvas *c = &a->ui->canvas;
    return (struct du_rect){0, MENU_H, c->width, c->height - MENU_H - STATUS_H};
}
/* The text viewport inside the sunken frame, and its scroll bar when the text does not fit. */
static struct du_rect text_box(const struct qv_app *a)
{
    struct du_rect r = qv_area(a);
    return (struct du_rect){r.x + PAD, r.y + PAD, r.w - 2 * PAD, r.h - 2 * PAD};
}
static unsigned rows(const struct qv_app *a) { int h = text_box(a).h / cell_h(a); return h > 0 ? (unsigned)h : 1; }
static int has_bar(const struct qv_app *a) { return a->content != QV_IMAGE && a->content != QV_EMPTY && a->text.count > rows(a); }
static struct du_sb bar(const struct qv_app *a)
{
    struct du_rect t = text_box(a); int w = DU_TA_BAR;
    return (struct du_sb){ {t.x + t.w - w, t.y, w, t.h}, 1, (int)a->top, (int)a->text.count, (int)rows(a) };
}
static unsigned columns(const struct qv_app *a)
{
    struct du_rect t = text_box(a); int w = t.w - (has_bar(a) ? DU_TA_BAR : 0) - (a->page ? 2 * PAGE_MARGIN : 2);
    int n = w / cell_w(a);
    return n > 0 ? (unsigned)n : 1;
}
static void clamp(struct qv_app *a)
{
    unsigned r = rows(a);
    if (a->text.count <= r) a->top = 0; else if (a->top > a->text.count - r) a->top = a->text.count - r;
    unsigned c = columns(a);
    if (a->page || a->text.maxcol <= c) a->left = 0; else if (a->left > a->text.maxcol - c) a->left = a->text.maxcol - c;
}

const char *qv_edit_program(const char *path)
{
    switch (desk_quickview_kind(path)) {
    case DESK_QV_TEXT: { const struct desk_catalog_entry *e = desk_catalog_file(path); return e ? e->name : "ciuknote"; }
    case DESK_QV_IMAGE: {
        const struct desk_catalog_entry *paint = desk_catalog_find("paint");
        if (paint && desk_catalog_supports(paint, path)) return paint->name;   /* BMP and PNG are edited in Paint */
        const struct desk_catalog_entry *e = desk_catalog_file(path); return e ? e->name : NULL;
    }
    default: return NULL;
    }
}

static void status(struct qv_app *a)
{
    char text[320];
    if (a->content == QV_EMPTY) snprintf(text, sizeof(text), "%s", a->error[0] ? a->error : _("Quick View: choose a file in Files and use its Quick View command, or drop a file here."));
    else if (a->content == QV_IMAGE)
        snprintf(text, sizeof(text), "%.80s   %d x %d %s   %u%%", acc_basename(a->path), a->image.width, a->image.height, a->image.format,
                 (unsigned)viewer_fit_percent(&a->image, qv_area(a).w, qv_area(a).h));
    else snprintf(text, sizeof(text), _("%.60s   Line %u of %u   Font %u%%%s%s%s"), acc_basename(a->path), a->top + 1, a->text.count ? a->text.count : 1,
                  qv_font_percent(a->font), a->page ? _("   Page view") : "", a->note[0] ? "   " : "", a->note);
    struct du_widget *w = du_get(a->ui, QV_STATUS);
    if (strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(a->ui, w->box); }
    int text_view = a->content == QV_TEXT || a->content == QV_SUMMARY_TEXT;
    a->file_items[0].flags = a->content != QV_EMPTY && a->edit && qv_edit_program(a->path) ? 0 : DU_ITEM_DISABLED;
    a->view_items[0].flags = text_view && a->font < QV_FONT_STEPS - 1 ? 0 : DU_ITEM_DISABLED;
    a->view_items[1].flags = text_view && a->font > 0 ? 0 : DU_ITEM_DISABLED;
    a->view_items[3].flags = (text_view ? 0 : DU_ITEM_DISABLED) | (a->page ? DU_ITEM_CHECKED : 0);
}
void qv_layout(struct qv_app *a)
{
    struct du_canvas *c = &a->ui->canvas;
    du_get(a->ui, QV_CANVAS)->box = qv_area(a);
    du_get(a->ui, QV_STATUS)->box = (struct du_rect){0, c->height - STATUS_H, c->width, STATUS_H};
}
static void resize_layout(struct du_ui *u, void *user) { (void)u; struct qv_app *a = user; qv_layout(a); clamp(a); status(a); }

static void refresh(struct qv_app *a) { clamp(a); du_invalidate(a->ui, qv_area(a)); status(a); }
static void relayout_text(struct qv_app *a)
{
    if (a->content == QV_TEXT || a->content == QV_SUMMARY_TEXT) qv_text_layout(&a->text, a->page ? QV_PAGE_COLUMNS : 0);
}
static void clear(struct qv_app *a)
{
    qv_text_free(&a->text); viewer_free(&a->image);
    a->content = QV_EMPTY; a->note[0] = a->error[0] = 0; a->top = a->left = 0;
}

int qv_open(struct qv_app *a, const char *path)
{
    if (!path || !*path) return -EINVAL;
    if (strlen(path) >= sizeof(a->path)) return -ENAMETOOLONG;
    enum desk_qv_kind kind = desk_quickview_kind(path);
    clear(a);
    snprintf(a->path, sizeof(a->path), "%s", path);
    const char *name = acc_basename(path);
    int err = 0;
    if (kind == DESK_QV_NONE) { err = -ENOEXEC; snprintf(a->error, sizeof(a->error), _("%.80s: there is no viewer for this type of file."), name); }
    else if (kind == DESK_QV_TEXT) {
        uint8_t *data; size_t n; uint64_t total;
        err = qv_read_file(path, QV_TEXT_MAX, &data, &n, &total);
        if (!err) { err = qv_text_set(&a->text, data, n, total); free(data); }
        if (!err) {
            a->content = QV_TEXT; relayout_text(a);
            if (a->text.truncated) {   /* fx-winunits2: sizes as Windows prints them (StrFormatByteSize) */
                char shown[32], whole[32];
                ciuki_format_size_as(shown, sizeof(shown), a->text.len, _("%llu bytes"));
                ciuki_format_size_as(whole, sizeof(whole), total, _("%llu bytes"));
                snprintf(a->note, sizeof(a->note), _("Partial preview: the first %s of %s"), shown, whole);
            }
        }
    } else if (kind == DESK_QV_IMAGE) {
        uint8_t *data; size_t n; uint64_t total;
        err = qv_read_file(path, VIEWER_MAX_FILE, &data, &n, &total);
        if (!err && total > n) { free(data); err = -EFBIG; }       /* a picture cannot be decoded in part */
        if (!err) { err = viewer_decode(data, n, path, &a->image); free(data); }
        if (!err) a->content = QV_IMAGE;
    } else {
        char summary[QV_SUMMARY];
        err = qv_exe_summary(path, a->version, summary, sizeof(summary));
        if (!err) err = qv_text_set(&a->text, (const uint8_t *)summary, strlen(summary), strlen(summary));
        if (!err) { a->content = QV_SUMMARY_TEXT; relayout_text(a); }
    }
    if (err && kind != DESK_QV_NONE) {
        /* The message names the kind of file that failed: a program is not "a picture". */
        const char *invalid = kind == DESK_QV_IMAGE ? _("not a supported picture (BMP, PNG, JPEG, GIF)") :
                              kind == DESK_QV_TEXT ? _("this text file cannot be previewed") :
                              _("not a DOS or Windows program (no MZ header) or its header is damaged");
        const char *too_big = kind == DESK_QV_IMAGE ? _("the picture is too large to preview") : _("the file is too large to preview");
        snprintf(a->error, sizeof(a->error), "%.80s: %s", name,
                 err == -EINVAL ? invalid : err == -EFBIG ? too_big :
                 err == -ENOMEM ? _("not enough memory") : err == -ENOENT ? _("the file was not found") : err == -EISDIR ? _("this is a folder") :
                 err == -ENOTSUP ? _("this is not an ordinary file") : err == -EACCES ? _("access to the file was denied") : _("the file could not be read"));
    }
    if (err) { qv_text_free(&a->text); viewer_free(&a->image); a->content = QV_EMPTY; }
    if (a->ui) refresh(a);
    return err;
}

/* ---- painting ---- */
/* One visual line as the cells of [left, left + cols): tabs become spaces, control characters '.', and
 * characters the face lacks '?'. Returns the length of the string. */
static size_t cells(const struct qv_text *t, size_t s, size_t e, unsigned left, unsigned cols, char *out, size_t cap)
{
    size_t n = 0; unsigned col = 0, stop = left + cols;
    for (size_t i = s; i < e && col < stop;) {
        unsigned char ch = (unsigned char)t->text[i]; unsigned width = 1; char glyph[4] = {0}; size_t glen = 1, used = 1;
        if (ch == '\t') { width = 8 - col % 8; glyph[0] = ' '; }
        else if (ch < 32 || ch == 127) glyph[0] = '.';
        else if (ch < 128) glyph[0] = (char)ch;
        else {
            size_t u = 0; unsigned cp = desk_utf8_decode(t->text + i, &u);
            if (!u || i + u > e) u = 1;
            used = u;
            if (u > 1 && u <= 3 && desk_font_code_index(cp) >= 0) { memcpy(glyph, t->text + i, u); glen = u; }
            else glyph[0] = '?';
        }
        for (unsigned k = 0; k < width; k++) {
            if (col + k < left || col + k >= stop) continue;
            if (n + glen + 1 > cap) { out[n] = 0; return n; }
            memcpy(out + n, glyph, glen); n += glen;
        }
        col += width; i += used;
    }
    out[n] = 0;
    return n;
}

static void draw_line(struct qv_app *a, struct du_canvas *c, int x, int y, const char *s, unsigned cols, uint32_t ink, uint32_t bg)
{
    unsigned pct = qv_font_percent(a->font);
    int glyph_dy = (CELL_H - desk_font_cap(desk_theme->font_mono)) / 2 - 1;
    if (pct == 100) { du_text_font(c, desk_theme->font_mono, x, y + glyph_dy, s, ink); return; }
    int sw = (int)cols * CELL_W, dw = (int)cols * cell_w(a), dh = cell_h(a);
    uint32_t *pixels = malloc((size_t)sw * CELL_H * sizeof(*pixels));
    if (!pixels) return;
    for (int i = 0; i < sw * CELL_H; i++) pixels[i] = bg;
    struct du_canvas scratch = { pixels, sw, CELL_H, {0, 0, sw, CELL_H} };
    du_text_font(&scratch, desk_theme->font_mono, 0, glyph_dy, s, ink);
    for (int dy = 0; dy < dh; dy++) {
        int py = y + dy; if (py < c->clip.y || py >= c->clip.y + c->clip.h) continue;
        const uint32_t *row = pixels + (size_t)(dy * CELL_H / dh) * (size_t)sw;
        for (int dx = 0; dx < dw; dx++) {
            int px = x + dx; if (px < c->clip.x || px >= c->clip.x + c->clip.w || px < 0 || py < 0 || px >= c->width || py >= c->height) continue;
            c->pixels[(size_t)py * (size_t)c->width + (size_t)px] = row[dx * sw / dw];
        }
    }
    free(pixels);
}

static void paint_text(struct qv_app *a, struct du_canvas *c, struct du_rect box)
{
    uint32_t ink = a->page ? 0x000000u : DU_INK, bg = a->page ? 0xffffffu : DU_WINDOW;
    unsigned cols = columns(a), nrows = rows(a);
    int bar_w = has_bar(a) ? DU_TA_BAR : 0;
    struct du_rect view = {box.x, box.y, box.w - bar_w, box.h};
    int x0 = view.x + (a->page ? 0 : PAD);
    du_fill(c, view, a->page ? DU_SHADOW : DU_WINDOW);
    if (a->page) {                                       /* the white page, centred, with its margin */
        int pw = (int)QV_PAGE_COLUMNS * cell_w(a) + 2 * PAGE_MARGIN; if (pw > view.w - 4) pw = view.w - 4;
        struct du_rect page = {view.x + (view.w - pw) / 2, view.y + 2, pw, view.h - 4};
        du_fill(c, page, 0xffffffu); x0 = page.x + PAGE_MARGIN;
    }
    struct du_rect saved = c->clip; c->clip = du_intersection(saved, view);
    char *buf = malloc((size_t)cols * 4 + 8);
    if (buf) {
        for (unsigned r = 0; r < nrows && a->top + r < a->text.count; r++) {
            size_t s, e; qv_text_line(&a->text, a->top + r, &s, &e);
            size_t n = cells(&a->text, s, e, a->left, cols, buf, (size_t)cols * 4 + 4);
            if (n) draw_line(a, c, x0, view.y + 2 + (int)r * cell_h(a), buf, cols, ink, bg);
        }
        free(buf);
    }
    c->clip = saved;
    if (bar_w) { struct du_sb sb = bar(a); du_sb_draw(c, &sb, 0); }
}

void qv_paint(struct du_ui *u, void *user)
{
    struct qv_app *a = user; struct du_canvas *c = &u->canvas;
    struct du_rect area = qv_area(a);
    du_edge(c, area, DU_SUNKEN);
    struct du_rect inner = text_box(a), saved = c->clip;
    c->clip = du_intersection(saved, inner);
    if (a->content == QV_TEXT || a->content == QV_SUMMARY_TEXT) paint_text(a, c, inner);
    else if (a->content == QV_IMAGE) {
        du_fill(c, inner, IMAGE_BG);
        viewer_blit(c, inner, &a->image, viewer_fit_percent(&a->image, inner.w, inner.h), 0, 0);
    } else {
        du_fill(c, inner, IMAGE_BG);
        const char *l1 = a->error[0] ? _("The file cannot be shown.") : _("Quick View");
        const char *l2 = a->error[0] ? a->error : _("Text, pictures and programs");
        du_text(c, inner.x + (inner.w - du_text_width(l1)) / 2, inner.y + inner.h / 2 - 12, l1, 0xffffffu);
        du_text(c, inner.x + (inner.w - du_text_width(l2)) / 2, inner.y + inner.h / 2 + 4, l2, 0xdbe5e7u);
    }
    c->clip = saved;
}

/* ---- window ---- */
static void translate_items(struct du_menu_item *items, unsigned count, const char *context)
{
    for (unsigned i = 0; i < count; i++) if (items[i].label && items[i].label[0]) items[i].label = C_(context, items[i].label);
}
static const struct du_menu_item file_template[] = {
    {NC_("menu:quickview-file", "&Open File for Editing"), QV_M_EDIT, 0, 0, DU_ITEM_DISABLED}, {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:quickview-file", "E&xit"), QV_M_EXIT, 0, 0, 0} };
static const struct du_menu_item view_template[] = {
    {NC_("menu:quickview-view", "Increase &Font"), QV_M_IN, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:quickview-view", "&Decrease Font"), QV_M_OUT, 0, 0, DU_ITEM_DISABLED},
    {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:quickview-view", "&Page View"), QV_M_PAGE, 0, 0, DU_ITEM_DISABLED} };
static const struct du_menu_item help_template[] = { {NC_("menu:quickview-help", "&About Quick View"), QV_M_ABOUT, 0, 0, 0} };

int qv_attach(struct qv_app *a, struct du_ui *u)
{
    a->ui = u; u->event = qv_event; u->user = a; u->paint = qv_paint; u->layout = resize_layout;
    memcpy(a->file_items, file_template, sizeof(file_template));
    memcpy(a->view_items, view_template, sizeof(view_template));
    memcpy(a->help_items, help_template, sizeof(help_template));
    translate_items(a->file_items, sizeof(file_template) / sizeof(*file_template), "menu:quickview-file");
    translate_items(a->view_items, sizeof(view_template) / sizeof(*view_template), "menu:quickview-view");
    translate_items(a->help_items, sizeof(help_template) / sizeof(*help_template), "menu:quickview-help");
    a->menus[0] = (struct du_menu){C_("menu:quickview-bar", "&File"), a->file_items, 3};
    a->menus[1] = (struct du_menu){C_("menu:quickview-bar", "&View"), a->view_items, 4};
    a->menus[2] = (struct du_menu){C_("menu:quickview-bar", "&Help"), a->help_items, 1};
    u->menus = a->menus; u->menu_count = 3;
    struct du_rect zero = {0, 0, 0, 0};
    struct du_widget *canvas = du_add(u, DU_CANVAS, QV_CANVAS, zero, "");
    canvas->wheel_events = 1;
    du_add(u, DU_STATUS, QV_STATUS, zero, "");
    qv_layout(a); status(a);
    du_focus(u, QV_CANVAS);
    return 0;
}
void qv_detach(struct qv_app *a) { clear(a); }

static void scroll_to(struct qv_app *a, unsigned top, unsigned left)
{
    unsigned old_top = a->top, old_left = a->left;
    a->top = top; a->left = left; clamp(a);
    if (old_top != a->top || old_left != a->left) { du_invalidate(a->ui, qv_area(a)); status(a); }
}
static void set_font(struct qv_app *a, int font)
{
    if (a->content != QV_TEXT && a->content != QV_SUMMARY_TEXT) return;
    if (font < 0 || font >= QV_FONT_STEPS || font == a->font) return;
    a->font = font; refresh(a);
}
static void set_page(struct qv_app *a, int page)
{
    if ((a->content != QV_TEXT && a->content != QV_SUMMARY_TEXT) || page == a->page) return;
    a->page = page; a->left = 0; relayout_text(a); a->top = 0; refresh(a);
}

static void pointer(struct qv_app *a, const struct du_event *e)
{
    if (e->index == DU_POINTER_WHEEL) { scroll_to(a, (unsigned)du_wheel_value((int)a->top, e->x, (int)a->text.count, (int)rows(a)), a->left); return; }
    if (!has_bar(a)) return;
    struct du_sb sb = bar(a);
    if (e->index == DU_POINTER_DOWN && e->key == 1) {
        int part = du_sb_part(&sb, e->x, e->y);
        if (part == 3) { a->drag = 1; a->grab = du_sb_grab(&sb, e->x, e->y); }
        else if (part) scroll_to(a, (unsigned)du_sb_apply(&sb, part), a->left);
    } else if (e->index == DU_POINTER_MOVE && a->drag) scroll_to(a, (unsigned)du_sb_drag(&sb, e->x, e->y, a->grab), a->left);
    else if (e->index == DU_POINTER_UP || e->index == DU_POINTER_CANCEL) a->drag = 0;
}

void qv_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct qv_app *a = user;
    switch (e->type) {
    case DU_EV_DROPFILES: {
        char path[QV_PATH];
        if (!u->dialog.kind && du_drop_file(0, path, sizeof(path)) > 0 && path[0]) qv_open(a, path);
        break;
    }
    case DU_EV_POINTER: if (e->id == QV_CANVAS) pointer(a, e); break;
    case DU_EV_ACTIVATE:
        switch (e->id) {
        case QV_M_EDIT: {
            const char *program = a->content != QV_EMPTY ? qv_edit_program(a->path) : NULL;
            if (program && a->edit) {
                int r = a->edit(a->host, program, a->path);
                if (r) du_message(u, QV_D_INFO, _("Quick View"), _("The file could not be opened for editing."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
            }
            break;
        }
        case QV_M_IN: set_font(a, a->font + 1); break;
        case QV_M_OUT: set_font(a, a->font - 1); break;
        case QV_M_PAGE: set_page(a, !a->page); break;
        case QV_M_EXIT: if (a->quit) a->quit(a->host); break;
        case QV_M_ABOUT:
            if (du_about(u, _("Quick View"), _("Previews text, pictures and programs.\nPictures: stb_image v2.30. Code: MIT.")))
            du_message(u, QV_D_INFO, _("About Quick View"), _("CiukiOS Quick View - Classic computing, one woof at a time.\n"
                       "Previews text, pictures (stb_image v2.30) and programs without opening them. Code: MIT."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
            break;
        default: break;
        }
        break;
    case DU_EV_KEY: {
        unsigned r = rows(a), n = a->text.count;
        if (e->ch == '+' || e->ch == '=') set_font(a, a->font + 1);
        else if (e->ch == '-') set_font(a, a->font - 1);
        else if (e->key == DU_KEY_UP) scroll_to(a, a->top ? a->top - 1 : 0, a->left);
        else if (e->key == DU_KEY_DOWN) scroll_to(a, a->top + 1, a->left);
        else if (e->key == DU_KEY_PGUP) scroll_to(a, a->top > r - 1 ? a->top - (r - 1 ? r - 1 : 1) : 0, a->left);
        else if (e->key == DU_KEY_PGDN || e->ch == ' ') scroll_to(a, a->top + (r > 1 ? r - 1 : 1), a->left);
        else if (e->key == DU_KEY_HOME) scroll_to(a, 0, 0);
        else if (e->key == DU_KEY_END) scroll_to(a, n, a->left);
        else if (e->key == DU_KEY_LEFT && !a->page) scroll_to(a, a->top, a->left > 4 ? a->left - 4 : 0);
        else if (e->key == DU_KEY_RIGHT && !a->page) scroll_to(a, a->top, a->left + 4);
        else return;
        break;
    }
    default: return;
    }
}

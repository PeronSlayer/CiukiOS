/* SPDX-License-Identifier: MIT */
#include "app.h"
#include "../desktop/documents.h"
#undef stat /* SDK sys/stat.h aliases stat; cn_fs.stat is an application callback. */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../desktop/tz_env.h"
#include "l10n.h"

enum { K_N = 0x31, K_O = 0x18, K_S = 0x1f, K_Z = 0x2c, K_X = 0x2d, K_C = 0x2e, K_V = 0x2f, K_A = 0x1e,
       K_F = 0x21, K_H = 0x23, K_G = 0x22, K_F3 = 0x3d };
/* Positions inside the Edit menu and the context menu (cn_refresh updates their flags). */
enum { E_UNDO = 0, E_CUT = 2, E_COPY, E_PASTE, E_DELETE, E_FIND = 7, E_FINDNEXT, E_REPLACE, E_GOTO, E_SELALL = 12, E_TIME };
_Static_assert(CN_LIMIT == 61440u, "CN_LIMIT_TEXT must name CN_LIMIT");
#define STATUS_H 20
#define MENUBAR_H 20   /* libdeskui menu bar height */
#define EDIT_H 22

static const struct du_menu_item file_template[] = {
    {NC_("menu:file", "&New"), M_NEW, 0x31, DU_CTRL, 0}, {NC_("menu:file", "&Open..."), M_OPEN, 0x18, DU_CTRL, 0}, {NC_("menu:file", "&Save"), M_SAVE, 0x1f, DU_CTRL, 0},
    {NC_("menu:file", "Save &As..."), M_SAVEAS, 0, 0, 0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:file", "Page Set&up..."), M_PAGESETUP, 0, 0, 0}, {NC_("menu:file", "&Print..."), M_PRINT, 0x19, DU_CTRL, 0},
    {NULL, 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:file", "E&xit"), M_EXIT, 0, 0, 0}};
static const struct du_menu_item edit_template[] = {
    {NC_("menu:edit", "&Undo"), M_UNDO, 0x2c, DU_CTRL, 0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:edit", "Cu&t"), M_CUT, 0x2d, DU_CTRL, 0}, {NC_("menu:edit", "&Copy"), M_COPY, 0x2e, DU_CTRL, 0}, {NC_("menu:edit", "&Paste"), M_PASTE, 0x2f, DU_CTRL, 0},
    {NC_("menu:edit", "De&lete"), M_DELETE, DU_KEY_DELETE, 0, 0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:edit", "&Find..."), M_FIND, 0x21, DU_CTRL, 0}, {NC_("menu:edit", "Find &Next"), M_FINDNEXT, 0x3d, 0, 0}, {NC_("menu:edit", "&Replace..."), M_REPLACE, 0x23, DU_CTRL, 0},
    {NC_("menu:edit", "&Go To..."), M_GOTO, 0x22, DU_CTRL, 0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:edit", "Select &All"), M_SELALL, 0x1e, DU_CTRL, 0}, {NC_("menu:edit", "Time/&Date"), M_TIME, DU_KEY_F5, 0, 0}};
static const struct du_menu_item format_template[] = {{NC_("menu:format", "&Word Wrap"), M_WRAP, 0, 0, 0}, {NC_("menu:format", "&Font..."), M_FONT, 0, 0, 0}};
static const struct du_menu_item view_template[] = {{NC_("menu:view", "&Status Bar"), M_STATUS, 0, 0, 0}};
static const struct du_menu_item help_template[] = {
    {NC_("menu:help", "&Help Topics"), M_HELP, DU_KEY_F1, 0, 0}, {NULL, 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:help", "&About CiukNote"), M_ABOUT, 0, 0, 0}};
static const struct du_menu_item popup_template[] = {
    {NC_("menu:popup", "&Undo"), M_UNDO, 0, 0, 0}, {NC_("menu:popup", "Cu&t"), M_CUT, 0, 0, 0}, {NC_("menu:popup", "&Copy"), M_COPY, 0, 0, 0}, {NC_("menu:popup", "&Paste"), M_PASTE, 0, 0, 0},
    {NC_("menu:popup", "De&lete"), M_DELETE, 0, 0, 0}, {NC_("menu:popup", "Select &All"), M_SELALL, 0, 0, 0}};

static const char *const yes_no_cancel_en[] = {N_("&Yes"), N_("&No"), N_("Cancel")};
/* Translated at first use (the catalog strings live for the whole process). */
static const char *yes_no_cancel[3], *yes_no[2];
static void translate_buttons(void)
{
    for (unsigned i = 0; i < 3; i++) yes_no_cancel[i] = _(yes_no_cancel_en[i]);
    yes_no[0] = yes_no_cancel[0]; yes_no[1] = yes_no_cancel[1];
}
static void translate_items(struct du_menu_item *items, unsigned count, const char *context)
{
    for (unsigned i = 0; i < count; i++) if (items[i].label) items[i].label = C_(context, items[i].label);
}

/* ---- small helpers ------------------------------------------------------ */

static struct du_widget *W(struct cn_app *a, int id) { return du_get(a->ui, id); }

static void box(struct cn_app *a, int id, const char *title, int icon, const char *const *buttons, unsigned count,
                int def, int cancel, const char *fmt, ...)
{
    char text[DU_DIALOG_TEXT]; va_list ap;
    va_start(ap, fmt); vsnprintf(text, sizeof(text), fmt, ap); va_end(ap);
    du_message(a->ui, id, title, text, icon, buttons, count, def, cancel);
}

/* Copies name, shortened to at most `max` cells with "..." (dialog lines are as wide as the window). */
static void shorten(char *out, size_t size, const char *name, size_t max)
{
    snprintf(out, size, "%s", name);
    if (strlen(name) > max && max >= 3 && max < size) strcpy(out + max - 3, "...");
}
static void failure(struct cn_app *a, const char *what, const char *name, int error)
{
    char shown[48]; shorten(shown, sizeof(shown), name, 44);
    if (error < 0) error = -error;
    box(a, D_INFO, "CiukNote", DU_DLG_ICON_ERROR, NULL, 0, 0, 0, "%s\n%s.\n---\n%s (error %d)", what, shown, ciuki_strerror(error), error);
}
static const char *document_name(const struct cn_app *a) { return a->named ? cn_basename(a->path) : _("Untitled"); }
static const char *text_of(struct cn_app *a, int id) { return W(a, id)->text; }
static void select_all_text(struct cn_app *a, int id)
{ struct du_widget *w = W(a, id); w->anchor = 0; w->cursor = strlen(w->text); w->offset=0; du_invalidate(a->ui,w->box); }

uint32_t cn_digest(const struct du_ui *ui)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < (size_t)ui->canvas.width * (size_t)ui->canvas.height; i++)
        for (unsigned s = 0; s < 32; s += 8) h = (h ^ ((ui->canvas.pixels[i] >> s) & 255u)) * 16777619u;
    return h;
}
void cn_describe(const struct cn_app *a, int stage, char *line, size_t cap)
{
    static const char *const names[] = {"", "ready", "saved", "opened"};
    snprintf(line, cap, "CiukNote checkpoint=%d event=%s path=%s text=%u digest=%08x",  /* l10n-ignore */
             stage, stage >= 0 && stage <= CN_CHECKPOINTS ? names[stage] : "?", a->named ? a->path : "-", (unsigned)a->ta.len, cn_digest(a->ui));
}
static void checkpoint(struct cn_app *a, int stage)
{
    if (!a->test || stage != a->stage + 1) return;
    a->stage = stage;
    if (a->checkpoint) a->checkpoint(a, stage);
}

/* Deterministic box-filter size conversion of the approved portrait array (as Files). */
static void shrink32(const uint32_t *src, uint32_t *dst)
{
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
        uint32_t r = 0, g = 0, b = 0;
        for (int yy = 0; yy < 8; yy++) for (int xx = 0; xx < 8; xx++) {
            uint32_t p = src[(y * 8 + yy) * 256 + x * 8 + xx];
            r += (p >> 16) & 255; g += (p >> 8) & 255; b += p & 255;
        }
        dst[y * 32 + x] = 0xff000000u | ((r + 32) / 64) << 16 | ((g + 32) / 64) << 8 | (b + 32) / 64;
    }
}

/* ---- menus and status ---------------------------------------------------- */

extern int du_clip_available(unsigned) __attribute__((weak));
static int paste_available(const struct cn_app *a)
{
    (void)a;
    if (du_clip_available) { int available=du_clip_available(13); if (available>=0) return available; }
    return du_clipboard_get()[0];
}
static void set_flag(struct du_menu_item *item, unsigned flag, int on) { if (on) item->flags |= flag; else item->flags &= ~flag; }

void cn_refresh(struct cn_app *a)
{
    if (a->ui_revision!=a->ta.revision) du_invalidate_widget(a->ui,W_TEXT);
    else if ((a->ui_cursor!=a->ui_anchor || a->ta.cursor!=a->ta.anchor) && (a->ui_cursor!=a->ta.cursor || a->ui_anchor!=a->ta.anchor)) {
        unsigned first=du_ta_visual_line_of(&a->ta,a->ui_cursor,NULL),last=first;
        size_t ends[]={a->ui_anchor,a->ta.cursor,a->ta.anchor};
        for (unsigned i=0;i<3;i++) { unsigned line=du_ta_visual_line_of(&a->ta,ends[i],NULL);if(line<first)first=line;if(line>last)last=line; }
        struct du_rect box=W(a,W_TEXT)->box;
        du_invalidate(a->ui,du_intersection(box,(struct du_rect){box.x,box.y+4+((int)first-(int)a->ta.top-1)*DU_TA_CELL_H,box.w,((int)last-(int)first+3)*DU_TA_CELL_H}));
    }
    else if (a->ui_cursor!=a->ta.cursor) {
        du_invalidate(a->ui,a->ui_caret); du_invalidate(a->ui,du_ta_caret(&a->ta,W(a,W_TEXT)->box));
    }
    a->ui_revision=a->ta.revision; a->ui_cursor=a->ta.cursor; a->ui_anchor=a->ta.anchor;
    a->ui_caret=du_ta_caret(&a->ta,W(a,W_TEXT)->box);
    unsigned line, col; char text[160];
    du_ta_line_col(&a->ta, a->ta.cursor, &line, &col);
    snprintf(text, sizeof(text), "%s%s%s%s\tLn %u, Col %u", document_name(a), a->ta.modified ? " *" : "",
             a->note[0] ? "   " : "", a->note, line, col);
    if (strcmp(W(a,W_STATUS)->text,text)) { du_set_text(W(a,W_STATUS),text); du_invalidate_widget(a->ui,W_STATUS); }
    int selection = du_ta_has_selection(&a->ta);
    set_flag(&a->edit_items[E_UNDO], DU_ITEM_DISABLED, !du_ta_can_undo(&a->ta));
    set_flag(&a->edit_items[E_CUT], DU_ITEM_DISABLED, !selection);
    set_flag(&a->edit_items[E_COPY], DU_ITEM_DISABLED, !selection);
    set_flag(&a->edit_items[E_DELETE], DU_ITEM_DISABLED, !selection);
    set_flag(&a->edit_items[E_PASTE], DU_ITEM_DISABLED, !paste_available(a));
    set_flag(&a->edit_items[E_GOTO], DU_ITEM_DISABLED, a->ta.wrap);  /* Go To is off with Word Wrap */
    set_flag(&a->format_items[0], DU_ITEM_CHECKED, a->ta.wrap);
    set_flag(&a->view_items[0], DU_ITEM_CHECKED, a->show_status);
    set_flag(&a->popup[0], DU_ITEM_DISABLED, !du_ta_can_undo(&a->ta));
    set_flag(&a->popup[1], DU_ITEM_DISABLED, !selection);
    set_flag(&a->popup[2], DU_ITEM_DISABLED, !selection);
    set_flag(&a->popup[3], DU_ITEM_DISABLED, !paste_available(a));
    set_flag(&a->popup[4], DU_ITEM_DISABLED, !selection);

}
/* Places a find-bar button at x with at least `min` pixels, wide enough for its label; returns the next x. */
static int place(struct cn_app *a, int id, int x, int y, int min)
{
    char label[DU_TEXT_MAX]; size_t n = 0;
    for (const char *s = W(a, id)->text; *s && n + 1 < sizeof(label); s++) if (*s != '&' || s[1] == '&') label[n++] = *s;
    label[n] = 0;
    int width = du_text_width(label) + 16;
    if (width < min) width = min;
    W(a, id)->box = (struct du_rect){x, y, width, EDIT_H};
    return x + width + 4;
}

void cn_layout(struct cn_app *a)
{
    struct du_ui *u = a->ui;
    int w = u->canvas.width, h = u->canvas.height;
    int bar_h = a->find_mode == 2 ? 58 : a->find_mode == 1 ? 30 : 0, status_h = a->show_status ? STATUS_H : 0;
    int bar_y = h - status_h - bar_h, top = MENUBAR_H + 1;
    W(a, W_TEXT)->box = (struct du_rect){0, top, w, bar_y - top};
    struct du_widget *status = W(a, W_STATUS);
    status->box = (struct du_rect){0, h - STATUS_H, w, STATUS_H};
    status->panels[0] = w > 220 ? w - 130 : w / 2; status->panels[1] = 0;
    int y = bar_y + 4;
    /* fx-l10n: buttons grow to their (translated) label; the English widths are the minimum.
     * fx-resize: the two text fields give up width (150 px down to 64) when the window is too narrow for the bar, so
     * the buttons and the check box stay inside it down to the minimum track size (440 px). */
    int field = 150;
    for (int pass = 0; pass < 2; pass++) {
        int x = 92 + field + 6;
        x = place(a, W_FNEXT, x, y, 76); x = place(a, W_FDIR, x, y, 54); x = place(a, W_FCASE, x, y, 108);
        W(a, W_FCLOSE)->box = (struct du_rect){x, y, 24, EDIT_H};
        int over = x + 24 + 2 - w;
        if (pass || over <= 0) break;
        field = field - over < 64 ? 64 : field - over;
    }
    W(a, W_FLABEL)->box = (struct du_rect){6, y, 84, EDIT_H};
    W(a, W_FIND)->box = (struct du_rect){92, y, field, EDIT_H};
    y += EDIT_H + 2;
    W(a, W_RLABEL)->box = (struct du_rect){6, y, 84, EDIT_H};
    W(a, W_REPL)->box = (struct du_rect){92, y, field, EDIT_H};
    int x = place(a, W_RONE, 92 + field + 6, y, 76); (void)place(a, W_RALL, x, y, 90);
    static const int find_ids[] = {W_FLABEL, W_FIND, W_FNEXT, W_FDIR, W_FCASE, W_FCLOSE};
    static const int replace_ids[] = {W_RLABEL, W_REPL, W_RONE, W_RALL};
    for (unsigned i = 0; i < 6; i++) W(a, find_ids[i])->hidden = !a->find_mode;
    for (unsigned i = 0; i < 4; i++) W(a, replace_ids[i])->hidden = a->find_mode != 2;
    status->hidden = !a->show_status;
    du_ta_fit(&a->ta, W(a, W_TEXT)->box); du_ta_reveal(&a->ta);
    u->dirty = 1;
}

/* ---- document commands -------------------------------------------------- */

static void new_document(struct cn_app *a)
{
    du_ta_set_text(&a->ta, "", 0);
    a->path[0] = 0; a->named = 0; a->crlf = 1; a->note[0] = 0;
    du_ta_reveal(&a->ta); du_invalidate_widget(a->ui,W_TEXT); cn_refresh(a);
}
/* Reads and decodes a file into the editor. No UI on failure. */
int cn_open_bytes(struct cn_app *a, const char *path, const char *raw, size_t n)
{
    size_t len=0; int crlf=1;
    char *text=malloc((size_t)CN_LIMIT+1);
    int r=text ? cn_decode(raw,n,text,CN_LIMIT,&len,&crlf) : -ENOMEM;
    if (!r) {
        du_ta_set_text(&a->ta, text, len);
        snprintf(a->path, sizeof(a->path), "%s", path); a->named = 1; a->crlf = crlf; a->note[0] = 0;
        if (a->recent) a->recent(a->path);
        if (cn_is_log(a->ta.text, a->ta.len)) {  /* a first line .LOG appends the time and date on each opening */
            struct tm tm; time_t t = a->now(a->host); char stamp[48], add[64]; size_t k = 0;
            if (desk_localtime(&t, &tm)) {
                cn_timestamp(stamp, sizeof(stamp), &tm);
                if (a->ta.len && a->ta.text[a->ta.len - 1] != '\n') add[k++] = '\n';
                k += (size_t)snprintf(add + k, sizeof(add) - k, "%s\n", stamp);
                du_ta_move(&a->ta, DU_TA_DOC_END, 0);
                du_ta_insert(&a->ta, add, k, DU_TA_EDIT_OTHER);
                a->ta.limit_hit = 0;
            }
        }
        du_ta_reveal(&a->ta);
    }
    free(text);
    if (!r) { du_invalidate_widget(a->ui,W_TEXT); cn_refresh(a); }
    return r;
}
static int load_file(struct cn_app *a, const char *path)
{
    size_t cap=2*(size_t)CN_LIMIT+1,n=0; char *raw=malloc(cap);
    int r=raw ? a->fs->load(a->fs->ctx,path,raw,cap,&n) : -ENOMEM;
    if (!r) r=cn_open_bytes(a,path,raw,n);
    free(raw); return r;
}
static int save_file(struct cn_app *a, const char *path)
{
    size_t need = cn_encoded_size(a->ta.text, a->ta.len, a->crlf);
    char *data = malloc(need + 1);
    if (!data) return -ENOMEM;
    cn_encode(a->ta.text, a->ta.len, a->crlf, data);
    int r = a->fs->save(a->fs->ctx, path, data, need);
    free(data);
    if (!r) {
        if (path != a->path) snprintf(a->path, sizeof(a->path), "%s", path);
        a->named = 1; a->ta.modified = 0; a->note[0] = 0;
        if (a->recent) a->recent(a->path);
        checkpoint(a, CN_CP_SAVED);
    }
    return r;
}

void cn_offer_wordpad(struct cn_app *a, const char *path)
{
    char shown[40]; shorten(shown, sizeof(shown), cn_basename(path), 36);
    if (!a->wordpad) { failure(a, _("The file could not be opened:"), cn_basename(path), EFBIG); return; }
    snprintf(a->pending, sizeof(a->pending), "%s", path);
    box(a, D_BIG, "CiukNote", DU_DLG_ICON_QUESTION, yes_no, 2, 0, 1,
        _("%s is too large for CiukNote (limit %s bytes).\n\nDo you want to open it in WordPad?"), shown, CN_LIMIT_TEXT);
}
static void file_dialog(struct cn_app *a, int save, const char *name);
/* The pending command is dropped (Cancel, or a failure). G3: an exit the
 * user abandoned declines the desktop's close request or vetoes the end of
 * the session (WM_QUERYENDSESSION FALSE), so nothing closes behind it. */
static void abandon(struct cn_app *a)
{
    enum cn_after after = a->after; a->after = CN_AFTER_NONE;
    if (after == CN_AFTER_EXIT && a->declined) a->declined(a->host);
}
static void proceed(struct cn_app *a)
{
    enum cn_after after = a->after; a->after = CN_AFTER_NONE;
    if (after == CN_AFTER_NEW) new_document(a);
    else if (after == CN_AFTER_OPEN) file_dialog(a, 0, "");
    else if (after == CN_AFTER_EXIT) a->quit(a->host);
    else if (after == CN_AFTER_DROP) cn_open_argument(a, a->dropped);
}
static void ask_save_changes(struct cn_app *a, enum cn_after after)
{
    char name[28]; shorten(name, sizeof(name), document_name(a), 24);
    a->after = after;
    box(a, D_CHANGES, "CiukNote", DU_DLG_ICON_QUESTION, yes_no_cancel, 3, 0, 2,
        _("The text in the %s file has changed.\n\nDo you want to save the changes?"), name);
}
static void guard(struct cn_app *a, enum cn_after after)
{
    if (a->ta.modified) ask_save_changes(a, after);
    else { a->after = after; proceed(a); }
}
int cn_close_request(struct cn_app *a)
{
    if (a->ta.modified) { ask_save_changes(a, CN_AFTER_EXIT); return 0; }
    return 1;
}
static void command_save(struct cn_app *a)
{
    if (!a->named) { file_dialog(a, 1, ""); return; }
    int r = save_file(a, a->path);
    if (r) failure(a, _("The file could not be saved:"), document_name(a), r);
    cn_refresh(a);
}
static int copy_selection(struct cn_app *a)
{
    size_t s, e; du_ta_selection(&a->ta, &s, &e);
    return du_clipboard_set_n(a->ta.text + s, e - s);
}
static void paste(struct cn_app *a)
{
    const char *source = du_clipboard_get(); size_t n = strlen(source);
    if (n) du_ta_insert(&a->ta, source, n, DU_TA_EDIT_OTHER);
}
static void insert_time(struct cn_app *a)
{
    struct tm tm; time_t t = a->now(a->host); char stamp[48];
    if (!desk_localtime(&t, &tm)) return;
    cn_timestamp(stamp, sizeof(stamp), &tm);
    du_ta_insert(&a->ta, stamp, strlen(stamp), DU_TA_EDIT_OTHER);
}

/* ---- find and replace --------------------------------------------------- */

static void show_find(struct cn_app *a, int mode)
{
    a->find_mode = mode;
    size_t s, e; du_ta_selection(&a->ta, &s, &e);
    if (e > s && e - s < 200 && !memchr(a->ta.text + s, '\n', e - s)) {
        char needle[208]; memcpy(needle, a->ta.text + s, e - s); needle[e - s] = 0;
        du_set_text(W(a, W_FIND), needle);
    }
    cn_layout(a);
    du_focus(a->ui, W_FIND); select_all_text(a, W_FIND);
}
static void hide_find(struct cn_app *a)
{
    a->find_mode = 0; cn_layout(a); du_focus(a->ui, W_TEXT);
}
static int find_next(struct cn_app *a)
{
    const char *needle = text_of(a, W_FIND); size_t n = strlen(needle);
    if (!n) { show_find(a, a->find_mode ? a->find_mode : 1); return -1; }
    if (du_ta_find_select(&a->ta, needle, n, a->match_case, a->find_up)) {
        char shown[48]; shorten(shown, sizeof(shown), needle, 40);
        box(a, D_INFO, "CiukNote", DU_DLG_ICON_INFO, NULL, 0, 0, 0, _("Cannot find \"%s\""), shown);
        return -1;
    }
    cn_refresh(a);
    return 0;
}
static void replace_one(struct cn_app *a)
{
    const char *needle = text_of(a, W_FIND), *repl = text_of(a, W_REPL);
    if (du_ta_selection_equals(&a->ta, needle, strlen(needle), a->match_case)) du_ta_insert(&a->ta, repl, strlen(repl), DU_TA_EDIT_OTHER);
    find_next(a);
}
static void replace_all(struct cn_app *a)
{
    const char *needle = text_of(a, W_FIND), *repl = text_of(a, W_REPL);
    if (!needle[0]) { show_find(a, 2); return; }
    long count = du_ta_replace_all(&a->ta, needle, strlen(needle), repl, strlen(repl), a->match_case);
    if (count < 0) return; /* the limit message is shown by the caller */
    if (!count) { box(a, D_INFO, "CiukNote", DU_DLG_ICON_INFO, NULL, 0, 0, 0, _("Cannot find \"%.40s\""), needle); return; }
    snprintf(a->note, sizeof(a->note), P_("Replaced %ld occurrence", "Replaced %ld occurrences", count), count);
}
static void limit_message(struct cn_app *a, int replacing)
{
    a->ta.limit_hit = 0;
    box(a, D_INFO, "CiukNote", DU_DLG_ICON_WARNING, NULL, 0, 0, 0, replacing ?
        _("The text limit of %s bytes would be exceeded.\nNothing was replaced.") :
        _("The text limit of %s bytes was reached.\nThe last change was not made."), CN_LIMIT_TEXT);
}
static void after_edit(struct cn_app *a)
{
    a->note[0] = 0;
    if (a->ta.limit_hit) limit_message(a, 0);
    cn_refresh(a);
}

/* ---- file dialogs ------------------------------------------------------- */

/* Folders and files, unfiltered: the toolkit dialog filters by the chosen file type. */
static int collect_entry(const char *name, const struct cn_stat *st, void *arg)
{
    struct { struct du_file_entry *out; unsigned capacity, count; } *c = arg;
    if (c->count >= c->capacity || strlen(name) >= sizeof(c->out->name)) return 0;
    struct du_file_entry *f = &c->out[c->count++];
    snprintf(f->name, sizeof(f->name), "%s", name); f->directory = st->dir != 0; f->size = st->size; f->attributes = 0;
    return 0;
}
static int lister(void *ctx, const char *path, struct du_file_entry *out, unsigned capacity, unsigned *count)
{
    struct cn_app *a = ctx; struct { struct du_file_entry *out; unsigned capacity, count; } c = {out, capacity, 0};
    int r = a->fs->list(a->fs->ctx, path, collect_entry, &c);
    *count = c.count;
    return r;
}
/* The shared Open/Save As dialog: the type filter, the default extension, the overwrite
 * prompt and the "file not found" message are the toolkit's (docs/design/common-dialogs.md). */
static const struct du_file_filter file_types[] = {{N_("Text Documents (*.txt)"), "*.txt"}, {N_("All Files (*.*)"), "*.*"}};
static void file_dialog(struct cn_app *a, int save, const char *name)
{
    char folder[CN_PATH]; snprintf(folder, sizeof(folder), "%s", a->dir[0] ? a->dir : "/");
    struct du_file_filter types[2];
    for (unsigned i = 0; i < 2; i++) types[i] = (struct du_file_filter){_(file_types[i].label), file_types[i].pattern};
    if (a->named && a->path[0]) {
        snprintf(folder, sizeof(folder), "%s", a->path);
        char *slash = strrchr(folder, '/');
        if (slash == folder) folder[1] = 0; else if (slash) *slash = 0;
        if (save && !name[0]) name = cn_basename(a->path);
    }
    struct du_file_options o = {.flags = save ? DU_FILE_SAVE | DU_FILE_OVERWRITE_PROMPT : DU_FILE_FILE_MUST_EXIST,
                                .title = save ? _("Save As") : _("Open"), .folder = folder, .name = name,
                                .filters = types, .filter_count = 2, .default_ext = "txt", .lister = lister, .lister_ctx = a};
    int r = du_file_open(a->ui, save ? D_SAVE : D_OPEN, &o);
    if (r) { failure(a, _("The folder could not be opened:"), folder, r); abandon(a); }
}
static const char *folder_of(char *out, size_t size, const char *path)
{
    snprintf(out, size, "%s", path);
    char *slash = strrchr(out, '/');
    if (slash == out) out[1] = 0; else if (slash) *slash = 0;
    return out;
}
static void save_as(struct cn_app *a, const char *target)
{
    int r = save_file(a, target);
    if (r) { failure(a, _("The file could not be saved:"), cn_basename(target), r); abandon(a); return; }
    char folder[CN_PATH]; folder_of(folder, sizeof(folder), target);
    snprintf(a->dir, sizeof(a->dir), "%s", folder);
    proceed(a);
}
/* A path accepted by the Open or Save As dialog (existence, extension and replace were settled there). */
static void file_chosen(struct cn_app *a, int save, const char *chosen)
{
    char target[CN_PATH], folder[CN_PATH]; struct cn_stat st;
    if (cn_resolve(target, "/", chosen)) { failure(a, _("That file name is not valid:"), cn_basename(chosen), EINVAL); abandon(a); return; }
    folder_of(folder, sizeof(folder), target);
    snprintf(a->dir, sizeof(a->dir), "%s", folder);
    int r = a->fs->stat(a->fs->ctx, target, &st);
    if (!save) {
        if (!r && st.dir) r = -EISDIR;
        if (r) { failure(a, r == -ENOENT ? _("The file was not found:") : _("The file could not be opened:"), cn_basename(target), r); abandon(a); return; }
        r = load_file(a, target);
        if (r == -EFBIG) { cn_offer_wordpad(a, target); abandon(a); return; }
        if (r) { failure(a, _("The file could not be opened:"), cn_basename(target), r); abandon(a); return; }
        checkpoint(a, CN_CP_OPENED);
        a->after = CN_AFTER_NONE;
        return;
    }
    if (!r && st.dir) { failure(a, _("That name is a folder:"), cn_basename(target), EISDIR); abandon(a); return; }
    save_as(a, target);
}

/* ---- commands and events ------------------------------------------------ */

static void goto_line(struct cn_app *a, const char *text)
{
    char *end; unsigned long line = strtoul(text, &end, 10);
    if (!text[0] || *end || strlen(text) > 9 || du_ta_goto_line(&a->ta, (unsigned)line))
        box(a, D_INFO, _("Go To Line"), DU_DLG_ICON_INFO, NULL, 0, 0, 0, _("The line number is beyond the total number of lines."));
}
static void menu_command(struct cn_app *a, int id)
{
    switch (id) {
    case M_NEW: guard(a, CN_AFTER_NEW); break;
    case M_OPEN: guard(a, CN_AFTER_OPEN); break;
    case M_SAVE: command_save(a); break;
    case M_SAVEAS: file_dialog(a, 1, ""); break;
    case M_PAGESETUP: case M_PRINT: if (a->printing) a->printing(a->host,id==M_PAGESETUP); break;
    case M_EXIT: guard(a, CN_AFTER_EXIT); break;
    case M_UNDO: du_ta_undo(&a->ta); after_edit(a); break;
    case M_CUT: if (du_ta_has_selection(&a->ta) && !copy_selection(a)) du_ta_delete_selection(&a->ta); after_edit(a); break;
    case M_COPY: if (du_ta_has_selection(&a->ta)) copy_selection(a); break;
    case M_PASTE: paste(a); after_edit(a); break;
    case M_DELETE: du_ta_delete_selection(&a->ta); after_edit(a); break;
    case M_FIND: show_find(a, 1); break;
    case M_FINDNEXT: find_next(a); break;
    case M_REPLACE: show_find(a, 2); break;
    case M_GOTO:
        if (!a->ta.wrap) {
            unsigned line, col; char now[16]; du_ta_line_col(&a->ta, a->ta.cursor, &line, &col); snprintf(now, sizeof(now), "%u", line);
            du_input_box(a->ui, D_GOTO, _("Go To Line"), _("Line number:"), now);
        }
        break;
    case M_SELALL: du_ta_select_all(&a->ta); break;
    case M_TIME: insert_time(a); after_edit(a); break;
    case M_WRAP: du_ta_set_wrap(&a->ta, !a->ta.wrap); cn_layout(a); break;
    case M_FONT:
        {
            const char *faces[32] = {"Inconsolata"};
            unsigned count = a->fonts ? a->fonts->families(a->font_ctx, faces, 32) : 1;
            struct du_font_choice c = a->font_choice;
            if (!a->fonts) c = (struct du_font_choice){.family="Inconsolata",.points=9,.style=a->ta.bold ? DU_FONT_BOLD : 0};
            struct du_font_face catalog[32];
            unsigned n=a->fonts && a->fonts->catalog ? a->fonts->catalog(a->font_ctx,catalog,32) : 0;
            int font_error=n ? du_font_dialog_catalog(a->ui,D_FONT,&c,catalog,n,DU_FONT_SCREEN,DU_FONT_NO_EFFECTS,a->fonts->sample,a->font_ctx) :
                du_font_dialog(a->ui,D_FONT,&c,faces,count,DU_FONT_NO_EFFECTS | (a->fonts ? 0 : DU_FONT_FIXED_CELL),a->fonts ? a->fonts->sample : NULL,a->font_ctx);
            if (font_error)
                failure(a, _("The Font dialog could not be opened:"), "", ENOMEM);
            if (a->fonts && a->ui->dialog.kind==DU_DLG_FONT) {
                du_font_size_limits(a->ui,6,72);
                du_font_support(a->ui,a->fonts->supported,a->font_ctx);
            }
        }
        break;
    case M_STATUS: a->show_status = !a->show_status; cn_layout(a); break;
    case M_HELP:
        if (!du_help(a->ui, NULL)) break;   /* G15: the CiukNote topic in CiukiOS Help */
        box(a, D_INFO, _("CiukNote Help"), DU_DLG_ICON_INFO, NULL, 0, 0, 0,
            _("File: Ctrl+N New, Ctrl+O Open, Ctrl+S Save\n"
              "Edit: Ctrl+Z Undo, Ctrl+X Cut, Ctrl+C Copy, Ctrl+V Paste\n"
              "Ctrl+A Select all, F5 Time and date\n"
              "Search: Ctrl+F Find, F3 Find next, Ctrl+H Replace, Ctrl+G Go to\n"
              "Menus: F10 or Alt+letter\n---\nDouble-click selects a word. Limit %s bytes.\n"
              "In a file dialog a pattern such as *.* shows other files."), CN_LIMIT_TEXT);
        break;
    case M_ABOUT:
        if (du_about(a->ui, "CiukNote", _("Plain text editor.\nlibdeskui and CiukNote: MIT license."))) {
            box(a, D_INFO, _("About CiukNote"), DU_DLG_ICON_INFO, NULL, 0, 0, 0,
                _("CiukiOS CiukNote\nClassic computing, one woof at a time.\n---\nDedicated to Ciuki.\nTango 0.8.90 icons: Public Domain.\n"
                "Ciuki portrait: separate project asset.\nlibdeskui and CiukNote: MIT license."));
            if (a->ciuki) du_dialog_icon(a->ui, a->ciuki32);
        }
        break;
    default: break;
    }
}
static void widget_command(struct cn_app *a, int id)
{
    switch (id) {
    case W_FNEXT: find_next(a); break;
    case W_FDIR: a->find_up = !a->find_up; du_set_text(W(a, W_FDIR), a->find_up ? _("&Up") : _("&Down")); break;
    case W_FCLOSE: hide_find(a); break;
    case W_RONE: replace_one(a); after_edit(a); break;
    case W_RALL:
        replace_all(a);
        if (a->ta.limit_hit) limit_message(a, 1);
        break;
    default: break;
    }
}
static void dialog_result(struct cn_app *a, int id, int index, const char *text)
{
    switch (id) {
    case D_CHANGES:
        if (index == 0) {
            if (!a->named) { file_dialog(a, 1, ""); return; }
            int r = save_file(a, a->path);
            if (r) { abandon(a); failure(a, _("The file could not be saved:"), document_name(a), r); }
            else proceed(a);
        } else if (index == 1) proceed(a);
        else abandon(a);
        break;
    case D_OPEN: case D_SAVE:
        if (index == 0) file_chosen(a, id == D_SAVE, text);
        else abandon(a);
        break;
    case D_GOTO: if (index == 0) goto_line(a, text); break;
    case D_BIG:
        if (index == 0) {
            int r = a->wordpad(a->host, a->pending);
            if (r) failure(a, _("WordPad could not be started for:"), cn_basename(a->pending), r);
        }
        break;
    case D_FONT:
        if (!index) {
            struct du_font_choice c;
            if (!du_font_parse(text, &c)) {
                if (a->fonts) {
                    int error=a->fonts->apply(a->font_ctx, &a->ta, &c);
                    if (!error) {
                        a->font_choice=c; du_ta_fit(&a->ta,W(a,W_TEXT)->box); du_ta_reveal(&a->ta);
                        du_invalidate(a->ui,W(a,W_TEXT)->box);
                    } else failure(a,_("The font could not be selected:"),c.family,error);
                } else a->ta.bold = !!(c.style & DU_FONT_BOLD);
            }
        }
        break;
    case D_CREATE:
        if (index == 0) {
            int r = a->fs->save(a->fs->ctx, a->pending, "", 0);
            if (r) failure(a, _("The file could not be created:"), cn_basename(a->pending), r);
            else {
                du_ta_set_text(&a->ta, "", 0);
                snprintf(a->path, sizeof(a->path), "%s", a->pending); a->named = 1; a->crlf = 1; a->note[0] = 0;
            }
        }
        break;
    default: break;
    }
}

void cn_event(struct du_ui *u, const struct du_event *e, void *ctx)
{
    struct cn_app *a = ctx; int id = e->id;
    switch (e->type) {
    case DU_EV_CHANGE:
        if (id == W_TEXT) after_edit(a);
        else if (id == W_FCASE) a->match_case = W(a, W_FCASE)->value != 0;   /* fx-w98audit: a real check box, as Notepad's Find */
        return;
    case DU_EV_CONTEXT:
        if (id == W_TEXT) { cn_refresh(a); du_popup(u, a->popup, 6, e->x, e->y, W_TEXT); }
        return;
    case DU_EV_COMMIT:
        if (id == W_FIND) find_next(a);
        else if (id == W_REPL) { replace_one(a); after_edit(a); }
        break;
    case DU_EV_CANCEL:
        if (id == W_FIND || id == W_REPL) hide_find(a);
        return;
    case DU_EV_KEY:   /* Esc on a find bar button */
        if (e->key == DU_KEY_ESC && a->find_mode && id >= W_FLABEL && id <= W_RALL) hide_find(a);
        return;
    case DU_EV_DIALOG: dialog_result(a, id, e->index, e->text); break;
    case DU_EV_DROPFILES:
        /* fx-19 WM_DROPFILES, as Windows Notepad: the first dropped file is
         * opened, after the usual question about unsaved changes. */
        if (u->dialog.kind || du_drop_file(0, a->dropped, sizeof(a->dropped)) <= 0 || !a->dropped[0]) return;
        guard(a, CN_AFTER_DROP);
        break;
    case DU_EV_ACTIVATE:
        if (id >= W_TEXT) widget_command(a, id); else menu_command(a, id);
        break;
    default: return;
    }
    du_invalidate_widget(u,W_TEXT); cn_refresh(a);
}

/* ---- lifecycle ---------------------------------------------------------- */

static void resize_layout(struct du_ui *u, void *user)
{ (void)u; cn_layout(user); }

int cn_attach(struct cn_app *a, struct du_ui *u)
{
    a->ui = u; u->event = cn_event; u->user = a; u->layout = resize_layout;
    if (du_ta_init(&a->ta, CN_LIMIT)) return -ENOMEM;
    if (a->fonts) (void)a->fonts->apply(a->font_ctx, &a->ta, &a->font_choice);
    char documents[161];
    a->crlf = 1; a->show_status = 1; snprintf(a->dir,sizeof(a->dir),"%s",profile_documents(documents));
    memcpy(a->file_items, file_template, sizeof(file_template));
    memcpy(a->edit_items, edit_template, sizeof(edit_template));
    memcpy(a->format_items, format_template, sizeof(format_template));
    memcpy(a->view_items, view_template, sizeof(view_template));
    memcpy(a->help_items, help_template, sizeof(help_template));
    memcpy(a->popup, popup_template, sizeof(popup_template));
    translate_buttons();
    translate_items(a->file_items, sizeof(file_template) / sizeof(*file_template), "menu:file");
    translate_items(a->edit_items, sizeof(edit_template) / sizeof(*edit_template), "menu:edit");
    translate_items(a->format_items, sizeof(format_template) / sizeof(*format_template), "menu:format");
    translate_items(a->view_items, sizeof(view_template) / sizeof(*view_template), "menu:view");
    translate_items(a->help_items, sizeof(help_template) / sizeof(*help_template), "menu:help");
    translate_items(a->popup, sizeof(popup_template) / sizeof(*popup_template), "menu:popup");
    a->menus[0] = (struct du_menu){C_("menu:bar", "&File"), a->file_items, sizeof(file_template) / sizeof(*file_template)};
    a->menus[1] = (struct du_menu){C_("menu:bar", "&Edit"), a->edit_items, sizeof(edit_template) / sizeof(*edit_template)};
    a->menus[2] = (struct du_menu){C_("menu:bar", "F&ormat"), a->format_items, sizeof(format_template) / sizeof(*format_template)};
    a->menus[3] = (struct du_menu){C_("menu:bar", "&View"), a->view_items, sizeof(view_template) / sizeof(*view_template)};
    a->menus[4] = (struct du_menu){C_("menu:bar", "&Help"), a->help_items, sizeof(help_template) / sizeof(*help_template)};
    u->menus = a->menus; u->menu_count = 5;
    struct du_rect zero = {0, 0, 0, 0};
    struct du_widget *text = du_add(u, DU_TEXTAREA, W_TEXT, zero, "");
    if (!text) return -ENOMEM;
    text->data = &a->ta; text->accepts_tab = 1;
    du_add(u, DU_STATUS, W_STATUS, zero, "");
    du_add(u, DU_LABEL, W_FLABEL, zero, _("Find &what:")); du_add(u, DU_EDIT, W_FIND, zero, "");
    du_add(u, DU_BUTTON, W_FNEXT, zero, _("Find &Next")); du_add(u, DU_BUTTON, W_FDIR, zero, _("&Down"));
    du_add(u, DU_CHECKBOX, W_FCASE, zero, _("Match &case")); du_add(u, DU_BUTTON, W_FCLOSE, zero, "X");
    du_add(u, DU_LABEL, W_RLABEL, zero, _("Re&place with:")); du_add(u, DU_EDIT, W_REPL, zero, "");
    du_add(u, DU_BUTTON, W_RONE, zero, _("&Replace")); du_add(u, DU_BUTTON, W_RALL, zero, _("Replace &All"));
    if (a->portrait) {
        uint32_t *pixels = malloc(256 * 256 * 4);
        if (pixels && !a->portrait(pixels)) { shrink32(pixels, a->ciuki32); a->ciuki = 1; }
        free(pixels);
    }
    cn_layout(a);
    du_focus(u, W_TEXT);
    cn_refresh(a);
    checkpoint(a, CN_CP_READY);
    return 0;
}
void cn_detach(struct cn_app *a) { du_ta_free(&a->ta); }

int cn_open_argument(struct cn_app *a, const char *path)
{
    char target[CN_PATH]; struct cn_stat st;
    int r = cn_resolve(target, "/", path);
    if (r) { failure(a, _("The file could not be opened:"), path, r); return r; }
    r = a->fs->stat(a->fs->ctx, target, &st);
    if (r == -ENOENT) {
        snprintf(a->pending, sizeof(a->pending), "%s", target);
        char shown[40]; shorten(shown, sizeof(shown), cn_basename(target), 32);
        box(a, D_CREATE, "CiukNote", DU_DLG_ICON_QUESTION, yes_no, 2, 0, 1,
            _("Cannot find the %s file.\n\nDo you want to create a new file?"), shown);
        return r;
    }
    if (!r && st.dir) r = -EISDIR;
    if (!r) r = load_file(a, target);
    if (r == -EFBIG) cn_offer_wordpad(a, target);
    else if (r) failure(a, _("The file could not be opened:"), cn_basename(target), r);
    else checkpoint(a, CN_CP_OPENED);
    cn_refresh(a);
    return r;
}

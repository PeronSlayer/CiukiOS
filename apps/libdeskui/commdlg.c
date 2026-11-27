/* SPDX-License-Identifier: MIT
 * G16 common dialogs: Font, Color, Browse for Folder, Find and Replace.
 * Modal panels inside the client window like every toolkit dialog; behaviour
 * and sources in docs/design/common-dialogs.md. The basic-colour table is the
 * one of the Windows common colour dialog (as in Wine's comdlg32/colordlg.c,
 * LGPL 2.1); the HSL arithmetic is Microsoft KB Q29240 (HLSMAX 240). */
#include "internal.h"
#include "l10n.h"
#include "../desktop/documents.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define BTN_W 75
#define BTN_H 23
#define CD_BUTTON (-1000)               /* the first two dialog items close the dialog (dialog.c ID_BUTTON) */

/* Truncating copy: names longer than the field are cut, never refused. */
static void copy_str(char *dst, size_t size, const char *src)
{
    size_t n = strlen(src);
    if (n >= size) n = size - 1;
    memcpy(dst, src, n); dst[n] = 0;
}
static unsigned lower(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static void trim(char *s)
{
    char *start = s; while (*start == ' ') start++;
    if (start != s) memmove(s, start, strlen(start) + 1);
    size_t n = strlen(s); while (n && s[n - 1] == ' ') s[--n] = 0;
}
static int ci_prefix(const char *text, const char *prefix)
{
    for (; *prefix; text++, prefix++) if (lower((unsigned char)*text) != lower((unsigned char)*prefix)) return 0;
    return 1;
}
static void damage(struct du_ui *u) { du_dialog_damage(u); }
static int ci_cmp(const char *a, const char *b)
{
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) { a++; b++; }
    return (int)lower((unsigned char)*a) - (int)lower((unsigned char)*b);
}

/* ======================================================================= */
/* Find and Replace                                                        */
/* ======================================================================= */
static int word_char(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c >= 0x80; }

int du_find_text(const char *text, size_t length, size_t from, const struct du_find *f, size_t *lo, size_t *hi)
{
    size_t n = strlen(f->what);
    if (!n || n > length) return 0;
    int down = (f->flags & DU_FIND_DOWN) != 0, whole = (f->flags & DU_FIND_WHOLE) != 0, match_case = (f->flags & DU_FIND_CASE) != 0;
    int64_t i = down ? (int64_t)from : from >= n ? (int64_t)(from - n) : -1;
    for (; i >= 0 && (size_t)i + n <= length; i += down ? 1 : -1) {
        size_t k = 0;
        for (; k < n; k++) {
            unsigned a = (unsigned char)text[(size_t)i + k], b = (unsigned char)f->what[k];
            if (match_case ? a != b : lower(a) != lower(b)) break;
        }
        if (k < n) continue;
        if (whole && (((size_t)i && word_char((unsigned char)text[(size_t)i - 1])) ||
                      ((size_t)i + n < length && word_char((unsigned char)text[(size_t)i + n])))) continue;
        *lo = (size_t)i; *hi = (size_t)i + n;
        return 1;
    }
    return 0;
}

enum { FD_NEXT, FD_CANCEL, FD_WHAT_L, FD_WHAT, FD_WITH_L, FD_WITH, FD_WHOLE, FD_CASE, FD_GROUP, FD_UP, FD_DOWN, FD_REPLACE, FD_ALL, FD_STATUS };
enum { FID_WHAT = -10300, FID_WITH, FID_WHOLE, FID_CASE, FID_UP, FID_DOWN, FID_REPLACE, FID_ALL, FID_STATUS };
struct find_state { du_find_fn fn; void *ctx; int replace; };

static struct du_find find_gather(struct du_dialog *d, int replace)
{
    struct du_find f; memset(&f, 0, sizeof(f));
    copy_str(f.what, sizeof(f.what), d->items[FD_WHAT].text);
    if (replace) copy_str(f.with, sizeof(f.with), d->items[FD_WITH].text);
    f.flags = (d->items[FD_DOWN].value ? DU_FIND_DOWN : 0) | (d->items[FD_WHOLE].value ? DU_FIND_WHOLE : 0) | (d->items[FD_CASE].value ? DU_FIND_CASE : 0);
    if (replace) f.flags |= DU_FIND_DOWN;       /* Replace has no direction: it searches forward */
    return f;
}

void du_find_status(struct du_ui *u, const char *text)
{
    if (u->dialog.kind != DU_DLG_FIND) return;
    du_set_text(&u->dialog.items[FD_STATUS], text); du_invalidate(u, u->dialog.items[FD_STATUS].box);
}

static void find_enable(struct du_dialog *d)
{
    int empty = !d->items[FD_WHAT].text[0];
    d->items[FD_NEXT].disabled = (uint8_t)empty;
    d->items[FD_REPLACE].disabled = d->items[FD_ALL].disabled = (uint8_t)empty;
}

static void find_run(struct du_ui *u, int action)
{
    struct du_dialog *d = &u->dialog; struct find_state *s = d->state;
    if (!d->items[FD_WHAT].text[0]) return;
    struct du_find f = find_gather(d, s->replace);
    du_find_status(u, "");
    if (s->fn) DU_APP_CALL(u, s->fn(u, action, &f, s->ctx));
    if (u->dialog.kind == DU_DLG_FIND) damage(u);
}

static int find_accept(struct du_ui *u, int button, void *arg)
{
    (void)arg;
    if (button != 0) return 0;               /* Cancel: close */
    find_run(u, DU_FIND_NEXT);               /* Enter or Find Next: the dialog stays open */
    return 1;
}

static int find_event(struct du_ui *u, const struct du_event *e)
{
    struct du_dialog *d = &u->dialog;
    if (e->type == DU_EV_CHANGE && e->id == FID_WHAT) { find_enable(d); du_find_status(u, ""); du_invalidate(u, d->box); return 1; }
    if (e->type == DU_EV_ACTIVATE && e->id == FID_REPLACE) { find_run(u, DU_FIND_REPLACE); return 1; }
    if (e->type == DU_EV_ACTIVATE && e->id == FID_ALL) { find_run(u, DU_FIND_REPLACE_ALL); return 1; }
    return 0;
}

int du_find_dialog(struct du_ui *u, int id, int replace, const struct du_find *initial, du_find_fn fn, void *ctx)
{
    unsigned flags = initial ? initial->flags : DU_FIND_DOWN;
    int refused = du_dialog_begin(u, DU_DLG_FIND, id, replace ? C_("dialog title","Replace") : C_("dialog title","Find"), "");
    if (refused < 0) return DU_DIALOG_REFUSED;
    struct du_dialog *d = &u->dialog;
    struct find_state *s = calloc(1, sizeof(*s));
    if (!s) { du_dialog_close(u); return refused ? DU_DIALOG_REFUSED : -ENOMEM; }
    s->fn = fn; s->ctx = ctx; s->replace = replace != 0;
    d->state = s; d->free_state = free;
    d->buttons = 2; d->cancel = 1; d->focus = FD_WHAT; d->accept = find_accept; d->on_event = find_event;
    d->modeless = 1;   /* fx-owned-dialogs: FindText / ReplaceText are modeless */
    /* fx-l10n: the buttons and the label column widen for longer
     * translations; English keeps 96 and 82 px (its texts fit). */
    const char *next = C_("dialog:find","&Find Next"), *close = replace ? _("Close") : _("Cancel");
    const char *what_l = C_("dialog:find","Fi&nd what:"), *with_l = C_("dialog:find","Re&place with:");
    const char *repl_l = C_("dialog:find","&Replace"), *all_l = C_("dialog:find","Replace &All");
    const char *const buttons[4] = {next, close, repl_l, all_l};
    static const char *const english[4] = {"&Find Next", "", "&Replace", "Replace &All"};   /* l10n-ignore: the English msgids, compared to keep the English layout */
    int bw = 96, lw = 82;
    for (int k = 0; k < (replace ? 4 : 2); k++)
        if (k != 1 && strcmp(buttons[k], english[k])) { int t = du_label_width(buttons[k]) + 20; if (t > bw) bw = t; }
    if (strcmp(what_l, "Fi&nd what:")) { int t = du_label_width(what_l) + 6; if (t > lw) lw = t; }
    if (replace && strcmp(with_l, "Re&place with:")) { int t = du_label_width(with_l) + 6; if (t > lw) lw = t; }
    int w = 404 + (bw - 96) + (lw - 82), h = replace ? 204 : 180;
    du_dialog_place(u, w, h);
    struct du_rect b = d->box; int y = du_dialog_body_y(d) + 14, bx = b.x + b.w - 14 - bw, ex = b.x + 14 + lw + 4;
    du_dialog_item(u, FD_NEXT, DU_BUTTON, CD_BUTTON, next)->box = (struct du_rect){bx, y - 2, bw, BTN_H};
    du_dialog_item(u, FD_CANCEL, DU_BUTTON, CD_BUTTON - 1, close)->box = (struct du_rect){bx, y - 2 + (replace ? 3 : 1) * 28, bw, BTN_H};
    du_dialog_item(u, FD_WHAT_L, DU_LABEL, 0, what_l)->box = (struct du_rect){b.x + 14, y, lw, 22};
    struct du_widget *what = du_dialog_item(u, FD_WHAT, DU_EDIT, FID_WHAT, initial ? initial->what : "");
    what->box = (struct du_rect){ex, y, bx - 10 - ex, 22}; what->anchor = 0;
    int row = y + 30;
    du_dialog_item(u, FD_WITH_L, DU_LABEL, 0, with_l)->box = (struct du_rect){b.x + 14, row, lw, 22};
    struct du_widget *with = du_dialog_item(u, FD_WITH, DU_EDIT, FID_WITH, initial ? initial->with : "");
    with->box = (struct du_rect){ex, row, bx - 10 - ex, 22};
    with->hidden = !replace; d->items[FD_WITH_L].hidden = !replace;
    du_dialog_item(u, FD_REPLACE, DU_BUTTON, FID_REPLACE, repl_l)->box = (struct du_rect){bx, y - 2 + 28, bw, BTN_H};
    du_dialog_item(u, FD_ALL, DU_BUTTON, FID_ALL, all_l)->box = (struct du_rect){bx, y - 2 + 56, bw, BTN_H};
    d->items[FD_REPLACE].hidden = d->items[FD_ALL].hidden = !replace;
    int cy = row + (replace ? 34 : 32);
    struct du_widget *whole = du_dialog_item(u, FD_WHOLE, DU_CHECKBOX, FID_WHOLE, C_("dialog:find","Match &whole word only"));
    whole->box = (struct du_rect){b.x + 14, cy, 170, 20}; whole->value = (flags & DU_FIND_WHOLE) != 0;
    struct du_widget *cs = du_dialog_item(u, FD_CASE, DU_CHECKBOX, FID_CASE, C_("dialog:find","Match &case"));
    cs->box = (struct du_rect){b.x + 14, cy + 24, 170, 20}; cs->value = (flags & DU_FIND_CASE) != 0;
    struct du_widget *group = du_dialog_item(u, FD_GROUP, DU_GROUP, 0, _("Direction"));
    group->box = (struct du_rect){b.x + 196, cy - 8, 96, 56};
    struct du_widget *up = du_dialog_item(u, FD_UP, DU_RADIO, FID_UP, C_("dialog:find","&Up"));
    up->box = (struct du_rect){b.x + 206, cy + 8, 60, 18}; up->total = 3041; up->value = !(flags & DU_FIND_DOWN);
    struct du_widget *down = du_dialog_item(u, FD_DOWN, DU_RADIO, FID_DOWN, C_("dialog:find","&Down"));
    down->box = (struct du_rect){b.x + 206, cy + 26, 60, 18}; down->total = 3041; down->value = (flags & DU_FIND_DOWN) != 0;
    if (replace) group->hidden = up->hidden = down->hidden = 1;   /* Replace has no direction */
    du_dialog_item(u, FD_STATUS, DU_LABEL, 0, "")->box = (struct du_rect){b.x + 14, b.y + b.h - 3 - 24, b.w - 28, 16};
    find_enable(d);
    return refused ? DU_DIALOG_REFUSED : 0;
}

/* ======================================================================= */
/* Colour                                                                  */
/* ======================================================================= */
#define HLSMAX 240
#define RGBMAX 255
static const uint32_t basic_bgr[48] = {
    0x008080FF, 0x0080FFFF, 0x0080FF80, 0x0080FF00, 0x00FFFF80, 0x00FF8000, 0x00C080FF, 0x00FF80FF,
    0x000000FF, 0x0000FFFF, 0x0000FF80, 0x0040FF00, 0x00FFFF00, 0x00C08000, 0x00C08080, 0x00FF00FF,
    0x00404080, 0x004080FF, 0x0000FF00, 0x00808000, 0x00804000, 0x00FF8080, 0x00400080, 0x008000FF,
    0x00000080, 0x000080FF, 0x00008000, 0x00408000, 0x00FF0000, 0x00A00000, 0x00800080, 0x00FF0080,
    0x00000040, 0x00004080, 0x00004000, 0x00404000, 0x00800000, 0x00400000, 0x00400040, 0x00800040,
    0x00000000, 0x00008080, 0x00408080, 0x00808080, 0x00808040, 0x00C0C0C0, 0x00400040, 0x00FFFFFF};
static uint32_t basic_rgb(unsigned i) { uint32_t c = basic_bgr[i]; return ((c & 0xff) << 16) | (c & 0xff00) | ((c >> 16) & 0xff); }

void du_rgb_to_hsl(uint32_t rgb, unsigned *h, unsigned *s, unsigned *l)
{
    int r = (int)((rgb >> 16) & 0xff), g = (int)((rgb >> 8) & 0xff), b = (int)(rgb & 0xff);
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int L = (((mx + mn) * HLSMAX) + RGBMAX) / (2 * RGBMAX), S, H;
    if (mx == mn) { S = 0; H = HLSMAX * 2 / 3; }
    else {
        if (L <= HLSMAX / 2) S = (((mx - mn) * HLSMAX) + ((mx + mn) / 2)) / (mx + mn);
        else S = (((mx - mn) * HLSMAX) + ((2 * RGBMAX - mx - mn) / 2)) / (2 * RGBMAX - mx - mn);
        int rd = (((mx - r) * (HLSMAX / 6)) + ((mx - mn) / 2)) / (mx - mn);
        int gd = (((mx - g) * (HLSMAX / 6)) + ((mx - mn) / 2)) / (mx - mn);
        int bd = (((mx - b) * (HLSMAX / 6)) + ((mx - mn) / 2)) / (mx - mn);
        if (r == mx) H = bd - gd; else if (g == mx) H = HLSMAX / 3 + rd - bd; else H = HLSMAX * 2 / 3 + gd - rd;
        if (H < 0) H += HLSMAX;
        if (H >= HLSMAX) H -= HLSMAX;
    }
    *h = (unsigned)H; *s = (unsigned)S; *l = (unsigned)L;
}

static int hue_to_rgb(int n1, int n2, int hue)
{
    if (hue < 0) hue += HLSMAX;
    if (hue > HLSMAX) hue -= HLSMAX;
    if (hue < HLSMAX / 6) return n1 + (((n2 - n1) * hue + (HLSMAX / 12)) / (HLSMAX / 6));
    if (hue < HLSMAX / 2) return n2;
    if (hue < (HLSMAX * 2) / 3) return n1 + (((n2 - n1) * (((HLSMAX * 2) / 3) - hue) + (HLSMAX / 12)) / (HLSMAX / 6));
    return n1;
}

uint32_t du_hsl_to_rgb(unsigned hh, unsigned ss, unsigned ll)
{
    int H = (int)hh, S = (int)ss, L = (int)ll, R, G, B;
    if (S > HLSMAX) S = HLSMAX;
    if (L > HLSMAX) L = HLSMAX;
    if (!S) R = G = B = (L * RGBMAX) / HLSMAX;
    else {
        int m2 = L <= HLSMAX / 2 ? (L * (HLSMAX + S) + (HLSMAX / 2)) / HLSMAX : L + S - ((L * S) + (HLSMAX / 2)) / HLSMAX, m1 = 2 * L - m2;
        R = (hue_to_rgb(m1, m2, H + HLSMAX / 3) * RGBMAX + (HLSMAX / 2)) / HLSMAX;
        G = (hue_to_rgb(m1, m2, H) * RGBMAX + (HLSMAX / 2)) / HLSMAX;
        B = (hue_to_rgb(m1, m2, H - HLSMAX / 3) * RGBMAX + (HLSMAX / 2)) / HLSMAX;
    }
    if (R > RGBMAX) R = RGBMAX;
    if (G > RGBMAX) G = RGBMAX;
    if (B > RGBMAX) B = RGBMAX;
    if (R < 0) R = 0;
    if (G < 0) G = 0;
    if (B < 0) B = 0;
    return ((uint32_t)R << 16) | ((uint32_t)G << 8) | (uint32_t)B;
}

int du_color_parse(const char *text, uint32_t *rgb)
{
    if (!text || text[0] != '#' || strlen(text) != 7) return -EINVAL;
    char *end; unsigned long v = strtoul(text + 1, &end, 16);
    if (*end) return -EINVAL;
    *rgb = (uint32_t)v;
    return 0;
}

/* Labels precede the control their mnemonic selects; each channel is label, edit, up-down. */
enum { CL_OK, CL_CANCEL, CL_BASIC_L, CL_BASIC, CL_CUSTOM_L, CL_CUSTOM, CL_DEFINE, CL_SPECTRUM, CL_LUM, CL_PREVIEW, CL_SOLID_L,
       CL_CH, CL_ADD = CL_CH + 18, CL_ITEMS };
#define CL_CH_L(i) (CL_CH + 3 * (i))
#define CL_ED(i) (CL_CH + 3 * (i) + 1)
#define CL_UD(i) (CL_CH + 3 * (i) + 2)
enum { CID_DEFINE = -10400, CID_ADD, CID_BASIC, CID_CUSTOM, CID_SPECTRUM, CID_LUM, CID_PREVIEW, CID_ED = -10420, CID_UD = -10440 };
#define CELL_W 24
#define CELL_H 20
#define SPEC_W 150
#define SPEC_H 120
#define LUM_W 14
#define COLOR_W0 222
#define COLOR_W1 500
struct color_state {
    uint32_t rgb, own[16], *custom;
    unsigned h, s, l;
    int sel_basic, sel_custom, expanded, prevent_full, next_custom, hold;
};

static struct color_state *color_of(struct du_ui *u) { return u->dialog.state; }
static const unsigned channel_max[6] = {239, HLSMAX, HLSMAX, 255, 255, 255};   /* hue, sat, lum, red, green, blue */

static void color_show_values(struct du_ui *u, int skip)
{
    struct du_dialog *d = &u->dialog; struct color_state *c = color_of(u);
    unsigned v[6] = {c->h, c->s, c->l, (c->rgb >> 16) & 0xff, (c->rgb >> 8) & 0xff, c->rgb & 0xff};
    for (int i = 0; i < 6; i++) {
        d->items[CL_UD(i)].value = (int)v[i];
        if (i == skip) continue;
        char t[8]; snprintf(t, sizeof(t), "%u", v[i]);
        if (strcmp(d->items[CL_ED(i)].text, t)) { du_set_text(&d->items[CL_ED(i)], t); du_invalidate(u, d->items[CL_ED(i)].box); }
    }
    du_invalidate(u, d->box);
}

static void color_set_rgb(struct du_ui *u, uint32_t rgb, int skip)
{
    struct color_state *c = color_of(u);
    c->rgb = rgb & 0xffffff;
    du_rgb_to_hsl(c->rgb, &c->h, &c->s, &c->l);
    color_show_values(u, skip);
}
static void color_set_hsl(struct du_ui *u, unsigned h, unsigned s, unsigned l, int skip)
{
    struct color_state *c = color_of(u);
    c->h = h; c->s = s; c->l = l;
    c->rgb = du_hsl_to_rgb(h, s, l);
    color_show_values(u, skip);
}

/* The colour channel captions (translated at use). */
static const char *const color_channel_names[6] = {NC_("dialog:color","Hu&e:"), NC_("dialog:color","&Sat:"), NC_("dialog:color","&Lum:"),
                                                   NC_("dialog:color","&Red:"), NC_("dialog:color","&Green:"), NC_("dialog:color","Bl&ue:")};
static int color_channel_width(const struct du_dialog *d)
{
    int width=34;
    for(int i=0;i<6;i++) {int need=du_label_width(d->items[CL_CH_L(i)].text)+2;if(width<need)width=need;}
    return width;
}
static void color_layout(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct color_state *c = color_of(u);
    struct du_rect b = d->box; int x = b.x + 14, y = du_dialog_body_y(d) + 10, xr = x + CELL_W * 8 + 22, vis = c->expanded;
    d->items[CL_BASIC_L].box = (struct du_rect){x, y, 192, 15};
    d->items[CL_BASIC].box = (struct du_rect){x, y + 16, CELL_W * 8, CELL_H * 6};
    d->items[CL_CUSTOM_L].box = (struct du_rect){x, y + 144, 192, 15};
    d->items[CL_CUSTOM].box = (struct du_rect){x, y + 160, CELL_W * 8, CELL_H * 2};
    d->items[CL_OK].box = (struct du_rect){x, y + 208, BTN_W, BTN_H};
    d->items[CL_CANCEL].box = (struct du_rect){x + 117, y + 208, BTN_W, BTN_H};
    d->items[CL_DEFINE].box = (struct du_rect){x, y + 236, CELL_W * 8, BTN_H};
    d->items[CL_SPECTRUM].box = (struct du_rect){xr, y, SPEC_W, SPEC_H};
    d->items[CL_LUM].box = (struct du_rect){xr + SPEC_W + 8, y, LUM_W, SPEC_H};
    d->items[CL_PREVIEW].box = (struct du_rect){xr, y + 132, 72, 44};
    d->items[CL_SOLID_L].box = (struct du_rect){xr, y + 180, 72, 15};
    d->items[CL_ADD].box = (struct du_rect){xr, y + 236, 180, BTN_H};
    {   /* fx-l10nfit: the two wide buttons take the room their labels need (English keeps 192 and 180). */
        int need = du_label_width(d->items[CL_DEFINE].text) + 12, room = xr - 6 - x;
        if (need > d->items[CL_DEFINE].box.w) d->items[CL_DEFINE].box.w = need < room ? need : room;
        need = du_label_width(d->items[CL_ADD].text) + 12; room = b.x + b.w - 12 - xr;
        if (need > d->items[CL_ADD].box.w) d->items[CL_ADD].box.w = need < room ? need : room;
    }
    /* Measure every channel caption in both languages (including Green:). */
    int lw=color_channel_width(d), step=lw+50+8;
    if(step<100)step=100;
    for (int i = 0; i < 6; i++) {
        int col = i / 3, row = i % 3, lx = xr + 80 + col * step, ly = y + 132 + row * 28;
        d->items[CL_CH_L(i)].box = (struct du_rect){lx, ly, lw, 22};
        d->items[CL_ED(i)].box = (struct du_rect){lx + lw + 2, ly, 32, 22};
        d->items[CL_UD(i)].box = (struct du_rect){lx + lw + 34, ly, 16, 22};
    }
    for (int i = CL_SPECTRUM; i < CL_ITEMS; i++) d->items[i].hidden = (uint8_t)!vis;
    d->items[CL_DEFINE].disabled = (uint8_t)(c->prevent_full || vis);
}

static void color_resize(struct du_ui *u)
{
    struct color_state *c = color_of(u);
    int lw=color_channel_width(&u->dialog), step=lw+50+8;
    if(step<100)step=100;
    int expanded=14+CELL_W*8+22+80+step+lw+34+16+DESK_FRAME_BORDER+8;
    if(expanded<COLOR_W1)expanded=COLOR_W1;
    du_dialog_place(u, c->expanded ? expanded : COLOR_W0, 3 + 24 + 10 + 236 + BTN_H + 14);
    color_layout(u);
    damage(u);
}

static int color_accept(struct du_ui *u, int button, void *arg)
{
    (void)arg;
    if (button) return 0;
    char text[12]; snprintf(text, sizeof(text), "#%06X", (unsigned)color_of(u)->rgb);
    du_dialog_finish(u, 0, text);
    return 1;
}

static void color_cell(struct du_ui *u, int custom, int x, int y)
{
    struct du_dialog *d = &u->dialog; struct color_state *c = color_of(u);
    struct du_rect r = d->items[custom ? CL_CUSTOM : CL_BASIC].box;
    int col = (x - r.x) / CELL_W, row = (y - r.y) / CELL_H;
    if (col < 0 || col > 7 || row < 0 || row >= (custom ? 2 : 6)) return;
    int i = row * 8 + col;
    if (custom) { c->sel_custom = i; c->sel_basic = -1; color_set_rgb(u, c->custom[i], -1); }
    else { c->sel_basic = i; c->sel_custom = -1; color_set_rgb(u, basic_rgb((unsigned)i), -1); }
}

static void color_spectrum(struct du_ui *u, int x, int y)
{
    struct du_dialog *d = &u->dialog; struct color_state *c = color_of(u);
    struct du_rect r = d->items[CL_SPECTRUM].box;
    int px = x - r.x, py = y - r.y;
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    if (px > r.w - 1) px = r.w - 1;
    if (py > r.h - 1) py = r.h - 1;
    c->sel_basic = c->sel_custom = -1;
    color_set_hsl(u, (unsigned)(px * 239 / (r.w - 1)), (unsigned)(HLSMAX - py * HLSMAX / (r.h - 1)), c->l, -1);
}
static void color_lum(struct du_ui *u, int y)
{
    struct du_dialog *d = &u->dialog; struct color_state *c = color_of(u);
    struct du_rect r = d->items[CL_LUM].box;
    int py = y - r.y; if (py < 0) py = 0; if (py > r.h - 1) py = r.h - 1;
    c->sel_basic = c->sel_custom = -1;
    color_set_hsl(u, c->h, c->s, (unsigned)(HLSMAX - py * HLSMAX / (r.h - 1)), -1);
}

static int color_event(struct du_ui *u, const struct du_event *e)
{
    struct du_dialog *d = &u->dialog; struct color_state *c = color_of(u);
    if (e->type == DU_EV_POINTER && (e->index == DU_POINTER_DOWN || (e->index == DU_POINTER_MOVE && e->key == 1))) {
        if (e->index == DU_POINTER_DOWN && e->key != 1) return 1;
        if (e->index == DU_POINTER_DOWN) c->hold = e->id;
        if (e->index == DU_POINTER_MOVE && c->hold != e->id) return 1;
        if (e->id == CID_BASIC) color_cell(u, 0, e->x, e->y);
        else if (e->id == CID_CUSTOM) color_cell(u, 1, e->x, e->y);
        else if (e->id == CID_SPECTRUM) color_spectrum(u, e->x, e->y);
        else if (e->id == CID_LUM) color_lum(u, e->y);
        return 1;
    }
    if (e->type == DU_EV_POINTER) { if (e->index == DU_POINTER_UP || e->index == DU_POINTER_CANCEL) c->hold = 0; return 1; }
    if (e->type == DU_EV_ACTIVATE && e->id == CID_DEFINE) { c->expanded = 1; color_resize(u); return 1; }
    if (e->type == DU_EV_ACTIVATE && e->id == CID_ADD) {
        c->custom[c->next_custom] = c->rgb; c->sel_custom = c->next_custom; c->sel_basic = -1;
        c->next_custom = (c->next_custom + 1) % 16; du_invalidate(u, d->items[CL_CUSTOM].box); return 1;
    }
    if (e->type == DU_EV_CHANGE && e->id >= CID_ED - 5 && e->id <= CID_ED) {      /* an edit changed */
        int i = CID_ED - e->id;
        char *end; unsigned long v = strtoul(d->items[CL_ED(i)].text, &end, 10);
        if (v > channel_max[i]) v = channel_max[i];
        c->sel_basic = c->sel_custom = -1;
        if (i < 3) { unsigned hsl[3] = {c->h, c->s, c->l}; hsl[i] = (unsigned)v; color_set_hsl(u, hsl[0], hsl[1], hsl[2], i); }
        else { uint32_t ch[3] = {(c->rgb >> 16) & 0xff, (c->rgb >> 8) & 0xff, c->rgb & 0xff}; ch[i - 3] = (uint32_t)v; color_set_rgb(u, (ch[0] << 16) | (ch[1] << 8) | ch[2], i); }
        return 1;
    }
    if (e->type == DU_EV_CHANGE && e->id >= CID_UD - 5 && e->id <= CID_UD) {      /* an up-down changed */
        int i = CID_UD - e->id; unsigned v = (unsigned)e->index;
        c->sel_basic = c->sel_custom = -1;
        if (i < 3) { unsigned hsl[3] = {c->h, c->s, c->l}; hsl[i] = v; color_set_hsl(u, hsl[0], hsl[1], hsl[2], -1); }
        else { uint32_t ch[3] = {(c->rgb >> 16) & 0xff, (c->rgb >> 8) & 0xff, c->rgb & 0xff}; ch[i - 3] = v; color_set_rgb(u, (ch[0] << 16) | (ch[1] << 8) | ch[2], -1); }
        return 1;
    }
    return 0;
}

static int color_key(struct du_ui *u, unsigned code)
{
    struct du_dialog *d = &u->dialog; struct color_state *c = color_of(u);
    int f = d->focus; int custom = f == CL_CUSTOM;
    if ((f != CL_BASIC && f != CL_CUSTOM) || (code != DU_KEY_LEFT && code != DU_KEY_RIGHT && code != DU_KEY_UP && code != DU_KEY_DOWN)) return 0;
    int *sel = custom ? &c->sel_custom : &c->sel_basic, rows = custom ? 2 : 6;
    int i = *sel < 0 ? 0 : *sel, col = i % 8, row = i / 8;
    if (*sel >= 0) {
        if (code == DU_KEY_LEFT && col) col--; else if (code == DU_KEY_RIGHT && col < 7) col++;
        else if (code == DU_KEY_UP && row) row--; else if (code == DU_KEY_DOWN && row < rows - 1) row++;
    }
    *sel = row * 8 + col; if (custom) c->sel_basic = -1; else c->sel_custom = -1;
    color_set_rgb(u, custom ? c->custom[*sel] : basic_rgb((unsigned)*sel), -1);
    return 1;
}

static void color_frame_cell(struct du_canvas *cv, struct du_rect r, uint32_t rgb, int selected)
{
    du_fill(cv, (struct du_rect){r.x + 2, r.y + 2, r.w - 4, r.h - 4}, rgb);
    du_edge(cv, (struct du_rect){r.x + 1, r.y + 1, r.w - 2, r.h - 2}, DU_SUNKEN_THIN);
    if (selected) { du_outline(cv, r, DU_INK); du_outline(cv, (struct du_rect){r.x + 1, r.y + 1, r.w - 2, r.h - 2}, DU_INK); }
}

static void color_draw(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct color_state *c = color_of(u); struct du_canvas *cv = &u->canvas;
    struct du_rect keep = cv->clip;
    for (int i = 0; i < 48; i++) {
        struct du_rect r = d->items[CL_BASIC].box; r = (struct du_rect){r.x + (i % 8) * CELL_W, r.y + (i / 8) * CELL_H, CELL_W, CELL_H};
        color_frame_cell(cv, r, basic_rgb((unsigned)i), i == c->sel_basic);
    }
    for (int i = 0; i < 16; i++) {
        struct du_rect r = d->items[CL_CUSTOM].box; r = (struct du_rect){r.x + (i % 8) * CELL_W, r.y + (i / 8) * CELL_H, CELL_W, CELL_H};
        color_frame_cell(cv, r, c->custom[i], i == c->sel_custom);
    }
    if (d->focus == CL_BASIC && u->focused_window) du_dotted(cv, d->items[CL_BASIC].box);
    if (d->focus == CL_CUSTOM && u->focused_window) du_dotted(cv, d->items[CL_CUSTOM].box);
    if (c->expanded) {
        struct du_rect sp = d->items[CL_SPECTRUM].box, lb = d->items[CL_LUM].box;
        struct du_rect vis = du_intersection(keep, (struct du_rect){sp.x, sp.y, sp.w + 8 + lb.w, sp.h});
        for (int y = vis.y; y < vis.y + vis.h; y++) {
            for (int x = vis.x; x < vis.x + vis.w && x < sp.x + sp.w; x++) {
                int px = x - sp.x, py = y - sp.y;
                if (px < 0 || py < 0 || py >= sp.h) continue;
                du_hline(cv, x, y, 1, du_hsl_to_rgb((unsigned)(px * 239 / (sp.w - 1)), (unsigned)(HLSMAX - py * HLSMAX / (sp.h - 1)), 120));
            }
            if (y >= lb.y && y < lb.y + lb.h) du_hline(cv, lb.x, y, lb.w, du_hsl_to_rgb(c->h, c->s, (unsigned)(HLSMAX - (y - lb.y) * HLSMAX / (lb.h - 1))));
        }
        du_edge(cv, (struct du_rect){sp.x - 2, sp.y - 2, sp.w + 4, sp.h + 4}, DU_SUNKEN_THIN);
        du_edge(cv, (struct du_rect){lb.x - 2, lb.y - 2, lb.w + 4, lb.h + 4}, DU_SUNKEN_THIN);
        /* The marks of the current hue/saturation and luminance. */
        int mx = sp.x + (int)(c->h * (unsigned)(sp.w - 1) / 239), my = sp.y + (int)((HLSMAX - c->s) * (unsigned)(sp.h - 1) / HLSMAX);
        du_hline(cv, mx - 5, my, 4, DU_INK); du_hline(cv, mx + 2, my, 4, DU_INK); du_vline(cv, mx, my - 5, 4, DU_INK); du_vline(cv, mx, my + 2, 4, DU_INK);
        int ly = lb.y + (int)((HLSMAX - c->l) * (unsigned)(lb.h - 1) / HLSMAX);
        du_triangle(cv, lb.x + lb.w + 5, ly, 2, 4, DU_INK);
        struct du_rect pv = d->items[CL_PREVIEW].box;
        du_fill(cv, pv, c->rgb); du_edge(cv, pv, DU_SUNKEN);
    }
    cv->clip = keep;
}

static void color_free(void *state) { free(state); }

int du_color_dialog(struct du_ui *u, int id, uint32_t initial, uint32_t *custom, unsigned flags)
{
    int refused = du_dialog_begin(u, DU_DLG_COLOR, id, C_("dialog title","Color"), "");
    if (refused < 0) return DU_DIALOG_REFUSED;
    struct du_dialog *d = &u->dialog;
    struct color_state *c = calloc(1, sizeof(*c));
    if (!c) { du_dialog_close(u); return refused ? DU_DIALOG_REFUSED : -ENOMEM; }
    c->custom = custom ? custom : c->own;
    if (!custom) for (int i = 0; i < 16; i++) c->own[i] = 0xffffff;
    c->sel_basic = c->sel_custom = -1; c->expanded = (flags & DU_COLOR_FULL_OPEN) != 0 && !(flags & DU_COLOR_PREVENT_FULL);
    c->prevent_full = (flags & DU_COLOR_PREVENT_FULL) != 0;
    d->state = c; d->free_state = color_free;
    d->buttons = 2; d->cancel = 1; d->focus = CL_BASIC; d->accept = color_accept;
    d->on_event = color_event; d->on_key = color_key; d->on_draw = color_draw;
    du_dialog_item(u, CL_OK, DU_BUTTON, CD_BUTTON, _("OK"));
    du_dialog_item(u, CL_CANCEL, DU_BUTTON, CD_BUTTON - 1, _("Cancel"));
    du_dialog_item(u, CL_DEFINE, DU_BUTTON, CID_DEFINE, C_("dialog:color","&Define Custom Colors >>"));
    du_dialog_item(u, CL_BASIC_L, DU_LABEL, 0, C_("dialog:color","&Basic colors:"));
    du_dialog_item(u, CL_BASIC, DU_CANVAS, CID_BASIC, "");
    du_dialog_item(u, CL_CUSTOM_L, DU_LABEL, 0, C_("dialog:color","&Custom colors:"));
    du_dialog_item(u, CL_CUSTOM, DU_CANVAS, CID_CUSTOM, "");
    du_dialog_item(u, CL_SPECTRUM, DU_CANVAS, CID_SPECTRUM, "");
    du_dialog_item(u, CL_LUM, DU_CANVAS, CID_LUM, "");
    du_dialog_item(u, CL_PREVIEW, DU_CANVAS, CID_PREVIEW, "")->disabled = 1;
    du_dialog_item(u, CL_SOLID_L, DU_LABEL, 0, C_("dialog title","Color"));
    const char *const *names = color_channel_names;
    /* Items between the channels and the Add button are created in index order below. */
    for (int i = 0; i < 6; i++) {
        du_dialog_item(u, (unsigned)CL_CH_L(i), DU_LABEL, 0, C_("dialog:color", names[i]));
        du_dialog_item(u, (unsigned)CL_ED(i), DU_EDIT, CID_ED - i, "0")->anchor = 0;
        struct du_widget *ud = du_dialog_item(u, (unsigned)CL_UD(i), DU_UPDOWN, CID_UD - i, "");
        ud->box = (struct du_rect){0, 0, 16, 22};
        du_updown_set(ud, 0, (int)channel_max[i], 0, 0);
        ud->buddy = CID_ED - i;
    }
    du_dialog_item(u, CL_ADD, DU_BUTTON, CID_ADD, C_("dialog:color","&Add to Custom Colors"));
    color_resize(u);
    color_set_rgb(u, initial, -1);
    damage(u);
    return refused ? DU_DIALOG_REFUSED : 0;
}

/* ======================================================================= */
/* Font                                                                    */
/* ======================================================================= */
enum { FN_OK, FN_CANCEL, FN_FACE_L, FN_FACE, FN_FACES, FN_STYLE_L, FN_STYLE, FN_STYLES, FN_SIZE_L, FN_SIZE, FN_SIZES,
       FN_EFFECTS, FN_STRIKE, FN_UNDER, FN_COLOR_L, FN_COLOR, FN_SAMPLE_G, FN_SAMPLE, FN_SCRIPT_L, FN_SCRIPT, FN_STATUS, FN_ITEMS };
enum { NID_FACE = -10500, NID_FACES, NID_STYLE, NID_STYLES, NID_SIZE, NID_SIZES, NID_STRIKE, NID_UNDER, NID_COLOR, NID_SAMPLE, NID_SCRIPT };
#define FACE_MAX 32
struct font_state {
    struct du_font_choice c;
    unsigned flags, min_points, max_points;
    char faces[FACE_MAX][64]; struct du_item face_rows[FACE_MAX]; unsigned face_count;
    struct du_item script_rows[17];
    uint32_t scripts[FACE_MAX];
    unsigned script_ids[17]; int catalog;
    struct du_item style_rows[4]; struct du_item size_rows[16]; char size_text[16][8]; struct du_item color_rows[16];
    du_sample_fn sample; void *sample_ctx;
    int (*supported)(void *,const char *,unsigned); void *support_ctx;
    unsigned style_ids[4];
};
static const char *const style_names[4] = {N_("Regular"), N_("Italic"), N_("Bold"), N_("Bold Italic")};
static const unsigned style_values[4] = {0, DU_FONT_ITALIC, DU_FONT_BOLD, DU_FONT_BOLD | DU_FONT_ITALIC};
static const unsigned size_values[16] = {8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 26, 28, 36, 48, 72};
static const struct { const char *name; uint32_t rgb; } font_colors[16] = {
    {N_("Black"), 0x000000}, {N_("Maroon"), 0x800000}, {N_("Green"), 0x008000}, {N_("Olive"), 0x808000}, {N_("Navy"), 0x000080}, {N_("Purple"), 0x800080},
    {N_("Teal"), 0x008080}, {N_("Gray"), 0x808080}, {N_("Silver"), 0xc0c0c0}, {N_("Red"), 0xff0000}, {N_("Lime"), 0x00ff00}, {N_("Yellow"), 0xffff00},
    {N_("Blue"), 0x0000ff}, {N_("Fuchsia"), 0xff00ff}, {N_("Aqua"), 0x00ffff}, {N_("White"), 0xffffff}};

void du_font_format(char *out, size_t size, const struct du_font_choice *c)
{
    int n=snprintf(out, size, "%s|%u|%u|%u|%u|%06X", c->family, c->style, c->points, c->underline, c->strikeout, (unsigned)(c->color & 0xffffff));
    if (c->charset && n>=0 && (size_t)n<size) snprintf(out+n,size-(size_t)n,"|%u",c->charset);
}

int du_font_parse(const char *text, struct du_font_choice *out)
{
    if (!text) return -EINVAL;
    const char *bar = strchr(text, '|');
    if (!bar || (size_t)(bar - text) >= sizeof(out->family)) return -EINVAL;
    struct du_font_choice c; memset(&c, 0, sizeof(c));
    memcpy(c.family, text, (size_t)(bar - text));
    unsigned style, points, under, strike, color;
    if (sscanf(bar + 1, "%u|%u|%u|%u|%x", &style, &points, &under, &strike, &color) != 5) return -EINVAL;
    const char *last=strrchr(bar+1,'|');
    unsigned fields=0; for (const char *p=bar+1; *p; p++) if (*p=='|') fields++;
    if (fields==5 && last) { char *end; unsigned long value=strtoul(last+1,&end,10); if (*end || value>255) return -EINVAL; c.charset=(unsigned)value; }
    else if (fields!=4) return -EINVAL;
    c.style = style; c.points = points; c.underline = under; c.strikeout = strike; c.color = color;
    *out = c;
    return 0;
}

static struct font_state *font_of(struct du_ui *u) { return u->dialog.state; }
static int style_index(unsigned style) { return (style & DU_FONT_BOLD) ? ((style & DU_FONT_ITALIC) ? 3 : 2) : ((style & DU_FONT_ITALIC) ? 1 : 0); }

static void font_select_row(struct du_widget *list, unsigned row)
{
    for (unsigned i = 0; i < list->count; i++) ((struct du_item *)list->items)[i].selected = i == row;
    list->active = row; du_list_ensure(list, row);
}

static const struct { const char *name; unsigned charset; } font_scripts[] = {
    {N_("Western"),0},{N_("Central European"),238},{N_("Greek"),161},{N_("Cyrillic"),204},
    {N_("Hebrew"),177},{N_("Arabic"),178},{N_("Turkish"),162},{N_("Baltic"),186},
    {N_("Vietnamese"),163},{N_("Thai"),222},{N_("Japanese"),128},{N_("Korean"),129},{N_("Chinese (Simplified)"),134},{N_("Chinese (Traditional)"),136},
    {N_("Korean (Johab)"),130},{N_("OEM"),255},{N_("Symbol"),2}
};
static void font_script_rows(struct du_ui *u)
{
    struct font_state *f=font_of(u); struct du_widget *w=&u->dialog.items[FN_SCRIPT];
    uint32_t mask=f->catalog ? 0 : 1;
    for (unsigned i=0; i<f->face_count; i++) if (!strcmp(f->faces[i],f->c.family)) mask|=f->scripts[i];
    unsigned count=0,selected=0;
    for (unsigned i=0;i<17;i++) if (mask&(1u<<i)) {
        f->script_rows[count]=(struct du_item){.text={_(font_scripts[i].name)}}; f->script_ids[count]=i;
        if (f->c.charset==font_scripts[i].charset) selected=count;
        count++;
    }
    du_combo_set(w,f->script_rows,count,(int)selected); w->disabled=!count;
    if (count) f->c.charset=font_scripts[f->script_ids[selected]].charset;
}
static void font_support_rows(struct du_ui *u)
{
    struct font_state *f=font_of(u);
    if (!f->supported) return;
    struct du_widget *list=&u->dialog.items[FN_STYLES]; unsigned n=0,selected=0;
    for (unsigned i=0;i<4;i++) if (f->supported(f->support_ctx,f->c.family,style_values[i])) {
        f->style_ids[n]=i; f->style_rows[n]=(struct du_item){.text={_(style_names[i])}};
        if (f->c.style==style_values[i]) selected=n;
        n++;
    }
    list->count=n;
    if (n) {
        f->c.style=style_values[f->style_ids[selected]];
        du_set_text(&u->dialog.items[FN_STYLE],_(style_names[f->style_ids[selected]]));
        font_select_row(list,selected);
    }
}
void du_font_support(struct du_ui *u,int (*supported)(void *,const char *,unsigned),void *ctx)
{
    if (u->dialog.kind!=DU_DLG_FONT) return;
    struct font_state *f=font_of(u); f->supported=supported;f->support_ctx=ctx;
    font_support_rows(u);
}
static void font_sync(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct font_state *f = font_of(u);
    font_support_rows(u); font_script_rows(u);
    du_set_text(&d->items[FN_FACE], f->c.family);
    du_set_text(&d->items[FN_STYLE], _(style_names[style_index(f->c.style)]));
    if (!f->supported) font_select_row(&d->items[FN_STYLES], (f->flags & DU_FONT_FIXED_CELL) ? !!(f->c.style & DU_FONT_BOLD) : (unsigned)style_index(f->c.style));
    char t[12]; snprintf(t, sizeof(t), "%u", f->c.points); du_set_text(&d->items[FN_SIZE], t);
    unsigned srow = 0; int sfound = 0;
    for (unsigned i = 0; i < 16; i++) if (size_values[i] == f->c.points) { srow = i; sfound = 1; }
    if (sfound) font_select_row(&d->items[FN_SIZES], srow);
    unsigned frow = 0; int ffound = 0;
    for (unsigned i = 0; i < f->face_count; i++) if (!strcmp(f->faces[i], f->c.family)) { frow = i; ffound = 1; }
    if (ffound) font_select_row(&d->items[FN_FACES], frow);
    d->items[FN_STRIKE].value = f->c.strikeout != 0; d->items[FN_UNDER].value = f->c.underline != 0;
    unsigned crow = 0; for (unsigned i = 0; i < 16; i++) if (font_colors[i].rgb == (f->c.color & 0xffffff)) crow = i;
    d->items[FN_COLOR].value = (int)crow;
    du_invalidate(u, d->box);
}

static void font_status(struct du_ui *u, const char *text)
{ du_set_text(&u->dialog.items[FN_STATUS], text); du_invalidate(u, u->dialog.items[FN_STATUS].box); }

static int font_accept(struct du_ui *u, int button, void *arg)
{
    (void)arg;
    if (button) return 0;
    struct du_dialog *d = &u->dialog; struct font_state *f = font_of(u);
    struct du_font_choice c = f->c;
    char face[64]; copy_str(face, sizeof(face), d->items[FN_FACE].text); trim(face);
    char *end; unsigned long pts = strtoul(d->items[FN_SIZE].text, &end, 10);
    if (!face[0]) { font_status(u, _("Choose a font name.")); return 1; }
    if (!d->items[FN_SIZE].text[0] || *end || pts < f->min_points || pts > f->max_points) {
        char message[96]; snprintf(message, sizeof(message), _("The font size must be between %u and %u."), f->min_points, f->max_points);
        font_status(u, message); return 1;
    }
    int style = -1;
    for (unsigned i = 0; i < 4; i++) if (!ci_cmp(d->items[FN_STYLE].text, _(style_names[i])) || !ci_cmp(d->items[FN_STYLE].text, style_names[i])) style = (int)i;   /* fx-l10n: shown or English name */
    if (style < 0) { font_status(u, _("Choose a font style.")); return 1; }
    if (!d->items[FN_SCRIPT].count) { font_status(u,_("This font has no character set for the selected device.")); return 1; }
    c.charset=f->c.charset;
    c.style = style_values[style];
    if (f->supported && !f->supported(f->support_ctx,face,c.style)) {
        font_status(u,_("Choose an installed font and style.")); return 1;
    }
    snprintf(c.family, sizeof(c.family), "%s", face); c.points = (unsigned)pts;
    char text[160]; du_font_format(text, sizeof(text), &c);
    du_dialog_finish(u, 0, text);
    return 1;
}

static void font_prefix_select(struct du_ui *u, int list_slot, int edit_slot)
{
    struct du_dialog *d = &u->dialog;
    struct du_widget *list = &d->items[list_slot];
    for (unsigned i = 0; i < list->count; i++)
        if (list->items[i].text[0] && ci_prefix(list->items[i].text[0], d->items[edit_slot].text) && d->items[edit_slot].text[0]) { font_select_row(list, i); return; }
}

static int font_event(struct du_ui *u, const struct du_event *e)
{
    struct du_dialog *d = &u->dialog; struct font_state *f = font_of(u);
    if (e->type == DU_EV_OPEN) { (void)font_accept(u, 0, NULL); return 1; }   /* Enter in a list is the default button */
    if (e->type == DU_EV_SELECT && e->index >= 0) {
        if (e->id == NID_FACES && (unsigned)e->index < f->face_count) { copy_str(f->c.family, sizeof(f->c.family), f->faces[e->index]); du_set_text(&d->items[FN_FACE], f->c.family); font_select_row(&d->items[FN_FACES], (unsigned)e->index); }
        else if (e->id == NID_STYLES && (unsigned)e->index < d->items[FN_STYLES].count) { f->c.style = f->supported ? style_values[f->style_ids[e->index]] : (f->flags & DU_FONT_FIXED_CELL) ? (e->index ? DU_FONT_BOLD : 0) : style_values[e->index]; du_set_text(&d->items[FN_STYLE], _(style_names[style_index(f->c.style)])); font_select_row(&d->items[FN_STYLES], (unsigned)e->index); }
        else if (e->id == NID_SIZES && e->index < 16) { f->c.points = size_values[e->index]; du_set_text(&d->items[FN_SIZE], f->size_text[e->index]); font_select_row(&d->items[FN_SIZES], (unsigned)e->index); }
        else if (e->id == NID_SCRIPT && (unsigned)e->index < d->items[FN_SCRIPT].count) f->c.charset=font_scripts[f->script_ids[e->index]].charset;
        else if (e->id == NID_COLOR && e->index < 16) f->c.color = font_colors[e->index].rgb;
        else return 0;
        font_support_rows(u); font_script_rows(u); font_status(u, ""); du_invalidate(u, d->box); return 1;
    }
    if (e->type == DU_EV_CHANGE) {
        if (e->id == NID_FACE) { copy_str(f->c.family, sizeof(f->c.family), d->items[FN_FACE].text); font_support_rows(u); font_script_rows(u); font_prefix_select(u, FN_FACES, FN_FACE); }
        else if (e->id == NID_STYLE) font_prefix_select(u, FN_STYLES, FN_STYLE);
        else if (e->id == NID_SIZE) {
            char *end; unsigned long v = strtoul(d->items[FN_SIZE].text, &end, 10);
            if (!*end && v >= 1 && v <= 1638) f->c.points = (unsigned)v;
            for (unsigned i = 0; i < 16; i++) if (size_values[i] == f->c.points) font_select_row(&d->items[FN_SIZES], i);
        }
        else if (e->id == NID_STRIKE) f->c.strikeout = e->index != 0;
        else if (e->id == NID_UNDER) f->c.underline = e->index != 0;
        else return 0;
        font_status(u, ""); du_invalidate(u, d->box); return 1;
    }
    return 0;
}

static void font_draw(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct font_state *f = font_of(u); struct du_canvas *cv = &u->canvas;
    struct du_rect r = d->items[FN_SAMPLE].box, keep = cv->clip;
    du_fill(cv, r, DU_WINDOW); du_edge(cv, r, DU_SUNKEN);
    cv->clip = du_intersection(keep, (struct du_rect){r.x + 2, r.y + 2, r.w - 4, r.h - 4});
    if (f->sample) f->sample(cv, r, &f->c, f->sample_ctx);
    else {
        const char *text = "AaBbYyZz";
        int font = (f->c.style & DU_FONT_BOLD) ? desk_theme->font_bold : desk_theme->font_ui;
        int tw = du_text_width_font(font, text), x = r.x + (r.w - tw) / 2, y = r.y + (r.h - DU_GLYPH_H) / 2;
        du_text_font(cv, font, x, y, text, f->c.color | 0);
        if (f->c.underline) du_hline(cv, x, y + DU_GLYPH_H + 2, tw, f->c.color);
        if (f->c.strikeout) du_hline(cv, x, y + DU_GLYPH_H / 2, tw, f->c.color);
    }
    cv->clip = keep;
}

void du_font_size_limits(struct du_ui *u, unsigned min, unsigned max)
{
    if (u->dialog.kind != DU_DLG_FONT || !min || max < min || max > 1638) return;
    struct font_state *f = font_of(u); f->min_points = min; f->max_points = max;
}

int du_font_dialog(struct du_ui *u, int id, const struct du_font_choice *initial,
                   const char *const *families, unsigned family_count, unsigned flags,
                   du_sample_fn sample, void *sample_ctx)
{
    static const char *const defaults[3] = {"Liberation Mono", "Liberation Sans", "Liberation Serif"}; /* l10n-ignore */
    if (!families || !family_count) { families = defaults; family_count = 3; }
    int refused = du_dialog_begin(u, DU_DLG_FONT, id, C_("dialog title","Font"), "");
    if (refused < 0) return DU_DIALOG_REFUSED;
    struct du_dialog *d = &u->dialog;
    struct font_state *f = calloc(1, sizeof(*f));
    if (!f) { du_dialog_close(u); return refused ? DU_DIALOG_REFUSED : -ENOMEM; }
    if (initial) f->c = *initial;
    else { snprintf(f->c.family, sizeof(f->c.family), "%s", families[0]); f->c.points = 10; }
    if (!f->c.points) f->c.points = 10;
    f->flags = flags; f->min_points = 1; f->max_points = 1638;
    f->sample = sample; f->sample_ctx = sample_ctx;
    for (unsigned i = 0; i < family_count && i < FACE_MAX; i++) { snprintf(f->faces[i], sizeof(f->faces[i]), "%s", families[i] ? families[i] : ""); f->face_rows[i].text[0] = f->faces[i]; f->face_count++; }
    for (int i = 0; i < 4; i++) f->style_rows[i].text[0] = _(style_names[i]);
    for (int i = 0; i < 16; i++) { snprintf(f->size_text[i], sizeof(f->size_text[i]), "%u", size_values[i]); f->size_rows[i].text[0] = f->size_text[i]; f->color_rows[i].text[0] = _(font_colors[i].name); }
    d->state = f; d->free_state = free;
    d->buttons = 2; d->cancel = 1; d->focus = FN_FACE; d->accept = font_accept; d->on_event = font_event; d->on_draw = font_draw;
    /* fx-l10nfit: the style column is as wide as its longest name ("Grassetto corsivo"); the
     * dialog widens by the same amount. English ("Bold Italic" in 58 px) keeps 100 and 490. */
    int sx = 0;
    for (int i = 0; i < 4; i++) { int t = du_text_width(f->style_rows[i].text[0]) + 42 - 100; if (t > sx) sx = t; }
    if (sx > 80) sx = 80;
    du_dialog_place(u, 490 + sx, 3 + 24 + 10 + 156 + 84 + 40 + 8 + 20 + 12);
    struct du_rect b = d->box; int y = du_dialog_body_y(d) + 10, x = b.x + 14;
    du_dialog_item(u, FN_OK, DU_BUTTON, CD_BUTTON, _("OK"))->box = (struct du_rect){b.x + b.w - 14 - BTN_W, y + 16, BTN_W, BTN_H};
    du_dialog_item(u, FN_CANCEL, DU_BUTTON, CD_BUTTON - 1, _("Cancel"))->box = (struct du_rect){b.x + b.w - 14 - BTN_W, y + 44, BTN_W, BTN_H};
    du_dialog_item(u, FN_FACE_L, DU_LABEL, 0, C_("dialog:font","&Font:"))->box = (struct du_rect){x, y, 160, 15};
    du_dialog_item(u, FN_FACE, DU_EDIT, NID_FACE, f->c.family)->box = (struct du_rect){x, y + 16, 160, 22};
    struct du_widget *faces = du_dialog_item(u, FN_FACES, DU_TREE, NID_FACES, "");
    faces->box = (struct du_rect){x, y + 40, 160, 110}; faces->items = f->face_rows; faces->count = f->face_count; faces->inactive_selection = 1;
    du_dialog_item(u, FN_STYLE_L, DU_LABEL, 0, C_("dialog:font","Font st&yle:"))->box = (struct du_rect){x + 168, y, 100 + sx, 15};
    du_dialog_item(u, FN_STYLE, DU_EDIT, NID_STYLE, "")->box = (struct du_rect){x + 168, y + 16, 100 + sx, 22};
    struct du_widget *styles = du_dialog_item(u, FN_STYLES, DU_TREE, NID_STYLES, "");
    styles->box = (struct du_rect){x + 168, y + 40, 100 + sx, 110}; styles->items = f->style_rows; styles->count = 4; styles->inactive_selection = 1;
    du_dialog_item(u, FN_SIZE_L, DU_LABEL, 0, C_("dialog:font","&Size:"))->box = (struct du_rect){x + 276 + sx, y, 80, 15};   /* fx-l10n: "Dimensione:" */
    du_dialog_item(u, FN_SIZE, DU_EDIT, NID_SIZE, "")->box = (struct du_rect){x + 276 + sx, y + 16, 80, 22};
    struct du_widget *sizes = du_dialog_item(u, FN_SIZES, DU_TREE, NID_SIZES, "");
    sizes->box = (struct du_rect){x + 276 + sx, y + 40, 80, 110}; sizes->items = f->size_rows; sizes->count = 16; sizes->inactive_selection = 1;
    int ey = y + 160;
    du_dialog_item(u, FN_EFFECTS, DU_GROUP, 0, _("Effects"))->box = (struct du_rect){x, ey, 160, 84};
    du_dialog_item(u, FN_STRIKE, DU_CHECKBOX, NID_STRIKE, C_("dialog:font","Stri&keout"))->box = (struct du_rect){x + 10, ey + 16, 120, 18};
    du_dialog_item(u, FN_UNDER, DU_CHECKBOX, NID_UNDER, C_("dialog:font","&Underline"))->box = (struct du_rect){x + 10, ey + 36, 120, 18};
    du_dialog_item(u, FN_COLOR_L, DU_LABEL, 0, C_("dialog:font","&Color:"))->box = (struct du_rect){x + 10, ey + 58, 42, 20};
    struct du_widget *color = du_dialog_item(u, FN_COLOR, DU_COMBO, NID_COLOR, "");
    color->box = (struct du_rect){x + 54, ey + 56, 96, 22}; du_combo_set(color, f->color_rows, 16, 0);
    du_dialog_item(u, FN_SAMPLE_G, DU_GROUP, 0, _("Sample"))->box = (struct du_rect){x + 168, ey, 188 + sx, 84};
    du_dialog_item(u, FN_SAMPLE, DU_CANVAS, NID_SAMPLE, "")->box = (struct du_rect){x + 178, ey + 18, 168 + sx, 56};
    d->items[FN_SAMPLE].disabled = 1;
    du_dialog_item(u, FN_STATUS, DU_LABEL, 0, "")->box = (struct du_rect){x, b.y + b.h - 3 - 24, b.w - 28, 16};
    if (flags & DU_FONT_NO_EFFECTS) { d->items[FN_EFFECTS].hidden = d->items[FN_STRIKE].hidden = d->items[FN_UNDER].hidden = d->items[FN_COLOR_L].hidden = d->items[FN_COLOR].hidden = 1; }
    if (flags & DU_FONT_FIXED_CELL) {
        d->items[FN_FACE].disabled = d->items[FN_FACES].disabled = 1;
        d->items[FN_SIZE].disabled = d->items[FN_SIZES].disabled = 1;
        d->items[FN_STYLE].disabled = 1;
        f->style_rows[1].text[0] = _("Bold"); d->items[FN_STYLES].count = 2;
        d->focus = FN_STYLES;
    }
    f->script_rows[0].text[0] = _("Western");
    du_dialog_item(u, FN_SCRIPT_L, DU_LABEL, 0, C_("dialog:font","Sc&ript:"))->box = (struct du_rect){x, ey + 94, 60, 22};
    struct du_widget *script = du_dialog_item(u, FN_SCRIPT, DU_COMBO, NID_SCRIPT, "");
    script->box = (struct du_rect){x + 64, ey + 92, 160, 22};
    du_combo_set(script, f->script_rows, 1, 0);
    du_set_tip(script, _("Character sets supported by this font"));
    font_sync(u);
    return refused ? DU_DIALOG_REFUSED : 0;
}

int du_font_dialog_catalog(struct du_ui *u,int id,const struct du_font_choice *initial,
    const struct du_font_face *faces,unsigned count,unsigned source,unsigned flags,du_sample_fn sample,void *ctx)
{
    const char *names[FACE_MAX]; unsigned map[FACE_MAX],n=0;
    if (!faces || !source || (source&~(DU_FONT_SCREEN|DU_FONT_PRINTER))) return -EINVAL;
    for (unsigned i=0;i<count && n<FACE_MAX;i++) if (faces[i].family && (faces[i].sources&source) && faces[i].scripts) {
        names[n]=faces[i].family; map[n++]=i;
    }
    if (!n) return -ENOENT;
    int e=du_font_dialog(u,id,initial,names,n,flags,sample,ctx); if (e) return e;
    struct font_state *f=font_of(u); f->catalog=1;
    for (unsigned i=0;i<n;i++) f->scripts[i]=faces[map[i]].scripts;
    font_script_rows(u); damage(u); return 0;
}

/* ======================================================================= */
/* Browse for Folder                                                       */
/* ======================================================================= */
/* fx-bigfolders: the tree's nodes grow with the folders read (any number of subfolders); a node keeps pointers into the
 * dialog's name pool, not two inline paths (1.8 KB a node, 384 nodes at most before). NODE_MAX only bounds the counts. */
#define NODE_MAX DU_FILE_LIST_MAX
enum { BF_OK, BF_CANCEL, BF_TREE, BF_NEW, BF_STATUS, BF_RENAME, BF_PATH, BF_PATH_LABEL, BF_ITEMS };
enum { BID_TREE = -10600, BID_NEW = -10601, BID_RENAME = -10602, BID_PATH = -10603 };
struct node {
    int parent;
    uint8_t depth, expanded, loaded, has_children, special, virtual_node;
    uint32_t attributes;
    const char *name, *base;                 /* in folder_state.pool; base: a special root's path, else "" */
};
/* fx-bigfolders round 2: a folder's subfolders are read progressively, as the file dialog's entries (dialog.c struct
 * file_fill): expanding a folder reads FOLDER_FIRST entries and shows the subfolders among them at once; each tick of
 * the toolkit then reads FOLDER_STEP more, the tree is shown again at FOLDER_GROWTH times the subfolders and at the
 * end, and "Loading..." stands in the status line meanwhile. Only one folder is read at a time: whatever needs another
 * folder's children, or all of this one's (the initial path, New Folder, a rename), completes the read first. The
 * default lister's directory is read a batch at a time; a custom lister is one call, taken at once and shown in
 * batches.
 * Round 4 (no turn over the whole folder, as dialog.c struct rows_job): while a folder is read its children are the
 * last nodes; [first, first + shown_children) are shown and in name order, the later ones stay where they were read
 * (no node moves, so the rows shown keep their nodes) and are ordered by an index list (ord) kept as sorted runs,
 * merged FOLDER_MERGE_UNITS comparisons per turn. To show them, struct tree_job builds new node, row and visible
 * arrays (the shown children and the new ones merged in name order, equal names in listing order) FOLDER_JOB_STEP
 * nodes per turn and swaps them in the next turn. */
#define FOLDER_FIRST 2048u
#define FOLDER_STEP 512u
#define FOLDER_GROWTH 8u
#define FOLDER_RUNS 32u
#define FOLDER_MERGE_UNITS 4096u
#define FOLDER_JOB_STEP 3072u
struct folder_fill {
    int active, node, staged;
    void *dir; char *path; struct du_file_entry *entry; char *full;   /* the default lister's directory */
    struct du_file_list list; unsigned next;                          /* a custom lister's entries */
    unsigned first, show_at;                 /* the node's first child; children at the next list */
    unsigned shown_children;                 /* round 4: [first, first + shown_children) shown, in name order */
    unsigned *ord, ord_count, ord_cap;       /* the later children, as offsets from first + shown_children */
    unsigned runs[FOLDER_RUNS], run_count;
    struct { int active; unsigned run, start, i, j; unsigned *aside; } merge;
    int ended, publish, late;                /* publish: 1 to show what was read, 2 at the end */
};
struct tree_job {
    int active, final, phase;                /* phase 0: nodes; 1: rows; 2: swap */
    unsigned cap, count, at, pa, pb, shown;
    struct node *nodes; unsigned *visible, *newpos; struct du_item *rows;
    struct { int node; unsigned cursor; } walk[64]; int depth;
};
struct folder_state {
    struct node *nodes; unsigned count, capacity;
    unsigned *visible, shown, row_capacity;  /* row -> node; round 4: rows have a capacity of their own */
    struct du_item *rows;
    uint8_t *tints; int plain_ntfs;
    struct du_name_chunk *pool;
    du_lister_each list_each;
    char root[DU_TEXT_MAX];
    du_lister lister; void *lister_ctx; du_mkdir_fn make_dir; void *make_dir_ctx;
    du_rename_fn rename_dir; void *rename_dir_ctx;
    int renaming, namespace_root, restricted, editbox, path_edited;
    int selected;                            /* node index */
    struct du_folder_view view;              /* fx-sshchk round 4: the user's Folder Options at the dialog's start */
    struct folder_fill fill;
    struct tree_job job;
};

static void folder_row_shown(struct du_widget *w,unsigned i,void *ctx)
{
    struct folder_state *s=ctx;
    if (!w->tints || i>=s->shown) return;
    uint32_t attrs=s->nodes[s->visible[i]].attributes;
    s->tints[i]=s->plain_ntfs ? DU_TINT_NONE : attrs & CIUKI_ATTR_ENCRYPTED ? DU_TINT_ENCRYPTED :
        attrs & CIUKI_ATTR_COMPRESSED ? DU_TINT_COMPRESSED : DU_TINT_NONE;
}
static void folder_tints(struct folder_state *s,struct du_widget *tree)
{
    uint8_t *p=realloc(s->tints,s->shown ? s->shown : 1);
    if (p) s->tints=p;
    tree->tints=p; tree->item_shown=folder_row_shown; tree->item_ctx=s;
}

static struct folder_state *folder_of(struct du_ui *u) { return u->dialog.state; }
static void folder_fill_close(struct folder_fill *x)
{
    du_dir_close(x->dir); du_file_list_free(&x->list);
    free(x->path); free(x->entry); free(x->full); free(x->ord); free(x->merge.aside);
    memset(x, 0, sizeof(*x));
}
static void tree_job_cancel(struct tree_job *j)
{
    free(j->nodes); free(j->visible); free(j->newpos); free(j->rows);
    memset(j, 0, sizeof(*j));
}
static void folder_free(void *state)
{
    struct folder_state *s = state; if (!s) return;
    folder_fill_close(&s->fill); tree_job_cancel(&s->job);
    free(s->nodes); free(s->visible); free(s->rows); free(s->tints); du_names_free(&s->pool); free(s);
}
/* Room for one more node; 0 when there is none. Round 4: the visible and row arrays grow when the tree is shown
 * (rows_reserve, a tree job), not with every folder read (three arrays copied at each doubling while reading). */
static int node_reserve(struct folder_state *s)
{
    if (s->count < s->capacity) return 1;
    if (s->count >= NODE_MAX) return 0;
    unsigned cap = s->capacity ? s->capacity * 2 : 64;
    struct node *n = realloc(s->nodes, (size_t)cap * sizeof(*n)); if (!n) return 0; s->nodes = n;
    s->capacity = cap; return 1;
}
/* Room for rows of n nodes (the rows that fit when memory is short). */
static void rows_reserve(struct folder_state *s, unsigned n)
{
    if (n <= s->row_capacity) return;
    unsigned want = 64; while (want < n && want < NODE_MAX) want *= 2;
    n = want;
    unsigned *v = realloc(s->visible, (size_t)n * sizeof(*v)); if (!v) return; s->visible = v;
    struct du_item *r = realloc(s->rows, (size_t)n * sizeof(*r)); if (!r) return; s->rows = r;
    s->row_capacity = n;
}
static const char *node_text(struct folder_state *s, const char *text) { const char *t = du_names_put(&s->pool, text); return t ? t : ""; }

static int node_path(const struct folder_state *s, int n, char *out, size_t size)
{
    int chain[64], depth = 0, at = n;
    out[0] = 0;
    while (at > 0 && !s->nodes[at].special) {
        if (depth == 64) return -ENAMETOOLONG;
        chain[depth++] = at; at = s->nodes[at].parent;
    }
    if (s->nodes[at].virtual_node) return -EINVAL;
    const char *base = s->nodes[at].special ? s->nodes[at].base : s->root;
    if (strlen(base) >= size) return -ENAMETOOLONG;
    strcpy(out, base);
    for (int k = depth - 1; k >= 0; k--) {
        size_t len = strlen(out), name = strlen(s->nodes[chain[k]].name);
        int slash = len && out[len - 1] != '/';
        if (len + slash + name >= size) { out[0] = 0; return -ENAMETOOLONG; }
        if (slash) out[len++] = '/';
        memcpy(out + len, s->nodes[chain[k]].name, name + 1);
    }
    return 0;
}
static int folder_add_root(struct folder_state *s, int parent, const char *name, const char *path)
{
    if (strlen(name) >= DU_FILE_NAME || (path && strlen(path) >= DU_TEXT_MAX) || !node_reserve(s)) return -1;
    int i = (int)s->count++;
    struct node *n = &s->nodes[i]; memset(n, 0, sizeof(*n));
    n->parent = parent; n->depth = i ? s->nodes[parent].depth + 1 : 0;
    n->special = 1; n->virtual_node = path == NULL; n->has_children = 1;
    n->name = node_text(s, name); n->base = node_text(s, path ? path : "");
    return i;
}
static void folder_rebuild(struct du_ui *u);
/* The order of two later children (offsets a, b from first + shown_children): the name (case-insensitive), then the
 * listing order. */
static int ord_cmp(const struct node *tail, unsigned a, unsigned b)
{
    int c = ci_cmp(tail[a].name, tail[b].name);
    return c ? c : a < b ? -1 : a > b;
}
/* v[0, n) by ord_cmp: a bottom-up merge sort (an insertion sort without memory). */
static void ord_sort(const struct node *tail, unsigned *v, unsigned n)
{
    unsigned *temp = n > 1 ? malloc((size_t)n * sizeof(*temp)) : NULL;
    if (!temp) {
        for (unsigned i = 1; i < n; i++) { unsigned key = v[i], j = i; while (j > 0 && ord_cmp(tail, v[j - 1], key) > 0) { v[j] = v[j - 1]; j--; } v[j] = key; }
        return;
    }
    for (unsigned span = 1; span < n; span *= 2) {
        for (unsigned start = 0; start < n; start += 2 * span) {
            unsigned mid = start + span < n ? start + span : n, end = start + 2 * span < n ? start + 2 * span : n, l = start, r = mid;
            for (unsigned k = start; k < end; k++) temp[k] = l < mid && (r == end || ord_cmp(tail, v[l], v[r]) <= 0) ? v[l++] : v[r++];
        }
        memcpy(v, temp, (size_t)n * sizeof(*v));
        if (span > n / 2) break;
    }
    free(temp);
}
/* Read up to budget entries of the folder being read; its subfolders become nodes after the others and one more
 * sorted run of ord (the caller leaves room in runs). 1 at the end. */
static int folder_fill_step(struct folder_state *s, unsigned budget)
{
    struct folder_fill *x = &s->fill;
    unsigned from = s->count; int end = 0;
    while (budget--) {
        struct du_file_item item;
        if (x->staged) {
            if (x->next >= x->list.count) { end = 1; break; }
            item = x->list.v[x->next++];
        } else {
            if (!du_dir_next(x->dir, x->path, x->entry, x->full)) { end = 1; break; }
            item = (struct du_file_item){x->entry->name, x->entry->directory, x->entry->size, x->entry->attributes};
        }
        /* Folders only; fx-sshchk round 4: Folder Options, as SHBrowseForFolder */
        if (!item.directory || du_folder_view_hides(&s->view, 0, x->path, item.name, &item.attributes)) continue;
        if (!node_reserve(s)) { end = 1; break; }
        struct node *c = &s->nodes[s->count++];
        memset(c, 0, sizeof(*c));
        c->parent = x->node; c->depth = (uint8_t)(s->nodes[x->node].depth + 1); c->has_children = 1;
        c->name = node_text(s, item.name); c->base = ""; c->attributes=item.attributes;
    }
    if (x->staged && x->next >= x->list.count) end = 1;
    unsigned added = s->count - from;
    if (added) {
        if (x->ord_count + added > x->ord_cap) {
            unsigned cap = x->ord_cap ? x->ord_cap : 1024;
            while (cap < x->ord_count + added) cap *= 2;
            unsigned *v = realloc(x->ord, (size_t)cap * sizeof(*v));
            if (!v) { s->count = from; return 1; }   /* no memory: the folder ends with what was read */
            x->ord = v; x->ord_cap = cap;
        }
        unsigned *run = x->ord + x->ord_count;
        for (unsigned k = 0; k < added; k++) run[k] = x->ord_count + k;
        ord_sort(s->nodes + x->first + x->shown_children, run, added);
        x->ord_count += added; x->runs[x->run_count++] = added;
    }
    return end;
}
/* The resumable merge of runs[r] and runs[r + 1] (dialog.c merge_begin): the later run is copied aside and the two
 * are merged from their ends, one comparison and move per unit. */
static void ord_merge_begin(struct folder_state *s, unsigned r)
{
    struct folder_fill *x = &s->fill;
    unsigned start = 0;
    for (unsigned k = 0; k < r; k++) start += x->runs[k];
    unsigned a = x->runs[r], b = x->runs[r + 1], *base = x->ord + start;
    const struct node *tail = s->nodes + x->first + x->shown_children;
    x->merge.active = 1; x->merge.run = r; x->merge.start = start; x->merge.i = a; x->merge.j = b;
    if (ord_cmp(tail, base[a - 1], base[a]) < 0) { x->merge.j = 0; return; }   /* already in order */
    if (!(x->merge.aside = malloc((size_t)b * sizeof(*x->merge.aside)))) { ord_sort(tail, base, a + b); x->merge.j = 0; return; }
    memcpy(x->merge.aside, base + a, (size_t)b * sizeof(*base));
}
static void ord_merge_service(struct folder_state *s, unsigned *units, int single)
{
    struct folder_fill *x = &s->fill;
    while (*units) {
        if (!x->merge.active) {
            unsigned r = x->run_count;
            if (single && x->run_count > 1) r = x->run_count - 2;
            else for (unsigned k = x->run_count; k-- > 1;) if (x->runs[k - 1] < 2 * x->runs[k]) { r = k - 1; break; }
            if (r >= x->run_count) return;
            ord_merge_begin(s, r);
        }
        const struct node *tail = s->nodes + x->first + x->shown_children;
        unsigned *base = x->ord + x->merge.start, *aside = x->merge.aside;
        unsigned i = x->merge.i, j = x->merge.j, n = *units;
        while (j && n) {
            n--;
            if (i && ord_cmp(tail, base[i - 1], aside[j - 1]) > 0) { base[i + j - 1] = base[i - 1]; i--; }
            else { base[i + j - 1] = aside[j - 1]; j--; }
        }
        *units = n; x->merge.i = i; x->merge.j = j;
        if (!j) {
            unsigned r = x->merge.run;
            free(x->merge.aside); x->merge.aside = NULL; x->merge.active = 0;
            x->runs[r] += x->runs[r + 1];
            memmove(&x->runs[r + 1], &x->runs[r + 2], (size_t)(x->run_count - r - 2) * sizeof(x->runs[0]));
            x->run_count--;
        }
    }
}
/* The folder is complete: it has children or it is a leaf. late: it was shown open while it was read (the dialog's
 * root stays open in any case, as before). */
static void folder_fill_end(struct du_ui *u, int late)
{
    struct folder_state *s = folder_of(u); struct folder_fill *x = &s->fill;
    int n = x->node;
    s->nodes[n].has_children = s->count > x->first;
    if (!s->nodes[n].has_children) for (unsigned i = 1; i < s->count; i++) if (s->nodes[i].parent == n) { s->nodes[n].has_children = 1; break; }
    if (late && n && !s->nodes[n].has_children) s->nodes[n].expanded = 0;
    folder_fill_close(x);
    struct du_widget *status = &u->dialog.items[BF_STATUS];
    if (u->dialog.count > BF_STATUS && !strcmp(status->text, _("Loading..."))) { du_set_text(status, ""); du_invalidate(u, status->box); }
}
/* ---- the tree shown again in turns (struct tree_job) ---- */
static void tree_job_start(struct folder_state *s, int final)
{
    struct folder_fill *x = &s->fill; struct tree_job *j = &s->job;
    tree_job_cancel(j);
    j->active = 1; j->final = final; j->cap = s->capacity; j->count = s->count;   /* cap: of the nodes; rows: count */
    j->nodes = malloc((size_t)j->cap * sizeof(*j->nodes)); j->visible = malloc((size_t)j->count * sizeof(*j->visible));
    j->rows = malloc((size_t)j->count * sizeof(*j->rows));
    j->newpos = malloc((size_t)(s->count - x->first + 1) * sizeof(*j->newpos));
    if (j->nodes && j->visible && j->rows && j->newpos) return;
    tree_job_cancel(j);   /* no memory: shown again at the next growth or at the end */
    if (!final) while (x->show_at <= s->count - x->first && x->show_at < NODE_MAX) x->show_at *= FOLDER_GROWTH;
}
/* Up to budget nodes: the nodes before the folder's children copied, then its shown children and the new ones merged;
 * then the depth-first walk of the new nodes into rows (folder_rebuild's, resumable). */
static void tree_job_step(struct folder_state *s, unsigned budget)
{
    struct folder_fill *x = &s->fill; struct tree_job *j = &s->job;
    if (j->phase == 0) {
        const struct node *shown = s->nodes + x->first, *tail = shown + x->shown_children;
        while (budget && j->at < j->count) {
            if (j->at < x->first) {
                unsigned n = x->first - j->at < budget ? x->first - j->at : budget;
                memcpy(j->nodes + j->at, s->nodes + j->at, (size_t)n * sizeof(*j->nodes));
                j->at += n; budget -= n; continue;
            }
            budget--;
            unsigned from;
            if (j->pb >= x->ord_count || (j->pa < x->shown_children && ci_cmp(shown[j->pa].name, tail[x->ord[j->pb]].name) <= 0))
                from = j->pa++;
            else from = x->shown_children + x->ord[j->pb++];
            j->nodes[j->at] = s->nodes[x->first + from]; j->newpos[from] = j->at - x->first; j->at++;
        }
        if (j->at < j->count) return;
        j->phase = 1; j->depth = 0; j->walk[0].node = 0; j->walk[0].cursor = 1; j->shown = 0;
        j->visible[j->shown++] = 0;
    }
    if (j->phase == 1) {
        const uint32_t *open_icon = du_icon_argb(du_icon_name("folder-open"), 16), *closed_icon = du_icon_argb(du_icon_name("type:folder"), 16);
        while (j->depth >= 0 && budget) {
            int n = j->walk[j->depth].node;
            if (!j->nodes[n].expanded) { j->depth--; continue; }
            unsigned i = j->walk[j->depth].cursor;
            while (i < j->count && j->nodes[i].parent != n && budget) { i++; budget--; }
            if (i < j->count && j->nodes[i].parent != n) { j->walk[j->depth].cursor = i; break; }   /* the scan goes on next turn */
            if (i >= j->count) { j->depth--; continue; }
            if (budget) budget--;
            j->walk[j->depth].cursor = i + 1;
            if (j->shown < j->count) j->visible[j->shown++] = i;
            if (j->depth + 1 < 64) { j->depth++; j->walk[j->depth].node = (int)i; j->walk[j->depth].cursor = 1; }
        }
        for (unsigned k = j->at - j->count; k < j->shown; k++) {   /* rows for the nodes the walk reached */
            const struct node *n = &j->nodes[j->visible[k]];
            struct du_item *row = &j->rows[k]; memset(row, 0, sizeof(*row));
            row->text[0] = n->name; row->depth = n->depth; row->expanded = n->expanded; row->children = n->has_children;
            row->icon16 = n->expanded ? open_icon : closed_icon;
        }
        j->at = j->count + j->shown;   /* rows made: at - count */
        if (j->depth < 0) j->phase = 2;
    }
}
/* The new arrays replace the shown ones: the selected node by its new place (and its row by a scan of the visible
 * nodes), the later children become shown ones. */
static void tree_job_swap(struct du_ui *u)
{
    struct folder_state *s = folder_of(u); struct folder_fill *x = &s->fill; struct tree_job *j = &s->job;
    int selected = s->selected;
    if (selected >= (int)x->first && (unsigned)selected < j->count) selected = (int)(x->first + j->newpos[selected - (int)x->first]);
    free(s->nodes); free(s->visible); free(s->rows);
    s->nodes = j->nodes; s->visible = j->visible; s->rows = j->rows; s->capacity = j->cap; s->row_capacity = j->count; s->shown = j->shown;
    j->nodes = NULL; j->visible = NULL; j->rows = NULL;
    s->selected = selected;
    x->shown_children = j->count - x->first; x->ord_count = 0; x->run_count = 0;
    int final = j->final, active = 0;
    tree_job_cancel(j);
    for (unsigned k = 0; k < s->shown; k++) if ((int)s->visible[k] == selected) { s->rows[k].selected = 1; active = (int)k; break; }
    struct du_widget *tree = &u->dialog.items[BF_TREE];
    folder_tints(s,tree);
    tree->items = s->rows; tree->count = s->shown; tree->active = (unsigned)active;
    du_list_ensure(tree, (unsigned)active);
    du_invalidate(u, tree->box);
    if (final) folder_fill_end(u, x->late);
}
/* Show the children read so far (they are one sorted run): by a tree job in turns, or now (all). final: the folder
 * is complete. Without memory for new arrays a partial list is skipped and the complete one ordered in place. */
static void folder_publish(struct du_ui *u, int final, int all)
{
    struct folder_state *s = folder_of(u); struct folder_fill *x = &s->fill; struct tree_job *j = &s->job;
    if (!x->ord_count) {   /* nothing new to show */
        if (!final) return;
        int had = s->count > x->first;
        folder_fill_end(u, x->late);
        if (!had) folder_rebuild(u);   /* a leaf: its expander goes */
        return;
    }
    tree_job_start(s, final);
    if (j->active) { if (all) { tree_job_step(s, ~0u); tree_job_swap(u); } return; }
    if (!final) return;
    unsigned n = s->count - x->first;
    struct node *v = malloc((size_t)n * sizeof(*v));
    if (v) {
        unsigned pa = 0, pb = 0; const struct node *shown = s->nodes + x->first, *tail = shown + x->shown_children;
        int selected = s->selected - (int)x->first;
        for (unsigned k = 0; k < n; k++) {
            unsigned from = pb >= x->ord_count || (pa < x->shown_children && ci_cmp(shown[pa].name, tail[x->ord[pb]].name) <= 0) ? pa++ : x->shown_children + x->ord[pb++];
            v[k] = s->nodes[x->first + from];
            if ((int)from == selected) s->selected = (int)(x->first + k);
        }
        memcpy(s->nodes + x->first, v, (size_t)n * sizeof(*v)); free(v);
    }
    x->ord_count = 0; x->run_count = 0; x->shown_children = n;
    folder_fill_end(u, x->late); folder_rebuild(u);
}
/* One turn of the fill (all: to its end, no budget): the tree job; else the next batch read and merge work, and a
 * list started once the later children are one run. */
static void folder_fill_turn(struct du_ui *u, int all)
{
    struct folder_state *s = folder_of(u); struct folder_fill *x = &s->fill; struct tree_job *j = &s->job;
    if (j->active) {
        if (j->phase == 2 && !all) { tree_job_swap(u); return; }
        tree_job_step(s, all ? ~0u : FOLDER_JOB_STEP);
        if (all && j->phase == 2) tree_job_swap(u);
        return;
    }
    if (!x->active) return;
    if (all && x->publish == 1) x->publish = 0;
    if (!x->publish) {
        if (!x->ended && x->run_count < FOLDER_RUNS) x->ended = folder_fill_step(s, all ? FOLDER_STEP * 16 : FOLDER_STEP);
        if (x->ended) x->publish = 2;
        else if (!all && (s->count - x->first >= x->show_at || (!x->shown_children && x->ord_count))) {
            x->publish = 1;   /* at FOLDER_GROWTH times the children, and the first subfolders of a folder showing none */
            while (x->show_at <= s->count - x->first && x->show_at < NODE_MAX) x->show_at *= FOLDER_GROWTH;
        }
    }
    unsigned units = all ? ~0u : FOLDER_MERGE_UNITS;
    ord_merge_service(s, &units, x->publish != 0);
    if (x->publish && x->run_count <= 1 && !x->merge.active) { int final = x->publish == 2; x->publish = 0; folder_publish(u, final, all); }
}
/* Start reading node n's folder: the subfolders among its first entries, shown at once. 0 or -errno (nothing
 * changed). */
static int folder_fill_begin(struct du_ui *u, int n)
{
    struct folder_state *s = folder_of(u); struct folder_fill *x = &s->fill;
    char path[DU_TEXT_MAX];
    int error = node_path(s, n, path, sizeof(path));
    if (error) return error;
    memset(x, 0, sizeof(*x));
    size_t bytes = strlen(path) + 1;
    if (!(x->path = malloc(bytes))) return -ENOMEM;
    memcpy(x->path, path, bytes);
    if (s->list_each ? s->list_each == du_posix_list_each : (!s->lister || s->lister == du_posix_lister)) {
        x->entry = malloc(sizeof(*x->entry)); x->full = malloc(DU_TEXT_MAX);
        if (!x->entry || !x->full) error = -ENOMEM;
        else if (!(x->dir = du_dir_open(path, &error)) && !error) error = -ENOENT;
    } else {
        x->staged = 1;
        error = du_file_list_read(s->lister, s->list_each, s->lister_ctx, path, &x->list);
    }
    if (error) { folder_fill_close(x); return error; }
    x->active = 1; x->node = n; x->first = s->count; x->show_at = FOLDER_FIRST * FOLDER_GROWTH;
    s->nodes[n].loaded = 1;
    x->ended = folder_fill_step(s, FOLDER_FIRST);
    folder_publish(u, x->ended, 1);   /* the first subfolders now, in order (a small folder: all of it, complete) */
    if (x->active) { x->late = 1; s->nodes[n].has_children = 1; }   /* not known yet: the node stays open while it is read */
    return 0;
}
static void folder_fill_drain(struct du_ui *u)
{
    struct folder_state *s = folder_of(u);
    while (s->fill.active || s->job.active) folder_fill_turn(u, 1);
}
static int folder_dialog_filling(const struct du_dialog *d)
{
    if (d->kind != DU_DLG_FOLDER || !d->state || d->free_state != folder_free) return 0;
    const struct folder_state *s = d->state;
    return s->fill.active || s->job.active;
}
static void folder_dialog_fill_tick(struct du_ui *u)
{
    struct folder_state *s = folder_of(u);
    if (!s->fill.active && !s->job.active) return;
    struct du_widget *status = &u->dialog.items[BF_STATUS];
    if (s->fill.active && !status->text[0]) { du_set_text(status, _("Loading...")); du_invalidate(u, status->box); }   /* an error text stays */
    folder_fill_turn(u, 0);
    /* node_reserve may have moved the rows the tree shows (realloc keeps their contents): the tree follows them
     * before the next frame draws it. */
    struct du_widget *tree = &u->dialog.items[BF_TREE];
    if (tree->items != s->rows) tree->items = s->rows;
}
/* All of node n's subfolders, now (the initial path, New Folder). */
static int folder_load(struct du_ui *u, int n)
{
    struct folder_state *s = folder_of(u);
    folder_fill_drain(u);
    if (s->nodes[n].loaded) return 0;
    int error = folder_fill_begin(u, n);
    if (!error) folder_fill_drain(u);
    return error;
}
/* Node n's subfolders, progressively (the user opens a folder; the dialog's root). */
static int folder_load_start(struct du_ui *u, int n)
{
    struct folder_state *s = folder_of(u);
    folder_fill_drain(u);
    return s->nodes[n].loaded ? 0 : folder_fill_begin(u, n);
}

/* Depth-first rebuild of the visible rows. */
static void folder_rebuild(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct folder_state *s = folder_of(u);
    rows_reserve(s, s->count);
    s->shown = 0;
    if (!s->row_capacity) { d->items[BF_TREE].count = 0; return; }   /* no memory */
    /* The children of a node are the nodes whose parent it is, in index order. */
    struct { int node; unsigned cursor; } walk[64]; int depth = 0;
    walk[0].node = 0; walk[0].cursor = 1;
    s->visible[s->shown++] = 0;
    /* round 4: a folder being read shows the children already in order, not the later ones (the last nodes) */
    unsigned limit = s->fill.active ? s->fill.first + s->fill.shown_children : s->count;
    while (depth >= 0) {
        int n = walk[depth].node;
        if (!s->nodes[n].expanded) { depth--; continue; }
        unsigned i = walk[depth].cursor;
        while (i < limit && s->nodes[i].parent != n) i++;
        if (i >= limit) { depth--; continue; }
        walk[depth].cursor = i + 1;
        if (s->shown < s->row_capacity) s->visible[s->shown++] = i;
        if (depth + 1 < 64) { depth++; walk[depth].node = (int)i; walk[depth].cursor = 1; }
    }
    int active = 0;
    /* fx-bigfolders round 4: the two folder icons are looked up once, not per row (10,000 subfolders: 10,000 lookups) */
    const uint32_t *open_icon = du_icon_argb(du_icon_name("folder-open"), 16), *closed_icon = du_icon_argb(du_icon_name("type:folder"), 16);
    for (unsigned k = 0; k < s->shown; k++) {
        struct node *n = &s->nodes[s->visible[k]];
        struct du_item *row = &s->rows[k]; memset(row, 0, sizeof(*row));
        row->text[0] = n->name; row->depth = n->depth; row->expanded = n->expanded; row->children = n->has_children;
        row->icon16 = n->expanded ? open_icon : closed_icon;
        row->selected = (int)s->visible[k] == s->selected;
        if (row->selected) active = (int)k;
    }
    struct du_widget *tree = &d->items[BF_TREE];
    folder_tints(s,tree);
    tree->items = s->rows; tree->count = s->shown; tree->active = (unsigned)active;
    du_list_ensure(tree, (unsigned)active);
    du_invalidate(u, tree->box);
}

static void folder_select(struct du_ui *u, int node)
{
    struct folder_state *s = folder_of(u);
    s->selected = node;
    char path[DU_TEXT_MAX]; int error = node_path(s, node, path, sizeof(path));
    u->dialog.items[BF_OK].disabled = error != 0;
    u->dialog.items[BF_NEW].disabled = error != 0;
    if (s->editbox) { du_set_text(&u->dialog.items[BF_PATH], error ? "" : path); s->path_edited = 0; }
    du_set_text(&u->dialog.items[BF_STATUS], "");
    folder_rebuild(u);
}

static void folder_toggle(struct du_ui *u, int node)
{
    struct folder_state *s = folder_of(u);
    if (!s->nodes[node].expanded) folder_load_start(u, node);
    else folder_fill_drain(u);   /* closing a folder (or its ancestor) while it is read: its children first */
    if (!s->nodes[node].has_children) return;
    s->nodes[node].expanded = !s->nodes[node].expanded;
    folder_rebuild(u);
}

static void folder_rename_begin(struct du_ui *u)
{
    folder_fill_drain(u);   /* the node keeps its place while its name is edited */
    struct folder_state *s = folder_of(u); struct du_dialog *d = &u->dialog;
    if (!s->selected || s->nodes[s->selected].special) return; /* the caller's root cannot be renamed */
    struct du_widget *tree = &d->items[BF_TREE], *edit = &d->items[BF_RENAME];
    /* fx-renameedit: the toolkit's label editor over the tree item (the label hidden under it), sized to the
     * name and growing while typing; a folder name is selected whole. */
    du_set_text(edit, s->nodes[s->selected].name); edit->anchor = 0; edit->cursor = strlen(edit->text); edit->offset = 0;
    edit->box = (struct du_rect){0, 0, 0, 0};
    du_list_label_edit(tree, (int)tree->active, edit);
    if (edit->box.w < 16) { du_list_label_edit(tree, -1, NULL); return; }
    edit->hidden = 0; s->renaming = 1; d->focus = BF_RENAME;
    du_invalidate(u, tree->box);
}

static int folder_rename_end(struct du_ui *u, int commit)
{
    struct folder_state *s = folder_of(u); struct du_dialog *d = &u->dialog;
    struct du_widget *edit = &d->items[BF_RENAME];
    if (!s->renaming) return 0;
    if (commit) {
        char name[DU_FILE_NAME]; copy_str(name, sizeof(name), edit->text); trim(name);
        const char *error = NULL;
        if (!name[0] || strlen(edit->text) >= sizeof(name) || !strcmp(name, ".") || !strcmp(name, "..") || strpbrk(name, "/\\:*?\"<>|")) error = _("The folder name is not valid.");
        if (!error) for (const unsigned char *c = (const unsigned char *)name; *c; c++)
            if (*c < 32 || *c == 127) { error = _("The folder name is not valid."); break; }
        int parent = s->nodes[s->selected].parent;
        for (unsigned i = 1; !error && i < s->count; i++)
            if ((int)i != s->selected && s->nodes[i].parent == parent && !ci_cmp(s->nodes[i].name, name)) error = _("A folder with that name already exists.");
        if (!error && strcmp(name, s->nodes[s->selected].name)) {
            char old[DU_TEXT_MAX], path[DU_TEXT_MAX];
            node_path(s, s->selected, old, sizeof(old)); node_path(s, parent, path, sizeof(path));
            size_t at = strlen(path);
            if (at + strlen(name) + 2 > sizeof(path)) error = _("The folder name is too long.");
            else {
                if (at && path[at - 1] != '/') path[at++] = '/';
                strcpy(path + at, name);
                int r = s->rename_dir(s->rename_dir_ctx, old, path);
                if (r) error = _("The folder could not be renamed.");
                else s->nodes[s->selected].name = node_text(s, name);
            }
        }
        if (error) { d->focus = BF_RENAME; folder_rebuild(u); du_set_text(&d->items[BF_STATUS], error); du_invalidate(u, d->box); return 1; }
    }
    s->renaming = 0; edit->hidden = 1; d->focus = BF_TREE;
    du_list_label_edit(&d->items[BF_TREE], -1, NULL);
    du_invalidate(u, d->items[BF_TREE].box);
    du_set_text(&d->items[BF_STATUS], ""); folder_rebuild(u);
    return 0;
}

static int folder_accept(struct du_ui *, int, void *);
static int folder_key(struct du_ui *u, unsigned code)
{
    struct folder_state *s = folder_of(u);
    if (s->renaming && (code == DU_KEY_ENTER || code == DU_KEY_ESC)) {
        (void)folder_rename_end(u, code == DU_KEY_ENTER); return 1;
    }
    if (!s->renaming && s->editbox && u->dialog.focus==BF_PATH && code==DU_KEY_ENTER) { s->path_edited=1; return folder_accept(u,0,NULL); }
    if (!s->renaming && code == DU_KEY_F2) { folder_rename_begin(u); return 1; }
    return 0;
}

static int first_entry_stop(void *sink, const struct du_file_entry *entry) { (void)sink; (void)entry; return 1; }
static int folder_accept(struct du_ui *u, int button, void *arg)
{
    (void)arg;
    if (button) return 0;
    struct folder_state *s = folder_of(u);
    if (folder_rename_end(u, 1)) return 1;
    char path[DU_TEXT_MAX];
    int error = 0;
    if (s->editbox && s->path_edited) {
        const char *typed = u->dialog.items[BF_PATH].text;
        /* Resolve drive syntax and dot segments before checking containment. */
        char native[DU_TEXT_MAX];
        if (typed[0] && typed[1] == ':' && (typed[2] == '/' || typed[2] == '\\')) {
            unsigned drive = lower((unsigned char)typed[0]);
            if (drive < 'a' || drive > 'z') error = -EINVAL;
            int n = drive == 'c' ? snprintf(native, sizeof(native), "/%s", typed + 3) :
                snprintf(native, sizeof(native), "/mnt/%c/%s", drive, typed + 3);
            if (n < 0 || (size_t)n >= sizeof(native)) error = -ENAMETOOLONG;
        } else snprintf(native, sizeof(native), "%s", typed);
        for (char *c = native; *c; c++) if (*c == '\\') *c = '/';
        if (native[0] != '/') error = -EINVAL;
        size_t used = 1; path[0] = '/'; path[1] = 0;
        for (const char *c = native; !error && *c;) {
            while (*c == '/') c++;
            const char *part = c; while (*c && *c != '/') c++;
            size_t n = (size_t)(c - part);
            if (!n || (n == 1 && part[0] == '.')) continue;
            if (n == 2 && part[0] == '.' && part[1] == '.') {
                while (used > 1 && path[used-1] != '/') used--;
                if (used > 1) used--;
                path[used] = 0; continue;
            }
            if (used + n + 2 >= sizeof(path)) { error = -ENAMETOOLONG; break; }
            if (used > 1) path[used++] = '/';
            memcpy(path + used, part, n); used += n; path[used] = 0;
        }
        size_t root = strlen(s->root);
        const char *restriction=s->root;
        if (s->namespace_root && s->restricted) { restriction=s->nodes[0].base; root=strlen(restriction); }
        if (s->restricted && (strncmp(path, restriction, root) ||
            (root > 1 && path[root] && path[root] != '/'))) error = -EACCES;
    } else error = node_path(s, s->selected, path, sizeof(path));
    if (!error) {   /* the folder can be listed: the first entry is enough (fx-bigfolders: never the whole folder) */
        if (s->list_each) { error=s->list_each(s->lister_ctx,path,first_entry_stop,NULL); if (error==1) error=0; }
        else { struct du_file_entry *entry=malloc(sizeof(*entry)); unsigned count=0; error=entry ? s->lister(s->lister_ctx,path,entry,1,&count) : -ENOMEM; free(entry); }
    }
    if (error) {
        du_set_text(&u->dialog.items[BF_STATUS], _("Choose an existing folder within the selected root."));
        damage(u); return 1;
    }
    du_dialog_finish(u, 0, path);
    return 1;
}

static int folder_event(struct du_ui *u, const struct du_event *e)
{
    struct folder_state *s = folder_of(u);
    if (e->id == BID_PATH && e->type == DU_EV_CHANGE) { s->path_edited = 1; u->dialog.items[BF_OK].disabled = 0; return 1; }
    if (e->id == BID_PATH && e->type == DU_EV_COMMIT) { s->path_edited = 1; return folder_accept(u, 0, NULL); }
    if (e->id == BID_RENAME && e->type == DU_EV_COMMIT) { (void)folder_rename_end(u, 1); return 1; }
    if (e->id == BID_RENAME && e->type == DU_EV_CANCEL) { (void)folder_rename_end(u, 0); return 1; }
    if (e->id == BID_RENAME && e->type == DU_EV_CHANGE && s->renaming) {   /* fx-renameedit: EN_UPDATE resizes the editor */
        struct du_widget *tree = &u->dialog.items[BF_TREE];
        du_invalidate(u, du_list_label_edit(tree, (int)tree->active, &u->dialog.items[BF_RENAME]));
    }
    if (s->renaming && e->type != DU_EV_CHANGE && folder_rename_end(u, 1)) return 1;
    if (e->id == BID_TREE && e->index >= 0 && (unsigned)e->index < s->shown) {
        int node = (int)s->visible[e->index];
        if (e->type == DU_EV_SELECT) { folder_select(u, node); return 1; }
        if (e->type == DU_EV_CHANGE) { s->selected = node; folder_toggle(u, node); return 1; }
        if (e->type == DU_EV_OPEN) { s->selected = node; folder_toggle(u, node); return 1; }
    }
    if (e->type == DU_EV_ACTIVATE && e->id == BID_NEW) {
        char base[DU_TEXT_MAX]; if (node_path(s, s->selected, base, sizeof(base))) return 1;
        folder_load(u, s->selected);
        char name[64]; snprintf(name, sizeof(name), "%s", _("New Folder"));
        for (unsigned n = 2; n < 1000; n++) {
            int clash = 0;
            for (unsigned i = 0; i < s->count; i++) if (s->nodes[i].parent == s->selected && i != (unsigned)s->selected && !ci_cmp(s->nodes[i].name, name)) clash = 1;
            if (!clash) break;
            snprintf(name, sizeof(name), _("New Folder (%u)"), n);
        }
        char path[DU_TEXT_MAX]; copy_str(path, sizeof(path), base);
        { size_t at = strlen(path); if (at && path[at - 1] != '/' && at + 1 < sizeof(path)) path[at++] = '/', path[at] = 0; copy_str(path + at, sizeof(path) - at, name); }
        int r = s->make_dir(s->make_dir_ctx, path);
        if (r || !node_reserve(s)) { char t[96]; snprintf(t, sizeof(t), _("The folder could not be created: %s"), ciuki_strerror(r < 0 ? -r : r ? r : ENOSPC)); du_set_text(&u->dialog.items[BF_STATUS], t); du_invalidate(u, u->dialog.items[BF_STATUS].box); return 1; }
        struct node *c = &s->nodes[s->count++];
        memset(c, 0, sizeof(*c)); c->parent = s->selected; c->depth = (uint8_t)(s->nodes[s->selected].depth + 1); c->loaded = 1;
        c->name = node_text(s, name); c->base = "";
        s->nodes[s->selected].has_children = 1; s->nodes[s->selected].expanded = 1;
        s->selected = (int)s->count - 1;
        folder_rebuild(u); folder_rename_begin(u);
        return 1;
    }
    return 0;
}

static void folder_draw(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    du_text_wrap(&u->canvas, (struct du_rect){d->box.x + 14, du_dialog_body_y(d) + 12, d->box.w - 28, 34}, d->text, DU_INK);
}

static int fd_posix_mkdir(void *ctx, const char *path)
{ (void)ctx; return mkdir(path, 0777) ? -errno : 0; }

static int fd_posix_rename(void *ctx, const char *from, const char *to)
{ (void)ctx; return rename(from, to) ? -errno : 0; }

int du_folder_dialog(struct du_ui *u, int id, const struct du_folder_options *o)
{
    if (!u || !o) return -EINVAL;
    if ((o->root && strlen(o->root)>=DU_TEXT_MAX) || (o->initial && strlen(o->initial)>=DU_TEXT_MAX)) return -ENAMETOOLONG;
    int refused = du_dialog_begin(u, DU_DLG_FOLDER, id, o->title ? o->title : _("Browse For Folder"), o->prompt ? o->prompt : _("Select a folder:"));
    if (refused < 0) return DU_DIALOG_REFUSED;
    struct du_dialog *d = &u->dialog;
    struct folder_state *s = calloc(1, sizeof(*s));
    if (!s) { du_dialog_close(u); return refused ? DU_DIALOG_REFUSED : -ENOMEM; }
    s->lister = o->lister ? o->lister : du_posix_lister; s->lister_ctx = o->lister_ctx; s->list_each = o->list_each;
    du_folder_view_read(&s->view); s->plain_ntfs=du_plain_ntfs_read();
    s->make_dir = o->make_dir ? o->make_dir : fd_posix_mkdir; s->make_dir_ctx = o->make_dir_ctx;
    s->rename_dir = o->rename_dir ? o->rename_dir : fd_posix_rename; s->rename_dir_ctx = o->rename_dir_ctx;
    s->namespace_root = !o->root || !strcmp(o->root, "Desktop") || !strcmp(o->root, "Computer") || !strcmp(o->root, "Documents");
    s->restricted=!s->namespace_root || (o->root && !strcmp(o->root,"Documents"));
    s->editbox = !!(o->flags & DU_FOLDER_EDITBOX);
    snprintf(s->root, sizeof(s->root), "%s", s->namespace_root ? "/" : o->root);
    while (strlen(s->root) > 1 && s->root[strlen(s->root) - 1] == '/') s->root[strlen(s->root) - 1] = 0;
    if (s->namespace_root) {
        int computer = -1;
        if (o->root && !strcmp(o->root, "Documents")) folder_add_root(s, 0, _("Documents"), profile_documents((char[161]){0}));
        else {
            if (!o->root || !strcmp(o->root, "Desktop")) {
                char desktop[128]; profile_child(desktop, sizeof(desktop), "Desktop");
                folder_add_root(s, 0, _("Desktop"), desktop);
                folder_add_root(s, 0, _("Documents"), profile_documents((char[161]){0}));
                computer = folder_add_root(s, 0, _("My Computer"), NULL);
            } else computer = folder_add_root(s, 0, _("My Computer"), NULL);
            if (computer >= 0) {
                s->nodes[computer].loaded = s->nodes[computer].expanded = 1;
                folder_add_root(s, computer, "CiukiOS (C:)", "/");   /* l10n-ignore: volume label and drive letter */
                struct du_file_list drives;
                if (!du_file_list_read(s->lister, s->list_each, s->lister_ctx, "/mnt", &drives)) {
                    for (unsigned i = 0; i < drives.count; i++) if (drives.v[i].directory && strlen(drives.v[i].name) == 1) {
                        unsigned drive = lower((unsigned char)drives.v[i].name[0]);
                        if (drive < 'a' || drive > 'z' || drive == 'c') continue;
                        char label[16], path[16]; snprintf(label, sizeof(label), "(%c:)", drive - 32);
                        snprintf(path, sizeof(path), "/mnt/%c", drive); folder_add_root(s, computer, label, path);
                    }
                    du_file_list_free(&drives);
                }
            }
        }
    } else {
        if (!node_reserve(s)) { folder_free(s); du_dialog_close(u); return -ENOMEM; }
        struct node *root = &s->nodes[s->count++]; memset(root, 0, sizeof(*root));
        /* l10n-ignore: volume label and drive letter */
        root->name = node_text(s, !strcmp(s->root, "/") ? "CiukiOS (C:)" : strrchr(s->root, '/') ? strrchr(s->root, '/') + 1 : s->root);
        root->base = ""; root->has_children = 1;
    }
    if (!s->count) { folder_free(s); du_dialog_close(u); return -ENOMEM; }
    d->state = s; d->free_state = folder_free;
    static const struct du_folder_fill_ops fill_ops = {folder_dialog_filling, folder_dialog_fill_tick};
    du_folder_fill = &fill_ops;   /* fx-bigfolders round 2: du_dialog_tick reads the rest of a folder */
    d->buttons = 2; d->cancel = 1; d->focus = BF_TREE; d->accept = folder_accept; d->on_event = folder_event; d->on_key = folder_key; d->on_draw = folder_draw;
    du_dialog_place(u, 380, 360);
    struct du_rect b = d->box; int y = du_dialog_body_y(d) + 10;
    int row = b.y + b.h - 3 - 10 - BTN_H;
    du_dialog_item(u, BF_OK, DU_BUTTON, CD_BUTTON, _("OK"))->box = (struct du_rect){b.x + b.w - 14 - 2 * BTN_W - 6, row, BTN_W, BTN_H};
    du_dialog_item(u, BF_CANCEL, DU_BUTTON, CD_BUTTON - 1, _("Cancel"))->box = (struct du_rect){b.x + b.w - 14 - BTN_W, row, BTN_W, BTN_H};
    struct du_widget *tree = du_dialog_item(u, BF_TREE, DU_TREE, BID_TREE, "");
    tree->box = (struct du_rect){b.x + 14, y + 36, b.w - 28, row - 34 - (y + 36) - (s->editbox ? 30 : 0)}; tree->inactive_selection = 1;
    struct du_widget *mk = du_dialog_item(u, BF_NEW, DU_BUTTON, BID_NEW, C_("dialog:folder","&Make New Folder"));
    mk->box = (struct du_rect){b.x + 14, row, 120, BTN_H};
    { int need = du_label_width(mk->text) + 16; if (need > mk->box.w) mk->box.w = need; }   /* fx-l10nfit: "Crea nuova cartella" */
    mk->hidden = (o->flags & DU_FILE_NO_NEW_FOLDER) != 0;
    du_dialog_item(u, BF_STATUS, DU_LABEL, 0, "")->box = (struct du_rect){b.x + 14, row - 26, b.w - 28, 16};
    du_dialog_item(u, BF_RENAME, DU_EDIT, BID_RENAME, "")->hidden = 1;
    struct du_widget *path_edit = du_dialog_item(u, BF_PATH, DU_EDIT, BID_PATH, "");
    path_edit->box = (struct du_rect){b.x + 76, row - 58, b.w - 90, 22}; path_edit->hidden = !s->editbox;
    struct du_widget *path_label = du_dialog_item(u, BF_PATH_LABEL, DU_LABEL, 0, _("&Folder:"));
    path_label->box = (struct du_rect){b.x + 14, row - 58, 60, 22}; path_label->hidden = !s->editbox; path_label->buddy = BID_PATH;
    if (refused) return DU_DIALOG_REFUSED;   /* never shown: nothing is listed */
    /* Open the chain down to the initial folder, then select it. */
    s->nodes[0].expanded = 1; folder_load_start(u, 0); s->selected = 0;
    if (o->initial) {
        int at = 0; size_t best = 0;
        for (unsigned i = 0; i < s->count; i++) {
            char base[DU_TEXT_MAX]; if (node_path(s, (int)i, base, sizeof(base))) continue;
            size_t n = strlen(base);
            if (n >= best && !strncmp(o->initial, base, n) && (n == 1 || !o->initial[n] || o->initial[n] == '/')) { at = (int)i; best = n; }
        }
        if (best) {
            const char *rest = o->initial + best;
            while (*rest) {
                while (*rest == '/') rest++;
                if (!*rest) break;
                const char *end = rest; while (*end && *end != '/') end++;
                size_t n = (size_t)(end - rest); if (n >= DU_FILE_NAME) break;
                folder_load(u, at); int hit = -1;
                for (unsigned i = 1; i < s->count; i++) if (s->nodes[i].parent == at && strlen(s->nodes[i].name) == n && !strncmp(s->nodes[i].name, rest, n)) { hit = (int)i; break; }
                if (hit < 0) break;
                s->nodes[at].expanded = 1; at = hit; rest = end;
            }
            s->selected = at;
            for (int parent = at; parent > 0; parent = s->nodes[parent].parent) s->nodes[s->nodes[parent].parent].expanded = 1;
        }
    }
    folder_select(u, s->selected);
    folder_rebuild(u);
    return 0;
}

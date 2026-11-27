/* SPDX-License-Identifier: MIT
 * Menu bar, drop-down and context menus with mnemonics and accelerators. */
#include "internal.h"
#include "../desktop/sounds.h"
#include <string.h>

#define ITEM_H DU_MENU_ITEM_H
#define SEP_H DU_MENU_SEP_H

static int label_width(const char *s) {
    struct desk_theme role; const struct desk_theme *saved=desk_theme_role(&role,AP_MENU);
    int width=du_label_width(s); desk_theme=saved; return width;
}

static unsigned fold(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static unsigned mnemonic(const char *s)
{
    for (; s && *s; s++) {
        if (*s == '&' && s[1] == '&') { s++; continue; }
        if (*s == '&' && s[1]) return fold((unsigned char)s[1]);
    }
    return 0;
}

struct du_rect du_menu_title(const struct du_ui *u, unsigned index)
{
    int x = 2;
    for (unsigned i = 0; i < index && i < u->menu_count; i++) x += label_width(u->menus[i].label) + 16;
    int w = index < u->menu_count ? label_width(u->menus[index].label) + 16 : 0;
    return (struct du_rect){x, 1, w, DU_MENUBAR - 2};
}

static int item_h(const struct du_menu_item *it) { return it->flags & DU_ITEM_SEPARATOR ? SEP_H : ITEM_H; }

static int accel_width(const struct du_menu_item *items, unsigned n, int *labels)
{
    int widest = 0; *labels = 0;
    for (unsigned i = 0; i < n; i++) {
        if (items[i].flags & DU_ITEM_SEPARATOR) continue;
        int w = label_width(items[i].label ? items[i].label : "");
        if (w > *labels) *labels = w;
        char key[32]; du_format_key(key, sizeof(key), items[i].key, items[i].modifiers);
        if (items[i].key && du_text_width(key) > widest) widest = du_text_width(key);
    }
    return widest;
}

struct du_rect du_menu_box(const struct du_ui *u, const struct du_menu_item *items, unsigned n, int x, int y)
{
    int labels, accel = accel_width(items, n, &labels), h = 6;
    for (unsigned i = 0; i < n; i++) h += item_h(&items[i]);
    int w = 3 + 20 + labels + (accel ? 20 + accel : 0) + 20 + 3;
    if (w < 110) w = 110;
    /* fx-owned-dialogs-2: a menu in its own pop-up window may leave the
     * window; the desktop keeps it on the screen. */
    if (u->popup_windows) return (struct du_rect){x, y, w, h};
    if (x + w > u->canvas.width) x = u->canvas.width - w;
    if (y + h > u->canvas.height) y = u->canvas.height - h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    return (struct du_rect){x, y, w, h};
}

int du_menu_item_at(const struct du_menu_item *items, unsigned n, struct du_rect box, int y)
{
    int at = box.y + 3;
    for (unsigned i = 0; i < n; i++) {
        int h = item_h(&items[i]);
        if (y >= at && y < at + h) return items[i].flags & DU_ITEM_SEPARATOR ? -1 : (int)i;
        at += h;
    }
    return -1;
}

static void check(struct du_canvas *c, int x, int y, uint32_t ink, int radio)
{
    if (radio) {
        du_fill(c, (struct du_rect){x + 1, y + 1, 4, 6}, ink);
        du_fill(c, (struct du_rect){x, y + 2, 6, 4}, ink);
        return;
    }
    static const uint8_t rows[7] = {0x01, 0x03, 0x47, 0x6e, 0x7c, 0x38, 0x10};
    for (int r = 0; r < 7; r++) for (int col = 0; col < 7; col++)
        if (rows[r] & (1u << (6 - col))) du_fill(c, (struct du_rect){x + col, y + r, 1, 1}, ink);
}

static void draw_dropdown(struct du_ui *u, const struct du_menu_item *items, unsigned n, struct du_rect box, int selected)
{
    struct du_canvas *c = &u->canvas;
    int labels, accel = accel_width(items, n, &labels), platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    if (platinum) {
        /* Platinum menu: light face, thin outline and a soft shadow. */
        du_shadow(c, box, 4);
        du_fill(c, box, desk_mix(DU_HILITE, DU_FACE, 110));
        du_outline(c, box, desk_mix(desk_theme->outline, DU_SHADOW, 120));
    } else { du_fill(c, box, DU_FACE); du_edge(c, box, DU_RAISED); }
    if(!desk_surface_native(AP_MENU)) du_fill(c,(struct du_rect){box.x+1,box.y+1,box.w-2,box.h-2},desk_appearance.item[AP_MENU].colour);
    int y = box.y + 3;
    for (unsigned i = 0; i < n; i++) {
        const struct du_menu_item *it = &items[i];
        int h = item_h(it);
        if (it->flags & DU_ITEM_SEPARATOR) {
            du_hline(c, box.x + 4, y + 3, box.w - 8, DU_SHADOW); du_hline(c, box.x + 4, y + 4, box.w - 8, DU_HILITE);
            y += h; continue;
        }
        int sel = (int)i == selected, disabled = (it->flags & DU_ITEM_DISABLED) != 0;
        uint32_t ink = sel ? DU_SELECT_INK : desk_appearance_active ? desk_appearance.item[AP_MENU].text : DU_INK;
        if (sel) {
            struct du_rect hl = {box.x + (platinum ? 1 : 3), y, box.w - (platinum ? 2 : 6), h};
            if (platinum) {
                struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
                desk_paint_vgradient(&p, hl.x, hl.y, hl.w, hl.h, desk_mix(0xffffffu, DU_SELECT, 50), DU_SELECT);
            } else du_fill(c, hl, DU_SELECT);
            if (disabled) ink = DU_GRAY;
        }
        int ty = y + (h - DU_GLYPH_H) / 2;
        char key[32] = "";
        if (it->key) du_format_key(key, sizeof(key), it->key, it->modifiers);
        int ax = box.x + 3 + 20 + labels + 20;
        if (disabled && !sel) {
            if (!platinum) du_label(c, box.x + 24, ty + 1, it->label, DU_HILITE, 1);
            du_label(c, box.x + 23, ty, it->label, DU_GRAY, 1);
            if (key[0]) { if (!platinum && du_emboss()) du_text(c, ax + 1, ty + 1, key, DU_HILITE); du_text(c, ax, ty, key, DU_GRAY); }
        } else {
            du_label(c, box.x + 23, ty, it->label, ink, 1);
            if (key[0]) du_text(c, ax, ty, key, sel ? ink : desk_mix(ink, DU_FACE, 190));
        }
        if (it->flags & (DU_ITEM_CHECKED | DU_ITEM_RADIO) && it->flags & DU_ITEM_CHECKED)
            check(c, box.x + 9, ty + 1, ink, (it->flags & DU_ITEM_RADIO) != 0);
        if (it->flags & DU_ITEM_SUBMENU) {
            /* The cascade arrow: a 4x7 right-pointing triangle near the edge. */
            uint32_t arrow = disabled && !sel ? DU_GRAY : ink;
            int ax0 = box.x + box.w - 13, ay0 = y + (h - 7) / 2;
            if (disabled && !sel && !platinum)
                for (int r = 0; r < 7; r++) du_fill(c, (struct du_rect){ax0 + 1, ay0 + r + 1, r < 4 ? r + 1 : 7 - r, 1}, DU_HILITE);
            for (int r = 0; r < 7; r++) du_fill(c, (struct du_rect){ax0, ay0 + r, r < 4 ? r + 1 : 7 - r, 1}, arrow);
        }
        (void)accel;
        y += h;
    }
}

static const struct du_menu_item *open_items(const struct du_ui *u, unsigned *n, struct du_rect *box)
{
    if (u->popup) { *n = u->popup_count; *box = du_menu_box(u, u->popup, u->popup_count, u->popup_x, u->popup_y); return u->popup; }
    if (u->menu >= 0 && (unsigned)u->menu < u->menu_count) {
        struct du_rect t = du_menu_title(u, (unsigned)u->menu);
        *n = u->menus[u->menu].count; *box = du_menu_box(u, u->menus[u->menu].items, *n, t.x, t.y + t.h);
        return u->menus[u->menu].items;
    }
    *n = 0; return NULL;
}
/* fx-deskmotion: the drop-down the menu animation unrolls in this canvas
 * (draw_menus clips it to the rows shown), 0 when the open menu is drawn
 * in its own popup window or none is open. */
int du_menu_reveal_box(const struct du_ui *u, struct du_rect *box)
{
    unsigned n;
    return !u->popup_windows && open_items(u,&n,box) && box->w>0 && box->h>0;
}

static int item_top(const struct du_menu_item *items, unsigned index, struct du_rect box)
{
    int at = box.y + 3;
    for (unsigned i = 0; i < index; i++) at += item_h(&items[i]);
    return at;
}

/* fx-owned-dialogs-2: a pop-up's identity from what it shows and where it
 * was asked to appear (a new identity is a new window). */
uintptr_t du_popup_key(int kind, int level, const void *content, unsigned count, struct du_rect r)
{
    uint32_t h = 2166136261u;
    uint32_t v[8] = {(uint32_t)kind, (uint32_t)level, (uint32_t)(uintptr_t)content, count,
                     (uint32_t)r.x, (uint32_t)r.y, (uint32_t)r.w, (uint32_t)r.h};
    for (unsigned i = 0; i < 8; i++) for (unsigned b = 0; b < 4; b++) { h ^= (v[i] >> (8 * b)) & 0xffu; h *= 16777619u; }
    return (uintptr_t)h ^ (uintptr_t)content;
}

/* fx-bc-fm1: menu levels. Level 0 is the drop-down or popup, level k the
 * cascade k-1. Each child opens beside its parent item, or on the left when
 * it would leave the window (Windows cascades the same way).
 * fx-owned-dialogs-2: with pop-up windows (u->popup_windows) each level is
 * asked for where Windows puts it first (below the menu bar title, at the
 * point, right of the parent item) with the place it takes when that does
 * not fit on the screen (above the title, up and left of the point, left of
 * the parent); the desktop picks one and reports it (du_popup_placed). */
static const struct du_menu_item *level_geometry(const struct du_ui *u, unsigned level, unsigned *n, struct du_rect *box,
                                                 struct du_popup_box *ask)
{
    unsigned count; struct du_rect parent;
    const struct du_menu_item *items = open_items(u, &count, &parent);
    if (!items) { *n = 0; return NULL; }
    struct du_popup_box want = {.kind = DU_POPUP_MENU, .level = 0, .box = parent, .alt_x = parent.x, .alt_y = parent.y};
    if (u->popup_windows) {
        if (u->popup) { want.alt_x = parent.x - parent.w; want.alt_y = parent.y - parent.h; }
        else { struct du_rect t = du_menu_title(u, (unsigned)u->menu); want.alt_y = t.y - parent.h; }
        want.key = du_popup_key(DU_POPUP_MENU, 0, items, count, parent);
        int x, y;
        if (du_popup_at(u, DU_POPUP_MENU, 0, want.key, &x, &y)) { parent.x = x; parent.y = y; }
    }
    for (unsigned k = 0; k < level; k++) {
        if (k >= u->cascades) { *n = 0; return NULL; }
        const struct du_cascade *c = &u->cascade[k];
        if (c->parent < 0 || (unsigned)c->parent >= count) { *n = 0; return NULL; }
        struct du_rect size = du_menu_box(u, c->items, c->count, 0, 0);
        int x = parent.x + parent.w - 3, y = item_top(items, (unsigned)c->parent, parent) - 3;
        if (!u->popup_windows && x + size.w > u->canvas.width && parent.x - size.w + 3 >= 0) x = parent.x - size.w + 3;
        int alt_x = parent.x - size.w + 3;
        parent = du_menu_box(u, c->items, c->count, x, y);
        items = c->items; count = c->count;
        if (u->popup_windows) {
            want = (struct du_popup_box){.kind = DU_POPUP_MENU, .level = (int)k + 1, .box = parent, .alt_x = alt_x, .alt_y = parent.y};
            want.key = du_popup_key(DU_POPUP_MENU, (int)k + 1, items, count, parent);
            int px, py;
            if (du_popup_at(u, DU_POPUP_MENU, (int)k + 1, want.key, &px, &py)) { parent.x = px; parent.y = py; }
        }
    }
    if (ask) { *ask = want; ask->at = parent; }
    *n = count; *box = parent; return items;
}
static const struct du_menu_item *level_items(const struct du_ui *u, unsigned level, unsigned *n, struct du_rect *box)
{ return level_geometry(u, level, n, box, NULL); }
int du_menu_popup(const struct du_ui *u, unsigned level, struct du_popup_box *out)
{
    unsigned n; struct du_rect box;
    if (level > u->cascades || !level_geometry(u, level, &n, &box, out)) return 0;
    out->view = u->popup && u->popup_in_dialog && u->dialog_shown;
    return 1;
}
struct du_rect du_menu_level_box(const struct du_ui *u, unsigned level)
{ unsigned n; struct du_rect box = {0, 0, 0, 0}; return level_items(u, level, &n, &box) ? box : (struct du_rect){0, 0, 0, 0}; }
static int level_item(const struct du_ui *u, unsigned level) { return level ? u->cascade[level - 1].item : u->menu_item; }
static void set_level_item(struct du_ui *u, unsigned level, int item)
{ if (level) u->cascade[level - 1].item = item; else u->menu_item = item; }

void du_draw_menus(struct du_ui *u)
{
    struct desk_theme role; const struct desk_theme *saved=desk_theme_role(&role,AP_MENU);
    struct du_canvas *c = &u->canvas;
    int platinum = desk_theme->control_style == DESK_CONTROLS_PLATINUM;
    if (u->menu_count && platinum) {
        struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
        desk_paint_vgradient(&p, 0, 0, c->width, DU_MENUBAR, desk_theme->face_top, desk_theme->face);
    }
    for (unsigned i = 0; i < u->menu_count; i++) {
        struct du_rect t = du_menu_title(u, i);
        int open = (int)i == u->menu && !u->popup;
        if (open && platinum) du_fill(c, t, DU_SELECT);
        else if (open) du_edge(c, t, DU_SUNKEN_THIN);
        int down = open && !platinum;
        du_label(c, t.x + 8 + down, t.y + (t.h - DU_GLYPH_H) / 2 + down, u->menus[i].label,
                 open && platinum ? DU_SELECT_INK : DU_INK, 1);
    }
    unsigned n; struct du_rect box;
    const struct du_menu_item *items = u->popup_windows ? NULL : open_items(u, &n, &box);   /* fx-owned-dialogs-2: in their own windows */
    if (items) {
        struct du_rect saved=c->clip;
        if(u->menu_opened && u->now>=u->menu_opened && u->now-u->menu_opened<120000000ull) {
            int shown=(int)((u->now-u->menu_opened)/20000000ull+1)*box.h/6;
            c->clip=du_intersection(c->clip,(struct du_rect){box.x,box.y,box.w,shown});
        }
        draw_dropdown(u, items, n, box, u->menu_item); c->clip=saved;
        for (unsigned k = 1; k <= u->cascades; k++) {
            const struct du_menu_item *child = level_items(u, k, &n, &box);
            if (child) draw_dropdown(u, child, n, box, level_item(u, k));
        }
    }
    desk_theme=saved;
}

/* fx-owned-dialogs-2: menu level `level` alone at the origin of canvas c (its
 * pop-up window). */
void du_menu_render_level(struct du_ui *u, unsigned level, struct du_canvas *c)
{
    unsigned n; struct du_rect box;
    const struct du_menu_item *items = level_items(u, level, &n, &box);
    if (!items) return;
    struct desk_theme role; const struct desk_theme *saved = desk_theme_role(&role, AP_MENU);
    struct du_canvas keep = u->canvas;
    u->canvas = *c; u->canvas.clip = (struct du_rect){0, 0, c->width, c->height};
    draw_dropdown(u, items, n, (struct du_rect){0, 0, box.w, box.h}, level_item(u, level));
    u->canvas = keep;
    desk_theme = saved;
}

static void menu_damage(struct du_ui *u)
{
    unsigned count; struct du_rect box;
    for (unsigned k = 0; k <= u->cascades; k++)
        if (level_items(u, k, &count, &box)) { box.x-=3; box.y-=2; box.w+=8; box.h+=8; du_invalidate(u,box); }
    if (u->menu>=0) du_invalidate(u,du_menu_title(u,(unsigned)u->menu));
}

/* Closes cascades from level `level` (1 = the first cascade) down. */
static void cascades_close(struct du_ui *u, unsigned level)
{
    if (!level) level = 1;
    if (u->cascades < level) return;
    menu_damage(u);
    for (unsigned k = level - 1; k < u->cascades; k++) u->cascade[k] = (struct du_cascade){NULL, 0, -1, -1};
    u->cascades = level - 1;
}
static void sub_close(struct du_ui *u) { cascades_close(u, 1); }

static int first_item(const struct du_menu_item *items, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (!(items[i].flags & DU_ITEM_SEPARATOR)) return (int)i;
    return -1;
}

/* Opens the child of item index of menu level `level`; zero when it is not a
 * cascade. */
static int sub_open(struct du_ui *u, unsigned level, const struct du_menu_item *items, int index, int keyboard)
{
    if (index < 0) return 0;
    const struct du_menu_item *it = &items[index];
    if (!(it->flags & DU_ITEM_SUBMENU) || (it->flags & DU_ITEM_SEPARATOR)) return 0;
    if (it->flags & DU_ITEM_DISABLED) return 1;
    if (u->cascades > level && u->cascade[level].parent == index) {
        struct du_cascade *c = &u->cascade[level];
        cascades_close(u, level + 2);
        if (keyboard && c->item < 0) { c->item = first_item(c->items, c->count); menu_damage(u); }
        return 1;
    }
    cascades_close(u, level + 1);
    if (level >= DU_SUBMENU_DEPTH) return 1;
    unsigned count = 0;
    const struct du_menu_item *child = u->submenu ? u->submenu(u, it->id, level, &count, u->submenu_ctx) : NULL;
    if (!child || !count) return 1;
    if (u->sound) u->sound(u->sound_ctx,SOUND_MENU_OPEN);
    u->cascade[level] = (struct du_cascade){child, count, index, keyboard ? first_item(child, count) : -1};
    u->cascades = level + 1;
    menu_damage(u);
    return 1;
}

void du_submenu_reload(struct du_ui *u, unsigned level)
{
    if (level >= u->cascades || !u->submenu) return;
    unsigned n; struct du_rect box;
    const struct du_menu_item *parent = level_items(u, level, &n, &box);
    struct du_cascade *c = &u->cascade[level];
    if (!parent || c->parent < 0 || (unsigned)c->parent >= n) return;
    menu_damage(u);
    cascades_close(u, level + 2);
    unsigned count = 0;
    const struct du_menu_item *child = u->submenu(u, parent[c->parent].id, level, &count, u->submenu_ctx);
    if (!child || !count) { cascades_close(u, level + 1); return; }
    int item = c->item;
    if (item >= (int)count || (item >= 0 && (child[item].flags & DU_ITEM_SEPARATOR))) item = u->menu_keyboard ? first_item(child, count) : -1;
    c->items = child; c->count = count; c->item = item;
    menu_damage(u);
}

void du_menu_open(struct du_ui *u, int menu, int keyboard)
{
    if (menu < 0 || (unsigned)menu >= u->menu_count) return;
    if (u->sound) u->sound(u->sound_ctx,SOUND_MENU_OPEN);
    sub_close(u);
    menu_damage(u);
    u->menu_opened=desk_appearance_active && (desk_appearance.effects&AP_MENU_ANIMATION) ? u->now : 0;
    u->menu_animation_step=0;
    u->popup = NULL; u->menu = menu; u->menu_keyboard = keyboard; u->menu_track = 0; u->menu_item = -1;
    if (keyboard)
        for (unsigned i = 0; i < u->menus[menu].count; i++)
            if (!(u->menus[menu].items[i].flags & DU_ITEM_SEPARATOR)) { u->menu_item = (int)i; break; }
    menu_damage(u);
}

void du_menu_close(struct du_ui *u)
{
    sub_close(u);
    menu_damage(u);
    u->menu = -1; u->popup = NULL; u->popup_count = 0; u->menu_item = -1; u->menu_track = 0;
}

void du_popup(struct du_ui *u, const struct du_menu_item *items, unsigned n, int x, int y, int owner)
{
    if (u->sound) u->sound(u->sound_ctx,SOUND_MENU_OPEN);
    sub_close(u);
    menu_damage(u);
    u->menu_opened=desk_appearance_active && (desk_appearance.effects&AP_MENU_ANIMATION) ? u->now : 0;
    u->menu_animation_step=0;
    u->menu = -1; u->popup = items; u->popup_count = n; u->popup_x = x; u->popup_y = y;
    u->popup_owner = owner; u->menu_item = -1; u->menu_track = 0; menu_damage(u);
    u->popup_in_dialog = u->dialog_view;   /* fx-owned-dialogs: drawn in the window that opened it */
}

static void activate(struct du_ui *u, unsigned level, const struct du_menu_item *items, int index)
{
    if (index < 0) return;
    const struct du_menu_item *it = &items[index];
    if (it->flags & (DU_ITEM_DISABLED | DU_ITEM_SEPARATOR)) return;
    if (sub_open(u, level, items, index, u->menu_keyboard)) return;
    if (u->sound) u->sound(u->sound_ctx,SOUND_MENU_SELECT);
    int id = it->id, owner = u->popup ? u->popup_owner : -1;
    int text = items == u->text_menu;
    int dialog=u->popup && u->popup_in_dialog;
    du_menu_close(u);
    if (text) du_text_menu_command(u, (unsigned)id);
    else if (dialog && du_file_menu_command(u,id,owner)) return;
    else du_emit(u, (struct du_event){.type = DU_EV_ACTIVATE, .id = id, .index = owner});
}

static int title_at(const struct du_ui *u, int x, int y)
{
    for (unsigned i = 0; i < u->menu_count; i++) if (du_contains(du_menu_title(u, i), x, y)) return (int)i;
    return -1;
}

/* The deepest open level under (x, y), or -1. */
static int level_at(const struct du_ui *u, int x, int y, const struct du_menu_item **items, unsigned *n, struct du_rect *box)
{
    for (int k = (int)u->cascades; k >= 0; k--) {
        const struct du_menu_item *it = level_items(u, (unsigned)k, n, box);
        if (it && du_contains(*box, x, y)) { *items = it; return k; }
    }
    return -1;
}

int du_menu_press(struct du_ui *u, int button)
{
    unsigned n; struct du_rect box;
    const struct du_menu_item *items = open_items(u, &n, &box), *hit;
    int title = title_at(u, u->mouse_x, u->mouse_y);
    if (items) {
        if (level_at(u, u->mouse_x, u->mouse_y, &hit, &n, &box) >= 0) { u->menu_track = 1; return 1; }
        if (!u->popup && title >= 0 && button == 1) {
            if (title == u->menu) du_menu_close(u); else du_menu_open(u, title, 0);
            return 1;
        }
        du_menu_close(u);
        return 1;
    }
    if (u->menu_count && u->mouse_y >= 0 && u->mouse_y < DU_MENUBAR) {
        if (title >= 0 && button == 1) du_menu_open(u, title, 0);
        return 1;
    }
    return 0;
}

int du_menu_release(struct du_ui *u, int button)
{
    (void)button;
    unsigned n; struct du_rect box;
    const struct du_menu_item *items = open_items(u, &n, &box);
    if (!items) return 0;
    int level = u->menu_track ? level_at(u, u->mouse_x, u->mouse_y, &items, &n, &box) : -1;
    if (level >= 0) activate(u, (unsigned)level, items, du_menu_item_at(items, n, box, u->mouse_y));
    return 1;
}

void du_menu_motion(struct du_ui *u)
{
    unsigned n; struct du_rect box;
    const struct du_menu_item *items = open_items(u, &n, &box);
    if (!items) return;
    int title = title_at(u, u->mouse_x, u->mouse_y);
    if (!u->popup && title >= 0 && title != u->menu) { du_menu_open(u, title, 0); return; }
    int level = level_at(u, u->mouse_x, u->mouse_y, &items, &n, &box);
    if (level < 0) {
        /* Outside every level: a mouse highlight of the deepest level clears. */
        unsigned deepest = u->cascades;
        if (!u->menu_keyboard && level_item(u, deepest) >= 0) { set_level_item(u, deepest, -1); menu_damage(u); }
        return;
    }
    int item = du_menu_item_at(items, n, box, u->mouse_y);
    u->menu_track = 1;
    /* The parent chain stays highlighted while the pointer is in a child. */
    for (unsigned k = 0; k < (unsigned)level; k++)
        if (level_item(u, k) != u->cascade[k].parent) { set_level_item(u, k, u->cascade[k].parent); menu_damage(u); }
    if (item != level_item(u, (unsigned)level) && (item >= 0 || !u->menu_keyboard)) {
        set_level_item(u, (unsigned)level, item); menu_damage(u);
        if (item >= 0 && u->cascades > (unsigned)level && item != u->cascade[level].parent) cascades_close(u, (unsigned)level + 1);
        if (item >= 0) sub_open(u, (unsigned)level, items, item, 0);
    }
}

int du_menu_key(struct du_ui *u, unsigned code)
{
    unsigned n; struct du_rect box;
    const struct du_menu_item *items = open_items(u, &n, &box);
    if (!items) return 0;
    u->menu_keyboard = 1;
    /* Keys act on the deepest open level. */
    unsigned level = u->cascades;
    items = level_items(u, level, &n, &box);
    int current = level_item(u, level);
    if (level && (code == DU_KEY_ESC || code == DU_KEY_LEFT)) { cascades_close(u, level); return 1; }
    if (code == DU_KEY_ESC || code == DU_KEY_F10) { du_menu_close(u); return 1; }
    if ((code == DU_KEY_UP || code == DU_KEY_DOWN) && n) {
        int i = current;
        for (unsigned k = 0; k < n; k++) {
            i = code == DU_KEY_UP ? (i <= 0 ? (int)n - 1 : i - 1) : (i + 1) % (int)n;
            if (!(items[i].flags & DU_ITEM_SEPARATOR)) break;
        }
        set_level_item(u, level, i); menu_damage(u); return 1;
    }
    if (code == DU_KEY_RIGHT && current >= 0 && (unsigned)current < n &&
        (items[current].flags & DU_ITEM_SUBMENU) && sub_open(u, level, items, current, 1)) return 1;
    if (code == DU_KEY_RIGHT && level) {
        if (!u->popup && u->menu_count) du_menu_open(u, (u->menu + 1) % (int)u->menu_count, 1);
        return 1;
    }
    if ((code == DU_KEY_LEFT || code == DU_KEY_RIGHT) && !u->popup && u->menu_count) {
        int m = (u->menu + (code == DU_KEY_LEFT ? (int)u->menu_count - 1 : 1)) % (int)u->menu_count;
        du_menu_open(u, m, 1); return 1;
    }
    if (code == DU_KEY_ENTER || code == DU_KEY_SPACE) { activate(u, level, items, current); return 1; }
    unsigned saved = u->modifiers; u->modifiers &= ~DU_ALT;
    unsigned ch = fold(du_key_char(u, code)); u->modifiers = saved;
    if (ch) {
        /* fx-w98audit: Windows menus run a unique access key; when several
         * items share it, each press highlights the next one (Enter runs it). */
        int first = -1, next = -1; unsigned matches = 0;
        for (unsigned i = 0; i < n; i++)
            if (!(items[i].flags & DU_ITEM_SEPARATOR) && mnemonic(items[i].label) == ch) {
                matches++;
                if (first < 0) first = (int)i;
                if (next < 0 && (int)i > current) next = (int)i;
            }
        if (matches == 1) { activate(u, level, items, first); return 1; }
        if (matches > 1) { set_level_item(u, level, next >= 0 ? next : first); menu_damage(u); return 1; }
    }
    return 1;
}

static int accelerator_in(struct du_ui *u, const struct du_menu_item *items, unsigned n, unsigned code, unsigned depth)
{
    for (unsigned i = 0; i < n; i++) {
        const struct du_menu_item *it = &items[i];
        if ((it->flags & DU_ITEM_SUBMENU) && !(it->flags & (DU_ITEM_DISABLED | DU_ITEM_SEPARATOR))) {
            /* Probe only: providers answer without I/O or touching a shown list. */
            unsigned count = 0;
            const struct du_menu_item *child = depth < DU_SUBMENU_DEPTH && u->submenu ? u->submenu(u, it->id, DU_SUBMENU_PROBE, &count, u->submenu_ctx) : NULL;
            if (child && accelerator_in(u, child, count, code, depth + 1)) return 1;
            continue;
        }
        if (it->key == code && it->modifiers == u->modifiers && !(it->flags & (DU_ITEM_DISABLED | DU_ITEM_SEPARATOR))) {
            du_emit(u, (struct du_event){.type = DU_EV_ACTIVATE, .id = it->id, .index = -1, .keyboard = 1});
            return 1;
        }
    }
    return 0;
}

int du_menu_accelerator(struct du_ui *u, unsigned code)
{
    if (!code) return 0; /* committed text cannot match an absent accelerator */
    for (unsigned m = 0; m < u->menu_count; m++) if (accelerator_in(u, u->menus[m].items, u->menus[m].count, code, 0)) return 1;
    return 0;
}

int du_menu_mnemonic(struct du_ui *u, unsigned ch)
{
    ch = fold(ch);
    for (unsigned i = 0; i < u->menu_count; i++) if (mnemonic(u->menus[i].label) == ch) { du_menu_open(u, (int)i, 1); return 1; }
    return 0;
}

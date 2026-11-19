/* SPDX-License-Identifier: MIT
 * Telnet window (NW-10): the Windows 98 Telnet menus (Connect, Edit,
 * Terminal, Help), the Connect and Terminal Preferences dialogs (with
 * Fonts... and Background Color..., fx-gap61), the 80x24 terminal with its
 * scroll-back buffer and the mouse selection that Edit > Copy copies. */
#include "telnet.h"
#include "l10n.h"
#include "terminal_select.h"
#include "../libdeskui/internal.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define GRID_X 4
#define GRID_Y 24

struct du_rect telnet_grid_box(const struct telnet_app *a)
{ return (struct du_rect){GRID_X, GRID_Y, SCREEN_COLS * a->font.cell_w, SCREEN_ROWS * a->font.cell_h}; }
void telnet_use_font(struct telnet_app *a)
{
    struct telnet_prefs *p = &a->s.prefs;
    if (telnet_font_apply(&a->font, p->font, p->font_points, p->font_style)) {
        p->font[0] = 0; p->font_points = TELNET_FONT_DEFAULT_POINTS; p->font_style = 0;
        (void)telnet_font_apply(&a->font, "", TELNET_FONT_DEFAULT_POINTS, 0);
    }
}
static void clear_selection(struct telnet_app *a)
{ if (a->sel.active) { screen_select_clear(&a->sel); du_invalidate(a->ui, telnet_grid_box(a)); } }
static void status(struct telnet_app *a)
{
    const struct telnet_session *s = &a->s; char text[256];
    if (s->message[0]) snprintf(text, sizeof(text), "%s", s->message);
    else if (s->state == TELNET_ONLINE) snprintf(text, sizeof(text), _("Connected to %s (port %u, %s)%s"), s->host, s->port, s->term_type, s->log ? _(" - logging") : "");
    else if (s->state == TELNET_CONNECTING) snprintf(text, sizeof(text), _("Connecting to %s..."), s->host);
    else snprintf(text, sizeof(text), "%s", _("Not connected. Use Connect > Remote System."));
    struct du_widget *w = du_get(a->ui, TV_STATUS);
    if (strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(a->ui, w->box); }
    char title[200];
    if (s->state == TELNET_ONLINE) snprintf(title, sizeof(title), _("Telnet - %s"), s->host); else snprintf(title, sizeof(title), "%s", _("Telnet - (None)"));
    if (a->title) a->title(a->host, title);
}
static void sync_menu(struct telnet_app *a)
{
    const struct telnet_session *s = &a->s;
    a->connect_items[0].flags = s->state == TELNET_IDLE ? 0 : DU_ITEM_DISABLED;
    a->connect_items[1].flags = s->state == TELNET_IDLE ? DU_ITEM_DISABLED : 0;
    for (int i = 0; i < TELNET_RECENT; i++) {
        char host[128], type[16]; unsigned port;
        if (telnet_parse_recent(s->prefs.recent[i], host, sizeof(host), &port, type, sizeof(type))) { a->connect_items[4 + i].label = ""; a->connect_items[4 + i].flags = DU_ITEM_SEPARATOR; continue; }
        snprintf(a->recent_labels[i], sizeof(a->recent_labels[i]), "&%d %s", i + 1, host);
        a->connect_items[4 + i].label = a->recent_labels[i]; a->connect_items[4 + i].flags = s->state == TELNET_IDLE ? 0 : DU_ITEM_DISABLED;
    }
    a->edit_items[0].flags = a->sel.active ? 0 : DU_ITEM_DISABLED;   /* Copy needs a selection, as Windows 98 Telnet */
    a->edit_items[1].flags = s->state == TELNET_ONLINE ? 0 : DU_ITEM_DISABLED;
    a->terminal_items[0].flags = s->log ? DU_ITEM_DISABLED : 0; a->terminal_items[1].flags = s->log ? 0 : DU_ITEM_DISABLED;
}
static struct du_rect telnet_caret(struct du_ui *u,const struct du_widget *w,void *user)
{
    (void)u;struct telnet_app *a=user;
    if(w->id!=TV_CANVAS || !(a->s.state==TELNET_ONLINE && !a->s.scroll_back && a->s.screen.cursor_visible))return (struct du_rect){0};
    const struct screen *s=&a->s.screen;struct du_rect b=telnet_grid_box(a);
    return (struct du_rect){b.x+s->col*a->font.cell_w,b.y+s->row*a->font.cell_h+(a->s.prefs.block_cursor ? 0 : a->font.cell_h-3),a->font.cell_w,(a->s.prefs.block_cursor ? a->font.cell_h : 2)};
}
void telnet_paint(struct du_ui *u, void *user)
{
    struct telnet_app *a = user; struct du_canvas c = u->canvas; struct du_rect box = telnet_grid_box(a);
    c.clip = du_intersection(c.clip, box);
    const struct screen *s = &a->s.screen; int back = a->s.scroll_back;
    const struct telnet_prefs *p = &a->s.prefs;
    int standard = p->text_color == 0x000000u && p->background == 0xffffffu;
    uint32_t paper_default = s->reverse_video ? (standard ? 0xc0c0c0u : p->text_color) : p->background,
             ink_default = s->reverse_video ? (standard ? 0xffffffu : p->background) : p->text_color;
    du_fill(&c, box, paper_default);             /* Windows 98 Telnet: black text on a white window by default */
    for (int y = 0; y < SCREEN_ROWS; y++) {
        int source = y - back;
        const struct screen_cell *cells = source >= 0 ? s->cells[source] : screen_history_row(s, (unsigned)(-source - 1));
        if (!cells) continue;
        for (int x = 0; x < SCREEN_COLS; x++) {
            uint32_t ink, paper; screen_cell_colors(&cells[x], ink_default, paper_default, &ink, &paper);
            if (cells[x].attr & SCREEN_BOLD && (cells[x].color & 15) == 15) ink = 0x000080u;
            int hot = a->sel.active && screen_selected(&a->sel, screen_view_line(s, back, y), (unsigned)x);
            if (hot) { paper = 0x000080u; ink = 0xffffffu; }   /* the highlight */
            struct du_rect cell = {box.x + x * a->font.cell_w, box.y + y * a->font.cell_h, a->font.cell_w, a->font.cell_h};
            if (paper != paper_default || hot) du_fill(&c, cell, paper);
            if ((cells[x].attr & SCREEN_BLINK) && a->s.prefs.blink && (u->now / 500000000ull) % 2) continue;
            if (cells[x].ch != ' ') telnet_font_draw(&a->font, &c, cell.x, cell.y, cells[x].ch, ink);
            if (cells[x].attr & SCREEN_UNDERLINE) du_fill(&c, (struct du_rect){cell.x, cell.y + a->font.cell_h - 2, a->font.cell_w, 1}, ink);
        }
    }
    if(u->input_caret_on)du_fill(&c,du_active_text_caret(u),ink_default);
}
static void translate_items(struct du_menu_item *items, unsigned count, const char *context)
{ for (unsigned i = 0; i < count; i++) if (items[i].label && items[i].label[0]) items[i].label = C_(context, items[i].label); }
static const struct du_menu_item connect_template[8] = {
    {NC_("menu:telnet-connect", "&Remote System..."), TV_CONNECT, 0, 0, 0}, {NC_("menu:telnet-connect", "&Disconnect"), TV_DISCONNECT, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:telnet-connect", "E&xit"), TV_EXIT, DU_KEY_F4, DU_ALT, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {"", TV_RECENT0, 0, 0, DU_ITEM_SEPARATOR}, {"", TV_RECENT1, 0, 0, DU_ITEM_SEPARATOR}, {"", TV_RECENT2, 0, 0, DU_ITEM_SEPARATOR}, {"", TV_RECENT3, 0, 0, DU_ITEM_SEPARATOR}};
static const struct du_menu_item edit_template[3] = {{NC_("menu:telnet-edit", "&Copy"), TV_COPY, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:telnet-edit", "&Paste"), TV_PASTE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:telnet-edit", "Select &All"), TV_SELECT_ALL, 0, 0, 0}};
static const struct du_menu_item terminal_template[3] = {
    {NC_("menu:telnet-terminal", "&Start Logging..."), TV_LOG_START, 0, 0, 0}, {NC_("menu:telnet-terminal", "S&top Logging"), TV_LOG_STOP, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:telnet-terminal", "&Preferences..."), TV_PREFERENCES, 0, 0, 0}};
static const struct du_menu_item help_template[2] = {{NC_("menu:telnet-help", "&Help Topics"), TV_HELP, DU_KEY_F1, 0, 0}, {NC_("menu:telnet-help", "&About Telnet"), TV_ABOUT, 0, 0, 0}};
static void telnet_layout(struct du_ui *u, void *user)
{
    struct telnet_app *a = user; struct du_widget *w = du_get(u, TV_CANVAS), *st = du_get(u, TV_STATUS);
    if (w) w->box = telnet_grid_box(a);
    if (st) st->box = (struct du_rect){0, u->canvas.height - 20, u->canvas.width, 20};
    u->dirty = 1;
}
void telnet_attach(struct telnet_app *a, struct du_ui *u)
{
    if (!a->font.cell_w) telnet_font_init(&a->font);
    a->ui = u; u->event = telnet_event; u->user = a; u->paint = telnet_paint; u->text_caret=telnet_caret; u->layout = telnet_layout;
    memcpy(a->connect_items, connect_template, sizeof(connect_template)); memcpy(a->edit_items, edit_template, sizeof(edit_template));
    memcpy(a->terminal_items, terminal_template, sizeof(terminal_template)); memcpy(a->help_items, help_template, sizeof(help_template));
    translate_items(a->connect_items, 3, "menu:telnet-connect"); translate_items(a->edit_items, 3, "menu:telnet-edit");
    translate_items(a->terminal_items, 3, "menu:telnet-terminal"); translate_items(a->help_items, 2, "menu:telnet-help");
    a->menus[0] = (struct du_menu){C_("menu:telnet-bar", "&Connect"), a->connect_items, 8}; a->menus[1] = (struct du_menu){C_("menu:telnet-bar", "&Edit"), a->edit_items, 3};
    a->menus[2] = (struct du_menu){C_("menu:telnet-bar", "&Terminal"), a->terminal_items, 3}; a->menus[3] = (struct du_menu){C_("menu:telnet-bar", "&Help"), a->help_items, 2};
    u->menus = a->menus; u->menu_count = 4;
    struct du_widget *w = du_add(u, DU_CANVAS, TV_CANVAS, telnet_grid_box(a), ""); w->accepts_tab = 1; w->wheel_events = 1;
    du_add(u, DU_STATUS, TV_STATUS, (struct du_rect){0, u->canvas.height - 20, u->canvas.width, 20}, "");
    telnet_apply_prefs(&a->s);
    sync_menu(a); status(a); du_focus(u, TV_CANVAS); u->dirty = 1;
}
void telnet_tick(struct telnet_app *a)
{
    uint64_t before = a->s.received + a->s.sent, before_rx = a->s.received; enum telnet_state state = a->s.state;
    int old_col=a->s.screen.col,old_row=a->s.screen.row;
    telnet_pump(&a->s);
    if(old_col!=a->s.screen.col || old_row!=a->s.screen.row)du_caret_restart(a->ui);
    uint64_t phase=a->ui->now/500000000ull;
    if(phase!=a->text_blink_phase && a->s.prefs.blink) {
        struct du_rect b=telnet_grid_box(a);
        for(int y=0;y<SCREEN_ROWS;y++) {
            int source=y-a->s.scroll_back;
            const struct screen_cell *cells=source>=0 ? a->s.screen.cells[source] : screen_history_row(&a->s.screen,(unsigned)(-source-1));
            if(cells)for(int x=0;x<SCREEN_COLS;x++)if(cells[x].attr&SCREEN_BLINK)
                du_invalidate(a->ui,(struct du_rect){b.x+x*a->font.cell_w,b.y+y*a->font.cell_h,a->font.cell_w,a->font.cell_h});
        }
    }
    a->text_blink_phase=phase;
    if (state != a->s.state && a->s.state == TELNET_ONLINE && a->prefs_path[0]) (void)telnet_prefs_save(&a->s.prefs, a->prefs_path);   /* the recent list */
    if (a->s.received != before_rx && a->sel.active) screen_select_clear(&a->sel);   /* new output moves the lines under the selection */
    if (a->s.received + a->s.sent != before || state != a->s.state) du_invalidate(a->ui, telnet_grid_box(a));
    sync_menu(a); status(a);
}
static void connect_dialog(struct telnet_app *a)
{
    static const char *buttons[2]; buttons[0] = _("Connect"); buttons[1] = _("Cancel");
    du_form_dialog(a->ui, TV_D_CONNECT, _("Connect"), "", 360, 190, buttons, 2, 1);
    static const char *const ports[5] = {"telnet", "daytime", "echo", "qotd", "chargen"}, *const types[3] = {"vt100", "ansi", "vt52"};   /* l10n-ignore: service and terminal names */
    for (int i = 0; i < 5; i++) a->port_items[i] = (struct du_item){.text = {ports[i]}};
    for (int i = 0; i < 3; i++) a->term_items[i] = (struct du_item){.text = {types[i]}};
    char host[128] = "", type[16] = "vt100"; unsigned port = 23;
    (void)telnet_parse_recent(a->s.prefs.recent[0], host, sizeof(host), &port, type, sizeof(type));
    du_property_control(a->ui, 4, DU_LABEL, 0, (struct du_rect){16, 36, 100, 20}, _("&Host Name:"));
    du_property_control(a->ui, 5, DU_EDIT, 501, (struct du_rect){120, 32, 220, 24}, host);
    du_property_control(a->ui, 6, DU_LABEL, 0, (struct du_rect){16, 70, 100, 20}, _("&Port:"));
    struct du_widget *w = du_property_control(a->ui, 7, DU_COMBO, 502, (struct du_rect){120, 66, 220, 24}, "");
    w->items = a->port_items; w->count = 5; w->editable = 1; w->value = -1;
    char port_text[16]; snprintf(port_text, sizeof(port_text), "%u", port);
    du_set_text(w, port == 23 ? "telnet" : port_text);
    du_property_control(a->ui, 8, DU_LABEL, 0, (struct du_rect){16, 104, 100, 20}, _("&TermType:"));
    w = du_property_control(a->ui, 9, DU_COMBO, 503, (struct du_rect){120, 100, 220, 24}, "");
    w->items = a->term_items; w->count = 3; w->value = !strcmp(type, "ansi") ? 1 : !strcmp(type, "vt52") ? 2 : 0;
    a->ui->dialog.focus = 5;
}
static void prefs_dialog(struct telnet_app *a)
{
    static const char *buttons[2]; buttons[0] = "OK"; buttons[1] = _("Cancel");
    const struct telnet_prefs *p = &a->s.prefs;
    du_form_dialog(a->ui, TV_D_PREFS, _("Terminal Preferences"), _("Terminal Options"), 400, 250, buttons, 2, 1);
    du_property_control(a->ui, 4, DU_CHECKBOX, 510, (struct du_rect){20, 40, 170, 22}, _("&Local Echo"))->value = p->local_echo;
    du_property_control(a->ui, 5, DU_CHECKBOX, 511, (struct du_rect){20, 64, 170, 22}, _("&Blinking Text"))->value = p->blink;
    du_property_control(a->ui, 6, DU_CHECKBOX, 512, (struct du_rect){20, 88, 170, 22}, _("Bloc&k Cursor"))->value = p->block_cursor;
    du_property_control(a->ui, 7, DU_CHECKBOX, 513, (struct du_rect){20, 112, 170, 22}, _("&VT100 Arrows"))->value = p->vt100_arrows;
    du_property_control(a->ui, 8, DU_LABEL, 0, (struct du_rect){20, 148, 100, 20}, _("Buffer &Size:"));
    char size[8]; snprintf(size, sizeof(size), "%d", p->buffer);
    du_property_control(a->ui, 9, DU_EDIT, 514, (struct du_rect){124, 144, 60, 24}, size);
    du_property_control(a->ui, 10, DU_GROUP, 0, (struct du_rect){210, 36, 170, 84}, _("Emulation"));
    struct du_widget *r = du_property_control(a->ui, 11, DU_RADIO, 515, (struct du_rect){222, 60, 150, 22}, _("VT-&52")); r->total = 7; r->value = p->emulation == SCREEN_VT52;
    r = du_property_control(a->ui, 12, DU_RADIO, 516, (struct du_rect){222, 86, 150, 22}, _("VT-100/&ANSI")); r->total = 7; r->value = p->emulation != SCREEN_VT52;
    du_property_control(a->ui, 13, DU_LABEL, 0, (struct du_rect){20, 178, 360, 20}, "");
    /* Windows 98 Telnet: Fonts... and Background Color... beside the emulation choice. */
    du_property_control(a->ui, 14, DU_BUTTON, TV_P_FONTS, (struct du_rect){210, 126, 170, 24}, _("&Fonts..."));
    du_property_control(a->ui, 15, DU_BUTTON, TV_P_BACKGROUND, (struct du_rect){210, 154, 170, 24}, _("Back&ground Color..."));
    a->pending = *p;
}
static void font_sample(struct du_canvas *c, struct du_rect box, const struct du_font_choice *choice, void *ctx)
{
    struct telnet_app *a = ctx; struct telnet_font *f = &a->probe;   /* the catalog is too large for the stack */
    telnet_font_init(f); memcpy(f->faces, a->font.faces, sizeof(f->faces)); f->count = a->font.count;
    if (telnet_font_apply(f, choice->family, choice->points, choice->style)) { du_text(c, box.x, box.y, _("Style unavailable"), DU_GRAY); return; }
    struct du_rect old = c->clip; c->clip = du_intersection(old, box);
    du_fill(c, box, a->pending.background);
    static const char sample[] = "AaBbYyZz";
    for (int i = 0; sample[i]; i++) telnet_font_draw(f, c, box.x + 4 + i * f->cell_w, box.y + (box.h - f->cell_h) / 2, (unsigned char)sample[i], choice->color);
    c->clip = old; telnet_font_close(f);
}
static int font_supported(void *ctx, const char *family, unsigned style) { return telnet_font_supported(&((struct telnet_app *)ctx)->font, family, style); }
static void font_result(struct du_ui *u, int index, const char *text, void *ctx)
{
    struct telnet_app *a = ctx; struct du_font_choice c; (void)u;
    if (index != 0 || du_font_parse(text, &c)) return;
    struct telnet_font *probe = &a->probe; telnet_font_init(probe); memcpy(probe->faces, a->font.faces, sizeof(probe->faces)); probe->count = a->font.count;
    int e = telnet_font_apply(probe, c.family, c.points, c.style & 3u); telnet_font_close(probe);
    if (e) return;
    snprintf(a->pending.font, sizeof(a->pending.font), "%s", strcasecmp(c.family, TELNET_FONT_DEFAULT) ? c.family : "");
    a->pending.font_points = c.points; a->pending.font_style = c.style & 3u; a->pending.text_color = c.color & 0xffffffu;
}
static void color_result(struct du_ui *u, int index, const char *text, void *ctx)
{
    struct telnet_app *a = ctx; uint32_t rgb; (void)u;
    if (index == 0 && !du_color_parse(text, &rgb)) a->pending.background = rgb & 0xffffffu;
}
static void prefs_changed(struct du_ui *u, const struct du_event *e, void *ctx)
{
    struct telnet_app *a = ctx;
    if (e->type != DU_EV_ACTIVATE) return;
    if (e->id == TV_P_FONTS) {
        const char *families[TELNET_FONT_FACES + 1]; unsigned n = telnet_font_families(&a->font, families, TELNET_FONT_FACES + 1);
        struct du_font_choice c = {.points = a->pending.font_points, .style = a->pending.font_style, .color = a->pending.text_color};
        snprintf(c.family, sizeof(c.family), "%s", a->pending.font[0] ? a->pending.font : TELNET_FONT_DEFAULT);
        /* ChooseFont with CF_FIXEDPITCHONLY and CF_EFFECTS: fixed faces, size, style and the text colour. */
        if (du_font_dialog(u, TV_D_FONT, &c, families, n, n > 1 ? 0 : DU_FONT_FIXED_CELL, font_sample, a)) return;
        du_font_size_limits(u, TELNET_FONT_MIN_POINTS, TELNET_FONT_MAX_POINTS);
        du_font_support(u, font_supported, a);
        u->dialog.on_result = font_result; u->dialog.result_ctx = a;
    } else if (e->id == TV_P_BACKGROUND) {
        if (du_color_dialog(u, TV_D_COLOR, a->pending.background, a->custom_colors, 0)) return;
        u->dialog.on_result = color_result; u->dialog.result_ctx = a;
    }
}
static int prefs_accept(struct du_ui *ui, int button, void *ctx)
{
    struct telnet_app *a = ctx; if (button == 1) return 0;
    struct du_dialog *d = &ui->dialog; char *end; long size = strtol(d->items[9].text, &end, 10);
    if (*end || size < 25 || size > 399) { du_set_text(&d->items[13], _("Buffer size must be between 25 and 399 lines.")); return 1; }
    struct telnet_prefs *p = &a->s.prefs;
    p->local_echo = d->items[4].value; p->blink = d->items[5].value; p->block_cursor = d->items[6].value; p->vt100_arrows = d->items[7].value;
    p->buffer = (int)size; p->emulation = d->items[11].value ? SCREEN_VT52 : SCREEN_VT100;
    snprintf(p->font, sizeof(p->font), "%s", a->pending.font); p->font_points = a->pending.font_points; p->font_style = a->pending.font_style;
    p->text_color = a->pending.text_color; p->background = a->pending.background;
    if (a->s.state == TELNET_ONLINE) a->s.screen.ansi = p->emulation;
    telnet_apply_prefs(&a->s);
    telnet_use_font(a); clear_selection(a); telnet_layout(ui, a);
    {   struct du_rect g = telnet_grid_box(a);
        if (g.x + g.w > ui->canvas.width || g.y + g.h > ui->canvas.height - 20)
            snprintf(a->s.message, sizeof(a->s.message), "%s", _("Enlarge the window to show the whole terminal.")); }
    if (a->prefs_path[0]) (void)telnet_prefs_save(p, a->prefs_path);
    return 0;
}
static int connect_accept(struct du_ui *ui, int button, void *ctx)
{
    struct telnet_app *a = ctx; if (button == 1) return 0;
    struct du_dialog *d = &ui->dialog; unsigned port = telnet_port_number(d->items[7].text);
    static const char *const types[3] = {"vt100", "ansi", "vt52"};   /* l10n-ignore */
    int type = d->items[9].value < 0 || d->items[9].value > 2 ? 0 : d->items[9].value;
    if (!port) { du_message(ui, TV_D_INFO, _("Telnet"), _("Type a port number or a service name (telnet, daytime, echo, qotd, chargen)."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0); return 1; }
    int e = telnet_connect(&a->s, d->items[5].text, port, types[type]);
    if (e) { snprintf(a->s.message, sizeof(a->s.message), "%s", e == -EINVAL ? _("Type a host name.") : ciuki_strerror(-e)); return e == -EINVAL; }
    return 0;
}
void telnet_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct telnet_app *a = user; struct telnet_session *s = &a->s;
    switch (e->type) {
    case DU_EV_TICK: if (e->id == TV_TIMER) telnet_tick(a); return;
    case DU_EV_POINTER:
        if (e->id == TV_CANVAS && terminal_select_pointer(&a->sel, &s->screen, s->scroll_back, telnet_grid_box(a), a->font.cell_w, a->font.cell_h, e)) {
            sync_menu(a); du_invalidate(u, telnet_grid_box(a)); return;
        }
        if (e->id == TV_CANVAS && e->index == DU_POINTER_WHEEL) {
            s->scroll_back += e->x * 3; if (s->scroll_back < 0) s->scroll_back = 0;
            if (s->scroll_back > (int)s->screen.history_count) s->scroll_back = (int)s->screen.history_count;
            du_invalidate(u, telnet_grid_box(a));
        }
        return;
    case DU_EV_KEY:
        if (e->key == DU_KEY_PGUP || e->key == DU_KEY_PGDN) {
            s->scroll_back += e->key == DU_KEY_PGUP ? SCREEN_ROWS / 2 : -SCREEN_ROWS / 2;
            if (s->scroll_back < 0) s->scroll_back = 0;
            if (s->scroll_back > (int)s->screen.history_count) s->scroll_back = (int)s->screen.history_count;
            du_invalidate(u, telnet_grid_box(a)); return;
        }
        if (telnet_key(s, e->key, e->ch, u->modifiers)) { telnet_tick(a); du_invalidate(u, telnet_grid_box(a)); }
        return;
    case DU_EV_DIALOG:
        if (e->index != 0) return;
        if (e->id == TV_D_LOG && e->text) { int r = telnet_log_start(s, e->text); if (r) snprintf(s->message, sizeof(s->message), _("The log file could not be opened: %s"), ciuki_strerror(-r)); }
        sync_menu(a); status(a); return;
    case DU_EV_ACTIVATE:
        s->message[0] = 0;
        switch (e->id) {
        case TV_CONNECT: connect_dialog(a); u->dialog.accept = connect_accept; u->dialog.accept_ctx = a; break;
        case TV_RECENT0: case TV_RECENT1: case TV_RECENT2: case TV_RECENT3: {
            char host[128], type[16]; unsigned port;
            if (!telnet_parse_recent(s->prefs.recent[e->id - TV_RECENT0], host, sizeof(host), &port, type, sizeof(type))) {
                int r = telnet_connect(s, host, port, type); if (r) snprintf(s->message, sizeof(s->message), "%s", ciuki_strerror(-r)); }
            break; }
        case TV_DISCONNECT: telnet_disconnect(s); break;
        case TV_EXIT: if (a->quit) a->quit(a->host); break;
        case TV_COPY: if (terminal_select_copy(&s->screen, &a->sel)) snprintf(s->message, sizeof(s->message), "%s", _("Select the text to copy first.")); break;
        case TV_SELECT_ALL: screen_select_all(&a->sel, &s->screen); break;
        case TV_PASTE: { const char *text = du_clipboard_get(); if (text) telnet_send_text(s, text, strlen(text)); break; }
        case TV_LOG_START:
            if (du_file_dialog(u, TV_D_LOG, 1, _("Open Log File"), a->documents, "telnet.log", du_posix_lister, NULL)) snprintf(s->message, sizeof(s->message), "%s", _("Not enough memory."));   /* l10n-ignore: default file name */
            break;
        case TV_LOG_STOP: telnet_log_stop(s); break;
        case TV_PREFERENCES: prefs_dialog(a); u->dialog.accept = prefs_accept; u->dialog.accept_ctx = a; u->dialog.changed = prefs_changed; u->dialog.sheet_ctx = a; break;
        case TV_HELP: if (du_help(u, NULL)) du_message(u, TV_D_INFO, _("Telnet"), _("CiukiOS Help could not be opened."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0); break;
        case TV_ABOUT: if (du_about(u, _("Telnet"), _("VT100/ANSI and VT52 emulation, logging.\nPer-user preferences. Code: MIT."))) du_message(u, TV_D_INFO, _("About Telnet"), _("CiukiOS Telnet - Classic computing, one woof at a time.\nVT100/ANSI and VT52 emulation, logging and per-user preferences. Code: MIT."), DU_DLG_ICON_INFO, NULL, 0, 0, 0); break;
        default: return;
        }
        sync_menu(a); status(a); du_invalidate(u, telnet_grid_box(a));
        return;
    default: return;
    }
}

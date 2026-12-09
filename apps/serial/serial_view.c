/* SPDX-License-Identifier: MIT
 * Serial Terminal window: the 80x24 grid, the Call, Transfer and View menus,
 * the Properties dialog and the status bar. */
#include "serial.h"
#include "l10n.h"
#include "terminal_select.h"
#include "../libdeskui/internal.h"
#include "../desktop/profile.h" /* sec-user-04: My Documents is per user */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CELL_W 7
#define CELL_H 16
#define GRID_X 4
#define GRID_Y 24
#define PUMP_NS 20000000ull

static struct du_rect grid_box(void) { return (struct du_rect){GRID_X, GRID_Y, SCREEN_COLS * CELL_W, SCREEN_ROWS * CELL_H}; }
static void status(struct serial_app *a)
{
    char text[256]; serial_status_line(&a->term, text, sizeof(text));
    struct du_widget *w = du_get(a->ui, SV_STATUS);
    if (strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(a->ui, w->box); }
}
static void sync_menu(struct serial_app *a)
{
    const struct serial_term *t = &a->term; int busy = t->xm_active || t->text != NULL || (t->call && t->call!=SERIAL_CALL_ONLINE);
    a->call_items[0].flags = t->connected || t->call ? DU_ITEM_DISABLED : 0;
    a->call_items[1].flags = t->connected || t->call ? 0 : DU_ITEM_DISABLED;   /* Disconnect also cancels a call being set up */
    a->call_items[2].flags = t->call ? DU_ITEM_DISABLED : 0;
    a->call_items[5].flags = a->call_items[6].flags = t->call || busy ? DU_ITEM_DISABLED : 0;
    for (int i = 0; i < 3; i++) a->transfer_items[i].flags = t->connected && !busy ? 0 : DU_ITEM_DISABLED;
    a->transfer_items[3].flags = t->connected && !t->xm_active && !t->text ? 0 : DU_ITEM_DISABLED;
    a->transfer_items[4].flags = a->transfer_items[5].flags = a->transfer_items[3].flags;
    a->transfer_items[3].flags = (a->transfer_items[3].flags & DU_ITEM_DISABLED) | (t->capture ? DU_ITEM_CHECKED : 0);
    for (int i=8;i<18;i++) a->transfer_items[i].flags=t->connected && !busy ? 0 : DU_ITEM_DISABLED;
    a->transfer_items[7].flags = t->xm_active ? 0 : DU_ITEM_DISABLED;
    a->transfer_items[5].flags = (t->connected || t->print_capture ? 0 : DU_ITEM_DISABLED) | (t->print_capture ? DU_ITEM_CHECKED : 0);   /* Capture to Printer */
    a->edit_items[0].flags = a->sel.active ? 0 : DU_ITEM_DISABLED;   /* Copy needs a selection */
    a->edit_items[1].flags = t->connected ? 0 : DU_ITEM_DISABLED;     /* Paste sends to the port */
    a->view_items[0].flags = t->local_echo ? DU_ITEM_CHECKED : 0; a->view_items[1].flags = t->ansi ? DU_ITEM_CHECKED : 0;
    a->view_items[2].flags = t->send_lf ? DU_ITEM_CHECKED : 0; a->view_items[3].flags = t->receive_lf ? DU_ITEM_CHECKED : 0;
    a->view_items[5].flags = t->connected ? (t->outputs & SERIAL_DTR ? DU_ITEM_CHECKED : 0) : DU_ITEM_DISABLED;
    a->view_items[6].flags = t->connected && !(t->outputs & SERIAL_RTS_CTS) ? (t->outputs & SERIAL_RTS ? DU_ITEM_CHECKED : 0) : DU_ITEM_DISABLED;
    a->view_items[7].flags = t->outputs & SERIAL_RTS_CTS ? DU_ITEM_CHECKED : 0;
    a->view_items[8].flags = t->auto_zmodem ? DU_ITEM_CHECKED : 0;
}
static struct du_rect serial_caret(struct du_ui *u,const struct du_widget *w,void *user)
{
    (void)u;struct serial_app *a=user;
    if(w->id!=SV_CANVAS || !(a->term.connected && !a->term.scroll_back && a->term.screen.cursor_visible))return (struct du_rect){0};
    const struct screen *s=&a->term.screen;struct du_rect b=grid_box();
    return (struct du_rect){b.x+s->col*CELL_W,b.y+s->row*CELL_H+13,CELL_W,2};
}
void serial_paint(struct du_ui *u, void *user)
{
    struct serial_app *a = user; struct du_canvas c = u->canvas; struct du_rect box = grid_box();
    /* fx-resize: the terminal view fills what the window gives it (the canvas widget grows); the cells stay at the
     * grid's place. At the default size the canvas is the grid. */
    const struct du_widget *view = du_get(u, SV_CANVAS);
    struct du_rect pane = view ? view->box : box;
    c.clip = du_intersection(c.clip, pane);
    du_fill(&c, pane, 0x000000u);
    const struct screen *s = &a->term.screen; int back = a->term.scroll_back;
    for (int y = 0; y < SCREEN_ROWS; y++) {
        int source = y - back;                    /* negative: scrolled-off lines above the live screen */
        const struct screen_cell *cells = source >= 0 ? s->cells[source] : screen_history_row(s, (unsigned)(-source - 1));
        if (!cells) continue;
        for (int x = 0; x < SCREEN_COLS; x++) {
            uint8_t ch = cells[x].ch, attr = cells[x].attr;
            uint32_t ink, paper;
            screen_cell_colors(&cells[x], attr & SCREEN_BOLD ? 0xffffffu : 0xc0c0c0u, 0, &ink, &paper);
            if (a->sel.active && screen_selected(&a->sel, screen_view_line(s, back, y), (unsigned)x)) { paper = 0x000080u; ink = 0xffffffu; }
            if (ch == ' ' && !paper && !(attr & SCREEN_UNDERLINE)) continue;
            struct du_rect cell = {box.x + x * CELL_W, box.y + y * CELL_H, CELL_W, CELL_H};
            if (paper) du_fill(&c, cell, paper);
            char letter[2] = {(char)ch, 0};
            if (ch != ' ') du_text_font(&c, DESK_FONT_MONO, cell.x, cell.y + 2, letter, ink);
            if (attr & SCREEN_UNDERLINE) du_fill(&c, (struct du_rect){cell.x, cell.y + CELL_H - 2, CELL_W, 1}, ink);
        }
    }
    if(u->input_caret_on)du_fill(&c,du_active_text_caret(u),0xc0c0c0u);
}
static void translate_items(struct du_menu_item *items, unsigned count, const char *context)
{
    for (unsigned i = 0; i < count; i++) if (items[i].label && items[i].label[0]) items[i].label = C_(context, items[i].label);
}
static const struct du_menu_item file_template[] = {
    {NC_("menu:serial-file", "&New"), SV_NEW, 0, 0, 0}, {NC_("menu:serial-file", "&Open..."), SV_OPEN, 0, 0, 0},
    {NC_("menu:serial-file", "&Save"), SV_SAVE, 0, 0, 0}, {NC_("menu:serial-file", "Save &As..."), SV_SAVE_AS, 0, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:serial-file", "Page Set&up..."), SV_PAGE_SETUP, 0, 0, 0}, {NC_("menu:serial-file", "&Print..."), SV_PRINT, 0x19, DU_CTRL, 0} };
static const struct du_menu_item edit_template[] = {
    {NC_("menu:serial-edit", "&Copy"), SV_COPY, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-edit", "&Paste"), SV_PASTE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-edit", "Select &All"), SV_SELECT_ALL, 0, 0, 0} };
static const struct du_menu_item call_template[] = {
    {NC_("menu:serial-call", "&Connect"), SV_CONNECT, 0, 0, 0}, {NC_("menu:serial-call", "&Disconnect"), SV_DISCONNECT, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-call", "&Properties..."), SV_PROPERTIES, 0, 0, 0},
    {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:serial-call", "E&xit"), SV_EXIT, DU_KEY_F4, DU_ALT, 0},
    {NC_("menu:serial-call", "D&ial..."),SV_DIAL,0,0,0},{NC_("menu:serial-call", "&Answer Call"),SV_ANSWER,0,0,0} };
static const struct du_menu_item transfer_template[] = {
    {NC_("menu:serial-transfer", "Send &Text File..."), SV_SEND_TEXT, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-transfer", "Send File (&XMODEM)..."), SV_XM_SEND, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-transfer", "Send File (XMODEM-&1K)..."), SV_XM_SEND_1K, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-transfer", "&Capture Text..."), SV_CAPTURE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-transfer", "&Receive File (XMODEM)..."), SV_XM_RECEIVE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-transfer", "Capture to &Printer"), SV_CAPTURE_PRINTER, 0, 0, DU_ITEM_DISABLED},   /* fx-gap61 axr2: Windows 98 HyperTerminal's Capture to Printer */
    {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:serial-transfer", "Ca&ncel Transfer"), SV_XM_CANCEL, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-transfer", "Send File (YMODEM)..."), SV_YM_SEND, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-transfer", "Receive File (YMODEM)..."), SV_YM_RECEIVE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-transfer", "Send File (YMODEM-G)..."), SV_YG_SEND, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-transfer", "Receive File (YMODEM-G)..."), SV_YG_RECEIVE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-transfer", "Send File (ZMODEM)..."), SV_ZM_SEND, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-transfer", "Receive File (ZMODEM)..."), SV_ZM_RECEIVE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-transfer", "Send File (ZMODEM with Crash Recovery)..."), SV_ZC_SEND, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-transfer", "Receive File (ZMODEM with Crash Recovery)..."), SV_ZC_RECEIVE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:serial-transfer", "Send File (Kermit)..."), SV_KERMIT_SEND, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-transfer", "Receive File (Kermit)..."), SV_KERMIT_RECEIVE, 0, 0, DU_ITEM_DISABLED} };
static const struct du_menu_item view_template[] = {
    {NC_("menu:serial-view", "&Local echo"), SV_ECHO, 0, 0, 0}, {NC_("menu:serial-view", "&ANSI terminal"), SV_ANSI, 0, 0, DU_ITEM_CHECKED}, {NC_("menu:serial-view", "Send line &feed with return"), SV_SEND_LF, 0, 0, 0},
    {NC_("menu:serial-view", "Add line feed to &incoming returns"), SV_RECEIVE_LF, 0, 0, 0}, {NC_("menu:serial-view", "&Clear screen"), SV_CLEAR, 0, 0, 0}, {NC_("menu:serial-view", "&DTR"), SV_DTR, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-view", "&RTS"), SV_RTS, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:serial-view", "CTS/RTS flo&w control"), SV_FLOW, 0, 0, 0}, {NC_("menu:serial-view", "Automatic &ZMODEM Receive..."), SV_AUTO_ZMODEM, 0, 0, 0} };
static const struct du_menu_item help_template[] = { {NC_("menu:serial-help", "&Help Topics"), SV_HELP, DU_KEY_F1, 0, 0}, {NC_("menu:serial-help", "&About Serial Terminal"), SV_ABOUT, 0, 0, 0} };

int serial_open_profile(struct serial_app *a, const char *path)
{
    int r = serial_profile_load(&a->term, path);
    if (r) return r;
    snprintf(a->profile_path, sizeof(a->profile_path), "%s", path);
    return a->term.phone[0] ? serial_dial(&a->term,a->term.phone) : serial_connect(&a->term);
}
void serial_attach(struct serial_app *a, struct du_ui *u)
{
    a->ui = u; u->event = serial_event; u->user = a; u->paint = serial_paint; u->text_caret=serial_caret;
    memcpy(a->file_items, file_template, sizeof(file_template));
    memcpy(a->edit_items, edit_template, sizeof(edit_template));
    memcpy(a->call_items, call_template, sizeof(call_template)); memcpy(a->transfer_items, transfer_template, sizeof(transfer_template));
    memcpy(a->view_items, view_template, sizeof(view_template)); memcpy(a->help_items, help_template, sizeof(help_template));
    translate_items(a->file_items, 7, "menu:serial-file"); translate_items(a->edit_items, 3, "menu:serial-edit"); translate_items(a->call_items, 7, "menu:serial-call");
    translate_items(a->transfer_items, 18, "menu:serial-transfer"); translate_items(a->view_items, 9, "menu:serial-view");
    translate_items(a->help_items, 2, "menu:serial-help");
    a->menus[0] = (struct du_menu){C_("menu:serial-bar", "&Call"), a->call_items, 7}; a->menus[1] = (struct du_menu){C_("menu:serial-bar", "&Transfer"), a->transfer_items, 18};
    a->menus[2] = (struct du_menu){C_("menu:serial-bar", "&View"), a->view_items, 9}; a->menus[3] = (struct du_menu){C_("menu:serial-bar", "&Help"), a->help_items, 2};
    memmove(a->menus + 2, a->menus, 4 * sizeof(*a->menus));
    a->menus[0] = (struct du_menu){C_("menu:serial-bar", "&File"), a->file_items, 7};
    a->menus[1] = (struct du_menu){C_("menu:serial-bar", "&Edit"), a->edit_items, 3};
    u->menus = a->menus; u->menu_count = 6;
    struct du_widget *view = du_add(u, DU_CANVAS, SV_CANVAS, grid_box(), "");
    view->accepts_tab = 1;
    /* fx-resize: HyperTerminal is a resizable window whose emulator keeps its 80 x 24 cells: a larger window grows
     * the terminal view (black, the cells at its top left) and keeps the status bar along the new bottom edge, with
     * its size grip. */
    view->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_GROW_Y;
    du_add(u, DU_STATUS, SV_STATUS, (struct du_rect){0, u->canvas.height - 20, u->canvas.width, 20}, "")->anchors = DU_ANCHOR_GROW_X | DU_ANCHOR_BOTTOM;
    if (!a->folder) a->folder = profile_home();
    a->printing.root = a->term.print_root;
    sync_menu(a); status(a); du_focus(u, SV_CANVAS); u->dirty = 1;
}
void serial_destroy(struct serial_app *a) { cp_ui_destroy(&a->printing); }
void serial_tick(struct serial_app *a, unsigned elapsed_ms)
{
    cp_ui_poll(&a->printing, a->ui);
    struct serial_term *t = &a->term; uint64_t before = t->received + t->transmitted, rx = t->received; unsigned bells = t->screen.bells;
    int had_transfer = t->xm_active || t->text != NULL;
    int old_col=t->screen.col,old_row=t->screen.row;
    serial_pump(t, elapsed_ms);
    if(old_col!=t->screen.col || old_row!=t->screen.row)du_caret_restart(a->ui);
    if (bells != t->screen.bells && a->ui->sound) a->ui->sound(a->ui->sound_ctx, du_message_sound(DU_DLG_ICON_INFO));
    if (t->received + t->transmitted != before || had_transfer || bells != t->screen.bells) {
        if (a->sel.active && t->received != rx) screen_select_clear(&a->sel);   /* new output moves the lines under the selection */
        du_invalidate(a->ui, grid_box());
    }
    sync_menu(a);
    status(a);
}
static void properties(struct serial_app *a)
{
    char value[3][16]; struct serial_line *l = &a->term.line;
    snprintf(value[0], sizeof(value[0]), "%u", a->term.port); snprintf(value[1], sizeof(value[1]), "%u", l->baud); serial_format_text(l, value[2], sizeof(value[2]));
    const char *const buttons[] = {"OK", _("Cancel")};
    du_message(a->ui, SV_D_PROPS, _("Connection Properties"), "", 0, buttons, 2, 0, 1);
    struct du_dialog *d = &a->ui->dialog; int w = 360, h = 190;
    du_dialog_place(a->ui, w, h);   /* fx-owned-dialogs-2: centred in the window, or its own owned window */
    d->items[0].box = (struct du_rect){d->box.x + w - 174, d->box.y + h - 34, 75, 23};
    d->items[1].box = (struct du_rect){d->box.x + w - 93, d->box.y + h - 34, 75, 23};
    static const char *const names[3] = {N_("&Port (COM 1-8):"), N_("&Bits per second:"), N_("&Format (8N1, 7E1...):")};
    for (unsigned i = 0; i < 3; i++) {
        struct du_widget *label = &d->items[2 + i * 2], *edit = &d->items[3 + i * 2];
        memset(label, 0, sizeof(*label)); label->kind = DU_LABEL; label->id = -8000 - (int)(2 + i * 2); label->total = 1;
        label->box = (struct du_rect){d->box.x + 14, d->box.y + 36 + (int)i * 34, 160, 22}; du_set_text(label, _(names[i]));
        memset(edit, 0, sizeof(*edit)); edit->kind = DU_EDIT; edit->id = -8000 - (int)(3 + i * 2); edit->total = 1;
        edit->box = (struct du_rect){d->box.x + 184, d->box.y + 34 + (int)i * 34, 100, 22}; du_set_text(edit, value[i]);
    }
    d->count = 8; d->focus = 3;
}
static int apply_properties(struct serial_app *a)
{
    struct du_dialog *d = &a->ui->dialog; char *end;
    long port = strtol(d->items[3].text, &end, 10); if (*end || port < 1 || port > SERIAL_PORTS) return -EINVAL;
    long baud = strtol(d->items[5].text, &end, 10); if (*end || baud < 0 || !serial_baud_valid((unsigned)baud)) return -EINVAL;
    struct serial_line line = {(unsigned)baud, 8, 0, 1};
    if (serial_parse_format(d->items[7].text, &line)) return -EINVAL;
    int r = serial_set_line(&a->term, &line);
    if (!r && (unsigned)port != a->term.port) r = serial_set_port(&a->term, (unsigned)port);
    return r;
}
static void file_dialog(struct serial_app *a, int id, int save, const char *title, const char *name)
{
    if (du_file_dialog(a->ui, id, save, title, a->folder, name, du_posix_lister, NULL)) du_message(a->ui, SV_D_INFO, _("Serial Terminal"), _("Not enough memory."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
}
static void report(struct serial_app *a, int r)
{
    if (!r) return;
    if (!a->term.message[0]) snprintf(a->term.message, sizeof(a->term.message), "%s", ciuki_strerror(-r));   /* the model already explained a connection failure */
    du_message(a->ui, SV_D_INFO, _("Serial Terminal"), a->term.message, DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
}
void serial_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct serial_app *a = user; struct serial_term *t = &a->term;
    switch (e->type) {
    case DU_EV_TICK: if (e->id == SV_TIMER) serial_tick(a, 20); return;
    case DU_EV_POINTER:
        if (e->id == SV_CANVAS && terminal_select_pointer(&a->sel, &t->screen, t->scroll_back, grid_box(), CELL_W, CELL_H, e)) { sync_menu(a); du_invalidate(u, grid_box()); }
        return;
    case DU_EV_KEY:
        if (e->key == DU_KEY_PGUP || e->key == DU_KEY_PGDN) {
            t->scroll_back += e->key == DU_KEY_PGUP ? SCREEN_ROWS / 2 : -SCREEN_ROWS / 2;
            if (t->scroll_back < 0) t->scroll_back = 0;
            if (t->scroll_back > (int)t->screen.history_count) t->scroll_back = (int)t->screen.history_count;
            du_invalidate(u, grid_box()); return;
        }
        if (!t->connected) return;
        if (serial_key(t, e->key, e->ch, u->modifiers)) { serial_tick(a, 0); du_invalidate(u, grid_box()); }
        return;
    case DU_EV_DIALOG:
        if (cp_ui_event(&a->printing, u, e)) return;   /* Print and Page Setup are libprint's */
        if (e->index != 0) { a->xm_kind = 0; return; }
        t->message[0] = 0;
        if (e->id == SV_D_PROPS) { int r = apply_properties(a); if (r) { report(a, r == -EINVAL ? -EINVAL : r); } sync_menu(a); status(a); return; }
        if (e->id == SV_D_PHONE && e->text) report(a,serial_dial(t,e->text));
        if (e->id==SV_D_AUTO_FOLDER && e->text && strlen(e->text)<sizeof(t->receive_folder)) {
            strcpy(t->receive_folder,e->text);t->auto_zmodem=1;t->zdetect_used=0;
        }
        if ((e->id == SV_D_OPEN || e->id == SV_D_SAVE) && e->text) {
            int r = e->id == SV_D_OPEN ? serial_open_profile(a, e->text) : serial_profile_save(t, e->text);
            if (!r) snprintf(a->profile_path, sizeof(a->profile_path), "%s", e->text);
            report(a, r);
        }
        else if (e->id == SV_D_TEXT && e->text) report(a, serial_send_text_file(t, e->text));
        else if (e->id == SV_D_CAPTURE && e->text) report(a, serial_capture_start(t, e->text));
        else if (e->id==SV_D_RECEIVE_FOLDER && e->text && a->xm_kind>=10)
            report(a,serial_receive_files(t,e->text,a->xm_kind-10));
        else if (e->id==SV_D_SEND && e->text && a->xm_kind>=10 && a->selection.count>1) {
            const char *names=a->selected_files+strlen(a->selected_files)+1;
            const char *pointers[32];unsigned count=a->selection.count;int r=0;
            char (*paths)[512]=count<=32 ? calloc(count,sizeof(*paths)) : NULL;
            if (count>32)r=-E2BIG;else if(!paths)r=-ENOMEM;
            for (unsigned i=0;!r && i<count;i++) {
                if (snprintf(paths[i],sizeof(paths[i]),"%s/%s",a->selected_files,names)>=(int)sizeof(paths[i]))r=-ENAMETOOLONG;
                pointers[i]=paths[i];names+=strlen(names)+1;
            }
            report(a,r ? r : serial_send_files(t,pointers,count,a->xm_kind-10));
            free(paths);
        }
        else if ((e->id == SV_D_SEND || e->id == SV_D_RECEIVE) && e->text && a->xm_kind >= 10)
            report(a, serial_transfer_start(t,e->text,a->xm_kind-10,e->id==SV_D_SEND));
        else if (e->id == SV_D_SEND && e->text) report(a, serial_xmodem_send(t, e->text, a->xm_kind == 2));
        else if (e->id == SV_D_RECEIVE && e->text) report(a, serial_xmodem_receive(t, e->text, 1));
        sync_menu(a); status(a); return;
    case DU_EV_ACTIVATE:
        t->message[0] = 0;
        switch (e->id) {
        case SV_NEW: serial_profile_new(t); a->profile_path[0] = 0; break;
        case SV_OPEN: file_dialog(a, SV_D_OPEN, 0, _("Open Connection"), ""); break;
        case SV_SAVE:
            if (a->profile_path[0]) { report(a, serial_profile_save(t, a->profile_path)); break; }
            /* fall through */
        case SV_SAVE_AS: file_dialog(a, SV_D_SAVE, 1, _("Save Connection As"), "connection.cserial"); break;
        case SV_FLOW: report(a, serial_set_modem(t, t->outputs ^ SERIAL_RTS_CTS)); break;
        case SV_CONNECT: report(a, t->phone[0] ? serial_dial(t,t->phone) : serial_connect(t)); break;
        case SV_DIAL: du_input_box(u,SV_D_PHONE,_("Dial Modem"),_("Phone number: digits, * # comma (pause) and W (wait for dial tone),\nor +country (area) number to use the Dialing Properties."),t->phone); break;
        case SV_ANSWER: report(a,serial_answer(t)); break;
        case SV_DISCONNECT: serial_disconnect(t); break;
        case SV_PROPERTIES: properties(a); break;
        case SV_EXIT: if (a->quit) a->quit(a->host); break;
        case SV_PAGE_SETUP: cp_ui_setup(&a->printing, u); break;
        case SV_PRINT: {
            char *text; size_t from, to, n = serial_session_text(t, &a->sel, &text, &from, &to);
            if (!text) { snprintf(t->message, sizeof(t->message), "%s", _("Not enough memory.")); break; }
            if (!n) snprintf(t->message, sizeof(t->message), "%s", _("There is nothing to print."));
            else {
                char title[64]; snprintf(title, sizeof(title), _("Serial Terminal - COM%u"), t->port);
                cp_ui_text_selection(&a->printing, u, title, text, n, from, to);   /* the Selection radio when the mouse selected text */
            }
            free(text); break;
        }
        case SV_CAPTURE_PRINTER: report(a, t->print_capture ? serial_print_capture_stop(t) : serial_print_capture_start(t)); break;
        case SV_HELP: if (du_help(u, NULL)) du_message(u, SV_D_INFO, _("Serial Terminal"), _("CiukiOS Help could not be opened."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0); break;
        case SV_ZC_SEND: case SV_ZC_RECEIVE: {
            a->xm_kind = 10 + TRANSFER_ZMODEM_CR;
            if (e->id == SV_ZC_SEND) {
                a->selection = (struct du_file_result){.files = a->selected_files, .capacity = sizeof(a->selected_files)};
                struct du_file_options o = {.flags = DU_FILE_ALLOW_MULTIPLE | DU_FILE_FILE_MUST_EXIST, .title = _("Send Files"), .folder = a->folder, .name = "", .lister = du_posix_lister, .result = &a->selection};
                report(a, du_file_open(u, SV_D_SEND, &o));
            } else {
                struct du_folder_options o = {.title = _("Receive Files"), .prompt = _("Choose the destination folder. A file that was only partly received is continued where it stopped."), .initial = a->folder, .lister = du_posix_lister};
                report(a, du_folder_dialog(u, SV_D_RECEIVE_FOLDER, &o));
            }
            break;
        }
        case SV_SEND_TEXT: file_dialog(a, SV_D_TEXT, 0, _("Send Text File"), ""); break;
        case SV_AUTO_ZMODEM:
            if (t->auto_zmodem) { t->auto_zmodem=0;t->zdetect_used=0; }
            else {
                struct du_folder_options o={.title=_("Automatic ZMODEM Receive"),.prompt=_("Choose where to save incoming files. Existing files will be kept."),.initial=a->folder,.lister=du_posix_lister};
                report(a,du_folder_dialog(u,SV_D_AUTO_FOLDER,&o));
            }
            break;
        case SV_CAPTURE: if (t->capture) serial_capture_stop(t); else file_dialog(a, SV_D_CAPTURE, 1, "Capture Text", "capture.txt"); break;
        case SV_YM_SEND: case SV_YM_RECEIVE: case SV_ZM_SEND: case SV_ZM_RECEIVE: case SV_KERMIT_SEND: case SV_KERMIT_RECEIVE:
        case SV_YG_SEND: case SV_YG_RECEIVE: {
            int ymodem_g=e->id==SV_YG_SEND || e->id==SV_YG_RECEIVE;
            int sending=ymodem_g ? e->id==SV_YG_SEND : (e->id-SV_YM_SEND)%2==0;
            int protocol=ymodem_g ? TRANSFER_YMODEMG : (e->id-SV_YM_SEND)/2+1;a->xm_kind=10+protocol;
            if (sending) {
                a->selection=(struct du_file_result){.files=a->selected_files,.capacity=sizeof(a->selected_files)};
                struct du_file_options o={.flags=DU_FILE_ALLOW_MULTIPLE|DU_FILE_FILE_MUST_EXIST,.title=_("Send Files"),.folder=a->folder,.name="",.lister=du_posix_lister,.result=&a->selection};
                report(a,du_file_open(u,SV_D_SEND,&o));
            } else {
                struct du_folder_options o={.title=_("Receive Files"),.prompt=_("Choose the destination folder. Existing files will be kept."),.initial=a->folder,.lister=du_posix_lister};
                report(a,du_folder_dialog(u,SV_D_RECEIVE_FOLDER,&o));
            }
            break;
        }
        case SV_XM_SEND: case SV_XM_SEND_1K: a->xm_kind = e->id == SV_XM_SEND ? 1 : 2; file_dialog(a, SV_D_SEND, 0, _("Send File"), ""); break;
        case SV_XM_RECEIVE: a->xm_kind = 3; file_dialog(a, SV_D_RECEIVE, 1, _("Receive File"), "received.bin"); break;
        case SV_XM_CANCEL: serial_xmodem_cancel(t); break;
        case SV_COPY: if (terminal_select_copy(&t->screen, &a->sel)) snprintf(t->message, sizeof(t->message), "%s", _("Select the text to copy first.")); break;
        case SV_SELECT_ALL: screen_select_all(&a->sel, &t->screen); break;
        case SV_PASTE: {   /* typed, one carriage return per line break, as HyperTerminal's Edit > Paste */
            const char *text = du_clipboard_get(); size_t len = text ? strlen(text) : 0; uint8_t *bytes = len ? malloc(len) : NULL; size_t n = 0;
            if (!bytes) break;
            for (size_t i = 0; i < len; i++) { if (text[i] == '\n' && i && text[i - 1] == '\r') continue; bytes[n++] = (uint8_t)(text[i] == '\n' ? '\r' : text[i]); }
            size_t sent = serial_send(t, bytes, n); free(bytes);
            if (sent < n) snprintf(t->message, sizeof(t->message), _("Only %zu of %zu characters could be sent."), sent, n);
            break;
        }
        case SV_ECHO: t->local_echo = !t->local_echo; break;
        case SV_ANSI: t->ansi = !t->ansi; t->screen.ansi = t->ansi; break;
        case SV_SEND_LF: t->send_lf = !t->send_lf; break;
        case SV_RECEIVE_LF: t->receive_lf = !t->receive_lf; break;
        case SV_CLEAR: serial_clear(t); du_invalidate(u, grid_box()); break;
        case SV_DTR: report(a, serial_set_modem(t, t->outputs ^ SERIAL_DTR)); break;
        case SV_RTS: if (!(t->outputs & SERIAL_RTS_CTS)) report(a, serial_set_modem(t, t->outputs ^ SERIAL_RTS)); break;
        case SV_ABOUT:
            if (du_about(u, _("Serial Terminal"), _("Native COM ports, modem calls, TTY/ANSI, X/Y/ZMODEM\nand Kermit. Code: MIT.")))
            du_message(u, SV_D_INFO, _("About Serial Terminal"), _("CiukiOS Serial Terminal - Classic computing, one woof at a time.\nNative COM ports, modem calls, TTY/ANSI, text capture,\nX/Y/ZMODEM and Kermit. Code: MIT."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
            break;
        default: return;
        }
        sync_menu(a); status(a); du_invalidate(u, grid_box());
        return;
    default: return;
    }
}

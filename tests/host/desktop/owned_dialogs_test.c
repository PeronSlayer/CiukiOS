/* fx-owned-dialogs: native dialogs are separate top-level windows owned by
 * the window that opened them (Windows 98 DialogBox / MessageBox model,
 * docs/design/owned-windows.md). End to end on the host: the production
 * desktop (protocol, window manager, compositor, shell) and the production
 * libdeskui window glue (apps/libdeskui/client.c) of the real Control Panel,
 * joined by an in-process channel; surfaces are shared file mappings.
 * Never guest evidence.
 * usage: owned_dialogs_test portrait.xrgb [capture-dir]
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "control.h"
#include "display_fixture.h"
#include "../../../apps/libdeskui/internal.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <ciuki/channel.h>
#include <ciuki/surface.h>

/* ---- the virtual kernel: one channel, shared surfaces ---- */
#define QUEUE 1024
struct mq { struct ciuki_message m[QUEUE]; unsigned head, count; };
static struct mq to_desk, to_client;
static int client_fd = -1, desk_fd = -1, w32_fd = -1;   /* real descriptors (opened on /dev/null): close() is harmless */
static struct ciuki_surface_info surfaces[1024];
static uint32_t sent_flags[4096]; static struct ciuki_message sent[4096]; static unsigned sent_count;
static void push(struct mq *q, const struct ciuki_message *m)
{ assert(q->count < QUEUE); q->m[(q->head + q->count++) % QUEUE] = *m; }
static int pop(struct mq *q, struct ciuki_message *m)
{ if (!q->count) return 0; *m = q->m[q->head]; q->head = (q->head + 1) % QUEUE; q->count--; return 1; }
int ciuki_surface_create(uint32_t w, uint32_t h, uint32_t format)
{
    char path[] = "/tmp/owned-surface-XXXXXX";
    const char *dir = getenv("TMPDIR"); char buffer[512];
    if (dir) { snprintf(buffer, sizeof(buffer), "%s/owned-surface-XXXXXX", dir); }
    int fd = mkstemp(dir ? buffer : path);
    if (fd < 0) return -1;
    unlink(dir ? buffer : path);
    struct ciuki_surface_info s = {sizeof(s), w, h, w * 4, format, (w * h * 4 + 4095) & ~4095u};
    if (ftruncate(fd, s.allocation_bytes)) { close(fd); return -1; }
    assert(fd < 1024); surfaces[fd] = s; return fd;
}
int ciuki_surface_info(int fd, struct ciuki_surface_info *s)
{ if (fd < 0 || fd >= 1024 || !surfaces[fd].size) { errno = EBADF; return -1; } *s = surfaces[fd]; return 0; }
void *ciuki_surface_map(int fd, int prot)
{ return mmap(NULL, surfaces[fd].allocation_bytes, prot, MAP_SHARED, fd, 0); }
int ciuki_channel_pair(int fds[2])
{
    int p[2]; if (pipe(p)) return -1;
    fds[0] = p[0]; fds[1] = p[1]; return 0;
}
int ciuki_channel_send(int fd, const struct ciuki_message *m, uint32_t flags)
{
    (void)flags;
    if (fd != client_fd) return write(fd, m, sizeof(*m)) == (ssize_t)sizeof(*m) ? 0 : -1;   /* completion tokens */
    struct ciuki_message copy = *m;
    for (unsigned k = 0; k < m->fd_count; k++) {   /* descriptor passing duplicates */
        copy.fds[k] = dup(m->fds[k]); assert(copy.fds[k] >= 0 && copy.fds[k] < 1024);
        surfaces[copy.fds[k]] = surfaces[m->fds[k]];
    }
    copy.sender_pid = 4242;
    push(&to_desk, &copy); return 0;
}
int ciuki_channel_recv(int fd, struct ciuki_message *m, uint32_t flags)
{
    (void)flags;
    if (fd != client_fd) {
        int old = fcntl(fd, F_GETFL); fcntl(fd, F_SETFL, old | O_NONBLOCK);
        ssize_t n = read(fd, m, sizeof(*m)); int saved = errno; fcntl(fd, F_SETFL, old); errno = saved;
        return n == (ssize_t)sizeof(*m) ? 1 : n == 0 ? 0 : -1;
    }
    if (!pop(&to_client, m)) { errno = EAGAIN; return -1; }
    return 1;
}
static int desk_send(int fd, const struct ciuki_message *m, uint32_t flags)
{
    assert((fd == desk_fd || fd == w32_fd) && !m->fd_count);
    struct desk_packet p; assert(desk_parse(m, 0, NULL, &p));
    struct ciuki_message copy = *m; copy.sender_pid = 1;
    assert(sent_count < 4096); sent[sent_count] = copy; sent_flags[sent_count++] = flags;
    if (fd == desk_fd) push(&to_client, &copy);   /* the Win32 fixture's replies are only recorded */
    return 0;
}
static int desk_info(int fd, struct ciuki_surface_info *s) { return ciuki_surface_info(fd, s); }
static void *desk_map(int fd, int prot) { return mmap(NULL, surfaces[fd].allocation_bytes, prot, MAP_SHARED, fd, 0); }
static int desk_unmap(void *p, size_t n) { return munmap(p, n); }
static int desk_close(int fd) { if (fd != desk_fd) { surfaces[fd].size = 0; close(fd); } return 0; }
static int desk_present(int display, int surface, const struct ciuki_rect *r) { (void)display; (void)surface; (void)r; return 0; }
static const struct desk_ops ops = {desk_send, desk_info, desk_map, desk_unmap, desk_close, desk_present};

/* ---- the Control Panel host (control_capture.c) ---- */
static char saved_cfg[CFG_TEXT_MAX]; static size_t saved_n;
static int load(void *c, char *t, size_t s, size_t *n) { (void)c; if (!saved_n || saved_n > s) { errno = saved_n ? EFBIG : ENOENT; return -1; } memcpy(t, saved_cfg, saved_n); *n = saved_n; return 0; }
static int save(void *c, const char *t, size_t n) { (void)c; if (n > sizeof(saved_cfg)) return -1; memcpy(saved_cfg, t, n); saved_n = n; return 0; }
static int mixer(void *c, int *v, int *m) { (void)c; *v = 70; *m = 0; return 0; }
static int apply(void *c, unsigned r, int v, int m) { (void)c; (void)r; (void)v; (void)m; return 0; }
static uint64_t clock_now(void *c) { (void)c; return 1791763200ull + 20 * 3600 + 46 * 60 + 12; }
static int display(void *c, struct ciuki_display_info *d) { (void)c; display_fixture(d); return 0; }

static struct desktop *d;
static struct du_window win;
static struct du_ui ui;
static struct cp_app app;
static int anchor;
static uint64_t now = 5000000000ull;
/* The application's events, seen through the Control Panel's own handler. */
static void (*cp_event)(struct du_ui *, const struct du_event *, void *);
static struct du_event events[64]; static unsigned event_count;
static void spy(struct du_ui *u, const struct du_event *e, void *user)
{
    assert(!u->dialog_view);   /* application code runs in the main window's view */
    if (event_count < 64) events[event_count++] = *e;
    cp_event(u, e, user);
}
static void pump(void)
{
    for (unsigned round = 0; round < 64; round++) {
        now += 1000000ull; d->now_ns = now;
        assert(du_window_turn(&win, now) >= 0);
        unsigned moved = to_desk.count;
        struct ciuki_message m;
        while (pop(&to_desk, &m)) desk_receive(d, anchor, &m);
        desk_heartbeat(d, now);
        for (int i = 0; i < DESK_CLIENTS; i++) desk_flush(d, i);
        if (!moved && !to_client.count && !ui.dirty && !ui.dialog_dirty) break;
    }
}
static int owned(unsigned n)
{
    for (int i = 0; i < DESK_CLIENTS; i++)
        if (d->clients[i].window && d->clients[i].owned_sub == n && d->clients[i].v3_peer == (unsigned)anchor + 1) return i;
    return -1;
}
static int dialog_slot(void) { return owned(win.owned.n); }
static void key(unsigned code)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = (int)code, .value = 1, .monotonic_ns = now};
    desk_input(d, &e); pump(); e.value = 0; desk_input(d, &e); pump();
}
static void point(int32_t x, int32_t y)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_MOTION, .value = x - d->mouse_x, .value2 = y - d->mouse_y, .monotonic_ns = now};
    desk_input(d, &e); pump();
}
static void click(int32_t x, int32_t y)
{
    point(x, y);
    struct ciuki_input_event e = {.type = CIUKI_INPUT_BUTTON, .code = CIUKI_BUTTON_LEFT, .value = 1, .monotonic_ns = now};
    desk_input(d, &e); pump(); e.value = 0; desk_input(d, &e); pump();
}
static const struct du_event *last_event(enum du_event_type type)
{
    for (unsigned k = event_count; k > 0; k--) if (events[k - 1].type == type) return &events[k - 1];
    return NULL;
}
static uint32_t screen(int x, int y) { return d->pixels[(size_t)y * d->width + (size_t)x]; }
static void capture(const char *dir, const char *name)
{
    if (!dir) return;
    desk_composite(d, (struct desk_box){0, 0, (int32_t)d->width, (int32_t)d->height});
    char path[600]; snprintf(path, sizeof(path), "%s/%s.xrgb", dir, name);
    FILE *f = fopen(path, "wb"); assert(f && fwrite(d->pixels, 4, (size_t)d->width * d->height, f) == (size_t)d->width * d->height && !fclose(f));
    printf("CAPTURE %s %ux%u\n", path, d->width, d->height);
}

/* A message box: a separate modal window centred on its owner, with no
 * taskbar button, never painted on the owner, keyboard-driven. */
static void test_message_box(void)
{
    struct desk_client *owner = &d->clients[anchor];
    uint32_t before = owner->pixels[(size_t)40 * owner->info.width + 200];
    int opener = ui.focus;   /* the control that opened the dialog keeps the focus */
    static const char *const buttons[2] = {"OK", "Cancel"};
    du_message(&ui, 9001, "Settings", "Apply these settings now?", DU_DLG_ICON_QUESTION, buttons, 2, 0, 1);
    pump();
    int i = dialog_slot(); assert(i >= 0);
    struct desk_client *c = &d->clients[i];
    assert(win.owned.state == 2 && ui.dialog_shown && c->owned_sub == win.owned.n);
    assert(c->owner_id == owner->window_id && (c->v3_style & DESK_V3_MODAL));
    assert(!desk_task_visible(c) && desk_task_visible(owner));
    assert(d->focus == i && desk_task_active(d, anchor) && c->order > owner->order);
    assert(!strcmp(c->title, "Settings"));
    /* Centred on the owner (both inside the 1024x768 work area). */
    int cx = owner->frame.x + (owner->frame.w - c->frame.w) / 2, cy = owner->frame.y + (owner->frame.h - c->frame.h) / 2;
    assert(abs(c->frame.x - cx) <= 1 && abs(c->frame.y - cy) <= 1);
    /* Its client area is exactly the dialog's body (the desktop draws its frame). */
    assert(c->info.width == (uint32_t)(ui.dialog.box.w - 2 * DESK_FRAME_BORDER) &&
           c->info.height == (uint32_t)(ui.dialog.box.h - DESK_FRAME_TITLE - DESK_FRAME_BORDER));
    /* The owner's own pixels never show the dialog. */
    assert(owner->pixels[(size_t)40 * owner->info.width + 200] == before);
    /* Modality: a click on the owner beeps, flashes the dialog and keeps it active. */
    unsigned events_before = event_count;
    struct desk_box content = desk_content(owner);
    click(content.x + 10, content.y + content.h - 10);
    assert(d->focus == i && c->alert_flashes > 0);
    for (unsigned k = 0; k < events_before; k++) (void)k;
    for (unsigned k = events_before; k < event_count; k++) assert(events[k].type != DU_EV_ACTIVATE);
    for (unsigned k = 0; k < 8; k++) { now += DESK_ALERT_FLASH_NS; d->now_ns = now; desk_heartbeat(d, now); }
    assert(!c->alert_flashes && !c->flash);
    /* Keyboard: Tab moves to Cancel, Enter presses it (DU_EV_DIALOG index 1). */
    key(DU_KEY_TAB);
    assert(ui.dialog.focus == 1);
    key(DU_KEY_ENTER);
    const struct du_event *e = last_event(DU_EV_DIALOG);
    assert(e && e->id == 9001 && e->index == 1);
    assert(!ui.dialog.kind && dialog_slot() < 0 && !ui.dialog_shown);
    assert(d->focus == anchor && ui.focused_window && ui.focus == opener);   /* the owner is active again, focus where it was */
    /* Alt+mnemonic presses a button ("&Cancel"). */
    du_message(&ui, 9007, "Settings", "Apply these settings now?", DU_DLG_ICON_QUESTION, buttons, 2, 0, 1);
    pump();
    assert(dialog_slot() >= 0);
    struct ciuki_input_event alt = {.type = CIUKI_INPUT_KEY, .code = DU_KEY_LALT, .value = 1, .monotonic_ns = now};
    desk_input(d, &alt); pump();
    key(0x2e);   /* c */
    alt.value = 0; desk_input(d, &alt); pump();
    e = last_event(DU_EV_DIALOG);
    assert(e && e->id == 9007 && e->index == 1 && dialog_slot() < 0);
    puts("PASS message box: owned modal window, centred, no taskbar button, owner untouched, beep/flash, Tab/Enter, Alt+mnemonic, focus restored");
}

/* Advanced Display Properties: a property sheet of a Control Panel applet,
 * dragged anywhere on the screen, outside its owner. */
static void test_property_sheet(const char *dir)
{
    capture(dir, "control-display");
    du_post(&ui, DU_EV_ACTIVATE, 4133, 0);   /* Display > Advanced... */
    pump();
    int i = dialog_slot(); assert(i >= 0);
    struct desk_client *c = &d->clients[i], *owner = &d->clients[anchor];
    assert(!strcmp(c->title, ui.dialog.title) && ui.dialog.sheet);
    assert(d->focus == i);
    capture(dir, "advanced-centred");
    /* Drag its title bar 360 px right and 200 px down: it leaves the owner. */
    int32_t x0 = c->frame.x + 60, y0 = c->frame.y + DESK_TITLE / 2;
    point(x0, y0);
    struct ciuki_input_event e = {.type = CIUKI_INPUT_BUTTON, .code = CIUKI_BUTTON_LEFT, .value = 1, .monotonic_ns = now};
    desk_input(d, &e); pump();
    for (int k = 1; k <= 8; k++) point(x0 + 45 * k, y0 + 25 * k);
    e.value = 0; desk_input(d, &e); pump();
    if (d->geometry_outline) desk_geometry_end(d, 0);
    assert(c->frame.x + c->frame.w > owner->frame.x + owner->frame.w + 100);
    assert(c->frame.y + c->frame.h > owner->frame.y + owner->frame.h);
    /* The part outside the owner is on screen: the composed screen shows the
     * dialog's own pixels there, not the desktop behind. */
    desk_composite(d, (struct desk_box){0, 0, (int32_t)d->width, (int32_t)d->height});
    struct desk_box body = desk_content(c);
    int sx = owner->frame.x + owner->frame.w + 40, sy = body.y + body.h - 20;
    assert(sx > body.x && sx < body.x + body.w && sy < (int)d->height);
    assert(screen(sx, sy) == c->pixels[(size_t)(sy - body.y) * (c->info.stride / 4) + (size_t)(sx - body.x)]);
    assert(c->order > owner->order);
    capture(dir, "advanced-dragged-outside");
    /* Esc cancels the sheet (IDCANCEL). */
    key(DU_KEY_ESC);
    assert(!ui.dialog.kind && dialog_slot() < 0 && d->focus == anchor);
    puts("PASS property sheet: Control Panel applet dialog dragged outside its owner, composed unclipped, Esc");
}

/* Minimise the owner: its dialog is hidden with it and comes back with it. */
static void test_minimize_restore(void)
{
    du_input_box(&ui, 9002, "Rename", "New name:", "Ciuki");
    pump();
    int i = dialog_slot(); assert(i >= 0);
    struct desk_client *c = &d->clients[i], *owner = &d->clients[anchor];
    /* The taskbar button of an inactive task brings its dialog forward. */
    desk_focus(d, -1); assert(d->focus < 0);
    desk_focus(d, anchor); assert(d->focus == i);
    /* The active task's button minimises it, dialog included. */
    desk_minimize(d, anchor); pump();
    assert(owner->minimized && c->minimized && c->owner_hidden && d->focus != i);
    desk_minimize(d, anchor); pump();
    assert(!owner->minimized && !c->minimized && !c->owner_hidden && d->focus == i);
    /* Minimize All and its Undo carry owned windows too. */
    assert(desk_minimize_all(d) && owner->minimized && c->minimized && c->owner_hidden);
    assert(desk_arrange_undo(d) && !owner->minimized && !c->minimized);
    /* Typing reaches the dialog's edit, Enter returns its text. */
    key(0x1e);   /* a */
    key(DU_KEY_ENTER);
    const struct du_event *e = last_event(DU_EV_DIALOG);
    assert(e && e->id == 9002 && e->index == 0);
    assert(dialog_slot() < 0);
    puts("PASS minimise/restore: hidden with the owner, restored with it, Minimize All/Undo, typing in the dialog");
}

/* The caption's Close and "?" buttons of the dialog window. */
static void test_caption_buttons(void)
{
    du_input_box(&ui, 9003, "Rename", "New name:", "x");
    du_dialog_help_button(&ui, 1);
    pump();
    int i = dialog_slot(); assert(i >= 0);
    struct desk_client *c = &d->clients[i];
    assert(c->v3_style & DESK_V3_CONTEXTHELP);
    struct desk_box help = desk_help_box(c), close = desk_close_box(c);
    assert(help.w > 0 && close.w > 0 && !desk_min_box(c).w);
    click(help.x + help.w / 2, help.y + help.h / 2);
    assert(ui.whats_this);
    key(DU_KEY_ESC);   /* leaves What's This? */
    assert(!ui.whats_this && ui.dialog.kind);
    click(close.x + close.w / 2, close.y + close.h / 2);
    const struct du_event *e = last_event(DU_EV_DIALOG);
    assert(e && e->id == 9003 && e->index == 1);   /* Close is IDCANCEL */
    assert(dialog_slot() < 0 && d->focus == anchor);
    puts("PASS caption buttons: Close is Cancel, \"?\" starts What's This? in the dialog window");
}

/* Find is modeless: the owner stays usable, the dialog stays above it. */
static void test_modeless_find(void)
{
    struct du_find f = {.what = "ciuki", .flags = DU_FIND_DOWN};
    assert(!du_find_dialog(&ui, 9004, 0, &f, NULL, NULL));
    pump();
    int i = dialog_slot(); assert(i >= 0);
    struct desk_client *c = &d->clients[i], *owner = &d->clients[anchor];
    assert(!(c->v3_style & DESK_V3_MODAL) && desk_modal_target(d, anchor) == anchor);
    struct desk_box content = desk_content(owner);
    click(content.x + 8, content.y + content.h - 8);
    assert(d->focus == anchor && c->order > owner->order);   /* owned: still above its owner */
    assert(!ui.dialog_view && ui.dialog.kind == DU_DLG_FIND);
    desk_focus(d, i); pump();
    key(DU_KEY_ESC);
    assert(!ui.dialog.kind && dialog_slot() < 0);
    puts("PASS modeless Find: owner usable and active, dialog stays above it, Esc closes it");
}

/* Nested dialogs chain the ownership; the owner goes, its dialogs go with
 * it; a window for an owner that does not exist is refused. */
static void owned_request(unsigned n, unsigned owner, unsigned style)
{
    struct ciuki_message m; desk_message(&m, DESK_OWNED_WINDOW, 12); m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR;
    m.data[3] = (uint8_t)n; desk_put32(m.data + 4, owner); desk_put32(m.data + 8, style); m.sender_pid = 4242;
    desk_receive(d, anchor, &m);
}
static void test_nested_and_owner_close(void)
{
    du_message(&ui, 9005, "Bye", "Closing.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
    pump();
    int i = dialog_slot(); assert(i >= 0);
    unsigned current = win.owned.n, other = current % DESK_OWNED_MAX + 1, nested = other % DESK_OWNED_MAX + 1;
    /* Refused: owner `other` does not exist. */
    unsigned before = sent_count;
    owned_request(nested, other, DESK_V3_MODAL); desk_flush(d, anchor);
    int refused = 0;
    for (unsigned k = before; k < sent_count; k++) refused |= sent[k].data[1] == DESK_CLOSED && sent[k].data[3] == nested;
    assert(refused && owned(nested) < 0 && d->clients[anchor].window);
    /* A dialog of the dialog (Display Properties > Advanced > ...). */
    owned_request(nested, current, DESK_V3_MODAL);
    int surface = ciuki_surface_create(160, 90, CIUKI_SURFACE_XRGB8888); assert(surface >= 0);
    struct ciuki_message m; desk_message(&m, DESK_CREATE_WINDOW, 16 + 6 + 28);
    m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR; m.data[3] = (uint8_t)nested; m.sender_pid = 4242;
    desk_put32(m.data + 4, 160); desk_put32(m.data + 8, 90); desk_put32(m.data + 12, 6); memcpy(m.data + 16, "Nested", 6);
    m.fd_count = 1; m.fds[0] = dup(surface); surfaces[m.fds[0]] = surfaces[surface]; close(surface);
    desk_receive(d, anchor, &m); desk_flush(d, anchor);
    int n = owned(nested); assert(n >= 0);
    struct desk_client *dialog = &d->clients[i], *child = &d->clients[n], *owner = &d->clients[anchor];
    assert(child->owner_id == dialog->window_id && desk_modal_target(d, anchor) == n && desk_modal_target(d, i) == n);
    assert(owner->order < dialog->order && dialog->order < child->order && d->focus == n);
    assert(!desk_task_visible(child) && desk_task_active(d, anchor));
    desk_focus(d, anchor); assert(d->focus == n);   /* activation goes to the end of the chain */
    desk_minimize(d, anchor);
    assert(owner->minimized && dialog->owner_hidden && child->owner_hidden);
    desk_minimize(d, anchor);
    assert(!dialog->minimized && !child->minimized && d->focus == n);
    while (pop(&to_client, &m)) {}   /* the client never asked for the nested window */
    desk_drop_client(d, anchor);
    assert(!d->clients[i].window && !d->clients[n].window && d->clients[i].channel < 0 && d->clients[n].channel < 0);
    puts("PASS nested chain and owner close: ownership chains, activation and minimise follow it, the owner takes its dialogs; a missing owner is refused");
}

/* A Help pop-up (WinHelp context pop-up, apps/accessories/help_render.c):
 * a frameless owned window where it was asked to appear in the owner's
 * client area, modeless, closed when it is deactivated. */
static int popup_closed;
static void popup_draw(struct du_ui *u) { du_fill(&u->canvas, u->dialog.box, 0xffffe1u); du_outline(&u->canvas, u->dialog.box, 0x202020u); }
static int popup_press(struct du_ui *u, int b, int x, int y) { (void)b; (void)x; (void)y; du_dialog_close(u); return 1; }
static void popup_free(void *state) { (void)state; popup_closed = 1; }
static void test_help_popup(void)
{
    du_message(&ui, 9006, "", "", DU_DLG_ICON_NONE, NULL, 0, 0, 0);
    ui.dialog.box = (struct du_rect){120, 90, 220, 80}; ui.dialog.count = ui.dialog.buttons = 0;
    ui.dialog.on_draw = popup_draw; ui.dialog.on_press = popup_press; ui.dialog.free_state = popup_free;
    pump();
    int i = dialog_slot(); assert(i >= 0);
    struct desk_client *c = &d->clients[i], *owner = &d->clients[anchor];
    struct desk_box content = desk_content(owner);
    assert((c->v3_style & 3) == DESK_V3_POPUP && !(c->v3_style & DESK_V3_MODAL));
    assert(c->frame.x == content.x + 120 && c->frame.y == content.y + 90 && c->frame.w == 220 && c->frame.h == 80);
    assert(desk_content(c).w == 220 && !desk_close_box(c).w);
    assert(c->pixels[0] == 0x202020u && c->pixels[(size_t)40 * (c->info.stride / 4) + 100] == 0xffffe1u);
    desk_focus(d, anchor); pump();   /* deactivated: gone */
    assert(popup_closed && !ui.dialog.kind && dialog_slot() < 0);
    puts("PASS help pop-up: frameless owned window at its owner-relative place, closed when deactivated");
}

/* Win32 programs (sdk/win32/user32) already create owned windows on the v3
 * protocol: the same desktop rules apply (modal redirect with beep and
 * flash, no taskbar button, hidden and restored with the owner, the
 * owner's task button active). */
static void w32_create(int slot, unsigned id, unsigned owner, unsigned style, const char *title, int surface)
{
    struct ciuki_message m; unsigned n = (unsigned)strlen(title);
    desk_v3_message(&m, DESK_CREATE_WINDOW, 36 + n, 100 + id, id, 1); m.sender_pid = 5151;
    uint8_t *b = m.data + 16;
    desk_put32(b, style); desk_put32(b + 4, owner); desk_put32(b + 8, owner ? 1 : 0);
    desk_put32(b + 12, 200 + 20 * id); desk_put32(b + 16, 150 + 20 * id); desk_put32(b + 20, 240); desk_put32(b + 24, 160);
    desk_put32(b + 28, 1); desk_put32(b + 32, n); memcpy(b + 36, title, n);
    m.fd_count = 1; m.fds[0] = surface;
    desk_receive(d, slot, &m);
}
static int w32_window(unsigned id)
{
    for (int i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].version == DESK_V3_VERSION && d->clients[i].v3_id == id) return i;
    return -1;
}
static void test_win32_owned(void)
{
    int slot = desk_add_client(d, w32_fd); assert(slot >= 0);
    struct ciuki_message m; desk_v3_message(&m, DESK_HELLO, 0, 0, 0, 0); m.sender_pid = 5151;
    desk_receive(d, slot, &m);
    w32_create(slot, 1, 0, DESK_V3_OVERLAPPED, "Notepad", ciuki_surface_create(240, 160, CIUKI_SURFACE_XRGB8888));
    int main_window = w32_window(1); assert(main_window >= 0);
    w32_create(slot, 2, 1, DESK_V3_POPUP | DESK_V3_MODAL, "Save As", ciuki_surface_create(240, 160, CIUKI_SURFACE_XRGB8888));
    int dialog = w32_window(2); assert(dialog >= 0);
    struct desk_client *owner = &d->clients[main_window], *c = &d->clients[dialog];
    assert(c->owner_id == owner->window_id && !desk_task_visible(c) && desk_task_visible(owner));
    assert(d->focus == dialog && desk_task_active(d, main_window) && c->order > owner->order);
    struct desk_box content = desk_content(owner);
    click(content.x + 4, content.y + 4);
    assert(d->focus == dialog && c->alert_flashes > 0);
    desk_minimize(d, main_window);
    assert(owner->minimized && c->minimized && c->owner_hidden);
    desk_minimize(d, main_window);
    assert(!owner->minimized && !c->minimized && d->focus == dialog);
    desk_drop_client(d, slot);
    assert(w32_window(1) < 0 && w32_window(2) < 0);
    puts("PASS Win32 owned windows: modal redirect with beep/flash, no taskbar button, hidden/restored with the owner, task active");
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *dir = argc == 3 ? argv[2] : NULL;
    client_fd = open("/dev/null", O_RDONLY); desk_fd = open("/dev/null", O_RDONLY); w32_fd = open("/dev/null", O_RDONLY);
    assert(client_fd >= 0 && desk_fd >= 0 && w32_fd >= 0);
    d = calloc(1, sizeof(*d)); assert(d);
    desk_init(d, &ops, 1024, 768);
    d->now_ns = now; d->realtime_second = 1791763200ull + 20 * 3600 + 46 * 60;
    static uint32_t portrait[256 * 256];
    FILE *f = fopen(argv[1], "rb"); assert(f && fread(portrait, 4, 256 * 256, f) == 256 * 256 && !fclose(f));
    d->portrait = portrait;
    d->pixels = calloc((size_t)1024 * 768, 4); assert(d->pixels);
    strcpy(d->build_identity, "host-preview"); strcpy(d->version, "1.0.0-beta");
    desk_shell_enable(d);
    desk_shell_wallpaper_update(d);
    anchor = desk_add_client(d, desk_fd); assert(anchor >= 0);
    d->clients[anchor].program = DESK_APP_CONTROL; strcpy(d->clients[anchor].application, "control");
    assert(!du_window_open(&win, &ui, client_fd, CP_WIDTH, CP_HEIGHT, "Control Panel"));
    assert(ui.dialog_owned);
    app.host = (struct cp_host){.load = load, .save = save, .mixer = mixer, .apply = apply, .now = clock_now, .display = display,
                                .portrait = portrait, .screen_w = 1024, .screen_h = 768, .version = "1.0.0-beta", .build = "host-preview",
                                .machine = "i686", .mem_total_k = 511u * 1024, .mem_free_k = 480u * 1024, .processes = 6};
    assert(!cp_attach(&app, &ui, cp_page_index("display")));
    cp_event = ui.event; ui.event = spy;
    pump();
    assert(d->clients[anchor].window && win.configured);
    test_message_box();
    test_property_sheet(dir);
    test_minimize_restore();
    test_caption_buttons();
    test_modeless_find();
    test_help_popup();
    test_win32_owned();
    test_nested_and_owner_close();
    cp_detach(&app);
    win.channel = -1;   /* the desktop side already went */
    du_window_destroy(&win);
    puts("PASS fx-owned-dialogs end to end");
    return 0;
}

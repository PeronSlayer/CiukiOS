/* fx-owned-dialogs: native dialogs are separate top-level windows owned by
 * the window that opened them (Windows 98 DialogBox / MessageBox model,
 * docs/design/owned-windows.md). End to end on the host: the production
 * desktop (protocol, window manager, compositor, shell) and the production
 * libdeskui window glue (apps/libdeskui/client.c) of the real Control Panel,
 * joined by an in-process channel; surfaces are shared file mappings.
 * fx-owned-dialogs-2: dialogs stacked three deep, menus, combo lists,
 * tooltips and What's This? text as owned pop-up windows.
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
#include <stdarg.h>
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
static int fail_surface;
static uint32_t sent_flags[4096]; static struct ciuki_message sent[4096]; static unsigned sent_count;
/* fcntl duplication is another retained surface handle, just like a channel
 * attachment. Mirror the virtual kernel's descriptor metadata for that fd. */
int __real_fcntl(int, int, ...);
int __wrap_fcntl(int fd, int command, ...)
{
    if (command == F_GETFL || command == F_GETFD) return __real_fcntl(fd, command);
    va_list args; va_start(args, command); int value = va_arg(args, int); va_end(args);
    int result = __real_fcntl(fd, command, value);
    if ((command == F_DUPFD || command == F_DUPFD_CLOEXEC) && result >= 0) {
        assert(fd < 1024 && result < 1024); surfaces[result] = surfaces[fd];
    }
    return result;
}
static void push(struct mq *q, const struct ciuki_message *m)
{ assert(q->count < QUEUE); q->m[(q->head + q->count++) % QUEUE] = *m; }
static int pop(struct mq *q, struct ciuki_message *m)
{ if (!q->count) return 0; *m = q->m[q->head]; q->head = (q->head + 1) % QUEUE; q->count--; return 1; }
int ciuki_surface_create(uint32_t w, uint32_t h, uint32_t format)
{
    if (fail_surface) { errno=ENOMEM;return -1; }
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
    struct desk_packet p;
    if (!desk_parse(m, 0, NULL, &p)) { fprintf(stderr, "unparsable desktop message op=%u length=%u byte3=%u\n", m->data[1], m->length, m->data[3]); abort(); }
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
    /* This helper takes screen pixels, as MouseKeys does, not mouse counts. */
    struct ciuki_input_event e = {.type = CIUKI_INPUT_MOTION, .source = DESK_ACCESS_SOURCE,
                                .value = x - d->mouse_x, .value2 = y - d->mouse_y, .monotonic_ns = now};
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

/* fx-extractprogress round 2 (Explorer): a program that must outlive the closing of its window while an operation
 * runs detaches it (DU_WINDOW_DETACHED): the window is neither shown nor listed, its first-level dialog (the
 * progress window) becomes a top-level window with its own task button, a dialog opened later is one too, and
 * clearing the flag restores the window. */
static void test_detached(void)
{
    struct desk_client *owner = &d->clients[anchor];
    static const char *const buttons[2] = {"Stop", "Close"};
    unsigned tasks = (unsigned)desk_task_count(d);
    du_message(&ui, 9101, "Extracting", "Extracting files...", DU_DLG_ICON_INFO, buttons, 2, 0, 1);
    pump();
    int i = dialog_slot(); assert(i >= 0 && !desk_task_visible(&d->clients[i]) && desk_task_visible(owner));
    int32_t hx = owner->frame.x + 4, hy = owner->frame.y + DESK_TITLE + 8;   /* inside the owner, outside the dialog */
    assert(desk_hit(d, hx, hy) == anchor && desk_scene_visible(d, owner));
    assert(!du_window_set_flags(&win, DU_WINDOW_DETACHED));
    pump();
    struct desk_client *c = &d->clients[i];
    assert((owner->native_flags & DESK_NATIVE_DETACHED) && !desk_scene_visible(d, owner) && !desk_task_visible(owner));
    assert(c->promoted && desk_task_visible(c) && desk_scene_visible(d, c) && (unsigned)desk_task_count(d) == tasks);
    assert(desk_hit(d, hx, hy) != anchor);                           /* the hidden window takes no pointer */
    assert(d->focus == i && desk_task_active(d, i));
    assert(desk_next_window(d, i, 0, NULL) != anchor);
    /* Its task button brings it forward and neither minimises nor loses it. */
    desk_minimize(d, i);
    assert(!c->minimized && d->focus == i && desk_scene_visible(d, c));
    /* The dialog's own buttons still reach the program (Stop = index 0). */
    key(DU_KEY_ENTER);
    const struct du_event *e = last_event(DU_EV_DIALOG);
    assert(e && e->id == 9101 && e->index == 0 && dialog_slot() < 0);
    /* A dialog opened while detached (a Confirm File Replace, an error) is a top-level window as well. */
    du_message(&ui, 9102, "Confirm File Replace", "Replace?", DU_DLG_ICON_QUESTION, buttons, 2, 0, 1);
    pump();
    i = dialog_slot(); assert(i >= 0);
    c = &d->clients[i];
    assert(c->promoted && desk_task_visible(c) && (unsigned)desk_task_count(d) == tasks && !desk_task_visible(owner));
    /* A dialog above it (owned by it) shares its task: no button of its own. */
    du_dialog_nest(&ui);
    du_message(&ui, 9103, "Error", "Nested", DU_DLG_ICON_ERROR, buttons, 2, 0, 1);
    pump();
    int nested = dialog_slot(); assert(nested >= 0 && nested != i);
    assert(!d->clients[nested].promoted && !desk_task_visible(&d->clients[nested]) && (unsigned)desk_task_count(d) == tasks);
    assert(desk_task_active(d, i));
    key(DU_KEY_ENTER); pump();
    assert(dialog_slot() == i && d->clients[i].promoted && desk_task_active(d, i));
    key(DU_KEY_ENTER); pump();
    assert(dialog_slot() < 0);
    /* Clearing the flag restores the window and its task button. */
    assert(!du_window_set_flags(&win, 0));
    pump();
    assert(!(owner->native_flags & DESK_NATIVE_DETACHED) && desk_scene_visible(d, owner) && desk_task_visible(owner));
    assert(desk_hit(d, hx, hy) == anchor && (unsigned)desk_task_count(d) == tasks && d->focus == anchor);
    /* A dialog cannot detach itself and unknown bits are refused by the toolkit. */
    errno = 0; assert(du_window_set_flags(&win, 16u) < 0 && errno == EINVAL);
    event_count = 0;   /* the 64-event spy buffer is shared; the next tests index into it from their own start */
    puts("PASS detached window: hidden with no task button, progress dialog promoted to a task, later dialogs too, nested dialogs share it, restored");
}

/* Standalone Properties fallback uses the actual surface/window transport.
 * Restore the owner only as a dialog host, with its browser controls hidden. */
static unsigned fallback_paints;
static void fallback_paint_probe(struct du_ui *view,void *user)
{ (void)view;(void)user;fallback_paints++; }
static void test_standalone_fallback(void)
{
    static const struct du_item pages[]={{.text={"General"}}};
    struct desk_client *owner=&d->clients[anchor];
    for (unsigned refusal=0;refusal<2;refusal++) {
        ui.dialog_only=1;
        assert(!du_window_set_flags(&win,DU_WINDOW_DETACHED));pump();
        assert(!desk_scene_visible(d,owner));
        const char *title=refusal ? "Properties for a long shortcut name whose caption exceeds the desktop title limit" : "Properties";
        assert(!du_property_sheet(&ui,9180,title,500,380,pages,1));
        du_property_control(&ui,4,DU_EDIT,9181,(struct du_rect){20,50,360,24},"unsaved draft");
        unsigned serial=ui.dialog.serial;
        if (!refusal) {
            fail_surface=1;pump();fail_surface=0;
        } else {
            /* Hold the outgoing CREATE and answer with the desktop's refusal. */
            assert(du_window_turn(&win,now+=1000000ull)>=0);
            unsigned n=win.owned.n;assert(n && win.owned.state==1);
            struct ciuki_message discarded;
            while(pop(&to_desk,&discarded)) for(unsigned k=0;k<discarded.fd_count;k++)close(discarded.fds[k]);
            struct ciuki_message closed;desk_message(&closed,DESK_CLOSED,4);
            closed.sender_pid=1;closed.data[0]=DESK_SHELL_VERSION;closed.data[2]=DESK_RESIZE_MINOR;
            closed.data[3]=(uint8_t)n;push(&to_client,&closed);pump();
        }
        assert(!ui.dialog_owned && win.owned.state<0 && !win.dialog_fallback_pending);
        assert(ui.dialog.sheet && ui.dialog.serial==serial && ui.dialog.id==9180 && ui.dialog_only);
        assert(!strcmp(ui.dialog.items[4].text,"unsaved draft"));
        assert(!(owner->native_flags&DESK_NATIVE_DETACHED) && desk_scene_visible(d,owner) && desk_task_visible(owner));
        if(refusal) assert(strlen(owner->title)==DESK_TITLE_MAX && !strncmp(owner->title,title,DESK_TITLE_MAX));
        /* Root widgets and the app's custom painting do not appear behind the sheet. */
        void (*paint)(struct du_ui *,void *)=ui.paint;
        struct du_widget first=ui.widgets[0];
        ui.paint=fallback_paint_probe;fallback_paints=0;
        ui.widgets[0]=(struct du_widget){.kind=DU_BUTTON,.box={0,0,20,20}};
        du_render(&ui);assert(!fallback_paints && ui.canvas.pixels[0]==DU_FACE);
        ui.widgets[0]=first;ui.paint=paint;
        du_dialog_alert(&ui,DU_DLG_ICON_ERROR,"Find Target","Delayed failure");pump();
        assert(ui.dialog_depth==1);key(DU_KEY_ESC);
        assert(ui.dialog.sheet && ui.dialog.serial==serial && !strcmp(ui.dialog.items[4].text,"unsaved draft"));
        key(DU_KEY_ESC);assert(!du_dialog_id(&ui));
        ui.dialog_only=0;ui.dialog_owned=1;win.owned.state=0;
    }
    ui.dirty=1;assert(!du_window_set_title(&win,"Control Panel"));pump();
    event_count=0;
    puts("PASS fx-u13deskprops real window glue: allocation failure and DESK_CLOSED restore a visible dialog-only owner, preserve and dismiss its sheet");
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
    popup_closed=0;
    du_message(&ui,9007,"","",DU_DLG_ICON_NONE,NULL,0,0,0);
    ui.dialog.popup=2; ui.dialog.box=(struct du_rect){30,40,220,80}; ui.dialog.count=ui.dialog.buttons=0;
    ui.dialog.on_draw=popup_draw; ui.dialog.on_press=popup_press; ui.dialog.free_state=popup_free;
    pump(); i=dialog_slot(); assert(i>=0); c=&d->clients[i];
    assert((c->v3_style&3)==DESK_V3_POPUP && !(c->v3_style&DESK_V3_MODAL));
    assert(c->frame.x==30 && c->frame.y==40 && c->frame.w==220 && c->frame.h==80);
    desk_focus(d,anchor); pump(); assert(popup_closed && !ui.dialog.kind && dialog_slot()<0);
    puts("PASS Y03 screen popup: toolkit CREATE/MOVE and desktop placement preserve caller coordinates independently of owner");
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
    /* fx-xprocwin round 2 (foreground lock): Notepad is the user's launch, which carries the foreground right
     * (desktop.c launch_bind); without it the toolkit program holding the focus keeps it (fx-redsui). */
    desk_fg_grant(d, 5151);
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


/* ---- fx-owned-dialogs-2 ------------------------------------------------ */
static int popup_slot(unsigned skip)
{
    for (int i = 0; i < DESK_CLIENTS; i++)
        if (desk_noactivate(&d->clients[i]) && d->clients[i].v3_peer == (unsigned)anchor + 1 && !skip--) return i;
    return -1;
}
static int popup_count(void)
{ int n = 0; for (int i = 0; i < DESK_CLIENTS; i++) n += desk_noactivate(&d->clients[i]) && d->clients[i].v3_peer == (unsigned)anchor + 1; return n; }
static void click_at_widget(int slot, struct du_rect box)
{
    struct desk_box c = desk_content(&d->clients[slot]);
    click(c.x + box.x + box.w / 2, c.y + box.y + box.h / 2);
}
static int inside_work(struct desk_box f)
{
    struct desk_box w = desk_work_area(d);
    return f.x >= w.x && f.y >= w.y && f.x + f.w <= w.x + w.w && f.y + f.h <= w.y + w.h;
}
static int outside(struct desk_box f, struct desk_box o)
{ return f.x < o.x || f.y < o.y || f.x + f.w > o.x + o.w || f.y + f.h > o.y + o.h; }
/* A point of the screen on no window and not on the taskbar. */
static void click_nowhere(void)
{
    struct desk_box work = desk_work_area(d);
    for (int y = work.y + 4; y < work.y + work.h - 4; y += 16)
        for (int x = work.x + 4; x < work.x + work.w - 4; x += 16)
            if (desk_hit(d, x, y) < 0 && x > 120) { click(x, y); return; }
    assert(!"no free desktop point");
}

/* Display Properties > Advanced > Change...: a dialog opened from a dialog
 * is owned by it and stacks on it; the parent keeps its state and window. */
static void level_b_changed(struct du_ui *u, const struct du_event *e, void *ctx)
{
    (void)ctx;
    if (e->type == DU_EV_ACTIVATE && e->id == 9312) du_message(u, 9303, "Level C", "The third dialog, owned by the second.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
}
static void level_a_changed(struct du_ui *u, const struct du_event *e, void *ctx)
{
    (void)ctx;
    if (e->type != DU_EV_ACTIVATE || e->id != 9311) return;
    static const char *const buttons[2] = {"OK", "Cancel"};
    du_form_dialog(u, 9302, "Level B", "The second dialog, owned by the first.", 380, 200, buttons, 2, 1);
    u->dialog.changed = level_b_changed;
    du_property_control(u, 4, DU_BUTTON, 9312, (struct du_rect){20, 60, 140, 26}, "&Change...");
}
static void test_three_levels(const char *dir)
{
    static struct du_item pages[1]; pages[0].text[0] = "General";
    du_property_sheet(&ui, 9300, "Level A", 460, 340, pages, 1);
    ui.dialog.changed = level_a_changed;
    du_property_control(&ui, 4, DU_BUTTON, 9311, (struct du_rect){24, 42, 150, 26}, "&Advanced...");
    du_property_control(&ui, 5, DU_EDIT, 9313, (struct du_rect){24, 84, 220, 22}, "");
    pump();
    int a = dialog_slot(); assert(a >= 0 && !du_dialog_depth(&ui));
    unsigned a_serial = ui.dialog.serial;
    du_set_text(&ui.dialog.items[5], "edited before Advanced"); ui.dialog.items[5].cursor = 3; ui.dialog.focus = 5;
    click_at_widget(a, ui.dialog.items[4].box);
    int b = dialog_slot(); assert(b >= 0 && b != a && du_dialog_depth(&ui) == 1 && !strcmp(ui.dialog.title, "Level B"));
    assert(d->clients[a].window && d->clients[b].owner_id == d->clients[a].window_id);
    assert(d->clients[b].owned_sub != d->clients[a].owned_sub && win.owned_levels[0].n == d->clients[a].owned_sub);
    unsigned b_serial = ui.dialog.serial;
    click_at_widget(b, ui.dialog.items[4].box);
    int c = dialog_slot(); assert(c >= 0 && c != a && c != b && du_dialog_depth(&ui) == 2 && ui.dialog.kind == DU_DLG_MESSAGE);
    struct desk_client *A = &d->clients[a], *B = &d->clients[b], *C = &d->clients[c], *owner = &d->clients[anchor];
    assert(C->owner_id == B->window_id && B->owner_id == A->window_id && A->owner_id == owner->window_id);
    assert(desk_modal_target(d, anchor) == c && desk_modal_target(d, a) == c && desk_modal_target(d, b) == c && d->focus == c);
    assert(owner->order < A->order && A->order < B->order && B->order < C->order);
    assert(!desk_task_visible(A) && !desk_task_visible(B) && !desk_task_visible(C) && desk_task_active(d, anchor));
    /* Each one centred on its owner (all inside the work area here). */
    assert(abs(C->frame.x - (B->frame.x + (B->frame.w - C->frame.w) / 2)) <= 1 && abs(C->frame.y - (B->frame.y + (B->frame.h - C->frame.h) / 2)) <= 1);
    assert(abs(B->frame.x - (A->frame.x + (A->frame.w - B->frame.w) / 2)) <= 1);
    /* The parents' windows stay painted with their own content. */
    const struct du_dialog *level_a = du_dialog_level(&ui, 0);
    assert(level_a && level_a->serial == a_serial && !strcmp(level_a->items[5].text, "edited before Advanced"));
    capture(dir, "three-levels");
    /* A click on the first dialog (disabled by the chain) beeps and flashes the third. */
    struct desk_box ca = desk_content(A);
    click(ca.x + 6, ca.y + ca.h - 6);
    assert(d->focus == c && C->alert_flashes > 0);
    for (unsigned k = 0; k < 8; k++) { now += DESK_ALERT_FLASH_NS; d->now_ns = now; desk_heartbeat(d, now); }
    uint32_t a_window = A->window_id, b_window = B->window_id;
    key(DU_KEY_ENTER);   /* C: OK */
    const struct du_event *e = last_event(DU_EV_DIALOG);
    assert(e && e->id == 9303 && e->index == 0);
    assert(du_dialog_depth(&ui) == 1 && ui.dialog.serial == b_serial && dialog_slot() == b && d->clients[b].window_id == b_window);
    assert(d->focus == b && !d->clients[c].window);
    key(DU_KEY_ESC);   /* B: Cancel */
    e = last_event(DU_EV_DIALOG);
    assert(e && e->id == 9302 && e->index == 1);
    assert(!du_dialog_depth(&ui) && ui.dialog.serial == a_serial && dialog_slot() == a && d->clients[a].window_id == a_window && d->focus == a);
    assert(!strcmp(ui.dialog.items[5].text, "edited before Advanced"));   /* the parent kept its state */
    assert(ui.dialog.focus == 4);   /* and the focus on the button that opened the child */
    key(DU_KEY_ESC);
    assert(!ui.dialog.kind && dialog_slot() < 0 && d->focus == anchor);
    puts("PASS three levels: a dialog of a dialog of a dialog, each owned by the one below, parents kept with their state and windows");
}

/* fx-nestdlg: the deepest stack (four owners below the current dialog), each
 * an owned window owned by the one below; a click on the first beeps and
 * flashes the fifth; Esc unwinds it one level at a time, activating each
 * owner again. Then Explorer's copy: an error box owned by the progress
 * window, which is painted again in its own window when it is updated. */
static void five_changed(struct du_ui *u, const struct du_event *e, void *ctx);
static void five_open(unsigned n)
{
    static const char *const buttons[2] = {"OK", "Cancel"};
    char title[32]; snprintf(title, sizeof(title), "Level %u", n + 1);
    du_form_dialog(&ui, 9800 + (int)n, title, "A dialog owned by the one below it.", 420 - (int)n * 30, 230 - (int)n * 20, buttons, 2, 1);
    ui.dialog.changed = five_changed;
    du_property_control(&ui, 4, DU_BUTTON, 9851, (struct du_rect){14, 40, 110, 24}, "&Next...");
}
static void five_changed(struct du_ui *u, const struct du_event *e, void *ctx)
{
    (void)ctx;
    if (e->type != DU_EV_ACTIVATE || e->id != 9851) return;
    unsigned n = (unsigned)(u->dialog.id - 9800);
    if (n + 1 < DU_DIALOG_DEPTH) five_open(n + 1);
    else du_message(u, 9809, "Level 5", "The fifth dialog: four owners below it.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
}
static void test_five_levels(const char *dir)
{
    five_open(0); pump();
    int slot[5]; slot[0] = dialog_slot(); assert(slot[0] >= 0);
    for (unsigned n = 1; n < 5; n++) {
        click_at_widget(slot[n - 1], ui.dialog.items[4].box);
        slot[n] = dialog_slot();
        assert(slot[n] >= 0 && du_dialog_depth(&ui) == n);
        for (unsigned k = 0; k < n; k++) assert(slot[n] != slot[k]);
        assert(d->clients[slot[n]].owner_id == d->clients[slot[n - 1]].window_id);
    }
    assert(d->clients[slot[0]].owner_id == d->clients[anchor].window_id && ui.dialog.kind == DU_DLG_MESSAGE);
    assert(desk_modal_target(d, anchor) == slot[4] && d->focus == slot[4]);
    for (unsigned k = 0; k < 5; k++) assert(desk_modal_target(d, slot[k]) == slot[4] && !desk_task_visible(&d->clients[slot[k]]));
    capture(dir, "five-levels");
    /* fx-nestdlg round 2: a sixth dialog is refused; no window is created,
     * the fifth keeps its window, contents and place. */
    uint32_t fifth = d->clients[slot[4]].window_id; struct desk_box fifth_frame = d->clients[slot[4]].frame;
    du_dialog_nest(&ui);
    assert(du_message(&ui, 9830, "Sixth", "No room for this one.", DU_DLG_ICON_ERROR, NULL, 0, 0, 0) == DU_DIALOG_REFUSED);
    ui.dialog.on_result = NULL; snprintf(ui.dialog.title, sizeof(ui.dialog.title), "clobbered");   /* a caller that does not check */
    pump();
    assert(!ui.dialog_parked && ui.dialog.id == 9809 && !strcmp(ui.dialog.title, "Level 5") && du_dialog_depth(&ui) == 4);
    assert(dialog_slot() == slot[4] && d->clients[slot[4]].window_id == fifth && d->focus == slot[4]);
    assert(d->clients[slot[4]].frame.x == fifth_frame.x && d->clients[slot[4]].frame.w == fifth_frame.w && d->clients[slot[4]].frame.h == fifth_frame.h);
    for (int k = 0; k < DESK_CLIENTS; k++) assert(!d->clients[k].window || d->clients[k].owner_id != fifth);
    struct desk_box first = desk_content(&d->clients[slot[0]]);
    click(first.x + 6, first.y + first.h - 6);
    assert(d->focus == slot[4] && d->clients[slot[4]].alert_flashes > 0 && du_dialog_depth(&ui) == 4);
    for (unsigned k = 0; k < 8; k++) { now += DESK_ALERT_FLASH_NS; d->now_ns = now; desk_heartbeat(d, now); }
    for (int n = 4; n >= 1; n--) {
        uint32_t below = d->clients[slot[n - 1]].window_id;
        key(DU_KEY_ESC);
        assert(du_dialog_depth(&ui) == (unsigned)n - 1 && dialog_slot() == slot[n - 1] && d->clients[slot[n - 1]].window_id == below);
        assert(d->focus == slot[n - 1] && !d->clients[slot[n]].window);
        assert(ui.dialog.focus == 4);   /* the button that opened the child has the focus again */
    }
    key(DU_KEY_ESC);
    assert(!ui.dialog.kind && dialog_slot() < 0 && d->focus == anchor);

    du_progress(&ui, 9820, "Copying...", "Copying: a.txt", 10, 100); pump();
    int progress = dialog_slot(); assert(progress >= 0);
    du_dialog_nest(&ui);
    static const char *const retry[2] = {"&Retry", "Cancel"};
    du_message(&ui, 9821, "Error Copying File or Folder", "Cannot copy a.txt: the disk is full.", DU_DLG_ICON_ERROR, retry, 2, 0, 1);
    pump();
    int prompt = dialog_slot();
    assert(prompt >= 0 && prompt != progress && d->clients[prompt].owner_id == d->clients[progress].window_id && d->focus == prompt);
    struct du_rect bar = du_dialog_level(&ui, 0)->items[1].box;
    struct desk_box pc = desk_content(&d->clients[progress]);
    int bx = pc.x + bar.x + bar.w - 3, by = pc.y + bar.y + bar.h / 2;
    assert(desk_hit(d, bx, by) == progress);   /* the bar's end is not under the error box */
    desk_composite(d, (struct desk_box){0, 0, (int32_t)d->width, (int32_t)d->height});
    uint32_t empty = screen(bx, by);
    du_progress(&ui, 9820, "Copying...", "Copying: b.txt", 100, 100); pump();
    assert(dialog_slot() == prompt && du_dialog_depth(&ui) == 1 && du_dialog_level(&ui, 0)->progress == 100);
    desk_composite(d, (struct desk_box){0, 0, (int32_t)d->width, (int32_t)d->height});
    assert(screen(bx, by) != empty);   /* the progress window was painted again below the box */
    capture(dir, "progress-prompt");
    key(DU_KEY_ENTER);   /* Retry */
    const struct du_event *e = last_event(DU_EV_DIALOG); assert(e && e->id == 9821 && e->index == 0);
    assert(dialog_slot() == progress && d->focus == progress && ui.dialog.kind == DU_DLG_PROGRESS && !du_dialog_depth(&ui));
    du_dialog_close(&ui); pump();
    assert(dialog_slot() < 0 && d->focus == anchor);
    puts("PASS fx-nestdlg five owned levels and a progress window owning its error box");
    puts("PASS fx-nestdlg round 2 glue: a sixth dialog is refused, no window created, the fifth unchanged");
}

/* Context menu and its cascade: owned pop-up windows that may leave the
 * owner, kept on the screen (opened upward/left at the screen edge), never
 * activated, closed by a press outside. */
static struct du_menu_item menu_items[10], sub_items[6];
static const struct du_menu_item *test_submenu(struct du_ui *u, int id, unsigned level, unsigned *count, void *ctx)
{ (void)u; (void)id; (void)level; (void)ctx; *count = 6; return sub_items; }
/* fx-sfix-r7 (review P1): an owned no-activate pop-up has no frame. Its
 * DESK_OWNED_NOACTIVATE bit shared bit 6 with DESK_V3_BORDER, so every menu,
 * combo list and tooltip lost a pixel on each side to a 1-pixel outline. */
static void assert_frameless(const struct desk_client *P)
{
    struct desk_box c = desk_content(P);
    assert((P->v3_style & DESK_OWNED_NOACTIVATE) && desk_popup_border(P->v3_style) == 0);
    assert(c.x == P->frame.x && c.y == P->frame.y && c.w == P->frame.w && c.h == P->frame.h);
    assert(P->frame.w == (int32_t)P->info.width && P->frame.h == (int32_t)P->info.height);
}
static void test_menu_outside(const char *dir)
{
    static char labels[16][24];
    for (unsigned k = 0; k < 10; k++) { snprintf(labels[k], sizeof(labels[k]), "Command %u", k + 1); menu_items[k] = (struct du_menu_item){labels[k], 9400 + (int)k, 0, 0, 0}; }
    menu_items[4].flags = DU_ITEM_SUBMENU; menu_items[4].label = "More";
    for (unsigned k = 0; k < 6; k++) { snprintf(labels[10 + k], sizeof(labels[10 + k]), "Sub %u", k + 1); sub_items[k] = (struct du_menu_item){labels[10 + k], 9450 + (int)k, 0, 0, 0}; }
    ui.submenu = test_submenu;
    struct desk_client *owner = &d->clients[anchor];
    desk_move(d, anchor, 120, DESK_TOPBAR + 40); pump();
    struct desk_box content = desk_content(owner);
    /* Near the owner's bottom right: the menu goes past its frame. */
    du_popup(&ui, menu_items, 10, ui.canvas.width - 40, ui.canvas.height - 30, 0);
    pump();
    int m = popup_slot(0); assert(m >= 0 && popup_count() == 1);
    struct desk_client *M = &d->clients[m];
    assert(M->owner_id == owner->window_id && (M->v3_style & DESK_OWNED_NOACTIVATE) && !desk_task_visible(M));
    assert_frameless(M);
    assert(d->focus == anchor && ui.focused_window);   /* the owner keeps the activation and its caption */
    assert(M->frame.x == content.x + ui.canvas.width - 40 && M->frame.y == content.y + ui.canvas.height - 30);
    assert(outside(M->frame, owner->frame) && inside_work(M->frame) && M->order > owner->order);
    struct du_rect box = du_menu_level_box(&ui, 0);
    assert(box.x == ui.canvas.width - 40 && box.w == M->frame.w && box.h == M->frame.h);
    assert(M->pixels[(size_t)(3 + 19 / 2) * (M->info.stride / 4) + 30] != 0);
    /* Hover the cascade item: its child opens right of it, outside the owner too. */
    point(M->frame.x + 30, M->frame.y + 3 + 4 * DU_MENU_ITEM_H + DU_MENU_ITEM_H / 2);
    assert(ui.cascades == 1 && popup_count() == 2);
    int s = popup_slot(1); if (d->clients[s].frame.w == M->frame.w && d->clients[s].frame.h == M->frame.h) s = popup_slot(0);
    struct desk_client *S = &d->clients[s];
    assert(S->owner_id == owner->window_id && S->frame.x >= M->frame.x + M->frame.w - 3 - 1 && inside_work(S->frame));
    capture(dir, "menu-outside-owner");
    /* A click on a cascade entry runs it; the owner was never deactivated. */
    unsigned before = event_count;
    point(S->frame.x + 30, S->frame.y + 3 + DU_MENU_ITEM_H + DU_MENU_ITEM_H / 2);
    struct ciuki_input_event press = {.type = CIUKI_INPUT_BUTTON, .code = CIUKI_BUTTON_LEFT, .value = 1, .monotonic_ns = now};
    desk_input(d, &press); pump(); assert(d->focus == anchor);
    press.value = 0; desk_input(d, &press); pump();
    const struct du_event *e = last_event(DU_EV_ACTIVATE);
    assert(event_count > before && e && e->id == 9451);
    assert(!ui.popup && popup_count() == 0 && d->focus == anchor);
    /* At the screen's bottom right corner: the menu opens up and left of the point. */
    struct desk_box work = desk_work_area(d);
    desk_move(d, anchor, work.x + work.w - owner->frame.w, work.y + work.h - owner->frame.h); pump();
    content = desk_content(owner);
    int px = ui.canvas.width - 40, py = ui.canvas.height - 30;
    du_popup(&ui, menu_items, 10, px, py, 0);
    pump();
    m = popup_slot(0); assert(m >= 0); M = &d->clients[m];
    assert(inside_work(M->frame));
    assert(M->frame.x + M->frame.w == content.x + px && M->frame.y + M->frame.h == content.y + py);
    box = du_menu_level_box(&ui, 0);   /* the toolkit follows where the desktop put it */
    assert(content.x + box.x == M->frame.x && content.y + box.y == M->frame.y);
    point(M->frame.x + 30, M->frame.y + 3 + 4 * DU_MENU_ITEM_H + DU_MENU_ITEM_H / 2);
    assert(popup_count() == 2);
    s = popup_slot(0) == m ? popup_slot(1) : popup_slot(0); S = &d->clients[s];
    assert(S->frame.x + S->frame.w <= M->frame.x + 3 + 1 && inside_work(S->frame));   /* the cascade opens on the left */
    capture(dir, "menu-at-screen-edge");
    /* Esc closes the cascade, a second Esc the menu (keys stay with the owner). */
    key(DU_KEY_ESC); assert(ui.popup && !ui.cascades && popup_count() == 1);
    /* A press outside: the desktop ends the menu (CLOSE_REQUEST), nothing else happens. */
    before = event_count;
    click_nowhere();
    assert(!ui.popup && popup_count() == 0);
    for (unsigned k = before; k < event_count; k++) assert(events[k].type != DU_EV_ACTIVATE);
    desk_focus(d, anchor); pump();
    desk_move(d, anchor, 120, DESK_TOPBAR + 40); pump();
    ui.submenu = NULL;
    puts("PASS menu outside the owner: owned no-activate pop-ups, past the owner's frame, opened up/left at the screen edge, cascade on the left, Esc, press outside");
}

/* A combo box list of a dialog: past the dialog's frame, dropped up at the
 * screen's bottom, closed by a press outside. */
static struct du_item combo_rows[20];
static void test_combo_outside(const char *dir)
{
    static char texts[20][16];
    for (unsigned k = 0; k < 20; k++) { snprintf(texts[k], sizeof(texts[k]), "Entry %u", k + 1); combo_rows[k] = (struct du_item){.text = {texts[k]}}; }
    static const char *const buttons[2] = {"OK", "Cancel"};
    du_form_dialog(&ui, 9500, "Choose", "Pick one entry:", 320, 150, buttons, 2, 1);
    struct du_widget *combo = du_property_control(&ui, 4, DU_COMBO, 9501, (struct du_rect){20, 40, 200, 22}, "");
    du_combo_set(combo, combo_rows, 20, 0);
    ui.dialog.focus = 4;
    pump();
    int dlg = dialog_slot(); assert(dlg >= 0);
    struct desk_client *D = &d->clients[dlg];
    struct du_rect cb = ui.dialog.items[4].box;
    struct desk_box content = desk_content(D);
    click(content.x + cb.x + cb.w - 6, content.y + cb.y + cb.h / 2);
    assert(ui.combo_open && popup_count() == 1);
    int l = popup_slot(0); struct desk_client *L = &d->clients[l]; assert_frameless(L);
    assert(L->owner_id == D->window_id && d->focus == dlg);   /* owned by the dialog, which stays active */
    assert(L->frame.y == content.y + cb.y + cb.h - 1 && L->frame.x == content.x + cb.x);
    assert(L->frame.y + L->frame.h > D->frame.y + D->frame.h);   /* past the dialog's bottom edge */
    capture(dir, "combo-outside-dialog");
    /* The third entry, clicked in the list window. */
    click(L->frame.x + 20, L->frame.y + 2 + 2 * DU_ROW + DU_ROW / 2);
    assert(!ui.combo_open && popup_count() == 0 && ui.dialog.items[4].value == 2);
    /* At the bottom of the work area the list drops up, still whole on the screen. */
    struct desk_box work = desk_work_area(d);
    desk_move(d, dlg, D->frame.x, work.y + work.h - D->frame.h); pump();
    content = desk_content(D);
    key(DU_KEY_F4);
    assert(ui.combo_open && popup_count() == 1);
    l = popup_slot(0); L = &d->clients[l];
    assert(inside_work(L->frame) && L->frame.y + L->frame.h == content.y + cb.y + 1);
    capture(dir, "combo-dropped-up");
    click_nowhere();   /* the desktop is activated, the list ends (CBN_CLOSEUP) */
    assert(!ui.combo_open && popup_count() == 0 && ui.dialog.kind);
    desk_focus(d, anchor); pump();   /* the task again: its dialog takes the focus */
    assert(d->focus == dlg);
    key(DU_KEY_ESC);
    assert(!ui.dialog.kind && dialog_slot() < 0);
    puts("PASS combo list outside the dialog: owned by the dialog, past its frame, dropped up at the screen edge, pick, press outside");
}

/* Tooltips and What's This? text: below the pointer, above it at the
 * screen's bottom edge, owned by the window of the control. */
static void test_tooltips(const char *dir)
{
    static const char *const buttons[2] = {"OK", "Cancel"};
    du_form_dialog(&ui, 9600, "Tips", "Hover the button.", 320, 150, buttons, 2, 1);
    struct du_widget *b = du_property_control(&ui, 4, DU_BUTTON, 9601, (struct du_rect){20, 40, 120, 24}, "&Details");
    du_set_tip(b, "Shows the details of the selected entry");
    b->help = "Opens a window with every detail of the entry that is selected in the list.";
    du_dialog_help_button(&ui, 1);
    pump();
    int dlg = dialog_slot(); assert(dlg >= 0);
    struct desk_client *D = &d->clients[dlg];
    struct desk_box content = desk_content(D);
    struct du_rect bb = ui.dialog.items[4].box;
    int mx = content.x + bb.x + 10, my = content.y + bb.y + 8;
    if (now < ui.now) { now = ui.now; d->now_ns = now; }   /* the toolkit's clock may have been set by the real one */
    point(mx, my);
    now += 700000000ull; d->now_ns = now; pump();
    assert(ui.tip.visible && popup_count() == 1);
    int t = popup_slot(0); struct desk_client *T = &d->clients[t]; assert_frameless(T);
    assert(T->owner_id == D->window_id && d->focus == dlg);
    assert(T->frame.x == mx && T->frame.y == my + 21 && inside_work(T->frame));
    capture(dir, "tooltip");
    point(mx + 200, my + 60);   /* away: gone */
    assert(!ui.tip.visible && popup_count() == 0);
    /* At the bottom edge of the screen the tip goes above the pointer. */
    struct desk_box work = desk_work_area(d);
    desk_move(d, dlg, D->frame.x, work.y + work.h - D->frame.h); pump();
    content = desk_content(D);
    du_set_tip(&ui.dialog.items[0], "Accepts the dialog");
    struct du_rect ok = ui.dialog.items[0].box;
    int ox = content.x + ok.x + 10, oy = content.y + ok.y + 8;
    assert(oy + 21 + DU_GLYPH_H + 8 > work.y + work.h);
    point(ox, oy);
    now += 700000000ull; d->now_ns = now; pump();
    assert(ui.tip.visible && popup_count() == 1);
    t = popup_slot(0); T = &d->clients[t];
    assert(T->frame.y + T->frame.h <= oy && inside_work(T->frame));
    capture(dir, "tooltip-above-pointer");
    point(ox - 200, oy - 40);
    bb = ui.dialog.items[4].box; mx = content.x + bb.x + 10; my = content.y + bb.y + 8;
    /* What's This?: the "?" button, then the control: its text in a pop-up window. */
    struct desk_box help = desk_help_box(D);
    click(help.x + help.w / 2, help.y + help.h / 2);
    assert(ui.whats_this);
    click(mx, my);
    assert(ui.help_tip.visible && popup_count() == 1);
    t = popup_slot(0); T = &d->clients[t];
    assert(T->owner_id == D->window_id && inside_work(T->frame) && T->frame.w == 210 && d->focus == dlg);
    capture(dir, "whats-this");
    click(content.x + 6, content.y + content.h - 6);   /* a click ends it */
    assert(!ui.help_tip.visible && popup_count() == 0);
    key(DU_KEY_ESC);
    assert(!ui.dialog.kind);
    puts("PASS tooltips and What's This?: owned pop-up windows below the pointer, above it at the screen edge");
}

/* fx-followups1: a tooltip pop-up fades in over the screen below it and fades out over the screen it
 * leaves (docs/design/window-animations.md section 8), under the Effects switch. The steps are put on
 * the clock one by one and the frames compared: the tooltip's distance from the screen without it
 * grows 1 -> 5 -> 9 of 9 steps and shrinks over 6 steps to nothing. */
static void set_time(uint64_t t) { if (t > now) now = t; d->now_ns = now; }
static uint64_t box_distance(const uint32_t *a, const uint32_t *b, struct desk_box r)
{
    uint64_t sum = 0;
    for (int y = r.y; y < r.y + r.h; y++)
        for (int x = r.x; x < r.x + r.w; x++) {
            uint32_t p = a[(size_t)y * d->width + (size_t)x], q = b[(size_t)y * d->width + (size_t)x];
            for (unsigned sh = 0; sh < 24; sh += 8) { int u = (int)(p >> sh & 255), v = (int)(q >> sh & 255); sum += (uint64_t)(u > v ? u - v : v - u); }
        }
    return sum;
}
static void composite_to(uint32_t *out)
{
    desk_composite(d, (struct desk_box){0, 0, (int32_t)d->width, (int32_t)d->height});
    memcpy(out, d->pixels, (size_t)d->width * d->height * 4);
}
static void test_tooltip_fade(const char *dir)
{
    struct appearance saved = desk_appearance; int saved_active = desk_appearance_active;
    ap_default(&desk_appearance, 0); desk_appearance.effects |= AP_MENU_ANIMATION; desk_appearance_active = 1;
    static const char *const buttons[2] = {"OK", "Cancel"};
    du_form_dialog(&ui, 9610, "Tips", "Hover the button.", 320, 150, buttons, 2, 1);
    struct du_widget *b = du_property_control(&ui, 4, DU_BUTTON, 9611, (struct du_rect){20, 40, 120, 24}, "&Details");
    du_set_tip(b, "Shows the details of the selected entry");
    pump();
    int dlg = dialog_slot(); assert(dlg >= 0);
    struct desk_client *D = &d->clients[dlg];
    struct desk_box content = desk_content(D);
    struct du_rect bb = ui.dialog.items[4].box;
    int mx = content.x + bb.x + 10, my = content.y + bb.y + 8;
    if (now < ui.now) set_time(ui.now);
    point(mx, my);
    size_t pixels = (size_t)d->width * d->height;
    uint32_t *below = malloc(pixels * 4), *frame = malloc(pixels * 4);
    assert(below && frame);
    composite_to(below);   /* the screen without the tooltip, the pointer where it will hover */
    set_time(now + 700000000ull); pump();
    assert(ui.tip.visible && popup_count() == 1);
    int t = popup_slot(0); struct desk_client *T = &d->clients[t];
    /* The toolkit marks its tooltip (not its menus or lists); the desktop is fading it in. */
    assert((T->v3_style & DESK_V3_TIP) && (T->v3_style & DESK_OWNED_NOACTIVATE) && T->tip_in_ns && desk_tip_active(d));
    struct desk_box box = T->frame;
    uint64_t start = T->tip_in_ns, step_in = SH_TIP_FADE_NS / SH_TIP_FADE_STEPS;
    set_time(start); desk_tip_tick(d); composite_to(frame);
    assert(desk_tip_alpha(d, T) == 1 * 256 / SH_TIP_FADE_STEPS);
    uint64_t d1 = box_distance(frame, below, box);
    capture(dir, "tooltip-fade-in-1");
    set_time(start + 4 * step_in); desk_tip_tick(d); composite_to(frame);
    assert(desk_tip_alpha(d, T) == 5 * 256 / SH_TIP_FADE_STEPS);
    uint64_t d5 = box_distance(frame, below, box);
    capture(dir, "tooltip-fade-in-5");
    set_time(start + 8 * step_in); desk_tip_tick(d); composite_to(frame);
    assert(!T->tip_in_ns && desk_tip_alpha(d, T) == 256 && !desk_tip_active(d));
    uint64_t d9 = box_distance(frame, below, box);
    capture(dir, "tooltip-fade-in-9");
    assert(d1 > 0 && d1 < d5 && d5 < d9);
    /* Step 1 is a faint tooltip: no more than a ninth of the opaque difference (plus rounding). */
    assert(d1 * 5 < d9);
    /* Away from the tooltip: it goes, and its last pixels fade over the screen it leaves. */
    uint32_t *opaque = malloc(pixels * 4); assert(opaque); memcpy(opaque, frame, pixels * 4);
    point(mx + 200, my + 60);
    assert(popup_count() == 0);
    unsigned ghosts = 0; const struct desk_tip_ghost *G = NULL;
    for (unsigned k = 0; k < DESK_TIP_GHOSTS; k++) if (d->tip_ghost[k].pixels) { ghosts++; G = &d->tip_ghost[k]; }
    assert(ghosts == 1 && G->box.x == box.x && G->box.y == box.y && G->box.w == box.w && G->box.h == box.h && desk_tip_active(d));
    uint64_t out_start = G->start_ns, step_out = SH_TIP_OUT_NS / SH_TIP_OUT_STEPS;
    set_time(out_start); desk_tip_tick(d); composite_to(frame);
    uint64_t o1 = box_distance(frame, below, box);
    capture(dir, "tooltip-fade-out-1");
    set_time(out_start + 2 * step_out); desk_tip_tick(d); composite_to(frame);
    uint64_t o3 = box_distance(frame, below, box);
    capture(dir, "tooltip-fade-out-3");
    set_time(out_start + 4 * step_out); desk_tip_tick(d); composite_to(frame);
    uint64_t o5 = box_distance(frame, below, box);
    capture(dir, "tooltip-fade-out-5");
    assert(desk_tip_active(d) && o1 < d9 && o1 > o3 && o3 > o5 && o5 > 0);
    set_time(out_start + 5 * step_out); desk_tip_tick(d); composite_to(frame);
    assert(!desk_tip_active(d) && box_distance(frame, below, box) == 0);
    /* The setting off: appears and goes at once, no clock, no ghost. */
    desk_appearance.effects &= ~AP_MENU_ANIMATION;
    point(mx, my); composite_to(below);
    set_time(now + 700000000ull); pump();
    assert(ui.tip.visible && popup_count() == 1);
    T = &d->clients[popup_slot(0)];
    assert((T->v3_style & DESK_V3_TIP) && !T->tip_in_ns && !desk_tip_active(d) && desk_tip_alpha(d, T) == 256);
    point(mx + 200, my + 60);
    assert(popup_count() == 0 && !desk_tip_active(d));
    free(below); free(frame); free(opaque);
    desk_appearance = saved; desk_appearance_active = saved_active;
    key(DU_KEY_ESC);
    assert(!ui.dialog.kind);
    puts("PASS fx-followups1 tooltip pop-ups fade in (1, 5, 9 of 9) and out (6 steps) under the Effects switch; menus and lists unmarked");
}

/* The protocol forms of round 2: a no-activate window is a frameless,
 * modeless pop-up; the 28-byte request carries the alternative place; a
 * pop-up's CONFIGURE carries the place the desktop chose. */
static void test_protocol_forms(void)
{
    struct ciuki_message m; struct desk_packet p;
    desk_message(&m, DESK_OWNED_WINDOW, 28); m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR; m.data[3] = 5;
    desk_put32(m.data + 4, 0); desk_put32(m.data + 8, DESK_V3_POPUP | DESK_OWNED_NOACTIVATE);
    desk_put32(m.data + 12, 40); desk_put32(m.data + 16, 50); desk_put32(m.data + 20, (uint32_t)-60); desk_put32(m.data + 24, 10);
    assert(desk_parse(&m, 1, NULL, &p) && p.x == 40 && p.y == 50 && (int32_t)p.ui_x == -60 && (int32_t)p.ui_y == 10);
    struct ciuki_message bad = m; desk_put32(bad.data + 8, DESK_OWNED_NOACTIVATE);   /* not a pop-up */
    assert(!desk_parse(&bad, 1, NULL, &p));
    bad = m; desk_put32(bad.data + 8, DESK_V3_POPUP | DESK_OWNED_NOACTIVATE | DESK_V3_MODAL);
    assert(!desk_parse(&bad, 1, NULL, &p));
    bad = m; desk_put32(bad.data + 8, DESK_V3_MODAL);   /* an alternative place is a pop-up's */
    assert(!desk_parse(&bad, 1, NULL, &p));
    desk_message(&m, DESK_CONFIGURE, 28); m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR; m.data[3] = 5;
    desk_put32(m.data + 4, 100); desk_put32(m.data + 8, 80); desk_put32(m.data + 12, 1); desk_put32(m.data + 16, DESK_CONFIGURE_COMMITTED);
    desk_put32(m.data + 20, (uint32_t)-12); desk_put32(m.data + 24, 300);
    assert(desk_parse(&m, 0, NULL, &p) && p.index == 1 && p.x == -12 && p.y == 300);
    bad = m; bad.data[3] = 0;   /* the main window's CONFIGURE keeps its 20 bytes */
    assert(!desk_parse(&bad, 0, NULL, &p));
    puts("PASS protocol forms: no-activate pop-ups, alternative place, pop-up CONFIGURE with its place");
}

/* Without the window glue (host renders, the desktop's in-process users) the
 * dialogs stack inside the window: the parent is drawn below its child and
 * comes back with its state; menus keep the in-window clamping. */
static void test_in_window_stack(void)
{
    static uint32_t pixels[480 * 360];
    struct du_ui *p = calloc(1, sizeof(*p)); assert(p);
    du_init(p, pixels, 480, 360);
    assert(!p->dialog_owned && !p->popup_windows);
    static struct du_item pages[1]; pages[0].text[0] = "General";
    du_property_sheet(p, 9700, "Parent", 360, 260, pages, 1);
    du_property_control(p, 4, DU_EDIT, 9701, (struct du_rect){20, 40, 200, 22}, "parent text");
    struct du_rect parent = p->dialog.box; unsigned serial = p->dialog.serial;
    du_dialog_nest(p);
    du_message(p, 9702, "Child", "Owned by the parent.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
    assert(du_dialog_depth(p) == 1 && p->dialog.kind == DU_DLG_MESSAGE);
    struct du_rect child = p->dialog.box;
    assert(child.w < parent.w);
    p->dirty = 1; du_render(p);
    /* The parent's frame shows where the child does not cover it. */
    uint32_t face = pixels[(size_t)(parent.y + parent.h - 6) * 480 + (size_t)(parent.x + 6)];
    assert(face != 0);
    assert(pixels[(size_t)(parent.y + 4) * 480 + (size_t)(parent.x + parent.w / 2)] != pixels[(size_t)(child.y + child.h / 2) * 480 + (size_t)(child.x + 4)] ||
           child.y > parent.y + 4);
    du_dialog_close(p);
    assert(!du_dialog_depth(p) && p->dialog.serial == serial && !strcmp(p->dialog.items[4].text, "parent text"));
    /* An application's replacement keeps the old semantics: no stacking. */
    du_message(p, 9703, "Replacement", "Replaces the sheet.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
    assert(!du_dialog_depth(p) && p->dialog.id == 9703);
    du_dialog_close_all(p);
    /* Menus in the window are clamped to it as before. */
    du_popup(p, menu_items, 10, 470, 350, 0);
    struct du_rect m = du_menu_level_box(p, 0);
    assert(m.x + m.w <= 480 && m.y + m.h <= 360);
    du_menu_close(p);
    /* With pop-up windows, a menu bar drop-down asks to open above its title when it has no room below. */
    static struct du_menu bar[1]; bar[0] = (struct du_menu){"&File", menu_items, 10};
    p->menus = bar; p->menu_count = 1; p->popup_windows = 1;
    du_menu_open(p, 0, 0);
    struct du_popup_box boxes[DU_POPUPS];
    unsigned n = du_popups(p, boxes, DU_POPUPS);
    struct du_rect title = du_menu_title(p, 0);
    assert(n == 1 && boxes[0].kind == DU_POPUP_MENU && boxes[0].box.y == title.y + title.h && boxes[0].alt_y == title.y - boxes[0].box.h && !boxes[0].view);
    du_menu_close(p); p->menus = NULL; p->menu_count = 0;
    free(p);
    puts("PASS in-window stack: parent drawn below its child and restored with its state, replacement unchanged, menus clamped in the window");
}

/* fx-bc-ax8: a persistent tool window, the floating control bar of an MFC
 * frame (CMiniDockFrameWnd, WS_EX_TOOLWINDOW owned by the frame): its own
 * controls and input, a combo list owned by it, a saved place after a move,
 * a caption double-click that never maximises it, and Close as a request. */
static struct du_ui tool_ui; static struct du_event tool_events[32]; static unsigned tool_event_count;
static void tool_spy(struct du_ui *u, const struct du_event *e, void *user)
{ (void)u; (void)user; if (tool_event_count < 32) tool_events[tool_event_count++] = *e; }
static const struct du_event *tool_event(enum du_event_type type, int id)
{
    for (unsigned k = tool_event_count; k > 0; k--) if (tool_events[k - 1].type == type && tool_events[k - 1].id == id) return &tool_events[k - 1];
    return NULL;
}
static const struct du_event *main_event(enum du_event_type type, int id, unsigned since)
{
    for (unsigned k = event_count; k > since; k--) if (events[k - 1].type == type && events[k - 1].id == id) return &events[k - 1];
    return NULL;
}
static void test_tool_window(const char *dir)
{
    static const struct du_item fonts[] = {{.text = {"Arial"}}, {.text = {"Courier New"}}, {.text = {"Times New Roman"}}};
    struct desk_client *owner = &d->clients[anchor];
    desk_move(d, anchor, 120, DESK_TOPBAR + 40); pump();
    du_init(&tool_ui, NULL, 0, 0); tool_ui.event = tool_spy; tool_event_count = 0;
    assert(du_add(&tool_ui, DU_TOOLBUTTON, 41, (struct du_rect){4, 3, 24, 22}, "B"));
    struct du_widget *combo = du_add(&tool_ui, DU_COMBO, 42, (struct du_rect){32, 3, 140, 22}, "");
    assert(combo); du_combo_set(combo, fonts, 3, 0);
    unsigned before = event_count;
    assert(!du_tool_open(&win, 0, &tool_ui, 180, 28, 40, 300, "Format Bar", 7001));
    pump();
    assert(du_tool_state(&win, 0) == 2);
    int i = owned(win.owned_tools[0].n); assert(i >= 0);
    struct desk_client *t = &d->clients[i];
    struct desk_box oc = desk_content(owner), tc = desk_content(t);
    assert((t->v3_style & 3) == DESK_V3_TOOL && t->owner_id == owner->window_id && !desk_task_visible(t));
    assert(t->frame.x == oc.x + 40 && t->frame.y == oc.y + 300 && tc.w == 180 && tc.h == 28);
    assert(desk_close_box(t).w > 0 && !desk_min_box(t).w && t->order > owner->order);
    /* Its own controls: a button press reaches the tool's handler, not the main window's. */
    click(tc.x + 16, tc.y + 14);
    assert(tool_event(DU_EV_ACTIVATE, 41) && !main_event(DU_EV_ACTIVATE, 41, before) && d->focus == i);
    /* The combo list is a pop-up window owned by the tool window, outside it. */
    click(tc.x + 32 + 140 - 8, tc.y + 14);
    int p = popup_slot(0); assert(p >= 0 && popup_count() == 1);
    assert(d->clients[p].owner_id == t->window_id && d->clients[p].frame.y >= tc.y + 22 && d->clients[p].frame.y + d->clients[p].frame.h > t->frame.y + t->frame.h && d->focus == i);
    capture(dir, "tool-window-list");
    key(DU_KEY_DOWN); key(DU_KEY_ENTER);
    const struct du_event *e = tool_event(DU_EV_SELECT, 42);
    assert(e && e->index == 1 && popup_count() == 0);
    /* Moving it by its caption: the program learns the new place. */
    int cx = t->frame.x + t->frame.w / 2 - 20, cy = t->frame.y + 6;
    point(cx, cy);
    struct ciuki_input_event press = {.type = CIUKI_INPUT_BUTTON, .code = CIUKI_BUTTON_LEFT, .value = 1, .monotonic_ns = now};
    desk_input(d, &press); pump();
    point(cx + 100, cy + 50);
    press.value = 0; press.monotonic_ns = now; desk_input(d, &press); pump();
    int x = 0, y = 0;
    assert(main_event(DU_EV_CHANGE, 7001, before) && !du_tool_place(&win, 0, &x, &y));
    tc = desk_content(t);
    assert(x == 140 && y == 350 && t->frame.x == oc.x + 140 && t->frame.y == oc.y + 350);
    capture(dir, "tool-window-moved");
    /* A caption double-click is the program's (MFC docks the bar); a tool window is never maximised. */
    struct desk_box frame = t->frame;
    unsigned mark = event_count;
    click(t->frame.x + t->frame.w / 2 - 20, t->frame.y + 6); click(t->frame.x + t->frame.w / 2 - 20, t->frame.y + 6);
    e = main_event(DU_EV_ACTIVATE, 7001, mark);
    assert(e && e->index == 2 && !t->zoomed && t->frame.w == frame.w && t->frame.h == frame.h);
    /* Close asks the program; the window stays until it closes it. */
    struct desk_box close = desk_close_box(t);
    mark = event_count;
    click(close.x + close.w / 2, close.y + close.h / 2);
    e = main_event(DU_EV_ACTIVATE, 7001, mark);
    assert(e && e->index == 0 && owned(win.owned_tools[0].n) == i);
    unsigned n = win.owned_tools[0].n;
    du_tool_close(&win, 0); pump();
    assert(owned(n) < 0 && du_tool_state(&win, 0) == 0 && !win.owned_tools[0].tool);
    /* The protocol: a tool window is never modal or a pop-up. */
    struct ciuki_message m; struct desk_packet q;
    desk_message(&m, DESK_OWNED_WINDOW, 12); m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR; m.data[3] = 7;
    desk_put32(m.data + 4, 0); desk_put32(m.data + 8, DESK_V3_TOOL); assert(desk_parse(&m, 1, NULL, &q) && q.style == DESK_V3_TOOL);
    desk_put32(m.data + 8, DESK_V3_TOOL | DESK_V3_MODAL); assert(!desk_parse(&m, 1, NULL, &q));
    desk_put32(m.data + 8, DESK_V3_TOOL | DESK_V3_POPUP); assert(!desk_parse(&m, 1, NULL, &q));
    desk_put32(m.data + 8, DESK_V3_TOOL | DESK_OWNED_NOACTIVATE); assert(!desk_parse(&m, 1, NULL, &q));
    desk_message(&m, DESK_OWNED_CAPTION, 4); m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR; m.data[3] = 7;
    assert(desk_parse(&m, 0, NULL, &q) && q.opcode == DESK_OWNED_CAPTION && !desk_parse(&m, 1, NULL, &q));
    m.data[3] = 0; assert(!desk_parse(&m, 0, NULL, &q));
    puts("PASS tool window: own controls, owned combo list, saved place, caption double-click, Close request");
}

static int picker_list(void *ctx,const char *folder,struct du_file_entry *entries,unsigned cap,unsigned *count)
{
    (void)ctx;(void)folder;*count=0;
    if (cap) { entries[0]=(struct du_file_entry){.name="sample.txt",.size=42};*count=1; }
    return 0;
}
static void test_picker_context_owned(void)
{
    struct du_file_options options={.folder="/docs",.lister=picker_list};
    assert(!du_file_open(&ui,9510,&options));pump();
    int parent=dialog_slot();assert(parent>=0);
    struct du_widget *list=NULL;
    for (unsigned k=0;k<ui.dialog.count;k++) if (ui.dialog.items[k].id==-3000) list=&ui.dialog.items[k];
    assert(list);
    ui.dialog.focus=(int)(list-ui.dialog.items);
    key(DU_KEY_MENU);assert(ui.popup && ui.popup_in_dialog);
    key(0x17); /* I: Properties, owned by the picker */
    assert(ui.dialog_depth==1 && strstr(ui.dialog.text,"sample.txt"));
    int child=dialog_slot();assert(child>=0 && child!=parent && d->clients[child].owner_id==d->clients[parent].window_id);
    key(DU_KEY_ENTER);assert(!ui.dialog_depth && ui.dialog.id==9510 && dialog_slot()==parent);
    key(DU_KEY_ESC);assert(!du_dialog_active(&ui));
    puts("PASS fx-rfix-gaps owned picker context popup and nested Properties retain parent state and ownership");
}
static void modkeys_edge(unsigned code,int value)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)code,.value=value,.monotonic_ns=now};
    desk_input(d,&e);pump();
}
static void sticky_edge(unsigned code,int value)
{
    struct access_out out={0};access_key(&d->acc.eng,now,(int)code,value,&out);
    for(unsigned k=0;k<out.count;k++) {
        struct access_event *a=&out.ev[k];assert(a->type==ACC_EV_KEY);
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.source=DESK_ACCESS_SOURCE,
            .code=a->code,.value=a->value,.value2=a->value2,.monotonic_ns=now};
        desk_input_unfiltered(d,&e);pump();
    }
}
static void test_modkeys(void)
{
    static const unsigned controls[]={DU_KEY_LCTRL,DU_KEY_RCTRL};
    for(unsigned k=0;k<2;k++) {
        modkeys_edge(controls[k],1);
        assert(!du_input_box(&ui,9600,"Modifiers","Name","original"));pump();
        assert(d->focus==dialog_slot() && ui.keys[controls[k]] && ui.modifiers==DU_CTRL);
        modkeys_edge(0x1e,1);
        struct ciuki_input_event text={.type=CIUKI_INPUT_TEXT,.code='a',.monotonic_ns=now};
        desk_input(d,&text);pump();modkeys_edge(0x1e,0);
        struct du_widget *edit=&ui.dialog.items[ui.dialog.focus];
        assert(!strcmp(edit->text,"original") && edit->anchor==0 && edit->cursor==8);
        du_dialog_nest(&ui);assert(!du_input_box(&ui,9601,"Nested","Name","nested"));pump();
        assert(ui.dialog_depth==1 && ui.keys[controls[k]]);
        du_dialog_close(&ui);pump();assert(ui.keys[controls[k]]);
        du_dialog_close(&ui);pump();assert(ui.keys[controls[k]]);
        modkeys_edge(controls[k],0);assert(!ui.modifiers);
    }
    /* StickyKeys is an effective hold even after both physical releases,
     * including while the shell has the keyboard and no client has it. */
    d->sh.cfg.access.sticky|=ACC_ON|ACC_SKF_TRISTATE;
    access_init(&d->acc.eng,&d->sh.cfg.access,now);
    desk_focus(d,-1);pump();
    for(unsigned k=0;k<2;k++) {sticky_edge(DU_KEY_LCTRL,1);sticky_edge(DU_KEY_LCTRL,0);}
    assert(d->acc.eng.locked && !d->layout_keys[DU_KEY_LCTRL]);
    desk_focus(d,anchor);pump();
    assert(ui.keys[DU_KEY_LCTRL] && ui.modifiers==DU_CTRL);
    assert(!du_input_box(&ui,9602,"Sticky modifier","Name","original"));pump();
    sticky_edge(0x1e,1);sticky_edge(0x1e,0);
    struct du_widget *edit=&ui.dialog.items[ui.dialog.focus];
    assert(!strcmp(edit->text,"original") && edit->anchor==0 && edit->cursor==8);
    du_dialog_close(&ui);pump();
    sticky_edge(DU_KEY_LCTRL,1);sticky_edge(DU_KEY_LCTRL,0);assert(!ui.modifiers);
    d->sh.cfg.access.sticky&=~ACC_ON;
    puts("PASS fx-modkeys owned windows: both Ctrl sides across desktop activation, nested dialogs, owner return and StickyKeys without a focused client");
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
    if (getenv("CIUKI_MODKEYS_ONLY")) { test_modkeys(); desk_drop_client(d,anchor); goto done; }
    test_picker_context_owned();
    test_message_box();
    test_detached();
    test_standalone_fallback();
    test_property_sheet(dir);
    test_minimize_restore();
    test_caption_buttons();
    test_modeless_find();
    test_help_popup();
    test_win32_owned();
    test_three_levels(dir);
    test_five_levels(dir);
    test_menu_outside(dir);
    test_combo_outside(dir);
    test_tooltips(dir);
    test_tooltip_fade(dir);
    test_in_window_stack();
    test_protocol_forms();
    test_tool_window(dir);
    test_nested_and_owner_close();
done:
    cp_detach(&app);
    win.channel = -1;   /* the desktop side already went */
    du_window_destroy(&win);
    puts("PASS fx-owned-dialogs end to end");
    return 0;
}

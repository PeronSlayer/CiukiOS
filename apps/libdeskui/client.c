/* SPDX-License-Identifier: MIT
 * Desktop protocol v2.1 client glue: handshake, surface, back buffer,
 * coalesced damage, close requests, focus releases and the event loop. */
#include "internal.h"
#include "completion.h"
#include "clipboard.h"
#include <poll.h>
#include <fcntl.h>
#include <limits.h>
#include <ciuki/channel.h>
#include <ciuki/surface.h>
#include <sys/mman.h>
#include <unistd.h>
#include <time.h>
#include <signal.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#ifdef __linux__
#define DU_PROCESS_LOCAL _Thread_local /* host replay models processes with threads */
#else
#define DU_PROCESS_LOCAL
#endif
static DU_PROCESS_LOCAL struct du_window *clip_window;
/* fx-filesresident: the process's open top-level windows, newest first. The
 * clipboard transport (native_clip) uses one live window's channel for the
 * whole process: the oldest open one keeps it; when that window closes, the
 * process's clipboard formats are rendered first (Windows: the owner window's
 * destruction sends WM_RENDERALLFORMATS, Microsoft Learn, WM_RENDERALLFORMATS)
 * and the transport moves to the newest remaining window. Before, every new
 * window took the transport and its destruction left the others without one. */
static DU_PROCESS_LOCAL struct du_window *open_windows;
/* Observe the process's opening window without changing the public window
 * record or protocol. PID + UI address joins Files/toolkit records even when
 * concurrent launches share the console; the address is a local window token,
 * not the desktop's server-assigned ID. Submission releases the slot. */
static DU_PROCESS_LOCAL struct {
    struct du_window *window;
    uint64_t opened, ready, render_begin, render_end, copy_end;
} startup;
static uint64_t startup_us(uint64_t begin,uint64_t end)
{ return end>=begin ? (end-begin)/1000 : 0; }
struct clip_saved { struct clip_saved *next; struct du_window *window; struct ciuki_message message; };
static DU_PROCESS_LOCAL struct clip_saved *clip_saved_head,*clip_saved_tail;
static DU_PROCESS_LOCAL unsigned clip_saved_count;
static int native_clip(void *ctx, struct desk_clip_wire *w, const void *data, struct desk_clip_wire *reply, void **out);
static void process_unlink(struct du_window *w)
{
    for (struct du_window **at=&open_windows; *at; at=&(*at)->process_next)
        if (*at==w) { *at=w->process_next; w->process_next=NULL; return; }
}
/* The clipboard transport leaves w: its formats are rendered while its channel is live, then the newest other open
 * window that is not closing takes the transport (none: unbound). */
static void clip_leave(struct du_window *w)
{
    if (clip_window!=w) return;
    du_clip_release();
    struct du_window *next=NULL;
    for (struct du_window *o=open_windows; o && !next; o=o->process_next) if (o!=w && !o->closing && !o->closed) next=o;
    clip_window=next; du_clip_bind(next ? native_clip : NULL,next);
}
static int next_message(struct du_window *w, struct ciuki_message *m)
{
    struct clip_saved **at=&clip_saved_head,*previous=NULL;
    while (*at && (*at)->window!=w) { previous=*at; at=&(*at)->next; }
    if (*at) {
        struct clip_saved *p=*at; *m=p->message; *at=p->next;
        if (clip_saved_tail==p) clip_saved_tail=previous;
        free(p); clip_saved_count--; return 1;
    }
    return ciuki_channel_recv(w->channel,m,DONTWAIT);
}
static int queue(struct du_window *w, struct ciuki_message *m)
{
    if (w->count == DU_TX_MAX) { errno = EAGAIN; return -1; }
    m->data[0] = DESK_SHELL_VERSION;
    m->data[2] = DESK_RESIZE_MINOR;
    w->tx[(w->head + w->count) % DU_TX_MAX] = *m; w->count++;
    return 0;
}

static void dialog_sound(void *ctx, unsigned event)
{
    struct du_window *w = ctx; struct ciuki_message m;
    desk_message(&m,DESK_SOUND,8); m.data[0] = DESK_SHELL_VERSION; desk_put32(m.data+4,event); (void)queue(w,&m);
}

/* G15: F1 and Help menus open CiukiOS Help at the program's topic. Only the
 * desktop can start a window, so the request is a LAUNCH of "help" whose
 * argument is "topic:<id>" (the desktop accepts it from every client and
 * Help opens that topic); without a topic Help opens at its contents. */
#define HELP_LAUNCH_SERIAL 0x48454c50u
static int help_launch(struct du_ui *u, const char *topic, void *ctx)
{
    struct du_window *w = ctx; struct ciuki_message m;
    const char name[] = "help"; size_t n = sizeof(name) - 1, a = 0;
    char arg[DESK_ARG_MAX + 1];
    (void)u;
    if (!w) return -EINVAL;
    if (topic && *topic) {
        size_t t = strlen(topic);
        if (t > 40) return -EINVAL;
        for (size_t i = 0; i < t; i++)
            if (!((topic[i] >= 'a' && topic[i] <= 'z') || (topic[i] >= '0' && topic[i] <= '9') || topic[i] == '-')) return -EINVAL;
        a = (size_t)snprintf(arg, sizeof(arg), "topic:%s", topic);
    }
    desk_message(&m, DESK_LAUNCH, (unsigned)(12 + n + (a ? 4 + a : 0)));
    desk_put32(m.data + 4, HELP_LAUNCH_SERIAL); desk_put32(m.data + 8, (uint32_t)n); memcpy(m.data + 12, name, n);
    if (a) { desk_put32(m.data + 12 + n, (uint32_t)a); memcpy(m.data + 16 + n, arg, a); }
    return queue(w, &m) ? -errno : 0;
}

/* fx-aboutui: the program's About is DESK_LAUNCH "about" with the argument "<name>[\n<text>]" (about_facts.h in the
 * desktop); the desktop adds the requesting window's icon and opens or retargets its one About window. */
#define ABOUT_LAUNCH_SERIAL 0x41424f55u
static int about_launch(struct du_ui *u, const char *name, const char *text, void *ctx)
{
    struct du_window *w = ctx; struct ciuki_message m;
    const char program[] = "about"; size_t n = sizeof(program) - 1;
    char arg[DESK_ARG_MAX + 1];
    (void)u;
    if (!w) return -EINVAL;
    size_t nl = name ? strlen(name) : 0;
    if (!nl || nl > 63) return -EINVAL;
    for (size_t i = 0; i < nl; i++) if ((unsigned char)name[i] < 32 || name[i] == 127) return -EINVAL;
    size_t a = (size_t)snprintf(arg, sizeof(arg), "%s", name);
    if (text && *text && a + 1 < DESK_ARG_MAX) {   /* the text is cut at a character boundary when it does not fit */
        size_t room = DESK_ARG_MAX - a - 1, t = strlen(text);
        if (t > room) { t = room; while (t && ((unsigned char)text[t] & 0xC0) == 0x80) t--; }
        arg[a++] = '\n'; memcpy(arg + a, text, t); a += t; arg[a] = 0;
    }
    for (size_t i = 0; i < a; i++) if (((unsigned char)arg[i] < 32 && arg[i] != '\n') || arg[i] == 127) arg[i] = ' ';
    desk_message(&m, DESK_LAUNCH, (unsigned)(12 + n + 4 + a));
    desk_put32(m.data + 4, ABOUT_LAUNCH_SERIAL); desk_put32(m.data + 8, (uint32_t)n); memcpy(m.data + 12, program, n);
    desk_put32(m.data + 12 + n, (uint32_t)a); memcpy(m.data + 16 + n, arg, a);
    return queue(w, &m) ? -errno : 0;
}

/* A fatal return means this desktop connection is no longer usable. Popup
 * refusal/allocation and temporary backpressure use their local recovery. */
static int temporary_io(int error)
{ return error == EINTR || error == EAGAIN || error == ENOMEM; }

static int connection_lost(struct du_window *w, int error, const char *reason)
{
    fprintf(stderr, "[deskui] desktop connection lost (%s): %s\n", reason, strerror(error));
    w->error = error; w->closed = 1; errno = error; return -1;
}

/* Owned CREATE attachments belong to the FIFO until sent or discarded. */
static void queued_surface_release(struct ciuki_message *m)
{
    if (m->data[3] && m->data[1] == DESK_CREATE_WINDOW && m->fd_count == 1) {
        close(m->fds[0]); m->fds[0] = 0; m->fd_count = 0;
    }
}

static int flush(struct du_window *w)
{
    while (w->count) {
        if (ciuki_channel_send(w->channel, &w->tx[w->head], DONTWAIT)) {
            if (temporary_io(errno)) return 0;
            return connection_lost(w, errno, "transport");
        }
        if (startup.window==w && startup.copy_end && w->tx[w->head].data[1]==DESK_DAMAGE) {
            uint64_t submitted=du_now();
            fprintf(stderr,"[deskui] first-frame pid=%u window=%p setup_us=%llu render_us=%llu copy_us=%llu queue_us=%llu total_us=%llu\n",
                (unsigned)getpid(),(void *)w->ui,
                (unsigned long long)startup_us(startup.ready,startup.render_begin),
                (unsigned long long)startup_us(startup.render_begin,startup.render_end),
                (unsigned long long)startup_us(startup.render_end,startup.copy_end),
                (unsigned long long)startup_us(startup.copy_end,submitted),
                (unsigned long long)startup_us(startup.opened,submitted));
            startup.window=NULL;
        }
        if (!w->tx[w->head].data[3] && (w->tx[w->head].data[1]==DESK_DAMAGE ||
            w->tx[w->head].data[1]==DESK_GFX_FRAME)) w->first_paint_safe=0;
        queued_surface_release(&w->tx[w->head]);
        w->head = (w->head + 1) % DU_TX_MAX; w->count--;
    }
    return 0;
}

uint64_t du_now(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000000000u + (unsigned)t.tv_nsec;
}

static int window_open(struct du_window *w, struct du_ui *u, int channel, int width, int height,
                       const char *title, int min_width, int min_height)
{
    uint64_t began=du_now();
    process_unlink(w);   /* fx-filesresident: a record reopened without du_window_destroy leaves the list first */
    memset(w, 0, sizeof(*w)); w->surface = w->old_surface = -1; w->channel = channel; w->ui = u;
    w->owned.surface = -1;
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) w->owned_levels[k].surface = -1;
    for (unsigned k = 0; k < DU_POPUPS; k++) w->owned_popups[k].surface = -1;
    for (unsigned k = 0; k < DU_TOOLS; k++) w->owned_tools[k].surface = -1;
    w->resizable = min_width > 0 && min_height > 0;
    size_t len = title ? strlen(title) : 0;
    if (!len || len > DESK_TITLE_MAX || width <= 0 || height <= 0 ||
        min_width < 0 || min_height < 0 || (min_width == 0) != (min_height == 0) ||
        min_width > width || min_height > height ||
        !desk_utf8_valid((const uint8_t *)title,(unsigned)len)) { errno = EINVAL; return -1; }
    (void)desk_theme_poll(DESK_SETTINGS_PATH,du_now());
    uint64_t themed=du_now();
    w->dpi=desk_appearance_active ? desk_appearance.dpi : 96;
    desk_theme_logical(1);
    int physical_w=(width*(int)w->dpi+48)/96, physical_h=(height*(int)w->dpi+48)/96;
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) return -1;
    w->surface = ciuki_surface_create((uint32_t)physical_w, (uint32_t)physical_h, CIUKI_SURFACE_XRGB8888);
    if (w->surface < 0) return -1;
    if (ciuki_surface_info(w->surface, &w->info) || !desk_surface_valid(&w->info)) goto fail;
    w->pixels = ciuki_surface_map(w->surface, PROT_READ | PROT_WRITE);
    if (w->pixels == MAP_FAILED) { w->pixels = NULL; goto fail; }
    /* fx-15: WM_ERASEBKGND with the window class brush. The desktop shows
     * the window from CREATE_WINDOW on, before the first frame (startup,
     * file reads): the erased face, never a black (zeroed) surface. The
     * first present then damages only what differs from it. The shell's
     * theme is read first, as the first turn would. */
    for (size_t k = 0, n = (size_t)w->info.stride / 4 * w->info.height; k < n; k++) w->pixels[k] = DU_FACE;
    uint64_t surfaced=du_now();
    w->back = malloc((size_t)width * (size_t)height * 4);
    if (!w->back) { errno = ENOMEM; goto fail; }
    du_init(u, w->back, width, height);
    u->dialog_owned = 1;   /* fx-owned-dialogs: dialogs in owned windows (DESK_OWNED_WINDOW) */
    u->sizable = w->resizable;   /* fx-resize: the status bar's size grip */
    u->popup_windows = 1;  /* fx-owned-dialogs-2: menus, lists and tips in pop-up windows */
    u->help_open = help_launch; u->about_open = about_launch; u->help_ctx = w;
    w->completion=malloc(sizeof(*w->completion));
    if (!w->completion) goto fail;
    if (du_completion_init(w->completion)) { free(w->completion); w->completion=NULL; goto fail; }
    u->wake=du_completion_notify; u->wake_ctx=w->completion;
    u->now = du_now();
    u->sound = dialog_sound; u->sound_ctx = w;
    uint64_t buffered=du_now();
    struct ciuki_message m;
    desk_message(&m, DESK_HELLO, 4); queue(w, &m);
    desk_message(&m, DESK_CREATE_WINDOW, 44 + (unsigned)len);
    desk_put32(m.data + 4, (uint32_t)physical_w); desk_put32(m.data + 8, (uint32_t)physical_h); desk_put32(m.data + 12, (uint32_t)len);
    memcpy(m.data + 16, title, len); m.fd_count = 1; m.fds[0] = w->surface;
    if (w->resizable) {
        unsigned n = 16 + (unsigned)len;
        desk_put32(m.data + n, DESK_RESIZABLE);
        desk_put32(m.data + n + 4, (uint32_t)(min_width*(int)w->dpi+48)/96); desk_put32(m.data + n + 8, (uint32_t)(min_height*(int)w->dpi+48)/96);
        desk_put32(m.data + n + 12, CIUKI_SURFACE_DIMENSION_MAX); desk_put32(m.data + n + 16, CIUKI_SURFACE_DIMENSION_MAX);
        desk_put32(m.data + n + 20, 1); desk_put32(m.data + n + 24, 1);
    }
    /* Only clients that opt in receive the extra CONFIGURE flag; old
     * native binaries retain the original handshake and buffered painting. */
    unsigned limits=16+(unsigned)len;
    desk_put32(m.data+limits,desk_get32(m.data+limits)|DESK_CREATE_FIRST_PAINT);
    queue(w, &m);
    /* G3: this window answers QUERY_END_SESSION (registration: serial 0, AGREE). */
    desk_message(&m, DESK_SESSION_ANSWER, 12); desk_put32(m.data + 8, DU_SESSION_AGREE); queue(w, &m);
    desk_message(&m,DESK_INPUT_SETTINGS,16);queue(w,&m);
    w->process_next=open_windows; open_windows=w;
    if (!clip_window) { clip_window=w; du_clip_bind(native_clip,w); }
    desk_message(&m, DESK_POWER_REPLY, 12); desk_put32(m.data+8,1); queue(w,&m);
    int result=flush(w);
    if (result) goto fail;
    if (!result && !startup.window) {
        startup.window=w; startup.opened=began; startup.ready=du_now();
        startup.render_begin=startup.render_end=startup.copy_end=0;
        fprintf(stderr,"[deskui] startup pid=%u window=%p theme_us=%llu surface_us=%llu buffers_us=%llu handshake_us=%llu total_us=%llu\n",
            (unsigned)getpid(),(void *)u,
            (unsigned long long)startup_us(began,themed),(unsigned long long)startup_us(themed,surfaced),
            (unsigned long long)startup_us(surfaced,buffered),(unsigned long long)startup_us(buffered,startup.ready),
            (unsigned long long)startup_us(began,startup.ready));
    }
    return result;
fail: { int error = errno ? errno : EINVAL; du_window_destroy(w); errno = error; return -1; }
}
int du_window_open(struct du_window *w, struct du_ui *u, int ch, int width, int height, const char *title)
{ return window_open(w,u,ch,width,height,title,0,0); }
int du_window_open_resizable(struct du_window *w, struct du_ui *u, int ch, int width, int height,
                             const char *title, int min_width, int min_height)
{ return window_open(w,u,ch,width,height,title,min_width,min_height); }

static void release_old(struct du_window *w)
{
    if (w->old_pixels) munmap(w->old_pixels, w->old_info.allocation_bytes);
    if (w->old_surface >= 0) close(w->old_surface);
    free(w->old_back);
    w->old_pixels = w->old_back = NULL; w->old_surface = -1;
    w->replacement = w->swap_sent = 0;
}
static void discard_replacement(struct du_window *w)
{
    munmap(w->pixels,w->info.allocation_bytes); close(w->surface); free(w->back);
    w->surface = w->old_surface; w->info = w->old_info; w->pixels = w->old_pixels; w->back = w->old_back;
    w->old_surface = -1; w->old_pixels = w->old_back = NULL; w->replacement = w->swap_sent = 0;
    w->ui->zoomed = w->old_zoomed;
    du_resize(w->ui,w->back,w->old_logical_width,w->old_logical_height);
}
static int replacement(struct du_window *w)
{
    if (!w->request_serial || w->swap_sent) return 0;
    if (w->replacement) discard_replacement(w);
    /* Even a same-size proposal must acknowledge its serial with a surface. */
    int fd = ciuki_surface_create(w->request_width,w->request_height,w->info.format);
    if (fd < 0) return -1;
    struct ciuki_surface_info info; uint32_t *pixels = NULL, *back = NULL;
    if (ciuki_surface_info(fd,&info) || !desk_surface_valid(&info)) goto fail;
    pixels = ciuki_surface_map(fd,PROT_READ|PROT_WRITE);
    if (pixels == MAP_FAILED) { pixels = NULL; goto fail; }
    int logical_w=((int)info.width*96+(int)w->dpi/2)/(int)w->dpi;
    int logical_h=((int)info.height*96+(int)w->dpi/2)/(int)w->dpi;
    back = malloc((size_t)logical_w*logical_h*4);
    if (!back) { errno = ENOMEM; goto fail; }
    w->old_logical_width=w->ui->canvas.width; w->old_logical_height=w->ui->canvas.height;
    w->old_surface = w->surface; w->old_info = w->info; w->old_pixels = w->pixels; w->old_back = w->back;
    w->surface = fd; w->info = info; w->pixels = pixels; w->back = back;
    w->damage_count=0;
    w->replacement = 1; w->configure_serial = w->request_serial; w->request_serial = 0; w->damaged = 0;
    w->old_zoomed = w->ui->zoomed; w->ui->zoomed = w->request_zoomed;
    du_resize(w->ui,back,logical_w,logical_h);
    return 0;
fail: {
    int error = errno ? errno : EINVAL;
    if (pixels) munmap(pixels,info.allocation_bytes);
    free(back); close(fd); errno = error; return -1;
} }

static void add_damage(struct du_window *w, struct du_rect r)
{
    if (!w->damaged) w->damage_count=0;
    du_region_add(w->damages,&w->damage_count,r);
    if (!w->damaged) { w->damage = r; w->damaged = 1; return; }
    int x = w->damage.x < r.x ? w->damage.x : r.x, y = w->damage.y < r.y ? w->damage.y : r.y;
    int right = w->damage.x + w->damage.w > r.x + r.w ? w->damage.x + w->damage.w : r.x + r.w;
    int bottom = w->damage.y + w->damage.h > r.y + r.h ? w->damage.y + w->damage.h : r.y + r.h;
    w->damage = (struct du_rect){x, y, right - x, bottom - y};
}

/* fx-deskaccel round 3: the du_scroll calls since the last present, as
 * DESK_SCROLL (apps/desktop/protocol.h), the ScrollWindowEx hint (Windows 98:
 * a screen-to-screen BitBlt in the display driver). Each is replayed on the
 * shared surface first, exactly as du_scroll moved the back buffer, so the
 * moved rows compare equal below and are not damaged; then queued, before
 * this present's DAMAGE. The desktop proves every row it copies against the
 * surface; a refused queue leaves the moved rows as damage. Scaled (DPI)
 * surfaces and replacements present whole and send none. */
static void present_scrolls(struct du_window *w, int width, int height)
{
    struct du_ui *u = w->ui;
    unsigned count = u->scroll_note_lost ? 0 : u->scroll_note_count;
    u->scroll_note_count = 0; u->scroll_note_lost = 0;
    if (w->replacement || (w->dpi && w->dpi != 96) || u->canvas.width != width || u->canvas.height != height) return;
    for (unsigned i = 0; i < count; i++) {
        struct du_scroll_note n = u->scroll_notes[i];
        struct du_rect d = n.dest;
        if (d.w <= 0 || d.h <= 0 || d.x < 0 || d.y < 0 || d.x + d.w > width || d.y + d.h > height ||
            d.x - n.dx < 0 || d.y - n.dy < 0 || d.x - n.dx + d.w > width || d.y - n.dy + d.h > height) continue;
        for (int k = 0; k < d.h; k++) {
            int y = n.dy > 0 ? d.y + d.h - 1 - k : d.y + k;
            memmove(w->pixels + (size_t)y * width + d.x, w->pixels + (size_t)(y - n.dy) * width + d.x - n.dx,
                    (size_t)d.w * 4);
        }
        struct ciuki_message m; desk_message(&m, DESK_SCROLL, 4 + DESK_SCROLL_BYTES);
        desk_put32(m.data + 4, (uint32_t)d.x); desk_put32(m.data + 8, (uint32_t)d.y);
        desk_put32(m.data + 12, (uint32_t)d.w); desk_put32(m.data + 16, (uint32_t)d.h);
        desk_put32(m.data + 20, (uint32_t)n.dx); desk_put32(m.data + 24, (uint32_t)n.dy);
        if (queue(w, &m)) add_damage(w, d);
    }
}
/* fx-explorerperf round 4: the damage of a large rendered region is the changed parts, not their bounding box. A
 * folder's revisit repaints every visible row (all of them differ), yet in the T23 twin only 47 of the 239 kpx of its
 * bounding box changed (glyphs and icons; the column gaps and the lines between text rows keep their pixels), and a
 * type-ahead step in a 4,000-row list changed 8 of 217 kpx. Uploading and composing the box cost 7.1 ms of the T23's
 * frame (7.46 ns/B). The ListView model: only what changed is invalidated (Microsoft Learn, LVM_REDRAWITEMS /
 * ListView_RedrawItems), and the desktop keeps a region of up to DESK_DAMAGE_MAX boxes.
 * Exact by construction: a column range is left out only after it compared equal (memcmp) on every changed line of
 * the region, and a line of a column only when it compares equal there; the spans are copied after the analysis.
 *   1. columns: the region's changed span is cut at gaps of at least SPLIT_GAP pixels that are unchanged in up to
 *      SPLIT_SAMPLES sampled lines (candidates) and then on every changed line (verified; a line that changes inside
 *      a candidate adds its changed pixels and the candidate is looked at again);
 *   2. per column, its changed lines, merged across up to SPLIT_MERGE unchanged ones (a text row's leading);
 *   3. at most `limit` boxes (the frame's other regions and two messages to spare fit the transmit ring): else one box
 *      per column, adjacent columns merged across their narrowest gaps; none of it when the split would save less
 *      than an eighth of the box. Linear in the region's pixels; the merges are over at most SPLIT_COLUMNS columns. */
#define SPLIT_MIN 32768     /* pixels: smaller regions are damaged as one box (and keep their exact bounds) */
#define SPLIT_LINES 2048    /* the surface limit (desk_surface_valid) */
#define SPLIT_GAP 3
#define SPLIT_SAMPLES 8
#define SPLIT_MERGE 20
#define SPLIT_RECTS 12
#define SPLIT_COLUMNS 48
static DU_PROCESS_LOCAL int16_t split_a[SPLIT_LINES], split_b[SPLIT_LINES];   /* per line of the region: first and last changed x, -1: none */
static DU_PROCESS_LOCAL uint8_t split_cov[SPLIT_LINES];                       /* per column: changed in a sampled or refining line */
static DU_PROCESS_LOCAL struct du_rect split_out[SPLIT_RECTS], split_col[SPLIT_COLUMNS];
static int split_line_changed(const uint32_t *src, const uint32_t *dst, int a, int b, int x0, int x1)
{
    if (a < 0 || a >= x1 || b < x0) return 0;
    if (a >= x0 || b < x1) return 1;   /* a and b are changed pixels */
    return memcmp(src + x0, dst + x0, (size_t)(x1 - x0) * 4) != 0;
}
static struct du_rect split_cover(struct du_rect p, struct du_rect q)
{
    int x = p.x < q.x ? p.x : q.x, y = p.y < q.y ? p.y : q.y;
    int rr = p.x + p.w > q.x + q.w ? p.x + p.w : q.x + q.w, bb = p.y + p.h > q.y + q.h ? p.y + p.h : q.y + q.h;
    return (struct du_rect){x, y, rr - x, bb - y};
}
/* The boxes covering the changed pixels of lines from..to-1 (split_a/split_b filled, indexed from the region's top
 * line `base`), into split_out; 0 when the region is better damaged as one box. */
static unsigned split_region(const uint32_t *back, const uint32_t *pixels, int width, int base, int from, int to, unsigned limit)
{
    int bx0 = width, bx1 = -1, changed = 0;
    for (int y = from; y < to; y++) if (split_a[y - base] >= 0) {
        if (split_a[y - base] < bx0) bx0 = split_a[y - base];
        if (split_b[y - base] > bx1) bx1 = split_b[y - base];
        changed++;
    }
    int bw = bx1 - bx0 + 1;
    if (!changed || bw < 2 * SPLIT_GAP + 2 || limit < 2) return 0;
    /* 1. candidate gaps from sampled changed lines, verified (and refined) on every changed line */
    memset(split_cov, 0, (size_t)bw);
    int samples = changed < SPLIT_SAMPLES ? changed : SPLIT_SAMPLES, seen = 0, next = 0, taken = 0;
    for (int y = from; y < to && taken < samples; y++) {
        if (split_a[y - base] < 0) continue;
        if (seen++ != next) continue;
        const uint32_t *src = back + (size_t)y * width, *dst = pixels + (size_t)y * width;
        for (int x = split_a[y - base]; x <= split_b[y - base]; x++) if (src[x] != dst[x]) split_cov[x - bx0] = 1;
        taken++; next = samples > 1 ? (int)((int64_t)taken * (changed - 1) / (samples - 1)) : changed;
    }
    unsigned columns = 0; int column0 = bx0, x = bx0;
    for (;;) {
        while (x <= bx1 && split_cov[x - bx0]) x++;
        int g0 = x; while (x <= bx1 && !split_cov[x - bx0]) x++;
        int g1 = x, last = g0 > bx1 || g1 > bx1, verified = 0;
        if (!last && g0 > column0 && g1 - g0 >= SPLIT_GAP) {
            verified = 1;
            for (int y = from; y < to && verified; y++) {
                const uint32_t *src = back + (size_t)y * width, *dst = pixels + (size_t)y * width;
                if (!split_line_changed(src, dst, split_a[y - base], split_b[y - base], g0, g1)) continue;
                for (int k = g0; k < g1; k++) if (src[k] != dst[k]) split_cov[k - bx0] = 1;
                verified = 0;
            }
            if (!verified) { x = g0; continue; }
        }
        if (!last && !verified) continue;
        if (columns == SPLIT_COLUMNS) return 0;
        split_col[columns++] = (struct du_rect){column0, 0, (last ? bx1 + 1 : g0) - column0, 0};
        if (last) break;
        column0 = g1;
    }
    /* 2. per column, its changed lines (merged across short unchanged runs); 3. the bound */
    unsigned n = 0; int over = 0;
    for (unsigned c = 0; c < columns; c++) {
        int cx0 = split_col[c].x, cx1 = cx0 + split_col[c].w, run0 = -1, end = -1, first = -1, final = -1;
        for (int y = from; y < to; y++) {
            if (!split_line_changed(back + (size_t)y * width, pixels + (size_t)y * width, split_a[y - base], split_b[y - base], cx0, cx1)) continue;
            if (first < 0) first = y;
            final = y;
            if (run0 >= 0 && y - end > SPLIT_MERGE) {
                if (n < limit) split_out[n++] = (struct du_rect){cx0, run0, cx1 - cx0, end - run0 + 1}; else over = 1;
                run0 = -1;
            }
            if (run0 < 0) run0 = y;
            end = y;
        }
        if (run0 >= 0) { if (n < limit) split_out[n++] = (struct du_rect){cx0, run0, cx1 - cx0, end - run0 + 1}; else over = 1; }
        split_col[c].y = first; split_col[c].h = first < 0 ? 0 : final - first + 1;
    }
    if (!over) return n;
    /* too many: one box per column, the adjacent pair with the narrowest gap merged until they fit */
    n = 0;
    for (unsigned c = 0; c < columns; c++) if (split_col[c].h) split_col[n++] = split_col[c];
    while (n > limit) {
        unsigned best = 0; int gap = INT32_MAX;
        for (unsigned c = 0; c + 1 < n; c++) { int g = split_col[c + 1].x - (split_col[c].x + split_col[c].w); if (g < gap) { gap = g; best = c; } }
        split_col[best] = split_cover(split_col[best], split_col[best + 1]);
        memmove(split_col + best + 1, split_col + best + 2, (n - best - 2) * sizeof(*split_col)); n--;
    }
    memcpy(split_out, split_col, n * sizeof(*split_out));
    return n;
}
/* Copy only changed pixels from the back buffer and damage their bounds:
 * the compositor never sees a half-rendered frame and repaints little. */
void du_window_present(struct du_window *w)
{
    if (w->closed || w->swap_sent || w->present_pending) return;
    w->first_paint_safe=0;
    int width = (int)w->info.width, height = (int)w->info.height;
    present_scrolls(w, width, height);
    if(w->dpi && w->dpi!=96) {
        int lw=w->ui->canvas.width, lh=w->ui->canvas.height;
        int x0=width,y0=height,x1=-1,y1=-1;
        for(int y=0;y<height;y++) for(int x=0;x<width;x++) {
            uint32_t value=w->back[(size_t)(((2*y+1)*lh)/(2*height))*lw+((2*x+1)*lw)/(2*width)];
            uint32_t *dst=w->pixels+(size_t)y*(w->info.stride/4)+x;
            if(*dst==value && !w->replacement) continue;
            *dst=value;
            if(x<x0) x0=x;
            if(y<y0) y0=y;
            if(x>x1) x1=x;
            if(y>y1) y1=y;
        }
        if(x1>=0) add_damage(w,(struct du_rect){x0,y0,x1-x0+1,y1-y0+1});
        return;
    }
    unsigned regions=w->present_rendered && !w->replacement ? w->ui->frame_count : 1;
    for (unsigned n=0;n<regions;n++) {
        struct du_rect r=w->present_rendered && !w->replacement ? w->ui->frames[n] : (struct du_rect){0,0,width,height};
        r=du_intersection(r,(struct du_rect){0,0,width,height});
        int left=r.x, right=r.x+r.w, top=r.y, bottom=r.y+r.h;
        int x0=width, x1=-1, y0=height, y1=-1;
        /* fx-explorerperf round 4: a large region is analysed before its spans are copied (split_region). The boxes
         * of one frame fit the transmit ring with this present's other regions (one box each) and two messages to
         * spare, so they go out in the same turn: the desktop never composes half of a frame's damage. */
        int budget=DU_TX_MAX-2-(int)(w->damaged ? w->damage_count : 0)-(int)(regions-n-1);
        if (budget>SPLIT_RECTS) budget=SPLIT_RECTS;
        int split=!w->replacement && budget>=2 && (int64_t)r.w*r.h>=SPLIT_MIN && r.h<=SPLIT_LINES && width<=INT16_MAX;
        for (int y=top;y<bottom && left<right;y++) {
            uint32_t *src=w->back+(size_t)y*width, *dst=w->pixels+(size_t)y*width;
            if (!memcmp(src+left,dst+left,(size_t)(right-left)*4)) { if (split) split_a[y-top]=split_b[y-top]=-1; continue; }
            int a=left,b=right-1;
            while (src[a]==dst[a]) a++;
            while (src[b]==dst[b]) b--;
            if (split) { split_a[y-top]=(int16_t)a; split_b[y-top]=(int16_t)b; }
            else memcpy(dst+a,src+a,(size_t)(b-a+1)*4);
            if (a<x0) x0=a;
            if (b>x1) x1=b;
            if (y<y0) y0=y;
            y1=y;
        }
        if (x1<0) continue;
        if (!split) { add_damage(w,(struct du_rect){x0,y0,x1-x0+1,y1-y0+1}); continue; }
        unsigned boxes=split_region(w->back,w->pixels,width,top,y0,y1+1,(unsigned)budget);
        int64_t area=0; for (unsigned k=0;k<boxes;k++) area+=(int64_t)split_out[k].w*split_out[k].h;
        if (!boxes || area*8>(int64_t)(x1-x0+1)*(y1-y0+1)*7) add_damage(w,(struct du_rect){x0,y0,x1-x0+1,y1-y0+1});
        else for (unsigned k=0;k<boxes;k++) add_damage(w,split_out[k]);
        for (int y=y0;y<=y1;y++) if (split_a[y-top]>=0)
            memcpy(w->pixels+(size_t)y*width+split_a[y-top],w->back+(size_t)y*width+split_a[y-top],(size_t)(split_b[y-top]-split_a[y-top]+1)*4);
    }
    if (w->replacement) {
        w->damage_count=0; w->damaged=0; add_damage(w,(struct du_rect){0,0,width,height});
    }
}

int du_window_queue(struct du_window *w, struct ciuki_message *m) { return queue(w, m); }

int du_window_ping(struct du_window *w, uint32_t serial)
{
    struct ciuki_message m;
    desk_message(&m, DESK_PING, 8); desk_put32(m.data + 4, serial);
    return queue(w, &m);
}

int du_window_move(struct du_window *w, int x, int y)
{
    struct ciuki_message m;
    desk_message(&m, DESK_MOVE, 12); desk_put32(m.data + 4, (uint32_t)x); desk_put32(m.data + 8, (uint32_t)y);
    return queue(w, &m);
}

int du_window_set_flags(struct du_window *w, unsigned flags)
{
    if (flags & ~(DU_WINDOW_TOPMOST|DU_WINDOW_TOPMOST_MENU|DU_WINDOW_DETACHED)) { errno=EINVAL; return -1; }
    struct ciuki_message m; desk_message(&m,DESK_SET_WINDOW_FLAGS,8);
    desk_put32(m.data+4,flags); return queue(w,&m);
}

static void power_answer(struct du_window *w, int answer)
{
    struct ciuki_message m; desk_message(&m,DESK_POWER_REPLY,12);
    desk_put32(m.data+4,w->power_serial); desk_put32(m.data+8,(uint32_t)answer);
    w->power_reply_pending=queue(w,&m) ? answer+1 : 0;
}
/* G3 session states: 0 none, 1 inside the query callback, 2 the program
 * asks the user, 3 agreed (waiting for END_SESSION). */
enum { SESSION_NONE, SESSION_QUERY, SESSION_ASKING, SESSION_AGREED };
static void session_answer(struct du_window *w, int answer)
{
    w->session = answer == DU_SESSION_AGREE ? SESSION_AGREED : answer == DU_SESSION_ASKING ? SESSION_ASKING : SESSION_NONE;
    struct ciuki_message m; desk_message(&m, DESK_SESSION_ANSWER, 12);
    desk_put32(m.data + 4, w->session_serial); desk_put32(m.data + 8, (uint32_t)answer);
    if (queue(w, &m)) w->session_reply_pending = answer + 1;
    else w->session_reply_pending = 0;
}
void du_window_session_reply(struct du_window *w, int agree)
{ if (w->session == SESSION_ASKING) session_answer(w, agree ? DU_SESSION_AGREE : DU_SESSION_VETO); }
void du_window_close_reply(struct du_window *w, int later)
{
    if (w->session == SESSION_QUERY || w->session == SESSION_ASKING) {
        if (!later) session_answer(w, DU_SESSION_VETO);   /* the user cancelled the prompt */
        return;
    }
    w->close_reply_pending=later ? 2 : 1;
}
void du_window_close(struct du_window *w)
{
    /* The program's own close during a query (its prompt answered Yes or
     * No) agrees: the window stays until END_SESSION. */
    if (w->session == SESSION_QUERY || w->session == SESSION_ASKING) { session_answer(w, DU_SESSION_AGREE); return; }
    if (w->session == SESSION_AGREED) return;
    if (!w->closing) w->closing = 1;
    du_release(w->ui);
}

int du_window_accept_files(struct du_window *w, int on)
{
    struct ciuki_message m;
    desk_message(&m, DESK_ACCEPT_FILES, 8); desk_put32(m.data + 4, on ? 1u : 0u);
    if (queue(w, &m)) return -1;
    w->accept_files = on != 0;
    return 0;
}

int du_window_set_title(struct du_window *w, const char *title)
{
    size_t n = title ? strlen(title) : 0;
    if (!n || n > DESK_TITLE_MAX) { errno = EINVAL; return -1; }
    if (!desk_utf8_valid((const uint8_t *)title,(unsigned)n)) { errno = EINVAL; return -1; }
    struct ciuki_message msg;
    desk_message(&msg, DESK_SET_TITLE, 8 + (unsigned)n);
    desk_put32(msg.data + 4, (uint32_t)n); memcpy(msg.data + 8, title, n);
    return queue(w, &msg);
}

/* fx-notify: Notify and CloseNotification on the window's channel. */
uint32_t ciuki_notify(struct du_window *w, const struct ciuki_notification *n)
{
    if (!w || !n || w->closed) { errno = EINVAL; return 0; }
    uint32_t serial = n->replaces_id ? n->replaces_id : ++w->notify_serial;
    if (!serial) serial = ++w->notify_serial;
    struct desk_notify_request r = {.serial = serial, .replaces = n->replaces_id, .urgency = (uint32_t)n->urgency,
        .flags = n->flags, .timeout_ms = n->timeout_ms, .app = n->app_name, .icon = n->icon, .category = n->category,
        .summary = n->summary, .body = n->body, .action_count = n->action_count};
    for (unsigned k = 0; k < 2; k++) { r.action_key[k] = n->action_key[k]; r.action_label[k] = n->action_label[k]; }
    if (n->urgency < 0) { errno = EINVAL; return 0; }
    struct ciuki_message m[DESK_NOTIFY_MESSAGES];
    int count = desk_notify_messages(&r, m);
    if (count < 0) { errno = EINVAL; return 0; }
    if (w->count + (unsigned)count > DU_TX_MAX && flush(w)) return 0;
    if (w->count + (unsigned)count > DU_TX_MAX) { errno = EAGAIN; return 0; }
    for (int k = 0; k < count; k++) if (queue(w, &m[k])) return 0;
    (void)flush(w);
    return serial;
}
int ciuki_notify_close(struct du_window *w, uint32_t id)
{
    if (!w || !id) { errno = EINVAL; return -1; }
    struct ciuki_message m;
    desk_message(&m, DESK_NOTIFY, 12);
    desk_put32(m.data + 4, id); desk_put32(m.data + 8, DESK_NOTIFY_CLOSE);
    return queue(w, &m);
}

/* ---- fx-owned-dialogs: the dialog's own owned window -------------------
 * Windows 98 (docs/design/owned-windows.md): DialogBox, MessageBox,
 * PropertySheet and the common dialogs are top-level windows owned by the
 * calling window: never clipped by it, always above it, centred on it,
 * without a taskbar button, hidden and closed with it; a modal one disables
 * it. The toolkit keeps one current dialog per window (u->dialog); this glue
 * gives each dialog its own window (protocol.h DESK_OWNED_WINDOW) and routes
 * that window's input and paint to the dialog's view.
 * fx-owned-dialogs-2: the dialogs stacked below the current one keep their
 * windows (w->owned_levels, each owned by the one below it, the first by the
 * main window), and menus, combo lists, tooltips and What's This? text get
 * pop-up windows that never take the activation (w->owned_popups). */
static int owned_queue(struct du_window *w, const struct du_owned *o, struct ciuki_message *m)
{ m->data[3] = (uint8_t)o->n; return queue(w, m); }
static int owned_popup(const struct du_dialog *d) { return !d->count && d->on_draw; }
static void owned_free(struct du_owned *o)
{
    if (o->pixels) munmap(o->pixels, o->info.allocation_bytes);
    if (o->surface >= 0) close(o->surface);
    free(o->back);
    o->pixels = o->back = NULL; o->surface = -1;
}
static struct du_owned *owned_find(struct du_window *w, unsigned n)
{
    if (!n) return NULL;
    if (w->owned.state > 0 && w->owned.n == n) return &w->owned;
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) if (w->owned_levels[k].state > 0 && w->owned_levels[k].n == n) return &w->owned_levels[k];
    for (unsigned k = 0; k < DU_POPUPS; k++) if (w->owned_popups[k].state > 0 && w->owned_popups[k].n == n) return &w->owned_popups[k];
    for (unsigned k = 0; k < DU_TOOLS; k++) if (w->owned_tools[k].state > 0 && w->owned_tools[k].n == n) return &w->owned_tools[k];
    return NULL;
}
/* A number no open window uses and none waits for its CLOSED: a late CLOSED
 * of a closed window never ends its successor. */
static unsigned owned_number(struct du_window *w)
{
    for (unsigned pass = 0; pass < 2; pass++) {
        for (unsigned k = 0; k < DESK_OWNED_MAX; k++) {
            unsigned n = (w->owned_next + k) % DESK_OWNED_MAX + 1;
            if (owned_find(w, n) || (w->owned_closing & (1ull << n))) continue;
            w->owned_next = n;
            return n;
        }
        w->owned_closing = 0;   /* answers lost with a window the desktop closed itself */
    }
    return 0;
}
static void owned_close(struct du_window *w, struct du_owned *o)
{
    if (o->state <= 0) return;
    struct ciuki_message m; desk_message(&m, DESK_CLOSE, 4);
    if (owned_queue(w, o, &m)) { (void)flush(w); (void)owned_queue(w, o, &m); }
    w->owned_closing |= 1ull << o->n;
    /* The current dialog's canvas goes with it (not a parent's that came back). */
    if (w->ui->dialog_canvas.pixels && w->ui->dialog_canvas.pixels == o->back) du_dialog_window(w->ui, NULL, 0, 0);
    if (o->popup.kind) du_popup_placed(o->popup_ui ? o->popup_ui : w->ui, &o->popup, INT_MIN, INT_MIN);
    owned_free(o);
    o->state = 0; o->popup = (struct du_popup_box){0}; o->popup_ui = NULL;
}
static size_t owned_title(char *out, const char *title)
{
    /* At most DESK_TITLE_MAX bytes, cut at a UTF-8 boundary; never empty. */
    size_t n = strlen(title);
    if (n > DESK_TITLE_MAX) { n = DESK_TITLE_MAX; while (n && ((unsigned char)title[n] & 0xc0) == 0x80) n--; }
    size_t k = 0;
    for (size_t i = 0; i < n; i++) out[k++] = (unsigned char)title[i] < 32 ? ' ' : title[i];
    if (!k) out[k++] = ' ';
    out[k] = 0;
    return k;
}
static int physical(const struct du_window *w, int logical) { return (logical * (int)w->dpi) / 96; }
/* Create window o: its surface, back buffer, OWNED_WINDOW and CREATE_WINDOW.
 * at: place it at (x, y) of its owner's client area (alt: where it goes when
 * it does not fit on the screen), else centred on the owner. */
static int owned_create(struct du_window *w, struct du_owned *o, int width, int height, unsigned owner, unsigned style,
                        int at, int x, int y, int alt_x, int alt_y, const char *title)
{
    if (width < 1 || height < 1 || width > DU_OWNED_MAX || height > DU_OWNED_MAX) { errno = EINVAL; return -1; }
    if (w->count + 3 > DU_TX_MAX) { errno = EAGAIN; return -1; }
    unsigned n = owned_number(w);
    if (!n) { errno = EMFILE; return -1; }
    int physical_w = (width * (int)w->dpi + 48) / 96, physical_h = (height * (int)w->dpi + 48) / 96;
    if (physical_w < 1) physical_w = 1;
    if (physical_h < 1) physical_h = 1;
    o->surface = ciuki_surface_create((uint32_t)physical_w, (uint32_t)physical_h, CIUKI_SURFACE_XRGB8888);
    if (o->surface < 0) return -1;
    if (ciuki_surface_info(o->surface, &o->info) || !desk_surface_valid(&o->info)) { owned_free(o); errno = EIO; return -1; }
    o->pixels = ciuki_surface_map(o->surface, PROT_READ | PROT_WRITE);
    if (o->pixels == MAP_FAILED) { o->pixels = NULL; owned_free(o); return -1; }
    for (size_t k = 0, count = (size_t)o->info.stride / 4 * o->info.height; k < count; k++) o->pixels[k] = DU_FACE;
    o->back = malloc((size_t)width * (size_t)height * 4);
    if (!o->back) { owned_free(o); errno = ENOMEM; return -1; }
    /* Dismissal can free o before a blocked CREATE reaches the desktop. */
    int queued_surface = fcntl(o->surface, F_DUPFD_CLOEXEC, 0);
    if (queued_surface < 0) { int error = errno; owned_free(o); errno = error; return -1; }
    o->width = width; o->height = height; o->damaged = 0; o->cursor_sent = ~0u;
    o->sent_caret = (struct du_rect){0};
    o->style = style; o->owner = owner; o->n = n;
    struct ciuki_message m;
    unsigned alternate = at && (alt_x != x || alt_y != y);
    desk_message(&m, DESK_OWNED_WINDOW, alternate ? 28 : at ? 20 : 12);
    desk_put32(m.data + 4, owner); desk_put32(m.data + 8, style);
    if (at) {   /* DialogBox template coordinates: the owner's client area */
        desk_put32(m.data + 12, (uint32_t)physical(w, x)); desk_put32(m.data + 16, (uint32_t)physical(w, y));
    }
    if (alternate) { desk_put32(m.data + 20, (uint32_t)physical(w, alt_x)); desk_put32(m.data + 24, (uint32_t)physical(w, alt_y)); }
    (void)owned_queue(w, o, &m);
    char text[DESK_TITLE_MAX + 1]; size_t len = owned_title(text, title);
    snprintf(o->title, sizeof(o->title), "%s", title);
    desk_message(&m, DESK_CREATE_WINDOW, 44 + (unsigned)len);
    desk_put32(m.data + 4, (uint32_t)physical_w); desk_put32(m.data + 8, (uint32_t)physical_h); desk_put32(m.data + 12, (uint32_t)len);
    memcpy(m.data + 16, text, len); m.fd_count = 1; m.fds[0] = queued_surface;
    (void)owned_queue(w, o, &m);
    o->state = 1;
    return 0;
}
static unsigned dialog_style(const struct du_dialog *d)
{ return owned_popup(d) ? DESK_V3_POPUP : (d->modeless ? 0 : DESK_V3_MODAL) | (d->help_button ? DESK_V3_CONTEXTHELP : 0); }
static void dialog_size(const struct du_dialog *d, int *width, int *height)
{
    int popup = owned_popup(d), b = DESK_FRAME_BORDER, t = DESK_FRAME_TITLE;
    *width = popup ? d->box.w : d->box.w - 2 * b; *height = popup ? d->box.h : d->box.h - t - b;
}
/* Publish fallback visibility in the same turn; retry only on queue pressure. */
static void owned_fallback_show(struct du_window *w)
{
    if (!w->dialog_fallback_pending) return;
    char title[DESK_TITLE_MAX+1]; owned_title(title,w->ui->dialog.title);
    if (du_window_set_title(w,title) || du_window_set_flags(w,0)) return;
    w->dialog_fallback_pending=0;
}
/* Every dialog goes back inside the main window (the desktop refused or
 * lost one of their windows): centred, or where a pop-up asked to be. */
static void owned_fallback(struct du_window *w)
{
    struct du_ui *u = w->ui; struct du_owned *o = &w->owned; struct du_dialog *d = &u->dialog;
    int popup = o->state > 0 && owned_popup(d);
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) {
        struct du_owned *l = &w->owned_levels[k];
        if (l->state > 0) owned_close(w, l);
        if (k < u->dialog_depth) {   /* a parent: centred in the window too */
            u->dialog_stack[k]->shown = 0; u->dialog_stack[k]->canvas = (struct du_canvas){0};
            du_dialog_level_swap(u, k);
            if (!owned_popup(d))
                du_dialog_shift(u, (u->canvas.width - d->box.w) / 2 - d->box.x, (u->canvas.height - d->box.h) / 2 - d->box.y);
            du_dialog_level_swap(u, k);
        }
    }
    if (o->state > 0) owned_close(w, o);
    du_dialog_window(u, NULL, 0, 0);
    owned_free(o);
    u->dialog_owned = 0; o->state = -1;
    if (u->dialog_only) w->dialog_fallback_pending=1;
    if (d->kind) {
        if (popup) du_dialog_shift(u, o->origin_x - d->box.x, o->origin_y - d->box.y);
        else if (!owned_popup(d)) du_dialog_shift(u, (u->canvas.width - d->box.w) / 2 - d->box.x, (u->canvas.height - d->box.h) / 2 - d->box.y);
    }
    u->dirty = 1;
    owned_fallback_show(w);
}
static int owned_open(struct du_window *w)
{
    struct du_ui *u = w->ui; struct du_owned *o = &w->owned; struct du_dialog *d = &u->dialog;
    int popup = owned_popup(d), width, height;
    dialog_size(d, &width, &height);
    /* fx-owned-dialogs-2: a dialog of a dialog is owned by that dialog's window. */
    unsigned owner = u->dialog_depth && w->owned_levels[u->dialog_depth - 1].state > 0 ? w->owned_levels[u->dialog_depth - 1].n : 0;
    int screen=popup && d->popup==2;
    if (screen && w->count+4>DU_TX_MAX) { errno=EAGAIN; return -1; }
    if (owned_create(w, o, width, height, owner, dialog_style(d), popup && !screen, d->box.x, d->box.y, d->box.x, d->box.y, d->title)) return -1;
    if (screen) {
        struct ciuki_message move; desk_message(&move,DESK_MOVE,12);
        desk_put32(move.data+4,(uint32_t)d->box.x); desk_put32(move.data+8,(uint32_t)d->box.y);
        (void)owned_queue(w,o,&move);
    }
    o->serial = d->serial; o->popup = (struct du_popup_box){0};
    o->origin_x = d->box.x; o->origin_y = d->box.y;
    if (popup) du_dialog_shift(u, -d->box.x, -d->box.y);
    du_dialog_window(u, o->back, width, height);
    return 0;
}
/* Bring the owned windows in line with the dialog stack: one window per
 * dialog, the ones below the current dialog kept with their state. */
static void owned_sync(struct du_window *w)
{
    struct du_ui *u = w->ui; struct du_dialog *d = &u->dialog;
    owned_fallback_show(w);
    if (!u->dialog_owned || w->owned.state < 0) return;
    struct du_owned old[DU_DIALOG_DEPTH + 1], fresh[DU_DIALOG_DEPTH + 1];
    int used[DU_DIALOG_DEPTH + 1] = {0};
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) old[k] = w->owned_levels[k];
    old[DU_DIALOG_DEPTH] = w->owned;
    for (unsigned k = 0; k <= DU_DIALOG_DEPTH; k++) { memset(&fresh[k], 0, sizeof(fresh[k])); fresh[k].surface = -1; }
    unsigned depth = u->dialog_depth < DU_DIALOG_DEPTH ? u->dialog_depth : DU_DIALOG_DEPTH;
    for (unsigned k = 0; k <= depth; k++) {
        unsigned want = k < depth ? u->dialog_stack[k]->dialog.serial : d->kind ? d->serial : 0;
        if (!want) continue;
        for (unsigned j = 0; j <= DU_DIALOG_DEPTH; j++) {
            if (used[j] || old[j].state <= 0 || old[j].serial != want) continue;
            if (k == depth) {   /* the current dialog: a new size or style is a new window */
                int width, height; dialog_size(d, &width, &height);
                if (width != old[j].width || height != old[j].height || dialog_style(d) != old[j].style) break;
                if (owned_popup(d) && (d->box.x || d->box.y)) break;   /* a rebuilt pop-up asks for a new place */
            }
            fresh[k == depth ? DU_DIALOG_DEPTH : k] = old[j]; used[j] = 1; break;
        }
    }
    for (unsigned j = 0; j <= DU_DIALOG_DEPTH; j++) if (old[j].state > 0 && !used[j]) owned_close(w, &old[j]);
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) w->owned_levels[k] = fresh[k];
    w->owned = fresh[DU_DIALOG_DEPTH];
    struct du_owned *o = &w->owned;
    if (o->state > 0 && strcmp(o->title, d->title) && w->count < DU_TX_MAX) {
        char title[DESK_TITLE_MAX + 1]; size_t len = owned_title(title, d->title);
        struct ciuki_message m; desk_message(&m, DESK_SET_TITLE, 8 + (unsigned)len);
        desk_put32(m.data + 4, (uint32_t)len); memcpy(m.data + 8, title, len);
        if (!owned_queue(w, o, &m)) snprintf(o->title, sizeof(o->title), "%s", d->title);
    }
    if (d->kind && !o->state && owned_open(w)) {
        if (errno == EAGAIN) return;   /* the queue is full: next turn */
        fprintf(stderr, "[deskui] owned dialog window failed: %s\n", strerror(errno));
        /* Creation failed before an owned number existed. Do not synthesize
         * a live dialog: closing owned number zero would close the owner. */
        owned_fallback(w);
    }
}
/* fx-owned-dialogs-2: menus, lists and tips go back inside their windows
 * (of the main window, or of tool window `tool`'s view when not NULL). */
static void popups_fallback(struct du_window *w, struct du_ui *view)
{
    struct du_ui *u = view ? view : w->ui;
    for (unsigned k = 0; k < DU_POPUPS; k++) {
        struct du_owned *o = &w->owned_popups[k];
        if ((o->popup_ui ? o->popup_ui : w->ui) == u) owned_close(w, o);
    }
    u->popup_windows = 0;
    memset(u->popup_placed, 0, sizeof(u->popup_placed));
    u->dirty = 1; if (u->dialog_shown) u->dialog_dirty = 1;
}
/* One pop-up window per open menu level, combo list, tooltip and What's This?
 * text, owned by the window of the view it belongs to. fx-bc-ax8: the
 * pop-ups of a tool window's view (tool != NULL) are owned by that window. */
static void popups_sync_view(struct du_window *w, struct du_owned *tool)
{
    struct du_ui *u = tool ? tool->tool : w->ui, *key = tool ? tool->tool : NULL;
    if (!u || !u->popup_windows) return;
    struct du_popup_box want[DU_POPUPS];
    unsigned n = du_popups(u, want, DU_POPUPS), taken[DU_POPUPS] = {0};
    for (unsigned k = 0; k < DU_POPUPS; k++) {
        struct du_owned *o = &w->owned_popups[k];
        if (o->state <= 0 || o->popup_ui != key) continue;
        unsigned owner = 0; int keep = -1;
        for (unsigned j = 0; j < n && keep < 0; j++) {
            owner = tool ? tool->n : want[j].view && w->owned.state > 0 ? w->owned.n : 0;
            if (!taken[j] && want[j].key == o->popup.key && want[j].kind == o->popup.kind && want[j].level == o->popup.level &&
                want[j].box.w == o->width && want[j].box.h == o->height && owner == o->owner) keep = (int)j;
        }
        if (keep < 0) { owned_close(w, o); continue; }
        taken[keep] = 1; o->popup = want[keep];
    }
    for (unsigned j = 0; j < n; j++) {
        if (taken[j]) continue;
        if (tool && tool->state != 2) return;   /* its tool window comes first */
        if (!tool && want[j].view && w->owned.state <= 0) continue;   /* its dialog's window comes first */
        struct du_owned *o = NULL;
        for (unsigned k = 0; k < DU_POPUPS && !o; k++) if (w->owned_popups[k].state <= 0) o = &w->owned_popups[k];
        if (!o) { popups_fallback(w, key); return; }
        unsigned owner = tool ? tool->n : want[j].view ? w->owned.n : 0;
        /* fx-followups1: a tooltip fades in and out (the desktop's DESK_V3_TIP); menus and lists do not. */
        if (owned_create(w, o, want[j].box.w, want[j].box.h, owner,
                         DESK_V3_POPUP | DESK_OWNED_NOACTIVATE | (want[j].kind == DU_POPUP_TIP ? DESK_V3_TIP : 0), 1,
                         want[j].box.x, want[j].box.y, want[j].alt_x, want[j].alt_y, " ")) {
            if (errno == EAGAIN) return;   /* the queue is full: next turn */
            fprintf(stderr, "[deskui] pop-up window failed: %s\n", strerror(errno));
            popups_fallback(w, key); return;
        }
        o->popup = want[j]; o->serial = 0; o->popup_ui = key;
        u->popup_dirty = 1;
    }
}
static void popups_sync(struct du_window *w)
{
    popups_sync_view(w, NULL);
    for (unsigned k = 0; k < DU_TOOLS; k++) if (w->owned_tools[k].state > 0) popups_sync_view(w, &w->owned_tools[k]);
}
static void owned_present(struct du_owned *o)
{
    int width = (int)o->info.width, height = (int)o->info.height, lw = o->width, lh = o->height;
    int x0 = width, y0 = height, x1 = -1, y1 = -1;
    for (int y = 0; y < height; y++) {
        const uint32_t *src = o->back + (size_t)(((2 * y + 1) * lh) / (2 * height)) * lw;
        uint32_t *dst = o->pixels + (size_t)y * (o->info.stride / 4);
        for (int x = 0; x < width; x++) {
            uint32_t value = width == lw ? src[x] : src[((2 * x + 1) * lw) / (2 * width)];
            if (dst[x] == value) continue;
            dst[x] = value;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            y1 = y;
        }
    }
    if (x1 < 0) return;
    struct du_rect r = {x0, y0, x1 - x0 + 1, y1 - y0 + 1};
    if (!o->damaged) o->damage = r;
    else {
        int l = o->damage.x < r.x ? o->damage.x : r.x, t = o->damage.y < r.y ? o->damage.y : r.y;
        int rr = o->damage.x + o->damage.w > r.x + r.w ? o->damage.x + o->damage.w : r.x + r.w;
        int bb = o->damage.y + o->damage.h > r.y + r.h ? o->damage.y + o->damage.h : r.y + r.h;
        o->damage = (struct du_rect){l, t, rr - l, bb - t};
    }
    o->damaged = 1;
}
static void owned_damage(struct du_window *w, struct du_owned *o)
{
    if (!o->damaged || w->count >= DU_TX_MAX) return;
    struct ciuki_message m; desk_message(&m, DESK_DAMAGE, 24);
    desk_put32(m.data + 4, (uint32_t)o->damage.x); desk_put32(m.data + 8, (uint32_t)o->damage.y);
    desk_put32(m.data + 12, (uint32_t)o->damage.w); desk_put32(m.data + 16, (uint32_t)o->damage.h);
    if (!owned_queue(w, o, &m)) o->damaged = 0;
}
static void owned_cursor(struct du_window *w, struct du_owned *o, unsigned cursor)
{
    if (cursor == o->cursor_sent || w->count >= DU_TX_MAX) return;
    struct ciuki_message m; desk_message(&m, DESK_SET_CURSOR, 8); desk_put32(m.data + 4, cursor);
    if (!owned_queue(w, o, &m)) o->cursor_sent = cursor;
}
/* Paint, damage, cursor and caret of the owned windows (after the main window's). */
static void owned_turn(struct du_window *w, int dirty)
{
    struct du_ui *u = w->ui; struct du_owned *o = &w->owned;
    /* The dialogs below the current one: repainted when they change state. */
    for (unsigned k = 0; k < u->dialog_depth && k < DU_DIALOG_DEPTH; k++) {
        struct du_owned *l = &w->owned_levels[k];
        if (l->state != 2) continue;
        if (dirty || u->dialog_stack[k]->dirty) { du_render_dialog_level(u, k); owned_present(l); }
        owned_damage(w, l);
        owned_cursor(w, l, DESK_CURSOR_ARROW);
    }
    /* fx-bc-ax8: the tool windows, each with its own widget tree. */
    for (unsigned k = 0; k < DU_TOOLS; k++) {
        struct du_owned *t = &w->owned_tools[k];
        if (t->state != 2 || !t->tool) continue;
        if (dirty || t->tool->dirty) {
            t->tool->canvas = (struct du_canvas){t->back, t->width, t->height, {0, 0, t->width, t->height}};
            du_render(t->tool); owned_present(t);
        }
        owned_damage(w, t);
        owned_cursor(w, t, du_cursor_at(t->tool));
    }
    /* fx-owned-dialogs-2: the pop-ups (fx-bc-ax8: of every view). */
    for (unsigned k = 0; k < DU_POPUPS; k++) {
        struct du_owned *p = &w->owned_popups[k];
        if (p->state != 2) continue;
        struct du_ui *pu = p->popup_ui ? p->popup_ui : u;
        if (dirty || pu->popup_dirty) {
            struct du_canvas c = {p->back, p->width, p->height, {0, 0, p->width, p->height}};
            du_render_popup(pu, &p->popup, &c); owned_present(p);
        }
        owned_damage(w, p);
        owned_cursor(w, p, DESK_CURSOR_ARROW);
    }
    u->popup_dirty = 0;
    for (unsigned k = 0; k < DU_TOOLS; k++) if (w->owned_tools[k].tool) w->owned_tools[k].tool->popup_dirty = 0;
    if (o->state != 2) return;
    if (dirty || u->dialog_dirty) { du_render_dialog(u); owned_present(o); }
    owned_damage(w, o);
    int entered = du_view_enter(u);
    unsigned cursor = du_cursor_at(u);
    struct du_rect caret = du_active_text_caret(u);
    du_view_leave(u, entered);
    owned_cursor(w, o, cursor);
    if (caret.w > 0 && caret.h > 0) {
        int right = (int)((int64_t)(caret.x + caret.w) * o->info.width / o->width);
        int bottom = (int)((int64_t)(caret.y + caret.h) * o->info.height / o->height);
        caret.x = (int)((int64_t)caret.x * o->info.width / o->width);
        caret.y = (int)((int64_t)caret.y * o->info.height / o->height);
        caret.w = right > caret.x ? right - caret.x : 1; caret.h = bottom > caret.y ? bottom - caret.y : 1;
    } else caret = (struct du_rect){0};
    if ((caret.x != o->sent_caret.x || caret.y != o->sent_caret.y || caret.w != o->sent_caret.w || caret.h != o->sent_caret.h) && w->count < DU_TX_MAX) {
        struct ciuki_message m; desk_message(&m, DESK_TEXT_CARET, 20);
        desk_put32(m.data + 4, (uint32_t)caret.x); desk_put32(m.data + 8, (uint32_t)caret.y);
        desk_put32(m.data + 12, (uint32_t)caret.w); desk_put32(m.data + 16, (uint32_t)caret.h);
        if (!owned_queue(w, o, &m)) o->sent_caret = caret;
    }
}
static void owned_logical(const struct du_owned *o, struct ciuki_input_event *e)
{
    if (e->type != CIUKI_INPUT_MOTION || !o->info.width || !o->info.height) return;
    e->value = (int)(((int64_t)e->value * 2 + 1) * o->width / (2 * (int64_t)o->info.width));
    e->value2 = (int)(((int64_t)e->value2 * 2 + 1) * o->height / (2 * (int64_t)o->info.height));
}
/* fx-owned-dialogs-2: a message for a pop-up window. Its input is the input
 * of the view it belongs to (menus, lists and tips are that view's state, in
 * its coordinates): the menu loop sees the press, as with Windows' capture. */
static void popup_message(struct du_window *w, struct du_owned *o, struct desk_packet *p)
{
    struct du_ui *u = o->popup_ui ? o->popup_ui : w->ui, *view = o->popup_ui; struct ciuki_message m;
    int main_view = !view;
    switch (p->opcode) {
    case DESK_CONFIGURE:
        if ((p->flags & DESK_CONFIGURE_COMMITTED) && p->width == o->info.width && p->height == o->info.height) {
            o->state = 2; u->popup_dirty = 1;
        }
        if (p->index && w->dpi) {   /* where the desktop put it: the toolkit's geometry follows */
            int x = (p->x * 96) / (int)w->dpi, y = (p->y * 96) / (int)w->dpi;
            if (x != o->popup.at.x || y != o->popup.at.y) {
                du_popup_placed(u, &o->popup, x, y); o->popup.at.x = x; o->popup.at.y = y;
                du_invalidate(u, (struct du_rect){0, 0, u->canvas.width, u->canvas.height});
            }
        }
        break;
    case DESK_CLOSED:
        fprintf(stderr, "[deskui] pop-up window closed by the desktop (state %d)\n", o->state);
        o->state = 0; owned_free(o);   /* refused: menus, lists and tips go back inside the windows */
        popups_fallback(w, view);
        break;
    case DESK_PING:
        desk_message(&m, DESK_PONG, 8); desk_put32(m.data + 4, p->serial); (void)owned_queue(w, o, &m);
        break;
    case DESK_CLOSE_REQUEST: {   /* a press outside it: the menu loop ends */
        int entered = main_view && o->popup.view ? du_view_enter(u) : 0;
        du_popups_close(u);
        du_view_leave(u, entered);
        break;
    }
    case DESK_KEY: case DESK_MOTION: case DESK_BUTTON: {
        if (p->event.type == CIUKI_INPUT_RESYNC) break;
        owned_logical(o, &p->event);
        if (p->event.type == CIUKI_INPUT_MOTION) { p->event.value += o->popup.at.x; p->event.value2 += o->popup.at.y; }
        int entered = main_view && o->popup.view ? du_view_enter(u) : 0;
        if (!main_view || !o->popup.view || entered) du_input(u, &p->event);
        du_view_leave(u, entered);
        break;
    }
    default: break;
    }
}
/* A dialog below the current one: disabled by it, painted when its
 * activation changes, gone with the stack if the desktop closes it. */
static void level_message(struct du_window *w, struct du_owned *o, unsigned level, struct desk_packet *p)
{
    struct du_ui *u = w->ui; struct ciuki_message m;
    switch (p->opcode) {
    case DESK_CONFIGURE:
        if ((p->flags & DESK_CONFIGURE_COMMITTED) && p->width == o->info.width && p->height == o->info.height) o->state = 2;
        if (level < u->dialog_depth) u->dialog_stack[level]->dirty = 1;
        break;
    case DESK_FOCUS:
        if (level < u->dialog_depth) { u->dialog_stack[level]->focused = p->focused != 0; u->dialog_stack[level]->dirty = 1; }
        break;
    case DESK_CLOSED:
        fprintf(stderr, "[deskui] owned dialog window closed by the desktop (level %u)\n", level);
        o->state = 0; owned_free(o);
        owned_fallback(w);
        break;
    case DESK_PING:
        desk_message(&m, DESK_PONG, 8); desk_put32(m.data + 4, p->serial); (void)owned_queue(w, o, &m);
        break;
    default: break;   /* input: the dialog above it disables it */
    }
}
/* ---- fx-bc-ax8: persistent tool windows ---------------------------------
 * The floating control bars of an MFC frame (CMiniDockFrameWnd, a
 * WS_EX_TOOLWINDOW pop-up owned by the frame): their own widget tree, input
 * and paint; the program hears Close, a lost window, a caption double-click
 * and a move through the main ui (deskui.h du_tool_open). */
static void tool_lost(struct du_window *w, struct du_owned *o)
{
    struct du_ui *tool = o->tool; int id = o->tool_id;
    for (unsigned k = 0; k < DU_POPUPS; k++) if (w->owned_popups[k].popup_ui == tool) owned_close(w, &w->owned_popups[k]);
    if (o->state > 0) owned_close(w, o);
    owned_free(o);
    o->state = 0; o->tool = NULL; o->tool_id = 0;
    if (tool) { du_release(tool); tool->popup_windows = 0; }
    if (id) du_post(w->ui, DU_EV_ACTIVATE, id, 1);
}
static void tool_message(struct du_window *w, struct du_owned *o, struct desk_packet *p)
{
    struct du_ui *t = o->tool; struct ciuki_message m;
    switch (p->opcode) {
    case DESK_CONFIGURE: {
        if ((p->flags & DESK_CONFIGURE_COMMITTED) && p->width == o->info.width && p->height == o->info.height) {
            o->state = 2; if (t) t->dirty = 1;
        }
        if (p->index && w->dpi) {   /* where its frame is in the owner's client area */
            int x = (p->x * 96) / (int)w->dpi, y = (p->y * 96) / (int)w->dpi;
            if (x != o->origin_x || y != o->origin_y) {
                o->origin_x = x; o->origin_y = y;
                if (o->tool_id) du_post(w->ui, DU_EV_CHANGE, o->tool_id, 0);
            }
        }
        break;
    }
    case DESK_CLOSED:
        fprintf(stderr, "[deskui] tool window closed by the desktop (state %d)\n", o->state);
        o->state = 0;   /* already gone: no CLOSE */
        tool_lost(w, o);
        break;
    case DESK_PING:
        desk_message(&m, DESK_PONG, 8); desk_put32(m.data + 4, p->serial); (void)owned_queue(w, o, &m);
        break;
    case DESK_FOCUS:
        if (!t) break;
        if (!p->focused) du_popups_close(t);
        du_window_focus(t, p->focused != 0);
        break;
    case DESK_CLOSE_REQUEST:
        if (o->tool_id) du_post(w->ui, DU_EV_ACTIVATE, o->tool_id, 0);
        break;
    case DESK_OWNED_CAPTION:
        if (o->tool_id) du_post(w->ui, DU_EV_ACTIVATE, o->tool_id, 2);
        break;
    case DESK_KEY: case DESK_MOTION: case DESK_BUTTON:
        if (!t || p->event.type == CIUKI_INPUT_RESYNC) break;
        owned_logical(o, &p->event);
        du_input(t, &p->event);
        break;
    default: break;
    }
}
int du_tool_open(struct du_window *w, unsigned slot, struct du_ui *tool, int width, int height, int x, int y,
                 const char *title, int id)
{
    if (!w || slot >= DU_TOOLS || !tool || !id || !title || w->closed || w->closing) { errno = EINVAL; return -1; }
    for (unsigned k = 0; k < DU_TOOLS; k++)
        if (k != slot && w->owned_tools[k].state > 0 && w->owned_tools[k].tool == tool) { errno = EBUSY; return -1; }
    struct du_owned *o = &w->owned_tools[slot];
    if (o->state > 0) du_tool_close(w, slot);
    if (owned_create(w, o, width, height, 0, DESK_V3_TOOL, 1, x, y, x, y, title)) return -1;
    o->tool = tool; o->tool_id = id; o->origin_x = x; o->origin_y = y; o->serial = 0;
    o->popup = (struct du_popup_box){0}; o->popup_ui = NULL;
    /* The tool's view: its canvas is the window's back buffer; the program's
     * sounds, Help and input settings are the main window's. */
    struct du_ui *u = w->ui;
    tool->canvas = (struct du_canvas){o->back, width, height, {0, 0, width, height}};
    tool->sound = u->sound; tool->sound_ctx = u->sound_ctx;
    tool->help_open = u->help_open; tool->about_open = u->about_open; tool->help_ctx = u->help_ctx;
    tool->input_layout = u->input_layout; tool->input_blink_ms = u->input_blink_ms;
    tool->input_wheel_lines = u->input_wheel_lines; tool->input_double_ms = u->input_double_ms;
    tool->popup_windows = 1; tool->focused_window = 0; tool->dirty = 1;
    return 0;
}
void du_tool_close(struct du_window *w, unsigned slot)
{
    if (!w || slot >= DU_TOOLS) return;
    struct du_owned *o = &w->owned_tools[slot];
    o->tool_id = 0;   /* the program closed it: no notification */
    tool_lost(w, o);
}
int du_tool_state(const struct du_window *w, unsigned slot)
{ return w && slot < DU_TOOLS && w->owned_tools[slot].state > 0 ? w->owned_tools[slot].state : 0; }
int du_tool_place(const struct du_window *w, unsigned slot, int *x, int *y)
{
    if (!w || slot >= DU_TOOLS || w->owned_tools[slot].state <= 0) { errno = ENOENT; return -1; }
    if (x) *x = w->owned_tools[slot].origin_x;
    if (y) *y = w->owned_tools[slot].origin_y;
    return 0;
}
/* A message for an owned window (header byte 3). */
static void owned_message(struct du_window *w, struct desk_packet *p)
{
    struct du_ui *u = w->ui; struct du_owned *o = owned_find(w, p->owned);
    if (!o) {   /* a closed window's late traffic; its CLOSED frees its number */
        if (p->opcode == DESK_CLOSED && p->owned < 64) w->owned_closing &= ~(1ull << p->owned);
        return;
    }
    if (o >= w->owned_popups && o < w->owned_popups + DU_POPUPS) { popup_message(w, o, p); return; }
    if (o >= w->owned_tools && o < w->owned_tools + DU_TOOLS) { tool_message(w, o, p); return; }
    if (o != &w->owned) { level_message(w, o, (unsigned)(o - w->owned_levels), p); return; }
    struct ciuki_message m;
    switch (p->opcode) {
    case DESK_CONFIGURE:
        if ((p->flags & DESK_CONFIGURE_COMMITTED) && p->width == o->info.width && p->height == o->info.height) {
            o->state = 2; u->dialog_dirty = 1;
        }
        break;
    case DESK_CLOSED:
        /* Refused (no slot, no owner) or gone: the dialog stays usable inside the window. */
        fprintf(stderr, "[deskui] owned dialog window closed by the desktop (state %d)\n", o->state);
        owned_fallback(w);
        break;
    case DESK_PING:
        desk_message(&m, DESK_PONG, 8); desk_put32(m.data + 4, p->serial); (void)owned_queue(w, o, &m);
        break;
    case DESK_FOCUS: {
        int entered = du_view_enter(u);
        if (!p->focused) {
            du_pointer_release(u);
            /* fx-owned-dialogs-2: its menus and lists end with its activation (WM_CANCELMODE). */
            if (u->popup && u->popup_in_dialog) du_menu_close(u);
            /* A pop-up (WinHelp context pop-up) closes when it is deactivated. */
            if (u->dialog.kind && owned_popup(&u->dialog)) du_dialog_close(u);
        }
        u->focused_window=p->focused != 0;du_caret_restart(u);
        du_view_leave(u, entered);
        u->dialog_dirty = 1;
        break;
    }
    case DESK_CLOSE_REQUEST: {
        int entered = du_view_enter(u);
        du_dialog_cancel(u);
        du_view_leave(u, entered);
        break;
    }
    case DESK_V3_HELP: {   /* the "?" caption button: What's This? (SC_CONTEXTHELP) */
        int entered = du_view_enter(u);
        du_context_help(u, 1);
        du_view_leave(u, entered);
        u->dialog_dirty = 1;
        break;
    }
    case DESK_KEY: case DESK_MOTION: case DESK_BUTTON: {
        owned_logical(o, &p->event);
        int entered = du_view_enter(u);
        du_input(u, &p->event);
        du_view_leave(u, entered);
        break;
    }
    default: break;
    }
}
/* Input for the main window while a modal dialog window is open: its owner
 * is disabled (the desktop redirects activation); keys that were already on
 * their way go to the dialog, pointer input is dropped. */
static int owned_modal(const struct du_ui *u)
{ return u->dialog_shown && u->dialog.kind && !u->dialog.modeless && !owned_popup(&u->dialog); }

#include "areatest_observe.inc"
int du_window_turn(struct du_window *w, uint64_t now)
{
    if (w->ui) du_dialog_unpark(w->ui);   /* fx-nestdlg round 2 */
    if (w->closed) return 0;
    if (flush(w)) return -1;
    for (unsigned n = 0; n < 32 && w->count < DU_TX_MAX - 2; n++) {
        struct ciuki_message m;
        int r = next_message(w,&m);
        if (r < 0) { if (temporary_io(errno)) break; return connection_lost(w, errno, "transport"); }
        if (!r) {
            if (!w->closing) fprintf(stderr, "[deskui] desktop connection lost (EOF)\n");
            w->closed = 1; du_release(w->ui); return 0;
        }
        struct desk_packet p;
        if (!m.sender_pid || (w->server_pid && m.sender_pid != w->server_pid) ||
            m.data[0] != DESK_SHELL_VERSION || m.data[2] != DESK_RESIZE_MINOR || !desk_parse(&m, 0, NULL, &p)) {
            for (unsigned i=0;i<m.fd_count && i<4;i++) close(m.fds[i]);
            return connection_lost(w, EIO, "invalid protocol message");   /* l10n-ignore: stderr log reason */
        }
        for (unsigned i=0;i<m.fd_count && i<4;i++) close(m.fds[i]);
        w->server_pid = m.sender_pid;
        if (now > w->ui->now) w->ui->now = now;
        if (p.owned) { owned_message(w, &p); continue; }   /* fx-owned-dialogs */
        switch (p.opcode) {
        case DESK_CLIPBOARD_EVENT: du_clip_event(&p.clip); break;
        case DESK_SETTING_CHANGED:   /* fx-sshchk round 5: WM_SETTINGCHANGE */
            du_setting_note(p.index, p.flags, p.values[0]);   /* dialog.c keeps it for the dialogs */
            if (p.flags & DESK_SETTING_NOTIFY) {
                w->ui->dirty = 1;
                /* fx-sshchk round 7: the program hears the topic, as a Win32 window WM_SETTINGCHANGE */
                if (w->message) w->message(w, &p, w->user);
            }
            break;
        case DESK_NOTIFY_EVENT:
            if (w->notify_event) {
                struct ciuki_notify_event e = {.id = p.serial, .kind = p.flags,
                    .reason = p.flags == DESK_NOTIFY_CLOSED ? p.values[0] : 0,
                    .action = p.flags == DESK_NOTIFY_ACTION_INVOKED ? p.values[0] : 0};
                snprintf(e.key, sizeof(e.key), "%s", p.title);
                w->notify_event(w, &e, w->user);
            } else if (w->message) w->message(w, &p, w->user);
            break;
        case DESK_CONFIGURE:
            if (p.flags & DESK_CONFIGURE_COMMITTED) {
                if ((!w->configured ? p.serial != 0 : !w->swap_sent || p.serial != w->configure_serial) ||
                    p.width != w->info.width || p.height != w->info.height) goto protocol_error;
                if (w->configured) release_old(w);
                w->first_paint_safe=!w->configured && (p.flags & DESK_CONFIGURE_FIRST_PAINT);
                w->configured = 1; w->ui->dirty = 1;
            } else {
                if (!w->configured || !w->resizable || p.serial <= w->last_serial) goto protocol_error;
                w->last_serial = w->request_serial = p.serial;
                w->request_width = p.width; w->request_height = p.height;
                w->request_zoomed = (p.flags & DESK_CONFIGURE_MAXIMIZED) != 0;
            }
            break;
        case DESK_INPUT_STATE:
            if(w->ui->input_layout!=p.input_settings[0])w->ui->input_dead=0;
            w->ui->input_layout=p.input_settings[0];w->ui->input_blink_ms=p.input_settings[3];
            w->ui->input_wheel_lines=p.input_settings[6];w->ui->input_double_ms=p.input_settings[9];
            du_caret_restart(w->ui);w->ui->dirty=1;
            if(w->ui->dialog_shown)w->ui->dialog_dirty=1;
            for(unsigned k=0;k<DU_TOOLS;k++) if(w->owned_tools[k].tool) {
                struct du_ui *t=w->owned_tools[k].tool;
                t->input_layout=p.input_settings[0];t->input_blink_ms=p.input_settings[3];
                t->input_wheel_lines=p.input_settings[6];t->input_double_ms=p.input_settings[9];
                t->now=w->ui->now;du_caret_restart(t);t->dirty=1;
            }
            /* Let property sheets observe the desktop's settings broadcast. */
            if(w->message) w->message(w,&p,w->user);
            break;
        case DESK_POWER_EVENT: {
            w->power_serial=p.serial;
            power_answer(w,2); (void)flush(w); /* handler owns the query from here */
            int agree=w->power_event ? w->power_event(w,p.index,p.flags,w->user) : 1;
            power_answer(w,p.index==0 && !agree ? 0 : 1);
            break;
        }        case DESK_PING:
            if (w->power_reply_pending) power_answer(w,w->power_reply_pending-1);
            if (w->session_reply_pending) session_answer(w, w->session_reply_pending - 1);   /* answer before PONG */
            desk_message(&m, DESK_PONG, 8); desk_put32(m.data + 4, p.serial); queue(w, &m); break;
        case DESK_PONG: break;
        case DESK_CLOSED: w->closed = 1; du_release(w->ui); return 0;
        case DESK_CLOSE_REQUEST:
            if (w->closing || w->session) break;   /* already closing, or the session owns the window */
            if (!w->close_request || w->close_request(w, w->user)) du_window_close(w);
            else du_window_close_reply(w,1);
            break;
        case DESK_QUERY_END_SESSION: {
            w->session_serial = p.serial; w->session_flags = p.flags;
            if (w->closing) { session_answer(w, DU_SESSION_AGREE); break; }
            w->session = SESSION_QUERY;
            int answer = w->query_end_session ? w->query_end_session(w, p.flags, w->user) :
                         !w->close_request || w->close_request(w, w->user) ? DU_SESSION_AGREE : DU_SESSION_ASKING;
            /* The callback may already have answered (its own close, a veto). */
            if (w->session == SESSION_QUERY)
                session_answer(w, answer == DU_SESSION_VETO || answer == DU_SESSION_ASKING ? answer : DU_SESSION_AGREE);
            break;
        }
        case DESK_END_SESSION:
            if (p.serial != w->session_serial) break;
            w->session = SESSION_NONE; w->session_reply_pending = 0;
            if (p.focused) { if (!w->closing) w->closing = 1; du_release(w->ui); }   /* exit without asking again */
            break;
        case DESK_FOCUS: if (p.focused) w->sent_text_caret=(struct du_rect){0}; du_window_focus(w->ui, p.focused != 0); break;
        case DESK_DROP_FILES:
            if (w->accept_files) du_emit(w->ui, (struct du_event){.type = DU_EV_DROPFILES, .x = (int)(((int64_t)p.x*2+1)*w->ui->canvas.width/(2*w->info.width)), .y = (int)(((int64_t)p.y*2+1)*w->ui->canvas.height/(2*w->info.height)), .index = (int)p.serial});
            if (w->message) w->message(w, &p, w->user);
            break;
        case DESK_KEY: case DESK_MOTION: case DESK_BUTTON:
            if (owned_modal(w->ui) && p.event.type != CIUKI_INPUT_RESYNC) {
                if (p.event.type == CIUKI_INPUT_KEY) {
                    int entered = du_view_enter(w->ui);
                    du_input(w->ui, &p.event);
                    du_view_leave(w->ui, entered);
                }
                break;
            }
            /* Repair remembered input on the desktop's backlog RESYNC too. */
            if(p.event.type==CIUKI_INPUT_MOTION && w->dpi && w->dpi!=96) {
                p.event.value=(int)(((int64_t)p.event.value*2+1)*w->ui->canvas.width/(2*w->info.width));
                p.event.value2=(int)(((int64_t)p.event.value2*2+1)*w->ui->canvas.height/(2*w->info.height));
            }
            du_input(w->ui, &p.event); break;
        default: if (w->message) w->message(w, &p, w->user); break;
        }
    }
    if (w->power_reply_pending && w->count < DU_TX_MAX) power_answer(w,w->power_reply_pending-1);
    if (w->session_reply_pending && w->count < DU_TX_MAX) session_answer(w, w->session_reply_pending - 1);
    if (w->close_reply_pending && w->count < DU_TX_MAX) {
        struct ciuki_message m; desk_message(&m,DESK_CLOSE_ACK,8);
        desk_put32(m.data+4,(uint32_t)(w->close_reply_pending-1));
        if (!queue(w,&m)) w->close_reply_pending=0;
    }
    if (!w->closing && !w->present_pending && replacement(w)) {
        /* The old surface remains valid. Retry the proposal on the next
         * event/heartbeat instead of killing the application on allocation. */
        fprintf(stderr, "[deskui] surface resize deferred: %s\n", strerror(errno));
    }
    if (w->closing) {
        if (w->closing == 1 && w->count < DU_TX_MAX) {
            clip_leave(w); /* render while the channel is still live; another open window takes the transport */
            struct ciuki_message m; desk_message(&m, DESK_CLOSE, 4);
            if (!queue(w, &m)) w->closing = 2;
        }
        if (flush(w)) return -1;
        if (w->closing == 2 && !w->count) w->closed = 1;
        return w->closed ? 0 : 1;
    }
    du_tick(w->ui, now);
    for (unsigned k = 0; k < DU_TOOLS; k++) if (w->owned_tools[k].state == 2 && w->owned_tools[k].tool) du_tick(w->owned_tools[k].tool, now);
    unsigned cursor=du_cursor_at(w->ui);
    if (w->configured && cursor!=w->cursor_sent && w->count < DU_TX_MAX) {
        struct ciuki_message m; desk_message(&m,DESK_SET_CURSOR,8); desk_put32(m.data+4,cursor);
        if (!queue(w,&m)) w->cursor_sent=cursor;
    }
    /* ui-look: follow the shell's theme setting (read at once, then a stat every 2 s). */
    if (desk_theme_poll(DESK_SETTINGS_PATH, now)) w->ui->dirty = 1;
    owned_sync(w);   /* fx-owned-dialogs: one owned window per dialog */
    du_at_observe(w);
    popups_sync(w);  /* fx-owned-dialogs-2: and per open menu, list and tip */
    /* A full repaint of the main window (theme, appearance, an application's
     * dirty = 1) repaints the dialog window too; bounded invalidations
     * already marked it (du_invalidate). */
    int dialog_dirty = w->ui->dirty == 1 || w->ui->dirty == 2;
    if (w->ui->paint_hold && now >= w->ui->paint_hold) w->ui->paint_hold = 0;   /* fx-explorerperf round 4 */
    if (w->configured && !w->swap_sent && !w->present_pending && w->ui->dirty && !w->ui->paint_hold) {
        int first=startup.window==w && !startup.render_begin;
        if (first) startup.render_begin=du_now();
        /* fx-uiperf round 4: the server explicitly promises not to sample
         * this initial surface until DAMAGE. Scaled, replaced, explicit
         * presenter and partial-render canvases keep their ordinary path. */
        int direct=w->first_paint_safe && w->dpi==96 && !w->replacement && !w->manual_damage &&
            !w->present_rendered && w->ui->dirty==1 && w->info.stride==w->info.width*4 &&
            w->info.width==(unsigned)w->ui->canvas.width && w->info.height==(unsigned)w->ui->canvas.height &&
            w->ui->canvas.pixels==w->back;
        if (direct) w->ui->canvas.pixels=w->pixels;
        du_render(w->ui);
        if (first) startup.render_end=du_now();
        if (direct) {
            w->ui->canvas.pixels=w->back;
            /* Retain the completed baseline for scrolls and pixel diffs.
             * One linear copy replaces the full-frame comparison/splitting
             * and fragmented writes to the shared surface. */
            memcpy(w->back,w->pixels,(size_t)w->info.stride*w->info.height);
            /* No older published frame exists for pre-first-paint scroll
             * hints to move. The completed full frame already includes them. */
            w->ui->scroll_note_count=0; w->ui->scroll_note_lost=0;
            add_damage(w,(struct du_rect){0,0,(int)w->info.width,(int)w->info.height});
        } else {
            int mode=w->present_rendered; w->present_rendered=1;
            du_window_present(w); w->present_rendered=mode;
        }
        w->first_paint_safe=0;
        if (first) startup.copy_end=du_now(); }
    while (w->configured && w->damaged && w->count < DU_TX_MAX && !w->manual_damage) {
        struct ciuki_message m; desk_message(&m, DESK_DAMAGE, 24);
        struct du_rect damage=w->replacement || !w->damage_count ? w->damage : w->damages[0];
        desk_put32(m.data + 4, (uint32_t)damage.x); desk_put32(m.data + 8, (uint32_t)damage.y);
        desk_put32(m.data + 12, (uint32_t)damage.w); desk_put32(m.data + 16, (uint32_t)damage.h);
        if (w->replacement) {
            desk_put32(m.data + 20,w->configure_serial); m.fd_count = 1; m.fds[0] = w->surface;
            /* Send swaps directly after the FIFO drains: an EAGAIN surface
             * remains unsent and can be superseded by the next CONFIGURE. */
            if (flush(w)) return -1;
            if (!w->count) {
                m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR;
                if (!ciuki_channel_send(w->channel,&m,DONTWAIT)) { w->swap_sent = 1; w->damaged = 0; w->damage_count=0; }
                else if (!temporary_io(errno)) return connection_lost(w, errno, "transport");
            }
            break; /* The pending swap (including EAGAIN) is retried next turn. */
        } else if (!queue(w, &m)) {
            if (w->damage_count) {
                w->damage_count--;
                memmove(w->damages,w->damages+1,w->damage_count*sizeof(*w->damages));
            }
            w->damaged=w->damage_count!=0;
        } else break;
    }
    owned_turn(w, dialog_dirty);
    if (w->configured && !w->closing) {
        struct du_rect caret=du_active_text_caret(w->ui);
        /* Logical UI coordinates -> backing-surface coordinates (G23 DPI). */
        if (caret.w>0 && caret.h>0) {
            int lw=w->ui->canvas.width,lh=w->ui->canvas.height;
            int right=(int)((int64_t)(caret.x+caret.w)*w->info.width/lw);
            int bottom=(int)((int64_t)(caret.y+caret.h)*w->info.height/lh);
            caret.x=(int)((int64_t)caret.x*w->info.width/lw);
            caret.y=(int)((int64_t)caret.y*w->info.height/lh);
            caret.w=right>caret.x ? right-caret.x : 1;
            caret.h=bottom>caret.y ? bottom-caret.y : 1;
        }
        if (caret.w<=0 || caret.h<=0) caret=(struct du_rect){0};
        if (caret.x!=w->sent_text_caret.x || caret.y!=w->sent_text_caret.y ||
            caret.w!=w->sent_text_caret.w || caret.h!=w->sent_text_caret.h) {
            struct ciuki_message m;desk_message(&m,DESK_TEXT_CARET,20);
            desk_put32(m.data+4,(uint32_t)caret.x);desk_put32(m.data+8,(uint32_t)caret.y);
            desk_put32(m.data+12,(uint32_t)caret.w);desk_put32(m.data+16,(uint32_t)caret.h);
            if (!queue(w,&m)) w->sent_text_caret=caret;
        }
    }
    return flush(w) ? -1 : 1;
protocol_error:
    return connection_lost(w, EIO, "invalid protocol message");   /* l10n-ignore: stderr log reason */
}

/* fx-filesresident: du_window_wait split in three so that du_windows_wait serves several windows with one poll.
 * wait_now: the window needs a turn at once (its deadline may be lowered to a held paint's end). */
static int wait_now(struct du_window *w, uint64_t *deadline)
{
    for (struct clip_saved *p=clip_saved_head;p;p=p->next) if (p->window==w) return 1;
    struct du_ui *u=w->ui;
    int held=u->paint_hold && du_now()<u->paint_hold;   /* fx-explorerperf round 4: a held first paint waits, then wakes at its end */
    if (w->closed || (w->closing==1 && w->count < DU_TX_MAX) || (w->configured && u->dirty && !held &&
        !w->swap_sent && !w->present_pending && w->count < DU_TX_MAX)) return 1;
    if (held && u->paint_hold<*deadline) *deadline=u->paint_hold;
    /* fx-owned-dialogs-2: the owned windows of the dialogs below the current
     * one and the pop-ups: their damage is written, and a pop-up that needs
     * painting is served at once. */
    int popup_open=0;
    for (unsigned k=0;k<DU_POPUPS;k++) popup_open|=w->owned_popups[k].state>0;
    /* fx-bc-ax8: a tool window that needs painting is served at once. */
    for (unsigned k=0;k<DU_TOOLS;k++) {
        const struct du_owned *t=&w->owned_tools[k];
        if (t->state==2 && t->tool && (t->tool->dirty || t->tool->popup_dirty) && !w->closing && w->count<DU_TX_MAX-2) return 1;
    }
    /* fx-owned-dialogs: a dialog that needs its window, or whose window
     * needs painting, is served at once like the main window. */
    if (!w->closing && w->count<DU_TX_MAX-2 && ((u->dialog_owned && u->dialog.kind && !w->owned.state) ||
        (w->owned.state==2 && u->dialog_dirty) || (u->popup_windows && u->popup_dirty && popup_open))) return 1;
    return 0;
}
/* wait_fill: the window's descriptors (at most 6) and its timers' deadline. */
static unsigned wait_fill(struct du_window *w, struct pollfd *fds, uint64_t *deadline)
{
    struct du_ui *u=w->ui;
    int owned_damage=w->owned.damaged;
    for (unsigned k=0;k<DU_DIALOG_DEPTH;k++) owned_damage|=w->owned_levels[k].damaged;
    for (unsigned k=0;k<DU_POPUPS;k++) owned_damage|=w->owned_popups[k].damaged;
    for (unsigned k=0;k<DU_TOOLS;k++) owned_damage|=w->owned_tools[k].damaged;
    unsigned n=0;
    fds[n++]=(struct pollfd){w->channel,POLLIN | ((w->count ||
        (w->configured && w->damaged && !w->manual_damage && !w->swap_sent) || owned_damage) ? POLLOUT : 0),0};
    if (w->completion) fds[n++]=(struct pollfd){w->completion->fd[0],POLLIN,0};
    for (unsigned i=0;i<u->wait_count && i<4;i++)
        if (u->wait_fds[i]>=0) fds[n++]=(struct pollfd){u->wait_fds[i],POLLIN,0};
    /* Callers with their own I/O deadline must still wake every focused caret,
     * including owned tool windows sharing this channel. */
    uint64_t next=du_next_deadline(u);if(next<*deadline)*deadline=next;
    for(unsigned k=0;k<DU_TOOLS;k++) if(w->owned_tools[k].state==2 && w->owned_tools[k].tool) {
        next=du_next_deadline(w->owned_tools[k].tool);if(next<*deadline)*deadline=next;
    }
    return n;
}
/* wait_done: after the poll; -1 when the window's descriptors are invalid or its completion failed. */
static int wait_done(struct du_window *w, const struct pollfd *fds, unsigned n)
{
    for (unsigned i=0;i<n;i++) if (fds[i].revents&POLLNVAL) { errno=EBADF; return -1; }
    if (w->completion && n>1 && fds[1].revents) {
        if (fds[1].revents&(POLLERR|POLLHUP)) { errno=EIO; return -1; }
        if (du_completion_take(w->completion)) return -1;
    }
    return 0;
}
int du_window_wait(struct du_window *w, uint64_t deadline)
{
    if (wait_now(w,&deadline)) return 0;
    struct pollfd fds[6];
    unsigned n=wait_fill(w,fds,&deadline);
    int r=poll(fds,n,du_wait_ms(du_now(),deadline));
    if (r<0) return temporary_io(errno) ? 0 : -1;
    return wait_done(w,fds,n);
}
/* The arrays live off the stack (native threads have small stacks); du_windows_wait runs on the process's UI thread. */
static DU_PROCESS_LOCAL struct pollfd wait_fds_all[DU_WAIT_WINDOWS*6+DU_WAIT_EXTRA];
static DU_PROCESS_LOCAL unsigned wait_first[DU_WAIT_WINDOWS], wait_used[DU_WAIT_WINDOWS];
int du_windows_wait(struct du_window *const *windows, unsigned count, struct pollfd *extra, unsigned extra_count,
                    uint64_t deadline, int *failed)
{
    if (count>DU_WAIT_WINDOWS || extra_count>DU_WAIT_EXTRA) { errno=EINVAL; return -1; }
    for (unsigned i=0;i<extra_count;i++) extra[i].revents=0;
    for (unsigned i=0;i<count;i++) { if (failed) failed[i]=0; if (wait_now(windows[i],&deadline)) return 0; }
    struct pollfd *fds=wait_fds_all; unsigned *first=wait_first, *used=wait_used, n=0;
    for (unsigned i=0;i<count;i++) { first[i]=n; used[i]=wait_fill(windows[i],fds+n,&deadline); n+=used[i]; }
    for (unsigned i=0;i<extra_count;i++) fds[n++]=(struct pollfd){extra[i].fd,POLLIN,0};
    int r=poll(fds,n,du_wait_ms(du_now(),deadline));
    if (r<0) return temporary_io(errno) ? 0 : -1;
    for (unsigned i=0;i<count;i++) if (wait_done(windows[i],fds+first[i],used[i]) && failed) failed[i]=1;
    for (unsigned i=0;i<extra_count;i++) extra[i].revents=fds[n-extra_count+i].revents;
    return 0;
}
int du_run(struct du_window *w, void (*idle)(void *), void *arg)
{
    int r;
    while ((r = du_window_turn(w, du_now())) > 0) {
        if (idle) idle(arg);
        if (du_window_wait(w,du_next_deadline(w->ui))) return -1;
    }
    return r;
}

/* fx-rtfm round 4: MessageBox(NULL, ...) of a program without a window. */
struct message_run { struct du_window window; struct du_ui ui; int id, answer; };
static void message_event(struct du_ui *u, const struct du_event *e, void *ctx)
{
    struct message_run *m = ctx; (void)u;
    if (e->type == DU_EV_DIALOG && e->id == m->id && m->answer < 0) { m->answer = e->index; du_window_close(&m->window); }
}
int du_message_window(int channel, const char *title, const char *text, int icon,
                      const char *const *buttons, unsigned count, int def, int cancel)
{
    (void)desk_theme_poll(DESK_SETTINGS_PATH, du_now()); desk_theme_logical(1);   /* the metrics window_open uses */
    int width, height;
    if (du_message_client_size(title, text, icon, buttons, count, &width, &height)) return -1;
    struct message_run *m = calloc(1, sizeof(*m));
    if (!m) return -1;
    if (du_window_open(&m->window, &m->ui, channel, width, height, title)) { int e = errno; free(m); errno = e; return -1; }
    m->id = 1; m->answer = -1;
    m->ui.event = message_event; m->ui.user = m;
    du_message_main(&m->ui, m->id, title, text, icon, buttons, count, def, cancel);
    int closed = m->ui.dialog.cancel;   /* the caption's Close and Alt+F4 answer as Esc (IDCANCEL) */
    int r = du_run(&m->window, NULL, NULL), e = errno;
    int answer = m->answer >= 0 ? m->answer : r < 0 ? -1 : closed;
    du_window_destroy(&m->window); free(m);
    if (answer < 0) errno = e;
    return answer;
}

void du_window_destroy(struct du_window *w)
{
    du_at_close();
    if (startup.window==w) startup.window=NULL;
    clip_leave(w);
    process_unlink(w);
    struct clip_saved **at=&clip_saved_head,*previous=NULL;
    while (*at) {
        struct clip_saved *p=*at;
        if (p->window!=w) { previous=p; at=&p->next; continue; }
        for (unsigned i=0;i<p->message.fd_count;i++) close(p->message.fds[i]);
        *at=p->next; if (clip_saved_tail==p) clip_saved_tail=previous;
        free(p); clip_saved_count--;
    }
    if (w->completion) {
        if (w->ui) { w->ui->wake=NULL; w->ui->wake_ctx=NULL; }
        du_completion_destroy(w->completion); free(w->completion); w->completion=NULL;
    }
    while (w->count) {
        queued_surface_release(&w->tx[w->head]);
        w->head = (w->head + 1) % DU_TX_MAX; w->count--;
    }
    if (w->back && w->ui) du_dialog_close_all(w->ui);
    if (w->ui) du_dialog_window(w->ui, NULL, 0, 0);
    owned_free(&w->owned);
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) owned_free(&w->owned_levels[k]);
    for (unsigned k = 0; k < DU_POPUPS; k++) owned_free(&w->owned_popups[k]);
    for (unsigned k = 0; k < DU_TOOLS; k++) { owned_free(&w->owned_tools[k]); w->owned_tools[k].tool = NULL; w->owned_tools[k].state = 0; }
    release_old(w);
    if (w->pixels) { munmap(w->pixels, w->info.allocation_bytes); w->pixels = NULL; }
    free(w->back); w->back = NULL;
    if (w->surface >= 0) { close(w->surface); w->surface = -1; }
    if (w->channel >= 0) { close(w->channel); w->channel = -1; }
}

/* Synchronous clipboard RPC pumps transport/UI progress without running the
 * application's event callback recursively. Calls originate on the UI thread.
 *
 * fx-explorerperf round 5 (lead: follow Windows). A thread blocked in a clipboard call still processes the messages
 * sent to it: "the sending thread will process incoming nonqueued messages while waiting for its message to be
 * processed" (Microsoft Learn, SendMessage); GetClipboardData's WM_RENDERFORMAT is such a sent message. So while a
 * call waits, a RENDER for a format this process owns is answered at once (du_clip_event runs the producer, whose
 * answer is one nested call: CLIP_DEPTH), as are PING (the hung-window check) and DESTROY; the posted messages wait in
 * the saved queue for the window's next turn. That queue holds what Windows' message queue holds: "A message queue
 * can contain at most 10,000 messages" (Microsoft Learn, PostMessage; the USERPostMessageLimit default), and a
 * message beyond it is not queued (PostMessage fails with ERROR_NOT_ENOUGH_QUOTA): it is dropped and counted here;
 * the call never fails for it (it failed with -ENOMEM after 1,024). Consecutive pointer motions of a window are
 * kept as the latest one, as Windows generates WM_MOUSEMOVE on demand from the pointer's current state rather than
 * queueing every move (Raymond Chen, The Old New Thing, 2011-12-19 and 2013-05-23). A GET (or an owner-display
 * request) may wait for an owner's render for DESK_CLIP_RENDER_NS (Windows' 30 s): its reply limit is
 * DESK_CLIP_GET_REPLY_NS; every other request is answered by the desktop at once (DESK_CLIP_REPLY_NS). */
#define CLIP_SAVED_MAX 10000u   /* Windows' posted-message limit per queue (PostMessage, USERPostMessageLimit) */
#define CLIP_DEPTH 2u           /* a call, and the render answer made while it waits */
struct clip_call { uint32_t serial; int done, error; struct desk_clip_wire *reply; void **out; uint64_t deadline; };
static DU_PROCESS_LOCAL struct clip_call *clip_calls[CLIP_DEPTH];
static DU_PROCESS_LOCAL unsigned clip_depth, clip_dispatching;
static DU_PROCESS_LOCAL uint64_t clip_dropped;
uint64_t du_clip_dropped(void) { return clip_dropped; }
unsigned du_clip_queued(void) { return clip_saved_count; }
/* A REPLY for one of the calls in progress (this one or the one it answers a render for): its data is copied. */
static void clip_answer(struct clip_call *c, const struct desk_packet *packet, const struct ciuki_message *incoming)
{
    *c->reply=packet->clip; *c->out=NULL; c->done=1; c->error=c->reply->result;
    if (c->error || !incoming->fd_count) return;
    struct ciuki_surface_info info;
    if (ciuki_surface_info(incoming->fds[0],&info) || !desk_surface_valid(&info) || c->reply->bytes>info.allocation_bytes) { c->error=-EIO; return; }
    void *map=ciuki_surface_map(incoming->fds[0],PROT_READ);
    if (!map || map==MAP_FAILED) { c->error=-ENOMEM; return; }
    *c->out=malloc(c->reply->bytes); if (!*c->out) c->error=-ENOMEM; else memcpy(*c->out,map,c->reply->bytes);
    munmap(map,info.allocation_bytes);
}
/* A posted message waits for the window's next turn (fds kept for it unless keep_fds is 0). */
static void clip_save(struct du_window *window, struct ciuki_message *incoming, int keep_fds)
{
    if (!keep_fds) { for (unsigned i=0;i<incoming->fd_count;i++) close(incoming->fds[i]); incoming->fd_count=0; }
    if (clip_saved_tail && clip_saved_tail->window==window && incoming->data[1]==DESK_MOTION &&
        clip_saved_tail->message.data[1]==DESK_MOTION && !incoming->fd_count && !clip_saved_tail->message.fd_count) {
        clip_saved_tail->message=*incoming; return;   /* the pointer's latest position */
    }
    struct clip_saved *saved=clip_saved_count<CLIP_SAVED_MAX ? malloc(sizeof(*saved)) : NULL;
    if (!saved) {   /* beyond Windows' queue: not queued, as PostMessage fails then */
        for (unsigned i=0;i<incoming->fd_count;i++) close(incoming->fds[i]);
        if (!clip_dropped++) fprintf(stderr,"[deskui] clipboard-wait dropped a posted message (queue %u)\n",clip_saved_count);
        return;
    }
    *saved=(struct clip_saved){.window=window,.message=*incoming};
    if (clip_saved_tail) clip_saved_tail->next=saved; else clip_saved_head=saved;
    clip_saved_tail=saved; clip_saved_count++;
}
static int native_clip(void *ctx, struct desk_clip_wire *w, const void *data, struct desk_clip_wire *reply, void **out)
{
    struct du_window *window=ctx;
    /* a nested call only answers a render inside a wait (the producer's PUT); anything else waits its turn */
    if (clip_depth && (!clip_dispatching || clip_depth>=CLIP_DEPTH)) return -EBUSY;
    int fd=-1;
    if (w->bytes) {
        uint32_t width,height; desk_clip_dims(w->bytes,&width,&height);
        fd=ciuki_surface_create(width,height,CIUKI_SURFACE_XRGB8888); if (fd<0) return -errno;
        struct ciuki_surface_info info;
        if (ciuki_surface_info(fd,&info)) { int e=errno; close(fd); return -e; }
        void *map=ciuki_surface_map(fd,PROT_READ|PROT_WRITE);
        if (!map || map==MAP_FAILED) { close(fd); return -ENOMEM; }
        memcpy(map,data,w->bytes); munmap(map,info.allocation_bytes);
    }
    struct ciuki_message m;
    int error=desk_clip_message(&m,DESK_SHELL_VERSION,1,w,fd);
    m.data[2]=DESK_RESIZE_MINOR;
    if (error) { if (fd>=0) close(fd); return error; }
    uint64_t limit=w->op==DESK_CLIP_GET || w->op==DESK_CLIP_DISPLAY ? DESK_CLIP_GET_REPLY_NS : DESK_CLIP_REPLY_NS;
    struct clip_call call={.serial=w->serial,.reply=reply,.out=out,.deadline=du_now()+limit};
    clip_calls[clip_depth++]=&call;
    while (window->count && du_now()<call.deadline && !window->closed) { flush(window); if (window->count) { struct pollfd p={window->channel,POLLOUT,0}; poll(&p,1,10); } }
    if (window->count || window->closed) error=-EIO;
    while (!error && ciuki_channel_send(window->channel,&m,DONTWAIT)) {
        if (errno!=EAGAIN && errno!=EINTR) { error=-errno; break; }
        if (du_now()>=call.deadline) { error=-ETIMEDOUT; break; }
        struct pollfd p={window->channel,POLLOUT,0}; poll(&p,1,10);
    }
    if (fd>=0) close(fd);
    while (!error && !call.done && !window->closed && du_now()<call.deadline) {
        struct ciuki_message incoming;
        int got=ciuki_channel_recv(window->channel,&incoming,DONTWAIT);
        if (got<0 && (errno==EAGAIN || errno==EINTR)) { struct pollfd p={window->channel,POLLIN,0}; poll(&p,1,10); continue; }
        if (got!=1) { error=-EIO; break; }
        struct desk_packet packet;
        if (!incoming.sender_pid || (window->server_pid && window->server_pid!=incoming.sender_pid) ||
            !desk_parse(&incoming,0,NULL,&packet)) {
            for (unsigned i=0;i<incoming.fd_count && i<4;i++) close(incoming.fds[i]); error=-EIO; break;
        }
        window->server_pid=incoming.sender_pid;
        if (packet.opcode==DESK_CLIPBOARD_EVENT) {
            du_clip_observe(packet.clip.sequence);
            for (unsigned k=0;k<clip_depth;k++) {
                struct clip_call *c=clip_calls[k];
                if (c->serial!=packet.clip.serial || c->done) continue;
                /* fx-explorerperf round 4: the owner renders this GET's format asynchronously: wait for it without a
                 * reply limit (a reader of a delayed format waits for its owner, as GetClipboardData does); the window
                 * closing or the channel failing still ends the wait */
                if (packet.clip.kind==DESK_CLIP_WAIT) c->deadline=UINT64_MAX;
                if (packet.clip.kind==DESK_CLIP_REPLY) clip_answer(c,&packet,&incoming);
            }
            for (unsigned i=0;i<incoming.fd_count;i++) close(incoming.fds[i]);
            /* EmptyClipboard destroys old producer resources before its caller can publish new promises; a RENDER is a
             * sent message (WM_RENDERFORMAT): both are handled now, the others wait for the window's turn */
            if (packet.clip.kind==DESK_CLIP_DESTROY) du_clip_event(&packet.clip);
            else if (packet.clip.kind==DESK_CLIP_RENDER) {
                if (clip_depth<CLIP_DEPTH) { clip_dispatching++; du_clip_event(&packet.clip); clip_dispatching--; }
                else { incoming.fd_count=0; clip_save(window,&incoming,0); }   /* the nested call's own wait: after it */
            }
        } else if (packet.opcode==DESK_PING && !packet.owned) {
            struct ciuki_message pong; desk_message(&pong,DESK_PONG,8); pong.data[0]=2; pong.data[2]=1; desk_put32(pong.data+4,packet.serial);
            if (ciuki_channel_send(window->channel,&pong,DONTWAIT) && errno!=EAGAIN && errno!=EINTR) error=-errno;
        } else clip_save(window,&incoming,1);
    }
    clip_depth--; clip_calls[clip_depth]=NULL;
    if (!error && call.done) error=call.error;
    else if (!error) error=-ETIMEDOUT;
    return error;
}

#define _GNU_SOURCE
/* fx-hlplay-gl round 2: the full-screen GL window and its display lease, for
 * the three window-creation patterns of OpenGL games, on the production USER
 * display code (ChangeDisplaySettingsA, the CDS carrier, w32_user_display_lease
 * and u32_gl_lease_eligible, the answer w32_user_gl_target gives opengl32).
 * Only the window table, visibility and the desktop's lease reply are host
 * fixtures. opengl32 takes the hardware (Mesa) provider at its first
 * wglMakeCurrent only when this answer is yes and a lease is granted
 * (gl_mesa_bind -> gl_mesa_lease), and presents every frame through that
 * lease (gl_mesa_present); tests/host/mesa_hlgl.inc runs the GL side.
 *
 * Patterns (owner, LEAD-NOTES 2026-11-18 23:14):
 *  A. ChangeDisplaySettings before CreateWindow (Quake II/III, Unreal, Kingpin);
 *  B. CreateWindow (hidden) before ChangeDisplaySettings, context made while
 *     hidden, shown afterwards (Half-Life's hl.exe + hw.dll);
 *  C. no mode change: a hidden popup sized to the desktop, context made while
 *     hidden, then shown (engines that keep the desktop mode);
 *  D. CreateWindow (visible) before ChangeDisplaySettings, then resized to
 *     the mode and the context made.
 * Negative: a small hidden helper window (extension probe) and a captioned
 * window never take the lease.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../../sdk/win32/user32/internal.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
static void *query_pointer;
static DWORD query_address(void *p) { query_pointer = p; return 1; }
#undef U32_PTR
#define U32_PTR(p) query_address(p)
#include "../../../../sdk/win32/user32/display.c"

#define SLOTS 4
struct u32_window u32_windows[U32_WINDOWS];
UINT u32_window_end = U32_WINDOWS; /* fx-scperf round 2: slots filled directly, scanned whole */
/* fx-hlfps: no handle index here (u32_window is the fixture's): every slot
 * below the end counts as used and the table never changes its serial. */
uint32_t u32_window_live[U32_WINDOWS / 32] = {[0 ... U32_WINDOWS / 32 - 1] = 0xffffffffu};
UINT u32_window_serial = 1;
BOOL u32_exiting;
UINT u32_screen_w = 1024, u32_screen_h = 768;
static _Thread_local unsigned locks;
static _Thread_local DWORD thread_id=1;
static unsigned grants, releases, desktop_bpp_now = 32;
static pthread_mutex_t user_lock=PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
static pthread_mutex_t response_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t response_cond=PTHREAD_COND_INITIALIZER;
static BOOL hold_release, release_waiting, release_continue;
/* The production foreground (input.c u32_foreground): display.c compose_peer reads it since fx-ddrawtop. */
HWND u32_foreground;
#define foreground u32_foreground
static DWORD last_error;
static uint32_t generation = 100, held_token;
static HWND holder; /* the desktop's v3_lease_window */
void u32_lock(void) { assert(!pthread_mutex_lock(&user_lock)); locks++; }
void u32_unlock(int *p) { (void)p; assert(locks); locks--; assert(!pthread_mutex_unlock(&user_lock)); }
DWORD u32_tid(void) { return thread_id; }
/* No queued diagnostics, native paint buffers or page accounting in this
 * lease-only fixture. A buffer handoff would violate that setup. */
BOOL u32_defer_line(const char *line) { (void)line; return 0; }
void *u32_alloc(DWORD bytes) { return calloc(1, bytes); }
BOOL W32API InvalidateRect(HWND h, const RECT *rect, BOOL erase) {
    (void)h; (void)rect; (void)erase;
    assert(!"lease-only fixture must not request GDI repaint"); return 0;
}
void u32_paint_page_begin(struct u32_window *w) { assert(w); }
BOOL u32_paint_tree_ready(struct u32_window *w, DWORD now) {
    (void)w; (void)now; assert(!"no paint buffer here"); return 0;
}
BOOL u32_paintable(struct u32_window *w) { (void)w; assert(!"no paint buffer here"); return 0; }
struct u32_window *u32_window(HWND h) {
    for (unsigned i = 0; h && i < SLOTS; i++)
        if (h == u32_windows[i].handle) return &u32_windows[i];
    return 0;
}
struct u32_window *u32_root(struct u32_window *w) { return w; }
BOOL u32_dialog_modal(struct u32_window *w) { return w && w->modal_prompt; }
void u32_frame(DWORD s, DWORD e, int *x, int *y) { (void)s; (void)e; *x = *y = 0; }
POINT u32_origin(struct u32_window *w) { (void)w; return (POINT){0}; }
/* fx-xprocwin (runtime.c): display.c marks the geometry another process reads; nothing to publish here. */
void u32_geometry_touch(void) {}
UINT u32_geometry_lazy; /* fx-xprocwin: desktop.c's desktop-event depth */
BOOL W32API IsWindow(HWND h) { return u32_window(h) != 0; }
BOOL W32API IsWindowVisible(HWND h) {
    struct u32_window *w = u32_window(h);
    return w && (w->style & WS_VISIBLE);
}
BOOL W32API IsIconic(HWND h) { (void)h; return 0; }
/* fx-hlplay-soft round 4 (display.c primary surface): no GDI engine in this
 * fixture, so the screen-primary path never qualifies (u32_gdi NULL). */
const struct u32_gdi *u32_gdi;
/* fx-fixa (display.c after fx-hlaccel): the records' now_ms, and the lease release that first drops resident VRAM
 * window surfaces. Without a GDI engine no surface is made resident, so the surface hook and the heap are never
 * reached. */
static DWORD fixture_ticks;
DWORD u32_ticks(void) { return fixture_ticks += 10; }
/* fx-modeseam (display.c ChangeDisplaySettings records and the WM_DISPLAYCHANGE broadcast): the fixture's clock,
 * and no other window to notify. */
DWORD W32API GetTickCount(void) { return fixture_ticks; }
BOOL W32API SendNotifyMessageA(HWND h, UINT m, WPARAM w, LPARAM l) { (void)h; (void)m; (void)w; (void)l; return 1; }
BOOL u32_gdi_resident_surface(const struct u32_surface *s, u32_resident_call call, void *opaque) {
    (void)s; (void)call; (void)opaque; assert(!"no resident surface without a GDI engine"); return 0;
}
void u32_free(void *p) { assert(!p); }
void u32_dcs_retarget(struct u32_window *root) { (void)root; assert(!"no primary surface here"); }
/* fx-hlaccel, fx-hlblack (display.c resident windows and their recovery):
 * unreachable without a GDI engine; the link still needs the symbols. */
/* (u32_gdi_resident_surface and u32_free are defined above, once: fx-fixa's merge into upd13m left both pairs.) */
BOOL W32API RedrawWindow(HWND h, const RECT *r, HRGN region, UINT flags) {
    (void)h; (void)r; (void)region; (void)flags; assert(!"no resident surface here"); return 0;
}
/* fx-hltrain round 2 (display.c drawn regions, uncovered): no window draws
 * with GDI in this fixture, so no drawn rectangle is ever recorded or cut. */
void u32_region_add(struct u32_region *r, RECT add) { (void)r; (void)add; assert(!"no GDI drawing here"); }
void u32_region_sub(struct u32_region *r, RECT cut) { (void)r; (void)cut; assert(!"no GDI drawing here"); }
POINT u32_surface_origin(struct u32_window *w) { (void)w; return (POINT){0}; }
BOOL W32API GetWindowRect(HWND h, RECT *r) { (void)h; (void)r; return 0; }
BOOL W32API IsRectEmpty(const RECT *r) { return r->right <= r->left || r->bottom <= r->top; }
BOOL W32API OffsetRect(RECT *r, int x, int y) { r->left += x; r->right += x; r->top += y; r->bottom += y; return 1; }
BOOL W32API IntersectRect(RECT *r, const RECT *a, const RECT *b) {
    *r = (RECT){a->left > b->left ? a->left : b->left, a->top > b->top ? a->top : b->top,
                a->right < b->right ? a->right : b->right, a->bottom < b->bottom ? a->bottom : b->bottom};
    return !IsRectEmpty(r);
}
/* fx-gamemenus (display.c u32_display_cache, gdi_dirty): the same rules as
 * the production sdk/win32/user32/runtime.c EqualRect and UnionRect. */
BOOL W32API EqualRect(const RECT *a, const RECT *b) {
    return a && b && a->left == b->left && a->right == b->right && a->top == b->top && a->bottom == b->bottom;
}
BOOL W32API UnionRect(RECT *r, const RECT *a, const RECT *b) {
    if (!r || !a || !b) return 0;
    if (IsRectEmpty(a)) { *r = *b; return !IsRectEmpty(r); }
    if (IsRectEmpty(b)) { *r = *a; return 1; }
    *r = (RECT){a->left < b->left ? a->left : b->left, a->top < b->top ? a->top : b->top,
                a->right > b->right ? a->right : b->right, a->bottom > b->bottom ? a->bottom : b->bottom};
    return 1;
}
HWND W32API GetForegroundWindow(void) { return foreground; }
BOOL W32API SetForegroundWindow(HWND h) { if (!IsWindow(h)) return 0; foreground = h; return 1; }
static HWND window(unsigned slot, DWORD style, int w, int h) {
    u32_windows[slot] = (struct u32_window){.handle = (HWND)(uintptr_t)(20 + slot), .tid = 1, .wire = slot + 1,
                                            .generation = 1, .style = style, .rect = {0, 0, w, h}};
    return u32_windows[slot].handle;
}
HWND W32API CreateWindowExA(DWORD ex, const char *cls, const char *title, DWORD style, int x, int y, int w,
                            int h, HWND parent, HANDLE menu, HINSTANCE inst, void *param) {
    (void)ex; (void)title; (void)menu; (void)inst; (void)param;
    assert(!strcmp(cls, "STATIC") && (style & WS_POPUP) && !parent && !u32_windows[0].handle);
    u32_windows[0] = (struct u32_window){.handle = (HWND)(uintptr_t)7, .tid = 1, .wire = 9, .generation = 1,
                                         .style = style, .exstyle = ex, .rect = {x, y, x + w, y + h}};
    return u32_windows[0].handle;
}
BOOL W32API DestroyWindow(HWND h) {
    struct u32_window *w = u32_window(h);
    assert(w && !w->lease.active);
    memset(w, 0, sizeof(*w));
    if (foreground == h) foreground = 0;
    return 1;
}
BOOL u32_destroy(struct u32_window *w, UINT mode) {
    assert(mode == U32_TEARDOWN);
    return DestroyWindow(w->handle);
}
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD error) { last_error = error; }
int wsprintfA(char *out, const char *format, ...) {
    va_list ap; va_start(ap, format);
    int n = vsnprintf(out, 240, format, ap); va_end(ap);
    assert(n > 0 && n < 240); return n;
}
static DWORD gate(DWORD call, DWORD op, DWORD address, DWORD unused) {
    assert(call == CIUKI_SYS_DISPLAY && (op == CIUKI_DISPLAY_QUERY || op == CIUKI_DISPLAY_REGISTRY_QUERY) && address == 1 && !unused);
    struct ciuki_display_info *d = query_pointer;
    d->width = 1024; d->height = 768; d->bpp = desktop_bpp_now; d->mode_count = 4;
    d->modes[0] = (struct ciuki_display_mode){.width = 640, .height = 480, .bpp = 16};
    d->modes[1] = (struct ciuki_display_mode){.width = 640, .height = 480, .bpp = 32};
    d->modes[3] = (struct ciuki_display_mode){.width = 800, .height = 600, .bpp = 16};
    d->modes[2] = (struct ciuki_display_mode){.width = 1024, .height = 768, .bpp = 32};
    return 0;
}
/* Destruction drops the private paint surface even for a GL-only window. */
static void drop_surface(struct u32_surface *s) { assert(!s->pixels); }
struct u32_backend u32_backend = {.gate = gate, .drop_surface = drop_surface};
/* The desktop: one lease at a time, granted to the focused application
 * (apps/desktop/client.c lease_request), released by a zero request. */
BOOL u32_wire(struct u32_window *w, UINT operation, const void *payload, UINT bytes, int reply) {
    assert(operation == DESK_V3_LEASE && bytes == 16 && reply == -1);
    const uint8_t *p = payload;
    unsigned acquire = desk_get32(p);
    if ((acquire&DESK_V3_LEASE_ACTION)==1u) {
        assert(!!(acquire&DESK_V3_LEASE_CDS)==!!cds_mode.active);
    }
    if (acquire==DESK_V3_LEASE_BORROW) {
        assert(held_token && w->handle!=holder);
        return 1;
    }
    if (!acquire || acquire == DESK_V3_LEASE_RESTORE) {
        releases++;
        if (hold_release) {
            hold_release=0;
            unsigned depth=locks;
            for (unsigned n=0;n<depth;n++) { int guard=0; u32_unlock(&guard); }
            assert(!pthread_mutex_lock(&response_lock));
            release_waiting=1; pthread_cond_broadcast(&response_cond);
            while (!release_continue) pthread_cond_wait(&response_cond,&response_lock);
            assert(!pthread_mutex_unlock(&response_lock));
            for (unsigned n=0;n<depth;n++) u32_lock();
        }
        /* USER clears its tuple before it sends the release. */
        if (holder == w->handle || acquire == DESK_V3_LEASE_RESTORE) { held_token = 0; holder = 0; }
        w32_fill(&w->lease, 0, sizeof(w->lease));
        return 1;
    }
    if (!foreground) { SetLastError(170); return 0; }
    /* lease_request replaces the focused process's own CDS grant in
     * place. A second mode must invalidate the old carrier and aliases. */
    if (held_token) {
        assert(cds_mode.active && u32_window(holder));
        for (unsigned i = 0; i < SLOTS; i++)
            if (u32_windows[i].lease.token == held_token)
                w32_fill(&u32_windows[i].lease, 0, sizeof(u32_windows[i].lease));
    }
    unsigned width = desk_get32(p + 4), height = desk_get32(p + 8), bpp = desk_get32(p + 12);
    held_token = ++generation;
    holder = w->handle;
    w->lease = (struct dd_lease){1, held_token, generation, width, height, bpp, width * (bpp / 8),
        /* fx-hlplay-soft round 4: the surface format of the desktop grant. */
        bpp == 32 ? 1u : bpp == 16 ? 2u : 4u};
    grants++;
    return 1;
}
static void cds(unsigned width, unsigned height, unsigned bpp) {
    uint8_t dm[156] = {0};
    w32_put16(dm + 36, sizeof(dm)); w32_put32(dm + 40, 0x1c0000);
    w32_put32(dm + 104, bpp); w32_put32(dm + 108, width); w32_put32(dm + 112, height);
    assert(ChangeDisplaySettingsA(dm, 4 /* CDS_FULLSCREEN */) == 0);
    assert(u32_windows[0].lease.active && u32_windows[0].lease.bpp == bpp);
}
/* opengl32's first wglMakeCurrent and every SwapBuffers on the Mesa path:
 * w32_user_gl_target's eligibility, then the lease at the context's size and
 * colour depth (gl_mesa_lease). Returns the token, 0 when refused. */
static uint32_t gl_lease(HWND hwnd, unsigned width, unsigned height, unsigned bpp) {
    struct u32_window *w = u32_window(hwnd);
    if (!u32_gl_lease_eligible(w, width, height)) return 0;
    struct dd_lease lease = {0};
    if (w32_user_display_lease((uintptr_t)hwnd, width, height, bpp, &lease) || !lease.active ||
        lease.width != width || lease.height != height || lease.bpp != bpp)
        return 0;
    return lease.token;
}
static void show(HWND hwnd) {
    u32_window(hwnd)->style |= WS_VISIBLE;
    foreground = hwnd;
}
static void restore(HWND game) {
    assert(ChangeDisplaySettingsA(0, 0) == 0 && !u32_windows[0].handle && !locks);
    struct dd_lease lease = {0};
    w32_user_display_poll((uintptr_t)game, &lease);
    assert(!lease.active);
    if (u32_window(game)->lease_wanted) w32_user_display_release((uintptr_t)game);
    memset(&u32_windows[1], 0, sizeof(u32_windows[1]) * 3);
    assert(!held_token && !holder);
}

static void *automatic_destroy(void *handle)
{
    u32_lock();
    struct u32_window *w=u32_window(handle);
    assert(w); w->destroying=1;
    w32_user_display_release((uintptr_t)handle);
    assert(DestroyWindow(handle));
    int guard=0; u32_unlock(&guard);
    return NULL;
}
static void regression_membership_and_serialization(void)
{
    for (unsigned moved=0;moved<2;moved++) {
        cds(800,600,16);
        HWND a=window(1,WS_POPUP|WS_VISIBLE,800,600);
        HWND b=window(2,WS_POPUP|WS_VISIBLE,640,480);
        show(a); assert(gl_lease(a,800,600,16));
        show(b); uint32_t live=gl_lease(b,640,480,32); assert(live);
        if (moved) u32_window(b)->rect=(RECT){20,30,420,330};
        u32_window(a)->destroying=1;
        w32_user_display_release((uintptr_t)a); assert(DestroyWindow(a));
        assert(w32_user_display_mode(0) && IsWindow(u32_windows[0].handle));
        assert(u32_window(b)->lease.active && u32_window(b)->lease.token==live);
        u32_window(b)->destroying=1;
        w32_user_display_release((uintptr_t)b); assert(DestroyWindow(b));
        assert(!w32_user_display_mode(0) && !held_token && !u32_windows[0].handle);
    }
    cds(640,480,16);
    HWND a=window(1,WS_POPUP|WS_VISIBLE,640,480);
    show(a); assert(gl_lease(a,640,480,16));
    hold_release=1; release_waiting=release_continue=0;
    pthread_t destroyer; assert(!pthread_create(&destroyer,NULL,automatic_destroy,a));
    assert(!pthread_mutex_lock(&response_lock));
    while (!release_waiting) pthread_cond_wait(&response_cond,&response_lock);
    assert(!pthread_mutex_unlock(&response_lock));
    thread_id=2;
    uint8_t dm[156]={0}; w32_put16(dm+36,sizeof(dm)); w32_put32(dm+40,0x1c0000);
    w32_put32(dm+104,32); w32_put32(dm+108,640); w32_put32(dm+112,480);
    assert(ChangeDisplaySettingsA(dm,4)==-1); /* blocked across the release wait */
    thread_id=1;
    assert(!pthread_mutex_lock(&response_lock)); release_continue=1;
    pthread_cond_broadcast(&response_cond); assert(!pthread_mutex_unlock(&response_lock));
    assert(!pthread_join(destroyer,NULL));
    assert(!cds_mode.changing && !w32_user_display_mode(0) && !held_token);
    cds(640,480,16); /* transition state was restored, not left latched */
    a=window(1,WS_POPUP|WS_VISIBLE,640,480); show(a); restore(a);
    puts("PASS fx-u13glerror mixed/moved independent holders and two-thread automatic reset serialization");
}

int main(void) {
    regression_membership_and_serialization();
    grants=releases=0;
    /* A: CDS 640x480x16, then CreateWindow(WS_POPUP|WS_VISIBLE): the game's
     * 16 bpp context aliases the carrier's grant (no second mode switch). */
    cds(640, 480, 16);
    HWND game = window(1, WS_POPUP | WS_VISIBLE, 640, 480);
    show(game);
    uint32_t token = gl_lease(game, 640, 480, 16);
    assert(token && token == u32_windows[0].lease.token && grants == 1);
    for (int frame = 0; frame < 3; frame++) assert(gl_lease(game, 640, 480, 16) == token);
    restore(game);
    puts("PASS fx-hlplay-gl pattern A (CDS before CreateWindow): carrier grant aliased, 3 presents on one token");

    /* fx-glerror: GL initialisation failed before MakeCurrent borrowed the
     * CDS tuple. DestroyWindow reaches this release with DESTROYING set;
     * the private helper must not keep the process's last full-screen mode. */
    cds(640, 480, 16);
    game = window(1, WS_POPUP | WS_VISIBLE, 640, 480);
    u32_window(game)->destroying = 1;
    w32_user_display_release((uintptr_t)game);
    assert(!w32_user_display_mode(0) && !u32_windows[0].handle && !held_token && !holder);
    assert(DestroyWindow(game));
    puts("PASS fx-glerror last drawable destroyed before GL bind: CDS helper and mode retired");

    /* B: Half-Life. The main window exists hidden (WS_POPUP, full-screen
     * size of the launcher), CDS 640x480x16, SetWindowPos to 640x480 (still
     * hidden), hw.dll's wglMakeCurrent on the hidden window, then
     * SetWindowPos(SWP_SHOWWINDOW) and the frames. */
    unsigned before = grants;
    game = window(1, WS_POPUP | WS_CLIPSIBLINGS, 1024, 768);
    /* No CDS yet: the desktop-sized hidden popup is already the full-screen window. */
    assert(u32_gl_lease_eligible(u32_window(game), 1024, 768));
    cds(640, 480, 16);
    u32_window(game)->rect = (RECT){0, 0, 640, 480};
    assert(!IsWindowVisible(game));
    token = gl_lease(game, 640, 480, 16); /* the first wglMakeCurrent, window hidden */
    assert(token && token == u32_windows[0].lease.token && grants == before + 1);
    show(game);
    for (int frame = 0; frame < 3; frame++) assert(gl_lease(game, 640, 480, 16) == token);
    /* A 32 bpp context in the 16 bpp mode (a game that insists on 32 bits)
     * gets its own grant at its own depth, not a refusal. */
    uint32_t deep = gl_lease(game, 640, 480, 32);
    assert(deep && deep != token && u32_window(game)->lease.bpp == 32);
    restore(game);
    puts("PASS fx-hlplay-gl pattern B (hidden window, CDS, MakeCurrent while hidden, shown): lease at MakeCurrent, "
         "presents after show, 32 bpp request regranted");

    /* D: CreateWindow visible first (a desktop-sized popup), then CDS
     * 640x480x16 and MoveWindow to the mode, then the context: the visible
     * game window aliases the carrier's grant, no second mode switch. */
    before = grants;
    game = window(1, WS_POPUP | WS_VISIBLE, 1024, 768);
    show(game);
    cds(640, 480, 16);
    u32_window(game)->rect = (RECT){0, 0, 640, 480};
    token = gl_lease(game, 640, 480, 16);
    assert(token && token == u32_windows[0].lease.token && grants == before + 1);
    for (int frame = 0; frame < 3; frame++) assert(gl_lease(game, 640, 480, 16) == token);
    restore(game);
    puts("PASS fx-hlplay-gl pattern D (visible CreateWindow, then CDS and resize): carrier grant aliased, presents");

    /* C: no CDS: a hidden popup sized to the 1024x768 desktop, context made
     * while hidden, then shown. */
    before = grants;
    game = window(1, WS_POPUP, 1024, 768);
    foreground = game;
    token = gl_lease(game, 1024, 768, 32);
    assert(token && grants == before + 1 && u32_window(game)->lease.width == 1024);
    show(game);
    for (int frame = 0; frame < 3; frame++) assert(gl_lease(game, 1024, 768, 32) == token);
    unsigned released = releases;
    w32_user_display_release((uintptr_t)game);
    assert(!u32_window(game)->lease.active && !held_token && releases == released + 1);
    memset(&u32_windows[1], 0, sizeof(u32_windows[1]) * 3);
    puts("PASS fx-hlplay-gl pattern C (no CDS, hidden desktop-sized popup, shown later): lease at MakeCurrent, presents");

    /* Negative: helper windows never change the display mode. */
    before = grants;
    HWND probe = window(1, WS_POPUP, 1, 1);
    assert(!gl_lease(probe, 1, 1, 32));
    HWND framed = window(2, WS_CAPTION | WS_VISIBLE, 640, 480);
    assert(!gl_lease(framed, 640, 480, 32));
    HWND child = window(3, WS_POPUP | WS_VISIBLE, 640, 480);
    u32_window(child)->parent = framed;
    assert(!gl_lease(child, 640, 480, 32));
    cds(640, 480, 16);
    HWND small = window(3, WS_POPUP, 320, 240);
    assert(!gl_lease(small, 320, 240, 16));
    assert(grants == before + 1); /* only the carrier's */
    u32_windows[3].parent = 0;
    restore(small);
    assert(!locks);
    puts("PASS fx-hlplay-gl negative: hidden 1x1 probe, captioned, child and off-size hidden windows never lease");
    return 0;
}

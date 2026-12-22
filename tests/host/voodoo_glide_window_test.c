/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 4: the window copy of the Glide game DLLs
 * (sdk/voodoo/glide/window.c, window.h) on the host, for each of the four
 * client builds (Glide3x sst1/cvg, Glide2x g2-sst1/g2-cvg). Glide talks to
 * the kernel owner (voodoo_{owner,verify,hw}.c) and the chip model
 * (voodoo_model.h) as in voodoo_glide_test.c / voodoo_glide2_test.c; the
 * window system is a fake that keeps the last frame drawn. The test calls
 * the wrappers the DLLs export under grSstWinOpen, grBufferSwap and
 * grSstWinClose (dll.py WRAPPED).
 *
 * Scenarios (one process each, as Glide keeps its detection per process):
 *   refused     the relay refused at grSstWinOpen (another program holds the
 *               screen): every swap reaches the window, stretched to its
 *               client area, pixel for pixel the board's front buffer
 *               widened as xm_api.c FXgetImage; no regain without an
 *               activation of the window; a refused regain still copies; an
 *               activation with the screen free takes the board again;
 *   revoke      a session holding the relay is revoked by the desktop
 *               (voodoo_owner_revoke, Ctrl+Alt+Del): the glue learns it at
 *               the next swap (and at cm_voodoo_glide_flush, the OpenGL
 *               modules' path), copies, regains only on activation; a
 *               hidden or minimized window gets nothing; a killed session
 *               copies nothing;
 *   deactivate  the program releases the relay itself (Glide2 grSstControl
 *               (GR_CONTROL_DEACTIVATE), Glide3 grDisable(GR_PASSTHRU)): the
 *               frames reach the window, an activation does not take the
 *               board back until the program asks (GR_CONTROL_ACTIVATE /
 *               grEnable(GR_PASSTHRU)); a NULL hWnd is the active window. */
#include "voodoo_transport.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <glide.h>
#include "glue.h"
#include "window.h"
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "user_trap_host.h"

#if defined(CIUKI_GLIDE_CVG)
#define CHIP_CVG 1
#else
#define CHIP_CVG 0
#endif
#if defined(CIUKI_GLIDE2)
#define CHIP_NAME (CHIP_CVG ? "g2-cvg" : "g2-sst1")
#else
#define CHIP_NAME (CHIP_CVG ? "cvg" : "sst1")
#endif
#define PID 79u
#define HWND_GAME 0x00010042u
#define HWND_OTHER 0x00020017u
#define HWND_ACTIVE 0x00030005u
#define W 640u
#define H 480u

#ifdef CIUKI_GLIDE2
FxBool cg_window_grSstWinOpen(FxU32, GrScreenResolution_t, GrScreenRefresh_t, GrColorFormat_t, GrOriginLocation_t, int,
                              int);
void cg_window_grBufferSwap(int);
void cg_window_grSstWinClose(void);
#else
GrContext_t cg_window_grSstWinOpen(FxU32, GrScreenResolution_t, GrScreenRefresh_t, GrColorFormat_t, GrOriginLocation_t,
                                   int, int);
void cg_window_grBufferSwap(FxU32);
FxBool cg_window_grSstWinClose(GrContext_t);
#endif

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct vm m;
static struct voodoo_owner owner;
static int acquires, releases, refuse, last_error;
static uint64_t open_fifo_violations;
static int desk_acquire(void *c) { (void)c; if (refuse) return -16; acquires++; return 0; }
static void desk_release(void *c) { (void)c; releases++; }
static int transport(unsigned command, void *record, uint32_t bytes)
{
    void *k = NULL;
    if (bytes) { k = malloc(bytes); memcpy(k, record, bytes); }
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI)) m.check = 0;
    int e = voodoo_host_control(&owner, PID, command, k, bytes);
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI) && !e) { m.check = 1; open_fifo_violations = m.fifo_violations; }
    if (bytes) { memcpy(record, k, bytes); free(k); }
    if (e && !last_error && command != CM_VOODOO_RELAY) {
        last_error = e;
        fprintf(stderr, "  refused command 0x%x bytes %u error %d why=%s\n", command, bytes, e,
                owner.verifier.why ? owner.verifier.why : "-");
    }
    return e;
}

/* ---- the fake window system ---- */
static struct {
    uint32_t foreground, active, client_w, client_h;
    int visible;
    unsigned draws;
    uint32_t hwnd, cw, ch, width, height;
    uint32_t *frame;
} win;
static uint32_t fake_active(void *c) { (void)c; return win.active; }
static uint32_t fake_foreground(void *c) { (void)c; return win.foreground; }
static int fake_client(void *c, uint32_t hwnd, uint32_t *w, uint32_t *h)
{
    (void)c;
    if (!win.visible || (hwnd != HWND_GAME && hwnd != HWND_ACTIVE)) return 0;
    *w = win.client_w; *h = win.client_h;
    return 1;
}
static int fake_draw(void *c, uint32_t hwnd, uint32_t cw, uint32_t ch, const uint32_t *px, uint32_t w, uint32_t h)
{
    (void)c;
    win.draws++;
    win.hwnd = hwnd; win.cw = cw; win.ch = ch; win.width = w; win.height = h;
    free(win.frame);
    win.frame = malloc((size_t)w * h * 4u);
    if (win.frame) memcpy(win.frame, px, (size_t)w * h * 4u);
    return 0;
}

static unsigned char *window_map(void)
{
    unsigned char *w = mmap(NULL, CM_VOODOO_GLIDE_WINDOW_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (w == MAP_FAILED) return NULL;
    if (mprotect(w + CM_VOODOO_GLIDE_RAM_FIRST, CM_VOODOO_GLIDE_RAM_END - CM_VOODOO_GLIDE_RAM_FIRST,
                 PROT_READ | PROT_WRITE)) return NULL;
    return w;
}
static uint32_t pixel(int buffer, uint32_t x, uint32_t y)
{
    uint32_t at;
    return vm_phys(&m, buffer, x, y, &at) ? vm_fb_load16(&m, at) : 0xdeadu;
}
static uint32_t widen(uint32_t p)
{
    return 0xff000000u | ((p & 0xf800u) >> 8) << 16 | ((p & 0x07e0u) >> 3) << 8 | (p & 0x001fu) << 3;
}
static void safety(const char *when)
{
    CHECK(m.outside == 0);
    CHECK(m.fifo_hits == 0);
    CHECK(m.lock_violations == 0);
    CHECK(m.init_violations == 0);
    CHECK(m.fifo_violations == open_fifo_violations);
    CHECK(m.unknown_packets == 0);
    CHECK(owner.stats.refused == 0 && owner.verifier.stats.refused == 0);
    CHECK(cm_voodoo_glide_stats.stray == 0 && cm_voodoo_glide_stats.float_lvalues == 0);
    CHECK(cm_voodoo_glide_error() == 0 && last_error == 0);
    if (owner.verifier.why || last_error || cm_voodoo_glide_error())
        fprintf(stderr, "  %s %s: verifier=%s owner_error=%d glue_error=%d\n", CHIP_NAME, when,
                owner.verifier.why ? owner.verifier.why : "-", last_error, cm_voodoo_glide_error());
}

static unsigned char *board;
static unsigned frame_no;
#ifdef CIUKI_GLIDE2
static FxBool ctx;
#else
static GrContext_t ctx;
#endif
static void begin(void)
{
    vm_init(&m, CHIP_CVG, DAC_ICS, CHIP_CVG ? 4 : 2, CHIP_CVG ? 2 : 1, 2, CHIP_CVG ? 2 : 0);
    struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    struct voodoo_display d = {0, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, CHIP_CVG ? 0x0002 : 0x0001, 2, &d) == 0);
    user_trap_host_voodoo(&owner, PID);
    board = window_map();
    CHECK(board != NULL);
    memset(&cm_voodoo_glide_stats, 0, sizeof(cm_voodoo_glide_stats));
    memset(&cm_voodoo_glide_window_stats, 0, sizeof(cm_voodoo_glide_window_stats));
    struct cm_voodoo_glide_io gio = {transport, board, CM_VOODOO_OPEN_FULLSCREEN, NULL};   /* as dll.c */
    cm_voodoo_glide_bind(&gio);
    const struct cm_voodoo_glide_gdi gdi = {0, fake_active, fake_foreground, fake_client, fake_draw};
    cm_voodoo_glide_window_bind(&gdi);
    win.visible = 1; win.client_w = 800; win.client_h = 600;
    grGlideInit();
    grSstSelect(0);
}
static int open_session(uint32_t hwnd)
{
    ctx = cg_window_grSstWinOpen(hwnd, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB,
                                 GR_ORIGIN_UPPER_LEFT, 2, 1);
    CHECK(ctx != 0 && owner.state == VOODOO_SESSION);
    if (!ctx || owner.state != VOODOO_SESSION) return 0;
    m.check = 1;
    open_fifo_violations = m.fifo_violations;
    grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
    grDitherMode(GR_DITHER_DISABLE);
    grRenderBuffer(GR_BUFFER_BACKBUFFER);
    return 1;
}
/* One frame: a clear and an 8x4 block written through the LFB at (10, 20),
 * then the exported grBufferSwap. */
static void frame(void)
{
    static uint16_t block[8 * 4];
    frame_no++;
    for (unsigned i = 0; i < 8 * 4; i++) block[i] = (uint16_t)(0xf800u | (frame_no & 0x3fu) << 5 | (i & 0x1fu));
    grBufferClear(0xff000000u | (frame_no * 0x00030507u & 0x00ffffffu), 0, 0xffff);
#ifdef CIUKI_GLIDE2
    CHECK(grLfbWriteRegion(GR_BUFFER_BACKBUFFER, 10, 20, GR_LFB_SRC_FMT_565, 8, 4, 16, block));
#else
    CHECK(grLfbWriteRegion(GR_BUFFER_BACKBUFFER, 10, 20, GR_LFB_SRC_FMT_565, 8, 4, FXFALSE, 16, block));
#endif
    cg_window_grBufferSwap(0);
}
/* The last drawn frame is the board's front buffer, widened, stretched over
 * the client area. */
static void check_copy(uint32_t hwnd)
{
    CHECK(win.hwnd == hwnd && win.cw == win.client_w && win.ch == win.client_h && win.width == W && win.height == H);
    if (!win.frame || win.width != W || win.height != H) return;
    unsigned same = 0;
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) same += win.frame[y * W + x] == widen(pixel(0, x, y));
    CHECK(same == W * H);
    /* orientation: the block is at row 20 from the top of the screen */
    CHECK(win.frame[20 * W + 10] == widen(0xf800u | (frame_no & 0x3fu) << 5));
    CHECK(win.frame[23 * W + 17] == widen(0xf800u | (frame_no & 0x3fu) << 5 | 31u));
    CHECK(win.frame[19 * W + 10] == win.frame[0] && win.frame[24 * W + 10] == win.frame[0]);
    if (same != W * H) fprintf(stderr, "  %s: %u of %u pixels match\n", CHIP_NAME, same, W * H);
}
static void end(void)
{
#ifdef CIUKI_GLIDE2
    cg_window_grSstWinClose();
#else
    cg_window_grSstWinClose(ctx);
#endif
    CHECK(owner.state == VOODOO_IDLE && !owner.fullscreen);
    grGlideShutdown();
    cm_voodoo_glide_window_bind(NULL);
    cm_voodoo_glide_bind(NULL);
    free(win.frame);
    win.frame = NULL;
    if (board) munmap(board, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&m);
}

static void scenario_refused(void)
{
    begin();
    win.foreground = HWND_GAME;
    refuse = 1;                                    /* another program holds the screen */
    if (!open_session(HWND_GAME)) return;
    CHECK(!owner.fullscreen && !cm_voodoo_glide_info()->fullscreen && acquires == 0);
    frame();
    CHECK(win.draws == 1);
    check_copy(HWND_GAME);
    /* the screen is free again, but the window was not activated: no regain */
    refuse = 0;
    frame();
    CHECK(win.draws == 2 && acquires == 0 && cm_voodoo_glide_window_stats.regain_attempts == 0);
    check_copy(HWND_GAME);
    /* activated while the screen is still held: refused, the frame is copied */
    refuse = 1;
    win.foreground = HWND_OTHER;
    frame();
    CHECK(win.draws == 3);
    win.foreground = HWND_GAME;
    frame();
    CHECK(win.draws == 4 && cm_voodoo_glide_window_stats.regain_attempts == 1 && !owner.fullscreen);
    check_copy(HWND_GAME);
    /* activated with the screen free: the board takes the monitor again */
    refuse = 0;
    win.foreground = HWND_OTHER;
    frame();
    win.foreground = HWND_GAME;
    frame();
    CHECK(win.draws == 5 && owner.fullscreen && acquires == 1 && cm_voodoo_glide_window_stats.regained == 1);
    frame();
    CHECK(win.draws == 5 && cm_voodoo_glide_window_stats.shown_by_board == 1);
    /* stretched to another client size */
    voodoo_owner_revoke(&owner, "mode", false);
    win.client_w = 320; win.client_h = 200;
    frame();
    CHECK(win.draws == 6);
    check_copy(HWND_GAME);
    safety("refused");
    end();
    CHECK(releases == 1);
}

static void scenario_revoke(void)
{
    begin();
    win.foreground = HWND_GAME;
    if (!open_session(HWND_GAME)) return;
    CHECK(owner.fullscreen && acquires == 1);
    frame();
    CHECK(win.draws == 0 && cm_voodoo_glide_window_stats.shown_by_board == 1);
    /* Ctrl+Alt+Del: the desktop takes the monitor back (voodoo_display_event) */
    voodoo_owner_revoke(&owner, "attention", false);
    CHECK(!owner.fullscreen && releases == 1 && cm_voodoo_glide_info()->fullscreen);
    /* the OpenGL modules' path: a flush refreshes the relay state */
    CHECK(cm_voodoo_glide_flush() == 0 && !cm_voodoo_glide_info()->fullscreen && !cm_voodoo_glide_info()->lost);
    frame();
    CHECK(win.draws == 1);
    check_copy(HWND_GAME);
    frame();                                       /* still the foreground window: no regain */
    CHECK(win.draws == 2 && acquires == 1 && cm_voodoo_glide_window_stats.regain_attempts == 0);
    check_copy(HWND_GAME);
    /* hidden or minimized: nothing drawn */
    win.visible = 0;
    frame();
    CHECK(win.draws == 2 && cm_voodoo_glide_window_stats.hidden == 1);
    win.visible = 1; win.client_w = 0;
    frame();
    CHECK(win.draws == 2 && cm_voodoo_glide_window_stats.hidden == 2);
    win.client_w = 800;
    /* the user returns to the game: activation takes the board again */
    win.foreground = HWND_OTHER;
    frame();
    CHECK(win.draws == 3);
    win.foreground = HWND_GAME;
    frame();
    CHECK(win.draws == 3 && owner.fullscreen && acquires == 2 && cm_voodoo_glide_window_stats.regained == 1);
    safety("revoke");
    /* a killed session (process fault) copies nothing */
    voodoo_owner_revoke(&owner, "fault", true);
    CHECK(owner.state == VOODOO_LOST && !owner.fullscreen);
    cg_window_grBufferSwap(0);
    CHECK(win.draws == 3 && cm_voodoo_glide_window_stats.errors == 1 && cm_voodoo_glide_info()->lost);
    end();
}

static void scenario_deactivate(void)
{
    begin();
    win.active = HWND_ACTIVE;
    win.foreground = HWND_ACTIVE;
    if (!open_session(0)) return;                  /* NULL hWnd: GetActiveWindow() */
    CHECK(owner.fullscreen);
    /* the program gives the monitor back (WM_ACTIVATEAPP FALSE) */
#ifdef CIUKI_GLIDE2
    CHECK(grSstControl(GR_CONTROL_DEACTIVATE));
#else
    grDisable(GR_PASSTHRU);
#endif
    CHECK(!owner.fullscreen && releases == 1);
    frame();
    CHECK(win.draws == 1);
    check_copy(HWND_ACTIVE);
    /* an activation does not override the program's own choice */
    win.foreground = HWND_OTHER;
    frame();
    win.foreground = HWND_ACTIVE;
    frame();
    CHECK(win.draws == 3 && !owner.fullscreen && cm_voodoo_glide_window_stats.regain_attempts == 0);
    check_copy(HWND_ACTIVE);
#ifdef CIUKI_GLIDE2
    CHECK(grSstControl(GR_CONTROL_ACTIVATE));
#else
    grEnable(GR_PASSTHRU);
#endif
    CHECK(owner.fullscreen && acquires == 2);
    frame();
    CHECK(win.draws == 3 && cm_voodoo_glide_window_stats.shown_by_board == 1);
    safety("deactivate");
    end();
}

int main(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "refused";
    setenv("FX_GLIDE_NO_SPLASH", "1", 1);
    if (!strcmp(which, "refused")) scenario_refused();
    else if (!strcmp(which, "revoke")) scenario_revoke();
    else if (!strcmp(which, "deactivate")) scenario_deactivate();
    else { fprintf(stderr, "unknown scenario %s\n", which); return 2; }
    fprintf(stderr, "  %s %s: window copies=%llu hidden=%llu regain=%llu/%llu shown=%llu errors=%llu\n", CHIP_NAME, which,
            (unsigned long long)cm_voodoo_glide_window_stats.copies, (unsigned long long)cm_voodoo_glide_window_stats.hidden,
            (unsigned long long)cm_voodoo_glide_window_stats.regained,
            (unsigned long long)cm_voodoo_glide_window_stats.regain_attempts,
            (unsigned long long)cm_voodoo_glide_window_stats.shown_by_board,
            (unsigned long long)cm_voodoo_glide_window_stats.errors);
    fprintf(stderr, "voodoo-glide-window %s %s: %s\n", CHIP_NAME, which, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

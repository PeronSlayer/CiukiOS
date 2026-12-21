/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 3 (decision D2): the X.Org modesetting DDX of
 * xf86-video-modesetting 0.9.0 (third_party/xf86-video-modesetting-0.9.0,
 * whole and unchanged) on the unified xddx server, driving the whole
 * Chrome9 module's fixed_iga1 KMS (src/kernel/drivers/video/unichrome/
 * chrome9) booted as the actual VX900 function 1106:7122 against the
 * register model of chrome9_vx900_model.h. The DDX composition (release
 * units, libdrm KMS wrappers, glue, the one server) is linked as one object
 * whose only global names are chrome9_ddx_* (tests/host/test_chrome9_ddx.py),
 * as UNICHROM.CKM links it.
 *
 * The harness is chrome9_port_test.c's platform and display owner, plus the
 * owner's xddx services (allocation, the model clock, the DRM file
 * operations of src/kernel/drivers/video/unichrome/msddx/drm_chrome9.c). One
 * scenario per process (argv[1]):
 *   dvi     DVI sink: X's initial configuration lights DVI-I with the sink's
 *           preferred mode; the root (the DDX's dumb front) is the picture;
 *           the software cursor fallback without cursor_sf; LeaveVT/EnterVT;
 *           CloseScreen and the module's unload give the firmware picture back
 *   clone   DVI and HDMI sinks: one CRTC, the two encoders cloned at the
 *           largest common mode (xf86InitialConfiguration), both signals
 *   cursor  cursor_sf=1: the presenter's two-colour cursor through the
 *           server's core-cursor path to the release's ARGB hardware cursor
 *           (drmmode_load_cursor_argb, MODE_CURSOR2), texel-equal, moved,
 *           hidden */
#define main chrome9_port_main
#include "chrome9_port_test.c"
#undef main
#include "ms_port.h"
#include "drm_chrome9.h"

static struct chrome9_ddx_drm ddx_drm;
static struct xddx_services sv;
static unsigned ddx_log_lines;
static void *s_alloc(void *ctx, size_t n) { (void)ctx; return calloc(1, n ? n : 1); }
static void s_free(void *ctx, void *p, size_t n) { (void)ctx; (void)n; free(p); }
static void s_delay(void *ctx, unsigned us) { (void)ctx; t_delay(NULL, us); }
static uint64_t s_now(void *ctx) { (void)ctx; return M.clock_ns / 1000u; }
static void s_log(void *ctx, const char *format, va_list args)
{
    (void)ctx;
    /* fx-chromeh6 part 4 item 3: the owner's service (chrome9_owner.c
     * ddx_log) formats with the kernel's kvsnprintf subset, so every line
     * arrives finished: the server's own formatter (xddx xserver.c emit)
     * or libdrm's fprintf (msddx/libc.c) made it */
    CHECK(!strcmp(format, "%s"));
    char line[512];
    vsnprintf(line, sizeof(line), format, args);
    ddx_log_lines++;
    t_log(NULL, line);
    if (verbose) fprintf(stderr, "X: %s", line);
}
/* The register, port and aperture services of xddx_open: the module owns
 * the hardware, the KMS DDX reaches it only through DRM files, so each of
 * these fails closed and is counted (expected zero, as in the owner). */
static unsigned foreign_access;
static int s_map(void *ctx, enum xddx_map_kind k, uint64_t phys, uint32_t bytes, void **out)
{ (void)ctx; (void)k; (void)phys; (void)bytes; *out = NULL; foreign_access++; return -EACCES; }
static void s_unmap(void *ctx, enum xddx_map_kind k, void *a, uint32_t bytes)
{ (void)ctx; (void)k; (void)a; (void)bytes; foreign_access++; }
static uint32_t s_reg_read(void *ctx, uint32_t o, unsigned w) { (void)ctx; (void)o; (void)w; foreign_access++; return ~0u; }
static void s_reg_write(void *ctx, uint32_t o, unsigned w, uint32_t v) { (void)ctx; (void)o; (void)w; (void)v; foreign_access++; }
static uint8_t s_in(void *ctx, uint16_t port) { (void)ctx; (void)port; foreign_access++; return 0xff; }
static void s_out(void *ctx, uint16_t port, uint8_t v) { (void)ctx; (void)port; (void)v; foreign_access++; }
static void services(void)
{
    ddx_drm = (struct chrome9_ddx_drm){ .port = port,
        .pci = { .vendor = 0x1106, .device = CHROME9_PORT_DEVICE_VX900, .revision = 0, .bar0 = BAR0_BUS,
                 .primary = true, .bar = {BAR0_BUS, BAR1_BUS, BAR2_BUS},
                 .bar_bytes = {C9M_REG_BYTES, C9M_REG_BYTES, VRAM_BYTES}, .domain = 0, .bus = 0, .dev = 1, .func = 0 } };
    sv = (struct xddx_services){ .ctx = &M, .map = s_map, .unmap = s_unmap, .reg_read = s_reg_read,
                                 .reg_write = s_reg_write, .port_in = s_in, .port_out = s_out, .delay_us = s_delay,
                                 .now_us = s_now, .alloc = s_alloc, .free = s_free, .log = s_log,
                                 .drm = &chrome9_ddx_drm_ops, .drm_ctx = &ddx_drm };
}

static struct xddx *ddx_start(unsigned w, unsigned h, struct chrome9_ddx_surface *s)
{
    services();
    struct xddx_layout l = { .bpp = 32, .depth = 24, .pitch_pixels = w };
    struct xddx_mode m = { .width = w, .height = h, .refresh = 60 };
    struct xddx *p = NULL;
    int e = chrome9_ddx_start(&ddx_drm.pci, &sv, &l, &m, &p, s);
    if (e) {
        fprintf(stderr, "chrome9_ddx_start: %d fault %s\n", e, p ? chrome9_ddx_fault(p) : "(none)");
        fail_dump();
    }
    CHECK_EQ(e, 0);
    CHECK(p);
    return p;
}
/* The front as the port harness's framebuffer record (kms_px, check_frame). */
static struct kms_fb front_of(const struct chrome9_ddx_surface *s)
{
    struct kms_fb b = { .fb = s->fb_id, .pitch = s->pitch, .width = s->width, .height = s->height, .size = s->bytes };
    b.view.pixels = s->pixels;
    b.view.bytes = s->bytes;
    return b;
}
static struct drm_mode_modeinfo mode_of(const struct c9m_dtd *d)
{
    struct drm_mode_modeinfo m = { .clock = d->khz, .hdisplay = d->h, .hsync_start = d->hss, .hsync_end = d->hse,
        .htotal = d->ht, .vdisplay = d->v, .vsync_start = d->vss, .vsync_end = d->vse, .vtotal = d->vt };
    m.flags = (d->phsync ? DRM_MODE_FLAG_PHSYNC : DRM_MODE_FLAG_NHSYNC) | (d->pvsync ? DRM_MODE_FLAG_PVSYNC : DRM_MODE_FLAG_NVSYNC);
    return m;
}
/* The established 1024x768@60 (VESA DMT, drm_edid.c edid_est_modes). */
static const struct drm_mode_modeinfo XGA = { .clock = 65000, .hdisplay = 1024, .hsync_start = 1048, .hsync_end = 1184,
    .htotal = 1344, .vdisplay = 768, .vsync_start = 771, .vsync_end = 777, .vtotal = 806,
    .flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC };

static void ddx_stop(struct xddx *p)
{
    int e = chrome9_ddx_destroy(p);
    if (e) fprintf(stderr, "chrome9_ddx_destroy: %d fault %s\n", e, chrome9_ddx_fault(p));
    CHECK_EQ(e, 0);
    CHECK_EQ(ddx_drm.files, 0);
    CHECK_EQ(ddx_drm.mappings, 0);
    CHECK_EQ(ddx_drm.views, 0);
    CHECK_EQ(foreign_access, 0);
}

static void scenario_dvi(void)
{
    c9m_display_boot(&M);
    c9m_edid(M.disp.dvi_edid, &DVI_SINK, "CIUKI DVI");
    M.disp.dvi_sink = true;
    display_params(false);
    create_ok();
    struct chrome9_ddx_surface s;
    struct xddx *p = ddx_start(1280, 1024, &s);
    /* the start's root cursor load already found no cursor plane */
    CHECK(!chrome9_ddx_cursor_capable(p));
    CHECK_EQ(s.width, 1280);
    CHECK_EQ(s.height, 1024);
    CHECK_EQ(s.bpp, 32);
    CHECK_EQ(s.depth, 24);
    struct drm_mode_modeinfo big = mode_of(&DVI_SINK);
    display_settle();
    check_timing(&big, s.pitch);
    const char *why = c9m_dvi_signal(&M);
    if (why) { fprintf(stderr, "DVI: %s\n", why); CHECK(0); }
    struct c9m_timing t;
    c9m_timing(&M, &t);
    CHECK_EQ(t.location, 1);                                  /* translated SF: the DDX's dumb front */
    struct kms_fb b = front_of(&s);
    kms_fill(&b, 0, 0, s.width, s.height, 5);
    unsigned samples = check_frame(&b, &big);
    /* a server turn: msBlockHandler publishes the root's damage (DIRTYFB) */
    int ready = chrome9_ddx_dispatch(p);
    CHECK(ready >= 0);
    kms_fill(&b, 40, 60, 500, 300, 6);
    check_frame(&b, &big);
    /* no cursor plane without cursor_sf: the release falls back to its
     * software cursor (drmmode_load_cursor_argb, MODE_CURSOR refused) */
    uint32_t mask[32], image[32];
    for (unsigned y = 0; y < 32; y++) { mask[y] = y < 20 ? 0xfff00000u : 0; image[y] = y < 20 ? 0xf0f00000u : 0; }
    CHECK_EQ(chrome9_ddx_cursor_image(p, mask, image, 0x000000, 0xffffff), -EOPNOTSUPP);
    CHECK(!chrome9_ddx_cursor_capable(p));
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL] & 5u, 0);
    /* LeaveVT drops mastership, the picture stays; EnterVT sets it again */
    CHECK_EQ(chrome9_ddx_leave(p), 0);
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    unsigned starts = M.disp.timing_starts;
    struct xddx_layout l = { .bpp = 32, .depth = 24, .pitch_pixels = 1280 };
    struct xddx_mode m = { .width = 1280, .height = 1024, .refresh = 60 };
    /* another primary client opened while X is away takes mastership
     * (drm_auth.c drm_master_open); EnterVT's SetMaster and mode set fail
     * and the server logs both (driver.c SetMaster, drmmode_display.c
     * drmmode_set_mode_major). Upstream 0.9.0 returns the failed
     * drmModeSetCrtc's nonzero value as its Bool (drmmode_display.c
     * 393-399), so EnterVT reports success, the CRTC as LeaveVT left it.
     * With that client closed, the next LeaveVT/EnterVT sets the mode. */
    unsigned lines = ddx_log_lines;
    struct linuxdrm_file *other = open_client(77);
    CHECK_EQ(chrome9_ddx_enter(p, &l, &m), 0);
    CHECK(log_find("(EE) drmSetMaster failed: Device or resource busy"));
    CHECK(log_find("(EE) failed to set mode: Permission denied"));
    unsigned refused_lines = ddx_log_lines - lines;
    CHECK(refused_lines >= 2);
    CHECK_EQ(M.disp.timing_starts, starts);                   /* no mode set reached the CRTC */
    CHECK_EQ(linuxdrm_close(other), 0);
    CHECK_EQ(chrome9_ddx_leave(p), 0);
    CHECK_EQ(chrome9_ddx_enter(p, &l, &m), 0);
    display_settle();
    check_timing(&big, s.pitch);
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    struct chrome9_ddx_surface s2;
    CHECK_EQ(chrome9_ddx_surface(p, &s2), 0);
    CHECK(s2.pixels == s.pixels && s2.fb_id == s.fb_id);
    check_frame(&b, &big);
    /* CloseScreen: the front's framebuffer removed (the CRTC off), the
     * file closed; then the module's unload restores the firmware picture */
    ddx_stop(p);
    CHECK(!M.disp.running);
    destroy_ok();
    check_restored();
    check_display_restored(false);
    display_settle();
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    printf("dvi: xf86-video-modesetting 0.9.0 on xddx drove fixed_iga1 KMS: DVI-I lit at the sink's preferred "
           "1280x1024@60 (timing/PLL/pitch/fetch/LUT/DVP1 decoded equal), the root is the DDX's dumb front through "
           "the GART (%u samples equal), server turn ok, software cursor fallback without cursor_sf, LeaveVT/EnterVT "
           "re-set the mode on the same front (refused first while another client held mastership: %u server error "
           "lines, each handed over finished); CloseScreen turned the CRTC off and closed the DRM file; the unload "
           "restored the firmware picture; %u server log lines PASS\n", samples, refused_lines, ddx_log_lines);
}

static void scenario_clone(void)
{
    c9m_display_boot(&M);
    c9m_edid(M.disp.dvi_edid, &DVI_SINK, "CIUKI DVI");
    c9m_edid(M.disp.hdmi_edid, &HDMI_SINK, "CIUKI HDMI");
    M.disp.dvi_sink = true;
    M.disp.hdmi_sink = true;
    display_params(false);
    create_ok();
    struct chrome9_ddx_surface s;
    struct xddx *p = ddx_start(1024, 768, &s);
    CHECK_EQ(s.width, 1024);
    CHECK_EQ(s.height, 768);
    display_settle();
    check_timing(&XGA, s.pitch);
    const char *why = c9m_dvi_signal(&M);
    if (why) { fprintf(stderr, "DVI: %s\n", why); CHECK(0); }
    why = c9m_hdmi_signal(&M);
    if (why) { fprintf(stderr, "HDMI: %s\n", why); CHECK(0); }
    struct kms_fb b = front_of(&s);
    kms_fill(&b, 0, 0, s.width, s.height, 7);
    unsigned samples = check_frame(&b, &XGA);
    ddx_stop(p);
    CHECK(!M.disp.running);
    CHECK(c9m_hdmi_signal(&M) != NULL);
    destroy_ok();
    check_restored();
    check_display_restored(true);
    display_settle();
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    printf("clone: DVI-I and HDMI-A sinks, one CRTC: X cloned both encoders at the largest common mode 1024x768@60, "
           "DVI and HDMI (TMDS range, PLL, polarity) signals valid, %u samples of the DDX's front equal; CloseScreen "
           "turned both off, the unload restored the firmware picture PASS\n", samples);
}

static void scenario_cursor_ddx(void)
{
    c9m_display_boot(&M);
    display_params(true);
    create_ok();
    struct chrome9_ddx_surface s;
    struct xddx *p = ddx_start(1024, 768, &s);
    display_settle();
    check_timing(&XGA, s.pitch);
    CHECK(chrome9_ddx_cursor_capable(p));
    struct kms_fb b = front_of(&s);
    kms_fill(&b, 0, 0, s.width, s.height, 8);
    uint32_t mask[32], image[32];
    for (unsigned y = 0; y < 32; y++) {
        mask[y] = y < 24 ? 0xffff0000u >> (y & 3) : 0;
        image[y] = y < 24 ? 0xf0f0f000u >> (y & 3) : 0;
    }
    const uint32_t fg = 0x00ff8040u, bg = 0x00102030u;
    CHECK_EQ(chrome9_ddx_cursor_image(p, mask, image, bg, fg), 0);
    CHECK_EQ(chrome9_ddx_cursor_move(p, 300, 200), 0);
    CHECK_EQ(chrome9_ddx_cursor_show(p, true), 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL], 0x36000005u);
    CHECK(!(M.disp.cursor[C9M_CUR_BASE] & (1u << 29)));
    CHECK_EQ(M.disp.cursor_base_while_on, 0);
    unsigned texels = 0;
    for (unsigned y = 0; y < 32; y++)
        for (unsigned x = 0; x < 32; x++) {
            uint32_t argb = 0;
            CHECK(c9m_cursor_texel(&M, 300 + x, 200 + y, &argb));
            bool in = mask[y] & (0x80000000u >> x), on = image[y] & (0x80000000u >> x);
            uint32_t want = in ? 0xff000000u | (on ? fg : bg) : 0;
            if (argb != want) { fprintf(stderr, "texel %u,%u %08x want %08x\n", x, y, argb, want); CHECK(0); }
            texels++;
        }
    CHECK_EQ(chrome9_ddx_cursor_move(p, 500, 400), 0);
    uint32_t argb = 0;
    CHECK(c9m_cursor_texel(&M, 500, 400, &argb));
    CHECK_EQ(argb, (mask[0] & 0x80000000u) ? 0xff000000u | ((image[0] & 0x80000000u) ? fg : bg) : 0);
    CHECK_EQ(chrome9_ddx_cursor_show(p, false), 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL] & 5u, 0);
    ddx_stop(p);
    destroy_ok();
    check_restored();
    check_display_restored(false);
    printf("cursor: cursor_sf=1, the presenter's 32x32 two-colour cursor through xddx's core-cursor path to the "
           "release's ARGB cursor (drmmode_load_cursor_argb, MODE_CURSOR2 into the SL icon node): %u texels equal at "
           "300,200, moved to 500,400, hidden; teardown restored the icon registers PASS\n", texels);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s scenario\n", argv[0]); return 2; }
    verbose = getenv("CHROME9_VERBOSE") != NULL;
    model_boot();
    guest_init();
    layer_init();
    const char *s = argv[1];
    if (!strcmp(s, "dvi")) scenario_dvi();
    else if (!strcmp(s, "clone")) scenario_clone();
    else if (!strcmp(s, "cursor")) scenario_cursor_ddx();
    else { fprintf(stderr, "unknown scenario %s\n", s); return 2; }
    CHECK_EQ(M.shadow_live, 0);
    CHECK_EQ(ioremaps + ioremap_refused, 0);
    CHECK_EQ(ioremap_live, 0);
    free(M.shadow);
    free(M.vram);
    return 0;
}

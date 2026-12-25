/* fx-resize: the Control Panel (apps/control) at its minimum, default and maximised sizes: Home and every applet
 * page, with the panel's host fixture data (control_test.c's machine: 511 MiB, six processes, the display fixture,
 * three wallpapers). SPDX-License-Identifier: MIT */
#include "present_stub.h"
#include "control.h"
#include "display_fixture.h"
#include "resize_audit.h"
#include <assert.h>
#include <errno.h>

static char saved[CFG_TEXT_MAX]; static size_t saved_n;
static int load(void *c, char *t, size_t s, size_t *n)
{
    (void)c;
    if (!saved_n || saved_n > s) { errno = saved_n ? EFBIG : ENOENT; return -1; }
    memcpy(t, saved, saved_n); *n = saved_n; return 0;
}
static int save(void *c, const char *t, size_t n)
{ (void)c; if (n >= sizeof(saved)) return -1; memcpy(saved, t, n); saved[n] = 0; saved_n = n; return 0; }
static int apply(void *c, unsigned r, int v, int m) { (void)c; (void)r; (void)v; (void)m; return 0; }
static int mixer(void *c, int *v, int *m) { (void)c; *v = 70; *m = 0; return 0; }
static uint64_t now(void *c) { (void)c; return 1791763200ull + 20 * 3600 + 46 * 60 + 12; }
static int display(void *c, struct ciuki_display_info *d) { (void)c; display_fixture(d); return 0; }
static int wallpapers(void *c, char names[][CFG_PATH_MAX], unsigned capacity)
{
    (void)c;
    unsigned n = capacity < 3 ? capacity : 3;
    for (unsigned k = 0; k < n; k++) snprintf(names[k], CFG_PATH_MAX, "%s/Ciuk%u.png", CFG_WALLPAPER_DIR, k + 1);
    return (int)n;
}
static int decode(void *c, const char *path, struct desk_image *out) { (void)c; (void)path; (void)out; errno = ENOENT; return -1; }
static uint32_t portrait[256 * 256];
static struct cp_app a; static struct du_ui u;

/* fx-resize round 2 (review F2): the Fonts page paints its status line and preview after the widgets
 * (cp_fonts_paint through u->paint). The page is rendered without and with that paint; the pixels it changes (the
 * painted area) must lie below the font list and meet no shown control, and it must paint something. Measured from
 * pixels, so the same check runs on the parent tree. */
static int fonts_check(struct du_ui *ui, const char *size, void *ctx)
{
    (void)ctx;
    const struct du_widget *list = du_get(ui, CP_FONT_LIST);
    if (!list) { fprintf(stderr, "resize-audit fonts %s: no font list\n", size); return 1; }
    size_t n = (size_t)ui->canvas.width * (size_t)ui->canvas.height;
    uint32_t *plain = malloc(n * 4); assert(plain);
    void (*paint)(struct du_ui *, void *) = ui->paint;
    ui->paint = NULL; ui->dirty = 1; du_render(ui);
    memcpy(plain, ui->canvas.pixels, n * 4);
    ui->paint = paint; ui->dirty = 1; du_render(ui);
    int x0 = ui->canvas.width, y0 = ui->canvas.height, x1 = -1, y1 = -1;
    for (int y = 0; y < ui->canvas.height; y++)
        for (int x = 0; x < ui->canvas.width; x++) {
            size_t k = (size_t)y * (size_t)ui->canvas.width + (size_t)x;
            if ((plain[k] & 0xffffff) == (ui->canvas.pixels[k] & 0xffffff)) continue;
            x0 = x < x0 ? x : x0; y0 = y < y0 ? y : y0;
            x1 = x > x1 ? x : x1; y1 = y > y1 ? y : y1;
        }
    free(plain);
    if (x1 < 0) { fprintf(stderr, "resize-audit fonts %s: no preview painted\n", size); return 1; }
    struct du_rect area = {x0, y0, x1 - x0 + 1, y1 - y0 + 1};
    int failures = 0;
    if (area.y < list->box.y + list->box.h) {
        fprintf(stderr, "resize-audit fonts %s: preview {%d,%d,%d,%d} painted over the font list {%d,%d,%d,%d}\n", size,
                area.x, area.y, area.w, area.h, list->box.x, list->box.y, list->box.w, list->box.h);
        failures++;
    }
    for (unsigned i = 0; i < ui->count; i++) {
        const struct du_widget *w = &ui->widgets[i];
        if (!ra_shown(w) || ra_container(w->kind) || w->id == CP_FONT_LIST) continue;
        if (ra_meet(area, w->box)) {
            fprintf(stderr, "resize-audit fonts %s: preview {%d,%d,%d,%d} meets widget %d\n", size, area.x, area.y, area.w,
                    area.h, w->id);
            failures++;
        }
    }
    return failures;
}
static void fixture(void)
{
    memset(&a, 0, sizeof(a)); saved_n = 0;
    a.host = (struct cp_host){.load = load, .save = save, .wallpapers = wallpapers, .decode = decode, .mixer = mixer,
                              .apply = apply, .now = now, .display = display, .portrait = portrait, .screen_w = 1024, .screen_h = 768,
                              .version = "0.9.0-prealpha", .build = "host-preview", .machine = "i686",
                              .mem_total_k = 511u * 1024, .mem_free_k = 480u * 1024, .processes = 6};
}

int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    int failures = 0;
    static const struct { int page; const char *name; } pages[] = {
        {CP_HOME, "control-home"}, {CP_DISPLAY, "control-display"}, {CP_MOUSE, "control-mouse"},
        {CP_KEYBOARD, "control-keyboard"}, {CP_SOUNDS, "control-sounds"}, {CP_DATETIME, "control-datetime"},
        {CP_SYSTEM, "control-system"}, {CP_DEVICES, "control-devices"}, {CP_DRIVERS, "control-drivers"},
        {CP_NETWORK, "control-network"}, {CP_POWER, "control-power"}, {CP_ADAPTER, "control-adapter"},
        {CP_FONTS, "control-fonts"}, {CP_AUTOPLAY, "control-autoplay"}, {CP_UNINSTALL, "control-uninstall"},
        {CP_JOYSTICK, "control-joystick"}, {CP_MULTIMEDIA, "control-multimedia"}, {CP_USERS, "control-users"},
        {CP_PASSWORDS, "control-passwords"}, {CP_REGIONAL, "control-regional"}, {CP_INTERNET, "control-internet"},
        {CP_ADDHW, "control-addhw"}, {CP_ACCESS, "control-access"}, {CP_TASKBAR, "control-taskbar"},
        {CP_MODEMS, "control-modems"}, {CP_TELEPHONY, "control-telephony"}, {CP_NOTIFICATIONS, "control-notifications"},
        {CP_DESKTOP_THEMES, "control-themes"}, {CP_VISUAL_EFFECTS, "control-effects"}, {CP_DESKTOP_WEB, "control-desktop-web"},
        {CP_PRINTERS_PAGE, "control-printers"}, {CP_DEFAULT_PROGRAMS, "control-default-programs"}, {CP_PCCARD, "control-pccard"},
        {CP_UPDATE, "control-update"},   /* fx-updatedist */
    };
    const char *only = getenv("RESIZE_CONTROL_PAGE");
    for (unsigned k = 0; k < sizeof(pages) / sizeof(pages[0]); k++) {
        if (only && strcmp(only, pages[k].name)) continue;
        uint32_t *pixels = calloc(CP_WIDTH * CP_HEIGHT, 4); assert(pixels);
        fixture();
        du_init(&u, pixels, CP_WIDTH, CP_HEIGHT);
        u.focused_window = 1;
        assert(!cp_attach(&a, &u, pages[k].page));
        struct ra_case c = { .name = pages[k].name, .default_w = CP_WIDTH, .default_h = CP_HEIGHT,
                             .min_w = CP_WIDTH, .min_h = CP_HEIGHT, .folder = folder };
        if (pages[k].page == CP_FONTS) { c.check = fonts_check; c.ctx = &a; }
        failures += ra_run(&c, &u, &pixels);
        du_release(&u);
        free(pixels);
    }
    /* fx-resize round 2 (review F2): Control Panel opens at the size remembered from an earlier session
     * (main.c panel_size/remember_size), here 800x600, not at CP_WIDTH x CP_HEIGHT: du_init takes that surface and
     * the page, built for CP_WIDTH x CP_HEIGHT, is relaid to it (app.c du_relayout). */
    if (!only || !strcmp(only, "control-fonts-remembered")) {
        uint32_t *pixels = calloc(800 * 600, 4); assert(pixels);
        fixture();
        du_init(&u, pixels, 800, 600);
        u.focused_window = 1;
        assert(!cp_attach(&a, &u, CP_FONTS));
        struct ra_case c = { .name = "control-fonts-remembered", .default_w = 800, .default_h = 600,
                             .min_w = CP_WIDTH, .min_h = CP_HEIGHT, .folder = folder, .check = fonts_check, .ctx = &a };
        failures += ra_run(&c, &u, &pixels);
        du_release(&u);
        free(pixels);
    }
    printf("resize-audit control pages failures=%d\n", failures);
    return failures ? 1 : 0;
}

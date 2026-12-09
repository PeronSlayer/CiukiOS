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
    };
    const char *only = getenv("RESIZE_CONTROL_PAGE");
    for (unsigned k = 0; k < sizeof(pages) / sizeof(pages[0]); k++) {
        if (only && strcmp(only, pages[k].name)) continue;
        uint32_t *pixels = calloc(CP_WIDTH * CP_HEIGHT, 4); assert(pixels);
        memset(&a, 0, sizeof(a)); saved_n = 0;
        a.host = (struct cp_host){.load = load, .save = save, .wallpapers = wallpapers, .decode = decode, .mixer = mixer,
                                  .apply = apply, .now = now, .display = display, .portrait = portrait, .screen_w = 1024, .screen_h = 768,
                                  .version = "0.9.0-prealpha", .build = "host-preview", .machine = "i686",
                                  .mem_total_k = 511u * 1024, .mem_free_k = 480u * 1024, .processes = 6};
        du_init(&u, pixels, CP_WIDTH, CP_HEIGHT);
        u.focused_window = 1;
        assert(!cp_attach(&a, &u, pages[k].page));
        struct ra_case c = { .name = pages[k].name, .default_w = CP_WIDTH, .default_h = CP_HEIGHT,
                             .min_w = CP_WIDTH, .min_h = CP_HEIGHT, .folder = folder };
        failures += ra_run(&c, &u, &pixels);
        du_release(&u);
        free(pixels);
    }
    printf("resize-audit control pages failures=%d\n", failures);
    return failures ? 1 : 0;
}

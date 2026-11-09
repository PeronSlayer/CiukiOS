/* fx-l10n control lane: every Control Panel page and tab rendered in the
 * session language, with the layout_audit.h text-fit audit.
 * usage: control_l10n portrait.xrgb [out-folder]
 * Host review harness (docs/validation/fx-l10n-cp.md); never guest evidence.
 * SPDX-License-Identifier: MIT */
#include "control.h"
#include "display_fixture.h"
#include "layout_audit.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static char saved[CFG_TEXT_MAX]; static size_t saved_n;
static int load(void *c, char *t, size_t s, size_t *n) { (void)c; if (!saved_n || saved_n > s) { errno = saved_n ? EFBIG : ENOENT; return -1; } memcpy(t, saved, saved_n); *n = saved_n; return 0; }
static int save(void *c, const char *t, size_t n) { (void)c; if (n > sizeof(saved)) return -1; memcpy(saved, t, n); saved_n = n; return 0; }
static int mixer(void *c, int *v, int *m) { (void)c; *v = 70; *m = 0; return 0; }
static int apply(void *c, unsigned r, int v, int m) { (void)c; (void)r; (void)v; (void)m; return 0; }
static uint64_t now(void *c) { (void)c; return 1791763200ull + 20 * 3600 + 46 * 60 + 12; }
static int display(void *c, struct ciuki_display_info *d) { (void)c; display_fixture(d); return 0; }
static const char *const pages[] = {"home", "display", "mouse", "keyboard", "sounds", "datetime", "system", "devices", "drivers",
    "network", "power", "adapter", "fonts", "autoplay", "programs", "joystick", "multimedia", "users", "passwords", "regional",
    "internet", "addhw", "access", "taskbar", "modems", "telephony", "notifications"};
static uint32_t portrait[256 * 256], pixels[CP_WIDTH * CP_HEIGHT];
static struct cp_app a; static struct du_ui u;
static const struct du_widget *tabs_widget(void)
{
    for (unsigned i = 0; i < u.count; i++)
        if (u.widgets[i].kind == DU_TABS && !u.widgets[i].hidden && u.widgets[i].count > 1) return &u.widgets[i];
    return NULL;
}
static unsigned frame(const char *folder, const char *name)
{
    u.dirty = 1; du_render(&u);
    la_save(folder, name, pixels, CP_WIDTH, CP_HEIGHT);
    return la_audit(&u, name, CP_WIDTH);
}
int main(int argc, char **argv)
{
    assert(argc >= 2);
    const char *folder = argc > 2 ? argv[2] : NULL;
    FILE *f = fopen(argv[1], "rb"); assert(f && fread(portrait, 4, 256 * 256, f) == 256 * 256); fclose(f);
    unsigned frames = 0, issues = 0;
    for (unsigned p = 0; p < sizeof(pages) / sizeof(*pages); p++) {
        memset(&a, 0, sizeof(a)); memset(&u, 0, sizeof(u)); saved_n = 0;
        a.host = (struct cp_host){.load = load, .save = save, .mixer = mixer, .apply = apply, .now = now, .display = display, .portrait = portrait,
                                  .screen_w = 1024, .screen_h = 768, .version = "0.9.0-prealpha", .build = "host-preview",
                                  .machine = "i686", .mem_total_k = 511u * 1024, .mem_free_k = 480u * 1024, .processes = 6};
        du_init(&u, pixels, CP_WIDTH, CP_HEIGHT);
        u.focused_window = 1;
        assert(!cp_attach(&a, &u, cp_page_index(pages[p])));
        char name[64]; snprintf(name, sizeof(name), "control-%s", pages[p]);
        issues += frame(folder, name); frames++;
        const struct du_widget *t = tabs_widget();
        unsigned count = t ? t->count : 0;
        for (unsigned k = 1; k < count && k < 12; k++) {
            t = tabs_widget();
            if (!t) break;
            struct du_event e = {.type = DU_EV_SELECT, .id = t->id, .index = (int)k};
            if (u.event) u.event(&u, &e, u.user);
            snprintf(name, sizeof(name), "control-%s-tab%u", pages[p], k);
            issues += frame(folder, name); frames++;
        }
        cp_detach(&a);
    }
    printf("FRAMES %u ISSUES %u\n", frames, issues);
    return 0;
}

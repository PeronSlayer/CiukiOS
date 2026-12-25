/* fx-voodoo12 round 3: the 3D add-in board's Display Properties tab
 * (apps/control/voodoo_page.inc) in the production Control Panel and
 * toolkit: the fifth tab only with a Voodoo board (titled as 3dfx titled
 * it), its controls, Apply writing the values Glide and opengl32 read into
 * HKLM\Software\3Dfx Interactive\Voodoo2\Glide and \D3D through the W32R
 * exchange, an administrator refusal, and no tab without a board.
 * fx-voodoo12 round 5 (point 4): on a Voodoo Graphics board the tab is
 * 3DFXPS.DLL's counterpart: one refresh rate, gamma in tenths, one vertical
 * sync setting, saved in C:\WINDOWS\GLIDEENV.BAT (here in memory).
 * SPDX-License-Identifier: MIT */
#include "present_stub.h"
#include "control.h"
#include "acc_test.h"
#include "display_fixture.h"
#include <assert.h>
#define CHECK(c) assert(c)
#include "../voodoo_registry_fixture.h"
#include "voodoo_page.h"   /* fx-integfix6: the page's own state (cpv_page) */

static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH * CP_HEIGHT];
static unsigned board_device = 0x0002;
/* fx-integfix6: the host's generic lookup (control.h pci_present) answers
 * from the page's own table (voodoo_page.inc), not from a list of its own. */
static uint32_t pci_present(void *ctx, const struct cp_pci_id *ids, unsigned count)
{
    (void)ctx;
    for (unsigned k = 0; board_device && k < count; k++)
        if (ids[k].vendor == 0x121a && ids[k].device == board_device) return 0x121a0000u | board_device;
    return 0;
}
static int display(void *ctx, struct ciuki_display_info *out) { (void)ctx; display_fixture(out); return 0; }
static int settings_load(void *c, char *s, size_t cap, size_t *n)
{ (void)c; const char text[] = "version=1\nwallpaper=none\n"; assert(cap >= sizeof(text)); memcpy(s, text, sizeof(text)); *n = sizeof(text) - 1; return 0; }
static struct du_widget *tabs(void)
{ for (unsigned i = 0; i < ui.count; i++) if (ui.widgets[i].kind == DU_TABS) return &ui.widgets[i]; return NULL; }
static const char *status(void)
{
    for (unsigned i = 0; i < ui.count; i++) if (ui.widgets[i].kind == DU_LABEL && ui.widgets[i].id == 3) return ui.widgets[i].text;
    return "";
}
static void render(const char *folder, const char *name)
{ du_render(&ui); du_tick(&ui, ui.now + 1000000000ull); du_render(&ui); if (folder) at_save(folder, name, &ui); }
#define GLIDE "Software\\3Dfx Interactive\\Voodoo2\\Glide"
static char file_text[512];
static unsigned file_bytes, file_writes;
static int file_io(void *ctx, const char *name, int write, char *text, unsigned cap, unsigned *bytes)
{
    (void)ctx;
    assert(!strcmp(name, "GLIDEENV.BAT"));                              /* the page names its Windows-directory file */
    if (write) { assert(*bytes < sizeof(file_text)); memcpy(file_text, text, *bytes); file_bytes = *bytes; file_writes++; return 0; }
    *bytes = file_bytes < cap ? file_bytes : cap;
    memcpy(text, file_text, *bytes);
    return 0;
}
#define D3D "Software\\3Dfx Interactive\\Voodoo2\\D3D"

int main(int argc, char **argv)
{
    const char *renders = argc > 1 ? argv[1] : NULL;
    vr_reset();
    put_text(GLIDE, "SSTV2_REFRESH_800x600", "75");                    /* an earlier setting is shown */
    app.host = (struct cp_host){.load = settings_load, .display = display, .pci_present = pci_present, .w32_registry = exchange,
                                .windows_file = file_io,
                                .screen_w = 1024, .screen_h = 768, .version = "host", .build = "host", .machine = "i686"};
    du_init(&ui, pixels, CP_WIDTH, CP_HEIGHT); ui.focused_window = 1;
    assert(!cp_attach(&app, &ui, CP_DISPLAY));
    assert(app.page == CP_DISPLAY && tabs() && tabs()->count == 5);
    assert(!strcmp(app.display_tabs[4].text[0], "3Dfx Voodoo2"));
    assert(exchanges == 0);                                              /* nothing read before the tab opens */
    du_post(&ui, DU_EV_SELECT, CP_DISPLAY_TABS_ID, 4);
    assert(app.display_tab == CP_BOARD && tabs()->active == 4);
    assert(du_get(&ui, CP_VOODOO_GL) && du_get(&ui, CP_VOODOO_GL)->value == CP_VOODOO_GL_FULLSCREEN);
    assert(du_get(&ui, CP_VOODOO_GLIDE_VSYNC)->value == 1 && du_get(&ui, CP_VOODOO_D3D_VSYNC)->value == 1);
    assert(cpv_page.settings.refresh[3] == 75 && !strcmp(du_get(&ui, CP_VOODOO_GAMMA_TEXT)->text, "1.30"));
    render(renders, "control-display-voodoo2");
    /* the 800x600 rate shows the stored 75 Hz (index 2) */
    du_post(&ui, DU_EV_SELECT, CP_VOODOO_MODE, 3);
    assert(cpv_page.mode == 3 && du_get(&ui, CP_VOODOO_RATE)->value == 2);
    /* edits: windowed programs too, 640x480 at 85 Hz, gamma 1.70, no vsync in Glide */
    du_post(&ui, DU_EV_SELECT, CP_VOODOO_GL, CP_VOODOO_GL_WINDOW);
    du_post(&ui, DU_EV_SELECT, CP_VOODOO_MODE, 2);
    du_post(&ui, DU_EV_SELECT, CP_VOODOO_RATE, 3);
    du_post(&ui, DU_EV_CHANGE, CP_VOODOO_GAMMA, 170);
    du_post(&ui, DU_EV_CHANGE, CP_VOODOO_GLIDE_VSYNC, 0);
    assert(app.board.dirty && !strcmp(du_get(&ui, CP_VOODOO_GAMMA_TEXT)->text, "1.70"));
    assert(!du_get(&ui, CP_APPLY)->disabled);                            /* a board change enables Apply */
    assert(!vr_text(GLIDE, "MESA_GLX_FX"));                                /* nothing written before Apply */
    du_post(&ui, DU_EV_ACTIVATE, CP_APPLY, 0);
    assert(!app.board.dirty && flushes == 2);
    assert(!strcmp(vr_text(GLIDE, "MESA_GLX_FX"), "window") && !strcmp(vr_text(GLIDE, "SSTV2_REFRESH_640x480"), "85"));
    assert(!strcmp(vr_text(GLIDE, "SSTV2_REFRESH_800x600"), "75") && !strcmp(vr_text(D3D, "SSTV2_REFRESH_640x480"), "85"));
    assert(!strcmp(vr_text(GLIDE, "SSTV2_RGAMMA"), "1.70") && !strcmp(vr_text(D3D, "SSTV2_BGAMMA"), "1.70"));
    assert(!strcmp(vr_text(GLIDE, "FX_GLIDE_SWAPINTERVAL"), "0") && !vr_text(D3D, "SSTV2_SWAPINTERVAL"));
    printf("voodoo page: applied %s status=\"%s\"\n", vr_text(GLIDE, "MESA_GLX_FX"), status());
    /* not an administrator: the write is refused and the page says so */
    deny_create = 1;
    du_post(&ui, DU_EV_CHANGE, CP_VOODOO_D3D_VSYNC, 0);
    du_post(&ui, DU_EV_ACTIVATE, CP_APPLY, 0);
    assert(app.board.dirty && !vr_text(D3D, "SSTV2_SWAPINTERVAL"));
    assert(strstr(status(), "administrators"));
    du_post(&ui, DU_EV_ACTIVATE, CP_OK, 0);                              /* OK with a refused write stays open */
    assert(app.page == CP_DISPLAY && app.display_tab == CP_BOARD && strstr(status(), "administrators"));
    deny_create = 0;
    render(renders, "control-display-voodoo2-edited");
    /* a Voodoo Graphics board: the tab is titled after it */
    board_device = 0x0001;
    du_post(&ui, DU_EV_SELECT, CP_DISPLAY_TABS_ID, 0);
    assert(!strcmp(app.display_tabs[4].text[0], "3Dfx Voodoo Graphics") && tabs()->count == 5);
    /* round 5 point 4: its tab reads GLIDEENV.BAT, one rate for every
     * resolution (60/72/75/85/120 Hz), Glide sst1's gamma 1.7, one vsync */
    static const char earlier[] = "SET SST_SCREENREFRESH=75\r\nSET FX_GLIDE_SWAPINTERVAL=1\r\n";
    memcpy(file_text, earlier, sizeof(earlier) - 1); file_bytes = sizeof(earlier) - 1;
    du_post(&ui, DU_EV_SELECT, CP_DISPLAY_TABS_ID, 4);
    assert(app.display_tab == CP_BOARD && !app.board.dirty);
    assert(!du_get(&ui, CP_VOODOO_MODE) && !du_get(&ui, CP_VOODOO_D3D_VSYNC));
    assert(du_get(&ui, CP_VOODOO_RATE)->count == 6 && du_get(&ui, CP_VOODOO_RATE)->value == 3);
    assert(du_get(&ui, CP_VOODOO_GLIDE_VSYNC)->value == 1 && !strcmp(du_get(&ui, CP_VOODOO_GAMMA_TEXT)->text, "1.70"));
    assert(du_get(&ui, CP_VOODOO_GL)->value == CP_VOODOO_GL_WINDOW);     /* opengl32's value, saved above */
    render(renders, "control-display-voodoo1");
    du_post(&ui, DU_EV_SELECT, CP_VOODOO_RATE, 4);                         /* 85 Hz */
    du_post(&ui, DU_EV_CHANGE, CP_VOODOO_GAMMA, 203);                      /* tenths: 2.0 */
    du_post(&ui, DU_EV_CHANGE, CP_VOODOO_GLIDE_VSYNC, 0);
    assert(app.board.dirty && !strcmp(du_get(&ui, CP_VOODOO_GAMMA_TEXT)->text, "2.00") && file_writes == 0);
    du_post(&ui, DU_EV_ACTIVATE, CP_APPLY, 0);
    static const char want[] = "SET SST_RGAMMA=2.0\r\nSET SST_GGAMMA=2.0\r\nSET SST_BGAMMA=2.0\r\n"
                               "SET SST_SCREENREFRESH=85\r\nSET FX_GLIDE_SWAPINTERVAL=0\r\n";
    assert(!app.board.dirty && file_writes == 1 && file_bytes == sizeof(want) - 1 && !memcmp(file_text, want, file_bytes));
    assert(!strcmp(vr_text(GLIDE, "MESA_GLX_FX"), "window") && !strcmp(vr_text(GLIDE, "SSTV2_REFRESH_640x480"), "85"));
    printf("voodoo page: Voodoo Graphics GLIDEENV.BAT %u bytes status=\"%s\"\n", file_bytes, status());
    /* no board: four tabs, the fifth cannot be selected */
    board_device = 0;
    du_post(&ui, DU_EV_SELECT, CP_DISPLAY_TABS_ID, 0);
    assert(tabs()->count == 4);
    du_post(&ui, DU_EV_SELECT, CP_DISPLAY_TABS_ID, 4);
    assert(app.display_tab == CP_BACKGROUND && !du_get(&ui, CP_VOODOO_GL));
    printf("PASS voodoo page (%u exchanges)\n", exchanges);
    return 0;
}

/* fx-resize: the Image Viewer (apps/accessories/viewer_*) at its minimum (320x240, viewer_main.c
 * du_window_open_resizable), default (560x420, VIEWER_W x VIEWER_H) and maximised sizes, showing the photograph of
 * Ciuki of the boot splash (misc/CiukiOS_SplashScreen.png) fitted to the window, then at 100% (scroll bars).
 * SPDX-License-Identifier: MIT */
#include "viewer.h"
#include "resize_audit.h"
#include <assert.h>
int setenv(const char *, const char *, int);

int main(int argc, char **argv)
{
    const char *tmp = getenv("TMPDIR"); if (!tmp) tmp = ".";
    setenv("HOME", tmp, 1);
    char root[1024], photo[1100];
    snprintf(root, sizeof(root), "%s", __FILE__);
    char *cut = strstr(root, "/tests/host/desktop/"); assert(cut); *cut = 0;
    snprintf(photo, sizeof(photo), "%s/misc/CiukiOS_SplashScreen.png", root);
    static struct du_ui ui; static struct viewer_app app;
    static const char *names[] = { "viewer-fit", "viewer-actual" };
    int failures = 0;
    for (int view = 0; view < 2; view++) {
        uint32_t *pixels = calloc(VIEWER_W * VIEWER_H, 4); assert(pixels);
        memset(&app, 0, sizeof(app));
        du_init(&ui, pixels, VIEWER_W, VIEWER_H);
        viewer_attach(&app, &ui, viewer_native_fs());
        assert(!viewer_open(&app, photo) && app.loaded);
        if (view == 1) { struct du_event e = {.type = DU_EV_ACTIVATE, .id = V_ACTUAL}; viewer_event(&ui, &e, &app); assert(app.zoom == 100); }
        du_render(&ui);
        struct ra_case c = { .name = names[view], .default_w = VIEWER_W, .default_h = VIEWER_H, .min_w = 320, .min_h = 240,
                             .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        viewer_detach(&app);
        du_release(&ui);
        free(pixels);
    }
    return failures ? 1 : 0;
}

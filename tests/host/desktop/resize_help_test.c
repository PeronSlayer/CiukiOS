/* fx-resize: CiukiOS Help (apps/accessories/help_*) at its minimum (440x280, help_main.c du_window_open_resizable),
 * default (624x400, HELP_W x HELP_H) and maximised sizes, reading the "Keyboard shortcuts" topic on each tab:
 * Contents (its book open), Index, and Search with the query "volume" run. SPDX-License-Identifier: MIT */
#include "help.h"
#include "resize_audit.h"
#include <assert.h>
int setenv(const char *, const char *, int);

int main(int argc, char **argv)
{
    const char *tmp = getenv("TMPDIR");
    setenv("HOME", tmp ? tmp : ".", 1);
    static struct du_ui ui; static struct help_app app;
    static const char *names[] = { "help-contents", "help-index", "help-search" };
    int failures = 0;
    for (int tab = HELP_TAB_CONTENTS; tab <= HELP_TAB_SEARCH; tab++) {
        uint32_t *pixels = calloc(HELP_W * HELP_H, 4); assert(pixels);
        memset(&app, 0, sizeof(app));
        du_init(&ui, pixels, HELP_W, HELP_H);
        assert(!help_attach(&app, &ui));
        help_show_topic(&app, help_topic_find("keys"));
        help_tab(&app, tab);
        if (tab == HELP_TAB_SEARCH) {
            du_set_text(du_get(&ui, H_SEARCH_EDIT), "volume");
            help_search_run(&app);
            assert(app.hit_count >= 3);
        }
        du_render(&ui);
        struct ra_case c = { .name = names[tab], .default_w = HELP_W, .default_h = HELP_H, .min_w = 440, .min_h = 280,
                             .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        help_detach(&app);
        du_release(&ui);
        free(pixels);
    }
    return failures ? 1 : 0;
}

/* fx-resize: the Terminal (apps/terminal) at its minimum (304x168, main.c du_window_open_resizable), default (80x25
 * cells, TERM_WIDTH x TERM_HEIGHT) and maximised sizes, after a short session (DIR of a documents folder, TYPE of a
 * text file) over terminal_test.c's fake file system. SPDX-License-Identifier: MIT */
#include "../../../apps/terminal/terminal.h"
#include "fake_vfs.h"
#include "resize_audit.h"
#include <assert.h>

static void file(const char *path, const char *s) { int n = fake_file(path, (unsigned)strlen(s), 0); memcpy(fake_nodes[n].data, s, strlen(s)); }
static struct terminal app; static struct du_ui ui;
static void submit(const char *s)
{
    assert(strlen(s) < sizeof(app.input)); strcpy(app.input, s); app.cursor = app.anchor = strlen(s);
    term_event(&ui, &(struct du_event){.type = DU_EV_KEY, .key = DU_KEY_ENTER}, &app);
}
int main(int argc, char **argv)
{
    fake_reset(); fake_image_tree();
    if (fake_lookup("/Documents") < 0) assert(fake_create("/Documents", FM_DIR) >= 0);
    assert(fake_create("/Documents/Letters", FM_DIR) >= 0);
    file("/Documents/readme.txt", "CiukiOS Terminal\nType HELP for the list of commands.\nClassic computing, one woof at a time.\n");
    file("/Documents/shopping.txt", "dog food\ntennis balls\nnew lead\n");
    file("/Documents/budget.csv", "month,food,vet\njanuary,40,0\nfebruary,42,65\n");
    file("/Documents/Letters/club.txt", "Dear members,\n");
    struct term_host host = {.fs = fake_vfs};
    uint32_t *pixels = calloc(TERM_WIDTH * TERM_HEIGHT, 4); assert(pixels);
    du_init(&ui, pixels, TERM_WIDTH, TERM_HEIGHT); assert(!term_attach(&app, &ui, &host));
    submit("CD /Documents"); submit("DIR"); submit("TYPE readme.txt"); submit("ECHO Done");
    du_render(&ui);
    struct ra_case c = { .name = "terminal-session", .default_w = TERM_WIDTH, .default_h = TERM_HEIGHT, .min_w = 304, .min_h = 168,
                         .folder = argc > 1 ? argv[1] : NULL };
    int failures = ra_run(&c, &ui, &pixels);
    term_detach(&app); du_release(&ui); free(pixels);
    return failures ? 1 : 0;
}

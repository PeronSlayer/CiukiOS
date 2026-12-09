/* fx-resize: the Serial Terminal (apps/serial, HyperTerminal on Windows 98) at its minimum and default size
 * (SERIAL_W x SERIAL_H: the 80 x 24 grid needs it) and maximised, a bulletin-board session on screen fed through
 * the production screen emulator. The grid keeps its cells and place; the status bar follows the bottom edge.
 * SPDX-License-Identifier: MIT */
#include "serial.h"
#include "resize_audit.h"
#include <assert.h>
#include <errno.h>

static int f_open(void *c, unsigned n) { (void)c; (void)n; return 0; }
static void f_close(void *c) { (void)c; }
static int f_configure(void *c, const struct serial_line *l) { (void)c; (void)l; return 0; }
static int f_read(void *c, uint8_t *b, size_t n) { (void)c; (void)b; (void)n; return 0; }
static int f_write(void *c, const uint8_t *b, size_t n) { (void)c; (void)b; return (int)n; }
static int f_modem(void *c, unsigned o) { (void)c; (void)o; return 0; }
static int f_status(void *c, struct serial_status *s) { (void)c; memset(s, 0, sizeof(*s)); return 0; }
int main(int argc, char **argv)
{
    static struct du_ui ui; static struct serial_app app;
    uint32_t *pixels = calloc(SERIAL_W * SERIAL_H, 4); assert(pixels);
    du_init(&ui, pixels, SERIAL_W, SERIAL_H);
    struct serial_ops ops = {f_open, f_close, f_configure, f_read, f_write, f_modem, f_status, NULL};
    serial_init(&app.term, &ops);
    const char *tmp = getenv("TMPDIR"); app.folder = tmp ? tmp : ".";
    serial_attach(&app, &ui);
    static const char session[] =
        "\x1b[2J\x1b[H\x1b[1;33mCIUKI BBS\x1b[0m - node 1 at 9600 bps\r\n\r\n"
        "  [M] Message areas      [F] File areas (1,204 files)\r\n"
        "  [D] Door games         [W] Who is online\r\n"
        "  [G] Goodbye\r\n\r\nYour choice: ";
    screen_feed(&app.term.screen, (const uint8_t *)session, sizeof(session) - 1);
    struct ra_case c = { .name = "serial-session", .default_w = SERIAL_W, .default_h = SERIAL_H, .min_w = SERIAL_W,
                         .min_h = SERIAL_H, .folder = argc > 1 ? argv[1] : NULL };
    int failures = ra_run(&c, &ui, &pixels);
    du_release(&ui);
    free(pixels);
    return failures ? 1 : 0;
}

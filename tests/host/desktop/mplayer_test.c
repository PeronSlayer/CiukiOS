/* Media Player keyboard menu access (fx-shotfix1 item 3): the real apps/mplayer/main.c UI over stubbed window and
 * broker calls. F10 opens the menu bar, Alt plus each menu's letter opens that menu, the arrows and Enter pick an item,
 * Escape closes, and Ctrl+O is the Open accelerator, with and without a focused control.
 * SPDX-License-Identifier: MIT */
#define main mplayer_main
#include "../../../apps/mplayer/main.c"
#undef main
#include "acc_test.h"
static uint32_t surface[520 * 290];
static const char *render_dir;
static int dialogs;
int du_window_open_resizable(struct du_window *w, struct du_ui *u, int ch, int wd, int ht, const char *t, int mw, int mh)
{ (void)w; (void)ch; (void)t; (void)mw; (void)mh; du_init(u, surface, wd, ht); return 0; }
void du_window_destroy(struct du_window *w) { (void)w; }
int du_window_accept_files(struct du_window *w, int on) { (void)w; (void)on; return 0; }
int du_window_move(struct du_window *w, int x, int y) { (void)w; (void)x; (void)y; return 0; }
void du_window_close(struct du_window *w) { (void)w; }
int du_clip_register(const char *n) { (void)n; return 1; }
int du_clip_open(void) { return 0; } int du_clip_close(void) { return 0; } int du_clip_empty(void) { return 0; }
int du_clip_put(unsigned f, const void *d, uint32_t n) { (void)f; (void)d; (void)n; return 0; }
int clip_text_encode(const char *s, size_t n, void **w, uint32_t *b) { (void)s; (void)n; (void)w; (void)b; return -1; }
struct mp_runtime *mp_runtime_start(void (*f)(void *), void *c) { (void)f; (void)c; return (struct mp_runtime *)1; }
int mp_runtime_send(struct mp_runtime *r, const struct mp_request *q) { (void)r; (void)q; return 0; }
int mp_runtime_read(struct mp_runtime *r, struct mp_reply *p) { (void)r; (void)p; return 0; }
void mp_runtime_destroy(struct mp_runtime *r) { (void)r; }
int du_run(struct du_window *w, void (*idle)(void *), void *arg)
{
    (void)w; (void)idle; struct du_ui *u = &((struct app *)arg)->ui;
    du_render(u);
    /* F10 opens File; Escape closes it. */
    at_tap(u, DU_KEY_F10); assert(u->menu == 0 && u->menu_keyboard);
    du_render(u); at_save(render_dir, "mplayer-menu-f10", u);
    at_tap(u, DU_KEY_ESC); assert(u->menu < 0);
    /* Alt+letter opens each menu: File, Edit, Device, Scale, Options (scancodes F, E, D, S, O). */
    static const int codes[5] = {0x21, 0x12, 0x20, 0x1f, 0x18};
    for (int m = 0; m < 5; m++) {
        at_key(u, DU_KEY_LALT, 1); at_tap(u, codes[m]); at_key(u, DU_KEY_LALT, 0);
        assert(u->menu == m);
        at_tap(u, DU_KEY_ESC); assert(u->menu < 0);
    }
    /* A lone Alt tap opens the first menu; Alt again closes it. */
    at_key(u, DU_KEY_LALT, 1); at_key(u, DU_KEY_LALT, 0); assert(u->menu == 0);
    at_key(u, DU_KEY_LALT, 1); at_key(u, DU_KEY_LALT, 0); assert(u->menu < 0);
    /* With a control focused, the same keys still reach the menu bar first. */
    du_focus(u, PLAY);
    at_tap(u, DU_KEY_F10); assert(u->menu == 0); at_tap(u, DU_KEY_ESC);
    at_key(u, DU_KEY_LALT, 1); at_tap(u, 0x20); at_key(u, DU_KEY_LALT, 0); assert(u->menu == 2);
    /* Down and Enter in the Device menu picks "AVI Video..." (the third item) and Open... raises the file dialog. */
    at_tap(u, DU_KEY_DOWN); at_tap(u, DU_KEY_DOWN); at_tap(u, DU_KEY_ENTER);
    assert(u->menu < 0 && u->dialog.kind);
    at_tap(u, DU_KEY_ESC); assert(!u->dialog.kind);
    at_chord(u, DU_KEY_LCTRL, 0x18); assert(u->dialog.kind);   /* Ctrl+O */
    at_tap(u, DU_KEY_ESC);
    (void)dialogs;
    puts("PASS Media Player keyboard menus: F10, Alt+letters, Alt tap, Escape, arrows+Enter, Ctrl+O, with a control focused");
    return 0;
}
int main(int argc, char **argv)
{
    render_dir = argc > 1 ? argv[1] : NULL;
    char *args[] = {"mplayer"};
    return mplayer_main(1, args);
}

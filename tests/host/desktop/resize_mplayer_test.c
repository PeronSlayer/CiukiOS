#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
/* fx-resize: the Media Player (apps/mplayer/main.c, included with main renamed as mplayer_test.c does, over stubbed
 * window and broker calls) at its minimum (480x270, du_window_open_resizable in main), default (520x290,
 * acc_window_size on a 1024x768 desktop) and maximised sizes, playing a wave file with a selection.
 * SPDX-License-Identifier: MIT */
#define main mplayer_main
#include "../../../apps/mplayer/main.c"
#undef main
#include "resize_audit.h"
#include <assert.h>
static uint32_t *surface;
static const char *frames;
static int failures;
int du_window_open_resizable(struct du_window *w, struct du_ui *u, int ch, int wd, int ht, const char *t, int mw, int mh)
{
    (void)w; (void)ch; (void)t; assert(mw == 480 && mh == 270);
    surface = calloc((size_t)wd * (size_t)ht, 4); assert(surface); du_init(u, surface, wd, ht); return 0;
}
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
int du_run(struct du_window *w, void (*idle_fn)(void *), void *arg)
{
    (void)w; (void)idle_fn; struct app *a = arg;
    snprintf(a->path, sizeof(a->path), "/Documents/Sounds/Ciuki barking at the postman.wav");
    a->selection = (struct mp_selection){.kind = MP_WAVE, .length = 14000, .position = 5250, .in = 2000, .out = 9000};
    a->reply = (struct mp_reply){.version = 1, .kind = MP_WAVE, .mode = MP_PLAYING, .length = 14000, .position = 5250,
                                 .milliseconds = 5250};
    show(a); du_render(&a->ui);
    int dw, dh; acc_window_size(520, 290, &dw, &dh);
    struct ra_case c = { .name = "mplayer-playing", .default_w = dw, .default_h = dh, .min_w = 480, .min_h = 270, .folder = frames };
    failures = ra_run(&c, &a->ui, &surface);
    return 0;
}
int main(int argc, char **argv)
{
    frames = argc > 1 ? argv[1] : NULL;
    setenv("CIUKI_DISPLAY", "1024x768", 1);
    char *args[] = {"mplayer"};
    assert(mplayer_main(1, args) == 0);
    free(surface);
    return failures ? 1 : 0;
}

/* fx-resize: the Music Player (apps/music) at its minimum (420x300, main.c du_window_open_resizable), default
 * (560x420, acc_window_size on a 1024x768 desktop) and maximised sizes, playing the second track of a twelve-track
 * playlist (music_view_test.c's backend). SPDX-License-Identifier: MIT */
#include "../../../apps/music/view.h"
#include "resize_audit.h"
#include <assert.h>

static int send(void *ctx, const struct music_command *c) { (void)ctx; (void)c; return 0; }
static int get(void *ctx, unsigned *v) { (void)ctx; *v = 65; return 0; }
static int set(void *ctx, unsigned v) { (void)ctx; (void)v; return 0; }
int main(int argc, char **argv)
{
    static struct music_app app; static struct du_ui ui;
    uint32_t *pixels = calloc(560 * 420, 4); assert(pixels);
    struct music_ui_backend backend = {send, get, set, NULL, NULL};
    du_init(&ui, pixels, 560, 420); music_attach(&app, &ui, &backend);
    static struct music_snapshot s = {.state = MUSIC_PLAYING, .rate = 44100, .position = 44100 * 83, .duration = 44100 * 247, .current = 1};
    static const char *tracks[] = { "First tone.wav", "Ciuki theme.ogg", "Evening walk.mp3", "Rainy afternoon.ogg",
        "Fetch the ball.wav", "Sunday morning in the park.mp3", "Lullaby for a sleepy dog.ogg", "Tail chase.mp3",
        "Old kennel blues.wav", "Window seat.ogg", "Night bark (live).mp3", "Goodnight Ciuki.ogg" };
    for (unsigned i = 0; i < 12; i++) snprintf(s.playlist.path[i], MUSIC_PATH, "/Documents/Music/%s", tracks[i]);
    s.playlist.count = 12;
    music_update(&app, &s); du_render(&ui);
    struct ra_case c = { .name = "music-playing", .default_w = 560, .default_h = 420, .min_w = 420, .min_h = 300,
                         .folder = argc > 1 ? argv[1] : NULL };
    int failures = ra_run(&c, &ui, &pixels);
    du_release(&ui);
    free(pixels);
    return failures ? 1 : 0;
}

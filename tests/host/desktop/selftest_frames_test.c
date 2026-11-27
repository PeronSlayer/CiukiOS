/* fx-selftest2: the desktop's self-test display scripts (selftest_frames.c)
 * driven through the production compositor, as the desktop's service loop
 * does: one script step per turn, a frame whenever damage is owed. With the
 * engine the moved window is copied on the screen; without it both outer
 * boxes are uploaded again; the window ends where it was; a frame that never
 * comes ends the script incomplete within its 10 s bound.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fake.h"
#include "selftest_frames.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct desktop d;
void desk_test_profile(const char *name) { (void)name; }

static uint32_t *scanout;
static unsigned caps, window_copies;
static uint64_t clock_ns;
static const uint32_t vram_first = 480, vram_end = 1024;
static uint64_t fake_time(void) { return clock_ns += 1000; } /* every compositor stamp: 1 us */
static int display_info(int display, struct ciuki_framebuffer_info *out)
{
    assert(display == 7);
    *out = (struct ciuki_framebuffer_info){.size = sizeof(*out), .width = d.width, .height = d.height, .bpp = 32, .generation = 55};
    return 0;
}
static const uint32_t *upload_source(int surface, unsigned *stride)
{
    if (surface == d.output) { *stride = d.width; return d.pixels; }
    for (int i = 0; i < DESK_CLIENTS; i++)
        if (d.clients[i].window && d.clients[i].surface == surface && d.clients[i].pixels) {
            *stride = d.clients[i].info.width; return d.clients[i].pixels;
        }
    assert(!"unknown PRESENT surface"); return NULL;
}
static int upload(int display, int surface, const struct ciuki_rect *r)
{
    (void)display;
    unsigned stride; const uint32_t *pixels = upload_source(surface, &stride);
    for (uint32_t y = 0; y < r->height; y++)
        memcpy(scanout + ((uint32_t)r->dst_y + y) * d.width + (uint32_t)r->dst_x,
               pixels + ((uint32_t)r->src_y + y) * stride + (uint32_t)r->src_x, r->width * 4);
    return 0;
}
static int service(int display, const struct ciuki_accel_request *q)
{
    assert(display == 7 && q->size == sizeof(*q) && q->generation == 55);
    if (q->operation == CIUKI_ACCEL_CACHE_EPOCH) return 0;
    if (q->operation == CIUKI_ACCEL_QUERY) return (int)caps;
    if (q->operation == CIUKI_ACCEL_OFFSCREEN) return caps & 1u ? (int)(vram_end << 16 | vram_first) : 0;
    if (!(caps & 1u)) return -EOPNOTSUPP;
    if (q->operation == CIUKI_ACCEL_WRITE) {
        const uint32_t *src = (const uint32_t *)(uintptr_t)((uint64_t)q->write.pixels_hi << 32 | q->write.pixels_lo);
        for (uint32_t y = 0; y < q->rect.height; y++)
            memcpy(scanout + ((uint32_t)q->rect.dst_y + y) * d.width + (uint32_t)q->rect.dst_x,
                   (const uint8_t *)src + ((uint32_t)q->rect.src_y + y) * (size_t)q->write.stride + (uint32_t)q->rect.src_x * 4,
                   q->rect.width * 4);
    } else if (q->operation == CIUKI_ACCEL_COPY) {
        if (q->rect.src_y < (int32_t)d.height && q->rect.height > 1) window_copies++;
        for (uint32_t n = 0; n < q->rect.height; n++) {
            uint32_t y = q->rect.dst_y > q->rect.src_y ? q->rect.height - 1 - n : n;
            memmove(scanout + ((uint32_t)q->rect.dst_y + y) * d.width + (uint32_t)q->rect.dst_x,
                    scanout + ((uint32_t)q->rect.src_y + y) * d.width + (uint32_t)q->rect.src_x, q->rect.width * 4);
        }
    } else if (q->operation == CIUKI_ACCEL_FILL) {
        for (uint32_t y = 0; y < q->rect.height; y++) for (uint32_t x = 0; x < q->rect.width; x++)
            scanout[((uint32_t)q->rect.dst_y + y) * d.width + (uint32_t)q->rect.dst_x + x] = q->colour;
    }
    return 0;
}
static int window_new(int ch, int surf, unsigned w, unsigned h, int x, int y)
{
    fake_channel(ch); int i = desk_add_client(&d, ch); assert(i >= 0);
    struct ciuki_message m; desk_message(&m, DESK_HELLO, 4); m.sender_pid = 42 + i; desk_receive(&d, i, &m);
    fake_surface(surf, w, h, 0x123456);
    desk_message(&m, DESK_CREATE_WINDOW, 20); m.sender_pid = 42 + i; m.fd_count = 1; m.fds[0] = surf;
    desk_put32(m.data + 4, w); desk_put32(m.data + 8, h); desk_put32(m.data + 12, 4); memcpy(m.data + 16, "Test", 4);
    desk_receive(&d, i, &m); assert(d.clients[i].window);
    desk_move(&d, i, x, y);
    uint32_t *p = (uint32_t *)d.clients[i].pixels;
    for (unsigned row = 0; row < h; row++) for (unsigned col = 0; col < w; col++) p[row * w + col] = ((row + 1) * 92761u + col * 817u) & 0xffffff;
    return i;
}
static int owed(void) { return d.damage.count || d.move_damage.count || d.present_damage.count || d.cursor_dirty; }
static void settle(void) { for (unsigned i = 0; i < 4 && owed(); i++) (void)desk_redraw(&d); assert(!owed()); }
static void setup(unsigned available)
{
    fake_reset(); struct desk_ops ops = fake_ops; ops.present = upload;
    desk_init(&d, &ops, 640, 480); d.display = 7; d.display_info = display_info; d.time_ns = fake_time;
    d.pixels = calloc((size_t)d.width * d.height, 4); scanout = calloc((size_t)d.width * vram_end, 4);
    assert(d.pixels && scanout);
    caps = available; window_copies = 0;
    if (available) { d.accel = service; desk_accel_reset(&d, 55); }
}
static void teardown(void)
{
    for (int k = 0; k < DESK_CLIENTS; k++) desk_drop_client(&d, k);
    desk_render_release(&d); free(d.pixels); free(scanout); assert(!fake_live());
}
/* The service loop: a step, then the frame it owes; 20 ms a turn. */
static int run(int kind, char *line, uint64_t *now, int draw)
{
    desk_selftest_begin(&d, kind, *now);
    for (unsigned turn = 0; turn < 1000; turn++, *now += 20000000ull) {
        int n = desk_selftest_turn(&d, *now, line, 240);
        if (n) { assert(n < 240 && (size_t)n == strlen(line) && !desk_selftest_kind()); return n; }
        if (draw && owed()) (void)desk_redraw(&d);
    }
    assert(!"script never ended"); return 0;
}
static unsigned long long figure(const char *line, const char *key)
{
    char token[48]; snprintf(token, sizeof(token), " %s=", key);
    const char *at = strstr(line, token); assert(at);
    return strtoull(at + strlen(token), NULL, 10);
}
int main(void)
{
    char line[240]; uint64_t now = 1000000000ull;

    /* The engine: accel-state after two frames; the move is a screen copy. */
    setup(3);
    int w = window_new(10, 20, 160, 120, 50, 80); settle();
    struct desk_box before = d.clients[w].frame;
    run(DESK_SELFTEST_ACCEL, line, &now, 1);
    printf("%s\n", line);
    assert(!strncmp(line, "[selftest] desktop_accel caps=3 vram_rows=544 pointer=hw shown=1 accel=1 frames=2 complete=1", 240));
    unsigned copies_before = window_copies;
    run(DESK_SELFTEST_FRAMES, line, &now, 1);
    printf("%s\n", line);
    assert(figure(line, "full") == DESK_SELFTEST_FULL_FRAMES && figure(line, "move") == DESK_SELFTEST_MOVE_FRAMES);
    assert(figure(line, "full_composite_us") && figure(line, "full_present_us") && figure(line, "move_composite_us"));
    assert(figure(line, "move_copies") >= DESK_SELFTEST_MOVE_FRAMES && window_copies - copies_before >= DESK_SELFTEST_MOVE_FRAMES);
    unsigned long long accelerated = figure(line, "move_bytes");
    assert(accelerated < 160ull * 120 * 4);                  /* the exposed strips, not the window */
    assert(strstr(line, " step=24 complete=1") && figure(line, "complete") == 1);
    assert(!memcmp(&d.clients[w].frame, &before, sizeof(before)) && !owed());
    teardown();

    /* Software: every move frame uploads both outer boxes again. */
    setup(0);
    w = window_new(10, 20, 160, 120, 50, 80); settle();
    run(DESK_SELFTEST_ACCEL, line, &now, 1);
    assert(strstr(line, " caps=0 vram_rows=0 pointer=sw shown=0 accel=0 "));
    run(DESK_SELFTEST_FRAMES, line, &now, 1);
    printf("%s\n", line);
    assert(figure(line, "move") == DESK_SELFTEST_MOVE_FRAMES && figure(line, "move_copies") == 0);
    assert(figure(line, "move_bytes") >= 160ull * 120 * 4 && figure(line, "move_bytes") > 4 * accelerated);
    assert(!memcmp(&d.clients[w].frame, &before, sizeof(before)));
    /* Leftwards from the right edge, and back there. */
    desk_move(&d, w, (int32_t)d.width - d.clients[w].frame.w, 80); settle();
    struct desk_box edge = d.clients[w].frame;
    run(DESK_SELFTEST_FRAMES, line, &now, 1);
    assert(strstr(line, " step=-24 complete=1") && figure(line, "move") == DESK_SELFTEST_MOVE_FRAMES);
    assert(!memcmp(&d.clients[w].frame, &edge, sizeof(edge)));
    teardown();

    /* No window: the full frames only. */
    setup(3); settle();
    run(DESK_SELFTEST_FRAMES, line, &now, 1);
    printf("%s\n", line);
    assert(strstr(line, " move=0 ") && strstr(line, " window=none step=0 complete=1"));
    /* A frame that never comes: incomplete at the 10 s bound. */
    uint64_t started = now;
    run(DESK_SELFTEST_FRAMES, line, &now, 0);
    assert(strstr(line, " full=0 ") && strstr(line, " complete=0") && now - started >= DESK_SELFTEST_LIMIT_NS);
    teardown();
    puts("desktop self-test scripts: accel state, engine and software moves, no window, incomplete PASS");
    return 0;
}

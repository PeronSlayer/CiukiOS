/* SPDX-License-Identifier: MIT
 * fx-explorerperf round 5: a native program waiting in a clipboard call (libdeskui client.c native_clip) follows
 * Windows. It keeps the posted messages that arrive meanwhile up to Windows' 10,000 per queue (PostMessage) and never
 * fails the call for them (it failed with -ENOMEM after 1,024); consecutive pointer motions are kept as the latest (as
 * Windows generates WM_MOUSEMOVE on demand); a RENDER for a format it owns is answered during the wait (a sent message,
 * as WM_RENDERFORMAT reaches a thread blocked in SendMessage), also when the outer call's reply arrives first; a
 * producer that returns without rendering declines at once (du_clip_event). The production client over the replay
 * transport (resize_client.c, resize_transport.c). */
#include "replay_base.h"
#include "resize_transport.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/libdeskui/clipboard.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct du_ui client; static struct du_window window;
/* the plan the feed follows while a call waits */
static unsigned feed_keys, feed_motions_each, fed_keys, render_format, renders_answered, puts_seen, out_of_order;
static uint32_t outer_serial, inner_serial; static int reply_sent, inner_replied, rendered_put_seen, decline_seen;
static void server(struct ciuki_message *m) { m->data[0] = DESK_SHELL_VERSION; m->data[2] = DESK_RESIZE_MINOR; m->sender_pid = 7; rt_push(m); }
static void push_input(unsigned op, unsigned type, int code, int value, int value2)
{
    static uint32_t sequence; uint32_t s = ++sequence;
    struct ciuki_input_event e = {.sequence = s, .type = type, .code = code, .value = value, .value2 = value2, .monotonic_ns = 1000000000ull + s};
    struct ciuki_message m; desk_event_message(&m, op, &e); server(&m);
}
static void push_clip(struct desk_clip_wire w)
{ struct ciuki_message m; assert(!desk_clip_message(&m, DESK_SHELL_VERSION, 0, &w, -1)); server(&m); }
/* What the client sent: the GET's serial, the producer's PUTs. */
static void read_requests(void)
{
    struct ciuki_message m;
    while (rt_pop(&m)) {
        struct desk_packet p;
        if (desk_parse(&m, 1, NULL, &p) && p.opcode == DESK_CLIPBOARD) {
            if (p.clip.op == DESK_CLIP_GET && !outer_serial) outer_serial = p.clip.serial;
            if (p.clip.op == DESK_CLIP_PUT) {
                puts_seen++; inner_serial = p.clip.serial;
                if (p.clip.flags == DESK_CLIP_RENDERED && p.clip.format == render_format && p.clip.bytes == 5) rendered_put_seen = 1;
                if (p.clip.flags == DESK_CLIP_RENDERED && p.clip.format == render_format && !p.clip.bytes) decline_seen = 1;
            }
        }
        for (unsigned k = 0; k < m.fd_count; k++) rt_close(m.fds[k]);
    }
}
static void reply(uint32_t serial, unsigned op, int result) { push_clip((struct desk_clip_wire){.kind = DESK_CLIP_REPLY, .op = op, .serial = serial, .result = result}); }
/* Posted input while the GET waits, at most 200 a call (the replay ring holds 256), then the GET's reply. */
static void feed_input(void)
{
    read_requests();
    unsigned room = 200;
    while (fed_keys < feed_keys && room > feed_motions_each + 1) {
        push_input(DESK_KEY, CIUKI_INPUT_KEY, 30, 1, 0); room--;
        for (unsigned k = 0; k < feed_motions_each; k++) push_input(DESK_MOTION, CIUKI_INPUT_MOTION, 0, (int)(k + 1), (int)fed_keys % 400); room -= feed_motions_each;
        fed_keys++;
    }
    if (fed_keys == feed_keys && outer_serial && !reply_sent) { reply(outer_serial, DESK_CLIP_GET, -ENOENT); reply_sent = 1; }
}
/* A RENDER for a format this program owns arrives while its GET waits; the producer's PUT is answered (optionally after
 * the outer GET's own reply, out of order), then the GET's reply. */
static void feed_render(void)
{
    read_requests();
    if (!outer_serial) return;
    if (!renders_answered) { push_clip((struct desk_clip_wire){.kind = DESK_CLIP_RENDER, .format = render_format}); renders_answered = 1; return; }
    if (out_of_order && !reply_sent) { reply(outer_serial, DESK_CLIP_GET, -ENOENT); reply_sent = 1; }
    if (puts_seen && !inner_replied) { reply(inner_serial, DESK_CLIP_PUT, 0); inner_replied = 1; return; }
    if (inner_replied && !reply_sent) { reply(outer_serial, DESK_CLIP_GET, -ENOENT); reply_sent = 1; }
}
static void producer_renders(void *ctx, unsigned event, unsigned format)
{ (void)ctx; if (event == DESK_CLIP_RENDER && format == render_format) assert(!du_clip_put(format, "hello", 5)); }
static void producer_silent(void *ctx, unsigned event, unsigned format) { (void)ctx; (void)event; (void)format; }
static void reset_plan(void)
{
    feed_keys = feed_motions_each = fed_keys = renders_answered = puts_seen = out_of_order = 0;
    outer_serial = inner_serial = 0; reply_sent = inner_replied = rendered_put_seen = decline_seen = 0;
}
static void drain(void)
{
    for (unsigned i = 0; i < 100000 && du_clip_queued(); i++) (void)du_window_turn(&window, 10 + i);
    struct ciuki_message m; while (rt_pop(&m)) for (unsigned k = 0; k < m.fd_count; k++) rt_close(m.fds[k]);
}

int main(void)
{
    rt_reset();
    assert(!du_window_open(&window, &client, 3, 320, 200, "Clipboard wait")); window.configured = 1;
    assert(du_window_turn(&window, 0) > 0); drain();
    void *data = NULL; uint32_t n = 0;

    /* 1. 3,000 keys, each followed by five pointer motions, while a GET waits: past the old 1,024 and kept */
    reset_plan(); feed_keys = 3000; feed_motions_each = 5; rt_on_empty = feed_input;
    int e = du_clip_get(DESK_CF_TEXT, &data, &n); free(data); data = NULL;
    rt_on_empty = NULL;
    printf("INFO wait 1: result=%d queued=%u dropped=%llu\n", e, du_clip_queued(), (unsigned long long)du_clip_dropped());
    assert(e == -ENOENT && fed_keys == 3000);   /* the GET's own answer, not -ENOMEM */
    assert(du_clip_queued() == 6000 && !du_clip_dropped());   /* every key, and one motion per run (the latest) */
    drain(); assert(!du_clip_queued());
    puts("PASS fx-explorerperf round 5 a waiting GET keeps 3,000 posted keys (past the old 1,024) and coalesces each run of pointer motions");

    /* 2. beyond Windows' limit: 12,000 keys; 10,000 are kept, the rest dropped as PostMessage would refuse them; the call
     * still gets its answer */
    reset_plan(); feed_keys = 12000; rt_on_empty = feed_input;
    e = du_clip_get(DESK_CF_TEXT, &data, &n); free(data); data = NULL;
    rt_on_empty = NULL;
    printf("INFO wait 2: result=%d queued=%u dropped=%llu\n", e, du_clip_queued(), (unsigned long long)du_clip_dropped());
    assert(e == -ENOENT && du_clip_queued() == 10000 && du_clip_dropped() == 2000);
    drain(); assert(!du_clip_queued());
    puts("PASS fx-explorerperf round 5 the waiting queue holds Windows' 10,000 posted messages; beyond it a message is dropped, the call never fails");

    /* 3. a RENDER for a format this program owns, during its own GET: answered at once (a nested call) */
    render_format = 0xC123u;
    du_clip_producer_bind(producer_renders, NULL);
    for (out_of_order = 0; out_of_order < 2; out_of_order++) {
        unsigned order = out_of_order; reset_plan(); out_of_order = order; rt_on_empty = feed_render;
        e = du_clip_get(DESK_CF_TEXT, &data, &n); free(data); data = NULL;
        rt_on_empty = NULL; read_requests();
        assert(e == -ENOENT && rendered_put_seen && inner_replied && reply_sent && !decline_seen);
        drain();
        out_of_order = order;
    }
    puts("PASS fx-explorerperf round 5 a RENDER reaching a program blocked in GET is answered during the wait (also when the GET's reply arrives first)");

    /* 4. a producer that returns without rendering declines at once (a zero-byte RENDERED PUT) */
    du_clip_producer_bind(producer_silent, NULL);
    reset_plan(); rt_on_empty = feed_render;
    e = du_clip_get(DESK_CF_TEXT, &data, &n); free(data); data = NULL;
    rt_on_empty = NULL; read_requests();
    assert(e == -ENOENT && decline_seen && !rendered_put_seen);
    drain();
    puts("PASS fx-explorerperf round 5 a producer that returns without rendering declines the format at once");

    du_window_destroy(&window); rt_reset();
    puts("PASS fx-explorerperf round 5 clipboard wait");
    return 0;
}

/* SPDX-License-Identifier: MIT
 * fx-animfluid: the logon screen's motion (apps/logon/motion.h, frame.c,
 * ui.c, ui_main.c) through the production native loop and presenter with a
 * scripted 60 Hz clock:
 *  - the motion model: ease-out curve, drift offsets, blend end points, the
 *    marquee's glide;
 *  - the first screen dissolves in over the bare card (SHOW) in 12-14 frames,
 *    every frame one 60 Hz period apart, intermediate frames between the two
 *    images, the last frame byte-identical to a direct paint;
 *  - a tile selection (Welcome -> password) and Esc back dissolve (SCREEN,
 *    forward and back), with one "[logon] transition" record each that fits
 *    one DEBUG_WRITE and names both screens;
 *  - only the content's box is damaged per frame: the bars never repaint;
 *  - input during a dissolve is processed at once and restarts it from the
 *    shown image (interrupted=1), nothing jumps;
 *  - a progress screen (Please wait) shows the marquee, repaints only its
 *    track per frame and paces the loop at 60 Hz; idle screens read input
 *    every 8 ms;
 *  - ENDING after a domain switch continues the desktop's card: no SHOW;
 *  - the static layer is built once (no rebuild on the first surface);
 *  - fx-logonframe: a dissolve and the marquee keep their 60 Hz frames while
 *    LOGON is busy in a synchronous session launch (the state poll is sent
 *    and its reply collected later; the blocking poll is replayed first).
 */
#define _DEFAULT_SOURCE 1
#include "../desktop/present_stub.h"
#include "../desktop/replay_base.h"
#define main unused_logon_native_main
#define LUI_ACCOUNT_PICTURE_SOURCE NULL
#include "../../../apps/logon/ui_main.c"
#undef main
#include <assert.h>

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static uint64_t clock_us_now = 5000000;
static uint64_t test_ms(void *ctx) { (void)ctx; return clock_us_now / 1000; }
static uint64_t test_us(void *ctx) { (void)ctx; return clock_us_now; }
const struct lgn_client_sys lgn_client_ciuki = {.now_ms = test_ms};

static unsigned transitions;
static char last_transition[256], all_transitions[4096];
void lgn_log_ciuki(const char *s)
{
    assert(strlen(s) <= CIUKI_DEBUG_WRITE_MAX);
    if (!strncmp(s, "[logon] transition ", 19)) {
        transitions++;
        snprintf(last_transition, sizeof(last_transition), "%s", s);
        size_t n = strlen(all_transitions);
        snprintf(all_transitions + n, sizeof(all_transitions) - n, "%s\n", s);
    }
}
static unsigned display_w = 1024, display_h = 768;
int ciuki_display_info(int fd, struct ciuki_framebuffer_info *out)
{ (void)fd; *out = (struct ciuki_framebuffer_info){.width = display_w, .height = display_h, .bpp = 32, .generation = 9}; return 0; }
int ciuki_surface_create(uint32_t w, uint32_t h, uint32_t fmt)
{ assert(w == display_w && h == display_h && fmt == CIUKI_SURFACE_XRGB8888); int fd = open("/dev/null", O_RDONLY); assert(fd >= 0); return fd; }
void *ciuki_surface_map(int fd, int prot) { (void)fd; return mmap(NULL, N.mapped, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); }
static int position(struct desktop *d, int publish) { (void)d; (void)publish; return 0; }
static uint64_t uploaded_px;
/* fx-animfluid round 3: the T23 session-start replay (end of main). While
 * replay_level is set, each present costs its counted work (frame_model_us
 * below, plus the whole-design paint and shown copy of a full frame) on the
 * scripted clock, and at level 7 also the scheduler's wait: beside the
 * starting desktop's compositor (9, CPU-bound) a P_NORMAL task runs only
 * when the 100 ms starvation boost lifts it, one 10 ms slice per boost
 * (scheduler_priorities_test.c logon_ui_class_test: "waits 100 ms for a
 * turn"). At level 13 (the high class, supervisor.c) it runs at once. */
static unsigned replay_level, replay_uploads;
static double frame_model_us(uint64_t box_px, uint64_t damage_px);
static int upload_refused;   /* fx-vmshake: the display refuses every present */
static int upload(int fd, int surface, const struct ciuki_rect *r)
{
    (void)fd; (void)surface;
    if (upload_refused) return -EIO;
    uint64_t px = (uint64_t)r->width * r->height;
    uploaded_px += px;
    if (replay_level) {
        uint64_t box = 0;
        if (!replay_uploads++) for (unsigned i = 0; i < frame.tr.segments && frame.tr.active; i++)
            box += (uint64_t)frame.tr.seg[i].w * (uint64_t)frame.tr.seg[i].h;
        double work = frame_model_us(box, px);
        if (px >= (uint64_t)display_w * display_h) work += (double)LUI_W * LUI_H * 4 * 2 / 300;   /* design paint + shown copy */
        double wait = 0;
        if (replay_level < 9 && replay_uploads == 1) wait = 100000.0 * (double)(1 + (uint64_t)(work / 10000.0));
        clock_us_now += (uint64_t)(work + wait);
    }
    return 0;
}
static int accel(int fd, const struct ciuki_accel_request *q) { (void)fd; return q->operation == CIUKI_ACCEL_QUERY ? 0 : -ENOTSUP; }

/* The scripted LOGON: the mode the test sets, and two accounts. */
static uint32_t lgn_mode = LGN_MODE_WELCOME, lgn_generation = 1;
static uint64_t logon_busy_until;   /* fx-logonframe: LOGON is in a synchronous call until then */
static unsigned logon_blocked;
static int script_call(void *ctx, unsigned service, uint32_t op, const void *body, size_t n, void *reply, size_t cap, size_t *used, int *status)
{
    (void)ctx; (void)body; (void)n;
    *status = 0;
    if (service == LGN_SERVICE_AUTH && op == LGN_AUTH_LIST) {
        uint8_t *r = reply; size_t bytes = 16 + 144 * 2;
        assert(cap >= bytes);
        memset(r, 0, bytes);
        r[0] = 1; r[4] = 2;
        const char *names[2] = {"Alice", "Bob"};
        for (int i = 0; i < 2; i++) {
            uint8_t *a = r + 16 + 144 * i;
            a[0] = (uint8_t)(1000 + i); a[1] = 3;   /* uid 1000/1001 little-endian */
            memcpy(a + 16, names[i], strlen(names[i]));
        }
        *used = bytes; return 0;
    }
    assert(op == LGN_OP_UI_STATE && cap == LGN_UI_STATE_BYTES);
    /* fx-logonframe: LOGON inside a synchronous SESSION_LAUNCH answers when
     * it returns; a blocking caller's clock runs on until then. */
    if (clock_us_now < logon_busy_until) { clock_us_now = logon_busy_until; logon_blocked++; }
    struct lgn_state state = {.mode = lgn_mode, .console = 2, .generation = lgn_generation};
    assert(!lgn_state_encode(&state, reply, cap)); *used = LGN_UI_STATE_BYTES; return 0;
}
static const struct lui_host test_host = {NULL, test_ms, script_call, NULL, test_us, NULL, NULL};
/* fx-logonframe: the production poll's two halves (ui_main.c async_send,
 * async_collect) against the same scripted LOGON: the reply exists once
 * LOGON is out of its launch; until then collect answers -EAGAIN. */
static int async_sent;
static unsigned async_sends, async_waits;   /* requests sent; collects that had to wait */
static int script_send(void *ctx, uint32_t op, const void *body, size_t n)
{
    (void)ctx; (void)body;
    assert(op == LGN_OP_UI_STATE && n == LGN_UI_COMMAND_BYTES && !async_sent);
    async_sent = 1; async_sends++; return 0;
}
static int script_collect(void *ctx, void *reply, size_t cap, size_t *used, int *status, int wait)
{
    (void)ctx;
    if (!async_sent) return -ENOENT;
    if (clock_us_now < logon_busy_until && !wait) return -EAGAIN;
    if (wait) async_waits++;
    async_sent = 0;
    assert(cap >= LGN_UI_STATE_BYTES);
    return script_call(NULL, LGN_SERVICE_LOGON, LGN_OP_UI_STATE, NULL, 0, reply, LGN_UI_STATE_BYTES, used, status);
}
static const struct lui_host async_host = {NULL, test_ms, script_call, NULL, test_us, script_send, script_collect};

/* The T23 counted-work model of logon_latency_test.c (Pentium III-M
 * 1.13 GHz, PC133, Savage IX AGP, 1024x768x32) applied to one dissolve
 * frame: the blend reads two design rows and writes one per pixel of the
 * recomputed rectangles (frame.c transition_segments)
 * (12 bytes at the 300 MB/s copy rate), the compare reads the blended and
 * the shown row (8 bytes at 400 MB/s), compose is 8 cycles per damaged
 * pixel and the upload 4 bytes per damaged pixel at 100 MB/s. */
static double model_max_us;
static double frame_model_us(uint64_t box_px, uint64_t damage_px)
{
    return (double)box_px * 12 / 300 + (double)box_px * 8 / 400 + (double)damage_px * 8 / 1130 + (double)damage_px * 4 / 100;
}
static unsigned frames_until_still(unsigned limit)
{
    unsigned n = 0;
    while (n < limit && lui_frame_animating(&frame)) {
        clock_us_now += LUI_MOTION_FRAME_US;
        uint64_t up = uploaded_px, box = 0;
        for (unsigned i = 0; i < frame.tr.segments; i++) box += (uint64_t)frame.tr.seg[i].w * (uint64_t)frame.tr.seg[i].h;
        (void)step(NULL, 0, 0); n++;
        double m = frame_model_us(box, uploaded_px - up);
        if (m > model_max_us) model_max_us = m;
    }
    return n;
}
static uint64_t field_u(const char *line, const char *key)
{
    const char *p = strstr(line, key);
    return p ? strtoull(p + strlen(key), NULL, 10) : ~0ull;
}
/* The view painted directly (no dissolve) equals the shown image. */
static int shown_is_design(void) { return !memcmp(frame.shown, frame.design, sizeof(frame.shown)); }

/* ---- fx-logonframe round 2 ------------------------------------------------
 * The production LOGON_UI host (ui_main.c: host, call, async_send,
 * async_collect, logon_link) against a scripted CSC1 LOGON behind the
 * kernel's service-exchange admission:
 *  - slots_busy_until: every CIUKI_SECURITY_SERVICE_PENDING_MAX exchange is
 *    taken, a request's first fragment is refused with -EAGAIN
 *    (src/kernel/proc/channel.c);
 *  - busy_ms: LOGON is inside a synchronous SESSION_CREATE/LAUNCH, every
 *    reply is ready busy_ms after its request arrived;
 *  - restart: LOGON exits with a request outstanding (the link ends).
 * wait() advances the scripted clock, so a tick that waits shows up as time
 * spent inside it. */
static struct {
    uint64_t slots_busy_until, ready_ms, busy_ms;
    int pending, restart, refusals;
    uint32_t endpoint_generation, op, command, connects, closes, waits;
    uint64_t id;
    uint32_t mode, message, state_generation;
    char log[512];
} F;
static int fsys_security(void *ctx, struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{
    (void)ctx; (void)in_bytes;
    assert(a->operation == CIUKI_SECURITY_SERVICE_CONNECT && out_bytes == 64);
    const struct ciuki_security_link *l = in;
    struct ciuki_security_link *o = out;
    memset(o, 0, sizeof(*o));
    o->version = 1; o->size = 64; o->service = l->service; o->endpoint_fd = 7; o->endpoint_generation = ++F.endpoint_generation;
    o->server_role = o->peer_role = LGN_ROLE_LOGON; o->peer_pid = 5; o->service_generation = 1;
    F.connects++;
    return 0;
}
static uint32_t frd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void fwr32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static int fsys_send(void *ctx, int fd, const struct ciuki_message *m)
{
    (void)ctx; assert(fd == 7);
    uint64_t now = clock_us_now / 1000;
    if (now < F.slots_busy_until) { F.refusals++; return -EAGAIN; }
    const uint8_t *h = m->data;
    assert(!F.pending && frd32(h + 32) == F.endpoint_generation && frd32(h + 56) == 0 && frd32(h + 36) == frd32(h + 52));
    F.op = frd32(h + 16); F.id = frd32(h + 24) | (uint64_t)frd32(h + 28) << 32;
    F.command = F.op == LGN_OP_UI_STATE ? frd32(h + 64 + 4) : 0;
    F.pending = 1; F.ready_ms = now + F.busy_ms;
    const char *name = F.op == LGN_OP_ENROLL_SOURCE ? "SOURCE" : F.command == LGN_CMD_QUERY ? "QUERY" :
        F.command == LGN_CMD_ACKNOWLEDGE ? "ACK" : F.command == LGN_CMD_POWER_PRESENTED ? "PRESENTED" : "OTHER";
    size_t n = strlen(F.log); snprintf(F.log + n, sizeof(F.log) - n, "%s%s", n ? "," : "", name);
    return 0;
}
static int fsys_recv(void *ctx, int fd, struct ciuki_message *m)
{
    (void)ctx; assert(fd == 7);
    if (F.restart && F.pending) { F.restart = 0; F.pending = 0; return 0; }   /* LOGON exited: the link ends */
    if (!F.pending || clock_us_now / 1000 < F.ready_ms) return -EAGAIN;
    F.pending = 0;
    memset(m, 0, sizeof(*m)); uint8_t *h = m->data, body[LGN_UI_STATE_BYTES]; size_t n = 0;
    if (F.command == LGN_CMD_ACKNOWLEDGE) F.message = LGN_MSG_NONE;
    if (F.op == LGN_OP_ENROLL_SOURCE) {
        struct lgn_source src; memset(&src, 0, sizeof(src));
        assert(!lgn_source_encode(&src, body, sizeof(body), &n));
    } else {
        struct lgn_state st = {.mode = F.mode, .console = 2, .message = F.message, .generation = F.state_generation};
        assert(!lgn_state_encode(&st, body, sizeof(body))); n = LGN_UI_STATE_BYTES;
    }
    fwr32(h, 0x31435343u); fwr32(h + 4, 1); fwr32(h + 8, 64); fwr32(h + 12, LGN_SERVICE_LOGON); fwr32(h + 16, F.op);
    fwr32(h + 20, 2); fwr32(h + 24, (uint32_t)F.id); fwr32(h + 28, (uint32_t)(F.id >> 32)); fwr32(h + 32, F.endpoint_generation);
    fwr32(h + 36, (uint32_t)n); fwr32(h + 52, (uint32_t)n);
    memcpy(h + 64, body, n); m->length = (uint32_t)(64 + n);
    return 1;
}
static int fsys_wait(void *ctx, int fd, unsigned ms)
{
    (void)ctx; F.waits++;
    uint64_t now = clock_us_now / 1000, until = now + ms;
    if (fd >= 0 && F.pending && F.ready_ms < until) until = F.ready_ms;
    if (fd < 0 && F.slots_busy_until > now && F.slots_busy_until < until) until = F.slots_busy_until;
    clock_us_now = (until > now ? until : now + 1) * 1000;
    return fd >= 0 && F.pending && clock_us_now / 1000 >= F.ready_ms ? 1 : 0;
}
static int fsys_close(void *ctx, int fd) { (void)ctx; (void)fd; F.closes++; F.pending = 0; return 0; }
static const struct lgn_client_sys fsys = {NULL, fsys_security, fsys_send, fsys_recv, fsys_wait, fsys_close, test_ms};
static struct lui au;
static uint64_t au_tick_max_us;   /* the longest time spent inside one LOGON_UI tick or present */
static void au_tick(void)
{
    uint64_t t0 = clock_us_now;
    lui_tick(&au);
    if (clock_us_now - t0 > au_tick_max_us) au_tick_max_us = clock_us_now - t0;
    clock_us_now += LUI_MOTION_FRAME_US;
}
static void au_presented(int error)
{
    uint64_t t0 = clock_us_now;
    lui_presented(&au, error);
    if (clock_us_now - t0 > au_tick_max_us) au_tick_max_us = clock_us_now - t0;
}
static void au_ticks_until(int (*done)(void), unsigned limit)
{
    for (unsigned i = 0; i < limit && !done(); i++) au_tick();
}
static int au_locked_acked(void) { return au.state_valid && au.state.mode == LGN_MODE_LOCKED && !strcmp(F.log, "QUERY,ACK,QUERY") && !F.pending; }
/* The outstanding request answered now and collected: the next phase
 * starts with the link idle. */
static void au_settle(void)
{
    for (unsigned i = 0; i < 8 && (F.pending || au.query_pending); i++) { F.ready_ms = 0; F.slots_busy_until = 0; au_tick(); }
    CHECK(!F.pending && !au.query_pending);
}
static int au_power_reported(void) { return au.power_presented_generation == 5; }
static int au_state_hidden(void) { return au.state_valid && au.state.mode == LGN_MODE_HIDDEN; }
static int au_poll_reply(void) { return au.state_valid && au.state.mode == LGN_MODE_LOADING && !F.pending; }
static int round2_test(void)
{
    int before = failures;
    lgn_client_init(&logon_link, &fsys, LGN_SERVICE_LOGON, LGN_ROLE_LOGON);
    clock_us_now = 90000000;
    lui_init(&au, &host, NULL, 0);
    memset(&F, 0, sizeof(F));

    /* P1 (2): a one-shot notice. The poll's answer carries "A system service
     * restarted"; its ACKNOWLEDGE goes out on a later tick, after that reply
     * and before the next poll, while LOGON takes 400 ms per request. */
    F.busy_ms = 400; F.mode = LGN_MODE_LOCKED; F.message = LGN_MSG_SERVICE_RESTART; F.state_generation = 1;
    au_tick_max_us = 0;
    au_ticks_until(au_locked_acked, 200);
    uint64_t ack_us = au_tick_max_us; unsigned ack_waits = F.waits;
    CHECK(au_locked_acked() && strstr(au.status, "system service restarted"));
    CHECK(ack_us == 0 && ack_waits == 0);
    printf("round 2 ACKNOWLEDGE: requests %s, longest tick %.1f ms, waits %u\n", F.log, ack_us / 1000.0, ack_waits);

    /* P1 (2): entering enrollment. ENROLL_SOURCE is sent after the state that
     * entered it; "Please wait" shows until its reply. */
    F.log[0] = 0; F.waits = 0; au_tick_max_us = 0;
    F.mode = LGN_MODE_ENROLL; F.message = LGN_MSG_NONE; F.state_generation = 2; au.next_query = 0;
    int waiting_seen = 0;
    for (unsigned i = 0; i < 200 && !au.source_valid; i++) {
        au_tick();
        if (au.state_valid && au.state.mode == LGN_MODE_ENROLL && !au.source_valid) waiting_seen = 1;
    }
    uint64_t source_us = au_tick_max_us; unsigned source_waits = F.waits;
    CHECK(au.source_valid && au.view == LUI_VIEW_ENROLL_PLAN && waiting_seen && !strncmp(F.log, "QUERY,SOURCE", 12));
    CHECK(source_us == 0 && source_waits == 0);
    printf("round 2 ENROLL_SOURCE: requests %s, longest tick %.1f ms, waits %u\n", F.log, source_us / 1000.0, source_waits);

    /* P1 (2): the shutdown screen. POWER_PRESENTED only after a successful
     * present, once per generation, never inside the present or a tick. */
    F.mode = LGN_MODE_POWER; F.state_generation = 5; au.next_query = 0;
    for (unsigned i = 0; i < 200 && !(au.state_valid && au.state.mode == LGN_MODE_POWER && !F.pending); i++) au_tick();
    CHECK(au.state.mode == LGN_MODE_POWER);
    F.log[0] = 0; F.waits = 0; au_tick_max_us = 0;
    au_presented(-EIO);   /* a failed present: nothing is reported */
    for (unsigned i = 0; i < 40; i++) au_tick();
    CHECK(!strstr(F.log, "PRESENTED") && au.power_presented_generation != 5);
    for (unsigned i = 0; i < 200 && !au_power_reported(); i++) { au_presented(0); au_tick(); }
    for (unsigned i = 0; i < 40; i++) { au_presented(0); au_tick(); }
    uint64_t power_us = au_tick_max_us; unsigned power_waits = F.waits;
    const char *p = strstr(F.log, "PRESENTED");
    CHECK(au_power_reported() && p && !strstr(p + 1, "PRESENTED"));
    CHECK(power_us == 0 && power_waits == 0);
    printf("round 2 POWER_PRESENTED: requests %s, longest tick or present %.1f ms, waits %u\n", F.log, power_us / 1000.0, power_waits);

    /* P1 (1): backpressure. Every service exchange is taken for 300 ms; the
     * poll is refused at once and sent again on later ticks. */
    au_settle();
    F.log[0] = 0; F.waits = 0; F.refusals = 0; au_tick_max_us = 0; F.busy_ms = 0;
    F.mode = LGN_MODE_LOADING; F.state_generation = 6; au.next_query = 0;
    F.slots_busy_until = clock_us_now / 1000 + 300;
    uint64_t slots_free = F.slots_busy_until;
    au_ticks_until(au_poll_reply, 200);
    uint64_t bp_us = au_tick_max_us; unsigned bp_waits = F.waits, bp_refusals = (unsigned)F.refusals;
    CHECK(au_poll_reply() && clock_us_now / 1000 >= slots_free && bp_refusals >= 10);
    CHECK(bp_us == 0 && bp_waits == 0);
    printf("round 2 backpressure: %u refused sends over 300 ms, longest tick %.1f ms, waits %u\n", bp_refusals, bp_us / 1000.0, bp_waits);

    /* P1 (1): reconnect. LOGON restarts with the poll outstanding and every
     * exchange is taken when the link is reconnected: the resend is posted
     * on later ticks, on the new endpoint. */
    au_settle();
    F.log[0] = 0; F.waits = 0; F.refusals = 0; au_tick_max_us = 0; F.busy_ms = 100;
    uint32_t connects = F.connects;
    F.mode = LGN_MODE_HIDDEN; F.state_generation = 7; au.next_query = 0;
    au_tick();   /* the poll is out */
    CHECK(F.pending);
    F.restart = 1; F.slots_busy_until = clock_us_now / 1000 + 200;
    au_ticks_until(au_state_hidden, 200);
    uint64_t rc_us = au_tick_max_us; unsigned rc_waits = F.waits, rc_refusals = (unsigned)F.refusals;
    CHECK(au_state_hidden() && F.connects == connects + 1 && rc_refusals >= 5 && !strcmp(F.log, "QUERY,QUERY"));
    CHECK(rc_us == 0 && rc_waits == 0);
    printf("round 2 reconnect: %u refused resends, requests %s, longest tick %.1f ms, waits %u\n", rc_refusals, F.log, rc_us / 1000.0, rc_waits);

    /* Synchronous callers keep their waiting retries (an action already
     * waits for LOGON, as a Winlogon SAS dispatch does). */
    au_settle();
    F.log[0] = 0; F.waits = 0; F.busy_ms = 0;
    F.slots_busy_until = clock_us_now / 1000 + 20;
    uint64_t sync_free = F.slots_busy_until;
    struct lgn_ui_command c = {LGN_CMD_QUERY, 0, 0};
    uint8_t body[LGN_UI_COMMAND_BYTES], reply[LGN_UI_STATE_BYTES]; size_t used = 0; int status = 0;
    CHECK(!lgn_ui_command_encode(&c, body, sizeof(body)));
    uint64_t t0 = clock_us_now;
    int e = call(NULL, LGN_SERVICE_LOGON, LGN_OP_UI_STATE, body, sizeof(body), reply, sizeof(reply), &used, &status);
    CHECK(!e && !status && used == LGN_UI_STATE_BYTES && F.waits > 0 && clock_us_now / 1000 >= sync_free);
    printf("round 2 synchronous call under backpressure: %u waits, %.1f ms\n", F.waits, (clock_us_now - t0) / 1000.0);
    lgn_client_close(&logon_link);
    int ok = failures == before;
    printf("fx-logonframe round 2: no LOGON_UI tick or present waited (ACKNOWLEDGE, ENROLL_SOURCE, POWER_PRESENTED, "
           "backpressure, reconnect) %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    /* ---- the motion model ---- */
    CHECK(lui_motion_ease(0, LUI_MOTION_US) == 0);
    CHECK(lui_motion_ease(LUI_MOTION_US, LUI_MOTION_US) == 256);
    unsigned prev = 0, mid = lui_motion_ease(LUI_MOTION_US / 2, LUI_MOTION_US);
    CHECK(mid >= 215 && mid <= 230);   /* ease-out: 87.5 % at half time */
    for (uint64_t t = 0; t <= LUI_MOTION_US; t += 1000) { unsigned e = lui_motion_ease(t, LUI_MOTION_US); CHECK(e >= prev); prev = e; }
    CHECK(lui_motion_in_offset(0, 1) == LUI_MOTION_DRIFT && lui_motion_in_offset(256, 1) == 0);
    CHECK(lui_motion_out_offset(0, 1) == 0 && lui_motion_out_offset(256, 1) == -LUI_MOTION_DRIFT);
    CHECK(lui_motion_in_offset(0, -1) == -LUI_MOTION_DRIFT && lui_motion_out_offset(256, -1) == LUI_MOTION_DRIFT);
    uint32_t a[3] = {0x000000, 0xffffff, 0x123456}, b[3] = {0xffffff, 0x000000, 0x123456}, o[3];
    lui_motion_blend(o, a, b, 3, 0); CHECK(!memcmp(o, a, sizeof(o)));
    lui_motion_blend(o, a, b, 3, 256); CHECK(!memcmp(o, b, sizeof(o)));
    lui_motion_blend(o, a, b, 3, 128); CHECK(o[0] == 0x7f7f7f && o[1] == 0x7f7f7f && o[2] == 0x123456);
    CHECK(lui_marquee_offset(0, LUI_MARQUEE_W, LUI_MARQUEE_SEG) == 0);
    CHECK(lui_marquee_offset(LUI_MARQUEE_MS / 2, LUI_MARQUEE_W, LUI_MARQUEE_SEG) == LUI_MARQUEE_W - LUI_MARQUEE_SEG);
    CHECK(lui_marquee_offset(LUI_MARQUEE_MS, LUI_MARQUEE_W, LUI_MARQUEE_SEG) == 0);
    int step_max = 0, last = 0;
    for (uint64_t ms = 0; ms <= LUI_MARQUEE_MS; ms += 17) {
        int x = lui_marquee_offset(ms, LUI_MARQUEE_W, LUI_MARQUEE_SEG), d = x > last ? x - last : last - x;
        if (d > step_max) step_max = d;
        last = x;
    }
    CHECK(step_max <= 6);   /* never a visible jump at 60 Hz */
    struct lui_motion_stats st; lui_motion_begin(&st, 100);
    lui_motion_frame(&st, 16767, 4000, 10); lui_motion_frame(&st, 36767, 9000, 20);
    CHECK(st.frames == 2 && st.frame_max_us == 20000 && st.cost_max_us == 9000 && st.damage_px_max == 20);
    puts("motion model: ease-out, drift, blend end points, marquee glide, frame stats PASS");

    /* ---- the native loop: first screen ---- */
    du_screen_init(&screen, LUI_W, LUI_H);
    screen.accel = accel; screen.ops.present = upload; screen.pointer_position = position;
    screen.time_ns = monotonic_ns;
    N.display = 3; N.input = 4; N.surface = -1;
    lui_init(&ui, &test_host, NULL, DU_LAYOUT_US);
    struct du_canvas pre = {frame.design, LUI_W, LUI_H, {0, 0, LUI_W, LUI_H}};
    desk_theme_logical(1); lui_paint(&ui, &pre); desk_theme_logical(0);
    struct lui_cost cost; lui_cost_take(&ui, &cost);
    CHECK(cost.static_builds == 1);
    motion.show = 1;
    clock_us_now += LUI_MOTION_FRAME_US;
    (void)step(NULL, 0, 1);
    lui_cost_take(&ui, &cost);
    CHECK(!cost.static_builds);   /* the first surface does not rebuild the prebuilt layer */
    CHECK(ui.visible && ui.state.mode == LGN_MODE_WELCOME && ui.view == LUI_VIEW_LIST && ui.count == 2);
    CHECK(lui_frame_animating(&frame));
    /* The first frame: the bare card (the dissolve clock starts after it). */
    const uint32_t *base = lui_static_pixels(&ui);
    struct du_rect box = frame.tr.box;
    CHECK(box.w > 0 && box.h > 0 && box.y >= 0 && box.y + box.h <= LUI_BOTTOM);   /* the bar's clock and buttons fade in too; the footer never changes */
    unsigned differ_design = 0, differ_base = 0;
    for (int y = box.y; y < box.y + box.h; y++)
        for (int x = box.x; x < box.x + box.w; x++) {
            size_t i = (size_t)y * LUI_W + x;
            differ_design += frame.shown[i] != frame.design[i];
            differ_base += frame.shown[i] != base[i];
        }
    CHECK(differ_design > 1000 && differ_base == 0);
    unsigned frames = 1 + frames_until_still(40);
    CHECK(!lui_frame_animating(&frame) && shown_is_design());
    CHECK(transitions == 1);
    CHECK(strstr(last_transition, "kind=show from=console to=welcome/list ") != NULL);
    uint64_t f = field_u(last_transition, " frames="), fmax = field_u(last_transition, " frame_max_us=");
    CHECK(f >= 12 && f <= 14 && f == frames);   /* the first frame's delay is first_us (the response), not an interval */
    CHECK(fmax <= LUI_MOTION_FRAME_US && field_u(last_transition, " ms=") <= 240 && field_u(last_transition, " first_us=") >= 1);
    CHECK(strstr(last_transition, " interrupted=0 screen=1024x768"));
    printf("%s\n", last_transition);
    puts("first screen: dissolves in over the bare card, 12-14 frames at 60 Hz, ends on the exact design PASS");

    /* Idle: the loop reads input every 8 ms; nothing repaints. */
    CHECK(pause_ms(0, motion_us()) == 8);
    uint64_t up = uploaded_px;
    clock_us_now += 8000; (void)step(NULL, 0, 0);
    CHECK(uploaded_px == up && !lui_frame_animating(&frame));

    /* ---- a tile selection dissolves forward ---- */
    int tile = -1;
    for (unsigned i = 0; i < ui.item_count; i++) if (ui.items[i].action == LUI_TILE && ui.items[i].index == 0) tile = (int)i;
    CHECK(tile >= 0);
    ui.focus = tile;
    uint32_t before[LUI_W * LUI_H]; memcpy(before, frame.shown, sizeof(before));
    struct ciuki_input_event enter = {.type = CIUKI_INPUT_KEY, .code = DU_KEY_ENTER, .value = 1};
    clock_us_now += 8000; (void)step(&enter, 1, 0);
    CHECK(ui.view == LUI_VIEW_PASSWORD && lui_frame_animating(&frame) && frame.tr.direction == 1);
    /* The first frame already moved: neither the old nor the new screen. */
    CHECK(memcmp(frame.shown, before, sizeof(before)) && !shown_is_design());
    /* The top bar never repaints during the dissolve. */
    frames = 1 + frames_until_still(40);
    CHECK(shown_is_design());
    CHECK(strstr(last_transition, "kind=screen from=welcome/list to=welcome/password ") != NULL);
    f = field_u(last_transition, " frames="); fmax = field_u(last_transition, " frame_max_us=");
    CHECK(f >= 12 && f <= 14 && f == frames && fmax <= LUI_MOTION_FRAME_US && field_u(last_transition, " first_us=") >= 1);
    uint64_t dmg = field_u(last_transition, " damage_px_max=");
    CHECK(dmg > 0 && dmg < (uint64_t)display_w * display_h / 2);
    printf("%s\n", last_transition);
    /* The final frame equals a direct paint of the password screen. */
    {
        static uint32_t direct[LUI_W * LUI_H];
        struct du_canvas c = {direct, LUI_W, LUI_H, {0, 0, LUI_W, LUI_H}};
        desk_theme_logical(1); lui_paint(&ui, &c); desk_theme_logical(0);
        CHECK(!memcmp(direct, frame.shown, sizeof(direct)));
    }
    puts("tile selection: forward dissolve, 12-14 frames, damage limited to the content, exact final frame PASS");

    /* ---- Esc goes back, downwards; a key during the dissolve restarts it ---- */
    struct ciuki_input_event esc = {.type = CIUKI_INPUT_KEY, .code = DU_KEY_ESC, .value = 1};
    clock_us_now += 8000; (void)step(&esc, 1, 0);
    CHECK(ui.view == LUI_VIEW_LIST && lui_frame_animating(&frame) && frame.tr.direction == -1);
    for (int i = 0; i < 3; i++) { clock_us_now += LUI_MOTION_FRAME_US; (void)step(NULL, 0, 0); }
    memcpy(before, frame.shown, sizeof(before));
    ui.focus = tile;
    unsigned records = transitions;
    clock_us_now += LUI_MOTION_FRAME_US; (void)step(&enter, 1, 0);   /* the tile again, mid-dissolve */
    CHECK(ui.view == LUI_VIEW_PASSWORD && frame.tr.direction == 1);
    CHECK(transitions == records + 1 && strstr(last_transition, " interrupted=1 "));
    /* No jump: the restarted dissolve starts from the image that was shown,
     * so its first frame stays close to it (one step of the curve). */
    unsigned far = 0;
    for (size_t i = 0; i < (size_t)LUI_W * LUI_H; i++) {
        uint32_t p = frame.shown[i], q = before[i];
        int d = abs((int)(p & 0xff) - (int)(q & 0xff)) + abs((int)(p >> 8 & 0xff) - (int)(q >> 8 & 0xff)) + abs((int)(p >> 16 & 0xff) - (int)(q >> 16 & 0xff));
        far += d > 3 * 160;
    }
    CHECK(far < 2000);
    frames_until_still(40);
    CHECK(shown_is_design() && strstr(last_transition, "to=welcome/password ") && strstr(last_transition, " interrupted=0 "));
    puts("back and restart: Esc dissolves downwards, input mid-dissolve restarts from the shown image PASS");

    /* ---- a progress screen: the marquee ---- */
    lgn_mode = LGN_MODE_LOADING; lgn_generation++;
    ui.next_query = 0;
    clock_us_now += 8000; (void)step(NULL, 0, 0);
    CHECK(ui.state.mode == LGN_MODE_LOADING && lui_animating(&ui));
    frames_until_still(40);
    CHECK(strstr(last_transition, "to=loading/"));
    CHECK(pause_ms(0, motion_us()) <= 17 && pause_ms(0, motion_us() - 20000) == 1);
    unsigned moved = 0;
    for (int i = 0; i < 20; i++) {
        uint64_t u0 = uploaded_px;
        clock_us_now += LUI_MOTION_FRAME_US; (void)step(NULL, 0, 0);
        if (uploaded_px > u0) moved++;
        CHECK(uploaded_px - u0 < 20000);   /* only the track (240x6 design px) */
    }
    CHECK(moved >= 18);
    printf("marquee: %u of 20 frames moved\n", moved);
    puts("progress screen: the marquee moves every 60 Hz frame and repaints only its track PASS");

    /* ---- fx-vmshake: a change whose presents are refused is one record ---- */
    {
        unsigned before_refused = transitions;
        int owed = 0;
        upload_refused = 1;
        lgn_mode = LGN_MODE_POWER; lgn_generation++; ui.next_query = 0;
        /* The loop's owed repaint asks for the change again on every step. */
        for (int i = 0; i < 50; i++) { clock_us_now += 20000; owed = step(NULL, 0, owed); }
        CHECK(owed && transitions == before_refused);
        upload_refused = 0;
        clock_us_now += 20000; owed = step(NULL, 0, owed);
        CHECK(!owed);
        frames_until_still(40);
        CHECK(transitions == before_refused + 1 && strstr(last_transition, "to=power/") &&
              strstr(last_transition, " interrupted=0 "));
        puts("refused presents: one change waits for its first frame, one record, no restart per attempt PASS");
    }

    /* ---- the session runs: the logon hides; ENDING after the switch continues the desktop's card ---- */
    lgn_mode = LGN_MODE_HIDDEN; lgn_generation++; ui.next_query = 0;
    clock_us_now += 8000; (void)step(NULL, 0, 0);
    CHECK(!ui.visible && !lui_frame_animating(&frame));
    lgn_mode = LGN_MODE_ENDING; lgn_generation++;
    records = transitions;
    struct ciuki_input_event resync = {.type = CIUKI_INPUT_RESYNC};
    clock_us_now += 8000; (void)step(&resync, 1, 0);
    CHECK(ui.visible && ui.state.mode == LGN_MODE_ENDING);
    CHECK(!frame.tr.active || frame.tr.kind != LUI_MOTION_SHOW);
    frames_until_still(40);
    CHECK(strstr(all_transitions, "kind=show from=console to=ending") == NULL);
    /* Logged off: the Welcome screen dissolves in from the ending card. */
    lgn_mode = LGN_MODE_WELCOME; lgn_generation++; ui.next_query = 0;
    clock_us_now += 8000; (void)step(NULL, 0, 0);
    frames_until_still(40);
    CHECK(strstr(last_transition, "kind=screen from=ending/") && strstr(last_transition, "to=welcome/list"));
    /* Lock: the console comes back on the locked screen, dissolving in. */
    lgn_mode = LGN_MODE_HIDDEN; lgn_generation++; ui.next_query = 0;
    clock_us_now += 8000; (void)step(NULL, 0, 0);
    lgn_mode = LGN_MODE_LOCKED; lgn_generation++;
    clock_us_now += 8000; (void)step(&resync, 1, 0);
    frames_until_still(40);
    CHECK(strstr(last_transition, "kind=show from=console to=locked/password "));
    f = field_u(last_transition, " frames=");
    CHECK(f >= 12 && f <= 14 && shown_is_design());
    printf("%s\n", last_transition);
    puts("hand-offs: ENDING continues the desktop card, log off and lock dissolve PASS");

    desk_pointer_release(&screen); surface_close();

    /* ---- fx-animfluid round 3: the T23 session start (upd12m boot 52) ----
     * The automatic logon shows "Please wait" while the session desktop
     * starts: a SHOW from the console to loading on a new surface (its
     * first frame repaints the whole 1024x768 screen), then the dissolve.
     * Trial record: frames=2 ms=172 frame_max_us=172000 cost_max_us=111000
     * damage_px_max=15048 first_us=755001. */
    {
        static const unsigned levels[2] = {7, 13};
        uint64_t first[2] = {0, 0}, fmaxs[2] = {0, 0}, costs[2] = {0, 0}, nframes[2] = {0, 0}, second[2] = {0, 0};
        for (unsigned k = 0; k < 2; k++) {
            lgn_mode = LGN_MODE_HIDDEN; lgn_generation++; ui.next_query = 0;
            clock_us_now += 8000; (void)step(NULL, 0, 0);
            if (k) { desk_pointer_release(&screen); surface_close(); }
            lgn_mode = LGN_MODE_LOADING; lgn_generation++;
            records = transitions;
            replay_level = levels[k];
            struct ciuki_input_event attention = {.type = CIUKI_INPUT_RESYNC};
            uint64_t trigger = clock_us_now, prev_present = 0;
            int owed = 1;
            for (unsigned n = 0; n < 200 && (n == 0 || lui_frame_animating(&frame)); n++) {
                uint64_t t0 = clock_us_now;
                replay_uploads = 0;
                owed = step(n ? NULL : &attention, n ? 0 : 1, owed);
                if (n == 1 && prev_present) second[k] = clock_us_now - prev_present;
                prev_present = clock_us_now;
                /* The real native loop's millisecond sleep, including its
                 * render-cost forecast and absolute presentation phase. */
                clock_us_now += (uint64_t)pause_ms(owed,t0)*1000u;
            }
            replay_level = 0;
            (void)trigger;
            CHECK(transitions == records + 1 && strstr(last_transition, "kind=show from=console to=loading/"));
            first[k] = field_u(last_transition, " first_us="); fmaxs[k] = field_u(last_transition, " frame_max_us=");
            costs[k] = field_u(last_transition, " cost_max_us="); nframes[k] = field_u(last_transition, " frames=");
            CHECK(shown_is_design());
            printf("T23 session start, LOGON_UI at %u: %s\n", levels[k], last_transition);
        }
        /* Reproduction (level 7): the first frame takes hundreds of ms (the
         * trial: 755 ms) and a small dissolve frame about one starvation
         * period (111 ms). With the pre-round-3 clock, started at the first
         * bind, the second frame lands after first+interval > 216 ms: the
         * dissolve is over, frames=2 as on the machine. */
        CHECK(first[0] >= 400000 && first[0] <= 1200000);
        CHECK(costs[0] >= 90000 && costs[0] <= 150000);
        unsigned old_frames = 1;
        for (uint64_t t = first[0]; t < LUI_MOTION_US; t += second[0]) old_frames++;
        old_frames++;   /* the frame at or past the end is the final design */
        CHECK(old_frames == 2);
        /* The round-3 clock alone keeps a dissolve (>= 8 frames) but every
         * frame is late: the class is the fix. */
        CHECK(nframes[0] >= 8 && fmaxs[0] > 90000);
        /* Level 13: the first frame is the response (one full-screen frame,
         * under 50 ms in the model) and the dissolve meets the self-test. */
        CHECK(first[1] < 50000 && nframes[1] >= 12 && nframes[1] <= 15 && fmaxs[1] < 20000 && costs[1] < 16667);
        printf("T23 session start replay: at 7 first %.0f ms, frame cost %.0f ms, pre-round-3 clock frames=%u (trial 755 ms, 111 ms, frames=2); "
               "at 13 first %.1f ms, %llu frames, frame_max %.1f ms PASS\n",
               first[0] / 1000.0, costs[0] / 1000.0, old_frames, first[1] / 1000.0, (unsigned long long)nframes[1], fmaxs[1] / 1000.0);
        desk_pointer_release(&screen); surface_close();
    }

    /* ---- fx-logonframe: the "Please wait" dissolve while LOGON launches the desktop ----
     * Trial (upd12q-upd12t, boots 73/76/77/81): after "[logon] authenticated"
     * LOGON runs SESSION_CREATE and SESSION_LAUNCH (W32SRV, then the desktop)
     * synchronously; LOGON_UI's state poll (every LUI_PROGRESS_QUERY_MS on a
     * progress screen) waited for its answer inside the dissolve's paint loop:
     * "[logon] transition kind=screen from=starting/list to=loading/list
     * frames=13 ms=649 frame_max_us=487000 cost_max_us=7000" (upd12t), the
     * self-test's logon_frame_slow (limit AT_LOGON_FRAME_MAX_US, 20000 us,
     * apps/areatest/model.h). Replayed with a scripted LOGON busy for the
     * trial's 470 ms from the first poll after the dissolve began. */
    {
        static const struct lui_host *const hosts[2] = {&test_host, &async_host};
        uint64_t fmax[2] = {0, 0}, nframes[2] = {0, 0}, cost[2] = {0, 0};
        unsigned blocked[2] = {0, 0}, marquee_frames = 0, marquee_moved = 0;
        for (unsigned k = 0; k < 2; k++) {
            ui.host = hosts[k];
            logon_busy_until = 0; logon_blocked = 0; async_sent = 0; async_sends = 0; async_waits = 0;
            ui.query_pending = 0;
            /* Hidden, then the console comes back on "Welcome to CiukiOS" (STARTING). */
            lgn_mode = LGN_MODE_HIDDEN; lgn_generation++; ui.next_query = 0;
            clock_us_now += 8000; (void)step(NULL, 0, 0);
            for (unsigned i = 0; i < 4 && ui.query_pending; i++) { clock_us_now += 8000; (void)step(NULL, 0, 0); }
            CHECK(!ui.visible);
            ui.view = LUI_VIEW_LIST; ui.selected = -1;   /* the automatic logon's screen */
            lgn_mode = LGN_MODE_STARTING; lgn_generation++;
            struct ciuki_input_event resync = {.type = CIUKI_INPUT_RESYNC};
            clock_us_now += 8000; (void)step(&resync, 1, 0);
            for (unsigned i = 0; i < 4 && ui.query_pending; i++) { clock_us_now += 8000; (void)step(NULL, 0, 0); }
            frames_until_still(40);
            CHECK(ui.visible && ui.state.mode == LGN_MODE_STARTING && !lui_frame_animating(&frame));
            /* The automatic logon authenticated: LOGON shows loading. */
            lgn_mode = LGN_MODE_LOADING; lgn_generation++; ui.next_query = 0;
            unsigned records = transitions;
            clock_us_now += 8000; (void)step(NULL, 0, 0);
            CHECK(ui.state.mode == LGN_MODE_LOADING && lui_frame_animating(&frame));
            /* LOGON now creates the session and launches the desktop: busy for
             * 470 ms starting with the poll due LUI_PROGRESS_QUERY_MS later. */
            logon_busy_until = clock_us_now + LUI_PROGRESS_QUERY_MS * 1000u + 470000u;
            frames_until_still(60);
            CHECK(transitions == records + 1 && strstr(last_transition, "kind=screen from=starting/list to=loading/list "));
            fmax[k] = field_u(last_transition, " frame_max_us="); nframes[k] = field_u(last_transition, " frames=");
            cost[k] = field_u(last_transition, " cost_max_us=");
            blocked[k] = logon_blocked;
            CHECK(!frame.tr.active && lui_animating(&ui));   /* the dissolve landed; the marquee runs on */
            printf("LOGON busy 470 ms, %s poll: %s\n", k ? "asynchronous" : "blocking", last_transition);
            if (k) {
                /* The poll is out; the marquee keeps moving every frame while
                 * LOGON is busy, and the screen follows LOGON once it answers. */
                CHECK(ui.query_pending && clock_us_now < logon_busy_until);
                while (clock_us_now + LUI_MOTION_FRAME_US < logon_busy_until) {
                    uint64_t u0 = uploaded_px;
                    clock_us_now += LUI_MOTION_FRAME_US; (void)step(NULL, 0, 0);
                    marquee_frames++; marquee_moved += uploaded_px > u0;
                }
                CHECK(ui.query_pending);
                lgn_mode = LGN_MODE_HIDDEN; lgn_generation++;
                clock_us_now = logon_busy_until + 1000; (void)step(NULL, 0, 0);   /* the answer: LOGON's state now */
                for (unsigned i = 0; i < 20 && ui.visible; i++) { clock_us_now += 8000; (void)step(NULL, 0, 0); }
                CHECK(!ui.visible && !ui.query_pending && !async_waits && async_sends >= 3);
            }
            logon_busy_until = 0;
        }
        ui.host = &test_host;
        /* Reproduction: the blocking poll holds one dissolve frame for the
         * busy time (the trial's 470-487 ms), far over the self-test's 20 ms,
         * while the frame's own cost stays small (trial cost_max_us 4-7 ms). */
        CHECK(blocked[0] >= 1 && fmax[0] >= 400000 && cost[0] < 20000);
        /* The fix: no poll waits; every frame one 60 Hz period apart, the
         * dissolve's full frame count, under AT_LOGON_FRAME_MAX_US. */
        CHECK(!blocked[1] && fmax[1] <= LUI_MOTION_FRAME_US + 1000 && fmax[1] < 20000);
        CHECK(nframes[1] >= 12 && nframes[1] <= 14);
        CHECK(marquee_frames >= 15 && marquee_moved + 1 >= marquee_frames);   /* ~320 ms of busy LOGON after the dissolve */
        printf("fx-logonframe: blocking poll frame_max %.1f ms (trial 470-487 ms); asynchronous poll frame_max %.1f ms, "
               "%llu frames, marquee moved in %u of %u frames while LOGON was busy PASS\n",
               fmax[0] / 1000.0, fmax[1] / 1000.0, (unsigned long long)nframes[1], marquee_moved, marquee_frames);
        desk_pointer_release(&screen); surface_close();
    }

    /* Every dissolve frame fits a 60 Hz period on the T23 model with room
     * for the pointer and the loop (16.7 ms budget, 12 ms bound). */
    CHECK(model_max_us > 0 && model_max_us <= 12000);
    printf("T23 model: largest dissolve frame %.1f ms (budget 16.7 ms)\n", model_max_us / 1000.0);
    (void)round2_test();   /* fx-logonframe round 2 */
    printf("logon motion: %s checks=%d failures=%d\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}

/* SPDX-License-Identifier: MIT
 * fx-deskurgent: desktop graphics audit on the production compositor with the
 * pinned Tango store and portrait, 1024x768, four overlapping clients.
 *
 * Every common interaction is driven through desk_input / the shell service
 * turn. After each frame the harness reports damage, bytes copied, full
 * repaints and partial frames:
 *   scene_px   pixels composed into the RAM frame
 *   damage_px  pixels presented
 *   copy_bytes bytes of clipped RAM/engine copies
 *   full       frames that composed at least 3/4 of the screen
 *   partial    frames after which the RAM frame differs from a from-scratch
 *              composition of the same state, or damage was left pending
 *   outside_px damage pixels outside the region the interaction changes
 *
 * usage: deskperf portrait.xrgb tango.cis out-dir
 * Prints one "AUDIT name=... " line per interaction and, with no failed
 * assertion, "PASS deskperf".
 */
#define _GNU_SOURCE
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 1024, H = 768 };
static const struct desk_box screen = {0, 0, W, H};
static struct desktop *d;
static const char *outdir;

static const uint32_t *icon(const char *name, unsigned size)
{ return du_icon_argb(du_icon_name(name), size); }

struct totals {
    const char *name;
    unsigned frames, real, full, partial, empty;
    uint64_t scene_px, damage_px, copy_bytes, outside_px, presents, allowed_px;
};
static struct totals t;

static void begin(const char *name) { memset(&t, 0, sizeof(t)); t.name = name; }
static void report(unsigned max_full, unsigned max_partial)
{
    printf("AUDIT name=%s turns=%u frames=%u scene_px=%llu damage_px=%llu copy_bytes=%llu presents=%llu full=%u partial=%u "
           "outside_px=%llu allowed_px=%llu\n", t.name, t.frames, t.real, (unsigned long long)t.scene_px,
           (unsigned long long)t.damage_px, (unsigned long long)t.copy_bytes, (unsigned long long)t.presents,
           t.full, t.partial, (unsigned long long)t.outside_px, (unsigned long long)t.allowed_px);
    fflush(stdout);
    if (getenv("DESKPERF_NOFAIL")) return;
    if (t.full > max_full || t.partial > max_partial) {
        fprintf(stderr, "FAIL %s: full=%u (max %u) partial=%u (max %u)\n", t.name, t.full, max_full, t.partial, max_partial);
        abort();
    }
}

/* Pixels of the pending damage outside the allowed boxes. */
static uint64_t outside(const struct desk_box *allowed, unsigned n, uint64_t *allowed_px)
{
    static uint8_t mark[W * H];
    memset(mark, 0, sizeof(mark));
    const struct desk_damage *lists[2] = {&d->damage, &d->move_damage};
    for (unsigned l = 0; l < 2; l++) for (unsigned k = 0; k < lists[l]->count; k++) {
        struct desk_box b;
        if (!desk_intersect(lists[l]->boxes[k], screen, &b)) continue;
        for (int y = b.y; y < b.y + b.h; y++) memset(mark + y * W + b.x, 1, (size_t)b.w);
    }
    uint64_t out = 0, in = 0;
    static uint8_t ok[W * H];
    memset(ok, 0, sizeof(ok));
    for (unsigned k = 0; k < n; k++) {
        struct desk_box b;
        if (!desk_intersect(allowed[k], screen, &b)) continue;
        for (int y = b.y; y < b.y + b.h; y++) memset(ok + y * W + b.x, 1, (size_t)b.w);
    }
    for (unsigned k = 0; k < (unsigned)W * H; k++) { out += mark[k] && !ok[k]; in += ok[k]; }
    *allowed_px = in;
    return out;
}

/* One frame: the production redraw, then the oracle. */
static void frame_with(const struct desk_box *allowed, unsigned n)
{
    uint64_t in = 0, out = allowed ? outside(allowed, n, &in) : 0;
    if (getenv("DESKPERF_BOXES")) for (unsigned k = 0; k < d->damage.count; k++) printf("    box %s #%u %d,%d %dx%d\n", t.name, t.frames, d->damage.boxes[k].x, d->damage.boxes[k].y, d->damage.boxes[k].w, d->damage.boxes[k].h);
    fake_presents = 0;
    struct desk_frame_stats before = d->stats;
    int e = desk_redraw(d);
    struct desk_frame_stats seen = {0};
    seen.frames = d->stats.frames - before.frames; seen.scene_px = d->stats.scene_px - before.scene_px;
    seen.damage_px = d->stats.damage_px - before.damage_px; seen.copy_bytes = d->stats.copy_bytes - before.copy_bytes;
    seen.presents = d->stats.presents - before.presents;
    assert(!e);
    const struct desk_frame_stats *s = &seen;   /* real frames only: an idle redraw returns early and leaves frame_stats stale */
    if (getenv("DESKPERF_VERBOSE")) printf("  frame %s #%u scene=%llu damage=%llu copy=%llu presents=%llu\n", t.name, t.frames, (unsigned long long)s->scene_px, (unsigned long long)s->damage_px, (unsigned long long)s->copy_bytes, (unsigned long long)s->presents);
    t.frames++; t.real += (unsigned)s->frames; t.scene_px += s->scene_px; t.damage_px += s->damage_px; t.copy_bytes += s->copy_bytes;
    t.presents += s->presents; t.outside_px += out; t.allowed_px += in;
    if (s->scene_px * 4 >= (uint64_t)W * H * 3) t.full++;
    /* The RAM frame must equal a from-scratch composition of the same state. */
    uint32_t *output = d->pixels, *expected = calloc((size_t)W * H, 4);
    assert(expected);
    d->pixels = expected; desk_composite(d, screen); d->pixels = output;
    int bad = memcmp(output, expected, (size_t)W * H * 4) != 0;
    if (bad) {
        for (unsigned k = 0; k < (unsigned)W * H; k++) if (output[k] != expected[k]) {
            fprintf(stderr, "partial frame in %s at %u,%u got=%08x want=%08x\n", t.name, k % W, k / W, output[k], expected[k]);
            break;
        }
    }
    free(expected);
    if (bad || d->damage.count || d->move_damage.count || d->present_damage.count) t.partial++;
}
static void frame(void) { frame_with(NULL, 0); }

static void turn(uint64_t ns)
{
    d->now_ns += ns;
    desk_heartbeat(d, d->now_ns);
    desk_shell_tick(d);
}
static void motion(int x, int y)
{
    /* fx-integfix11: pixel destination, unscaled MouseKeys motion (fx-mouseaccel scales relative hardware counts). */
    struct ciuki_input_event e = {.type = CIUKI_INPUT_MOTION, .source = DESK_ACCESS_SOURCE, .value = x - d->mouse_x, .value2 = y - d->mouse_y, .monotonic_ns = d->now_ns};
    desk_input(d, &e);
}
static void button(int code, int down)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_BUTTON, .code = code, .value = down, .monotonic_ns = d->now_ns};
    desk_input(d, &e);
}
static void key(int code, int value)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = code, .value = value, .monotonic_ns = d->now_ns};
    desk_input(d, &e);
}
static void settle(void)
{
    for (int k = 0; k < 30; k++) { turn(20000000ull); (void)desk_redraw(d); }
    d->damage.count = d->move_damage.count = d->present_damage.count = 0;
}
static struct desk_box thin(struct desk_box b, int m) { return (struct desk_box){b.x - m, b.y - m, b.w + 2 * m, b.h + 2 * m}; }

static void setup(const char *portrait, const char *store)
{
    fake_reset(); desk_init(d, &fake_ops, W, H);
    uint32_t *p = malloc(DESK_PORTRAIT_SIZE * DESK_PORTRAIT_SIZE * 4);
    assert(p);
    FILE *f = fopen(portrait, "rb");
    assert(f && fread(p, 4, DESK_PORTRAIT_SIZE * DESK_PORTRAIT_SIZE, f) == DESK_PORTRAIT_SIZE * DESK_PORTRAIT_SIZE && !fclose(f));
    d->portrait = p; d->icon = icon;
    assert(!du_icon_paths(store, portrait));
    d->pixels = malloc((size_t)W * H * 4); assert(d->pixels);
    desk_shell_enable(d);
    snprintf(d->sh.cfg.theme, sizeof(d->sh.cfg.theme), "Ciuki Blue");
    strcpy(d->sh.cfg.wallpaper, "ciuki");
    desk_shell_apply(d); assert(!desk_shell_wallpaper_update(d));
    d->now_ns = 12345000000000ull; d->realtime_second = 1791894896;
    d->sh.mixer_state = 2; d->sh.volume = 70;
    static const char *const titles[] = {"Files", "CiukNote", "Task Manager", "Ciuki Demo"};
    static const int positions[][4] = {{180, 72, 460, 320}, {440, 168, 420, 280}, {240, 388, 400, 250}, {704, 412, 360, 290}};
    for (int i = 0; i < 4; i++) {
        struct desk_client *c = &d->clients[i];
        unsigned w = (unsigned)positions[i][2], h = (unsigned)positions[i][3];
        uint32_t *client = malloc((size_t)w * h * 4); assert(client);
        for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++)
            client[y * w + x] = 0xff000000u | (((x * 3 + (unsigned)i * 40) % 256) << 16) | (((y * 2 + (unsigned)i * 30) % 256) << 8) | ((x + y) % 256);
        c->pixels = client; c->info.width = w; c->info.height = h;
        c->window = 1; c->window_id = (uint32_t)i + 1; c->order = (uint32_t)i + 1; c->resizable = 1;
        c->frame = desk_frame((int)w, (int)h, positions[i][0], positions[i][1]);
        c->program = i == 0 ? DESK_APP_FILES : i == 1 ? DESK_APP_NOTE : 0;
        c->taskman = i == 2;
        c->min_width = 64; c->min_height = 48; c->max_width = 1024; c->max_height = 700; c->step_width = c->step_height = 1;
        strcpy(c->title, titles[i]);
    }
    d->order = 4; d->focus = 3;
    d->mouse_x = 790; d->mouse_y = 532;
    desk_damage_add(&d->damage, screen, W, H);
    (void)desk_redraw(d);
    settle();
}

static int drag_updates;   /* a client repainting a small area (thumbnail, spinner, animation) between motions */
static void drag_title(int client, int steps, int dx, int dy, int outline)
{
    struct desk_client *c = &d->clients[client];
    struct desk_box start = desk_outer(c);
    desk_focus(d, client); settle();
    motion(c->frame.x + 60, c->frame.y + 10);
    button(CIUKI_BUTTON_LEFT, 1); frame();
    struct desk_box allowed[2] = {start, start};
    for (int k = 1; k <= steps; k++) {
        struct desk_box old = outline ? d->geometry_preview : desk_outer(c);
        if (!outline || !d->geometry_outline) old = desk_outer(c);
        if (drag_updates) {
            struct desk_box content = desk_content(c);
            desk_damage_add(&d->damage, (struct desk_box){content.x + 40, content.y + 40, 96, 72}, W, H);
        }
        motion(d->mouse_x + dx, d->mouse_y + dy);
        struct desk_box now = outline ? d->geometry_preview : desk_outer(c);
        allowed[0] = thin(old, 0); allowed[1] = thin(now, 0);
        if (desk_theme->shadow_size) { allowed[0] = thin(old, 6); allowed[1] = thin(now, 6); }
        if (outline) { allowed[0] = old; allowed[1] = now; }
        /* an outline is only its own frame, never the window it surrounds */
        turn(16666667ull);
        if (outline) {
            struct desk_box edges[16]; unsigned n = 0;
            struct desk_box boxes[2] = {old, now};
            for (unsigned o = 0; o < 2; o++) {
                struct desk_box b = boxes[o];
                edges[n++] = (struct desk_box){b.x, b.y, b.w, 3};
                edges[n++] = (struct desk_box){b.x, b.y + b.h - 3, b.w, 3};
                edges[n++] = (struct desk_box){b.x, b.y + 3, 3, b.h - 6};
                edges[n++] = (struct desk_box){b.x + b.w - 3, b.y + 3, 3, b.h - 6};
            }
            frame_with(edges, n);
        } else frame_with(allowed, 2);
    }
    button(CIUKI_BUTTON_LEFT, 0);
    turn(16666667ull); frame();
    settle();
}

static void scenario_move_full(void)
{
    begin("window_move_full_drag");
    desk_appearance_active = 0;
    drag_title(3, 8, -24, -10, 0);
    report(0, 0);
}
static void scenario_move_with_updates(void)
{
    begin("window_move_picture_updating");
    drag_updates = 1;
    drag_title(0, 8, 20, 10, 0);
    drag_updates = 0;
    report(0, 0);
}
static void scenario_move_outline(void)
{
    begin("window_move_outline_drag");
    ap_default(&desk_appearance, 0);
    desk_appearance.effects &= (uint16_t)~AP_FULL_DRAG;
    desk_appearance_active = 1;
    drag_title(0, 8, 22, 12, 1);
    desk_appearance_active = 0;
    report(0, 0);
}
static void scenario_resize(void)
{
    begin("window_resize_edge");
    struct desk_client *c = &d->clients[1];
    desk_focus(d, 1); settle();
    int x = c->frame.x + c->frame.w - 1, y = c->frame.y + c->frame.h / 2;
    motion(x, y); button(CIUKI_BUTTON_LEFT, 1); frame();
    for (int k = 0; k < 6; k++) { motion(d->mouse_x + 10, d->mouse_y); turn(16666667ull); frame(); }
    button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame(); settle();
    report(0, 0);
}
static void scenario_menu(const char *name, int x, int y, int button_code)
{
    begin(name);
    motion(x, y); turn(16666667ull); frame();
    button(button_code, 1); button(button_code, 0);
    turn(16666667ull); frame();
    for (int k = 0; k < 4; k++) { motion(d->mouse_x + 4, d->mouse_y + 18); turn(16666667ull); frame(); }
    key(DU_KEY_ESC, 1); key(DU_KEY_ESC, 0); turn(16666667ull); frame();
    settle();
    report(0, 0);
}
static void scenario_start(void)
{
    begin("start_menu_open_hover_close");
    motion(DESK_START_X + 10, DESK_START_Y + 10); turn(16666667ull); frame();
    button(CIUKI_BUTTON_LEFT, 1); button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame();
    for (int k = 0; k < 6; k++) { motion(DESK_START_X + 30, DESK_TOPBAR + 20 + k * 22); turn(16666667ull); frame(); }
    key(DU_KEY_ESC, 1); key(DU_KEY_ESC, 0); turn(16666667ull); frame();
    settle();
    report(0, 0);
}
static void scenario_tray(const char *name, enum sh_tray_icon icon_id)
{
    begin(name);
    struct desk_box ib = desk_shell_tray_icon_box(d, icon_id);
    if (!ib.w) { t.frames = 0; report(0, 0); return; }
    motion(ib.x + ib.w / 2, ib.y + ib.h / 2); turn(16666667ull); frame();
    button(CIUKI_BUTTON_LEFT, 1); button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame();
    if (icon_id == SH_TRAY_VOLUME) {
        for (int k = 0; k < 5; k++) { motion(ib.x + ib.w / 2, ib.y + 70 + k * 16); button(CIUKI_BUTTON_LEFT, 1); turn(16666667ull); frame(); }
        button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame();
    }
    motion(300, 300); button(CIUKI_BUTTON_LEFT, 1); button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame();
    settle();
    report(0, 0);
}
/* The battery meter with a controllable backlight: open the flyout, drag the brightness slider, step it with the keys, close. */
static void scenario_power_flyout(void)
{
    begin("tray_power_flyout_brightness");
    struct ciuki_power_status p = {.version = CIUKI_POWER_VERSION, .size = sizeof(p), .provider = CIUKI_POWER_PROVIDER_APM, .ownership = CIUKI_POWER_OWNED,
        .ac_online = 0, .lid_open = CIUKI_POWER_UNKNOWN, .battery_count = 1};
    p.batteries[0] = (struct ciuki_power_battery){.id = 1, .present = 1, .unit = CIUKI_POWER_UNIT_PERCENT, .state = 1, .design = CIUKI_POWER_UNKNOWN,
        .full = 100, .remaining = 62, .rate = CIUKI_POWER_UNKNOWN, .voltage = CIUKI_POWER_UNKNOWN, .seconds = 62 * 60u};
    struct ciuki_power_events events = {.version = 1, .size = sizeof(events)};
    assert(!desk_shell_power_update(d, &p)); desk_shell_power_events(d, &events, 3);
    struct ciuki_backlight b = {.version = CIUKI_BACKLIGHT_VERSION, .size = sizeof(b), .method = CIUKI_BACKLIGHT_ACPI,
        .flags = CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS, .levels = 8, .current = 4};
    desk_shell_backlight_update(d, &b);
    turn(16666667ull); frame();
    struct desk_box icon_box = desk_shell_tray_icon_box(d, SH_TRAY_POWER);
    assert(icon_box.w);
    motion(icon_box.x + 4, icon_box.y + 4); button(CIUKI_BUTTON_LEFT, 1); button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame();
    struct desk_box parts[5]; desk_shell_power_flyout_parts(d, parts);
    assert(d->sh.power_open && parts[2].w);
    motion(parts[2].x + 2, parts[2].y + parts[2].h / 2); button(CIUKI_BUTTON_LEFT, 1); turn(16666667ull); frame();
    for (int k = 1; k <= 6; k++) { motion(parts[2].x + 2 + k * (parts[2].w - 4) / 6, parts[2].y + parts[2].h / 2); turn(16666667ull); frame(); }
    button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame();
    key(DU_KEY_LEFT, 1); key(DU_KEY_LEFT, 0); turn(16666667ull); frame();
    key(DU_KEY_HOME, 1); key(DU_KEY_HOME, 0); turn(16666667ull); frame();
    key(DU_KEY_ESC, 1); key(DU_KEY_ESC, 0); turn(16666667ull); frame();
    /* a Fn-key change shows the brightness OSD for two seconds and nothing after */
    b.changes = 1; b.current = 6; desk_shell_backlight_update(d, &b);
    for (int k = 0; k < 130; k++) { turn(20000000ull); frame(); }
    settle();
    report(0, 0);
}
static void scenario_rubber_band(void)
{
    begin("icon_rubber_band");
    desk_focus(d, -1); settle();
    motion(16, DESK_TOPBAR + 20 > 40 ? 500 : 500);
    button(CIUKI_BUTTON_LEFT, 1); frame();
    for (int k = 1; k <= 8; k++) { motion(16 + k * 12, 500 - k * 22); turn(16666667ull); frame(); }
    button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame();
    motion(900, 80); button(CIUKI_BUTTON_LEFT, 1); button(CIUKI_BUTTON_LEFT, 0); turn(16666667ull); frame();
    settle();
    report(0, 0);
}
static void scenario_scroll(void)
{
    begin("client_scroll_content");
    struct desk_client *c = &d->clients[0];
    unsigned w = c->info.width, h = c->info.height;
    struct desk_box content = desk_content(c);
    /* A list scrolling by 16 rows: the client repaints its content shifted. */
    for (int k = 1; k <= 8; k++) {
        uint32_t *px = (uint32_t *)c->pixels;
        memmove(px, px + (size_t)16 * w, (size_t)(h - 16) * w * 4);
        for (unsigned y = h - 16; y < h; y++) for (unsigned x = 0; x < w; x++) px[y * w + x] = 0xff000000u | (((x + (unsigned)k * 17) % 256) << 8) | (y % 256);
        desk_damage_add(&d->damage, content, W, H);
        turn(16666667ull); frame();
    }
    settle();
    report(8, 0);
}
static void scenario_animation(void)
{
    begin("window_open_close_animation");
    /* fx-animfluid round 2: the window's own image (minimise into the taskbar and back). */
    for (unsigned phase=0; phase<2; phase++) {
        desk_minimize(d, 0);
        assert(d->clients[0].minimized==!phase);
        assert(d->animation.active);
        /* Playback starts after preparation. Account for every frame until
         * this motion commits before starting the opposite transition. */
        for (unsigned k=0; d->animation.active || d->animation.hold.active; k++) {
            assert(k<64);
            turn(25000000ull); frame();
        }
        assert(!d->animation.active && !d->animation.hold.active);
    }
    settle();
    report(0, 0);
}
static void scenario_tooltip(void)
{
    begin("tooltip_show_hide");
    struct desk_box ib = desk_shell_tray_icon_box(d, SH_TRAY_VOLUME);
    motion(ib.x + 4, ib.y + 4); frame();
    for (int k = 0; k < 40; k++) { turn(50000000ull); frame(); }
    motion(400, 400); turn(16666667ull); frame();
    settle();
    report(0, 0);
}
static void scenario_saver_exit(void)
{
    begin("screen_saver_exit");
    assert(!desk_saver_start(d, 0));
    turn(50000000ull); frame();
    struct ciuki_input_event e = {.type = CIUKI_INPUT_MOTION, .value = 5, .value2 = 5, .monotonic_ns = d->now_ns};
    desk_input(d, &e);
    turn(16666667ull); frame(); frame();
    settle();
    report(3, 0);
}
static void scenario_theme_switch(void)
{
    begin("theme_switch");
    snprintf(d->sh.cfg.theme, sizeof(d->sh.cfg.theme), "Platinum");
    desk_shell_apply(d); turn(16666667ull); frame();
    snprintf(d->sh.cfg.theme, sizeof(d->sh.cfg.theme), "Ciuki Blue");
    desk_shell_apply(d); turn(16666667ull); frame();
    settle();
    report(2, 0);
}
static void scenario_osd_volume(void)
{
    begin("osd_and_volume_notice");
    d->sh.volume = 40; desk_shell_volume_damage(d);
    desk_shell_notify(d, "Volume", "Volume: 40%", DU_DLG_ICON_INFO, SH_NOTIFY_VOLUME);
    for (int k = 0; k < 10; k++) { turn(40000000ull); frame(); }
    d->sh.volume = 80; desk_shell_volume_damage(d);
    desk_shell_notify(d, "Volume", "Volume: 80%", DU_DLG_ICON_INFO, SH_NOTIFY_VOLUME);
    for (int k = 0; k < 10; k++) { turn(40000000ull); frame(); }
    for (int k = 0; k < 120; k++) { turn(100000000ull); frame(); }
    settle();
    report(0, 0);
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    outdir = argv[3]; (void)outdir;
    d = calloc(1, sizeof(*d)); assert(d);
    setup(argv[1], argv[2]);
    scenario_move_full();
    scenario_move_with_updates();
    scenario_move_outline();
    scenario_resize();
    scenario_menu("desktop_menu_open_hover_close", 900, 150, CIUKI_BUTTON_RIGHT);
    scenario_menu("window_caption_menu", d->clients[3].frame.x + 30, d->clients[3].frame.y + 8, CIUKI_BUTTON_RIGHT);
    scenario_start();
    scenario_tray("tray_volume_popup", SH_TRAY_VOLUME);
    scenario_tray("tray_network_popup", SH_TRAY_NETWORK);
    scenario_power_flyout();
    scenario_rubber_band();
    scenario_scroll();
    scenario_animation();
    scenario_tooltip();
    scenario_osd_volume();
    scenario_theme_switch();
    scenario_saver_exit();
    puts("PASS deskperf");
    return 0;
}

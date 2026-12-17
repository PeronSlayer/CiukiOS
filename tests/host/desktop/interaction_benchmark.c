/* SPDX-License-Identifier: MIT
 * fx-t23desk: per-frame cost of desktop interactions at 1024x768x32 on the
 * production compositor, with a counting 2D engine like the trial machine's
 * (caps=3: copy/fill + hardware cursor, offscreen rows 768..2048).
 *
 * Scenarios: a window drag (760x520 client, 40 motion frames), Start menu
 * open + hover + close, a caret blink inside a client (small client damage)
 * and the idle offscreen-cache turns that run between frames.
 *
 * Each line reports host cycles (rdtsc) and the work counters that decide
 * the trial machine's cost: composed pixels, pixel comparisons, engine
 * requests, CPU bytes written to the LFB. The T23 estimate uses rates from
 * the trial log (docs/validation/fx-t23desk.md section 2): 0.085 us per
 * composed pixel, 100 us per engine/present request, 45 MB/s LFB upload,
 * 16 bytes of memory traffic per compared pixel at 400 MB/s.
 *
 * usage: interaction_benchmark portrait.xrgb tango.cis theme [check]
 * "check" asserts the bounded-work properties (unit-test mode). */
#define _GNU_SOURCE
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <cpuid.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>

enum { W = 1024, H = 768 };
static const struct desk_box screen = {0, 0, W, H};
static struct desktop *dk;
static int queued_mode;

static uint64_t ticks(void)
{
    unsigned a, b, c, d, lo, hi;
    __asm__ volatile("" ::: "memory");
    __cpuid(0, a, b, c, d);
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi) :: "memory");
    __cpuid(0, a, b, c, d);
    return ((uint64_t)hi << 32) | lo;
}

/* ---- the clock and the counting engine ---------------------------------- */
static uint64_t clock_ns = 100000000000ull;
static uint64_t fake_time(void) { return clock_ns; }
static struct {
    uint64_t requests, fills, copies, writes, cursor, presents, lfb_bytes, engine_px, write_px;
} eng;
static int command_info(int display,uint32_t generation,struct ciuki_command_info *out)
{
    (void)display; (void)generation;
    *out=(struct ciuki_command_info){.size=sizeof(*out),.version=1,.capabilities=CIUKI_CAP_BATCH,
        .native_commands=(1u<<CIUKI_CMD_FILL)|(1u<<CIUKI_CMD_COPY)};
    return 0;
}
static int engine_batch(int display,const void *blob,uint32_t bytes,struct ciuki_batch_reply *out)
{
    (void)display;
    const struct ciuki_batch_header *h=blob;
    const struct ciuki_batch_record *r=(const void *)((const uint8_t *)blob+h->records_offset);
    assert(bytes==h->total_bytes && h->record_count<=64);
    eng.requests++;
    for (unsigned i=0;i<h->record_count;i++) {
        assert(r[i].opcode==CIUKI_CMD_FILL || r[i].opcode==CIUKI_CMD_COPY);
        if (r[i].opcode==CIUKI_CMD_FILL) eng.fills++; else eng.copies++;
        eng.engine_px+=(uint64_t)r[i].dw*r[i].dh;
    }
    *out=(struct ciuki_batch_reply){.size=64,.version=1,.state=CIUKI_FENCE_SUCCEEDED,.flags=CIUKI_FENCE_CPU_SAFE,
        .completed=h->record_count};
    return 0;
}
static int engine_fence(int display,uint64_t id,uint16_t action,uint32_t timeout,struct ciuki_batch_reply *out)
{ (void)display;(void)id;(void)action;(void)timeout;(void)out;assert(0);return -EIO; }
static int engine(int display, const struct ciuki_accel_request *q)
{
    (void)display;
    switch (q->operation) {
    case CIUKI_ACCEL_QUERY: return 3;
    case CIUKI_ACCEL_CACHE_EPOCH: return 1;
    case CIUKI_ACCEL_OFFSCREEN: return (int)(2048u << 16 | 768u);
    case CIUKI_ACCEL_FILL: eng.requests++; eng.fills++; eng.engine_px += (uint64_t)q->rect.width * q->rect.height; return 0;
    case CIUKI_ACCEL_COPY: eng.requests++; eng.copies++; eng.engine_px += (uint64_t)q->rect.width * q->rect.height; return 0;
    case CIUKI_ACCEL_WRITE: eng.requests++; eng.writes++; eng.write_px += (uint64_t)q->rect.width * q->rect.height; return 0;
    default: eng.requests++; eng.cursor++; return 0;
    }
}
static int present(int display, int surface, const struct ciuki_rect *r)
{
    (void)display; (void)surface;
    eng.requests++; eng.presents++; eng.lfb_bytes += (uint64_t)r->width * r->height * 4;
    return 0;
}
static int display_info(int display, struct ciuki_framebuffer_info *out)
{
    (void)display;
    *out = (struct ciuki_framebuffer_info){.size = sizeof(*out), .width = W, .height = H, .bpp = 32,
        .generation = dk ? dk->accel_generation : 1};
    return 0;
}

static size_t surface_bytes(unsigned w, unsigned h) { return ((size_t)w * h * 4 + 4095) & ~(size_t)4095; }
/* Unit mode: idle turns must not read any client surface (fx-t23desk). */
static void surfaces_protect(struct desktop *d, int prot)
{
    for (int i = 0; i < 3; i++) {
        struct desk_client *c = &d->clients[i];
        assert(!mprotect((void *)c->pixels, surface_bytes(c->info.width, c->info.height), prot));
    }
}
static const uint32_t *icon(const char *name, unsigned size) { return du_icon_argb(du_icon_name(name), size); }

static void setup(struct desktop *d, const char *portrait, const char *store, const char *theme)
{
    fake_reset();
    static struct desk_ops ops; ops = fake_ops; ops.present = present;
    desk_init(d, &ops, W, H);
    dk = d;
    d->display = 7; d->time_ns = fake_time; d->now_ns = clock_ns;
    uint32_t *p = malloc(DESK_PORTRAIT_SIZE * DESK_PORTRAIT_SIZE * 4); assert(p);
    FILE *f = fopen(portrait, "rb");
    assert(f && fread(p, 4, DESK_PORTRAIT_SIZE * DESK_PORTRAIT_SIZE, f) == DESK_PORTRAIT_SIZE * DESK_PORTRAIT_SIZE && !fclose(f));
    d->portrait = p; d->icon = icon;
    assert(!du_icon_paths(store, portrait));
    d->pixels = calloc(W * H, 4); assert(d->pixels);
    desk_shell_enable(d);
    snprintf(d->sh.cfg.theme, sizeof(d->sh.cfg.theme), "%s", theme);
    strcpy(d->sh.cfg.wallpaper, "ciuki");
    desk_shell_apply(d); assert(!desk_shell_wallpaper_update(d));
    d->realtime_second = 1791894896;
    static const char *const titles[] = {"Files", "WordPad", "Pannello di controllo"};
    static const int geometry[][4] = {{120, 90, 760, 520}, {420, 300, 460, 320}, {60, 380, 400, 250}};
    for (int i = 0; i < 3; i++) {
        struct desk_client *c = &d->clients[i];
        unsigned w = geometry[i][2], h = geometry[i][3];
        uint32_t *px = mmap(NULL, surface_bytes(w, h), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        assert(px != MAP_FAILED);
        /* A UI-like surface: white list rows, grey separators, dark text runs. */
        for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
            uint32_t v = 0xffffff;
            if (y % 18 == 0) v = 0xc0c0c0;
            else if (y % 18 > 4 && y % 18 < 13 && x % 9 < 6 && (x / 9 + y / 18) % 7 < 5) v = 0x101010 + (x & 7);
            px[y * w + x] = 0xff000000u | v;
        }
        c->pixels = px; c->info.width = w; c->info.height = h;
        c->window = 1; c->window_id = i + 1; c->order = i + 1; c->resizable = 1;
        c->frame = desk_frame(w, h, geometry[i][0], geometry[i][1]);
        c->program = i == 0 ? DESK_APP_FILES : 0;
        strcpy(c->title, titles[i]);
    }
    d->order = 3;
    d->display_info = display_info;
    d->accel = engine;
    if (queued_mode) { d->commands=command_info; d->batch=engine_batch; d->fence=engine_fence; }
    desk_accel_reset(d, 1);
    d->mouse_x = 600; d->mouse_y = 700;
    desk_damage_add(&d->damage, screen, W, H);
    assert(!desk_redraw(d));
    assert(d->hw_cursor && d->accel_caps == 3 && d->vram_first == 768 && d->vram_end == 2048);
}

/* Drive the main loop, including frames that finish pending composition,
 * before using its otherwise-idle turns for offscreen-cache maintenance. */
struct turns { uint64_t cycles, max_cycles, turns, check_px, write_px; };
static void idle_turns(struct desktop *d, unsigned ms, struct turns *t)
{
    for (unsigned k = 0; k < ms; k++) {
        clock_ns += 1000000ull; d->now_ns = clock_ns;
        uint64_t before_px = d->stats.cache_check_px, before_write = eng.write_px, start = ticks();
        desk_animation_tick(d);
        if (desk_frame_due(d, d->now_ns)) assert(!desk_redraw(d));
        else if (!d->damage.count && !d->move_damage.count && !d->present_damage.count)
            (void)desk_accel_cache_step(d, d->now_ns);
        uint64_t spent = ticks() - start;
        if (t) {
            t->cycles += spent; t->turns++;
            if (spent > t->max_cycles) t->max_cycles = spent;
            t->check_px += d->stats.cache_check_px - before_px;
            t->write_px += eng.write_px - before_write;
        }
    }
}

struct sample { uint64_t frames, cycles, max_cycles, scene_px, compare_px, requests, lfb_bytes, engine_px, fills, copies, presents; };
static void frame(struct desktop *d, struct sample *s)
{
    clock_ns += DESK_FRAME_NS; d->now_ns = clock_ns;
    uint64_t requests = eng.requests, lfb = eng.lfb_bytes, engine_px = eng.engine_px;
    uint64_t fills = eng.fills, copies = eng.copies, presents = eng.presents;
    uint64_t start = ticks();
    int e = desk_redraw(d);
    uint64_t spent = ticks() - start;
    assert(!e);
    s->frames++; s->cycles += spent; if (spent > s->max_cycles) s->max_cycles = spent;
    s->scene_px += d->frame_stats.scene_px; s->compare_px += d->frame_stats.compare_px;
    s->requests += eng.requests - requests; s->lfb_bytes += eng.lfb_bytes - lfb; s->engine_px += eng.engine_px - engine_px;
    s->fills += eng.fills - fills; s->copies += eng.copies - copies; s->presents += eng.presents - presents;
}
/* Integer arithmetic only: the benchmark build uses -mno-sse (no x86-64 FP
 * argument passing). T23 model in nanoseconds: 85 per composed pixel,
 * 100000 per request, 1000/45 per LFB byte, 40 per compared pixel
 * (16 bytes at 400 MB/s). */
static uint64_t t23_ns(const struct sample *s)
{
    return s->scene_px * 85u + s->requests * 100000u + s->lfb_bytes * 1000u / 45u + s->compare_px * 40u;
}
static void report(const char *theme, const char *name, const struct sample *s)
{
    uint64_t n = s->frames ? s->frames : 1;
    uint64_t model = t23_ns(s) / n;
    printf("INTERACT mode=%s theme=%s scenario=%s frames=%llu host_cycles_per_frame=%llu host_max_cycles=%llu "
           "scene_px_per_frame=%llu compare_px_per_frame=%llu requests_per_frame=%llu.%llu lfb_bytes_per_frame=%llu "
           "engine_px_per_frame=%llu fills=%llu copies=%llu cpu_presents=%llu t23_model_ms_per_frame=%llu.%02llu\n",
           queued_mode ? "queued" : "synchronous", theme, name, (unsigned long long)s->frames, (unsigned long long)(s->cycles / n), (unsigned long long)s->max_cycles,
           (unsigned long long)(s->scene_px / n), (unsigned long long)(s->compare_px / n),
           (unsigned long long)(s->requests / n), (unsigned long long)(s->requests * 10 / n % 10),
           (unsigned long long)(s->lfb_bytes / n), (unsigned long long)(s->engine_px / n),
           (unsigned long long)s->fills, (unsigned long long)s->copies, (unsigned long long)s->presents,
           (unsigned long long)(model / 1000000u), (unsigned long long)(model / 10000u % 100u));
}
static void report_turns(const char *theme, const char *name, const struct turns *t)
{
    /* Trial-machine model of the worst case: every compared/converted pixel
     * costs 16 bytes of memory traffic at 400 MB/s (40 ns). */
    uint64_t model = t->check_px * 40u;
    printf("IDLE theme=%s scenario=%s turns=%llu host_cycles=%llu host_max_turn_cycles=%llu check_px=%llu "
           "upload_px=%llu t23_model_check_ms=%llu.%02llu\n",
           theme, name, (unsigned long long)t->turns, (unsigned long long)t->cycles,
           (unsigned long long)t->max_cycles, (unsigned long long)t->check_px, (unsigned long long)t->write_px,
           (unsigned long long)(model / 1000000u), (unsigned long long)(model / 10000u % 100u));
}

/* fx-integfix11: every caller passes pixel offsets (destinations, 6/3 drag steps, 22-pixel menu rows);
 * unscaled MouseKeys motion, since fx-mouseaccel scales relative hardware counts. */
static void motion(struct desktop *d, int dx, int dy)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_MOTION, .source = DESK_ACCESS_SOURCE, .value = dx, .value2 = dy};
    desk_input(d, &e);
}
static void button(struct desktop *d, int down)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_BUTTON, .code = CIUKI_BUTTON_LEFT, .value = down};
    desk_input(d, &e);
}

int main(int argc, char **argv)
{
    assert(argc == 4 || argc == 5);
    int check = argc == 5 && !strcmp(argv[4], "check");
    const char *theme = argv[3];
    queued_mode=getenv("CIUKI_BENCH_QUEUED")!=NULL;
    struct desktop *d = calloc(1, sizeof(*d)); assert(d);
    setup(d, argv[1], argv[2], theme);

    /* Warm: let the background and both window caches upload, as after a
     * few seconds of an idle desktop. */
    struct turns warm = {0};
    idle_turns(d, 4000, &warm);
    assert(d->vram[0].valid);

    /* 1. Steady idle: nothing changes for 5 s. Cache maintenance must not
     * keep re-reading every cached window (fx-t23desk). */
    struct turns idle = {0};
    if (check) surfaces_protect(d, PROT_NONE);
    idle_turns(d, 5000, &idle);
    if (check) surfaces_protect(d, PROT_READ | PROT_WRITE);
    report_turns(theme, "idle-5s", &idle);
    if (check) assert(idle.check_px == 0);

    /* 2. Window drag: grab Files by its caption, 40 frames of (+6,+3). */
    struct desk_client *files = &d->clients[0];
    desk_focus(d, 0);
    motion(d, files->frame.x + 200 - d->mouse_x, files->frame.y + 8 - d->mouse_y);
    struct sample s = {0};
    frame(d, &s);
    button(d, 1); frame(d, &s);
    assert(d->drag == 0);
    struct sample drag = {0};
    struct turns drag_idle = {0};
    for (int k = 0; k < 40; k++) {
        motion(d, 6, 3);
        frame(d, &drag);
        idle_turns(d, 16, &drag_idle);
    }
    button(d, 0); frame(d, &s);
    char line[512];
    int n = desk_interaction_line(d, line, sizeof(line));
    if (n) printf("RECORD theme=%s %s", theme, line);
    if (check) assert(n && strstr(line, "interact kind=drag frames=4") && !desk_interaction_line(d, line, sizeof(line)));
    report(theme, "window-drag-760x520", &drag);
    report_turns(theme, "between-drag-frames", &drag_idle);

    /* 3. Start menu: open, hover down eight items, close. */
    struct sample menu = {0};
    motion(d, DESK_START_X + 10 - d->mouse_x, DESK_START_Y + 10 - d->mouse_y);
    frame(d, &s);
    desk_menu_open(d, SH_MENU_START, DESK_START_X, DESK_TOPBAR);
    frame(d, &menu);
    struct desk_box mb = d->sh.menus[0].box;
    motion(d, mb.x + 30 - d->mouse_x, mb.y + 12 - d->mouse_y); frame(d, &menu);
    for (int k = 0; k < 8; k++) { motion(d, 0, 22); frame(d, &menu); }
    desk_menu_close(d); frame(d, &menu);
    n = desk_interaction_line(d, line, sizeof(line));
    if (n) printf("RECORD theme=%s %s", theme, line);
    if (check) assert(n && strstr(line, "interact kind=menu frames=10 "));
    report(theme, "start-menu-open-hover-close", &menu);

    /* 4. A caret blinking in WordPad: 2x16 px client damage per frame. */
    struct desk_client *pad = &d->clients[1];
    desk_focus(d, 1);
    motion(d, 900 - d->mouse_x, 740 - d->mouse_y); frame(d, &s);
    idle_turns(d, 1200, NULL);
    struct sample caret = {0};
    struct turns caret_idle = {0};
    for (int k = 0; k < 20; k++) {
        uint32_t *px = (uint32_t *)pad->pixels;
        for (unsigned y = 40; y < 56; y++) for (unsigned x = 100; x < 102; x++)
            px[y * pad->info.width + x] = k & 1 ? 0xff000000u : 0xffffffffu;
        struct desk_box content = desk_content(pad);
        desk_client_damage(d, 1, (struct desk_box){content.x + 100, content.y + 40, 2, 16});
        frame(d, &caret);
        idle_turns(d, 500, &caret_idle);
    }
    report(theme, "caret-blink-2x16", &caret);
    report_turns(theme, "between-caret-frames", &caret_idle);
    if (check) {
        /* Twenty 32-pixel changes: the cache refresh is bounded by the
         * changed rows, not by the window (460x320). */
        assert(caret_idle.check_px <= 20u * 16u * pad->info.width);
    }

    desk_render_release(d);
    for (int i = 0; i < 3; i++)
        munmap((void *)d->clients[i].pixels, surface_bytes(d->clients[i].info.width, d->clients[i].info.height));
    free((void *)d->portrait); free(d->pixels);
    free(d->sh.wall); free(d->sh.background); sh_icons_free(d); free(d->sh.autoplay.workspace); free(d);   /* fx-redsd: icon strings and the AutoPlay workspace */
    puts("PASS interaction benchmark");
    return 0;
}

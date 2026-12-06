/* fx-deskopen: opening, showing and closing windows in order (docs/design/window-animations.md
 * section 9), through the production desktop (client.c, compositor.c, shell.c) and the fake display.
 * The screen is followed frame by frame from the rectangles each frame presents (the CPU present
 * copies the RAM frame there), and every frame is checked:
 *   - a launched window is not on the screen before its first DAMAGE;
 *   - from its first DAMAGE to the end of its zoom the screen keeps what it showed (only the bands
 *     change), and the first frame that shows any of the window shows all of it, complete;
 *   - a launch zoom from the click takes the window over when its first frame comes during it, and a
 *     window whose first frame comes after it appears at once, with no second zoom;
 *   - About (a built-in window) the same; a close keeps the whole window until it goes in one frame;
 *   - a program that draws nothing for DESK_OPEN_PLACEHOLDER_NS shows its complete placeholder;
 *   - with animations off the window appears complete in the frame after its first DAMAGE.
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct desktop d;
static uint32_t *screen;     /* what the fake display shows */
static unsigned W = 800, H = 600;
#define COLOUR 0x2266aau     /* every test window's client pixels */

static void request(struct ciuki_message *m, unsigned op, unsigned n) { desk_message(m, op, n); m->sender_pid = 42; }
static void setup(void)
{
    fake_reset(); assert(!desk_ignore_sigpipe()); desk_init(&d, &fake_ops, W, H);
    d.pixels = calloc((size_t)W * H, 4); screen = calloc((size_t)W * H, 4); assert(d.pixels && screen);
    desk_shell_enable(&d);
    d.now_ns = 5000000000ull;
    d.mouse_x = (int)W - 8; d.mouse_y = 8;   /* the software pointer away from the windows under test */
}
static void cleanup(void)
{
    for (int i = 0; i < DESK_CLIENTS; i++) desk_drop_client(&d, i);
    desk_render_release(&d); free(d.pixels); d.pixels = NULL; free(screen); screen = NULL; free(d.sh.wall); d.sh.wall = NULL;
    sh_icons_free(&d); free(d.sh.autoplay.workspace); d.sh.autoplay.workspace = NULL;   /* fx-redsd */
    assert(!fake_live());
}
/* One frame if one is due; the presented rectangles reach the screen. */
static int frame(void)
{
    if (!desk_frame_due(&d, d.now_ns)) return 0;
    fake_presents = 0;
    assert(!desk_redraw(&d));
    unsigned n = fake_presents < 64 ? fake_presents : 64;
    assert(fake_presents <= 64);
    for (unsigned k = 0; k < n; k++) {
        const struct ciuki_rect *r = &fake_rects[k];
        for (uint32_t y = 0; y < r->height; y++)
            memcpy(screen + (size_t)(r->dst_y + (int)y) * W + (size_t)r->dst_x, d.pixels + (size_t)(r->dst_y + (int)y) * W + (size_t)r->dst_x, r->width * 4u);
    }
    return 1;
}
/* A refresh of the desktop loop: the animation's clock, then a frame. */
static int turn(void) { d.now_ns += DESK_FRAME_NS; desk_animation_tick(&d); return frame(); }
static void settle(void) { for (unsigned k = 0; k < 60; k++) turn(); }
static uint64_t count_colour(struct desk_box b, uint32_t colour)
{
    uint64_t n = 0;
    for (int y = b.y; y < b.y + b.h; y++) for (int x = b.x; x < b.x + b.w; x++)
        if ((screen[(size_t)y * W + (size_t)x] & 0xffffffu) == colour) n++;
    return n;
}
/* fx-animfluid round 2: inside the window image drawn now. */
static int in_sprite(int x, int y)
{
    struct desk_box r = d.animation.sprite.shown;
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}
/* The screen inside b equals `was` there, except where the window's image is drawn now. */
static int box_kept(struct desk_box b, const uint32_t *was)
{
    for (int y = b.y; y < b.y + b.h; y++) {
        for (int x = b.x; x < b.x + b.w; x++) {
            if (in_sprite(x, y)) continue;
            if (x >= d.mouse_x - 40 && x <= d.mouse_x + 40 && y >= d.mouse_y - 40 && y <= d.mouse_y + 40) continue;   /* the pointer's own pixels */
            if (screen[(size_t)y * W + (size_t)x] == was[(size_t)y * W + (size_t)x]) continue;
            if (getenv("DESKOPEN_DEBUG")) {
                fprintf(stderr, "kept: differs at %d,%d screen=%06x was=%06x mouse=%d,%d\n", x, y, screen[(size_t)y * W + (size_t)x] & 0xffffffu,
                        was[(size_t)y * W + (size_t)x] & 0xffffffu, d.mouse_x, d.mouse_y);
            }
            return 0;
        }
    }
    return 1;
}
/* The screen inside b is the settled scene (an oracle composition). */
static int box_complete(struct desk_box b)
{
    uint32_t *want = calloc((size_t)W * H, 4); assert(want);
    struct desktop *o = malloc(sizeof(d)); assert(o); *o = d; o->pixels = want;
    desk_composite(o, (struct desk_box){0, 0, (int)W, (int)H});
    int ok = 1;
    for (int y = b.y; y < b.y + b.h && ok; y++) for (int x = b.x; x < b.x + b.w; x++)
        if ((x < d.mouse_x - 40 || x > d.mouse_x + 40 || y < d.mouse_y - 40 || y > d.mouse_y + 40) &&   /* the pointer is not the scene's */
            (want[(size_t)y * W + (size_t)x] & 0xffffffu) != (screen[(size_t)y * W + (size_t)x] & 0xffffffu)) {
            if (getenv("DESKOPEN_DEBUG")) fprintf(stderr, "differs at %d,%d screen=%06x scene=%06x ram=%06x (box %d,%d %dx%d)\n", x, y,
                screen[(size_t)y * W + (size_t)x] & 0xffffffu, want[(size_t)y * W + (size_t)x] & 0xffffffu, d.pixels[(size_t)y * W + (size_t)x] & 0xffffffu, b.x, b.y, b.w, b.h);
            ok = 0; break;
        }
    free(o); free(want);
    return ok;
}
/* A launched graphical program's slot (desktop.c launch_bind: awaiting its first frame). */
static int launched_slot(int channel)
{
    fake_channel(channel); int i = desk_add_client(&d, channel); assert(i >= 0);
    struct desk_client *c = &d.clients[i];
    c->awaiting_frame = 1; c->launched_ns = c->launch_input_ns = d.now_ns;
    struct ciuki_message m; request(&m, DESK_HELLO, 4); m.sender_pid = 42 + i; desk_receive(&d, i, &m);
    return i;
}
static void create(int i, int surface, unsigned w, unsigned h)
{
    struct ciuki_message m;
    fake_surface(surface, w, h, COLOUR);
    request(&m, DESK_CREATE_WINDOW, 20); m.sender_pid = 42 + i; m.fd_count = 1; m.fds[0] = surface;
    desk_put32(m.data + 4, w); desk_put32(m.data + 8, h); desk_put32(m.data + 12, 4); memcpy(m.data + 16, "Open", 4);
    desk_receive(&d, i, &m); assert(d.clients[i].window);
}
static void damage(int i)
{
    struct ciuki_message m; request(&m, DESK_DAMAGE, 20); m.sender_pid = 42 + i;
    desk_put32(m.data + 4, 0); desk_put32(m.data + 8, 0);
    desk_put32(m.data + 12, d.clients[i].info.width); desk_put32(m.data + 16, d.clients[i].info.height);
    desk_receive(&d, i, &m);
}
/* A cold snapshot/hold upload consumes time before the motion is ready.
 * Keep the loop's timestamp old, as the real IPC/input turn does. */
static uint64_t prepare_begin;
static uint64_t preparation_clock(void)
{ return prepare_begin+(d.animation.hold.active ? 72000000ull : 0); }
static void playback_after_preparation(void)
{
    setup(); settle();
    int i=launched_slot(10); create(i,11,400,300);
    prepare_begin=d.now_ns; d.time_ns=preparation_clock;
    damage(i);
    assert(d.animation.active && d.animation.stats.prep_ns==72000000ull);
    assert(d.animation.started==prepare_begin+72000000ull);
    /* The first present and all playback time still lie ahead. */
    d.now_ns=d.animation.started;
    d.time_ns=NULL;
    unsigned frames=0;
    while (d.animation.active || d.animation.hold.active) { frames+=(unsigned)turn(); assert(frames<50); }
    assert(frames>=11);
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H}));
    cleanup();
    puts("PASS fx-u13anim preparation does not consume playback frames");
}
static void preparation_liveness(void)
{
    setup(); settle();
    int i=launched_slot(10); create(i,11,400,300); damage(i);
    assert(d.animation.hold.preparing==1);
    /* A producer keeps invalidating the prepared scene. At the existing
     * motion+extension bound the decoration ends and exact content wins. */
    d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1;
    desk_animation_tick(&d);
    assert(!d.animation.active && !d.animation.hold.preparing);
    unsigned frames=0;
    while (d.animation.hold.active) { (void)turn(); assert(++frames<4); }
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H}));
    cleanup();
    puts("PASS fx-u13anim preparation liveness: exact scene after invalidation bound");
}
/* A charged clock forces preparation across real compositor slices. */
static uint64_t sliced_clock(void)
{ return d.now_ns+d.frame_stats.scene_px*100u+d.frame_stats.copy_bytes*2u; }
static void completion_slices(void)
{
    setup(); settle();
    int i=launched_slot(10); create(i,11,760,520);
    memset(&d.frame_stats,0,sizeof(d.frame_stats));
    d.time_ns=sliced_clock;
    damage(i);
    /* A real subsequent DAMAGE invalidates the prefilled opening image. */
    damage(i);
    /* Exercise the production preparation liveness escape with all of
     * the first paint still dirty, instead of calling an explicit finish. */
    d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1;
    desk_animation_tick(&d);
    /* Its dirty held scene also reaches the ordinary end-extension bound. */
    d.now_ns+=DESK_ANIM_EXTEND_NS+1;
    desk_animation_tick(&d);
    assert(!d.animation.active && d.animation.hold.active && d.animation.hold.todo.count);
    unsigned frames=0; uint64_t maximum=0, staged=0;
    char line[768];
    while (d.animation.hold.active) {
        memset(&d.frame_stats,0,sizeof(d.frame_stats));
        d.now_ns+=DESK_FRAME_NS;
        assert(frame()); frames++;
        uint64_t cost=sliced_clock()-d.now_ns;
        if (cost>maximum) maximum=cost;
        staged+=d.frame_stats.scene_px;
        if (d.animation.hold.active) {
            assert(d.animation.hold.frame_stage_ns==0); /* consumed by frame accounting */
            assert(!desk_animation_line(&d,line,sizeof(line)));
        }
        if (cost>=DESK_FRAME_NS)
            fprintf(stderr,"completion frame=%u work_us=%llu scene_px=%llu\n",frames,
                (unsigned long long)(cost/1000u),(unsigned long long)d.frame_stats.scene_px);
        assert(cost<DESK_FRAME_NS && frames<100);
    }
    assert(frames>2 && staged>=760u*520u);
    assert(d.animation.stats.stage_ns>0 && d.animation.stats.stage_max_ns>0);
    assert(d.animation.stats.held_frames>=frames-1);
    assert(desk_animation_line(&d,line,sizeof(line))>0);
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H}));
    d.time_ns=NULL;
    cleanup();
    printf("PASS fx-animhw2 completion slices: 760x520 late first paint, frames=%u max_us=%llu, exact final scene\n",
           frames,(unsigned long long)(maximum/1000u));
}
/* The regressions of rounds 4-6 use state the lane's frozen parent does
 * not have (test_animhw2.py test_completion_parent_control compiles this
 * file against it with -DDESKOPEN_PARENT). */
#ifndef DESKOPEN_PARENT
/* Round 4: a completed open must survive the 600-redraw probe even
 * when unrelated repaint consumes every estimated completion budget. */
static void completion_starvation(void)
{
    for (unsigned repeat=0;repeat<2;repeat++) {
        setup(); settle();
        int i=launched_slot(10); create(i,11,400,300);
        memset(&d.frame_stats,0,sizeof(d.frame_stats)); d.time_ns=sliced_clock;
        damage(i); damage(i);
        d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+2*DESK_ANIM_EXTEND_NS+1;
        desk_animation_tick(&d);
        d.now_ns+=DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
        assert(!d.animation.active && d.animation.hold.active && d.animation.hold.todo.count);
        assert(!d.workload_trace);
        unsigned committed=0; uint64_t maximum=0;
        for (unsigned k=0;k<600;k++) {
            memset(&d.frame_stats,0,sizeof(d.frame_stats));
            /* A measured 300 ns/pixel composition rate makes this unrelated
             * bottom strip alone exceed the refresh's staging allowance. */
            if (d.animation.hold.active) {
                d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=10000;
            }
            if (repeat && d.animation.hold.active) damage(i); /* keep repainting already released rows too */
            desk_damage_add(&d.damage,(struct desk_box){0,450,(int)W,100},W,H);
            d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(frame());
            uint64_t cost=sliced_clock()-d.now_ns; if (cost>maximum) maximum=cost;
            assert(cost<DESK_FRAME_NS && !d.frame_stats.dropped);
            if (!d.animation.hold.active && !committed) committed=k+1;
        }
        assert(committed && committed<=17 && !d.animation.hold.active);
        assert(box_complete((struct desk_box){0,0,(int)W,(int)H}));
        d.time_ns=NULL; cleanup();
        printf("PASS fx-animhw2 completion starvation: 600 redraws, repaint=%u commit=%u max_us=%llu, exact final scene, trace off\n",repeat,committed,(unsigned long long)(maximum/1000u));
    }
}
/* Round 6: exercise both liveness and interruption through production paths. */
static uint64_t completion_pixel_ns=100;
static uint64_t completion_clock(void)
{ return d.now_ns+d.frame_stats.scene_px*completion_pixel_ns+d.frame_stats.copy_bytes*2u; }
static void completion_round6(int moving)
{
    W=1280; H=1024; setup(); settle();
    int i=launched_slot(10); create(i,11,400,300); damage(i); settle();
    int target=i;
    if (moving) {
        desk_move(&d,i,40,60); settle();
        target=launched_slot(12); create(target,13,300,200); damage(target); settle();
        desk_move(&d,target,600,60); desk_focus(&d,i); settle();
    }
    struct desk_box held={8,40,1264,moving ? 400 : 32};
    assert(desk_hold_begin(&d,held,1));
    d.animation.active=0; d.animation.client=target;
    d.time_ns=completion_clock; completion_pixel_ns=moving ? 100 : 4000;
    if (moving==2) {
        desk_animation_finish(&d); /* cancellation before the first completion redraw */
        assert(d.animation.hold.active && !d.animation.hold.finishing);
    }
    unsigned frames=0; uint64_t maximum=0;
    while (d.animation.hold.active) {
        if (moving && frames==1) {
            desk_move(&d,i,80,120);
            if (!d.copy_pending) fprintf(stderr,"copy refused: valid=%d pd=%u damage=%u power=%d outline=%d order=%llu visible=%d frame=%d,%d\n",d.frame_valid,d.present_damage.count,d.damage.count,d.power.state,d.geometry_outline,(unsigned long long)d.clients[i].order,desk_scene_visible(&d,&d.clients[i]),d.clients[i].frame.x,d.clients[i].frame.y);
            assert(d.copy_pending);
        }
        if (moving && frames==2) { desk_focus(&d,target); desk_animation_finish(&d); }
        if (moving && frames==3) assert(!desk_hold_begin(&d,held,1));
        if (!moving) desk_damage_add(&d.damage,held,W,H); /* repeated late damage cannot restart a partial row */
        uint64_t before=d.animation.hold.staged_px;
        d.animation.hold.stage_ns=moving ? 3000000 : 40000000;
        d.animation.hold.rate_px=10000;
        memset(&d.frame_stats,0,sizeof(d.frame_stats));
        d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(frame()); frames++;
        uint64_t cost=completion_clock()-d.now_ns;
        if (cost>maximum) maximum=cost;
        assert(cost<DESK_FRAME_NS && !d.frame_stats.dropped);
        if (d.animation.hold.active) assert(d.animation.hold.staged_px>before);
        assert(frames<600);
    }
    d.time_ns=NULL; settle();
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H})); cleanup(); W=800; H=600;
    printf("PASS Round 6 completion %s: frames=%u max_us=%llu progress every redraw, no drops, exact scene\n",
        moving==2 ? "finish before first redraw" : moving ? "drag/focus/finish" : "1280x1024 4us/pixel",frames,(unsigned long long)(maximum/1000u));
}
/* Round 6 (continued): the invariant's remaining corners, each through the
 * production redraw. DESKOPEN_ONLY=round6-<name> runs one for the frozen
 * parent comparison. */
static uint64_t completion_late_ns, completion_step_ns;
static unsigned completion_clock_calls;
static uint64_t completion_late_clock(void)
{
    unsigned calls=completion_clock_calls++;
    return completion_clock()+(calls ? completion_late_ns : 0)+calls*completion_step_ns;
}
static uint64_t completion_work(void)
{ return d.frame_stats.scene_px*completion_pixel_ns+d.frame_stats.copy_bytes*2u; }
static void completion_frame(uint64_t *maximum)
{
    memset(&d.frame_stats,0,sizeof(d.frame_stats)); completion_clock_calls=0;
    d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(frame());
    uint64_t cost=completion_work();
    if (cost>*maximum) *maximum=cost;
    if (cost>=DESK_FRAME_NS) fprintf(stderr,"round6 frame work_us=%llu scene_px=%llu\n",
        (unsigned long long)(cost/1000u),(unsigned long long)d.frame_stats.scene_px);
    /* A clock that jumps at every reading reports its own lateness. */
    assert(cost<DESK_FRAME_NS && (completion_step_ns || !d.frame_stats.dropped));
}
static void completion_scene(void)
{
    W=1280; H=1024; setup(); settle();
    int i=launched_slot(10); create(i,11,400,300); damage(i); settle();
    d.animation.client=i;
}
static void completion_done(const char *name, unsigned frames, uint64_t maximum)
{
    d.time_ns=NULL; settle();
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H})); cleanup(); W=800; H=600;
    printf("PASS Round 6 completion %s: frames=%u max_us=%llu, bounded every redraw, exact scene\n",
        name,frames,(unsigned long long)(maximum/1000u));
}
/* A frame that reaches completion with its budget already spent (the
 * clock is 14 ms past the frame's start) still stages a unit. */
static void completion_round6_late(void)
{
    /* Second pass: the thread is preempted between every two readings
     * (2 ms each), so any deadline taken has passed when it is checked. */
    for (unsigned preempted=0;preempted<2;preempted++) {
        completion_scene();
        struct desk_box held={8,40,1264,8};
        assert(desk_hold_begin(&d,held,1)); d.animation.active=0;
        completion_pixel_ns=4000; completion_late_ns=preempted ? 0 : 14000000;
        completion_step_ns=preempted ? 2000000 : 0; d.time_ns=completion_late_clock;
        unsigned frames=0; uint64_t maximum=0;
        while (d.animation.hold.active) {
            uint64_t before=d.animation.hold.staged_px;
            d.animation.hold.stage_ns=40000000; d.animation.hold.rate_px=10000;
            completion_frame(&maximum); frames++;
            if (d.animation.hold.active) assert(d.animation.hold.staged_px>before);
            assert(frames<600);
        }
        completion_late_ns=completion_step_ns=0;
        completion_done(preempted ? "preempted between clock readings, 4us/pixel" : "late frame, 4us/pixel",frames,maximum);
    }
}
/* The repaint kept back outside the hold: a full-width strip at 4 us a
 * pixel has no row that fits a refresh; it must still shrink every redraw. */
static void completion_round6_outside(void)
{
    completion_scene();
    struct desk_box held={8,40,1264,4}, strip={0,700,1280,3};
    assert(desk_hold_begin(&d,held,1)); d.animation.active=0;
    /* 6 ms of the frame are gone when completion runs: 875 pixels fit. */
    completion_pixel_ns=4000; completion_late_ns=6000000; d.time_ns=completion_late_clock;
    unsigned frames=0, idle=0; uint64_t maximum=0, painted=0;
    desk_damage_add(&d.damage,strip,W,H);
    while (d.animation.hold.active || d.damage.count || d.completion_slicing) {
        if (d.animation.hold.active) { d.animation.hold.stage_ns=40000000; d.animation.hold.rate_px=10000; }
        /* Round 7: the user is at the machine, so the three-row strip is
         * composed at the display rate (desk_small_damage). Without this
         * the lane's parent stopped at the 30 fps cap of small idle damage
         * (completion_frame's frame-due check) before the progress check
         * below ever ran; with it the parent fails there: redraws without
         * a pixel composed. */
        d.last_input_ns=d.now_ns+DESK_FRAME_NS;
        completion_frame(&maximum); frames++;
        painted+=d.frame_stats.scene_px;
        idle=d.frame_stats.scene_px ? 0 : idle+1;
        assert(idle<2);   /* never a redraw without progress */
        assert(frames<600);
    }
    assert(painted>=(uint64_t)strip.w*strip.h);
    completion_late_ns=0; completion_done("outside repaint, 4us/pixel",frames,maximum);
}
/* Another motion replaces a running one (client.c desk_animation_start
 * calls desk_hold_commit with the motion still active): the abandoned
 * 1264x900 box is 113 ms of composition at 100 ns a pixel. */
static void completion_round6_replace(void)
{
    completion_scene();
    struct desk_box held={8,40,1264,900};
    assert(desk_hold_begin(&d,held,1)); d.animation.active=1;
    completion_pixel_ns=100; d.time_ns=completion_clock;
    d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
    desk_hold_commit(&d); d.animation.active=0;
    assert(!d.animation.hold.active && d.damage.count);
    unsigned frames=0; uint64_t maximum=0;
    while (d.damage.count || d.completion_slicing) { completion_frame(&maximum); frames++; assert(frames<600); }
    assert(frames>4);
    completion_done("replaced motion",frames,maximum);
}
/* A motion without a hold starts before completion's first redraw
 * (client.c desk_animation_start: desk_hold_commit, then the new motion).
 * The pending hold stays completion's: sliced, never that motion's hold. */
static void completion_round6_newmotion(void)
{
    completion_scene();
    struct desk_box held={8,40,1264,900};
    assert(desk_hold_begin(&d,held,1)); d.animation.active=0;
    completion_pixel_ns=100; d.time_ns=completion_clock;
    desk_hold_commit(&d);
    assert(d.animation.hold.active && !desk_hold_begin(&d,held,0));
    d.animation.active=1;   /* the newer motion, running without a hold */
    unsigned frames=0; uint64_t maximum=0;
    while (d.animation.hold.active) {
        uint64_t before=d.animation.hold.staged_px;
        d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
        completion_frame(&maximum); frames++;
        if (d.animation.hold.active) assert(d.animation.hold.staged_px>before);
        assert(d.animation.active && frames<600);
    }
    d.animation.active=0;
    assert(frames>4);
    completion_done("new motion before the first redraw",frames,maximum);
}
/* A prepared close (desk_hold_close_prepared: an image hold without a
 * revealed region) whose scene was damaged before its commit, while a
 * window keeps painting behind it. */
static void completion_round6_prepared(void)
{
    completion_scene();
    /* 300 rows: 38 ms of staging at 100 ns a pixel; its prepared commit
     * (one present of the staged box) fits a refresh in this cost model. */
    struct desk_box held={8,40,1264,300};
    assert(desk_hold_begin(&d,held,0)); d.animation.active=0;
    d.animation.hold.sprite=1; d.animation.hold.rows_commit=1;
    assert(!d.animation.hold.revealed && d.animation.hold.todo.count);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    unsigned frames=0; uint64_t maximum=0;
    while (d.animation.hold.active) {
        d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
        desk_damage_add(&d.damage,held,W,H);   /* sustained repaint inside the box */
        completion_frame(&maximum); frames++; assert(frames<600);
    }
    assert(frames==1);   /* committed in its frame; the unstaged rest follows as budgeted damage */
    while (d.damage.count || d.completion_slicing) { completion_frame(&maximum); frames++; assert(frames<1200); }
    assert(frames>4);
    completion_done("prepared close with late damage",frames,maximum);
}
/* Round 7 (fourth ship review): the reviewer's production-path scenarios.
 * DESKOPEN_ONLY=round7-<name> runs one against the frozen Round 6 source. */
static uint64_t round7_frame(void)
{
    memset(&d.frame_stats,0,sizeof(d.frame_stats));
    d.now_ns+=DESK_FRAME_NS; desk_animation_tick(&d); d.next_frame_ns=d.now_ns;
    return frame() ? completion_work() : 0;   /* (a refresh with nothing to draw costs nothing) */
}
/* P1-1: a window is minimised while another, not overlapping it, is in its
 * open zoom (client.c animation_start_held: the running hold is given up,
 * the minimise begins its own). The open's box, half a million pixels, is
 * 52 ms of composition at 100 ns a pixel: it must not be one frame. */
static void completion_round7_newhold(void)
{
    W=1280; H=1024; setup(); settle();
    int b=launched_slot(12); create(b,13,300,200); damage(b); settle();
    desk_move(&d,b,900,720); settle();
    int a=launched_slot(10); create(a,11,800,600);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(a);
    unsigned frames=0, playing=0; uint64_t maximum=0;
    /* The open zoom itself, undisturbed, until its image is on its way. */
    while (playing<3) {
        uint64_t cost=round7_frame(); frames++;
        if (cost>maximum) maximum=cost;
        if (d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) playing++;
        assert(cost<DESK_FRAME_NS && frames<400);
    }
    struct desk_box open=d.animation.hold.box, in;
    assert((uint64_t)open.w*(uint64_t)open.h>=400000u && !desk_intersect(open,desk_outer(&d.clients[b]),&in));
    desk_minimize(&d,b);
    assert(d.animation.active && d.animation.hold.active);   /* the minimise runs with its own hold */
    assert(d.clients[b].minimized && d.animation.kind==DESK_ANIM_MINIMISE);
    unsigned after=0;
    while (d.animation.active || d.animation.hold.active || d.completion_slicing || d.damage.count) {
        uint64_t cost=round7_frame(); after++;
        if (cost>maximum) maximum=cost;
        if (cost>=DESK_FRAME_NS) fprintf(stderr,"round7 new hold: frame %u after the minimise work_us=%llu scene_px=%llu\n",
            after,(unsigned long long)(cost/1000u),(unsigned long long)d.frame_stats.scene_px);
        assert(cost<DESK_FRAME_NS && after<600);
    }
    d.time_ns=NULL; settle();
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H})); cleanup(); W=800; H=600;
    printf("PASS Round 7 new motion with a hold over an abandoned %dx%d open: frames=%u max_us=%llu, every frame within the refresh, exact scene\n",
        open.w,open.h,after,(unsigned long long)(maximum/1000u));
}
/* P1-2: budgeted repaint belongs to one completion and ends with it.
 * A window is opened with late damage and dragged at once, for 120
 * refreshes. Once its completion is paid the mode is off, and from then on
 * every frame shows the dragged window whole and within the refresh. */
static void completion_round7_drag(void)
{
    W=1280; H=1024; setup(); settle();
    int i=launched_slot(10); create(i,11,640,480);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(i); damage(i);   /* late damage over the prefilled opening image */
    d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
    d.now_ns+=DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
    assert(!d.animation.active && d.animation.hold.active && d.animation.hold.todo.count);
    (void)round7_frame();   /* completion's first redraw */
    assert(d.completion_slicing);
    int x=d.clients[i].frame.x, y=d.clients[i].frame.y;
    unsigned budgeted=0, torn=0, last_budgeted=0, last_torn=0, worst_at=0; uint64_t tail=0, worst=0;
    for (unsigned k=1;k<=120;k++) {
        desk_move(&d,i,x+3*(int)k,y+(int)k);
        uint64_t cost=round7_frame();
        struct desk_box o=desk_outer(&d.clients[i]), shown;
        assert(desk_intersect(o,(struct desk_box){0,0,(int)W,(int)H},&shown));
        if (d.completion_slicing) { budgeted++; last_budgeted=k; }
        if (!box_complete(shown)) { torn++; last_torn=k; }
        if (k>60 && cost>tail) tail=cost;
        if (cost>worst) { worst=cost; worst_at=k; }
    }
    /* Round 8: every refresh of the drag, not only its tail. The rows the
     * open still owes when its hold ends are paid under the budget while
     * the window is dragged over them (the Round 7 source composed them
     * all in the first refresh after the hold: one 35 ms frame). */
    if (last_budgeted>40 || last_torn>40 || tail>=DESK_FRAME_NS || worst>=DESK_FRAME_NS)
        fprintf(stderr,"round7 drag: budgeted=%u/120 (last %u) torn=%u/120 (last %u) tail_us=%llu longest frame %u work_us=%llu\n",
            budgeted,last_budgeted,torn,last_torn,(unsigned long long)(tail/1000u),worst_at,(unsigned long long)(worst/1000u));
    assert(last_budgeted<=40 && last_torn<=40 && tail<DESK_FRAME_NS);
    assert(worst<DESK_FRAME_NS);
    d.time_ns=NULL; settle();
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H})); cleanup(); W=800; H=600;
    printf("PASS Round 7 drag after an open with late damage: budgeted=%u/120 torn=%u/120 (none after refresh %u), max_us=%llu, tail max_us=%llu\n",
        budgeted,torn,last_torn>last_budgeted ? last_torn : last_budgeted,(unsigned long long)(worst/1000u),(unsigned long long)(tail/1000u));
}
/* P1-2: a 640x480 window that repaints every frame (a video, a game in a
 * window) while a debt is open, and for 300 refreshes after. Its repaint
 * alone is longer than a refresh at 100 ns a pixel; that is its own
 * cost. It is never shown in parts, and the debt is paid beside it. */
static void completion_round7_repaint(void)
{
    W=1280; H=1024; setup(); settle();
    int i=launched_slot(10); create(i,11,640,480); damage(i); settle();
    desk_move(&d,i,300,420); settle();
    struct desk_box held={8,40,1264,300}, in;
    assert(!desk_intersect(held,desk_outer(&d.clients[i]),&in));
    d.animation.client=i;
    assert(desk_hold_begin(&d,held,1)); d.animation.active=1;
    completion_pixel_ns=100; d.time_ns=completion_clock;
    d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
    desk_hold_commit(&d); d.animation.active=0;   /* another motion replaced it: the box is owed */
    assert(!d.animation.hold.active && d.completion_slicing);
    unsigned torn=0, budgeted=0, first_whole=0;
    for (unsigned k=1;k<=300;k++) {
        uint32_t colour=0x100000u+k*0x000301u;
        struct desk_client *c=&d.clients[i];
        for (uint32_t row=0;row<c->info.height;row++) for (uint32_t col=0;col<c->info.width;col++)
            ((uint32_t *)((uint8_t *)c->pixels+(size_t)row*c->info.stride))[col]=colour;
        damage(i);
        (void)round7_frame();
        if (d.completion_slicing) budgeted++;
        if (count_colour((struct desk_box){0,0,(int)W,(int)H},colour)!=640u*480u) torn++;
        else if (!first_whole) first_whole=k;
    }
    if (torn || budgeted>100) fprintf(stderr,"round7 repaint: torn=%u/300 budgeted=%u/300 first whole frame=%u\n",torn,budgeted,first_whole);
    assert(!torn && budgeted && budgeted<=100);
    d.time_ns=NULL; settle();
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H})); cleanup(); W=800; H=600;
    printf("PASS Round 7 window repainting every frame beside a debt: torn=0/300, budgeted mode off after %u refreshes\n",budgeted);
}
/* P2-1: the display is reset while completion still owes most of the box
 * (the display watchdog after refused frames: display_repaint; the same
 * for a re-created output and the end of a display lease). The reset
 * frame repaints the whole screen, the hold's unpublished part with it. */
static int round7_refuse(int display, int output, const struct ciuki_rect *r)
{ (void)display; (void)output; (void)r; errno=EIO; return -1; }
static void completion_round7_reset(void)
{
    completion_scene();
    struct desk_box held={8,40,1264,900};
    assert(desk_hold_begin(&d,held,1)); d.animation.active=0;
    completion_pixel_ns=100; d.time_ns=completion_clock;
    uint64_t maximum=0;
    for (unsigned k=0;k<2;k++) {
        d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
        completion_frame(&maximum);
    }
    assert(d.animation.hold.active && d.animation.hold.finishing);
    int (*present)(int, int, const struct ciuki_rect *)=d.ops.present;
    d.ops.present=round7_refuse;
    for (unsigned k=0;k<DESK_REFUSED_FRAMES;k++) {
        memset(&d.frame_stats,0,sizeof(d.frame_stats));
        d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(desk_redraw(&d)<0);
    }
    assert(desk_display_refused(&d));
    int owed=d.animation.hold.active;
    char line[256];
    d.now_ns+=DESK_DISPLAY_WATCHDOG_NS+DESK_FRAME_NS;
    (void)desk_display_watchdog(&d,d.now_ns,line,sizeof(line));
    assert(strstr(line,"display-watchdog") && !d.frame_valid && owed);
    d.ops.present=present;
    for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;   /* the reset display shows nothing of ours */
    memset(&d.frame_stats,0,sizeof(d.frame_stats));
    d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(frame());
    uint64_t garbage=count_colour((struct desk_box){0,0,(int)W,(int)H},0xff00ffu);
    if (garbage || !box_complete((struct desk_box){0,0,(int)W,(int)H}))
        fprintf(stderr,"round7 reset: garbage_px=%llu after the reset frame, hold active=%d\n",(unsigned long long)garbage,d.animation.hold.active);
    assert(!garbage && box_complete((struct desk_box){0,0,(int)W,(int)H}));
    assert(!d.animation.hold.active && !d.completion_slicing);
    d.time_ns=NULL; settle();
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H})); cleanup(); W=800; H=600;
    puts("PASS Round 7 display reset during completion: the reset frame repaints the whole hold box, exact scene");
}
/* Round 8 (fifth ship review): the reviewer's production-path scenarios.
 * DESKOPEN_ONLY=round8-<name> runs one against the frozen Round 7 source. */
#define ROUND8_FULL ((struct desk_box){0,0,(int)W,(int)H})
/* Every refresh until nothing is pending; each within the refresh. */
static unsigned round8_drain(const char *name, uint64_t *maximum)
{
    unsigned frames=0, over=0;
    while (d.animation.active || d.animation.hold.active || d.completion_slicing || d.damage.count) {
        uint64_t cost=round7_frame(); frames++;
        if (cost>*maximum) *maximum=cost;
        if (cost>=DESK_FRAME_NS) {
            over++;
            fprintf(stderr,"round8 %s: frame %u work_us=%llu scene_px=%llu\n",name,frames,
                (unsigned long long)(cost/1000u),(unsigned long long)d.frame_stats.scene_px);
        }
        assert(frames<3000);
    }
    assert(!over);
    return frames;
}
static void round8_done(void)
{
    d.time_ns=NULL; settle();
    assert(box_complete(ROUND8_FULL)); cleanup(); W=800; H=600;
}
/* P1: repaint requested on rows still owed is rationed with them.
 * (a) A window is closed during its open zoom (0) or during the completion
 * of its open (1): the abandoned box is damaged again by the close. */
static void completion_round8_close(int completing)
{
    W=1280; H=1024; setup(); settle();
    int i=launched_slot(10); create(i,11,640,480);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(i); damage(i);
    if (!completing) {
        unsigned playing=0, n=0;
        while (playing<3) {
            (void)round7_frame(); n++; assert(n<400);
            if (d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) playing++;
        }
    } else {
        d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
        d.now_ns+=DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
        assert(!d.animation.active && d.animation.hold.active && d.animation.hold.todo.count);
        (void)round7_frame();
        assert(d.animation.hold.active && d.animation.hold.completing);
    }
    struct desk_box box=d.animation.hold.box;
    assert((uint64_t)box.w*(uint64_t)box.h>=300000u);   /* 30 ms of composition in one frame */
    desk_drop_client(&d,i);
    uint64_t maximum=0;
    unsigned frames=round8_drain(completing ? "close during completion" : "close during the open zoom",&maximum);
    assert(frames>1);
    round8_done();
    printf("PASS Round 8 window closed during %s (%dx%d owed): frames=%u max_us=%llu, every frame within the refresh, exact scene\n",
        completing ? "the completion of its open" : "its open zoom",box.w,box.h,frames,(unsigned long long)(maximum/1000u));
}
static void completion_round8_close_zoom(void) { completion_round8_close(0); }
static void completion_round8_close_completing(void) { completion_round8_close(1); }
/* (b) round7-newhold, and the interrupted window is touched while its box
 * is owed: its program repaints it (1) or the user drags it 6 pixels (2). */
static void completion_round8_touch(int how)
{
    W=1280; H=1024; setup(); settle();
    int b=launched_slot(12); create(b,13,300,200); damage(b); settle();
    desk_move(&d,b,900,720); settle();
    int a=launched_slot(10); create(a,11,800,600);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(a);
    unsigned frames=0, playing=0;
    while (playing<3) {
        (void)round7_frame(); frames++; assert(frames<400);
        if (d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) playing++;
    }
    desk_minimize(&d,b);
    assert(d.completion_owed.count && d.completion_slicing);   /* the open's box is owed */
    if (how==1) damage(a);
    else desk_move(&d,a,d.clients[a].frame.x+6,d.clients[a].frame.y+4);
    uint64_t maximum=0;
    unsigned after=round8_drain(how==1 ? "repaint of the interrupted window" : "drag of the interrupted window",&maximum);
    assert(after>1);
    round8_done();
    printf("PASS Round 8 %s while its box is owed: frames=%u max_us=%llu, every frame within the refresh, exact scene\n",
        how==1 ? "DAMAGE from the interrupted program" : "6-pixel drag of the interrupted window",after,(unsigned long long)(maximum/1000u));
}
static void completion_round8_repaint(void) { completion_round8_touch(1); }
static void completion_round8_move(void) { completion_round8_touch(2); }
/* (c) Two interruptions in a row (an open interrupted by a minimise, itself
 * interrupted by another): two debts beside a third motion. */
static void completion_round8_double(void)
{
    W=1280; H=1024; setup(); settle();
    int b=launched_slot(12); create(b,13,300,200); damage(b); settle();
    desk_move(&d,b,900,720); settle();
    int c=launched_slot(14); create(c,15,250,150); damage(c); settle();
    desk_move(&d,c,1000,450); settle();
    int a=launched_slot(10); create(a,11,800,600);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(a);
    unsigned frames=0, playing=0;
    while (playing<3) {
        (void)round7_frame(); frames++; assert(frames<400);
        if (d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) playing++;
    }
    desk_minimize(&d,b);
    for (unsigned k=0;k<3;k++) assert(round7_frame()<DESK_FRAME_NS);
    desk_minimize(&d,c);
    uint64_t maximum=0;
    unsigned after=round8_drain("two interruptions",&maximum);
    round8_done();
    printf("PASS Round 8 two interruptions in a row: frames=%u max_us=%llu, every frame within the refresh, exact scene\n",
        after,(unsigned long long)(maximum/1000u));
}
/* (d) A debt beside 40 small boxes requested every frame above and below
 * it (the damage list overflows and is merged over the debt's rows). */
static void completion_round8_scatter(void)
{
    W=1280; H=1024; setup(); settle();
    struct desk_box held={8,40,1264,500};
    d.animation.client=-1;
    assert(desk_hold_begin(&d,held,1)); d.animation.active=1;
    completion_pixel_ns=100; d.time_ns=completion_clock;
    d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
    desk_hold_commit(&d); d.animation.active=0;
    assert(d.completion_owed.count && d.completion_slicing);
    unsigned frames=0; uint64_t maximum=0;
    while (d.completion_slicing) {
        for (unsigned k=0;k<40;k++)
            desk_damage_add(&d.damage,(struct desk_box){(int)(k*31u)%1240,(k&1) ? 20 : 1000-40,8,8},W,H);
        uint64_t cost=round7_frame(); frames++;
        if (cost>maximum) maximum=cost;
        if (cost>=DESK_FRAME_NS) fprintf(stderr,"round8 scatter: frame %u work_us=%llu\n",frames,(unsigned long long)(cost/1000u));
        assert(cost<DESK_FRAME_NS && frames<400);
    }
    round8_done();
    printf("PASS Round 8 debt beside 40 scattered boxes a frame: paid in %u frames, max_us=%llu\n",frames,(unsigned long long)(maximum/1000u));
}
/* (b2) The interrupted window is dragged on, refresh after refresh, while
 * its box is owed: it keeps its screen copy in every refresh, the rows
 * owed under it travel with it and are paid under the budget (each
 * composed once), and the debt ends while the drag still goes on. */
static uint64_t round8_owed_px(void)
{
    uint64_t px=0;
    for (unsigned k=0;k<d.completion_owed.count;k++) px+=(uint64_t)d.completion_owed.boxes[k].w*(uint64_t)d.completion_owed.boxes[k].h;
    return px;
}
/* The pixels of `box` on the debt list (its boxes are disjoint). */
static uint64_t round8_owed_in(struct desk_box box)
{
    uint64_t px=0;
    for (unsigned k=0;k<d.completion_owed.count;k++) {
        struct desk_box in;
        if (desk_intersect(d.completion_owed.boxes[k],box,&in)) px+=(uint64_t)in.w*(uint64_t)in.h;
    }
    return px;
}
static void completion_round8_carry(unsigned motions)
{
    W=1280; H=1024; setup(); settle();
    int b=launched_slot(12); create(b,13,300,200); damage(b); settle();
    desk_move(&d,b,900,720); settle();
    int a=launched_slot(10); create(a,11,640,480);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(a);
    unsigned frames=0, playing=0;
    while (playing<3) {
        (void)round7_frame(); frames++; assert(frames<400);
        if (d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) playing++;
    }
    desk_minimize(&d,b);
    assert(d.completion_owed.count && d.completion_slicing);
    uint64_t first=round8_owed_px(), most=first, maximum=0, composed=0;
    int x=d.clients[a].frame.x, y=d.clients[a].frame.y;
    unsigned copies=0, over=0, paid_at=0;
    for (unsigned k=1;k<=90;k++) {
        /* (two motions in one refresh: the second goes on with the copy the first planned) */
        if (motions>1) { desk_move(&d,a,x-2*(int)k+1,y+(int)k); assert(d.copy_pending); }
        desk_move(&d,a,x-2*(int)k,y+(int)k);
        if (d.copy_pending) copies++;
        uint64_t cost=round7_frame();
        if (cost>maximum) maximum=cost;
        if (cost>=DESK_FRAME_NS) { over++; fprintf(stderr,"round8 carry: frame %u work_us=%llu scene_px=%llu\n",k,(unsigned long long)(cost/1000u),(unsigned long long)d.frame_stats.scene_px); }
        uint64_t owed=round8_owed_px();
        if (owed>most) most=owed;
        if (d.completion_slicing) composed+=d.frame_stats.scene_px;
        else if (!paid_at) paid_at=k;
    }
    /* The debt never grows by more than the list's merging of its boxes,
     * and paying it composes about its area, not twice that. */
    if (over || copies<85 || !paid_at || most>first+first/8u)
        fprintf(stderr,"round8 carry (%u motions a refresh): copies=%u/90 over=%u debt paid at refresh %u, owed first=%llu most=%llu, composed while owed=%llu\n",
            motions,copies,over,paid_at,(unsigned long long)first,(unsigned long long)most,(unsigned long long)composed);
    assert(!over && copies>=85 && paid_at && paid_at<=75 && most<=first+first/8u);
    uint64_t unused=0; (void)round8_drain("drag of the interrupted window, refresh after refresh",&unused);
    round8_done();
    printf("PASS Round 8 interrupted window dragged for 90 refreshes (%u motion%s a refresh) while its box is owed: copies=%u/90, debt (%llu px) paid at refresh %u, max_us=%llu, exact scene\n",
        motions,motions>1 ? "s" : "",copies,(unsigned long long)first,paid_at,(unsigned long long)(maximum/1000u));
}
static void completion_round8_carry_one(void) { completion_round8_carry(1); }
static void completion_round8_carry_two(void) { completion_round8_carry(2); }
/* (b3) Between two motions of one refresh the interrupted window's program
 * repaints eight of its rows. Where the window stands then, those rows
 * are on the debt; where the planned copy takes them from, they are paid
 * already. That repaint is a change of the window, not debt: the copy is
 * given up for this refresh (fx-2) and the new rows are on the screen.
 * (Taken for debt, the copy carried the old rows and nothing repainted
 * them.) */
static void completion_round8_midchange(void)
{
    W=1280; H=1024; setup(); settle();
    int b=launched_slot(12); create(b,13,300,200); damage(b); settle();
    desk_move(&d,b,900,720); settle();
    int a=launched_slot(10); create(a,11,640,480);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(a);
    unsigned frames=0, playing=0;
    while (playing<3) {
        (void)round7_frame(); frames++; assert(frames<400);
        if (d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) playing++;
    }
    desk_minimize(&d,b);
    assert(d.completion_owed.count && d.completion_slicing);
    /* The debt is paid from its top: wait until its first row is well inside the window's content. */
    struct desk_client *c=&d.clients[a];
    int top=0;
    for (;;) {
        assert(round7_frame()<DESK_FRAME_NS && d.completion_owed.count); frames++; assert(frames<400);
        top=(int)H;
        for (unsigned k=0;k<d.completion_owed.count;k++) if (d.completion_owed.boxes[k].y<top) top=d.completion_owed.boxes[k].y;
        if (top>=desk_content(c).y+64) break;
    }
    int x=c->frame.x, y=c->frame.y;
    desk_move(&d,a,x,y+8);
    int planned=d.copy_pending;   /* (the Round 7 source plans no copy over the debt and composes the window: it shows the rows too) */
    struct desk_box content=desk_content(c);   /* at the intermediate place */
    int row=top-content.y;
    assert(row>=8 && row+8<=(int)c->info.height);
    assert(round8_owed_in((struct desk_box){content.x,top,content.w,8})==(uint64_t)content.w*8u);     /* owed where the window stands */
    assert(!round8_owed_in((struct desk_box){content.x,top-8,content.w,8}));                        /* paid where the copy reads */
    for (int r=row;r<row+8;r++) for (uint32_t col=0;col<c->info.width;col++)
        ((uint32_t *)((uint8_t *)c->pixels+(size_t)r*c->info.stride))[col]=0x00c040u;
    struct ciuki_message m; request(&m,DESK_DAMAGE,20); m.sender_pid=42+a;
    desk_put32(m.data+4,0); desk_put32(m.data+8,(uint32_t)row); desk_put32(m.data+12,c->info.width); desk_put32(m.data+16,8);
    desk_receive(&d,a,&m);
    desk_move(&d,a,x,y+16);
    int kept=d.copy_pending;
    uint64_t maximum=0; unsigned after=0;
    while (d.animation.active || d.animation.hold.active || d.completion_slicing || d.damage.count) {
        uint64_t cost=round7_frame(); after++;
        if (cost>maximum) maximum=cost;
        assert(after<3000);
    }
    content=desk_content(c);
    uint64_t shown=count_colour((struct desk_box){content.x,content.y+row,content.w,8},0x00c040u);
    if (shown!=(uint64_t)content.w*8u)
        fprintf(stderr,"round8 midchange: %llu of %u repainted pixels on the screen with nothing pending\n",(unsigned long long)shown,(unsigned)content.w*8u);
    assert(shown==(uint64_t)content.w*8u);
    round8_done();
    printf("PASS Round 8 program repaint between two motions of a refresh, on rows owed only at the intermediate place: copy planned=%d kept=%d, the new rows are shown, exact scene (max_us=%llu)\n",
        planned,kept,(unsigned long long)(maximum/1000u));
}
/* (e) A window below the interrupted one moves (its program places it, or
 * the user drags it by a visible edge) while the interrupted window's box
 * is owed. The move keeps its screen copy; the rows of the debt under the
 * window above are neither composed nor carried by that move and stay
 * owed where they are. */
static void completion_round8_under(void)
{
    W=1280; H=1024; setup(); settle();
    int c=launched_slot(14); create(c,15,500,300); damage(c); settle();
    desk_move(&d,c,300,330); settle();
    int b=launched_slot(12); create(b,13,300,200); damage(b); settle();
    desk_move(&d,b,900,760); settle();
    int a=launched_slot(10); create(a,11,800,600);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(a);
    unsigned frames=0, playing=0;
    while (playing<3) {
        (void)round7_frame(); frames++; assert(frames<400);
        if (d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) playing++;
    }
    struct desk_box in;
    assert(desk_layer_above(&d.clients[a],&d.clients[c]) && desk_intersect(desk_outer(&d.clients[a]),desk_outer(&d.clients[c]),&in));
    desk_minimize(&d,b);
    assert(d.completion_owed.count && d.completion_slicing);
    unsigned copies=0, moves=0, over=0; uint64_t maximum=0;
    while (d.animation.active || d.animation.hold.active || d.completion_slicing || d.damage.count) {
        if (moves<12) { moves++; desk_move(&d,c,300-4*(int)moves,330+2*(int)moves); copies+=d.copy_pending!=0; }
        uint64_t cost=round7_frame(); frames++;
        if (cost>maximum) maximum=cost;
        if (cost>=DESK_FRAME_NS) { over++; fprintf(stderr,"round8 under: frame %u work_us=%llu\n",frames,(unsigned long long)(cost/1000u)); }
        assert(frames<3000);
    }
    d.time_ns=NULL;
    /* No repaint is pending now: what the screen shows is what stays. */
    unsigned wrong=0;
    for (int y=0;y<(int)H;y+=8) if (!box_complete((struct desk_box){0,y,(int)W,8})) wrong++;
    if (wrong || !copies || over) fprintf(stderr,"round8 under: %u of %u 8-row strips differ from the scene with nothing pending, copies planned=%u/%u, frames over=%u\n",
        wrong,(unsigned)(H/8u),copies,moves,over);
    assert(!wrong && copies && !over);
    round8_done();
    printf("PASS Round 8 window moved under the interrupted window while its box is owed: copies planned=%u/%u, max_us=%llu, nothing left unpainted, exact scene\n",
        copies,moves,(unsigned long long)(maximum/1000u));
}
/* P2: a window dragged clear of an opening window's box while that open
 * completes keeps its screen copy and is whole in every frame. `busy`: a
 * third window, clear of both, repaints every frame, more than the frame's
 * share for repaint outside the hold (rows are kept back meanwhile). */
static void completion_round8_otherdrag(int busy)
{
    W=1280; H=1024; setup(); settle();
    int j=launched_slot(12); create(j,13,300,200); damage(j); settle();
    desk_move(&d,j,900,700); settle();
    int v=-1;
    if (busy) {
        v=launched_slot(14); create(v,15,500,250); damage(v); settle();
        desk_move(&d,v,740,80); settle();
    }
    int i=launched_slot(10); create(i,11,640,480);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(i); damage(i);
    d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
    d.now_ns+=DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
    assert(!d.animation.active && d.animation.hold.active && d.animation.hold.todo.count);
    struct desk_box hb=d.animation.hold.box, in;
    assert(!desk_intersect(hb,(struct desk_box){880,680,420,300},&in));   /* the whole drag stays clear of the box */
    if (busy) assert(!desk_intersect(hb,desk_outer(&d.clients[v]),&in) && !desk_intersect(desk_outer(&d.clients[v]),(struct desk_box){880,680,420,300},&in));
    (void)round7_frame();
    assert(d.animation.hold.active && d.animation.hold.completing);
    unsigned torn=0, last_torn=0, copies=0, held=0; uint64_t worst=0;
    for (unsigned k=1;k<=60;k++) {
        if (busy) damage(v);
        desk_move(&d,j,900+(int)k,700+(int)(k%2));
        int planned=d.copy_pending, completing=d.animation.hold.active;
        memset(&d.frame_stats,0,sizeof(d.frame_stats));
        d.now_ns+=DESK_FRAME_NS; desk_animation_tick(&d); d.next_frame_ns=d.now_ns;
        assert(frame());
        uint64_t cost=completion_work();
        if (completing) { held++; if (planned) copies++; }
        if (cost>worst) worst=cost;
        struct desk_box o=desk_outer(&d.clients[j]), shown;
        assert(desk_intersect(o,ROUND8_FULL,&shown));
        if (!box_complete(shown)) { torn++; last_torn=k; }
    }
    if (torn || !copies || (!busy && worst>=DESK_FRAME_NS))
        fprintf(stderr,"round8 other drag%s: torn=%u/60 (last %u), %u copies planned in %u completing frames, worst_us=%llu\n",
            busy ? " (busy)" : "",torn,last_torn,copies,held,(unsigned long long)(worst/1000u));
    assert(!torn && held>=5 && copies);
    /* (the busy window's own repaint is longer than the frame's share: its cost, as without completion) */
    assert(busy || worst<DESK_FRAME_NS);
    round8_done();
    printf("PASS Round 8 unrelated window dragged during a completion%s: torn=0/60 (%u completing frames, %u copies planned), max_us=%llu\n",
        busy ? " beside a repainting window" : "",held,copies,(unsigned long long)(worst/1000u));
}
static void completion_round8_otherdrag_idle(void) { completion_round8_otherdrag(0); }
static void completion_round8_otherdrag_busy(void) { completion_round8_otherdrag(1); }
/* P2: the screen stops being trusted while the frame stays valid. 0: the
 * end of a display lease (client.c desk_v3_revoke, the production call);
 * 1: the state engine_failed and flip_reset leave (scanout not trusted,
 * the whole screen damaged, a CPU recovery frame). The recovery frame
 * repaints everything, the hold's unpublished part and every debt with it. */
static void completion_round8_scanout(int how)
{
    completion_scene();
    struct desk_box held={8,40,1264,900};
    assert(desk_hold_begin(&d,held,1)); d.animation.active=0;
    completion_pixel_ns=100; d.time_ns=completion_clock;
    uint64_t maximum=0;
    for (unsigned k=0;k<2;k++) {
        d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
        completion_frame(&maximum);
    }
    assert(d.animation.hold.active && d.animation.hold.finishing);
    if (!how) {
        d.v3_lease_state=1; d.v3_lease_window=0x7ffffff0u; d.v3_lease_pid=0; d.v3_lease=NULL;
        desk_v3_revoke(&d);
        assert(!d.v3_lease_state);
    } else {
        d.scanout_valid=0; d.restore_cpu_frame=1; d.cursor_dirty=1;
        desk_damage_add(&d.damage,ROUND8_FULL,W,H);
    }
    assert(d.frame_valid && !d.scanout_valid);
    for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;   /* the display shows something else now */
    memset(&d.frame_stats,0,sizeof(d.frame_stats));
    d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(frame());
    uint64_t garbage=count_colour(ROUND8_FULL,0xff00ffu);
    if (garbage || !box_complete(ROUND8_FULL))
        fprintf(stderr,"round8 scanout (%s): garbage_px=%llu after the recovery frame, hold active=%d\n",
            how ? "engine" : "lease",(unsigned long long)garbage,d.animation.hold.active);
    assert(!garbage && box_complete(ROUND8_FULL));
    assert(!d.animation.hold.active && !d.completion_slicing && !d.completion_owed.count);
    round8_done();
    printf("PASS Round 8 untrusted screen during completion (%s): the recovery frame repaints the whole hold box, exact scene\n",
        how ? "failed engine" : "end of a display lease");
}
static void completion_round8_scanout_lease(void) { completion_round8_scanout(0); }
static void completion_round8_scanout_engine(void) { completion_round8_scanout(1); }
/* The same with a debt and no hold: the recovery frame pays it whole. */
static void completion_round8_scanout_debt(void)
{
    W=1280; H=1024; setup(); settle();
    struct desk_box held={8,40,1264,900};
    d.animation.client=-1;
    assert(desk_hold_begin(&d,held,1)); d.animation.active=1;
    completion_pixel_ns=100; d.time_ns=completion_clock;
    d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
    desk_hold_commit(&d); d.animation.active=0;
    assert(d.completion_owed.count && d.completion_slicing);
    assert(round7_frame()<DESK_FRAME_NS && d.completion_owed.count);
    d.scanout_valid=0; d.restore_cpu_frame=1; d.cursor_dirty=1;
    desk_damage_add(&d.damage,ROUND8_FULL,W,H);
    for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;
    memset(&d.frame_stats,0,sizeof(d.frame_stats));
    d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(frame());
    uint64_t garbage=count_colour(ROUND8_FULL,0xff00ffu);
    if (garbage) fprintf(stderr,"round8 scanout (debt): garbage_px=%llu after the recovery frame\n",(unsigned long long)garbage);
    assert(!garbage && box_complete(ROUND8_FULL) && !d.completion_slicing && !d.completion_owed.count);
    round8_done();
    puts("PASS Round 8 untrusted screen with a debt open: the recovery frame pays the whole debt, exact scene");
}
static const struct { const char *name; void (*run)(void); } completion_round6_more[]={
    {"round6-late",completion_round6_late},{"round6-outside",completion_round6_outside},
    {"round6-replace",completion_round6_replace},{"round6-newmotion",completion_round6_newmotion},{"round6-prepared",completion_round6_prepared},
    {"round7-newhold",completion_round7_newhold},{"round7-drag",completion_round7_drag},
    {"round7-repaint",completion_round7_repaint},{"round7-reset",completion_round7_reset},
    {"round8-close",completion_round8_close_zoom},{"round8-close-completing",completion_round8_close_completing},
    {"round8-repaint",completion_round8_repaint},{"round8-move",completion_round8_move},
    {"round8-double",completion_round8_double},{"round8-scatter",completion_round8_scatter},{"round8-under",completion_round8_under},{"round8-carry",completion_round8_carry_one},{"round8-carry2",completion_round8_carry_two},
    {"round8-midchange",completion_round8_midchange},
    {"round8-otherdrag",completion_round8_otherdrag_idle},{"round8-otherdrag-busy",completion_round8_otherdrag_busy},
    {"round8-scanout-lease",completion_round8_scanout_lease},{"round8-scanout-engine",completion_round8_scanout_engine},
    {"round8-scanout-debt",completion_round8_scanout_debt}};
#endif
static void closing_completion_slices(void)
{
    setup(); settle();
    int behind=launched_slot(10); create(behind,11,400,300); damage(behind); settle();
    int closing=launched_slot(12); create(closing,13,400,300);
    uint32_t *pixels=(uint32_t *)d.clients[closing].pixels;
    for (unsigned p=0;p<400u*300u;p++) pixels[p]=0x3366bbu;
    damage(closing); settle();
    memset(&d.frame_stats,0,sizeof(d.frame_stats)); d.time_ns=sliced_clock;
    d.clients[closing].animated=1;
    desk_animate_close(&d,closing);
    assert(d.animation.active && d.animation.hold.sprite && d.animation.hold.revealed);
    desk_damage_owner(&d,closing);
    desk_damage_add(&d.damage,desk_outer(&d.clients[closing]),W,H);
    desk_damage_owner(&d,-1); d.clients[closing].window=0;
    /* Reveal some background, then repaint the producer behind the
     * closing image. Newly restaged exposed pixels must reach scanout. */
    for (unsigned k=0;!count_colour(desk_content(&d.clients[closing]),COLOUR);k++) {
        assert(k<40 && d.animation.active);
        memset(&d.frame_stats,0,sizeof(d.frame_stats)); (void)turn();
    }
    assert(d.animation.hold.active && d.animation.hold.sprite && d.animation.hold.revealed);
    pixels=(uint32_t *)d.clients[behind].pixels;
    for (unsigned p=0;p<400u*300u;p++) pixels[p]=0x995522u;
    damage(behind);
    d.now_ns=d.animation.started+d.animation.duration+DESK_ANIM_EXTEND_NS+1;
    desk_animation_tick(&d);
    assert(!d.animation.active && d.animation.hold.active && d.animation.hold.todo.count);
    unsigned frames=0; uint64_t maximum=0;
    while (d.animation.hold.active) {
        memset(&d.frame_stats,0,sizeof(d.frame_stats)); d.now_ns+=DESK_FRAME_NS;
        assert(frame()); frames++;
        uint64_t cost=sliced_clock()-d.now_ns;
        if (cost>maximum) maximum=cost;
        if (cost>=DESK_FRAME_NS)
            fprintf(stderr,"closing completion frame=%u work_us=%llu scene_px=%llu copy_bytes=%llu\n",frames,
                (unsigned long long)(cost/1000u),(unsigned long long)d.frame_stats.scene_px,
                (unsigned long long)d.frame_stats.copy_bytes);
        assert(cost<DESK_FRAME_NS && frames<100);
        assert(box_complete((struct desk_box){0,0,(int)W,(int)H}));
    }
    assert(frames>2);
    d.time_ns=NULL; cleanup();
    printf("PASS fx-animhw2 closing completion: exposed producer repaint, frames=%u max_us=%llu, exact scene every frame\n",
           frames,(unsigned long long)(maximum/1000u));
}
static void preparing_geometry(void)
{
    setup(); settle();
    uint32_t *was=malloc((size_t)W*H*4u); assert(was);
    memcpy(was,screen,(size_t)W*H*4u);
    fake_channel(10); int root=desk_add_client(&d,10); assert(root>=0);
    struct ciuki_message m; desk_v3_message(&m,DESK_HELLO,0,0,0,0); m.sender_pid=42;
    assert(!desk_v3_receive(&d,root,&m));
    fake_surface(11,400,300,COLOUR);
    desk_v3_message(&m,DESK_CREATE_WINDOW,40,1,1,1); m.sender_pid=42; m.fd_count=1; m.fds[0]=11;
    desk_put32(m.data+28,40); desk_put32(m.data+32,80);
    desk_put32(m.data+36,400); desk_put32(m.data+40,300); desk_put32(m.data+44,1);
    desk_put32(m.data+48,4); memcpy(m.data+52,"Open",4);
    assert(!desk_v3_receive(&d,root,&m));
    int i=-1;
    for (int k=0;k<DESK_CLIENTS;k++) if (d.clients[k].v3_peer==(unsigned)root+1 && d.clients[k].v3_id==1) i=k;
    assert(i>=0);
    desk_animate_open(&d,i); assert(d.animation.hold.preparing==1);
    d.time_ns=sliced_clock;
    /* Invalidate the whole held scene to reproduce a cold multi-slice open. */
    desk_hold_gpu_uncover(&d); d.animation.hold.cpu_cover=d.animation.hold.prefill=0;
    d.animation.hold.todo.count=1; d.animation.hold.todo.boxes[0]=d.animation.hold.box;
    memset(&d.frame_stats,0,sizeof(d.frame_stats)); assert(turn());
    assert(d.animation.hold.preparing && box_kept((struct desk_box){0,DESK_TOPBAR,(int)W,(int)H-DESK_BARS},was));
    for (unsigned pass=0;pass<2;pass++) {
        /* First PLACE grows beyond the old hold. The next moves/shrinks
         * inside it, invalidating geometry without growing its union. */
        desk_v3_message(&m,DESK_V3_PLACE,28,2+pass*2,1,1); m.sender_pid=42;
        desk_put32(m.data+16,pass ? 70 : 25); desk_put32(m.data+20,pass ? 100 : 65);
        desk_put32(m.data+24,pass ? 450 : 600); desk_put32(m.data+28,pass ? 320 : 420);
        desk_put32(m.data+32,1); assert(!desk_v3_receive(&d,root,&m));
        memset(&d.frame_stats,0,sizeof(d.frame_stats)); assert(turn());
        assert(d.animation.hold.preparing && box_kept((struct desk_box){0,DESK_TOPBAR,(int)W,(int)H-DESK_BARS},was));
        assert(!memcmp(&d.animation.hold.window_frame,&d.clients[i].frame,sizeof(struct desk_box)));
        assert(d.animation.to.w==d.clients[i].frame.w && d.animation.sprite.img_w==d.clients[i].frame.w);
        if (!pass) {
            /* Apply the producer's resized surface between preparation
             * slices too; the next contained PLACE must take this image. */
            fake_surface(12,600,420,0x55aa66u);
            desk_v3_message(&m,DESK_V3_RESIZE,12,3,1,1); m.sender_pid=42;
            m.fd_count=1; m.fds[0]=12;
            desk_put32(m.data+16,600); desk_put32(m.data+20,420);
            desk_put32(m.data+24,d.clients[i].resize_serial);
            assert(!desk_v3_receive(&d,root,&m));
            assert(d.clients[i].info.width==600 && d.clients[i].info.height==420);
        }
    }
    unsigned frames=0;
    while (d.animation.active || d.animation.hold.active) {
        memset(&d.frame_stats,0,sizeof(d.frame_stats)); (void)turn();
        if (d.animation.hold.preparing) assert(box_kept((struct desk_box){0,DESK_TOPBAR,(int)W,(int)H-DESK_BARS},was));
        else if (d.animation.active) assert(box_kept((struct desk_box){0,DESK_TOPBAR,(int)W,(int)H-DESK_BARS},was));
        assert(++frames<60);
    }
    assert(box_complete((struct desk_box){0,0,(int)W,(int)H}));
    free(was); cleanup();
    puts("PASS fx-u13anim PLACE/resize between preparation slices: every scanout pixel stays frozen, new image/scene complete before playback");
}
static void finish_preparing(void)
{
    for (unsigned phase=1;phase<=3;phase++) for (unsigned arrange=0;arrange<4;arrange++) {
        setup(); settle();
        int i=launched_slot(10); create(i,11,400,300); damage(i);
        assert(d.animation.hold.preparing==1);
        d.animation.hold.preparing=(int)phase;
        if (arrange) assert(desk_arrange(&d,arrange==1 ? DESK_ARRANGE_CASCADE : arrange==2 ? DESK_ARRANGE_TILE_H : DESK_ARRANGE_TILE_V)>0);
        else desk_animation_finish(&d);
        assert(!d.animation.active && !d.animation.hold.active && !d.animation.hold.preparing);
        assert(!d.animation.sprite.img && !d.animation.count);
        assert(!d.frame_boost_ns);
        settle(); assert(box_complete((struct desk_box){0,0,(int)W,(int)H}));
        cleanup();
    }
    puts("PASS fx-u13anim explicit finish/cascade/tile synchronously cancel every preparation phase");
}
/* Runs until the window shows; checks every frame of the way. Returns the frames it took. */
static unsigned until_shown(int i, const uint32_t *was, int zoom)
{
    struct desk_box outer = desk_outer(&d.clients[i]), content = desk_content(&d.clients[i]);
    uint64_t all = (uint64_t)content.w * (uint64_t)content.h;
    for (unsigned k = 0; k < 40; k++) {
        if (!turn()) continue;
        uint64_t shown = count_colour(content, COLOUR);
        if (d.animation.active || d.animation.hold.active) {
            /* Not on the screen yet: only its image moving, the screen as it was elsewhere. */
            assert(zoom && box_kept(outer, was));
            continue;
        }
        /* Its first frame on the screen is the whole window. */
        if (shown != all || !box_complete(outer)) { fprintf(stderr, "window %d first shown partial: %llu of %llu\n", i, (unsigned long long)shown, (unsigned long long)all); abort(); }
        return k + 1;
    }
    fprintf(stderr, "window %d never shown\n", i); abort();
}

static void launched_window_opens_after_its_zoom(void)
{
    setup(); settle();
    uint32_t *was = malloc((size_t)W * H * 4); assert(was);
    int i = launched_slot(10);
    create(i, 11, 400, 300);
    struct desk_client *c = &d.clients[i];
    assert(desk_client_pending(c) && !desk_scene_visible(&d, c));
    for (unsigned k = 0; k < 10; k++) turn();   /* the program is still painting its first frame */
    assert(!count_colour(desk_outer(c), COLOUR));
    memcpy(was, screen, (size_t)W * H * 4);
    assert(desk_hit(&d, c->frame.x + 10, c->frame.y + 10) != i);   /* nothing to click before it shows */
    damage(i);
    assert(d.animation.active && d.animation.kind == DESK_ANIM_OPEN && d.animation.hold.active && d.animation.client == i);
    uint64_t opened = d.now_ns;
    /* fx-animfluid round 2: the window's own image grows during the motion. */
    uint64_t image_px = 0;
    for (unsigned k = 0; k < 8; k++) { turn(); image_px += count_colour(desk_outer(c), COLOUR); assert(box_kept(desk_outer(c), was)); }   /* opaque after 40 % */
    assert(image_px > 0 && d.animation.sprite.img && d.animation.active);
    unsigned frames = until_shown(i, was, 1) + 8;
    assert(!d.animation.active && !d.animation.hold.active);
    assert(d.now_ns - opened >= DESK_ANIM_NS && frames >= 10);   /* after the motion, never before */
    assert(c->zoom_end_ns && c->zoom_end_ns <= d.now_ns && c->animated && !c->partial);
    settle(); assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));
    free(was); cleanup();
    puts("PASS fx-deskopen launched window: off the screen until its first frame, its image growing over an unchanged screen, complete when it appears");
}

static void launch_zoom_hands_over(void)
{
    setup(); settle();
    uint32_t *was = malloc((size_t)W * H * 4); assert(was);
    /* fx-animfluid round 2: a clicked launch remembers the icon; no outline before the window exists. */
    int i = launched_slot(10);
    d.mouse_x = 60; d.mouse_y = 500;
    struct desk_box source = {d.mouse_x - 16, d.mouse_y - 16, 32, 32};
    desk_animate_launch(&d, i, source);
    assert(!d.animation.active && !d.animation.hold.active);
    turn(); turn();
    create(i, 11, 400, 300);
    turn();
    memcpy(was, screen, (size_t)W * H * 4);
    damage(i);
    /* Its first frame: the image grows out of the clicked icon to the window's frame. */
    assert(d.animation.active && d.animation.hold.active && d.animation.client == i && d.animation.kind == DESK_ANIM_OPEN);
    assert(d.animation.from.x == source.x && d.animation.from.y == source.y && d.animation.from.w == source.w && d.animation.from.h == source.h);
    assert(d.animation.to.x == d.clients[i].frame.x && d.animation.to.w == d.clients[i].frame.w);
    until_shown(i, was, 1);
    assert(d.clients[i].animated);
    settle();
    /* A slow program (its first frame long after the click) grows out of its own centre. */
    int j = launched_slot(12);
    desk_animate_launch(&d, j, (struct desk_box){100, 100, 32, 32});
    create(j, 13, 300, 200);
    d.clients[j].launch_source_ns = d.now_ns > 6000000000ull ? d.now_ns - 6000000000ull : 1;
    for (unsigned k = 0; k < 10; k++) turn();
    memcpy(was, screen, (size_t)W * H * 4);
    damage(j);
    struct desk_box f = d.clients[j].frame;
    assert(d.animation.active && d.animation.from.x > f.x && d.animation.from.w < f.w);
    until_shown(j, was, 1);
    assert(d.clients[j].animated);
    free(was); cleanup();
    puts("PASS fx-deskopen launch zoom (fx-animfluid): no outline before the window exists; its image grows out of the clicked icon, or out of its centre when the program was slow");
}

static void about_and_close(void)
{
    setup(); settle();
    uint32_t *was = malloc((size_t)W * H * 4); assert(was);
    memcpy(was, screen, (size_t)W * H * 4);
    int a = desk_internal_open(&d, DESK_INTERNAL_ABOUT); assert(a >= 0);
    d.sh.want_reload &= ~2;
    struct desk_box outer = desk_outer(&d.clients[a]);
    assert(d.animation.active && d.animation.hold.active && d.animation.client == a);
    /* fx-deskopen round 2 (owner): built-in windows and dialogs zoom in 120 ms. */
    assert(d.animation.duration == DESK_ANIM_DIALOG_NS);
    uint64_t opened = d.now_ns;
    unsigned kept = 0, shown = 0;
    while (d.animation.active) {
        if (!turn()) continue;
        if (d.animation.active) {
            assert(box_kept(outer,was));
            /* Preparation freezes pixels too, but is not a playback frame.
             * Keep the original frame-count and total-response bounds. */
            if (!d.animation.hold.preparing) kept++;
        }
        else { assert(box_complete(outer)); shown = 1; }   /* the frame that clears the bands shows About, whole */
    }
    if (!shown) { assert(turn() && box_complete(outer)); }
    assert(kept >= 6 && kept <= 8 && d.now_ns - opened >= DESK_ANIM_DIALOG_NS && d.now_ns - opened < DESK_ANIM_NS);
    assert(!d.clients[a].launch_frame_pending && d.clients[a].zoom_end_ns);   /* its first-show record was due at that frame */
    settle();
    /* fx-animfluid round 2: the close shrinks About's image into its centre over the
     * scene behind it, uncovered as it shrinks, fading out; gone at the last frame. */
    memcpy(was, screen, (size_t)W * H * 4);
    struct desk_box closing = desk_outer(&d.clients[a]);
    desk_drop_client(&d, a);
    assert(d.animation.active && d.animation.kind == DESK_ANIM_CLOSE && d.animation.hold.active && d.animation.duration == DESK_ANIM_DIALOG_NS);
    assert(d.animation.hold.sprite && d.animation.sprite.img);
    unsigned held = 0, gone = 0, faded = 0; int last_w = closing.w + 1;
    for (unsigned k = 0; k < 30; k++) {
        int had = d.animation.hold.active;
        if (!turn()) continue;
        assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));   /* every frame the scene: staged, frozen, image */
        if (d.animation.active) {
            int w = d.animation.sprite.shown.w;
            assert(w <= last_w); last_w = w;   /* never grows back */
            if (d.animation.sprite.alpha < 256) faded = 1;
        }
        if (had && d.animation.hold.active) held++;
        else if (!gone && !d.animation.active) gone = k + 1;
    }
    assert(held >= 5 && gone && faded && last_w < closing.w / 2);
    settle(); assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));
    free(was); cleanup();
    puts("PASS fx-deskopen About: 120 ms motion over an unchanged screen, complete when it appears; fx-animfluid close: the image shrinks and fades over the uncovered scene, gone at the end");
}

static void placeholder_and_switch(void)
{
    setup(); settle();
    int i = launched_slot(10);
    create(i, 11, 320, 200);
    struct desk_client *c = &d.clients[i];
    c->window_ns = d.now_ns;
    while (d.now_ns - c->window_ns < DESK_OPEN_PLACEHOLDER_NS - DESK_FRAME_NS) { turn(); assert(!desk_scene_visible(&d, c)); }
    for (unsigned k = 0; k < 4; k++) turn();
    assert(c->placeholder && desk_scene_visible(&d, c) && box_complete(desk_outer(c)));
    assert(!count_colour(desk_content(c), COLOUR));   /* erased to the window colour, not the surface */
    damage(i);
    assert(!d.animation.active);   /* already on the screen: its content in one frame, no zoom over it */
    turn(); assert(count_colour(desk_content(c), COLOUR) == (uint64_t)desk_content(c).w * (uint64_t)desk_content(c).h);
    cleanup();
    /* Animations off (Safe Mode): the window appears complete in the frame after its first DAMAGE. */
    setup(); settle(); d.safe_mode = 1;
    uint32_t *was = malloc((size_t)W * H * 4); assert(was);
    i = launched_slot(10); create(i, 11, 320, 200);
    for (unsigned k = 0; k < 5; k++) turn();
    memcpy(was, screen, (size_t)W * H * 4);
    damage(i);
    assert(!d.animation.active && !d.animation.hold.active);
    assert(until_shown(i, was, 0) == 1);
    free(was); cleanup();
    puts("PASS fx-deskopen placeholder after 3 s without a frame (complete, then its content in one frame, no zoom); animations off: complete at once");
}

/* fx-deskopen round 2 (lead: no 75 ms frame, no delayed drag): a window dragged across a closing
 * window's box. Every frame the dragged window is at its new place, whole; the screen equals the
 * scene (the closing window's frozen image outside the part the drag released); the closing window
 * is still on the screen away from the drag until its commit, then gone in one frame. */
#define DRAGGED 0x99cc33u
/* Every pixel of b outside the window image now drawn has colour (the image is drawn over every window). */
static int whole_outside_bands(struct desk_box b, uint32_t colour)
{
    for (int y = b.y; y < b.y + b.h; y++)
        for (int x = b.x; x < b.x + b.w; x++) if (!in_sprite(x, y) && (screen[(size_t)y * W + (size_t)x] & 0xffffffu) != colour) return 0;
    return 1;
}
static void drag_across_closing(void)
{
    setup(); settle();
    int a = launched_slot(10); create(a, 11, 560, 380); damage(a); settle();
    fake_channel(12); int b = desk_add_client(&d, 12); assert(b >= 0);
    struct ciuki_message m; request(&m, DESK_HELLO, 4); m.sender_pid = 42 + b; desk_receive(&d, b, &m);
    fake_surface(13, 160, 120, DRAGGED);
    request(&m, DESK_CREATE_WINDOW, 20); m.sender_pid = 42 + b; m.fd_count = 1; m.fds[0] = 13;
    desk_put32(m.data + 4, 160); desk_put32(m.data + 8, 120); desk_put32(m.data + 12, 4); memcpy(m.data + 16, "Drag", 4);
    desk_receive(&d, b, &m); damage(b);
    struct desk_client *ca = &d.clients[a];
    desk_move(&d, a, 40, 60); desk_move(&d, b, 60, 120); settle();
    assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));
    struct desk_box far = desk_content(ca); far.x += far.w - 80; far.y += far.h - 60; far.w = 60; far.h = 40;   /* away from the drag */
    assert(count_colour(far, COLOUR) == 60u * 40u);
    ca->animated = 1; desk_drop_client(&d, a);   /* the program closed its window: the close zoom */
    int was = 1;
    assert(d.animation.active && d.animation.hold.active && !d.animation.hold.at_end);
    unsigned frames = 0, held_frames = 0, released = 0;
    for (unsigned k = 0; k < 24; k++) {
        desk_move(&d, b, d.clients[b].frame.x + 12, d.clients[b].frame.y + 4);
        int held = d.animation.hold.active;
        d.now_ns += DESK_FRAME_NS; desk_animation_tick(&d);
        assert(frame());   /* every motion is a frame: the drag is never held back */
        frames++;
        struct desk_box cb = desk_content(&d.clients[b]);
        if (!whole_outside_bands(cb, DRAGGED)) {
            fprintf(stderr, "drag frame %u: the dragged window is not whole at %d,%d (live %d,%d %dx%d hold=%d)\n", k, cb.x, cb.y,
                    d.animation.hold.live.x, d.animation.hold.live.y, d.animation.hold.live.w, d.animation.hold.live.h, d.animation.hold.active);
            if (getenv("DESKOPEN_DEBUG")) for (int y = cb.y; y < cb.y + cb.h; y++) for (int x = cb.x; x < cb.x + cb.w; x++)
                if ((screen[(size_t)y * W + (size_t)x] & 0xffffffu) != DRAGGED) { fprintf(stderr, "  first at %d,%d = %06x ram=%06x\n", x, y, screen[(size_t)y*W+(size_t)x]&0xffffffu, d.pixels[(size_t)y*W+(size_t)x]&0xffffffu); y = cb.y + cb.h; break; }
            abort();
        }
        assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));   /* the scene: frozen image, released part, image */
        if (held && d.animation.hold.active) held_frames++;
        if (d.animation.hold.live.w > 0) released = 1;
        if (was && !d.animation.hold.active) { was = 0; assert(!count_colour(far, COLOUR)); }   /* gone in one frame */
    }
    assert(frames == 24 && held_frames >= 1 && released && !was);
    settle(); assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));
    cleanup();
    puts("PASS fx-deskopen drag across a closing window: every motion its own frame, the dragged window whole outside the closing image, the closing window gone at the end");
}

/* fx-animfluid round 2, item 1: a LOGON session's desktop rises out of LOGON's last frame.
 * While the console is LOGON's the desktop's presents are refused (the kernel answers EBUSY);
 * the first frames it presents afterwards show its frame in strips rising from the bottom, the
 * rows above still LOGON's, over DESK_REVEAL_NS; with animations off it appears in one frame. */
#define LOGON_COLOUR 0x203040u
static int refuse(int display, int output, const struct ciuki_rect *r) { (void)display; (void)output; (void)r; return -1; }
static void reveal_case(int animations)
{
    setup(); settle();
    if (!animations) d.safe_mode = 1;
    int (*present)(int, int, const struct ciuki_rect *) = d.ops.present;
    d.logon_session = 1; d.reveal = (struct desk_reveal){.armed = -1};
    for (size_t k = 0; k < (size_t)W * H; k++) screen[k] = LOGON_COLOUR;   /* LOGON_UI's last frame */
    d.ops.present = refuse;
    desk_damage_add(&d.damage, (struct desk_box){0, 0, (int)W, (int)H}, W, H);
    for (unsigned k = 0; k < 4; k++) { d.now_ns += DESK_FRAME_NS; if (desk_frame_due(&d, d.now_ns)) (void)desk_redraw(&d); }   /* refused */
    assert(count_colour((struct desk_box){0, 0, (int)W, (int)H}, LOGON_COLOUR) == (uint64_t)W * H);   /* concealed: nothing shown */
    d.ops.present = present;   /* LOGON activates the session */
    int last_top = (int)H + 1; unsigned frames = 0;
    uint64_t began = d.now_ns;
    for (unsigned k = 0; k < 40; k++) {
        if (!turn()) continue;
        frames++;
        int top = animations && d.reveal.armed == 1 ? d.reveal.top : 0;
        if (!animations || d.reveal.armed != 1) {
            assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));
            break;
        }
        assert(top < last_top && top >= 0); last_top = top;
        /* Above the strip LOGON's frame, below it the desktop. */
        if (top > 0) assert(count_colour((struct desk_box){0, 0, (int)W, top}, LOGON_COLOUR) == (uint64_t)W * (uint64_t)top);
        assert(box_complete((struct desk_box){0, top, (int)W, (int)H - top}));
        assert(!d.scanout_valid || !top);   /* nothing reads the screen while part of it is LOGON's */
    }
    char line[256]; int n = desk_reveal_line(&d, line, sizeof(line));
    if (animations) {
        assert(n > 0 && strstr(line, "[desktop] reveal frames="));
        unsigned long long rf = 0, ms = 0; assert(sscanf(strstr(line, "frames="), "frames=%llu ms=%llu", &rf, &ms) == 2);
        assert(frames >= 11 && frames <= 15 && rf >= 11 && rf <= 15 && d.now_ns - began >= DESK_REVEAL_NS);
        printf("REVEAL %s", line);
    } else assert(frames == 1 && n == 0);
    settle(); assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));
    cleanup();
}
static void reveal_after_logon(void)
{
    reveal_case(1);
    reveal_case(0);
    puts("PASS fx-animfluid reveal: concealed frames refused, then the desktop rises out of LOGON's frame in strips over 216 ms (rows above still LOGON's); animations off: one frame");
}

/* fx-animfluid round 5 (trial boot 57: "[desktop] reveal frames=3 frame_max_us=137000"):
 * the kernel refuses a concealed session earlier than its present, at the pointer
 * sync (the input grant of a hidden console answers EBUSY), and the activation is the
 * RESYNC input event. Frames refused while concealed compose the scene into the RAM
 * frame; after the RESYNC every reveal strip only presents rows (nothing composed but
 * the pointer), and the strips cover the screen exactly once. lock: an unlocked desktop
 * (desk_reveal_arm before the secure screen) rises the same way, which it never did
 * when the refusal came before reveal_end. */
static int pointer_concealed(struct desktop *dp, int publish) { (void)dp; (void)publish; errno = EBUSY; return -EBUSY; }
static int pointer_shown(struct desktop *dp, int publish) { (void)dp; (void)publish; return 0; }
static void reveal_concealed_case(int animations, int lock)
{
    setup();
    d.logon_session = 1;
    int win = -1;
    if (lock) {   /* a desktop already on the screen, a program window open */
        win = launched_slot(70); create(win, 71, 300, 200);
        struct ciuki_message m; request(&m, DESK_DAMAGE, 20); m.sender_pid = 42 + win;
        desk_put32(m.data + 4, 0); desk_put32(m.data + 8, 0); desk_put32(m.data + 12, 300); desk_put32(m.data + 16, 200);
        desk_receive(&d, win, &m);
        settle();
    }
    if (!animations) d.safe_mode = 1;
    if (lock) desk_reveal_arm(&d); else d.reveal = (struct desk_reveal){.armed = -1};
    for (size_t k = 0; k < (size_t)W * H; k++) screen[k] = LOGON_COLOUR;   /* LOGON_UI's frame */
    d.pointer_position = pointer_concealed; d.pointer_resync = 1;
    if (lock) {   /* something changed while locked: the window's content */
        uint32_t *p = (uint32_t *)d.clients[win].pixels;
        for (unsigned k = 0; k < 300u * 200u; k++) p[k] = 0x55aa33u;
        struct ciuki_message m; request(&m, DESK_DAMAGE, 20); m.sender_pid = 42 + win;
        desk_put32(m.data + 4, 0); desk_put32(m.data + 8, 0); desk_put32(m.data + 12, 300); desk_put32(m.data + 16, 200);
        desk_receive(&d, win, &m);
    }
    unsigned refused = 0;
    for (unsigned k = 0; k < 8; k++) {
        d.now_ns += DESK_FRAME_NS; desk_animation_tick(&d);
        if (!desk_frame_due(&d, d.now_ns)) continue;
        fake_presents = 0;
        assert(desk_redraw(&d) && fake_presents == 0);   /* concealed: refused before any present */
        refused++;
    }
    assert(refused >= 1 && count_colour((struct desk_box){0, 0, (int)W, (int)H}, LOGON_COLOUR) == (uint64_t)W * H);
    if (!(d.reveal.precomposed && d.frame_valid && !d.damage.count && d.present_damage.count))
        fprintf(stderr, "concealed (animations=%d lock=%d): precomposed=%d frame_valid=%d damage=%u present=%u refused=%u system=%d saver=%d anim=%d hold=%d\n", animations, lock,
                d.reveal.precomposed, d.frame_valid, d.damage.count, d.present_damage.count, refused, d.system_paint != NULL, d.saver_active, d.animation.active, d.animation.hold.active);
    assert(d.reveal.precomposed && d.frame_valid && !d.damage.count && d.present_damage.count);
    assert(d.reveal.armed == (animations ? 1 : 0));
    /* The RAM frame is the scene (no pointer in it yet). */
    { uint32_t *want = calloc((size_t)W * H, 4); assert(want);
      struct desktop *o = malloc(sizeof(d)); assert(o); *o = d; o->pixels = want;
      desk_composite(o, (struct desk_box){0, 0, (int)W, (int)H});
      for (size_t k = 0; k < (size_t)W * H; k++) {
          int x = (int)(k % W), y = (int)(k / W);
          if (x >= d.mouse_x - 40 && x <= d.mouse_x + 40 && y >= d.mouse_y - 40 && y <= d.mouse_y + 40) continue;
          assert((want[k] & 0xffffffu) == (d.pixels[k] & 0xffffffu));
      }
      free(o); free(want); }
    /* LOGON activates the session: the RESYNC input event. */
    d.pointer_position = pointer_shown;
    struct ciuki_input_event e = {.type = CIUKI_INPUT_RESYNC};
    desk_input(&d, &e);
    assert(d.frame_valid && !d.damage.count);   /* presented, not composed again */
    int last_top = (int)H + 1; unsigned frames = 0; uint64_t composed_max = 0, presented = 0;
    for (unsigned k = 0; k < 40; k++) {
        d.now_ns += DESK_FRAME_NS; desk_animation_tick(&d);
        if (!desk_frame_due(&d, d.now_ns)) continue;
        fake_presents = 0;
        assert(!desk_redraw(&d));
        for (unsigned j = 0; j < fake_presents && j < 64; j++) {
            const struct ciuki_rect *r = &fake_rects[j];
            presented += (uint64_t)r->width * r->height;
            for (uint32_t y = 0; y < r->height; y++)
                memcpy(screen + (size_t)(r->dst_y + (int)y) * W + (size_t)r->dst_x, d.pixels + (size_t)(r->dst_y + (int)y) * W + (size_t)r->dst_x, r->width * 4u);
        }
        frames++;
        if (d.frame_stats.scene_px > composed_max) composed_max = d.frame_stats.scene_px;
        int top = animations && d.reveal.armed == 1 ? d.reveal.top : 0;
        if (!animations || d.reveal.armed != 1) { assert(box_complete((struct desk_box){0, 0, (int)W, (int)H})); break; }
        assert(top < last_top && top >= 0); last_top = top;
        if (top > 0 && count_colour((struct desk_box){0, 0, (int)W, top}, LOGON_COLOUR) != (uint64_t)W * (uint64_t)top) {
            for (int y = 0; y < top; y++) for (int x = 0; x < (int)W; x++)
                if ((screen[(size_t)y * W + (size_t)x] & 0xffffffu) != LOGON_COLOUR) {
                    fprintf(stderr, "reveal frame %u (lock=%d): %d,%d above the strip (top %d) shows %06x; mouse %d,%d presents %u\n", frames, lock, x, y, top,
                            screen[(size_t)y * W + (size_t)x] & 0xffffffu, d.mouse_x, d.mouse_y, fake_presents);
                    for (unsigned j = 0; j < fake_presents && j < 64; j++) fprintf(stderr, "  present %d,%d %ux%u\n", fake_rects[j].dst_x, fake_rects[j].dst_y, fake_rects[j].width, fake_rects[j].height);
                    abort();
                }
        }
        assert(box_complete((struct desk_box){0, top, (int)W, (int)H - top}));
    }
    char line[256]; int n = desk_reveal_line(&d, line, sizeof(line));
    /* Only the pointer is composed after the activation (its save-under). */
    assert(composed_max <= 64u * 64u);
    if (animations) {
        assert(n > 0 && strstr(line, "precomposed_px="));
        unsigned long long rf = 0, ms = 0, pre = 0;
        assert(sscanf(strstr(line, "frames="), "frames=%llu ms=%llu", &rf, &ms) == 2);
        assert(sscanf(strstr(line, "precomposed_px="), "precomposed_px=%llu", &pre) == 1);
        assert(frames >= 11 && frames <= 15 && rf == frames && pre >= (lock ? 300u * 200u : (uint64_t)W * H));
        assert(presented <= (uint64_t)W * H + 8u * 64u * 64u);   /* each row once, the pointer aside */
        printf("REVEAL %s %s", lock ? "unlock" : "logon", line);
    } else assert(frames == 1 && n == 0);
    assert(!d.reveal.precomposed);
    settle(); assert(box_complete((struct desk_box){0, 0, (int)W, (int)H}));
    cleanup();
}
static void reveal_concealed(void)
{
    reveal_concealed_case(1, 0);
    reveal_concealed_case(0, 0);
    reveal_concealed_case(1, 1);
    puts("PASS fx-animfluid round 5 reveal: frames refused at the pointer sync compose the scene concealed; after the RESYNC the strips only present it (each row once), also after an unlock; animations off: one frame");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (getenv("DESKOPEN_ONLY") && !strcmp(getenv("DESKOPEN_ONLY"),"completion")) {
        completion_slices(); return 0;
    }
#ifndef DESKOPEN_PARENT
    if (getenv("DESKOPEN_ONLY") && !strcmp(getenv("DESKOPEN_ONLY"),"starvation")) {
        completion_starvation(); return 0;
    }
    if (getenv("DESKOPEN_ONLY") && !strcmp(getenv("DESKOPEN_ONLY"),"round6-drag")) {
        completion_round6(1); return 0;
    }
    if (getenv("DESKOPEN_ONLY") && !strcmp(getenv("DESKOPEN_ONLY"),"round6-rows")) {
        completion_round6(0); return 0;
    }
    for (unsigned k=0;k<sizeof(completion_round6_more)/sizeof(completion_round6_more[0]);k++)
        if (getenv("DESKOPEN_ONLY") && !strcmp(getenv("DESKOPEN_ONLY"),completion_round6_more[k].name)) {
            completion_round6_more[k].run(); return 0;
        }
    completion_round6(0); completion_round6(1); completion_round6(2);
    for (unsigned k=0;k<sizeof(completion_round6_more)/sizeof(completion_round6_more[0]);k++) completion_round6_more[k].run();
    completion_starvation();
#endif
    reveal_after_logon();
    reveal_concealed();
    playback_after_preparation();
    preparation_liveness();
    completion_slices();
    closing_completion_slices();
    preparing_geometry();
    finish_preparing();
    launched_window_opens_after_its_zoom();
    launch_zoom_hands_over();
    about_and_close();
    placeholder_and_switch();
    drag_across_closing();
    return 0;
}

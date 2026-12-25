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
/* fx-integ13v: the unmodified historical control has preparation only.
 * Current fixtures keep checking fx-uiperf's distinct playback-staging state. */
static int playback_staged(void)
{
#ifdef DESKOPEN_PARENT
    return 0;
#else
    return d.animation.hold.playback_staged;
#endif
}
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
    /* fx-uiperf round 2 (lead decision D1): the open plays from its click
     * and stages its scene in its playback frames (no preparation). */
#ifdef DESKOPEN_PARENT
    assert(d.animation.hold.preparing==1);
#else
    assert(playback_staged() && !d.animation.hold.preparing);
#endif
    /* A producer keeps invalidating the staged scene (its whole box owed
     * again). At the existing motion+extension bound the motion ends and
     * exact content wins. */
    desk_damage_add(&d.animation.hold.todo,d.animation.hold.box,d.width,d.height);
    d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1;
    desk_animation_tick(&d);
    /* (its exact last image frame first: client.c final_cpu) */
    for (unsigned k=0;d.animation.active && k<3;k++) (void)turn();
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
    /* Round 9: a window carried by copy across the completing hold's box
     * ends the hold (what it had not published is debt); the same checks
     * follow the debt to its end. */
    while (d.animation.hold.active || (moving && (d.completion_slicing || d.damage.count))) {
        if (moving && frames==1) {
            desk_move(&d,i,80,120);
            if (!d.copy_pending) fprintf(stderr,"copy refused: valid=%d pd=%u damage=%u power=%d outline=%d order=%llu visible=%d frame=%d,%d\n",d.frame_valid,d.present_damage.count,d.damage.count,d.power.state,d.geometry_outline,(unsigned long long)d.clients[i].order,desk_scene_visible(&d,&d.clients[i]),d.clients[i].frame.x,d.clients[i].frame.y);
            assert(d.copy_pending);
        }
        if (moving && frames==2) { desk_focus(&d,target); desk_animation_finish(&d); }
        if (moving && frames==3 && d.animation.hold.active) assert(!desk_hold_begin(&d,held,1));
        if (!moving) desk_damage_add(&d.damage,held,W,H); /* repeated late damage cannot restart a partial row */
        uint64_t before=d.animation.hold.staged_px; int held_before=d.animation.hold.active;
        d.animation.hold.stage_ns=moving ? 3000000 : 40000000;
        d.animation.hold.rate_px=10000;
        memset(&d.frame_stats,0,sizeof(d.frame_stats));
        d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(frame()); frames++;
        uint64_t cost=completion_clock()-d.now_ns;
        if (cost>maximum) maximum=cost;
        assert(cost<DESK_FRAME_NS && !d.frame_stats.dropped);
        if (d.animation.hold.active) assert(d.animation.hold.staged_px>before);
        else if (moving && !held_before && (d.completion_slicing || d.damage.count)) assert(d.frame_stats.scene_px);   /* the debt shrinks every redraw */
        assert(frames<600);
    }
    if (moving==1) assert(frames>4);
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
/* The same with a debt and no hold. Round 8 had the recovery frame pay it
 * whole (rule 6: 131 ms at 1280x1024 and 100 ns a pixel). fx-animoff (owner
 * decision 2026-12-06, absolute fluidity also without animations): a lost
 * screen is repainted as debt (compositor.c completion_repair_begin), as
 * Windows 98 repaints every invalidated window after a mode change or a
 * full-screen program: every frame within the budget, the screen painted
 * from its top (no garbage above a painted row), and the old debt is part
 * of it (paid with the screen, not left over it). */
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
    unsigned frames=0; uint64_t worst=0, garbage=(uint64_t)W*H;
    while ((d.completion_owed.count || d.completion_repair || d.damage.count || d.present_damage.count) && frames<200) {
        uint64_t cost=round7_frame(); frames++;
        if (cost>worst) worst=cost;
        assert(cost<=DESK_FRAME_NS*13u/16u);   /* compositor.c DESK_HOLD_FRAME_NS */
        uint64_t left=count_colour(ROUND8_FULL,0xff00ffu);
        assert(left<=garbage); garbage=left;
        int first=-1;   /* top first: no garbage above the first row that still shows it */
        for (int y=0;y<(int)H && first<0;y++) for (int x=0;x<(int)W;x++) if ((screen[(size_t)y*W+(size_t)x]&0xffffffu)==0xff00ffu) { first=y; break; }
        if (first>0) assert(box_complete((struct desk_box){0,0,(int)W,first}));
    }
    if (garbage) fprintf(stderr,"round8 scanout (debt): garbage_px=%llu after %u frames\n",(unsigned long long)garbage,frames);
    assert(frames>1 && !garbage && box_complete(ROUND8_FULL) && !d.completion_slicing && !d.completion_owed.count && !d.completion_repair);
    round8_done();
    printf("PASS Round 8 untrusted screen with a debt open: repainted as debt from the top in %u frames, max_us=%llu within the budget, exact scene (fx-animoff)\n",
        frames,(unsigned long long)(worst/1000u));
}
/* Round 9 (sixth ship review): the reviewer's production-path scenarios.
 * DESKOPEN_ONLY=round9-<name> runs one against the frozen Round 8 source. */
/* The lane's frame budget (compositor.c DESK_HOLD_FRAME_NS): 13/16 of the refresh. */
#define ROUND9_BUDGET_NS (DESK_FRAME_NS*13u/16u)
/* The measured price of a pixel carried by a window copy (Round 9; the
 * frozen Round 8 source, built with -DDESKOPEN_ROUND8, has none). */
#ifdef DESKOPEN_ROUND8
#define round9_copy_price() 0ull
#else
#define round9_copy_price() (d.copy_ps)
#endif
/* A distinct pattern a window: a stale row anywhere differs from the scene. */
static void round9_paint(int i, uint32_t gen)
{
    struct desk_client *c=&d.clients[i];
    for (uint32_t r=0;r<c->info.height;r++) {
        uint32_t *p=(uint32_t *)((uint8_t *)c->pixels+(size_t)r*c->info.stride);
        for (uint32_t col=0;col<c->info.width;col++)
            p[col]=(((gen+1u)*0x9e3779b1u)^(r*0x010305u)^(col*0x070b0du)^((uint32_t)i<<20))&0xfefefeu;
    }
}
static int round9_window(int channel, unsigned w, unsigned h, int x, int y, uint32_t gen)
{
    int i=launched_slot(channel); create(i,channel+1,w,h); round9_paint(i,gen); damage(i); settle();
    desk_move(&d,i,x,y); settle();
    return i;
}
/* Pixels of the screen that are not the scene (an oracle composition),
 * inside `box` and (if asked) outside it. */
static uint64_t round9_wrong(struct desk_box box, uint64_t *outside)
{
    uint32_t *want=calloc((size_t)W*H,4); struct desktop *o=malloc(sizeof(d)); assert(want && o);
    *o=d; o->pixels=want;
    desk_composite(o,ROUND8_FULL);
    uint64_t in=0, out=0;
    for (int y=0;y<(int)H;y++) for (int x=0;x<(int)W;x++) {
        if (x>=d.mouse_x-40 && x<=d.mouse_x+40 && y>=d.mouse_y-40 && y<=d.mouse_y+40) continue;   /* the pointer is not the scene's */
        if ((want[(size_t)y*W+(size_t)x]&0xffffffu)==(screen[(size_t)y*W+(size_t)x]&0xffffffu)) continue;
        if (x>=box.x && x<box.x+box.w && y>=box.y && y<box.y+box.h) in++; else out++;
    }
    free(o); free(want);
    if (outside) *outside=out;
    return in;
}
static int round9_pending(void)
{
    return d.animation.active || d.animation.hold.active || d.completion_slicing || d.damage.count ||
        d.move_damage.count || d.present_damage.count || d.copy_pending;
}
/* Every refresh until nothing is pending; each within the lane's frame
 * budget (DESK_HOLD_FRAME_NS, 13/16 of the refresh). */
static unsigned round9_drain(const char *name, uint64_t *maximum)
{
    unsigned frames=0, over=0;
    while (round9_pending()) {
        uint64_t cost=round7_frame(); frames++;
        if (cost>*maximum) *maximum=cost;
        if (cost>=ROUND9_BUDGET_NS) {
            over++;
            fprintf(stderr,"round9 %s: frame %u work_us=%llu scene_px=%llu\n",name,frames,
                (unsigned long long)(cost/1000u),(unsigned long long)d.frame_stats.scene_px);
        }
        assert(frames<3000);
    }
    assert(!over);
    return frames;
}
/* With nothing pending the screen is the scene: no settle in between, a
 * row a hold or the debt forgot stays wrong. */
static void round9_exact(const char *name)
{
    uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
    if (in) fprintf(stderr,"round9 %s: %llu pixels are not the scene with nothing pending\n",name,(unsigned long long)in);
    assert(!round9_pending() && !in && !out);
}
/* F1: a restore out of its taskbar button begins while repaint is pending
 * inside the box of its path: completion debt of the window under the path
 * (0), or that window's ordinary repaint not yet drawn (1). The restore's
 * hold presents only what changed; the pending rows are part of that. */
static void completion_round9_restore(int plain)
{
    W=1280; H=1024; setup(); settle();
    int b=round9_window(12,300,200,43,54,1);
    int a=round9_window(14,500,350,40,(int)H-560,2);
    desk_minimize(&d,b); settle();
    assert(d.clients[b].minimized && box_complete(ROUND8_FULL));
    completion_pixel_ns=100; d.time_ns=completion_clock;
    struct desk_box held=desk_outer(&d.clients[a]);
    if (plain!=1) {
        /* A motion replaced before its commit leaves its box owed. */
        d.animation.client=a;
        assert(desk_hold_begin(&d,held,1)); d.animation.active=1;
        d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
        desk_hold_commit(&d); d.animation.active=0; d.animation.client=-1;
        round9_paint(a,77); damage(a);   /* the window's program repaints it: rows still owed, rationed with the debt */
        assert(round7_frame()<ROUND9_BUDGET_NS);
        assert(d.completion_owed.count && d.completion_slicing && round9_wrong(held,NULL));
    } else if (plain==1) { round9_paint(a,78); damage(a); assert(d.damage.count); }
    desk_minimize(&d,b);   /* restore B out of its taskbar button */
    struct desk_hold *h=&d.animation.hold; struct desk_box in;
    assert(!d.clients[b].minimized && d.animation.active && h->active && h->partial && desk_intersect(h->box,held,&in));
    uint64_t maximum=0;
    if (plain==2) {
        /* the restored window's program places it elsewhere while the hold prepares, and the window under the path repaints */
        (void)round7_frame();
        desk_move(&d,b,700,300); round9_paint(a,79); damage(a);
    }
    static const char *names[]={"restore over a debt","restore over a pending repaint","restore of a window placed elsewhere meanwhile"};
    unsigned frames=round9_drain(names[plain],&maximum);
    round9_exact(names[plain]);
    round8_done();
    printf("PASS Round 9 restore out of the taskbar button over %s: frames=%u max_us=%llu, every frame within the budget, no pixel left stale\n",
        plain==2 ? "a window, placed elsewhere while its hold prepares" : plain ? "a window whose repaint is pending" : "a window whose rows are owed",frames,(unsigned long long)(maximum/1000u));
}
static void completion_round9_restore_debt(void) { completion_round9_restore(0); }
static void completion_round9_restore_damage(void) { completion_round9_restore(1); }
static void completion_round9_restore_placed(void) { completion_round9_restore(2); }
/* A restored window its program moves a few pixels while its hold is
 * still preparing (the motion never played: the window is not on the
 * screen, and a copy would carry what is behind it). The copy planned for
 * that move is given up and the hold stays, as in round 8; the scene is
 * completed inside the hold, in slices. */
static void completion_round9_restore_nudged(void)
{
    W=1280; H=1024; setup(); settle();
    (void)round9_window(14,500,350,380,280,2);
    int b=round9_window(12,300,200,400,300,1);
    desk_minimize(&d,b); settle();
    assert(d.clients[b].minimized && box_complete(ROUND8_FULL));
    completion_pixel_ns=100; d.time_ns=completion_clock;
    desk_minimize(&d,b);
    (void)round7_frame();
    /* fx-uiperf round 2 (lead decision D1): the restore plays from its click
     * and stages its scene in its playback frames; its window is still not
     * on the screen (its image moves out of the taskbar button), so a copy
     * would still carry what is behind it. */
    assert(d.animation.active && d.animation.hold.active && (d.animation.hold.preparing || playback_staged()));
    desk_move(&d,b,d.clients[b].frame.x+6,d.clients[b].frame.y+4);
    assert(d.copy_pending);
    uint64_t maximum=round7_frame();
    /* fx-uiperf round 2 (D1): the copy meets an at-end hold whose motion
     * already plays, so the motion ends (motion_end_now) and the completion
     * rule decides, as for any drag over a hold with rows owed: the hold
     * absorbs the copy, or gives way when the copy can carry what the screen
     * shows there (completion_release_fits). The parent's preparing hold
     * always absorbed it. Either way the frame stays within its budget and
     * the scene ends exact (round9_exact). */
    int stayed=d.animation.hold.active;
    assert(!d.copy_pending && maximum<ROUND9_BUDGET_NS);
    unsigned frames=1+round9_drain("restored window moved while its hold prepares",&maximum);
    assert(!stayed || frames>4);
    round9_exact("restored window moved while its hold prepares");
    round8_done();
    /* fx-uiperf round 3 (review nit): the line says which branch ran */
    printf("PASS Round 9 restored window moved 6 pixels by its program while its hold prepares: %s, frames=%u max_us=%llu, exact scene\n",
           stayed ? "the hold stays" : "the hold gives way to the copy",frames,(unsigned long long)(maximum/1000u));
}
/* F1, the same loss when the hold's box grows: the restored window's
 * program gives it a new frame while its hold is active (no copy: the
 * window is not on the screen), the box grows around the new place and
 * freezes a third window whose repaint was pending there. The partial
 * commit presents those rows with what changed. Found by
 * window_model_test.c (batch16, sequence 2: a task button under the grown
 * box stayed old). */
static void completion_round9_restore_grown(void)
{
    W=1280; H=1024; setup(); settle();
    int b=round9_window(12,300,200,43,54,1);
    int c=round9_window(16,300,200,420,700,3);
    desk_minimize(&d,b); settle();
    assert(d.clients[b].minimized && box_complete(ROUND8_FULL));
    completion_pixel_ns=100; d.time_ns=completion_clock;
    desk_minimize(&d,b);   /* restore B out of its taskbar button */
    struct desk_hold *h=&d.animation.hold; struct desk_box in, was=h->box, far=desk_outer(&d.clients[c]);
    assert(!d.clients[b].minimized && d.animation.active && h->active && h->partial && !desk_intersect(was,far,&in));
    uint64_t maximum=round7_frame();
    round9_paint(c,81); damage(c);   /* the third window repaints: pending, outside the hold */
    assert(d.damage.count);
    {   /* a resizable window, as its CREATE would declare it */
        struct desk_client *w=&d.clients[b];
        w->resizable=1; w->min_width=w->min_height=64; w->max_width=w->max_height=4096; w->step_width=w->step_height=1;
    }
    struct desk_box f=d.clients[b].frame; f.x=760; f.y=400;
    desk_resize(&d,b,f);             /* B's program places it elsewhere in the same refresh */
    assert(d.clients[b].frame.x==760 && !d.copy_pending);
    uint64_t cost=round7_frame(); if (cost>maximum) maximum=cost;
    assert(h->active && h->partial && h->box.w>was.w && desk_intersect(h->box,far,&in) && in.w==far.w && in.h==far.h);
    unsigned frames=2+round9_drain("restore whose box grows over a pending repaint",&maximum);
    round9_exact("restore whose box grows over a pending repaint");
    round8_done();
    printf("PASS Round 9 restore out of the taskbar button, window placed elsewhere by its program, box grown over a window whose repaint is pending: frames=%u max_us=%llu, no pixel left stale\n",frames,(unsigned long long)(maximum/1000u));
}
/* F2: a second window's first frame comes while the first one's open zoom
 * plays over its place (a program's dialog then its main window, two
 * launches in a row). It gets no hold and no motion (client.c
 * animation_start_held); it appears in slices within the budget, never in
 * one frame composing it whole (760x520: 47 ms at 100 ns a pixel). */
static void completion_round9_second_open(void)
{
    static const struct { unsigned sw, sh, aw, ah, bw, bh, at; } cases[]={
        {1280,1024,320,240,760,520,5},{1280,1024,640,480,760,520,11},{1280,1024,640,480,1000,700,8},{1024,768,640,480,760,520,14}};
    for (unsigned q=0;q<sizeof(cases)/sizeof(cases[0]);q++) {
        W=cases[q].sw; H=cases[q].sh; setup(); settle();
        completion_pixel_ns=100; d.time_ns=completion_clock;
        int a=launched_slot(10); create(a,11,cases[q].aw,cases[q].ah); round9_paint(a,2); damage(a);
        uint64_t maximum=0;
        for (unsigned n=0;n<cases[q].at;n++) { uint64_t cost=round7_frame(); assert(cost<ROUND9_BUDGET_NS); }
        struct desk_box in;
        assert(d.animation.active && d.animation.hold.active);   /* A's zoom plays */
        int b=launched_slot(12); create(b,13,cases[q].bw,cases[q].bh); round9_paint(b,3);
        assert(desk_intersect(d.animation.hold.box,desk_outer(&d.clients[b]),&in));
        damage(b);
        assert(!d.animation.active && !d.clients[b].animated);   /* shown at once: no motion of its own */
        unsigned frames=round9_drain("second window during the first one's zoom",&maximum);
        assert(frames>1);
        round9_exact("second window during the first one's zoom");
        round8_done();
        printf("PASS Round 9 window %ux%u shown without a motion %u refreshes into the open of a %ux%u window (%ux%u): frames=%u max_us=%llu, every frame within the budget, exact scene\n",
            cases[q].bw,cases[q].bh,cases[q].at,cases[q].aw,cases[q].ah,cases[q].sw,cases[q].sh,frames,(unsigned long long)(maximum/1000u));
    }
}
/* F2, the rest of its class: a window that goes without a motion. (0) A
 * large window is minimised during another's open zoom over it (no image
 * of it fits a refresh: it goes at once). (1) A window that appeared at
 * once is closed: it goes at once too. (2) A minimised window is closed:
 * nothing at its old place changes, so nothing there is composed. */
static void completion_round9_gone(int what)
{
    static const char *names[]={"large window minimised during another's open zoom","window that appeared at once, closed","minimised window closed"};
    W=1280; H=1024; setup(); settle();
    int b=-1;
    if (what!=1) b=round9_window(12,760,520,60,80,1);
    if (what==2) { desk_minimize(&d,b); settle(); assert(d.clients[b].minimized); }
    completion_pixel_ns=100; d.time_ns=completion_clock;
    uint64_t maximum=0, composed=0; unsigned frames=0;
    if (what==0) {
        int a=launched_slot(10); create(a,11,640,480); round9_paint(a,2); damage(a);
        unsigned n=0, playing=0;
        while (playing<3) {
            (void)round7_frame(); n++; assert(n<400);
            if (d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) playing++;
        }
        struct desk_box in;
        assert(desk_intersect(d.animation.hold.box,desk_outer(&d.clients[b]),&in));
        desk_minimize(&d,b);
        assert(d.clients[b].minimized && !d.animation.active);
    } else if (what==1) {
        int a=launched_slot(10); create(a,11,320,240); round9_paint(a,2); damage(a);
        for (unsigned n=0;n<5;n++) (void)round7_frame();
        assert(d.animation.active && d.animation.hold.active);
        b=launched_slot(12); create(b,13,760,520); round9_paint(b,3); damage(b);
        assert(!d.clients[b].animated);
        (void)round9_drain(names[what],&maximum);
        round9_exact(names[what]);
        desk_drop_client(&d,b);
        assert(!d.animation.active && !d.animation.hold.active);
    } else {
        struct desk_box o=desk_outer(&d.clients[b]), bar=desk_taskbar(&d);
        desk_drop_client(&d,b);
        while (round9_pending()) {
            uint64_t cost=round7_frame(); frames++; assert(frames<600);
            if (cost>maximum) maximum=cost;
            composed+=d.frame_stats.scene_px;
        }
        if (composed>(uint64_t)bar.w*(uint64_t)bar.h)
            fprintf(stderr,"round9 %s: %llu pixels composed (the window's box is %dx%d, the taskbar %dx%d)\n",names[what],
                (unsigned long long)composed,o.w,o.h,bar.w,bar.h);
        assert(composed<=(uint64_t)bar.w*(uint64_t)bar.h && maximum<ROUND9_BUDGET_NS);
    }
    if (what!=2) { frames=round9_drain(names[what],&maximum); assert(frames>1); }
    round9_exact(names[what]);
    round8_done();
    printf("PASS Round 9 %s: frames=%u max_us=%llu, every frame within the budget, exact scene\n",names[what],frames,(unsigned long long)(maximum/1000u));
}
static void completion_round9_gone_minimise(void) { completion_round9_gone(0); }
static void completion_round9_gone_close(void) { completion_round9_gone(1); }
static void completion_round9_gone_minimised(void) { completion_round9_gone(2); }
/* F3: a 640x480 window is opened with a late paint and dragged at once,
 * 120 refreshes (round7-drag, every pixel followed). It keeps its screen
 * copy in every refresh; its late paint is paid beside the copy with the
 * frame time the copy leaves, priced by what the frame does (the ring it
 * composes, the pixels it carries at the copy's measured price), and the
 * copy frames teach the debt's rate. Round 8 priced the carried window at
 * the image rate and learned nothing from copy frames: the old picture
 * stayed for 40 refreshes with half of each idle. `copy_ns`: what the
 * display's copy costs a byte in this model (2: a CPU copy within the
 * frame buffer; 0: an engine that moves the window for nothing).
 * `dearer_at`: the refresh from which a copy that cost nothing costs 2 ns
 * a byte (the engine gives way to the CPU copy). The frame that meets the
 * dearer copy was planned with the old price; the next ones are planned
 * with the new one at once, not approached by a quarter a frame, so they
 * are back inside completion's own time (the budget less the 4 ms kept
 * for the rest of the frame, compositor.c DESK_HOLD_OTHER_NS). */
static uint64_t round9_copy_ns=2;
static uint64_t round9_clock(void)
{ return d.now_ns+d.frame_stats.scene_px*completion_pixel_ns+d.frame_stats.copy_bytes*round9_copy_ns; }
static void completion_round9_drag(uint64_t copy_ns, unsigned limit, unsigned dearer_at)
{
    W=1280; H=1024; setup(); settle();
    int i=launched_slot(10); create(i,11,640,480); round9_paint(i,1);
    completion_pixel_ns=100; round9_copy_ns=copy_ns; d.time_ns=round9_clock;
    damage(i); round9_paint(i,2); damage(i);   /* late damage over the prefilled opening image */
    d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
    d.now_ns+=DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
    assert(!d.animation.active && d.animation.hold.active && d.animation.hold.todo.count);
    (void)round7_frame();   /* completion's first redraw */
    assert(d.completion_slicing);
    int x=d.clients[i].frame.x, y=d.clients[i].frame.y;
    unsigned stale=0, last_stale=0, trail=0, last_trail=0, copies=0, over=0, worst_at=0, late=0; uint64_t worst=0, price=0;
    for (unsigned k=1;k<=120;k++) {
        if (dearer_at && k==dearer_at) { assert(d.completion_slicing); copy_ns=round9_copy_ns=2; }
        desk_move(&d,i,x+3*(int)k,y+(int)k);
        copies+=d.copy_pending!=0;
        int owed=d.completion_slicing;
        memset(&d.frame_stats,0,sizeof(d.frame_stats));
        d.now_ns+=DESK_FRAME_NS; desk_animation_tick(&d); d.next_frame_ns=d.now_ns;
        assert(frame());
        uint64_t cost=d.frame_stats.scene_px*completion_pixel_ns+d.frame_stats.copy_bytes*copy_ns;
        if (cost>worst) { worst=cost; worst_at=k; }
        if (dearer_at && k==dearer_at) assert(cost<DESK_FRAME_NS);   /* (planned before the dearer copy was met) */
        else if (cost>=ROUND9_BUDGET_NS) over++;
        if (dearer_at && k>dearer_at && owed && cost>ROUND9_BUDGET_NS-4000000ull) {
            late++;
            fprintf(stderr,"round9 drag: refresh %u, %u after the copy became dearer, work_us=%llu with a debt open (completion's time is %llu)\n",
                k,k-dearer_at,(unsigned long long)(cost/1000u),(unsigned long long)((ROUND9_BUDGET_NS-4000000ull)/1000u));
        }
        /* the window is where the pointer put it, in every refresh */
        assert(d.clients[i].frame.x==x+3*(int)k && d.clients[i].frame.y==y+(int)k);
        uint64_t out=0, in=round9_wrong(desk_outer(&d.clients[i]),&out);
        if (in || out) { stale++; last_stale=k; }
        if (out) { trail++; last_trail=k; }
        if (k==30) price=round9_copy_price();
    }
    if (last_stale>limit || last_trail>8 || copies!=120 || over)
        fprintf(stderr,"round9 drag (copy %llu ns a byte): stale refreshes=%u/120 (last %u, limit %u), with stale pixels outside the window=%u (last %u), copies planned=%u/120, frames over the budget=%u, longest frame %u work_us=%llu, copy price %llu ps a pixel\n",
            (unsigned long long)copy_ns,stale,last_stale,limit,trail,last_trail,copies,over,worst_at,(unsigned long long)(worst/1000u),(unsigned long long)price);
    assert(copies==120 && !over && !late && last_stale<=limit && last_trail<=8);
    /* The price of a carried pixel is what this display's copies cost
     * (DESK_COPY_BYTES_PX bytes at copy_ns each), learnt from the frames. */
    uint64_t real=DESK_COPY_BYTES_PX*copy_ns*1000ull;
    if (copy_ns) assert(price>=real-real/8u && price<=real+real/8u);
    else assert(price && price<=2000u);
    round8_done();
    printf("PASS Round 9 window dragged right after its open with a late paint (copy %s%llu ns a byte): stale refreshes=%u/120 (none after %u), copies=120/120, max_us=%llu, copy price learnt %llu ps a pixel\n",
        dearer_at ? "0 then " : "",(unsigned long long)copy_ns,stale,last_stale,(unsigned long long)(worst/1000u),(unsigned long long)price);
}
static void completion_round9_dragtrail(void) { completion_round9_drag(2,20,0); }
static void completion_round9_drag_engine(void) { completion_round9_drag(0,8,0); }
static void completion_round9_drag_dearer(void) { completion_round9_drag(0,20,3); }
/* F3, the other side: the same window put 300 pixels away in one move
 * while its hold completes (its program places it, the pointer jumps). A
 * copy frame would compose the whole place it leaves at once; the copy is
 * given up for the hold, as in round 8, and every frame stays inside the
 * budget. */
static void completion_round9_drag_jump(void)
{
    W=1280; H=1024; setup(); settle();
    int i=launched_slot(10); create(i,11,640,480); round9_paint(i,1);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    damage(i); round9_paint(i,2); damage(i);
    d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
    d.now_ns+=DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
    assert(!d.animation.active && d.animation.hold.active && d.animation.hold.todo.count);
    (void)round7_frame();
    assert(d.completion_slicing && d.animation.hold.active);
    desk_move(&d,i,d.clients[i].frame.x+300,d.clients[i].frame.y+200);
    assert(d.copy_pending);
    uint64_t maximum=0;
    unsigned frames=round9_drain("window put 300 pixels away while its hold completes",&maximum);
    assert(frames>4);
    round9_exact("window put 300 pixels away while its hold completes");
    round8_done();
    printf("PASS Round 9 window put 300 pixels away in one move while its hold completes: frames=%u max_us=%llu, every frame within the budget, exact scene\n",
        frames,(unsigned long long)(maximum/1000u));
}
/* F4: the screen stops being trusted while a hold is still preparing its
 * motion (0: an open, 1: a restore out of the taskbar button; `how` as in
 * round8-scanout: the end of a display lease, a failed engine). The
 * recovery frame repaints everything; nothing of the hold's frozen image
 * may be kept, because the display shows none of it. */
static void completion_round9_loss(int restore)
{
    for (int how=0;how<2;how++) {
        W=1280; H=1024; setup(); settle();
        int i;
        if (restore) {
            i=round9_window(10,640,480,200,160,1);
            desk_minimize(&d,i); settle(); assert(d.clients[i].minimized);
            completion_pixel_ns=100; d.time_ns=completion_clock;
            desk_minimize(&d,i);
        } else {
            i=launched_slot(10); create(i,11,640,480); round9_paint(i,1);
            completion_pixel_ns=100; d.time_ns=completion_clock;
            damage(i);
        }
        (void)round7_frame();
        struct desk_box box=d.animation.hold.box;
        /* fx-uiperf round 2 (D1): the motion plays from its click and stages
         * its scene in its playback frames; the loss comes in its first
         * refresh with the hold's frozen image on the screen, as it came
         * during the parent's preparation. */
        assert(d.animation.active && d.animation.hold.active && (d.animation.hold.preparing || playback_staged()));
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
        (void)round7_frame();
        uint64_t garbage=count_colour(ROUND8_FULL,0xff00ffu);
        unsigned frames=1, shown=0;
        while (round9_pending()) {
            (void)round7_frame(); frames++; assert(frames<600);
            if (count_colour(ROUND8_FULL,0xff00ffu)) shown=frames;
        }
        if (garbage || shown)
            fprintf(stderr,"round9 loss while a %s prepares (%s): garbage_px=%llu after the recovery frame (hold box %dx%d), on the screen until refresh %u\n",
                restore ? "restore" : "open",how ? "engine" : "lease",(unsigned long long)garbage,box.w,box.h,shown);
        assert(!garbage && !shown);
        round9_exact("loss while a hold prepares");
        round8_done();
        printf("PASS Round 9 untrusted screen while %s prepares (%s): the recovery frame leaves no pixel of the lost screen, exact scene\n",
            restore ? "a restore" : "an open",how ? "failed engine" : "end of a display lease");
    }
}
static void completion_round9_loss_open(void) { completion_round9_loss(0); }
static void completion_round9_loss_restore(void) { completion_round9_loss(1); }
/* Round 10 (seventh ship review): the reviewer's production-path scenarios.
 * DESKOPEN_ONLY=round10-<name> runs one against the frozen Round 9 source. */
/* The present calls of the last frame that are the whole output from the
 * desktop's own surface: what the kernel takes as a desktop frame
 * (src/kernel/proc/grants.c grant_present, full_frame). */
static unsigned round10_repaired, round10_single;   /* fx-animoff: recoveries of each kind */
static unsigned round10_whole(void)
{
    unsigned whole=0;
    for (unsigned k=0;k<fake_presents && k<64;k++) {
        const struct ciuki_rect *r=&fake_rects[k];
        if (fake_present_surfaces[k]==d.output && !r->src_x && !r->src_y && !r->dst_x && !r->dst_y && r->width==W && r->height==H) whole++;
    }
    return whole;
}
/* A desktop on display generation 7 with a small window, and a 640x480
 * window in one of the states a motion goes through. */
static const char *const round10_states[]={"an open prepares","an open plays","a minimise plays","a close plays","an open's hold completes","a debt is owed","a minimise is in its first refresh","a close is in its first refresh"};
#define ROUND10_STATES 8u
static void round10_state(unsigned s)
{
    setup(); desk_accel_reset(&d,7); settle();
    int b=round9_window(12,300,200,(int)W-340,(int)H-330,1), a=-1;
    if (s==2 || s==3 || s==6 || s==7) a=round9_window(14,640,480,200,150,2);
    completion_pixel_ns=100; d.time_ns=completion_clock;
    unsigned n=0, playing=0;
    if (s==0 || s==1 || s==4) { a=launched_slot(10); create(a,11,640,480); round9_paint(a,2); damage(a); }
    if (s==4) { round9_paint(a,3); damage(a); }   /* late damage over the prefilled opening image */
    if (s==0) (void)round7_frame();
    if (s==2 || s==6) desk_minimize(&d,a);
    if (s==3 || s==7) desk_drop_client(&d,a);
    if (s>=6) (void)round7_frame();
    if (s>=1 && s<=3) while (playing<3 && n<400) { (void)round7_frame(); n++; if (d.animation.active && !d.animation.hold.preparing) playing++; }
    if (s==4) {
        d.now_ns=d.animation.stats.click_ns+DESK_ANIM_NS+DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d);
        d.now_ns+=DESK_ANIM_EXTEND_NS+1; desk_animation_tick(&d); (void)round7_frame();
    }
    if (s==5) {
        struct desk_box held=desk_outer(&d.clients[b]);
        d.animation.client=b; assert(desk_hold_begin(&d,held,1)); d.animation.active=1;
        d.animation.hold.stage_ns=3000000; d.animation.hold.rate_px=30000;
        desk_hold_commit(&d); d.animation.active=0; d.animation.client=-1;
        (void)round7_frame();
    }
    if (s>=6) assert(d.animation.active && d.animation.hold.active);
    /* fx-uiperf round 2 (D1): state 0 is the open's first refresh, its scene
     * still being staged (in playback since D1, in preparation before). */
    if (s==0) assert(d.animation.active && d.animation.hold.active && (d.animation.hold.preparing || playback_staged()));
    if (s>=1 && s<=3) assert(playing==3 && d.animation.active && !d.animation.hold.preparing);
    if (s==4) assert(!d.animation.active && d.animation.hold.active);
    if (s==5) assert(!d.animation.active && !d.animation.hold.active && d.completion_slicing);
}
/* The frame after the display stopped showing the desktop. Round 10: one
 * call of the whole output, nothing of the lost screen left; then the exact
 * scene. fx-animoff (owner decision 2026-12-06: no frame over the refresh,
 * also without animations): outside a motion or hold the lost screen is
 * repainted as debt (compositor.c completion_repair_begin), the way Windows
 * 98 repaints every invalidated window after a mode change or the end of a
 * full-screen program (WM_NCPAINT, WM_ERASEBKGND, then WM_PAINT when the
 * queue is idle), so the recovery is either the Round 10 single frame
 * (a motion or hold: rule 6) or a repair in which every frame stays within
 * the budget, the lost screen shrinks from the top, and, while the kernel
 * waits for its mode confirmation (generation_frame,
 * src/kernel/core/display.c display_frame_complete), exactly one present
 * call of the whole output arrives once the repair ends, far within the
 * kernel's 10 s watchdog. Then the exact scene. */
static int round10_recovery(const char *what, const char *state, unsigned extra)
{
    int anim=d.animation.active, hold=d.animation.hold.active, preparing=d.animation.hold.preparing;
    int marked=d.generation_frame;
    for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;   /* the display shows nothing of the desktop */
    memset(&d.frame_stats,0,sizeof(d.frame_stats));
    d.now_ns+=DESK_FRAME_NS; desk_animation_tick(&d); d.next_frame_ns=d.now_ns; assert(frame());
    unsigned calls=fake_presents, whole=round10_whole();
    uint64_t largest=0, garbage=count_colour(ROUND8_FULL,0xff00ffu);
    for (unsigned k=0;k<calls && k<64;k++) if ((uint64_t)fake_rects[k].width*fake_rects[k].height>largest) largest=(uint64_t)fake_rects[k].width*fake_rects[k].height;
    int repair=d.completion_repair!=0, bad=0;
    if (!repair) bad=whole!=1 || garbage;
    else {
        /* the repair: the first frame and each one after it within the budget */
        unsigned frames=1, wholes=whole, mark_frame=marked && !d.generation_frame ? 1u : 0u;
        uint64_t worst=completion_work(), left=garbage;
        while ((d.completion_repair || d.generation_frame) && frames<600u) {
            uint64_t cost=round7_frame(); frames++;
            if (cost>worst) worst=cost;
            wholes+=round10_whole();
            if (marked && !mark_frame && !d.generation_frame) mark_frame=frames;
            uint64_t now=count_colour(ROUND8_FULL,0xff00ffu);
            if (now>left) { bad=1; fprintf(stderr,"round10 %s %ux%u while %s: the lost screen grew from %llu to %llu px in repair frame %u\n",what,W,H,state,(unsigned long long)left,(unsigned long long)now,frames); }
            left=now;
            int first=-1;   /* from the top: nothing lost above the first row that still shows it */
            for (int y=0;y<(int)H && first<0;y++) for (int x=0;x<(int)W;x++) if ((screen[(size_t)y*W+(size_t)x]&0xffffffu)==0xff00ffu) { first=y; break; }
            if (first>0 && !box_complete((struct desk_box){0,0,(int)W,first})) { bad=1; fprintf(stderr,"round10 %s %ux%u while %s: rows above %d are not the scene in repair frame %u\n",what,W,H,state,first,frames); }
        }
        if (worst>ROUND9_BUDGET_NS || left || d.completion_repair || (marked && (wholes!=1 || d.generation_frame))) {
            bad=1;
            fprintf(stderr,"round10 %s %ux%u while %s (+%u ms): repair of %u frames, worst %llu us, %llu px lost left, %u whole-output calls (marked %d, confirmed at frame %u)\n",
                what,W,H,state,extra,frames,(unsigned long long)(worst/1000u),(unsigned long long)left,wholes,marked,mark_frame);
        }
    }
    if (bad && !repair) fprintf(stderr,"round10 %s %ux%u while %s (+%u ms; anim=%d hold=%d preparing=%d): the frame after it has %u whole-output calls in %u (largest %llu px), garbage_px=%llu\n",
        what,W,H,state,extra,anim,hold,preparing,whole,calls,(unsigned long long)largest,(unsigned long long)garbage);
    unsigned frames=0;
    while (round9_pending()) { (void)round7_frame(); frames++; assert(frames<3000); }
    uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
    if (in || out) { bad=1; fprintf(stderr,"round10 %s %ux%u while %s: %llu pixels are not the scene with nothing pending\n",what,W,H,state,(unsigned long long)(in+out)); }
    if (repair) round10_repaired++; else round10_single++;
    round8_done();
    return bad;
}
/* P1: the display mode is set to another colour depth or refresh rate at
 * the same resolution (desktop.c display_poll: desk_accel_reset for the
 * new generation; with a new layout, desk_display_relayout first) while a
 * window opens, minimises or closes. The kernel confirms the mode only
 * when one present call covers the whole framebuffer
 * (src/kernel/core/display.c display_frame_complete) and restores the
 * previous mode after 10 s without one (display_watchdog_poll). The mode
 * set is a synchronous call of the desktop: `extra` is the time it took. */
static void completion_round10_modeset(void)
{
    static const struct { unsigned w, h; } sizes[]={{1024,768},{1280,1024}};
    static const unsigned extras[]={0,100,400};
    static const char *const before[]={"a minimise begins before the frame (new layout)","a close begins before the frame (new layout)","an open begins before the frame (new layout)","an open plays (new layout)"};
    unsigned rows=0;
    for (unsigned q=0;q<2;q++) {
        unsigned failed=0;
        for (unsigned e=0;e<3;e++) for (unsigned s=0;s<ROUND10_STATES+4u;s++) {
            W=sizes[q].w; H=sizes[q].h;
            int a=-1;
            if (s<ROUND10_STATES) round10_state(s);
            else if (s==ROUND10_STATES+3u) round10_state(1);
            else {
                setup(); desk_accel_reset(&d,7); settle();
                (void)round9_window(12,300,200,(int)W-340,(int)H-330,1);
                if (s<ROUND10_STATES+2u) a=round9_window(14,640,480,200,150,2);
                completion_pixel_ns=100; d.time_ns=completion_clock;
            }
            d.now_ns+=(uint64_t)extras[e]*1000000ull; desk_animation_tick(&d);
            if (s>=ROUND10_STATES) desk_display_relayout(&d,W,H);
            desk_accel_reset(&d,d.accel_generation+1u);
            if (s==ROUND10_STATES) desk_minimize(&d,a);
            if (s==ROUND10_STATES+1u) { desk_animate_close(&d,a); desk_drop_client(&d,a); }
            if (s==ROUND10_STATES+2u) { a=launched_slot(10); create(a,11,640,480); round9_paint(a,2); damage(a); }
            failed+=(unsigned)round10_recovery("mode set",s<ROUND10_STATES ? round10_states[s] : before[s-ROUND10_STATES],extras[e]); rows++;
        }
        assert(!failed);
    }
    printf("PASS Round 10 mode set at the same resolution during a window motion: %u states (open preparing and playing, minimise and close in their first refresh and playing, hold completing, debt, new layout; 1024x768 and 1280x1024; the call taking 0, 100, 400 ms): %u recover in one present call of the whole output, %u are repaired as debt within the budget and confirm the mode with one whole-output call (fx-animoff), exact scene\n",rows,round10_single,round10_repaired);
    round10_single=round10_repaired=0;
}
/* P1, the other frames that repaint a screen holding nothing of the
 * desktop: the end of a display lease (client.c desk_v3_revoke: generation
 * 0, then the display's own), an engine that failed (engine_failed and
 * flip_reset leave this state: scanout not trusted, the whole screen
 * damaged, a CPU frame) and the display watchdog after refused frames
 * (desk_display_watchdog: display_repaint). Each is one call too. */
static void completion_round10_loss(void)
{
    static const struct { unsigned w, h; } sizes[]={{1024,768},{1280,1024}};
    static const char *const hows[]={"end of a display lease","failed engine","display watchdog"};
    unsigned rows=0;
    for (unsigned q=0;q<2;q++) {
        unsigned failed=0;
        for (unsigned how=0;how<3;how++) for (unsigned s=0;s<ROUND10_STATES;s++) {
            W=sizes[q].w; H=sizes[q].h; round10_state(s);
            if (how==0) {
                d.v3_lease_state=1; d.v3_lease_window=0x7ffffff0u; d.v3_lease_pid=0; d.v3_lease=NULL;
                desk_v3_revoke(&d);
                assert(!d.v3_lease_state && d.frame_valid && !d.scanout_valid);
            } else if (how==1) {
                d.scanout_valid=0; d.restore_cpu_frame=1; d.cursor_dirty=1;
                desk_damage_add(&d.damage,ROUND8_FULL,W,H);
            } else {
                int (*present)(int, int, const struct ciuki_rect *)=d.ops.present;
                d.ops.present=round7_refuse;
                for (unsigned k=0;k<DESK_REFUSED_FRAMES;k++) {
                    memset(&d.frame_stats,0,sizeof(d.frame_stats));
                    desk_damage_add(&d.damage,(struct desk_box){0,0,16,16},W,H);   /* (something to present in every one) */
                    d.now_ns+=DESK_FRAME_NS; d.next_frame_ns=d.now_ns; assert(desk_redraw(&d)<0);
                }
                assert(desk_display_refused(&d));
                char line[256];
                d.now_ns+=DESK_DISPLAY_WATCHDOG_NS+DESK_FRAME_NS;
                (void)desk_display_watchdog(&d,d.now_ns,line,sizeof(line));
                assert(strstr(line,"display-watchdog") && !d.frame_valid);
                d.ops.present=present;
            }
            failed+=(unsigned)round10_recovery(hows[how],round10_states[s],0); rows++;
        }
        assert(!failed);
    }
    printf("PASS Round 10 screen lost during a window motion (end of a display lease, failed engine, display watchdog): %u states: %u recover in one present call of the whole output, %u are repaired as debt within the budget (fx-animoff), exact scene\n",rows,round10_single,round10_repaired);
    round10_single=round10_repaired=0;
}
/* P2: a window lying under two others is dragged by the screen copy, nine
 * pixels a refresh, across the box of a window that is being minimised
 * without an image (its hold freezes the box until the scene without it
 * is staged). The copy carries only what it can prove on the screen; the
 * rest of the place the window reaches is composed. */
static void completion_round10_dragmin(void)
{
    static const struct { unsigned sw, sh; int steps, twice, vx; unsigned mw, mh; } cases[]={
        {1280,1024,8,1,-6,500,350},{1280,1024,3,1,-6,500,350},{1024,768,8,1,-6,500,350},{1280,1024,8,0,-14,500,350},{1280,1024,8,1,-6,760,520}};
    unsigned failed=0;
    for (unsigned q=0;q<sizeof(cases)/sizeof(cases[0]);q++) {
        W=cases[q].sw; H=cases[q].sh; setup(); settle();
        int w2=round9_window(12,500,350,111,36,1);
        (void)round9_window(14,500,350,38,62,2);
        (void)round9_window(16,500,350,146,170,3);
        int w1=round9_window(18,cases[q].mw,cases[q].mh,74,98,4);
        (void)round9_window(20,300,200,56,80,5);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        unsigned copies=0; int held=0, image=0;
        for (int k=0;k<cases[q].steps;k++) {
            if (k==1) { desk_minimize(&d,w1); held=d.animation.hold.active; image=d.animation.active && d.animation.sprite.img!=NULL; }
            struct desk_client *c=&d.clients[w2];
            if (cases[q].twice) desk_move(&d,w2,c->frame.x+cases[q].vx/2,c->frame.y);
            desk_move(&d,w2,c->frame.x+cases[q].vx,c->frame.y);
            copies+=d.copy_pending!=0;
            (void)round7_frame();
        }
        unsigned frames=0;
        while (round9_pending()) { (void)round7_frame(); frames++; assert(frames<3000); }
        uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
        if (in || out || !held || image || !copies) {
            failed++;
            fprintf(stderr,"round10 dragmin %ux%u: window %ux%u minimised (hold=%d image=%d) while the window under it moves %d px a refresh for %d refreshes (copies planned %u): %llu pixels are not the scene with nothing pending\n",
                W,H,cases[q].mw,cases[q].mh,held,image,cases[q].twice ? -(cases[q].vx/2+cases[q].vx) : -cases[q].vx,cases[q].steps,copies,(unsigned long long)(in+out));
            desk_damage_add(&d.damage,ROUND8_FULL,W,H);
        }
        round8_done();
    }
    assert(!failed);
    puts("PASS Round 10 covered window dragged by copy across the box of a window minimising without an image (3 and 8 refreshes, 9 and 14 px, 1280x1024 and 1024x768): exact scene with nothing pending");
}
/* Finding 3 (older than the lane): a window is opened over another; the
 * scene behind it is staged ahead for its close or minimise (prestage,
 * seeded from the open's underlay). The window under it is then dragged by
 * the screen copy: the move's boxes are in the move list, which the staged
 * scene did not hear of. The upper window's minimise adopted the stale
 * scene and its image uncovered the lower window's old shadow for good. */
static void completion_round10_prestage_move(void)
{
    /* dx,dy a refresh; the upper window focused during the drag; closed while it minimises */
    static const struct { int dx, dy, focus, close; } cases[]={{3,-1,0,0},{3,-1,1,1},{-2,3,0,1},{5,2,1,0}};
    unsigned failed=0;
    for (unsigned q=0;q<sizeof(cases)/sizeof(cases[0]);q++) {
        W=1280; H=1024; setup(); settle();
        int w0=round9_window(10,300,200,20,44,1);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        int w1=launched_slot(12); create(w1,13,400,300); round9_paint(w1,2); damage(w1);
        struct desk_box in;
        assert(desk_intersect(desk_outer(&d.clients[w0]),desk_outer(&d.clients[w1]),&in) && in.w<desk_outer(&d.clients[w0]).w);   /* under it, partly */
        unsigned copies=0, frames=0, n=0; int held=0, image=0;
        /* the drag begins in the last refresh of the open's preparation;
         * fx-uiperf round 2 (D1): an open on the CPU path has none (it plays
         * from its click), so the drag begins in its first playback refresh */
        while (d.animation.hold.preparing && d.animation.hold.preparing!=3) { (void)round7_frame(); n++; assert(n<60 && d.animation.active && d.animation.hold.active); }
        assert(d.animation.active && d.animation.hold.active);
        for (unsigned k=1;k<=23;k++) {
            struct desk_client *c=&d.clients[w0];
            if (cases[q].focus && k==8) desk_focus(&d,w1);
            if (k==12) { desk_minimize(&d,w1); held=d.animation.hold.active; image=d.animation.hold.sprite; }
            if (cases[q].close && k==18) { desk_animate_close(&d,w1); desk_drop_client(&d,w1); }
            desk_move(&d,w0,c->frame.x+cases[q].dx,c->frame.y+cases[q].dy); copies+=d.copy_pending!=0;
            (void)round7_frame();
        }
        while (round9_pending()) { (void)round7_frame(); frames++; assert(frames<3000); }
        uint64_t out=0, wrong=round9_wrong(ROUND8_FULL,&out);
        if (wrong || out || !held || !image || copies<20) {
            failed++;
            fprintf(stderr,"round10 prestage: window dragged %d,%d a refresh under a window opened over it (copies planned %u/23), the upper one%s minimised (hold=%d image=%d)%s: %llu pixels are not the scene with nothing pending\n",
                cases[q].dx,cases[q].dy,copies,cases[q].focus ? " focused, then" : "",held,image,cases[q].close ? ", then closed" : "",(unsigned long long)(wrong+out));
            desk_damage_add(&d.damage,ROUND8_FULL,W,H);
        }
        round8_done();
    }
    assert(!failed);
    puts("PASS Round 10 window dragged by copy under a window opened over it, which is then minimised (and closed): the scene staged ahead hears of the moves, exact scene with nothing pending");
}
/* Finding 5: the rate a debt's own frames measured is kept for the next
 * episode (it was cleared with the budgeted mode). First a debt episode:
 * a window opens and a second one is shown at once during its zoom; both
 * are closed. Then (a) an open on its own: the repaint that comes with its
 * start outside its box (taskbar, the place of the launch placeholder,
 * the title bar that loses the focus) is shared over the refreshes by the
 * learnt rate, and so are the slices of its scene: no frame over the
 * budget, where the first one took 20 ms (200 ns a pixel) and 30 ms (300).
 * (b) The same two windows again: the debt's guaranteed quarter of the
 * frame is a quarter by this machine's rate, not by the default (which
 * left a third of it unused). */
static void completion_round10_rate(void)
{
    static const unsigned prices[]={200,300};
    unsigned failed=0;
    for (unsigned q=0;q<2;q++) {
        W=1280; H=1024; setup(); settle();
        completion_pixel_ns=prices[q]; d.time_ns=completion_clock;
        unsigned to_playback=0, frames=0, over=0; uint64_t worst=0, quarter_ns=0;
        for (unsigned e=0;e<3;e++) {
            int a=launched_slot(10+(int)e*4), b=-1; create(a,11+(int)e*4,640,480); round9_paint(a,2); damage(a);
            if (e==1) {
                /* (a) every refresh of the open, to rest */
                while (round9_pending()) {
                    uint64_t c=round7_frame(); frames++; assert(frames<3000);
                    if (d.animation.active && d.animation.hold.preparing) to_playback=frames;
                    if (c>worst) worst=c;
                    if (c>=ROUND9_BUDGET_NS) {
                        over++;
                        fprintf(stderr,"round10 rate (%u ns a pixel): open after a learnt rate, frame %u work_us=%llu scene_px=%llu\n",
                            prices[q],frames,(unsigned long long)(c/1000u),(unsigned long long)d.frame_stats.scene_px);
                    }
                }
            } else {
                for (unsigned n=0;n<5;n++) (void)round7_frame();
                b=launched_slot(12+(int)e*4); create(b,13+(int)e*4,760,520); round9_paint(b,3); damage(b);
                assert(d.completion_owed.count);
                uint64_t owed=round8_owed_px();
                (void)round7_frame();
                if (e==2) quarter_ns=(owed-round8_owed_px())*prices[q];
                unsigned n=1;
                while (round9_pending()) { (void)round7_frame(); n++; assert(n<3000); }
            }
            round9_exact("windows opened at a dearer pixel");
            if (b>=0) { desk_drop_client(&d,b); unsigned n=0; while (round9_pending()) { (void)round7_frame(); n++; assert(n<3000); } }
            desk_drop_client(&d,a);
            { unsigned n=0; while (round9_pending()) { (void)round7_frame(); n++; assert(n<3000); } }
        }
        /* a quarter of the frame's completion time (compositor.c completion_pay): 13/16 of the refresh less 4 ms, by four.
         * Round 11 (eighth ship review, F1): the first share of an episode is sized by the dearer of the kept rate and
         * the default (the kept rate may come from ordinary frames whose pixels were cheaper than the debt's), so it
         * may use less than its quarter; it must make progress and never exceed the quarter. Round 10 asserted it
         * within one eighth of the quarter, which only a share sized by the kept rate alone could meet. */
        uint64_t quarter=(ROUND9_BUDGET_NS-4000000ull)/4u;
        if (over || !quarter_ns || quarter_ns>quarter) {
            failed++;
            fprintf(stderr,"round10 rate (%u ns a pixel): after a learnt rate an open has %u frames over the budget (worst %llu us); the debt's first share is %llu us of work (its quarter is %llu)\n",
                prices[q],over,(unsigned long long)(worst/1000u),(unsigned long long)(quarter_ns/1000u),(unsigned long long)(quarter/1000u));
        }
        round8_done();
        if (!failed) printf("PASS Round 10 rate kept across episodes (%u ns a pixel): an open after a debt episode has every frame within the budget (max_us=%llu, motion begins after %u refreshes, at rest after %u); the next debt's first share is %llu us of work (its quarter %llu)\n",
            prices[q],(unsigned long long)(worst/1000u),to_playback,frames,(unsigned long long)(quarter_ns/1000u),(unsigned long long)(quarter/1000u));
    }
    assert(!failed);
}
/* Finding 5, the desktop that never had a debt: an ordinary repaint (a
 * program's own, no hold and no motion) teaches the rate, and the first
 * open after it has every frame within the budget. A repaint too small to
 * measure (under 16,384 px) teaches nothing: the open's first frame is
 * then composed whole, as before. And the rate follows the machine: after
 * the pixel became three times dearer, twelve ordinary repaints later an
 * open still has every frame within the budget (what was measured before
 * weighs one measurement, 4,096 px). */
static void completion_round10_plain(void)
{
    static const unsigned prices[]={200,300};
    unsigned failed=0;
    for (unsigned q=0;q<5;q++) {
        unsigned price=q==4 ? 300 : prices[q&1u], small=q==2 || q==3, dearer=q==4;
        W=1280; H=1024; setup(); settle();
        int w=small ? round9_window(6,120,100,900,600,1) : round9_window(6,200,150,900,600,1);
        completion_pixel_ns=dearer ? 100 : price; d.time_ns=completion_clock;
        uint64_t plain=0, plain_px=0;
        for (unsigned n=0;n<(dearer ? 24u : 1u);n++) {
            if (n==12) completion_pixel_ns=price;
            round9_paint(w,2+n); damage(w);
            assert(!d.animation.active && !d.animation.hold.active && !d.completion_slicing);
            plain=0;
            for (unsigned tries=0;!plain && tries<4;tries++) plain=round7_frame();   /* (a program's repaint may wait a refresh) */
            plain_px=d.frame_stats.scene_px;
            assert(plain && !round9_pending());
        }
        uint64_t taught=d.completion_px;   /* fx-animoff: what the repaint taught, read before the open */
        int a=launched_slot(10); create(a,11,640,480); round9_paint(a,2); damage(a);
        unsigned frames=0, over=0, to_playback=0; uint64_t worst=0, first=0;
        while (round9_pending()) {
            uint64_t c=round7_frame(); frames++; assert(frames<3000);
            if (frames==1) first=c;
            if (d.animation.active && d.animation.hold.preparing) to_playback=frames;
            if (c>worst) worst=c;
            if (c>=ROUND9_BUDGET_NS) over++;
        }
        round9_exact("a window opened after an ordinary repaint");
        /* fx-animoff: a small repaint is checked by what it taught (nothing:
         * completion_px stays 0), not by the open's first frame being over the
         * budget. Round 10 read "taught nothing" from a first frame of 17 and
         * 26 ms; with animations off fixed, CREATE_WINDOW's cascade move no
         * longer damages the window's places while it is not yet shown
         * (client.c desk_move), and that frame is 11 ms at 200 ns a pixel. */
        if (small ? taught!=0 : over!=0) {
            failed++;
            fprintf(stderr,"round10 plain (%u ns a pixel, repaint of %llu px%s): the first open has %u frames over the budget (first %llu us, worst %llu us)%s\n",
                price,(unsigned long long)plain_px,dearer ? ", twelve at 100 ns before twelve at this price" : "",over,(unsigned long long)(first/1000u),(unsigned long long)(worst/1000u),
                small ? "; a repaint this small must not teach the rate" : "");
        }
        desk_drop_client(&d,a);
        { unsigned n=0; while (round9_pending()) { (void)round7_frame(); n++; assert(n<3000); } }
        round8_done();
        if (!failed && !small) printf("PASS Round 10 rate learnt from %s (%u ns a pixel, a repaint of %llu px): the first open has every frame within the budget (max_us=%llu, motion begins after %u refreshes, at rest after %u)\n",
            dearer ? "ordinary frames after the pixel became dearer (twelve at 100 ns, twelve at this price)" : "an ordinary frame",
            price,(unsigned long long)plain_px,(unsigned long long)(worst/1000u),to_playback,frames);
        if (!failed && small) printf("PASS Round 10 a repaint of %llu px teaches no rate (%u ns a pixel): nothing measured, the first open's first frame is %llu us\n",
            (unsigned long long)plain_px,price,(unsigned long long)(first/1000u));
    }
    assert(!failed);
}
/* Round 11 (eighth ship review): the rate kept across episodes (Round 10)
 * must not be dominated by one frame, nor taught by pixels a frame did not
 * compose. DESKOPEN_ONLY=round11-<name> runs one against the Round 10
 * source. One ordinary repaint of window `w` at `price` ns a pixel. */
static void round11_ordinary(int w, uint32_t gen, uint64_t price)
{
    uint64_t keep=completion_pixel_ns; completion_pixel_ns=price;
    round9_paint(w,gen); damage(w);
    uint64_t c=0;
    for (unsigned tries=0;!c && tries<4;tries++) c=round7_frame();   /* (a program's repaint may wait a refresh) */
    assert(c && !round9_pending());
    completion_pixel_ns=keep;
}
static struct desk_box round11_union(struct desk_box a, struct desk_box b)
{
    int x0=a.x<b.x?a.x:b.x, y0=a.y<b.y?a.y:b.y, x1=a.x+a.w>b.x+b.w?a.x+a.w:b.x+b.w, y1=a.y+a.h>b.y+b.h?a.y+a.h:b.y+b.h;
    return (struct desk_box){x0,y0,x1-x0,y1-y0};
}
struct round11_open { unsigned begins, frames, stale, over; uint64_t worst, most; };
/* Three repaints of a 400x300 window at `usual` ns a pixel, one at `noise`,
 * then a 640x480 window opens at `usual` (1280x1024). Every refresh: the
 * pixels outside the motion's box that are not the scene (the taskbar, the
 * title bar that lost the focus, kept back as debt). */
static struct round11_open round11_open_after(uint64_t usual, uint64_t noise)
{
    W=1280; H=1024; setup(); settle();
    int a=round9_window(12,400,300,(int)W-460,(int)H-420,1);
    completion_pixel_ns=usual; d.time_ns=completion_clock;
    for (unsigned k=0;k<3;k++) round11_ordinary(a,10+k,usual);
    round11_ordinary(a,50,noise);
    int i=launched_slot(10); create(i,11,640,480); round9_paint(i,1); damage(i);
    struct round11_open r={0};
    while (round9_pending()) {
        struct desk_box hb=d.animation.hold.active ? d.animation.hold.box : desk_outer(&d.clients[i]);
        uint64_t c=round7_frame(); r.frames++; assert(r.frames<3000);
        if (c>r.worst) r.worst=c;
        if (c>=ROUND9_BUDGET_NS) r.over++;
        if (!r.begins && d.animation.active && d.animation.hold.active && !d.animation.hold.preparing) r.begins=r.frames;
        uint64_t out=0; (void)round9_wrong(round11_union(hb,desk_outer(&d.clients[i])),&out);
        if (out) { r.stale++; if (out>r.most) r.most=out; }
    }
    round9_exact("a window opened after ordinary repaints");
    round8_done();
    return r;
}
/* F2: one slow ordinary frame (preempted, a cold path) taught Round 10 at
 * least 80 % of the kept rate: the next open showed the taskbar and the
 * title bar in strips for 8 to 33 refreshes, began its motion up to 9
 * refreshes late, and at the clamp (4,000 ns) never played it. The open
 * after it must begin when it begins without the slow frame, show what
 * lies outside its box within two refreshes, and fit the budget in every
 * frame. */
static void completion_round11_noise(void)
{
    static const unsigned noise[]={200,400,1000,4000};
    struct round11_open control=round11_open_after(100,100);
    assert(control.begins && !control.over);
    unsigned failed=0;
    for (unsigned q=0;q<4;q++) {
        struct round11_open r=round11_open_after(100,noise[q]);
        /* fx-animoff: within one refresh of the open without the slow frame.
         * Round 11 measured 7 and 7 refreshes. CREATE_WINDOW's cascade move
         * no longer damages a window not yet shown (client.c desk_move), so
         * the control now begins after 6; the slow frame moves the kept
         * rate by a quarter and the first preparation frame reserves the
         * outside repaint at twice the staging rate, which still costs the
         * noisy open its seventh refresh. Reserving it at the learnt rate
         * alone made deskaccel's T23 preparation frames 17.5 ms
         * (test_animhw2, test_u13anim_preparation), so the reserve stays. */
        int bad=!r.begins || r.begins>control.begins+1u || r.stale>2 || r.over;
        if (bad) failed++;
        fprintf(bad ? stderr : stdout,"%s Round 11 one ordinary frame at %u ns a pixel among frames at 100, then a 640x480 open: motion begins after %u refreshes (%u without it), at rest after %u, %u refreshes with stale pixels outside its box (most %llu px), worst %llu us, %u frames over the budget\n",
            bad ? "round11 noise FAIL" : "PASS",noise[q],r.begins,control.begins,r.frames,r.stale,(unsigned long long)r.most,(unsigned long long)(r.worst/1000u),r.over);
    }
    assert(!failed);
}
/* F3: where a pixel really costs 200-300 ns, Round 10 shared the open's
 * first preparation frame and left the rest of its outside repaint (the
 * taskbar, the deactivated title bar) a debt beside the hold, paid by the
 * quarter completion_pay gives a debt beside a running hold: in strips for
 * 12 / 16 refreshes. A rest already owed has the frame's room. */
static void completion_round11_price(void)
{
    static const unsigned prices[]={200,300};
    unsigned failed=0;
    for (unsigned q=0;q<2;q++) {
        struct round11_open r=round11_open_after(prices[q],prices[q]);
        int bad=!r.begins || r.stale>2 || r.over;
        if (bad) failed++;
        fprintf(bad ? stderr : stdout,"%s Round 11 open at a true %u ns a pixel: motion begins after %u refreshes, at rest after %u, %u refreshes with stale pixels outside its box (most %llu px), worst %llu us, %u frames over the budget\n",
            bad ? "round11 price FAIL" : "PASS",prices[q],r.begins,r.frames,r.stale,(unsigned long long)r.most,(unsigned long long)(r.worst/1000u),r.over);
    }
    assert(!failed);
}
/* F1 on the CPU presenter: one ordinary frame cheaper than the machine
 * (what a frame teaches whose damage is mostly carried, not composed),
 * then a 640x480 window opens and, five refreshes into its open, a 760x520
 * one is shown at once over it (its box owed: Round 9's second-open). The
 * true price is 100 ns a pixel. Round 10's first frame after it: 18,463 /
 * 29,499 / 54,247 us at 50 / 30 / 10 ns. Also after twelve such frames:
 * the kept rate then believes them, and the debt's first share is sized
 * by the default rate where that is dearer (completion_pay). */
static void completion_round11_cheap(void)
{
    static const unsigned cheap[]={100,50,30,10,50,30}, count[]={1,1,1,1,12,12};
    unsigned failed=0;
    for (unsigned q=0;q<6;q++) {
        W=1280; H=1024; setup(); settle();
        int s0=round9_window(14,400,300,(int)W-460,(int)H-420,1);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        for (unsigned k=0;k<3;k++) round11_ordinary(s0,10+k,100);
        for (unsigned k=0;k<count[q];k++) round11_ordinary(s0,50+k,cheap[q]);
        int a=launched_slot(10); create(a,11,640,480); round9_paint(a,2); damage(a);
        unsigned frames=0, over=0; uint64_t worst=0;
        for (unsigned k=0;k<5;k++) { uint64_t c=round7_frame(); frames++; if (c>worst) worst=c; if (c>=ROUND9_BUDGET_NS) over++; }
        assert(d.animation.active && d.animation.hold.active);
        int b=launched_slot(12); create(b,13,760,520); round9_paint(b,3); damage(b);
        assert(!d.animation.active && !d.clients[b].animated);   /* shown at once */
        while (round9_pending()) {
            uint64_t c=round7_frame(); frames++; assert(frames<3000);
            if (c>worst) worst=c;
            if (c>=ROUND9_BUDGET_NS) {
                over++;
                fprintf(stderr,"round11 cheap (%u ns a pixel taught by %u frames): frame %u work_us=%llu scene_px=%llu\n",cheap[q],count[q],frames,(unsigned long long)(c/1000u),(unsigned long long)d.frame_stats.scene_px);
            }
        }
        round9_exact("a window shown at once after a cheap ordinary frame");
        round8_done();
        if (over) failed++;
        else printf("PASS Round 11 %u ordinary frame(s) at %u ns a pixel (true price 100), then a window shown at once during another's open: frames=%u max_us=%llu, every frame within the budget\n",
            count[q],cheap[q],frames,(unsigned long long)(worst/1000u));
    }
    assert(!failed);
}
/* F4: a session that sets the user's mode at its start (desktop.c
 * display_start: a new display generation, display_start_mode) rises out
 * of LOGON's screen in strips. The kernel confirms that mode only on one
 * present call of the whole framebuffer (src/kernel/core/display.c: a
 * mode set awaits a full_frame in display_frame_complete) and restores the
 * old mode after 10 s without one. Round 10 cleared the generation's mark
 * at the first strip: no whole call and no record line. The frame after
 * the last strip is that call (the strips themselves stay within the
 * refresh). (0) frames refused at the present while concealed; (1)
 * refused at the pointer sync and precomposed, the RESYNC activating; (2)
 * as (0) without a mode set of the session's own: the kernel waits for no
 * whole call (a session's first frames, display_present_returned), and
 * none is added. */
#define ROUND11_LOGON 0x203040u
static int round11_refuse(int display, int output, const struct ciuki_rect *r) { (void)display; (void)output; (void)r; return -1; }
static int round11_pointer_hidden(struct desktop *dp, int publish) { (void)dp; (void)publish; errno=EBUSY; return -EBUSY; }
static int round11_pointer_shown(struct desktop *dp, int publish) { (void)dp; (void)publish; return 0; }
static void completion_round11_logon_mode(void)
{
    static const char *const hows[]={"frames refused at the present","frames refused at the pointer sync, precomposed","no mode set of its own"};
    unsigned failed=0;
    for (unsigned how=0;how<3;how++) {
        setup(); desk_accel_reset(&d,7); settle();
        int (*present)(int,int,const struct ciuki_rect *)=d.ops.present;
        d.logon_session=1; d.reveal=(struct desk_reveal){.armed=-1};
        for (size_t k=0;k<(size_t)W*H;k++) screen[k]=ROUND11_LOGON;   /* LOGON_UI's frame */
        desk_accel_reset(&d,8);   /* the session's first generation, or the user's mode set at its start */
        if (how!=2) d.display_start_mode=0x117;   /* display_start: the saved mode applied, awaiting a complete frame */
        assert(d.generation_frame);
        if (how!=1) d.ops.present=round11_refuse;
        else { d.pointer_position=round11_pointer_hidden; d.pointer_resync=1; }
        desk_damage_add(&d.damage,(struct desk_box){0,0,(int)W,(int)H},W,H);
        for (unsigned k=0;k<6;k++) { d.now_ns+=DESK_FRAME_NS; desk_animation_tick(&d); if (desk_frame_due(&d,d.now_ns)) (void)desk_redraw(&d); }
        assert(count_colour((struct desk_box){0,0,(int)W,(int)H},ROUND11_LOGON)==(uint64_t)W*H);   /* concealed */
        if (how!=1) d.ops.present=present;
        else { d.pointer_position=round11_pointer_shown; struct ciuki_input_event e={.type=CIUKI_INPUT_RESYNC}; desk_input(&d,&e); }
        unsigned frames=0, strips=0, whole=0, whole_at=0, last=0, strip_whole=0;
        for (unsigned k=0;k<60 && (!last || frames<last+3);k++) {
            if (!turn()) continue;
            frames++;
            unsigned w=round10_whole();
            if (w) { whole+=w; whole_at=frames; }
            if (d.reveal.armed==1) { strips++; strip_whole+=w; }
            else if (!last) { last=frames; strip_whole+=w; }
        }
        int bad=strips<2 || !last || strip_whole || d.generation_frame || !box_complete((struct desk_box){0,0,(int)W,(int)H}) ||
            (how!=2 ? whole!=1 || whole_at!=last+1 : whole!=0);
        if (bad) {
            failed++;
            fprintf(stderr,"round11 logon mode set (%s): %u frames, %u in strips, the reveal ended at frame %u; %u whole-output calls (the last at frame %u, %u during the reveal), mark=%d\n",
                hows[how],frames,strips,last,whole,whole_at,strip_whole,d.generation_frame);
        } else printf("PASS Round 11 a session's start (%s): the desktop rises out of LOGON's screen in %u strips, none of them whole; %s\n",
            hows[how],strips+1,how!=2 ? "the frame after the last strip is the one whole-output call" : "no whole-output call is added and no record");
        settle(); assert(box_complete((struct desk_box){0,0,(int)W,(int)H}));
        d.display_start_mode=0;
        cleanup();
    }
    assert(!failed);
}
/* fx-animoff (owner decision 2026-12-06, absolute fluidity also without
 * animations): with window animations off a window that opens, is
 * minimised, restored, maximised or closed, a window raised, a window
 * moved and a screen repainted after it was lost must never compose more
 * than the refresh's budget (compositor.c DESK_HOLD_FRAME_NS, 13/16 of the
 * refresh) in one frame. Round 6-11 composed such a change whole: 52 ms
 * for a 760x520 open at 1280x1024 and 100 ns a pixel, 131 ms for a lost
 * screen. The change is now owed as debt (compositor.c
 * desk_completion_owe_framed, completion_repair_begin) in Windows 98's
 * order: the window's frame first (WM_NCPAINT, painted by DefWindowProc),
 * then its client area from the top (WM_ERASEBKGND and WM_PAINT, sent when
 * the queue is idle; learn.microsoft.com gdi/wm-ncpaint, gdi/wm-paint,
 * gdi/the-wm-paint-message). DESKOPEN_ONLY=animoff-<name> runs one. */
/* Window i in Windows' order: its frame (the outer box less the client
 * area) is the scene in every frame, and the part of its client area the
 * first frame left unpainted (`animoff_mask`) is painted from the top: no
 * pixel of it is the scene in a row below the first row that still is not,
 * beyond one row's worth (a pattern pixel equal to what lay there). */
static uint8_t *animoff_mask;
static int animoff_order(int i, const char *what, unsigned frame_no)
{
    struct desk_box o=desk_outer(&d.clients[i]), c=desk_content(&d.clients[i]);
    uint32_t *want=calloc((size_t)W*H,4); struct desktop *t=malloc(sizeof(d)); assert(want && t);
    *t=d; t->pixels=want; desk_composite(t,ROUND8_FULL);
    if (frame_no==1) { free(animoff_mask); animoff_mask=calloc((size_t)W*H,1); assert(animoff_mask); }
    int x0=o.x<0?0:o.x, y0=o.y<0?0:o.y, x1=o.x+o.w>(int)W?(int)W:o.x+o.w, y1=o.y+o.h>(int)H?(int)H:o.y+o.h;
    uint64_t ring=0, below=0; int first=-1;
    for (int y=y0;y<y1;y++) for (int x=x0;x<x1;x++) {
        if (!(x<d.mouse_x-40 || x>d.mouse_x+40 || y<d.mouse_y-40 || y>d.mouse_y+40)) continue;   /* the pointer is not the scene's */
        size_t at=(size_t)y*W+(size_t)x;
        int same=(want[at]&0xffffffu)==(screen[at]&0xffffffu);
        int inside=x>=c.x && x<c.x+c.w && y>=c.y && y<c.y+c.h;
        if (!inside) { ring+=!same; continue; }
        if (frame_no==1) { animoff_mask[at]=(uint8_t)!same; continue; }
        if (!animoff_mask[at]) continue;
        if (!same && first<0) first=y;
        if (same && first>=0 && y>first) below++;
    }
    free(t); free(want);
    int bad=ring || below>(uint64_t)c.w;
    if (bad) fprintf(stderr,"animoff %s %ux%u frame %u: %llu frame pixels are not the scene, %llu client pixels below its first unpainted row %d are\n",
        what,W,H,frame_no,(unsigned long long)ring,(unsigned long long)below,first);
    return bad;
}
struct animoff_phase { unsigned frames, over, bad; uint64_t worst; };
/* Every refresh until nothing is pending: each within the budget, window
 * `order` (if >= 0) in Windows' order from the second frame on (the first
 * composes the frame and owes the rest), and the exact scene at rest. */
static struct animoff_phase animoff_drain(const char *what, int order, unsigned *failed)
{
    struct animoff_phase p={0};
    unsigned before=*failed;
    while (round9_pending() || d.completion_owed.count || d.completion_repair) {
        uint64_t c=round7_frame(); p.frames++; assert(p.frames<3000);
        if (c>p.worst) p.worst=c;
        if (c>ROUND9_BUDGET_NS) p.over++;
        if (order>=0 && animoff_order(order,what,p.frames)) (*failed)++;
    }
    uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
    if (p.over || in || out) {
        (*failed)++;
        fprintf(stderr,"animoff %s %ux%u: %u frames, %u over the budget (worst %llu us), %llu pixels not the scene at rest\n",
            what,W,H,p.frames,p.over,(unsigned long long)(p.worst/1000u),(unsigned long long)(in+out));
    }
    p.bad=*failed!=before;
    return p;
}
static void animoff_print(const char *what, struct animoff_phase p)
{
    if (!p.bad) printf("PASS fx-animoff %ux%u %s: %u frames, max_us=%llu within the budget, exact scene\n",W,H,what,p.frames,(unsigned long long)(p.worst/1000u));
}
/* A 760x520 window opened, minimised, restored, maximised, restored and
 * closed with animations off (also by its program, after a late paint). */
static void animoff_window(void)
{
    static const struct { unsigned w, h; } sizes[]={{1024,768},{1280,1024}};
    unsigned failed=0;
    for (unsigned q=0;q<2;q++) {
        W=sizes[q].w; H=sizes[q].h; setup(); settle(); d.safe_mode=1;
        assert(!desk_animations_enabled(&d));
        int b=round9_window(12,300,200,(int)W-340,(int)H-330,1);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        int i=launched_slot(10); create(i,11,760,520); round9_paint(i,1); damage(i);
        animoff_print("open",animoff_drain("open",i,&failed));
        assert(d.clients[i].window && !d.clients[i].minimized);
        desk_minimize(&d,i); animoff_print("minimise",animoff_drain("minimise",-1,&failed));
        assert(d.clients[i].minimized);
        desk_minimize(&d,i); animoff_print("restore",animoff_drain("restore",i,&failed));
        assert(!d.clients[i].minimized);
        d.clients[i].resizable=1; d.clients[i].min_width=64; d.clients[i].min_height=48; d.clients[i].max_width=4096; d.clients[i].max_height=4096;
        d.clients[i].step_width=d.clients[i].step_height=1;
        desk_zoom(&d,i); animoff_print("maximise",animoff_drain("maximise",-1,&failed));
        desk_zoom(&d,i); animoff_print("restore from maximised",animoff_drain("unmaximise",-1,&failed));
        desk_minimize(&d,b); animoff_print("minimise of the other window",animoff_drain("minimise other",-1,&failed));
        desk_minimize(&d,b); animoff_print("restore of the other window",animoff_drain("restore other",b,&failed));
        desk_animate_close(&d,i); desk_drop_client(&d,i); animoff_print("close",animoff_drain("close",-1,&failed));
        i=launched_slot(20); create(i,21,760,520); round9_paint(i,3); damage(i); round9_paint(i,4); damage(i);
        animoff_print("open with a late paint",animoff_drain("open, late paint",i,&failed));
        desk_drop_client(&d,i); animoff_print("close by its program",animoff_drain("close by the program",-1,&failed));
        round8_done();
    }
    assert(!failed);
}
/* Raise: windows A and B (760x520) overlap, C does not overlap B much;
 * each focused in turn. Round 11 damaged the raised window's whole outer
 * box (input.c desk_focus): 44-46 ms. Windows repaints only what was
 * covered (SetWindowPos: the overlaps whose stacking changed), the frame
 * first. */
static void animoff_raise(void)
{
    static const struct { unsigned w, h; } sizes[]={{1024,768},{1280,1024}};
    unsigned failed=0;
    for (unsigned q=0;q<4;q++) {
        W=sizes[q&1u].w; H=sizes[q&1u].h; setup(); settle();
        if (q>=2) d.safe_mode=1;
        int a=round9_window(12,760,520,40,60,1), b=round9_window(14,760,520,100,120,2), c=round9_window(16,400,300,(int)W-440,(int)H-360,3);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        static const char *const names[]={"raise A over B and C","raise B over A","raise C","raise A again"};
        int order[]={a,b,c,a};
        for (unsigned k=0;k<4;k++) {
            desk_focus(&d,order[k]);
            struct animoff_phase p=animoff_drain(names[k],order[k],&failed);
            if (!p.bad) printf("PASS fx-animoff %ux%u %s (animations %s): %u frames, max_us=%llu within the budget, frame first, exact scene\n",
                W,H,names[k],q>=2 ? "off" : "on",p.frames,(unsigned long long)(p.worst/1000u));
        }
        round8_done();
    }
    assert(!failed);
}
/* Moves: the focused window dragged by copy with a click on it in every
 * refresh (focus on the focused window repaints nothing: Round 11 damaged
 * its whole box and gave the copy up, 22-60 ms), then another window
 * raised in every refresh of the drag (the copy stays: only damage added
 * after the copy was planned can cancel it, client.c desk_move). */
static void animoff_move(void)
{
    unsigned failed=0;
    for (unsigned q=0;q<2;q++) {
        W=q ? 1280 : 1024; H=q ? 1024 : 768; setup(); settle(); d.safe_mode=1;
        int a=round9_window(12,760,520,40,60,1), b=round9_window(14,500,350,(int)W-560,(int)H-420,2);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        desk_focus(&d,a); (void)animoff_drain("focus",-1,&failed);
        unsigned nocopy=0, over=0; uint64_t worst=0;
        for (unsigned k=0;k<12;k++) {
            desk_focus(&d,a);
            struct desk_client *c=&d.clients[a];
            desk_move(&d,a,c->frame.x+6,c->frame.y+3);
            nocopy+=!(d.copy_pending && d.copy_client==a);
            uint64_t w=round7_frame(); if (w>worst) worst=w; if (w>ROUND9_BUDGET_NS) over++;
        }
        (void)animoff_drain("drag with clicks",-1,&failed);
        if (nocopy || over) { failed++; fprintf(stderr,"animoff drag with clicks %ux%u: %u moves without a copy, %u frames over the budget (worst %llu us)\n",W,H,nocopy,over,(unsigned long long)(worst/1000u)); }
        else printf("PASS fx-animoff %ux%u drag of the focused window, clicked in every refresh: 12 moves by copy, max_us=%llu within the budget, exact scene\n",W,H,(unsigned long long)(worst/1000u));
        nocopy=0; worst=0;
        for (unsigned k=0;k<12;k++) {
            desk_focus(&d,(k&1u) ? a : b);
            struct desk_client *c=&d.clients[a];
            desk_move(&d,a,c->frame.x+6,c->frame.y+3);
            nocopy+=!(d.copy_pending && d.copy_client==a);
            uint64_t w=round7_frame(); if (w>worst) worst=w;
        }
        (void)animoff_drain("drag with raises",-1,&failed);
        if (nocopy) { failed++; fprintf(stderr,"animoff drag with raises %ux%u: %u moves without a copy\n",W,H,nocopy); }
        else printf("PASS fx-animoff %ux%u drag with another window raised in every refresh: 12 moves by copy (max_us=%llu), exact scene\n",W,H,(unsigned long long)(worst/1000u));
        round8_done();
    }
    assert(!failed);
}
/* A screen lost at rest (the end of a display lease, a failed engine, the
 * display watchdog's repaint): repaired as debt from the top, every frame
 * within the budget, the lost screen never growing. */
static void animoff_lost(void)
{
    unsigned failed=0, rows=0;
    for (unsigned q=0;q<4;q++) for (unsigned how=0;how<3;how++) {
        W=(q&1u) ? 1280 : 1024; H=(q&1u) ? 1024 : 768; setup(); settle();
        if (q>=2) d.safe_mode=1;
        (void)round9_window(12,760,520,40,60,1); (void)round9_window(14,500,350,(int)W-560,(int)H-420,2);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        if (how==0) { d.v3_lease_state=1; d.v3_lease_window=0x7ffffff0u; d.v3_lease_pid=0; d.v3_lease=NULL; desk_v3_revoke(&d); }
        else if (how==1) { d.scanout_valid=0; d.restore_cpu_frame=1; d.cursor_dirty=1; desk_damage_add(&d.damage,ROUND8_FULL,W,H); }
        else { d.frame_valid=0; d.scanout_valid=0; d.cursor_valid=0; d.cursor_dirty=1; d.restore_cpu_frame=1; d.copy_pending=0; d.move_damage.count=0; desk_damage_add(&d.damage,ROUND8_FULL,W,H); }
        for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;
        unsigned frames=0, over=0; uint64_t worst=0, left=(uint64_t)W*H;
        while (round9_pending() || d.completion_owed.count || d.completion_repair) {
            uint64_t c=round7_frame(); frames++; assert(frames<3000);
            if (c>worst) worst=c;
            if (c>ROUND9_BUDGET_NS) over++;
            uint64_t now=count_colour(ROUND8_FULL,0xff00ffu);
            if (now>left) { failed++; fprintf(stderr,"animoff lost %u %ux%u: the lost screen grew in frame %u\n",how,W,H,frames); }
            left=now;
        }
        uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
        if (over || left || in || out || frames<2) {
            failed++;
            fprintf(stderr,"animoff lost %u %ux%u: %u frames, %u over the budget (worst %llu us), %llu px lost left, %llu not the scene\n",how,W,H,frames,over,(unsigned long long)(worst/1000u),(unsigned long long)left,(unsigned long long)(in+out));
        } else printf("PASS fx-animoff %ux%u screen lost at rest (%s, animations %s): repaired in %u frames, max_us=%llu within the budget, exact scene\n",
            W,H,how==0 ? "end of a display lease" : how==1 ? "failed engine" : "display repaint",q>=2 ? "off" : "on",frames,(unsigned long long)(worst/1000u));
        rows++;
        round8_done();
    }
    assert(!failed && rows==12);
}
/* Stress: random interleavings of opens, closes, minimise and maximise
 * toggles, raises, drags, program repaints and lost screens, in bursts;
 * after each burst the desktop is drained and must show the scene exactly
 * (no stale pixel at rest), with no stall. Animations off (safe mode) and
 * on, at 1280x1024 and 1024x768. */
static uint32_t animoff_seed;
static unsigned animoff_rand(void) { animoff_seed=animoff_seed*1664525u+1013904223u; return animoff_seed>>10; }
static void animoff_stress_one(unsigned seed, unsigned w, unsigned h, int safe)
{
    W=w; H=h; setup(); settle();
    if (safe) d.safe_mode=1;
    animoff_seed=seed*2654435761u+12345u;
    enum { N=5 };
    static const unsigned dims[][2]={{300,200},{400,300},{640,480},{500,350},{760,520}};
    int slot[N]; int alive[N]={0}; uint32_t gen[N]={0}; int next=10;
    for (int k=0;k<3;k++) { slot[k]=round9_window(next,dims[k+2][0],dims[k+2][1],40+k*150,60+k*100,(uint32_t)k+1u); alive[k]=1; gen[k]=(uint32_t)k+1u; next+=2; }
    completion_pixel_ns=100; d.time_ns=completion_clock;
    unsigned frames=0, over=0, wrong=0; int drag=-1, left=0, vx=0, vy=0;
    for (unsigned burst=0;burst<10;burst++) {
        unsigned n=20+animoff_rand()%20u;
        for (unsigned step=0;step<n;step++) {
            unsigned r=animoff_rand()%1000u; int pick=-1, count=0;
            for (int k=0;k<N;k++) if (alive[k]) count++;
            if (count) { int m=(int)(animoff_rand()%(unsigned)count); for (int k=0;k<N;k++) if (alive[k] && m--==0) { pick=k; break; } }
            if (r<120 && drag<0 && pick>=0) { drag=pick; left=4+(int)(animoff_rand()%20u); vx=(int)(animoff_rand()%15u)-7; vy=(int)(animoff_rand()%11u)-5; if (!vx && !vy) vx=3; }
            else if (r<220 && pick>=0 && !d.clients[slot[pick]].minimized) {   /* a program repaints a band of 4-40 rows */
                struct desk_client *c=&d.clients[slot[pick]];
                uint32_t rows=4u+animoff_rand()%37u, y0=rows>=c->info.height ? 0 : animoff_rand()%(c->info.height-rows);
                gen[pick]++;
                for (uint32_t y=y0;y<y0+rows && y<c->info.height;y++) {
                    uint32_t *px=(uint32_t *)((uint8_t *)c->pixels+(size_t)y*c->info.stride);
                    for (uint32_t x=0;x<c->info.width;x++) px[x]=(((gen[pick]+1u)*0x9e3779b1u)^(y*0x010305u)^(x*0x070b0du)^((uint32_t)slot[pick]<<20))&0xfefefeu;
                }
                struct ciuki_message m; request(&m,DESK_DAMAGE,20); m.sender_pid=42+slot[pick];
                desk_put32(m.data+4,0); desk_put32(m.data+8,y0); desk_put32(m.data+12,c->info.width); desk_put32(m.data+16,rows);
                desk_receive(&d,slot[pick],&m);
            }
            else if (r<270 && pick>=0) { desk_minimize(&d,slot[pick]); if (drag==pick) drag=-1; }
            else if (r<300 && pick>=0 && !d.clients[slot[pick]].minimized) {
                struct desk_client *c=&d.clients[slot[pick]];
                c->resizable=1; c->min_width=64; c->min_height=48; c->max_width=4096; c->max_height=4096; c->step_width=c->step_height=1;
                desk_zoom(&d,slot[pick]); if (drag==pick) drag=-1;
            } else if (r<330 && pick>=0 && count>1) {
                if (animoff_rand()&1u) desk_animate_close(&d,slot[pick]);
                desk_drop_client(&d,slot[pick]); alive[pick]=0; if (drag==pick) drag=-1;
            } else if (r<365) {
                for (int k=0;k<N;k++) if (!alive[k]) {
                    unsigned s=animoff_rand()%5u; next+=2; if (next>=250) next=10;
                    slot[k]=launched_slot(next); create(slot[k],next+1,dims[s][0],dims[s][1]); gen[k]=animoff_rand(); round9_paint(slot[k],gen[k]); damage(slot[k]); alive[k]=1; break;
                }
            } else if (r<395 && pick>=0) desk_focus(&d,slot[pick]);
            else if (r<403) {
                d.scanout_valid=0; d.restore_cpu_frame=1; d.cursor_dirty=1; desk_damage_add(&d.damage,ROUND8_FULL,W,H);
                for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;
            }
            if (drag>=0 && alive[drag] && !d.clients[slot[drag]].minimized && !d.clients[slot[drag]].zoomed) {
                struct desk_client *c=&d.clients[slot[drag]];
                desk_move(&d,slot[drag],c->frame.x+vx,c->frame.y+vy);
                if (--left<=0) drag=-1;
            } else drag=-1;
            uint64_t c=round7_frame(); frames++; if (c>=DESK_FRAME_NS) over++;
        }
        drag=-1;
        unsigned k=0;
        while (round9_pending() || d.completion_owed.count || d.completion_repair) { uint64_t c=round7_frame(); frames++; if (c>=DESK_FRAME_NS) over++; assert(++k<900); }
        uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
        if (in || out) {
            wrong++;
            uint32_t *want=calloc((size_t)W*H,4); struct desktop *t=malloc(sizeof(d)); assert(want && t);
            *t=d; t->pixels=want; desk_composite(t,ROUND8_FULL);
            int x0=(int)W, y0=(int)H, x1=-1, y1=-1;
            for (int y=0;y<(int)H;y++) for (int x=0;x<(int)W;x++) if ((want[(size_t)y*W+(size_t)x]&0xffffffu)!=(screen[(size_t)y*W+(size_t)x]&0xffffffu) &&
                (x<d.mouse_x-40 || x>d.mouse_x+40 || y<d.mouse_y-40 || y>d.mouse_y+40)) { if (x<x0) x0=x; if (y<y0) y0=y; if (x>x1) x1=x; if (y>y1) y1=y; }
            free(t); free(want);
            fprintf(stderr,"animoff stress seed %u %ux%u %s burst %u: %llu pixels are not the scene at rest, within %d,%d..%d,%d\n",seed,W,H,safe ? "off" : "on",burst,(unsigned long long)(in+out),x0,y0,x1,y1);
        }
    }
    printf("%s fx-animoff stress seed %u %ux%u animations %s: 10 bursts, %u frames (%u over the refresh, reported), %u bursts with stale pixels at rest\n",
        wrong ? "FAIL" : "PASS",seed,W,H,safe ? "off" : "on",frames,over,wrong);
    round8_done();
    assert(!wrong);
}
static void animoff_stress(void)
{
    for (unsigned seed=1;seed<=8;seed++) animoff_stress_one(seed,1280,1024,1);
    for (unsigned seed=1;seed<=4;seed++) animoff_stress_one(seed,1024,768,1);
    for (unsigned seed=1;seed<=4;seed++) { animoff_stress_one(seed,1280,1024,0); animoff_stress_one(seed,1024,768,0); }
}
/* fx-animoff round 2 (ship review of c907edbca, findings 1-3): what a close
 * or a minimise uncovers. Finding 1: the frames left out of the debt
 * (compositor.c desk_completion_owe_framed) were subtracted from a region
 * of the fixed pool (512 rectangles) and a failed subtract was ignored:
 * over ten staggered windows nothing was owed and the change was composed
 * in one frame (122 ms at 1280x1024); with the region intact, the frames
 * composed with the change had no cap (33-37 ms at 1024x768). Finding 2:
 * the service cursor moved past the first row a box left unpaid, so the
 * top of a window's client area beside it waited for the wrap, 6
 * refreshes. Finding 3: the fragmented debt filled the 32-box list and a
 * drag in the same refresh lost its copy (54-81 ms). Checked here screen
 * wide: every frame within the budget, everything the change uncovers
 * outside the windows' frames painted from the top across the windows
 * (none of it the scene more than one row below the first row that still
 * is not), the drag carried by copy, the exact scene at rest (a restored
 * window's frame coming first is animoff-window's check). */
static uint8_t *animoff_uncover_mask;
static unsigned animoff_uncover_order(const char *what, unsigned frame_no)
{
    uint32_t *want=calloc((size_t)W*H,4); struct desktop *t=malloc(sizeof(d)); assert(want && t);
    *t=d; t->pixels=want; desk_composite(t,ROUND8_FULL);
    uint8_t *ring=calloc((size_t)W*H,1); assert(ring);
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d.clients[i];
        if (!desk_scene_visible(&d,c)) continue;
        struct desk_box o=desk_outer(c), n=desk_content(c);
        for (int y=o.y<0?0:o.y;y<o.y+o.h && y<(int)H;y++) for (int x=o.x<0?0:o.x;x<o.x+o.w && x<(int)W;x++)
            if (!(n.w>0 && x>=n.x && x<n.x+n.w && y>=n.y && y<n.y+n.h)) ring[(size_t)y*W+(size_t)x]=1;
    }
    int first=-1, last=-1, bottom=(int)H-DESK_TASKBAR_H-8;   /* the taskbar is composed with the change */
    for (int y=0;y<bottom;y++) for (int x=0;x<(int)W;x++) {
        size_t at=(size_t)y*W+(size_t)x;
        if (!animoff_uncover_mask[at] || ring[at]) continue;
        if (!(x<d.mouse_x-40 || x>d.mouse_x+40 || y<d.mouse_y-40 || y>d.mouse_y+40)) continue;
        if ((want[at]&0xffffffu)!=(screen[at]&0xffffffu)) { if (first<0) first=y; }
        else last=y;
    }
    free(ring); free(t); free(want);
    unsigned bad=first>=0 && last>first+1;
    if (bad) fprintf(stderr,"animoff %s %ux%u frame %u: row %d is painted below the first unpainted row %d\n",what,W,H,frame_no,last,first);
    return bad;
}
/* The change was just made: what is not the scene now is what it changes. */
static void animoff_uncover_begin(void)
{
    uint32_t *want=calloc((size_t)W*H,4); struct desktop *t=malloc(sizeof(d)); assert(want && t);
    *t=d; t->pixels=want; desk_composite(t,ROUND8_FULL);
    free(animoff_uncover_mask); animoff_uncover_mask=calloc((size_t)W*H,1); assert(animoff_uncover_mask);
    for (size_t k=0;k<(size_t)W*H;k++) animoff_uncover_mask[k]=(uint8_t)((want[k]&0xffffffu)!=(screen[k]&0xffffffu));
    free(t); free(want);
}
static void animoff_uncover_drain(const char *what, unsigned *failed)
{
    unsigned frames=0, over=0, order=0; uint64_t worst=0;
    animoff_uncover_begin();
    while (round9_pending() || d.completion_owed.count || d.completion_repair) {
        uint64_t c=round7_frame(); frames++; assert(frames<3000);
        if (c>worst) worst=c;
        if (c>ROUND9_BUDGET_NS) {
            over++;
            fprintf(stderr,"animoff %s %ux%u frame %u: work_us=%llu scene_px=%llu\n",what,W,H,frames,(unsigned long long)(c/1000u),(unsigned long long)d.frame_stats.scene_px);
        }
        order+=animoff_uncover_order(what,frames);
    }
    uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
    if (over || order || in || out) {
        (*failed)++;
        fprintf(stderr,"animoff %s %ux%u: %u frames, %u over the budget (worst %llu us), %u out of order, %llu pixels not the scene at rest\n",
            what,W,H,frames,over,(unsigned long long)(worst/1000u),order,(unsigned long long)(in+out));
    } else printf("PASS fx-animoff %ux%u %s: %u frames, max_us=%llu within the budget, painted from the top, exact scene\n",W,H,what,frames,(unsigned long long)(worst/1000u));
}
static void animoff_uncover(void)
{
    unsigned failed=0;
    for (unsigned q=0;q<2;q++) {
        /* Two windows side by side under an 1100x700 window (finding 2). */
        W=q ? 1280 : 1024; H=q ? 1024 : 768; setup(); settle(); d.safe_mode=1;
        (void)round9_window(12,560,500,60,100,1); (void)round9_window(14,360,460,640,120,2);
        int i=round9_window(20,1100,700,40,60,5);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        desk_minimize(&d,i); animoff_uncover_drain("minimise over two windows side by side",&failed);
        desk_minimize(&d,i); animoff_uncover_drain("restore over two windows side by side",&failed);
        desk_animate_close(&d,i); desk_drop_client(&d,i); animoff_uncover_drain("close over two windows side by side",&failed);
        round8_done();
        /* Ten staggered 600x420 windows under a (W-40)x(H-120) window (findings 1 and 3). */
        W=q ? 1280 : 1024; H=q ? 1024 : 768; setup(); settle(); d.safe_mode=1;
        int under[10];
        for (int k=0;k<10;k++) under[k]=round9_window(40+2*k,600,420,20+k*60,20+k*50,10u+(uint32_t)k);
        i=round9_window(70,W-40,H-120,10,10,5);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        desk_minimize(&d,i); animoff_uncover_drain("minimise over ten windows",&failed);
        desk_minimize(&d,i); animoff_uncover_drain("restore over ten windows",&failed);
        /* A drag of an uncovered window (the sixth: wholly on the screen at
         * both sizes, as a copy needs) from the refresh of the minimise on:
         * the debt leaves room in its list for the copy. */
        desk_minimize(&d,i);
        unsigned nocopy=0, over=0; uint64_t worst=0;
        for (unsigned k=0;k<12;k++) {
            struct desk_client *c=&d.clients[under[5]];
            desk_move(&d,under[5],c->frame.x+6,c->frame.y+3);
            nocopy+=!(d.copy_pending && d.copy_client==under[5]);
            uint64_t w=round7_frame(); if (w>worst) worst=w; if (w>ROUND9_BUDGET_NS) over++;
        }
        (void)animoff_drain("drag after a minimise over ten windows",-1,&failed);
        if (nocopy || over) { failed++; fprintf(stderr,"animoff drag beside a minimise over ten windows %ux%u: %u moves without a copy, %u frames over the budget (worst %llu us)\n",W,H,nocopy,over,(unsigned long long)(worst/1000u)); }
        else printf("PASS fx-animoff %ux%u drag beside a minimise over ten windows: 12 moves by copy, max_us=%llu within the budget, exact scene\n",W,H,(unsigned long long)(worst/1000u));
        desk_minimize(&d,i); animoff_uncover_drain("restore over ten windows",&failed);
        desk_animate_close(&d,i); desk_drop_client(&d,i); animoff_uncover_drain("close over ten windows",&failed);
        round8_done();
        /* Ten small windows (240x160): cheap frames, a debt in many pieces.
         * The debt keeps room in its list for the drag's copy. */
        W=q ? 1280 : 1024; H=q ? 1024 : 768; setup(); settle(); d.safe_mode=1;
        for (int k=0;k<10;k++) under[k]=round9_window(40+2*k,240,160,30+k*70,30+k*45,20u+(uint32_t)k);
        i=round9_window(70,W-40,H-120,10,10,5);
        completion_pixel_ns=100; d.time_ns=completion_clock;
        desk_minimize(&d,i);
        nocopy=0; over=0; worst=0;
        for (unsigned k=0;k<12;k++) {
            struct desk_client *c=&d.clients[under[5]];
            desk_move(&d,under[5],c->frame.x+6,c->frame.y+3);
            nocopy+=!(d.copy_pending && d.copy_client==under[5]);
            uint64_t w=round7_frame(); if (w>worst) worst=w; if (w>ROUND9_BUDGET_NS) over++;
        }
        (void)animoff_drain("drag after a minimise over ten small windows",-1,&failed);
        if (nocopy || over) { failed++; fprintf(stderr,"animoff drag beside a minimise over ten small windows %ux%u: %u moves without a copy, %u frames over the budget (worst %llu us)\n",W,H,nocopy,over,(unsigned long long)(worst/1000u)); }
        else printf("PASS fx-animoff %ux%u drag beside a minimise over ten small windows: 12 moves by copy, max_us=%llu within the budget, exact scene\n",W,H,(unsigned long long)(worst/1000u));
        desk_minimize(&d,i); animoff_uncover_drain("restore over ten small windows",&failed);
        desk_animate_close(&d,i); desk_drop_client(&d,i); animoff_uncover_drain("close over ten small windows",&failed);
        round8_done();
    }
    /* A slower machine (400 ns a pixel, the rate learnt first): the frames
     * a close or a minimise uncovers stop at half the frame's budget at
     * that rate (the front-most one alone is 8.5 ms here). */
    W=1024; H=768; setup(); settle(); d.safe_mode=1;
    (void)round9_window(12,560,500,60,100,1); (void)round9_window(14,360,460,640,120,2);
    int i=round9_window(20,1100,700,40,60,5);
    completion_pixel_ns=400; d.time_ns=completion_clock;
    for (uint32_t k=0;k<16;k++) {   /* program repaints (not this lane's: composed whole) teach the rate */
        round9_paint(i,6u+k); damage(i);
        unsigned n=0; while (round9_pending() || d.completion_owed.count) { (void)round7_frame(); assert(++n<3000); }
    }
    assert(d.completion_px && d.completion_ns*1000u/d.completion_px>=300000u);
    desk_minimize(&d,i); animoff_uncover_drain("minimise over two windows side by side at 400 ns a pixel",&failed);
    desk_minimize(&d,i);   /* (the restored window's own frame comes with the change at any rate: not checked here) */
    { unsigned n=0; while (round9_pending() || d.completion_owed.count) { (void)round7_frame(); assert(++n<3000); } }
    desk_animate_close(&d,i); desk_drop_client(&d,i); animoff_uncover_drain("close over two windows side by side at 400 ns a pixel",&failed);
    round8_done();
    assert(!failed);
}
/* fx-ptdesk (acc-indexed-ddraw-640 lost-2, acc-t23 runs 167903c6 and
 * 16c7892f, image dcdb48e0): the screen lost at the end of a display lease
 * is repaired as debt (completion_repair_begin), each frame admitting what
 * the measured rate says fits the refresh. A repair frame preempted inside
 * its composition (on the guest: the shortcut worker lent the normal step
 * while its rescan held the icon cache, links_priority_lend, or a cold
 * path) measured hundreds of milliseconds for a share of rows; the debt's
 * own frames entered that sample whole (compositor.c, redraw_frame's end:
 * completion_ns+=work), the rate went to the ceiling
 * (DESK_HOLD_RATE_MAX_PS, 4 us a pixel: about 2,400 pixels, two rows of
 * 1024, a refresh) and stayed near it for the rest of the episode: the
 * lease-2 screen showed 94 rows a second after the loss.
 * The model: composition at `ptdesk_pixel_ns` a pixel, `ptdesk_fixed_ns`
 * of fixed work in every frame that composes, and one stall of
 * `ptdesk_stall_ns` inside the composition of repair frame
 * `ptdesk_stall_frame` (1-based; 0: none). The whole lost screen must be
 * back within PTDESK_REPAIR_NS of refreshes: the acceptance step reads it
 * one second after the program reported the loss. */
static uint64_t ptdesk_pixel_ns, ptdesk_fixed_ns, ptdesk_stall_ns;
static unsigned ptdesk_stall_frame, ptdesk_frame_no;
/* fx-restoreframe: a window [ptdesk_inflate_from_ns, +ptdesk_inflate_ns) after the revoke
 * (ptdesk_revoke_ns) in which every frame's work takes ptdesk_inflate_x10/10
 * times as long: the frame thread shares the CPU (the shortcut worker's
 * paced rescan beside the first repair on acc-indexed-ddraw-640). */
static uint64_t ptdesk_revoke_ns, ptdesk_inflate_from_ns, ptdesk_inflate_ns;
static unsigned ptdesk_inflate_x10;
/* fx-restoreframe: and `ptdesk_wait_ns` of display waits before the debt
 * is sized, which the frame's cost sample leaves out (redraw_frame's end
 * subtracts desk_accel_waited_ns: vertical blank, beam, flip). TCG's quiet
 * repairs (acc-t23 e79f7b1f, image b70c6346: 18-20 frames, 295-317 ms,
 * 104-116 ns a pixel at their end, composition plus present 100-130 ns a
 * pixel in their turn-cost windows) are this model at 100 ns a pixel, 0.5 ms
 * of fixed work and 5 ms of such waits: 19 frames at 112 ns. The weak
 * compositor.c default answers 0; this one counts the model's waits. */
static uint64_t ptdesk_wait_ns, ptdesk_waited_ns;
uint64_t desk_accel_waited_ns(const struct desktop *dd)
{ (void)dd; return ptdesk_waited_ns+(d.frame_stats.frames ? ptdesk_wait_ns : 0); }
static uint64_t ptdesk_clock(void)
{
    uint64_t px=d.frame_stats.scene_px, w=px*ptdesk_pixel_ns;
    if (d.frame_stats.frames) w+=ptdesk_wait_ns;
    if (px) w+=ptdesk_fixed_ns+(ptdesk_frame_no==ptdesk_stall_frame ? ptdesk_stall_ns : 0);
    if (ptdesk_inflate_x10 && d.now_ns>=ptdesk_revoke_ns+ptdesk_inflate_from_ns && d.now_ns<ptdesk_revoke_ns+ptdesk_inflate_from_ns+ptdesk_inflate_ns) {
        uint64_t waited=d.frame_stats.frames ? ptdesk_wait_ns : 0;   /* a display wait is the display's time: not inflated */
        w=(w-waited)*ptdesk_inflate_x10/10u+waited;
    }
    return d.now_ns+w;
}
#define PTDESK_REPAIR_NS 600000000ull
static unsigned ptdesk_repair(unsigned w, unsigned h, uint64_t pixel_ns, uint64_t fixed_ns, uint64_t stall_ns, unsigned stall_frame,
                              uint64_t *rate_ps)
{
    W=w; H=h; setup(); settle();
    int a=round9_window(12,600,420,20,44,1); (void)round9_window(14,500,350,(int)W-560,(int)H-420,2);
    ptdesk_pixel_ns=pixel_ns; ptdesk_fixed_ns=fixed_ns; ptdesk_stall_ns=stall_ns; ptdesk_stall_frame=stall_frame; ptdesk_frame_no=0;
    d.time_ns=ptdesk_clock;
    /* What ordinary frames taught before the lease (a window repainted at the same price). */
    for (uint32_t k=0;k<8;k++) { round9_paint(a,3u+k); damage(a); unsigned n=0; while (round9_pending()) { ptdesk_frame_no=0; (void)round7_frame(); assert(++n<3000); } }
    d.v3_lease_state=1; d.v3_lease_window=0x7ffffff0u; d.v3_lease_pid=0; d.v3_lease=NULL; desk_v3_revoke(&d);
    assert(!d.v3_lease_state);
    for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;
    unsigned frames=0;
    while (count_colour(ROUND8_FULL,0xff00ffu) && frames<3000u) { ptdesk_frame_no=frames+1u; (void)round7_frame(); frames++; }
    *rate_ps=d.completion_px ? d.completion_ns*1000u/d.completion_px : 0;
    unsigned n=0; ptdesk_frame_no=0; while (round9_pending() || d.completion_owed.count || d.completion_repair) { (void)round7_frame(); assert(++n<6000); }
    uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
    assert(!in && !out);
    d.time_ns=NULL; round8_done();
    return frames;
}
/* fx-restoreframe (the addendum of 2026-12-20 08:20: a regression that
 * blocks the package). acc-indexed-ddraw-640 lost-1 failed twice in three
 * runs on image b70c6346 (source 24ba1278b): one second after the loss the
 * screen had rows 0-528 of 768, taskbar missing. The first repair after the
 * lease measured: 222 ms in 12 frames, rate 88.8 -> 53.1 ns a pixel (854e92f9a,
 * the paced scan began after most of it); 599 ms in 35 frames, 91.3 -> 185.5
 * (f3f4aa762) and 633 ms in 37 frames, 108.1 -> 195.8 (24ba1278b), both with
 * the shortcut worker's paced rescan (links-scan why=0x4, 237-264 ms) running
 * from 150 ms after the revoke; the later repairs, with nothing beside them,
 * 279-317 ms in 17-19 frames at about 105 ns. The model: TCG's frame (5 ms of
 * work before the debt is sized, 2 ms after its composition, 60 ns a pixel:
 * the later repairs' 18 frames at ~105 ns measured) and the scan's window,
 * in which the frame thread gets a fraction of the CPU. The repair's rows a
 * frame follow its cost samples down; it must still end within its bound
 * (compositor.c repair_bound_ns: 500 ms at 1024x768, so within 31 refreshes
 * of the loss in this model) whatever the samples, and a repair at its true price
 * must be what it was (no share raised: `scheduled=0`). */
const char *desk_repair_record_last(void);   /* compositor.c (host tests) */
/* One frame; 1 when it drew (whose display waits then count). Review r1
 * finding 2: at real cadence a frame longer than a refresh delays the next to
 * the first refresh after its end (compositor.c's frame pacing), so the model
 * advances the clock past the frame's modelled end. */
static uint64_t restoreframe_end_ns;   /* the modelled end of the last frame */
static int restoreframe_step(void)
{
    memset(&d.frame_stats,0,sizeof(d.frame_stats));
    d.now_ns+=DESK_FRAME_NS; desk_animation_tick(&d); d.next_frame_ns=d.now_ns;
    int drew=frame();
    uint64_t end=ptdesk_clock();
    restoreframe_end_ns=end;
    while (d.now_ns+DESK_FRAME_NS<end) d.now_ns+=DESK_FRAME_NS;
    return drew;
}
static unsigned restoreframe_repair(unsigned w, unsigned h, uint64_t pixel_ns, uint64_t wait_ns, uint64_t fixed_ns,
                                    unsigned inflate_x10, uint64_t from_ns, uint64_t len_ns, int trace, unsigned *rows_1s, unsigned *scheduled,
                                    uint64_t *wall_ns)
{
    W=w; H=h; setup(); settle();
    int a=round9_window(12,600,420,20,44,1); (void)round9_window(14,500,350,(int)W-560,(int)H-420,2);
    ptdesk_pixel_ns=pixel_ns; ptdesk_fixed_ns=fixed_ns; ptdesk_wait_ns=wait_ns; ptdesk_waited_ns=0;
    ptdesk_stall_ns=0; ptdesk_stall_frame=0; ptdesk_frame_no=0; ptdesk_inflate_x10=0;
    d.time_ns=ptdesk_clock;
    for (uint32_t k=0;k<8;k++) { round9_paint(a,3u+k); damage(a); unsigned n=0; while (round9_pending()) { if (restoreframe_step()) ptdesk_waited_ns+=ptdesk_wait_ns; assert(++n<3000); } }
    d.v3_lease_state=1; d.v3_lease_window=0x7ffffff0u; d.v3_lease_pid=0; d.v3_lease=NULL;
    ptdesk_revoke_ns=d.now_ns; ptdesk_inflate_x10=inflate_x10; ptdesk_inflate_from_ns=from_ns; ptdesk_inflate_ns=len_ns;
    memset(&d.frame_stats,0,sizeof(d.frame_stats));   /* the revoke is not inside the last frame (the clock reads its pixels) */
    desk_v3_revoke(&d);
    assert(!d.v3_lease_state);
    for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;
    unsigned frames=0; *rows_1s=0; *scheduled=0; *wall_ns=0;
    uint64_t last_ns=d.completion_ns, last_px=d.completion_px;
    while (count_colour(ROUND8_FULL,0xff00ffu) && frames<3000u) {
        uint64_t begin=d.now_ns+DESK_FRAME_NS;
        if (restoreframe_step()) ptdesk_waited_ns+=ptdesk_wait_ns;
        frames++;
        *wall_ns=restoreframe_end_ns-ptdesk_revoke_ns;   /* the end of the repair's last frame so far */
        if (trace) {
            /* the frame's admitted pixels and the cost sample the repair took from it (ps a pixel) */
            uint64_t px=d.completion_px>last_px ? d.completion_px-last_px : 0, ns=d.completion_ns>last_ns ? d.completion_ns-last_ns : 0;
            printf("  restoreframe trace %ux%u x%u.%u frame %2u at %4llu ms: scene_px=%7llu sample_ps=%7llu rate_ps=%7llu lost_rows=%u\n",W,H,inflate_x10/10u,inflate_x10%10u,frames,
                (unsigned long long)((begin-ptdesk_revoke_ns)/1000000u),(unsigned long long)d.frame_stats.scene_px,
                (unsigned long long)(px ? ns*1000u/px : 0),(unsigned long long)(d.completion_px ? d.completion_ns*1000u/d.completion_px : 0),
                (unsigned)(count_colour(ROUND8_FULL,0xff00ffu)/W));
        }
        last_ns=d.completion_ns; last_px=d.completion_px;
        if (!*rows_1s && d.now_ns-ptdesk_revoke_ns>=1000000000ull) *rows_1s=(unsigned)(H-count_colour(ROUND8_FULL,0xff00ffu)/W)+1u;
    }
    unsigned n=0; ptdesk_frame_no=0; ptdesk_inflate_x10=0;
    while (round9_pending() || d.completion_owed.count || d.completion_repair) { if (restoreframe_step()) ptdesk_waited_ns+=ptdesk_wait_ns; assert(++n<6000); }
    uint64_t out=0, in=round9_wrong(ROUND8_FULL,&out);
    assert(!in && !out);
    d.time_ns=NULL; round8_done();
    ptdesk_wait_ns=ptdesk_waited_ns=0;
    return frames;
}
static void restoreframe_repair_bound(void)
{
    /* parent_ms: a machine whose pixels cost more than the bound allows (review
     * r1 finding 1: 400-800 ns, an estimate for a 1998 baseline desktop): the
     * bound is best effort there, so the repair must end no later than the
     * parent compositor's (634, 971, 1273 ms) with no frame over the budget.
     * heavy: a competitor taking most of the CPU for the whole repair (review
     * r1 finding 2): the bound is out of reach, and no frame may carry the
     * debt left at the bound (each frame within inflate x the budget). */
    static const struct { unsigned w, h; uint64_t pixel_ns, wait_ns, fixed_ns; unsigned x10; uint64_t from_ns, len_ns; int at_price; unsigned parent_ms; int heavy; const char *what; } cases[]={
        {1024,768,100,5000000,500000,0,0,0,1,0,0,"TCG, nothing beside the repair"},
        {1024,768,100,5000000,500000,20,150000000,260000000,0,0,0,"TCG, paced scan from 150 ms for 260 ms, 2x"},
        {1024,768,100,5000000,500000,30,150000000,260000000,0,0,0,"TCG, paced scan from 150 ms for 260 ms, 3x"},
        {1024,768,100,5000000,500000,30,0,2000000000,0,0,1,"TCG, 3x for the whole repair"},
        {1024,768,100,5000000,500000,40,0,2000000000,0,0,1,"TCG, 4x for the whole repair"},
        {1024,768,100,5000000,500000,80,40000000,1000000000,0,0,1,"TCG, 8x from 40 ms for 1 s"},
        {1024,768,122,0,1000000,0,0,0,1,0,0,"T23 (8.2 px/us), nothing beside the repair"},
        {1024,768,122,0,1000000,20,150000000,260000000,0,0,0,"T23, paced scan from 150 ms for 260 ms, 2x"},
        {1024,768,122,0,1000000,40,0,2000000000,0,0,1,"T23, 4x for the whole repair"},
        {1024,768,400,0,1000000,0,0,0,1,634,0,"400 ns a pixel, nothing beside the repair"},
        {1024,768,600,0,1000000,0,0,0,1,971,0,"600 ns a pixel, nothing beside the repair"},
        {1024,768,800,0,1000000,0,0,0,1,1273,0,"800 ns a pixel, nothing beside the repair"},
        {1280,1024,100,5000000,500000,20,150000000,260000000,0,0,0,"TCG 1280x1024, paced scan, 2x"}};
    unsigned failed=0;
    for (unsigned k=0;k<sizeof(cases)/sizeof(*cases);k++) {
        /* 500 ms at 1024x768, the same pace on a larger screen (compositor.c repair_bound_ns), plus the loss's own refresh */
        uint64_t px=(uint64_t)cases[k].w*cases[k].h, bound_ns=px>1024u*768u ? 500000000ull*px/(1024u*768u) : 500000000ull;
        uint64_t limit_ns=cases[k].parent_ms ? (uint64_t)cases[k].parent_ms*1000000ull : bound_ns+DESK_FRAME_NS;
        unsigned rows_1s=0, scheduled=0; uint64_t wall_ns=0;
        unsigned frames=restoreframe_repair(cases[k].w,cases[k].h,cases[k].pixel_ns,cases[k].wait_ns,cases[k].fixed_ns,cases[k].x10,
                                            cases[k].from_ns,cases[k].len_ns,k==1,&rows_1s,&scheduled,&wall_ns);
        const char *rec=strstr(desk_repair_record_last(),"scheduled="), *work=strstr(desk_repair_record_last(),"work_max_us=");
        if (rec) scheduled=(unsigned)strtoul(rec+10,NULL,10);
        unsigned long work_max_us=work ? strtoul(work+12,NULL,10) : 0;
        /* At its true price no repair frame is over the refresh budget,
         * whatever share the bound gave it; beside a heavy competitor no frame
         * is over the budget the competitor leaves (inflate x budget). */
        uint64_t frame_limit_ns=cases[k].heavy ? (uint64_t)ROUND9_BUDGET_NS*cases[k].x10/10u : ROUND9_BUDGET_NS;
        int bad=(!cases[k].heavy && wall_ns>limit_ns) || ((cases[k].at_price || cases[k].heavy) && work_max_us*1000u>frame_limit_ns);
        if (bad) failed++;
        printf("%s fx-restoreframe %ux%u lease repair, %s: last repair frame ends %llu ms after the loss (limit %llu ms%s), %u frames, rows on screen 1 s after the loss %s%u, shares raised by the bound %u, work_max_us=%lu (limit %llu)\n",
            bad ? "FAIL" : "PASS",cases[k].w,cases[k].h,cases[k].what,(unsigned long long)(wall_ns/1000000u),(unsigned long long)(limit_ns/1000000u),
            cases[k].heavy ? ", best effort" : cases[k].parent_ms ? ", the parent's" : "",frames,
            rows_1s ? "" : "all ",rows_1s ? rows_1s-1u : cases[k].h,scheduled,work_max_us,
            (unsigned long long)((cases[k].at_price || cases[k].heavy) ? frame_limit_ns/1000u : 0));
    }
    W=800; H=600;
    assert(!failed);
}
/* fx-restoreframe items 1-3: the frame after a lease. A key pressed during
 * the lease (the program's, or the Alt+Tab that ends it) left
 * frame_input_ns under the whole lease and the first frame after it
 * measured the lease (turn-cost frame_max_us 943103-1020655 under TCG,
 * 94169038 once on the trial machine): the latency now starts when the
 * desktop has the output back. From the revoke to the repair's last row
 * the desktop is "returning" (desk_display_returning: the shortcut worker's
 * scans wait), and one restore-frame record attributes that time. */
const char *desk_restore_record_last(void);   /* compositor.c (host tests) */
static void restoreframe_latency(void)
{
    W=1024; H=768; setup(); settle();
    int a=round9_window(12,600,420,20,44,1); (void)a;
    ptdesk_pixel_ns=100; ptdesk_fixed_ns=500000; ptdesk_wait_ns=5000000; ptdesk_waited_ns=0;
    ptdesk_stall_ns=0; ptdesk_stall_frame=0; ptdesk_frame_no=0; ptdesk_inflate_x10=0;
    d.time_ns=ptdesk_clock;
    for (unsigned k=0;k<4;k++) if (restoreframe_step()) ptdesk_waited_ns+=ptdesk_wait_ns;
    d.v3_lease_state=1; d.v3_lease_window=0x7ffffff0u; d.v3_lease_pid=0; d.v3_lease=NULL;
    /* the lease lasts 90 refreshes; a key reaches the program 1.4 s before it ends */
    for (unsigned k=0;k<90;k++) { (void)restoreframe_step(); if (k==6) d.frame_input_ns=d.now_ns; }
    uint64_t pressed=d.frame_input_ns, revoked=d.now_ns;
    assert(pressed && revoked-pressed>1000000000ull && !desk_display_returning(&d));
    d.stats.frame_max_ns=0;
    desk_v3_revoke(&d);
    assert(!d.v3_lease_state);
    int regained=d.output_regained_ns && desk_display_returning(&d);
    for (size_t k=0;k<(size_t)W*H;k++) screen[k]=0xff00ffu;
    unsigned frames=0, returning_frames=0;
    while ((count_colour(ROUND8_FULL,0xff00ffu) || d.completion_repair) && frames<600u) {
        if (restoreframe_step()) ptdesk_waited_ns+=ptdesk_wait_ns;
        frames++; returning_frames+=desk_display_returning(&d)!=0;
        if (frames==1) {
            /* Review r1 finding 4: a lease or a dark monitor begun mid-repair
             * leaves completion_repair set; it does not hold the links scan. */
            assert(d.completion_repair && desk_display_returning(&d));
            d.v3_lease_state=1; assert(!desk_display_returning(&d)); d.v3_lease_state=0;
            d.monitor_off=1; assert(!desk_display_returning(&d)); d.monitor_off=0;
        }
    }
    int returning_after=desk_display_returning(&d);
    const char *line=desk_restore_record_last();
    unsigned long input_us=0, first_us=0, rows_first=0, frames_rec=0;
    const char *p;
    if ((p=strstr(line,"input_us="))) input_us=strtoul(p+9,NULL,10);
    if ((p=strstr(line,"first_us="))) first_us=strtoul(p+9,NULL,10);
    if ((p=strstr(line,"rows_first="))) rows_first=strtoul(p+11,NULL,10);
    if ((p=strstr(line,"frames="))) frames_rec=strtoul(p+7,NULL,10);
    uint64_t frame_max=d.stats.frame_max_ns;
    /* the latency of the first frame is the revoke's refresh to that frame's end: under two refreshes, not the lease */
    int bad=!regained || frame_max>=2u*DESK_FRAME_NS || returning_after || !returning_frames || !strstr(line,"[desktop] restore-frame done=1 ") ||
            input_us<1000000u || first_us>=DESK_FRAME_NS/1000u*2u || !rows_first || rows_first>=H || frames_rec!=frames;
    printf("%s fx-restoreframe 1024x768 frame latency after a lease with a key pressed 1.4 s before its end: frame_max_us=%llu (was the lease: input_us=%lu), "
           "returning for %u of %u repair frames and not after, first_us=%lu rows_first=%lu\n",
           bad ? "FAIL" : "PASS",(unsigned long long)(frame_max/1000u),input_us,returning_frames,frames,first_us,rows_first);
    if (bad) fprintf(stderr,"restoreframe record: %s",line);
    unsigned n=0; while (round9_pending() || d.completion_owed.count) { (void)restoreframe_step(); assert(++n<3000); }
    d.time_ns=NULL; round8_done(); ptdesk_wait_ns=ptdesk_waited_ns=0;
    W=800; H=600;
    assert(!bad);
}
static void ptdesk_lease_repair(void)
{
    static const struct { uint64_t pixel_ns, fixed_ns, stall_ns; unsigned stall_frame; } cases[]={
        {200,1000000,150000000,1},{200,1000000,150000000,2},{200,1000000,60000000,3},
        {200,3000000,150000000,2},{300,2000000,250000000,1},{120,1000000,100000000,5}};
    unsigned failed=0;
    for (unsigned q=0;q<2;q++) for (unsigned k=0;k<sizeof(cases)/sizeof(*cases);k++) {
        unsigned w=q ? 1280 : 1024, h=q ? 1024 : 768; uint64_t rate=0, base_rate=0;
        unsigned base=ptdesk_repair(w,h,cases[k].pixel_ns,cases[k].fixed_ns,0,0,&base_rate);
        unsigned frames=ptdesk_repair(w,h,cases[k].pixel_ns,cases[k].fixed_ns,cases[k].stall_ns,cases[k].stall_frame,&rate);
        /* One stall costs its own refreshes and at most a quarter more of the
         * repair; and at 1024x768 at up to 200 ns a pixel (the acceptance
         * profile) the whole screen is back within PTDESK_REPAIR_NS of
         * refreshes. */
        uint64_t limit=base+base/4u+(cases[k].stall_ns+DESK_FRAME_NS-1u)/DESK_FRAME_NS;
        if (!q && cases[k].pixel_ns<=200u && limit>PTDESK_REPAIR_NS/DESK_FRAME_NS) limit=PTDESK_REPAIR_NS/DESK_FRAME_NS;
        int bad=frames>limit;
        if (bad) failed++;
        printf("%s fx-ptdesk %ux%u lease repair at %llu ns a pixel, %llu us fixed, stall %llu ms in repair frame %u: screen back in %u frames "
               "(without the stall %u, limit %llu), rate after %llu ps (without %llu)\n",
            bad ? "FAIL" : "PASS",w,h,(unsigned long long)cases[k].pixel_ns,(unsigned long long)(cases[k].fixed_ns/1000u),
            (unsigned long long)(cases[k].stall_ns/1000000u),cases[k].stall_frame,frames,base,(unsigned long long)limit,
            (unsigned long long)rate,(unsigned long long)base_rate);
    }
    W=800; H=600;
    assert(!failed);
}
static const struct { const char *name; void (*run)(void); } completion_round6_more[]={
    {"ptdesk-lease-repair",ptdesk_lease_repair},
    {"restoreframe-repair-bound",restoreframe_repair_bound},{"restoreframe-latency",restoreframe_latency},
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
    {"round8-scanout-debt",completion_round8_scanout_debt},
    {"round9-restore-debt",completion_round9_restore_debt},{"round9-restore-damage",completion_round9_restore_damage},{"round9-restore-placed",completion_round9_restore_placed},{"round9-restore-grown",completion_round9_restore_grown},{"round9-restore-nudged",completion_round9_restore_nudged},
    {"round9-second-open",completion_round9_second_open},
    {"round9-gone-minimise",completion_round9_gone_minimise},{"round9-gone-close",completion_round9_gone_close},{"round9-gone-minimised",completion_round9_gone_minimised},
    {"round9-dragtrail",completion_round9_dragtrail},{"round9-drag-engine",completion_round9_drag_engine},{"round9-drag-dearer",completion_round9_drag_dearer},{"round9-drag-jump",completion_round9_drag_jump},
    {"round9-loss-open",completion_round9_loss_open},{"round9-loss-restore",completion_round9_loss_restore},
    {"round10-modeset",completion_round10_modeset},{"round10-loss",completion_round10_loss},
    {"round10-dragmin",completion_round10_dragmin},{"round10-prestage-move",completion_round10_prestage_move},{"round10-rate",completion_round10_rate},
    {"round10-plain",completion_round10_plain},
    {"round11-noise",completion_round11_noise},{"round11-price",completion_round11_price},{"round11-cheap",completion_round11_cheap},
    {"round11-logon-mode",completion_round11_logon_mode},
    {"animoff-window",animoff_window},{"animoff-raise",animoff_raise},{"animoff-move",animoff_move},{"animoff-lost",animoff_lost},
    {"animoff-stress",animoff_stress},{"animoff-uncover",animoff_uncover}};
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
    /* fx-uiperf round 2 (lead decision D1): the open plays from its click and
     * stages its scene in its playback frames; the PLACE and the resize now
     * come between playback slices. Outside the moving image the screen
     * still keeps its frozen pixels (box_kept skips the image). */
    desk_animate_open(&d,i); assert(d.animation.hold.preparing==1 || playback_staged());
    d.time_ns=sliced_clock;
    /* Invalidate the whole held scene to reproduce a cold multi-slice open. */
    desk_hold_gpu_uncover(&d); d.animation.hold.cpu_cover=d.animation.hold.prefill=0;
    d.animation.hold.todo.count=1; d.animation.hold.todo.boxes[0]=d.animation.hold.box;
    memset(&d.frame_stats,0,sizeof(d.frame_stats)); assert(turn());
    assert((d.animation.hold.preparing || playback_staged()) && box_kept((struct desk_box){0,DESK_TOPBAR,(int)W,(int)H-DESK_BARS},was));
    for (unsigned pass=0;pass<2;pass++) {
        /* First PLACE grows beyond the old hold. The next moves/shrinks
         * inside it, invalidating geometry without growing its union. */
        desk_v3_message(&m,DESK_V3_PLACE,28,2+pass*2,1,1); m.sender_pid=42;
        desk_put32(m.data+16,pass ? 70 : 25); desk_put32(m.data+20,pass ? 100 : 65);
        desk_put32(m.data+24,pass ? 450 : 600); desk_put32(m.data+28,pass ? 320 : 420);
        desk_put32(m.data+32,1); assert(!desk_v3_receive(&d,root,&m));
        memset(&d.frame_stats,0,sizeof(d.frame_stats)); assert(turn());
        assert(d.animation.hold.active && (d.animation.hold.preparing || playback_staged()) && box_kept((struct desk_box){0,DESK_TOPBAR,(int)W,(int)H-DESK_BARS},was));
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
        /* fx-uiperf round 2 (D1): a CPU-path open has no preparation now
         * (only the 3D engine's motion keeps it); each phase is set here, as
         * the 3D path reaches it, and must still be cancelled. */
        assert(d.animation.hold.preparing==1 || playback_staged());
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

/* Direct first-paint safety is also a promise of the scaling/cache paths:
 * a native placeholder must not sample pixels the program is still drawing. */
static void unpublished_native_pixels(void)
{
    setup(); settle();
    int i=launched_slot(10); create(i,11,200,120);
    struct desk_client *c=&d.clients[i]; c->placeholder=1;
    for (unsigned scaled=0;scaled<2;scaled++) {
        c->frame=desk_frame(200+scaled*80,120+scaled*40,40,80);
        c->awaiting_frame=1;
        desk_composite(&d,(struct desk_box){0,0,(int)W,(int)H});
        struct desk_box b=desk_content(c);
        for (int y=b.y;y<b.y+b.h;y++) for (int x=b.x;x<b.x+b.w;x++)
            assert(d.pixels[(size_t)y*W+x]==desk_theme->face);
        c->awaiting_frame=0;
        desk_composite(&d,(struct desk_box){0,0,(int)W,(int)H});
        for (int y=b.y;y<b.y+b.h;y++) for (int x=b.x;x<b.x+b.w;x++)
            assert(d.pixels[(size_t)y*W+x]==COLOUR);
    }
    cleanup();
    puts("PASS fx-uiperf round 4 unpublished first paint: native placeholders stay erased before DAMAGE, also when scaled");
}
int main(void)
{
    unpublished_native_pixels();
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

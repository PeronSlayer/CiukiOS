/* SPDX-License-Identifier: MIT
 * fx-turncost: the desktop loop's fixed work on a turn woken by one client
 * message, replayed through desktop.c's own turn functions (this file is
 * included after desktop.c by shell_launch_test.c, DESK_FOOTPRINT_TEST).
 *
 * Trial upd12t, boot 81 (Half-Life holding the full-screen lease): 110-170
 * desktop turns a second, nearly all woken by hl.exe's requests
 * ("wakes=input:0,ipc:215,timer:2,other:9"), each costing 2.5-2.9 ms
 * ("turn-cost ... ipc-recv=186ms/431 heartbeat=113ms/226 w32-poll=39ms/226
 * input-settings=35ms/226") while the desktop composed nothing
 * (renders_skipped=226).
 *
 * "policy": turn_due.h, the wake classification and the owed predicates.
 * "replay": the lease turn at the trial's wake rate in real time, with the
 * game's working set touched between turns (a cold cache, as on the T23
 * where hl.exe runs between desktop turns), once as the previous loop ran
 * it ("before": every service every turn, every slot visited by the IPC
 * stage, every flush scanning for owned windows) and once as it runs now.
 * The production turn-cost and turn-due records are printed for each. */
#include <time.h>

/* The game's channel: one request a wake (the replay's poll result). */
static struct ciuki_message tc_inbox[4];
static unsigned tc_inbox_n;
static int tc_inbox_fd = -1;
static unsigned tc_receive_cost_us, tc_receives[64];
int ciuki_channel_recv(int fd, struct ciuki_message *m, uint32_t flags)
{
    (void)flags;
    if (tc_receive_cost_us) {
        assert(fd>=0 && fd<64);
        tc_receives[fd]++; model_us+=tc_receive_cost_us;
        errno=EAGAIN; return -1;
    }
    if (fd == tc_inbox_fd && tc_inbox_n) { *m = tc_inbox[--tc_inbox_n]; return 1; }
    errno = EAGAIN; return -1;
}

static uint32_t tc_token;
static int tc_lease_cb(struct desktop *p, uint32_t pid, int acquire, uint32_t w, uint32_t h, uint32_t bpp, uint32_t gen)
{
    (void)pid; (void)w; (void)h; (void)bpp;
    if (acquire) p->v3_lease_tuple = (struct desk_lease_tuple){.token = 7, .generation = gen, .mode = 0x111, .scale = 1,
        .surface = {640, 480, 1280, 640u * 480u * 2u, CIUKI_PRESENT_RGB565}, .native_width = 640, .native_height = 480,
        .native_bpp = 16};
    return 0;
}
static int tc_peer(struct desktop *d, int fd, unsigned pid)
{
    fake_channel(fd); int root = desk_add_client(d, fd); assert(root >= 0);
    struct ciuki_message m; desk_v3_message(&m, DESK_HELLO, 0, 0, 0, 0); m.sender_pid = pid;
    assert(!desk_v3_receive(d, root, &m)); return root;
}
static int tc_window(struct desktop *d, int root, int fd, unsigned id, unsigned w, unsigned h)
{
    fake_surface(fd, w, h, 0x203040);
    struct ciuki_message m; desk_v3_message(&m, DESK_CREATE_WINDOW, 40, ++tc_token, id, 1);
    m.sender_pid = d->clients[root].pid; m.fd_count = 1; m.fds[0] = fd;
    desk_put32(m.data + 16, 0); desk_put32(m.data + 20, 0); desk_put32(m.data + 24, 0);
    desk_put32(m.data + 28, 0); desk_put32(m.data + 32, 0);
    desk_put32(m.data + 36, w); desk_put32(m.data + 40, h); desk_put32(m.data + 44, 1); desk_put32(m.data + 48, 4);
    memcpy(m.data + 52, "Game", 4);
    assert(!desk_v3_receive(d, root, &m));
    for (int i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].v3_peer == (unsigned)root + 1 && d->clients[i].v3_id == id) return i;
    assert(0); return -1;
}

/* Only clock and poll timeout are modeled. Heartbeat dispatch, frame
 * admission, drawing, damage retirement and phase advance are production. */
static uint64_t tc_frame_clock(void) { return monotonic(); }
static int tc_composed_timeout(struct desktop *d)
{
    uint64_t now=monotonic();
    uint64_t wait=desktop_pause_ns(d,now,0,UINT64_MAX);
    assert(wait && wait!=UINT64_MAX);
    desk_turn_due_sleep(&turn_due,now,wait);
    model_us+=(wait+999)/1000; /* the poll timed out; no input/IPC wake */
    now=monotonic(); desktop_turn_begin(now);
    desk_turn_due_begin(&turn_due,now); turn_due.ipc_only=0;
    d->now_ns=now;
    if(d->shell && !d->power.state) { desktop_wait("shell-tick"); desk_shell_tick(d); }
    desktop_turn_heartbeat(d,now,0);
    desk_scene_reconcile(d);
    int ready; fake_presents=0;
    int result=desktop_turn_frame(d,0,&ready);
    assert(!ready || (!result && fake_presents));
    return ready;
}
static void tc_animation_ipc(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,320,240);
    for (int fd=20;fd<23;fd++) { fake_channel(fd); assert(desk_add_client(&d,fd)>=0); }
    timing_model=1; model_us=50000000; d.time_ns=tc_frame_clock;
    memset(&precise_clock,0,sizeof(precise_clock)); /* a new fixture's clock epoch */
    d.animation.active=1; d.next_frame_ns=monotonic()+DESK_FRAME_NS;
    tc_receive_cost_us=6000; memset(tc_receives,0,sizeof(tc_receives));
    /* A slow transport consumes the time budget. Resume after it next
     * turn, including across elapsed frame deadlines; no channel starves. */
    for (unsigned turn=0;turn<6;turn++) {
        /* Each fresh render phase leaves a service slot. */
        d.next_frame_ns=monotonic()+DESK_FRAME_NS;
        uint64_t before=model_us;
        desktop_receive_clients(&d,0);
        if (model_us-before!=tc_receive_cost_us)
            fprintf(stderr,"animation IPC turn=%u elapsed_us=%llu expected=%u now=%llu next=%u\n",
                turn,(unsigned long long)(model_us-before),tc_receive_cost_us,
                (unsigned long long)monotonic(),d.receive_next);
        assert(model_us-before==tc_receive_cost_us);
    }
    for (unsigned fd=20;fd<23;fd++) assert(tc_receives[fd]==2);
    /* A due frame admits zero requests, even if the first would stall.
     * Fairness cursor and EAGAIN/PONG evidence survive the deferral. */
    d.next_frame_ns=monotonic();
    unsigned next=d.receive_next; uint64_t before=model_us;
    tc_receive_cost_us=51091;
    desktop_receive_clients(&d,0);
    assert(model_us==before && d.receive_next==next);
    for (unsigned fd=20;fd<23;fd++) assert(tc_receives[fd]==2);
    tc_receive_cost_us=6000;
    d.animation.active=0;
    d.animation.hold.active=1;
    /* Decoration ended, but the final staging still owns refresh slots. */
    for (unsigned turn=0;turn<3;turn++) {
        d.next_frame_ns=monotonic()+DESK_FRAME_NS;
        uint64_t start=model_us;
        desktop_receive_clients(&d,0);
        assert(model_us-start==tc_receive_cost_us);
    }
    for (unsigned fd=20;fd<23;fd++) assert(tc_receives[fd]==3);
    d.animation.hold.active=0;
    desktop_receive_clients(&d,0);
    for (unsigned fd=20;fd<23;fd++) assert(tc_receives[fd]==4);
    tc_receive_cost_us=0; timing_model=0;
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].channel>=0) desk_drop_client(&d,i);
    fake_reset();
    puts("PASS fx-animhw2 production IPC: animation time budget, fair resumption, ordinary drain restored");
}
static void tc_composed_frames(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,320,240); desk_shell_enable(&d); d.sh.gate=0;
    d.pixels=calloc((size_t)d.width*d.height,4); assert(d.pixels);
    timing_model=1; model_us=50000000; d.time_ns=tc_frame_clock; d.now_ns=monotonic();
    d.v3_lease_state=1; d.v3_lease_composed=1;
    memset(&turn_due,0,sizeof(turn_due));
    fake_presents=0; assert(!desk_redraw(&d) && fake_presents && d.next_frame_ns>d.now_ns);
    /* Seed a moving image only; the loop must create all subsequent damage
     * and deadlines. Its starting scene has already drained completely. */
    assert(!d.damage.count && !d.move_damage.count && !d.present_damage.count);
    d.animation.active=1; d.animation.started=d.now_ns; d.animation.duration=100000000ull;
    d.animation.client=-1; d.animation.e_hi=4096;
    d.animation.from=(struct desk_box){40,60,20,20}; d.animation.to=(struct desk_box){200,120,40,40};
    d.animation.box=d.animation.from;
    d.animation.sprite.img=malloc(20*20*4); assert(d.animation.sprite.img);
    for(unsigned i=0;i<20*20;i++) d.animation.sprite.img[i]=0x1234ab;
    d.animation.sprite.img_w=d.animation.sprite.img_h=20;
    d.animation.sprite.alpha=256;
    unsigned frames=0,moved=0,images=0; uint64_t phase=d.next_frame_ns;
    for(unsigned turn=0;turn<32 && (d.animation.active || d.damage.count ||
            d.move_damage.count || d.present_damage.count || d.cursor_dirty);turn++) {
        if(!tc_composed_timeout(&d)) continue; /* e.g. final small-damage rate cap */
        frames++;
        assert(d.next_frame_ns>phase); phase=d.next_frame_ns;
        moved+=d.animation.box.x>d.animation.from.x;
        for(unsigned i=0;i<d.width*d.height;i++) if(d.pixels[i]==0x1234ab) { images++; break; }
        assert(!d.damage.count && !d.move_damage.count && !d.present_damage.count);
        if (turn==1 && d.animation.active) {
            /* Hardware upd13c: post-render work crosses the planned wake
             * after damage drained. The next image is due, not an empty
             * slot to discard. Exercise the actual native pause decision. */
            model_us=(d.next_frame_ns+1000999ull)/1000ull;
            uint64_t late=monotonic(), old_turn=d.now_ns;
            uint64_t wait=desktop_pause_ns(&d,late,0,UINT64_MAX);
            assert(wait<=1000000ull && d.next_frame_ns<=late);
            assert(desk_frame_due(&d,late) && d.now_ns==old_turn);
        }
    }
    assert(!d.animation.active && frames>=4 && moved>=3 && images>=3);
    /* A real hover deadline opens the clock tooltip. Later internal
     * deadlines must drive its fade and actually change composed pixels. */
    int saved_active=desk_appearance_active;
    struct appearance saved_appearance=desk_appearance,tip_appearance;
    ap_default(&tip_appearance,0); tip_appearance.effects|=AP_MENU_ANIMATION;
    desk_appearance_apply(&tip_appearance);
    struct desk_box clock=desk_shell_clock_box(&d);
    d.mouse_x=clock.x+clock.w/2; d.mouse_y=clock.y+clock.h/2;
    d.sh.hover_target=1; d.sh.hover_since=d.now_ns;
    unsigned steps=0,painted=0,last_step=0,changed=0; uint64_t last_hash=0;
    for(unsigned turn=0;turn<80;turn++) {
        int ready=tc_composed_timeout(&d);
        if(d.sh.tooltip && ready) {
            unsigned step=d.sh.tooltip_fade_step;
            if(step>last_step) steps++;
            last_step=step; painted++;
            uint64_t hash=0;
            for(unsigned i=0;i<d.width*d.height;i++) hash=hash*33+d.pixels[i];
            if(last_hash && hash!=last_hash) changed++;
            last_hash=hash;
            if(!d.sh.tooltip_shown_ns) break;
        }
    }
    if(d.sh.tooltip!=1 || d.sh.tooltip_shown_ns || last_step!=SH_TIP_FADE_STEPS)
        fprintf(stderr,"composed tooltip: now=%llu hover=%d since=%llu tooltip=%d shown=%llu step=%u frames=%u steps=%u changed=%u pause=%u mouse=%d,%d clock=%d,%d,%d,%d\n",
            (unsigned long long)d.now_ns,d.sh.hover_target,(unsigned long long)d.sh.hover_since,d.sh.tooltip,
            (unsigned long long)d.sh.tooltip_shown_ns,last_step,painted,steps,changed,pause_reason,
            d.mouse_x,d.mouse_y,clock.x,clock.y,clock.w,clock.h);
    assert(d.sh.tooltip==1 && !d.sh.tooltip_shown_ns && last_step==SH_TIP_FADE_STEPS);
    assert(steps>=4 && painted>=4 && changed>=3);
    desk_appearance_apply(saved_active ? &saved_appearance : NULL);
    desk_render_release(&d); free(d.pixels); free(d.sh.wall);
    sh_icons_free(&d); free(d.sh.autoplay.workspace); fake_reset(); timing_model=0;
    puts("PASS fx-u13glerror production turns: composed animation completes with real presents/drained damage/compositor phases; hover deadline opens tooltip and fade changes pixels without external wakes");
}

/* ---- policy ---------------------------------------------------------- */
static void tc_policy(void)
{
    struct desk_turn_due t; memset(&t, 0, sizeof(t));
    const uint64_t ms = 1000000ull, base = 50000 * ms;
    /* A full wake runs every service; the first run of each too. */
    desk_turn_due_sleep(&t, base, UINT64_MAX);
    assert(t.planned == UINT64_MAX && !t.ipc_only);
    desk_turn_due_begin(&t, base);
    assert(desk_turn_due(&t, DESK_DUE_HEARTBEAT, 0) && t.last[DESK_DUE_HEARTBEAT] == base);
    t.ipc_only = 1;
    assert(desk_turn_due(&t, DESK_DUE_W32, 0));                               /* never ran: runs */
    /* Client traffic alone, nothing owed, recent run: deferred, bounded. */
    desk_turn_due_begin(&t, base + 7 * ms);
    assert(!desk_turn_due(&t, DESK_DUE_HEARTBEAT, 0));
    assert(t.deferred[DESK_DUE_HEARTBEAT] && desk_turn_due_next(&t) == base + 200 * ms);
    desk_turn_due_begin(&t, base + 8 * ms);
    assert(desk_turn_due(&t, DESK_DUE_HEARTBEAT, 1));                         /* owed: at once */
    assert(!t.deferred[DESK_DUE_HEARTBEAT] && desk_turn_due_next(&t) == UINT64_MAX);
    desk_turn_due_begin(&t, base + 50 * ms);
    assert(!desk_turn_due(&t, DESK_DUE_HEARTBEAT, 0));
    desk_turn_due_begin(&t, base + 108 * ms);
    assert(desk_turn_due(&t, DESK_DUE_HEARTBEAT, 0));                         /* its period */
    /* A deadline the sleep was planned for has come: a full turn. */
    desk_turn_due_sleep(&t, base + 110 * ms, 5 * ms); t.ipc_only = 1;
    assert(t.planned == base + 115 * ms);
    desk_turn_due_begin(&t, base + 112 * ms);
    assert(!desk_turn_due(&t, DESK_DUE_HEARTBEAT, 0));
    desk_turn_due_begin(&t, base + 115 * ms);
    assert(desk_turn_due(&t, DESK_DUE_HEARTBEAT, 0));
    /* Every service of a turn decides on the turn's clock. */
    assert(desk_turn_due(&t, DESK_DUE_REAP, 0) && t.last[DESK_DUE_REAP] == t.last[DESK_DUE_HEARTBEAT]);
    /* A clock that went back (never in production) cannot stall a service. */
    desk_turn_due_begin(&t, base);
    assert(desk_turn_due(&t, DESK_DUE_REAP, 0));
    /* The record, then its counters restart. */
    char line[200]; int n = desk_turn_due_line(&t, line, sizeof(line), 2000 * ms);
    assert(n > 0 && strstr(line, "[desktop] turn-due window_ms=2000 turns=8 ipc_only=7 heartbeat=4/3 w32=1/0 reap=2/0\n"));
    assert(!t.turns && !t.runs[DESK_DUE_HEARTBEAT] && !t.skips[DESK_DUE_HEARTBEAT]);
    /* The poll's wake: client channels alone, readable or writable. */
    struct pollfd fds[6] = {{0, POLLIN, 0}, {1, POLLIN, 0}, {10, POLLIN, 0}, {11, POLLIN, 0}, {12, POLLIN, 0}, {40, POLLIN, 0}};
    int slot[6] = {-1, -1, 3, 4, 5, -1};
    unsigned watched = 5;
    assert(!desktop_wake_ipc_only(fds, slot, 6, watched, 0));                 /* timer */
    fds[2].revents = POLLIN; assert(desktop_wake_ipc_only(fds, slot, 6, watched, 1));
    fds[3].revents = POLLOUT; assert(desktop_wake_ipc_only(fds, slot, 6, watched, 2));
    fds[4].revents = POLLIN | POLLHUP; assert(!desktop_wake_ipc_only(fds, slot, 6, watched, 3));   /* a client went */
    fds[4].revents = POLLERR; assert(!desktop_wake_ipc_only(fds, slot, 6, watched, 3));
    fds[4].revents = POLLNVAL; assert(!desktop_wake_ipc_only(fds, slot, 6, watched, 3));
    fds[4].revents = 0; fds[0].revents = POLLIN; assert(!desktop_wake_ipc_only(fds, slot, 6, watched, 3));   /* input */
    fds[0].revents = 0; fds[1].revents = POLLIN; assert(!desktop_wake_ipc_only(fds, slot, 6, watched, 3));   /* a worker's completion */
    fds[1].revents = 0; fds[5].revents = POLLIN; assert(!desktop_wake_ipc_only(fds, slot, 6, watched, 3));   /* a watch (mixer, session, ...) */
    /* The heartbeat's owed work. */
    static struct desktop d;
    fake_reset(); desk_init(&d, &fake_ops, 320, 240);
    assert(desk_heartbeat_owed(&d));                                           /* no shell: every turn */
    desk_shell_enable(&d); d.sh.gate = 0;
    assert(!desk_heartbeat_owed(&d));
    d.v3_lease_state = 1; assert(!desk_heartbeat_owed(&d));
    d.v3_lease_state = 2; assert(desk_heartbeat_owed(&d));                     /* a lease to revoke */
    d.v3_lease_state = 3; assert(desk_heartbeat_owed(&d));
    d.v3_lease_state = 0; d.v3_reactivate_pending = 1; assert(desk_heartbeat_owed(&d));
    d.v3_reactivate_pending = 0; d.v3_restoring = 1; assert(desk_heartbeat_owed(&d));
    d.v3_restoring = 0; d.session.state = 1; assert(desk_heartbeat_owed(&d));
    d.session.state = 0; d.dosmode.state = 1; assert(desk_heartbeat_owed(&d));
    d.dosmode.state = 0; d.power.state = 1; assert(desk_heartbeat_owed(&d));
    d.power.state = 0; d.animation.active = 1; assert(desk_heartbeat_owed(&d));
    /* A preparation shifted the motion origin away from the frame phase.
     * With no damage yet, wake once for the next compositor frame, rather
     * than once for the old motion tick and again for that frame. */
    d.damage.count=d.move_damage.count=d.present_damage.count=0; d.cursor_dirty=0;
    d.animation.started=base-6000000ull;
    d.next_frame_ns=base+DESK_FRAME_NS;
    assert(desktop_pause_ns(&d,base,0,UINT64_MAX)==DESK_FRAME_NS);
    assert(!desktop_pause_ns(&d,base,1,UINT64_MAX));
    /* No redraw: both an overdue phase and positions rounded to the same
     * pixels must still sample only once per frame. Keep the original
     * phase, including when several refreshes elapsed in another service. */
    d.next_frame_ns=base-3*DESK_FRAME_NS;
    d.animation.started=base; d.animation.duration=500*ms;
    d.animation.kind=DESK_ANIM_CLOSE; d.animation.client=-1;
    d.animation.from=d.animation.to=d.animation.box=(struct desk_box){10,10,20,20};
    d.animation.sprite.alpha=256;
    uint64_t empty_now=base;
    unsigned empty_turns=0;
    while (empty_now<base+200*ms) {
        d.now_ns=empty_now; desk_animation_tick(&d);
        assert(!desk_frame_due(&d,empty_now));
        uint64_t wait=desktop_pause_ns(&d,empty_now,0,UINT64_MAX);
        assert(wait>ms && wait<=DESK_FRAME_NS);
        assert(d.next_frame_ns>empty_now && (d.next_frame_ns-base)%DESK_FRAME_NS==0);
        empty_now+=wait; empty_turns++;
    }
    assert(empty_turns==12);
    assert(desktop_pause_ns(&d,empty_now,1,UINT64_MAX)==0);
    d.animation.started=d.next_frame_ns=0;
    puts("PASS fx-u13anim animation tick shares the compositor phase");
    d.animation.active = 0; d.sh.gate = 1; assert(desk_heartbeat_owed(&d));
    d.animation.hold.active=1; d.next_frame_ns=base+ms;
    assert(!desk_frame_due(&d,base) && desk_frame_due(&d,base+ms));
    assert(desktop_pause_ns(&d,base,0,UINT64_MAX)==ms);
    d.animation.hold.active=0; d.next_frame_ns=0;
    d.sh.gate = 0; assert(!desk_heartbeat_owed(&d));
    /* The Win32 poll's owed work without the Win32 adapter: none (weak). */
    assert(!desk_w32_poll_owed(&d));
    free(d.sh.autoplay.workspace); d.sh.autoplay.workspace = NULL;
    tc_composed_frames();
    tc_animation_ipc();
    puts("PASS fx-turncost policy: full wakes, first runs, owed work and planned deadlines run a service at once; "
         "client-only turns defer it to their first turn after 100 ms, a timer at 200 ms at the latest; "
         "hang-up, error, input, completion and watch wakes are full turns; "
         "heartbeat owed by lease return, reactivation, restore, session, MS-DOS mode, shutdown, animation, gate");
}

/* ---- replay ---------------------------------------------------------- */
#define TC_TRANSPORTS 4
struct tc_run {
    unsigned turns, timer_turns, heartbeats, w32_runs, reaps, replies, max_gap_ms, sends, stop_gap_ms;
    uint64_t busy_cycles, cycles, ns;
    struct { const char *name; uint64_t cycles; uint32_t count; } marks[TURN_MARKS];
};
static unsigned char *tc_game;
static size_t tc_game_size;
static volatile unsigned tc_sink;
/* The game between two desktop turns: its working set evicts the
 * desktop's lines and TLB entries (T23: 256 KB L2, 64-entry data TLB). */
static void tc_play(void)
{
    for (size_t i = 0; i < tc_game_size; i += 64) tc_sink += tc_game[i]++;
}
static void tc_accumulate(struct tc_run *r)
{
    for (unsigned i = 0; i < TURN_MARKS && turn_marks[i].name; i++) {
        unsigned k = 0;
        while (k < TURN_MARKS && r->marks[k].name && r->marks[k].name != turn_marks[i].name) k++;
        if (k == TURN_MARKS) continue;
        r->marks[k].name = turn_marks[i].name;
        r->marks[k].cycles += turn_marks[i].cycles; r->marks[k].count += turn_marks[i].count;
        r->busy_cycles += turn_marks[i].cycles;
    }
}
/* The previous loop's IPC stage: every slot, open or not, through
 * desk_receive_turn, and every flush of a transport scanning the table for
 * owned windows (owned_owed forced, which is that loop's code). */
static void tc_head_receive(struct desktop *d)
{
    int quiet = d->v3_lease_state == 1 && rx_polled_valid;
    for (int i = 0; i < DESK_CLIENTS; i++) {
        int open = d->clients[i].channel >= 0;
        if (open && !d->clients[i].v3_peer) d->clients[i].owned_owed = 1;
        if (quiet && open && rx_polled[i] && rx_polled_fd[i] == d->clients[i].channel &&
            desk_receive_skip(d, i, rx_polled_ns)) { desk_lease_turns.skipped++; continue; }
        if (lease_turn_start && open) desk_lease_turns.receives++;
        desk_receive_turn(d, i, desktop_receive);
    }
    rx_polled_valid = 0;
}
/* The previous loop's watchdog publication scanned the table under a lease
 * whenever no damage was retained (its answer was then forced to 0). */
static unsigned tc_head_watchdog(const struct desktop *d)
{
    unsigned work = d->damage.count || d->move_damage.count || d->present_damage.count || d->cursor_dirty;
    for (unsigned i = 0; i < DESK_CLIENTS && !work; i++) {
        const struct desk_client *c = &d->clients[i];
        work = c->channel >= 0 && (c->gl_present_request || c->gfx_pending ||
            (c->awaiting_frame && !c->launch_feedback_remote) || c->launch_frame_pending);
    }
    return work;
}
static struct pollfd tc_fds[DESK_CLIENTS + 2];
static int tc_slot[DESK_CLIENTS + 2];
/* One lease turn in main()'s order (desktop.c), up to its poll. */
static unsigned tc_nfds;
static void tc_turn(struct desktop *d, int before, struct tc_run *run, uint64_t *mixer_next)
{
    uint64_t now = monotonic();
    d->now_ns = now; d->mailbox_retry = 0;
    desktop_turn_begin(now);
    desk_turn_due_begin(&turn_due, now);
    lease_turn_start = d->v3_lease_state == 1 ? now : 0;
    if (lease_turn_start) desk_lease_turns.turns++;
    desktop_wait("mixer-poll"); mixer_poll(d, now, mixer_next);
    unsigned w32 = turn_due.runs[DESK_DUE_W32], beats = turn_due.runs[DESK_DUE_HEARTBEAT], reaps = turn_due.runs[DESK_DUE_REAP];
    if (before) { desktop_wait("w32-poll"); desk_w32_poll(d); run->w32_runs++; }
    else desktop_turn_w32(d, 0);
    desktop_stage(STALL_INPUT);
    desktop_watchdog_work(d); if (before) (void)tc_head_watchdog(d);
    desktop_stage(STALL_IPC);
    unsigned sent = fake_sent;
    if (before) tc_head_receive(d); else desktop_receive_clients(d, 0);
    run->replies += fake_sent - sent;
    now = monotonic();
    if (before) { desktop_wait("heartbeat"); desk_heartbeat(d, now); sound_notifications(d); run->heartbeats++; }
    else desktop_turn_heartbeat(d, now, 0);
    desktop_wait("input-late");
    static const unsigned stages[] = {STALL_DISPLAY, STALL_THEME, STALL_LAUNCH, STALL_SHELL};
    for (unsigned k = 0; k < 4; k++) {
        desktop_watchdog_work(d); if (before) (void)tc_head_watchdog(d);
        desktop_stage(stages[k]);
    }
    desktop_wait("input-settings"); input_settings_apply(d);
    desktop_wait("frame-prep");
    desk_scene_reconcile(d);
    if (d->v3_lease_state == 1 && desk_frame_due(d, monotonic())) { desk_lease_turns.renders_skipped++; desk_lease_frame_skipped(d); }
    desktop_watchdog_work(d); if (before) (void)tc_head_watchdog(d);
    desktop_watchdog_render(0);
    desktop_stage(STALL_REPORT);
    if (before) {
        int status; launch_service(d);
        while (waitpid(-1, &status, WNOHANG) > 0) {}
        run->reaps++;
    } else desktop_turn_reap(d);
    if (!before) {
        run->w32_runs += turn_due.runs[DESK_DUE_W32] - w32;
        run->heartbeats += turn_due.runs[DESK_DUE_HEARTBEAT] - beats;
        run->reaps += turn_due.runs[DESK_DUE_REAP] - reaps;
    }
    desktop_stage(STALL_IDLE);
    turn_mark("pause");
    uint64_t sleep_now = monotonic();
    uint64_t wait = desktop_pause_ns(d, sleep_now, 0, UINT64_MAX);
    /* The poll set (main's loop over the client table). */
    unsigned nfds = 0;
    tc_slot[nfds] = -1; tc_fds[nfds++] = (struct pollfd){d->input, POLLIN, 0};
    tc_slot[nfds] = -1; tc_fds[nfds++] = (struct pollfd){-1, POLLIN, 0};
    for (int i = 0; i < DESK_CLIENTS; i++) if (d->clients[i].channel >= 0 && !d->clients[i].spawn_pending) {
        tc_slot[nfds] = i;
        tc_fds[nfds++] = (struct pollfd){d->clients[i].channel, POLLIN | (d->clients[i].tx_count ? POLLOUT : 0), 0};
    }
    if (!before) {
        uint64_t due = desk_turn_due_next(&turn_due);
        if (due != UINT64_MAX) { uint64_t left = due > sleep_now ? due - sleep_now : 0; if (left < wait) wait = left; }
    }
    desk_turn_due_sleep(&turn_due, sleep_now, wait);
    turn_mark_sleep();
    tc_nfds = nfds;
}
/* The poll's answer (main's classification): the game's channel readable
 * (a client wake), or nothing (the sleep's deadline came: a timer wake). */
static void tc_wake(int ipc, uint64_t sleep_now)
{
    memset(rx_polled, 0, sizeof(rx_polled));
    int ready = 0;
    for (unsigned k = 0; k < tc_nfds; k++) {
        tc_fds[k].revents = ipc && tc_fds[k].fd == tc_inbox_fd ? POLLIN : 0;
        ready += tc_fds[k].revents != 0;
        if (tc_slot[k] >= 0) { rx_polled[tc_slot[k]] = !tc_fds[k].revents; rx_polled_fd[tc_slot[k]] = tc_fds[k].fd; }
    }
    rx_polled_ns = sleep_now; rx_polled_valid = 1;
    if (ipc) desk_lease_turns.wake_ipc++; else desk_lease_turns.wake_timer++;
    turn_due.ipc_only = desktop_wake_ipc_only(tc_fds, tc_slot, tc_nfds, tc_nfds, ready);
    assert(turn_due.ipc_only == (unsigned)ipc);
}
static uint64_t tc_ns(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static void tc_replay_one(int before, unsigned rate, unsigned seconds, struct tc_run *run)
{
    static struct desktop d;
    memset(run, 0, sizeof(*run));
    fake_reset(); struct desk_ops ops = fake_ops;
    desk_init(&d, &ops, 640, 480); desk_shell_enable(&d); d.sh.gate = 0;
    d.pixels = calloc(640 * 480, 4); assert(d.pixels);
    memset(&desktop_watchdog, 0, sizeof(desktop_watchdog)); desktop_watchdog.desktop = &d;
    memset(&turn_due, 0, sizeof(turn_due)); memset(&desk_lease_turns, 0, sizeof(desk_lease_turns));
    d.now_ns = monotonic();
    /* The game: one transport, a full-screen window and three helper
     * windows; three other programs' transports with one window each. */
    unsigned pid = 60;
    int root = tc_peer(&d, 10, pid), game = tc_window(&d, root, 20, 1, 640, 480);
    for (unsigned k = 0; k < 3; k++) (void)tc_window(&d, root, 21 + (int)k, 2 + k, 64, 32);
    for (unsigned k = 0; k < TC_TRANSPORTS - 1; k++) {
        int other = tc_peer(&d, 11 + (int)k, 70 + k);
        (void)tc_window(&d, other, 30 + (int)k, 1, 200, 100);
    }
    desk_focus(&d, game); d.v3_lease = tc_lease_cb;
    struct ciuki_message m; desk_v3_message(&m, DESK_V3_LEASE, 16, ++tc_token, 1, 1); m.sender_pid = pid;
    desk_put32(m.data + 16, 1); desk_put32(m.data + 20, 640); desk_put32(m.data + 24, 480); desk_put32(m.data + 28, 16);
    assert(!desk_v3_receive(&d, root, &m) && d.v3_lease_state == 1);
    /* The desktop retains its damage for the lease's end (renders_skipped
     * every turn in the trial). */
    desk_damage_add(&d.damage, (struct desk_box){0, 0, 640, 480}, 640, 480);
    for (int i = 0; i < DESK_CLIENTS; i++) desk_flush(&d, i);
    fake_sent = 0;
    tc_inbox_fd = d.clients[root].channel;
    uint64_t period = 1000000000ull / rate, start = tc_ns(), next = start, last_beat = 0, mixer_next = 0;
    uint64_t tsc0 = turn_tsc(), window_at = start;
    (void)desk_turn_cost_line((char[8]){0}, 8, start);   /* the record's window starts here */
    memset(turn_marks, 0, sizeof(turn_marks)); turn_count = 0;
    char line[448];
    unsigned beats_before = 0;
    int ipc = 1;   /* the first turn follows the lease's grant: a full one (ipc_only 0) */
    next += period;
    while (tc_ns() < start + (uint64_t)seconds * 1000000000ull) {
        /* The game's request of this wake: SetCursorPos (opcode 68). */
        if (ipc) {
            desk_v3_message(&tc_inbox[0], DESK_V3_WARP, 8, ++tc_token, 1, 1); tc_inbox[0].sender_pid = pid;
            desk_put32(tc_inbox[0].data + 16, 320); desk_put32(tc_inbox[0].data + 20, 240); tc_inbox_n = 1;
        }
        if (fake_sent > 1900) fake_sent = 0;
        unsigned replies = run->replies;
        tc_turn(&d, before, run, &mixer_next);
        if (ipc) assert(!tc_inbox_n && run->replies > replies);   /* read and answered in its own turn */
        else run->timer_turns++;
        run->turns++;
        if (run->heartbeats != beats_before) {
            uint64_t now = tc_ns();
            if (last_beat && (now - last_beat) / 1000000ull > run->max_gap_ms) run->max_gap_ms = (unsigned)((now - last_beat) / 1000000ull);
            last_beat = now; beats_before = run->heartbeats;
        }
        uint64_t now = tc_ns();
        if (now - window_at >= 2000000000ull) {
            tc_accumulate(run);
            int n = desk_turn_cost_line(line, sizeof(line), now);
            if (n) printf("%s %s", before ? "BEFORE" : "AFTER", line);
            n = desk_turn_due_line(&turn_due, line, sizeof(line), now - window_at);
            if (n && !before) printf("AFTER %s", line);
            n = desk_lease_record_line(line, sizeof(line), now - window_at, "armed-cover");
            if (n) printf("%s %s", before ? "BEFORE" : "AFTER", line);
            window_at = now;
        }
        tc_play();
        /* The next wake: the game's next request, or the sleep's own
         * deadline if it comes first (a timer wake, as the poll returns). */
        uint64_t wake = next, planned = turn_due.planned;   /* monotonic(): the desktop's clock, as tc_ns() */
        ipc = !(planned < next);
        if (!ipc) wake = planned;
        now = tc_ns();
        if (wake > now) {
            struct timespec nap = {(time_t)((wake - now) / 1000000000ull), (long)((wake - now) % 1000000000ull)};
            nanosleep(&nap, NULL);
        }
        tc_wake(ipc, monotonic());
        if (ipc) next += period;
    }
    tc_accumulate(run);
    run->cycles = turn_tsc() - tsc0; run->ns = tc_ns() - start;
    if (!before) {
        /* The traffic stops. A client-only turn that deferred the services
         * left a deadline: the timer wake at it runs them, at most twice
         * their period after their last run. */
        while (!turn_due.deferred[DESK_DUE_HEARTBEAT]) {
            desk_v3_message(&tc_inbox[0], DESK_V3_WARP, 8, ++tc_token, 1, 1); tc_inbox[0].sender_pid = pid;
            desk_put32(tc_inbox[0].data + 16, 320); desk_put32(tc_inbox[0].data + 20, 240); tc_inbox_n = 1;
            tc_turn(&d, 0, run, &mixer_next); tc_wake(1, monotonic());
        }
        uint64_t last = turn_due.last[DESK_DUE_HEARTBEAT], planned = turn_due.planned;
        assert(planned <= last + 2 * DESK_DUE_PERIOD_NS);   /* or an earlier deadline of its own */
        uint64_t now = tc_ns();
        if (planned > now) {
            struct timespec nap = {(time_t)((planned - now) / 1000000000ull), (long)((planned - now) % 1000000000ull)};
            nanosleep(&nap, NULL);
        }
        tc_wake(0, monotonic());
        unsigned beats = turn_due.runs[DESK_DUE_HEARTBEAT];
        tc_turn(&d, 0, run, &mixer_next);
        assert(turn_due.runs[DESK_DUE_HEARTBEAT] == beats + 1 && !turn_due.deferred[DESK_DUE_HEARTBEAT]);
        run->stop_gap_ms = (unsigned)((turn_due.last[DESK_DUE_HEARTBEAT] - last) / 1000000ull);
    }
    tc_inbox_fd = -1;
    d.clients[game].v3_lease_wanted = 0; desk_v3_revoke(&d);
    for (int i = 0; i < DESK_CLIENTS; i++) desk_drop_client(&d, i);
    desk_render_release(&d); free(d.pixels); d.pixels = NULL;
    sh_icons_free(&d); free(d.sh.wall); free(d.sh.background); free(d.v3_links);
    d.sh.wall = d.sh.background = NULL; d.v3_links = NULL;
    free(d.sh.autoplay.workspace); d.sh.autoplay.workspace = NULL;
}
static void tc_report(const char *mode, const struct tc_run *r)
{
    double per_us = (double)r->cycles / ((double)r->ns / 1000.0);
    printf("TURNCOST %s turns=%u timer_turns=%u rate=%.0f/s busy_us_per_turn=%.1f heartbeat_runs=%u w32_runs=%u reap_runs=%u "
           "heartbeat_max_gap_ms=%u marks:", mode, r->turns, r->timer_turns, r->turns / ((double)r->ns / 1e9),
           (double)r->busy_cycles / per_us / r->turns, r->heartbeats, r->w32_runs, r->reaps, r->max_gap_ms);
    for (unsigned k = 0; k < TURN_MARKS && r->marks[k].name; k++)
        if ((double)r->marks[k].cycles / per_us / r->turns >= 0.05)
            printf(" %s=%.2fus/%u", r->marks[k].name, (double)r->marks[k].cycles / per_us / r->turns, r->marks[k].count);
    printf("\n");
}
static void tc_replay(unsigned rate, unsigned seconds, size_t game_mib)
{
    tc_game_size = game_mib << 20; tc_game = calloc(1, tc_game_size ? tc_game_size : 1); assert(tc_game);
    struct tc_run before, after;
    tc_replay_one(1, rate, seconds, &before);
    tc_report("before", &before);
    tc_replay_one(0, rate, seconds, &after);
    tc_report("after", &after);
    /* Every request was read and answered in the turn it woke. */
    assert(before.replies >= before.turns - before.timer_turns && after.replies >= after.turns - after.timer_turns);
    /* Before: every service every turn. */
    assert(before.heartbeats == before.turns && before.w32_runs == before.turns && before.reaps == before.turns);
    /* After: each service at its period (100 ms) plus its first run. */
    double s = (double)after.ns / 1e9;
    assert(after.heartbeats <= (unsigned)(s * 10.0) + 3 && after.heartbeats >= (unsigned)(s * 10.0 * 0.8));
    assert(after.w32_runs <= (unsigned)(s * 10.0) + 3 && after.reaps <= (unsigned)(s * 10.0) + 3);
    assert(after.max_gap_ms <= 100 + 1000 / rate + 20);
    /* A stream of client wakes adds no timer wakes of its own. */
    assert(after.timer_turns <= 2u * seconds);
    assert(after.stop_gap_ms <= 2 * 100 + 20);
    printf("PASS fx-turncost replay: %u client wakes a second under a lease; heartbeat, Win32 poll and reap ran %u/%u/%u "
           "times in %u turns (%u timer wakes; before: every turn), at most %u ms apart; when the traffic stops the "
           "deferred deadline runs them %u ms after their last run; every request answered in its own turn; "
           "busy %.1f -> %.1f us a turn on this host\n", rate, after.heartbeats,
           after.w32_runs, after.reaps, after.turns, after.timer_turns, after.max_gap_ms, after.stop_gap_ms, (double)before.busy_cycles / ((double)before.cycles / ((double)before.ns / 1000.0)) / before.turns,
           (double)after.busy_cycles / ((double)after.cycles / ((double)after.ns / 1000.0)) / after.turns);
    free(tc_game); tc_game = NULL;
}
/* fx-uiperf round 2: the frame decision's fixed work (the turn-cost record's "frame-prep": desk_scene_reconcile,
 * the shell's reconcile with it) on a shell desktop with 1 and with 16 windows, one call a turn and the cache
 * made cold between turns as above. Trial upd13t boot 159, the Wise installer's progress: frame-prep 112 ms in
 * 105 turns (1.07 ms a turn), 42 frames in 2,024 ms. The shell's reconcile placed each task button with
 * desk_task_button (two passes over the 320 client slots, the toolbar walked twice) and the frame reconcile hit-
 * tested the title buttons with a pass over the slots for each shown window: the cost grew with the windows
 * shown times the 320 slots, and the task buttons' change check looked up each window's icon name (catalogue
 * searches) though a Win32 window's button shows its own icon. Now one pass places every button, one hit test
 * serves every window and a window's own icon is its button's key, so the cost of 16 windows stays within
 * twice the cost of one. */
static double tc_frameprep_us(unsigned windows, unsigned turns)
{
    static struct desktop d;
    fake_reset(); struct desk_ops ops = fake_ops;
    desk_init(&d, &ops, 1024, 768); desk_shell_enable(&d); d.sh.gate = 0;
    d.pixels = calloc(1024 * 768, 4); assert(d.pixels);
    d.now_ns = monotonic();
    for (unsigned k = 0; k < windows; k++) {   /* Win32 windows with their class icon, as the installer's GLBSInstall */
        int peer = tc_peer(&d, 10 + (int)k, 60 + k), w = tc_window(&d, peer, 40 + (int)k, 1, 300, 200);
        struct desk_client *c = &d.clients[w];
        c->v3_icon16 = calloc(256 + 1024, sizeof(uint32_t)); assert(c->v3_icon16);
        c->v3_icon32 = c->v3_icon16 + 256; c->v3_icon_mask = 3;
    }
    unsigned tasks = 0;
    for (int i = 0; i < DESK_CLIENTS; i++) tasks += desk_task_visible(&d.clients[i]) && desk_scene_visible(&d, &d.clients[i]);
    assert(tasks == windows);
    for (int i = 0; i < DESK_CLIENTS; i++) desk_flush(&d, i);
    desk_scene_reconcile(&d);   /* the first records what is shown */
    for (int i = 0; i < DESK_CLIENTS; i++) {   /* every button is placed as desk_task_button places it */
        struct desk_box b = desk_task_button(&d, i);
        assert(!memcmp(&b, &d.task_shown[i].box, sizeof(b)));
    }
    uint64_t total = 0, best = UINT64_MAX;
    for (unsigned t = 0; t < turns; t++) {
        tc_play();
        d.damage.count = 0;
        uint64_t t0 = tc_ns(); desk_scene_reconcile(&d); uint64_t spent = tc_ns() - t0;
        total += spent; if (spent < best) best = spent;
    }
    for (int i = 0; i < DESK_CLIENTS; i++) desk_drop_client(&d, i);
    desk_render_release(&d); free(d.pixels); d.pixels = NULL;
    sh_icons_free(&d); free(d.sh.wall); free(d.sh.background); free(d.v3_links);
    d.sh.wall = d.sh.background = NULL; d.v3_links = NULL;
    free(d.sh.autoplay.workspace); d.sh.autoplay.workspace = NULL;
    printf("FRAMEPREP windows=%u turns=%u reconcile_us=%.1f best_us=%.1f\n", windows, turns, total / 1000.0 / turns, best / 1000.0);
    return total / 1000.0 / turns;
}
static void tc_frameprep(void)
{
    tc_game_size = 8u << 20; tc_game = calloc(1, tc_game_size); assert(tc_game);
    double one = tc_frameprep_us(1, 400), many = tc_frameprep_us(16, 400);
    free(tc_game); tc_game = NULL; tc_game_size = 0;
    printf("FRAMEPREP ratio=%.2f\n", many / one);
    assert(many <= 2.0 * one);
    printf("PASS fx-uiperf frame-prep: the frame decision's reconcile costs %.1f us with 16 windows, %.1f us with 1 "
           "(cold cache, this host): one pass places every task button\n", many, one);
}
/* Boot 159 Wise installer: 42 frames/2024 ms, 491564 scene pixels and
 * 1.446 ms fixed composite work/frame. Model its four damage rectangles,
 * plus 15 background windows and sparse peers. Check every frame against
 * the independent full scene (which does not use the frame's compact walk).
 * Pricing the slot checks at 1.446ms/6256 (the instrumented parent replay) charges the
 * whole old composite intercept to these walks; this is a projection of
 * that component, never a claim about hardware's total busy percentage. */
static void tc_painter(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,1024,768);
    /* Only progress is damaged here. Freeze the scene clock so the full
     * oracle cannot redraw an undamaged top-bar second between frames. */
    timing_model=1; model_us=50000000; d.time_ns=tc_frame_clock;
    d.pixels=calloc(1024*768,4); assert(d.pixels);
    int top=-1;
    for (unsigned k=0;k<16;k++) {
        int peer=tc_peer(&d,10+(int)k,60+k);
        top=tc_window(&d,peer,40+(int)k,1,479,333);
        /* These are running installer windows, with an already published
         * first image, rather than native launch placeholders. */
        struct ciuki_message m; desk_v3_message(&m,DESK_DAMAGE,16,++tc_token,1,1);
        m.sender_pid=d.clients[peer].pid;
        desk_put32(m.data+24,479); desk_put32(m.data+28,333);
        assert(!desk_v3_receive(&d,peer,&m));
    }
    d.now_ns=monotonic(); assert(!desk_redraw(&d));
    struct desk_box content=desk_content(&d.clients[top]);
    uint32_t *expected=calloc(1024*768,4); assert(expected);
    uint64_t visits=0, elapsed=0;
    for (unsigned frame=0;frame<42;frame++) {
        for (unsigned r=0;r<4;r++) {
            struct desk_box b={content.x+20+(int)r*70,content.y+40,1,20};
            for (int y=0;y<20;y++) ((uint32_t *)d.clients[top].pixels)[(size_t)(40+y)*479+20+r*70]^=0x5a5a5a;
            desk_damage_add(&d.damage,b,d.width,d.height);
        }
        fake_presents=0;
        d.now_ns=monotonic(); uint64_t start=tc_ns(); assert(!desk_redraw(&d)); elapsed+=tc_ns()-start;
        visits+=d.frame_stats.painter_slots;
        struct desktop *oracle=malloc(sizeof(*oracle)); assert(oracle); *oracle=d; oracle->pixels=expected;
        desk_composite(oracle,(struct desk_box){0,0,1024,768});
        if (memcmp(expected,d.pixels,1024*768*4)) {
            for (unsigned p=0;p<1024*768;p++) if (expected[p]!=d.pixels[p]) {
                fprintf(stderr,"PAINTER mismatch frame=%u x=%u y=%u expected=%08x actual=%08x\n",
                    frame,p%1024,p/1024,expected[p],d.pixels[p]); break;
            }
            assert(!"painter differs from full scene");
        }
        free(oracle);
    }
    double projected=visits*(1446000.0/6256.0)/1e6;
    printf("PAINTER frames=42 rects=4 windows=16 slots_per_frame=%.1f host_us_per_frame=%.1f fixed_projection_ms=%.3f old_fixed_ms=60.732 window_ms=2024\n",
        visits/42.0,elapsed/42000.0,projected); fflush(stdout);
    assert(visits && visits<=42u*6256u/3u);
    assert(projected<60.732/3);   /* at least two thirds of the priced slot work removed */
    free(expected);
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    desk_render_release(&d); free(d.pixels); d.pixels=NULL;
    timing_model=0;
    puts("PASS fx-uiperf round 4 painter: installer damage exact; occupied-window walks replace sparse-table walks");
}
static void test_turncost(const char *which)
{
    if (!strcmp(which, "policy")) tc_policy();
    else if (!strcmp(which, "frameprep")) tc_frameprep();
    else if (!strcmp(which, "painter")) tc_painter();
    else if (!strcmp(which, "replay")) tc_replay(150, 4, 8);
    else if (!strcmp(which, "replay-warm")) tc_replay(150, 4, 0);
    else if (!strcmp(which, "replay-200")) tc_replay(200, 4, 8);
    else { fprintf(stderr, "unknown turncost case %s\n", which); abort(); }
}

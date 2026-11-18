/* SPDX-License-Identifier: MIT
 * fx-lockspin: acc-accounts saver-refused. After the screen saver locked the
 * session, LOGON's secure console owned the screen and the session desktop's
 * input grant answered -EBUSY. redraw_frame returned at the pointer
 * synchronisation with the frame deadline unchanged, the retained damage
 * stayed due and the loop turned every 1 ms (serial: "loop turns=699
 * short=699 top=frame:699" per 2 s; desktop 822 permille while ACCOUNT ran
 * the wrong password's key derivation, so LOGON_UI's call timed out).
 * This replays the production loop functions (desk_input, desk_shell_tick,
 * desk_frame_due, desk_redraw, desk_pointer_tick, desktop_pause_ns) in
 * virtual time and counts the wake-ups of one simulated second. */
static uint64_t lockspin_now;
static uint64_t lockspin_clock(void) { return lockspin_now; }
static int lockspin_hidden;
static unsigned lockspin_presents, lockspin_fence_polls;
static int lockspin_position(struct desktop *d, int publish)
{ (void)d; (void)publish; return lockspin_hidden ? -EBUSY : 0; }
static int lockspin_present(int fd, int surface, const struct ciuki_rect *rect)
{
    (void)fd; (void)surface; (void)rect;
    if (lockspin_hidden) { errno=EBUSY; return -1; }
    lockspin_presents++; return 0;
}
static int lockspin_fence(int fd, uint64_t fence, uint16_t op, uint32_t timeout, struct ciuki_batch_reply *reply)
{
    (void)fd; (void)fence; (void)timeout;
    if (op==CIUKI_FENCE_WAIT) lockspin_fence_polls++;
    memset(reply,0,sizeof(*reply));
    return lockspin_hidden ? -EBUSY : 0;   /* visible: answered, not yet CPU-safe */
}
/* One simulated second of service turns; returns the wake-ups. */
static unsigned lockspin_second(struct desktop *d)
{
    unsigned turns=0;
    uint64_t end=lockspin_now+1000000000ull;
    while (lockspin_now<end) {
        d->now_ns=lockspin_now;
        desk_shell_tick(d);
        desk_scene_reconcile(d);
        if (desk_frame_due(d,lockspin_now)) (void)desk_redraw(d);
        desk_pointer_tick(d);
        uint64_t wait=desktop_pause_ns(d,lockspin_now,0,UINT64_MAX);
        if (wait>1000000000ull) wait=1000000000ull;   /* the loop's idle wake */
        if (!wait) wait=1;
        turns++; lockspin_now+=wait;
    }
    return turns;
}
static void test_lockspin(void)
{
    static struct desktop d;
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=lockspin_present;
    desk_init(&d,&ops,320,240); desk_shell_enable(&d);
    d.pixels=calloc(320*240,4); assert(d.pixels);
    d.time_ns=lockspin_clock; d.pointer_position=lockspin_position;
    d.saver_poll=UINT64_MAX;    /* no screen-control service in this replay */
    lockspin_now=d.now_ns=5000000000ull;
    lockspin_hidden=0;
    d.now_ns=lockspin_now; desk_shell_tick(&d);
    assert(!desk_redraw(&d) && lockspin_presents);
    /* The tray clock capsule under the pointer (fx-startbar hover) and a
     * brightness OSD (fx-powerdisp) are live when the console goes away. */
    struct desk_box clock=desk_shell_clock_box(&d);
    if (clock.w>0) { d.mouse_x=clock.x+clock.w/2; d.mouse_y=clock.y+clock.h/2; }
    d.sh.osd_until_ns=lockspin_now+500000000ull;
    unsigned visible=lockspin_second(&d);
    /* LOGON's secure console takes the screen; the desktop sees the RESYNC
     * (desk_saver_input sends one for the dismissing key as well). */
    lockspin_hidden=1;
    struct ciuki_input_event resync={.type=CIUKI_INPUT_RESYNC};
    d.now_ns=lockspin_now; desk_input(&d,&resync);
    assert(d.pointer_resync && d.damage.count);
    unsigned hidden[3];
    for (unsigned k=0;k<3;k++) hidden[k]=lockspin_second(&d);
    unsigned presents=lockspin_presents;
    printf("fx-lockspin: turns per second visible=%u hidden=%u,%u,%u refused_frames=%u\n",
           visible,hidden[0],hidden[1],hidden[2],d.refused_frames);
    for (unsigned k=0;k<3;k++) assert(hidden[k]<=50);
    /* The damage is retained for the console's return, not dropped. */
    assert(d.damage.count || d.cursor_dirty);
    assert(desk_display_refused(&d) && d.next_frame_ns>lockspin_now-DESK_REFUSED_NS);
    /* LOGON gives the console back: its RESYNC ends the wait and the very
     * next turn presents the retained frame. */
    lockspin_hidden=0;
    d.now_ns=lockspin_now; desk_input(&d,&resync);
    assert(!d.refused_frames && desk_frame_due(&d,lockspin_now));
    assert(!desk_redraw(&d) && lockspin_presents>presents && !d.pointer_resync && !d.damage.count);
    /* The same class: a hardware-cursor fence that cannot be polled while the
     * console is hidden, then one that is busy while it is visible. */
    d.fence=lockspin_fence; d.recovering_fence=7; lockspin_hidden=1; lockspin_fence_polls=0;
    desk_damage_add(&d.damage,(struct desk_box){0,0,32,32},d.width,d.height);
    unsigned fenced=lockspin_second(&d);
    printf("fx-lockspin: recovering fence hidden turns=%u polls=%u\n",fenced,lockspin_fence_polls);
    assert(fenced<=50 && lockspin_fence_polls<=50);
    d.refused_frames=0; lockspin_hidden=0; lockspin_fence_polls=0;
    fenced=lockspin_second(&d);
    printf("fx-lockspin: recovering fence busy turns=%u polls=%u\n",fenced,lockspin_fence_polls);
    assert(fenced<=70 && lockspin_fence_polls<=70);   /* the 60 Hz frame cadence, never 1 ms */
    d.recovering_fence=0; d.fence=NULL;
    desk_render_release(&d); free(d.pixels); d.pixels=NULL; free(d.sh.icons); d.sh.icons=NULL;
    puts("PASS fx-lockspin: hidden console keeps damage, wakes <=50/s (pointer GET, fence), RESYNC presents at once");
}

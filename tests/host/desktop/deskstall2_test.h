/* SPDX-License-Identifier: MIT
 * fx-deskstall2: production watchdog/service/render functions, virtual time.
 * No private log contents or application titles are needed for this replay. */
static uint64_t stall2_now;
static uint64_t stall2_clock(void) { return stall2_now; }
static unsigned stall2_present_count;
static int stall2_busy,stall2_error;
static int stall2_present(int fd,int surface,const struct ciuki_rect *rect)
{
    (void)fd; (void)surface; assert(rect->width && rect->height);
    if (stall2_busy || stall2_error) { errno=stall2_busy ? EBUSY : stall2_error; return -1; }
    ++stall2_present_count; return 0;
}
static int stall2_record(uint32_t ms)
{ char line[512]; return desktop_stall_record(ms,line,sizeof(line))>0; }
static void stall2_no_false(const char *which,unsigned records)
{
    if (records) fprintf(stderr,"fx-deskstall2 %s: false_stalls=%u\n",which,records);
    assert(!records);
}
static void test_deskstall2(const char *which)
{
    static struct desktop d;
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=stall2_present;
    desk_init(&d,&ops,320,240); desk_shell_enable(&d); d.sh.gate=1;
    d.pixels=calloc(320*240,4); assert(d.pixels); d.time_ns=stall2_clock;
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog)); desktop_watchdog.desktop=&d;
    stall2_now=d.now_ns=1000000000ull;
    desktop_turn_begin(stall2_now); assert(!desk_redraw(&d));
    desktop_watchdog_frame(&d,0,0); stall2_present_count=0;
    unsigned records=0,frames=0;
    if (!strcmp(which,"completion")) {
        /* A frame finishes 600 ms after its turn began. It is now current. */
        stall2_now+=600000000ull;
        desktop_watchdog_frame(&d,0,0);
        d.damage.count=1; desktop_watchdog_work(&d);
        records=stall2_record(1601); stall2_no_false(which,records);
        assert(stall2_record(2101)); /* no further progress remains observable */
    } else if (!strcmp(which,"worker")) {
        d.sh.wallpaper_pending=1; settings_reload_pending=1;
        desktop_watchdog_work(&d); desktop_stage(STALL_IDLE);
        records=stall2_record(5000); stall2_no_false(which,records);
        d.damage.count=1; desktop_watchdog_work(&d);
        assert(stall2_record(5501));
    } else if (!strcmp(which,"new-input")) {
        /* First input after a long idle period has its own 500 ms budget. */
        stall2_now=d.now_ns=10000000000ull;
        desktop_input_pending(); desktop_stage(STALL_SHELL);
        records=stall2_record(10001); stall2_no_false(which,records);
        assert(stall2_record(10501));
    } else if (!strcmp(which,"new-work")) {
        stall2_now=d.now_ns=10000000000ull;
        d.damage.count=1; desktop_watchdog_work(&d);
        records=stall2_record(10001); stall2_no_false(which,records);
        assert(stall2_record(10501));
    } else {
        assert(!strcmp(which,"ownership"));
        stall2_busy=1;
        /* Sixty seconds of retained damage with delayed background turns,
         * one per second (the compositor's own retry deadline is 100 ms).
         * Real redraw establishes EBUSY; normal loop functions service it. */
        for (unsigned turn=0;turn<60;turn++) {
            stall2_now=d.now_ns=(uint64_t)(1000+turn*1000)*1000000ull;
            desktop_turn_begin(stall2_now);
            d.damage.count=1; desktop_watchdog_work(&d);
            int result=desk_redraw(&d); assert(result==-1 && errno==EBUSY);
            desktop_watchdog_frame(&d,d.presents,result); desktop_stage(STALL_IDLE);
            for (unsigned t=100;t<1000;t+=100) records+=stall2_record((uint32_t)(stall2_now/1000000)+t);
        }
        stall2_no_false(which,records);
        /* A resumed attempt which really blocks is still diagnosed. */
        desktop_watchdog_render(1);
        assert(stall2_record((uint32_t)(stall2_now/1000000)+501));
        /* Ownership return: the retained damage really reaches the display. */
        stall2_busy=0; stall2_now+=1000000000ull; d.now_ns=stall2_now;
        desktop_turn_begin(stall2_now); desktop_watchdog_work(&d);
        assert(!desk_redraw(&d)); desktop_watchdog_frame(&d,0,0);
        frames=stall2_present_count; assert(frames && !d.damage.count);
        d.damage.count=1; desktop_watchdog_work(&d); desktop_stage(STALL_RENDER);
        assert(stall2_record((uint32_t)(stall2_now/1000000)+501));
        /* Repeated non-ownership errors must never hide a genuine stall. */
        const int errors[]={EIO,EAGAIN};
        for (unsigned e=0;e<2;e++) {
            stall2_error=errors[e];
            for (unsigned k=0;k<=DESK_REFUSED_FRAMES;k++) {
                assert(desk_redraw(&d)==-1 && errno==errors[e]);
                desktop_watchdog_frame(&d,0,-1); assert(errno==errors[e]);
            }
            assert(desk_display_refused(&d));
            assert(stall2_record((uint32_t)(stall2_now/1000000)+601));
        }
    }
    printf("PASS fx-deskstall2 %s: false_stalls=%u recovery_presents=%u real_stall_detected=1\n",which,records,frames);
    settings_reload_pending=0; desk_render_release(&d); free(d.pixels); free(d.sh.icons);
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
}

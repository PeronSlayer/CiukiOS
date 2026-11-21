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
    } else if (!strcmp(which,"idle-stall")) {
        /* fx-idlewatch: first debt starts its own budget; subsequent input,
         * damage publication and idle-loop stamps cannot hide a frozen frame.
         * Exercise both debt sources and the 32-bit millisecond wrap. */
        for (unsigned source=0;source<2;source++) {
            uint32_t base=source ? UINT32_MAX-250u : 10000u;
            stall2_now=d.now_ns=(uint64_t)base*1000000ull;
            memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
            desktop_watchdog.desktop=&d;
            d.damage.count=0; d.cursor_dirty=0;
            __atomic_store_n(&desktop_watchdog.frame_ms,base-21097u,__ATOMIC_RELEASE);
            desktop_watchdog_loop(stall2_now,0); desktop_stage(STALL_IDLE);
            assert(!stall2_record(base)); /* idle alone owes no frame */
            if (source) { d.damage.count=1; desktop_watchdog_work(&d); }
            else desktop_input_pending();
            records+=stall2_record(base);
            records+=stall2_record(base+500u);
            assert(stall2_record(base+501u));
            for (unsigned elapsed=100;elapsed<=21000;elapsed+=100) {
                stall2_now=d.now_ns=((uint64_t)base+elapsed)*1000000ull;
                desktop_input_pending(); d.cursor_dirty=1;
                desktop_watchdog_work(&d); desktop_watchdog_loop(stall2_now,0);
            }
            assert(__atomic_load_n(&desktop_watchdog.frame_ms,__ATOMIC_ACQUIRE)==base);
            char line[512];
            assert(desktop_stall_record(base+21097u,line,sizeof(line))>0);
            assert(strstr(line,"stage=idle worker=idle/idle no_frame_ms=21097 input_pending=1 work_pending=1"));
            /* A turn before the frame is due must retain that same debt. */
            errno=0; desktop_watchdog_frame(&d,d.presents,-1);
            assert(stall2_record(base+21097u));
            /* A cursor-only completion acknowledges input without a present. */
            d.damage.count=0; d.cursor_dirty=0;
            errno=0; desktop_watchdog_frame(&d,d.presents,0);
            assert(!__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE));
            records+=stall2_record(base+42194u);
        }
        stall2_no_false(which,records);
        puts("PASS fx-idlewatch: 21097 ms idle stall retained for input/work debt, including clock wrap");
    } else if (!strcmp(which,"turn-cost")) {
        /* fx-w32first2: the desktop thread's busy time by mark, against the
         * real clock (the record converts time-stamp counter cycles with
         * the sample's own window). 200 ms in "w32-poll", 40 ms in
         * "storage-poll", then a 60 ms sleep that is not charged. */
        struct timespec ts; char line[320];
        clock_gettime(CLOCK_MONOTONIC,&ts); uint64_t t0=(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec;
        (void)desk_turn_cost_line(line,sizeof(line),t0);
        desktop_turn_begin(t0);
        const struct { const char *name; uint64_t ns; } spans[2]={{"w32-poll",200000000ull},{"storage-poll",40000000ull}};
        for (unsigned k=0;k<2;k++) {
            desktop_wait(spans[k].name);
            uint64_t now;
            do { clock_gettime(CLOCK_MONOTONIC,&ts); now=(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec; } while (now<t0+spans[k].ns+(k?200000000ull:0));
        }
        desktop_stage(STALL_IDLE);
        struct timespec nap={0,60000000}; nanosleep(&nap,NULL);
        clock_gettime(CLOCK_MONOTONIC,&ts); uint64_t t1=(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec;
        int n=desk_turn_cost_line(line,sizeof(line),t1);
        printf("TURN %s",n>0 ? line : "(none)\n");
        assert(n>0 && strstr(line,"[desktop] turn-cost ") && strstr(line," turns=1 ") && strstr(line," w32-poll="));
        unsigned busy=0,w32=0; const char *at=strstr(line,"busy_ms="); assert(at && sscanf(at,"busy_ms=%u",&busy)==1);
        at=strstr(line," w32-poll="); assert(at && sscanf(at," w32-poll=%ums",&w32)==1);
        assert(busy>=230 && busy<=290 && w32>=190 && w32<=230);   /* the sleep is not busy time */
        /* A quiet sample prints nothing and the counters restarted. */
        desktop_turn_begin(t1); desktop_stage(STALL_IDLE);
        clock_gettime(CLOCK_MONOTONIC,&ts);
        assert(!desk_turn_cost_line(line,sizeof(line),(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec+1000000ull));
        records=0;
    } else if (!strcmp(which,"lease")) {
        /* fx-animfluid: a program holds the full-screen present lease. The
         * desktop composes nothing and keeps its damage for the lease's
         * return, turning every DESK_LEASE_TURN_NS (T23 d44cde08 boot 47:
         * 41 of 43 stall records during Worms Armageddon's lease). */
        d.v3_lease_state=1;
        for (unsigned turn=0;turn<30;turn++) {
            stall2_now=d.now_ns=(uint64_t)(1000+turn*2000)*1000000ull;
            desktop_turn_begin(stall2_now);
            d.damage.count=1; desktop_watchdog_work(&d);
            int result=desk_redraw(&d);
            desktop_watchdog_frame(&d,d.presents,result); desktop_stage(STALL_IDLE);
            for (unsigned t=100;t<2000;t+=100) records+=stall2_record((uint32_t)(stall2_now/1000000)+t);
        }
        stall2_no_false(which,records);
        assert(d.damage.count);   /* retained for the return */
        /* A turn that really blocks under the lease is still diagnosed. */
        desktop_stage(STALL_RENDER); desktop_input_pending();
        assert(stall2_record((uint32_t)(stall2_now/1000000)+2601));
        /* The lease ends: the retained damage is frame debt again, and reaches the display. */
        d.v3_lease_state=0; desktop_stage(STALL_IDLE);
        stall2_now+=2000000000ull; d.now_ns=stall2_now;
        desktop_turn_begin(stall2_now); desktop_watchdog_frame(&d,0,0);
        d.damage.count=1; desktop_watchdog_work(&d);
        assert(stall2_record((uint32_t)(stall2_now/1000000)+501));
        assert(!desk_redraw(&d)); desktop_watchdog_frame(&d,0,0);
        frames=stall2_present_count; assert(frames && !d.damage.count);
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

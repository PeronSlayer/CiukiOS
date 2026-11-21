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
        /* fx-animfluid: the sample's render work follows the marks. */
        struct desk_frame_stats sample={.frames=49,.scene_px=1960000,.lfb_bytes=7840000,
            .composite_ns=167000000ull,.present_ns=231000000ull,.frame_max_ns=44000000ull};
        int full=desk_turn_cost_render(line,sizeof(line),n,&sample);
        printf("TURN %s",line);
        assert(full>n && line[full-1]=='\n' && strstr(line," frames=49 scene_px=1960000 lfb_bytes=7840000 composite_ms=167 present_ms=231 frame_max_us=44000\n"));
        assert(strstr(line,"[desktop] turn-cost ")==line && strstr(line," w32-poll="));
        char small[40]; memcpy(small,"[desktop] turn-cost x\n",23);
        assert(desk_turn_cost_render(small,sizeof(small),22,&sample)==22 && !strcmp(small,"[desktop] turn-cost x\n"));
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
    } else if (!strcmp(which,"menu-rescan")) {
        /* fx-animfluid: every Start menu opening asks the shortcut worker
         * for a scan; its answer repainted the whole screen even when the
         * folders had not changed. Production custom_service, the worker's
         * mailbox filled by hand (no thread, no file access). */
        struct custom_worker *w=&custom_worker;
        memset(w,0,sizeof(*w)); w->desktop=&d; w->started=1;
        assert(!pthread_mutex_init(&w->lock,NULL) && !pthread_cond_init(&w->changed,NULL));
        d.sh.gate=0; d.power.state=1;   /* no new request leaves this harness */
        struct sh_folder_snapshot *a=calloc(1,sizeof(*a)),*b=calloc(1,sizeof(*b)),*c=calloc(1,sizeof(*c));
        assert(a && b && c);
        a->folders_count=SH_ROOTS; a->count=2;
        strcpy(a->entries[0].label,"Calculator"); strcpy(a->entries[0].path,"/Start/Programs/Calculator.lnk"); a->entries[0].folder=-1;
        strcpy(a->entries[1].label,"Notepad"); strcpy(a->entries[1].path,"/Start/Programs/Notepad.lnk"); a->entries[1].folder=-1;
        *b=*a; *c=*a; c->count=3;
        strcpy(c->entries[2].label,"Paint"); strcpy(c->entries[2].path,"/Start/Programs/Paint.lnk"); c->entries[2].folder=-1;
        /* 1. The session's first scan is drawn. */
        w->result=a; w->ready=1; w->result_gen=1; d.sh.custom_gen_want=1;
        custom_service(&d);
        assert(d.sh.custom==a && d.sh.custom_gen_have==1 && d.damage.count && custom_adopt_count[0]==1);
        assert(!desk_redraw(&d)); assert(!d.damage.count);
        unsigned long long first_px=d.frame_stats.scene_px;
        /* 2. The Start menu opens: a scan is asked for, the menu waits for it. */
        desk_menu_open(&d,SH_MENU_START,0,0);
        assert(d.sh.menu_gen==2 && d.sh.custom_gen_want==2);
        assert(!desk_redraw(&d)); assert(!d.damage.count && !d.cursor_dirty);
        d.frame_stats.scene_px=0;
        /* Its answer: the same folders. Nothing is repainted; the wait ends. */
        w->result=b; w->ready=1; w->result_gen=2; w->result_entries=2;
        custom_service(&d);
        assert(d.sh.custom==a && d.sh.custom_gen_have==2 && d.sh.custom_entries==2 && !w->ready && !w->result);
        assert(custom_adopt_count[1]==1 && d.sh.levels==1);
        unsigned long long same_px=0;
        for (unsigned i=0;i<d.damage.count;i++) same_px+=(unsigned long long)d.damage.boxes[i].w*d.damage.boxes[i].h;
        assert(!d.damage.count && !same_px);
        /* 3. A shortcut appeared: the answer is adopted and drawn, as before. */
        desk_menu_close(&d); desk_menu_open(&d,SH_MENU_START,0,0);
        assert(!desk_redraw(&d));
        w->result=c; w->ready=1; w->result_gen=3;
        custom_service(&d);
        assert(d.sh.custom==c && d.sh.custom_gen_have==3 && custom_adopt_count[0]==2 && d.damage.count);
        unsigned long long changed_px=0;
        for (unsigned i=0;i<d.damage.count;i++) changed_px+=(unsigned long long)d.damage.boxes[i].w*d.damage.boxes[i].h;
        assert(changed_px>=320ull*240ull);
        /* 4. An edit's answer and a failed scan are never taken for "the same". */
        assert(!custom_snapshot_same(c,c,0,SH_EDIT_ADD) && !custom_snapshot_same(c,c,-EIO,SH_EDIT_NONE));
        assert(custom_snapshot_same(c,c,0,SH_EDIT_REFRESH) && !custom_snapshot_same(NULL,c,0,0));
        assert(!desk_redraw(&d)); frames=stall2_present_count;
        /* 1024x768: what the unchanged answer cost before (the whole screen:
         * composed at 85 ns a pixel and uploaded at 45 MB/s, the trial
         * machine's rates of docs/validation/fx-t23desk.md) and costs now. */
        printf("MENU-RESCAN unchanged_answer_px=%llu changed_answer_px=%llu first_px=%llu before_px_1024x768=786432 before_t23_model_ms=%u after_px=0 after_t23_model_ms=0\n",
               same_px,changed_px,first_px,(unsigned)((786432ull*85ull+786432ull*4ull*1000ull/45ull)/1000000ull));
        desk_menu_close(&d); free(d.sh.custom); d.sh.custom=NULL; d.sh.gate=1; d.power.state=0;
    } else if (!strcmp(which,"startup")) {
        /* fx-animfluid: the two session-start records of the trial machine
         * (boot 47: "stall stage=idle worker=idle/idle no_frame_ms=549/1098
         * ... work_pending=1 wait=unknown"). The desktop thread was not
         * idle: it had not reached its first turn (the Registry Checker
         * request held it for 1005 ms) and its first frame was owed. The
         * request now runs on a worker (recovery_daily_test.c); a start that
         * blocks is named as one, with its step; a start that does not block
         * and the concealed, idle desktop after it leave no record. */
        uint32_t base=7000u; char line[512];
        desktop_watchdog_arm(&d);
        __atomic_store_n(&desktop_watchdog.frame_ms,base,__ATOMIC_RELEASE);
        __atomic_store_n(&desktop_watchdog.work,1,__ATOMIC_RELEASE);   /* wallpaper_load */
        desktop_startup_wait("recovery-start");
        records+=stall2_record(base+400u);                             /* an ordinary start */
        assert(desktop_stall_record(base+549u,line,sizeof(line))>0);   /* a blocked one */
        assert(strstr(line,"stall stage=startup ") && strstr(line," wait=recovery-start "));
        assert(!strstr(line,"stage=idle") && !strstr(line,"wait=unknown"));
        /* The first turn: a frame is composed (behind the logon screen). */
        stall2_now=d.now_ns=(uint64_t)(base+560u)*1000000ull;
        desktop_turn_begin(stall2_now);
        desktop_startup_wait("late");   /* outside the start it names nothing */
        assert(strcmp(__atomic_load_n(&desktop_watchdog.wait,__ATOMIC_ACQUIRE),"late"));
        d.damage.count=1; d.damage.boxes[0]=(struct desk_box){0,0,320,240}; desktop_watchdog_work(&d);
        assert(!desk_redraw(&d)); desktop_watchdog_frame(&d,0,0); desktop_stage(STALL_IDLE);
        frames=stall2_present_count; assert(frames);
        /* Concealed and idle until LOGON activates the session: turns with
         * nothing due (clock, workers' mailboxes), sampled every 100 ms. */
        for (unsigned turn=0;turn<30;turn++) {
            stall2_now=d.now_ns=(uint64_t)(base+1000u+turn*1000u)*1000000ull;
            desktop_turn_begin(stall2_now); desktop_watchdog_work(&d);
            errno=0; desktop_watchdog_frame(&d,d.presents,-1); desktop_stage(STALL_IDLE);
            for (unsigned ms=100;ms<1000;ms+=100) records+=stall2_record((uint32_t)(stall2_now/1000000)+ms);
        }
        stall2_no_false(which,records);
        /* The start's own record. */
        const uint64_t step[5]={1200000000ull,1500000000ull,1650000000ull,1700000000ull,1702000000ull};
        assert(desk_startup_line(line,sizeof(line),1000000000ull,step)>0);
        assert(!strcmp(line,"[desktop] startup entry_ms=200 shell_ms=300 services_ms=150 display_ms=50 recovery_ms=2 total_ms=702\n"));
        printf("STARTUP %s",line);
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

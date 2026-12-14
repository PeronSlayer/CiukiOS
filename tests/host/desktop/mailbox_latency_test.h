/* SPDX-License-Identifier: MIT
 * Real production locks held for img26's worst recorded 703 ms. Input and
 * frames must continue, and deferred work must recover without a new event. */
pthread_mutex_t *fx_t26_folder_lock(struct desktop *);
pthread_mutex_t *fx_t26_pointer_lock(struct desktop *);
pthread_mutex_t *fx_t26_icons_lock(void);
pthread_mutex_t *fx_t26_fileicons_lock(void);
void fx_t26_folder_result(struct desktop *);
static pthread_mutex_t mailbox_test_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mailbox_test_changed=PTHREAD_COND_INITIALIZER;
static int mailbox_test_entered;
static _Atomic int mailbox_test_held;
static pthread_mutex_t input_policy_gate=PTHREAD_MUTEX_INITIALIZER;
static int input_policy_active,input_policy_delay,input_policy_speed;
static pthread_t input_policy_ui;
static int fx_t26_input_ctl(uint32_t op,void *record,int *result)
{
    if (!input_policy_active || (op!=INPUT_KEYBOARD_SET && op!=INPUT_TOUCHPAD_SET && op!=MIXER_SET_DEFAULTS)) return 0;
#ifndef FX_T26_BASELINE
    assert(!pthread_equal(input_policy_ui,pthread_self()));
#endif
    pthread_mutex_lock(&input_policy_gate);
    if (op==INPUT_KEYBOARD_SET) {
        const struct ciuki_keyboard_settings *keyboard=record;
        input_policy_delay=(int)keyboard->delay; input_policy_speed=(int)keyboard->speed;
    }
    pthread_mutex_unlock(&input_policy_gate); *result=0; return 1;
}
static void *mailbox_test_owner(void *arg)
{
    pthread_mutex_t *lock=arg;
    pthread_mutex_lock(lock);
    pthread_mutex_lock(&mailbox_test_lock);
    mailbox_test_entered=1; mailbox_test_held=1;
    pthread_cond_signal(&mailbox_test_changed); pthread_mutex_unlock(&mailbox_test_lock);
    struct timespec pause={.tv_nsec=703000000}; nanosleep(&pause,NULL);
    pthread_mutex_unlock(lock); mailbox_test_held=0;
    return NULL;
}
static void mailbox_test_wake(void *ctx) { (void)ctx; }
static int mailbox_test_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{ (void)ctx; (void)path; (void)flags; (void)emit; (void)arg; return 0; }
static int mailbox_test_stat(void *ctx,const char *path,struct fm_meta *meta)
{
    (void)ctx;
    if (strcmp(path,DESK_FOLDER)) return -ENOENT;
    *meta=(struct fm_meta){.type=FM_DIR}; return 0;
}
int fx_t26_folder_polls(struct desktop *);
/* fx-t26 Claude review: semantics of the contended and background paths,
 * from the img26 records (every stall while a full-screen DOS VM held the
 * adapter, folder_wait=directory-compare throughout). Each check fails on
 * the first revision of this lane. */
static unsigned review_failures;
#define REVIEW_CHECK(cond) do { if (!(cond)) { printf("FAIL fx-t26 review line %d: %s\n",__LINE__,#cond); review_failures++; } } while (0)
static void test_mailbox_review(void)
{
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.now_ns=monotonic(); d.wake=mailbox_test_wake;
    d.pixels=calloc((size_t)d.width*d.height,4); assert(d.pixels);
    /* 1. A contended launcher mailbox is not a full launch queue. */
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    d.launch=launch_program; d.authority_fd=-1;
    desk_program_add(&d,"control",elf,sizeof(elf));
    launcher.started=1; d.launch_async=1;
    assert(!launcher_inflight());
    pthread_mutex_lock(&launcher.lock);
    REVIEW_CHECK(desk_task_launch(&d,"control",NULL)==0);
    REVIEW_CHECK(d.launch_deferred && launcher.ui_prepared && launcher_inflight());
    pthread_mutex_unlock(&launcher.lock);
    d.mailbox_retry=0; (void)launch_service(&d);
    REVIEW_CHECK(!launcher.ui_prepared && launcher_inflight());
    unsigned queued=0;
    for (unsigned i=0;i<DESK_LAUNCH_JOBS;i++) queued+=launcher.jobs[i].state==LAUNCH_QUEUED;
    REVIEW_CHECK(queued==1);
    puts("PASS fx-t26 review: launch admitted while the launcher mailbox is held; published at the next service");
    /* 2. Power-call contention retries (EAGAIN); it is not an in-flight call. */
    pthread_mutex_lock(&power_call_lock);
    errno=0; REVIEW_CHECK(power_request(&d,2)==-1 && errno==EAGAIN);
    pthread_mutex_unlock(&power_call_lock);
    puts("PASS fx-t26 review: power-call mailbox contention answers EAGAIN");
    /* 3. Esc with no link launch is not swallowed by a contended link worker. */
    struct links_worker *links=calloc(1,sizeof(*links)); assert(links);
    assert(!pthread_mutex_init(&links->mutex,NULL)); assert(!pthread_cond_init(&links->changed,NULL));
    links->desktop=&d; links_worker=links; d.launch_link_until=0;
    pthread_mutex_lock(&links->mutex);
    REVIEW_CHECK(!link_cancel(&d) && !__atomic_load_n(&links->cancel_launch,__ATOMIC_ACQUIRE));
    d.launch_link_until=d.now_ns+1;
    assert(link_cancel(&d) && __atomic_load_n(&links->cancel_launch,__ATOMIC_ACQUIRE));
    pthread_mutex_unlock(&links->mutex);
    links_worker=NULL; pthread_cond_destroy(&links->changed); pthread_mutex_destroy(&links->mutex); free(links);
    puts("PASS fx-t26 review: contended Esc cancels only an active link launch");
    /* 4. The mailbox retry is a frame-bounded deadline, not a 1 ms loop. */
    d.mailbox_retry=1; d.damage.count=d.move_damage.count=d.present_damage.count=0; d.cursor_dirty=0;
    uint64_t pause=desktop_pause_ns(&d,d.now_ns,0,UINT64_MAX);
    REVIEW_CHECK(pause>=DESK_FRAME_NS/2 && pause<=DESK_FRAME_NS && pause_reason==PAUSE_MAILBOX);
    d.mailbox_retry=0;
    puts("PASS fx-t26 review: contended mailbox retried within one frame, not every millisecond");
    /* 5. Ownership deferral is not visible frame debt; repeated other
     * errors still name the refusal and remain observable. */
    d.refused_frames=DESK_REFUSED_FRAMES; d.damage.count=1;
    errno=EBUSY;
    desktop_watchdog_frame(&d,0,-1);
    uint32_t now=(uint32_t)(monotonic()/1000000ull);
    desktop_watchdog.desktop=&d;
    __atomic_store_n(&desktop_watchdog.frame_ms,now-600,__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.work,1,__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.stage,STALL_SHELL,__ATOMIC_RELEASE);
    desktop_wait("shell-done");
    char line[320]; REVIEW_CHECK(!desktop_stall_record(now,line,sizeof(line)));
    errno=EIO; desktop_watchdog_frame(&d,0,-1);
    __atomic_store_n(&desktop_watchdog.frame_ms,now-600,__ATOMIC_RELEASE);
    assert(desktop_stall_record(now,line,sizeof(line))>0);
    REVIEW_CHECK(strstr(line," display=refused\n")!=NULL);
    d.refused_frames=0; desktop_watchdog_frame(&d,0,-1);
    __atomic_store_n(&desktop_watchdog.frame_ms,now-600,__ATOMIC_RELEASE);
    __atomic_store_n(&desktop_watchdog.work,1,__ATOMIC_RELEASE);
    assert(desktop_stall_record(now,line,sizeof(line))>0 && !strstr(line,"display="));
    d.damage.count=0; desktop_watchdog.desktop=NULL;
    puts("PASS fx-t26 review: EBUSY ownership is deferred; genuine failures carry display=refused");
    /* 6. No background theme or folder poll while the display is refused. */
    memset(&settings_writer,0,sizeof(settings_writer));
    assert(!pthread_mutex_init(&settings_writer.lock,NULL)); assert(!pthread_cond_init(&settings_writer.changed,NULL));
    settings_writer_started=settings_writer.live=1; theme_read_pending=0;
    d.refused_frames=DESK_REFUSED_FRAMES;
    (void)theme_poll_async(&d,monotonic()); REVIEW_CHECK(!settings_writer.read_pending && !theme_read_pending);
    d.refused_frames=0;
    (void)theme_poll_async(&d,monotonic()); assert(settings_writer.read_pending && theme_read_pending);
    settings_writer_started=0; theme_read_pending=0;
    pthread_cond_destroy(&settings_writer.changed); pthread_mutex_destroy(&settings_writer.lock);
    static const struct fm_vfs fs={.list=mailbox_test_list,.stat_path=mailbox_test_stat};
    assert(!desk_folder_init(&d,&fs));
    d.refused_frames=DESK_REFUSED_FRAMES; d.now_ns=monotonic(); d.sh.folder->poll_ns=d.now_ns-2000000000ull;
    desk_folder_service(&d); REVIEW_CHECK(!fx_t26_folder_polls(&d));
    d.refused_frames=0; desk_folder_service(&d); assert(fx_t26_folder_polls(&d));
    desk_folder_destroy(&d);
    puts("PASS fx-t26 review: theme and folder polls pause behind a full-screen VM and resume with the display");
    desk_render_release(&d); free(d.pixels); sh_icons_free(&d); free(d.sh.wall);
    if (review_failures) { printf("FAIL fx-t26 review: %u check(s)\n",review_failures); exit(1); }
}
static void test_mailbox_latency(const char *name)
{
    if (!strcmp(name,"review")) { test_mailbox_review(); return; }
    static struct desktop d;
    fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.now_ns=monotonic(); d.wake=mailbox_test_wake;
    d.pixels=calloc((size_t)d.width*d.height,4); assert(d.pixels);
    static const struct fm_vfs fs={.list=mailbox_test_list,.stat_path=mailbox_test_stat};
    struct links_worker *links=NULL;
    pthread_mutex_t *lock=NULL;
    if (!strcmp(name,"theme")) {
        memset(&settings_writer,0,sizeof(settings_writer));
        assert(!pthread_mutex_init(&settings_writer.lock,NULL));
        assert(!pthread_cond_init(&settings_writer.changed,NULL));
        settings_writer_started=settings_writer.live=1;
        settings_writer.notify=mailbox_test_wake;
        static struct ciuki_settings cfg; cfg=d.sh.cfg; cfg.desktop_color=0x123456;
        settings_writer.read_length=cfg_format(&cfg,settings_writer.read_text,sizeof(settings_writer.read_text));
        settings_writer.read_ready=theme_read_pending=1; lock=&settings_writer.lock;
    } else if (!strcmp(name,"input-settings")) {
        memset(&settings_writer,0,sizeof(settings_writer));
#ifndef FX_T26_BASELINE
        settings_writer.run_aux=input_settings_job_run; input_settings_valid=0;
#endif
        settings_writer.notify=mailbox_test_wake;
        assert(!cfg_writer_start(&settings_writer,"unused","unused")); settings_writer_started=1;
        input_policy_ui=pthread_self(); input_policy_active=1; lock=&input_policy_gate;
    } else if (!strcmp(name,"folder")) {
        assert(!desk_folder_init(&d,&fs)); fx_t26_folder_result(&d); lock=fx_t26_folder_lock(&d);
    } else if (!strcmp(name,"links")) {
        links=calloc(1,sizeof(*links)); assert(links);
        assert(!pthread_mutex_init(&links->mutex,NULL)); assert(!pthread_cond_init(&links->changed,NULL));
        links->desktop=&d; links->games_removed=7; links_worker=links;
        d.v3_links_list=links_snapshot; d.v3_links_force=DESK_LINKS_SCAN; lock=&links->mutex;
    } else if (!strcmp(name,"pointer")) {
        d.sh.cfg.pointer_scheme=1;
        desk_pointer_reload(&d);
        for (unsigned i=0;desk_pointer_pending(&d);i++) {
            assert(i<1000); desk_pointer_tick(&d);
            struct timespec pause={.tv_nsec=1000000}; nanosleep(&pause,NULL);
        }
        lock=fx_t26_pointer_lock(&d);
    } else if (!strcmp(name,"icons")) {
        d.icon=du_icon_argb; desk_shell_prepare_icons(&d);
        assert(!du_icons_async_start(mailbox_test_wake,NULL)); lock=fx_t26_icons_lock();
    } else if (!strcmp(name,"fileicons")) {
        assert(!du_file_icons_start(mailbox_test_wake,NULL)); lock=fx_t26_fileicons_lock();
    } else if (!strcmp(name,"wallpaper")) {
        memset(&wallpaper_worker,0,sizeof(wallpaper_worker));
        assert(!pthread_mutex_init(&wallpaper_worker.lock,NULL));
        assert(!pthread_cond_init(&wallpaper_worker.changed,NULL));
        wallpaper_worker.notify=mailbox_test_wake; lock=&wallpaper_worker.lock;
    } else if (!strcmp(name,"media")) {
#ifdef FX_T26_BASELINE
        media_worker.blocking=1; /* production installed the completion notifier */
#endif
        lock=&media_worker.lock;
    }
    else if (!strcmp(name,"launcher")) { launcher.started=1; lock=&launcher.lock; }
    else assert(!"unknown mailbox case");
    assert(lock && !desk_redraw(&d));
    /* fx-b2acc: the icon caches. acc-t23 run f5f4d70d (acc-dos-rott): every
     * turn that owed an icon dropped the render cache and damaged the whole
     * screen while the cache's owner sat preempted inside its lock. Counted
     * here: turns that end with the retained frame invalid while the lock is
     * still held (before: every such turn; now: none), the one repaint after
     * the owner left, and the step lent to the shortcut worker meanwhile. */
    int icon_case=!strcmp(name,"icons") || !strcmp(name,"fileicons");
    unsigned held_repaints=0;
#ifndef FX_B2ACC_BASELINE
    struct links_worker *lender=NULL;
    if (icon_case) {
        memset(&icon_retry,0,sizeof(icon_retry)); links_lend_calls=0; links_lends=0; memset(&icon_retry_seen,0,sizeof(icon_retry_seen));
        lender=calloc(1,sizeof(*lender)); assert(lender); links_worker=lender;
    }
#endif
    pthread_t owner; mailbox_test_entered=0;
    assert(!pthread_create(&owner,NULL,mailbox_test_owner,lock));
    pthread_mutex_lock(&mailbox_test_lock);
    while (!mailbox_test_entered) pthread_cond_wait(&mailbox_test_changed,&mailbox_test_lock);
    pthread_mutex_unlock(&mailbox_test_lock);
    unsigned turns=0,held_turns=0; uint64_t max=0;
    do {
        uint64_t begin=monotonic(); int held=mailbox_test_held;
        d.now_ns=begin; d.mailbox_retry=0;
        struct ciuki_input_event event={.type=CIUKI_INPUT_MOTION,.value=(turns&1) ? 1 : -1,.monotonic_ns=begin};
        desk_input(&d,&event);
        if (!strcmp(name,"theme")) (void)theme_poll_async(&d,begin);
        if (!strcmp(name,"input-settings")) {
            if (turns==5) { d.sh.cfg.repeat_delay=2; d.sh.cfg.repeat_speed=10; }
#ifndef FX_T26_BASELINE
            input_settings_result(&d);
#endif
            input_settings_apply(&d);
        }
        if (!strcmp(name,"folder")) {
            d.sh.folder->poll_ns=begin; desk_folder_service(&d);
            if (held) assert(desk_folder_busy(&d));
        }
        if (links) { links_service(&d); desk_links_refresh(&d); }
        if (!strcmp(name,"pointer") && !turns) { d.sh.cfg.pointer_scheme=2; desk_pointer_reload(&d); }
        if (!strcmp(name,"fileicons")) {
            (void)du_file_icons_generation(); (void)du_file_icon("/mailbox-absent.txt",0,32);
        }
        if (!strcmp(name,"icons")) {
            assert(du_icon_argb("folder",32)); /* cached identity stays available */
            (void)du_icon_argb("fx-t26-missing-icon",32);
        }
        if (!strcmp(name,"wallpaper")) {
            (void)desk_wall_worker_submit(&wallpaper_worker,&wallpaper_request);
            uint32_t *pixels=NULL; int error=0,hit=0;
            (void)desk_wall_worker_take(&wallpaper_worker,1,&pixels,&error,&hit);
        }
        if (!strcmp(name,"media")) {
            int error=media_lock(); if (!error) pthread_mutex_unlock(&media_worker.lock);
        }
        if (!strcmp(name,"launcher")) (void)launch_service(&d);
        desk_shell_tick(&d); fake_presents=0;
        assert(!desk_redraw(&d)); assert(fake_presents);
#ifndef FX_T26_BASELINE
        desktop_mailbox_retries(&d);
        /* Still held after the turn's retries: the owner held the lock all through it. */
        if (icon_case && held && mailbox_test_held && !d.frame_valid) held_repaints++;
        d.mailbox_retry|=du_mailbox_take_retry(&media_worker.ui_retry);
        if (held && turns<5 && strcmp(name,"input-settings")) {
            assert(d.mailbox_retry);
            assert(desktop_pause_ns(&d,monotonic(),0,UINT64_MAX)<=DESK_FRAME_NS);
        }
#endif
        uint64_t cost=monotonic()-begin; if (cost>max) max=cost;
        assert(cost<20000000ull);
        if (held) held_turns++;
        turns++; struct timespec pause={.tv_nsec=2000000}; nanosleep(&pause,NULL);
    } while (mailbox_test_held || turns<5);
    assert(!pthread_join(owner,NULL));
    if (!strcmp(name,"theme")) {
        (void)theme_poll_async(&d,monotonic()); assert(d.sh.cfg.desktop_color==0x123456 && !settings_writer.read_ready);
        settings_writer_started=0; pthread_cond_destroy(&settings_writer.changed); pthread_mutex_destroy(lock);
    }
    if (!strcmp(name,"input-settings")) {
        cfg_writer_stop(&settings_writer); settings_writer_started=0; input_policy_active=0;
        assert(input_policy_delay==2 && input_policy_speed==10);
    }
    if (!strcmp(name,"folder")) {
        desk_folder_service(&d); assert(d.sh.folder->model.count==1);
        assert(!strcmp(d.sh.folder->model.entries[0].name,"from-worker.txt")); desk_folder_destroy(&d);
    }
    if (links) {
        links_service(&d); desk_links_refresh(&d); assert(d.games_removed==7 && links->scan_requested);
        links_worker=NULL; pthread_cond_destroy(&links->changed); pthread_mutex_destroy(&links->mutex); free(links);
    }
    if (!strcmp(name,"pointer")) {
        for (unsigned i=0;d.pointer_scheme_loaded!=2;i++) {
            assert(i<1000); desk_pointer_tick(&d);
            struct timespec pause={.tv_nsec=1000000}; nanosleep(&pause,NULL);
        }
    }
    if (icon_case) {
        printf("fx-b2acc %s held_turns=%u whole_screen_repaints_while_held=%u\n",name,held_turns,held_repaints);
#ifndef FX_B2ACC_BASELINE
        /* Nothing was repainted while the owner held the cache; the debt is kept. */
        assert(!held_repaints && !icon_retry.repaints && icon_retry.owed && icon_retry.waits>ICON_RETRY_FAST);
        /* The first waits follow the mailbox cadence; then the loop's wait carries the doubling interval. */
        assert(icon_retry.interval_ns>=ICON_RETRY_MIN_NS && icon_retry.interval_ns<=ICON_RETRY_MAX_NS && icon_retry_deadline()==icon_retry.next_ns);
        /* The shortcut worker was lent the normal step at every wait (the owner raised to its waiter's priority). */
        assert(links_lend_calls==icon_retry.waits);
        unsigned waits=icon_retry.waits;
        /* Before the interval ends nothing is probed; at its end the cache is free: one repaint, no new event. */
        d.now_ns=icon_retry.next_ns-1; d.mailbox_retry=0; desktop_mailbox_retries(&d);
        assert(icon_retry.owed && !icon_retry.repaints && icon_retry.waits==waits && d.frame_valid && !d.mailbox_retry);
        assert(desktop_pause_ns(&d,d.now_ns,0,UINT64_MAX)<=1);
        d.now_ns=icon_retry.next_ns; d.mailbox_retry=0; desktop_mailbox_retries(&d);
        assert(!icon_retry.owed && icon_retry.repaints==1 && !d.frame_valid && d.mailbox_retry && d.sh.icon_generation==UINT32_MAX);
        fake_presents=0; assert(!desk_redraw(&d) && fake_presents && d.frame_valid);
        /* Paid: later turns repaint nothing and lend nothing. */
        for (unsigned k=0;k<4;k++) { d.now_ns+=DESK_FRAME_NS; d.mailbox_retry=0; desktop_mailbox_retries(&d); assert(d.frame_valid); }
        assert(icon_retry.repaints==1 && links_lend_calls==waits && icon_retry_deadline()==UINT64_MAX);
        /* fx-ptdesk: the sample's record names the waits, the one repaint and the lends; the next sample has none. */
        { char rec[128]; int rn=icon_retry_record_line(rec,sizeof(rec)); char want[128];
          snprintf(want,sizeof(want),"[desktop] icon-retry waits=%u repaints=1 lends=%u owed=0 ",waits,waits);
          assert(rn>0 && !strncmp(rec,want,strlen(want)) && rec[rn-1]=='\n' && !icon_retry_record_line(rec,sizeof(rec))); }
        /* A repaint that is refused again is not repeated at once: the next one is an interval away,
         * and the interval doubles to its bound, so the debt can never make the frame thread busy. */
        uint64_t spent=0; unsigned again=0;
        for (unsigned k=0;k<64;k++) {
            icon_retry.owed=1;                       /* the repaint's own lookups were refused */
            uint64_t before=d.now_ns; unsigned repaints=icon_retry.repaints;
            d.mailbox_retry=0; desktop_mailbox_retries(&d);
            if (icon_retry.repaints==repaints) {     /* not yet: the loop sleeps until the deadline */
                assert(d.frame_valid && icon_retry_deadline()>d.now_ns && icon_retry_deadline()-d.now_ns<=ICON_RETRY_MAX_NS);
                d.now_ns=icon_retry_deadline(); d.mailbox_retry=0; desktop_mailbox_retries(&d);
                assert(icon_retry.repaints==repaints+1);
            }
            fake_presents=0; assert(!desk_redraw(&d)); again++; spent+=d.now_ns-before;
        }
        assert(icon_retry.interval_ns==ICON_RETRY_MAX_NS && spent>=48*ICON_RETRY_MAX_NS);
        printf("PASS fx-b2acc %s held_turns=%u repaints_while_held=0 waits=%u lends=%u repaints_after_release=1 refused_again=%u spaced_ms=%llu\n",
               name,held_turns,waits,links_lend_calls,again,(unsigned long long)(spent/again/1000000ull));
        links_worker=NULL; free(lender); memset(&icon_retry,0,sizeof(icon_retry));
#endif
    }
    if (!strcmp(name,"icons")) du_icons_async_stop();
    if (!strcmp(name,"fileicons")) du_file_icons_stop();
    if (!strcmp(name,"wallpaper")) { pthread_cond_destroy(&wallpaper_worker.changed); pthread_mutex_destroy(lock); }
    if (!strcmp(name,"launcher")) launcher.started=0;
    assert(held_turns>20);
    printf("PASS fx-t26 %s owner_ms=703 turns=%u held_turns=%u max_us=%llu bound_us=20000\n",
        name,turns,held_turns,(unsigned long long)(max/1000));
    desk_pointer_release(&d); desk_render_release(&d); free(d.pixels); sh_icons_free(&d); free(d.sh.wall); free(d.v3_links);
}

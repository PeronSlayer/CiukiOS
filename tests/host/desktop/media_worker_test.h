/* SPDX-License-Identifier: MIT
 * Included after desktop.c; real service turns with 25 ms device queries. */
static void test_slow_media_panel(void)
{
    static struct desktop d;
    fake_reset();desk_init(&d,&fake_ops,640,480);desk_shell_enable(&d);
    media_available=1;media_query_error=media_volume_error=0;
    media_fixture=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_fixture),.removable_mask=1u<<4};
    media_fixture.type[4]=CIUKI_MEDIA_USB;media_fixture.generation[4]=77;
    media_volumes[4]=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_volumes[4]),.drive=4,.flags=CIUKI_MEDIA_REMOVABLE,.generation=77};
    strcpy(media_volumes[4].label,"SLOW VOLUME");
    desk_shell_media_update(&d,&media_fixture);
    media_frame_thread=pthread_self();media_slow_queries=0;media_slow=1;
    struct desk_box icon=desk_shell_tray_icon_box(&d,SH_TRAY_MEDIA);
    d.mouse_x=icon.x+icon.w/2;d.mouse_y=icon.y+icon.h/2;
    assert(desk_shell_button(&d,1,1));desk_shell_button(&d,1,0);
    assert(d.sh.media_open && (d.sh.want_reload&32));
    uint64_t start=monotonic(),max=0;unsigned frames=0;
    desktop_watchdog.desktop=&d;
    while (monotonic()-start<3000000000ull) {
        uint64_t begin=monotonic();d.now_ns=begin;
        __atomic_store_n(&desktop_watchdog.frame_ms,(uint32_t)(begin/1000000ull),__ATOMIC_RELEASE);
        desktop_stage(STALL_SHELL);shell_service(&d);
        uint64_t elapsed=monotonic()-begin;if(elapsed>max)max=elapsed;
        assert(elapsed<100000000ull);
        char stall[512];assert(!desktop_stall_record((uint32_t)(monotonic()/1000000ull),stall,sizeof(stall)));
        if (++frames%60==0)d.sh.want_reload|=32;
        struct timespec pause={.tv_sec=0,.tv_nsec=10000000};nanosleep(&pause,NULL);
    }
    assert(frames>100 && __atomic_load_n(&media_slow_queries,__ATOMIC_RELAXED)>=24);
    assert(d.sh.media.removable_mask==(1u<<4) && d.sh.media_open);
    /* Even a contended mailbox is deferred without blocking a frame. */
    pthread_mutex_lock(&media_worker.lock);
    uint64_t begin=monotonic();assert(!media_read(&d));media_poll(&d);
    assert(monotonic()-begin<100000000ull);pthread_mutex_unlock(&media_worker.lock);
    observers_close(&d);media_slow=0;media_available=0;
    desktop_watchdog.desktop=NULL;desk_render_release(&d);sh_icons_free(&d);fake_reset();
    printf("PASS F2-80 media panel: 25 ms/call, %u frames, max_service_us=%llu, worker-only queries, no media-read frame stall\n",frames,(unsigned long long)(max/1000));
}

/* Real desktop watch_result/media worker/shell service. Device queries cost
 * 25 ms, as in the slow-stick replay; an E: arrival follows service startup
 * by the T23's 3459-1844 ms. Readiness stays level-triggered until GET_STATE. */
static void test_late_media(void)
{
    static struct desktop d;
    fake_reset();desk_init(&d,&fake_ops,1024,768);desk_shell_enable(&d);
    media_available=1;media_query_error=media_volume_error=0;
    media_fixture=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_fixture)};
    memset(media_volumes,0,sizeof(media_volumes));
    media_frame_thread=pthread_self();media_slow_queries=0;media_slow=1;
    media_events=-1;media_fixture_serial=1;media_observed_serial=0;
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
    mixer_available=1;mixer_error=0;mixer_events=-1;
    mixer_fixture=(struct ciuki_mixer_master){.version=CIUKI_AUDIO_VERSION,.size=sizeof(mixer_fixture),.left=50,.right=50};
    unsigned initial_mixer_queries=mixer_queries,mixer_wakes=0;
#endif
    observers_prepare(&d);assert(media_read(&d));
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
    mixer_read(&d);
#endif
    uint64_t start=monotonic(),max=0;unsigned frames=0,wakes=0;int arrived=0;
    while (monotonic()-start<3500000000ull) {
        uint64_t begin=monotonic();d.now_ns=begin;
        int fd=media_watch_fd(&d);
        if (!arrived && begin-start>=1615000000ull && fd>=0) {
            media_fixture.removable_mask=1u<<4;media_fixture.type[4]=CIUKI_MEDIA_USB;
            media_fixture.generation[4]=495;
            media_volumes[4]=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_volumes[4]),
                .drive=4,.flags=CIUKI_MEDIA_REMOVABLE,.generation=495};
            strcpy(media_volumes[4].label,"T23 USB");
            __atomic_add_fetch(&media_fixture_serial,1,__ATOMIC_RELEASE);arrived=1;
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
            mixer_fixture_serial++; /* an EC/master notification at arrival */
#endif
        }
        if (fd>=0 && __atomic_load_n(&media_observed_serial,__ATOMIC_ACQUIRE)!=
                      __atomic_load_n(&media_fixture_serial,__ATOMIC_ACQUIRE)) {
            watch_result(&d,-1,POLLIN);wakes++;
        } else if (fd>=0) watch_result(&d,-1,0);
        /* 101-a: even a frequent shell/network refresh cannot rescan all
         * drives while the native media watch reports no state change. */
        d.sh.want_reload|=32;
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
        if (mixer_watch_fd(&d)>=0) {
            int ready=mixer_observed_serial!=mixer_fixture_serial ? POLLIN : 0;
            watch_result(&d,ready,-1);mixer_wakes+=ready!=0;
        }
#endif
        shell_service(&d);
        uint64_t elapsed=monotonic()-begin;if(elapsed>max)max=elapsed;
        assert(elapsed<100000000ull);frames++;
        struct timespec pause={.tv_sec=0,.tv_nsec=10000000};nanosleep(&pause,NULL);
    }
    assert(arrived && frames>150 && wakes==1);
    assert(d.sh.media.removable_mask==(1u<<4) && d.sh.media.generation[4]==495);
    assert(media_worker.requested==2 && media_observed_serial==media_fixture_serial);
    assert(media_watch_fd(&d)>=0); /* idle and acknowledged: subsequent poll can sleep */
    static const int failures[]={POLLNVAL,POLLERR,POLLHUP};
    for (unsigned i=0;i<sizeof(failures)/sizeof(failures[0]);i++) {
        media_events=1; watch_result(&d,-1,failures[i]);
        assert(media_events==0 && media_watch_fd(&d)<0); /* bounded fallback, no error-ready spin */
    }
#if defined(DESK_FOOTPRINT_TEST) || defined(DESK_POLL_LEDGER_TEST)
    assert(mixer_wakes==1 && mixer_queries==initial_mixer_queries+2);
    assert(mixer_observed_serial==mixer_fixture_serial);mixer_available=0;
#endif
    observers_close(&d);media_slow=0;media_available=0;desk_render_release(&d);sh_icons_free(&d);fake_reset();
    printf("PASS T23 desktop media: +1615 ms E arrival, 25 ms queries, %u service turns, wakes=%u, requests=2, max_service_us=%llu, media/mixer readiness consumed\n",
        frames,wakes,(unsigned long long)(max/1000));
}

/* Complete one real worker request without submitting another request.
 * fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 6): the worker
 * publishes each completion with desk_wake (desktop.h, after it released its
 * mailbox lock); the test waits on that event, its own condition variable
 * signalled by the wake hook, instead of 3000 polls of 1 ms, which a loaded
 * host outran ("media retry worker timeout" with the load average at 16-21).
 * The predicate is checked under the hook's mutex before each wait, so a
 * completion before the hook was installed, or between a check and the wait,
 * is never lost. Bounded generously: a worker that never completes still
 * fails, after 120 s. */
static pthread_mutex_t media_test_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t media_test_done=PTHREAD_COND_INITIALIZER;
static void media_test_wake(void *ctx)
{
    (void)ctx;
    pthread_mutex_lock(&media_test_lock);pthread_cond_broadcast(&media_test_done);pthread_mutex_unlock(&media_test_lock);
}
static void media_retry_collect(struct desktop *d)
{
    __atomic_store_n(&d->wake_ctx,(void *)d,__ATOMIC_RELEASE);
    __atomic_store_n(&d->wake,media_test_wake,__ATOMIC_RELEASE);
    struct timespec deadline;clock_gettime(CLOCK_REALTIME,&deadline);deadline.tv_sec+=120;
    pthread_mutex_lock(&media_test_lock);
    for (;;) {
        pthread_mutex_lock(&media_worker.lock);
        int ready=media_worker.ready && media_worker.completed==media_worker.requested;
        pthread_mutex_unlock(&media_worker.lock);
        if (ready) break;
        if (pthread_cond_timedwait(&media_test_done,&media_test_lock,&deadline)==ETIMEDOUT) {
            pthread_mutex_unlock(&media_test_lock);
            assert(!"media retry worker timeout (120 s)");
        }
    }
    pthread_mutex_unlock(&media_test_lock);
    media_poll(d);
}
static void test_media_retry(void)
{
    /* GET_STATE, a volume query and a CD query can each close the watch. */
    for (unsigned failure=0;failure<3;failure++) {
        static struct desktop d;
        fake_reset();desk_init(&d,&fake_ops,640,480);desk_shell_enable(&d);
        media_available=1;media_query_error=media_volume_error=media_cd_error=0;
        media_fixture=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_fixture)};
        memset(media_volumes,0,sizeof(media_volumes));media_events=-1;
        assert(media_read(&d));media_retry_collect(&d);
        assert(media_watch_fd(&d)>=0);watch_result(&d,-1,0);assert(media_events==1);
        if (failure==0) media_query_error=1;
        else if (failure==1) media_volume_error=1;
        else media_cd_error=1;
        unsigned closed=media_closes,opened=media_opens;
        watch_result(&d,-1,POLLIN);shell_service(&d);media_retry_collect(&d);
        assert(media_watch_fd(&d)<0 && media_closes==closed+1);
        assert(media_events==-1); /* the closed watch no longer confirms readiness support */
        unsigned requested=media_worker.requested;
        media_query_error=media_volume_error=media_cd_error=0;
        /* The normal two-second timer supplies this request; no explicit rescan. */
        assert(!media_worker.rescan);
        d.sh.network_poll_ns=d.now_ns;d.now_ns+=2000000000ull;desk_shell_tick(&d);
        assert(d.sh.want_reload&32);shell_service(&d);
        assert(media_worker.requested==requested+1);media_retry_collect(&d);
        assert(media_opens==opened+1 && media_watch_fd(&d)>=0);
        watch_result(&d,-1,0);assert(media_events==1);
        requested=media_worker.requested;d.sh.want_reload|=32;shell_service(&d);
        assert(media_worker.requested==requested); /* steady state stays event-driven */
        /* A descriptor must exist even if stale confirmation survived its closure. */
        int fd=__atomic_exchange_n(&media_worker.fd,-1,__ATOMIC_ACQ_REL);
        d.sh.want_reload|=32;shell_service(&d);
        assert(media_worker.requested==requested+1);media_retry_collect(&d);
        assert(__atomic_load_n(&media_worker.fd,__ATOMIC_ACQUIRE)==fd);
        observers_close(&d);media_available=0;desk_render_release(&d);sh_icons_free(&d);fake_reset();
    }
    puts("PASS media retry: state/volume/CD query failure closes watch, timer reopens it, steady timer suppressed, live descriptor required");
}

/* Kernel producer coverage lives in atapi_test.inc/fx21_test.c. This consumer
 * replay changes only CD/error state: the mounted drive snapshot stays empty. */
static void test_media_state_change(void)
{
    static struct desktop d;
    static const struct fm_vfs audio_fs={0};
    fake_reset();desk_init(&d,&fake_ops,640,480);desk_shell_enable(&d);
    media_available=1;media_query_error=media_volume_error=media_cd_error=0;
    media_fixture=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_fixture)};
    memset(media_volumes,0,sizeof(media_volumes));memset(media_cd_fixture,0,sizeof(media_cd_fixture));
    media_events=-1;assert(media_read(&d));media_retry_collect(&d);
    assert(media_watch_fd(&d)>=0);watch_result(&d,-1,0);assert(media_events==1);
    struct ciuki_media_state namespace_before=media_fixture;
    for (unsigned arrival=0;arrival<2;arrival++) {
        media_cd_fixture[1]=(struct ciuki_media_cd_state){.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(media_cd_fixture[1]),
            .slot=1,.present=1,.state=arrival ? CIUKI_CD_NO_MEDIUM : CIUKI_CD_READY,
            .audio_ready=!arrival,.generation=42+arrival,.drive=26};
        __atomic_add_fetch(&media_fixture_serial,1,__ATOMIC_RELEASE);
        assert(media_watch_fd(&d)>=0);watch_result(&d,-1,POLLIN);shell_service(&d);
        d.autoplay_fs=&audio_fs;media_retry_collect(&d);d.autoplay_fs=NULL;
        assert(d.sh.autoplay.cd_seen[1]==(arrival ? 0u : 42u));
        assert(!!(d.sh.autoplay.cd_waiting&(1u<<1))==!arrival);
        assert(!memcmp(&namespace_before,&d.sh.media,sizeof(namespace_before)));
    }
    media_fixture.usb_unrecognized++;
    __atomic_add_fetch(&media_fixture_serial,1,__ATOMIC_RELEASE);
    watch_result(&d,-1,POLLIN);shell_service(&d);media_retry_collect(&d);
    assert(d.sh.media.usb_unrecognized==1 && d.sh.notification.active);
    assert(!strcmp(d.sh.notification.title,"USB Device Not Recognized"));
    media_fixture.usb_unrecognized=0;
    assert(!memcmp(&namespace_before,&media_fixture,sizeof(namespace_before)));
    unsigned requested=media_worker.requested;
    watch_result(&d,-1,0);d.sh.want_reload|=32;shell_service(&d);
    assert(media_worker.requested==requested);
    observers_close(&d);media_available=0;memset(media_cd_fixture,0,sizeof(media_cd_fixture));
    desk_render_release(&d);sh_icons_free(&d);fake_reset();
    puts("PASS media non-namespace changes: audio-only CD arrival/removal reaches AutoPlay, USB error raises warning, steady state submits no scan");
}

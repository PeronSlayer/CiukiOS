/* fx-t26: production power adapters with a saturated native thread table. */
static void power_capacity_wake(void *arg) { (void)arg; }
static void power_capacity_wait(struct desktop *d)
{
    for (unsigned k=0;k<1000;k++) {
        power_cleanup_poll(d);
        if (!power_cleanup_busy()) return;
        struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    assert(!"cleanup must finish when pthread_create returns EAGAIN");
}
static void test_power_capacity(void)
{
    struct desktop *d=&shutdown_desktop;
    shutdown_setup();
    assert(!launcher_start(d));
    power_refuse_threads=1; /* img26: every remaining process slot occupied */
    power_kernel_success=1;
    for (int action=1;action<=2;action++) {
        d->wake=power_capacity_wake; d->power.action=action; d->power.serial=(uint32_t)action;
        d->logon_session=1;
        int flushed=-EAGAIN;
        for (unsigned k=0;k<1000 && flushed==-EAGAIN;k++) {
            flushed=session_flush(d);
            struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
        }
        assert(!flushed); d->logon_session=0;
        for (int fd=20;fd<24;fd++) fake_channel(fd);
        unsigned before=fake_live();
        d->media_fd=20; d->network_fd=21; d->mixer_observer_fd=22; d->mixer_fd=23;
        power_prepare(d);
        power_capacity_wait(d);
        assert(fake_live()==before-4);
        for (unsigned k=0;k<1000;k++) {
            int r=power_request(d,action);
            if (!r) break;
            assert(errno==EINPROGRESS || errno==EAGAIN);
            assert(k<999);
            struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
        }
        assert(last_power_action==(action==1 ? CIUKI_POWER_REBOOT : CIUKI_POWER_OFF));
    }
    assert(!power_refused_threads);
    d->wake=NULL; power_refuse_threads=power_kernel_success=0;
    shutdown_cleanup();
    puts("PASS fx-t26 power capacity: restart and off finish registry flush, four observer closes, files/call73 with no available thread slot");
}

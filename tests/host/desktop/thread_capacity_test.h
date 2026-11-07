/* fx-acc27: on-demand desktop jobs with a saturated process thread table.
 * img26 acc-selftest: "[selftest] registry_backup backup_ms=0 result=-11"
 * (cp_job_start -> pthread_create EAGAIN with sixteen persistent threads).
 * SPDX-License-Identifier: MIT */
static int capacity_ran, capacity_notified;
static void capacity_work(void *arg) { (*(int *)arg)++; }
static void capacity_notify(void *arg) { (void)arg; __atomic_add_fetch(&capacity_notified,1,__ATOMIC_RELEASE); }
static void test_thread_capacity(void)
{
    struct desktop *d=&shutdown_desktop;
    shutdown_setup();
    assert(!launcher_start(d));
    startup_refuse_threads=1;
    static struct cp_job jobs[3];
    for (unsigned k=0;k<3;k++) assert(!cp_job_start(&jobs[k],capacity_work,&capacity_ran,capacity_notify,NULL) && jobs[k].shared);
    for (unsigned k=0;k<3;k++) {
        for (unsigned w=0;w<2000 && !cp_job_ready(&jobs[k]);w++) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
        assert(cp_job_ready(&jobs[k]));
        cp_job_finish(&jobs[k]); assert(!jobs[k].started && !jobs[k].shared);
    }
    assert(capacity_ran==3 && __atomic_load_n(&capacity_notified,__ATOMIC_ACQUIRE)==3);
    /* cp_job_finish before completion waits for the shared worker. */
    assert(!cp_job_start(&jobs[0],capacity_work,&capacity_ran,NULL,NULL)); cp_job_finish(&jobs[0]); assert(capacity_ran==4);
    /* fx-desk-threads (img27): the CiukiDOS-mode restart's staging job was a
     * du_job without the spill, so a full budget failed the restart with
     * EAGAIN. It now runs on the launcher worker like every cp_job. */
    uint64_t spilled=launch_spill.ran;
    d->dosmode.prepared=0; d->dosmode.command[0]=d->dosmode.profile_key[0]=d->dosmode.directory[0]=0;
    int r=-1, e=EINPROGRESS;
    for (unsigned w=0;w<2000;w++) {
        errno=0; r=dosmode_boot_prepare(d); e=errno;
        if (r==0 || e!=EINPROGRESS) break;
        struct timespec t={0,1000000}; nanosleep(&t,NULL);
    }
    assert(e!=EAGAIN && e!=EINPROGRESS && launch_spill.ran==spilled+1 && !dosmode_boot_job.started);
    startup_refuse_threads=0;
    shutdown_cleanup();
    puts("PASS fx-acc27 thread capacity: on-demand jobs run on the launcher worker when pthread_create refuses (EAGAIN); finish waits for the shared worker; the CiukiDOS-mode staging job too (fx-desk-threads)");
}

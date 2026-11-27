/* Physical DOS restart follows production G3 and orderly power sequencing.
 * Included after end_session_test.h. SPDX-License-Identifier: MIT */
static unsigned dm_spawns,dm_flushes,dm_cancels;
static int dm_flush_error,dm_cancel_error;
static int dm_launch(struct desktop *d,const struct desk_program *p)
{ (void)d;(void)p;dm_spawns++;return -1; }
static int dm_flush(struct desktop *d)
{ assert(d==&shutdown_desktop && !shutdown_prepares && !shutdown_calls);dm_flushes++;return dm_flush_error; }
static int dm_cancel(struct desktop *d) { assert(d==&shutdown_desktop);dm_cancels++;return dm_cancel_error; }
static void dm_setup(void)
{
    es_setup();struct desktop *d=&shutdown_desktop;
    strcpy(d->programs[0].name,"dosbox");strcpy(d->programs[0].path,"/Programs/dosbox");d->program_count=1;
    d->launch=dm_launch;d->session_flush=dm_flush;d->dosmode_cancel=dm_cancel;
    dm_spawns=dm_flushes=dm_cancels=0;dm_flush_error=dm_cancel_error=0;
}
/* fx-gap61 DOS-9: the kernel's DRIVE_EXPORT/ABSORB as the staging sees them. */
static unsigned dm_exports,dm_discards,dm_export_game;
static int dm_export_error;
int dosbox_real_drive_host(uint32_t op,struct ciuki_dosvm_drive_image *r)
{
    assert(r->version==1 && r->size==sizeof(*r));
    if(op==CIUKI_DOSVM_DRIVE_EXPORT){
        dm_exports++;dm_export_game=r->game;
        if(dm_export_error){errno=dm_export_error;return -1;}
        r->header_lba=0x1234;r->nonce[0]=1;r->nonce[1]=2;r->disk_sectors=262144;r->runs=1;return 0;
    }
    assert(op==CIUKI_DOSVM_DRIVE_ABSORB && r->flags==CIUKI_DOSVM_DRIVE_DISCARD);
    dm_discards++;return 0;
}
static void dm_stage(struct desktop *d)
{
    int r=-1,e=EINPROGRESS;
    for(unsigned w=0;w<5000;w++){
        errno=0;r=dosmode_boot_prepare(d);e=errno;
        if(r==0 || e!=EINPROGRESS)break;
        struct timespec t={0,1000000};nanosleep(&t,NULL);
    }
    assert(r<0 && e!=EINPROGRESS);errno=e;
}
static void test_dos_mode_session(void)
{
    struct desktop *d=&shutdown_desktop;
    dm_setup();int a=shutdown_client(401,"CiukNote",1,2);es_register(a,401);
    assert(!desk_dosmode_request(d,"",0));shell_service(d);
    assert(d->session.state==DESK_SESSION_QUERY && d->session.action==DESK_ACTION_DOSMODE);
    assert(es_last(a,DESK_QUERY_END_SESSION).flags==0);
    es_answer(a,401,DESK_SESSION_VETO);
    assert(!d->power.state && !d->dosmode.state && !dm_spawns && !dm_flushes && !shutdown_calls);
    shutdown_cleanup();
    dm_setup();a=shutdown_client(402,"CiukNote",1,2);es_register(a,402);
    assert(!desk_dosmode_request(d,"C:\\GAMES\\TEST.EXE",1));
    assert(d->dosmode.state==DESK_DOSMODE_CONFIRM);desk_dosmode_confirm(d,0);assert(!d->dosmode.state);
    assert(!desk_dosmode_request(d,"C:\\GAMES\\TEST.EXE",0));shell_service(d);es_answer(a,402,DESK_SESSION_AGREE);
    assert(d->power.state==DESK_POWER_CLOSING && d->power.action==DESK_ACTION_DOSMODE);
    shutdown_at(1500000000ull);assert(!dm_flushes && !shutdown_calls && !dm_spawns);
    shutdown_reap(402,0);shutdown_at(2000000000ull);
    assert(dm_flushes==1 && shutdown_prepares==1 && shutdown_calls==1 && !dm_spawns);
    assert(d->power.state==DESK_POWER_DONE && d->power.action==DESK_ACTION_DOSMODE);
    shutdown_cleanup();
    dm_setup();dm_flush_error=-EIO;
    assert(!desk_dosmode_request(d,"",0));shell_service(d);shutdown_at(2000000000ull);
    assert(dm_flushes && !shutdown_calls && !shutdown_prepares && !dm_spawns);
    dm_cancel_error=-EIO;desk_power_cancel(d);assert(d->power.state && d->dosmode.state && d->power.last_error==EIO && dm_cancels==1);
    dm_cancel_error=0;desk_power_cancel(d);assert(!d->power.state && !d->dosmode.state && dm_cancels==2);
    shutdown_cleanup();
    dm_setup();d->dosmode_restricted=1;assert(!desk_dosmode_available(d));
    assert(desk_dosmode_request(d,"",0)==-EACCES && !d->dosmode.state && !shutdown_calls);
    shutdown_cleanup();
    /* The real native adapter maps DOS mode to the ordinary reboot syscall,
     * after staging; never OFF and never FORCE_REBOOT. */
    dm_setup();d->dosmode.prepared=1;d->power.serial=77;
    power_call_done=power_call_running=power_files_pending=0;power_kernel_success=1;
    unsigned before=__atomic_load_n(&power_kernel_reboots,__ATOMIC_RELAXED);
    assert(power_request(d,DESK_ACTION_DOSMODE)==-1 && errno==EINPROGRESS);
    for(unsigned k=0;k<1000;k++){
        pthread_mutex_lock(&power_call_lock);int done=power_call_done;pthread_mutex_unlock(&power_call_lock);
        if(done)break;
        struct timespec pause={0,1000000};nanosleep(&pause,NULL);
    }
    assert(!power_request(d,DESK_ACTION_DOSMODE));
    assert(last_power_action==CIUKI_POWER_REBOOT && __atomic_load_n(&power_kernel_reboots,__ATOMIC_RELAXED)==before+1);
    power_kernel_success=0;shutdown_cleanup();
    /* fx-gap61 DOS-9: the packet's GUEST flag reaches the staging, which
     * exports that namespace's drive first; a staging failure (this host
     * has no /system/dos payload) drops the image again. */
    dm_setup();
    assert(!desk_dosmode_request_guest(d,"C:\\GAMES\\KEEN\\KEEN1.EXE",0,NULL,NULL,1) && d->dosmode.guest==1);
    d->dosmode.prepared=0;dm_exports=dm_discards=0;dm_export_error=0;
    dm_stage(d);
    assert(dm_exports==1 && !dm_export_game && dm_discards==1 && !d->dosmode.prepared);
    shutdown_cleanup();
    dm_setup();
    assert(!desk_dosmode_request_guest(d,"",0,NULL,NULL,1) && !d->dosmode.guest);   /* the prompt names no path */
    d->dosmode.prepared=0;dm_exports=dm_discards=0;dm_export_error=ENOSPC;
    dm_stage(d);
    assert(dm_exports==1 && !dm_discards);   /* nothing exported, nothing to drop */
    dm_export_error=0;shutdown_cleanup();
    puts("PASS fx-gap61 CiukiDOS drive staging: GUEST flag kept, namespace exported before the startup files, image dropped when staging fails");
    puts("PASS fx-bc physical DOS shutdown: G3 veto/warning, close before session flush, descriptor preparation then orderly power, failed flush blocks restart, cancel disarms, Guest restriction, no resident VM spawn");
}

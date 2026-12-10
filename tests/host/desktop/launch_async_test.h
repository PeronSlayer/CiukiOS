/* fx-8: the desktop keeps presenting frames and taking input while a program
 * is being created. The T23 trial of image 423b803a logged
 * `[desktop] stall stage=launch ... no_frame_ms=3891 input_pending=1 wait=launch`
 * while /Programs/netsurf (13.5 MB) was spawned synchronously on the input
 * thread. The fake spawn below takes those 3891 ms unless released.
 * CIUKI_TEST_SYNC_LAUNCH=1 runs the same scenario through the synchronous
 * (pre-fx-8, gate-only) path to show the failure it reproduces.
 * Included by shell_launch_test.c (spawn seam, fake channels).
 * SPDX-License-Identifier: MIT */
static uint64_t async_wall_ms(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u; }
static void async_release(void)
{ pthread_mutex_lock(&spawn_hold_lock); spawn_released=1; pthread_cond_broadcast(&spawn_hold_changed); pthread_mutex_unlock(&spawn_hold_lock); }
static void async_arm(unsigned ms)
{ pthread_mutex_lock(&spawn_hold_lock); spawn_hold_ms=ms; spawn_released=0; spawn_entered=0; pthread_mutex_unlock(&spawn_hold_lock); }
static void async_wait_entered(void)
{
    pthread_mutex_lock(&spawn_hold_lock);
    struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=5;
    while (!spawn_entered) assert(pthread_cond_timedwait(&spawn_hold_changed,&spawn_hold_lock,&until)!=ETIMEDOUT);
    pthread_mutex_unlock(&spawn_hold_lock);
}
/* fx-uiperf round 2 (D2): the resident host's connection is not a window channel; its raw FOLDER_WINDOW is
 * validated by Files, not desk_parse (as shell_launch_test.c deskprops_send). */
static int d2_host_fd=-1;
static int d2_send(int fd, const struct ciuki_message *m, uint32_t flags)
{
    if (fd==d2_host_fd && m->length>=2 && m->data[1]==DESK_FOLDER_WINDOW) {
        assert(m->data[0]==DESK_SHELL_VERSION && m->length>=20 && !m->fd_count && fake_sent<2048);
        fake_messages[fake_sent]=*m; fake_destinations[fake_sent]=fd; fake_send_flags[fake_sent++]=flags; return 0;
    }
    return fake_ops.send(fd,m,flags);
}
/* Service turns until n launches completed; bounded, never a busy spin. */
static void async_complete(struct desktop *d, unsigned n)
{
    uint64_t until=async_wall_ms()+5000;
    unsigned done=0;
    while (done<n) {
        done+=launch_service(d);
        if (done>=n) break;
        assert(async_wall_ms()<until);
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
}
static int async_pending_slot(const struct desktop *d)
{
    int found=-1;
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].spawn_pending) { assert(found<0); found=i; }
    return found;
}
static void test_launch_async(void)
{
    static struct desktop d;
    uint8_t elf[52]={0x7f,'E','L','F',1,1,1}; elf[16]=2; elf[18]=3; elf[20]=1; elf[40]=52;
    fake_reset(); desk_init(&d,&fake_ops,1024,768); desk_shell_enable(&d);
    assert(!d.sh.gate);
    d.launch=launch_program; d.authority_fd=-1;
    d.pixels=calloc(1024*768,4); assert(d.pixels);
    assert(!desk_redraw(&d) && d.presents);
    desk_program_add(&d,"netsurf",elf,sizeof(elf));
    desk_program_add(&d,"control",elf,sizeof(elf));
    const char *sync=getenv("CIUKI_TEST_SYNC_LAUNCH");
    if (!(sync && !strcmp(sync,"1"))) { assert(!launcher_start(&d) && d.launch_async); }

    /* 1. The trial's NetSurf launch from the Programs menu. */
    async_arm(3891);
    unsigned before=netsurf_spawns;
    startup_launch(&d,"netsurf"); assert(d.action>=0);
    uint64_t started=async_wall_ms();
    int r=launch_pending(&d);
    uint64_t blocked=async_wall_ms()-started;
    if (blocked>=250) {
        fprintf(stderr,"FAIL fx-8: the desktop's input thread was blocked %llu ms in the launch "
                "(T23 423b803a: stall stage=launch no_frame_ms=3891); no frame or input in that time\n",
                (unsigned long long)blocked);
        exit(1);
    }
    assert(r==0 && d.launch_deferred && netsurf_spawns==before); assert_launch_empty(&d);
    async_wait_entered();
    assert(!pthread_equal(spawn_thread,pthread_self()));      /* the worker spawns */
    int slot=async_pending_slot(&d); assert(slot>=0);
    struct desk_client *c=&d.clients[slot];
    assert(!c->pid && c->awaiting_frame && !c->window && !strcmp(c->application,"netsurf"));
    int pending_children=0;
    for (int i=0;i<DESK_CLIENTS;i++) pending_children+=d.children[i].pending && !d.children[i].pid;
    assert(pending_children==1);
    /* AppStarting at once, and the slot's channel is not polled for 1 ms pacing. */
    d.now_ns=monotonic(); desk_cursor_update(&d); assert(d.cursor_shape==DESK_CURSOR_ARROW_BUSY);
    assert(desk_launch_wait(&d,d.now_ns)==10000000);
    /* Twenty 16 ms turns of pointer input and frames during the spawn. */
    uint64_t presents=d.presents, inputs=d.inputs;
    int32_t x=d.mouse_x;
    for (unsigned turn=0;turn<20;turn++) {
        struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=3,.value2=1,.monotonic_ns=d.now_ns};
        desk_input(&d,&motion);
        d.now_ns+=16000000ull; desk_heartbeat(&d,d.now_ns);
        assert(!launch_service(&d));
        fake_presents=0; assert(!desk_redraw(&d)); /* the fake records 64 rectangles */
        assert(d.cursor_shape==DESK_CURSOR_ARROW_BUSY);
    }
    assert(d.mouse_x==x+60 && d.presents>=presents+20 && d.inputs>=inputs+20);
    /* Keyboard: Ctrl+Esc opens the Start menu while NetSurf starts; Esc closes it. */
    input_edge(&d,0x1d,1); input_tap(&d,DU_KEY_ESC); input_edge(&d,0x1d,0);
    assert(d.menu_open && d.sh.levels==1);
    input_tap(&d,DU_KEY_ESC); assert(!d.sh.levels);
    assert(!desk_redraw(&d));
    assert(c->spawn_pending && async_wall_ms()-started<3891);
    async_release(); async_complete(&d,1);
    assert(netsurf_spawns==before+1 && !c->spawn_pending && c->pid==(uint32_t)pid_source-1);
    int bound=0;
    for (int i=0;i<DESK_CLIENTS;i++) { assert(!d.children[i].pending); bound+=d.children[i].pid==c->pid; }
    assert(bound==1);
    printf("PASS fx-8 launch: input thread returned in %llu ms; 20 frames and 20 input events, "
           "Start menu during a 3891 ms spawn; PID %u bound after completion\n",
           (unsigned long long)blocked,c->pid);

    /* 2. A failed start is reported afterwards, to the Run dialog's origin. */
    async_arm(3891); fail_spawn=1;
    char line[]="netsurf";
    started=async_wall_ms();
    assert(run_command(&d,line)==0 && async_wall_ms()-started<250);
    assert(strstr(d.notice,"Starting netsurf"));
    async_wait_entered(); slot=async_pending_slot(&d); assert(slot>=0);
    assert(!desk_redraw(&d));
    async_release(); async_complete(&d,1); fail_spawn=0;
    assert(async_pending_slot(&d)<0 && d.clients[slot].channel<0);
    assert(strstr(d.sh.message_text,"'netsurf' could not be started") && strstr(d.sh.message_text,"(8)"));
    for (int i=0;i<DESK_CLIENTS;i++) assert(!d.children[i].pending);
    puts("PASS fx-8 launch failure: Run reports ENOEXEC after the spawn, slot and channel released");

    /* 3. A program that exits before its PID is bound is not kept. */
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_MESSAGE) desk_drop_client(&d,i);
    async_arm(3891);
    assert(desk_task_launch(&d,"control",NULL)==0);
    async_wait_entered(); slot=async_pending_slot(&d); assert(slot>=0);
    uint32_t exiting=(uint32_t)pid_source;
    launch_note_exit(&d,exiting,0);               /* reaped by waitpid(-1) before completion */
    async_release(); async_complete(&d,1);
    assert(d.clients[slot].channel<0);
    for (int i=0;i<DESK_CLIENTS;i++) assert(d.children[i].pid!=exiting && !d.children[i].pending);
    puts("PASS fx-8 early exit: a child reaped before its completion is dropped, not recorded");

    /* 4. LAUNCH from a client: the TASK_RESULT is sent when the spawn completes. */
    async_arm(3891);
    int files=-1;
    for (int i=0;i<DESK_CLIENTS && files<0;i++) if (d.clients[i].channel<0 && !d.clients[i].internal) files=i;
    assert(files>=0);
    fake_channel(90); assert(desk_add_client(&d,90)==files);
    d.clients[files].pid=77; d.clients[files].program=DESK_APP_FILES; d.clients[files].hello=1; d.clients[files].version=DESK_SHELL_VERSION;
    desk_launch_origin(&d,DESK_LAUNCH_CLIENT,NULL);
    d.launch_request.client=files; d.launch_request.channel=90; d.launch_request.pid=77;
    d.launch_request.serial=5; d.launch_request.opcode=DESK_LAUNCH;
    assert(desk_task_launch(&d,"control",NULL)==0 && !d.launch_request.origin);
    async_wait_entered();
    unsigned sent=fake_sent;
    desk_flush(&d,files); assert(fake_sent==sent);              /* nothing owed yet */
    async_release(); async_complete(&d,1);
    desk_flush(&d,files); assert(fake_sent==sent+1 && fake_destinations[sent]==90);
    struct desk_packet p; assert(desk_parse(&fake_messages[sent],0,NULL,&p));
    assert(p.opcode==DESK_TASK_RESULT && desk_get32(fake_messages[sent].data+4)==5 &&
           desk_get32(fake_messages[sent].data+12)==(uint32_t)pid_source-1);
    /* A requester whose slot was reused is not answered. */
    struct desk_launch_request stale={.origin=DESK_LAUNCH_CLIENT,.client=files,.channel=90,.pid=78,.serial=6,.opcode=DESK_LAUNCH};
    sent=fake_sent; desk_launch_completed(&d,&stale,"control",123); desk_flush(&d,files); assert(fake_sent==sent);
    puts("PASS fx-8 client LAUNCH: TASK_RESULT deferred to completion, same requester only");

    /* fx-fglock review: SELFTEST is provenance, but still owes the native
     * driver's asynchronous TASK_RESULT (including console -> Terminal). */
    desk_program_add(&d,"terminal",elf,sizeof(elf));
    desk_program_add(&d,"lua",elf,sizeof(elf));
    d.clients[files].selftest=1;
    for (unsigned k=0;k<3;k++) {
        const char *name=k==1 ? "lua" : "control";
        fail_spawn=k==2; async_arm(3891);
        struct ciuki_message request;
        unsigned len=(unsigned)strlen(name);
        desk_message(&request,DESK_LAUNCH,12+len);
        desk_put32(request.data+4,100+k); desk_put32(request.data+8,len);
        memcpy(request.data+12,name,len);
        drain(&d,files); v2(&d,files,77,&request);
        assert(!queued(&d,files,DESK_TASK_RESULT,NULL));
        async_wait_entered(); slot=async_pending_slot(&d); assert(slot>=0);
        assert(d.clients[slot].launch_origin==DESK_LAUNCH_SELFTEST);
        async_release(); async_complete(&d,1);
        struct desk_packet replies[DESK_TX_MAX];
        assert(queued(&d,files,DESK_TASK_RESULT,replies)==1);
        assert(replies[0].serial==100+k && replies[0].request==DESK_LAUNCH &&
               replies[0].result==(k==2 ? -ENOEXEC : pid_source-1));
        if (k!=2) assert(d.clients[slot].launch_origin==DESK_LAUNCH_SELFTEST);
    }
    fail_spawn=0; d.clients[files].selftest=0;
    stale.origin=DESK_LAUNCH_SELFTEST;
    drain(&d,files); desk_launch_completed(&d,&stale,"control",123);
    assert(!queued(&d,files,DESK_TASK_RESULT,NULL));
    puts("PASS fx-fglock async self-test: native and Terminal completion, failed spawn and stale requester");

    /* 5. A DOS Box stuck in "Closing..." (QEMU, image 56e58374: its process
     * stayed inside the kernel's VM destroy and never answered) holds nothing
     * a launch needs: the close request waits on that window's own channel,
     * Run starts another program on the launcher worker, frames continue and
     * the window keeps its "Closing..." caption until its process ends. */
    int dos=-1;
    for (int i=0;i<DESK_CLIENTS && dos<0;i++) if (d.clients[i].channel<0 && !d.clients[i].internal) dos=i;
    assert(dos>=0);
    fake_channel(91); assert(desk_add_client(&d,91)==dos);
    d.clients[dos].pid=4242; d.clients[dos].dosbox=1;
    window(&d,dos,4242,92,"CiukiDOS"); drain(&d,dos);
    desk_request_close(&d,dos);
    assert(d.clients[dos].closing && queued(&d,dos,DESK_CLOSE_REQUEST,NULL)==1);
    async_arm(3891);
    char again[]="control"; unsigned spawned=control_spawns;
    started=async_wall_ms();
    assert(run_command(&d,again)==0 && async_wall_ms()-started<250);
    async_wait_entered(); slot=async_pending_slot(&d); assert(slot>=0 && slot!=dos);
    presents=d.presents; inputs=d.inputs;
    for (unsigned turn=0;turn<5;turn++) {
        struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=1,.value2=1,.monotonic_ns=d.now_ns};
        desk_input(&d,&motion); d.now_ns+=16000000ull; desk_heartbeat(&d,d.now_ns);
        fake_presents=0; assert(!launch_service(&d) && !desk_redraw(&d)); /* the fake records 64 rectangles */
    }
    assert(d.presents>=presents+5 && d.inputs>=inputs+5);
    async_release(); async_complete(&d,1);
    assert(control_spawns==spawned+1 && !d.clients[slot].spawn_pending && d.clients[slot].pid);
    assert(d.clients[dos].closing && d.clients[dos].window && d.clients[dos].pid==4242);
    puts("PASS stuck DOS Box: Run starts control on the launcher worker while CiukiDOS stays \"Closing...\"; "
         "frames and input continue; the close request is queued only to the DOS Box");

    /* 6. fx-uiperf round 2 (lead decision D2): the session's resident Files starts at session idle, on the launcher
     * worker, without a client slot, a window channel or a completion notice; the first folder window then opens in
     * that process. Not before the StartUp programs began, nor in a power sequence, nor within
     * DESK_FILES_PRESTART_QUIET_NS of the last input. */
    if (d.launch_async) {
        async_arm(0);
        desk_program_add(&d,"files",elf,sizeof(elf));
        uint64_t t=d.now_ns+1000000000ull; unsigned spawned=files_prestart_spawns;
        d.startup.done=0; d.last_input_ns=0;
        for (unsigned k=0;k<4;k++) { d.now_ns=t+(uint64_t)k*DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d)); }
        d.startup.done=1; d.power.state=1; t=d.now_ns;
        for (unsigned k=1;k<4;k++) { d.now_ns=t+(uint64_t)k*DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d)); }
        d.power.state=0;
        /* fx-uiperf round 3 (review finding 3): StartUp begun (startup.done) but its worker still launching entries
         * through w32srv; a launched program before its first frame; the logon dialog, the lock screen and a shell
         * gate scenario. Each holds the prestart over 4 quiet periods. */
        fixture_startup_started=1; fixture_startup_completed=0; t=d.now_ns;
        for (unsigned k=1;k<5;k++) { d.now_ns=t+(uint64_t)k*DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d)); }
        fixture_startup_completed=1;
        int starting=-1;
        for (int i=0;i<DESK_CLIENTS && starting<0;i++) if (!d.clients[i].window && !d.clients[i].pid && !d.clients[i].spawn_pending) starting=i;
        assert(starting>=0);
        struct desk_client saved=d.clients[starting];
        d.clients[starting].window=1; d.clients[starting].awaiting_frame=1; d.clients[starting].launched_ns=d.now_ns;
        t=d.now_ns;
        for (unsigned k=1;k<5;k++) { d.now_ns=t+(uint64_t)k*DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d)); }
        /* A program that never presents does not hold the host for the session. */
        assert(!files_prestart_programs_started(&d,t+DESK_FILES_PRESTART_START_NS-1));
        assert(files_prestart_programs_started(&d,t+DESK_FILES_PRESTART_START_NS));
        d.clients[starting]=saved;
        for (int gate=1;gate<=2;gate++) {   /* 1: the logon dialog (Log Off), 2: the lock screen */
            d.sh.user_gate=gate; t=d.now_ns;
            for (unsigned k=1;k<5;k++) { d.now_ns=t+(uint64_t)k*DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d)); }
        }
        d.sh.user_gate=0; d.sh.gate=1; t=d.now_ns;
        for (unsigned k=1;k<5;k++) { d.now_ns=t+(uint64_t)k*DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d)); }
        d.sh.gate=0;
        assert(files_prestart_spawns==spawned);
        t=d.now_ns+1;
        d.now_ns=t; assert(!files_host_prestart(&d));                                   /* the quiet period begins */
        d.now_ns=t+DESK_FILES_PRESTART_QUIET_NS/2; d.last_input_ns=d.now_ns;           /* input restarts it */
        d.now_ns=t+DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d));
        d.now_ns=d.last_input_ns+DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d));
        d.now_ns+=DESK_FILES_PRESTART_QUIET_NS-1; assert(!files_host_prestart(&d));
        assert(!d.files_host_on && files_prestart_spawns==spawned);
        d.now_ns+=1; unsigned sent=fake_sent;
        assert(files_host_prestart(&d)==1 && d.files_host_on && !d.files_host_pid && async_pending_slot(&d)<0);
        assert(!files_host_prestart(&d));                                              /* one resident process */
        async_complete(&d,1);
        assert(files_prestart_spawns==spawned+1 && d.files_host_pid && async_pending_slot(&d)<0);
        for (int i=0;i<DESK_CLIENTS;i++) assert(d.clients[i].pid!=d.files_host_pid);   /* no client slot, no notice */
        for (unsigned k=sent;k<fake_sent;k++) assert(fake_messages[k].data[1]!=DESK_TASK_RESULT);
        int host=-1;
        for (int j=0;j<DESK_CLIENTS;j++) if (d.children[j].pid==d.files_host_pid) host=j;
        assert(host>=0);
        /* The first folder window: routed to the running process, no spawn. */
        d2_host_fd=d.files_host_fd; d.ops.send=d2_send;
        unsigned routed=0; sent=fake_sent;
        assert(desk_task_launch(&d,"files","Computer")==(int)d.files_host_pid && files_prestart_spawns==spawned+1);
        for (unsigned k=sent;k<fake_sent;k++) routed+=fake_destinations[k]==d.files_host_fd && fake_messages[k].data[1]==DESK_FOLDER_WINDOW;
        assert(routed==1);
        desk_files_host_close(&d); d.children[host].pid=0; d.ops.send=fake_ops.send; d2_host_fd=-1;
        /* fx-uiperf round 3: DESK_FILES_PRESTARTS attempts a session. Spent, the host is not started again however
         * long the desktop stays idle; a Log Off (this process stays, at the logon dialog) gives the next session
         * its attempts, and the prestart waits for that logon to end. */
        assert(files_prestarts==1 && !d.files_host_on);
        files_prestarts=DESK_FILES_PRESTARTS; d.last_input_ns=0; t=d.now_ns+DESK_FILES_PRESTART_RETRY_NS;
        for (unsigned k=0;k<5;k++) { d.now_ns=t+(uint64_t)k*DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d)); }
        int focus=d.focus;
        user_logoff(&d);
        assert(!files_prestarts && !files_prestart_ns && d.sh.user_gate==1);
        t=d.now_ns;
        for (unsigned k=1;k<5;k++) { d.now_ns=t+(uint64_t)k*DESK_FILES_PRESTART_QUIET_NS; assert(!files_host_prestart(&d)); }
        d.sh.user_gate=0; d.sh.user_want=0; d.sh.user_pending=0; desk_focus(&d,focus);   /* the next user logged on */
        d.now_ns+=1; assert(!files_host_prestart(&d));
        d.now_ns+=DESK_FILES_PRESTART_QUIET_NS;
        assert(files_host_prestart(&d)==1 && files_prestarts==1);
        async_complete(&d,1);
        assert(files_prestart_spawns==spawned+2 && d.files_host_pid);
        host=-1;
        for (int j=0;j<DESK_CLIENTS;j++) if (d.children[j].pid==d.files_host_pid) host=j;
        assert(host>=0);
        desk_files_host_close(&d); d.children[host].pid=0;
        fixture_startup_started=fixture_startup_completed=0;
        puts("PASS fx-uiperf D2: the resident Files starts at session idle (after StartUp, outside a power sequence, "
             "3 s without input) on the launcher worker, without a window channel, client slot or notice; "
             "the first folder window opens in that process");
        puts("PASS fx-uiperf round 3 D2 gate: not while StartUp launches, a program awaits its first frame (30 s "
             "bound), at the logon dialog, the lock screen or a gate scenario; 3 attempts a session, reset at Log Off");
    }

    async_arm(0);
    desk_menu_close(&d); desk_render_release(&d); drop_all(&d); fake_reset();
    free(d.pixels); free(d.sh.wall);
}

/* fx-dosmode (DOS-9, SD-1): Restart in MS-DOS mode and the per-program
 * MS-DOS mode through the production G3 end-of-session, power sequence and
 * LOGON-session lock seams (docs/design/dos-program-properties.md "MS-DOS
 * mode"). Included by the desktop launcher harness after end_session_test.h.
 * SPDX-License-Identifier: MIT */
static unsigned dm_spawns, dm_locks, dm_hello=1;
static int dm_lock_result, dm_spawn_error;
static char dm_args[6][128];
static uint32_t dm_pid;
/* The desktop's launcher, as launch_bind does: a client slot of the DOS Box
 * and the child. dm_hello 0 models a DOS Box that never connected. */
static int dm_launch(struct desktop *d, const struct desk_program *program)
{
    assert(!strcmp(program->name,"dosbox"));
    dm_spawns++;
    for (unsigned k=0; k<6; k++) snprintf(dm_args[k],sizeof(dm_args[k]),"%s",d->launch_argv[k] ? d->launch_argv[k] : "");
    if (dm_spawn_error) { errno=dm_spawn_error; return -1; }
    int i=0;
    while (i<DESK_CLIENTS && (d->clients[i].channel>=0 || d->clients[i].internal)) i++;
    assert(i<DESK_CLIENTS);
    fake_channel(40+i); assert(desk_add_client(d,40+i)==i);
    d->clients[i].dosbox=1;
    dm_pid=500+dm_spawns;
    if (dm_hello) {
        struct ciuki_message m; desk_message(&m,DESK_HELLO,4); m.data[0]=2; m.sender_pid=dm_pid; desk_receive(d,i,&m);
    }
    int j=0; while (j<DESK_CLIENTS && d->children[j].pid) j++;
    assert(j<DESK_CLIENTS); d->children[j].pid=dm_pid;
    return (int)dm_pid;
}
static int dm_session_lock(struct desktop *d) { (void)d; dm_locks++; return dm_lock_result; }
static void dm_setup(void)
{
    struct desktop *d=&shutdown_desktop;
    es_setup();
    strcpy(d->programs[0].name,"dosbox"); strcpy(d->programs[0].path,"/Programs/dosbox"); d->program_count=1;
    d->launch=dm_launch; d->logoff=es_logoff; es_logoffs=0;
    d->logon_session=1; d->session_lock=dm_session_lock;
    dm_spawns=dm_locks=0; dm_lock_result=0; dm_spawn_error=0; dm_hello=1; memset(dm_args,0,sizeof(dm_args));
    d->startup.done=1;   /* the Startup programs ran at logon */
}
static void dm_request(int i, uint32_t pid, uint32_t flags, const char *command)
{
    unsigned n=(unsigned)strlen(command);
    struct ciuki_message m; desk_message(&m,DESK_DOS_MODE,16+n);
    m.data[0]=2; m.sender_pid=pid;
    desk_put32(m.data+4,7); desk_put32(m.data+8,flags); desk_put32(m.data+12,n); memcpy(m.data+16,command,n);
    desk_receive(&shutdown_desktop,i,&m);
}
static int32_t dm_result(int i)
{ struct desk_packet p=es_last(i,DESK_TASK_RESULT); assert(p.request==DESK_DOS_MODE && p.serial==7); return p.result; }
static int dm_message_open(const char *title)
{
    const struct desktop *d=&shutdown_desktop;
    for (int i=0; i<DESK_CLIENTS; i++) if (d->clients[i].window && d->clients[i].internal==DESK_INTERNAL_MESSAGE)
        return !title || !strcmp(d->sh.message_title,title);
    return 0;
}
static void test_dos_mode_session(void)
{
    struct desktop *d=&shutdown_desktop;
    /* 1. Shut Down lists "Restart in CiukiDOS mode" (C); every program is
     * asked as at Restart; a veto keeps the session and starts nothing. */
    dm_setup();
    int a=shutdown_client(401,"CiukNote",1,2); es_register(a,401);
    assert(desk_dosmode_available(d));
    assert(desk_internal_open(d,DESK_INTERNAL_SHUTDOWN)>=0);
    int dialog=d->focus; assert(d->clients[dialog].internal==DESK_INTERNAL_SHUTDOWN && d->sh.shutdown_sel==SD_SHUTDOWN);
    shutdown_key(DU_KEY_DOWN); shutdown_key(DU_KEY_DOWN); assert(d->sh.shutdown_sel==SD_DOSMODE);
    shutdown_key(DU_KEY_DOWN); assert(d->sh.shutdown_sel==SD_DOSMODE);   /* the last choice */
    shutdown_key(0x13); assert(d->sh.shutdown_sel==SD_RESTART);
    shutdown_key(0x2e); assert(d->sh.shutdown_sel==SD_DOSMODE);           /* C */
    shutdown_key(DU_KEY_ENTER);
    assert(d->dosmode.state==DESK_DOSMODE_PENDING && d->sh.want_power==DESK_ACTION_DOSMODE && !d->dosmode.command[0]);
    shell_service(d);
    assert(d->session.state==DESK_SESSION_QUERY && d->session.action==DESK_ACTION_DOSMODE);
    assert(es_last(a,DESK_QUERY_END_SESSION).flags==0);                  /* WM_QUERYENDSESSION lParam 0, as Restart */
    es_answer(a,401,DESK_SESSION_VETO);
    assert(!d->session.state && !d->power.state && d->dosmode.state==DESK_DOSMODE_IDLE && !dm_spawns);
    { int s[]={a}; assert(es_intact(s,1)); }
    shutdown_at(3000000000ull); assert(!dm_spawns && !d->dosmode.state);
    shutdown_cleanup();
    puts("PASS fx-dosmode Shut Down: Restart in CiukiDOS mode listed (arrows, C), programs asked with lParam 0, a veto keeps everything");

    /* 2. Agreed: the Win32 programs get EWX_REBOOT, every program closes as
     * at Log Off, then one exclusive DOS Box: no power call, no log off. */
    dm_setup();
    a=shutdown_client(402,"CiukNote",1,2); es_register(a,402);
    d->w32_session=es_w32; es_w32_next.state=DESK_W32_HELD;
    assert(!desk_dosmode_request(d,"",0) && d->dosmode.state==DESK_DOSMODE_PENDING);
    assert(desk_dosmode_request(d,"",0)==-EBUSY);                         /* one at a time */
    shell_service(d);
    assert(d->session.count==2 && d->session.parts[1].kind==DESK_PART_WIN32);
    es_answer(a,402,DESK_SESSION_AGREE);
    for (uint64_t t=1100000000ull; t<3000000000ull && d->session.state; t+=50000000ull) shutdown_at(t);
    assert(es_w32_flags==(DESK_EWX_REBOOT|DESK_W32_SESSION_HOLD) && es_w32_calls[DESK_W32_SESSION_COMMIT]==1);
    assert(d->power.state==DESK_POWER_CLOSING && d->power.action==DESK_ACTION_DOSMODE && strstr(d->power.text,"CiukiDOS mode"));
    assert(es_last(a,DESK_END_SESSION).focused==1);
    assert(desk_task_launch(d,"dosbox",NULL)==-EBUSY);                  /* nothing starts while it closes */
    d->session_flush=es_flush;es_flush_calls=0;es_flush_error=-EIO;
    shutdown_reap(402,0); shutdown_at(5000000000ull);
    assert(es_flush_calls==1 && !dm_spawns && !shutdown_calls &&
           d->power.state==DESK_POWER_RETRY);
    es_flush_error=0;shutdown_at(d->power.next_try);
    assert(es_flush_calls==2);
    assert(!d->power.state && dm_spawns==1 && d->dosmode.state==DESK_DOSMODE_ACTIVE && d->dosmode.client);
    assert(!strcmp(dm_args[0],"--dos-mode") && !strcmp(dm_args[1],"--name=CiukiDOS Mode") && !dm_args[2][0]);
    assert(!shutdown_calls && !shutdown_prepares && !es_logoffs && !dm_locks);
    /* While it runs nothing else starts (Start menu, Run, Startup, AutoPlay, Task Scheduler). */
    assert(desk_task_launch(d,"dosbox",NULL)==-EBUSY);
    { const char *args[]={"x"}; assert(desk_task_launch_args(d,"dosbox",args,1)==-EBUSY); }
    assert(desk_dosmode_request(d,"",0)==-EBUSY && dm_spawns==1);
    shutdown_at(9000000000ull); assert(d->dosmode.state==DESK_DOSMODE_ACTIVE);
    /* EXIT: the DOS Box ends; CiukiOS returns as Windows 98 restarted:
     * the owner's logon (LOGON lock) and the Startup programs again. */
    shutdown_reap(dm_pid,1); shutdown_at(9250000000ull);
    assert(d->dosmode.state==DESK_DOSMODE_IDLE && dm_locks==1 && !d->startup.done && !dm_message_open(NULL));
    assert(desk_task_launch(d,"dosbox",NULL)>0 && dm_spawns==2);         /* launches work again */
    shutdown_cleanup();
    puts("PASS fx-dosmode Restart in CiukiDOS mode: Win32 EWX_REBOOT, programs closed as at Log Off, one exclusive DOS Box, launches refused, EXIT returns through the LOGON lock and Startup");

    /* 3. A program set to MS-DOS mode: only a desktop-launched DOS Box may
     * ask; "Warn before entering MS-DOS mode": No starts nothing, Yes asks
     * every program and runs that program's session. */
    dm_setup();
    int box=shutdown_client(411,"DOOM",1,2); d->clients[box].dosbox=1;
    int files=shutdown_client(412,"Files",1,2); es_register(files,412);
    dm_request(files,412,DESK_DOS_MODE_WARN,"\\DOOM\\DOOM.EXE");
    assert(dm_result(files)==-EPERM && !d->dosmode.state);
    dm_request(box,411,DESK_DOS_MODE_WARN,"\\DOOM\\DOOM.EXE & DEL C:\\X");
    assert(dm_result(box)==-EINVAL && !d->dosmode.state);
    dm_request(box,411,DESK_DOS_MODE_WARN,"\\DOOM\\DOOM.EXE -config CIUKI.CFG");
    assert(!dm_result(box) && d->dosmode.state==DESK_DOSMODE_CONFIRM && d->sh.confirm==SH_CONFIRM_DOSMODE && dm_message_open("CiukiDOS Mode"));
    assert(strstr(d->sh.message_text,"All other programs will close"));
    shutdown_key(0x31);                                                   /* N */
    assert(!d->dosmode.state && !d->sh.want_power && !d->session.state && !dm_message_open(NULL));
    shutdown_at(2000000000ull); assert(!d->dosmode.state);
    dm_request(box,411,DESK_DOS_MODE_WARN,"\\DOOM\\DOOM.EXE -config CIUKI.CFG");
    assert(d->dosmode.state==DESK_DOSMODE_CONFIRM);
    shutdown_key(DU_KEY_ENTER);                                           /* Yes, the default */
    assert(d->dosmode.state==DESK_DOSMODE_PENDING && d->sh.want_power==DESK_ACTION_DOSMODE);
    shell_service(d);
    assert(d->session.state==DESK_SESSION_QUERY && es_count(files,DESK_QUERY_END_SESSION)==1);
    es_answer(files,412,DESK_SESSION_AGREE);
    assert(d->power.state==DESK_POWER_CLOSING);
    shutdown_reap(411,0); shutdown_reap(412,0); shutdown_at(5000000000ull);
    assert(dm_spawns==1 && d->dosmode.state==DESK_DOSMODE_ACTIVE);
    assert(!strcmp(dm_args[0],"--dos-mode") && !strcmp(dm_args[1],"--name=CiukiDOS Mode") && !strcmp(dm_args[2],"\\DOOM\\DOOM.EXE -config CIUKI.CFG"));
    /* The program's return ends it; a password-less owner gets no guidance. */
    dm_lock_result=LGN_STATUS_NO_PASSWORD;
    shutdown_reap(dm_pid,1); shutdown_at(5250000000ull);
    assert(!d->dosmode.state && dm_locks==1 && !dm_message_open(NULL));
    shutdown_cleanup();
    puts("PASS fx-dosmode program: desktop-launched DOS Box only (EPERM), command rules (EINVAL), warning No/Yes, programs asked, the program's session, its return without set-password guidance");

    /* 4. A session that cannot start (spawn error, or a DOS Box that never
     * connected) returns at once and says so; a locked return that fails is
     * reported, not hidden. */
    dm_setup(); dm_spawn_error=ENOEXEC;
    assert(!desk_dosmode_request(d,"",0)); shell_service(d); shutdown_at(2000000000ull); shutdown_at(2250000000ull);
    assert(dm_spawns==1 && !d->dosmode.state && dm_locks==1 && dm_message_open("CiukiDOS Mode"));
    shutdown_cleanup();
    dm_setup(); dm_hello=0; dm_lock_result=-EIO;
    assert(!desk_dosmode_request(d,"",0)); shell_service(d); shutdown_at(2000000000ull);
    assert(d->dosmode.state==DESK_DOSMODE_ACTIVE && d->dosmode.client);
    desk_drop_client(d,d->dosmode.client-1); shutdown_at(2250000000ull);
    assert(!d->dosmode.state && dm_locks==1);
    shutdown_cleanup();
    puts("PASS fx-dosmode failures: spawn error and a DOS Box that never connected return to the desktop with a message");

    /* 5. Security: Guest (Windows 98's "Disable single-mode MS-DOS
     * applications" policy) gets neither choice; Cancel in the closing
     * dialog keeps the desktop; the interim G32 desktop locks when asked. */
    dm_setup(); d->dosmode_restricted=1;
    box=shutdown_client(421,"DOOM",1,2); d->clients[box].dosbox=1;
    assert(!desk_dosmode_available(d));
    assert(desk_internal_open(d,DESK_INTERNAL_SHUTDOWN)>=0);
    shutdown_key(0x32); assert(d->sh.shutdown_sel==SD_SHUTDOWN);
    shutdown_key(DU_KEY_DOWN); shutdown_key(DU_KEY_DOWN); assert(d->sh.shutdown_sel==SD_RESTART);
    d->sh.shutdown_sel=SD_DOSMODE; shutdown_key(DU_KEY_ENTER);           /* a stale choice does nothing */
    assert(!d->sh.want_power && !d->dosmode.state);
    assert(desk_dosmode_request(d,"",0)==-EACCES && dm_message_open("Restrictions") && strstr(d->sh.message_text,"restrictions in effect"));
    dm_request(box,421,0,"\\DOOM\\DOOM.EXE"); assert(dm_result(box)==-EACCES && !d->dosmode.state);
    shutdown_cleanup();
    dm_setup();
    a=shutdown_client(431,"CiukNote",1,2);
    assert(!desk_dosmode_request(d,"",0)); shell_service(d);
    assert(d->power.state==DESK_POWER_CLOSING);
    desk_power_cancel(d); assert(!d->power.state && !d->dosmode.state);
    shutdown_at(1500000000ull); assert(!dm_spawns && d->clients[a].window);
    shutdown_cleanup();
    dm_setup(); d->logon_session=0; d->sh.users.flags|=USERS_LOCK; snprintf(d->sh.profile.name,sizeof(d->sh.profile.name),"Ciuki");
    assert(!desk_dosmode_request(d,"",0)); shell_service(d); shutdown_at(2000000000ull);
    assert(d->dosmode.state==DESK_DOSMODE_ACTIVE);
    shutdown_reap(dm_pid,1); shutdown_at(2250000000ull);
    assert(!d->dosmode.state && d->sh.user_gate==2 && !dm_locks);
    d->sh.user_gate=0; shutdown_cleanup();
    puts("PASS fx-dosmode security: Guest refused (no choice, restriction message, DOS Box EACCES), Cancel keeps the desktop, interim desktop lock gate");

    /* 6. Shut Down chosen during MS-DOS mode (LOGON's security menu): the
     * DOS Box is asked and closed like any program; nothing "returns". */
    dm_setup();
    assert(!desk_dosmode_request(d,"",0)); shell_service(d); shutdown_at(2000000000ull);
    assert(d->dosmode.state==DESK_DOSMODE_ACTIVE);
    desk_session_action(d,LGN_ACT_SHUTDOWN); shell_service(d);
    assert(d->power.state==DESK_POWER_CLOSING && d->power.action==2);
    shutdown_reap(dm_pid,1); shutdown_at(2250000000ull);
    assert(!d->dosmode.state && !dm_locks && d->startup.done && shutdown_calls==1);
    shutdown_cleanup();
    puts("PASS fx-dosmode end of session: Shut Down during MS-DOS mode closes its DOS Box, no lock or Startup, the power call follows");
}

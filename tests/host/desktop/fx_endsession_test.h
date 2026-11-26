/* fx-endsession: Shut Down, Restart and Log Off with running Win32 programs,
 * the Windows 98 rules (docs/validation/fx-endsession.md):
 *  - one FALSE to WM_QUERYENDSESSION cancels the session, at once, and the
 *    record names the window that refused (hidden top-level windows are
 *    asked too: the broker's turn is not limited to desktop windows);
 *  - a window that is not fetched or cannot be reached is never an answer:
 *    after the HungAppTimeout it is "not responding" and the End Task dialog
 *    asks the user;
 *  - an unattended session (the system's own end of session) ends such a
 *    program without a dialog, and bounds a program's own question by
 *    WaitToKillAppTimeout.
 * Evidence modelled: build/codex/evidence/inno5-shutdown (image e7c7f2c2),
 * Compil32.exe pid 15, main form hwnd 0x49, hidden TApplication 0x45.
 * Included by the production desktop launcher harness after
 * hang_close_test.h. SPDX-License-Identifier: MIT */
static int fxe_saved=-1, fxe_pipe[2]={-1,-1};
static char fxe_log[16384];
static void fxe_capture(void)
{
    fflush(stderr);
    assert(!pipe(fxe_pipe)); fxe_saved=dup(STDERR_FILENO); assert(fxe_saved>=0);
    assert(fcntl(fxe_pipe[0],F_SETFL,O_NONBLOCK)==0);
    assert(dup2(fxe_pipe[1],STDERR_FILENO)>=0); close(fxe_pipe[1]);
}
static const char *fxe_captured(void)
{
    fflush(stderr);
    assert(dup2(fxe_saved,STDERR_FILENO)>=0); close(fxe_saved); fxe_saved=-1;
    size_t used=0; ssize_t n;
    while (used<sizeof(fxe_log)-1 && (n=read(fxe_pipe[0],fxe_log+used,sizeof(fxe_log)-1-used))>0) used+=(size_t)n;
    close(fxe_pipe[0]); fxe_log[used]=0;
    return fxe_log;
}
static unsigned fxe_lines(const char *log, const char *needle)
{
    unsigned n=0;
    for (const char *p=log; (p=strstr(p,needle)); p+=strlen(needle)) n++;
    return n;
}
static void test_fx_endsession(void)
{
    struct desktop *d=&shutdown_desktop;

    /* 1. The evidence. The native Welcome window is topmost and agrees; the
     * Win32 turn follows. The first STATUS shows the main form in turn, not
     * yet fetched (the record `delivered=0` of the evidence: a snapshot, not
     * a failed delivery); the form's FALSE then cancels the session at once,
     * while WM_ENDSESSION(FALSE) is still in delivery. The refusal is on the
     * record with the window, nothing is ended, no dialog opens. Before:
     * the refusal reached the desktop only after every WM_ENDSESSION(FALSE)
     * had been answered, and nothing named the window. */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0;
    int compil=es_v3_window(15,"Untitled - Inno Setup Compiler 5.2.3");
    d->clients[compil].v3_win32_hwnd=0x49;
    int welcome=shutdown_client(10,"Welcome",1,2); es_register(welcome,10);
    fxe_capture();
    desk_session_begin(d,2);
    assert(d->session.count==2 && d->session.parts[0].kind==DESK_PART_WINDOW && d->session.parts[1].kind==DESK_PART_WIN32);
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,15,0x49,0};
    es_answer(welcome,10,DESK_SESSION_AGREE);
    assert(es_w32_calls[DESK_W32_SESSION_BEGIN]==1 && d->session.state && d->session.w32_pid==15 && d->session.w32_hwnd==0x49);
    es_w32_next.delivered=DESK_W32_FETCHED; es_v3_pong(compil); shutdown_at(1100000000ull);
    assert(d->session.state && d->session.w32_delivered);
    es_w32_next=(struct desk_w32_status){DESK_W32_REFUSING,15,0x49,0};
    es_v3_pong(compil); shutdown_at(1200000000ull);
    const char *log=fxe_captured();
    assert(!d->session.state && !d->power.state && !d->end_task.kind && !hc_terms && !shutdown_calls);
    assert(es_last(welcome,DESK_END_SESSION).focused==0);              /* WM_ENDSESSION(FALSE) to the native program that agreed */
    assert(!es_w32_calls[DESK_W32_SESSION_COMMIT]);
    assert(strstr(log,"[desktop] end-session win32 turn pid=15 hwnd=00000049 delivered=0\n"));
    assert(strstr(log,"[desktop] end-session win32 fetched pid=15 hwnd=00000049 after_ms=100\n"));
    assert(strstr(log,"[desktop] end-session win32 refused pid=15 hwnd=00000049 turn_pid=15 turn_hwnd=00000049 fetched=1 after_ms=200\n"));
    assert(strstr(log,"[desktop] end-session cancelled action=2 at=1 of=2\n"));
    assert(strstr(log,"refused pid=15")<strstr(log,"cancelled action=2"));
    assert(d->clients[compil].window && d->clients[welcome].window);   /* everything keeps running */
    desk_drop_client(d,(int)d->clients[compil].v3_peer-1);
    shutdown_cleanup();
    puts("PASS fx-endsession refusal: turn first seen unfetched, fetched, then the FALSE cancels at once (WM_ENDSESSION(FALSE) still in delivery); the record names pid and hwnd; nothing ended");

    /* 2. A hidden window refuses (a Delphi TApplication answers for the
     * program): the window in turn is not one of the desktop's windows; the
     * session is cancelled just the same and the notice still names the
     * program by a window of its process. */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0;
    compil=es_v3_window(15,"Untitled - Inno Setup Compiler 5.2.3"); d->clients[compil].v3_win32_hwnd=0x49;
    fxe_capture();
    desk_session_begin(d,1);
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,15,0x45,DESK_W32_FETCHED};   /* the hidden TApplication window */
    es_v3_pong(compil); shutdown_at(1020000000ull);
    assert(d->session.state && d->session.w32_hwnd==0x45);
    es_w32_next=(struct desk_w32_status){DESK_W32_VETOED,15,0x45,0};
    es_v3_pong(compil); shutdown_at(1040000000ull);
    log=fxe_captured();
    assert(!d->session.state && !d->power.state && !hc_terms && !d->end_task.kind);
    assert(strstr(log,"[desktop] end-session win32 turn pid=15 hwnd=00000045 delivered=1\n"));
    assert(strstr(log,"[desktop] end-session win32 refused pid=15 hwnd=00000045 "));
    desk_drop_client(d,(int)d->clients[compil].v3_peer-1);
    shutdown_cleanup();
    puts("PASS fx-endsession hidden window: the FALSE of a hidden top-level window cancels and is named");

    /* 3. Undeliverable is never a veto. The window in turn cannot be reached
     * (its thread cannot be notified) for a whole minute: the session is
     * never cancelled by it; after the 5 s HungAppTimeout it is "not
     * responding" and the End Task dialog asks the user, who is waited for.
     * End Task ends the process and the shutdown goes on. */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0;
    int stuck=es_v3_window(20,"Setup");
    d->clients[stuck].v3_win32_hwnd=0x70;
    fxe_capture();
    desk_session_begin(d,2);
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,20,0x71,DESK_W32_UNREACHABLE};   /* a hidden window of pid 20, unreachable */
    for (uint64_t t=1020000000ull; t<=5900000000ull; t+=20000000ull) { es_v3_pong(stuck); shutdown_at(t); }
    assert(d->session.state && !d->end_task.kind && !hc_terms);
    es_v3_pong(stuck); shutdown_at(6020000000ull);
    assert(d->end_task.kind==DESK_HANG_NOT_RESPONDING && d->end_task.session && d->end_task.pid==20 && !strcmp(d->end_task.name,"Setup"));
    for (uint64_t t=6250000000ull; t<=61000000000ull; t+=250000000ull) { es_v3_pong(stuck); shutdown_at(t); }
    log=fxe_captured();
    assert(d->session.state && d->end_task.kind==DESK_HANG_NOT_RESPONDING && !hc_terms && !es_w32_calls[DESK_W32_SESSION_CANCEL]);
    assert(fxe_lines(log,"[desktop] end-session win32 unreachable pid=20 hwnd=00000071: not responding after 5000 ms\n")==1);
    assert(!strstr(log,"end-session cancelled") && !strstr(log,"end-session win32 refused"));
    desk_end_task_choice(d,1);
    assert(hc_terms==1 && hc_killed(20,SIGKILL)==1 && d->session.state);
    es_w32_next=(struct desk_w32_status){DESK_W32_HELD,0,0,0}; shutdown_at(61100000000ull);
    assert(!d->session.state && es_w32_calls[DESK_W32_SESSION_COMMIT]==1 && d->power.state && d->power.action==2);
    desk_power_cancel(d);
    desk_drop_client(d,(int)d->clients[stuck].v3_peer-1);
    shutdown_cleanup();
    puts("PASS fx-endsession undeliverable: an unreachable window is never a veto; Not Responding at 5 s, the dialog waits a minute for the user, End Task ends it and the shutdown goes on");

    /* 4. Unattended (the system's own end of session, SIGTERM from the
     * kernel's power stage: desktop.c system_end_service): nobody can answer
     * End Task. The window that is not responding is ended without a dialog
     * at the HungAppTimeout and the session goes on. */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0;
    stuck=es_v3_window(21,"Setup"); d->clients[stuck].v3_win32_hwnd=0x80;
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,21,0x80,0};
    d->sh.want_power=3; d->sh.want_power_unattended=1;
    fxe_capture();
    shell_service(d);
    assert(d->session.state && d->session.action==3 && d->session.unattended && !d->session.force && !d->sh.want_power_unattended);
    for (uint64_t t=1020000000ull; t<=5900000000ull; t+=20000000ull) { es_v3_pong(stuck); shutdown_at(t); }
    assert(d->session.state && !d->end_task.kind && !hc_terms);
    es_v3_pong(stuck); shutdown_at(6020000000ull);
    assert(!d->end_task.kind && hc_terms==1 && hc_killed(21,SIGKILL)==1 && d->session.state);
    es_w32_next=(struct desk_w32_status){DESK_W32_HELD,0,0,0}; shutdown_at(6040000000ull);
    log=fxe_captured();
    assert(!d->session.state && es_w32_calls[DESK_W32_SESSION_COMMIT]==1 && !es_w32_calls[DESK_W32_SESSION_CANCEL] && d->power.state);
    assert(strstr(log,"[desktop] end-session unattended: pid=21 not responding, ended\n") && !strstr(log,"end task dialog kind="));
    desk_power_cancel(d);
    desk_drop_client(d,(int)d->clients[stuck].v3_peer-1);
    shutdown_cleanup();
    /* A user's own Shut Down is attended: want_power_unattended is not set by it. */
    es_setup(); d->w32_session=es_w32; d->sh.want_power=2;
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,22,0x90,0};
    shell_service(d);
    assert(d->session.state && !d->session.unattended);
    desk_session_cancel(d);
    shutdown_cleanup();
    puts("PASS fx-endsession unattended: a window not responding is ended at 5 s without a dialog, COMMIT and the closing sequence follow; the user's own Shut Down stays attended");

    /* 5. Unattended, a program's own question: a Win32 prompt opened after
     * the query (waited for without a deadline when a user is there, case 8
     * of hang_close_test.h) is bounded by WaitToKillAppTimeout; so is a
     * native program that answered ASKING, and the DOS warning is answered
     * Yes for the absent user (the power stage ends the VM). */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0;
    int asking=es_v3_window(23,"Editor"); d->clients[asking].v3_win32_hwnd=0xa0;
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,23,0xa0,DESK_W32_FETCHED};
    desk_session_begin(d,3); d->session.unattended=1;
    int save=es_v3_owned(asking,1,DESK_V3_OVERLAPPED|DESK_V3_MODAL,"Save changes?"); assert(save>=0);
    for (uint64_t t=1250000000ull; t<=20900000000ull; t+=250000000ull) { es_v3_pong(asking); es_v3_pong(save); shutdown_at(t); }
    assert(d->session.state && !hc_terms && !d->end_task.kind);
    es_v3_pong(asking); es_v3_pong(save); shutdown_at(21100000000ull);
    assert(hc_terms==1 && hc_killed(23,SIGKILL)==1 && !d->end_task.kind && d->session.state);
    desk_session_cancel(d);
    desk_drop_client(d,(int)d->clients[asking].v3_peer-1);
    shutdown_cleanup();
    es_setup(); d->terminate=hc_terminate; hc_terms=0;
    int note=shutdown_client(24,"CiukNote",1,2); es_register(note,24);
    desk_session_begin(d,3); d->session.unattended=1;
    es_answer(note,24,DESK_SESSION_ASKING);
    { int s[]={note}; uint32_t p[]={24,0}; es_run(1250000000ull,20750000000ull,s,p); }
    assert(d->session.state && !hc_terms);
    es_pong(note,24); shutdown_at(21000000000ull);
    assert(hc_terms==1 && hc_killed(24,SIGKILL)==1 && !d->end_task.kind);
    shutdown_cleanup();
    es_setup(); d->terminate=hc_terminate; hc_terms=0;
    int dos=shutdown_client(25,"DOOM",1,2); es_register(dos,25);
    desk_session_begin(d,3); d->session.unattended=1;
    es_answer(dos,25,DESK_SESSION_DOS_ACTIVE);
    assert(d->end_task.kind==DESK_HANG_DOS && d->end_task.session);
    { int s[]={dos}; uint32_t p[]={25,0}; es_run(1250000000ull,20750000000ull,s,p); }
    assert(d->session.state && d->end_task.kind==DESK_HANG_DOS && !hc_terms);
    es_pong(dos,25); shutdown_at(21000000000ull);
    assert(!d->end_task.kind && !d->session.state && d->power.state && !hc_killed(25,SIGKILL));
    assert(es_last(dos,DESK_END_SESSION).focused==1);   /* the DOS window is told the session ends */
    desk_power_cancel(d);
    shutdown_cleanup();
    puts("PASS fx-endsession unattended questions: a Win32 prompt and a native ASKING are bounded by 20 s, the DOS warning is answered Yes at 20 s");

    /* 6. Attended sessions keep the Windows 98 rules unchanged: the DOS
     * warning and a program's own prompt wait for the user without a
     * deadline (end_session_test.h cases 1 and 4, hang_close_test.h case 8
     * assert it for 60 s, 30 s and 44 s); here the same clocks as case 5
     * with a user present. */
    es_setup(); d->terminate=hc_terminate; hc_terms=0;
    dos=shutdown_client(26,"DOOM",1,2); es_register(dos,26);
    desk_session_begin(d,3);
    es_answer(dos,26,DESK_SESSION_DOS_ACTIVE);
    { int s[]={dos}; uint32_t p[]={26,0}; es_run(1250000000ull,61000000000ull,s,p); }
    assert(d->session.state && d->end_task.kind==DESK_HANG_DOS && !hc_terms && !d->power.state);
    desk_end_task_choice(d,0);
    assert(!d->session.state && d->clients[dos].window);
    shutdown_cleanup();
    puts("PASS fx-endsession attended: the DOS warning still waits for the user (60 s), No cancels");

    /* Round 2: HKCU\Control Panel\Desktop AutoEndTasks, HungAppTimeout and
     * WaitToKillAppTimeout (struct desk_endtask, read by desktop.c
     * endtask_registry.inc; tests/host/desktop/endtask_registry_test.c has
     * the reader and the job). Here the user's values are in place: 2000 ms
     * and 8000 ms in place of the 5000 and 20000 defaults. */
    const struct desk_endtask automatic={.set=1,.auto_end=1,.hung_ns=2000000000ull,.wait_to_kill_ns=8000000000ull};
    const struct desk_endtask asked={.set=1,.auto_end=0,.hung_ns=2000000000ull,.wait_to_kill_ns=8000000000ull};

    /* 7. AutoEndTasks = 1, the user's own Shut Down: "End Task [is]
     * automatically selected; the dialog box is not displayed" (KB Q123058).
     * A window not fetched at the HungAppTimeout (2 s here, not 5) is ended
     * and the shutdown goes on. */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0; d->endtask=automatic;
    stuck=es_v3_window(30,"Setup"); d->clients[stuck].v3_win32_hwnd=0xb0;
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,30,0xb0,0};
    fxe_capture();
    desk_session_begin(d,2);
    assert(d->session.state && !d->session.unattended);
    for (uint64_t t=1020000000ull; t<=2900000000ull; t+=20000000ull) { es_v3_pong(stuck); shutdown_at(t); }
    assert(d->session.state && !d->end_task.kind && !hc_terms);
    es_v3_pong(stuck); shutdown_at(3020000000ull);
    assert(!d->end_task.kind && hc_terms==1 && hc_killed(30,SIGKILL)==1 && d->session.state);
    es_w32_next=(struct desk_w32_status){DESK_W32_HELD,0,0,0}; shutdown_at(3040000000ull);
    log=fxe_captured();
    assert(!d->session.state && es_w32_calls[DESK_W32_SESSION_COMMIT]==1 && !es_w32_calls[DESK_W32_SESSION_CANCEL] && d->power.state);
    assert(strstr(log,"[desktop] end-session AutoEndTasks: pid=30 not responding, ended\n") && !strstr(log,"end task dialog kind=") && !strstr(log,"unattended"));
    desk_power_cancel(d);
    desk_drop_client(d,(int)d->clients[stuck].v3_peer-1);
    d->endtask=(struct desk_endtask){0};
    shutdown_cleanup();
    puts("PASS fx-endsession AutoEndTasks: with AutoEndTasks=1 a window not responding is ended at the user's HungAppTimeout (2 s) without the End Task dialog and the shutdown goes on");

    /* 8. AutoEndTasks = 1 and a program's own question: "If the value of
     * AutoEndTasks is 1, the system ends the process automatically" when
     * WaitToKillAppTimeout expires (8 s here): a Win32 prompt and a native
     * ASKING are ended then. The DOS warning is not the End Task dialog:
     * with a user at the machine it still waits for the answer. */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0; d->endtask=automatic;
    asking=es_v3_window(31,"Editor"); d->clients[asking].v3_win32_hwnd=0xc0;
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,31,0xc0,DESK_W32_FETCHED};
    desk_session_begin(d,3);
    save=es_v3_owned(asking,1,DESK_V3_OVERLAPPED|DESK_V3_MODAL,"Save changes?"); assert(save>=0);
    for (uint64_t t=1250000000ull; t<=8900000000ull; t+=250000000ull) { es_v3_pong(asking); es_v3_pong(save); shutdown_at(t); }
    assert(d->session.state && !hc_terms && !d->end_task.kind);
    es_v3_pong(asking); es_v3_pong(save); shutdown_at(9100000000ull);
    assert(hc_terms==1 && hc_killed(31,SIGKILL)==1 && !d->end_task.kind && d->session.state);
    desk_session_cancel(d);
    desk_drop_client(d,(int)d->clients[asking].v3_peer-1);
    shutdown_cleanup();
    es_setup(); d->terminate=hc_terminate; hc_terms=0; d->endtask=automatic;
    note=shutdown_client(33,"CiukNote",1,2); es_register(note,33);
    desk_session_begin(d,3);
    es_answer(note,33,DESK_SESSION_ASKING);
    { int s2[]={note}; uint32_t p2[]={33,0}; es_run(1250000000ull,8750000000ull,s2,p2); }
    assert(d->session.state && !hc_terms);
    es_pong(note,33); shutdown_at(9000000000ull);
    assert(hc_terms==1 && hc_killed(33,SIGKILL)==1 && !d->end_task.kind);
    shutdown_cleanup();
    es_setup(); d->terminate=hc_terminate; hc_terms=0; d->endtask=automatic;
    dos=shutdown_client(32,"DOOM",1,2); es_register(dos,32);
    desk_session_begin(d,3);
    es_answer(dos,32,DESK_SESSION_DOS_ACTIVE);
    { int s2[]={dos}; uint32_t p2[]={32,0}; es_run(1250000000ull,61000000000ull,s2,p2); }
    assert(d->session.state && d->end_task.kind==DESK_HANG_DOS && !hc_terms && !d->power.state);
    desk_end_task_choice(d,0);
    assert(!d->session.state && d->clients[dos].window);
    d->endtask=(struct desk_endtask){0};
    shutdown_cleanup();
    puts("PASS fx-endsession AutoEndTasks questions: a Win32 prompt and a native ASKING are ended at the user's WaitToKillAppTimeout (8 s); the DOS warning still waits for the user (60 s)");

    /* 9. AutoEndTasks = 0 (the default) with the user's HungAppTimeout: the
     * End Task dialog opens at 2 s, not 5, and waits for the user; Cancel
     * keeps everything running. */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0; d->endtask=asked;
    stuck=es_v3_window(34,"Setup"); d->clients[stuck].v3_win32_hwnd=0xd0;
    fxe_capture();
    desk_session_begin(d,2);
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,34,0xd1,DESK_W32_UNREACHABLE};
    for (uint64_t t=1020000000ull; t<=2900000000ull; t+=20000000ull) { es_v3_pong(stuck); shutdown_at(t); }
    assert(d->session.state && !d->end_task.kind && !hc_terms);
    es_v3_pong(stuck); shutdown_at(3020000000ull);
    assert(d->end_task.kind==DESK_HANG_NOT_RESPONDING && d->end_task.session && d->end_task.pid==34);
    for (uint64_t t=3250000000ull; t<=30000000000ull; t+=250000000ull) { es_v3_pong(stuck); shutdown_at(t); }
    log=fxe_captured();
    assert(d->session.state && d->end_task.kind==DESK_HANG_NOT_RESPONDING && !hc_terms && !es_w32_calls[DESK_W32_SESSION_CANCEL]);
    assert(fxe_lines(log,"[desktop] end-session win32 unreachable pid=34 hwnd=000000d1: not responding after 2000 ms\n")==1);
    assert(!strstr(log,"AutoEndTasks"));
    desk_end_task_choice(d,0);
    assert(!d->session.state && !hc_terms && !d->power.state && d->clients[stuck].window);
    desk_drop_client(d,(int)d->clients[stuck].v3_peer-1);
    d->endtask=(struct desk_endtask){0};
    shutdown_cleanup();
    puts("PASS fx-endsession HungAppTimeout: with AutoEndTasks=0 the End Task dialog opens at the user's HungAppTimeout (2 s) and waits for the user; Cancel ends nothing");

    /* 10. AutoEndTasks = 1 never overrides an answer: a window that returns
     * FALSE cancels the session and nothing is ended (ReactOS shutdown.c
     * maps MCSR_DONOTSHUTDOWN to the abort without looking at AutoEndTasks). */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0; d->endtask=automatic;
    compil=es_v3_window(35,"Untitled - Inno Setup Compiler 5.2.3"); d->clients[compil].v3_win32_hwnd=0x49;
    fxe_capture();
    desk_session_begin(d,2);
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,35,0x49,DESK_W32_FETCHED};
    es_v3_pong(compil); shutdown_at(1020000000ull);
    assert(d->session.state);
    es_w32_next=(struct desk_w32_status){DESK_W32_REFUSING,35,0x49,0};
    es_v3_pong(compil); shutdown_at(1040000000ull);
    log=fxe_captured();
    assert(!d->session.state && !d->power.state && !hc_terms && !d->end_task.kind && d->clients[compil].window);
    assert(strstr(log,"[desktop] end-session win32 refused pid=35 hwnd=00000049 ") && strstr(log,"[desktop] end-session cancelled action=2 "));
    desk_drop_client(d,(int)d->clients[compil].v3_peer-1);
    d->endtask=(struct desk_endtask){0};
    shutdown_cleanup();
    puts("PASS fx-endsession AutoEndTasks refusal: a FALSE still cancels the session with AutoEndTasks=1; nothing is ended");

    /* 11. AutoEndTasks = 1 after WM_ENDSESSION(TRUE): a Win32 program that
     * has not finished at WaitToKillAppTimeout (8 s after the COMMIT) is
     * ended without "Some programs are still running" waiting for Force;
     * only once: what survives that is the user's decision again. With
     * AutoEndTasks = 0 the dialog asks (hang_close_test.h case 6). */
    es_setup(); d->w32_session=es_w32; d->terminate=hc_terminate; hc_terms=0; d->power_force_request=hc_force_request; hc_forces=0;
    hc_w32[0]=36; hc_w32_count=1; d->power_w32_pids=hc_w32_pids; d->endtask=automatic;
    es_w32_next=(struct desk_w32_status){DESK_W32_HELD,0,0,0};
    desk_session_begin(d,1);
    assert(d->power.state==DESK_POWER_CLOSING && d->power.w32_asked);
    es_w32_next=(struct desk_w32_status){DESK_W32_PENDING,36,0x2200,1};
    for (uint64_t t=1250000000ull; t<=8750000000ull; t+=250000000ull) shutdown_at(t);
    assert(!hc_terms && d->power.state==DESK_POWER_CLOSING && !d->power.auto_ended);
    shutdown_busy_left=-1;
    fxe_capture();
    shutdown_at(9000000000ull);                     /* WaitToKillAppTimeout from the COMMIT at 1 s */
    log=fxe_captured();
    assert(hc_killed(36,SIGKILL)==1 && d->power.state==DESK_POWER_FORCE && !d->power.force_power && d->power.auto_ended && !hc_forces);
    assert(strstr(log,"[desktop] power win32 end-session not finished after 8000 ms: AutoEndTasks, programs ended\n"));
    shutdown_at(9250000000ull);
    assert(shutdown_calls==1 && d->power.state==DESK_POWER_BUSY && strstr(d->power.text,"Force again") && !hc_forces);
    for (uint64_t t=9500000000ull; t<=30000000000ull; t+=250000000ull) shutdown_at(t);
    assert(d->power.state==DESK_POWER_BUSY && !d->power.force_power && !hc_forces);   /* the forced power action stays the user's */
    desk_power_cancel(d);
    d->endtask=(struct desk_endtask){0};
    shutdown_cleanup();
    puts("PASS fx-endsession AutoEndTasks power stage: a Win32 program still in WM_ENDSESSION at the user's WaitToKillAppTimeout (8 s) is ended without asking, once; the forced power action stays the user's");
}

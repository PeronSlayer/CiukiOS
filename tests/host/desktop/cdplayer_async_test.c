/* Production CD Player UI with a deferred CreateThread boundary. No device
 * work may run on the message thread, including refresh, poll and Close.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../../apps/desktop/cdplayer.c"
static DWORD (W32API *pending)(void *);
static void *pending_arg;
static unsigned worker,complete,shown,hidden,boxes,destroyed,calls,fail_open,have_disc,closes;
static unsigned plays,resumes,loads,swap_during_position,swap_during_load;
static unsigned close_timer_ms,close_timer_killed,peeks,waits,loop_script,getmessages;
static const char *fail_query;
static uintptr_t next_window=1;
static char displayed[160];
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *a,DWORD stack,DWORD(W32API *fn)(void *),void *arg,DWORD flags,DWORD *id)
{ (void)a;(void)stack;(void)flags;(void)id;assert(!pending);pending=fn;pending_arg=arg;complete=0;return (HANDLE)(uintptr_t)1; }
DWORD W32API WaitForSingleObject(HANDLE h,DWORD ms)
{ assert(h && !ms);return complete ? 0 : 258; }
BOOL W32API CloseHandle(HANDLE h) { assert(h && complete);pending=0;return 1; }
static void finish(void) { assert(pending);worker=1;pending(pending_arg);worker=0;complete=1; }
static void reset_closed(void) { closing=0;destroying=0;opened=0;pending=0;io_thread=0;complete=0;fail_open=0; }
uint32_t W32API mciSendStringA(const char *s,char *out,uint32_t cap,uintptr_t callback)
{
    (void)callback;assert(worker);calls++;
    if (!strcmp(s,"close cd")) { closes++;return 0; }
    if (!strcmp(s,"pause cd")) return MCIERR_HARDWARE;
    if (!strcmp(s,"resume cd")) { resumes++;return 0; }
    if (!strncmp(s,"open ",5)) { assert(shown);return fail_open ? MCIERR_DEVICE_NOT_READY : 0; }
    if (!strcmp(s,"set cd time format tmsf")) return 0;
    if (fail_query && !strcmp(s,fail_query)) return MCIERR_HARDWARE;
    if (!strcmp(s,"info cd identity")) {
        if (!have_disc) return MCIERR_DEVICE_NOT_READY;
        snprintf(out,cap,"disc-%u",have_disc);return 0;
    }
    if (!strcmp(s,"status cd number of tracks")) {
        if (!have_disc) return MCIERR_DEVICE_NOT_READY;
        loads++;snprintf(out,cap,"%u",have_disc==1 ? 1 : 2);return 0;
    }
    unsigned track=0;
    if (sscanf(s,"status cd type track %u",&track)==1) {
        snprintf(out,cap,have_disc==2 && track==1 ? "other" : "audio");return 0;
    }
    if (sscanf(s,"status cd length track %u",&track)==1) {
        snprintf(out,cap,"%02u:00:00",have_disc);return 0;
    }
    if (sscanf(s,"status cd position track %u",&track)==1) {
        snprintf(out,cap,"%02u:00:00",track);
        if (swap_during_load) { swap_during_load=0;have_disc=2; }
        return 0;
    }
    if (!strcmp(s,"status cd position")) {
        snprintf(out,cap,"%02u:00:01:74",have_disc==2 ? 2 : 1);
        if (swap_during_position) { swap_during_position=0;have_disc=2; }
        return 0;
    }
    if (!strncmp(s,"play cd from ",13)) plays++;
    return 0;
}
BOOL W32API mciGetErrorStringA(uint32_t e,char *s,uint32_t cap)
{ (void)e;snprintf(s,cap,"device error");return 1; }
int W32API MessageBoxA(HWND h,const char *s,const char *title,UINT flags)
{ (void)h;(void)s;(void)title;(void)flags;boxes++;return 1; }
char *W32API GetCommandLineA(void) { return "CDPLAYER.EXE --slot=2"; }
HANDLE W32API GetModuleHandleA(const char *s) { (void)s;return (HANDLE)(uintptr_t)1; }
void W32API ExitProcess(uint32_t e) { assert(!e); }
DWORD W32API GetPrivateProfileStringA(const char *section,const char *key,const char *fallback,char *out,DWORD cap,const char *path)
{ (void)section;(void)key;(void)fallback;(void)path;assert(worker);if(cap)out[0]=0;return 0; }
BOOL W32API WritePrivateProfileSectionA(const char *section,const char *text,const char *path)
{ (void)section;(void)text;(void)path;return 1; }
int W32API GetWindowTextA(HWND h,char *s,int cap) { (void)h;if(cap)s[0]=0;return 0; }
ATOM W32API RegisterClassA(const WNDCLASSA *c) { assert(c->lpfnWndProc==window_proc);return 1; }
HWND W32API CreateWindowExA(DWORD ex,const char *cls,const char *text,DWORD style,int x,int y,int w,int h,HWND parent,HANDLE menu,HANDLE instance,void *arg)
{ (void)ex;(void)cls;(void)text;(void)style;(void)x;(void)y;(void)w;(void)h;(void)parent;(void)menu;(void)instance;(void)arg;return (HWND)next_window++; }
BOOL W32API SetWindowTextA(HWND h,const char *s)
{ assert(!worker);if(h==display)snprintf(displayed,sizeof(displayed),"%s",s);return 1; }
LRESULT W32API SendMessageA(HWND h,UINT msg,WPARAM w,LPARAM l)
{ (void)h;(void)msg;(void)w;(void)l;assert(!worker);return 0; }
BOOL W32API ShowWindow(HWND h,int how) { (void)h;if(how)shown=1;else hidden++;return 1; }
uintptr_t W32API SetTimer(HWND h,uintptr_t id,UINT ms,TIMERPROC fn)
{ (void)h;(void)fn;if(id==CLOSE_TIMER)close_timer_ms=ms;return id; }
BOOL W32API KillTimer(HWND h,uintptr_t id) { (void)h;if(id==CLOSE_TIMER)close_timer_killed++;return 1; }
BOOL W32API GetMessageA(MSG *m,HWND h,UINT low,UINT high)
{ (void)h;(void)low;(void)high;getmessages++;m->message=WM_QUIT;return 0; }
/* The production loop: messages first, then one wait on the queue plus the
 * worker. loop_script 0 ends at once (entry); 1 lets the worker finish while
 * waiting, with no message and no timer, then quits. */
BOOL W32API PeekMessageA(MSG *m,HWND h,UINT low,UINT high,UINT flags)
{
    (void)h;(void)low;(void)high;assert(flags==PM_REMOVE);peeks++;
    if (!loop_script) { assert(shown && io_thread && !calls);m->message=WM_QUIT;return 1; }
    if (waits) { m->message=WM_QUIT;return 1; }
    return 0;
}
DWORD W32API MsgWaitForMultipleObjectsEx(DWORD n,const HANDLE *handles,DWORD ms,DWORD mask,DWORD flags)
{
    assert(ms==CDP_INFINITE && mask==QS_ALLINPUT && flags==MWMO_INPUTAVAILABLE);
    assert(n==1 && handles[0]==io_thread && !complete);
    waits++;finish();return 0; /* WAIT_OBJECT_0: the worker's handle */
}
BOOL W32API TranslateMessage(const MSG *m) { (void)m;return 1; }
LRESULT W32API DispatchMessageA(const MSG *m) { (void)m;return 0; }
BOOL W32API DestroyWindow(HWND h) { (void)h;assert(!worker);destroyed++;return 1; }
void W32API PostQuitMessage(int e) { assert(!e); }
LRESULT W32API DefWindowProcA(HWND h,UINT msg,WPARAM w,LPARAM l)
{ (void)h;(void)msg;(void)w;(void)l;return 0; }
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    entry();assert(!strcmp(io.open,"open cdaudio!@2 alias cd"));
    HWND h=(HWND)(uintptr_t)1;
    window_proc(h,0x113,0,0);assert(!calls && !boxes);
    finish();window_proc(h,0x113,0,0);
    assert(opened && !cd.tracks && !strcmp(displayed,"No disc") && !boxes);
    window_proc(h,0x111,11,0);assert(io_thread && !complete);
    unsigned before=calls;window_proc(h,0x113,0,0);assert(calls==before);
    finish();window_proc(h,0x113,0,0);assert(!boxes && !strcmp(displayed,"No disc"));
    /* Insert an audio disc and verify refresh, playback and polling still
     * cross the same worker boundary. */
    have_disc=1;refresh(h);finish();window_proc(h,0x113,0,0);
    assert(cd.tracks==1 && cd.track==1 && io_thread);
    /* A completed periodic poll must not make every button look busy. */
    finish();window_proc(h,0x111,1,0);assert(io.operation==IO_PLAY && !complete);
    finish();window_proc(h,0x113,0,0);
    finish();CloseHandle(io_thread);io_thread=0;
    /* Replacement while a position request is pending, without an empty
     * result: drop old metadata, selection and completion notification. */
    strcpy(cd.title,"Previous disc");strcpy(cd.names[1],"Previous track");
    unsigned before_loads=loads;
    assert(device_start(h,IO_POSITION,0));swap_during_position=1;advance_pending=1;
    finish();device_poll(h,0);
    assert(cd.tracks==2 && cd.track==2 && !cd.audio[1] && cd.audio[2]);
    assert(!strcmp(cd.length[2],"02:00:00") && !cd.title[0] && !cd.names[1][0]);
    assert(!advance_pending && !strcmp(displayed,"Audio CD") && loads==before_loads+1);
    assert(device_start(h,IO_POSITION,0));finish();device_poll(h,0);
    assert(loads==before_loads+1); /* unchanged identity does not reload TOC */
    assert(!strcmp(displayed,"[02] 00:01"));
    /* A failed request can race a replacement as well. Its actual error
     * survives, while the published model must still describe the new disc. */
    assert(device_start(h,IO_POSITION,0));have_disc=1;fail_query="status cd position";
    finish();device_poll(h,0);fail_query=0;
    assert(io.error==MCIERR_HARDWARE && cd.tracks==1 && !strcmp(cd.length[1],"01:00:00"));
    have_disc=2;refresh(h);finish();device_poll(h,0);
    /* A Play queued from disc 2 cannot start a track on disc 1. */
    unsigned before_plays=plays;
    assert(device_start(h,IO_PLAY,0));have_disc=1;finish();device_poll(h,0);
    assert(plays==before_plays && cd.tracks==1 && cd.track==1);
    /* Replacement in the middle of a TOC read invalidates the mixed load. */
    swap_during_load=1;refresh(h);finish();device_poll(h,0);
    assert(io.error && !cd.tracks && !cd.track && !cd.audio[1]);
    /* An incomplete TOC must preserve the actual error and clear its prefix. */
    fail_query="status cd length track 02";refresh(h);finish();device_poll(h,0);
    assert(io.error==MCIERR_HARDWARE && !cd.tracks && !cd.track && !cd.audio[1] && !cd.disc_key[0]);
    assert(!boxes);fail_query=0;refresh(h);finish();device_poll(h,0);
    assert(cd.tracks==2 && cd.track==2);
    command(h,"resume cd");have_disc=1;finish();device_poll(h,0);
    assert(!resumes && cd.tracks==1 && cd.track==1);
    command(h,"pause cd");finish(); /* late failure must not surface after Close */
    window_proc(h,WM_CLOSE,0,0);assert(hidden==1 && !destroyed && io.operation==IO_CLOSE && !boxes);
    finish();window_proc(h,0x113,0,0);assert(destroyed==1 && closes==1 && !boxes && !io_thread);
    /* A blocked OPEN and an empty Refresh both remain closeable without a
     * late box. The fake completes after Close, before simulated teardown. */
    closing=0;destroying=0;opened=0;fail_open=1;refresh(h);before=calls;
    window_proc(h,WM_CLOSE,0,0);assert(hidden==2 && destroyed==1 && calls==before && !boxes);
    finish();window_proc(h,0x113,0,0);assert(destroyed==2 && !io_thread && !boxes);
    assert(close_timer_ms==CLOSE_GRACE_MS && close_timer_killed==2);
    /* fx-cdclose 1: a request that never answers (drive spinning up, in error,
     * a stalled system call) cannot hold Close. Poll ticks never finish it;
     * the close deadline destroys the window without a box and without
     * waiting for, or sending anything to, the device. */
    reset_closed();fail_open=0;have_disc=1;refresh(h);before=calls;
    window_proc(h,WM_CLOSE,0,0);assert(hidden==3 && destroyed==2 && io_thread && !complete);
    for (unsigned i=0;i<8;i++) window_proc(h,WM_TIMER,POLL_TIMER,0);
    assert(destroyed==2 && calls==before);
    window_proc(h,WM_TIMER,CLOSE_TIMER,0);
    assert(destroyed==3 && calls==before && !boxes && !complete);
    window_proc(h,WM_TIMER,CLOSE_TIMER,0);window_proc(h,WM_TIMER,POLL_TIMER,0);
    assert(destroyed==3 && calls==before);
    /* 2: the device close itself hangs: the same deadline ends it. */
    reset_closed();opened=1;unsigned closes_before=closes;
    window_proc(h,WM_CLOSE,0,0);assert(hidden==4 && io.operation==IO_CLOSE && io_thread);
    window_proc(h,WM_TIMER,CLOSE_TIMER,0);assert(destroyed==4 && closes==closes_before && !boxes);
    /* 3: Close racing with the worker's exit. The worker finished before
     * WM_CLOSE was dispatched: Close takes the completion, closes the device,
     * and the worker handle (the message loop's wait) ends the program with
     * no timer tick; a late deadline does not destroy twice. */
    reset_closed();refresh(h);finish();
    window_proc(h,WM_CLOSE,0,0);assert(hidden==5 && io.operation==IO_CLOSE && !complete);
    finish();device_poll(h,0);assert(destroyed==5 && closes==closes_before+1 && !io_thread);
    window_proc(h,WM_TIMER,CLOSE_TIMER,0);assert(destroyed==5 && !boxes);
    /* ...and it finishes after WM_CLOSE, before the deadline: its remaining
     * device calls are cancelled, nothing was opened, Close ends at once. */
    reset_closed();refresh(h);before=calls;
    window_proc(h,WM_CLOSE,0,0);assert(hidden==6 && io.operation==IO_OPEN);
    finish();device_poll(h,0);assert(destroyed==6 && calls==before && !io_thread && !boxes);
    /* 4: the loop takes a finished request from the worker handle at once:
     * no WM_TIMER is dispatched between the start and the published model. */
    reset_closed();refresh(h);loop_script=1;peeks=waits=0;displayed[0]=0;
    message_loop(h);
    assert(waits==1 && peeks==2 && opened && !strcmp(displayed,"Audio CD") && !getmessages);
    assert(io_thread && io.operation==IO_PLAY); /* the opened disc starts at once */
    finish();device_poll(h,0);assert(!io_thread && plays && !boxes);
    puts("PASS CD Player: bounded Close with a hung request or device close, Close racing the worker's exit, event-driven completion");
    puts("PASS CD Player: deferred I/O, no-disc/Close, replacement during pending I/O and TOC load, stale Play discarded, incomplete TOC error preserved");
    return 0;
}

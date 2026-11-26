/* fx-endsession: the production end-of-session coordinator of w32srv
 * (apps/w32srv/session_impl.h) asked as the desktop and the USER threads ask
 * it. Windows 98 model (Microsoft, WM_QUERYENDSESSION / WM_ENDSESSION;
 * Platform SDK 1998: "Windows 95: After all applications return TRUE for
 * this message, they receive the WM_ENDSESSION and they are terminated"):
 * every top-level window is asked, hidden ones included; one FALSE ends the
 * queries and is known at once; WM_ENDSESSION carries the result to the
 * windows already asked; a window that is not fetched or cannot be reached
 * is never an answer.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../apps/w32srv/registry.h"

#define DESKTOP 900u   /* the authenticated desktop (compat_writer_pid) */
#define DELPHI 15u     /* Compil32.exe of the evidence */
#define OTHER 16u

static struct wr_server server;
static unsigned notified[3], refuse_tid, log_lines;
static char last_log[160], refused_log[160], unreachable_log[160], passed_log[160];

static int empty_read(void *o,const char *n,uint8_t **p,size_t *len){(void)o;(void)n;(void)p;(void)len;return 0;}
static int discard_write(void *o,const char *n,const void *p,size_t len){(void)o;(void)n;(void)p;(void)len;return 0;}
static int discard_patch(void *o,const char *n,size_t at,const void *p,size_t len){(void)at;return discard_write(o,n,p,len);}
static int discard_sync(void *o,const char *n){(void)o;(void)n;return 0;}
static void log_line(void *o,const char *line)
{
    (void)o;log_lines++;snprintf(last_log,sizeof(last_log),"%s",line);
    if(strstr(line,"end-session refused"))snprintf(refused_log,sizeof(refused_log),"%s",line);
    if(strstr(line,"end-session unreachable"))snprintf(unreachable_log,sizeof(unreachable_log),"%s",line);
    if(strstr(line,"passed over"))snprintf(passed_log,sizeof(passed_log),"%s",line);
}
/* The kernel's W32_SVC_NOTIFY: 5 when PID/TID is not a reachable USER thread. */
static int reach(uint32_t pid,uint32_t tid)
{
    assert(pid==DELPHI || pid==OTHER);
    if(tid==refuse_tid)return 5;
    notified[tid%3]++;return 0;
}
static void notify_only(uint32_t pid,uint32_t tid){(void)reach(pid,tid);}   /* the console's and the power broadcast's callback */
static uint32_t call(uint32_t pid,uint32_t index,uint32_t tid,uint32_t key,uint32_t flags,
                     const void *data,uint32_t bytes,struct w32r_reply *r)
{
    struct w32r_request a={.version=1,.op=W32R_ENDSESSION,.index=index,
        .type=tid,.key=key,.flags=flags,.path_bytes=1,.name_bytes=1,.data_bytes=bytes};
    uint8_t input[sizeof(a)+2+64]={0},output[sizeof(struct w32r_reply)];size_t used=0;
    assert(bytes<=64);memcpy(input,&a,sizeof(a));
    if(bytes)memcpy(input+sizeof(a)+2,data,bytes);
    assert(!wr_dispatch(&server,pid,input,sizeof(a)+2+bytes,output,sizeof(output),&used));
    assert(used==sizeof(*r));memcpy(r,output,sizeof(*r));
    return r->error;
}
static struct w32r_reply desk(uint32_t index,uint32_t flags,const void *data,uint32_t bytes)
{
    struct w32r_reply r;assert(!call(DESKTOP,index,0,0,flags,data,bytes,&r));return r;
}
static struct w32r_reply status(void){return desk(W32R_SESSION_STATUS,0,NULL,0);}
/* A top-level window; `visible` only records what the program did: the
 * coordinator must not look at it. */
static uint32_t window(uint32_t pid,uint32_t tid,int visible)
{
    struct w32r_request a={.op=W32R_WINDOW_ALLOC,.index=tid,.flags=visible?0x10000000u:0};
    struct w32r_reply r={0};uint8_t data[W32R_NAME+sizeof(struct w32r_window)];
    assert(!wr_directory_call(&server,pid,&a,"",NULL,&r,data) && r.key);
    return r.key;
}
/* The window's USER thread takes its turn (u32_session_pump: POLL). */
static uint32_t fetch(uint32_t pid,uint32_t tid,uint32_t *message,uint32_t *wparam)
{
    struct w32r_reply r;assert(!call(pid,W32R_SESSION_POLL,tid,0,0,NULL,0,&r));
    if(message)*message=r.type;if(wparam)*wparam=r.count;
    return r.key;
}
static uint32_t reply(uint32_t pid,uint32_t tid,uint32_t hwnd,uint32_t answer)
{
    struct w32r_reply r;return call(pid,W32R_SESSION_REPLY,tid,hwnd,answer,NULL,0,&r);
}
static void tick(uint64_t ms){server.now+=ms;wr_session_wake(&server);}
static void setup(void)
{
    struct wr_io io={NULL,empty_read,discard_write,discard_patch,discard_sync,log_line};
    assert(wr_init(&server,&io,1000));
    server.compat_writer_pid=DESKTOP;server.session_reach=reach;server.session_notify=notify_only;
    assert(!wr_client_join(&server,DELPHI) && !wr_client_join(&server,OTHER));
    memset(notified,0,sizeof(notified));refuse_tid=0;log_lines=0;
    last_log[0]=refused_log[0]=unreachable_log[0]=passed_log[0]=0;
}
static void begin(const uint32_t *order,unsigned pairs)
{
    /* The lazy window-directory checkpoint is written first, so that
     * wr_deadline below is the session's own. */
    server.now+=120000;assert(!wr_tick(&server,server.now));
    assert(wr_deadline(&server)==UINT64_MAX);
    desk(W32R_SESSION_RESET,0,NULL,0);
    desk(W32R_SESSION_BEGIN,1u|8u|W32R_SESSION_HOLD,order,pairs*8);   /* EWX_SHUTDOWN|EWX_POWEROFF */
    wr_session_wake(&server);
}

/* 1. The evidence (inno5-shutdown, image e7c7f2c2): Compil32's hidden and
 * visible top-level windows on one thread; its main form refuses while its
 * modal Welcome dialog is open (Inno Setup CompForm.pas FormCloseQuery:
 * "CloseQuery is also called by the VCL when a WM_QUERYENDSESSION message is
 * received. Don't display message box if a modal dialog is already
 * displayed": CanClose := False). */
static void test_refusal_named_at_once(void)
{
    setup();
    uint32_t app=window(DELPHI,42,0),util=window(DELPHI,42,0),form=window(DELPHI,42,1),welcome=window(DELPHI,42,1);
    uint32_t notepad=window(OTHER,7,1);
    uint32_t order[]={welcome,DELPHI,form,DELPHI,notepad,OTHER};   /* the desktop's stacking order; hidden ones follow */
    begin(order,3);
    struct w32r_reply s=status();
    /* The desktop's first poll: the turn is the Welcome dialog, not fetched
     * yet. This is the `delivered=0` of the turn record: a snapshot. */
    assert(s.key==0 && s.count==DELPHI && s.type==welcome && s.disposition==0 && notified[42%3]==1);
    uint32_t message=0,wparam=9;
    assert(fetch(DELPHI,42,&message,&wparam)==welcome && message==0x11 && wparam==0);
    s=status();assert(s.key==0 && s.type==welcome && s.disposition==W32R_SESSION_FETCHED);
    assert(!reply(DELPHI,42,welcome,1));wr_session_wake(&server);
    s=status();assert(s.key==0 && s.count==DELPHI && s.type==form && s.disposition==0);   /* "turn pid=15 hwnd=form delivered=0" */
    assert(fetch(DELPHI,42,&message,NULL)==form && message==0x11);
    assert(!reply(DELPHI,42,form,0));   /* TCompileForm: FALSE */
    /* Known at once, with the window that refused; nobody else is asked. */
    s=status();
    assert(s.key==W32R_SESSION_REFUSING && s.count==DELPHI && s.type==form);
    assert(strstr(refused_log,"[win32] end-session refused pid=15 tid=42 hwnd=") && strstr(refused_log,"asked=2 of=5"));
    wr_session_wake(&server);
    assert(!notified[7%3]);   /* Notepad never gets WM_QUERYENDSESSION */
    /* WM_ENDSESSION(FALSE) to the windows already asked, the refusing one
     * included ("the system sends the WM_ENDSESSION message with the wParam
     * parameter set to the results of the WM_QUERYENDSESSION message"). */
    assert(fetch(DELPHI,42,&message,&wparam)==welcome && message==0x16 && wparam==0);
    assert(!reply(DELPHI,42,welcome,1));wr_session_wake(&server);
    assert(status().key==W32R_SESSION_REFUSING);
    assert(fetch(DELPHI,42,&message,&wparam)==form && message==0x16 && wparam==0);
    assert(!reply(DELPHI,42,form,1));
    s=status();assert(s.key==2 && s.count==DELPHI && s.type==form);   /* done: the desktop's reap resets it */
    assert(!fetch(DELPHI,42,NULL,NULL) && !fetch(OTHER,7,NULL,NULL));   /* the hidden windows were never asked: no WM_ENDSESSION */
    (void)app;(void)util;
    puts("PASS fx-endsession refusal: first poll shows the turn unfetched, the FALSE of the main form is known at once and named, no later window asked, WM_ENDSESSION(FALSE) to the two asked");
    wr_destroy(&server);
}
/* 2. Every top-level window, hidden ones included, on every thread; all
 * agree; held until COMMIT; WM_ENDSESSION(TRUE) to each. */
static void test_hidden_windows_asked(void)
{
    setup();
    uint32_t app=window(DELPHI,42,0),util=window(DELPHI,42,0),form=window(DELPHI,42,1),worker=window(DELPHI,43,0);
    uint32_t order[]={form,DELPHI};
    begin(order,1);
    uint32_t asked[4],n=0,message=0;
    for(unsigned guard=0;guard<8 && n<4;guard++){
        struct w32r_reply s=status();
        if(s.key)break;
        uint32_t tid=s.type==worker?43u:42u,hwnd=fetch(DELPHI,tid,&message,NULL);
        assert(hwnd==s.type && message==0x11);
        asked[n++]=hwnd;assert(!reply(DELPHI,tid,hwnd,1));wr_session_wake(&server);
    }
    assert(n==4 && asked[0]==form);   /* the desktop's order first */
    unsigned seen=0;
    for(unsigned i=0;i<4;i++)seen|=asked[i]==app?1u:asked[i]==util?2u:asked[i]==form?4u:asked[i]==worker?8u:0u;
    assert(seen==15u);
    assert(status().key==3);   /* held: every window agreed */
    desk(W32R_SESSION_COMMIT,0,NULL,0);wr_session_wake(&server);
    for(n=0;n<4;n++){
        uint32_t wparam=0,hwnd=fetch(DELPHI,42,&message,&wparam),tid=42;
        if(!hwnd){hwnd=fetch(DELPHI,43,&message,&wparam);tid=43;}
        assert(hwnd && message==0x16 && wparam==1);
        assert(!reply(DELPHI,tid,hwnd,0));wr_session_wake(&server);   /* WM_ENDSESSION returns zero: not an answer */
    }
    assert(status().key==1);
    puts("PASS fx-endsession hidden windows: the TApplication-style hidden window, a hidden utility window and a second thread's hidden window are all asked, then WM_ENDSESSION(TRUE) to all four");
    wr_destroy(&server);
}
/* 3. A window whose thread cannot be notified, and one that never fetches:
 * neither is an answer. STATUS stays pending and names the window (the
 * desktop finds it not responding after the HungAppTimeout); the refused
 * notification is tried again; ending the process passes it over. */
static void test_unreachable_and_unfetched(void)
{
    setup();
    uint32_t ghost=window(DELPHI,44,0),form=window(DELPHI,42,1),notepad=window(OTHER,7,1);
    uint32_t order[]={form,DELPHI,notepad,OTHER};
    begin(order,2);
    assert(fetch(DELPHI,42,NULL,NULL)==form && !reply(DELPHI,42,form,1));
    refuse_tid=44;wr_session_wake(&server);
    struct w32r_reply s=status();
    /* directory order after the ranked ones: Notepad was ranked, so the ghost is next or last */
    if(s.type==notepad){assert(fetch(OTHER,7,NULL,NULL)==notepad && !reply(OTHER,7,notepad,1));wr_session_wake(&server);s=status();}
    assert(s.key==0 && s.count==DELPHI && s.type==ghost && s.disposition==W32R_SESSION_UNREACHABLE);
    assert(strstr(unreachable_log,"[win32] end-session unreachable pid=15 tid=44 hwnd=") && strstr(unreachable_log,"message=0011"));
    unsigned lines=log_lines;
    for(unsigned i=0;i<120;i++)tick(250);   /* 30 s: longer than any timeout of the coordinator */
    s=status();
    assert(s.key==0 && s.type==ghost && s.disposition==W32R_SESSION_UNREACHABLE);   /* never a veto, never an agreement */
    assert(log_lines==lines);                                                          /* one record, not one per retry */
    assert(wr_deadline(&server)>server.now && wr_deadline(&server)<=server.now+250);   /* the retry keeps the service loop awake, without spinning */
    /* The thread becomes reachable (its link was accepted late): the retry delivers. */
    refuse_tid=0;tick(250);
    assert(notified[44%3]==1);
    s=status();assert(s.key==0 && s.type==ghost && s.disposition==0);
    /* It never fetches: still pending after 30 s more. */
    for(unsigned i=0;i<120;i++)tick(250);
    s=status();assert(s.key==0 && s.type==ghost && s.disposition==0);
    /* End Task ended the process: its windows are passed over, the rest goes on. */
    wr_exit(&server,DELPHI);wr_session_wake(&server);
    s=status();
    if(s.key==0){assert(s.count==OTHER && s.type==notepad);assert(fetch(OTHER,7,NULL,NULL)==notepad && !reply(OTHER,7,notepad,1));s=status();}
    assert(s.key==3);
    puts("PASS fx-endsession unreachable/unfetched: 30 s unreachable and 30 s unfetched stay pending and named (one record, retried every 250 ms), never a veto; the ended process is passed over");
    wr_destroy(&server);
}
/* 4. After a refusal a window that agreed stops taking messages: the
 * refusal is still known at once, and its WM_ENDSESSION(FALSE) is passed
 * over after the HungAppTimeout so the record is released (before: STATUS
 * stayed pending for ever, with no window named). */
static void test_refusal_behind_hung_window(void)
{
    setup();
    uint32_t form=window(DELPHI,42,1),notepad=window(OTHER,7,1);
    uint32_t order[]={notepad,OTHER,form,DELPHI};
    begin(order,2);
    assert(fetch(OTHER,7,NULL,NULL)==notepad && !reply(OTHER,7,notepad,1));wr_session_wake(&server);
    assert(fetch(DELPHI,42,NULL,NULL)==form && !reply(DELPHI,42,form,0));
    struct w32r_reply s=status();
    assert(s.key==W32R_SESSION_REFUSING && s.count==DELPHI && s.type==form);
    wr_session_wake(&server);
    assert(wr_deadline(&server)==server.now+5000);   /* the service loop wakes for the bound */
    tick(4999);assert(status().key==W32R_SESSION_REFUSING && !passed_log[0]);
    tick(1);   /* Notepad never took its WM_ENDSESSION(FALSE) */
    assert(strstr(passed_log,"pid=16 tid=7") && strstr(passed_log,"passed over"));
    uint32_t message=0,wparam=9;
    assert(fetch(DELPHI,42,&message,&wparam)==form && message==0x16 && wparam==0);
    assert(!reply(DELPHI,42,form,1));
    s=status();assert(s.key==2 && s.count==DELPHI && s.type==form);
    /* The desktop's own CANCEL (another program refused, or the user): no window is named. */
    begin(order,2);
    assert(fetch(OTHER,7,NULL,NULL)==notepad && !reply(OTHER,7,notepad,1));
    desk(W32R_SESSION_CANCEL,0,NULL,0);
    s=status();assert(s.key==W32R_SESSION_REFUSING && !s.count && !s.type);
    assert(fetch(OTHER,7,&message,&wparam)==notepad && message==0x16 && wparam==0 && !reply(OTHER,7,notepad,1));
    s=status();assert(s.key==2 && !s.count && !s.type);
    puts("PASS fx-endsession refusal behind a hung window: known at once, the unanswered WM_ENDSESSION(FALSE) passed over at 5 s, record released; the desktop's CANCEL names no window");
    wr_destroy(&server);
}
/* 5. A session without HOLD (ExitWindowsEx's own, apps/desktop/win32_restart.c)
 * keeps its contract: pending until the deliveries are done, 10 s in all. */
static void test_plain_session_unchanged(void)
{
    setup();
    uint32_t form=window(DELPHI,42,1);
    desk(W32R_SESSION_RESET,0,NULL,0);desk(W32R_SESSION_BEGIN,2u,NULL,0);wr_session_wake(&server);
    assert(fetch(DELPHI,42,NULL,NULL)==form && !reply(DELPHI,42,form,0));
    assert(status().key==0);   /* not REFUSING: the restart controller reads only 0/1/2 */
    uint32_t message=0;
    assert(fetch(DELPHI,42,&message,NULL)==form && message==0x16 && !reply(DELPHI,42,form,1));
    assert(status().key==2);
    desk(W32R_SESSION_RESET,0,NULL,0);desk(W32R_SESSION_BEGIN,2u,NULL,0);wr_session_wake(&server);
    tick(10000);assert(status().key==1);   /* nobody answered within the 10 s: accepted, the controller ends the processes */
    puts("PASS fx-endsession plain session: ExitWindowsEx's session keeps key 0/1/2 and its 10 s deadline");
    wr_destroy(&server);
}
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    test_refusal_named_at_once();
    test_hidden_windows_asked();
    test_unreachable_and_unfetched();
    test_refusal_behind_hung_window();
    test_plain_session_unchanged();
    return 0;
}

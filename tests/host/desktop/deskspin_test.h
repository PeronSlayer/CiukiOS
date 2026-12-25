/* SPDX-License-Identifier: MIT
 * fx-deskspin: the shortcut worker during the first logon's Start menu seed
 * and a program start (included by shell_launch_test.c after desktop.c;
 * run with --deskspin).
 *
 * 1. Policy on the measured seed: the 144 storage barriers of the Start menu
 *    worker desktop#47 in acc-t23 run 29ca0974 (image 6c026c17), each a
 *    write the shortcut folders' watch signals. Before: a scan 1 s after the
 *    first signal of each burst, a new burst as soon as the scan ends; after:
 *    links_pace.h (burst merged, held while seeding). Counted: scans started
 *    between the first signal and 10 s after the last, for scan times of
 *    0.5, 1.5 and 3 guest seconds.
 * 2. The production desktop.c path (links_watch_result / links_watch_turn):
 *    no scan while the customize worker seeds or a program starts, one after.
 * 3. A running rescan pauses for a starting program; the session's first
 *    scan does not; a rescan runs at THREAD_PRIORITY_IDLE and says so.
 * 4. links_snapshot copies nothing while the worker published nothing new. */
static const uint32_t deskspin_seed_ms[]={
    54307,54317,54326,54336,54347,54375,54386,56509,56621,56633,56657,56667,58346,58387,58419,58536,58576,58603,
    58646,60351,60384,62381,62404,62478,62597,62605,62618,62645,64385,64563,64602,64647,64693,64725,64774,66461,
    66498,66524,66556,66632,66678,66718,66753,68414,68534,68577,68592,68625,68664,68776,70466,70677,70782,70875,
    70977,71087,72661,72672,72689,72732,72742,72748,72763,72774,74632,74688,74705,74753,74856,74877,74952,76660,
    76700,76709,80702,80794,80910,80981,81134,81258,81394,82779,82874,82947,83189,83413,83469,83509,83536,84895,
    85028,85254,86874,86917,86952,87045,87079,87140,87234,88963,89082,89125,89168,89223,89314,89448,91017,91158,
    91201,91219,91225,91241,91259,93075,93116,93139,93186,93344,93366,93404,93441,95042,95263,95295,95338,95421,
    95448,95491,97206,97258,97312,97367,97406,97450,97492,97554,99215,99265,99300,99333,99342,99366,99383,99428,
};
#define DESKSPIN_SEEDS (sizeof(deskspin_seed_ms)/sizeof(*deskspin_seed_ms))
/* Scans started in the window, simulated in 10 ms steps. after: links_pace
 * with the seed's hold; otherwise the rule before fx-deskspin. */
static unsigned deskspin_simulate(int after,uint64_t scan_ms)
{
    uint64_t first=deskspin_seed_ms[0],last=deskspin_seed_ms[DESKSPIN_SEEDS-1];
    struct links_pace pace={0}; uint64_t due=0,busy_until=0; int force=0; unsigned scans=0,next=0;
    for (uint64_t t=first;t<=last+10000;t+=10) {
        uint64_t now=t*1000000ull;
        while (next<DESKSPIN_SEEDS && deskspin_seed_ms[next]<=t) {
            if (after) links_pace_signal(&pace,now); else if (!due) due=now+1000000000ull;
            next++;
        }
        int seeding=t<=last;   /* custom_seed returns after its last (marker) write */
        if (after ? links_pace_due(&pace,now,seeding) : (due && now>=due)) { due=0; force=1; }
        if (force && now>=busy_until) { scans++; force=0; busy_until=now+scan_ms*1000000ull; }
    }
    return scans;
}
static void deskspin_turn(struct desktop *d,uint64_t ms)
{ d->now_ns=ms*1000000ull; links_watch_turn(d); }
static void deskspin_signal(struct desktop *d,uint64_t ms)
{
    struct pollfd p={.fd=-1,.events=POLLIN,.revents=POLLIN};
    d->now_ns=ms*1000000ull; links_watch_result(d,&p,1);
}
static void test_deskspin(void)
{
    /* 1. */
    for (unsigned k=0;k<3;k++) {
        static const uint64_t scan_ms[]={500,1500,3000};
        unsigned before=deskspin_simulate(0,scan_ms[k]),after=deskspin_simulate(1,scan_ms[k]);
        printf("deskspin seed %u writes over %u ms, scan %llu ms: scans before=%u after=%u\n",(unsigned)DESKSPIN_SEEDS,
               deskspin_seed_ms[DESKSPIN_SEEDS-1]-deskspin_seed_ms[0],(unsigned long long)scan_ms[k],before,after);
        assert(after==1 && before>=10);
    }
    /* A burst with no hold: one scan 1 s after its last signal, at the latest 10 s after its first. */
    struct links_pace pace={0};
    for (uint64_t t=0;t<=600;t+=200) links_pace_signal(&pace,(1000+t)*1000000ull);
    assert(!links_pace_due(&pace,2500000000ull,0) && links_pace_due(&pace,2600000000ull,0) && !pace.due_ns);
    for (uint64_t t=0;t<=9500;t+=500) links_pace_signal(&pace,(1000+t)*1000000ull);
    assert(pace.due_ns==11000000000ull && !links_pace_due(&pace,10999000000ull,0) && links_pace_due(&pace,11000000000ull,0));
    /* A hold never postpones a burst's scan beyond LINKS_PACE_HOLD_MAX_NS. */
    pace=(struct links_pace){0}; links_pace_signal(&pace,1000000000ull);
    uint64_t now=2000000000ull; while (!links_pace_due(&pace,now,1)) now+=LINKS_PACE_HOLD_NS;
    assert(now>=1000000000ull+LINKS_PACE_HOLD_MAX_NS && now<1000000000ull+LINKS_PACE_HOLD_MAX_NS+LINKS_PACE_HOLD_NS+1);
    assert(links_pace_pause(1,0)==LINKS_PACE_PAUSE_NS && !links_pace_pause(1,LINKS_PACE_PAUSE_MAX_NS) && !links_pace_pause(0,0));

    /* 2. The production turn: watch signals while the customize worker seeds. */
    struct desktop *d=calloc(1,sizeof(*d)); assert(d);
    desk_init(d,&fake_ops,640,480);
    struct links_worker *saved_worker=links_worker; links_worker=NULL;   /* no watch re-arm job */
    struct custom_worker saved_custom=custom_worker;
    custom_worker.started=1; custom_worker.desktop=d; custom_worker.seeded=0;
    links_watch.count=1; links_watch.fd[0]=-1; links_watch.ancestor[0]=0;
    links_pace=(struct links_pace){0}; d->v3_links_force=0;
    assert(links_seeding(d));
    const uint64_t last=deskspin_seed_ms[DESKSPIN_SEEDS-1];
    for (unsigned i=0;i<DESKSPIN_SEEDS;i++) {
        deskspin_signal(d,deskspin_seed_ms[i]);
        uint64_t end=i+1<DESKSPIN_SEEDS ? deskspin_seed_ms[i+1] : last+100;
        for (uint64_t t=deskspin_seed_ms[i]+5;t<end;t+=100) { deskspin_turn(d,t); assert(!(d->v3_links_force&DESK_LINKS_SCAN)); }
    }
    __atomic_store_n(&custom_worker.seeded,1,__ATOMIC_RELEASE);   /* custom_seed returned */
    assert(!links_seeding(d));
    uint64_t t=last+100; unsigned forced_at=0;
    for (;t<last+3000 && !forced_at;t+=50) {
        deskspin_turn(d,t); if (d->v3_links_force&DESK_LINKS_SCAN) forced_at=(unsigned)t;
    }
    assert(forced_at>=last+LINKS_PACE_QUIET_NS/1000000ull && forced_at<=last+LINKS_PACE_QUIET_NS/1000000ull+100);
    unsigned seed_scan_ms=forced_at-(unsigned)last;
    d->v3_links_force=0;
    /* A program start (the Run dialog's launch, 5 s of AppStarting) holds a new burst. */
    deskspin_signal(d,200000); d->launch_run_until=200000*1000000ull+5000000000ull;
    for (t=200000;t<=204900;t+=100) { deskspin_turn(d,t); assert(!(d->v3_links_force&DESK_LINKS_SCAN)); }
    assert(__atomic_load_n(&links_starting,__ATOMIC_ACQUIRE)==1);
    for (forced_at=0;t<=206000 && !forced_at;t+=50) { deskspin_turn(d,t); if (d->v3_links_force&DESK_LINKS_SCAN) forced_at=(unsigned)t; }
    assert(forced_at>=205000 && forced_at<=205300 && !__atomic_load_n(&links_starting,__ATOMIC_ACQUIRE));
    printf("deskspin turn: no scan during the %u seed writes, one %u ms after the last; a burst during a start scanned at +%u ms (start ends at +5000)\n",
           (unsigned)DESKSPIN_SEEDS,seed_scan_ms,forced_at-200000);
    d->v3_links_force=0;
    /* fx-restoreframe item 2: the end of a display lease. A burst signalled
     * as the lease is revoked (acc-indexed-ddraw-640: the paced scan, why=0x4,
     * 150 ms after every revoke) waits while the restore frame is owed
     * (v3_restoring) and while the repair of the lost screen owes rows
     * (completion_repair), and a running scan pauses meanwhile
     * (links_starting); the scan is asked for within one hold period of the
     * repair's end. */
    deskspin_signal(d,300000); d->v3_restoring=1;
    assert(desk_display_returning(d));
    for (t=300000;t<=301400;t+=50) {
        if (t==300100) { d->v3_restoring=0; d->completion_repair=1; }   /* the first frame shown: the repair goes on */
        deskspin_turn(d,t); assert(!(d->v3_links_force&DESK_LINKS_SCAN)); assert(__atomic_load_n(&links_starting,__ATOMIC_ACQUIRE)==1);
    }
    d->completion_repair=0;   /* the last owed row presented at +1400 */
    assert(!desk_display_returning(d));
    for (forced_at=0;t<=302500 && !forced_at;t+=50) { deskspin_turn(d,t); if (d->v3_links_force&DESK_LINKS_SCAN) forced_at=(unsigned)t; }
    assert(forced_at && forced_at<=301450+LINKS_PACE_HOLD_NS/1000000ull && !__atomic_load_n(&links_starting,__ATOMIC_ACQUIRE));
    /* A restore that failed for good holds nothing. */
    d->v3_restoring=1; d->v3_lease_state=3; assert(!desk_display_returning(d)); d->v3_restoring=0; d->v3_lease_state=0;
    printf("PASS fx-restoreframe deskspin: a burst at a lease's end waits for the restore frame and the repair (no scan for 1400 ms, running scans paused), scanned at +%u ms\n",
           forced_at-300000);
    links_watch=(struct links_watch_set){0}; links_pace=(struct links_pace){0};
    custom_worker=saved_custom;

    /* 3. A running rescan pauses while a program starts; the first scan does not. */
    struct links_scan s={.pausable=0};
    __atomic_store_n(&links_starting,1,__ATOMIC_RELEASE);
    links_scan_pause(&s); assert(!s.held_ns && !s.pauses);
    s.pausable=1; s.held_ns=LINKS_PACE_PAUSE_MAX_NS-2*LINKS_PACE_PAUSE_NS;
    links_scan_pause(&s); assert(s.pauses==2 && s.held_ns==LINKS_PACE_PAUSE_MAX_NS);
    __atomic_store_n(&links_starting,0,__ATOMIC_RELEASE);
    /* The worker's scans on a host without shortcut folders: the first at the
     * normal step, the next at THREAD_PRIORITY_IDLE, both back to normal. */
    struct links_worker *w=calloc(1,sizeof(*w)); assert(w);
    assert(!pthread_mutex_init(&w->mutex,NULL) && !pthread_cond_init(&w->changed,NULL));
    w->desktop=d; links_worker=w; links_record_count=0;
    links_scan_once(w,0);
    assert(w->scans==1 && links_priority_step==CIUKI_THREAD_PRIORITY_NORMAL && strstr(links_record_last,"links-scan n=1 ") && strstr(links_record_last," prio=0 "));
    links_scan_once(w,0);
    assert(w->scans==2 && links_priority_step==CIUKI_THREAD_PRIORITY_NORMAL && strstr(links_record_last,"links-scan n=2 ") && strstr(links_record_last," prio=-15 "));
    /* fx-ptdesk: the record names why the scan ran and how long it waited. A forced request (a
     * program's last window: no reason of its own) and the 60 s fallback, then the scan that takes them. */
    assert(strstr(links_record_last," why=0x0 queued_ms=0 start_ms="));
    d->v3_links_force=DESK_LINKS_SCAN; links_why=0; w->scanning=0;
    links_request(w,d,7000000000ull);
    assert(w->scan_requested && w->why==LINKS_WHY_OTHER && w->asked_ns==7000000000ull && !d->v3_links_force);
    links_why=LINKS_WHY_WATCH; d->v3_links_force=DESK_LINKS_SCAN;
    links_request(w,d,7500000000ull);
    assert(w->why==(LINKS_WHY_OTHER|LINKS_WHY_WATCH) && w->asked_ns==7000000000ull && !links_why);
    w->scan_why=w->why; w->scan_asked_ns=w->asked_ns; w->why=0; w->asked_ns=0; w->scan_requested=0;
    links_scan_once(w,0);
    { char want[64]; snprintf(want,sizeof(want)," why=0x%x queued_ms=",LINKS_WHY_OTHER|LINKS_WHY_WATCH); assert(strstr(links_record_last,want)); }
    printf("deskspin record: %s",links_record_last);

    /* 4. links_snapshot: an unchanged publication is neither compared nor copied. */
    struct desk_link_entry *out=calloc(DESK_LINKS,sizeof(*out)); assert(out);
    w->count=1; snprintf(w->published[0].source,sizeof(w->published[0].source),"%s","/Windows/Desktop/A.lnk");
    w->published_gen++; d->v3_link_count=0;
    assert(links_snapshot(d,out,DESK_LINKS)==1 && !strcmp(out[0].source,"/Windows/Desktop/A.lnk"));
    d->v3_link_count=1;
    out[0].source[0]='X';   /* a copy would restore it */
    assert(links_snapshot(d,out,DESK_LINKS)==-EAGAIN && out[0].source[0]=='X');
    w->published_gen++;   /* a new publication is compared again */
    assert(links_snapshot(d,out,DESK_LINKS)==1 && out[0].source[0]=='/');
    free(out);
    links_worker=saved_worker;
    assert(!pthread_cond_destroy(&w->changed) && !pthread_mutex_destroy(&w->mutex));
    free(w); free(d); fake_reset();
    puts("PASS fx-deskspin: one shortcut scan for the first-logon Start menu seed (was 10+), none during a program start, rescans pause and run at idle priority, unchanged snapshots not copied");
}

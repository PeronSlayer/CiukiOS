/* SPDX-License-Identifier: MIT
 * fx-deskstall2: production watchdog/service/render functions, virtual time.
 * No private log contents or application titles are needed for this replay. */
static uint64_t stall2_now;
static uint64_t stall2_clock(void) { return stall2_now; }
static unsigned stall2_present_count;
static int stall2_busy,stall2_error;
static int stall2_present(int fd,int surface,const struct ciuki_rect *rect)
{
    (void)fd; (void)surface; assert(rect->width && rect->height);
    if (stall2_busy || stall2_error) { errno=stall2_busy ? EBUSY : stall2_error; return -1; }
    ++stall2_present_count; return 0;
}
static int stall2_record(uint32_t ms)
{ char line[512]; return desktop_stall_record(ms,line,sizeof(line))>0; }
static void stall2_no_false(const char *which,unsigned records)
{
    if (records) fprintf(stderr,"fx-deskstall2 %s: false_stalls=%u\n",which,records);
    assert(!records);
}
/* The frame on screen equals a composition of the whole scene. */
static void stall2_full_redraw(struct desktop *d,const char *what)
{
    size_t bytes=(size_t)d->width*d->height*4;
    uint32_t *saved=malloc(bytes); assert(saved); memcpy(saved,d->pixels,bytes);
    desk_composite(d,(struct desk_box){0,0,(int)d->width,(int)d->height});
    (void)desk_animation_held_restore(d,d->pixels,saved);
    if (memcmp(saved,d->pixels,bytes)) { fprintf(stderr,"fx-animfluid: frame differs from a full redraw: %s\n",what); abort(); }
    free(saved);
}
/* fx-animfluid round 3: a stand-in for the kernel's directory watches
 * (customize_runtime.inc custom_watch_ops). */
#define W2_MAX 32
static struct {
    char armed[W2_MAX][CFG_PATH_MAX]; unsigned char subtree[W2_MAX],names[W2_MAX],open[W2_MAX];
    unsigned count,arms,rearms,releases,polls;
    const char *missing[4],*refused; int refusal,changed;
} w2;
static int w2_arm(const char *path,int subtree,int names)
{
    for (unsigned k=0;k<4;k++) if (w2.missing[k] && !strcmp(w2.missing[k],path)) return -ENOENT;
    if (w2.refused && !strcmp(w2.refused,path)) return w2.refusal;
    assert(w2.count<W2_MAX);
    snprintf(w2.armed[w2.count],CFG_PATH_MAX,"%s",path);
    w2.subtree[w2.count]=(unsigned char)subtree; w2.names[w2.count]=(unsigned char)names; w2.open[w2.count]=1;
    w2.arms++; return 100+(int)w2.count++;
}
static int w2_rearm(int fd,int names)
{ assert(fd>=100 && fd<100+(int)w2.count && w2.open[fd-100] && w2.names[fd-100]==names); w2.rearms++; return 0; }
static void w2_release(int fd)
{ assert(fd>=100 && fd<100+(int)w2.count && w2.open[fd-100]); w2.open[fd-100]=0; w2.releases++; }
static int w2_changed(const int *fd,unsigned count)
{
    for (unsigned k=0;k<count;k++) assert(fd[k]>=100 && fd[k]<100+(int)w2.count && w2.open[fd[k]-100]);
    w2.polls++; return w2.changed;
}
static const struct custom_watch_ops w2_ops={w2_arm,w2_rearm,w2_release,w2_changed};
static int w2_watched(const struct custom_watch *set,const char *path,int subtree,int names)
{
    for (unsigned k=0;k<set->count;k++)
        if (!strcmp(set->path[k],path) && set->subtree[k]==subtree && set->names[k]==names) return 1;
    return 0;
}
static void w2_roots(struct sh_folder_snapshot *s)
{
    s->folders_count=SH_ROOTS;
    strcpy(s->folders[SH_ROOT_START],"/Shared/Start Menu");
    strcpy(s->folders[SH_ROOT_PROGRAMS],"/Shared/Start Menu/Programs");       /* inside the Start Menu watch */
    strcpy(s->folders[SH_ROOT_QUICK],"/Profile/Quick Launch");
    strcpy(s->folders[SH_ROOT_LINKS],"/Profile/Links");
    strcpy(s->folders[SH_ROOT_DESKTOP],"/Shared/Desktop");
    strcpy(s->folders[SH_ROOT_FAVORITES],"/Profile/Favorites/Deep");          /* does not exist yet */
    strcpy(s->folders[SH_ROOT_USER_PROGRAMS],"/Profile/Start Menu/Programs");
}
static void test_deskstall2(const char *which)
{
    static struct desktop d;
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=stall2_present;
    desk_init(&d,&ops,320,240); desk_shell_enable(&d); d.sh.gate=1;
    d.pixels=calloc(320*240,4); assert(d.pixels); d.time_ns=stall2_clock;
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog)); desktop_watchdog.desktop=&d;
    stall2_now=d.now_ns=1000000000ull;
    desktop_turn_begin(stall2_now); assert(!desk_redraw(&d));
    /* A fresh display is repaired in bounded row slices. Start these
     * new-work watchdog scenarios only after that setup debt is paid. */
    for (unsigned frames=0;desk_frame_due(&d,UINT64_MAX);frames++) {
        assert(frames<600);
        assert(!desk_redraw(&d));
    }
    desktop_watchdog_frame(&d,0,0); stall2_present_count=0;
    unsigned records=0,frames=0;
    if (!strcmp(which,"completion")) {
        /* A frame finishes 600 ms after its turn began. It is now current. */
        stall2_now+=600000000ull;
        desktop_watchdog_frame(&d,0,0);
        d.damage.count=1; desktop_watchdog_work(&d);
        records=stall2_record(1601); stall2_no_false(which,records);
        assert(stall2_record(2101)); /* no further progress remains observable */
    } else if (!strcmp(which,"worker")) {
        d.sh.wallpaper_pending=1; settings_reload_pending=1;
        desktop_watchdog_work(&d); desktop_stage(STALL_IDLE);
        records=stall2_record(5000); stall2_no_false(which,records);
        d.damage.count=1; desktop_watchdog_work(&d);
        assert(stall2_record(5501));
    } else if (!strcmp(which,"new-input")) {
        /* First input after a long idle period has its own 500 ms budget. */
        stall2_now=d.now_ns=10000000000ull;
        desktop_input_pending(); desktop_stage(STALL_SHELL);
        records=stall2_record(10001); stall2_no_false(which,records);
        assert(stall2_record(10501));
    } else if (!strcmp(which,"new-work")) {
        stall2_now=d.now_ns=10000000000ull;
        d.damage.count=1; desktop_watchdog_work(&d);
        records=stall2_record(10001); stall2_no_false(which,records);
        assert(stall2_record(10501));
    } else if (!strcmp(which,"idle-stall")) {
        /* fx-idlewatch: first debt starts its own budget; subsequent input,
         * damage publication and idle-loop stamps cannot hide a frozen frame.
         * Exercise both debt sources and the 32-bit millisecond wrap. */
        for (unsigned source=0;source<2;source++) {
            uint32_t base=source ? UINT32_MAX-250u : 10000u;
            stall2_now=d.now_ns=(uint64_t)base*1000000ull;
            memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
            desktop_watchdog.desktop=&d;
            d.damage.count=0; d.cursor_dirty=0;
            __atomic_store_n(&desktop_watchdog.frame_ms,base-21097u,__ATOMIC_RELEASE);
            desktop_watchdog_loop(stall2_now,0); desktop_stage(STALL_IDLE);
            assert(!stall2_record(base)); /* idle alone owes no frame */
            if (source) { d.damage.count=1; desktop_watchdog_work(&d); }
            else desktop_input_pending();
            records+=stall2_record(base);
            records+=stall2_record(base+500u);
            assert(stall2_record(base+501u));
            for (unsigned elapsed=100;elapsed<=21000;elapsed+=100) {
                stall2_now=d.now_ns=((uint64_t)base+elapsed)*1000000ull;
                desktop_input_pending(); d.cursor_dirty=1;
                desktop_watchdog_work(&d); desktop_watchdog_loop(stall2_now,0);
            }
            assert(__atomic_load_n(&desktop_watchdog.frame_ms,__ATOMIC_ACQUIRE)==base);
            char line[512];
            assert(desktop_stall_record(base+21097u,line,sizeof(line))>0);
            assert(strstr(line,"stage=idle worker=idle/idle no_frame_ms=21097 input_pending=1 work_pending=1"));
            /* A turn before the frame is due must retain that same debt. */
            errno=0; desktop_watchdog_frame(&d,d.presents,-1);
            assert(stall2_record(base+21097u));
            /* A cursor-only completion acknowledges input without a present. */
            d.damage.count=0; d.cursor_dirty=0;
            errno=0; desktop_watchdog_frame(&d,d.presents,0);
            assert(!__atomic_load_n(&desktop_watchdog.pending,__ATOMIC_ACQUIRE));
            records+=stall2_record(base+42194u);
        }
        stall2_no_false(which,records);
        puts("PASS fx-idlewatch: 21097 ms idle stall retained for input/work debt, including clock wrap");
    } else if (!strcmp(which,"turn-cost")) {
        /* fx-w32first2: the desktop thread's busy time by mark, against the
         * real clock (the record converts time-stamp counter cycles with
         * the sample's own window). 200 ms in "w32-poll", 40 ms in
         * "storage-poll", then a 60 ms sleep that is not charged. */
        struct timespec ts; char line[320];
        clock_gettime(CLOCK_MONOTONIC,&ts); uint64_t t0=(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec;
        (void)desk_turn_cost_line(line,sizeof(line),t0);
        desktop_turn_begin(t0);
        const struct { const char *name; uint64_t ns; } spans[2]={{"w32-poll",200000000ull},{"storage-poll",40000000ull}};
        for (unsigned k=0;k<2;k++) {
            desktop_wait(spans[k].name);
            uint64_t now;
            do { clock_gettime(CLOCK_MONOTONIC,&ts); now=(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec; } while (now<t0+spans[k].ns+(k?200000000ull:0));
        }
        desktop_stage(STALL_IDLE);
        struct timespec nap={0,60000000}; nanosleep(&nap,NULL);
        clock_gettime(CLOCK_MONOTONIC,&ts); uint64_t t1=(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec;
        int n=desk_turn_cost_line(line,sizeof(line),t1);
        printf("TURN %s",n>0 ? line : "(none)\n");
        assert(n>0 && strstr(line,"[desktop] turn-cost ") && strstr(line," turns=1 ") && strstr(line," w32-poll="));
        unsigned busy=0,w32=0; const char *at=strstr(line,"busy_ms="); assert(at && sscanf(at,"busy_ms=%u",&busy)==1);
        at=strstr(line," w32-poll="); assert(at && sscanf(at," w32-poll=%ums",&w32)==1);
        assert(busy>=230 && busy<=290 && w32>=190 && w32<=230);   /* the sleep is not busy time */
        /* fx-animfluid: the sample's render work follows the marks. */
        struct desk_frame_stats sample={.frames=49,.scene_px=1960000,.lfb_bytes=7840000,
            .composite_ns=167000000ull,.present_ns=231000000ull,.frame_max_ns=44000000ull,.painter_slots=17};
        int full=desk_turn_cost_render(line,sizeof(line),n,&sample);
        printf("TURN %s",line);
        assert(full>n && line[full-1]=='\n' && strstr(line," frames=49 scene_px=1960000 lfb_bytes=7840000 composite_ms=167 present_ms=231 frame_max_us=44000 painter_slots=17\n"));
        assert(strstr(line,"[desktop] turn-cost ")==line && strstr(line," w32-poll="));
        char small[40]; memcpy(small,"[desktop] turn-cost x\n",23);
        assert(desk_turn_cost_render(small,sizeof(small),22,&sample)==22 && !strcmp(small,"[desktop] turn-cost x\n"));
        /* A quiet sample prints nothing and the counters restarted. */
        desktop_turn_begin(t1); desktop_stage(STALL_IDLE);
        clock_gettime(CLOCK_MONOTONIC,&ts);
        assert(!desk_turn_cost_line(line,sizeof(line),(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec+1000000ull));
        records=0;
    } else if (!strcmp(which,"lease")) {
        /* fx-animfluid: a program holds the full-screen present lease. The
         * desktop composes nothing and keeps its damage for the lease's
         * return, turning every DESK_LEASE_TURN_NS (T23 d44cde08 boot 47:
         * 41 of 43 stall records during Worms Armageddon's lease). */
        d.v3_lease_state=1;
        for (unsigned turn=0;turn<30;turn++) {
            stall2_now=d.now_ns=(uint64_t)(1000+turn*2000)*1000000ull;
            desktop_turn_begin(stall2_now);
            d.damage.count=1; desktop_watchdog_work(&d);
            int result=desk_redraw(&d);
            desktop_watchdog_frame(&d,d.presents,result); desktop_stage(STALL_IDLE);
            for (unsigned t=100;t<2000;t+=100) records+=stall2_record((uint32_t)(stall2_now/1000000)+t);
        }
        stall2_no_false(which,records);
        assert(d.damage.count);   /* retained for the return */
        /* A turn that really blocks under the lease is still diagnosed. */
        desktop_stage(STALL_RENDER); desktop_input_pending();
        assert(stall2_record((uint32_t)(stall2_now/1000000)+2601));
        /* The lease ends: the retained damage is frame debt again, and reaches the display. */
        d.v3_lease_state=0; desktop_stage(STALL_IDLE);
        stall2_now+=2000000000ull; d.now_ns=stall2_now;
        desktop_turn_begin(stall2_now); desktop_watchdog_frame(&d,0,0);
        d.damage.count=1; desktop_watchdog_work(&d);
        assert(stall2_record((uint32_t)(stall2_now/1000000)+501));
        assert(!desk_redraw(&d)); desktop_watchdog_frame(&d,0,0);
        frames=stall2_present_count; assert(frames && !d.damage.count);
    } else if (!strcmp(which,"menu-rescan")) {
        /* fx-animfluid: every Start menu opening asks the shortcut worker
         * for a scan; its answer repainted the whole screen even when the
         * folders had not changed. Production custom_service, the worker's
         * mailbox filled by hand (no thread, no file access). */
        struct custom_worker *w=&custom_worker;
        memset(w,0,sizeof(*w)); w->desktop=&d; w->started=1;
        assert(!pthread_mutex_init(&w->lock,NULL) && !pthread_cond_init(&w->changed,NULL));
        d.sh.gate=0; d.power.state=1;   /* no new request leaves this harness */
        struct sh_folder_snapshot *a=calloc(1,sizeof(*a)),*b=calloc(1,sizeof(*b)),*c=calloc(1,sizeof(*c));
        assert(a && b && c);
        a->folders_count=SH_ROOTS; a->count=2;
        strcpy(a->entries[0].label,"Calculator"); strcpy(a->entries[0].path,"/Start/Programs/Calculator.lnk"); a->entries[0].folder=-1;
        strcpy(a->entries[1].label,"Notepad"); strcpy(a->entries[1].path,"/Start/Programs/Notepad.lnk"); a->entries[1].folder=-1;
        *b=*a; *c=*a; c->count=3;
        strcpy(c->entries[2].label,"Paint"); strcpy(c->entries[2].path,"/Start/Programs/Paint.lnk"); c->entries[2].folder=-1;
        /* 1. The session's first scan is drawn. */
        w->result=a; w->ready=1; w->result_gen=1; d.sh.custom_gen_want=1;
        custom_service(&d);
        assert(d.sh.custom==a && d.sh.custom_gen_have==1 && d.damage.count && custom_adopt_count[0]==1);
        assert(!desk_redraw(&d)); assert(!d.damage.count);
        unsigned long long first_px=d.frame_stats.scene_px;
        /* 2. The Start menu opens: a scan is asked for, the menu waits for it. */
        desk_menu_open(&d,SH_MENU_START,0,0);
        assert(d.sh.menu_gen==2 && d.sh.custom_gen_want==2);
        assert(!desk_redraw(&d)); assert(!d.damage.count && !d.cursor_dirty);
        d.frame_stats.scene_px=0;
        /* Its answer: the same folders. Nothing is repainted; the wait ends. */
        w->result=b; w->ready=1; w->result_gen=2; w->result_entries=2;
        custom_service(&d);
        assert(d.sh.custom==a && d.sh.custom_gen_have==2 && d.sh.custom_entries==2 && !w->ready && !w->result);
        assert(custom_adopt_count[1]==1 && d.sh.levels==1);
        unsigned long long same_px=0;
        for (unsigned i=0;i<d.damage.count;i++) same_px+=(unsigned long long)d.damage.boxes[i].w*d.damage.boxes[i].h;
        assert(!d.damage.count && !same_px);
        /* 3. A shortcut appeared: the answer is adopted and drawn, as before. */
        desk_menu_close(&d); desk_menu_open(&d,SH_MENU_START,0,0);
        assert(!desk_redraw(&d));
        w->result=c; w->ready=1; w->result_gen=3;
        custom_service(&d);
        assert(d.sh.custom==c && d.sh.custom_gen_have==3 && custom_adopt_count[0]==2 && d.damage.count);
        /* fx-animfluid round 3: the open menu and the taskbar are filled,
         * not the whole screen; the frame equals a full redraw. */
        d.frame_stats.scene_px=0; assert(!desk_redraw(&d));
        unsigned long long changed_px=d.frame_stats.scene_px;
        assert(changed_px && changed_px<320ull*240ull);
        stall2_full_redraw(&d,"menu-rescan changed answer");
        /* 4. An edit's answer and a failed scan are never taken for "the same". */
        assert(!custom_snapshot_same(c,c,0,SH_EDIT_ADD) && !custom_snapshot_same(c,c,-EIO,SH_EDIT_NONE));
        assert(custom_snapshot_same(c,c,0,SH_EDIT_REFRESH) && !custom_snapshot_same(NULL,c,0,0));
        assert(!desk_redraw(&d)); frames=stall2_present_count;
        /* 1024x768: what the unchanged answer cost before (the whole screen:
         * composed at 85 ns a pixel and uploaded at 45 MB/s, the trial
         * machine's rates of docs/validation/fx-t23desk.md) and costs now. */
        printf("MENU-RESCAN unchanged_answer_px=%llu changed_answer_px=%llu first_px=%llu before_px_1024x768=786432 before_t23_model_ms=%u after_px=0 after_t23_model_ms=0\n",
               same_px,changed_px,first_px,(unsigned)((786432ull*85ull+786432ull*4ull*1000ull/45ull)/1000000ull));
        desk_menu_close(&d); free(d.sh.custom); d.sh.custom=NULL; d.sh.gate=1; d.power.state=0;
    } else if (!strcmp(which,"menu-watch")) {
        /* fx-animfluid round 3: a Start menu whose folders are watched and
         * silent opens with no scan and no held key (the trial machine
         * scanned for 0.9-2.6 s at every opening and held the keyboard for
         * it). A change, a failed or missing watch keep the old behaviour.
         * Production custom_service / custom_watch_arm; the worker's
         * mailbox and the watch service are filled by hand. */
        struct custom_worker *w=&custom_worker;
        memset(w,0,sizeof(*w)); memset(&w2,0,sizeof(w2)); w->desktop=&d; w->started=1; w->watch_ops=&w2_ops;
        assert(!pthread_mutex_init(&w->lock,NULL) && !pthread_cond_init(&w->changed,NULL));
        desk_snapshot_pending=custom_snapshot_pending; desk_snapshot_current=custom_snapshot_current;
        d.sh.gate=0;
        struct sh_folder_snapshot *a=calloc(1,sizeof(*a)),*b=calloc(1,sizeof(*b)),*c=calloc(1,sizeof(*c));
        assert(a && b && c);
        w2_roots(a); a->count=2;
        strcpy(a->entries[0].label,"Calculator"); strcpy(a->entries[0].path,"/Shared/Start Menu/Calculator.lnk"); a->entries[0].folder=-1;
        strcpy(a->entries[1].label,"Notepad"); strcpy(a->entries[1].path,"/Shared/Start Menu/Notepad.lnk"); a->entries[1].folder=-1;
        *b=*a; *c=*a; c->count=3;
        strcpy(c->entries[2].label,"Paint"); strcpy(c->entries[2].path,"/Shared/Start Menu/Paint.lnk"); c->entries[2].folder=-1;
        /* 1. The worker arms the roots before it reads them: one subtree
         * watch per root, none for a root inside another, the nearest
         * existing ancestor (names only) for a root that is not there. */
        w2.missing[0]="/Profile/Favorites/Deep"; w2.missing[1]="/Profile/Favorites";
        custom_watch_arm(w,a);
        assert(w->watch.valid && w->watch.count>=6 && w->watch.count<=CUSTOM_WATCH_MAX && w2.arms==w->watch.count && !w2.rearms);
        assert(w2_watched(&w->watch,"/Shared/Start Menu",1,0) && w2_watched(&w->watch,"/Profile/Quick Launch",1,0));
        assert(w2_watched(&w->watch,"/Profile/Links",1,0) && w2_watched(&w->watch,"/Shared/Desktop",1,0));
        assert(w2_watched(&w->watch,"/Profile/Start Menu/Programs",1,0) && w2_watched(&w->watch,"/Profile",0,1));
        for (unsigned k=0;k<w->watch.count;k++) assert(strcmp(w->watch.path[k],"/Shared/Start Menu/Programs"));
        unsigned watched=w->watch.count;
        /* 2. The session's first scan is adopted and drawn. */
        w->result=a; w->ready=1; w->result_gen=0;
        custom_service(&d);
        assert(d.sh.custom==a && !w->pending && !d.sh.custom_refresh);
        assert(!desk_redraw(&d));
        /* 3. Nothing changed: the Start menu, Programs and a second opening
         * ask for no scan; no key waits (pending=0). */
        unsigned want=d.sh.custom_gen_want;
        for (unsigned round=0;round<2;round++) {
            desk_menu_open(&d,SH_MENU_START,0,0);
            assert(d.sh.levels==1 && !d.sh.menu_gen && d.sh.custom_gen_want==want && !d.sh.custom_refresh);
            assert(!desk_snapshot_pending(&d));
            struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=DU_KEY_DOWN,.value=1};
            assert(!desk_shell_typeahead(&d,&key) && !d.sh.held_count);
            custom_service(&d); assert(!w->pending && !d.sh.custom_refresh);
            assert(!desk_redraw(&d)); stall2_full_redraw(&d,"menu-watch current menu");
            desk_menu_close(&d); assert(!desk_redraw(&d));
        }
        assert(d.sh.custom_opens_current>=2 && w2.polls>=2);
        /* 4. A watched folder changed while the menu was closed: one scan
         * in the background, a second after the first sign of it. */
        stall2_now=d.now_ns=stall2_now+1000000000ull;
        w2.changed=1; custom_service(&d);
        assert(d.sh.custom_watch_due && !w->pending);
        stall2_now=d.now_ns=stall2_now+CUSTOM_WATCH_COALESCE_NS-1; custom_service(&d); assert(!w->pending);
        /* 5. The menu opens before that scan: as before, it asks for a scan
         * of its own and holds the keys until the answer. */
        desk_menu_open(&d,SH_MENU_START,0,0);
        assert(d.sh.menu_gen==want+1 && d.sh.custom_gen_want==want+1 && desk_snapshot_pending(&d));
        { struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=DU_KEY_DOWN,.value=1};
          assert(desk_shell_typeahead(&d,&key) && d.sh.held_count==1); }
        custom_service(&d); assert(w->pending && w->gen==want+1);
        assert(!desk_redraw(&d));
        /* The worker: the same roots are armed again, none opened; then its answer. */
        w->pending=0; w2.changed=0; unsigned arms=w2.arms;
        w2.missing[0]=w2.missing[1]=NULL;                 /* Favorites exists now */
        custom_watch_arm(w,c);
        assert(w->watch.valid && w->watch.count==watched && w2.rearms==watched-1 && w2.arms==arms+1 && w2.releases==1);
        assert(w2_watched(&w->watch,"/Profile/Favorites/Deep",1,0) && !w2_watched(&w->watch,"/Profile",0,1));
        w->result=c; w->ready=1; w->result_gen=want+1; w->result_entries=3;
        d.frame_stats.scene_px=0;
        custom_service(&d);
        assert(d.sh.custom==c && !desk_snapshot_pending(&d) && d.sh.levels==1 && !w->pending);
        desk_shell_menu_keys_service(&d); assert(!d.sh.held_count);
        assert(!desk_redraw(&d));
        unsigned long long fill_px=d.frame_stats.scene_px;
        assert(fill_px && fill_px<320ull*240ull);        /* the menu is filled, the screen is not repainted */
        stall2_full_redraw(&d,"menu-watch filled menu");
        desk_menu_close(&d); assert(!desk_redraw(&d));
        d.sh.custom_watch_due=0; want=d.sh.custom_gen_want;
        /* 6. The background scan when no menu asked. */
        stall2_now=d.now_ns=stall2_now+1000000000ull;
        w2.changed=1; custom_service(&d); assert(d.sh.custom_watch_due && !w->pending);
        stall2_now=d.now_ns=d.sh.custom_watch_due; custom_service(&d);
        assert(w->pending && !d.sh.custom_watch_due && d.sh.custom_gen_want==want);
        w->pending=0; w2.changed=0; custom_watch_arm(w,b);
        *b=*c; w->result=b; w->ready=1; w->result_gen=want; custom_service(&d);
        assert(d.sh.custom==c && !d.damage.count && !w->pending);   /* the same folders: nothing drawn */
        desk_menu_open(&d,SH_MENU_START,0,0); assert(!d.sh.menu_gen && !d.sh.custom_refresh);
        desk_menu_close(&d); assert(!desk_redraw(&d));
        /* 7. An input of the scan changed (a toolbar folder): not current. */
        strcpy(d.sh.cfg.toolbar_folder[0],"/Shared/Tools");
        desk_menu_open(&d,SH_MENU_START,0,0); assert(d.sh.menu_gen && d.sh.custom_refresh);
        desk_menu_close(&d); d.sh.cfg.toolbar_folder[0][0]=0; d.sh.custom_refresh=0; d.sh.custom_gen_want=d.sh.custom_gen_have;
        desk_menu_open(&d,SH_MENU_START,0,0); assert(!d.sh.menu_gen); desk_menu_close(&d);
        /* 8. A failed watch is not trusted and schedules no scan. */
        stall2_now=d.now_ns=stall2_now+1000000000ull;
        w2.changed=-EIO; custom_service(&d);
        assert(!w->watch.valid && !d.sh.custom_watch_due && !w->pending);
        desk_menu_open(&d,SH_MENU_START,0,0); assert(d.sh.menu_gen && d.sh.custom_refresh);
        desk_menu_close(&d); d.sh.custom_refresh=0; d.sh.custom_gen_want=d.sh.custom_gen_have; w2.changed=0;
        /* 9. A root that cannot be watched (no permission, or only a
         * volume-wide watch): the set is not valid, every opening scans. */
        struct sh_folder_snapshot *e=calloc(1,sizeof(*e)); assert(e); w2_roots(e);
        w2.refused="/Shared/Desktop"; w2.refusal=-EOPNOTSUPP; w->watch.count=0;   /* forget the old set: every root is opened */
        custom_watch_arm(w,e);
        assert(!w->watch.valid);
        desk_menu_open(&d,SH_MENU_START,0,0); assert(d.sh.menu_gen && d.sh.custom_refresh);
        desk_menu_close(&d); d.sh.custom_refresh=0;
        /* 10. More roots than watches: not valid either. */
        for (unsigned k=0;k<CFG_TOOLBARS;k++) snprintf(e->folders[SH_ROOT_CUSTOM+k],CFG_PATH_MAX,"/Tools/Bar%u",k);
        w2.refused=NULL; w->watch.count=0; custom_watch_arm(w,e);
        assert(!w->watch.valid && w->watch.count<=CUSTOM_WATCH_MAX);
        assert(custom_watch_covers("/A/B","/a/b/c") && custom_watch_covers("/A/B","/A/B") && !custom_watch_covers("/A/B","/A/Bc") &&
               custom_watch_covers("/","/x") && !custom_watch_covers("/A/B/C","/A/B"));
        /* 11. fx-startmenu: the user's own Start Menu root (a setup's root
         * shortcut, "Utility Sierra") is watched as a subtree that also
         * covers the user's Programs (one watch, as for All Users). */
        w2_roots(e); for (unsigned k=0;k<CFG_TOOLBARS;k++) e->folders[SH_ROOT_CUSTOM+k][0]=0;
        strcpy(e->folders[SH_ROOT_USER_START],"/Profile/Start Menu");
        w->watch.count=0; custom_watch_arm(w,e);
        assert(w->watch.valid && w2_watched(&w->watch,"/Profile/Start Menu",1,0));
        for (unsigned k=0;k<w->watch.count;k++) assert(strcmp(w->watch.path[k],"/Profile/Start Menu/Programs"));
        printf("MENU-WATCH watched=%u opens_without_scan=3 fill_px=%llu screen_px=76800 arms=%u rearms=%u polls=%u\n",
               watched,fill_px,w2.arms,w2.rearms,w2.polls);
        free(e); d.sh.custom=NULL; free(c);   /* a and b were freed when their successors were adopted */
        desk_snapshot_pending=NULL; desk_snapshot_current=NULL; d.sh.gate=1;
        frames=stall2_present_count;
    } else if (!strcmp(which,"startup")) {
        /* fx-animfluid: the two session-start records of the trial machine
         * (boot 47: "stall stage=idle worker=idle/idle no_frame_ms=549/1098
         * ... work_pending=1 wait=unknown"). The desktop thread was not
         * idle: it had not reached its first turn (the Registry Checker
         * request held it for 1005 ms) and its first frame was owed. The
         * request now runs on a worker (recovery_daily_test.c); a start that
         * blocks is named as one, with its step; a start that does not block
         * and the concealed, idle desktop after it leave no record. */
        uint32_t base=7000u; char line[512];
        desktop_watchdog_arm(&d);
        __atomic_store_n(&desktop_watchdog.frame_ms,base,__ATOMIC_RELEASE);
        __atomic_store_n(&desktop_watchdog.work,1,__ATOMIC_RELEASE);   /* wallpaper_load */
        desktop_startup_wait("recovery-start");
        records+=stall2_record(base+400u);                             /* an ordinary start */
        assert(desktop_stall_record(base+549u,line,sizeof(line))>0);   /* a blocked one */
        assert(strstr(line,"stall stage=startup ") && strstr(line," wait=recovery-start "));
        assert(!strstr(line,"stage=idle") && !strstr(line,"wait=unknown"));
        /* The first turn: a frame is composed (behind the logon screen). */
        stall2_now=d.now_ns=(uint64_t)(base+560u)*1000000ull;
        desktop_turn_begin(stall2_now);
        desktop_startup_wait("late");   /* outside the start it names nothing */
        assert(strcmp(__atomic_load_n(&desktop_watchdog.wait,__ATOMIC_ACQUIRE),"late"));
        d.damage.count=1; d.damage.boxes[0]=(struct desk_box){0,0,320,240}; desktop_watchdog_work(&d);
        assert(!desk_redraw(&d)); desktop_watchdog_frame(&d,0,0); desktop_stage(STALL_IDLE);
        frames=stall2_present_count; assert(frames);
        /* Concealed and idle until LOGON activates the session: turns with
         * nothing due (clock, workers' mailboxes), sampled every 100 ms. */
        for (unsigned turn=0;turn<30;turn++) {
            stall2_now=d.now_ns=(uint64_t)(base+1000u+turn*1000u)*1000000ull;
            desktop_turn_begin(stall2_now); desktop_watchdog_work(&d);
            errno=0; desktop_watchdog_frame(&d,d.presents,-1); desktop_stage(STALL_IDLE);
            for (unsigned ms=100;ms<1000;ms+=100) records+=stall2_record((uint32_t)(stall2_now/1000000)+ms);
        }
        stall2_no_false(which,records);
        /* The start's own record. */
        const uint64_t step[5]={1200000000ull,1500000000ull,1650000000ull,1700000000ull,1702000000ull};
        assert(desk_startup_line(line,sizeof(line),1000000000ull,step)>0);
        assert(!strcmp(line,"[desktop] startup entry_ms=200 shell_ms=300 services_ms=150 display_ms=50 recovery_ms=2 total_ms=702\n"));
        printf("STARTUP %s",line);
    } else {
        assert(!strcmp(which,"ownership"));
        stall2_busy=1;
        /* Sixty seconds of retained damage with delayed background turns,
         * one per second (the compositor's own retry deadline is 100 ms).
         * Real redraw establishes EBUSY; normal loop functions service it. */
        for (unsigned turn=0;turn<60;turn++) {
            stall2_now=d.now_ns=(uint64_t)(1000+turn*1000)*1000000ull;
            desktop_turn_begin(stall2_now);
            d.damage.count=1; desktop_watchdog_work(&d);
            int result=desk_redraw(&d); assert(result==-1 && errno==EBUSY);
            desktop_watchdog_frame(&d,d.presents,result); desktop_stage(STALL_IDLE);
            for (unsigned t=100;t<1000;t+=100) records+=stall2_record((uint32_t)(stall2_now/1000000)+t);
        }
        stall2_no_false(which,records);
        /* A resumed attempt which really blocks is still diagnosed. */
        desktop_watchdog_render(1);
        assert(stall2_record((uint32_t)(stall2_now/1000000)+501));
        /* Ownership return: the retained damage really reaches the display. */
        stall2_busy=0; stall2_now+=1000000000ull; d.now_ns=stall2_now;
        desktop_turn_begin(stall2_now); desktop_watchdog_work(&d);
        assert(!desk_redraw(&d)); desktop_watchdog_frame(&d,0,0);
        frames=stall2_present_count; assert(frames && !d.damage.count);
        d.damage.count=1; desktop_watchdog_work(&d); desktop_stage(STALL_RENDER);
        assert(stall2_record((uint32_t)(stall2_now/1000000)+501));
        /* Repeated non-ownership errors must never hide a genuine stall. */
        const int errors[]={EIO,EAGAIN};
        for (unsigned e=0;e<2;e++) {
            stall2_error=errors[e];
            for (unsigned k=0;k<=DESK_REFUSED_FRAMES;k++) {
                assert(desk_redraw(&d)==-1 && errno==errors[e]);
                desktop_watchdog_frame(&d,0,-1); assert(errno==errors[e]);
            }
            assert(desk_display_refused(&d));
            assert(stall2_record((uint32_t)(stall2_now/1000000)+601));
        }
    }
    printf("PASS fx-deskstall2 %s: false_stalls=%u recovery_presents=%u real_stall_detected=1\n",which,records,frames);
    settings_reload_pending=0; desk_render_release(&d); free(d.pixels); sh_icons_free(&d);
    memset(&desktop_watchdog,0,sizeof(desktop_watchdog));
}

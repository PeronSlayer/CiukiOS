/* SPDX-License-Identifier: MIT */
#define WM_NO_MAIN 1
#include "window_model_test.c"

static void episodes(void)
{
    struct lr_state s={0}; unsigned drive=0;
    const uint64_t capacity=512*LR_MIB, threshold=lr_disk_threshold(capacity);
    assert(threshold==capacity/10);
    assert(lr_disk_threshold(0)==0);
    assert(lr_disk_threshold(256*LR_MIB)==256*LR_MIB/10);
    assert(lr_disk_threshold(510*LR_MIB)==510*LR_MIB/10);
    assert(lr_disk_threshold(512*LR_MIB+1)==(512*LR_MIB+1)/20);
    assert(lr_disk_threshold(1024*LR_MIB)==1024*LR_MIB/20);
    assert(lr_disk_threshold(2048*LR_MIB)==2048*LR_MIB/40);
    assert(lr_disk_threshold(4096*LR_MIB)==4096*LR_MIB*12/1000);
    assert(lr_disk_threshold(8192*LR_MIB)==8192*LR_MIB*6/1000);
    assert(lr_disk_threshold(16384*LR_MIB)==16384*LR_MIB*3/1000);
    assert(lr_disk_threshold(32768*LR_MIB)==32768*LR_MIB*2/1000);
    assert(lr_disk_threshold(UINT64_MAX)==UINT64_MAX/1000);
    lr_disk_sample(&s,2,1,1,1,capacity,threshold); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,threshold-1);
    assert(lr_next(&s,0,0,0,&drive)==LR_NONE);
    assert(lr_next(&s,1,1,0,&drive)==LR_NONE);
    assert(lr_next(&s,1,0,1,&drive)==LR_NONE);
    assert(lr_next(&s,1,0,0,&drive)==LR_LOW_DISK && drive==2);
    s.disks[2].pending=0;
    for (unsigned i=0;i<100;i++) lr_disk_sample(&s,2,1,1,1,capacity,threshold+(i&1));
    assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,0); assert(s.disks[2].pending==LR_FULL_DISK);
    s.disks[2].pending=0;
    lr_disk_sample(&s,2,1,1,1,capacity,0); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,LR_MIB);
    lr_disk_sample(&s,2,1,1,1,capacity,0); assert(s.disks[2].pending==LR_FULL_DISK);
    lr_disk_sample(&s,2,1,1,1,capacity,threshold+threshold/10);
    assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,threshold-1); assert(lr_pending(&s));
    lr_disk_sample(&s,2,1,1,0,capacity,0);
    assert(lr_pending(&s) && lr_next(&s,1,0,0,&drive)==LR_NONE);
    lr_disk_sample(&s,2,1,1,1,capacity,threshold-1);
    assert(lr_next(&s,1,0,0,&drive)==LR_LOW_DISK);
    lr_disk_sample(&s,2,1,0,1,capacity,0); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,0,capacity,0); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,0,0); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,capacity+1); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,0);
    lr_disk_sample(&s,2,2,1,1,capacity,capacity); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,2,1,1,capacity,0);
    lr_disk_sample(&s,2,2,1,1,capacity,2*LR_MIB);
    assert(lr_next(&s,1,0,0,&drive)==LR_LOW_DISK); /* full recovered before display */
    s.disks[2].pending=0; s.disks[2].low_shown=1;
    /* fx-uiperf: low free RAM alone (the ledger's pressure) is no notice:
     * Windows 98 warns only when the swap file cannot grow. */
    struct ciuki_resource_status m={.version=4,.size=sizeof(m),.low_pages=1024,.high_pages=2048,
        .commit_available_pages=4096,.pressure=1,.interactive=1};
    lr_memory_sample(&s,&m); assert(!s.memory_pending && !s.memory_active);
    assert(lr_next(&s,1,0,0,&drive)==LR_NONE);
    m.commit_available_pages=1000; lr_memory_sample(&s,&m); assert(s.memory_pending && s.memory_active);
    assert(lr_next(&s,1,0,0,&drive)==LR_MEMORY);
    s.memory_pending=0;
    m.pressure=0; m.commit_available_pages=1500; lr_memory_sample(&s,&m);
    assert(s.memory_active && !s.memory_pending);
    m.commit_available_pages=1024; lr_memory_sample(&s,&m); assert(!s.memory_pending);
    m.commit_available_pages=2048; lr_memory_sample(&s,&m); assert(s.memory_active);
    m.commit_available_pages=2049; lr_memory_sample(&s,&m); assert(!s.memory_active);
    m.commit_available_pages=-1; lr_memory_sample(&s,&m); assert(s.memory_pending);
    m.commit_available_pages=4096; lr_memory_sample(&s,&m); assert(!s.memory_pending);
    {
        /* fx-uiperf: trial upd13t boot 159 (ledger usable 126816: low 3963,
         * high 7926). Half-Life's load took the headroom below one extent
         * while the swap file grew from 4096 to 8192 slots (1 GiB maximum,
         * 55 GB free); one sample saw 3900 pages, during the full-screen
         * game. The notice opened after the crash dialog closed, with the
         * dead game's commit still counted (7900) and 70463 pages free 4.6 s
         * later. A notice not yet shown goes with the first sample that is no
         * longer critical. */
        struct lr_state t={0};
        struct ciuki_resource_status h={.version=4,.size=sizeof(h),.low_pages=3963,.high_pages=7926,
            .commit_available_pages=24399,.interactive=1};
        lr_memory_sample(&t,&h); assert(lr_next(&t,1,0,0,&drive)==LR_NONE);
        h.commit_available_pages=3900; h.fullscreen=1; lr_memory_sample(&t,&h);
        assert(lr_next(&t,1,1,0,&drive)==LR_NONE);   /* not over a full-screen game */
        h.commit_available_pages=7900; h.fullscreen=0; lr_memory_sample(&t,&h);
        assert(lr_next(&t,1,0,0,&drive)==LR_NONE);   /* the parent opened "Out of memory" here */
        h.commit_available_pages=70463; lr_memory_sample(&t,&h);
        assert(lr_next(&t,1,0,0,&drive)==LR_NONE && !t.memory_active);
        /* With the kernel's growable swap the same moment reads 3900 pages
         * plus the 1008 MiB the file could still add (pager_test.c). */
        h.commit_available_pages=3900+258048; lr_memory_sample(&t,&h); assert(!t.memory_pending);
        /* A swap file that cannot grow (disk full: growth refused) warns. */
        h.commit_available_pages=3900; lr_memory_sample(&t,&h);
        assert(lr_next(&t,1,0,0,&drive)==LR_MEMORY);
        printf("PASS fx-uiperf memory notice: boot 159 sequence silent, a swap file that cannot grow warns\n");
    }
    {
        /* fx-uiperf round 3 (review finding 1, probe uiperfrev/lr_probe.c):
         * a critical sample while the notice cannot open (a motion, a menu),
         * then a sample between the low and high marks, then critical again
         * with the desktop idle. Round 2 dropped the unshown notice but kept
         * `memory_active`, so neither later critical sample raised it. */
        struct lr_state t={0};
        struct ciuki_resource_status h={.version=4,.size=sizeof(h),.low_pages=3963,.high_pages=7926,
            .commit_available_pages=3000,.interactive=1};
        lr_memory_sample(&t,&h); assert(lr_next(&t,1,0,1,&drive)==LR_NONE);   /* busy: not shown */
        h.commit_available_pages=4100; lr_memory_sample(&t,&h);                 /* above low, below high */
        assert(!t.memory_pending && !t.memory_active);
        h.commit_available_pages=3000; lr_memory_sample(&t,&h);
        assert(lr_next(&t,1,0,0,&drive)==LR_MEMORY);                            /* raised again */
        t.memory_pending=0;                                                     /* shown (shell.c ack) */
        h.commit_available_pages=4100; lr_memory_sample(&t,&h); assert(t.memory_active && !t.memory_pending);
        h.commit_available_pages=2000; lr_memory_sample(&t,&h);
        assert(lr_next(&t,1,0,0,&drive)==LR_NONE);                              /* shown: hysteresis kept */
        h.commit_available_pages=7927; lr_memory_sample(&t,&h); assert(!t.memory_active);
        h.commit_available_pages=2000; lr_memory_sample(&t,&h); assert(lr_next(&t,1,0,0,&drive)==LR_MEMORY);
        printf("PASS fx-uiperf round 3 memory notice: an unshown notice re-arms, a shown one keeps its hysteresis\n");
    }
    struct ciuki_proc_record records[5]={0};
    for (unsigned i=0;i<5;i++) {
        records[i]=(struct ciuki_proc_record){.version=1,.size=sizeof(records[i]),.state=CIUKI_PROC_LIVE,
            .resident_pages=(i+1)*10,.pid=i+1};
        strcpy(records[i].name,"Program");
    }
    records[4].state=CIUKI_PROC_ZOMBIE;
    lr_largest(&s,records,5);
    assert(s.largest_count==3 && s.largest[0].resident_pages==40 && s.largest[2].resident_pages==20);
}
static unsigned sample_mode, volume_queries, space_queries;
static int sample_query(void *ctx,unsigned request,void *out,unsigned bytes)
{
    (void)ctx;
    if (request==MEDIA_GET_VOLUME) {
        struct ciuki_media_volume *v=out; volume_queries++;
        assert(bytes==sizeof(*v) && v->drive!=2 && !v->flags && !v->generation);
        if (sample_mode==3) return -EIO;
        v->flags=sample_mode==1 ? CIUKI_MEDIA_REMOVABLE : 0; return 0;
    }
    assert(request==MEDIA_GET_SPACE);
    struct ciuki_media_space *sp=out; space_queries++;
    assert(bytes==sizeof(*sp) && !sp->flags && !sp->cluster_bytes && !sp->free_clusters && !sp->total_clusters);
    if (sample_mode==3) return -EIO;
    sp->cluster_bytes=4096; sp->total_clusters=131072; sp->free_clusters=1;
    if (sample_mode==2) sp->flags=CIUKI_MEDIA_SPACE_COUNTING;
    if (sample_mode==4) sp->free_clusters=UINT32_MAX;
    fflush(stdout);
    return 0;
}
static void sampling(void)
{
    struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
    struct lr_disk_sample sp;
    lr_read_space(&sp,2,&state,sample_query,NULL);
    assert(sp.fixed && sp.valid && sp.capacity==512*LR_MIB && sp.available==4096 && !volume_queries);
    state.type[3]=CIUKI_MEDIA_OPTICAL;
    lr_read_space(&sp,3,&state,sample_query,NULL); assert(!sp.fixed && space_queries==1);
    state.type[3]=CIUKI_MEDIA_USB;
    lr_read_space(&sp,3,&state,sample_query,NULL); assert(!sp.fixed && space_queries==1);
    state.type[3]=CIUKI_MEDIA_USB_QUARANTINED;
    lr_read_space(&sp,3,&state,sample_query,NULL); assert(!sp.fixed && space_queries==1);
    state.type[3]=0; sample_mode=1;
    lr_read_space(&sp,3,&state,sample_query,NULL); assert(!sp.fixed && space_queries==1);
    sample_mode=2; lr_read_space(&sp,2,&state,sample_query,NULL); assert(sp.fixed && !sp.valid);
    sample_mode=3; lr_read_space(&sp,2,&state,sample_query,NULL); assert(sp.fixed && !sp.valid);
    sample_mode=4; lr_read_space(&sp,2,&state,sample_query,NULL); assert(sp.fixed && !sp.valid);
}
static char cleanup_argument[32];
static int cleanup_launch(struct desktop *desktop,const struct desk_program *program)
{
    assert(!strcmp(program->name,"files"));
    snprintf(cleanup_argument,sizeof(cleanup_argument),"%s",desktop->launch_arg); return 4321;
}
static void delivery(unsigned mode)
{
    wm_begin(mode,1);
    struct lr_state *s=&d.sh.lowres;
    s->memory.interactive=1;
    lr_disk_sample(s,3,1,1,1,512*LR_MIB,LR_MIB);
    s->memory.fullscreen=1;
    desk_shell_lowres_present(&d); assert(!d.sh.notification.active && !d.sh.confirm);
    s->memory.fullscreen=0; d.v3_lease_state=1;
    desk_shell_lowres_present(&d); assert(!d.sh.notification.active);
    d.v3_lease_state=0; s->memory.interactive=0;
    desk_shell_lowres_present(&d); assert(!d.sh.notification.active);
    s->memory.interactive=1;
    desk_shell_lowres_present(&d);
    assert(d.sh.notification.active && d.sh.confirm==SH_CONFIRM_CLEANUP && s->notice_drive==3);
    assert(strstr(d.sh.message_text,"Drive D:") && !s->disks[3].pending);
    wm_frame("low space balloon and Cleanup notice");
    /* Enter on the actionable notice launches Files (fx-notify review: the
     * focused notice keeps its keys); then, with no window focused, Esc
     * dismisses the balloon. */
    d.launch=cleanup_launch; cleanup_argument[0]=0;
    tap(DU_KEY_ENTER);
    assert(!strcmp(cleanup_argument,"--cleanup=D"));
    assert(!d.sh.confirm);
    if (d.focus<0) tap(DU_KEY_ESC);
    for (unsigned k=0;k<4;k++) { d.now_ns+=40000000ull; desk_shell_tick(&d); }
    assert(!d.sh.notification.active);
    desk_shell_lowres_present(&d); assert(!d.sh.notification.active);
    wm_frame("Cleanup action queued");
    lr_disk_sample(s,2,1,1,1,512*LR_MIB,0);
    desk_shell_lowres_present(&d); assert(d.sh.confirm==SH_CONFIRM_CLEANUP);
    cleanup_argument[0]=0;
    struct desk_box content=desk_content(&d.clients[d.focus]);
    click(content.x+content.w-230,content.y+content.h-22,CIUKI_BUTTON_LEFT);
    assert(!strcmp(cleanup_argument,"--cleanup=C"));
    assert(!d.sh.confirm);
    if (d.focus<0) tap(DU_KEY_ESC);   /* fx-notify review: the balloon, once no window has the focus */
    for (unsigned k=0;k<4;k++) { d.now_ns+=40000000ull; desk_shell_tick(&d); }
    assert(!d.sh.notification.active);
    s->memory=(struct ciuki_resource_status){.version=4,.size=sizeof(s->memory),.interactive=1,
        .low_pages=1024,.high_pages=2048,.commit_available_pages=-1};
    lr_memory_sample(s,&s->memory);
    s->largest_count=1; strcpy(s->largest[0].name,"Big Program"); s->largest[0].resident_pages=4096;
    d.saver_active=1; desk_shell_lowres_present(&d); assert(s->memory_pending);
    d.saver_active=0; desk_shell_lowres_present(&d);
    assert(!s->memory_pending && !strcmp(d.sh.message_title,"Out of memory"));
    assert(strstr(d.sh.message_text,"Big Program: 16.0 MB resident")||strstr(d.sh.message_text,"Big Program: 16,0 MB resident"));
    wm_frame("Out of memory with largest programs");
    tap(DU_KEY_ESC); tap(DU_KEY_ESC);
    lr_memory_sample(s,&s->memory); desk_shell_lowres_present(&d);
    assert(!d.sh.notification.active && !s->memory_pending);
    wm_end();
}
/* Full production input/IPC and compositing paths for DOS and Win32. */
static void foreground_notice(unsigned mode, int win32, int kind)
{
    wm_begin(mode,1);
    int foreground=win32 ? wm_v3_window(DESK_V3_OVERLAPPED,-1,12,54,180,100) :
        app_open("dosbox",180,100,12,54)->slot;
    assert(foreground>=0); desk_focus(&d,foreground);
    struct desk_client *app=&d.clients[foreground];
    int channel=win32 ? d.clients[v3_root].channel : app->channel;
    for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    fake_sent=0;
    key(0x1e,1); /* The notice must not synthesize a release of held input. */
    int notice=-1;
    struct lr_state *s=&d.sh.lowres; s->memory.interactive=1;
    if (kind==LR_LOW_DISK || kind==LR_FULL_DISK) {
        lr_disk_sample(s,2,1,1,1,512*LR_MIB,kind==LR_FULL_DISK ? 0 : LR_MIB);
        desk_shell_lowres_present(&d);
    } else if (kind==LR_MEMORY) {
        s->memory_pending=1; desk_shell_lowres_present(&d);
    } else if (kind==4) {
        d.autoplay_fs=&wm_vfs; assert(!desk_autoplay_prepare(&d));
        app->awaiting_frame=app->launch_frame_pending=0;
        struct desk_autoplay *a=&d.sh.autoplay;
        a->phase=AP_READY; a->saved=-1; a->active.drive=3;
        a->active.generation=a->seen[3]=1;
        snprintf(a->content.root,sizeof(a->content.root),"/mnt/d");
        desk_autoplay_service(&d); assert(a->open);
        for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_AUTOPLAY) notice=i;
    }
    else desk_shell_notice(&d,"Service error","An asynchronous service failed.",1);
    if (notice<0) for (int i=0;i<DESK_CLIENTS;i++)
        if (d.clients[i].window && d.clients[i].internal==DESK_INTERNAL_MESSAGE) notice=i;
    assert(notice>=0 && d.focus==foreground && d.keys[0x1e]);
    struct desk_client *n=&d.clients[notice];
    assert(!n->minimized && !n->owner_id && !n->flash && n->tray_flash && n->notice_flash_ns);
    assert(n->order<app->order && desk_modal_target(&d,foreground)==foreground);
    struct desk_box button=desk_task_button(&d,notice); assert(button.w>0 && button.h>0);
    wm_frame("background notice below foreground");
    tap(DU_KEY_ENTER); tap(DU_KEY_ESC); key(0x1e,0);
    assert(d.focus==foreground && n->window && (kind!=4 || !d.sh.autoplay.want_commit));
    for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    unsigned held=0, enter=0, escape=0;
    for (unsigned i=0;i<fake_sent;i++) {
        struct desk_packet packet; assert(desk_parse(&fake_messages[i],0,NULL,&packet));
        if (packet.opcode!=DESK_KEY) continue;
        assert(fake_destinations[i]==channel);
        if (win32) assert(packet.window_id==app->v3_id && packet.generation==app->v3_generation);
        if (packet.event.code==0x1e) { assert(packet.event.value==(held==0)); held++; }
        if (packet.event.code==DU_KEY_ENTER) { assert(packet.event.value==(enter==0)); enter++; }
        if (packet.event.code==DU_KEY_ESC) { assert(packet.event.value==(escape==0)); escape++; }
    }
    assert(held==2 && enter==2 && escape==2);
    d.now_ns=n->notice_flash_ns; desk_shell_tick(&d);
    assert(!n->tray_flash && !n->flash && d.focus==foreground); wm_frame("notice taskbar flash off");
    d.now_ns=n->notice_flash_ns; desk_shell_tick(&d);
    assert(n->tray_flash && !n->flash && d.focus==foreground); wm_frame("notice taskbar flash on");
    if (kind==5) /* An exposed caption also activates the notice directly. */
        click(n->frame.x+n->frame.w-80,n->frame.y+DESK_TITLE/2,CIUKI_BUTTON_LEFT);
    else click(button.x+button.w/2,button.y+button.h/2,CIUKI_BUTTON_LEFT);
    assert(d.focus==notice && !n->flash && !n->tray_flash && !n->notice_flash_ns && n->order>app->order);
    wm_frame("user activates notice");
    tap(DU_KEY_ESC); if (d.sh.notification.active) tap(DU_KEY_ESC);
    if (kind==LR_LOW_DISK || kind==LR_FULL_DISK) {
        assert(d.focus==foreground);
        struct desk_box tray=desk_shell_tray_icon_box(&d,SH_TRAY_NOTIFICATION);
        click(tray.x+tray.w/2,tray.y+tray.h/2,CIUKI_BUTTON_LEFT);
        /* fx-notify: the tray icon opens the notification history; its
         * newest entry (the low disk notice) reopens the Disk Cleanup prompt. */
        assert(d.sh.notify_history_open);
        int panel_w=(int)d.width-8<320 ? (int)d.width-8 : 320, hx=tray.x+tray.w-panel_w;
        if (hx<0) hx=0;
        click(hx+60,DESK_TOPBAR+SH_TRAY_GAP+50,CIUKI_BUTTON_LEFT);
        assert(d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_MESSAGE &&
            !d.clients[d.focus].notice_flash_ns && d.sh.confirm==SH_CONFIRM_CLEANUP);
        tap(DU_KEY_ESC);
    }
    if (kind==4) desk_autoplay_stop(&d);
    wm_end();
}
static void menu_notice(unsigned mode)
{
    wm_begin(mode,1);
    int foreground=app_open("dosbox",180,100,12,54)->slot;
    desk_menu_open(&d,SH_MENU_START,0,0);
    assert(d.menu_open && d.focus<0 && d.menu_focus==foreground);
    desk_shell_notice(&d,"Service error","A delayed error during a menu command.",1);
    assert(d.menu_open && d.sh.levels && d.focus<0 && d.menu_focus==foreground);
    wm_frame("service notice preserves menu command");
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_MESSAGE)
        desk_drop_client(&d,i);
    assert(d.menu_open && d.focus<0); /* disappearance cannot activate a program either */
    desk_menu_close(&d); assert(d.focus==foreground);
    wm_end();
}
/* This scenario needs a real displayed file: accepted Delete requests validate
 * their captured identity before opening the confirmation. Other window-model
 * scenarios keep the shared empty, read-only Desktop fixture. */
static int confirmation_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    if (!strcmp(path,DESK_FOLDER)) {
        struct fm_meta meta={.type=FM_FILE};
        return emit("delete-me.txt",&meta,arg);
    }
    return vfs_list(ctx,path,flags,emit,arg);
}
static int confirmation_stat(void *ctx, const char *path, struct fm_meta *meta)
{
    if (!strcmp(path,DESK_FOLDER "/delete-me.txt")) {
        *meta=(struct fm_meta){.type=FM_FILE}; return 0;
    }
    return vfs_stat(ctx,path,meta);
}
/* A delayed service failure must not answer or replace a user's question. */
static void confirmation_notice(unsigned mode, int yes)
{
    wm_begin(mode,1);
    desk_folder_destroy(&d);
    struct fm_vfs fs=wm_vfs; fs.list=confirmation_list; fs.stat_path=confirmation_stat;
    assert(!desk_folder_init(&d,&fs));
    int owner=app_open("files",180,100,12,54)->slot;
    char *paths[]={DESK_FOLDER "/delete-me.txt"};
    assert(!desk_folder_delete_request(&d,paths,1,0));
    int question=d.focus; uint32_t id=d.clients[question].window_id;
    assert(d.sh.confirm==SH_CONFIRM_DELETE && d.clients[question].owner_id==d.clients[owner].window_id);
    assert(d.sh.folder->pending_count==1);
    assert(d.sh.folder->pending_items[0].known &&
           d.sh.folder->pending_items[0].meta.type==FM_FILE &&
           !strcmp(d.sh.folder->pending_items[0].path,paths[0]));
    char text[320]; snprintf(text,sizeof(text),"%s",d.sh.message_text);
    desk_shell_notice(&d,"Service error","A delayed launch failed.",1);
    desk_shell_notice_dialog(&d,"Restart CiukiOS","A delayed restart request.",DU_DLG_ICON_INFO,2,700,9,NULL);
    desk_shell_notice(&d,"Service info","Another delayed result.",0);
    desk_shell_tick(&d);
    assert(d.focus==question && d.clients[question].window_id==id && d.sh.confirm==SH_CONFIRM_DELETE);
    assert(!strcmp(text,d.sh.message_text) && d.sh.folder->pending_count==1 && !d.v3_dialog_kind);
    assert(d.sh.notice_count==3 && desk_modal_target(&d,owner)==question);
    wm_frame("service results preserve Delete confirmation");
    /* Yes queues the deletion; No leaves the worker idle. */
    if (yes) {
        struct desk_box b=desk_content(&d.clients[question]);
        assert(desk_internal_click(&d,question,b.x+b.w-130,b.y+b.h-22));
    } else tap(DU_KEY_ESC);
    assert(!d.sh.confirm && !d.sh.folder->pending_count);
    assert(!!d.sh.folder->busy==!!yes && d.focus==owner);
    desk_shell_tick(&d);
    assert(d.focus==owner && d.sh.notice_count==2 && !strcmp(d.sh.message_title,"Service error"));
    int notice=-1;
    for (int k=0;k<DESK_CLIENTS;k++) if (d.clients[k].internal==DESK_INTERNAL_MESSAGE) notice=k;
    assert(notice>=0 && !d.clients[notice].owner_id && d.clients[notice].tray_flash && !d.clients[notice].flash);
    desk_drop_client(&d,notice); desk_shell_tick(&d);
    assert(d.focus==owner && d.v3_dialog_kind==2 && d.v3_dialog_pid==700 && d.v3_restart_flags==9);
    for (int k=0;k<DESK_CLIENTS;k++) if (d.clients[k].internal==DESK_INTERNAL_MESSAGE) desk_drop_client(&d,k);
    desk_shell_tick(&d); assert(!d.v3_dialog_kind && !strcmp(d.sh.message_title,"Service info"));
    assert(!d.sh.notice_count && d.focus==owner);
    wm_frame("queued notices retain independent action state");
    wm_end();
}
/* fx-welcomefocus: the logon Welcome window started after the user's program
 * (the self-test DOS window, a Run dialog) stays behind it with a flashing
 * button; with nothing focused it is activated as before. */
static void startup_window(unsigned mode, int busy)
{
    wm_begin(mode,1);
    int foreground=busy ? app_open("dosbox",180,100,12,54)->slot : -1;
    if (!busy) d.focus=-1;
    desk_launch_origin(&d,DESK_LAUNCH_STARTUP,NULL);
    assert(!desk_task_launch(&d,"files","/mnt/d"));
    struct fake_app *a=last_app; app_spawned(a); app_create_window(a);
    int w=a->slot;
    assert(w>=0 && d.clients[w].launch_origin==DESK_LAUNCH_STARTUP);
    if (busy) assert(d.focus==foreground && d.clients[w].order<d.clients[foreground].order && d.clients[w].tray_flash && !d.clients[w].flash);
    else assert(d.focus==w && !d.clients[w].flash && !d.clients[w].tray_flash);
    wm_frame("logon window shown without taking the foreground");
    wm_end();
}
static void late_autoplay_window(unsigned mode, int win32, int exclusive)
{
    wm_begin(mode,1);
    int foreground=app_open("dosbox",180,100,12,54)->slot;
    uint32_t pid=d.clients[foreground].pid;
    struct fake_app *a=NULL;
    /* Begin the launch before the foreground application becomes exclusive. */
    if (win32) {
        v3_peer(take_fd()); d.clients[v3_root].launch_origin=DESK_LAUNCH_AUTOPLAY;
    } else {
        desk_launch_origin(&d,DESK_LAUNCH_AUTOPLAY,NULL);
        assert(!desk_task_launch(&d,"files","/mnt/d")); a=last_app; app_spawned(a);
    }
    key(0x1e,1);
    d.sh.lowres.memory.fullscreen=!exclusive;
    if (exclusive) { d.v3_lease_state=1; d.v3_lease_pid=pid; d.v3_lease_window=d.clients[foreground].window_id; }
    int notice;
    if (win32) notice=wm_v3_window(DESK_V3_OVERLAPPED,-1,220,70,180,100);
    else { app_create_window(a); notice=a->slot; }
    assert(notice>=0 && d.clients[notice].launch_origin==DESK_LAUNCH_AUTOPLAY);
    assert(d.focus==foreground && d.keys[0x1e] && d.clients[notice].order<d.clients[foreground].order);
    assert(d.clients[notice].tray_flash && !d.clients[notice].flash && d.clients[notice].notice_flash_ns && d.v3_lease_state==(unsigned)exclusive);
    if (win32) {
        wm_v3_activate(notice,1);
        assert(d.focus==foreground && d.keys[0x1e] && d.v3_lease_state==(unsigned)exclusive);
    }
    d.sh.lowres.memory.fullscreen=d.v3_lease_state=0;
    key(0x1e,0); wm_frame("late AutoPlay window is shown without activation");
    struct desk_box button=desk_task_button(&d,notice);
    click(button.x+button.w/2,button.y+button.h/2,CIUKI_BUTTON_LEFT);
    assert(d.focus==notice && !d.clients[notice].flash && !d.clients[notice].tray_flash && !d.clients[notice].notice_flash_ns);
    wm_end();
}

/* fx-instfocus: acc-installers inno2/inno3 (QEMU, 2026-11-20). The logon
 * Welcome window holds the focus when the installer CD arrives, so the
 * AutoPlay prompt is shown below it; the installer started from Run shows its
 * MessageBox, which the desktop focuses. The prompt's attention must stay on
 * its taskbar button (three highlights, then steady: Windows' FLASHW_TRAY with
 * ForegroundFlashCount 3); before, its caption was inverted every 500 ms for
 * ever, and each repaint of that caption changed the screen, so the
 * acceptance wizard (a key once the screen has been still for 4 s) never
 * pressed Enter. Here every caption is repainted three times a second (the
 * shell's icon-generation repaint) for ten seconds and the work area must
 * not change once; the button is highlighted exactly three times. */
static uint64_t work_area_hash(void)
{
    struct desk_box w=desk_work_area(&d); uint64_t h=1469598103934665603ull;
    for (int y=w.y;y<w.y+w.h;y++) for (int x=w.x;x<w.x+w.w;x++) { h^=d.pixels[(size_t)y*d.width+(size_t)x]; h*=1099511628211ull; }
    return h;
}
/* Both programs answer the desktop's PINGs (no "Not responding" caption). */
static void installer_turn(void)
{
    turn(100000000ull); app_answer_pings();
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d.clients[i];
        if (c->version!=DESK_V3_VERSION || !c->window || !c->ping_pending) continue;
        struct ciuki_message pong; v3msg(&pong,DESK_PONG,4,c->v3_id,c->v3_generation);
        desk_put32(pong.data+16,c->serial); assert(!desk_v3_receive(&d,v3_root,&pong));
    }
}
static void installer_messagebox(unsigned mode)
{
    wm_begin(mode,1);
    d.focus=-1;
    desk_launch_origin(&d,DESK_LAUNCH_STARTUP,NULL);
    assert(!desk_task_launch(&d,"files","/mnt/d"));
    struct fake_app *welcome=last_app; app_spawned(welcome); app_create_window(welcome);
    int w=welcome->slot; assert(w>=0 && d.focus==w);
    desk_move(&d,w,8,DESK_TOPBAR+8);
    d.autoplay_fs=&wm_vfs; assert(!desk_autoplay_prepare(&d));
    d.clients[w].awaiting_frame=d.clients[w].launch_frame_pending=0;
    struct desk_autoplay *a=&d.sh.autoplay;
    a->phase=AP_READY; a->saved=-1; a->active.drive=3;
    a->active.generation=a->seen[3]=1;
    snprintf(a->content.root,sizeof(a->content.root),"/mnt/d");
    desk_autoplay_service(&d); assert(a->open);
    int prompt=-1;
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_AUTOPLAY) prompt=i;
    assert(prompt>=0 && d.focus==w && d.clients[prompt].order<d.clients[w].order);
    struct desk_client *n=&d.clients[prompt];
    assert(!n->flash && n->tray_flash && n->notice_flash_ns && n->notice_flash_ns!=UINT64_MAX);
    /* Its right part shows beside the Welcome window, as on the trial screen. */
    desk_move(&d,prompt,(int)d.width-n->frame.w/2,DESK_TOPBAR+40);
    /* Run starts the installer (origin Run); its first window is the box. */
    desk_launch_origin(&d,DESK_LAUNCH_RUN,"setup");
    int box=wm_v3_window(DESK_V3_OVERLAPPED,-1,200,200,220,90);   /* "window ... owner=0 modal=0 ... title=Setup" */
    assert(box>=0 && d.focus==box && n->order<d.clients[box].order);
    /* The window opening animation and the first frames end first. */
    unsigned highlights=(unsigned)n->tray_flash, previous=(unsigned)n->tray_flash;
    for (unsigned k=0;k<10;k++) {
        installer_turn(); wm_frame("installer message box over Welcome, AutoPlay behind");
        if (n->tray_flash && !previous) highlights++;
        previous=(unsigned)n->tray_flash;
    }
    uint64_t still=work_area_hash();
    for (unsigned k=0;k<100;k++) {
        installer_turn();
        if (k%3==0) d.sh.icon_generation--;   /* the shell repaints every caption at its next tick */
        wm_frame("ten seconds of repaints");
        assert(work_area_hash()==still);
        assert(!n->flash && d.focus==box);
        if (n->tray_flash && !previous) highlights++;
        previous=(unsigned)n->tray_flash;
    }
    assert(highlights==DESK_NOTICE_FLASH_COUNT && n->tray_flash && n->notice_flash_ns==UINT64_MAX);
    /* The operator's Enter goes to the box's window (and is recorded once). */
    for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    fake_sent=0;
    tap(DU_KEY_ENTER);
    for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    unsigned enter=0;
    for (unsigned i=0;i<fake_sent;i++) {
        struct desk_packet packet; assert(desk_parse(&fake_messages[i],0,NULL,&packet));
        if (packet.opcode!=DESK_KEY || packet.event.code!=DU_KEY_ENTER) continue;
        assert(packet.window_id==d.clients[box].v3_id && packet.generation==d.clients[box].v3_generation);
        enter++;
    }
    assert(enter==2 && d.key_record_window==d.clients[box].window_id && d.focus==box);
    wm_end();
}
static void notice_records(void)
{
    const char *title="Low disk space";
    const char *text="Drive C: is running low on disk space.\nTo free space by deleting old or unnecessary files, click Disk Cleanup.";
    wm_begin(WM_SOFTWARE,1);
    fputs("BEGIN notice closure\n",stderr);
    desk_shell_confirm(&d,title,text,DU_DLG_ICON_WARNING,SH_CONFIRM_CLEANUP);
    desk_shell_notify(&d,title,text,DU_DLG_ICON_WARNING,SH_NOTIFY_LOWRES);
    /* fx-notify review: a notification never takes a focused window's key:
     * Esc closes the message window first, then (no window focused) the
     * notification. */
    tap(DU_KEY_ESC); assert(d.sh.notification.active && !d.sh.confirm && d.focus<0);
    tap(DU_KEY_ESC); assert(!d.sh.notification.active);
    /* Expiration acknowledges removal too, without input; an identical
     * second notification coalesces into the live one (fx-notify). */
    desk_shell_notify(&d,title,text,DU_DLG_ICON_WARNING,SH_NOTIFY_LOWRES);
    d.now_ns=d.sh.notification.expires; desk_shell_tick(&d);
    assert(!d.sh.notification.active);
    desk_shell_notify(&d,title,text,DU_DLG_ICON_WARNING,SH_NOTIFY_LOWRES);
    desk_shell_notify(&d,title,text,DU_DLG_ICON_WARNING,SH_NOTIFY_LOWRES);
    tap(DU_KEY_ESC); assert(!d.sh.notification.active);
    desk_shell_confirm(&d,title,text,DU_DLG_ICON_WARNING,SH_CONFIRM_CLEANUP);
    desk_shell_confirm(&d,title,text,DU_DLG_ICON_WARNING,SH_CONFIRM_CLEANUP);
    tap(DU_KEY_ESC); assert(!d.sh.confirm);
    fputs("END notice closure\n",stderr);
    wm_end();
}
int main(void)
{
    (void)wm_rows; (void)wm_fuzz; (void)report;
    (void)command_redraw; (void)covered_scenario; (void)restack_scenario; (void)internal_scenario; (void)native_topmost_scenario; (void)fuzz;
    episodes(); sampling(); notice_records();
    for (unsigned m=0;m<WM_MODES;m++) {
        delivery(m);
        menu_notice(m);
        confirmation_notice(m,0); confirmation_notice(m,1);
        for (int win32=0;win32<2;win32++) for (int exclusive=0;exclusive<2;exclusive++)
            late_autoplay_window(m,win32,exclusive);
        startup_window(m,0); startup_window(m,1);
        installer_messagebox(m);
        for (int win32=0;win32<2;win32++) for (int kind=LR_LOW_DISK;kind<=5;kind++)
            foreground_notice(m,win32,kind);
    }
    puts("PASS ER-6 thresholds, hysteresis, episodes, deferral, largest programs and Cleanup action");
    fflush(stdout);
    return 0;
}

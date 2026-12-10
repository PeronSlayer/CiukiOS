/* SPDX-License-Identifier: MIT
 * Real writer process, production Files client/controller/worker and renderer.
 * Portable readdir lacks Ciuki's metadata extension; request stat metadata only
 * in this host adapter. The guest obtains size/mtime from the directory entry. */
#include "replay_base.h"
#include "resize_transport.h"
#include "../../../apps/files/app.c"
#include <assert.h>
#include <fcntl.h>
#include <sys/wait.h>
static struct files_app app;
static struct du_ui ui;
static struct du_window window;
/* The Files entry adapter also includes the SDK file-info header; preserve
 * this POSIX fixture's existing stat-based launch-path fallback. */
int ciuki_file_info_get(const char *path,struct ciuki_file_info *out)
{ (void)path; (void)out; errno=ENOSYS; return -1; }
static pthread_t frame;
static char directory[FM_PATH];
static unsigned listings, ui_lists;
static int baseline;
static uint64_t clock_ns(clockid_t id)
{ struct timespec t; assert(!clock_gettime(id,&t)); return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec; }
static void pause_ms(unsigned ms)
{ struct timespec t={ms/1000,(long)(ms%1000)*1000000}; while(nanosleep(&t,&t) && errno==EINTR) {} }
/* fx-uiperf round 2: every directory the window's start lists (its first rows, then the Folders tree after them) */
static pthread_mutex_t start_lock=PTHREAD_MUTEX_INITIALIZER;
static int start_watch; static unsigned start_lists, start_repeated;
static char start_paths[128][FM_PATH]; static unsigned start_count;
static void start_record(const char *path)
{
    pthread_mutex_lock(&start_lock);
    if (start_watch) {
        start_lists++; unsigned i=0;
        while (i<start_count && strcmp(start_paths[i],path)) i++;
        if (i<start_count) { start_repeated++; printf("START relisted %s\n",path); }
        else if (start_count<128) snprintf(start_paths[start_count++],FM_PATH,"%s",path);
    }
    pthread_mutex_unlock(&start_lock);
}
static int list_host(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    start_record(path);
    if (pthread_equal(pthread_self(),frame)) { assert(baseline); ui_lists++; }
    if (!strcmp(path,directory)) __atomic_add_fetch(&listings,1,__ATOMIC_RELAXED);
    return fm_native_vfs()->list(ctx,path,flags|FM_LIST_METADATA,emit,arg);
}
/* fx-uiperf round 3: a ShellState broadcast delivered on the worker's first stat (the session's labels, read before the view), i.e.
 * between the window's scan_submit (bits read on the UI thread) and the worker's view generation. */
static unsigned race_bits; static int race_fired;
static int stat_host(void *ctx,const char *path,struct fm_meta *meta)
{
    if (race_bits && !pthread_equal(pthread_self(),frame)) {
        du_setting_note(DESK_SETTING_SHELLSTATE,DESK_SETTING_NOTIFY,race_bits); race_bits=0; race_fired=1;
    }
    return fm_native_vfs()->stat_path(ctx,path,meta);
}
static int open_host(void *ctx,const char *path,int create)
{
    char clip[FM_PATH]; snprintf(clip,sizeof(clip),"%s.clip",directory);
    return fm_native_vfs()->open(ctx,!strcmp(path,"/system/settings/files.clip") ? clip : path,create);
}
static int media(struct ciuki_media_state *state) { (void)state; return 0; }
static unsigned serial, turns, paints;
static uint64_t cpu_spent, ping_max;
static void turn(int stress)
{
    struct ciuki_message m; desk_message(&m,DESK_PING,8); m.data[0]=2; m.data[2]=1; m.sender_pid=1;
    desk_put32(m.data+4,++serial); rt_push(&m);
    uint64_t started=clock_ns(CLOCK_MONOTONIC), cpu=clock_ns(CLOCK_THREAD_CPUTIME_ID);
    if (stress) files_event(&ui,&(struct du_event){.type=DU_EV_TICK,.id=T_MEDIA},&app);
    assert(du_window_turn(&window,started)>0);
    int pong=0;
    while (rt_pop(&m)) {
        if (m.data[1]==DESK_PONG) { assert(desk_get32(m.data+4)==serial); pong=1; }
        if (m.data[1]==DESK_DAMAGE) paints++;
        for (unsigned i=0;i<m.fd_count;i++) rt_close(m.fds[i]);
    }
    assert(pong); turns++;
    cpu_spent+=clock_ns(CLOCK_THREAD_CPUTIME_ID)-cpu;
    uint64_t elapsed=clock_ns(CLOCK_MONOTONIC)-started; if (elapsed>ping_max) ping_max=elapsed;
}
static void finish_scan(void)
{
    uint64_t end=clock_ns(CLOCK_MONOTONIC)+3000000000ull;
    while(app.reading) { assert(clock_ns(CLOCK_MONOTONIC)<end); turn(0); pause_ms(2); }
    for(unsigned i=0;i<DU_TIMERS;i++) assert(!ui.timers[i].active || ui.timers[i].id!=T_BROWSER);
}
/* Details layout must measure the newly published model, including after a
 * structural scan replaces the allocation that owned the previous labels. */
static void current_rows(void)
{
    struct du_widget *list=W(&app,W_LIST);
    assert(list->view==DU_DETAILS && list->count==app.model.count);
    for(unsigned i=0;i<list->count;i++) {
        assert(list->items[i].text[0]==app.model.entries[i].name);
        assert(!strcmp(list->items[i].text[0],app.model.entries[i].name));
    }
    ui.dirty=1; du_render(&ui);
}
static void run_period(unsigned seconds,int old)
{
    baseline=old; turns=paints=0; cpu_spent=ping_max=0;
    unsigned before=__atomic_load_n(&listings,__ATOMIC_RELAXED), old_ui=ui_lists;
    uint64_t begin=clock_ns(CLOCK_MONOTONIC), next=begin;
    while (clock_ns(CLOCK_MONOTONIC)-begin<(uint64_t)seconds*1000000000ull) {
        if (old && clock_ns(CLOCK_MONOTONIC)>=next) {
            /* The removed files.c:idle path, including tree/model/full paint. */
            uint64_t cpu=clock_ns(CLOCK_THREAD_CPUTIME_ID);
            assert(!fm_refresh(&app.model)); app.tree_dirty=1; files_update(&app);
            cpu_spent+=clock_ns(CLOCK_THREAD_CPUTIME_ID)-cpu;
            next+=1000000000ull;
        }
        turn(!old); pause_ms(10);
    }
    finish_scan(); uint64_t elapsed=clock_ns(CLOCK_MONOTONIC)-begin;
    unsigned count=__atomic_load_n(&listings,__ATOMIC_RELAXED)-before;
    printf("%s EXTERNAL-WRITER interval_ms=100 entries=1024 wall_ms=%.3f ui_cpu_pct=%.3f input_max_ms=%.3f listings=%u ui_listings=%u paints=%u turns=%u\n",old ? "BEFORE" : "AFTER",elapsed/1e6,cpu_spent*100.0/elapsed,ping_max/1e6,count,ui_lists-old_ui,paints,turns);
    if (!old) { assert(cpu_spent*100<=elapsed*5 && ping_max<50000000ull && count<=seconds+1 && !ui_lists && paints<=seconds+1); }
}
static int initial_configured;
static int initial_ready_test(struct files_app *a) { (void)a; return initial_configured; }
void files_handshake_bind(struct files_app *);
void files_handshake_configure(void);
int files_handshake_error(void);
static void handshake_test(const struct fm_vfs *fs,const char *mode)
{
    files_handshake_bind(&app);
    assert(!files_setup(&app,&ui,fs,directory));
    uint64_t start=du_now();
    assert(app.initial_pending && !app.loading);
    const unsigned known=DESK_SHELLSTATE_KNOWN;
    /* A settings record without CONFIGURE must not open the gate. A newer
     * record during the wait must be the one used by the first listing. */
    du_setting_note(DESK_SETTING_SHELLSTATE,0,known);
    du_tick(&ui,start+200000000ull);
    assert(app.initial_pending && !app.loading);
    if (!strcmp(mode,"absent") || !strcmp(mode,"late")) {
        du_tick(&ui,start+1100000000ull);
        assert(!app.initial_pending); /* parent waits forever here */
        finish_scan();
        assert(app.view_loaded && app.model.path[0] && !app.model.show_hidden && !app.model.single_click);
    }
    if (!strcmp(mode,"absent")) {
        du_tick(&ui,start+5100000000ull);
        assert(files_handshake_error()==ETIMEDOUT && !ui.paint_hold);
        assert(app.initial_outcome==FILES_INITIAL_FAILED);
        puts("PASS fx-uiperf round 5 absent CONFIGURE: registry scan at 1 s, terminal ETIMEDOUT at 5 s");
    } else {
        du_setting_note(DESK_SETTING_SHELLSTATE,DESK_SETTING_NOTIFY,
                        known|DESK_SHELLSTATE_SHOW_HIDDEN|DESK_SHELLSTATE_SINGLE_CLICK);
        files_handshake_configure(); window.configured=1;
        du_tick(&ui,start+(!strcmp(mode,"late") ? 1500000000ull : 500000000ull));
        assert(!app.initial_pending && app.initial_outcome==FILES_INITIAL_CONFIGURED);
        finish_scan();
        if (!strcmp(mode,"late")) {
            /* The registry is authoritative after fallback; its normal
             * notification refresh must not retain the old generation. */
            assert(app.view_generation!=du_setting_generation(DU_SETTING_SHELLSTATE));
        } else assert(app.view_loaded && app.model.show_hidden && app.model.single_click);
        puts("PASS fx-uiperf round 5 delayed CONFIGURE: latest settings during wait, scan released, connection configured");
    }
    files_destroy(&app); du_window_destroy(&window);
}
static unsigned icon_requests;
static int icon_failure, icon_populated;
static uint64_t icon_stamp=1;
static uint64_t icon_revision(void) { return icon_stamp; }
static uint32_t icon_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    (void)n; assert(cap>=sizeof(struct w32r_reply));
    const struct w32r_request *q=in;
    struct w32r_reply r={.version=W32R_VERSION,.key=23};
    icon_requests++;
    if (icon_failure) return 1062;
    /* Empty branches cost six calls; a populated first branch answers
     * five authoritative DWORDs, then no second branch is needed. */
    assert(q->op==W32R_OPEN || q->op==W32R_INFO || q->op==W32R_CLOSE || q->op==W32R_QUERY);
    if (q->op==W32R_INFO) r.disposition=icon_populated;
    if (q->op==W32R_QUERY) { r.type=4; r.data_bytes=4; }
    memcpy(out,&r,sizeof(r));
    if (r.data_bytes) { assert(cap>=sizeof(r)+4); uint32_t value=1; memcpy((char *)out+sizeof(r),&value,4); }
    *used=sizeof(r)+r.data_bytes; return 0;
}
static void icon_preferences_tests(void)
{
    fm_registry_exchange=icon_exchange; fm_registry_revision=icon_revision;
    static struct files_app cached;
    system_labels_read(&cached,fm_native_vfs()); unsigned cold=icon_requests; assert(cold==6);
    for (unsigned i=0;i<20;i++) system_labels_read(&cached,fm_native_vfs());
    printf("ICON-PREFS cold_calls=%u unchanged_refreshes=20 total_calls=%u\n",cold,icon_requests); fflush(stdout);
    assert(icon_requests==cold);
    icon_populated=1; icon_stamp++; /* raw registry edit, no shell broadcast */
    system_labels_read(&cached,fm_native_vfs()); assert(icon_requests==cold+8);
    for (unsigned i=0;i<CFG_SYSTEM_ICONS;i++) assert(cached.system_icon_hidden[i]);
    system_labels_read(&cached,fm_native_vfs()); assert(icon_requests==cold+8);
    icon_populated=0;
    icon_failure=1;
    du_setting_note(DESK_SETTING_SHELLSTATE,DESK_SETTING_NOTIFY,DESK_SHELLSTATE_KNOWN);
    system_labels_read(&cached,fm_native_vfs()); unsigned failed=icon_requests;
    icon_failure=0; system_labels_read(&cached,fm_native_vfs()); assert(icon_requests==failed+cold);
    icon_stamp=0; unsigned uncacheable=icon_requests;
    system_labels_read(&cached,fm_native_vfs()); system_labels_read(&cached,fm_native_vfs());
    assert(icon_requests==uncacheable+2*cold);
    fm_registry_exchange=NULL; fm_registry_revision=NULL;
    puts("PASS fx-uiperf round 4 icon preferences: zero registry calls on unchanged refresh, change-count invalidation, file defaults and error retry");
}
int main(int argc,char **argv)
{
    assert(argc==2); snprintf(directory,sizeof(directory),"%s",argv[1]); frame=pthread_self();
    if (getenv("FILES_HANDSHAKE_TEST") && !strcmp(getenv("FILES_HANDSHAKE_TEST"),"all")) {
        const char *modes[]={"absent","delayed","late"};
        for (unsigned i=0;i<3;i++) {
            char folder[FM_PATH]; assert(!fm_join(folder,directory,modes[i])); assert(!mkdir(folder,0700));
            pid_t child=fork(); assert(child>=0);
            if (!child) {
                assert(!setenv("FILES_HANDSHAKE_TEST",modes[i],1));
                char *args[]={argv[0],folder,NULL}; execv(argv[0],args); _exit(127);
            }
            int status; assert(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
        }
        return 0;
    }
    char path[FM_PATH];
    for(unsigned i=0;i<1024;i++) {
        char name[40]; snprintf(name,sizeof(name),"%04u-copy.bin",i); assert(!fm_join(path,directory,name));
        int fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0600); assert(fd>=0); assert(!close(fd));
    }
    icon_preferences_tests();
    rt_reset(); assert(!du_window_open_resizable(&window,&ui,3,760,520,"Files",600,360));
    struct ciuki_message msg; while(rt_pop(&msg)) for(unsigned i=0;i<msg.fd_count;i++) rt_close(msg.fds[i]);
    struct fm_vfs fs=*fm_native_vfs(); fs.list=list_host; fs.open=open_host; fs.stat_path=stat_host; app.media_read=media; app.poll_clipboard=1;
    const char *handshake=getenv("FILES_HANDSHAKE_TEST");
    if (handshake) { handshake_test(&fs,handshake); return 0; }
    /* fx-uiperf round 2: a folder window takes the session's Folder Options (the desktop's DESK_SETTING_CHANGED
     * SHELLSTATE) only after this process received one while a window of it is open; else it reads them. */
    const unsigned shared_bits=DESK_SHELLSTATE_KNOWN|DESK_SHELLSTATE_SHOW_HIDDEN|DESK_SHELLSTATE_SINGLE_CLICK;
    assert(!files_session_shell_state());   /* no window yet */
    start_watch=1;
    app.initial_ready=initial_ready_test;
    assert(!files_setup(&app,&ui,&fs,directory));
    printf("FIRST-SCAN pending=%d loading=%d\n",app.initial_pending,app.loading); fflush(stdout);
    assert(app.initial_pending && !start_lists && !app.loading);
    assert(app.session_window && !files_session_shell_state());
    du_setting_note(DESK_SETTING_SHELLSTATE,0,shared_bits);        /* CREATE's settings precede CONFIGURE */
    initial_configured=1; window.configured=1; du_tick(&ui,du_now()); finish_scan();
    assert(!app.initial_pending && app.view_loaded && app.model.show_hidden && app.model.single_click);
    puts("PASS fx-uiperf round 4 first folder: no scan before configure; first view uses the desktop shell state");
    assert(files_session_shell_state()==shared_bits);
    printf("PASS fx-uiperf Files session shell state: a later folder window takes the announced Folder Options\n");
    pthread_mutex_lock(&start_lock); start_watch=0; pthread_mutex_unlock(&start_lock);
    static struct files_app second; static struct du_ui second_ui; static struct du_window second_window;
    for (int pass=0;pass<2;pass++) {
        /* pass 0, fx-uiperf round 3 (review finding 9): a second window of the process takes the shared bits on the UI
         * thread; Folder Options changes (a broadcast with NOTIFY) before its worker reads the view generation. The
         * window must hold the generation its bits belong to, so that its next periodic scan reads the new options
         * (with the registry as the store a periodic scan re-reads only when the generation moved, app.c
         * view_current). Round 2 paired the old bits with the new generation: a lasting wrong view.
         * pass 1, review finding 8: the first rows' deferred SCAN_TREE superseded by a user request (here Folder
         * Options' save, SCAN_PREFS, whose result files_apply returns early for) before its result is applied: the
         * window's one pending request is replaced and the tree pass cancelled. Round 2 left the Folders pane empty
         * and Favorites and Undo unread until the next navigation. */
        memset(&second,0,sizeof(second)); memset(&second_ui,0,sizeof(second_ui)); memset(&second_window,0,sizeof(second_window));
        unsigned before=du_setting_generation(DU_SETTING_SHELLSTATE);
        assert(!du_window_open_resizable(&second_window,&second_ui,3,760,520,"Files",600,360));   /* the host transport has one channel (fd 3) */
        while(rt_pop(&msg)) for(unsigned i=0;i<msg.fd_count;i++) rt_close(msg.fds[i]);
        race_bits=pass ? 0 : DESK_SHELLSTATE_KNOWN|DESK_SHELLSTATE_HIDE_EXTENSIONS; race_fired=0;
        second.media_read=media;
        assert(!files_setup(&second,&second_ui,&fs,directory)); second_window.configured=1;
        int superseded=0;
        uint64_t end=clock_ns(CLOCK_MONOTONIC)+3000000000ull;
        while (second.reading || second.rest_owed) {
            assert(clock_ns(CLOCK_MONOTONIC)<end);
            (void)du_window_turn(&second_window,clock_ns(CLOCK_MONOTONIC));
            while(rt_pop(&msg)) for(unsigned i=0;i<msg.fd_count;i++) rt_close(msg.fds[i]);
            if (pass && !superseded && second.listed && second.tree_scanning) {
                assert(!second.tree_count && !second.undo_known);
                assert(!scan_submit(&second,SCAN_PREFS,NULL,0)); superseded=1;
            }
            pause_ms(2);
        }
        if (!pass) {
            assert(race_fired && du_setting_generation(DU_SETTING_SHELLSTATE)==before+1);
            fprintf(stderr,"RACE view_generation=%u before=%u after=%u show_hidden=%d hide_extensions=%d\n",second.view_generation,
                    before,du_setting_generation(DU_SETTING_SHELLSTATE),second.model.show_hidden,second.model.hide_extensions);
            assert(second.view_loaded && second.model.show_hidden && !second.model.hide_extensions);   /* the bits it took */
            assert(second.view_generation==before);   /* not current: its next scan reads the new options */
        } else assert(superseded && second.tree_count>1 && second.undo_known && !second.rest_owed);
        files_destroy(&second); du_window_destroy(&second_window);
        while(rt_pop(&msg)) for(unsigned i=0;i<msg.fd_count;i++) rt_close(msg.fds[i]);
        du_setting_note(DESK_SETTING_SHELLSTATE,0,shared_bits);
        if (!pass) printf("PASS fx-uiperf round 3 Files shell state: a broadcast between the submit and the worker leaves "
                          "the view stale for one scan only\n");
        else printf("PASS fx-uiperf round 3 Files deferred tree: a superseded first-rows SCAN_TREE is submitted again "
                    "(tree_nodes=%u)\n",second.tree_count);
    }
    /* fx-uiperf round 2: the first rows resolve the folder's stored spelling by listing each of its ancestors
     * (fm_canonical) and list the folder; the tree that follows them expands the same ancestors and the same
     * folder. It takes their subfolders from the rows' scan (files_dirs) instead of listing them again: trial
     * upd13t boot 159, the first Files window listed 4 ancestors for its rows and 6 directories for its tree. */
    printf("START window lists=%u relisted=%u tree_nodes=%u\n",start_lists,start_repeated,app.tree_count);
    assert(app.tree_count>1 && start_lists>2 && !start_repeated);
    W(&app,W_LIST)->view=DU_DETAILS; files_update(&app); turn(0);
    pid_t writer=fork(); assert(writer>=0);
    if (!writer) {
        assert(!fm_join(path,directory,"0000-copy.bin")); int fd=open(path,O_WRONLY); assert(fd>=0);
        for(unsigned i=1;i<=95;i++) { assert(!ftruncate(fd,(off_t)i*65536)); pause_ms(100); }
        close(fd); _exit(0);
    }
    du_timer_stop(&ui,T_MEDIA); run_period(3,1); finish_scan();
    baseline=0; ui_lists=0; app.model.active=3; app.model.anchor=7; app.model.entries[8].selected=1;
    files_update(&app); turn(0);
    struct fm_entry *entries=app.model.entries; struct files_node *tree=app.tree; struct du_item *rows=app.rows;
    app.media_polled=0; assert(!scan_submit(&app,SCAN_MEDIA,NULL,0));
    uint64_t browser_deadline=du_next_deadline(&ui);
    assert(browser_deadline==UINT64_MAX);
    /* Supersession must not arm a completion retry timer. */
    ui.now+=1000000ull;
    app.media_polled=0; assert(!scan_submit(&app,SCAN_MEDIA,NULL,0));
    assert(du_next_deadline(&ui)==browser_deadline); finish_scan();
    app.media_polled=0; du_timer_start(&ui,T_MEDIA,1000000000ull,1);
    run_period(4,0);
    assert(app.model.entries==entries && app.tree==tree && app.rows==rows && app.model.active==3 && app.model.anchor==7 && app.model.entries[8].selected);
    assert(app.model.entries[0].meta.size>0);
    /* One size change's clipped render must equal a complete reference. */
    uint32_t *pixels=malloc(760*520*4); assert(pixels); memcpy(pixels,ui.canvas.pixels,760*520*4);
    ui.dirty=1; du_render(&ui); assert(!memcmp(pixels,ui.canvas.pixels,760*520*4)); free(pixels);
    int status; assert(waitpid(writer,&status,0)==writer && WIFEXITED(status) && !WEXITSTATUS(status));
    /* No change produces no paint; structural changes remain visible. */
    finish_scan(); app.media_polled=0; assert(!scan_submit(&app,SCAN_MEDIA,NULL,0)); finish_scan(); turn(0);
    unsigned before=paints; app.media_polled=0; assert(!scan_submit(&app,SCAN_MEDIA,NULL,0)); finish_scan(); turn(0); assert(paints==before);
    du_timer_stop(&ui,T_MEDIA); rt_renders=rt_compared_rows=0;
    uint64_t idle_begin=ui.now;
    for(unsigned i=1;i<=100;i++) { assert(du_window_turn(&window,idle_begin+i*10000000ull)>0); }
    assert(!rt_renders && !rt_compared_rows);
    struct files_worker *worker=app.worker; pthread_mutex_lock(&worker->lock);
    assert(!worker->busy && !worker->pending && !worker->result); pthread_mutex_unlock(&worker->lock);
    puts("PASS F2-86 Files idle worker: browser timer stopped, renders=0 compared_rows=0 per simulated second");
    assert(!fm_join(path,directory,"new.txt")); int fd=open(path,O_CREAT|O_WRONLY,0600); assert(fd>=0 && !close(fd));
    app.media_polled=0; assert(!scan_submit(&app,SCAN_MEDIA,NULL,0)); finish_scan(); assert(app.model.count==1025); current_rows();
    assert(!unlink(path)); app.media_polled=0; assert(!scan_submit(&app,SCAN_MEDIA,NULL,0)); finish_scan(); assert(app.model.count==1024); current_rows();
    /* External clipboard publication updates Paste without a synchronous idle scan. */
    snprintf(path,sizeof(path),"%s.clip",directory); FILE *clip=fopen(path,"wb"); assert(clip);
    assert(fputs("C\n/Programs/example\n",clip)>=0 && !fclose(clip));
    app.media_polled=0; assert(!scan_submit(&app,SCAN_MEDIA,NULL,0)); finish_scan();
    assert(app.model.clipboard_count==1 && !W(&app,C_PASTE)->disabled);
    /* Navigation also replaces the model: exercise both zero and nonzero rows. */
    assert(!fm_join(path,directory,"empty")); assert(!mkdir(path,0700));
    assert(!files_navigate(&app,path)); finish_scan(); assert(!app.model.count); current_rows();
    assert(!files_navigate(&app,directory)); finish_scan(); assert(app.model.count==1025); current_rows();
    assert(!rmdir(path));
    files_destroy(&app); du_window_destroy(&window); assert(!rt_handles() && !rt_mappings());
    assert(!app.session_window && !files_session_shell_state());   /* fx-uiperf round 2: no window left, nothing shared */
    puts("PASS Files idle: external process writes every 100 ms, one listing/s, in-place metadata, changed rows, unchanged no-paint, add/remove");
    return 0;
}

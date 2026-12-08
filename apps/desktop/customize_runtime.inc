/* SPDX-License-Identifier: MIT — G20 file operations on a bounded worker. */
#include "l10n.h"   /* fx-l10n: also when a test includes this file directly */
#include "customize_io.h"
#include "disk_tools_io.h"
#include "start_layout.h"
/* fx-animfluid round 3: change watches on the folders a Start menu snapshot
 * is read from, the mechanism Windows gives its shell to learn of folder
 * changes (FindFirstChangeNotification / FindNextChangeNotification,
 * SHChangeNotify; sources and the decision in
 * docs/design/taskbar-start-customization.md, "Snapshot currency and the
 * menu hold"). Before, every Start, folder, Programs and Documents menu asked
 * the worker for a whole scan (0.9 s on the trial machine with the folders
 * in the cache, 2.6 s at worst) and the keyboard was held until its answer
 * (fx-menuhold). Now the worker arms a watch on every root before it scans
 * (subtree; a root that does not exist yet through its nearest existing
 * ancestor, names only; the recent-documents list through its folder), and
 * a menu whose snapshot's watches are silent is known to be current: it
 * asks for no scan and holds no key (custom_snapshot_current). A watch that
 * signalled is scanned in the background after CUSTOM_WATCH_COALESCE_NS (an
 * installer writes many files), so the next opening is current again; a
 * menu opened meanwhile, or on a machine where a root cannot be watched,
 * behaves exactly as before (a scan requested at the opening, keys held
 * until it lands). */
#define CUSTOM_WATCH_MAX 8u
#define CUSTOM_WATCH_COALESCE_NS 1000000000ull
#define CUSTOM_WATCH_POLL_NS 250000000ull
struct custom_watch_ops {
    /* An armed descriptor of the directory (subtree: with its descendants;
     * names: creations, removals and renames only), or -errno. A watch the
     * kernel could only make volume-wide is refused (-EOPNOTSUPP): it would
     * signal on every write of the volume. */
    int (*arm)(const char *path,int subtree,int names);
    int (*rearm)(int fd,int names);   /* FindNextChangeNotification; 0 or -errno */
    void (*release)(int fd);
    /* 1: a watch signalled since it was armed; 0: none; <0: a watch failed. Never blocks. */
    int (*changed)(const int *fd,unsigned count);
};
struct custom_watch {
    int fd[CUSTOM_WATCH_MAX];
    unsigned char subtree[CUSTOM_WATCH_MAX],names[CUSTOM_WATCH_MAX];
    char path[CUSTOM_WATCH_MAX][CFG_PATH_MAX];
    unsigned count; int valid;   /* valid: every root of the last scan is covered */
};
struct custom_worker {
    pthread_mutex_t lock; pthread_cond_t changed; pthread_t thread;
    /* fx-animfluid round 3. watch: replaced by the worker under the lock,
     * polled by the shell thread under the lock. scan_walk_ms/scan_icons_ms:
     * the published scan's folder walk and icon warm-up. */
    const struct custom_watch_ops *watch_ops; struct custom_watch watch;
    unsigned scan_walk_ms,scan_icons_ms;
    int started,stop,pending,busy,ready,error,operation,seeded;
    /* fx-menuhold: the menu generation a request serves, and the published
     * scan's generation, monotonic start/end and entry count. */
    unsigned gen,result_gen,result_entries; uint64_t result_start,result_end;
    unsigned seed_count;struct desk_program seed_programs[DESK_MENU_MAX];
    unsigned recent_serial;
    struct ciuki_settings cfg;
    struct sh_edit_request edit;
    char open[CFG_PATH_MAX];
    /* fx-doslongpath round 2: the open request failed because the MS-DOS
     * program's folder exceeds 66 characters: its MS-DOS path length, else 0
     * (custom_launch_record, worker thread; read under the lock). */
    int dos_folder;
    char user_programs[CFG_PATH_MAX];   /* fx-acc4: the session's own Start Menu\Programs */
    char user_settings[CFG_PATH_MAX];   /* fx-gta3: the session's desktop.cfg, beside which its seed record lives */
    struct sh_folder_snapshot *result;
    struct desktop *desktop;
};
static struct custom_worker custom_worker;
/* fx-gta3: one machine seed record (customize_io.h sh_seed_machine_record) with the dot file an
 * earlier release kept for it in the All Users Start Menu: 1 done, 0 not yet, -errno. */
static int custom_seed_done(const char *what,const char *legacy_name,char *record,size_t cap)
{
    char legacy[CFG_PATH_MAX];
    int e=sh_seed_machine_record(record,cap,what);
    if (!e) e=sh_join(legacy,sizeof(legacy),sh_start_folder(),legacy_name);
    return e ? e : sh_seed_record_check(record,legacy);
}
static int custom_seed(struct custom_worker *w)
{
    /* Once only: deleted default shortcuts must stay deleted after a restart.
     * fx-gta3: the records live in the SETTINGS folders, never in a Start menu folder. */
    char marker[CFG_PATH_MAX],layout[CFG_PATH_MAX],names[CFG_PATH_MAX],owned[CFG_PATH_MAX],disk[CFG_PATH_MAX];
    int previously_seeded=custom_seed_done("g20",".g20-seeded",marker,sizeof(marker));
    int layout_done=custom_seed_done("iconaudit-layout",".fx-iconaudit-layout",layout,sizeof(layout));
    int names_done=custom_seed_done("areafix1-names",".fx-areafix1-names",names,sizeof(names));
    int owned_done=custom_seed_done("areafix2-owned",".fx-areafix2-owned",owned,sizeof(owned));
    if (previously_seeded<0) return previously_seeded;
    if (layout_done<0) return layout_done;
    if (names_done<0) return names_done;
    if (owned_done<0) return owned_done;
    /* fx-layout L5: the session's All Users Programs folder (contract 36). */
    const char *programs=sh_programs_folder(); char quick[CFG_PATH_MAX],links[CFG_PATH_MAX];
    /* Add the disk-tool links once to existing profiles as well. Keep a
     * separate record so deleting a link continues to be respected; it
     * belongs to the session (beside its desktop.cfg), as its Programs. */
    int installed=0;
    for (unsigned k=0;k<w->seed_count;k++) if (!strcmp(w->seed_programs[k].name,"files")) installed=1;
    if (installed) {
        int r=sh_seed_record_at(disk,sizeof(disk),w->user_settings[0] ? w->user_settings : SH_SEED_MACHINE_DIR "/desktop.cfg","disk-tools");
        if (!r) r=sh_disk_tools_seed(w->user_programs[0] ? w->user_programs : programs,disk);
        if (r) return r;
    }
    if (previously_seeded) {
        int r=0;
        if (!layout_done) {
            r=sh_layout_migrate(programs,w->seed_programs,w->seed_count);
            if (!r) r=sh_seed_record_mark(layout);
        }
        if (!r && !names_done) {   /* fx-areafix1: also after an fx-iconaudit move that already ran */
            r=sh_layout_migrate_names(programs,w->seed_programs,w->seed_count);
            if (!r) r=sh_seed_record_mark(names);
        }
        if (!r && !owned_done) {   /* fx-areafix2: a program's own shortcut replaces the Developer one */
            r=sh_layout_migrate_owned(programs,w->seed_programs,w->seed_count);
            if (!r) r=sh_seed_record_mark(owned);
        }
        return r;
    }
    int error=sh_layout_seed(programs,w->seed_programs,w->seed_count);
    if (!error) error=sh_mkdirs(sh_quick_folder(quick,sizeof(quick)));
    if (!error) error=sh_mkdirs(sh_links_folder(links,sizeof(links)));
    if (!error) error=sh_seed_record_mark(layout);
    if (!error) error=sh_seed_record_mark(names);
    if (!error) error=sh_seed_record_mark(owned);
    if (!error) error=sh_seed_record_mark(marker);
    return error;
}
/* fx-doslongpath round 2: a Start menu item that is an MS-DOS program in a
 * folder over 66 characters (desk_w32_dos_folder_over) reports that cause,
 * as Files and Run do; the worker thread alone writes it. */
static int custom_dos_folder;
static int custom_launch_record(const struct desk_launch_record *record)
{
    int result=ciuki_win32_shell_launch(record);
    if (result==-ENAMETOOLONG) {
        char folder[260]; int length=desk_w32_dos_folder_over(record,folder,sizeof(folder));
        custom_dos_folder=length>0 ? length : 0;
    }
    return result;
}
static int custom_open_path(const char *path)
{
    return sh_open_path(fm_native_vfs(),path,custom_launch_record);
}
/* fx-menuhold: the open Start or folder menu still waits for a scan requested
 * at or after its opening. Opening a submenu (Programs asks for a refresh of
 * its own, f2-95) or a scan already running when the menu opened neither
 * satisfies nor extends the wait: before, the Programs refresh held the keys
 * typed into Programs for a second full scan. Shell-thread fields only. */
static int custom_snapshot_pending(struct desktop *d)
{
    struct custom_worker *w=&custom_worker;
    if (!w->started || w->desktop!=d || !d->sh.menu_gen) return 0;
    return (int)(d->sh.custom_gen_have-d->sh.menu_gen)<0;
}
#ifdef __i386__
#define CUSTOM_WATCH_FILTER (CIUKI_DIR_NOTIFY_FILE_NAME|CIUKI_DIR_NOTIFY_DIR_NAME|CIUKI_DIR_NOTIFY_LAST_WRITE)
#define CUSTOM_WATCH_NAMES (CIUKI_DIR_NOTIFY_FILE_NAME|CIUKI_DIR_NOTIFY_DIR_NAME)
static int custom_watch_native_rearm(int fd,int names)
{
    struct ciuki_dir_watch w={.version=CIUKI_DIR_WATCH_VERSION,.size=sizeof(w),.filter=names ? CUSTOM_WATCH_NAMES : CUSTOM_WATCH_FILTER};
    return ciuki_devctl(fd,CIUKI_DIR_WATCH,&w,sizeof(w)) ? (errno ? -errno : -EIO) : 0;
}
static int custom_watch_native_open(const char *path,int subtree,int names)
{
    int fd=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if (fd<0) return errno ? -errno : -EIO;
    struct ciuki_dir_watch w={.version=CIUKI_DIR_WATCH_VERSION,.size=sizeof(w),
        .filter=names ? CUSTOM_WATCH_NAMES : CUSTOM_WATCH_FILTER,.subtree=subtree ? 1u : 0u};
    if (ciuki_devctl(fd,CIUKI_DIR_WATCH,&w,sizeof(w))) { int e=errno ? -errno : -EIO; close(fd); return e; }
    if (w.flags&CIUKI_DIR_WATCH_WIDE) { close(fd); return -EOPNOTSUPP; }
    return fd;
}
static void custom_watch_native_close(int fd) { close(fd); }
static int custom_watch_native_changed(const int *fd,unsigned count)
{
    struct pollfd p[CUSTOM_WATCH_MAX];
    if (count>CUSTOM_WATCH_MAX) return -EINVAL;
    for (unsigned k=0;k<count;k++) p[k]=(struct pollfd){fd[k],POLLIN,0};
    int n=poll(p,count,0);
    if (n<0) return errno==EINTR ? 1 : -errno;   /* unknown: treated as a change (a scan), never as "current" */
    int changed=0;
    for (unsigned k=0;k<count;k++) {
        if (p[k].revents&(POLLNVAL|POLLERR|POLLHUP)) return -EIO;
        if (p[k].revents&POLLIN) changed=1;
    }
    return changed;
}
static const struct custom_watch_ops custom_watch_native={custom_watch_native_open,custom_watch_native_rearm,custom_watch_native_close,custom_watch_native_changed};
static const struct custom_watch_ops *custom_watch_default=&custom_watch_native;
#else
static const struct custom_watch_ops *custom_watch_default;   /* host: none unless a test supplies one */
#endif
/* b is a (or lies under a), by path component; FAT names compare without case. */
static int custom_watch_covers(const char *a,const char *b)
{
    size_t n=strlen(a);
    while (n>1 && a[n-1]=='/') n--;
    if (strncasecmp(a,b,n)) return 0;
    return !b[n] || b[n]=='/' || (n==1 && a[0]=='/');
}
static void custom_watch_add(struct custom_watch *want,const char *path,int subtree)
{
    if (!path || path[0]!='/' || strlen(path)>=CFG_PATH_MAX) { if (path && path[0]) want->valid=0; return; }
    for (unsigned k=0;k<want->count;k++) {
        /* An equal folder, or one inside a subtree already listed. */
        if (want->subtree[k] && custom_watch_covers(want->path[k],path)) return;
        if (!strcasecmp(want->path[k],path)) { if (subtree) want->subtree[k]=1; return; }
    }
    /* A subtree that contains folders listed before it replaces them. */
    for (unsigned k=0;subtree && k<want->count;) {
        if (!custom_watch_covers(path,want->path[k])) { k++; continue; }
        want->count--;
        memmove(want->path[k],want->path[k+1],(size_t)(want->count-k)*CFG_PATH_MAX);
        memmove(want->subtree+k,want->subtree+k+1,want->count-k);
    }
    if (want->count==CUSTOM_WATCH_MAX) { want->valid=0; return; }
    snprintf(want->path[want->count],CFG_PATH_MAX,"%s",path);
    want->subtree[want->count++]=(unsigned char)(subtree!=0);
}
/* Worker thread, before the folders are read: every root of the snapshot
 * about to be loaded gets a watch armed now, so a change the scan misses
 * signals afterwards. Watches of unchanged roots are armed again
 * (FindNextChangeNotification), the others opened; the set is swapped under
 * the lock and the descriptors no longer wanted are closed after it. */
static void custom_watch_arm(struct custom_worker *w,const struct sh_folder_snapshot *s)
{
    const struct custom_watch_ops *ops=w->watch_ops;
    if (!ops) return;
    static struct custom_watch want,fresh;   /* this thread only */
    memset(&want,0,sizeof(want)); memset(&fresh,0,sizeof(fresh)); want.valid=1;
    for (unsigned k=0;k<SH_ROOTS;k++) if (s->folders[k][0]) custom_watch_add(&want,s->folders[k],1);
    char recent[CFG_PATH_MAX]; const char *list=sh_recent_path(recent,sizeof(recent));
    if (list && list[0]=='/' && strlen(list)<sizeof(recent)) {
        if (list!=recent) snprintf(recent,sizeof(recent),"%s",list);
        char *slash=strrchr(recent,'/');
        if (slash==recent) slash[1]=0; else *slash=0;
        custom_watch_add(&want,recent,0);
    }
    fresh.valid=want.valid;
    unsigned char reused[CUSTOM_WATCH_MAX]={0};
    for (unsigned i=0;i<want.count;i++) {
        char at[CFG_PATH_MAX]; snprintf(at,sizeof(at),"%s",want.path[i]);
        int fd=-ENOENT,names=0,subtree=want.subtree[i];
        for (unsigned k=0;k<w->watch.count;k++)
            if (!reused[k] && !w->watch.names[k] && w->watch.subtree[k]==subtree && !strcmp(w->watch.path[k],at)) {
                if (!ops->rearm(w->watch.fd[k],0)) { fd=w->watch.fd[k]; reused[k]=1; }
                break;
            }
        if (fd<0) fd=ops->arm(at,subtree,0);
        while (fd==-ENOENT && strcmp(at,"/")) {
            /* Not there yet: its nearest existing ancestor tells when it appears. */
            char *slash=strrchr(at,'/');
            if (slash==at) slash[1]=0; else *slash=0;
            names=1; subtree=0; fd=ops->arm(at,0,1);
        }
        if (fd<0) { fresh.valid=0; continue; }
        int duplicate=0;
        for (unsigned k=0;names && k<fresh.count;k++) if (fresh.names[k] && !strcmp(fresh.path[k],at)) duplicate=1;
        if (duplicate) { ops->release(fd); continue; }
        if (fresh.count==CUSTOM_WATCH_MAX) { ops->release(fd); fresh.valid=0; continue; }
        snprintf(fresh.path[fresh.count],CFG_PATH_MAX,"%s",at);
        fresh.subtree[fresh.count]=(unsigned char)subtree; fresh.names[fresh.count]=(unsigned char)names;
        fresh.fd[fresh.count++]=fd;
    }
    if (!fresh.count) fresh.valid=0;
    int closing[CUSTOM_WATCH_MAX]; unsigned closes=0;
    pthread_mutex_lock(&w->lock);
    for (unsigned k=0;k<w->watch.count;k++) if (!reused[k]) closing[closes++]=w->watch.fd[k];
    w->watch=fresh;
    pthread_mutex_unlock(&w->lock);
    for (unsigned k=0;k<closes;k++) ops->release(closing[k]);
}
/* Shell thread: the snapshot on screen is known to show the folders as they
 * are. Its scan armed a watch on every root before reading them and none
 * has signalled; no scan is asked for, running or waiting to be adopted;
 * and the inputs of that scan (the toolbar folders, the session's Programs
 * folder, the recent-documents serial) are still the shell's. */
static int custom_snapshot_current(struct desktop *d)
{
    struct custom_worker *w=&custom_worker;struct desk_shell *s=&d->sh;
    if (!w->started || w->desktop!=d || !w->watch_ops || !s->custom || s->custom_refresh || s->edit.operation ||
        s->custom_open[0] || s->custom_watch_due || s->custom_gen_have!=s->custom_gen_want) return 0;
    if (pthread_mutex_trylock(&w->lock)) return 0;
    int current=!w->busy && !w->pending && !w->ready && w->watch.valid && w->watch.count &&
        w->recent_serial==s->recent_serial && !strcmp(w->user_programs,s->profile.programs);
    for (unsigned k=0;current && k<CFG_TOOLBARS;k++) current=!strcmp(w->cfg.toolbar_folder[k],s->cfg.toolbar_folder[k]);
    current=current && !w->watch_ops->changed(w->watch.fd,w->watch.count);
    pthread_mutex_unlock(&w->lock);
    if (current) s->custom_opens_current++;
    return current;
}
/* Shell thread, the worker's lock held, the worker idle: a folder changed
 * while no menu asked. One background scan after the changes settle, so the
 * next menu is current when it opens. A failed watch is no longer trusted
 * (the next scan arms a new set) and schedules nothing. */
static void custom_watch_service_locked(struct desktop *d)
{
    struct custom_worker *w=&custom_worker;struct desk_shell *s=&d->sh;
    if (!w->watch_ops || !w->watch.count || w->busy || w->pending || w->ready || d->power.state) return;
    if (s->custom_watch_due) {
        if (d->now_ns>=s->custom_watch_due) { s->custom_watch_due=0; s->custom_refresh=1; }
        return;
    }
    if (s->custom_refresh || (s->custom_watch_polled && d->now_ns-s->custom_watch_polled<CUSTOM_WATCH_POLL_NS)) return;
    s->custom_watch_polled=d->now_ns ? d->now_ns : 1;
    int changed=w->watch_ops->changed(w->watch.fd,w->watch.count);
    if (changed<0) w->watch.valid=0;
    else if (changed && w->watch.valid) s->custom_watch_due=d->now_ns+CUSTOM_WATCH_COALESCE_NS;
}
static void *custom_thread(void *arg)
{
    desk_worker_role("customize");
    struct custom_worker *w=arg;
    for (;;) {
        pthread_mutex_lock(&w->lock);
        while (!w->stop && !w->pending) pthread_cond_wait(&w->changed,&w->lock);
        if (w->stop) { pthread_mutex_unlock(&w->lock);break; }
        w->pending=0;w->busy=1;unsigned gen=w->gen;pthread_mutex_unlock(&w->lock);
        uint64_t started=monotonic();
        int seed_error=w->seeded ? 0 : custom_seed(w);
        __atomic_store_n(&w->seeded,1,__ATOMIC_RELEASE);   /* fx-deskspin: read by links_seeding on the shell thread */
        int error=desk_folder_validate_items(w->desktop,&w->edit.item,1);
        if (!error) error=desk_folder_validate_items(w->desktop,&w->edit.destination_item,1);
        if (!error && w->edit.sources_count<=SH_FOLDER_ITEMS) error=desk_folder_validate_items(w->desktop,w->edit.source_items,w->edit.sources_count);
        if (!error) error=sh_edit_apply(&w->edit);
        if (!error && seed_error) error=seed_error;
        custom_dos_folder=0;
        if (!error && w->open[0]) error=custom_open_path(w->open);
        int dos_folder=error ? custom_dos_folder : 0;
        struct sh_folder_snapshot *s=calloc(1,sizeof(*s));
        if (!s && !error) error=-ENOMEM;
        /* fx-animfluid round 3: the watches are armed after this request's
         * own writes (the seed, the edit) and before the folders are read. */
        uint64_t walk_start=monotonic(),walk_end=walk_start;
        if (s) { sh_snapshot_roots(s,&w->cfg,w->user_programs); custom_watch_arm(w,s); sh_snapshot_scan(s); walk_end=monotonic(); }
        if (s && !error) (void)desk_shell_warm_icons(s,64);   /* deskicons: the menu opens with its icons */
        uint64_t icons_end=monotonic();
        if (!error && w->edit.operation==SH_EDIT_CLEAR) { w->cfg.recent_count=0;memset(w->cfg.recent,0,sizeof(w->cfg.recent)); }
        else { char recent[CFG_PATH_MAX]; sh_recent_merge(&w->cfg,sh_recent_path(recent,sizeof(recent))); }
        pthread_mutex_lock(&w->lock);
        w->result=s;w->error=error;w->dos_folder=dos_folder;w->operation=w->edit.operation;w->ready=1;w->busy=0;
        w->result_gen=gen;w->result_start=started;w->result_end=monotonic();w->result_entries=s ? s->count : 0;
        w->scan_walk_ms=(unsigned)((walk_end-walk_start)/1000000ull);w->scan_icons_ms=(unsigned)((icons_end-walk_end)/1000000ull);
        desk_wake(w->desktop);pthread_mutex_unlock(&w->lock);
    }
    return NULL;
}
static inline int custom_prepare(struct desktop *d)
{
    struct custom_worker *w=&custom_worker;
    if (w->started) return w->desktop==d ? 0 : -EBUSY;
    memset(w,0,sizeof(*w));w->desktop=d;w->seed_count=d->program_count;w->watch_ops=custom_watch_default;
    memcpy(w->seed_programs,d->programs,sizeof(w->seed_programs));
    int e=pthread_mutex_init(&w->lock,NULL);if (e) return -e;
    e=pthread_cond_init(&w->changed,NULL);
    if (e) { pthread_mutex_destroy(&w->lock);return -e; }
    e=pthread_create(&w->thread,NULL,custom_thread,w);
    if (e) { pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->lock);return -e; }
    w->started=1;d->sh.custom_refresh=1;desk_snapshot_pending=custom_snapshot_pending;
    desk_snapshot_current=custom_snapshot_current;return 0;
}
/* fx-animfluid: the answer shows what is already on screen. Both snapshots
 * are zero-filled before the scan fills them (sh_snapshot_load_user), so
 * equal folders give equal bytes; anything else counts as a change and is
 * drawn as before. An edit's answer and a failed one are always adopted. */
static int custom_snapshot_same(const struct sh_folder_snapshot *old,const struct sh_folder_snapshot *fresh,int error,int operation)
{
    return old && fresh && !error && (operation==SH_EDIT_NONE || operation==SH_EDIT_REFRESH) &&
           !memcmp(old,fresh,sizeof(*old));
}
static int custom_recent_same(const struct ciuki_settings *shown,const struct ciuki_settings *merged)
{ return shown->recent_count==merged->recent_count && !memcmp(shown->recent,merged->recent,sizeof(shown->recent)); }
static unsigned custom_adopt_count[2];   /* answers drawn / answers identical to the screen (host tests) */
/* The next request, with the worker's lock held. */
static void custom_request_locked(struct desktop *d)
{
    struct custom_worker *w=&custom_worker;struct desk_shell *s=&d->sh;
    if ((!d->power.state || s->edit.operation) && !w->busy && !w->pending && (s->custom_refresh || s->edit.operation || s->custom_open[0])) {
        w->cfg=s->cfg;w->recent_serial=s->recent_serial;w->edit=s->edit;strcpy(w->open,s->custom_open);
        snprintf(w->user_programs,sizeof(w->user_programs),"%s",s->profile.programs);
        snprintf(w->user_settings,sizeof(w->user_settings),"%s",s->profile.settings);
        w->gen=s->custom_gen_want;
        s->custom_refresh=0;s->edit.operation=0;s->custom_open[0]=0;w->pending=1;
        pthread_cond_signal(&w->changed);
    }
}
static void custom_service(struct desktop *d)
{
    struct custom_worker *w=&custom_worker;struct desk_shell *s=&d->sh;
    if (s->gate || w->desktop!=d) return;
    if (!w->started) {
#ifdef __i386__
        /* Power preparation closes file workers; Cancel reopens them. */
        static uint64_t retry;
        if (d->power.state || d->now_ns<retry) return;
        retry=d->now_ns+2000000000ull;
        int error=custom_prepare(d);
        if (error) { desk_shell_notify_error(d,_("Start menu and taskbar changes cannot be saved"),error);return; }
#else
        return;
#endif
    }
    if (pthread_mutex_trylock(&w->lock)) return;
    int context_open=0;   /* deskicons: a context menu of a Start item is open: its row numbers must stay valid */
    for (int l=0;l<s->levels;l++) if (s->menus[l].ctx) context_open=1;
    if (w->ready && (s->custom_drag>=0 || context_open)) {
        pthread_mutex_unlock(&w->lock);return;
    }
    if (w->ready) {
        struct sh_folder_snapshot *old=s->custom;
        /* fx-animfluid: every Start or folder menu asks for a scan when it
         * opens (the menu shows the file system as of its opening), and each
         * answer rebuilt the open menus and repainted the whole screen, also
         * when nothing had changed: 786,432 pixels composed and uploaded
         * about half a second into every Start menu session (the trial
         * machine's "interact kind=menu ... frame_max_us=130000"). An answer
         * identical to the snapshot on screen changes nothing that is drawn:
         * it only satisfies the menu's wait (fx-menuhold). */
        int same=custom_snapshot_same(old,w->result,w->error,w->operation) &&
                 (w->recent_serial!=s->recent_serial || custom_recent_same(&s->cfg,&w->cfg));
        if (same) { free(w->result);w->result=old;old=NULL; }
        custom_adopt_count[same ? 1 : 0]++;
        s->custom=w->result;w->result=NULL;w->ready=0;
        /* fx-animfluid round 3: one record per scan (the trial machine's
         * check that an unchanged menu no longer scans): its time, the
         * folder walk and the icon warm-up, whether it changed anything, the
         * watch set that now covers it and the menus opened without a scan
         * since the last record. */
        fprintf(stderr,"[desktop] start-scan gen=%u ms=%u walk_ms=%u icons_ms=%u entries=%u same=%d error=%d watched=%u watch=%d opens_current=%u\n",
                w->result_gen,(unsigned)((w->result_end-w->result_start)/1000000ull),w->scan_walk_ms,w->scan_icons_ms,
                w->result_entries,same,w->error,w->watch.count,w->watch.valid,s->custom_opens_current);
        s->custom_opens_current=0;
        if (old && s->custom) for (int l=0;l<s->levels;l++) if (sh_menu_folder(s->menus[l].kind)>=0) {
            unsigned root=(unsigned)sh_menu_folder(s->menus[l].kind),found=SH_FOLDERS;
            if (root<old->folders_count) for (unsigned k=0;k<s->custom->folders_count;k++)
                if (!strcmp(old->folders[root],s->custom->folders[k])) { found=k;break; }
            if (found==SH_FOLDERS) { desk_menu_close(d);break; }
            s->menus[l].kind=SH_MENU_FOLDER_BASE+(int)found;
        }
        /* fx-menuhold: a scan older than the open menu leaves the refresh asked for. */
        s->custom_gen_have=w->result_gen;s->custom_scan_start=w->result_start;s->custom_scan_end=w->result_end;s->custom_entries=w->result_entries;
        free(old);s->custom_refresh=(int)(s->custom_gen_have-s->custom_gen_want)<0;
        if (same) {
            if (w->recent_serial!=s->recent_serial) s->custom_refresh=1;
            custom_watch_service_locked(d);
            custom_request_locked(d);
            pthread_mutex_unlock(&w->lock);
            return;
        }
        desk_shell_custom_updated(d);
        if (w->error && w->dos_folder) {
            char text[320]; desk_dos_folder_text(text,sizeof(text),w->dos_folder); desk_shell_notice(d,_("Programs"),text,1);
        }
        else if (w->error) desk_shell_notify_error(d,_("Taskbar and Start Menu settings"),w->error);   /* fx-l10n: no "&" (accelerator rule) */
        else {
            if (w->operation==SH_EDIT_TOOLBAR) {
                unsigned k=0;for (;k<CFG_TOOLBARS;k++) if (!s->cfg.toolbar_folder[k][0]) break;
                if (k==CFG_TOOLBARS) desk_shell_notify_error(d,_("New Toolbar"),ENOSPC);
                else { strcpy(s->cfg.toolbar_folder[k],w->edit.path);s->want_save=1;s->custom_refresh=1; }
            }
            if (w->recent_serial==s->recent_serial || w->operation==SH_EDIT_CLEAR) {
                memcpy(s->cfg.recent,w->cfg.recent,sizeof(s->cfg.recent));s->cfg.recent_count=w->cfg.recent_count;
                desk_shell_custom_updated(d);
            } else s->custom_refresh=1;
            if (w->operation==SH_EDIT_CLEAR) s->want_save=1;
            /* deskicons: a shortcut was made on the desktop (Create Shortcut, Send To, a drag from Start): read it. */
            if (w->operation==SH_EDIT_ADD && !strcmp(w->edit.destination,sh_desktop_folder())) desk_shell_desktop_rescan(d);
        }
        /* fx-animfluid round 3: a changed answer fills the open menus and
         * the taskbar's toolbars, which desk_shell_custom_updated rebuilt
         * and damaged (old and new boxes); a menu it closed damaged itself.
         * The snapshot feeds nothing else on the screen, so the whole-screen
         * repaint that stood here (786,432 px at 1024x768) is gone. */
    }
    custom_watch_service_locked(d);
    custom_request_locked(d);
    pthread_mutex_unlock(&w->lock);
}
static int custom_busy(void)
{
    struct custom_worker *w=&custom_worker;
    if (!w->started) return 0;
    if (pthread_mutex_trylock(&w->lock)) return 1;
    int busy=w->busy || w->pending;
    pthread_mutex_unlock(&w->lock);return busy;
}
static void custom_stop(void)
{
    struct custom_worker *w=&custom_worker;if (!w->started) return;
    pthread_mutex_lock(&w->lock);w->stop=1;pthread_cond_signal(&w->changed);pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread,NULL);free(w->result);w->result=NULL;
    for (unsigned k=0;w->watch_ops && k<w->watch.count;k++) w->watch_ops->release(w->watch.fd[k]);
    w->watch=(struct custom_watch){0};desk_snapshot_current=NULL;
    pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->lock);w->started=0;
}

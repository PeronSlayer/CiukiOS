/* SPDX-License-Identifier: MIT — G20 file operations on a bounded worker. */
#include "l10n.h"   /* fx-l10n: also when a test includes this file directly */
#include "customize_io.h"
#include "disk_tools_io.h"
#include "start_layout.h"
struct custom_worker {
    pthread_mutex_t lock; pthread_cond_t changed; pthread_t thread;
    int started,stop,pending,busy,ready,error,operation,seeded;
    /* fx-menuhold: the menu generation a request serves, and the published
     * scan's generation, monotonic start/end and entry count. */
    unsigned gen,result_gen,result_entries; uint64_t result_start,result_end;
    unsigned seed_count;struct desk_program seed_programs[DESK_MENU_MAX];
    unsigned recent_serial;
    struct ciuki_settings cfg;
    struct sh_edit_request edit;
    char open[CFG_PATH_MAX];
    char user_programs[CFG_PATH_MAX];   /* fx-acc4: the session's own Start Menu\Programs */
    struct sh_folder_snapshot *result;
    struct desktop *desktop;
};
static struct custom_worker custom_worker;
static int custom_seed(struct custom_worker *w)
{
    /* Once only: deleted default shortcuts must stay deleted after a restart. */
    char marker[CFG_PATH_MAX],layout[CFG_PATH_MAX],names[CFG_PATH_MAX];
    sh_join(marker,sizeof(marker),sh_start_folder(),".g20-seeded");
    sh_join(layout,sizeof(layout),sh_start_folder(),".fx-iconaudit-layout");
    sh_join(names,sizeof(names),sh_start_folder(),".fx-areafix1-names");
    char owned[CFG_PATH_MAX]; sh_join(owned,sizeof(owned),sh_start_folder(),".fx-areafix2-owned");
    /* fx-layout L5: the session's All Users Programs folder (contract 36). */
    const char *programs=sh_programs_folder(); char quick[CFG_PATH_MAX],links[CFG_PATH_MAX];
    struct stat st; int previously_seeded=!stat(marker,&st);
    /* Add the disk-tool links once to existing profiles as well. Keep a
     * separate marker so deleting a link continues to be respected. */
    int installed=0;
    for (unsigned k=0;k<w->seed_count;k++) if (!strcmp(w->seed_programs[k].name,"files")) installed=1;
    if (installed) {
        int r=sh_disk_tools_seed(w->user_programs[0] ? w->user_programs : programs);
        if (r) return r;
    }
    if (previously_seeded) {
        int r=0;
        if (stat(layout,&st)) {
            r=sh_layout_migrate(programs,w->seed_programs,w->seed_count);
            if (!r) r=sh_write_atomic(layout,"1\n",2);
        }
        if (!r && stat(names,&st)) {   /* fx-areafix1: also after an fx-iconaudit move that already ran */
            r=sh_layout_migrate_names(programs,w->seed_programs,w->seed_count);
            if (!r) r=sh_write_atomic(names,"1\n",2);
        }
        if (!r && stat(owned,&st)) {   /* fx-areafix2: a program's own shortcut replaces the Developer one */
            r=sh_layout_migrate_owned(programs,w->seed_programs,w->seed_count);
            if (!r) r=sh_write_atomic(owned,"1\n",2);
        }
        return r;
    }
    int error=sh_layout_seed(programs,w->seed_programs,w->seed_count);
    if (!error) error=sh_mkdirs(sh_quick_folder(quick,sizeof(quick)));
    if (!error) error=sh_mkdirs(sh_links_folder(links,sizeof(links)));
    if (!error) error=sh_write_atomic(layout,"1\n",2);
    if (!error) error=sh_write_atomic(names,"1\n",2);
    if (!error) error=sh_write_atomic(owned,"1\n",2);
    if (!error) error=sh_write_atomic(marker,"1\n",2);
    return error;
}
static int custom_launch_record(const struct desk_launch_record *record)
{ return ciuki_win32_shell_launch(record); }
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
        int seed_error=w->seeded ? 0 : custom_seed(w);w->seeded=1;
        int error=desk_folder_validate_items(w->desktop,&w->edit.item,1);
        if (!error) error=desk_folder_validate_items(w->desktop,&w->edit.destination_item,1);
        if (!error && w->edit.sources_count<=SH_FOLDER_ITEMS) error=desk_folder_validate_items(w->desktop,w->edit.source_items,w->edit.sources_count);
        if (!error) error=sh_edit_apply(&w->edit);
        if (!error && seed_error) error=seed_error;
        if (!error && w->open[0]) error=custom_open_path(w->open);
        struct sh_folder_snapshot *s=calloc(1,sizeof(*s));
        if (!s && !error) error=-ENOMEM;
        if (s) sh_snapshot_load_user(s,&w->cfg,w->user_programs);
        if (s && !error) (void)desk_shell_warm_icons(s,64);   /* deskicons: the menu opens with its icons */
        if (!error && w->edit.operation==SH_EDIT_CLEAR) { w->cfg.recent_count=0;memset(w->cfg.recent,0,sizeof(w->cfg.recent)); }
        else { char recent[CFG_PATH_MAX]; sh_recent_merge(&w->cfg,sh_recent_path(recent,sizeof(recent))); }
        pthread_mutex_lock(&w->lock);
        w->result=s;w->error=error;w->operation=w->edit.operation;w->ready=1;w->busy=0;
        w->result_gen=gen;w->result_start=started;w->result_end=monotonic();w->result_entries=s ? s->count : 0;
        desk_wake(w->desktop);pthread_mutex_unlock(&w->lock);
    }
    return NULL;
}
static inline int custom_prepare(struct desktop *d)
{
    struct custom_worker *w=&custom_worker;
    if (w->started) return w->desktop==d ? 0 : -EBUSY;
    memset(w,0,sizeof(*w));w->desktop=d;w->seed_count=d->program_count;
    memcpy(w->seed_programs,d->programs,sizeof(w->seed_programs));
    int e=pthread_mutex_init(&w->lock,NULL);if (e) return -e;
    e=pthread_cond_init(&w->changed,NULL);
    if (e) { pthread_mutex_destroy(&w->lock);return -e; }
    e=pthread_create(&w->thread,NULL,custom_thread,w);
    if (e) { pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->lock);return -e; }
    w->started=1;d->sh.custom_refresh=1;desk_snapshot_pending=custom_snapshot_pending;return 0;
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
            custom_request_locked(d);
            pthread_mutex_unlock(&w->lock);
            return;
        }
        desk_shell_custom_updated(d);
        if (w->error) desk_shell_notify_error(d,_("Taskbar and Start Menu settings"),w->error);   /* fx-l10n: no "&" (accelerator rule) */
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
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    }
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
    pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->lock);w->started=0;
}

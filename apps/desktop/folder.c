#define _POSIX_C_SOURCE 200809L
#include "../files/object_summary.h"
#include "../files/navigation.h"
#include "../files/link_recovery.h"
/* SPDX-License-Identifier: MIT
 * Explicit Files operations and incremental jobs; idle polls run on a worker. */
#include "desktop.h"
#include "worker_role.h"
#include "input_text.h"
#include "folder.h"
#include "../files/transfer_ui.h"
#include "../files/navigation.h"   /* fx-deskbasics: fm_extension_changes */
#include "desktop_union.h"
#include "profile.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <time.h>
#include "../control/job.h"
#include "l10n.h"   /* fx-l10n */
struct folder_command;
static int folder_async_command(struct desktop *,const struct folder_command *);
static int action_clone(struct fm_model *,const struct fm_model *);
static int folder_execute(struct desktop *,const struct folder_command *);
static int delete_request_bound(struct desktop *,const struct desk_file_item *,unsigned,unsigned);
static int folder_async_service(struct desktop *);
static int folder_async_delete(struct desktop *,int);
static int folder_async_picker(struct desktop *,const struct desk_file_item *);
static int folder_async_check(struct desktop *);
static int folder_async_transfer(struct desktop *,const struct desk_file_item *,unsigned,const struct desk_file_item *,int,int32_t,int32_t);
static int folder_async_legacy_drop(struct desktop *,int);
static void folder_async_destroy(struct desk_folder *);
static void pending_free(struct desk_folder *);
static void hide_free(struct desk_folder *);
static void folder_hidden_sync(struct desktop *);
/* Accepted input owns both physical identities and user values. A copied VFS
 * table must also bypass the union: its callbacks otherwise remap even an
 * already-physical personal path after that file disappears. */
struct folder_command {
    struct fm_model model;
    struct fm_vfs view_fs;
    struct desk_file_item *items, *clipboard; unsigned clipboard_count;
    struct desk_file_item destination, target_item;
    unsigned systems; int focus_unselected; char focused[FM_PATH];
    int command,index,multi;
    unsigned flags,wizard_serial;
    char edit[FM_NAME],name[FM_NAME],target[260],arguments[1024];
};
static const struct fm_vfs *folder_physical_fs(const struct desk_folder *f)
{ return f->merged ? f->merged->base : &f->model.fs; }
const struct fm_vfs *desk_folder_storage(struct desktop *d)
{ return d->sh.folder ? folder_physical_fs(d->sh.folder) : NULL; }
/* These capture functions perform no storage operation and never call the
 * mutable merged-name resolver. Icons own the physical paths they display. */
void desk_folder_media_update(struct desktop *d)
{
    if (!d->sh.folder) return;
    for (unsigned i=0;i<26;i++)
        __atomic_store_n(&d->sh.folder->media_generation[i],d->sh.media.generation[i],__ATOMIC_RELEASE);
}
int desk_folder_capture_meta(struct desktop *d,const char *path,const struct fm_meta *meta,struct desk_file_item *item)
{
    if (!path || !*path || strlen(path)>=sizeof(item->path)) return -EINVAL;
    memset(item,0,sizeof(*item)); strcpy(item->path,path); item->volume=fm_volume(path);
    if (meta) { item->meta=*meta; item->known=1; }
    if (item->volume>='A' && item->volume<='Z') item->generation=d->sh.media.generation[item->volume-'A'];
    return 0;
}
int desk_folder_capture_entry(struct desktop *d,unsigned row,struct desk_file_item *item)
{
    struct desk_folder *f=d->sh.folder;
    if (!f || row>=f->model.count || row+3>=(unsigned)d->sh.icon_count || !d->sh.icons[row+3].argument[0]) return -ENOENT;
    return desk_folder_capture_meta(d,d->sh.icons[row+3].argument,&f->model.entries[row].meta,item);
}
int desk_folder_capture_path(struct desktop *d,const char *path,struct desk_file_item *item)
{
    struct desk_folder *f=d->sh.folder;
    if (f && f->container.path[0] && fm_same_path(path,f->container.path)) return desk_folder_capture_meta(d,path,f->container.known ? &f->container.meta : NULL,item);
    for (unsigned i=0;f && i<f->model.count && i+3<(unsigned)d->sh.icon_count;i++)
        if (fm_same_path(path,d->sh.icons[i+3].argument)) return desk_folder_capture_entry(d,i,item);
    if (d->sh.custom) {
        const struct sh_folder_snapshot *s=d->sh.custom;
        for (unsigned i=0;i<s->count;i++) if (fm_same_path(path,s->entries[i].path))
            return desk_folder_capture_meta(d,path,s->entries[i].meta_known ? &s->entries[i].meta : NULL,item);
        for (unsigned i=0;i<s->folders_count;i++) if (fm_same_path(path,s->folders[i]))
            return desk_folder_capture_meta(d,path,s->folder_meta_known[i] ? &s->folder_meta[i] : NULL,item);
    }
    return desk_folder_capture_meta(d,path,NULL,item);
}
static int item_validate(const struct desk_folder *f,const struct fm_vfs *fs,const struct desk_file_item *item)
{
    if (fm_volume(item->path)!=item->volume) return -ESTALE;
    if (item->generation && (item->volume<'A' || item->volume>'Z')) return -ESTALE;
    if (item->generation && __atomic_load_n(&f->media_generation[item->volume-'A'],__ATOMIC_ACQUIRE)!=item->generation) return -ESTALE;
    struct fm_meta meta; int r=fs->stat_path(fs->ctx,item->path,&meta);
    /* fx-deskbasics: a captured row carries the listing's metadata. CiukiOS's
     * readdir (CIUKI_DIRENT_METADATA, apps/files/vfs.c list) has no device,
     * so its dev is 0 (unknown) while stat returns st_dev = drive+1: comparing
     * the two refused every desktop rename, delete, copy and drag as stale
     * (hardware logs: FA_DRAG_SAVE error=-116). The device identifies the
     * volume only when the capture knew it; the media generation above
     * already fences a replaced medium. */
    if (!r && item->known && ((item->meta.dev && meta.dev!=item->meta.dev) || meta.type!=item->meta.type)) r=-ESTALE;
    if (!r && item->generation && __atomic_load_n(&f->media_generation[item->volume-'A'],__ATOMIC_ACQUIRE)!=item->generation) r=-ESTALE;
    return r;
}
int desk_folder_validate_items(struct desktop *d,const struct desk_file_item *items,unsigned count)
{
    if (!d->sh.folder) return 0;
    for (unsigned i=0;i<count;i++) if (items[i].path[0]) {
        int r=item_validate(d->sh.folder,folder_physical_fs(d->sh.folder),&items[i]); if (r) return r;
    }
    return 0;
}
static void container_snapshot(struct desk_folder *f,const struct fm_model *m,struct desk_file_item *item)
{
    memset(item,0,sizeof(*item)); strcpy(item->path,m->path); item->volume=fm_volume(m->path);
    if (item->volume>='A' && item->volume<='Z') item->generation=__atomic_load_n(&f->media_generation[item->volume-'A'],__ATOMIC_ACQUIRE);
    const struct fm_vfs *fs=folder_physical_fs(f);
    item->known=!fs->stat_path(fs->ctx,item->path,&item->meta);
}
static int items_capture(struct desktop *d,char *const *paths,unsigned count,struct desk_file_item **out)
{
    *out=calloc(count,sizeof(**out)); if (count && !*out) return -ENOMEM;
    for (unsigned i=0;i<count;i++) {
        int r=desk_folder_capture_path(d,paths[i],&(*out)[i]); if (r) { free(*out); *out=NULL; return r; }
    }
    return 0;
}
static char **items_paths(const struct desk_file_item *items,unsigned count)
{
    char **paths=calloc(count,sizeof(*paths)); if (!paths) return NULL;
    for (unsigned i=0;i<count;i++) paths[i]=(char *)items[i].path;
    return paths;
}
/* Picker models use the physical VFS. Result paths are already owned by a
 * listing; plain rows join that listing's path, without any union callback. */
static int model_item(struct desktop *d,const struct fm_model *m,unsigned row,struct desk_file_item *item)
{
    if (row>=m->count) return -ENOENT;
    char path[FM_PATH]; const struct fm_entry *e=&m->entries[row]; int r=0;
    if (e->result) {
        if (e->result>m->result_count) return -ENOENT;
        strcpy(path,m->result_paths[e->result-1]);
    } else if (m->fs.physical) return -ESTALE;
    else r=m->path[0] ? fm_join(path,m->path,e->name) : fm_posix_path(path,e->name);
    return r ? r : desk_folder_capture_meta(d,path,&e->meta,item);
}
/* Each merged enumeration gets a private name map. Freeze physical paths
 * beside its entries before publishing; another poll cannot change that map
 * while a pinned view is still being painted or sorted. */
static int folder_refresh(struct fm_model *m)
{
    if (m->fs.physical!=desk_union_physical) return fm_refresh(m);
    struct fm_vfs view=m->fs; struct desk_union *u=view.ctx;
    struct desk_union *local=desk_union_create(u->base,u->user,u->shared);
    if (!local) return -ENOMEM;
    pthread_mutex_lock(&u->lock);   /* fx-deskitems: the copy hides what the view hides */
    int hidden=u->hidden && !(local->hidden=strdup(u->hidden));
    pthread_mutex_unlock(&u->lock);
    if (hidden) { desk_union_destroy(local); return -ENOMEM; }
    m->fs=local->vfs;
    int r=fm_refresh(m);
    if (!r) {
        fm_result_paths_free(m->result_paths,m->result_count); m->result_paths=calloc(m->count,sizeof(*m->result_paths)); m->result_count=0;
        char *physical=malloc(FM_PATH);
        if ((m->count && !m->result_paths) || !physical) r=-ENOMEM;
        for (unsigned i=0;!r && i<m->count;i++) {
            char logical[FM_PATH];
            r=fm_join(logical,m->path,m->entries[i].name);
            if (!r) r=desk_union_physical(local,logical,physical);
            if (!r && !(m->result_paths[i]=strdup(physical))) r=-ENOMEM;
            if (!r) { m->entries[i].result=i+1; m->result_count++; }
        }
        free(physical);
    }
    m->fs=view; desk_union_destroy(local); return r;
}
static void command_free(struct folder_command *q)
{ if (q) { fm_destroy(&q->model); free(q->items); free(q->clipboard); free(q); } }
struct folder_worker {
    struct desktop *desktop;
    pthread_mutex_t lock; pthread_cond_t changed; pthread_t thread;
    struct fm_model snapshot, result;
    struct fm_summary_job *summary_pending,*summary_done;
    /* fx-bigfolders: the snapshot's names, any number (was 2 x 4,096 16-bit slots); built with the snapshot's copy, so
     * a poll of an unchanged folder still allocates nothing (index_valid 0: no memory, the poll lists again) */
    struct fm_name_index index; int index_valid;
    unsigned revision;
    /* fx-testsgreen: the revision of the listing the snapshot copies; the copy (entries plus its own name pool) is
     * made once per listing, not at every poll (the periodic services allocate nothing: footprint ledger). */
    unsigned snap_revision;
    int snap_valid;
    int pending, busy, ready, stopping, error, different, hide_infotips;
    int bin_full, migrated; uint32_t fixed;   /* G2: the Recycle Bin icon's state, read beside the folder */
    /* fx-w98audit: whether the shared Undo stack holds a step (Edit/desktop
     * menu Undo enablement); re-read only when its file changes. */
    int undo_available, undo_verb; struct fm_meta undo_meta; int undo_known;
    /* fx-sshchk round 3 decision 6: the user's Folder Options (files.view),
     * re-read only when that file changes. */
    struct fm_meta view_meta; int view_known;
    /* fx-sshchk round 5: the Folder Options live in the user's registry;
     * desk_folder_view_changed (WM_SETTINGCHANGE "ShellState") bumps
     * view_generation and the next poll re-reads them (view_seen). */
    unsigned view_generation, view_seen;
    uint32_t view_bits; int view_bits_new;   /* what the last read found, for desk_shell_state_read */
    struct desk_file_item container;
    struct desk_union *merged;                 /* sec-user-05: the per-user Desktop is made here once */
    const char *activity;
};
static const char *folder_path(const struct desktop *d)
{ return d->sh.profile.desktop[0] ? d->sh.profile.desktop : DESK_FOLDER; }
#if defined(__i386__)
#include "../../sdk/sysroot-overlay/include/ciuki/security.h"
/* sec-user-02: the kernel's immutable session credential (call 101 QUERY_SELF), never a user name. */
static int folder_admin_query(void)
{
    struct ciuki_credential c;
    if (ciuki_security_self(&c)) return 0;
    for (unsigned i=0;i<c.group_count && i<sizeof(c.groups)/sizeof(c.groups[0]);i++) if (c.groups[i]==544) return 1;
    return 0;
}
int (*desk_folder_administrator)(void)=folder_admin_query;
#else
int (*desk_folder_administrator)(void);   /* host: an administrator unless a test installs a hook */
#endif
static int folder_admin(void) { return desk_folder_administrator ? desk_folder_administrator()>0 : 1; }
/* fx-deskitems: the merged view hides the shared names this user removed (desktop.cfg extra keys). Copies
 * only when the set changed; called before a poll or an action lists the folder. */
static void folder_hidden_sync(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->merged) return;
    uint32_t hash; size_t n=cfg_hidden_shared_text(&d->sh.cfg,NULL,0,&hash);
    (void)n;
    if (f->hidden_known && hash==f->hidden_hash) return;
    char *text=malloc(CFG_EXTRA_MAX); if (!text) return;
    if (cfg_hidden_shared_text(&d->sh.cfg,text,CFG_EXTRA_MAX,NULL)!=(size_t)-1 && !desk_union_hidden_set(f->merged,text)) {
        f->hidden_hash=hash; f->hidden_known=1;
    }
    free(text);
}
/* fx-deskitems: an entry of the shared (All Users) desktop folder, by its physical path. */
static int item_shared(const struct desk_folder *f, const char *path)
{
    char parent[FM_PATH];
    return f->merged && !fm_parent(parent,path) && fm_same_path(parent,f->merged->shared);
}
int desk_folder_icon_named(const struct desktop *d, const char *name)
{
    const struct desk_folder *f=d->sh.folder;
    if (!f || !name || !*name) return -1;
    int folded=-1;
    for (unsigned i=0;i<f->model.count && (int)i+3<d->sh.icon_count;i++) {
        if (!strcmp(f->model.entries[i].name,name)) return (int)i+3;
        if (folded<0 && !strcasecmp(f->model.entries[i].name,name)) folded=(int)i+3;
    }
    return folded;
}
static int poll_start(struct desk_folder *,struct desktop *,const struct fm_meta *,uint32_t);
static void poll_stop(struct desk_folder *);
static void poll_service(struct desktop *);

/* fx-deskbasics: Windows 98 Explorer wording. The failed operation names the
 * item ("Cannot rename <name>:", title "Error Renaming File", Microsoft KB
 * Q130589) and the reason in words (fm_error_reason, shared with Files);
 * never a raw errno number. */
static void file_error_named(struct desktop *d, int command, const char *name, int r, int notice)
{
    char what[FM_NAME+64], text[FM_NAME+400]; const char *title=_("Desktop");
    if (name && *name) {
        if (command==DF_RENAME) { title=_("Error Renaming File"); snprintf(what,sizeof(what),_("Cannot rename %s:"),name); }
        else if (command==DF_DELETE || command==DF_EMPTY) { title=_("Error Deleting File"); snprintf(what,sizeof(what),_("Cannot delete %s:"),name); }
        else if (command==DF_FOLDER || command==DF_TEXT || command==DF_BITMAP || command==DF_SHORTCUT_FINISH || command==DF_SHORTCUT || command==DF_PASTE_SHORTCUT)
            snprintf(what,sizeof(what),_("Cannot create %s:"),name);
        else if (command==DF_COPY) snprintf(what,sizeof(what),_("Cannot copy %s:"),name);
        else if (command==DF_CUT) snprintf(what,sizeof(what),_("Cannot move %s:"),name);
        else if (command==DF_PROPERTIES) snprintf(what,sizeof(what),_("Cannot read the properties of %s:"),name);
        else snprintf(what,sizeof(what),"%s",_("Cannot complete the file operation:"));
    } else snprintf(what,sizeof(what),"%s",_("Cannot complete the file operation:"));
    snprintf(text,sizeof(text),"%s\n\n%s",what,fm_error_reason(r));
    fprintf(stderr,"[desktop] file-error command=%d error=%d\n",command,r);
    if (notice) desk_shell_notice(d, title, text, 1);
    else desk_shell_message(d, title, text, 1);
}
static void file_error(struct desktop *d, int r, int notice) { file_error_named(d,DF_NONE,NULL,r,notice); }
static void error(struct desktop *d, int r) { file_error(d,r,0); }
/* The name of the item a failed command acted on, for its message. */
static const char *command_item_name(const struct fm_model *m, int command, int index, const char *created)
{
    if ((command==DF_FOLDER || command==DF_TEXT || command==DF_BITMAP || command==DF_SHORTCUT_FINISH) && created && *created) return created;
    if (index>=0 && (unsigned)index<m->count) return m->entries[index].name;
    return NULL;
}
static int command_has_item(int command)
{
    return command==DF_RENAME || command==DF_DELETE || command==DF_CUT ||
        command==DF_COPY || command==DF_SHORTCUT || command==DF_PASTE_INTO || command==DF_PROPERTIES;
}
static int command_bind(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; const struct fm_model *m=&f->model;
    command_free(f->queued); f->queued=NULL;
    struct folder_command *q=calloc(1,sizeof(*q)); if (!q) return -ENOMEM;
    int r=action_clone(&q->model,m);
    if (r) { command_free(q); return r; }
    q->command=f->command; q->index=f->index; q->multi=f->multi;
    q->flags=f->command_flags; q->wizard_serial=f->wizard_serial;
    strcpy(q->edit,f->edit); strcpy(q->name,f->shortcut_name);
    strcpy(q->target,f->shortcut_target); strcpy(q->arguments,f->shortcut_args);
    q->view_fs=m->fs; q->model.fs=*folder_physical_fs(f);
    if (q->command==DF_SHORTCUT_FINISH && !desk_target_url(q->target)) {
        char target[FM_PATH];
        if (!fm_posix_path(target,q->target)) {
            if (f->shortcut_item.path[0] && fm_same_path(target,f->shortcut_item.path)) q->target_item=f->shortcut_item;
            else (void)desk_folder_capture_path(d,target,&q->target_item);
        }
    }
    r=desk_folder_capture_path(d,m->path,&q->destination);
    if (r) { command_free(q); return r; }
    if (f->clipboard_count) {
        q->clipboard=malloc(f->clipboard_count*sizeof(*q->clipboard));
        if (!q->clipboard) { command_free(q); return -ENOMEM; }
        memcpy(q->clipboard,f->clipboard_items,f->clipboard_count*sizeof(*q->clipboard)); q->clipboard_count=f->clipboard_count;
    }
    q->focus_unselected=d->sh.focus_unselected;
    for (int k=0;k<d->sh.icon_count;k++) {
        if (k==d->sh.icon_selected) snprintf(q->focused,sizeof(q->focused),"%s",d->sh.icons[k].argument);
        if (k<3 && desk_shell_icon_marked(d,k)) q->systems|=1u<<k;
        if (q->command==DF_REFRESH && k>=3 && (unsigned)(k-3)<q->model.count)
            q->model.entries[k-3].selected=(unsigned)desk_shell_icon_marked(d,k);
    }
    fm_result_paths_free(q->model.result_paths,q->model.result_count); q->model.result_paths=NULL; q->model.result_count=0;
    if (command_has_item(q->command) && !(q->command==DF_SHORTCUT && q->index<0)) {
        if (q->index<0 || (unsigned)q->index>=m->count) { command_free(q); return -ENOENT; }
        q->model.result_paths=calloc(m->count,sizeof(*q->model.result_paths));
        if (!q->model.result_paths) { command_free(q); return -ENOMEM; }
        q->model.result_count=m->count;
        q->items=calloc(m->count,sizeof(*q->items));
        if (!q->items) { command_free(q); return -ENOMEM; }
        int selected=q->multi && fm_selected(m,NULL);
        for (unsigned i=0;i<m->count;i++) {
            r=desk_folder_capture_entry(d,i,&q->items[i]);
            if (r) { command_free(q); return r; }
            if (!(q->model.result_paths[i]=strdup(q->items[i].path))) { command_free(q); return -ENOMEM; }
            q->model.entries[i].result=i+1;
            q->model.entries[i].selected=selected ? m->entries[i].selected : i==(unsigned)q->index;
        }
    }
    f->queued=q; return 0;
}
void desk_folder_command(struct desktop *d,int command,int index,int multi,unsigned flags)
{
    struct desk_folder *f=d->sh.folder; if (!f) return;
    f->command=command; f->index=index; f->multi=multi; f->command_flags=flags;
    int r=command_bind(d);
    if (r) { f->command=DF_NONE; error(d,r); }
}
static int folder_view_pinned(const struct desktop *d,int completing_rename)
{
    const struct desk_folder *f=d->sh.folder;
    return d->sh.levels || d->sh.band || d->sh.icon_drag>=0 || d->sh.icon_editing>=0 || d->sh.dnd.active || d->sh.dnd.loading ||
        (f->editing>=0 && f->command!=DF_RENAME && !completing_rename);
}
/* fx-sshchk round 5: Folder Options changed (DESK_SETTING_SHELLSTATE): the
 * icons follow them at the next poll, which starts at the next service and
 * hands what it read to desk_shell_state_read. 0: no poll to do it. */
int desk_folder_view_changed(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;
    struct folder_worker *w=f ? f->worker : NULL;
    if (!w) return 0;
    pthread_mutex_lock(&w->lock); w->view_generation++; pthread_mutex_unlock(&w->lock);
    f->poll_ns=0;   /* the next service starts a poll at once */
    return 1;
}
void desk_folder_changed(struct desktop *d)
{
    if (d->sh.folder) d->sh.folder->revision++;
    d->sh.icon_count = 0; d->sh.icon_drag=d->sh.click_icon=-1;
    desk_shell_apply(d);
}
/* fx-sshchk round 3 decision 6: the desktop shows hidden items and the
 * protected system ones exactly as Files does, from the user's Folder
 * Options ("Show hidden files", "Hide protected operating system files"),
 * as Explorer's desktop follows Explorer's Advanced settings. */
/* fx-sshchk round 5: also the whole set as DESK_SHELLSTATE_* bits
 * (DESK_SHELLSTATE_KNOWN when read), for the programs' dialogs. */
/* *retry: the desktop has a registry transport but the Win32 service did
 * not answer yet (early boot): what files.view or the defaults gave is used
 * meanwhile, not announced, and the next poll reads again. */
static uint32_t folder_view_settings(const struct fm_vfs *physical,int *show_hidden,int *hide_system,int *retry)
{
    *show_hidden=0; *hide_system=1; *retry=0;   /* Windows' defaults (fm_init) */
    struct fm_model *view=malloc(sizeof(*view));   /* a model is ~37 KB: never on the stack */
    if (!view) return 0;
    fm_init(view,physical); int attributes=0, registry=0; uint32_t bits=0;
    int r=fm_view_load_store(view,&attributes,&registry);
    *retry=fm_registry_exchange && !registry;
    if (!r) {
        *show_hidden=view->show_hidden; *hide_system=view->hide_system;
        bits=DESK_SHELLSTATE_KNOWN | (view->show_hidden ? DESK_SHELLSTATE_SHOW_HIDDEN : 0u) |
             (view->hide_system ? DESK_SHELLSTATE_HIDE_SYSTEM : 0u) | (view->hide_extensions ? DESK_SHELLSTATE_HIDE_EXTENSIONS : 0u) |
             (attributes ? DESK_SHELLSTATE_ATTRIBUTES : 0u) | (view->single_click ? DESK_SHELLSTATE_SINGLE_CLICK : 0u) |
             (view->separate_windows ? DESK_SHELLSTATE_SEPARATE_WINDOWS : 0u) |
             (view->plain_ntfs ? DESK_SHELLSTATE_PLAIN_NTFS : 0u);
        if (*retry) bits=0;
    }
    fm_destroy(view); free(view);
    return bits;
}
static int folder_init(struct desktop *d, const struct fm_vfs *fs,int deferred)
{
    struct desk_folder *f = calloc(1, sizeof(*f)); if (!f) return -ENOMEM;
    const struct fm_vfs *base=fs;
    /* sec-user-05: a profile desktop merges the folder every user sees. */
    const char *common=profile_common_folder(34);
    if (strcmp(folder_path(d),common)) {
        f->merged=desk_union_create(fs,folder_path(d),common);
        if (!f->merged) { free(f); return -ENOMEM; }
        fs=&f->merged->vfs;
    }
    fm_init(&f->model, fs); fm_init(&f->result,fs); f->dialog_window=-1; f->prompt_window=-1; f->wizard_window=-1; f->editing = -1; f->index = -1; f->undo_state=-1; f->undo_verb=-1;
    int r=0;
    if (f->merged && !deferred) (void)desk_union_ensure(f->merged);   /* sec-user-05: the user's Desktop exists from the start */
    snprintf(f->model.path,sizeof(f->model.path),"%s",folder_path(d));
    /* The worker starts from this read, so its first poll of unchanged Folder Options reads (and allocates) nothing;
     * deferred or registry-retry starts leave view_known 0 and the first poll reads them. Stat before reading. */
    int view_retry=0; uint32_t view_bits=0; struct fm_meta view_meta={0};
    if (!deferred) {
        if (base->stat_path(base->ctx,fm_session_file(FM_SESSION_VIEW),&view_meta)) memset(&view_meta,0,sizeof(view_meta));
        view_bits=folder_view_settings(base,&f->model.show_hidden,&f->model.hide_system,&view_retry);
    }
    if (!deferred) r=folder_refresh(&f->model);
    if (r && f->merged) {   /* not made (yet): the view still lists the All Users items */
        snprintf(f->model.path,sizeof(f->model.path),"%s",folder_path(d)); r=folder_refresh(&f->model);
    }
    if (!r) r=poll_start(f,d,deferred || view_retry ? NULL : &view_meta,view_bits);
    if (r) { fm_destroy(&f->model); desk_union_destroy(f->merged); free(f); return r; }
    f->ready = 1; d->sh.folder = f; desk_folder_media_update(d);
    if (!deferred) container_snapshot(f,&f->model,&f->container);
    desk_folder_changed(d); return 0;
}
int desk_folder_init(struct desktop *d,const struct fm_vfs *fs) { return folder_init(d,fs,0); }
int desk_folder_init_async(struct desktop *d,const struct fm_vfs *fs) { return folder_init(d,fs,1); }
void desk_folder_destroy(struct desktop *d)
{
    if (!d->sh.folder) return;
    desk_folder_shortcut_close(d);
    folder_async_destroy(d->sh.folder);
    command_free(d->sh.folder->queued);
    poll_stop(d->sh.folder);
    fm_transfer_destroy(d->sh.folder->transfer);
    free(d->sh.folder->expected); pending_free(d->sh.folder); free(d->sh.folder->clipboard_items);
    if (d->sh.folder->dialog) du_dialog_close(d->sh.folder->dialog);
    free(d->sh.folder->dialog); free(d->sh.folder->dialog_pixels);
    if (d->sh.folder->prompt) du_dialog_close_all(d->sh.folder->prompt);
    free(d->sh.folder->prompt); free(d->sh.folder->prompt_pixels);
    fm_destroy(&d->sh.folder->clipboard_io);
    fm_destroy(&d->sh.folder->result);
    hide_free(d->sh.folder);   /* fx-deskitems */
    fm_job_destroy(&d->sh.folder->job); fm_destroy(&d->sh.folder->model);
    desk_union_destroy(d->sh.folder->merged);
    free(d->sh.folder); d->sh.folder = NULL;
}
void desk_folder_rename(struct desktop *d, int index)
{
    struct desk_folder *f = d->sh.folder;
    if (!f || f->busy || f->wizard || index < 3 || index>=d->sh.icon_count || (unsigned)(index-3) >= f->model.count) return;
    d->sh.rename_click_ns=0; d->sh.rename_click_armed=0;
    desk_shell_edit_blur(d);
    if(d->sh.text_editors[2]) {du_popups_close(d->sh.text_editors[2]);d->sh.text_editors[2]->count=0;}
    f->editing = index-3; f->select_all = 1; f->extension_pending = 0;
    snprintf(f->edit, sizeof(f->edit), "%s", f->model.entries[f->editing].name);
    snprintf(f->editing_name, sizeof(f->editing_name), "%s", f->model.entries[f->editing].name);   /* fx-deskitems */
    /* fx-deskurgent: a shortcut is edited without its hidden ".lnk" (Explorer's DefView label edit). */
    if (desk_shortcut_hides_extension(f->edit) && f->model.entries[f->editing].meta.type!=FM_DIR) f->edit[strlen(f->edit)-4]=0;
    /* fx-renameedit: the name is selected without its extension (a folder, a name without one and a shortcut
     * shown without its extension are selected whole); the editor is fitted and painted at once. */
    int hidden=strlen(f->edit)<strlen(f->model.entries[f->editing].name);
    f->cursor = (unsigned)du_label_edit_base(f->edit, hidden || f->model.entries[f->editing].meta.type==FM_DIR);
    /* fx-t23verify: the item the editor is on (the area self-test's desk.newfile reads it; FAT names hold no '"') */
    fprintf(stderr,"[desktop] label-edit begin index=%d name=\"%s\"\n",index,f->editing_name);
    desk_focus(d,-1); desk_damage_add(&d->damage,desk_shell_icon_extent(d,index),d->width,d->height);
    desk_shell_label_edit_refit(d);
}
static void rename_close(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; if (!f || f->editing<0) return;
    int index=f->editing+3; f->editing=-1; f->extension_pending=0;
    if (index<d->sh.icon_count) desk_damage_add(&d->damage,desk_shell_icon_extent(d,index),d->width,d->height);
    desk_shell_label_edit_refit(d);
}
/* fx-deskbasics: Windows 98 Explorer's end of an inline rename (shell32
 * DefView label edit). The desktop shows every extension (Files' "Hide file
 * extensions" is a Files view option), so a changed extension asks "If you
 * change a filename extension, the file may become unusable. Are you sure
 * you want to change it?" (Microsoft KB Q132618) before the rename. */
void desk_folder_rename_commit(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;
    if (!f || f->editing<0 || f->extension_pending) return;
    if ((unsigned)f->editing>=f->model.count) { rename_close(d); return; }
    char typed[FM_NAME]; snprintf(typed,sizeof(typed),"%s",f->edit);
    /* Explorer trims surrounding spaces from a typed name. */
    size_t n=strlen(typed); while (n && typed[n-1]==' ') typed[--n]=0;
    size_t skip=strspn(typed," "); if (skip) memmove(typed,typed+skip,strlen(typed+skip)+1);
    if (!typed[0]) {
        desk_shell_message(d,_("Rename"),_("You must type a filename."),1);
        return;   /* the edit stays open, as in Explorer */
    }
    /* The extension a shortcut hides comes back with the typed name. */
    if (f->model.entries[f->editing].meta.type!=FM_DIR && desk_shortcut_hides_extension(f->model.entries[f->editing].name) &&
        !desk_shortcut_hides_extension(typed) && strlen(typed)+4<sizeof(typed)) strcat(typed,".lnk");
    if (!strcmp(typed,f->model.entries[f->editing].name)) { rename_close(d); return; }
    snprintf(f->edit,sizeof(f->edit),"%s",typed);
    /* Preserve the caret's position in the trimmed text, including when
     * validation refuses the rename and leaves the editor open. */
    f->cursor=f->cursor>skip ? f->cursor-(unsigned)skip : 0;
    if (f->cursor>strlen(f->edit)) f->cursor=(unsigned)strlen(f->edit);
    if (fm_extension_changes(&f->model,(unsigned)f->editing,typed)) {
        f->extension_pending=1;
        desk_shell_confirm(d,_("Rename"),_("If you change a filename extension, the file may become unusable.\n\nAre you sure you want to change it?"),
                           DU_DLG_ICON_WARNING,SH_CONFIRM_EXTENSION);
        return;
    }
    desk_folder_command(d,DF_RENAME,f->editing,0,0);
}
int desk_folder_link_read(struct desktop *d, const char *path, struct desk_launch_record *record)
{
    if (!d->sh.folder) return -ENODEV;
    if (d->wake) return d->v3_link_read ? d->v3_link_read(d,path,record) : -EAGAIN;
    const struct fm_vfs *fs=folder_physical_fs(d->sh.folder);
    uint8_t *bytes=malloc(DESK_LINK_BYTES+1); if (!bytes) return -ENOMEM;
    int fd=fs->open(fs->ctx,path,0), r=fd<0 ? fd : 0; unsigned at=0;
    while (!r && at<DESK_LINK_BYTES+1) {
        int n=fs->read(fs->ctx,fd,bytes+at,DESK_LINK_BYTES+1-at);
        if (n<0) { r=n; break; } if (!n) break; at+=(unsigned)n;
    }
    if (fd>=0) { int closed=fs->close(fs->ctx,fd); if (!r) r=closed; }
    if (!r && !desk_link_decode(bytes,at,record)) r=-EINVAL;
    free(bytes); return r;
}
int desk_folder_cached_stat(struct desktop *d,const char *path,struct fm_meta *meta)
{
    struct desk_folder *f=d->sh.folder;
    for (unsigned k=0;f && k<f->model.count;k++) {
        struct desk_file_item item;
        if (!desk_folder_capture_entry(d,k,&item) && fm_same_path(item.path,path)) { *meta=item.meta; return 0; }
    }
    for (unsigned k=0;k<d->v3_link_count;k++) {
        const struct desk_launch_record *r=&d->v3_links[k].launch; char target[FM_PATH];
        if (r->target_type && !fm_posix_path(target,r->target) && fm_same_path(target,path)) {
            *meta=(struct fm_meta){.type=(enum fm_type)(r->target_type-1),.size=r->target_size,.modified=r->target_modified,.dev=r->target_dev,.ino=r->target_ino}; return 0;
        }
    }
    return -EAGAIN;
}
static int folder_link_create(const struct fm_vfs *fs, const char *directory, const char *name,
                              const struct desk_launch_record *record)
{
    if (fm_valid_name(name)) return -EINVAL;
    uint8_t *bytes=malloc(DESK_LINK_BYTES); if (!bytes) return -ENOMEM;
    struct desk_launch_record snapshot=*record;fm_link_identity(fs,&snapshot);
    unsigned size=desk_link_encode(&snapshot,bytes,DESK_LINK_BYTES);
    if (!size) { free(bytes); return -EINVAL; }
    char path[FM_PATH]; int r=fm_join(path,directory,name); if (r) { free(bytes); return r; }
    int fd=fs->open(fs->ctx,path,1); if (fd<0) { free(bytes); return fd; }
    unsigned at=0;
    while (at<size) { int n=fs->write(fs->ctx,fd,bytes+at,size-at); if (n<=0) { r=n<0?n:-EIO; break; } at+=(unsigned)n; }
    free(bytes);
    if (!r) r=fs->sync(fs->ctx,fd);
    int closed=fs->close(fs->ctx,fd); if (!r) r=closed;
    if (r) fs->unlink(fs->ctx,path);
    return r;
}
int desk_folder_link_create(struct desktop *d, const char *directory, const char *name,
                            const struct desk_launch_record *record)
{ return d->sh.folder ? folder_link_create(folder_physical_fs(d->sh.folder),directory,name,record) : -EINVAL; }
enum { F_PROGRESS=850, F_REPLACE, F_RETRY };
/* fx-explorerperf round 3: the clipboard holds a promise (apps/files/model.h fm_clipboard_promise: a copy out of a
 * compressed folder still being extracted). The paste waits for its files, in the job's "Preparing" phase and with
 * its Cancel, as a paste of a delayed-rendered format waits for its owner; at most an hour, polled every 100 ms. */
#define FOLDER_PROMISE_POLL_NS 100000000L
#define FOLDER_PROMISE_POLLS 36000u
static int transfer_cancelled(struct desk_folder *f)
{
    struct files_transfer *w=f->transfer; if (!w) return 1;
    pthread_mutex_lock(&w->lock); int c=w->cancel || w->stopping; pthread_mutex_unlock(&w->lock); return c;
}
static int transfer_prepare(void *arg)
{
    struct desk_folder *f=arg;
    if (f->clipboard_job>0) {
        int r=fm_clipboard_load(&f->clipboard_io);
        for (unsigned polls=0;r==-EINPROGRESS && polls<FOLDER_PROMISE_POLLS && !transfer_cancelled(f);polls++) {
            struct timespec pause; memset(&pause,0,sizeof(pause)); pause.tv_nsec=FOLDER_PROMISE_POLL_NS; nanosleep(&pause,NULL);
            r=fm_clipboard_load(&f->clipboard_io);
        }
        if (r==-EINPROGRESS && transfer_cancelled(f)) r=-ECANCELED;
        if (r) return r;
    }
    for (unsigned i=0;i<f->expected_count;i++) {
        if (f->clipboard_job>0 && i<f->expected_sources) {
            unsigned k=0;
            while (k<f->clipboard_io.clipboard_count && !fm_same_path(f->expected[i].path,f->clipboard_io.clipboard[k])) k++;
            if (k==f->clipboard_io.clipboard_count) continue;
        }
        int r=item_validate(f,&f->job.fs,&f->expected[i]);
        if (r) return r;
    }
    if (f->bin_op==2 && f->job.bin==NULL) {
        fm_job_destroy(&f->job);
        return rb_empty_job(&f->job,folder_physical_fs(f),f->model.fixed);
    }
    if (f->undo_job) { fm_job_destroy(&f->job); return fm_undo_start(&f->job,folder_physical_fs(f)); }
    if (f->clipboard_job>0) {
        enum fm_job_kind kind=f->clipboard_job==2 ? (f->clipboard_io.cut ? FM_MOVE : FM_COPY) : f->job.kind;
        char destination[FM_PATH]; snprintf(destination,sizeof(destination),"%s",f->job.destination);
        fm_job_destroy(&f->job);
        if (!f->clipboard_io.clipboard_count) { f->job.state=FM_DONE; return 0; }
        int e=fm_job_start(&f->job,folder_physical_fs(f),kind,f->clipboard_io.clipboard,f->clipboard_io.clipboard_count,destination);
        if (!e) f->job.record_undo=fm_undo_supported(&f->job.fs);
        return e;
    }
    return 0;
}
static void transfer_complete(void *arg)
{
    struct desk_folder *f=arg;
    if (f->job.state==FM_DONE && f->job.kind==FM_MOVE && !f->job.skipped && !f->job.kept && !f->job.kept_folders && f->clipboard_job && f->clipboard_io.cut)
        fm_clipboard_consume(&f->clipboard_io);
    snprintf(f->result.path,sizeof(f->result.path),"%s",f->model.path);
    f->result.sort=f->model.sort; f->result.descending=f->model.descending;
    f->result_error=folder_refresh(&f->result);
    if (!f->result_error) container_snapshot(f,&f->result,&f->result_container);
    f->bin_full_job=rb_full(&f->result.fs,f->model.fixed);   /* G2: the bin may have changed with this job */
}
static void dialog_event(struct du_ui *ui, const struct du_event *e, void *arg)
{
    (void)ui; struct desktop *d=arg; struct desk_folder *f=d->sh.folder;
    if (e->type!=DU_EV_DIALOG || !f->busy) return;
    if (e->id==F_PROGRESS) fm_transfer_command(f->transfer,1,-1);
    f->progress_ns=0;
}
/* fx-nestdlg round 2 (docs/validation/fx-nestdlg.md): the desktop's copy
 * errors and Confirm File/Folder Replace sit over the Copying window as in
 * Files (Explorer's SHFileOperation prompts are owned by its progress
 * window): their own built-in window DESK_INTERNAL_TRANSFER_PROMPT, owned by
 * the Copying window (desk_modal_target disables it; a click on it beeps and
 * flashes the prompt), sized from the message box and centred on it inside
 * the work area as the desktop places a program's dialog. The Copying window
 * keeps its size, title and last progress below. */
static int prompt_id(const struct desk_folder *f)
{ return f->prompt && f->prompt_window>=0 ? du_dialog_id(f->prompt) : 0; }
static int prompt_due(const struct desk_folder *f, const struct transfer_view *v)
{ return (v->retry_error && prompt_id(f)!=F_RETRY) || (!v->retry_error && v->state==FM_REPLACE && prompt_id(f)!=F_REPLACE); }
static void prompt_answer(struct desk_folder *f, int id, int index)
{
    if (id==F_REPLACE) fm_transfer_command(f->transfer,0,index==0 ? FM_YES : index==1 ? FM_YES_ALL : index==2 ? FM_NO : FM_CANCEL);
    else if (id==F_RETRY) fm_transfer_command(f->transfer,index!=0,index==0 ? FM_YES : -1);
}
static void prompt_event(struct du_ui *ui, const struct du_event *e, void *arg)
{
    (void)ui; struct desktop *d=arg; struct desk_folder *f=d->sh.folder;
    if (e->type!=DU_EV_DIALOG || !f) return;
    if (f->busy) prompt_answer(f,e->id,e->index);
    f->prompt_answered=1; f->progress_ns=0;
}
static void prompt_close(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; int i=f->prompt_window;
    f->prompt_window=-1; f->prompt_answered=0;
    if (f->prompt) du_dialog_close_all(f->prompt);
    /* desk_drop_client gives the activation back to the owner. */
    if (i>=0 && d->clients[i].window && d->clients[i].internal==DESK_INTERNAL_TRANSFER_PROMPT) desk_drop_client(d,i);
}
/* After the input that answered: the window goes, the Copying window is active again. */
static void prompt_finish(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;
    if (f && f->prompt_answered) prompt_close(d);
}
static void window_fit(struct desktop *d, int i, const struct du_ui *u)
{
    struct desk_client *c=&d->clients[i]; struct desk_box old=desk_outer(c);
    unsigned w=(unsigned)u->dialog.box.w-2*DESK_BORDER, h=(unsigned)u->dialog.box.h-DESK_TITLE-DESK_BORDER;
    if (c->info.width!=w || c->info.height!=h) {
        c->info.width=w; c->info.height=h;
        c->frame.w=(int)w+2*DESK_BORDER; c->frame.h=(int)h+DESK_TITLE+DESK_BORDER;
        desk_damage_add(&d->damage,old,d->width,d->height);
    }
    snprintf(c->title,sizeof(c->title),"%.63s",u->dialog.title);
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
}
static void prompt_open(struct desktop *d, struct transfer_view *v)
{
    struct desk_folder *f=d->sh.folder;
    int id=v->retry_error ? F_RETRY : F_REPLACE;
    if (prompt_id(f)==id) return;
    if (!f->prompt) {
        f->prompt=calloc(1,sizeof(*f->prompt)); f->prompt_pixels=calloc(600*400,4);
        if (!f->prompt || !f->prompt_pixels) { free(f->prompt); free(f->prompt_pixels); f->prompt=NULL; f->prompt_pixels=NULL; }
        else { du_init(f->prompt,f->prompt_pixels,600,400); f->prompt->event=prompt_event; f->prompt->user=d; }
    }
    int r=-ENOMEM;
    if (f->prompt) {
        du_dialog_close_all(f->prompt);
        r=id==F_RETRY ? fm_retry_dialog(f->prompt,F_RETRY,v) : fm_replace_dialog(f->prompt,F_REPLACE,v);
    }
    int i=f->prompt_window;
    if (!r && (i<0 || !d->clients[i].window || d->clients[i].internal!=DESK_INTERNAL_TRANSFER_PROMPT)) {
        /* Active when the Copying window is; otherwise a notice behind the
         * foreground program, as the Copying window itself. */
        int active=f->dialog_window>=0 && d->focus==f->dialog_window;
        i=active ? desk_internal_open(d,DESK_INTERNAL_TRANSFER_PROMPT) : desk_internal_notice(d,DESK_INTERNAL_TRANSFER_PROMPT);
        f->prompt_window=i;
        if (i>=0) desk_sound(d,du_message_sound(f->prompt->dialog.icon));
    }
    if (r || i<0) {   /* no memory or no window: Cancel, as when the Copying window cannot open */
        prompt_close(d); prompt_answer(f,id,id==F_RETRY ? 1 : 3); return;
    }
    window_fit(d,i,f->prompt);
}
uint64_t desk_folder_progress_delay_ns;
static void dialog_update(struct desktop *d, struct transfer_view *v)
{
    struct desk_folder *f=d->sh.folder; struct du_ui *u=f->dialog;
    if (!u) return;
    int prompt=v->retry_error || v->state==FM_REPLACE;
    /* fx-extractprogress: Explorer opens its progress window only after the operation has run for about a second
     * (50 ms of slack for the service period); a prompt, or a window already open, is never delayed. */
    if (!prompt && f->dialog_window<0 && desk_folder_progress_delay_ns && d->now_ns &&
        d->now_ns-f->job_started_ns+50000000ull<desk_folder_progress_delay_ns) return;
    /* Below a prompt the Copying window keeps what it showed (the view's
     * names are rewritten for display by fm_progress_dialog). */
    if (!prompt || !u->dialog.kind) fm_progress_dialog(u,F_PROGRESS,f->display_kind,f->destination,v,f->transfer->started_at);
    int i=f->dialog_window;
    if (i<0 || !d->clients[i].window) i=f->dialog_window=desk_internal_notice(d,DESK_INTERNAL_TRANSFER);
    if (i<0) { prompt_close(d); fm_transfer_command(f->transfer,1,-1); return; }
    window_fit(d,i,u);
    if (prompt) prompt_open(d,v);
    else if (f->prompt_window>=0) prompt_close(d);   /* answered or cancelled elsewhere */
}
int desk_folder_prompt_size(const struct desktop *d, uint32_t *w, uint32_t *h)
{
    const struct desk_folder *f=d->sh.folder;
    if (!f || !f->prompt || !f->prompt->dialog.kind) return 0;
    *w=(uint32_t)(f->prompt->dialog.box.w-2*DESK_BORDER); *h=(uint32_t)(f->prompt->dialog.box.h-DESK_TITLE-DESK_BORDER);
    return 1;
}
static void dialog_blit(struct desktop *d, struct du_ui *u, struct desk_box content, struct desk_box clip)
{
    if (u->dirty) du_render(u);
    struct desk_box b; if (!desk_intersect(content,clip,&b)) return;
    int sx=u->dialog.box.x+DESK_BORDER, sy=u->dialog.box.y+DESK_TITLE;
    for (int y=b.y;y<b.y+b.h;y++)
        memcpy(d->pixels+(size_t)y*d->width+b.x,u->canvas.pixels+(size_t)(sy+y-content.y)*u->canvas.width+sx+b.x-content.x,(size_t)b.w*4);
}
void desk_folder_prompt_paint(struct desktop *d, struct desk_box content, struct desk_box clip)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->prompt || !f->prompt->dialog.kind) return;
    dialog_blit(d,f->prompt,content,clip);
}
static void dialog_press(struct du_ui *u, struct desk_box c, int x, int y)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=x-c.x+u->dialog.box.x+DESK_BORDER,.value2=y-c.y+u->dialog.box.y+DESK_TITLE};
    du_input(u,&e); e=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1}; du_input(u,&e);
    e.value=0; du_input(u,&e);
}
void desk_folder_prompt_click(struct desktop *d, int x, int y)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->prompt || f->prompt_window<0) return;
    dialog_press(f->prompt,desk_content(&d->clients[f->prompt_window]),x,y);
    f->progress_ns=0; prompt_finish(d);
}
void desk_folder_prompt_cancel(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->prompt || f->prompt_window<0) return;
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=DU_KEY_ESC,.value=1}; du_input(f->prompt,&e);
    e.value=0; du_input(f->prompt,&e);
    if (!f->prompt_answered && f->busy) prompt_answer(f,du_dialog_id(f->prompt),f->prompt->dialog.cancel);
    f->prompt_answered=1; f->progress_ns=0; prompt_finish(d);
}
void desk_folder_prompt_closed(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; if (!f || f->prompt_window<0) return;
    /* The window went another way (the desktop dropped it): Cancel. */
    int id=prompt_id(f), cancel=f->prompt ? f->prompt->dialog.cancel : 1;
    f->prompt_window=-1;
    if (id && f->busy && !f->prompt_answered) prompt_answer(f,id,cancel);
    f->prompt_answered=0; f->progress_ns=0;
    if (f->prompt) du_dialog_close_all(f->prompt);
}
void desk_folder_dialog_paint(struct desktop *d, struct desk_box content, struct desk_box clip)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->dialog) return;
    dialog_blit(d,f->dialog,content,clip);
}
void desk_folder_dialog_click(struct desktop *d, int x, int y)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->dialog || f->dialog_window<0) return;
    if (f->prompt_window>=0) return;   /* disabled below its prompt (the desktop beeps and flashes it) */
    dialog_press(f->dialog,desk_content(&d->clients[f->dialog_window]),x,y); f->progress_ns=0;
}
void desk_folder_dialog_key(struct desktop *d, int code, int value)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->dialog) return;
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=value};
    if (f->prompt && f->prompt_window>=0) { du_input(f->prompt,&e); f->progress_ns=0; prompt_finish(d); return; }   /* the innermost window */
    du_input(f->dialog,&e); f->progress_ns=0;
}
void desk_folder_cancel(struct desktop *d)
{ if (d->sh.folder && d->sh.folder->busy) fm_transfer_command(d->sh.folder->transfer,1,-1); }
static int job_begin(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;
    if (!f->dialog) {
        f->dialog=calloc(1,sizeof(*f->dialog)); f->dialog_pixels=calloc(600*400,4);
        if (!f->dialog || !f->dialog_pixels) { free(f->dialog); free(f->dialog_pixels); f->dialog=NULL; f->dialog_pixels=NULL; return -ENOMEM; }
        du_init(f->dialog,f->dialog_pixels,600,400); f->dialog->event=dialog_event; f->dialog->user=d;
    }
    if (f->job.kept_pending) return -EBUSY;
    free(f->expected); f->expected=NULL; f->expected_count=f->expected_sources=0;
    fm_destroy(&f->clipboard_io); fm_init(&f->clipboard_io,folder_physical_fs(f));
    int created=!f->transfer;
    int r=fm_transfer_create(&f->transfer,&f->job); if (r) return r;
    f->transfer->interactive_errors=1;
    if (created) { f->transfer->notify=d->wake; f->transfer->notify_ctx=d->wake_ctx; }
    f->transfer->prepare=transfer_prepare; f->transfer->complete=transfer_complete; f->transfer->ctx=f;
    fm_job_destroy(&f->job);
    return 0;
}
static int job_launch(struct desktop *d, const char *to)
{
    struct desk_folder *f=d->sh.folder;
    snprintf(f->destination,sizeof(f->destination),"%s",to ? to : "");
    f->busy=1; f->revision++; f->progress_ns=f->job_started_ns=d->now_ns;
    /* Initialize the visible dialog before handing ownership to the worker. */
    struct transfer_view *view=&f->transfer->ui_view;
    memset(view,0,sizeof(*view)); view->state=FM_RUNNING; view->counting=view->preparing=1;
    snprintf(view->source,sizeof(view->source),"%s",f->job.sources[0]);
    fm_transfer_reset(f->transfer); dialog_update(d,view);
    if (f->dialog_window<0 && !desk_folder_progress_delay_ns) { f->busy=0; fm_job_destroy(&f->job); return -ENOMEM; }
    fm_transfer_submit(f->transfer); return 0;
}
/* Transfer guards are copied from the accepted request, never reconstructed
 * from whatever entries happen to be displayed when the queue dispatches. */
static int job(struct desktop *d,enum fm_job_kind kind,const struct desk_file_item *items,unsigned n,
               const struct desk_file_item *to,int clipboard)
{
    struct desk_folder *f=d->sh.folder;
    int r=job_begin(d); if (r) return r;
    f->undo_job=0; f->clipboard_job=clipboard; f->display_kind=kind; f->bin_op=0;
    char *placeholder[]={"/system/settings/files.clip"};
    char **paths=items_paths(items,n);
    if (n && !paths) return -ENOMEM;
    r=fm_job_start(&f->job,folder_physical_fs(f),kind,clipboard ? placeholder : paths,clipboard ? 1 : n,to ? to->path : NULL);
    free(paths); if (r) return r;
    f->expected_sources=n; f->expected_count=n+(to ? 1u : 0u);
    f->expected=calloc(f->expected_count,sizeof(*f->expected));
    if (f->expected_count && !f->expected) return -ENOMEM;
    if (n) memcpy(f->expected,items,n*sizeof(*items));
    if (to) f->expected[n]=*to;
    f->job.record_undo=fm_undo_supported(&f->job.fs);
    return job_launch(d,to ? to->path : NULL);
}
/* G2 Recycle Bin jobs: Delete (RB_RECYCLE) and Empty (RB_PURGE) run on the same worker and dialog. */
enum { BIN_DELETE = 1, BIN_EMPTY };
static uint32_t folder_fixed(const struct desktop *d)
{ return d->sh.media.version ? rb_fixed_mask(d->sh.media.removable_mask,d->sh.media.type) : 0; }
static int bin_job(struct desktop *d, int op, char *const *paths, unsigned n, unsigned flags)
{
    struct desk_folder *f=d->sh.folder;
    int r=job_begin(d); if (r) return r;
    f->undo_job=0; f->clipboard_job=0; f->display_kind=FM_DELETE; f->model.fixed=folder_fixed(d);
    char *placeholder[]={"/RECYCLED"};
    r=op==BIN_DELETE ? rb_delete_job(&f->job,folder_physical_fs(f),paths,n,&f->policy,f->model.fixed,flags) :
        d->wake ? fm_job_start(&f->job,folder_physical_fs(f),FM_DELETE,placeholder,1,NULL) : rb_empty_job(&f->job,folder_physical_fs(f),f->model.fixed);
    if (r) return r;
    if (op==BIN_DELETE && n) {
        f->expected=calloc(n,sizeof(*f->expected)); if (!f->expected) return -ENOMEM;
        f->expected_count=n;
        for (unsigned i=0;i<n;i++) {
            f->expected[i]=f->pending_items[i];
        }
    }
    f->bin_op=op; f->job.record_undo=fm_undo_supported(&f->job.fs);
    return job_launch(d,"");
}
static void pending_free(struct desk_folder *f)
{
    for (unsigned i=0;f->pending && i<f->pending_count;i++) free(f->pending[i]);
    free(f->pending); f->pending=NULL; f->pending_count=0;
    free(f->pending_items); f->pending_items=NULL;
}
/* Asks (unless the policy says not to), then deletes: Windows 98's confirmation wording. */
int desk_folder_delete_request(struct desktop *d,char *const *paths,unsigned count,unsigned flags)
{
    struct desk_file_item *items=NULL; int r=items_capture(d,paths,count,&items);
    if (!r) r=desk_folder_delete_items(d,items,count,flags);
    free(items); return r;
}
int desk_folder_delete_items(struct desktop *d,const struct desk_file_item *items,unsigned count,unsigned flags)
{ return delete_request_bound(d,items,count,flags); }
/* fx-deskitems: the shared items and the user's own ones a Standard user's Delete was given; freed after the answer. */
static void hide_free(struct desk_folder *f)
{
    free(f->hide_items); f->hide_items=NULL; f->hide_count=0;
    free(f->after_items); f->after_items=NULL; f->after_count=0;
}
/* fx-deskitems: Windows keeps what every user sees out of a Standard user's reach (Windows XP: "Access is denied"
 * for an All Users desktop item, Microsoft KB 298312 restoring that refusal after a Windows 98 upgrade). CiukiOS
 * asks instead whether to remove the shared entries from this user's desktop only; the files stay for the
 * others. The user's own items in the same selection are deleted afterwards with the usual question. */
static int hide_request(struct desktop *d,const struct desk_file_item *items,unsigned count,unsigned shared,unsigned flags)
{
    struct desk_folder *f=d->sh.folder;
    hide_free(f);
    f->hide_items=malloc(shared*sizeof(*items));
    f->after_items=count>shared ? malloc((count-shared)*sizeof(*items)) : NULL;
    if (!f->hide_items || (count>shared && !f->after_items)) { hide_free(f); return -ENOMEM; }
    for (unsigned i=0;i<count;i++) {
        if (item_shared(f,items[i].path)) f->hide_items[f->hide_count++]=items[i];
        else f->after_items[f->after_count++]=items[i];
    }
    f->delete_flags=flags;
    char title[64], text[FM_NAME+400];
    if (shared==1) {
        int folder=f->hide_items[0].known ? f->hide_items[0].meta.type==FM_DIR : 0;
        snprintf(title,sizeof(title),"%s",folder ? _("Confirm Folder Delete") : _("Confirm File Delete"));
        snprintf(text,sizeof(text),_("'%.120s' is shared by all users of this computer, and only an administrator can delete it.\n\nDo you want to remove it from your desktop? The other users keep it."),
                 fm_basename(f->hide_items[0].path));
    } else {
        snprintf(title,sizeof(title),"%s",_("Confirm Multiple File Delete"));
        snprintf(text,sizeof(text),P_("%u of these items is shared by all users of this computer, and only an administrator can delete it.\n\nDo you want to remove it from your desktop? The other users keep it.",
                                      "%u of these items are shared by all users of this computer, and only an administrator can delete them.\n\nDo you want to remove them from your desktop? The other users keep them.",shared),
                 shared);
    }
    desk_shell_confirm(d,title,text,DU_DLG_ICON_QUESTION,SH_CONFIRM_HIDE_SHARED);
    return 0;
}
/* fx-deskitems: Yes to the question above. The names join this user's hidden set (desktop.cfg) and leave his
 * saved positions; a refresh lists the desktop without them, then the user's own items are deleted. */
static void hide_confirmed(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; int stored=1;
    for (unsigned i=0;i<f->hide_count;i++) {
        const char *name=fm_basename(f->hide_items[i].path);
        if (!cfg_hidden_shared_add(&d->sh.cfg,name)) stored=0;
        else cfg_icon_forget(&d->sh.cfg,name);
    }
    free(f->hide_items); f->hide_items=NULL; f->hide_count=0;
    d->sh.want_save=1; folder_hidden_sync(d);
    if (!stored) {
        free(f->after_items); f->after_items=NULL; f->after_count=0;
        desk_shell_message(d,_("Desktop"),_("No space remains in desktop.cfg to remove more shared items from your desktop."),1);
        return;
    }
    desk_folder_command(d,DF_REFRESH,-1,0,0);   /* its completion continues with f->after_items */
}
static int delete_request_bound(struct desktop *d,const struct desk_file_item *items,unsigned count,unsigned flags)
{
    struct desk_folder *f=d->sh.folder;
    if (!f || d->power.state) return -EAGAIN;
    if (f->busy || f->wizard || f->action) return -EBUSY;
    if (!count) return -ENOENT;
    unsigned shared=0;
    for (unsigned i=0;i<count;i++) shared+=item_shared(f,items[i].path)!=0;
    if (shared && !folder_admin()) { pending_free(f); return hide_request(d,items,count,shared,flags); }
    /* fx-deskitems: an administrator's delete of one shared folder that is a bundled installer's desktop folder
     * (its name is a folder of the protected installer store, scripts/q3a_demo.py) offers the store afterwards. */
    f->installer[0]=f->installer_source[0]=0;
    if (shared==1 && count==1 && items[0].known && items[0].meta.type==FM_DIR &&
        snprintf(f->installer,sizeof(f->installer),"%s/%s",DESK_INSTALLER_STORE,fm_basename(items[0].path))<(int)sizeof(f->installer))
        snprintf(f->installer_source,sizeof(f->installer_source),"%s",items[0].path);
    else f->installer[0]=0;
    pending_free(f);
    f->pending=calloc(count,sizeof(*f->pending)); if (!f->pending) return -ENOMEM;
    f->pending_items=malloc(count*sizeof(*items));
    if (!f->pending_items) { pending_free(f); return -ENOMEM; }
    memcpy(f->pending_items,items,count*sizeof(*items));
    for (unsigned i=0;i<count;i++) {
        f->pending[i]=strdup(items[i].path);
        if (!f->pending[i]) { f->pending_count=i; pending_free(f); return -ENOMEM; }
    }
    f->pending_count=count; f->delete_flags=flags;
    if (d->wake) return folder_async_delete(d,0);
    for (unsigned i=0;i<count;i++) {
        int r=item_validate(f,folder_physical_fs(f),&items[i]);
        if (r) { pending_free(f); return r; }
    }
    if (rb_policy_load(folder_physical_fs(f),&f->policy)) rb_policy_default(&f->policy);
    f->model.fixed=folder_fixed(d);
    if (f->installer[0]) {
        struct fm_meta store;
        if (folder_physical_fs(f)->stat_path(folder_physical_fs(f)->ctx,f->installer,&store) || store.type!=FM_DIR) f->installer[0]=f->installer_source[0]=0;
    }
    if (!f->policy.confirm) { desk_folder_confirmed(d,SH_CONFIRM_DELETE); return 0; }
    struct fm_meta meta; int folder=count==1 && !folder_physical_fs(f)->stat_path(folder_physical_fs(f)->ctx,items[0].path,&meta) && meta.type==FM_DIR;
    int recycle=rb_classify(&f->policy,f->model.fixed,flags,f->pending,count)!=0;
    char title[64], text[FM_NAME+200];
    rb_delete_prompt(count,folder,fm_basename(items[0].path),recycle,title,sizeof(title),text,sizeof(text));
    desk_shell_confirm(d,title,text,recycle ? DU_DLG_ICON_QUESTION : DU_DLG_ICON_WARNING,SH_CONFIRM_DELETE);
    return 0;
}
void desk_folder_empty_request(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;
    if (!f || d->power.state || f->busy || f->action) return;
    if (d->wake) { int e=folder_async_delete(d,1); if (e) error(d,e); return; }
    if (rb_policy_load(folder_physical_fs(f),&f->policy)) rb_policy_default(&f->policy);
    f->model.fixed=folder_fixed(d);
    if (!f->bin_full) { desk_shell_message(d,_("Recycle Bin"),_("The Recycle Bin is already empty."),0); return; }
    if (!f->policy.confirm) { desk_folder_confirmed(d,SH_CONFIRM_EMPTY); return; }
    char title[64], text[FM_NAME+200];
    rb_delete_prompt(0,0,"",0,title,sizeof(title),text,sizeof(text));
    desk_shell_confirm(d,title,text,DU_DLG_ICON_WARNING,SH_CONFIRM_EMPTY);
}
void desk_folder_confirmed(struct desktop *d, int action)
{
    struct desk_folder *f=d->sh.folder; if (!f) return;
    if (action==SH_CONFIRM_EXTENSION) {
        if (!f->extension_pending || f->editing<0) return;
        f->extension_pending=0; desk_folder_command(d,DF_RENAME,f->editing,0,0); return;
    }
    if (action==SH_CONFIRM_HIDE_SHARED) { if (f->hide_count) hide_confirmed(d); return; }
    if (action==SH_CONFIRM_INSTALLER) {
        /* fx-deskitems: the store goes the way of its desktop folder (Recycle Bin, or at once with Shift). */
        if (!f->installer[0]) return;
        f->installer_source[0]=0;
        pending_free(f);
        struct desk_file_item store;
        int r=desk_folder_capture_path(d,f->installer,&store);   /* no I/O: the worker validates it */
        if (!r) {
            f->pending=calloc(1,sizeof(*f->pending)); f->pending_items=malloc(sizeof(*f->pending_items));
            if (!f->pending || !f->pending_items || !(f->pending[0]=strdup(f->installer))) r=-ENOMEM;
            else { f->pending_items[0]=store; f->pending_count=1; }
        }
        if (!r) r=bin_job(d,BIN_DELETE,f->pending,1,f->installer_flags);
        pending_free(f); f->installer[0]=0;
        if (r==-EBUSY) desk_shell_message(d,_("Desktop"),_("Another file operation is in progress.\nTry again when it has finished."),1);
        else if (r) error(d,r);
        return;
    }
    int r=0;
    if (action==SH_CONFIRM_DELETE && f->pending_count) { f->installer_flags=f->delete_flags; r=bin_job(d,BIN_DELETE,f->pending,f->pending_count,f->delete_flags); }
    else if (action==SH_CONFIRM_EMPTY) { r=bin_job(d,BIN_EMPTY,NULL,0,0); if (!r) f->bin_op=BIN_EMPTY; }
    pending_free(f);
    if (r==-EBUSY) desk_shell_message(d,_("Desktop"),_("Another file operation is in progress.\nTry again when it has finished."),1);
    else if (r) error(d,r);
}
void desk_folder_cancelled(struct desktop *d)
{
    if (!d->sh.folder) return;
    if (d->sh.folder->extension_pending) rename_close(d);   /* No keeps the original name */
    pending_free(d->sh.folder);
    hide_free(d->sh.folder);   /* fx-deskitems: No keeps the shared items and the user's own ones */
    d->sh.folder->installer[0]=d->sh.folder->installer_source[0]=0;
}
void desk_folder_drop(struct desktop *d, int source, int copy)
{
    /* source == -1: desktop selection; otherwise Files has published it. */
    struct desk_folder *f=d->sh.folder; if (!f || f->busy || f->action || d->power.state) return;
    if (source<0) {
        int e=folder_async_legacy_drop(d,copy); if (e) error(d,e); return;
    }
    struct desk_file_item destination;
    int r=desk_folder_capture_path(d,folder_path(d),&destination);
    for (int i=3;!r && i<d->sh.icon_count;i++) if ((unsigned)(i-3)<f->model.count &&
        f->model.entries[i-3].meta.type==FM_DIR && desk_contains(d->sh.icons[i].box,d->mouse_x,d->mouse_y)) {
        r=desk_folder_capture_entry(d,(unsigned)(i-3),&destination); break;
    }
    int target=desk_hit(d,d->mouse_x,d->mouse_y);
    if (!r && target>=0 && d->clients[target].program==DESK_APP_FILES && desk_contains(desk_content(&d->clients[target]),d->mouse_x,d->mouse_y)) {
        struct ciuki_message msg; struct desk_box b=desk_content(&d->clients[target]);
        desk_message(&msg,DESK_FILE_DROP,16); msg.data[0]=(uint8_t)d->clients[target].version; msg.data[2]=(uint8_t)d->clients[target].minor;
        desk_put32(msg.data+4,copy ? 1u : 0u); desk_put32(msg.data+8,(uint32_t)(d->mouse_x-b.x)); desk_put32(msg.data+12,(uint32_t)(d->mouse_y-b.y));
        desk_queue(d,target,&msg);
    } else if (!r && target<0 && d->mouse_y>=DESK_TOPBAR && d->mouse_y<(int)d->height-DESK_TASKBAR_H)
        r=job(d,copy ? FM_COPY : FM_MOVE,NULL,0,&destination,1);
    if (r) error(d,r);
}

int desk_folder_drag_save(struct desktop *d, char *const *paths, const char *types, unsigned count)
{ return d->sh.folder ? fm_drag_save(folder_physical_fs(d->sh.folder),paths,types,count) : -ENODEV; }
int desk_folder_drag_load(struct desktop *d, char ***paths, char **types, unsigned *count)
{
    *paths=NULL; *types=NULL; *count=0;
    if (!d->sh.folder) return -ENODEV;
    const struct fm_vfs *fs=folder_physical_fs(d->sh.folder);
    int r=fm_drag_load(fs,paths,types,count);
    /* fx-explorerperf round 4: a promise's items (shell.h DESK_DRAG_PROMISED) */
    if (r==-EINPROGRESS && !fm_drag_load_promise(fs,paths,types,count)) r=DESK_DRAG_PROMISED;
    return r;
}
int desk_folder_transfer(struct desktop *d, char *const *paths, unsigned count, const char *destination,
                         unsigned effect, int trash, int place, int32_t x, int32_t y)
{
    struct desk_file_item *items=NULL,to;
    int r=items_capture(d,paths,count,&items);
    if (!r) r=desk_folder_capture_path(d,destination,&to);
    if (!r) r=desk_folder_transfer_items(d,items,count,&to,effect,trash,place,x,y);
    free(items); return r;
}
int desk_folder_transfer_items(struct desktop *d,const struct desk_file_item *items,unsigned count,const struct desk_file_item *to,
                               unsigned effect,int trash,int place,int32_t x,int32_t y)
{
    struct desk_folder *f=d->sh.folder;
    if (!f || d->power.state) return -EAGAIN;
    if (f->busy || f->wizard || f->action) return -EBUSY;
    if (!count) return -ENOENT;
    if (trash) return desk_folder_delete_items(d,items,count,0);
    if (effect==FM_EFFECT_LINK) return folder_async_transfer(d,items,count,to,place,x,y);
    if (effect!=FM_EFFECT_COPY && effect!=FM_EFFECT_MOVE) return -EINVAL;
    f->revision++;
    int r=job(d,effect==FM_EFFECT_MOVE ? FM_MOVE : FM_COPY,items,count,to,0);
    if (!r) { f->place=place; f->place_x=x; f->place_y=y; }
    return r;
}
/* sec-user-05: a parent folder shown by the desktop view (the merged
 * shared folder included). */
static int in_view(const struct desktop *d, const char *parent)
{
    const struct desk_folder *f=d->sh.folder;
    return fm_same_path(parent,folder_path(d)) || (f && f->merged && fm_same_path(parent,f->merged->shared));
}
/* Saved desktop positions follow the items: forgotten when they leave the
 * Desktop folder, placed at the drop point when they arrive. */
static void positions_after(struct desktop *d, struct fm_job *j)
{
    struct desk_folder *f=d->sh.folder; int changed=0;
    /* G2: an item deleted or sent to the bin leaves its Desktop position behind. */
    if (j->kind==FM_DELETE) for (unsigned i=0;i<j->count;i++) {
        char parent[FM_PATH];
        if ((!j->bin || (j->bin->done && j->bin->done[i])) && !fm_parent(parent,j->sources[i]) && in_view(d,parent))
            { cfg_icon_forget(&d->sh.cfg,fm_basename(j->sources[i])); changed=1; }
    }
    if (j->kind==FM_MOVE) for (unsigned i=0;i<j->completed && i<j->count;i++) {
        char parent[FM_PATH];
        if (!fm_parent(parent,j->sources[i]) && in_view(d,parent) && !fm_same_path(j->destination,folder_path(d)))
            { cfg_icon_forget(&d->sh.cfg,fm_basename(j->sources[i])); changed=1; }
    }
    if (!d->safe_mode && f->place && fm_same_path(j->destination,folder_path(d))) {
        int top=DESK_TOPBAR+10, cell_h=94, rows=((int)d->height-DESK_TASKBAR_H-4-top)/cell_h;
        if (rows<1) rows=1;
        /* fx-deskicons: the dropped files take the free grid cells nearest to the drop point. */
        int (*cells)[2]=j->created_count ? malloc(j->created_count*sizeof(*cells)) : NULL;
        for (unsigned k=0;cells && k<j->created_count;k++) {
            int x=f->place_x-48+(int)(k/(unsigned)rows)*96, y=f->place_y-24+(int)(k%(unsigned)rows)*cell_h;
            if (x<0) x=0;
            if (y<top) y=top;
            cells[k][0]=x; cells[k][1]=y;
        }
        if (cells) desk_shell_icon_cells(d,cells,j->created_count);
        for (unsigned k=0;cells && k<j->created_count;k++)
            changed|=cfg_icon_move_at(&d->sh.cfg,j->created[k],d->width,d->height,cells[k][0],cells[k][1]);
        free(cells);
    }
    f->place=0;
    if (changed) d->sh.want_save=1;
}
struct folder_check { const struct fm_model *model; const struct fm_name_index *index; unsigned count; int changed; };
static int check_entry(const char *name, const struct fm_meta *meta, void *arg)
{
    struct folder_check *check=arg;
    if (!strcmp(name,".") || !strcmp(name,"..") ||
        fm_listing_hides(check->model->path,name,meta->attributes,check->model->show_hidden,check->model->hide_system)) return 0;
    if (!*name || strlen(name)>=FM_NAME || strchr(name,'/')) return -EIO;
    if (++check->count>FM_LISTING_MAX) return -E2BIG;
    int found=fm_name_index_find(check->index,check->model->entries,name);
    if (found<0) { check->changed=1; return 0; }
    const struct fm_entry *entry=&check->model->entries[found];
    if (entry->meta.type!=meta->type || entry->meta.size!=meta->size || entry->meta.modified!=meta->modified || entry->meta.attributes!=meta->attributes) check->changed=1;
    return 0;
}
static void folder_activity(struct folder_worker *w,const char *name)
{ __atomic_store_n(&w->activity,name,__ATOMIC_RELEASE); }
/* deskicons: warm the shell icon cache for the items of a listing (worker thread). The entry predicate and the
 * key (path, modification time) are those the shell draws with (shell.c entry_file_icon). Bounded: the rest
 * is extracted by the icon worker when drawn. Returns the number of icons made ready. */
#define FOLDER_WARM_ENTRIES 96u
#define FOLDER_WARM_NS 300000000ull
static unsigned folder_warm_icons(const struct fm_model *m)
{
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC,&t0);
    unsigned done=0;
    for (unsigned i=0;i<m->count && i<FOLDER_WARM_ENTRIES;i++) {
        const struct fm_entry *e=&m->entries[i];
        int dir=e->meta.type==FM_DIR;
        if (dir ? !(e->meta.attributes & (CIUKI_ATTR_READONLY | CIUKI_ATTR_SYSTEM)) : !e->meta.exec && !du_file_icon_candidate(e->name,0)) continue;
        struct timespec now; clock_gettime(CLOCK_MONOTONIC,&now);
        if ((uint64_t)(now.tv_sec-t0.tv_sec)*1000000000ull+(uint64_t)(now.tv_nsec-t0.tv_nsec)>=FOLDER_WARM_NS) break;
        char path[FM_PATH];
        if (fm_entry_path(m,i,path)) continue;
        done+=du_file_icon_warm(path,e->meta.modified,(1u<<0)|(1u<<2)|(1u<<3))!=0;   /* 16, 32 and the desktop's 48 */
    }
    return done;
}
static void *folder_poll_worker(void *arg)
{
    desk_worker_role("folder");
    struct folder_worker *w=arg;
    pthread_mutex_lock(&w->lock);
    for (;;) {
        folder_activity(w,"mailbox-wait");
        while (!w->pending && !w->summary_pending && !w->stopping) pthread_cond_wait(&w->changed,&w->lock);
        if (w->stopping) break;
        if(!w->pending && w->summary_pending) {
            struct fm_summary_job *job=w->summary_pending;w->summary_pending=NULL;w->busy=1;
            pthread_mutex_unlock(&w->lock);fm_summary_read(job);pthread_mutex_lock(&w->lock);
            free(w->summary_done);w->summary_done=job;w->busy=0;continue;
        }
        w->pending=0; w->busy=1;
        pthread_mutex_unlock(&w->lock);
        folder_activity(w,"directory-compare");
        struct folder_check check={.model=&w->snapshot,.index=&w->index,.changed=!w->index_valid};   /* no memory for the index: list again */
        struct fm_vfs *fs=&w->snapshot.fs;
        int view_changed=0;
        {   /* fx-sshchk round 3 decision 6: Folder Options changed in Files (or over SSH): list again with them */
            const struct fm_vfs *physical=w->merged ? w->merged->base : fs;
            struct fm_meta meta={0};
            if (physical->stat_path(physical->ctx,fm_session_file(FM_SESSION_VIEW),&meta)) memset(&meta,0,sizeof(meta));
            pthread_mutex_lock(&w->lock); unsigned generation=w->view_generation; pthread_mutex_unlock(&w->lock);
            if (!w->view_known || generation!=w->view_seen ||
                meta.size!=w->view_meta.size || meta.modified!=w->view_meta.modified || meta.ino!=w->view_meta.ino) {
                folder_activity(w,"view-options");
                int hidden=0,system=0,retry=0; uint32_t bits=folder_view_settings(physical,&hidden,&system,&retry);
                pthread_mutex_lock(&w->lock); w->view_bits=bits; w->view_bits_new=1; pthread_mutex_unlock(&w->lock);
                view_changed=hidden!=w->result.show_hidden || system!=w->result.hide_system;
                w->snapshot.show_hidden=w->result.show_hidden=hidden;
                w->snapshot.hide_system=w->result.hide_system=system;
                w->view_meta=meta; w->view_known=!retry; w->view_seen=generation;
            }
        }
        w->hide_infotips=!fm_navigation_infotips(fs);
        folder_activity(w,"listing");   /* slow enumeration must not retain the view-options stall label */
        w->error=fs->list(fs->ctx,w->snapshot.path,FM_LIST_NAMES_ONLY,check_entry,&check);
        w->different=!w->error && (view_changed || check.changed || check.count!=w->snapshot.count);
        if (!w->migrated) { (void)rb_migrate(fs); if (w->merged) (void)desk_union_ensure(w->merged); w->migrated=1; }
        w->bin_full=rb_full(fs,w->fixed);
        {
            const struct fm_vfs *physical=w->merged ? w->merged->base : fs;
            struct fm_meta meta; int missing=physical->stat_path(physical->ctx,FM_UNDO_FILE,&meta);
            if (missing) { w->undo_available=0; w->undo_verb=-1; w->undo_known=1; memset(&w->undo_meta,0,sizeof(w->undo_meta)); }
            else if (!w->undo_known || meta.size!=w->undo_meta.size || meta.modified!=w->undo_meta.modified || meta.ino!=w->undo_meta.ino) {
                folder_activity(w,"undo-state");
                struct fm_undo_log log; int e=fm_undo_load(physical,&log);
                w->undo_available=!e && log.count;
                /* fx-area-shell: the verb Files shows (app.c undo_labels): Copy, Move, Delete, Rename. */
                w->undo_verb=e || !log.count ? -1 : log.flags&FM_UNDO_RENAME ? 3 : log.kind<3 ? (int)log.kind : -1;
                if (!e) fm_undo_free(&log);
                w->undo_meta=meta; w->undo_known=1;
            }
        }
        if (w->different) {
            folder_activity(w,"directory-refresh");
            w->result.sort=w->snapshot.sort; w->result.descending=w->snapshot.descending;
            w->error=folder_refresh(&w->result);
            if (!w->error) container_snapshot(w->desktop->sh.folder,&w->result,&w->container);
            /* deskicons: the icons of the new and changed items are extracted here, before the listing is
             * handed to the shell: it adopts rows that already have their icons (an atomic swap), as the
             * Windows 98 shell refreshes a folder; the icons already cached are untouched. */
            if (!w->error) folder_warm_icons(&w->result);
        }
        pthread_mutex_lock(&w->lock);
        w->busy=0; w->ready=1;
        pthread_mutex_unlock(&w->lock);
        desk_wake(w->desktop);
        pthread_mutex_lock(&w->lock);
    }
    pthread_mutex_unlock(&w->lock); return NULL;
}
static int poll_start(struct desk_folder *f,struct desktop *d,const struct fm_meta *view,uint32_t view_bits)
{
    struct folder_worker *w=calloc(1,sizeof(*w)); if (!w) return -ENOMEM;
    if (view) { w->view_meta=*view; w->view_known=1; w->view_bits=view_bits; w->view_bits_new=1; }   /* folder_init's read */
    w->desktop=d; w->merged=f->merged;
    fm_init(&w->snapshot,&f->model.fs); fm_init(&w->result,&f->model.fs);
    snprintf(w->result.path,sizeof(w->result.path),"%s",f->model.path);
    snprintf(w->snapshot.path,sizeof(w->snapshot.path),"%s",f->model.path);
    w->snapshot.show_hidden=w->result.show_hidden=f->model.show_hidden;   /* fx-sshchk round 3: the settings it was listed with */
    w->snapshot.hide_system=w->result.hide_system=f->model.hide_system;
    /* filesperf4: the worker's snapshot is a copy with its own name pool (see poll_service). fx-testsgreen: the
     * first copy is made here, with the listing the shell is about to adopt (folder_init: desk_folder_changed
     * bumps f->revision once, right after), so the first poll of an unchanged folder allocates nothing either. */
    if (f->model.count) {
        w->snapshot.entries=fm_entries_dup(f->model.entries,f->model.count,f->model.count);
        if (!w->snapshot.entries) { free(w); return -ENOMEM; }
        w->snapshot.capacity=f->model.count;
    }
    w->snapshot.count=f->model.count; w->snap_revision=f->revision+1; w->snap_valid=1;
    w->index_valid=!fm_name_index_build(&w->index,w->snapshot.entries,w->snapshot.count);
    folder_activity(w,"starting");
    int e=pthread_mutex_init(&w->lock,NULL);
    if (e) goto fail;
    e=pthread_cond_init(&w->changed,NULL);
    if (e) { pthread_mutex_destroy(&w->lock); goto fail; }
    e=pthread_create(&w->thread,NULL,folder_poll_worker,w);
    if (e) { pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock); goto fail; }
    f->worker=w; return 0;
fail:
    fm_destroy(&w->snapshot); fm_name_index_free(&w->index); free(w); return -e;
}
static void poll_stop(struct desk_folder *f)
{
    struct folder_worker *w=f->worker; if (!w) return;
    pthread_mutex_lock(&w->lock); w->stopping=1;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread,NULL);
    pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock);
    free(w->summary_pending);free(w->summary_done);
    fm_destroy(&w->snapshot); fm_destroy(&w->result); fm_name_index_free(&w->index); free(w); f->worker=NULL;
}
int desk_folder_busy(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; if (!f) return 0;
    if (f->action) return 1;
    struct folder_worker *w=f->worker; if (!w) return f->busy;
    if (du_mailbox_trylock(&w->lock,&d->mailbox_retry)) return 1;
    int busy=f->busy || w->pending || w->busy;
    pthread_mutex_unlock(&w->lock); return busy;
}
const char *desk_folder_activity(const struct desktop *d)
{
    struct folder_worker *w=d && d->sh.folder ? d->sh.folder->worker : NULL;
    return w ? __atomic_load_n(&w->activity,__ATOMIC_ACQUIRE) : "unavailable";
}
static void folder_summary_service(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;struct folder_worker *w=f ? f->worker : NULL;if(!w)return;
    if(du_mailbox_trylock(&w->lock,&d->mailbox_retry))return;
    struct fm_summary_job *done=w->summary_done;w->summary_done=NULL;
    int busy=w->summary_pending!=NULL || w->busy;
    pthread_mutex_unlock(&w->lock);
    if(done) {
        strcpy(f->summary_path,done->path);f->summary_meta=done->meta;
        strcpy(f->summary_text,done->text);free(done);
        d->sh.hover_since=d->now_ns;
        desk_damage_add(&d->damage,(struct desk_box){0,0,d->width,d->height},d->width,d->height);
    }
    if(busy || f->hide_infotips || d->sh.hover_target<1027 || d->sh.hover_target>=1024+d->sh.icon_count)return;
    unsigned row=(unsigned)d->sh.hover_target-1027;
    if(row>=f->model.count || f->busy)return;
    struct fm_entry *e=&f->model.entries[row];const char *ext=strrchr(e->name,'.');
    if(e->meta.type!=FM_FILE || !ext || (strcasecmp(ext,".doc") && strcasecmp(ext,".xls") && strcasecmp(ext,".ppt")))return;
    char path[FM_PATH];if(fm_entry_path(&f->model,row,path))return;
    if(!strcmp(path,f->summary_path) && fm_summary_equal(&e->meta,&f->summary_meta))return;
    struct fm_summary_job *job=calloc(1,sizeof(*job));if(!job)return;
    job->fs=f->model.fs;job->meta=e->meta;strcpy(job->path,path);
    if(du_mailbox_trylock(&w->lock,&d->mailbox_retry)){free(job);return;}
    if(!w->summary_pending) {w->summary_pending=job;job=NULL;pthread_cond_signal(&w->changed);}
    pthread_mutex_unlock(&w->lock);free(job);
}
static void poll_service(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; struct folder_worker *w=f->worker;
    if (!w) return;
    if (du_mailbox_trylock(&w->lock,&d->mailbox_retry)) return;
    struct fm_model *m=&f->model;
    if (w->view_bits_new) { w->view_bits_new=0; if (w->view_bits) desk_shell_state_read(d,w->view_bits); }   /* fx-sshchk round 5 */
    if (w->ready && !folder_view_pinned(d,0)) {
        f->hide_infotips=w->hide_infotips;
        if (w->bin_full!=f->bin_full && !f->busy) { f->bin_full=w->bin_full; desk_shell_bin_state(d,f->bin_full); }
        if (w->undo_known && !f->busy) { f->undo_state=w->undo_available; f->undo_verb=w->undo_verb; }   /* fx-w98audit, fx-area-shell */
        if (!w->error && w->different && w->revision==f->revision) {
            f->container=w->container;
            fm_result_paths_free(m->result_paths,m->result_count); m->result_paths=w->result.result_paths; m->result_count=w->result.result_count;
            w->result.result_paths=NULL; w->result.result_count=0;
            struct fm_entry *old=m->entries;
            m->entries=w->result.entries; m->count=w->result.count; m->capacity=w->result.capacity;
            m->show_hidden=w->result.show_hidden; m->hide_system=w->result.hide_system;   /* fx-sshchk round 3 */
            m->active=m->anchor=0; m->find_length=0; m->find[0]=0;
            w->result.entries=NULL; w->result.count=w->result.capacity=0;
            fm_entries_free(old); desk_folder_changed(d);
        }
        /* A rejected result stays worker-owned; its next refresh releases it. */
        w->ready=0;
    }
    /* fx-t26 review: img26's directory-compare ran through a whole
     * full-screen DOS session on the desktop's 5 % background share. The
     * folder is not on screen then; polling resumes when the display does. */
    /* fx-q3msg: nor during a full-screen lease (T23 Quake III: worker #53
     * 19-31 ms/s listing the directory, a copy and a wake each second). */
    if (!w->ready && !w->pending && !w->busy && !d->sh.want_power && !desk_display_refused(d) &&
        d->v3_lease_state!=1 && d->now_ns-f->poll_ns>=1000000000ull) {
        /* filesperf4: the snapshot's names live in the copy's own pool (the shell may free the model's while the
         * worker compares). fx-testsgreen: the copy is kept while the listing is the same one (a swapped or
         * commanded listing bumps f->revision), so a poll of an unchanged folder allocates nothing. */
        if (!w->snap_valid || w->snap_revision!=f->revision || w->snapshot.count!=m->count) {
            struct fm_entry *copy=m->count ? fm_entries_dup(m->entries,m->count,m->count) : NULL;   /* names in the copy's own pool */
            if (m->count && !copy) { pthread_mutex_unlock(&w->lock); return; }
            fm_entries_free(w->snapshot.entries); w->snapshot.entries=copy; w->snapshot.capacity=m->count;
            w->snap_revision=f->revision; w->snap_valid=1;
            fm_name_index_free(&w->index); w->index_valid=!fm_name_index_build(&w->index,copy,m->count);
        }
        folder_hidden_sync(d);   /* fx-deskitems: before the worker lists the merged view */
        w->snapshot.count=m->count; w->snapshot.sort=m->sort; w->snapshot.descending=m->descending;
        w->revision=f->revision; w->fixed=folder_fixed(d); w->pending=1; f->poll_ns=d->now_ns;
        pthread_cond_signal(&w->changed);
    }
    pthread_mutex_unlock(&w->lock);
}
/* fx-deskitems: the administrator's delete removed the bundled installer's desktop folder: ask whether its
 * installer files in the protected store go too (they are not reachable from the desktop any more). */
static int installer_offer_due(const struct desk_folder *f)
{
    const struct fm_job *j=&f->job;
    if (!f->installer[0] || !f->installer_source[0] || !j->bin || !j->bin->done) return 0;
    for (unsigned i=0;i<j->count;i++) if (j->bin->done[i] && fm_same_path(j->sources[i],f->installer_source)) return 1;
    return 0;
}
static void installer_offer(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;
    char display[FM_PATH], text[FM_NAME+FM_PATH+240];
    if (fm_display_path(display,f->installer)) snprintf(display,sizeof(display),"%s",f->installer);
    f->installer_source[0]=0;
    int recycle=!(f->installer_flags&RB_PERMANENT);
    if (recycle) snprintf(text,sizeof(text),_("The folder '%.120s' held the shortcuts to the installer files in %.200s.\n\nDo you also want to move the installer files to the Recycle Bin?"),
                          fm_basename(f->installer),display);
    else snprintf(text,sizeof(text),_("The folder '%.120s' held the shortcuts to the installer files in %.200s.\n\nDo you also want to delete the installer files?"),
                  fm_basename(f->installer),display);
    desk_shell_confirm(d,_("Confirm Folder Delete"),text,recycle ? DU_DLG_ICON_QUESTION : DU_DLG_ICON_WARNING,SH_CONFIRM_INSTALLER);
}
#include "folder_async.inc"
void desk_folder_service(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; if (!f) return;
    /* Also bind callers that set the private command slot directly, before
     * any action/transfer/poll result can replace its displayed rows. */
    if (f->command && (!f->queued || f->queued->command!=f->command)) {
        int r=command_bind(d);
        if (r) { f->command=DF_NONE; error(d,r); }
    }
    if (folder_async_service(d) || (d->power.state && !f->busy)) return;
    struct fm_model *m=&f->model;
    if (f->busy) {
        if (d->sh.want_power) desk_folder_cancel(d);
        struct transfer_view *v=&f->transfer->ui_view; int finished;
        if (du_mailbox_trylock(&f->transfer->lock,&d->mailbox_retry)) return;
        *v=f->transfer->view; finished=f->transfer->finished;
        pthread_mutex_unlock(&f->transfer->lock);
        f->display_kind=v->kind;
        if (finished && folder_view_pinned(d,0)) return;
        if (finished) {
            f->busy=0;
            if (f->clipboard_job) {
                fm_clipboard_clear(m);
                m->clipboard=f->clipboard_io.clipboard; m->clipboard_count=f->clipboard_io.clipboard_count;
                m->cut=f->clipboard_io.cut; m->clipboard_sequence=f->clipboard_io.clipboard_sequence;
                f->clipboard_io.clipboard=NULL; f->clipboard_io.clipboard_count=0;
            }
            prompt_close(d);
            if (f->dialog_window>=0) { desk_drop_client(d,f->dialog_window); f->dialog_window=-1; }
            du_dialog_close(f->dialog);
            if (!f->clipboard_job) positions_after(d,&f->job);
            if (f->job.bin && f->job.bin->mode==RB_PURGE && f->job.state==FM_DONE && f->bin_op==BIN_EMPTY) desk_sound(d,SOUND_EMPTY_RECYCLE);
            f->bin_op=0;
            if (f->bin_full_job!=f->bin_full) { f->bin_full=f->bin_full_job; desk_shell_bin_state(d,f->bin_full); }
            if (!f->result_error) {
                f->container=f->result_container;
                fm_result_paths_free(m->result_paths,m->result_count); m->result_paths=f->result.result_paths; m->result_count=f->result.result_count;
                f->result.result_paths=NULL; f->result.result_count=0;
                fm_entries_free(m->entries); m->entries=f->result.entries; m->count=f->result.count; m->capacity=f->result.capacity;
                m->active=m->anchor=0; f->result.entries=NULL; f->result.count=f->result.capacity=0;
                desk_folder_changed(d);
            }
            char title[64], text[320]; int icon=0;
            int offer=installer_offer_due(f);   /* fx-deskitems: read before the report, which may free the job's state */
            fm_job_report_begin(&f->job);
            if (fm_job_report(&f->job,title,sizeof(title),text,sizeof(text),&icon)) desk_shell_notice_class(d,title,text,icon);
            else if (v->state==FM_FAILED) file_error(d,-f->job.error,1);
            else if (f->result_error) file_error(d,f->result_error,1);
            if (offer) installer_offer(d);
            else f->installer[0]=f->installer_source[0]=0;
        } else if (!f->progress_ns || d->now_ns-f->progress_ns>=100000000ull ||
                   prompt_due(f,v) || (f->prompt_window>=0 && !v->retry_error && v->state!=FM_REPLACE)) {
            dialog_update(d,v); f->progress_ns=d->now_ns;
        }
    }
    if (d->power.state) return;
    if (!f->busy && f->job.kept_pending) {
        int message = 0;
        for (int i = 0; i < DESK_CLIENTS; i++)
            if (d->clients[i].window && d->clients[i].internal == DESK_INTERNAL_MESSAGE) message = 1;
        if (!message) {
            char title[64], text[320]; int icon;
            if (fm_job_report_next(&f->job, title, sizeof(title), text, sizeof(text), &icon))
                desk_shell_notice_class(d, title, text, icon);
        }
        return;
    }
    if (f->busy) return;
    struct folder_command *q=f->queued; f->queued=NULL;
    int command=f->command; f->command=DF_NONE; f->multi=0; f->command_flags=0;
    if (!command) {
        command_free(q);
        if (!f->wizard && f->editing<0) {poll_service(d);folder_summary_service(d);}
        return;
    }
    f->revision++;
    int r=q ? folder_execute(d,q) : -ENOMEM;
    command_free(q);
    if (r) error(d,r);
}
static int folder_execute(struct desktop *d,const struct folder_command *q)
{
    struct desk_folder *f=d->sh.folder;
    const struct fm_model *m=&q->model;
    int command=q->command,index=q->index;
    if (command==DF_SHORTCUT && index<0) { desk_folder_shortcut_begin(d); return 0; }
    if (command==DF_REFRESH || command==DF_FOLDER || command==DF_TEXT || command==DF_BITMAP ||
        command==DF_RENAME || command==DF_CUT || command==DF_COPY || command==DF_SHORTCUT ||
        command==DF_PASTE_SHORTCUT || command==DF_SHORTCUT_FINISH)
        return folder_async_command(d,q);
    if (command==DF_PASTE) return job(d,FM_COPY,q->clipboard,q->clipboard_count,&q->destination,2);
    if (command==DF_UNDO) {
        int r=job_begin(d); char *paths[]={(char *)FM_UNDO_FILE};
        if (!r) r=fm_job_start(&f->job,&m->fs,FM_MOVE,paths,1,m->path);
        if (!r) {
            f->expected=malloc(sizeof(*f->expected));
            if (!f->expected) return -ENOMEM;
            f->expected[0]=q->destination; f->expected_count=1;
            f->undo_job=1; f->clipboard_job=0; f->bin_op=0; f->display_kind=FM_MOVE; r=job_launch(d,m->path);
        }
        return r;
    }
    if (index<0 || (unsigned)index>=m->count) return -ENOENT;
    const char *path=q->items[index].path; int r=0;
    if (command==DF_PASTE_INTO && m->entries[index].meta.type==FM_DIR) return job(d,FM_COPY,q->clipboard,q->clipboard_count,&q->items[index],2);
    if (command==DF_DELETE) {
        unsigned n=fm_selected(m,NULL),k=0;
        struct desk_file_item *items=calloc(n,sizeof(*items)); if (!items) return -ENOMEM;
        for (unsigned i=0;i<m->count;i++) if (m->entries[i].selected) items[k++]=q->items[i];
        r=delete_request_bound(d,items,n,q->flags); free(items); return r;
    }
    if (command==DF_PROPERTIES) {
        char text[360],type[48],parent[FM_PATH]; const struct fm_entry *e=&m->entries[index];
        if ((r=fm_parent(parent,path))) return r;
        char display[FM_PATH]; if ((r=fm_display_path(display,parent))) return r;
        snprintf(text,sizeof(text),_("%.100s\n\nType: %s\nLocation: %.160s\nSize: %llu bytes"),e->name,
            fm_type_name(e,type,sizeof(type)),display,(unsigned long long)e->meta.size);
        desk_shell_message(d,_("Properties"),text,0);
    }
    return 0;
}

/* G19 Create Shortcut: no file is created until Finish succeeds. Browse uses
 * the same injectable VFS and Computer drive model as Files, including drives. */
static void shortcut_damage(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder;
    if (f && f->wizard_window>=0)
        desk_damage_add(&d->damage,desk_outer(&d->clients[f->wizard_window]),d->width,d->height);
}
void desk_folder_shortcut_close(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; if (!f) return;
    int window=f->wizard_window;
    ++f->wizard_serial;
    if (f->command==DF_SHORTCUT_FINISH) f->command=DF_NONE;
    f->wizard=0; f->wizard_window=-1;
    if (f->picker) { fm_destroy(f->picker); free(f->picker); f->picker=NULL; }
    if (window>=0 && d->clients[window].window) desk_drop_client(d,window);
}
void desk_folder_shortcut_begin(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; if (!f || f->busy) return;
    if (f->wizard) { if (f->wizard_window>=0) desk_focus(d,f->wizard_window); return; }
    ++f->wizard_serial;
    f->wizard=1; f->wizard_focus=0; f->wizard_select_all=0; f->shortcut_target[0]=f->shortcut_args[0]=f->shortcut_name[0]=f->wizard_error[0]=0;
    f->wizard_window=desk_internal_open(d,DESK_INTERNAL_SHORTCUT_WIZARD);
    if (f->wizard_window<0) f->wizard=0;
}
static int shortcut_picker_item(struct desktop *d,const struct desk_file_item *item)
{
    const char *path=item->path;
    struct desk_folder *f=d->sh.folder;
    ++f->wizard_serial;
    if (d->wake) return folder_async_picker(d,item);
    if (!f->picker) { f->picker=calloc(1,sizeof(*f->picker)); if (!f->picker) return -ENOMEM; fm_init(f->picker,folder_physical_fs(f)); }
    int r=item->path[0] ? item_validate(f,folder_physical_fs(f),item) : 0;
    if (!r) r=fm_navigate(f->picker,path);
    if (!r) { f->wizard=3; f->wizard_focus=1; f->picker_scroll=0; f->picker_click=-1; snprintf(f->picker_path,sizeof(f->picker_path),"%s",path); }
    return r;
}
static int shortcut_picker(struct desktop *d,const char *path)
{
    struct desk_file_item item={0}; int r=path[0] ? desk_folder_capture_path(d,path,&item) : 0;
    return r ? r : shortcut_picker_item(d,&item);
}
static int shortcut_command(struct desk_folder *f)
{
    char input[sizeof(f->shortcut_target)]; snprintf(input,sizeof(input),"%s",f->shortcut_target);
    const char *p=input; while (*p==' ') p++;
    int quote=*p=='"'; if (quote) p++;
    unsigned at=0;
    /* URLs and existing paths with spaces are accepted whole; program argument
     * tails use the usual quoted command-line form. */
    struct fm_meta meta;
    int whole=!quote && (desk_target_url(p) || !folder_physical_fs(f)->stat_path(folder_physical_fs(f)->ctx,p,&meta));
    while (*p && (whole || (quote ? *p!='"' : *p!=' '))) f->shortcut_target[at++]=*p++;
    f->shortcut_target[at]=0;
    if (quote && *p++!='"') return -EINVAL;
    while (*p==' ') p++;
    if (*p) snprintf(f->shortcut_args,sizeof(f->shortcut_args),"%s",p);
    if (!at || (!desk_target_url(f->shortcut_target) && f->shortcut_target[0]!='/' &&
        !(at>=3 && f->shortcut_target[1]==':' && (f->shortcut_target[2]=='\\' || f->shortcut_target[2]=='/')))) return -EINVAL;
    return 0;
}
void desk_folder_shortcut_action(struct desktop *d, unsigned action)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->wizard) return;
    int r=0; f->wizard_error[0]=0;
    /* 0 edit; 1 Browse/list; 2 Back/Up; 3 Next/Finish/OK; 4 Cancel. */
    if (action==4) { ++f->wizard_serial; if (f->wizard==3) { f->wizard=1; f->wizard_focus=1; } else desk_folder_shortcut_close(d); }
    else if (action==1 && f->wizard==1) r=shortcut_picker(d,FM_COMPUTER);
    else if (action==2 && f->wizard==2) { ++f->wizard_serial; f->wizard=1; f->wizard_focus=0; }
    else if (action==2 && f->wizard==3) { char parent[FM_PATH]; r=fm_parent(parent,f->picker->path); if (!r) r=shortcut_picker(d,parent); }
    else if (action==3 && f->wizard==1) {
        if (d->wake) { r=folder_async_check(d); if (r) snprintf(f->wizard_error,sizeof(f->wizard_error),"%s",fm_error_reason(r)); shortcut_damage(d); return; }
        r=shortcut_command(f);
        if (!r && !desk_target_url(f->shortcut_target)) {
            char path[FM_PATH]; struct fm_meta meta;
            r=fm_posix_path(path,f->shortcut_target);
            if (!r) {
                r=folder_physical_fs(f)->stat_path(folder_physical_fs(f)->ctx,path,&meta);
                if (r) for (unsigned i=0;i<d->program_count;i++)
                    if (!strcmp(path,d->programs[i].path)) { r=0; break; }
            }
        }
        if (!r) {
            if (!f->shortcut_name[0]) snprintf(f->shortcut_name,sizeof(f->shortcut_name),"%.240s",desk_target_url(f->shortcut_target) ? _("Internet Shortcut") : fm_basename(f->shortcut_target));
            if (!f->shortcut_name[0]) snprintf(f->shortcut_name,sizeof(f->shortcut_name),"%s",_("New Shortcut"));
            f->wizard=2; f->wizard_focus=0; f->wizard_select_all=1;
        }
    } else if (action==3 && f->wizard==2) {
        r=fm_valid_name(f->shortcut_name);
        if (!r) desk_folder_command(d,DF_SHORTCUT_FINISH,-1,0,0);
    } else if (action==3 && f->wizard==3) {
        char path[FM_PATH];
        if (f->wizard_focus==0) {
            r=shortcut_picker(d,f->picker_path);
        } else if (f->picker->count && f->picker->active<f->picker->count) {
            struct desk_file_item item; r=model_item(d,f->picker,f->picker->active,&item);
            if (!r) strcpy(path,item.path);
            if (!r && strlen(path)>=sizeof(f->shortcut_target)) r=-ENAMETOOLONG;
            if (!r) { f->shortcut_item=item; ++f->wizard_serial; strcpy(f->shortcut_target,path); f->shortcut_args[0]=0; f->wizard=1; f->wizard_focus=0; }
        } else r=-ENOENT;
    }
    if (r) snprintf(f->wizard_error,sizeof(f->wizard_error),"%s",fm_error_reason(r));
    shortcut_damage(d);
}
void desk_folder_shortcut_key(struct desktop *d, int code, unsigned ch)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->wizard) return;
    if (code==DU_KEY_ESC) { desk_folder_shortcut_action(d,4); return; }
    if (code==DU_KEY_TAB) { do { f->wizard_focus=(f->wizard_focus+(d->sh.modifiers&DU_SHIFT ? 4 : 1))%5; } while ((f->wizard==2 && f->wizard_focus==1) || (f->wizard==1 && f->wizard_focus==2)); }
    else if (f->wizard==3 && f->wizard_focus==1 && (code==DU_KEY_UP || code==DU_KEY_DOWN || code==DU_KEY_HOME || code==DU_KEY_END || code==DU_KEY_PGUP || code==DU_KEY_PGDN)) {
        struct fm_model *m=f->picker;
        int next=(int)m->active+(code==DU_KEY_UP ? -1 : code==DU_KEY_DOWN ? 1 : code==DU_KEY_PGUP ? -9 : code==DU_KEY_PGDN ? 9 : 0);
        if (code==DU_KEY_HOME) next=0;
        if (code==DU_KEY_END) next=(int)m->count-1;
        if (next<0) next=0;
        if (m->count && next>=(int)m->count) next=(int)m->count-1;
        m->active=(unsigned)next;
    } else if (code==DU_KEY_ENTER && f->wizard==3 && f->wizard_focus==1 && f->picker->count && f->picker->entries[f->picker->active].meta.type==FM_DIR) {
        struct desk_file_item item; int r=model_item(d,f->picker,f->picker->active,&item);
        if (!r) r=shortcut_picker_item(d,&item);
        if (r) snprintf(f->wizard_error,sizeof(f->wizard_error),"%s",fm_error_reason(r));
    } else if (code==DU_KEY_ENTER || (code==DU_KEY_SPACE && f->wizard_focus>0 && (f->wizard!=3 || f->wizard_focus>1))) {
        desk_folder_shortcut_action(d,f->wizard_focus>=1 ? (unsigned)f->wizard_focus : 3); return;
    } else if (f->wizard_focus==0) {
        if (f->wizard!=2) { ++f->wizard_serial; memset(&f->shortcut_item,0,sizeof(f->shortcut_item)); }
        char *text=f->wizard==3 ? f->picker_path : f->wizard==2 ? f->shortcut_name : f->shortcut_target;
        size_t capacity=f->wizard==3 ? sizeof(f->picker_path) : f->wizard==2 ? sizeof(f->shortcut_name) : sizeof(f->shortcut_target), n=strlen(text);
        if (code==0x1e && (d->sh.modifiers&DU_CTRL)) f->wizard_select_all=1;
        else if ((code==0x2e || code==0x2d) && (d->sh.modifiers&DU_CTRL) && f->wizard_select_all) {
            du_clipboard_set(text); if (code==0x2d) { text[0]=0; f->wizard_select_all=0; }
        } else if (code==0x2f && (d->sh.modifiers&DU_CTRL)) {
            const char *paste=du_clipboard_get(); size_t count=paste ? strlen(paste) : 0;
            int valid=1; for (size_t i=0;i<count;i++) if ((unsigned char)paste[i]<32) valid=0;
            size_t at=f->wizard_select_all ? 0 : n;
            if (valid && at+count<capacity) { memcpy(text+at,paste ? paste : "",count+1); f->wizard_select_all=0; if (f->wizard==1) f->shortcut_args[0]=0; }
            else snprintf(f->wizard_error,sizeof(f->wizard_error),_("The pasted text is invalid or too long."));
        } else if (!(d->sh.modifiers&DU_CTRL)) {
            if (f->wizard==1) f->shortcut_args[0]=0;
            char bytes[5]; unsigned count=ch>=32 && ch!=127 ? ciuki_input_utf8(ch,bytes) : 0;
            size_t at=f->wizard_select_all ? 0 : n;
            if (f->wizard_select_all && (code==DU_KEY_BACKSPACE || code==DU_KEY_DELETE || (count && at+count<capacity))) { text[0]=0; n=0; f->wizard_select_all=0; }
            if (code==DU_KEY_BACKSPACE && n) {
                do { n--; } while (n && ((unsigned char)text[n]&0xc0)==0x80);
                text[n]=0;
            } else if (count && n+count<capacity) { memcpy(text+n,bytes,count); text[n+count]=0; }
        }
    }
    if (f->wizard==3) { if ((int)f->picker->active<f->picker_scroll) f->picker_scroll=(int)f->picker->active;
        if ((int)f->picker->active>=f->picker_scroll+8) f->picker_scroll=(int)f->picker->active-7; }
    shortcut_damage(d);
}
static struct desk_box shortcut_box(struct desk_box b, int part)
{
    if (part==0) return (struct desk_box){b.x+16,b.y+64,b.w-32,26};
    if (part==1) return (struct desk_box){b.x+16,b.y+104,100,26};
    return (struct desk_box){b.x+b.w-324+(part-2)*104,b.y+b.h-38,96,26};
}
void desk_folder_shortcut_paint(struct desktop *d, struct desk_box content, struct desk_box clip)
{
    struct desk_folder *f=d->sh.folder; if (!f || !f->wizard) return;
    struct desk_box b; if (!desk_intersect(content,clip,&b)) return;
    struct du_canvas c={d->pixels,(int)d->width,(int)d->height,{b.x,b.y,b.w,b.h}};
    du_fill(&c,(struct du_rect){content.x,content.y,content.w,content.h},DU_FACE);
    du_text(&c,content.x+16,content.y+16,f->wizard==3 ? _("Browse for a target") : f->wizard==2 ? _("Select a name for the shortcut") : _("Create Shortcut"),DU_INK);
    du_text(&c,content.x+16,content.y+42,f->wizard==3 ? _("Location (Enter to open):") : f->wizard==2 ? _("Type a name for this shortcut:") : _("Type the location of the item (or click Browse):"),DU_INK);
    struct desk_box edit=shortcut_box(content,0);
    du_well(&c,(struct du_rect){edit.x,edit.y,edit.w,edit.h},f->wizard_focus==0 && f->wizard_select_all ? DU_SELECT : DU_WINDOW);
    du_text_fit(&c,edit.x+5,edit.y+7,edit.w-10,f->wizard==3 ? f->picker_path : f->wizard==2 ? f->shortcut_name : f->shortcut_target,f->wizard_focus==0 && f->wizard_select_all ? DU_SELECT_INK : DU_INK);
    if (f->wizard_focus==0) du_dotted(&c,(struct du_rect){edit.x+2,edit.y+2,edit.w-4,edit.h-4});
    if (f->wizard==3) {
        struct du_rect list={content.x+16,content.y+104,content.w-32,176}; du_well(&c,list,DU_WINDOW);
        for (int row=0;row<8;row++) {
            unsigned k=(unsigned)(f->picker_scroll+row); if (k>=f->picker->count) break;
            const struct fm_entry *e=&f->picker->entries[k]; int y=list.y+4+row*21;
            if (k==f->picker->active) du_fill(&c,(struct du_rect){list.x+3,y-1,list.w-6,21},DU_SELECT);
            char label[FM_NAME+8]; snprintf(label,sizeof(label),"%s%s",e->meta.type==FM_DIR ? "[+] " : "",e->name);
            du_text_fit(&c,list.x+7,y+3,list.w-14,label,k==f->picker->active ? DU_SELECT_INK : DU_INK);
        }
    }
    for (int part=1;part<5;part++) {
        if (part==1 && f->wizard!=1) continue;
        struct desk_box box=shortcut_box(content,part);
        du_raised(&c,(struct du_rect){box.x,box.y,box.w,box.h},0,0);
        const char *label=part==1 ? _("Browse...") : part==2 ? (f->wizard==3 ? _("Up") : _("< Back")) : part==3 ? (f->wizard==2 ? _("Finish") : f->wizard==3 ? _("OK") : _("Next >")) : _("Cancel");
        if (part==2 && f->wizard==1) du_text_disabled(&c,box.x+(box.w-du_text_width(label))/2,box.y+7,label);
        else du_text(&c,box.x+(box.w-du_text_width(label))/2,box.y+7,label,DU_INK);
        if (f->wizard_focus==part) du_dotted(&c,(struct du_rect){box.x+3,box.y+3,box.w-6,box.h-6});
    }
    du_text_fit(&c,content.x+16,content.y+content.h-68,content.w-32,f->wizard_error,DU_INK);
}
void desk_folder_shortcut_click(struct desktop *d, int x, int y)
{
    struct desk_folder *f=d->sh.folder; if (!f || f->wizard_window<0) return;
    struct desk_box b=desk_content(&d->clients[f->wizard_window]);
    for (int part=0;part<5;part++) {
        if ((part==1 && f->wizard!=1) || (part==2 && f->wizard==1)) continue;
        if (desk_contains(shortcut_box(b,part),x,y)) { f->wizard_focus=part; f->wizard_select_all=0; if (part) desk_folder_shortcut_action(d,(unsigned)part); shortcut_damage(d); return; }
    }
    if (f->wizard==3 && x>=b.x+16 && x<b.x+b.w-16 && y>=b.y+108 && y<b.y+276) {
        unsigned row=(unsigned)((y-b.y-108)/21+f->picker_scroll);
        if (row<f->picker->count) {
            int twice=f->picker_click==(int)row && d->now_ns-f->picker_click_ns<=(uint64_t)d->sh.cfg.double_click_ms*1000000ull;
            f->picker->active=row; f->wizard_focus=1; f->picker_click=(int)row; f->picker_click_ns=d->now_ns;
            if (twice) { f->picker_click=-1;
                if (f->picker->entries[row].meta.type==FM_DIR) desk_folder_shortcut_key(d,DU_KEY_ENTER,0);
                else desk_folder_shortcut_action(d,3);
            }
            shortcut_damage(d);
        }
    }
}

/* SPDX-License-Identifier: MIT
 * Explicit file actions use an owned model, just like the folder poll and
 * transfer workers. The UI adopts the result only after publication. */
#include "l10n.h"   /* fx-l10n: also when a test includes this file directly */
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
enum { FA_DELETE=-1, FA_EMPTY=-2, FA_PICKER=-3, FA_CHECK=-4, FA_DRAG_LOAD=-5, FA_DRAG_SAVE=-6, FA_LINK_DROP=-7, FA_LEGACY_DROP=-8, FA_HANDOFF=-9, FA_CLIP_PATH=-10 };
struct folder_action {
    struct cp_job job;
    struct fm_model model;
    struct fm_vfs view_fs;
    struct desk_folder *folder;
    struct desk_file_item *items; unsigned item_count;
    struct desk_file_item destination, target_item, container;
    uint32_t generation[26];
    int command,index,multi,error,is_folder;
    unsigned revision,wizard_serial,systems;
    int focus_unselected;
    char focused[FM_PATH],name[FM_NAME],old_name[FM_NAME],edit[FM_NAME],path[FM_PATH];
    char target[260],arguments[1024];
    char **paths; char *types; unsigned count,flags,expected;
    char (*created)[FM_NAME]; unsigned created_count;
    int place; int32_t x,y;
    int drop_client,drop_channel; uint32_t drop_pid,drop_window_id;
    struct ciuki_message drop_message;
    struct rb_policy policy;
};
static int shortcut_command(struct desk_folder *);
static void shortcut_damage(struct desktop *);
static int action_clone(struct fm_model *to,const struct fm_model *from)
{
    *to=*from; to->entries=NULL; to->clipboard=NULL; to->clipboard_count=0;
    to->bin=NULL; to->bin_count=0; to->result_paths=NULL; to->result_count=0;
    to->capacity=to->count;
    if (to->count) {
        to->entries=fm_entries_dup(from->entries,from->count,from->count); if (!to->entries) return -ENOMEM;   /* filesperf4: its own name pool */
    }
    if (from->result_count) {
        to->result_paths=calloc(from->result_count,sizeof(*to->result_paths));
        if (!to->result_paths) return -ENOMEM;
        to->result_count=from->result_count;   /* fx-bigfolders round 2: each path its own copy (NULL slots stay NULL) */
        for (unsigned i=0;i<from->result_count;i++)
            if (from->result_paths[i] && !(to->result_paths[i]=strdup(from->result_paths[i]))) return -ENOMEM;
    }
    return 0;
}
static void action_free(struct folder_action *a)
{
    fm_destroy(&a->model);
    for (unsigned i=0;i<a->count;i++) free(a->paths[i]);
    free(a->items); free(a->paths); free(a->types); free(a->created); free(a);
}
static void folder_async_work(void *ctx)
{
    struct folder_action *a=ctx; struct fm_model *m=&a->model;
    desk_worker_role("folder-action");
    struct timespec begin,end; clock_gettime(CLOCK_MONOTONIC,&begin);
    int r=0,command=a->command,index=a->index;
    /* Validate the accepted identities on the worker, never by matching them
     * back to rows in a newer listing. Physical VFS callbacks cannot fall back
     * from a vanished personal item to a shared one. */
    if (command==DF_PASTE_SHORTCUT) { r=fm_clipboard_load(m); if (r) goto done; }
    for (unsigned i=0;i<a->item_count;i++) {
        if (command==DF_PASTE_SHORTCUT) {
            unsigned k=0;
            while (k<m->clipboard_count && !fm_same_path(a->items[i].path,m->clipboard[k])) k++;
            if (k==m->clipboard_count) continue;
        }
        r=item_validate(a->folder,&m->fs,&a->items[i]); if (r) goto done;
    }
    if (a->target_item.path[0]) { r=item_validate(a->folder,&m->fs,&a->target_item); if (r) goto done; }
    if (a->destination.path[0] && command!=DF_REFRESH && command!=FA_PICKER && command!=FA_CHECK) {
        r=item_validate(a->folder,&m->fs,&a->destination); if (r) goto done;
    }
    if (command==FA_HANDOFF) r=fm_shell_selection_write(&m->fs,a->paths,a->count,a->path);
    else if (command==FA_CLIP_PATH) {
        /* The Start menu's Cut and Copy: the item's path goes to the same clipboard Files and the desktop use. */
        fm_clipboard_clear(m);
        m->clipboard=calloc(a->count,sizeof(*m->clipboard));
        if (!m->clipboard) r=-ENOMEM;
        else {
            for (unsigned i=0;i<a->count && !r;i++) { m->clipboard[i]=strdup(a->paths[i]); if (m->clipboard[i]) m->clipboard_count++; else r=-ENOMEM; }
            m->cut=a->multi;
            if (!r) r=fm_clipboard_save(m);
        }
    }
    else if (command==FA_LEGACY_DROP) {
        fm_select(m,(unsigned)a->index,0);
        r=fm_clipboard(m,!a->multi); if (!r) r=fm_clipboard_save(m);
    } else if (command==FA_DRAG_LOAD) {
        r=fm_drag_load(&m->fs,&a->paths,&a->types,&a->count);
        /* fx-explorerperf round 4: a promise that names its items (a drag out of a compressed folder): they are shown
         * and evaluated as they are, not files yet (no stat) */
        int promised=r==-EINPROGRESS && !fm_drag_load_promise(&m->fs,&a->paths,&a->types,&a->count);
        if (promised) r=0;
        if (!r && a->count!=a->expected) r=-EINVAL;
        if (!r) {
            a->items=calloc(a->count,sizeof(*a->items)); if (!a->items) r=-ENOMEM;
            for (unsigned i=0;!r && i<a->count;i++) {
                struct desk_file_item *item=&a->items[i];
                strcpy(item->path,a->paths[i]); item->volume=fm_volume(item->path);
                if (item->volume>='A' && item->volume<='Z') item->generation=a->generation[item->volume-'A'];
                if (promised) { a->item_count++; continue; }
                r=m->fs.stat_path(m->fs.ctx,item->path,&item->meta); item->known=!r;
                if (!r) r=item_validate(a->folder,&m->fs,item);
                if (!r) a->item_count++;
            }
        }
        if (!r && promised) r=DESK_DRAG_PROMISED;
    } else if (command==FA_DRAG_SAVE) r=fm_drag_save(&m->fs,a->paths,a->types,a->count);
    else if (command==FA_LINK_DROP) {
        struct fm_model *target=calloc(1,sizeof(*target));
        struct desk_launch_record *record=calloc(1,sizeof(*record));
        if (!target || !record) r=-ENOMEM;
        else {
            fm_init(target,&m->fs); strcpy(target->path,a->path);
            for (unsigned i=0;!r && i<a->count;i++) {
                char link[FM_PATH];
                memset(record,0,sizeof(*record));
                if (ciuki_reg_suffix(a->paths[i],".lnk")) r=fm_link_read(&m->fs,a->paths[i],record);
                else {
                    record->show=1;
                    if (strlen(a->paths[i])>=sizeof(record->target)) r=-ENAMETOOLONG;
                    else strcpy(record->target,a->paths[i]);
                    snprintf(record->label,sizeof(record->label),"%.63s",fm_basename(a->paths[i]));
                }
                if (!r) r=fm_shortcut(target,record,link);
                if (!r) { snprintf(a->created[a->created_count++],FM_NAME,"%s",fm_basename(link)); r=folder_refresh(target); }
            }
            fm_destroy(target);
            if (!r) { m->fs=a->view_fs; r=folder_refresh(m); }
        }
        free(target); free(record);
    } else if (command==FA_DELETE || command==FA_EMPTY) {
        if (rb_policy_load(&m->fs,&a->policy)) rb_policy_default(&a->policy);
        struct fm_meta meta;
        a->is_folder=a->count==1 && !m->fs.stat_path(m->fs.ctx,a->paths[0],&meta) && meta.type==FM_DIR;
        /* fx-deskitems: the bundled installer store offered after this delete exists (else no offer). */
        if (a->path[0] && (m->fs.stat_path(m->fs.ctx,a->path,&meta) || meta.type!=FM_DIR)) a->path[0]=0;
    } else if (command==FA_PICKER) r=fm_navigate(m,a->path);
    else if (command==FA_CHECK) {
        struct desk_folder *scratch=calloc(1,sizeof(*scratch));
        if (!scratch) r=-ENOMEM;
        else {
            scratch->model.fs=m->fs;
            strcpy(scratch->shortcut_target,a->target); strcpy(scratch->shortcut_args,a->arguments);
            r=shortcut_command(scratch);
            if (!r && !desk_target_url(scratch->shortcut_target)) {
                char path[FM_PATH]; struct fm_meta meta;
                r=fm_posix_path(path,scratch->shortcut_target);
                if (!r) r=m->fs.stat_path(m->fs.ctx,path,&meta);
                if (!r && !a->target_item.path[0]) {
                    strcpy(a->target_item.path,path); a->target_item.meta=meta; a->target_item.known=1;
                    a->target_item.volume=fm_volume(path);
                    if (a->target_item.volume>='A' && a->target_item.volume<='Z') a->target_item.generation=a->generation[a->target_item.volume-'A'];
                    r=item_validate(a->folder,&m->fs,&a->target_item);
                }
            }
            if (!r) { strcpy(a->target,scratch->shortcut_target); strcpy(a->arguments,scratch->shortcut_args); }
            free(scratch);
        }
    } else if (command==DF_REFRESH) { r=folder_refresh(m); if (!r) folder_warm_icons(m); }   /* deskicons: the listing arrives with its icons */
    else if (command==DF_FOLDER || command==DF_TEXT || command==DF_BITMAP) {
        r=fm_unique(m,command==DF_FOLDER ? _("New Folder") : command==DF_TEXT ? _("New Text Document") : _("New Bitmap Image"),
                    command==DF_FOLDER ? "" : command==DF_TEXT ? ".txt" : ".bmp",a->name);
        if (!r) r=command==DF_BITMAP ? fm_bitmap(m,a->name) : fm_create(m,a->name,command==DF_FOLDER);
        if (!r && command==DF_BITMAP) { r=folder_refresh(m); if (!r) fm_select_name(m,a->name,0); }
    } else if (command==DF_RENAME) {
        if (index<0 || (unsigned)index>=m->count) r=-ENOENT;
        else r=fm_rename_undo(m,(unsigned)index,a->edit);
    } else if (command==DF_CUT || command==DF_COPY || command==DF_SHORTCUT) {
        if (index<0 || (unsigned)index>=m->count) r=-ENOENT;
        else {
            if (!a->multi || !fm_selected(m,NULL)) fm_select(m,(unsigned)index,0);
            r=fm_clipboard(m,command==DF_CUT);
            if (!r && command!=DF_SHORTCUT) r=fm_clipboard_save(m);
            if (!r && command==DF_SHORTCUT) r=fm_link_selection(m,m->clipboard,m->clipboard_count);
            if (!r && command==DF_SHORTCUT) r=folder_refresh(m);
        }
    } else if (command==DF_PASTE_SHORTCUT) {
        r=fm_link_selection(m,m->clipboard,m->clipboard_count);
        if (!r) r=folder_refresh(m);
    } else if (command==DF_SHORTCUT_FINISH) {
        struct desk_launch_record *record=calloc(1,sizeof(*record));
        if (!record) r=-ENOMEM;
        else {
            snprintf(record->label,sizeof(record->label),"%.63s",a->name);
            strcpy(record->target,a->target); strcpy(record->arguments,a->arguments); record->show=1;
            size_t n=strlen(a->name); int suffix=ciuki_reg_suffix(a->name,".lnk")!=NULL;
            if (n+(suffix ? 0u : 4u)>=sizeof(a->name)) r=-ENAMETOOLONG;
            else {
                if (!suffix) strcat(a->name,".lnk");
                r=folder_link_create(&m->fs,m->path,a->name,record);
            }
            free(record);
            if (!r) r=folder_refresh(m);
        }
    } else r=-EINVAL;
    /* Refresh is presentation work. Keep the merged adapter out of physical
     * operations, then enumerate the view only after those operations finish. */
    if (command>0 && command!=DF_CUT && command!=DF_COPY && command!=DF_REFRESH && !r) {
        m->fs=a->view_fs; r=folder_refresh(m);
        if (!r && (command==DF_RENAME || command==DF_FOLDER || command==DF_TEXT || command==DF_BITMAP))
            fm_select_name(m,command==DF_RENAME ? a->edit : a->name,0);
    }
done:
    if (!r && command>0 && command!=DF_CUT && command!=DF_COPY) container_snapshot(a->folder,m,&a->container);
    a->error=r;
    clock_gettime(CLOCK_MONOTONIC,&end);
    uint64_t ns=(uint64_t)(end.tv_sec-begin.tv_sec)*1000000000ull+end.tv_nsec-begin.tv_nsec;
    if (command!=FA_DRAG_LOAD || (r!=-EINPROGRESS && r!=DESK_DRAG_PROMISED))   /* fx-explorerperf rounds 3-4: a promise read again each 100 ms is not logged each time */
        fprintf(stderr,"[desktop] storage-result kind=folder command=%d ms=%llu error=%d\n",command,(unsigned long long)(ns/1000000),r);
}
static struct folder_action *action_new(struct desktop *d,int command)
{
    struct desk_folder *f=d->sh.folder;
    if (!f || f->action || f->busy) return NULL;
    folder_hidden_sync(d);   /* fx-deskitems: the action's listing hides what the view hides */
    struct folder_action *a=calloc(1,sizeof(*a)); if (!a) return NULL;
    if (action_clone(&a->model,&f->model)) { action_free(a); return NULL; }
    a->view_fs=f->model.fs; a->model.fs=*folder_physical_fs(f);
    memcpy(a->generation,d->sh.media.generation,sizeof(a->generation));
    a->folder=f; a->command=command; a->revision=++f->revision; a->wizard_serial=f->wizard_serial;
    return a;
}
static int action_start(struct desktop *d,struct folder_action *a)
{
    if (!d->wake) {
        d->sh.folder->action=a; folder_async_work(a); a->job.done=1;
        folder_async_service(d); return 0;
    }
    int e=cp_job_start(&a->job,folder_async_work,a,d->wake,d->wake_ctx);
    if (e) { action_free(a); return e; }
    d->sh.folder->action=a; return 0;
}
static void folder_async_destroy(struct desk_folder *f)
{
    if (!f->action) return;
    cp_job_finish(&f->action->job); action_free(f->action); f->action=NULL;
}
static int folder_async_command(struct desktop *d,const struct folder_command *q)
{
    struct desk_folder *f=d->sh.folder;
    if (f->action || f->busy) return -EBUSY;
    folder_hidden_sync(d);   /* fx-deskitems */
    struct folder_action *a=calloc(1,sizeof(*a)); if (!a) return -ENOMEM;
    a->folder=f; a->command=q->command; a->revision=++f->revision; a->view_fs=q->view_fs;
    a->destination=q->destination; a->target_item=q->target_item;
    unsigned count=q->command==DF_PASTE_SHORTCUT ? q->clipboard_count : 0;
    for (unsigned i=0;q->items && i<q->model.count;i++) if (q->model.entries[i].selected || (int)i==q->index) count++;
    a->items=calloc(count,sizeof(*a->items));
    if (count && !a->items) { action_free(a); return -ENOMEM; }
    for (unsigned i=0;q->items && i<q->model.count;i++) if (q->model.entries[i].selected || (int)i==q->index) a->items[a->item_count++]=q->items[i];
    if (q->command==DF_PASTE_SHORTCUT && q->clipboard_count) {
        memcpy(a->items,q->clipboard,q->clipboard_count*sizeof(*q->clipboard)); a->item_count=q->clipboard_count;
    }
    int r=action_clone(&a->model,&q->model); if (r) { action_free(a); return r; }
    a->index=q->index; a->multi=q->multi; strcpy(a->edit,q->edit);
    a->wizard_serial=q->wizard_serial;
    if (q->index>=0 && (unsigned)q->index<q->model.count) strcpy(a->old_name,q->model.entries[q->index].name);
    if (q->command==DF_SHORTCUT_FINISH) {
        if (!f->wizard || f->wizard_serial!=q->wizard_serial) { action_free(a); return 0; }
        strcpy(a->name,q->name); strcpy(a->target,q->target); strcpy(a->arguments,q->arguments);
    }
    if (q->command==DF_REFRESH) a->model.fs=a->view_fs;
    a->focus_unselected=q->focus_unselected; a->systems=q->systems;
    strcpy(a->focused,q->focused);
    return action_start(d,a);
}
static int folder_async_delete(struct desktop *d,int empty)
{
    struct desk_folder *f=d->sh.folder; struct folder_action *a=action_new(d,empty ? FA_EMPTY : FA_DELETE);
    if (!a) return f->action ? -EBUSY : -ENOMEM;
    a->model.fixed=folder_fixed(d); a->flags=f->delete_flags;
    if (!empty && f->installer[0]) snprintf(a->path,sizeof(a->path),"%s",f->installer);   /* fx-deskitems */
    if (!empty && f->pending_items) {
        a->items=malloc(f->pending_count*sizeof(*a->items)); if (!a->items) { action_free(a); return -ENOMEM; }
        memcpy(a->items,f->pending_items,f->pending_count*sizeof(*a->items)); a->item_count=f->pending_count;
    }
    if (!empty) {
        a->paths=calloc(f->pending_count,sizeof(*a->paths)); if (!a->paths) { action_free(a); return -ENOMEM; }
        for (unsigned i=0;i<f->pending_count;i++) {
            a->paths[i]=strdup(f->pending[i]);
            if (!a->paths[i]) { action_free(a); return -ENOMEM; }
            ++a->count;
        }
    }
    return action_start(d,a);
}
static int folder_async_picker(struct desktop *d,const struct desk_file_item *item)
{
    struct folder_action *a=action_new(d,FA_PICKER); if (!a) return -EBUSY;
    strcpy(a->path,item->path); a->target_item=*item;
    return action_start(d,a);
}
static int folder_async_check(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; struct folder_action *a=action_new(d,FA_CHECK); if (!a) return -EBUSY;
    if (f->shortcut_item.path[0]) a->target_item=f->shortcut_item;
    else if (!desk_target_url(f->shortcut_target)) {
        char path[FM_PATH]; if (!fm_posix_path(path,f->shortcut_target)) {
            (void)desk_folder_capture_path(d,path,&a->target_item);
            if (!a->target_item.known) memset(&a->target_item,0,sizeof(a->target_item));
        }
    }
    strcpy(a->name,f->shortcut_name); strcpy(a->target,f->shortcut_target); strcpy(a->arguments,f->shortcut_args); return action_start(d,a);
}
static int action_paths(struct folder_action *a,char *const *paths,unsigned count)
{
    if (!count || count>FM_LISTING_MAX) return -EINVAL;   /* fx-bigfolders: any selection of the desktop's items */
    a->paths=calloc(count,sizeof(*a->paths)); if (!a->paths) return -ENOMEM;
    for (unsigned i=0;i<count;i++) {
        a->paths[i]=strdup(paths[i]); if (!a->paths[i]) return -ENOMEM;
        ++a->count;
    }
    return 0;
}
static int action_items(struct folder_action *a,const struct desk_file_item *items,unsigned count)
{
    char **paths=items_paths(items,count); if (count && !paths) return -ENOMEM;
    int r=action_paths(a,paths,count); free(paths); if (r) return r;
    a->items=malloc(count*sizeof(*items)); if (count && !a->items) return -ENOMEM;
    if (count) memcpy(a->items,items,count*sizeof(*items));
    a->item_count=count;
    return 0;
}
static int folder_async_transfer(struct desktop *d,const struct desk_file_item *items,unsigned count,const struct desk_file_item *to,int place,int32_t x,int32_t y)
{
    struct folder_action *a=action_new(d,FA_LINK_DROP); if (!a) return -EBUSY;
    int e=action_items(a,items,count);
    if (!e) { a->created=calloc(count,sizeof(*a->created)); if (!a->created) e=-ENOMEM; }
    if (e) { action_free(a); return e; }
    a->destination=*to; strcpy(a->path,to->path); a->place=place; a->x=x; a->y=y;
    return action_start(d,a);
}
int desk_folder_drag_begin_async(struct desktop *d,int client,unsigned button,unsigned count)
{
    (void)client; (void)button;
    struct folder_action *a=action_new(d,FA_DRAG_LOAD); if (!a) return -EBUSY;
    a->expected=count; return action_start(d,a);
}
int desk_folder_drag_save_async(struct desktop *d,unsigned button)
{
    (void)button;
    struct folder_action *a=action_new(d,FA_DRAG_SAVE); if (!a) return -EBUSY;
    const struct sh_dnd *g=&d->sh.dnd;
    int e=action_items(a,g->items,g->count);
    if (!e) { a->types=malloc(g->count); if (!a->types) e=-ENOMEM; else memcpy(a->types,g->types,g->count); }
    if (e) { action_free(a); return e; }
    return action_start(d,a);
}
/* Start menu Cut/Copy of a file outside the desktop folder: cut!=0 moves on paste. */
int desk_folder_clip_path(struct desktop *d,const char *path,int cut)
{
    if (!d->sh.folder) return -ENODEV;
    struct desk_file_item item; memset(&item,0,sizeof(item));
    int e=desk_folder_capture_path(d,path,&item); if (e) return e;
    struct folder_action *a=action_new(d,FA_CLIP_PATH); if (!a) return -EBUSY;
    e=action_items(a,&item,1);
    if (e) { action_free(a); return e; }
    a->multi=cut!=0;
    return action_start(d,a);
}
static int folder_async_legacy_drop(struct desktop *d,int copy)
{
    struct desk_folder *f=d->sh.folder; int index=d->sh.icon_selected-3;
    if (index<0 || (unsigned)index>=d->sh.folder->model.count) return -ENOENT;
    struct folder_action *a=action_new(d,FA_LEGACY_DROP); if (!a) return -EBUSY;
    fm_result_paths_free(a->model.result_paths,a->model.result_count); a->model.result_count=0;
    a->model.result_paths=calloc(a->model.count,sizeof(*a->model.result_paths));
    if (!a->model.result_paths) { action_free(a); return -ENOMEM; }
    a->model.result_count=a->model.count;
    if (!(a->model.result_paths[index]=strdup(d->sh.icons[index+3].argument))) { action_free(a); return -ENOMEM; }
    a->model.entries[index].result=(unsigned)index+1;
    a->items=calloc(1,sizeof(*a->items));
    if (!a->items) { action_free(a); return -ENOMEM; }
    int captured=desk_folder_capture_entry(d,(unsigned)index,a->items);
    if (captured) { action_free(a); return captured; }
    a->item_count=1;
    for (unsigned i=0;i<a->model.count;i++) a->model.entries[i].selected=i==(unsigned)index;
    a->index=index; a->multi=copy; a->x=d->mouse_x; a->y=d->mouse_y;
    /* Resolve the drop while this view/window is still the one the user saw.
     * Completion must not hit-test again after selection/window changes. */
    int target=desk_hit(d,a->x,a->y);
    if (target>=0 && d->clients[target].program==DESK_APP_FILES && desk_contains(desk_content(&d->clients[target]),a->x,a->y)) {
        const struct desk_client *c=&d->clients[target]; struct desk_box b=desk_content(c);
        a->place=2; a->drop_client=target; a->drop_pid=c->pid; a->drop_channel=c->channel;
        a->drop_window_id=c->window_id;
        desk_message(&a->drop_message,DESK_FILE_DROP,16);
        a->drop_message.data[0]=(uint8_t)c->version; a->drop_message.data[2]=(uint8_t)c->minor;
        desk_put32(a->drop_message.data+4,copy ? 1u : 0u);
        desk_put32(a->drop_message.data+8,(uint32_t)(a->x-b.x)); desk_put32(a->drop_message.data+12,(uint32_t)(a->y-b.y));
    } else if (target<0 && a->y>=DESK_TOPBAR && a->y<(int)d->height-DESK_TASKBAR_H) {
        for (int k=3;k<d->sh.icon_count;k++) if ((unsigned)(k-3)<f->model.count && k!=d->sh.icon_selected &&
            f->model.entries[k-3].meta.type==FM_DIR && desk_contains(d->sh.icons[k].box,a->x,a->y)) {
            int e=desk_folder_capture_entry(d,(unsigned)(k-3),&a->destination);
            if (!e) strcpy(a->path,a->destination.path);
            if (e) { action_free(a); return e; }
            a->place=1; break;
        }
    }
    return action_start(d,a);
}
int desk_folder_selection_handoff(struct desktop *d,const struct desk_file_item *items,unsigned count,unsigned action)
{
    struct folder_action *a=action_new(d,FA_HANDOFF); if (!a) return -EBUSY;
    int e=action_items(a,items,count); if (e) { action_free(a); return e; }
    a->flags=action; return action_start(d,a);
}
/* fx-explorerperf round 6: the handoff of a drop on a .zip icon: Files' --zip-drop takes the manifest and the archive */
#define FA_HANDOFF_ZIP 0x10000u
#define FA_HANDOFF_ZIP_MOVE 0x20000u
int desk_folder_zip_handoff(struct desktop *d,const struct desk_file_item *items,unsigned count,const char *archive,int move)
{
    if (!archive || !archive[0] || strchr(archive,':') || strlen(archive)>=sizeof(((struct folder_action *)0)->arguments)) return -EINVAL;
    struct folder_action *a=action_new(d,FA_HANDOFF); if (!a) return -EBUSY;
    int e=action_items(a,items,count); if (e) { action_free(a); return e; }
    a->flags=FA_HANDOFF_ZIP|(move ? FA_HANDOFF_ZIP_MOVE : 0u); snprintf(a->arguments,sizeof(a->arguments),"%s",archive);
    return action_start(d,a);
}
static void action_adopt(struct fm_model *m,struct fm_model *result)
{
    char **paths=m->result_paths; m->result_paths=result->result_paths; result->result_paths=paths;
    unsigned count=m->result_count; m->result_count=result->result_count; result->result_count=count;
    struct fm_entry *old=m->entries; m->entries=result->entries; result->entries=old;
    m->count=result->count; m->capacity=result->capacity; m->active=result->active; m->anchor=result->anchor;
}
static int folder_async_service(struct desktop *d)
{
    struct desk_folder *f=d->sh.folder; struct folder_action *a=f->action;
    if (!a) return 0;
    if (a->job.started ? !cp_job_ready(&a->job) : !a->job.done) return 1;
    /* Keep row-based interactions attached to the list they began on. */
    if ((a->command>0 && a->command!=DF_CUT && a->command!=DF_COPY) || a->command==FA_LINK_DROP)
        if (d->wake && folder_view_pinned(d,a->command==DF_RENAME)) return 1;
    cp_job_finish(&a->job); f->action=NULL;
    int command=a->command;
    if (command==FA_HANDOFF) {
        if (a->error) error(d,a->error);
        else if (!d->power.state) {
            char argument[DESK_ARG_MAX+1];
            int n=a->flags&FA_HANDOFF_ZIP ? snprintf(argument,sizeof(argument),"--zip-drop=%c:@%s:%s",a->flags&FA_HANDOFF_ZIP_MOVE ? 'm' : 'c',a->path,a->arguments) :
                  snprintf(argument,sizeof(argument),"--file-action=%u:@%s",a->flags,a->path);
            if (n<0 || (unsigned)n>=sizeof(argument)) error(d,-ENAMETOOLONG);
            else if (desk_task_launch(d,"files",argument)<0) error(d,errno ? -errno : -EIO);
        }
        action_free(a); return 0;
    }
    if (command==FA_CLIP_PATH) {
        if (a->error) file_error_named(d,a->multi ? DF_CUT : DF_COPY,a->count ? fm_basename(a->paths[0]) : NULL,a->error,0);
        else {
            free(f->clipboard_items); f->clipboard_items=a->items; f->clipboard_count=a->item_count;
            a->items=NULL; a->item_count=0;
            char **old=f->model.clipboard; unsigned count=f->model.clipboard_count;
            f->model.clipboard=a->model.clipboard; f->model.clipboard_count=a->model.clipboard_count;
            f->model.cut=a->model.cut; f->model.clipboard_sequence=a->model.clipboard_sequence;
            a->model.clipboard=old; a->model.clipboard_count=count;
        }
        action_free(a); return 0;
    }
    if (command==FA_LEGACY_DROP) {
        if (a->error) error(d,a->error);
        else if (!d->power.state) {
            if (a->place==2) {
                const struct desk_client *c=&d->clients[a->drop_client];
                if (c->window && c->pid==a->drop_pid && c->channel==a->drop_channel && c->window_id==a->drop_window_id &&
                    c->program==DESK_APP_FILES) desk_queue(d,a->drop_client,&a->drop_message);
            } else if (a->place==1) {
                int e=job(d,a->multi ? FM_COPY : FM_MOVE,a->items,a->item_count,&a->destination,0);
                if (e) error(d,e);
            }
        }
        action_free(a); return 0;
    }
    if (command==FA_DRAG_LOAD || command==FA_DRAG_SAVE) {
        if (command==FA_DRAG_LOAD) {
            desk_shell_drag_ready(d,a->error,a->paths,a->types,a->items,a->count);
            a->paths=NULL; a->types=NULL; a->items=NULL; a->item_count=a->count=0;
        } else desk_shell_drag_ready(d,a->error,NULL,NULL,NULL,0);
        action_free(a); return 0;
    }
    if ((command==FA_PICKER || command==FA_CHECK || command==DF_SHORTCUT_FINISH) &&
        (!f->wizard || a->wizard_serial!=f->wizard_serial)) { action_free(a); return 0; }
    if (a->error) {
        if (command==FA_DELETE || command==FA_EMPTY) { pending_free(f); f->installer[0]=f->installer_source[0]=0; }
        if (command==DF_REFRESH) hide_free(f);   /* fx-deskitems: no delete of the rest after a failed listing */
        if (command==FA_PICKER || command==FA_CHECK || command==DF_SHORTCUT_FINISH) {
            snprintf(f->wizard_error,sizeof(f->wizard_error),"%s",fm_error_reason(a->error)); shortcut_damage(d);
        } else {
            /* fx-deskbasics: the message names the item the command acted on. */
            const char *name=command==DF_RENAME && a->old_name[0] ? a->old_name : command_item_name(&f->model,command,a->index,a->name);
            if (!name && a->count) name=fm_basename(a->paths[0]);
            file_error_named(d,command==FA_DELETE ? DF_DELETE : command,name,a->error,0);
        }
    } else if (command==FA_DELETE || command==FA_EMPTY) {
        f->policy=a->policy; f->model.fixed=a->model.fixed;
        if (command==FA_DELETE && !a->path[0]) f->installer[0]=f->installer_source[0]=0;   /* fx-deskitems: no store */
        if (d->power.state) { pending_free(f); action_free(a); return 0; }
        if (command==FA_DELETE && !f->pending_count) { action_free(a); return 0; }
        if (command==FA_EMPTY && !f->bin_full) desk_shell_message(d,_("Recycle Bin"),_("The Recycle Bin is already empty."),0);
        else if (!f->policy.confirm) desk_folder_confirmed(d,command==FA_EMPTY ? SH_CONFIRM_EMPTY : SH_CONFIRM_DELETE);
        else {
            int recycle=command==FA_DELETE && rb_classify(&f->policy,f->model.fixed,a->flags,a->paths,a->count)!=0;
            char title[64],text[FM_NAME+200];
            rb_delete_prompt(a->count,a->is_folder,a->count ? fm_basename(a->paths[0]) : "",recycle,title,sizeof(title),text,sizeof(text));
            desk_shell_confirm(d,title,text,recycle ? DU_DLG_ICON_QUESTION : DU_DLG_ICON_WARNING,command==FA_EMPTY ? SH_CONFIRM_EMPTY : SH_CONFIRM_DELETE);
        }
    } else if (command==FA_PICKER) {
        if (!f->picker) f->picker=calloc(1,sizeof(*f->picker));
        if (f->picker) {
            fm_destroy(f->picker); *f->picker=a->model; memset(&a->model,0,sizeof(a->model));
            f->wizard=3; f->wizard_focus=1; f->picker_scroll=0; f->picker_click=-1;
            snprintf(f->picker_path,sizeof(f->picker_path),"%s",a->path); shortcut_damage(d);
        } else error(d,-ENOMEM);
    } else if (command==FA_CHECK) {
        f->shortcut_item=a->target_item;
        strcpy(f->shortcut_name,a->name);
        strcpy(f->shortcut_target,a->target); strcpy(f->shortcut_args,a->arguments);
        if (!f->shortcut_name[0]) snprintf(f->shortcut_name,sizeof(f->shortcut_name),"%.240s",desk_target_url(a->target) ? _("Internet Shortcut") : fm_basename(a->target));
        if (!f->shortcut_name[0]) snprintf(f->shortcut_name,sizeof(f->shortcut_name),"%s",_("New Shortcut"));
        f->wizard=2; f->wizard_focus=0; f->wizard_select_all=1; shortcut_damage(d);
    } else if (command==DF_CUT || command==DF_COPY) {
        free(f->clipboard_items); f->clipboard_items=a->items; f->clipboard_count=a->item_count;
        a->items=NULL; a->item_count=0;
        char **old=f->model.clipboard; unsigned count=f->model.clipboard_count;
        f->model.clipboard=a->model.clipboard; f->model.clipboard_count=a->model.clipboard_count;
        f->model.cut=a->model.cut; f->model.clipboard_sequence=a->model.clipboard_sequence;
        a->model.clipboard=old; a->model.clipboard_count=count;
    } else {
        action_adopt(&f->model,&a->model);
        if (a->container.path[0]) f->container=a->container;
        if (command==FA_LINK_DROP && a->place && !d->safe_mode) {
            for (unsigned i=0;i<a->created_count;i++)
                cfg_icon_move_at(&d->sh.cfg,a->created[i],d->width,d->height,a->x+(int)i*16,a->y+(int)i*16);
            d->sh.want_save=1;
        }
        if (command==DF_RENAME) {
            if (!cfg_icon_rename(&d->sh.cfg,a->old_name,a->edit)) error(d,-ENOSPC);
            d->sh.want_save=1; f->editing=-1;
        }
        if (command==DF_SHORTCUT_FINISH) desk_folder_shortcut_close(d);
        desk_folder_changed(d);
        /* fx-deskitems: the item just made (or renamed) by its name, as Windows' DefView selects the new pidl
         * (IShellView::SelectItem with SVSI_EDIT), never by a row index of a listing sorted another way. */
        if (command==DF_FOLDER || command==DF_TEXT || command==DF_BITMAP) {
            int k=desk_folder_icon_named(d,a->name);
            if (k>=3) {
                for (int i=0;i<d->sh.icon_count;i++) d->sh.icons[i].selected=i==k;
                d->sh.icon_selected=d->sh.anchor=k; desk_folder_rename(d,k);
            }
        } else if (command==DF_RENAME) {
            int k=desk_folder_icon_named(d,a->edit);
            if (k>=3) {
                for (int i=0;i<d->sh.icon_count;i++) d->sh.icons[i].selected=i==k;
                d->sh.icon_selected=d->sh.anchor=k;
            }
        }
        else if (command==DF_REFRESH && f->after_count) {
            /* fx-deskitems: the shared items left this desktop; the user's own ones now get the delete question. */
            struct desk_file_item *own=f->after_items; unsigned n=f->after_count;
            f->after_items=NULL; f->after_count=0;
            int e=delete_request_bound(d,own,n,f->delete_flags); free(own);
            if (e) error(d,e);
        }
        else if (command==DF_REFRESH) {
            for (int k=0;k<d->sh.icon_count;k++) {
                if (k<3 && (a->systems&(1u<<k))) d->sh.icons[k].selected=1;
                if (a->focused[0] && !strcmp(d->sh.icons[k].argument,a->focused)) d->sh.icon_selected=d->sh.anchor=k;
            }
            d->sh.focus_unselected=a->focus_unselected;
        }
    }
    action_free(a); return 0;
}

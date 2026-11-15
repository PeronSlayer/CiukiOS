/* SPDX-License-Identifier: MIT
 * UI-owned cache; the worker passes ownership through a locked mailbox.
 * Painting never reads files, decodes images or frees published pixels. */
static int ft_key_of(struct files_app *a, unsigned i, struct ft_key *key)
{
    if (i>=a->model.count || a->model.entries[i].meta.type!=FM_FILE) return 0;
    const struct fm_entry *e=&a->model.entries[i];
    const char *ext=strrchr(e->name,'.');
    if (!ext || (strcasecmp(ext,".bmp") && strcasecmp(ext,".png") &&
        strcasecmp(ext,".jpg") && strcasecmp(ext,".jpeg") && strcasecmp(ext,".gif") &&
        strcasecmp(ext,".doc") && strcasecmp(ext,".xls") && strcasecmp(ext,".ppt"))) return 0;
    if (fm_entry_path(&a->model,i,key->path)) return 0;
    key->size=e->meta.size; key->modified=e->meta.modified;
    return 1;
}
static int ft_find(struct files_thumbnails *t, const struct ft_key *key)
{
    for (unsigned i=0;i<FT_SLOTS;i++) if (t->cache[i].valid && ft_equal(key,&t->cache[i].key)) return (int)i;
    return -1;
}
static void thumb_rows(struct files_app *a)
{
    struct du_widget *list=W(a,W_LIST);
    list->previews=NULL;
    if (list->view!=DU_THUMBS || !a->thumbnails || a->loading) return;
    struct files_thumbnails *t=a->thumbnails;
    memset(t->rows,0,sizeof(t->rows));
    for (unsigned i=0;i<list->count && i<FM_ENTRIES;i++) {
        struct ft_key key;
        if (!ft_key_of(a,i,&key)) continue;
        int slot=ft_find(t,&key);
        if (slot>=0) t->rows[i]=t->cache[slot].pixels;
    }
    list->previews=t->rows;
}
static void thumb_service(struct files_app *a)
{
    struct files_worker *w=a->worker;
    if (!w) return;
    pthread_mutex_lock(&w->lock);
    struct ft_job *done=w->thumb_result; w->thumb_result=NULL;
    pthread_mutex_unlock(&w->lock);
    struct files_thumbnails *t=a->thumbnails;
    if (done) {
        if (t) {
            struct ft_entry *entry=&t->cache[done->slot];
            free(entry->pixels);
            *entry=(struct ft_entry){done->key,done->pixels,++t->clock,1};
            done->pixels=NULL; t->busy=0;
            thumb_rows(a);
            du_invalidate(a->ui,W(a,W_LIST)->box);
        }
        ft_job_free(done);
    }
    struct du_widget *list=W(a,W_LIST);
    if (list->view!=DU_THUMBS || a->loading || a->reading || a->job_active) return;
    if (!t) {
        t=calloc(1,sizeof(*t)); if (!t) return;
        a->thumbnails=t; thumb_rows(a);
    }
    if (t->busy) return;
    uint8_t keep[FT_SLOTS]={0};
    struct ft_key next={0}; int wanted=0; unsigned visible=0;
    /* Cap the visible working set too: oversized windows cannot thrash the
     * cache endlessly. Scrolling admits the next set of pictures. */
    for (unsigned i=0;i<list->count && visible<FT_SLOTS;i++) {
        struct du_rect r=du_list_row(list,i);
        struct ft_key key;
        if (r.w<=0 || r.h<=0 || !ft_key_of(a,i,&key)) continue;
        visible++;
        int slot=ft_find(t,&key);
        if (slot>=0) { keep[slot]=1; t->cache[slot].used=++t->clock; }
        else if (!wanted) { next=key; wanted=1; }
    }
    if (!wanted) return;
    unsigned slot=FT_SLOTS;
    for (unsigned i=0;i<FT_SLOTS;i++) if (!keep[i] &&
        (slot==FT_SLOTS || !t->cache[i].valid || t->cache[i].used<t->cache[slot].used)) {
        slot=i; if (!t->cache[i].valid) break;
    }
    if (slot==FT_SLOTS) return;
    struct ft_job *job=calloc(1,sizeof(*job)); if (!job) return;
    job->key=next; job->fs=a->model.fs; job->slot=slot;
    pthread_mutex_lock(&w->lock);
    w->thumb_pending=job; t->busy=1;
    pthread_cond_signal(&w->changed);
    pthread_mutex_unlock(&w->lock);
}
static void thumb_destroy(struct files_app *a)
{
    if (!a->thumbnails) return;
    W(a,W_LIST)->previews=NULL;
    for (unsigned i=0;i<FT_SLOTS;i++) free(a->thumbnails->cache[i].pixels);
    free(a->thumbnails); a->thumbnails=NULL;
}

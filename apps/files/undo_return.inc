/* SPDX-License-Identifier: MIT -- return restored/exported objects to the Bin.
 * Retain the named output until a full counterpart and its INFO2 record are
 * durable. An INFO2 failure can then discard only our new copy and retry. */
struct fm_undo_return {
    struct rb_bin bin;
    char source[FM_PATH],target[FM_PATH];
    uint64_t content,target_ino;
    uint32_t target_dev;
    int created,owned,committed;
};
static int undo_copying(const struct fm_job *j)
{ return j->undo_return && !j->undo_return->committed; }
static int undo_delete_tree(const struct fm_vfs *fs,const char *path)
{
    struct fm_job *remove=calloc(1,sizeof(*remove));if(!remove)return -ENOMEM;
    char *paths[]={(char *)path};int e=fm_job_start(remove,fs,FM_DELETE,paths,1,NULL);
    while(!e && remove->state==FM_RUNNING)fm_job_step(remove);
    if(!e && remove->state!=FM_DONE)e=remove->error?-remove->error:-EIO;
    fm_job_destroy(remove);free(remove);return e;
}
static int undo_copy_prepare(struct fm_job *j,const struct fm_frame *f)
{
    if(j->undo_return || !j->undoing || j->kind!=FM_MOVE || !j->undo || !j->next ||
       j->next>j->undo->count || !undo_info2_set(&j->undo->entries[j->next-1]))return 0;
    struct fm_undo_return *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    int e=rb_open(&j->fs,fm_drive_letter(f->target),1,&r->bin);
    if(!e)e=op_stamp(&j->fs,f->source,&r->content,1);
    if(e) { if(r->bin.locked) { r->bin.dirty=0;rb_close(&j->fs,&r->bin,0); }free(r);return e; }
    strcpy(r->source,f->source);strcpy(r->target,f->target);j->undo_return=r;return 0;
}
static int undo_copy_mark(struct fm_job *j,const struct fm_frame *f)
{
    if(!undo_copying(j) || j->depth!=1)return 0;
    struct fm_undo_return *r=j->undo_return;struct fm_meta meta;r->created=1;
    int e=j->fs.stat_path(j->fs.ctx,f->target,&meta);if(e)return e;
    r->target_dev=meta.dev;r->target_ino=meta.ino;r->owned=1;return 0;
}
static void undo_copy_abort(struct fm_job *j)
{
    struct fm_undo_return *r=j->undo_return;if(!r)return;
    int e=0;
    if(!r->committed && r->created) {
        struct fm_meta meta;e=j->fs.stat_path(j->fs.ctx,r->target,&meta);
        if(e==-ENOENT)e=0;
        else if(!e) {
            if(r->owned && (meta.dev!=r->target_dev || meta.ino!=r->target_ino))e=-EBUSY;
            else e=undo_delete_tree(&j->fs,r->target);
        }
    }
    /* A failed publication must not be retried implicitly by rb_close. */
    r->bin.dirty=0;int closed=rb_close(&j->fs,&r->bin,0);if(!e)e=closed;
    j->undo_return=NULL;free(r);
    if(e) { j->cleanup_error=-e;j->state=FM_FAILED;if(!j->error)j->error=-e; }
}
static int undo_copy_commit(struct fm_job *j,const struct fm_frame *f,const uint8_t record[RB_RECORD])
{
    struct fm_undo_return *r=j->undo_return;if(!r || !r->created || !r->owned)return -EIO;
    uint64_t current;int e=op_stamp(&j->fs,r->source,&current,1);
    if(!e && current!=r->content)e=-EBUSY;
    if(e)return e;
    struct fm_meta meta;e=j->fs.stat_path(j->fs.ctx,r->target,&meta);if(e)return e;
    if(meta.dev!=r->target_dev || meta.ino!=r->target_ino)return -EBUSY;
    struct rb_item item;memset(&item,0,sizeof(item));
    memcpy(item.original,record,RB_PATH);item.index=desk_link_get32(record+260);
    item.drive=fm_drive_letter(r->target);item.directory=meta.type==FM_DIR;
    item.size=item.directory?j->totals[j->next-1].bytes:meta.size;item.modified=meta.modified;
    item.deleted_filetime=desk_link_get32(record+268)|((uint64_t)desk_link_get32(record+272)<<32);
    item.deleted=item.deleted_filetime>=UINT64_C(116444736000000000)?
        (int64_t)((item.deleted_filetime-UINT64_C(116444736000000000))/10000000):0;
    snprintf(item.stored,sizeof(item.stored),"%s",fm_basename(r->target));
    for(unsigned i=0;i<r->bin.count;i++)if(!compare(r->bin.items[i].stored,item.stored))return -EEXIST;
    e=rb_add(&r->bin,&item);if(!e)e=rb_save(&j->fs,&r->bin);if(e)return e;
    r->committed=1;
    /* From this durable boundary the Bin owns a complete, described copy.
     * Failed original cleanup keeps that copy and reports retained sources. */
    e=undo_delete_tree(&j->fs,r->source);
    if(e)keep_source(j,f->source,e,f->meta.type==FM_DIR);
    undo_copy_abort(j);return 0;
}

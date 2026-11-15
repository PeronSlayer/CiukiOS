/* Transport-only VM fixtures have no retained-image catalogue. Production
 * FAT selection/restoration is exercised by run_persistent_saves.sh --rebase. */
int dos_save_store_select(struct vfs_table *t,const char *root,struct dos_save_identity *id,
                          dos_save_base_verify verify,void *arg,char path[DOS_SAVE_PATH])
{
    (void)t; (void)verify; (void)arg;
    snprintf(path,DOS_SAVE_PATH,"%s\\G%uK%u%s.COW",root,id->game,id->kernel,id->base);
    return -FS_ENOENT;
}
int dos_save_store_restore(struct vfs_table *t,const char *root,const struct dos_save_identity *id,const char *path)
{ (void)t; (void)root; (void)id; (void)path; CHECK(false); return -FS_ENOENT; }

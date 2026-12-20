/* SPDX-License-Identifier: MIT -- fx-isofollow: preflight follows the same
 * directory links as enumeration and reads; no mutation before refusal. */
static const struct { const char *path, *target; } copy_links[] = {
    {"/mnt/d/link", "/mnt/d/data"},
    {"/mnt/d/symbolic", "/mnt/d/data"},
    {"/mnt/d/source/inside", "/mnt/d/data"},
    {"/mnt/d/alias", "/mnt/d/data/sub"},
    {"/mnt/d/unrelated", "/mnt/d/database"},
};
static unsigned copy_mutations;
static int copy_resolve_error, copy_remote_unresolved;
static const char *copy_follow(const char *path, char out[FM_PATH], int leaf)
{
    for (unsigned i=0;i<sizeof(copy_links)/sizeof(*copy_links);i++) {
        size_t n=strlen(copy_links[i].path);
        if (!strncmp(path,copy_links[i].path,n) && (!path[n] || path[n]=='/') && (leaf || path[n])) {
            int r=snprintf(out,FM_PATH,"%s%s",copy_links[i].target,path+n);
            assert(r<FM_PATH); return out;
        }
    }
    return path;
}
static int copy_link_target(void *ctx,const char *path,char out[FM_PATH])
{
    (void)ctx;
    if (copy_resolve_error) return -copy_resolve_error;
    /* A network provider answers EOPNOTSUPP for a link its server resolves. */
    if (copy_remote_unresolved && path[0]=='/' && path[1]=='/') return -EOPNOTSUPP;
    for (unsigned i=0;i<sizeof(copy_links)/sizeof(*copy_links);i++) if (!strcmp(path,copy_links[i].path)) {
        strcpy(out,copy_links[i].target); return 0;
    }
    return -EINVAL;
}
static int copy_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{ char out[FM_PATH]; return fake_vfs.list(ctx,copy_follow(path,out,1),flags,emit,arg); }
static int copy_stat(void *ctx,const char *path,struct fm_meta *meta)
{ char out[FM_PATH]; return fake_vfs.stat_path(ctx,copy_follow(path,out,0),meta); }
static int copy_open(void *ctx,const char *path,int mode)
{ char out[FM_PATH]; if (mode) copy_mutations++; return fake_vfs.open(ctx,copy_follow(path,out,0),mode); }
static int copy_mkdir(void *ctx,const char *path)
{ copy_mutations++; return fake_vfs.mkdir(ctx,path); }
static int copy_rename(void *ctx,const char *a,const char *b)
{ copy_mutations++; return fake_vfs.rename(ctx,a,b); }
static int copy_unlink(void *ctx,const char *path)
{ copy_mutations++; return fake_vfs.unlink(ctx,path); }
static int copy_rmdir(void *ctx,const char *path)
{ copy_mutations++; return fake_vfs.rmdir(ctx,path); }
static struct fm_vfs copy_fixture(void)
{
    fixture();
    fake_create("/mnt/d/data",FM_DIR); fake_create("/mnt/d/data/sub",FM_DIR);
    fake_file("/mnt/d/data/save.dat",12,19);
    fake_create("/mnt/d/database",FM_DIR); fake_file("/mnt/d/database/other.dat",7,4);
    fake_create("/mnt/d/source",FM_DIR); fake_file("/mnt/d/source/first.dat",3,7);
    for (unsigned i=0;i<sizeof(copy_links)/sizeof(*copy_links);i++) {
        int n=fake_create(copy_links[i].path,FM_DIR); assert(n>=0);
        fake_nodes[n].meta.attributes|=FM_ATTR_REPARSE;
    }
    struct fm_vfs fs=fake_vfs;
    fs.list=copy_list; fs.stat_path=copy_stat; fs.open=copy_open;
    fs.mkdir=copy_mkdir; fs.rename=copy_rename; fs.unlink=copy_unlink; fs.rmdir=copy_rmdir;
    fs.link_target=copy_link_target; copy_mutations=0; copy_resolve_error=0; copy_remote_unresolved=0;
    return fs;
}
static void copy_subtree_tests(void)
{
    struct fm_job *j=calloc(1,sizeof(*j)); assert(j);
    const struct { const char *source, *destination; } refused[] = {
        {"/mnt/d/link", "/mnt/d/data/sub"},         /* D:\link -> D:\data */
        {"/mnt/d/symbolic", "/mnt/d/data/sub"},     /* directory symbolic link */
        {"/mnt/d/source", "/mnt/d/data/sub"},       /* link met during count */
        {"/mnt/d/link", "/mnt/d/data"},             /* target itself */
        {"/mnt/d/data", "/mnt/d/alias"},            /* destination link */
        {"/mnt/d/link/sub", "/mnt/d/data/sub"},     /* source ancestor link */
        {"/mnt/d/source", "/mnt/d/alias"},          /* nested and destination links */
    };
    for (unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++) {
        struct fm_vfs fs=copy_fixture();
        /* Even an earlier plain file must not be copied before all sources
         * have been counted. Undo publication must also wait for preflight. */
        char *sources[]={"/system/readme.txt",(char *)refused[i].source};
        assert(!fm_job_start(j,&fs,FM_COPY,sources,2,refused[i].destination));
        j->record_undo=1; finish(j);
        assert(j->state==FM_FAILED && j->error==EINVAL && j->subtree && j->counting);
        assert(!copy_mutations && !j->completed && !j->created_count && !j->bytes);
        char title[80],text[DU_DIALOG_TEXT],expected[DU_DIALOG_TEXT]; int icon;
        assert(fm_job_report(j,title,sizeof(title),text,sizeof(text),&icon));
        /* Review r1 finding 2: the item the user selected, not a link met inside it. */
        snprintf(expected,sizeof(expected),"Cannot copy %s: The destination folder is a subfolder of the source folder.",fm_basename(refused[i].source));
        assert(!strcmp(title,"Error Copying File or Folder") && !strcmp(text,expected) && icon==DU_DLG_ICON_ERROR);
        assert(fake_lookup("/mnt/d/data/save.dat")>=0 && fake_lookup("/system/readme.txt")>=0);
        fm_job_destroy(j); fake_assert_clean(); assert(!copy_mutations);
    }
    struct fm_vfs fs=copy_fixture();
    char *plain[]={"/mnt/d/data"};
    assert(fm_job_start(j,&fs,FM_COPY,plain,1,"/mnt/d/data/sub")==-EINVAL);
    assert(!copy_mutations); fm_job_destroy(j);
    /* A sibling with the same prefix is unrelated: the copy proceeds and
     * follows the link into a plain destination folder. */
    char *unrelated[]={"/mnt/d/unrelated"};
    assert(!fm_job_start(j,&fs,FM_COPY,unrelated,1,"/mnt/d/data/sub")); finish(j);
    assert(j->state==FM_DONE && !j->subtree && copy_mutations);
    same("/mnt/d/database/other.dat","/mnt/d/data/sub/unrelated/other.dat");
    assert(!(fake_nodes[fake_lookup("/mnt/d/data/sub/unrelated")].meta.attributes&FM_ATTR_REPARSE));
    fm_job_destroy(j); fake_assert_clean();
    /* A resolution error fails before any output; never fall back to text. */
    fs=copy_fixture(); copy_resolve_error=EACCES;
    assert(!fm_job_start(j,&fs,FM_COPY,unrelated,1,"/mnt/d/data/sub")); finish(j);
    assert(j->state==FM_FAILED && j->error==EACCES && !copy_mutations && !j->subtree);
    fm_job_destroy(j); fake_assert_clean();
    /* Review r1 finding 1: a folder on a network share holding a junction its
     * server resolves (EOPNOTSUPP from the provider) copies to a local folder;
     * on its own server an overlap cannot be ruled out and the copy stops
     * before any write. */
    fs=copy_fixture(); copy_remote_unresolved=1;
    fake_create("//srv",FM_DIR); fake_create("//srv/share",FM_DIR);
    int remote=fake_create("//srv/share/folder",FM_DIR); assert(remote>=0);
    fake_nodes[remote].meta.attributes|=FM_ATTR_REPARSE;
    fake_file("//srv/share/folder/game.dat",5,9); fake_create("//srv/share/other",FM_DIR);
    char *network[]={"//srv/share/folder"};
    assert(!fm_job_start(j,&fs,FM_COPY,network,1,"/mnt/d/data/sub")); finish(j);
    assert(j->state==FM_DONE && !j->subtree && copy_mutations);
    same("//srv/share/folder/game.dat","/mnt/d/data/sub/folder/game.dat");
    fm_job_destroy(j); copy_mutations=0;
    assert(!fm_job_start(j,&fs,FM_COPY,network,1,"//srv/share/other")); finish(j);
    assert(j->state==FM_FAILED && j->error==EOPNOTSUPP && !copy_mutations && !j->subtree);
    fm_job_destroy(j); fake_assert_clean(); free(j);
    puts("PASS fx-isofollow Files: junction/symbolic/ancestor/nested/destination links refuse subtrees before all writes; unrelated copy succeeds");
}

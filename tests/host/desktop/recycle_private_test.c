/* Private-bin routing, migration and failure preservation over the Files
 * model. Kernel isolation is separately tested by file_enforcement_test.c. */
#include "fake_vfs.h"
#include "../../../apps/files/operations.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t user=1000;
static int administrator=1,context_error;
static int context(char drive,uint32_t *uid,int *admin)
{ *uid=user;*admin=administrator;return context_error?context_error:drive=='C'; }
static uint64_t capacity(char drive) { (void)drive;return 100000; }
static void run(struct fm_job *j)
{ for(unsigned i=0;i<100000 && j->state==FM_RUNNING;i++)fm_job_step(j);assert(j->state==FM_DONE); }
static void recycle(const char *source)
{
    struct fm_job *j=calloc(1,sizeof(*j));assert(j);char *paths[]={(char *)source};
    struct rb_policy p;rb_policy_default(&p);
    assert(!rb_delete_job(j,&fake_vfs,paths,1,&p,1u<<2,0));run(j);fm_job_destroy(j);free(j);
}
static void restore(const char *source)
{
    struct fm_job *j=calloc(1,sizeof(*j));assert(j);char *paths[]={(char *)source};
    assert(!rb_restore_job(j,&fake_vfs,paths,1));run(j);fm_job_destroy(j);free(j);
}
static unsigned listing(char path[FM_PATH])
{
    struct fm_model *m=calloc(1,sizeof(*m));assert(m);fm_init(m,&fake_vfs);
    assert(!fm_navigate(m,FM_RECYCLE));unsigned n=m->count;
    if(n && path)assert(!fm_entry_path(m,0,path));fm_destroy(m);free(m);return n;
}
static int fail_migration_publish(void *ctx,const char *from,const char *to)
{
    if(strstr(to,"/RECYCLER/") && !strcmp(fm_basename(to),"INFO2")) return -EIO;
    return fake_vfs.rename(ctx,from,to);
}
int main(void)
{
    fake_reset();fake_image_tree();fake_create("/work",FM_DIR);fake_create("/mnt/d",FM_DIR);
    rb_context_hook=context;rb_capacity_hook=capacity;
    fake_file("/work/a.txt",7,1);recycle("/work/a.txt");
    assert(fake_lookup("/RECYCLER/u000003e8/Dc1.txt")>=0);
    /* fx-sshchk round 6: RECYCLER is a hidden system folder on disk (a Win32 listing hides it by Folder
     * Options); the user's own folder inside is unchanged */
    assert(fake_nodes[fake_lookup("/RECYCLER")].meta.attributes==(CIUKI_ATTR_HIDDEN|CIUKI_ATTR_SYSTEM));
    assert(!(fake_nodes[fake_lookup("/RECYCLER/u000003e8")].meta.attributes&CIUKI_ATTR_SYSTEM));
    char path[FM_PATH];assert(listing(path)==1 && !strcmp(path,"/RECYCLER/u000003e8/Dc1.txt"));
    user=1001;administrator=0;assert(!rb_full(&fake_vfs,1u<<2) && listing(NULL)==0);
    fake_file("/work/b.txt",11,2);recycle("/work/b.txt");
    assert(listing(path)==1 && !strcmp(path,"/RECYCLER/u000003e9/Dc1.txt"));
    struct rb_usage usage;assert(!rb_usage(&fake_vfs,'C',&usage) && usage.items==1 && usage.bytes==11);
    restore(path);assert(fake_lookup("/work/b.txt")>=0 && !rb_full(&fake_vfs,1u<<2));
    user=1000;administrator=1;assert(listing(path)==1);restore(path);
    /* Legacy owner known from metadata, not from the profile basename. */
    rb_context_hook=NULL;
    fake_create("/Windows",FM_DIR);fake_create("/Windows/Profiles",FM_DIR);
    int owner=fake_create("/Windows/Profiles/u00000003",FM_DIR);
    fake_nodes[owner].meta.uid=1001;fake_nodes[owner].meta.owner_known=1;
    fake_file("/Windows/Profiles/u00000003/old.txt",19,3);recycle("/Windows/Profiles/u00000003/old.txt");
    fake_file("/work/unknown.txt",23,4);recycle("/work/unknown.txt");
    assert(fake_lookup("/RECYCLED/Dc1.txt")>=0 && fake_lookup("/RECYCLED/Dc2.txt")>=0);
    assert(fake_nodes[fake_lookup("/RECYCLED")].meta.attributes==(CIUKI_ATTR_HIDDEN|CIUKI_ATTR_SYSTEM));   /* round 6, repaired too */
    rb_context_hook=context;user=1000;administrator=1;
    struct fm_vfs failed=fake_vfs;failed.rename=fail_migration_publish;
    assert(rb_migrate(&failed)==-EIO);
    assert(fake_lookup("/RECYCLED/Dc1.txt")>=0 && fake_lookup("/RECYCLER/u000003e9/Dc2.txt")<0);
    assert(!rb_migrate(&fake_vfs));
    assert(fake_lookup("/RECYCLED/Dc1.txt")<0 && fake_lookup("/RECYCLER/u000003e9/Dc2.txt")>=0);
    fake_file("/work/own.txt",7,8);recycle("/work/own.txt");
    assert(listing(NULL)==2);
    struct fm_job *mixed=calloc(1,sizeof(*mixed));assert(mixed);
    char *both[]={"/RECYCLER/u000003e8/Dc2.txt","/RECYCLED/Dc2.txt"};
    assert(!rb_restore_job(mixed,&fake_vfs,both,2));run(mixed);fm_job_destroy(mixed);free(mixed);
    assert(fake_lookup("/work/unknown.txt")>=0 && fake_lookup("/work/own.txt")>=0);
    assert(!rb_full(&fake_vfs,1u<<2));
    user=1001;administrator=0;assert(listing(path)==1 && strstr(path,"/u000003e9/"));
    restore(path);assert(fake_lookup("/Windows/Profiles/u00000003/old.txt")>=0);
    /* A query failure must be reported by the job, never classified as
     * permanent deletion. Explicit removable deletion keeps the 98 layout. */
    context_error=-EIO;fake_file("/work/keep.txt",5,5);
    struct fm_job *j=calloc(1,sizeof(*j));assert(j);char *paths[]={"/work/keep.txt"};
    struct rb_policy p;rb_policy_default(&p);
    assert(rb_would_recycle(&p,1u<<2,0,paths[0]));
    assert(!rb_delete_job(j,&fake_vfs,paths,1,&p,1u<<2,0));
    for(unsigned i=0;i<10000 && j->state==FM_RUNNING;i++)fm_job_step(j);
    assert(j->state==FM_FAILED && fake_lookup(paths[0])>=0);fm_job_destroy(j);free(j);context_error=0;
    char dir[RB_DIRLEN];assert(!rb_dir('D',dir) && !strcmp(dir,"/mnt/d/RECYCLED"));
    user=1000;administrator=1;
    fake_file("/work/c.txt",3,6);recycle("/work/c.txt");
    j=calloc(1,sizeof(*j));assert(j);assert(!rb_empty_job(j,&fake_vfs,1u<<2));run(j);
    fm_job_destroy(j);free(j);assert(!rb_full(&fake_vfs,1u<<2));
    fake_assert_clean();fake_reset();
    puts("PASS private Recycle Bin: per-user list/icon/quota, restore, Empty, known-owner migration, restricted unknown legacy, query failure preserves source, ownerless FAT layout");
    return 0;
}

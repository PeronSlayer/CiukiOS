/* SPDX-License-Identifier: MIT -- G8 against the real VFS jobs and HKCR server. */
#include "fake_vfs.h"
#include "../../../apps/files/link_recovery.h"
#include "../../../apps/files/operations.h"
#include "../../../apps/desktop/run_model.h"
#include "../../../apps/desktop/download_policy.h"
#include "../../../apps/w32srv/registry.h"
#include "../launch_switch.h"
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct wr_server registry;
static unsigned calls;
static uint32_t exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{ size_t count=0; calls++; uint32_t e=wr_dispatch(&registry,42,in,n,out,cap,&count); *used=(uint32_t)count; return e; }
static void baseline(void)
{
    fake_reset(); fake_image_tree(); fake_create("/work",FM_DIR); fake_create("/dest",FM_DIR);
    fake_create("/Documents/Desktop",FM_DIR); fake_create("/Documents/SendTo",FM_DIR);
    fake_file("/work/a.txt",23,11); fake_file("/work/b.txt",51,23);
}
static void finish(struct fm_job *j)
{
    for(unsigned i=0;j->state==FM_RUNNING || j->state==FM_REPLACE;i++) {
        assert(i<30000);
        if(j->state==FM_REPLACE) fm_job_answer(j,FM_YES); else fm_job_step(j);
    }
    if(j->state!=FM_DONE) fprintf(stderr,"job failed error=%d state=%d\n",j->error,j->state);
    assert(j->state==FM_DONE); assert(!j->undo_error);
}
/* fx-isofollow (418b7d720, docs/validation/fx-isofollow.md): a copy counts its sources
 * before it takes the Undo lock, so a copy refused by the count pass never creates the lock.
 * Run that pass, which must not hold the lock; the next step is the one that takes it. */
static void count_pass(struct fm_job *j)
{
    for(unsigned i=0;j->state==FM_RUNNING && j->counting;i++) { assert(i<30000 && !j->undo_locked); fm_job_step(j); }
    assert(j->state==FM_RUNNING && !j->counting && !j->undo_locked);
}
static void undo(struct fm_job *j)
{ fm_job_destroy(j); int e=fm_undo_start(j,&fake_vfs); if(e)fprintf(stderr,"undo start=%d\n",e); assert(!e); finish(j); fm_job_destroy(j); assert(fake_lookup(FM_UNDO_FILE)<0); }
static __attribute__((noinline)) void undo_tests(void)
{
    baseline(); struct fm_model *m=calloc(1,sizeof(*m)); struct fm_job *j=calloc(1,sizeof(*j)); assert(m && j);
    fm_init(m,&fake_vfs); assert(!fm_navigate(m,"/work")); assert(fm_select_name(m,"a.txt",0)>=0);
    assert(!fm_rename_undo(m,m->active,"new.txt")); assert(fake_lookup("/work/new.txt")>=0); undo(j); assert(fake_lookup("/work/a.txt")>=0);
    assert(!fm_refresh(m)); fm_select_name(m,"a.txt",0); assert(!fm_rename_undo(m,m->active,"A.TXT")); undo(j);
    char *paths[]={"/work/a.txt","/work/b.txt"};
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,paths,2,"/dest")); j->record_undo=1; finish(j); undo(j);
    assert(fake_lookup("/dest/a.txt")<0 && fake_lookup("/work/a.txt")>=0 && fake_lookup("/dest/b.txt")<0);
    assert(!fm_job_start(j,&fake_vfs,FM_MOVE,paths,2,"/dest")); j->record_undo=1; finish(j); undo(j);
    assert(fake_lookup("/work/a.txt")>=0 && fake_lookup("/work/b.txt")>=0 && fake_lookup("/dest/a.txt")<0);
    struct rb_policy policy; rb_policy_default(&policy);
    assert(!rb_delete_job(j,&fake_vfs,paths,2,&policy,0,0)); j->record_undo=1; finish(j);
    assert(fake_lookup("/work/a.txt")<0); undo(j); assert(fake_lookup("/work/a.txt")>=0 && fake_lookup("/work/b.txt")>=0);
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,paths,1,"/dest")); j->record_undo=1; finish(j); fm_job_destroy(j);
    fake_nodes[fake_lookup("/dest/a.txt")].data[0]^=1;
    assert(fm_undo_start(j,&fake_vfs)==-EBUSY); assert(fake_lookup("/dest/a.txt")>=0);
    /* An overwrite invalidates Undo; it cannot erase the prior destination. */
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,paths,1,"/dest")); j->record_undo=1; finish(j); fm_job_destroy(j);
    assert(fm_undo_start(j,&fake_vfs)==-ENOENT);
    /* A folder inverse checks its descendants, not just the folder mtime. */
    fake_create("/work/tree",FM_DIR); fake_file("/work/tree/child",8,1); char *tree[]={"/work/tree"};
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,tree,1,"/dest")); j->record_undo=1; finish(j); fm_job_destroy(j);
    fake_file("/dest/tree/new",2,1); assert(fm_undo_start(j,&fake_vfs)==-EBUSY);
    /* Permanent delete is explicitly not offered as an undoable delete. */
    assert(!rb_delete_job(j,&fake_vfs,paths,1,&policy,0,RB_PERMANENT)); j->record_undo=1; finish(j); fm_job_destroy(j);
    assert(fm_undo_start(j,&fake_vfs)==-ENOENT);
    fm_destroy(m); free(m); free(j); fake_assert_clean();
    puts("PASS G8 Undo: rename/case, multi-copy/move/recycled delete, changed copies/descendants, replacement and permanent-delete safety");
}
static int export_unlink(void *ctx,const char *path)
{ return !strcmp(path,"/RECYCLED/Dc1.txt") ? -EACCES : fake_vfs.unlink(ctx,path); }
static void recycle_export_tests(void)
{
    baseline(); fake_create("/mnt/d",FM_DIR);
    struct fm_job *j=calloc(1,sizeof(*j)); assert(j);
    struct rb_policy policy; rb_policy_default(&policy);
    char *source[]={"/work/a.txt"},*stored[]={"/RECYCLED/Dc1.txt"};
    assert(!rb_delete_job(j,&fake_vfs,source,1,&policy,0,0)); finish(j); fm_job_destroy(j);
    struct rb_usage usage;
    assert(!rb_usage(&fake_vfs,'C',&usage) && usage.items==1);
    /* Copy preserves INFO2; drag negotiation permits Move only. */
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,stored,1,"/dest")); finish(j); fm_job_destroy(j);
    assert(fake_lookup("/dest/a.txt")>=0 && fake_lookup("/dest/Dc1.txt")<0);
    assert(!rb_usage(&fake_vfs,'C',&usage) && usage.items==1);
    assert(!fm_job_start(j,&fake_vfs,FM_MOVE,stored,1,"/dest"));
    for (unsigned n=0;j->state==FM_RUNNING;n++) { assert(n<30000); fm_job_step(j); }
    assert(j->state==FM_REPLACE); fm_job_answer(j,FM_NO); finish(j); fm_job_destroy(j);
    assert(fake_lookup(stored[0])>=0 && !rb_usage(&fake_vfs,'C',&usage) && usage.items==1);
    /* Cross-volume moves which keep their originals retain INFO2. */
    struct fm_vfs fs=fake_vfs; fs.unlink=export_unlink;
    assert(!fm_job_start(j,&fs,FM_MOVE,stored,1,"/mnt/d")); finish(j);
    assert(j->kept==1 && fake_lookup("/mnt/d/a.txt")>=0 && fake_lookup(stored[0])>=0);
    fm_job_destroy(j); assert(!rb_usage(&fake_vfs,'C',&usage) && usage.items==1);
    assert(!fake_vfs.unlink(fake_vfs.ctx,"/dest/a.txt")); /* independent non-overwrite inverse */
    assert(!fm_job_start(j,&fake_vfs,FM_MOVE,stored,1,"/dest")); j->record_undo=1; finish(j); fm_job_destroy(j);
    assert(fake_lookup(stored[0])<0 && !rb_usage(&fake_vfs,'C',&usage) && !usage.items);
    int inverse=fm_undo_start(j,&fake_vfs); if(inverse) fprintf(stderr,"export inverse=%d\n",inverse); assert(!inverse); finish(j); fm_job_destroy(j);
    assert(fake_lookup(stored[0])>=0 && fake_lookup("/dest/a.txt")<0);
    assert(!rb_usage(&fake_vfs,'C',&usage) && usage.items==1);
    assert(!rb_restore_job(j,&fake_vfs,stored,1)); j->record_undo=1; finish(j); fm_job_destroy(j);
    assert(fake_lookup("/work/a.txt")>=0 && fake_lookup(stored[0])<0);
    assert(!fm_undo_start(j,&fake_vfs)); finish(j); fm_job_destroy(j);
    assert(fake_lookup("/work/a.txt")<0 && fake_lookup(stored[0])>=0);
    assert(!rb_restore_job(j,&fake_vfs,stored,1)); finish(j); fm_job_destroy(j);
    assert(fake_lookup("/work/a.txt")>=0); /* original INFO2 survived both inverses */
    fake_create("/work/A folder",FM_DIR); fake_file("/work/A folder/child.txt",35,4);
    char *folder[]={"/work/A folder"},*folder_stored[]={"/RECYCLED/Dc2"};
    assert(!rb_delete_job(j,&fake_vfs,folder,1,&policy,0,0)); finish(j); fm_job_destroy(j);
    assert(!fm_job_start(j,&fake_vfs,FM_MOVE,folder_stored,1,"/mnt/d")); finish(j); fm_job_destroy(j);
    assert(fake_lookup("/mnt/d/A folder/child.txt")>=0 && fake_lookup(folder_stored[0])<0);
    assert(!rb_usage(&fake_vfs,'C',&usage) && !usage.items);
    /* An orphan can be recovered under its visible stored name. */
    fake_file("/RECYCLED/Dc91.dat",17,2); char *orphan[]={"/RECYCLED/Dc91.dat"};
    assert(!fm_job_start(j,&fake_vfs,FM_MOVE,orphan,1,"/dest"));
    fm_job_cancel(j); while (j->state==FM_RUNNING) fm_job_step(j);
    assert(j->state==FM_CANCELLED && fake_lookup(orphan[0])>=0); fm_job_destroy(j);
    assert(!fm_job_start(j,&fake_vfs,FM_MOVE,orphan,1,"/dest")); finish(j); fm_job_destroy(j);
    assert(fake_lookup("/dest/Dc91.dat")>=0 && !rb_usage(&fake_vfs,'C',&usage) && !usage.items);
    free(j); fake_assert_clean();
    puts("PASS fx-bc fm2 Recycle Bin export: original names, copy, collision/No, kept originals, cross-volume folders, orphans and cancellation");
}
static void partial_and_concurrent_undo_tests(void)
{
    baseline();
    struct fm_job *a=calloc(1,sizeof(*a)),*b=calloc(1,sizeof(*b)),*inverse=calloc(1,sizeof(*inverse)); assert(a && b && inverse);
    char *paths[]={"/work/a.txt","/work/b.txt"};
    fake_file("/dest/a.txt",7,99);
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths,2,"/dest")); a->record_undo=1;
    for(unsigned i=0;a->state==FM_RUNNING || a->state==FM_REPLACE;i++) {
        assert(i<30000);if(a->state==FM_REPLACE)fm_job_answer(a,FM_NO);else fm_job_step(a);
    }
    assert(a->state==FM_DONE && a->skipped==1);
    undo(a);
    assert(fake_nodes[fake_lookup("/dest/a.txt")].data[0]==99 && fake_lookup("/dest/b.txt")<0);
    /* A merged/partially skipped folder cannot invalidate an independent root. */
    fake_create("/work/tree",FM_DIR);fake_file("/work/tree/child",5,1);
    fake_create("/dest/tree",FM_DIR);fake_file("/dest/tree/child",5,2);
    char *mixed[]={"/work/tree","/work/b.txt"};
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,mixed,2,"/dest"));a->record_undo=1;
    for(unsigned i=0;a->state==FM_RUNNING || a->state==FM_REPLACE;i++) {
        assert(i<30000);if(a->state==FM_REPLACE)fm_job_answer(a,a->prompt_dir?FM_YES:FM_NO);else fm_job_step(a);
    }
    undo(a);assert(fake_lookup("/dest/b.txt")<0 && fake_nodes[fake_lookup("/dest/tree/child")].data[0]==2);
    /* Two live writers overlap; the waiting one cannot mutate before the
     * owner's publication. Undo then holds the same lock through execution. */
    fake_nodes[fake_lookup("/dest/a.txt")].live=0;
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths,1,"/dest"));a->record_undo=1;
    assert(!fm_job_start(b,&fake_vfs,FM_COPY,paths+1,1,"/dest"));b->record_undo=1;
    count_pass(a);fm_job_step(a);assert(a->undo_locked);
    count_pass(b);fm_job_step(b);assert(!b->undo_locked && fake_lookup("/dest/b.txt")<0);
    fm_job_cancel(b);fm_job_step(b);assert(b->state==FM_CANCELLED && a->undo_locked);
    fm_job_destroy(b);
    assert(!fm_job_start(b,&fake_vfs,FM_COPY,paths+1,1,"/dest"));b->record_undo=1;
    assert(fm_undo_start(inverse,&fake_vfs)==-EBUSY);
    finish(a);assert(!a->undo_locked);
    assert(!fm_undo_start(inverse,&fake_vfs));
    count_pass(b);fm_job_step(b);assert(!b->undo_locked && fake_lookup("/dest/b.txt")<0);
    finish(inverse);fm_job_destroy(inverse);assert(fake_lookup("/dest/a.txt")<0);
    finish(b);undo(b);assert(fake_lookup("/dest/b.txt")<0 && fake_lookup("/work/b.txt")>=0);
    fm_job_destroy(a);
    /* A source kept on a read-only volume has no inverse; a successful
     * independent move still does. */
    fake_create("/mnt/d",FM_DIR);fake_create("/mnt/d/dest",FM_DIR);
    strcpy(fake_readonly,"/work/a.txt");
    assert(!fm_job_start(a,&fake_vfs,FM_MOVE,paths,2,"/mnt/d/dest"));a->record_undo=1;finish(a);
    assert(a->kept==1);undo(a);
    assert(fake_lookup("/work/a.txt")>=0 && fake_lookup("/mnt/d/dest/a.txt")>=0 &&
           fake_lookup("/work/b.txt")>=0 && fake_lookup("/mnt/d/dest/b.txt")<0);
    fake_readonly[0]=0;
    /* Conflicting originals still refuse the entire inverse before changes. */
    assert(!fm_job_start(a,&fake_vfs,FM_MOVE,paths+1,1,"/dest"));a->record_undo=1;finish(a);fm_job_destroy(a);
    fake_file("/work/b.txt",3,88);
    assert(fm_undo_start(a,&fake_vfs)==-EEXIST);
    assert(fake_nodes[fake_lookup("/work/b.txt")].data[0]==88 && fake_lookup("/dest/b.txt")>=0);
    /* Dependent roots with the same basename cannot leave a destructive
     * inverse for the first copy after the second overwrites it. */
    fm_job_destroy(a);fake_create("/other",FM_DIR);fake_file("/other/a.txt",8,77);
    fake_nodes[fake_lookup("/dest/b.txt")].live=0;
    char *dependent[]={"/work/a.txt","/other/a.txt"};
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,dependent,2,"/dest"));a->record_undo=1;finish(a);fm_job_destroy(a);
    assert(fm_undo_start(a,&fake_vfs)==-ENOENT && fake_nodes[fake_lookup("/dest/a.txt")].data[0]==77);
    free(a);free(b);free(inverse);fake_assert_clean();
    puts("PASS fx-os-fileops Undo: skipped/partial/kept roots, overlapping writers and inverse execution, conflicting originals");
}
/* fx-bc-fm1 FM-17: Explorer's multi-level Undo (Microsoft KB Q171296: the
 * last 10 operations, newest first), named after the operation it reverses. */
static void undo_level(struct fm_job *j)
{ fm_job_destroy(j); int e=fm_undo_start(j,&fake_vfs); if(e)fprintf(stderr,"undo level start=%d\n",e); assert(!e); finish(j); fm_job_destroy(j); }
static void top(unsigned levels,unsigned kind,unsigned flags)
{
    struct fm_undo_log log; int e=fm_undo_load(&fake_vfs,&log);
    if (!levels) { assert(e==-ENOENT); return; }
    assert(!e); if (log.levels!=levels || log.kind!=kind || log.flags!=flags) fprintf(stderr,"levels=%u kind=%u flags=%u\n",log.levels,log.kind,log.flags);
    assert(log.levels==levels && log.kind==kind && log.flags==flags); fm_undo_free(&log);
}
static void copy_recorded(struct fm_job *j,char *source,const char *destination)
{ char *paths[]={source}; assert(!fm_job_start(j,&fake_vfs,FM_COPY,paths,1,destination)); j->record_undo=1; finish(j); fm_job_destroy(j); }
static void multilevel_undo_tests(void)
{
    baseline(); struct fm_model *m=calloc(1,sizeof(*m)); struct fm_job *j=calloc(1,sizeof(*j)); assert(m && j);
    fm_init(m,&fake_vfs); assert(!fm_navigate(m,"/work")); assert(fm_select_name(m,"a.txt",0)>=0);
    /* Rename, copy, move and recycled delete, then undone newest first. */
    assert(!fm_rename_undo(m,m->active,"r.txt")); top(1,FM_MOVE,FM_UNDO_RENAME);
    copy_recorded(j,"/work/r.txt","/dest"); top(2,FM_COPY,0);
    char *b[]={"/work/b.txt"}; assert(!fm_job_start(j,&fake_vfs,FM_MOVE,b,1,"/dest")); j->record_undo=1; finish(j); fm_job_destroy(j);
    top(3,FM_MOVE,0);
    struct rb_policy policy; rb_policy_default(&policy); char *copied[]={"/dest/r.txt"};
    assert(!rb_delete_job(j,&fake_vfs,copied,1,&policy,0,0)); j->record_undo=1; finish(j); fm_job_destroy(j);
    top(4,FM_DELETE,0); assert(fake_lookup("/dest/r.txt")<0);
    undo_level(j); assert(fake_lookup("/dest/r.txt")>=0); top(3,FM_MOVE,0);
    undo_level(j); assert(fake_lookup("/work/b.txt")>=0 && fake_lookup("/dest/b.txt")<0); top(2,FM_COPY,0);
    undo_level(j); assert(fake_lookup("/dest/r.txt")<0 && fake_lookup("/work/r.txt")>=0); top(1,FM_MOVE,FM_UNDO_RENAME);
    undo_level(j); assert(fake_lookup("/work/a.txt")>=0 && fake_lookup("/work/r.txt")<0);
    top(0,0,0); assert(fake_lookup(FM_UNDO_FILE)<0 && fm_undo_start(j,&fake_vfs)==-ENOENT);
    /* Eleven operations keep the newest ten; the first stays done. */
    char folder[32];
    for (unsigned i=0;i<11;i++) { snprintf(folder,sizeof(folder),"/d%u",i); fake_create(folder,FM_DIR); copy_recorded(j,"/work/b.txt",folder); }
    top(10,FM_COPY,0);
    for (unsigned i=10;i>0;i--) {
        undo_level(j); snprintf(folder,sizeof(folder),"/d%u/b.txt",i); assert(fake_lookup(folder)<0);
        snprintf(folder,sizeof(folder),"/d%u/b.txt",i-1); assert(fake_lookup(folder)>=0);
    }
    assert(fm_undo_start(j,&fake_vfs)==-ENOENT && fake_lookup("/d0/b.txt")>=0);
    /* A changed newest level is refused once and dropped; the earlier one still undoes. */
    fake_create("/s1",FM_DIR); fake_create("/s2",FM_DIR);
    copy_recorded(j,"/work/b.txt","/s1"); copy_recorded(j,"/work/b.txt","/s2"); top(2,FM_COPY,0);
    fake_nodes[fake_lookup("/s2/b.txt")].data[0]^=1;
    assert(fm_undo_start(j,&fake_vfs)==-EBUSY && fake_lookup("/s2/b.txt")>=0); top(1,FM_COPY,0);
    undo_level(j); assert(fake_lookup("/s1/b.txt")<0 && fake_lookup("/s2/b.txt")>=0); top(0,0,0);
    /* Copies answered "No" change nothing and keep the history ... */
    copy_recorded(j,"/work/b.txt","/s1"); top(1,FM_COPY,0);
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,b,1,"/s1")); j->record_undo=1;
    for (unsigned i=0;j->state==FM_RUNNING || j->state==FM_REPLACE;i++) { assert(i<30000); if (j->state==FM_REPLACE) fm_job_answer(j,FM_NO); else fm_job_step(j); }
    assert(j->state==FM_DONE && j->skipped==1); fm_job_destroy(j); top(1,FM_COPY,0);
    /* fx-bc-fm1 round 2: so does a folder copied or moved onto an existing
     * folder whose merge prompt is answered "No" (it used to discard them). */
    fake_create("/tree",FM_DIR); fake_file("/tree/in.txt",9,4); fake_create("/s1/tree",FM_DIR); fake_file("/s1/tree/in.txt",9,5);
    unsigned char kept_byte=fake_nodes[fake_lookup("/s1/tree/in.txt")].data[0];
    char *tree[]={"/tree"};
    for (int kind=FM_COPY;kind<=FM_MOVE;kind++) {
        assert(!fm_job_start(j,&fake_vfs,kind,tree,1,"/s1")); j->record_undo=1;
        for (unsigned i=0;j->state==FM_RUNNING || j->state==FM_REPLACE;i++) {
            assert(i<30000);
            if (j->state==FM_REPLACE) { assert(j->prompt_dir && j->depth==1); fm_job_answer(j,FM_NO); } else fm_job_step(j);
        }
        assert(j->state==FM_DONE && j->skipped==1); fm_job_destroy(j); top(1,FM_COPY,0);
        assert(fake_lookup("/tree/in.txt")>=0 && fake_nodes[fake_lookup("/s1/tree/in.txt")].data[0]==kept_byte);
    }
    /* A merge answered "Yes" with one item inside answered "No" did change the
     * folder: it has no inverse and still discards the history. */
    fake_file("/tree/new.txt",3,6); fake_create("/s3",FM_DIR); copy_recorded(j,"/work/a.txt","/s3"); top(2,FM_COPY,0);
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,tree,1,"/s1")); j->record_undo=1;
    for (unsigned i=0;j->state==FM_RUNNING || j->state==FM_REPLACE;i++) {
        assert(i<30000);
        if (j->state==FM_REPLACE) fm_job_answer(j,j->depth==1?FM_YES:FM_NO); else fm_job_step(j);
    }
    assert(j->state==FM_DONE && j->skipped==1 && fake_lookup("/s1/tree/new.txt")>=0); fm_job_destroy(j); top(0,0,0);
    fake_create("/s4",FM_DIR); copy_recorded(j,"/work/b.txt","/s4"); top(1,FM_COPY,0);
    /* ... a replacement has no inverse and discards every earlier level. */
    copy_recorded(j,"/work/a.txt","/s2"); top(2,FM_COPY,0);
    copy_recorded(j,"/work/b.txt","/s1"); top(0,0,0); assert(fake_lookup("/s1/b.txt")>=0);
    /* So does a permanent delete. */
    copy_recorded(j,"/work/a.txt","/dest"); top(1,FM_COPY,0);
    char *s2[]={"/s2/b.txt"}; assert(!rb_delete_job(j,&fake_vfs,s2,1,&policy,0,RB_PERMANENT)); j->record_undo=1; finish(j); fm_job_destroy(j);
    top(0,0,0); assert(fake_lookup("/dest/a.txt")>=0);
    /* A malformed or old-format journal is never replayed; the next operation replaces it. */
    assert(!fm_write_new(&fake_vfs,FM_UNDO_FILE,"CIUKUNDO\0\0\0\0\0\0\0\0",16));
    struct fm_undo_log bad; assert(fm_undo_load(&fake_vfs,&bad)==-EINVAL && fm_undo_start(j,&fake_vfs)==-EINVAL);
    copy_recorded(j,"/work/b.txt","/s2"); top(1,FM_COPY,0); undo_level(j); top(0,0,0);
    fm_destroy(m); free(m); free(j); fake_assert_clean();
    puts("PASS fx-bc-fm1 multi-level Undo: rename/copy/move/delete newest first, 10 levels, stale level dropped, skips keep and replacements/permanent deletes discard history");
}
/* fx-rtfm round 2: the Files process the area self-test opens (files --areatest-undo) journals its operations in a
 * private Undo context. The checks' rename, Recycle Bin delete, copy, move and their Undo, and the private context's
 * start and clear, leave the user's own journal byte for byte as it was, and the user's level still undoes after. */
static void private_undo_tests(void)
{
    baseline(); struct fm_model *m=calloc(1,sizeof(*m)); struct fm_job *j=calloc(1,sizeof(*j)); assert(m && j);
    assert(!fm_undo_private);
    assert(strcmp(fm_session_file(FM_SESSION_UNDO),fm_session_file(FM_SESSION_AREATEST_UNDO)));
    assert(strcmp(fm_session_file(FM_SESSION_UNDO_LOCK),fm_session_file(FM_SESSION_AREATEST_UNDO_LOCK)));
    char user_journal[FM_PATH]; snprintf(user_journal,sizeof(user_journal),"%s",FM_UNDO_FILE);
    /* The user's history: two levels (a copy, then a rename). */
    fake_create("/user",FM_DIR); copy_recorded(j,"/work/b.txt","/user");
    fm_init(m,&fake_vfs); assert(!fm_navigate(m,"/user")); assert(fm_select_name(m,"b.txt",0)>=0);
    assert(!fm_rename_undo(m,m->active,"mine.txt")); top(2,FM_MOVE,FM_UNDO_RENAME); fm_destroy(m);
    int node=fake_lookup(user_journal); assert(node>=0);
    struct fake_node before=fake_nodes[node];
    fm_undo_private=1;
    assert(!strcmp(FM_UNDO_FILE,fm_session_file(FM_SESSION_AREATEST_UNDO)) && strcmp(FM_UNDO_FILE,user_journal));
    /* The private context starts empty: Ctrl+Z has nothing to undo (never the user's level). */
    assert(!fm_undo_session_start(&fake_vfs)); top(0,0,0); assert(fm_undo_start(j,&fake_vfs)==-ENOENT); fm_job_destroy(j);
    /* fm.rename_undo: F2 + Ctrl+Z. */
    fake_create("/Documents/SelfTest",FM_DIR); fake_create("/Documents/SelfTest/AreaTest",FM_DIR);
    fake_file("/Documents/SelfTest/AreaTest/alpha.abc",5,3);
    fm_init(m,&fake_vfs); assert(!fm_navigate(m,"/Documents/SelfTest/AreaTest")); assert(fm_select_name(m,"alpha.abc",0)>=0);
    assert(!fm_rename_undo(m,m->active,"bravo.xyz")); top(1,FM_MOVE,FM_UNDO_RENAME);
    undo_level(j); top(0,0,0); assert(fake_lookup("/Documents/SelfTest/AreaTest/alpha.abc")>=0); fm_destroy(m);
    /* fm.delete_undo: Delete (to the Recycle Bin) + Ctrl+Z, then Shift+Delete. */
    struct rb_policy policy; rb_policy_default(&policy); char *scratch[]={"/Documents/SelfTest/AreaTest/alpha.abc"};
    assert(!rb_delete_job(j,&fake_vfs,scratch,1,&policy,0,0)); j->record_undo=1; finish(j); fm_job_destroy(j);
    top(1,FM_DELETE,0); undo_level(j); top(0,0,0); assert(fake_lookup(scratch[0])>=0);
    /* fm.clipboard / fm.copy_to: copy and move recorded, two private levels. */
    fake_create("/Documents/SelfTest/AreaTest/sub",FM_DIR);
    copy_recorded(j,scratch[0],"/Documents/SelfTest/AreaTest/sub"); top(1,FM_COPY,0);
    char *moved[]={"/Documents/SelfTest/AreaTest/sub/alpha.abc"}; fake_create("/Documents/SelfTest/AreaTest/other",FM_DIR);
    assert(!fm_job_start(j,&fake_vfs,FM_MOVE,moved,1,"/Documents/SelfTest/AreaTest/other")); j->record_undo=1; finish(j); fm_job_destroy(j);
    top(2,FM_MOVE,0); assert(fake_lookup(FM_UNDO_FILE)>=0);
    /* Files' exit clears the private context. */
    assert(!fm_undo_session_start(&fake_vfs)); top(0,0,0);
    assert(fake_lookup(fm_session_file(FM_SESSION_AREATEST_UNDO))<0 && fake_lookup(fm_session_file(FM_SESSION_AREATEST_UNDO_LOCK))<0);
    fm_undo_private=0;
    /* The user's journal is unchanged, byte for byte, and its newest level (the rename) still undoes, then the copy. */
    node=fake_lookup(user_journal); assert(node>=0);
    assert(fake_nodes[node].meta.size==before.meta.size && !memcmp(fake_nodes[node].data,before.data,sizeof(before.data)));
    assert(fake_lookup(FM_UNDO_LOCK_FILE)<0);
    top(2,FM_MOVE,FM_UNDO_RENAME); undo_level(j); assert(fake_lookup("/user/b.txt")>=0 && fake_lookup("/user/mine.txt")<0);
    top(1,FM_COPY,0); undo_level(j); assert(fake_lookup("/user/b.txt")<0); top(0,0,0);
    free(m); free(j); fake_assert_clean();
    puts("PASS fx-rtfm private Undo: the self-test's rename/delete/copy/move and Undo leave the user's Undo journal byte-identical");
}
static uint32_t owner_self=41;
static uint64_t owner_start=UINT64_C(0x123456789);
static int owner_status;
static int owner_query(uint32_t pid,uint32_t *actual,uint64_t *start)
{
    if (!pid || pid==owner_self) { *actual=owner_self; *start=owner_start; return 0; }
    if (owner_status<0) return owner_status;
    if (!owner_status) return -ESRCH;
    *actual=pid; *start=owner_start+(owner_status==1); return 0; /* 1: reused PID; 2: live owner */
}
static void abandoned_undo_tests(void)
{
    struct fm_job *a=calloc(1,sizeof(*a)),*b=calloc(1,sizeof(*b)); assert(a && b);
    char *paths[]={"/work/a.txt","/work/b.txt"};
    fm_undo_owner_hook=owner_query;
    for (int reused=0;reused<2;reused++) {
        baseline(); owner_self=41; owner_status=0;
        fake_create("/previous",FM_DIR);
        assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths+1,1,"/previous"));a->record_undo=1;finish(a);fm_job_destroy(a);
        assert(fake_lookup(FM_UNDO_FILE)>=0);
        assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths,2,"/dest"));a->record_undo=1;
        for (unsigned i=0;!a->completed;i++) { assert(i<30000);fm_job_step(a); }
        int lock=fake_lookup(FM_UNDO_LOCK_FILE);assert(lock>=0 && a->undo_locked);
        assert(fake_nodes[lock].meta.size==24);
        assert(desk_link_get32(fake_nodes[lock].data+8)==41);
        assert(desk_link_get32(fake_nodes[lock].data+16)==(uint32_t)owner_start);
        assert(desk_link_get32(fake_nodes[lock].data+20)==(uint32_t)(owner_start>>32));
        /* Kill after one completed root, leaving both the partial batch and
         * the previous journal. Destruction here only frees host resources. */
        a->undo_locked=0;fm_job_destroy(a);owner_self=42;owner_status=reused;
        assert(fake_lookup("/dest/a.txt")>=0 && fake_lookup("/dest/b.txt")<0);
        strcpy(fake_readonly,FM_UNDO_FILE);
        assert(fm_undo_start(b,&fake_vfs)==-EROFS);
        assert(fake_lookup(FM_UNDO_FILE)>=0 && fake_lookup(FM_UNDO_LOCK_FILE)==lock);
        fake_readonly[0]=0;
        assert(fm_undo_start(b,&fake_vfs)==-ENOENT);
        assert(fake_lookup(FM_UNDO_FILE)<0 && fake_lookup(FM_UNDO_LOCK_FILE)<0);
        assert(fake_lookup("/dest/a.txt")>=0 && fake_lookup("/previous/b.txt")>=0);
        assert(fake_lookup("/work/a.txt")>=0 && fake_lookup("/work/b.txt")>=0);
        assert(!fm_job_start(b,&fake_vfs,FM_COPY,paths+1,1,"/dest"));b->record_undo=1;finish(b);undo(b);
        assert(fake_lookup("/dest/a.txt")>=0 && fake_lookup("/dest/b.txt")<0);
    }
    baseline(); owner_self=41;owner_status=0;
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths,1,"/dest"));a->record_undo=1;
    count_pass(a);assert(fake_lookup(FM_UNDO_LOCK_FILE)<0);fm_job_step(a);
    int lock=fake_lookup(FM_UNDO_LOCK_FILE);assert(lock>=0);
    fake_nodes[lock].meta.modified=1; /* arbitrarily old: never a stealing criterion */
    owner_self=42;owner_status=-EIO;
    assert(fm_undo_start(b,&fake_vfs)==-EIO && fake_lookup(FM_UNDO_LOCK_FILE)==lock);
    owner_status=2; /* another process sees the live copy's original start identity */
    assert(!fm_job_start(b,&fake_vfs,FM_COPY,paths+1,1,"/dest"));b->record_undo=1;
    count_pass(b);
    for (unsigned i=0;i<3;i++) {
        fm_job_step(b);assert(!b->undo_locked && a->undo_locked);
        assert(fake_lookup(FM_UNDO_LOCK_FILE)==lock && fake_lookup("/dest/b.txt")<0);
    }
    fm_job_cancel(b);fm_job_step(b);fm_job_destroy(b);finish(a);undo(a);
    /* Death partway through executing Undo cannot replay its remaining roots. */
    baseline();owner_self=41;owner_status=0;
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths,2,"/dest"));a->record_undo=1;finish(a);fm_job_destroy(a);
    assert(!fm_undo_start(a,&fake_vfs));
    for (unsigned i=0;!a->completed;i++) { assert(i<30000);fm_job_step(a); }
    a->undo_locked=0;fm_job_destroy(a);owner_self=42;
    assert(fm_undo_start(b,&fake_vfs)==-ENOENT);
    assert(fake_lookup("/dest/a.txt")<0 && fake_lookup("/dest/b.txt")>=0);
    assert(fake_lookup("/work/a.txt")>=0 && fake_lookup("/work/b.txt")>=0);
    /* Restart preserves a surviving client's lock AND its previous journal. */
    baseline();
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths,1,"/dest"));a->record_undo=1;finish(a);fm_job_destroy(a);
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths+1,1,"/dest"));a->record_undo=1;count_pass(a);fm_job_step(a);
    lock=fake_lookup(FM_UNDO_LOCK_FILE);assert(lock>=0 && a->undo_locked);
    int journal=fake_lookup(FM_UNDO_FILE);assert(journal>=0);
    unsigned char saved[2048];size_t bytes=fake_nodes[journal].meta.size;assert(bytes<=sizeof(saved));
    memcpy(saved,fake_nodes[journal].data,bytes);
    owner_self++;owner_status=2;
    assert(!fm_undo_session_start(&fake_vfs));
    assert(fake_lookup(FM_UNDO_LOCK_FILE)==lock && fake_lookup(FM_UNDO_FILE)==journal);
    assert(fake_nodes[journal].meta.size==bytes && !memcmp(saved,fake_nodes[journal].data,bytes));
    owner_status=-EIO;assert(fm_undo_session_start(&fake_vfs)==-EIO);
    assert(fake_lookup(FM_UNDO_LOCK_FILE)==lock && fake_lookup(FM_UNDO_FILE)==journal);
    /* Once the recorded owner's death is proven, bootstrap discards both. */
    owner_status=0;
    a->undo_locked=0;fm_job_destroy(a);
    assert(!fm_undo_session_start(&fake_vfs));assert(!fm_undo_session_start(&fake_vfs));
    assert(fake_lookup(FM_UNDO_FILE)<0 && fake_lookup(FM_UNDO_LOCK_FILE)<0);
    assert(fm_undo_start(b,&fake_vfs)==-ENOENT && fake_lookup("/dest/a.txt")>=0);
    /* No recorded identity means bootstrap cannot prove an owner dead. */
    assert(!fm_write_new(&fake_vfs,FM_UNDO_LOCK_FILE,"bad",3));
    assert(!fm_write_new(&fake_vfs,FM_UNDO_FILE,"keep",4));
    assert(!fm_undo_session_start(&fake_vfs));
    lock=fake_lookup(FM_UNDO_LOCK_FILE);journal=fake_lookup(FM_UNDO_FILE);
    assert(lock>=0 && journal>=0 && fake_nodes[lock].meta.size==3 && fake_nodes[journal].meta.size==4);
    assert(!memcmp(fake_nodes[lock].data,"bad",3) && !memcmp(fake_nodes[journal].data,"keep",4));
    fm_undo_owner_hook=NULL;free(a);free(b);fake_assert_clean();
    puts("PASS fx-os-fileops abandoned Undo: dead/reused PID, partial recording/inverse discarded, live old lock retained, query/cleanup errors, logon reset");
}
/* fx-bigfolders round 3: an inline level (a real copy) plus a spilled level ("<journal>.L7", CIUKUNL1) and a stray
 * spill temporary ("<journal>.L9.tmp"); keep.dat beside them is not Undo state. */
static void session_end_fixture(struct fm_job *a,char *const *paths,char spill[FM_PATH],char stray[FM_PATH],char keep[FM_PATH])
{
    baseline();
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths,1,"/dest"));a->record_undo=1;finish(a);fm_job_destroy(a);
    int journal=fake_lookup(FM_UNDO_FILE);assert(journal>=0);
    struct fake_node *n=&fake_nodes[journal];assert(!memcmp(n->data,"CIUKUND3",8) && desk_link_get32(n->data+8)==1);
    assert(n->meta.size+16<=FAKE_DATA);
    uint8_t *level=n->data+n->meta.size;desk_link_put32(level,FM_COPY);desk_link_put32(level+4,0);desk_link_put32(level+8,1);desk_link_put32(level+12,7);
    n->meta.size+=16;desk_link_put32(n->data+8,2);
    const char *source="/dest/spilled.txt",*target="/work/spilled.txt";
    uint8_t file[24+20+64]={0};unsigned a_len=(unsigned)strlen(source),b_len=(unsigned)strlen(target);
    memcpy(file,"CIUKUNL1",8);desk_link_put32(file+8,FM_COPY);desk_link_put32(file+12,0);desk_link_put32(file+16,1);desk_link_put32(file+20,7);
    desk_link_put32(file+24,a_len);desk_link_put32(file+28,b_len);desk_link_put32(file+32,5);
    memcpy(file+44,source,a_len);memcpy(file+44+a_len,target,b_len);
    snprintf(spill,FM_PATH,"%s.L7",FM_UNDO_FILE);snprintf(stray,FM_PATH,"%s.L9.tmp",FM_UNDO_FILE);
    snprintf(keep,FM_PATH,"%s/keep.dat",fm_session_file(FM_SESSION_DIR));
    assert(!fm_write_new(&fake_vfs,spill,file,44+a_len+b_len));
    assert(!fm_write_new(&fake_vfs,stray,"partial",7));assert(!fm_write_new(&fake_vfs,keep,"keep",4));
    struct fm_undo_log log;assert(!fm_undo_load(&fake_vfs,&log));
    assert(log.levels==2 && log.kind==FM_COPY && log.count==1 && !strcmp(log.entries[0].source,source));fm_undo_free(&log);
}
static void undo_session_end_tests(void)
{
    struct fm_job *a=calloc(1,sizeof(*a));assert(a);
    char *paths[]={"/work/a.txt"};char spill[FM_PATH],stray[FM_PATH],keep[FM_PATH];struct fm_undo_log log;
    fm_undo_owner_hook=owner_query;owner_self=41;owner_status=0;
    /* Session end without a lock: the journal, the spill file and the stray temporary go; other files stay. */
    session_end_fixture(a,paths,spill,stray,keep);
    assert(!fm_undo_session_end(&fake_vfs));
    assert(fake_lookup(FM_UNDO_FILE)<0 && fake_lookup(spill)<0 && fake_lookup(stray)<0 && fake_lookup(FM_UNDO_LOCK_FILE)<0);
    assert(fake_lookup(keep)>=0 && fm_undo_load(&fake_vfs,&log)==-ENOENT);
    assert(!fm_undo_session_end(&fake_vfs));   /* nothing left: still success */
    /* A lock a live process holds keeps the whole history (journal, spill files, lock) for the next boundary. */
    session_end_fixture(a,paths,spill,stray,keep);
    uint8_t record[24]={0};memcpy(record,"CIUKULK1",8);desk_link_put32(record+8,77);
    desk_link_put32(record+16,(uint32_t)owner_start);desk_link_put32(record+20,(uint32_t)(owner_start>>32));
    assert(!fm_write_new(&fake_vfs,FM_UNDO_LOCK_FILE,record,sizeof(record)));
    owner_status=2;assert(!fm_undo_session_end(&fake_vfs));
    assert(fake_lookup(FM_UNDO_FILE)>=0 && fake_lookup(spill)>=0 && fake_lookup(stray)>=0 && fake_lookup(FM_UNDO_LOCK_FILE)>=0);
    assert(!fm_undo_load(&fake_vfs,&log) && log.levels==2);fm_undo_free(&log);
    owner_status=-EIO;assert(fm_undo_session_end(&fake_vfs)==-EIO && fake_lookup(spill)>=0);
    /* Once the owner is dead, the next boundary (end or start) clears everything, the lock included. */
    owner_status=0;assert(!fm_undo_session_end(&fake_vfs));
    assert(fake_lookup(FM_UNDO_FILE)<0 && fake_lookup(spill)<0 && fake_lookup(stray)<0 && fake_lookup(FM_UNDO_LOCK_FILE)<0);
    assert(fake_lookup(keep)>=0 && fm_undo_load(&fake_vfs,&log)==-ENOENT);
    /* Session start after a crash shares the body: it removes the spill files a crash left. */
    session_end_fixture(a,paths,spill,stray,keep);
    assert(!fm_undo_session_start(&fake_vfs));
    assert(fake_lookup(FM_UNDO_FILE)<0 && fake_lookup(spill)<0 && fake_lookup(stray)<0 && fm_undo_load(&fake_vfs,&log)==-ENOENT);
    fm_undo_owner_hook=NULL;free(a);fake_assert_clean();
    puts("PASS fx-bigfolders Undo per session: session end/start remove the journal, spill files and spill temporaries; a live owner's history is kept until the next boundary");
}
static __attribute__((noinline)) void link_tests(void)
{
    baseline(); struct fm_model *m=calloc(1,sizeof(*m)); struct desk_launch_record *r=calloc(1,sizeof(*r)),*decoded=calloc(1,sizeof(*decoded)); assert(m && r && decoded);
    fm_init(m,&fake_vfs); assert(!fm_navigate(m,"/work"));
    strcpy(r->label,"Ciuki document"); strcpy(r->target,"/work/a.txt"); r->show=1;
    char path[FM_PATH]; assert(!fm_shortcut(m,r,path)); assert(!fm_link_read(&fake_vfs,path,decoded)); assert(!strcmp(decoded->target,r->target));
    assert(!fm_shortcut(m,r,path) && strstr(path,"(2).lnk"));
    strcpy(r->label,"Ciuki: a/b"); assert(!fm_shortcut(m,r,path)); assert(strstr(path,"Ciuki_ a_b.lnk"));
    char *paths[]={"/work/a.txt","/work/b.txt"}; assert(!fm_link_selection(m,paths,2));
    char manifest[FM_PATH]; char **selected=NULL; unsigned count=0;
    assert(!fm_shell_selection_write(&fake_vfs,paths,2,manifest));
    assert(!fm_shell_selection_read(&fake_vfs,manifest,&selected,&count) && count==2);
    assert(!strcmp(selected[0],paths[0]) && !strcmp(selected[1],paths[1])); for (unsigned i=0;i<count;i++) free(selected[i]); free(selected);
    assert(!fake_vfs.unlink(NULL,manifest));
    assert(!fm_bitmap(m,"white.bmp")); int bmp=fake_lookup("/work/white.bmp"); assert(bmp>=0 && fake_nodes[bmp].meta.size==58 && fake_nodes[bmp].data[54]==255);
    uint8_t bytes[512]={0}; static const uint8_t clsid[]={1,0x14,2,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};
    desk_link_put32(bytes,76); memcpy(bytes+4,clsid,16); desk_link_put32(bytes+20,2); desk_link_put32(bytes+60,1);
    uint8_t *info=bytes+76; desk_link_put32(info,60); desk_link_put32(info+4,28); desk_link_put32(info+8,1); desk_link_put32(info+16,28); desk_link_put32(info+24,52);
    strcpy((char *)info+28,"C:\\work\\a.txt"); strcpy((char *)info+52,"a.txt");
    assert(!fm_link_decode(bytes,136,"/work/win.lnk",decoded)); assert(!strcmp(decoded->target,"C:\\work\\a.txt"));
    for(unsigned n=0;n<76;n++) assert(fm_link_decode(bytes,n,"/work/win.lnk",decoded)<0);
    desk_link_put32(info,0xffffffffu); assert(fm_link_decode(bytes,136,"/work/win.lnk",decoded)<0);
    memset(bytes+76,0,sizeof(bytes)-76); desk_link_put32(bytes+20,8|128); bytes[76]=5;
    const char *relative="a.txt"; for(unsigned i=0;i<5;i++) bytes[78+i*2]=(uint8_t)relative[i];
    assert(!fm_link_decode(bytes,88,"/work/win.lnk",decoded)); assert(!strcmp(decoded->target,"/work/a.txt"));
    bytes[78]=0; bytes[79]=0xd8; assert(fm_link_decode(bytes,88,"/work/win.lnk",decoded)<0);
    /* Cycle depth and unsupported shell namespace links are ordinary errors. */
    strcpy(r->target,"/work/cycle.lnk"); uint8_t *native=malloc(DESK_LINK_BYTES); assert(native); unsigned n=desk_link_encode(r,native,DESK_LINK_BYTES);
    assert(!fm_write_new(&fake_vfs,r->target,native,n)); assert(fm_launch_resolve(&fake_vfs,r->target,NULL,decoded)==-EINVAL); free(native);
    fm_destroy(m); free(m); free(r); free(decoded); fake_assert_clean();
    puts("PASS G8 shortcuts: CIUKLNK3 round trips, unique names, selection, BMP, Windows LinkInfo/Unicode relative links, malformed data and cycles");
}
static int recovery_cancel(void *arg) { return *(int *)arg; }
static unsigned repair_questions;
static int repair_choice=1,repair_edit;
static int repair_accept(void *ctx,const char *source,const char *target)
{
    (void)ctx;repair_questions++;
    assert(!strcmp(source,"/work/Game.lnk") && !strcmp(target,"/work/RENAMED.EXE"));
    if(repair_edit)fake_nodes[fake_lookup(source)].data[12]++;
    return repair_choice;
}
static int repair_cross(void *ctx,const char *source,const char *target)
{ (void)ctx;repair_questions++;assert(!strcmp(source,"/work/Game.lnk") && !strcmp(target,"/mnt/d/GAME.EXE"));return 1; }
static int repair_rename_fail(void *ctx,const char *a,const char *b)
{ (void)ctx;(void)a;(void)b;return -EIO; }
static int repair_sync_fail(void *ctx,int fd)
{ (void)ctx;(void)fd;return -EIO; }
struct repair_emit { fm_emit emit;void *ctx; };
static int repair_emit_no_device(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct repair_emit *out=ctx;struct fm_meta copied=*meta;copied.dev=0;
    return out->emit(name,&copied,out->ctx);
}
static int repair_list_no_device(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    struct repair_emit out={emit,arg};
    return fake_vfs.list(ctx,path,flags,repair_emit_no_device,&out);
}
static void recovery_persistence_tests(void)
{
    baseline();fake_file("/work/GAME.EXE",23,11);
    struct desk_launch_record original={.label="Game",.target="/work/GAME.EXE",.arguments="/keep \"two words\"",.directory="D:\\DATA",.icon="/work/game.ico",.icon_index=3,.hotkey=0x641,.show=7};
    fm_link_identity(&fake_vfs,&original);
    original.target_ino=0; /* exercise heuristic confirmation below */
    uint8_t bytes[DESK_LINK_BYTES];unsigned n=desk_link_encode(&original,bytes,sizeof(bytes));assert(n);
    assert(!fm_write_new(&fake_vfs,"/work/Game.lnk",bytes,n));
    assert(!fake_vfs.rename(NULL,original.target,"/work/RENAMED.EXE"));
    struct desk_launch_record r=original,readback;
    struct fm_link_resolution result={0};
    assert(fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result)==-EAGAIN && result.result==FM_LINK_REPAIRED);
    assert(!memcmp(&r,&original,sizeof(r)));
    result.accept=repair_accept;repair_choice=0;
    assert(fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result)==-ECANCELED && result.result==FM_LINK_CANCELLED);
    assert(!fm_link_read(&fake_vfs,"/work/Game.lnk",&readback) && !memcmp(&readback,&original,sizeof(readback)));
    int cancel=1;result.cancelled=recovery_cancel;result.ctx=&cancel;
    unsigned asked=repair_questions;
    assert(fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result)==-ECANCELED && repair_questions==asked);
    result.cancelled=NULL;result.ctx=NULL;repair_choice=1;
    struct fm_vfs failing=fake_vfs;failing.rename=repair_rename_fail;
    assert(fm_link_repair(&failing,"/work/Game.lnk",&r,&result)==-EIO);
    failing=fake_vfs;failing.sync=repair_sync_fail;
    assert(fm_link_repair(&failing,"/work/Game.lnk",&r,&result)==-EIO);
    strcpy(fake_readonly,"/work");
    assert(fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result)==-EROFS);fake_readonly[0]=0;
    assert(!fm_link_read(&fake_vfs,"/work/Game.lnk",&readback) && !memcmp(&readback,&original,sizeof(readback)));
    repair_edit=1;assert(fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result)==-EBUSY);
    repair_edit=0;fake_nodes[fake_lookup("/work/Game.lnk")].data[12]--;
    fake_file("/work/GAME.EXE",23,11);fake_nodes[fake_lookup("/work/GAME.EXE")].meta.modified=original.target_modified;
    /* Target exists: no search or write. Then duplicate candidates: no UI/write. */
    assert(!fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result) && result.result==FM_LINK_UNCHANGED);
    assert(!fake_vfs.rename(NULL,"/work/GAME.EXE","/dest/GAME.EXE"));asked=repair_questions;
    assert(fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result)==-EEXIST && result.result==FM_LINK_AMBIGUOUS && repair_questions==asked);
    assert(!fake_vfs.unlink(NULL,"/dest/GAME.EXE"));
    /* Exercise the full resolver with native-style readdir metadata (no
     * device field), not just the search helper. */
    struct fm_vfs native_metadata=fake_vfs;native_metadata.list=repair_list_no_device;
    assert(!fm_launch_resolve_ex(&native_metadata,"/work/Game.lnk",NULL,&r,&result) && result.result==FM_LINK_REPAIRED);
    assert(!strcmp(r.target,"/work/RENAMED.EXE") && !strcmp(r.arguments,original.arguments) && r.show==original.show);
    assert(!fm_link_read(&fake_vfs,"/work/Game.lnk",&readback) && !strcmp(r.target,readback.target));
    memcpy(readback.target,original.target,sizeof(readback.target));
    readback.target_ino=original.target_ino; /* successful repair refreshes the previously unavailable inode */
    assert(!memcmp(&readback,&original,sizeof(original)));
    for(int k=0;k<FAKE_NODES;k++)if(fake_nodes[k].live)assert(!strstr(fake_nodes[k].path,".tmp"));
    /* Windows 98 heuristics can find a target moved to another volume. */
    if(fake_lookup("/mnt")<0)assert(fake_create("/mnt",FM_DIR)>=0);
    if(fake_lookup("/mnt/d")<0)assert(fake_create("/mnt/d",FM_DIR)>=0);
    fake_file("/mnt/d/GAME.EXE",31,11);assert(!fake_vfs.unlink(NULL,"/work/RENAMED.EXE"));
    fake_nodes[fake_lookup("/mnt/d/GAME.EXE")].meta.modified=original.target_modified;
    assert(!fake_vfs.unlink(NULL,"/work/Game.lnk"));
    assert(!fm_write_new(&fake_vfs,"/work/Game.lnk",bytes,n));
    r=original;asked=repair_questions;result.accept=NULL;
    assert(fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result)==-EAGAIN && !result.automatic && repair_questions==asked);
    result.accept=repair_cross;repair_choice=1;
    assert(!fm_link_repair(&fake_vfs,"/work/Game.lnk",&r,&result) && repair_questions==asked+1);
    assert(!fm_link_read(&fake_vfs,"/work/Game.lnk",&readback) && !strcmp(readback.target,"/mnt/d/GAME.EXE"));
    assert(readback.target_dev==fake_volume(readback.target) && readback.target_dev!=original.target_dev && readback.target_size==31);
    assert(!strcmp(readback.arguments,original.arguments) && !strcmp(readback.directory,original.directory) && readback.hotkey==original.hotkey);
    fake_assert_clean();puts("PASS fx-bc Windows 98 cross-volume heuristic repair: confirmation, refreshed device identity, persisted launch fields, guarded publication");
}
static void nested_recovery_tests(void)
{
    baseline();fake_file("/work/GAME.EXE",23,11);
    struct desk_launch_record inner={.label="Game",.target="/work/GAME.EXE",.directory="D:\\DATA",.show=7};
    struct desk_launch_record outer={.label="Outer",.target="/work/Game.lnk",.arguments="/keep \"two words\"",.directory="C:\\OTHER",.show=1};
    fm_link_identity(&fake_vfs,&inner);
    inner.target_ino=0; /* heuristic repair still asks; exact identity is automatic */
    uint8_t bytes[DESK_LINK_BYTES];unsigned n=desk_link_encode(&inner,bytes,sizeof(bytes));assert(n);
    assert(!fm_write_new(&fake_vfs,"/work/Game.lnk",bytes,n));
    n=desk_link_encode(&outer,bytes,sizeof(bytes));assert(n);
    assert(!fm_write_new(&fake_vfs,"/work/Outer.lnk",bytes,n));
    assert(!fake_vfs.rename(NULL,inner.target,"/work/RENAMED.EXE"));
    int cancel=1;struct fm_link_resolution resolution={.cancelled=recovery_cancel,.accept=repair_accept,.ctx=&cancel};
    struct desk_launch_record r=outer,readback;unsigned asked=repair_questions;
    assert(fm_launch_record_resolve_ex(&fake_vfs,&r,&resolution)==-ECANCELED && repair_questions==asked);
    cancel=0;repair_choice=0;r=outer;
    assert(fm_launch_record_resolve_ex(&fake_vfs,&r,&resolution)==-ECANCELED && repair_questions==asked+1);
    assert(!memcmp(&r,&outer,sizeof(r)));
    assert(!fm_link_read(&fake_vfs,"/work/Game.lnk",&readback) && !memcmp(&readback,&inner,sizeof(inner)));
    repair_choice=1;r=outer;
    assert(!fm_launch_record_resolve_ex(&fake_vfs,&r,&resolution) && resolution.result==FM_LINK_REPAIRED);
    assert(!strcmp(r.target,"/work/RENAMED.EXE") && !strcmp(r.arguments,outer.arguments) && !strcmp(r.directory,"/mnt/d/DATA") && r.show==7);
    assert(!fm_link_read(&fake_vfs,"/work/Game.lnk",&readback) && !strcmp(readback.target,r.target));
    assert(!fm_launch_resolve_ex(&fake_vfs,"/work/Outer.lnk",NULL,&r,&resolution) && !strcmp(r.target,readback.target));
    /* The same worker resolver refuses chains which loop back to A. */
    strcpy(inner.target,"/work/Outer.lnk");inner.target_type=0;
    n=desk_link_encode(&inner,bytes,sizeof(bytes));assert(n);
    assert(!fake_vfs.unlink(NULL,"/work/Game.lnk") && !fm_write_new(&fake_vfs,"/work/Game.lnk",bytes,n));
    outer.arguments[0]=0;n=desk_link_encode(&outer,bytes,sizeof(bytes));assert(n);
    assert(!fake_vfs.unlink(NULL,"/work/Outer.lnk") && !fm_write_new(&fake_vfs,"/work/Outer.lnk",bytes,n));
    r=outer;assert(fm_launch_record_resolve_ex(&fake_vfs,&r,&resolution)==-EINVAL);
    fake_assert_clean();
    puts("PASS nested shortcut worker resolver: A -> B -> moved program, cancellation/refusal/accepted persisted repair, arguments/cwd and cycles");
}
static int recovery_entry_budget_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    if(!strcmp(path,"/mnt/d")) {
        struct fm_meta m={.type=FM_DIR};
        for(unsigned k=0;k<1940;k++){int e=emit(".",&m,arg);if(e)return e;}
    }
    return fake_vfs.list(ctx,path,flags,emit,arg);
}
static void recovery_volume_budget_tests(void)
{
    fake_reset();
    assert(fake_create("/bulk",FM_DIR)>=0);
    for(unsigned k=0;k<128;k++){char p[64];snprintf(p,sizeof(p),"/bulk/dir%u",k);assert(fake_create(p,FM_DIR)>=0);}
    assert(fake_create("/mnt",FM_DIR)>=0 && fake_create("/mnt/d",FM_DIR)>=0);
    fake_file("/mnt/d/old.exe",23,11);
    struct desk_launch_record saved={.label="Game",.target="/mnt/d/old.exe",.arguments="/keep",.show=7};
    fm_link_identity(&fake_vfs,&saved);
    assert(!fake_vfs.rename(NULL,saved.target,"/mnt/d/renamed.exe"));
    struct desk_launch_record candidate=saved;struct fm_link_resolution result={0};
    assert(!fm_link_recover(&fake_vfs,&candidate,&result));
    assert(result.automatic && !strcmp(candidate.target,"/mnt/d/renamed.exe"));
    assert(!strcmp(candidate.arguments,saved.arguments) && candidate.show==7);
    /* Exhausting the original volume must still fail closed. */
    strcpy(saved.target,"/bulk/missing.exe");
    assert(fm_link_recover(&fake_vfs,&saved,&result)==-EOVERFLOW && result.result==FM_LINK_LIMIT);
    fake_assert_clean();
    /* A completed miss on D: leaves a fresh budget for the other volumes. */
    fake_reset();assert(fake_create("/mnt",FM_DIR)>=0);
    assert(fake_create("/mnt/d",FM_DIR)>=0 && fake_create("/mnt/e",FM_DIR)>=0);
    for(unsigned k=0;k<135;k++){char p[64];snprintf(p,sizeof(p),"/mnt/%c/dir%u",k<100?'d':'e',k);assert(fake_create(p,FM_DIR)>=0);}
    fake_file("/mnt/d/old.exe",23,11);
    strcpy(saved.target,"/mnt/d/old.exe");fm_link_identity(&fake_vfs,&saved);
    assert(!fake_vfs.unlink(NULL,saved.target));fake_file("/mnt/e/old.exe",23,11);
    candidate=saved;
    assert(!fm_link_recover(&fake_vfs,&candidate,&result));
    assert(!result.automatic && !strcmp(candidate.target,"/mnt/e/old.exe"));
    candidate=saved;struct fm_vfs fs=fake_vfs;fs.list=recovery_entry_budget_list;
    assert(!fm_link_recover(&fs,&candidate,&result) && result.visited>2048);
    assert(!strcmp(candidate.target,"/mnt/e/old.exe"));
    fake_assert_clean();puts("PASS fx-bc original-volume priority and independent cross-volume directory budgets; original exhaustion fails closed");
}
static void recovery_tests(void)
{
    recovery_volume_budget_tests();
    recovery_persistence_tests();
    nested_recovery_tests();
    baseline();fake_file("/work/auto.exe",23,11);
    struct desk_launch_record automatic={.label="Auto",.target="/work/auto.exe",.arguments="/keep",.show=7};
    fm_link_identity(&fake_vfs,&automatic);
    uint8_t encoded[DESK_LINK_BYTES];unsigned encoded_n=desk_link_encode(&automatic,encoded,sizeof(encoded));assert(encoded_n);
    assert(!fm_write_new(&fake_vfs,"/work/Auto.lnk",encoded,encoded_n));
    assert(!fake_vfs.rename(NULL,automatic.target,"/dest/renamed.exe"));
    /* A weaker same-name lookalike must not hide the original inode. */
    fake_file("/dest/auto.exe",23,11);
    fake_nodes[fake_lookup("/dest/auto.exe")].meta.modified=automatic.target_modified;
    unsigned questions=repair_questions;
    struct fm_link_resolution auto_result={0};
    assert(!fm_link_repair(&fake_vfs,"/work/Auto.lnk",&automatic,&auto_result));
    assert(auto_result.automatic && auto_result.result==FM_LINK_REPAIRED && repair_questions==questions);
    struct desk_launch_record saved;
    assert(!fm_link_read(&fake_vfs,"/work/Auto.lnk",&saved) && !strcmp(saved.target,"/dest/renamed.exe"));
    assert(!strcmp(saved.arguments,"/keep") && saved.show==7);
    fake_assert_clean();puts("PASS fx-bc automatic unique inode repair persists, outranks lookalikes, preserves launch fields, no prompt");
    baseline();fake_file("/work/GAME.EXE",23,11);
    struct desk_launch_record r={.label="Game",.target="/work/GAME.EXE",.arguments="/keep \"two words\"",.directory="D:\\DATA",.show=7};
    fm_link_identity(&fake_vfs,&r);assert(r.target_type);
    uint8_t bytes[DESK_LINK_BYTES];unsigned n=desk_link_encode(&r,bytes,sizeof(bytes));
    struct desk_launch_record loaded;assert(n && !memcmp(bytes,"CIUKLNK4",8) && desk_link_decode(bytes,n,&loaded));
    assert(loaded.target_size==r.target_size && loaded.target_ino==r.target_ino);
    struct desk_launch_record nested={.label="Nested",.target="/work/GAME.EXE",.show=1};
    assert(desk_link_inherit(&r,&nested) && !strcmp(nested.arguments,r.arguments) && !strcmp(nested.directory,r.directory));
    assert(!desk_link_inherit(&r,&nested));
    struct fm_link_resolution result={0};assert(!fm_link_recover(&fake_vfs,&loaded,&result) && result.result==FM_LINK_UNCHANGED);
    assert(!fake_vfs.rename(NULL,"/work/GAME.EXE","/dest/RENAMED.EXE"));
    assert(!fm_link_recover(&fake_vfs,&loaded,&result) && result.result==FM_LINK_REPAIRED);
    assert(!strcmp(loaded.target,"/dest/RENAMED.EXE") && !strcmp(loaded.arguments,r.arguments) && !strcmp(loaded.directory,r.directory) && loaded.show==7);
    /* Rename without a surviving FAT inode is still recoverable near the
     * original directory, by saved size/time and the executable suffix. */
    loaded=r;assert(!fake_vfs.rename(NULL,"/dest/RENAMED.EXE","/work/NEW.EXE"));
    fake_nodes[fake_lookup("/work/NEW.EXE")].meta.ino++;
    assert(!fm_link_recover(&fake_vfs,&loaded,&result) && result.result==FM_LINK_REPAIRED);
    loaded=r;fake_file("/dest/GAME.EXE",23,11);fake_nodes[fake_lookup("/dest/GAME.EXE")].meta.modified=r.target_modified;
    assert(fm_link_recover(&fake_vfs,&loaded,&result)==-EEXIST && result.result==FM_LINK_AMBIGUOUS && !strcmp(loaded.target,r.target));
    int cancel=1;result=(struct fm_link_resolution){.cancelled=recovery_cancel,.ctx=&cancel};
    assert(fm_link_recover(&fake_vfs,&loaded,&result)==-ECANCELED && result.result==FM_LINK_CANCELLED);
    result=(struct fm_link_resolution){0};assert(!fake_vfs.unlink(NULL,"/dest/GAME.EXE") && !fake_vfs.unlink(NULL,"/work/NEW.EXE"));
    assert(fm_link_recover(&fake_vfs,&loaded,&result)==-ENOENT && result.result==FM_LINK_MISSING);
    fake_reset();
    for(unsigned k=0;k<129;k++){char path[64];snprintf(path,sizeof(path),"/dir%u",k);assert(fake_create(path,FM_DIR)>=0);}
    assert(fm_link_recover(&fake_vfs,&loaded,&result)==-EOVERFLOW && result.result==FM_LINK_LIMIT);
    fake_assert_clean();puts("PASS fx-os-session local shortcut identity/name repair, codec, ambiguity, missing target, cancellation and preserved launch fields");
}
static __attribute__((noinline)) void run_history_tests(void)
{
    struct desk_run_history *h=calloc(1,sizeof(*h)),*loaded=calloc(1,sizeof(*loaded)); assert(h && loaded);
    assert(!desk_run_history_load(h) && !h->order[0]);
    for (unsigned i=0;i<29;i++) { char command[32]; snprintf(command,sizeof(command),"command%u",i); assert(!desk_run_history_add(h,command)); }
    assert(strlen(h->order)==26 && !strcmp(h->commands[(unsigned)(h->order[0]-'a')],"command28"));
    assert(!strcmp(h->commands[(unsigned)(h->order[25]-'a')],"command3"));
    assert(!desk_run_history_add(h,"COMMAND10") && strlen(h->order)==26);
    assert(!strcmp(h->commands[(unsigned)(h->order[0]-'a')],"COMMAND10"));
    assert(!desk_run_history_load(loaded) && !memcmp(h,loaded,sizeof(*h)));
    char slot[2]={h->order[0],0},value[1100];
    assert(!fm_registry_root_get(W32R_HKCU,DESK_RUN_KEY,slot,value,sizeof(value)) && !strcmp(value,"COMMAND10\\1"));
    assert(fm_registry_get(DESK_RUN_KEY,"MRUList",value,sizeof(value))==-ENOENT); /* HKCU, never HKCR */
    assert(!desk_run_history_add(h,"/work/ciuki-\xc3\xa8.txt"));
    assert(!desk_run_history_load(loaded) && !memcmp(h,loaded,sizeof(*h)));
    char large[DESK_RUN_MAX+1]; memset(large,'x',sizeof(large)-1); large[sizeof(large)-1]=0;
    assert(desk_run_history_add(h,large)==-E2BIG);
    uint32_t (*transport)(const void *,uint32_t,void *,uint32_t,uint32_t *)=fm_registry_exchange;
    fm_registry_exchange=NULL; assert(desk_run_history_add(h,"failed-save")==-ENOSYS);
    fm_registry_exchange=transport; assert(!desk_run_history_load(loaded) && !memcmp(h,loaded,sizeof(*h)));
    /* Bad index bytes, duplicate indexes and malformed slot values are ignored. */
    assert(!fm_registry_root_set(W32R_HKCU,DESK_RUN_KEY,"MRUList","aab!z"));
    assert(!fm_registry_root_set(W32R_HKCU,DESK_RUN_KEY,"a","/work/bad"));
    assert(!fm_registry_root_set(W32R_HKCU,DESK_RUN_KEY,"b","/work/ciuki\\1"));
    assert(!fm_registry_root_set(W32R_HKCU,DESK_RUN_KEY,"z","\\1"));
    assert(!desk_run_history_load(loaded) && !strcmp(loaded->order,"b"));
    assert(!registry.handles); free(loaded); free(h);
    puts("PASS G9 RunMRU: 26 entries, oldest eviction, case-insensitive promotion, HKCU UTF-16 persistence, malformed data and save failure");
}
static const char *run_env(void *ctx,const char *name)
{
    (void)ctx;
    if (!strcasecmp(name,"PATH")) return "C:\\work;C:\\dest";
    if (!strcasecmp(name,"windir")) return "C:\\work";
    if (!strcasecmp(name,"CIUKI")) return "a b";
    return NULL;
}
static __attribute__((noinline)) void run_resolver_tests(void)
{
    baseline(); struct desk_launch_record *r=calloc(1,sizeof(*r)); assert(r);
    char out[DESK_RUN_MAX];
    assert(!desk_run_expand("%wInDiR%/x %CIUKI% %missing% %",out,sizeof(out),run_env,NULL));
    assert(!strcmp(out,"C:\\work/x a b %missing% %"));
    assert(desk_run_expand("%CIUKI%",out,3,run_env,NULL)==-E2BIG);
    fake_file("/work/game.exe",4,0); fake_file("/work/game.com",4,0); fake_file("/work/game.bat",4,0);
    fake_file("/work/with space.com",4,0); fake_create("/work/folder",FM_DIR);
    int node=fake_file("/work/native",4,0); memcpy(fake_nodes[node].data,"\177ELF",4);
    const char *commands[]={"C:\\work\\game.exe /x \"a b\"", "C:\\work\\game.com", "C:\\work\\game.bat", "/work/native", "game /x", "\"%WiNdIr%/with space.com\" \"%CIUKI%\"", "/work/with space.com", "C:\\work\\folder", "https://example.com/ciuki?q=1%20woof", "C:\\work\\a.txt"};
    const char *targets[]={"/work/game.exe","/work/game.com","/work/game.bat","/work/native","/work/game.exe","/work/with space.com","/work/with space.com","/Programs/files","/Programs/netsurf","/Programs/ciuknote"};
    for (unsigned i=0;i<sizeof(commands)/sizeof(*commands);i++) {
        int e=desk_run_resolve(&fake_vfs,commands[i],run_env,NULL,r);
        if (e) fprintf(stderr,"Run resolve failed: %s: %d\n",commands[i],e);
        assert(!e && !strcmp(r->target,targets[i]));
        if (i==0) assert(!strcmp(r->arguments,"/x \"a b\""));
        if (i==5) assert(!strcmp(r->arguments,"\"a b\""));
    }
    assert(!desk_run_resolve(&fake_vfs,"  C:\\work\\game  ",run_env,NULL,r) && !strcmp(r->target,"/work/game.exe"));
    assert(!desk_run_resolve(&fake_vfs,"HTTPS://example.com/ciuki",run_env,NULL,r) && !strcmp(r->target,"/Programs/netsurf"));
    /* fx-stockapps: Run finds the Windows-path launcher without an explicit
     * suffix and preserves the document argument for its CreateProcess. */
    assert(fake_create("/WINDOWS",FM_DIR)>=0);
    int note=fake_file("/WINDOWS/notepad.exe",4,0);memcpy(fake_nodes[note].data,"MZ\0\0",4);
    int write=fake_file("/WINDOWS/write.exe",4,0);memcpy(fake_nodes[write].data,"MZ\0\0",4);
    assert(!desk_run_resolve(&fake_vfs,"notepad readme.txt",run_env,NULL,r));
    assert(!strcmp(r->target,"/WINDOWS/notepad.exe") && !strcmp(r->arguments,"readme.txt"));
    struct desk_launch_record readme={.show=1};
    strcpy(readme.label,"Read Me");strcpy(readme.target,"C:\\WINDOWS\\write.exe");
    strcpy(readme.arguments,"\"c:\\Team17\\Worms Armageddon\\readme.rtf\"");
    int shortcut=fake_file("/work/Read Me.lnk",DESK_LINK_BYTES,0);
    fake_nodes[shortcut].meta.size=desk_link_encode(&readme,fake_nodes[shortcut].data,FAKE_DATA);
    assert(fake_nodes[shortcut].meta.size);
    assert(!desk_run_resolve(&fake_vfs,"\"C:\\work\\Read Me.lnk\"",run_env,NULL,r));
    assert(!strcmp(r->target,"/WINDOWS/write.exe") && !strcmp(r->arguments,readme.arguments));
    puts("PASS fx-stockapps Run notepad readme.txt and Worms CIUKLNK3 Read Me launch resolution");
    assert(desk_run_resolve(&fake_vfs,"missing",run_env,NULL,r)==-ENOENT);
    assert(desk_run_resolve(&fake_vfs,"%unknown%/missing",run_env,NULL,r)==-ENOENT);
    assert(desk_run_resolve(&fake_vfs,"\"unfinished",run_env,NULL,r)==-EINVAL);
    assert(desk_run_resolve(&fake_vfs,"game \"unfinished",run_env,NULL,r)==-EINVAL);
    assert(desk_run_resolve(&fake_vfs,"\"\"",run_env,NULL,r)==-EINVAL);
    char over[DESK_RUN_MAX+1]; memset(over,'x',sizeof(over)-1); over[sizeof(over)-1]=0;
    assert(desk_run_resolve(&fake_vfs,over,run_env,NULL,r)==-E2BIG);
    free(r); fake_assert_clean(); puts("PASS G9 Run resolution: paths/spaces/quotes, documents/folders/URLs, DOS/Win32/native, PATH/suffixes, environment and errors");
}
/* fx-openwith: the command line a registered verb gives a program. Windows 98's shell expands %1/%L/%0 to the
 * document's full Win32 path (Resource Kit ch. 31; KB Q142275; Wine 10.0 shlexec.c SHELL_ArgifyW); owner session
 * 2026-11-28: WinRAR printed " Games/DUKE2/Duke_Nukem_II_(DOS).zip  opzione sconosciuta" for a POSIX path. */
static void write_program(const char *directory,const char *name,const unsigned char *bytes,size_t n,char out[300])
{
    snprintf(out,300,"%s/%s",directory,name); FILE *f=fopen(out,"wb"); assert(f && fwrite(bytes,1,n,f)==n && !fclose(f));
}
/* FAT metadata model: the alias the volume keeps for a name (never ~1 invented by the launcher). A name that is
 * already 8.3 and made of letters, digits and '_' is its own alias, upper-cased; any other name becomes its first six
 * letters/digits, "~1" and the first three characters of the extension. short_names=0: a volume without aliases. */
static int short_names=1;
static void fake_alias(const char *name,char out[13])
{
    const char *dot=strrchr(name,'.'); size_t length=dot && dot!=name ? (size_t)(dot-name) : strlen(name);
    char base[64],ext[4]; unsigned b=0,e=0;
    for (size_t i=0;i<length && b<63;i++) if (isalnum((unsigned char)name[i]) || name[i]=='_') base[b++]=(char)toupper((unsigned char)name[i]);
    if (dot && dot!=name) for (const char *q=dot+1;*q && e<3;q++) if (isalnum((unsigned char)*q)) ext[e++]=(char)toupper((unsigned char)*q);
    int plain=b==length && b<=8 && (!dot || (strlen(dot+1)==e && e<=3));
    if (!plain) { if (b>6) b=6; memcpy(base+b,"~1",2); b+=2; }
    base[b]=0; ext[e]=0; snprintf(out,13,"%s%s%s",base,e ? "." : "",ext);
}
int ciuki_file_info_get(const char *path,struct ciuki_file_info *out)
{
    if (!short_names || !strncmp(path,"//",2)) { errno=ENOENT; return -1; }
    memset(out,0,sizeof(*out)); out->mask=CIUKI_FILE_INFO_SHORT_NAME;
    const char *leaf=strrchr(path,'/'); fake_alias(leaf ? leaf+1 : path,out->short_name); return 0;
}
/* The Windows short path of a Windows path as the model above keeps it. */
static void expect_short(const char *windows,char *out)
{
    size_t at=snprintf(out,300,"%.3s",windows); char name[260]; const char *p=windows+3;
    while (*p) {
        size_t n=strcspn(p,"\\"); memcpy(name,p,n); name[n]=0; char alias[13]; fake_alias(name,alias);
        if (at>3) out[at++]='\\'; at+=(size_t)snprintf(out+at,300-at,"%s",alias);
        p+=n; if (*p) p++;
    }
}
static const char *doc_of(const struct desk_launch_record *r,unsigned k) { return desk_launch_document(r,k); }   /* NULL past the last */
static __attribute__((noinline)) void open_with_tests(const char *directory)
{
    struct desk_launch_record *r=calloc(1,sizeof(*r)); assert(r);
    unsigned char pe[0x80]={0},mz[0x40]={0},ne[0x80]={0},ne95[0x80]={0},elf[16]={0x7f,'E','L','F'};
    pe[0]='M';pe[1]='Z';pe[60]=0x40;memcpy(pe+0x40,"PE\0\0",4);mz[0]='M';mz[1]='Z';
    ne[0]='M';ne[1]='Z';ne[60]=0x40;ne[0x40]='N';ne[0x41]='E';ne[0x40+0x36]=2;ne[0x40+0x3e]=0x0a;ne[0x40+0x3f]=0x03;   /* Windows 3.10 */
    memcpy(ne95,ne,sizeof(ne));ne95[0x40+0x3e]=0;ne95[0x40+0x3f]=4;                                                  /* marked Windows 4.0 */
    char win[300],dos[300],nat[300],w16[300],w95[300],command[700],expect[1100],shortp[300];
    write_program(directory,"archiver.exe",pe,sizeof(pe),win);write_program(directory,"dosedit.exe",mz,sizeof(mz),dos);
    write_program(directory,"nativeapp",elf,sizeof(elf),nat);write_program(directory,"old16.exe",ne,sizeof(ne),w16);
    write_program(directory,"new16.exe",ne95,sizeof(ne95),w95);
    assert(lp_target_kind(win)==LP_WIN32 && lp_target_kind(dos)==LP_DOS && lp_target_kind(nat)==LP_NATIVE);
    assert(lp_target_kind(w16)==LP_WIN16 && lp_target_kind(w95)==LP_WIN32);   /* Windows 95-compatible 16-bit programs get long names */
    assert(lp_target_kind("/System/Win32/sendmail.exe")==LP_NATIVE && lp_target_kind("/Programs/files")==LP_NATIVE);
    assert(lp_target_kind("C:\\Missing\\x.exe")==LP_WIN32 && lp_target_kind("/missing/x.com")==LP_DOS);
    const char *files[]={
        "/Games/DUKE2/Duke_Nukem_II_(DOS).zip",                                   /* the owner's boot-90 file */
        "/Games/Jeux d'\xc3\xa9t\xc3\xa9/Niveau 2 (caf\xc3\xa9)/tr\xc3\xa8s long dossier/Fichier \xc3\xa0 lire & plus.zip",
        "/mnt/d/Install Disk/setup (1).zip",
        "//server/share name/dir/f (2).zip",
        "/a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p/q/r/s/t/u/v/w/x/y/z/deep (0).zip"};
    const char *windows[]={
        "C:\\Games\\DUKE2\\Duke_Nukem_II_(DOS).zip",
        "C:\\Games\\Jeux d'\xc3\xa9t\xc3\xa9\\Niveau 2 (caf\xc3\xa9)\\tr\xc3\xa8s long dossier\\Fichier \xc3\xa0 lire & plus.zip",
        "D:\\Install Disk\\setup (1).zip",
        "\\\\server\\share name\\dir\\f (2).zip",
        "C:\\a\\b\\c\\d\\e\\f\\g\\h\\i\\j\\k\\l\\m\\n\\o\\p\\q\\r\\s\\t\\u\\v\\w\\x\\y\\z\\deep (0).zip"};
    for (unsigned i=0;i<sizeof(files)/sizeof(*files);i++) {
        int unc=windows[i][0]=='\\';
        /* the registered default: "<program>" "%1": a quoted %1 is the long name (KB Q142275) */
        snprintf(command,sizeof(command),"\"%s\" \"%%1\"",win);
        assert(!fm_command_record(command,files[i],r) && !strcmp(r->target,win));
        snprintf(expect,sizeof(expect),"\"%s\"",windows[i]); assert(!strcmp(r->arguments,expect));
        snprintf(command,sizeof(command),"\"%s\" %s",win,r->arguments);
        assert(ls_switches(command)==0);                    /* never a switch for a WinRAR-style parser */
        struct ls_line line; assert(ls_split(command,&line)==2 && !strcmp(line.argv[1],windows[i]));
        /* an unquoted %1 / %L / %0 is the short (8.3) path as Windows 98 passes it; a network name has no alias:
         * the long name, quoted so that it stays one argument */
        if (unc) strcpy(shortp,expect); else expect_short(windows[i],shortp);
        const char *forms[]={"%1","%L","%0"};
        for (unsigned f=0;f<3;f++) {
            snprintf(command,sizeof(command),"\"%s\" %s",win,forms[f]);
            assert(!fm_command_record(command,files[i],r) && !strcmp(r->arguments,shortp));
            assert(unc || (!strchr(r->arguments,' ') && !strchr(r->arguments,'(') && !strchr(r->arguments,'/')));
            snprintf(command,sizeof(command),"\"%s\" /v \"%s\" %%* %%2",win,forms[f]);
            assert(!fm_command_record(command,files[i],r));
            snprintf(command,sizeof(command),"/v \"%s\"  ",windows[i]); assert(!strcmp(r->arguments,command));   /* %* and %2 are empty */
        }
        /* a volume that keeps no aliases: the long path, quoted */
        short_names=0; snprintf(command,sizeof(command),"\"%s\" %%1",win);
        assert(!fm_command_record(command,files[i],r)); snprintf(expect,sizeof(expect),"\"%s\"",windows[i]); assert(!strcmp(r->arguments,expect));
        short_names=1;
        /* a Windows 16-bit program not marked Windows 95-compatible gets the short path even inside the template's quotes;
         * a marked one the long name */
        snprintf(command,sizeof(command),"\"%s\" \"%%1\"",w16);
        assert(!fm_command_record(command,files[i],r));
        if (unc) snprintf(expect,sizeof(expect),"\"%s\"",windows[i]); else snprintf(expect,sizeof(expect),"\"%s\"",shortp);   /* the template's quotes stay */
        assert(!strcmp(r->arguments,expect));
        snprintf(command,sizeof(command),"\"%s\" \"%%1\"",w95);
        assert(!fm_command_record(command,files[i],r)); snprintf(expect,sizeof(expect),"\"%s\"",windows[i]); assert(!strcmp(r->arguments,expect));
        /* the same document for a native program, and a bundled /System/Win32 helper */
        snprintf(command,sizeof(command),"\"%s\" \"%%1\"",nat);
        assert(!fm_command_record(command,files[i],r)); snprintf(expect,sizeof(expect),"\"%s\"",files[i]); assert(!strcmp(r->arguments,expect));
        assert(!fm_command_record("\"/System/Win32/sendmail.exe\" \"%1\"",files[i],r));
        snprintf(expect,sizeof(expect),"\"%s\"",files[i]); assert(!strcmp(r->arguments,expect));
        /* an MS-DOS program: the document is a structured field of the record, never text in the arguments; the
         * text around %1 is the template's own and the offset says where the document goes */
        snprintf(command,sizeof(command),"\"%s\" /f %%1 /x \"%%L\"",dos);
        if (files[i][0]=='/' && files[i][1]!='/') {
            assert(!fm_command_record(command,files[i],r) && !strcmp(r->arguments,"/f  /x \"\""));
            assert(r->document_count==2 && !strcmp(doc_of(r,0),files[i]) && !strcmp(doc_of(r,1),files[i]));
            assert(r->document_at[0]==3 && r->document_at[1]==8 && !doc_of(r,2));
            assert(desk_launch_valid(r));
            uint8_t bytes[DESK_LINK_BYTES]; unsigned n=desk_link_encode_handoff(r,bytes,sizeof(bytes)); assert(n);
            struct desk_launch_record *back=calloc(1,sizeof(*back)); assert(back && desk_link_decode_handoff(bytes,n,back) && !memcmp(back,r,sizeof(*r)) && !desk_link_decode(bytes,n,back));
            free(back);
        }
    }
    /* bare names: the short path has no blanks; a drive path in Windows spelling stays Windows */
    snprintf(command,sizeof(command),"\"%s\" %%1",win);
    assert(!fm_command_record(command,"/Games/a.zip",r) && !strcmp(r->arguments,"C:\\GAMES\\A.ZIP"));
    assert(!fm_command_record(command,"D:/x/y.zip",r) && !strcmp(r->arguments,"D:\\X\\Y.ZIP"));
    /* a URL or a virtual folder is not a file name; it is passed as given */
    snprintf(command,sizeof(command),"\"%s\" \"%%1\"",win);
    assert(!fm_command_record(command,"https://ciuki.example/a b?c=1&d=2",r) && !strcmp(r->arguments,"\"https://ciuki.example/a b?c=1&d=2\""));
    /* a name holding a quote cannot be quoted: refused, never truncated */
    assert(fm_command_record(command,"/work/a\"b.zip",r)==-EINVAL);
    /* %2..%9 without further parameters are empty, a stray %q is refused */
    snprintf(command,sizeof(command),"\"%s\" %%2%%9 \"%%1\"",win);
    assert(!fm_command_record(command,"/work/a.zip",r) && !strcmp(r->arguments," \"C:\\work\\a.zip\""));
    snprintf(command,sizeof(command),"\"%s\" %%q",win); assert(fm_command_record(command,"/work/a.zip",r)==-EINVAL);
    /* nothing a user types is a document: an argument text that looks like the old marker is just text, and the
     * DOS command tail of a record without documents is the text unchanged */
    snprintf(command,sizeof(command),"\"%s\" /m \"%%[/etc/passwd%%]\"",dos);
    assert(fm_command_record(command,"/work/a.zip",r)==-EINVAL);           /* a literal % in a template is refused as before */
    memset(r,0,sizeof(*r)); r->show=1; strcpy(r->label,"x"); strcpy(r->target,"/Games/x.com"); strcpy(r->arguments,"%[/etc/passwd%]");
    assert(desk_launch_valid(r) && !r->document_count);
    /* Open With / drop: one quoted Win32 path per file for a Win32 program; a root keeps its closing quote */
    memset(r,0,sizeof(*r)); r->show=1; strcpy(r->label,"x"); strcpy(r->target,"/Games/x.exe");
    assert(!lp_append_document(r,LP_WIN32,"/Games/a (1).zip") && !lp_append_document(r,LP_WIN32,"/mnt/d/") && !lp_append_document(r,LP_WIN32,"/"));
    assert(!strcmp(r->arguments,"\"C:\\Games\\a (1).zip\" \"D:\\\\\" \"C:\\\\\"") && !r->document_count);
    struct ls_line line; assert(ls_split("\"x.exe\" \"C:\\Games\\a (1).zip\" \"D:\\\\\" \"C:\\\\\"",&line)==4 && !strcmp(line.argv[2],"D:\\") && !strcmp(line.argv[3],"C:\\"));
    memset(r->arguments,0,sizeof(r->arguments)); assert(!lp_append_document(r,LP_NATIVE,"/Games/a (1).zip") && !strcmp(r->arguments,"\"/Games/a (1).zip\""));
    /* a Win16 program: the short path, one argument */
    memset(r->arguments,0,sizeof(r->arguments)); assert(!lp_append_document(r,LP_WIN16,"/Games/a (1).zip") && !strcmp(r->arguments,"C:\\GAMES\\A1~1.ZIP"));
    /* an MS-DOS program: documents, separated by blanks, each at its own offset */
    memset(r,0,sizeof(*r)); r->show=1; strcpy(r->label,"x"); strcpy(r->target,"/Games/x.com"); strcpy(r->arguments,"/s");
    assert(!lp_append_document(r,LP_DOS,"/Games/a.zip") && !lp_append_document(r,LP_DOS,"D:/b c/d.zip"));
    assert(!strcmp(r->arguments,"/s  ") && r->document_count==2 && !strcmp(doc_of(r,0),"/Games/a.zip") && !strcmp(doc_of(r,1),"/mnt/d/b c/d.zip"));
    assert(r->document_at[0]==3 && r->document_at[1]==4 && desk_launch_valid(r));
    assert(lp_append_document(r,LP_WIN32,"/a\"b")==-EINVAL);
    for (unsigned i=r->document_count;i<DESK_LAUNCH_DOCS;i++) assert(!lp_append_document(r,LP_DOS,"/Games/more.zip"));
    assert(lp_append_document(r,LP_DOS,"/Games/one more.zip")==-E2BIG);
    /* the document field is validated: offsets inside the arguments and never decreasing, absolute paths, zeros elsewhere */
    struct desk_launch_record *bad=calloc(1,sizeof(*bad)); assert(bad);
    *bad=*r; bad->document_at[0]=999; assert(!desk_launch_valid(bad));
    *bad=*r; bad->document_at[1]=bad->document_at[0]-1; assert(!desk_launch_valid(bad));
    *bad=*r; bad->documents[0]='x'; assert(!desk_launch_valid(bad));
    *bad=*r; bad->documents[DESK_LAUNCH_DOC_BYTES-1]='z'; assert(!desk_launch_valid(bad));
    *bad=*r; bad->document_count=DESK_LAUNCH_DOCS+1; assert(!desk_launch_valid(bad));
    free(bad);
    struct desk_launch_record *tiny=calloc(1,sizeof(*tiny)); assert(tiny);
    strcpy(tiny->target,"/x.exe"); tiny->show=1; memset(tiny->arguments,'a',sizeof(tiny->arguments)-3);
    assert(lp_append_document(tiny,LP_WIN32,"/Games/a.zip")==-E2BIG); free(tiny);
    char text[64]; assert(!lp_windows_path("/mnt/z",text,sizeof(text)) && !strcmp(text,"Z:\\") && !lp_windows_path("/",text,sizeof(text)) && !strcmp(text,"C:\\"));
    assert(lp_windows_path("relative",text,sizeof(text))==-EINVAL && lp_windows_path("/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",text,sizeof(text))==-ENAMETOOLONG);
    /* end to end: an association whose program is the Win32 archiver, resolved from a real document */
    fake_file("/Games/DUKE2/Duke_Nukem_II_(DOS).owx",1,0);
    snprintf(command,sizeof(command),"\"%s\" \"%%1\"",win);
    assert(!fm_registry_set(".owx","","OWX.Archive") && !fm_registry_set("OWX.Archive\\shell\\open\\command","",command));
    assert(!fm_launch_resolve(&fake_vfs,"/Games/DUKE2/Duke_Nukem_II_(DOS).owx",NULL,r) && !strcmp(r->target,win));
    assert(!strcmp(r->arguments,"\"C:\\Games\\DUKE2\\Duke_Nukem_II_(DOS).owx\""));
    /* a registered DOS program gets the document as a field; the same extension for a native program, the POSIX path */
    snprintf(command,sizeof(command),"\"%s\" %%1",dos);
    assert(!fm_registry_set("OWX.Archive\\shell\\open\\command","",command));
    assert(!fm_launch_resolve(&fake_vfs,"/Games/DUKE2/Duke_Nukem_II_(DOS).owx",NULL,r) && !r->arguments[0]);
    assert(r->document_count==1 && r->document_at[0]==0 && !strcmp(doc_of(r,0),"/Games/DUKE2/Duke_Nukem_II_(DOS).owx"));
    /* Start > Run appends the typed arguments after the document: a blank separates them from the document's place */
    assert(!desk_run_resolve(&fake_vfs,"/Games/DUKE2/Duke_Nukem_II_(DOS).owx /x",run_env,NULL,r));
    assert(!strcmp(r->arguments," /x") && r->document_count==1 && r->document_at[0]==0 && desk_launch_valid(r));
    /* fx-openwith round 3: the document list exists only in the session's transient hand-off file (open-<pid>-<n>.lnk in the
     * machine or a profile's Settings folder). The stored-shortcut encoder, which every writer of a .lnk uses, refuses such a record,
     * and every other path (any .lnk Files reads) goes through the decoder that refuses bit 18. */
    {
        uint8_t bytes[DESK_LINK_BYTES]; struct desk_launch_record *back=calloc(1,sizeof(*back)); assert(back && r->document_count==1);
        assert(!desk_link_encode(r,bytes,sizeof(bytes)));
        unsigned n=desk_link_encode_handoff(r,bytes,sizeof(bytes)); assert(n && (desk_link_get32(bytes+36)&(1u<<18)));
        assert(!fm_link_decode(bytes,n,"/system/settings/open-12-3.lnk",back) && !memcmp(back,r,sizeof(*r)));
        assert(!fm_link_decode(bytes,n,"/Windows/Profiles/ciuki/Settings/open-12-3.lnk",back) && back->document_count==1);
        assert(!fm_link_decode(bytes,n,"/CiukiOS/Users/ciuki/Settings/OPEN-12-3.lnk",back) && back->document_count==1);
        const char *stored[]={"/Games/open-12-3.lnk","/Windows/Profiles/ciuki/Settings/other.lnk","/Windows/Profiles/ciuki/Desktop/open-12-3.lnk",
                              "/Windows/Profiles/ciuki/Settings/sub/open-12-3.lnk","/system/settings/sub/open-12-3.lnk","/Desktop/Duke.lnk"};
        for (unsigned i=0;i<sizeof(stored)/sizeof(*stored);i++) assert(fm_link_decode(bytes,n,stored[i],back)==-EINVAL);
        struct desk_launch_record plain=*r; desk_launch_clear_documents(&plain); strcpy(plain.arguments," /x");
        unsigned m=desk_link_encode(&plain,bytes,sizeof(bytes)); assert(m && !(desk_link_get32(bytes+36)&(1u<<18)));
        assert(!fm_link_decode(bytes,m,"/Games/Duke.lnk",back) && !back->document_count && !fm_link_decode(bytes,m,"/system/settings/open-1-1.lnk",back));
        free(back);
    }
    snprintf(command,sizeof(command),"\"%s\" \"%%1\"",nat);
    assert(!fm_registry_set("OWX.Archive\\shell\\open\\command","",command));
    assert(!fm_launch_resolve(&fake_vfs,"/Games/DUKE2/Duke_Nukem_II_(DOS).owx",NULL,r) && !strcmp(r->arguments,"\"/Games/DUKE2/Duke_Nukem_II_(DOS).owx\""));
    free(r); fake_assert_clean();
    puts("PASS fx-openwith round 2: a quoted \"%1\" is the full long Win32 path and a bare %1 the short one (no alias: quoted long), Win16 programs get short paths, DOS documents are a structured field (link round trip, validation), native programs the POSIX path; never a switch");
}
static __attribute__((noinline)) void association_tests(const char *directory)
{
    struct wr_io io; wr_posix_io(&io,directory); assert(wr_init(&registry,&io,0)); fm_registry_exchange=exchange;
    baseline(); assert(!fm_associate("/work/a.txt","/Programs/ciuknote"));
    struct desk_launch_record builtin;
    fake_file("/work/space script.js",23,11);fake_file("/work/a.vbs",23,11);
    assert(!fm_launch_resolve(&fake_vfs,"/work/space script.js",NULL,&builtin));
    assert(!strcmp(builtin.target,"/WINDOWS/WSCRIPT.EXE")&&strstr(builtin.arguments,"\"C:\\work\\space script.js\"")==builtin.arguments);   /* fx-openwith: a Win32 program gets the full Win32 path */
    assert(!fm_launch_resolve(&fake_vfs,"/work/a.vbs","Open2",&builtin)&&!strcmp(builtin.target,"/WINDOWS/COMMAND/CSCRIPT.EXE"));
    assert(!fm_launch_resolve(&fake_vfs,"/work/a.vbs","Edit",&builtin)&&!strcmp(builtin.target,"/Programs/ciuknote"));
    puts("PASS AX-14 native script associations: WScript, CScript, Edit and quoted paths");fflush(stdout);
    assert(!fm_association("/work/picture.bmp",NULL,&builtin) && !strcmp(builtin.target,"/Programs/viewer"));
    assert(!fm_association("/work/sound.wav",NULL,&builtin) && !strcmp(builtin.target,"/Programs/music"));
    /* fx-zipopen: default CompressedFolder and a normal WinRAR installer takeover
     * feed the same resolver used by desktop shortcuts and Run. */
    fake_file("/work/a file.zip",1,0);
    assert(!fm_registry_get(".zip","",(char[64]){0},64));
    assert(!fm_launch_resolve(&fake_vfs,"/work/a file.zip",NULL,&builtin));
    assert(!strcmp(builtin.target,"/Programs/files") && !strcmp(builtin.arguments,"\"zip:/work/a file.zip|\""));
    assert(!desk_run_resolve(&fake_vfs,"\"C:\\work\\a file.zip\"",run_env,NULL,&builtin));
    assert(!strcmp(builtin.target,"/Programs/files") && !strcmp(builtin.arguments,"\"zip:/work/a file.zip|\""));
    assert(!fm_registry_set(".zip","","WinRAR.ZIP"));
    assert(!fm_registry_set("WinRAR.ZIP","","Archivio WinRAR ZIP"));
    assert(!fm_registry_set("WinRAR.ZIP\\shell\\open\\command","","\"C:\\Program Files\\WinRAR\\WinRAR.exe\" \"%1\""));
    assert(!fm_launch_resolve(&fake_vfs,"/work/a file.zip",NULL,&builtin));
    assert(!strcmp(builtin.target,"/Program Files/WinRAR/WinRAR.exe") && !strcmp(builtin.arguments,"\"C:\\work\\a file.zip\""));
    assert(!desk_run_resolve(&fake_vfs,"\"C:\\work\\a file.zip\"",run_env,NULL,&builtin));
    assert(!strcmp(builtin.target,"/Program Files/WinRAR/WinRAR.exe"));
    assert(!fm_registry_set("WinRAR.ZIP\\shell","","extract"));
    assert(!fm_registry_set("WinRAR.ZIP\\shell\\extract\\command","","\"C:\\Program Files\\WinRAR\\WinRAR.exe\" x \"%1\""));
    assert(!fm_launch_resolve(&fake_vfs,"/work/a file.zip",NULL,&builtin));
    assert(!strcmp(builtin.arguments,"x \"C:\\work\\a file.zip\""));
    puts("PASS fx-zipopen default CompressedFolder, WinRAR HKCR layout, desktop resolver and Run default verb");
    /* fx-rtfm round 4: a registration file merges through the Registry Editor (its default verb, shown Mer&ge, which
     * asks first: apps/regedit/cmdline.c), and Edit opens it as text. */
    assert(!fm_association("/work/merge.reg",NULL,&builtin) && !strcmp(builtin.target,"/Programs/regedit") &&
           strstr(builtin.arguments,"\"/work/merge.reg\"")==builtin.arguments);
    assert(!fm_association("/work/merge.reg","edit",&builtin) && !strcmp(builtin.target,"/Programs/ciuknote"));
    struct fm_verb_name reg_verbs[8]; int reg_count=fm_type_verbs("/work/merge.reg",reg_verbs,8);
    assert(reg_count==2 && !strcmp(reg_verbs[0].name,"open") && !strcmp(reg_verbs[0].label,"Mer&ge") && !strcmp(reg_verbs[1].name,"edit"));
    puts("PASS fx-rtfm round 4 .reg association: open (Mer&ge) runs REGEDIT with the file, Edit runs Notepad");fflush(stdout);
    assert(!fm_registry_set(".only","","OnlyEdit"));
    assert(!fm_registry_set("OnlyEdit\\shell\\edit\\command","","\"/Programs/ciuknote\" \"%1\""));
    assert(!fm_association("/work/document.only",NULL,&builtin) && !strcmp(builtin.target,"/Programs/ciuknote"));
    assert(!fm_browser_default());
    assert(!fm_association("/work/page.htm",NULL,&builtin) && !strcmp(builtin.target,"/Programs/netsurf"));
    assert(!fm_association("/work/page.html",NULL,&builtin) && !strcmp(builtin.target,"/Programs/netsurf"));
    assert(!fm_launch_resolve(&fake_vfs,"https://ciuki.example/?a=1&b=2",NULL,&builtin) &&
           !strcmp(builtin.target,"/Programs/netsurf") && !strcmp(builtin.arguments,"\"https://ciuki.example/?a=1&b=2\""));
    assert(!fm_registry_set("http\\shell\\open\\command","","\"/Programs/other-browser\" \"%1\""));
    assert(!fm_launch_resolve(&fake_vfs,"http://ciuki.example/",NULL,&builtin) && !strcmp(builtin.target,"/Programs/other-browser"));
    assert(!fm_browser_default());
    assert(!fm_launch_resolve(&fake_vfs,"HTTP://ciuki.example/",NULL,&builtin) && !strcmp(builtin.target,"/Programs/netsurf"));
    char value[300]; assert(!fm_registry_get(".txt","",value,sizeof(value)) && !strcmp(value,"CiukiOS.txt"));
    struct desk_launch_record *r=calloc(1,sizeof(*r)); assert(r);
    assert(!fm_launch_resolve(&fake_vfs,"/work/a.txt",NULL,r)); assert(!strcmp(r->target,"/Programs/ciuknote") && !strcmp(r->arguments,"\"/work/a.txt\""));
    assert(!fm_associate("/work/a.txt","C:\\Windows\\Other.exe"));
    assert(!fm_launch_resolve(&fake_vfs,"/work/a.txt",NULL,r) && !strcmp(r->target,"/Windows/Other.exe"));
    struct fm_filetype *t=calloc(1,sizeof(*t)); assert(t); strcpy(t->extension,".txt"); assert(!fm_filetype_get(t));
    strcpy(t->description,"Ciuki text"); strcpy(t->icon,"C:\\Windows\\Other.exe,1"); strcpy(t->verb,"edit");
    strcpy(t->commands[1],"\"/Programs/paint\" \"%1\""); strcpy(t->commands[2],"\"/Programs/ciuknote\" /p \"%1\""); t->edit_flags=0x10000;
    assert(!fm_filetype_set(t)); memset(t,0,sizeof(*t)); strcpy(t->extension,".txt"); assert(!fm_filetype_get(t));
    assert(!strcmp(t->description,"Ciuki text") && !strcmp(t->verb,"edit") && t->edit_flags==0x10000 && strstr(t->icon,",1"));
    assert(!fm_launch_resolve(&fake_vfs,"/work/a.txt",NULL,r) && !strcmp(r->target,"/Programs/paint"));
    assert(!fm_association("/work/a.txt","print",r) && strstr(r->arguments,"/p"));
    assert(!fm_registry_set("CiukiOS.txt\\shell\\printto\\command","","\"C:\\Windows\\Other.exe\" /pt \"%1\" \"%2\" \"%3\" \"%4\""));
    assert(!fm_printto("/work/a.txt","Office Laser","PostScript","/dev/lpt0",r));
    assert(!strcmp(r->target,"C:\\Windows\\Other.exe"));
    assert(!strcmp(r->arguments,"/pt \"C:\\work\\a.txt\" \"Office Laser\" \"PostScript\" \"/dev/lpt0\""));
    assert(fm_printto("/work/a.txt","Bad\"Printer","PostScript","/dev/lpt0",r)==-EINVAL);
    assert(fm_printto("/work/a.txt","Office","PostScript","bad\nport",r)==-EINVAL);
    puts("PASS fx-bc native printto uses shared HKCR and document/printer/driver/port without shell evaluation");
    /* Same server, a different Win32 client modifies the same HKCR bytes. */
    struct wr_key *software=wr_child(&registry,registry.roots[0],"Software"),*classes=wr_child(&registry,software,"Classes");
    struct wr_key *cls=wr_child(&registry,classes,"CiukiOS.txt"),*shell=wr_child(&registry,cls,"shell"),*edit=wr_child(&registry,shell,"edit"),*command=wr_child(&registry,edit,"command");
    assert(command); uint8_t text[128]={0}; const char *newcommand="\"/Programs/viewer\" \"%1\"";
    for(unsigned i=0;i<strlen(newcommand);i++)text[i*2]=(uint8_t)newcommand[i];
    assert(!wr_put(&registry,command,"",1,text,(uint32_t)(strlen(newcommand)+1)*2));
    assert(!fm_launch_resolve(&fake_vfs,"/work/a.txt",NULL,r) && !strcmp(r->target,"/Programs/viewer"));
    assert(!setenv("CIUKI_ASSOC_PROGRAM","/Programs/with space",1));
    assert(!setenv("CIUKI_ASSOC_ARG","literal %1 with space",1));
    assert(!unsetenv("CIUKI_ASSOC_UNSET"));
    const char *expanded="\"%ciuki_assoc_program%/viewer\" \"%1\" \"%CIUKI_ASSOC_ARG%\" \"%CIUKI_ASSOC_UNSET%\"";
    uint8_t widecommand[512]={0};
    for(unsigned i=0;i<strlen(expanded);i++)widecommand[i*2]=(uint8_t)expanded[i];
    assert(!wr_put(&registry,command,"",2,widecommand,(uint32_t)(strlen(expanded)+1)*2));
    assert(!fm_association("/work/a b.txt","edit",r));
    assert(!strcmp(r->target,"/Programs/with space/viewer"));
    assert(!strcmp(r->arguments,"\"/work/a b.txt\" \"literal %1 with space\" \"%CIUKI_ASSOC_UNSET%\""));
    assert(!setenv("CIUKI_ASSOC_PROGRAM","/Programs/another user",1));
    assert(!fm_association("/work/a.txt","edit",r) && !strcmp(r->target,"/Programs/another user/viewer"));
    memset(t,0,sizeof(*t));strcpy(t->extension,".txt");assert(!fm_filetype_get(t));
    assert(t->command_types[1]==2 && !strcmp(t->commands[1],expanded));
    assert(!fm_filetype_set(t));
    assert(!fm_association("/work/a.txt","edit",r));
    char shared_icon[260];strcpy(shared_icon,t->icon);
    assert(!fm_registry_set(".txt\\DefaultIcon","","C:\\Icons\\Override.ico,2"));
    assert(!fm_filetype_get(t) && !strcmp(t->icon,"C:\\Icons\\Override.ico,2"));
    strcpy(t->icon,"C:\\Icons\\Changed.ico,3");assert(!fm_filetype_set(t));
    assert(!fm_registry_get(".txt\\DefaultIcon","",value,sizeof(value)) && !strcmp(value,t->icon));
    char shared_key[400];snprintf(shared_key,sizeof(shared_key),"%s\\DefaultIcon",t->progid);
    assert(!fm_registry_get(shared_key,"",value,sizeof(value)) && !strcmp(value,shared_icon));
    /* Every verb's DDE fields survive a real shared-HKCR round trip. */
    for(unsigned i=0;i<3;i++) {
        snprintf(t->dde[i].command,sizeof(t->dde[i].command),"[Open%u(\"%%1\")]",i);
        strcpy(t->dde[i].application,"FM2SERVER");strcpy(t->dde[i].topic,"System");
        snprintf(t->dde[i].ifexec,sizeof(t->dde[i].ifexec),"[First%u(\"%%1\")]",i);
    }
    assert(!fm_filetype_set(t));memset(t,0,sizeof(*t));strcpy(t->extension,".txt");assert(!fm_filetype_get(t));
    assert(!strcmp(t->dde[2].command,"[Open2(\"%1\")]") && !strcmp(t->dde[1].application,"FM2SERVER") && !strcmp(t->dde[0].ifexec,"[First0(\"%1\")]"));
    assert(fm_association_uses_dde("/work/a.txt","print")==1);
    assert(!fm_launch_resolve(&fake_vfs,"/work/a.txt",NULL,r));
    assert(!strcmp(r->target,"/System/Win32/assocopen.exe") && !strcmp(r->arguments,"\"/work/a.txt\" \"\""));
    assert(!desk_download_confirm("/work/a.txt",exchange));
    t->edit_flags=0x30000;assert(!fm_filetype_set(t));assert(desk_download_confirm("/work/a.txt",exchange));
    t->edit_flags=0;assert(!fm_filetype_set(t));assert(desk_download_confirm("/work/a.txt",exchange));
    assert(desk_download_confirm("/work/a.unknown",exchange) && desk_download_confirm("/work/noextension",exchange));
    for(unsigned i=0;i<3;i++)memset(&t->dde[i],0,sizeof(t->dde[i]));
    assert(!fm_filetype_set(t));assert(!fm_association_uses_dde("/work/a.txt","print"));
    /* Removing one extension never destroys a shared ProgID or ShellNew. */
    assert(!fm_registry_set(".fm2alias","",t->progid));
    assert(!fm_registry_set(".fm2alias\\ShellNew","NullFile",""));
    assert(!fm_filetype_remove(".fm2alias"));
    assert(fm_registry_get(".fm2alias","",value,sizeof(value))==-ENOENT);
    assert(!fm_registry_get(".fm2alias\\ShellNew","NullFile",value,sizeof(value)));
    assert(!fm_association("/work/a.txt","edit",r));
    assert(fm_filetype_remove(".missing")==-ENOENT);
    assert(fm_filetype_remove("bad")==-EINVAL && fm_filetype_remove(".bad\\path")==-EINVAL);
    assert(!unsetenv("CIUKI_ASSOC_PROGRAM") && !unsetenv("CIUKI_ASSOC_ARG"));
    assert(!fm_registry_set("CiukiOS.txt\\shell\\edit\\command","","bad %q"));
    assert(fm_launch_resolve(&fake_vfs,"/work/a.txt",NULL,r)<0); /* no catalogue bypass */
    assert(!fm_registry_set(".xyz\\ShellNew","NullFile",""));
    struct fm_model *m=calloc(1,sizeof(*m)); assert(m); fm_init(m,&fake_vfs); assert(!fm_navigate(m,"/work"));
    char path[FM_PATH]; assert(!fm_shellnew(m,".xyz",path)); assert(fake_nodes[fake_lookup(path)].meta.size==0);
    assert(!fm_registry_set(".abc\\ShellNew","FileName","C:\\work\\b.txt"));
    assert(!fm_shellnew(m,".abc",path)); assert(fake_nodes[fake_lookup(path)].meta.size==51);
    /* fx-explorer: ShellNew Data (string and REG_BINARY) and Command, named
     * after the type's description like Windows 98's New menu. */
    assert(!fm_registry_set(".lbl","","Lbl.Type") && !fm_registry_set("Lbl.Type","","Label Document"));
    assert(!fm_registry_set(".lbl\\ShellNew","Data","hello"));
    char label[260]; assert(!fm_shellnew_label(".lbl",label,sizeof(label)) && !strcmp(label,"Label Document"));
    assert(!fm_shellnew_label(".zz9",label,sizeof(label)) && !strcmp(label,"ZZ9 File"));
    assert(!fm_shellnew(m,".lbl",path) && !strcmp(path,"/work/New Label Document.lbl"));
    int made=fake_lookup(path); assert(made>=0 && fake_nodes[made].meta.size==5 && !memcmp(fake_nodes[made].data,"hello",5));
    assert(!fm_shellnew(m,".lbl",path) && !strcmp(path,"/work/New Label Document (2).lbl"));
    assert(!fm_registry_set(".bin7\\ShellNew","NullFile",""));
    struct wr_key *bin7=wr_child(&registry,wr_child(&registry,wr_child(&registry,wr_child(&registry,registry.roots[0],"Software"),"Classes"),".bin7"),"ShellNew");
    static const uint8_t raw[5]={1,2,3,0,4}; assert(bin7 && !wr_put(&registry,bin7,"Data",3,raw,5));
    assert(!fm_shellnew(m,".bin7",path)); made=fake_lookup(path); assert(made>=0 && fake_nodes[made].meta.size==5 && !memcmp(fake_nodes[made].data,raw,5));
    assert(!fm_registry_set(".mk1\\ShellNew","Command","\"/Programs/maker\" /new \"%1\""));
    struct desk_launch_record *maker=calloc(1,sizeof(*maker)); assert(maker);
    assert(fm_shellnew_ex(m,".mk1",path,maker)==1 && !strcmp(maker->target,"/Programs/maker") && strstr(maker->arguments,"/new \"/work/New MK1 File.mk1\""));
    assert(fake_lookup(path)<0 && fm_shellnew(m,".mk1",path)==-ENOEXEC); free(maker);
    puts("PASS fx-explorer ShellNew: Command, Data string/binary, FileName, NullFile, description names");
    char name[300]; assert(!fm_registry_enum("",0,name,sizeof(name)) && name[0]);
    /* fx-explorer: known-type filtering cannot stop after the old 128-entry
     * cache limit. These are real HKCR extensions sharing a registered type. */
    struct fm_entry *typed=calloc(130,sizeof(*typed)); char (*typed_names)[48]=calloc(130,sizeof(*typed_names)); assert(typed && typed_names);   /* filesperf4: names are pointers */
    assert(!fm_registry_set("ExplorerCache.Type","","Explorer cache type"));
    for (unsigned i=0;i<130;i++) {
        char extension[32]; snprintf(extension,sizeof(extension),".ex%03u",i);
        assert(!fm_registry_set(extension,"","ExplorerCache.Type"));
        snprintf(typed_names[i],sizeof(typed_names[i]),"file%s",extension); typed[i].name=typed_names[i]; typed[i].meta.type=FM_FILE;
    }
    fm_registered_types(typed,130); m->hide_extensions=1;
    for (unsigned i=0;i<130;i++) assert(typed[i].registered && !strcmp(typed[i].registered_type,"Explorer cache type") && fm_hidden_extension(m,&typed[i]));
    assert(!fm_registry_set("ExplorerCache.Type","","")); fm_registered_types(typed,130);
    assert(typed[129].registered && !typed[129].registered_type[0] && fm_hidden_extension(m,&typed[129])); free(typed); free(typed_names);
    puts("PASS fx-explorer registered types: beyond 128 extensions, empty descriptions remain known, real HKCR and hidden suffix model");
    run_history_tests();
    assert(!registry.handles); assert(calls>40);
    assert(!wr_flush(&registry)); wr_destroy(&registry); assert(wr_init(&registry,&io,0));
    char zip_class[64]; assert(!fm_registry_get(".zip","",zip_class,sizeof(zip_class)) && !strcmp(zip_class,"WinRAR.ZIP"));
    char persisted[32]; assert(!fm_registry_root_get(W32R_HKCU,DESK_RUN_KEY,"MRUList",persisted,sizeof(persisted)) && !strcmp(persisted,"aab!z"));
    open_with_tests(directory);   /* fx-openwith: on the same registry */
    fm_destroy(m); free(m); free(t); free(r); wr_destroy(&registry); fm_registry_exchange=NULL; fake_assert_clean();
    puts("PASS G8 HKCR: production service, shared native/Win32 data, Always use, verbs/default/icon/description/EditFlags, ShellNew templates and NullFile");
}
static __attribute__((noinline)) void launch_tests(void)
{
    baseline(); struct desk_launch_record *r=calloc(1,sizeof(*r)); assert(r);
    const char *names[]={"/work/prog.exe","/work/prog.com","/work/prog.bat","/work/native"};
    for(unsigned i=0;i<4;i++) {
        int node=fake_file(names[i],4,0); if(i==3) memcpy(fake_nodes[node].data,"\177ELF",4);
        assert(!fm_launch_resolve(&fake_vfs,names[i],NULL,r)); assert(!strcmp(r->target,names[i]));
    }
    assert(fm_launch_resolve(&fake_vfs,"/dest",NULL,r)==1 && !strcmp(r->target,"/Programs/files"));
    assert(!fm_launch_resolve(&fake_vfs,"https://example.com/ciuki",NULL,r) && !strcmp(r->target,"/Programs/netsurf"));
    uint8_t pif[369]={0}; strcpy((char *)pif+36,"C:\\work\\prog.com"); strcpy((char *)pif+101,"C:\\work"); strcpy((char *)pif+165,"/test");
    assert(!fm_write_new(&fake_vfs,"/work/test.pif",pif,sizeof(pif)));
    assert(!fm_launch_resolve(&fake_vfs,"/work/test.pif",NULL,r)); assert(!strcmp(r->target,"/work/prog.com") && !strcmp(r->arguments,"/test") && !strcmp(r->directory,"/work"));
    uint8_t extended[520]={0}; memcpy(extended,pif,sizeof(pif)); strcpy((char *)extended+36,"prog.com");
    memcpy(extended+369,"MICROSOFT PIFEX",15); extended[385]=0x87; extended[386]=1;
    memcpy(extended+391,"WINDOWS 386",11); extended[407]=255; extended[408]=255;
    extended[409]=0x9d; extended[410]=1; extended[411]=104;
    strcpy((char *)extended+453,"/enhanced");
    assert(!fm_write_new(&fake_vfs,"/work/enhanced.pif",extended,sizeof(extended)));
    assert(!fm_launch_resolve(&fake_vfs,"/work/enhanced.pif",NULL,r) && !strcmp(r->target,"/work/prog.com") && !strcmp(r->arguments,"/enhanced"));
    assert(fm_launch_resolve(&fake_vfs,"/missing",NULL,r)==-ENOENT);
    char args[100]="\"a b\" one\\two \"c\\\"d\"",*argv[4]; int n=fm_launch_arguments(args,argv,4);
    assert(n==3 && !strcmp(argv[0],"a b") && !strcmp(argv[1],"one\\two") && !strcmp(argv[2],"c\"d"));
    strcpy(args,"\"unfinished"); assert(fm_launch_arguments(args,argv,4)==-EINVAL);
    free(r); fake_assert_clean(); puts("PASS G8 shared launcher: native ELF, EXE/COM/BAT/PIF, folder, URL, arguments and typed failures");
}

static void creation_cleanup_audit_tests(void)
{
    baseline();assert(!fake_vfs.mkdir(NULL,"/system/settings"));
    int policy_temp=fake_file("/system/settings/recycle.cfg.new",9,73);
    struct rb_policy policy;rb_policy_default(&policy);assert(!rb_policy_save(&fake_vfs,&policy));
    assert(fake_lookup("/system/settings/recycle.cfg.new")==policy_temp);
    for(unsigned i=0;i<9;i++)assert(fake_nodes[policy_temp].data[i]==73+i);
    int published=fake_lookup(RB_POLICY_FILE);assert(published>=0);
    unsigned bytes=(unsigned)fake_nodes[published].meta.size;unsigned char *saved=malloc(bytes);assert(saved);
    memcpy(saved,fake_nodes[published].data,bytes);
    /* A failure after acquiring the alternate removes only that alternate. */
    fake_countdown=4;assert(rb_policy_save(&fake_vfs,&policy)==-EIO);fake_countdown=0;
    assert(fake_lookup("/system/settings/recycle.cfg.new")==policy_temp);
    assert(fake_lookup("/system/settings/recycle.cfg.new.1")<0);
    assert(fake_lookup(RB_POLICY_FILE)==published && !memcmp(saved,fake_nodes[published].data,bytes));
    char temp[FM_PATH];
    for(unsigned i=1;i<32;i++) { snprintf(temp,sizeof(temp),"/system/settings/recycle.cfg.new.%u",i);fake_file(temp,9,(unsigned char)i); }
    assert(rb_policy_save(&fake_vfs,&policy)==-EEXIST);
    assert(fake_lookup("/system/settings/recycle.cfg.new")==policy_temp);
    assert(fake_lookup(RB_POLICY_FILE)==published && !memcmp(saved,fake_nodes[published].data,bytes));free(saved);
    for(unsigned i=1;i<32;i++) {
        snprintf(temp,sizeof(temp),"/system/settings/recycle.cfg.new.%u",i);int n=fake_lookup(temp);assert(n>=0 && fake_nodes[n].meta.size==9);
        for(unsigned j=0;j<9;j++)assert(fake_nodes[n].data[j]==i+j);
        assert(!fake_vfs.unlink(NULL,temp));
    }
    struct fm_job *job=calloc(1,sizeof(*job));assert(job);char *a[]={"/work/a.txt"},*b[]={"/work/b.txt"};
    assert(!rb_delete_job(job,&fake_vfs,a,1,&policy,0,0));finish(job);fm_job_destroy(job);
    int info_temp=fake_file("/RECYCLED/INFO2.tmp",9,83);
    assert(!rb_delete_job(job,&fake_vfs,b,1,&policy,0,0));finish(job);fm_job_destroy(job);free(job);
    assert(fake_lookup("/RECYCLED/INFO2.tmp")==info_temp);
    for(unsigned i=0;i<9;i++)assert(fake_nodes[info_temp].data[i]==83+i);
    assert(fake_lookup("/RECYCLED/INFO2.tmp.1")<0 && fake_lookup("/system/settings/recycle.cfg.new.1")<0);
    fake_assert_clean();puts("PASS Files creation audit: existing Recycle policy/INFO2 temporary files preserved; owned alternate temporaries published and cleaned");
}
#include "sendto_test.inc"
#include "undo_info2_test.inc"
int main(int argc,char **argv)
{
    recovery_tests(); setvbuf(stdout,NULL,_IONBF,0); assert(argc==2); recycle_export_tests(); creation_cleanup_audit_tests(); undo_info2_failure_tests(); undo_tests(); multilevel_undo_tests(); partial_and_concurrent_undo_tests(); abandoned_undo_tests(); undo_session_end_tests(); private_undo_tests(); link_tests(); association_tests(argv[1]); launch_tests(); run_resolver_tests(); briefcase_publication_tests(); briefcase_folder_update_tests(); briefcase_creation_race_tests(); briefcase_selection_tests(); briefcase_tests(); mail_tests(argv[1]); fake_reset(); return 0; }

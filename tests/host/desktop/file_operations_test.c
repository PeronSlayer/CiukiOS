/* SPDX-License-Identifier: MIT -- G8 against the real VFS jobs and HKCR server. */
#include "fake_vfs.h"
#include "../../../apps/files/operations.h"
#include "../../../apps/desktop/run_model.h"
#include "../../../apps/w32srv/registry.h"
#include <assert.h>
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
    fm_job_step(a);assert(a->undo_locked);
    fm_job_step(b);assert(!b->undo_locked && fake_lookup("/dest/b.txt")<0);
    fm_job_cancel(b);fm_job_step(b);assert(b->state==FM_CANCELLED && a->undo_locked);
    fm_job_destroy(b);
    assert(!fm_job_start(b,&fake_vfs,FM_COPY,paths+1,1,"/dest"));b->record_undo=1;
    assert(fm_undo_start(inverse,&fake_vfs)==-EBUSY);
    finish(a);assert(!a->undo_locked);
    assert(!fm_undo_start(inverse,&fake_vfs));
    fm_job_step(b);assert(!b->undo_locked && fake_lookup("/dest/b.txt")<0);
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
        int lock=fake_lookup(FM_UNDO_FILE ".lck");assert(lock>=0 && a->undo_locked);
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
        assert(fake_lookup(FM_UNDO_FILE)>=0 && fake_lookup(FM_UNDO_FILE ".lck")==lock);
        fake_readonly[0]=0;
        assert(fm_undo_start(b,&fake_vfs)==-ENOENT);
        assert(fake_lookup(FM_UNDO_FILE)<0 && fake_lookup(FM_UNDO_FILE ".lck")<0);
        assert(fake_lookup("/dest/a.txt")>=0 && fake_lookup("/previous/b.txt")>=0);
        assert(fake_lookup("/work/a.txt")>=0 && fake_lookup("/work/b.txt")>=0);
        assert(!fm_job_start(b,&fake_vfs,FM_COPY,paths+1,1,"/dest"));b->record_undo=1;finish(b);undo(b);
        assert(fake_lookup("/dest/a.txt")>=0 && fake_lookup("/dest/b.txt")<0);
    }
    baseline(); owner_self=41;owner_status=0;
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths,1,"/dest"));a->record_undo=1;fm_job_step(a);
    int lock=fake_lookup(FM_UNDO_FILE ".lck");assert(lock>=0);
    fake_nodes[lock].meta.modified=1; /* arbitrarily old: never a stealing criterion */
    owner_self=42;owner_status=-EIO;
    assert(fm_undo_start(b,&fake_vfs)==-EIO && fake_lookup(FM_UNDO_FILE ".lck")==lock);
    owner_status=2; /* another process sees the live copy's original start identity */
    assert(!fm_job_start(b,&fake_vfs,FM_COPY,paths+1,1,"/dest"));b->record_undo=1;
    for (unsigned i=0;i<3;i++) {
        fm_job_step(b);assert(!b->undo_locked && a->undo_locked);
        assert(fake_lookup(FM_UNDO_FILE ".lck")==lock && fake_lookup("/dest/b.txt")<0);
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
    assert(!fm_job_start(a,&fake_vfs,FM_COPY,paths+1,1,"/dest"));a->record_undo=1;fm_job_step(a);
    lock=fake_lookup(FM_UNDO_FILE ".lck");assert(lock>=0 && a->undo_locked);
    int journal=fake_lookup(FM_UNDO_FILE);assert(journal>=0);
    unsigned char saved[2048];size_t bytes=fake_nodes[journal].meta.size;assert(bytes<=sizeof(saved));
    memcpy(saved,fake_nodes[journal].data,bytes);
    owner_self++;owner_status=2;
    assert(!fm_undo_session_start(&fake_vfs));
    assert(fake_lookup(FM_UNDO_FILE ".lck")==lock && fake_lookup(FM_UNDO_FILE)==journal);
    assert(fake_nodes[journal].meta.size==bytes && !memcmp(saved,fake_nodes[journal].data,bytes));
    owner_status=-EIO;assert(fm_undo_session_start(&fake_vfs)==-EIO);
    assert(fake_lookup(FM_UNDO_FILE ".lck")==lock && fake_lookup(FM_UNDO_FILE)==journal);
    /* Once the recorded owner's death is proven, bootstrap discards both. */
    owner_status=0;
    a->undo_locked=0;fm_job_destroy(a);
    assert(!fm_undo_session_start(&fake_vfs));assert(!fm_undo_session_start(&fake_vfs));
    assert(fake_lookup(FM_UNDO_FILE)<0 && fake_lookup(FM_UNDO_FILE ".lck")<0);
    assert(fm_undo_start(b,&fake_vfs)==-ENOENT && fake_lookup("/dest/a.txt")>=0);
    /* No recorded identity means bootstrap cannot prove an owner dead. */
    assert(!fm_write_new(&fake_vfs,FM_UNDO_FILE ".lck","bad",3));
    assert(!fm_write_new(&fake_vfs,FM_UNDO_FILE,"keep",4));
    assert(!fm_undo_session_start(&fake_vfs));
    lock=fake_lookup(FM_UNDO_FILE ".lck");journal=fake_lookup(FM_UNDO_FILE);
    assert(lock>=0 && journal>=0 && fake_nodes[lock].meta.size==3 && fake_nodes[journal].meta.size==4);
    assert(!memcmp(fake_nodes[lock].data,"bad",3) && !memcmp(fake_nodes[journal].data,"keep",4));
    fm_undo_owner_hook=NULL;free(a);free(b);fake_assert_clean();
    puts("PASS fx-os-fileops abandoned Undo: dead/reused PID, partial recording/inverse discarded, live old lock retained, query/cleanup errors, logon reset");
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
    assert(desk_run_resolve(&fake_vfs,"missing",run_env,NULL,r)==-ENOENT);
    assert(desk_run_resolve(&fake_vfs,"%unknown%/missing",run_env,NULL,r)==-ENOENT);
    assert(desk_run_resolve(&fake_vfs,"\"unfinished",run_env,NULL,r)==-EINVAL);
    assert(desk_run_resolve(&fake_vfs,"game \"unfinished",run_env,NULL,r)==-EINVAL);
    assert(desk_run_resolve(&fake_vfs,"\"\"",run_env,NULL,r)==-EINVAL);
    char over[DESK_RUN_MAX+1]; memset(over,'x',sizeof(over)-1); over[sizeof(over)-1]=0;
    assert(desk_run_resolve(&fake_vfs,over,run_env,NULL,r)==-E2BIG);
    free(r); fake_assert_clean(); puts("PASS G9 Run resolution: paths/spaces/quotes, documents/folders/URLs, DOS/Win32/native, PATH/suffixes, environment and errors");
}
static __attribute__((noinline)) void association_tests(const char *directory)
{
    struct wr_io io; wr_posix_io(&io,directory); assert(wr_init(&registry,&io,0)); fm_registry_exchange=exchange;
    baseline(); assert(!fm_associate("/work/a.txt","/Programs/ciuknote"));
    struct desk_launch_record builtin;
    assert(!fm_association("/work/picture.bmp",NULL,&builtin) && !strcmp(builtin.target,"/Programs/viewer"));
    assert(!fm_association("/work/sound.wav",NULL,&builtin) && !strcmp(builtin.target,"/Programs/music"));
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
    assert(!unsetenv("CIUKI_ASSOC_PROGRAM") && !unsetenv("CIUKI_ASSOC_ARG"));
    assert(!fm_registry_set("CiukiOS.txt\\shell\\edit\\command","","bad %q"));
    assert(fm_launch_resolve(&fake_vfs,"/work/a.txt",NULL,r)<0); /* no catalogue bypass */
    assert(!fm_registry_set(".xyz\\ShellNew","NullFile",""));
    struct fm_model *m=calloc(1,sizeof(*m)); assert(m); fm_init(m,&fake_vfs); assert(!fm_navigate(m,"/work"));
    char path[FM_PATH]; assert(!fm_shellnew(m,".xyz",path)); assert(fake_nodes[fake_lookup(path)].meta.size==0);
    assert(!fm_registry_set(".abc\\ShellNew","FileName","C:\\work\\b.txt"));
    assert(!fm_shellnew(m,".abc",path)); assert(fake_nodes[fake_lookup(path)].meta.size==51);
    char name[300]; assert(!fm_registry_enum("",0,name,sizeof(name)) && name[0]);
    run_history_tests();
    assert(!registry.handles); assert(calls>40);
    assert(!wr_flush(&registry)); wr_destroy(&registry); assert(wr_init(&registry,&io,0));
    char persisted[32]; assert(!fm_registry_root_get(W32R_HKCU,DESK_RUN_KEY,"MRUList",persisted,sizeof(persisted)) && !strcmp(persisted,"aab!z"));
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
int main(int argc,char **argv)
{ setvbuf(stdout,NULL,_IONBF,0); assert(argc==2); undo_tests(); partial_and_concurrent_undo_tests(); abandoned_undo_tests(); link_tests(); association_tests(argv[1]); launch_tests(); run_resolver_tests(); fake_reset(); return 0; }

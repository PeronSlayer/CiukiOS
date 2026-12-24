/* Exercise the production native MEDIA_GET_SPACE path, without a device. */
#include <ciuki/media.h>
#include <ciuki/proc.h>
#include "../../../apps/files/model.h"
#include "../../../apps/files/operations.h"
#include "../../../sdk/win32/include/w32/server.h"
#include "fake_vfs.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "../../../apps/w32srv/process_owner.h"
static unsigned opens,closes,queries;
static int missing;
static uint64_t process_start=UINT64_C(0x123456789);
static unsigned process_state=CIUKI_PROC_LIVE,lease,queries_proc,malformed,query_failed;
int ciuki_proc_list(void *data,uint32_t bytes)
{
    queries_proc++;assert(bytes==sizeof(struct ciuki_proc_system)+CIUKI_PROCESS_MAX*sizeof(struct ciuki_proc_record));
    if (query_failed) { errno=EIO;return -1; }
    memset(data,0,bytes);struct ciuki_proc_system *s=data;
    *s=(struct ciuki_proc_system){.version=CIUKI_PROC_VERSION,.size=sizeof(*s),.records=1,.processes=1};
    struct ciuki_proc_record *r=(void *)(s+1);
    *r=(struct ciuki_proc_record){.version=CIUKI_PROC_VERSION,.size=sizeof(*r),.pid=(uint32_t)getpid(),
        .state=process_state,.start_tick=process_start};
    if (malformed) s->records++;
    return 1;
}
static uint32_t exchange(const void *in,uint32_t bytes,void *reply,uint32_t cap,uint32_t *used)
{
    const struct w32r_request *a=in;assert(bytes==sizeof(*a)+2 && cap==sizeof(struct w32r_reply));
    assert(a->version==W32R_VERSION && a->path_bytes==1 && a->name_bytes==1);
    struct w32r_reply *r=reply;memset(r,0,sizeof(*r));r->version=W32R_VERSION;*used=sizeof(*r);
    if (a->op==W32R_PROFILE_ACQUIRE) { if (lease) r->error=170;else lease=1; }
    else { assert(a->op==W32R_PROFILE_RELEASE && lease);lease=0; }
    return 0;
}
/* fx-isofollow (418b7d720, docs/validation/fx-isofollow.md): a copy counts its sources
 * before it takes the Undo lock; the count pass holds no lock, the next step takes it. */
static void count_pass(struct fm_job *j)
{
    for (unsigned i=0;j->state==FM_RUNNING && j->counting;i++) { assert(i<30000 && !j->undo_locked);fm_job_step(j); }
    assert(j->state==FM_RUNNING && !j->counting && !j->undo_locked && fake_lookup(FM_UNDO_LOCK_FILE)<0);
}
static void native_undo_owner(void)
{
    fake_reset();fake_image_tree();fake_create("/work",FM_DIR);fake_create("/dest",FM_DIR);fake_file("/work/a",100,1);
    fm_registry_exchange=exchange;
    struct fm_job *j=calloc(1,sizeof(*j)),*inverse=calloc(1,sizeof(*inverse));assert(j && inverse);
    char *paths[]={"/work/a"};
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,paths,1,"/dest"));j->record_undo=1;count_pass(j);fm_job_step(j);
    assert(j->undo_locked && !lease);
    int lock=fake_lookup(FM_UNDO_LOCK_FILE);assert(lock>=0);
    assert(desk_link_get32(fake_nodes[lock].data+8)==(uint32_t)getpid());
    assert(desk_link_get32(fake_nodes[lock].data+20)==1);
    assert(!fm_undo_session_start(&fake_vfs) && fake_lookup(FM_UNDO_LOCK_FILE)==lock);
    lease=1;assert(fm_undo_start(inverse,&fake_vfs)==-EBUSY);lease=0;
    process_state=CIUKI_PROC_STOPPING;assert(fm_undo_start(inverse,&fake_vfs)==-EBUSY);
    assert(!fm_undo_session_start(&fake_vfs) && fake_lookup(FM_UNDO_LOCK_FILE)==lock);
    query_failed=1;assert(fm_undo_start(inverse,&fake_vfs)==-EIO);query_failed=0;
    query_failed=1;assert(fm_undo_session_start(&fake_vfs)==-EIO);query_failed=0;
    malformed=1;assert(fm_undo_start(inverse,&fake_vfs)==-EIO);malformed=0;
    assert(fake_lookup(FM_UNDO_LOCK_FILE)==lock && !lease);
    /* Reused PID: the production proc-list adapter must compare start ticks. */
    j->undo_locked=0;fm_job_destroy(j);process_start++;
    assert(!fm_undo_session_start(&fake_vfs) && fake_lookup(FM_UNDO_LOCK_FILE)<0);
    assert(fm_undo_start(inverse,&fake_vfs)==-ENOENT && fake_lookup(FM_UNDO_LOCK_FILE)<0);
    assert(!fm_job_start(j,&fake_vfs,FM_COPY,paths,1,"/dest"));j->record_undo=1;count_pass(j);fm_job_step(j);
    assert(j->undo_locked);j->undo_locked=0;fm_job_destroy(j);
    process_state=CIUKI_PROC_ZOMBIE;
    assert(!fm_undo_session_start(&fake_vfs) && fake_lookup(FM_UNDO_LOCK_FILE)<0);
    assert(fm_undo_start(inverse,&fake_vfs)==-ESRCH && fake_lookup(FM_UNDO_LOCK_FILE)<0);
    process_state=CIUKI_PROC_LIVE;
    uint64_t start=0;
    assert(!wr_process_owner((uint32_t)getpid(),&start) && start==process_start);
    process_state=CIUKI_PROC_STOPPING;assert(!wr_process_owner((uint32_t)getpid(),&start));
    process_state=CIUKI_PROC_ZOMBIE;assert(wr_process_owner((uint32_t)getpid(),&start)==1168);
    process_state=CIUKI_PROC_LIVE;assert(wr_process_owner((uint32_t)getpid()+1,&start)==1168);
    malformed=1;assert(wr_process_owner((uint32_t)getpid(),&start)==13);malformed=0;
    query_failed=1;assert(wr_process_owner((uint32_t)getpid(),&start)==1117);query_failed=0;
    puts("PASS broker process owner: native snapshot, 64-bit start, STOPPING, absent/zombie and malformed/query failures");
    assert(!fm_undo_session_start(&fake_vfs) && !lease && queries_proc>=8);
    free(j);free(inverse);fake_assert_clean();fake_reset();fm_registry_exchange=NULL;
    puts("PASS native Undo owner: proc-list PID/start tick, STOPPING, zombie, reused PID, bad/query failures, broker guard");
}
int __wrap_open(const char *path,int flags,...)
{
    assert(!strcmp(path,"/dev/media") && flags==(O_RDONLY|O_CLOEXEC));opens++;
    if(missing==1){errno=ENODEV;return -1;}return 42;
}
int __wrap_close(int fd) { assert(fd==42);closes++;return 0; }
int ciuki_devctl(int fd,uint32_t op,void *data,uint32_t size)
{
    struct ciuki_media_space *sp=data;queries++;
    assert(fd==42 && op==MEDIA_GET_SPACE && size==sizeof(*sp));
    assert(sp->version==CIUKI_MEDIA_VERSION && sp->size==sizeof(*sp));
    if(missing==2){errno=EIO;return -1;}
    assert(sp->drive==2 || sp->drive==3);
    sp->cluster_bytes=4096;sp->total_clusters=sp->drive==2 ? 16384 : 33554432;
    return 0;
}
static int ownerless_context(char drive,uint32_t *uid,int *admin)
{ (void)drive;*uid=0;*admin=1;return 0; }
int main(void)
{
    rb_context_hook=ownerless_context;
    assert(rb_capacity('C')==(64ull<<20));assert(rb_capacity('d')==(128ull<<30));
    missing=1;assert(!rb_capacity('C'));missing=2;assert(!rb_capacity('D'));
    assert(opens==4 && queries==3 && closes==3);assert(!rb_capacity('?'));
    puts("PASS native recycle capacity: per-drive MEDIA_GET_SPACE, 64 MiB/128 GiB, unavailable/query failures, descriptor cleanup");
    native_undo_owner();
}

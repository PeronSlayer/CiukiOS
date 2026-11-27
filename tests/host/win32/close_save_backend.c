/* Real object-table final retirement over production VFS/FAT. Only the
 * transport/device and unrelated object families are fixture boundaries.
 * SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#include "../proc/files_test.c"
#include <ciuki/w32_objects.h>
#include <ciuki/w32_core.h>
#include <ciuki/system_settings.h>
#include "../../../src/kernel/proc/win32/objects.c"
#include "../../../src/kernel/proc/win32/records.c"
/* f5-19b: this backend runs no NE launch; the Win16 group ledger has its
 * own production tests (win16_kernel_test.c), so no process is a member. */
void w32_win16_process_init(struct process *p) { (void)p; }
void w32_win16_process_cleanup(struct process *p) { (void)p; }
void w32_snapshot_destroy(struct w32_object *o) { (void)o; CHECK(false); }
void w32_section_destroy(struct w32_object *o) { (void)o; CHECK(false); }
void w32_queue_destroy(struct w32_object *o) { (void)o; CHECK(false); }
void w32_messages_thread_died(struct proc_thread *t) { (void)t; }
void w32_apc_contexts_cleanup(struct proc_thread *t) { (void)t; }
void w32_diagnostic_exit(struct process *p) { (void)p; }
void w32_diagnostic_cleanup(struct process *p) { (void)p; }
void w32_services_cleanup(struct process *p) { (void)p; }
void w32_views_cleanup(struct process *p) { (void)p; }
/* fx-vcachefix: the waiters a wake releases may run from here (exit_waiter). */
void w32_changed_wake(void) { if (on_kwait_wake) on_kwait_wake(); }
void w32_timer_changed(void) {}
void w32_wait_pump(void) { CHECK(false); }
uint64_t w32_system_time(void) { CHECK(false);return 0; }
static bool inject_close;
static uint32_t saved_handle;
static struct system_perf close_policy;
const struct system_perf *system_performance(void) { return &close_policy; }
uint32_t close_save_open(void)
{
    int fd=file_open(client,"/shortcut.lnk",O_CREAT|O_TRUNC|O_RDWR,0666); CHECK(fd>=0);
    struct file_description *d=file_fd(client,fd);
    struct w32_object *o=w32_object_new(W32_OBJ_FILE); CHECK(o);
    d->object.retain(&d->object); o->u.file.description=d;
    CHECK(!file_close(client,fd));
    CHECK(!w32_handle_install(client,o,~0u,false,&saved_handle)); w32_release(o);
    return saved_handle;
}
uint32_t close_save_write(uint32_t h,const void *buffer,uint32_t bytes)
{
    struct w32_object *o=w32_lookup(client_thread,h,W32_OBJ_FILE); CHECK(o);
    size_t done=0; vfs_lock(&vfs,0);
    int err=file_io_locked(o->u.file.description,(void *)buffer,bytes,true,false,0,&done);
    vfs_unlock(&vfs); CHECK(!err && done==bytes);
    CHECK(bytes>40 && !memcmp(buffer,"CIUKLNK3",8));
    return (uint32_t)done;
}
int32_t close_save_dispatch(void *record,uint32_t bytes)
{
    struct ciuki_w32_object_args *a=record;
    CHECK(bytes==sizeof(*a) && a->header.operation==W32_OBJECT && a->action==W32_OBJ_CLOSE);
    struct w32_object *o=w32_lookup(client_thread,a->handle,W32_OBJ_FILE); CHECK(o);
    if (inject_close) {
        /* Force a real final-close directory publication. The pending delete
         * and failed device flush are fault injection; the close error is
         * produced by FAT, never synthesized by the transport or facade. */
        o->u.file.description->delete_on_close=true;
        disk[0].fail_flush=true;
    }
    return (int32_t)w32_object_call(client_thread,a);
}
extern void close_save_shell(uint32_t expected);
static void duplicate_retirement(void)
{
    uint32_t first=close_save_open(),second;
    struct w32_object *o=w32_lookup(client_thread,first,W32_OBJ_FILE); CHECK(o);
    CHECK(!w32_handle_install(client,o,~0u,false,&second));
    CHECK(close_save_write(first,"CIUKLNK3........................................",48)==48);
    o->u.file.description->delete_on_close=true;
    disk[0].fail_flush=true;
    CHECK(!w32_handle_close(client,first));
    CHECK(w32_lookup(client_thread,second,W32_OBJ_FILE));
    unsigned flushes=disk[0].flush_calls;
    CHECK(w32_handle_close(client,second)==1117 && disk[0].flush_calls>flushes);
    CHECK(!w32_lookup(client_thread,second,W32_OBJ_FILE) && w32_handle_close(client,second)==6);
}
static void delayed_retirement(void)
{
    uint32_t win=close_save_open();
    CHECK(close_save_write(win,"CIUKLNK3........................................",48)==48);
    int fd=file_open(client,"/native-cached.bin",O_CREAT|O_RDWR,0600); CHECK(fd>=0);
    char body[]="cached native bytes"; size_t done;
    vfs_lock(&vfs,0);
    int e=file_io_locked(file_fd(client,fd),body,sizeof(body),true,false,0,&done);
    vfs_unlock(&vfs);CHECK(!e && done==sizeof(body));
    struct cache_completion state;CHECK(!cache_completion(&cache,&disk[0].dev,&state) && state.incomplete);
    disk[0].fail_flush=true;
    CHECK(cache_writeback_tick(&cache,fs_now_ms()+2000)==-FS_EIO);
    unsigned before=disk[0].flush_calls;
    CHECK(file_close(client,fd)==-EIO && !file_fd(client,fd));
    CHECK(w32_handle_close(client,win)==1117 && !w32_lookup(client_thread,win,W32_OBJ_FILE));
    CHECK(disk[0].flush_calls==before);
    CHECK(!cache_completion(&cache,&disk[0].dev,&state) && state.error==-FS_EIO && state.incomplete);
    puts("PASS VCACHE native/Win32 delayed close errors: no flush, consumed handles, sticky debt");
}
/* fx-vcachefix (B6 image 2bcc4822, acc-installer-cab-sfx/iexpress): an
 * installer starts its child in a temporary folder, waits for the process
 * handle, then deletes the marker, the program and the folder at once.
 * Windows signals the process object only after every handle is closed
 * and the address space is cleaned (Microsoft ExitProcess remarks, steps
 * 6-8). The child here ends with the folder as its current directory and
 * a write handle that denies delete still open, on a write-behind volume
 * (its last write accepted, not yet flushed). From the first wake after the
 * signal the waiter's DeleteFile access check, both deletes and the
 * RemoveDirectory must succeed on the production namespace and FAT. Before
 * the fix the signal came first: share check -EACCES (DeleteFile 32), the
 * folder -EBUSY (RemoveDirectory 170). */
static struct w32_object *exit_identity;
static unsigned exit_wakes;
static void exit_waiter(void)
{
    if (!exit_identity || !exit_identity->signalled || exit_wakes++) return;
    struct px_path r;
    vfs_lock(&vfs,0);
    int e=px_resolve_locked(space,space->root,"/CIF1.TMP/child.done",false,&r);
    if (!e) e=px_share_locked(r.node,4,0); /* files.c W32_F_DELETE: delete access against open handles */
    vfs_unlock(&vfs);
    if (e) { fprintf(stderr,"fx-vcachefix: DeleteFile of the child's file at its signal: %d\n",e); CHECK(false); }
    CHECK(!remove_path_native("/CIF1.TMP/child.done",false));
    CHECK(!remove_path_native("/CIF1.TMP/child.exe",false));
    e=remove_path_native("/CIF1.TMP",true);
    if (e) { fprintf(stderr,"fx-vcachefix: RemoveDirectory of the child's folder at its signal: %d\n",e); CHECK(false); }
}
static void exit_release_folder(void)
{
    CHECK(!make_dir("/CIF1.TMP"));
    int fd=file_open(client,"/CIF1.TMP/child.exe",O_CREAT|O_EXCL|O_RDWR,0666); CHECK(fd>=0);
    CHECK(io(fd,"MZ child program",16,true,false,0)==16 && !file_close(client,fd));
    struct process *child; struct proc_thread *ct=make_process(proc_supervisor(),&child);
    ct->task->state=T_RUNNING;
    child->cwd=space->root;px_retain(child->cwd);child->cwd_retain=px_retain;child->cwd_release=px_release;
    CHECK(!w32_process_init(child));
    CHECK(!px_chdir(child,"/CIF1.TMP")); /* CreateProcess lpCurrentDirectory: the temporary tree */
    /* CreateFile(child.done, GENERIC_WRITE, share 0): the Win32 description
     * as files.c builds it, left open at exit. */
    int cfd=file_open(child,"/CIF1.TMP/child.done",O_CREAT|O_RDWR,0666); CHECK(cfd>=0);
    struct file_description *d=file_fd(child,cfd); CHECK(d);
    d->win32=true; d->lock_owner=(struct vfs_lock_owner){VFS_OWNER_WIN32,child->pid};
    d->share_access=2; d->deny=7;
    size_t done=0; vfs_lock(&vfs,0);
    int e=file_io_locked(d,"child completed\r\n",17,true,false,0,&done);
    vfs_unlock(&vfs); CHECK(!e && done==17);
    struct w32_object *o=w32_object_new(W32_OBJ_FILE); CHECK(o);
    d->object.retain(&d->object); o->u.file.description=d; o->signalled=true;
    uint32_t h=0; CHECK(!w32_handle_install(child,o,~0u,false,&h)); w32_release(o);
    CHECK(!file_close(child,cfd));
    struct cache_completion state; CHECK(!cache_completion(&cache,&disk[0].dev,&state) && state.incomplete);
    vfs_lock(&vfs,0);
    struct px_path r; CHECK(!px_resolve_locked(space,space->root,"/CIF1.TMP/child.done",false,&r));
    CHECK(px_share_locked(r.node,4,0)==-EACCES); /* in use while the child runs */
    vfs_unlock(&vfs);
    CHECK(remove_path_native("/CIF1.TMP",true)==-EBUSY);
    exit_identity=child->w32->identity; w32_retain(exit_identity); exit_wakes=0;
    on_kwait_wake=exit_waiter;
    stop_collect(child);
    on_kwait_wake=0;
    CHECK(exit_identity->signalled && exit_identity->exit_code==37 && exit_wakes);
    w32_release(exit_identity); exit_identity=0;
    struct px_path gone; CHECK(resolve_path("/CIF1.TMP",&gone)==-ENOENT);
    g_current=client_thread->task;
    puts("PASS fx-vcachefix process end: on a write-behind volume the waiter deletes the child's files and "
         "folder at the signal (handles closed, current directory released first)");
}
int main(int argc,char **argv)
{
    CHECK(argc==2); ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram);
    controller.state=T_RUNNING;g_current=&controller;proc_init();
    for (unsigned which=0;which<5;which++) {
        close_policy=system_perf_default();
        close_policy.disable_write_behind=which<3; /* retain write-through final-publication fault cases */
        CHECK(!fake_open(&disk[0],argv[1]));disk[0].undo_enabled=true;
        CHECK(!cache_init(&cache,0));vfs_init(&vfs);
        CHECK(!fat_mount(&volumes[0],&cache,&disk[0].dev,0,disk[0].dev.capacity,true));
        CHECK(!vfs_attach(&vfs,2,&volumes[0]) && !files_attach(&vfs,&space));
        client_thread=make_process(proc_supervisor(),&client);g_current=client_thread->task;g_current->state=T_RUNNING;
        client->cwd=space->root;px_retain(client->cwd);client->cwd_retain=px_retain;client->cwd_release=px_release;
        CHECK(!w32_process_init(client));
        inject_close=which==1;
        unsigned descriptions=file_description_count(),flushes=disk[0].flush_calls;
        if (which<2) close_save_shell(inject_close?1117:0);
        else if (which==2) duplicate_retirement();
        else if (which==3) delayed_retirement();
        else exit_release_folder();
        CHECK(!w32_lookup(client_thread,saved_handle,W32_OBJ_FILE));
        CHECK(w32_handle_close(client,saved_handle)==6);
        CHECK(file_description_count()==descriptions && !client->w32->handles);
        if (which && which<3) CHECK(volumes[0].readonly && disk[0].flush_calls>flushes);
        w32_process_cleanup(client);stop_collect(client);
        CHECK(!w32_accounts.objects && !w32_accounts.handles && !w32_accounts.metadata_bytes);
        vfs_destroy(&vfs);cache_destroy(&cache);fake_reset(&disk[0]);fake_close(&disk[0]);
        CHECK(!pages_used && heap_blocks==1);
    }
    free(ram);
    puts("PASS final-close publication: FAT flush failure -> CloseHandle ERROR_IO_DEVICE -> Save HRESULT; duplicate defers retirement; handles/descriptions released on success and failure");
    return 0;
}

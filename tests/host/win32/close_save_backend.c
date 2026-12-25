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
/* Process identity now snapshots creation/exit time. The file-close fixture
 * supplies the same monotonic clock as its other modelled services. */
uint64_t w32_system_time(void) { return 116444736000000000ULL + g_ticks * 10000u; }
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
/* fx-dosclose: on a write-behind volume whose lazy write failed, the device's
 * error reaches only the close of a description whose own change was not
 * durable when it failed, and only once (vfs_description_delayed_locked);
 * unrelated closes on the same volume succeed, the owner's handle is retired,
 * nothing keeps the file in use, and the device keeps its error (ScanDisk). */
static uint32_t dosclose_w32_open(const char *path)
{
    int fd=file_open(client,path,O_CREAT|O_TRUNC|O_RDWR,0666); CHECK(fd>=0);
    struct file_description *d=file_fd(client,fd);
    struct w32_object *o=w32_object_new(W32_OBJ_FILE); CHECK(o);
    d->object.retain(&d->object); o->u.file.description=d;
    CHECK(!file_close(client,fd));
    uint32_t h=0; CHECK(!w32_handle_install(client,o,~0u,false,&h)); w32_release(o);
    return h;
}
static struct file_description *dosclose_w32_description(uint32_t h)
{
    struct w32_object *o=w32_lookup(client_thread,h,W32_OBJ_FILE); CHECK(o);
    return o->u.file.description;
}
static void dosclose_w32_write(uint32_t h,const char *text)
{
    size_t done=0; vfs_lock(&vfs,0);
    int e=file_io_locked(dosclose_w32_description(h),(void *)text,strlen(text),true,false,0,&done);
    vfs_unlock(&vfs); CHECK(!e && done==strlen(text));
}
static void delayed_owner(void)
{
    /* Before the failure: note.txt created (native, read/write, never
     * written) and keep.txt written by Win32 and flushed (FlushFileBuffers):
     * both durable. After it: lost.txt written by Win32, bytes in VCACHE. */
    int note=file_open(client,"/note.txt",O_CREAT|O_RDWR,0666); CHECK(note>=0);
    uint32_t keep=dosclose_w32_open("/keep.txt"); dosclose_w32_write(keep,"durable before the failure");
    vfs_lock(&vfs,0); CHECK(!file_sync_locked(dosclose_w32_description(keep))); vfs_unlock(&vfs);
    uint32_t lost=dosclose_w32_open("/lost.txt"); dosclose_w32_write(lost,"accepted, then lost by the lazy writer");
    struct cache_completion state;
    CHECK(!cache_completion(&cache,&disk[0].dev,&state) && state.incomplete && !state.error);
    disk[0].fail_flush=true;
    CHECK(cache_writeback_tick(&cache,fs_now_ms()+600000)==-FS_EIO);
    CHECK(!cache_completion(&cache,&disk[0].dev,&state) && state.error==-FS_EIO);
    /* Unrelated closes on the failed volume succeed. */
    int e=w32_handle_close(client,keep);
    if (e) fprintf(stderr,"fx-dosclose: CloseHandle of the flushed (unrelated) file: %d\n",e);
    CHECK(!e && !w32_lookup(client_thread,keep,W32_OBJ_FILE));
    e=file_close(client,note);
    if (e) fprintf(stderr,"fx-dosclose: close of the unwritten read/write (unrelated) file: %d\n",e);
    CHECK(!e && !file_fd(client,note));
    /* The owner's CloseHandle reports ERROR_IO_DEVICE and retires the handle. */
    CHECK(w32_handle_close(client,lost)==1117 && !w32_lookup(client_thread,lost,W32_OBJ_FILE));
    /* DeleteFile/MoveFile: lost.txt is in use by nobody (the share check of
     * files.c W32_F_DELETE passes); the volume's recorded error refuses the
     * change itself, never a sharing violation. */
    struct px_path r; vfs_lock(&vfs,0);
    CHECK(!px_resolve_locked(space,space->root,"/lost.txt",false,&r) && !px_share_locked(r.node,4,0));
    vfs_unlock(&vfs);
    e=remove_path_native("/lost.txt",false); CHECK(e && e!=-EACCES && e!=-EBUSY);
    e=rename_path("/keep.txt","/kept.txt"); CHECK(e && e!=-EACCES && e!=-EBUSY);
    CHECK(!cache_completion(&cache,&disk[0].dev,&state) && state.error==-FS_EIO && state.incomplete);
    puts("PASS fx-dosclose Win32/native: after a failed lazy write only the owner's CloseHandle reports (1117) "
         "and retires; flushed and unwritten closes succeed; nothing in use; device error kept");
}
/* fx-dosclose round 2 (Windows 98 model): with the storage service's write-
 * fault policy the volume survives a lazy-write failure. One data sector of
 * lost.txt never takes a write; the cache records the hard error in FAT[1]
 * (Windows 98 Resource Kit ch. 10, wrkc10_1.htm: the error flag runs ScanDisk
 * with a surface scan at the next start), retries, abandons the sector,
 * and keeps the volume writable. Only the owner's CloseHandle reports 1117;
 * DeleteFile/MoveFile (the native remove/rename they call) succeed for the
 * owner's and unrelated files. On round 1 sources the volume is revoked and
 * the remove/rename checks fail. */
static void delayed_owner_survives(void)
{
    int note=file_open(client,"/note.txt",O_CREAT|O_RDWR,0666); CHECK(note>=0);
    uint32_t keep=dosclose_w32_open("/keep.txt"); dosclose_w32_write(keep,"durable before the failure");
    vfs_lock(&vfs,0); CHECK(!file_sync_locked(dosclose_w32_description(keep))); vfs_unlock(&vfs);
    uint32_t lost=dosclose_w32_open("/lost.txt"); dosclose_w32_write(lost,"accepted, then lost by the lazy writer");
    struct fat_entry entry=dosclose_w32_description(lost)->node->entry; CHECK(entry.first>=2);
    struct cache_completion state;
    CHECK(!cache_completion(&cache,&disk[0].dev,&state) && state.incomplete && !state.error);
    disk[0].fail_write=volumes[0].data_sector+(uint64_t)(entry.first-2)*volumes[0].spc;
    CHECK(cache_writeback_tick(&cache,fs_now_ms()+600000)==-FS_EIO);
    for (unsigned i=2;i<=4;i++) (void)cache_writeback_tick(&cache,fs_now_ms()+600000u*i);
    bool revoked=volumes[0].readonly;
    if (revoked) fprintf(stderr,"fx-dosclose round 2: volume revoked after the lazy-write failure (ro_reasons=%#x)\n",volumes[0].ro_reasons);
    int e=w32_handle_close(client,keep);
    if (e) fprintf(stderr,"fx-dosclose round 2: CloseHandle of the flushed (unrelated) file: %d\n",e);
    CHECK(!e && !w32_lookup(client_thread,keep,W32_OBJ_FILE));
    CHECK(!file_close(client,note) && !file_fd(client,note));
    CHECK(w32_handle_close(client,lost)==1117 && !w32_lookup(client_thread,lost,W32_OBJ_FILE));
    e=remove_path_native("/lost.txt",false);
    if (e) fprintf(stderr,"fx-dosclose round 2: DeleteFile of the owner's file: %d\n",e);
    CHECK(!e);
    e=rename_path("/keep.txt","/kept.txt");
    if (e) fprintf(stderr,"fx-dosclose round 2: MoveFile of the unrelated file: %d\n",e);
    CHECK(!e);
    e=remove_path_native("/note.txt",false); CHECK(!e);
    struct px_path r; CHECK(resolve_path("/lost.txt",&r)==-ENOENT && !resolve_path("/kept.txt",&r));
    CHECK(!volumes[0].readonly && !(volumes[0].ro_reasons&FAT_RO_WRITE_ERROR));
#ifdef CACHE_WRITE_ATTEMPTS
    struct cache_fault_state faults; CHECK(!cache_fault_state(&cache,&disk[0].dev,&faults));
    CHECK(faults.marked && faults.lost==1 && !cache_error(&cache,&disk[0].dev));
#endif
    disk[0].fail_write=UINT64_MAX;
    puts("PASS fx-dosclose round 2 Win32/native: volume writable after the lazy-write failure (hard error in FAT[1]); "
         "owner's CloseHandle 1117 once, unrelated closes clean; DeleteFile/MoveFile of owner and unrelated files succeed");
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
    for (unsigned which=0;which<7;which++) {
        close_policy=system_perf_default();
        close_policy.disable_write_behind=which<3; /* retain write-through final-publication fault cases */
        CHECK(!fake_open(&disk[0],argv[1]));disk[0].undo_enabled=true;
        CHECK(!cache_init(&cache,0));vfs_init(&vfs);
#ifdef CACHE_WRITE_ATTEMPTS
        cache.write_faults=which==6; /* fx-dosclose round 2: the storage service's policy */
#endif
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
        else if (which==4) exit_release_folder();
        else if (which==5) delayed_owner();
        else delayed_owner_survives();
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

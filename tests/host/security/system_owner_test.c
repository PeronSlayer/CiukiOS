#include "../boot_buffers_fixture.h"
/* sec-own (H15): the system volume's OWNER binding with the production
 * ACCOUNT service end to end. The kernel half is production code on the
 * kernel host harness (credentials, roles, service channels, PID 1's
 * owner_service_poll, the real FAT32/VFS backend, policy binding); the
 * ACCOUNT half is the sealed service's production server, kernel adapter,
 * first-boot adapter and kernel OWNER adapter (owner_kernel.c). Only the
 * native file binding of ACCOUNT's protected storage and of the adapter's
 * tree access are harness tables over the same mounted volume (the image
 * binds them to the native file API: storage_posix.c, tree_posix.c).
 * The volume comes from scripts/build_image.py's ready provisioning.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_DESKTOP_HOST_MAIN system_owner_unused_desktop_main
#define CIUKI_DESKTOP_REAL_VFS
#include "../proc/desktop_test.c"
#include "../fs/fake.h"
#include <ciuki/blkpart.h>
#include "../../../src/kernel/fs/partition.h"
#include "../../../src/kernel/fs/owner_internal.h"
#include "../../../src/kernel/fs/owner_vfs.h"
#include "../../../src/kernel/fs/owner_channel.h"
#include "../../../src/kernel/fs/owner_system.h"
#include "../../../src/kernel/fs/security_policy.h"
#include "accounts.h"
#include "profile_names.h"
#include "kernel_adapter.h"
#include "kernel_sys.h"
#include "production.h"
#include "server.h"

#define U_ARGS (CIUKI_IMAGE_BASE + PAGE_SIZE + 0x100)
#define U_OUT (U_ARGS + 0x100)
#define U_IN (U_ARGS + 0x200)
#define U_MSG (U_ARGS + 0x300)

/* ---- kernel_sys.h bound to the harness: the service acts as ACCOUNT ---- */
static struct proc_thread *account_thread;
static unsigned entropy_counter, owner_polls, entropy_unready;
static unsigned entropy_calls, entropy_fail_call, entropy_fail_count, sid_creations;
static unsigned current_owner_op, fail_tree_op, fail_tree_at, tree_calls, tree_fail_count;
static unsigned generation_refusals, orphan_refusals;
static unsigned binding_refusals;
static unsigned recovery_refusals, publication_refusals, publication_lookups, owner_opens;
static bool refuse_rename, refuse_barrier;
static unsigned publication_fail_at=1;
static bool refuse_publication_barrier;
static int publication_error=-EAGAIN;
static bool publishing, fail_frame;
static struct acct_store *frame_store;
static enum acct_boot_step frame_step;
static uint8_t refused_intent_digest[32];
static size_t refused_intent_bytes;
static unsigned intent_attempts;
static bool partial_intent;
static int binding_error=-EAGAIN;
static int (*production_binding)(void *, uint64_t, uint32_t, char[64], struct acct_owner_binding *);
static int retry_binding(void *ctx, uint64_t volume, uint32_t uid, char root[64], struct acct_owner_binding *b)
{
    int e=production_binding(ctx,volume,uid,root,b);
    if (!e && binding_refusals) { binding_refusals--; return binding_error; }
    return e;
}
static struct owner_store *live_owner;
static int (*backend_tree)(void *, uint64_t, uint32_t, uint8_t[32]);
static int (*backend_current)(void *, uint64_t *, uint8_t[32]);
static int (*backend_publish)(void *, const struct owner_request *, struct owner_record *);
static int (*backend_barrier)(void *);
static int retry_tree(void *ctx, uint64_t g, uint32_t uid, uint8_t digest[32])
{
    int e=backend_tree(ctx,g,uid,digest);
    if (!e && recovery_refusals) { recovery_refusals--; return -EAGAIN; }
    if (!e && current_owner_op==fail_tree_op && ++tree_calls>=fail_tree_at && tree_fail_count) {
        tree_fail_count--; return -EAGAIN;
    }
    return e;
}
static int retry_current(void *ctx, uint64_t *g, uint8_t digest[32])
{
    int e=backend_current(ctx,g,digest);
    if (!e && current_owner_op==OWNER_RESERVE && generation_refusals) {
        generation_refusals--; (*g)++; /* real reserve_batch generation refusal */
    }
    return e;
}
static int retry_publish(void *ctx, const struct owner_request *q, struct owner_record *r)
{
    publishing=true; int e=backend_publish(ctx,q,r); publishing=false;
    if (!e && refuse_publication_barrier) { refuse_publication_barrier=false; refuse_barrier=true; }
    return e;
}
int __real_vfs_stat(struct vfs_table *, const char *, struct fat_entry *);
int __wrap_vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *entry)
{
    if (publishing && strstr(path,"/Windows/Profiles/")) {
        publication_lookups++;
        if (publication_refusals && publication_lookups>=publication_fail_at) {
            publication_refusals--; return publication_error;
        }
    }
    return __real_vfs_stat(t,path,entry);
}
int __real_vfs_rename(struct vfs_table *, const char *, const char *);
int __wrap_vfs_rename(struct vfs_table *t, const char *from, const char *to)
{
    if (publishing && refuse_rename) { refuse_rename=false; return -EAGAIN; }
    return __real_vfs_rename(t,from,to);
}
static int retry_barrier(void *ctx)
{
    if (refuse_barrier) { refuse_barrier=false; return -EAGAIN; }
    return backend_barrier(ctx);
}
/* Install BEFORE owner_open so mount-time recovery uses the same hooks.
 * Protocol, tree walk, publication and recovery all remain production code. */
int __real_owner_vfs_backend(struct owner_vfs *, struct vfs_table *, uint64_t,
                            const struct owner_account_evidence *, struct owner_backend *);
int __wrap_owner_vfs_backend(struct owner_vfs *b, struct vfs_table *t, uint64_t volume,
                            const struct owner_account_evidence *a, struct owner_backend *io)
{
    int e=__real_owner_vfs_backend(b,t,volume,a,io);
    if (!e) {
        backend_tree=io->tree; io->tree=retry_tree;
        backend_current=io->account_current; io->account_current=retry_current;
        backend_publish=io->publish; io->publish=retry_publish;
        backend_barrier=io->barrier; io->barrier=retry_barrier;
    }
    return e;
}
int __real_owner_open(struct owner_store *, const struct owner_backend *, const uint32_t[3], uint64_t, bool);
int __wrap_owner_open(struct owner_store *s, const struct owner_backend *io, const uint32_t sid[3], uint64_t volume, bool fresh)
{ live_owner=s; owner_opens++; return __real_owner_open(s,io,sid,volume,fresh); }
void *__real_acct_frame_alloc(const struct acct_kernel *, size_t);
void *__wrap_acct_frame_alloc(const struct acct_kernel *k, size_t bytes)
{
    if (fail_frame) {
        CHECK(bytes==ACCT_OWNER_BODY_MAX+ACCT_OWNER_REPLY_MAX);
        CHECK(frame_store && frame_store->firstboot_step==frame_step);
        fail_frame=false; return NULL;
    }
    return __real_acct_frame_alloc(k,bytes);
}
static struct process *account_process(void) { desktop_select(account_thread); return account_thread->process; }
int acct_sys_security(struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{
    struct process *p=account_process(); struct ciuki_security_args copy=*a;
    if (in) { CHECK(!ua_write(p->memory,U_IN,in,in_bytes)); copy.spawn_address=U_IN; }
    if (out) { copy.output_address=U_OUT; copy.output_bytes=out_bytes; }
    CHECK(!ua_write(p->memory,U_ARGS,&copy,64));
    struct trap_frame tf={.eax=101,.ebx=U_ARGS,.ecx=64};
    int e=proc_syscall(&tf);
    if (e) return e;
    CHECK(!ua_read(p->memory,&copy,U_ARGS,64));
    copy.spawn_address=a->spawn_address; copy.output_address=a->output_address; copy.output_bytes=a->output_bytes;
    *a=copy;
    if (out) CHECK(!ua_read(p->memory,out,U_OUT,out_bytes));
    return 0;
}
int acct_sys_channel_send(int fd, const struct ciuki_message *m)
{
    struct process *p=account_process();
    if (m->length>=64 && fs_rd32(m->data+12)==3) current_owner_op=fs_rd32(m->data+16);
    CHECK(!ua_write(p->memory,U_MSG,m,sizeof(*m)));
    return channel_send(p,fd,U_MSG,DONTWAIT);
}
int acct_sys_channel_recv(int fd, struct ciuki_message *m, int wait)
{
    (void)wait; struct process *p=account_process();
    int r=channel_recv(p,fd,U_MSG,DONTWAIT);
    if (r==1) CHECK(!ua_read(p->memory,m,U_MSG,sizeof(*m)));
    return r;
}
int acct_sys_close(int fd) { return desktop_close(account_process(),fd); }
/* While ACCOUNT waits, PID 1 runs its maintenance turn: one OWNER exchange. */
int acct_sys_wait_readable(const int *fds, unsigned count, unsigned timeout_ms)
{
    (void)fds; (void)timeout_ms;
    owner_service_poll(); owner_polls++; g_ticks+=1;
    return (int)count;
}
uint32_t acct_sys_pid(void) { return account_thread->process->pid; }
int acct_sys_pids(uint32_t *pids, unsigned capacity)
{
    unsigned n=0;
    for (unsigned i=1;i<CIUKI_PROCESS_MAX && n<capacity;i++) {
        struct process *p=proc_at_slot(i);
        if (p && p->state==PROC_LIVE) pids[n++]=p->pid;
    }
    return (int)n;
}
uint64_t acct_sys_monotonic_ms(void) { return g_ticks; }
int acct_sys_entropy(void *buffer, size_t bytes)
{ entropy_calls++;
  if (entropy_fail_call && entropy_calls>=entropy_fail_call && entropy_fail_count) { entropy_fail_count--; return -EAGAIN; }
  if (entropy_unready) { entropy_unready--; return -EAGAIN; }
  if (bytes==12) sid_creations++;
  uint8_t *b=buffer; for (size_t i=0;i<bytes;i++) b[i]=(uint8_t)(++entropy_counter*7u+1u); return 0; }
int acct_sys_boot_flags(uint32_t *flags) { *flags=0; return 0; }
int acct_sys_bootstrap_material(uint64_t volume, void *buffer, size_t bytes)
{ CHECK(volume); return acct_sys_entropy(buffer,bytes); }
int acct_sys_file_present(const char *path) { (void)path; return 0; }
static char refusals[32][128], promotion_line[128]; static unsigned refusal_count, promotion_logs;
void acct_sys_log(const char *line)
{
    if (strstr(line,"[accounts] first-boot step=")) {
        for (unsigned i=0;i<refusal_count;i++) CHECK(strcmp(refusals[i],line));
        CHECK(refusal_count<32 && strlen(line)<128);
        strcpy(refusals[refusal_count++],line);
    }
    if (strstr(line,"provisioning seed promoted retries=")) {
        CHECK(strlen(line)<sizeof(promotion_line)); strcpy(promotion_line,line); promotion_logs++;
    }
    printf("  [service] %s\n",line);
}

/* ---- native file bindings of the service over the mounted volume ---- */
static struct vfs *volume_vfs;
static struct vfs_table service_table;
static int native(const char *path, char out[FS_PATH_BYTES])
{
    size_t n=strlen(path);
    if (path[0]!='/' || n+3>FS_PATH_BYTES) return -EINVAL;
    out[0]='C'; out[1]=':'; memcpy(out+2,path,n+1); return 0;
}
static int make_parents(const char *path)
{
    char p[FS_PATH_BYTES]; memcpy(p,path,strlen(path)+1);
    for (char *s=p+3;(s=strchr(s,'/'));s++) { *s=0; int e=vfs_mkdir(&service_table,p,0); *s='/'; if (e && e!=-EEXIST) return e; }
    return 0;
}
static int t_stat(void *ctx, const char *path, int *directory, uint64_t *size)
{
    (void)ctx; char p[FS_PATH_BYTES]; int e=native(path,p); if (e) return e;
    struct fat_entry entry; e=vfs_stat(&service_table,p,&entry);
    if (e==-FS_ENOTDIR) e=-ENOENT;
    if (!e) { *directory=!!(entry.attr&FAT_ATTR_DIR); *size=*directory?0:entry.size; }
    return e;
}
static int t_mkdir(void *ctx, const char *path)
{ (void)ctx; char p[FS_PATH_BYTES]; int e=native(path,p); return e?e:vfs_mkdir(&service_table,p,0); }
static int t_list(void *ctx, const char *path, int (*each)(void *, const struct acct_tree_entry *), void *arg)
{
    (void)ctx; char p[FS_PATH_BYTES]; int e=native(path,p); if (e) return e;
    size_t n=strlen(p); if (n+3>=sizeof(p)) return -ENAMETOOLONG;
    memcpy(p+n,"/*",3);
    struct vfs_find find; struct fat_entry entry;
    int found=vfs_find_first(&service_table,p,FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&find,&entry);
    while (!found) {
        if (strcmp(entry.name,".") && strcmp(entry.name,"..")) {
            struct acct_tree_entry out; memset(&out,0,sizeof(out));
            if (strlen(entry.name)>=sizeof(out.name)) return -ENAMETOOLONG;
            strcpy(out.name,entry.name); out.directory=!!(entry.attr&FAT_ATTR_DIR); out.size=out.directory?0:entry.size;
            int r=each(arg,&out); if (r) return r;
        }
        found=vfs_find_next(&service_table,&find,&entry);
    }
    return found==-ENOENT?0:found;
}
static int t_read(void *ctx, const char *path, uint64_t offset, void *buffer, size_t bytes, size_t *done)
{
    (void)ctx; *done=0; char p[FS_PATH_BYTES]; int e=native(path,p); if (e) return e;
    int fd=vfs_open(&service_table,p,VFS_READ,VFS_DENY_NONE,0); if (fd<0) return fd;
    uint64_t at=0; e=vfs_seek(&service_table,fd,(int64_t)offset,VFS_SEEK_SET,&at);
    while (!e && *done<bytes) { size_t n=0; e=vfs_read(&service_table,fd,(uint8_t *)buffer+*done,bytes-*done,&n); if (!n) break; *done+=n; }
    int c=vfs_close(&service_table,fd); return e?e:c;
}
static int t_write(void *ctx, const char *path, uint64_t offset, const void *data, size_t bytes)
{
    (void)ctx; char p[FS_PATH_BYTES]; int e=native(path,p); if (e) return e;
    int fd=vfs_open(&service_table,p,offset?VFS_WRITE:VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0); if (fd<0) return fd;
    uint64_t at=0; e=offset?vfs_seek(&service_table,fd,(int64_t)offset,VFS_SEEK_SET,&at):0;
    size_t n=0; if (!e && bytes) e=vfs_write(&service_table,fd,data,bytes,&n);
    if (!e && n!=bytes) e=-EIO;
    int c=vfs_close(&service_table,fd); return e?e:c;
}
static int t_rename(void *ctx, const char *from, const char *to)
{
    (void)ctx; char a[FS_PATH_BYTES], b[FS_PATH_BYTES]; int e=native(from,a); if (!e) e=native(to,b); if (e) return e;
    struct fat_entry entry; if (!vfs_stat(&service_table,b,&entry)) return -EEXIST;
    e=vfs_rename(&service_table,a,b);
    /* The image's native rename (posixpath: fat_rename_replace) reserves a
     * new directory slot; the legacy vfs_rename renames in place and cannot
     * lengthen a name without free slots before it. Same outcome for a file. */
    if (e!=-FS_ENOSPC || vfs_stat(&service_table,a,&entry) || (entry.attr&FAT_ATTR_DIR)) return e;
    uint8_t *data=malloc(entry.size?entry.size:1); size_t got=0; CHECK(data);
    e=t_read(ctx,from,0,data,entry.size,&got);
    if (!e && got!=entry.size) e=-EIO;
    if (!e) e=t_write(ctx,to,0,data,got);
    if (!e) e=vfs_delete(&service_table,a);
    free(data); return e;
}
static int t_remove(void *ctx, const char *path)
{ (void)ctx; char p[FS_PATH_BYTES]; int e=native(path,p); return e?e:vfs_delete(&service_table,p); }
static int t_rmdir(void *ctx, const char *path)
{ (void)ctx; char p[FS_PATH_BYTES]; int e=native(path,p); return e?e:vfs_rmdir(&service_table,p); }
static int t_sync(void *ctx, const char *path) { (void)ctx; (void)path; return vfs_flush_drive(&service_table,2); }
/* img53L: the layout-1 allocation table (allocation_store.inc) asks the
 * tree for the actual FAT alias of a native root, as apps/accounts/
 * tree_posix.c does through ciuki_file_info_get: here the host FAT's own
 * alias. Layout-0 runs never ask. The link fixup is covered by its own
 * suite (test_link_fixup); the fixture has no links to fix. */
static int t_short_name(void *ctx, const char *path, uint8_t out[11])
{
    (void)ctx; char p[FS_PATH_BYTES]; int e=native(path,p); if (e) return e;
    struct fat_entry entry; e=vfs_stat(&service_table,p,&entry); if (e) return e;
    if (!(entry.attr&FAT_ATTR_DIR)) return -ENOTDIR;
    return acct_profile_short_raw(entry.alias[0]?entry.alias:entry.name,out)?0:-EIO;
}
static int t_profile_fixup(void *ctx, const char *root, const char *marker, size_t bytes)
{ (void)ctx; (void)root; (void)marker; (void)bytes; return 0; }
static const struct acct_tree_io service_tree={ NULL, t_stat, t_mkdir, t_list, t_read, t_write, t_rename, t_remove, t_rmdir, t_sync,
    t_short_name, t_profile_fixup };

/* acct_io: plain names below /System/Security or absolute staging names. */
static int io_path(const char *name, char out[FS_PATH_BYTES])
{
    if (name[0]=='/') return strncmp(name,"/System/Security/",17)?-EINVAL:native(name,out);
    if (strchr(name,'/')) return -EINVAL;
    char full[FS_PATH_BYTES]; int n=ksnprintf(full,sizeof(full),"/System/Security/%s",name);
    return n<0 || n>=(int)sizeof(full)?-ENAMETOOLONG:native(full,out);
}
static int io_read(void *ctx, const char *name, void *buffer, size_t capacity, size_t *bytes)
{
    (void)ctx; char p[FS_PATH_BYTES]; int e=io_path(name,p); if (e) return e;
    struct fat_entry entry; e=vfs_stat(&service_table,p,&entry); if (e==-FS_ENOTDIR) e=-ENOENT; if (e) return e;
    if (entry.size>capacity) return -EIO;
    size_t done=0; e=t_read(ctx,p+2,0,buffer,entry.size,&done);
    if (!e && done!=entry.size) e=-EIO;
    if (!e) *bytes=done;
    return e;
}
static int fail_manifest, fail_txn; /* one injected write failure each */
static int io_write(void *ctx, const char *name, const void *data, size_t bytes)
{
    (void)ctx; char p[FS_PATH_BYTES]; int e=io_path(name,p); if (e) return e;
    if (fail_manifest && strstr(name,"/manifest")) { fail_manifest=0; return -EIO; }
    if (fail_txn && !strcmp(name,"accounts.db.txn")) { fail_txn=0; return -EIO; }
    if (!strcmp(name,"accounts.db.txn")) {
        uint8_t digest[32]; sha256(data,bytes,digest);
        if (refused_intent_bytes) CHECK(bytes==refused_intent_bytes && !memcmp(digest,refused_intent_digest,32));
        if (orphan_refusals) {
            if (!refused_intent_bytes) { refused_intent_bytes=bytes; memcpy(refused_intent_digest,digest,32); }
            orphan_refusals--; intent_attempts++;
            if (partial_intent) CHECK(!t_write(ctx,p+2,0,data,bytes/2));
            return -EAGAIN;
        }
    }
    if (name[0]=='/' && (e=make_parents(p))) return e;
    return t_write(ctx,p+2,0,data,bytes);
}
static int io_flush(void *ctx, const char *name)
{
    (void)ctx; char p[FS_PATH_BYTES]; int e=io_path(name,p); if (e) return e;
    int fd=vfs_open(&service_table,p,VFS_READ,VFS_DENY_NONE,0); if (fd<0) return fd;
    e=vfs_commit(&service_table,fd); int c=vfs_close(&service_table,fd); return e?e:c;
}
static int io_barrier(void *ctx) { (void)ctx; return vfs_flush_drive(&service_table,2); }
static int io_rename(void *ctx, const char *from, const char *to)
{
    char a[FS_PATH_BYTES], b[FS_PATH_BYTES]; int e=io_path(from,a); if (!e) e=io_path(to,b); if (e) return e;
    return t_rename(ctx,a+2,b+2);
}
static int io_remove(void *ctx, const char *name)
{ (void)ctx; char p[FS_PATH_BYTES]; int e=io_path(name,p); return e?e:vfs_delete(&service_table,p); }

/* ---- fixture ---- */
static struct fake *sys_disk; static struct block_cache *sys_cache; static struct fat_volume *system_volume; static uint64_t volume_id;
/* fx-resizeowner: "disk.img@START@COUNT" mounts partition [START, +COUNT)
 * of a whole-disk image through the kernel's partition view (blkpart), at
 * file-system sector 0 like storage's mounts; a plain path is the volume. */
static struct blkpart sys_partition;
static void mount_image(const char *image)
{
    sys_disk=calloc(1,sizeof(*sys_disk)); sys_cache=calloc(1,sizeof(*sys_cache)); volume_vfs=calloc(1,sizeof(*volume_vfs)); system_volume=calloc(1,sizeof(*system_volume));
    CHECK(sys_disk && sys_cache && volume_vfs && system_volume);
    char path[512]; unsigned long long start=0, count=0;
    const char *at=strchr(image,'@');
    CHECK(strlen(image)<sizeof(path)); strcpy(path,image);
    if (at) { path[at-image]=0; CHECK(sscanf(at,"@%llu@%llu",&start,&count)==2 && start && count); }
    CHECK(!fake_open(sys_disk,path)); CHECK(!cache_init(sys_cache,0)); vfs_init(volume_vfs);
    struct blkdev *device=&sys_disk->dev;
    if (at) {
        struct partition part={.start=start,.count=count,.type=0x0c};
        CHECK(!blkpart_init(&sys_partition,&sys_disk->dev,&part)); device=blkpart_device(&sys_partition);
    }
    CHECK(!fat_mount(system_volume,sys_cache,device,0,device->capacity,true)); CHECK(!vfs_attach(volume_vfs,2,system_volume));
    CHECK(!vfs_table_init(volume_vfs,&service_table,2));
    /* scripts/build_image.py volume_identity: partition LBA 2048 << 32 | BPB serial. */
    volume_id=(uint64_t)2048<<32|system_volume->volume_serial; CHECK(system_volume->volume_serial);
}
static void unmount_image(void)
{
    vfs_table_destroy(&service_table); CHECK(!vfs_detach(volume_vfs,2)); vfs_destroy(volume_vfs); cache_destroy(sys_cache); fake_close(sys_disk);
    free(system_volume); free(volume_vfs); free(sys_cache); free(sys_disk);
}
static struct proc_thread *role_fixture(uint32_t role, struct process **out)
{
    CHECK(!proc_prepare(proc_supervisor(),out));
    CHECK(!security_role_prepare(proc_supervisor(),*out,role,security_role_image(role)));
    struct ciuki_file f=fixture_file(); struct proc_strings *s=proc_strings_new();
    CHECK(s && !proc_strings_add(s,"accounts",9,false)); CHECK(!prepare_image(*out,&f,s,0)); proc_strings_free(s);
    proc_publish(*out,0);
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) if (proc_thread_slot(i) && proc_thread_slot(i)->process==*out) return proc_thread_slot(i);
    CHECK(false); return 0;
}
static struct acct_server service_server;
static struct acct_owner_link owner_link;
/* fx-layout R3-5: the kernel's layout fact, owned by this harness (--wrap). */
static bool layout_fact;
bool __wrap_native_layout_active(void);
bool __wrap_native_layout_active(void) { return layout_fact; }
static struct acct_store service_tables(void)
{
    refusal_count=promotion_logs=0;
    struct acct_store tables; memset(&tables,0,sizeof(tables));
    CHECK(!acct_owner_kernel(&owner_link,&service_tree,&tables.owner));
    /* fx-layout R3-5: OWNER's IDENTITY reply carries the system volume's
     * layout to ACCOUNT on the role-bound link, and nothing else does. */
    layout_fact=true;
    CHECK(tables.owner.layout && tables.owner.layout(tables.owner.ctx)==1 && owner_link.identified && owner_link.layout==1);
    layout_fact=false;
    uint64_t v=0; uint32_t open=9; int identity=acct_owner_kernel_identity(&owner_link,&v,&open);
    if (identity) printf("identity=%d\n",identity);
    CHECK(!identity); CHECK(v==volume_id);
    CHECK(tables.owner.layout(tables.owner.ctx)==0 && !owner_link.layout);
    tables.volume=v;
    tables.io=(struct acct_io){ .ctx=NULL, .real=1, .read=io_read, .write=io_write, .flush=io_flush, .barrier=io_barrier,
        .rename=io_rename, .remove=io_remove };
    return tables;
}
static bool exists_at(const char *path) { int d=0; uint64_t s=0; return !t_stat(0,path,&d,&s); }
static struct security_subject admin1000={.credential={.version=1,.size=64,.uid=1000,.primary_gid=545,.group_count=2,.groups={544,545},.flags=1},.live=true};
static struct security_subject standard1001={.credential={.version=1,.size=64,.uid=1001,.primary_gid=545,.group_count=1,.groups={545},.flags=1},.live=true};
static struct security_subject guest501={.credential={.version=1,.size=64,.uid=501,.primary_gid=546,.group_count=1,.groups={546},.flags=1},.live=true};
static struct security_subject system0={.credential={.version=1,.size=64,.uid=0,.group_count=1,.groups={0}},.live=true};
/* Labels of the bound policy along a path of the system volume. */
static int label_of(const char *const *names, unsigned count, struct policy_label *out)
{
    struct policy_volume *p=volume_vfs->policy[2]; CHECK(p && p->owners);
    struct policy_label l; int e=policy_root(p,1,&l); if (e) return e;
    for (unsigned i=0;i<count;i++) {
        uint64_t locator=0;
        if (l.kind==POLICY_PROFILES || l.kind==POLICY_ROOT) {
            const struct owner_store *s=p->owners; unsigned total=l.kind==POLICY_PROFILES?s->profile_count:s->root_count;
            for (unsigned j=0;j<total;j++) {
                const struct owner_record *r=l.kind==POLICY_PROFILES?&s->profiles[j]:&s->roots[j];
                const char *leaf=strrchr(r->binding.path,'/')+1;
                if (path_equal(leaf,names[i])) locator=r->binding.locator;
            }
        }
        e=policy_child(p,&l,names[i],i+2,locator,&l); if (e) return e;
    }
    *out=l; return 0;
}

static void test_first_boot(void)
{
    /* Boot 1: the image's ready seed, no SID, no store: unmanaged, gated. */
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    CHECK(owner_system_state()==OWNER_SYSTEM_UNPROVISIONED && !volume_vfs->policy[2] && owner_system_volume()==volume_id);
    CHECK(owner_system_provisioning()); /* fx-acc28: no credential before the first batch */
    struct ciuki_security_profile profile; CHECK(owner_system_profile(1000,&profile)==-ENOENT);
    struct acct_store tables=service_tables();
    /* The gate: a RESERVE without the installation's SID evidence never
     * creates a store; a wrong volume is refused before anything else. */
    struct acct_owner_request q; memset(&q,0,sizeof(q)); q.sid[0]=7; q.sid[1]=8; q.sid[2]=9; q.count=1; q.volume=volume_id; q.transaction=1;
    memset(q.target_digest,1,32); memset(q.manifest_digest,2,32);
    q.bindings[0]=(struct acct_owner_binding){.uid=1000,.action=ACCT_OWNER_CREATE,.volume=volume_id}; strcpy(q.bindings[0].root,"/Windows/Profiles/u000003e8");
    uint8_t wire[ACCT_OWNER_BODY_MAX], reply[ACCT_OWNER_REPLY_MAX]; size_t n=0, got=0;
    CHECK(!acct_owner_encode(&q,ACCT_OWNER_RESERVE,wire,sizeof(wire),&n));
    CHECK(tables.owner.call(tables.owner.ctx,wire,n,reply,sizeof(reply),&got)==-EIO);
    CHECK(owner_system_state()==OWNER_SYSTEM_UNPROVISIONED && !exists_at("/System/Security/Owner/commit.1"));
    CHECK(tables.owner.root_occupied(tables.owner.ctx,volume_id+1,"/GAME")==-EACCES);
    uint64_t g=9; CHECK(!tables.owner.generation(tables.owner.ctx,&g) && !g);
    CHECK(!acct_owner_encode(&q,ACCT_OWNER_STATUS,wire,sizeof(wire),&n));
    CHECK(!tables.owner.call(tables.owner.ctx,wire,n,reply,sizeof(reply),&got) && got==96 && fs_rd32(reply+8)==OWNER_UNKNOWN);
    puts("H15 sec-own first boot: unprovisioned volume unmanaged, gate refuses a RESERVE without installation evidence, queries answer before any store PASS");

    /* An interrupted first batch: the installation SID intent is durable,
     * the staging manifest write fails before any OWNER record. The next boot
     * keeps that SID, the volume stays unprovisioned and the same SID is
     * promoted (contract 3.6 "Before SID persistence completes"/resume). */
    fail_manifest=1;
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1 && !service_server.service.available && service_server.firstboot_result==-EIO);
    CHECK(!fail_manifest && exists_at("/System/Security/machine.sid") && exists_at("/System/Security/bootstrap.sid"));
    CHECK(!exists_at("/System/Security/Owner/commit.1") && owner_system_state()==OWNER_SYSTEM_UNPROVISIONED && !volume_vfs->policy[2]);
    uint8_t sid_before[64], sid_after[64]; size_t sid_bytes=0;
    CHECK(!t_read(0,"/System/Security/machine.sid",0,sid_before,64,&sid_bytes) && sid_bytes==64);
    acct_server_close(&service_server);
    owner_system_detach(); CHECK(!owner_system_attach(volume_vfs,2,volume_id,false) && owner_system_state()==OWNER_SYSTEM_UNPROVISIONED);
    tables=service_tables();
    puts("H15 sec-own interrupted first batch: SID intent kept, no OWNER record, volume still unprovisioned at the next boot PASS");

    /* The production server: lease, open, first-boot promotion, migration. */
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    unsigned polls=owner_polls;
    /* A slow first boot waits under the same unpublished service lease. */
    entropy_unready=1;
    CHECK(!acct_server_open(&service_server,0) && service_server.firstboot_result==-EAGAIN && !entropy_unready);
    CHECK(!service_server.opened && owner_system_state()==OWNER_SYSTEM_UNPROVISIONED && owner_system_provisioning());
    CHECK(service_server.service.leased && service_server.kernel.leased);
    CHECK(!acct_server_open(&service_server,ACCT_SERVER_FIRSTBOOT_RETRY_MS-1));
    CHECK(acct_server_open(&service_server,ACCT_SERVER_FIRSTBOOT_RETRY_MS)==1 && service_server.service.available);
    CHECK(service_server.firstboot_result==ACCT_FIRSTBOOT_PROMOTED);
    printf("  owner exchanges for the first boot: %u\n",owner_polls-polls);
    CHECK(owner_system_state()==OWNER_SYSTEM_OPEN && volume_vfs->policy[2] && volume_vfs->policy[2]->lease);
    const struct acct_db *d=&service_server.service.db;
    CHECK(d->count==3 && d->origin==ACCT_READY && d->auto_logon_uid==1000 && d->generation==1);
    CHECK(d->records[0].uid==500 && d->records[0].flags==ACCT_BUILTIN && !strcmp(d->records[0].name,"CiukiAdministrator"));
    CHECK(d->records[1].uid==501 && d->records[1].flags==ACCT_BUILTIN && !strcmp(d->records[1].name,"Guest"));
    CHECK(d->records[2].uid==1000 && d->records[2].flags==(ACCT_ENABLED|ACCT_PASSWORD_SET|ACCT_READY_BLANK) &&
          d->records[2].groups==ACCT_ADMIN && !strcmp(d->records[2].name,"CiukiUser"));
    CHECK(acct_verify(&d->records[2],"") && !acct_verify(&d->records[2],"x"));
    CHECK(!t_read(0,"/System/Security/machine.sid",0,sid_after,64,&sid_bytes) && sid_bytes==64 && !memcmp(sid_before,sid_after,64));
    struct acct_bootstrap b; CHECK(!acct_boot_read(&service_server.service.store,&b) && b.state==ACCT_CONSUMED && b.volume==volume_id);
    /* fx-acc28: the seed is consumed, so a probe may issue its credential;
     * this boot's fresh store without a CONSUMED record still waits. */
    CHECK(!owner_system_provisioning());
    CHECK(!t_rename(0,"/System/Security/bootstrap.state","/System/Security/bootstrap.hold") && owner_system_provisioning());
    CHECK(!t_rename(0,"/System/Security/bootstrap.hold","/System/Security/bootstrap.state") && !owner_system_provisioning());
    puts("H15 fx-acc28 first boot: provisioning until bootstrap.state CONSUMED (UNPROVISIONED, entropy wait, fresh store without the record) PASS");
    CHECK(!exists_at("/System/Security/provision.seed") && exists_at("/System/Security/accounts.db") && exists_at("/System/Security/machine.sid"));
    /* OWNER: three committed private roots, published from staging. */
    struct owner_store *s=volume_vfs->policy[2]->owners;
    CHECK(s->ready && s->profile_count==3 && s->generation && !s->active && s->sid[0]==d->sid[0] && s->receipt_count==1);
    static const char *const roots[3]={"/Windows/Profiles/u000001f4","/Windows/Profiles/u000001f5","/Windows/Profiles/u000003e8"};
    for (unsigned i=0;i<3;i++) {
        char path[96]; CHECK(!strcmp(s->profiles[i].binding.path,roots[i]));
        ksnprintf(path,sizeof(path),"%s/Documents/Desktop",roots[i]); CHECK(exists_at(path));
        ksnprintf(path,sizeof(path),"%s/Settings",roots[i]); CHECK(exists_at(path));
        ksnprintf(path,sizeof(path),"%s/Start Menu/Programs/StartUp",roots[i]); CHECK(exists_at(path));
        /* fx-deskbasics: My Documents' media folders the desktop and Start menu open. */
        static const char *const media[]={"Pictures","Music","Videos"};
        for (unsigned k=0;k<3;k++) { ksnprintf(path,sizeof(path),"%s/Documents/%s",roots[i],media[k]); CHECK(exists_at(path)); }
    }
    char staged[96]; ksnprintf(staged,sizeof(staged),"/System/Security/Staging/g%016llx/p000003e8",(unsigned long long)d->generation);
    CHECK(!exists_at(staged) && !exists_at("/System/Security/accounts.db.txn"));
    /* ACCOUNT reads its bindings through OWNER's query operations. */
    char root[64]; struct acct_owner_binding binding;
    CHECK(!tables.owner.binding(tables.owner.ctx,volume_id,1000,root,&binding) && !strcmp(root,roots[2]) && binding.key && binding.generation);
    CHECK(tables.owner.binding(tables.owner.ctx,volume_id,1001,root,&binding)==-ENOENT);
    CHECK(tables.owner.root_occupied(tables.owner.ctx,volume_id,roots[2])==1 && !tables.owner.root_occupied(tables.owner.ctx,volume_id,"/Windows/Profiles/u000003e9"));
    uint64_t floor=9; unsigned receipts=0; CHECK(!tables.owner.checkpoint_floor(tables.owner.ctx,&floor,&receipts) && !floor && receipts==1);
    /* One receipt leaves no checkpoint candidate: SNAPSHOT says so, writes nothing. */
    uint8_t *image=malloc(ACCT_CHECKPOINT_MAX); size_t image_bytes=0; uint64_t next_floor=0; CHECK(image);
    CHECK(tables.owner.snapshot(tables.owner.ctx,d,service_server.service.store.high_generation,service_server.service.store.high_uid,
                                image,ACCT_CHECKPOINT_MAX,&image_bytes,&next_floor)==-EAGAIN && !exists_at("/System/Security/Owner/snapshot"));
    /* Transport of a candidate image through the SYSTEM-only snapshot file
     * (in-memory floor only; the durable store keeps floor 0). */
    uint64_t saved_floor=s->floor; s->floor=d->generation;
    CHECK(!tables.owner.snapshot(tables.owner.ctx,d,service_server.service.store.high_generation,service_server.service.store.high_uid,
                                 image,ACCT_CHECKPOINT_MAX,&image_bytes,&next_floor));
    CHECK(next_floor==d->generation && image_bytes==160+112*3+8+(160+128*3)+(96+32*3) && !memcmp(image,"CIUKIOCP",8) &&
          fs_rd32(image+8)==1 && fs_rd32(image+16)==3 && fs_rd32(image+20)==1 && exists_at("/System/Security/Owner/snapshot"));
    s->floor=saved_floor;
    free(image);
    CHECK(!tables.owner.recover_orphans(tables.owner.ctx,volume_id,0) && s->receipt_count==1);
    /* The interim session's profile is the committed descriptor. */
    CHECK(!owner_system_profile(1000,&profile) && !strcmp(profile.path,roots[2]) && profile.path_bytes==strlen(roots[2])+1);
    CHECK(!security_owner_verify(&profile));
    /* DOS saves of the machine store moved into the first administrator's profile. */
    CHECK(exists_at("/Windows/Profiles/u000003e8/Settings/DOS/G1K1LEGACY.COW") && !exists_at("/System/DOS/SAVES/G1K1LEGACY.COW"));
    int dir=0; uint64_t size=0; CHECK(!t_stat(0,"/Windows/Profiles/u000003e8/Settings/DOS/G1K1LEGACY.COW",&dir,&size) && !dir && size==4096);
    puts("H15 sec-own first boot: ready seed promoted through the kernel OWNER (CiukiUser blank admin, 500/501 disabled), three profiles published from staging, seed consumed, DOS saves migrated PASS");

    /* Bound policy: contract rule table on the managed system volume. */
    struct policy_volume *p=volume_vfs->policy[2]; struct policy_label l;
    CHECK(!label_of((const char *[]){"System","Security"},2,&l) && l.kind==POLICY_SECRET);
    CHECK(policy_check(p,&l,&admin1000,POLICY_READ)==-EACCES && !policy_check(p,&l,&system0,POLICY_READ|POLICY_WRITE));
    CHECK(!label_of((const char *[]){"Windows","Profiles","u000003e8"},3,&l) && l.kind==POLICY_PROFILE && l.uid==1000);
    CHECK(!policy_check(p,&l,&admin1000,POLICY_READ|POLICY_WRITE) && policy_check(p,&l,&standard1001,POLICY_READ)==-EACCES &&
          policy_check(p,&l,&guest501,POLICY_READ)==-EACCES);
    CHECK(!label_of((const char *[]){"Windows","Profiles","u000001f5"},3,&l) && l.kind==POLICY_PROFILE && l.uid==501);
    CHECK(!policy_check(p,&l,&guest501,POLICY_READ) && policy_check(p,&l,&standard1001,POLICY_READ)==-EACCES);
    CHECK(!label_of((const char *[]){"Games"},1,&l) && l.kind==POLICY_PUBLIC);
    CHECK(!policy_check(p,&l,&admin1000,POLICY_WRITE|POLICY_ADD) && policy_check(p,&l,&standard1001,POLICY_WRITE)==-EACCES &&
          !policy_check(p,&l,&guest501,POLICY_READ));
    CHECK(!label_of((const char *[]){"Documents"},1,&l) && l.kind==POLICY_SHARED && !policy_check(p,&l,&standard1001,POLICY_WRITE));
    CHECK(!label_of((const char *[]){"Windows","Profiles","stray"},3,&l) && l.kind==POLICY_DENY);
    /* A transaction in flight does not make committed labels unavailable. */
    s->busy=true; CHECK(!label_of((const char *[]){"Games"},1,&l) && !policy_check(p,&l,&admin1000,POLICY_READ)); s->busy=false;
    CHECK(!owner_vfs_reserved(p->lease,"/Windows/Profiles/u000003e8"));
    puts("H15 sec-own policy: /System/Security SYSTEM-only, private profiles (owner/admin), Guest's own profile, public root entries, shared /Documents, unmapped profile names denied, busy store keeps committed labels PASS");

    /* A later ownership batch (sec-user-04's account creation): CREATE plus
     * KEEP of the three committed bindings, empty KEEP staging, prune of the
     * finished first generation, one more receipt and owner generation. */
    struct acct_store *st=&service_server.service.store;
    struct acct_db next=*d; next.generation=st->high_generation+1; next.next_uid=1002; next.count=4;
    next.records[3]=(struct acct_record){.uid=1001,.groups=ACCT_STANDARD}; strcpy(next.records[3].name,"Alice");
    char first[96]; ksnprintf(first,sizeof(first),"/System/Security/Staging/g%016llx",(unsigned long long)d->generation);
    CHECK(exists_at(first));
    uint64_t owner_generation=s->generation;
    int committed=acct_store_commit(st,d,&next,NULL,0); if (committed) printf("second batch=%d\n",committed);
    CHECK(!committed);
    service_server.service.db=next; d=&service_server.service.db;
    CHECK(s->profile_count==4 && s->receipt_count==2 && s->generation>owner_generation && !s->active && !exists_at(first));
    CHECK(!strcmp(s->profiles[3].binding.path,"/Windows/Profiles/u000003e9") && exists_at("/Windows/Profiles/u000003e9/Documents"));
    for (unsigned i=0;i<3;i++) CHECK(s->profiles[i].binding.generation==owner_generation);
    CHECK(!label_of((const char *[]){"Windows","Profiles","u000003e9"},3,&l) && l.kind==POLICY_PROFILE && l.uid==1001);
    CHECK(!policy_check(p,&l,&standard1001,POLICY_WRITE) && !policy_check(p,&l,&admin1000,POLICY_READ) && policy_check(p,&l,&guest501,POLICY_READ)==-EACCES);
    CHECK(!tables.owner.binding(tables.owner.ctx,volume_id,1001,root,&binding) && !strcmp(root,"/Windows/Profiles/u000003e9"));
    puts("H15 sec-own second batch: CREATE beside KEEP of committed bindings through the kernel OWNER, finished staging pruned, new private profile labelled PASS");
    /* fx-ota ssh (second re-review): the kernel's own account lookup for a
     * remote administrator session reads the published accounts.db the
     * production ACCOUNT service just wrote, and agrees with the committed
     * OWNER evidence. Fails on 858dba02b (no such lookup). */
    uint32_t groups=0, flags=0;
    CHECK(!owner_system_account(1000,&groups,&flags) && groups==SECURITY_ACCOUNT_ADMIN && (flags&SECURITY_ACCOUNT_ENABLED));
    CHECK(!owner_system_account(500,&groups,&flags) && groups==SECURITY_ACCOUNT_ADMIN && !(flags&SECURITY_ACCOUNT_ENABLED));
    CHECK(!owner_system_account(501,&groups,&flags) && groups==4);
    CHECK(!owner_system_account(1001,&groups,&flags) && groups==2);
    CHECK(owner_system_account(1777,&groups,&flags)==-ENOENT && owner_system_account(0,&groups,&flags)==-ENOENT);
    s->busy=true; CHECK(owner_system_account(1000,&groups,&flags)==-EBUSY); s->busy=false;
    /* A published store older than the committed OWNER evidence is refused. */
    uint64_t committed_high=s->committed_accounts_high; s->committed_accounts_high=committed_high+1;
    CHECK(owner_system_account(1000,&groups,&flags)==-EIO); s->committed_accounts_high=committed_high;
    puts("fx-ota ssh H15 account lookup: the kernel reads accounts.db itself (enabled administrator, disabled administrator, Guest, standard, unknown), busy and rolled-back stores refused PASS");
    acct_server_close(&service_server);
}
static void test_reboot(void)
{
    owner_system_detach(); CHECK(!volume_vfs->policy[2] && owner_system_state()==OWNER_SYSTEM_NONE);
    /* Boot 2: machine.sid opens the same store; policy and lease bound at boot. */
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    CHECK(owner_system_state()==OWNER_SYSTEM_OPEN && volume_vfs->policy[2] && volume_vfs->policy[2]->owners->profile_count==4);
    CHECK(!owner_system_provisioning()); /* fx-acc28: a provisioned volume never waits */
    struct ciuki_security_profile profile; CHECK(!owner_system_profile(1000,&profile) && !security_owner_verify(&profile));
    struct acct_store tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available && service_server.firstboot_result==ACCT_FIRSTBOOT_NOTHING);
    CHECK(service_server.service.db.count==4 && service_server.service.db.records[2].uid==1000 && service_server.service.db.records[3].uid==1001);
    /* A seed restored after consumption is never replayed. */
    acct_server_close(&service_server);
    puts("H15 sec-own reboot: store reopened from the installation SID before any service, policy bound at boot, service opens without promotion PASS");
    owner_system_detach();
    /* Boot 3: an installation SID without its store is contradictory: no
     * store opens, the volume stays unmanaged, the service stays closed. */
    CHECK(!vfs_rename(&service_table,"C:/System/Security/Owner","C:/System/Security/Owner.moved"));
    CHECK(owner_system_attach(volume_vfs,2,volume_id,false)==-EIO && owner_system_state()==OWNER_SYSTEM_FAILED && !volume_vfs->policy[2]);
    tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(!acct_server_open(&service_server,0) && service_server.last_open_error<0);
    acct_server_close(&service_server);
    owner_system_detach();
    CHECK(!vfs_rename(&service_table,"C:/System/Security/Owner.moved","C:/System/Security/Owner"));
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false) && owner_system_state()==OWNER_SYSTEM_OPEN);
    owner_system_detach();
    puts("H15 sec-own contradiction: SID without OWNER store fails closed (volume unmanaged, service closed), restored store reopens PASS");
}
/* A first boot cut after OWNER's durable RESERVE and before ACCOUNT's
 * intent (second volume with the same ready provisioning). The next boot
 * opens the store and OWNER aborts the orphan from ACCOUNT's evidence (no
 * COMMIT_REQUIRED, contract 3.5). sec-sysvc (lead decision): because every
 * receipt was aborted before any batch committed, the recipe's uid 1000 may
 * be reserved again, so the installation opens at the next generation; the
 * aborted generation and transaction stay retired. A uid that was never
 * reserved, or any uid once a batch has committed, stays retired (H02). */
static void test_reserve_cut(void)
{
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false) && owner_system_state()==OWNER_SYSTEM_UNPROVISIONED);
    struct acct_store tables=service_tables();
    fail_txn=1;
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1 && !service_server.service.available && service_server.firstboot_result==-EIO && !fail_txn);
    CHECK(owner_system_state()==OWNER_SYSTEM_OPEN && volume_vfs->policy[2] && volume_vfs->policy[2]->owners->active);
    acct_server_close(&service_server);
    owner_system_detach(); CHECK(!owner_system_attach(volume_vfs,2,volume_id,false) && owner_system_state()==OWNER_SYSTEM_OPEN);
    const struct owner_store *o=volume_vfs->policy[2]->owners;
    CHECK(!o->active && !o->profile_count && o->receipt_count==1 && !o->generation && o->transaction_high==1 && o->uid_high==1001);
    CHECK(o->receipts[0]->state==OWNER_ABORTED);
    tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    int opened=acct_server_open(&service_server,0);
    if (opened!=1 || service_server.firstboot_result!=ACCT_FIRSTBOOT_PROMOTED)
        printf("  resume after the cut: open=%d available=%d firstboot=%d\n",opened,service_server.service.available,service_server.firstboot_result);
    CHECK(opened==1 && service_server.service.available && service_server.firstboot_result==ACCT_FIRSTBOOT_PROMOTED);
    const struct acct_db *d=&service_server.service.db;
    CHECK(d->count==3 && d->generation==2 && d->auto_logon_uid==1000 && d->records[2].uid==1000 && !strcmp(d->records[2].name,"CiukiUser"));
    struct acct_bootstrap b; CHECK(!acct_boot_read(&service_server.service.store,&b) && b.state==ACCT_CONSUMED && b.accounts_generation==2);
    CHECK(o->profile_count==3 && o->receipt_count==2 && o->receipts[0]->state==OWNER_ABORTED && o->receipts[1]->state==OWNER_COMMITTED);
    CHECK(o->generation && o->transaction_high==2 && o->uid_high==1001 && !o->active);
    CHECK(o->profiles[2].binding.uid==1000 && !strcmp(o->profiles[2].binding.path,"/Windows/Profiles/u000003e8"));
    CHECK(exists_at("/System/Security/accounts.db") && exists_at("/Windows/Profiles/u000003e8/Settings") && !exists_at("/System/Security/provision.seed"));
    acct_server_close(&service_server);
    /* The next boot reopens the published store; nothing is resumed again. */
    owner_system_detach(); CHECK(!owner_system_attach(volume_vfs,2,volume_id,false) && owner_system_state()==OWNER_SYSTEM_OPEN);
    o=volume_vfs->policy[2]->owners; CHECK(o->profile_count==3 && o->receipt_count==2);
    tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available && service_server.firstboot_result==ACCT_FIRSTBOOT_NOTHING);
    CHECK(service_server.service.db.generation==2);
    acct_server_close(&service_server);
    owner_system_detach();
    puts("H15 sec-sysvc cut after OWNER RESERVE: orphan aborted at the next boot, uid 1000 (only aborted reservations, nothing ever committed) reserved again, ready recipe promoted at generation 2, reboot opens without resume PASS");
}
static void test_transient_firstboot(const char *scenario)
{
    unsigned expected_retries=1;
    uint64_t expected_generation=1;
    const char *expected_step=NULL;
    if (!strcmp(scenario,"entropy-sid")) { entropy_fail_call=1; entropy_fail_count=1; expected_step="entropy-sid"; }
    else if (!strcmp(scenario,"entropy-salt")) { entropy_fail_call=2; entropy_fail_count=1; expected_step="entropy-salt"; }
    else if (!strcmp(scenario,"entropy-many")) { entropy_fail_call=1; entropy_fail_count=8; expected_retries=8; expected_step="entropy-sid"; }
    else if (!strcmp(scenario,"generation")) { generation_refusals=1; expected_generation=2; expected_step="reserve"; }
    else if (!strcmp(scenario,"binding")) { binding_refusals=1; expected_step="binding"; }
    else if (!strcmp(scenario,"orphan") || !strcmp(scenario,"orphan-many") || !strcmp(scenario,"intent-partial")) {
        orphan_refusals=!strcmp(scenario,"orphan-many")?OWNER_COMPACT_AT+8:1;
        if (!strcmp(scenario,"intent-partial")) { partial_intent=true; orphan_refusals=8; }
        expected_retries=orphan_refusals; expected_step="intent";
    } else if (!strcmp(scenario,"publish") || !strcmp(scenario,"publish-many")) {
        publication_refusals=!strcmp(scenario,"publish-many")?8:1;
        expected_retries=publication_refusals; expected_step="commit";
    } else if (!strncmp(scenario,"publish-proof-",14)) {
        CHECK(sscanf(scenario,"publish-proof-%u",&publication_fail_at)==1);
        CHECK(publication_fail_at>=1 && publication_fail_at<=6);
        publication_refusals=1; expected_step="commit";
    } else if (!strcmp(scenario,"allocation")) expected_retries=0;
    else {
        unsigned op=0,at=0,count=0;
        CHECK(sscanf(scenario,"tree-%u-%u-%u",&op,&at,&count)==3);
        CHECK((op==OWNER_RESERVE || op==OWNER_PREPARE || op==OWNER_COMMIT) && at && count);
        fail_tree_op=op; fail_tree_at=at; tree_fail_count=count; expected_retries=count;
        expected_step=op==OWNER_RESERVE?"reserve":op==OWNER_PREPARE?"prepare":"commit";
        if (op==OWNER_RESERVE) expected_generation+=count;
    }
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    struct acct_store tables=service_tables();
    if (binding_refusals) { production_binding=tables.owner.binding; tables.owner.binding=retry_binding; }
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    if (!strcmp(scenario,"allocation")) {
        static const enum acct_boot_step steps[]={ACCT_BOOT_RECOVER,ACCT_BOOT_PREPARE,
            ACCT_BOOT_COMMIT,ACCT_BOOT_ABORT,ACCT_BOOT_STATUS,ACCT_BOOT_CHECKPOINT,
            ACCT_BOOT_COMPACT,ACCT_BOOT_RESERVE};
        struct acct_owner_request q={0}; struct acct_owner_reply r={0};
        frame_store=&service_server.tables;
        unsigned polls=owner_polls;
        for (unsigned origin=0;origin<2;origin++) for (unsigned op=0;op<8;op++) {
            frame_store->firstboot_step=origin?ACCT_BOOT_RECOVER:ACCT_BOOT_PROMOTE;
            frame_step=steps[op]; fail_frame=true;
            CHECK(acct_owner_call(frame_store,op,&q,&r)==-ENOMEM);
            CHECK(!fail_frame && frame_store->firstboot_step==steps[op]);
            CHECK(owner_polls==polls);
        }
        frame_store=NULL;
    }
    uint8_t saved_sid[64]={0}, found_sid[64]; int have_sid=0; size_t bytes=0;
    struct owner_store *same_owner=NULL;
    uint32_t lease_generation=0;
    uint64_t sealed_transaction=0; uint8_t sealed_digest[32]={0};
    struct owner_record sealed_pending[OWNER_PROFILES];
    unsigned tries=0;
    for (;;) {
        /* Advance well beyond both RPC and ordinary-open retry deadlines:
         * elapsed time must never terminate first-boot progress. */
        uint64_t now=(uint64_t)tries*60000;
        int opened=acct_server_open(&service_server,now);
        CHECK(service_server.service.leased && service_server.kernel.leased);
        if (!lease_generation) lease_generation=service_server.kernel.generation;
        CHECK(lease_generation==service_server.kernel.generation);
        if (exists_at("/System/Security/machine.sid")) {
            CHECK(!t_read(0,"/System/Security/machine.sid",0,found_sid,64,&bytes) && bytes==64);
            if (!have_sid) { memcpy(saved_sid,found_sid,64); have_sid=1; }
            CHECK(!memcmp(saved_sid,found_sid,64));
        }
        if (volume_vfs->policy[2]) {
            struct owner_store *o=volume_vfs->policy[2]->owners;
            if (!same_owner) same_owner=o;
            CHECK(o==same_owner && o==live_owner && o->ready);
            if (o->active) {
                if (!sealed_transaction) {
                    sealed_transaction=o->active->transaction; memcpy(sealed_digest,o->active->body+128,32);
                    memcpy(sealed_pending,o->pending,sizeof(sealed_pending));
                }
                CHECK(sealed_transaction==o->active->transaction && !memcmp(sealed_digest,o->active->body+128,32));
                CHECK(!memcmp(sealed_pending,o->pending,sizeof(sealed_pending)));
                CHECK(o->receipt_count==1);
            }
        }
        if (opened) break;
        CHECK(service_server.firstboot_result==-EAGAIN && !service_server.opened && !service_server.service.available);
        CHECK(!acct_server_open(&service_server,now+ACCT_SERVER_FIRSTBOOT_RETRY_MS-1));
        CHECK(++tries<=expected_retries);
    }
    CHECK(tries==expected_retries && service_server.firstboot_retries==expected_retries);
    CHECK(!entropy_fail_count && !tree_fail_count && !generation_refusals && !orphan_refusals && !binding_refusals && !publication_refusals);
    CHECK(sid_creations==1 && have_sid && promotion_logs==1);
    char message[96];
    CHECK(refusal_count==(expected_step?1u:0u));
    if (expected_step) {
        snprintf(message,sizeof(message),"step=%s error=-11",expected_step);
        CHECK(strstr(refusals[0],message));
    }
    snprintf(message,sizeof(message),"promoted retries=%u",expected_retries); CHECK(strstr(promotion_line,message));
    CHECK(service_server.firstboot_result==ACCT_FIRSTBOOT_PROMOTED && service_server.service.available);
    const struct acct_db *d=&service_server.service.db;
    CHECK(d->count==3 && d->generation==expected_generation && d->auto_logon_uid==1000);
    CHECK(d->records[0].flags==ACCT_BUILTIN && d->records[1].flags==ACCT_BUILTIN && acct_verify(&d->records[2],""));
    struct acct_bootstrap b; CHECK(!acct_boot_read(&service_server.service.store,&b) && b.state==ACCT_CONSUMED && !memcmp(b.sid,d->sid,12));
    CHECK(!exists_at("/System/Security/provision.seed") && !exists_at("/System/Security/accounts.db.txn"));
    struct owner_store *o=volume_vfs->policy[2]->owners;
    CHECK(o->ready && o->profile_count==3 && !o->active && !memcmp(o->sid,d->sid,12));
    CHECK(o->transaction_high==expected_generation && service_server.service.store.high_generation==expected_generation);
    for (unsigned i=0;i<3;i++) {
        char path[96]; snprintf(path,sizeof(path),"%s/Settings",o->profiles[i].binding.path); CHECK(exists_at(path));
        snprintf(path,sizeof(path),"%s/Documents/Desktop",o->profiles[i].binding.path); CHECK(exists_at(path));
    }
    CHECK(o->receipt_count==1 && o->receipts[0]->state==OWNER_COMMITTED);
    if (refused_intent_bytes) CHECK(intent_attempts==expected_retries && sealed_transaction==1);
    if (!strncmp(scenario,"publish",7)) CHECK(publication_lookups>=expected_retries+6 && sealed_transaction==1);
    acct_server_close(&service_server);
    if (!strcmp(scenario,"binding")) {
        /* A permanent missing binding must not become the ENOENT sentinel
         * for an unprovisioned installation. Restore the query and reopen
         * against this same attached OWNER after proving fail-closed open. */
        binding_error=-ENOENT; binding_refusals=1;
        CHECK(acct_service_open(&service_server.service,&service_server.tables,0)==-EIO);
        CHECK(!binding_refusals && !service_server.service.leased && !service_server.kernel.leased);
        CHECK(!service_server.service.available && o==live_owner && o->ready);
        CHECK(!acct_service_open(&service_server.service,&service_server.tables,0) && service_server.service.available);
        CHECK(sid_creations==1);
        acct_service_close(&service_server.service);
    }
    /* First detach happens only after complete publication in this session. */
    owner_system_detach(); CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0));
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available);
    CHECK(service_server.firstboot_result==ACCT_FIRSTBOOT_NOTHING && service_server.service.db.generation==expected_generation);
    CHECK(!t_read(0,"/System/Security/machine.sid",0,found_sid,64,&bytes) && bytes==64 && !memcmp(saved_sid,found_sid,64));
    CHECK(sid_creations==1);
    acct_server_close(&service_server); owner_system_detach();
    printf("H15 sec-firstboot %s: same-session promotion, one SID, profiles published, retired G preserved, reboot clean PASS\n",scenario);
}
static void test_recovery_firstboot(const char *scenario)
{
    bool closing=!strcmp(scenario,"recovery-close");
    bool orphan=closing || !strcmp(scenario,"orphan-tree") || !strcmp(scenario,"recovery-persist");
    bool persistence=!strcmp(scenario,"recovery-persist");
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    struct acct_store tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    if (closing) orphan_refusals=1;
    else if (orphan) fail_txn=1;
    else { fail_tree_op=OWNER_COMMIT; fail_tree_at=1; tree_fail_count=1; }
    int opened=acct_server_open(&service_server,0);
    CHECK(orphan && !closing?opened==1 && service_server.firstboot_result==-EIO:!opened && service_server.firstboot_result==-EAGAIN);
    if (closing) CHECK(service_server.service.store.pending_intent);
    CHECK(live_owner->active && live_owner->ready && live_owner->receipt_count==1);
    uint8_t sid[64], found[64], digest[32]; size_t bytes=0;
    CHECK(!t_read(0,"/System/Security/machine.sid",0,sid,64,&bytes) && bytes==64);
    memcpy(digest,live_owner->active->body+128,32);
    acct_server_close(&service_server);
    CHECK(!service_server.service.store.pending_intent && !service_server.kernel.allocations);
    /* A closed process has no live sealed bytes; reboot must abort the orphan
     * rather than reuse its retired generation. */
    refused_intent_bytes=0;
    owner_system_detach();
    unsigned opens=owner_opens;
    /* This refusal must occur INSIDE owner_open, before service binding. */
    fail_tree_op=0; current_owner_op=0;
    /* Each unopened ACCOUNT turn queries generation in migration preparation
     * before asking for orphan/intent recovery. Refuse both reads twice. */
    if (persistence) refuse_barrier=true; else recovery_refusals=5;
    CHECK(owner_system_attach(volume_vfs,2,volume_id,false)==-EAGAIN);
    CHECK(owner_opens==opens+1 && !volume_vfs->policy[2]);
    if (persistence) {
        CHECK(!refuse_barrier && owner_system_state()==OWNER_SYSTEM_FAILED && !live_owner->ready);
        tables=service_tables();
        CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
        CHECK(!acct_server_open(&service_server,0) && !service_server.service.available);
        CHECK(service_server.last_open_error==-EIO && owner_opens==opens+1);
        acct_server_close(&service_server); owner_system_detach();
        CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    } else {
        CHECK(recovery_refusals==4 && owner_system_state()==OWNER_SYSTEM_RECOVERING);
        CHECK(live_owner->ready && live_owner->active && !memcmp(digest,live_owner->active->body+128,32));
        CHECK(live_owner->active->state==(orphan?OWNER_RESERVED:OWNER_PREPARED));
        CHECK(((struct owner_vfs *)live_owner->io.ctx)->sealed_g==live_owner->active->transaction);
    }
    tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    struct owner_store *same=live_owner;
    struct owner_receipt *receipt=live_owner->active;
    struct owner_record pending[OWNER_PROFILES]; memcpy(pending,live_owner->pending,sizeof(pending));
    uint64_t sequence=live_owner->sequence;
    unsigned tries=0;
    while (!acct_server_open(&service_server,(uint64_t)tries*60000)) {
        CHECK(!persistence && ++tries<=2 && owner_system_state()==OWNER_SYSTEM_RECOVERING);
        CHECK(owner_opens==opens+1 && live_owner==same && live_owner->ready && live_owner->active==receipt);
        CHECK(live_owner->sequence==sequence && !memcmp(pending,live_owner->pending,sizeof(pending)));
        CHECK(!volume_vfs->policy[2] && !service_server.opened && !service_server.service.available);
        struct ciuki_security_profile profile; CHECK(owner_system_profile(1000,&profile)==-ENOENT);
        CHECK(service_server.firstboot_result==-EAGAIN);
        CHECK(!memcmp(digest,live_owner->active->body+128,32));
    }
    CHECK(tries==(persistence?0u:2u) && !recovery_refusals);
    CHECK(owner_system_state()==OWNER_SYSTEM_OPEN && service_server.service.available && sid_creations==1);
    CHECK(live_owner==same && live_owner->ready && !live_owner->active && live_owner->profile_count==3);
    CHECK(live_owner->receipt_count==(orphan?2u:1u));
    if (orphan) CHECK(live_owner->receipts[0]->state==OWNER_ABORTED && live_owner->receipts[1]->state==OWNER_COMMITTED);
    else CHECK(live_owner->receipts[0]->state==OWNER_COMMITTED && !memcmp(digest,live_owner->receipts[0]->body+128,32));
    uint64_t generation=orphan?2:1;
    CHECK(service_server.service.db.generation==generation && acct_verify(&service_server.service.db.records[2],""));
    CHECK(!t_read(0,"/System/Security/machine.sid",0,found,64,&bytes) && bytes==64 && !memcmp(sid,found,64));
    struct acct_bootstrap boot;
    CHECK(!acct_boot_read(&service_server.service.store,&boot) && boot.state==ACCT_CONSUMED);
    /* Recovered CONSUMED may retain the seed after a cut. The production
     * first-boot adapter removes that residual without replaying it. */
    CHECK(acct_firstboot_promote(&service_server.service)==ACCT_FIRSTBOOT_NOTHING);
    CHECK(!exists_at("/System/Security/provision.seed"));
    for (unsigned i=0;i<3;i++) {
        char path[96]; snprintf(path,sizeof(path),"%s/Settings",live_owner->profiles[i].binding.path); CHECK(exists_at(path));
    }
    acct_server_close(&service_server); owner_system_detach();
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    tables=service_tables(); CHECK(!acct_server_init(&service_server,&tables,0));
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available && service_server.service.db.generation==generation);
    CHECK(service_server.firstboot_result==ACCT_FIRSTBOOT_NOTHING && sid_creations==1);
    acct_server_close(&service_server); owner_system_detach();
    printf("H15 sec-firstboot %s: pre-open recovery injection, admission withheld, one SID, profiles published, reboot clean PASS\n",scenario);
}
static void test_publication_closed(const char *scenario)
{
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    struct acct_store tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    if (!strcmp(scenario,"publish-error")) { publication_error=-EIO; publication_refusals=1; }
    else if (!strcmp(scenario,"publish-rename")) refuse_rename=true;
    else { CHECK(!strcmp(scenario,"publish-barrier")); refuse_publication_barrier=true; }
    int opened=acct_server_open(&service_server,0);
    CHECK(!live_owner->ready && live_owner->active && live_owner->active->state==OWNER_PREPARED);
    CHECK(!service_server.service.available && !exists_at("/System/Security/accounts.db"));
    if (!strcmp(scenario,"publish-barrier")) {
        CHECK(!opened && service_server.firstboot_result==-EAGAIN);
        CHECK(!acct_server_open(&service_server,60000) && service_server.last_open_error==-EIO);
    } else CHECK(opened==1 && service_server.firstboot_result==-EIO);
    uint8_t sid[64], found[64]; size_t bytes=0;
    CHECK(!t_read(0,"/System/Security/machine.sid",0,sid,64,&bytes) && bytes==64);
    acct_server_close(&service_server); owner_system_detach();
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    tables=service_tables(); CHECK(!acct_server_init(&service_server,&tables,0));
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available && service_server.service.db.generation==1);
    CHECK(live_owner->ready && !live_owner->active && live_owner->profile_count==3 && live_owner->receipt_count==1);
    CHECK(sid_creations==1 && !t_read(0,"/System/Security/machine.sid",0,found,64,&bytes) && bytes==64 && !memcmp(sid,found,64));
    struct acct_bootstrap boot;
    CHECK(!acct_boot_read(&service_server.service.store,&boot) && boot.state==ACCT_CONSUMED);
    CHECK(acct_firstboot_promote(&service_server.service)==ACCT_FIRSTBOOT_NOTHING);
    CHECK(!exists_at("/System/Security/provision.seed"));
    acct_server_close(&service_server); owner_system_detach();
    printf("H15 sec-firstboot %s: uncertain publication closed, exact durable recovery, reboot clean PASS\n",scenario);
}
/* fx-resizeowner: a provisioned volume (retry:allocation's clean first boot)
 * after a FAT resize or a directory defragmentation opens its OWNER store,
 * binds its policy and opens the account database again. The negative
 * controls run the resizer without its record services (resize:stale) or
 * the defragmenter without the OWNER pin (resize:defrag-unpinned), the code
 * as it was, and require the old lock-out: EIO at attach. */
static unsigned defragment(void)
{
    unsigned moved_count=0;
    for (uint32_t ordinal=0;ordinal<200000;ordinal++) {
        bool moved=false;
        int e=fat_defrag_step(system_volume,ordinal,system_volume->mutation_sequence,&moved);
        if (moved) { vfs_lock(volume_vfs,0); vfs_chains_moved_locked(volume_vfs,system_volume); vfs_unlock(volume_vfs); moved_count++; }
        if (e==1) return moved_count;
        CHECK(!e);
    }
    CHECK(false); return 0;
}
static void test_resize(const char *scenario)
{
    bool defrag=!strncmp(scenario,"defrag",6), unpinned=!strcmp(scenario,"defrag-unpinned");
    bool stale=!strcmp(scenario,"stale") || unpinned;
    unsigned moved=0;
    if (defrag) {
        CHECK(!owner_system_attach(volume_vfs,2,volume_id,false) && owner_system_state()==OWNER_SYSTEM_OPEN);
        if (unpinned) system_volume->pinned_dir=NULL;
        moved=defragment();
        owner_system_detach();
    }
    int e=owner_system_attach(volume_vfs,2,volume_id,false);
    printf("fx-resizeowner %s: attach=%d state=%d moved=%u\n",scenario,e,owner_system_state(),moved);
    if (stale) {
        CHECK(e==-EIO && owner_system_state()==OWNER_SYSTEM_FAILED && !volume_vfs->policy[2]);
        owner_system_detach();
        printf("fx-resizeowner %s: lock-out reproduced (OWNER store EIO) PASS\n",scenario);
        return;
    }
    CHECK(!e && owner_system_state()==OWNER_SYSTEM_OPEN && volume_vfs->policy[2]);
    CHECK(!owner_system_provisioning() && volume_vfs->policy[2]->owners->profile_count==3);
    static const uint32_t uids[3]={500,501,1000};
    for (unsigned i=0;i<3;i++) {
        struct ciuki_security_profile profile;
        CHECK(!owner_system_profile(uids[i],&profile) && !security_owner_verify(&profile));
    }
    struct acct_store tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available);
    CHECK(service_server.firstboot_result==ACCT_FIRSTBOOT_NOTHING && service_server.service.db.generation>=1);
    CHECK(service_server.service.db.count==3 && service_server.service.db.records[2].uid==1000);
    acct_server_close(&service_server); owner_system_detach();
    /* Once more: the relocated store is a normal store at every later boot. */
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false) && owner_system_state()==OWNER_SYSTEM_OPEN);
    owner_system_detach();
    printf("fx-resizeowner %s: OWNER store open, policy bound, 3 profiles verified, account database available PASS\n",scenario);
}
int main(int argc, char **argv)
{
    setvbuf(stdout,0,_IONBF,0);
    CHECK(argc==3);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    struct process *account; account_thread=role_fixture(CIUKI_SECURITY_ROLE_ACCOUNT,&account);
    account->actions[SIGCHLD].handler=SIG_IGN;
    mount_image(argv[1]);
    if (!strncmp(argv[2],"resize:",7)) test_resize(argv[2]+7);
    else if (!strcmp(argv[2],"retry:orphan-tree") || !strncmp(argv[2],"retry:recovery-",15)) test_recovery_firstboot(argv[2]+6);
    else if (!strcmp(argv[2],"retry:publish-error") || !strcmp(argv[2],"retry:publish-rename") ||
             !strcmp(argv[2],"retry:publish-barrier")) test_publication_closed(argv[2]+6);
    else if (!strncmp(argv[2],"retry:",6)) test_transient_firstboot(argv[2]+6);
    else {
        test_first_boot();
        test_reboot();
        CHECK(!vfs_flush_drive(&service_table,2));
        unmount_image();
        mount_image(argv[2]);
        test_reserve_cut();
    }
    CHECK(!vfs_flush_drive(&service_table,2));
    unmount_image();
    g_current=&controller; stop_collect(account);
    for (unsigned i=0;i<CIUKI_OPEN_MAX;i++) if (proc_supervisor()->fds[i].object) CHECK(!desktop_close(proc_supervisor(),(int32_t)i));
    kfree(supervisor_task); supervisor_task=0;
    CHECK(!desktop_objects.channels && !desktop_objects.messages);
    CHECK(!pages_used && !heap_blocks && !fs_host_contig_live); free(ram); ram=0;
    printf("H15 sec-own system OWNER integration: PASS checks=%u owner_exchanges=%u\n",checks,owner_polls);
    return 0;
}

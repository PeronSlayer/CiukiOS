#include "../boot_buffers_fixture.h"
/* Production paths/fds/syscalls plus the F1 fake block device and fake RAM.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main process_fixture_main
#define PROC_TEST_REAL_POSIXPATH 1
#include "proc_test.c"
#undef main
#include <ciuki/files.h>
#include <ciuki/com.h>
#include <ciuki/lpt.h>
static bool mock_lpt_visible;
static uint32_t mock_lpt_generation;
static unsigned mock_lpt_closes,mock_lpt_reads,mock_lpt_writes,mock_lpt_controls;
bool lpt_snapshot(unsigned i,struct ciuki_lpt_status *out,const char **reason)
{
    if (!mock_lpt_visible || i!=1) return false;
    *out=(struct ciuki_lpt_status){.number=2,.base=0x278,.flags=CIUKI_LPT_READY};
    if (reason) *reason="LPT namespace fixture"; return true;
}
int lpt_device_open(struct file_description *d,uint32_t flags)
{
    if (flags&(O_APPEND|O_CREAT|O_EXCL|O_TRUNC|O_DIRECTORY)) return -EINVAL;
    if (mock_lpt_generation) return -EBUSY;
    d->lpt_generation=mock_lpt_generation=88; return 0;
}
void lpt_device_close(struct file_description *d)
{
    if (d->lpt_generation) { CHECK(d->lpt_generation==mock_lpt_generation); mock_lpt_generation=0; mock_lpt_closes++; }
}
int lpt_rw_user(struct file_description *d,uint32_t address,uint32_t bytes,bool write)
{
    CHECK(d->lpt_generation==88 && address==0x1234 && bytes==17);
    if (write) mock_lpt_writes++; else mock_lpt_reads++; return 7;
}
int lpt_devctl(struct process *p,int32_t fd,uint32_t op,uint32_t address,uint32_t bytes)
{
    CHECK(file_fd(p,fd)->lpt_generation==88 && op==LPT_GET_STATUS && address==0x1234 && bytes==64);
    mock_lpt_controls++; return 0;
}
static uint32_t mock_com_generation;
static unsigned mock_com_closes, mock_com_reads, mock_com_writes, mock_com_controls;
bool com_snapshot(unsigned i,struct ciuki_com_status *out,const char **reason)
{
    if (i>1) return false;
    *out=(struct ciuki_com_status){.number=i+1,.base=i ? 0x2f8 : 0x3f8,
        .flags=i ? CIUKI_COM_READY : CIUKI_COM_LOGGER};
    if (reason) *reason="COM namespace fixture"; return true;
}
int com_device_open(struct file_description *d,uint32_t flags)
{
    if (flags&(O_APPEND|O_CREAT|O_EXCL|O_TRUNC|O_DIRECTORY)) return -EINVAL;
    if (!d->node->drive || mock_com_generation) return -EBUSY;
    d->com_generation=mock_com_generation=77; return 0;
}
void com_device_close(struct file_description *d)
{
    if (d->com_generation) { CHECK(d->com_generation==mock_com_generation); mock_com_generation=0; mock_com_closes++; }
}
int com_rw_user(struct file_description *d,uint32_t address,uint32_t bytes,bool write)
{
    CHECK(d->com_generation==77 && address==0x1234 && bytes==17);
    if (write) mock_com_writes++; else mock_com_reads++; return 7;
}
int com_devctl(struct process *p,int32_t fd,uint32_t op,uint32_t address,uint32_t bytes)
{
    CHECK(file_fd(p,fd)->com_generation==77 && op==COM_GET_STATUS && address==0x1234 && bytes==80);
    mock_com_controls++; return 0;
}
#include <ciuki/storage.h>
#include "../../../src/kernel/drivers/isomount.h"
#pragma weak optical_image_eject_as
#include <ciuki/clock.h>
#include <ciuki/files_probe.h>
#include <ciuki/desktop.h>
#include <ciuki/supervisor.h>
#include "../fs/fake.h"
#include <stdarg.h>

extern bool f2_files_post_commit_fault(void);
void rec_emit(const char *probe, const char *event, const char *format, ...)
{
    CHECK(!strcmp(probe, "fd-table") && !strcmp(event, "DATA"));
    va_list args; va_start(args, format); vprintf(format, args); va_end(args); putchar('\n');
}

static char serial_bytes[16384], console_bytes[16384];
static unsigned serial_count, console_count;
void serial_write(const char *s, size_t n) { CHECK(serial_count + n < sizeof(serial_bytes)); memcpy(serial_bytes + serial_count, s, n); serial_count += n; }
void console_write(const char *s, size_t n) { CHECK(console_count + n < sizeof(console_bytes)); memcpy(console_bytes + console_count, s, n); console_count += n; }
void bootlog_capture(const char *s, size_t n) { (void)s; (void)n; }
bool supervisor_output(struct task *t, unsigned stream, const void *b, uint32_t n) { (void)t; (void)stream; (void)b; (void)n; return false; }
void supervisor_set_io_ops(const struct supervisor_io_ops *ops) { (void)ops; }
void grant_release(struct desktop_description *d) { (void)d; }
#ifndef FILES_TEST_REAL_CHANNEL
void channel_release(struct desktop_description *d) { (void)d; }
#endif
/* surface.c's batch/managed surfaces allocate direct-map runs (part C), and
 * net_dev.c's f6-07 driver-pack query walks PCI; this fixture has no PCI.
 * A including harness with its own PCI/contiguous allocator (audio_test.c)
 * defines FILES_TEST_OWN_PLATFORM first. */
#ifndef FILES_TEST_OWN_PLATFORM
uint32_t pmm_alloc_contig(uint32_t count)
{
    return host_alloc_contig(count);
}
unsigned pci_count(void) { return 0; }
const struct pci_func *pci_get(unsigned i) { (void)i; return 0; }
#endif
#include "../../../src/kernel/proc/surface.c"
#include "../../../src/kernel/proc/clock.c"
#include "../../../src/kernel/proc/posixpath.c"
#include "../../../src/kernel/proc/fdtable.c"
#include "../../../src/kernel/proc/devnodes.c"
#include "../../../src/kernel/proc/syscalls_file.c"
static bool setup_test_mode;
bool setup_mode(void) { return setup_test_mode; }
#include "../../../src/kernel/proc/setup_file.c"
#include "../../../src/kernel/proc/setup_clock.c"
static unsigned setup_rtc_writes;
static uint16_t setup_rtc_date,setup_rtc_time;
static uint8_t setup_rtc_hundredths __attribute__((unused));   /* read only by the tests built with the clock checks */
bool fs_rtc_store(uint16_t d,uint16_t t,uint8_t tenths) { CHECK(tenths<200);setup_rtc_writes++;setup_rtc_date=d;setup_rtc_time=t;setup_rtc_hundredths=tenths;return true; }
/* fx-bc-nw1: net_dev.c serializes its interface query with the device
 * mutex. Single-threaded fixtures get a checked owner; harnesses with
 * their own lock model (audio_test.c, sync.c users) define
 * FILES_TEST_OWN_KMUTEX first. */
#ifndef FILES_TEST_OWN_KMUTEX
__attribute__((weak)) void kmutex_lock(struct kmutex *m) { CHECK(!m->owner); m->owner=g_current; }
__attribute__((weak)) void kmutex_unlock(struct kmutex *m) { CHECK(m->owner==g_current); m->owner=0; }
#endif
#include "../../../src/kernel/drivers/net_dev.c"
/* Register-model net suite checks the production snapshot. This boundary
 * fixture exercises the real namespace/fd/syscall/user-copy path without a NIC. */
void net_state_snapshot(struct ciuki_net_state *out)
{ *out = (struct ciuki_net_state){ .version = 1, .size = sizeof(*out), .reason = "no_adapter" }; }
/* fx-idlework2: the adapter state serial (drivers/net.c net_state_serial). */
static uint32_t files_net_serial = 1;
uint32_t net_state_serial(void) { return files_net_serial; }
/* fx-idlework2: /dev/session and the native directory watch, production code. */
#include <ciuki/session_events.h>
static unsigned files_wakes;
static struct poll_head *files_woken;
/* fx-pollherd round 2: each publisher names its own head (ciuki/pollwait.h). */
void net_poll_publish(struct poll_head *head, uint32_t events) { (void)events; files_woken = head; files_wakes++; }
static bool files_inhibited;
bool display_screen_inhibited(void) { return files_inhibited; }
#include "../../../src/kernel/core/session_events.c"
#include "../../../src/kernel/proc/dirwatch.c"


static struct fake disk[3];
static struct block_cache cache;
static struct fat_volume volumes[3];
static unsigned mounted_volumes = 2;
/* C: FAT32, D: FAT16; G6's FAT12 is G: (E: is the optical test drive). */
static unsigned volume_drive(unsigned i) { return i < 2 ? i + 2 : 6; }
static struct vfs vfs;
static struct px_namespace *space;
static struct process *client;
static bool files_launch_verbose;
bool console_quiet(void) { return !files_launch_verbose; }
static struct proc_thread *client_thread;
#define USER (CIUKI_IMAGE_BASE + PAGE_SIZE)
#define USER2 (USER + 1024)

/* Direct host assertions obey the same namespace/admission contract as
 * native syscall callers; each wrapper releases any drive reservations. */
static int locked_seek(struct file_description *d,int64_t off,uint32_t whence,int64_t *out)
{ struct vfs *v=d->node->space->vfs; vfs_lock(v,0); int e=file_seek_locked(d,off,whence,out); vfs_unlock(v); return e; }
static int locked_truncate(struct file_description *d,uint64_t length)
{ struct vfs *v=d->node->space->vfs; vfs_lock(v,0); int e=file_truncate_locked(d,length); vfs_unlock(v); return e; }
static int locked_sync(struct file_description *d)
{ struct vfs *v=d->node->space->vfs; vfs_lock(v,0); int e=file_sync_locked(d); vfs_unlock(v); return e; }
/* fx-acc26 round 3: ordinary FAT writes complete into the write-behind
 * cache (C2 batches, VCACHE-style lazy writer). A cold-cache measurement
 * first makes the written bytes durable with the completion sync, then
 * empties the cache; invalidation alone discards dirty blocks, as a media
 * change does. */
static void cold_cache_after_write(int fd)
{
    CHECK(!locked_sync(file_fd(client,fd)));
    cache_invalidate(&cache,&disk[0].dev,false);
}
static int locked_stat(struct px_node *n,struct ciuki_stat *out)
{ struct vfs *v=n->space->vfs; vfs_lock(v,0); int e=px_stat_locked(n,out); vfs_unlock(v); return e; }
static int locked_dents(struct file_description *d,struct ciuki_dirent *out)
{ struct vfs *v=d->node->space->vfs; vfs_lock(v,0); int e=px_getdents_locked(d,out); vfs_unlock(v); return e; }
static int locked_cwd(struct px_node *n,char out[CIUKI_PATH_MAX])
{ struct vfs *v=n->space->vfs; vfs_lock(v,0); int e=px_getcwd_locked(n,out); vfs_unlock(v); return e; }

static int resolve_path(const char *path, struct px_path *r)
{
    vfs_lock(&vfs,0);
    int err = px_resolve_locked(space, client->cwd, path, false, r);
    vfs_unlock(&vfs); return err;
}
static int make_dir(const char *path)
{
    vfs_lock(&vfs,0);
    int err = px_mkdir_locked(space, client->cwd, path, 0777);
    vfs_unlock(&vfs); return err;
}
static int rename_path(const char *from, const char *to)
{
    vfs_lock(&vfs,0);
    int err = px_rename_locked(space, client->cwd, from, to);
    vfs_unlock(&vfs); return err;
}
static int remove_path_native(const char *path, bool dir)
{
    vfs_lock(&vfs,0);
    int err = px_remove_locked(space, client->cwd, path, dir);
    vfs_unlock(&vfs); return err;
}
static int io(int fd, void *buffer, size_t bytes, bool write, bool positioned, uint64_t offset)
{
    struct file_description *d = file_fd(client, fd); CHECK(d);
    size_t done;
    vfs_lock(&vfs,0);
    int err = file_io_locked(d, buffer, bytes, write, positioned, offset, &done);
    vfs_unlock(&vfs); return done ? (int)done : err;
}
static int32_t call(uint32_t nr, uint32_t b, uint32_t c, uint32_t d, uint32_t s, uint32_t i)
{
    struct trap_frame tf = { .eax=nr, .ebx=b, .ecx=c, .edx=d, .esi=s, .edi=i };
    CHECK(file_syscall(&tf)); return (int32_t)tf.eax;
}
static void put_path(uint32_t va, const char *path) { CHECK(!ua_write(client->memory, va, path, (uint32_t)strlen(path) + 1)); }
static void all_closed(void) { for (int i = 0; i < CIUKI_OPEN_MAX; i++) if (client->fds[i].object) CHECK(!file_close(client, i)); }

static void test_paths(void)
{
    struct px_path r;
    CHECK(!resolve_path("/", &r) && r.node == space->root);
    CHECK(!resolve_path("///", &r) && r.node == space->root);
    CHECK(!resolve_path("/mnt", &r) && r.node == space->mnt);
    CHECK(!resolve_path("/mnt/d", &r) && r.node->drive == 3);
    CHECK(resolve_path("/mnt/c", &r) == -ENOENT);
    CHECK(!resolve_path("/mnt/d/..", &r) && r.node == space->mnt);
    CHECK(!resolve_path("/../../..", &r) && r.node == space->root);
    CHECK(!resolve_path("/DEV/NULL", &r) && r.node == space->null);
    CHECK(resolve_path("/dev/console/", &r) == -ENOTDIR);
    CHECK(resolve_path("missing/../SHORT.BIN", &r) == -ENOENT);
    CHECK(resolve_path("/SHORT.BIN/../x", &r) == -ENOTDIR);
    /* nw1: exactly two leading separators name a UNC share (POSIX leaves
     * them implementation-defined); without a network provider that is
     * ENETUNREACH, never the identically spelled local directory. Three or
     * more leading slashes are one slash (XBD 4.13). */
    CHECK(!resolve_path("///Fixture dir///Nested.bin", &r) && r.node->entry.size == 12345);
    CHECK(!resolve_path("////", &r) && r.node == space->root);
    CHECK(resolve_path("//Fixture dir/Nested.bin", &r) == -ENETUNREACH);
    CHECK(!px_chdir(client, "/fixture DIR"));
    CHECK(!resolve_path("./Nested.bin", &r));
    char cwd[CIUKI_PATH_MAX]; CHECK(!locked_cwd(client->cwd, cwd) && !strcmp(cwd, "/Fixture dir"));
    CHECK(!px_chdir(client, "/"));
    const char *invalid[] = {"", "C:/SHORT.BIN", "/a\\b", "/x*", "/x?", "/x.", "/x ", "/\xc0\xaf", "/\xed\xa0\x80", "/\xf0\x9f\x90\xb6", "/\xe2\x82"};
    const int errors[] = {ENOENT, EINVAL, EINVAL, EINVAL, EINVAL, EINVAL, EINVAL, EILSEQ, EILSEQ, EILSEQ, EILSEQ};
    unsigned writes = disk[0].writes;
    for (unsigned i = 0; i < ARRAY_SIZE(invalid); i++) CHECK(resolve_path(invalid[i], &r) == -errors[i]);
    CHECK(disk[0].writes == writes);
    CHECK(!make_dir("/P"));
    char path[CIUKI_PATH_MAX]; strcpy(path, "/P/"); memset(path + 3, 'a', 254); path[257] = 0;
    int fd = file_open(client, path, O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0); CHECK(!file_close(client, fd));
    /* C:/P/<254 units> = 259; one further unit is too long. */
    CHECK(!resolve_path(path, &r)); path[257] = 'a'; path[258] = 0;
    CHECK(file_open(client, path, O_CREAT | O_RDWR, 0666) == -ENAMETOOLONG);
    strcpy(path, "/");
    for (unsigned i = 0; i < 255; i++) memcpy(path + 1 + i * 3, "\xe2\x94\x80", 3);
    path[766] = 0;
    fd = file_open(client, path, O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0); CHECK(!file_close(client, fd));
    CHECK(!resolve_path(path, &r)); memcpy(path + 766, "\xe2\x94\x80", 4);
    CHECK(file_open(client, path, O_CREAT | O_RDWR, 0666) == -ENAMETOOLONG);
    memset(path, '/', sizeof(path)); CHECK(px_validate(path) == -ENAMETOOLONG);
    memset(path, '/', sizeof(path)-1); path[sizeof(path)-1] = 0; CHECK(!resolve_path(path, &r));
    fd = file_open(client, "/Case.txt", O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0); CHECK(!file_close(client, fd));
    CHECK(file_open(client, "/case.TXT", O_CREAT | O_EXCL | O_RDWR, 0666) == -EEXIST);
    puts("files paths: full acceptance matrix, 259/260 UCS-2 and 765/1040 UTF-8 bounds PASS");
}

static void test_fds(void)
{
    int fd = file_open(client, "/fd.bin", O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0666); CHECK(fd == 0);
    CHECK(file_fcntl(client, fd, F_GETFD, 0) == FD_CLOEXEC);
    CHECK(io(fd, "abcdef", 6, true, false, 0) == 6);
    int copy = file_dup(client, fd, 0, false, 0); CHECK(copy == 1);
    CHECK(file_fd(client, copy) == file_fd(client, fd));
    CHECK(!file_fcntl(client, copy, F_GETFD, 0));
    CHECK(!file_fcntl(client, copy, F_SETFL, O_APPEND | O_NONBLOCK));
    CHECK(file_fcntl(client, fd, F_GETFL, 0) == (O_RDWR | O_APPEND | O_NONBLOCK));
    /* fx-11: POSIX fcntl() ignores access-mode and file-creation bits in the
     * F_SETFL argument; fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK) must
     * work, and the access mode never changes through F_SETFL. */
    CHECK(!file_fcntl(client, fd, F_SETFL, O_RDWR));
    CHECK(file_fcntl(client, fd, F_GETFL, 0) == O_RDWR);
    CHECK(!file_fcntl(client, fd, F_SETFL, (uint32_t)file_fcntl(client, fd, F_GETFL, 0) | O_APPEND | O_NONBLOCK));
    CHECK(file_fcntl(client, fd, F_GETFL, 0) == (O_RDWR | O_APPEND | O_NONBLOCK));
    CHECK(!file_fcntl(client, fd, F_SETFL, O_WRONLY | O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC | O_APPEND));
    CHECK(file_fcntl(client, fd, F_GETFL, 0) == (O_RDWR | O_APPEND));
    CHECK(file_fcntl(client, fd, F_SETFL, O_NONBLOCK | 0x1000000u) == -EINVAL);
    CHECK(file_fcntl(client, fd, F_GETFL, 0) == (O_RDWR | O_APPEND));
    CHECK(!file_fcntl(client, fd, F_SETFL, O_APPEND | O_NONBLOCK));
    int read_only = file_open(client, "/fd.bin", O_RDONLY, 0); CHECK(read_only >= 0);
    CHECK(!file_fcntl(client, read_only, F_SETFL, O_RDWR | O_NONBLOCK));
    CHECK(file_fcntl(client, read_only, F_GETFL, 0) == (O_RDONLY | O_NONBLOCK));
    CHECK(io(read_only, "x", 1, true, false, 0) == -EBADF);
    CHECK(!file_close(client, read_only));
    CHECK(file_fcntl(client, fd, F_SETFD, 2) == -EINVAL);
    CHECK(file_dup(client, fd, fd, true, 0) == fd && client->fds[fd].flags == FD_CLOEXEC);
    CHECK(file_fcntl(client, copy, F_DUPFD_CLOEXEC, 7) == 7 && client->fds[7].flags == FD_CLOEXEC);
    int device = file_open(client, "/dev/null", O_RDWR, 0); CHECK(device == 2);
    CHECK(file_dup(client, copy, device, true, 0) == device && file_fd(client, device) == file_fd(client, fd));
    int surface = surface_create(client, 2, 2, CIUKI_SURFACE_XRGB8888); CHECK(surface == 3);
    CHECK(file_dup(client, surface, 4, true, 0) == 4 && desktop_fd(client, surface) == desktop_fd(client, 4));
    CHECK(file_dup(client, copy, 4, true, 0) == 4 && file_fd(client, 4) == file_fd(client, fd));
    CHECK(!file_close(client, surface));
    unsigned n = 0;
    while (file_dup(client, copy, 0, false, 0) >= 0) n++;
    CHECK(n == 123 && file_fd_slot(client, 0) == -EMFILE);
    CHECK(file_open(client, "/must-not-exist", O_CREAT | O_RDWR, 0666) == -EMFILE);
    struct px_path r; CHECK(resolve_path("/must-not-exist", &r) == -ENOENT);
    CHECK(!file_close(client, 31) && file_close(client, 31) == -EBADF);
    CHECK(file_dup(client, copy, 0, false, 0) == 31);
    all_closed();
    CHECK(!space->descriptions && !file_descriptions && !desktop_objects.descriptions);
    puts("files fd table: 128 slots, lowest free, EMFILE, dup/dup2/self, CLOEXEC, common desktop table, close-once PASS");
}

static void test_io(void)
{
    int a = file_open(client, "/io.bin", O_CREAT | O_RDWR | O_APPEND, 0666); CHECK(a >= 0);
    int b = file_open(client, "/io.bin", O_RDWR | O_APPEND, 0); CHECK(b >= 0);
    CHECK(io(a, "abc", 3, true, false, 0) == 3);
    CHECK(io(b, "def", 3, true, false, 0) == 3);
    CHECK(file_fd(client,a)->position == 3 && file_fd(client,b)->position == 6);
    CHECK(io(a, "Z", 1, true, true, 1) == 1 && file_fd(client,a)->position == 3);
    char buffer[128] = { 0 }; CHECK(io(b, buffer, 6, false, true, 0) == 6 && !memcmp(buffer,"aZcdef",6));
    CHECK(file_fd(client,b)->position == 6);
    int64_t position;
    CHECK(!locked_seek(file_fd(client,a), (int64_t)UINT32_MAX + 13, SEEK_SET, &position));
    CHECK(position == (int64_t)UINT32_MAX + 13);
    CHECK(!file_fcntl(client,a,F_SETFL,0));
    unsigned writes = disk[0].writes;
    CHECK(io(a,"x",1,true,false,0) == -EFBIG && disk[0].writes == writes);
    CHECK(io(a,buffer,1,false,false,0) == 0);
    CHECK(!locked_seek(file_fd(client,a), INT64_MAX, SEEK_SET, &position));
    CHECK(locked_seek(file_fd(client,a),1,SEEK_CUR,&position) == -EOVERFLOW);
    CHECK(locked_seek(file_fd(client,a),INT64_MIN,SEEK_CUR,&position) == -EINVAL);
    CHECK(!locked_truncate(file_fd(client,a),100));
    CHECK(file_fd(client,a)->position == INT64_MAX);
    CHECK(io(b,buffer,100,false,true,0) == 100);
    for (unsigned i=6;i<100;i++) CHECK(buffer[i] == 0);
    CHECK(!locked_sync(file_fd(client,a)));
    struct ciuki_stat st; CHECK(!locked_stat(file_fd(client,a)->node,&st));
    CHECK(st.st_dev==3 && st.st_mode==(S_IFREG|0666) && st.st_size==100 && st.st_nlink==1 && st.st_blocks==volumes[0].spc);
    CHECK(st.st_blksize==volumes[0].spc*512 && st.st_uid==CIUKI_UID_INVALID && !st.st_gid && !st.reserved);
    uint64_t inode=st.st_ino;
    all_closed(); a=file_open(client,"/io.bin",O_RDONLY,0); CHECK(a>=0);
    CHECK(!locked_stat(file_fd(client,a)->node,&st) && st.st_ino==inode);
    CHECK(io(a,buffer,100,false,false,0)==100 && !memcmp(buffer,"aZcdef",6));
    all_closed();
    puts("files I/O: append, positioned I/O, 64-bit seeks, EFBIG before writes, truncate zero-fill, fsync/reopen, stat identity PASS");
}

static void test_namespace(void)
{
    CHECK(!make_dir("/Move")); CHECK(!make_dir("/Move/Child")); CHECK(!make_dir("/Target"));
    CHECK(!px_chdir(client,"/Move/Child"));
    CHECK(!rename_path("/Move","/Target/Renamed"));
    char path[CIUKI_PATH_MAX]; CHECK(!locked_cwd(client->cwd,path) && !strcmp(path,"/Target/Renamed/Child"));
    CHECK(remove_path_native(".",true)==-EINVAL);
    CHECK(remove_path_native("/Target/Renamed/Child",true)==-EBUSY);
    CHECK(!rename_path("/Target/Renamed/Child","/Target/Renamed/Child"));
    CHECK(!rename_path("/Target/Renamed/Child","/Target/Renamed/cHILD"));
    CHECK(!locked_cwd(client->cwd,path) && !strcmp(path,"/Target/Renamed/cHILD"));
    CHECK(rename_path("/Target","/Target/Renamed/cHILD/Descendant")==-EINVAL);
    CHECK(rename_path("/io.bin","/Target")==-EISDIR);
    CHECK(rename_path("/Target","/io.bin")==-ENOTDIR);
    CHECK(rename_path("/io.bin","/mnt/d/other")==-EXDEV);
    CHECK(rename_path("/Target/.","/x")==-EINVAL);
    CHECK(rename_path("/io.bin","/dev")==-EBUSY);
    CHECK(!rename_path("/Target","/Target"));
    /* fx-folderids round 2: px_rename_locked takes namespace paths. A DOS
     * drive prefix is refused (px_validate: ':' is not a name character)
     * and changes nothing, so kernel callers pass drive-less paths
     * (folder_path with drive ""; fs/network_runtime.c PWL and NETWORK.CFG). */
    CHECK(rename_path("C:/Target","/TargetX")==-EINVAL && rename_path("/Target","C:/TargetX")==-EINVAL);
    CHECK(rename_path("/TargetX","/Target")==-ENOENT);
    CHECK(!px_chdir(client,"/"));
    int dir=file_open(client,"/Target/Renamed/cHILD",O_DIRECTORY|O_RDONLY,0); CHECK(dir>=0);
    CHECK(remove_path_native("/Target/Renamed/cHILD",true)==-EBUSY);
    CHECK(!file_close(client,dir)); CHECK(!remove_path_native("/Target/Renamed/cHILD",true));
    CHECK(!make_dir("/EmptyA")); CHECK(!make_dir("/EmptyB"));
    if (fat_rename_replace) CHECK(!rename_path("/EmptyA","/EmptyB"));
    else {
        unsigned before = disk[0].writes;
        CHECK(rename_path("/EmptyA","/EmptyB") == -EIO && before == disk[0].writes);
        puts("files replacement: NOT RUN (fat_rename_replace integration absent); safe refusal verified");
    }
    CHECK(!make_dir("/Full")); CHECK(!make_dir("/Full/inside"));
    CHECK(rename_path("/EmptyB","/Full")==-ENOTEMPTY);
    CHECK(remove_path_native("/Full",false)==-EISDIR);
    CHECK(remove_path_native("/dev",true)==-EBUSY);
    dir=file_open(client,"/",O_DIRECTORY,0); CHECK(dir>=0);
    struct ciuki_dirent entry; int n; uint64_t cookie=0; bool dev=false,mnt=false;
    while ((n=locked_dents(file_fd(client,dir),&entry))>0) {
        CHECK(n==(int)sizeof(struct ciuki_dirent) && entry.d_reclen==(int)sizeof(struct ciuki_dirent) && entry.d_off==(int64_t)++cookie);
        CHECK(entry.d_namlen==strlen(entry.d_name));
        for (unsigned i=entry.d_namlen;i<sizeof(entry.d_name);i++) CHECK(!entry.d_name[i]);
        CHECK(!entry.d_flags && !entry.reserved[0]);
        CHECK(!!(entry.d_attributes&CIUKI_ATTR_DIRECTORY)==(entry.d_type==DT_DIR)); /* G6 */
        if (!strcmp(entry.d_name,"dev")) { CHECK(!dev); dev=true; }
        if (!strcmp(entry.d_name,"mnt")) { CHECK(!mnt); mnt=true; }
    }
    CHECK(!n && dev && mnt);
    int64_t pos; CHECK(!locked_seek(file_fd(client,dir),0,SEEK_SET,&pos));
    CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(struct ciuki_dirent) && !strcmp(entry.d_name,".") && entry.d_off==1);
    CHECK(locked_seek(file_fd(client,dir),1,SEEK_SET,&pos)==-EINVAL);
    all_closed();
    puts("files namespace: rename decision table, cwd after rename, pins, fixed dirents/cookies/rewind PASS");
}

static void test_syscalls(void)
{
    put_path(USER,"/sys.bin");
    CHECK(call(CIUKI_SYS_OPEN,USER,O_CREAT|O_RDWR,0666,0,0)==0);
    CHECK(call(CIUKI_SYS_WRITE,0,0,0,0,0)==0);
    CHECK(call(CIUKI_SYS_READ,0,UINT32_MAX,0,0,0)==0);
    unsigned writes=disk[0].writes;
    CHECK(call(CIUKI_SYS_WRITE,0,UINT32_MAX-1,16,0,0)==-EFAULT && disk[0].writes==writes);
    CHECK(call(CIUKI_SYS_WRITE,0,USER,CIUKI_IO_MAX+1,0,0)==-EINVAL);
    CHECK(call(CIUKI_SYS_LSEEK64,0,77,0,SEEK_SET,0)==-EFAULT && !file_fd(client,0)->position);
    CHECK(call(CIUKI_SYS_FSTAT,0,CIUKI_IMAGE_BASE,0,0,0)==-EFAULT);
    put_path(USER,"/invalid-output-created");
    CHECK(call(CIUKI_SYS_STAT,USER,0,0,0,0)==-EFAULT);
    CHECK(call(CIUKI_SYS_OPEN,USER,0x80000000,0,0,0)==-EINVAL && disk[0].writes==writes);
    CHECK(call(CIUKI_SYS_OPEN,USER,O_TRUNC|O_RDONLY,0,0,0)==-EINVAL);
    CHECK(call(CIUKI_SYS_GETCWD,USER,1,0,0,0)==-ERANGE);
    CHECK(call(CIUKI_SYS_GETCWD,USER,CIUKI_PATH_MAX,0,0,0)==2);
    char out[2]; CHECK(!ua_read(client->memory,out,USER,2) && !strcmp(out,"/"));
    CHECK(call(CIUKI_SYS_CLOSE,0,0,0,0,0)==0 && call(CIUKI_SYS_CLOSE,0,0,0,0,0)==-EBADF);
    put_path(USER,"/dev/null"); CHECK(call(CIUKI_SYS_OPEN,USER,O_RDWR,0,0,0)==0);
    CHECK(call(CIUKI_SYS_READ,0,USER2,12,0,0)==0);
    CHECK(call(CIUKI_SYS_WRITE,0,USER2,12,0,0)==12);
    CHECK(call(CIUKI_SYS_PREAD,0,0,0,0,0)==-ESPIPE);
    CHECK(call(CIUKI_SYS_LSEEK64,0,0,0,0,USER2)==-ESPIPE);
    CHECK(file_open(client,"/dev/console",O_RDONLY,0)==-EACCES);
    CHECK(file_open(client,"/dev/null",O_CREAT|O_WRONLY,0666)==-EINVAL);
    int console=file_open(client,"/dev/console",O_WRONLY,0); CHECK(console>=0);
    const char text[]="CIUKI_TEST v=1\n\tUTF8: \xc3\xa9\n";
    CHECK(io(console,(void *)text,sizeof(text)-1,true,false,0)==sizeof(text)-1);
    CHECK(console_count==sizeof(text)-1 && !memcmp(console_bytes,text,sizeof(text)-1));
    CHECK(!memcmp(serial_bytes,"[console] ",10) && !strstr(serial_bytes,"\nCIUKI_TEST"));
    all_closed();
    puts("files syscall validation: copied paths, buffer pins, bad output no position change, zero I/O, device rules, console framing PASS");
}

static int (*saved_read)(struct blkdev *, uint64_t, uint32_t, void *);
static unsigned interrupted_reads;
static int interrupt_read(struct blkdev *dev, uint64_t lba, uint32_t count, void *buffer)
{
    int err = saved_read(dev, lba, count, buffer);
    interrupted_reads++;
    client_thread->interrupted = true;
    return err;
}
static void test_read_interruption(void)
{
    int fd = file_open(client, "/", O_RDONLY | O_DIRECTORY, 0); CHECK(fd >= 0);
    struct file_description *d = file_fd(client, fd);
    struct ciuki_dirent record;
    for (unsigned i = 0; i < 4; i++) CHECK(locked_dents(d, &record) == (int)sizeof(struct ciuki_dirent));
    CHECK(d->position == 4 && d->cursor == 0);
    memset(&record, 0xa5, sizeof(record));
    CHECK(!ua_write(client->memory, USER2, &record, sizeof(record)));
    /* fx-vcache: earlier namespace metadata (mkdir /Full, renames) completes on
     * cache acceptance and is written behind; drain it to the disk before the
     * cold-cache invalidation, which discards dirty blocks as a media change. */
    CHECK(!cache_barrier(&cache, &disk[0].dev) && !cache_dirty_bytes(&cache, &disk[0].dev));
    cache_invalidate(&cache, &disk[0].dev, false);
    saved_read = disk[0].dev.read; disk[0].dev.read = interrupt_read;
    interrupted_reads = 0;
    CHECK(call(CIUKI_SYS_GETDENTS, fd, USER2, sizeof(record), 0, 0) == -EINTR);
    disk[0].dev.read = saved_read; client_thread->interrupted = false;
    CHECK(interrupted_reads && d->position == 4 && d->cursor == 0);
    uint8_t buffer[sizeof(record)]; CHECK(!ua_read(client->memory, buffer, USER2, sizeof(buffer)));
    for (unsigned i = 0; i < sizeof(buffer); i++) CHECK(buffer[i] == 0xa5);
    CHECK(call(CIUKI_SYS_GETDENTS, fd, USER2, sizeof(record), 0, 0) == (int)sizeof(struct ciuki_dirent) && d->position == 5);
    CHECK(!file_close(client, fd));
    puts("files interrupted directory read: drained record discarded, buffer/cookie unchanged, retry succeeds PASS");
}

/* f0-44 regression (desktop wallpaper "Device or resource busy"): every
 * uaddr walk, even ua_find, holds a whole-space mutation pin across its
 * service points, so a peer thread of the same process can be preempted
 * while holding one. read/stat/getdents pin their output before the
 * filesystem lock and copy under it; the kernel lock holds preemption
 * (fs_lock_take -> kpreempt_hold, which FS_HOST does not model), and a
 * second pin there refused with EBUSY instead of waiting. The disk read
 * below runs under that lock: it publishes the peer walk and the hold. */
static struct task peer_walker;
static struct ua_pin peer_walk;
static bool peer_walk_armed;
static unsigned peer_walk_reads;
static void peer_walk_begin(void)
{
    struct uaddr *u = client->memory;
    peer_walk = (struct ua_pin){ .base = 0, .end = CIUKI_MAIN_STACK_LIMIT, .mutation = true,
                                 .task = &peer_walker, .next = u->pins };
    u->pins = &peer_walk; g_current->preempt_holds++;
}
static void peer_walk_end(void)
{
    CHECK(peer_walk.task == &peer_walker && g_current->preempt_holds);
    ua_unpin(client->memory, &peer_walk); g_current->preempt_holds--;
    CHECK(!peer_walk.task);
}
static int peer_walk_read(struct blkdev *dev, uint64_t lba, uint32_t count, void *buffer)
{
    int err = saved_read(dev, lba, count, buffer);
    if (peer_walk_armed) { peer_walk_armed = false; peer_walk_reads++; peer_walk_begin(); }
    return err;
}
static void test_peer_walk_copy(void)
{
    struct uaddr *u = client->memory;
    struct ciuki_mmap_args a = map_args(4 * PAGE_SIZE, PROT_READ | PROT_WRITE);
    int32_t mapped = ua_mmap(u, &a); CHECK(mapped > 0);
    uint32_t buffer = (uint32_t)mapped, bytes = 3 * PAGE_SIZE - 77; /* Nested.bin holds 12345 */
    /* Uncovered user copies under a hold still refuse rather than sleep
     * with the lock held; the caller's own prepared pin is the contract. */
    uint8_t probe[64]; memset(probe, 0x3c, sizeof(probe));
    peer_walk_begin();
    CHECK(copy_to_user(buffer, probe, sizeof(probe)) == -EBUSY);
    CHECK(copy_from_user(probe, buffer, sizeof(probe)) == -EBUSY);
    peer_walk_end();
    struct ua_pin own;
    CHECK(!ua_pin(u, &own, buffer, PAGE_SIZE, false));
    peer_walk_begin();
    CHECK(!copy_from_user(probe, buffer + 8, sizeof(probe)));
    CHECK(copy_to_user(buffer + 8, probe, sizeof(probe)) == -EBUSY); /* read pin */
    peer_walk_end(); ua_unpin(u, &own);
    CHECK(!ua_pin(u, &own, buffer, PAGE_SIZE, true));
    peer_walk_begin();
    CHECK(!copy_to_user(buffer + 8, probe, sizeof(probe)));
    CHECK(copy_to_user(buffer + PAGE_SIZE - 8, probe, 16) == -EBUSY); /* beyond the pin */
    peer_walk_end(); ua_unpin(u, &own);
    uint8_t check[64]; CHECK(!ua_read(u, check, buffer + 8, sizeof(check)) && !memcmp(check, probe, sizeof(check)));
    /* read(): file data reaches the pinned buffer under the lock. */
    int fd = file_open(client, "/Fixture dir/Nested.bin", O_RDONLY, 0); CHECK(fd >= 0);
    uint8_t *expected = malloc(bytes), *actual = malloc(bytes); CHECK(expected && actual);
    CHECK(io(fd, expected, bytes, false, true, 0) == (int)bytes);
    saved_read = disk[0].dev.read; disk[0].dev.read = peer_walk_read; peer_walk_reads = 0;
    cache_invalidate(&cache, &disk[0].dev, false); peer_walk_armed = true;
    CHECK(call(CIUKI_SYS_READ, fd, buffer, bytes, 0, 0) == (int)bytes);
    CHECK(peer_walk_reads == 1); peer_walk_end();
    CHECK(!ua_read(u, actual, buffer, bytes) && !memcmp(actual, expected, bytes));
    CHECK(file_fd(client, fd)->position == bytes);
    /* fstat and stat copy their record under the lock as well. */
    cache_invalidate(&cache, &disk[0].dev, false); peer_walk_armed = true;
    put_path(buffer + 2 * PAGE_SIZE, "/Fixture dir/Nested.bin");
    CHECK(call(CIUKI_SYS_STAT, buffer + 2 * PAGE_SIZE, buffer, 0, 0, 0) == 0);
    CHECK(peer_walk_reads == 2); peer_walk_end();
    struct ciuki_stat st; CHECK(!ua_read(u, &st, buffer, sizeof(st)) && st.st_size == 12345);
    disk[0].dev.read = saved_read; peer_walk_armed = false;
    for (const struct ua_pin *p = u->pins; p; p = p->next) CHECK(p->task != &peer_walker && p != &own);
    CHECK(!g_current->preempt_holds);
    free(expected); free(actual); CHECK(!file_close(client, fd));
    CHECK(!ua_munmap(u, buffer, 4 * PAGE_SIZE));
    puts("files peer walk: read/stat copy through the caller's own output pin under the filesystem lock, uncovered copies still refused PASS");
}

/* fx-tdfxfin Part 13 (review r1 finding 5): read(2)/write(2) of a raw 565
 * image into and out of a display add-in's trapped window: a reservation
 * without access whose bytes a board serves (the add-in's user_access hook,
 * here a device buffer that can go away after a number of bytes). */
static uint8_t trap_device[4 * PAGE_SIZE];
static uint32_t trap_window, trap_moved;
static int64_t trap_gone_after = -1;
static unsigned trap_calls;
/* fx-tdfxfin Part 14 (review r2 finding 1): the add-in polls the board for
 * each operand, with preemption points between bounded runs; it is entered
 * with no lock held (ciuki/display_addin.h user_access). Every filesystem
 * lock is a preemption hold in the kernel (fs_lock_take -> kpreempt_hold),
 * which FS_HOST does not keep: the host lock record (fs_port.c) stands for
 * it. Under an explicit hold only one board hold's worth of operands. */
unsigned fs_host_locks_held(void);
static unsigned trap_refused, trap_refused_operands, trap_locked_entries;
void display_addin_user_access_refused(uint32_t va, uint32_t bytes, uint32_t operands, uint32_t holds)
{
    (void)va; (void)bytes; CHECK(holds > 0);
    trap_refused++; trap_refused_operands = operands;
}
int display_addin_user_access(struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, uint32_t *done)
{
    trap_calls++;
    if (fs_host_locks_held()) trap_locked_entries++;
    CHECK(!fs_host_locks_held());
    CHECK(!g_current->preempt_holds || user_trap_pieces(va, bytes) <= USER_TRAP_ELEMENTS);
    *done = 0;
    if (u != client->memory || va < trap_window || bytes > sizeof(trap_device) - (va - trap_window)) return -EFAULT;
    uint8_t *b = buffer, *dev = trap_device + (va - trap_window);
    for (uint32_t i = 0; i < bytes; i++, trap_moved++) {
        if (trap_gone_after >= 0 && trap_moved >= (uint64_t)trap_gone_after) return -ENODEV;
        if (write) dev[i] = b[i]; else b[i] = dev[i];
        (*done)++;
    }
    return 0;
}
static void test_trapped_window(void)
{
    struct uaddr *u = client->memory;
    /* an ordinary page, the four window pages, an inaccessible ordinary page */
    struct ciuki_mmap_args a = map_args(6 * PAGE_SIZE, PROT_READ | PROT_WRITE);
    int32_t mapped = ua_mmap(u, &a); CHECK(mapped > 0);
    uint32_t region = (uint32_t)mapped, image = 64u * 64u * 2u;            /* 64x64 RGB565 */
    trap_window = region + PAGE_SIZE;
    CHECK(!ua_mprotect(u, trap_window, 5 * PAGE_SIZE, PROT_NONE));
    uint8_t *expected = malloc(sizeof(trap_device)), *actual = malloc(sizeof(trap_device)); CHECK(expected && actual);
    for (uint32_t i = 0; i < image / 2u; i++) {
        uint16_t pixel = (uint16_t)(((i & 63u) >> 1) << 11 | (i >> 6) << 5 | ((i * 7u) & 31u));
        expected[2 * i] = (uint8_t)pixel; expected[2 * i + 1] = (uint8_t)(pixel >> 8);
    }
    int fd = file_open(client, "/Fixture dir/Shot565.bin", O_CREAT | O_TRUNC | O_RDWR, 0666); CHECK(fd >= 0);
    /* Without a record the window is not memory: EFAULT, nothing asked */
    CHECK(call(CIUKI_SYS_WRITE, fd, trap_window, image, 0, 0) == -EFAULT && trap_calls == 0);
    CHECK(!ua_trap_set(u, trap_window, 4 * PAGE_SIZE));
    CHECK(ua_trap_set(u, trap_window + 1, PAGE_SIZE) == -EINVAL && u->trap_base == trap_window);
    /* write(2) of a screenshot out of the window */
    memcpy(trap_device, expected, image);
    uint32_t written = 0;
    while (written < image) {
        int32_t n = call(CIUKI_SYS_WRITE, fd, trap_window + written, image - written, 0, 0);
        CHECK(n > 0); if (n <= 0) break;
        written += (uint32_t)n;
    }
    CHECK(written == image && io(fd, actual, image, false, true, 0) == (int)image && !memcmp(actual, expected, image));
    /* read(2) of the raw image into the window */
    memset(trap_device, 0, sizeof(trap_device));
    CHECK(call(CIUKI_SYS_LSEEK64, fd, 0, 0, SEEK_SET, region) == 0);
    uint32_t got = 0;
    while (got < image) {
        int32_t n = call(CIUKI_SYS_READ, fd, trap_window + got, image - got, 0, 0);
        CHECK(n > 0); if (n <= 0) break;
        got += (uint32_t)n;
    }
    CHECK(got == image && !memcmp(trap_device, expected, image));
    /* a buffer straddling ordinary memory and the window: both parts */
    memset(trap_device, 0, sizeof(trap_device));
    CHECK(call(CIUKI_SYS_LSEEK64, fd, 0, 0, SEEK_SET, region) == 0);
    CHECK(call(CIUKI_SYS_READ, fd, trap_window - 100u, 600, 0, 0) == 600);
    CHECK(!ua_read(u, actual, trap_window - 100u, 100) && !memcmp(actual, expected, 100) &&
          !memcmp(trap_device, expected + 100, 500));
    /* the window goes away mid-copy: a short count of the bytes that
     * arrived, the file position after them; at once: EFAULT */
    CHECK(call(CIUKI_SYS_LSEEK64, fd, 0, 0, SEEK_SET, region) == 0);
    trap_moved = 0; trap_gone_after = 1000;
    CHECK(call(CIUKI_SYS_READ, fd, trap_window, 4000, 0, 0) == 1000 && file_fd(client, fd)->position == 1000);
    trap_moved = 0; trap_gone_after = 0;
    CHECK(call(CIUKI_SYS_READ, fd, trap_window, 4000, 0, 0) == -EFAULT && file_fd(client, fd)->position == 1000);
    trap_moved = 0; trap_gone_after = 700;
    CHECK(call(CIUKI_SYS_WRITE, fd, trap_window, 4000, 0, 0) == 700 && file_fd(client, fd)->position == 1700);
    /* Part 14 (review r2 finding 4): the plain copies move all or nothing;
     * the window's errno stays with the _part copies */
    uint8_t probe[4000];
    trap_moved = 0; trap_gone_after = 1000;
    CHECK(copy_from_user(probe, trap_window, sizeof(probe)) == -EFAULT);
    trap_moved = 0;
    CHECK(copy_to_user(trap_window, probe, sizeof(probe)) == -EFAULT);
    trap_moved = 0;
    CHECK(ua_read(u, probe, trap_window, sizeof(probe)) == -EFAULT);
    trap_moved = 0;
    CHECK(ua_write(u, trap_window, probe, 8) == 0);
    trap_moved = 0;
    uint32_t moved = 0;
    CHECK(copy_from_user_part(probe, trap_window, sizeof(probe), &moved) == -ENODEV && moved == 1000);
    trap_gone_after = -1;
    /* a buffer over the window's last page and an inaccessible ordinary
     * page: EFAULT with nothing moved and the position kept, as before
     * Part 13 (the whole range is checked first) */
    unsigned before = trap_calls;
    uint32_t edge = trap_window + 4 * PAGE_SIZE - 100u;
    CHECK(call(CIUKI_SYS_LSEEK64, fd, 0, 0, SEEK_SET, region) == 0);
    CHECK(call(CIUKI_SYS_WRITE, fd, edge, 200, 0, 0) == -EFAULT && file_fd(client, fd)->position == 0);
    CHECK(call(CIUKI_SYS_READ, fd, edge, 200, 0, 0) == -EFAULT && file_fd(client, fd)->position == 0);
    CHECK(copy_from_user(probe, edge, 200) == -EFAULT && copy_to_user(edge, probe, 200) == -EFAULT);
    CHECK(copy_from_user_part(probe, edge, 200, &moved) == -EFAULT && !moved);
    CHECK(ua_user_read(u, probe, edge, 200) == -EFAULT && trap_calls == before);
    /* Part 14 (review r2 finding 1): a copy under a lock (a preemption
     * hold) reaches the window for one hold of the board at most:
     * USER_TRAP_ELEMENTS operands; a longer one is refused, named once */
    g_current->preempt_holds++;
    before = trap_calls;
    CHECK(copy_to_user(trap_window, probe, 4u * USER_TRAP_ELEMENTS) == 0 && trap_calls == before + 1);
    CHECK(copy_to_user(trap_window + 2, probe, 4u * USER_TRAP_ELEMENTS - 2u) == 0 && trap_calls == before + 2);
    CHECK(copy_to_user(trap_window, probe, 4u * USER_TRAP_ELEMENTS + 1u) == -EFAULT && trap_calls == before + 2 &&
          trap_refused == 1 && trap_refused_operands == USER_TRAP_ELEMENTS + 1u);
    g_current->preempt_holds--;
    CHECK(trap_refused == 1 && !trap_locked_entries);
    /* a page of the window the process can access is its memory again */
    unsigned calls = trap_calls;
    CHECK(!ua_mprotect(u, trap_window, PAGE_SIZE, PROT_READ | PROT_WRITE));
    CHECK(call(CIUKI_SYS_LSEEK64, fd, 0, 0, SEEK_SET, region) == 0);
    CHECK(call(CIUKI_SYS_READ, fd, trap_window, 64, 0, 0) == 64 && trap_calls == calls);
    CHECK(!ua_read(u, actual, trap_window, 64) && !memcmp(actual, expected, 64));
    CHECK(!ua_trap_set(u, 0, 0) && !u->trap_bytes);
    /* Part 14 (review r2 finding 2): ua_user_read_at names the first byte
     * that failed: a later page without access ... */
    uint32_t at = 0;
    CHECK(ua_user_read_at(u, probe, trap_window + PAGE_SIZE - 100u, 200, &at) == -EFAULT &&
          at == trap_window + PAGE_SIZE);
    /* Part 15 (review r3 finding 2): ua_user_write_ready checks the whole
     * range's rights first and names the same byte, writing nothing */
    at = 0;
    CHECK(ua_user_write_ready(u, trap_window + PAGE_SIZE - 100u, 200, &at) == -EFAULT && at == trap_window + PAGE_SIZE);
    /* ... and, under a preemption hold (the board's lock), where the space
     * does not page in, the exact page that is not resident: not present,
     * then copy-on-write. The kernel's own fault resolves it without the
     * hold (arch/trap.c), and the access then succeeds under the hold. */
    struct ciuki_mmap_args fa = map_args(3 * PAGE_SIZE, PROT_READ | PROT_WRITE);
    int32_t fm = ua_mmap(u, &fa); CHECK(fm > 0);
    uint32_t fresh = (uint32_t)fm;
    uint8_t word[4] = {1, 2, 3, 4}, back[4] = {0};
    g_current->preempt_holds++;
    CHECK(ua_user_write_at(u, fresh + PAGE_SIZE - 2u, word, 4, &at) == -EBUSY && at == fresh + PAGE_SIZE - 2u);
    g_current->preempt_holds--;
    CHECK(!ua_fault(u, at, 6));                                   /* user write, not present */
    g_current->preempt_holds++;
    CHECK(ua_user_write_at(u, fresh + PAGE_SIZE - 2u, word, 4, &at) == -EBUSY && at == fresh + PAGE_SIZE);
    g_current->preempt_holds--;
    /* Part 15 (review r3 finding 2): that refused page-split store wrote
     * nothing; its first page is resident and still as it was (the
     * processor's store leaves no state on a page fault, Intel SDM Vol. 3A
     * 6.5): ua_user_write_at makes every page ready before it copies.
     * ua_user_write_ready alone names the same page and copies nothing;
     * the resident page alone is ready. */
    uint8_t head2[2] = {0xee, 0xee};
    CHECK(!ua_read(u, head2, fresh + PAGE_SIZE - 2u, 2) && !head2[0] && !head2[1]);
    g_current->preempt_holds++;
    uint32_t ready_at = 0;
    CHECK(ua_user_write_ready(u, fresh + PAGE_SIZE - 2u, 4, &ready_at) == -EBUSY && ready_at == fresh + PAGE_SIZE);
    CHECK(!ua_user_write_ready(u, fresh + PAGE_SIZE - 2u, 2, &ready_at));
    g_current->preempt_holds--;
    head2[0] = head2[1] = 0xee;
    CHECK(!ua_read(u, head2, fresh + PAGE_SIZE - 2u, 2) && !head2[0] && !head2[1]);
    CHECK(!ua_fault(u, at, 6));
    g_current->preempt_holds++;
    CHECK(!ua_user_write_at(u, fresh + PAGE_SIZE - 2u, word, 4, &at));
    g_current->preempt_holds--;
    CHECK(!ua_user_read(u, back, fresh + 2u * PAGE_SIZE, 4) && !back[0]);   /* the shared zero frame */
    uint8_t resident = 0;
    CHECK(!ua_user_read_resident(u, &resident, fresh + 2u * PAGE_SIZE, 1));
    g_current->preempt_holds++;
    CHECK(ua_user_write_at(u, fresh + 2u * PAGE_SIZE, word, 4, &at) == -EBUSY && at == fresh + 2u * PAGE_SIZE);
    g_current->preempt_holds--;
    CHECK(!ua_fault(u, at, 7));                                   /* user write, present: copy-on-write */
    g_current->preempt_holds++;
    CHECK(!ua_user_write_at(u, fresh + 2u * PAGE_SIZE, word, 4, &at));
    g_current->preempt_holds--;
    CHECK(!ua_read(u, back, fresh + PAGE_SIZE - 2u, 4) && !memcmp(back, word, 4));
    CHECK(!ua_read(u, back, fresh + 2u * PAGE_SIZE, 4) && !memcmp(back, word, 4));
    CHECK(!ua_munmap(u, fresh, 3 * PAGE_SIZE));
    CHECK(!file_close(client, fd));
    CHECK(!ua_munmap(u, region, 6 * PAGE_SIZE));
    free(expected); free(actual);
    printf("files trapped window (fx-tdfxfin Part 13): 565 image written from and read into the add-in's window, "
           "straddling buffer, short counts after the window goes, accessible page, no record EFAULT PASS\n");
    printf("files trapped window (fx-tdfxfin Part 14): no filesystem lock held while the board copies "
           "(%u hook calls), %u operands under a hold refused once, all-or-nothing plain copies, "
           "EFAULT with nothing moved past the window, exact failing page (not present, copy-on-write) "
           "under a hold resolved by the fault path PASS\n", trap_calls, trap_refused_operands);
    printf("files trapped window (fx-tdfxfin Part 15): a page-split store refused under a hold writes nothing "
           "(ua_user_write_at, ua_user_write_ready) PASS\n");
}
static void test_lifetime_and_legacy(void)
{
    struct vfs_table table; CHECK(!vfs_table_init(&vfs, &table, 2));
    int old = vfs_open(&table, "C:/SHORT.BIN", VFS_READ, VFS_DENY_WRITE, 0); CHECK(old >= 0);
    CHECK(file_open(client, "/SHORT.BIN", O_WRONLY, 0) == -EACCES);
    CHECK(!vfs_close(&table, old));
    int fd = file_open(client, "/SHORT.BIN", O_RDONLY, 0); CHECK(fd >= 0);
    CHECK(vfs_open(&table, "C:/SHORT.BIN", VFS_WRITE, VFS_DENY_READ, 0) == -FS_EACCES);
    old = vfs_open(&table, "C:/SHORT.BIN", VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0); CHECK(old >= 0);
    CHECK(!vfs_truncate(&table, old, 19) && file_fd(client, fd)->node->entry.size == 19);
    CHECK(!vfs_close(&table, old));
    struct process *child; CHECK(!proc_prepare(client, &child));
    struct ciuki_spawn_fd inherited = {fd, 10};
    CHECK(!proc_inherit(child, client, &inherited, 1));
    CHECK(child->fds[10].object == client->fds[fd].object && child->cwd == client->cwd);
    char data[64]; CHECK(io(fd, data, 3, false, false, 0) == 3);
    CHECK(file_fd(child, 10)->position == 3);
    proc_discard(child); all_closed();
    fd = file_open(client, "/orphan.bin", O_CREAT | O_RDWR, 0666); CHECK(fd >= 0);
    CHECK(io(fd, "old", 3, true, false, 0) == 3);
    if (!fat_native_ready || !fat_native_ready()) {
        unsigned before = disk[0].writes;
        CHECK(remove_path_native("/orphan.bin", false) == -EIO && disk[0].writes == before);
        puts("files open-unlink: NOT RUN (FAT detached-entry integration absent); safe refusal verified");
    } else {
        uint64_t ino = file_fd(client, fd)->node->ino;
        CHECK(!remove_path_native("/orphan.bin", false));
        struct px_path r; CHECK(resolve_path("/orphan.bin", &r) == -ENOENT);
        struct ciuki_stat st; CHECK(!locked_stat(file_fd(client, fd)->node, &st) && st.st_nlink == 0 && st.st_ino == ino);
        int fresh = file_open(client, "/orphan.bin", O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fresh >= 0);
        CHECK(file_fd(client, fresh)->node->ino != ino);
        CHECK(io(fd, "N", 1, true, true, 1) == 1);
        CHECK(io(fd, data, 3, false, true, 0) == 3 && !memcmp(data, "oNd", 3));
        CHECK(file_fd(client, fresh)->node->entry.size == 0);
        CHECK(!locked_truncate(file_fd(client, fd), 20));
        CHECK(!locked_sync(file_fd(client, fd)));
        CHECK(!file_close(client, fd));
        fd = fresh;
        int replacement = file_open(client, "/replacement.bin", O_CREAT | O_RDWR, 0666); CHECK(replacement >= 0);
        CHECK(io(replacement, "retain", 6, true, false, 0) == 6);
        CHECK(!rename_path("/orphan.bin", "/replacement.bin"));
        CHECK(!locked_stat(file_fd(client, replacement)->node, &st) && !st.st_nlink);
        CHECK(io(replacement, data, 6, false, true, 0) == 6 && !memcmp(data, "retain", 6));
        CHECK(!file_close(client, replacement));
        /* The last legacy handle, rather than the last native fd, releases
         * a mixed-family orphan. Both families observe native writes. */
        old = vfs_open(&table, "C:/replacement.bin", VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0); CHECK(old >= 0);
        CHECK(io(fd, "last", 4, true, false, 0) == 4);
        CHECK(!remove_path_native("/replacement.bin", false));
        CHECK(!file_close(client, fd));
        size_t done; CHECK(!vfs_read(&table, old, data, 4, &done) && done == 4 && !memcmp(data, "last", 4));
        CHECK(!vfs_close(&table, old)); fd = -1;
        puts("files open-unlink/replacement: native+legacy lifetime, detached writes/truncate, slot reuse, nlink and final-chain release PASS");
    }
    if (fd >= 0) CHECK(!file_close(client, fd));
    fd = file_open(client, "/tracked.bin", O_CREAT | O_RDWR, 0666); CHECK(fd >= 0);
    CHECK(io(fd, "live", 4, true, false, 0) == 4);
    old = vfs_open(&table, "C:/tracked.bin", VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0); CHECK(old >= 0);
    CHECK(!rename_path("/tracked.bin", "/Full/long tracked name.bin"));
    size_t transferred;
    CHECK(!vfs_read(&table, old, data, 4, &transferred) && transferred == 4 && !memcmp(data,"live",4));
    CHECK(!vfs_write(&table, old, "!", 1, &transferred) && transferred == 1);
    CHECK(file_fd(client,fd)->node->entry.size == 5 && io(fd,data,5,false,true,0) == 5 && !memcmp(data,"live!",5));
    if (fat_native_ready && fat_native_ready()) {
        CHECK(!remove_path_native("/Full/long tracked name.bin",false));
        CHECK(!file_close(client,fd) && !vfs_close(&table,old));
    } else {
        CHECK(!file_close(client,fd) && !vfs_close(&table,old));
        CHECK(!remove_path_native("/Full/long tracked name.bin",false));
    }
    struct file_ledger start, end;
    files_snapshot(space,&start);
    for (unsigned i=0;i<32;i++) {
        fd=file_open(client,"/churn.bin",O_CREAT|O_EXCL|O_RDWR,0666); CHECK(fd>=0);
        CHECK(!file_close(client,fd) && !remove_path_native("/churn.bin",false));
    }
    files_snapshot(space,&end); CHECK(start.nodes == end.nodes && start.pins == end.pins);
    puts("files namespace lifetime: legacy handles follow rename; create/remove churn retains no dead nodes PASS");
    bool was_ro = volumes[0].readonly; volumes[0].readonly = true;
    CHECK(file_open(client, "/ro-created", O_CREAT | O_WRONLY, 0666) == -EROFS);
    volumes[0].readonly = was_ro;
    vfs_table_destroy(&table);
    puts("files inheritance/share: shared cwd/offsets, legacy/native share conflicts and metadata, readonly refusal PASS");
}

static bool overwrite_calendar(uint16_t *date, uint16_t *time, uint8_t *tenths)
{
    *date = (46u << 9) | (10u << 5) | 16;
    *time = 0; *tenths = 0;
    return true;
}

static void test_overwrite_ctime(void)
{
    struct vfs_table table; CHECK(!vfs_table_init(&vfs, &table, 2));
    for (unsigned fallback = 0; fallback < 2; fallback++) {
        fs_set_calendar_clock(fallback ? 0 : overwrite_calendar);
        file_clock_init(42, false, false, 0, 0, 0, 0);
        int fd = file_open(client, "/ctime.bin", O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0);
        CHECK(io(fd, "a", 1, true, true, 0) == 1);
        int old = vfs_open(&table, "C:/ctime.bin", VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0); CHECK(old >= 0);
        struct px_node *node = file_fd(client, fd)->node;
        struct fat_entry entry = node->entry;
        struct ciuki_stat before, after;
        CHECK(!locked_stat(node, &before));
        for (unsigned legacy = 0; legacy < 2; legacy++) {
            for (unsigned repeat = 0; repeat < 2; repeat++) {
                /* The valid sample remains in one packed FAT interval. The
                 * fallback also stays fixed when more than two seconds pass. */
                g_ticks += fallback ? 2100 : 100;
                char byte = (char)('b' + legacy * 2 + repeat);
                if (legacy) {
                    uint64_t position; size_t done;
                    CHECK(!vfs_seek(&table, old, 0, VFS_SEEK_SET, &position) && !position);
                    CHECK(!vfs_write(&table, old, &byte, 1, &done) && done == 1);
                } else CHECK(io(fd, &byte, 1, true, true, 0) == 1);
                CHECK(!memcmp(&entry, &node->entry, sizeof(entry)));
                CHECK(!memcmp(&entry, &table.handles[old]->node->entry, sizeof(entry)));
                CHECK(!locked_stat(node, &after));
                struct ciuki_timespec now; CHECK(!file_clock_now(CLOCK_REALTIME, client, &now));
                CHECK(after.st_ctim.tv_sec == now.tv_sec && after.st_ctim.tv_nsec == now.tv_nsec);
                CHECK(after.st_ctim.tv_sec > before.st_ctim.tv_sec ||
                      (after.st_ctim.tv_sec == before.st_ctim.tv_sec && after.st_ctim.tv_nsec > before.st_ctim.tv_nsec));
                CHECK(after.st_mtim.tv_sec == before.st_mtim.tv_sec && after.st_mtim.tv_nsec == before.st_mtim.tv_nsec);
                char readback; CHECK(io(fd, &readback, 1, false, true, 0) == 1 && readback == byte);
                before = after;
            }
            g_ticks += 100;
            if (legacy) {
                size_t done = 1; CHECK(!vfs_write(&table, old, "", 0, &done) && !done);
            } else CHECK(!io(fd, "", 0, true, true, 0));
            CHECK(!locked_stat(node, &after));
            CHECK(after.st_ctim.tv_sec == before.st_ctim.tv_sec && after.st_ctim.tv_nsec == before.st_ctim.tv_nsec);
        }
        CHECK(!vfs_close(&table, old) && !file_close(client, fd));
        CHECK(!remove_path_native("/ctime.bin", false));
    }
    fs_set_calendar_clock(0);
    vfs_table_destroy(&table);
    puts("files overwrite ctime: native+legacy repeated writes, unchanged FAT entry, advancing clock, fixed/fallback timestamps, zero-length no-ops PASS");
}

struct append_test { struct file_description *description; char byte; };
static void *append_worker(void *arg)
{
    struct append_test *test = arg;
    char block[4]; memset(block, test->byte, sizeof(block));
    for (unsigned i = 0; i < 16; i++) {
        size_t done = 0;
        vfs_lock(&vfs,0);
        int err = file_io_locked(test->description, block, sizeof(block), true, false, 0, &done);
        vfs_unlock(&vfs);
        if (err || done != sizeof(block)) return (void *)1;
    }
    return 0;
}
static void test_concurrent_append(void)
{
    int a=file_open(client,"/parallel.bin",O_CREAT|O_RDWR|O_APPEND,0666);
    int b=file_open(client,"/parallel.bin",O_RDWR|O_APPEND,0); CHECK(a>=0 && b>=0);
    struct append_test arg[2]={{file_fd(client,a),'A'},{file_fd(client,b),'B'}};
    pthread_t workers[2];
    for (unsigned i=0;i<2;i++) CHECK(!pthread_create(&workers[i],0,append_worker,&arg[i]));
    for (unsigned i=0;i<2;i++) { void *result; CHECK(!pthread_join(workers[i],&result) && !result); }
    char bytes[128]; CHECK(io(a,bytes,sizeof(bytes),false,true,0)==sizeof(bytes));
    unsigned as=0,bs=0;
    for (unsigned i=0;i<sizeof(bytes);i+=4) {
        CHECK(bytes[i]=='A' || bytes[i]=='B');
        as+=bytes[i]=='A'; bs+=bytes[i]=='B';
        for (unsigned j=1;j<4;j++) CHECK(bytes[i+j]==bytes[i]);
    }
    CHECK(as==16 && bs==16); all_closed();
    puts("files concurrent append: two host threads, two descriptions, 32 indivisible records PASS");
}

/* Each injected failure uses the original fake device and cache. A failed
 * filesystem is abandoned, never 'recovered' by clearing its sticky error. */
static void test_write_failures(const char *path)
{
    for (unsigned which=0;which<3;which++) {
        if (which==2 && (!fat_native_ready || !fat_native_ready())) continue;
        CHECK(!fake_open(&disk[0],path)); disk[0].undo_enabled=true;
        CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
        CHECK(!fat_mount(&volumes[0],&cache,&disk[0].dev,0,disk[0].dev.capacity,true));
        CHECK(!vfs_attach(&vfs,2,&volumes[0]) && !files_attach(&vfs,&space));
        client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
        client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
        int fd=file_open(client,"/fault.bin",O_CREAT|O_RDWR,0666); CHECK(fd>=0);
        CHECK(io(fd,"old",3,true,false,0)==3);
        if (which==0) {
            disk[0].fail_flush=true;
            /* fx-acc26 round 3: the write completes into the write-behind
             * cache; the failed device flush surfaces at the completion
             * sync, makes the volume read-only and stays sticky. */
            CHECK(io(fd,"new",3,true,true,0)==3);
            CHECK(locked_sync(file_fd(client,fd))==-EIO && locked_sync(file_fd(client,fd))==-EIO);
            CHECK(file_fd(client,fd)->position==3 && volumes[0].readonly);
            /* fx-vcache: close retires the descriptor without a flush but
             * reports the known lazy-write error to the native caller once. */
            CHECK(file_close(client,fd)==-EIO && file_close(client,fd)==-EBADF);
        } else if (which==1) {
            disk[0].fail_write=volumes[0].fsinfo;
            CHECK(io(fd,"new",3,true,true,volumes[0].spc*512)==3); /* allocation/owning entry committed */
            /* fx-acc26 round 3: the FSInfo hint is written by the completion
             * sync of the write-behind batch, which reports the fault. */
            CHECK(locked_sync(file_fd(client,fd))==-EIO && volumes[0].readonly && locked_sync(file_fd(client,fd))==-EIO);
            CHECK(file_close(client,fd)==-EIO && file_close(client,fd)==-EBADF);   /* fx-vcache, as above */
        } else {
            CHECK(!remove_path_native("/fault.bin",false)); disk[0].fail_flush=true;
            /* fx-vcache (docs/design/fat-metadata-write-behind.md, "Ordinary
             * native/Win32 close"): the orphan's last close publishes its
             * release without forcing a volume sync and removes the fd exactly
             * once; the delayed flush error is retained after the handle is
             * gone and surfaces, sticky, at the next explicit drain. */
            CHECK(file_close(client,fd)==0 && file_close(client,fd)==-EBADF);
            CHECK(cache_barrier(&cache,&disk[0].dev)==-FS_EIO && cache_barrier(&cache,&disk[0].dev)==-FS_EIO);
            struct cache_completion state; CHECK(!cache_completion(&cache,&disk[0].dev,&state) && state.error==-FS_EIO);
        }
        all_closed(); stop_collect(client);
        vfs_destroy(&vfs); cache_destroy(&cache); fake_reset(&disk[0]); fake_close(&disk[0]);
        CHECK(!pages_used && heap_blocks==1);
    }
    puts("files write faults: precommit flush EIO at the completion sync, postcommit positive count, sticky fsync error, close reports the lazy-write error once, teardown ledger PASS");
    if (fat_native_ready && fat_native_ready()) puts("files close fault: orphan release removes fd exactly once without a forced sync; the delayed EIO is retained for the next explicit drain PASS");
}

static void sleep_interrupt(void) { if (g_ticks==1010) client_thread->interrupted=true; }
static void test_clocks(void)
{
    int64_t utc;
    CHECK(clock_fat_utc((20u<<9)|(2u<<5)|29,0,&utc) && utc==951782400);
    CHECK(!clock_fat_utc((120u<<9)|(2u<<5)|29,0,&utc));
    CHECK(!clock_fat_utc(0,0,&utc));
    file_clock_init(42,false,false,0,0,0,123);
    struct clock_seed seed; file_clock_snapshot(&seed); CHECK(!seed.source && seed.utc==42 && !seed.tick);
    struct ciuki_timespec now; g_ticks=1234;
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&now) && now.tv_sec==43 && now.tv_nsec==234000000);
    file_clock_init(42,true,true,(20u<<9)|(1u<<5)|1,0,100,1000);
    file_clock_snapshot(&seed); CHECK(seed.source==1 && seed.utc==946684801 && seed.tick==1000);
    CHECK(!file_clock_now(CLOCK_REALTIME,client,&now) && now.tv_sec==946684801 && now.tv_nsec==234000000);
    file_clock_init(42,true,false,0,0,0,123);
    file_clock_snapshot(&seed); CHECK(!seed.source && seed.qualified && !seed.valid && !seed.tick);
    CHECK(!file_clock_res(CLOCK_PROCESS_CPUTIME_ID,&now) && !now.tv_sec && now.tv_nsec==1000000);
    CHECK(file_clock_res(3,&now)==-EINVAL && file_clock_now(3,client,&now)==-EINVAL);
    client->cpu_ticks=0; client_thread->task->state=T_RUNNING;
    for (unsigned i=0;i<100;i++) file_clock_tick();
    CHECK(!file_clock_now(CLOCK_PROCESS_CPUTIME_ID,client,&now) && now.tv_nsec==100000000);
    client_thread->task->state=T_BLOCKED; file_clock_tick(); CHECK(client->cpu_ticks==100); client_thread->task->state=T_RUNNING;
    uint64_t end;
    struct ciuki_timespec request={.tv_nsec=1};
    CHECK(!file_sleep_deadline(&request,7,&end) && end==8);
    request.tv_nsec=1000001; CHECK(!file_sleep_deadline(&request,7,&end) && end==9);
    CHECK(file_sleep_deadline(&request,UINT64_MAX-1,&end)==-EOVERFLOW);
    request=(struct ciuki_timespec){.tv_sec=INT64_MAX}; CHECK(file_sleep_deadline(&request,0,&end)==-EOVERFLOW);
    request=(struct ciuki_timespec){.tv_sec=-1}; CHECK(file_sleep_deadline(&request,0,&end)==-EINVAL);
    request=(struct ciuki_timespec){.tv_nsec=1000000000}; CHECK(file_sleep_deadline(&request,0,&end)==-EINVAL);
    request=(struct ciuki_timespec){.reserved=1}; CHECK(file_sleep_deadline(&request,0,&end)==-EINVAL);
    request=(struct ciuki_timespec){.tv_nsec=20000000}; CHECK(!ua_write(client->memory,USER,&request,sizeof(request)));
    g_ticks=1000; CHECK(call(CIUKI_SYS_NANOSLEEP,USER,USER2,0,0,0)==0 && g_ticks==1020);
    CHECK(!ua_read(client->memory,&now,USER2,sizeof(now)) && !now.tv_sec && !now.tv_nsec);
    g_ticks=1000; on_schedule=sleep_interrupt;
    CHECK(call(CIUKI_SYS_NANOSLEEP,USER,USER2,0,0,0)==-EINTR && g_ticks==1010);
    CHECK(!ua_read(client->memory,&now,USER2,sizeof(now)) && !now.tv_sec && now.tv_nsec==10000000);
    on_schedule=0; client_thread->interrupted=false;
    puts("files clocks: RTC/build selection, UTC leap days, 1ms CPU accounting, rounding/overflow, sleep/EINTR remainder PASS");
}
static void test_uname(void)
{
    CHECK(sizeof(struct ciuki_utsname) == 336 && offsetof(struct ciuki_utsname, abi_version) == 328 &&
          offsetof(struct ciuki_utsname, realtime_source) == 332);
    for (unsigned rtc = 0; rtc < 2; rtc++) {
        file_clock_init(42, rtc, rtc, (20u << 9) | (1u << 5) | 1, 0, 0, 1000);
        uint8_t canary[sizeof(struct ciuki_utsname) + 2]; memset(canary, 0xa5, sizeof(canary));
        CHECK(!ua_write(client->memory, USER, canary, sizeof(canary)));
        CHECK(!call(CIUKI_SYS_UNAME, USER + 1, 0, 0, 0, 0));
        CHECK(!ua_read(client->memory, canary, USER, sizeof(canary)) && canary[0] == 0xa5 && canary[sizeof(canary)-1] == 0xa5);
        struct ciuki_utsname u; memcpy(&u, canary + 1, sizeof(u));
        CHECK(!strcmp(u.sysname, "CiukiOS") && !strcmp(u.nodename, "ciuki") && !strcmp(u.machine, "i686"));
        CHECK(!strcmp(u.release, "unknown") && !strcmp(u.version, "unknown") && u.abi_version == 1 && u.realtime_source == rtc);
        CHECK(!u.reserved[0] && !u.reserved[1] && !u.reserved[2]);
        CHECK(!u.sysname[64] && !u.nodename[64] && !u.release[64] && !u.version[64] && !u.machine[64]);
    }
    CHECK(call(CIUKI_SYS_UNAME, CIUKI_IMAGE_BASE, 0, 0, 0, 0) == -EFAULT);
    CHECK(call(CIUKI_SYS_UNAME, UINT32_MAX - 8, 0, 0, 0, 0) == -EFAULT);
    CHECK(call(CIUKI_SYS_UNAME, USER + 2 * PAGE_SIZE - 8, 0, 0, 0, 0) == -EFAULT);
    puts("files uname: 336-byte layout, identity/build, RTC/fallback agreement, zero padding, bad ranges PASS");
}
#ifdef FD_TABLE_STACK_TEST
#define main files_fixture_main
#endif
static unsigned optical_writes;
static int native_optical_read(struct blkdev *b,uint64_t lba,uint32_t count,void *out)
{
    int e=blkdev_range(b,lba,count); if (e) return e;
    return fseek(b->ctx,(long)(lba*2048),SEEK_SET) || fread(out,2048,count,b->ctx)!=count ? -FS_EIO : 0;
}
static int native_optical_write(struct blkdev *b,uint64_t lba,uint32_t count,const void *out)
{ (void)b; (void)lba; (void)count; (void)out; optical_writes++; return -FS_EROFS; }
static void test_optical_native(void)
{
    FILE *f=fopen("build/host/optical/fixture-0.iso","rb"); CHECK(f);
    CHECK(!fseek(f,0,SEEK_END)); long size=ftell(f);
    struct blkdev b={.read=native_optical_read,.write=native_optical_write,.capacity=(uint64_t)size/2048,
        .sector_size=2048,.media_generation=1,.ctx=f};
    struct fs_ro_volume ro;
    CHECK(!fs_ro_mount(&ro,&iso9660_ops,&cache,&b,0,b.capacity)); CHECK(!vfs_attach_ro(&vfs,4,&ro));
    struct px_path path; CHECK(!resolve_path("/mnt/e/DATA/ODD.BIN",&path));
    struct ciuki_stat st; CHECK(!locked_stat(path.node,&st) && st.st_size==4099 && (st.st_mode&0777)==0444);
    int fd=file_open(client,"/mnt/e/DATA/ODD.BIN",O_RDONLY,0); CHECK(fd>=0);
    uint8_t bytes[11]; CHECK(io(fd,bytes,11,false,false,0)==11);
    for (unsigned i=0;i<sizeof(bytes);i++) CHECK(bytes[i]==(uint8_t)(i*17+3));
    CHECK(file_open(client,"/mnt/e/absent",O_RDONLY|O_CREAT,0666)==-EROFS);
    /* fx-redsd D1: O_CREAT without O_EXCL opens an existing file read-only
     * (Linux lookup_open, NT CDFS FILE_OPEN_IF); O_EXCL, write access and a
     * directory stay refused. */
    int again=file_open(client,"/mnt/e/DATA/ODD.BIN",O_RDONLY|O_CREAT,0666); CHECK(again>=0 && again!=fd);
    CHECK(io(again,bytes,1,false,false,0)==1 && bytes[0]==3); CHECK(!file_close(client,again));
    CHECK(file_open(client,"/mnt/e/DATA/ODD.BIN",O_RDONLY|O_CREAT|O_EXCL,0666)==-EROFS);
    CHECK(file_open(client,"/mnt/e/DATA/ODD.BIN",O_RDWR|O_CREAT,0666)==-EROFS);
    CHECK(file_open(client,"/mnt/e/DATA",O_RDONLY|O_CREAT,0666)==-EISDIR);
    CHECK(file_open(client,"/mnt/e/DATA/ODD.BIN",O_WRONLY|O_TRUNC,0)==-EROFS);
    CHECK(io(fd,bytes,1,true,false,0)==-EROFS);
    CHECK(locked_truncate(file_fd(client,fd),0)==-EROFS);
    CHECK(!locked_sync(file_fd(client,fd)));
    CHECK(make_dir("/mnt/e/absent")==-EROFS); CHECK(remove_path_native("/mnt/e/DATA/ODD.BIN",false)==-EROFS);
    CHECK(rename_path("/mnt/e/DATA/ODD.BIN","/mnt/e/DATA/renamed")==-EROFS);
    CHECK(!px_chdir(client,"/mnt/e/DATA")); b.media_generation++;
    CHECK(io(fd,bytes,1,false,false,0)==-EIO && !vfs_drive_present(&vfs,4));
    CHECK(resolve_path(".",&path)==-ENOENT);
    CHECK(!fs_ro_mount(&ro,&iso9660_ops,&cache,&b,0,b.capacity)); CHECK(!vfs_attach_ro(&vfs,4,&ro));
    CHECK(io(fd,bytes,1,false,false,0)==-EIO); CHECK(!file_close(client,fd)); CHECK(!px_chdir(client,"/"));
    CHECK(!vfs_detach(&vfs,4)); CHECK(!optical_writes); fclose(f);
    puts("native optical: PASS (64-bit metadata/read, EROFS mutations, stale descriptions/cwd, remount identity, zero writes)");
}
static void test_launch_reads(void)
{
    files_launch_verbose=true;
    int fd=file_open(client,"/launch-read.bin",O_CREAT|O_RDWR,0666); CHECK(fd>=0);
    unsigned char buffer[5000]; memset(buffer,0x71,sizeof(buffer));
    CHECK(io(fd,buffer,sizeof(buffer),true,false,0)==sizeof(buffer));
    client->launch=(struct proc_launch){.active=true};
    CHECK(io(fd,buffer,4096,false,true,0)==4096);
    CHECK(client->launch.volume_reads==1 && client->launch.volume_bytes==4096 && client->launch.volume_max==4096);
    CHECK(io(fd,buffer,4096,false,true,4096)==904);
    CHECK(client->launch.volume_reads==2 && client->launch.volume_bytes==5000);
    CHECK(io(fd,buffer,4096,false,true,5000)==0);
    CHECK(client->launch.volume_reads==3 && client->launch.volume_bytes==5000);
    struct ciuki_file snapshot; CHECK(!image_open(client->cwd,"/launch-read.bin",&snapshot));
    CHECK(client->launch.volume_reads==4 && client->launch.volume_bytes==10000 && client->launch.volume_max==5000);
    uint64_t reads=client->launch.volume_reads;
    CHECK(!snapshot.read(snapshot.cookie,0,buffer,sizeof(buffer)));
    CHECK(client->launch.volume_reads==reads); /* immutable RAM snapshot isn't disk payload */
    snapshot.close(snapshot.cookie);
    client->launch.finished=true;
    CHECK(io(fd,buffer,10,false,true,0)==10 && client->launch.volume_reads==reads);
    memset(&client->launch,0,sizeof(client->launch)); CHECK(!file_close(client,fd));
    CHECK(!remove_path_native("/launch-read.bin",false));
    files_launch_verbose=false;
    puts("PASS native launch read accounting: short read, EOF, batched immutable snapshot once, stop at first frame");
}
/* fx-8: an executable's snapshot holds the bytes the loader reads, not its
 * debug sections. Layout of the built-in programs (readelf): headers, R+X
 * text, R rodata, RW data, then DWARF and the section table at the end.
 * The pre-fx-8 snapshot read the whole file (NetSurf 13.5 MB for 2.6 MB of
 * PT_LOAD bytes; 3.9 s on the T23 trial 423b803a). */
static void test_launch_sparse(void)
{
    const uint32_t text=3*PAGE_SIZE+100, rodata=2*PAGE_SIZE+7, data=PAGE_SIZE+9, debug=1536*1024;
    const uint32_t text_off=PAGE_SIZE, rodata_off=5*PAGE_SIZE, data_off=8*PAGE_SIZE, debug_off=10*PAGE_SIZE;
    const uint32_t shoff=debug_off+debug, bytes=shoff+5*sizeof(struct elf_shdr);
    uint8_t *file=calloc(1,bytes), *readback=malloc(bytes); CHECK(file && readback);
    for (uint32_t i=PAGE_SIZE;i<shoff;i++) file[i]=(uint8_t)(i*13+(i>>9));
    struct elf_header h={.ident={0x7f,'E','L','F',1,1,1},.type=2,.machine=3,.version=1,
        .entry=CIUKI_IMAGE_BASE,.phoff=sizeof(h),.shoff=shoff,.ehsize=sizeof(h),
        .phentsize=sizeof(struct elf_phdr),.phnum=4,.shentsize=sizeof(struct elf_shdr),.shnum=5};
    struct elf_phdr ph[4]={
        {1,text_off,CIUKI_IMAGE_BASE,CIUKI_IMAGE_BASE,text,text,5,PAGE_SIZE},
        {1,rodata_off,CIUKI_IMAGE_BASE+4*PAGE_SIZE,0,rodata,rodata,4,PAGE_SIZE},
        {1,data_off,CIUKI_IMAGE_BASE+8*PAGE_SIZE,0,data,data+3*PAGE_SIZE,6,PAGE_SIZE},
        {0x6474e551,0,0,0,0,0,6,0}};
    struct elf_shdr sh[5]={{0},{.type=1,.offset=text_off,.size=text},{.type=1,.offset=rodata_off,.size=rodata},
        {.type=8,.offset=data_off+data,.size=3*PAGE_SIZE},{.type=1,.offset=debug_off,.size=debug}};
    memcpy(file,&h,sizeof(h)); memcpy(file+sizeof(h),ph,sizeof(ph)); memcpy(file+shoff,sh,sizeof(sh));
    int fd=file_open(client,"/launch-sparse.elf",O_CREAT|O_RDWR,0666); CHECK(fd>=0);
    for (uint32_t at=0;at<bytes;at+=BLKDEV_READ_BYTES) {
        uint32_t n=bytes-at<BLKDEV_READ_BYTES ? bytes-at : BLKDEV_READ_BYTES;
        CHECK(io(fd,file+at,n,true,true,at)==(int)n);
    }
    cold_cache_after_write(fd);
    files_launch_verbose=true; client->launch=(struct proc_launch){.active=true};
    unsigned pages=pages_used;
    struct ciuki_file snapshot; CHECK(!image_open(client->cwd,"/launch-sparse.elf",&snapshot));
    /* First 64 KiB run (headers, text, rodata, data) plus the section table's page. */
    uint64_t read=client->launch.volume_bytes;
    printf("fx-8 snapshot: file=%u read_bytes=%llu read_requests=%llu pages=%u (loadable %u)\n",bytes,
           (unsigned long long)read,(unsigned long long)client->launch.volume_reads,pages_used-pages,text+rodata+data);
    CHECK(snapshot.bytes==bytes && read==BLKDEV_READ_BYTES+(bytes-shoff) && client->launch.volume_reads==2);
    CHECK(read*10<bytes);   /* the whole-file snapshot read 1.6 MB here */
    CHECK(!snapshot.read(snapshot.cookie,text_off,readback,text) && !memcmp(readback,file+text_off,text));
    CHECK(!snapshot.read(snapshot.cookie,shoff,readback,sizeof(sh)) && !memcmp(readback,file+shoff,sizeof(sh)));
    CHECK(snapshot.read(snapshot.cookie,debug_off+32*PAGE_SIZE,readback,16)==-ENOEXEC);   /* past the first run */
    /* The loader's own reads are satisfied: validation and the mapped bytes. */
    struct elf_image im; CHECK(!elf_validate(&snapshot,&im) && im.count==3);
    struct uaddr u; CHECK(!ua_init(&u,&u)); CHECK(!elf_load(&snapshot,&im,&u));
    CHECK(!ua_read(&u,readback,CIUKI_IMAGE_BASE,text) && !memcmp(readback,file+text_off,text));
    CHECK(!ua_read(&u,readback,CIUKI_IMAGE_BASE+4*PAGE_SIZE,rodata) && !memcmp(readback,file+rodata_off,rodata));
    CHECK(!ua_read(&u,readback,CIUKI_IMAGE_BASE+8*PAGE_SIZE,data+3*PAGE_SIZE) && !memcmp(readback,file+data_off,data));
    for (uint32_t i=data;i<data+3*PAGE_SIZE;i++) CHECK(!readback[i]);
    ua_destroy(&u); snapshot.close(snapshot.cookie);
    CHECK(pages_used==pages);
    /* Segments past the first run and a section table inside a segment. */
    struct elf_phdr far=ph[2]; far.offset=debug_off+64*PAGE_SIZE; far.filesz=PAGE_SIZE; far.memsz=PAGE_SIZE;
    memcpy(file+sizeof(h)+2*sizeof(struct elf_phdr),&far,sizeof(far));
    CHECK(io(fd,file,PAGE_SIZE,true,true,0)==PAGE_SIZE);
    cold_cache_after_write(fd); client->launch=(struct proc_launch){.active=true};
    CHECK(!image_open(client->cwd,"/launch-sparse.elf",&snapshot));
    CHECK(client->launch.volume_bytes==BLKDEV_READ_BYTES+PAGE_SIZE+(bytes-shoff) && client->launch.volume_reads==3);
    CHECK(!elf_validate(&snapshot,&im) && !ua_init(&u,&u) && !elf_load(&snapshot,&im,&u));
    CHECK(!ua_read(&u,readback,CIUKI_IMAGE_BASE+8*PAGE_SIZE,PAGE_SIZE) && !memcmp(readback,file+far.offset,PAGE_SIZE));
    ua_destroy(&u); snapshot.close(snapshot.cookie);
    /* Digests (the F2 app gate's provenance) open every byte. */
    client->launch=(struct proc_launch){.active=true};
    CHECK(!image_open_whole(client->cwd,"/launch-sparse.elf",&snapshot) && client->launch.volume_bytes==bytes);
    CHECK(!snapshot.read(snapshot.cookie,0,readback,bytes) && !memcmp(readback,file,bytes));
    snapshot.close(snapshot.cookie);
    /* Not an ELF header the loader accepts: the whole file, as before. */
    file[0]='M'; file[1]='Z'; CHECK(io(fd,file,2,true,true,0)==2);
    client->launch=(struct proc_launch){.active=true};
    CHECK(!image_open(client->cwd,"/launch-sparse.elf",&snapshot));
    CHECK(client->launch.volume_bytes==bytes);
    CHECK(!snapshot.read(snapshot.cookie,0,readback,bytes) && !memcmp(readback,file,bytes));
    snapshot.close(snapshot.cookie);
    /* A section table that leaves the file keeps elf_validate's refusal. */
    file[0]=0x7f; file[1]='E'; ((struct elf_header *)file)->shoff=bytes-8; CHECK(io(fd,file,sizeof(h),true,true,0)==sizeof(h));
    client->launch=(struct proc_launch){.active=true};
    CHECK(!image_open(client->cwd,"/launch-sparse.elf",&snapshot));
    CHECK(client->launch.volume_bytes==bytes && elf_validate(&snapshot,&im)==-ENOEXEC);
    snapshot.close(snapshot.cookie);
    CHECK(pages_used==pages);
    memset(&client->launch,0,sizeof(client->launch)); files_launch_verbose=false;
    CHECK(!file_close(client,fd)); CHECK(!remove_path_native("/launch-sparse.elf",false));
    free(file); free(readback);
    puts("PASS fx-8 executable snapshot: loader byte set only (headers, PT_LOAD, section table), forward runs, "
         "unchanged ELF validation/load, whole file for non-ELF and malformed headers, no page leak");
}
/* q3exec: a PE image's snapshot is its Win32 loader view. The header values
 * are those of id Software's Q3ADemo.exe (MindVision Installer VISE 3.x,
 * 48,907,862 bytes): e_lfanew 0xF0, file and section alignment 0x1000,
 * SizeOfHeaders 0x1000, SizeOfImage 0x12000 and five sections whose raw data
 * ends at 0x11000, followed by the installer's payload, which starts with
 * "ESIV" and ends with the "ESIV" + payload-offset trailer the stub seeks to
 * (its _llseek(-8, FILE_END)). Before q3exec the 32 MiB limit refused the file
 * by its size (fdtable.c image_snapshot_open, ENOEXEC: "Exec format error"),
 * and any PE was snapshotted, hashed and copied whole. */
#define Q3_VIEW 0x11000u
static void q3_put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void q3_put32(uint8_t *p, uint32_t v) { q3_put16(p, v); q3_put16(p + 2, v >> 16); }
static void q3_stub(uint8_t *file, uint32_t bytes)
{
    static const uint32_t sections[5][5] = {   /* VirtualSize, RVA, SizeOfRawData, PointerToRawData, flags */
        {0xbfcc,0x1000,0xc000,0x1000,0x60000020},{0xcf2,0xd000,0x1000,0xd000,0x40000040},
        {0x198c,0xe000,0x1000,0xe000,0xc0000040},{0xc0,0x10000,0x1000,0xf000,0xc0000040},
        {0x1000,0x11000,0x1000,0x10000,0x40000040}};
    static const char *names[5] = {".text",".rdata",".data",".data1",".rsrc"};
    for (uint32_t i = 0; i < bytes; i++) file[i] = (uint8_t)(i * 7 + (i >> 11));
    memset(file, 0, 0x1000);
    file[0] = 'M'; file[1] = 'Z'; q3_put32(file + 60, 0xf0);
    uint8_t *pe = file + 0xf0, *op = pe + 24;
    memcpy(pe, "PE\0\0", 4); q3_put16(pe + 4, 0x14c); q3_put16(pe + 6, 5); q3_put32(pe + 8, 0x375ee349);
    q3_put16(pe + 20, 0xe0); q3_put16(pe + 22, 0x10f);
    q3_put16(op, 0x10b); q3_put32(op + 16, 0x71a0); q3_put32(op + 28, 0x400000);
    q3_put32(op + 32, 0x1000); q3_put32(op + 36, 0x1000); q3_put16(op + 40, 4); q3_put16(op + 48, 4);
    q3_put32(op + 56, 0x12000); q3_put32(op + 60, 0x1000); q3_put16(op + 68, 2);
    q3_put32(op + 72, 0x100000); q3_put32(op + 76, 0x1000); q3_put32(op + 80, 0x100000); q3_put32(op + 84, 0x1000);
    q3_put32(op + 92, 16);
    q3_put32(op + 96 + 8, 0xd5c8); q3_put32(op + 100 + 8, 0x50);       /* imports */
    q3_put32(op + 96 + 16, 0x11000); q3_put32(op + 100 + 16, 0x4d8);   /* resources */
    q3_put32(op + 96 + 96, 0xd000); q3_put32(op + 100 + 96, 0x150);    /* IAT */
    for (unsigned i = 0; i < 5; i++) {
        uint8_t *t = op + 0xe0 + i * 40;
        memcpy(t, names[i], strlen(names[i]));
        for (unsigned k = 0; k < 4; k++) q3_put32(t + 8 + k * 4, sections[i][k]);
        q3_put32(t + 36, sections[i][4]);
    }
    memcpy(file + Q3_VIEW, "ESIV", 4);
    memcpy(file + bytes - 8, "ESIV", 4); q3_put32(file + bytes - 4, Q3_VIEW);
}
/* A source that serves a file of any size from a generator and records the
 * furthest byte the snapshot asked for. */
struct q3_source { struct image_source base; const uint8_t *head; uint32_t head_bytes, reads; uint64_t furthest; };
static int q3_read(struct image_source *s, uint32_t offset, uint32_t bytes)
{
    struct q3_source *q = (struct q3_source *)s;
    for (uint32_t i = 0; i < bytes; i++) {
        uint32_t at = offset + i;
        s->buffer[i] = at < q->head_bytes ? q->head[at] : (uint8_t)(at * 7 + (at >> 11));
    }
    if ((uint64_t)offset + bytes > q->furthest) q->furthest = (uint64_t)offset + bytes;
    q->reads++;
    return 0;
}
static int q3_snapshot(const uint8_t *head, uint32_t head_bytes, uint32_t bytes, bool whole,
                       struct q3_source *q, struct file_image **out)
{
    static uint8_t buffer[BLKDEV_READ_BYTES];
    struct file_image *image = kzalloc(sizeof(*image)); CHECK(image);
    *q = (struct q3_source){ .base = { .read = q3_read, .buffer = buffer, .whole = whole }, .head = head, .head_bytes = head_bytes };
    image->bytes = bytes;
    int err = image_snapshot(image, &q->base);
    if (err) { image_close(image); image = 0; }
    *out = image;
    return err;
}
static void test_launch_pe_view(void)
{
    const uint32_t bytes = Q3_VIEW + 3 * BLKDEV_READ_BYTES + 1234;   /* overlay crosses FAT runs */
    uint8_t *file = malloc(bytes), *readback = malloc(bytes); CHECK(file && readback);
    q3_stub(file, bytes);
    int fd = file_open(client, "/launch-q3.exe", O_CREAT | O_RDWR, 0666); CHECK(fd >= 0);
    for (uint32_t at = 0; at < bytes; at += BLKDEV_READ_BYTES) {
        uint32_t n = bytes - at < BLKDEV_READ_BYTES ? bytes - at : BLKDEV_READ_BYTES;
        CHECK(io(fd, file + at, n, true, true, at) == (int)n);
    }
    cold_cache_after_write(fd);
    files_launch_verbose = true; client->launch = (struct proc_launch){ .active = true };
    unsigned pages = pages_used;
    struct ciuki_file snapshot; CHECK(!image_open(client->cwd, "/launch-q3.exe", &snapshot));
    /* The view only: the first 64 KiB run and the .rsrc page, never the payload. */
    CHECK(snapshot.bytes == Q3_VIEW && client->launch.volume_bytes == Q3_VIEW && client->launch.volume_reads == 2);
    CHECK(!snapshot.read(snapshot.cookie, 0, readback, Q3_VIEW) && !memcmp(readback, file, Q3_VIEW));
    CHECK(snapshot.read(snapshot.cookie, Q3_VIEW, readback, 4) == -EIO);    /* "ESIV" is not the image */
    snapshot.close(snapshot.cookie);
    /* The installer reads its payload through an ordinary descriptor. */
    CHECK(io(fd, readback, 8, false, true, bytes - 8) == 8 && !memcmp(readback, "ESIV", 4));
    CHECK(io(fd, readback, 4, false, true, Q3_VIEW) == 4 && !memcmp(readback, "ESIV", 4));
    /* Signed images map the same bytes: certificates remain file data. */
    const uint32_t certificate = (bytes - 16) & ~7u;
    q3_put32(file + 0xf0 + 24 + 96 + 32, certificate); q3_put32(file + 0xf0 + 24 + 100 + 32, 8);
    CHECK(io(fd, file, PAGE_SIZE, true, true, 0) == PAGE_SIZE);
    cold_cache_after_write(fd); client->launch = (struct proc_launch){ .active = true };
    CHECK(!image_open(client->cwd, "/launch-q3.exe", &snapshot));
    CHECK(snapshot.bytes == Q3_VIEW && client->launch.volume_bytes == Q3_VIEW);
    CHECK(!snapshot.read(snapshot.cookie, 0, readback, Q3_VIEW) && !memcmp(readback, file, Q3_VIEW));
    snapshot.close(snapshot.cookie);
    /* Even a malformed certificate pointer never expands an image mapping. */
    q3_put32(file + 0xf0 + 24 + 96 + 32, bytes); CHECK(io(fd, file, PAGE_SIZE, true, true, 0) == PAGE_SIZE);
    CHECK(!image_open(client->cwd, "/launch-q3.exe", &snapshot) && snapshot.bytes == Q3_VIEW);
    snapshot.close(snapshot.cookie);
    q3_put32(file + 0xf0 + 24 + 96 + 32, 0); q3_put32(file + 0xf0 + 24 + 100 + 32, 0);
    CHECK(io(fd, file, PAGE_SIZE, true, true, 0) == PAGE_SIZE);
    /* Digests open every byte, PE or not. */
    client->launch = (struct proc_launch){ .active = true };
    CHECK(!image_open_whole(client->cwd, "/launch-q3.exe", &snapshot) && snapshot.bytes == bytes);
    CHECK(client->launch.volume_bytes == bytes && !snapshot.read(snapshot.cookie, 0, readback, bytes) && !memcmp(readback, file, bytes));
    snapshot.close(snapshot.cookie);
    CHECK(pages_used == pages);
    memset(&client->launch, 0, sizeof(client->launch)); files_launch_verbose = false;
    CHECK(!file_close(client, fd)); CHECK(!remove_path_native("/launch-q3.exe", false));
    /* The real size: 48,907,862 bytes, larger than CIUKI_ELF_BYTES_MAX. */
    const uint32_t q3_bytes = 48907862u;
    CHECK(q3_bytes > CIUKI_ELF_BYTES_MAX);
    struct q3_source q; struct file_image *image;
    q3_stub(file, Q3_VIEW + 8); memcpy(file + Q3_VIEW, "ESIV", 4);
    CHECK(!q3_snapshot(file, Q3_VIEW, q3_bytes, false, &q, &image));
    CHECK(image->bytes == Q3_VIEW && image->pages == Q3_VIEW / PAGE_SIZE && q.furthest == Q3_VIEW && q.reads == 2);
    CHECK(!image_read(image, 0, readback, Q3_VIEW) && !memcmp(readback, file, Q3_VIEW));
    image_close(image);
    /* Over the limit: a view past 32 MiB, a non-PE file and the whole-file
     * open are refused without reading past the first run. */
    q3_put32(file + 0xf0 + 24 + 0xe0 + 4 * 40 + 20, CIUKI_ELF_BYTES_MAX);   /* .rsrc raw data at 32 MiB */
    CHECK(q3_snapshot(file, Q3_VIEW, q3_bytes, false, &q, &image) == -ENOEXEC && q.furthest == BLKDEV_READ_BYTES);
    q3_stub(file, Q3_VIEW + 8); file[0] = 'Z';
    CHECK(q3_snapshot(file, Q3_VIEW, q3_bytes, false, &q, &image) == -ENOEXEC && q.furthest == BLKDEV_READ_BYTES);
    file[0] = 'M';
    CHECK(q3_snapshot(file, Q3_VIEW, q3_bytes, true, &q, &image) == -ENOEXEC && q.furthest == BLKDEV_READ_BYTES);
    /* A header pointer past the loader limit is no view (and is never read). */
    q3_put32(file + 60, CIUKI_ELF_BYTES_MAX);
    CHECK(q3_snapshot(file, Q3_VIEW, q3_bytes, false, &q, &image) == -ENOEXEC && q.furthest == BLKDEV_READ_BYTES);
    CHECK(pages_used == pages);
    free(file); free(readback);
    puts("PASS q3exec PE snapshot: Win32 loader view (headers, sections, certificate), overlay unread and "
         "readable through a descriptor, 48.9 MB installer accepted, limit on the view, whole file for digests");
}
/* fx-peimage: the production paged image (fdtable.c) of a PE whose loader
 * view exceeds the 32 MiB snapshot bound: on a generated ISO 9660 CD (no
 * disc file: a 64 MiB + 8 KiB _winzip_-like section, as WinZip
 * Self-Extractor's) and on the FAT32 fixture (32 MiB + 64 KiB, as large as
 * the fixture volume allows) for the in-use rules. */
#define PAGED_RAW 1024u
static uint8_t paged_head[PAGED_RAW];
static uint32_t paged_view_bytes, paged_file_bytes;
static const char *paged_disc_label = "PAGED"; /* fx-peimage round 2: another disc's PVD label */
static uint8_t paged_byte(uint32_t o) { return o < PAGED_RAW ? paged_head[o] : (uint8_t)(o * 7u + (o >> 12) * 13u + 1u); }
static void paged_put16(uint8_t *p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void paged_put32(uint8_t *p, uint32_t v) { paged_put16(p,v); paged_put16(p+2,v>>16); }
static void paged_make(uint32_t payload, bool sign)
{
    uint8_t *h = paged_head, *o = h + 0x98, *t = o + 224;
    memset(h, 0, sizeof(paged_head));
    paged_put16(h, 0x5a4d); paged_put32(h + 60, 0x80); paged_put32(h + 0x80, 0x4550); paged_put16(h + 0x84, 0x14c);
    paged_put16(h + 0x86, 2); paged_put16(h + 0x94, 224); paged_put16(h + 0x96, 0x102);
    paged_put16(o, 0x10b); paged_put32(o + 16, 0x1000); paged_put32(o + 28, 0x400000); paged_put32(o + 32, 4096);
    paged_put32(o + 36, 512); paged_put32(o + 56, 0x2000 + ((payload + 4095) & ~4095u)); paged_put32(o + 60, 512);
    paged_put16(o + 68, 2); paged_put32(o + 92, 16);
    memcpy(t, ".text", 5); paged_put32(t + 8, 0x1000); paged_put32(t + 12, 0x1000); paged_put32(t + 16, 512);
    paged_put32(t + 20, 512); paged_put32(t + 36, 0x60000020);
    memcpy(t + 40, "_winzip_", 8); paged_put32(t + 48, payload); paged_put32(t + 52, 0x2000); paged_put32(t + 56, payload);
    paged_put32(t + 60, PAGED_RAW); paged_put32(t + 76, 0x42000040);
    h[512] = 0xc3;
    paged_view_bytes = PAGED_RAW + payload;
    paged_file_bytes = paged_view_bytes + (sign ? 1024u * 1024 + 8 : 0);
    if (sign) { paged_put32(o + 96 + 4 * 8, paged_view_bytes + 1024 * 1024); paged_put32(o + 100 + 4 * 8, 8); }
}
static void paged_both32(uint8_t *p, uint32_t v) { paged_put32(p, v); for (unsigned i = 0; i < 4; i++) p[4 + i] = (uint8_t)(v >> (24 - 8 * i)); }
static void paged_both16(uint8_t *p, uint32_t v) { paged_put16(p, v); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void paged_record(uint8_t *r, uint32_t lba, uint32_t bytes, uint8_t flags, const char *name, unsigned n)
{
    r[0] = (uint8_t)(33 + n + !(n & 1)); paged_both32(r + 2, lba); paged_both32(r + 10, bytes);
    r[18] = 125; r[19] = 11; r[20] = 25; r[25] = flags; paged_both16(r + 28, 1); r[32] = (uint8_t)n; memcpy(r + 33, name, n);
}
/* LBA 16 PVD, 17 terminator, 18 root directory, 19.. SETUP.EXE. */
static int paged_disc_read(struct blkdev *b, uint64_t lba, uint32_t count, void *out)
{
    if (lba + count > b->capacity) return -FS_EIO;
    for (uint32_t k = 0; k < count; k++) {
        uint8_t *s = (uint8_t *)out + k * 2048; uint64_t at = lba + k;
        memset(s, 0, 2048);
        if (at == 16 || at == 17) {
            s[0] = at == 16 ? 1 : 255; memcpy(s + 1, "CD001", 5); s[6] = 1;
            if (at == 16) {
                memset(s + 8, ' ', 64); memcpy(s + 40, paged_disc_label, strlen(paged_disc_label));
                paged_both32(s + 80, (uint32_t)b->capacity); paged_both16(s + 120, 1); paged_both16(s + 124, 1);
                paged_both16(s + 128, 2048); paged_record(s + 156, 18, 2048, 2, "\0", 1); s[881] = 1;
            }
        } else if (at == 18) {
            paged_record(s, 18, 2048, 2, "\0", 1); paged_record(s + 34, 18, 2048, 2, "\1", 1);
            paged_record(s + 68, 19, paged_file_bytes, 0, "SETUP.EXE;1", 11);
        } else if (at >= 19) {
            uint64_t off = (at - 19) * 2048;
            for (unsigned i = 0; i < 2048 && off + i < paged_file_bytes; i++) s[i] = paged_byte((uint32_t)(off + i));
        }
    }
    return 0;
}
static void paged_probe(struct file_image_backing *k, const struct ciuki_file *f, uint32_t at)
{
    uint8_t got[64];
    CHECK(!(f ? f->read(f->cookie, at, got, sizeof(got)) : file_image_backing_read(k, at, got, sizeof(got))));
    for (unsigned i = 0; i < sizeof(got); i++) CHECK(got[i] == paged_byte(at + i));
}
static void test_paged_image(void)
{
    const struct security_subject *subject = px_process_subject(client);
    paged_make(64u * 1024 * 1024 + 8192, true); /* signed: a certificate after a 1 MiB overlay */
    const uint32_t view = paged_view_bytes;
    struct blkdev b = { .read = paged_disc_read, .write = native_optical_write, .capacity = 19 + (paged_file_bytes + 2047) / 2048,
                        .sector_size = 2048, .media_generation = 1 };
    struct fs_ro_volume ro;
    CHECK(!fs_ro_mount(&ro, &iso9660_ops, &cache, &b, 0, b.capacity)); CHECK(!vfs_attach_ro(&vfs, 4, &ro));
    struct ciuki_file f; struct file_image_key key;
    /* The snapshot open keeps the bound; the keyed (image cache) open pages.
     * (The baseline follows the first resolution, which caches the node.) */
    CHECK(file_image_open_as(client->cwd, subject, "/mnt/e/SETUP.EXE", false, &f) == -ENOEXEC);
    unsigned pages = pages_used, heap = heap_blocks;
    CHECK(!file_image_open_keyed_as(client->cwd, subject, "/mnt/e/SETUP.EXE", &f, &key));
    struct file_image_backing *k = file_image_backing_of(&f);
    CHECK(k && f.bytes == view && view < paged_file_bytes && key.kind == FILE_IMAGE_KEY_RO && key.size == paged_file_bytes);
    CHECK(file_image_backing_attached(k) && file_image_backing_bytes(k) == view);
    /* Held: the first run's snapshot pages, a list page and the run buffer. */
    CHECK(pages_used - pages <= 2 * BLKDEV_READ_BYTES / PAGE_SIZE + 1);
    paged_probe(k, &f, 0); paged_probe(k, &f, PAGED_RAW); paged_probe(k, &f, 40u * 1024 * 1024 + 77);
    paged_probe(k, &f, view - 64);
    uint8_t got[16];
    CHECK(f.read(f.cookie, view - 8, got, 16) == -EIO); /* the overlay and certificate are no image bytes */
    /* Holds: the last one detaches (no node, no run buffer); an adopt from a
     * fresh open of the same version attaches it again. */
    file_image_backing_get(k); CHECK(!file_image_backing_hold(k));
    f.close(f.cookie);
    CHECK(file_image_backing_attached(k)); paged_probe(k, 0, 33u * 1024 * 1024 + 5);
    file_image_backing_unhold(k);
    CHECK(!file_image_backing_attached(k) && file_image_backing_read(k, PAGED_RAW, got, 4) == -ENXIO);
    CHECK(file_image_backing_hold(k) == -ENXIO);
    CHECK(pages_used == pages && heap_blocks == heap + 2); /* only the backing our reference keeps and its path */
    struct ciuki_file again; struct file_image_key key2;
    CHECK(!file_image_open_keyed_as(client->cwd, subject, "/mnt/e/SETUP.EXE", &again, &key2) && file_image_key_equal(&key, &key2));
    CHECK(!file_image_backing_adopt(k, &again) && file_image_backing_attached(k));
    again.close(again.cookie);
    paged_probe(k, 0, view - 64);
    file_image_backing_unhold(k); file_image_backing_put(k);
    CHECK(pages_used == pages && heap_blocks == heap);
    /* Medium loss: a run not yet read fails with ENXIO (an in-page error). */
    CHECK(!file_image_open_keyed_as(client->cwd, subject, "/mnt/e/SETUP.EXE", &f, &key));
    k = file_image_backing_of(&f);
    paged_probe(k, &f, view - 64);
    b.media_generation++;
    CHECK(file_image_backing_read(k, 30u * 1024 * 1024, got, 4) == -ENXIO && f.read(f.cookie, 10u * 1024 * 1024, got, 4) == -ENXIO);
    CHECK(!f.read(f.cookie, 0, got, 4) && got[0] == 'M'); /* the validated headers stay readable */
    f.close(f.cookie);
    {   /* fx-peimage round 2: Retry of the "insert the disk" prompt
         * (file_image_backing_medium): an empty drive is ENXIO ({No Disk}),
         * another disc EXDEV ({Wrong Volume}); the same disc again (same
         * Windows 9x ISO serial, PVD identity, extent and size) attaches the
         * held backing to the reinserted disc's file and reads go on. */
        static struct fs_ro_volume other, back;
        if (vfs_drive_present(&vfs, 4)) CHECK(!vfs_detach(&vfs, 4)); /* the changed medium above */
        b.media_generation++;
        CHECK(!fs_ro_mount(&ro, &iso9660_ops, &cache, &b, 0, b.capacity)); CHECK(!vfs_attach_ro(&vfs, 4, &ro));
        CHECK(!file_image_open_keyed_as(client->cwd, subject, "/mnt/e/SETUP.EXE", &f, &key));
        k = file_image_backing_of(&f);
        const uint32_t serial = ro.volume_serial;
        CHECK(k && k->path && strlen(k->path) == 16 && !memcmp(k->path, "/mnt/e/", 7) && k->serial_valid && k->serial == serial &&
              !strcmp(k->label, "PAGED"));
        file_image_backing_get(k); CHECK(!file_image_backing_hold(k)); /* a mapped view's hold */
        f.close(f.cookie);
        struct file_image_medium m;
        CHECK(!file_image_backing_medium(k, client->cwd, subject, &m)); /* still there */
        CHECK(!vfs_detach(&vfs, 4)); /* removed */
        CHECK(file_image_backing_read(k, 30u * 1024 * 1024, got, 4) == -ENXIO);
        CHECK(file_image_backing_medium(k, client->cwd, subject, &m) == -ENXIO && m.drive == 4 && m.serial == serial &&
              m.serial_valid && !strcmp(m.label, "PAGED"));
        paged_disc_label = "OTHER"; b.media_generation++;
        CHECK(!fs_ro_mount(&other, &iso9660_ops, &cache, &b, 0, b.capacity)); CHECK(!vfs_attach_ro(&vfs, 4, &other));
        CHECK(other.volume_serial != serial);
        CHECK(file_image_backing_medium(k, client->cwd, subject, &m) == -EXDEV);
        CHECK(file_image_backing_read(k, 30u * 1024 * 1024, got, 4) == -ENXIO);
        CHECK(!vfs_detach(&vfs, 4));
        paged_disc_label = "PAGED"; b.media_generation++;
        CHECK(!fs_ro_mount(&back, &iso9660_ops, &cache, &b, 0, b.capacity)); CHECK(!vfs_attach_ro(&vfs, 4, &back));
        CHECK(back.volume_serial == serial);
        /* The mount's first resolution caches its node (see above). */
        CHECK(!file_image_open_keyed_as(client->cwd, subject, "/mnt/e/SETUP.EXE", &f, &key)); f.close(f.cookie);
        heap = heap_blocks; pages = pages_used;
        CHECK(!file_image_backing_medium(k, client->cwd, subject, &m) && file_image_backing_attached(k));
        /* The dead attachment and its removed disc's node went, the fresh
         * open's file is closed: one block fewer (the node's), same pages. */
        CHECK(heap_blocks == heap - 1 && pages_used == pages);
        heap = heap_blocks;
        paged_probe(k, 0, 30u * 1024 * 1024 + 3); paged_probe(k, 0, view - 64);
        CHECK(!file_image_backing_medium(k, client->cwd, subject, &m)); /* live: nothing to do */
        file_image_backing_unhold(k); file_image_backing_put(k);
        CHECK(heap_blocks == heap - 3 && pages_used <= pages); /* the backing, its path, its attachment (and run) */
        CHECK(!vfs_detach(&vfs, 4)); /* no node held */
        printf("PASS fx-peimage round 2 ISO 9660 reinsertion: empty drive ENXIO, another disc EXDEV, the same disc "
               "(serial %04X-%04X, the backing's absolute path) reattached and read\n", serial >> 16, serial & 0xffffu);
    }
    if (vfs_drive_present(&vfs, 4)) CHECK(!vfs_detach(&vfs, 4));
    puts("PASS fx-peimage ISO 9660: 64 MiB+ signed SFX paged by the keyed open only (snapshot open refused), view bytes "
         "read on demand, overlay/certificate outside, detach at the last hold, adopt, medium loss ENXIO, nothing leaked");
    /* FAT32: in use while held (write and delete refused, rename allowed),
     * free once released; refused while the file is open for writing. */
    paged_make(CIUKI_ELF_BYTES_MAX + 64 * 1024, false);
    /* 32 MiB of new clusters exceed the fake disk's undo journal (FAKE_LIMIT
     * sectors): it is suspended for this file only. The final fake_reset
     * restores the journalled sectors; host_kernel_tests.sh regenerates the
     * fixtures after this harness. */
    bool undo = disk[0].undo_enabled;
    disk[0].undo_enabled = false;
    int fd = file_open(client, "/paged.exe", O_CREAT | O_RDWR, 0666); CHECK(fd >= 0);
    CHECK(!locked_truncate(file_fd(client, fd), paged_file_bytes));
    CHECK(io(fd, paged_head, PAGED_RAW, true, true, 0) == (int)PAGED_RAW);
    const uint32_t probes[] = { PAGED_RAW, 20u * 1024 * 1024 + 99, paged_view_bytes - 64 };
    uint8_t chunk[64];
    for (unsigned i = 0; i < ARRAY_SIZE(probes); i++) {
        for (unsigned j = 0; j < sizeof(chunk); j++) chunk[j] = paged_byte(probes[i] + j);
        CHECK(io(fd, chunk, sizeof(chunk), true, true, probes[i]) == (int)sizeof(chunk));
    }
    CHECK(file_image_open_keyed_as(client->cwd, subject, "/paged.exe", &f, &key) == -EACCES); /* open for writing */
    CHECK(!locked_sync(file_fd(client, fd))); /* the new clusters on the disk, outside the journal */
    CHECK(!file_close(client, fd));
    pages = pages_used;
    CHECK(!file_image_open_keyed_as(client->cwd, subject, "/paged.exe", &f, &key));
    k = file_image_backing_of(&f);
    CHECK(k && f.bytes == paged_view_bytes && key.kind == FILE_IMAGE_KEY_FAT && key.size == paged_file_bytes);
    for (unsigned i = 0; i < ARRAY_SIZE(probes); i++) paged_probe(k, &f, probes[i]);
    CHECK(file_open(client, "/paged.exe", O_RDWR, 0) == -EACCES);
    CHECK(file_open(client, "/paged.exe", O_WRONLY | O_TRUNC, 0) == -EACCES);
    CHECK(remove_path_native("/paged.exe", false) == -EACCES);
    int reader = file_open(client, "/paged.exe", O_RDONLY, 0); CHECK(reader >= 0); CHECK(!file_close(client, reader));
    CHECK(!rename_path("/paged.exe", "/paged2.exe"));
    CHECK(file_open(client, "/paged2.exe", O_RDWR, 0) == -EACCES);
    paged_probe(k, &f, probes[1]);
    CHECK(!rename_path("/paged2.exe", "/paged.exe"));
    f.close(f.cookie);
    CHECK(pages_used == pages);
    fd = file_open(client, "/paged.exe", O_RDWR, 0); CHECK(fd >= 0); CHECK(!file_close(client, fd));
    CHECK(!remove_path_native("/paged.exe", false));
    disk[0].undo_enabled = undo;
    puts("PASS fx-peimage FAT32: paged view past 32 MiB, refused while open for writing; held: write and delete refused, "
         "read and rename allowed; released: write and delete allowed");
}
static void test_launch_throughput(void)
{
    const unsigned bytes=1024*1024;
    uint8_t *payload=malloc(bytes), *readback=malloc(bytes); CHECK(payload && readback);
    for (unsigned i=0;i<bytes;i++) payload[i]=(uint8_t)(i*31+(i>>8));
    int fd=file_open(client,"/launch-throughput.bin",O_CREAT|O_RDWR,0666); CHECK(fd>=0);
    CHECK(io(fd,payload,bytes,true,false,0)==(int)bytes);
    cold_cache_after_write(fd);
    files_launch_verbose=true; client->launch=(struct proc_launch){.active=true};
    struct ciuki_file snapshot; CHECK(!image_open(client->cwd,"/launch-throughput.bin",&snapshot));
    CHECK(client->launch.volume_bytes==bytes && client->launch.volume_reads==16 && client->launch.volume_max==65536);
    CHECK(client->launch.disk_bytes>=bytes && client->launch.disk_max>=32768 && client->launch.disk_reads<64);
    printf("PASS 1 MiB native snapshot accounting: read_requests=%llu read_max=%u disk_requests=%llu disk_max=%u\n",
           (unsigned long long)client->launch.volume_reads,client->launch.volume_max,
           (unsigned long long)client->launch.disk_reads,client->launch.disk_max);
    CHECK(!snapshot.read(snapshot.cookie,0,readback,bytes) && !memcmp(readback,payload,bytes));
    snapshot.close(snapshot.cookie);
    unsigned pages=pages_used, heap=heap_blocks, live=fs_host_contig_live;
    fs_host_contig_fail=1;
    CHECK(image_open(client->cwd,"/launch-throughput.bin",&snapshot)==-ENOMEM);
    CHECK(pages_used==pages && heap_blocks==heap && fs_host_contig_live==live);
    static const int failures[]={0,1,2,18,257};
    for (unsigned i=0;i<ARRAY_SIZE(failures);i++) {
        alloc_fail=failures[i];
        CHECK(image_open(client->cwd,"/launch-throughput.bin",&snapshot)==-ENOMEM);
        alloc_fail=-1;
        CHECK(pages_used==pages && heap_blocks==heap && fs_host_contig_live==live);
    }
    struct ciuki_mmap_args mapping=map_args(2*BLKDEV_READ_BYTES,PROT_READ|PROT_WRITE);
    unsigned user=(uint32_t)ua_mmap(client->memory,&mapping);
    CHECK(user>=CIUKI_MMAP_BASE && user<CIUKI_MMAP_LIMIT);
    cache_invalidate(&cache,&disk[0].dev,false); client->launch=(struct proc_launch){.active=true};
    CHECK(call(CIUKI_SYS_PREAD,fd,user,BLKDEV_READ_BYTES+1,0,0)==BLKDEV_READ_BYTES);
    CHECK(!ua_read(client->memory,readback,user,BLKDEV_READ_BYTES) && !memcmp(readback,payload,BLKDEV_READ_BYTES));
    CHECK(client->launch.volume_max==65536 && client->launch.disk_max>=32768);
    CHECK(fs_host_contig_live==live);
    fs_host_contig_fail=1;
    CHECK(call(CIUKI_SYS_PREAD,fd,user,BLKDEV_READ_BYTES,0,0)==-ENOMEM && fs_host_contig_live==live);
    /* Writes use the same bounded run, and return short before another run. */
    CHECK(!ua_write(client->memory,user,payload,BLKDEV_READ_BYTES));
    unsigned writes=disk[0].writes;
    fs_host_contig_fail=1;
    CHECK(call(CIUKI_SYS_PWRITE,fd,user,BLKDEV_READ_BYTES,0,0)==-ENOMEM);
    CHECK(fs_host_contig_live==live && disk[0].writes==writes);
    /* The full request crosses UINT32_MAX even though its first run fits. */
    CHECK(call(CIUKI_SYS_PWRITE,fd,user,BLKDEV_READ_BYTES+1,UINT32_MAX-BLKDEV_READ_BYTES,0)==-EFBIG);
    CHECK(disk[0].writes==writes);
    uint64_t saved=file_fd(client,fd)->position;
    CHECK(call(CIUKI_SYS_PWRITE,fd,user,BLKDEV_READ_BYTES+1,0,0)==BLKDEV_READ_BYTES);
    CHECK(file_fd(client,fd)->position==saved && fs_host_contig_live==live);
    CHECK(fs_lock_try_take(&vfs.lock));vfs_unlock(&vfs);
    /* A directory poll can complete between the caller's bounded runs. */
    int directory=file_open(client,"/",O_DIRECTORY,0);CHECK(directory>=0);
    CHECK(call(CIUKI_SYS_GETDENTS,directory,user+BLKDEV_READ_BYTES,sizeof(struct ciuki_dirent),0,0)>0);
    CHECK(!file_close(client,directory));
    int append=file_open(client,"/launch-throughput.bin",O_WRONLY|O_APPEND,0);CHECK(append>=0);
    CHECK(call(CIUKI_SYS_WRITE,append,user,BLKDEV_READ_BYTES+1,0,0)==BLKDEV_READ_BYTES);
    CHECK(file_fd(client,append)->position==bytes+BLKDEV_READ_BYTES);
    CHECK(call(CIUKI_SYS_PWRITE,append,user,1,3,0)==1 && file_fd(client,append)->position==bytes+BLKDEV_READ_BYTES);
    CHECK(io(fd,readback,BLKDEV_READ_BYTES,false,true,bytes)==BLKDEV_READ_BYTES && !memcmp(readback,payload,BLKDEV_READ_BYTES));
    CHECK(!file_close(client,append));
    CHECK(!ua_munmap(client->memory,user,2*BLKDEV_READ_BYTES));
    client->launch=(struct proc_launch){0}; files_launch_verbose=false;
    CHECK(!file_close(client,fd) && !remove_path_native("/launch-throughput.bin",false));
    free(payload); free(readback);
    puts("PASS native 64 KiB read/write syscall/snapshot bytes, short run boundary, temporary buffer rollback");
}

/* Native devctl copies/dispatch use a bounded observation backend; the
 * BOT suite independently exercises actual mount/eject and physical I/O. */
static struct storage media_observation;
static unsigned media_removals;
static int media_result;
#ifndef NATIVE_DISK_TEST
struct storage *storage_get(void) { return &media_observation; }
#endif
int usb_storage_eject(struct storage *s,unsigned drive,uint32_t gen)
{ CHECK(s==&media_observation && drive==4 && gen==123); media_removals++; return media_result; }
/* f5-12B2: the CD-audio devctls (media_cd.c) are exercised by ata_test; here only the dispatch edge. */
static unsigned media_cd_calls;
int media_cd_devctl(struct process *p,struct storage *s,uint32_t op,uint32_t a,uint32_t b)
{ (void)p;(void)s;(void)a;(void)b; media_cd_calls++; return op==MEDIA_CD_STATE ? 0 : -ENOTTY; }
/* fx-safedisc round 4: MEDIA_CD_SCSI reaches media_cd.c with the caller's
 * storage role (1 administrator, 0 not; -1 before any call), which
 * tests/host/security/devices_test.c checks for each role. */
static int media_cd_scsi_admin=-1;
int media_cd_scsi_devctl(struct process *p,struct storage *s,uint32_t a,uint32_t b,bool admin)
{ (void)p;(void)s;(void)a;(void)b; media_cd_calls++; media_cd_scsi_admin=admin; return -ENOTTY; }
static int media_cd_class_write=-1;
int media_cd_class_devctl(struct process *p,struct storage *s,uint32_t a,uint32_t b,bool writable)
{ (void)p;(void)s;(void)a;(void)b;media_cd_class_write=writable;media_cd_calls++;return -ENOTTY; }
int media_cd_policy_devctl(struct storage *s,uint32_t a,uint32_t b,bool writable)
{ (void)s;(void)a;(void)b;(void)writable;media_cd_calls++;return -ENOTTY; }
int media_cd_removal_devctl(struct process *p,struct storage *s,uint32_t a,uint32_t b,bool admin)
{ (void)p;(void)s;(void)a;(void)b;(void)admin; media_cd_calls++; return -ENOTTY; }
static int media_cd_close_fd=-1;
int media_cd_file_devctl(struct file_description *f,struct storage *s,uint32_t op,uint32_t a,uint32_t b)
{
    (void)s;(void)op;(void)a;(void)b;media_cd_calls++;CHECK(f->references>=2);
    if(media_cd_close_fd>=0){int fd=media_cd_close_fd;media_cd_close_fd=-1;
        CHECK(!file_close(client,fd)&&f->references==1);}
    return -ENOTTY;
}
static unsigned media_final_closes __attribute__((unused));
void media_cd_description_close(struct file_description *f){CHECK(f->references==0);media_final_closes++;}
static unsigned optical_removals;
#ifndef ISO_PRODUCTION_LIFECYCLE
int optical_eject(struct storage *s,unsigned drive,uint32_t gen)
{
    CHECK(s==&media_observation);
    if (drive!=3) return -FS_ENOENT;
    if (gen!=321) return -FS_EIO;
    optical_removals++; return media_result;
}
int optical_eject_as(struct storage *s,unsigned drive,uint32_t gen,const struct security_subject *subject)
{
    if (optical_image_eject_as) {
        int e=optical_image_eject_as(s,drive,gen,subject);
        if (e!=-FS_ENOENT) return e;
    }
    return optical_eject(s,drive,gen);
}
#endif
/* fx-usbstick round 2: this observation backend has no USB card reader
 * (the empty-reader letter is tested by test_storage_namespace). Weak:
 * harnesses that also link mount.c (native disk, diskmgmt2) get the real one. */
__attribute__((weak)) struct blkdev *storage_removable_empty_locked(struct storage *s,unsigned drive)
{ (void)s;(void)drive; return 0; }
/* MEDIA_GET_VOLUME formats stable IDs with the production bounded formatter. */
#include "../../../src/kernel/lib/fmt.c"
#ifdef ISO_PRODUCTION_LIFECYCLE
int image_copy_from_user(void *,uint32_t,uint32_t);
#define copy_from_user image_copy_from_user
#endif
#include "../../../src/kernel/drivers/media_dev.c"
#ifdef ISO_PRODUCTION_LIFECYCLE
#undef copy_from_user
#endif
static void test_media_node(void)
{
    struct px_path path;CHECK(!resolve_path("/dev/media",&path)&&path.node==space->media);
    struct ciuki_stat st;CHECK(!locked_stat(path.node,&st)&&st.st_mode==(S_IFCHR|0666)&&st.st_rdev==6);
    int class_write=file_open(client,"/dev/media",O_RDWR,0);CHECK(class_write>=0);
    CHECK((file_fd(client,class_write)->flags&O_ACCMODE)==O_RDWR);
    CHECK(!file_close(client,class_write));
    int fd=file_open(client,"/dev/media",O_RDONLY|O_CLOEXEC,0);CHECK(fd>=0);
    CHECK(call(CIUKI_SYS_READ,fd,USER,1,0,0)==-EBADF && call(CIUKI_SYS_LSEEK64,fd,0,0,SEEK_SET,USER)==-ESPIPE);
    vfs_init(&media_observation.vfs);media_observation.ready=true;
    struct blkdev b={.media_generation=123};
    media_observation.volumes[4]=(struct storage_volume){.present=true,.removable=true,.part={.parent=&b}};
    media_observation.vfs.volumes[4]=&media_observation.volumes[4].fat;
    struct blkdev cd={.media_generation=321};
    media_observation.optical[2]=(struct fs_ro_volume){.ops=&iso9660_ops,.mounted=true,.dev=&cd,.mount_generation=321};
    media_observation.vfs.ro_volumes[3]=&media_observation.optical[2];
    struct ciuki_media_state s={.version=CIUKI_MEDIA_VERSION,.size=sizeof(s)};CHECK(!ua_write(client->memory,USER,&s,sizeof(s)));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_STATE,USER,sizeof(s),0));CHECK(!ua_read(client->memory,&s,USER,sizeof(s)));
    CHECK(s.removable_mask==((1u<<4)|(1u<<3))&&s.generation[4]==123&&!s.generation[2]);
    CHECK(s.type[4]==CIUKI_MEDIA_USB && s.type[3]==CIUKI_MEDIA_OPTICAL && s.generation[3]==321);
    /* One copied list per physical device, duplicate descriptors only once. */
    int held=file_open(client,"/media-busy.bin",O_CREAT|O_RDWR,0600); CHECK(held>=0);
    int duplicate=file_dup(client,held,0,false,0); CHECK(duplicate>=0);
    struct px_node *held_node=file_fd(client,held)->node;
    struct fat_volume *saved_volume=held_node->volume;
    struct vfs *saved_vfs=space->vfs;
    held_node->volume=&media_observation.volumes[5].fat; space->vfs=&media_observation.vfs;
    media_observation.volumes[5]=(struct storage_volume){.present=true,.removable=true,.part={.parent=&b}};
    struct ciuki_media_blockers blockers={.version=CIUKI_MEDIA_VERSION,.size=sizeof(blockers),.drive=4,.generation=123};
    CHECK(!ua_write(client->memory,USER,&blockers,sizeof(blockers)));
    /* f5-12B2: every MEDIA_CD_* op reaches media_cd.c through the same fd, nothing else does. */
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_CD_STATE,USER,48,0) && media_cd_calls==1);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_CD_POSITION,USER,48,0)==-ENOTTY && media_cd_calls==2);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_LABEL,USER,48,0)==-EINVAL && media_cd_calls==2);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,UINT32_MAX,USER,48,0)==-ENOTTY && media_cd_calls==2);
    CHECK(media_cd_scsi_admin==-1);   /* fx-safedisc round 4: only MEDIA_CD_SCSI reaches its own entry */
    CHECK(media_cd_class_write==-1); /* ordinary queries do not reach the class-packet entry */
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_BLOCKERS,USER,sizeof(blockers),0));
    CHECK(!ua_read(client->memory,&blockers,USER,sizeof(blockers)));
    CHECK(blockers.count==1 && blockers.programs[0].pid==client->pid && !strcmp(blockers.programs[0].name,client->name));
    blockers.generation++; CHECK(!ua_write(client->memory,USER,&blockers,sizeof(blockers)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_BLOCKERS,USER,sizeof(blockers),0)==-EIO);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_BLOCKERS,USER,sizeof(blockers)-1,0)==-EINVAL);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_BLOCKERS,UINT32_MAX,sizeof(blockers),0)==-EFAULT);
    held_node->volume=saved_volume; space->vfs=saved_vfs;
    CHECK(!file_close(client,held) && !file_close(client,duplicate));
    CHECK(!remove_path_native("/media-busy.bin",false)); media_observation.volumes[5].present=false;
    struct ciuki_media_state_v1 old={.version=1,.size=sizeof(old)};
    CHECK(!ua_write(client->memory,USER,&old,sizeof(old)));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_STATE,USER,sizeof(old),0));
    CHECK(!ua_read(client->memory,&old,USER,sizeof(old)) && old.removable_mask==s.removable_mask && old.generation[3]==321 && old.version==1);
    /* F2-51 copied arrival metadata for both USB and optical ejectable volumes. */
    media_observation.vfs.generation[4]=7;
    media_observation.volumes[4].fat.volume_serial=0x12345678;
    media_observation.volumes[4].fat.sectors=1234;
    memcpy(media_observation.volumes[4].fat.volume_label,"MIXTAPE",8);
    struct ciuki_media_volume volume={.version=CIUKI_MEDIA_VERSION,.size=sizeof(volume),.drive=4};
    CHECK(!ua_write(client->memory,USER,&volume,sizeof(volume)));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume),0)); CHECK(!ua_read(client->memory,&volume,USER,sizeof(volume)));
    CHECK(volume.flags==CIUKI_MEDIA_REMOVABLE && volume.generation==7 && !strcmp(volume.id,"fat-12345678-1234") && !strcmp(volume.label,"MIXTAPE"));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,UINT32_MAX,sizeof(volume),0)==-EFAULT);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume)-1,0)==-EINVAL);
    volume=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION_1,.size=sizeof(volume),.drive=4}; CHECK(!ua_write(client->memory,USER,&volume,sizeof(volume)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume),0)==-EOPNOTSUPP);
    volume.version=CIUKI_MEDIA_VERSION; volume.reserved[0]=1; CHECK(!ua_write(client->memory,USER,&volume,sizeof(volume)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume),0)==-EINVAL);
    struct fs_ro_volume optical={.ops=&iso9660_ops,.mounted=true,.dev=&b,.mount_generation=123,.volume_identity=0x123456789abcdef0ull,.volume_label="CIUKI_CD"};
    media_observation.vfs.ro_volumes[3]=&optical; media_observation.vfs.generation[3]=8;
    volume=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=sizeof(volume),.drive=3}; CHECK(!ua_write(client->memory,USER,&volume,sizeof(volume)));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume),0)); CHECK(!ua_read(client->memory,&volume,USER,sizeof(volume)));
    CHECK(volume.flags==CIUKI_MEDIA_OPTICAL && volume.generation==8 && !strcmp(volume.id,"iso-123456789abcdef0") && !strcmp(volume.label,"CIUKI_CD"));
    /* fx-ntfsbeta round 2: the 224-byte record adds long_label, the whole
     * label (label keeps its first 32 bytes at a whole character); the
     * 96-byte record is still answered, in its own bytes only; long_label
     * must be zero on input. */
    static const char long_name[]="Giochi di Ciuki \xc3\xa8 1998-2004 \xf0\x9f\x90\xb6 NTFS";
    memcpy(optical.volume_label,long_name,sizeof(long_name));
    volume=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=sizeof(volume),.drive=3}; CHECK(!ua_write(client->memory,USER,&volume,sizeof(volume)));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume),0)); CHECK(!ua_read(client->memory,&volume,USER,sizeof(volume)));
    CHECK(!strcmp(volume.long_label,long_name) && !strncmp(volume.label,long_name,strlen(volume.label)) && strlen(volume.label)<=32 && volume.size==sizeof(volume));
    uint8_t tail[sizeof(volume)];
    memset(tail,0xa5,sizeof(tail)); CHECK(!ua_write(client->memory,USER,tail,sizeof(tail)));
    volume=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=CIUKI_MEDIA_VOLUME_V1_SIZE,.drive=3}; CHECK(!ua_write(client->memory,USER,&volume,CIUKI_MEDIA_VOLUME_V1_SIZE));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,CIUKI_MEDIA_VOLUME_V1_SIZE,0)); CHECK(!ua_read(client->memory,tail,USER,sizeof(tail)));
    memcpy(&volume,tail,CIUKI_MEDIA_VOLUME_V1_SIZE);
    CHECK(volume.size==CIUKI_MEDIA_VOLUME_V1_SIZE && volume.flags==CIUKI_MEDIA_OPTICAL && !strncmp(volume.label,long_name,strlen(volume.label)));
    for (unsigned k=CIUKI_MEDIA_VOLUME_V1_SIZE;k<sizeof(tail);k++) CHECK(tail[k]==0xa5);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,CIUKI_MEDIA_VOLUME_V1_SIZE+1,0)==-EINVAL);
    volume=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=sizeof(volume),.drive=3,.long_label="x"}; CHECK(!ua_write(client->memory,USER,&volume,sizeof(volume)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume),0)==-EINVAL);
    volume=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=CIUKI_MEDIA_VOLUME_V1_SIZE,.drive=3}; CHECK(!ua_write(client->memory,USER,&volume,sizeof(volume)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume),0)==-EINVAL);   /* size says 96, bytes 224 */
    memcpy(optical.volume_label,"CIUKI_CD",9);
    optical.mount_generation=122; volume=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=sizeof(volume),.drive=3}; CHECK(!ua_write(client->memory,USER,&volume,sizeof(volume)));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_VOLUME,USER,sizeof(volume),0)); CHECK(!ua_read(client->memory,&volume,USER,sizeof(volume))); CHECK(!volume.flags && !volume.generation && !volume.id[0]);
    media_observation.vfs.ro_volumes[3]=&media_observation.optical[2];
    CHECK(!ua_write(client->memory,USER,&s,sizeof(s)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_STATE,UINT32_MAX,sizeof(s),0)==-EFAULT);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_STATE,USER,sizeof(s)-1,0)==-EINVAL);
    s.usb_unrecognized=1;CHECK(!ua_write(client->memory,USER,&s,sizeof(s)));CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_GET_STATE,USER,sizeof(s),0)==-EINVAL);
    struct ciuki_media_remove r={1,sizeof(r),4,123};CHECK(!ua_write(client->memory,USER,&r,sizeof(r)));
    media_result=-FS_EBUSY;CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_SAFE_REMOVE,USER,sizeof(r),0)==-EBUSY&&media_removals==1);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_SAFE_REMOVE,UINT32_MAX,sizeof(r),0)==-EFAULT&&media_removals==1);
    media_result=0;CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_SAFE_REMOVE,USER,sizeof(r),0)&&media_removals==2);
    r.generation=0;CHECK(!ua_write(client->memory,USER,&r,sizeof(r)));CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_SAFE_REMOVE,USER,sizeof(r),0)==-EINVAL&&media_removals==2);
    r=(struct ciuki_media_remove){CIUKI_MEDIA_VERSION,sizeof(r),3,320};CHECK(!ua_write(client->memory,USER,&r,sizeof(r)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,MEDIA_SAFE_REMOVE,USER,sizeof(r),0)==-EIO && !optical_removals && media_removals==2);
    r.generation=321;CHECK(!ua_write(client->memory,USER,&r,sizeof(r)));
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,MEDIA_SAFE_REMOVE,USER,sizeof(r),0) && optical_removals==1 && media_removals==2);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,0xffffffff,USER,sizeof(r),0)==-ENOTTY);
    CHECK(!file_close(client,fd));media_observation.vfs.volumes[4]=0;media_observation.vfs.ro_volumes[3]=0;vfs_destroy(&media_observation.vfs);media_observation.ready=false;
    puts("PASS /dev/media namespace/devctl: readonly/stream rules, copied state and removal, version/size/reserved/fault checks, busy/success, no invalid-pointer side effects");
}
static void test_com_nodes(void)
{
    /* Check all eight possible COM and LPT ports, including absent ones,
     * against all ATA slots and the fixed devices using the production stat
     * path: fixed 1..7 (fx-idlework2: session 7), COM 16..23, LPT 24..31, ATA 32..47. */
    uint32_t numbers[7+CIUKI_DISK_SLOTS+CIUKI_COM_MAX+CIUKI_LPT_MAX]; unsigned count=0;
    struct px_node *fixed[]={space->null,space->console,space->audio,space->mixer,space->net,space->media,space->session};
    struct ciuki_stat device_stat;
    for (unsigned i=0;i<7;i++) {
        CHECK(!locked_stat(fixed[i],&device_stat) && device_stat.st_rdev==i+1);
        numbers[count++]=device_stat.st_rdev;
    }
    for (unsigned i=0;i<CIUKI_DISK_SLOTS;i++) {
        char name[16]; ksnprintf(name,sizeof(name),"/dev/ata%u",i);
        struct px_path disk_path;
        CHECK(!resolve_path(name,&disk_path) && disk_path.node==space->disks[i]);
        CHECK(!locked_stat(disk_path.node,&device_stat) && device_stat.st_rdev==32+i);
        CHECK(device_stat.st_mode==(S_IFCHR|0644));
        numbers[count++]=device_stat.st_rdev;
    }
    for (unsigned i=0;i<CIUKI_COM_MAX;i++) {
        struct px_node port={.space=space,.kind=PX_COM,.drive=i,.linked=true};
        CHECK(!locked_stat(&port,&device_stat) && device_stat.st_rdev==16+i);
        numbers[count++]=device_stat.st_rdev;
    }
    for (unsigned i=0;i<CIUKI_LPT_MAX;i++) {
        struct px_node port={.space=space,.kind=PX_LPT,.drive=i,.linked=true};
        CHECK(!locked_stat(&port,&device_stat) && device_stat.st_rdev==24+i);
        numbers[count++]=device_stat.st_rdev;
    }
    CHECK(count==sizeof(numbers)/sizeof(numbers[0]));
    for (unsigned i=0;i<count;i++) for (unsigned j=0;j<i;j++) CHECK(numbers[i]!=numbers[j]);
    struct px_path path; CHECK(!resolve_path("/dev/com2",&path) && path.node->kind==PX_COM);
    struct ciuki_stat st; CHECK(!locked_stat(path.node,&st) && st.st_mode==(S_IFCHR|0666) && st.st_rdev==17);
    CHECK(file_open(client,"/dev/com1",O_RDONLY,0)==-EBUSY);
    CHECK(file_open(client,"/dev/com2",O_RDWR|O_APPEND,0)==-EINVAL);
    int fd=file_open(client,"/dev/com2",O_RDWR,0); CHECK(fd>=0);
    CHECK(file_open(client,"/dev/com2",O_RDONLY,0)==-EBUSY);
    CHECK(file_fcntl(client,fd,F_SETFL,O_APPEND)==-EINVAL);
    CHECK(!file_fcntl(client,fd,F_SETFL,O_NONBLOCK));
    CHECK(file_fcntl(client,fd,F_GETFL,0)==(O_RDWR|O_NONBLOCK));
    CHECK(call(CIUKI_SYS_READ,fd,0x1234,17,0,0)==7 && mock_com_reads==1);
    CHECK(call(CIUKI_SYS_WRITE,fd,0x1234,17,0,0)==7 && mock_com_writes==1);
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,COM_GET_STATUS,0x1234,80,0) && mock_com_controls==1);
    CHECK(call(CIUKI_SYS_LSEEK64,fd,0,0,SEEK_SET,USER)==-ESPIPE);
    CHECK(call(CIUKI_SYS_PREAD,fd,USER,1,0,0)==-ESPIPE);
    CHECK(call(CIUKI_SYS_PWRITE,fd,USER,1,0,0)==-ESPIPE);
    CHECK(call(CIUKI_SYS_FSYNC,fd,0,0,0,0)==-EINVAL);
    CHECK(call(CIUKI_SYS_FTRUNCATE,fd,0,0,0,0)==-EINVAL);
    int dup=file_dup(client,fd,0,false,0); CHECK(dup>=0);
    CHECK(!file_close(client,fd) && !mock_com_closes && mock_com_generation==77);
    CHECK(!file_close(client,dup) && mock_com_closes==1 && !mock_com_generation);
    int dir=file_open(client,"/dev",O_RDONLY|O_DIRECTORY,0); CHECK(dir>=0);
    struct ciuki_dirent entry;
    const char *names[]={".","..","null","console","audio","mixer","net","media","session",
                         "ata0","ata1","ata2","ata3","ata4","ata5","ata6","ata7",
                         "ata8","ata9","ata10","ata11","ata12","ata13","ata14","ata15",
                         "com1","com2","dri"};
    for (unsigned pass=0;pass<2;pass++) {
        for (unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++) {
            CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(entry));
            CHECK(!strcmp(entry.d_name,names[i]) && entry.d_off==(int64_t)i+1);
            CHECK(entry.d_type==(i<2 || i==sizeof(names)/sizeof(names[0])-1 ? DT_DIR : DT_CHR));
        }
        uint64_t end=file_fd(client,dir)->position;
        CHECK(!locked_dents(file_fd(client,dir),&entry) && file_fd(client,dir)->position==end);
        CHECK(!locked_dents(file_fd(client,dir),&entry) && file_fd(client,dir)->position==end);
        int64_t pos; CHECK(!locked_seek(file_fd(client,dir),0,SEEK_SET,&pos) && !pos);
    }
    /* Sparse/unlinked ports must be skipped without dereferencing NULL or
     * disturbing the fixed-device and ATA prefix. Restore the fixture. */
    space->com[0]->linked=false;
    file_fd(client,dir)->position=9+CIUKI_DISK_SLOTS;
    CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(entry));
    CHECK(!strcmp(entry.d_name,"com2") && entry.d_off==10+CIUKI_DISK_SLOTS);
    CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(entry) && !strcmp(entry.d_name,"dri"));
    CHECK(!locked_dents(file_fd(client,dir),&entry));
    space->com[0]->linked=true;
    struct px_node *first=space->com[0]; space->com[0]=0;
    file_fd(client,dir)->position=9+CIUKI_DISK_SLOTS;
    CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(entry));
    CHECK(!strcmp(entry.d_name,"com2") && entry.d_off==10+CIUKI_DISK_SLOTS);
    CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(entry) && !strcmp(entry.d_name,"dri"));
    CHECK(!locked_dents(file_fd(client,dir),&entry));
    space->com[0]=first;
    CHECK(!file_close(client,dir));
    puts("PASS COM namespace/fd/syscall: lookup/stat/readdir, logger refusal, exclusive/dup/final-close and stream dispatch");
}
static unsigned drm_controls;
int drm_devctl(struct process *p,uint32_t address,uint32_t bytes)
{
    CHECK(p==client && address==0x1234 && bytes==sizeof(struct ciuki_w32_render3d_args));
    drm_controls++; return -EACCES; /* Device open supplies no display lease. */
}
static void test_drm_node(void)
{
    struct px_path path; CHECK(!resolve_path("/dev/dri/card0",&path) && path.node==space->drm);
    struct ciuki_stat st; CHECK(!locked_stat(path.node,&st) && st.st_mode==(S_IFCHR|0666) && st.st_rdev==64);
    CHECK(file_open(client,"/dev/dri/card0",O_RDONLY,0)==-EACCES);
    CHECK(file_open(client,"/dev/dri/card0",O_RDWR|O_APPEND,0)==-EACCES);
    int fd=file_open(client,"/dev/dri/card0",O_RDWR,0); CHECK(fd>=0);
    CHECK(call(CIUKI_SYS_READ,fd,USER,4,0,0)==-EBADF);
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,4,0,0)==-EBADF);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,0,0x1234,sizeof(struct ciuki_w32_render3d_args),0)==-EINVAL && !drm_controls);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,W32_RENDER3D,0x1234,sizeof(struct ciuki_w32_render3d_args),1)==-EINVAL && !drm_controls);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,W32_RENDER3D,0x1234,sizeof(struct ciuki_w32_render3d_args),0)==-EACCES && drm_controls==1);
    CHECK(!file_close(client,fd));
    fd=file_open(client,"/dev/dri",O_RDONLY|O_DIRECTORY,0); CHECK(fd>=0);
    struct ciuki_dirent ent;
    const char *names[]={".","..","card0"};
    for(unsigned i=0;i<3;i++) {
        CHECK(locked_dents(file_fd(client,fd),&ent)==(int)sizeof(ent) && !strcmp(ent.d_name,names[i]));
        CHECK(ent.d_type==(i==2?DT_CHR:DT_DIR));
    }
    CHECK(!locked_dents(file_fd(client,fd),&ent) && !file_close(client,fd));
    puts("DRM native node: stat/lookup/readdir, read-write control-only fd, reserved checks and DEVCTL routing PASS");
}
static void test_lpt_nodes(void)
{
    struct px_path path;
    CHECK(resolve_path("/dev/lpt2",&path)==-ENOENT); mock_lpt_visible=true;
    CHECK(!resolve_path("/dev/lpt2",&path) && path.node->kind==PX_LPT);
    struct ciuki_stat st; CHECK(!locked_stat(path.node,&st) && st.st_mode==(S_IFCHR|0666) && st.st_rdev==25);
    CHECK(file_open(client,"/dev/lpt2",O_RDWR|O_APPEND,0)==-EINVAL);
    int fd=file_open(client,"/dev/lpt2",O_RDWR,0); CHECK(fd>=0);
    CHECK(file_open(client,"/dev/lpt2",O_RDONLY,0)==-EBUSY);
    CHECK(file_fcntl(client,fd,F_SETFL,O_APPEND)==-EINVAL);
    CHECK(call(CIUKI_SYS_READ,fd,0x1234,17,0,0)==7 && mock_lpt_reads==1);
    CHECK(call(CIUKI_SYS_WRITE,fd,0x1234,17,0,0)==7 && mock_lpt_writes==1);
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,LPT_GET_STATUS,0x1234,64,0) && mock_lpt_controls==1);
    CHECK(call(CIUKI_SYS_LSEEK64,fd,0,0,SEEK_SET,USER)==-ESPIPE);
    CHECK(call(CIUKI_SYS_PREAD,fd,USER,1,0,0)==-ESPIPE);
    CHECK(call(CIUKI_SYS_PWRITE,fd,USER,1,0,0)==-ESPIPE);
    CHECK(call(CIUKI_SYS_FSYNC,fd,0,0,0,0)==-EINVAL);
    int dup=file_dup(client,fd,0,false,0); CHECK(dup>=0);
    CHECK(!file_close(client,fd) && !mock_lpt_closes && mock_lpt_generation==88);
    CHECK(!file_close(client,dup) && mock_lpt_closes==1 && !mock_lpt_generation);
    int dir=file_open(client,"/dev",O_RDONLY|O_DIRECTORY,0); CHECK(dir>=0);
    struct ciuki_dirent entry; unsigned seen=0;
    while (locked_dents(file_fd(client,dir),&entry)>0)
        if (!strcmp(entry.d_name,"lpt2")) { CHECK(entry.d_type==DT_CHR); seen++; }
    CHECK(seen==1);
    /* Combined order: fixed nodes, ata0..15, linked COM, then linked LPT.
     * LPT slot 0 is a hole (only lpt2 is discovered); rewind reproduces it. */
    const char *names[]={".","..","null","console","audio","mixer","net","media","session",
                         "ata0","ata1","ata2","ata3","ata4","ata5","ata6","ata7",
                         "ata8","ata9","ata10","ata11","ata12","ata13","ata14","ata15",
                         "com1","com2","lpt2","dri"};
    CHECK(!space->lpt[0] && space->lpt[1]);
    for (unsigned pass=0;pass<2;pass++) {
        int64_t pos; CHECK(!locked_seek(file_fd(client,dir),0,SEEK_SET,&pos) && !pos);
        for (unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++) {
            CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(entry));
            CHECK(!strcmp(entry.d_name,names[i]) && entry.d_off==(int64_t)i+1);
        }
        uint64_t end=file_fd(client,dir)->position;
        CHECK(!locked_dents(file_fd(client,dir),&entry) && file_fd(client,dir)->position==end);
    }
    /* An unlinked COM port shifts the LPT entry down without a NULL access. */
    space->com[1]->linked=false;
    file_fd(client,dir)->position=10+CIUKI_DISK_SLOTS;
    CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(entry));
    CHECK(!strcmp(entry.d_name,"lpt2") && entry.d_off==11+CIUKI_DISK_SLOTS);
    CHECK(locked_dents(file_fd(client,dir),&entry)==(int)sizeof(entry) && !strcmp(entry.d_name,"dri"));
    CHECK(!locked_dents(file_fd(client,dir),&entry));
    space->com[1]->linked=true;
    CHECK(!file_close(client,dir));
    puts("PASS LPT namespace/fd/syscall: late discovery, stat/readdir, exclusive/dup/final-close and stream dispatch");
}
static void test_net_node(void)
{
    struct px_path path; CHECK(!resolve_path("/dev/net", &path) && path.node == space->net);
    struct ciuki_stat st; CHECK(!locked_stat(path.node, &st) && st.st_mode == (S_IFCHR | 0444) && st.st_rdev == 5);
    CHECK(file_open(client, "/dev/net", O_RDWR, 0) == -EACCES);
    CHECK(file_open(client, "/dev/net", O_WRONLY, 0) == -EACCES);
    CHECK(file_open(client, "/dev/net", O_RDONLY | O_TRUNC, 0) == -EINVAL);
    int fd = file_open(client, "/dev/net", O_RDONLY | O_CLOEXEC, 0); CHECK(fd >= 0);
    CHECK(file_fcntl(client, fd, F_GETFD, 0) == FD_CLOEXEC);
    CHECK(file_fcntl(client, fd, F_SETFL, O_APPEND) == -EINVAL);
    CHECK(call(CIUKI_SYS_READ, fd, USER, 1, 0, 0) == -EBADF);
    CHECK(call(CIUKI_SYS_WRITE, fd, USER, 1, 0, 0) == -EBADF);
    CHECK(call(CIUKI_SYS_LSEEK64, fd, 0, 0, SEEK_SET, USER) == -ESPIPE);
    struct ciuki_net_state state = { .version = 1, .size = sizeof(state) };
    CHECK(!ua_write(client->memory, USER, &state, sizeof(state)));
    CHECK(!call(CIUKI_SYS_DEVCTL, fd, NET_GET_STATE, USER, sizeof(state), 0));
    CHECK(!ua_read(client->memory, &state, USER, sizeof(state)) && !state.present && !strcmp(state.reason, "no_adapter"));
    CHECK(call(CIUKI_SYS_DEVCTL, fd, NET_GET_STATE, UINT32_MAX, sizeof(state), 0) == -EFAULT);
    /* fx-idlework2: POLLIN until this description read the current adapter
     * state; a state change (link, address, ...) makes it readable again. */
    {
        int other = file_open(client, "/dev/net", O_RDONLY, 0); CHECK(other >= 0);
        CHECK(net_poll_events(file_fd(client, other)) == POLLIN);
        CHECK(!net_poll_events(file_fd(client, fd)));
        files_net_serial++;
        CHECK(net_poll_events(file_fd(client, fd)) == POLLIN);
        state = (struct ciuki_net_state){ .version = 1, .size = sizeof(state) };
        CHECK(!ua_write(client->memory, USER, &state, sizeof(state)));
        CHECK(!call(CIUKI_SYS_DEVCTL, fd, NET_GET_STATE, USER, sizeof(state), 0));
        CHECK(!net_poll_events(file_fd(client, fd)) && net_poll_events(file_fd(client, other)) == POLLIN);
        /* A refused read marks nothing. */
        files_net_serial++;
        CHECK(call(CIUKI_SYS_DEVCTL, fd, NET_GET_STATE, USER, sizeof(state) - 1, 0) == -EINVAL);
        CHECK(net_poll_events(file_fd(client, fd)) == POLLIN);
        CHECK(!file_close(client, other));
    }
    CHECK(!file_close(client, fd));
    CHECK(call(CIUKI_SYS_DEVCTL, fd, NET_GET_STATE, USER, sizeof(state), 0) == -EBADF);
    int dir = file_open(client, "/dev", O_RDONLY | O_DIRECTORY, 0); CHECK(dir >= 0);
    struct ciuki_dirent entry; bool seen = false; int n;
    while ((n = locked_dents(file_fd(client, dir), &entry)) > 0)
        if (!strcmp(entry.d_name, "net")) { CHECK(entry.d_type == DT_CHR && !seen); seen = true; }
    CHECK(n == 0 && seen); CHECK(!file_close(client, dir));
    puts("PASS /dev/net namespace: lookup/stat/getdents, readonly fd/close, seek/stream rejection, actual devctl dispatch and user copies, state-change readiness");
}
/* fx-idlework2: /dev/session through the production namespace, fd, devctl
 * dispatch and user copies (core/session_events.c). */
static void test_session_node(void)
{
    struct px_path path; CHECK(!resolve_path("/dev/session", &path) && path.node == space->session);
    struct ciuki_stat st; CHECK(!locked_stat(path.node, &st) && st.st_mode == (S_IFCHR | 0444) && st.st_rdev == 7);
    CHECK(file_open(client, "/dev/session", O_RDWR, 0) == -EACCES);
    CHECK(file_open(client, "/dev/session", O_WRONLY, 0) == -EACCES);
    int fd = file_open(client, "/dev/session", O_RDONLY | O_CLOEXEC, 0); CHECK(fd >= 0);
    CHECK(file_fcntl(client, fd, F_SETFL, O_APPEND) == -EINVAL);
    CHECK(call(CIUKI_SYS_READ, fd, USER, 1, 0, 0) == -EBADF);
    CHECK(call(CIUKI_SYS_LSEEK64, fd, 0, 0, SEEK_SET, USER) == -ESPIPE);
    struct file_description *f = file_fd(client, fd);
    CHECK(session_poll_events(f) == POLLIN);   /* nothing read yet */
    struct ciuki_session_events q = { .version = CIUKI_SESSION_VERSION, .size = sizeof(q) };
    CHECK(!ua_write(client->memory, USER, &q, sizeof(q)));
    CHECK(!call(CIUKI_SYS_DEVCTL, fd, SESSION_GET_EVENTS, USER, sizeof(q), 0));
    CHECK(!ua_read(client->memory, &q, USER, sizeof(q)) && q.version == CIUKI_SESSION_VERSION && q.size == sizeof(q));
    CHECK(!session_poll_events(f));
    struct ciuki_session_events before = q;
    /* Each source moves its own serial, wakes poll() and makes it readable. */
    const enum session_source sources[] = { SESSION_POWER, SESSION_BACKLIGHT, SESSION_SCREEN };
    for (unsigned i = 0; i < 3; i++) {
        unsigned wakes = files_wakes;
        session_event_signal(sources[i]);
        CHECK(files_wakes == wakes + 1 && files_woken == session_poll_head() && session_poll_events(f) == POLLIN);
        q = (struct ciuki_session_events){ .version = CIUKI_SESSION_VERSION, .size = sizeof(q) };
        CHECK(!ua_write(client->memory, USER, &q, sizeof(q)));
        CHECK(!call(CIUKI_SYS_DEVCTL, fd, SESSION_GET_EVENTS, USER, sizeof(q), 0));
        CHECK(!ua_read(client->memory, &q, USER, sizeof(q)) && !session_poll_events(f));
        CHECK(q.power == before.power + (i == 0) && q.backlight == before.backlight + (i == 1) &&
              q.screen == before.screen + (i == 2) && q.serial != before.serial);
        before = q;
    }
    /* A re-evaluation without a change leaves it asleep; the display
     * inhibition is folded into the screen serial (state, not event). */
    session_event_recheck(); CHECK(!session_poll_events(f));
    files_inhibited = true; session_event_recheck(); CHECK(session_poll_events(f) == POLLIN);
    q = (struct ciuki_session_events){ .version = CIUKI_SESSION_VERSION, .size = sizeof(q) };
    CHECK(!ua_write(client->memory, USER, &q, sizeof(q)));
    CHECK(!call(CIUKI_SYS_DEVCTL, fd, SESSION_GET_EVENTS, USER, sizeof(q), 0));
    CHECK(!ua_read(client->memory, &q, USER, sizeof(q)) && (q.screen & 0x80000000u) && !session_poll_events(f));
    files_inhibited = false; CHECK(session_poll_events(f) == POLLIN);
    /* Validation: version, size, reserved, pointer, wrong descriptor kind. */
    q = (struct ciuki_session_events){ .version = 2, .size = sizeof(q) };
    CHECK(!ua_write(client->memory, USER, &q, sizeof(q)));
    CHECK(call(CIUKI_SYS_DEVCTL, fd, SESSION_GET_EVENTS, USER, sizeof(q), 0) == -EOPNOTSUPP);
    q = (struct ciuki_session_events){ .version = CIUKI_SESSION_VERSION, .size = sizeof(q), .reserved = {1} };
    CHECK(!ua_write(client->memory, USER, &q, sizeof(q)));
    CHECK(call(CIUKI_SYS_DEVCTL, fd, SESSION_GET_EVENTS, USER, sizeof(q), 0) == -EINVAL);
    CHECK(call(CIUKI_SYS_DEVCTL, fd, SESSION_GET_EVENTS, USER, sizeof(q) - 4, 0) == -EINVAL);
    CHECK(call(CIUKI_SYS_DEVCTL, fd, SESSION_GET_EVENTS, UINT32_MAX, sizeof(q), 0) == -EFAULT);
    CHECK(call(CIUKI_SYS_DEVCTL, fd, NET_GET_STATE, USER, sizeof(q), 0) == -ENOTTY);
    CHECK(session_poll_events(f) == POLLIN);   /* refused reads marked nothing */
    int net = file_open(client, "/dev/net", O_RDONLY, 0); CHECK(net >= 0);
    CHECK(call(CIUKI_SYS_DEVCTL, net, SESSION_GET_EVENTS, USER, sizeof(q), 0) != 0);
    CHECK(!file_close(client, net));
    CHECK(!file_close(client, fd));
    CHECK(call(CIUKI_SYS_DEVCTL, fd, SESSION_GET_EVENTS, USER, sizeof(q), 0) == -EBADF);
    puts("PASS /dev/session: lookup/stat/readonly, readable until read, per-source serials, inhibition folded, version/size/reserved/fault/kind checks");
}
/* fx-idlework2: the native directory watch (proc/dirwatch.c) on the
 * production FAT/VFS watch registry: FindFirstChangeNotification and
 * FindNextChangeNotification semantics through CIUKI_DIR_WATCH. */
static unsigned files_watch_count(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < VFS_WATCHES; i++) n += vfs.watches[i] != 0;
    return n;
}
static int files_arm(int fd, uint32_t filter, uint32_t subtree, uint32_t *flags)
{
    struct ciuki_dir_watch w = { .version = CIUKI_DIR_WATCH_VERSION, .size = sizeof(w), .filter = filter, .subtree = subtree };
    if (ua_write(client->memory, USER, &w, sizeof(w))) return -EFAULT;
    int e = call(CIUKI_SYS_DEVCTL, fd, CIUKI_DIR_WATCH, USER, sizeof(w), 0);
    if (!e && flags) { CHECK(!ua_read(client->memory, &w, USER, sizeof(w))); *flags = w.flags; }
    return e;
}
static void test_dir_watch(void)
{
    const uint32_t names = CIUKI_DIR_NOTIFY_FILE_NAME | CIUKI_DIR_NOTIFY_DIR_NAME;
    CHECK(!make_dir("/watched") && !make_dir("/watched/sub") && !make_dir("/unwatched"));
    unsigned base = files_watch_count();
    int fd = file_open(client, "/watched", O_RDONLY | O_DIRECTORY, 0); CHECK(fd >= 0);
    struct file_description *f = file_fd(client, fd);
    /* Unarmed: a directory stays always readable (no readiness change). */
    CHECK(!f->dir_watch);
    uint32_t flags = 99;
    CHECK(!files_arm(fd, names, 1, &flags) && f->dir_watch && !flags && files_watch_count() == base + 1);
    CHECK(!file_dir_watch_events(f));
    /* A change elsewhere does not signal; one in the subtree does. */
    unsigned wakes = files_wakes;
    int other = file_open(client, "/unwatched/a.lnk", O_CREAT | O_RDWR, 0600); CHECK(other >= 0); CHECK(!file_close(client, other));
    CHECK(!file_dir_watch_events(f) && files_wakes == wakes);
    int created = file_open(client, "/watched/sub/new.lnk", O_CREAT | O_RDWR, 0600); CHECK(created >= 0);
    CHECK(file_dir_watch_events(f) == POLLIN && files_wakes > wakes && files_woken == &f->dir_poll);
    /* It stays readable until re-armed (FindNextChangeNotification). */
    CHECK(!file_close(client, created));
    CHECK(file_dir_watch_events(f) == POLLIN);
    CHECK(!files_arm(fd, names, 1, NULL) && !file_dir_watch_events(f) && files_watch_count() == base + 1);
    CHECK(!rename_path("/watched/sub/new.lnk", "/watched/sub/renamed.lnk") && file_dir_watch_events(f) == POLLIN);
    CHECK(!files_arm(fd, names, 1, NULL) && !file_dir_watch_events(f));
    CHECK(!remove_path_native("/watched/sub/renamed.lnk", false) && file_dir_watch_events(f) == POLLIN);
    /* A duplicate shares the description and its watch; the last close removes it. */
    int dup = file_dup(client, fd, 0, false, 0); CHECK(dup >= 0);
    CHECK(!file_close(client, fd) && files_watch_count() == base + 1);
    CHECK(!file_close(client, dup) && files_watch_count() == base);
    /* Not subtree: only the directory's own entries. */
    fd = file_open(client, "/watched", O_RDONLY | O_DIRECTORY, 0); CHECK(fd >= 0); f = file_fd(client, fd);
    CHECK(!files_arm(fd, names, 0, NULL));
    created = file_open(client, "/watched/sub/deep.lnk", O_CREAT | O_RDWR, 0600); CHECK(created >= 0); CHECK(!file_close(client, created));
    CHECK(!file_dir_watch_events(f));
    CHECK(!make_dir("/watched/third") && file_dir_watch_events(f) == POLLIN);
    /* Validation. */
    CHECK(files_arm(fd, 0, 0, NULL) == -EINVAL);
    CHECK(files_arm(fd, 0x80000000u, 0, NULL) == -EINVAL);
    CHECK(files_arm(fd, names, CIUKI_DIR_WATCH_LEVELS + 1, NULL) == -EINVAL);   /* fx-q3cpu2 round 2: 2..LEVELS are level counts */
    struct ciuki_dir_watch w = { .version = 2, .size = sizeof(w), .filter = names };
    CHECK(!ua_write(client->memory, USER, &w, sizeof(w)));
    CHECK(call(CIUKI_SYS_DEVCTL, fd, CIUKI_DIR_WATCH, USER, sizeof(w), 0) == -EOPNOTSUPP);
    w = (struct ciuki_dir_watch){ .version = CIUKI_DIR_WATCH_VERSION, .size = sizeof(w), .filter = names, .reserved = 1 };
    CHECK(!ua_write(client->memory, USER, &w, sizeof(w)));
    CHECK(call(CIUKI_SYS_DEVCTL, fd, CIUKI_DIR_WATCH, USER, sizeof(w), 0) == -EINVAL);
    CHECK(call(CIUKI_SYS_DEVCTL, fd, CIUKI_DIR_WATCH, USER, sizeof(w) - 4, 0) == -EINVAL);
    CHECK(call(CIUKI_SYS_DEVCTL, fd, CIUKI_DIR_WATCH, UINT32_MAX, sizeof(w), 0) == -EFAULT);
    CHECK(!file_close(client, fd) && files_watch_count() == base);
    int file = file_open(client, "/watched/plain.bin", O_CREAT | O_RDWR, 0600); CHECK(file >= 0);
    CHECK(files_arm(file, names, 0, NULL) == -ENOTDIR); CHECK(!file_close(client, file));
    int dev = file_open(client, "/dev", O_RDONLY | O_DIRECTORY, 0); CHECK(dev >= 0);
    CHECK(files_arm(dev, names, 0, NULL) == -EOPNOTSUPP); CHECK(!file_close(client, dev));
    CHECK(files_watch_count() == base);
    puts("PASS native directory watch: arm/subtree/non-subtree, pending until re-armed, create/rename/delete/mkdir, last-close removal, validation, ENOTDIR/EOPNOTSUPP");
}
/* w32srv registry directory commit (apps/w32srv/directory.c save() and
 * storage.c wr_commit()) through the native syscall path exactly as
 * apps/w32srv/posix_io.c and sdk/libciuki/posix.c issue it: write_file
 * (open O_WRONLY|O_CREAT|O_TRUNC 0600, write loop, close), sync_file (open
 * O_RDWR, fsync, close), patch_file (open O_WRONLY, lseek64 32, write 4,
 * close), sync_file again; SERVICE.CRS.<slot> alternating, hive flushes
 * interleaved. Every failing syscall is reported with its step and errno. */
#define REG_PATH USER
#define REG_OUT (USER + 128)
#define REG_DATA (USER + 256)
#define REG_DATA_MAX (2u * PAGE_SIZE - 512u)
static void reg_put32(uint8_t *p, uint32_t n) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(n >> (i * 8)); }
static void reg_fail(unsigned commit, const char *name, const char *step, int32_t r)
{
    fprintf(stderr, "FAIL registry-commit syscall commit=%u file=%s step=%s result=%d readonly=%s\n",
            commit, name, step, r, volumes[0].readonly ? "yes" : "no");
    exit(1);
}
static int32_t reg_open(const char *path, uint32_t flags, uint32_t mode)
{ put_path(REG_PATH, path); return call(CIUKI_SYS_OPEN, REG_PATH, flags, mode, 0, 0); }
static int32_t reg_write_all(int32_t fd, uint32_t va, uint32_t n)
{
    while (n) {
        int32_t w = call(CIUKI_SYS_WRITE, (uint32_t)fd, va, n, 0, 0);
        if (w <= 0) return w ? w : -EIO;
        va += (uint32_t)w; n -= (uint32_t)w;
    }
    return 0;
}
static void reg_commit(unsigned commit, const char *dir, const char *name, uint8_t *b, uint32_t n)
{
    char path[96]; snprintf(path, sizeof(path), "%s/%s", dir, name);
    CHECK(n <= REG_DATA_MAX && !ua_write(client->memory, REG_DATA, b, n));
    int32_t fd = reg_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600), r;
    if (fd < 0) reg_fail(commit, name, "write_file:open(O_WRONLY|O_CREAT|O_TRUNC)", fd);
    if ((r = reg_write_all(fd, REG_DATA, n))) reg_fail(commit, name, "write_file:write", r);
    if ((r = call(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0, 0))) reg_fail(commit, name, "write_file:close", r);
    for (unsigned pass = 0; pass < 2; pass++) {
        if (pass) {
            uint8_t marker[4]; reg_put32(marker, 0x43524731u); memcpy(b + 32, marker, 4);
            CHECK(!ua_write(client->memory, REG_DATA, marker, 4));
            if ((fd = reg_open(path, O_WRONLY, 0)) < 0) reg_fail(commit, name, "patch_file:open(O_WRONLY)", fd);
            if ((r = call(CIUKI_SYS_LSEEK64, (uint32_t)fd, 32, 0, SEEK_SET, REG_OUT))) reg_fail(commit, name, "patch_file:lseek64(32)", r);
            int64_t at = -1; CHECK(!ua_read(client->memory, &at, REG_OUT, sizeof(at)) && at == 32);
            if ((r = reg_write_all(fd, REG_DATA, 4))) reg_fail(commit, name, "patch_file:write(4)", r);
            if ((r = call(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0, 0))) reg_fail(commit, name, "patch_file:close", r);
        }
        if ((fd = reg_open(path, O_RDWR, 0)) < 0) reg_fail(commit, name, pass ? "sync_file_2:open(O_RDWR)" : "sync_file:open(O_RDWR)", fd);
        if ((r = call(CIUKI_SYS_FSYNC, (uint32_t)fd, 0, 0, 0, 0))) reg_fail(commit, name, pass ? "sync_file_2:fsync" : "sync_file:fsync", r);
        if ((r = call(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0, 0))) reg_fail(commit, name, pass ? "sync_file_2:close" : "sync_file:close", r);
    }
    /* read_file of the next w32srv start: open O_RDONLY, fstat, read all. */
    if ((fd = reg_open(path, O_RDONLY, 0)) < 0) reg_fail(commit, name, "verify:open(O_RDONLY)", fd);
    if ((r = call(CIUKI_SYS_FSTAT, (uint32_t)fd, REG_OUT, 0, 0, 0))) reg_fail(commit, name, "verify:fstat", r);
    struct ciuki_stat st; CHECK(!ua_read(client->memory, &st, REG_OUT, sizeof(st)));
    if (st.st_size != n) { fprintf(stderr, "size %lld expected %u\n", (long long)st.st_size, n); reg_fail(commit, name, "verify:size", -EIO); }
    uint32_t got = 0;
    while (got < n) {
        r = call(CIUKI_SYS_READ, (uint32_t)fd, REG_DATA + got, n - got, 0, 0);
        if (r <= 0) reg_fail(commit, name, "verify:read", r ? r : -EIO);
        got += (uint32_t)r;
    }
    static uint8_t back[2 * PAGE_SIZE]; CHECK(!ua_read(client->memory, back, REG_DATA, n));
    if (memcmp(back, b, n)) reg_fail(commit, name, "verify:bytes", -EIO);
    if ((r = call(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0, 0))) reg_fail(commit, name, "verify:close", r);
}
static uint32_t reg_record(uint8_t *b, unsigned commit)
{
    uint32_t n = 56; unsigned atoms = commit, windows = commit / 3;
    n += atoms * 25u + windows * 41u; CHECK(n <= REG_DATA_MAX);
    memset(b, 0, n); memcpy(b, "CRS1", 4); reg_put32(b + 4, 1); reg_put32(b + 12, commit + 1); reg_put32(b + 20, n - 40);
    reg_put32(b + 24, 0x5a5a0000u + commit); reg_put32(b + 28, 0xa5a50000u + commit);
    reg_put32(b + 40, 1 + 1024u * (commit + 1)); reg_put32(b + 44, 0xc000 + atoms); reg_put32(b + 48, atoms); reg_put32(b + 52, windows);
    uint8_t *p = b + 56;
    for (unsigned i = 0; i < atoms; i++) { reg_put32(p, 0xc000 + i); reg_put32(p + 4, 5); reg_put32(p + 8, 1); reg_put32(p + 12, 9); snprintf((char *)p + 16, 9, "atom%04u", i); p += 25; }
    for (unsigned i = 0; i < windows; i++) { for (unsigned j = 0; j < 24; j++) p[j] = (uint8_t)(j + i + commit); reg_put32(p + 24, 13); snprintf((char *)p + 28, 13, "window%05u", i); p += 41; }
    CHECK((uint32_t)(p - b) == n); return n;
}
static uint32_t reg_hive(uint8_t *b, unsigned commit)
{
    uint32_t n = 3797 + commit * 97u; CHECK(n <= REG_DATA_MAX);
    for (uint32_t i = 0; i < n; i++) b[i] = (uint8_t)(i * 7u + commit * 31u + (i >> 9));
    memcpy(b, "CRG1", 4); reg_put32(b + 32, 0); return n;
}
static void test_registry_commit(void)
{
    const char *dir = "/WINDOWS";
    put_path(REG_PATH, dir); CHECK(call(CIUKI_SYS_MKDIR, REG_PATH, 0755, 0, 0, 0) == 0);
    static uint8_t b[2 * PAGE_SIZE]; char name[24]; unsigned slot = 0;
    /* The image ships seeded hives; the service then writes the next slots. */
    for (unsigned h = 0; h < 2; h++) { snprintf(name, sizeof(name), "%s.CRG.0", h ? "USER" : "SYSTEM"); reg_commit(0, dir, name, b, reg_hive(b, h)); }
    for (unsigned c = 0; c < 24; c++) {
        slot = c ? 1 - slot : 0; snprintf(name, sizeof(name), "SERVICE.CRS.%u", slot);
        reg_commit(c, dir, name, b, reg_record(b, c));
        if (c % 6 == 5) {
            snprintf(name, sizeof(name), "%s.CRG.%u", c % 12 == 5 ? "SYSTEM" : "USER", 1 - (c / 6) % 2);
            reg_commit(c, dir, name, b, reg_hive(b, c));
        }
    }
    all_closed();
    puts("PASS registry directory commit via syscalls: open O_CREAT|O_TRUNC/write/close, open/fsync/close, open/lseek64/write 4/close, open/fsync/close on SERVICE.CRS.0/1 x24 plus hive flushes, reread exact");
}
static void test_setup_metadata(void)
{
    const char *name="/Setup long metadata name.bin";
    int fd=file_open(client,name,O_CREAT|O_RDWR,0600); CHECK(fd>=0);
    uint8_t data[9000]; memset(data,0x5a,sizeof(data)); CHECK(io(fd,data,sizeof(data),true,false,0)==sizeof(data));
    CHECK(!locked_sync(file_fd(client,fd)));
    struct ciuki_setup_fat q={.version=CIUKI_SETUP_FAT_VERSION,.size=sizeof(q),.cluster_index=CIUKI_SETUP_INDEX_NONE};
    CHECK(!ua_write(client->memory,USER,&q,sizeof(q)));
    CHECK(call(CIUKI_SYS_DEVCTL,fd,CIUKI_SETUP_FAT_QUERY,USER,sizeof(q),0)==-EPERM);
    client->setup_capability=true; client->subject->role=CIUKI_SECURITY_ROLE_SETUP;
    CHECK(call(CIUKI_SYS_DEVCTL,fd,CIUKI_SETUP_FAT_QUERY,USER,sizeof(q),0)==-EPERM);
    setup_test_mode=true;
    CHECK(!call(CIUKI_SYS_DEVCTL,fd,CIUKI_SETUP_FAT_QUERY,USER,sizeof(q),0));
    CHECK(!ua_read(client->memory,&q,USER,sizeof(q)));
    CHECK(q.file_size==sizeof(data) && q.mount_generation && q.chain_generation && q.alias[0] && !strcmp(q.name,name+1));
    struct ciuki_setup_fat original=q;
    unsigned clusters=(sizeof(data)+q.cluster_sectors*512-1)/(q.cluster_sectors*512);
    uint64_t prior=0;
    for(unsigned i=0;i<clusters;i++) {
        q.cluster_index=i; CHECK(!ua_write(client->memory,USER,&q,sizeof(q)));
        CHECK(!call(CIUKI_SYS_DEVCTL,fd,CIUKI_SETUP_FAT_QUERY,USER,sizeof(q),0));
        CHECK(!ua_read(client->memory,&q,USER,sizeof(q)) && q.lba && q.lba!=prior);prior=q.lba;
    }
    q.cluster_index=clusters; CHECK(file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_QUERY,&q)==-ENOENT);
    q=original;q.mount_generation++;
    CHECK(file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_QUERY,&q)==-EAGAIN);
    q=original;q.chain_generation++;
    CHECK(file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_QUERY,&q)==-EAGAIN);
    q=original;q.attributes=FAT_ATTR_RO|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM|FAT_ATTR_ARCHIVE;
    CHECK(!file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_ATTRIB,&q));
    CHECK(q.attributes==39);
    q.attributes|=FAT_ATTR_DIR;CHECK(file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_ATTRIB,&q)==-EINVAL);
    q.attributes=32; CHECK(!file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_ATTRIB,&q));
    CHECK(!locked_truncate(file_fd(client,fd),4096));
    q=original;CHECK(file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_QUERY,&q)==-EAGAIN);
    q=(struct ciuki_setup_fat){.version=1,.size=sizeof(q),.cluster_index=CIUKI_SETUP_INDEX_NONE};
    CHECK(!file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_QUERY,&q));
    space->vfs->generation[2]++;
    CHECK(file_setup_fat(client,file_fd(client,fd),CIUKI_SETUP_FAT_QUERY,&q)==-EIO);
    space->vfs->generation[2]--;
    CHECK(!file_close(client,fd));CHECK(!remove_path_native(name,false));
    struct ciuki_setup_clock clock={.version=1,.size=sizeof(clock),.seconds=1709251200,.offset_minutes=60,.rtc_local=1};
    CHECK(!file_setup_clock(client,&clock) && setup_rtc_writes==1);
    CHECK(setup_rtc_date==((2024-1980)*512+3*32+1) && (setup_rtc_time>>11)==1 && !setup_rtc_hundredths);
    clock.rtc_local=0;CHECK(!file_setup_clock(client,&clock) && (setup_rtc_time>>11)==0);
    clock.offset_minutes=841;CHECK(file_setup_clock(client,&clock)==-EINVAL && setup_rtc_writes==2);
    int netfd=file_open(client,"/dev/net",O_RDONLY,0);CHECK(netfd>=0);
    struct ciuki_setup_net net={.version=1,.size=sizeof(net)};
    CHECK(!ua_write(client->memory,USER,&net,sizeof(net)));
    CHECK(!call(CIUKI_SYS_DEVCTL,netfd,CIUKI_SETUP_NET_QUERY,USER,sizeof(net),0));
    CHECK(!ua_read(client->memory,&net,USER,sizeof(net)) && net.count==0);
    client->setup_capability=false; client->subject->role=0;
    CHECK(call(CIUKI_SYS_DEVCTL,netfd,CIUKI_SETUP_NET_QUERY,USER,sizeof(net),0)==-EPERM);
    CHECK(!file_close(client,netfd));
    CHECK(file_setup_clock(client,&clock)==-EPERM);
    setup_test_mode=false;
    puts("Setup native metadata: authority, attributes, alias, bounded chain, EOF, mount/chain invalidation, UTC/local RTC PASS");
}
/* G6: native file_info (call 98) on one mounted FAT volume: attribute and
 * time round trips through the directory entry, the 8.3 alias, size on
 * disk, dirent attributes, refusals and read-only media. */
static int info_call(const char *path, struct ciuki_file_info *r)
{
    put_path(USER, path); CHECK(!ua_write(client->memory, USER2, r, sizeof(*r)));
    int e = call(CIUKI_SYS_FILE_INFO, USER, USER2, sizeof(*r), 0, 0);
    if (!e && r->operation == CIUKI_FILE_INFO_GET) CHECK(!ua_read(client->memory, r, USER2, sizeof(*r)));
    return e;
}
static int info_get(const char *path, struct ciuki_file_info *r)
{
    *r = (struct ciuki_file_info){.version = CIUKI_FILE_INFO_VERSION, .size = sizeof(*r)};
    return info_call(path, r);
}
static int info_set(const char *path, uint32_t mask, struct ciuki_file_info r)
{
    r.version = CIUKI_FILE_INFO_VERSION; r.size = sizeof(r); r.operation = CIUKI_FILE_INFO_SET; r.mask = mask;
    return info_call(path, &r);
}
static uint8_t listed_attributes(const char *dir, const char *name)
{
    int fd = file_open(client, dir, O_RDONLY | O_DIRECTORY, 0); CHECK(fd >= 0);
    struct ciuki_dirent entry; int n, found = -1;
    while ((n = locked_dents(file_fd(client, fd), &entry)) > 0) if (!strcmp(entry.d_name, name)) found = entry.d_attributes;
    CHECK(!n && !file_close(client, fd) && found >= 0);
    return (uint8_t)found;
}
static void test_file_info_volume(const char *root, unsigned index)
{
    char file[64], folder[64], deep[80];
    snprintf(file, sizeof(file), "%s/Attribute long name.txt", root);
    snprintf(folder, sizeof(folder), "%s/Attr folder", root);
    snprintf(deep, sizeof(deep), "%s/Attr folder/inner.txt", root);
    int fd = file_open(client, file, O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0);
    CHECK(io(fd, "0123456789", 10, true, false, 0) == 10); CHECK(!file_close(client, fd));
    struct ciuki_file_info r;
    CHECK(!info_get(file, &r));
    const uint32_t all = CIUKI_FILE_INFO_ATTRIBUTES | CIUKI_FILE_INFO_CREATED | CIUKI_FILE_INFO_ACCESSED |
        CIUKI_FILE_INFO_MODIFIED | CIUKI_FILE_INFO_SHORT_NAME | CIUKI_FILE_INFO_ALLOCATED;
    CHECK(r.version == CIUKI_FILE_INFO_VERSION && r.size == sizeof(r) && r.mask == all && !r.flags);
    CHECK(r.file_size == 10 && r.allocated == (uint64_t)volumes[index].spc * 512);
    CHECK(!strcmp(r.short_name, "ATTRIB~1.TXT") && (r.attributes & CIUKI_ATTR_ARCHIVE) && !(r.attributes & CIUKI_ATTR_DIRECTORY));
    /* Every settable bit round trips through the directory entry. */
    for (uint32_t bits = 0; bits <= CIUKI_ATTR_SETTABLE; bits++) {
        if (bits & ~CIUKI_ATTR_SETTABLE) continue;
        CHECK(!info_set(file, CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){.attributes = bits}));
        CHECK(!info_get(file, &r) && r.attributes == bits);
        CHECK(listed_attributes(root[0] ? root : "/", "Attribute long name.txt") == bits);
        struct px_path path; CHECK(!resolve_path(file, &path)); struct ciuki_stat st; CHECK(!locked_stat(path.node, &st));
        CHECK(st.st_mode == (S_IFREG | (bits & CIUKI_ATTR_READONLY ? 0444u : 0666u)));
    }
    /* Read-only is effective for native writers and removable by file_info. */
    CHECK(!info_set(file, CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){.attributes = CIUKI_ATTR_READONLY | CIUKI_ATTR_HIDDEN}));
    CHECK(file_open(client, file, O_WRONLY, 0) == -EACCES);
    /* Times: created keeps 10 ms (odd second + 500 ms), modified 2 s, accessed the day. */
    struct ciuki_file_info times = {.created = 981173107, .created_ms = 500, .modified = 1276070950, .accessed = 1577934000};
    CHECK(!info_set(file, CIUKI_FILE_INFO_CREATED | CIUKI_FILE_INFO_MODIFIED | CIUKI_FILE_INFO_ACCESSED, times));
    CHECK(!info_get(file, &r));
    CHECK(r.created == 981173107 && r.created_ms == 500 && r.modified == 1276070950 && r.accessed == 1577923200);
    CHECK(r.attributes == (CIUKI_ATTR_READONLY | CIUKI_ATTR_HIDDEN)); /* times leave attributes alone */
    times.modified = 1276070951; CHECK(!info_set(file, CIUKI_FILE_INFO_MODIFIED, times));
    CHECK(!info_get(file, &r) && r.modified == 1276070950 && r.created == 981173107);
    struct px_path path; CHECK(!resolve_path(file, &path)); struct ciuki_stat st; CHECK(!locked_stat(path.node, &st));
    CHECK(st.st_mtim.tv_sec == 1276070950 && st.st_atim.tv_sec == 1577923200);
    /* Refusals leave the entry unchanged. */
    unsigned writes = disk[index].writes;
    CHECK(info_set(file, CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){.attributes = 0x08}) == -EINVAL);
    /* fx-ntfswrite round 3: FAT has no compression; FORCE needs COMPRESSION. */
    CHECK(info_set(file, CIUKI_FILE_INFO_COMPRESSION, (struct ciuki_file_info){.attributes = CIUKI_ATTR_COMPRESSED}) == -EOPNOTSUPP);
    CHECK(info_set(file, CIUKI_FILE_INFO_COMPRESSION_FORCE, (struct ciuki_file_info){0}) == -EINVAL);
    CHECK(info_set(file, CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){.attributes = CIUKI_ATTR_DIRECTORY}) == -EINVAL);
    CHECK(info_set(file, 0, (struct ciuki_file_info){0}) == -EINVAL);
    CHECK(info_set(file, CIUKI_FILE_INFO_SHORT_NAME, (struct ciuki_file_info){0}) == -EINVAL);
    CHECK(info_set(file, CIUKI_FILE_INFO_MODIFIED, (struct ciuki_file_info){.modified = 0}) == -EINVAL);
    CHECK(info_set(file, CIUKI_FILE_INFO_MODIFIED, (struct ciuki_file_info){.modified = INT64_MIN}) == -EINVAL);
    CHECK(info_set(file, CIUKI_FILE_INFO_MODIFIED, (struct ciuki_file_info){.modified = INT64_MAX}) == -EINVAL);
    CHECK(info_set(file, CIUKI_FILE_INFO_MODIFIED, (struct ciuki_file_info){.modified = 4354819200LL}) == -EINVAL);
    CHECK(info_set(file, CIUKI_FILE_INFO_CREATED, (struct ciuki_file_info){.created = 981173107, .created_ms = 1000}) == -EINVAL);
    CHECK(info_set(root[0] ? root : "/", CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){.attributes = CIUKI_ATTR_DIRECTORY}) == -EINVAL);
    CHECK(disk[index].writes == writes);
    r = (struct ciuki_file_info){.version = 2, .size = sizeof(r)}; CHECK(info_call(file, &r) == -EINVAL);
    r = (struct ciuki_file_info){.version = 1, .size = sizeof(r), .operation = 7}; CHECK(info_call(file, &r) == -EINVAL);
    r = (struct ciuki_file_info){.version = 1, .size = sizeof(r), .reserved = 1}; CHECK(info_call(file, &r) == -EINVAL);
    put_path(USER, file);
    CHECK(call(CIUKI_SYS_FILE_INFO, USER, USER2, sizeof(r) - 1, 0, 0) == -EINVAL);
    CHECK(call(CIUKI_SYS_FILE_INFO, USER, USER2, sizeof(r), 1, 0) == -EINVAL);
    CHECK(call(CIUKI_SYS_FILE_INFO, USER, UINT32_MAX - 8, sizeof(r), 0, 0) == -EFAULT);
    char missing[80]; snprintf(missing, sizeof(missing), "%s/no such file", root);
    CHECK(info_get(missing, &r) == -ENOENT);
    /* A folder: hidden plus its own DIRECTORY bit; the root has no entry. */
    CHECK(!make_dir(folder));
    fd = file_open(client, deep, O_CREAT | O_EXCL | O_RDWR, 0666); CHECK(fd >= 0 && !file_close(client, fd));
    CHECK(!info_set(folder, CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){.attributes = CIUKI_ATTR_DIRECTORY | CIUKI_ATTR_HIDDEN | CIUKI_ATTR_READONLY}));
    CHECK(!info_get(folder, &r) && r.attributes == (CIUKI_ATTR_DIRECTORY | CIUKI_ATTR_HIDDEN | CIUKI_ATTR_READONLY));
    CHECK(listed_attributes(root[0] ? root : "/", "Attr folder") == (CIUKI_ATTR_DIRECTORY | CIUKI_ATTR_HIDDEN | CIUKI_ATTR_READONLY));
    /* A read-only folder still accepts new files (Windows ignores it, KB 326549). */
    fd = file_open(client, deep, O_RDWR, 0); CHECK(fd >= 0 && !file_close(client, fd));
    CHECK(!info_get(root[0] ? root : "/", &r) && r.attributes == CIUKI_ATTR_DIRECTORY && (r.flags & CIUKI_FILE_INFO_VOLUME_ROOT) &&
          !(r.mask & (CIUKI_FILE_INFO_CREATED | CIUKI_FILE_INFO_SHORT_NAME)));
    /* A read-only volume refuses honestly; reads still work and say so. */
    volumes[index].readonly = true;
    CHECK(info_set(file, CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){0}) == -EROFS);
    CHECK(!info_get(file, &r) && (r.flags & CIUKI_FILE_INFO_READ_ONLY_MEDIUM) && r.attributes == (CIUKI_ATTR_READONLY | CIUKI_ATTR_HIDDEN));
    volumes[index].readonly = false;
    CHECK(!info_set(file, CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){.attributes = CIUKI_ATTR_ARCHIVE}));
    CHECK(!info_set(folder, CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){.attributes = 0}));
    CHECK(!remove_path_native(deep, false) && !remove_path_native(folder, true) && !remove_path_native(file, false));
    printf("files file_info FAT%u: %u attribute combinations, times 10 ms/2 s/day, alias, size on disk, dirent, refusals, read-only volume PASS\n",
           volumes[index].type, CIUKI_ATTR_SETTABLE + 1 - 0x18);
}
static void test_cleanup_remove_match(void)
{
    const char *path="/cleanup-match.tmp";
    int fd=file_open(client,path,O_CREAT|O_RDWR,0600); CHECK(fd>=0);
    CHECK(io(fd,"safe",4,true,false,0)==4);
    struct ciuki_stat st; CHECK(!locked_stat(file_fd(client,fd)->node,&st));
    struct ciuki_file_info info; CHECK(!info_get(path,&info));
    struct ciuki_file_remove match={.version=1,.size=sizeof(match),.operation=CIUKI_FILE_INFO_REMOVE_MATCH,
        .attributes=info.attributes,.device=st.st_dev,.mode=st.st_mode,.inode=st.st_ino,
        .file_size=(uint64_t)st.st_size,.modified=st.st_mtim.tv_sec};
    struct trap_frame tf={.eax=CIUKI_SYS_FILE_INFO,.ebx=USER,.ecx=USER2,.edx=sizeof(match)};
    CHECK(!ua_write(client->memory,USER,path,strlen(path)+1));
    CHECK(!ua_write(client->memory,USER2,&match,sizeof(match)));
    int opened=call(tf.eax,tf.ebx,tf.ecx,tf.edx,0,0);
    if (opened!=-EBUSY) fprintf(stderr,"cleanup open result=%d\n",opened);
    CHECK(opened==-EBUSY);
    CHECK(!file_close(client,fd));
    fd=file_open(client,path,O_RDONLY,0); CHECK(fd>=0);
    CHECK(call(tf.eax,tf.ebx,tf.ecx,tf.edx,0,0)==-EBUSY);
    CHECK(!file_close(client,fd));
    match.file_size++; CHECK(!ua_write(client->memory,USER2,&match,sizeof(match)));
    CHECK(call(tf.eax,tf.ebx,tf.ecx,tf.edx,0,0)==-EAGAIN);
    match.file_size--; match.inode++; CHECK(!ua_write(client->memory,USER2,&match,sizeof(match)));
    CHECK(call(tf.eax,tf.ebx,tf.ecx,tf.edx,0,0)==-EAGAIN);
    match.inode--; CHECK(!ua_write(client->memory,USER2,&match,sizeof(match)));
    tf.edx--; CHECK(call(tf.eax,tf.ebx,tf.ecx,tf.edx,0,0)==-EINVAL); tf.edx++;
    CHECK(!call(tf.eax,tf.ebx,tf.ecx,tf.edx,0,0));
    struct px_path r; CHECK(resolve_path(path,&r)==-ENOENT);
    CHECK(call(tf.eax,tf.ebx,tf.ecx,tf.edx,0,0)==-ENOENT);
    puts("PASS cleanup atomic deletion: changed/replaced/open refusal, exact match, syscall validation");
}
static void test_file_info(void)
{
    test_file_info_volume("", 0);
    test_file_info_volume("/mnt/d", 1);
    if (mounted_volumes > 2) test_file_info_volume("/mnt/g", 2);
    struct ciuki_file_info r;
    CHECK(!info_get("/dev/null", &r) && r.mask == CIUKI_FILE_INFO_ATTRIBUTES && !r.attributes);
    CHECK(!info_get("/mnt", &r) && r.attributes == CIUKI_ATTR_DIRECTORY);
    CHECK(info_set("/dev/null", CIUKI_FILE_INFO_ATTRIBUTES, (struct ciuki_file_info){0}) == -EOPNOTSUPP);
    /* G6 volume labels: FAT spec rules, both copies, removal, read-only. */
    char padded[11];
    CHECK(media_label_encode("ciuki os", padded) == 0 && !memcmp(padded, "CIUKI OS   ", 11));
    CHECK(media_label_encode("TWELVE CHARS", padded) == -EINVAL && media_label_encode("A.B", padded) == -EINVAL);
    CHECK(media_label_encode("\xc3\xa8", padded) == -EINVAL && media_label_encode("", padded) == 0 && !memcmp(padded, "           ", 11));
    struct ciuki_media_label request={.version=CIUKI_MEDIA_VERSION,.size=sizeof(request),.drive=2};
    CHECK(!ua_write(client->memory,USER2,&request,sizeof(request)));
    CHECK(media_label(client,client->subject,NULL,MEDIA_GET_LABEL,USER2,sizeof(request)-1)==-EINVAL);
    CHECK(media_label(client,client->subject,NULL,MEDIA_GET_LABEL,UINT32_MAX-8,sizeof(request))==-EFAULT);
    CHECK(media_label(client,client->subject,NULL,MEDIA_GET_LABEL,USER2,sizeof(request))==-ENOENT);
    request.version=1; CHECK(!ua_write(client->memory,USER2,&request,sizeof(request)));
    CHECK(media_label(client,client->subject,NULL,MEDIA_GET_LABEL,USER2,sizeof(request))==-EOPNOTSUPP);
    request.version=CIUKI_MEDIA_VERSION; request.drive=26; CHECK(!ua_write(client->memory,USER2,&request,sizeof(request)));
    CHECK(media_label(client,client->subject,NULL,MEDIA_GET_LABEL,USER2,sizeof(request))==-EINVAL);
    request.drive=2; memset(request.label,'A',sizeof(request.label)); CHECK(!ua_write(client->memory,USER2,&request,sizeof(request)));
    CHECK(media_label(client,client->subject,NULL,MEDIA_SET_LABEL,USER2,sizeof(request))==-EINVAL);
    for (unsigned i = 0; i < mounted_volumes; i++) {
        struct ciuki_media_label label = {.drive = volume_drive(i)};
        int label_error=media_label_locked_apply(&vfs, &label, "DATA DISK  ");
        if (label_error || strcmp(label.label,"DATA DISK") || label.flags) fprintf(stderr,"label drive=%u error=%d text=%.12s flags=%u source=%.12s\n",label.drive,label_error,label.label,label.flags,volumes[i].volume_label);
        CHECK(!label_error && !strcmp(label.label,"DATA DISK") && !label.flags);
        CHECK(!strcmp(volumes[i].volume_label, "DATA DISK"));
        /* fx-vcache: a label change is ordinary metadata written behind
         * (docs/design/fat-metadata-write-behind.md); drain before reading the
         * media itself. */
        CHECK(!cache_barrier(&cache, &disk[i].dev) && !cache_dirty_bytes(&cache, &disk[i].dev));
        uint8_t boot[512]; CHECK(disk[i].dev.read(&disk[i].dev, 0, 1, boot) == 0);
        CHECK(!memcmp(boot + (volumes[i].type == 32 ? 71 : 43), "DATA DISK  ", 11));
        if (volumes[i].type==32 && volumes[i].backup && volumes[i].backup<volumes[i].reserved) {
            CHECK(!disk[i].dev.read(&disk[i].dev,volumes[i].backup,1,boot));
            CHECK(!memcmp(boot+71,"DATA DISK  ",11));
        }
        CHECK(!media_label_locked_apply(&vfs, &label, "RENAMED    ") && !strcmp(label.label, "RENAMED"));
        struct fat_entry entry; uint32_t cursor = 0; bool found = false;
        vfs_lock(&vfs, 0);
        vfs_reserve_locked(&vfs, 1u<<volume_drive(i));
        while (!VFS_IO(&vfs, fat_next_dos(&volumes[i], 0, &cursor, &entry))) if (!strcmp(entry.name, "RENAMED")) found = true;
        vfs_unlock(&vfs);
        CHECK(found);
        CHECK(!media_label_locked_apply(&vfs, &label, "           ") && !label.label[0]);
        CHECK(!cache_barrier(&cache, &disk[i].dev) && !cache_dirty_bytes(&cache, &disk[i].dev));
        CHECK(!disk[i].dev.read(&disk[i].dev, 0, 1, boot) && !memcmp(boot + (volumes[i].type == 32 ? 71 : 43), "NO NAME    ", 11));
        volumes[i].readonly = true;
        CHECK(media_label_locked_apply(&vfs, &label, "NOPE       ") == -EROFS);
        label.flags = 0; CHECK(!media_label_locked_apply(&vfs, &label, 0) && label.flags == CIUKI_MEDIA_LABEL_READ_ONLY);
        volumes[i].readonly = false;
    }
    struct ciuki_media_label none = {.drive = 9};
    CHECK(media_label_locked_apply(&vfs, &none, 0) == -ENOENT);
    puts("files G6 devices/synthetic nodes, volume labels (BS_VolLab + root entry, removal, rules, read-only) PASS");
}
/* fx-xf5 round 3: call 101 CIUKI_SECURITY_SERVICE_FILE's source on real FAT
 * files (fdtable.c file_handover_object): the caller's descriptor of a local
 * regular file is retained with its access mode, the same description; a
 * folder, a device node and a free or out-of-range descriptor are refused,
 * and a Win32 handle needs the Win32 personality (none here). */
static void test_handover_source(void)
{
    int rw = file_open(client, "/handover.bin", O_CREAT | O_RDWR, 0666); CHECK(rw >= 0);
    int ro = file_open(client, "/handover.bin", O_RDONLY, 0); CHECK(ro >= 0);
    int dir = file_open(client, "/", O_RDONLY | O_DIRECTORY, 0); CHECK(dir >= 0);
    int dev = file_open(client, "/dev/null", O_RDWR, 0); CHECK(dev >= 0);
    struct file_description *d = file_fd(client, rw); CHECK(d); uint32_t refs = d->references;
    struct proc_object *o = 0; uint32_t access = 9;
    CHECK(!file_handover_object(client, (uint32_t)rw, false, &o, &access) && o == &d->object && access == O_RDWR);
    CHECK(d->references == refs + 1);
    o->release(o); CHECK(d->references == refs);
    CHECK(!file_handover_object(client, (uint32_t)ro, false, &o, &access) && o == &file_fd(client, ro)->object && access == O_RDONLY);
    o->release(o);
    o = 0;
    CHECK(file_handover_object(client, (uint32_t)dir, false, &o, &access) == -EINVAL && !o);
    CHECK(file_handover_object(client, (uint32_t)dev, false, &o, &access) == -EINVAL && !o);
    CHECK(file_handover_object(client, 100, false, &o, &access) == -EBADF);
    CHECK(file_handover_object(client, 0xffffffffu, false, &o, &access) == -EBADF);
    CHECK(file_handover_object(client, (uint32_t)rw, true, &o, &access) == -EBADF && !o);
    CHECK(d->references == refs);
    all_closed();
    CHECK(!space->descriptions);
    puts("files handover source (fx-xf5 CIUKI_SECURITY_SERVICE_FILE): a regular FAT file's description retained with its access mode, folder/device/free descriptor/Win32 handle refused, no reference kept PASS");
}
static void test_security_cwd(void)
{
    struct process *boot=proc_supervisor();void *saved=boot->cwd;
    void (*saved_retain)(void *)=boot->cwd_retain, (*saved_release)(void *)=boot->cwd_release;
    boot->cwd=space->root;px_retain(boot->cwd);boot->cwd_retain=px_retain;boot->cwd_release=px_release;
    struct process *child;CHECK(!proc_prepare(client,&child));
    CHECK(!security_bootstrap_desktop(child));
    CHECK(security_credential(child)->uid==1000 && !security_system(child) && !child->cwd);
    CHECK(px_security_cwd(child,"relative")==-EINVAL && !child->cwd);
    CHECK(px_security_cwd(child,"/missing-security-profile")==-ENOENT && !child->cwd);
    CHECK(!px_security_cwd(child,"/") && child->cwd==space->root);
    CHECK(px_security_cwd(child,"/")==-EINVAL);
    uint32_t id=security_credential(child)->session_id,state;
    proc_discard(child);CHECK(!security_session_end(id,true,&state) && state==3);
    px_release(boot->cwd);boot->cwd=saved;boot->cwd_retain=saved_retain;boot->cwd_release=saved_release;
    puts("files security cwd: uid 1000 bootstrap, fresh root lookup, relative/missing/second assignment denied, zero leaked references PASS");
}
int main(int argc, char **argv)
{
    CHECK(argc==3 || argc==4 || argc==5);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram);
    controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1]) && !fake_open(&disk[1],argv[2]));
    disk[0].undo_enabled=disk[1].undo_enabled=true;
    if (argc==5) { CHECK(!fake_open(&disk[2],argv[4])); disk[2].undo_enabled=true; mounted_volumes=3; } /* G6: FAT12 at G: */
    CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    for (unsigned i=0;i<mounted_volumes;i++) { CHECK(!fat_mount(&volumes[i],&cache,&disk[i].dev,0,disk[i].dev.capacity,true)); CHECK(!vfs_attach(&vfs,volume_drive(i),&volumes[i])); }
    CHECK(volumes[0].volume_serial==0x00c1a001 && volumes[1].volume_serial==0x00c1a001);
    CHECK(!files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    test_security_cwd();
    test_paths(); test_fds(); test_io(); test_namespace(); test_syscalls(); test_read_interruption(); test_peer_walk_copy(); test_trapped_window(); test_lifetime_and_legacy(); test_overwrite_ctime(); test_concurrent_append(); test_clocks(); test_net_node(); test_session_node(); test_dir_watch(); test_media_node();
    test_com_nodes(); test_lpt_nodes(); test_drm_node(); test_uname(); test_optical_native();
    test_launch_reads(); test_launch_throughput(); test_launch_sparse(); test_launch_pe_view(); test_paged_image();
    test_registry_commit(); test_setup_metadata(); test_file_info(); test_cleanup_remove_match();
    test_handover_source();   /* fx-xf5 round 3 */
    unsigned prior_pages = pages_used, prior_heap = heap_blocks;
    CHECK(f2_files_post_commit_fault());
    CHECK(pages_used == prior_pages && heap_blocks == prior_heap);
    puts("files guest fault boundary: production sparse FAT32/cache/fd positive count, sticky fsync and teardown PASS");
    if (argc >= 4) {
        FILE *file = fopen(argv[3], "rb"); CHECK(file);
        CHECK(!fseek(file, 0, SEEK_END)); long size = ftell(file); CHECK(size == 12292);
        rewind(file); uint8_t *payload = malloc((size_t)size); CHECK(payload);
        CHECK(fread(payload, 1, (size_t)size, file) == (size_t)size); fclose(file);
        struct ciuki_file input = { .cookie=payload, .bytes=(uint32_t)size, .read=real_payload_read };
        struct elf_image im; CHECK(!elf_validate(&input,&im) && im.count == 2 && im.bytes == 4*PAGE_SIZE);
        struct uaddr memory; CHECK(!ua_init(&memory,&memory) && !elf_load(&input,&im,&memory));
        CHECK(!get_word(&memory,FILES_RESULT)); ua_destroy(&memory); free(payload);
        puts("files NASM ELF: production validate/load PASS (execution not run)");
    }
    all_closed(); stop_collect(client);
    struct file_ledger ledger; files_snapshot(space,&ledger); CHECK(!ledger.descriptions && !ledger.pins);
    for (unsigned i=0;i<mounted_volumes;i++) CHECK(!vfs_detach(&vfs,volume_drive(i)));
    vfs_destroy(&vfs); cache_destroy(&cache);
    for (unsigned i=0;i<mounted_volumes;i++) { fake_reset(&disk[i]); fake_close(&disk[i]); }
    CHECK(!pages_used && heap_blocks==1);
    test_write_failures(argv[1]);
    printf("files final: descriptors=0 pins=0 pages=0 checks=%u PASS\n",checks);
    free(ram); return 0;
}
#ifdef FD_TABLE_STACK_TEST
#undef main
#endif

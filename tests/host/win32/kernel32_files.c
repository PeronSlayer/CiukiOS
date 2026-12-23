/* Real Win32 drive service over production POSIX/VFS/FAT, fake block device.
 * Object-table lifetime is isolated here; the production table has its own
 * kernel_core_test. No PE execution or guest boot is claimed.
 * SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#include "../proc/files_test.c"
#include <ciuki/w32_core.h>
#include <ciuki/w32_objects.h>
#include <ciuki/com.h>
#include <ciuki/kheap_limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include "../t23_trial.h"
void w32_refusal_queue(struct process *p,uint32_t why,const char *name,uint32_t error){(void)p;(void)name;CHECK(why==W32_REFUSE_DRIVER&&error==5);}
static struct w32_object *handles[64];
static unsigned core_allocations;
static struct {unsigned count;uint32_t handle,action,drive,bytes,error;uint64_t file,offset;} optical_seen;
void w32_protect_file(struct proc_thread *t,uint32_t handle,uint32_t action,uint32_t drive,uint64_t file,
                      uint64_t offset,uint32_t requested,uint32_t bytes,uint32_t error,uint32_t duration){
  (void)requested;(void)duration;CHECK(t==client_thread);
  if(action!=W32_F_READ&&action!=W32_F_SEEK)return;
  optical_seen.count++;optical_seen.handle=handle;optical_seen.action=action;optical_seen.drive=drive;
  optical_seen.file=file;optical_seen.offset=offset;optical_seen.bytes=bytes;optical_seen.error=error;
}
static bool probe_win32_allocs;
static uint32_t relay_buffer_max;
static uint32_t observed_read_hits,observed_read_wait;
void w32_file_observer(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t) __attribute__((weak));
void w32_file_observer(uint32_t action,uint32_t ms,uint32_t bytes,uint32_t hits,uint32_t wait) {
  (void)ms; (void)bytes;
  if(action==W32_F_READ){observed_read_hits=hits;observed_read_wait=wait;}
}
/* Hardware boundary only: retain the production Win32 handles, copied user
 * records, credentials and file descriptions for the COM transport check. */
int com_control(unsigned,uint32_t,uint32_t,void *,unsigned,bool) __attribute__((weak));
static unsigned comm_calls;
static uint32_t comm_mask_seen,comm_purge_seen;
int com_control(unsigned port,uint32_t generation,uint32_t op,void *record,unsigned bytes,bool writable) {
  CHECK(port==2 && generation==7);comm_calls++;
  uint32_t *header=record;
  if(header[0]!=1 || header[1]!=bytes) return -EINVAL;
  if(op==COM_GET_LINE) {
    CHECK(bytes==sizeof(struct ciuki_com_line));
    *(struct ciuki_com_line *)record=(struct ciuki_com_line){1,40,38400,8,1,0,0,0,0,0};
  } else if(op==COM_SET_LINE) return writable ? 0 : -EACCES;
  else if(op==COM_SET_EVENTS) { /* fx-gap61 w32r2: SetCommMask reaches the driver */
    CHECK(bytes==sizeof(struct ciuki_com_event));comm_mask_seen=((struct ciuki_com_event *)record)->mask;
  } else if(op==COM_PURGE) { CHECK(bytes==sizeof(struct ciuki_com_purge));comm_purge_seen=((struct ciuki_com_purge *)record)->flags; }
  else if(op==COM_IMMEDIATE) { CHECK(bytes==sizeof(struct ciuki_com_immediate));return writable ? 0 : -EACCES; }
  else return -ENOTTY;
  return 0;
}
/* WaitCommEvent's blocking driver call (files.c holds no lock across it). */
int com_wait_event(unsigned,uint32_t,struct ciuki_com_event *,bool (*)(void)) __attribute__((weak));
int com_wait_event(unsigned port,uint32_t generation,struct ciuki_com_event *e,bool (*cancelled)(void)) {
  CHECK(port==2 && generation==7 && cancelled && !cancelled());comm_calls++;
  if(e->timeout_ms!=CIUKI_COM_WAIT_FOREVER) return -EAGAIN;
  e->events=CIUKI_COM_EV_RXCHAR|CIUKI_COM_EV_CTS;return 0;
}
/* fx-q3kernel: allocations the kernel serves with a contiguous PMM run
 * (objects.c: anything above KHEAP_MAX_REQUEST). */
unsigned w32_contiguous_runs; /* external: a fixture that never reads it stays warning-free */
void *w32_alloc(uint32_t n) {
  if(probe_win32_allocs) {CHECK(n<=BLKDEV_READ_BYTES);if(n>relay_buffer_max)relay_buffer_max=n;}
  if(n>KHEAP_MAX_REQUEST) w32_contiguous_runs++;
  void *p = calloc(1, n);
  if (p)
    core_allocations++;
  return p;
}
void w32_free(void *p, uint32_t n) {
  (void)n;
  if (p) {
    core_allocations--;
    free(p);
  }
}
struct w32_object *w32_object_new(uint32_t type) {
  struct w32_object *o = w32_alloc(sizeof(*o));
  if (o) {
    o->type = type;
    o->refs = 1;
  }
  return o;
}
void w32_retain(struct w32_object *o) {
  if (o)
    o->refs++;
}
extern void w32_find_destroy(struct w32_object *);
extern void w32_change_destroy(struct w32_object *);
void w32_release(struct w32_object *o) {
  if (o && !--o->refs) {
    if (o->type == W32_OBJ_CHANGE)
      w32_change_destroy(o);
    if (o->type == W32_OBJ_FILE && o->u.file.description)
      o->u.file.description->object.release(&o->u.file.description->object);
    if (o->type == W32_OBJ_FIND)
      w32_find_destroy(o);
    w32_free(o, sizeof(*o));
  }
}
struct w32_object *w32_lookup(struct proc_thread *t, uint32_t h,
                              uint32_t type) {
  (void)t;
  struct w32_object *o = h && !(h & 3) && h / 4 < 64 ? handles[h / 4] : 0;
  return o && o->type == type ? o : 0;
}
uint32_t w32_handle_install(struct process *p, struct w32_object *o,
                            uint32_t access, bool inherit, uint32_t *h) {
  (void)p;
  (void)access;
  (void)inherit;
  for (unsigned i = 1; i < 64; i++)
    if (!handles[i]) {
      handles[i] = o;
      w32_retain(o);
      *h = i * 4;
      return 0;
    }
  return 4;
}
static void close_handle(uint32_t h) {
  CHECK(h / 4 < 64 && handles[h / 4]);
  struct w32_object *o = handles[h / 4];
  handles[h / 4] = 0;
  w32_release(o);
}
#include "../../../src/kernel/proc/win32/files.c"
static uint32_t path_request(const char *path, unsigned action) {
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = action, .path = USER};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
/* f1-89 Amendment 1 item 2: a DOS delete parked after taking the writer
 * turn but before publishing its tombstone, against Win32 SetFileAttributes
 * of the same path. The attribute call must find the file gone and must
 * never rewrite (resurrect) the deleted slot. */
int __real_cache_reserve(struct block_cache *, struct blkdev *, const struct cache_reserve_sector *,
                         unsigned, struct cache_reservation *);
static atomic_bool race_armed, race_parked, race_release;
static _Thread_local bool race_actor;
static void race_reservation(void) {
  if (race_actor && atomic_exchange(&race_armed, false)) {
    atomic_store(&race_parked, true);
    while (!atomic_load(&race_release)) sched_yield();
  }
}
int __wrap_cache_reserve(struct block_cache *c, struct blkdev *d, const struct cache_reserve_sector *set,
                         unsigned n, struct cache_reservation *r) {
  race_reservation();
  return __real_cache_reserve(c, d, set, n, r);
}
int __real_cache_reserve_ordered(struct block_cache *, struct blkdev *, const struct cache_reserve_sector *,
                                 unsigned, struct cache_reservation *, enum cache_ordered_stage);
int __wrap_cache_reserve_ordered(struct block_cache *c, struct blkdev *d, const struct cache_reserve_sector *set,
                                 unsigned n, struct cache_reservation *r, enum cache_ordered_stage stage) {
  race_reservation();
  return __real_cache_reserve_ordered(c, d, set, n, r, stage);
}
static int race_delete_error;
static void *race_delete(void *arg) {
  (void)arg; race_actor = true;
  struct vfs_table t; CHECK(!vfs_table_init(&vfs, &t, 2));
  race_delete_error = vfs_delete(&t, "C:/WINDOWS/RACE.TXT");
  vfs_table_destroy(&t); return 0;
}
static void *race_release_when_queued(void *arg) {
  (void)arg;
  for (bool queued = false; !queued; sched_yield()) {
    vfs_lock(&vfs, 0); queued = vfs.turn_waiters[2] != 0; vfs_unlock(&vfs);
  }
  atomic_store(&race_release, true); return 0;
}
static uint32_t path_request(const char *path, unsigned action);
static void delete_attr_race(void) {
  int fd = file_open(client, "/WINDOWS/RACE.TXT", O_CREAT | O_RDWR, 0666);
  CHECK(fd >= 0 && io(fd, "race", 4, true, false, 0) == 4 && !file_close(client, fd));
  atomic_store(&race_parked, false); atomic_store(&race_release, false); atomic_store(&race_armed, true);
  pthread_t deleter, releaser;
  CHECK(!pthread_create(&deleter, 0, race_delete, 0));
  while (!atomic_load(&race_parked)) sched_yield();
  CHECK(!pthread_create(&releaser, 0, race_release_when_queued, 0));
  uint32_t error = path_request("C:\\WINDOWS\\RACE.TXT", W32_F_ATTR);
  CHECK(!pthread_join(releaser, 0) && !pthread_join(deleter, 0));
  CHECK(!race_delete_error && error == 2);
  struct vfs_table t; struct fat_entry e; CHECK(!vfs_table_init(&vfs, &t, 2));
  CHECK(vfs_stat(&t, "C:/WINDOWS/RACE.TXT", &e) == -FS_ENOENT);
  vfs_table_destroy(&t);
  puts("PASS f1-89 delete versus SetFileAttributes: attribute call queued for the writer turn, "
       "ERROR_FILE_NOT_FOUND, deleted slot not resurrected");
}
/* fx-emptydrive: an empty CD-ROM drive (E:) and floppy drive (A:) keep their
 * letters. GetLogicalDrives lists them, GetDriveType answers DRIVE_CDROM /
 * DRIVE_REMOVABLE from the record copied with ERROR_NOT_READY, volume, space,
 * open, find, attribute and directory requests fail with ERROR_NOT_READY (21);
 * a letter nobody owns stays ERROR_INVALID_DRIVE (15) / not found. */
static struct ciuki_w32_file_args open_request(const char *path, unsigned access, unsigned share, unsigned disposition);
static uint32_t disk_request(const char *path, struct ciuki_w32_disk_info *info) {
  if (path) put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_DISK, .path = path ? USER : 0,
                                  .buffer = USER2, .bytes = sizeof(*info)};
  CHECK(!ua_write(client->memory, USER2, &(struct ciuki_w32_disk_info){0}, sizeof(*info)));
  CHECK(!w32_file_call(client_thread, &a));
  CHECK(!ua_read(client->memory, info, USER2, sizeof(*info)));
  return a.error;
}
static void empty_drives(void) {
  vfs_lock(&vfs, 0); vfs.slot_type[4] = VFS_SLOT_OPTICAL; vfs.slot_type[0] = VFS_SLOT_FLOPPY; vfs_unlock(&vfs);
  struct ciuki_w32_disk_info info;
  CHECK(!disk_request(0, &info) && info.drives == ((1u << 0) | (1u << 2) | (1u << 3) | (1u << 4)) && info.type == 3);
  CHECK(disk_request("E:\\", &info) == 21 && info.type == 5 && info.drives == 0x1du && !info.label[0] &&
        !info.filesystem[0] && !info.total_low && !info.free_low);
  CHECK(disk_request("A:\\", &info) == 21 && info.type == 2);
  CHECK(disk_request("D:\\", &info) == 0 && info.type == 3);
  CHECK(disk_request("F:\\", &info) == 15 && !info.type);
  struct ciuki_w32_file_args a = open_request("E:\\SETUP.EXE", 0x80000000u, 7, 3);
  CHECK(a.error == 21 && !a.result);
  CHECK(open_request("A:\\README.TXT", 0x80000000u, 7, 3).error == 21);
  CHECK(open_request("E:\\NEW.TXT", 0x40000000u, 0, 2).error == 21);
  CHECK(open_request("F:\\SETUP.EXE", 0x80000000u, 7, 3).error != 21);
  CHECK(path_request("E:\\GAMES", W32_F_MKDIR) == 21);
  put_path(USER, "E:\\*.*");
  struct ciuki_w32_file_info found;
  a = (struct ciuki_w32_file_args){.action = W32_F_FIRST, .path = USER, .buffer = USER2, .bytes = sizeof(found)};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 21 && !a.result);
  put_path(USER, "E:\\SETUP.EXE");
  a = (struct ciuki_w32_file_args){.action = W32_F_STAT, .path = USER, .buffer = USER2, .bytes = sizeof(found)};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 21);
  vfs_lock(&vfs, 0); vfs.slot_type[4] = 0; vfs.slot_type[0] = 0; vfs_unlock(&vfs);
  CHECK(disk_request("E:\\", &info) == 15);
  puts("PASS fx-emptydrive Win32 drives: empty CD-ROM E: and floppy A: in GetLogicalDrives, DRIVE_CDROM/DRIVE_REMOVABLE "
       "with ERROR_NOT_READY for volume/space, open/create/find/stat/mkdir ERROR_NOT_READY, unknown letter ERROR_INVALID_DRIVE");
}
static void empty_drives_by_identity(void) {
  struct ciuki_credential saved = client->subject->credential;
  for (unsigned admin = 0; admin < 2; admin++) {
    client->subject->credential = (struct ciuki_credential){
        .version = 1, .size = sizeof(struct ciuki_credential), .uid = 1000,
        .primary_gid = 545, .session_id = 1, .flags = CIUKI_CRED_INTERACTIVE,
        .group_count = admin ? 2 : 1, .groups = {admin ? 544 : 545, 545}};
    CHECK(security_admin(client) == (bool)admin);
    empty_drives();
  }
  client->subject->credential = saved;
  puts("PASS fx-emptydrive administrator and Standard user: no find handle without media");
}
static struct ciuki_w32_file_args open_request(const char *path,
                                               unsigned access, unsigned share,
                                               unsigned disposition) {
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_OPEN,
                                  .path = USER,
                                  .access = access,
                                  .share = share,
                                  .disposition = disposition};
  CHECK(!w32_file_call(client_thread, &a));
  return a;
}
static uint32_t lock_request(uint32_t h,unsigned op,uint64_t offset,uint64_t bytes,unsigned flags) {
  struct ciuki_w32_file_args a={.action=op,.handle=h,.low=(uint32_t)offset,
      .high=(uint32_t)(offset>>32),.bytes=(uint32_t)bytes,.share=(uint32_t)(bytes>>32),.flags=flags};
  CHECK(!w32_file_call(client_thread,&a));return a.error;
}
static uint32_t move_request(const char *from, const char *to) {
  put_path(USER, from);
  put_path(USER2, to);
  struct ciuki_w32_file_args a = {.action=W32_F_MOVE, .path=USER, .path2=USER2};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
/* ---- fx-w32files: CreateFile's access mask (item 1), SetFilePointer before
 * the start (item 2) and \\?\ names (item 4) on the production FAT driver.
 * Sources: Microsoft Learn CreateFileW, File Security and Access Rights,
 * Generic Access Rights, SetFilePointer, Naming Files; Wine 10.0
 * advapi32/tests/security.c test_file_security and ntdll/tests/file.c
 * test_file_readonly_access (both run on Windows), server/fd.c
 * check_sharing, ntdll/path.c, ntdll/unix/file.c lookup_unix_name. */
static struct ciuki_w32_file_info handle_info(uint32_t h);
static struct ciuki_w32_file_args w32f_open(const char *path, unsigned access, unsigned share,
                                            unsigned disposition, unsigned flags) {
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = access,
                                  .share = share, .disposition = disposition, .flags = flags};
  CHECK(!w32_file_call(client_thread, &a));
  CHECK(!!a.error == !a.result);
  return a;
}
static uint32_t w32f_access(uint32_t h) { CHECK(h / 4 < 64 && handles[h / 4]); return handles[h / 4]->u.file.access; }
static struct file_description *w32f_description(uint32_t h) { return handles[h / 4]->u.file.description; }
static uint32_t w32f_io(unsigned action, uint32_t h, const char *data, uint32_t bytes, uint32_t *done) {
  if (data) CHECK(!ua_write(client->memory, USER2, data, bytes));
  struct ciuki_w32_file_args a = {.action = action, .handle = h, .buffer = USER2, .bytes = bytes};
  CHECK(!w32_file_call(client_thread, &a));
  if (done) *done = a.result;
  return a.error;
}
static uint32_t w32f_positioned_write(uint32_t h, uint32_t offset, const char *data, uint32_t bytes) {
  CHECK(!ua_write(client->memory, USER2, data, bytes));
  struct ciuki_w32_file_args a = {.action = W32_F_WRITE, .handle = h, .buffer = USER2, .bytes = bytes,
                                  .low = offset, .flags = 0x10000u};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static uint32_t w32f_seek(uint32_t h, int64_t distance, unsigned method, int64_t *position) {
  struct ciuki_w32_file_args a = {.action = W32_F_SEEK, .handle = h, .low = (uint32_t)(uint64_t)distance,
                                  .high = (uint32_t)((uint64_t)distance >> 32), .flags = method};
  CHECK(!w32_file_call(client_thread, &a));
  if (position) *position = (int64_t)(((uint64_t)a.high << 32) | a.low);
  return a.error;
}
static uint32_t w32f_set_write_time(uint32_t h, uint16_t date, uint16_t time) {
  struct ciuki_w32_file_info f = {0};
  f.write_date = date; f.write_time = time;
  CHECK(!ua_write(client->memory, USER2, &f, sizeof(f)));
  struct ciuki_w32_file_args a = {.action = W32_F_TIMES, .handle = h, .buffer = USER2, .bytes = sizeof(f), .flags = 4};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static uint32_t w32f_attr(const char *path, unsigned attributes) {
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_ATTR, .path = USER, .flags = attributes};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static uint32_t w32f_fullpath(const char *path, char *out, uint32_t cap) {
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_FULLPATH, .path = USER, .buffer = USER2, .bytes = cap};
  CHECK(!w32_file_call(client_thread, &a));
  if (!a.error) CHECK(!ua_read(client->memory, out, USER2, a.result));
  return a.error;
}
#define W32F_RA 0x00100080u /* KERNEL32 CreateFile's SYNCHRONIZE | FILE_READ_ATTRIBUTES */
static void w32files_access_mask(void) {
  char text[16];
  uint32_t done = 0;
  struct ciuki_w32_file_args a = w32f_open("C:\\W32F.TXT", 0xc0000000u | W32F_RA, 0, 2, 0);
  CHECK(!a.error && w32f_io(W32_F_WRITE, a.result, "abcdef", 6, &done) == 0 && done == 6);
  close_handle(a.result);
  /* The file generic mapping (Wine test_file_security on Windows: a handle
   * holds the mapped specific rights, GENERIC_ALL is FILE_ALL_ACCESS). */
  static const struct { uint32_t access, mapped; } maps[] = {
    {0x80000000u, 0x00120089u}, {0x40000000u, 0x00120116u | 0x80u}, {0x20000000u, 0x001200a0u},
    {0x10000000u, 0x001f01ffu}, {0x02000000u, 0x001f01ffu}, {0, 0x00100080u}, {0x00020000u, 0x00120080u},
  };
  for (unsigned i = 0; i < sizeof(maps) / sizeof(maps[0]); i++) {
    a = w32f_open("C:\\W32F.TXT", maps[i].access | W32F_RA, 7, 3, 0);
    CHECK(!a.error && w32f_access(a.result) == (maps[i].mapped | W32F_RA));
    uint32_t read = w32f_io(W32_F_READ, a.result, 0, 3, &done);
    CHECK(read == (maps[i].mapped & 1u ? 0u : 5u));
    CHECK(w32f_io(W32_F_WRITE, a.result, "Z", 0, &done) == (maps[i].mapped & 6u ? 0u : 5u));
    close_handle(a.result);
  }
  /* An attribute-only handle (0, FILE_READ_ATTRIBUTES, SYNCHRONIZE,
   * READ_CONTROL): metadata, no data (Wine test_file_security: ReadFile on
   * CreateFile(0) is ERROR_ACCESS_DENIED). It holds no POSIX write or
   * metadata right and maps no section. */
  a = w32f_open("C:\\W32F.TXT", W32F_RA | 0x00020000u, 0, 3, 0);
  CHECK(!a.error);
  uint32_t ra = a.result;
  struct file_description *d = w32f_description(ra);
  CHECK((d->flags & O_ACCMODE) == O_RDONLY && !(d->granted & (POLICY_WRITE | POLICY_META | POLICY_REMOVE)));
  CHECK(handle_info(ra).size_low == 6);
  CHECK(w32f_io(W32_F_READ, ra, 0, 3, &done) == 5 && !done);
  CHECK(w32f_io(W32_F_WRITE, ra, "Z", 1, &done) == 5 && !done);
  CHECK(w32f_io(W32_F_TRUNCATE, ra, 0, 0, 0) == 5);
  CHECK(w32f_set_write_time(ra, 0x5021, 0) == 5);
  CHECK(lock_request(ra, W32_F_LOCK, 0, 1, 1) == 87);
  /* Wine server/fd.c check_sharing: a handle without read, write or delete
   * data rights neither denies nor is denied sharing. */
  a = w32f_open("C:\\W32F.TXT", 0x80000000u | W32F_RA, 0, 3, 0);
  CHECK(!a.error);
  uint32_t exclusive = a.result;
  a = w32f_open("C:\\W32F.TXT", W32F_RA, 0, 3, 0);
  CHECK(!a.error); close_handle(a.result);
  CHECK(w32f_open("C:\\W32F.TXT", 0x00000001u | W32F_RA, 7, 3, 0).error == 32);
  CHECK(w32f_open("C:\\W32F.TXT", 0x00000004u | W32F_RA, 7, 3, 0).error == 32);
  close_handle(exclusive);
  close_handle(ra);
  /* Specific data rights. FILE_APPEND_DATA without FILE_WRITE_DATA writes
   * at the end even at an OVERLAPPED offset (Wine NtWriteFile append_write)
   * and cannot cut the file (SetEndOfFile: GENERIC_WRITE). */
  a = w32f_open("C:\\W32F.TXT", 0x00000004u | W32F_RA, 7, 3, 0);
  CHECK(!a.error && (w32f_description(a.result)->flags & (O_ACCMODE | O_APPEND)) == (O_WRONLY | O_APPEND));
  CHECK(!w32f_positioned_write(a.result, 0, "gh", 2));
  CHECK(w32f_io(W32_F_TRUNCATE, a.result, 0, 0, 0) == 5 && w32f_io(W32_F_READ, a.result, 0, 1, &done) == 5);
  close_handle(a.result);
  a = w32f_open("C:\\W32F.TXT", 0x00000001u | W32F_RA, 7, 3, 0);
  CHECK(!a.error && !w32f_io(W32_F_READ, a.result, 0, 8, &done) && done == 8);
  CHECK(!ua_read(client->memory, text, USER2, 8) && !memcmp(text, "abcdefgh", 8));
  CHECK(w32f_io(W32_F_WRITE, a.result, "Z", 1, &done) == 5);
  close_handle(a.result);
  /* FILE_WRITE_ATTRIBUTES alone: SetFileTime (PX_O_META), no data write. */
  a = w32f_open("C:\\W32F.TXT", 0x00000100u | W32F_RA, 7, 3, 0);
  CHECK(!a.error);
  d = w32f_description(a.result);
  CHECK((d->flags & O_ACCMODE) == O_RDONLY && (d->granted & POLICY_META) && !(d->granted & POLICY_WRITE));
  CHECK(!w32f_set_write_time(a.result, 0x5021, 0x6000) && handle_info(a.result).write_date == 0x5021);
  CHECK(w32f_io(W32_F_WRITE, a.result, "Z", 1, &done) == 5 && w32f_io(W32_F_TRUNCATE, a.result, 0, 0, 0) == 5);
  close_handle(a.result);
  /* A GENERIC_READ handle cannot set the times (no FILE_WRITE_ATTRIBUTES). */
  a = w32f_open("C:\\W32F.TXT", 0x80000000u | W32F_RA, 7, 3, 0);
  CHECK(!a.error && w32f_set_write_time(a.result, 0x5022, 0) == 5);
  close_handle(a.result);
  /* Bits no file right maps: ERROR_INVALID_PARAMETER; ACCESS_SYSTEM_SECURITY:
   * ERROR_PRIVILEGE_NOT_HELD; TRUNCATE_EXISTING needs write data access. */
  CHECK(w32f_open("C:\\W32F.TXT", 0x00000200u, 7, 3, 0).error == 87);
  CHECK(w32f_open("C:\\W32F.TXT", 0x04000000u, 7, 3, 0).error == 87);
  CHECK(w32f_open("C:\\W32F.TXT", 0x01000000u | 0x80000000u, 7, 3, 0).error == 1314);
  CHECK(w32f_open("C:\\W32F.TXT", 0x80000000u | W32F_RA, 7, 5, 0).error == 87);
  /* A read-only file: no write class (fastfat FatCheckFileAccess; Wine
   * test_file_readonly_access on Windows: FILE_GENERIC_WRITE is
   * STATUS_ACCESS_DENIED), FILE_WRITE_ATTRIBUTES allowed. */
  CHECK(!w32f_attr("C:\\W32F.TXT", 1));
  static const uint32_t refused[] = {0x40000000u, 0x00000002u, 0x00000004u, 0x10000000u, 0x02000000u, 0x00010000u};
  for (unsigned i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
    CHECK(w32f_open("C:\\W32F.TXT", refused[i] | W32F_RA, 7, 3, 0).error == 5);
  a = w32f_open("C:\\W32F.TXT", 0x00000100u | W32F_RA, 7, 3, 0);
  CHECK(!a.error && !w32f_set_write_time(a.result, 0x5023, 0) && handle_info(a.result).write_date == 0x5023);
  close_handle(a.result);
  a = w32f_open("C:\\W32F.TXT", 0x80000000u | W32F_RA, 7, 3, 0);
  CHECK(!a.error); close_handle(a.result);
  CHECK(!w32f_attr("C:\\W32F.TXT", 0x20));
  /* A folder with FILE_FLAG_BACKUP_SEMANTICS takes the write classes
   * (Wine test_file_security on Windows: GENERIC_WRITE and GENERIC_ALL);
   * its description only reads; SetFileTime works on it. */
  CHECK(!path_request("C:\\W32FDIR", W32_F_MKDIR));
  a = w32f_open("C:\\W32FDIR", 0x40000000u | W32F_RA, 7, 3, 0x02000000u);
  CHECK(!a.error);
  d = w32f_description(a.result);
  CHECK((d->flags & O_ACCMODE) == O_RDONLY && d->node->kind == PX_DIRECTORY && (d->granted & POLICY_META));
  CHECK(!w32f_set_write_time(a.result, 0x5024, 0) && handle_info(a.result).write_date == 0x5024);
  close_handle(a.result);
  CHECK(w32f_open("C:\\W32FDIR", 0x40000000u | W32F_RA, 7, 3, 0).error == 5);
  CHECK(!path_request("C:\\W32FDIR", W32_F_RMDIR));
  puts("PASS fx-w32files item 1 access mask: generic mapping, attribute-only handle without data, sharing classes, append-only, FILE_WRITE_ATTRIBUTES alone, 87/1314, read-only file, folder write classes");
}
static void w32files_negative_seek(void) {
  struct ciuki_w32_file_args a = w32f_open("C:\\W32F.TXT", 0x80000000u | W32F_RA, 7, 3, 0);
  CHECK(!a.error);
  uint32_t h = a.result;
  for (unsigned cached = 0; cached < 2; cached++) {
    w32_cached_handle_off = !cached;
    int64_t at = 0;
    CHECK(!w32f_seek(h, 3, 0, &at) && at == 3);
    CHECK(w32f_seek(h, -1, 0, 0) == 131);
    CHECK(w32f_seek(h, -4, 1, 0) == 131);
    CHECK(w32f_seek(h, -9, 2, 0) == 131);
    CHECK(w32f_seek(h, INT64_MIN, 1, 0) == 131);
    CHECK(!w32f_seek(h, 0, 1, &at) && at == 3); /* unchanged */
    CHECK(w32f_seek(h, -1, 3, 0) == 87);
    CHECK(!w32f_seek(h, -3, 1, &at) && at == 0);
  }
  w32_cached_handle_off = false;
  close_handle(h);
  puts("PASS fx-w32files item 2 SetFilePointer before the start: ERROR_NEGATIVE_SEEK (131), the pointer unchanged, cached and complete paths");
}
/* A path call with an output record (W32_F_STAT copies one: 998 without). */
static uint32_t w32f_path(const char *path, unsigned action) {
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = action, .path = USER, .buffer = USER2,
                                  .bytes = sizeof(struct ciuki_w32_file_info)};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static void w32files_verbatim_names(void) {
  char full[FS_PATH_BYTES];
  CHECK(w32f_path("\\\\?\\C:\\W32F.TXT", W32_F_STAT) == 0);
  CHECK(w32f_path("\\\\?\\c:\\w32f.txt", W32_F_STAT) == 0);
  struct ciuki_w32_file_args a = w32f_open("\\\\?\\C:\\W32F.TXT", 0x80000000u | W32F_RA, 7, 3, 0);
  CHECK(!a.error); close_handle(a.result);
  /* No trimming: "W32F.TXT." is not "W32F.TXT" (the Win32 form trims it). */
  CHECK(w32f_path("C:\\W32F.TXT.", W32_F_STAT) == 0);
  CHECK(w32f_path("\\\\?\\C:\\W32F.TXT.", W32_F_STAT) != 0);
  CHECK(w32f_path("\\\\?\\C:\\W32F.TXT ", W32_F_STAT) != 0);
  /* No "." or ".." processing and no duplicate backslash or '/'
   * (STATUS_OBJECT_NAME_INVALID). */
  static const char *invalid[] = {"\\\\?\\C:\\WINDOWS\\..\\W32F.TXT", "\\\\?\\C:\\.\\W32F.TXT", "\\\\?\\C:\\WINDOWS\\\\W32F.TXT",
                                  "\\\\?\\C:\\WINDOWS/W32F.TXT", "\\\\?\\C:\\W32F*.TXT", "\\\\?\\C:\\..", "\\\\?\\C:/W32F.TXT",
                                  "\\\\?\\UNC\\server\\\\share"};
  for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
    CHECK(w32f_path(invalid[i], W32_F_STAT) == 123);
  /* FindFirstFile's mask may be the last component of a verbatim name (Wine
   * 10.0 kernelbase FindFirstFileExW splits it off), and only there
   * (review rv-w32files finding 3). */
  put_path(USER, "\\\\?\\C:\\W32F*.TXT");
  struct ciuki_w32_file_args find = {.action = W32_F_FIRST, .path = USER, .buffer = USER2,
                                     .bytes = sizeof(struct ciuki_w32_file_info)};
  CHECK(!w32_file_call(client_thread, &find) && !find.error && find.result);
  close_handle(find.result);
  CHECK(w32f_path("\\\\?\\C:\\W*\\W32F.TXT", W32_F_FIRST) == 123);
  CHECK(w32f_path("C:\\WINDOWS\\..\\W32F.TXT", W32_F_STAT) == 0);
  /* The root, a trailing backslash, a long name; \\?\C: alone names the
   * volume, not a file. */
  CHECK(w32f_path("\\\\?\\C:\\WINDOWS\\", W32_F_STAT) == 0);
  CHECK(w32f_path("\\\\?\\C:", W32_F_STAT) == 2);
  char longname[300] = "\\\\?\\C:\\";
  size_t at = strlen(longname);
  for (unsigned i = 0; i < 240; i++) longname[at++] = (char)('a' + i % 26);
  memcpy(longname + at, ".txt", 5);
  a = w32f_open(longname, 0xc0000000u | W32F_RA, 0, 1, 0);
  CHECK(!a.error); close_handle(a.result);
  CHECK(!path_request(longname, W32_F_DELETE));
  /* GetFullPathName keeps the prefix; \\?\UNC\ is the UNC name. */
  CHECK(!w32f_fullpath("\\\\?\\C:\\W32F.TXT", full, sizeof(full)) && !strcmp(full, "\\\\?\\C:\\W32F.TXT"));
  CHECK(!w32f_fullpath("\\\\?\\UNC\\server\\share\\x", full, sizeof(full)) && !strcmp(full, "\\\\?\\UNC\\server\\share\\x"));
  CHECK(w32f_path("\\\\?\\UNC\\server\\share\\x", W32_F_STAT) == w32f_path("\\\\server\\share\\x", W32_F_STAT));
  /* \\?\ device names are the devices (\??\NUL), with their prefix. */
  a = w32f_open("\\\\?\\NUL", 0x40000000u | W32F_RA, 7, 3, 0);
  CHECK(!a.error && w32f_description(a.result)->node->kind == PX_NULL); close_handle(a.result);
  CHECK(!w32f_fullpath("\\\\?\\NUL", full, sizeof(full)) && !strcmp(full, "\\\\?\\NUL"));
  CHECK(w32f_open("\\\\?\\CONIN$", 0x80000000u | W32F_RA, 7, 3, 0).error == 6);
  CHECK(w32f_open("\\\\.\\conout$", 0x40000000u | W32F_RA, 7, 3, 0).error == 6);
  /* \\.\ names stay devices; //?/ is not the verbatim prefix. */
  a = w32f_open("\\\\.\\NUL", 0x40000000u | W32F_RA, 7, 3, 0);
  CHECK(!a.error); close_handle(a.result);
  CHECK(!w32f_fullpath("\\\\.\\NUL", full, sizeof(full)) && !strcmp(full, "\\\\.\\NUL"));
  CHECK(w32f_path("//?/C:/W32F.TXT", W32_F_STAT) == 2);
  CHECK(!path_request("C:\\W32F.TXT", W32_F_DELETE));
  puts("PASS fx-w32files item 4 \\\\?\\ names: verbatim (no trimming, no . or .., invalid NT names 123), long names, \\\\?\\UNC, GetFullPathName prefix, \\\\?\\ devices, \\\\.\\ kept");
}
/* Real ISO/Joliet provider and real FAT: distinguish CD refusal from media
 * write protection, without changing the native EROFS contract. */
static void readonly_media_errors(const char *image) {
  FILE *f = fopen(image, "rb"); CHECK(f);
  CHECK(!fseek(f, 0, SEEK_END)); long size = ftell(f); CHECK(size > 0);
  struct blkdev b = {.read=native_optical_read, .write=native_optical_write,
    .capacity=(uint64_t)size/2048, .sector_size=2048, .media_generation=1, .ctx=f};
  struct fs_ro_volume ro;
  CHECK(!fs_ro_mount(&ro, &iso9660_ops, &cache, &b, 0, b.capacity));
  CHECK(!vfs_attach_ro(&vfs, 4, &ro));
  for (unsigned disposition=1; disposition<=5; disposition++) {
    CHECK(open_request("E:\\DATA\\ODD.BIN", 0x40000000u, 7, disposition).error == 5);
    CHECK(open_request("E:\\new.txt", 0x40000000u, 7, disposition).error == 5);
    if (disposition != 3) CHECK(open_request("E:\\new.txt", 0x80000000u, 7, disposition).error == 5);
  }
  struct ciuki_w32_file_args a = open_request("E:\\DATA\\ODD.BIN", 0x10000u, 7, 3);
  CHECK(a.error == 5); /* DELETE access */
  /* fx-w32files item 1: every write class on the CD is refused (Microsoft
   * cdfs CdIllegalFcbAccess), an attribute-only handle opens; item 2: a
   * seek before the start of a CD file is ERROR_NEGATIVE_SEEK. */
  static const uint32_t cd_refused[] = {0x00000100u, 0x00000010u, 0x00040000u, 0x10000000u, 0x02000000u, 0x00000004u};
  for (unsigned i = 0; i < sizeof(cd_refused) / sizeof(cd_refused[0]); i++)
    CHECK(w32f_open("E:\\DATA\\ODD.BIN", cd_refused[i] | W32F_RA, 7, 3, 0).error == 5);
  a = w32f_open("E:\\DATA\\ODD.BIN", W32F_RA, 0, 3, 0);
  CHECK(!a.error && handle_info(a.result).size_low && w32f_io(W32_F_READ, a.result, 0, 1, 0) == 5);
  CHECK(w32f_set_write_time(a.result, 0x5021, 0) == 5);
  close_handle(a.result);
  a = w32f_open("E:\\DATA\\ODD.BIN", 0x80000000u | W32F_RA, 7, 3, 0);
  CHECK(!a.error);
  { int64_t at = 0; CHECK(!w32f_seek(a.result, 2, 0, &at) && at == 2);
    CHECK(w32f_seek(a.result, -3, 1, 0) == 131 && !w32f_seek(a.result, 0, 1, &at) && at == 2); }
  close_handle(a.result);
  optical_seen.count = 0;
  put_path(USER, "E:\\DATA\\ODD.BIN");
  a = (struct ciuki_w32_file_args){.action=W32_F_OPEN, .path=USER,
    .access=0x80000000u, .share=7, .disposition=3, .flags=0x04000000u};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 5); /* delete on close */
  for (unsigned disposition=3; disposition<=4; disposition++) {
    a = open_request("E:\\DATA\\ODD.BIN", 0x80000000u, 7, disposition);
    CHECK(a.error == (disposition == 4 ? 183u : 0u) && a.result);
    uint32_t h = a.result;
    optical_seen.count=0;
    a = (struct ciuki_w32_file_args){.action=W32_F_READ, .handle=h, .buffer=USER2, .bytes=11};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 11);
    CHECK(optical_seen.count==1 && optical_seen.handle==h && optical_seen.drive==4 && optical_seen.file);
    CHECK(optical_seen.action==W32_F_READ && !optical_seen.offset && optical_seen.bytes==11 && !optical_seen.error);
    uint8_t bytes[11]; CHECK(!ua_read(client->memory, bytes, USER2, sizeof(bytes)));
    for (unsigned i=0; i<sizeof(bytes); i++) CHECK(bytes[i] == (uint8_t)(i*17+3));
    a=(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.low=7};
    CHECK(!w32_file_call(client_thread,&a)&&!a.error&&a.low==7);
    CHECK(optical_seen.count==2&&optical_seen.action==W32_F_SEEK&&optical_seen.offset==7);
    a=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=USER2,.bytes=3};
    CHECK(!w32_file_call(client_thread,&a)&&!a.error&&a.result==3);
    CHECK(optical_seen.count==3&&optical_seen.action==W32_F_READ&&optical_seen.offset==7&&optical_seen.bytes==3);
    a=(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.flags=3};
    CHECK(!w32_file_call(client_thread,&a)&&a.error==87);
    CHECK(optical_seen.count==4&&optical_seen.action==W32_F_SEEK&&optical_seen.offset==10&&optical_seen.error==87);
    for (unsigned op=0; op<3; op++) {
      a = (struct ciuki_w32_file_args){.action=op==0 ? W32_F_WRITE : op==1 ? W32_F_TRUNCATE : W32_F_TIMES,
        .handle=h, .buffer=USER2, .bytes=1};
      CHECK(!w32_file_call(client_thread, &a) && a.error == 5);
    }
    close_handle(h);
  }
  CHECK(path_request("E:\\new", W32_F_MKDIR) == 5);
  CHECK(path_request("E:\\DATA", W32_F_RMDIR) == 5);
  CHECK(path_request("E:\\DATA\\ODD.BIN", W32_F_DELETE) == 5);
  CHECK(path_request("E:\\DATA\\ODD.BIN", W32_F_ATTR) == 5);
  CHECK(move_request("E:\\DATA\\ODD.BIN", "E:\\renamed") == 5);
  CHECK(move_request("E:\\DATA\\ODD.BIN", "C:\\fromcd") == 5);
  CHECK(move_request("C:\\SHORT.BIN", "E:\\fromfat") == 5);
  CHECK(file_open(client, "/mnt/e/new", O_CREAT|O_WRONLY, 0666) == -EROFS);
  CHECK(!vfs_detach(&vfs, 4)); CHECK(!optical_writes); fclose(f);
  puts("PASS fx-cxcderr ISO/Joliet: CD mutations 5, read/open-always preserved, native EROFS, zero writes");
}
static void fat_write_protection_errors(void) {
  struct ciuki_w32_file_args a = open_request("D:\\protected.txt", 0xc0000000u, 7, 2);
  CHECK(!a.error && a.result); uint32_t h = a.result;
  CHECK(!path_request("D:\\protected-dir", W32_F_MKDIR));
  CHECK(!cache_barrier(&cache, &disk[1].dev));
  unsigned writes = disk[1].writes;
  volumes[1].readonly = true;
  uint32_t reasons = volumes[1].ro_reasons;
  volumes[1].ro_reasons = (reasons & ~FAT_RO_WRITE_PROTECTED) | FAT_RO_REQUEST;
  CHECK(open_request("D:\\new.txt", 0x40000000u, 7, 1).error == 5);
  volumes[1].ro_reasons = reasons | FAT_RO_WRITE_PROTECTED;
  CHECK(open_request("D:\\new.txt", 0x40000000u, 7, 1).error == 19);
  CHECK(open_request("D:\\protected.txt", 0x40000000u, 7, 3).error == 19);
  /* fx-w32files item 1: the attribute writes are write classes too
   * (ERROR_WRITE_PROTECT); an attribute-only handle still opens. */
  CHECK(w32f_open("D:\\protected.txt", 0x00000100u | W32F_RA, 7, 3, 0).error == 19);
  CHECK(w32f_open("D:\\protected.txt", 0x02000000u | W32F_RA, 7, 3, 0).error == 19);
  { struct ciuki_w32_file_args ra = w32f_open("D:\\protected.txt", W32F_RA, 7, 3, 0);
    CHECK(!ra.error); close_handle(ra.result); }
  CHECK(path_request("D:\\new-dir", W32_F_MKDIR) == 19);
  CHECK(path_request("D:\\protected-dir", W32_F_RMDIR) == 19);
  CHECK(path_request("D:\\protected.txt", W32_F_DELETE) == 19);
  CHECK(path_request("D:\\protected.txt", W32_F_ATTR) == 19);
  CHECK(move_request("D:\\protected.txt", "D:\\renamed.txt") == 19);
  CHECK(!ua_write(client->memory, USER2, &(struct ciuki_w32_file_info){0}, sizeof(struct ciuki_w32_file_info)));
  for (unsigned op=0; op<3; op++) {
    a = (struct ciuki_w32_file_args){.action=op==0 ? W32_F_WRITE : op==1 ? W32_F_TRUNCATE : W32_F_TIMES,
      .handle=h, .buffer=USER2, .bytes=op==2 ? sizeof(struct ciuki_w32_file_info) : 1, .flags=1};
    CHECK(!w32_file_call(client_thread, &a) && a.error == 19);
  }
  a = open_request("D:\\protected.txt", 0x80000000u, 7, 3);
  CHECK(!a.error && a.result); close_handle(a.result);
  a = open_request("D:\\protected.txt", 0x80000000u, 7, 4);
  CHECK(a.error == 183 && a.result); close_handle(a.result);
  CHECK(disk[1].writes == writes);
  volumes[1].readonly = false; volumes[1].ro_reasons = reasons;
  close_handle(h);
  CHECK(!path_request("D:\\protected.txt", W32_F_DELETE));
  CHECK(!path_request("D:\\protected-dir", W32_F_RMDIR));
  puts("PASS fx-cxcderr FAT write protection: path and existing-handle mutations 19, reads preserved, zero writes");
}
static void comm_transport(void) {
  char path[CIUKI_PATH_MAX],full[FS_PATH_BYTES];
  CHECK(!w32_native_path(client,"COM1:",path,full) && !strcmp(path,"/dev/com1"));
  CHECK(!w32_native_path(client,"\\\\.\\COM8",path,full) && !strcmp(path,"/dev/com8"));
  struct ciuki_w32_file_args opened=open_request("C:\\comm-wire.tmp",0xc0000000u,7,2);
  CHECK(!opened.error);uint32_t h=opened.result;
  struct ciuki_w32_file_args a={.action=W32_F_COMM,.handle=h,.flags=5};
  CHECK(!w32_file_call(client_thread,&a) && a.error==6); /* ordinary files are not COM handles */
  struct file_description *d=handles[h/4]->u.file.description;
  unsigned kind=d->node->kind;d->node->kind=PX_COM;d->com_generation=7;
  struct ciuki_com_line line={.version=1,.size=sizeof(line)};
  CHECK(!ua_write(client->memory,USER,&line,sizeof(line)));
  a=(struct ciuki_w32_file_args){.action=W32_F_COMM,.handle=h,.flags=COM_GET_LINE,.buffer=USER,.bytes=sizeof(line)};
  CHECK(!w32_file_call(client_thread,&a) && !a.error);
  CHECK(!ua_read(client->memory,&line,USER,sizeof(line)) && line.baud==38400 && comm_calls==1);
  a.bytes--;a.error=0;CHECK(!w32_file_call(client_thread,&a) && a.error==87 && comm_calls==1);
  uint32_t mask=0x19;CHECK(!ua_write(client->memory,USER,&mask,4));
  a=(struct ciuki_w32_file_args){.action=W32_F_COMM,.handle=h,.flags=4,.buffer=USER,.bytes=4};
  CHECK(!w32_file_call(client_thread,&a) && !a.error);
  mask=0;CHECK(!ua_write(client->memory,USER,&mask,4));a.flags=3;
  CHECK(!w32_file_call(client_thread,&a) && !a.error);
  CHECK(!ua_read(client->memory,&mask,USER,4) && mask==0x19 && comm_mask_seen==0x19);
  struct ciuki_com_purge purge={1,sizeof(purge),CIUKI_COM_PURGE_RXCLEAR,0};
  CHECK(!ua_write(client->memory,USER,&purge,sizeof(purge)));
  a=(struct ciuki_w32_file_args){.action=W32_F_COMM,.handle=h,.flags=COM_PURGE,.buffer=USER,.bytes=sizeof(purge)};
  CHECK(!w32_file_call(client_thread,&a) && !a.error && comm_purge_seen==CIUKI_COM_PURGE_RXCLEAR);
  struct ciuki_com_event ev={1,sizeof(ev),0,0,CIUKI_COM_WAIT_FOREVER,0};
  CHECK(!ua_write(client->memory,USER,&ev,sizeof(ev)));
  a=(struct ciuki_w32_file_args){.action=W32_F_COMM,.handle=h,.flags=COM_WAIT_EVENT,.buffer=USER,.bytes=sizeof(ev)};
  CHECK(!w32_file_call(client_thread,&a) && !a.error);
  CHECK(!ua_read(client->memory,&ev,USER,sizeof(ev)) && ev.events==(CIUKI_COM_EV_RXCHAR|CIUKI_COM_EV_CTS));
  ev.timeout_ms=0;CHECK(!ua_write(client->memory,USER,&ev,sizeof(ev)));
  a.error=0;CHECK(!w32_file_call(client_thread,&a) && a.error==33);   /* nothing recorded: polled */
  a.bytes--;a.error=0;CHECK(!w32_file_call(client_thread,&a) && a.error==87);
  d->node->kind=kind;d->com_generation=0;close_handle(h);
  CHECK(!path_request("C:\\comm-wire.tmp",W32_F_DELETE));
  puts("PASS fx-hlutils COM namespace, retained handles, copied native records, size validation and masks");
  puts("PASS fx-gap61 w32r2 SetCommMask driver mask, PurgeComm and the blocking WaitCommEvent record");
}
static struct ciuki_w32_file_info handle_info(uint32_t h) {
  struct ciuki_w32_file_args a = {.action = W32_F_STAT, .handle = h,
      .buffer = USER2, .bytes = sizeof(struct ciuki_w32_file_info)};
  struct ciuki_w32_file_info info;
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  CHECK(!ua_read(client->memory, &info, USER2, sizeof(info)));
  return info;
}
/* fx-cxrevcd: old provider nodes must never borrow a replacement CD's
 * identity, even when the mount object and directory offsets are reused. */
static void cd_identity(void) {
  FILE *disc=fopen("build/host/optical/fixture-0.iso","rb"); CHECK(disc);
  CHECK(!fseek(disc,0,SEEK_END)); long bytes=ftell(disc); CHECK(bytes>0);
  struct blkdev dev={.read=native_optical_read,.write=native_optical_write,
      .capacity=(uint64_t)bytes/2048,.sector_size=2048,.media_generation=1,.ctx=disc};
  struct fs_ro_volume ro;
  CHECK(!fs_ro_mount(&ro,&iso9660_ops,&cache,&dev,0,dev.capacity));
  CHECK(!vfs_attach_ro(&vfs,4,&ro));
  struct ciuki_w32_disk_info volume;
  CHECK(!disk_request("E:\\",&volume) && volume.type==5 && volume.filesystem_flags==0x80004u);
  struct ciuki_w32_file_args a=open_request("E:\\DATA\\ODD.BIN",0x80000000u,7,3); CHECK(!a.error);
  uint32_t old=a.result;
  struct ciuki_w32_file_info first=handle_info(old);
  CHECK(first.file_id && first.volume_serial==volume.serial);
  ro.volume_serial=0; ro.volume_serial_valid=true;
  CHECK(!disk_request("E:\\",&volume) && !volume.serial && ro.volume_identity);
  CHECK(!handle_info(old).volume_serial);
  /* The mounted hierarchy supplies flags, independently of drive type. */
  ro.filesystem_flags=0x80000u;
  CHECK(!disk_request("E:\\",&volume) && volume.type==5 && volume.filesystem_flags==0x80000u);
  for(unsigned phase=0;phase<3;phase++) {
    if(!phase) dev.media_generation++; /* surprise removal, still attached */
    else if(phase==1) {
      CHECK(!fs_ro_mount(&ro,&iso9660_ops,&cache,&dev,0,dev.capacity));
      CHECK(!vfs_attach_ro(&vfs,4,&ro));
      ro.volume_serial=0x87654321; ro.volume_serial_valid=true;
      a=open_request("E:\\DATA\\ODD.BIN",0x80000000u,7,3); CHECK(!a.error);
      struct ciuki_w32_file_info fresh=handle_info(a.result);
      CHECK(fresh.file_id==first.file_id && fresh.volume_serial==0x87654321);
      close_handle(a.result);
    } else {
      /* Test binding independently of the generation guard. */
      struct px_node *node=handles[old/4]->u.file.description->node;
      bool linked=node->linked; node->linked=true;
      node->generation=vfs.generation[4];
      struct fs_ro_volume replacement=ro;
      vfs_lock(&vfs,0); vfs.ro_volumes[4]=&replacement; vfs_unlock(&vfs);
      a=(struct ciuki_w32_file_args){.action=W32_F_STAT,.handle=old,.buffer=USER2,.bytes=sizeof(first)};
      CHECK(!w32_file_call(client_thread,&a) && a.error==1117);
      vfs_lock(&vfs,0); vfs.ro_volumes[4]=&ro; vfs_unlock(&vfs);
      node->linked=linked;
      break;
    }
    struct ciuki_w32_file_info sentinel; memset(&sentinel,0x5a,sizeof(sentinel));
    CHECK(!ua_write(client->memory,USER2,&sentinel,sizeof(sentinel)));
    a=(struct ciuki_w32_file_args){.action=W32_F_STAT,.handle=old,.buffer=USER2,.bytes=sizeof(first)};
    CHECK(!w32_file_call(client_thread,&a) && a.error==1117);
    struct ciuki_w32_file_info after; CHECK(!ua_read(client->memory,&after,USER2,sizeof(after)));
    CHECK(!memcmp(&after,&sentinel,sizeof(after)));
  }
  close_handle(old); CHECK(!vfs_detach(&vfs,4)); fclose(disc);
  puts("PASS fx-cxrevcd CD identity: mounted Unicode flags, valid zero serial, stale generation and binding refused without copying identity");
}
/* fx-q3resp: large sequential ReadFile through the production Win32 relay,
 * POSIX description, FAT and adaptive shared cache. Transport costs use the
 * T23 alpha trial's worst 106 ms command, without a guest or real sleep. */
static unsigned sequential_commands, sequential_model_ms;
static bool sequential_probe;
static int (*sequential_disk_read)(struct blkdev *,uint64_t,uint32_t,void *);
static int sequential_read_probe(struct blkdev *dev,uint64_t lba,uint32_t n,void *buf) {
  if (sequential_probe) {
    CHECK(!vfs.active && !(vfs.reserved&vfs_drive_mask(2)));
    CHECK(n<=BLKDEV_READ_SECTORS);
    sequential_commands++;sequential_model_ms+=T23A_SERVICE_MS;
  }
  return sequential_disk_read(dev,lba,n,buf);
}
static void sequential_win32_reads(void) {
  enum { block=65536, bytes=2*1024*1024 };
  static uint8_t data[block], result[block];
  for(unsigned i=0;i<block;i++)data[i]=(uint8_t)(i*37u+(i>>9));
  int fd=file_open(client,"/WINDOWS/SEQUENTIAL.BIN",O_CREAT|O_RDWR,0666);CHECK(fd>=0);
  for(unsigned i=0;i<bytes/block;i++) CHECK(io(fd,data,block,true,false,0)==block);
  CHECK(!file_close(client,fd) && !cache_barrier(&cache,&disk[0].dev));
  CHECK(!cache_adaptive_enable(&cache,28672));
  struct ciuki_w32_file_args a=open_request("C:\\WINDOWS\\SEQUENTIAL.BIN",0x80000000u,7,3);
  CHECK(!a.error);uint32_t h=a.result;
  struct file_description *d=handles[h/4]->u.file.description;
  struct ciuki_mmap_args map={.size=sizeof(map),.length=2*block,.prot=PROT_READ|PROT_WRITE,.flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
  uint32_t user=(uint32_t)ua_mmap(client->memory,&map);CHECK((int32_t)user>0);
  cache_invalidate(&cache,&disk[0].dev,false);
  sequential_disk_read=disk[0].dev.read;disk[0].dev.read=sequential_read_probe;sequential_probe=true;
  probe_win32_allocs=true;
  uint64_t useful=cache.prefetch_useful, prefetch=cache.prefetch_commands;
  for(unsigned pos=0;pos<bytes;pos+=block) {
    a=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=block};
    CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result==block);
    CHECK(!d->win32_relay_active && !ua_read(client->memory,result,user,block));
    CHECK(!memcmp(data,result,block) && d->position==pos+block);
    while(cache_prefetch_tick(&cache)) {}
  }
  CHECK(d->lock_description.stream.cache==&cache);
  CHECK(cache.prefetch_useful>useful && cache.prefetch_commands>prefetch);
  CHECK(d->lock_description.stream.window_bytes<=CACHE_PREFETCH_MAX && sequential_commands);
  a=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=block};
  CHECK(!w32_file_call(client_thread,&a) && !a.error && !a.result);
  /* Seek cancels old speculation; a two-chunk ReadFile still completes its
   * full requested count and leaves one shared synchronous position. */
  a=(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h};
  CHECK(!w32_file_call(client_thread,&a) && !a.error);
  a=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=2*block};
  CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result==2*block && d->position==2*block);
  /* A 4-byte seek/read into the resident working set must make no device
   * call, barrier or timed wait. Charge the real hash probes at 1 us and
   * copies at 1 us/sector, matching the bounded cache-work qualification. */
  unsigned reads=disk[0].read_calls,flushes=disk[0].flush_calls;
  uint64_t probes=cache.lookup_probes;
  a=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=4,.flags=0x10000u};
  CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result==4);
  uint64_t model_us=cache.lookup_probes-probes+1;
  CHECK(disk[0].read_calls==reads && disk[0].flush_calls==flushes && !observed_read_wait);
  CHECK(observed_read_hits && model_us<1000);
  printf("PASS fx-q3shortcut warm Win32 read bytes=4 model_us=%llu cache_hits=%u device_reads=0 barriers=0 waits=0\n",(unsigned long long)model_us,observed_read_hits);
  uint64_t hits=cache.prefetch_useful-useful, commands=cache.prefetch_commands-prefetch;
  close_handle(h);CHECK(!cache.streams);probe_win32_allocs=false;CHECK(relay_buffer_max==block);sequential_probe=false;disk[0].dev.read=sequential_disk_read;
  CHECK(!ua_munmap(client->memory,user,2*block));
  printf("PASS fx-q3resp sequential Win32 bytes=%u block=%u data_io_drive_holds=0 commands=%u modeled_io_ms=%u service_ms=%u prefetch_commands=%llu useful_bytes=%llu final_close_streams=0 relay_buffer_max=%u\n",
      bytes,block,sequential_commands,sequential_model_ms,T23A_SERVICE_MS,(unsigned long long)commands,(unsigned long long)hits,relay_buffer_max);
}
static void amendment_file_identity(void) {
  const char *long_name = "C:\\WINDOWS\\Identity File.wav";
  struct ciuki_w32_file_args a = open_request(long_name, 0xc0000000u, 7, 1);
  CHECK(!a.error);
  uint32_t h = a.result;
  struct ciuki_w32_file_info first = handle_info(h);
  CHECK(first.volume_serial == 0x00c1a001 && first.file_id);
  struct vfs_file_identity *identity = handles[h/4]->u.file.description->identity;
  uint64_t cache_serial = identity->serial;
  CHECK(first.volume_serial == volumes[0].volume_serial &&
        first.file_id == (((uint64_t)identity->parent << 32) | identity->index) + 1);
  char short_name[128];
  CHECK(first.alias[0] && strcmp(first.name, first.alias));
  snprintf(short_name, sizeof(short_name), "C:\\WINDOWS\\%s", first.alias);
  a = open_request(short_name, 0x80000000u, 7, 3);
  CHECK(!a.error);
  uint32_t alias = a.result;
  struct ciuki_w32_file_info second = handle_info(alias);
  CHECK(second.volume_serial == first.volume_serial && second.file_id == first.file_id);
  a = open_request("C:\\WINDOWS\\Identity File 2.wav", 0xc0000000u, 7, 1);
  CHECK(!a.error);
  uint32_t distinct = a.result;
  second = handle_info(distinct);
  CHECK(second.volume_serial == first.volume_serial && second.file_id &&
        second.file_id != first.file_id);
  close_handle(distinct);
  /* Reopen while the alias retains the identity, then after final close. */
  close_handle(h);
  a = open_request(long_name, 0x80000000u, 7, 3);
  CHECK(!a.error);
  h = a.result;
  second = handle_info(h);
  CHECK(second.file_id == first.file_id && second.volume_serial == first.volume_serial);
  close_handle(alias);
  close_handle(h);
  /* Force the unreferenced cache slot to serve an unrelated file before A
   * reopens: exporting its cache serial fails this regression. */
  a = open_request("C:\\WINDOWS\\Identity Churn.wav", 0xc0000000u, 7, 1);
  CHECK(!a.error);
  close_handle(a.result);
  for (unsigned order = 0; order < 2; order++) {
    a = open_request(order ? long_name : short_name, 0x80000000u, 7, 3);
    CHECK(!a.error);
    second = handle_info(a.result);
    CHECK(second.file_id == first.file_id && second.volume_serial == first.volume_serial);
    CHECK(handles[a.result/4]->u.file.description->identity->serial != cache_serial);
    close_handle(a.result);
  }
  CHECK(!path_request("C:\\WINDOWS\\IDMOVE", W32_F_MKDIR));
  a = open_request(long_name, 0x80000000u, 7, 3);
  CHECK(!a.error);
  h = a.result;
  put_path(USER, long_name);
  put_path(USER+512, "C:\\WINDOWS\\IDMOVE\\Renamed.wav");
  a = (struct ciuki_w32_file_args){.action=W32_F_MOVE, .path=USER, .path2=USER+512};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  second = handle_info(h);
  CHECK(second.volume_serial == first.volume_serial && second.file_id &&
        second.file_id != first.file_id);
  first = second;
  a = open_request("C:\\WINDOWS\\IDMOVE\\Renamed.wav", 0x80000000u, 7, 3);
  CHECK(!a.error);
  second = handle_info(a.result);
  CHECK(second.file_id == first.file_id);
  close_handle(a.result);
  /* A retained handle cannot export an identity from an earlier medium, a
   * quarantined device or an explicit raw-change expiry. */
  identity = handles[h/4]->u.file.description->identity;
  identity->volume->dev->media_generation++;
  second = handle_info(h);
  CHECK(!second.volume_serial && !second.file_id);
  identity->volume->dev->media_generation--;
  identity->volume->dev->quarantined = true;
  second = handle_info(h);
  CHECK(!second.volume_serial && !second.file_id);
  identity->volume->dev->quarantined = false;
  second = handle_info(h);
  CHECK(second.file_id == first.file_id && second.volume_serial == first.volume_serial);
  vfs_lock(&vfs, vfs_drive_mask(2));
  vfs_identity_expire(&vfs, identity->volume);
  vfs_unlock(&vfs);
  CHECK(!identity->valid);
  second = handle_info(h);
  CHECK(!second.volume_serial && !second.file_id);
  close_handle(h);
  a = open_request("C:\\dev\\null", 0x80000000u, 7, 3);
  CHECK(!a.error);
  second = handle_info(a.result);
  CHECK(!second.volume_serial && !second.file_id);
  close_handle(a.result);
  puts("PASS file-info identity: FAT volume serial, long/short alias, distinct files, cache churn, rename, expiry, device zero");
}
static void amendment_files(void) {
  struct ciuki_w32_file_args a=open_request("C:\\WINDOWS\\locks.bin",0xc0000000u,7,1);
  CHECK(!a.error);uint32_t h=a.result;
  a=open_request("C:\\WINDOWS\\locks.bin",0xc0000000u,7,3);
  CHECK(!a.error);uint32_t second=a.result;
  CHECK(handles[h/4]->u.file.description->identity);
  CHECK(handles[h/4]->u.file.description->identity==handles[second/4]->u.file.description->identity);
  CHECK(!lock_request(h,W32_F_LOCK,0,4,3));
  CHECK(lock_request(second,W32_F_LOCK,0,4,3)==33);
  CHECK(lock_request(second,W32_F_UNLOCK,0,4,0)==33);
  int fd=file_open(client,"/WINDOWS/locks.bin",O_RDWR,0);CHECK(fd>=0);
  char byte='X';CHECK(io(fd,&byte,1,false,true,0)==-EACCES);
  struct vfs_table table;CHECK(!vfs_table_init(&vfs,&table,2));
  for (unsigned type=0;type<VFS_OWNER_TYPES;type++) {
    CHECK(!vfs_table_set_owner(&table,type,client->pid));
    int old=vfs_open(&table,"C:/WINDOWS/locks.bin",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0);CHECK(old>=0);
    size_t got=99;CHECK(vfs_read(&table,old,&byte,1,&got)==-VFS_ELOCK&&!got);
    CHECK(vfs_lock_range(&table,old,0,1,false)==-VFS_ELOCK);
    CHECK(!vfs_close(&table,old));
  }
  CHECK(!lock_request(h,W32_F_UNLOCK,0,4,0));
  CHECK(!lock_request(h,W32_F_LOCK,0,4,1)); /* shared */
  CHECK(!lock_request(second,W32_F_LOCK,0,4,1));
  CHECK(io(fd,&byte,1,true,true,0)==-EACCES);
  size_t mapped=0;vfs_lock(&vfs,0);
  CHECK(!file_section_io_locked(file_fd(client,fd),&byte,1,true,true,0,&mapped)&&mapped==1);
  vfs_unlock(&vfs);
  CHECK(io(fd,&byte,1,false,true,0)==1); /* shared reads admitted */
  CHECK(!lock_request(second,W32_F_UNLOCK,0,4,0));
  CHECK(!lock_request(h,W32_F_UNLOCK,0,4,0));
  CHECK(!lock_request(h,W32_F_LOCK,UINT64_C(0x100000010),UINT64_C(0x100000000),3));
  CHECK(lock_request(second,W32_F_LOCK,UINT64_C(0x100000011),1,3)==33);
  close_handle(h); /* final close releases all this description's claims */
  CHECK(!lock_request(second,W32_F_LOCK,UINT64_C(0x100000011),1,3));
  close_handle(second);CHECK(!file_close(client,fd));vfs_table_destroy(&table);
  a=open_request("C:\\WINDOWS\\locks.bin",0x80000000u,3,3);CHECK(!a.error);h=a.result;
  CHECK(path_request("C:\\WINDOWS\\locks.bin",W32_F_DELETE)==32);close_handle(h);
  a=open_request("C:\\WINDOWS\\locks.bin",0x80000000u,7,3);CHECK(!a.error);h=a.result;
  CHECK(!path_request("C:\\WINDOWS\\locks.bin",W32_F_DELETE));
  a=open_request("C:\\WINDOWS\\locks.bin",0x80000000u,7,3);CHECK(a.error==5);
  close_handle(h);CHECK(open_request("C:\\WINDOWS\\locks.bin",0,7,3).error==2);
  put_path(USER,"C:\\WINDOWS\\delete.bin");
  a=(struct ciuki_w32_file_args){.action=W32_F_OPEN,.path=USER,.access=0xc0000000u,.share=7,.disposition=1,.flags=0x04000000};
  CHECK(!w32_file_call(client_thread,&a)&&!a.error);h=a.result;
  a=open_request("C:\\WINDOWS\\delete.bin",0x80000000u,7,3);CHECK(!a.error);second=a.result;
  close_handle(h);CHECK(open_request("C:\\WINDOWS\\delete.bin",0,7,3).error==5);
  close_handle(second);CHECK(open_request("C:\\WINDOWS\\delete.bin",0,7,3).error==2);
  CHECK(!make_dir("/System"));
  a=open_request("C:\\WINDOWS\\protect.bin",0xc0000000u,7,1);CHECK(!a.error);h=a.result;
  vfs_lock(&vfs,0);CHECK(!px_rename_locked(space,client->cwd,"/WINDOWS/protect.bin","/System/protect.bin"));vfs_unlock(&vfs);
  a=(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=USER2,.bytes=1};
  CHECK(!w32_file_call(client_thread,&a)&&a.error==5&&!a.result);
  a=(struct ciuki_w32_file_args){.action=W32_F_TRUNCATE,.handle=h};CHECK(!w32_file_call(client_thread,&a)&&a.error==5);
  close_handle(h);
  puts("PASS amendment common owner locks shared high ranges delete sharing pending-close protected-handle rename");
}

/* fx-gap61 w32r3: FindFirstChangeNotification service (W32_F_WATCH). One
 * waitable change object per watch; the production VFS hook signals it for a
 * Win32, a native (POSIX) and a legacy (DOS) mutation alike. */
static uint32_t watch_request(const char *path,uint32_t filter,bool subtree,uint32_t *h) {
  put_path(USER,path);
  struct ciuki_w32_file_args a={.action=W32_F_WATCH,.path=USER,.flags=filter,.low=subtree};
  CHECK(!w32_file_call(client_thread,&a));
  if (!a.error) *h=a.result;
  return a.error;
}
static uint32_t watch_next(uint32_t h) {
  struct ciuki_w32_file_args a={.action=W32_F_WATCH_NEXT,.handle=h};
  CHECK(!w32_file_call(client_thread,&a));return a.error;
}
static bool watch_signalled(uint32_t h) { return handles[h/4]->signalled; }
static unsigned vfs_watch_count(void) {
  unsigned n=0;for(unsigned i=0;i<VFS_WATCHES;i++) n+=vfs.watches[i]!=0;return n;
}
static void change_notification(void) {
  const uint32_t names=VFS_NOTIFY_FILE_NAME|VFS_NOTIFY_DIR_NAME;
  uint32_t h=0,sub,attr,size;
  CHECK(!path_request("C:\\WINDOWS\\watchdir",W32_F_MKDIR));
  CHECK(!path_request("C:\\WINDOWS\\watchdir\\inner",W32_F_MKDIR));
  /* Errors: Windows 98 FindFirstChangeNotification needs an existing listable directory. */
  CHECK(watch_request("C:\\WINDOWS\\absent",names,false,&h)==3);
  struct ciuki_w32_file_args f=open_request("C:\\WINDOWS\\watchdir\\plain.txt",0xc0000000u,7,1);CHECK(!f.error);
  uint32_t plain=f.result;
  CHECK(watch_request("C:\\WINDOWS\\watchdir\\plain.txt",names,false,&h)==267);
  CHECK(watch_request("C:\\WINDOWS\\watchdir",0,false,&h)==87);
  CHECK(watch_request("C:\\WINDOWS\\watchdir",0x200,false,&h)==87);
  CHECK(watch_next(plain)==6);                      /* not a change handle */
  CHECK(vfs_watch_count()==0);
  close_handle(plain);
  CHECK(!path_request("C:\\WINDOWS\\watchdir\\plain.txt",W32_F_DELETE));

  CHECK(!watch_request("C:\\WINDOWS\\watchdir",names,true,&h)&&h);
  CHECK(handles[h/4]->type==W32_OBJ_CHANGE&&!watch_signalled(h)&&vfs_watch_count()==1);
  /* Win32 create. */
  f=open_request("C:\\WINDOWS\\watchdir\\a.txt",0xc0000000u,7,1);CHECK(!f.error);
  CHECK(watch_signalled(h));uint32_t a_handle=f.result;
  CHECK(!watch_next(h)&&!watch_signalled(h));       /* FindNextChangeNotification re-arms */
  /* A write changes size and time, not names: no signal for this filter. */
  struct ciuki_w32_file_args w={.action=W32_F_WRITE,.handle=a_handle,.buffer=USER2,.bytes=1};
  CHECK(!w32_file_call(client_thread,&w)&&!w.error&&!watch_signalled(h));
  close_handle(a_handle);CHECK(!watch_signalled(h));
  /* Native (POSIX) create reaches the same hook. */
  int fd=file_open(client,"/WINDOWS/watchdir/native.txt",O_CREAT|O_RDWR,0666);CHECK(fd>=0&&watch_signalled(h));
  CHECK(!file_close(client,fd));CHECK(!watch_next(h));
  /* Native rename, then native unlink. */
  CHECK(!rename_path("/WINDOWS/watchdir/native.txt","/WINDOWS/watchdir/native2.txt")&&watch_signalled(h));CHECK(!watch_next(h));
  vfs_lock(&vfs,0);CHECK(!px_remove_locked(space,client->cwd,"/WINDOWS/watchdir/native2.txt",false));vfs_unlock(&vfs);
  CHECK(watch_signalled(h));CHECK(!watch_next(h));
  /* Legacy (DOS) table create and delete. */
  struct vfs_table table;CHECK(!vfs_table_init(&vfs,&table,2));
  int dos=vfs_open(&table,"C:/WINDOWS/watchdir/dos.txt",VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0);
  CHECK(dos>=0&&watch_signalled(h));CHECK(!vfs_close(&table,dos));CHECK(!watch_next(h));
  CHECK(!vfs_delete(&table,"C:/WINDOWS/watchdir/dos.txt")&&watch_signalled(h));CHECK(!watch_next(h));
  vfs_table_destroy(&table);
  /* Subtree: a file in a directory below; a directory made below joins the tree. */
  f=open_request("C:\\WINDOWS\\watchdir\\inner\\deep.txt",0xc0000000u,7,1);CHECK(!f.error&&watch_signalled(h));
  close_handle(f.result);CHECK(!watch_next(h));
  CHECK(!path_request("C:\\WINDOWS\\watchdir\\inner\\newdir",W32_F_MKDIR)&&watch_signalled(h));CHECK(!watch_next(h));
  f=open_request("C:\\WINDOWS\\watchdir\\inner\\newdir\\x.txt",0xc0000000u,7,1);CHECK(!f.error&&watch_signalled(h));
  close_handle(f.result);CHECK(!watch_next(h));
  /* Outside the watched tree: no signal. */
  f=open_request("C:\\WINDOWS\\outside.txt",0xc0000000u,7,1);CHECK(!f.error&&!watch_signalled(h));close_handle(f.result);
  CHECK(!path_request("C:\\WINDOWS\\outside.txt",W32_F_DELETE)&&!watch_signalled(h));
  /* Other classes: attributes and size/last write through their own filters; a flat watch skips the subtree. */
  CHECK(!watch_request("C:\\WINDOWS\\watchdir",VFS_NOTIFY_ATTRIBUTES,false,&attr));
  CHECK(!watch_request("C:\\WINDOWS\\watchdir",VFS_NOTIFY_SIZE|VFS_NOTIFY_LAST_WRITE,false,&size));
  CHECK(!watch_request("C:\\WINDOWS\\watchdir",names,false,&sub));
  CHECK(vfs_watch_count()==4);
  f=open_request("C:\\WINDOWS\\watchdir\\b.txt",0xc0000000u,7,1);CHECK(!f.error);uint32_t b=f.result;
  CHECK(!watch_signalled(attr)&&!watch_signalled(size)&&watch_signalled(sub)&&watch_signalled(h));
  CHECK(!watch_next(sub));CHECK(!watch_next(h));
  w=(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=b,.buffer=USER2,.bytes=1};
  CHECK(!w32_file_call(client_thread,&w)&&!w.error&&watch_signalled(size)&&!watch_signalled(attr)&&!watch_signalled(sub));
  close_handle(b);
  put_path(USER,"C:\\WINDOWS\\watchdir\\b.txt");
  struct ciuki_w32_file_args at={.action=W32_F_ATTR,.path=USER,.flags=1};
  CHECK(!w32_file_call(client_thread,&at)&&!at.error&&watch_signalled(attr));
  CHECK(!watch_next(attr));
  f=open_request("C:\\WINDOWS\\watchdir\\inner\\sub.txt",0xc0000000u,7,1);CHECK(!f.error);close_handle(f.result);
  CHECK(!watch_signalled(sub)&&watch_signalled(h));  /* the flat watch does not see below; the subtree one does */
  CHECK(!watch_next(h));
  /* A watched handle works with the wait path's readiness test (object_ready reads `signalled`). */
  CHECK(!path_request("C:\\WINDOWS\\watchdir\\inner\\sub.txt",W32_F_DELETE)&&watch_signalled(h));
  /* Closing the handle ends the watch; the per-process bound is VFS_WATCH_OWNER. */
  close_handle(attr);close_handle(size);close_handle(sub);CHECK(vfs_watch_count()==1);
  uint32_t many[VFS_WATCH_OWNER+1];unsigned made=1;many[0]=h;
  for(;made<VFS_WATCH_OWNER;made++) CHECK(!watch_request("C:\\WINDOWS\\watchdir",names,false,&many[made]));
  uint32_t extra=0;CHECK(watch_request("C:\\WINDOWS\\watchdir",names,false,&extra)==8&&!extra);
  close_handle(many[1]);CHECK(!watch_request("C:\\WINDOWS\\watchdir",names,false,&many[1]));
  for(unsigned i=0;i<made;i++) close_handle(many[i]);
  CHECK(vfs_watch_count()==0);
  puts("PASS fx-gap61 change notification: Win32, native and DOS mutations signal; filters, subtree, re-arm, bounds, close");
}
/* fx-areafix2 item 10: the exact sequence of W32CORE.EXE's w32.change_notify
 * (tests/host/win32/fixtures/w32core_probe.c) on the production service: a
 * fresh directory under the temporary folder, stale names removed, a names
 * watch that is quiet at first, CREATE_NEW signals it and it stays signalled
 * until re-armed, a delete signals again, a second create signals once more. */
static void probe_change_notification(void) {
  const uint32_t names=VFS_NOTIFY_FILE_NAME|VFS_NOTIFY_DIR_NAME;
  uint32_t e=path_request("C:\\WINDOWS\\TEMP",W32_F_MKDIR);CHECK(!e||e==183);
  e=path_request("C:\\WINDOWS\\TEMP\\W32CN.TMP",W32_F_MKDIR);CHECK(!e||e==183);
  path_request("C:\\WINDOWS\\TEMP\\W32CN.TMP\\A.TMP",W32_F_DELETE);
  path_request("C:\\WINDOWS\\TEMP\\W32CN.TMP\\B.TMP",W32_F_DELETE);
  uint32_t h=0;
  CHECK(!watch_request("C:\\WINDOWS\\TEMP\\W32CN.TMP",names,false,&h)&&h);
  CHECK(!watch_signalled(h));                                          /* step 4 */
  struct ciuki_w32_file_args f=open_request("C:\\WINDOWS\\TEMP\\W32CN.TMP\\A.TMP",0x40000000u,0,1);
  CHECK(!f.error&&f.result);close_handle(f.result);                    /* step 5 */
  CHECK(watch_signalled(h));                                           /* steps 6, 7 */
  CHECK(!watch_next(h)&&!watch_signalled(h));                          /* step 8 */
  CHECK(!path_request("C:\\WINDOWS\\TEMP\\W32CN.TMP\\A.TMP",W32_F_DELETE)&&watch_signalled(h));   /* step 9 */
  CHECK(!watch_next(h));                                               /* step 10 */
  f=open_request("C:\\WINDOWS\\TEMP\\W32CN.TMP\\B.TMP",0x40000000u,0,1);
  CHECK(!f.error&&f.result);close_handle(f.result);CHECK(watch_signalled(h));   /* steps 11, 12 */
  CHECK(!watch_next(h));                                               /* step 13 */
  close_handle(h);
  CHECK(!path_request("C:\\WINDOWS\\TEMP\\W32CN.TMP\\B.TMP",W32_F_DELETE));
  CHECK(!path_request("C:\\WINDOWS\\TEMP\\W32CN.TMP",W32_F_RMDIR));
  puts("PASS fx-areafix2 W32CORE change-notification sequence");
}
/* fx-scinst: the [win32] file-fail record of failing Win32 file calls. */
static char fail_lines[64][256];
static unsigned fail_seen;
static bool fail_capture;
void w32_fail_observer(const char *line) {
  if (!fail_capture) return;
  if (fail_seen < sizeof(fail_lines) / sizeof(*fail_lines)) snprintf(fail_lines[fail_seen], sizeof(*fail_lines), "%s", line);
  fail_seen++;
}
static void fail_reset(void) {
  memset(g_current->w32_fail_key, 0, sizeof(g_current->w32_fail_key));
  memset(g_current->w32_fail_repeats, 0, sizeof(g_current->w32_fail_repeats));
  g_current->w32_fail_next = 0;
}
static const char *fail_find(unsigned from, const char *a, const char *b) {
  for (unsigned i = from; i < fail_seen && i < sizeof(fail_lines) / sizeof(*fail_lines); i++)
    if (strstr(fail_lines[i], a) && (!b || strstr(fail_lines[i], b))) return fail_lines[i];
  return 0;
}
static void file_fail_records(void) {
  fail_capture = true; fail_seen = 0;
  fail_reset();
  CHECK(path_request("C:\\WINDOWS", W32_F_MKDIR) == 183);                       /* exists: a failure, recorded */
  CHECK(fail_seen == 1 && strstr(fail_lines[0], "[win32] file-fail pid=") &&
        strstr(fail_lines[0], " api=CreateDirectory action=12 error=183 path=\"C:\\WINDOWS\" id="));
  /* GetFileAttributes: a missing name in an existing folder is ERROR_FILE_NOT_FOUND, a name below a
   * missing folder ERROR_PATH_NOT_FOUND (the StarCraft install folder checks). */
  struct ciuki_w32_file_info info;
  put_path(USER, "C:\\WINDOWS\\Starcraft");
  struct ciuki_w32_file_args a = {.action = W32_F_STAT, .path = USER, .buffer = USER2, .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 2);
  CHECK(fail_seen == 2 && strstr(fail_lines[1], " api=GetFileAttributes action=7 error=2 path=\"C:\\WINDOWS\\"));
  put_path(USER, "C:\\No Such Folder\\Starcraft");
  a = (struct ciuki_w32_file_args){.action = W32_F_STAT, .path = USER, .buffer = USER2, .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 3);
  CHECK(fail_seen == 3 && strstr(fail_lines[2], " api=GetFileAttributes action=7 error=3 path=") &&
        strstr(fail_lines[2], "Starcraft\""));
  /* CreateFile of a missing file names the API, access, disposition, flags and sharing. */
  CHECK(open_request("C:\\WINDOWS\\absent.dat", 0x80000000u, 1, 3).error == 2);
  CHECK(fail_seen == 4 && strstr(fail_lines[3], " api=CreateFile action=1 error=2 path=") &&
        strstr(fail_lines[3], " access=80000000 disposition=3 flags=0 share=1 id="));
  /* Not failures: OPEN_ALWAYS of an existing file (183) and the end of a FindNextFile enumeration (18). */
  struct ciuki_w32_file_args opened = open_request("C:\\WINDOWS\\fail.tmp", 0x40000000u, 0, 2);
  CHECK(!opened.error); close_handle(opened.result);
  opened = open_request("C:\\WINDOWS\\fail.tmp", 0x40000000u, 0, 4);
  CHECK(opened.error == 183 && opened.result); close_handle(opened.result);
  put_path(USER, "C:\\WINDOWS\\fail.tmp");
  a = (struct ciuki_w32_file_args){.action = W32_F_FIRST, .path = USER, .buffer = USER2, .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result);
  uint32_t find = a.result;
  a = (struct ciuki_w32_file_args){.action = W32_F_NEXT, .handle = find, .buffer = USER2, .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 18);
  close_handle(find);
  CHECK(fail_seen == 4);
  /* fx-scrun: a call on a handle names the handle's file and the API KERNEL32 asked for (W32_STAT_*):
   * ReadFile on a write-only handle (ERROR_ACCESS_DENIED), GetFileType/GetFileSize of a handle that
   * is no file (ERROR_INVALID_HANDLE, handle= only). */
  opened = open_request("C:\\WINDOWS\\fail.tmp", 0x40000000u, 0, 3);
  CHECK(!opened.error && opened.result);
  a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = opened.result, .buffer = USER2, .bytes = 4};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 5);
  CHECK(fail_seen == 5 && strstr(fail_lines[4], " api=ReadFile action=2 error=5 path=\"C:\\WINDOWS\\fail.tmp\" handle="));
  close_handle(opened.result);
  a = (struct ciuki_w32_file_args){.action = W32_F_STAT, .handle = 0x1234, .flags = W32_STAT_TYPE, .buffer = USER2, .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 6);
  CHECK(fail_seen == 6 && strstr(fail_lines[5], " api=GetFileType action=7 error=6 handle=1234 id=") && !strstr(fail_lines[5], "path="));
  a = (struct ciuki_w32_file_args){.action = W32_F_STAT, .handle = 0x1234, .flags = W32_STAT_SIZE, .buffer = USER2, .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 6);
  CHECK(fail_seen == 7 && strstr(fail_lines[6], " api=GetFileSize action=7 error=6 handle=1234 "));
  a = (struct ciuki_w32_file_args){.action = W32_F_STAT, .handle = 0x1234, .buffer = USER2, .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && a.error == 6);
  CHECK(fail_seen == 8 && strstr(fail_lines[7], " api=GetFileInformationByHandle action=7 error=6 handle=1234 "));
  /* fx-scrun: identical failures fold into a count, distinct ones are never dropped. Ten DeleteFile
   * of one missing file: one record, nine folded. */
  fail_reset();
  unsigned base = fail_seen;
  for (unsigned i = 0; i < 10; i++) CHECK(path_request("C:\\WINDOWS\\NOFILE.TXT", W32_F_DELETE) == 2);
  CHECK(fail_seen == base + 1 && strstr(fail_lines[base], " api=DeleteFile action=10 error=2 ") &&
        !strstr(fail_lines[base], "repeated="));
  char id[16];
  const char *at = strstr(fail_lines[base], " id=");
  CHECK(at && sscanf(at, " id=%8s", id) == 1);
  /* Twelve distinct failures (more than the eight slots): twelve records; the eighth reuses the
   * NOFILE.TXT slot, whose nine folded repeats are published first (file-fail-repeat, same id). */
  for (unsigned i = 0; i < 12; i++) {
    char path[64]; snprintf(path, sizeof(path), "C:\\WINDOWS\\MISSING%u.TXT", i);
    CHECK(path_request(path, W32_F_DELETE) == 2);
  }
  CHECK(fail_seen == base + 1 + 12 + 1);
  const char *repeat = fail_find(base, "[win32] file-fail-repeat pid=", " repeated=9");
  CHECK(repeat && strstr(repeat, " api=DeleteFile action=10 error=2 ") && strstr(repeat, id));
  for (unsigned i = 0; i < 12; i++) {
    char name[32]; snprintf(name, sizeof(name), "MISSING%u.TXT\"", i);
    CHECK(fail_find(base, " api=DeleteFile ", name));
  }
  /* The same failure after its window: a record carrying the repeats folded since the last one. */
  base = fail_seen;
  for (unsigned i = 0; i < 4; i++) CHECK(path_request("C:\\WINDOWS\\MISSING11.TXT", W32_F_DELETE) == 2);
  CHECK(fail_seen == base);
  for (unsigned i = 0; i < W32_FAIL_SLOTS; i++) g_current->w32_fail_ms[i] -= W32_FAIL_WINDOW_MS;
  CHECK(path_request("C:\\WINDOWS\\MISSING11.TXT", W32_F_DELETE) == 2);
  CHECK(fail_seen == base + 1 && strstr(fail_lines[base], "MISSING11.TXT\"") && strstr(fail_lines[base], " repeated=4"));
  /* An open count whose window passed is published at the thread's next failure, or when it dies. */
  base = fail_seen;
  CHECK(path_request("C:\\WINDOWS\\MISSING11.TXT", W32_F_DELETE) == 2 && fail_seen == base);   /* folded: 1 */
  for (unsigned i = 0; i < W32_FAIL_SLOTS; i++) g_current->w32_fail_ms[i] -= W32_FAIL_WINDOW_MS;
  CHECK(path_request("C:\\WINDOWS\\OTHER.TXT", W32_F_DELETE) == 2);
  CHECK(fail_seen == base + 2 && strstr(fail_lines[base], "file-fail-repeat") && strstr(fail_lines[base], " repeated=1") &&
        strstr(fail_lines[base + 1], "OTHER.TXT\""));
  CHECK(path_request("C:\\WINDOWS\\OTHER.TXT", W32_F_DELETE) == 2 && fail_seen == base + 2);
  w32_fail_flush(g_current);
  CHECK(fail_seen == base + 3 && strstr(fail_lines[base + 2], "file-fail-repeat") && strstr(fail_lines[base + 2], " repeated=1"));
  w32_fail_flush(g_current);
  CHECK(fail_seen == base + 3);
  /* A long path keeps its tail and the line stays within the record buffer. */
  char longer[240] = "C:\\WINDOWS";
  while (strlen(longer) < 200) strcat(longer, "\\Folder Name");
  strcat(longer, "\\final.txt");
  base = fail_seen;
  uint32_t long_error = path_request(longer, W32_F_DELETE);
  CHECK(long_error == 2 || long_error == 3);
  CHECK(fail_seen == base + 1 && strlen(fail_lines[base]) < 256 && strstr(fail_lines[base], "path=\"...") &&
        strstr(fail_lines[base], "final.txt\""));
  /* fx-cxdesk: both long MoveFile operands share the line budget with id and the folded count. */
  char destination[240]; strcpy(destination,longer);
  strcpy(strrchr(destination,'\\')+1,"destination.txt");
  fail_reset(); base=fail_seen;
  put_path(USER,longer); put_path(USER+512,destination);
  a=(struct ciuki_w32_file_args){.action=W32_F_MOVE,.path=USER,.path2=USER+512};
  for (unsigned i=0;i<5;i++) { CHECK(!w32_file_call(client_thread,&a) && a.error); }
  CHECK(fail_seen==base+1);
  for (unsigned i=0;i<W32_FAIL_SLOTS;i++) g_current->w32_fail_ms[i]-=W32_FAIL_WINDOW_MS;
  CHECK(!w32_file_call(client_thread,&a) && a.error);
  CHECK(fail_seen==base+2);
  const char *move=fail_lines[base+1];
  CHECK(strlen(move)<sizeof(fail_lines[0]) && strstr(move," api=MoveFile ") &&
        strstr(move," path=\"...") && strstr(move,"final.txt\"") && strstr(move," to=\"...") &&
        strstr(move,"destination.txt\"") && strstr(move," id=") && strstr(move," repeated=4"));
  puts("PASS fx-cxdesk long MoveFile record: both filename tails, closed quotes, id and repeated=4 retained");
  /* fx-scrun: a folder opened without FILE_FLAG_BACKUP_SEMANTICS is ERROR_ACCESS_DENIED also while
   * another handle holds it without sharing (the StarCraft installer's C:\\Programs got 32). */
  put_path(USER, "C:\\WINDOWS");
  a = (struct ciuki_w32_file_args){.action = W32_F_OPEN, .path = USER, .access = 0x80000000u, .share = 0,
                                    .disposition = 3, .flags = 0x02000000u};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result);
  uint32_t folder = a.result;
  CHECK(open_request("C:\\WINDOWS", 0xc0000000u, 3, 3).error == 5);
  CHECK(open_request("C:\\WINDOWS", 0x80000000u, 0, 3).error == 5);
  close_handle(folder);
  CHECK(path_request("C:\\WINDOWS\\fail.tmp", W32_F_DELETE) == 0);
  fail_capture = false;
  puts("PASS fx-scinst file-fail records: API, error, path, exclusions; GetFileAttributes 2/3");
  puts("PASS fx-scrun file-fail records: handle paths, W32_STAT_* API names, identical failures folded "
       "(repeated=, file-fail-repeat), distinct never dropped; folder open stays 5 under a share conflict");
}
#ifdef CHAINCACHE_PATHS
#define main kernel32_fixture_main
#endif
/* fx-tdfxfin Part 14 (review r2 finding 1): WriteFile from and ReadFile
 * into a Glide grLfbLock pointer (a display add-in's trapped window,
 * ciuki/uaddr.h ua_trap_set). The board copies an operand at a time with
 * preemption points between bounded runs, so the copy runs with the
 * namespace lock released: the hook (files_test.c display_addin_user_access)
 * checks that no filesystem lock is held at each entry. A read of the
 * cached path's size goes to the complete path (cached_handle_call copies
 * under the lock); the complete path drops the lock around each relay
 * chunk's copy. */
static void trapped_window_win32(void) {
  struct uaddr *u = client->memory;
  struct ciuki_mmap_args m = map_args(5 * PAGE_SIZE, PROT_READ | PROT_WRITE);
  int32_t mapped = ua_mmap(u, &m);
  CHECK(mapped > 0);
  trap_window = (uint32_t)mapped + PAGE_SIZE;
  CHECK(!ua_mprotect(u, trap_window, 4 * PAGE_SIZE, PROT_NONE) && !ua_trap_set(u, trap_window, 4 * PAGE_SIZE));
  const uint32_t image = 64u * 64u * 2u;                          /* 64x64 RGB565 */
  static uint8_t shot[sizeof(trap_device)];
  for (uint32_t i = 0; i < image; i++) shot[i] = (uint8_t)(i * 13u + (i >> 9));
  memcpy(trap_device, shot, image);
  trap_moved = 0; trap_gone_after = -1;
  unsigned calls = trap_calls, locked = trap_locked_entries;
  struct ciuki_w32_file_args f = open_request("C:\\WINDOWS\\SHOT565.BIN", 0xc0000000u, 0, 2);
  CHECK(!f.error && f.result);
  struct ciuki_w32_file_args a = {.action = W32_F_WRITE, .handle = f.result, .buffer = trap_window, .bytes = image};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == image && trap_calls > calls);
  a = (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = f.result};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && !a.low);
  memset(trap_device, 0, sizeof(trap_device));
  /* the whole file into ordinary memory first: its sectors are then in
   * the cache and the description's cursor holds its runs, so a later read
   * of the cached size is one the cached path serves (fdtable.c
   * file_read_cached_locked: cache hits only, the clusters from the
   * cursor, never from a FAT walk) */
  static uint8_t whole[64u * 64u * 2u];
  struct ciuki_mmap_args om = map_args(2 * PAGE_SIZE, PROT_READ | PROT_WRITE);
  int32_t ordinary = ua_mmap(u, &om);
  CHECK(ordinary > 0 && image == sizeof(whole));
  a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = f.result, .buffer = (uint32_t)ordinary, .bytes = image};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == image);
  CHECK(!ua_read(u, whole, (uint32_t)ordinary, image) && !memcmp(whole, shot, image));
  CHECK(!ua_munmap(u, (uint32_t)ordinary, 2 * PAGE_SIZE));
  a = (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = f.result, .low = 2000};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.low == 2000);
  calls = trap_calls;
  a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = f.result, .buffer = trap_window + 2000u, .bytes = 2000};
  CHECK(W32_CACHED_READ >= 2000u);
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 2000 && trap_calls > calls);
  a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = f.result, .buffer = trap_window + 4000u,
                                   .bytes = image - 4000u};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == image - 4000u);
  CHECK(!memcmp(trap_device + 2000, shot + 2000, image - 2000u));
  /* a positioned ReadFile (an OVERLAPPED offset) moves the pointer after it */
  memset(trap_device, 0, sizeof(trap_device));
  a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = f.result, .buffer = trap_window + 6u,
                                   .bytes = 4096, .low = 100, .flags = 0x10000u};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 4096 && !memcmp(trap_device + 6, shot + 100, 4096));
  CHECK(trap_locked_entries == locked);
  close_handle(f.result);
  CHECK(!path_request("C:\\WINDOWS\\SHOT565.BIN", W32_F_DELETE));
  CHECK(!ua_trap_set(u, 0, 0) && !ua_munmap(u, (uint32_t)mapped, 5 * PAGE_SIZE));
  puts("PASS fx-tdfxfin Part 14 WriteFile/ReadFile through a trapped window: cached-size read handed to the "
       "complete path, complete-path and positioned reads, no filesystem lock held while the board copies");
}
int main(int argc, char **argv) {
  CHECK(argc == 5);
  ram = calloc(HOST_PAGES, PAGE_SIZE);
  CHECK(ram);
  controller.state = T_RUNNING;
  g_current = &controller;
  proc_init();
  CHECK(!fake_open(&disk[0], argv[1]) && !fake_open(&disk[1], argv[2]));
  disk[0].undo_enabled = disk[1].undo_enabled = true;
  CHECK(!cache_init(&cache, 0));
  vfs_init(&vfs);
  for (unsigned i = 0; i < 2; i++) {
    CHECK(!fat_mount(&volumes[i], &cache, &disk[i].dev, 0, disk[i].dev.capacity,
                     true));
    CHECK(!vfs_attach(&vfs, i + 2, &volumes[i]));
  }
  CHECK(!files_attach(&vfs, &space));
  client_thread = make_process(proc_supervisor(), &client);
  g_current = client_thread->task;
  g_current->state = T_RUNNING;
  static struct w32_process w32_state;
  client->w32 = &w32_state;
  client->cwd = space->root;
  px_retain(client->cwd);
  client->cwd_retain = px_retain;
  client->cwd_release = px_release;
  CHECK(path_request("C:\\WINDOWS", W32_F_MKDIR) == 0);
  CHECK(!make_dir("/WINDOWS/FONTS"));
  int font_fd=file_open(client,"/WINDOWS/FONTS/LiberationSans-Regular.ttf",O_CREAT|O_RDWR,0666);
  CHECK(font_fd>=0 && !file_close(client,font_fd));
  struct ciuki_w32_file_args font_read=open_request("C:\\WINDOWS\\FONTS\\LIBERA~1.TTF",0x80000000u,3,3);
  CHECK(!font_read.error);close_handle(font_read.result);
  CHECK(open_request("C:\\WINDOWS\\FONTS\\LIBERA~1.TTF",0x40000000u,3,3).error==5);
  CHECK(path_request("C:\\WINDOWS\\FONTS\\LIBERA~1.TTF",W32_F_DELETE)==5);
  CHECK(path_request("C:\\WINDOWS\\FONTS\\LIBERA~1.TTF",W32_F_ATTR)==5);
  CHECK(open_request("C:\\WINDOWS\\FONTS\\LiberationMono-Italic.ttf",0x40000000u,3,2).error==5);
  struct ciuki_w32_file_args installed=open_request("C:\\WINDOWS\\FONTS\\User Face.ttf",0x40000000u,3,1);
  CHECK(!installed.error);close_handle(installed.result);
  CHECK(!path_request("C:\\WINDOWS\\FONTS\\User Face.ttf",W32_F_DELETE));
  put_path(USER,"C:\\WINDOWS\\FONTS");put_path(USER+512,"C:\\Moved Fonts");
  struct ciuki_w32_file_args font_move={.action=W32_F_MOVE,.path=USER,.path2=USER+512};
  CHECK(!w32_file_call(client_thread,&font_move) && font_move.error==5);
  for(unsigned i=0;i<3;i++){
    const char *drivers[]={"C:\\WINDOWS\\fixture.sys","C:\\windows\\fixture.VXD","C:\\WINDOWS\\fixture.drv"};
    struct ciuki_w32_file_args refused=open_request(drivers[i],0xc0000000u,3,2);
    CHECK(refused.error==5&&!refused.result);
  }
  /* fx-safedisc round 5 (lead decision): a process whose shim set holds
   * secdrv@1 stores its own secdrv.sys in System32\drivers (and as its
   * GetSystemDirectory computes it, SYSTEM\DRIVERS) and in the Windows 98
   * TEMP it is extracted to; any other driver file, another directory, and
   * secdrv.sys from a process without the shim keep the driver refusal. */
  {
    CHECK(!make_dir("/WINDOWS/SYSTEM32") && !make_dir("/WINDOWS/SYSTEM32/DRIVERS") && !make_dir("/WINDOWS/TEMP"));
    CHECK(!make_dir("/WINDOWS/TEMP/~ef87a1"));
    CHECK(open_request("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\secdrv.sys",0x40000000u,0,2).error==5);
    CHECK(open_request("C:\\WINDOWS\\TEMP\\~ef87a1\\SECDRV.SYS",0x40000000u,0,2).error==5);
    client->w32->secdrv=true;
    const char *stored[]={"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\secdrv.sys","C:\\windows\\temp\\~ef87a1\\SecDrv.sys"};
    for(unsigned i=0;i<2;i++){
      struct ciuki_w32_file_args made=open_request(stored[i],0x40000000u,0,2);
      CHECK(!made.error&&made.result);close_handle(made.result);
    }
    CHECK(open_request("C:\\WINDOWS\\SYSTEM\\DRIVERS\\SECDRV.SYS",0x40000000u,0,2).error==2);   /* no such folder: not the refusal */
    (void)make_dir("/WINDOWS/SYSTEM"); CHECK(!make_dir("/WINDOWS/SYSTEM/DRIVERS"));
    { struct ciuki_w32_file_args made=open_request("C:\\WINDOWS\\SYSTEM\\DRIVERS\\SECDRV.SYS",0x40000000u,0,2);
      CHECK(!made.error&&made.result);close_handle(made.result); }
    const char *kept[]={"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\other.sys","C:\\WINDOWS\\SYSTEM32\\secdrv.sys",
                        "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\xsecdrv.sys","C:\\WINDOWS\\SYSTEM32\\DRIVERS\\secdrv.sys.sys",
                        "C:\\WINDOWS\\secdrv.vxd","C:\\WINDOWS\\TEMPX\\secdrv.sys","C:\\WINDOWS\\TEMP\\~ef87a1\\other.sys",
                        "C:\\WINDOWS\\TEMP\\~ef87a1\\xsecdrv.sys"};
    for(unsigned i=0;i<8;i++)CHECK(open_request(kept[i],0x40000000u,0,2).error==5);
    CHECK(!path_request("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\SECDRV.SYS",W32_F_DELETE));
    put_path(USER,"C:\\WINDOWS\\TEMP\\~ef87a1\\SECDRV.SYS");put_path(USER+512,"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\SECDRV.SYS");
    struct ciuki_w32_file_args moved={.action=W32_F_MOVE,.path=USER,.path2=USER+512};
    CHECK(!w32_file_call(client_thread,&moved) && !moved.error);
    client->w32->secdrv=false;
    CHECK(path_request("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\SECDRV.SYS",W32_F_DELETE)==5);
    client->w32->secdrv=true;
    CHECK(!path_request("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\SECDRV.SYS",W32_F_DELETE));
    client->w32->secdrv=false;
    puts("PASS fx-safedisc round 5 secdrv.sys: a secdrv@1 process stores its own secdrv.sys in System32\\drivers and below C:\\WINDOWS\\TEMP (create, move, delete); other driver files, other folders and processes without the shim keep the driver refusal");
  }
  CHECK(path_request("C:\\System", W32_F_MKDIR) == 5);
  /* fx-installers: OPEN_ALWAYS for reading an existing protected (or CD)
   * file opens it; creating a missing one is still a refused write. The
   * pinned system face is placed through the kernel VFS, as the image does. */
  {
    struct vfs_table placed; CHECK(!vfs_table_init(&vfs, &placed, 2));
    int face=vfs_open(&placed,"C:/WINDOWS/FONTS/LiberationMono-Italic.ttf",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0);
    CHECK(face>=0 && !vfs_close(&placed,face)); vfs_table_destroy(&placed);
    struct ciuki_w32_file_args shared=open_request("C:\\WINDOWS\\FONTS\\LiberationMono-Italic.ttf",0x80000000u,1,4);
    CHECK(shared.error==183 && shared.result);close_handle(shared.result);  /* ERROR_ALREADY_EXISTS */
    CHECK(open_request("C:\\System\\absent.dat",0x80000000u,1,4).error==5);
    CHECK(open_request("C:\\WINDOWS\\FONTS\\LiberationMono-Italic.ttf",0xc0000000u,1,4).error==5);
    CHECK(open_request("C:\\WINDOWS\\FONTS\\LiberationMono-Italic.ttf",0x80000000u,1,2).error==5);
  }
  /* q3exec4: Installer VISE creates a product tree one component at a
   * time with a trailing backslash (C:\Q3Ademo\, C:\Q3Ademo\demoq3\);
   * a path rooted on the current drive (\demoq3\) is a directory of C:. */
  CHECK(!path_request("C:\\Q3Ademo\\", W32_F_MKDIR) &&
        !path_request("C:\\Q3Ademo\\demoq3\\", W32_F_MKDIR) &&
        !path_request("\\demoq3\\", W32_F_MKDIR) && path_request("", W32_F_MKDIR));
  {
    struct ciuki_w32_file_args rooted = open_request("\\demoq3\\pak0.pk3", 0x40000000u, 0, 2);
    CHECK(!rooted.error);
    close_handle(rooted.result);
    struct vfs_table t; struct fat_entry e; CHECK(!vfs_table_init(&vfs, &t, 2));
    CHECK(!vfs_stat(&t, "C:/demoq3/pak0.pk3", &e) && !vfs_stat(&t, "C:/Q3Ademo/demoq3", &e));
    vfs_table_destroy(&t);
  }
  amendment_file_identity();
  cd_identity();
  empty_drives_by_identity();
  readonly_media_errors(argv[3]);
  readonly_media_errors(argv[4]);
  fat_write_protection_errors();
  amendment_files();
  change_notification();
  probe_change_notification();
  delete_attr_race();
  file_fail_records();
  sequential_win32_reads();
  w32files_access_mask();
  w32files_negative_seek();
  w32files_verbatim_names();
  struct ciuki_w32_file_args a =
      open_request("C:\\WINDOWS\\Long File.txt", 0xc0000000u, 1, 1);
  CHECK(!a.error && a.result);
  uint32_t h = a.result;
  a = open_request("C:\\windows\\long file.TXT", 0x40000000u, 3, 3);
  CHECK(a.error == 32 && !a.result);
  a = (struct ciuki_w32_file_args){
      .action = W32_F_WRITE, .handle = h, .buffer = USER2, .bytes = 4};
  CHECK(!ua_write(client->memory, USER2, "test", 4));
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 4);
  a = (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = h};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && !a.low);
  a = (struct ciuki_w32_file_args){
      .action = W32_F_READ, .handle = h, .buffer = USER2, .bytes = 8};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 4);
  char b[8];
  CHECK(!ua_read(client->memory, b, USER2, 4) && !memcmp(b, "test", 4));
  a = (struct ciuki_w32_file_args){.action = W32_F_WRITE, .handle = h};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && !a.result);
  CHECK(!ua_write(client->memory, USER2, "XY", 2));
  a = (struct ciuki_w32_file_args){.action = W32_F_WRITE,
                                   .handle = h,
                                   .buffer = USER2,
                                   .bytes = 2,
                                   .low = 2,
                                   .flags = 0x10000};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 2);
  a = (struct ciuki_w32_file_args){
      .action = W32_F_SEEK, .handle = h, .flags = 1};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.low == 4);
  a = (struct ciuki_w32_file_args){.action = W32_F_READ,
                                   .handle = h,
                                   .buffer = USER2,
                                   .bytes = 3,
                                   .low = 1,
                                   .flags = 0x10000};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 3);
  CHECK(!ua_read(client->memory, b, USER2, 3) && !memcmp(b, "eXY", 3));
  close_handle(h);
  /* One Win32 request may exceed the native relay's 1-MiB chunk size. */
  uint32_t bulk = CIUKI_MMAP_BASE + 16 * PAGE_SIZE,
           bulk_bytes = CIUKI_IO_MAX + 17;
  CHECK(!ua_map_at(client->memory, bulk, CIUKI_IO_MAX + PAGE_SIZE,
                   PROT_READ | PROT_WRITE, PROT_READ | PROT_WRITE, UA_ANON, 0));
  uint8_t pattern[4096];
  for (unsigned i = 0; i < sizeof(pattern); i++)
    pattern[i] = (uint8_t)(i * 13);
  for (uint32_t at = 0; at < bulk_bytes; at += sizeof(pattern)) {
    uint32_t count = bulk_bytes - at;
    if (count > sizeof(pattern))
      count = sizeof(pattern);
    CHECK(!ua_write(client->memory, bulk + at, pattern, count));
  }
  a = open_request("C:\\WINDOWS\\Bulk.bin", 0xc0000000u, 0, 1);
  CHECK(!a.error);
  h = a.result;
  a = (struct ciuki_w32_file_args){
      .action = W32_F_WRITE, .handle = h, .buffer = bulk, .bytes = bulk_bytes};
  CHECK(!w32_file_call(client_thread, &a) && !a.error &&
        a.result == bulk_bytes);
  uint8_t zero[4096] = {0};
  for (uint32_t at = 0; at < bulk_bytes; at += sizeof(zero)) {
    uint32_t count = bulk_bytes - at;
    if (count > sizeof(zero))
      count = sizeof(zero);
    CHECK(!ua_write(client->memory, bulk + at, zero, count));
  }
  a = (struct ciuki_w32_file_args){.action = W32_F_READ,
                                   .handle = h,
                                   .buffer = bulk,
                                   .bytes = bulk_bytes,
                                   .flags = 0x10000};
  CHECK(!w32_file_call(client_thread, &a) && !a.error &&
        a.result == bulk_bytes);
  uint8_t edge[32];
  CHECK(!ua_read(client->memory, edge, bulk + CIUKI_IO_MAX - 15, sizeof(edge)));
  for (unsigned i = 0; i < sizeof(edge); i++)
    CHECK(edge[i] == (uint8_t)(((CIUKI_IO_MAX - 15 + i) % 4096) * 13));
  close_handle(h);
  CHECK(!ua_munmap(client->memory, bulk, CIUKI_IO_MAX + PAGE_SIZE));
  a = open_request("C:\\WINDOWS\\LONGFI~1.TXT", 0x80000000u, 3, 3);
  CHECK(!a.error);
  close_handle(a.result);
  CHECK(path_request("\\\\server\\share\\x", W32_F_STAT) == 53);
  CHECK(path_request("\\\\?\\C:\\x", W32_F_STAT) == 2);
  put_path(USER, "C:\\WINDOWS\\LONGFI~1.TXT");
  a = (struct ciuki_w32_file_args){.action = W32_F_STAT,
                                   .path = USER,
                                   .buffer = USER2,
                                   .bytes = sizeof(struct ciuki_w32_file_info)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  struct ciuki_w32_file_info info;
  CHECK(!ua_read(client->memory, &info, USER2, sizeof(info)) &&
        !strcmp(info.alias, "LONGFI~1.TXT") &&
        !strcmp(info.name, "Long File.txt"));
  put_path(USER, "C:\\WINDOWS\\*.*");
  a = (struct ciuki_w32_file_args){.action = W32_F_FIRST,
                                   .path = USER,
                                   .buffer = USER2,
                                   .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result);
  h = a.result;
  close_handle(h);
  CHECK(!path_request("C:\\WINDOWS\\subdir", W32_F_MKDIR));
  /* fx-acc10 (acc-t23 run 8c8c0301): CreateDirectory of an existing
   * directory fails with ERROR_ALREADY_EXISTS (183), as Windows documents
   * and Wine maps STATUS_OBJECT_NAME_COLLISION; NSIS 2.51 EW_CREATEDIR
   * creates each component of $INSTDIR and fails on any other code (the
   * fixture installer exited 2 on ERROR_FILE_EXISTS for C:\Program Files).
   * CREATE_NEW on an existing file keeps ERROR_FILE_EXISTS (80). */
  CHECK(path_request("C:\\WINDOWS\\subdir", W32_F_MKDIR) == 183);
  CHECK(path_request("C:\\WINDOWS", W32_F_MKDIR) == 183);
  CHECK(path_request("C:\\WINDOWS\\LONGFI~1.TXT", W32_F_MKDIR) == 183);
  CHECK(open_request("C:\\WINDOWS\\Long File.txt", 0x40000000u, 0, 1).error == 80);
  CHECK(!path_request("C:\\WINDOWS\\subdir", W32_F_CHDIR));
  put_path(USER, ".. \\Long File.txt. ");
  a = (struct ciuki_w32_file_args){.action = W32_F_STAT,
                                   .path = USER,
                                   .buffer = USER2,
                                   .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  a = (struct ciuki_w32_file_args){
      .action = W32_F_CWD, .buffer = USER2, .bytes = 260};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  CHECK(!ua_read(client->memory, b, USER2, 2) && !memcmp(b, "C:", 2));
  CHECK(!path_request("C:\\WINDOWS", W32_F_CHDIR));
  CHECK(!path_request("C:\\WINDOWS\\subdir", W32_F_RMDIR));
  unsigned writes = disk[0].writes;
  CHECK(path_request("C:\\System\\x", W32_F_DELETE) == 5 &&
        disk[0].writes == writes);
  CHECK(!path_request("D:\\Fixture dir", W32_F_CHDIR));
  /* fx-dlgdir: the installer switches bare drive letters, not roots.
   * Both directions must remember their own directory; FULLPATH on C:
   * must not disturb the active D: directory. */
  put_path(USER, "C:");
  a = (struct ciuki_w32_file_args){.action = W32_F_FULLPATH, .path = USER,
                                   .buffer = USER2, .bytes = 260};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  char remembered[260];
  CHECK(!ua_read(client->memory, remembered, USER2, a.result) && !strcmp(remembered, "C:\\WINDOWS"));
  a = (struct ciuki_w32_file_args){.action = W32_F_CWD, .buffer = USER2, .bytes = 260};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  CHECK(!ua_read(client->memory, remembered, USER2, a.result) && !strcmp(remembered, "D:\\Fixture dir"));
  CHECK(!path_request("C:", W32_F_CHDIR));
  a = (struct ciuki_w32_file_args){.action = W32_F_CWD, .buffer = USER2, .bytes = 260};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  CHECK(!ua_read(client->memory, remembered, USER2, a.result) && !strcmp(remembered, "C:\\WINDOWS"));
  CHECK(!path_request("D:", W32_F_CHDIR));
  a = (struct ciuki_w32_file_args){.action = W32_F_CWD, .buffer = USER2, .bytes = 260};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  CHECK(!ua_read(client->memory, remembered, USER2, a.result) && !strcmp(remembered, "D:\\Fixture dir"));
  puts("PASS fx-dlgdir per-drive current directories: bare C:/D: switch and fullpath preserve independent paths");
  put_path(USER, "C:Long File.txt");
  a = (struct ciuki_w32_file_args){.action = W32_F_STAT,
                                   .path = USER,
                                   .buffer = USER2,
                                   .bytes = sizeof(info)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  CHECK(!path_request("C:\\WINDOWS", W32_F_CHDIR));
  put_path(USER, "C:\\WINDOWS\\Long File.txt");
  a = (struct ciuki_w32_file_args){.action = W32_F_FULLPATH,
                                   .flags = 1,
                                   .path = USER,
                                   .buffer = USER2,
                                   .bytes = 260};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  char short_name[260];
  CHECK(!ua_read(client->memory, short_name, USER2, a.result) &&
        !strcmp(short_name, "C:\\WINDOWS\\LONGFI~1.TXT"));
  comm_transport();
  trapped_window_win32();
  for (unsigned d = 0; d < 26; d++)
    if (w32_state.drive_cwd[d])
      px_release(w32_state.drive_cwd[d]);
  client->w32 = 0;
  CHECK(!core_allocations);
  all_closed();
  stop_collect(client);
  for (unsigned i = 0; i < 2; i++)
    CHECK(!vfs_detach(&vfs, i + 2));
  vfs_destroy(&vfs);
  cache_destroy(&cache);
  for (unsigned i = 0; i < 2; i++) {
    fake_reset(&disk[i]);
    fake_close(&disk[i]);
  }
  CHECK(!pages_used);
  free(ram);
  puts("PASS kernel32 production VFS drive paths sharing aliases files "
       "directories find");
  return 0;
}

#ifdef CHAINCACHE_PATHS
#undef main
#endif

/* fx-bc-ntfsw: Win32 file service on a writable NTFS volume.
 * The production Win32 relay (proc/win32/files.c), POSIX namespace and
 * descriptions, fs_ro views, the NTFS adapter and write engine, over the
 * shared block cache and a fake block device with a qualified flush. C: is a
 * FAT image (the system volume), E: the NTFS volume (argv[2], made by
 * mkntfs). The caller verifies E: with ntfs-3g afterwards.
 * SPDX-License-Identifier: GPL-2.0-only */
/* The fixture main becomes kernel32_fixture_main (its CHAINCACHE_PATHS hook). */
#define CHAINCACHE_PATHS 1
#include "kernel32_files.c"

static struct fs_ro_volume ntfs;
static uint32_t w32_open(const char *path, unsigned access, unsigned disposition, uint32_t *error)
{
  struct ciuki_w32_file_args a = open_request(path, access, 7, disposition);
  *error = a.error; return a.result;
}
#define BUF (CIUKI_MMAP_BASE + 64 * PAGE_SIZE)
#define BUF_BYTES (16 * PAGE_SIZE)
static uint32_t w32_write(uint32_t h, const void *data, uint32_t bytes)
{
  CHECK(bytes <= BUF_BYTES && !ua_write(client->memory, BUF, data, bytes));
  struct ciuki_w32_file_args a = {.action = W32_F_WRITE, .handle = h, .buffer = BUF, .bytes = bytes};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error ? a.error : a.result == bytes ? 0 : 0xffff;
}
static uint32_t w32_seek(uint32_t h, uint32_t at)
{
  struct ciuki_w32_file_args a = {.action = W32_F_SEEK, .handle = h, .low = at};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static uint32_t w32_handle(uint32_t action, uint32_t h)
{
  struct ciuki_w32_file_args a = {.action = action, .handle = h};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static uint32_t w32_move(const char *from, const char *to)
{
  put_path(USER, from); put_path(USER + 512, to);
  struct ciuki_w32_file_args a = {.action = W32_F_MOVE, .path = USER, .path2 = USER + 512};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static uint32_t w32_attr(const char *path, uint32_t attributes)
{
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_ATTR, .path = USER, .flags = attributes};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static uint8_t pattern_byte(uint32_t off, unsigned seed) { return (uint8_t)((off * 131 + seed) & 0xff); }

int main(int argc, char **argv)
{
  CHECK(argc == 3);
  ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
  controller.state = T_RUNNING; g_current = &controller; proc_init();
  CHECK(!fake_open(&disk[0], argv[1]) && !fake_open(&disk[1], argv[2]));
  CHECK(!cache_init(&cache, 0)); vfs_init(&vfs);
  CHECK(!fat_mount(&volumes[0], &cache, &disk[0].dev, 0, disk[0].dev.capacity, true));
  CHECK(!vfs_attach(&vfs, 2, &volumes[0]));
  CHECK(!fs_ro_mount(&ntfs, &ntfs_ops, &cache, &disk[1].dev, 0, disk[1].dev.capacity));
  CHECK(ntfs.writable && !ntfs.ro_reason);
  CHECK(!vfs_attach_ro(&vfs, 4, &ntfs));
  CHECK(!files_attach(&vfs, &space));
  client_thread = make_process(proc_supervisor(), &client);
  g_current = client_thread->task; g_current->state = T_RUNNING;
  static struct w32_process w32_state; client->w32 = &w32_state;
  client->cwd = space->root; px_retain(client->cwd);
  client->cwd_retain = px_retain; client->cwd_release = px_release;
  CHECK(!ua_map_at(client->memory, BUF, BUF_BYTES, PROT_READ | PROT_WRITE, PROT_READ | PROT_WRITE, UA_ANON, 0));

  /* CreateDirectory, CreateFile (CREATE_NEW), WriteFile in pieces. */
  CHECK(!path_request("E:\\Games", W32_F_MKDIR));
  CHECK(!path_request("E:\\Games\\Half-Life Demo", W32_F_MKDIR));
  CHECK(path_request("E:\\Games", W32_F_MKDIR) == 183);           /* ERROR_ALREADY_EXISTS */
  uint32_t error, h = w32_open("E:\\Games\\Half-Life Demo\\config settings.cfg", 0xc0000000u, 1, &error);
  CHECK(!error && h);
  static uint8_t data[200000];
  for (uint32_t i = 0; i < sizeof(data); i++) data[i] = pattern_byte(i, 1);
  for (uint32_t at = 0; at < sizeof(data); at += 4000) {
    uint32_t n = sizeof(data) - at < 4000 ? (uint32_t)sizeof(data) - at : 4000;
    CHECK(!w32_write(h, data + at, n));
  }
  /* SetFilePointer + SetEndOfFile, FlushFileBuffers, GetFileSize. */
  CHECK(!w32_seek(h, 150000) && !w32_handle(W32_F_TRUNCATE, h) && !w32_handle(W32_F_FLUSH, h));
  struct ciuki_w32_file_info info = handle_info(h);
  CHECK(info.size_low == 150000 && !info.size_high);
  close_handle(h);
  /* CREATE_NEW on an existing file fails; CREATE_ALWAYS truncates. */
  h = w32_open("E:\\Games\\Half-Life Demo\\config settings.cfg", 0x40000000u, 1, &error);
  CHECK(error == 80 && !h);                                          /* ERROR_FILE_EXISTS */
  h = w32_open("E:\\Readme First.txt", 0x40000000u, 2, &error); CHECK(!error && h);
  CHECK(!w32_write(h, "CiukiOS on NTFS\r\n", 17)); close_handle(h);
  h = w32_open("E:\\Readme First.txt", 0x40000000u, 2, &error); CHECK(error == 183 && h); /* replaced, ERROR_ALREADY_EXISTS */
  CHECK(!w32_write(h, "replaced", 8)); close_handle(h);
  /* OPEN_ALWAYS appends after a seek to the end. */
  h = w32_open("E:\\log.txt", 0x40000000u, 4, &error); CHECK(!error && h);
  CHECK(!w32_write(h, "line1\n", 6)); close_handle(h);
  h = w32_open("E:\\log.txt", 0x40000000u, 4, &error); CHECK(error == 183 && h);
  struct ciuki_w32_file_args end = {.action = W32_F_SEEK, .handle = h, .flags = 2};
  CHECK(!w32_file_call(client_thread, &end) && !end.error && end.low == 6);
  CHECK(!w32_write(h, "line2\n", 6)); close_handle(h);
  /* MoveFile across directories, then DeleteFile and RemoveDirectory. */
  h = w32_open("E:\\temp.bin", 0x40000000u, 1, &error); CHECK(!error && h);
  CHECK(!w32_write(h, data, 12345)); close_handle(h);
  CHECK(!w32_move("E:\\temp.bin", "E:\\Games\\moved.bin"));
  CHECK(w32_move("E:\\log.txt", "E:\\Readme First.txt") == 183);
  CHECK(!path_request("E:\\Games\\moved.bin", W32_F_DELETE));
  CHECK(path_request("E:\\Games\\moved.bin", W32_F_STAT) == 2);
  CHECK(!path_request("E:\\Scratch", W32_F_MKDIR) && !path_request("E:\\Scratch", W32_F_RMDIR));
  CHECK(path_request("E:\\Games", W32_F_RMDIR) == 145);              /* ERROR_DIR_NOT_EMPTY */
  /* SetFileAttributes: read-only refuses write opens and deletion. */
  CHECK(!w32_attr("E:\\Readme First.txt", 0x21));
  CHECK(w32_open("E:\\Readme First.txt", 0x40000000u, 3, &error) == 0 && error == 5);
  CHECK(path_request("E:\\Readme First.txt", W32_F_DELETE) == 5);
  CHECK(!w32_attr("E:\\Readme First.txt", 0x22));                   /* hidden + archive */
  /* SetFileTime by handle (local FAT fields, as kernel32 passes them). */
  h = w32_open("E:\\log.txt", 0x40000000u, 3, &error); CHECK(!error && h);
  struct ciuki_w32_file_info t = {.create_date = (uint16_t)((2004 - 1980) << 9 | 5 << 5 | 6),
      .create_time = (uint16_t)(7 << 11 | 8 << 5 | 9), .write_date = (uint16_t)((2005 - 1980) << 9 | 10 << 5 | 11),
      .write_time = (uint16_t)(12 << 11 | 13 << 5 | 14)};
  CHECK(!ua_write(client->memory, USER2, &t, sizeof(t)));
  struct ciuki_w32_file_args times = {.action = W32_F_TIMES, .handle = h, .buffer = USER2, .bytes = sizeof(t), .flags = 5};
  CHECK(!w32_file_call(client_thread, &times) && !times.error);
  info = handle_info(h);
  CHECK(info.write_date == t.write_date && info.write_time == t.write_time && info.create_date == t.create_date);
  close_handle(h);
  /* GetDiskFreeSpace: NTFS with real free space. */
  struct ciuki_w32_disk_info disk_info;
  CHECK(!disk_request("E:\\", &disk_info));
  CHECK(!strcmp(disk_info.filesystem, "NTFS") && disk_info.cluster_bytes == 4096 &&
        (disk_info.free_low || disk_info.free_high) && disk_info.type == 3);
  /* Read back through Win32 before unmounting. */
  h = w32_open("E:\\Games\\Half-Life Demo\\config settings.cfg", 0x80000000u, 3, &error); CHECK(!error && h);
  struct ciuki_w32_file_args r = {.action = W32_F_READ, .handle = h, .buffer = BUF, .bytes = 4096, .low = 100000, .flags = 0x10000};
  CHECK(!w32_file_call(client_thread, &r) && !r.error && r.result == 4096);
  uint8_t back[4096]; CHECK(!ua_read(client->memory, back, BUF, sizeof(back)));
  CHECK(!memcmp(back, data + 100000, sizeof(back)));
  close_handle(h);
  /* Round 3, one file object: a Win32 handle and a DOS-side (VFS) handle on
   * the same file see each other's size and times at once, without reopening. */
  {
    struct vfs_table dos; CHECK(!vfs_table_init(&vfs, &dos, 2));
    uint32_t wh = w32_open("E:\\shared.dat", 0xc0000000u, 1, &error); CHECK(!error && wh);
    int dh = vfs_open(&dos, "E:/shared.dat", VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0); CHECK(dh >= 0);
    CHECK(!w32_write(wh, data, 3000));
    struct fat_entry st; uint64_t pos, end; size_t done;
    CHECK(!vfs_handle_stat(&dos, dh, &st, &pos) && st.size == 3000);
    CHECK(!vfs_seek(&dos, dh, 0, VFS_SEEK_END, &end) && end == 3000);
    CHECK(!vfs_write(&dos, dh, data + 3000, 5000, &done) && done == 5000);
    info = handle_info(wh); CHECK(info.size_low == 8000);
    struct ciuki_w32_file_args e2 = {.action = W32_F_SEEK, .handle = wh, .flags = 2};
    CHECK(!w32_file_call(client_thread, &e2) && !e2.error && e2.low == 8000);
    CHECK(!w32_write(wh, data + 8000, 1000));
    CHECK(!vfs_handle_stat(&dos, dh, &st, &pos) && st.size == 9000);
    /* Times set on one side show on the other. */
    struct ciuki_w32_file_info t2 = {.write_date = (uint16_t)((2006 - 1980) << 9 | 7 << 5 | 8), .write_time = (uint16_t)(9 << 11)};
    CHECK(!ua_write(client->memory, USER2, &t2, sizeof(t2)));
    struct ciuki_w32_file_args st2 = {.action = W32_F_TIMES, .handle = wh, .buffer = USER2, .bytes = sizeof(t2), .flags = 4};
    CHECK(!w32_file_call(client_thread, &st2) && !st2.error);
    CHECK(!vfs_handle_stat(&dos, dh, &st, &pos) && st.times.write_date == t2.write_date && st.times.write_time == t2.write_time);
    CHECK(!vfs_handle_times(&dos, dh, (uint16_t)((2007 - 1980) << 9 | 1 << 5 | 2), (uint16_t)(3 << 11)));
    info = handle_info(wh); CHECK(info.write_date == (uint16_t)((2007 - 1980) << 9 | 1 << 5 | 2) && info.write_time == (uint16_t)(3 << 11));
    /* SetEndOfFile from Win32 shrinks what DOS sees. */
    CHECK(!w32_seek(wh, 4096) && !w32_handle(W32_F_TRUNCATE, wh));
    CHECK(!vfs_handle_stat(&dos, dh, &st, &pos) && st.size == 4096);
    CHECK(!vfs_close(&dos, dh)); close_handle(wh); vfs_table_destroy(&dos);
  }
  /* fx-gap61 w32r4: FindFirstChangeNotification on NTFS. Every NTFS mutation
   * path (fs_ro create/write/resize/remove/rename/attributes/times) signals the
   * FILE_NOTIFY_CHANGE_* classes FAT signals; on the round-3 code the handle
   * was valid and never signalled. */
  {
    const uint32_t names = VFS_NOTIFY_FILE_NAME | VFS_NOTIFY_DIR_NAME;
    uint32_t tree = 0, flat = 0, sizes = 0, attrs = 0, other = 0;
    CHECK(!path_request("E:\\Notify", W32_F_MKDIR) && !path_request("E:\\Notify\\Inner", W32_F_MKDIR));
    CHECK(!path_request("E:\\Elsewhere", W32_F_MKDIR));
    CHECK(!watch_request("E:\\Notify", names, true, &tree) && tree);
    CHECK(!watch_request("E:\\Notify", names, false, &flat) && flat);
    CHECK(!watch_request("E:\\Notify", VFS_NOTIFY_SIZE | VFS_NOTIFY_LAST_WRITE, false, &sizes) && sizes);
    CHECK(!watch_request("E:\\Notify", VFS_NOTIFY_ATTRIBUTES, false, &attrs) && attrs);
    CHECK(!watch_request("E:\\Elsewhere", names, false, &other) && other);
    CHECK(!watch_signalled(tree) && !watch_signalled(flat) && !watch_signalled(sizes));
    /* Create: a name change in the watched directory. */
    uint32_t nh = w32_open("E:\\Notify\\new.txt", 0xc0000000u, 1, &error); CHECK(!error && nh);
    CHECK(watch_signalled(tree) && watch_signalled(flat) && !watch_signalled(sizes) && !watch_signalled(attrs));
    CHECK(!watch_signalled(other));
    CHECK(!watch_next(tree) && !watch_next(flat));
    /* Write and SetEndOfFile: size and last write only. */
    CHECK(!w32_write(nh, data, 5000));
    CHECK(watch_signalled(sizes) && !watch_signalled(tree) && !watch_signalled(attrs));
    CHECK(!watch_next(sizes));
    CHECK(!w32_seek(nh, 100) && !w32_handle(W32_F_TRUNCATE, nh) && watch_signalled(sizes));
    CHECK(!watch_next(sizes)); close_handle(nh);
    /* SetFileAttributes. */
    CHECK(!w32_attr("E:\\Notify\\new.txt", 0x22) && watch_signalled(attrs) && !watch_signalled(tree));
    CHECK(!watch_next(attrs));
    /* Subtree: below the watched directory only the subtree watch fires. */
    nh = w32_open("E:\\Notify\\Inner\\deep.txt", 0xc0000000u, 1, &error); CHECK(!error && nh); close_handle(nh);
    CHECK(watch_signalled(tree) && !watch_signalled(flat)); CHECK(!watch_next(tree));
    /* A directory created below joins the tree; files inside it are seen. */
    CHECK(!path_request("E:\\Notify\\Inner\\Made", W32_F_MKDIR) && watch_signalled(tree) && !watch_signalled(flat));
    CHECK(!watch_next(tree));
    nh = w32_open("E:\\Notify\\Inner\\Made\\x.bin", 0xc0000000u, 1, &error); CHECK(!error && nh); close_handle(nh);
    CHECK(watch_signalled(tree)); CHECK(!watch_next(tree));
    /* MoveFile out of the tree signals the source; DeleteFile and RemoveDirectory. */
    CHECK(!w32_move("E:\\Notify\\new.txt", "E:\\Elsewhere\\moved.txt"));
    CHECK(watch_signalled(tree) && watch_signalled(flat) && watch_signalled(other));
    CHECK(!watch_next(tree) && !watch_next(flat) && !watch_next(other));
    CHECK(!path_request("E:\\Elsewhere\\moved.txt", W32_F_DELETE) && watch_signalled(other) && !watch_signalled(tree));
    CHECK(!watch_next(other));
    CHECK(!path_request("E:\\Notify\\Inner\\Made\\x.bin", W32_F_DELETE) && watch_signalled(tree)); CHECK(!watch_next(tree));
    CHECK(!path_request("E:\\Notify\\Inner\\Made", W32_F_RMDIR) && watch_signalled(tree) && !watch_signalled(flat));
    CHECK(!watch_next(tree));
    /* Outside: nothing. */
    nh = w32_open("E:\\outside.txt", 0xc0000000u, 1, &error); CHECK(!error && nh); close_handle(nh);
    CHECK(!watch_signalled(tree) && !watch_signalled(flat) && !watch_signalled(other));
    CHECK(!path_request("E:\\outside.txt", W32_F_DELETE));
    close_handle(tree); close_handle(flat); close_handle(sizes); close_handle(attrs); close_handle(other);
    CHECK(vfs_watch_count() == 0);
    CHECK(!path_request("E:\\Notify\\Inner\\deep.txt", W32_F_DELETE) && !path_request("E:\\Notify\\Inner", W32_F_RMDIR));
    CHECK(!path_request("E:\\Notify", W32_F_RMDIR) && !path_request("E:\\Elsewhere", W32_F_RMDIR));
    puts("PASS fx-gap61 w32r4 NTFS change notification: create/write/truncate/attributes/subtree/move/delete/rmdir");
  }
  /* fx-gap61 w32r4: a watch of the drive signals when its volume goes away
   * (eject, media change, unmount), like every watch of that letter. */
  uint32_t gone = 0;
  CHECK(!watch_request("E:\\", VFS_NOTIFY_FILE_NAME, false, &gone) && gone && !watch_signalled(gone));
  /* Unmount: the dirty flag is cleared after every write is durable. */
  CHECK(!vfs_detach(&vfs, 4));
  CHECK(!ntfs.mounted);
  CHECK(watch_signalled(gone)); close_handle(gone); CHECK(vfs_watch_count() == 0);
  printf("PASS fx-bc-ntfsw Win32 CreateFile/WriteFile/SetEndOfFile/MoveFile/DeleteFile/directories/attributes/times/free space on NTFS checks=%u\n", checks);
  return 0;
}

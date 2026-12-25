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
/* fx-ntfswrite round 4: DeviceIoControl compression controls, attributes by
 * path and by search, GetCompressedFileSize, through the production relay. */
static uint32_t test_fsctl(uint32_t h, uint32_t code, uint32_t in, uint32_t *out)
{
  struct ciuki_w32_file_args a = {.action = W32_F_FSCTL, .handle = h, .flags = code, .low = in};
  CHECK(!w32_file_call(client_thread, &a));
  if (out) *out = a.result;
  return a.error;
}
static uint32_t path_attributes(const char *path)
{
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_STAT, .path = USER, .buffer = USER2, .bytes = sizeof(struct ciuki_w32_file_info)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  struct ciuki_w32_file_info f; CHECK(!ua_read(client->memory, &f, USER2, sizeof(f)));
  return f.attributes;
}
static uint32_t find_attributes(const char *pattern)
{
  put_path(USER, pattern);
  struct ciuki_w32_file_args a = {.action = W32_F_FIRST, .path = USER, .buffer = USER2, .bytes = sizeof(struct ciuki_w32_file_info)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  struct ciuki_w32_file_info f; CHECK(!ua_read(client->memory, &f, USER2, sizeof(f)));
  close_handle(a.result);
  return f.attributes;
}
static uint64_t compressed_size(const char *path, uint32_t *error)
{
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_COMPRESSED_SIZE, .path = USER};
  CHECK(!w32_file_call(client_thread, &a));
  *error = a.error;
  return (uint64_t)a.high << 32 | a.low;
}

/* ---- fx-ntfsreparse: junctions and symbolic links, Win32 and native ----
 * C: is FAT (C:\Fixture dir, C:\System), E: the NTFS volume of the caller's
 * fixture (tests/host/test_ntfs_reparse.py common_links, plus E:\ToC ->
 * "C:\Fixture dir", E:\SysLink -> "C:\System", E:\Odd with the tag
 * IO_REPARSE_TAG_WOF, which CiukiOS does not follow). Microsoft Learn:
 * CreateFileW (FILE_FLAG_OPEN_REPARSE_POINT 0x00200000 opens the link
 * itself), "Symbolic Link Effects on File Systems Functions" (DeleteFile and
 * RemoveDirectory act on the link, FindFirstFile reports it), "Reparse
 * Points" (63 reparse points on one path), WIN32_FIND_DATA (dwReserved0 is
 * the tag), System Error Codes (ERROR_CANT_RESOLVE_FILENAME 1921). Fails on
 * 25273361b: every name through a link was refused (ERROR_NOT_SUPPORTED). */
static uint32_t w32_open_flags(const char *path, unsigned access, unsigned disposition, unsigned flags, uint32_t *error)
{
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = access, .share = 7,
                                  .disposition = disposition, .flags = flags};
  CHECK(!w32_file_call(client_thread, &a));
  *error = a.error; return a.result;
}
static void same_content(const uint8_t *got, uint32_t bytes, unsigned seed)
{
  for (uint32_t i = 0; i < bytes; i++) CHECK(got[i] == pattern_byte(i, seed));
}
static void w32_read_kept(const char *path, uint32_t bytes, unsigned seed)
{
  uint32_t error, h = w32_open(path, 0x80000000u, 3, &error);
  if (error || !h) fprintf(stderr, "CreateFile %s: %u\n", path, error);
  CHECK(!error && h);
  struct ciuki_w32_file_args a = {.action = W32_F_READ, .handle = h, .buffer = BUF, .bytes = bytes + 10};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == bytes);
  static uint8_t got[4096]; CHECK(bytes <= sizeof(got) && !ua_read(client->memory, got, BUF, bytes));
  same_content(got, bytes, seed);
  close_handle(h);
}
static uint32_t w32_open_error(const char *path)
{
  uint32_t error, h = w32_open(path, 0x80000000u, 3, &error);
  if (h) close_handle(h);
  return error;
}
static struct ciuki_w32_file_info find_info(const char *pattern)
{
  put_path(USER, pattern);
  struct ciuki_w32_file_args a = {.action = W32_F_FIRST, .path = USER, .buffer = USER2, .bytes = sizeof(struct ciuki_w32_file_info)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error);
  struct ciuki_w32_file_info f; CHECK(!ua_read(client->memory, &f, USER2, sizeof(f)));
  close_handle(a.result);
  return f;
}
/* Call 98 reaches the native syscall dispatcher, which links the media
 * controls (media_dev.c); this fixture has no storage stack behind them. */
int storage_floppy_copy(struct storage *s, struct ciuki_floppy_image *i, storage_floppy_copy_fn f, void *a, bool w)
{ (void)s; (void)i; (void)f; (void)a; (void)w; return -ENODEV; }
int storage_format_removable(struct storage *s, struct ciuki_media_format *f, bool x) { (void)s; (void)f; (void)x; return -ENODEV; }
int storage_format_status(struct storage *s, struct ciuki_media_format_status *f, bool c) { (void)s; (void)f; (void)c; return -ENODEV; }
int storage_defrag(struct storage *s, struct ciuki_media_defrag *d, bool x) { (void)s; (void)d; (void)x; return -ENODEV; }
int storage_convert(struct storage *s, struct ciuki_media_convert *c, bool x) { (void)s; (void)c; (void)x; return -ENODEV; }
static int native_link(const char *path, struct ciuki_file_link *out)
{
  put_path(USER, path);
  *out = (struct ciuki_file_link){.version = CIUKI_FILE_INFO_VERSION, .size = sizeof(*out), .operation = CIUKI_FILE_INFO_LINK};
  CHECK(!ua_write(client->memory, BUF, out, sizeof(*out)));
  int e = call(CIUKI_SYS_FILE_INFO, USER, BUF, sizeof(*out), 0, 0);
  if (!e) CHECK(!ua_read(client->memory, out, BUF, sizeof(*out)));
  return e;
}
static int native_read(const char *path, uint32_t bytes, unsigned seed)
{
  int fd = file_open(client, path, O_RDONLY, 0);
  if (fd < 0) return fd;
  static uint8_t got[4096]; int n = io(fd, got, sizeof(got), false, false, 0);
  CHECK(n == (int)bytes); same_content(got, bytes, seed);
  CHECK(!file_close(client, fd));
  return 0;
}
/* ---- fx-w32files (docs/directives/fx-w32files.md) on NTFS ---------------
 * Item 1 (ntfsreparse review r1 F9): an attribute-only handle on an EFS file
 * or a link (FILE_FLAG_OPEN_REPARSE_POINT) opens the object itself, with
 * FILE_WRITE_ATTRIBUTES its times change (Microsoft Learn CreateFileW: access
 * 0 "can query certain metadata ... without accessing that file";
 * SetFileTime: FILE_WRITE_ATTRIBUTES); never its content; a read-only mount
 * refuses the attribute writes. Item 5 (review F8): the current directory
 * entered through a junction keeps its text (Windows
 * RTL_USER_PROCESS_PARAMETERS CurrentDirectory.DosPath; legacy vfs.c
 * chdir_link). */
static uint32_t w32f_ntfs_times(uint32_t h, uint16_t date)
{
  struct ciuki_w32_file_info t = {0};
  t.write_date = date; t.write_time = 0x6000;
  CHECK(!ua_write(client->memory, BUF, &t, sizeof(t)));
  struct ciuki_w32_file_args a = {.action = W32_F_TIMES, .handle = h, .buffer = BUF, .bytes = sizeof(t), .flags = 4};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static uint32_t w32f_ntfs_read(uint32_t h)
{
  struct ciuki_w32_file_args a = {.action = W32_F_READ, .handle = h, .buffer = BUF, .bytes = 16};
  CHECK(!w32_file_call(client_thread, &a));
  return a.error;
}
static const char *w32f_cwd(void)
{
  static char text[FS_PATH_BYTES];
  struct ciuki_w32_file_args a = {.action = W32_F_CWD, .buffer = BUF, .bytes = sizeof(text)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result <= sizeof(text));
  CHECK(!ua_read(client->memory, text, BUF, a.result));
  return text;
}
static const char *w32f_full(const char *path)
{
  static char text[FS_PATH_BYTES];
  put_path(USER, path);
  struct ciuki_w32_file_args a = {.action = W32_F_FULLPATH, .path = USER, .buffer = BUF, .bytes = sizeof(text)};
  CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result <= sizeof(text));
  CHECK(!ua_read(client->memory, text, BUF, a.result));
  return text;
}
static void w32files_entry_handles(void)
{
  uint32_t error;
  /* An EFS file without its key: attribute-only, then FILE_WRITE_ATTRIBUTES. */
  uint32_t h = w32_open_flags("E:\\Opaque\\secret.doc", 0x00100080u, 3, 0, &error); CHECK(!error && h);
  struct ciuki_w32_file_info f = handle_info(h);
  CHECK((f.attributes & 0x4000) && f.size_low == 30000);
  CHECK(w32f_ntfs_read(h) == 5 && w32_write(h, "x", 1) == 5 && w32f_ntfs_times(h, 0x5021) == 5);
  close_handle(h);
  h = w32_open_flags("E:\\Opaque\\secret.doc", 0x00100180u, 3, 0, &error); CHECK(!error && h);
  CHECK(!w32f_ntfs_times(h, 0x5021));
  CHECK(w32f_ntfs_read(h) == 5 && w32_write(h, "x", 1) == 5 && w32_handle(W32_F_TRUNCATE, h) == 5);
  close_handle(h);
  CHECK(find_info("E:\\Opaque\\secret.doc").write_date == 0x5021);
  CHECK((path_attributes("E:\\Opaque\\secret.doc") & 0x4000));
  /* Its content stays closed: data access is refused (ERROR_NOT_SUPPORTED,
   * as before), FILE_FLAG_OPEN_REPARSE_POINT or not. */
  CHECK(!w32_open_flags("E:\\Opaque\\secret.doc", 0x80000000u | 0x00100080u, 3, 0, &error) && error == 50);
  CHECK(!w32_open_flags("E:\\Opaque\\secret.doc", 0x80000000u | 0x00100080u, 3, 0x00200000u, &error) && error == 50);
  CHECK(!w32_open_flags("E:\\Opaque\\secret.doc", 0x00000001u, 3, 0, &error) && error == 50);
  CHECK(!w32_open_flags("E:\\Opaque\\secret.doc", 0x40000000u, 3, 0, &error) && error);
  CHECK(!w32_open_flags("E:\\Opaque\\secret.doc", 0x00100180u, 2, 0, &error) && error == 5); /* no truncation */
  /* A symbolic link itself (FILE_FLAG_OPEN_REPARSE_POINT): its times, not
   * its target's; without the flag the target is opened. */
  uint16_t target_date = find_info("E:\\Target\\kept*").write_date;
  h = w32_open_flags("E:\\abs.txt", 0x00100180u, 3, 0x00200000u, &error); CHECK(!error && h);
  CHECK((handle_info(h).attributes & 0x400) && !w32f_ntfs_times(h, 0x5022) && w32_write(h, "x", 1) == 5);
  close_handle(h);
  CHECK(find_info("E:\\abs.t*").write_date == 0x5022 && find_info("E:\\Target\\kept*").write_date == target_date);
  h = w32_open_flags("E:\\abs.txt", 0x00100080u, 3, 0, &error); CHECK(!error && h);
  CHECK(handle_info(h).size_low == 700 && w32f_ntfs_read(h) == 5); close_handle(h);
  /* A junction (a folder: FILE_FLAG_BACKUP_SEMANTICS too) with GENERIC_WRITE:
   * the folder write classes reach its attributes only. */
  h = w32_open_flags("E:\\Junction", 0x40000000u | 0x00100080u, 3, 0x02200000u, &error); CHECK(!error && h);
  CHECK((handle_info(h).attributes & 0x410) == 0x410 && !w32f_ntfs_times(h, 0x5023));
  close_handle(h);
  CHECK(find_info("E:\\Junc*").write_date == 0x5023 && find_info("E:\\Target").write_date != 0x5023);
  /* No escalation: a read-only mount refuses every attribute write class
   * (an attribute-only handle still opens); user space never names
   * PX_O_ENTRY or PX_O_META (file_open_flags refuses unknown bits). */
  ntfs.writable = false;
  CHECK(!w32_open_flags("E:\\Opaque\\secret.doc", 0x00100180u, 3, 0, &error) && error == 5);
  CHECK(!w32_open_flags("E:\\abs.txt", 0x00100180u, 3, 0x00200000u, &error) && error == 5);
  CHECK(!w32_open_flags("E:\\Target\\kept.txt", 0x00100100u, 3, 0, &error) && error == 5);
  h = w32_open_flags("E:\\Opaque\\secret.doc", 0x00100080u, 3, 0, &error); CHECK(!error && h); close_handle(h);
  ntfs.writable = true;
  CHECK(file_open(client, "/mnt/e/abs.txt", O_RDONLY | PX_O_ENTRY, 0) == -EINVAL);
  CHECK(file_open(client, "/mnt/e/Opaque/secret.doc", O_RDONLY | PX_O_META, 0) == -EINVAL);
  CHECK(file_open(client, "/mnt/e/Opaque/secret.doc", O_RDONLY, 0) == -EOPNOTSUPP);
  puts("PASS fx-w32files item 1 NTFS: attribute-only and FILE_WRITE_ATTRIBUTES handles on an EFS file and on links (SetFileTime on the object itself), content refused, read-only mount refused, no user PX_O_ENTRY/PX_O_META");
}
static void w32files_logical_cwd(void)
{
  CHECK(!path_request("E:\\Junction", W32_F_CHDIR));
  CHECK(!strcmp(w32f_cwd(), "E:\\Junction"));
  w32_read_kept("kept.txt", 700, 5);
  w32_read_kept("Sub\\deep.txt", 300, 6);
  CHECK(!path_request("Sub", W32_F_CHDIR) && !strcmp(w32f_cwd(), "E:\\Junction\\Sub"));
  CHECK(!path_request("..", W32_F_CHDIR) && !strcmp(w32f_cwd(), "E:\\Junction"));
  /* A junction to another letter: the drive stays E:, ".." is E:\. */
  CHECK(!path_request("E:\\ToC", W32_F_CHDIR) && !strcmp(w32f_cwd(), "E:\\ToC"));
  w32_read_kept("far.txt", 900, 9);
  CHECK(!strcmp(w32f_full("far.txt"), "E:\\ToC\\far.txt"));
  CHECK(!strcmp(w32f_full("..\\x"), "E:\\x") && !strcmp(w32f_full("\\x"), "E:\\x"));
  CHECK(!strcmp(w32f_full("C:x"), "C:\\x"));
  /* Another drive keeps E:'s text for E:-relative names. */
  CHECK(!path_request("C:\\Fixture dir", W32_F_CHDIR) && !strcmp(w32f_cwd(), "C:\\Fixture dir"));
  CHECK(!strcmp(w32f_full("E:far.txt"), "E:\\ToC\\far.txt"));
  w32_read_kept("E:far.txt", 900, 9);
  CHECK(!path_request("E:", W32_F_CHDIR) && !strcmp(w32f_cwd(), "E:\\ToC"));
  CHECK(!path_request("..", W32_F_CHDIR) && !strcmp(w32f_cwd(), "E:\\"));
  /* A folder reached without a link: its own path. */
  CHECK(!path_request("E:\\Target", W32_F_CHDIR) && !strcmp(w32f_cwd(), "E:\\Target"));
  CHECK(!path_request("C:\\", W32_F_CHDIR) && !strcmp(w32f_cwd(), "C:\\"));
  for (unsigned d = 0; d < 26; d++) {
    struct w32_cwd_text *text = client->w32->cwd_text[d];
    client->w32->cwd_text[d] = 0;
    if (text) { px_release(text->node); w32_free(text, sizeof(*text)); }
    if (client->w32->drive_cwd[d]) { px_release(client->w32->drive_cwd[d]); client->w32->drive_cwd[d] = 0; }
  }
  puts("PASS fx-w32files item 5 current directory through a junction: GetCurrentDirectory, relative names, \"..\" and drive-relative names keep the logical text");
}
static int reparse_phase(void)
{
  /* The C: side of E:\ToC and E:\SysLink. */
  uint32_t error, h = w32_open("C:\\Fixture dir\\far.txt", 0x40000000u, 1, &error); CHECK(!error && h);
  static uint8_t far[900]; for (uint32_t i = 0; i < sizeof(far); i++) far[i] = pattern_byte(i, 9);
  CHECK(!w32_write(h, far, sizeof(far))); close_handle(h);
  /* CreateFile follows junctions and symbolic links: absolute, relative, a
   * relative "..", a folder link, a junction to another volume. */
  w32_read_kept("E:\\Junction\\kept.txt", 700, 5);
  w32_read_kept("E:\\Junction\\Sub\\deep.txt", 300, 6);
  w32_read_kept("E:\\abs.txt", 700, 5);
  w32_read_kept("E:\\rel.txt", 700, 5);
  w32_read_kept("E:\\Target\\Sub\\up.txt", 700, 5);
  w32_read_kept("E:\\SubLink\\deep.txt", 300, 6);
  w32_read_kept("E:\\ToC\\far.txt", 900, 9);
  /* 63 reparse points resolve, the 64th and a loop are
   * ERROR_CANT_RESOLVE_FILENAME; a target on a letter nothing is mounted on
   * is ERROR_PATH_NOT_FOUND. */
  w32_read_kept("E:\\c01\\kept.txt", 700, 5);
  CHECK(w32_open_error("E:\\c00\\kept.txt") == 1921);
  CHECK(w32_open_error("E:\\Loop1\\kept.txt") == 1921);
  CHECK(w32_open_error("E:\\Loop1") == 1921);
  CHECK(w32_open_error("E:\\Gone\\kept.txt") == 3);
  CHECK(path_request("E:\\Loop1\\kept.txt", W32_F_STAT) == 1921);
  /* GetFileAttributes names the link; FindFirstFile reports the tag in
   * dwReserved0 (FIND_FIRST_EX: kernel32 copies reparse_tag there). */
  CHECK((path_attributes("E:\\Junction") & 0x410) == 0x410);
  CHECK((path_attributes("E:\\abs.txt") & 0x410) == 0x400);
  CHECK((path_attributes("E:\\Loop1") & 0x410) == 0x410);
  CHECK(!(path_attributes("E:\\Junction\\kept.txt") & 0x400));
  struct ciuki_w32_file_info f = find_info("E:\\Junc*");
  CHECK((f.attributes & 0x400) && f.reparse_tag == 0xA0000003u);
  f = find_info("E:\\abs.t*"); CHECK((f.attributes & 0x400) && f.reparse_tag == 0xA000000Cu);
  f = find_info("E:\\Odd"); CHECK((f.attributes & 0x400) && f.reparse_tag == 0x80000017u);
  f = find_info("E:\\Junction\\kept*"); CHECK(!(f.attributes & 0x400) && !f.reparse_tag);
  f = find_info("E:\\Junction\\*.txt"); CHECK(f.size_low == 700);  /* a search inside lists the target */
  CHECK(w32_open_error("E:\\Odd\\x") == 50 || w32_open_error("E:\\Odd\\x") == 3);
  /* FILE_FLAG_OPEN_REPARSE_POINT opens the link itself (with
   * FILE_FLAG_BACKUP_SEMANTICS for a folder), even a loop; it is not
   * written through. */
  h = w32_open_flags("E:\\Junction", 0x80000000u, 3, 0x02200000u, &error); CHECK(!error && h);
  CHECK((handle_info(h).attributes & 0x410) == 0x410); close_handle(h);
  h = w32_open_flags("E:\\Loop1", 0x80000000u, 3, 0x02200000u, &error); CHECK(!error && h);
  CHECK(handle_info(h).attributes & 0x400); close_handle(h);
  h = w32_open_flags("E:\\abs.txt", 0x80000000u, 3, 0x00200000u, &error); CHECK(!error && h);
  f = handle_info(h); CHECK((f.attributes & 0x400) && f.size_low != 700); close_handle(h);
  h = w32_open_flags("E:\\abs.txt", 0x40000000u, 3, 0x00200000u, &error); CHECK(error == 5 && !h);
  h = w32_open_flags("E:\\Target\\kept.txt", 0x80000000u, 3, 0x00200000u, &error); /* not a link: the file */
  CHECK(!error && h && handle_info(h).size_low == 700); close_handle(h);
  /* Access is checked at the target: C:\System stays closed to Win32 writes
   * through E:\SysLink; a read-only target stays read-only. */
  h = w32_open("E:\\SysLink\\x.dll", 0x40000000u, 2, &error); CHECK(error == 5 && !h);
  CHECK(path_request("E:\\SysLink\\New", W32_F_MKDIR) == 5);
  /* Writes through a junction land in the target. */
  h = w32_open("E:\\Junction\\written.txt", 0x40000000u, 1, &error); CHECK(!error && h);
  CHECK(!w32_write(h, far, 100)); close_handle(h);
  CHECK(path_attributes("E:\\Target\\written.txt") & 0x20);
  CHECK(!path_request("E:\\Junction\\written.txt", W32_F_DELETE));
  CHECK(path_request("E:\\Target\\written.txt", W32_F_STAT) == 2);
  /* The native API: open through links under /mnt/e, ELOOP, ENOENT, and
   * call 98 CIUKI_FILE_INFO_LINK. */
  CHECK(!native_read("/mnt/e/Junction/kept.txt", 700, 5));
  CHECK(!native_read("/mnt/e/rel.txt", 700, 5));
  CHECK(!native_read("/mnt/e/ToC/far.txt", 900, 9));
  CHECK(!native_read("/mnt/e/c01/kept.txt", 700, 5));
  CHECK(native_read("/mnt/e/c00/kept.txt", 0, 0) == -ELOOP);
  CHECK(native_read("/mnt/e/Loop1/kept.txt", 0, 0) == -ELOOP);
  CHECK(native_read("/mnt/e/Gone/kept.txt", 0, 0) == -ENOENT);
  struct ciuki_file_link link;
  CHECK(!native_link("/mnt/e/Junction", &link));
  CHECK(link.tag == 0xA0000003u && link.kind == CIUKI_LINK_JUNCTION && link.flags == CIUKI_LINK_REACHABLE);
  CHECK(!strcmp(link.target, "E:\\Target") && !strcmp(link.path, "/mnt/e/Target"));
  CHECK(!native_link("/mnt/e/rel.txt", &link));
  CHECK(link.tag == 0xA000000Cu && link.kind == CIUKI_LINK_SYMBOLIC &&
        link.flags == (CIUKI_LINK_RELATIVE | CIUKI_LINK_REACHABLE));
  CHECK(!strcmp(link.target, "Target\\kept.txt") && !strcmp(link.path, "/mnt/e/Target/kept.txt"));
  CHECK(!native_link("/mnt/e/ToC", &link) && !strcmp(link.path, "/Fixture dir"));
  CHECK(!native_link("/mnt/e/Gone", &link) && !(link.flags & CIUKI_LINK_REACHABLE) && !link.path[0]);
  CHECK(!native_link("/mnt/e/Loop1", &link) && !(link.flags & CIUKI_LINK_REACHABLE));
  CHECK(!native_link("/mnt/e/Odd", &link) && link.kind == CIUKI_LINK_OTHER && link.tag == 0x80000017u);
  CHECK(native_link("/mnt/e/Target", &link) == -EINVAL);
  CHECK(native_link("/mnt/e/Absent", &link) == -ENOENT);
  puts("PASS fx-ntfsreparse native open through links, ELOOP after 63 reparse points, call 98 CIUKI_FILE_INFO_LINK");
  /* Review L9 (EOPNOTSUPP on 25273361b): SetFileAttributes acts on the name
   * itself (Microsoft Learn "Symbolic Link Effects on File Systems
   * Functions"), an EFS file (fx-ntfsbeta's fixture under E:\Opaque), a
   * junction or a symbolic link, so a read-only one can be made deletable;
   * call 98 GET reports their times and size and SET changes their
   * attributes and times, never opening their content. */
  CHECK(!w32_attr("E:\\Opaque\\secret.doc", 0x21));
  CHECK((path_attributes("E:\\Opaque\\secret.doc") & 0x4021) == 0x4021);
  CHECK(path_request("E:\\Opaque\\secret.doc", W32_F_DELETE) == 5);
  CHECK(!w32_attr("E:\\Opaque\\secret.doc", 0x20));
  CHECK(!w32_attr("E:\\Junction", 0x01));
  CHECK((path_attributes("E:\\Junction") & 0x411) == 0x411 && !(path_attributes("E:\\Target") & 0x01));
  CHECK(!w32_attr("E:\\Junction", 0));
  CHECK(!w32_attr("E:\\abs.txt", 0x21));
  CHECK((path_attributes("E:\\abs.txt") & 0x401) == 0x401 && !(path_attributes("E:\\Target\\kept.txt") & 0x01));
  CHECK(!w32_attr("E:\\abs.txt", 0x20));
  static const char *const named[] = {"/mnt/e/Opaque/secret.doc", "/mnt/e/Junction", "/mnt/e/abs.txt"};
  for (unsigned i = 0; i < 3; i++) {
    struct ciuki_file_info fi;
    CHECK(!info_get(named[i], &fi) && (fi.mask & CIUKI_FILE_INFO_MODIFIED) && (fi.mask & CIUKI_FILE_INFO_CREATED) &&
          fi.modified > 946684800 && (!i || (fi.attributes & CIUKI_FILE_ATTRIBUTE_REPARSE_POINT)));
    if (!i) CHECK(fi.file_size == 30000);
    fi.modified = 946684800 + (int64_t)i * 86400; fi.attributes = CIUKI_ATTR_HIDDEN | (i == 1 ? CIUKI_ATTR_DIRECTORY : 0);
    CHECK(!info_set(named[i], CIUKI_FILE_INFO_MODIFIED | CIUKI_FILE_INFO_ATTRIBUTES, fi));
    CHECK(!info_get(named[i], &fi) && fi.modified == 946684800 + (int64_t)i * 86400 && (fi.attributes & CIUKI_ATTR_HIDDEN));
    fi.attributes = i == 1 ? CIUKI_ATTR_DIRECTORY : CIUKI_ATTR_ARCHIVE;
    CHECK(!info_set(named[i], CIUKI_FILE_INFO_ATTRIBUTES, fi));
  }
  struct ciuki_file_info kept; CHECK(!info_get("/mnt/e/Target/kept.txt", &kept) && kept.modified != 946684800 + 2 * 86400);
  CHECK(!(path_attributes("E:\\Target") & 0x02));
  puts("PASS fx-ntfsreparse review L9 SetFileAttributes and call 98 GET/SET of an EFS file, a junction and a symbolic link");
  /* Review L10 (on 25273361b the whole folder was refused, 50): a folder with
   * "Encrypt contents" (FILE_ATTRIBUTE_ENCRYPTED on a directory) is listed
   * and entered, its plain files read; a file created inside is plain (a
   * recorded deviation: Windows would encrypt it with the user's key). */
  CHECK((path_attributes("E:\\Secret folder") & 0x4010) == 0x4010);
  CHECK(find_info("E:\\Secret folder\\*.txt").size_low == 400);
  w32_read_kept("E:\\Secret folder\\plain.txt", 400, 7);
  h = w32_open("E:\\Secret folder\\new.txt", 0x40000000u, 1, &error); CHECK(!error && h);
  CHECK(!w32_write(h, far, 50)); close_handle(h);
  CHECK(!(path_attributes("E:\\Secret folder\\new.txt") & 0x4000));
  CHECK(!native_read("/mnt/e/Secret folder/plain.txt", 400, 7));
  puts("PASS fx-ntfsreparse review L10 a folder with Encrypt contents listed, entered and written");
  w32files_entry_handles();
  w32files_logical_cwd();
  /* MoveFile, DeleteFile and RemoveDirectory act on the link, never on its
   * target. */
  CHECK(!w32_move("E:\\rel.txt", "E:\\Moved link.txt"));
  w32_read_kept("E:\\Moved link.txt", 700, 5);
  CHECK(!path_request("E:\\abs.txt", W32_F_DELETE));
  CHECK(path_request("E:\\Junction", W32_F_DELETE) == 5);
  CHECK(!path_request("E:\\Junction", W32_F_RMDIR));
  CHECK(path_request("E:\\Junction", W32_F_STAT) == 2);
  CHECK(!path_request("E:\\Loop1", W32_F_RMDIR));
  w32_read_kept("E:\\Target\\kept.txt", 700, 5);
  w32_read_kept("C:\\Fixture dir\\far.txt", 900, 9);
  puts("PASS fx-ntfsreparse Win32 CreateFile/FindFirstFile/GetFileAttributes/FILE_FLAG_OPEN_REPARSE_POINT/MoveFile/DeleteFile/RemoveDirectory through junctions and symbolic links");
  CHECK(!vfs_detach(&vfs, 4)); CHECK(!ntfs.mounted);
  return 0;
}

int main(int argc, char **argv)
{
  CHECK(argc == 3 || (argc == 4 && !strcmp(argv[3], "reparse")));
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
  if (argc == 4) return reparse_phase();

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
  /* fx-ntfsbeta: $Volume's label (UTF-8 here) and the volume's FILE_* flags:
   * case-preserved Unicode names, FILE_FILE_COMPRESSION, not read-only. */
  CHECK(!strcmp(disk_info.label, "Ciuki Giochi \xc3\xa8") && disk_info.filesystem_flags == 0x16u);
  /* fx-ntfsbeta round 2: SetVolumeLabel / LABEL on NTFS. The media label
   * request (media_dev.c media_label: its checks, then label_apply, the code
   * behind MEDIA_GET/SET_LABEL) through fs_ro to the NTFS write engine; the
   * new label reaches GetVolumeInformation (W32_F_DISK) at once, in UTF-8
   * with its case, up to 32 UTF-16 units (Microsoft's label command and
   * SetVolumeLabelW; a character above U+FFFF counts two). The 160-byte
   * record carries the whole label, the 32-byte one its first 11 bytes at
   * a whole character. Fails on 1254b3c26 (no NTFS label writer: EROFS). */
  {
    static const char thirty_two[] = "Giochi \xc3\xa8 \xf0\x9f\x90\xb6 \xe6\x97\xa5\xe6\x9c\xac 0123456789abcdefg";
    struct ciuki_media_label l = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(l), .drive = 4};
    CHECK(!label_apply(&vfs, &l, 0, 0, 0) && !l.flags && !strcmp(l.long_label, "Ciuki Giochi \xc3\xa8") &&
          !strcmp(l.label, "Ciuki Gioch"));
    CHECK(!label_apply(&vfs, &l, 0, thirty_two, -EINVAL) && !strcmp(l.long_label, thirty_two) && !strcmp(ntfs.volume_label, thirty_two));
    CHECK(!disk_request("E:\\", &disk_info) && !strcmp(disk_info.label, thirty_two));
    /* 33 units, a control character, broken UTF-8: EINVAL, the label stays. */
    CHECK(label_apply(&vfs, &l, 0, "Giochi \xc3\xa8 \xf0\x9f\x90\xb6 \xe6\x97\xa5\xe6\x9c\xac 0123456789abcdefgh", -EINVAL) == -EINVAL);
    CHECK(label_apply(&vfs, &l, 0, "tab\there", -EINVAL) == -EINVAL && label_apply(&vfs, &l, 0, "bad \xc3", -EINVAL) == -EINVAL);
    CHECK(label_apply(&vfs, &l, 0, "\xed\xa0\x80", -EINVAL) == -EINVAL);   /* an encoded surrogate */
    CHECK(!disk_request("E:\\", &disk_info) && !strcmp(disk_info.label, thirty_two));
    /* Case is kept (FAT upper-cases); a label FAT also accepts goes to NTFS as typed. */
    char padded[11]; CHECK(!media_label_encode("data disk", padded));
    CHECK(!label_apply(&vfs, &l, padded, "data disk", 0) && !strcmp(ntfs.volume_label, "data disk"));
    CHECK(!label_apply(&vfs, &l, 0, "", 0) && !ntfs.volume_label[0] && !l.long_label[0] && !l.label[0]);
    CHECK(!disk_request("E:\\", &disk_info) && !disk_info.label[0]);
    /* A read-only NTFS volume: GET says so, SET is EROFS. */
    ntfs.writable = false;
    l.flags = 0; CHECK(!label_apply(&vfs, &l, 0, 0, 0) && l.flags == CIUKI_MEDIA_LABEL_READ_ONLY);
    CHECK(label_apply(&vfs, &l, 0, "nope", -EINVAL) == -EROFS);
    ntfs.writable = true;
    /* The request's checks: the 160-byte record sets long_label only with
     * CIUKI_MEDIA_LABEL_LONG, which must be NUL-terminated; GET takes no flags;
     * the 32-byte record is still accepted (then: no storage here). */
    struct ciuki_media_label q = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(q), .drive = 4, .flags = CIUKI_MEDIA_LABEL_LONG};
    memset(q.long_label, 'x', sizeof(q.long_label));
    CHECK(!ua_write(client->memory, USER2, &q, sizeof(q)));
    CHECK(media_label(client, client->subject, NULL, MEDIA_SET_LABEL, USER2, sizeof(q)) == -EINVAL);
    CHECK(media_label(client, client->subject, NULL, MEDIA_GET_LABEL, USER2, sizeof(q)) == -EINVAL);
    q.long_label[127] = 0; CHECK(!ua_write(client->memory, USER2, &q, sizeof(q)));
    CHECK(media_label(client, client->subject, NULL, MEDIA_SET_LABEL, USER2, sizeof(q)) == -ENOENT);
    q.flags = 4; CHECK(!ua_write(client->memory, USER2, &q, sizeof(q)));
    CHECK(media_label(client, client->subject, NULL, MEDIA_SET_LABEL, USER2, sizeof(q)) == -EINVAL);
    q.flags = 0; q.size = CIUKI_MEDIA_LABEL_V1_SIZE; CHECK(!ua_write(client->memory, USER2, &q, CIUKI_MEDIA_LABEL_V1_SIZE));
    CHECK(media_label(client, client->subject, NULL, MEDIA_GET_LABEL, USER2, CIUKI_MEDIA_LABEL_V1_SIZE) == -ENOENT);
    CHECK(media_label(client, client->subject, NULL, MEDIA_GET_LABEL, USER2, 96) == -EINVAL);
    /* The label the caller checks with ntfs-3g's ntfslabel. */
    CHECK(!label_apply(&vfs, &l, 0, "CiukiOS \xf0\x9f\x90\xb6 Giochi \xc3\xa8", -EINVAL));
    puts("PASS fx-ntfsbeta round 2 Win32 NTFS SetVolumeLabel: 32 UTF-16 units, case, refusals, read-only, v1/v2 records");
  }
  puts("PASS fx-ntfsbeta Win32 NTFS volume label and filesystem flags");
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
  /* fx-ntfswrite round 4: FSCTL_SET_COMPRESSION / FSCTL_GET_COMPRESSION on a
   * handle (MS-FSA 2.1.5.10.30/2.1.5.10.9), FILE_ATTRIBUTE_COMPRESSED and
   * _SPARSE_FILE in GetFileAttributes(Ex), GetFileInformationByHandle and
   * FindFirstFile, GetCompressedFileSize; ERROR_INVALID_FUNCTION on FAT. */
  {
    CHECK(!path_request("E:\\Games\\Packed", W32_F_MKDIR));
    uint32_t ph = w32_open("E:\\Games\\Packed\\text.bin", 0xc0000000u, 1, &error); CHECK(!error && ph);
    static uint8_t text[300000];
    static const char phrase[] = "CiukiOS compresses NTFS files as Windows XP does. ";
    for (uint32_t i = 0; i < sizeof(text); i++) text[i] = (uint8_t)phrase[i % (sizeof(phrase) - 1)];
    for (uint32_t at = 0; at < sizeof(text); at += 60000) CHECK(!w32_write(ph, text + at, 60000));
    uint32_t state = 9;
    CHECK(!test_fsctl(ph, W32_FSCTL_GET_COMPRESSION, 0, &state) && state == W32_COMPRESSION_FORMAT_NONE);
    CHECK(!(path_attributes("E:\\Games\\Packed\\text.bin") & 0x800));
    CHECK(compressed_size("E:\\Games\\Packed\\text.bin", &error) == sizeof(text) && !error);
    CHECK(!test_fsctl(ph, W32_FSCTL_SET_COMPRESSION, W32_COMPRESSION_FORMAT_DEFAULT, 0));
    CHECK(!test_fsctl(ph, W32_FSCTL_GET_COMPRESSION, 0, &state) && state == W32_COMPRESSION_FORMAT_LZNT1);
    CHECK((path_attributes("E:\\Games\\Packed\\text.bin") & 0x880) == 0x800);   /* no NORMAL beside it */
    CHECK(find_attributes("E:\\Games\\Packed\\*.bin") & 0x800);
    CHECK(handle_info(ph).attributes & 0x800);
    uint64_t packed = compressed_size("E:\\Games\\Packed\\text.bin", &error);
    CHECK(!error && packed && packed < sizeof(text) / 4 && !(packed % 4096));
    /* The file reads the same through the handle. */
    struct ciuki_w32_file_args r = {.action = W32_F_READ, .handle = ph, .buffer = BUF, .bytes = 4096, .low = 123456, .flags = 0x10000};
    CHECK(!w32_file_call(client_thread, &r) && !r.error && r.result == 4096);
    uint8_t got[4096]; CHECK(!ua_read(client->memory, got, BUF, sizeof(got)) && !memcmp(got, text + 123456, sizeof(got)));
    /* Refusals: a state outside 0-2, another control code, a handle without
     * read and write access (FILE_READ_DATA | FILE_WRITE_DATA). */
    CHECK(test_fsctl(ph, W32_FSCTL_SET_COMPRESSION, 3, 0) == 87);
    CHECK(test_fsctl(ph, 0x000900c4u /* FSCTL_SET_SPARSE */, 0, 0) == 1);
    uint32_t rh = w32_open("E:\\Games\\Packed\\text.bin", 0x80000000u, 3, &error); CHECK(!error && rh);
    CHECK(test_fsctl(rh, W32_FSCTL_SET_COMPRESSION, 0, 0) == 5);
    CHECK(!test_fsctl(rh, W32_FSCTL_GET_COMPRESSION, 0, &state) && state == W32_COMPRESSION_FORMAT_LZNT1);
    close_handle(rh);
    CHECK(test_fsctl(0x400, W32_FSCTL_GET_COMPRESSION, 0, &state) == 6);
    /* Uncompress, then compress again (ntfs-3g reads it afterwards). */
    CHECK(!test_fsctl(ph, W32_FSCTL_SET_COMPRESSION, W32_COMPRESSION_FORMAT_NONE, 0));
    CHECK(!(path_attributes("E:\\Games\\Packed\\text.bin") & 0x800));
    CHECK(compressed_size("E:\\Games\\Packed\\text.bin", &error) == sizeof(text) && !error);
    CHECK(!test_fsctl(ph, W32_FSCTL_SET_COMPRESSION, W32_COMPRESSION_FORMAT_LZNT1, 0));
    CHECK(compressed_size("E:\\Games\\Packed\\text.bin", &error) == packed && !error);
    close_handle(ph);
    /* A folder (read handle with FILE_FLAG_BACKUP_SEMANTICS): its state only;
     * files created in it afterwards are compressed. */
    struct ciuki_w32_file_args fo = {.action = W32_F_OPEN, .path = USER, .access = 0x80000000u, .share = 7,
                                     .disposition = 3, .flags = 0x02000000u};
    put_path(USER, "E:\\Games\\Packed"); CHECK(!w32_file_call(client_thread, &fo) && !fo.error && fo.result);
    CHECK(!test_fsctl(fo.result, W32_FSCTL_GET_COMPRESSION, 0, &state) && state == W32_COMPRESSION_FORMAT_NONE);
    CHECK(!test_fsctl(fo.result, W32_FSCTL_SET_COMPRESSION, W32_COMPRESSION_FORMAT_DEFAULT, 0));
    CHECK(!test_fsctl(fo.result, W32_FSCTL_GET_COMPRESSION, 0, &state) && state == W32_COMPRESSION_FORMAT_LZNT1);
    CHECK((path_attributes("E:\\Games\\Packed") & 0x810) == 0x810);
    uint32_t nh = w32_open("E:\\Games\\Packed\\new.txt", 0xc0000000u, 1, &error); CHECK(!error && nh);
    CHECK(!w32_write(nh, text, 7000)); close_handle(nh);
    CHECK(path_attributes("E:\\Games\\Packed\\new.txt") & 0x800);
    CHECK(!test_fsctl(fo.result, W32_FSCTL_SET_COMPRESSION, W32_COMPRESSION_FORMAT_NONE, 0));
    CHECK(!(path_attributes("E:\\Games\\Packed") & 0x800) && (path_attributes("E:\\Games\\Packed\\new.txt") & 0x800));
    close_handle(fo.result);
    /* A sparse file libntfs-3g wrote (the caller's fixture). */
    uint32_t sparse = path_attributes("E:\\sparse.bin");
    CHECK((sparse & 0x200) && !(sparse & 0x880));
    CHECK(find_attributes("E:\\spar*.bin") & 0x200);
    uint64_t on_disk = compressed_size("E:\\sparse.bin", &error);
    CHECK(!error && on_disk == 2 * 4096);
    /* FAT (C:) has no compression: ERROR_INVALID_FUNCTION; its size on disk is its size. */
    uint32_t ch = w32_open("C:\\round4.txt", 0xc0000000u, 1, &error); CHECK(!error && ch);
    CHECK(!w32_write(ch, text, 5000));
    CHECK(test_fsctl(ch, W32_FSCTL_GET_COMPRESSION, 0, &state) == 1);
    CHECK(test_fsctl(ch, W32_FSCTL_SET_COMPRESSION, W32_COMPRESSION_FORMAT_DEFAULT, 0) == 1);
    CHECK(!(path_attributes("C:\\round4.txt") & 0x800));
    CHECK(compressed_size("C:\\round4.txt", &error) == 5000 && !error);
    close_handle(ch); CHECK(!path_request("C:\\round4.txt", W32_F_DELETE));
    CHECK(compressed_size("E:\\missing.bin", &error) == 0 && error == 2);
    puts("PASS fx-ntfswrite round 4 Win32 FSCTL_GET/SET_COMPRESSION, FILE_ATTRIBUTE_COMPRESSED/SPARSE_FILE, GetCompressedFileSize");
  }
  /* fx-ntfsbeta round 2: an EFS-encrypted file, a directory junction and a
   * file symbolic link, as Windows 2000/XP leave them (the caller's fixture:
   * the EFS flag 0x4000, IO_REPARSE_TAG_MOUNT_POINT, IO_REPARSE_TAG_SYMLINK).
   * Listed with FILE_ATTRIBUTE_ENCRYPTED / _REPARSE_POINT and never opened
   * for their content, they are renamed with MoveFile and deleted with
   * DeleteFile (the file, the symbolic link, not its target) and
   * RemoveDirectory (the junction, its target kept), as Windows does without
   * the key or the target (Microsoft Learn: RemoveDirectoryW removes a
   * junction; DeleteFileW deletes a symbolic link, not its target). Fails on
   * 1254b3c26: every name operation stopped at the entry the NTFS library
   * does not open. */
  {
    CHECK(path_attributes("E:\\Opaque\\secret.doc") & 0x4000);
    CHECK((path_attributes("E:\\Opaque\\Junction") & 0x410) == 0x410);
    CHECK((path_attributes("E:\\Opaque\\link.txt") & 0x410) == 0x400);
    CHECK(find_attributes("E:\\Opaque\\Junc*") & 0x400);
    uint32_t refused = 0;
    CHECK(!w32_open("E:\\Opaque\\secret.doc", 0x80000000u, 3, &refused) && refused);   /* its content: no key */
    CHECK(!w32_move("E:\\Opaque\\secret.doc", "E:\\Opaque\\Target\\Renamed secret.doc"));
    CHECK(!w32_move("E:\\Opaque\\link.txt", "E:\\Opaque\\Renamed link.txt"));
    CHECK(!w32_move("E:\\Opaque\\Junction", "E:\\Opaque\\Renamed Junction"));
    CHECK(path_request("E:\\Opaque\\secret.doc", W32_F_STAT) == 2 && path_request("E:\\Opaque\\Junction", W32_F_STAT) == 2);
    CHECK(path_attributes("E:\\Opaque\\Target\\Renamed secret.doc") & 0x4000);
    CHECK((path_attributes("E:\\Opaque\\Renamed Junction") & 0x410) == 0x410);
    CHECK((path_attributes("E:\\Opaque\\Renamed link.txt") & 0x410) == 0x400);
    /* A name that exists is ERROR_ALREADY_EXISTS for MoveFile, the entry found without opening it. */
    CHECK(w32_move("E:\\Opaque\\Target\\kept.txt", "E:\\Opaque\\Renamed link.txt") == 183);
    CHECK(path_request("E:\\Opaque\\Renamed Junction", W32_F_DELETE) == 5);   /* DeleteFile on a folder */
    CHECK(!path_request("E:\\Opaque\\Target\\Renamed secret.doc", W32_F_DELETE));
    CHECK(!path_request("E:\\Opaque\\Renamed link.txt", W32_F_DELETE));
    CHECK(!path_request("E:\\Opaque\\Renamed Junction", W32_F_RMDIR));
    CHECK(path_request("E:\\Opaque\\Renamed Junction", W32_F_STAT) == 2);
    /* The targets are untouched. */
    uint32_t kh = w32_open("E:\\Opaque\\Target\\kept.txt", 0x80000000u, 3, &refused); CHECK(!refused && kh);
    CHECK(handle_info(kh).size_low == 700); close_handle(kh);
    CHECK(!path_request("E:\\Opaque\\Target\\kept.txt", W32_F_DELETE) && !path_request("E:\\Opaque\\Target", W32_F_RMDIR));
    CHECK(!path_request("E:\\Opaque", W32_F_RMDIR));
    puts("PASS fx-ntfsbeta round 2 Win32 EFS file, junction and symbolic link: attributes, MoveFile, DeleteFile, RemoveDirectory");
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

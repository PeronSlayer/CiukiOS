/* Exact facade/transport tests on a low-address host thread stack, so the
 * production 32-bit copied pointers retain their meaning on a 64-bit host.
 * This is a mock transport, complemented by kernel32_files.c's real VFS.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
/* Keep the personality ABI before libc, which supplies the host mmap macros. */
// clang-format off
#include <w32/kernel32.h>
#include <w32/mpr.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
// clang-format on
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "file wrapper line %u: %s\n", __LINE__, #c);             \
      abort();                                                                 \
    }                                                                          \
  } while (0)
static DWORD last_error, calls, signals, io_flags, io_bytes, io_low, io_high;
static DWORD injected_error, opened, closes, copied, stat_path, seek_method;
static int eof_read; /* fx-gtatexconv round 2: the kernel's answer to a positioned read at the end */
static int mapped_drive;
static int is5_large_volume;
static int cd_joliet;
static int cwd_unc;   /* fx-scstart: the current directory is on a share */
static DWORD network_open_error,network_auth_error,network_prompts,network_opens;
static int network_keep_error,capture_enabled,network_drive_offline;
static char network_path[778];
static DWORD network_access; /* fx-w32files: the access CreateFile sent */
static DWORD W32API network_add(HWND owner,const NETRESOURCEA *r,const char *p,const char *u,DWORD f)
{
  CHECK(!owner&&!p&&!u&&f==CONNECT_INTERACTIVE);
  CHECK(!strcmp(r->lpRemoteName,"\\\\server\\share")||!strcmp(r->lpRemoteName,"\\\\server\\laser"));
  CHECK(r->dwType==(!strcmp(r->lpRemoteName,"\\\\server\\laser")?RESOURCETYPE_PRINT:RESOURCETYPE_DISK));
  network_prompts++;if(!network_auth_error&&!network_keep_error)network_open_error=0;return network_auth_error;
}
static DWORD W32API network_restore(HWND owner,const char *drive)
{ CHECK(!owner&&!strcmp(drive,"Z:"));network_prompts++;if(!network_auth_error&&!network_keep_error){network_open_error=0;network_drive_offline=0;}return network_auth_error; }
static DWORD W32API network_connection(const char *drive,char *remote,DWORD *n)
{ if(!mapped_drive||strcmp(drive,"Z:"))return 2250;CHECK(*n>32);strcpy(remote,"\\\\server\\share");*n=15;return network_drive_offline?1201:0; }
/* fx-cfgloss round 2: KERNEL32 asks for the port's capture by its plain
 * name (LPT1-LPT3), whatever form the program used. */
static char captured_port[8];
static BOOL W32API network_capture(const char *local,char *remote,DWORD cap)
{ CHECK(!strcmp(local,"LPT1")||!strcmp(local,"LPT2")||!strcmp(local,"LPT3"));CHECK(cap>=32);strcpy(captured_port,local);
  if(!capture_enabled)return 0;strcpy(remote,"\\\\server\\laser");return 1; }
/* fx-cfgloss round 2: a console process's console (console.c is not linked). */
static int console_active;
static DWORD console_opens[2];
BOOL k32_console_active(void) { return console_active; }
HANDLE k32_console_open(int output) { console_opens[!!output]++; return (HANDLE)(uintptr_t)(output ? 0x7fffeff7u : 0x7fffeff3u); }
static DWORD stat_type_result, times_calls, attr_calls, move_calls, write_error;
extern BOOL W32API MoveFileA(const char *, const char *);
extern DWORD W32API GetFileType(HANDLE);
HANDLE W32API LoadLibraryA(const char *name)
{ return !strcmp(name,"mpr.dll")?(HANDLE)12:!strcmp(name,"gdi32.dll")?(HANDLE)16:0; }
HANDLE W32API GetModuleHandleA(const char *name){(void)name;return 0;}
void *W32API GetProcAddress(HANDLE module,const char *name)
{
  if(module==(HANDLE)12)return !strcmp(name,"WNetAddConnection3A")?(void *)network_add:!strcmp(name,"WNetRestoreConnectionA")?(void *)network_restore:!strcmp(name,"WNetGetConnectionA")?(void *)network_connection:0;
  if(module==(HANDLE)16&&!strcmp(name,"CiukiPrinterPortCaptureA"))return (void *)network_capture;
  return 0;
}
/* f5-20A: deterministic FAT-to-FILETIME stand-in (time.c is not linked). */
BOOL W32API DosDateTimeToFileTime(uint16_t date, uint16_t time, FILETIME *out) {
  out->low = date;
  out->high = time;
  return 1;
}
/* G1: the current time-zone bias stand-in (UTC; time.c is not linked). */
int64_t k32_current_bias(void) { return 0; }
extern BOOL W32API GetFileAttributesExA(const char *, DWORD, void *);
extern HANDLE W32API CreateFileW(const WCHAR *,DWORD,DWORD,SECURITY_ATTRIBUTES *,DWORD,DWORD,HANDLE);
extern BOOL W32API GetFileInformationByHandle(HANDLE, BY_HANDLE_FILE_INFORMATION *);
extern BOOL W32API GetFileSizeEx(HANDLE, int64_t *);
extern BOOL W32API SetFilePointerEx(HANDLE, int64_t, int64_t *, DWORD);
extern BOOL W32API DeviceIoControl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *,
                                   OVERLAPPED *);
extern DWORD W32API GetFinalPathNameByHandleW(HANDLE, WCHAR *, DWORD, DWORD);
static unsigned spawn_calls, spawn_failure, explicit_application;
static const char *expected_command;
static const char *expected_environment="A=B\0\0";
static DWORD expected_environment_bytes=5;
struct startup_a {
  DWORD size;
  char *reserved, *desktop, *title;
  DWORD x, y, width, height, chars_x, chars_y, fill, flags;
  uint16_t show, reserved_bytes;
  uint8_t *reserved2;
  HANDLE input, output, error;
};
struct process_info {
  HANDLE process, thread;
  DWORD pid, tid;
};
extern BOOL W32API CreateProcessA(const char *, char *, SECURITY_ATTRIBUTES *,
                                  SECURITY_ATTRIBUTES *, BOOL, DWORD, void *,
                                  const char *, struct startup_a *,
                                  struct process_info *);
char *W32API GetEnvironmentStringsA(void) {
  static char env[2];
  return env;
}
BOOL W32API FreeEnvironmentStringsA(char *p) {
  (void)p;
  return 1;
}
uint32_t w32_strlen(const char *p) { return (uint32_t)strlen(p); }
int w32_copy_string(char *out, uint32_t n, const char *p) {
  if (strlen(p) >= n)
    return 0;
  strcpy(out, p);
  return 1;
}
static struct ciuki_w32_file_info source, destination;
static unsigned char input[4] = {'d', 'a', 't', 'a'}, output[4];
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
int k32_status(int32_t s) {
  if (s < 0) {
    last_error = 87;
    return 0;
  }
  return 1;
}
void w32_diag(const char *a,const char *b,const char *c){(void)a;(void)b;(void)c;}
void *k32_alloc(DWORD bytes) {
  void *p = mmap(0, bytes, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  return p == MAP_FAILED ? 0 : p;
}
void k32_free(void *p, DWORD bytes) {
  if (p)
    CHECK(!munmap(p, bytes));
}
void *w32_copy(void *to, const void *from, ULONG n) {
  return memcpy(to, from, n);
}
BOOL W32API CloseHandle(HANDLE h) {
  CHECK(h == (HANDLE)4 || h == (HANDLE)8);
  closes++;
  return 1;
}
extern BOOL W32API CopyFileA(const char *, const char *, BOOL);
static char ntfs_label[100] = "DATA";   /* fx-ntfsbeta round 2: G:'s label */
int32_t w32_ciuki_call(void *record, uint32_t bytes) {
  (void)bytes;
  struct ciuki_w32_header *header = record;
  if (header->operation == W32_PROCESS && explicit_application) {
    /* fx-instacc round 5 (D9): lpApplicationName is sent once, exactly,
     * marked explicit (the kernel neither searches nor adds ".exe"); the
     * command line is the caller's, never split or quoted. */
    struct ciuki_w32_spawn_args *a = record;
    CHECK(a->handle_flags == (3u | W32_SPAWN_EXPLICIT_IMAGE));
    CHECK(!strcmp((char *)(uintptr_t)a->image, "tool.exe") && !strcmp((char *)(uintptr_t)a->command, "tool.exe /a b"));
    spawn_calls++;
    a->error = 2;   /* not in the current directory */
    return 0;
  }
  if (header->operation == W32_PROCESS) {
    struct ciuki_w32_spawn_args *a = record;
    /* fx-inst-engines: the image found after a split at a space reaches the
     * child quoted, the rest unchanged (Wine 10.0 get_file_name). */
    CHECK(!a->error &&
          !strcmp((char *)(uintptr_t)a->command,
                  spawn_calls ? "\"C:\\Program Files\\Tool.exe\" /a  /b" : expected_command));
    CHECK(a->inherit == 1 && a->handle_flags == 3);
    CHECK(!(a->flags&0x400)&&a->environment_bytes==expected_environment_bytes);
    CHECK(!memcmp((void *)(uintptr_t)a->environment,expected_environment,expected_environment_bytes));
    const char *candidate = (char *)(uintptr_t)a->image;
    CHECK(!strcmp(candidate,
                  spawn_calls ? "C:\\Program Files\\Tool.exe" : "C:\\Program"));
    spawn_calls++;
    if (spawn_failure) {
      a->error = spawn_failure;
      return 0;
    }
    if (spawn_calls == 1) {
      a->error = 2;
      return 0;
    }
    a->process_handle = 16;
    a->thread_handle = 20;
    a->pid = 7;
    a->tid = 8;
    return 0;
  }
  if (header->operation == W32_OBJECT) {
    struct ciuki_w32_object_args *a = record;
    CHECK(a->action == W32_OBJ_SET && a->handle == 12);
    signals++;
    return 0;
  }
  CHECK(header->operation == W32_FILE);
  struct ciuki_w32_file_args *a = record;
  calls++;
  switch (a->action) {
  case W32_F_LOCK:
  case W32_F_UNLOCK:
    io_flags=a->flags;io_bytes=a->bytes;io_low=a->low;io_high=a->high;
    CHECK(a->share==1);a->error=injected_error;break;
  case W32_F_OPEN:
    network_opens++;snprintf(network_path,sizeof(network_path),"%s",(char *)(uintptr_t)a->path);
    network_access=a->access;
    if(network_open_error){a->error=network_open_error;break;}
    a->result = opened++ ? 8 : 4;
    break;
  case W32_F_STAT:
    if (injected_error) {
      a->error = injected_error;
      break;
    }
    stat_path = a->path;
    memcpy((void *)(uintptr_t)a->buffer, &source, sizeof(source));
    if (!a->path) a->result = stat_type_result;   /* the handle's GetFileType answer */
    break;
  case W32_F_SEEK:
    seek_method = a->flags;
    io_low = a->low;
    io_high = a->high;
    a->low += 10;
    break;
  case W32_F_READ:
  case W32_F_WRITE:
    io_flags = a->flags;
    io_bytes = a->bytes;
    io_low = a->low;
    io_high = a->high;
    if (eof_read && a->action == W32_F_READ && (a->flags & 0x10000u) && a->bytes) {
      a->error = 38;   /* src/kernel/proc/win32/files.c: ERROR_HANDLE_EOF, 0 bytes */
      a->result = 0;
      break;
    }
    if (injected_error || (a->action == W32_F_WRITE && write_error)) {
      a->error = injected_error ? injected_error : write_error;
      break;
    }
    if (!opened) {
      a->result = a->bytes;
      break;
    }
    if (a->action == W32_F_READ) {
      a->result = copied ? 0 : sizeof(input);
      if (a->result)
        memcpy((void *)(uintptr_t)a->buffer, input, sizeof(input));
    } else {
      CHECK(a->bytes == sizeof(input));
      memcpy(output, (void *)(uintptr_t)a->buffer, sizeof(output));
      a->result = a->bytes;
      copied += a->bytes;
    }
    break;
  case W32_F_FLUSH:
    break;
  case W32_F_TIMES:
    times_calls++;
    CHECK(a->flags == 7 && a->handle == 8);
    memcpy(&destination, (void *)(uintptr_t)a->buffer, sizeof(destination));
    break;
  case W32_F_ATTR:
    attr_calls++;
    destination.attributes = a->flags;
    break;
  case W32_F_MOVE:
    move_calls++;
    snprintf(network_path,sizeof(network_path),"%s",(char *)(uintptr_t)a->path2);
    a->error = 17;   /* the kernel: a rename onto a device, ERROR_NOT_SAME_DEVICE */
    break;
  case W32_F_FULLPATH: {
    const char *p = (const char *)(uintptr_t)a->path;
    const char *full = strcasestr(p, "nul") ? "\\\\.\\nul" : "C:\\dir\\file.txt";
    a->result = (uint32_t)strlen(full) + 1;
    CHECK(a->bytes >= a->result);
    memcpy((void *)(uintptr_t)a->buffer, full, a->result);
    break;
  }
  case W32_F_CWD: {
    /* fx-scstart: SetVolumeLabel's NULL root is the current directory's. */
    const char *cwd = cwd_unc ? "\\\\server\\share\\dir" : "C:\\dir";
    CHECK(!a->path);
    a->result = (uint32_t)strlen(cwd) + 1;
    CHECK(a->bytes >= a->result);
    memcpy((void *)(uintptr_t)a->buffer, cwd, a->result);
    break;
  }
  case W32_F_DISK: {
    /* fx-emptydrive: the kernel's answers for C: (fixed), E: (empty CD-ROM:
     * ERROR_NOT_READY with the record copied) and F: (no drive). */
    char letter = a->path ? *(const char *)(uintptr_t)a->path : 'C';
    if (letter >= 'a' && letter <= 'z')
      letter -= 32;   /* fx-scstart: the kernel resolves the full path, drive letter upper case */
    struct ciuki_w32_disk_info info = {.drives = 0x1du | (mapped_drive ? (1u<<25) : 0), .sector_bytes = 512};
    CHECK(a->bytes == sizeof(info));
    if (a->flags==W32_DISK_DIRECTORY && a->path && strstr((const char *)(uintptr_t)a->path,"MISSING")) {
      a->error=3; break;
    }
    if (letter == 'F') { a->error = 15; break; }
    if(letter=='Z' && mapped_drive) { info.type=4;a->error=50; }
    else if (letter == '\\' && cwd_unc) { info.type = 4; memcpy(info.filesystem, "NTFS", 5); }   /* fx-scstart: a share */
    else if (letter == 'E') { info.type = 5; a->error = 21; }
    else if (letter == 'A') { info.type = 2; a->error = 21; }   /* fx-scstart: an empty floppy drive */
    else if (letter == 'G') {
      /* fx-scstart: an NTFS volume; fx-ntfsbeta round 2: its label is the
       * one the fake /dev/media below last set (UTF-8, as the kernel's). */
      info.type = 3; info.cluster_bytes = 4096; info.max_component = 255; info.serial = 0x9abc;
      info.filesystem_flags = 0x700ffu; memcpy(info.label, ntfs_label, sizeof(ntfs_label)); memcpy(info.filesystem, "NTFS", 5);
    }
    else if (letter == 'D') {
      /* fx-scrun: a mounted ISO 9660 disc, as files.c W32_F_DISK reports it
       * (CDFS, the device's 2048-byte sectors, no free space). */
      info.type = 5; info.cluster_bytes = 2048; info.sector_bytes = 2048; info.max_component = 255;
      info.serial = 0x5678; info.total_low = 2048u * 320662u;
      info.filesystem_flags = 0x80000u | (cd_joliet ? 4u : 0u);
      memcpy(info.label, "STARCRAFT", 10); memcpy(info.filesystem, "CDFS", 5);
    } else {
      info.type = 3; info.cluster_bytes = 4096; info.max_component = 255; info.serial = 0x1234;
      info.filesystem_flags = 6u;
      info.total_low = 4096u * 100; info.free_low = 4096u * 40;
      if (is5_large_volume) {
        info.total_high=2; info.total_low=0; /* 8 GiB */
        info.free_high=1; info.free_low=0;   /* 4 GiB */
      }
      memcpy(info.label, "CIUKIOS", 8); memcpy(info.filesystem, "FAT32", 6);
    }
    memcpy((void *)(uintptr_t)a->buffer, &info, sizeof(info));
    break;
  }
  case W32_F_FSCTL:
    /* fx-ntfswrite round 4: an NTFS file on handle 4, state LZNT1. */
    io_flags = a->flags; io_low = a->low;
    CHECK(!a->path && !a->buffer);
    if (a->handle != 4) a->error = 6;
    else if (a->flags == W32_FSCTL_GET_COMPRESSION) a->result = W32_COMPRESSION_FORMAT_LZNT1;
    else if (a->flags != W32_FSCTL_SET_COMPRESSION) a->error = 1;
    else if (a->low > W32_COMPRESSION_FORMAT_LZNT1) a->error = 87;
    break;
  case W32_F_COMPRESSED_SIZE: {
    const char *p = (const char *)(uintptr_t)a->path;
    if (strstr(p, "missing")) a->error = 2;
    else if (strstr(p, "huge")) { a->low = ~0u; a->high = 1; }
    else { a->low = 12288; a->high = 0; }
    break;
  }
  default:
    CHECK(0);
  }
  return 0;
}
/* fx-ntfswrite round 4: DeviceIoControl FSCTL_GET/SET_COMPRESSION buffers and
 * results (MS-FSA 2.1.5.10.9/30: a USHORT state, a buffer under two bytes
 * ERROR_INVALID_PARAMETER) and GetCompressedFileSizeA's high part. */
extern DWORD W32API GetCompressedFileSizeA(const char *, DWORD *);
static void compression_facade(void) {
  uint16_t state = 9, in = W32_COMPRESSION_FORMAT_DEFAULT;
  DWORD done = 7, high = 5;
  CHECK(DeviceIoControl((HANDLE)4, 0x9003c, 0, 0, &state, sizeof(state), &done, 0) &&
        state == W32_COMPRESSION_FORMAT_LZNT1 && done == 2 && io_flags == W32_FSCTL_GET_COMPRESSION);
  done = 7;
  CHECK(!DeviceIoControl((HANDLE)4, 0x9003c, 0, 0, &state, 1, &done, 0) && GetLastError() == 87 && !done);
  CHECK(!DeviceIoControl((HANDLE)4, 0x9003c, 0, 0, 0, 2, &done, 0) && GetLastError() == 998);
  CHECK(DeviceIoControl((HANDLE)4, 0x9c040, &in, sizeof(in), 0, 0, &done, 0) && !done && io_low == 1 &&
        io_flags == W32_FSCTL_SET_COMPRESSION);
  CHECK(!DeviceIoControl((HANDLE)4, 0x9c040, &in, 1, 0, 0, &done, 0) && GetLastError() == 87);
  in = 3;
  CHECK(!DeviceIoControl((HANDLE)4, 0x9c040, &in, sizeof(in), 0, 0, &done, 0) && GetLastError() == 87);
  in = 0;
  CHECK(!DeviceIoControl((HANDLE)99, 0x9c040, &in, sizeof(in), 0, 0, &done, 0) && GetLastError() == 6);
  CHECK(GetCompressedFileSizeA("C:\\packed.bin", &high) == 12288 && !high);
  SetLastError(1234);
  CHECK(GetCompressedFileSizeA("C:\\huge.bin", &high) == ~0u && high == 1 && GetLastError() == 0);
  CHECK(GetCompressedFileSizeA("C:\\missing.bin", 0) == ~0u && GetLastError() == 2);
}
extern DWORD W32API GetLogicalDrives(void);
extern DWORD W32API GetDriveTypeA(const char *);
extern DWORD W32API GetLogicalDriveStringsA(DWORD, char *);
extern BOOL W32API GetDiskFreeSpaceA(const char *, DWORD *, DWORD *, DWORD *, DWORD *);
extern BOOL W32API GetDiskFreeSpaceExA(const char *, uint64_t *, uint64_t *, uint64_t *);
/* fx-scrun: Storm's CD check (the StarCraft disc's INSTALL.EXE 0x419e52, the
 * same code SFileOpenArchive runs for StarCraft's CD archive) over KERNEL32's
 * answers for a mounted CD: GetDriveType, the GetVolumeInformation flags and
 * file system name, GetDiskFreeSpace's bytes per sector and free clusters
 * fold to 0x1f00. FILE_UNICODE_ON_DISK (4) on a CD gave 0x1f04: the game
 * said its disc was missing. FAT keeps its flags. */
static void storm_cd_check(void) {
  char fs[260] = {0}, label[32];
  DWORD flags = 0, serial = 0, component = 0;
  CHECK(GetDriveTypeA("D:\\") == 5);
  CHECK(GetVolumeInformationA("D:\\", 0, 0, 0, 0, &flags, fs, sizeof(fs)) && !strcmp(fs, "CDFS"));
  CHECK(flags == 0x80000u);                                   /* FILE_READ_ONLY_VOLUME, as Wine 10.0 */
  CHECK(GetVolumeInformationA("D:\\", label, sizeof(label), &serial, &component, 0, 0, 0) &&
        !strcmp(label, "STARCRAFT") && serial == 0x5678);
  DWORD spc = 0, bps = 0, free_clusters = 7, total_clusters = 0;
  CHECK(GetDiskFreeSpaceA("D:\\", &spc, &bps, &free_clusters, &total_clusters) && bps == 2048 && !free_clusters);
  DWORD first; memcpy(&first, fs, 4);
  DWORD v = (flags & 4) ^ free_clusters ^ bps ^ first ^ GetDriveTypeA("D:\\");
  CHECK(((v ^ (v >> 16)) & 0xffff) == 0x1f00);
  v ^= 4;                                                     /* the former flags 0x80006 */
  CHECK(((v ^ (v >> 16)) & 0xffff) == 0x1f04);
  CHECK(GetVolumeInformationA("C:\\", 0, 0, 0, 0, &flags, 0, 0) && flags == 6u);
  cd_joliet = 1;
  CHECK(GetVolumeInformationA("D:\\", 0, 0, 0, 0, &flags, 0, 0) && flags == 0x80004u);
  cd_joliet = 0;
  puts("PASS fx-scrun Storm CD check: CDFS flags 0x80000, 2048 bytes per sector, 0 free -> 0x1f00");
}
/* fx-emptydrive: Windows 98 facade over an empty CD-ROM drive E:. */
static void empty_drive_facade(void) {
  SetLastError(1234);
  CHECK(GetLogicalDrives() == 0x1du && GetLastError() == 1234);
  CHECK(GetDriveTypeA("E:\\") == 5 && GetLastError() == 1234);        /* DRIVE_CDROM, no error */
  CHECK(GetDriveTypeA("C:\\") == 3 && GetDriveTypeA("F:\\") == 1);   /* DRIVE_FIXED, DRIVE_NO_ROOT_DIR */
  char strings[64];
  CHECK(GetLogicalDriveStringsA(sizeof(strings), strings) == 16 && !memcmp(strings, "A:\\\0C:\\\0D:\\\0E:\\\0\0", 17));
  char label[32] = "x", fs[16] = "x"; DWORD serial = 7, component = 7, flags = 7;
  CHECK(!GetVolumeInformationA("E:\\", label, sizeof(label), &serial, &component, &flags, fs, sizeof(fs)) &&
        GetLastError() == 21 && serial == 7 && !strcmp(label, "x"));
  CHECK(GetVolumeInformationA("C:\\", label, sizeof(label), &serial, &component, &flags, fs, sizeof(fs)) &&
        !strcmp(label, "CIUKIOS") && !strcmp(fs, "FAT32") && serial == 0x1234);
  DWORD spc, bps, free_clusters, total_clusters; uint64_t available, total, free_bytes;
  SetLastError(0);
  CHECK(!GetDiskFreeSpaceA("E:\\", &spc, &bps, &free_clusters, &total_clusters) && GetLastError() == 21);
  SetLastError(0);
  CHECK(!GetDiskFreeSpaceExA("E:\\", &available, &total, &free_bytes) && GetLastError() == 21);
  CHECK(GetDiskFreeSpaceA("C:\\", &spc, &bps, &free_clusters, &total_clusters) && spc == 8 && total_clusters == 100);
  CHECK(!GetDiskFreeSpaceA("C:",&spc,&bps,&free_clusters,&total_clusters) && GetLastError()==3);
  CHECK(GetDriveTypeA("C:\\MISSING")==1);
  available=total=free_bytes=0x1234;
  CHECK(!GetDiskFreeSpaceExA("C:\\MISSING",&available,&total,&free_bytes) && GetLastError()==3);
  CHECK(available==0x1234 && total==0x1234 && free_bytes==0x1234);
  is5_large_volume=1;
  CHECK(GetDiskFreeSpaceA("C:\\",&spc,&bps,&free_clusters,&total_clusters));
  CHECK(spc==64 && bps==512 && total_clusters==65535 && free_clusters==65535);
  CHECK(GetDiskFreeSpaceExA("C:\\",&available,&total,&free_bytes));
  CHECK(available==0x100000000ull && total==0x200000000ull && free_bytes==available);
  is5_large_volume=0;
  SetLastError(0);
  CHECK(!GetVolumeInformationA("F:\\", label, sizeof(label), 0, 0, 0, 0, 0) && GetLastError() == 15);
  storm_cd_check();
}
/* fx-scstart: /dev/media MEDIA_SET_LABEL as src/kernel/drivers/media_dev.c
 * answers it (media_label_encode: printable ASCII, at most 11 bytes, none of
 * * ? . , ; : / \ | + = < > [ ] ", upper case; then the storage policy and
 * the write protection). Only C: (2) is a FAT volume here. */
static DWORD media_opens, media_closes, media_calls;
static int media_denied, media_write_protected;
static char media_label[12] = "CIUKIOS";
int32_t k32_media_host_gate(uint32_t op, uintptr_t ebx, uintptr_t ecx, uintptr_t edx, uintptr_t esi) {
  if (op == CIUKI_SYS_OPEN) {
    CHECK(!strcmp((const char *)ebx, "/dev/media") && ecx == (O_RDONLY | O_CLOEXEC) && !edx && !esi);
    media_opens++;
    return 40;
  }
  if (op == CIUKI_SYS_CLOSE) {
    CHECK(ebx == 40);
    media_closes++;
    return 0;
  }
  CHECK(op == CIUKI_SYS_DEVCTL && ebx == 40 && ecx == MEDIA_SET_LABEL && esi == sizeof(struct ciuki_media_label));
  struct ciuki_media_label *r = (struct ciuki_media_label *)edx;
  CHECK(r->version == CIUKI_MEDIA_VERSION && r->size == sizeof(*r) && !r->serial && (r->drive == 2 || r->drive == 6));
  media_calls++;
  if (r->drive == 6) {
    /* fx-ntfsbeta round 2: G: is NTFS: the whole UTF-8 label in long_label
     * (CIUKI_MEDIA_LABEL_LONG), at most 32 UTF-16 units (ntfs_fs.c label_ntfs). */
    CHECK(r->flags == CIUKI_MEDIA_LABEL_LONG && memchr(r->long_label, 0, sizeof(r->long_label)));
    unsigned units = 0;
    for (const unsigned char *c = (const unsigned char *)r->long_label; *c; c++)
      if ((*c & 0xc0) != 0x80) units += *c >= 0xf0 ? 2 : 1;
    if (units > 32) return -EINVAL;
    if (media_write_protected) return -EROFS;
    memcpy(ntfs_label, r->long_label, strlen(r->long_label) + 1);
    return 0;
  }
  CHECK(!r->flags);
  unsigned n = 0;
  for (; n < 12 && r->label[n]; n++) {
    unsigned char c = (unsigned char)r->label[n];
    if (n == 11 || c < 32 || c > 126 || strchr("*?.,;:/\\|+=<>[]\"", c))
      return -EINVAL;
  }
  if (n == 12) return -EINVAL;
  if (media_denied) return -EPERM;
  if (media_write_protected) return -EROFS;
  for (unsigned k = 0; k <= n; k++)
    media_label[k] = (char)(r->label[k] >= 'a' && r->label[k] <= 'z' ? r->label[k] - 32 : r->label[k]);
  return 0;
}
extern BOOL W32API SetVolumeLabelA(const char *, const char *);
extern BOOL W32API SetVolumeLabelW(const WCHAR *, const WCHAR *);
extern BOOL W32API GetVolumeInformationW(const WCHAR *, WCHAR *, DWORD, DWORD *, DWORD *, DWORD *, WCHAR *, DWORD);
/* Storm's drive-ready probe, as the StarCraft disc's INSTALL.EXE runs it
 * before it opens a file of a drive (VA 0x408c90; 0x408d70 prompts for the
 * disc while it answers 0): unknown or absent drives are not ready, fixed
 * ones are, and a removable or CD-ROM drive is ready unless
 * SetVolumeLabelA(root, root) fails with ERROR_NOT_READY. */
static BOOL storm_drive_ready(const char *root) {
  DWORD type = GetDriveTypeA(root);
  if (type == 0 || type == 1) return 0;
  if (type != 2 && type != 5) return 1;
  SetVolumeLabelA(root, root);
  return GetLastError() != 21;
}
/* fx-scstart: SetVolumeLabelA/W (formerly the W21 stub: FALSE with
 * ERROR_CALL_NOT_IMPLEMENTED, so an empty drive passed Storm's probe). */
static void volume_label_facade(void) {
  SetLastError(0);
  CHECK(!SetVolumeLabelA("E:\\", "E:\\") && GetLastError() == 21);          /* empty CD-ROM drive */
  CHECK(!SetVolumeLabelA("A:\\", "NEWLABEL") && GetLastError() == 21);      /* empty floppy drive */
  CHECK(!SetVolumeLabelA("D:\\", "D:\\") && GetLastError() == 5);           /* a disc: ERROR_ACCESS_DENIED */
  CHECK(!SetVolumeLabelA("d:\\", "VALID") && GetLastError() == 5);
  CHECK(!storm_drive_ready("E:\\") && !storm_drive_ready("A:\\") && storm_drive_ready("D:\\"));
  CHECK(storm_drive_ready("C:\\") && !storm_drive_ready("F:\\"));
  CHECK(!SetVolumeLabelA("F:\\", "X") && GetLastError() == 15);             /* no such drive */
  CHECK(!SetVolumeLabelA("C:", "X") && GetLastError() == 3);                /* not a root (as GetVolumeInformation) */
  CHECK(!SetVolumeLabelA("C:\\dir\\", "X") && GetLastError() == 3);
  mapped_drive = 1;
  CHECK(!SetVolumeLabelA("Z:\\", "NET") && GetLastError() == 50);           /* the network drive's own answer */
  mapped_drive = 0;
  cwd_unc = 1;
  CHECK(!SetVolumeLabelA(0, "NET") && GetLastError() == 5);                 /* a share */
  cwd_unc = 0;
  CHECK(!media_opens && !media_calls);                                       /* none of these reached the device */
  /* A FAT volume: the kernel writes the label, upper case. */
  CHECK(SetVolumeLabelA("C:\\", "Ciuki 98") && !strcmp(media_label, "CIUKI 98"));
  CHECK(SetVolumeLabelA(0, "games") && !strcmp(media_label, "GAMES"));      /* NULL: the current directory's root */
  CHECK(SetVolumeLabelA("\\", "Root") && !strcmp(media_label, "ROOT"));
  CHECK(SetVolumeLabelA("c:\\", "ELEVEN CHAR") && !strcmp(media_label, "ELEVEN CHAR"));
  CHECK(SetVolumeLabelA("C:\\", 0) && !media_label[0]);                     /* NULL deletes the label */
  CHECK(SetVolumeLabelA("C:\\", "KEEP") && SetVolumeLabelA("C:\\", "") && !media_label[0]);
  CHECK(SetVolumeLabelA("C:\\", "KEEP"));
  DWORD calls_before = media_calls;
  /* Illegal labels: ERROR_LABEL_TOO_LONG, the label unchanged; Storm's own
   * probe on a fixed FAT disk can never rename it. */
  CHECK(!SetVolumeLabelA("C:\\", "C:\\") && GetLastError() == 154);
  CHECK(!SetVolumeLabelA("C:\\", "A.B") && GetLastError() == 154);
  CHECK(!SetVolumeLabelA("C:\\", "\x80uro") && GetLastError() == 154);
  CHECK(!SetVolumeLabelA("C:\\", "TWELVE CHARS") && GetLastError() == 154 && media_calls == calls_before + 3);
  CHECK(!strcmp(media_label, "KEEP"));
  media_denied = 1;
  CHECK(!SetVolumeLabelA("C:\\", "OTHER") && GetLastError() == 5);
  media_denied = 0;
  media_write_protected = 1;
  CHECK(!SetVolumeLabelA("C:\\", "OTHER") && GetLastError() == 19);
  media_write_protected = 0;
  CHECK(!strcmp(media_label, "KEEP") && media_opens == media_closes);
  /* The Unicode entry: code page 1252, a label outside it is illegal after the drive checks. */
  WCHAR c_root[] = {'C', ':', '\\', 0}, d_root[] = {'D', ':', '\\', 0}, e_root[] = {'E', ':', '\\', 0};
  WCHAR wide_label[] = {'w', 'i', 'd', 'e', 0}, cjk[] = {0x4e00, 0}, euro[] = {0x20ac, 0};
  CHECK(SetVolumeLabelW(c_root, wide_label) && !strcmp(media_label, "WIDE"));
  CHECK(!SetVolumeLabelW(e_root, cjk) && GetLastError() == 21);
  CHECK(!SetVolumeLabelW(d_root, cjk) && GetLastError() == 5);
  CHECK(!SetVolumeLabelW(c_root, cjk) && GetLastError() == 154);
  CHECK(!SetVolumeLabelW(c_root, euro) && GetLastError() == 154);
  CHECK(SetVolumeLabelW(0, 0) && !media_label[0] && media_opens == media_closes);
  /* fx-ntfsbeta round 2 (fails on 1254b3c26: ERROR_ACCESS_DENIED, no NTFS
   * label writer): an NTFS volume takes up to 32 characters with their case
   * (Microsoft Learn, SetVolumeLabelW and the label command); the A entry's
   * code page 1252 text and the W entry's Unicode reach the kernel as UTF-8,
   * and GetVolumeInformationA/W answer it in 1252 ('?' for what it lacks)
   * and in Unicode. */
  char text[64]; DWORD flags = 0;
  WCHAR g_root[] = {'G', ':', '\\', 0}, wtext[40];
  CHECK(GetVolumeInformationA("G:\\", text, sizeof(text), 0, 0, 0, 0, 0) && !strcmp(text, "DATA"));
  CHECK(SetVolumeLabelA("G:\\", "Giochi di Ciuki") && !strcmp(ntfs_label, "Giochi di Ciuki"));
  CHECK(SetVolumeLabelA("g:\\", "Gi\xe8 \x80") && !strcmp(ntfs_label, "Gi\xc3\xa8 \xe2\x82\xac"));
  CHECK(GetVolumeInformationA("G:\\", text, sizeof(text), 0, 0, &flags, 0, 0) && !strcmp(text, "Gi\xe8 \x80") && flags == 0x700ffu);
  WCHAR unicode[] = {'C', 'i', 'u', 'k', 'i', ' ', 0x65e5, 0x672c, ' ', 0xd83d, 0xdc36, 0};
  CHECK(SetVolumeLabelW(g_root, unicode) && !strcmp(ntfs_label, "Ciuki \xe6\x97\xa5\xe6\x9c\xac \xf0\x9f\x90\xb6"));
  CHECK(GetVolumeInformationW(g_root, wtext, 40, 0, 0, 0, 0, 0) && !memcmp(wtext, unicode, sizeof(unicode)));
  CHECK(!GetVolumeInformationW(g_root, wtext, 11, 0, 0, 0, 0, 0) && GetLastError() == 122);   /* ERROR_INSUFFICIENT_BUFFER */
  CHECK(GetVolumeInformationA("G:\\", text, sizeof(text), 0, 0, 0, 0, 0) && !strncmp(text, "Ciuki ?? ?", 10));
  /* 32 characters; 33 are ERROR_LABEL_TOO_LONG and leave the label. */
  CHECK(SetVolumeLabelA("G:\\", "abcdefghijklmnopqrstuvwxyz012345") && strlen(ntfs_label) == 32);
  CHECK(!SetVolumeLabelA("G:\\", "abcdefghijklmnopqrstuvwxyz0123456") && GetLastError() == 154 && strlen(ntfs_label) == 32);
  WCHAR pairs[34];
  for (int k = 0; k < 32; k += 2) { pairs[k] = 0xd83d; pairs[k + 1] = 0xdc36; }
  pairs[32] = 0;
  CHECK(SetVolumeLabelW(g_root, pairs) && strlen(ntfs_label) == 64);   /* 16 characters above U+FFFF: 32 units */
  pairs[32] = 'x'; pairs[33] = 0;
  CHECK(!SetVolumeLabelW(g_root, pairs) && GetLastError() == 154 && strlen(ntfs_label) == 64);
  /* Longer than the record's 127 bytes: refused before the device. */
  DWORD before = media_calls;
  char huge[200]; memset(huge, 'n', sizeof(huge) - 1); huge[sizeof(huge) - 1] = 0;
  CHECK(!SetVolumeLabelA("G:\\", huge) && GetLastError() == 154 && media_calls == before);
  /* NULL and "" delete it; a volume mounted read-only is ERROR_WRITE_PROTECT,
   * as FAT's (STATUS_MEDIA_WRITE_PROTECTED). */
  CHECK(SetVolumeLabelA("G:\\", 0) && !ntfs_label[0]);
  CHECK(SetVolumeLabelA("G:\\", "DATA") && SetVolumeLabelW(g_root, 0) && !ntfs_label[0]);
  media_write_protected = 1;
  CHECK(!SetVolumeLabelA("G:\\", "DATA") && GetLastError() == 19 && !ntfs_label[0]);
  media_write_protected = 0;
  CHECK(SetVolumeLabelA("G:\\", "DATA") && media_opens == media_closes);
}
static void upper_files(void) {
  WIN32_FILE_ATTRIBUTE_DATA fa;
  memset(&fa, 0xa5, sizeof(fa));
  WIN32_FILE_ATTRIBUTE_DATA before = fa;
  DWORD n = calls;
  CHECK(!GetFileAttributesExA("C:\\x", 1, &fa) && GetLastError() == 87 && calls == n &&
        !memcmp(&fa, &before, sizeof(fa)));
  source.size_low = 5;
  source.size_high = 1;
  CHECK(GetFileAttributesExA("C:\\x", 0, &fa) && stat_path && fa.attributes == 0x27 &&
        fa.size_low == 5 && fa.size_high == 1 && fa.write.low == 0x5822 &&
        fa.write.high == 0x3344 && fa.access.low == 0x5823 && !fa.access.high &&
        fa.creation.low == 0x5821 + 12300000u && fa.creation.high == 0x1122);
  injected_error = 2;
  CHECK(!GetFileAttributesExA("C:\\missing", 0, &fa) && GetLastError() == 2);
  BY_HANDLE_FILE_INFORMATION bh;
  CHECK(!GetFileInformationByHandle((HANDLE)4, &bh) && GetLastError() == 2);
  int64_t size = 0;
  CHECK(!GetFileSizeEx((HANDLE)4, &size) && !size && GetLastError() == 2);
  injected_error = 0;
  source.volume_serial = 0xc1a001;
  source.file_id = UINT64_C(0xfedcba9876543210);
  CHECK(GetFileInformationByHandle((HANDLE)4, &bh) && !stat_path && bh.links == 1 &&
        bh.attributes == 0x27 && bh.size_low == 5 && bh.size_high == 1 &&
        bh.serial == 0xc1a001 && bh.index_high == 0xfedcba98 && bh.index_low == 0x76543210);
  source.volume_serial = 0;
  source.file_id = 0;
  CHECK(GetFileInformationByHandle((HANDLE)4, &bh) && !bh.serial &&
        !bh.index_high && !bh.index_low);
  CHECK(!GetFileInformationByHandle((HANDLE)4, 0) && GetLastError() == 87);
  CHECK(GetFileSizeEx((HANDLE)4, &size) && size == 0x100000005ll);
  CHECK(!GetFileSizeEx((HANDLE)4, 0) && GetLastError() == 87);
  int64_t position = 0;
  CHECK(SetFilePointerEx((HANDLE)4, 0x200000003ll, &position, 1) && seek_method == 1 &&
        io_low == 3 && io_high == 2 && position == 0x20000000dll);
  CHECK(SetFilePointerEx((HANDLE)4, -2, 0, 2) && io_low == 0xfffffffeu && io_high == ~0u);
  CHECK(!SetFilePointerEx((HANDLE)4, 0, &position, 3) && GetLastError() == 87);
  DWORD done = 9;
  CHECK(!DeviceIoControl((HANDLE)4, 0x90018, 0, 0, 0, 0, &done, 0) && GetLastError() == 50 &&
        !done);
  injected_error = 6;
  CHECK(!DeviceIoControl((HANDLE)99, 0x90018, 0, 0, 0, 0, &done, 0) && GetLastError() == 6);
  WCHAR path[8] = {0xaaaa};
  CHECK(!GetFinalPathNameByHandleW((HANDLE)99, path, 8, 0) && GetLastError() == 6);
  injected_error = 0;
  CHECK(!GetFinalPathNameByHandleW((HANDLE)4, path, 8, 0) && GetLastError() == 50 &&
        path[0] == 0xaaaa);
  CHECK(!GetFinalPathNameByHandleW((HANDLE)4, path, 8, 3) && GetLastError() == 87);
  CHECK(!GetFinalPathNameByHandleW((HANDLE)4, path, 8, 0x10) && GetLastError() == 87);
  CHECK(GetFinalPathNameByHandleW((HANDLE)4, path, 8, 8 | 4) == 0 && GetLastError() == 50);
}
static void network_files(void)
{
  network_open_error=5;network_prompts=network_opens=0;
  CHECK(CreateFileA("\\\\server\\share\\file",0x80000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1);
  CHECK(network_prompts==1&&network_opens==2&&!strcmp(network_path,"\\\\server\\share\\file"));
  network_open_error=5;network_auth_error=1223;network_prompts=network_opens=0;
  CHECK(CreateFileA("\\\\server\\share\\file",0x80000000u,3,0,3,0,0)==(HANDLE)(intptr_t)-1);
  CHECK(GetLastError()==1223&&network_prompts==1&&network_opens==1);
  network_open_error=5;network_auth_error=0;network_keep_error=1;network_prompts=network_opens=0;
  CHECK(CreateFileA("\\\\server\\share\\acl",0x80000000u,3,0,3,0,0)==(HANDLE)(intptr_t)-1);
  CHECK(GetLastError()==5&&network_prompts==1&&network_opens==2); /* bounded: no open replay loop */
  network_keep_error=0;network_open_error=64;network_prompts=network_opens=0;
  mapped_drive=1;network_drive_offline=1;
  CHECK(CreateFileA("Z:\\file",0x80000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1);
  CHECK(network_prompts==1&&network_opens==1); /* restore before the first OPEN */
  network_open_error=64;network_prompts=network_opens=0;
  CHECK(CreateFileA("Z:\\file",0x40000000u,3,0,2,0,0)==(HANDLE)(intptr_t)-1);
  CHECK(GetLastError()==64&&!network_prompts&&network_opens==1); /* uncertain CREATE_ALWAYS is never replayed */
  mapped_drive=0;
  network_open_error=5;network_prompts=network_opens=0;
  CHECK(CreateFileA("C:\\private",0x80000000u,3,0,3,0,0)==(HANDLE)(intptr_t)-1);
  CHECK(!network_prompts&&network_opens==1);
  capture_enabled=1;network_open_error=5;network_prompts=network_opens=0;
  CHECK(CreateFileA("LPT1:",0x40000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1);
  CHECK(network_prompts==1&&network_opens==2&&!strcmp(network_path,"\\\\server\\laser"));
  WCHAR local[]={'L','P','T','1',0};network_open_error=0;
  CHECK(CreateFileW(local,0x40000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1&&!strcmp(network_path,"\\\\server\\laser"));
  capture_enabled=0;network_open_error=5;network_prompts=network_opens=0;
  CHECK(CreateFileA("\\\\.\\LPT1",0x40000000u,3,0,3,0,0)==(HANDLE)(intptr_t)-1);
  CHECK(!network_prompts&&network_opens==1); /* a local device is never a UNC server */
  capture_enabled=0;network_open_error=0;
  puts("PASS CreateFile A/W network authentication, cancel, local/ACL refusal, bounded retry and captured LPT queue");
}
/* fx-cfgloss round 2: the DOS device names in KERNEL32 (review r1 #4, #9). */
static void device_facade(void) {
  /* PRN and LPT1-LPT3 in every form go to the port's capture by its plain
   * name; a folder before the name must be a folder; LPT4 has none. */
  capture_enabled=1;network_open_error=0;
  static const struct { const char *name; const char *port; } captured[]={
    {"PRN","LPT1"},{"prn.txt","LPT1"},{"LPT2:","LPT2"},{"lpt3.log","LPT3"},{"\\\\.\\PRN","LPT1"},{"//./lpt2","LPT2"}};
  for (unsigned i=0;i<sizeof(captured)/sizeof(captured[0]);i++) {
    captured_port[0]=0;
    CHECK(CreateFileA(captured[i].name,0x40000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1);
    CHECK(!strcmp(captured_port,captured[i].port)&&!strcmp(network_path,"\\\\server\\laser"));
  }
  DWORD attributes=source.attributes;
  source.attributes=0x10;   /* C:\x is a folder */
  captured_port[0]=0;
  CHECK(CreateFileA("C:\\x\\lpt1.txt",0x40000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1);
  CHECK(!strcmp(captured_port,"LPT1")&&!strcmp(network_path,"\\\\server\\laser"));
  source.attributes=0x20;   /* C:\x is a file: no port there, the kernel answers */
  captured_port[0]=0;
  CHECK(CreateFileA("C:\\x\\lpt1.txt",0x40000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1);
  CHECK(!captured_port[0]&&!strcmp(network_path,"C:\\x\\lpt1.txt"));
  source.attributes=attributes;
  CHECK(CreateFileA("LPT4",0x40000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1);
  CHECK(!captured_port[0]&&!strcmp(network_path,"LPT4"));
  capture_enabled=0;
  CHECK(CreateFileA("PRN",0x40000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1);
  CHECK(!strcmp(captured_port,"LPT1")&&!strcmp(network_path,"PRN"));   /* not captured: the kernel's port */
  /* GetFileType: FILE_TYPE_CHAR when the kernel says so, else FILE_TYPE_DISK. */
  stat_type_result=2;CHECK(GetFileType((HANDLE)4)==2);
  stat_type_result=1;CHECK(GetFileType((HANDLE)4)==1);
  stat_type_result=0;CHECK(GetFileType((HANDLE)4)==1);
  /* CopyFile to a character device: the data only, no times, attributes
   * or delete (the mock has no W32_F_DELETE: it would abort). */
  stat_type_result=2;times_calls=attr_calls=0;
  CHECK(CopyFileA("source","NUL",0)&&!times_calls&&!attr_calls);
  write_error=29;   /* the write fails */
  copied=0;
  CHECK(!CopyFileA("source","NUL",0)&&GetLastError()==29&&!times_calls&&!attr_calls);
  write_error=0;stat_type_result=0;
  /* MoveFile onto a device: no "already exists" from GetFileAttributes;
   * the kernel answers it. */
  move_calls=0;
  CHECK(!MoveFileA("a.txt","C:\\dir\\nul.txt")&&GetLastError()==17&&move_calls==1);
  CHECK(!MoveFileA("a.txt","b.txt")&&GetLastError()==183&&move_calls==1);
  /* GetFullPathName of a device name: "\\.\nul", no file part. */
  char full[64],*part=full;
  CHECK(GetFullPathNameA("C:\\dir\\nul.txt",sizeof(full),full,&part)==7&&!strcmp(full,"\\\\.\\nul")&&!part);
  CHECK(GetFullPathNameA("file.txt",sizeof(full),full,&part)==15&&part==full+7);
  /* CON, CONIN$, CONOUT$ in a console process open its console:
   * GENERIC_READ input, GENERIC_WRITE output, both ERROR_FILE_NOT_FOUND. */
  console_active=1;network_opens=0;
  SetLastError(1234);
  CHECK(CreateFileA("CONOUT$",0xc0000000u,3,0,3,0,0)==(HANDLE)(uintptr_t)0x7fffeff7u&&!GetLastError());
  CHECK(CreateFileA("conin$",0xc0000000u,3,0,3,0,0)==(HANDLE)(uintptr_t)0x7fffeff3u);
  CHECK(CreateFileA("CON",0x80000000u,3,0,3,0,0)==(HANDLE)(uintptr_t)0x7fffeff3u);
  CHECK(CreateFileA("C:\\dir\\con.txt",0x40000000u,3,0,2,0,0)==(HANDLE)(uintptr_t)0x7fffeff7u&&!GetLastError());
  CHECK(CreateFileA("\\\\.\\CON",0x40000000u,3,0,3,0,0)==(HANDLE)(uintptr_t)0x7fffeff7u);
  CHECK(CreateFileA("CON",0xc0000000u,3,0,3,0,0)==(HANDLE)(intptr_t)-1&&GetLastError()==2);
  injected_error=3;   /* GetFileAttributes: the folder before the name is missing */
  CHECK(CreateFileA("C:\\missing\\CONOUT$",0x40000000u,3,0,3,0,0)==(HANDLE)(intptr_t)-1&&GetLastError()==3);
  injected_error=0;
  CHECK(!network_opens&&console_opens[0]==2&&console_opens[1]==3);
  /* Without a console the kernel answers (ERROR_INVALID_HANDLE there). */
  console_active=0;
  CHECK(CreateFileA("CONOUT$",0x40000000u,3,0,3,0,0)!=(HANDLE)(intptr_t)-1&&network_opens==1&&!strcmp(network_path,"CONOUT$"));
  puts("PASS file wrappers fx-cfgloss round 2 printer capture names, GetFileType, CopyFile/MoveFile/GetFullPathName on devices, console names");
  /* fx-w32files item 3: CON, CONIN$ and CONOUT$ in any case, with \\.\ or
   * \\?\ (\??\CONIN$ is \Device\ConDrv\CurrentIn), CON by the file rights the
   * access maps to (Wine 10.0 server/console.c console_device_open_file:
   * FILE_WRITE_DATA the output; GENERIC_ALL reads and writes: not found, as
   * GENERIC_READ|GENERIC_WRITE); creation 0 is ERROR_INVALID_PARAMETER and
   * CREATE_NEW opens (Wine kernel32/tests/console.c cf_table). */
  HANDLE in=(HANDLE)(uintptr_t)0x7fffeff3u,out=(HANDLE)(uintptr_t)0x7fffeff7u,bad=(HANDLE)(intptr_t)-1;
  console_active=1;network_opens=0;
  CHECK(CreateFileA("\\\\.\\CONIN$",0x80000000u,3,0,3,0,0)==in);
  CHECK(CreateFileA("\\\\.\\conout$",0xc0000000u,3,0,3,0,0)==out);
  CHECK(CreateFileA("\\\\?\\CONIN$",0x80000000u,3,0,3,0,0)==in);
  CHECK(CreateFileA("\\\\?\\cOnOuT$",0x40000000u,3,0,3,0,0)==out);
  CHECK(CreateFileA("\\\\?\\CON",0x80000000u,3,0,3,0,0)==in);
  CHECK(CreateFileA("\\\\?\\con",0x40000000u,3,0,3,0,0)==out);
  CHECK(CreateFileA("CON",0x10000000u,3,0,3,0,0)==bad&&GetLastError()==2);
  CHECK(CreateFileA("CON",0x00000003u,3,0,3,0,0)==bad&&GetLastError()==2);
  CHECK(CreateFileA("CON",0x00000002u,3,0,3,0,0)==out);
  CHECK(CreateFileA("CON",0x00000004u,3,0,3,0,0)==in);
  CHECK(CreateFileA("CON",0,3,0,3,0,0)==in);
  CHECK(CreateFileA("CONIN$",0x80000000u,3,0,0,0,0)==bad&&GetLastError()==87);
  CHECK(CreateFileA("CONOUT$",0xc0000000u,3,0,1,0,0)==out);
  static const WCHAR wide_conin[]={'\\','\\','?','\\','C','O','N','I','N','$',0};
  CHECK(CreateFileW(wide_conin,0x80000000u,3,0,3,0,0)==in);
  CHECK(!network_opens);
  console_active=0;
  /* fx-w32files item 1: CreateFile asks SYNCHRONIZE | FILE_READ_ATTRIBUTES
   * besides the caller's access (Wine 10.0 kernelbase CreateFileW). */
  CHECK(CreateFileA("C:\\dir\\a.txt",0x80000000u,3,0,3,0,0)!=bad&&network_access==0x80100080u);
  CHECK(CreateFileA("C:\\dir\\a.txt",0,3,0,3,0,0)!=bad&&network_access==0x00100080u);
  CHECK(CreateFileA("C:\\dir\\a.txt",0x100u,3,0,3,0,0)!=bad&&network_access==0x00100180u);
  /* fx-w32files item 4: the \\?\ prefix does not count against the name
   * limit (the kernel keeps its own); without it 259 characters stay the
   * most. */
  char longname[300]="\\\\?\\C:\\";
  size_t at=strlen(longname);
  while(at<262)longname[at++]='a';
  longname[at]=0;
  network_opens=0;
  CHECK(CreateFileA(longname,0x80000000u,3,0,3,0,0)!=bad&&network_opens==1&&!strcmp(network_path,longname));
  char plain[300];
  snprintf(plain,sizeof(plain),"%saaaa",longname+4);   /* the same 262 characters without the prefix */
  CHECK(strlen(plain)==262&&CreateFileA(plain,0x80000000u,3,0,3,0,0)==bad&&GetLastError()==206&&network_opens==1);
  WCHAR wide_long[300];
  for(size_t i=0;i<=at;i++)wide_long[i]=(WCHAR)(uint8_t)longname[i];
  CHECK(CreateFileW(wide_long,0x80000000u,3,0,3,0,0)!=bad&&network_opens==2);
  puts("PASS file wrappers fx-w32files items 1, 3 and 4: console names with \\\\.\\ and \\\\?\\ in any case, CON by mapped rights, SYNCHRONIZE|FILE_READ_ATTRIBUTES added, \\\\?\\ prefix outside the name limit");
}
/* fx-gtatexconv round 2: GTA III's CdStream read (re3 CdStream.cpp, read
 * for behaviour only): ReadFile(h, buffer, sectors * 2048, NULL, &ov) with
 * ov.Offset = sector * 2048, OffsetHigh 0 and hEvent NULL. TRUE is a read
 * done; FALSE with ERROR_IO_PENDING waits in GetOverlappedResult(TRUE); any
 * other FALSE is STREAM_ERROR, which CStreaming::LoadAllRequestedModels
 * answers by reading the same request again (its inner do/while). The byte
 * count is never looked at. */
extern BOOL W32API GetOverlappedResult(HANDLE, OVERLAPPED *, DWORD *, BOOL);
enum { CD_STREAM_DONE, CD_STREAM_ERROR };
static uint8_t cd_buffer[33 * 2048];
static int cd_stream_read(OVERLAPPED *ov, uint32_t sector, uint32_t sectors) {
  ov->offset = sector * 2048u;
  DWORD n = 0;
  if (ReadFile((HANDLE)4, cd_buffer, sectors * 2048u, NULL, ov)) return CD_STREAM_DONE;
  if (GetLastError() == 997 && GetOverlappedResult((HANDLE)4, ov, &n, 1)) return CD_STREAM_DONE;
  return CD_STREAM_ERROR;
}
static void overlapped_eof(void) {
  DWORD before = signals, n = 0xfeed;
  /* A read inside the archive: TRUE, Internal STATUS_SUCCESS, InternalHigh
   * the bytes; GetOverlappedResult agrees. */
  OVERLAPPED cd = {.internal = ~(uintptr_t)0, .internal_high = ~(uintptr_t)0};
  CHECK(cd_stream_read(&cd, 4097, 2) == CD_STREAM_DONE);
  CHECK(io_flags == 0x10000 && io_low == 4097u * 2048u && !io_high && io_bytes == 4096);
  CHECK(!cd.internal && cd.internal_high == 4096 && signals == before);
  CHECK(GetOverlappedResult((HANDLE)4, &cd, &n, 1) && n == 4096);
  /* fx-gtamenu2: reusing the OVERLAPPED for the same 33 sectors and
   * then the next request must publish a fresh completion each time. */
  for (unsigned i = 0; i < 3; i++) {
    DWORD sectors = i == 2 ? 1 : 33, start = i == 2 ? 6848 + 33 : 6848;
    CHECK(cd_stream_read(&cd, start, sectors) == CD_STREAM_DONE);
    CHECK(io_low == start * 2048u && !io_high && io_bytes == sectors * 2048u);
    CHECK(!cd.internal && cd.internal_high == io_bytes && signals == before);
    CHECK(GetOverlappedResult((HANDLE)4, &cd, &n, 1) && n == io_bytes);
  }
  /* At the end: FALSE with ERROR_HANDLE_EOF (38), Internal
   * STATUS_END_OF_FILE, InternalHigh 0, no event to set (hEvent NULL);
   * GetOverlappedResult FALSE, 38, 0 bytes. CdStream: STREAM_ERROR. */
  eof_read = 1;
  cd = (OVERLAPPED){.internal = ~(uintptr_t)0, .internal_high = ~(uintptr_t)0};
  SetLastError(0xdeadbeef);
  CHECK(!ReadFile((HANDLE)4, cd_buffer, 2048, NULL, &cd) && GetLastError() == 38);
  CHECK(cd.internal == 0xc0000011u && cd.internal_high == 0 && signals == before);
  n = 0xfeed;
  CHECK(!GetOverlappedResult((HANDLE)4, &cd, &n, 1) && GetLastError() == 38 && n == 0);
  CHECK(cd_stream_read(&cd, 83443, 1) == CD_STREAM_ERROR && io_low == 83443u * 2048u);
  /* With lpNumberOfBytesRead and an event: 0 bytes, the event set. */
  OVERLAPPED ev = {.offset = 4096, .event = (HANDLE)12};
  DWORD done = 0xfeed;
  CHECK(!ReadFile((HANDLE)4, cd_buffer, 1, &done, &ev) && done == 0 && GetLastError() == 38);
  CHECK(ev.internal == 0xc0000011u && !ev.internal_high && signals == before + 1);
  /* A 0-byte read at the end succeeds (the kernel answers 0 bytes, no error). */
  ev = (OVERLAPPED){.offset = 4096, .event = (HANDLE)12};
  CHECK(ReadFile((HANDLE)4, cd_buffer, 0, &done, &ev) && !done && !ev.internal && signals == before + 2);
  /* Without an OVERLAPPED the kernel's 0-byte answer stays TRUE with 0
   * (eof_read applies to positioned reads only, as the kernel's answer). */
  CHECK(ReadFile((HANDLE)4, cd_buffer, 0, &done, 0) && !done);
  eof_read = 0;
  /* Other failures keep the private encoding: a write error is not EOF. */
  injected_error = 38;
  OVERLAPPED w = {0};
  CHECK(!WriteFile((HANDLE)4, cd_buffer, 1, &done, &w) && GetLastError() == 38 && w.internal == 0xc0070026u);
  injected_error = 0;
  puts("PASS file wrappers fx-gtatexconv round 2 overlapped end of file: FALSE/ERROR_HANDLE_EOF, Internal "
       "STATUS_END_OF_FILE, InternalHigh 0, event set; GetOverlappedResult FALSE/38/0; CdStream STREAM_ERROR");
}
static void *run(void *unused) {
  (void)unused;
  DWORD done = 0xfeed;
  unsigned char byte = 0;
  OVERLAPPED ov = {
      .offset = 0xfffffff0u, .offset_high = 1, .event = (HANDLE)12};
  SetLastError(0xabc);
  CHECK(ReadFile((HANDLE)4, &byte, 1, &done, &ov));
  CHECK(done == 1 && ov.internal == 0 && ov.internal_high == 1 && signals == 1);
  CHECK(io_flags == 0x10000 && io_low == 0xfffffff0u && io_high == 1);
  CHECK(ov.offset == 0xfffffff0u && ov.offset_high == 1 &&
        GetLastError() == 0xabc);
  injected_error = 33;
  CHECK(!WriteFile((HANDLE)4, &byte, 1, &done, &ov));
  CHECK(done == 0 && ov.internal == 0xc0070021u && ov.internal_high == 0 &&
        signals == 2 && GetLastError() == 33);
  injected_error = 0;
  CHECK(ReadFile((HANDLE)4, (void *)0x10000000, 1048593, &done, 0));
  CHECK(io_bytes == 1048593 && done == 1048593 && io_flags == 0);
  DWORD before = calls;
  done = 99;
  CHECK(!ReadFile((HANDLE)4, 0, 1, &done, 0) && done == 0 && calls == before &&
        GetLastError() == 87);
  overlapped_eof();
  source.attributes = 0x27;
  source.create_date = 0x5821;
  source.create_time = 0x1122;
  source.create_tenths = 123;
  source.access_date = 0x5823;
  source.write_date = 0x5822;
  source.write_time = 0x3344;
  CHECK(CopyFileA("source", "destination", 1));
  CHECK(closes == 2 && copied == 4 && !memcmp(input, output, 4));
  CHECK(destination.attributes == source.attributes &&
        destination.create_date == source.create_date &&
        destination.create_time == source.create_time &&
        destination.create_tenths == source.create_tenths &&
        destination.access_date == source.access_date &&
        destination.write_date == source.write_date &&
        destination.write_time == source.write_time);
  struct startup_a startup = {.size = sizeof(startup)};
  struct process_info process = {0};
  SECURITY_ATTRIBUTES security = {.length = sizeof(security), .inherit = 1};
  char command[] = "C:\\Program Files\\Tool.exe /a  /b", env[] = "A=B\0\0";
  expected_command = command;
  CHECK(CreateProcessA(0, command, &security, &security, 1, 0, env, 0, &startup,
                       &process));
  CHECK(spawn_calls == 2 && process.process == (HANDLE)16 &&
        process.thread == (HANDLE)20 && process.pid == 7 && process.tid == 8);
  CHECK(!strcmp(command, "C:\\Program Files\\Tool.exe /a  /b"));
  process.pid = 0xfeed;
  spawn_calls = 0;
  spawn_failure = 5;
  CHECK(!CreateProcessA(0, command, &security, &security, 1, 0, env, 0,
                        &startup, &process));
  CHECK(spawn_calls == 1 && GetLastError() == 5 && process.pid == 0xfeed);
  spawn_calls=0;spawn_failure=0;
  WCHAR wide_env[]={'A','=',0x20ac,0,0};
  expected_environment="A=\x80\0\0";expected_environment_bytes=5;
  CHECK(CreateProcessA(0,command,&security,&security,1,0x400,wide_env,0,&startup,&process));
  CHECK(spawn_calls==2&&wide_env[2]==0x20ac);
  wide_env[2]=0x2603;spawn_calls=0;process.pid=0xfeed;
  CHECK(!CreateProcessA(0,command,&security,&security,1,0x400,wide_env,0,&startup,&process));
  CHECK(GetLastError()==1113&&!spawn_calls&&process.pid==0xfeed);
  /* fx-instacc round 5 (D9): an explicit lpApplicationName is opened as named, once. */
  { char tool_command[]="tool.exe /a b";spawn_calls=0;explicit_application=1;expected_environment="A=B\0\0";expected_environment_bytes=5;
    CHECK(!CreateProcessA("tool.exe",tool_command,&security,&security,1,0,env,0,&startup,&process));
    CHECK(spawn_calls==1&&GetLastError()==2);explicit_application=0;spawn_calls=0; }
  /* fx-installers: an unset cb and an NT lpDesktop are ignored, as Windows 98 does. */
  char desktop[]="WinSta0\\Default";struct startup_a loose={.size=0,.desktop=desktop};spawn_calls=0;expected_environment="A=B\0\0";
  CHECK(CreateProcessA(0,command,&security,&security,1,0,env,0,&loose,&process)&&spawn_calls==2);
  spawn_calls=0;
  injected_error=0;
  CHECK(LockFile((HANDLE)4,0x1234,2,8,1)&&io_low==0x1234&&io_high==2&&io_bytes==8&&io_flags==3);
  OVERLAPPED lock={.internal=0xfeed,.offset=0x1234,.offset_high=2};
  CHECK(!LockFileEx((HANDLE)4,3,1,8,1,&lock)&&GetLastError()==87&&lock.internal==0xfeed);
  injected_error=33;
  CHECK(!LockFileEx((HANDLE)4,3,0,8,1,&lock)&&GetLastError()==33&&lock.internal==0xfeed);
  injected_error=0;
  CHECK(UnlockFileEx((HANDLE)4,0,8,1,&lock)&&!lock.internal);
  upper_files();
  empty_drive_facade();
  volume_label_facade();
  compression_facade();
  mapped_drive=1;SetLastError(1234);
  CHECK((GetLogicalDrives()&(1u<<25))&&GetDriveTypeA("Z:\\")==4&&GetLastError()==1234);
  DWORD a,b,c,d;CHECK(!GetDiskFreeSpaceA("Z:\\",&a,&b,&c,&d)&&GetLastError()==50);
  mapped_drive=0;
  network_files();
  device_facade();
  return 0;
}
int main(void) {
  const size_t bytes = 8 * 1024 * 1024;
  void *stack = mmap(0, bytes, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  CHECK(stack != MAP_FAILED && (uintptr_t)stack + bytes <= UINT32_MAX);
  pthread_attr_t attr;
  pthread_t thread;
  CHECK(!pthread_attr_init(&attr) &&
        !pthread_attr_setstack(&attr, stack, bytes));
  CHECK(!pthread_create(&thread, &attr, run, 0) && !pthread_join(thread, 0));
  CHECK(!pthread_attr_destroy(&attr) && !munmap(stack, bytes));
  puts("PASS file wrappers offsets counts completion errors copy metadata "
       "process ambiguity");
  puts("PASS file wrappers f5-20A attributes handle information size pointer device final path");
  puts("PASS file wrappers fx-emptydrive GetLogicalDrives GetDriveType DRIVE_CDROM ERROR_NOT_READY volume space");
  puts("PASS file wrappers fx-scstart SetVolumeLabelA/W: empty drive ERROR_NOT_READY (Storm probe), CD/NTFS/share access denied, FAT label via MEDIA_SET_LABEL, illegal label 154");
  puts("PASS file wrappers fx-ntfswrite round 4 DeviceIoControl compression GetCompressedFileSize");
  return 0;
}

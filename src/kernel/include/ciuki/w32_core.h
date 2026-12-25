/* Additive F5-06 transport; native F2 syscall numbers are unchanged.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_W32_CORE_H
#define CIUKI_W32_CORE_H
#include <ciuki/w32_transport.h>
#define W32_FILE 0x109u
#define W32_SYSTEM 0x10au
#define W32_PROCESS 0x10bu
#define W32_SNAPSHOT 0x10cu
/* f5-19b P6: kernel32-private CreateProcess flag (the PROFILE_USER bit, no
 * CiukiOS meaning otherwise): the child is attached to the caller's Win16
 * group. Honoured only when the caller is the group's host. */
#define W32_SPAWN_WIN16_ATTACH 0x10000000u
/* CreateProcess dwCreationFlags the W32_PROCESS call accepts (Microsoft
 * Learn, Process Creation Flags; everything else is ERROR_INVALID_PARAMETER,
 * as are two priority classes at once): CREATE_SUSPENDED 0x4,
 * DETACHED_PROCESS 0x8, CREATE_NEW_CONSOLE 0x10, the NORMAL/IDLE/HIGH/
 * REALTIME priority classes 0x20/0x40/0x80/0x100, CREATE_NEW_PROCESS_GROUP
 * 0x200, CREATE_DEFAULT_ERROR_MODE 0x04000000 and CREATE_NO_WINDOW
 * 0x08000000. fx-oopcom: DETACHED_PROCESS is a Windows 95 flag (console
 * children only: no console of the parent; kernel32 applies it) and Wine
 * 10.0 combase starts RPCSS and every LocalServer32 EXE with it
 * (dlls/combase/rpc.c start_rpcss, create_server); CREATE_NO_WINDOW is
 * ignored for a child that is not a console application (GDI32 starts the
 * native print spooler with it). The H1 adapter reads this mask
 * (tests/host/win32/installers/host_services.py). */
/* fx-followups8 (fx-oopcom review finding 2): how the child's console is made. Windows and Wine 10.0 give a
 * DETACHED_PROCESS child no console and a CREATE_NO_WINDOW child a new console without a window, unless
 * CREATE_NEW_CONSOLE is also given (the new console wins; DETACHED wins over NO_WINDOW; Microsoft Learn,
 * Process Creation Flags: "This flag is ignored if used with either CREATE_NEW_CONSOLE or DETACHED_PROCESS";
 * Wine dlls/kernelbase/process.c create_process_params). kernel32's CreateProcess carries the choice to the
 * child in two private bits of the startup record's flags (STARTUPINFO's own flags stop at 0x2000); the
 * child's start-up code strips them from STARTUPINFO and keeps them in ConsoleFlags (Windows uses only bit 0
 * there), and kernel32's AllocConsole asks the console service for a console no window shows. */
#define W32_STARTF_NO_CONSOLE 0x40000000u
#define W32_STARTF_NO_WINDOW 0x20000000u
#define W32_STARTF_CONSOLE_PRIVATE (W32_STARTF_NO_CONSOLE | W32_STARTF_NO_WINDOW)
#define W32_CONSOLE_FLAG_NO_CONSOLE 0x80000000u
#define W32_CONSOLE_FLAG_NO_WINDOW 0x40000000u
#define W32_SPAWN_PRIORITY_FLAGS 0x000001e0u
#define W32_SPAWN_CREATION_FLAGS                                               \
  (0x00000004u | 0x00000008u | 0x00000010u | W32_SPAWN_PRIORITY_FLAGS |      \
   0x00000200u | 0x04000000u | 0x08000000u | W32_SPAWN_WIN16_ATTACH)
enum w32_file_action {
  W32_F_OPEN = 1,
  W32_F_READ,
  W32_F_WRITE,
  W32_F_SEEK,
  W32_F_TRUNCATE,
  W32_F_FLUSH,
  W32_F_STAT,
  W32_F_ATTR,
  W32_F_TIMES,
  W32_F_DELETE,
  W32_F_MOVE,
  W32_F_MKDIR,
  W32_F_RMDIR,
  W32_F_CHDIR,
  W32_F_CWD,
  W32_F_FULLPATH,
  W32_F_FIRST,
  W32_F_NEXT,
  W32_F_DISK,
  W32_F_LOCK,
  W32_F_UNLOCK,
  /* fx-hlutils: COM controls; flags is a native COM_* control or 1..5
   * (get/set timeouts, get/set mask, setup queues). */
  W32_F_COMM,
  /* fx-gap61 w32r3: FindFirstChangeNotification. WATCH: path = the
   * directory, flags = FILE_NOTIFY_CHANGE_* filter, low = bWatchSubtree;
   * result = a W32_OBJ_CHANGE handle. error: 3 no such directory, 267 not a
   * directory, 5 denied, 87 empty or unknown filter, 8 no watch left.
   * WATCH_NEXT: handle = the change handle; re-arms it
   * (FindNextChangeNotification). */
  W32_F_WATCH,
  W32_F_WATCH_NEXT,
  /* fx-ntfswrite round 4: DeviceIoControl's file-system controls on a file
   * handle (Wine 10.0 kernelbase DeviceIoControl -> NtFsControlFile).
   * flags = the control code: W32_FSCTL_GET_COMPRESSION returns the
   * COMPRESSION_FORMAT_* state in result (LZNT1 or NONE; MS-FSA 2.1.5.10.9);
   * W32_FSCTL_SET_COMPRESSION takes it in low (NONE, DEFAULT or LZNT1; MS-FSA
   * 2.1.5.10.30), needs a handle opened for reading and writing (the code's
   * FILE_READ_DATA | FILE_WRITE_DATA; a folder handle, which opens for
   * reading only here, needs read access) and converts the whole file before it
   * returns (synchronous, as on Windows), releasing the namespace lock
   * between bounded steps (CIUKI_FILE_INFO_COMPRESSION_STEP). error: 1
   * ERROR_INVALID_FUNCTION (no compression on the volume: FAT, exFAT, CD,
   * network; another control code), 5 denied, 6 bad handle, 19 read-only
   * NTFS, 87 a state outside 0-2, 112 disk full. */
  W32_F_FSCTL,
  /* fx-ntfswrite round 4: GetCompressedFileSize. path = the file; low/high =
   * the bytes a compressed or sparse NTFS file holds on disk, the file size
   * for any other file (Microsoft GetCompressedFileSizeW remarks). */
  W32_F_COMPRESSED_SIZE
};
/* FSCTL_GET_COMPRESSION, FSCTL_SET_COMPRESSION (winioctl.h CTL_CODE(
 * FILE_DEVICE_FILE_SYSTEM, 15 / 16, METHOD_BUFFERED, FILE_ANY_ACCESS /
 * FILE_READ_DATA | FILE_WRITE_DATA)) and the COMPRESSION_FORMAT_* states. */
#define W32_FSCTL_GET_COMPRESSION 0x0009003cu
#define W32_FSCTL_SET_COMPRESSION 0x0009c040u
#define W32_COMPRESSION_FORMAT_NONE 0u
#define W32_COMPRESSION_FORMAT_DEFAULT 1u
#define W32_COMPRESSION_FORMAT_LZNT1 2u
/* W32_F_DISK: validate path as an existing authorized directory (Ex query).
 * Zero retains the root/type query used by legacy disk API clients. */
#define W32_DISK_DIRECTORY 1u
/* fx-scrun: W32_F_STAT on a handle (path 0): flags names the Win32 API that
 * asks, for the [win32] file-fail record only (the answer is the same). */
#define W32_STAT_INFORMATION 0u /* GetFileInformationByHandle */
#define W32_STAT_SIZE 1u        /* GetFileSize, GetFileSizeEx */
#define W32_STAT_TYPE 2u        /* GetFileType; fx-cfgloss round 2: any handle STAT answers result 2 (FILE_TYPE_CHAR) for a character device, else 1 */
#define W32_STAT_DEVICE 3u      /* DeviceIoControl */
#define W32_STAT_FINAL_PATH 4u  /* GetFinalPathNameByHandle */
#define W32_STAT_COPY 5u        /* CopyFile's source */
#define W32_STAT_NATIVE 6u      /* NtQueryInformationFile */
#define W32_STAT_TIME 7u        /* GetFileTime */
struct ciuki_w32_file_args {
  struct ciuki_w32_header header;
  uint32_t action, handle, path, path2, buffer, bytes;
  uint32_t access, share, disposition, flags, low, high, result, error;
};
/* FAT local timestamps remain packed here; kernel32 owns FILETIME conversion.
 */
struct __attribute__((packed, aligned(4))) ciuki_w32_file_info {
  uint32_t attributes, size_low, size_high;
  uint16_t create_date, create_time, access_date, write_date, write_time;
  uint8_t create_tenths, reserved;
  char name[768], alias[40]; /* VFS UTF-8 names */
  uint64_t file_id; /* FAT location or retained unlink generation; zero if unavailable. */
  uint32_t volume_serial;
  /* fx-ntfsreparse: W32_F_FIRST/W32_F_NEXT, the reparse tag of an entry with
   * FILE_ATTRIBUTE_REPARSE_POINT (WIN32_FIND_DATA dwReserved0); zero otherwise. */
  uint32_t reparse_tag;
};
struct ciuki_w32_disk_info {
  uint32_t drives;
  uint32_t type;
  uint32_t serial;
  uint32_t cluster_bytes;
  uint32_t sector_bytes;
  uint32_t max_component;
  uint32_t free_low;
  uint32_t free_high;
  uint32_t total_low;
  uint32_t total_high;
  char label[100]; /* UTF-8; fx-ntfsbeta round 2: was 64, an NTFS label of 32 UTF-16 units takes 96 bytes */
  char filesystem[16];
  uint32_t filesystem_flags; /* FILE_* capabilities of the mounted filesystem */
};
enum w32_system_action {
  W32_S_TIME = 1,
  W32_S_MEMORY,
  W32_S_TERMINATE_PROCESS,
  W32_S_TERMINATE_THREAD,
  W32_S_THREAD_EXIT,
  W32_S_YIELD,
  W32_S_THREAD_PRIORITY,
  W32_S_PROCESS_PRIORITY,
  W32_S_QUERY_PRIORITY,
  W32_S_READ_MEMORY,
  W32_S_WRITE_MEMORY,
  /* G1: low = struct ciuki_time_zone *, extra = its size; the record is
   * the syscall-97 record (abi.h). error: 1314 without the time
   * authority, 87 for a malformed record. */
  W32_S_TIME_ZONE,
  /* G11: GetSystemPowerStatus (docs/design/power-policy.md 24): low = AC
   * (0/1/255), high = battery flag, value = percent (255 unknown), extra =
   * remaining seconds, result = full-life seconds (0xffffffff unknown). */
  W32_S_POWER,
  /* Desktop only: value=presented PID (0=query), result=pending launches.
   * low/high=earliest expiry in monotonic milliseconds. */
  W32_S_LAUNCH_FEEDBACK,
  /* Calling process only: first GetMessage ends its startup feedback. */
  W32_S_LAUNCH_IDLE,
  /* Read-only joystick enumeration/query. low=existing joystick record,
   * extra=record size. value=0 joystick enumeration/query, 1 HID caps,
   * 2 joystick state (keyboard state is never exposed),
   * 3 ciuki_joystick_identity (read-only calibration key and ambiguity).
   * No calibration, routing or configuration. */
  W32_S_JOYSTICK,
  /* fx-exitproc: ExitProcess step 1 (Microsoft ExitProcess remarks). Every
   * other thread of the calling Win32 process is terminated with exit code
   * `value`, without DLL_THREAD_DETACH, and the call returns when they have
   * stopped or after W32_EXIT_THREADS_MS. Every one is signalled before it
   * returns (fx-exitq3b): a thread still inside a kernel call at the bound
   * is terminated logically (handle signalled, mutexes abandoned) and only
   * its kernel drainage continues. result = threads terminated, extra =
   * threads still draining a kernel call (they never return to user mode).
   * error 5 when the caller is itself being terminated. */
  W32_S_EXIT_THREADS,
  /* fx-peimage round 2: the calling process's error mode (SetErrorMode,
   * GetErrorMode), kept by the kernel as Windows keeps the process's
   * default hard-error mode: low = 1 sets `value` (SEM_FAILCRITICALERRORS
   * 1, SEM_NOGPFAULTERRORBOX 2, SEM_NOALIGNMENTFAULTEXCEPT 4,
   * SEM_NOOPENFILEERRORBOX 0x8000; other bits error 87), low = 0 queries;
   * result = the mode before the call. A child process inherits it unless
   * created with CREATE_DEFAULT_ERROR_MODE (Microsoft SetErrorMode).
   * SEM_FAILCRITICALERRORS suppresses the "insert the disk" prompt
   * (w32_diagnostics.h W32_REPORT_HARD_ERROR): the error goes to the
   * process. */
  W32_S_ERROR_MODE,
  /* NtQueryInformationProcess(ProcessBasicInformation). Input: handle only;
   * PROCESS_QUERY_INFORMATION required. Outputs: value=pid, low=creator pid,
   * high=PEB, extra=exit status, result=base priority (signed). */
  W32_S_PROCESS_BASIC,
  /* Read-only metadata: handle requires PROCESS_QUERY_INFORMATION;
   * low=output ciuki_w32_process_info, extra=sizeof(record). */
  W32_S_PROCESS_INFO,
  /* NtSetInformationThread(ThreadHideFromDebugger), handle only.
   * Same security domain and THREAD_SET_INFORMATION required. */
  W32_S_THREAD_HIDE,
  /* Internal USER worker, current thread only. It remains in live_threads
   * for teardown but cannot keep a process with no application threads alive. */
  W32_S_THREAD_BACKGROUND,
  /* fx-w32user: the handle tables NtQuerySystemInformation classes 16 and
   * 64 report, enumerated as Wine 10.0 server/handle.c get_system_handles
   * does: every handle of every published Win32 process (the processes
   * Toolhelp lists), in process slot then handle order. low = array of
   * struct ciuki_w32_handle_entry, extra = its capacity in entries, at most
   * W32_HANDLES_MAX; low 0 with extra 0 counts only. Outputs: value =
   * entries written, result = handles found (above value when the array is
   * short). No kernel address is reported. */
  W32_S_HANDLES
};
#define W32_HANDLES_MAX (CIUKI_PROCESS_MAX * 64u * 64u)
/* fx-w32user: one W32_S_HANDLES row. type is enum w32_object_type;
 * attributes is OBJ_INHERIT (2) for an inheritable handle. */
struct ciuki_w32_handle_entry {
  uint32_t pid;
  uint32_t handle;
  uint32_t type;
  uint32_t access;
  uint32_t attributes;
};
_Static_assert(sizeof(struct ciuki_w32_handle_entry) == 20, "handle entry wire");
#define W32_ERROR_MODE_BITS 0x8007u
#define W32_EXIT_THREADS_MS 250u
/* fx-scperf round 2: the value of a W32_S_YIELD from USER's PeekMessage on
 * an empty queue: it yields only while a thread of the caller's own process
 * is ready at its level or above (task_yield_process), else returns at once;
 * 0 (SwitchToThread, Sleep(0)) yields whenever another thread is ready. */
#define W32_S_YIELD_PROCESS 1u
struct ciuki_w32_system_args {
  struct ciuki_w32_header header;
  uint32_t action, handle, value, low, high, extra, result, error;
};
_Static_assert(sizeof(struct ciuki_w32_file_args) == 72, "file wire");
_Static_assert(sizeof(struct ciuki_w32_file_info) == 848, "file info wire");
_Static_assert(sizeof(struct ciuki_w32_disk_info) == 160, "disk wire");
_Static_assert(sizeof(struct ciuki_w32_system_args) == 48, "system wire");
struct ciuki_w32_startup {
  uint32_t x, y, width, height, chars_x, chars_y, fill, flags, show, input,
      output, error, title;
};
struct ciuki_w32_parameters_v3 {
  struct ciuki_w32_parameters_v2 inherited;
  struct ciuki_w32_startup startup;
};
_Static_assert(sizeof(struct ciuki_w32_startup) == 52, "startup wire");
_Static_assert(sizeof(struct ciuki_w32_parameters_v3) == 84,
               "parameters v3 wire");
struct ciuki_w32_spawn_args {
  struct ciuki_w32_header header;
  uint32_t image, command, directory, environment, environment_bytes, inherit,
      flags;
  uint32_t process_handle, thread_handle, pid, tid, error;
  uint32_t startup, handle_flags;
};
_Static_assert(sizeof(struct ciuki_w32_spawn_args) == 72, "spawn wire");
/* fx-bc-ax8: handle_flags bit 4 maps the child's standard descriptors 0-2
 * from parent descriptors (STARTF_USESTDHANDLES over native pipes): byte
 * 1+n is the parent descriptor for target n, 0xff keeps the default. */
#define W32_SPAWN_STD_MAP 0x10u
/* fx-instacc round 5 (D9): handle_flags bit 5, set by kernel32 when
 * lpApplicationName is not NULL: the image is opened exactly as named,
 * relative to the caller's current directory, with no default extension
 * and no search (Microsoft Learn, CreateProcessA: "The function will not use
 * the search path ... no default extension is assumed"). */
#define W32_SPAWN_EXPLICIT_IMAGE 0x20u
#define W32_SPAWN_STD_NONE 0xffu
#define W32_SPAWN_STD_SOURCE(flags, target) (((flags) >> (8u + 8u * (target))) & 0xffu)
struct ciuki_w32_snapshot_args {
  struct ciuki_w32_header header;
  uint32_t action, handle, flags, pid, buffer, bytes, result, error;
};
struct ciuki_w32_snapshot_entry {
  uint32_t kind, id, parent, threads, priority, owner, base, bytes;
  char name[260], path[260];
};
_Static_assert(sizeof(struct ciuki_w32_snapshot_args) == 48, "snapshot wire");
_Static_assert(sizeof(struct ciuki_w32_snapshot_entry) == 552,
               "snapshot entry wire");
#endif

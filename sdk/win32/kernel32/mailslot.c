/* Mailslots: CreateMailslotA/W, GetMailslotInfo, SetMailslotInfo and
 * CreateFile on \\.\mailslot\NAME (fx-gap61 w32r3), over the kernel's call
 * 105 (struct ciuki_mailslot_args, src/kernel/proc/channel_mailslot.inc).
 *
 * Ported from Wine 10.0 dlls/kernel32/sync.c (CreateMailslotA/W,
 * GetMailslotInfo, SetMailslotInfo; the name check, the timeout encoding and
 * the information fields) and dlls/kernelbase/file.c (CreateFile on the
 * mailslot device), adapted at the kernel boundary: Wine builds NT objects
 * (NtCreateMailslotFile, FileMailslotQueryInformation) that the Wine server
 * serves; CiukiOS asks its own kernel registry. Semantics are those of the
 * Platform SDK (January 1999) CreateMailslot, GetMailslotInfo,
 * SetMailslotInfo and "Mailslots" overview, which Windows 95/98 shares:
 * one-way messages, the read timeout (0 immediate, MAILSLOT_WAIT_FOREVER
 * never), message boundaries, a read that is too small fails with
 * ERROR_INSUFFICIENT_BUFFER and leaves the message, an expired read fails
 * with ERROR_SEM_TIMEOUT.
 *
 * Handles are native descriptors (like named pipes): CloseHandle,
 * DuplicateHandle and inheritance work as for CreatePipe. A mailslot handle
 * is synchronous: Windows 9x has no overlapped I/O on mailslots, so an
 * OVERLAPPED passed to ReadFile/WriteFile receives the finished result and
 * its event is signalled (as for a non-overlapped named pipe handle).
 * Remote mailslots (\\computer\mailslot\NAME, \\domain\..., \\*\...) need the
 * NetBIOS datagram service; CiukiOS has none for them and fails these names
 * with ERROR_BAD_NETPATH (53), the Windows 98 result without a transport.
 * A local computer name is the same as \\.\ .
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
extern int32_t k32_native_call(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx);
extern int k32_native_std(HANDLE);
extern int k32_path(const char *, char out[778]);
extern int k32_narrow(const WCHAR *, char *, DWORD, DWORD);
extern int k32_computer_name_read(char *out) __attribute__((weak));
extern BOOL W32API SetEvent(HANDLE);
extern BOOL W32API ResetEvent(HANDLE);

#define MS_ERROR_FILE_NOT_FOUND 2u
#define MS_ERROR_PATH_NOT_FOUND 3u
#define MS_ERROR_TOO_MANY_OPEN_FILES 4u
#define MS_ERROR_ACCESS_DENIED 5u
#define MS_ERROR_INVALID_HANDLE 6u
#define MS_ERROR_NOT_ENOUGH_MEMORY 8u
#define MS_ERROR_SHARING_VIOLATION 32u
#define MS_ERROR_BAD_NETPATH 53u
#define MS_ERROR_INVALID_PARAMETER 87u
#define MS_ERROR_INSUFFICIENT_BUFFER 122u
#define MS_ERROR_SEM_TIMEOUT 121u
#define MS_ERROR_INVALID_NAME 123u
#define MS_ERROR_ALREADY_EXISTS 183u
#define MS_ERROR_FILENAME_EXCED_RANGE 206u
#define MS_ERROR_NOACCESS 998u
#define MS_ERROR_OPERATION_ABORTED 995u
#define MS_FILE_SHARE_READ 1u
#define MS_WAIT_FOREVER 0xffffffffu
#define MS_K32_STATUS_ERROR(e) (0xc0070000u | ((e) & 0xffffu)) /* GetOverlappedResult's encoding */

enum { MS_KNOWN = 1, MS_SLOT = 2, MS_SERVER = 4 };
static volatile uint8_t ms_kind[W32_NATIVE_FD_MAX]; /* per descriptor: 0 unknown */

static int32_t ms_call(struct ciuki_mailslot_args *a) {
  a->version = CIUKI_MAILSLOT_VERSION;
  a->size = sizeof(*a);
  return k32_native_call(CIUKI_SYS_MAILSLOT, (uintptr_t)a, 0, 0);
}
static DWORD ms_error(uint32_t action, int32_t e) {
  switch (-e) {
  case 2: return MS_ERROR_FILE_NOT_FOUND;                         /* ENOENT: no such mailslot (or it went away) */
  case 4: case 125: return MS_ERROR_OPERATION_ABORTED;            /* EINTR, ECANCELED */
  case 9: return MS_ERROR_INVALID_HANDLE;
  case 12: return MS_ERROR_NOT_ENOUGH_MEMORY;
  case 13: return MS_ERROR_ACCESS_DENIED;
  case 14: return MS_ERROR_NOACCESS;
  case 17: return MS_ERROR_ALREADY_EXISTS;                        /* EEXIST */
  case 22: return MS_ERROR_INVALID_PARAMETER;                     /* wrong end, message over the maximum */
  case 23: case 24: return MS_ERROR_TOO_MANY_OPEN_FILES;
  case 28: return MS_ERROR_NOT_ENOUGH_MEMORY;                     /* ENOSPC: the queue or the name table is full */
  case 36: return MS_ERROR_INVALID_NAME;                          /* ENAMETOOLONG */
  case 90: return MS_ERROR_INSUFFICIENT_BUFFER;                   /* EMSGSIZE: the message stays queued */
  case 110: return MS_ERROR_SEM_TIMEOUT;                          /* ETIMEDOUT */
  default: (void)action; return 31;
  }
}
void k32_mailslot_forget(int fd) {
  if (fd >= 0 && (uint32_t)fd < W32_NATIVE_FD_MAX) ms_kind[fd] = 0;
}
/* The cached kind of a descriptor; an unknown one (inherited, duplicated)
 * is asked once. */
static int ms_kind_of(int fd) {
  if (fd < 0 || (uint32_t)fd >= W32_NATIVE_FD_MAX) return 0;
  uint8_t k = ms_kind[fd];
  if (k & MS_KNOWN) return k;
  struct ciuki_mailslot_args a = {.action = CIUKI_MAILSLOT_INFO, .fd = fd};
  int32_t r = ms_call(&a);
  k = MS_KNOWN;
  if (!r) k |= MS_SLOT | MS_SERVER;
  else if (r == -22) k |= MS_SLOT;   /* EINVAL: a mailslot, but a client end */
  ms_kind[fd] = k;
  return k;
}
int k32_mailslot_is(HANDLE h) { return (ms_kind_of(k32_native_std(h)) & MS_SLOT) != 0; }
void k32_mailslot_closing(int fd) {
  if (fd >= 0 && (uint32_t)fd < W32_NATIVE_FD_MAX && (ms_kind[fd] & MS_SERVER)) {
    struct ciuki_mailslot_args a = {.action = CIUKI_MAILSLOT_CANCEL, .fd = fd};
    ms_call(&a);   /* a read blocked in another thread ends as aborted */
  }
  k32_mailslot_forget(fd);
}
static uint32_t ms_len(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static int ms_lower_equal(const char *a, const char *b, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
    if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
    if (x != y) return 0;
  }
  return 1;
}
/* "\\HOST\mailslot\NAME" (either slash): 0 not a mailslot name, 1 a local
 * one (HOST is "." or this computer), 2 a remote one. *tail is NAME. */
static int ms_name(const char *name, const char **tail) {
  static const char device[] = "mailslot";
  if (!name || (name[0] != '\\' && name[0] != '/') || (name[1] != '\\' && name[1] != '/'))
    return 0;
  const char *host = name + 2, *p = host;
  while (*p && *p != '\\' && *p != '/') p++;
  uint32_t host_len = (uint32_t)(p - host);
  if (!host_len || !*p) return 0;
  p++;
  for (unsigned i = 0; i < sizeof(device) - 1; i++)
    if ((p[i] | 32) != device[i]) return 0;
  p += sizeof(device) - 1;
  if (*p && *p != '\\' && *p != '/') return 0;
  *tail = *p ? p + 1 : p;
  if (host_len == 1 && host[0] == '.') return 1;
  char local[40];
  if (k32_computer_name_read && k32_computer_name_read(local) && ms_len(local) == host_len &&
      ms_lower_equal(local, host, host_len))
    return 1;
  return 2;
}
int k32_mailslot_name(const char *name) {
  const char *tail;
  return ms_name(name, &tail) != 0;
}
/* The kernel's name: NAME with backslash separators, as UTF-8. */
static int ms_kernel_name(const char *tail, char out[778]) {
  if (!*tail) { SetLastError(MS_ERROR_INVALID_NAME); return 0; }
  if (!k32_path(tail, out)) return 0;
  for (char *c = out; *c; c++)
    if (*c == '/') *c = '\\';
  if (!out[0]) { SetLastError(MS_ERROR_INVALID_NAME); return 0; }
  return 1;
}
static HANDLE ms_install(struct ciuki_mailslot_args *a, uint8_t kind) {
  if ((uint32_t)a->fd >= W32_NATIVE_FD_MAX) {
    k32_native_call(CIUKI_SYS_CLOSE, (uint32_t)a->fd, 0, 0);
    SetLastError(MS_ERROR_TOO_MANY_OPEN_FILES);
    return K32_INVALID;
  }
  ms_kind[a->fd] = kind;
  SetLastError(0);
  return (HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(a->fd);
}

HANDLE W32API CreateMailslotA(const char *name, DWORD max_message, DWORD read_timeout, SECURITY_ATTRIBUTES *sa) {
  const char *tail;
  char utf8[778];
  if (!name) { SetLastError(MS_ERROR_PATH_NOT_FOUND); return K32_INVALID; }   /* Wine: RtlDosPathNameToNtPathName_U fails */
  if (ms_len(name) >= 260) { SetLastError(MS_ERROR_FILENAME_EXCED_RANGE); return K32_INVALID; }
  if (ms_name(name, &tail) != 1) { SetLastError(MS_ERROR_INVALID_NAME); return K32_INVALID; }
  if (!ms_kernel_name(tail, utf8)) return K32_INVALID;
  struct ciuki_mailslot_args a = {.action = CIUKI_MAILSLOT_CREATE, .name = K32_PTR(utf8), .name_bytes = ms_len(utf8),
                                  .max_message = max_message, .timeout = read_timeout,
                                  .mode = sa && sa->inherit ? 0 : CIUKI_MAILSLOT_CLOEXEC};
  int32_t r = ms_call(&a);
  if (r) { SetLastError(ms_error(CIUKI_MAILSLOT_CREATE, r)); return K32_INVALID; }
  return ms_install(&a, MS_KNOWN | MS_SLOT | MS_SERVER);
}
HANDLE W32API CreateMailslotW(const WCHAR *name, DWORD max_message, DWORD read_timeout, SECURITY_ATTRIBUTES *sa) {
  char a[262];
  if (!name) { SetLastError(MS_ERROR_PATH_NOT_FOUND); return K32_INVALID; }
  if (!k32_narrow(name, a, sizeof(a), MS_ERROR_INVALID_NAME)) return K32_INVALID;
  return CreateMailslotA(a, max_message, read_timeout, sa);
}

/* CreateFile on \\.\mailslot\NAME (files.c routes it here): a client end,
 * write only. Platform SDK: the client opens with GENERIC_WRITE and
 * FILE_SHARE_READ and an existing disposition; Wine's mailslot_open_file
 * refuses a share mode without FILE_SHARE_READ with a sharing violation. */
HANDLE k32_mailslot_open(const char *name, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD flags) {
  const char *tail;
  char utf8[778];
  (void)access; (void)flags;
  int kind = ms_name(name, &tail);
  if (!kind) { SetLastError(MS_ERROR_INVALID_NAME); return K32_INVALID; }
  if (kind == 2) { SetLastError(MS_ERROR_BAD_NETPATH); return K32_INVALID; }
  if (!ms_kernel_name(tail, utf8)) return K32_INVALID;
  if (!(share & MS_FILE_SHARE_READ)) { SetLastError(MS_ERROR_SHARING_VIOLATION); return K32_INVALID; }
  struct ciuki_mailslot_args a = {.action = CIUKI_MAILSLOT_OPEN, .name = K32_PTR(utf8), .name_bytes = ms_len(utf8),
                                  .mode = sa && sa->inherit ? 0 : CIUKI_MAILSLOT_CLOEXEC};
  int32_t r = ms_call(&a);
  if (r) { SetLastError(ms_error(CIUKI_MAILSLOT_OPEN, r)); return K32_INVALID; }
  return ms_install(&a, MS_KNOWN | MS_SLOT);
}

/* ReadFile/WriteFile on a mailslot handle (files.c). */
BOOL k32_mailslot_rw(HANDLE h, void *data, DWORD n, DWORD *done, OVERLAPPED *ov, int write) {
  int fd = k32_native_std(h);
  if (done) *done = 0;
  if (!done && !ov) { SetLastError(MS_ERROR_INVALID_PARAMETER); return 0; }
  if (!data && n) { SetLastError(MS_ERROR_NOACCESS); return 0; }
  if (ov) {
    HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
    ov->internal = 0x103u;   /* STATUS_PENDING until the call returns */
    ov->internal_high = 0;
    if (event) ResetEvent(event);
  }
  struct ciuki_mailslot_args a = {.action = write ? CIUKI_MAILSLOT_WRITE : CIUKI_MAILSLOT_READ, .fd = fd,
                                  .buffer = K32_PTR(data), .bytes = n};
  int32_t r = ms_call(&a);
  if (ov) {
    HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
    ov->internal_high = a.result;
    __atomic_store_n(&ov->internal, r ? (uintptr_t)MS_K32_STATUS_ERROR(ms_error(a.action, r)) : 0, __ATOMIC_RELEASE);
    if (event) SetEvent(event);
  }
  if (done) *done = a.result;
  if (r) { SetLastError(ms_error(a.action, r)); return 0; }
  return 1;
}

BOOL W32API GetMailslotInfo(HANDLE h, DWORD *max_message, DWORD *next_size, DWORD *count, DWORD *read_timeout) {
  int fd = k32_native_std(h);
  if (fd < 0 || !(ms_kind_of(fd) & MS_SLOT)) { SetLastError(MS_ERROR_INVALID_HANDLE); return 0; }
  struct ciuki_mailslot_args a = {.action = CIUKI_MAILSLOT_INFO, .fd = fd};
  int32_t r = ms_call(&a);
  if (r) { SetLastError(ms_error(a.action, r)); return 0; }
  if (max_message) *max_message = a.max_message;
  if (next_size) *next_size = a.next_size;          /* MAILSLOT_NO_MESSAGE when empty */
  if (count) *count = a.count;
  if (read_timeout) *read_timeout = a.timeout;
  return 1;
}
BOOL W32API SetMailslotInfo(HANDLE h, DWORD read_timeout) {
  int fd = k32_native_std(h);
  if (fd < 0 || !(ms_kind_of(fd) & MS_SLOT)) { SetLastError(MS_ERROR_INVALID_HANDLE); return 0; }
  struct ciuki_mailslot_args a = {.action = CIUKI_MAILSLOT_SET_TIMEOUT, .fd = fd, .timeout = read_timeout};
  int32_t r = ms_call(&a);
  if (r) { SetLastError(ms_error(a.action, r)); return 0; }
  return 1;
}

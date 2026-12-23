/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <ciuki/dosdevice.h>
#include "trace_checkpoint.h"
#include "io_status.h"
extern BOOL W32API ReadConsoleA(HANDLE,void *,DWORD,DWORD *,void *) __attribute__((weak));
extern BOOL W32API WriteConsoleA(HANDLE,const void *,DWORD,DWORD *,void *) __attribute__((weak));
extern BOOL W32API GetConsoleMode(HANDLE,DWORD *) __attribute__((weak));
extern int k32_console_handle(HANDLE) __attribute__((weak));
extern HANDLE k32_console_open(int) __attribute__((weak));
extern BOOL k32_console_active(void) __attribute__((weak));
extern int k32_from_utf8(const char *, char *, DWORD);
/* fx-bc-ax8 (AX-17): native standard streams (w32/console.h). Windows
 * semantics on top of the native descriptor: ReadFile at the end of a pipe
 * fails with ERROR_BROKEN_PIPE, WriteFile to a pipe without a reader fails
 * with ERROR_NO_DATA, a file at its end reads 0 bytes successfully. */
/* ebx, ecx, edx of the native call: a descriptor or a pointer first. */
#ifdef W32_HOST_MODEL
extern int32_t k32_native_host_gate(uint32_t, uintptr_t, uintptr_t, uint32_t) __attribute__((weak));
#endif
static int32_t native_gate(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx) {
#ifdef W32_HOST_MODEL
  return k32_native_host_gate ? k32_native_host_gate(op, ebx, ecx, edx) : -38;
#else
  int32_t result;
  __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
                   : "=a"(result)
                   : "a"(op), "b"(ebx), "c"(ecx), "d"(edx), "S"(0), "D"(0)
                   : "memory", "cc");
  return result;
#endif
}
/* fx-bc-ax8 round 4: the named pipe layer (npipe.c) shares the gate. */
int32_t k32_native_call(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx) { return native_gate(op, ebx, ecx, edx); }
extern void k32_comm_opened(const char *, HANDLE, DWORD) __attribute__((weak));
/* fx-gap61 w32r4: ReadFile/WriteFile on a COM port KERNEL32 opened (comm.c). */
extern int k32_comm_io(HANDLE, void *, DWORD, DWORD *, OVERLAPPED *, int, BOOL *) __attribute__((weak));
extern int k32_npipe_name(const char *) __attribute__((weak));
extern HANDLE k32_npipe_open(const char *, DWORD, SECURITY_ATTRIBUTES *, DWORD) __attribute__((weak));
extern int k32_npipe_is(HANDLE) __attribute__((weak));
extern BOOL k32_npipe_rw(HANDLE, void *, DWORD, DWORD *, OVERLAPPED *, int) __attribute__((weak));
extern void k32_npipe_forget(int) __attribute__((weak));
extern void k32_npipe_closing(int) __attribute__((weak));
extern BOOL k32_npipe_flush(int) __attribute__((weak));
/* fx-gap61 w32r3: mailslots (mailslot.c) share the native descriptor handles. */
extern int k32_mailslot_name(const char *) __attribute__((weak));
extern HANDLE k32_mailslot_open(const char *, DWORD, DWORD, SECURITY_ATTRIBUTES *, DWORD) __attribute__((weak));
extern int k32_mailslot_is(HANDLE) __attribute__((weak));
extern BOOL k32_mailslot_rw(HANDLE, void *, DWORD, DWORD *, OVERLAPPED *, int) __attribute__((weak));
extern void k32_mailslot_forget(int) __attribute__((weak));
extern void k32_mailslot_closing(int) __attribute__((weak));
extern BOOL k32_overlapped_result(OVERLAPPED *, DWORD *, BOOL) __attribute__((weak));
/* fx-safedisc round 4: \\.\Secdrv and the NT drive names (ntdevice.c) share
 * the native descriptor handles. */
extern int k32_ntdev_name(const char *) __attribute__((weak));
extern HANDLE k32_ntdev_open(const char *, DWORD, DWORD, SECURITY_ATTRIBUTES *, DWORD, DWORD) __attribute__((weak));
extern int k32_ntdev_is(HANDLE) __attribute__((weak));
extern void k32_ntdev_volume(struct ciuki_w32_disk_info *) __attribute__((weak));
extern void k32_protect_hex(const char *, unsigned, ...) __attribute__((weak));
extern BOOL k32_ntdev_seek(HANDLE, int64_t, uint64_t *, DWORD) __attribute__((weak));
extern BOOL k32_ntdev_rw(HANDLE, void *, DWORD, DWORD *, OVERLAPPED *, int) __attribute__((weak));
extern BOOL k32_ntdev_ioctl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *, OVERLAPPED *) __attribute__((weak));
extern void k32_ntdev_forget_locked(int) __attribute__((weak));
extern void k32_ntdev_copy_locked(int, int) __attribute__((weak));
extern void k32_ntdev_handles_lock(void) __attribute__((weak));
extern void k32_ntdev_handles_unlock(void) __attribute__((weak));
static void native_handles_lock(void) { if (k32_ntdev_handles_lock) k32_ntdev_handles_lock(); }
static void native_handles_unlock(void) { if (k32_ntdev_handles_unlock) k32_ntdev_handles_unlock(); }
extern int k32_protect_on(void) __attribute__((weak));
extern void k32_protect(const char *, const char *) __attribute__((weak));
static void npipe_forget(int fd) { if (k32_npipe_forget) k32_npipe_forget(fd); }
static DWORD native_error(int32_t e) {
  return e == -32 ? 232 : e == -9 ? 6 : e == -14 ? 998 : e == -22 ? 87 : e == -28 ? 112 : e == -5 ? 1117 : 31;
}
int k32_native_std(HANDLE h) {
  uint32_t v = (uint32_t)(uintptr_t)h;
  return v >= W32_NATIVE_STD_BASE && v < W32_NATIVE_STD_HANDLE(W32_NATIVE_FD_MAX) && !(v & 3) ? (int)((v - W32_NATIVE_STD_BASE) / 4) : -1;
}
static HANDLE native_handle(int32_t fd) { return (HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(fd); }
static int ntdev_handle(HANDLE h) { return k32_native_std(h) >= 0 && k32_ntdev_is && k32_ntdev_is(h); }
/* HANDLE_FLAG_INHERIT is the descriptor's FD_CLOEXEC, inverted. */
static BOOL native_inherit(int fd, BOOL inherit) {
  int32_t r = native_gate(CIUKI_SYS_FCNTL, (uint32_t)fd, F_SETFD, inherit ? 0 : FD_CLOEXEC);
  if (r) { SetLastError(native_error(r)); return 0; }
  return 1;
}
int k32_native_inheritable(HANDLE h) {
  int fd = k32_native_std(h);
  int32_t r = fd < 0 ? -9 : native_gate(CIUKI_SYS_FCNTL, (uint32_t)fd, F_GETFD, 0);
  return r < 0 ? r : !(r & FD_CLOEXEC);
}
BOOL k32_native_set_inherit(HANDLE h, BOOL inherit) {
  int fd = k32_native_std(h);
  if (fd < 0) { SetLastError(6); return 0; }
  return native_inherit(fd, inherit);
}
/* DuplicateHandle within this process: a new descriptor of the same pipe or
 * file (dup), with its own inheritance; DUPLICATE_CLOSE_SOURCE closes h. */
BOOL k32_native_duplicate(HANDLE h, HANDLE *out, BOOL inherit, DWORD options) {
  int fd = k32_native_std(h);
  native_handles_lock();
  int32_t copy = fd < 0 ? -9 : native_gate(CIUKI_SYS_DUP, (uint32_t)fd, 0, 0);
  if (copy < 0) { native_handles_unlock(); SetLastError(native_error(copy)); return 0; }
  if ((uint32_t)copy >= W32_NATIVE_FD_MAX) { native_gate(CIUKI_SYS_CLOSE, (uint32_t)copy, 0, 0); native_handles_unlock(); SetLastError(4); return 0; }
  if (!native_inherit(copy, inherit)) { native_gate(CIUKI_SYS_CLOSE, (uint32_t)copy, 0, 0); native_handles_unlock(); return 0; }
  if (k32_ntdev_copy_locked) k32_ntdev_copy_locked(fd, copy);
  if (options & 1) {
    if (k32_npipe_closing) k32_npipe_closing(fd);
    if (k32_mailslot_closing) k32_mailslot_closing(fd);
    if (k32_ntdev_forget_locked) k32_ntdev_forget_locked(fd);
    native_gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0);
  }
  npipe_forget(copy);
  if (k32_mailslot_forget) k32_mailslot_forget(copy);
  native_handles_unlock();
  if (out) *out = native_handle(copy);
  return 1;
}
/* CreatePipe: an anonymous pipe over the kernel byte pipe (one direction,
 * 4096-byte ring; the size is a hint, as Windows treats it). Handles are
 * inheritable when the security attributes say so. */
BOOL W32API CreatePipe(HANDLE *read, HANDLE *write, SECURITY_ATTRIBUTES *sa, DWORD size) {
  (void)size;
  if (!read || !write) { SetLastError(87); return 0; }
  int32_t fds[2] = {-1, -1};
  int32_t r = native_gate(CIUKI_SYS_CHANNEL_PAIR, (uintptr_t)fds, CIUKI_CHANNEL_PIPE, 0);
  if (r) { SetLastError(r == -24 ? 4 : native_error(r)); return 0; }
  BOOL inherit = sa && sa->inherit;
  if ((uint32_t)fds[0] >= W32_NATIVE_FD_MAX || (uint32_t)fds[1] >= W32_NATIVE_FD_MAX ||
      !native_inherit(fds[0], inherit) || !native_inherit(fds[1], inherit)) {
    native_gate(CIUKI_SYS_CLOSE, (uint32_t)fds[0], 0, 0); native_gate(CIUKI_SYS_CLOSE, (uint32_t)fds[1], 0, 0);
    SetLastError(4); return 0;
  }
  npipe_forget(fds[0]); npipe_forget(fds[1]);
  *read = native_handle(fds[0]); *write = native_handle(fds[1]);
  return 1;
}
/* 0 failure, else FILE_TYPE_DISK/CHAR/PIPE from the descriptor's mode. */
static DWORD native_type(int fd) {
  struct ciuki_stat st;
  if (native_gate(CIUKI_SYS_FSTAT, (uint32_t)fd, (uintptr_t)&st, 0)) return 0;
  uint32_t kind = st.st_mode & 0170000u;
  return kind == 0010000u ? 3 : kind == 0020000u ? 2 : 1;
}
static BOOL native_io(int fd, void *data, DWORD n, DWORD *done, OVERLAPPED *ov, int write) {
  if (done) *done = 0;
  if (ov || !done || (!data && n)) { SetLastError(87); return 0; }
  if (!n) return 1;
  DWORD total = 0;
  for (;;) {
    int32_t r = native_gate(write ? CIUKI_SYS_WRITE : CIUKI_SYS_READ, (uint32_t)fd,
                           (uintptr_t)((uint8_t *)data + total), n - total);
    if (r == -4) continue;                                       /* EINTR */
    if (r < 0) { if (total) break; SetLastError(native_error(r)); return 0; }
    if (!r) {
      if (write && !total) { SetLastError(1117); return 0; }
      if (!write && native_type(fd) == 3) { SetLastError(109); return 0; }   /* ERROR_BROKEN_PIPE */
      break;
    }
    total += (DWORD)r;
    if (!write || total == n) break;                             /* a read returns what is available */
  }
  *done = total;
  return 1;
}
BOOL k32_native_close(HANDLE h) {
  int fd = k32_native_std(h);
  if (fd >= 0 && k32_npipe_closing) k32_npipe_closing(fd);   /* closing cancels pending pipe I/O */
  if (fd >= 0 && k32_mailslot_closing) k32_mailslot_closing(fd);
  native_handles_lock();
  if (fd >= 0 && k32_ntdev_forget_locked) k32_ntdev_forget_locked(fd);
  int32_t r = fd < 0 ? -9 : native_gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0);
  native_handles_unlock();
  if (r) { SetLastError(native_error(r)); return 0; }
  return 1;
}
int k32_file(struct ciuki_w32_file_args *a) {
  a->header = K32_HEADER(W32_FILE, *a);
  if (!k32_status(w32_ciuki_call(a, sizeof(*a))))
    return 0;
  if (a->error && !(a->error == 183 && a->action == W32_F_OPEN)) {
    SetLastError(a->error);
    return 0;
  }
  return 1;
}
#include "network_file.inc"
/* fx-safedisc round 6: an open of a \\.\ device name in a traced process
 * (\\.\Secdrv, the SoftICE and monitor names a protection probes): the
 * name, the access and the result. */
static void device_protect(const char *name, DWORD access, HANDLE h) {
  if (!name || (name[0] != '\\' && name[0] != '/') || (name[1] != '\\' && name[1] != '/') || name[2] != '.' ||
      (name[3] != '\\' && name[3] != '/') || !k32_protect_on || !k32_protect || !k32_protect_on())
    return;
  DWORD error = h == K32_INVALID ? GetLastError() : 0;
  char detail[100];
  unsigned at = 0;
  static const char a[] = "access-", e[] = ":error-", n[] = ":name-";
  for (const char *p = a; *p; p++) detail[at++] = *p;
  for (int shift = 28; shift >= 0; shift -= 4) detail[at++] = "0123456789abcdef"[(access >> shift) & 15];
  for (const char *p = e; *p; p++) detail[at++] = *p;
  for (int shift = 28; shift >= 0; shift -= 4) detail[at++] = "0123456789abcdef"[(error >> shift) & 15];
  for (const char *p = n; *p; p++) detail[at++] = *p;
  for (const char *p = name + 4; *p && at < sizeof(detail) - 1; p++) detail[at++] = *p;
  detail[at] = 0;
  k32_protect("CreateFile", detail);   /* the last error is unchanged */
}
static HANDLE create_file(const char *name, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition,
                          DWORD flags);
/* fx-ndis round 31 (lead decision 4): NDIS control devices (ndisdev.c). */
extern int k32_ndisdev_name(const char *) __attribute__((weak));
extern HANDLE k32_ndisdev_open(const char *, DWORD, DWORD, DWORD) __attribute__((weak));   /* round 32: + flags */
extern int k32_ndisdev_handle(HANDLE) __attribute__((weak));
extern BOOL k32_ndisdev_ioctl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *, OVERLAPPED *) __attribute__((weak));
HANDLE W32API CreateFileA(const char *name, DWORD access, DWORD share,
                          SECURITY_ATTRIBUTES *sa, DWORD disposition,
                          DWORD flags, HANDLE template) {
  (void)template;
  HANDLE h = create_file(name, access, share, sa, disposition, flags);
  device_protect(name, access, h);
  return h;
}
/* fx-cfgloss round 2: CON, CONIN$ and CONOUT$ (also C:\x\CON.txt or
 * \\.\CON) in a console process. Microsoft Learn CreateFile, "Consoles":
 * CON opens the input with GENERIC_READ, the output with GENERIC_WRITE, and
 * fails ERROR_FILE_NOT_FOUND with both. GetFileAttributes of the name lets
 * the kernel's device classification check its folder (ERROR_PATH_NOT_FOUND,
 * Wine 10.0 RtlDosPathNameToNtPathName_U). Without a console the kernel
 * answers ERROR_INVALID_HANDLE and creates nothing.
 * fx-w32files item 3: CON decides by the file rights the access maps to
 * (Wine 10.0 server/console.c console_device_open_file: the generic bits
 * through the file mapping, FILE_WRITE_DATA the output, the output with
 * FILE_READ_DATA refused), so GENERIC_ALL is read and write: not found, as
 * the Microsoft table's GENERIC_READ | GENERIC_WRITE. \\.\ and \\?\ forms
 * of the three names are the same devices (ciuki/dosdevice.h). CONOUT$
 * opens the process's output pseudo-handle: KERNEL32 records no active
 * screen buffer (SetConsoleActiveScreenBuffer is the console server's). */
static DWORD console_rights(DWORD access) {
  if (access & 0x80000000u) access |= 0x00120089u; /* GENERIC_READ: FILE_GENERIC_READ */
  if (access & 0x40000000u) access |= 0x00120116u; /* GENERIC_WRITE: FILE_GENERIC_WRITE */
  if (access & 0x20000000u) access |= 0x001200a0u; /* GENERIC_EXECUTE: FILE_GENERIC_EXECUTE */
  if (access & 0x10000000u) access |= 0x001f01ffu; /* GENERIC_ALL: FILE_ALL_ACCESS */
  return access & 0x0fffffffu;
}
static HANDLE console_file(const char *name, const struct ciuki_dos_device *d, DWORD access,
                           DWORD disposition) {
  if (disposition < 1 || disposition > 5) {
    SetLastError(87);
    return K32_INVALID;
  }
  if (GetFileAttributesA(name) == ~0u)
    return K32_INVALID;
  int output = d->kind == CIUKI_DOSDEV_CONOUT;
  if (d->kind == CIUKI_DOSDEV_CON) {
    DWORD rights = console_rights(access);
    int read = (rights & 1u) != 0, write = (rights & 2u) != 0;
    if (read && write) {
      SetLastError(2);
      return K32_INVALID;
    }
    output = write;
  }
  HANDLE h = k32_console_open(output);
  if (h != K32_INVALID)
    SetLastError(0);
  return h;
}
static HANDLE create_file(const char *name, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition,
                          DWORD flags) {
  struct ciuki_dos_device device;
  if (ciuki_dos_device_name(name, &device) && device.kind >= CIUKI_DOSDEV_CON && k32_console_open &&
      k32_console_active && k32_console_active())
    return console_file(name, &device, access, disposition);
  /* NT device names first (\\.\Secdrv, \\.\CdRomN): the NDIS call refuses non-administrators before
   * it looks the name up (fx-ndis review r1 finding 2). */
  if (k32_ntdev_name && k32_ntdev_name(name)) return k32_ntdev_open(name, access, share, sa, disposition, flags);
  /* A \\.\ name an NDIS driver registered; any other falls through. */
  if (k32_ndisdev_name && k32_ndisdev_name(name)) {
    HANDLE ndis = k32_ndisdev_open(name, access, share, flags);
    if (ndis != K32_INVALID || GetLastError() != 2) return ndis;
  }
  if (k32_npipe_name && k32_npipe_name(name)) return k32_npipe_open(name, access, sa, flags);
  if (k32_mailslot_name && k32_mailslot_name(name)) return k32_mailslot_open(name, access, share, sa, flags);
  char captured[778];
  if (file_captured(name,captured)) name=captured;
  DWORD prepared=file_prepare_drive(name);
  if(prepared){SetLastError(prepared);return K32_INVALID;}
  char path[778];
  if (!k32_path(name, path))
    return K32_INVALID;
  /* fx-w32files item 1: every handle also asks SYNCHRONIZE and
   * FILE_READ_ATTRIBUTES (Wine 10.0 kernelbase CreateFileW: "NtCreateFile(
   * &ret, access | SYNCHRONIZE | FILE_READ_ATTRIBUTES, ..."); the kernel
   * maps and classifies the rest. */
  struct ciuki_w32_file_args a = {.action = W32_F_OPEN,
                                  .path = K32_PTR(path),
                                  .access = access | 0x00100000u | 0x00000080u,
                                  .share = share,
                                  .disposition = disposition,
                                  .flags = (flags & ~0x10000u) |
                                           (sa && sa->inherit ? 0x10000u : 0)};
  if (!k32_file(&a)) {
    DWORD error=GetLastError();
    if (error!=5 && error!=86 && error!=2250 && error!=1201) return K32_INVALID;
    DWORD restored=file_authenticate(name,access);
    if (restored) { SetLastError(restored==1223?1223:error);return K32_INVALID; }
    a.error=0;a.result=0;
    if (!k32_file(&a)) return K32_INVALID;
  }
  if (disposition == 2 || disposition == 4)
    SetLastError(a.error);
  if (k32_comm_opened)   /* COM ports: COMMTIMEOUTS, overlapped I/O with FILE_FLAG_OVERLAPPED */
    k32_comm_opened(name, (HANDLE)(uintptr_t)a.result, flags);
  return (HANDLE)(uintptr_t)a.result;
}
static BOOL io(HANDLE h, void *data, DWORD n, DWORD *done, OVERLAPPED *ov,
               DWORD op) {
  if (done)
    *done = 0;
  if ((!data && n) || (!done && !ov)) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_file_args a = {.action = op,
                                  .handle = K32_PTR(h),
                                  .buffer = K32_PTR(data),
                                  .bytes = n,
                                  .flags = ov ? 0x10000u : 0,
                                  .low = ov ? ov->offset : 0,
                                  .high = ov ? ov->offset_high : 0};
  int ok = k32_file(&a);
  if (done)
    *done = a.result;
  if (ov) {
    /* fx-gtatexconv round 2: a positioned read at or after the end of the
     * file (the kernel answers ERROR_HANDLE_EOF with 0 bytes) completes with
     * STATUS_END_OF_FILE, InternalHigh 0 and the event set, as Windows'
     * synchronous-handle read does (Wine 10.0 ntdll/tests/file.c
     * test_read_write); GetOverlappedResult then answers FALSE with
     * ERROR_HANDLE_EOF and 0 bytes, as for a Windows read that pended
     * (kernel32/tests/file.c test_overlapped_read). Windows XP's overlapped
     * handle fails such a read at once, as here, but leaves Internal at
     * STATUS_PENDING and the event reset, a state in which GetOverlappedResult
     * waits for ever; the completed state above is the one every caller can
     * use. */
    DWORD error = ok ? 0 : GetLastError();
    ov->internal = ok ? 0 : op == W32_F_READ && error == 38 ? 0xc0000011u : 0xc0070000u | (error & 65535);
    ov->internal_high = a.result;
    if (ov->event) {
      struct ciuki_w32_object_args e = {.header = {1, sizeof(e), W32_OBJECT, 0},
                                        .action = W32_OBJ_SET,
                                        .handle = K32_PTR(ov->event)};
      w32_ciuki_call(&e, sizeof(e));
    }
  }
  return ok;
}
BOOL W32API ReadFile(HANDLE h, void *p, DWORD n, DWORD *done, OVERLAPPED *ov) {
  if(ntdev_handle(h))return k32_ntdev_rw(h,p,n,done,ov,0);
  if(k32_native_std(h)>=0 && k32_npipe_is && k32_npipe_is(h))return k32_npipe_rw(h,p,n,done,ov,0);
  if(k32_native_std(h)>=0 && k32_mailslot_is && k32_mailslot_is(h))return k32_mailslot_rw(h,p,n,done,ov,0);
  if(k32_native_std(h)>=0)return native_io(k32_native_std(h),p,n,done,ov,0);
  if(k32_console_handle && k32_console_handle(h)){if(ov){SetLastError(87);return 0;}return ReadConsoleA(h,p,n,done,0);}
  BOOL comm;
  if (k32_comm_io && k32_comm_io(h, p, n, done, ov, 0, &comm)) return comm;
  return io(h, p, n, done, ov, W32_F_READ);
}
BOOL W32API WriteFile(HANDLE h, const void *p, DWORD n, DWORD *done,
                      OVERLAPPED *ov) {
  if(ntdev_handle(h))return k32_ntdev_rw(h,(void *)p,n,done,ov,1);
  if(k32_native_std(h)>=0 && k32_npipe_is && k32_npipe_is(h))return k32_npipe_rw(h,(void *)p,n,done,ov,1);
  if(k32_native_std(h)>=0 && k32_mailslot_is && k32_mailslot_is(h))return k32_mailslot_rw(h,(void *)p,n,done,ov,1);
  if(k32_native_std(h)>=0)return native_io(k32_native_std(h),(void *)p,n,done,ov,1);
  if(k32_console_handle && k32_console_handle(h)){if(ov){SetLastError(87);return 0;}return WriteConsoleA(h,p,n,done,0);}
  BOOL comm;
  if (k32_comm_io && k32_comm_io(h, (void *)p, n, done, ov, 1, &comm)) return comm;
  return io(h, (void *)p, n, done, ov, W32_F_WRITE);
}
BOOL W32API GetOverlappedResult(HANDLE h, OVERLAPPED *ov, DWORD *done,
                                BOOL wait) {
  (void)h;
  if (!ov || !done) {
    SetLastError(87);
    return 0;
  }
  if (k32_overlapped_result) return k32_overlapped_result(ov, done, wait);
  if (ov->internal) {
    /* Every completed status reports InternalHigh (Wine 10.0 kernelbase
     * GetOverlappedResultEx, npipe.c k32_overlapped_result): 0 for
     * STATUS_END_OF_FILE (fx-gtatexconv round 2). */
    if(ov->internal!=259)*done=(DWORD)ov->internal_high;
    SetLastError(ov->internal == 259 ? 996 : k32_io_error(ov->internal));
    return 0;
  }
  *done = (DWORD)ov->internal_high;
  return 1;
}
DWORD W32API SetFilePointer(HANDLE h, LONG low, LONG *high, DWORD method) {
  if (ntdev_handle(h) && k32_ntdev_seek) {
    uint64_t position;
    int64_t distance = high ? (int64_t)((uint64_t)(DWORD)*high << 32 | (DWORD)low) : low;
    if (!k32_ntdev_seek(h, distance, &position, method)) return ~0u;
    if (high) *high = (LONG)(position >> 32);
    if ((DWORD)position == ~0u) SetLastError(0);
    return (DWORD)position;
  }
  struct ciuki_w32_file_args a = {.action = W32_F_SEEK,
                                  .handle = K32_PTR(h),
                                  .low = (DWORD)low,
                                  .high = high      ? (DWORD)*high
                                          : low < 0 ? ~0u
                                                    : 0,
                                  .flags = method};
  if (!k32_file(&a))
    return ~0u;
  if (high)
    *high = (LONG)a.high;
  if (a.low == ~0u)
    SetLastError(0);
  return a.low;
}
static BOOL handle_call(HANDLE h, DWORD op) {
  struct ciuki_w32_file_args a = {.action = op, .handle = K32_PTR(h)};
  return k32_file(&a);
}
BOOL W32API SetEndOfFile(HANDLE h) { return handle_call(h, W32_F_TRUNCATE); }
BOOL W32API FlushFileBuffers(HANDLE h) {
  if(k32_native_std(h)>=0 && k32_npipe_is && k32_npipe_is(h))return k32_npipe_flush(k32_native_std(h));
  if(k32_native_std(h)>=0){if(native_type(k32_native_std(h)))return 1;SetLastError(6);return 0;}   /* pipes and devices hold no cache */
  return handle_call(h, W32_F_FLUSH);
}
static BOOL range_lock(HANDLE h, DWORD flags, DWORD low, DWORD high,
                       DWORD bytes, DWORD upper, DWORD action) {
  struct ciuki_w32_file_args a = {.action=action,.handle=K32_PTR(h),
      .flags=flags,.low=low,.high=high,.bytes=bytes,.share=upper};
  return k32_file(&a);
}
BOOL W32API LockFile(HANDLE h, DWORD low, DWORD high, DWORD n, DWORD upper) {
  return range_lock(h,3,low,high,n,upper,W32_F_LOCK);
}
BOOL W32API UnlockFile(HANDLE h, DWORD low, DWORD high, DWORD n, DWORD upper) {
  return range_lock(h,0,low,high,n,upper,W32_F_UNLOCK);
}
static BOOL range_ex(HANDLE h, DWORD flags, DWORD reserved, DWORD n,
                     DWORD upper, OVERLAPPED *ov, DWORD action) {
  if (reserved || !ov || (flags & ~3u)) { SetLastError(87); return 0; }
  BOOL ok=range_lock(h,flags,ov->offset,ov->offset_high,n,upper,action);
  /* Contract: file OVERLAPPED requests complete synchronously. */
  if (ok) {
    ov->internal=0; ov->internal_high=0;
    if (ov->event) {
      struct ciuki_w32_object_args a={.header={1,sizeof(a),W32_OBJECT,0},
          .action=W32_OBJ_SET,.handle=K32_PTR(ov->event)};
      w32_ciuki_call(&a,sizeof(a));
    }
  }
  return ok;
}
BOOL W32API LockFileEx(HANDLE h, DWORD flags, DWORD reserved, DWORD n,
                       DWORD upper, OVERLAPPED *ov) {
  return range_ex(h,flags,reserved,n,upper,ov,W32_F_LOCK);
}
BOOL W32API UnlockFileEx(HANDLE h, DWORD reserved, DWORD n, DWORD upper,
                         OVERLAPPED *ov) {
  return range_ex(h,0,reserved,n,upper,ov,W32_F_UNLOCK);
}
/* fx-scrun: api (W32_STAT_*) names the asking API in the kernel's
 * [win32] file-fail record of a failing handle query. */
static int stat_handle(HANDLE h, struct ciuki_w32_file_info *f, DWORD api) {
  struct ciuki_w32_file_args a = {.action = W32_F_STAT,
                                  .handle = K32_PTR(h),
                                  .flags = api,
                                  .buffer = K32_PTR(f),
                                  .bytes = sizeof(*f)};
  return k32_file(&a);
}
static int stat_file(HANDLE h, const char *name,
                     struct ciuki_w32_file_info *f) {
  char path[778];
  if (!name)
    return stat_handle(h, f, W32_STAT_INFORMATION);
  if (!k32_path(name, path))
    return 0;
  struct ciuki_w32_file_args a = {.action = W32_F_STAT,
                                  .handle = K32_PTR(h),
                                  .path = K32_PTR(path),
                                  .buffer = K32_PTR(f),
                                  .bytes = sizeof(*f)};
  return k32_file(&a);
}
DWORD W32API GetFileSize(HANDLE h, DWORD *high) {
  struct ciuki_w32_file_info f;
  if (!stat_handle(h, &f, W32_STAT_SIZE))
    return ~0u;
  if (high)
    *high = f.size_high;
  if (f.size_low == ~0u)
    SetLastError(0);
  return f.size_low;
}
DWORD W32API GetFileType(HANDLE h) {
  if(k32_native_std(h)>=0){DWORD t=native_type(k32_native_std(h));if(!t)SetLastError(6);return t;}
  if(k32_console_handle && k32_console_handle(h)){DWORD mode;return GetConsoleMode(h,&mode)?2:0;}
  /* fx-scrun: NULL and INVALID_HANDLE_VALUE are no handle: FILE_TYPE_UNKNOWN
   * with ERROR_INVALID_HANDLE (Microsoft GetFileType: "You can distinguish
   * between a 'valid' return of FILE_TYPE_UNKNOWN and its return due to a
   * calling error ... by calling GetLastError"). The C runtime's _ioinit asks
   * it for each NULL standard handle of a GUI process: no kernel call and no
   * file-fail record (StarCraft logged six per start). */
  if (!h || h == K32_INVALID) {
    SetLastError(6);
    return 0;
  }
  /* fx-cfgloss round 2: the kernel answers FILE_TYPE_CHAR (2) for a
   * character device (NUL, COMn, LPTn), else FILE_TYPE_DISK (1). */
  struct ciuki_w32_file_info f;
  struct ciuki_w32_file_args a = {.action = W32_F_STAT,
                                  .handle = K32_PTR(h),
                                  .flags = W32_STAT_TYPE,
                                  .buffer = K32_PTR(&f),
                                  .bytes = sizeof(f)};
  if (!k32_file(&a))
    return 0;
  return a.result == 2 ? 2 : 1;
}
DWORD W32API GetFileAttributesA(const char *name) {
  struct ciuki_w32_file_info f;
  return stat_file(0, name, &f) ? f.attributes : ~0u;
}
static BOOL path_call(const char *name, const char *to, DWORD op, DWORD flags) {
  char p[778], q[778];
  if (!k32_path(name, p) || (to && !k32_path(to, q)))
    return 0;
  struct ciuki_w32_file_args a = {.action = op,
                                  .path = K32_PTR(p),
                                  .path2 = to ? K32_PTR(q) : 0,
                                  .flags = flags};
  return k32_file(&a);
}
BOOL W32API SetFileAttributesA(const char *p, DWORD flags) {
  return path_call(p, 0, W32_F_ATTR, flags);
}
BOOL W32API DeleteFileA(const char *p) {
  return path_call(p, 0, W32_F_DELETE, 0);
}
BOOL W32API CreateDirectoryA(const char *p, SECURITY_ATTRIBUTES *sa) {
  (void)sa;
  return path_call(p, 0, W32_F_MKDIR, 0);
}
BOOL W32API RemoveDirectoryA(const char *p) {
  return path_call(p, 0, W32_F_RMDIR, 0);
}
BOOL W32API MoveFileExA(const char *from, const char *to, DWORD flags) {
  if (flags & 4) {
    extern BOOL k32_delay_move(const char *,const char *,DWORD);
    return k32_delay_move(from,to,flags);
  }
  if (flags) {
    SetLastError(120);
    return 0;
  }
  /* fx-cfgloss round 2: a device name is no existing file to refuse here;
   * the kernel answers a rename onto it ERROR_NOT_SAME_DEVICE. */
  struct ciuki_dos_device device;
  if (to && !ciuki_dos_device_name(to, &device) && GetFileAttributesA(to) != ~0u) {
    SetLastError(183);
    return 0;
  }
  return path_call(from, to, W32_F_MOVE, 0);
}
BOOL W32API MoveFileA(const char *from, const char *to) {
  return MoveFileExA(from, to, 0);
}
BOOL W32API CopyFileA(const char *from, const char *to, BOOL fail) {
  HANDLE in = CreateFileA(from, 0x80000000u, 1, 0, 3, 0, 0);
  if (in == K32_INVALID)
    return 0;
  HANDLE out = CreateFileA(to, 0x40000000u, 0, 0, fail ? 1 : 2, 0, 0);
  if (out == K32_INVALID) {
    DWORD e = GetLastError();
    CloseHandle(in);
    SetLastError(e);
    return 0;
  }
  /* fx-cfgloss round 2: a copy to a character device (CopyFile to NUL, a
   * printer port) writes the data only: a device keeps no times or
   * attributes and is never deleted (Wine 10.0 kernelbase copy_file ignores
   * the result of NtSetInformationFile(FileBasicInformation) on the
   * destination, which the null device refuses, and deletes nothing). */
  BOOL device = GetFileType(out) == 2;
  struct ciuki_w32_file_info metadata;
  BOOL ok = stat_handle(in, &metadata, W32_STAT_COPY);
  DWORD err = ok ? 0 : GetLastError();
  char *buffer = ok ? k32_alloc(65536) : 0;
  if (ok && !buffer) {
    ok = 0;
    err = 8;
  }
  while (ok) {
    DWORD n, w;
    if (!ReadFile(in, buffer, 65536, &n, 0)) {
      err = GetLastError();
      ok = 0;
      break;
    }
    if (!n)
      break;
    if (!WriteFile(out, buffer, n, &w, 0) || w != n) {
      err = GetLastError();
      if (!err)
        err = 112;
      ok = 0;
      break;
    }
  }
  k32_free(buffer, 65536);
  if (ok && !device) {
    struct ciuki_w32_file_args times = {.action = W32_F_TIMES,
                                        .handle = K32_PTR(out),
                                        .buffer = K32_PTR(&metadata),
                                        .bytes = sizeof(metadata),
                                        .flags = 7};
    ok = FlushFileBuffers(out) && k32_file(&times);
    if (!ok)
      err = GetLastError();
  }
  CloseHandle(in);
  CloseHandle(out);
  if (ok && !device && !SetFileAttributesA(to, metadata.attributes)) {
    ok = 0;
    err = GetLastError();
  }
  if (!ok) {
    if (!device)
      DeleteFileA(to);
    SetLastError(err);
  }
  return ok;
}
BOOL W32API SetCurrentDirectoryA(const char *p) {
  return path_call(p, 0, W32_F_CHDIR, 0);
}
static DWORD fullpath(const char *p, char *out, DWORD cap, DWORD action,
                      DWORD flags) {
  char path[778], utf[778], ansi[260];
  if (p && !k32_path(p, path))
    return 0;
  struct ciuki_w32_file_args a = {.action = action,
                                  .flags = flags,
                                  .path = p ? K32_PTR(path) : 0,
                                  .buffer = K32_PTR(utf),
                                  .bytes = sizeof(utf)};
  if (!k32_file(&a))
    return 0;
  if (!k32_from_utf8(utf, ansi, sizeof(ansi))) {
    SetLastError(1113);
    return 0;
  }
  DWORD n = w32_strlen(ansi);
  if (cap <= n)
    return n + 1;
  if (!out) {
    SetLastError(87);
    return 0;
  }
  w32_copy(out, ansi, n + 1);
  return n;
}
DWORD W32API GetCurrentDirectoryA(DWORD n, char *p) {
  return fullpath(0, p, n, W32_F_CWD, 0);
}
DWORD W32API GetFullPathNameA(const char *p, DWORD n, char *out, char **file) {
  DWORD r = fullpath(p, out, n, W32_F_FULLPATH, 0);
  /* fx-cfgloss round 2: a DOS device name's full path is "\\.\NUL"
   * with no file part (Wine 10.0 RtlGetFullPathName_U). */
  struct ciuki_dos_device device;
  if (r && r < n && file && ciuki_dos_device_name(p, &device))
    *file = 0;
  else if (r && r < n && file) {
    *file = out;
    for (DWORD i = 0; i < r; i++)
      if (out[i] == '\\')
        *file = out + i + 1;
  }
  return r;
}
DWORD W32API GetTempFileNameA(const char *path, const char *prefix,
                              DWORD unique, char *out) {
  if (!path || !prefix || !out) {
    SetLastError(87);
    return 0;
  }
  DWORD len = w32_strlen(path);
  if (len > 246) {
    SetLastError(206);
    return 0;
  }
  char candidate[260];
  w32_copy(candidate, path, len);
  if (len && candidate[len - 1] != '\\' && candidate[len - 1] != '/')
    candidate[len++] = '\\';
  for (unsigned i = 0; i < 3 && prefix[i]; i++)
    candidate[len++] = prefix[i];
  DWORD start = unique ? unique & 65535 : (GetTickCount() & 65535);
  if (!start)
    start = 1;
  for (DWORD tries = 0; tries < 65535; tries++) {
    DWORD number = ((start + tries - 1) % 65535) + 1;
    for (unsigned i = 0; i < 4; i++)
      candidate[len + i] = "0123456789ABCDEF"[(number >> (12 - i * 4)) & 15];
    w32_copy(candidate + len + 4, ".TMP", 5);
    if (unique) {
      w32_copy(out, candidate, len + 9);
      return number;
    }
    HANDLE h = CreateFileA(candidate, 0x40000000u, 0, 0, 1, 128, 0);
    if (h != K32_INVALID) {
      CloseHandle(h);
      w32_copy(out, candidate, len + 9);
      return number;
    }
    if (GetLastError() != 80)
      return 0;
  }
  SetLastError(80);
  return 0;
}
extern BOOL W32API DosDateTimeToFileTime(uint16_t, uint16_t, FILETIME *);
extern BOOL W32API FileTimeToDosDateTime(const FILETIME *, uint16_t *,
                                         uint16_t *);
extern BOOL W32API FileTimeToLocalFileTime(const FILETIME *, FILETIME *);
/* G1: FAT holds local time; FindFirstFile and GetFileTime report UTC
 * converted with the CURRENT time-zone and daylight-saving settings
 * (Microsoft, "File Times"). bias: seconds east of UTC. */
static FILETIME fattime_bias(uint16_t d, uint16_t t, int64_t bias) {
  FILETIME f = {0, 0};
  if (d && DosDateTimeToFileTime(d, t, &f)) {
    uint64_t n = (((uint64_t)f.high << 32) | f.low) - (uint64_t)(bias * 10000000);
    f = (FILETIME){(DWORD)n, (DWORD)(n >> 32)};
  }
  return f;
}
/* The FAT (local) fields of a UTC FILETIME, same current bias. */
static BOOL fat_fields(const FILETIME *utc, uint16_t *date, uint16_t *time, SYSTEMTIME *local) {
  FILETIME l;
  return FileTimeToLocalFileTime(utc, &l) && FileTimeToDosDateTime(&l, date, time) &&
         (!local || FileTimeToSystemTime(&l, local));
}
BOOL W32API GetFileTime(HANDLE h, FILETIME *create, FILETIME *access,
                        FILETIME *write) {
  struct ciuki_w32_file_info f;
  if (!stat_handle(h, &f, W32_STAT_TIME))
    return 0;
  int64_t bias = k32_current_bias();
  FILETIME c = fattime_bias(f.create_date, f.create_time, bias),
           a = fattime_bias(f.access_date, 0, bias),
           w = fattime_bias(f.write_date, f.write_time, bias);
  uint64_t n = ((uint64_t)c.high << 32) | c.low;
  n += (uint64_t)f.create_tenths * 100000;
  c = (FILETIME){(DWORD)n, (DWORD)(n >> 32)};
  if (create)
    *create = c;
  if (access)
    *access = a;
  if (write)
    *write = w;
  return 1;
}
BOOL W32API SetFileTime(HANDLE h, const FILETIME *c, const FILETIME *a,
                        const FILETIME *w) {
  struct ciuki_w32_file_info f = {0};
  DWORD mask = 0;
  uint16_t unused;
  if (c) {
    SYSTEMTIME s;
    if (!fat_fields(c, &f.create_date, &f.create_time, &s))
      return 0;
    f.create_tenths = (uint8_t)((s.second % 2) * 100 + s.milliseconds / 10);
    mask |= 1;
  }
  if (a) {
    if (!fat_fields(a, &f.access_date, &unused, 0))
      return 0;
    mask |= 2;
  }
  if (w) {
    if (!fat_fields(w, &f.write_date, &f.write_time, 0))
      return 0;
    mask |= 4;
  }
  struct ciuki_w32_file_args args = {.action = W32_F_TIMES,
                                     .handle = K32_PTR(h),
                                     .buffer = K32_PTR(&f),
                                     .bytes = sizeof(f),
                                     .flags = mask};
  return k32_file(&args);
}
static int find_data(const struct ciuki_w32_file_info *f,
                     WIN32_FIND_DATAA *out) {
  /* fx-ntfsreparse: dwReserved0 is the reparse tag of a reparse point. */
  WIN32_FIND_DATAA d = {.attributes = f->attributes,
                        .size_high = f->size_high,
                        .size_low = f->size_low,
                        .reserved = {f->attributes & 0x400u ? f->reparse_tag : 0, 0}};
  int64_t bias = k32_current_bias();
  d.creation = fattime_bias(f->create_date, f->create_time, bias);
  d.access = fattime_bias(f->access_date, 0, bias);
  d.write = fattime_bias(f->write_date, f->write_time, bias);
  if (!k32_from_utf8(f->name, d.name, sizeof(d.name)) ||
      !k32_from_utf8(f->alias, d.alternate, sizeof(d.alternate))) {
    SetLastError(1113);
    return 0;
  }
  *out = d;
  return 1;
}
HANDLE W32API FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *out) {
  char path[778];
  if (!out) {
    SetLastError(87);
    return K32_INVALID;
  }
  if (!k32_path(pattern, path))
    return K32_INVALID;
  struct ciuki_w32_file_info info;
  struct ciuki_w32_file_args a = {.action = W32_F_FIRST,
                                  .path = K32_PTR(path),
                                  .buffer = K32_PTR(&info),
                                  .bytes = sizeof(info)};
  if (!k32_file(&a))
    return K32_INVALID;
  if (!find_data(&info, out)) {
    CloseHandle((HANDLE)(uintptr_t)a.result);
    return K32_INVALID;
  }
  return (HANDLE)(uintptr_t)a.result;
}
BOOL W32API FindNextFileA(HANDLE h, WIN32_FIND_DATAA *out) {
  if (!out) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_file_info info;
  struct ciuki_w32_file_args a = {.action = W32_F_NEXT,
                                  .handle = K32_PTR(h),
                                  .buffer = K32_PTR(&info),
                                  .bytes = sizeof(info)};
  return k32_file(&a) && find_data(&info, out);
}
BOOL W32API FindClose(HANDLE h) { return CloseHandle(h); }
static BOOL disk_query(const char *root, struct ciuki_w32_disk_info *info, DWORD flags) {
  char path[778];
  if (root && !k32_path(root, path))
    return 0;
  struct ciuki_w32_file_args a = {.action = W32_F_DISK,
                                  .flags = flags,
                                  .path = root ? K32_PTR(path) : 0,
                                  .buffer = K32_PTR(info),
                                  .bytes = sizeof(*info)};
  return k32_file(&a);
}
static BOOL disk_info(const char *root, struct ciuki_w32_disk_info *info) {
  return disk_query(root, info, 0);
}
static BOOL disk_root(const char *p) {
  if (!p) return 1;
  DWORD n=w32_strlen(p);
  if (n && (p[n-1]=='\\' || p[n-1]=='/')) {
    if (n==1 || (n==3 && p[1]==':')) return 1;
    if (n>4 && (p[0]=='\\' || p[0]=='/') && (p[1]=='\\' || p[1]=='/')) {
      unsigned parts=0;
      for (DWORD i=2;i<n;i++) if (p[i]=='\\' || p[i]=='/') parts++;
      if (parts==2) return 1;
    }
  }
  SetLastError(3); return 0;
}
/* fx-emptydrive: an empty CD-ROM or floppy drive answers ERROR_NOT_READY
 * (21) with its record filled: the drive exists (GetLogicalDrives bit,
 * GetDriveType DRIVE_CDROM/DRIVE_REMOVABLE) while GetVolumeInformation and
 * GetDiskFreeSpace(Ex) fail with ERROR_NOT_READY, as on Windows 98. */
static int disk_present(const char *root, struct ciuki_w32_disk_info *info) {
  DWORD saved = GetLastError();
  *info = (struct ciuki_w32_disk_info){0};
  if (disk_info(root, info))
    return 1;
  if ((GetLastError() != 21 && !(GetLastError() == 50 && info->type == 4)) || !info->type)
    return 0;
  SetLastError(saved);
  return 1;
}
DWORD W32API GetLogicalDrives(void) {
  struct ciuki_w32_disk_info i;
  return disk_present(0, &i) ? i.drives : 0;
}
DWORD W32API GetDriveTypeA(const char *p) {
  struct ciuki_w32_disk_info i;
  return disk_root(p) && disk_present(p, &i) ? i.type : 1;
}
DWORD W32API GetLogicalDriveStringsA(DWORD cap, char *out) {
  DWORD bits = GetLogicalDrives(), n = 0;
  for (unsigned d = 0; d < 26; d++)
    if (bits & (1u << d))
      n += 4;
  if (cap <= n)
    return n + 1;
  if (!out) {
    SetLastError(87);
    return 0;
  }
  DWORD at = 0;
  for (unsigned d = 0; d < 26; d++)
    if (bits & (1u << d)) {
      out[at++] = 'A' + d;
      out[at++] = ':';
      out[at++] = '\\';
      out[at++] = 0;
    }
  out[at] = 0;
  return n;
}
BOOL W32API GetDiskFreeSpaceA(const char *p, DWORD *spc, DWORD *bps,
                              DWORD *free_clusters, DWORD *total_clusters) {
  if (!spc || !bps || !free_clusters || !total_clusters) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_disk_info i;
  if (!disk_root(p) || !disk_info(p, &i))
    return 0;
  uint64_t f = ((uint64_t)i.free_high << 32) | i.free_low,
           t = ((uint64_t)i.total_high << 32) | i.total_low;
  if (f > 0x7fffffff)
    f = 0x7fffffff;
  if (t > 0x7fffffff)
    t = 0x7fffffff;
  /* Microsoft KB 231497: every 95/98 version caps cluster counts at
   * 65536, adjusting the reported geometry for FAT32 compatibility. */
  uint64_t cluster=i.cluster_bytes;
  while (t / cluster > 65536u) cluster*=2;
  *spc = (DWORD)(cluster / i.sector_bytes);
  *bps = i.sector_bytes;
  *free_clusters = (DWORD)(f / cluster);
  *total_clusters = (DWORD)(t / cluster);
  return 1;
}
BOOL W32API GetDiskFreeSpaceExA(const char *p, uint64_t *available,
                                uint64_t *total, uint64_t *free) {
  struct ciuki_w32_disk_info i;
  if (!disk_query(p, &i, W32_DISK_DIRECTORY))
    return 0;
  uint64_t f = ((uint64_t)i.free_high << 32) | i.free_low,
           t = ((uint64_t)i.total_high << 32) | i.total_low;
  if (available)
    *available = f;
  if (total)
    *total = t;
  if (free)
    *free = f;
  return 1;
}
/* FILE_* capabilities are supplied by the mounted filesystem. In
 * particular, Joliet sets FILE_UNICODE_ON_DISK and plain ISO does not. */
static void volume_record(const struct ciuki_w32_disk_info *v, DWORD error) {
  if (!k32_protect_hex) return;
  DWORD hash=2166136261u;
  if (v) for (unsigned n=0;n<sizeof(v->label)&&v->label[n];n++) hash=(hash^(uint8_t)v->label[n])*16777619u;
  k32_protect_hex("GetVolumeInformation",6,"error",error,"serial",v?v->serial:0u,
      "max",v?v->max_component:0u,"flags",v?v->filesystem_flags:0u,
      "cdfs",v&&v->type==5?1u:0u,"label",v?hash:0u);
}
/* fx-ntfsbeta round 2: the volume record GetVolumeInformationA and W
 * (wide.c) share; on failure the error is set and recorded. */
BOOL k32_volume_query(const char *p, struct ciuki_w32_disk_info *i) {
  if (!disk_root(p) || !disk_info(p, i)) {
    volume_record(0, GetLastError());
    return 0;
  }
  if (k32_ntdev_volume) k32_ntdev_volume(i);
  return 1;
}
void k32_volume_done(const struct ciuki_w32_disk_info *i, DWORD error) { volume_record(i, error); }
/* fx-ntfsbeta round 2: the kernel's label is UTF-8 (an NTFS label is
 * Unicode); the A entry point answers it in the ANSI code page (1252), a
 * character the code page lacks as '?', WideCharToMultiByte's default
 * character. It was copied as UTF-8 bytes. */
static void label_ansi(const char *utf8, char *out, int cap) {
  WCHAR w[sizeof(((struct ciuki_w32_disk_info *)0)->label)];
  if (MultiByteToWideChar(65001, 0, utf8, -1, w, (int)(sizeof(w) / sizeof(*w))) <= 0)
    w[0] = 0;
  if (WideCharToMultiByte(0, 0, w, -1, out, cap, 0, 0) <= 0)
    out[0] = 0;
}
BOOL W32API GetVolumeInformationA(const char *p, char *label, DWORD label_size,
                                  DWORD *serial, DWORD *component, DWORD *flags,
                                  char *fs, DWORD fs_size) {
  struct ciuki_w32_disk_info i;
  if (!k32_volume_query(p, &i))
    return 0;
  char ansi[sizeof(i.label)];
  label_ansi(i.label, ansi, (int)sizeof(ansi));
  if ((label && w32_strlen(ansi) >= label_size) ||
      (fs && w32_strlen(i.filesystem) >= fs_size)) {
    SetLastError(122);
    volume_record(&i, 122);
    return 0;
  }
  if (label)
    w32_copy(label, ansi, w32_strlen(ansi) + 1);
  if (fs)
    w32_copy(fs, i.filesystem, w32_strlen(i.filesystem) + 1);
  if (serial)
    *serial = i.serial;
  if (component)
    *component = i.max_component;
  if (flags)
    *flags = i.filesystem_flags;
  volume_record(&i, 0);
  return 1;
}
/* fx-scstart: SetVolumeLabelA (formerly a W21 stub answering
 * ERROR_CALL_NOT_IMPLEMENTED). Microsoft Learn, SetVolumeLabelA (winbase.h):
 * the root ends with a backslash, NULL is the root of the current directory,
 * a NULL label deletes the label; "FAT filesystems: The maximum volume label
 * length is 11 characters." Order and answers:
 * 1. the root as GetVolumeInformationA takes it (disk_root, W32_F_DISK): an
 *    empty CD-ROM or floppy drive fails with ERROR_NOT_READY (21), a letter
 *    without a drive with the kernel's ERROR_INVALID_DRIVE (15). Storm (the
 *    Blizzard library of 1998; the StarCraft disc's INSTALL.EXE, VA 0x408c90)
 *    calls SetVolumeLabelA(root, root) on a removable or CD-ROM drive as its
 *    drive-ready probe and prompts for the disc only on ERROR_NOT_READY, so
 *    the drive is checked before the label (whose "X:\" is never valid);
 * 2. a CD-ROM, a network drive and a volume CiukiOS cannot label (neither
 *    FAT nor NTFS: an exFAT stick) fail with ERROR_ACCESS_DENIED, as Wine
 *    10.0 dlls/kernel32/volume.c SetVolumeLabelW answers DRIVE_CDROM and
 *    DRIVE_REMOTE ("we can't set the label on FAT or CDROM file systems");
 *    fx-ntfsbeta round 2: NTFS is labelled (k32_set_volume_label below);
 * 3. a FAT volume gets the label through the kernel (/dev/media
 *    MEDIA_SET_LABEL: root-directory volume entry and BS_VolLab, upper case;
 *    "" deletes it, as Microsoft's FastFAT FatSetFsLabelInfo deletes the
 *    volume-label entry for an empty label). More than 11 characters, a
 *    character outside printable ASCII or one of * ? . , ; : / \ | + = < > [
 *    ] " is STATUS_INVALID_VOLUME_LABEL in FastFAT (FsRtlIsAnsiCharacterLegalFat
 *    and '.'), which Windows reports as ERROR_LABEL_TOO_LONG (154; Wine 10.0
 *    dlls/ntdll/tests/error.c, the status mapping checked on Windows); a
 *    write-protected medium ERROR_WRITE_PROTECT (19); a caller the kernel's
 *    storage policy refuses (a fixed disk needs an administrator, the system
 *    drive the storage broker, as Windows XP) ERROR_ACCESS_DENIED. */
#ifdef W32_HOST_MODEL
extern int32_t k32_media_host_gate(uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t) __attribute__((weak));
#endif
static int32_t media_gate(uint32_t op, uintptr_t ebx, uintptr_t ecx, uintptr_t edx, uintptr_t esi) {
#ifdef W32_HOST_MODEL
  return k32_media_host_gate ? k32_media_host_gate(op, ebx, ecx, edx, esi) : -38;
#else
  int32_t result;
  __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
                   : "=a"(result)
                   : "a"(op), "b"(ebx), "c"(ecx), "d"(edx), "S"(esi), "D"(0)
                   : "memory", "cc");
  return result;
#endif
}
static DWORD label_error(int32_t e, int fat_write_protect) {
  switch (-e) {
  case EINVAL: return 154;                              /* ERROR_LABEL_TOO_LONG */
  case EROFS: return fat_write_protect ? 19u : 5u;      /* ERROR_WRITE_PROTECT */
  case EPERM: case EACCES: return 5;                    /* ERROR_ACCESS_DENIED */
  case ENOENT: return 21;                               /* the medium went away */
  case EMFILE: case ENFILE: return 4;                   /* ERROR_TOO_MANY_OPEN_FILES */
  case ENOMEM: return 8;                                /* ERROR_NOT_ENOUGH_MEMORY */
  default: return 31;                                   /* ERROR_GEN_FAILURE */
  }
}
/* fx-ntfsbeta round 2: SetVolumeLabelA and W (wide.c). ansi is the label
 * in the ANSI code page (for FAT); utf8, when given, the Unicode label (W);
 * too_long when W's label does not fit any label. An NTFS volume takes the
 * label through the 160-byte record's long_label (abi.h MEDIA_SET_LABEL:
 * UTF-8, case kept, at most 32 UTF-16 units, no control characters, as
 * Microsoft's LABEL reference and SetVolumeLabel allow 32 characters), more
 * or a control character answering ERROR_LABEL_TOO_LONG (154) as Windows'
 * STATUS_INVALID_VOLUME_LABEL does. */
BOOL k32_set_volume_label(const char *root, const char *label, const char *utf8, int too_long) {
  char current[778], at[4];
  if (!root || ((root[0] == '\\' || root[0] == '/') && !root[1])) {
    DWORD n = GetCurrentDirectoryA(sizeof(current), current);
    if (!n || n >= sizeof(current))
      return 0;
    if (current[1] == ':') {
      at[0] = current[0]; at[1] = ':'; at[2] = '\\'; at[3] = 0;
      root = at;
    } else if (!root) {
      root = "\\";               /* a UNC current directory: its network volume */
    }
  }
  struct ciuki_w32_disk_info i;
  if (!disk_root(root) || !disk_info(root, &i))
    return 0;
  const char *fs = i.filesystem;
  int fat = fs[0] == 'F' && fs[1] == 'A' && fs[2] == 'T' && (!fs[3] || (fs[3] == '3' && fs[4] == '2' && !fs[5]));
  int ntfs = fs[0] == 'N' && fs[1] == 'T' && fs[2] == 'F' && fs[3] == 'S' && !fs[4];
  char letter = root[1] == ':' ? root[0] : 0;
  if (letter >= 'a' && letter <= 'z')
    letter -= 32;
  if (i.type == 5 || i.type == 4 || (!fat && !ntfs) || letter < 'A' || letter > 'Z') {
    SetLastError(5);
    return 0;
  }
  if (!label)
    label = utf8 = "";
  DWORD n = w32_strlen(label);
  struct ciuki_media_label r = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(r), .drive = (uint32_t)(letter - 'A')};
  if (ntfs) {
    char text[778];
    if (!utf8 && n < 260 && k32_path(label, text))
      utf8 = text;
    if (too_long || !utf8 || w32_strlen(utf8) >= sizeof(r.long_label)) {
      SetLastError(154);
      return 0;
    }
    w32_copy(r.long_label, utf8, w32_strlen(utf8) + 1);
    r.flags = CIUKI_MEDIA_LABEL_LONG;
  } else {
    if (n >= sizeof(r.label)) {
      SetLastError(154);
      return 0;
    }
    w32_copy(r.label, label, n + 1);
  }
  int32_t fd = media_gate(CIUKI_SYS_OPEN, (uintptr_t)"/dev/media", O_RDONLY | O_CLOEXEC, 0, 0);
  if (fd < 0) {
    SetLastError(label_error(fd, 0));
    return 0;
  }
  int32_t e = media_gate(CIUKI_SYS_DEVCTL, (uint32_t)fd, MEDIA_SET_LABEL, (uintptr_t)&r, sizeof(r));
  media_gate(CIUKI_SYS_CLOSE, (uint32_t)fd, 0, 0, 0);
  if (e < 0) {
    SetLastError(label_error(e, 1));
    return 0;
  }
  return 1;
}
BOOL W32API SetVolumeLabelA(const char *root, const char *label) {
  return k32_set_volume_label(root, label, 0, 0);
}

DWORD W32API GetShortPathNameA(const char *path, char *out, DWORD n) {
  return fullpath(path, out, n, W32_F_FULLPATH, 1);
}
DWORD W32API GetLongPathNameA(const char *path, char *out, DWORD n) {
  return fullpath(path, out, n, W32_F_FULLPATH, 2);
}
/* f5-20A: handle and attribute queries the reused Wine DLLs import. */
static void info_times(const struct ciuki_w32_file_info *f, FILETIME *c,
                       FILETIME *a, FILETIME *w) {
  int64_t bias = k32_current_bias();
  *c = fattime_bias(f->create_date, f->create_time, bias);
  uint64_t n = (((uint64_t)c->high << 32) | c->low) +
               (f->create_date ? (uint64_t)f->create_tenths * 100000 : 0);
  *c = (FILETIME){(DWORD)n, (DWORD)(n >> 32)};
  *a = fattime_bias(f->access_date, 0, bias);
  *w = fattime_bias(f->write_date, f->write_time, bias);
}
/* GetFileExInfoStandard (0) is the only information level. */
BOOL W32API GetFileAttributesExA(const char *name, DWORD level, void *out) {
  if (level || !out) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_file_info f;
  if (!stat_file(0, name, &f))
    return 0;
  WIN32_FILE_ATTRIBUTE_DATA d = {.attributes = f.attributes,
                                 .size_high = f.size_high,
                                 .size_low = f.size_low};
  info_times(&f, &d.creation, &d.access, &d.write);
  w32_copy(out, &d, sizeof(d));
  return 1;
}
/* FAT descriptions supply the retained VFS identity; a file on a read-only
 * provider (CD, NTFS) its volume's serial and node id (fx-scrun). */
BOOL W32API GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION *out) {
  if (!out) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_file_info f;
  if (!stat_file(h, 0, &f))
    return 0;
  BY_HANDLE_FILE_INFORMATION d = {.attributes = f.attributes,
                                  .serial = f.volume_serial,
                                  .index_high = (DWORD)(f.file_id >> 32),
                                  .index_low = (DWORD)f.file_id,
                                  .size_high = f.size_high,
                                  .size_low = f.size_low,
                                  .links = 1};
  info_times(&f, &d.creation, &d.access, &d.write);
  *out = d;
  return 1;
}
BOOL W32API GetFileSizeEx(HANDLE h, int64_t *out) {
  if (!out) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_file_info f;
  if (!stat_handle(h, &f, W32_STAT_SIZE))
    return 0;
  *out = (int64_t)(((uint64_t)f.size_high << 32) | f.size_low);
  return 1;
}
BOOL W32API SetFilePointerEx(HANDLE h, int64_t distance, int64_t *out,
                             DWORD method) {
  if (ntdev_handle(h) && k32_ntdev_seek) return k32_ntdev_seek(h, distance, (uint64_t *)out, method);
  if (method > 2) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_file_args a = {.action = W32_F_SEEK,
                                  .handle = K32_PTR(h),
                                  .low = (DWORD)(uint64_t)distance,
                                  .high = (DWORD)((uint64_t)distance >> 32),
                                  .flags = method};
  if (!k32_file(&a))
    return 0;
  if (out)
    *out = (int64_t)(((uint64_t)a.high << 32) | a.low);
  return 1;
}
/* fx-ntfswrite round 4: FSCTL_GET_COMPRESSION / FSCTL_SET_COMPRESSION on a
 * file handle reach the NTFS compression of the kernel (W32_F_FSCTL), as
 * Windows XP answers them (Wine 10.0 kernelbase DeviceIoControl sends
 * FILE_DEVICE_FILE_SYSTEM codes to NtFsControlFile; [MS-FSA] v20250909
 * 2.1.5.10.9/2.1.5.10.30: a USHORT COMPRESSION_FORMAT_* state, a buffer
 * under two bytes STATUS_INVALID_PARAMETER, a volume without compression
 * STATUS_INVALID_DEVICE_REQUEST = ERROR_INVALID_FUNCTION). SET is
 * synchronous: it returns when the whole file is converted. */
static BOOL fsctl_compression(HANDLE h, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *done) {
  uint16_t state = 0;
  if (code == W32_FSCTL_SET_COMPRESSION) {
    if (in_size < sizeof(state)) { SetLastError(87); return 0; }
    if (!in) { SetLastError(998); return 0; }
    w32_copy(&state, in, sizeof(state));
  } else {
    if (out_size < sizeof(state)) { SetLastError(87); return 0; }
    if (!out) { SetLastError(998); return 0; }
  }
  struct ciuki_w32_file_args a = {.action = W32_F_FSCTL, .handle = K32_PTR(h), .flags = code, .low = state};
  if (!k32_file(&a))
    return 0;
  if (code == W32_FSCTL_GET_COMPRESSION) {
    state = (uint16_t)a.result;
    w32_copy(out, &state, sizeof(state));
    if (done) *done = sizeof(state);
  }
  return 1;
}
/* Windows 98 answers device I/O only on VxD handles (\\.\name), which the
 * CiukiOS facade refuses to open; a file handle gets ERROR_NOT_SUPPORTED. */
BOOL W32API DeviceIoControl(HANDLE h, DWORD code, void *in, DWORD in_size,
                            void *out, DWORD out_size, DWORD *done,
                            OVERLAPPED *ov) {
  k32_trace_before("DeviceIoControl",code);
  if (ntdev_handle(h))   /* fx-safedisc round 4: \\.\Secdrv, the NT drive names */
    return k32_ntdev_ioctl(h, code, in, in_size, out, out_size, done, ov);
  if (k32_ndisdev_handle && k32_ndisdev_handle(h))   /* fx-ndis round 31 */
    return k32_ndisdev_ioctl(h, code, in, in_size, out, out_size, done, ov);
  if (done)
    *done = 0;
  if (code == W32_FSCTL_GET_COMPRESSION || code == W32_FSCTL_SET_COMPRESSION)
    return fsctl_compression(h, code, in, in_size, out, out_size, done);
  struct ciuki_w32_file_info f;
  if (!stat_handle(h, &f, W32_STAT_DEVICE))
    return 0;
  SetLastError(50);
  return 0;
}
/* fx-ntfswrite round 4: a compressed or sparse NTFS file's size on disk,
 * any other file's size (Microsoft GetCompressedFileSizeW remarks; Wine 10.0
 * kernelbase returns the file size because it supports no compression).
 * INVALID_FILE_SIZE with the high part and NO_ERROR is a valid size. */
DWORD W32API GetCompressedFileSizeA(const char *name, DWORD *high) {
  char path[778];
  if (!k32_path(name, path))
    return ~0u;
  struct ciuki_w32_file_args a = {.action = W32_F_COMPRESSED_SIZE, .path = K32_PTR(path)};
  if (!k32_file(&a))
    return ~0u;
  if (high)
    *high = a.high;
  if (a.low == ~0u)
    SetLastError(0);
  return a.low;
}
/* Vista API: flags are validated, the handle must be an open file; the VFS
 * keeps no path for an open description, so the query itself answers
 * ERROR_NOT_SUPPORTED (callers keep the name they opened). */
DWORD W32API GetFinalPathNameByHandleW(HANDLE h, WCHAR *out, DWORD cap,
                                       DWORD flags) {
  (void)out;
  (void)cap;
  if (flags & ~0xfu || (flags & 7) > 4 || (flags & 7) == 3) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_file_info f;
  if (!stat_handle(h, &f, W32_STAT_FINAL_PATH))
    return 0;
  SetLastError(50);
  return 0;
}

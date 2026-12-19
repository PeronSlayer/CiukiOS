/* fx-bc-ax8 round 4: Win32 named pipes over the kernel's call 102
 * (struct ciuki_npipe_args, src/kernel/proc/channel_npipe.inc).
 *
 * Semantics are copied from Wine 10.0 dlls/kernelbase/sync.c (named pipe
 * functions), dlls/kernelbase/file.c (ReadFile/WriteFile with OVERLAPPED,
 * GetOverlappedResult, CancelIo) and the Microsoft documentation; sources
 * and decisions in docs/validation/fx-bc-ax8.md section 8. Windows 95/98
 * only had the client side of named pipes; CiukiOS implements both sides
 * with NT semantics, as Wine does, because Win32 programs and Wine's RPC
 * transport use them.
 *
 * Handles are native descriptors (w32/console.h W32_NATIVE_STD_HANDLE), so
 * CloseHandle, DuplicateHandle, inheritance and STARTF_USESTDHANDLES work
 * as for CreatePipe. Overlapped I/O: the call is tried without blocking; if
 * it would wait, a worker thread performs it blocking (with the end's
 * cancel generation, so CancelIo and CloseHandle abort it), stores the
 * result in the OVERLAPPED and signals its event. A handle opened without
 * FILE_FLAG_OVERLAPPED completes the call before returning, as Windows does.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include "io_status.h"
extern int32_t k32_native_call(uint32_t op, uintptr_t ebx, uintptr_t ecx, uint32_t edx);
extern int k32_native_std(HANDLE);
extern int k32_path(const char *, char out[778]);
extern int k32_narrow(const WCHAR *, char *, DWORD, DWORD);
extern BOOL W32API CloseHandle(HANDLE);
extern BOOL W32API SetEvent(HANDLE);
extern BOOL W32API ResetEvent(HANDLE);
extern DWORD W32API WaitForSingleObject(HANDLE, DWORD);
extern void W32API Sleep(DWORD);
extern HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *, DWORD, DWORD(W32API *)(void *), void *, DWORD, DWORD *);
extern BOOLEAN W32API RtlDllShutdownInProgress(void);
extern BOOL W32API GetUserNameA(char *, DWORD *) __attribute__((weak));

#define STATUS_PENDING 0x103u
#define STATUS_BUFFER_OVERFLOW 0x80000005u
#define K32_STATUS_ERROR(e) (0xc0070000u | ((e) & 0xffffu)) /* GetOverlappedResult's encoding */
#define PIPE_ACCESS_INBOUND 1u
#define PIPE_ACCESS_OUTBOUND 2u
#define FILE_FLAG_FIRST_PIPE_INSTANCE 0x00080000u
#define FILE_FLAG_OVERLAPPED 0x40000000u
#define PIPE_NOWAIT 1u
#define PIPE_READMODE_MESSAGE 2u
#define PIPE_TYPE_MESSAGE 4u
#define PIPE_REJECT_REMOTE_CLIENTS 8u
#define PIPE_SERVER_END 1u
#define NMPWAIT_WAIT_FOREVER 0xffffffffu
#define ERROR_FILE_NOT_FOUND 2u
#define ERROR_PATH_NOT_FOUND 3u
#define ERROR_TOO_MANY_OPEN_FILES 4u
#define ERROR_ACCESS_DENIED 5u
#define ERROR_INVALID_HANDLE 6u
#define ERROR_NOT_ENOUGH_MEMORY 8u
#define ERROR_INVALID_FUNCTION 1u
#define ERROR_INVALID_PARAMETER 87u
#define ERROR_BROKEN_PIPE 109u
#define ERROR_SEM_TIMEOUT 121u
#define ERROR_INVALID_NAME 123u
#define ERROR_BAD_PIPE 230u
#define ERROR_PIPE_BUSY 231u
#define ERROR_NO_DATA 232u
#define ERROR_PIPE_NOT_CONNECTED 233u
#define ERROR_MORE_DATA 234u
#define ERROR_PIPE_CONNECTED 535u
#define ERROR_PIPE_LISTENING 536u
#define ERROR_OPERATION_ABORTED 995u
#define ERROR_IO_INCOMPLETE 996u
#define ERROR_IO_PENDING 997u
#define ERROR_NOACCESS 998u
#define K32_NP_TRANSACT 100u /* worker-only: WRITE then READ */

/* Per-descriptor cache: 0 unknown, else KNOWN | NAMED | OVERLAPPED | NOWAIT. */
enum { NP_KNOWN = 1, NP_NAMED = 2, NP_OVERLAPPED = 4, NP_NOWAIT = 8, NP_MESSAGE_READ = 16, NP_SERVER = 32, NP_MESSAGE = 64 };
static volatile uint8_t np_kind[W32_NATIVE_FD_MAX];

static int32_t np_call(struct ciuki_npipe_args *a) {
  a->version = CIUKI_NPIPE_VERSION;
  a->size = sizeof(*a);
  return k32_native_call(CIUKI_SYS_NPIPE, (uintptr_t)a, 0, 0);
}
static DWORD np_error(uint32_t action, int32_t e) {
  switch (-e) {
  case 2: return ERROR_FILE_NOT_FOUND;                  /* ENOENT */
  case 4: return ERROR_OPERATION_ABORTED;               /* EINTR */
  case 9: return action == CIUKI_NPIPE_READ || action == CIUKI_NPIPE_WRITE || action == K32_NP_TRANSACT
                 ? ERROR_ACCESS_DENIED : ERROR_INVALID_HANDLE; /* EBADF: wrong direction */
  case 11: return ERROR_NO_DATA;                        /* EAGAIN in PIPE_NOWAIT mode */
  case 12: return ERROR_NOT_ENOUGH_MEMORY;
  case 13: return ERROR_ACCESS_DENIED;
  case 14: return ERROR_NOACCESS;
  case 16: return ERROR_PIPE_BUSY;
  case 22: return ERROR_INVALID_PARAMETER;
  case 23: case 24: return ERROR_TOO_MANY_OPEN_FILES;
  case 25: return ERROR_INVALID_FUNCTION;               /* ENOTTY: STATUS_ILLEGAL_FUNCTION */
  case 32: return action == CIUKI_NPIPE_READ || action == CIUKI_NPIPE_PEEK ? ERROR_BROKEN_PIPE : ERROR_NO_DATA;
  case 36: return ERROR_INVALID_NAME;                   /* ENAMETOOLONG */
  case 106: return ERROR_PIPE_CONNECTED;                /* EISCONN */
  case 107: return ERROR_PIPE_NOT_CONNECTED;            /* ENOTCONN */
  case 110: return ERROR_SEM_TIMEOUT;
  case 115: return ERROR_PIPE_LISTENING;                /* EINPROGRESS */
  case 125: return ERROR_OPERATION_ABORTED;             /* ECANCELED */
  default: return 31;
  }
}
static HANDLE np_handle(int32_t fd) { return (HANDLE)(uintptr_t)W32_NATIVE_STD_HANDLE(fd); }
void k32_npipe_forget(int fd) {
  if (fd >= 0 && (uint32_t)fd < W32_NATIVE_FD_MAX) np_kind[fd] = 0;
}
/* The cached kind of a descriptor; an unknown one (inherited, duplicated)
 * is asked once. */
static int np_kind_of(int fd) {
  if (fd < 0 || (uint32_t)fd >= W32_NATIVE_FD_MAX) return 0;
  uint8_t k = np_kind[fd];
  if (k & NP_KNOWN) return k;
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_INFO, .fd = fd};
  k = NP_KNOWN;
  if (!np_call(&a)) {
    k |= NP_NAMED;
    if (a.mode & CIUKI_NPIPE_NOWAIT) k |= NP_NOWAIT;
    if (a.mode & CIUKI_NPIPE_READ_MESSAGE) k |= NP_MESSAGE_READ;
    if (a.mode & CIUKI_NPIPE_MESSAGE) k |= NP_MESSAGE;
    if (a.mode & CIUKI_NPIPE_SERVER) k |= NP_SERVER;
  }
  np_kind[fd] = k;
  return k;
}
int k32_npipe_is(HANDLE h) { return (np_kind_of(k32_native_std(h)) & NP_NAMED) != 0; }
static int np_fd(HANDLE h) {
  int fd = k32_native_std(h);
  if (!(np_kind_of(fd) & NP_NAMED)) { SetLastError(ERROR_INVALID_HANDLE); return -1; }
  return fd;
}

/* "\\.\pipe\NAME" with either slash; out receives NAME as UTF-8. */
static int np_name(const char *name, char out[778]) {
  static const char prefix[] = "\\\\.\\pipe\\";
  if (!name) return 0;
  for (unsigned i = 0; i < sizeof(prefix) - 1; i++) {
    char c = name[i], p = prefix[i];
    if (p == '\\' ? c != '\\' && c != '/' : (c | 32) != p) return 0;
  }
  if (!k32_path(name + sizeof(prefix) - 1, out)) return -1;
  for (char *c = out; *c; c++)   /* Win32 path rules: '/' is a separator too */
    if (*c == '/') *c = '\\';
  return 1;
}
int k32_npipe_name(const char *name) {
  char out[778];
  return np_name(name, out) != 0;
}
static uint32_t np_len(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static HANDLE np_install(struct ciuki_npipe_args *a, uint8_t kind) {
  if ((uint32_t)a->fd >= W32_NATIVE_FD_MAX) {
    k32_native_call(CIUKI_SYS_CLOSE, (uint32_t)a->fd, 0, 0);
    SetLastError(ERROR_TOO_MANY_OPEN_FILES);
    return K32_INVALID;
  }
  np_kind[a->fd] = kind;
  SetLastError(0);
  return np_handle(a->fd);
}

HANDLE W32API CreateNamedPipeA(const char *name, DWORD open_mode, DWORD pipe_mode, DWORD instances,
                               DWORD out_size, DWORD in_size, DWORD timeout, SECURITY_ATTRIBUTES *sa) {
  char utf8[778];
  int named = np_name(name, utf8);
  if (!name) { SetLastError(ERROR_PATH_NOT_FOUND); return K32_INVALID; }
  if (named <= 0) { SetLastError(ERROR_INVALID_NAME); return K32_INVALID; }
  if (!utf8[0]) { SetLastError(ERROR_INVALID_NAME); return K32_INVALID; }
  DWORD access = open_mode & (PIPE_ACCESS_INBOUND | PIPE_ACCESS_OUTBOUND);
  if (!access || (pipe_mode & ~0xfu) || ((pipe_mode & PIPE_READMODE_MESSAGE) && !(pipe_mode & PIPE_TYPE_MESSAGE)) ||
      !instances || instances > CIUKI_NPIPE_INSTANCES_MAX) {
    SetLastError(ERROR_INVALID_PARAMETER);
    return K32_INVALID;
  }
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_CREATE, .name = K32_PTR(utf8), .name_bytes = np_len(utf8),
                               .instances = instances, .out_quota = out_size, .in_quota = in_size, .timeout = timeout};
  a.mode = (access & PIPE_ACCESS_INBOUND ? CIUKI_NPIPE_INBOUND : 0) | (access & PIPE_ACCESS_OUTBOUND ? CIUKI_NPIPE_OUTBOUND : 0) |
           (pipe_mode & PIPE_TYPE_MESSAGE ? CIUKI_NPIPE_MESSAGE : 0) | (pipe_mode & PIPE_READMODE_MESSAGE ? CIUKI_NPIPE_READ_MESSAGE : 0) |
           (pipe_mode & PIPE_NOWAIT ? CIUKI_NPIPE_NOWAIT : 0) | (open_mode & FILE_FLAG_FIRST_PIPE_INSTANCE ? CIUKI_NPIPE_FIRST : 0) |
           (sa && sa->inherit ? 0 : CIUKI_NPIPE_CLOEXEC);
  int32_t r = np_call(&a);
  if (r) { SetLastError(np_error(CIUKI_NPIPE_CREATE, r)); return K32_INVALID; }
  return np_install(&a, NP_KNOWN | NP_NAMED | NP_SERVER | (open_mode & FILE_FLAG_OVERLAPPED ? NP_OVERLAPPED : 0) |
                            (pipe_mode & PIPE_NOWAIT ? NP_NOWAIT : 0) | (pipe_mode & PIPE_READMODE_MESSAGE ? NP_MESSAGE_READ : 0) |
                            (pipe_mode & PIPE_TYPE_MESSAGE ? NP_MESSAGE : 0));
}
HANDLE W32API CreateNamedPipeW(const WCHAR *name, DWORD open_mode, DWORD pipe_mode, DWORD instances,
                               DWORD out_size, DWORD in_size, DWORD timeout, SECURITY_ATTRIBUTES *sa) {
  char a[262];
  if (!name) { SetLastError(ERROR_PATH_NOT_FOUND); return K32_INVALID; }
  if (!k32_narrow(name, a, sizeof(a), ERROR_INVALID_NAME)) return K32_INVALID;
  return CreateNamedPipeA(a, open_mode, pipe_mode, instances, out_size, in_size, timeout, sa);
}

/* CreateFile on \\.\pipe\NAME (files.c routes it here). A client end
 * starts in byte-read, blocking mode. */
HANDLE k32_npipe_open(const char *name, DWORD access, SECURITY_ATTRIBUTES *sa, DWORD flags) {
  char utf8[778];
  if (np_name(name, utf8) <= 0 || !utf8[0]) { SetLastError(ERROR_INVALID_NAME); return K32_INVALID; }
  BOOL read = (access & (0x80000000u | 0x10000000u | 0x02000000u | 1u)) != 0;       /* GENERIC_READ/ALL, MAXIMUM_ALLOWED, FILE_READ_DATA */
  BOOL write = (access & (0x40000000u | 0x10000000u | 0x02000000u | 2u | 4u)) != 0; /* GENERIC_WRITE/ALL, FILE_WRITE/APPEND_DATA */
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_OPEN, .name = K32_PTR(utf8), .name_bytes = np_len(utf8)};
  a.mode = (read ? CIUKI_NPIPE_OUTBOUND : 0) | (write ? CIUKI_NPIPE_INBOUND : 0) | (sa && sa->inherit ? 0 : CIUKI_NPIPE_CLOEXEC);
  struct ciuki_npipe_args first = a;
  int32_t r = np_call(&a);
  /* MAXIMUM_ALLOWED: whichever direction the pipe grants. */
  for (uint32_t drop = CIUKI_NPIPE_OUTBOUND; r == -13 && (access & 0x02000000u) && drop <= CIUKI_NPIPE_OUTBOUND; drop >>= 1) {
    a = first;
    a.mode &= ~drop;
    r = np_call(&a);
    if (drop == CIUKI_NPIPE_INBOUND) break;
  }
  if (r) { SetLastError(np_error(CIUKI_NPIPE_OPEN, r)); return K32_INVALID; }
  struct ciuki_npipe_args info = {.action = CIUKI_NPIPE_INFO, .fd = a.fd};
  uint8_t kind = NP_KNOWN | NP_NAMED | (flags & FILE_FLAG_OVERLAPPED ? NP_OVERLAPPED : 0);
  if (!np_call(&info) && (info.mode & CIUKI_NPIPE_MESSAGE)) kind |= NP_MESSAGE;
  return np_install(&a, kind);
}

/* --- reads, writes, listens: synchronous or overlapped --------------- */
struct np_job {
  int32_t fd;
  uint32_t action, cancel;
  void *buffer, *out;
  DWORD bytes, out_bytes;
  OVERLAPPED *ov;
};
/* One blocking call; the outcome goes to result and more. */
static int32_t np_blocking(int32_t fd, uint32_t action, void *buffer, DWORD bytes, void *out, DWORD out_bytes,
                           uint32_t cancel, uint32_t mode, DWORD *result, int *more, uint32_t *generation, int *wrote) {
  struct ciuki_npipe_args a = {.action = action == K32_NP_TRANSACT ? CIUKI_NPIPE_WRITE : action, .fd = fd,
                               .buffer = K32_PTR(buffer), .bytes = bytes, .cancel = cancel, .mode = mode};
  int32_t r = np_call(&a);
  if (generation) *generation = a.cancel;
  if (wrote) *wrote = !r && action == K32_NP_TRANSACT;
  if (!r && action == K32_NP_TRANSACT) {
    a = (struct ciuki_npipe_args){.action = CIUKI_NPIPE_READ, .fd = fd, .buffer = K32_PTR(out), .bytes = out_bytes,
                                  .cancel = cancel, .mode = mode};
    r = np_call(&a);
  }
  *result = a.result;
  *more = (a.state & CIUKI_NPIPE_MORE) != 0;
  return r;
}
static void np_complete(OVERLAPPED *ov, uint32_t action, int32_t r, DWORD result, int more) {
  HANDLE event = ov->event;   /* the owner may reuse ov once Internal changes */
  ov->internal_high = result;
  uintptr_t status = r ? K32_STATUS_ERROR(np_error(action, r)) : more ? STATUS_BUFFER_OVERFLOW : 0;
  if (action == CIUKI_NPIPE_LISTEN && r == -106) status = 0;   /* connected meanwhile */
  __atomic_store_n(&ov->internal, status, __ATOMIC_RELEASE);
  if (event) SetEvent((HANDLE)((uintptr_t)event & ~(uintptr_t)1));
}
static DWORD W32API np_worker(void *p) {
  struct np_job *j = p;
  DWORD result = 0;
  int more = 0;
  int32_t r = np_blocking(j->fd, j->action, j->buffer, j->bytes, j->out, j->out_bytes, j->cancel, 0, &result, &more, 0, 0);
  k32_native_call(CIUKI_SYS_CLOSE, (uint32_t)j->fd, 0, 0);
  OVERLAPPED *ov = j->ov;
  uint32_t action = j->action;
  k32_free(j, sizeof(*j));
  np_complete(ov, action, r, result, more);
  return 0;
}
static BOOL np_finish(uint32_t action, int32_t r, DWORD result, int more, DWORD *done) {
  if (done) *done = result;
  if (r) {
    SetLastError(np_error(action, r));
    return 0;
  }
  if (more) { SetLastError(ERROR_MORE_DATA); return 0; }
  return 1;
}
/* How long, in milliseconds by the tick clock, an overlapped call made during the process's DLL detach waits for its
 * peer (np_io); a test hook. */
DWORD k32_npipe_shutdown_ms = 2000;
static BOOL np_io(int fd, uint32_t action, void *buffer, DWORD bytes, void *out, DWORD out_bytes, DWORD *done, OVERLAPPED *ov) {
  int kind = np_kind_of(fd);
  if (done) *done = 0;
  if ((!buffer && bytes) || (!out && out_bytes)) { SetLastError(ERROR_NOACCESS); return 0; }
  DWORD result = 0;
  int more = 0;
  if (!ov || !(kind & NP_OVERLAPPED)) {
    /* Non-overlapped handle: the call completes before returning; an
     * OVERLAPPED still receives the result and its event is signalled. */
    int32_t r = np_blocking(fd, action, buffer, bytes, out, out_bytes, 0, 0, &result, &more, 0, 0);
    if (action == CIUKI_NPIPE_LISTEN && r == -11) r = -115;   /* PIPE_NOWAIT: listening */
    if (ov && !r) np_complete(ov, action, r, result, more);
    return np_finish(action, r, result, more, done);
  }
  ov->internal = STATUS_PENDING;
  ov->internal_high = 0;
  HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
  if (event) ResetEvent(event);
  uint32_t generation = 0;
  int wrote = 0;
  int32_t r = np_blocking(fd, action, buffer, bytes, out, out_bytes, 0, CIUKI_NPIPE_NOWAIT, &result, &more, &generation, &wrote);
  if (r != -11 || (kind & NP_NOWAIT)) {
    if (action == CIUKI_NPIPE_LISTEN && r == -11) r = -115;
    if (r) { SetLastError(np_error(action, r)); return 0; }   /* Internal stays STATUS_PENDING (NT) */
    np_complete(ov, action, 0, result, more);
    return np_finish(action, 0, result, more, done);
  }
  if (wrote) {
    /* The request went out; only the reply is pending. */
    action = CIUKI_NPIPE_READ;
    buffer = out;
    bytes = out_bytes;
  }
  /* fx-oopcom: ExitProcess's DLL_PROCESS_DETACH runs on the thread left
   * after the others were terminated, holding the loader lock. A worker
   * created now would wait for that lock in its DLL_THREAD_ATTACH and the
   * caller for the worker: combase's detach revokes the process's class
   * registrations at RPCSS through the ncalrpc pipe (Wine 10.0
   * dlls/combase/combase.c DllMain, com_revoke_local_servers), so a COM
   * server that ended inside a call never exited and its clients waited
   * for ever. Wine completes pipe I/O without a user thread; here the
   * detaching thread performs the operation itself and the OVERLAPPED
   * completes synchronously, which overlapped callers accept (Microsoft
   * Learn, "Synchronous and Asynchronous I/O"). A listen is aborted: no
   * client will be served by an exiting process.
   * fx-followups8 (fx-oopcom review finding 5): the wait for the peer is
   * bounded (k32_npipe_shutdown_ms, polled without blocking). A detaching
   * DLL that posts an overlapped read and waits for it with a timeout used
   * to get its timeout when the worker thread never ran; with an unbounded
   * synchronous read it would wait for a peer that may never answer. When
   * the bound passes the operation is left pending, as that timed wait saw
   * it (Internal stays STATUS_PENDING and no job exists, so nothing touches
   * the caller's buffer later); a caller that waits without a limit is
   * served by every peer that answers inside the bound, which is how
   * combase's revoke at RPCSS completes. */
  if (RtlDllShutdownInProgress()) {
    if (action == CIUKI_NPIPE_LISTEN)
      r = -125;
    else {
      /* Round 2 (review F3): a tick deadline (GetTickCount, unsigned difference: safe across the wrap), not a count
       * of loop turns, each of which costs a Sleep(1) quantum and a syscall: the bound is k32_npipe_shutdown_ms. */
      DWORD started = GetTickCount();
      for (;;) {
        int sent = 0;
        r = np_blocking(fd, action, buffer, bytes, out, out_bytes, generation, CIUKI_NPIPE_NOWAIT, &result, &more, 0, &sent);
        if (sent) {
          /* A transaction's request went out (its reply is what pends): never send it twice. */
          action = CIUKI_NPIPE_READ;
          buffer = out;
          bytes = out_bytes;
        }
        if (r != -11 || (DWORD)(GetTickCount() - started) >= k32_npipe_shutdown_ms)
          break;
        Sleep(1);
      }
      if (r == -11) {
        SetLastError(ERROR_IO_PENDING);
        return 0;
      }
    }
    np_complete(ov, action, r, result, more);
    return np_finish(action, r, result, more, done);
  }
  struct np_job *j = k32_alloc(sizeof(*j));
  int32_t copy = j ? k32_native_call(CIUKI_SYS_DUP, (uint32_t)fd, 0, 0) : -12;
  if (copy < 0) {
    if (j) k32_free(j, sizeof(*j));
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
  }
  k32_native_call(CIUKI_SYS_FCNTL, (uint32_t)copy, F_SETFD, FD_CLOEXEC);
  *j = (struct np_job){.fd = copy, .action = action, .cancel = generation, .buffer = buffer, .out = out,
                       .bytes = bytes, .out_bytes = out_bytes, .ov = ov};
  DWORD tid;
  HANDLE thread = CreateThread(0, 0, np_worker, j, 0, &tid);
  if (!thread) {
    k32_native_call(CIUKI_SYS_CLOSE, (uint32_t)copy, 0, 0);
    k32_free(j, sizeof(*j));
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
  }
  CloseHandle(thread);
  SetLastError(ERROR_IO_PENDING);
  return 0;
}
/* ReadFile/WriteFile on a named pipe handle (files.c). */
BOOL k32_npipe_rw(HANDLE h, void *data, DWORD n, DWORD *done, OVERLAPPED *ov, int write) {
  if (!done && !ov) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
  return np_io(k32_native_std(h), write ? CIUKI_NPIPE_WRITE : CIUKI_NPIPE_READ, data, n, 0, 0, done, ov);
}

BOOL W32API ConnectNamedPipe(HANDLE h, OVERLAPPED *ov) {
  int fd = np_fd(h);
  if (fd < 0) return 0;
  DWORD done;
  return np_io(fd, CIUKI_NPIPE_LISTEN, 0, 0, 0, 0, &done, ov);
}
BOOL W32API DisconnectNamedPipe(HANDLE h) {
  int fd = np_fd(h);
  if (fd < 0) return 0;
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_DISCONNECT, .fd = fd};
  int32_t r = np_call(&a);
  if (r) { SetLastError(np_error(CIUKI_NPIPE_DISCONNECT, r)); return 0; }
  return 1;
}
BOOL W32API WaitNamedPipeA(const char *name, DWORD timeout) {
  char utf8[778];
  int named = np_name(name, utf8);
  if (named <= 0 || !utf8[0]) { SetLastError(name ? ERROR_INVALID_NAME : ERROR_PATH_NOT_FOUND); return 0; }
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_WAIT, .name = K32_PTR(utf8), .name_bytes = np_len(utf8),
                               .timeout = timeout};
  for (;;) {
    int32_t r = np_call(&a);
    if (r == -4) continue;
    if (r) { SetLastError(np_error(CIUKI_NPIPE_WAIT, r)); return 0; }
    return 1;
  }
}
BOOL W32API WaitNamedPipeW(const WCHAR *name, DWORD timeout) {
  char a[262];
  if (!name) { SetLastError(ERROR_PATH_NOT_FOUND); return 0; }
  if (!k32_narrow(name, a, sizeof(a), ERROR_INVALID_NAME)) return 0;
  return WaitNamedPipeA(a, timeout);
}
BOOL W32API PeekNamedPipe(HANDLE h, void *buffer, DWORD size, DWORD *read, DWORD *available, DWORD *left) {
  int fd = k32_native_std(h);
  if (fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
  if (!buffer) size = 0;
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_PEEK, .fd = fd, .buffer = K32_PTR(buffer), .bytes = size};
  int32_t r = np_call(&a);
  if (r) { SetLastError(r == -25 || r == -9 ? ERROR_INVALID_HANDLE : np_error(CIUKI_NPIPE_PEEK, r)); return 0; }
  if (read) *read = a.result;
  if (available) *available = a.available;
  if (left) *left = a.message;
  return 1;
}
BOOL W32API GetNamedPipeInfo(HANDLE h, DWORD *flags, DWORD *out_size, DWORD *in_size, DWORD *instances) {
  int fd = np_fd(h);
  if (fd < 0) return 0;
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_INFO, .fd = fd};
  int32_t r = np_call(&a);
  if (r) { SetLastError(np_error(CIUKI_NPIPE_INFO, r)); return 0; }
  if (flags) *flags = (a.mode & CIUKI_NPIPE_SERVER ? PIPE_SERVER_END : 0) | (a.mode & CIUKI_NPIPE_MESSAGE ? PIPE_TYPE_MESSAGE : 0);
  if (out_size) *out_size = a.out_quota;
  if (in_size) *in_size = a.in_quota;
  if (instances) *instances = a.instances;
  return 1;
}
BOOL W32API GetNamedPipeHandleStateA(HANDLE h, DWORD *state, DWORD *instances, DWORD *max_collection,
                                     DWORD *collect_timeout, char *user, DWORD user_size) {
  int fd = np_fd(h);
  if (fd < 0) return 0;
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_INFO, .fd = fd};
  int32_t r = np_call(&a);
  if (r) { SetLastError(np_error(CIUKI_NPIPE_INFO, r)); return 0; }
  if (state) *state = (a.mode & CIUKI_NPIPE_NOWAIT ? PIPE_NOWAIT : 0) | (a.mode & CIUKI_NPIPE_READ_MESSAGE ? PIPE_READMODE_MESSAGE : 0);
  if (instances) *instances = a.result;
  /* Collection settings exist only for remote client ends (Wine reports 0). */
  if (max_collection) *max_collection = 0;
  if (collect_timeout) *collect_timeout = 0;
  if (user && user_size) {
    DWORD n = user_size;
    if (!GetUserNameA || !GetUserNameA(user, &n)) user[0] = 0;
  }
  return 1;
}
BOOL W32API GetNamedPipeHandleStateW(HANDLE h, DWORD *state, DWORD *instances, DWORD *max_collection,
                                     DWORD *collect_timeout, WCHAR *user, DWORD user_size) {
  char narrow[260] = {0};
  BOOL ok = GetNamedPipeHandleStateA(h, state, instances, max_collection, collect_timeout,
                                     user && user_size ? narrow : 0, user_size < sizeof(narrow) ? user_size : sizeof(narrow));
  if (ok && user && user_size) {
    DWORD i = 0;
    for (; narrow[i] && i + 1 < user_size; i++) user[i] = (uint8_t)narrow[i];
    user[i] = 0;
  }
  return ok;
}
BOOL W32API SetNamedPipeHandleState(HANDLE h, DWORD *mode, DWORD *max_collection, DWORD *collect_timeout) {
  int fd = np_fd(h);
  if (fd < 0) return 0;
  (void)max_collection;   /* remote client ends only; Wine ignores them too */
  (void)collect_timeout;
  if (!mode) return 1;
  if (*mode & ~(PIPE_NOWAIT | PIPE_READMODE_MESSAGE)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_SET_STATE, .fd = fd,
                               .mode = (*mode & PIPE_NOWAIT ? CIUKI_NPIPE_NOWAIT : 0) |
                                       (*mode & PIPE_READMODE_MESSAGE ? CIUKI_NPIPE_READ_MESSAGE : 0)};
  int32_t r = np_call(&a);
  if (r) { SetLastError(np_error(CIUKI_NPIPE_SET_STATE, r)); return 0; }
  np_kind[fd] = (uint8_t)((np_kind[fd] & ~(NP_NOWAIT | NP_MESSAGE_READ)) | (*mode & PIPE_NOWAIT ? NP_NOWAIT : 0) |
                          (*mode & PIPE_READMODE_MESSAGE ? NP_MESSAGE_READ : 0));
  return 1;
}
/* Wine TransactNamedPipe: message-read mode is required and no unread
 * data may be waiting; one message out, one message back. */
BOOL W32API TransactNamedPipe(HANDLE h, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *read, OVERLAPPED *ov) {
  int fd = np_fd(h);
  if (fd < 0) return 0;
  if (read) *read = 0;
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_INFO, .fd = fd};
  int32_t r = np_call(&a);
  if (r) { SetLastError(np_error(CIUKI_NPIPE_INFO, r)); return 0; }
  if (!(a.mode & CIUKI_NPIPE_READ_MESSAGE)) { SetLastError(ERROR_BAD_PIPE); return 0; }
  if (a.available) { SetLastError(ERROR_PIPE_BUSY); return 0; }
  if (!read && !ov) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
  return np_io(fd, K32_NP_TRANSACT, in, in_size, out, out_size, read, ov);
}
BOOL W32API CallNamedPipeA(const char *name, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *read, DWORD timeout) {
  extern HANDLE W32API CreateFileA(const char *, DWORD, DWORD, SECURITY_ATTRIBUTES *, DWORD, DWORD, HANDLE);
  HANDLE h = CreateFileA(name, 0xc0000000u, 0, 0, 3, 0, 0);
  if (h == K32_INVALID) {
    if (!WaitNamedPipeA(name, timeout)) return 0;
    h = CreateFileA(name, 0xc0000000u, 0, 0, 3, 0, 0);
    if (h == K32_INVALID) return 0;
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  BOOL ok = SetNamedPipeHandleState(h, &mode, 0, 0);
  if (ok) ok = TransactNamedPipe(h, in, in_size, out, out_size, read, 0);
  DWORD error = GetLastError();
  CloseHandle(h);
  if (!ok) SetLastError(error);
  return ok;
}
BOOL W32API CallNamedPipeW(const WCHAR *name, void *in, DWORD in_size, void *out, DWORD out_size, DWORD *read, DWORD timeout) {
  char a[262];
  if (!name) { SetLastError(ERROR_PATH_NOT_FOUND); return 0; }
  if (!k32_narrow(name, a, sizeof(a), ERROR_INVALID_NAME)) return 0;
  return CallNamedPipeA(a, in, in_size, out, out_size, read, timeout);
}

/* CancelIo: every pending overlapped call on the handle completes with
 * ERROR_OPERATION_ABORTED. Other handles have no pending I/O here. */
BOOL k32_npipe_cancel(int fd) {
  struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_CANCEL, .fd = fd};
  return !np_call(&a);
}
/* fx-gap61 w32r4: overlapped COM operations (comm.c). */
extern int k32_comm_cancel(HANDLE, OVERLAPPED *, int, BOOL *) __attribute__((weak));
/* fx-ndis round 32: NDIS control devices (ndisdev.c). */
extern int k32_ndisdev_cancel(HANDLE, OVERLAPPED *, int, BOOL *) __attribute__((weak));
BOOL W32API CancelIo(HANDLE h) {
  int fd = k32_native_std(h);
  if (fd >= 0 && (np_kind_of(fd) & NP_NAMED)) return k32_npipe_cancel(fd);
  if (fd >= 0) return 1;
  BOOL comm;
  if (k32_ndisdev_cancel && k32_ndisdev_cancel(h, 0, 0, &comm)) return comm;
  if (k32_comm_cancel && k32_comm_cancel(h, 0, 0, &comm)) return comm;
  struct ciuki_w32_object_args a = {.header = {1, sizeof(a), W32_OBJECT, 0}, .action = W32_OBJ_QUERY, .handle = K32_PTR(h)};
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))) || a.error) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
  return 1;   /* file and device requests complete synchronously */
}
BOOL W32API CancelIoEx(HANDLE h, OVERLAPPED *ov) {
  BOOL comm;
  if (k32_native_std(h) < 0 && k32_ndisdev_cancel && k32_ndisdev_cancel(h, ov, 1, &comm)) return comm;
  if (k32_native_std(h) < 0 && k32_comm_cancel && k32_comm_cancel(h, ov, 1, &comm)) return comm;
  (void)ov;   /* per-request cancellation cancels the handle's requests */
  return CancelIo(h);
}
/* Before the descriptor goes: pending overlapped calls end as aborted
 * (closing a handle cancels its I/O). */
void k32_npipe_closing(int fd) {
  if (fd >= 0 && (uint32_t)fd < W32_NATIVE_FD_MAX && (np_kind[fd] & NP_NAMED)) k32_npipe_cancel(fd);
  k32_npipe_forget(fd);
}
/* FlushFileBuffers on a pipe end waits until the other end has read
 * everything (Microsoft FlushFileBuffers remarks). */
BOOL k32_npipe_flush(int fd) {
  for (;;) {
    struct ciuki_npipe_args a = {.action = CIUKI_NPIPE_INFO, .fd = fd};
    int32_t r = np_call(&a);
    if (r) { SetLastError(np_error(CIUKI_NPIPE_INFO, r)); return 0; }
    if (a.state != CIUKI_NPIPE_CONNECTED) {
      if (a.state == CIUKI_NPIPE_LISTENING || a.state == CIUKI_NPIPE_DISCONNECTED) { SetLastError(ERROR_PIPE_NOT_CONNECTED); return 0; }
      return 1;
    }
    if (!a.message) return 1;
    Sleep(1);
  }
}
extern DWORD k32_ndisdev_status_error(uintptr_t) __attribute__((weak));   /* fx-ndis round 32 */
/* GetOverlappedResult for every handle kind (files.c delegates here). */
BOOL k32_overlapped_result(OVERLAPPED *ov, DWORD *done, BOOL wait) {
  uintptr_t status = __atomic_load_n(&ov->internal, __ATOMIC_ACQUIRE);
  if (status == STATUS_PENDING) {
    if (!wait) { SetLastError(ERROR_IO_INCOMPLETE); return 0; }
    HANDLE event = (HANDLE)((uintptr_t)ov->event & ~(uintptr_t)1);
    while ((status = __atomic_load_n(&ov->internal, __ATOMIC_ACQUIRE)) == STATUS_PENDING) {
      if (event) WaitForSingleObject(event, 0xffffffffu);
      else Sleep(1);
    }
  }
  *done = (DWORD)ov->internal_high;
  if (status == STATUS_BUFFER_OVERFLOW) { SetLastError(ERROR_MORE_DATA); return 0; }
  if (status) {
    /* The private Win32 encoding and the device rows (io_status.h); any other
     * NTSTATUS an I/O manager stored (fx-ndis round 32, ndisdev.c) maps through
     * RtlNtStatusToDosError, as kernelbase GetOverlappedResult does. */
    DWORD error = k32_io_error(status);
    if (error == 31 && status != 0xc0000001u && k32_ndisdev_status_error) error = k32_ndisdev_status_error(status);
    SetLastError(error);
    return 0;
  }
  return 1;
}

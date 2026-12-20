/* Original kernel32 facade over copied F5 records and ntdll.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include "trace_checkpoint.h"
#include "heap_trace.h"
#include <w32/shims.h>
DWORD W32API GetLastError(void) { return NtCurrentTeb()->LastErrorValue; }
void W32API SetLastError(DWORD n) { NtCurrentTeb()->LastErrorValue = n; }
int k32_status(int32_t s) {
  if (!s)
    return 1;
  SetLastError(s < 0 && s >= -4095 ? (s == -14   ? 998
                                      : s == -12 ? 8
                                                 : 87)
                                   : RtlNtStatusToDosError(s));
  return 0;
}
void *k32_alloc(DWORD n) {
  const struct w32_services *s = w32_get_services();
  return s->alloc(s->opaque, n);
}
void k32_free(void *p, DWORD n) {
  if (p) {
    const struct w32_services *s = w32_get_services();
    s->free(s->opaque, p, n);
  }
}
/* fx-safedisc round 6: a protection record ("[win32] protect", kernel
 * diagnostics.c w32_protect_note) naming an API a protection check used:
 * the SITE (the API) and a DETAIL of NAME-HEX pairs or a sanitized name,
 * never program or disc bytes. The kernel logs it only for the SafeDisc
 * process (shim secdrv@1) and the processes it creates, and answers in the
 * record's status; its first definite answer is kept, so any other process
 * makes one call at most. The caller's behaviour is unchanged: the last
 * error is preserved. */
static int k32_protect_state; /* 0 unknown, 1 traced, -1 untraced */
int k32_protect_on(void) { return __atomic_load_n(&k32_protect_state, __ATOMIC_RELAXED) >= 0; }
static int k32_token(int c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
         c == '-' || c == '@' || c == '?' || c == '$' || c == ':' || c == '#';
}
void k32_protect(const char *site, const char *detail) {
  if (!k32_protect_on()) return;
  DWORD saved = GetLastError();
  struct ciuki_w32_diagnostic a = {.kind = 1};
  a.header = K32_HEADER(W32_DIAGNOSTIC, a);
  static const char prefix[] = "protect check=", suffix[] = " module=kernel32.dll";
  unsigned at = 0;
  for (const char *p = prefix; *p; p++) a.payload[at++] = (uint8_t)*p;
  /* SITE:DETAIL is one kernel token of at most 127 characters. */
  const char *parts[] = {site ? site : "?", ":", detail ? detail : ""};
  unsigned limit = at + 120;
  for (unsigned i = 0; i < 3; i++)
    for (const unsigned char *p = (const void *)parts[i]; *p && at < limit; p++)
      a.payload[at++] = (uint8_t)(k32_token(*p) ? *p : '_');
  for (const char *p = suffix; *p; p++) a.payload[at++] = (uint8_t)*p;
  int32_t r = w32_ciuki_call(&a, sizeof(a));
  if (!r && (a.status == CIUKI_W32_DIAG_PROTECT_TRACED || a.status == CIUKI_W32_DIAG_PROTECT_UNTRACED))
    __atomic_store_n(&k32_protect_state, a.status == CIUKI_W32_DIAG_PROTECT_TRACED ? 1 : -1, __ATOMIC_RELAXED);
  SetLastError(saved);
}
/* DETAIL "NAME-HEX:NAME-HEX..." from count pairs (const char *, DWORD). */
void k32_protect_hex(const char *site, unsigned count, ...) {
  if (!k32_protect_on()) return;
  char detail[124];
  unsigned at = 0;
  __builtin_va_list ap;
  __builtin_va_start(ap, count);
  for (unsigned i = 0; i < count; i++) {
    const char *name = __builtin_va_arg(ap, const char *);
    DWORD value = __builtin_va_arg(ap, DWORD);
    if (i && at < sizeof(detail) - 1) detail[at++] = ':';
    for (; *name && at < sizeof(detail) - 1; name++) detail[at++] = *name;
    if (at < sizeof(detail) - 1) detail[at++] = '-';
    int shift = 28;
    while (shift > 0 && !((value >> shift) & 15)) shift -= 4;
    for (; shift >= 0 && at < sizeof(detail) - 1; shift -= 4) detail[at++] = "0123456789abcdef"[(value >> shift) & 15];
  }
  __builtin_va_end(ap);
  detail[at] = 0;
  k32_protect(site, detail);
}
HANDLE W32API GetCurrentProcess(void) { return K32_INVALID; }
HANDLE W32API GetCurrentThread(void) { return (HANDLE)(intptr_t)-2; }
DWORD W32API GetCurrentProcessId(void) {
  DWORD id = K32_PTR(NtCurrentTeb()->ClientId.UniqueProcess);
  static uint32_t recorded;
  if (!__atomic_exchange_n(&recorded, 1, __ATOMIC_RELAXED)) {
    k32_protect_hex("GetCurrentProcessId", 1, "pid_hex", id);
    /* Before shim configuration the kernel deliberately answers UNKNOWN.
     * Retry then, so an early loader call does not hide the title's identity. */
    if (!__atomic_load_n(&k32_protect_state, __ATOMIC_RELAXED))
      __atomic_store_n(&recorded, 0, __ATOMIC_RELAXED);
  }
  return id;
}
DWORD W32API GetCurrentThreadId(void) {
  return K32_PTR(NtCurrentTeb()->ClientId.UniqueThread);
}
void *W32API VirtualAlloc(void *p, DWORD n, DWORD flags, DWORD protect) {
  struct ciuki_w32_vm a = {
      .address = K32_PTR(p), .bytes = n, .flags = flags, .protect = protect};
  a.header = K32_HEADER(W32_VM_ALLOC, a);
  return k32_status(w32_ciuki_call(&a, sizeof(a)))
             ? (void *)(uintptr_t)a.address
             : 0;
}
BOOL W32API VirtualFree(void *p, DWORD n, DWORD flags) {
  struct ciuki_w32_vm a = {.address = K32_PTR(p), .bytes = n, .flags = flags};
  a.header = K32_HEADER(W32_VM_FREE, a);
  return k32_status(w32_ciuki_call(&a, sizeof(a)));
}
BOOL W32API VirtualProtect(void *p, DWORD n, DWORD prot, DWORD *old) {
  if (!old) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_vm a = {.address = K32_PTR(p), .bytes = n, .protect = prot};
  a.header = K32_HEADER(W32_VM_PROTECT, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  *old = a.old_protect;
  return 1;
}
DWORD W32API VirtualQuery(const void *p, struct ciuki_w32_memory_info *out,
                          DWORD size) {
  if (!out || size < sizeof(*out)) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_query a = {.address = K32_PTR(p)};
  a.header = K32_HEADER(W32_VM_QUERY, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  *out = a.info;
  return sizeof(*out);
}
HANDLE W32API GetProcessHeap(void) {
  struct w32_peb *p = NtCurrentTeb()->ProcessEnvironmentBlock;
  RtlEnterCriticalSection(p->FastPebLock);
  if (!p->ProcessHeap)
    p->ProcessHeap = RtlCreateHeap(HEAP_GROWABLE, 0, 0, 0, 0, 0);
  RtlLeaveCriticalSection(p->FastPebLock);
  return p->ProcessHeap;
}
extern void k32_heap_register(HANDLE) __attribute__((weak));
extern void k32_heap_unregister(HANDLE) __attribute__((weak));
HANDLE W32API HeapCreate(DWORD f, DWORD initial, DWORD max) {
  HANDLE h = RtlCreateHeap(f, 0, max, initial, 0, 0);
  if (h && k32_heap_register) k32_heap_register(h);   /* GetProcessHeaps, Toolhelp heap lists */
  return h;
}
BOOL W32API HeapDestroy(HANDLE h) {
  if (!h || h == NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap) {
    SetLastError(87);
    return 0;
  }
  if (RtlDestroyHeap(h)) return 0;
  if (k32_heap_unregister) k32_heap_unregister(h);
  return 1;
}
void *W32API HeapAlloc(HANDLE h, DWORD f, DWORD n) {
  void *p = RtlAllocateHeap(h, f, n);
  if (k32_heap_traced())
    k32_heap_trace("HeapAlloc", 0, h, f, n, 0, K32_PTR(p), __builtin_return_address(0));
  return p;
}
void *W32API HeapReAlloc(HANDLE h, DWORD f, void *p, DWORD n) {
  if (!k32_heap_traced()) return RtlReAllocateHeap(h, f, p, n);
  void *caller = __builtin_return_address(0);
  DWORD ptr = K32_PTR(p);
  k32_heap_trace("HeapReAlloc", 1, h, f, ptr, n, 0, caller);
  void *result = RtlReAllocateHeap(h, f, p, n);
  k32_heap_trace("HeapReAlloc", 0, h, f, ptr, n, K32_PTR(result), caller);
  return result;
}
BOOL W32API HeapFree(HANDLE h, DWORD f, void *p) {
  if (!k32_heap_traced()) return RtlFreeHeap(h, f, p);
  void *caller = __builtin_return_address(0);
  DWORD ptr = K32_PTR(p);
  k32_heap_trace("HeapFree", 1, h, f, ptr, 0, 0, caller);
  BOOL result = RtlFreeHeap(h, f, p);
  k32_heap_trace("HeapFree", 0, h, f, ptr, 0, result, caller);
  return result;
}
DWORD W32API HeapSize(HANDLE h, DWORD f, const void *p) {
  DWORD result = RtlSizeHeap(h, f, p);
  if (k32_heap_traced())
    k32_heap_trace("HeapSize", 0, h, f, K32_PTR(p), 0, result, __builtin_return_address(0));
  return result;
}
BOOL W32API HeapValidate(HANDLE h, DWORD f, const void *p) {
  return RtlValidateHeap(h, f, p);
}
BOOL W32API HeapLock(HANDLE h) { return RtlLockHeap(h); }
BOOL W32API HeapUnlock(HANDLE h) { return RtlUnlockHeap(h); }
/* PROCESS_HEAP_ENTRY has RtlWalkHeap's layout with other flag values
 * (winbase.h PROCESS_HEAP_REGION 1, _UNCOMMITTED_RANGE 2, _ENTRY_BUSY 4);
 * the conversion both ways is Wine 10.0 dlls/kernelbase/memory.c HeapWalk. */
BOOL W32API HeapWalk(HANDLE h, struct w32_heap_entry *e) {
  enum { REGION = 1, UNCOMMITTED = 2, BUSY = 4 };
  if (!e) {
    SetLastError(87);
    return 0;
  }
  struct w32_heap_entry r = *e;
  r.Flags = (e->Flags & BUSY ? W32_HEAP_ENTRY_BUSY : 0) | (e->Flags & REGION ? W32_HEAP_ENTRY_REGION : 0) |
            (e->Flags & UNCOMMITTED ? W32_HEAP_ENTRY_UNCOMMITTED : 0);
  NTSTATUS s = RtlWalkHeap(h, &r);
  if (s) {
    SetLastError((ULONG)s == 0x8000001a ? 259 : RtlNtStatusToDosError(s));
    return 0;
  }
  r.Flags = r.Flags & W32_HEAP_ENTRY_BUSY ? BUSY : r.Flags & W32_HEAP_ENTRY_REGION ? REGION
          : r.Flags & W32_HEAP_ENTRY_UNCOMMITTED ? UNCOMMITTED : 0;
  *e = r;
  return 1;
}
static int object(struct ciuki_w32_object_args *a) {
  a->header = K32_HEADER(W32_OBJECT, *a);
  if (!k32_status(w32_ciuki_call(a, sizeof(*a))))
    return 0;
  if (a->error) {
    SetLastError(a->error);
    return a->error == 183;
  }
  return 1;
}
extern int k32_console_handle(HANDLE) __attribute__((weak));
extern BOOL k32_console_close(HANDLE) __attribute__((weak));
extern int k32_native_std(HANDLE) __attribute__((weak));
extern BOOL k32_native_close(HANDLE) __attribute__((weak));
extern void k32_comm_forget(HANDLE) __attribute__((weak));
extern void k32_toolhelp_forget(HANDLE) __attribute__((weak));
extern int k32_ndisdev_handle(HANDLE) __attribute__((weak));   /* fx-ndis round 31 */
extern BOOL k32_ndisdev_close(HANDLE) __attribute__((weak));
BOOL W32API CloseHandle(HANDLE h) {
  if(k32_ndisdev_handle && k32_ndisdev_handle(h))return k32_ndisdev_close(h);
  if(k32_comm_forget)k32_comm_forget(h);
  if(k32_toolhelp_forget)k32_toolhelp_forget(h);
  if(k32_native_std && k32_native_std(h)>=0)return k32_native_close(h);
  if(k32_console_handle && k32_console_handle(h))return k32_console_close(h);
  struct ciuki_w32_object_args a = {.action = W32_OBJ_CLOSE,
                                    .handle = K32_PTR(h)};
  BOOL ok = object(&a);
  /* fx-safedisc round 6: NT raises STATUS_INVALID_HANDLE here only under a
   * debugger; record the failure, the error is unchanged. */
  if (!ok && GetLastError() == 6) k32_protect_hex("CloseHandle", 2, "handle", K32_PTR(h), "error", 6);
  return ok;
}
extern int k32_native_inheritable(HANDLE) __attribute__((weak));
extern BOOL k32_native_set_inherit(HANDLE, BOOL) __attribute__((weak));
extern BOOL k32_native_duplicate(HANDLE, HANDLE *, BOOL, DWORD) __attribute__((weak));
static int current_process(HANDLE p) { return (uintptr_t)p == (uintptr_t)-1; }   /* GetCurrentProcess() */
BOOL W32API DuplicateHandle(HANDLE src, HANDLE h, HANDLE dst, HANDLE *out,
                            DWORD access, BOOL inherit, DWORD options) {
  if (!out && !(options & 1)) {
    SetLastError(87);
    return 0;
  }
  if (k32_native_std && k32_native_std(h) >= 0) {
    /* A native descriptor belongs to this process only. */
    if (!current_process(src) || !current_process(dst)) { SetLastError(50); return 0; }
    return k32_native_duplicate(h, out, inherit, options);
  }
  struct ciuki_w32_object_args a = {.action = W32_OBJ_DUPLICATE,
                                    .handle = K32_PTR(h),
                                    .source = K32_PTR(src),
                                    .target = K32_PTR(dst),
                                    .access = access,
                                    .value = !!inherit,
                                    .flags = options};
  if (!object(&a))
    return 0;
  if (out)
    *out = (HANDLE)(uintptr_t)a.result;
  return 1;
}
static HANDLE named(DWORD type, DWORD action, const WCHAR *name, BOOL inherit,
                    DWORD value, DWORD maximum, DWORD access) {
  struct ciuki_w32_object_args a = {.action = action,
                                    .type = type,
                                    .name = K32_PTR(name),
                                    .flags = !!inherit,
                                    .value = value,
                                    .maximum = maximum,
                                    .access = access};
  if (!object(&a))
    return 0;
  if (action == W32_OBJ_CREATE)
    SetLastError(a.error);
  return (HANDLE)(uintptr_t)a.result;
}
static HANDLE named_a(DWORD type, DWORD action, const char *name, BOOL inherit,
                      DWORD v, DWORD max, DWORD access) {
  WCHAR w[261];
  if (name && !MultiByteToWideChar(1252, 0, name, -1, w, 261))
    return 0;
  return named(type, action, name ? w : 0, inherit, v, max, access);
}
HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *s, BOOL manual, BOOL initial,
                           const char *n) {
  return named_a(W32_OBJ_EVENT, 1, n, s && s->inherit, !!initial, !!manual,
                 ~0u);
}

HANDLE W32API OpenEventA(DWORD access, BOOL inherit, const char *n) {
  return named_a(W32_OBJ_EVENT, 2, n, inherit, 0, 0, access);
}
HANDLE W32API CreateMutexA(SECURITY_ATTRIBUTES *s, BOOL owner, const char *n) {
  return named_a(W32_OBJ_MUTEX, 1, n, s && s->inherit, !!owner, 0, ~0u);
}

HANDLE W32API CreateSemaphoreA(SECURITY_ATTRIBUTES *s, LONG initial, LONG max,
                               const char *n) {
  return named_a(W32_OBJ_SEMAPHORE, 1, n, s && s->inherit, (DWORD)initial,
                 (DWORD)max, ~0u);
}
static BOOL change(HANDLE h, DWORD op) {
  struct ciuki_w32_object_args a = {.action = op, .handle = K32_PTR(h)};
  return object(&a);
}
BOOL W32API SetEvent(HANDLE h) { return change(h, W32_OBJ_SET); }
BOOL W32API ResetEvent(HANDLE h) { return change(h, W32_OBJ_RESET); }
BOOL W32API PulseEvent(HANDLE h) { return change(h, W32_OBJ_PULSE); }
BOOL W32API ReleaseMutex(HANDLE h) { return change(h, W32_OBJ_RELEASE); }
BOOL W32API ReleaseSemaphore(HANDLE h, LONG count, LONG *old) {
  struct ciuki_w32_object_args a = {
      .action = W32_OBJ_RELEASE, .handle = K32_PTR(h), .value = (DWORD)count};
  if (!object(&a))
    return 0;
  if (old)
    *old = (LONG)a.result;
  return 1;
}
HANDLE W32API OpenProcess(DWORD access, BOOL inherit, DWORD id) {
  HANDLE h = named(W32_OBJ_PROCESS, 2, 0, inherit, id, 0, access);
  if (k32_protect_on()) /* fx-safedisc round 6 */
    k32_protect_hex("OpenProcess", 4, "pid_hex", id, "access", access, "self", id == GetCurrentProcessId(),
                    "error", h ? 0 : GetLastError());
  return h;
}
static BOOL exit_code(HANDLE h, DWORD type, DWORD *out) {
  if (!out) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_object_args a = {.action = W32_OBJ_QUERY,
                                    .handle = K32_PTR(h)};
  if (!object(&a))
    return 0;
  if (a.type != type) {
    SetLastError(6);
    return 0;
  }
  *out = a.result;
  return 1;
}
BOOL W32API GetExitCodeProcess(HANDLE h, DWORD *out) {
  return exit_code(h, W32_OBJ_PROCESS, out);
}
BOOL W32API GetExitCodeThread(HANDLE h, DWORD *out) {
  return exit_code(h, W32_OBJ_THREAD, out);
}
BOOL W32API GetHandleInformation(HANDLE h, DWORD *out) {
  if (!out) {
    SetLastError(87);
    return 0;
  }
  if (k32_native_std && k32_native_std(h) >= 0) {
    int r = k32_native_inheritable(h);
    if (r < 0) { SetLastError(6); return 0; }
    *out = (DWORD)r;   /* HANDLE_FLAG_INHERIT */
    return 1;
  }
  struct ciuki_w32_object_args a = {.action = W32_OBJ_QUERY,
                                    .handle = K32_PTR(h)};
  if (!object(&a))
    return 0;
  *out = a.flags;
  return 1;
}
BOOL W32API SetHandleInformation(HANDLE h, DWORD mask, DWORD flags) {
  if (mask & ~1u) {
    SetLastError(87);
    return 0;
  }
  if (!mask) {
    DWORD out;
    return GetHandleInformation(h, &out);
  }
  if (k32_native_std && k32_native_std(h) >= 0)
    return k32_native_set_inherit(h, flags & 1);
  struct ciuki_w32_object_args a = {
      .action = W32_OBJ_SET_INHERIT, .handle = K32_PTR(h), .value = flags & 1};
  return object(&a);
}
/* fx-hlperf2: the handle array of a wait lives on the caller's stack (at
 * most 64 handles, 256 bytes), as in ntdll's NtWaitForSingleObject and
 * USER32's MsgWaitForMultipleObjectsEx; the kernel copies it before it
 * blocks (proc/win32/wait.c w32_wait_call). It was a k32_alloc block: a
 * W32_VM_ALLOC and a W32_VM_FREE system call and a demand-zero fault around
 * every WaitForSingleObject. Half-Life on the T23 (boot 197) made 546-580
 * such pairs per 3.5 s window, most of them the DirectSound mixer worker's
 * WaitForSingleObject(changed, wait) once per pass (audio/runtime.c). On
 * Windows a wait is one kernel call: NtWaitForSingleObject on NT, a VWIN32
 * service on Windows 98. */
static DWORD wait(DWORD n, const HANDLE *handles, BOOL all, DWORD ms,
                  BOOL alertable) {
  extern int k32_apc_register(void);
  if (alertable && !k32_apc_register())
    return ~0u;
  if (n > 64) {   /* fx-hlperf2 review r1: MAXIMUM_WAIT_OBJECTS, before the stack copy */
    SetLastError(87);
    return ~0u;
  }
  DWORD values[64];
  for (DWORD i = 0; i < n; i++)
    values[i] = K32_PTR(handles[i]);
  struct ciuki_w32_wait_args a = {.handles = n ? K32_PTR(values) : 0,
                                  .count = n,
                                  .all = !!all,
                                  .timeout = ms,
                                  .alertable = !!alertable};
  a.header = K32_HEADER(W32_WAIT, a);
  int32_t status = w32_ciuki_call(&a, sizeof(a));
  if (!k32_status(status))
    return ~0u;
  if (a.error) {
    SetLastError(a.error);
    return ~0u;
  }
  return a.result;
}
DWORD W32API WaitForMultipleObjectsEx(DWORD n, const HANDLE *h, BOOL all,
                                      DWORD ms, BOOL alertable) {
  if (!n || n > 64 || !h) {
    SetLastError(87);
    return ~0u;
  }
  return wait(n, h, all, ms, alertable);
}
DWORD W32API WaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all,
                                    DWORD ms) {
  return WaitForMultipleObjectsEx(n, h, all, ms, 0);
}
DWORD W32API WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable) {
  return wait(1, &h, 0, ms, alertable);
}
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms) {
  return wait(1, &h, 0, ms, 0);
}
/* fx-hlperf2: Sleep(0) is one kernel call, the yield (NT NtDelayExecution
 * with a zero interval, NtYieldExecution). The zero-time wait after it only
 * delivers queued APCs, which a non-alertable sleep never does. */
DWORD W32API SleepEx(DWORD ms, BOOL alertable) {
  if (!ms) {
    struct ciuki_w32_system_args a = {.action = W32_S_YIELD};
    a.header = K32_HEADER(W32_SYSTEM, a);
    if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
      return ~0u;
    if (!alertable)
      return 0;
  }
  DWORD r = wait(0, 0, 0, ms, alertable);
  return r == 192 ? r : 0;
}
void W32API Sleep(DWORD ms) { (void)SleepEx(ms, 0); }
DWORD W32API SuspendThread(HANDLE h) {
  struct ciuki_w32_context_args a = {.action = W32_CTX_SUSPEND,
                                     .thread = K32_PTR(h)};
  a.header = K32_HEADER(W32_CONTEXT, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return ~0u;
  if (a.error) {
    SetLastError(a.error);
    return ~0u;
  }
  return a.result;
}
DWORD W32API ResumeThread(HANDLE h) {
  struct ciuki_w32_context_args a = {.action = W32_CTX_RESUME,
                                     .thread = K32_PTR(h)};
  a.header = K32_HEADER(W32_CONTEXT, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return ~0u;
  if (a.error) {
    SetLastError(a.error);
    return ~0u;
  }
  return a.result;
}
static BOOL context(HANDLE h, struct w32_context *c, DWORD op) {
  if (!c) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_context_args a = {.action = op,
                                     .thread = K32_PTR(h),
                                     .context = K32_PTR(c),
                                     .flags = c->ContextFlags};
  a.header = K32_HEADER(W32_CONTEXT, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  return 1;
}
/* fx-safedisc round 6: the flags (CONTEXT_DEBUG_REGISTERS 0x10010), the
 * thread (the current one is the pseudo handle -2) and, after a successful
 * get of the debug registers, Dr7 as the kernel answered it. */
static void context_protect(const char *site, HANDLE h, const struct w32_context *c, BOOL ok, int get) {
  if (!k32_protect_on() || !c) return;
  DWORD flags = c->ContextFlags, debug = (flags & 0x10010u) == 0x10010u;
  if (get && ok && debug)
    k32_protect_hex(site, 4, "flags", flags, "thread", K32_PTR(h), "error", 0, "dr7", c->Dr7);
  else
    k32_protect_hex(site, 3, "flags", flags, "thread", K32_PTR(h), "error", ok ? 0 : GetLastError());
}
BOOL W32API GetThreadContext(HANDLE h, struct w32_context *c) {
  BOOL ok = context(h, c, W32_CTX_GET);
  context_protect("GetThreadContext", h, c, ok, 1);
  return ok;
}
BOOL W32API SetThreadContext(HANDLE h, const struct w32_context *c) {
  BOOL ok = context(h, (void *)c, W32_CTX_SET);
  context_protect("SetThreadContext", h, c, ok, 0);
  return ok;
}
/* fx-safedisc round 6: a named section's open or create in a traced
 * process, by name (SafeDisc 2 names its error-report mapping after its PID before it shows
 * "debugger detected": Wine bug 36934), result and last error. Narrow names
 * are converted by the record's token filter, wide ones lose non-ASCII. */
static void mapping_protect(const char *site, const char *name, const WCHAR *wide, HANDLE h) {
  if (!k32_protect_on() || (!name && !wide)) return;
  DWORD error = GetLastError();
  char detail[100];
  static const char ok[] = "ok-", tag[] = ":name-";
  unsigned at = 0;
  for (const char *p = ok; *p; p++) detail[at++] = *p;
  detail[at++] = h ? '1' : '0';
  static const char err[] = ":error-";
  for (const char *p = err; *p; p++) detail[at++] = *p;
  for (int shift = 28; shift >= 0; shift -= 4) detail[at++] = "0123456789abcdef"[(error >> shift) & 15];
  for (const char *p = tag; *p; p++) detail[at++] = *p;
  for (unsigned i = 0; at < sizeof(detail) - 1; i++) {
    unsigned c = name ? (unsigned char)name[i] : wide[i];
    if (!c) break;
    detail[at++] = (char)(c < 128 ? c : '_');
  }
  detail[at] = 0;
  k32_protect(site, detail);
}
static HANDLE create_mapping(HANDLE file, SECURITY_ATTRIBUTES *sa, DWORD protect, DWORD high, DWORD low,
                             const char *name);
HANDLE W32API CreateFileMappingA(HANDLE file, SECURITY_ATTRIBUTES *sa,
                                 DWORD protect, DWORD high, DWORD low,
                                 const char *name) {
  HANDLE h = create_mapping(file, sa, protect, high, low, name);
  if (name) mapping_protect("CreateFileMapping", name, 0, h);
  return h;
}
static HANDLE create_mapping(HANDLE file, SECURITY_ATTRIBUTES *sa, DWORD protect, DWORD high, DWORD low,
                             const char *name) {
  if (high) {
    SetLastError(223);
    return 0;
  }
  /* fx-inst-engines round 3: flProtect carries the section attributes beside the page protection (Microsoft Learn,
   * CreateFileMappingA: "an application can specify one or more of the following attributes for the file mapping
   * object by combining them with one of the preceding page protection values"; SEC_COMMIT is the default).
   * Wine 10.0 dlls/kernelbase/sync.c CreateFileMappingW splits them off before checking the protection (a
   * protection of 0 is PAGE_READONLY for Windows 9x) and server/mapping.c get_mapping_flags accepts exactly one of
   * SEC_COMMIT, SEC_RESERVE and SEC_IMAGE (SEC_RESERVE on a file is a file section). The kernel's W32_SECTION
   * record takes the page protection alone and answered 87: Wine's DPLAYX creates its shared block with
   * PAGE_READWRITE | SEC_COMMIT, its DllMain failed, and with it every game that loads DirectPlay (RollerCoaster
   * Tycoon). SEC_COMMIT and SEC_RESERVE (a section is committed whole), SEC_NOCACHE (PAGE_NOCACHE) and
   * SEC_WRITECOMBINE (a caching hint) are served; SEC_IMAGE (no image sections through this call),
   * SEC_LARGE_PAGES and SEC_COMMIT | SEC_RESERVE are ERROR_INVALID_PARAMETER. */
  {
    const DWORD file_type = 0x00800000u, image = 0x01000000u, reserve = 0x04000000u, commit = 0x08000000u,
                nocache = 0x10000000u, combine = 0x40000000u, large = 0x80000000u;
    DWORD type = protect & (file_type | image | reserve | commit | nocache | combine | large);
    protect &= ~(file_type | image | reserve | commit | nocache | combine | large);
    if (!(type & (file_type | image | reserve | commit)))
      type |= commit;
    DWORD kind = type & (file_type | image | reserve | commit);
    if ((kind != commit && kind != reserve) || (type & large)) {
      SetLastError(87);
      return 0;
    }
    if (!protect)
      protect = W32_PAGE_READONLY;
    if (type & nocache)
      protect |= W32_PAGE_NOCACHE;
  }
  WCHAR w[261];
  if (name && !MultiByteToWideChar(1252, 0, name, -1, w, 261))
    return 0;
  struct ciuki_w32_section_args a = {
      .kind = file == K32_INVALID ? W32_SEC_PAGEFILE : W32_SEC_FILE,
      .file = K32_PTR(file),
      .bytes = low,
      .protect = protect,
      .name = K32_PTR(name ? w : 0),
      .flags = sa && sa->inherit};
  a.header = K32_HEADER(W32_SECTION, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  if (a.error && a.error != 183) {
    SetLastError(a.error);
    return 0;
  }
  SetLastError(a.error);
  return (HANDLE)(uintptr_t)a.result;
}
/* fx-hlrun (Half-Life's OpenGL renderer imports it): open a section named
 * by CreateFileMapping. A missing name is ERROR_INVALID_PARAMETER and an
 * unknown one ERROR_FILE_NOT_FOUND (Microsoft OpenFileMapping reference;
 * Wine 10.0 dlls/kernelbase/sync.c OpenFileMappingW). Windows 9x does not
 * check section access, so the handle is opened with full access (Wine
 * tries SECTION_MAP_READ|SECTION_MAP_WRITE first when it emulates 9x);
 * MapViewOfFile still applies the section's own page protection. */
HANDLE W32API OpenFileMappingA(DWORD access, BOOL inherit, const char *name) {
  (void)access;
  if (!name) {
    SetLastError(87);
    return 0;
  }
  HANDLE h = named_a(W32_OBJ_SECTION, W32_OBJ_OPEN, name, inherit, 0, 0, ~0u);
  mapping_protect("OpenFileMapping", name, 0, h);
  return h;
}
HANDLE W32API OpenFileMappingW(DWORD access, BOOL inherit, const WCHAR *name) {
  (void)access;
  if (!name) {
    SetLastError(87);
    return 0;
  }
  HANDLE h = named(W32_OBJ_SECTION, W32_OBJ_OPEN, name, inherit, 0, 0, ~0u);
  mapping_protect("OpenFileMapping", 0, name, h);
  return h;
}
void *W32API MapViewOfFileEx(HANDLE h, DWORD access, DWORD high, DWORD low,
                             DWORD bytes, void *base) {
  struct ciuki_w32_view_args a = {.action = W32_VIEW_MAP,
                                  .section = K32_PTR(h),
                                  .address = K32_PTR(base),
                                  .bytes = bytes,
                                  .offset_lo = low,
                                  .offset_hi = high,
                                  .access = access};
  a.header = K32_HEADER(W32_VIEW, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  return (void *)(uintptr_t)a.result;
}
void *W32API MapViewOfFile(HANDLE h, DWORD access, DWORD high, DWORD low,
                           DWORD bytes) {
  return MapViewOfFileEx(h, access, high, low, bytes, 0);
}
static BOOL view(const void *p, DWORD n, DWORD op) {
  struct ciuki_w32_view_args a = {
      .action = op, .address = K32_PTR(p), .bytes = n};
  a.header = K32_HEADER(W32_VIEW, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  return 1;
}
BOOL W32API UnmapViewOfFile(const void *p) {
  return view(p, 0, W32_VIEW_UNMAP);
}
BOOL W32API FlushViewOfFile(const void *p, DWORD n) {
  return view(p, n, W32_VIEW_FLUSH);
}
static volatile DWORD tls_lock, tls_bits[2], tls_generation[64];
static void tls_enter(void) {
  while (__atomic_exchange_n(&tls_lock, 1, __ATOMIC_ACQUIRE)) {
    /* fx-exitproc: a CRT detach calls TlsFree; a terminated peer may have
     * died inside this short section (ExitProcess). */
    if (w32_exit_takeover())
      break;
  }
}
static void tls_leave(void) {
  __atomic_store_n(&tls_lock, 0, __ATOMIC_RELEASE);
}
DWORD W32API TlsAlloc(void) {
  tls_enter();
  for (DWORD i = 0; i < 64; i++)
    if (!(tls_bits[i / 32] & (1u << (i % 32)))) {
      tls_bits[i / 32] |= 1u << (i % 32);
      if (!++tls_generation[i])
        ++tls_generation[i];
      NtCurrentTeb()->TlsSlots[i] = 0;
      NtCurrentTeb()->CoreTlsGeneration[i] = tls_generation[i];
      tls_leave();
      return i;
    }
  tls_leave();
  SetLastError(8);
  return ~0u;
}
BOOL W32API TlsFree(DWORD i) {
  if (i >= 64) {
    SetLastError(87);
    return 0;
  }
  tls_enter();
  DWORD bit = 1u << (i % 32);
  if (!(tls_bits[i / 32] & bit)) {
    tls_leave();
    SetLastError(87);
    return 0;
  }
  tls_bits[i / 32] &= ~bit;
  tls_leave();
  return 1;
}
void *W32API TlsGetValue(DWORD i) {
  if (i >= 64) {
    SetLastError(87);
    return 0;
  }
  if (NtCurrentTeb()->CoreTlsGeneration[i] != tls_generation[i]) {
    NtCurrentTeb()->TlsSlots[i] = 0;
    NtCurrentTeb()->CoreTlsGeneration[i] = tls_generation[i];
  }
  SetLastError(0);
  return NtCurrentTeb()->TlsSlots[i];
}
BOOL W32API TlsSetValue(DWORD i, void *p) {
  if (i >= 64) {
    SetLastError(87);
    return 0;
  }
  NtCurrentTeb()->TlsSlots[i] = p;
  NtCurrentTeb()->CoreTlsGeneration[i] = tls_generation[i];
  return 1;
}
/* fx-safedisc round 7: the process receives the Windows NT version answer
 * (shim version@1 answering NT 4.0, 2000 or XP; the same test as
 * ntdevice.c nt_process). */
int k32_nt_version(void) {
  const struct ciuki_w32_compat *c = w32_shim_current();
  return c && (c->mask & W32_SHIM_BIT(W32_SH_VERSION)) && c->version >= 3 && c->version <= 5;
}
/* XP queries another process with PROCESS_QUERY_INFORMATION. CiukiOS has
 * no attachable Win32 debugger, but an invalid/denied handle still fails. */
BOOL W32API CheckRemoteDebuggerPresent(HANDLE process, BOOL *present) {
  if (!process || !present) { SetLastError(87); return 0; }
  struct ciuki_w32_system_args a={.header=K32_HEADER(W32_SYSTEM,a),
      .action=W32_S_PROCESS_BASIC,.handle=K32_PTR(process)};
  BOOL ok=k32_status(w32_ciuki_call(&a,sizeof(a)));
  if (ok && a.error) { SetLastError(a.error); ok=0; }
  if (ok) *present=0;
  if (k32_protect_on()) k32_protect_hex("CheckRemoteDebuggerPresent",3,
      "handle",K32_PTR(process),"result",ok,"error",ok?0:GetLastError());
  return ok;
}
void W32API OutputDebugStringA(const char *s) {
  DWORD saved = GetLastError();
  /* fx-safedisc round 6: the length and the last error the caller set, never
   * the text. */
  if (k32_protect_on()) {
    DWORD n = 0;
    if (s) while (s[n] && n < 0xffffu) n++;
    k32_protect_hex("OutputDebugString", 2, "length", n, "lasterror", saved);
  }
  w32_diag("debug", "kernel32", s ? s : "");
  /* fx-safedisc round 7: Windows 98 preserves the last error. Windows NT
   * raises DBG_PRINTEXCEPTION_C; with no debugger it handles the exception
   * itself and opens the DBWIN_BUFFER section of a system-wide monitor,
   * whose failed open leaves ERROR_FILE_NOT_FOUND (Wine 10.0
   * dlls/kernelbase/debug.c OutputDebugStringA; ReactOS
   * dll/win32/kernel32/client/debugger.c). CiukiOS has neither a Win32
   * debugger nor a DBWIN monitor, so an NT-version process gets 2. */
  SetLastError(k32_nt_version() ? 2 : saved);
}
BOOL W32API TerminateProcess(HANDLE h, DWORD code) {
  if (k32_protect_on()) k32_protect_hex("TerminateProcess", 2, "handle", K32_PTR(h), "code", code); /* fx-safedisc round 6 */
  struct ciuki_w32_system_args a = {
      .action = W32_S_TERMINATE_PROCESS, .handle = K32_PTR(h), .value = code};
  a.header = K32_HEADER(W32_SYSTEM, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  return 1;
}
extern void W32API CiukiThreadDetach(void);
extern void W32API CiukiProcessExit(ULONG);
extern void k32_console_note_thread_exit(DWORD) __attribute__((weak));
HANDLE W32API GetModuleHandleA(const char *);
void *W32API GetProcAddress(HANDLE, const char *);
/* fx-cdclose: per-thread USER and OpenGL state is released here, before the
 * DLL_THREAD_DETACH notifications and outside the loader lock, as the
 * Windows window manager releases a thread at its termination rather than
 * in USER32's DllMain. Those libraries take the loader lock while they hold
 * their own lock (FastPebLock is the loader lock and carries every w32srv
 * transaction), so taking their lock under the loader lock deadlocked an
 * exiting worker against its window thread (CD Player Close, acc-desktop-cd
 * beta-img15). Microsoft, "Dynamic-Link Library Best Practices": the loader
 * lock has the highest precedence in the lock hierarchy. */
/* Internal wait records are not DLL detach work: a terminated thread never
 * runs those notifications, and the victim stack may already be unmapped. */
static void thread_wait_cleanup(DWORD tid) {
  extern void k32_condition_thread_cleanup(DWORD) __attribute__((weak));
  extern void k32_comm_thread_cleanup(DWORD) __attribute__((weak));
  if (k32_condition_thread_cleanup) k32_condition_thread_cleanup(tid);
  if (k32_comm_thread_cleanup) k32_comm_thread_cleanup(tid);
  HANDLE winmm = GetModuleHandleA("winmm.dll");
  void(W32API *cleanup)(DWORD) = winmm ? GetProcAddress(winmm, "CiukiMciThreadCleanup") : 0;
  if (cleanup) cleanup(tid);
}
static void thread_exit_callouts(void) {
  thread_wait_cleanup(GetCurrentThreadId());
  static const char *const modules[] = {"user32.dll", "opengl32.dll"};
  static const char *const exports[] = {"w32_user_thread_exit", "CiukiGlThreadExit"};
  for (unsigned i = 0; i < 2; i++) {
    HANDLE module = GetModuleHandleA(modules[i]);
    void(W32API * release)(void) = module ? GetProcAddress(module, exports[i]) : 0;
    if (release)
      release();
  }
}
void W32API ExitThread(DWORD code) {
  if(k32_console_note_thread_exit)k32_console_note_thread_exit(code);
  thread_exit_callouts();
  CiukiThreadDetach();
  /* Resolver results remain available to DLL_THREAD_DETACH callbacks. The
   * final release runs after those callbacks, outside the loader lock. */
  HANDLE winsock = GetModuleHandleA("wsock32.dll");
  void(W32API *release_winsock)(void) = winsock ? GetProcAddress(winsock,"CiukiWinsockThreadExit") : 0;
  if(release_winsock)release_winsock();
  struct ciuki_w32_system_args a = {.action = W32_S_THREAD_EXIT, .value = code};
  a.header = K32_HEADER(W32_SYSTEM, a);
  w32_ciuki_call(&a, sizeof(a));
  w32_terminate(code);
}
/* fx-exitproc: the other threads are terminated (no DLL_THREAD_DETACH)
 * under the loader lock before DLL_PROCESS_DETACH runs, as Windows does
 * (Microsoft, ExitProcess remarks); see ntdll CiukiProcessExit. Before, the
 * detach ran beside live threads that could hold USER, GL, winmm or loader
 * state. */
void W32API ExitProcess(DWORD code) {
  if (code) k32_trace_before("ExitProcess",code);
  CiukiProcessExit(code);
  w32_terminate(code);
}
LONG W32API InterlockedIncrement(volatile LONG *p) {
  return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST);
}
LONG W32API InterlockedDecrement(volatile LONG *p) {
  return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST);
}
LONG W32API InterlockedExchange(volatile LONG *p, LONG v) {
  return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST);
}
LONG W32API InterlockedCompareExchange(volatile LONG *p, LONG v, LONG old) {
  __atomic_compare_exchange_n(p, &old, v, 0, __ATOMIC_SEQ_CST,
                              __ATOMIC_SEQ_CST);
  return old;
}
int W32API MulDiv(int a, int b, int c) {
  if (!c)
    return -1;
  int64_t product = (int64_t)a * b;
  int neg = (product < 0) ^ (c < 0);
  uint64_t mag = product < 0 ? (uint64_t)-product : (uint64_t)product;
  uint32_t divisor = c < 0 ? 0u - (uint32_t)c : (uint32_t)c;
  uint64_t q = (mag + divisor / 2) / divisor;
  if (q > (neg ? 0x80000000u : 0x7fffffffu))
    return -1;
  return neg ? (int)(0u - (uint32_t)q) : (int)q;
}

extern int W32API CiukiThreadAttach(void);
struct thread_start {
  DWORD(W32API *entry)(void *);
  void *argument;
};
static void W32API thread_entry(void *argument) {
  struct thread_start start = *(struct thread_start *)argument;
  k32_free(argument, sizeof(start));
  if (!CiukiThreadAttach()) {
    /* fx-gtad3d round 4: the thread ends before its routine; name it (a
     * creator waiting for the thread's first answer would otherwise wait
     * with no record of why). */
    w32_diag("warning", "kernel32.dll", "thread-attach-failed");
    ExitThread(1114);
  }
  DWORD result = start.entry(start.argument);
  ExitThread(result);
}
/* TerminateThread runs no DLL detach (Microsoft TerminateThread remarks), but
 * the window manager still owns the victim's windows, timers, hooks and
 * clipboard lock. In-process USER releases them without calling the victim's
 * procedures. Winsock reclaims the stopped victim's private descriptors and
 * resolver state at the same boundary. No library is loaded for cleanup. */
static void terminated_thread_cleanup(DWORD tid) {
  thread_wait_cleanup(tid);
  extern void k32_console_thread_cleanup(DWORD) __attribute__((weak));
  if (k32_console_thread_cleanup) k32_console_thread_cleanup(tid);
  HANDLE user = GetModuleHandleA("user32.dll");
  void(W32API * cleanup)(DWORD) =
      user ? GetProcAddress(user, "w32_user_thread_cleanup") : 0;
  if (cleanup)
    cleanup(tid);
  HANDLE winsock = GetModuleHandleA("wsock32.dll");
  void(W32API * release_winsock)(DWORD) =
      winsock ? GetProcAddress(winsock, "CiukiWinsockThreadCleanup") : 0;
  if (release_winsock)
    release_winsock(tid);
}
BOOL W32API TerminateThread(HANDLE h, DWORD code) {
  struct ciuki_w32_system_args a = {
      .action = W32_S_TERMINATE_THREAD, .handle = K32_PTR(h), .value = code};
  a.header = K32_HEADER(W32_SYSTEM, a);
  DWORD saved = GetLastError();
  /* A self-termination never returns to user mode. Duplicated handles have
   * the same native identity; only release if termination is authorized. */
  struct ciuki_w32_object_args thread = {
      .action = W32_OBJ_QUERY, .handle = K32_PTR(h)};
  if (object(&thread) && thread.type == W32_OBJ_THREAD &&
      thread.value == GetCurrentThreadId() && (thread.access & 1))
    terminated_thread_cleanup(thread.value);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  if (a.result && a.result != GetCurrentThreadId())
    terminated_thread_cleanup(a.result);
  SetLastError(saved);
  return 1;
}
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *sa, DWORD stack,
                           DWORD(W32API *entry)(void *), void *arg, DWORD flags,
                           DWORD *id) {
  if (!entry || flags & ~0x10004u) {
    SetLastError(87);
    return 0;
  }
  struct thread_start *start = k32_alloc(sizeof(*start));
  if (!start) {
    SetLastError(8);
    return 0;
  }
  *start = (struct thread_start){entry, arg};
  struct ciuki_w32_thread a = {.entry = K32_PTR(thread_entry),
                               .argument = K32_PTR(start),
                               .trampoline = K32_PTR(thread_entry),
                               .stack_bytes = stack,
                               .flags = flags | 4};
  a.header = K32_HEADER(W32_THREAD, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a)))) {
    k32_free(start, sizeof(*start));
    return 0;
  }
  HANDLE h = named(W32_OBJ_THREAD, 2, 0, sa && sa->inherit, a.tid, 0, ~0u);
  if (!h) {
    DWORD error = GetLastError();
    struct ciuki_w32_system_args cancel = {
        .action = W32_S_TERMINATE_THREAD, .extra = a.tid, .value = 8};
    cancel.header = K32_HEADER(W32_SYSTEM, cancel);
    w32_ciuki_call(&cancel, sizeof(cancel));
    k32_free(start, sizeof(*start));
    SetLastError(error);
    return 0;
  }
  if (id)
    *id = a.tid;
  if (!(flags & 4))
    ResumeThread(h);
  return h;
}

static BOOL priority(HANDLE h, DWORD value, DWORD action, DWORD *result) {
  struct ciuki_w32_system_args a = {
      .action = action, .handle = K32_PTR(h), .value = value};
  a.header = K32_HEADER(W32_SYSTEM, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  if (result)
    *result = a.result;
  return 1;
}
BOOL W32API SetThreadPriority(HANDLE h, int relative) {
  return priority(h, (DWORD)relative, W32_S_THREAD_PRIORITY, 0);
}
int W32API GetThreadPriority(HANDLE h) {
  DWORD result;
  return priority(h, 1, W32_S_QUERY_PRIORITY, &result) ? (int)result
                                                       : 0x7fffffff;
}
BOOL W32API SetPriorityClass(HANDLE h, DWORD cls) {
  return priority(h, cls, W32_S_PROCESS_PRIORITY, 0);
}
DWORD W32API GetPriorityClass(HANDLE h) {
  DWORD result;
  return priority(h, 2, W32_S_QUERY_PRIORITY, &result) ? result : 0;
}
BOOL W32API SetProcessAffinityMask(HANDLE h, uintptr_t mask) {
  DWORD ignored;
  if (!exit_code(h, W32_OBJ_PROCESS, &ignored))
    return 0;
  if (mask != 1) {
    SetLastError(87);
    return 0;
  }
  return 1;
}
BOOL W32API GetProcessAffinityMask(HANDLE h, uintptr_t *process,
                                   uintptr_t *system) {
  DWORD ignored;
  if (!process || !system) {
    SetLastError(87);
    return 0;
  }
  if (!exit_code(h, W32_OBJ_PROCESS, &ignored))
    return 0;
  *process = *system = 1;
  return 1;
}
BOOL W32API SwitchToThread(void) {
  struct ciuki_w32_system_args a = {.action = W32_S_YIELD};
  a.header = K32_HEADER(W32_SYSTEM, a);
  return k32_status(w32_ciuki_call(&a, sizeof(a)));
}

HANDLE W32API CreateWaitableTimerA(SECURITY_ATTRIBUTES *s, BOOL manual,
                                   const char *name) {
  return named_a(W32_OBJ_TIMER, W32_OBJ_CREATE, name, s && s->inherit, 0,
                 !!manual, ~0u);
}
BOOL W32API SetWaitableTimer(HANDLE h, const int64_t *due, LONG period,
                             void *routine, void *argument, BOOL resume) {
  (void)resume;
  if (!due || period < 0) {
    SetLastError(87);
    return 0;
  }
  uint64_t value = (uint64_t)*due;
  struct ciuki_w32_object_args a = {.action = W32_OBJ_TIMER_SET,
                                    .handle = K32_PTR(h),
                                    .value = (DWORD)value,
                                    .maximum = (DWORD)(value >> 32),
                                    .extra = (DWORD)period,
                                    .source = K32_PTR(routine),
                                    .target = K32_PTR(argument)};
  return object(&a);
}
BOOL W32API CancelWaitableTimer(HANDLE h) {
  return change(h, W32_OBJ_TIMER_CANCEL);
}
DWORD W32API SignalObjectAndWait(HANDLE signal, HANDLE object_, DWORD timeout,
                                 BOOL alertable) {
  extern int k32_apc_register(void);
  if (alertable && !k32_apc_register())
    return ~0u;
  DWORD handle = K32_PTR(object_); /* fx-hlperf2: on the stack, as wait() */
  struct ciuki_w32_wait_args a = {.handles = K32_PTR(&handle),
                                  .count = 1,
                                  .timeout = timeout,
                                  .alertable = !!alertable,
                                  .signal = K32_PTR(signal)};
  a.header = K32_HEADER(W32_WAIT, a);
  int32_t status = w32_ciuki_call(&a, sizeof(a));
  if (!k32_status(status))
    return ~0u;
  if (a.error) {
    SetLastError(a.error);
    return ~0u;
  }
  return a.result;
}

BOOL W32API TryEnterCriticalSection(RTL_CRITICAL_SECTION *section) {
  return !!RtlTryEnterCriticalSection(section);
}
BOOL W32API InitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION *section,
                                                  DWORD spin) {
  return k32_status(RtlInitializeCriticalSectionAndSpinCount(section, spin));
}

/* fx-safedisc round 7-8: Windows NT's WriteProcessMemory writes the
 * target's PAGE_EXECUTE and PAGE_EXECUTE_READ pages (Wine 10.0
 * dlls/kernelbase/memory.c WriteProcessMemory; ReactOS
 * dll/win32/kernel32/client/proc.c): it unprotects the first region, writes
 * and restores. Since round 8 the kernel does that for an NT-version process
 * without changing any protection (src/kernel/proc/win32/system.c
 * nt_exec_span); W32_S_WRITE_MEMORY answers 299 (ERROR_PARTIAL_COPY), writing
 * nothing, for every other destination it cannot write, and for a Windows 98
 * process's execute pages. The instruction-cache flush is a no-op on i386
 * (win98.c FlushInstructionCache). */
static BOOL process_memory(HANDLE h, const void *src, void *dst, DWORD n,
                            DWORD *done, DWORD op) {
  struct ciuki_w32_system_args a={.header={1,sizeof(a),W32_SYSTEM,0},
      .action=op,.handle=K32_PTR(h),.low=K32_PTR(src),.high=K32_PTR(dst),.extra=n};
  if (done) *done=0;
  BOOL ok = k32_status(w32_ciuki_call(&a,sizeof(a)));
  if (ok && a.error) { SetLastError(a.error); ok = 0; }
  if (ok && done) *done=a.result;
  /* fx-safedisc round 6: the target, address and size, never the bytes. */
  if (k32_protect_on())
    k32_protect_hex(op == W32_S_READ_MEMORY ? "ReadProcessMemory" : "WriteProcessMemory", 5, "handle", K32_PTR(h),
                    "address", op == W32_S_READ_MEMORY ? K32_PTR(src) : K32_PTR(dst), "size", n,
                    "error", ok ? 0 : GetLastError(), "done", ok ? a.result : 0);
  return ok;
}
BOOL W32API ReadProcessMemory(HANDLE h, const void *src, void *dst, DWORD n, DWORD *done) {
  return process_memory(h,src,dst,n,done,W32_S_READ_MEMORY);
}
BOOL W32API WriteProcessMemory(HANDLE h, void *dst, const void *src, DWORD n, DWORD *done) {
  return process_memory(h,src,dst,n,done,W32_S_WRITE_MEMORY);
}
/* f5-20A: synchronization, process and heap queries the reused Wine DLLs
 * import. The kernel validates a semaphore maximum even for an open, so
 * OpenSemaphore passes a neutral one; the open ignores it. */
HANDLE W32API OpenSemaphoreA(DWORD access, BOOL inherit, const char *n) {
  if (!n) {
    SetLastError(87);
    return 0;
  }
  return named_a(W32_OBJ_SEMAPHORE, W32_OBJ_OPEN, n, inherit, 0, 1, access);
}
static int process_handle(HANDLE h) {
  if (h == K32_INVALID)
    return 1;
  struct ciuki_w32_object_args a = {.action = W32_OBJ_QUERY,
                                    .handle = K32_PTR(h)};
  if (!object(&a))
    return 0;
  if (a.type != W32_OBJ_PROCESS) {
    SetLastError(6);
    return 0;
  }
  return 1;
}
/* 32-bit Windows: a valid process handle is never a WOW64 process. */
BOOL W32API IsWow64Process(HANDLE h, BOOL *wow64) {
  if (!wow64) {
    SetLastError(87);
    return 0;
  }
  if (!process_handle(h))
    return 0;
  *wow64 = 0;
  return 1;
}
/* Windows 98 has a single session: every live process is in session 0. */
BOOL W32API ProcessIdToSessionId(DWORD pid, DWORD *session) {
  if (!session) {
    SetLastError(87);
    return 0;
  }
  if (pid != GetCurrentProcessId()) {
    HANDLE h = OpenProcess(0x400, 0, pid);
    if (!h) {
      SetLastError(87);
      return 0;
    }
    CloseHandle(h);
  }
  *session = 0;
  return 1;
}
/* GetThreadId retains its legacy pseudo-handle-only public contract. */
DWORD W32API GetThreadId(HANDLE h) {
  if (h == GetCurrentThread())
    return GetCurrentThreadId();
  struct ciuki_w32_object_args a = {.action = W32_OBJ_QUERY,
                                    .handle = K32_PTR(h)};
  if (!object(&a))
    return 0;
  SetLastError(a.type == W32_OBJ_THREAD ? 50 : 6);
  return 0;
}
/* Largest free block of the heap; NO_ERROR with zero when none is free.
 * fx-q3cpu round 3: ntdll's RtlCompactHeap, as Windows and Wine 10.0
 * kernelbase (memory.c 716) call it; an invalid heap sets
 * ERROR_INVALID_HANDLE there. */
DWORD W32API HeapCompact(HANDLE h, DWORD flags) {
  SetLastError(0);
  return RtlCompactHeap(h, flags);
}
/* fx-q3cpu round 3 (lead decision item 3): Wine 10.0 kernelbase memory.c
 * 754-769 (kernel32.spec 951/955 import them): the ntdll functions, their
 * NTSTATUS turned into the last error. */
BOOL W32API HeapQueryInformation(HANDLE h, DWORD info_class, void *info, uintptr_t size, uintptr_t *size_out) {
  return k32_status(RtlQueryHeapInformation(h, info_class, info, size, size_out));
}
BOOL W32API HeapSetInformation(HANDLE h, DWORD info_class, void *info, uintptr_t size) {
  return k32_status(RtlSetHeapInformation(h, info_class, info, size));
}

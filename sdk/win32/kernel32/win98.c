/* Windows 98 KERNEL32 exports that the CiukiOS KERNEL32 lacked (fx-w32exports).
 *
 * The export set is Windows 98 SE KERNEL32 4.10 (Geoff Chappell, "KERNEL32
 * Functions", https://www.geoffchappell.com/studies/windows/win32/kernel32/api/,
 * and the ordinal table .../kernel32/history/ords410.htm); behaviour follows
 * the Microsoft Learn reference of each function and, for the Windows 9x
 * internals, Wine 10.0 (dlls/kernel32, dlls/krnl386.exe16) whose source is
 * cited per function. Names that Windows 98 exports but implements only on NT
 * are generated W21 stubs (scripts/win32/win98_exports.py), not here.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>

typedef uint16_t ATOM;
extern W32_NORETURN void W32API ExitProcess(DWORD);
extern HANDLE W32API GetModuleHandleA(const char *);
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE, const char *);
extern DWORD W32API GetOEMCP(void);
extern DWORD W32API GetCurrentThreadId(void);
extern BOOL W32API DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE *, DWORD, BOOL, DWORD);
extern HANDLE W32API GetCurrentProcess(void);
extern BOOL W32API CreateDirectoryW(const WCHAR *, SECURITY_ATTRIBUTES *);
extern DWORD W32API GetProfileIntA(const char *, const char *, int);
extern DWORD W32API GetProfileSectionA(const char *, char *, DWORD);
extern BOOL W32API WriteProfileStringA(const char *, const char *, const char *);
extern BOOL W32API WriteProfileSectionA(const char *, const char *);
extern BOOL W32API WritePrivateProfileSectionA(const char *, const char *, const char *);
extern HANDLE W32API OpenEventA(DWORD, BOOL, const char *);
extern BOOL W32API GetCommState(HANDLE, void *);

/* ---- trivial on x86 ------------------------------------------------------ */

/* x86 keeps instruction fetch coherent with data writes; Microsoft Learn
 * "FlushInstructionCache" asks callers to flush after writing code, and Wine
 * (dlls/ntdll/unix/virtual.c NtFlushInstructionCache) does nothing on i386. */
BOOL W32API FlushInstructionCache(HANDLE process, const void *base, DWORD size) {
  (void)process;
  (void)base;
  (void)size;
  return 1;
}
/* Windows reads the PEB byte; it starts clear because no debugger can
 * attach. A program's own PEB edits remain visible as on Windows. */
extern void k32_protect(const char *, const char *) __attribute__((weak));
BOOL W32API IsDebuggerPresent(void) {
  struct w32_teb *t=NtCurrentTeb();
  BOOL present=t&&t->ProcessEnvironmentBlock&&t->ProcessEnvironmentBlock->BeingDebugged;
  if (k32_protect) k32_protect("IsDebuggerPresent", present?"result-1":"result-0");
  return present;
}

/* SetFileApisToOEM/ANSI select the code page of the ANSI file functions
 * (Microsoft Learn "SetFileApisToOEM"). The flag is kept per process; the
 * file functions keep their ANSI (1252) conversion, which equals the OEM one
 * for every ASCII path. */
static BOOL file_apis_ansi = 1;
BOOL W32API AreFileApisANSI(void) { return file_apis_ansi; }
void W32API SetFileApisToANSI(void) { file_apis_ansi = 1; }
void W32API SetFileApisToOEM(void) { file_apis_ansi = 0; }

/* Windows 98 consoles use the OEM code page (Microsoft Learn "GetConsoleCP";
 * SetConsoleCP is not supported on Windows 95/98/Me and stays a stub). */
DWORD W32API GetConsoleCP(void) { return GetOEMCP(); }
DWORD W32API GetConsoleOutputCP(void) { return GetOEMCP(); }

/* FatalExit hands control to a debugger, or ends the process when none is
 * present (Microsoft Learn "FatalExit"). */
void W32API FatalExit(int code) { ExitProcess((DWORD)code); }
/* FatalAppExit shows the message in a message box, then ends the process
 * (Microsoft Learn "FatalAppExitA"); USER is loaded on demand. */
typedef int(W32API *k32_message_box)(HANDLE, const char *, const char *, DWORD);
void W32API FatalAppExitA(DWORD action, const char *text) {
  (void)action;
  if (text) {
    OutputDebugStringA(text);
    HANDLE user = GetModuleHandleA("user32.dll");
    if (!user)
      user = LoadLibraryA("user32.dll");
    k32_message_box box = user ? (k32_message_box)GetProcAddress(user, "MessageBoxA") : 0;
    if (box)
      box(0, text, "Fatal Application Exit", 0x00011010u); /* MB_SYSTEMMODAL|MB_ICONHAND|MB_SETFOREGROUND */
  }
  ExitProcess(255);
}
void W32API FatalAppExitW(DWORD action, const WCHAR *text) {
  char buffer[512];
  if (!text || !WideCharToMultiByte(1252, 0, text, -1, buffer, sizeof(buffer), 0, 0))
    buffer[0] = 0;
  buffer[sizeof(buffer) - 1] = 0;
  FatalAppExitA(action, buffer);
}

/* ---- local atom table (Microsoft Learn "AddAtomA", "Atom Tables") -------- */
/* Windows 98 keeps a per-process local table, string atoms 0xC000-0xFFFF,
 * case-insensitive, reference counted; integer atoms (MAKEINTATOM, 1-0xBFFF,
 * also written "#1234") are not stored. */
struct k32_atom {
  uint16_t refs;
  char name[256];
};
static struct k32_atom *atoms;
static DWORD atom_count;
static int atom_integer(const char *name, ATOM *out) {
  uintptr_t v = (uintptr_t)name;
  if (v <= 0xffff) {
    if (!v || v >= 0xc000) {
      SetLastError(87);
      return -1;
    }
    *out = (ATOM)v;
    return 1;
  }
  if (name[0] != '#')
    return 0;
  DWORD n = 0;
  const char *p = name + 1;
  if (!*p)
    return 0;
  for (; *p; p++) {
    if (*p < '0' || *p > '9')
      return 0;
    n = n * 10 + (DWORD)(*p - '0');
    if (n > 0xffff)
      break;
  }
  if (*p || !n || n >= 0xc000) {
    SetLastError(87);
    return -1;
  }
  *out = (ATOM)n;
  return 1;
}
static int atom_equal(const char *a, const char *b) {
  for (;; a++, b++) {
    char x = *a, y = *b;
    if (x >= 'a' && x <= 'z')
      x -= 32;
    if (y >= 'a' && y <= 'z')
      y -= 32;
    if (x != y)
      return 0;
    if (!x)
      return 1;
  }
}
static ATOM atom_find(const char *name) {
  for (DWORD i = 0; i < atom_count; i++)
    if (atoms[i].refs && atom_equal(atoms[i].name, name))
      return (ATOM)(0xc000 + i);
  return 0;
}
BOOL W32API InitAtomTable(DWORD size) {
  (void)size; /* the table grows on demand */
  return 1;
}
ATOM W32API AddAtomA(const char *name) {
  ATOM a;
  int integer = atom_integer(name, &a);
  if (integer)
    return integer > 0 ? a : 0;
  if (w32_strlen(name) > 255) {
    SetLastError(87);
    return 0;
  }
  a = atom_find(name);
  if (a) {
    if (atoms[a - 0xc000].refs < 0xffff)
      atoms[a - 0xc000].refs++;
    return a;
  }
  DWORD slot = 0;
  while (slot < atom_count && atoms[slot].refs)
    slot++;
  if (slot == atom_count) {
    if (atom_count >= 0x4000) {
      SetLastError(8);
      return 0;
    }
    DWORD grow = atom_count ? atom_count * 2 : 16;
    if (grow > 0x4000)
      grow = 0x4000;
    struct k32_atom *p = atoms ? HeapReAlloc(GetProcessHeap(), 8, atoms, grow * sizeof(*p))
                               : HeapAlloc(GetProcessHeap(), 8, grow * sizeof(*p));
    if (!p) {
      SetLastError(8);
      return 0;
    }
    atoms = p;
    atom_count = grow;
  }
  atoms[slot].refs = 1;
  w32_copy(atoms[slot].name, name, (uint32_t)w32_strlen(name) + 1);
  return (ATOM)(0xc000 + slot);
}
ATOM W32API FindAtomA(const char *name) {
  ATOM a;
  int integer = atom_integer(name, &a);
  if (integer)
    return integer > 0 ? a : 0;
  a = atom_find(name);
  if (!a)
    SetLastError(2); /* ERROR_FILE_NOT_FOUND, as Windows */
  return a;
}
ATOM W32API DeleteAtom(ATOM a) {
  if (a < 0xc000)
    return 0; /* integer atoms are never stored */
  DWORD i = a - 0xc000u;
  if (i >= atom_count || !atoms[i].refs) {
    SetLastError(6);
    return a;
  }
  atoms[i].refs--;
  return 0;
}
DWORD W32API GetAtomNameA(ATOM a, char *out, int size) {
  char text[256];
  const char *name = text;
  if (!out || size <= 0) {
    SetLastError(87);
    return 0;
  }
  if (a && a < 0xc000) {
    DWORD v = a, n = 0;
    char digits[8];
    do
      digits[n++] = (char)('0' + v % 10);
    while ((v /= 10));
    text[0] = '#';
    for (DWORD i = 0; i < n; i++)
      text[1 + i] = digits[n - 1 - i];
    text[1 + n] = 0;
  } else {
    DWORD i = a - 0xc000u;
    if (!a || i >= atom_count || !atoms[i].refs) {
      SetLastError(6);
      return 0;
    }
    name = atoms[i].name;
  }
  DWORD n = (DWORD)w32_strlen(name);
  if (n >= (DWORD)size)
    n = (DWORD)size - 1;
  w32_copy(out, name, n);
  out[n] = 0;
  return n;
}
static int atom_narrow(const WCHAR *w, char *out, ATOM *integer) {
  if ((uintptr_t)w <= 0xffff) {
    *integer = (ATOM)(uintptr_t)w;
    return 2;
  }
  return k32_narrow(w, out, 256, 87) ? 1 : 0;
}
ATOM W32API AddAtomW(const WCHAR *name) {
  char a[256];
  ATOM v;
  int r = atom_narrow(name, a, &v);
  return r == 2 ? AddAtomA((const char *)(uintptr_t)v) : r ? AddAtomA(a) : 0;
}
ATOM W32API FindAtomW(const WCHAR *name) {
  char a[256];
  ATOM v;
  int r = atom_narrow(name, a, &v);
  return r == 2 ? FindAtomA((const char *)(uintptr_t)v) : r ? FindAtomA(a) : 0;
}
DWORD W32API GetAtomNameW(ATOM atom, WCHAR *out, int size) {
  char a[256];
  if (!out || size <= 0) {
    SetLastError(87);
    return 0;
  }
  DWORD n = GetAtomNameA(atom, a, sizeof(a));
  if (!n)
    return 0;
  if ((int)n >= size)
    n = (DWORD)size - 1;
  MultiByteToWideChar(1252, 0, a, (int)n, out, size);
  out[n] = 0;
  return n;
}

/* ---- synchronisation and handles ----------------------------------------- */

/* Like OpenSemaphoreA/OpenEventA in core.c (Microsoft Learn "OpenMutexA"). */
static HANDLE open_named(DWORD type, DWORD access, BOOL inherit, const char *name) {
  WCHAR w[261];
  if (!name) {
    SetLastError(87);
    return 0;
  }
  if (!MultiByteToWideChar(1252, 0, name, -1, w, 261))
    return 0;
  struct ciuki_w32_object_args a = {.action = W32_OBJ_OPEN, .type = type, .name = K32_PTR(w),
                                    .flags = !!inherit, .maximum = 1, .access = access};
  a.header = K32_HEADER(W32_OBJECT, a);
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  return (HANDLE)(uintptr_t)a.result;
}
HANDLE W32API OpenMutexA(DWORD access, BOOL inherit, const char *name) {
  return open_named(W32_OBJ_MUTEX, access, inherit, name);
}
HANDLE W32API OpenMutexW(DWORD access, BOOL inherit, const WCHAR *name) {
  char a[262];
  if (!name) {
    SetLastError(87);
    return 0;
  }
  if (!k32_narrow(name, a, sizeof(a), 123))
    return 0;
  return OpenMutexA(access, inherit, a);
}
/* Windows 9x: make a handle valid in every process. CiukiOS has no global
 * handle table; the handle stays valid in its process (Wine
 * dlls/kernel32/process.c ConvertToGlobalHandle duplicates it there too). */
HANDLE W32API ConvertToGlobalHandle(HANDLE h) { return h; }
/* Windows 9x hands a ring-0 VxD handle for a ring-3 event. CiukiOS has no
 * VxDs; like Wine (dlls/kernel32/file.c OpenVxDHandle) return the handle. */
HANDLE W32API OpenVxDHandle(HANDLE h) { return h; }
/* Wine dlls/kernel32/sync.c: critical sections need no conversion to be
 * shared between threads of the process. */
void W32API MakeCriticalSectionGlobal(RTL_CRITICAL_SECTION *cs) { (void)cs; }
/* fx-d3d89 round 4: a used section's owned debug block is released before
 * the new one is made (RtlDeleteCriticalSection frees only ntdll's own). */
void W32API ReinitializeCriticalSection(RTL_CRITICAL_SECTION *cs) {
  if (cs && !cs->LockSemaphore && cs->LockCount == 0 && !cs->DebugInfo)
    RtlInitializeCriticalSection(cs);
  else if (cs && cs->LockCount == 0 && !cs->OwningThread) {
    RtlDeleteCriticalSection(cs);
    RtlInitializeCriticalSection(cs);
  }
}
void W32API UninitializeCriticalSection(RTL_CRITICAL_SECTION *cs) {
  if (cs)
    RtlDeleteCriticalSection(cs);
}

/* Windows 9x Win16Lock and system levels (Wine dlls/krnl386.exe16/syslevel.c):
 * one process-wide SYSLEVEL; CiukiOS runs no 16-bit code in the Win32
 * process, so the lock only serialises its 32-bit callers. */
struct k32_syslevel {
  RTL_CRITICAL_SECTION crst;
  int level;
};
static struct k32_syslevel win16_lock;
static volatile LONG win16_ready;
static struct k32_syslevel *syslevel(struct k32_syslevel *lock) {
  if (!__atomic_load_n(&win16_ready, __ATOMIC_ACQUIRE)) {
    LONG expected = 0;
    if (__atomic_compare_exchange_n(&win16_ready, &expected, 1, 0, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
      RtlInitializeCriticalSection(&win16_lock.crst);
      __atomic_store_n(&win16_ready, 2, __ATOMIC_RELEASE);
    }
    while (__atomic_load_n(&win16_ready, __ATOMIC_ACQUIRE) != 2)
      Sleep(0);
  }
  return lock ? lock : &win16_lock;
}
void W32API GetpWin16Lock(struct k32_syslevel **lock) {
  if (lock)
    *lock = syslevel(0);
}
void W32API _EnterSysLevel(struct k32_syslevel *lock) {
  RtlEnterCriticalSection(&syslevel(lock)->crst);
}
void W32API _LeaveSysLevel(struct k32_syslevel *lock) {
  RtlLeaveCriticalSection(&syslevel(lock)->crst);
}
void W32API _LeaveSysLevel_NoThk(struct k32_syslevel *lock) { _LeaveSysLevel(lock); }
DWORD W32API _ConfirmSysLevel(struct k32_syslevel *lock) {
  struct k32_syslevel *l = syslevel(lock);
  return l->crst.OwningThread == GetCurrentThreadId() ? (DWORD)l->crst.RecursionCount : 0;
}
void W32API _CheckNotSysLevel(struct k32_syslevel *lock) { (void)syslevel(lock); }
DWORD W32API _ConfirmWin16Lock(void) { return _ConfirmSysLevel(0); }
void W32API ReleaseThunkLock(DWORD *count) {
  DWORD n = _ConfirmWin16Lock();
  if (count)
    *count = n;
  for (DWORD i = 0; i < n; i++)
    _LeaveSysLevel(0);
}
void W32API RestoreThunkLock(DWORD count) {
  for (DWORD i = 0; i < count; i++)
    _EnterSysLevel(0);
}

/* ---- processes and memory ------------------------------------------------ */

/* Windows 9x RegisterServiceProcess hides a process from the task list
 * (Wine dlls/kernel32/process.c returns TRUE); nothing else changes. */
DWORD W32API RegisterServiceProcess(DWORD pid, DWORD type) {
  (void)pid;
  (void)type;
  return 1;
}
/* Windows 9x process database flags (Wine returns 0 for a process whose
 * database it cannot read; a CiukiOS process has none of the 16-bit bits). */
DWORD W32API GetProcessFlags(DWORD pid) {
  (void)pid;
  return 0;
}
/* The number of heaps of the process, the default heap first. fx-q3cpu
 * round 3: ntdll's RtlGetProcessHeaps, as Windows NT and Wine 10.0
 * (kernel32.spec 801 and kernelbase.spec 658 import it): every heap
 * RtlCreateHeap made, none stored when `count` is too small (Microsoft
 * Learn, GetProcessHeaps). */
DWORD W32API GetProcessHeaps(DWORD count, HANDLE *heaps) {
  return RtlGetProcessHeaps(count, heaps);
}
static DWORD shutdown_level = 0x280, shutdown_flags;
BOOL W32API GetProcessShutdownParameters(DWORD *level, DWORD *flags) {
  if (!level || !flags) {
    SetLastError(87);
    return 0;
  }
  *level = shutdown_level;
  *flags = shutdown_flags;
  return 1;
}
BOOL W32API SetProcessShutdownParameters(DWORD level, DWORD flags) {
  shutdown_level = level;
  shutdown_flags = flags;
  return 1;
}
/* Windows 98 introduced SetThreadExecutionState; it returns the previous
 * state (Microsoft Learn). CiukiOS has no idle sleep to suspend. */
static DWORD execution_state = 0x80000000u; /* ES_CONTINUOUS */
DWORD W32API SetThreadExecutionState(DWORD state) {
  DWORD old = execution_state;
  if (state & 0x80000000u)
    execution_state = state;
  return old;
}
BOOL W32API IsSystemResumeAutomatic(void) { return 0; }
/* The scheduler clock: 10 ms ticks, no adjustment (Wine kernelbase returns
 * the tick as both values with adjustment disabled). */
BOOL W32API GetSystemTimeAdjustment(DWORD *adjustment, DWORD *increment, BOOL *disabled) {
  if (!adjustment || !increment || !disabled) {
    SetLastError(87);
    return 0;
  }
  *adjustment = *increment = 100000;
  *disabled = 1;
  return 1;
}
/* Wine dlls/kernel32/locale.c GetDaylightFlag: daylight time applies. */
BOOL W32API GetDaylightFlag(void) { return 1; }
/* Profile user mapping is an NT terminal-server concept; Wine returns TRUE. */
BOOL W32API OpenProfileUserMapping(void) { return 1; }
BOOL W32API CloseProfileUserMapping(void) { return 1; }

/* Only the calling process's own memory is reachable (GetCurrentProcess
 * pseudo-handle); any other process fails as Windows 98 does for an API it
 * cannot serve (ERROR_CALL_NOT_IMPLEMENTED). */
static int own_process(HANDLE h) {
  if (h == GetCurrentProcess())
    return 1;
  SetLastError(120);
  return 0;
}
DWORD W32API VirtualQueryEx(HANDLE h, const void *p, struct ciuki_w32_memory_info *out,
                            DWORD size) {
  return own_process(h) ? VirtualQuery(p, out, size) : 0;
}
BOOL W32API VirtualProtectEx(HANDLE h, void *p, DWORD n, DWORD prot, DWORD *old) {
  return own_process(h) ? VirtualProtect(p, n, prot, old) : 0;
}

/* ---- files and profiles --------------------------------------------------- */

/* The template directory only supplies NTFS attributes and streams on NT;
 * on Windows 98 CreateDirectoryEx creates the directory (Microsoft Learn). */
BOOL W32API CreateDirectoryExA(const char *templ, const char *path, SECURITY_ATTRIBUTES *sa) {
  (void)templ;
  return CreateDirectoryA(path, sa);
}
BOOL W32API CreateDirectoryExW(const WCHAR *templ, const WCHAR *path, SECURITY_ATTRIBUTES *sa) {
  (void)templ;
  return CreateDirectoryW(path, sa);
}
/* Microsoft Learn "DosFileHandleToWin32Handle" (Windows 9x): the DOS
 * standard handles map to the console handles; a CiukiOS HFILE already is
 * its Win32 handle. */
HANDLE W32API DosFileHandleToWin32Handle(DWORD handle) {
  if (handle <= 2)
    return GetStdHandle((DWORD)-10 - handle);
  return (HANDLE)(uintptr_t)handle;
}
DWORD W32API Win32HandleToDosFileHandle(HANDLE h) {
  if (h == K32_INVALID || !h) {
    SetLastError(6);
    return (DWORD)-1;
  }
  return (DWORD)(uintptr_t)h;
}

#define K32_WIDE(arg, name)                                                     \
  char name##_buffer[262], *name = 0;                                          \
  if (arg && !k32_narrow(arg, name = name##_buffer, sizeof(name##_buffer), 123))
DWORD W32API GetProfileIntW(const WCHAR *section, const WCHAR *key, int value) {
  K32_WIDE(section, s) return (DWORD)value;
  K32_WIDE(key, k) return (DWORD)value;
  return GetProfileIntA(s, k, value);
}
BOOL W32API WriteProfileStringW(const WCHAR *section, const WCHAR *key, const WCHAR *value) {
  K32_WIDE(section, s) return 0;
  K32_WIDE(key, k) return 0;
  K32_WIDE(value, v) return 0;
  return WriteProfileStringA(s, k, v);
}
/* Double-NUL-terminated key=value lists in both directions. */
static DWORD widen_list(const char *a, DWORD n, WCHAR *out, DWORD cap) {
  if (!cap)
    return 0;
  DWORD count = n < cap ? n : cap;
  for (DWORD i = 0; i < count; i++)
    MultiByteToWideChar(1252, 0, a + i, 1, out + i, 1);
  if (n >= cap && cap >= 2) {
    out[cap - 2] = 0;
    out[cap - 1] = 0;
  }
  return n;
}
static char *narrow_list(const WCHAR *w) {
  DWORD n = 0;
  if (!w)
    return 0;
  while (w[n] || w[n + 1])
    n++;
  n += 2;
  char *a = HeapAlloc(GetProcessHeap(), 0, n);
  if (!a) {
    SetLastError(8);
    return 0;
  }
  BOOL lossy = 0;
  if (!WideCharToMultiByte(1252, 0, w, (int)n, a, (int)n, 0, &lossy) || lossy) {
    HeapFree(GetProcessHeap(), 0, a);
    SetLastError(1113);
    return 0;
  }
  return a;
}
static DWORD section_w(const WCHAR *section, WCHAR *out, DWORD n, const WCHAR *file, int names) {
  K32_WIDE(section, s) return 0;
  K32_WIDE(file, f) return 0;
  if (!out || !n) {
    SetLastError(87);
    return 0;
  }
  char *a = HeapAlloc(GetProcessHeap(), 0, n);
  if (!a) {
    SetLastError(8);
    return 0;
  }
  DWORD got = names ? GetPrivateProfileSectionNamesA(a, n, f)
                    : file ? GetPrivateProfileSectionA(s, a, n, f) : GetProfileSectionA(s, a, n);
  widen_list(a, got + 2 <= n ? got + 2 : n, out, n);
  HeapFree(GetProcessHeap(), 0, a);
  return got;
}
DWORD W32API GetProfileSectionW(const WCHAR *section, WCHAR *out, DWORD n) {
  return section_w(section, out, n, 0, 0);
}
DWORD W32API GetPrivateProfileSectionW(const WCHAR *section, WCHAR *out, DWORD n,
                                       const WCHAR *file) {
  return section_w(section, out, n, file, 0);
}
DWORD W32API GetPrivateProfileSectionNamesW(WCHAR *out, DWORD n, const WCHAR *file) {
  return section_w(0, out, n, file, 1);
}
static BOOL write_section_w(const WCHAR *section, const WCHAR *values, const WCHAR *file) {
  K32_WIDE(section, s) return 0;
  K32_WIDE(file, f) return 0;
  char *v = 0;
  if (values && !(v = narrow_list(values)))
    return 0;
  BOOL ok = f ? WritePrivateProfileSectionA(s, v, f) : WriteProfileSectionA(s, v);
  if (v)
    HeapFree(GetProcessHeap(), 0, v);
  return ok;
}
BOOL W32API WriteProfileSectionW(const WCHAR *section, const WCHAR *values) {
  return write_section_w(section, values, 0);
}
BOOL W32API WritePrivateProfileSectionW(const WCHAR *section, const WCHAR *values,
                                        const WCHAR *file) {
  return write_section_w(section, values, file);
}

/* ---- communications ------------------------------------------------------- */

/* COMMPROP for the CiukiOS 16550 ports (Microsoft Learn "COMMPROP"):
 * RS-232 provider, 75-115200 baud, 5-8 data bits, 1 or 2 stop bits, parity
 * none/odd/even/mark/space; DTR/RTS without handshaking or XON/XOFF, as
 * SetCommState accepts (comm.c). The handle is validated by a line query. */
BOOL W32API GetCommProperties(HANDLE h, void *prop) {
  uint8_t dcb[28] = {28};
  if (!prop) {
    SetLastError(87);
    return 0;
  }
  w32_put32(dcb, 28);
  if (!GetCommState(h, dcb))
    return 0;
  uint8_t *p = prop;
  w32_fill(p, 0, 64);
  w32_put16(p, 64);               /* wPacketLength */
  w32_put16(p + 2, 2);            /* wPacketVersion */
  w32_put32(p + 4, 1);            /* dwServiceMask SP_SERIALCOMM */
  w32_put32(p + 20, 0x00020000u); /* dwMaxBaud BAUD_115200 */
  w32_put32(p + 24, 1);           /* dwProvSubType PST_RS232 */
  w32_put32(p + 28, 0x48u);       /* PCF_PARITY_CHECK|PCF_TOTALTIMEOUTS */
  w32_put32(p + 32, 0x2fu);       /* SP_PARITY|SP_BAUD|SP_DATABITS|SP_STOPBITS|SP_PARITY_CHECK */
  w32_put32(p + 36, 0x1006ffffu); /* BAUD_075..BAUD_56K|BAUD_115200|BAUD_57600|BAUD_USER */
  w32_put16(p + 40, 0x0f);        /* DATABITS_5..DATABITS_8 */
  w32_put16(p + 42, 0x1f05u);     /* STOPBITS_10|STOPBITS_20|PARITY_NONE..PARITY_SPACE */
  return 1;
}

/* ---- Windows 9x KERNEL32 ordinal-only helpers ----------------------------- */
/* K32Rtl* large-integer arithmetic (ordinals 72-85; Wine forwards them to
 * the NTDLL functions of the same name, ntdll/large_int.c). */
typedef long long k32_i64;
typedef unsigned long long k32_u64;
k32_i64 W32API K32RtlLargeIntegerAdd(k32_i64 a, k32_i64 b) { return (k32_i64)((k32_u64)a + (k32_u64)b); }
k32_i64 W32API K32RtlLargeIntegerSubtract(k32_i64 a, k32_i64 b) { return (k32_i64)((k32_u64)a - (k32_u64)b); }
k32_i64 W32API K32RtlLargeIntegerNegate(k32_i64 a) { return (k32_i64)(0 - (k32_u64)a); }
k32_i64 W32API K32RtlEnlargedIntegerMultiply(LONG a, LONG b) { return (k32_i64)a * b; }
k32_u64 W32API K32RtlEnlargedUnsignedMultiply(DWORD a, DWORD b) { return (k32_u64)a * b; }
k32_i64 W32API K32RtlExtendedIntegerMultiply(k32_i64 a, LONG b) { return (k32_i64)((k32_u64)a * (k32_u64)(k32_i64)b); }
k32_i64 W32API K32RtlConvertLongToLargeInteger(LONG a) { return a; }
k32_u64 W32API K32RtlConvertUlongToLargeInteger(DWORD a) { return a; }
k32_i64 W32API K32RtlLargeIntegerShiftLeft(k32_i64 a, LONG n) {
  return n < 0 || n > 63 ? 0 : (k32_i64)((k32_u64)a << n);
}
k32_i64 W32API K32RtlLargeIntegerShiftRight(k32_i64 a, LONG n) {
  return n < 0 || n > 63 ? 0 : (k32_i64)((k32_u64)a >> n);
}
k32_i64 W32API K32RtlLargeIntegerArithmeticShift(k32_i64 a, LONG n) {
  if (n < 0 || n > 63)
    return a < 0 ? -1 : 0;
  return a < 0 ? (k32_i64)~(~(k32_u64)a >> n) : (k32_i64)((k32_u64)a >> n);
}
/* 64-bit division without the compiler's 64-bit helpers: restoring shift. */
static k32_u64 udiv64(k32_u64 n, k32_u64 d, k32_u64 *rem) {
  k32_u64 q = 0, r = 0;
  for (int i = 63; i >= 0; i--) {
    r = (r << 1) | ((n >> i) & 1);
    if (r >= d) {
      r -= d;
      q |= (k32_u64)1 << i;
    }
  }
  if (rem)
    *rem = r;
  return q;
}
DWORD W32API K32RtlEnlargedUnsignedDivide(k32_u64 a, DWORD b, DWORD *remainder) {
  k32_u64 r = 0;
  k32_u64 q = b ? udiv64(a, b, &r) : 0;
  if (remainder)
    *remainder = (DWORD)r;
  return (DWORD)q;
}
k32_i64 W32API K32RtlExtendedLargeIntegerDivide(k32_i64 a, LONG b, LONG *remainder) {
  if (!b) {
    if (remainder)
      *remainder = 0;
    return 0;
  }
  int negative = (a < 0) != (b < 0);
  k32_u64 r = 0, q = udiv64(a < 0 ? 0 - (k32_u64)a : (k32_u64)a,
                            b < 0 ? 0 - (k32_u64)(k32_i64)b : (k32_u64)b, &r);
  if (remainder)
    *remainder = a < 0 ? -(LONG)r : (LONG)r;
  return negative ? (k32_i64)(0 - q) : (k32_i64)q;
}
/* (a * m) >> (64 + shift), sign of a (ntdll RtlExtendedMagicDivide). */
k32_i64 W32API K32RtlExtendedMagicDivide(k32_i64 a, k32_i64 m, LONG shift) {
  int negative = a < 0;
  k32_u64 x = negative ? 0 - (k32_u64)a : (k32_u64)a, y = (k32_u64)m;
  k32_u64 xl = (DWORD)x, xh = x >> 32, yl = (DWORD)y, yh = y >> 32;
  k32_u64 ll = xl * yl, lh = xl * yh, hl = xh * yl, hh = xh * yh;
  k32_u64 mid = (ll >> 32) + (DWORD)lh + (DWORD)hl;
  k32_u64 high = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
  k32_u64 q = shift >= 0 && shift < 64 ? high >> shift : 0;
  return negative ? (k32_i64)(0 - q) : (k32_i64)q;
}
/* k32CharToOem* and k32OemToChar* (ordinals 10-13): the USER conversions
 * between the ANSI (1252) and OEM code pages, inside KERNEL32. */
static BOOL convert(const char *in, char *out, DWORD n, DWORD from, DWORD to) {
  if (!in || !out) {
    SetLastError(87);
    return 0;
  }
  for (DWORD i = 0; i < n; i++) {
    WCHAR w = 0;
    char c = in[i];
    if ((uint8_t)c >= 0x80 && MultiByteToWideChar(from, 0, &c, 1, &w, 1) == 1) {
      char t = '?';
      BOOL lossy = 0;
      if (WideCharToMultiByte(to, 0, &w, 1, &t, 1, 0, &lossy) == 1)
        c = t;
    }
    out[i] = c;
  }
  return 1;
}
BOOL W32API k32CharToOemBuffA(const char *in, char *out, DWORD n) {
  return convert(in, out, n, 1252, GetOEMCP());
}
BOOL W32API k32OemToCharBuffA(const char *in, char *out, DWORD n) {
  return convert(in, out, n, GetOEMCP(), 1252);
}
BOOL W32API k32CharToOemA(const char *in, char *out) {
  return convert(in, out, in ? (DWORD)w32_strlen(in) + 1 : 0, 1252, GetOEMCP());
}
BOOL W32API k32OemToCharA(const char *in, char *out) {
  return convert(in, out, in ? (DWORD)w32_strlen(in) + 1 : 0, GetOEMCP(), 1252);
}

/* ---- Windows 98 additions found by the CiukiOS export closure -------------- */
/* OpenWaitableTimer opens a named timer of CreateWaitableTimer (core.c);
 * Windows 98 introduced waitable timers (Microsoft Learn). */
HANDLE W32API OpenWaitableTimerA(DWORD access, BOOL inherit, const char *name) {
  return open_named(W32_OBJ_TIMER, access, inherit, name);
}
HANDLE W32API OpenWaitableTimerW(DWORD access, BOOL inherit, const WCHAR *name) {
  char a[262];
  if (!name) {
    SetLastError(87);
    return 0;
  }
  if (!k32_narrow(name, a, sizeof(a), 123))
    return 0;
  return OpenWaitableTimerA(access, inherit, a);
}
/* Atomic add returning the initial value (Microsoft Learn
 * "InterlockedExchangeAdd"; LOCK XADD on i486 and later). */
LONG W32API InterlockedExchangeAdd(volatile LONG *target, LONG value) {
  return __atomic_fetch_add(target, value, __ATOMIC_SEQ_CST);
}
/* Returns the previous spin count; a uniprocessor never spins (Microsoft
 * Learn "SetCriticalSectionSpinCount"). */
DWORD W32API SetCriticalSectionSpinCount(RTL_CRITICAL_SECTION *cs, DWORD count) {
  DWORD old = cs ? cs->SpinCount : 0;
  if (cs)
    cs->SpinCount = count;
  return old;
}

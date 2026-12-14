/* fx-w32exports host model: the Windows 98 KERNEL32/ADVAPI32/WINMM additions
 * (sdk/win32/kernel32/win98.c, advapi32/trustee.c, audio/compat98.c and the
 * MMIO write path of audio/mmio.c) over a minimal host emulation of the
 * KERNEL32 primitives they call. The production sources are compiled
 * unchanged with -DW32_HOST_MODEL.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/kernel32.h>
#include <w32/services.h>
#include "../../../sdk/win32/audio/audio.h"

_Thread_local struct w32_teb *w32_model_teb;

/* ---- host primitives --------------------------------------------------- */
static DWORD last_error;
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
void *w32_copy(void *d, const void *s, uint32_t n) { return memmove(d, s, n); }
void *w32_fill(void *d, uint8_t v, uint32_t n) { return memset(d, v, n); }
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
void w32_put16(void *p, uint16_t v) { memcpy(p, &v, 2); }
void w32_put32(void *p, uint32_t v) { memcpy(p, &v, 4); }
uint32_t w32_u32(const void *p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}
int k32_status(int32_t s) { return s == 0; }
int32_t w32_ciuki_call(void *a, uint32_t n) { (void)a, (void)n; return -1; }
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
/* fx-q3cpu round 3: kernel32 GetProcessHeaps is ntdll's RtlGetProcessHeaps;
 * this model's process has its default heap only (NT semantics: nothing
 * stored when the array is too small). */
ULONG W32API RtlGetProcessHeaps(ULONG count, void **heaps) {
  if (count >= 1 && heaps) heaps[0] = GetProcessHeap();
  return 1;
}
struct block { size_t size; };
void *W32API HeapAlloc(HANDLE h, DWORD flags, DWORD n) {
  (void)h;
  struct block *b = flags & 8 ? calloc(1, sizeof(*b) + n) : malloc(sizeof(*b) + n);
  if (!b)
    return 0;
  b->size = n;
  return b + 1;
}
void *W32API HeapReAlloc(HANDLE h, DWORD flags, void *p, DWORD n) {
  (void)h;
  struct block *b = (struct block *)p - 1;
  size_t old = b->size;
  b = realloc(b, sizeof(*b) + n);
  if (!b)
    return 0;
  if ((flags & 8) && n > old)
    memset((char *)(b + 1) + old, 0, n - old);
  b->size = n;
  return b + 1;
}
BOOL W32API HeapFree(HANDLE h, DWORD f, void *p) {
  (void)h, (void)f;
  if (p)
    free((struct block *)p - 1);
  return 1;
}
int W32API MultiByteToWideChar(DWORD cp, DWORD f, const char *s, int n, WCHAR *w, int cap) {
  (void)cp, (void)f;
  if (n < 0)
    n = (int)strlen(s) + 1;
  if (!cap)
    return n;
  for (int i = 0; i < n && i < cap; i++)
    w[i] = (uint8_t)s[i];
  return n < cap ? n : cap;
}
int W32API WideCharToMultiByte(DWORD cp, DWORD f, const WCHAR *w, int n, char *s, int cap,
                               const char *def, BOOL *lossy) {
  (void)cp, (void)f, (void)def;
  if (n < 0) {
    n = 0;
    while (w[n])
      n++;
    n++;
  }
  if (lossy)
    *lossy = 0;
  if (!cap)
    return n;
  for (int i = 0; i < n && i < cap; i++) {
    if (w[i] > 0xff && lossy)
      *lossy = 1;
    s[i] = (char)w[i];
  }
  return n < cap ? n : cap;
}
int k32_narrow(const WCHAR *w, char *out, DWORD cap, DWORD error) {
  BOOL lossy = 0;
  DWORD n = 0;
  while (w[n])
    n++;
  if (n >= cap) {
    SetLastError(206);
    return 0;
  }
  WideCharToMultiByte(1252, 0, w, (int)n + 1, out, (int)cap, 0, &lossy);
  if (lossy)
    SetLastError(error);
  return !lossy;
}
DWORD k32_wlen(const WCHAR *s) {
  DWORD n = 0;
  while (s && s[n])
    n++;
  return n;
}
HANDLE W32API GetCurrentProcess(void) { return K32_INVALID; }
DWORD W32API GetCurrentThreadId(void) { return 7; }
DWORD W32API GetOEMCP(void) { return 437; }
void W32API Sleep(DWORD ms) { (void)ms; }
void W32API OutputDebugStringA(const char *s) { (void)s; }
HANDLE W32API GetModuleHandleA(const char *n) { (void)n; return 0; }
HANDLE W32API LoadLibraryA(const char *n) { (void)n; return 0; }
void *W32API GetProcAddress(HANDLE h, const char *n) { (void)h, (void)n; return 0; }
void W32API ExitProcess(DWORD code) {
  printf("exit %u\n", code);
  exit(0);
}
HANDLE W32API GetStdHandle(DWORD n) { return (HANDLE)(uintptr_t)(0x100 + (DWORD)-10 - n); }
BOOL W32API CreateDirectoryA(const char *p, SECURITY_ATTRIBUTES *s) { (void)s; return p && *p; }
BOOL W32API CreateDirectoryW(const WCHAR *p, SECURITY_ATTRIBUTES *s) { (void)s; return p && *p; }
DWORD W32API VirtualQuery(const void *p, struct ciuki_w32_memory_info *o, DWORD n) {
  (void)p, (void)o;
  return n;
}
BOOL W32API VirtualProtect(void *p, DWORD n, DWORD prot, DWORD *old) {
  (void)p, (void)n;
  *old = prot;
  return 1;
}
static char profile_section[64];
DWORD W32API GetProfileIntA(const char *s, const char *k, int d) { (void)s, (void)k; return (DWORD)d + 1; }
BOOL W32API WriteProfileStringA(const char *s, const char *k, const char *v) {
  return s && k && v && !strcmp(v, "value");
}
DWORD W32API GetProfileSectionA(const char *s, char *out, DWORD n) {
  (void)s;
  memcpy(out, "a=1\0b=2\0", n < 9 ? n : 9);
  return 8;
}
DWORD W32API GetPrivateProfileSectionA(const char *s, char *out, DWORD n, const char *f) {
  (void)f;
  return GetProfileSectionA(s, out, n);
}
DWORD W32API GetPrivateProfileSectionNamesA(char *out, DWORD n, const char *f) {
  (void)f;
  memcpy(out, "one\0two\0", n < 9 ? n : 9);
  return 8;
}
BOOL W32API WriteProfileSectionA(const char *s, const char *v) {
  (void)s;
  memcpy(profile_section, v, 8);
  return 1;
}
BOOL W32API WritePrivateProfileSectionA(const char *s, const char *v, const char *f) {
  (void)f;
  return WriteProfileSectionA(s, v);
}
NTSTATUS W32API RtlInitializeCriticalSection(RTL_CRITICAL_SECTION *c) {
  memset(c, 0, sizeof(*c));
  c->LockCount = -1;
  return 0;
}
NTSTATUS W32API RtlDeleteCriticalSection(RTL_CRITICAL_SECTION *c) {
  memset(c, 0, sizeof(*c));
  return 0;
}
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *c) {
  c->OwningThread = 7;
  c->RecursionCount++;
  return 0;
}
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *c) {
  if (!--c->RecursionCount)
    c->OwningThread = 0;
  return 0;
}
BOOL W32API GetCommState(HANDLE h, void *dcb) {
  (void)dcb;
  if (h != (HANDLE)0x55) {
    SetLastError(6);
    return 0;
  }
  return 1;
}
/* files for the MMIO write path */
void *wa_alloc(uint32_t n) { return calloc(1, n); }
void wa_free(void *p) { free(p); }
/* Host files through stdio (the CiukiOS ABI header owns the O_* names). */
HANDLE wa_file_open_mode(const void *name, int wide, uint32_t access, uint32_t disposition) {
  (void)wide;
  FILE *f = fopen(name, disposition == 2 ? "w+b" : (access & 0x40000000u) ? "r+b" : "rb");
  return f ? (HANDLE)f : K32_INVALID;
}
HANDLE wa_file_open(const void *name, int wide) { return wa_file_open_mode(name, wide, 0x80000000u, 3); }
DWORD W32API SetFilePointer(HANDLE h, LONG off, LONG *high, DWORD how) {
  (void)high;
  if (fseek((FILE *)h, off, how == 0 ? SEEK_SET : how == 1 ? SEEK_CUR : SEEK_END))
    return ~0u;
  return (DWORD)ftell((FILE *)h);
}
BOOL W32API ReadFile(HANDLE h, void *p, DWORD n, DWORD *done, OVERLAPPED *o) {
  (void)o;
  *done = (DWORD)fread(p, 1, n, (FILE *)h);
  return !ferror((FILE *)h);
}
BOOL W32API WriteFile(HANDLE h, const void *p, DWORD n, DWORD *done, OVERLAPPED *o) {
  (void)o;
  *done = (DWORD)fwrite(p, 1, n, (FILE *)h);
  fflush((FILE *)h);
  return *done == n;
}
DWORD W32API GetFileSize(HANDLE h, DWORD *high) {
  if (high)
    *high = 0;
  long at = ftell((FILE *)h);
  fseek((FILE *)h, 0, SEEK_END);
  long end = ftell((FILE *)h);
  fseek((FILE *)h, at, SEEK_SET);
  return (DWORD)end;
}
BOOL W32API CloseHandle(HANDLE h) { return fclose((FILE *)h) == 0; }
/* fx-gap61 w32r4: mmioRename's DOS procedure (covered by the media suite). */
BOOL W32API MoveFileA(const char *from, const char *to) { return rename(from, to) == 0; }

/* ---- functions under test --------------------------------------------- */
typedef uint16_t ATOM;
ATOM W32API AddAtomA(const char *);
ATOM W32API FindAtomA(const char *);
ATOM W32API DeleteAtom(ATOM);
DWORD W32API GetAtomNameA(ATOM, char *, int);
ATOM W32API AddAtomW(const WCHAR *);
DWORD W32API GetAtomNameW(ATOM, WCHAR *, int);
BOOL W32API FlushInstructionCache(HANDLE, const void *, DWORD);
BOOL W32API IsDebuggerPresent(void);
BOOL W32API AreFileApisANSI(void);
void W32API SetFileApisToOEM(void);
void W32API SetFileApisToANSI(void);
DWORD W32API GetConsoleCP(void);
HANDLE W32API ConvertToGlobalHandle(HANDLE);
HANDLE W32API OpenVxDHandle(HANDLE);
DWORD W32API GetProcessHeaps(DWORD, HANDLE *);
DWORD W32API SetThreadExecutionState(DWORD);
DWORD W32API VirtualQueryEx(HANDLE, const void *, struct ciuki_w32_memory_info *, DWORD);
BOOL W32API GetCommProperties(HANDLE, void *);
DWORD W32API GetProfileIntW(const WCHAR *, const WCHAR *, int);
DWORD W32API GetProfileSectionW(const WCHAR *, WCHAR *, DWORD);
BOOL W32API WriteProfileSectionW(const WCHAR *, const WCHAR *);
HANDLE W32API DosFileHandleToWin32Handle(DWORD);
DWORD W32API Win32HandleToDosFileHandle(HANDLE);
void W32API GetpWin16Lock(void **);
void W32API _EnterSysLevel(void *);
void W32API _LeaveSysLevel(void *);
DWORD W32API _ConfirmWin16Lock(void);
void W32API ReleaseThunkLock(DWORD *);
void W32API RestoreThunkLock(DWORD);
LONG W32API InterlockedExchangeAdd(volatile LONG *, LONG);
DWORD W32API SetCriticalSectionSpinCount(RTL_CRITICAL_SECTION *, DWORD);
long long W32API K32RtlLargeIntegerAdd(long long, long long);
long long W32API K32RtlExtendedLargeIntegerDivide(long long, LONG, LONG *);
DWORD W32API K32RtlEnlargedUnsignedDivide(unsigned long long, DWORD, DWORD *);
long long W32API K32RtlExtendedMagicDivide(long long, long long, LONG);
long long W32API K32RtlLargeIntegerArithmeticShift(long long, LONG);
BOOL W32API k32CharToOemA(const char *, char *);
void W32API FatalExit(int);
/* advapi32/trustee.c */
struct trustee {
  struct trustee *multiple;
  uint32_t operation, form, type;
  void *name;
};
struct explicit_access {
  uint32_t permissions, mode, inheritance;
  struct trustee trustee;
};
void W32API BuildExplicitAccessWithNameA(struct explicit_access *, char *, uint32_t, uint32_t, uint32_t);
void W32API BuildTrusteeWithSidA(struct trustee *, void *);
void W32API BuildImpersonateTrusteeA(struct trustee *, struct trustee *);
char *W32API GetTrusteeNameA(struct trustee *);
uint32_t W32API GetMultipleTrusteeOperationA(struct trustee *);
struct generic_mapping {
  uint32_t read, write, execute, all;
};
void W32API MapGenericMask(uint32_t *, const struct generic_mapping *);
/* audio/compat98.c and mmio.c */
uint32_t W32API auxGetDevCapsA(uintptr_t, void *, uint32_t);
uint32_t W32API mixerGetDevCapsA(uintptr_t, void *, uint32_t);
uint32_t W32API mixerGetDevCapsW(uintptr_t, void *, uint32_t);
uint32_t W32API waveOutGetErrorTextA(uint32_t, char *, uint32_t);
uint32_t W32API waveOutGetErrorTextW(uint32_t, WCHAR *, uint32_t);
uint32_t W32API joyConfigChanged(uint32_t);
uint32_t W32API mmsystemGetVersion(void);
struct chunk {
  uint32_t id, size, type, offset, flags;
};
uintptr_t W32API mmioOpenA(char *, void *, uint32_t);
int32_t W32API mmioWrite(uintptr_t, const char *, int32_t);
int32_t W32API mmioRead(uintptr_t, char *, int32_t);
uint32_t W32API mmioCreateChunk(uintptr_t, struct chunk *, uint32_t);
uint32_t W32API mmioAscend(uintptr_t, struct chunk *, uint32_t);
uint32_t W32API mmioDescend(uintptr_t, struct chunk *, const struct chunk *, uint32_t);
uint32_t W32API mmioClose(uintptr_t, uint32_t);
int32_t W32API mmioSeek(uintptr_t, int32_t, int32_t);

#define CHECK(x)                                                                \
  do {                                                                          \
    if (!(x)) {                                                                 \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x);                       \
      return 1;                                                                 \
    }                                                                           \
  } while (0)

static int atoms(void) {
  ATOM a = AddAtomA("CiukiAtom"), b = AddAtomA("ciukiatom");
  CHECK(a >= 0xc000 && a == b);
  CHECK(FindAtomA("CIUKIATOM") == a);
  char name[32];
  CHECK(GetAtomNameA(a, name, sizeof(name)) == 9 && !strcmp(name, "CiukiAtom"));
  CHECK(GetAtomNameA(a, name, 4) == 3 && !strcmp(name, "Ciu"));
  CHECK(AddAtomA("#1234") == 1234 && FindAtomA((const char *)(uintptr_t)77) == 77);
  CHECK(GetAtomNameA(1234, name, sizeof(name)) == 5 && !strcmp(name, "#1234"));
  CHECK(!AddAtomA("#49152") && GetLastError() == 87);
  CHECK(DeleteAtom(a) == 0 && FindAtomA("CiukiAtom") == a); /* two references */
  CHECK(DeleteAtom(a) == 0 && FindAtomA("CiukiAtom") == 0 && GetLastError() == 2);
  for (int i = 0; i < 100; i++) {
    char n[16];
    snprintf(n, sizeof(n), "atom%d", i);
    CHECK(AddAtomA(n) >= 0xc000);
  }
  CHECK(FindAtomA("atom99") >= 0xc000 && FindAtomA("atom0") >= 0xc000);
  const WCHAR wide[] = {'W', 'i', 'd', 'e', 0};
  WCHAR back[8];
  ATOM w = AddAtomW(wide);
  CHECK(w >= 0xc000 && GetAtomNameW(w, back, 8) == 4 && back[0] == 'W' && back[4] == 0);
  return 0;
}

static int kernel_trivial(void) {
  CHECK(FlushInstructionCache(GetCurrentProcess(), (void *)atoms, 64) == 1);
  CHECK(IsDebuggerPresent() == 0);
  struct w32_peb own_peb={0},*old_peb=NtCurrentTeb()->ProcessEnvironmentBlock;
  NtCurrentTeb()->ProcessEnvironmentBlock=&own_peb;
  own_peb.BeingDebugged=1;CHECK(IsDebuggerPresent()==1);
  own_peb.BeingDebugged=0;CHECK(IsDebuggerPresent()==0);
  NtCurrentTeb()->ProcessEnvironmentBlock=old_peb;
  CHECK(AreFileApisANSI());
  SetFileApisToOEM();
  CHECK(!AreFileApisANSI());
  SetFileApisToANSI();
  CHECK(AreFileApisANSI() && GetConsoleCP() == 437);
  CHECK(ConvertToGlobalHandle((HANDLE)0x44) == (HANDLE)0x44 && OpenVxDHandle((HANDLE)0x48) == (HANDLE)0x48);
  HANDLE heaps[2] = {0, 0};
  CHECK(GetProcessHeaps(2, heaps) == 1 && heaps[0] == GetProcessHeap());
  heaps[0] = 0;
  CHECK(GetProcessHeaps(0, heaps) == 1 && !heaps[0]);
  CHECK(SetThreadExecutionState(0x80000001u) == 0x80000000u && SetThreadExecutionState(1) == 0x80000001u);
  struct ciuki_w32_memory_info info = {0};
  CHECK(VirtualQueryEx(GetCurrentProcess(), &info, &info, sizeof(info)) == sizeof(info));
  CHECK(VirtualQueryEx((HANDLE)0x30, &info, &info, sizeof(info)) == 0 && GetLastError() == 120);
  CHECK(DosFileHandleToWin32Handle(1) == GetStdHandle((DWORD)-11));
  CHECK(Win32HandleToDosFileHandle(K32_INVALID) == (DWORD)-1);
  volatile LONG v = 5;
  CHECK(InterlockedExchangeAdd(&v, 3) == 5 && v == 8);
  RTL_CRITICAL_SECTION cs = {0};
  cs.SpinCount = 4;
  CHECK(SetCriticalSectionSpinCount(&cs, 9) == 4 && cs.SpinCount == 9);
  char oem[4];
  CHECK(k32CharToOemA("abc", oem) && !strcmp(oem, "abc"));
  const WCHAR sec[] = {'s', 0}, key[] = {'k', 0};
  CHECK(GetProfileIntW(sec, key, 4) == 5);
  WCHAR list[16];
  CHECK(GetProfileSectionW(sec, list, 16) == 8 && list[0] == 'a' && list[3] == 0 && list[8] == 0);
  const WCHAR values[] = {'x', '=', '1', 0, 'y', '=', '2', 0, 0};
  CHECK(WriteProfileSectionW(sec, values) && !memcmp(profile_section, "x=1\0y=2\0", 8));
  /* Win16Lock: recursion is counted, released and restored by the thunk lock. */
  void *lock = 0;
  GetpWin16Lock(&lock);
  CHECK(lock);
  _EnterSysLevel(lock);
  _EnterSysLevel(0);
  CHECK(_ConfirmWin16Lock() == 2);
  DWORD count = 0;
  ReleaseThunkLock(&count);
  CHECK(count == 2 && _ConfirmWin16Lock() == 0);
  RestoreThunkLock(count);
  CHECK(_ConfirmWin16Lock() == 2);
  _LeaveSysLevel(lock);
  _LeaveSysLevel(lock);
  CHECK(_ConfirmWin16Lock() == 0);
  return 0;
}

static int large_integers(void) {
  CHECK(K32RtlLargeIntegerAdd(0x100000000ll, -1) == 0xffffffffll);
  LONG rem = 0;
  CHECK(K32RtlExtendedLargeIntegerDivide(-1000000000007ll, 1000, &rem) == -1000000000ll && rem == -7);
  DWORD urem = 0;
  CHECK(K32RtlEnlargedUnsignedDivide(0x500000003ull, 0x10, &urem) == 0x50000000u && urem == 3);
  /* magic division: 10^12 / 10^4 with the rounded-up reciprocal 2^64/10^4 */
  CHECK(K32RtlExtendedMagicDivide(1000000000000ll, 1844674407370956ll, 0) == 100000000ll &&
        K32RtlExtendedMagicDivide(-1000000000000ll, 1844674407370956ll, 2) == -25000000ll);
  CHECK(K32RtlLargeIntegerArithmeticShift(-16, 2) == -4);
  return 0;
}

static int comm_properties(void) {
  uint8_t prop[64];
  CHECK(!GetCommProperties((HANDLE)0x56, prop) && GetLastError() == 6);
  CHECK(GetCommProperties((HANDLE)0x55, prop));
  uint32_t v;
  memcpy(&v, prop + 4, 4);
  CHECK(prop[0] == 64 && v == 1); /* wPacketLength, SP_SERIALCOMM */
  memcpy(&v, prop + 24, 4);
  CHECK(v == 1); /* PST_RS232 */
  memcpy(&v, prop + 20, 4);
  CHECK(v == 0x20000); /* BAUD_115200 */
  return 0;
}

static int trustees(void) {
  struct explicit_access e;
  memset(&e, 0xcc, sizeof(e));
  char name[] = "CiukiUser";
  BuildExplicitAccessWithNameA(&e, name, 0x80000000u, 1, 3);
  CHECK(e.permissions == 0x80000000u && e.mode == 1 && e.inheritance == 3);
  CHECK(!e.trustee.multiple && e.trustee.operation == 0 && e.trustee.form == 1 && e.trustee.type == 0);
  CHECK(GetTrusteeNameA(&e.trustee) == name);
  struct trustee t, other;
  uint8_t sid[12] = {1};
  BuildTrusteeWithSidA(&t, sid);
  BuildTrusteeWithSidA(&other, sid);
  CHECK(t.form == 0 && t.name == sid);
  BuildImpersonateTrusteeA(&t, &other);
  CHECK(t.multiple == &other && GetMultipleTrusteeOperationA(&t) == 1);
  struct generic_mapping map = {0x1, 0x2, 0x4, 0x1f};
  uint32_t mask = 0x80000000u | 0x20000000u | 0x100u;
  MapGenericMask(&mask, &map);
  CHECK(mask == (0x1u | 0x4u | 0x100u));
  return 0;
}

static int winmm(void) {
  uint8_t caps[80];
  CHECK(auxGetDevCapsA(0, caps, 48) == 2 && auxGetDevCapsA(0, 0, 48) == 11);
  CHECK(mixerGetDevCapsA(1, caps, 48) == 2);
  memset(caps, 0xcc, sizeof(caps));
  CHECK(mixerGetDevCapsA(0, caps, 48) == 0 && !strcmp((char *)caps + 8, "CiukiOS Mixer"));
  uint32_t destinations;
  memcpy(&destinations, caps + 44, 4);
  CHECK(destinations == 1);
  CHECK(mixerGetDevCapsW(0, caps, 80) == 0 && caps[8] == 'C' && caps[9] == 0);
  char text[16];
  CHECK(waveOutGetErrorTextA(32, text, sizeof(text)) == 0 && !strcmp(text, "The specified f"));
  CHECK(waveOutGetErrorTextA(64, text, sizeof(text)) == 9);
  WCHAR wtext[8];
  CHECK(waveOutGetErrorTextW(33, wtext, 8) == 0 && wtext[0] == 'C' && wtext[7] == 0);
  CHECK(joyConfigChanged(0) == 0 && joyConfigChanged(1) == 165 && mmsystemGetVersion() == 0x030a);
  return 0;
}

static int mmio_write(void) {
  char path[] = "/tmp/fx-w32exports-mmio-XXXXXX";
  int mkstemp(char *);
  int close(int);
  int unlink(const char *);
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);
  uintptr_t h = mmioOpenA(path, 0, 0x1000u | 1u); /* MMIO_CREATE|MMIO_WRITE */
  CHECK(h);
  struct chunk riff = {0, 0, 0x54534554 /* "TEST" */, 0, 0};
  CHECK(mmioCreateChunk(h, &riff, 0x20) == 0 && riff.id == 0x46464952 && riff.offset == 8);
  CHECK(riff.flags & 0x10000000u);
  struct chunk data = {0x61746164 /* "data" */, 0, 0, 0, 0};
  CHECK(mmioCreateChunk(h, &data, 0) == 0 && data.offset == 20);
  CHECK(mmioWrite(h, "abcde", 5) == 5);
  CHECK(mmioAscend(h, &data, 0) == 0 && data.size == 5 && !(data.flags & 0x10000000u));
  CHECK(mmioAscend(h, &riff, 0) == 0 && riff.size == 4 + 8 + 6);
  CHECK(mmioClose(h, 0) == 0);
  uint8_t bytes[64];
  FILE *in = fopen(path, "rb");
  CHECK(in);
  size_t n = fread(bytes, 1, sizeof(bytes), in);
  fclose(in);
  CHECK(n == 8 + 18);
  uint32_t v;
  memcpy(&v, bytes + 4, 4);
  CHECK(!memcmp(bytes, "RIFF", 4) && v == 18 && !memcmp(bytes + 8, "TESTdata", 8));
  memcpy(&v, bytes + 16, 4);
  CHECK(v == 5 && !memcmp(bytes + 20, "abcde", 5) && bytes[25] == 0);
  /* The written file reads back through the RIFF reader. */
  h = mmioOpenA(path, 0, 0);
  CHECK(h);
  struct chunk find = {0, 0, 0x54534554, 0, 0};
  CHECK(mmioDescend(h, &find, 0, 0x20) == 0);
  struct chunk inner = {0x61746164, 0, 0, 0, 0};
  CHECK(mmioDescend(h, &inner, &find, 0x10) == 0 && inner.size == 5);
  char got[6] = {0};
  CHECK(mmioRead(h, got, 5) == 5 && !strcmp(got, "abcde"));
  CHECK(mmioWrite(h, "x", 1) == -1 && mmioWrite(h, "x", 0) == 0); /* read-only open */
  struct chunk refused = {0, 0, 0x54534554, 0, 0};
  int32_t at = mmioSeek(h, 0, 1);
  CHECK(mmioCreateChunk(h, &refused, 0x20) == 262 && refused.flags == 0x10000000u &&
        refused.offset == (uint32_t)at + 8 && mmioSeek(h, 0, 1) == at);
  CHECK(mmioClose(h, 0) == 0);
  unlink(path);
  return 0;
}

int main(void) {
  static struct w32_teb teb;w32_model_teb=&teb;
  if (atoms() || kernel_trivial() || large_integers() || comm_properties() || trustees() ||
      winmm() || mmio_write())
    return 1;
  printf("PASS fx-w32exports Windows 98 exports\n");
  FatalExit(3);
  return 1;
}

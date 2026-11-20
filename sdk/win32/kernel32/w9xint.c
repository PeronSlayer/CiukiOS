/* Windows 95/98 KERNEL32 internals that were nonreturning W21 stubs
 * (fx-gap61 w32r4, per-function pass; table and sources in
 * docs/validation/fx-gap61-w32r4.md).
 *
 * Each function here is ported from the Wine 10.0 implementation named in
 * its comment (dlls/krnl386.exe16, which Wine's kernel32.spec forwards these
 * ordinals to). Where Wine runs 16-bit code, CiukiOS uses the Win16 flat-thunk
 * provider of thunk.c (w32/win16_thunk.h): a Win32 process without a Win16
 * runtime has no 16-bit side, and the call takes the failure path Wine takes
 * when its 16-bit object does not exist. CiukiOS has no 16-bit global heap
 * in a Win32 process (GlobalAlloc16 already fails with 120), so the 16-bit
 * handle family takes Wine's invalid-handle path.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <w32/win16_thunk.h>
#include <stdarg.h>
typedef uint16_t WORD;

extern HANDLE W32API GetModuleHandleA(const char *);
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE, const char *);
extern BOOL W32API TerminateThread(HANDLE, DWORD);
extern HANDLE W32API GlobalAlloc(DWORD, DWORD);
extern void *W32API GlobalLock(HANDLE);
extern BOOL W32API GlobalUnlock(HANDLE);
extern HANDLE W32API GlobalFree(HANDLE);
extern uint32_t W32API MapLS(void *);
extern void W32API UnMapLS(uint32_t);
const struct ciuki_win16_thunk_provider *k32_win16_provider(void);

#define K32_ERROR_INVALID_PARAMETER 87
#define K32_ERROR_CALL_NOT_IMPLEMENTED 120

/* ---- USER32 helpers KERNEL32 exports for 16-bit thunks -------------------
 * Wine 10.0 krnl386.exe16/thunk.c k32LoadStringA, k32wvsprintfA,
 * k32wsprintfA: the USER32 functions, found at run time (user32_proc_address
 * loads USER32). KERNEL32 does not import USER32; a process where USER32
 * cannot be loaded gets 0 with the loader's error (Wine would fault). */
static void *k32_user32(const char *name) {
  HANDLE user = GetModuleHandleA("user32.dll");
  if (!user)
    user = LoadLibraryA("user32.dll");
  return user ? GetProcAddress(user, name) : 0;
}
int W32API k32LoadStringA(HANDLE instance, DWORD id, char *buffer, int size) {
  static int(W32API *volatile load)(HANDLE, DWORD, char *, int);
  if (!load)
    load = (int(W32API *)(HANDLE, DWORD, char *, int))k32_user32("LoadStringA");
  return load ? load(instance, id, buffer, size) : 0;
}
int W32API k32wvsprintfA(char *buffer, const char *spec, va_list args) {
  static int(W32API *volatile format)(char *, const char *, va_list);
  if (!format)
    format = (int(W32API *)(char *, const char *, va_list))k32_user32("wvsprintfA");
  return format ? format(buffer, spec, args) : 0;
}
int k32wsprintfA(char *buffer, const char *spec, ...) {
  va_list args;
  va_start(args, spec);
  int n = k32wvsprintfA(buffer, spec, args);
  va_end(args);
  return n;
}

/* ---- handles and process ---------------------------------------------------
 * Wine thunk.c HouseCleanLogicallyDeadHandles: nothing to clean. */
void W32API HouseCleanLogicallyDeadHandles(void) {}
/* Wine file.c DisposeLZ32Handle: closes a DOS-table handle (Wine's table
 * starts at 5). A CiukiOS HFILE is its Win32 handle (win98.c
 * DosFileHandleToWin32Handle), so every such value is closed; the standard
 * handles and invalid values are left alone. */
void W32API DisposeLZ32Handle(HANDLE handle) {
  if (!handle || handle == K32_INVALID || (uintptr_t)handle < 5)
    return;
  CloseHandle(handle);
}
/* KERNEL32.100: Wine thunk.c _KERNEL32_100(HANDLE thread, DWORD code, DWORD x)
 * answers TRUE without acting (FIXME); the export is Windows 9x's
 * TerminateThreadEx (Chappell, KERNEL32 ordinal 100). CiukiOS terminates the
 * thread as TerminateThread does; the third argument has no known meaning
 * and is ignored. */
BOOL W32API TerminateThreadEx(HANDLE thread, DWORD code, DWORD unknown) {
  (void)unknown;
  return TerminateThread(thread, code);
}
/* KERNEL32.99 RefreshDaylightInformation: Wine thunk.c _KERNEL32_99 returns 1.
 * CiukiOS derives the daylight state from the time-zone record on every
 * GetLocalTime/GetTimeZoneInformation, so there is nothing to refresh. */
DWORD W32API RefreshDaylightInformation(DWORD unknown) {
  (void)unknown;
  return 1;
}
/* KERNEL32 ordinal 1xx K32_RtlNtStatusToDosError: the NTDLL function of the
 * same name (Windows 98 KERNEL32 carries a private copy; CiukiOS forwards). */
DWORD W32API K32_RtlNtStatusToDosError(DWORD status) { return RtlNtStatusToDosError((NTSTATUS)status); }
/* K32_NtCreateFile: the Windows 98 KERNEL32 copy of NtCreateFile (eleven
 * arguments, wdm.h). CiukiOS has no NT native file API in a Win32 process:
 * STATUS_NOT_IMPLEMENTED is the NTSTATUS an unimplemented native service
 * returns (Wine ntdll answers it for every unsupported information class). */
DWORD W32API K32_NtCreateFile(void *handle, DWORD access, void *attributes, void *io, void *size, DWORD file_attributes,
                              DWORD share, DWORD disposition, DWORD options, void *ea, DWORD ea_length) {
  (void)access; (void)attributes; (void)size; (void)file_attributes; (void)share;
  (void)disposition; (void)options; (void)ea; (void)ea_length;
  if (handle)
    *(HANDLE *)handle = 0;
  if (io) {
    ((DWORD *)io)[0] = 0xc0000002u;
    ((DWORD *)io)[1] = 0;
  }
  return 0xc0000002u;
}
/* Debug-kernel output (Windows 9x _DebugOut, _DebugPrintf, dprintf, all
 * WINAPIV): the retail KERNEL32 of Windows 98 prints nothing, and a WINAPIV
 * function may return without knowing its arguments. Wine lists them as
 * stubs. */
int _DebugOut(DWORD flags, const char *format, ...) {
  (void)flags;
  (void)format;
  return 0;
}
int _DebugPrintf(const char *format, ...) {
  (void)format;
  return 0;
}
int dprintf(const char *format, ...) {
  (void)format;
  return 0;
}

/* ---- 16-bit heap and module handles (Wine krnl386.exe16) --------------------
 * global.c GlobalFree16 returns the handle for an invalid handle; GlobalUnfix16
 * and ne_module.c FreeLibrary16 return nothing. wowthunk.c K32WOWGlobalFree16
 * is GlobalFree16; K32WOWGlobalUnlockFree16 fails (FALSE) when GlobalUnlock16
 * fails, which it does for a handle that does not exist. */
WORD W32API GlobalFree16(WORD handle) {
  if (handle)
    SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
  return handle;
}
void W32API GlobalUnfix16(WORD handle) { (void)handle; }
void W32API FreeLibrary16(WORD handle) { (void)handle; }
WORD W32API K32WOWGlobalFree16(WORD handle) { return GlobalFree16(handle); }
WORD W32API K32WOWGlobalUnlockFree16(DWORD vp) {
  (void)vp;
  SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
  return 0;
}
/* wowthunk.c K32WOWGetVDMPointerUnfix: nothing (selectors never move). */
void W32API K32WOWGetVDMPointerUnfix(DWORD vp) { (void)vp; }
/* wowthunk.c K32WOWYield16/K32WOWDirectedYield16 yield to the Win16
 * scheduler; a Win32 process of CiukiOS runs no Win16 task in its address
 * space, so the yield is of the CPU, as Win32 code yields (Sleep(0)). */
void W32API K32WOWYield16(void) { Sleep(0); }
void W32API K32WOWDirectedYield16(WORD task) {
  (void)task;
  Sleep(0);
}
/* wowthunk.c K32WOWGetDescriptor is GetThreadSelectorEntry, which the
 * CiukiOS KERNEL32 answers FALSE with 120 (no LDT is exposed to Win32). */
BOOL W32API K32WOWGetDescriptor(DWORD segptr, void *entry) {
  (void)segptr;
  (void)entry;
  SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
  return 0;
}
/* ne_module.c MapHModuleLS/MapHModuleSL (KERNEL32): a 16-bit handle (high
 * word zero) maps to itself; a Win32 module has no 16-bit alias in a process
 * without a Win16 runtime: 0. */
WORD W32API MapHModuleLS(HANDLE module) {
  if (!((uintptr_t)module >> 16))
    return (WORD)(uintptr_t)module;
  SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
  return 0;
}
HANDLE W32API MapHModuleSL(WORD module) {
  (void)module;
  SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
  return 0;
}

/* ---- 32->16 calls (Wine wowthunk.c) ----------------------------------------
 * K32WOWCallback16Ex copies the caller-ordered argument block to the 16-bit
 * stack and calls VPFN16; the result is DX:AX. Microsoft Learn
 * "WOWCallback16Ex": at most WCB16_MAX_CBARGS (16) bytes; WCB16_PASCAL 0,
 * WCB16_CDECL 1. Wine's private WCB16_REGS (2) is not a public flag. Without
 * the Win16 provider (no 16-bit side) the call fails with 120. */
BOOL W32API K32WOWCallback16Ex(DWORD target, DWORD flags, DWORD bytes, void *args, DWORD *result) {
  const struct ciuki_win16_thunk_provider *p = k32_win16_provider();
  if ((flags & ~1u) || bytes > 16 || (bytes && !args)) {
    SetLastError(K32_ERROR_INVALID_PARAMETER);
    return 0;
  }
  if (!p || !p->call16) {
    SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
    return 0;
  }
  struct ciuki_win16_call call = {.target = target, .args = K32_PTR(args), .bytes = bytes};
  if (p->call16(&call)) {
    SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
    return 0;
  }
  if (result)
    *result = (call.edx & 0xffffu) << 16 | (call.eax & 0xffffu);
  return 1;
}
DWORD W32API K32WOWCallback16(DWORD target, DWORD param) {
  DWORD result;
  return K32WOWCallback16Ex(target, 0, sizeof(param), &param, &result) ? result : 0;
}
/* thunk.c ThunkInitSL: _loadthunk of the 16-bit thunk buffer; without it
 * Wine returns without linking. */
void W32API ThunkInitSL(void *thunk, const char *buffer, DWORD length, const char *dll16, const char *dll32) {
  (void)thunk;
  (void)buffer;
  (void)length;
  (void)dll16;
  (void)dll32;
}
/* thunk.c AllocSLCallback/FreeSLCallback build a 16-bit entry point: there is
 * no 16-bit side in the process, so no callback can be made (0). */
DWORD W32API AllocSLCallback(void *target, void *parameter) {
  (void)target;
  (void)parameter;
  SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
  return 0;
}
void W32API FreeSLCallback(DWORD callback) { (void)callback; }
/* thunk.c PK16FNF fills the buffer with a placeholder name (FIXME). An empty
 * name is returned: no 16-bit find-next state exists. */
void W32API PK16FNF(char *buffer) {
  if (buffer)
    buffer[0] = 0;
}

/* thunk.c AllocMappedBuffer (EDI = size -> EDI = flat buffer, EAX = 16:16
 * alias; both 0 on failure) and FreeMappedBuffer (EDI = buffer). The block
 * keeps the global handle and the 16:16 alias in front of the buffer. */
uint32_t k32_alloc_mapped(uint32_t size, uint32_t *alias);
uint32_t k32_alloc_mapped(uint32_t size, uint32_t *alias) {
  *alias = 0;
  if (size > 0xfffffff0u)
    return 0;
  HANDLE handle = GlobalAlloc(0, size + 8);
  DWORD *buffer = handle ? GlobalLock(handle) : 0;
  uint32_t ptr = buffer ? MapLS(buffer + 2) : 0;
  if (!ptr) {
    if (buffer)
      GlobalUnlock(handle);
    if (handle)
      GlobalFree(handle);
    return 0;
  }
  buffer[0] = K32_PTR(handle);
  buffer[1] = ptr;
  *alias = ptr;
  return K32_PTR(buffer + 2);
}
void k32_free_mapped(uint32_t flat);
void k32_free_mapped(uint32_t flat) {
  if (!flat)
    return;
  DWORD *buffer = (DWORD *)(uintptr_t)flat - 2;
  UnMapLS(buffer[1]);
  GlobalUnlock((HANDLE)(uintptr_t)buffer[0]);
  GlobalFree((HANDLE)(uintptr_t)buffer[0]);
}

/* thunk.c __regs_CommonUnimpStub: EAX names the function, ECX bits 4-7 the
 * result kind (15: -1, 14: ERROR_CALL_NOT_IMPLEMENTED, 13: ERROR_NOT_SUPPORTED,
 * 1: 1, else 0) and bits 0-3 the DWORD arguments the stub removes. */
uint32_t k32_unimp_result(uint32_t kind);
uint32_t k32_unimp_result(uint32_t kind) {
  switch (kind) {
  case 15: return 0xffffffffu;
  case 14: return 120;
  case 13: return 50;
  case 1: return 1;
  default: return 0;
  }
}
/* vxd.c __regs_VxDCall: VxDCall0..8 pop the service number and dispatch it to
 * the VxD module serving HIWORD(service); an unknown service answers EAX
 * 0xffffffff with only the service number removed. CiukiOS loads no VxD
 * service modules (Wine's vmm.vxd, vwin32.vxd), so every service takes that
 * path. */
uint32_t k32_vxd_call(uint32_t service);
uint32_t k32_vxd_call(uint32_t service) {
  (void)service;
  return 0xffffffffu;
}

#if defined(__i386__) && !defined(W32_HOST_MODEL)
#if defined(_WIN32)
#define W9_S(name, bytes) "_" #name "@" #bytes
#define W9_C(name) "_" #name
#else /* Linux i386 host harness: undecorated ELF names */
#define W9_S(name, bytes) #name
#define W9_C(name) #name
#endif
#define W9_GLOBAL(name, bytes) ".globl " W9_S(name, bytes) "\n" W9_S(name, bytes) ":\n"
#define W9_CGLOBAL(name) ".globl " W9_C(name) "\n" W9_C(name) ":\n"
#define W9_VXD(n) W9_GLOBAL(VxDCall##n, 0) "jmp 8f\n"
__asm__(".text\n"
        /* CommonUnimpStub (Wine thunk.c, same instruction sequence). */
        W9_GLOBAL(CommonUnimpStub, 0)
        "pushl %ecx\nshrl $4,%ecx\nandl $0xf,%ecx\npushl %ecx\ncall " W9_C(k32_unimp_result) "\naddl $4,%esp\n"
        "popl %ecx\nandl $0xf,%ecx\nmovl (%esp),%edx\nleal (%esp,%ecx,4),%esp\nmovl %edx,(%esp)\nret\n"
        /* VxDCall0..8: [esp] return, [esp+4] service; EAX = result, the
         * service DWORD is removed, other registers are preserved. */
        W9_VXD(0) W9_VXD(1) W9_VXD(2) W9_VXD(3) W9_VXD(4) W9_VXD(5) W9_VXD(6) W9_VXD(7)
        W9_GLOBAL(VxDCall8, 0)
        "8:\npushl %ecx\npushl %edx\npushl 12(%esp)\ncall " W9_C(k32_vxd_call) "\naddl $4,%esp\n"
        "popl %edx\npopl %ecx\nret $4\n"
        /* LogApiThkLSF, LogApiThkSL, LogCBThkSL: "ret $4", every register kept. */
        W9_GLOBAL(LogApiThkLSF, 4) "ret $4\n"
        W9_GLOBAL(LogApiThkSL, 4) "ret $4\n"
        W9_GLOBAL(LogCBThkSL, 4) "ret $4\n"
        /* MapHInstLS/SL(_PN): EAX in, EAX out (Wine ne_module.c). */
        W9_GLOBAL(MapHInstLS, 0) "pushl %eax\ncall " W9_S(MapHModuleLS, 4) "\nret\n"
        W9_GLOBAL(MapHInstSL, 0) "pushl %eax\ncall " W9_S(MapHModuleSL, 4) "\nret\n"
        W9_GLOBAL(MapHInstLS_PN, 0) "testl %eax,%eax\njz 1f\npushl %eax\ncall " W9_S(MapHModuleLS, 4) "\n1:\nret\n"
        W9_GLOBAL(MapHInstSL_PN, 0) "andl $0xffff,%eax\njz 1f\npushl %eax\ncall " W9_S(MapHModuleSL, 4) "\n1:\nret\n"
        /* AllocMappedBuffer: EDI size -> EDI flat, EAX 16:16 (0/0 on failure). */
        W9_GLOBAL(AllocMappedBuffer, 0)
        "pushl %ecx\npushl %edx\nsubl $4,%esp\npushl %esp\npushl %edi\ncall " W9_C(k32_alloc_mapped) "\naddl $8,%esp\n"
        "movl %eax,%edi\npopl %eax\npopl %edx\npopl %ecx\nret\n"
        /* FreeMappedBuffer: EDI buffer; every register kept. */
        W9_GLOBAL(FreeMappedBuffer, 0)
        "pushl %eax\npushl %ecx\npushl %edx\npushl %edi\ncall " W9_C(k32_free_mapped) "\naddl $4,%esp\n"
        "popl %edx\npopl %ecx\npopl %eax\nret\n"
        /* W32S_BackTo32 (Wine thunk.c): the return address is the 32-bit
         * procedure; it is called with the ten DWORDs after the next return
         * address, EAX is its result, and control returns to that address
         * with only it removed. */
        W9_GLOBAL(W32S_BackTo32, 0)
        "popl %eax\npushl %ebp\nmovl %esp,%ebp\npushl %ecx\npushl %edx\npushl %esi\npushl %edi\n"
        "subl $40,%esp\nleal 8(%ebp),%esi\nmovl %esp,%edi\nmovl $10,%ecx\ncld\nrep movsl\n"
        "call *%eax\nleal -16(%ebp),%esp\npopl %edi\npopl %esi\npopl %edx\npopl %ecx\npopl %ebp\nret\n"
        /* SSCall (WINAPIV, Wine thunk.c): call FUN with NR/4 DWORDs that
         * follow it; the stack is restored whatever FUN removes. */
        W9_CGLOBAL(SSCall)
        "pushl %ebp\nmovl %esp,%ebp\npushl %esi\npushl %edi\nmovl 8(%ebp),%ecx\nshrl $2,%ecx\n"
        "leal (,%ecx,4),%eax\nsubl %eax,%esp\nleal 20(%ebp),%esi\nmovl %esp,%edi\ncld\nrep movsl\n"
        "call *16(%ebp)\nleal -8(%ebp),%esp\npopl %edi\npopl %esi\npopl %ebp\nret\n");
#endif

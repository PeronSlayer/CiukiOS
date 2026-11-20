/* Win16 flat-thunk provider between KERNEL32 and the Win16 host process
 * (fx-bc-w16c rounds 2 and 3; contract D02 amendment,
 * docs/design/win16-subsystem-contract.md).
 *
 * win16host.exe registers this table with CiukiSetWin16ThunkProvider when it
 * starts. KERNEL32's ThunkConnect32, QT_Thunk, FT_Thunk, MapLS, UnMapLS and
 * MapSL reach the Win16 runtime of the process through it; a process
 * without a Win16 runtime has no provider and those calls fail. The record
 * crosses two separately linked PE images (kernel32.dll, win16host.exe):
 * its layout is pinned by tests/host/win32/kernel32_thunk_test.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_WIN16_THUNK_H
#define CIUKI_W32_WIN16_THUNK_H
#include <w32/kernel32.h>
/* One 32->16 call (QT_Thunk, FT_Thunk). args is the flat address of the
 * argument block on the 32-bit stack (bytes long); bit n of map marks the
 * DWORD at args+2n as a flat pointer into the block (FT_Thunk). eax..edi
 * are loaded for the 16-bit target; eax, ebx, ecx, edx, esp and popped
 * (argument bytes the target removed) come back. copy_back returns the block
 * from the 16-bit stack (FT_Thunk).
 * fx-followups1: Windows 9x Common32ThkLS and OT_32ThkLSF (Wine 10.0
 * krnl386.exe16/thunk.c) clean the caller's frame from the 16-bit EBX (BL
 * bytes) and ESP (esp - the SP of the copied block = popped), so the
 * provider returns both; esp is the callee's SP offset when it returned.
 * CIUKI_WIN16_CALL_LONG_RETURN (flags): the target returns with a 0x66 far
 * return; the provider pushes a 4-byte offset and a 4-byte selector slot. */
#define CIUKI_WIN16_CALL_LONG_RETURN 1u
struct ciuki_win16_call {
  uint32_t target, args, bytes, map;
  uint32_t eax, ebx, ecx, edx, esi, edi;
  uint32_t popped, copy_back;
  uint32_t esp, flags;
};
struct ciuki_win16_thunk_provider {
  uint32_t size; /* sizeof(struct ciuki_win16_thunk_provider) */
  /* ThunkConnect32: 1 connected, 0 refused. For LS01 the provider stores
   * ThunkDataLS32.targetTable (08h). */
  unsigned int(W32API *connect)(void *data, const char *thunk16, const char *module16, const char *module32,
                                HANDLE module, DWORD reason);
  uint32_t(W32API *call16)(struct ciuki_win16_call *call); /* 0 = the target returned */
  uint32_t(W32API *map_ls)(uint32_t linear);
  void(W32API *unmap_ls)(uint32_t segptr);
  uint32_t(W32API *map_sl)(uint32_t segptr);
};
void W32API CiukiSetWin16ThunkProvider(const struct ciuki_win16_thunk_provider *provider);
#endif

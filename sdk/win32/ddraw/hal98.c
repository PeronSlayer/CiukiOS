/* Windows 9x DirectDraw HAL and heap exports (fx-w32exports).
 *
 * Windows 98 DDRAW.DLL exports the video-memory heap manager and the
 * internal lock entry points that DirectX 2-5 runtime DLLs (D3DHALF.DLL,
 * DSOUND.DLL) and vendor display-driver DLLs import (Wine 10.0
 * dlls/ddraw/ddraw.spec lists them; prototypes from the Windows 98 DDK
 * ddrawi.h and dmemmgr.h). CiukiOS DirectDraw owns video memory itself and
 * loads no vendor display driver, so every allocation fails cleanly (NULL
 * pointer, 0 bytes free, DDERR_UNSUPPORTED) and every release is a no-op.
 * InternalLock, InternalUnlock and DSoundHelp have no published prototype:
 * a call reports one diagnostic and stops instead of guessing the stack.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <w32/services.h>


typedef uintptr_t FLATPTR;

FLATPTR API DDHAL32_VidMemAlloc(void *dd, int heap, DWORD width, DWORD height) {
  (void)dd, (void)heap, (void)width, (void)height;
  return 0;
}
void API DDHAL32_VidMemFree(void *dd, int heap, FLATPTR p) { (void)dd, (void)heap, (void)p; }
DDRESULT API DDInternalLock(void *surface, void **bits) {
  (void)surface;
  if (bits)
    *bits = 0;
  return DDERR_UNSUPPORTED;
}
DDRESULT API DDInternalUnlock(void *surface) {
  (void)surface;
  return DDERR_UNSUPPORTED;
}
void *API GetNextMipMap(void *surface) {
  (void)surface;
  return 0;
}
FLATPTR API HeapVidMemAllocAligned(void *vidmem, DWORD width, DWORD height, void *alignment,
                                   LONG *pitch) {
  (void)vidmem, (void)width, (void)height, (void)alignment;
  if (pitch)
    *pitch = 0;
  return 0;
}
DDRESULT API LateAllocateSurfaceMem(void *surface, DWORD type, DWORD size, DWORD height) {
  (void)surface, (void)type, (void)size, (void)height;
  return DDERR_UNSUPPORTED;
}
FLATPTR API VidMemAlloc(void *heap, DWORD width, DWORD height) {
  (void)heap, (void)width, (void)height;
  return 0;
}
DWORD API VidMemAmountFree(void *heap) {
  (void)heap;
  return 0;
}
DWORD API VidMemLargestFree(void *heap) {
  (void)heap;
  return 0;
}
void API VidMemFini(void *heap) { (void)heap; }
void API VidMemFree(void *heap, FLATPTR p) { (void)heap, (void)p; }
void *API VidMemInit(DWORD flags, FLATPTR start, FLATPTR end, DWORD height, DWORD pitch) {
  (void)flags, (void)start, (void)end, (void)height, (void)pitch;
  return 0;
}
static __attribute__((noreturn)) void unknown_abi(const char *name) {
  w32_diag("stub", "ddraw.dll", name);
  __builtin_trap();
}
void API InternalLock(void) { unknown_abi("InternalLock"); }
void API InternalUnlock(void) { unknown_abi("InternalUnlock"); }
void API DSoundHelp(void) { unknown_abi("DSoundHelp"); }
/* DirectX 6 (Windows 98 SE) DDRAW.DLL additions imported by DDRAWEX.DLL and
 * D3DIM.DLL (DirectX 6 DDK ddrawi.h / d3dhal.h). CiukiOS DirectDraw objects
 * serialise themselves, so the global DirectDraw lock has nothing to guard. */
void API AcquireDDThreadLock(void) {}
void API ReleaseDDThreadLock(void) {}
DDRESULT API D3DParseUnknownCommand(void *command, void **next) {
  (void)command;
  if (next)
    *next = 0;
  return (DDRESULT)0x88760bb8u; /* D3DERR_COMMAND_UNPARSED */
}
FLATPTR API GetAliasedVidMem(void *local, void *surface, FLATPTR p) {
  (void)local, (void)surface, (void)p;
  return 0;
}

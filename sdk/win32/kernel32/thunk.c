/* Windows 95 flat thunks, KERNEL32 side (fx-bc-w16c round 2).
 *
 * A thunk-compiler 32-bit DLL calls ThunkConnect32 from DllMain with its
 * ThunkData32 ("SL01" for 16->32 targets, "LS01" for 32->16 calls), the name
 * of the 16-bit DLL's thunk data, the two module names, its HMODULE and the
 * reason. Windows 9x connects it to the 16-bit DLL loaded in the Win16
 * context; CiukiOS loads such a DLL into the Win16 host process (contract
 * D02 amendment, docs/design/win16-subsystem-contract.md), which registers
 * a provider here when it starts. A process without a Win16 runtime in its
 * address space fails the connection, so the DLL's DllMain fails as on a
 * system without the 16-bit side.
 *
 * K32Thk1632Prolog/Epilog bracket the 32-bit body of a 16->32 thunk: on
 * Windows 95 they release and restore the Win16Mutex (Wine 10.0
 * krnl386.exe16/thunk.c). The CiukiOS host releases its task token in its
 * own wait hooks whenever the 32-bit code blocks, so both preserve every
 * register and return.
 *
 * Sources: Microsoft KB Q154093 (flat thunk DLL pairs),
 * Wine 10.0 krnl386.exe16/thunk.c (ThunkConnect32, K32Thk1632Prolog).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
typedef unsigned int(W32API *k32_thunk_connect)(void *, const char *, const char *, const char *, HANDLE, DWORD);
static k32_thunk_connect k32_thunk_provider;
void W32API CiukiSetWin16ThunkProvider(void *provider) {
  k32_thunk_provider = (k32_thunk_connect)provider;
}
unsigned int W32API ThunkConnect32(void *data, const char *thunk16, const char *module16, const char *module32,
                           HANDLE module, DWORD reason) {
  const char *magic = data;
  if (!magic || magic[2] != '0' || magic[3] != '1' ||
      !((magic[0] == 'S' && magic[1] == 'L') || (magic[0] == 'L' && magic[1] == 'S'))) {
    SetLastError(87);
    return 0;
  }
  if (!k32_thunk_provider) {
    SetLastError(120); /* ERROR_CALL_NOT_IMPLEMENTED: no Win16 runtime here */
    return 0;
  }
  return k32_thunk_provider(data, thunk16, module16, module32, module, reason);
}
#if defined(_WIN32) && defined(__i386__)
__asm__(".text\n"
        ".globl _K32Thk1632Prolog@0\n_K32Thk1632Prolog@0:\n\tret\n"
        ".globl _K32Thk1632Epilog@0\n_K32Thk1632Epilog@0:\n\tret\n");
#endif

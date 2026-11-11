/* fx-bc-w16c round 2: a Win16 program that calls a flat-thunk 16-bit DLL
 * (thkdll16.asm) whose targets run in the paired 32-bit DLL. Exit code is a
 * bit set of passed checks; 15 = all passed.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
typedef DWORD (FAR PASCAL *THKADD)(WORD, DWORD);
typedef WORD (FAR PASCAL *THKNEG)(WORD);
typedef WORD (FAR PASCAL *THKCONNECTED)(void);
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HINSTANCE lib = LoadLibrary("THKDLL16.DLL");
    THKADD add;
    THKNEG neg;
    THKCONNECTED connected;
    int passed = 0;
    (void)inst; (void)prev; (void)cmd; (void)show;
    if ((UINT)lib < 32) return 1;
    add = (THKADD)GetProcAddress(lib, "ThkAdd");
    neg = (THKNEG)GetProcAddress(lib, "ThkNeg");
    connected = (THKCONNECTED)GetProcAddress(lib, "ThkConnected");
    if (!add || !neg || !connected) return 2;
    /* DllEntryPoint ran (expected version 4.0) and ThunkConnect16 accepted SL01. */
    if (connected() == 1) passed |= 1;
    /* The first call loads THUNK32.DLL, whose ThunkConnect32 registers targets. */
    if (add(5, 0x10000L) == 0x10005L) passed |= 2;
    if (neg(7) == (WORD)-7) passed |= 4;
    if (add(0xffff, 1L) == 0x10000L) passed |= 8;
    FreeLibrary(lib);
    return passed;
}

/* fx-bc-w16c round 2: a Win16 program that calls a flat-thunk 16-bit DLL
 * (thkdll16.asm) whose targets run in the paired 32-bit DLL. Exit code is a
 * bit set of passed checks; 31 = all passed (round 3: bit 16, the 32->16
 * direction called back from a 32-bit thunk body).
 * SPDX-License-Identifier: MIT */
#include <windows.h>
typedef DWORD (FAR PASCAL *THKADD)(WORD, DWORD);
typedef WORD (FAR PASCAL *THKNEG)(WORD);
typedef WORD (FAR PASCAL *THKCONNECTED)(void);
typedef DWORD (FAR PASCAL *THKLS)(void);
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HINSTANCE lib = LoadLibrary("THKDLL16.DLL");
    THKADD add;
    THKNEG neg;
    THKCONNECTED connected;
    THKLS ls;
    int passed = 0;
    (void)inst; (void)prev; (void)cmd; (void)show;
    if ((UINT)lib < 32) return 1;
    add = (THKADD)GetProcAddress(lib, "ThkAdd");
    neg = (THKNEG)GetProcAddress(lib, "ThkNeg");
    connected = (THKCONNECTED)GetProcAddress(lib, "ThkConnected");
    ls = (THKLS)GetProcAddress(lib, "ThkLs");
    if (!add || !neg || !connected || !ls) return 2;
    /* DllEntryPoint ran (expected version 4.0) and ThunkConnect16 accepted
     * SL01 (bit 0) and LS01 (bit 1). */
    if (connected() == 3) passed |= 1;
    /* The first call loads THUNK32.DLL, whose ThunkConnect32 registers targets. */
    if (add(5, 0x10000L) == 0x10005L) passed |= 2;
    if (neg(7) == (WORD)-7) passed |= 4;
    if (add(0xffff, 1L) == 0x10000L) passed |= 8;
    /* The 32-bit body connects LS01 and calls Ls16Mul, Ls16Fill, Ls16Rect,
     * Ls16Sub and Ls16Regs through QT_Thunk/FT_Thunk: one bit per check. */
    if (ls() == 0x7ffL) passed |= 16;
    FreeLibrary(lib);
    return passed;
}

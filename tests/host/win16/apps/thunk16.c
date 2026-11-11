/* fx-bc-w16c round 2: a Win16 program that calls a 32-bit DLL through the
 * Windows 95 generic thunks, the way Win16 programs reach them: by
 * GetProcAddress on KERNEL (by name and by ordinal), since the Windows 3.1
 * import libraries do not list them. Prototypes follow wownt16.h:
 *   DWORD FAR PASCAL LoadLibraryEx32W(LPCSTR, DWORD, DWORD);
 *   BOOL  FAR PASCAL FreeLibrary32W(DWORD);
 *   DWORD FAR PASCAL GetProcAddress32W(DWORD, LPCSTR);
 *   DWORD FAR PASCAL GetVDMPointer32W(LPVOID, UINT);
 *   DWORD FAR PASCAL CallProc32W(DWORD, ..., LPVOID, DWORD, DWORD);
 *   DWORD FAR CDECL  _CallProcEx32W(DWORD, DWORD, DWORD, ...);
 * The exit code is a bit set of passed checks; 255 = all passed.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <string.h>
#define CPEX_DEST_CDECL 0x80000000L
typedef DWORD (FAR PASCAL *LOADLIB32)(LPCSTR, DWORD, DWORD);
typedef DWORD (FAR PASCAL *FREELIB32)(DWORD);
typedef DWORD (FAR PASCAL *GETPROC32)(DWORD, LPCSTR);
typedef DWORD (FAR PASCAL *GETVDM32)(DWORD, UINT);
typedef DWORD (FAR PASCAL *CALLPROC1)(DWORD, DWORD, DWORD, DWORD);
typedef DWORD (FAR PASCAL *CALLPROC2)(DWORD, DWORD, DWORD, DWORD, DWORD);
typedef DWORD (FAR PASCAL *CALLPROC3)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);
typedef DWORD (FAR CDECL *CALLPROCEX3)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);
typedef DWORD (FAR CDECL *CALLPROCEX1)(DWORD, DWORD, DWORD, DWORD);

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HMODULE kernel = GetModuleHandle("KERNEL");
    LOADLIB32 load = (LOADLIB32)GetProcAddress(kernel, "LoadLibraryEx32W");
    FREELIB32 unload = (FREELIB32)GetProcAddress(kernel, MAKEINTRESOURCE(514));
    GETPROC32 proc = (GETPROC32)GetProcAddress(kernel, MAKEINTRESOURCE(515));
    GETVDM32 vdm = (GETVDM32)GetProcAddress(kernel, "GetVDMPointer32W");
    FARPROC call = GetProcAddress(kernel, "CallProc32W");
    FARPROC callex = GetProcAddress(kernel, MAKEINTRESOURCE(518));
    char text[16];
    DWORD module, add3, upper, sum, echo, flat;
    int passed = 0;
    (void)inst; (void)prev; (void)cmd; (void)show;
    if (!load || !unload || !proc || !vdm || !call || !callex) return 1;
    if (load("NOSUCH32.DLL", 0, 0) != 0) return 2;
    module = load("THUNK32.DLL", 0, 0);
    if (!module) return 3;
    add3 = proc(module, "Add3");
    upper = proc(module, "Upper");
    sum = proc(module, MAKEINTRESOURCE(3));
    echo = proc(module, "Echo");
    if (!add3 || !upper || !sum || !echo || proc(module, "Missing")) return 4;
    /* Pascal order: p1 is pushed first; the target sees Add3(1, 2, 3). */
    if (((CALLPROC3)call)(1, 2, 3, add3, 0, 3) == 123) passed |= 1;
    /* Mask bit 1 converts the first of two parameters (bit 0 = the last). */
    strcpy(text, "woof");
    if (((CALLPROC2)call)((DWORD)(LPSTR)text, 4, upper, 2, 2) == 4 && !strcmp(text, "WOOF")) passed |= 2;
    /* GetVDMPointer32W gives the same flat pointer CallProc32W converts. */
    flat = vdm((DWORD)(LPSTR)text, 1);
    if (flat && ((CALLPROC1)call)((DWORD)(LPSTR)text, echo, 1, 1) == flat) passed |= 4;
    if (((CALLPROC1)call)(0, echo, 1, 1) == 0 && vdm(0, 1) == 0) passed |= 8;
    /* _CallProcEx32W: cdecl, mask bit k = parameter k+1, CPEX_DEST_CDECL. */
    if (((CALLPROCEX3)callex)(CPEX_DEST_CDECL | 3, 0, sum, 4, 5, 6) == 15) passed |= 16;
    if (((CALLPROCEX1)callex)(1, 1, echo, (DWORD)(LPSTR)text) == flat) passed |= 32;
    /* Real mode: segment 40h is the BIOS data area. */
    if (vdm(0x00400010L, 0) != 0) passed |= 64;
    if (unload(module) && !unload(module)) passed |= 128;
    return passed;
}

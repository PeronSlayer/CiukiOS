/* fx-bc-w16c round 2: the KEYBOARD.DRV conversion and key API a Win16
 * program reaches through GetProcAddress on the KEYBOARD module (Windows
 * 3.1 SDK; ordinals of Wine 10.0 keyboard.drv16.spec). Exit code 77 when
 * every check passes, else the low six bits of the passed set.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <string.h>
typedef int (FAR PASCAL *TOASCII)(UINT, UINT, BYTE FAR *, DWORD FAR *, UINT);
typedef int (FAR PASCAL *CONVERT)(LPCSTR, LPSTR);
typedef BOOL (FAR PASCAL *CONVERTBUFF)(LPCSTR, LPSTR, UINT);
typedef DWORD (FAR PASCAL *OEMKEYSCAN)(UINT);
typedef UINT (FAR PASCAL *VKKEYSCAN)(UINT);
typedef int (FAR PASCAL *KEYBOARDTYPE)(int);
typedef UINT (FAR PASCAL *MAPVK)(UINT, UINT);
typedef int (FAR PASCAL *KBCODEPAGE)(void);
typedef int (FAR PASCAL *KEYNAME)(LONG, LPSTR, int);
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HMODULE kbd = GetModuleHandle("KEYBOARD");
    TOASCII toascii = (TOASCII)GetProcAddress(kbd, MAKEINTRESOURCE(4));
    CONVERT a2o = (CONVERT)GetProcAddress(kbd, MAKEINTRESOURCE(5));
    CONVERT o2a = (CONVERT)GetProcAddress(kbd, MAKEINTRESOURCE(6));
    OEMKEYSCAN oemscan = (OEMKEYSCAN)GetProcAddress(kbd, MAKEINTRESOURCE(128));
    VKKEYSCAN vkscan = (VKKEYSCAN)GetProcAddress(kbd, MAKEINTRESOURCE(129));
    KEYBOARDTYPE kbtype = (KEYBOARDTYPE)GetProcAddress(kbd, MAKEINTRESOURCE(130));
    MAPVK mapvk = (MAPVK)GetProcAddress(kbd, MAKEINTRESOURCE(131));
    KBCODEPAGE codepage = (KBCODEPAGE)GetProcAddress(kbd, MAKEINTRESOURCE(132));
    KEYNAME keyname = (KEYNAME)GetProcAddress(kbd, MAKEINTRESOURCE(133));
    CONVERTBUFF a2ob = (CONVERTBUFF)GetProcAddress(kbd, MAKEINTRESOURCE(134));
    CONVERTBUFF o2ab = (CONVERTBUFF)GetProcAddress(kbd, MAKEINTRESOURCE(135));
    BYTE keys[256];
    DWORD chars = 0;
    char text[16], out[16];
    unsigned passed = 0;
    (void)inst; (void)prev; (void)cmd; (void)show;
    if (!toascii || !a2o || !o2a || !oemscan || !vkscan || !kbtype || !mapvk || !codepage || !keyname || !a2ob || !o2ab)
        return 1;
    strcpy(text, "caf\xe9");
    if (a2o(text, out) == -1 && !strcmp(out, "caf\x82")) passed |= 1;
    if (o2a("\x82", out) == -1 && (BYTE)out[0] == 0xe9 && !out[1]) passed |= 2;
    strcpy(out, "xxxx");
    if (a2ob("\xe9\xe9\xe9", out, 2) && (BYTE)out[0] == 0x82 && (BYTE)out[1] == 0x82 && out[2] == 'x') passed |= 4;
    if (o2ab("\x82!", out, 2) && (BYTE)out[0] == 0xe9 && out[1] == '!') passed |= 8;
    if ((vkscan('a') & 0xff) == 'A') passed |= 16;
    if (mapvk('A', 0) == 0x1e && (oemscan('a') & 0xffff) == 0x1e) passed |= 32;
    if (kbtype(0) == 4 && codepage() > 0) passed |= 64;
    memset(keys, 0, sizeof keys);
    if (toascii('A', 0x1e, keys, &chars, 0) == 1 && (BYTE)chars == 'a') passed |= 128;
    if (keyname(0x1eL << 16, out, sizeof out) == 1 && out[0] == 'A') passed |= 256;
    return passed == 511 ? 77 : (int)(passed & 0x3f);
}

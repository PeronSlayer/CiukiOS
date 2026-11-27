/* f5-19b wave 2 fixture: the smallest normal-CRT Windows 3.1 program.
 * SPDX-License-Identifier: MIT */
#include <windows.h>
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)inst; (void)prev; (void)cmd; (void)show;
    return (int)(GetVersion() & 0xffu) + 4;
}

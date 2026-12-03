/* fx-pointprint c32: an authored stand-in for a user's own DIBENG.DLL (the module the Win16 host loads instead of its
 * builtin DIB engine when the Windows system directory holds one): a Windows 3.x NE library named DIBENG whose
 * CreateDIBPDevice (ordinal 300) answers 0x5150, so the host test can tell it from the builtin. Built by test_prndrv.py with
 * Open Watcom 1.9. SPDX-License-Identifier: MIT */
#include <windows.h>

int FAR PASCAL LibMain(HINSTANCE instance, WORD data, WORD heap, LPSTR command)
{
    (void)instance; (void)data; (void)heap; (void)command;
    return 1;
}

int FAR PASCAL WEP(int exit_type)
{
    (void)exit_type;
    return 1;
}

DWORD FAR PASCAL CreateDIBPDevice(LPVOID info, LPVOID device, LPVOID bits, WORD flags)
{
    (void)info; (void)device; (void)bits; (void)flags;
    return 0x5150;
}

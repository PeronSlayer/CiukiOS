/* fx-inst-msi: MSIHND.DLL, the installation identity of the Windows Installer
 * 2.0 user-interface handler. Microsoft's Windows Installer 2.0 keeps its
 * internal UI in a separate MSIHND.DLL in the system directory; the reused
 * Wine 10.0 engine draws the same UI inside MSI.DLL (dlls/msi/dialog.c), so no
 * code is loaded from this module. It exists, with the version InstMsiA 2.0
 * installs (2.0.2600.2), so that a Windows Installer bootstrapper (InstMsiA's
 * msiinst.exe compares msi.dll, msihnd.dll, msimsg.dll, msisip.dll,
 * msiexec.exe and mspatcha.dll in the system folder with its own) finds the
 * engine installed, as Windows 98 SE with InstMsiA 2.0 reports it.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#define W32API __attribute__((stdcall))
int W32API CiukiInstallerHandlerDllMain(void *module, unsigned reason, void *reserved)
{
    (void)module;
    (void)reason;
    (void)reserved;
    return 1;
}

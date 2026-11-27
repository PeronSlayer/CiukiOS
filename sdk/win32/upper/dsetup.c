/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 * F5 installation identity only. Never opens or copies a redistributable.
 * DirectSetup has no requested-version argument; later-package admission is
 * the installer's separate preflight responsibility. */
#include "w32/base.h"
#include "w32/dxlevel.h"

/* Period DirectSetup component/driver/UI/test flags. Unknown components,
 * including Managed DirectX (0x4000), are not covered by the F5 identity. */
static LONG setup_result(ULONG flags) {
    return flags & ~0x30033a7fu ? -1 : 0; /* BADWINDOWSVERSION or SUCCESS. */
}

LONG W32API DirectXSetupA(void *window, const char *root, ULONG flags) {
    (void)window;
    (void)root;
    return setup_result(flags); /* Already installed, no restart. */
}

LONG W32API DirectXSetupW(void *window, const WCHAR *root, ULONG flags) {
    (void)window;
    (void)root;
    return setup_result(flags);
}

LONG W32API DirectXSetupGetVersion(ULONG *version, ULONG *revision) {
    if (version)
        *version = W32_DX_VERSION_HIGH;
    if (revision)
        *revision = W32_DX_VERSION_REVISION;
    return 1;
}

LONG W32API CiukiSetupDllMain(void *module, ULONG reason, void *reserved) {
    (void)module;
    (void)reason;
    (void)reserved;
    return 1;
}

/* fx-w32exports: the rest of the DirectX 5 DSETUP.DLL export table, at its
 * ordinals (scripts/win32/win98_exports.py DSETUP_ORDINALS); DirectX 5
 * DSETUP32.DLL imports 7, 12, 13 and 14 by ordinal. Stack widths are those
 * of the DirectX 5 redistributable's exports; DirectXSetupGetFileVersion is
 * cdecl there. CiukiOS ships its DirectX runtime and drivers built in. */
/* The installer's progress callback; CiukiOS setup has no progress to report. */
void *volatile ciuki_dsetup_callback;
LONG W32API DirectXDeviceDriverSetupA(void *window, const char *cls, const char *path,
                                      const char *name) {
  (void)window, (void)cls, (void)path, (void)name;
  return 0; /* DSETUPERR_SUCCESS: the built-in driver is already present */
}
LONG W32API DirectXDeviceDriverSetupW(void *window, const WCHAR *cls, const WCHAR *path,
                                      const WCHAR *name) {
  (void)window, (void)cls, (void)path, (void)name;
  return 0;
}
/* DirectPlay lobby registration needs the registry, which this DLL does not
 * reach: FALSE, as for any registration failure. */
LONG W32API DirectXRegisterApplicationA(void *window, void *app) {
  (void)window, (void)app;
  return 0;
}
LONG W32API DirectXRegisterApplicationW(void *window, void *app) {
  (void)window, (void)app;
  return 0;
}
LONG W32API DirectXUnRegisterApplication(void *window, void *guid) {
  (void)window, (void)guid;
  return 0;
}
LONG W32API DirectXSetupIsJapan(void) { return 0; }
LONG W32API DirectXSetupIsJapanNec(void) { return 0; }
LONG W32API DirectXSetupSetCallback(void *callback) {
  ciuki_dsetup_callback = callback;
  return 0;
}
/* The default callback accepts every message (IDOK). */
ULONG W32API DirectXSetupCallback(ULONG reason, ULONG type, char *message, char *name,
                                  void *info) {
  (void)reason, (void)type, (void)message, (void)name, (void)info;
  return 1;
}
int DirectXSetupGetFileVersion(const char *file, ULONG *version, ULONG *revision) {
  (void)file;
  if (version)
    *version = 0;
  if (revision)
    *revision = 0;
  return 0;
}
int W32API DirectXLoadString(unsigned id, char *buffer, int size) {
  (void)id;
  if (buffer && size > 0)
    buffer[0] = 0;
  return 0;
}

/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 * fx-inst-dxredist: the DirectX level CiukiOS implements, defined once.
 * No includes: the registry service, the authored DSETUP.DLL, the loader's
 * DXSETUP admission, the version resources of the builtins and the Python
 * build scripts (scripts/win32/dx_level.py) all read these macros. */
#ifndef CIUKI_W32_DXLEVEL_H
#define CIUKI_W32_DXLEVEL_H
/* The one DirectX level of this build (DirectX 7.0a, Windows 98 SE): the
 * registry Version string, the InstalledVersion DWORD, DirectXSetupGetVersion
 * and the DXSETUP records are all derived from these constants. When Wine's
 * d3d8/d3d9/wined3d are qualified and staged (docs/validation/fx-bc-d3d.md)
 * this is the single place that becomes 8.1 (4.08.01.0810) or 9.0c
 * (4.09.00.0904). */
#define W32_DX_VERSION_MAJOR 4u
#define W32_DX_VERSION_MINOR 7u
#define W32_DX_VERSION_BUILD 0u
#define W32_DX_VERSION_REVISION 716u
#define W32_DX_INSTALLED_LEVEL 7u /* HKLM\Software\Microsoft\DirectX InstalledVersion (REG_BINARY), fourth byte: 00 00 00 07 00 00 00 00 (fx-d3d89) */
#define W32_DX_VERSION_STRING "4.07.00.0716"
#define W32_DX_VERSION_HIGH ((W32_DX_VERSION_MAJOR << 16) | W32_DX_VERSION_MINOR)
#endif

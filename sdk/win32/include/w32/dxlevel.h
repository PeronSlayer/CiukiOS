/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 * fx-inst-dxredist: the DirectX level CiukiOS implements, defined once.
 * No includes: the registry service, the authored DSETUP.DLL, the loader's
 * DXSETUP admission, the version resources of the builtins and the Python
 * build scripts (scripts/win32/dx_level.py) all read these macros. */
#ifndef CIUKI_W32_DXLEVEL_H
#define CIUKI_W32_DXLEVEL_H
/* The one DirectX level of this build: the registry Version string, the
 * InstalledVersion DWORD, DirectXSetupGetVersion and the DXSETUP records are
 * all derived from these constants. fx-dxextras (lead decision 2026-12-09):
 * DirectX 8.1, 4.08.01.0881, the string the DirectX 8.1 redistributable for
 * Windows 98/Me/2000 writes (DX81Redist.exe DirectX.cab dxver.inf [add.reg]
 * "Version"; directx.inf DriverVer). 4.08.01.0810 is Windows XP's in-box
 * build. The runtime behind it: Wine 9 d3d8/d3d9/wined3d (fx-d3d89) and the
 * Wine 10.0 DirectX 8.1 lane (DirectPlay 8 with dpnhpast.dll, DirectMusic). */
#define W32_DX_VERSION_MAJOR 4u
#define W32_DX_VERSION_MINOR 8u
#define W32_DX_VERSION_BUILD 1u
#define W32_DX_VERSION_REVISION 881u
#define W32_DX_INSTALLED_LEVEL 8u /* HKLM\Software\Microsoft\DirectX InstalledVersion (REG_BINARY), fourth byte: 00 00 00 08 00 00 00 00 (fx-d3d89) */
#define W32_DX_VERSION_STRING "4.08.01.0881"
#define W32_DX_VERSION_HIGH ((W32_DX_VERSION_MAJOR << 16) | W32_DX_VERSION_MINOR)
/* DirectXSetupGetVersion's pdwRevision: the release number (the third field,
 * 01) in the high-order word and the build number (0881) in the low-order
 * word (DirectX 7 SDK, DirectSetup reference, DirectXSetupGetVersion): 8.1 is
 * 0x00010371. 7.0a (4.07.00.0716) had release 0, hence 716. */
#define W32_DX_SETUP_REVISION ((W32_DX_VERSION_BUILD << 16) | W32_DX_VERSION_REVISION)
/* fx-dxextras (owner decision 2026-12-08 21:30): the DirectMusic default
 * General MIDI collection is a free set shipped with the system, never
 * Microsoft's gm.dls: FluidR3_Ciuki.dls, the DLS conversion of the reduced
 * FluidR3 bank (MIT; assets/audio/soundfonts/sf2dls.py, dls.json). Wine
 * 10.0's dmloader reads HKLM\Software\Microsoft\DirectMusic GMFilePath
 * (REG_SZ, as the DirectX redistributable's add98.reg writes it) for
 * GUID_DefaultGMCollection; the image stages the file at this path
 * (scripts/build_image.py soundfont_payloads). */
#define W32_DX_GM_COLLECTION_PATH "C:\\System\\SoundFonts\\FluidR3_Ciuki.dls"
#endif

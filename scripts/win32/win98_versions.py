"""Windows 98 SE file versions of the CiukiOS system DLLs (fx-inst-sysfacts).

Installers compare the fixed VS_FIXEDFILEINFO version of system files
(VerInstallFile, InstallShield VerCompare/VerSearchAndUpdateFile, Wise
"Install File" with a version check, Inno Setup's version flags, IExpress'
advpack check, DirectX checks of ddraw.dll). The CiukiOS builtins carried
0.0.0.0, so every installer saw an absent or ancient system and tried to
replace protected files. Each builtin now carries the version Windows 98
Second Edition (4.10.2222 A) reports for that file, with DirectX at the
level CiukiOS implements (sdk/win32/include/w32/dxlevel.h, the value of
HKLM\\Software\\Microsoft\\DirectX\\Version and DirectXSetupGetVersion;
7.0a, 4.07.00.0716, when this table was written).
These are compatibility numbers, like GetVersionEx's 4.10.2222; the product
identity in the string table stays CiukiOS (CompanyName/ProductName are
never changed here).

Sources (checked 2026-11-18):
* Windows 98 SE build 4.10.2222 A: GetVersionEx (sdk/win32/kernel32/time.c,
  fx-installers) and Geoff Chappell, "KERNEL32 Versions",
  https://www.geoffchappell.com/studies/windows/win32/kernel32/history/
  (4.10.2222 for KERNEL32, USER32, GDI32 and the other system DLLs of 98 SE;
  ADVAPI32 4.80 on the Windows 98 line).
* DirectX 7.0a = 4.07.00.0716: Microsoft KB 179113 and
  https://hardwaresecrets.com/directx-versions/ (table of DirectX version
  numbers).
* Internet Explorer 5.0 build 2614.3500 shipped with Windows 98 SE
  (Microsoft KB 164539): the IE 5 components ADVPACK and SHFOLDER carry it.
  The Internet Explorer presence facts themselves (shdocvw/urlmon/wininet
  versions, the Internet Explorer key) belong to fx-wormsauto and are not
  in this table.
* Multimedia DLLs of Windows 98 (WINMM, MSACM32, MSVFW32, AVIFIL32):
  4.03.1998, the version of the Windows 98 multimedia components.
* HTML Help 1.3 (Windows 98 SE / IE 5): HHCTRL.OCX 4.74.8702.
A DLL that is not in the table keeps its builder's own version.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import re

from scripts.win32 import dx_level

W98SE = (4, 10, 0, 2222)
# fx-d3d89: the DirectX level CiukiOS implements, from its one definition
# (sdk/win32/include/w32/dxlevel.h, read by dx_level.py): the DirectX DLLs'
# versions follow the declared level instead of a second copy of it.
DIRECTX = tuple(dx_level.level()[k] for k in ('major', 'minor', 'build', 'revision'))
IE5 = (5, 0, 2614, 3500)          # Internet Explorer 5.0 as shipped with 98 SE
MULTIMEDIA = (4, 3, 0, 1998)

TABLE = {
    'ntdll.dll': W98SE, 'kernel32.dll': W98SE, 'user32.dll': W98SE, 'gdi32.dll': W98SE,
    'advapi32.dll': (4, 80, 0, 1675), 'version.dll': W98SE, 'lz32.dll': W98SE, 'mpr.dll': W98SE,
    'winspool.drv': W98SE, 'imm32.dll': W98SE, 'wsock32.dll': W98SE, 'ws2_32.dll': W98SE,
    'netapi32.dll': W98SE, 'tapi32.dll': W98SE, 'opengl32.dll': W98SE, 'glu32.dll': W98SE,
    'crtdll.dll': (4, 0, 1183, 1), 'imagehlp.dll': W98SE,
    'winmm.dll': MULTIMEDIA, 'msacm32.dll': MULTIMEDIA, 'msvfw32.dll': MULTIMEDIA, 'avifil32.dll': MULTIMEDIA,
    'ddraw.dll': DIRECTX, 'dsound.dll': DIRECTX, 'dinput.dll': DIRECTX, 'dinput8.dll': DIRECTX,
    'dsetup.dll': DIRECTX, 'dsetup32.dll': DIRECTX,
    'hhctrl.ocx': (4, 74, 8702, 0),
    'advpack.dll': IE5, 'shfolder.dll': IE5,
}


def version(name):
    """The Windows 98 SE version of a system file, or None."""
    return TABLE.get(name.lower())


def text(v):
    return '%d.%d.%d.%d' % v


def apply(name, rc):
    """RC text of a builtin with the Windows 98 SE numbers of NAME: the fixed
    FILEVERSION/PRODUCTVERSION and the FileVersion/ProductVersion strings;
    every other line (descriptions, product identity) is kept."""
    v = version(name)
    if v is None:
        return rc
    numbers = ','.join(map(str, v))
    rc = re.sub(r'^(FILEVERSION|PRODUCTVERSION)\s+[0-9, ]+$', lambda m: m.group(1) + ' ' + numbers, rc, flags=re.M)
    rc = re.sub(r'(VALUE\s+"(?:FileVersion|ProductVersion)",\s*")[^"\\]*', lambda m: m.group(1) + text(v), rc)
    return rc


def staged(name, found):
    """A reused Wine PE without a version resource (ADVPACK, SETUPAPI) is
    answered with its Windows 98 SE version; one with its own resource keeps
    it (Wine's COMCTL32 5.81, SHELL32 6.0 are not lowered)."""
    v = version(name)
    return list(v) if v is not None and not any(found) else found

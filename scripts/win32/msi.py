#!/usr/bin/env python3
"""fx-inst-msi: Windows Installer 2.0 registration for the reused Wine MSI.

The engine itself is the reused Wine 10.0 MSI.DLL/MSIEXEC.EXE of the upper
set (scripts/win32/wine_upper.py, patch 0041). This module renders the
registry rows Windows Installer 2.0 setup writes on Windows 98, generated
from the built MSI.DLL's own WINE_REGISTRY resources plus the file verbs and
the Installer key of the pinned Wine 10.0 loader/wine.inf.in (lines 275-322,
382, with %11% = C:\\WINDOWS\\SYSTEM, the Windows 98 system directory):

  .msi -> Msi.Package (Install, Repair, Uninstall), .msp -> Msi.Patch,
  HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Installer
  InstallerLocation (Microsoft Learn "Instmsi.exe": the directory holding
  msi.dll and msiexec.exe).

apps/w32srv/msi_defaults.inc is the rendered table (HKLM paths); the
w32srv component marker Software\\CiukiOS\\Components\\MSI installs it once on
new and existing hives without overwriting a user's association.

  python3 scripts/win32/msi.py render [PE_DIR]   # print the table
  python3 scripts/win32/msi.py check [PE_DIR]    # compare with the .inc
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

REGISTRATION = ROOT / 'apps/w32srv/msi_defaults.inc'
PE_DIR = ROOT / 'build/win32/upper/pe'
SYSTEM = 'C:\\WINDOWS\\SYSTEM'
MSIEXEC = SYSTEM + '\\msiexec.exe'
# Windows Installer 2.0 as InstMsiA 2.0 installs it (Microsoft Learn
# "Released Versions of Windows Installer": 2.0.2600.2, redistributable).
FILE_VERSION = [2, 0, 2600, 2]
# loader/wine.inf.in of the pinned Wine 10.0: HKCR rows (key, name, value).
VERBS = (
    ('.msi', '', 'Msi.Package'),
    ('.msp', '', 'Msi.Patch'),
    ('Msi.Package', '', 'Windows Installer Package'),
    ('Msi.Package\\DefaultIcon', '', 'msiexec.exe'),
    ('Msi.Package\\shell\\Open\\command', '', MSIEXEC + ' /i "%1"'),
    ('Msi.Package\\shell\\Repair\\command', '', MSIEXEC + ' /f "%1"'),
    ('Msi.Package\\shell\\Uninstall\\command', '', MSIEXEC + ' /x "%1"'),
    ('Msi.Patch', '', 'Windows Installer Patch'),
    ('Msi.Patch\\DefaultIcon', '', 'msiexec.exe'),
    ('Msi.Patch\\shell\\Open\\command', '', MSIEXEC + ' /p "%1"'),
)
INSTALLER_KEY = 'Software\\Microsoft\\Windows\\CurrentVersion\\Installer'
HKLM = ((INSTALLER_KEY, 'InstallerLocation', SYSTEM),)


IDENTITY = ROOT / 'sdk/win32/upper/msihnd.c'
IDENTITY_ORIGIN = 'CiukiOS Windows Installer 2.0 UI handler identity'


def build_identity(out, base, flags):
    """MSIHND.DLL (sdk/win32/upper/msihnd.c): the Windows Installer 2.0 file
    whose UI the reused MSI.DLL itself draws, with InstMsiA 2.0's version and
    no export; a fixed-base builtin appended last by scripts/win32/builtins.py."""
    import subprocess
    from scripts.win32 import census, stubs, upper_dlls
    out = Path(out)
    obj = out / 'msihnd.obj'
    subprocess.run(['clang', *flags, '-c', str(IDENTITY), '-o', str(obj)], check=True)
    rc = out / 'msihnd.rc'
    rc.write_text('LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 2,0,2600,2\nPRODUCTVERSION 2,0,2600,2\n'
                  'FILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nFILESUBTYPE 0\n'
                  'BEGIN\n BLOCK "StringFileInfo"\n BEGIN\n  BLOCK "040904E4"\n  BEGIN\n'
                  '   VALUE "CompanyName", "CiukiOS\\0"\n'
                  '   VALUE "FileDescription", "Windows Installer UI handler identity (UI in MSI.DLL)\\0"\n'
                  '   VALUE "FileVersion", "2.0.2600.2\\0"\n   VALUE "InternalName", "msihnd\\0"\n'
                  '   VALUE "OriginalFilename", "msihnd.dll\\0"\n   VALUE "ProductName", "CiukiOS\\0"\n'
                  '   VALUE "ProductVersion", "2.0.2600.2\\0"\n  END\n END\n'
                  ' BLOCK "VarFileInfo"\n BEGIN\n  VALUE "Translation", 0x409, 1252\n END\nEND\n')
    resource = out / 'msihnd.res'
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    image = out / 'msihnd.dll'
    subprocess.run(['lld-link', '/machine:x86', '/dll', '/entry:CiukiInstallerHandlerDllMain@12', '/noimplib',
                    '/nodefaultlib', '/safeseh:no', '/timestamp:0', '/incremental:no', '/base:' + hex(base),
                    '/subsystem:windows,4.0', '/osversion:4.0', '/out:' + str(image), str(obj), str(resource)],
                   check=True)
    raw = image.read_bytes()
    pe = census.PE(raw)
    if pe.base != base or stubs.image_version(raw) != [2, 0, 2600, 2] or census.inspect(raw)['imports']:
        raise ValueError('MSIHND.DLL identity layout, version or imports differ')
    return {'name': 'msihnd.dll', 'path': 'msihnd.dll', 'base': base, 'size': pe.size,
            'sha256': upper_dlls.sha(image), 'version': stubs.image_version(raw),
            'license': 'LGPL-2.1-or-later', 'origin': IDENTITY_ORIGIN,
            'source_sha256': upper_dlls.sha(IDENTITY)}


def rows(pe_dir=PE_DIR):
    """HKLM-path rows (key, value name, value or None): MSI.DLL's COM classes,
    the verbs and the Installer key."""
    from scripts.win32 import wsh_registration as reg, registry_names
    merged = reg.merged(Path(pe_dir), ('msi.dll',))
    for key, name, value in VERBS:
        merged[(registry_names.name_key(key), registry_names.name_key(name))] = (key, name, value)   # fx-regcase
    result = {(registry_names.name_key('Software\\Classes\\') + k[0], k[1]): ('Software\\Classes\\' + key, name, value)
              for k, (key, name, value) in merged.items()}
    for key, name, value in HKLM:
        result[(registry_names.name_key(key), registry_names.name_key(name))] = (key, name, value)
    return sorted(result.values(), key=lambda r: (r[0].casefold(), r[1].casefold()))


def render(pe_dir=PE_DIR):
    lines = ['/* Generated by scripts/win32/msi.py from the reused Wine 10.0 MSI.DLL registration,',
             ' * the Windows Installer file verbs and Installer key of Wine 10.0 loader/wine.inf.in',
             ' * (fx-inst-msi). LGPL-2.1-or-later. Keys are HKLM paths. */',
             'static const struct { const char *key, *name, *value; } msi_defaults[] = {']
    for row in rows(pe_dir):
        lines.append('    {' + ', '.join('NULL' if v is None else json.dumps(v) for v in row) + '},')
    return '\n'.join([*lines, '};', ''])


def check(pe_dir=PE_DIR):
    if render(pe_dir) != REGISTRATION.read_text():
        raise ValueError('apps/w32srv/msi_defaults.inc differs from the built MSI.DLL registration '
                         '(run scripts/win32/msi.py render > apps/w32srv/msi_defaults.inc)')
    return True


def main(argv):
    command = argv[0] if argv else 'check'
    pe_dir = Path(argv[1]) if len(argv) > 1 else PE_DIR
    if command == 'render':
        sys.stdout.write(render(pe_dir))
    elif command == 'check':
        check(pe_dir)
        print('PASS msi_defaults.inc matches the built MSI.DLL registration')
    else:
        raise SystemExit('usage: msi.py render|check [PE_DIR]')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

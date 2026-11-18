"""SHFOLDER.DLL: SHGetFolderPathA/W forwarded to SHELL32 (fx-inst-sysfacts).

Windows 98 SE ships SHFOLDER.DLL with Internet Explorer 5; NSIS 2.x, Inno
Setup and the Visual Basic/Visual C++ redistributables load it for
SHGetFolderPathA (census 2026-11-18: NSIS 2.46 `[win32] load SHFOLDER
missing-dll`). The export list and the forwarders are Wine 10.0
dlls/shfolder/shfolder.spec; the target is the qualified SHELL32.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import subprocess
from scripts.win32 import census, stubs, win98_versions

EXPORTS = {'SHGetFolderPathA': 'shell32.SHGetFolderPathA', 'SHGetFolderPathW': 'shell32.SHGetFolderPathW'}


def build(out, base, flags):
    out = Path(out)
    objects = out / 'shfolder-objects'
    objects.mkdir(parents=True, exist_ok=True)
    # A forwarder-only image still needs one section for lld-link.
    source = objects / 'shfolder.c'
    source.write_text('/* SPDX-License-Identifier: LGPL-2.1-or-later */\nint shfolder_forwarders_only;\n')
    obj = objects / 'shfolder.obj'
    subprocess.run(['clang', *flags, '-c', str(source), '-o', str(obj)], check=True)
    definition = objects / 'shfolder.def'
    definition.write_text('LIBRARY shfolder.dll\nEXPORTS\n' + ''.join(f' {n}={t}\n' for n, t in sorted(EXPORTS.items())))
    rc = objects / 'shfolder-version.rc'
    rc.write_text(win98_versions.apply('shfolder.dll',
        'LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\n'
        'FILEOS 0x40004\nFILETYPE 2\nBEGIN\n BLOCK "StringFileInfo"\n BEGIN\n  BLOCK "040904E4"\n  BEGIN\n'
        '   VALUE "FileDescription", "CiukiOS shell folder forwarders\\0"\n   VALUE "FileVersion", "0.0.0.0\\0"\n'
        '   VALUE "ProductName", "CiukiOS\\0"\n   VALUE "ProductVersion", "0.0.0.0\\0"\n  END\n END\n'
        ' BLOCK "VarFileInfo"\n BEGIN\n  VALUE "Translation", 0x409, 1252\n END\nEND\n'))
    resource = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    image = out / 'shfolder.dll'
    subprocess.run(list(map(str, ['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no',
        '/base:' + hex(base), '/timestamp:0', '/incremental:no', '/subsystem:windows,4.0', '/osversion:4.0',
        '/def:' + str(definition), '/out:' + str(image), obj, resource])), check=True)
    raw = image.read_bytes()
    return {'name': image.name, 'path': image.name, 'base': base, 'size': census.PE(raw).size,
            'sha256': hashlib.sha256(raw).hexdigest(), 'version': stubs.image_version(raw)}

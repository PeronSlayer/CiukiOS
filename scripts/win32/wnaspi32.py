"""Build WNASPI32.DLL, ASPI for Win32 over the /dev/media MEDIA_CD_SCSI
pass-through (fx-safedisc); no census placeholder is retained. Windows 98
SE's WNASPI32.DLL (file version 1.0.0.1) exports exactly
GetASPI32SupportInfo, SendASPI32Command and GetASPI32DLLVersion at ordinals
1, 2 and 4 (cdecl); the later Adaptec 4.x entries (GetASPI32Buffer,
FreeASPI32Buffer, TranslateASPI32Address) are absent there and here."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import subprocess
from scripts.win32 import codecs, census
ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'sdk/win32/wnaspi32'
EXPORTS = (('GetASPI32SupportInfo', 1), ('SendASPI32Command', 2), ('GetASPI32DLLVersion', 4))


def definition_text():
    return 'LIBRARY wnaspi32.dll\nEXPORTS\n' + ''.join(f' {n} @{o}\n' for n, o in EXPORTS)


def build(out, base, flags):
    out = Path(out)
    objects = out / 'wnaspi32-objects'
    objects.mkdir(parents=True, exist_ok=True)
    libraries = [codecs.import_library(objects, 'kernel32', {'SetEvent': 4})]
    obj = objects / 'wnaspi32.obj'
    subprocess.run(['clang', *flags, '-I' + str(SOURCE), '-c', str(SOURCE / 'wnaspi32.c'), '-o', str(obj)], check=True)
    definition = objects / 'wnaspi32.def'
    definition.write_text(definition_text())
    rc = objects / 'wnaspi32-version.rc'
    from scripts.win32 import win98_versions  # fx-inst-sysfacts
    rc.write_text(win98_versions.apply('wnaspi32.dll', 'LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 1,0,0,1\n'
                                       'PRODUCTVERSION 1,0,0,1\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\n'
                                       'FILETYPE 2\nBEGIN\nEND\n'))
    resource = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    image = out / 'wnaspi32.dll'
    # fx-safedisc round 2 (F8, F9): the adapter scan runs at DLL_PROCESS_ATTACH
    # and DLL_PROCESS_DETACH closes /dev/media (WnaspiMain).
    subprocess.run(list(map(str, ['lld-link', '/machine:x86', '/dll', '/entry:WnaspiMain@12', '/nodefaultlib', '/safeseh:no',
        '/base:' + hex(base), '/timestamp:0', '/incremental:no', '/subsystem:windows,4.0', '/osversion:4.0',
        '/def:' + str(definition), '/out:' + str(image), obj, resource, *libraries, out / 'ntdll.lib'])), check=True)
    raw = image.read_bytes()
    from scripts.win32 import stubs
    return {'name': image.name, 'path': image.name, 'base': base, 'size': census.PE(raw).size,
            'sha256': hashlib.sha256(raw).hexdigest(), 'version': stubs.image_version(raw)}

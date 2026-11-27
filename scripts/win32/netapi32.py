"""Build netapi32.dll with the Win32 Netbios() NCB interface (fx-bc-nw3).

Netbios runs each NCB through the kernel NetBIOS-over-TCP engine
(NET_NETBIOS on /dev/net); ASYNCH commands run on a worker thread."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import re
import subprocess
from scripts.win32 import codecs, census
ROOT = Path(__file__).resolve().parents[2]


def build(out, base, flags):
    out = Path(out)
    objects = out / 'netapi32-objects'
    objects.mkdir(parents=True, exist_ok=True)
    libraries = [codecs.import_library(objects, 'kernel32', {
        'CreateThread': 24, 'CloseHandle': 4, 'SetEvent': 4, 'ResetEvent': 4})]
    units = []
    exports = {}
    for source in [*sorted((ROOT/'sdk/win32/netapi32').glob('*.[cS]')), ROOT/'sdk/win32/services/bytes.c']:
        obj = objects/(source.stem+'.obj')
        extra = ['-Wno-unused-command-line-argument'] if source.suffix == '.S' else []
        subprocess.run(['clang', *flags, *extra, '-c', str(source), '-o', str(obj)], check=True)
        units.append(obj)
        nm = subprocess.check_output(['llvm-nm', '--defined-only', str(obj)], text=True)
        exports.update({n: f'_{n}@{a}' for n, a in re.findall(r'\bT _(Netbios)@(\d+)\s*$', nm, re.M)})
    if set(exports) != {'Netbios'}:
        raise SystemExit('netapi32: Netbios export missing')
    definition = objects/'netapi32.def'
    definition.write_text('LIBRARY netapi32.dll\nEXPORTS\n'+''.join(f' {n}={v}\n' for n, v in sorted(exports.items())))
    # The builtin store verifies every DLL's fixed VERSIONINFO (stubs.verify_store).
    rc = objects/'netapi32-version.rc'
    from scripts.win32 import win98_versions, stubs  # fx-inst-sysfacts
    rc.write_text(win98_versions.apply('netapi32.dll', 'LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n'))
    resource = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    image = out/'netapi32.dll'
    subprocess.run(list(map(str, ['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no',
        '/base:'+hex(base), '/timestamp:0', '/incremental:no', '/subsystem:windows,4.0', '/osversion:4.0',
        '/def:'+str(definition), '/out:'+str(image), *units, resource, *libraries])), check=True)
    raw = image.read_bytes()
    return {'name': image.name, 'path': image.name, 'base': base, 'size': census.PE(raw).size,
            'sha256': hashlib.sha256(raw).hexdigest(), 'version': stubs.image_version(raw)}

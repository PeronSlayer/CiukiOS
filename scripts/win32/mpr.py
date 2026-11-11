"""Build the shared-provider MPR DLL; no census placeholder is retained."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import re
import subprocess
from scripts.win32 import codecs, census
ROOT = Path(__file__).resolve().parents[2]


def build(out, base, flags):
    out = Path(out)
    objects = out / 'mpr-objects'
    objects.mkdir(parents=True, exist_ok=True)
    libraries = [codecs.import_library(objects, 'kernel32', {
        'GetProcessHeap': 0, 'HeapAlloc': 12, 'HeapFree': 12, 'Sleep': 4,
        'WideCharToMultiByte': 32, 'MultiByteToWideChar': 24,
        'CreateThread': 24, 'WaitForSingleObject': 8, 'CloseHandle': 4,
        'GetUserDefaultUILanguage': 0,  # fx-l10n: w32/ui_language.h
        'LoadLibraryA': 4, 'GetProcAddress': 8, 'GetLastError': 0}),  # fx-bc-net7 round 4: Capture Printer Port through the spooler
        codecs.import_library(objects, 'user32', {
            'DialogBoxIndirectParamA': 20, 'EndDialog': 8, 'SetPropA': 12,
            'GetPropA': 8, 'RemovePropA': 8, 'SetDlgItemTextA': 12,
            'GetDlgItemTextA': 16, 'SendDlgItemMessageA': 20,
            'CheckDlgButton': 12, 'IsDlgButtonChecked': 8, 'GetDlgItem': 8,
            'EnableWindow': 8, 'PostMessageA': 16})]
    units = []
    exports = {}
    for source in [*sorted((ROOT/'sdk/win32/mpr').glob('*.[cS]')),
                   ROOT/'sdk/win32/services/bytes.c', ROOT/'sdk/win32/shell/strings.c',
                   ROOT/'sdk/win32/services/stack.S']:
        obj = objects/(source.stem+'.obj')
        extra = ['-Wno-unused-command-line-argument'] if source.suffix == '.S' else []
        subprocess.run(['clang', *flags, *extra, '-c', str(source), '-o', str(obj)], check=True)
        units.append(obj)
        nm = subprocess.check_output(['llvm-nm', '--defined-only', str(obj)], text=True)
        exports.update({n: f'_{n}@{a}' for n, a in re.findall(r'\bT _(WNet\w+)@(\d+)\s*$', nm, re.M)})
    definition = objects/'mpr.def'
    definition.write_text('LIBRARY mpr.dll\nEXPORTS\n'+''.join(f' {n}={v}\n' for n,v in sorted(exports.items())))
    # The builtin store verifies every DLL's fixed VERSIONINFO (stubs.verify_store).
    rc = objects/'mpr-version.rc'
    rc.write_text('LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n')
    resource = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    image = out/'mpr.dll'
    subprocess.run(list(map(str, ['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no',
        '/base:'+hex(base), '/timestamp:0', '/incremental:no', '/subsystem:windows,4.0', '/osversion:4.0',
        '/def:'+str(definition), '/out:'+str(image), *units, resource, *libraries])), check=True)
    raw = image.read_bytes()
    return {'name': image.name, 'path': image.name, 'base': base, 'size': census.PE(raw).size,
            'sha256': hashlib.sha256(raw).hexdigest(), 'version': [0, 0, 0, 0]}

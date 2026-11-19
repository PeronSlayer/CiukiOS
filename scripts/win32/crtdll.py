"""CRTDLL.DLL: the Windows 98 C runtime DLL as forwarders to the reused MSVCRT (fx-inst-engines).

Windows 98 ships CRTDLL.DLL beside MSVCRT.DLL; MinGW programs of the late
1990s import it (census 2026-11-19: the Ghost Installer package unpacker
`unpack.dll`, `[win32] load CRTDLL.DLL missing-export:_fdopen`, then "Cannot
prepare main package"). The census placeholder exported 17 non-returning
stubs. Wine 10.0 builds dlls/crtdll from the msvcrt sources with -D_CRTDLL,
so every export CRTDLL shares with MSVCRT is the same implementation; here it
is a forwarder to the qualified reused Wine msvcrt.dll (config/wine-upper.json)
or, where Wine's crtdll.spec names one, to KERNEL32. The pinned specs are
tests/host/win32/wine_specs/dlls/{crtdll,msvcrt}/*.spec (config/wine-pin.json).
The CRTDLL-only entries are sdk/win32/crtdll/crtdll.c; Wine's `stub` entries
stay absent.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import json
import re
import subprocess
from scripts.win32 import census, codecs, stubs, win98_versions

ROOT = Path(__file__).resolve().parents[2]
SPECS = ROOT / 'tests/host/win32/wine_specs/dlls'
# The CRTDLL-only exports and their implementation in crtdll.c (DATA for variables).
OWN = {'__GetMainArgs': 'crtdll_GetMainArgs', '_matherr': 'crtdll_matherr', '_strdec': 'crtdll_strdec',
       '_strinc': 'crtdll_strinc', '_strnextc': 'crtdll_strnextc', '_strninc': 'crtdll_strninc',
       '_strspnp': 'crtdll_strspnp', '_basemajor_dll': 'crtdll_basemajor DATA',
       '_baseminor_dll': 'crtdll_baseminor DATA', '_cpumode_dll': 'crtdll_cpumode DATA',
       '_osmode_dll': 'crtdll_osmode DATA'}
_ENTRY = re.compile(r'@\s+(cdecl|stdcall|extern|stub|varargs)\s+((?:-\S+\s+)*)([^\s(]+)(\([^)]*\))?\s*(\S+)?')


def _spec(name):
    path = SPECS / name / (name + '.spec')
    pin = json.loads((ROOT / 'config/wine-pin.json').read_text())
    entry = next(v for k, v in pin.items() if isinstance(v, dict) and 'dlls/%s/%s.spec' % (name, name) in v)
    digest = entry['dlls/%s/%s.spec' % (name, name)]['sha256']
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(str(path) + ' does not match config/wine-pin.json')
    for line in path.read_text().splitlines():
        m = _ENTRY.match(line.strip())
        if not m:
            continue
        flags = m.group(2)
        arch = re.search(r'-arch=(\S+)', flags)
        if arch and not {'i386', 'win32'}.intersection(arch.group(1).split(',')):
            continue
        yield m.group(1), m.group(3), m.group(5)


def exports():
    """{export: forward target 'dll.name' or crtdll.c symbol}, from the pinned Wine 10.0 specs."""
    internal = {}
    for kind, name, impl in _spec('msvcrt'):
        if kind != 'stub':
            internal.setdefault(impl or name, []).append((name, kind != 'extern'))
    msvcrt = {name for values in internal.values() for name, _ in values}
    table = {}
    for kind, name, impl in _spec('crtdll'):
        if kind == 'stub':
            continue
        if name in OWN:
            table[name] = OWN[name]
            continue
        if impl and '.' in impl:
            table[name] = impl                      # e.g. __threadid -> kernel32.GetCurrentThreadId
            continue
        function = kind != 'extern'
        target = next((n for n, f in internal.get(impl or name, []) if f == function), None)
        if target is None and (impl is None or impl.startswith('__intrinsic')) and name in msvcrt:
            target = name
        if target is None:
            raise ValueError('crtdll export without a msvcrt implementation or own code: ' + name)
        table[name] = 'msvcrt.' + target
    return table


def build(out, base, flags):
    out = Path(out)
    objects = out / 'crtdll-objects'
    objects.mkdir(parents=True, exist_ok=True)
    libraries = [codecs.import_library(objects, 'kernel32', {'GetVersion': 0}),
                 codecs.import_library(objects, 'msvcrt', {'__getmainargs': None})]
    obj = objects / 'crtdll.obj'
    subprocess.run(['clang', *flags, '-c', str(ROOT / 'sdk/win32/crtdll/crtdll.c'), '-o', str(obj)], check=True)
    definition = objects / 'crtdll.def'
    definition.write_text('LIBRARY crtdll.dll\nEXPORTS\n' + ''.join(
        ' %s=%s\n' % (name, target) for name, target in sorted(exports().items())))
    rc = objects / 'crtdll-version.rc'
    rc.write_text(win98_versions.apply('crtdll.dll',
        'LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\n'
        'FILEOS 0x40004\nFILETYPE 2\nBEGIN\n BLOCK "StringFileInfo"\n BEGIN\n  BLOCK "040904E4"\n  BEGIN\n'
        '   VALUE "FileDescription", "CiukiOS C runtime (CRTDLL)\\0"\n   VALUE "FileVersion", "0.0.0.0\\0"\n'
        '   VALUE "ProductName", "CiukiOS\\0"\n   VALUE "ProductVersion", "0.0.0.0\\0"\n  END\n END\n'
        ' BLOCK "VarFileInfo"\n BEGIN\n  VALUE "Translation", 0x409, 1252\n END\nEND\n'))
    resource = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    image = out / 'crtdll.dll'
    subprocess.run(list(map(str, ['lld-link', '/machine:x86', '/dll', '/entry:crtdll_main@12', '/nodefaultlib',
        '/safeseh:no', '/base:' + hex(base), '/timestamp:0', '/incremental:no', '/subsystem:windows,4.0',
        '/osversion:4.0', '/def:' + str(definition), '/out:' + str(image), obj, *libraries, resource])), check=True)
    raw = image.read_bytes()
    return {'name': image.name, 'path': image.name, 'base': base, 'size': census.PE(raw).size,
            'sha256': hashlib.sha256(raw).hexdigest(), 'version': stubs.image_version(raw)}

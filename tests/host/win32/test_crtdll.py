"""fx-inst-engines: CRTDLL.DLL as forwarders to the reused MSVCRT plus the CRTDLL-only entries.

The census placeholder exported 17 non-returning stubs; the Ghost Installer package unpacker (a MinGW
unpack.dll) imports _fdopen and 19 other CRTDLL functions, failed to load ("missing-export:_fdopen") and the
setup ended in "Cannot prepare main package". Wine 10.0 builds crtdll from the msvcrt sources (-D_CRTDLL).
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import crtdll  # noqa: E402

OUT = ROOT / 'build/host/win32/crtdll'
FLAGS = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
         '-fno-omit-frame-pointer', '-mno-sse', '-mno-sse2', '-mno-mmx', '-O1', '-Wall', '-Wextra', '-Werror',
         '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include')]
# The CRTDLL imports of the Ghost Installer 3.x/4.x unpack.dll (MinGW), all needed for it to load.
UNPACK_IMPORTS = ('_fdopen _lseek _open _open_osfhandle _read _stricmp _write fclose free _cexit malloc memchr printf '
                  'raise setbuf strcat strcpy strncpy strrchr _close').split()


def pe_exports(path):
    text = subprocess.check_output(['llvm-objdump', '-p', str(path)], text=True)
    table = text.split('Export Table:', 1)[1] if 'Export Table:' in text else ''
    return {m.group(1): m.group(2) for m in re.finditer(
        r'^\s+\d+\s+(?:0x[0-9a-f]+\s+)?(\S+)(?:\s+\(forwarded to (\S+)\))?$', table, re.M)}


class CrtdllTests(unittest.TestCase):
    def test_export_table_follows_the_pinned_wine_specs(self):
        table = crtdll.exports()
        spec = (ROOT / 'tests/host/win32/wine_specs/dlls/crtdll/crtdll.spec').read_text()
        named = {name for kind, flags, name in re.findall(r'^@\s+(cdecl|extern|stdcall|varargs)\s+((?:-\S+\s+)*)([^\s(]+)',
                                                           spec, re.M) if 'win64' not in flags and 'arm' not in flags
                 and 'x86_64' not in flags}
        self.assertEqual(set(table), named)
        self.assertEqual(len(table), 514)
        for name in UNPACK_IMPORTS:
            self.assertIn(name, table)
        self.assertEqual(table['_fdopen'], 'msvcrt._fdopen')
        self.assertEqual(table['_iob'], 'msvcrt._iob')
        self.assertEqual(table['_HUGE_dll'], 'msvcrt._HUGE')
        self.assertEqual(table['_daylight_dll'], 'msvcrt._daylight')      # the variable, not the __daylight function
        self.assertEqual(table['_baseversion_dll'], 'msvcrt._osver')      # Wine crtdll.spec
        self.assertEqual(table['__threadid'], 'kernel32.GetCurrentThreadId')
        self.assertEqual(table['__GetMainArgs'], 'crtdll_GetMainArgs')
        self.assertNotIn('_getsystime', table)                            # a Wine stub stays absent

    def test_built_image_forwards_and_implements(self):
        OUT.mkdir(parents=True, exist_ok=True)
        record = crtdll.build(OUT, 0x7a000000, FLAGS)
        self.assertEqual(record['version'], [4, 0, 1183, 1])
        exports = pe_exports(OUT / 'crtdll.dll')
        self.assertEqual(len(exports), 514)
        self.assertEqual(exports['_fdopen'], 'msvcrt._fdopen')
        self.assertEqual(exports['__threadhandle'], 'kernel32.GetCurrentThread')
        for own in crtdll.OWN:
            self.assertIsNone(exports[own], own)
        imports = re.findall(r'DLL Name: (\S+)', subprocess.check_output(['llvm-objdump', '-p', str(OUT / 'crtdll.dll')],
                                                                         text=True))
        self.assertEqual(sorted(imports), ['kernel32.dll', 'msvcrt.dll'])

    def test_forward_targets_exist_in_the_reused_msvcrt(self):
        from tests.host.win32.wine import test_wine_upper as upper
        saved = upper.BUILD
        upper.BUILD = Path(os.environ.get('CIUKI_IS5_UPPER', upper.BUILD))   # as test_is5boot: another worktree's
        self.addCleanup(setattr, upper, 'BUILD', saved)
        msvcrt = upper.BUILD / 'pe/msvcrt.dll'
        if not msvcrt.is_file() or not upper.local_build_matches():
            self.skipTest('qualified reused msvcrt.dll absent')
        names = set(pe_exports(msvcrt))
        missing = [t for t in crtdll.exports().values() if t.startswith('msvcrt.') and t[7:] not in names]
        self.assertEqual(missing, [])

    def test_core_store_carries_the_forwarder_dll(self):
        """Fails on the census placeholder (17 stub exports, no _fdopen)."""
        store = ROOT / 'build/apps/win32/builtin-store.json'
        if not store.is_file():
            self.skipTest('core outputs absent: python3 scripts/win32/builtins.py')
        entry = next(d for d in json.loads(store.read_text())['dlls'] if d['name'] == 'crtdll.dll')
        exports = pe_exports(store.parent / entry['path'])
        self.assertEqual(exports.get('_fdopen'), 'msvcrt._fdopen')
        self.assertGreaterEqual(len(exports), 514)

    def test_ghost_installer_imports_resolve_in_the_core_store(self):
        """The imports the Ghost Installer 3.7 setup chain lacked on CiukiOS: unpack.dll's CRTDLL _fdopen (and 19
        more), GIShell.exe's USER32 LoadKeyboardLayoutA and URLMON security/zone manager factories. Each was a
        loader refusal (missing-export) before."""
        store = ROOT / 'build/apps/win32/builtin-store.json'
        if not store.is_file():
            self.skipTest('core outputs absent: python3 scripts/win32/builtins.py')
        rows = {d['name']: d for d in json.loads(store.read_text())['dlls']}
        needed = {'crtdll.dll': UNPACK_IMPORTS, 'user32.dll': ['LoadKeyboardLayoutA', 'LoadKeyboardLayoutW'],
                  'urlmon.dll': ['CoInternetCreateSecurityManager', 'CoInternetCreateZoneManager']}
        for dll, names in needed.items():
            exports = pe_exports(store.parent / rows[dll]['path'])
            self.assertEqual([n for n in names if n not in exports], [], dll)

    def test_urlmon_stub_keeps_every_media_entry(self):
        """fx-inst-engines round 3: the generated URLMON stub exports Ghost Installer's factories and the Flash
        control's entries together (a merge left two 'urlmon.dll' keys in upper_dlls.MEDIA_STUBS and the later one
        silently dropped the factories; GIShell.exe failed to load again)."""
        from scripts.win32 import upper_dlls
        _, definition, _, _ = upper_dlls.absent_stub_sources('urlmon.dll')
        for name in ('CoInternetCreateSecurityManager', 'CoInternetCreateZoneManager',
                     'HlinkSimpleNavigateToMoniker', 'RegisterBindStatusCallback'):
            self.assertIn('    ' + name + '=', definition)

    def test_own_entries_on_the_host(self):
        OUT.mkdir(parents=True, exist_ok=True)
        program = OUT / 'own'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-ignored-attributes',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        str(ROOT / 'tests/host/win32/crtdll_test.c'), '-o', str(program)], check=True)
        result = subprocess.run([str(program)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS crtdll own entries', result.stdout)


if __name__ == '__main__':
    unittest.main()

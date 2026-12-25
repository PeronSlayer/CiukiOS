"""fx-w32exports: Windows 98 SE export coverage of the CiukiOS system DLLs.

* the host behaviour model of the new KERNEL32/ADVAPI32/WINMM functions;
* the obligation tables (scripts/win32/win98_exports.py) against the frozen
  Windows 98 SE lists (config/win98-exports.json) and the Wine 10.0 ABI;
* the built builtin store: every Windows 98 SE KERNEL32/ADVAPI32 name and
  ordinal-only export, FlushInstructionCache and the Visual Basic 5 runtime's
  USER32 imports, the DirectX 5 DSETUP ordinals;
* the import-closure tool on synthetic PEs (missing name, missing ordinal,
  wrong ordinal identity, broken forwarder, app-local precedence);
* the msvcrt.dll names the GL and Glide module links may import: only what
  the 32-bit Wine msvcrt.dll exports (fx-fixa);
* the guard: every PE of the canonical image (build/f0/ciukios.img, or
  CIUKIOS_W32_CLOSURE_IMAGE) and of the private media when present
  (legacy/local/worms-cd, legacy/local/win32-play, build/downloads/win32;
  CIUKIOS_W32_MAIN_MEDIA=1 also reads them from the main checkout) has no
  unresolved import of a CiukiOS system DLL.

The store build takes about 90 s; set CIUKIOS_W32_STORE to reuse a built
store directory instead. Never runs QEMU.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from scripts.win32 import census, import_closure, stub_signatures, win98_exports  # noqa: E402

WIN98 = json.loads((ROOT / 'config/win98-exports.json').read_text())['dlls']
OUT = ROOT / 'build/host/win32/w32exports'


def exports(path):
    rows = census.inspect(Path(path).read_bytes())['exports']
    return {n for r in rows for n in r['names']}, {r['ordinal']: r for r in rows}


class BehaviourModel(unittest.TestCase):
    def test_windows98_functions_host_model(self):
        OUT.mkdir(parents=True, exist_ok=True)
        program = OUT / 'win98-exports'
        sources = ['tests/host/win32/win98_exports_test.c', 'sdk/win32/kernel32/win98.c',
                   'sdk/win32/advapi32/trustee.c', 'sdk/win32/audio/compat98.c', 'sdk/win32/audio/mmio.c']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        *[str(ROOT / s) for s in sources], '-o', str(program)], check=True)
        result = subprocess.run([program], capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-w32exports Windows 98 exports', result.stdout)
        self.assertIn('exit 3', result.stdout)  # FatalExit ends the process with its code


class ObligationTables(unittest.TestCase):
    def test_typed_stubs_have_an_abi(self):
        for dll, table in win98_exports.REQUIRED.items():
            for name, convention in table.items():
                if convention in (None, win98_exports.IMPL) or dll == 'user32.dll':
                    continue
                sig = stub_signatures.signature(dll, name)
                self.assertIsNotNone(sig, dll + '!' + name)
                self.assertEqual(sig['convention'], convention, dll + '!' + name)

    def test_flushinstructioncache_is_an_obligation(self):
        # The upd7 refusal: MSVBVM50.DLL imports KERNEL32!FlushInstructionCache.
        self.assertEqual(win98_exports.KERNEL32['FlushInstructionCache'], win98_exports.IMPL)
        self.assertIn('FlushInstructionCache', WIN98['kernel32.dll']['names'])

    def test_frozen_tables_are_consistent(self):
        # Every frozen DLL: unique names, ordinals unique and equal to the name list, ordinal-only slots
        # not shared with a name, every obligation a member of the frozen table or an importer-proven name.
        for dll in ('user32.dll', 'gdi32.dll', 'winmm.dll'):
            row = WIN98[dll]
            self.assertEqual(sorted(row['ordinals']), sorted(row['names']), dll)
            numbers = list(row['ordinals'].values()) + list(row['ordinal_only'].values())
            self.assertEqual(len(numbers), len(set(numbers)), dll)
            self.assertEqual(win98_exports.pins(dll), row['ordinals'])
            self.assertEqual(win98_exports.unnamed(dll), sorted(row['ordinal_only'].values()))
        # The 2026-11-17 cross-check that justifies the source: the same dump reproduces Chappell's
        # KERNEL32 4.10 name list but for four names (see docs/validation/fx-gap61-w32exports.md).
        self.assertGreater(len(WIN98['user32.dll']['names']), 600)
        self.assertIn('GetCursorInfo', WIN98['user32.dll']['names'])
        self.assertEqual(WIN98['winmm.dll']['ordinals']['PlaySoundA'], 2)

    def test_aliases_name_frozen_exports(self):
        for dll, table in win98_exports.ALIASES.items():
            for alias in table:
                self.assertIn(alias, WIN98[dll]['names'], dll + '!' + alias)
                self.assertNotIn(alias, win98_exports.REQUIRED[dll])  # implemented by alias, not a stub

    def test_ordinal_only_kernel32_exports_are_pinned(self):
        pins = win98_exports.KERNEL32_ORDINALS
        self.assertEqual(sorted(pins.values()), sorted(WIN98['kernel32.dll']['ordinal_only'].values()))
        self.assertEqual(pins['_EnterSysLevel'], 97)
        self.assertEqual(len(set(pins.values())), len(pins))


@unittest.skipUnless(os.environ.get('CIUKIOS_W32_STORE') or not os.environ.get('CIUKIOS_SKIP_STORE'),
                     'store build skipped')
class BuiltStore(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        given = os.environ.get('CIUKIOS_W32_STORE')
        if given:
            cls.store = Path(given)
            return
        from scripts.win32 import builtins
        cls.temp = tempfile.TemporaryDirectory(prefix='w32exports-', dir=OUT.parent if OUT.parent.is_dir() else None)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.store = Path(cls.temp.name) / 'store'
        log = Path(cls.temp.name) / 'build.log'
        with open(log, 'w') as stream:
            old = os.dup(1), os.dup(2)
            os.dup2(stream.fileno(), 1)
            os.dup2(stream.fileno(), 2)
            try:
                builtins.build(cls.store)
            finally:
                os.dup2(old[0], 1)
                os.dup2(old[1], 2)

    def test_windows98_export_tables_complete(self):
        # The inventory: every frozen Windows 98 SE name of KERNEL32, ADVAPI32, USER32, GDI32 and WINMM must
        # be exported by the built DLL, and ordinal-only slots must exist without a name.
        for dll in ('kernel32.dll', 'advapi32.dll', 'user32.dll', 'gdi32.dll', 'winmm.dll'):
            names, ordinals = exports(self.store / dll)
            self.assertEqual(sorted(set(WIN98[dll]['names']) - names), [], dll)
            for name, ordinal in WIN98[dll]['ordinal_only'].items():
                self.assertIn(ordinal, ordinals, f'{dll} #{ordinal} ({name})')
                self.assertEqual(ordinals[ordinal]['names'], [], f'{dll} #{ordinal} must be ordinal-only')

    def test_windows98_ordinals_of_user32_gdi32_winmm(self):
        # fx-gap61 g61w32r3: ordinal imports bind by number, so every named export of the three DLLs sits at
        # its Windows 98 SE ordinal (config/win98-exports.json, export directories of the real DLLs).
        for dll in ('user32.dll', 'gdi32.dll', 'winmm.dll'):
            _, ordinals = exports(self.store / dll)
            wrong = [f'{n}@{o} (found {ordinals.get(o, {}).get("names")})'
                     for n, o in WIN98[dll]['ordinals'].items() if n not in ordinals.get(o, {}).get('names', [])]
            self.assertEqual(wrong, [], dll)

    def test_reported_and_media_imports_exported(self):
        names, _ = exports(self.store / 'kernel32.dll')
        self.assertIn('FlushInstructionCache', names)
        self.assertTrue({'OpenMutexA', 'InterlockedExchangeAdd', 'AddAtomA', 'lstrcpy'} <= names)
        user, _ = exports(self.store / 'user32.dll')
        self.assertTrue({'AttachThreadInput', 'DdeAbandonTransaction', 'DdePostAdvise',
                         'DdeQueryConvInfo', 'DdeSetUserHandle'} <= user)  # MSVBVM50.DLL
        winmm, _ = exports(self.store / 'winmm.dll')
        self.assertTrue({'mmioWrite', 'mmioCreateChunk', 'auxGetDevCapsA', 'mixerGetDevCapsA'} <= winmm)
        ddraw, _ = exports(self.store / 'ddraw.dll')
        self.assertTrue(win98_exports.implemented('ddraw.dll') <= ddraw)
        gdi, _ = exports(self.store / 'gdi32.dll')
        self.assertIn('SetObjectOwner', gdi)
        # fx-wormsauto: the Flash Player ActiveX control's static URLMON imports
        urlmon, _ = exports(self.store / 'urlmon.dll')
        self.assertTrue({'RegisterBindStatusCallback', 'HlinkSimpleNavigateToMoniker', 'CreateURLMoniker'} <= urlmon)

    def test_dsetup_directx5_ordinals(self):
        for dll in ('dsetup.dll', 'dsetup32.dll'):
            _, ordinals = exports(self.store / dll)
            for name, ordinal in win98_exports.DSETUP_ORDINALS.items():
                self.assertEqual(ordinals[ordinal]['names'], [name], f'{dll} #{ordinal}')


class ClosureTool(unittest.TestCase):
    """Synthetic system DLLs and an importer, built with clang/lld-link."""

    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='closure-', dir=OUT)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.root = Path(cls.temp.name)

    def dll(self, folder, name, definition):
        folder.mkdir(parents=True, exist_ok=True)
        source = folder / (name + '.c')
        source.write_text('int __attribute__((stdcall)) f0(void){return 0;}\n'
                          'int __attribute__((stdcall)) f1(void){return 1;}\n')
        obj = folder / (name + '.obj')
        subprocess.run(['clang', '--target=i686-pc-windows-msvc', '-ffreestanding', '-c', str(source),
                        '-o', str(obj)], check=True)
        (folder / (name + '.def')).write_text(f'LIBRARY {name}\nEXPORTS\n' + definition)
        subprocess.run(['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no',
                        '/def:' + str(folder / (name + '.def')), '/out:' + str(folder / name), str(obj)],
                       check=True, capture_output=True)

    def importer(self, folder, imports):
        folder.mkdir(parents=True, exist_ok=True)
        libraries, calls = [], []
        for dll, symbols in imports.items():
            definition = folder / (dll + '.imp.def')
            definition.write_text(f'LIBRARY {dll}\nEXPORTS\n' + ''.join(
                f' {s}@0 @{s[3:]} NONAME\n' if s.startswith('ord') else f' {s}@0\n' for s in symbols))
            library = folder / (dll + '.lib')
            subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
            libraries.append(str(library))
            calls += symbols
        source = folder / 'app.c'
        source.write_text(''.join(f'__declspec(dllimport) int __attribute__((stdcall)) {s}(void);\n' for s in calls) +
                          'int __attribute__((stdcall)) entry(void){return ' +
                          '+'.join(f'{s}()' for s in calls) + ';}\n')
        subprocess.run(['clang', '--target=i686-pc-windows-msvc', '-ffreestanding', '-c', str(source),
                        '-o', str(folder / 'app.obj')], check=True)
        subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                        '/subsystem:console', '/out:' + str(folder / 'app.exe'), str(folder / 'app.obj'),
                        *libraries], check=True, capture_output=True)

    def closure(self, system, media):
        c = import_closure.Closure()
        import_closure.from_directory(c, system, system=True)
        import_closure.from_directory(c, media)
        return c.run()

    def test_defects_are_reported(self):
        system, media = self.root / 'bad-system', self.root / 'bad-media'
        self.dll(system, 'ntdll.dll', ' Present=_f0@0\n')
        # #97 carries a name where Windows 98 binds the ordinal-only _EnterSysLevel.
        self.dll(system, 'kernel32.dll', ' FlushInstructionCache=_f0@0\n FindFirstFileW=_f1@0 @97\n'
                                         ' Fwd=ntdll.Absent\n')
        self.dll(media, 'local.dll', ' LocalOnly=_f0@0\n')
        self.importer(media, {'kernel32.dll': ['FlushInstructionCache', 'Missing', 'ord97', 'ord500', 'Fwd'],
                              'local.dll': ['LocalOnly']})
        result = self.closure(system, media)
        bad = {r['symbol']: r['detail'] for r in result['unresolved'] if r['supported']}
        self.assertEqual(sorted(bad), ['#500', '#97', 'Fwd', 'Missing'])
        self.assertIn('Windows binds _EnterSysLevel', bad['#97'])
        self.assertIn('ntdll.dll!Absent', bad['Fwd'])
        self.assertNotIn('FlushInstructionCache', bad)
        self.assertEqual(import_closure.main(['--system', str(system), '--media', str(media),
                                              '--supported-only']), 1)

    def test_complete_system_passes(self):
        system, media = self.root / 'good-system', self.root / 'good-media'
        self.dll(system, 'ntdll.dll', ' Present=_f0@0\n')
        self.dll(system, 'kernel32.dll', ' FlushInstructionCache=_f0@0\n _EnterSysLevel=_f1@0 @97 NONAME\n'
                                         ' Missing=_f1@0\n Ordinal500=_f1@0 @500 NONAME\n Fwd=ntdll.Present\n')
        self.importer(media, {'kernel32.dll': ['FlushInstructionCache', 'Missing', 'ord97', 'ord500', 'Fwd']})
        result = self.closure(system, media)
        self.assertEqual([r for r in result['unresolved'] if r['supported']], [])
        self.assertEqual(import_closure.main(['--system', str(system), '--media', str(media)]), 0)


class ModuleCrtAllowList(unittest.TestCase):
    """fx-fixa: the GL and Glide module links (sdk/gallium/profiles.py link_pe, scripts/win32/opengl32.py,
    sdk/voodoo/glide/dll.py) turn an undefined C name into a msvcrt.dll import when
    sdk/mesa/compat-pe/msvcrt-exports.json lists it. The list must therefore be the export table of
    the 32-bit DLL: winebuild leaves out an entry whose -arch flag excludes i386 (`-arch=!i386
    _copysignf`, the float <math.h> family, the win64 time functions)."""

    def test_allow_list_names_only_i386_exports(self):
        import hashlib
        from scripts.win32 import crtdll
        data = json.loads((ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json').read_text())
        spec = ROOT / 'tests/host/win32/wine_specs/dlls/msvcrt/msvcrt.spec'
        self.assertEqual(hashlib.sha256(spec.read_bytes()).hexdigest(), data['source_sha256'])
        i386 = {name for _kind, name, _implementation in crtdll._spec('msvcrt')}
        self.assertIn('_copysign', i386)
        self.assertNotIn('_copysignf', i386)
        self.assertEqual(sorted(set(data['exports']) - i386), [])
        self.assertEqual(len(data['exports']), len(set(data['exports'])))


def guard_media():
    roots = [ROOT, ROOT.parents[1] / 'CiukiOS'] if os.environ.get('CIUKIOS_W32_MAIN_MEDIA') else [ROOT]
    found = []
    for root in roots:
        for relative in ('legacy/local/worms-cd', 'legacy/local/win32-play', 'build/downloads/win32'):
            if (root / relative).is_dir():
                found.append(root / relative)
    return found


class ImageGuard(unittest.TestCase):
    """The import closure of every PE of the canonical image and of the
    private media must not reference a missing export of a supported DLL."""

    def test_image_and_private_media_closure(self):
        image = Path(os.environ.get('CIUKIOS_W32_CLOSURE_IMAGE', ROOT / 'build/f0/ciukios.img'))
        if not image.is_file():
            self.skipTest('no canonical image: ' + str(image))
        c = import_closure.Closure()
        # Optional freshly built system DLLs that take precedence over the
        # image's copies (CIUKIOS_W32_CLOSURE_SYSTEM, os.pathsep-separated).
        for folder in filter(None, os.environ.get('CIUKIOS_W32_CLOSURE_SYSTEM', '').split(os.pathsep)):
            import_closure.from_directory(c, folder, system=True)
        import_closure.from_image(c, str(image))
        for media in guard_media():
            import_closure.from_directory(c, media)
        result = c.run()
        bad = [f"{r['dll']}!{r['symbol']} ({r['kind']}) in {r['image']}: {r['detail']}"
               for r in result['unresolved'] if r['supported']]
        self.assertEqual(bad, [], '\n'.join(bad[:80]))


if __name__ == '__main__':
    unittest.main()

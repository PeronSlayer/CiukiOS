"""Wine Direct3D candidate compilation/audit and real GL prerequisite gates.

The rendering fixtures use real D3D COM devices. Compilation and prerequisite
tests cannot substitute for a successful fixture execution (see validation).
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import os
import copy
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

from scripts.win32 import census, wine_d3d as d3d, wine_upper as wu

ROOT = d3d.ROOT
HERE = Path(__file__).resolve().parent


class RecipeTests(unittest.TestCase):
    def test_local_upper_rows_use_actual_checked_candidate_bytes(self):
        path = wu.CACHE / 'build.json'
        if not path.is_file(): self.skipTest('local upper providers unavailable')
        record = json.loads(path.read_text())
        row, = d3d.local_upper_rows(names=('msvcrt.dll',))
        self.assertEqual(row[2:5], (record['dlls']['msvcrt.dll']['sha256'],
            record['dlls']['msvcrt.dll']['base'], record['dlls']['msvcrt.dll']['size_of_image']))
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host/win32') as temp:
            temp = Path(temp); (temp / 'pe').mkdir()
            shutil.copyfile(wu.CACHE / 'pe/msvcrt.dll', temp / 'pe/msvcrt.dll')
            record['dlls']['msvcrt.dll']['sha256'] = '0' * 64
            (temp / 'build.json').write_text(json.dumps(record))
            with self.assertRaisesRegex(ValueError, 'differs from its build record'):
                d3d.local_upper_rows(temp, ('msvcrt.dll',))

    def test_bundled_notices_match_pinned_archive(self):
        source = ROOT / 'build/external/wine-10.0'
        if not source.is_dir():
            self.skipTest('pinned Wine archive not staged')
        for original, retained in (
                ('libs/vkd3d/AUTHORS', 'vkd3d-AUTHORS.txt'),
                ('libs/vkd3d/COPYING', 'vkd3d-COPYING.txt'),
                ('libs/musl/COPYRIGHT', 'musl-COPYRIGHT.txt')):
            self.assertEqual((source / original).read_bytes(), (ROOT / 'third_party/wine' / retained).read_bytes())

    def test_build_refuses_to_replace_the_qualified_upper_cache(self):
        with self.assertRaisesRegex(ValueError, 'separate from the qualified upper cache'):
            d3d.build(wu.CACHE)

    def test_duplicate_external_in_real_coff_archives_is_refused(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for library in ('vkd3d', 'musl'):
                directory = root / f'libs/{library}/i386-windows'
                directory.mkdir(parents=True)
                source = directory / 'collision.c'
                source.write_text('int collision(void) { return 1; }\n')
                obj = source.with_suffix('.o')
                subprocess.run(['clang', '--target=i686-windows', '-c', str(source), '-o', str(obj)], check=True)
                subprocess.run(['llvm-ar', 'rcs', str(directory / f'lib{library}.a'), str(obj)], check=True)
            with self.assertRaisesRegex(ValueError, 'duplicate static-library symbol: _collision'):
                d3d.symbol_audit(root)

    def test_reproduction_rejects_changed_pe_bytes_and_missing_symbol_audit(self):
        path = d3d.OUTPUT / 'build.json'
        if not path.is_file():
            self.skipTest('real Wine Direct3D candidate build unavailable')
        result = json.loads(path.read_text())
        d3d.check_reproduction(result, copy.deepcopy(result))
        for name in result['dlls']:
            changed = copy.deepcopy(result)
            changed['dlls'][name]['sha256'] = '0' * 64
            with self.assertRaisesRegex(ValueError, 'did not reproduce'):
                d3d.check_reproduction(result, changed)
        changed = copy.deepcopy(result)
        changed.pop('symbol_audit')
        with self.assertRaisesRegex(ValueError, 'symbol audit'):
            d3d.check_reproduction(result, changed)

    def test_pinned_adapter_requirements_and_candidate_region(self):
        source = ROOT / 'build/external/wine-10.0/dlls/wined3d/adapter_gl.c'
        if not source.is_file():
            self.skipTest('pinned Wine archive not staged')
        requirements = d3d.gl_requirements(source)
        self.assertEqual(requirements['glsl'], [1, 20])
        self.assertEqual(requirements['extensions'], [
            'GL_ARB_fragment_shader', 'GL_ARB_shading_language_100',
            'GL_ARB_vertex_shader', 'GL_EXT_framebuffer_object'])
        upper = json.loads(wu.RECORD.read_text())
        self.assertGreaterEqual(d3d.BASE, max(r['base'] + r['size_of_image'] for r in upper['dlls'].values()))
        self.assertEqual(d3d.LIMIT, 0x76000000)  # existing OPENGL32 starts here

    def test_candidate_build_is_pinned_and_never_qualified(self):
        path = d3d.OUTPUT / 'build.json'
        if not path.is_file():
            self.skipTest('run build-wine-dlls.sh --d3d-build first')
        record = json.loads(path.read_text())
        self.assertEqual(record['wine_commit'], json.loads((ROOT / 'config/wine-pin.json').read_text())['commit'])
        self.assertEqual(set(record['dlls']), {n + '.dll' for n in d3d.MODULES})
        for name, row in record['dlls'].items():
            image = d3d.OUTPUT / 'pe' / name
            self.assertEqual(wu.sha(image), row['sha256'])
            self.assertFalse(row['qualified'])
            self.assertEqual(row['license'], 'LGPL-2.1-or-later')
            pe = census.PE(image.read_bytes())  # validates i386/PE32
            imports = {r['dll'].lower() for r in pe.imports()}
            self.assertNotIn('ucrtbase.dll', imports)
            self.assertNotIn('kernelbase.dll', imports)
            self.assertNotIn(name, wu.QUALIFIED)
        self.assertEqual(record['symbol_audit']['duplicates'], [])
        self.assertGreater(record['symbol_audit']['strong_external_symbols'], 0)


class FixtureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not (d3d.OUTPUT / 'build.json').is_file():
            raise unittest.SkipTest('real Wine Direct3D candidate build unavailable')
        cls.fixtures = d3d.fixtures()

    def test_i386_fixtures_and_core_imports(self):
        self.assertTrue((d3d.OUTPUT / 'fixtures/abi.obj').is_file())
        self.assertEqual(set(self.fixtures), {f'd3d{v}{s}.exe' for v in (7,8,9) for s in ('-device','-linear')})
        for name, row in self.fixtures.items():
            pe = census.PE((d3d.OUTPUT / 'fixtures' / name).read_bytes())
            self.assertFalse(pe.flags & 0x2000)
            self.assertEqual(pe.base, 0x400000)
            self.assertEqual({r['dll'].lower() for r in row['imports']}, {'kernel32.dll', 'user32.dll', 'gdi32.dll'})
            self.assertEqual(row['expected_rgb_checksum'], d3d.expected_checksum())
            for item in row['imports']:
                path = wu.CORE_DIR / item['dll'].lower()
                if path.is_file():
                    names = {n for e in census.PE(path.read_bytes()).exports() for n in e['names']}
                    self.assertFalse(set(item['symbols']) - names, item)


class NativeRenderingTests(unittest.TestCase):
    """Actual Wine COM -> WineD3D -> CiukiOS GL/GDI, compiled as native C.

    This functional tier never executes PE32 or substitutes system GL. The
    separate --sanitize runner instruments Wine and GL with ASan/UBSan and
    retains its leak scanner. Native C is not PE32 calling-convention evidence.
    """
    @classmethod
    def setUpClass(cls):
        from .native_build import SOURCE, build_runner
        if not (SOURCE / 'dlls/wined3d/Makefile.in').is_file():
            # A missing build product, as in the class above: provision with
            # bash scripts/win32/build-wine-dlls.sh --d3d-build (pinned Wine 10.0).
            raise unittest.SkipTest('pinned Wine Direct3D sources unavailable (' + str(SOURCE) + ')')
        cls.binary = build_runner()

    def route(self, version, route):
        result = subprocess.run([str(self.binary), f'--wined3d-native-{version}-{route}'],
            capture_output=True, text=True, timeout=120)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        checksum = f'{d3d.expected_checksum():08x}'
        self.assertIn(f'checksum={checksum} after={checksum} presented={checksum}', result.stdout)
        self.assertIn(f'PASS native Wine D3D{version} route=', result.stdout)
        if route == 'savage':
            self.assertRegex(result.stdout, r'WINE_SAVAGE draws=[1-9][0-9]* mmio_writes=[1-9][0-9]*')

    def test_d3d7_software(self): self.route(7, 'software')
    def test_d3d8_software(self): self.route(8, 'software')
    def test_d3d9_software(self): self.route(9, 'software')
    def test_d3d7_savage(self): self.route(7, 'savage')
    def test_d3d8_savage(self): self.route(8, 'savage')
    def test_d3d9_savage(self): self.route(9, 'savage')

    def test_review_regressions(self):
        for version in (8, 9):
            for case in ('geometry', 'alpha', 'npot', 'states', 'texture-stage', 'flat', 'fill',
                         *(['bias'] if version == 9 else [])):
                with self.subTest(version=version, case=case):
                    result = subprocess.run([str(self.binary), f'--wined3d-native-{version}-software'],
                        env={**os.environ, 'CIUKI_D3D_CHECK': case}, capture_output=True, text=True, timeout=120)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn('PASS fixed-function', result.stdout)


class ArrayTests(unittest.TestCase):
    def test_exact_patched_growth_helper(self):
        source = d3d.OUTPUT / 'source/dlls/wined3d/utils.c'
        if not source.is_file():
            self.skipTest('run the candidate build to apply the recorded patch')
        text = source.read_text()
        start = text.index('BOOL wined3d_array_reserve(')
        end = text.index('\n}\n', start) + 3
        out = ROOT / 'build/host/win32/d3d'
        out.mkdir(parents=True, exist_ok=True)
        (out / 'array_reserve.inc').write_text(text[start:end])
        binary = out / 'array'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(out), str(HERE / 'array.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=60)


class GLPrerequisiteTests(unittest.TestCase):
    # These are the unchanged modern GLSL-adapter requirements; the separate
    # fixed-function adapter is exercised through NativeRenderingTests.
    @classmethod
    def setUpClass(cls):
        from tests.host.win32.gl.test_gl import GLTests
        GLTests.build(sanitize=True, extra_sources=[HERE / 'gl_gate.c'],
                      extra_flags=['-DW32_WINE_D3D_GATE'])
        cls.binary = GLTests.binary

    def check_route(self, route):
        result = subprocess.run([str(self.binary), '--wined3d-' + route],
                                capture_output=True, text=True, timeout=120)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('GL_GATE blocked=shader-fbo-glsl120 route=', result.stdout)
        self.assertIn('PASS GL depth transfers:', result.stdout)
        for name in ('ARB_fragment_shader', 'ARB_shading_language_100',
                     'ARB_vertex_shader', 'EXT_framebuffer_object'):
            self.assertIn('GL_REQUIREMENT GL_' + name + ' present=0', result.stdout)

    def test_software(self):
        self.check_route('software')

    def test_savage_model(self):
        self.check_route('savage')


class RuntimeTests(unittest.TestCase):
    def setUp(self):
        if not (wu.CORE_DIR / 'builtin-store.json').is_file() or not (d3d.OUTPUT / 'build.json').is_file():
            self.skipTest('build the CiukiOS core builtins and Wine Direct3D candidates first')
        self.build = json.loads((d3d.OUTPUT / 'build.json').read_text())

    def test_all_eager_imports_resolve_without_required_w21_stubs(self):
        audit = d3d.audit()
        self.assertTrue(audit['import_closure_passed'], audit['missing'])
        self.assertEqual(audit['missing'], [])
        # Thread naming is optional and ignored by Wine's worker startup.
        # Display, wait and clip dependencies must never be W21 bindings.
        self.assertTrue(all(row.get('symbol', row.get('name')) == 'SetThreadDescription'
                            for row in audit['w21_bound']), audit['w21_bound'])

    def rows(self, ntdll=None):
        from tests.host.win32.wine import test_wine_upper as harness
        rows = harness.store_rows(json.loads((wu.CORE_DIR / 'builtin-store.json').read_text()), [], ntdll)
        candidates = {m + '.dll' for m in d3d.MODULES}
        rows = [r for r in rows if r[0] not in candidates and r[0] not in wu.QUALIFIED]
        rows += d3d.local_upper_rows()
        rows += [(name, str(d3d.OUTPUT / 'pe' / name), r['sha256'], r['base'],
                  r['size_of_image'], [0, 0, 0, 0]) for name, r in self.build['dlls'].items()]
        return rows

    def test_production_loader_binding_and_cleanup(self):
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.wine import test_wine_upper as harness
        audit = d3d.audit()
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host/win32') as directory:
            directory = Path(directory)
            names = [m + '.dll' for m in d3d.MODULES]
            (directory / 'upper_store.h').write_text(harness.store_header('upper_store', self.rows()) +
                    'static const char *const upper_names[] = {' + ','.join(json.dumps(n) for n in names) + '};\n')
            main = directory / 'main.c'
            main.write_bytes((ROOT / 'tests/host/win32/wine/upper_adapter.c').read_bytes())
            program = adapter.build_model(directory / 'model', main)
            result = subprocess.run([program], capture_output=True, text=True, timeout=120)
        (d3d.OUTPUT / 'h0-load.txt').write_text(result.stdout + result.stderr)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = [l.split() for l in result.stdout.splitlines() if l.startswith('RESULT ')]
        self.assertEqual(len(lines), 4)
        self.assertIn('resources released', result.stdout)
        # This checks the audit against the real loader. A refused DLL is
        # recorded as refused and never turned into rendering evidence.
        if audit['import_closure_passed']:
            self.assertTrue(all(l[2] == 'OK' for l in lines), lines)
        else:
            self.assertTrue(any(l[2] == 'FAIL' for l in lines), lines)

    def test_real_d3d8_and_d3d9_device_draw_present(self):
        from scripts.win32 import upper_fixture
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.installers import host_services
        from tests.host.win32.wine import test_wine_upper as harness
        d3d.fixtures()
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host/win32') as directory:
            directory = Path(directory)
            main = directory / 'upper_h1.c'
            main.write_bytes((ROOT / 'tests/host/win32/wine/upper_h1.c').read_bytes())
            (directory / 'h1_shared.h').write_bytes((ROOT / 'tests/host/win32/wine/h1_shared.h').read_bytes())
            ntdll = harness.build_h1_ntdll(directory / 'ntdll')
            (directory / 'upper_h1_store.h').write_text(harness.store_header('h1_store', self.rows(ntdll)))
            (directory / 'upper_fixture_src.h').write_text('#include "' +
                    str(ROOT / 'src/probes/win32_upper/exercise.c') + '"\n')
            (directory / 'upper_table.h').write_text(upper_fixture.table_header(upper_fixture.staged_table()))
            services = ROOT / 'tests/host/win32/installers'
            program = adapter.build(directory / 'core', main, windows=False,
                    extra_sources=[services / 'h1_services.c', services / 'h1_game.c'],
                    extra_flags=['-DH1_INSTALLERS', '-I' + str(services)])
            harness.require_h1_sandbox(self, program)  # Only actual pre-PE confinement failures may skip.
            library, _, _ = host_services.build_bridge(directory / 'services')
            for version in (7, 8, 9):
                with self.subTest(version=version):
                    image = d3d.OUTPUT / 'fixtures' / f'd3d{version}-device.exe'
                    service = host_services.Services(directory / f'root-{version}', library, program)
                    target = service.root / 'C/D3d' / image.name
                    target.parent.mkdir(parents=True)
                    shutil.copyfile(image, target)
                    guest = 'C:\\D3d\\' + image.name
                    try:
                        child = service.start_adapter(['game-exec', guest, '"' + guest + '"'],
                                                      'Direct3D fixture', cwd='C:\\D3d')
                        code, output = child.finish(120)
                    finally:
                        service.close()
                    (d3d.OUTPUT / f'd3d{version}-runtime.txt').write_text(output)
                    print(output, end='')
                    self.assertEqual(code, 0, output)
                    checksum = f'{d3d.expected_checksum():08x}'
                    stage = 'present' if version == 7 else 'reset'
                    self.assertIn(f'PASS D3D{version} stage={stage} hr=00000000 checksum={checksum} after={checksum} presented={checksum}', output)
                    self.assertIn('TERMINATE 0', output)


if __name__ == '__main__':
    unittest.main()

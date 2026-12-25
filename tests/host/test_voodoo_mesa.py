#!/usr/bin/env python3
"""fx-voodoo12: the GL provider of the 3dfx Voodoo Graphics / Voodoo2
add-in boards (sdk/voodoo/mesa: the complete Mesa 6.2.1 core with fxMesa,
round 3 lead decision) and opengl32's selection of it.

1. vendored: third_party/mesa-6.2.1 byte for byte (SHA256SUMS, every file
   listed, UPSTREAM.json the same list, nothing modified); the build reads
   the upstream lists (src/mesa/sources) and compiles no adapted unit.
2. core: CORE_SOURCES + COMMON_DRIVER_SOURCES compile for the host (-m32)
   and PE profiles, one archive member per unit.
3. frontend: the cm_* frontend compiles with -Werror for both chips and both
   profiles and defines exactly the boundary opengl32's module.c resolves.
4. modules: ciukigl-voodoo1.dll (Glide3x sst1) and ciukigl-voodoo2.dll
   (Glide3x cvg) link as PE DLLs (sdk/gallium/profiles.py link_pe); each
   exports exactly the 26 cm_* names and imports only msvcrt.dll and
   kernel32.dll.
5. triangle: Mesa 6.2.1's 3dfx driver on the host model
   (tests/host/voodoo_mesa_test.c, ASan+UBSan): fullscreen, windowed and
   refused-relay sessions on both chips, the GL strings and the limits
   WineD3D reads; one process per scenario.
6. selection: the production WGL front end with fake primary and board
   modules (tests/host/voodoo_wgl_test.c), one process per scenario.
7. pe-wine: the two PE DLLs loaded by name under the host's Wine
   (tests/host/voodoo_mesa_pe_wine.c) render one full-screen frame on the
   kernel owner and the chip model linked into the program (skipped without
   wine).
8. registry (fx-voodoo12 round 4): the Display page's refresh, gamma and
   VSync reach the real module stack through cm_display.registry
   (tests/host/voodoo_mesa_registry_test.c, ASan+UBSan): the Voodoo2 OPEN
   rate, CLUT and swap command follow the 3dfx keys in Glide's order after
   the environment; Voodoo Graphics' Glide never asks (upstream sst1 has no
   registry reader); one process per scenario.
--ubsan: the UBSan tier of the WGL test. Outputs go to
build/host/voodoo-mesa-test and are deleted after a passing run
(CIUKI_KEEP_VOODOO_MESA keeps them)."""
from pathlib import Path
import hashlib
import json
import os
import re
import runpy
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
MESA = ROOT / 'third_party/mesa-6.2.1'
OUT = ROOT / 'build/host/voodoo-mesa-test'
VOODOO = ROOT / 'src/kernel/drivers/video/voodoo'
UBSAN = '--ubsan' in sys.argv
if UBSAN:
    sys.argv.remove('--ubsan')
recipe = runpy.run_path(str(ROOT / 'sdk/voodoo/mesa/build.py'))
# fx-tdfxfin Part 11: the kernel's trapped-LFB path for the i386 sessions
trap = runpy.run_path(str(ROOT / 'tests/host/user_trap_build.py'))
ARCHIVE_SHA256 = 'ba7b9cdbde5856c265d7b74bcbda49a24462b7917c49c520c127b1282e9b8fbb'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
# The upstream Glide units' UBSan exclusions (tests/host/test_voodoo_glide.py GLIDE_SAN).
GLIDE_SAN = ['-fno-sanitize=shift,bounds,alignment']
# Mesa 6.2.1's own per-context leaks, upstream code unchanged: fxDDTexDel
# (drivers/glide/fxddtex.c:457-474) returns before _mesa_delete_texture_object
# for objects without driver data, which the core's default and proxy texture
# objects are (main/context.c:877 alloc_shared_state, main/texstate.c:
# 3123-3135 alloc_proxy_textures); _tnl_free_vertices (tnl/t_vertex.c:1283-1290)
# does not free the C code generator's buffer (tnl/t_vertex_c.c:258). 6768
# bytes per context, measured; every other allocation stays checked.
LSAN_SUPPRESSIONS = 'leak:alloc_shared_state\nleak:alloc_proxy_textures\nleak:_tnl_init_c_codegen\n'


def module_exports():
    text = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
    block = re.search(r'static const char \*const exports\[\] = \{(.*?)\};', text, re.S).group(1)
    return sorted(re.findall(r'"(cm_\w+)"', block))


def run(cmd, **kw):
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if p.returncode:
        raise AssertionError('command failed (%d): %s\n%s%s' % (p.returncode, ' '.join(map(str, cmd[:6])) + ' ...',
                                                                 p.stdout[-4000:], p.stderr[-6000:]))
    return p


class VoodooMesa(unittest.TestCase):
    def test_1_vendored(self):
        lines = (MESA / 'SHA256SUMS').read_text().splitlines()
        listed = {}
        for line in lines:
            digest, name = line.split('  ', 1)
            self.assertEqual(hashlib.sha256((MESA / name).read_bytes()).hexdigest(), digest, name)
            listed[name] = digest
        self.assertEqual([line.split('  ', 1)[1] for line in lines], sorted(listed))
        files = {p.relative_to(MESA).as_posix() for p in MESA.rglob('*') if p.is_file()}
        self.assertEqual(files - {'SHA256SUMS', 'UPSTREAM.json', 'NOTICE.txt'}, set(listed))
        upstream = json.loads((MESA / 'UPSTREAM.json').read_text())
        self.assertEqual(upstream['files'], listed)
        self.assertEqual(upstream['modified'], [])
        self.assertEqual(upstream['archive_sha256'], ARCHIVE_SHA256)
        self.assertEqual(upstream['url'], 'https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.2.1.tar.gz')
        # every unit the recipe compiles is vendored, none is adapted
        units = recipe['core_sources']() + recipe['fx_sources']()
        for unit in units:
            self.assertIn(unit.relative_to(MESA).as_posix(), listed)
        self.assertEqual(len([p for p in listed if p.startswith('src/mesa/drivers/glide/')]), 17)
        print(f'vendored: {len(listed)} files verified, {len(units)} units compiled as they are', flush=True)

    def test_2_core(self):
        for profile in ('host', 'pe'):
            archives = recipe['build'](OUT / profile, profile, (), False, 4, False)
            core = archives['core']
            units = len(recipe['core_sources']())
            members = run(['llvm-ar', 't', core]).stdout.split()
            self.assertEqual(len(members), units)
            print(f'core {profile}: {units} units -> {core.name}', flush=True)

    def test_3_frontend(self):
        want = module_exports()
        self.assertEqual(len(want), 26)
        for profile in ('host', 'pe'):
            for chip in ('sst1', 'cvg'):
                obj = OUT / f'frontend-{profile}-{chip}.o'
                obj.parent.mkdir(parents=True, exist_ok=True)
                run(['clang', *recipe['frontend_flags'](profile, chip), '-c', ROOT / 'sdk/voodoo/mesa/frontend.c',
                     '-o', obj])
                names = run(['llvm-nm', '--defined-only', '--extern-only', '--format=just-symbols', obj]).stdout.split()
                # PE: the i386 leading underscore; the MinGW target's
                # .refptr.* COMDAT stubs (auto-import pointers to data such as
                # _glapi_Context) are link-local, not definitions.
                names = sorted(n.lstrip('_') if profile == 'pe' else n for n in names if not n.startswith('.refptr.'))
                self.assertEqual(names, want, (profile, chip))
        print('frontend: sst1/cvg x host/pe compile with -Werror, exports = module.c exports (26)', flush=True)

    def test_4_modules(self):
        want = module_exports()
        folder = OUT / 'pe'
        archives = recipe['build'](folder, 'pe', ('sst1', 'cvg'), False, 4, True)
        for chip, (name, device, _) in recipe['CHIPS'].items():
            glide = recipe['glide_archive'](folder, 'pe', chip)
            # ini.c includes its reusable original-source implementation.
            # Check every external it defines against all companion libraries;
            # archive extraction must not conceal a duplicate definition.
            members = [archives['core'], archives['fx-' + chip], archives['glue-' + chip], glide]
            symbols = run(['llvm-nm', '--defined-only', '--extern-only', '--format=posix', *members]).stdout
            names = re.findall(r'^_?(cg_ini_\w+|cm_voodoo_ini_\w+|cm_voodoo_sst1_getenv)\s+[A-Z]\s', symbols, re.M)
            want_ini = ('cg_ini_parse', 'cg_ini_destroy', 'cg_ini_get', 'cg_ini_source', 'cg_ini_detect', 'cg_ini_run',
                        'cg_ini_has_dac', 'cg_ini_manufacturer', 'cg_ini_device',
                        'cg_ini_hardware_detect', 'cg_ini_hardware_default_detect',
                        'cg_ini_hardware_default_program', 'cg_ini_hardware_run',
                        'cm_voodoo_ini_get', 'cm_voodoo_ini_reset', 'cm_voodoo_ini_configuration')
            self.assertEqual(sorted(names), sorted(want_ini + (('cm_voodoo_sst1_getenv',) if chip == 'sst1' else ())),
                             (chip, names))
            print(f'{chip}: nm original INI external symbols each defined once across Mesa core/fx/glue/Glide archives', flush=True)
            dll = recipe['link_pe'](folder, chip, archives, [glide])
            self.assertEqual(dll.name, name + '.dll')
            exports = run(['llvm-readobj', '--coff-exports', dll]).stdout
            names = sorted(re.findall(r'Name: (\S+)', exports))
            self.assertEqual(names, want, chip)
            imports = run(['llvm-readobj', '--coff-imports', dll]).stdout
            self.assertEqual(sorted(set(re.findall(r'Name: (\S+\.dll)', imports))), ['kernel32.dll', 'msvcrt.dll'])
            print(f'module {dll.name}: {dll.stat().st_size} bytes, {len(names)} cm_* exports, imports msvcrt/kernel32',
                  flush=True)

    def _triangle_binary(self, chip):
        folder = OUT / 'host'
        archives = recipe['build'](folder, 'host', (chip,), True, 4, True)
        glide = recipe['glide_archive'](folder, 'host', chip, 4, True, GLIDE_SAN)
        objs = []
        for name in ('voodoo_owner.c', 'voodoo_verify.c', 'voodoo_hw.c'):
            obj = folder / f'k_{chip}_{Path(name).stem}.o'
            run(['clang', '-m32', '-O1', '-g', *SAN, '-std=c17', '-D_DEFAULT_SOURCE', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-parameter', '-I', ROOT, '-I', ROOT / 'src/kernel/include', '-c', VOODOO / name, '-o', obj])
            objs.append(obj)
        objs += trap['objects'](folder, SAN, f'trap_{chip}_')       # fx-tdfxfin Part 11: the trapped LFB
        test = folder / f'voodoo_mesa_test_{chip}.o'
        run(['clang', '-m32', '-O1', '-g', *SAN, '-std=gnu17', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-function', '-Wno-missing-field-initializers', '-isystem', MESA / 'include',
             '-I', ROOT / 'sdk/mesa', '-I', ROOT / 'sdk/voodoo/glide', '-I', VOODOO, '-I', ROOT / 'src/kernel/include',
             '-I', ROOT / 'tests/host', f'-DCIUKI_VOODOO_CHIP_DEVICE={recipe["CHIPS"][chip][1]}',
             '-c', ROOT / 'tests/host/voodoo_mesa_test.c', '-o', test])
        binary = folder / f'voodoo_mesa_test_{chip}'
        run(['clang', '-m32', *SAN, test, *objs, '-Wl,--start-group', archives['glue-' + chip],
             archives['fx-' + chip], archives['core'], glide, '-Wl,--end-group', '-lm', '-lpthread', '-o', binary])
        return binary

    def test_4a_host_registry_fixture_builds(self):
        # Compiling/linking is supported in the sandbox. Never hide a
        # broken host recipe behind the i386 runtime skip below.
        for chip in ('sst1', 'cvg'):
            binary = self._registry_binary(chip)
            self.assertTrue(binary.is_file())
            print(chip + ': complete i386 registry fixture compiled/linked; no adapter execution', flush=True)

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 Mesa sessions: lead reruns outside sandbox")
    def test_5_triangle(self):
        suppressions = OUT / 'lsan-mesa621.supp'
        suppressions.parent.mkdir(parents=True, exist_ok=True)
        suppressions.write_text(LSAN_SUPPRESSIONS)
        # The slow unwinder: Mesa's units keep no frame pointer, and the
        # suppressions match frames below _mesa_malloc.
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:abort_on_error=0:fast_unwind_on_malloc=0',
                   LSAN_OPTIONS='suppressions=' + str(suppressions) + ':print_suppressions=0',
                   UBSAN_OPTIONS='print_stacktrace=1')
        for chip in ('sst1', 'cvg'):
            binary = self._triangle_binary(chip)
            for scenario in ('fullscreen', 'windowed', 'refused'):
                p = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env, timeout=600)
                sys.stderr.write(p.stderr[-3000:])
                self.assertEqual(p.returncode, 0, f'{chip} {scenario}:\n{p.stdout[-2000:]}{p.stderr[-6000:]}')
                self.assertIn(f'voodoo-mesa {chip} {scenario}: PASS', p.stderr)
                if scenario == 'fullscreen':
                    strings = dict(line.split(' ', 1) for line in p.stdout.splitlines() if line.startswith('GL_'))
                    self.assertEqual(strings['GL_VERSION'], '1.2 Mesa 6.2.1')
                    self.assertEqual(strings['GL_VENDOR'], 'Brian Paul')
                    self.assertEqual(strings['GL_RENDERER'],
                                     'Mesa Glide v0.62 ' + ('Voodoo2' if chip == 'cvg' else 'Voodoo Graphics'))
                    for line in ('GL_VENDOR', 'GL_RENDERER', 'GL_VERSION', 'GL_MAX_TEXTURE_SIZE',
                                 'GL_MAX_TEXTURE_UNITS_ARB'):
                        print(f'  {chip} {line} {strings[line]}', flush=True)

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 PE execution: lead reruns outside sandbox")
    def test_7_pe_wine(self):
        """The PE modules under the host's Wine (tests/host/voodoo_mesa_pe_wine.c):
        loaded by name, the cm_* boundary resolved with GetProcAddress, one
        full-screen frame on the kernel owner and the chip model linked into
        the program. Skipped without wine."""
        wine = shutil.which('wine')
        if not wine:
            self.skipTest('no wine on this host')
        profiles = recipe['_profiles']()
        folder = OUT / 'pe'
        archives = recipe['build'](folder, 'pe', ('sst1', 'cvg'), False, 4, True)
        flags = ['clang', '-std=gnu17', '-O1', *recipe['target_flags']('pe'), '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-function', '-Wno-missing-field-initializers', '-Wno-unused-parameter',
                 '-isystem', MESA / 'include', '-I', ROOT / 'sdk/mesa', '-I', ROOT / 'tests/host', '-I', VOODOO,
                 '-I', ROOT / 'src/kernel/include', '-I', ROOT]
        prefix = OUT / 'wine-prefix'
        prefix.mkdir(parents=True, exist_ok=True)
        env = {k: v for k, v in os.environ.items() if k not in ('DISPLAY', 'WAYLAND_DISPLAY')}
        env.update(WINEPREFIX=str(prefix), WINEDEBUG='-all', WINEDLLOVERRIDES='mscoree,mshtml=', FX_GLIDE_NO_SPLASH='1')
        allowed = set(json.loads(profiles.MSVCRT_EXPORTS.read_text())['exports'])
        try:
            for chip, (name, device, _) in recipe['CHIPS'].items():
                dll = recipe['link_pe'](folder, chip, archives, [recipe['glide_archive'](folder, 'pe', chip)])
                stage = folder / ('wine-' + chip)
                stage.mkdir(exist_ok=True)
                objs = []
                for src in (ROOT / 'tests/host/voodoo_mesa_pe_wine.c', VOODOO / 'voodoo_owner.c',
                            VOODOO / 'voodoo_verify.c', VOODOO / 'voodoo_hw.c', ROOT / 'sdk/gallium/platform/pe_math.c'):
                    obj = stage / (src.stem + '.obj')
                    extra = ['-Wno-#warnings'] if src.parent.name == 'platform' else []
                    # voodoo_hw.c compiles the original INI interpreter in its
                    # kernel view (third_party/glide3x/ciuki/ini.c includes
                    # ciuki/kernel.h, Linux errno numbers) inside this Win32
                    # test program, whose CRT headers (Wine msvcrt errno.h)
                    # number ENOSYS differently; the kernel unit keeps its own.
                    if src.name == 'voodoo_hw.c':
                        extra = ['-Wno-macro-redefined']
                    run(flags + extra + [f'-DCIUKI_VOODOO_CHIP_DEVICE={device}', '-c', src, '-o', obj])
                    objs.append(obj)
                crt = sorted(n for n in profiles._undefined_imports(objs) if '@' not in n and n in allowed)
                msvcrt = profiles.import_library(stage, 'msvcrt', crt)
                kernel32 = profiles.import_library(stage, 'kernel32', ['LoadLibraryA@4', 'GetProcAddress@8',
                                                                       'FreeLibrary@4', 'ExitProcess@4'])
                exe = stage / f'voodoo-mesa-{chip}.exe'
                run(['lld-link', '-lldmingw', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                     '/subsystem:console,4.0', '/out:' + str(exe), *objs, msvcrt, kernel32])
                shutil.copy2(dll, stage / dll.name)
                p = subprocess.run([wine, exe.name], cwd=stage, env=env, capture_output=True, text=True, timeout=600)
                lines = p.stdout.splitlines()
                print('\n'.join('  wine: ' + line for line in lines if line.startswith(('FAIL', 'GL_RENDERER', 'GL_VERSION',
                                                                                         'MODEL', 'voodoo-mesa-pe'))),
                      flush=True)
                self.assertEqual(p.returncode, 0, p.stdout[-3000:] + p.stderr[-2000:])
                self.assertIn(f'voodoo-mesa-pe {dll.name}: PASS', lines)
                self.assertFalse([line for line in lines if line.startswith('FAIL')])
        finally:
            subprocess.run(['wineserver', '-k'], env=env, capture_output=True)

    def test_6_selection(self):
        from scripts.win32 import gdi32
        tiny = runpy.run_path(str(ROOT / 'sdk/libgl/build.py'))
        san = 'undefined' if UBSAN else 'address,undefined'
        small = tiny['host_tinygl'](sanitize=not UBSAN)
        flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + san,
                 '-fno-sanitize-recover=undefined', '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                 '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/libgl/vendor/include'),
                 '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host')]
        units = [ROOT / 'tests/host/voodoo_wgl_test.c']
        units += sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('voodoo_wgl_test' + ('-ubsan' if UBSAN else ''))
        subprocess.run(['clang', *flags, *map(str, units), str(small), '-lm', '-pthread', '-o', str(binary)], check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
        for scenario in ('fullscreen', 'refused-relay', 'windowed', 'window-env', 'window-reg', 'disable',
                         'precedence', 'glide-key-first', 'voodoo2-key', 'noboard', 'refusal', 'voodoo1',
                         'd3d-caps-first', 'registry-reader'):
            r = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env)
            sys.stdout.write(r.stdout[-400:])
            self.assertEqual(r.returncode, 0, scenario + ':\n' + r.stdout[-2000:] + r.stderr[-4000:])

    def _registry_binary(self, chip):
        """The module stack of _triangle_binary with the round-4 registry
        test (its own objects, the same archives)."""
        folder = OUT / 'host'
        archives = recipe['build'](folder, 'host', (chip,), True, 4, True)
        glide = recipe['glide_archive'](folder, 'host', chip, 4, True, GLIDE_SAN)
        objs = []
        for name in ('voodoo_owner.c', 'voodoo_verify.c', 'voodoo_hw.c'):
            obj = folder / f'reg_{chip}_{Path(name).stem}.o'
            run(['clang', '-m32', '-O1', '-g', *SAN, '-std=c17', '-D_DEFAULT_SOURCE', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-parameter', '-I', ROOT, '-I', ROOT / 'src/kernel/include', '-c', VOODOO / name, '-o', obj])
            objs.append(obj)
        objs += trap['objects'](folder, SAN, f'trap_reg_{chip}_')   # fx-tdfxfin Part 11: the trapped LFB
        test = folder / f'voodoo_mesa_registry_test_{chip}.o'
        run(['clang', '-m32', '-O1', '-g', *SAN, '-std=gnu17', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-function', '-Wno-missing-field-initializers', '-isystem', MESA / 'include',
             '-I', ROOT / 'sdk/mesa', '-I', ROOT / 'sdk/voodoo/glide', '-I', VOODOO, '-I', ROOT / 'src/kernel/include',
             '-I', ROOT / 'tests/host', f'-DCIUKI_VOODOO_CHIP_DEVICE={recipe["CHIPS"][chip][1]}',
             '-c', ROOT / 'tests/host/voodoo_mesa_registry_test.c', '-o', test])
        binary = folder / f'voodoo_mesa_registry_test_{chip}'
        run(['clang', '-m32', *SAN, test, *objs, '-Wl,--start-group', archives['glue-' + chip],
             archives['fx-' + chip], archives['core'], glide, '-Wl,--end-group', '-lm', '-lpthread', '-o', binary])
        return binary

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 Mesa registry sessions: lead reruns outside sandbox")
    def test_8_registry(self):
        suppressions = OUT / 'lsan-mesa621.supp'
        suppressions.parent.mkdir(parents=True, exist_ok=True)
        suppressions.write_text(LSAN_SUPPRESSIONS)
        base = {k: v for k, v in os.environ.items()
                if not k.startswith(('SSTV2_', 'SST_', 'FX_GLIDE_', 'MESA_FX_', 'MESA_GLX_FX'))}
        env = dict(base, ASAN_OPTIONS='detect_leaks=1:abort_on_error=0:fast_unwind_on_malloc=0',
                   LSAN_OPTIONS='suppressions=' + str(suppressions) + ':print_suppressions=0',
                   UBSAN_OPTIONS='print_stacktrace=1')
        for chip, scenarios in (('cvg', ('page', 'default', 'keys', 'environment', 'none')), ('sst1', ('sst1',))):
            binary = self._registry_binary(chip)
            for scenario in scenarios:
                p = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env, timeout=600)
                sys.stderr.write(p.stderr[-1500:])
                self.assertEqual(p.returncode, 0, f'{chip} {scenario}:\n{p.stdout[-2000:]}{p.stderr[-6000:]}')
                self.assertIn(f'voodoo-mesa-registry {chip} {scenario}: PASS', p.stderr)

    @classmethod
    def tearDownClass(cls):
        if os.environ.get('CIUKI_KEEP_VOODOO_MESA') is None:
            shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    unittest.main(verbosity=2)

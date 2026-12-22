#!/usr/bin/env python3
"""fx-voodoo12 round 2: the Glide3x sst1/cvg client builds (sdk/voodoo/glide).

1. Recipe: both Makefile.linux still list the objects and defines the recipe
   relies on; the listed patches apply exactly (patch --fuzz=0) to the
   vendored bytes, whose hashes match third_party/glide3x/SHA256SUMS.
2. Host sessions: each chip's client build (-m32, ASan+UBSan), linked with
   the kernel owner (voodoo_owner.c, voodoo_verify.c, voodoo_hw.c) and the
   chip model, runs tests/host/voodoo_glide_test.c (fullscreen, windowed,
   Glide's splash; round 3: every LFB lock type, "locks", and the Voodoo2
   control panel's settings, "env"; one process per scenario, as Glide
   keeps its detection per process). Round 3: the Glide2x builds (g2-sst1,
   g2-cvg) run tests/host/voodoo_glide2_test.c (the Glide 2 API of
   glide2x.dll) the same way.
3. PE: every unit of the four builds compiles for the module target
   (--target=i686-pc-windows-msvc, the PE profile of sdk/mesa/build.py);
   the glue also with the CiukiOS SDK compiler (ciuki-cc -Werror).
4. Round 3: glide2x.dll and glide3x.dll for Glide games (dll.py): link,
   export table, imports, front stubs. Round 4: the per-chip DLLs import
   user32/gdi32 for the window copy, and their grSstWinOpen, grBufferSwap and
   grSstWinClose exports resolve to window.c's wrappers (linker map).
5. Round 4: the window copy of the Glide game DLLs (window.c): each of the
   four builds runs tests/host/voodoo_glide_window_test.c (relay refused at
   open, revoked during the session, released by the program).
6. Round 5 (item 6): the chip model's fog, trilinear filtering, texture
   layout, LOD dither and LFB pixel pipeline, exact on both chips
   (tests/host/voodoo_model_test.c, test_7_model) and through Glide (the
   "pipeline" scenario of the Glide3x sessions).
7. fx-tdfxfin Part 11: the sessions link the kernel's trapped-LFB path
   (tests/host/user_trap_build.py): the LFB aperture of the board window is
   PROT_NONE and every access through grLfbLock's pointer is executed by
   src/kernel/vm/user_trap.c through the owner, as the kernel does.
Outputs go to build/host/voodoo-glide and are deleted after a passing run.
"""
from pathlib import Path
import hashlib
import json
import re
import importlib.util
import os
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/voodoo-glide'
CIUKI_CC = Path('/home/peronslayer/Desktop/CiukiOS/build/tools/ciuki-sdk/bin/ciuki-cc')


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


recipe = _load('voodoo_glide_recipe', ROOT / 'sdk/voodoo/glide/recipe.py')
# fx-tdfxfin Part 11: the kernel's trapped-LFB path for the i386 sessions
trap = _load('user_trap_build', ROOT / 'tests/host/user_trap_build.py')
VOODOO = ROOT / 'src/kernel/drivers/video/voodoo'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
# The vendored Glide units keep two upstream idioms the UBSan tier would
# stop on: `1 << 31` in int (cvg distrip.c:284 grVertexLayout, and others),
# and sst1 gglide.c:2101 (_grRebuildDataList) reading dataList[curTriSize - 1]
# with curTriSize 0, an intra-object read of the member before the array
# (its result only decides whether a packer-workaround entry is added).
# fx-tdfxfin Part 11: and sst1 glfb.c:953 (grLfbReadRegion, an odd source x)
# copies 32-bit words to a destination advanced by one halfword, an access
# x86 performs (Intel SDM Vol. 1 4.1.1) and C calls misaligned.
# The bytes stay unchanged; ASan still covers every real out-of-object
# access, and the glue, the test and the kernel units keep the full checks.
GLIDE_SAN = ['-fno-sanitize=shift,bounds,alignment']


def _run(cmd, **kw):
    p = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if p.returncode:
        raise AssertionError('command failed (%d): %s\n%s%s' % (p.returncode, ' '.join(map(str, cmd[:6])) + ' ...',
                                                                 p.stdout[-4000:], p.stderr[-6000:]))
    return p


class VoodooGlide(unittest.TestCase):
    def test_1_recipe_and_patches(self):
        recipe.check(ROOT)
        sums = {}
        for line in (ROOT / 'third_party/glide3x/SHA256SUMS').read_text().splitlines():
            digest, name = line.split(None, 1)
            sums[name.lstrip('*')] = digest
        for rel in recipe.PATCHES:
            data = (ROOT / 'third_party/glide3x' / rel).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), sums[rel], rel)
        patched = recipe.patched(ROOT)
        for rel in recipe.PATCHES:
            text = (patched / rel).read_text(encoding='latin-1')
            self.assertRegex(text.split('\n', 1)[0], r'^/\* CiukiOS listed change, (?:2026-11-2[56]|2026-12-21)(?:, revised 2026-12-21)? ', rel)
            self.assertIn('section 3.2(d)', text.split('*/', 1)[0])
            self.assertIn('CIUKI_GLIDE_SEAM', text)
        for chip in recipe.GLIDE_SRC:
            for source in recipe.sources(ROOT, chip):
                self.assertTrue(source.is_file(), source)
            for rel in recipe.REPLACED[chip]:
                self.assertFalse(any(s.stem == rel.rsplit('/', 1)[1] and 'init' in s.parts for s in recipe.sources(ROOT, chip)))

    def _build(self, chip, test='voodoo_glide_test.c', extra=()):
        out = OUT / ('host-' + chip)
        out.mkdir(parents=True, exist_ok=True)
        base = ['clang', '-m32', '-O1', '-g', '-std=gnu17', *SAN]
        objs = []
        for source in recipe.sources(ROOT, chip):
            obj = out / (source.stem + '.o')
            upstream = source.parent != ROOT / 'sdk/voodoo/glide'
            _run(base + ['-fno-strict-aliasing'] + (GLIDE_SAN if upstream else []) + recipe.flags(ROOT, chip, source) +
                 ['-c', str(source), '-o', str(obj)])
            objs.append(obj)
        for name in extra:              # round 4: glue units of the game DLLs only (window.c), full warnings
            source = ROOT / 'sdk/voodoo/glide' / name
            obj = out / (source.stem + '.o')
            _run(base + ['-fno-strict-aliasing', '-Wall', '-Wextra', '-Werror', '-include',
                         str(ROOT / 'sdk/voodoo/glide/platform.h'), *recipe.includes(ROOT, chip), *recipe.defines(chip),
                         '-c', str(source), '-o', str(obj)])
            objs.append(obj)
        kernel = ['-std=c17', '-D_DEFAULT_SOURCE', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                  '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include')]
        for name in ('voodoo_owner.c', 'voodoo_verify.c', 'voodoo_hw.c'):
            obj = out / ('k_' + Path(name).stem + '.o')
            _run(['clang', '-m32', '-O1', '-g', *SAN, *kernel, '-c', str(VOODOO / name), '-o', str(obj)])
            objs.append(obj)
        objs += trap.objects(out, SAN)
        test_obj = out / (Path(test).stem + '.o')
        _run(base + ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
                     '-Wno-missing-field-initializers', '-include', str(ROOT / 'sdk/voodoo/glide/platform.h'),
                     *recipe.includes(ROOT, chip), *recipe.defines(chip), '-I', str(ROOT / 'tests/host'),
                     '-I', str(ROOT / 'src/kernel/include'),
                     '-c', str(ROOT / 'tests/host' / test), '-o', str(test_obj)])
        binary = out / Path(test).stem
        _run(['clang', '-m32', *SAN, *map(str, objs), str(test_obj), '-lm', '-o', str(binary)])
        return binary

    def _sessions(self, chip):
        if os.environ.get('CIUKI_SKIP_I386') == '1':
            self.skipTest('i386 Glide sessions: lead reruns outside sandbox')
        glide2 = chip.startswith('g2-')
        binary = self._build(chip, 'voodoo_glide2_test.c' if glide2 else 'voodoo_glide_test.c')
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:abort_on_error=0', UBSAN_OPTIONS='print_stacktrace=1')
        scenarios = ('session', 'splash', 'triple') if glide2 else ('fullscreen', 'windowed', 'splash', 'locks', 'env', 'pipeline', 'triple')
        for scenario in scenarios:
            p = _run([str(binary), scenario], env=env, timeout=600)
            sys.stderr.write(p.stderr)
            self.assertIn('voodoo-glide%s %s %s: PASS' % ('2' if glide2 else '', chip, scenario), p.stderr)
        shutil.rmtree(binary.parent, ignore_errors=True)    # keep build/host small between chips

    def test_2_sst1_sessions(self):
        self._sessions('sst1')

    def test_3_cvg_sessions(self):
        self._sessions('cvg')

    def test_3a_glide2_sst1_sessions(self):
        self._sessions('g2-sst1')

    def test_3b_glide2_cvg_sessions(self):
        self._sessions('g2-cvg')

    def test_triple_fixture_compile(self):
        """Compile/link actual original triple callers even without i386 execution."""
        if os.environ.get('CIUKI_SKIP_I386') != '1':
            return  # The complete session gates above already build and execute them.
        for chip in ('sst1', 'cvg', 'g2-sst1', 'g2-cvg'):
            binary = self._build(chip, 'voodoo_glide2_test.c' if chip.startswith('g2-') else 'voodoo_glide_test.c')
            shutil.rmtree(binary.parent, ignore_errors=True)

    def _window(self, chip):
        if os.environ.get('CIUKI_SKIP_I386') == '1':
            self.skipTest('i386 Glide window sessions: lead reruns outside sandbox')
        binary = self._build(chip, 'voodoo_glide_window_test.c', extra=('window.c',))
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:abort_on_error=0', UBSAN_OPTIONS='print_stacktrace=1')
        for scenario in ('refused', 'revoke', 'deactivate'):
            p = _run([str(binary), scenario], env=env, timeout=600)
            sys.stderr.write(p.stderr)
            self.assertIn('voodoo-glide-window %s %s: PASS' % (chip, scenario), p.stderr)
        shutil.rmtree(binary.parent, ignore_errors=True)

    def test_6_window_copy(self):
        """Round 4 point 3: the CiukiOS window copy of the Glide game DLLs."""
        for chip in ('sst1', 'cvg', 'g2-sst1', 'g2-cvg'):
            self._window(chip)

    def test_4_pe_compile(self):
        mesa = _load('mesa_build', ROOT / 'sdk/mesa/build.py')
        cc, pe, env = mesa.compile_flags(pe=True)   # the PE profile, as the h5 Glide units take it
        out = OUT / 'pe'
        out.mkdir(parents=True, exist_ok=True)
        for chip in recipe.GLIDE_SRC:
            for source in recipe.sources(ROOT, chip):
                obj = out / ('%s_%s.o' % (chip, source.stem))
                _run([cc, *pe, '-Wno-error', *recipe.flags(ROOT, chip, source), '-c', str(source), '-o', str(obj)],
                     env=env)
        check = ROOT / 'build/i686check'
        check.mkdir(parents=True, exist_ok=True)
        if CIUKI_CC.is_file():
            for chip in recipe.GLIDE_SRC:
                for name in recipe.GLUE[chip] + ('window.c',):
                    source = ROOT / 'sdk/voodoo/glide' / name
                    _run([str(CIUKI_CC), '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'sdk/sysroot-overlay/include'),
                          '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'apps/desktop'),
                          '-I', str(ROOT / 'apps/libdeskui'), '-I', str(ROOT / 'apps/files'),
                          '-I', str(ROOT / 'sdk/win32/include'), *recipe.flags(ROOT, chip, source),
                          '-c', str(source), '-o', str(check / ('voodoo_glide_%s_%s.o' % (chip, Path(name).stem)))])

    def test_5_glide_dlls(self):
        """glide2x.dll/glide3x.dll for Glide games (sdk/voodoo/glide/dll.py):
        the four per-chip builds and the two front DLLs link; their exports
        are the API's decorated stdcall names (as MSVC's link -dll gives
        3dfx's Makefile.win32 builds), every front export exists in a
        per-chip build with the same stack size, and the imports stay within
        msvcrt.dll (names it exports), kernel32.dll and advapi32.dll."""
        dll = _load('voodoo_glide_dll', ROOT / 'sdk/voodoo/glide/dll.py')
        images, exports = dll.build(OUT / 'dll')

        def table(image, kind):
            out = _run(['llvm-readobj', '--coff-' + kind, str(image)]).stdout
            if kind == 'exports':
                return [l.split(':', 1)[1].strip() for l in out.splitlines() if l.strip().startswith('Name:')]
            dlls, current = {}, None
            for l in out.splitlines():
                l = l.strip()
                if l.startswith('Name:'):
                    current = l.split(':', 1)[1].strip().lower(); dlls[current] = []
                elif l.startswith('Symbol:') and current:
                    dlls[current].append(l.split(':', 1)[1].strip().split()[0])
            return dlls
        msvcrt = set(json.loads((ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json').read_text())['exports'])
        for key, image in images.items():
            self.assertTrue(Path(image).is_file(), image)
            self.assertIn('Machine: IMAGE_FILE_MACHINE_I386', _run(['llvm-readobj', '--file-headers', str(image)]).stdout)
            names = table(image, 'exports')
            self.assertTrue(names and all(re.fullmatch(r'_\w+@\d+', n) for n in names), (key, names[:5]))
            imports = table(image, 'imports')
            allowed = {'msvcrt.dll', 'kernel32.dll', 'advapi32.dll'}
            if key in dll.BUILDS:      # round 4: the window copy (dll.c, window.c)
                allowed |= {'user32.dll', 'gdi32.dll'}
                self.assertIn('StretchDIBits', imports.get('gdi32.dll', []), key)
                self.assertLessEqual(set(imports.get('user32.dll', [])), {n.split('@')[0] for n in dll.USER32}, key)
            self.assertLessEqual(set(imports), allowed, key)
            self.assertLessEqual(set(imports.get('msvcrt.dll', [])), msvcrt, key)
            if key in dll.BUILDS:
                # the wrapped exports resolve to window.c's wrappers (lld-link map)
                rvas = {}
                current = None
                for l in _run(['llvm-readobj', '--coff-exports', str(image)]).stdout.splitlines():
                    l = l.strip()
                    if l.startswith('Name:'):
                        current = l.split(':', 1)[1].strip()
                    elif l.startswith('RVA:') and current:
                        rvas[current] = int(l.split(':', 1)[1], 16)
                base = int(dll.BASE[key], 16)
                symbols = {}
                for l in Path(image).with_suffix('.map').read_text().splitlines():
                    f = l.split()
                    if len(f) >= 3 and re.fullmatch(r'[0-9a-f]{4}:[0-9a-f]{8}', f[0]) and re.fullmatch(r'[0-9a-f]{8,16}', f[2]):
                        symbols[f[1]] = int(f[2], 16) - base
                for api_name, wrapper in dll.WRAPPED.items():
                    hit = [n for n in rvas if re.fullmatch(r'_%s@\d+' % api_name, n)]
                    self.assertEqual(len(hit), 1, (key, api_name))
                    target = '_%s@%s' % (wrapper, hit[0].rsplit('@', 1)[1])
                    self.assertIn(target, symbols, (key, target))
                    self.assertEqual(rvas[hit[0]], symbols[target], (key, hit[0]))
        api = {'glide3x': ('_grGlideInit@0', '_grSstWinOpen@28', '_grDrawTriangle@12', '_grGet@12', '_grGetProcAddress@4',
                           '_grLfbLock@24', '_grVertexLayout@12', '_grBufferSwap@4', '_grTexDownloadMipMap@16'),
               'glide2x': ('_grGlideInit@0', '_grSstQueryHardware@4', '_grSstWinOpen@28', '_grDrawTriangle@12',
                           '_grLfbLock@24', '_grBufferSwap@4', '_grTexDownloadMipMap@16', '_guTexAllocateMemory@60',
                           '_ConvertAndDownloadRle@64')}
        for front, chips in dll.FRONTS.items():
            names = set(table(images[front], 'exports'))
            for n in api[front]:
                self.assertIn(n, names, front)
            chip_names = set()
            for c in chips:
                chip_names |= set(table(images[c], 'exports'))
            self.assertEqual(names, chip_names, front)
            # missing-export thunks call the terminal loader error; no API return
            dis = _run(['llvm-objdump', '-d', '--no-show-raw-insn', str(images[front])]).stdout
            for n in api[front]:
                body = dis.split('<%s>:' % n, 1)[1].split('\n\n', 1)[0]
                self.assertIn('jmpl', body)
                self.assertIn('calll', body)
                self.assertIn('ud2', body)
                self.assertNotIn('retl', body)
        sys.stderr.write('  glide DLLs: %s\n' % ', '.join('%s %d exports' % (Path(i).name, len(table(i, 'exports')))
                                                       for i in images.values()))

    def test_7_model(self):
        """Round 5 (item 6): the chip model's fog, trilinear filtering,
        texture layout, LOD dither and LFB pixel pipeline against the
        documented arithmetic (tests/host/voodoo_model_test.c), both chips."""
        out = OUT / 'model'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'voodoo_model_test'
        _run(['clang', '-std=gnu17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
              '-Wframe-larger-than=4096', *SAN, '-I', str(ROOT / 'src/kernel/include'),
              str(ROOT / 'tests/host/voodoo_model_test.c'), '-lm', '-o', str(binary)])
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:abort_on_error=0', UBSAN_OPTIONS='print_stacktrace=1')
        p = _run([str(binary)], env=env, timeout=600)
        sys.stderr.write(p.stderr)
        for chip in ('sst1', 'cvg'):
            self.assertIn('voodoo-model %s all: PASS' % chip, p.stderr)
        shutil.rmtree(out, ignore_errors=True)

    @classmethod
    def tearDownClass(cls):
        if os.environ.get('CIUKI_KEEP_VOODOO_GLIDE') is None:
            shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()

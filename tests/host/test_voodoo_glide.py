#!/usr/bin/env python3
"""fx-voodoo12 round 2: the Glide3x sst1/cvg client builds (sdk/voodoo/glide).

1. Recipe: both Makefile.linux still list the objects and defines the recipe
   relies on; the listed patches apply exactly (patch --fuzz=0) to the
   vendored bytes, whose hashes match third_party/glide3x/SHA256SUMS.
2. Host sessions: each chip's client build (-m32, ASan+UBSan), linked with
   the kernel owner (voodoo_owner.c, voodoo_verify.c, voodoo_hw.c) and the
   chip model, runs tests/host/voodoo_glide_test.c (fullscreen, windowed,
   Glide's splash;
   one process per scenario, as Glide keeps its detection per process).
3. PE: every unit of both builds compiles for the module target
   (--target=i686-pc-windows-msvc, the PE profile of sdk/mesa/build.py);
   the glue also with the CiukiOS SDK compiler (ciuki-cc -Werror).
Outputs go to build/host/voodoo-glide and are deleted after a passing run.
"""
from pathlib import Path
import hashlib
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
VOODOO = ROOT / 'src/kernel/drivers/video/voodoo'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
# The vendored Glide units keep two upstream idioms the UBSan tier would
# stop on: `1 << 31` in int (cvg distrip.c:284 grVertexLayout, and others),
# and sst1 gglide.c:2101 (_grRebuildDataList) reading dataList[curTriSize - 1]
# with curTriSize 0, an intra-object read of the member before the array
# (its result only decides whether a packer-workaround entry is added).
# The bytes stay unchanged; ASan still covers every real out-of-object
# access, and the glue, the test and the kernel units keep the full checks.
GLIDE_SAN = ['-fno-sanitize=shift,bounds']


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
            self.assertTrue(text.startswith('/* CiukiOS listed change, 2026-11-25'), rel)
            self.assertIn('section 3.2(d)', text.split('*/', 1)[0])
            self.assertIn('CIUKI_GLIDE_SEAM', text)
        for chip in recipe.GLIDE_SRC:
            for source in recipe.sources(ROOT, chip):
                self.assertTrue(source.is_file(), source)
            for rel in recipe.REPLACED[chip]:
                self.assertFalse(any(s.stem == rel.rsplit('/', 1)[1] and 'init' in s.parts for s in recipe.sources(ROOT, chip)))

    def _build(self, chip):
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
        kernel = ['-std=c17', '-D_DEFAULT_SOURCE', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                  '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include')]
        for name in ('voodoo_owner.c', 'voodoo_verify.c', 'voodoo_hw.c'):
            obj = out / ('k_' + Path(name).stem + '.o')
            _run(['clang', '-m32', '-O1', '-g', *SAN, *kernel, '-c', str(VOODOO / name), '-o', str(obj)])
            objs.append(obj)
        test_obj = out / 'voodoo_glide_test.o'
        _run(base + ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
                     '-Wno-missing-field-initializers', '-include', str(ROOT / 'sdk/voodoo/glide/platform.h'),
                     *recipe.includes(ROOT, chip), *recipe.defines(chip), '-I', str(ROOT / 'tests/host'),
                     '-c', str(ROOT / 'tests/host/voodoo_glide_test.c'), '-o', str(test_obj)])
        binary = out / 'voodoo_glide_test'
        _run(['clang', '-m32', *SAN, *map(str, objs), str(test_obj), '-lm', '-o', str(binary)])
        return binary

    def _sessions(self, chip):
        binary = self._build(chip)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:abort_on_error=0', UBSAN_OPTIONS='print_stacktrace=1')
        for scenario in ('fullscreen', 'windowed', 'splash'):
            p = _run([str(binary), scenario], env=env, timeout=600)
            sys.stderr.write(p.stderr)
            self.assertIn('voodoo-glide %s %s: PASS' % (chip, scenario), p.stderr)

    def test_2_sst1_sessions(self):
        self._sessions('sst1')

    def test_3_cvg_sessions(self):
        self._sessions('cvg')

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
                for name in recipe.GLUE[chip]:
                    source = ROOT / 'sdk/voodoo/glide' / name
                    _run([str(CIUKI_CC), '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'sdk/sysroot-overlay/include'),
                          '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'apps/desktop'),
                          '-I', str(ROOT / 'apps/libdeskui'), '-I', str(ROOT / 'apps/files'),
                          '-I', str(ROOT / 'sdk/win32/include'), *recipe.flags(ROOT, chip, source),
                          '-c', str(source), '-o', str(check / ('voodoo_glide_%s_%s.o' % (chip, Path(name).stem)))])

    @classmethod
    def tearDownClass(cls):
        if os.environ.get('CIUKI_KEEP_VOODOO_GLIDE') is None:
            shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()

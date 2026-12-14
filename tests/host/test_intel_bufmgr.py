"""Whole native libdrm-intel, shared libc, canonical compile and nm audits.

No images or guest execution. Sanitizer defaults are never changed here.
"""
from pathlib import Path
import os
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
B = runpy.run_path(str(VIDEO / 'intelddx/bufmgr_build.py'))
X = runpy.run_path(str(VIDEO / 'xddx/build.py'))
K = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))


def run(args, **kw):
    return subprocess.run(list(map(str, args)), check=True, **kw)


def definitions(objects):
    seen = {}
    for obj in objects:
        for line in run(['nm', '-g', '--defined-only', obj], capture_output=True, text=True).stdout.splitlines():
            fields = line.split()
            if len(fields) != 3 or fields[1] in ('W', 'V'): continue
            name = fields[2]
            if name in seen: raise AssertionError(f'duplicate {name}: {seen[name]} and {obj}')
            seen[name] = obj
    return seen


class IntelBufmgr(unittest.TestCase):
    def test_native(self):
        run(['python3', '-B', VIDEO / 'xddx/drm_legacy_generate.py', '--check'])
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-bufmgr-', dir=folder) as temp:
            out = Path(temp); objects = []
            for i, source in enumerate([*B['sources'](), *X['server_sources']()]):
                bo = source in B['sources']()
                original = 'third_party' in source.parts or 'upstream' in source.parts or 'gen' in source.parts
                flags = B['flags'](32768) if bo else X['server_flags'](32768)
                includes = B['includes'](False) if bo else X['server_includes'](False)
                obj = out / f'{i}.o'
                run(['clang', '-O1', '-g', '-fno-strict-aliasing', '-ffp-contract=off',
                     '-mllvm', '-asan-globals-live-support=0',
                     '-fsanitize=address' if original else '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', *flags, *includes, '-c', source, '-o', obj])
                objects.append(obj)
            definitions(objects)
            binary = out / 'runtime'
            run(['clang', '-std=gnu11', '-D_GNU_SOURCE', '-O1', '-g', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                 *X['server_includes'](False), '-I', B['DRM'] / 'intel',
                 ROOT / 'tests/host/xddx_libdrm_test.c', *objects, '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary])

    def test_target(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-bufmgr-target-', dir=folder) as temp:
            out = Path(temp); objects = []
            for i, source in enumerate([*B['sources'](), *X['server_sources']()]):
                bo = source in B['sources']()
                obj = out / f'{i}.o'
                run(['clang', *K['CFLAGS'], *(B['flags'](4096) if bo else X['server_flags'](4096)),
                     *(B['includes']() if bo else X['server_includes']()),
                     '-Werror=implicit-function-declaration', '-c', source, '-o', obj])
                objects.append(obj)
            names = definitions(objects)
            assert 'drm_intel_bufmgr_fake_init' in names and 'drm_intel_decode' in names
            combined = out / 'native.o'
            run(['ld.lld', '-m', 'elf_i386', '-r', '-o', combined, *objects])
            undefined = {l.split()[-1] for l in run(['llvm-nm', '-u', combined], capture_output=True, text=True).stdout.splitlines()}
            self.assertLessEqual(undefined, X['ALLOWED_UNDEFINED'])
            dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', combined], capture_output=True, text=True).stdout
            self.assertEqual(K['audit_disassembly'](dis, {}), [])
            print(f'PASS all five libdrm-intel units + one server: {len(names)} unique raw definitions, allowed imports, 4KiB frames, no FPU/SIMD')


if __name__ == '__main__': unittest.main()

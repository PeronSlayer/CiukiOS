"""fx-ddxintel host gates; no image/guest. H1 execution belongs to the lead."""
from pathlib import Path
import hashlib
import os
import json
import tarfile
import runpy
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-intel-2.21.15'
R = runpy.run_path(str(VIDEO / 'intelddx/build.py'))
def run(args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, **kwargs)
class IntelDdx(unittest.TestCase):
    def test_object_layout(self):
        # Independent oracle from the pristine pinned record declarations.
        # Neither a public SDK record nor a host's assumed pointer width.
        text = (ROOT / 'third_party/xorg-server-headers/reference/pixmapstr.h').read_text()
        record = text[text.index('typedef struct _Drawable {'):text.index('#endif /* PIXMAPSTRUCT_H */')]
        record = record.replace('DrawableRec', 'OracleDrawableRec').replace('PixmapRec', 'OraclePixmapRec')
        record = record.replace('struct _Drawable', 'struct _OracleDrawable').replace('struct _Pixmap', 'struct _OraclePixmap')
        checks = ['#include "xddx_objects.h"\n', record]
        for native, oracle, fields in (
            ('DrawableRec', 'OracleDrawableRec', 'type class depth bitsPerPixel id x y width height pScreen serialNumber'),
            ('PixmapRec', 'OraclePixmapRec', 'drawable devPrivates refcnt devKind devPrivate usage_hint')):
            checks.append(f'_Static_assert(sizeof({native}) == sizeof({oracle}), "{native} size");\n')
            for field in fields.split():
                checks.append(f'_Static_assert(offsetof({native}, {field}) == offsetof({oracle}, {field}), "{native}.{field}");\n')
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-layout-', dir=folder) as temp:
            source = Path(temp) / 'layout.c'; source.write_text(''.join(checks))
            for width in (32, 64):
                run(['clang', f'-m{width}', '-std=c17', '-Wall', '-Wextra', '-Werror',
                     *R['includes'](False), '-fsyntax-only', source])
    def test_inventory(self):
        run(['python3', DDX / 'ciuki/generate.py', '--check'])
        run(['python3', ROOT / 'third_party/xorg-server-headers/ciuki/generate.py', '--check'])
        MATH = ROOT / 'third_party/newlib-xddx-math'  # the one newlib import (fx-xddxinteg)
        for base in (DDX, MATH):
            for line in (base / 'SHA256SUMS').read_text().splitlines():
                digest, name = line.split('  ', 1)
                self.assertEqual(hashlib.sha256((base / name).read_bytes()).hexdigest(), digest, name)
        for base, archive_name, expected in (
            (DDX, 'xf86-video-intel-2.21.15.tar.bz2', '7d5a140f82a72fd1cbc8a664d66c3d4eca47ee240ca4927b8a98d7af6f65d6fc'),
            (MATH, 'newlib-4.5.0.20241231.tar.gz', '33f12605e0054965996c25c1382b3e463b0af91799001f5bb8c0630f2ec8c852')):
            archive = base / archive_name
            self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), expected)
            record = json.loads((base / 'UPSTREAM.json').read_text())
            with tarfile.open(archive) as tar:
                prefix = tar.getmembers()[0].name.split('/')[0] + '/'
                if base == DDX:
                    paths = {str(p.relative_to(base)):str(p.relative_to(base / 'upstream'))
                             for p in (base / 'upstream').rglob('*') if p.is_file()}
                    self.assertEqual(set(paths.values()), {m.name.removeprefix(prefix) for m in tar.getmembers() if m.isfile()})
                else:
                    paths = {'upstream/' + name: name for name in record['files']}
                    self.assertIn('newlib/libm/math/e_log.c', record['files'])
                for dest, original in paths.items():
                    self.assertEqual((base / dest).read_bytes(), tar.extractfile(prefix + original).read(), dest)
    def test_model(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-ddx-', dir=folder) as temp:
            out = Path(temp); objects = []
            san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
            for i, src in enumerate(R['sources']()):
                obj = out / f'{i}.o'
                # Upstream uses historical signed shifts; address-sanitize it,
                # and UBSan all platform glue (same policy as existing DDX gates).
                upstream = bool({'gen', 'upstream', 'xorg-server-headers', 'newlib-xddx-math'} & set(src.parts))
                flags = ['-w', *san] if src.name in ('native_regions.c', 'native_region16.c', 'native_xvclip.c') else ['-w', '-fsanitize=address'] if upstream else ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', *san]
                run(['clang', '-std=gnu99', '-O1', '-g', *R['includes'](False), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H',
                     *flags, '-c', src, '-o', obj]); objects.append(obj)
            for test in ('intel_ddx_test.c', 'xddx_agp_test.c', 'xddx_vbe_ddc_test.c', 'xddx_objects_test.c', 'xddx_regions_test.c'):
                binary = out / test.removesuffix('.c')
                run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *san,
                     *R['includes'](False), ROOT / 'tests/host' / test, *objects, '-lm', '-o', binary])
                done = subprocess.run([str(binary)], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                print(done.stdout, end='')
                print(done.stderr, end='')
                if test == 'intel_ddx_test.c':
                    self.assertEqual(done.stdout, (ROOT / 'tests/host/intel_ddx_golden.txt').read_text())
    def test_log(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-log-', dir=folder) as temp:
            binary = Path(temp) / 'log'
            san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
            # The pristine newlib e_log.c with the shared math configuration,
            # the private xddx_log entry and the one rint (newlib s_rint.c through
            # xddx/math/rint.c since fx-xddxinteg round 2).
            math = ROOT / 'third_party/newlib-xddx-math/upstream/newlib/libm'
            elog = Path(temp) / 'e_log.o'
            rint = Path(temp) / 'rint.o'
            run(['clang', '-std=gnu99', '-O2', '-ffp-contract=off', '-w', *san, '-I', VIDEO / 'xddx/math/include',
                 '-I', math / 'common', '-c', math / 'math/e_log.c', '-o', elog])
            run(['clang', '-std=gnu99', '-O2', '-ffp-contract=off', '-w', *san, '-I', VIDEO / 'xddx/math/include',
                 '-I', math / 'common', '-c', VIDEO / 'xddx/math/rint.c', '-o', rint])
            run(['clang', '-std=c17', '-O2', '-ffp-contract=off', *san, ROOT / 'tests/host/xddx_log_test.c',
                 VIDEO / 'xddx/math/log.c', VIDEO / 'xddx/softfloat.c', elog, rint, '-lm', '-o', binary])
            run([binary])
    def test_single(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-single-', dir=folder) as temp:
            binary = Path(temp) / 'single'
            run(['clang', '-std=c17', '-O2', '-ffp-contract=off', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all', ROOT / 'tests/host/xddx_single_test.c',
                 VIDEO / 'xddx/softfloat.c', '-o', binary])
            run([binary])
    @unittest.skipIf(os.environ.get('CIUKI_SKIP_H1') == '1', 'i386 H1 execution requires lead outside sandbox')
    def test_h1(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-ddx-h1-', dir=folder) as temp:
            out = Path(temp); objects = []
            for i, src in enumerate(R['sources']()):
                obj = out / f'{i}.o'
                run(['clang', '-m32', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-mno-80387',
                     '-mno-sse', '-mno-sse2', '-mno-mmx', '-fno-strict-aliasing', '-std=gnu99', '-O2',
                     '-Wno-everything', *R['includes'](), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H',
                     '-c', src, '-o', obj]); objects.append(obj)
            for test in ('intel_ddx_test.c', 'xddx_agp_test.c', 'xddx_vbe_ddc_test.c', 'xddx_objects_test.c', 'xddx_regions_test.c'):
                binary = out / test.removesuffix('.c')
                run(['clang', '-m32', '-std=c17', '-O1', *R['includes'](False),
                     ROOT / 'tests/host' / test, *objects, '-o', binary])
                done = run([binary], capture_output=True, text=True)
                if test == 'intel_ddx_test.c':
                    self.assertEqual(done.stdout, (ROOT / 'tests/host/intel_ddx_golden.txt').read_text())
                print(done.stdout, end='')
    def test_target(self):
        k = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-ddx-target-', dir=folder) as temp:
            out = Path(temp); objects = []
            for i, src in enumerate(R['sources']()):
                obj = out / f'{i}.o'
                run(['clang', *k['CFLAGS'], *R['flags'](k['KERNEL_FRAME_LIMIT']), *R['includes'](),
                     '-Werror=implicit-function-declaration', '-c', src, '-o', obj]); objects.append(obj)
            port = R['combine'](run, objects, out / 'intel.o')
            names = {l.split()[-1] for l in run(['llvm-nm', '--defined-only', '--extern-only', port], capture_output=True, text=True).stdout.splitlines()}
            self.assertTrue(names); self.assertTrue(all(n.startswith('intel_ddx_') for n in names))
            undefined = {l.split()[-1] for l in run(['llvm-nm', '-u', port], capture_output=True, text=True).stdout.splitlines()}
            self.assertLessEqual(undefined, R['ALLOWED_UNDEFINED'])
            dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', port], capture_output=True, text=True).stdout
            self.assertEqual(k['audit_disassembly'](dis, {}), [])
if __name__ == '__main__':
    os.environ.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
    unittest.main()

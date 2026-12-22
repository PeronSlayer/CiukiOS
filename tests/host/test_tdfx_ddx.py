"""fx-gap61 (tdfxddx) host gate: the X.Org 3dfx DDX port. No image, no guest.

  integrity   upstream/ is the xf86-video-tdfx 1.5.0 release byte for byte
              (SHA256SUMS, archive hash in UPSTREAM.json) and the generated
              compilation view of tdfx_driver.c is current and only inserts
              lines (every upstream line is kept, in order);
  model       every driver source of the i386 build without DRI + X server
              vgaHW, through the shared xddx layer, against the Banshee /
              Voodoo3 / VSA-100 register model (kept firmware scanout, 2D
              through the command FIFO and its wrap, cursor, DPMS, FIFO
              hand-over, an explicit mode and its LeaveVT, refusals, engine
              fault bound) with ASan/UBSan;
  digests     the register-sequence digest of every scenario equals the
              golden file in the native build AND in a 32-bit build without
              x87/SSE (CalcPLL's double arithmetic on xddx/softfloat.c, the
              kernel's configuration);
  target      every source compiles with the kernel's flags, the combined
              object exports only tdfx_port_*, needs nothing but the kernel's
              C subset, contains no FPU/SSE instruction; the kernel glue takes
              nothing else from the port.
"""
from pathlib import Path
import os
import hashlib
import importlib.util
import json
import os
import re
import os
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / 'tests/host'
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-tdfx-1.5.0'
RECIPE = runpy.run_path(str(VIDEO / 'tdfx/build.py'))
ARCHIVE_SHA256 = '2f4580e1f66901dd578d6e1f73df8150fd4b8480eb0c9653d4c5d8e0f8e78561'
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
STRICT = ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']


def run(argv, **kw):
    return subprocess.run([str(c) for c in argv], check=True, **kw)


def is_port(source):
    """CiukiOS code (strict warnings, UBSan) as opposed to imported code."""
    return not ({'upstream', 'gen', 'xorg-server-headers'} & set(Path(source).parts))


def kernel_flags():
    spec = importlib.util.spec_from_file_location('tdfx_kernel_flags', ROOT / 'scripts/build_kernel.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.CFLAGS, module.KERNEL_FRAME_LIMIT


class TdfxDdx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='tdfx-ddx-', dir=folder)
        cls.out = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def build(self, name, bits, test):
        if bits == 32 and os.environ.get('CIUKI_SKIP_I386') == '1':
            raise unittest.SkipTest('sandbox seccomp: lead runs i386 model outside')
        out = self.out / name
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (Path(source).parent.name + '_' + Path(source).stem + '.o')
            if bits == 64:
                flags = ['-std=gnu99', '-O1', '-g', *RECIPE['includes'](False), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H']
                flags += [*STRICT, *SANITIZE] if is_port(source) else ['-w', '-fsanitize=address', '-fno-omit-frame-pointer']
            else:
                flags = ['-m32', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-mno-80387', '-mno-sse',
                         '-mno-sse2', '-mno-mmx', '-fno-strict-aliasing', '-std=gnu99', '-O2', '-g', '-Wno-everything',
                         *RECIPE['includes'](True), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H']
            run(['clang', *flags, '-c', source, '-o', obj])
            objects.append(obj)
        binary = out / 'test'
        common = ['-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', *STRICT, '-I', DDX / 'ciuki', '-I', DDX / 'upstream/src',
                  '-I', ROOT / 'src/kernel/include', HOST / test, *objects, '-o', binary]
        run(['clang', *(SANITIZE if bits == 64 else ['-m32']), *common])
        return binary

    def test_integrity_and_generated_view(self):
        run([sys.executable, '-B', DDX / 'ciuki/generate.py', '--check'])
        record = json.loads((DDX / 'UPSTREAM.json').read_text())
        self.assertEqual(record['archive_sha256'], ARCHIVE_SHA256)
        self.assertEqual(record['version'], '1.5.0')
        for doc in ('UPSTREAM.json', 'PATCHES.md', 'SHA256SUMS', 'NOTICE.txt', 'ciuki/gen/tdfx_driver.c'):
            self.assertTrue((DDX / doc).is_file(), doc)
        self.assertIn('No upstream file is modified', (DDX / 'PATCHES.md').read_text())
        # The view only inserts lines: the upstream file is a subsequence.
        upstream = (DDX / 'upstream/src/tdfx_driver.c').read_text().splitlines()
        view = (DDX / 'ciuki/gen/tdfx_driver.c').read_text().splitlines()
        at = 0
        for line in view:
            if at < len(upstream) and line == upstream[at]:
                at += 1
        self.assertEqual(at, len(upstream), 'an upstream line of tdfx_driver.c is missing from the view')
        inserted = len(view) - len(upstream)
        self.assertLessEqual(inserted, 90, inserted)
        # Every other compiled source is the release file itself.
        for source in RECIPE['sources']():
            if 'xf86-video-tdfx-1.5.0' in str(source) and 'ciuki' not in Path(source).parts:
                self.assertIn('upstream', Path(source).parts, source)

    def test_model_and_digests(self):
        golden = (HOST / 'tdfx_ddx_golden.txt').read_text()
        self.assertGreaterEqual(len(golden.splitlines()), 40)
        for bits in ((64,) if os.environ.get('CIUKI_DDX_NATIVE_ONLY') == '1' else (64, 32)):
            with self.subTest(bits=bits):
                if bits == 32 and os.environ.get("CIUKI_SKIP_H1") == "1":
                    self.skipTest("i386 H1 execution excluded; lead reruns outside sandbox")
                binary = self.build(f'model{bits}', bits, 'tdfx_ddx_test.c')
                done = subprocess.run([str(binary)], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr[-4000:])
                self.assertIn('tdfx DDX port: PASS', done.stderr)
                print(f'{bits}-bit build: ' + done.stderr.strip().splitlines()[-2])
                done = subprocess.run([str(binary), '--digests'], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr[-4000:])
                self.assertEqual(done.stdout, golden, f'{bits}-bit register sequences differ from tdfx_ddx_golden.txt')
                print(f'{bits}-bit register sequences: all {len(golden.splitlines())} golden digests match')

    def test_target_objects(self):
        cflags, frame_limit = kernel_flags()
        out = self.out / 'target'
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (Path(source).parent.name + '_' + Path(source).stem + '.o')
            run(['clang', *cflags, *RECIPE['flags'](frame_limit), *RECIPE['includes'](), '-c', source, '-o', obj])
            objects.append(obj)
        combined = RECIPE['combine'](lambda argv: run(argv), objects, out / 'tdfx_ddxport.o')
        symbols = subprocess.run(['llvm-nm', str(combined)], capture_output=True, text=True, check=True).stdout
        exported, undefined = set(), set()
        for line in symbols.splitlines():
            kind, name = line.split()[-2], line.split()[-1]
            if kind == 'U':
                undefined.add(name)
            elif kind.isupper():
                exported.add(name)
        self.assertTrue(exported and all(n.startswith('tdfx_port_') for n in exported), sorted(exported))
        self.assertLessEqual(undefined, RECIPE['ALLOWED_UNDEFINED'], sorted(undefined - RECIPE['ALLOWED_UNDEFINED']))
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        text = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(combined)],
                              capture_output=True, text=True, check=True).stdout
        self.assertEqual(build['audit_disassembly'](text, {}), [])
        glue = []
        for name in ('driver.c', 'ddx.c', 'tdfx3d_owner.c', 'mesa_platform.c'):
            obj = out / ('glue_' + name.replace('.c', '.o'))
            run(['clang', *cflags, '-I', ROOT / 'src/kernel/include', '-c', VIDEO / 'tdfx' / name, '-o', obj])
            glue.append(obj)
        wanted = set()
        for obj in glue:
            listing = subprocess.run(['llvm-nm', '-u', str(obj)], capture_output=True, text=True, check=True).stdout
            wanted |= {l.split()[-1] for l in listing.splitlines() if l.split()[-1].startswith(('tdfx_port_', 'xddx_'))}
        self.assertTrue(wanted)
        self.assertLessEqual(wanted, exported, sorted(wanted - exported))
        # The whole driver links: glue + port, nothing tdfx-specific left undefined.
        run(['ld.lld', '-m', 'elf_i386', '-r', combined, *glue, '-o', out / 'tdfx_all.o'])
        print(f'tdfx i686: {len(objects)} port objects, {len(exported)} tdfx_port_* exports, no FPU/SIMD, '
              'glue links to the port only')

    def test_upstream_reset(self):
        binary = self.build('reset', 64, 'tdfx_ddx_test.c')
        done = subprocess.run([str(binary), '--reset'], capture_output=True, text=True, timeout=30)
        self.assertEqual(done.returncode, 0, done.stderr[-4000:])
        self.assertIn('0 failures', done.stderr)


if __name__ == '__main__':
    unittest.main()

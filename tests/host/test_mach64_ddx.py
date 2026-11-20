"""fx-gap61 (mach64ddx) host gate: the X.Org Mach64 DDX port. No image, no guest.

  integrity   upstream/ is the xf86-video-mach64 6.9.7 release byte for byte
              (SHA256SUMS, archive hash) and the generated compilation view of
              atipreinit.c is current;
  model       every driver source of the i386 build + X server vgaHW, through
              the shared xddx layer, against the Rage Mobility / Rage Pro
              register model (panel, CRT modes, VT switch, 2D pixels, cursor,
              DPMS, DRI hand-back, engine fault bound) with ASan/UBSan;
  digests     the register-sequence digest of every scenario equals the
              reviewed golden file in the native build AND in a 32-bit build
              without x87/SSE (the driver's double arithmetic on
              xddx/softfloat.c, the kernel's configuration);
  glue        drivers/video/mach64/ddx.c on the same model;
  target      every source compiles with the kernel's flags, the combined
              object exports only m64_port_*, needs nothing but the kernel's C
              subset, contains no FPU/SSE instruction; the kernel glue
              compiles and takes nothing else from the port;
  wiring      the build and the removal of the Haiku-derived 2D owner.
"""
from pathlib import Path
import hashlib
import importlib.util
import re
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / 'tests/host'
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-mach64-6.9.7'
RECIPE = runpy.run_path(str(VIDEO / 'mach64/build.py'))
ARCHIVE_SHA256 = '50d78abffa7c8227e6f187976f23a244ae2095e97f08de275529b70fba9481ba'
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
STRICT = ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']


def run(argv, **kw):
    return subprocess.run([str(c) for c in argv], check=True, **kw)


def is_port(source):
    """CiukiOS code (strict warnings, UBSan) as opposed to imported code."""
    return not ({'upstream', 'gen', 'xorg-server-headers'} & set(source.parts))


def kernel_flags():
    spec = importlib.util.spec_from_file_location('m64_kernel_flags', ROOT / 'scripts/build_kernel.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.CFLAGS, module.KERNEL_FRAME_LIMIT


class Mach64Ddx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='mach64-ddx-', dir=folder)
        cls.out = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def build(self, name, bits, test, extra_sources=()):
        out = self.out / name
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (source.stem + '.o')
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
                  '-I', ROOT / 'src/kernel/include', HOST / test, *extra_sources, *objects, '-o', binary]
        run(['clang', *(SANITIZE if bits == 64 else ['-m32']), *common])
        return binary

    def test_integrity_and_generated_view(self):
        run([sys.executable, '-B', DDX / 'ciuki/generate.py', '--check'])
        record = (DDX / 'UPSTREAM.json').read_text()
        self.assertIn(ARCHIVE_SHA256, record)
        for archive in (ROOT.parent / 'CiukiOS/build/downloads/f7-sources/xf86-video-mach64/xf86-video-mach64-6.9.7.tar.xz',):
            if archive.is_file():
                self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), ARCHIVE_SHA256)
        for doc in ('UPSTREAM.json', 'PATCHES.md', 'SHA256SUMS', 'ciuki/gen/atipreinit.c'):
            self.assertTrue((DDX / doc).is_file(), doc)
        patches = (DDX / 'PATCHES.md').read_text()
        self.assertIn('No upstream file is modified', patches)
        # The only compiled difference from the release is the documented one.
        upstream = (DDX / 'upstream/src/atipreinit.c').read_text().splitlines()
        view = (DDX / 'ciuki/gen/atipreinit.c').read_text().splitlines()
        changed = [line for line in view if line not in upstream]
        self.assertTrue(any('static CARD8     BIOS[BIOS_SIZE];' in line for line in changed), changed)
        self.assertLessEqual(len(changed), 10, changed)

    def test_model_and_digests(self):
        golden = (HOST / 'mach64_ddx_golden.txt').read_text()
        self.assertGreaterEqual(len(golden.splitlines()), 20)
        for bits in (64, 32):
            with self.subTest(bits=bits):
                binary = self.build(f'model{bits}', bits, 'mach64_ddx_test.c')
                done = subprocess.run([str(binary)], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr[-4000:])
                self.assertIn('Mach64 DDX port: PASS', done.stderr)
                print(f'{bits}-bit build: ' + done.stderr.strip().splitlines()[-1])
                done = subprocess.run([str(binary), '--digests'], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr[-4000:])
                self.assertEqual(done.stdout, golden, f'{bits}-bit register sequences differ from mach64_ddx_golden.txt')
                print(f'{bits}-bit register sequences: all {len(golden.splitlines())} golden digests match')

    def test_kernel_glue(self):
        binary = self.build('glue', 64, 'mach64_glue_test.c', [VIDEO / 'mach64/ddx.c'])
        done = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr[-4000:])
        self.assertIn('Mach64 DDX glue: PASS', done.stderr)

    def test_target_objects(self):
        cflags, frame_limit = kernel_flags()
        out = self.out / 'target'
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (source.stem + '.o')
            run(['clang', *cflags, *RECIPE['flags'](frame_limit), *RECIPE['includes'](), '-c', source, '-o', obj])
            objects.append(obj)
        combined = RECIPE['combine'](lambda argv: run(argv), objects, out / 'mach64_ddxport.o')
        symbols = subprocess.run(['llvm-nm', str(combined)], capture_output=True, text=True, check=True).stdout
        exported, undefined = set(), set()
        for line in symbols.splitlines():
            kind, name = line.split()[-2], line.split()[-1]
            if kind == 'U':
                undefined.add(name)
            elif kind.isupper():
                exported.add(name)
        self.assertTrue(exported and all(n.startswith('m64_port_') for n in exported), sorted(exported))
        self.assertLessEqual(undefined, RECIPE['ALLOWED_UNDEFINED'], sorted(undefined - RECIPE['ALLOWED_UNDEFINED']))
        text = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(combined)],
                              capture_output=True, text=True, check=True).stdout
        mnemonics = {m.group(1) for m in re.finditer(r'^\s*[0-9a-f]+:\s+([a-z0-9]+)', text, re.M)}
        floating = {m for m in mnemonics if re.match(r'^(f[a-z0-9]+|.*[sp][sd]|cvt.*|movdq.*|emms|p[a-z]+[bwdq])$', m)
                    and m not in {'push', 'pop', 'pushl', 'popl', 'pushw', 'popw'}}
        self.assertFalse(floating, sorted(floating))
        glue = []
        for name in ('driver.c', 'ddx.c', 'engine.c', 'mesa_platform.c'):
            obj = out / ('glue_' + name.replace('.c', '.o'))
            run(['clang', *cflags, '-I', ROOT / 'src/kernel/include', '-c', VIDEO / 'mach64' / name, '-o', obj])
            glue.append(obj)
        wanted = set()
        for obj in glue:
            listing = subprocess.run(['llvm-nm', '-u', str(obj)], capture_output=True, text=True, check=True).stdout
            wanted |= {l.split()[-1] for l in listing.splitlines() if l.split()[-1].startswith(('m64_port_', 'xddx_'))}
        self.assertTrue(wanted)
        self.assertLessEqual(wanted, exported, sorted(wanted - exported))
        print(f'mach64 i686: {len(objects)} port objects, {len(exported)} m64_port_* exports, no FPU/SIMD, glue links to the port only')

    def test_wiring_and_removal(self):
        builder = (ROOT / 'scripts/build_kernel.py').read_text()
        self.assertIn('drivers/video/mach64/build.py', builder)
        self.assertIn('"mach64/ddx.c"', builder)
        engine = (VIDEO / 'mach64/engine.c').read_text()
        driver = (VIDEO / 'mach64/driver.c').read_text()
        # The Haiku-derived 2D owner is gone: no drawing, cursor or engine
        # configuration recipe outside the upstream driver.
        for gone in ('m64_configure', 'static int fill(', 'static int copy(', 'static int cursor_set(', 'Haiku ATI video driver'):
            self.assertNotIn(gone, engine)
        self.assertNotIn('m64_configure', driver)
        self.assertIn('m64ddx_start', driver)
        for old in ('mach64_engine_test.c', 'mach64_driver_test.c', 'mach64_fixture.h'):
            self.assertFalse((HOST / old).exists(), old)


if __name__ == '__main__':
    unittest.main()

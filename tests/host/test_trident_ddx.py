"""Trident whole-DDX host gate; no guest/image. LSan rerun by the lead.
"""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import tarfile
import re
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / 'tests/host'
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-trident-1.4.0'
RECIPE = runpy.run_path(str(VIDEO / 'trident/build.py'))
ARCHIVE_SHA256 = '7f76219ca7d7dc6061aa3c2aa59bc2a63895b8e6217e413ce315949f57b0189b'
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
STRICT = ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']


def run(argv, **kw):
    try:
        return subprocess.run([str(c) for c in argv], check=True, **kw)
    except subprocess.CalledProcessError as error:
        if error.stderr: print(error.stderr,flush=True)
        raise


def is_port(source):
    """CiukiOS code (strict warnings, UBSan) as opposed to imported code."""
    return not ({'upstream', 'gen', 'xorg-server-headers'} & set(Path(source).parts))


def kernel_flags():
    spec = importlib.util.spec_from_file_location('trident_kernel_flags', ROOT / 'scripts/build_kernel.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.CFLAGS, module.KERNEL_FRAME_LIMIT


class TridentDdx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='trident-ddx-', dir=folder)
        cls.out = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def build(self, name, bits, test, extra_sources=()):
        out = self.out / name
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (Path(source).parent.name + '_' + Path(source).stem + '.o')
            if bits == 64:
                flags = ['-fno-builtin', '-std=gnu99', '-O1', '-g', *RECIPE['includes'](False), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H']
                flags += [*STRICT, *SANITIZE] if is_port(source) else ['-w', '-fsanitize=address', '-fno-omit-frame-pointer']
            else:
                flags = ['-m32', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-mno-80387', '-mno-sse',
                         '-mno-sse2', '-mno-mmx', '-fno-strict-aliasing', '-std=gnu99', '-O2', '-g', '-Wno-everything',
                         *RECIPE['includes'](True), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H']
            run(['clang', *flags, '-c', source, '-o', obj])
            objects.append(obj)
        binary = out / 'test'
        common = ['-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', *STRICT, '-I', DDX / 'ciuki', '-I', DDX / 'upstream/src',
                  *RECIPE['includes'](False), '-I', ROOT / 'src/kernel/include', HOST / test, *extra_sources, *objects, '-o', binary]
        run(['clang', *(SANITIZE if bits == 64 else ['-m32']), *common])
        return binary

    def test_integrity_and_generated_view(self):
        makefile = (DDX / 'upstream/src/Makefile.am').read_text()
        inventory = makefile.split('trident_drv_la_SOURCES =', 1)[1].split('\n\n', 1)[0]
        self.assertEqual(set(RECIPE['UPSTREAM']), set(re.findall(r'\b[\w]+\.c\b', inventory)))
        run([sys.executable, '-B', DDX / 'ciuki/generate.py', '--check'])
        run(['sha256sum', '-c', 'SHA256SUMS'], cwd=DDX, stdout=subprocess.DEVNULL)
        math = ROOT / 'third_party/newlib-xddx-math'
        run(['sha256sum', '-c', 'SHA256SUMS'], cwd=math, stdout=subprocess.DEVNULL)
        record = json.loads((math / 'UPSTREAM.json').read_text())
        archive = math / 'newlib-4.5.0.20241231.tar.gz'
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), record['archive_sha256'])
        with tarfile.open(archive) as release:
            for name in record['files']:
                self.assertEqual(release.extractfile('newlib-4.5.0.20241231/' + name).read(),
                                 (math / 'upstream' / name).read_bytes(), name)
        self.assertEqual(json.loads((DDX / 'UPSTREAM.json').read_text())['archive_sha256'], ARCHIVE_SHA256)
        archive = DDX / 'xf86-video-trident-1.4.0.tar.xz'
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), ARCHIVE_SHA256)
        with tarfile.open(archive) as release:
            for member in release.getmembers():
                if member.isfile():
                    name = member.name.split('/', 1)[1]
                    self.assertEqual(release.extractfile(member).read(), (DDX / 'upstream' / name).read_bytes(), name)
        run([sys.executable, '-B', VIDEO / 'xddx/generate.py', '--check', ROOT / 'third_party/xorg-server-headers'])

    def test_model(self):
        binary = self.build('model', 64, 'trident_ddx_test.c')
        done = run([binary], capture_output=True, text=True)
        self.assertEqual(done.stdout, (HOST / 'trident_ddx_golden.txt').read_text())
        print('Trident: 36 mode/VT write-sequence digests match; model and failure checks PASS')

    def test_kernel_glue(self):
        binary = self.build('glue', 64, 'trident_glue_test.c', [VIDEO / 'trident/ddx.c'])
        run([binary])

    def test_retained_restore2d(self):
        run([self.build('restore2d', 64, 'trident_restore2d_test.c')])

    def test_retained_restore2d_i386(self):
        if os.environ.get('CIUKI_TRIDENT_I386') != '1':
            self.skipTest('i386 H1 adapter execution needs CIUKI_TRIDENT_I386=1 outside sandbox')
        run([self.build('restore2d-i386', 32, 'trident_restore2d_test.c')])

    def test_platform(self):
        binary = self.out / 'platform'
        run(['clang', '-std=c17', '-O1', '-g', *STRICT, '-fsanitize=undefined', '-fno-sanitize-recover=all',
             '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-fno-pie', '-no-pie', '-Wl,--unresolved-symbols=ignore-all',
             '-I', ROOT / 'src/kernel/include', HOST / 'trident_platform_test.c', '-o', binary])
        run([binary])

    def test_activation_probe(self):
        # Execute the production probe itself, independently of privileged
        # VGA I/O and the display descriptor's unrelated kernel services.
        source = (VIDEO / 'trident/driver.c').read_text()
        start = source.index('static int probe_pixels(void *ctx)\n')
        end = source.index('\nstatic const struct accel_ops *start(', start)
        (self.out / 'trident_probe.inc').write_text(source[start:end])
        binary = self.out / 'activation'
        run(['clang', '-std=c17', '-O1', '-g', *STRICT, *SANITIZE,
             '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
             '-I', self.out, '-I', ROOT / 'src/kernel/include',
             HOST / 'trident_activation_test.c', VIDEO / 'swdib.c', '-o', binary])
        run([binary])

    def test_shared_services(self):
        run([self.build('services', 64, 'trident_services_test.c')])

    def test_binary32(self):
        binary = self.out / 'binary32'
        run(['clang', '-std=c17', '-O2', '-ffp-contract=off', *STRICT, *SANITIZE,
             HOST / 'trident_softfloat_test.c', VIDEO / 'xddx/softfloat.c', '-o', binary])
        run([binary])

    @unittest.skipUnless(os.environ.get('CIUKI_TRIDENT_I386') == '1', 'i386 execution is a lead gate outside the sandbox')
    def test_i386_model(self):
        done = run([self.build('model32', 32, 'trident_ddx_test.c')], capture_output=True, text=True)
        self.assertEqual(done.stdout, (HOST / 'trident_ddx_golden.txt').read_text())

    def test_target_objects(self):
        cflags, frame_limit = kernel_flags()
        out = self.out / 'target'
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (Path(source).parent.name + '_' + Path(source).stem + '.o')
            run(['clang', *cflags, *RECIPE['flags'](frame_limit), *RECIPE['includes'](), '-c', source, '-o', obj])
            objects.append(obj)
        combined = RECIPE['combine'](lambda argv: run(argv), objects, out / 'trident_ddxport.o')
        symbols = subprocess.run(['llvm-nm', str(combined)], capture_output=True, text=True, check=True).stdout
        exported, undefined = set(), set()
        for line in symbols.splitlines():
            kind, name = line.split()[-2], line.split()[-1]
            if kind == 'U':
                undefined.add(name)
            elif kind.isupper():
                exported.add(name)
        self.assertTrue(exported and all(n.startswith('trident_port_') for n in exported), sorted(exported))
        self.assertLessEqual(undefined, RECIPE['ALLOWED_UNDEFINED'], sorted(undefined - RECIPE['ALLOWED_UNDEFINED']))
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        text = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(combined)],
                              capture_output=True, text=True, check=True).stdout
        self.assertEqual(build['audit_disassembly'](text, {}), [])
        glue = []
        for name in ('driver.c', 'ddx.c'):
            obj = out / ('glue_' + name.replace('.c', '.o'))
            run(['clang', *cflags, '-I', ROOT / 'src/kernel/include', '-c', VIDEO / 'trident' / name, '-o', obj])
            glue.append(obj)
        wanted = set()
        for obj in glue:
            listing = subprocess.run(['llvm-nm', '-u', str(obj)], capture_output=True, text=True, check=True).stdout
            wanted |= {l.split()[-1] for l in listing.splitlines() if l.split()[-1].startswith(('trident_port_', 'xddx_'))}
        self.assertTrue(wanted)
        self.assertLessEqual(wanted, exported, sorted(wanted - exported))
        # The whole driver links: glue + port, nothing trident-specific left undefined.
        run(['ld.lld', '-m', 'elf_i386', '-r', combined, *glue, '-o', out / 'trident_all.o'])
        print(f'trident i686: {len(objects)} port objects, {len(exported)} trident_port_* exports, no FPU/SIMD, '
              'glue links to the port only')


if __name__ == '__main__':
    unittest.main()

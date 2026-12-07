"""fx-s3virge host gate: the X.Org S3 ViRGE DDX port. No image, no guest.

  integrity   the imported upstream trees match their SHA256SUMS and the
              generated default-mode list is current;
  model       the unmodified driver + X server vgaHW, through the shared xddx
              layer, against the register model for all eight chips (modes,
              VT switch, 2D pixels, cursor, DPMS, palette, time bounds,
              faults) with ASan/UBSan, default leak detection;
  digests     the register-sequence digest of every mode set, LeaveVT,
              EnterVT and SwitchMode equals the reviewed golden file, in the
              native build AND in a 32-bit build without x87/SSE where the
              driver's `double` arithmetic runs on xddx/softfloat.c (the
              kernel's configuration);
  softfloat   differential test of that arithmetic against the host CPU;
  glue        the kernel-side event mapping (ddx.c) on the same model;
  platform    the owner's aperture answers to the port (driver.c sv_map):
              the cursor page, and the never-mapped trap base under
              Option "SWCursor" (fx-e500cursor round 2);
  target      every source compiles with the kernel's flags, the combined
              object exports only s3v_port_*, needs nothing but the kernel's
              C subset, and contains no FPU/SSE instruction;
  wiring      the build, the registry and the removal of the old
              independent ViRGE code.
"""
from pathlib import Path
import importlib.util
import os
import re
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / 'tests/host'
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-s3virge-1.10.4'
XSERVER = ROOT / 'third_party/xorg-server-headers'
RECIPE = runpy.run_path(str(VIDEO / 's3virge/build.py'))
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
STRICT = ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']


def run(argv, **kw):
    return subprocess.run([str(c) for c in argv], check=True, **kw)


def is_port(source):
    """CiukiOS code (strict warnings, UBSan) as opposed to imported code."""
    return not ({'upstream', 'gen', 'xorg-server-headers'} & set(source.parts))


def kernel_flags():
    spec = importlib.util.spec_from_file_location('s3v_kernel_flags', ROOT / 'scripts/build_kernel.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.CFLAGS, module.KERNEL_FRAME_LIMIT


class S3VirgeDdx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='s3virge-ddx-', dir=folder)
        cls.out = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def build(self, name, bits, test, extra_sources=()):
        """The whole port + one test program. bits 64: native doubles with
        sanitizers; bits 32: no x87/SSE, doubles through xddx/softfloat.c."""
        if bits == 32 and os.environ.get('CIUKI_SKIP_I386') == '1':
            raise unittest.SkipTest('sandbox seccomp: lead runs i386 model outside')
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
        common = ['-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-rdynamic', *STRICT, *RECIPE['includes'](False), '-I', DDX / 'ciuki',
                  '-I', ROOT / 'src/kernel/include', HOST / test, *extra_sources, *objects, '-o', binary]
        run(['clang', *(SANITIZE if bits == 64 else ['-m32']), *common])
        return binary

    def test_integrity_and_generated_modes(self):
        run([sys.executable, '-B', VIDEO / 'xddx/generate.py', '--check', XSERVER, DDX])
        # The staged release archive, when present, is the imported tree.
        archive = ROOT.parent / 'CiukiOS/build/downloads/batch2/xf86-video-s3virge-1.10.4.tar.bz2'
        notice = (DDX / 'UPSTREAM.json').read_text()
        self.assertIn('1cd00d6e71fdbd70dafe3beb8911d22cbdc5ef7b32d2d81c454ac8a18c967fb8', notice)
        if archive.is_file():
            import hashlib
            self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),
                             '1cd00d6e71fdbd70dafe3beb8911d22cbdc5ef7b32d2d81c454ac8a18c967fb8')
        for tree in (DDX, XSERVER):
            for record in ('UPSTREAM.json', 'PATCHES.md', 'SHA256SUMS'):
                self.assertTrue((tree / record).is_file(), f'{tree.name}/{record}')
        # No imported file is edited: the port's adaptations are all outside.
        self.assertIn('No upstream file is modified', (DDX / 'PATCHES.md').read_text())

    def test_model_and_digests(self):
        golden = (HOST / 's3virge_ddx_golden.txt').read_text()
        self.assertGreater(len(golden.splitlines()), 900)
        for bits in ((64,) if os.environ.get('CIUKI_DDX_NATIVE_ONLY') == '1' else (64, 32)):
            with self.subTest(bits=bits):
                if bits == 32 and os.environ.get("CIUKI_SKIP_H1") == "1":
                    self.skipTest("i386 H1 execution excluded; lead reruns outside sandbox")
                binary = self.build(f'model{bits}', bits, 's3virge_ddx_test.c')
                with self.subTest(stage='model'):
                    done = subprocess.run([str(binary)], capture_output=True, text=True)
                    self.assertEqual(done.returncode, 0, done.stderr[-4000:])
                    self.assertIn('S3 ViRGE DDX port: PASS', done.stderr)
                    self.assertEqual(done.stderr.count('0 failures'), 8, done.stderr)
                    print(f'{bits}-bit build:\n' + done.stderr.strip())
                # Run both independent gates even when one fails. Keep the
                # exit-status check: a sanitizer shutdown failure is never OK.
                with self.subTest(stage='digests'):
                    done = subprocess.run([str(binary), '--digests'], capture_output=True, text=True)
                    if done.stdout == golden:
                        print(f'{bits}-bit register sequences: all {len(golden.splitlines())} golden digests match')
                    self.assertEqual(done.returncode, 0, done.stderr[-4000:])
                    self.assertEqual(done.stdout, golden, f'{bits}-bit register sequences differ from s3virge_ddx_golden.txt')

    def test_softfloat(self):
        binary = self.out / 'softfloat'
        run(['clang', '-std=c17', '-O2', '-ffp-contract=off', *STRICT, '-fsanitize=undefined',
             '-fno-sanitize-recover=all', HOST / 's3virge_softfloat_test.c', VIDEO / 'xddx/softfloat.c', '-o', binary])
        run([binary])

    def test_kernel_glue(self):
        binary = self.build('glue', 64, 's3virge_glue_test.c', [VIDEO / 's3virge/ddx.c'])
        run([binary])

    def test_platform(self):
        # fx-e500cursor round 2: the production owner (driver.c) on model
        # leases; the port, DRI owner and 3D frontend are not linked and
        # never run, as in the Trident platform fixture.
        binary = self.out / 'platform'
        run(['clang', '-std=c17', '-O1', '-g', *STRICT, '-fsanitize=undefined', '-fno-sanitize-recover=all',
             '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-fno-pie', '-no-pie',
             '-Wl,--unresolved-symbols=ignore-all',
             '-I', ROOT / 'src/kernel/include', HOST / 's3virge_platform_test.c', '-o', binary])
        run([binary])

    def test_retained_restore2d(self):
        run([self.build('restore2d', 64, 's3virge_restore2d_test.c')])

    def test_retained_restore2d_i386(self):
        if os.environ.get('CIUKI_SKIP_H1') == '1':
            self.skipTest('i386 H1 execution excluded; lead reruns outside sandbox')
        run([self.build('restore2d-i386', 32, 's3virge_restore2d_test.c')])

    def test_target_objects(self):
        cflags, frame_limit = kernel_flags()
        out = self.out / 'target'
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (source.stem + '.o')
            run(['clang', *cflags, *RECIPE['flags'](frame_limit), *RECIPE['includes'](), '-c', source, '-o', obj])
            objects.append(obj)
        combined = RECIPE['combine'](lambda argv: run(argv), objects, out / 's3virge_ddx.o')
        symbols = subprocess.run(['llvm-nm', str(combined)], capture_output=True, text=True, check=True).stdout
        exported, undefined = set(), set()
        for line in symbols.splitlines():
            parts = line.split()
            kind, name = parts[-2], parts[-1]
            if kind == 'U':
                undefined.add(name)
            elif kind.isupper():
                exported.add(name)
        self.assertTrue(exported and all(n.startswith('s3v_port_') for n in exported), sorted(exported))
        for needed in ('s3v_port_open', 's3v_port_enter', 's3v_port_leave', 's3v_port_fill', 's3v_port_cursor_image',
                       's3v_port_dpms', 's3v_port_mode_valid'):
            self.assertIn(needed, exported)
        self.assertLessEqual(undefined, RECIPE['ALLOWED_UNDEFINED'], sorted(undefined - RECIPE['ALLOWED_UNDEFINED']))
        # The kernel never executes x87/MMX/SSE code outside its context switch.
        text = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(combined)],
                              capture_output=True, text=True, check=True).stdout
        mnemonics = {m.group(1) for m in re.finditer(r'^\s*[0-9a-f]+:\s+([a-z0-9]+)', text, re.M)}
        floating = {m for m in mnemonics if re.match(r'^(f[a-z0-9]+|.*[sp][sd]|cvt.*|movdq.*|emms|p[a-z]+[bwdq])$', m)
                    and m not in {'push', 'pop', 'pushl', 'popl', 'pushw', 'popw'}}
        self.assertFalse(floating, sorted(floating))
        # A soft-float run-time routine must never call itself (an optimiser
        # can turn a bit test on a double back into a floating comparison).
        for routine in re.finditer(r'^[0-9a-f]+ <(__[a-z0-9]+df[a-z0-9]*|__fix[a-z0-9]+|__float[a-z0-9]+)>:\n(.*?)(?=^\n|\Z)', text, re.M | re.S):
            self.assertNotIn(f'<{routine.group(1)}>', routine.group(2), routine.group(1))
        # The platform glue under the kernel's own warning set.
        glue = []
        for name in ('driver.c', 'ddx.c'):
            obj = out / ('glue_' + name.replace('.c', '.o'))
            run(['clang', *cflags, '-I', ROOT / 'src/kernel/include', '-c', VIDEO / 's3virge' / name, '-o', obj])
            glue.append(obj)
        # Everything the glue takes from the port is exported by it.
        wanted = set()
        for obj in glue:
            listing = subprocess.run(['llvm-nm', '-u', str(obj)], capture_output=True, text=True, check=True).stdout
            wanted |= {l.split()[-1] for l in listing.splitlines() if l.split()[-1].startswith(('s3v_', 'xddx_'))}
        self.assertTrue(wanted)
        self.assertLessEqual(wanted, exported, sorted(wanted - exported))

    def test_wiring_and_removal(self):
        builder = (ROOT / 'scripts/build_kernel.py').read_text()
        self.assertIn('drivers/video/s3virge/build.py', builder)
        self.assertIn('"s3virge/driver.c"', builder)
        self.assertIn('"s3virge/ddx.c"', builder)
        # The independent ViRGE engine and 3D candidate are gone, everywhere.
        for old in ('engine.c', 'registers.h', 'virge3d.c', 'virge3d.h', 'virge3d_probe.c'):
            self.assertFalse((VIDEO / 's3virge' / old).exists(), old)
            self.assertNotIn(f's3virge/{old}', builder)
        for old in ('test_virge3d.py', 'virge3d_backend_test.c', 'virge3d_model.h', 'win32/gl/virge_engine.c'):
            self.assertFalse((HOST / old).exists(), old)
        legacy = (VIDEO / 's3legacy/private.h').read_text()
        self.assertNotIn('s3virge_backend', legacy)
        driver = (VIDEO / 's3virge/driver.c').read_text()
        for register in ('0xA500', '0xa500', 'CMD_SET', 'outb(0x3d4', 'cr_write'):
            self.assertNotIn(register, driver, 'the glue programs no register')
        # fx-gpuhist round 20 (round 27 addendum 2): the driver's one render3d entry is the historical Mesa 6.5.3 client's
        # DRM frontend (s3v_3d_drm.c on the retained DRI1 owner and the D5 verifier in historical/), never a bespoke engine
        # in the glue: exactly one .render3d, backed by s3virge_3d_backend, which s3v_3d_drm.c defines over historical/.
        self.assertEqual(driver.count('.render3d'), 1)
        self.assertIn('.render3d = &render_family', driver)
        self.assertIn('.backend = s3virge_3d_backend', driver)
        frontend = (VIDEO / 's3virge/s3v_3d_drm.c').read_text()
        self.assertIn('const struct render3d_backend *s3virge_3d_backend(void)', frontend)
        self.assertIn('#include "../historical/s3v_3d_owner.h"', frontend)
        self.assertIn('#include "../historical/dri_owner.h"', frontend)
        for device in ('0x5631', '0x883d', '0x8a01', '0x8a10', '0x8c01', '0x8c03', '0x8904', '0x8a13'):
            self.assertIn(device, driver)
        # fx-kmod K2: the registry keeps the stable ID as a manifest stub; the provider is
        # S3.CKM's (s3legacy/module.c), never named by built-in code.
        registry = (VIDEO / 'registry.c').read_text()
        self.assertIn('{"s3virge"}', registry)
        self.assertNotIn('&s3virge_driver', registry)
        module = (VIDEO / 's3legacy/module.c').read_text()
        self.assertIn('.ops = &s3virge_driver', module)
        self.assertIn('.id = "s3virge"', module)
        runner = (ROOT / 'scripts/test/host_kernel_tests.sh').read_text()
        self.assertIn('test_s3virge_ddx.py', runner)
        self.assertNotIn('test_virge3d.py', runner)


if __name__ == '__main__':
    os.environ.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
    unittest.main()

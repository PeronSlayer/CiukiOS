#!/usr/bin/env python3
"""fx-svga round 2 host gate: the X.Org VMware DDX port (xf86-video-vmware
13.4.0, legacy path) on the shared xddx layer. No image, no guest.

  integrity   upstream/ is the release byte for byte (SHA256SUMS, archive
              hash), the generated view ciuki/gen/vmware.c is current and
              differs from upstream only by its marked CiukiOS blocks, and
              PATCHES.md documents every item the port references;
  path        the build never defines BUILD_VMWGFX, so vmware_bootstrap.c
              hooks the legacy path (configure.ac, vmware_bootstrap.c);
  citations   every protocol number of tests/host/vmware_ddx_model.h names
              its line in the driver's svga_reg.h/guest_os.h;
  softfloat   xddx/softfloat.c's binary32 operations equal the host's;
  model       every driver source + X server vgaHW, through the xddx layer,
              against the SVGA II model (VirtualBox, QEMU v11 and protocol
              variant profiles) with ASan/UBSan, and the same scenarios in a
              32-bit build without x87/SSE (the driver's float arithmetic on
              xddx/softfloat.c) with identical register-sequence digests;
  owner       fx-svga round 3: drivers/video/vmwaresvga/ddx.c, the SVGA II 2D
              owner's event mapping, on the real port and the same model
              (attach and lend, cursor windows, damage windows, the 3D
              hand-over of design S3, LeaveVT/EnterVT, refusals, a wedged
              device) and the device work of each operation (measurement);
  target      every source compiles with the kernel's flags, the combined
              object exports only vmware_port_*, needs nothing but the
              kernel's C subset, and contains no FPU/SSE instruction.
"""
from pathlib import Path
import hashlib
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
DDX = ROOT / 'third_party/xf86-video-vmware-13.4.0'
RECIPE = runpy.run_path(str(VIDEO / 'vmwaresvga/ddx/build.py'))
ARCHIVE_SHA256 = 'aed31ee5ed5ecc6e2226705383e7ad06f7602c1376a295305f376b17af3eb81a'
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
STRICT = ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']
DEFINES = list(RECIPE['DEFINES'])


def run(argv, **kw):
    return subprocess.run([str(c) for c in argv], check=True, **kw)


def is_port(source):
    """CiukiOS code (strict warnings, UBSan) as opposed to imported code."""
    return not ({'upstream', 'gen', 'xorg-server-headers'} & set(source.parts))


def kernel_flags():
    spec = importlib.util.spec_from_file_location('vmw_kernel_flags', ROOT / 'scripts/build_kernel.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.CFLAGS, module.KERNEL_FRAME_LIMIT


class VmwareDdx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='vmware-ddx-', dir=folder)
        cls.out = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def build(self, name, bits, test='vmware_ddx_test.c', extra=()):
        out = self.out / name
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (source.stem + '.o')
            if bits == 64:
                flags = ['-std=gnu99', '-O1', '-g', *RECIPE['includes'](False), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H',
                         *DEFINES]
                flags += [*STRICT, *SANITIZE] if is_port(source) else ['-w', '-fsanitize=address', '-fno-omit-frame-pointer']
            else:
                flags = ['-m32', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-mno-80387', '-mno-sse',
                         '-mno-sse2', '-mno-mmx', '-fno-strict-aliasing', '-std=gnu99', '-O2', '-g', '-Wno-everything',
                         *RECIPE['includes'](True), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H', *DEFINES]
            run(['clang', *flags, '-c', source, '-o', obj])
            objects.append(obj)
        binary = out / 'test'
        common = ['-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', *STRICT, '-I', DDX / 'ciuki', '-I', HOST,
                  '-I', ROOT / 'src/kernel/include', HOST / test, *extra, *objects, '-o', binary]
        run(['clang', *(SANITIZE if bits == 64 else ['-m32']), *common])
        return binary

    def test_integrity_and_generated_view(self):
        run([sys.executable, '-B', DDX / 'ciuki/generate.py', '--check'])
        record = (DDX / 'UPSTREAM.json').read_text()
        self.assertIn(ARCHIVE_SHA256, record)
        for archive in (ROOT / 'build/downloads/svga/xf86-video-vmware-13.4.0.tar.xz',
                        ROOT.parent / 'CiukiOS/build/downloads/f7-sources/xorg/xf86-video-vmware-13.4.0.tar.xz'):
            if archive.is_file():
                self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), ARCHIVE_SHA256)
        patches = (DDX / 'PATCHES.md').read_text()
        self.assertIn('No upstream file is modified', patches)
        self.assertEqual(set(RECIPE['GENERATED']), {'vmware.c'})
        upstream = (DDX / 'upstream/src/vmware.c').read_text().splitlines()
        view = (DDX / 'ciuki/gen/vmware.c').read_text().splitlines()
        changed = [line for line in view if line not in upstream]
        self.assertTrue(any('CiukiOS view (PATCHES.md item' in line for line in changed), changed)
        self.assertLessEqual(len(changed), 40, changed)
        missing = {l.strip() for l in upstream} - {l.strip() for l in view}
        self.assertFalse(missing, sorted(missing)[:10])
        # every item the port and the view reference is documented
        referenced = set()
        for text in ((DDX / 'ciuki/vmware_port.c').read_text(), (DDX / 'ciuki/gen/vmware.c').read_text(),
                     (DDX / 'ciuki/config.h').read_text(), (DDX / 'ciuki/vmware_port.h').read_text()):
            referenced |= {int(n) for n in re.findall(r'PATCHES\.md,? items? (\d+)', text)}
            for a, b in re.findall(r'PATCHES\.md,? items (\d+) and (\d+)', text):
                referenced |= {int(a), int(b)}
        documented = {int(n) for n in re.findall(r'^\| (\d+) \|', patches, re.M)}
        self.assertTrue(referenced, 'no PATCHES.md references found')
        self.assertLessEqual(referenced, documented, sorted(referenced - documented))
        print(f'vmware DDX: release intact, view current ({len(changed)} added lines), PATCHES.md items {sorted(documented)}')

    def test_legacy_path(self):
        configure = (DDX / 'upstream/configure.ac').read_text().splitlines()
        self.assertIn('AC_DEFINE([BUILD_VMWGFX], 1', configure[152])
        self.assertIn('BUILD_VMWGFX=no', configure[116])  # PKG_CHECK_MODULES([LIBDRM]...)
        self.assertIn('[BUILD_VMWGFX=no])', configure[127])  # xatracker >= 0.4.0
        bootstrap = (DDX / 'upstream/src/vmware_bootstrap.c').read_text().splitlines()
        self.assertEqual(bootstrap[231].strip(), '#ifdef BUILD_VMWGFX')
        self.assertIn('Driver was compiled without KMS- and 3D support.', bootstrap[247])
        self.assertIn('vmwlegacy_hookup(pScrn);', bootstrap[257])
        config = (DDX / 'ciuki/config.h').read_text()
        self.assertNotRegex(config, r'#define\s+BUILD_VMWGFX')
        for source in RECIPE['sources']():
            self.assertNotIn('vmwgfx/', str(source.relative_to(ROOT)))
            self.assertNotIn('/saa/', str(source))
        flags = ' '.join(RECIPE['flags'](4096))
        self.assertNotIn('BUILD_VMWGFX', flags)

    def test_model_citations(self):
        model = (HOST / 'vmware_ddx_model.h').read_text()
        files = {name: (DDX / 'upstream/src' / name).read_text().splitlines() for name in ('svga_reg.h', 'guest_os.h')}
        count = 0
        for name, line, symbol in re.findall(r'/\* (svga_reg\.h|guest_os\.h):(\d+) (\w+) \*/', model):
            text = files[name][int(line) - 1]
            self.assertRegex(text, r'\b' + symbol + r'\b', f'{name}:{line} does not define {symbol}')
            count += 1
        self.assertGreaterEqual(count, 70)
        qemu = ROOT / 'build/downloads/svga/qemu/vmware_vga-v11.0.0.c'
        if qemu.is_file():
            lines = qemu.read_text().splitlines()
            self.assertIn('SVGA_CAP_RECT_FILL', lines[171])
            self.assertIn('SVGA_FIFO_SIZE         0x10000', lines[117])
            self.assertIn('case SVGA_REG_CAPABILITIES:', lines[897])
        print(f'model: {count} protocol numbers match their header lines')

    def test_softfloat_single(self):
        binary = self.out / 'softfloat'
        run(['clang', '-std=c17', '-O1', '-g', *STRICT, *SANITIZE, HOST / 'vmware_ddx_softfloat_test.c',
             VIDEO / 'xddx/softfloat.c', '-o', binary])
        done = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600)
        self.assertEqual(done.returncode, 0, done.stderr[-3000:])
        self.assertIn('binary32 soft-float: PASS', done.stderr)
        print(done.stderr.strip().splitlines()[-1])

    def test_model_and_digests(self):
        outputs = {}
        for bits in (64, 32):
            with self.subTest(bits=bits):
                binary = self.build(f'model{bits}', bits)
                if bits == 32 and os.environ.get('CIUKI_SKIP_I386') == '1':
                    print('SKIP i386 VMware digest execution: model compiled; lead reruns outside sandbox')
                    continue
                done = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600)
                self.assertEqual(done.returncode, 0, done.stderr[-4000:])
                self.assertIn('VMware DDX port: PASS', done.stderr)
                print(f'{bits}-bit build: ' + done.stderr.strip().splitlines()[-2])
                done = subprocess.run([str(binary), '--digests'], capture_output=True, text=True, timeout=600)
                self.assertEqual(done.returncode, 0, done.stderr[-4000:])
                outputs[bits] = done.stdout
        self.assertGreaterEqual(len(outputs[64].splitlines()), 20)
        if os.environ.get('CIUKI_SKIP_I386') == '1':
            self.skipTest('native model passed; i386 digest comparison requires lead outside sandbox')
        self.assertEqual(outputs[64], outputs[32], 'register sequences differ between the native and soft-float builds')
        print(f'register sequences: {len(outputs[64].splitlines())} digests equal in the native and soft-float builds')

    def test_owner_glue(self):
        # fx-svga round 3: drivers/video/vmwaresvga/ddx.c (the 2D owner's
        # event mapping) on the real port and the same model, ASan/UBSan;
        # --measure prints the device work of each owner operation.
        binary = self.build('owner', 64, 'vmware_owner_test.c', [VIDEO / 'vmwaresvga/ddx.c'])
        done = subprocess.run([str(binary), '--measure'], capture_output=True, text=True, timeout=600)
        self.assertEqual(done.returncode, 0, done.stderr[-4000:] + done.stdout[-2000:])
        self.assertIn(' 0 failures', done.stdout)
        for line in done.stdout.splitlines():
            if line.startswith('MEASURE') or line.startswith('vmware owner glue'):
                print(line)

    def test_target_object(self):
        cflags, frame_limit = kernel_flags()
        out = self.out / 'target'
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (source.stem + '.o')
            run(['clang', *cflags, *RECIPE['flags'](frame_limit), *RECIPE['includes'](), '-c', source, '-o', obj])
            objects.append(obj)
        combined = RECIPE['combine'](lambda argv: run(argv), objects, out / 'vmware_ddxport.o')
        symbols = subprocess.run(['llvm-nm', str(combined)], capture_output=True, text=True, check=True).stdout
        exported, undefined = set(), set()
        for line in symbols.splitlines():
            kind, name = line.split()[-2], line.split()[-1]
            if kind == 'U':
                undefined.add(name)
            elif kind.isupper():
                exported.add(name)
        self.assertTrue(exported and all(n.startswith('vmware_port_') for n in exported), sorted(exported))
        header = (DDX / 'ciuki/vmware_port.h').read_text()
        declared = set(re.findall(r'\b(vmware_port_\w+)\(', header))
        self.assertEqual(exported, declared)
        self.assertLessEqual(undefined, RECIPE['ALLOWED_UNDEFINED'], sorted(undefined - RECIPE['ALLOWED_UNDEFINED']))
        text = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(combined)],
                              capture_output=True, text=True, check=True).stdout
        mnemonics = {m.group(1) for m in re.finditer(r'^\s*[0-9a-f]+:\s+([a-z0-9]+)', text, re.M)}
        floating = {m for m in mnemonics if re.match(r'^(f[a-z0-9]+|.*[sp][sd]|cvt.*|movdq.*|emms|p[a-z]+[bwdq])$', m)
                    and m not in {'push', 'pop', 'pushl', 'popl', 'pushw', 'popw'}}
        self.assertFalse(floating, sorted(floating))
        print(f'vmware i686: {len(objects)} objects, {len(exported)} vmware_port_* exports, '
              f'frame limit {frame_limit}, no FPU/SIMD, undefined {sorted(undefined)}')


if __name__ == '__main__':
    unittest.main()

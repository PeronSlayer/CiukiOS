"""fx-gap61 (mach64ddx) host gate: the X.Org Mach64 DDX port. No image, no guest.

  integrity   upstream/ is the xf86-video-mach64 6.9.7 release byte for byte
              (SHA256SUMS, archive hash) and the generated compilation views
              (atipreinit.c, atilock.c, aticonsole.c, atimode.c) are current
              and differ from upstream only by their marked CiukiOS blocks;
  chips       the port's and the kernel driver's PCI tables are upstream's
              Mach64PciChipsets;
  model       every driver source of the i386 build + X server vgaHW, through
              the shared xddx layer, against the Rage Mobility / Rage Pro
              register model (panel, CRT modes, VT switch, 2D pixels, cursor,
              DPMS, DRI hand-back, engine fault bound) with ASan/UBSan;
  digests     the register-sequence digest of every scenario equals the
              reviewed golden file in the native build AND in a 32-bit build
              without x87/SSE (the driver's double arithmetic on
              xddx/softfloat.c, the kernel's configuration);
  glue        drivers/video/mach64/ddx.c on the same model;
  driver      drivers/video/mach64/driver.c with the production registry,
              fbdev presenter and activation probe, ddx.c, engine.c and the
              port, the model behind the driver's own leases (mach64ddx2:
              selection, leases, marker, kept picture, fallbacks, video BIOS
              image, chip variants, 3D gate, mode provider);
  target      every source compiles with the kernel's flags, the combined
              object exports only m64_port_*, needs nothing but the kernel's C
              subset, contains no FPU/SSE instruction; the kernel glue
              compiles and takes nothing else from the port;
  wiring      the build and the removal of the Haiku-derived 2D owner.
"""
from pathlib import Path
import os
import hashlib
import importlib.util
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
        # The compiled differences from the release are the documented,
        # marked CiukiOS blocks of the generated views (PATCHES.md 3, 12, 13).
        recipe_views = set(RECIPE['GENERATED'])
        self.assertEqual(recipe_views, {'atipreinit.c', 'atilock.c', 'aticonsole.c', 'atimode.c'})
        # atipreinit.c: item 3 (lowmem2) adds the heap-buffer wrapper of
        # ATIPreInit (13 lines) to the item 12 block and the header.
        limits = {'atipreinit.c': 29, 'atilock.c': 20, 'aticonsole.c': 12, 'atimode.c': 10}
        for name in sorted(recipe_views):
            upstream = (DDX / 'upstream/src' / name).read_text().splitlines()
            view = (DDX / 'ciuki/gen' / name).read_text().splitlines()
            changed = [line for line in view if line not in upstream]
            self.assertTrue(any('CiukiOS view (PATCHES.md item' in line for line in changed), (name, changed))
            self.assertLessEqual(len(changed), limits[name], (name, changed))
            # nothing of upstream was dropped (blocks may be re-indented)
            missing = {l.strip() for l in upstream} - {l.strip() for l in view}
            if name == 'atipreinit.c':  # item 3 replaces the stack array by the wrapper's heap buffer
                missing.discard('CARD8            BIOS[BIOS_SIZE];')
            self.assertFalse(missing, (name, sorted(missing)[:10]))
        view = (DDX / 'ciuki/gen/atipreinit.c').read_text()
        # lowmem2: no 64 KiB image storage; the wrapper allocates and frees it.
        self.assertNotIn('static CARD8     BIOS[BIOS_SIZE];', view)
        self.assertIn('#define BIOS (*ciuki_bios)', view)
        self.assertIn('ciuki_bios = calloc(1, sizeof(*ciuki_bios));', view)
        self.assertIn('    free(ciuki_bios);', view)
        self.assertIn('BIOSSize = xddx_video_bios(pScreenInfo, BIOS, BIOS_SIZE);', view)
        for item in ('| 12 |', '| 13 |'):
            self.assertIn(item, patches)

    def test_chip_tables(self):
        upstream = (DDX / 'upstream/src/atimach64probe.c').read_text()
        table = upstream[upstream.index('Mach64PciChipsets[] = {'):]
        table = table[:table.index('{-1, -1, RES_UNDEFINED}')]
        defines = dict(re.findall(r'#define (PCI_CHIP_MACH64\w+)\s+(0x[0-9A-Fa-f]+)', upstream))
        rows = [(chip, int(defines[name], 16)) for chip, name in re.findall(r'\{(ATI_CHIP_\w+),\s+(PCI_CHIP_MACH64\w+)', table)]
        self.assertEqual(len(rows), 34)
        port = (DDX / 'ciuki/m64_port.c').read_text()
        mine = [(chip, int(dev, 16)) for dev, chip in re.findall(r'\{(0x[0-9a-f]{4}), (ATI_CHIP_\w+)\}', port)]
        self.assertEqual(mine, rows)
        driver = (VIDEO / 'mach64/driver.c').read_text()
        matches = [int(d, 16) for d in re.findall(r'\{0x1002,(0x[0-9a-f]{4}),3,255\}', driver)]
        self.assertEqual(matches, [d for _, d in rows])
        match = upstream[upstream.index('mach64_device_match[] = {'):]
        match = match[:match.index('};')]
        self.assertEqual(sorted(int(defines[n], 16) for n in re.findall(r'ATI_DEVICE_MATCH\( (PCI_CHIP_MACH64\w+)', match)),
                         sorted(d for _, d in rows))
        print('chip tables: 34 ids, port and kernel driver equal to upstream Mach64PciChipsets/mach64_device_match')

    def test_model_and_digests(self):
        golden = (HOST / 'mach64_ddx_golden.txt').read_text()
        self.assertGreaterEqual(len(golden.splitlines()), 20)
        for bits in ((64,) if os.environ.get('CIUKI_DDX_NATIVE_ONLY') == '1' else (64, 32)):
            with self.subTest(bits=bits):
                if bits == 32 and os.environ.get("CIUKI_SKIP_H1") == "1":
                    self.skipTest("i386 H1 execution excluded; lead reruns outside sandbox")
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

    def test_driver_fixture(self):
        binary = self.build('driver', 64, 'mach64_driver_test.c',
                            [HOST / 'mach64_driver_model.c', VIDEO / 'mach64/ddx.c', VIDEO / 'mach64/engine.c',
                             HOST / 'display_driver_stubs.c', ROOT / 'src/kernel/lib/fmt.c'])
        done = subprocess.run([str(binary)], capture_output=True, text=True, timeout=300)
        self.assertEqual(done.returncode, 0, (done.stdout[-3000:], done.stderr[-3000:]))
        self.assertIn('Mach64 kernel driver fixture: PASS', done.stdout)
        print(done.stdout.strip())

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
        for old in ('mach64_engine_test.c', 'mach64_fixture.h'):
            self.assertFalse((HOST / old).exists(), old)
        # mach64_driver_test.c is the DDX owner's fixture, not the Haiku one.
        fixture = (HOST / 'mach64_driver_test.c').read_text()
        self.assertNotIn('#include "mach64_fixture.h"', fixture)
        self.assertIn('mach64_driver_model.h', fixture)
        # lead decisions 2026-11-20: start keeps the firmware scanout, the
        # mode provider is wired, the video BIOS image reaches the port
        self.assertIn('m64_port_attach', (VIDEO / 'mach64/ddx.c').read_text())
        self.assertIn('.modes=&modes', driver)
        self.assertIn('.rom=sv_rom', driver)


if __name__ == '__main__':
    unittest.main()

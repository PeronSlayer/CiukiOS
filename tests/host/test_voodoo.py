"""fx-voodoo12: kernel owner of the 3dfx Voodoo Graphics (121a:0001) and
Voodoo2 (121a:0002) add-in boards (src/kernel/drivers/video/voodoo).

voodoo_test.c runs the real voodoo_hw.c, voodoo_verify.c and voodoo_owner.c
on the chip model of voodoo_model.h: board bring-up and detection by the
Glide init library's own method over a matrix of boards (one or two TMUs,
2-12 MiB, three DACs), the PCI initEnable sequence, the session video mode
and clocks, the pass-through relay as a second display owner (grant,
release, mode change, crash), packets and records through the verifier
(acceptance, every refusal touching nothing, the command FIFO ring wrap,
the window copy), a hung engine (bounded, monitor returned) and the wire
dispatch. The kernel files are also compiled with the kernel's flags and
checked for FPU instructions; the vendored upstream bytes are checked
against their SHA256SUMS. ASan and UBSan. No guest, no image, no hardware.
"""
from pathlib import Path
import hashlib
import importlib.util
import json
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VOODOO = ROOT / 'src/kernel/drivers/video/voodoo'
SOURCES = ('voodoo_hw', 'voodoo_verify', 'voodoo_owner')
SCENARIOS = ('init', 'relay', 'triangle_cvg', 'triangle_sst1', 'fault', 'pick', 'wire')


def run(argv, **kw):
    return subprocess.run([str(a) for a in argv], check=True, **kw)


class VoodooOwner(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='voodoo-', dir=folder)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = Path(cls.temp.name) / 'test'
        run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-I', ROOT,
             '-I', ROOT / 'src/kernel/include', ROOT / 'tests/host/voodoo_test.c',
             *[VOODOO / (s + '.c') for s in SOURCES], '-lm', '-o', cls.binary])

    def test_scenarios(self):
        for name in SCENARIOS:
            with self.subTest(name=name):
                done = subprocess.run([str(self.binary), name], capture_output=True, text=True, timeout=600)
                self.assertEqual(done.returncode, 0, done.stderr[-3000:])
                self.assertIn(f'voodoo {name}: PASS', done.stderr)

    def test_kernel_objects(self):
        spec = importlib.util.spec_from_file_location('kernel_flags', ROOT / 'scripts/build_kernel.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        out = Path(self.temp.name)
        objects = []
        for source in SOURCES:
            obj = out / ('kernel_' + source + '.o')
            run(['clang', *module.CFLAGS, '-I', ROOT / 'src/kernel/include', '-c', VOODOO / (source + '.c'), '-o', obj])
            objects.append(obj)
        run(['ld.lld', '-m', 'elf_i386', '-r', *objects, '-o', out / 'voodoo.o'])
        listing = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(out / 'voodoo.o')],
                                 capture_output=True, text=True, check=True).stdout
        mnemonics = set(re.findall(r'^\s+[0-9a-f]+:\s+([a-z][a-z0-9.]*)', listing, re.M))
        self.assertIn('retl', mnemonics)
        fpu = {m for m in mnemonics if m.startswith('f') or m.endswith(('ps', 'pd')) or m in ('emms', 'movd', 'movq')}
        self.assertEqual(fpu, set(), 'kernel code must not use the FPU')
        # Round 1: the owner is not linked into the kernel image yet; the
        # binding (PCI claim, DRM control, process exit and presenter hooks)
        # is the next lane of the contract.
        self.assertNotIn('voodoo/', (ROOT / 'scripts/build_kernel.py').read_text())

    def test_vendored_bytes(self):
        sums = {}
        for line in (ROOT / 'third_party/glide3x/SHA256SUMS').read_text().splitlines():
            digest, path = line.split('  ', 1)
            sums[path] = digest
        new = [p for p in sums if p.startswith(('glide3x/sst1/', 'glide3x/cvg/'))]
        self.assertGreaterEqual(len(new), 140)
        for path in new:
            data = (ROOT / 'third_party/glide3x' / path).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), sums[path], path)
        for path in ('glide3x/cvg/init/util.c', 'glide3x/cvg/init/sst1init.c', 'glide3x/cvg/init/video.c',
                     'glide3x/cvg/init/info.c', 'glide3x/cvg/init/dac.c', 'glide3x/cvg/glide3/src/gsst.c',
                     'glide3x/cvg/incsrc/cvgdefs.h', 'glide3x/cvg/incsrc/fxhal.h', 'glide3x/sst1/incsrc/sst.h',
                     'glide3x/sst1/init/initvg/util.c', 'glide3x/sst1/init/initvg/video.c', 'glide3x/sst1/init/sst1init.h'):
            self.assertIn(path, sums)
        self.assertNotIn('glide3x/sst1/init/vg96drvr.c', sums)
        mesa = ROOT / 'third_party/mesa-7.7.1'
        up = json.loads((mesa / 'UPSTREAM.json').read_text())
        self.assertEqual(up['archive_sha256'], 'dc44f73e50d2ccdb96e7b72cc71e56024c198a228112c69c5e86dbc610fd4e84')
        listed = dict(line.split('  ', 1)[::-1] for line in (mesa / 'SHA256SUMS').read_text().splitlines())
        self.assertEqual(listed, up['files'])
        self.assertEqual(len([p for p in listed if p.startswith('src/mesa/drivers/glide/')]), 15)
        for path, digest in listed.items():
            self.assertEqual(hashlib.sha256((mesa / path).read_bytes()).hexdigest(), digest, path)
        # The upstream facts the owner's relay follows: grSstControl
        # ACTIVATE gives the monitor to the board, DEACTIVATE to the VGA.
        gsst = (ROOT / 'third_party/glide3x/glide3x/cvg/glide3/src/gsst.c').read_text(errors='replace')
        self.assertIn('case GR_CONTROL_DEACTIVATE:\n        passFlag = FXTRUE;', gsst)
        self.assertIn('if (isValidP) sst1InitVgaPassCtrl(gc->base_ptr, passFlag);', gsst)
        sst1init = (ROOT / 'third_party/glide3x/glide3x/cvg/init/sst1init.c').read_text(errors='replace')
        self.assertIn('sst1BoardInfo[BoardNumber].vgaPassthruDisable = SST_EN_VGA_PASSTHRU;', sst1init)
        fxglidew = (mesa / 'src/mesa/drivers/glide/fxglidew.c').read_text()
        self.assertIn('case GR_CONTROL_ACTIVATE:\n      grEnable(GR_PASSTHRU);', fxglidew)


if __name__ == '__main__':
    unittest.main()

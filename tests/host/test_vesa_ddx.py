"""fx-vesaddx: the ported X.Org VESA driver (xf86-video-vesa 2.3.0 with the
xorg-server 1.7.7 VBE module) as the generic display driver.

Host gate: pristine upstream trees and current generated views, the driver
model against a VBE BIOS/VGA/banked-window model with sanitizers, the
registry hand-off, the canonical i686 kernel flags (no FPU, bounded frames,
only kernel-provided symbols), and the absence of independent VBE
mode-setting code in the kernel. No image, no guest boot.
"""
from pathlib import Path
import json
import re
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DDX = ROOT / 'src/kernel/drivers/video/vesa/ddx.c'
RECIPE = ROOT / 'scripts' / ('build_' + 'kernel.py')
HOST = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all']


class VesaDdxTests(unittest.TestCase):
    def folder(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        return tempfile.TemporaryDirectory(prefix='vesa-ddx-', dir=out)

    def test_pristine_upstream_and_generated_views(self):
        for script in ('src/kernel/drivers/video/xddx/generate.py',
                       'third_party/xf86-video-vesa-2.3.0/ciuki/generate.py'):
            subprocess.run([sys.executable, '-B', str(ROOT / script), '--check'], check=True)
        vesa = json.loads((ROOT / 'third_party/xf86-video-vesa-2.3.0/UPSTREAM.json').read_text())
        self.assertEqual(vesa['archive_sha256'], '8ed85a0e94523539d81d5ae6639fa22ceb1c1e3baf89128915db65d4d2900d7a')
        for name in ('xorg-server-headers',):
            record = json.loads((ROOT / 'third_party' / name / 'UPSTREAM.json').read_text())
            self.assertEqual(record['archive_sha256'], '54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff')
        # The complete driver release is present, not a selection.
        listed = (ROOT / 'third_party/xf86-video-vesa-2.3.0/SHA256SUMS').read_text()
        for name in ('upstream/src/vesa.c', 'upstream/src/vesa.h', 'upstream/COPYING', 'upstream/configure.ac',
                     'upstream/man/vesa.man', 'upstream/ChangeLog'):
            self.assertIn('  ' + name + '\n', listed)
        # Every documented patch id is one the generators apply, and the reverse.
        applied = set()
        for path in (ROOT / 'src/kernel/drivers/video/xddx/gen', ROOT / 'third_party/xf86-video-vesa-2.3.0/ciuki/gen'):
            for view in path.iterdir():
                head = view.read_text(encoding='latin-1').split('\n', 2)[1]
                applied |= {token.split('(')[0] for token in head.split('Patches applied: ')[1].split('.')[0].split()}
        documented = set()
        for name in ('xf86-video-vesa-2.3.0', 'xorg-server-headers'):
            documented |= set(re.findall(r'^\| ([A-Z]\d) \|', (ROOT / 'third_party' / name / 'PATCHES.md').read_text(), re.M))
        applied.discard('none')
        self.assertEqual(applied, documented)
        self.assertEqual(applied, {'I1', 'V1', 'V2', 'V3', 'B1', 'B2', 'B3', 'B4', 'B5', 'B6', 'M1', 'M2'})

    def test_driver_model(self):
        with self.folder() as temp:
            binary = Path(temp) / 'vesa_ddx_test'
            subprocess.run([*HOST, str(ROOT / 'tests/host/vesa_ddx_test.c'), str(DDX), '-o', str(binary)], check=True)
            done = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            out = done.stdout
            self.assertEqual(out.count('PASS vesa ddx:'), 10, out)

    def test_windowed_frame_buffer_in_fbdev(self):
        # An adapter without a linear frame buffer: production fbdev on a
        # RAM shadow, presented through the firmware-video window sync.
        with self.folder() as temp:
            binary = Path(temp) / 'fbdev_windowed_test'
            subprocess.run([*HOST[:-1], '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/fbdev_windowed_test.c'), '-o', str(binary)], check=True)
            done = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            out = done.stdout
            self.assertIn('fbdev windowed frame buffer: PASS (0 failures)', out)

    def test_generic_adapters_are_handed_to_the_driver(self):
        with self.folder() as temp:
            binary = Path(temp) / 'vesa_handoff_test'
            subprocess.run([*HOST, '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/vesa_handoff_test.c'),
                            str(ROOT / 'tests/host/display_driver_stubs.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_canonical_kernel_flags(self):
        build = runpy.run_path(str(RECIPE))
        self.assertIn('drivers/video/vesa/build.py', RECIPE.read_text())
        with self.folder() as temp:
            for name in ('drivers/video/vesa/ddx.c', 'vm/biosvm.c', 'core/display.c', 'drivers/video/registry.c',
                         'core/selftest_checks.c', 'drivers/fbdev.c', 'drivers/fbdev_window.c'):
                obj = Path(temp) / (name.replace('/', '-') + '.o')
                subprocess.run(['clang', *build['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                                '-I', str(ROOT / 'src/kernel/net/lwip/libc'), '-DCIUKI_BUILD_ID="t"',
                                '-DCIUKI_VERSION="t"', '-c', str(ROOT / 'src/kernel' / name), '-o', str(obj)], check=True)
            obj = Path(temp) / 'drivers-video-vesa-ddx.c.o'
            dis = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(obj)],
                                 capture_output=True, text=True, check=True).stdout
            self.assertEqual(build['audit_disassembly'](dis, {}), [])
            undefined = set(subprocess.run(['llvm-nm', '-u', str(obj)], capture_output=True, text=True,
                                           check=True).stdout.split()) - {'U'}
            self.assertLessEqual(undefined, {'memcpy', 'memset', '__udivdi3', '__stack_chk_fail', '__stack_chk_guard'})
            defined = subprocess.run(['llvm-nm', '--defined-only', str(obj)], capture_output=True, text=True,
                                     check=True).stdout
            for symbol in ('VESA', 'VBESetVBEMode', 'VBEGetModePool', 'VBESaveRestore', 'VBEDPMSSet', 'VBEBankSwitch',
                           'VBEReadPanelID', 'vbeDoEDID', 'vesa_ddx_set_mode', 'vesa_ddx_leave_vt'):
                self.assertRegex(defined, r' [TDB] ' + symbol + r'\n')

    def test_no_independent_vbe_mode_setting_remains(self):
        # The only INT 10h issuers left in the kernel are the VESA driver's
        # transport, an exclusive client's own requests and the VGA text
        # console. No kernel file builds a VBE mode-set, state, palette, DPMS
        # or pixel-clock request of its own.
        # (The DOS VM forwards a guest's own palette and display-start
        # requests, 4F09h/4F07h, through the validated pass-through; the F3
        # probes build guest frames for the virtual BIOS.)
        request = re.compile(r'\.eax\s*=\s*0x4[fF](0[0-5bB]|1[0-5])')
        offenders = [str(path.relative_to(ROOT)) for path in sorted((ROOT / 'src/kernel').rglob('*.[ch]'))
                     if 'probes' not in path.parts and request.search(path.read_text(errors='replace'))]
        self.assertEqual(offenders, [])
        biosvm = (ROOT / 'src/kernel/vm/biosvm.c').read_text()
        issuers = re.findall(r'\.interrupt\s*=\s*0x10\s*,\s*\.eax\s*=\s*([^,}]+)', biosvm)
        self.assertEqual(sorted(issuers), ['0x0F00', '0x0f00', '3', 'mode'])
        for gone in ('fullscreen_saved', 'power_video_saved', 'fullscreen_bytes', 'ciuki_indexed_palette(P2V'):
            self.assertNotIn(gone, biosvm)
        for entry in ('vesa_ddx_set_mode', 'vesa_ddx_leave_vt', 'vesa_ddx_dpms', 'vesa_ddx_palette', 'vesa_ddx_forget'):
            self.assertIn(entry, biosvm)
        # The shared layer and the driver glue hold no VBE function number
        # as a request: those come from the upstream views only.
        for name in ('drivers/video/xddx/server.inc', 'drivers/video/vesa/ddx.c'):
            text = (ROOT / 'src/kernel' / name).read_text()
            self.assertIsNone(re.search(r'->ax\s*=\s*0x4[fF]|\.ax\s*=\s*0x4[fF]', text), name)
        # One shared server layer, no private copy in the driver directory.
        self.assertFalse((ROOT / 'third_party/xf86-video-vesa-2.3.0/ciuki/xserver.h').exists())
        self.assertTrue((ROOT / 'src/kernel/drivers/video/xddx/include/xserver.h').is_file())


if __name__ == '__main__':
    unittest.main()

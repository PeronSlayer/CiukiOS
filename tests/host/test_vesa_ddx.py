"""fx-vesaddx: the ported X.Org VESA driver (xf86-video-vesa 2.3.0 with the
xorg-server 1.7.7 VBE module) as the generic display driver.

Host gate: pristine upstream trees and current generated views, the driver
model against a VBE BIOS/VGA/banked-window model with sanitizers, the
registry hand-off, the canonical i686 kernel flags (no FPU, bounded frames,
only kernel-provided symbols), and the absence of independent VBE
mode-setting code in the kernel. No image, no guest boot.
"""
from pathlib import Path
import argparse
import json
import os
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
                first, head = view.read_text(encoding='latin-1').split('\n', 2)[:2]
                # The pixman matrix view (fx-r300) is documented in its own
                # namespace, third_party/pixman/PATCHES.md; its M ids are not
                # the server's M1/M2 rows.
                if view.name == 'pixman-matrix.c.inc':
                    self.assertIn('M1-M5; see pixman/PATCHES.md', first)
                    pixman = (ROOT / 'third_party/pixman/PATCHES.md').read_text()
                    for ident in ('M1', 'M2', 'M3', 'M4', 'M5'):
                        self.assertRegex(pixman, r'\b' + ident + r'\b')
                    continue
                applied |= {token.split('(')[0] for token in head.split('Patches applied: ')[1].split('.')[0].split()}
        documented = set()
        for name in ('xf86-video-vesa-2.3.0', 'xorg-server-headers'):
            documented |= set(re.findall(r'^\| ([A-Z]\d+) \|', (ROOT / 'third_party' / name / 'PATCHES.md').read_text(), re.M))
        applied.discard('none')
        self.assertEqual(applied, documented)
        self.assertEqual(applied, {'B1', 'B2', 'B3', 'B4', 'B5', 'B6', 'D1', 'D2', 'D3', 'D4', 'D5', 'D6', 'D7', 'E1', 'E10', 'E11', 'E2',
                          'E3', 'E4', 'E5', 'E6', 'E7', 'E8', 'E9', 'H1', 'H10', 'H11', 'H12', 'H13', 'H14', 'H15', 'H16',
                          'H24', 'H25', 'H17', 'H18', 'H19', 'H2', 'H20', 'H22', 'H23', 'H3', 'H4', 'H5', 'H6', 'H7', 'H8', 'H9', 'I1',
                          'I2', 'I3', 'I4', 'I5', 'I6', 'L1', 'L2', 'M1', 'M2', 'O1', 'O3', 'O4', 'O5', 'O6', 'O7', 'O8',
                          'P1', 'Q1', 'Q10', 'Q11', 'Q12', 'Q13', 'Q14', 'Q15', 'Q16', 'Q17', 'Q18', 'Q19', 'Q2', 'Q20',
                          'Q21', 'Q22', 'Q23', 'Q24', 'Q25', 'Q26', 'Q27', 'Q28', 'Q3', 'Q4', 'Q5', 'Q6', 'Q7', 'Q8', 'Q9',
                          'T1', 'T2', 'T3', 'T4', 'T5', 'T6', 'T7', 'T8', 'U0', 'V1', 'V2', 'V3', 'W3', 'W4', 'W5', 'W6',
                          # fx-r300 shared views: xf86Crtc.c, cursor rotation, shrotate.c, rrtransform.c
                          'C1', 'C2', 'C3', 'C4', 'C5', 'H26', 'H27', 'H28', 'W7', 'W8', 'W9', 'W10', 'W11', 'W12',
                          'W13', 'W14', 'R1', 'R2', 'R3', 'R4',
                          # fx-r300 continuation 20: the Render picture layer views
                          'K1', 'K2', 'K3', 'K4', 'K5',
                          # fx-r300 continuation 20, pixman step 4: the xf86Rotate.c view
                          'X1', 'X2', 'X3', 'X4', 'X5', 'X6', 'X7',
                          # fx-r300 c21: backported 80d1a548d6ce (rrtransform.c) and 245cb8e94fd1 (xf86Rotate.c)
                          'R5', 'X8'})

    def test_driver_model(self):
        with self.folder() as temp:
            binary = Path(temp) / 'vesa_ddx_test'
            subprocess.run([*HOST, str(ROOT / 'tests/host/vesa_ddx_test.c'), str(DDX), '-o', str(binary)], check=True)
            done = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            out = done.stdout
            self.assertEqual(out.count('PASS vesa ddx:'), 11, out)

    def test_windowed_frame_buffer_in_fbdev(self):
        # An adapter without a linear frame buffer: production fbdev on a
        # RAM shadow, presented through the firmware-video window sync.
        with self.folder() as temp:
            binary = Path(temp) / 'fbdev_windowed_test'
            subprocess.run([*HOST, '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/fbdev_windowed_test.c'), '-o', str(binary)], check=True)
            done = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            out = done.stdout
            self.assertIn('fbdev windowed frame buffer: PASS (0 failures)', out)

    def test_windowed_console(self):
        with self.folder() as temp:
            binary = Path(temp) / 'console'
            font = Path(temp) / 'font.o'
            subprocess.run(['nasm', '-f', 'elf64', str(ROOT / 'src/kernel/arch/font.asm'), '-o', str(font)],
                           cwd=ROOT, check=True)
            subprocess.run([*HOST, '-DCONSOLE_REAL_FONTS', '-Wl,-z,noexecstack',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/console_latency_test.c'), str(font), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_banked_dos_lease(self):
        with self.folder() as temp:
            binary = Path(temp) / 'display'
            subprocess.run([*HOST, '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/display_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary), 'banked-lease'], check=True)

    def test_generic_adapters_are_handed_to_the_driver(self):
        with self.folder() as temp:
            binary = Path(temp) / 'vesa_handoff_test'
            subprocess.run([*HOST, '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/vesa_handoff_test.c'),
                            str(ROOT / 'tests/host/display_driver_stubs.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_canonical_kernel_flags(self):
        build = runpy.run_path(str(RECIPE))
        recipe = runpy.run_path(str(DDX.parent / 'build.py'))
        self.assertIn('drivers/video/vesa/build.py', RECIPE.read_text())
        with self.folder() as temp:
            for name in ('vm/biosvm.c', 'core/display.c', 'drivers/video/registry.c',
                         'core/selftest_checks.c', 'core/console.c', 'drivers/fbdev.c', 'drivers/fbdev_window.c',
                         'drivers/video/native.c', 'drivers/video/swdib.c',
                         'drivers/video/s3savage/ddx.c', 'drivers/video/s3savage/platform.c'):
                obj = Path(temp) / (name.replace('/', '-') + '.o')
                subprocess.run(['clang', *build['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                                '-I', str(ROOT / 'src/kernel/net/lwip/libc'), '-DCIUKI_BUILD_ID="t"',
                                '-DCIUKI_VERSION="t"', '-c', str(ROOT / 'src/kernel' / name), '-o', str(obj)], check=True)
            parts = []
            for index, source in enumerate(recipe['sources']()):
                part = Path(temp) / f'vesa-part-{index}.o'
                subprocess.run(['clang', *build['CFLAGS'], *recipe['flags'](build['KERNEL_FRAME_LIMIT']),
                                *recipe['includes'](), '-c', str(source), '-o', str(part)], check=True)
                parts.append(part)
            obj = recipe['combine'](lambda args: subprocess.run(args, check=True), parts, Path(temp) / 'vesa.o')
            dis = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(obj)],
                                 capture_output=True, text=True, check=True).stdout
            self.assertEqual(build['audit_disassembly'](dis, {}), [])
            undefined = set(subprocess.run(['llvm-nm', '-u', str(obj)], capture_output=True, text=True,
                                           check=True).stdout.split()) - {'U'}
            self.assertLessEqual(undefined, recipe['ALLOWED_UNDEFINED'])
            defined = subprocess.run(['llvm-nm', '--defined-only', str(obj)], capture_output=True, text=True,
                                     check=True).stdout
            for symbol in ('VESA', 'VBESetVBEMode', 'VBEGetModePool', 'VBESaveRestore', 'VBEDPMSSet', 'VBEBankSwitch',
                           'VBEReadPanelID', 'vbeDoEDID', 'vesa_ddx_set_mode', 'vesa_ddx_leave_vt'):
                self.assertRegex(defined, r' [TtDdBb] ' + symbol + r'\n')
            def globals_of(path):
                output = subprocess.check_output(['llvm-nm', '-g', '--defined-only', str(path)], text=True)
                return {line.split()[-1] for line in output.splitlines() if line.split()}
            driver_symbols = globals_of(obj)
            self.assertTrue(driver_symbols)
            self.assertTrue(all(name.startswith('vesa_ddx_') for name in driver_symbols), sorted(driver_symbols))
            for other in Path(temp).glob('*.o'):
                if other != obj and other not in parts:
                    self.assertEqual(driver_symbols & globals_of(other), set(), str(other))

    def test_no_independent_vbe_mode_setting_remains(self):
        # The only INT 10h issuers left in the kernel are the VESA driver's
        # transport, an exclusive client's own requests and the VGA text
        # console. Direct DOS mode/bank calls stay in two retained-lease
        # helpers; desktop state, palette, DPMS and pixel-clock requests
        # continue to come exclusively from the imported driver.
        # (The DOS VM forwards a guest's own palette and display-start
        # requests, 4F09h/4F07h, through the validated pass-through; the F3
        # probes build guest frames for the virtual BIOS.)
        request = re.compile(r'\.eax\s*=\s*0x4[fF](0[0-5bB]|1[0-5])')
        biosvm = (ROOT / 'src/kernel/vm/biosvm.c').read_text()
        desktop = biosvm
        client = ''
        for start, end in (('static int fullscreen_set_mode(', 'int biosvm_video_fullscreen_begin('),
                           ('int biosvm_video_fullscreen_write(', '/* The exclusive client')):
            body = biosvm[biosvm.index(start):biosvm.index(end, biosvm.index(start))]
            client += body
            desktop = desktop.replace(body, '')
        offenders = []
        for path in sorted((ROOT / 'src/kernel').rglob('*.[ch]')):
            text = desktop if path == ROOT / 'src/kernel/vm/biosvm.c' else path.read_text(errors='replace')
            if 'probes' not in path.parts and request.search(text):
                offenders.append(str(path.relative_to(ROOT)))
        self.assertEqual(offenders, [])
        issuers = re.findall(r'\.interrupt\s*=\s*0x10\s*,\s*\.eax\s*=\s*([^,}]+)', desktop)
        # fx-panelbios: the S3 extension 4F14h (get/set active display,
        # SavageSetPanelEnabled) is not a VBE mode set; it keeps the flat
        # panel lit across the driver's own mode sets (ciuki/panel.h).
        self.assertEqual(sorted(issuers), ['0x0f00', '3', 'CIUKI_PANEL_S3_EXTBIOS'])
        client_issuers = re.findall(r'\.interrupt\s*=\s*0x10\s*,\s*\.eax\s*=\s*([^,}]+)', client)
        self.assertEqual(sorted(client_issuers), ['0x4F01', '0x4F05', 'packed ? 0x4F02 : mode', 'packed ? 0x4F03 : 0x0F00'])
        for gate in ('fullscreen_known(mode,&packed)', 'video_claimed', 'video_owner("fullscreen_set_mode")',
                     'video_owner("fullscreen_write")', 'ddx_ensure()', 'ddx_leave_vt()'):
            self.assertIn(gate, biosvm)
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
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'undefined'), default='address,undefined')
    parser.add_argument('--benchmark', action='store_true')
    parser.add_argument('--dosvm', action='store_true')
    options, rest = parser.parse_known_args()
    HOST = [('-fsanitize=' + options.sanitizer) if f.startswith('-fsanitize=') else f for f in HOST]
    if options.dosvm:
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='vesa-dosvm-', dir=parent) as directory:
            temp = Path(directory)
            subprocess.run([sys.executable, '-B', str(ROOT/'tests/host/vm/prepare_lifecycle.py'), str(ROOT), str(temp)], check=True)
            pool = subprocess.check_output([sys.executable, '-B', str(ROOT/'tests/host/vm/pool_build.py'),
                                            str(ROOT), str(temp), '--plain'], text=True).strip()
            audio = []
            for unit in ('vm_source', 'opl3', 'mixer'):
                obj = temp / (unit + '.o')
                subprocess.run([*HOST, '-include', str(ROOT/'tests/host/vm_audio_shim.h'),
                                '-I', str(ROOT/'src/kernel/include'), '-c', str(ROOT/f'src/kernel/audio/{unit}.c'),
                                '-o', str(obj)], check=True)
                audio.append(str(obj))
            binary = temp/'dosvm'
            sources = ['tests/host/dosvm_test.c', 'tests/host/dosvm_uaddr_model.c',
                       'src/kernel/net/ipx_config.c', 'src/kernel/net/bridge.c',
                       'src/kernel/vm/dosvm_ipx.c', 'src/kernel/vm/dosvm_ne2000.c',
                       'src/kernel/lib/fmt.c', 'src/kernel/lib/sha256.c', 'src/kernel/vm/virtual_vga.c',
                       'src/kernel/vm/virtual_vga_bios.c', 'src/kernel/vm/vga_x86.c', 'src/kernel/vm/vga_presenter.c']
            subprocess.run([*HOST, '-Wno-pointer-to-int-cast', '-ffunction-sections', '-fdata-sections',
                            '-Wl,--gc-sections', '-I', str(ROOT/'src/kernel/include'), '-I', str(temp),
                            *(str(ROOT/p) for p in sources), *audio, pool, '-pthread', '-Wl,-u,pool_fixture_start',
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'CIUKI_VM_VESA_BANKED': '1'})
        raise SystemExit(0)
    if options.benchmark:
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='vesa-window-bench-', dir=parent) as temp:
            binary = Path(temp) / 'benchmark'
            # Timing is an optimized host/model measurement, separate from
            # the sanitizer gate. No sanitizer environment is overridden.
            subprocess.run(['clang', '-std=c17', '-O2', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/host/vesa_ddx_test.c'), str(DDX), '-o', str(binary)], check=True)
            subprocess.run([str(binary), '--benchmark'], check=True)
        raise SystemExit(0)
    sys.argv[1:] = rest
    unittest.main()

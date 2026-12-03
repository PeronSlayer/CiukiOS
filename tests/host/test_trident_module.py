#!/usr/bin/env python3
"""fx-tridentxp round 3: the Trident GL module (ciukigl-trident.dll's sources) on the host.

  * the client/kernel wire numbers (sdk/mesa-historical/trident_wire.h against trident_3d_drm.h);
  * the kernel frontend and its platform units compile with the canonical kernel flags;
  * the module (trident_module.c) with the Mesa 6.5.3 trident client, the CiukiOS renderer, the client library and
    the X-less loader, against a kernel model built from the REAL owner and verifiers, with the independent Blade
    and XP chip models executing every verified stream (tests/host/trident_module_test.c), one process per scenario.
The PE link of the module is tests/host/test_glmodules_image.py.
"""
from pathlib import Path
import os
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
RECIPE = runpy.run_path(str(ROOT / 'sdk/mesa-historical/build.py'))
H = ROOT / 'src/kernel/drivers/video/historical'
KERNEL_UNITS = ('trident_3d_owner.c', 'trident_layout.c', 'dri_alias.c', 'trident_verify.c', 'trident_xp_verify.c')


def defines(path):
    return {m[0]: m[1] for m in re.findall(r'#define\s+(\w+)\s+(\w+u?)\b', Path(path).read_text())}


class TridentWire(unittest.TestCase):
    def test_numbers_match_the_kernel(self):
        client = defines(ROOT / 'sdk/mesa-historical/trident_wire.h')
        kernel = defines(ROOT / 'src/kernel/drivers/video/trident/trident_3d_drm.h')
        for client_name, kernel_name in (('GPUHIST_TRIDENT_DRIVER_ID', 'TRIDENT_DRM_DRIVER_ID'),
                                         ('GPUHIST_TRIDENT_CMD_SUBMIT', 'TRIDENT_DRM_CMD_SUBMIT'),
                                         ('GPUHIST_TRIDENT_CMD_IDLE', 'TRIDENT_DRM_CMD_IDLE'),
                                         ('GPUHIST_TRIDENT_CMD_SWAP', 'TRIDENT_DRM_CMD_SWAP'),
                                         ('GPUHIST_TRIDENT_OPEN_WINDOWED', 'TRIDENT_DRM_OPEN_WINDOWED'),
                                         ('GPUHIST_TRIDENT_REGION_STAGING', 'TRIDENT_DRM_REGION_STAGING'),
                                         ('GPUHIST_TRIDENT_BUFFERS', 'TRIDENT_DRM_BUFFERS'),
                                         ('GPUHIST_TRIDENT_BUFFER_BYTES', 'TRIDENT_DRM_BUFFER_BYTES'),
                                         ('GPUHIST_TRIDENT_TRANSFER_BYTES', 'TRIDENT_DRM_MAX_TRANSFER')):
            self.assertEqual(client[client_name].rstrip('u'), kernel[kernel_name].rstrip('u'), client_name)
        self.assertEqual(client['GPUHIST_TRIDENT_DRIVER_ID'], '21u')
        # the session grants the frontend's buffer count and size (dri.h)
        dri = defines(ROOT / 'src/kernel/drivers/video/trident/dri.h')
        self.assertEqual(dri['TRIDENT_3D_BUFFERS'].rstrip('u'), kernel['TRIDENT_DRM_BUFFERS'].rstrip('u'))
        self.assertEqual(dri['TRIDENT_3D_BUFFER_BYTES'].rstrip('u'), kernel['TRIDENT_DRM_BUFFER_BYTES'].rstrip('u'))
        # the opengl32 family is the DRM driver id
        module_h = (ROOT / 'sdk/win32/opengl32/module.h').read_text()
        self.assertRegex(module_h, r'#define GL_MODULE_FAMILY_TRIDENT 21u')
        # the engines of the client equal the kernel's admission
        wire = (ROOT / 'sdk/mesa-historical/trident_wire.h').read_text()
        verify = (H / 'trident_verify.h').read_text() + (H / 'trident_xp_verify.h').read_text()
        ids = lambda text: sorted(set(re.findall(r'== (0x[0-9a-fA-F]{4})', text)))
        self.assertEqual(ids(wire), ids(verify))

    def test_kernel_frontend_compiles_with_kernel_flags(self):
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        with tempfile.TemporaryDirectory(prefix='trident-frontend-', dir=ROOT / 'build/host') as temp:
            for source in ('drivers/video/trident/trident_3d_drm.c', 'drivers/video/trident/driver.c',
                           'drivers/video/trident/dri_session.c'):
                subprocess.run(['clang', *kernel['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'), '-I',
                                str(ROOT / 'src/kernel'), '-c', str(ROOT / 'src/kernel' / source),
                                '-o', str(Path(temp) / 'x.o')], check=True)


class TridentFrontend(unittest.TestCase):
    def test_real_frontend_on_the_real_transport_and_owner(self):
        """trident_3d_drm.c itself (tests/host/trident_adapter_test.c includes it) over drm.c, render3d.c and the real
        Trident 3D owner; the retained DRI1 owner, the submissions and the driver's platform entries are recorded models."""
        video = ROOT / 'src/kernel/drivers/video'
        with tempfile.TemporaryDirectory(prefix='trident-adapter-', dir=ROOT / 'build/host') as temp:
            binary = Path(temp) / 'adapter'
            subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-Wno-unused-parameter', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT),
                            '-I', str(video / 'historical'), str(ROOT / 'tests/host/trident_adapter_test.c'),
                            str(video / 'drm/drm.c'), str(video / 'render3d.c'), str(video / 'render3d_scalar.c'),
                            *(str(H / n) for n in KERNEL_UNITS), str(ROOT / 'tests/host/display_driver_stubs.c'),
                            '-lm', '-o', str(binary)], check=True)
            done = subprocess.run([str(binary)], env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'), text=True,
                                  capture_output=True, timeout=300)
            self.assertEqual(done.returncode, 0, done.stdout[-2000:] + done.stderr[-3000:])
            self.assertIn('trident adapter: PASS', done.stdout)
            sys.stdout.write(done.stdout)


class TridentModule(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.mkdtemp(prefix='trident-module-', dir=parent)
        out = cls.out = Path(cls.temp)
        mesa = RECIPE['extract'](out)
        RECIPE['patch_build_copy'](mesa)
        driver, count = RECIPE['build'](out, mesa, 'trident')
        # fx-tridentxp round 9 (lead decision 4): the core is built under the full sanitizers. Round 6 exempted UBSan's
        # pointer-overflow check in the core objects for the NULL + offset arithmetic of main/api_validate.c:89 and
        # tnl/t_draw.c:289 under glDrawElements; fx-gpuhist round 25 fixed both lines in the shared build copy
        # (PATCHES.md item 43), so the exemption is gone.
        core, _ = RECIPE['build_core'](out, mesa)
        platform = RECIPE['build_platform'](out, mesa)
        utilities = RECIPE['build_utilities'](out, mesa)
        whole = RECIPE['whole_module'](out, 'trident', driver, core, platform, utilities)
        san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
        kernel = []
        for unit in KERNEL_UNITS:
            obj = out / (unit + '.o')
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                            *san, '-I', str(H), '-I', str(ROOT / 'src/kernel/include'), '-c', str(H / unit),
                            '-o', str(obj)], check=True)
            kernel.append(str(obj))
        cls.san, cls.kernel, cls.whole = san, kernel, whole
        cls.binary = out / 'trident-module-test'
        subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-unused-function', *san, '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'src/kernel/include'),
                        '-I', str(H), str(ROOT / 'tests/host/trident_module_test.c'),
                        str(ROOT / 'sdk/mesa-historical/trident_module.c'), *kernel, str(whole), '-lm', '-lexpat',
                        '-o', str(cls.binary)], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.temp, ignore_errors=True)

    def run_scenario(self, name):
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='print_stacktrace=1')
        done = subprocess.run([str(self.binary), name], cwd=self.out, env=env, text=True, capture_output=True,
                              timeout=600)
        sys.stdout.write(''.join(l + '\n' for l in done.stdout.splitlines() if l.startswith('module:')))
        self.assertEqual(done.returncode, 0, done.stdout[-3000:] + done.stderr[-4000:])
        self.assertIn(f'trident-module {name}: PASS', done.stdout)

    def test_blade_16(self): self.run_scenario('blade16')
    def test_blade_32(self): self.run_scenario('blade32')
    def test_xp_32(self): self.run_scenario('xp32')
    def test_xp_16(self): self.run_scenario('xp16')
    # round 3: points, lines and fog (vendor words on XP, the vendor's CPU fog on the Blade engine)
    def test_prims_blade_16(self): self.run_scenario('prims-blade16')
    def test_prims_blade_32(self): self.run_scenario('prims-blade32')
    def test_prims_xp_32(self): self.run_scenario('prims-xp32')
    def test_prims_xp_16(self): self.run_scenario('prims-xp16')
    # round 6: textured Blade lines/points, wide points, textured and indexed strips; XP texture once, BLEND, clamp
    def test_round6_blade_16(self): self.run_scenario('r6-blade16')
    def test_round6_blade_32(self): self.run_scenario('r6-blade32')
    def test_round6_xp_32(self): self.run_scenario('r6-xp32')
    def test_round6_xp_16(self): self.run_scenario('r6-xp16')
    # round 7: XP textured lines/points, wide points (the vendor's grid), wide lines, BLEND on ALPHA/LUMINANCE_ALPHA
    def test_round7_xp_32(self): self.run_scenario('r7-xp32')
    def test_round7_xp_16(self): self.run_scenario('r7-xp16')
    def test_round8_xp_32(self): self.run_scenario('r8-xp32')   # fx-tridentxp round 8: GL_ARB_multitexture
    def test_round8_xp_16(self): self.run_scenario('r8-xp16')
    def test_round8_blade(self): self.run_scenario('r8-blade')   # the Blade keeps one unit
    def test_window(self): self.run_scenario('window')
    # round 9: a 5:5:5 desktop (the kernel converts the frames; the client keeps the front plane on its CPU path)
    def test_x555_blade(self): self.run_scenario('x555-blade')
    def test_x555_xp(self): self.run_scenario('x555-xp')
    def test_x555_xp9910(self): self.run_scenario('x555-xp9910')
    def test_x555_window_blade(self): self.run_scenario('x555-window-blade')
    def test_x555_window_xp(self): self.run_scenario('x555-window-xp')
    # round 10: double, single, double, double buffered contexts on one device (the loader's drawable goes with its
    # context) at 15, 16 and 32 bpp, lease and window (a window's front buffer is its back plane, shown by the present)
    def test_contexts_blade_15(self): self.run_scenario('ctx-blade15')
    def test_contexts_blade_16(self): self.run_scenario('ctx-blade16')
    def test_contexts_blade_32(self): self.run_scenario('ctx-blade32')
    def test_contexts_xp_15(self): self.run_scenario('ctx-xp15')
    def test_contexts_xp_16(self): self.run_scenario('ctx-xp16')
    def test_contexts_xp_32(self): self.run_scenario('ctx-xp32')
    def test_contexts_window_blade_15(self): self.run_scenario('ctxw-blade15')
    def test_contexts_window_blade_16(self): self.run_scenario('ctxw-blade16')
    def test_contexts_window_blade_32(self): self.run_scenario('ctxw-blade32')
    def test_contexts_window_xp_15(self): self.run_scenario('ctxw-xp15')
    def test_contexts_window_xp_16(self): self.run_scenario('ctxw-xp16')
    def test_contexts_window_xp_32(self): self.run_scenario('ctxw-xp32')
    # fx-tridentxp round 11: 32 bpp requests with a 16-bit depth buffer served with the 24-bit buffer (lease, window)
    def test_z16_at_32_blade(self): self.run_scenario('z16-blade32')
    def test_z16_at_32_xp(self): self.run_scenario('z16-xp32')
    def test_z16_at_32_window_blade(self): self.run_scenario('z16w-blade32')
    def test_z16_at_32_window_xp(self): self.run_scenario('z16w-xp32')
    def test_production_wgl(self):
        """Round 10: opengl32's own sources (the window branch of gl_mesa_lease, mesa.c's front-buffer flush present,
        module.c, present.c, the generated dispatch) on the real Trident module over the kernel model of
        tests/host/trident_kernel_model.h (the real owner and verifiers, the chip models). One process per scenario. The
        module's cm_* are renamed trident_cm_* (the host binary has the classic module's own names), as
        test_gpuhist_s3v_module.py does for the ViRGE."""
        from scripts.win32 import gdi32
        tiny = runpy.run_path(str(ROOT / 'sdk/libgl/build.py'))
        out = self.out
        module = out / 'trident-module.o'
        subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-unused-function', *self.san, '-I', str(ROOT / 'sdk/mesa'), '-I',
                        str(ROOT / 'src/kernel/include'), '-I', str(H), '-c',
                        str(ROOT / 'sdk/mesa-historical/trident_module.c'), '-o', str(module)], check=True)
        names = [line.split()[-1] for line in subprocess.check_output(['nm', '-g', '--defined-only', str(module)],
                                                                       text=True).splitlines() if line.split()]
        mapping = out / 'wgl-rename.txt'
        mapping.write_text(''.join('%s trident_%s\n' % (n, n) for n in sorted(names) if n.startswith('cm_')))
        renamed = out / 'trident-module-renamed.o'
        subprocess.run(['objcopy', '--redefine-syms=' + str(mapping), str(module), str(renamed)], check=True)
        small = tiny['build_tinygl'](out / 'tinygl', flags=tiny['host_flags'](True))
        flags = ['-std=gnu11', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter',
                 '-Wno-missing-field-initializers', *self.san, '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                 '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/libgl/vendor/include'),
                 '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'), '-I' + str(H)]
        units = [ROOT / 'tests/host/trident_wgl_test.c', *sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))]
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        binary = out / 'trident-wgl-test'
        subprocess.run(['clang', *flags, *map(str, units), *self.kernel, str(renamed), str(self.whole), str(small),
                        '-lm', '-lexpat', '-pthread', '-o', str(binary)], check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='print_stacktrace=1')
        for scenario in ('window-blade16', 'window-xp15', 'window-xp32', 'window-blade32'):
            done = subprocess.run([str(binary), scenario], cwd=out, env=env, text=True, capture_output=True,
                                  timeout=600)
            sys.stdout.write(''.join(l + '\n' for l in done.stdout.splitlines() if l.startswith('wgl:')))
            self.assertEqual(done.returncode, 0, scenario + ':\n' + done.stdout[-2000:] + done.stderr[-4000:])
            self.assertIn(f'trident-wgl {scenario}: PASS', done.stdout)

    def test_refusals(self): self.run_scenario('refuse')
    def test_probe(self): self.run_scenario('probe')


if __name__ == '__main__':
    unittest.main(verbosity=2)

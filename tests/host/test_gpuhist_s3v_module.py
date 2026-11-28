"""fx-gpuhist round 20: the ViRGE GL module (ciukigl-s3v) over the original Mesa 6.5.3 s3v client.

Gates (host x86_64 with ASan/UBSan, no QEMU, no image):
  * the cm_* boundary opengl32 drives (sdk/mesa-historical/s3v_module.c) through the X-less DRI loader
    (s3v_gl.c), the client library (s3v_session.c) and the whole matching Mesa 6.5.3 core, against a model of
    the kernel's DRM frontend built from the REAL ViRGE owner (planner, pins, D5 verifier, swap composer):
    tests/host/s3v_module_test.c, one process per scenario;
  * the client/kernel wire numbers (s3v_wire.h against s3v_3d_drm.h, and the kernel's record sizes);
  * the REAL kernel frontend (s3v_3d_drm.c) on the real transport and owner pieces, with the retained owner and the
    driver platform entries modelled (tests/host/s3v_adapter_test.c);
  * the kernel frontend compiles with the canonical kernel flags.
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
SCENARIOS = ('proc', 'refuse', 'probe', 'render', 'window', 'rebind')
KERNEL_UNITS = ('s3v_layout.c', 's3v_verify.c', 's3v_3d_owner.c', 'dri_alias.c')


def defines(path):
    return {m[0]: m[1] for m in re.findall(r'#define\s+(\w+)\s+(\w+u?)\b', Path(path).read_text())}


class S3VWire(unittest.TestCase):
    def test_numbers_match_the_kernel(self):
        client = defines(ROOT / 'sdk/mesa-historical/s3v_wire.h')
        kernel = defines(ROOT / 'src/kernel/drivers/video/s3virge/s3v_3d_drm.h')
        for client_name, kernel_name in (('GPUHIST_S3V_DRIVER_ID', 'S3V_DRM_DRIVER_ID'),
                                         ('GPUHIST_S3V_CHIPSET', 'S3V_DRM_CHIPSET'),
                                         ('GPUHIST_S3V_CMD_SUBMIT', 'S3V_DRM_CMD_SUBMIT'),
                                         ('GPUHIST_S3V_CMD_IDLE', 'S3V_DRM_CMD_IDLE'),
                                         ('GPUHIST_S3V_CMD_SWAP', 'S3V_DRM_CMD_SWAP'),
                                         ('GPUHIST_S3V_OPEN_WINDOWED', 'S3V_DRM_OPEN_WINDOWED'),
                                         ('GPUHIST_S3V_REGION_STAGING', 'S3V_DRM_REGION_STAGING'),
                                         ('GPUHIST_S3V_BUFFERS', 'S3V_DRM_BUFFERS'),
                                         ('GPUHIST_S3V_SAREA_BYTES', 'S3V_DRM_SAREA_BYTES'),
                                         ('GPUHIST_S3V_TRANSFER_BYTES', 'S3V_DRM_MAX_TRANSFER')):
            self.assertEqual(client[client_name].rstrip('u'), kernel[kernel_name].rstrip('u'), client_name)
        self.assertEqual(client['GPUHIST_S3V_DRIVER_ID'], '20u')

    def test_pe_getentropy(self):
        """Round 21 (decision 5): the module's getentropy over msvcrt's rand_s (i386, the unit as the module builds it)."""
        with tempfile.TemporaryDirectory(prefix='pe-entropy-', dir=ROOT / 'build/host') as temp:
            binary = Path(temp) / 'pe-getentropy'
            subprocess.run(['clang', '-m32', '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fno-builtin',
                            str(ROOT / 'tests/host/pe_getentropy_test.c'), '-o', str(binary)], check=True)
            done = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            self.assertIn('pe_getentropy_test PASS', done.stdout)

    def test_kernel_frontend_compiles_with_kernel_flags(self):
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        with tempfile.TemporaryDirectory(prefix='s3v-frontend-', dir=ROOT / 'build/host') as temp:
            for source in ('drivers/video/s3virge/s3v_3d_drm.c', 'drivers/video/s3virge/driver.c',
                           'drivers/video/s3virge/dri_session.c'):
                subprocess.run(['clang', *kernel['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'), '-I',
                                str(ROOT / 'src/kernel'), '-c', str(ROOT / 'src/kernel' / source),
                                '-o', str(Path(temp) / 'x.o')], check=True)


class S3VFrontend(unittest.TestCase):
    def test_real_frontend_on_the_real_transport_and_owner(self):
        """s3v_3d_drm.c itself (tests/host/s3v_adapter_test.c includes it) over drm.c, render3d.c and the real ViRGE
        3D owner; the retained DRI1 owner and the driver's platform entries are the test's recorded models."""
        video = ROOT / 'src/kernel/drivers/video'
        with tempfile.TemporaryDirectory(prefix='s3v-adapter-', dir=ROOT / 'build/host') as temp:
            binary = Path(temp) / 'adapter'
            subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-Wno-unused-parameter', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT),
                            '-I', str(video / 'historical'), str(ROOT / 'tests/host/s3v_adapter_test.c'),
                            str(video / 'drm/drm.c'), str(video / 'render3d.c'), str(video / 'render3d_scalar.c'),
                            *(str(video / 'historical' / n) for n in KERNEL_UNITS if n != 'dri_alias.c'),
                            str(video / 'historical/dri_alias.c'), str(ROOT / 'tests/host/display_driver_stubs.c'),
                            '-lm', '-o', str(binary)], check=True)
            done = subprocess.run([str(binary)], env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'), text=True,
                                  capture_output=True, timeout=300)
            self.assertEqual(done.returncode, 0, done.stdout[-2000:] + done.stderr[-3000:])
            self.assertIn('s3v adapter: PASS', done.stdout)
            sys.stdout.write(done.stdout)


class S3VModule(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.mkdtemp(prefix='s3v-module-', dir=parent)
        out = cls.out = Path(cls.temp)
        mesa = RECIPE['extract'](out)
        RECIPE['patch_build_copy'](mesa)
        driver, count = RECIPE['build'](out, mesa, 's3v')
        core, _ = RECIPE['build_core'](out, mesa)
        platform = RECIPE['build_platform'](out, mesa)
        utilities = RECIPE['build_utilities'](out, mesa)
        whole = RECIPE['whole_module'](out, 's3v', driver, core, platform, utilities)
        san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
        kernel = []
        for unit in KERNEL_UNITS:
            obj = out / (unit + '.o')
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', *san,
                            '-I', str(H), '-I', str(ROOT / 'src/kernel/include'), '-c', str(H / unit), '-o', str(obj)],
                           check=True)
            kernel.append(str(obj))
        cls.whole = whole
        cls.kernel = kernel
        cls.san = san
        cls.binary = out / 's3v-module-test'
        subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-unused-function', *san, '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'src/kernel/include'),
                        '-I', str(H), str(ROOT / 'tests/host/s3v_module_test.c'),
                        str(ROOT / 'sdk/mesa-historical/s3v_module.c'), *kernel, str(whole), '-lm', '-lexpat', '-o', str(cls.binary)],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.temp, ignore_errors=True)

    def run_scenario(self, name):
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='print_stacktrace=1')
        done = subprocess.run([str(self.binary), name], cwd=self.out, env=env, text=True, capture_output=True, timeout=600)
        sys.stdout.write(''.join(l + '\n' for l in done.stdout.splitlines() if l.startswith('module:')))
        self.assertEqual(done.returncode, 0, done.stdout[-3000:] + done.stderr[-4000:])
        self.assertIn(f's3v-module {name}: PASS', done.stdout)

    def test_production_wgl(self):
        """Round 21: opengl32's own sources (mesa.c reselect, the window branch of gl_mesa_lease on a 15/16-bit desktop, the
        window-first family query, module.c, present.c, the generated dispatch) on the real ViRGE module, over the kernel model
        of tests/host/s3v_kernel_model.h (the real owner and verifier). One process per scenario. The module's cm_* are renamed
        s3v_cm_* (the host binary has the classic module's own names; the whole Mesa 6.5.3 core is already namespaced)."""
        from scripts.win32 import gdi32
        tiny = runpy.run_path(str(ROOT / 'sdk/libgl/build.py'))
        out = self.out
        module = out / 's3v-module.o'
        subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-unused-function', *self.san, '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'src/kernel/include'),
                        '-I', str(H), '-c', str(ROOT / 'sdk/mesa-historical/s3v_module.c'), '-o', str(module)], check=True)
        names = [line.split()[-1] for line in subprocess.check_output(['nm', '-g', '--defined-only', str(module)],
                                                                       text=True).splitlines() if line.split()]
        mapping = out / 'wgl-rename.txt'
        mapping.write_text(''.join('%s s3v_%s\n' % (n, n) for n in sorted(names) if n.startswith('cm_')))
        renamed = out / 's3v-module-renamed.o'
        subprocess.run(['objcopy', '--redefine-syms=' + str(mapping), str(module), str(renamed)], check=True)
        small = tiny['build_tinygl'](out / 'tinygl', flags=tiny['host_flags'](True))
        flags = ['-std=gnu11', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST', '-Wall',
                 '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-missing-field-initializers',
                 *self.san, '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
                 '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
                 '-I' + str(H)]
        units = [ROOT / 'tests/host/s3v_wgl_test.c', *sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))]
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        binary = out / 's3v-wgl-test'
        subprocess.run(['clang', *flags, *map(str, units), *self.kernel, str(renamed), str(self.whole), str(small), '-lm',
                        '-lexpat', '-pthread', '-o', str(binary)], check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='print_stacktrace=1')
        for scenario in ('fullscreen', 'no-flipped', 'other-family', 'capability', 'window', 'window-first',
                         'window-other-family', 'window-no-mode'):
            done = subprocess.run([str(binary), scenario], cwd=out, env=env, text=True, capture_output=True, timeout=600)
            sys.stdout.write(''.join(l + '\n' for l in done.stdout.splitlines() if l.startswith('wgl:')))
            self.assertEqual(done.returncode, 0, scenario + ':\n' + done.stdout[-2000:] + done.stderr[-4000:])
            self.assertIn(f's3v-wgl {scenario}: PASS', done.stdout)

    def test_proc(self): self.run_scenario('proc')
    def test_refusals(self): self.run_scenario('refuse')
    def test_probe(self): self.run_scenario('probe')
    def test_render(self): self.run_scenario('render')
    def test_window(self): self.run_scenario('window')
    def test_rebind(self): self.run_scenario('rebind')


if __name__ == '__main__':
    unittest.main(verbosity=2)

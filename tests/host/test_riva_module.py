"""Round 17: the Riva 128 GL module (ciukigl-riva128.dll) behind opengl32's module selection.

Four gates, none of which runs QEMU or an image:
  * the cm_* boundary opengl32 drives (sdk/utah-historical/riva_module.c) through the real DRM client
    (riva_wire.c, riva_client.c), the module-private XFree86 3.3 server emulation (riva_gl.c) and the
    whole Utah-GLX closure, on a model of the kernel's session (tests/host/riva_module_test.c, i386, one
    process per scenario);
  * opengl32's module selection (sdk/win32/opengl32/module.c): family 16 names the DLL, the optional
    cm_flipped export (tests/host/gallium_module_select_test.c);
  * the generated Mesa 3.2 entry table against the names opengl32's dispatch asks cm_get_proc for;
  * the production WGL front end (sdk/win32/opengl32) with the real module behind it, i686, one process per
    scenario (tests/host/riva_wgl_test.c): the 5:5:5 lease admission, the classic adapter's refusal of family 16
    and the module's OPEN, a hardware frame, the optional cm_flipped, the capability context.
The PE image itself (exports, imports) is checked by tests/host/test_gpuhist_utah.py UtahTargets.test_pe.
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
RECIPE = runpy.run_path(str(ROOT / 'sdk/utah-historical/build.py'))
KERNEL = ROOT / 'src/kernel/drivers/video/riva128'
# pointer-overflow is off for the closure: RivaCreateImage leaves GLXImage.data NULL and the 2001
# get_buffer_size (xsmesa2.c:204) offsets it, which the software spans never dereference (the nv driver
# replaces GetPixel/PutPixel); every other check of the sanitizers stays on.
SAN = ['-fsanitize=address,undefined', '-fno-sanitize=pointer-overflow', '-fno-sanitize-recover=undefined',
       '-fno-omit-frame-pointer']
SCENARIOS = ('proc', 'probe', 'render', 'stencil', 'rebind', 'window', 'bufobj')   # round 27: bufobj
# Mesa 3.2 predates compressed textures: opengl32's seven ARB entries have nothing to forward to and
# raise GL_INVALID_OPERATION (mesa_dispatch.inc).
ABSENT = ['glCompressedTexImage1DARB', 'glCompressedTexImage2DARB', 'glCompressedTexImage3DARB',
          'glCompressedTexSubImage1DARB', 'glCompressedTexSubImage2DARB', 'glCompressedTexSubImage3DARB',
          'glGetCompressedTexImageARB']


class RivaModule(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.mkdtemp(prefix='riva-module-', dir=parent)
        cls.out = out = Path(cls.temp)
        cls.result = result = RECIPE['build'](out, extra_flags=SAN)
        tree = result['tree']
        flags = (RECIPE['base_flags'](SAN) + RECIPE['includes'](tree, out, out / 'gen') +
                 ['-I', str(tree / 'servGL/hwglx/nv')])
        kernel = []
        for unit in ('nv3_3d_verify', 'nv3_3d_exec', 'nv3_3d_owner'):
            obj = out / (unit + '.o')
            subprocess.run(['clang', '-m32', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-parameter', *SAN, '-I', str(ROOT / 'src/kernel/include'),
                            '-c', str(KERNEL / (unit + '.c')), '-o', str(obj)], check=True)
            kernel.append(str(obj))
        cls.binary = out / 'riva-module-test'
        # -fno-sanitize=function: Mesa 3.2's GLenum is an enum type, the test calls the entry points
        # through plain unsigned prototypes (the same i386 calling convention, as opengl32's dispatch does).
        subprocess.run(['clang', *flags, '-std=gnu99', '-O1', '-g', '-Wall', '-Wno-unused-function',
                        '-fno-sanitize=function', '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'sdk/mesa'),
                        '-I', str(ROOT / 'tests/host'), str(ROOT / 'tests/host/riva_module_test.c'), *kernel,
                        *map(str, result['objects']), '-no-pie', '-lm', '-o', str(cls.binary)], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.temp, ignore_errors=True)

    def run_scenario(self, name):
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='print_stacktrace=1')
        done = subprocess.run([str(self.binary), name], cwd=self.out, env=env, text=True, capture_output=True)
        sys.stdout.write(''.join(l + '\n' for l in done.stdout.splitlines() if l.startswith('module:')))
        self.assertEqual(done.returncode, 0, done.stdout[-2000:] + done.stderr[-4000:])
        self.assertIn(f'riva-module {name}: PASS', done.stdout)
        return done.stdout

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_boundary_scenarios(self):
        """One process per scenario (the session is a singleton), then all of them in one process."""
        for name in SCENARIOS:
            self.run_scenario(name)
        out = self.run_scenario('all')
        # the analytic triangle, the feature scene, both stencil fallbacks (back image, front GC ops)
        self.assertIn('module: first triangle', out)
        self.assertIn('module: feature scene', out)
        self.assertIn('module: stencil software triangle', out)
        self.assertIn('module: single-buffered stencil', out)
        self.assertIn('module: rebind 2 revokes', out)
        self.assertIn('module: buffer objects', out)

    def test_wire_constants_are_the_kernels(self):
        """riva_wire.h repeats the numbers of nv3_3d_drm.h (it cannot include kernel headers): they are compared here,
        including the round 20 request of a windowed OPEN."""
        kernel = (KERNEL / 'nv3_3d_drm.h').read_text()
        client = (ROOT / 'sdk/utah-historical/riva_wire.h').read_text()
        pairs = (('RIVA128_DRM_DRIVER_ID', 'CIUKI_RIVA_DRIVER_ID'), ('RIVA128_DRM_CHIPSET', 'CIUKI_RIVA_CHIPSET'),
                 ('RIVA128_DRM_CMD_SUBMIT', 'CIUKI_RIVA_CMD_SUBMIT'), ('RIVA128_DRM_CMD_IDLE', 'CIUKI_RIVA_CMD_IDLE'),
                 ('RIVA128_DRM_OPEN_WINDOWED', 'CIUKI_RIVA_OPEN_WINDOWED'))
        for kname, cname in pairs:
            kvalue = re.search(r'#define %s (\w+)' % kname, kernel).group(1)
            cvalue = re.search(r'#define %s (\w+)' % cname, client).group(1)
            self.assertEqual(int(kvalue.rstrip('u'), 0), int(cvalue.rstrip('u'), 0), kname)

    def test_entry_table_is_what_the_core_defines(self):
        table = (self.out / 'gen/riva_procs.c').read_text()
        names = re.findall(r'\{"(gl\w+)", \(void \*\)\1\}', table)
        self.assertEqual(names, sorted(set(names)))              # sorted: the bisection needs it
        self.assertGreater(len(names), 440)
        self.assertFalse([n for n in names if n.startswith('glX') or n in ('glContexts', 'glWindows', 'glPixmaps')])
        dispatch = set(re.findall(r'cm_get_proc\("(gl\w+)"\)',
                                  (ROOT / 'sdk/win32/opengl32/mesa_dispatch.inc').read_text()))
        self.assertEqual(sorted(dispatch - set(names)), ABSENT)
        # every table entry is a function the closure defines (not data): the host objects say so
        defined = set()
        for obj in self.result['objects']:
            defined |= RECIPE['functions'](obj)
        self.assertEqual(sorted(set(names) - defined), [])

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_production_wgl(self):
        """opengl32's own sources (mesa.c reselect and the 5:5:5 lease admission, module.c, present.c, the
        generated dispatch) on the real module. The host binary already has the classic module's cm_* names,
        so the module's objects are renamed riva_cm_* (every other symbol of the closure gets the
        gpuhist_riva128_ prefix: TinyGL, the software provider, defines the same gl* names)."""
        from scripts.win32 import gdi32
        tiny = runpy.run_path(str(ROOT / 'sdk/libgl/build.py'))
        out = self.out
        names = set()
        for obj in self.result['objects']:
            for line in subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True).splitlines():
                field = line.split()
                if len(field) == 3:
                    names.add(field[2])
        mapping = out / 'rename.txt'
        mapping.write_text(''.join('%s %s\n' % (n, ('riva_' + n) if n.startswith('cm_') else 'gpuhist_riva128_' + n)
                                   for n in sorted(names) if not n.startswith(('__asan', '___asan', '__ubsan',
                                                                               '__sanitizer', 'main'))))
        renamed = []
        (out / 'ren').mkdir()
        for obj in self.result['objects']:
            target = out / 'ren' / Path(obj).name
            subprocess.run(['llvm-objcopy', '--redefine-syms=' + str(mapping), str(obj), str(target)], check=True)
            renamed.append(str(target))
        small = tiny['build_tinygl'](out / 'tinygl', flags=tiny['host_flags'](True) + ['-m32', '-fno-omit-frame-pointer'])
        flags = ['-std=gnu11', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST', '-m32',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter',
                 '-Wno-missing-field-initializers', *SAN, '-fno-sanitize=function', '-I' + str(ROOT),
                 '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
                 '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'),
                 '-I' + str(ROOT / 'tests/host'), '-I' + str(ROOT / 'sdk/utah-historical')]
        units = [ROOT / 'tests/host/riva_wgl_test.c', *sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))]
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        kernel = [str(out / (u + '.o')) for u in ('nv3_3d_verify', 'nv3_3d_exec', 'nv3_3d_owner')]
        binary = out / 'riva-wgl-test'
        subprocess.run(['clang', *flags, *map(str, units), *kernel, *renamed, str(small), '-lm', '-pthread',
                        '-no-pie', '-o', str(binary)], check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='print_stacktrace=1')
        for scenario in ('fullscreen', 'no-flipped', 'other-family', 'capability', 'window', 'window-first', 'window32',
                         'window-other-family', 'window-no-mode'):
            done = subprocess.run([str(binary), scenario], cwd=out, env=env, text=True, capture_output=True)
            sys.stdout.write(''.join(l + '\n' for l in done.stdout.splitlines() if l.startswith('wgl:')))
            self.assertEqual(done.returncode, 0, scenario + ':\n' + done.stdout[-2000:] + done.stderr[-4000:])
            self.assertIn(f'riva-wgl {scenario}: PASS', done.stdout)

    def test_opengl32_selection(self):
        """module.c on the real test twin: family 16 -> ciukigl-riva128.dll, the optional cm_flipped."""
        common = ['-std=c17', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-DW32_HOST_MODEL',
                  '-DCIUKI_MESA_HOST', '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'),
                  '-I', str(ROOT / 'sdk/win32/include'), '-I', str(ROOT / 'sdk/libgl/vendor/include')]
        binary = self.out / 'gallium_module_select_test'
        subprocess.run(['clang', *common, '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        str(ROOT / 'tests/host/gallium_module_select_test.c'),
                        str(ROOT / 'sdk/win32/opengl32/module.c'), '-ldl', '-o', str(binary)], check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
        env.pop('GALLIUM_DRIVER', None)
        for scenario in ('classic', 'gallium', 'riva128', 'no-flipped', 'missing', 'absent'):
            done = subprocess.run([str(binary), scenario], env=env, text=True, capture_output=True)
            self.assertEqual(done.returncode, 0, scenario + ':\n' + done.stdout[-1500:] + done.stderr[-3000:])
            self.assertIn('PASS', done.stdout, scenario)


if __name__ == '__main__':
    unittest.main(verbosity=2)

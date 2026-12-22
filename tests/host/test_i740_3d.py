"""Intel740 3D (fx-i740 round 2): kernel verifier/executor/owner, chip model,
mutation sweep, and the cross-check against the vendor driver's own command
streams when the (ignored, never committed) vendor archive is present.

Grammar and evidence: docs/design/i740-3d-commands.md."""
from pathlib import Path
import ctypes
import hashlib
import os
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
I740 = ROOT / 'src/kernel/drivers/video/i740'
UNITS = ('i740_3d_verify.c', 'i740_3d_exec.c', 'i740_3d_owner.c')
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
VENDOR_ARCHIVE = ROOT / 'build/downloads/i740-vendor/archives/PV40_9x.exe'
VENDOR_SHA256 = 'e11e14f74ee19c00d355da8c6d0bdf233208c070b375b4fc7dc1634205fa3b22'
VENDOR_MEMBERS = {
    'gfxglicd.dll': '5be1f70ad96290a4f9106caae3cc3c4750bfe31f1f860d39313206fe3fb693d8',
    'gfxgldev.dll': '5f210bf0e360e5d17924603617e54dfca7b8f3a3030e5c004b6434240cc83d0a',
}
# Scenes of the capture harness (tests/host/i740_vendor/capture.c); each must
# produce verifier-accepted streams (empty for software fallbacks).
SCENES = ['clear', 'cleardepth', 'triangle', 'flat', 'depth', 'blend', 'alphatest', 'fog', 'fogexp',
          'texture', 'lines', 'points', 'cull', 'stipple', 'strip', 'funcs', 'blendall', 'persp', 'dither',
          'tex:0x1907:16x16:0x2600:0x2600:0x2901:0x2901:0x2100:x:1',
          'tex:0x1909:16x16:0x2600:0x2600:0x2901:0x2901:0x2100:x:1',
          'tex:0x1906:16x16:0x2600:0x2600:0x2901:0x2901:0x2100:x:1',
          'tex:0x190a:16x16:0x2600:0x2600:0x2901:0x2901:0x2100:x:1',
          'tex:0x1908:64x64:0x2703:0x2601:0x2900:0x2900:0x2100:x:7',
          'tex:0x1907:4x32:0x2600:0x2600:0x2901:0x2901:0x2100:x:1',
          # fx-i740 round 6: GL_EXT_paletted_texture through glColorTableEXT (RGB and
          # RGBA palettes, COLOR_INDEX8/COLOR_INDEX4, a palette changed between draws)
          'pal:0x1907:0x80e5:4', 'pal:0x1908:0x80e5:256', 'pal:0x1907:0x80e4:16', 'pal:0x1907:0x80e5:4:4']


def run(args, **kw):
    return subprocess.run([str(a) for a in args], check=True, **kw)


class I740ThreeD(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='i740-3d-', dir=ROOT / 'build/host')
        cls.out = Path(cls.temp.name)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_units_model_and_mutations(self):
        binary = self.out / 'i740_3d_test'
        run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-function', *SAN, '-I', ROOT / 'src/kernel/include',
             ROOT / 'tests/host/i740_3d_test.c', *(I740 / u for u in UNITS), '-lm', '-o', binary])
        result = run([binary], capture_output=True, text=True, timeout=600)
        self.assertIn('i740 3D: all checks passed', result.stdout)
        sweep = re.search(r'(\d+) mutants, (\d+) accepted', result.stdout)
        self.assertTrue(sweep and int(sweep[1]) > 5000)

    def test_kernel_flags(self):
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        for unit in UNITS:
            with self.subTest(unit=unit):
                run(['clang', *build['CFLAGS'], '-I', ROOT / 'src/kernel/include', '-c', I740 / unit,
                     '-o', self.out / (unit + '.o')])

    def test_encoder_matches_kernel_constants(self):
        hw = (ROOT / 'sdk/mesa-historical/i740/i740_hw.h').read_text()
        verify = (I740 / 'i740_3d_verify.h').read_text()
        for name in ('RGB565', 'ARGB4444', 'CI8_565', 'CI8_4444', 'CI4_4444'):
            a = re.search(r'#define I740_TF_%s (0x[0-9A-Fa-f]+)u' % name, hw)[1]
            b = re.search(r'#define I740_3D_TEX_%s (0x[0-9A-Fa-f]+)u' % name, verify)[1]
            self.assertEqual(int(a, 16), int(b, 16), name)
        for a, b in (('I740_FLUSH', 'I740_3D_FLUSH'), ('I740_BLT_FILL', 'I740_3D_BLT_FILL'),
                     ('I740_BLT_COPY', 'I740_3D_BLT_COPY'), ('I740_NOP', 'I740_3D_NOP')):
            x = re.search(r'#define %s (0x[0-9A-Fa-f]+)u' % a, hw)[1]
            y = re.search(r'#define %s (0x[0-9A-Fa-f]+)u' % b, verify)[1]
            self.assertEqual(int(x, 16), int(y, 16), a)

    def test_mesa_renderer(self):
        """GL 1.1 scenes through the Mesa 6.5.3 i740 renderer, the kernel verifier and the chip model."""
        recipe = runpy.run_path(str(ROOT / 'sdk/mesa-historical/i740/build.py'))
        out = self.out / 'mesa'
        out.mkdir()
        mesa = recipe['extract'](out)
        core, count = recipe['build_core'](out, mesa)
        self.assertEqual(count, 187)
        driver = recipe['build_driver'](out, mesa)
        binary = recipe['build_probe'](out, mesa, core, driver)
        result = run([binary], capture_output=True, text=True, timeout=600)
        self.assertIn('i740 mesa probe: all checks passed', result.stdout)
        self.assertIn('fallbacks', result.stdout)
        for line in result.stdout.splitlines():
            if 'diagnostic' in line:
                print(line)

    def test_mesa653_bind_array_obj_bound(self):
        """fx-i740 round 9: upstream Mesa 8da09e69 ("vbo: fix incorrect loop limit in
        bind_array_obj()") in every Mesa 6.5.3 build copy: the i740 recipe's extract
        (PE, native, host module, probe) and ViRGE/Trident's patch_build_copy produce
        the same bound; a drifted source is refused, not left unbounded."""
        recipe = runpy.run_path(str(ROOT / 'sdk/mesa-historical/i740/build.py'))
        historical = recipe['HISTORICAL']
        old, new = historical['VBO_BIND_LOOP']
        unit = Path('src/mesa/vbo/vbo_exec_array.c')
        out = self.out / 'bound'
        (out / 'i740').mkdir(parents=True)
        (out / 'classic').mkdir()
        i740 = recipe['extract'](out / 'i740')
        classic = historical['extract'](out / 'classic')
        pristine = (classic / unit).read_text()
        self.assertEqual(pristine.count(old), 1)
        historical['patch_build_copy'](classic)
        for tree in (i740, classic):
            text = (tree / unit).read_text()
            self.assertEqual(text.count(new), 1, tree)
            self.assertNotIn(old, text, tree)
            self.assertNotIn('VERT_ATTRIB_MAX', text[text.index('bind_array_obj'):
                                                     text.index('recalculate_input_bindings')], tree)
        # the vendored archive is never modified: only the build copy changes
        self.assertEqual((i740 / unit).read_text(), pristine.replace(old, new))
        with self.assertRaises(ValueError):
            historical['patch_vbo_bind_array_obj'](i740)
        # nonrecovering UBSan bounds checks on the patched unit: bind_array_obj with
        # the 6.5.3 records' real sizes (generic_array[16], VertexAttrib[32])
        probe = out / 'bind.c'
        probe.write_text('#include "%s"\nint main(void) { GLcontext ctx; struct vbo_context vbo;\n'
                         'struct gl_array_object obj; __builtin_memset(&ctx, 0, sizeof ctx);\n'
                         '__builtin_memset(&vbo, 0, sizeof vbo); __builtin_memset(&obj, 0, sizeof obj);\n'
                         'vbo.legacy_currval = &vbo.currval[VBO_ATTRIB_POS];\n'
                         'ctx.swtnl_im = &vbo; ctx.Array.ArrayObj = &obj; bind_array_obj(&ctx);\n'
                         'for (int i = 0; i < 16; i++) if (vbo.exec.array.generic_array[i] != &obj.VertexAttrib[i])'
                         ' return 1;\nreturn vbo.exec.array.inputs[0] != 0;\n}\n' % (i740 / unit))
        binary = out / 'bind'
        run(['clang', *historical['flags'](i740), '-UNDEBUG', '-Wno-unused-function', '-w',
             '-fsanitize=bounds', '-ffunction-sections',
             '-I', i740 / 'src/mesa/vbo',
             '-c', probe, '-o', out / 'bind.o'])
        # only main and bind_array_obj are live: the unit's draw entry points stay unlinked
        run(['clang', '-fsanitize=address,undefined', '-fuse-ld=lld', '-Wl,--gc-sections', out / 'bind.o', '-o', binary])
        self.assertEqual(subprocess.run([str(binary)], timeout=60).returncode, 0)
        shutil.rmtree(out)

    def test_wire_numbers_agree(self):
        """fx-i740 round 3: DRM family 19 and its commands, kernel / client / opengl32."""
        kernel = (I740 / 'i740_3d_drm.h').read_text()
        client = (ROOT / 'sdk/mesa-historical/i740/i740_wire.h').read_text()
        module = (ROOT / 'sdk/win32/opengl32/module.h').read_text()
        source = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
        num = lambda text, name: int(re.search(r'#define %s (0x[0-9A-Fa-f]+|\d+)u' % name, text)[1], 0)
        for k, c in (('I740_DRM_DRIVER_ID', 'CM_I740_DRIVER_ID'), ('I740_DRM_CHIPSET', 'CM_I740_CHIPSET'),
                     ('I740_DRM_CMD_SUBMIT', 'CM_I740_CMD_SUBMIT'), ('I740_DRM_CMD_IDLE', 'CM_I740_CMD_IDLE')):
            self.assertEqual(num(kernel, k), num(client, c), k)
        self.assertEqual(num(kernel, 'I740_DRM_DRIVER_ID'), 19)
        self.assertEqual(num(module, 'GL_MODULE_FAMILY_I740'), 19)
        self.assertIn('case GL_MODULE_FAMILY_I740: return "ciukigl-i740.dll";', source)
        self.assertEqual(num(client, 'CM_I740_MAX_DWORDS'),
                         num((I740 / 'i740_3d_verify.h').read_text(), 'I740_3D_MAX_DWORDS'))

    def test_pe_module_and_staging(self):
        """fx-i740 round 3: CIUKIGL-I740.DLL builds from the repository, exports the
        whole cm_* boundary opengl32 resolves, imports only msvcrt/kernel32 and is
        staged in C:\\WINDOWS\\SYSTEM. fx-gpumerge round 4: the image stages it through
        the shared GL module recipe (scripts/win32/glmodules.py MODULES; its cache and
        stage() are tested by test_glmodules_image.py), not a recipe of its own."""
        if not shutil.which('lld-link'):
            self.skipTest('no lld-link')
        glm = runpy.run_path(str(ROOT / 'scripts/win32/glmodules.py'))
        self.assertEqual(glm['MODULES']['CIUKIGL-I740.DLL'], ('i740', 19, 'ciukigl-i740.dll'))
        self.assertEqual(glm['I740_RECIPE'], ROOT / 'sdk/mesa-historical/i740/build.py')
        self.assertNotIn(19, glm['FALLBACK'])
        recipe = runpy.run_path(str(ROOT / 'sdk/mesa-historical/i740/build.py'))
        dll = Path(recipe['build_pe'](self.out / 'pe', 2))
        self.assertEqual(dll.name.lower(), 'ciukigl-i740.dll')
        self.assertEqual(sorted(glm['imported_functions'](dll)), ['kernel32.dll', 'msvcrt.dll'])
        exports = glm['exported_names'](dll)
        boundary = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
        listing = boundary[boundary.index('exports[] = {'):]
        names = re.findall(r'"(cm_[a-z_]+)"', listing[:listing.index('};')])   # exports[] only (not optional_flipped)
        self.assertEqual(len(names), 26)
        self.assertFalse(set(names) - set(exports))
        self.assertFalse({n for n in exports if not n.startswith('cm_')})
        build_image = (ROOT / 'scripts/build_image.py').read_text()
        self.assertIn('sources.update(glmodules_recipe().stage(folder / "glmodules"))', build_image)
        self.assertNotIn('i740_recipe', build_image)
        self.assertIn('scripts/win32/glmodules.py', (ROOT / 'apps/build_apps.py').read_text())
        self.assertFalse((ROOT / 'scripts/win32/i740.py').exists())

    def test_native_module_links(self):
        """fx-i740 round 6: ciuki-i740.o, the native (ciuki-i686 ELF) packaging of the
        renderer: one relocatable i386 object whose only globals are the cm_* boundary
        (the PE module's export set), linked by the installed SDK's ciuki-cc into a
        native program (static, --no-undefined) with nothing but the SDK's C library."""
        recipe = runpy.run_path(str(ROOT / 'sdk/mesa-historical/i740/build.py'))
        cc = recipe['_profiles']().sdk_root() / 'bin/ciuki-cc'      # the installed SDK (worktrees share it)
        if not cc.exists() or not shutil.which('ld.lld') or not shutil.which('llvm-objcopy'):
            self.skipTest('no installed CiukiOS SDK / lld')
        out = self.out / 'native'
        module = recipe['build_native'](out, 2)
        exported = set((out / 'exports.txt').read_text().split())
        nm = ['llvm-nm', '--defined-only', '--extern-only', '--format=just-symbols', str(module)]
        self.assertEqual(set(subprocess.run(nm, check=True, capture_output=True, text=True).stdout.split()), exported)
        boundary = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
        names = re.findall(r'"(cm_[a-z_]+)"', boundary[boundary.index('exports[] = {'):boundary.index('_Static_assert')])
        self.assertFalse(set(names) - exported)
        self.assertFalse({n for n in exported if not n.startswith('cm_')})
        header = subprocess.run(['llvm-readelf', '-h', str(module)], check=True, capture_output=True, text=True).stdout
        self.assertIn('ELF32', header); self.assertIn('Intel 80386', header); self.assertIn('REL (Relocatable file)', header)
        undefined = set(subprocess.run(['llvm-nm', '--undefined-only', '--format=just-symbols', str(module)],
                                       check=True, capture_output=True, text=True).stdout.split())
        self.assertTrue({'mmap', 'mprotect', 'munmap'} <= undefined)      # device.c's native sparse path
        flags = ['-O2', '-Wall', '-Wextra', '-Werror', '-I', ROOT / 'sdk/sysroot-overlay/include',
                 '-I', ROOT / 'src/kernel/include', '-I', ROOT / 'sdk/mesa']
        base, linked = out / 'baseline.elf', out / 'i740-native-link.elf'
        run(['nice', '-n', '19', cc, *flags, '-DCIUKI_I740_LINK_BASELINE', ROOT / 'tests/host/i740_native_link.c',
             '-o', base])
        run(['nice', '-n', '19', cc, *flags, ROOT / 'tests/host/i740_native_link.c', module, '-o', linked])
        size = lambda f: [int(x) for x in subprocess.run(['llvm-size', str(f)], check=True, capture_output=True,
                                                         text=True).stdout.splitlines()[1].split()[:3]]
        added = [a - b for a, b in zip(size(linked), size(base))]
        self.assertGreater(added[0], 0)
        print(f'i740 native module: {len(exported)} boundary names; the program links with ciuki-cc; '
              f'the module adds text {added[0]} data {added[1]} bss {added[2]} bytes')

    def test_native_sparse_agp_on_uaddr(self):
        """fx-i740 round 6: device.c's native sparse AGP image (PROT_NONE reservation,
        mprotect-grown prefix) against the production proc/uaddr.c."""
        out = self.out / 'sparse'
        out.mkdir()
        san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-macro-redefined',
             '-D_DEFAULT_SOURCE', *san, '-I', ROOT / 'sdk/mesa', '-I', ROOT / 'src/kernel/include',
             '-Dmmap=agp_test_mmap', '-Dmprotect=agp_test_mprotect', '-Dmunmap=agp_test_munmap',
             '-c', ROOT / 'sdk/mesa/device.c', '-o', out / 'device.o'])
        run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *san, '-c',
             ROOT / 'tests/host/proc/agp_sparse_host.c', '-o', out / 'host.o'])
        proc = ROOT / 'tests/host/proc'
        run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *san, '-I', ROOT / 'src/kernel/include',
             proc / 'agp_sparse_native_test.c', proc / 'signal_legacy.c', proc / 'desktop_legacy.c',
             out / 'device.o', out / 'host.o', '-o', out / 't'])
        result = run([out / 't'], capture_output=True, text=True, timeout=600)
        self.assertIn('checks passed', result.stdout)
        print(result.stdout.strip().splitlines()[0])

    def _vendor_dir(self):
        if not VENDOR_ARCHIVE.is_file():
            self.skipTest('vendor archive absent (build/downloads/i740-vendor, see docs/design/i740-3d-commands.md)')
        if hashlib.sha256(VENDOR_ARCHIVE.read_bytes()).hexdigest() != VENDOR_SHA256:
            self.fail('vendor archive hash mismatch')
        if shutil.which('gcc') is None:
            self.skipTest('no gcc for the i386 capture harness')
        # untrusted data: its own empty directory, members checked by hash, nothing executed but the DLLs in the harness
        target = self.out / 'vendor'
        target.mkdir()
        with zipfile.ZipFile(VENDOR_ARCHIVE) as z:
            for name, digest in VENDOR_MEMBERS.items():
                data = z.read(name)
                self.assertEqual(hashlib.sha256(data).hexdigest(), digest, name)
                (target / name).write_bytes(data)
        return target

    def test_vendor_streams_pass_the_verifier(self):
        vendor = self._vendor_dir()
        harness = self.out / 'i740capture'
        src = ROOT / 'tests/host/i740_vendor'
        try:
            run(['gcc', '-m32', '-O1', '-g', '-fno-pie', '-no-pie', '-mstackrealign', '-Wall', '-Wextra',
                 '-Wno-unused-parameter', '-Wno-misleading-indentation', '-o', harness,
                 src / 'pe32.c', src / 'shims.c', src / 'ddraw.c', src / 'capture.c'])
        except subprocess.CalledProcessError:
            self.skipTest('no i386 multilib toolchain')
        lib = self.out / 'libi740verify.so'
        run(['clang', '-std=c17', '-O1', '-shared', '-fPIC', '-I', ROOT / 'src/kernel/include',
             I740 / 'i740_3d_verify.c', '-o', lib])
        verify = ctypes.CDLL(str(lib))
        sys.path.insert(0, str(src))
        import decode

        class Binding(ctypes.Structure):
            _fields_ = [(n, ctypes.c_uint) for n in ('owner', 'generation', 'width', 'height', 'pitch', 'front',
                                                      'back', 'depth', 'local_bytes')] + \
                       [('texture_bus', ctypes.c_uint32), ('texture_bytes', ctypes.c_uint32)]

        class State(ctypes.Structure):
            _fields_ = [(n, ctypes.c_uint8) for n in ('started', 'colour', 'depth', 'texture', 'palette',
                                                       'texture_paletted')] + \
                       [('reg', ctypes.c_uint16 * 0x27), ('colour_offset', ctypes.c_uint)]

        total = 0
        for scene in SCENES:
            with self.subTest(scene=scene):
                capture = self.out / ('cap-%d.txt' % SCENES.index(scene))
                run([harness, vendor, capture, scene + ',finish'], timeout=120, capture_output=True)
                text = capture.read_text()
                back = re.search(r'surface back caps=\S+ (\d+)x(\d+) bpp=16 pitch=(\d+) local offset=([0-9a-f]+)', text)
                depth = re.search(r'surface zbuffer caps=\S+ \S+ bpp=16 pitch=\d+ local offset=([0-9a-f]+)', text)
                self.assertTrue(back and depth)
                b = Binding(1, 1, int(back[1]), int(back[2]), int(back[3]), int(back[4], 16), int(back[4], 16),
                            int(depth[1], 16), 8 << 20, 0x40000000, 16 << 20)
                state = State()
                _, buffers = decode.parse_capture(capture)
                for buf in buffers:
                    if isinstance(buf, tuple):
                        continue
                    words = buf['words']
                    decode.decode_words(words)  # the decoder places every word
                    arr = (ctypes.c_uint32 * len(words))(*words)
                    self.assertEqual(verify.i740_3d_verify(ctypes.byref(b), ctypes.byref(state), arr, len(words)), 0)
                    total += 1
        self.assertGreater(total, 20)


class I740WindowWgl(unittest.TestCase):
    """fx-i740win: the client's windowed request path. The production opengl32 (sdk/win32/opengl32) with the real
    ciukigl-i740.dll host build (sdk/mesa-historical/i740/build.py build_host_module, packaged i740_host_cm_* by
    tests/host/win32/d3d9/module_family.py) over tests/host/i740_wgl_kernel.c: the REAL frontend i740_3d_drm.c,
    drm.c, render3d.c and the real session core on the 3D chip model. One process per scenario (tests/host/
    i740_wgl_test.c). The sanitized host module is cached in build/host/i740-wgl-sanitize (rebuilt when its inputs change)."""
    SCENARIOS = ('lease', 'capability', 'window', 'window-first', 'recovery', 'pause')

    @classmethod
    def setUpClass(cls):
        out = cls.out = ROOT / 'build/host/i740-wgl-sanitize'
        out.mkdir(parents=True, exist_ok=True)
        family = runpy.run_path(str(ROOT / 'tests/host/win32/d3d9/module_family.py'))
        module, kernel = family['build']('i740', out, 'address', jobs=2)
        sys.path.insert(0, str(ROOT))
        from scripts.win32 import gdi32
        tiny = runpy.run_path(str(ROOT / 'sdk/libgl/build.py'))
        small = tiny['build_tinygl'](out / 'tinygl', flags=tiny['host_flags'](True))
        video = ROOT / 'src/kernel/drivers/video'
        objects = []
        for source in (ROOT / 'tests/host/i740_wgl_kernel.c', video / 'i740/i740_3d_drm.c', video / 'drm/drm.c',
                       video / 'render3d.c', ROOT / 'tests/host/display_driver_stubs.c', *kernel):
            obj = out / ('kernel-%d.o' % len(objects))
            run(['clang', '-std=gnu11', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SAN,
                 '-ffunction-sections', '-fdata-sections', '-I', ROOT / 'src/kernel/include', '-I', ROOT,
                 '-c', source, '-o', obj])
            objects.append(obj)
        flags = ['-std=gnu11', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter',
                 '-Wno-missing-field-initializers', *SAN, '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                 '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/libgl/vendor/include'),
                 '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host')]
        units = [ROOT / 'tests/host/i740_wgl_test.c', *sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))]
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        cls.binary = out / 'i740-wgl-test'
        run(['clang', *flags, *units, *objects, module, small, '-Wl,--gc-sections', '-lm', '-lexpat', '-pthread',
             '-o', cls.binary])

    def run_scenario(self, name):
        env = dict(os.environ, UBSAN_OPTIONS='print_stacktrace=1')
        done = subprocess.run([str(self.binary), name], cwd=self.out, env=env, text=True, capture_output=True, timeout=600)
        sys.stdout.write(''.join(l + '\n' for l in done.stdout.splitlines() if l.startswith('wgl:')))
        self.assertEqual(done.returncode, 0, done.stdout[-2000:] + done.stderr[-4000:])
        self.assertIn(f'i740-wgl {name}: PASS', done.stdout)

    def test_lease(self): self.run_scenario('lease')
    def test_capability(self): self.run_scenario('capability')
    def test_window(self): self.run_scenario('window')
    def test_window_first(self): self.run_scenario('window-first')
    # fx-chromefin part 15: the same-lease reopen after a recovery stop (sdk/mesa/device.c cm_device_follow)
    def test_recovery(self): self.run_scenario('recovery')
    # fx-chromefin part 16: a paused lease resumed on its own session (rebound only, the pending stream kept)
    def test_pause(self): self.run_scenario('pause')


if __name__ == '__main__':
    unittest.main()

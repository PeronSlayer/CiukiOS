#!/usr/bin/env python3
"""fx-q3cpu round 5: CIUKI_DRM_CONTROL_REF of the rage128, radeon, unichrome
and nouveau ports end to end.

Each family's real WGL replay (the same test programs as test_mesa_*_wgl.py)
is built as an i686 ELF, so the Mesa adapters' wire encoders send every
command as a CONTROL_REF (ciuki_drm_ioctl_ref, a 32-bit address space, as on
CiukiOS), through tests/host/drm_transport_model.h (the production
transport's argument copy and reply copy back) into the production kernel
ports (unichrome/mesa_drm.c, rage128/mesa_drm.c + mesa_owner.c,
radeon2d/mesa_owner.c + the Linux v4.4 radeon port, nv2d/mesa_owner.c + the
Linux v3.3 nouveau port), which copy the data ranges themselves. The i686
Mesa and TinyGL libraries are the ones test_mesa_x86asm.py builds (same
folders, incremental). UBSan; sequential; no QEMU, no image."""
from pathlib import Path
import importlib.util
import os
import re
import runpy
import subprocess
import sys
import unittest
ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/mesa-ref-wire'
sys.path.insert(0, str(ROOT))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


mesa = module('mesa_build_ref', 'sdk/mesa/build.py')
tiny = module('tinygl_build_ref', 'sdk/libgl/build.py')
from scripts.win32 import gdi32
I686 = ('-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-mfpmath=387', '-fno-builtin', '-fno-jump-tables')
SAN = ['-fsanitize=undefined', '-fno-sanitize-recover=undefined']
LIBS = {}


def libraries():
    if not LIBS:
        wgl = ROOT / 'build/host/mesa-x86asm/wgl'
        LIBS['mesa'] = mesa.build(wgl / 'mesa', extra_flags=I686, x86_asm=True)
        LIBS['tiny'] = tiny.build_tinygl(wgl / 'tinygl', flags=tiny.host_flags(False) + list(I686))
    return LIBS['mesa'], LIBS['tiny']


def common_units():
    units = list((ROOT / 'sdk/win32/opengl32').glob('*.c'))
    units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
    units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
              ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
    return units


def flags(std, extra_includes):
    return [f'-std={std}', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
            '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', *SAN, *I686,
            '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
            '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
            *['-I' + str(p) for p in extra_includes]]


def run(binary, out):
    result = subprocess.run([str(binary)], capture_output=True, text=True, cwd=out)
    print(result.stdout[-1500:])
    if result.returncode:
        print(result.stderr[-3000:])
    return result


@unittest.skipIf(os.environ.get('CIUKI_SKIP_I386') == '1', 'i386 wire adapters: lead reruns outside sandbox')
class RefWireTests(unittest.TestCase):
    def build_and_run(self, name, test, units, includes, extra_objects=(), std='c17', link=()):
        out = OUT / name
        out.mkdir(parents=True, exist_ok=True)
        lib, small = libraries()
        binary = out / (name + '_ref_test')
        subprocess.run(['clang', *flags(std, includes), str(ROOT / test), *map(str, units), *common_units(),
                        *map(str, extra_objects), str(lib), str(small), *link, '-lm', '-pthread', '-Wl,-z,notext',
                        '-o', str(binary)], check=True)
        result = run(binary, out)
        self.assertEqual(result.returncode, 0, name)
        self.assertIn('CONTROL_REF', result.stdout)
        self.assertIn('(32-bit build)', result.stdout)

    def test_unichrome(self):
        self.build_and_run('unichrome', 'tests/host/mesa_unichrome_wgl_test.c',
                           [ROOT / 'src/kernel/drivers/video/drm/drm.c', ROOT / 'src/kernel/drivers/video/unichrome/mesa_drm.c',
                            ROOT / 'src/kernel/drivers/video/drm/shared_map.c', ROOT / 'tests/host/drm_shared_map_host.c',
                            ROOT / 'tests/host/drm_shared_map_host_mem.c'],  # as test_mesa_unichrome_wgl since chromefin part 16
                           [ROOT / 'third_party/linux-dri1-drm/via', ROOT / 'third_party/libdrm-headers'])

    def test_rage128(self):
        self.build_and_run('r128', 'tests/host/mesa_r128_wgl_test.c',
                           [ROOT / 'src/kernel/drivers/video/drm/drm.c', ROOT / 'src/kernel/drivers/video/rage128/mesa_drm.c',
                            ROOT / 'src/kernel/drivers/video/rage128/mesa_owner.c'],
                           [ROOT / 'third_party/linux-dri1-drm/r128', ROOT / 'third_party/libdrm-headers'])

    def test_radeon(self):
        port = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/radeon2d/mesa/build.py'))
        out = OUT / 'radeon'
        out.mkdir(parents=True, exist_ok=True)
        objects = []
        for c in port['sources']():
            o = out / ('port_' + c.stem + '.o')
            subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SAN, *I686,
                            '-fno-sanitize=shift', '-Wno-unused-parameter', *port['flags'](), *port['includes'](),
                            '-c', str(c), '-o', str(o)], check=True)
            objects.append(o)
        self.build_and_run('radeon', 'tests/host/mesa_radeon_wgl_test.c',
                           [ROOT / 'src/kernel/drivers/video/drm/drm.c', ROOT / 'src/kernel/drivers/video/radeon2d/mesa_owner.c',
                            ROOT / 'src/kernel/drivers/video/drm/dri1_irq.c'],  # fx-legacydrm: the port's IRQ core
                           [ROOT / 'third_party/linux-dri1-drm/radeon', ROOT / 'third_party/libdrm-headers'], objects)

    def test_nouveau_kernel_port(self):
        recipe = module('nv_port_ref', 'src/kernel/drivers/video/nv2d/mesa/build.py')
        out = OUT / 'nouveau'
        port_out = out / 'port'
        port_out.mkdir(parents=True, exist_ok=True)
        common = ['-O1', '-g', *SAN, '-fno-omit-frame-pointer', '-fPIC', *I686]
        objects = []
        for c in recipe.sources():
            f = [x for x in recipe.flags(c) if x != '-D__linux__=1']
            if c.parent != recipe.HERE:
                f.append('-fno-sanitize=shift-base')
            o = port_out / (c.parent.name + '_' + c.stem + '.o')
            subprocess.run(['clang', *common, '-ffreestanding', '-Werror', '-Wall', *f, *recipe.includes(), '-c', str(c),
                            '-o', str(o)], check=True)
            objects.append(o)
        script = port_out / 'nv_mesa.map'
        script.write_text('{ global: nv_mesa_*; local: *; };\n')
        lib = port_out / 'libnouveau_port.so'
        subprocess.run(['clang', *common, '-shared', '-Wl,-Bsymbolic', f'-Wl,--version-script={script}',
                        *map(str, objects), '-o', str(lib)], check=True)
        linux = ROOT / 'third_party/linux-nouveau-3.3'
        # The GPU model's trap table, generated as test_nouveau_port.py does
        # (its traps() run here alone: importing that runner runs its suite).
        source = (ROOT / 'tests/host/test_nouveau_port.py').read_text()
        start = source.index('def traps(out):')
        namespace = {'re': re, 'LINUX': linux}
        exec(source[start:source.index('\ndef ', start + 1)], namespace)
        namespace['traps'](port_out / 'nouveau_traps.h')
        self.build_and_run('nouveau', 'tests/host/mesa_nouveau_wgl_kernel_test.c',
                           [ROOT / 'src/kernel/drivers/video/drm/drm.c', ROOT / 'src/kernel/drivers/video/nv2d/mesa_owner.c'],
                           [ROOT / 'third_party/libdrm-headers', ROOT / 'third_party/libdrm-nouveau/include/drm',
                            port_out, linux / 'drivers/gpu/drm/nouveau'], std='gnu11',
                           link=[str(lib), f'-Wl,-rpath,{port_out}'])


if __name__ == '__main__':
    unittest.main(verbosity=2)

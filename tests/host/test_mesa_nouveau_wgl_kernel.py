#!/usr/bin/env python3
"""fx-mesanv stage 2: the production WGL front end over the shared device
adapter, the nouveau wire, drm.c and DRM driver 10 of the nv2d owner
(nv2d/mesa_owner.c) into the Linux v3.3 nouveau DRM port, on the NV11 model
of nouveau_gpu_model.h. Builds the port with tests/host/test_nouveau_port.py's
recipe. ASan/UBSan/LSan, or --ubsan."""
from pathlib import Path
import importlib.util
import os
import subprocess
import sys
from types import SimpleNamespace
import unittest
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def port_helpers():
    """The port script's helpers, loaded without running its main(): this
    test builds only its dependency (hashes, trap table, shared library) and
    does not replay the port suite, whose own command owns the KMS/PM/fault
    battery. Same helper-loading convention as test_gpuhist_window_present.py."""
    path = ROOT / 'tests/host/test_nouveau_port.py'
    source = path.read_text().rstrip()
    assert source.endswith('main()')
    namespace = {'__file__': str(path), '__name__': 'nv_port_helpers'}
    exec(compile(source[:-len('main()')], str(path), 'exec'), namespace)
    return SimpleNamespace(**namespace)


def build_stack(ubsan=False):
    san = 'undefined' if ubsan else 'address,undefined'
    port = port_helpers()
    mesa = module('mesa_build', 'sdk/mesa/build.py')
    tiny = module('tinygl_build', 'sdk/libgl/build.py')
    from scripts.win32 import gdi32
    pout = ROOT / 'build/host' / ('nouveau-port-ubsan' if ubsan else 'nouveau-port-sanitize')
    pout.mkdir(parents=True, exist_ok=True)
    port.check_hashes()
    port.traps(pout / 'nouveau_traps.h')
    port.host_build(san, pout)
    out = ROOT / 'build/host' / ('mesa-nouveau-wgl-kernel-ubsan' if ubsan else 'mesa-nouveau-wgl-kernel-sanitize')
    out.mkdir(parents=True, exist_ok=True)
    lib = mesa.build(ROOT / 'build/host' / ('mesa-r128-ubsan' if ubsan else 'mesa-r128-sanitize'), sanitize=san)
    small = tiny.host_tinygl(sanitize=not ubsan)
    linux = ROOT / 'third_party/linux-nouveau-3.3'
    flags = ['-std=gnu11', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
             '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
             '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
             '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
             '-I' + str(ROOT / 'third_party/libdrm-headers'), '-I' + str(ROOT / 'third_party/libdrm-nouveau/include/drm'),
             '-I' + str(pout), '-I' + str(linux / 'drivers/gpu/drm/nouveau')]
    units = [ROOT / 'tests/host/mesa_nouveau_wgl_kernel_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c',
             ROOT / 'src/kernel/drivers/video/nv2d/mesa_owner.c']
    units += list((ROOT / 'sdk/win32/opengl32').glob('*.c'))
    units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
    units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
              ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
    binary = out / 'mesa_nouveau_wgl_kernel_test'
    subprocess.run(['clang', *flags, *map(str, units), str(pout / 'libnouveau_port.so'), f'-Wl,-rpath,{pout}',
                    str(lib), str(small), '-lm', '-pthread', '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, env=dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1')))


class NouveauWGLKernelTests(unittest.TestCase):
    def test_address_and_undefined_sanitizers(self):
        build_stack()

    def test_undefined_sanitizer(self):
        build_stack(ubsan=True)


if __name__ == '__main__':
    if '--ubsan' in sys.argv:
        sys.argv.remove('--ubsan')
        unittest.main(defaultTest='NouveauWGLKernelTests.test_undefined_sanitizer')
    else:
        unittest.main()

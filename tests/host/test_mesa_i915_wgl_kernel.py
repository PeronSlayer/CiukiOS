#!/usr/bin/env python3
"""fx-i915 round 4: the full stack of the gen2 hardware OpenGL path: the
production WGL front end (sdk/win32/opengl32), the shared device adapter
(sdk/mesa/device.c), the complete Mesa 7.11.2 classic i915 driver and libdrm
2.4.33 through the i915 wire (sdk/mesa/drivers/i915), the production
transport's copies, drm.c, the layer's CiukiOS adapter
(linuxdrm/adapter.c), the intel2d owner's i915 platform
(intel2d/i915_platform.c) and the Linux v6.1.100 i915 module on the shared
layer, on the 855GM model of tests/host/i915_gpu_model.h
(tests/host/mesa_i915_wgl_kernel_test.c).

An i686 build (as tests/host/test_mesa_ref_wire.py builds the other
families' WGL replays): the i915 wire encoder names its argument records by
32-bit addresses (sdk/mesa/drivers/i915/wire.c CONTROL_REF), as on CiukiOS.
The i686 Mesa and TinyGL libraries are the ones test_mesa_x86asm.py builds
(same folders, incremental); the layer and the module are
tests/host/test_i915_port.py kernel_side(m32=True). UBSan (no ASan on the
i686 host tier). Host evidence only."""
from pathlib import Path
import importlib.util
import os
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


I686 = ('-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-mfpmath=387', '-fno-builtin', '-fno-jump-tables')
SAN = ['-fsanitize=undefined', '-fno-sanitize-recover=undefined']


def main():
    if os.environ.get('CIUKI_SKIP_I386') == '1':
        print('SKIP i386 WGL/i915 adapter: lead reruns outside sandbox', flush=True)
        return
    port = module('i915_port_runner', 'tests/host/test_i915_port.py')
    mesa = module('mesa_build_wgl', 'sdk/mesa/build.py')
    tiny = module('tinygl_build_wgl', 'sdk/libgl/build.py')
    from scripts.win32 import gdi32
    out = ROOT / 'build/host/mesa-i915-wgl-kernel'
    out.mkdir(parents=True, exist_ok=True)
    module_obj, layer_obj, common, link = port.kernel_side('undefined', out / 'port', m32=True)
    wgl = ROOT / 'build/host/mesa-x86asm/wgl'
    lib = mesa.build(wgl / 'mesa', extra_flags=I686, x86_asm=True)
    small = tiny.build_tinygl(wgl / 'tinygl', flags=tiny.host_flags(False) + list(I686))
    flags = ['-std=gnu11', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
             '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter', *SAN, *I686,
             '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
             '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host')]
    units = [ROOT / 'tests/host/mesa_i915_wgl_kernel_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c',
             ROOT / 'src/kernel/drivers/video/linuxdrm/adapter.c', ROOT / 'src/kernel/drivers/video/intel2d/i915_platform.c',
                ROOT / 'src/kernel/drivers/video/linuxdrm/native_ddx.c', ROOT / 'tests/host/i915_admission_stubs.c',
             ROOT / 'src/kernel/drivers/video/intel2d/engine.c', ROOT / 'tests/host/display_driver_stubs.c',
             ROOT / 'tests/host/i915_aperture_host.c']   # round 8: the client's GTT maps (host half)
    units += list((ROOT / 'sdk/win32/opengl32').glob('*.c'))
    units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
    units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
              ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
    binary = out / 'mesa_i915_wgl_kernel_test'
    subprocess.run(['clang', *flags, *map(str, units), str(module_obj), str(layer_obj), str(lib), str(small),
                    '-lm', '-pthread', '-Wl,-z,notext', '-o', str(binary)], check=True)
    result = subprocess.run([str(binary)], capture_output=True, text=True, cwd=out, timeout=500,
                            env=dict(__import__('os').environ, UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1'))
    sys.stdout.write(result.stdout[-4000:])
    if result.returncode:
        sys.stdout.write(result.stderr[-6000:])
        raise SystemExit(f'mesa_i915_wgl_kernel_test: exit {result.returncode}')
    assert '(32-bit build)' in result.stdout and 'CONTROL_REF' in result.stdout
    for o in (out / 'port').glob('*.o'):
        if o.name not in ('i915_port.o', 'linuxdrm.o'):
            o.unlink()
    print('PASS WGL -> Mesa 7.11.2 i915 -> drm.c -> layer adapter -> intel2d i915 platform -> i915 module (i686 host)',
          flush=True)


if __name__ == '__main__':
    main()

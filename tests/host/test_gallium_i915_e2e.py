#!/usr/bin/env python3
"""fx-i915 round 4 (gen3, P6): Gallium i915 end to end on the real i915
module port.

The CiukiOS Gallium module (sdk/gallium/build.py, the sanitizer tier of
test_gallium_core.py / test_gallium_i915.py: Mesa 21.3.9 st/mesa, the i915
pipe driver and its i915/drm winsys unchanged, libdrm 2.4.110 libdrm_intel,
family CG_FAMILY_I915) is linked with the host build of the Linux v6.1.100
i915 module on the shared linuxdrm layer (tests/host/test_i915_port.py
kernel_side) and the gen2/gen3 GPU model (tests/host/i915_gpu_model.h) by
tests/host/gallium_i915_test.c (fork A's scene and request rules) with
tests/host/gallium_i915_port_kernel.c behind its kernel seam in place of
the recording stub: every client request goes through linuxdrm_ioctl into
the module, every batch through the CiukiOS gen3 verifier (verifier.c) and
the model's command streamer, and with renders = 1 the test checks the
scene's pixels (blue clear, red triangle, four texture quadrants) and that
the object CG_DRM_IOCTL_PRESENT named holds the frame glReadPixels returned.
Chips: 915G, 915GM, 945G, 945GM and (round 5) 945GME create contexts; the
E7221 kernel binds but the client refuses it (not in the Gallium i915
driver's table); 0x2582 and 0x2772 run the scene (the i915 and i945 texture
layouts), 0x2582 also without the kernel present. Round 5: a frame with the
depth test, blending, a cube map and a volume map (0x2582, 0x27ae) checked
pixel by pixel, and the production gen3 platform (intel2d/i915_platform.c:
probe, attach, family-14 layout, reserve = the real intel2d engine's gen3
hand-over + bind, present_bo into the scanout, unreserve = unbind +
take-back) for 0x27ae and 0x2772. ASan/UBSan on every part; LSan defaults
on and respects an explicit ASAN_OPTIONS override. Host
evidence only (a model, not silicon)."""
from pathlib import Path
import importlib.util
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
LINUX = ROOT / 'third_party/linux-i915-6.1.100'


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main():
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    port_test = load('i915_port_test_runner', ROOT / 'tests/host/test_i915_port.py')
    gout = ROOT / 'build/host/gallium-core-sanitize'
    gallium.build(gout, sanitize=True, jobs=int(os.environ.get('GALLIUM_JOBS', '4')))
    pout = ROOT / 'build/host/i915-port-e2e'
    module, lib, common, link = port_test.kernel_side('address,undefined', pout)
    # The scene harness exactly as test_gallium_i915.py compiles it.
    client = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE', '-D_FILE_OFFSET_BITS=64',
              '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'), '-isystem', str(gallium.MESA / 'include'),
              '-D__user=', '-D__packed=__attribute__((__packed__))', '-isystem', str(LINUX / 'include/uapi/drm'),
              '-isystem', str(LINUX / 'include/uapi'), *gallium.SANITIZE]
    scene = pout / 'gallium_i915_test.o'
    subprocess.run(['clang', *client, '-c', str(ROOT / 'tests/host/gallium_i915_test.c'), '-o', str(scene)], check=True)
    # The kernel side's harness: the model, the shim, the 2D owner the model
    # header names, as test_i915_port.py compiles its own harness.
    objects = []
    # Round 5: and the production gen3 platform (intel2d/i915_platform.c)
    # the shim's GALLIUM_I915_KERNEL_PLATFORM scenes bind the module through.
    for src in (ROOT / 'tests/host/gallium_i915_port_kernel.c', ROOT / 'src/kernel/drivers/video/intel2d/engine.c',
                ROOT / 'src/kernel/drivers/video/intel2d/i915_platform.c',
                ROOT / 'src/kernel/drivers/video/linuxdrm/native_ddx.c', ROOT / 'tests/host/i915_admission_stubs.c', ROOT / 'tests/host/display_driver_stubs.c'):
        o = pout / (src.stem + '.e2e.o')
        subprocess.run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-unused-function', '-D__user=', '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'),
                        '-I', str(ROOT / 'tests/host'), '-I', str(LINUX / 'include/uapi'), '-c', str(src), '-o', str(o)],
                       check=True)
        objects.append(o)
    # Round 8: the host half of the client GTT maps (no CiukiOS header).
    objects.append(port_test.aperture_host(common, pout))
    decode = [gout / 'obj/libdrm_intel' / f'intel_{n}.c.o' for n in ('intel_decode', 'intel_chipset')]
    for o in decode:
        assert o.is_file(), o
    binary = pout / 'gallium_i915_e2e'
    subprocess.run(['clang', *link, str(scene), *map(str, objects), *map(str, decode), str(module), str(lib),
                    str(gout / 'libciuki-gallium.so'), '-pthread', f'-Wl,-rpath,{gout}', '-o', str(binary)], check=True)
    env = dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'),
               UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    for key in ('GALLIUM_DRIVER', 'I915_NO_HW', 'I915_NO_TILING', 'I915_DUMP_CMD', 'I915_LOSE_CONTEXT',
                'GALLIUM_I915_DUMP', 'GALLIUM_I915_RAW', 'INTEL_DEBUG'):
        env.pop(key, None)
    # The upstream leaks of Mesa 21.3.9's i915 driver test_gallium_i915.py
    # suppresses by name (i915_state.c 546/622, i915_context.c 206-207;
    # build/codex/i915-gen3-client.md decision 1), and nothing else.
    supp = pout / 'lsan-i915.supp'
    supp.write_text('leak:i915_create_fs_state\nleak:i915_create_vs_state\n'
                    'leak:i915_buffer_transfer_map\nleak:i915_texture_transfer_map\n')
    env['LSAN_OPTIONS'] = 'suppressions=' + str(supp) + ':print_suppressions=1'
    r = subprocess.run([str(binary)], capture_output=True, text=True, env=env, timeout=900)
    sys.stdout.write(r.stdout)
    if r.returncode:
        sys.stdout.write(r.stderr[-20000:])
        raise SystemExit(f'gallium i915 end to end: exit {r.returncode}')
    for o in [scene, *objects]:
        o.unlink()                                       # keep build/host small
    print('PASS gallium i915 end to end on the i915 module port (ASan/UBSan): pixels checked', flush=True)


if __name__ == '__main__':
    main()

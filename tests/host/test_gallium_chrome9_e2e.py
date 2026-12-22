#!/usr/bin/env python3
"""fx-chromeh6 part 4 host tier: the Chrome9 Gallium client end to end.

The CiukiOS Gallium module (sdk/gallium/build.py, sanitizer tier: Mesa 21.3.9
st/mesa with the VIA Chrome9 Gallium driver of third_party/via-chrome9-f27a5925
back-ported onto it, family CG_FAMILY_CHROME9, the module's libdrm
personality) is linked with the host build of the Chrome9 kernel module on
the shared linuxdrm layer, the CiukiOS display owner that binds it, the
adapter and DRM framework it registers with, and the VX900 model
(tests/host/test_chrome9_owner.py host_build), by
tests/host/gallium_chrome9_e2e_test.c (the owner test's fixture included),
whose cm_display.ioctl channel is the kernel transport for one client:
DRM requests to linuxdrm_ioctl, CG_DRM_IOCTL_MAP to the module's mmap and
fault handler (linuxdrm_map, linuxdrm_map_pages) with real page aliasing of
the guest memfd, CG_DRM_IOCTL_PRESENT to the owner's present_bo with the
lease from its layout. Scenarios: a clear and a triangle (the clear's 3D
fragment program constant checked), a 1:1 nearest textured quad drawn
with glamor's copy program (the device's COPY_RECT: every presented pixel a
texel the model's BitBLT wrote), the same with a kernel without PRESENT
(the driver's transfer readback into the client plane), the quad with
fixed-function REPLACE (its projected sample as a compiled fragment program
with the texture bound), the window present of the held object, and
control flow (a varying-selected texture sample under an `if` and a
uniform-bounded loop with a constant loop-carried value: the 26.2.2
peephole select, loop peel and varying packer on the 21.3.9 core), and
(fx-chromeh6 part 5) a uniform vec4 read as .zw, whose load the ported 26.2.2
nir_opt_shrink_vectors trims to component 2, the program's constant read
checked by value.
ASan/UBSan/LSan on every part, the Gallium module included. Host evidence
only (no VX900)."""
from pathlib import Path
import importlib.util
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SCENARIOS = ('clear', 'texture', 'texture-readback', 'texture-ff', 'window', 'flow', 'uniform-zw')


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main():
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    owner = load('test_chrome9_owner', ROOT / 'tests/host/test_chrome9_owner.py')
    gout = ROOT / 'build/host/gallium-core-sanitize'
    gallium.build(gout, sanitize=True, jobs=int(os.environ.get('GALLIUM_JOBS', '2')))
    out = ROOT / 'build/host/chrome9-gallium-e2e'
    binary = owner.host_build('address,undefined', out, False, harness=ROOT / 'tests/host/gallium_chrome9_e2e_test.c',
                              harness_flags=('-Wno-unused-function', '-I', ROOT / 'sdk/gallium',
                                             '-I', ROOT / 'sdk/mesa'),
                              libraries=(gout / 'libciuki-gallium.so', f'-Wl,-rpath,{gout}'),
                              name='gallium_chrome9_e2e')
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    for key in [k for k in env if k.startswith('CHROME9_')] + ['GALLIUM_DRIVER']:
        env.pop(key, None)
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    for scenario in SCENARIOS:
        if only and scenario not in only:
            continue
        r = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env, timeout=600)
        sys.stdout.write(r.stdout[-20000:])
        if r.returncode:
            sys.stdout.write(r.stderr[-20000:])
            raise SystemExit(f'scenario {scenario}: exit {r.returncode}')
    print(f'PASS gallium chrome9 end to end: {len(only) if only else len(SCENARIOS)} scenarios', flush=True)


if __name__ == '__main__':
    main()

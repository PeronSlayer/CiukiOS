#!/usr/bin/env python3
"""fx-svga round 2 host tier: Gallium svga end to end on the vmwgfx port.

The CiukiOS Gallium module (sdk/gallium/build.py, the sanitizer tier of
test_gallium_core.py / test_gallium_svga.py: Mesa 21.3.9 st/mesa, the svga
pipe driver and the svga/drm winsys unchanged, family CG_FAMILY_SVGA, the
module's libdrm personality libdrm.c) is linked with the host build of the Linux 6.1.100
vmwgfx port (tests/host/test_vmwgfx_port.py host_build) and the SVGA II
model (tests/host/vmwgfx_svga_model.h) by tests/host/gallium_svga_e2e_test.c,
whose cm_display.ioctl channel is the kernel transport: DRM requests go to
vmw_port_ioctl, CG_DRM_IOCTL_MAP to vmw_port_map with real page aliasing of
a memfd that backs all guest memory. Scenarios: VirtualBox VMSVGA10 (VGPU10,
guest-backed objects, DX context) and VirtualBox legacy VMSVGA (host-backed
surfaces, GMRs). ASan/UBSan/LSan on every part, the Gallium module
included; --plain-module links its plain tier instead. Host evidence only
(no hypervisor)."""
from pathlib import Path
import importlib.util
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


SCENARIOS = ('vgpu10', 'legacy',
             # round 3: the kernel without CG_DRM_IOCTL_PRESENT (-ENOTTY): CPU readback
             'vgpu10-readback', 'legacy-readback')


def port_library(port_test, out):
    """The vmwgfx port as test_vmwgfx_port.host_build builds it (ASan+UBSan,
    the recipe's units and flags, only vmw_port_* exported), plus
    -fno-sanitize=alignment for the upstream units: on a 64-bit host
    vmw_gmr2_bind stores 64-bit PPNs at 4-byte alignment
    (vmwgfx_gmr.c:85-88), which x86 executes and which Linux's own UBSan
    builds do not check there (lib/Kconfig.ubsan: UBSAN_ALIGNMENT defaults to
    y only without HAVE_EFFICIENT_UNALIGNED_ACCESS). The i686 kernel uses
    32-bit PPNs (VMW_PPN_SIZE = sizeof(unsigned long))."""
    from concurrent.futures import ThreadPoolExecutor
    recipe = port_test.load('vmw_port', port_test.PORT / 'build.py')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
              '-fno-omit-frame-pointer', '-fPIC']

    def compile_unit(c):
        flags = list(recipe.flags(c))
        if c.parent != port_test.PORT:
            flags += ['-fno-sanitize=shift-base', '-fno-sanitize=alignment']
        o = out / (c.parent.name + '_' + c.stem + '.o')
        subprocess.run(['clang', *common, '-ffreestanding', '-fno-builtin', '-Werror', '-Wall', '-DCIUKI_VMW_HOST_TEST',
                        *flags, *recipe.includes(), '-c', str(c), '-o', str(o)], check=True)
        return o
    with ThreadPoolExecutor(8) as pool:
        objs = list(pool.map(compile_unit, recipe.sources()))
    script = out / 'vmw_port.map'
    script.write_text('{ global: vmw_port_*; local: *; };\n')
    subprocess.run(['clang', *common, '-shared', '-Wl,-Bsymbolic', f'-Wl,--version-script={script}',
                    *map(str, objs), '-o', str(out / 'libvmwgfx_port.so')], check=True)


def main():
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    port_test = load('vmwgfx_port_test', ROOT / 'tests/host/test_vmwgfx_port.py')
    # Mesa 21.3.9's TGSI path over-read a caller's stack array
    # (st_glsl_to_tgsi.cpp:6705: memcpy of VARYING_SLOT_TESS_MAX bytes from
    # st_program.c:626's input_to_index[VERT_ATTRIB_MAX] or :1058's
    # inputMapping[VARYING_SLOT_MAX]); svga takes that path, softpipe (NIR)
    # does not. sdk/gallium/build.py compiles the listed fix (PATCHES,
    # third_party/mesa-21.3.9/PATCHES.md; decision S11.13) with every
    # sanitizer check of the tier on, so the module's sanitizer tier runs
    # here without an exemption.
    sanitized = '--plain-module' not in sys.argv
    gout = ROOT / 'build/host' / ('gallium-core-sanitize' if sanitized else 'gallium-core')
    gallium.build(gout, sanitize=sanitized, jobs=int(os.environ.get('GALLIUM_JOBS', '4')))
    pout = ROOT / 'build/host/vmwgfx-port-e2e'
    port_library(port_test, pout)
    binary = ROOT / 'build/host/gallium-svga-e2e'
    binary.parent.mkdir(parents=True, exist_ok=True)
    # -Wno-unused-function: the model header's helpers this harness does not call.
    subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                    *gallium.SANITIZE,
                    '-DCIUKI_VMW_HOST_TEST', '-I', str(ROOT / 'src/kernel/drivers/video/vmwaresvga/vmwgfx'),
                    '-I', str(ROOT / 'tests/host'), '-I', str(ROOT / 'sdk/gallium'), '-I', str(ROOT / 'sdk/mesa'),
                    str(ROOT / 'tests/host/gallium_svga_e2e_test.c'), str(gout / 'libciuki-gallium.so'),
                    str(pout / 'libvmwgfx_port.so'), '-pthread', f'-Wl,-rpath,{gout}', f'-Wl,-rpath,{pout}',
                    '-o', str(binary)], check=True)
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:allow_user_segv_handler=1',
               UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    for key in ('GALLIUM_DRIVER', 'SVGA_VGPU10', 'SVGA_FORCE_HOST_BACKED', 'SVGA_FORCE_COHERENT',
                'SVGA_FORCE_KERNEL_UNMAPS', 'SVGA_NO_LOGGING'):
        env.pop(key, None)
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    for scenario in SCENARIOS:
        if only and scenario not in only:
            continue
        r = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env, timeout=600)
        sys.stdout.write(r.stdout)
        if r.returncode:
            sys.stdout.write(r.stderr[-20000:])
            raise SystemExit(f'scenario {scenario}: exit {r.returncode}')
    print(f'PASS gallium svga end to end: {len(only) if only else len(SCENARIOS)} scenarios', flush=True)


if __name__ == '__main__':
    main()

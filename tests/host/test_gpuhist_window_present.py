#!/usr/bin/env python3
"""fx-gpuhist round 24 (lead decision 4): every family's kernel window present
at register level (or on the family's chip model), one host program per
family: the per-box copy of the client's plane into the window's visible
boxes, the shared admission (drm.c drm_window_boxes_check) and translation
(drm_window_rects), refusals before any hardware access, faults quarantined.
The WGL acceptance case of each family runs in its own test_mesa_*_wgl.py
(tests/host/mesa_window_refusal.h window_model_accepted)."""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/gpuhist-window-present'
VIDEO = 'src/kernel/drivers/video/'


def nouveau_port():
    """The nouveau classic port library (tests/host/test_nouveau_port.py traps() and host_build(), its main() not run):
    the Linux v3.3 port the nv2d window present drives on the NV11 model. Returns the extra flags and objects."""
    path = ROOT / 'tests/host/test_nouveau_port.py'
    src = path.read_text()
    assert src.rstrip().endswith('main()')
    ns = {'__file__': str(path), '__name__': 'nouveau_port'}
    exec(compile(src.rstrip()[:-len('main()')], str(path), 'exec'), ns)
    out = OUT / 'nouveau-port'
    out.mkdir(parents=True, exist_ok=True)
    ns['traps'](out / 'nouveau_traps.h')
    _, lib = ns['host_build']('address,undefined', out)
    linux = ROOT / 'third_party/linux-nouveau-3.3'
    return ['-D__user=', '-I', str(out), '-I', str(ROOT / 'tests/host'), '-I', str(linux / 'drivers/gpu/drm/nouveau'),
            '-I', str(linux / 'include/drm'), str(lib), f'-Wl,-rpath,{out}']


def radeon_port():
    """The classic Radeon port's sources, flags and includes (radeon2d/mesa/build.py), as test_mesa_radeon.py links them."""
    import runpy
    rp = runpy.run_path(str(ROOT / VIDEO / 'radeon2d/mesa/build.py'))
    return ['-D_GNU_SOURCE', '-D__user=', '-fno-sanitize=shift', '-Wno-unused-parameter', *rp['flags'](), *rp['includes'](),
            '-I', str(ROOT / 'third_party/linux-dri1-drm/radeon'), '-I', str(ROOT / 'third_party/libdrm-headers'),
            *(str(f) for f in rp['sources']())]


def i740_owner():
    """fx-i740win: the i740 owner fixture of tests/host/test_i740_ddx.py (model_objects: the unified X server, the XFree86
    i740 DDX, the platform/ddx glue, the production owner, its 3D session units, drm.c and render3d.c, the 3D chip
    model), which tests/host/i740_window_present_test.c links as test_owner_3d links i740_platform_test.c."""
    import runpy
    ddx = runpy.run_path(str(ROOT / 'tests/host/test_i740_ddx.py'))
    out = OUT / 'i740-owner'
    out.mkdir(parents=True, exist_ok=True)
    objects, extra = ddx['model_objects'](out, 64, True, True)
    return ['-Wno-unused-parameter', *map(str, extra), *ddx['XDDX']['SERVER_DEFINES'], *map(str, ddx['RECIPE']['includes'](False)),
            *map(str, objects)]


# family (the kernel folder): (test source, extra sources, extra flags[, prepare() -> more flags/objects])
FAMILIES = {
    'mach64': ('tests/host/mach64_window_present_test.c',
               [VIDEO + 'mach64/engine.c', VIDEO + 'drm/drm.c', 'tests/host/mach64_platform_stubs.c'], ['-Wno-unused-function']),
    'tdfx': ('tests/host/tdfx_window_present_test.c',
             [VIDEO + 'tdfx/mesa_owner.c', VIDEO + 'tdfx/mesa_drm.c', VIDEO + 'tdfx/mesa_transport.c', VIDEO + 'drm/drm.c'], []),
    'nv2d': ('tests/host/nouveau_window_present_test.c',
             [VIDEO + 'nv2d/mesa_owner.c', VIDEO + 'drm/drm.c'], [], nouveau_port),
    'sis': ('tests/host/sis_window_present_test.c',
            [VIDEO + 'drm/drm.c', VIDEO + 'sis/mesa_drm.c', VIDEO + 'sis/mesa_owner.c', VIDEO + 'sis/sis3d.c',
             VIDEO + 'sis/engine.c', VIDEO + 'sis/cursor.c', VIDEO + 'render3d.c', VIDEO + 'render3d_scalar.c'], []),
    'unichrome': ('tests/host/unichrome_window_present_test.c',
                  [VIDEO + 'drm/drm.c'] + [VIDEO + 'unichrome/' + n + '.c' for n in (
                      'mesa_drm', 'mesa_owner', 'engine', 'unichrome3d', 'unichrome3d_state', 'unichrome3d_backend',
                      'unichrome3d_probe')] + [VIDEO + n + '.c' for n in ('render3d', 'render3d_scalar', 'swdib')],
                  ['-I', str(ROOT / 'tests/host'), '-Wno-unused-function']),
    'i810': ('tests/host/i810_window_present_test.c',
             [VIDEO + 'drm/drm.c', VIDEO + 'i810/mesa_drm.c', VIDEO + 'i810/i8103d.c', VIDEO + 'render3d.c',
              VIDEO + 'render3d_transport.c'], ['-D__user=', '-I', str(ROOT / 'tests/host')]),
    'matrox': ('tests/host/mga_window_present_test.c',
               [VIDEO + 'matrox/mesa_drm.c', VIDEO + 'matrox/mesa_dma.c', VIDEO + 'matrox/matrox3d.c', VIDEO + 'matrox/engine.c',
                VIDEO + 'render3d.c', VIDEO + 'render3d_scalar.c', VIDEO + 'drm/dri1_irq.c', VIDEO + 'drm/drm.c'],
               ['-D_GNU_SOURCE', '-D__user=', '-Wno-unused-function', '-I', str(ROOT / 'third_party/linux-dri1-drm/mga'),
                '-I', str(ROOT / 'third_party/libdrm-headers')]),
    'rage128': ('tests/host/r128_window_present_test.c',
                [VIDEO + 'rage128/mesa_drm.c', VIDEO + 'rage128/mesa_owner.c', VIDEO + 'drm/drm.c'], ['-D_GNU_SOURCE', '-D__user=']),
    # fx-gpuhist round 25 (lead decision 5): the 16-bit layout conversion of the shared present path (drm.c)
    'convert': ('tests/host/drm_present_convert_test.c', [VIDEO + 'drm/drm.c'], []),
    'radeon2d': ('tests/host/radeon_window_present_test.c',
                 [VIDEO + 'radeon2d/mesa_owner.c', VIDEO + 'drm/drm.c', VIDEO + 'drm/dri1_irq.c'], [], radeon_port),
    # fx-i740win: the Intel740's windowed session on the production owner, DDX register model and 3D chip model
    'i740': ('tests/host/i740_window_present_test.c', [VIDEO + 'swdib.c'], [], i740_owner),
    # fx-sis315win: the SiS 315/330 session unit (sis315_3d_gl.c, included by the test) on the chip model, its 2D
    # plane copy executed on the simulated video memory (the DDX's queue words: tests/host/sis_ddx_test.c)
    'sis315': ('tests/host/sis315_window_present_test.c',
               [VIDEO + 'drm/drm.c', VIDEO + 'render3d.c', VIDEO + 'sis/sis315_3d_verify.c', VIDEO + 'sis/sis315_3d_exec.c',
                VIDEO + 'sis/sis315_3d_owner.c', 'tests/host/sis315_model.c', 'sdk/mesa-historical/sis315_emit.c',
                'src/kernel/lib/fmt.c', 'tests/host/display_driver_stubs.c'],
               ['-D_DEFAULT_SOURCE', '-D_GNU_SOURCE', '-Wno-unused-function', '-I', str(ROOT / 'sdk/mesa-historical'),
                '-I', str(ROOT / 'tests/host')], lambda: ['-lm']),
}


def build(name, source, extra, flags):
    OUT.mkdir(parents=True, exist_ok=True)
    binary = OUT / (name + '_window_present_test')
    subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                    '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'), *flags, str(ROOT / source),
                    *(str(ROOT / s) for s in extra), '-o', str(binary)], check=True)
    return binary


def main():
    only = sys.argv[1:]
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
    passed = []
    for name, (source, extra, flags, *prepare) in FAMILIES.items():
        if only and name not in only:
            continue
        flags = [*flags, *(prepare[0]() if prepare else [])]
        binary = build(name, source, extra, flags)
        subprocess.run([str(binary)], check=True, env=env, timeout=600)
        if name == 'i740':
            subprocess.run([str(binary), 'small-memory'], check=True, env=env, timeout=600)
            subprocess.run([str(binary), 'odd-height'], check=True, env=env, timeout=600)
        passed.append(name)
    print('fx-gpuhist round 24-25, fx-i740win: window present PASS: ' + ', '.join(passed))


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""fx-gpunv render minor (Linux v6.1.100 render nodes on the NV04-NV2x
family): tests/host/nv2d_render_client_test.c with the production
sdk/mesa/device.c and Mesa 7.11.2 nouveau_vieux (the Mesa host library),
src/kernel/drivers/video/drm/drm.c, src/kernel/drivers/video/nv2d/mesa_owner.c
and the Linux v3.3 nouveau port (tests/host/test_nouveau_port.py's
shared-object recipe), on the NV04 and NV20 models of nouveau_gpu_model.h:
capability screens on render clients alone and beside the lease holder, the
render-file permission, the admission evidence, the release paths and the
refusals without a retained device; --hang runs the hung-close case per chip
in its own process (the port retains a lost instance for the boot).
ASan/UBSan/LSan, or --ubsan."""
from pathlib import Path
from types import SimpleNamespace
import importlib.util
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
ENV = dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def port_helpers():
    """test_nouveau_port.py's helpers without its main(), as
    test_mesa_nouveau_wgl_kernel.py loads them."""
    path = ROOT / 'tests/host/test_nouveau_port.py'
    source = path.read_text().rstrip()
    assert source.endswith('main()')
    namespace = {'__file__': str(path), '__name__': 'nv_port_helpers'}
    exec(compile(source[:-len('main()')], str(path), 'exec'), namespace)
    return SimpleNamespace(**namespace)


def main():
    ubsan = '--ubsan' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    port = port_helpers()
    mesa = module('mesa_build', 'sdk/mesa/build.py')
    nv = module('nv_recipe', 'sdk/mesa/drivers/nouveau/recipe.py')
    pout = ROOT / 'build/host' / ('nouveau-port-ubsan' if ubsan else 'nouveau-port-sanitize')
    pout.mkdir(parents=True, exist_ok=True)
    port.check_hashes()
    port.traps(pout / 'nouveau_traps.h')
    common, lib = port.host_build(san, pout)
    mlib = mesa.build(ROOT / 'build/host' / ('mesa-r128-ubsan' if ubsan else 'mesa-r128-sanitize'), sanitize=san)
    out = ROOT / 'build/host' / ('nv2d-render-ubsan' if ubsan else 'nv2d-render-sanitize')
    out.mkdir(parents=True, exist_ok=True)
    linux = ROOT / 'third_party/linux-nouveau-3.3'
    includes = [a for p in [str(ROOT), str(ROOT / 'tests/host'), str(ROOT / 'src/kernel/include'),
                            *mesa.includes(), *nv.nouveau_includes(ROOT)] for a in ('-I', p)]
    binary = out / 'nv2d_render_client_test'
    subprocess.run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE', '-D__user=',
                    '-Wno-unused-parameter', '-Wno-unused-function', '-I', str(pout), '-I', str(port.PORT),
                    '-I', str(linux / 'drivers/gpu/drm/nouveau'), *includes,
                    str(ROOT / 'tests/host/nv2d_render_client_test.c'),
                    str(ROOT / 'src/kernel/drivers/video/drm/drm.c'),
                    str(ROOT / 'src/kernel/drivers/video/nv2d/mesa_owner.c'),
                    str(lib), f'-Wl,-rpath,{pout}', str(mlib), '-lm', '-pthread', '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=ENV, timeout=600)
    for chip in ('0', '1'):
        subprocess.run([str(binary), '--hang', chip], check=True, cwd=ROOT, env=ENV, timeout=600)
    print('fx-gpunv render minor host tier PASS')


if __name__ == '__main__':
    main()

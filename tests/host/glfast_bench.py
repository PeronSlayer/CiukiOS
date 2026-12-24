#!/usr/bin/env python3
"""fx-glfast microbenchmark, not a gate: host nanoseconds of one GL call
through the WGL->Mesa bridge (sdk/win32/opengl32) against the same call made
straight into Mesa's entry point, on the real Mesa 7.11.2 savage path
(mesa_wgl_test.c, mesa_glfast.inc glfast_bench), plus the Quake III
glDrawElements figures of q3mesa_bench.py (q3_bench) from the same binary.

Built for i686 without sanitizers with the opengl32/Mesa PE code generation
(q3mesa_bench.py's 'ciukios' variant). Immediate mode as Half-Life issues
it: glBegin, glTexCoord2f and glVertex3f per vertex, glEnd.

Host nanoseconds only; nothing here is converted into a trial-machine rate."""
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


mesa = module('mesa_build', 'sdk/mesa/build.py')
from scripts.win32 import gdi32  # noqa: E402

EXTRA = ['-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-mfpmath=387', '-O2',
         '-fno-builtin', '-fno-jump-tables']


def build(bridge=ROOT, name='glfast-bench'):
    """bridge: the tree whose sdk/ (the bridge and its generated files) is
    measured; the test fixture and Mesa are always this tree's. A second
    tree (--before PATH, an extracted `git archive <base> sdk`) gives the
    figure of another revision with the same benchmark."""
    bridge = Path(bridge).resolve()
    out = ROOT / 'build/host' / name
    out.mkdir(parents=True, exist_ok=True)
    lib = mesa.build(out / 'mesa', extra_flags=EXTRA, x86_asm=True)
    flags = ['-std=c17', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST', '-DGLFAST_BENCH_ONLY',
             '-Wall', '-Wextra', '-Wno-unused-function', *EXTRA,
             '-I' + str(bridge), '-I' + str(bridge / 'sdk/win32/include'),
             '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
             '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
             '-I' + str(ROOT / 'third_party/linux-savage-drm'), '-I' + str(ROOT / 'third_party/libdrm-headers')]
    units = [ROOT / 'tests/host/mesa_wgl_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c',
             ROOT / 'src/kernel/drivers/video/s3savage/mesa_drm.c']
    units += [ROOT / 'src/kernel/vm' / n for n in ('vga_presenter.c', 'virtual_vga.c')]
    units += list((bridge / 'sdk/win32/opengl32').glob('*.c'))
    units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
    units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
              ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
    tiny = module('tinygl_build', 'sdk/libgl/build.py')
    small = tiny.build_tinygl(out / 'tinygl', flags=tiny.host_flags(False) + EXTRA)
    binary = out / 'bench'
    # The presenter fixture mesa_wgl_test.c links (tests/host/test_mesa_wgl.py).
    presenter = out / 'presenter.o'
    subprocess.run(['clang', '-std=c17', '-g', '-Wall', '-Wextra', *EXTRA, '-ffunction-sections', '-fdata-sections',
                    '-DMESA_PRESENT_FIXTURE', '-Dmain=presenter_baseline_main', '-I' + str(ROOT / 'src/kernel/include'),
                    '-c', str(ROOT / 'tests/host/display_present_test.c'), '-o', str(presenter)], check=True)
    # --gc-sections as in test_glfast.py (presenter.o's unused display_present.c paths; glcost_bench.py)
    subprocess.run(['clang', *flags, *map(str, units), str(lib), str(small), str(presenter), '-Wl,--gc-sections',
                    '-lm', '-pthread', '-o', str(binary)], check=True)
    return out, binary


def best(binary, out, env, key, prefix):
    result = None
    for _ in range(5):
        text = subprocess.run([str(binary)], check=True, capture_output=True, text=True, cwd=out,
                              env=dict(os.environ, **env)).stdout
        line = next(n for n in text.splitlines() if n.startswith(prefix))
        fields = dict(f.split('=', 1) for f in line.split()[1:])
        if result is None or float(fields[key]) < float(result[key]):
            result = fields
    return prefix + ' ' + ' '.join(f'{k}={v}' for k, v in result.items())


if __name__ == '__main__':
    trees = [('after', ROOT, 'glfast-bench')]
    if '--before' in sys.argv:
        trees.insert(0, ('before', sys.argv[sys.argv.index('--before') + 1], 'glfast-bench-before'))
    for label, tree, name in trees:
        folder, program = build(tree, name)
        for prefix, key in (('GLFAST_BENCH', 'host_ns_per_call_bridge'), ('Q3MESA_BENCH', 'host_ns_per_draw')):
            print(label, best(program, folder, {'GLFAST_BENCH': '1'}, key, prefix), flush=True)

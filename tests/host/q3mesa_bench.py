#!/usr/bin/env python3
"""fx-q3mesa microbenchmark, not a gate: per-draw and per-triangle CPU of the
real Mesa 7.11.2 savage swtcl -> DRI -> WGL path (mesa_wgl_test.c q3_bench),
built for i686 without sanitizers in two code generations:

  ciukios: the opengl32/Mesa PE flags (-march=pentiumpro, x87, -fno-builtin,
           -fno-jump-tables, no SSE/MMX), as sdk/mesa/build.py builds the DLL;
  upstream: the same i686 target with the compiler's builtins and jump tables
           (the GCC -O2 -march=i686 default of a Linux distribution build);
  x86asm:  the ciukios flags plus Mesa 7.11.2's x86 assembly and runtime CPU
           dispatch (fx-q3cpu; USE_X86/MMX/3DNOW/SSE_ASM, X86_SOURCES,
           X86_API), assembled for i386 ELF as upstream builds it on Linux.
           On this host CPUID selects the SSE paths.

Host nanoseconds only; the report converts nothing into PIII frame rates."""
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

COMMON = ['-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-mfpmath=387', '-O2']
VARIANTS = {'ciukios': COMMON + ['-fno-builtin', '-fno-jump-tables'], 'upstream': COMMON,
            'x86asm': COMMON + ['-fno-builtin', '-fno-jump-tables']}
ASM_VARIANTS = {'x86asm'}
# Explicit only (`q3mesa_bench.py gprof`): the ciukios variant with -pg, for a
# call-graph profile of the same replay (gprof build/host/q3mesa-bench-gprof/bench).
PROFILE = {'gprof': VARIANTS['ciukios'] + ['-pg', '-fno-omit-frame-pointer', '-fno-inline-functions']}


def run(name, extra):
    out = ROOT / 'build/host' / ('q3mesa-bench-' + name)
    out.mkdir(parents=True, exist_ok=True)
    lib = mesa.build(out / 'mesa', extra_flags=extra, x86_asm=name in ASM_VARIANTS)
    flags = ['-std=c17', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
             '-Wall', '-Wextra', '-Wno-unused-function', *extra,
             '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
             '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
             '-I' + str(ROOT / 'third_party/linux-savage-drm'), '-I' + str(ROOT / 'third_party/libdrm-headers')]
    units = [ROOT / 'tests/host/mesa_wgl_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c',
             ROOT / 'src/kernel/drivers/video/s3savage/mesa_drm.c']
    units += [ROOT / 'src/kernel/vm' / n for n in ('vga_presenter.c', 'virtual_vga.c')]
    units += list((ROOT / 'sdk/win32/opengl32').glob('*.c'))
    units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
    units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
              ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
    tiny = module('tinygl_build', 'sdk/libgl/build.py')
    small = tiny.build_tinygl(out / 'tinygl', flags=tiny.host_flags(False) + extra)
    binary = out / 'bench'
    # fx-glfast: the presenter fixture mesa_wgl_test.c links since
    # fx-u13integ2 (tests/host/test_mesa_wgl.py); without it this did not link.
    presenter = out / 'presenter.o'
    subprocess.run(['clang', '-std=c17', '-g', '-Wall', '-Wextra', *extra, '-ffunction-sections', '-fdata-sections',
                    '-DMESA_PRESENT_FIXTURE', '-Dmain=presenter_baseline_main', '-I' + str(ROOT / 'src/kernel/include'),
                    '-c', str(ROOT / 'tests/host/display_present_test.c'), '-o', str(presenter)], check=True)
    # --gc-sections as in test_glfast.py (presenter.o's unused display_present.c paths; glcost_bench.py)
    cmd = ['clang', *flags, *map(str, units), str(lib), str(small), str(presenter), '-Wl,--gc-sections', '-lm',
           '-pthread', '-o', str(binary)]
    subprocess.run(cmd, check=True)
    best = None
    for _ in range(3):
        text = subprocess.run([str(binary)], check=True, capture_output=True, text=True, cwd=out,
                              env=dict(os.environ, Q3MESA_BENCH='1')).stdout
        line = next(n for n in text.splitlines() if n.startswith('Q3MESA_BENCH'))
        fields = dict(f.split('=', 1) for f in line.split()[1:])
        if best is None or float(fields['host_ns_per_triangle']) < float(best['host_ns_per_triangle']):
            best = fields
    print(name, ' '.join(f'{k}={v}' for k, v in best.items()), flush=True)


if __name__ == '__main__':
    for variant, extra in {**VARIANTS, **PROFILE}.items():
        if (len(sys.argv) < 2 and variant in VARIANTS) or variant in sys.argv[1:]:
            run(variant, extra)

#!/usr/bin/env python3
"""fx-glcost: system calls per steady GL frame through the production
opengl32 bridge (sdk/win32/opengl32) and the real Mesa 7.11.2 savage path
(mesa_wgl_test.c, mesa_glcost.inc glcost_bench), for four steady loops:
Half-Life's immediate mode (hl), Quake III's compiled vertex arrays (q3),
WineD3D's fixed-function draws with glGetError after each call (d3d), a
dynamic texture rewritten every frame (upload), and the CPU provider's
present on a 16 bpp lease (cpu16).

Counted, not timed: W32_VM_ALLOC/W32_VM_FREE (services alloc/free and heap
blocks of HEAP_MIN_LARGE_BLOCK_SIZE or more), W32_WORD, W32_DIAGNOSTIC,
W32_RENDER3D (by DRM request kind) and W32_DISPLAY. The fixture models
kernel32's heap (GLCOST_HEAP, Wine 10.0 ntdll/heap.c thresholds).

  glcost_bench.py                  this tree
  glcost_bench.py --before PATH    also a tree holding an earlier
                                   sdk/win32/{opengl32,include}
                                   (git archive <base> sdk/win32/opengl32 sdk/win32/include)
  glcost_bench.py --trace          the callers of the first allocations

Built for i686 with the opengl32/Mesa PE code generation flags, no
sanitizer, one compiler process at a time; each run is bounded to 15
minutes and its output is read once (a few hundred bytes)."""
from pathlib import Path
import importlib.util
import os
import re
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


EXTRA = ['-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-mfpmath=387', '-O2',
         '-fno-builtin', '-fno-jump-tables']
LIMIT = 900


def build(bridge=ROOT, name='glcost-bench'):
    """bridge: the tree whose sdk/win32/opengl32 and sdk/win32/include are
    measured; the fixture, Mesa, gdi32 and the kernel units are this tree's."""
    mesa = module('mesa_build', 'sdk/mesa/build.py')
    from scripts.win32 import gdi32
    bridge = Path(bridge).resolve()
    out = ROOT / 'build/host' / name
    out.mkdir(parents=True, exist_ok=True)
    # The Mesa objects do not depend on the bridge: both trees share them.
    lib = mesa.build(ROOT / 'build/host/glcost-bench-mesa', extra_flags=EXTRA, x86_asm=True)
    # Mesa's C runtime calls, counted by mesa_glcost.inc (msvcrt.dll's heap
    # on CiukiOS); a renamed copy, the shared archive stays as built.
    counted = out / 'libmesa-savage-counted.a'
    subprocess.run(['llvm-objcopy', *[f'--redefine-sym={n}=glcost_crt_{n}' for n in
                    ('malloc', 'calloc', 'realloc', 'free', 'posix_memalign')], str(lib), str(counted)],
                   check=True, timeout=LIMIT)
    lib = counted
    flags = ['-std=c17', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
             '-DGLFAST_BENCH_ONLY', '-DGLCOST_HEAP', '-Wall', '-Wextra', '-Wno-unused-function', '-no-pie', *EXTRA,
             '-I' + str(bridge), '-I' + str(bridge / 'sdk/win32/include'),
             '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
             '-I' + str(ROOT / 'sdk/libgl/vendor/include'), '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host'),
             '-I' + str(ROOT / 'third_party/linux-savage-drm'), '-I' + str(ROOT / 'third_party/libdrm-headers')]
    units = [ROOT / 'tests/host/mesa_wgl_test.c', ROOT / 'src/kernel/drivers/video/drm/drm.c',
             ROOT / 'src/kernel/drivers/video/s3savage/mesa_drm.c']
    units += [ROOT / 'src/kernel/vm' / n for n in ('vga_presenter.c', 'virtual_vga.c')]
    units += sorted((bridge / 'sdk/win32/opengl32').glob('*.c'))
    units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
    units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
              ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
    tiny = module('tinygl_build', 'sdk/libgl/build.py')
    small = tiny.build_tinygl(out / 'tinygl', flags=tiny.host_flags(False) + EXTRA)
    presenter = out / 'presenter.o'
    subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-g', '-Wall', '-Wextra', *EXTRA, '-ffunction-sections',
                    '-fdata-sections', '-DMESA_PRESENT_FIXTURE', '-Dmain=presenter_baseline_main',
                    '-I' + str(ROOT / 'src/kernel/include'), '-c', str(ROOT / 'tests/host/display_present_test.c'),
                    '-o', str(presenter)], check=True, timeout=LIMIT)
    binary = out / 'bench'
    # --gc-sections, as test_glfast/test_mesa_wgl link the same fixture: presenter.o is built with
    # -ffunction-sections, and its unused display_present.c paths name kernel units no bench links
    # (display_present_session_end -> registry_valid since fx-chromerec part 2, cd5056034).
    subprocess.run(['nice', '-n', '19', 'clang', *flags, *map(str, units), str(lib), str(small), str(presenter),
                    '-Wl,--gc-sections', '-lm', '-pthread', '-o', str(binary)], check=True, timeout=LIMIT)
    return out, binary


def run(binary, out, trace=False):
    """Runs the loops once. Returns ({loop: counts per frame}, trace lines)."""
    env = dict(os.environ, GLCOST_BENCH='1')
    if trace:
        env['GLCOST_TRACE'] = '1'
    done = subprocess.run(['nice', '-n', '19', str(binary)], capture_output=True, text=True, cwd=out, env=env,
                          timeout=LIMIT)
    lines = done.stdout.splitlines()[-200:]
    loops = {}
    for line in lines:
        if line.startswith('GLCOST '):
            fields = dict(f.split('=', 1) for f in line.split()[1:])
            frames = int(fields.pop('frames'))
            name = fields.pop('loop')
            kinds = fields.pop('kinds')
            row = {k: int(v) / frames for k, v in fields.items()}
            row['kinds'] = kinds
            row['frames'] = frames
            loops[name] = row
    if done.returncode not in (0, 1) or len(loops) != 5:
        raise RuntimeError(f'glcost bench exit {done.returncode}: ' + '\n'.join(lines[-20:]) + done.stderr[-2000:])
    return loops, [n for n in lines if n.startswith('GLCOST_TRACE ')], done.returncode


def resolve(binary, traces):
    """addr2line for the traced return addresses (at most 24 lines)."""
    out = []
    for line in traces[:24]:
        words = line.split()
        addresses = [w for w in words if re.fullmatch(r'0x[0-9a-f]+', w)]
        names = subprocess.run(['addr2line', '-f', '-s', '-e', str(binary), *addresses], capture_output=True,
                               text=True, timeout=60).stdout.splitlines()
        calls = [f'{names[i]}@{names[i + 1]}' for i in range(0, len(names) - 1, 2)]
        out.append(' '.join(words[1:3]) + ' ' + ' <- '.join(calls))
    return out


def summary(label, loops):
    for name, row in loops.items():
        vm = (row['vm_alloc'] + row['vm_free'] + row['heap_large_alloc'] + row['heap_large_free'] +
              row['crt_large_alloc'] + row['crt_large_free'])
        print(f"{label} loop={name} frames={row['frames']} vm_calls_per_frame={vm:.2f} "
              f"services_alloc={row['vm_alloc']:.2f} services_free={row['vm_free']:.2f} "
              f"heap_alloc={row['heap_alloc']:.2f} heap_free={row['heap_free']:.2f} "
              f"heap_large={row['heap_large_alloc']:.2f}/{row['heap_large_free']:.2f} "
              f"crt_alloc={row['crt_alloc']:.2f} crt_free={row['crt_free']:.2f} "
              f"crt_large={row['crt_large_alloc']:.2f}/{row['crt_large_free']:.2f} "
              f"word={row['word']:.2f} diagnostic={row['diagnostic']:.2f} render3d={row['render3d']:.2f} "
              f"render3d_kinds_total={row['kinds']} display={row['display']:.2f} user_target={row['user_target']:.2f}",
              flush=True)


if __name__ == '__main__':
    trees = [('after', ROOT, 'glcost-bench')]
    if '--before' in sys.argv:
        trees.insert(0, ('before', sys.argv[sys.argv.index('--before') + 1], 'glcost-bench-before'))
    for label, tree, name in trees:
        folder, program = build(tree, name)
        loops, traces, code = run(program, folder, '--trace' in sys.argv)
        summary(label, loops)
        for line in resolve(program, traces):
            print(label, 'trace', line, flush=True)

#!/usr/bin/env python3
"""fx-glfast: the WGL->Mesa bridge's lock-free call path (sdk/win32/opengl32
internal.h, context.c) on the real Mesa 7.11.2 savage -> DRI -> WGL fixture
(mesa_wgl_test.c, mesa_glfast.inc). Sequential; no QEMU, no image.

Mesa is the host build of the same configuration the PE opengl32 build now
has (Mesa's own thread support: per-thread current context and dispatch).
Its DRM glue, the family adapters and the mock kernel have no exclusion of
their own, so a call that reached them without the bridge's shows:

- ThreadSanitizer tier: every access of two rendering threads (two current
  contexts on one device) and a third thread to the DRM glue, the bridge and
  the mock kernel must be ordered by the bridge's lock or its revocation
  handshake; a data race fails the run.
- AddressSanitizer/UBSan tier: the same cases, plus the device error raised
  inside a lock-free call (delivered at glGetError) and ExitProcess with a
  thread terminated inside a lock-free call.

The armed-thread case fails on the bridge before fx-glfast (it counts the
thread-id service calls the lock makes: two for every GL call)."""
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
tiny = module('tinygl_build', 'sdk/libgl/build.py')
from scripts.win32 import gdi32  # noqa: E402

def build(tier, sanitize):
    out = ROOT / 'build/host' / ('glfast-' + tier)
    out.mkdir(parents=True, exist_ok=True)
    lib = mesa.build(out / 'mesa', sanitize=sanitize)
    small = tiny.build_tinygl(out / 'tinygl', flags=tiny.host_flags(False) + ['-fsanitize=' + sanitize])
    flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
             '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + sanitize, '-fno-sanitize-recover=all',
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
    presenter = out / 'presenter.o'
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + sanitize,
                    '-ffunction-sections', '-fdata-sections', '-DMESA_PRESENT_FIXTURE', '-Dmain=presenter_baseline_main',
                    '-I' + str(ROOT / 'src/kernel/include'), '-c', str(ROOT / 'tests/host/display_present_test.c'),
                    '-o', str(presenter)], check=True)
    binary = out / 'glfast_test'
    subprocess.run(['clang', *flags, *map(str, units), str(lib), str(small), str(presenter), '-Wl,--gc-sections',
                    '-lm', '-pthread', '-o', str(binary)], check=True)
    return binary


def run(binary, case, repeat=1):
    for _ in range(repeat):
        text = subprocess.run([str(binary)], check=True, capture_output=True, text=True, timeout=300,
                              env=dict(os.environ, GLFAST_TEST=case, TSAN_OPTIONS='halt_on_error=1 second_deadlock_stack=1')).stdout
        lines = [n for n in text.splitlines() if n.startswith('PASS fx-glfast')]
        if not lines:
            raise SystemExit('no fx-glfast result for case ' + case + ':\n' + text[-2000:])
    for line in lines:
        print(line, flush=True)


if __name__ == '__main__':
    tiers = [a for a in sys.argv[1:] if a in ('thread', 'address')] or ['thread', 'address']
    for tier in tiers:
        program = build(tier, 'thread' if tier == 'thread' else 'address,undefined')
        print('fx-glfast tier ' + tier, flush=True)
        run(program, 'threads', repeat=5)
        run(program, 'error')
        run(program, 'exit', repeat=3)
    print('fx-glfast PASS', flush=True)

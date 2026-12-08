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
thread-id service calls the lock makes: two for every GL call).

Round 2 (the independent review of round 1): `revoked` (F5), `module` (F2),
`unwind` (F4), `stale` (F3), and the static check of the TEB fields the PE
image addresses by literal fs: offsets (F7).

  test_glfast.py [thread] [address] [case ...]
  test_glfast.py --bridge PATH ...   PATH: an extracted `git archive <rev> sdk`
      whose bridge (sdk/win32/opengl32) is tested with this tree's cases, Mesa
      and fixture: how the report shows that a case fails before its fix."""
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

CASES = (('threads', 5), ('error', 1), ('exit', 3), ('revoked', 1), ('module', 1), ('unwind', 1), ('stale', 3))
UP_CASES = ('threads', 'exit', 'revoked', 'unwind', 'stale')


def teb_fields():
    """F7: the fs: offsets the PE image uses are the named fields of struct
    w32_teb (sdk/win32/include/w32/ntdll.h), which nothing else may use."""
    import re
    check = ('#include <stddef.h>\n#include <w32/ntdll.h>\n'
             '_Static_assert(offsetof(struct w32_teb, glReserved1) == %s && sizeof(((struct w32_teb *)0)->glReserved1) == 4 * %s, "glReserved1");\n'
             '_Static_assert(offsetof(struct w32_teb, glTable) == %s, "glTable");\n'
             '_Static_assert(offsetof(struct w32_teb, ClientId.UniqueThread) == %s && %s == %s, "thread id");\n')
    threads = (ROOT / 'sdk/mesa/pe_threads.c').read_text()
    shim = (ROOT / 'sdk/mesa/compat-pe/threads/pthread.h').read_text()
    fast = (ROOT / 'sdk/win32/opengl32/fast.h').read_text()
    values = (re.search(r'#define CM_TSD_TEB (0x[0-9a-f]+)u', threads)[1], re.search(r'#define CM_TSD_KEYS (\d+)u', threads)[1],
              re.search(r'#define GL_FAST_TEB_TABLE (0x[0-9a-f]+)u', fast)[1], re.search(r'#define GL_FAST_TEB_THREAD (0x[0-9a-f]+)u', fast)[1],
              re.search(r'pthread_self\(void\) \{ return \*\(const unsigned long __seg_fs \*\)(0x[0-9a-f]+)u', shim)[1],
              re.search(r'#define GL_FAST_TEB_THREAD (0x[0-9a-f]+)u', fast)[1])
    subprocess.run(['clang', '--target=i686-pc-windows-msvc', '-std=c17', '-ffreestanding', '-fsyntax-only', '-Werror',
                    '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'), '-x', 'c', '-'],
                   input=check % values, text=True, check=True)
    print('PASS fx-glfast round 2 F7: TEB.glReserved1 %s[%s], TEB.glTable %s and the thread id %s are the fields of struct w32_teb the PE image addresses' % values[:4],
          flush=True)


def build(tier, sanitize, bridge=ROOT):
    bridge = Path(bridge).resolve()
    out = ROOT / 'build/host' / ('glfast-' + tier + ('' if bridge == ROOT else '-bridge'))
    out.mkdir(parents=True, exist_ok=True)
    lib = mesa.build(out / 'mesa', sanitize=sanitize)
    small = tiny.build_tinygl(out / 'tinygl', flags=tiny.host_flags(False) + ['-fsanitize=' + sanitize])
    flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
             '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + sanitize, '-fno-sanitize-recover=all',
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
    presenter = out / 'presenter.o'
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + sanitize,
                    '-ffunction-sections', '-fdata-sections', '-DMESA_PRESENT_FIXTURE', '-Dmain=presenter_baseline_main',
                    '-I' + str(ROOT / 'src/kernel/include'), '-c', str(ROOT / 'tests/host/display_present_test.c'),
                    '-o', str(presenter)], check=True)
    binary = out / 'glfast_test'
    subprocess.run(['clang', *flags, *map(str, units), str(lib), str(small), str(presenter), '-Wl,--gc-sections',
                    '-lm', '-pthread', '-o', str(binary)], check=True)
    return binary


def limit_output():
    # A case that went wrong may print without end: at most 8 MiB reach the disk.
    import resource
    resource.setrlimit(resource.RLIMIT_FSIZE, (8 << 20, 8 << 20))


def run(binary, case, repeat=1, up=False):
    log = binary.parent / ('case-' + case + ('-up' if up else '') + '.log')
    for _ in range(repeat):
        with open(log, 'wb') as out:
            try:
                code = subprocess.run([str(binary)], stdout=out, stderr=subprocess.STDOUT, timeout=300, preexec_fn=limit_output,
                                      env=dict(os.environ, GLFAST_TEST=case, **({'GLFAST_UP': '1'} if up else {}),
                                               TSAN_OPTIONS='halt_on_error=1 second_deadlock_stack=1')).returncode
            except subprocess.TimeoutExpired:
                code = 'timeout after 300 s'
        with open(log, 'rb') as out:
            out.seek(max(0, log.stat().st_size - 65536))
            text = out.read().decode('utf-8', 'replace')
        lines = [n for n in text.splitlines() if n.startswith('PASS fx-glfast')]
        if code != 0 or not lines:
            tail = [n for n in text.splitlines() if n.strip()][-12:]
            raise SystemExit('fx-glfast case ' + case + (' (uniprocessor)' if up else '') + ' failed (' + str(code) + '):\n' + '\n'.join(n[:300] for n in tail))
    for line in lines:
        print(line, flush=True)


if __name__ == '__main__':
    args = sys.argv[1:]
    bridge = ROOT
    if '--bridge' in args:
        at = args.index('--bridge')
        bridge = Path(args[at + 1])
        del args[at:at + 2]
    tiers = [a for a in args if a in ('thread', 'address')] or ['thread', 'address']
    cases = [(name, repeat) for name, repeat in CASES if name in args] or list(CASES)
    unknown = [a for a in args if a not in ('thread', 'address') and a not in dict(CASES)]
    if unknown:
        raise SystemExit('unknown argument: ' + ' '.join(unknown))
    if bridge == ROOT and len(cases) == len(CASES):
        teb_fields()
    failed = []
    for tier in tiers:
        program = build(tier, 'thread' if tier == 'thread' else 'address,undefined', bridge)
        print('fx-glfast tier ' + tier, flush=True)
        for name, repeat in cases:
            if bridge == ROOT:
                run(program, name, repeat)
                # fx-hlfps3: the uniprocessor marks (fast.h gl_fast_mark), with
                # the process pinned to one CPU. Not under ThreadSanitizer: it
                # cannot know the one-CPU premise and reports the plain marks.
                if tier == 'address' and name in UP_CASES:
                    run(program, name, repeat, up=True)
                continue
            # Another revision's bridge: report every case, keep going.
            try:
                run(program, name, repeat)
            except SystemExit as error:
                print('FAIL (' + tier + ') ' + str(error), flush=True)
                failed.append(tier + ':' + name)
    if failed:
        raise SystemExit('fx-glfast FAIL ' + ' '.join(failed))
    print('fx-glfast PASS', flush=True)

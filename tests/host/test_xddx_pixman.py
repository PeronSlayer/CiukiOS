#!/usr/bin/env python3
"""fx-r300 continuation 16 (docs/design/f7-family-radeon-r300.md 21.25): the
whole pixman 0.46.4 library (src/kernel/drivers/video/xddx/pixman_build.py),
built from the pinned archive with upstream's configuration for an i386
host and every SIMD option disabled, against upstream's own test programs.

1. plain (-m32, meson's debugoptimized -O2 -g, the project arguments): the
   32 library units of pixman/meson.build pixman_files, libtestutils and
   the 35 programs of test/meson.build `tests` (thread-test included, as
   meson adds it with pthreads). Each runs as `meson test` runs it (no
   arguments, 120 s timeout): the fuzzer programs check their CRC32 over
   the default iteration count against upstream's expected checksum, the
   others their own assertions.
2. sanitized (-m32 ASan + UBSan, no recovery; the library units without
   -fsanitize=function and signed-integer-overflow, two upstream idioms
   listed at LIBRARY_SANITIZER_EXEMPTIONS, and three units without
   float-cast-overflow, UNIT_SANITIZER_EXEMPTIONS):
   the same library and programs. The fuzzer programs run a bounded range (`prog 1 N`: no
   checksum, every iteration still composites and verifies its own
   invariants); composite and tolerance-test, which take one case per
   argument, run a fixed sample of cases spread over their range; the rest
   as in 1.
3. the implementation in use is pixman's generic C one: no SIMD
   implementation symbol is compiled, and pixman-x86.c's detection returns
   the fallback unchanged (no USE_X86_MMX/USE_SSE2/USE_SSSE3).

Logs: one file per program under build/host/xddx-pixman/<tier>/logs (tail
kept, 8 KiB); the ledger is printed. No guest, no image, no hardware.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import runpy
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
P = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/xddx/pixman_build.py'))
OUT = ROOT / 'build/host/xddx-pixman'
EXTERNAL = ROOT / 'build/external'
JOBS = max(1, min(8, int(os.environ.get('PIXMAN_JOBS', '6'))))
FUZZERS = {'blitters-test', 'composite-traps-test', 'matrix-test', 'cover-test', 'rotate-test', 'solid-test',
           'glyph-test', 'region-contains-test', 'affine-test', 'scaling-test'}
SANITIZED_RANGE = int(os.environ.get('PIXMAN_SANITIZED_RANGE', '3000'))
# composite (8M cases) and tolerance-test (10M) take one case per argument
# (composite.c:487-503, tolerance-test.c:346-362): the sanitized tier runs a
# fixed sample spread over upstream's range, one invocation per case.
SEEDED = {'composite': 8 * 1024 * 1024, 'tolerance-test': 10000000}
SANITIZED_SEEDS = int(os.environ.get('PIXMAN_SANITIZED_SEEDS', '96'))
LOG_TAIL = 8192
# Sanitizer exemption for an upstream idiom, library units only: the wide
# (float) combiners are stored as pixman_combine_32_func_t
# (pixman-implementation.c:205, 209 casts imp->combine_float[op]) and
# general_composite_rect calls them through that type (pixman-general.c:230).
# Every parameter is a pointer or an integer of the same width, so the call
# is ABI-exact on i386; UBSan's -fsanitize=function reports the type pun.
# pixman's 16.16 fixed-point arithmetic also wraps by design on the extreme
# inputs its fuzzers generate (pixman-edge-imp.h:175 `x += stepx` in
# rasterize_edges, composite-traps-test; pixman-radial-gradient.c:497
# `c2->x - c1->x`, stress-test): upstream builds without -fwrapv and relies
# on two's-complement wrap there (the kernel profile adds -fwrapv, design
# 21.25). Test programs keep every check.
LIBRARY_SANITIZER_EXEMPTIONS = ['-fno-sanitize=function', '-fno-sanitize=signed-integer-overflow']
# Three units only: float-to-unsigned conversions whose operand upstream
# assumes is in range. pixman_gradient_walker_pixel_32 converts each channel
# with `(uint32_t)(f.x + .5f)` (pixman-gradient-walker.c:216-219; its comment
# states the values are already normalized), accum_float adds `pixel->a * f`
# into unsigned accumulators (pixman-bits-image.c:231-234, separable
# convolution of float pixels), and float_to_unorm clamps with `f > 1.0` and
# `f < 0.0`, which a NaN passes (pixman-utils.c:93). stress-test's random
# gradients, filters and float formats reach all three (-9.46 and -4.6e8 in
# the recorded runs); such a conversion is undefined (C99 6.3.1.4). Upstream
# bytes are kept and these units only are exempted from
# -fsanitize=float-cast-overflow (sites found with a recoverable scratch
# build of stress-test, design 21.25); the kernel profile's soft-float
# conversion may give other low bits than the host's for such inputs.
UNIT_SANITIZER_EXEMPTIONS = {unit: ['-fno-sanitize=float-cast-overflow']
                             for unit in ('pixman-gradient-walker.c', 'pixman-bits-image.c', 'pixman-utils.c')}


def compile_all(jobs):
    def one(job):
        src, obj, cmd = job
        if obj.is_file() and obj.with_suffix('.cmd').is_file() and obj.with_suffix('.cmd').read_text() == repr(cmd) \
                and obj.stat().st_mtime >= src.stat().st_mtime:
            return
        obj.parent.mkdir(parents=True, exist_ok=True)
        r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(f'compile failed: {src}\n{r.stderr[-4000:]}')
        obj.with_suffix('.cmd').write_text(repr(cmd))
    with ThreadPoolExecutor(JOBS) as pool:
        list(pool.map(one, jobs))


def tier(name, top, flags, link_flags, fuzz_args):
    folder = OUT / name
    includes = P['generate'](folder, top)
    test_dir = top / 'test'
    jobs = []
    lib_objs = []
    exempt = LIBRARY_SANITIZER_EXEMPTIONS if any(f.startswith('-fsanitize=') for f in flags) else []
    for unit in P['LIBRARY']:
        src = top / 'pixman' / unit
        obj = folder / 'lib' / (unit[:-2] + '.o')
        unit_exempt = UNIT_SANITIZER_EXEMPTIONS.get(unit, []) if exempt else []
        jobs.append((src, obj, ['clang', *flags, *exempt, *unit_exempt, *P['PROJECT_FLAGS'], *includes, '-c', src,
                                '-o', obj]))
        lib_objs.append(obj)
    util_objs = []
    for unit in P['TEST_UTILS']:
        src = test_dir / unit
        obj = folder / 'utils' / (Path(unit).stem + '.o')
        jobs.append((src, obj, ['clang', *flags, *P['PROJECT_FLAGS'], *includes, '-I', test_dir / 'utils',
                                '-c', src, '-o', obj]))
        util_objs.append(obj)
    test_objs = {}
    for t in P['TESTS']:
        src = test_dir / (t + '.c')
        obj = folder / 'tests' / (t + '.o')
        jobs.append((src, obj, ['clang', *flags, *P['PROJECT_FLAGS'], *includes, '-I', test_dir / 'utils',
                                '-c', src, '-o', obj]))
        test_objs[t] = obj
    compile_all(jobs)
    archive = folder / 'libpixman-1.a'
    if archive.exists():
        archive.unlink()
    subprocess.run(['llvm-ar', 'rcs', str(archive), *map(str, lib_objs)], check=True)
    # 3: no SIMD implementation was compiled; the generic C ones were.
    symbols = subprocess.run(['llvm-nm', '--defined-only', str(archive)], capture_output=True, text=True,
                             check=True).stdout
    for simd in ('_pixman_implementation_create_mmx', '_pixman_implementation_create_sse2',
                 '_pixman_implementation_create_ssse3'):
        assert simd not in symbols, simd
    for generic in ('_pixman_implementation_create_general', '_pixman_implementation_create_fast_path',
                    '_pixman_implementation_create_noop', '_pixman_x86_get_implementations'):
        assert generic in symbols, generic
    binaries = {}
    for t, obj in test_objs.items():
        exe = folder / 'bin' / t
        exe.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', *link_flags, str(obj), *map(str, util_objs), str(archive), '-lm', '-lpthread',
                        '-o', str(exe)], check=True)
        binaries[t] = exe
    logs = folder / 'logs'
    logs.mkdir(exist_ok=True)
    # allocator_may_return_null: stress-test asks for buffers larger than an
    # i386 process can map (pixman_composite_trapezoids -> create_bits
    # calloc of 0xa1487c00 bytes, pixman-bits-image.c:1273); glibc returns
    # NULL, which pixman handles (create_bits_image_internal fails), while
    # ASan aborts by default. The option gives the C library's behaviour.
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:abort_on_error=0:allocator_may_return_null=1',
               UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    results = []
    for t in P['TESTS']:
        args = fuzz_args if t in FUZZERS else []
        start = time.monotonic()
        log = logs / (t + '.log')
        # Output goes to the file, never into memory; only its tail is kept.
        runs = [args]
        if fuzz_args and t in SEEDED:
            runs = [[str(k * (SEEDED[t] // SANITIZED_SEEDS))] for k in range(SANITIZED_SEEDS)]
        code = 0
        with open(log, 'wb') as handle:
            for run_args in runs:
                try:
                    code = subprocess.run([str(binaries[t]), *run_args], cwd=folder, env=env, stdout=handle,
                                          stderr=subprocess.STDOUT, timeout=P['TEST_TIMEOUT']).returncode
                except subprocess.TimeoutExpired:
                    code = 'timeout'
                if code != 0:
                    break
        seconds = time.monotonic() - start
        size = log.stat().st_size
        if size > LOG_TAIL:
            with open(log, 'rb') as handle:
                handle.seek(size - LOG_TAIL)
                tail = handle.read()
            log.write_bytes(tail)
        # meson: exit 77 is a skipped test, anything else nonzero fails.
        status = 'PASS' if code == 0 else 'SKIP' if code == 77 else 'FAIL'
        results.append((t, status, code, seconds))
        print(f'  {name} {t:24s} {status} ({code}) {seconds:6.1f}s', flush=True)
    return results


def main():
    top = P['extract'](EXTERNAL)
    plain = ['-m32', '-fno-sanitize=all']
    sanitized = ['-m32', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    failures = []
    selected = [a for a in sys.argv[1:] if not a.startswith('-')]
    for name, flags, link, fuzz in (('plain', plain, ['-m32'], []),
                                    ('sanitized', sanitized, sanitized, ['1', str(SANITIZED_RANGE)])):
        if selected and name not in selected:
            continue
        results = tier(name, top, flags, link, fuzz)
        bad = [r for r in results if r[1] == 'FAIL']
        skipped = [r[0] for r in results if r[1] == 'SKIP']
        print(f'{name}: {len(results) - len(bad) - len(skipped)} pass, {len(skipped)} skip {skipped}, '
              f'{len(bad)} fail {[r[0] for r in bad]}', flush=True)
        failures += [(name, *r) for r in bad]
    if failures:
        print('FAIL test_xddx_pixman', failures)
        sys.exit(1)
    print('PASS test_xddx_pixman: pixman 0.46.4 whole library (32 units, generic implementations) against '
          'upstream\'s 35 test programs')


if __name__ == '__main__':
    main()

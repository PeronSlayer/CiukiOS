#!/usr/bin/env python3
"""fx-glcost (directive item 3): host nanoseconds of one Wine debug message
through ntdll's debug boundary (wine_debug_bench.c), for this tree and,
with --before REV, for sdk/win32/ntdll/wine_debug.c at an earlier revision
(git show REV:path). i686, -O2, Pentium Pro code generation, no sanitizer;
one compiler at a time, each step bounded; not a gate.

  wine_debug_bench.py [--before REV] [N]"""
from pathlib import Path
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[3]
LIMIT = 900
FLAGS = ['-std=c17', '-D_GNU_SOURCE', '-O2', '-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-mfpmath=387',
         '-Wall', '-Wextra', '-DW32_HOST_MODEL', '-I' + str(ROOT / 'sdk/win32/include'),
         '-I' + str(ROOT / 'src/kernel/include')]


def build(boundary, name):
    out = ROOT / 'build/host/win32/wine-debug-bench'
    out.mkdir(parents=True, exist_ok=True)
    program = out / name
    subprocess.run(['nice', '-n', '19', 'clang', *FLAGS, str(ROOT / 'tests/host/win32/wine_debug_bench.c'),
                    str(boundary), '-o', str(program)], check=True, timeout=LIMIT)
    return program


def run(program, count):
    done = subprocess.run(['nice', '-n', '19', str(program), str(count)], capture_output=True, text=True,
                          timeout=LIMIT, check=True)
    return [line for line in done.stdout.splitlines()[:16] if line.startswith('WINE_DEBUG_BENCH')]


if __name__ == '__main__':
    args = sys.argv[1:]
    count = 200000
    trees = [('after', ROOT / 'sdk/win32/ntdll/wine_debug.c')]
    if '--before' in args:
        revision = args[args.index('--before') + 1]
        args = [a for a in args if a not in ('--before', revision)]
        old = ROOT / 'build/host/win32/wine-debug-bench/wine_debug_before.c'
        old.parent.mkdir(parents=True, exist_ok=True)
        old.write_text(subprocess.run(['git', '-C', str(ROOT), 'show', revision + ':sdk/win32/ntdll/wine_debug.c'],
                                      capture_output=True, text=True, check=True, timeout=60).stdout)
        trees.insert(0, ('before', old))
    if args:
        count = int(args[0])
    for label, boundary in trees:
        for line in run(build(boundary, 'bench-' + label), count):
            print(label, line, flush=True)

"""Requester-bound PCI ROM borrowing, exact decode restoration and retained
cleanup faults. The production service compiles freestanding i686 as well.
No guest/image; --ubsan selects the independent sanitizer tier."""
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from scripts.build_kernel import CFLAGS

san = 'undefined' if '--ubsan' in sys.argv else 'address,undefined'
out = ROOT / 'build/host' / ('nv2d-rom-' + san.replace(',', '-'))
out.mkdir(parents=True, exist_ok=True)
includes = ['-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include')]
subprocess.run(['clang', *CFLAGS, *includes, '-c', str(ROOT / 'src/kernel/drivers/video/nv2d/rom.c'),
                '-o', str(out / 'rom.o')], check=True)
binary = out / 'test'
subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + san, '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                *includes, str(ROOT / 'tests/host/nv2d_rom_test.c'), '-o', str(binary)], check=True)
env = dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'))
scenarios = ('normal', 'multi', 'enabled', 'bad-signature', 'bad-pcir', 'zero-length',
             'image-overrun', 'capacity', 'unterminated', 'last-header', 'no-assignment', 'no-size',
             'bad-flags', 'unaligned', 'ram', 'kernel', 'overflow', 'memory-off', 'removed',
             'command-removed', 'requester', 'header', 'recursive', 'conflict', 'map', 'enable',
             'restore', 'activate', 'quiesce', 'release')
for mode in scenarios:
    subprocess.run([str(binary), mode], check=True, env=env)
print(f'nv2d ROM: i686 compilation and {len(scenarios)} {san} scenarios PASS')

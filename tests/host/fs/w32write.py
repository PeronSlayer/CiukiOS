"""fx-w32write: Win32 WriteFile cost per call on the production path.
The Quake III Demo setup's pattern on a production FAT32 geometry (4 KiB
clusters) with an 18 MB second file for the interleaved reads; LeakSanitizer
stays on. --baseline reports without the per-call bounds (for the code
before fx-w32write, which exceeds them).
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/w32write'
SIZE = 18254423 + 21696


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/w32write_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c']
    binary, image, payload = OUT/'paths', OUT/'fat32.img', OUT/'pak.bin'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=cache_reserve',
        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    try:
        image.write_bytes(b'')
        with image.open('r+b') as f:
            f.truncate(288 * 1024 * 1024)
        run('mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image))
        payload.write_bytes(bytes((i * 7 + (i >> 9) * 131 + (i >> 17)) & 255 for i in range(SIZE)))
        run('mcopy', '-i', str(image), str(payload), '::/PAK0.PAK')
        payload.unlink()
        run(str(binary), str(image), *(['--baseline'] if '--baseline' in sys.argv[1:] else []))
        run('fsck.fat', '-n', str(image))
    finally:
        for path in (image, payload, binary):
            path.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

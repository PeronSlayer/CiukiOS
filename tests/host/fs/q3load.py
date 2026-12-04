"""fx-q3load: Quake III's pk3 directory scan (SetFilePointer + 512-byte
ReadFile per central-directory record, all cached) over the production
Win32/native/VFS/FAT/cache path on a production FAT32 geometry (4 KiB
clusters), with a 24 MiB seeded file (no game data). Bounds the filesystem
lock acquisitions and request-scope lookups of each cached call.
--baseline runs the complete relay only and reports without the bounds;
--timing builds without sanitizers at -O2 and runs both, for host times.
Run: nice -n 19 python3 -B tests/host/fs/q3load.py
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/q3load'
SIZE = 24 * 1024 * 1024


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    timing = '--timing' in sys.argv[1:]
    sources = ['tests/host/fs/q3load_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c']
    binary, image, payload = OUT/'paths', OUT/'fat32.img', OUT/'pak.bin'
    mode = ['-O2'] if timing else ['-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    run('clang', '-std=c17', '-g', '-Wall', '-Wextra', '-Werror', *mode,
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=cache_reserve',
        '-Wl,--wrap=fs_lock_acquired',
        '-DFS_HOST', '-D_GNU_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    try:
        # --timing: the complete relay first, then the cached path, each on a fresh image.
        for arguments in ((['--baseline'], []) if timing else (['--baseline'] if '--baseline' in sys.argv[1:] else [],)):
            image.write_bytes(b'')
            with image.open('r+b') as f:
                f.truncate(288 * 1024 * 1024)
            run('mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image))
            payload.write_bytes(bytes((i * 13 + (i >> 8) * 7 + (i >> 16)) & 255 for i in range(SIZE)))
            run('mmd', '-i', str(image), '::/BASEQ3')
            run('mcopy', '-i', str(image), str(payload), '::/BASEQ3/PAK0.PK3')
            payload.unlink()
            run(str(binary), str(image), *arguments)
            run('fsck.fat', '-n', str(image))
    finally:
        for path in (image, payload, binary):
            path.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

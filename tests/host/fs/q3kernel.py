"""fx-q3kernel: the Quake III (VISE) installer's file calls, per call kind,
over the production Win32/native/VFS/FAT/cache path on a production FAT32
geometry (4 KiB clusters): a 6 MiB setup archive of seeded bytes (no game
data) read in 2.6 KB pieces, 48 files installed with CreateDirectory,
GetFileAttributes, CreateFile, WriteFile, FlushFileBuffers, SetFileTime,
CloseHandle and SetFileAttributes. LeakSanitizer stays on. --baseline
reports without the per-call bounds (for the code before fx-q3kernel).
Run: nice -n 19 python3 -B tests/host/fs/q3kernel.py
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/q3kernel'
SIZE = 6 * 1024 * 1024


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/q3kernel_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c']
    binary, image, payload = OUT/'paths', OUT/'fat32.img', OUT/'archive.bin'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=cache_reserve', '-Wl,--wrap=fs_page_alloc',
        '-DFS_HOST', '-D_GNU_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    try:
        image.write_bytes(b'')
        with image.open('r+b') as f:
            f.truncate(288 * 1024 * 1024)
        run('mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image))
        payload.write_bytes(bytes((i * 13 + (i >> 8) * 7 + (i >> 16)) & 255 for i in range(SIZE)))
        run('mmd', '-i', str(image), '::/SETUP')
        run('mcopy', '-i', str(image), str(payload), '::/SETUP/ARCHIVE.BIN')
        payload.unlink()
        run(str(binary), str(image), *(['--baseline'] if '--baseline' in sys.argv[1:] else []))
        run('fsck.fat', '-n', str(image))
    finally:
        for path in (image, payload, binary):
            path.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

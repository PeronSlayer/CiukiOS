"""fx-gtatexconv: GTA III's CdStream reads of MODELS\\GTA3.IMG (positioned
ReadFile with OVERLAPPED offsets on a FILE_FLAG_NO_BUFFERING|OVERLAPPED
handle, 2048-byte sectors, repeated blocks) over the production
Win32/native/VFS/FAT/cache path, with the first-run TXD.IMG writer
interleaved. The archive is seeded (each 512-byte block carries its own
offset; no game data). Three geometries: 4 KiB clusters with the archive
resident in the cache, 4 KiB clusters with an evicting cache, 512-byte
clusters.
Run: nice -n 19 python3 -B tests/host/fs/gtaimg.py
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/gtaimg'
SIZE = 24 * 1024 * 1024
RUNS = ((8, 32), (8, 8), (1, 32))  # (sectors per cluster, cache MiB)


def run(*args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True, timeout=900)


def payload():
    pattern = [(i * 73 + 11) & 255 for i in range(251)]
    rot = [bytes(pattern[(r + j) % 251] for j in range(8, 512)) for r in range(251)]
    out = bytearray()
    for k in range(SIZE // 512):
        out += struct.pack('<Q', k * 512) + rot[(k * 29) % 251]
    return bytes(out)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/gtaimg_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c']
    binary, image, data = OUT / 'paths', OUT / 'fat32.img', OUT / 'GTA3.IMG'
    run('clang', '-std=c17', '-g', '-Wall', '-Wextra', '-Werror', '-O1', '-fsanitize=address,undefined',
        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
        '-Wl,--wrap=cache_reserve', '-DFS_HOST', '-D_GNU_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', binary)
    try:
        data.write_bytes(payload())
        for spc, cache_mb in RUNS:
            image.write_bytes(b'')
            with image.open('r+b') as f:
                f.truncate(288 * 1024 * 1024)
            run('mkfs.fat', '--invariant', '-F', '32', '-s', spc, image)
            for folder in ('::/PROGRAMS', '::/PROGRAMS/GTAIII', '::/PROGRAMS/GTAIII/MODELS'):
                run('mmd', '-i', image, folder)
            run('mcopy', '-i', image, data, '::/PROGRAMS/GTAIII/MODELS/GTA3.IMG')
            run(binary, image, SIZE, spc * 512, cache_mb)
            run('fsck.fat', '-n', image)
    finally:
        for path in (image, data, binary):
            path.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

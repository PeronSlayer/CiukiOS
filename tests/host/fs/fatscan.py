"""fx-fatscan: the free-cluster search of a FAT write on a busy volume.
The trial volume's shape (T23 trial of img8, 712f000a): a 512 MiB FAT32
volume with 4 KiB clusters and about 100,000 used clusters; a small file in a
low hole that another writer rewrites, 11,439 used clusters (the just
extracted pak0.pk3) after it, the free space after those. Two runs of one
binary, each on a fresh fixture:
  rewind: the production Win32 path (WriteFile 14,092 bytes per new file,
          two FlushFileBuffers), with the low file rewritten (CREATE_ALWAYS)
          before each installer file;
  busy:   FAT transactions; the low writer holds its claimed clusters while
          it waits for device I/O (writer turn suspended), and the installer's
          write runs then.
--baseline reports without the per-write bounds (for the code before
fx-fatscan, which walks the 11,439 entries on every write).
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/fatscan'
CLUSTER = 4096
USED = 100000
LOW = 4          # the rewritten file in the low hole
PAK = 11439      # pak0.pk3 of the Quake III Demo, in 4 KiB clusters


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def fixture(image):
    image.write_bytes(b'')
    with image.open('r+b') as f:
        f.truncate(512 * 1024 * 1024)
    run('mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image))
    one = OUT / 'one.bin'
    one.write_bytes(b'x')
    for name in ('FILL.BIN', 'REG.DAT', 'PAK0.PK3'):
        run('mcopy', '-i', str(image), str(one), '::/' + name)
    one.unlink()
    with image.open('r+b') as f:
        b = f.read(512)
        reserved, fats = struct.unpack_from('<HB', b, 14)
        total = struct.unpack_from('<I', b, 32)[0]
        fat_sectors, = struct.unpack_from('<I', b, 36)
        root, fsinfo = struct.unpack_from('<IH', b, 44)
        data = reserved + fats * fat_sectors
        clusters = (total - data) // 8
        f.seek(reserved * 512)
        fat = bytearray(f.read(fat_sectors * 512))
        fill = USED - 1 - LOW - PAK
        runs, first = {}, 3
        for name, count in (('FILL    BIN', fill), ('REG     DAT', LOW), ('PAK0    PK3', PAK)):
            runs[name] = (first, count)
            first += count
        for c in range(3, clusters + 2):
            struct.pack_into('<I', fat, c * 4, 0)
        for name, (start, count) in runs.items():
            for i in range(count):
                struct.pack_into('<I', fat, (start + i) * 4, start + i + 1 if i + 1 < count else 0x0fffffff)
        for copy in range(fats):
            f.seek((reserved + copy * fat_sectors) * 512)
            f.write(fat)
        f.seek((data + (root - 2) * 8) * 512)
        directory = bytearray(f.read(CLUSTER))
        for i in range(0, CLUSTER, 32):
            name = bytes(directory[i:i+11]).decode('ascii', 'replace')
            if name in runs:
                start, count = runs[name]
                struct.pack_into('<H', directory, i + 20, start >> 16)
                struct.pack_into('<H', directory, i + 26, start & 0xffff)
                struct.pack_into('<I', directory, i + 28, count * CLUSTER)
        f.seek((data + (root - 2) * 8) * 512)
        f.write(directory)
        f.seek(fsinfo * 512)
        info = bytearray(f.read(512))
        struct.pack_into('<II', info, 488, clusters - USED, first)
        f.seek(fsinfo * 512)
        f.write(info)
    run('fsck.fat', '-n', str(image))
    return runs['REG     DAT'][0], first


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/fatscan_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c']
    binary, image = OUT/'paths', OUT/'fat32.img'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=cache_reserve',
        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    extra = ['--baseline'] if '--baseline' in sys.argv[1:] else []
    try:
        for mode in ('rewind', 'busy'):
            low, frontier = fixture(image)
            print(f'FATSCAN fixture mode={mode} used={USED} low={low} frontier={frontier}', flush=True)
            run(str(binary), str(image), mode, str(low), str(frontier), *extra)
            run('fsck.fat', '-n', str(image))
    finally:
        for path in (image, binary):
            path.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

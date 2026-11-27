"""fx-q3io part A: random 512-byte reads across a 46 MB file (the Quake III
Demo pak0.pk3 size), contiguous, in four extents (its real layout) and
scattered in 64-cluster extents, on a production FAT32 geometry (4 KiB
clusters). The payload is seeded random bytes, no game data. LeakSanitizer
stays on. --baseline runs the same binary and fixtures (for the code before
fx-q3io, which exceeds the per-read bounds).
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import random
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/q3io'
SIZE = 46853694
CLUSTER = 4096


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def fixture(image, payload, shape):
    image.write_bytes(b'')
    with image.open('r+b') as f:
        f.truncate(288 * 1024 * 1024)
    run('mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image))
    run('mcopy', '-i', str(image), str(payload), '::/PAK0.PK3')
    count = (SIZE + CLUSTER - 1) // CLUSTER
    if shape == 'contiguous':
        run('fsck.fat', '-n', str(image))
        return 1, count
    data = payload.read_bytes()
    with image.open('r+b') as f:
        b = f.read(512)
        reserved, fats = struct.unpack_from('<HB', b, 14)
        fat_sectors = struct.unpack_from('<I', b, 36)[0]
        data_start = (reserved + fats * fat_sectors) * 512
        root = struct.unpack_from('<I', b, 44)[0]
        f.seek(data_start + (root - 2) * CLUSTER)
        directory = f.read(CLUSTER)
        entry = next(directory[i:i+32] for i in range(0, CLUSTER, 32) if directory[i:i+11] == b'PAK0    PK3')
        first = struct.unpack_from('<H', entry, 26)[0] | struct.unpack_from('<H', entry, 20)[0] << 16
        f.seek(reserved * 512)
        fat = bytearray(f.read(fat_sectors * 512))
        for i in range(count):
            assert struct.unpack_from('<I', fat, (first+i)*4)[0] & 0xfffffff == (first+i+1 if i+1 < count else 0xfffffff)
            struct.pack_into('<I', fat, (first+i)*4, 0)
        if shape == 'four':
            # pak0.pk3 on image ee36794b after the setup: four extents.
            cuts = [0, 2900, 6100, 9000, count]
            gaps = [0, 23, 61, 7]
            clusters, base = [], first
            for k in range(4):
                base += gaps[k]
                clusters += list(range(base, base + cuts[k+1] - cuts[k]))
                base += cuts[k+1] - cuts[k]
        else:
            # 64-cluster extents in a shuffled order, one free extent apart.
            extents = [list(range(first + 128*k, first + 128*k + 64)) for k in range((count + 63) // 64)]
            head, tail = extents[0], extents[1:]
            random.Random(0x0513).shuffle(tail)
            clusters = [c for extent in [head] + tail for c in extent][:count]
        for i, cluster in enumerate(clusters):
            assert struct.unpack_from('<I', fat, cluster*4)[0] == 0
            struct.pack_into('<I', fat, cluster*4, clusters[i+1] if i+1 < count else 0xfffffff)
            f.seek(data_start + (cluster-2)*CLUSTER)
            f.write(data[i*CLUSTER:(i+1)*CLUSTER].ljust(CLUSTER, b'\0'))
        for copy in range(fats):
            f.seek((reserved+copy*fat_sectors)*512)
            f.write(fat)
    run('fsck.fat', '-n', str(image))
    runs = 1 + sum(1 for a, b in zip(clusters, clusters[1:]) if b != a + 1)
    return runs, count


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/q3io_paths.c', 'tests/host/proc/signal_legacy.c',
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
    failed = []
    try:
        payload.write_bytes(random.Random(0x51a3).randbytes(SIZE))
        for shape in ('contiguous', 'four', 'scattered'):
            print('Q3IO fixture=' + shape, flush=True)
            extents, count = fixture(image, payload, shape)
            result = subprocess.run([str(binary), str(image), str(payload), str(extents), str(count)], cwd=ROOT)
            if result.returncode:
                failed.append(shape)
                if '--baseline' not in sys.argv[1:]:
                    raise SystemExit(result.returncode)
                continue
            run('fsck.fat', '-n', str(image))
    finally:
        for path in (image, payload, binary):
            path.unlink(missing_ok=True)
    if failed:
        print('Q3IO over bound: ' + ' '.join(failed))
        raise SystemExit(1)


if __name__ == '__main__':
    main()

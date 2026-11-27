"""Production FAT32 geometry, an 18 MB Quake-shaped file, all APIs.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import struct
import random
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/chaincache'
SIZE = 18254423 + 21696


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def fixture(image, shape):
    image.write_bytes(b'')
    with image.open('r+b') as f:
        f.truncate(288 * 1024 * 1024)
    run('mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image))
    data = bytes((i * 7 + (i >> 9) * 131 + (i >> 17)) & 255 for i in range(SIZE))
    payload = OUT / 'pak.bin'
    payload.write_bytes(data)
    run('mcopy', '-i', str(image), str(payload), '::/PAK0.PAK')
    payload.unlink()
    if shape=='contiguous':
        run('fsck.fat', '-n', str(image))
        return
    # Turn the verified contiguous fixture into three contiguous runs. This
    # models a backing .IMG split by allocation gaps, not corrupt FAT links.
    with image.open('r+b') as f:
        b = f.read(512)
        reserved, fats = struct.unpack_from('<HB', b, 14)
        fat_sectors = struct.unpack_from('<I', b, 36)[0]
        data_start = (reserved + fats * fat_sectors) * 512
        root = struct.unpack_from('<I', b, 44)[0]
        f.seek(data_start + (root - 2) * 4096)
        directory = f.read(4096)
        entry = next(directory[i:i+32] for i in range(0,4096,32) if directory[i:i+11] == b'PAK0    PAK')
        first = struct.unpack_from('<H', entry, 26)[0] | struct.unpack_from('<H', entry, 20)[0] << 16
        count = (SIZE + 4095) // 4096
        f.seek(reserved * 512)
        fat = bytearray(f.read(fat_sectors * 512))
        for i in range(count):
            assert struct.unpack_from('<I', fat, (first+i)*4)[0] & 0xfffffff == (first+i+1 if i+1<count else 0xfffffff)
            struct.pack_into('<I', fat, (first+i)*4, 0)
        if shape=='interleaved':
            clusters=[first+2*i for i in range(count)]
        elif shape=='reverse':
            clusters=[first]+list(range(first+count-1,first,-1))
        elif shape=='irregular':
            tail=list(range(first+1,first+count))
            random.Random(0xc1a0).shuffle(tail)
            clusters=[first]+tail
        else:
            clusters=[first+i+(0 if i<1024 else 7 if i<3072 else 19) for i in range(count)]
        for i, cluster in enumerate(clusters):
            assert struct.unpack_from('<I', fat, cluster*4)[0] == 0
            struct.pack_into('<I', fat, cluster*4, clusters[i+1] if i+1<count else 0xfffffff)
            f.seek(data_start + (cluster-2)*4096)
            f.write(data[i*4096:(i+1)*4096].ljust(4096,b'\0'))
        for copy in range(fats):
            f.seek((reserved+copy*fat_sectors)*512)
            f.write(fat)
    run('fsck.fat', '-n', str(image))


def counter_tests():
    flags = ('-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
             '-Isrc/kernel/include', '-Isrc/kernel/fs')
    common = ('src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c')
    for name in ('test_cache', 'test_vfs_contention'):
        extra = () if name == 'test_cache' else (
            'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
            'src/kernel/fs/fs_ro.c', '-Wl,--wrap=fs_lock_acquired,--wrap=fs_lock_released')
        binary = OUT / name
        run('clang', *flags, *common, *extra, 'tests/host/fs/' + name + '.c', '-o', str(binary))
        try:
            run(str(binary))
        finally:
            binary.unlink(missing_ok=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    if '--evidence-only' in sys.argv[1:]:
        counter_tests()
        return
    sources = ['tests/host/fs/chaincache_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c',
               'src/kernel/vm/dos_file.c', 'src/kernel/vm/dos_unified.c', 'src/kernel/vm/dos_unified_ifs.c']
    binary, image = OUT/'paths', OUT/'fat32.img'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=cache_reserve',
        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    try:
        for shape in ('contiguous','three-runs','interleaved','reverse','irregular'):
            print('CHAINCACHE fixture=' + shape, flush=True)
            fixture(image, shape)
            run(str(binary), str(image), *(['--baseline'] if '--baseline' in sys.argv[1:] else []),
                *(['--irregular'] if shape=='irregular' else []))
            run('fsck.fat', '-n', str(image))
    finally:
        image.unlink(missing_ok=True)
        binary.unlink(missing_ok=True)
    if '--evidence' in sys.argv[1:] and '--baseline' not in sys.argv[1:]:
        counter_tests()


if __name__ == '__main__':
    main()

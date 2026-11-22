"""fx-bigfolders item 8: FindFirstFile/FindNextFile over a 50,000-entry folder.

Production Win32 find service (W32_F_FIRST/W32_F_NEXT, what kernel32's
FindFirstFileA/W and FindNextFileA/W relay 1:1 and what Wine's shell32
CreateFolderEnumList calls for the common dialog's list) over the production
VFS/FAT/cache and a fake block device. The 50,000 entries (one in eight with a
long name, or none, one in 97 hidden) are written straight into a sparse FAT32 fixture
made by mkfs.fat and checked by fsck.fat; nothing is created through the kernel
and no file data exists. Two geometries: 4 KiB clusters (the production C:)
and 512-byte clusters (the longest cluster chain a 50,000-entry directory can
have), each with and without long names. --baseline reports without the per-call bounds (the code before the
retained directory position exceeds them).
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/w32bigfind'
ENTRIES = 50000
DATE = ((2026 - 1980) << 9) | (11 << 5) | 22
TIME = 12 << 11
LFN_OFFSETS = (1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30)


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def short_entry(name11, attr, first=0):
    e = bytearray(32)
    e[0:11] = name11
    e[11] = attr
    struct.pack_into('<HHHHHHHI', e, 14, TIME, DATE, DATE, first >> 16, TIME, DATE, first & 0xffff, 0)
    return bytes(e)


def checksum(name11):
    s = 0
    for b in name11:
        s = (((s & 1) << 7) | (s >> 1)) + b & 255
    return s


def lfn_entries(name, name11):
    units = [ord(c) for c in name]
    count = (len(units) + 12) // 13
    units += [0] if len(units) % 13 else []
    units += [0xffff] * (count * 13 - len(units))
    out, s = [], checksum(name11)
    for ordinal in range(count, 0, -1):
        e = bytearray(32)
        e[0] = ordinal | (0x40 if ordinal == count else 0)
        e[11], e[13] = 15, s
        for k, off in enumerate(LFN_OFFSETS):
            struct.pack_into('<H', e, off, units[(ordinal - 1) * 13 + k])
        out.append(bytes(e))
    return out


def directory_slots(first, long_every):
    slots = [short_entry(b'.          ', 0x10, first), short_entry(b'..         ', 0x10, 0)]
    for i in range(ENTRIES):
        attr = 0x22 if i % 97 == 0 else 0x20
        if long_every and i % long_every == 0:
            name11 = b'L%07d' % i + b'TXT'
            slots += lfn_entries('Long name %05d.txt' % i, name11)
        else:
            name11 = b'F%07d' % i + b'DAT'
        slots.append(short_entry(name11, attr))
    return slots


def fixture(image, mib, spc, long_every):
    image.write_bytes(b'')
    with image.open('r+b') as f:
        f.truncate(mib * 1024 * 1024)
    run('mkfs.fat', '--invariant', '-F', '32', '-s', str(spc), '-i', '00C1A5B1', str(image))
    with image.open('r+b') as f:
        b = f.read(512)
        sector, spc_read, reserved, fats = struct.unpack_from('<HBHB', b, 11)
        assert sector == 512 and spc_read == spc
        fat_sectors, = struct.unpack_from('<I', b, 36)
        root, = struct.unpack_from('<I', b, 44)
        fsinfo, = struct.unpack_from('<H', b, 48)
        cluster_bytes = spc * 512
        data = (reserved + fats * fat_sectors) * 512
        f.seek(reserved * 512)
        fat = bytearray(f.read(fat_sectors * 512))
        first = root + 1
        while struct.unpack_from('<I', fat, first * 4)[0] & 0x0fffffff:
            first += 1
        slots = directory_slots(first, long_every)
        assert len(slots) <= 65536  # FAT directory limit (Microsoft FAT specification)
        raw = b''.join(slots)
        count = (len(raw) + cluster_bytes - 1) // cluster_bytes
        for i in range(count):
            assert not struct.unpack_from('<I', fat, (first + i) * 4)[0] & 0x0fffffff
            struct.pack_into('<I', fat, (first + i) * 4, first + i + 1 if i + 1 < count else 0x0fffffff)
        f.seek(data + (first - 2) * cluster_bytes)
        f.write(raw.ljust(count * cluster_bytes, b'\0'))
        # The folder's own entry, in the first free slot of the root.
        f.seek(data + (root - 2) * cluster_bytes)
        directory = f.read(cluster_bytes)
        slot = next(i for i in range(0, cluster_bytes, 32) if directory[i] == 0)
        f.seek(data + (root - 2) * cluster_bytes + slot)
        f.write(short_entry(b'BIG        ', 0x10, first))
        for copy in range(fats):
            f.seek((reserved + copy * fat_sectors) * 512)
            f.write(fat)
        f.seek(fsinfo * 512 + 488)
        free, = struct.unpack('<I', f.read(4))
        f.seek(fsinfo * 512 + 488)
        f.write(struct.pack('<II', free - count, first + count))
    run('fsck.fat', '-n', str(image))
    return len(slots), count


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/w32bigfind_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c']
    binary, image = OUT / 'paths', OUT / 'fat32.img'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=cache_reserve',
        '-DFS_HOST', '-DH57_DOSPERF', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    try:
        # Long names (several slots per entry) and 8.3-only names (one slot
        # each, the longest run of entries per cluster).
        for mib, spc, long_every in ((288, 8, 8), (288, 8, 0), (64, 1, 8), (64, 1, 0)):
            slots, clusters = fixture(image, mib, spc, long_every)
            print(f'W32BIGFIND fixture cluster_bytes={spc * 512} entries={ENTRIES} '
                  f'long_name_every={long_every} slots={slots} directory_clusters={clusters}', flush=True)
            run(str(binary), str(image), str(ENTRIES), str(clusters), str(long_every),
                *(['--baseline'] if '--baseline' in sys.argv[1:] else []))
            run('fsck.fat', '-n', str(image))
    finally:
        image.unlink(missing_ok=True)
        binary.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

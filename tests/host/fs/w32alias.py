"""fx-instwin32: the 8.3 alias search of a long name, on the production path.

Builds tests/host/fs/w32alias_paths.c (production Win32 file service, VFS,
FAT and cache over a fake block device) and runs it on a sparse FAT32 fixture
with the production geometry (4 KiB clusters). The fixture's BIG folder is
written straight into the image: HELD-1 files whose 8.3 names are the numeric
tails ~1..~HELD of the basis LONGNAME.TXT, without ~GAP, so the alias search
of one more long name has to pass more used tails than one search window
holds. fsck.fat checks the image before and after.

--baseline reports without the cost bounds (the code before fx-instwin32
exceeds them: one whole-directory scan per candidate tail).
VCACHE_IO_MODEL=timed applies 2 ms per flush and 10 us per written sector
during the Wise measurement; the default only counts the same model cost.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/w32alias'
HELD, GAP = 2500, 2200   # FAT_ALIAS_WINDOW is 1,024 tails: the third window, then past the last
DATE = ((2026 - 1980) << 9) | (11 << 5) | 27
TIME = 12 << 11


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def short_entry(name11, attr, first=0):
    e = bytearray(32)
    e[0:11] = name11
    e[11] = attr
    struct.pack_into('<HHHHHHHI', e, 14, TIME, DATE, DATE, first >> 16, TIME, DATE, first & 0xffff, 0)
    return bytes(e)


def tail_name(tail):
    """LONGNAME.TXT with the numeric tail of the FAT specification: the basis
    gives up one character for every digit beyond the first."""
    digits = str(tail)
    return ('LONGNAME'[:7 - len(digits)] + '~' + digits).ljust(8).encode() + b'TXT'


def fixture(image):
    image.write_bytes(b'')
    with image.open('r+b') as f:
        f.truncate(288 * 1024 * 1024)
    run('mkfs.fat', '--invariant', '-F', '32', '-s', '8', '-i', '00C1A5A1', str(image))
    with image.open('r+b') as f:
        b = f.read(512)
        sector, spc, reserved, fats = struct.unpack_from('<HBHB', b, 11)
        assert (sector, spc) == (512, 8)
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
        slots = [short_entry(b'.          ', 0x10, first), short_entry(b'..         ', 0x10, 0)]
        slots += [short_entry(tail_name(t), 0x20) for t in range(1, HELD + 1) if t != GAP]
        raw = b''.join(slots)
        count = (len(raw) + cluster_bytes - 1) // cluster_bytes + 1  # one spare cluster for the new entries
        for i in range(count):
            assert not struct.unpack_from('<I', fat, (first + i) * 4)[0] & 0x0fffffff
            struct.pack_into('<I', fat, (first + i) * 4, first + i + 1 if i + 1 < count else 0x0fffffff)
        f.seek(data + (first - 2) * cluster_bytes)
        f.write(raw.ljust(count * cluster_bytes, b'\0'))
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


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/w32alias_paths.c', 'tests/host/proc/signal_legacy.c',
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
        fixture(image)
        run(str(binary), str(image), str(HELD), str(GAP), *([next(a for a in sys.argv[1:] if a in ('--baseline', '--write-through'))] if any(a in ('--baseline','--write-through') for a in sys.argv[1:]) else []))
        run('fsck.fat', '-n', str(image))
    finally:
        image.unlink(missing_ok=True)
        binary.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

"""fx-diskresize: GNU parted 3.6's FAT resizer with the CiukiOS journal on real
FAT images (no QEMU, no OS image).

Disks are sparse files under build/host/fatresize with an MBR written here;
every volume is made by mkfs.fat (dosfstools) and filled with mtools; the
resize runs through tests/host/fs/fatresize_tool.c (production glue, vendored
libparted resizer, production ScanDisk pre-check). Oracles: `fsck.fat -n` on
each resulting partition, the SHA-256 of every file read back with mtools,
and an `mdir` listing compare.

Cases: the owner's layout (C: 512 MiB at LBA 2048, D: from LBA 1048576 to the
end, D: moved right then C: extended to 1 GiB) at reduced and at full 64 GiB
size, shrink with data at the end (relocation), FAT16, refusals (too small,
dirty volume, overlap, start moved left, sector 2047 in use), cancellation,
the boot-time scheduled request, and a power cut after every device write of
whole operations with the write cache both lost and kept.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'scripts/test'))
OUT = ROOT / 'build/host/fatresize'
TOOL = OUT / 'fatresize_tool'
ENV = dict(os.environ, MTOOLS_SKIP_CHECK='1', MTOOLS_NO_VFAT='0', LC_ALL='C.UTF-8', TZ='UTC')
FAST = os.environ.get('FATRESIZE_FAST') == '1'
# fx-resizeowner: the resizer's record services (layout-bound records follow
# the resize inside its journal or refuse it).
RECORDS = ('resize_records', 'owner_relocate', 'fatview')


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, TMPDIR=str(OUT))
    import runpy
    runpy.run_path(str(ROOT / 'apps/fatresz/build.py'))['build'](OUT / 'fatresz', 'clang', True)
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-macro-redefined',
                    '-DCIUKI_FATRESZ_HOST_PATH="' + str(OUT / 'fatresz') + '"',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-DFS_HOST',
                    '-D_POSIX_C_SOURCE=200809L', '-pthread', '-I', str(ROOT / 'src/kernel/include'),
                    '-I', str(ROOT / 'src/kernel/fs'), str(ROOT / 'tests/host/fs/fatresize_tool.c'),
                    str(ROOT / 'src/kernel/fs/fatresize.c'), str(ROOT / 'src/kernel/fs/scandisk.c'),
                    *(str(ROOT / f'src/kernel/fs/{n}.c') for n in RECORDS), str(ROOT / 'src/kernel/lib/sha256.c'),
                    str(ROOT / 'src/kernel/fs/fs_port.c'), str(ROOT / 'src/kernel/lib/fmt.c'), str(ROOT / 'tests/host/fs/resize_program.c'),
                    '-o', str(TOOL)], check=True, env=env)


def build_stack():
    """The integrated host binary: storage, editor lease, libdisk, the Disk
    Management model, storage_resize.c and the independent resizer process."""
    env = dict(os.environ, TMPDIR=str(OUT))
    binary = OUT / 'diskresize_stack'
    kernel = ['fs_port', 'blkreq', 'cache', 'partition', 'path', 'fat', 'vfs', 'fs_ro', 'iso9660', 'ntfs_ro',
              'ntfs_fs', 'mount', 'disklease', 'pagefile', 'storage_resize', 'fatresize', 'scandisk', *RECORDS]
    subprocess.run(['clang', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-std=c17', '-Wall', '-Wextra', '-Werror',
                    '-DCIUKI_FATRESZ_HOST_PATH="' + str(OUT / 'fatresz') + '"',
                    '-g', '-O1', '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-pthread',
                    '-Wno-macro-redefined', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                    '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                    '-I', str(ROOT / 'sdk/libdisk/include'),
                    *(str(ROOT / f'src/kernel/fs/{n}.c') for n in kernel),
                    str(ROOT / 'src/kernel/drivers/blkpart.c'), str(ROOT / 'src/kernel/lib/fmt.c'),
                    str(ROOT / 'src/kernel/lib/sha256.c'), str(ROOT / 'sdk/libdisk/disk.c'), str(ROOT / 'sdk/libdisk/format.c'), str(ROOT / 'sdk/libdisk/sha256.c'),
                    str(ROOT / 'apps/systools/diskmgmt_model.c'), str(ROOT / 'tests/host/fs/fake.c'),
                    str(ROOT / 'tests/host/fs/test_diskresize_stack.c'), str(ROOT / 'tests/host/fs/resize_program.c'), '-o', str(binary)],
                   check=True, env=env)
    return binary


def run(*args, env=None, **kw):
    return subprocess.run([str(a) for a in args], env=env or ENV, capture_output=True, text=True, **kw)


def tool(image, *args, env=None):
    result = run(TOOL, image, *args, timeout=900, env=env)
    assert result.returncode == 0, (args, result.stdout, result.stderr)
    out = {}
    for line in result.stdout.splitlines():
        if '=' in line:
            key, value = line.split('=', 1)
            out.setdefault(key, value)
    out['_text'] = result.stdout
    assert out.get('leak') == '0', result.stdout
    assert 'progress_regressed' not in out, result.stdout
    return out


def content(name, size):
    seed = hashlib.sha256(name.encode()).digest()
    block = hashlib.sha256(seed).digest() * 128
    return (block * (size // len(block) + 1))[:size]


class Disk:
    """A sparse whole-disk image with an MBR (and optional EBR chain)."""

    def __init__(self, name, sectors):
        self.path = OUT / f'{name}.img'
        self.path.unlink(missing_ok=True)
        with self.path.open('wb') as f:
            f.truncate(sectors * 512)
        self.sectors = sectors
        mbr = bytearray(512)
        mbr[440:444] = b'CIUK'
        mbr[510:512] = b'\x55\xaa'
        self.write(0, bytes(mbr))

    def read(self, lba, count=1):
        with self.path.open('rb') as f:
            f.seek(lba * 512)
            return f.read(count * 512)

    def write(self, lba, data):
        with self.path.open('r+b') as f:
            f.seek(lba * 512)
            f.write(data)

    def set_entry(self, table, slot, start, count, kind=0x0c, active=False):
        sector = bytearray(self.read(table))
        entry = bytes([0x80 if active else 0, 0xfe, 0xff, 0xff, kind, 0xfe, 0xff, 0xff]) + \
            struct.pack('<II', start - table if table else start, count)
        sector[446 + slot * 16:462 + slot * 16] = entry
        sector[510:512] = b'\x55\xaa'
        self.write(table, bytes(sector))

    def entry(self, table, slot):
        p = self.read(table)[446 + slot * 16:462 + slot * 16]
        start, count = struct.unpack('<II', p[8:16])
        return (start + (table if table else 0), count) if p[4] else None

    def format(self, start, count, fat=32, spc=8, reserved=160, label='CIUKIOS'):
        args = ['mkfs.fat', '--invariant', f'--offset={start}', '-h', str(start), '-F', str(fat), '-s', str(spc),
                '-n', label]
        if fat == 32:
            args += ['-R', str(reserved)]
        result = run(*args, self.path, count // 2)
        assert result.returncode == 0, result.stderr

    def mt(self, start):
        return f'{self.path}@@{start * 512}'

    def mkdir(self, start, path):
        result = run('mmd', '-i', self.mt(start), path)
        assert result.returncode == 0, result.stderr

    def put(self, start, path, data):
        staging = OUT / 'staging.bin'
        staging.write_bytes(data)
        result = run('mcopy', '-o', '-i', self.mt(start), staging, path)
        staging.unlink()
        assert result.returncode == 0, result.stderr

    def delete(self, start, path):
        result = run('mdel', '-i', self.mt(start), path)
        assert result.returncode == 0, result.stderr

    def listing(self, start):
        result = run('mdir', '-/', '-a', '-i', self.mt(start), '::/')
        assert result.returncode == 0, result.stderr
        # The free-space and directory-size lines change with the size.
        return [l for l in result.stdout.splitlines() if 'bytes free' not in l and 'Total files' not in l]

    def hashes(self, start, files):
        out = {}
        for path in files:
            result = subprocess.run(['mtype', '-i', self.mt(start), path], env=ENV, capture_output=True)
            assert result.returncode == 0, (path, result.stderr)
            out[path] = hashlib.sha256(result.stdout).hexdigest()
        return out

    def fsck(self, start, count):
        """fsck.fat -n on a sparse extraction of the partition."""
        target = OUT / 'partition.img'
        target.unlink(missing_ok=True)
        with self.path.open('rb') as src, target.open('wb') as dst:
            dst.truncate(count * 512)
            begin, end = start * 512, (start + count) * 512
            fd = src.fileno()
            pos = begin
            while pos < end:
                try:
                    data = os.lseek(fd, pos, os.SEEK_DATA)
                except OSError:
                    break
                if data >= end:
                    break
                hole = min(os.lseek(fd, data, os.SEEK_HOLE), end)
                dst.seek(data - begin)
                at = data
                while at < hole:
                    chunk = os.pread(fd, min(hole - at, 1 << 22), at)
                    dst.write(chunk)
                    at += len(chunk)
                pos = hole
        result = run('fsck.fat', '-n', target)
        target.unlink()
        assert result.returncode == 0, result.stdout + result.stderr
        return result.stdout

    def bpb(self, start):
        b = self.read(start)
        return dict(reserved=struct.unpack_from('<H', b, 14)[0], total=struct.unpack_from('<I', b, 32)[0],
                    hidden=struct.unpack_from('<I', b, 28)[0], spc=b[13],
                    label=(b[71:82] if struct.unpack_from('<H', b, 17)[0] == 0 else b[43:54]))

    def digest(self):
        """SHA-256 of the image data extents, holes included as zeros."""
        h = hashlib.sha256()
        with self.path.open('rb') as f:
            fd = f.fileno()
            size = os.fstat(fd).st_size
            pos = 0
            while pos < size:
                try:
                    data = os.lseek(fd, pos, os.SEEK_DATA)
                except OSError:
                    data = size
                h.update(b'H%d:%d' % (pos, data - pos))
                if data >= size:
                    break
                hole = os.lseek(fd, data, os.SEEK_HOLE)
                at = data
                while at < hole:
                    chunk = os.pread(fd, min(hole - at, 1 << 22), at)
                    h.update(chunk)
                    at += len(chunk)
                pos = hole
        return h.hexdigest()

    def unlink(self):
        self.path.unlink(missing_ok=True)


def fill(disk, start, plan):
    """plan: list of (path, size); directories end with '/'. Returns hashes."""
    files = []
    for path, size in plan:
        if path.endswith('/'):
            disk.mkdir(start, '::' + path.rstrip('/'))
        else:
            disk.put(start, '::' + path, content(path, size))
            files.append('::' + path)
    return disk.hashes(start, files)


C_PLAN = [('/SYSTEM/', 0), ('/SYSTEM/VMM.ELF', 3 << 20), ('/SYSTEM/BOOT.CFG', 120), ('/WINDOWS/', 0),
          ('/WINDOWS/SYSTEM/', 0), ('/WINDOWS/SYSTEM/USER32.DLL', 700 << 10), ('/WINDOWS/Long file name.txt', 5000),
          ('/CiukiOS/', 0), ('/CiukiOS/Users/', 0), ('/CiukiOS/Users/CiukiUser/', 0),
          ('/CiukiOS/Users/CiukiUser/Documento con un nome lungo.doc', 70000), ('/GAMES/', 0),
          ('/GAMES/DOOM.WAD', 11 << 20), ('/AUTOEXEC.BAT', 300)] + \
         [(f'/WINDOWS/SYSTEM/F{i:04d}.DAT', 512 * (i % 37) + i) for i in range(160)]
D_PLAN = [('/DATA/', 0), ('/DATA/ARCHIVE.ZIP', 9 << 20), ('/DATA/Photos/', 0)] + \
         [(f'/DATA/Photos/IMG_{i:04d}.JPG', 40000 + 977 * i) for i in range(60)]


class FatResizeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for name in ('mkfs.fat', 'fsck.fat', 'mcopy', 'mdir', 'mtype', 'mmd', 'mdel', 'clang'):
            if not shutil.which(name):
                raise unittest.SkipTest(f'missing {name}')
        build()

    def owner_layout(self, name, sectors, c_end=1048576, d_plan=D_PLAN):
        disk = Disk(name, sectors)
        disk.set_entry(0, 0, 2048, c_end - 2048, active=True)
        disk.set_entry(0, 1, c_end, sectors - c_end)
        disk.format(2048, c_end - 2048, fat=32, spc=8, reserved=160, label='CIUKIOS')
        # Windows/mkfs.fat cluster sizes: 32 KiB on the 59 GiB trial D:,
        # 4 KiB on the reduced disks (FAT32 needs at least 65525 clusters).
        d_spc = 64 if sectors - c_end >= 32 << 21 else 8
        disk.format(c_end, sectors - c_end, fat=32, spc=d_spc, reserved=32, label='DATA')
        c = fill(disk, 2048, C_PLAN)
        d = fill(disk, c_end, d_plan)
        return disk, c, d

    def check_volume(self, disk, start, count, hashes, listing=None, resized=True):
        total = disk.bpb(start)['total']
        self.assertEqual(total, count) if resized else self.assertLessEqual(total, count)
        self.assertEqual(disk.bpb(start)['hidden'], start)
        disk.fsck(start, count)
        self.assert_fsinfo(disk, start)
        self.assertEqual(disk.hashes(start, list(hashes)), hashes)
        if listing is not None:
            self.assertEqual(disk.listing(start), listing)

    def assert_fsinfo(self, disk, start):
        """fx-extendacc: a clean FAT32 mount trusts FSI_Free_Count (src/kernel/fs/fat.c fat_trust_clean, as
        Windows 98 does), so the resizer must leave the real free-cluster count there (libparted resize.c
        writes fat_info_sector_generate's count after the new FAT)."""
        import disk_resize as dr
        if disk.read(start)[22:24] != bytes(2):                    # BPB_FATSz16 set: FAT12/16 has no FSInfo
            return
        with disk.path.open('rb') as stream:
            census = dr.fat_census(stream, start * 512)
        self.assertEqual(census['fsinfo_free'], census['free'], census)

    def test_owner_layout_move_d_then_extend_c(self):
        sectors = 6 << 20  # 3 GiB
        disk, c, d = self.owner_layout('owner', sectors)
        c_list, d_list = disk.listing(2048), disk.listing(1048576)
        # 1. D: start moves right by 512 MiB (shrink from the front).
        r = tool(disk.path, 'run', 0, 1, 1048576, sectors - 1048576, 2097152, sectors - 2097152)
        self.assertEqual(r['result'], '0', r['_text'])
        self.assertEqual(disk.entry(0, 1), (2097152, sectors - 2097152))
        self.assertEqual(disk.bpb(2097152)['label'], b'DATA       ')
        self.check_volume(disk, 2097152, sectors - 2097152, d, d_list)
        self.check_volume(disk, 2048, 1048576 - 2048, c, c_list, resized=False)
        # 2. C: extended into the freed space (same start), to 1 GiB.
        r = tool(disk.path, 'run', 0, 0, 2048, 1048576 - 2048, 2048, 2097152 - 2048)
        self.assertEqual(r['result'], '0', r['_text'])
        self.assertEqual(disk.entry(0, 0), (2048, 2097152 - 2048))
        b = disk.bpb(2048)
        self.assertEqual((b['reserved'], b['spc'], b['label']), (160, 8, b'CIUKIOS    '))
        self.check_volume(disk, 2048, 2097152 - 2048, c, c_list)
        self.check_volume(disk, 2097152, sectors - 2097152, d, d_list)
        self.assertEqual(disk.read(2047), bytes(512))
        print(f"PASS owner layout: D: moved right, C: extended to 1 GiB (journal {r['journal']} sectors, "
              f"{r['records']} records, {r['runs']} runs)")
        disk.unlink()

    def test_owner_layout_full_size(self):
        """The trial disk itself: 64 GiB, C: 512 MiB, D: 59+ GiB from LBA 1048576 (sparse)."""
        sectors = 64 << 21
        disk, c, d = self.owner_layout('owner64', sectors, d_plan=D_PLAN[:6])
        q = tool(disk.path, 'query', 1048576, sectors - 1048576)
        self.assertEqual((q['result'], q['fat_type'], q['clean']), ('0', '32', '1'))
        self.assertLess(int(q['min_sectors']), 1 << 21)
        r = tool(disk.path, 'run', 0, 1, 1048576, sectors - 1048576, 2097152, sectors - 2097152)
        self.assertEqual(r['result'], '0', r['_text'])
        self.check_volume(disk, 2097152, sectors - 2097152, d)
        r = tool(disk.path, 'run', 0, 0, 2048, 1048576 - 2048, 2048, 2097152 - 2048)
        self.assertEqual(r['result'], '0', r['_text'])
        self.check_volume(disk, 2048, 2097152 - 2048, c)
        self.assertEqual(disk.bpb(2048)['reserved'], 160)
        print(f"PASS owner layout at full size (64 GiB disk, D: {(sectors - 2097152) >> 21} GiB)")
        disk.unlink()

    def test_shrink_relocates_data_at_the_end(self):
        sectors = 1 << 21  # 1 GiB disk, one data partition
        disk = Disk('shrink', sectors)
        disk.set_entry(0, 0, 2048, sectors - 2048)
        disk.format(2048, sectors - 2048, fat=32, spc=8, label='SHRINK')
        # Fill, then free the front: the remaining files sit near the end.
        hashes = fill(disk, 2048, [('/BULK/', 0)] + [(f'/BULK/B{i:03d}.BIN', 3 << 20) for i in range(250)] +
                      [('/KEEP/', 0), ('/KEEP/Deep/', 0)] + [(f'/KEEP/Deep/K{i:03d}.BIN', 200000 + i) for i in range(40)])
        for i in range(0, 245):
            disk.delete(2048, f'::/BULK/B{i:03d}.BIN')
            del hashes[f'::/BULK/B{i:03d}.BIN']
        listing = disk.listing(2048)
        new = 400 << 11  # 400 MiB: FAT32 keeps >= 65525 clusters of 4 KiB
        r = tool(disk.path, 'run', 0, 0, 2048, sectors - 2048, 2048, new)
        self.assertEqual(r['result'], '0', r['_text'])
        self.assertEqual(disk.entry(0, 0), (2048, new))
        self.check_volume(disk, 2048, new, hashes, listing)
        print(f"PASS shrink with data at the end relocated ({r['direct']} direct writes, journal {r['journal']})")
        disk.unlink()

    @staticmethod
    def fat32_clusters(length, align, spc, reserved):
        """libparted calc.c calc_sizes (FAT32 branch), written out again from the algorithm: clusters of a
        FAT32 volume of `length` sectors (no FAT32 result is valid below 65525 clusters)."""
        space = length - reserved - align
        fat = 0
        for _ in range(2):
            count = (space - fat) // spc
            fat = -(-(count + 2) // 128)
        return (space - 2 * fat) // spc

    def shrink_floor(self, align, reserved):
        """The smallest length that keeps >= 65525 clusters at the volume's own cluster size or a halved one
        (libparted fat_calc_resize_sizes tries them downwards to 4 KiB)."""
        length = 65525 * 8 + reserved
        while True:
            c = align
            while c >= 8:
                if self.fat32_clusters(length, align, c, reserved) >= 65525:
                    return length
                c //= 2
            length += 1

    def test_fat32_shrink_never_below_65525_clusters(self):
        """fx-accextend round 2: FAT specification 1.03 ("FAT Type Determination") reads a volume with fewer than
        65525 clusters as FAT16, so a FAT32 shrink to 65520..65524 clusters (libparted's own 0xfff0) produced a volume
        every other implementation misreads. The resizer refuses it, and the query's minimum never goes below it
        (before port notes C10/C11 the FAT16 layouts that fit a 1 GiB volume's data lowered it to ~half)."""
        for spc, sectors in ((8, 1 << 21), (16, 1 << 22)):
            disk = Disk(f'floor{spc}', sectors)
            disk.set_entry(0, 0, 2048, sectors - 2048)
            disk.format(2048, sectors - 2048, fat=32, spc=spc, label='FLOOR')
            hashes = fill(disk, 2048, [('/A/', 0)] + [(f'/A/F{i:02d}.BIN', 30000 + 7 * i) for i in range(20)])
            reserved = disk.bpb(2048)['reserved']
            floor = self.shrink_floor(spc, reserved)
            # The boundary itself: floor-1 would be 65524 clusters (or fewer), floor is the first valid length.
            self.assertLess(max(self.fat32_clusters(floor - 1, spc, c, reserved) for c in (spc, spc // 2, spc // 4)
                                if c >= 8), 65525)
            q = tool(disk.path, 'query', 2048, sectors - 2048)
            self.assertEqual((q['fat_type'], q['cluster_bytes']), ('32', str(spc * 512)))
            self.assertGreaterEqual(int(q['min_sectors']), floor, q['_text'])
            least = int(q['min_sectors'])
            before = disk.digest()
            for refused in (floor - 1, floor):      # libparted adds 64 sectors of leeway above its computed minimum
                r = tool(disk.path, 'run', 0, 0, 2048, sectors - 2048, 2048, refused)
                self.assertNotEqual(r['result'], '0', r['_text'])
                self.assertEqual(disk.digest(), before)
            self.assertIn('65525 clusters', tool(disk.path, 'run', 0, 0, 2048, sectors - 2048, 2048, floor - 1)['reason'])
            r = tool(disk.path, 'run', 0, 0, 2048, sectors - 2048, 2048, least)
            self.assertEqual(r['result'], '0', r['_text'])
            b = disk.bpb(2048)
            fat_sectors = struct.unpack_from('<I', disk.read(2048), 36)[0]
            clusters = (b['total'] - b['reserved'] - 2 * fat_sectors) // b['spc']
            self.assertEqual(b['total'], least)
            self.assertGreaterEqual(clusters, 65525, (spc, b))
            self.assertLess(clusters, 65525 + 64, (spc, b))     # right at the limit, not far above it
            disk.fsck(2048, least)
            self.assertEqual(disk.hashes(2048, list(hashes)), hashes)
            # The shrunk volume (its cluster size may have been halved) has its own floor and minimum.
            again = tool(disk.path, 'query', 2048, least)
            self.assertGreaterEqual(int(again['min_sectors']), self.shrink_floor(b['spc'], reserved))
            r = tool(disk.path, 'run', 0, 0, 2048, least, 2048, self.shrink_floor(b['spc'], reserved) - 1)
            self.assertNotEqual(r['result'], '0', r['_text'])
            self.assertIn('65525 clusters', r['reason'], r['_text'])
            print(f'PASS FAT32 floor: {b["spc"] * 512} byte clusters: floor {floor}, minimum {least} sectors = '
                  f'{clusters} clusters (everything below refused)')
            disk.unlink()

    def test_fat16_extend_and_move(self):
        sectors = 1 << 20
        disk = Disk('fat16', sectors)
        disk.set_entry(0, 0, 2048, 400000, kind=0x0e)
        disk.format(2048, 400000, fat=16, spc=8, label='SIXTEEN')
        hashes = fill(disk, 2048, [('/A/', 0)] + [(f'/A/F{i:02d}.TXT', 7000 * i + 5) for i in range(30)] +
                      [(f'/R{i:02d}.TXT', 100 + i) for i in range(20)])
        listing = disk.listing(2048)
        r = tool(disk.path, 'run', 0, 0, 2048, 400000, 2048, 500000)
        self.assertEqual(r['result'], '0', r['_text'])
        self.check_volume(disk, 2048, 500000, hashes, listing)
        r = tool(disk.path, 'run', 0, 0, 2048, 500000, 4096, 480000)
        self.assertEqual(r['result'], '0', r['_text'])
        self.assertEqual(disk.entry(0, 0), (4096, 480000))
        self.check_volume(disk, 4096, 480000, hashes, listing)
        print('PASS FAT16 extend and start moved right')
        disk.unlink()

    def test_program_exit_before_commit_keeps_old_layout(self):
        disk = Disk('program-killed', 1 << 20)
        disk.set_entry(0, 0, 2048, 400000, kind=0x0e)
        disk.format(2048, 400000, fat=16, spc=8, label='SIXTEEN')
        hashes = fill(disk, 2048, [('/KEEP.BIN', 200000)])
        r = tool(disk.path, 'run', 0, 0, 2048, 400000, 4096, 480000,
                 env=dict(ENV, CIUKI_FATRESZ_KILL_AFTER_WRITES='3'))
        self.assertNotEqual(r['result'], '0')
        self.assertEqual(disk.entry(0, 0), (2048, 400000))
        self.assertEqual(disk.read(2047), bytes(512))
        self.check_volume(disk, 2048, 400000, hashes, resized=False)
        r = tool(disk.path, 'run', 0, 0, 2048, 400000, 4096, 480000)
        self.assertEqual(r['result'], '0', r['_text'])
        self.check_volume(disk, 4096, 480000, hashes)
        disk.unlink()

    def test_missing_program_preserves_layout(self):
        disk = Disk('program-missing', 1 << 20)
        disk.set_entry(0, 0, 2048, 400000, kind=0x0e)
        disk.format(2048, 400000, fat=16, spc=8, label='SIXTEEN')
        hashes = fill(disk, 2048, [('/KEEP.BIN', 200000)])
        r = tool(disk.path, 'run', 0, 0, 2048, 400000, 4096, 480000,
                 env=dict(ENV, CIUKI_FATRESZ_HOST='/bin/false'))
        self.assertNotEqual(r['result'], '0')
        self.assertEqual(r['writes'], '0')
        self.assertEqual(disk.entry(0, 0), (2048, 400000))
        self.check_volume(disk, 2048, 400000, hashes, resized=False)
        disk.unlink()

    def test_committed_recovery_needs_no_program(self):
        disk = Disk('program-free-replay', 1 << 20)
        disk.set_entry(0, 0, 2048, 400000, kind=0x0e)
        disk.format(2048, 400000, fat=16, spc=8, label='SIXTEEN')
        hashes = fill(disk, 2048, [('/KEEP.BIN', 200000)])
        template = OUT / 'program-free-replay-template.img'
        shutil.copyfile(disk.path, template)
        target = (0, 0, 2048, 400000, 4096, 480000)
        clean = tool(disk.path, 'run', *target)
        self.assertEqual(clean['result'], '0', clean['_text'])
        shutil.copyfile(template, disk.path)
        cut = tool(disk.path, 'run', *target, 'cut=' + str(int(clean['writes']) - 1), 'keep')
        self.assertEqual(cut['power_cut'], '1')
        self.assertEqual(tool(disk.path, 'pending')['pending_state'], '2')
        replay = tool(disk.path, 'boot', env=dict(ENV, CIUKI_FATRESZ_HOST='/bin/false'))
        self.assertEqual(replay['result'], '0', replay['_text'])
        self.assertEqual(replay['replayed'], '1')
        self.assertEqual(disk.entry(0, 0), (4096, 480000))
        self.check_volume(disk, 4096, 480000, hashes)
        template.unlink()
        disk.unlink()

    def test_refusals_leave_the_disk_unchanged(self):
        sectors = 3 << 20
        disk, c, d = self.owner_layout('refuse', sectors, c_end=1048576)
        before = disk.digest()
        cases = [
            # too small for the data
            (('run', 0, 0, 2048, 1048576 - 2048, 2048, 40000), 'shrink'),
            # overlaps D:
            (('run', 0, 0, 2048, 1048576 - 2048, 2048, 1200000), 'overlaps'),
            # start moved left
            (('run', 0, 1, 1048576, sectors - 1048576, 1000000, sectors - 1000000), 'only move right'),
            # wrong current extent
            (('run', 0, 1, 1048000, sectors - 1048576, 1100000, 100000), 'not in the partition table'),
        ]
        for args, text in cases:
            r = tool(disk.path, *args)
            self.assertNotEqual(r['result'], '0', args)
            self.assertIn(text, r['reason'], r['_text'])
            self.assertEqual(disk.digest(), before, args)
        # A dirty volume (FAT[1] clean bit cleared in both FATs) is refused.
        b = disk.read(1048576)
        reserved, fatsz = struct.unpack_from('<H', b, 14)[0], struct.unpack_from('<I', b, 36)[0]
        for copy in range(2):
            lba = 1048576 + reserved + copy * fatsz
            sector = bytearray(disk.read(lba))
            struct.pack_into('<I', sector, 4, struct.unpack_from('<I', sector, 4)[0] & ~0x08000000)
            disk.write(lba, bytes(sector))
        dirty = disk.digest()
        r = tool(disk.path, 'run', 0, 1, 1048576, sectors - 1048576, 2097152, sectors - 2097152)
        self.assertNotEqual(r['result'], '0')
        self.assertIn('ScanDisk', r['reason'])
        self.assertEqual(disk.digest(), dirty)
        # Sector 2047 holding foreign data (a boot manager) is never overwritten.
        disk.write(2047, b'GRUB' + bytes(508))
        foreign = disk.digest()
        r = tool(disk.path, 'run', 0, 0, 2048, 1048576 - 2048, 2048, 1048576 - 4096)
        self.assertNotEqual(r['result'], '0')
        self.assertIn('2047', r['reason'])
        self.assertEqual(disk.digest(), foreign)
        print('PASS refusals: too small, overlap, start left, stale extent, dirty volume, foreign sector 2047')
        disk.unlink()

    def test_cancel_before_commit_keeps_the_old_layout(self):
        sectors = 3 << 20
        disk, c, d = self.owner_layout('cancel', sectors)
        r = tool(disk.path, 'run', 0, 0, 2048, 1048576 - 2048, 2048, 700000, 'cancel=3')
        self.assertNotEqual(r['result'], '0')
        self.assertEqual(r['reason'], 'cancelled')
        self.assertEqual(disk.entry(0, 0), (2048, 1048576 - 2048))
        self.assertEqual(disk.read(2047), bytes(512))
        self.check_volume(disk, 2048, 1048576 - 2048, c, resized=False)
        print('PASS cancel before the commit keeps the old layout')
        disk.unlink()

    def test_scheduled_request_runs_at_boot(self):
        sectors = 3 << 20
        disk, c, d = self.owner_layout('sched', sectors, c_end=1048576)
        r = tool(disk.path, 'run', 0, 1, 1048576, sectors - 1048576, 1572864, sectors - 1572864)
        self.assertEqual(r['result'], '0', r['_text'])
        r = tool(disk.path, 'schedule', 0, 0, 2048, 1048576 - 2048, 2048, 1572864 - 2048)
        self.assertEqual(r['result'], '0', r['_text'])
        p = tool(disk.path, 'pending')
        self.assertEqual((p['pending_state'], p['pending_new']), ('1', f'2048+{1572864 - 2048}'))
        self.assertEqual(disk.entry(0, 0), (2048, 1048576 - 2048))
        b = tool(disk.path, 'boot')
        self.assertEqual((b['result'], b['state'], b['ran']), ('0', '1', '1'), b['_text'])
        self.check_volume(disk, 2048, 1572864 - 2048, c)
        self.assertEqual(tool(disk.path, 'pending')['pending_state'], '0')
        # A refused request at boot leaves FAILED for Disk Management.
        r = tool(disk.path, 'schedule', 0, 0, 2048, 1572864 - 2048, 2048, 30000)
        self.assertEqual(r['result'], '0')
        b = tool(disk.path, 'boot')
        self.assertNotEqual(b['result'], '0')
        p = tool(disk.path, 'pending')
        self.assertEqual(p['pending_state'], '3')
        self.check_volume(disk, 2048, 1572864 - 2048, c)
        self.assertEqual(tool(disk.path, 'cancel')['result'], '0')
        self.assertEqual(disk.read(2047), bytes(512))
        print('PASS scheduled request: runs at boot before mounting; a refusal is kept as FAILED and can be dismissed')
        disk.unlink()

    def power_cut_matrix(self, name, operation, small=True):
        """Every device-write index of `operation` as a power cut, with the
        write cache lost and kept; after the replay the disk has exactly the
        old or the new layout, both volumes check clean and keep their files."""
        # libparted resizes FAT32 only with clusters of 4 KiB or more, and
        # FAT32 needs 65525 clusters: C: 300 MiB, D: 400 MiB, 4 KiB clusters.
        sectors = 700 << 11
        c_end = 300 << 11
        plan_c = [('/SYSTEM/', 0), ('/SYSTEM/VMM.ELF', 300000), ('/SYSTEM/BOOT.CFG', 100), ('/WINDOWS/', 0)] + \
                 [(f'/WINDOWS/W{i:02d}.DLL', 3000 * i + 1) for i in range(12)]
        plan_d = [('/DATA/', 0)] + [(f'/DATA/D{i:02d}.BIN', 50000 * i + 3) for i in range(10)]
        def fresh():
            disk = Disk(name, sectors)
            disk.set_entry(0, 0, 2048, c_end - 2048, active=True)
            disk.set_entry(0, 1, c_end, sectors - c_end)
            disk.format(2048, c_end - 2048, fat=32, spc=8, reserved=160, label='CIUKIOS')
            disk.format(c_end, sectors - c_end, fat=32, spc=8, reserved=32, label='DATA')
            return disk, fill(disk, 2048, plan_c), fill(disk, c_end, plan_d)
        disk, c, d = fresh()
        steps = operation(sectors, c_end)
        for step in steps[:-1]:
            self.assertEqual(tool(disk.path, 'run', *step)['result'], '0')
        target = steps[-1]
        template = OUT / f'{name}-template.img'
        shutil.copyfile(disk.path, template)
        clean = tool(disk.path, 'run', *target)
        self.assertEqual(clean['result'], '0', clean['_text'])
        total = int(clean['writes'])
        old_entry = (target[2], target[3])
        new_entry = (target[4], target[5])
        slot = target[1]
        other = 1 - slot
        cuts = range(1, total + 1) if small or FAST is False else range(1, total + 1, 3)
        outcomes = {'old': 0, 'new': 0}
        for mode in ('drop', 'keep', 'torn'):
            for cut in cuts:
                shutil.copyfile(template, disk.path)
                r = tool(disk.path, 'run', *target, f'cut={cut}', mode)
                self.assertEqual(r['power_cut'], '1', (cut, mode))
                boot = tool(disk.path, 'boot')
                self.assertEqual(boot['result'], '0', (cut, mode, boot['_text']))
                self.assertEqual(disk.read(2047), bytes(512), (cut, mode))
                entry = disk.entry(0, slot)
                self.assertIn(entry, (old_entry, new_entry), (cut, mode))
                state = 'new' if entry == new_entry else 'old'
                outcomes[state] += 1
                vol = c if slot == 0 else d
                self.check_volume(disk, entry[0], entry[1], vol, resized=state == 'new')
                other_entry = disk.entry(0, other)
                self.check_volume(disk, other_entry[0], other_entry[1], d if slot == 0 else c, resized=False)
                if state == 'old':
                    again = tool(disk.path, 'run', *target)
                    self.assertEqual(again['result'], '0', (cut, mode, again['_text']))
                    self.check_volume(disk, new_entry[0], new_entry[1], vol)
        template.unlink()
        disk.unlink()
        return total, outcomes

    def test_power_cut_moving_d(self):
        total, outcomes = self.power_cut_matrix(
            'cutd', lambda sectors, c_end: [(0, 1, c_end, sectors - c_end, c_end + (32 << 11), sectors - c_end - (32 << 11))])
        self.assertTrue(outcomes['old'] and outcomes['new'], outcomes)
        print(f'PASS power cut after each of {total} writes moving D: (cache lost/kept/torn command): {outcomes}')

    def test_power_cut_extending_c(self):
        def steps(sectors, c_end):
            moved = c_end + (32 << 11)
            return [(0, 1, c_end, sectors - c_end, moved, sectors - moved), (0, 0, 2048, c_end - 2048, 2048, moved - 2048)]
        total, outcomes = self.power_cut_matrix('cutc', steps)
        self.assertTrue(outcomes['old'] and outcomes['new'], outcomes)
        print(f'PASS power cut after each of {total} writes extending C: (cache lost/kept/torn command): {outcomes}')

    def test_power_cut_shrinking_c(self):
        total, outcomes = self.power_cut_matrix(
            'cuts', lambda sectors, c_end: [(0, 0, 2048, c_end - 2048, 2048, (270 << 11) - 2048)])
        self.assertTrue(outcomes['old'] and outcomes['new'], outcomes)
        print(f'PASS power cut after each of {total} writes shrinking C: (cache lost/kept/torn command): {outcomes}')

    def trial_disk(self, name):
        """fx-accextend: the owner's C: (10023 MB at 1 MiB, 4 KiB clusters, ~930 MB in ~5,500 files and
        ~500 folders, deep and fragmented files) on a 64 GiB sparse disk, with the free holes a used
        machine's deleted files leave. Returns (disk, expected rows, holes, census)."""
        import disk_resize as dr
        disk = Disk(name, dr.EXT_DISK_SECTORS)
        disk.set_entry(0, 0, dr.C_START, dr.EXT_C_SECTORS, active=True)
        disk.format(dr.C_START, dr.EXT_C_SECTORS, fat=32, spc=8, reserved=160, label='CIUKIOS')
        volume = disk.mt(dr.C_START)
        # Ballast for the canonical image's own ~2,900 files (in 125 folders, ~370 MiB), planted first.
        ballast = OUT / 'ballast'
        shutil.rmtree(ballast, ignore_errors=True)
        for k in range(2900):
            folder = ballast / ('B%03d' % (k % 125))
            folder.mkdir(parents=True, exist_ok=True)
            size = int((dr._rand('bal-%d' % k, 0, 1000) / 1000) ** 3 * 350000) if k % 97 else 4 << 20
            (folder / ('FILE%04d.DAT' % k)).write_bytes(dr.ext_content('bal%d' % k, size))
        dr._mtools(['mcopy', '-s', '-i', volume, *sorted(ballast.iterdir()), '::/'])
        shutil.rmtree(ballast)
        plan = dr.extend_plan()
        dr.write_extend_sources(OUT, plan)
        dr.plant_extend(volume, OUT, plan, dr.EXT_ROOT)
        expected = dr.extend_expected(plan)
        for tree in ('ext-anchor', 'ext-frag', 'ext-bulk'):
            shutil.rmtree(OUT / tree)
        # A used machine's free space is full of holes: delete a third of the bulk files.
        doomed = [f for f in plan['files'] if f['kind'] == 'bulk' and ('readme' in f['path'] or 'Photo_' in f['path'])]
        for chunk in dr._chunks(['::' + dr.EXT_ROOT + '/' + f['path'] for f in doomed], 300):
            dr._mtools(['mdel', '-i', volume, *chunk])
        gone = {dr.EXT_ROOT + '/' + f['path'] for f in doomed}
        expected = [row for row in expected if row[0] not in gone]
        with disk.path.open('rb') as stream:
            census = dr.fat_census(stream, dr.C_START * 512)
            holes = [r for r in dr.free_runs(stream, dr.C_START * 512) if r[1] < 4000]
        return disk, expected, holes, census

    def test_trial_machine_extend_to_the_end_of_the_disk(self):
        """fx-accextend: the trial machine's C: extended by one resize to the end of a 64 GiB disk, with
        the guest's physical memory (qemu-t23: 126816 free NORMAL pages). Before the longest-runs
        journal placement the 484 holes (below 4000 clusters) left by 950 deleted files made it
        refuse with "not enough free space for the resize journal"."""
        import disk_resize as dr
        disk, expected, holes, census = self.trial_disk('trial')
        with disk.path.open('rb') as stream:
            before = dr.walk_planted(stream, dr.EXT_ROOT, dr.C_START * 512)
        self.assertEqual(dr.compare_planted(before, expected), [])
        self.assertGreater(len(holes), 3 * 46, 'the fixture must leave far more holes than the journal has runs')
        self.assertGreater(dr.fragmented(before), 100)
        self.assertEqual((census['clusters'], census['fat_sectors'], census['cluster_sectors']), (2560865, 20008, 8))
        used_mib = (census['clusters'] - census['free']) * 4096 >> 20
        self.assertTrue(700 <= used_mib <= 1100, used_mib)   # ~920 MiB planted, ~160 MiB deleted again
        guest = dict(ENV, FATRESIZE_NORMAL_PAGES='126816', FATRESIZE_DMA_PAGES='2200')
        r = tool(disk.path, 'run', 0, 0, dr.C_START, dr.EXT_C_SECTORS, dr.C_START, dr.EXT_C_NEW_SECTORS, env=guest)
        self.assertEqual(r['result'], '0', r['_text'])
        self.assertEqual(disk.entry(0, 0), (dr.C_START, dr.EXT_C_NEW_SECTORS))
        self.assertEqual(disk.read(2047), bytes(512))
        b = disk.bpb(dr.C_START)
        self.assertEqual((b['reserved'], b['spc'], b['hidden'], b['total']), (160, 8, dr.C_START, dr.EXT_C_NEW_SECTORS))
        disk.fsck(dr.C_START, dr.EXT_C_NEW_SECTORS)
        with disk.path.open('rb') as stream:
            after = dr.walk_planted(stream, dr.EXT_ROOT, dr.C_START * 512)
            grown = dr.fat_census(stream, dr.C_START * 512)
        self.assertEqual(dr.compare_planted(after, expected), [])
        self.assertEqual(dr.fragmented(after), dr.fragmented(before))   # the resizer moves clusters, it never defragments
        self.assertGreaterEqual(grown['clusters'], 16700000)
        self.assertEqual(grown['clusters'] - grown['free'], census['clusters'] - census['free'])
        self.assertEqual(grown['fsinfo_free'], grown['free'])         # what the next clean mount shows (fx-extendacc)
        self.assertLess(int(r['peak_kib']), 300 * 1024, r['_text'])
        self.assertGreater(int(r['low_free_kib']), 64 * 1024, r['_text'])
        self.assertGreater(int(r['elapsed_ms']), 0)
        print(f"PASS trial machine: C: {census['clusters']} -> {grown['clusters']} clusters (FAT {census['fat_sectors']} -> "
              f"{grown['fat_sectors']} sectors), {len(holes)} holes, journal {r['journal']} sectors in {r['runs']} run(s), "
              f"held {r['deferred']}, peak {int(r['peak_kib']) >> 10} MiB, lowest free {int(r['low_free_kib']) >> 10} MiB, "
              f"{r['elapsed_ms']} ms, {dr.fragmented(after)} fragmented files kept")
        disk.unlink()

    def test_trial_machine_extend_survives_power_cuts(self):
        """fx-accextend: the same extension cut by a power loss early, in the middle, at the commit
        and during the apply of its ~108 MiB journal (cache lost / kept): the next start leaves the old
        layout or completes the new one, fsck clean, every planted file intact."""
        import disk_resize as dr
        disk, expected, holes, census = self.trial_disk('trialcut')
        template = OUT / 'trialcut-template.img'
        shutil.copyfile(disk.path, template)
        guest = dict(ENV, FATRESIZE_NORMAL_PAGES='126816', FATRESIZE_DMA_PAGES='2200')
        target = (0, 0, dr.C_START, dr.EXT_C_SECTORS, dr.C_START, dr.EXT_C_NEW_SECTORS)
        clean = tool(disk.path, 'run', *target, env=guest)
        self.assertEqual(clean['result'], '0', clean['_text'])
        total = int(clean['writes'])
        # The journal is written in 128-sector commands after libparted's own writes, then applied in place:
        # the last ~2 x (journal / 128) writes are the journal and the apply.
        span = 2 * (int(clean['journal']) // 128 + 8)
        cuts = [1, 40, total // 3, total * 2 // 3, total - span, total - span // 2 - 40, total - span // 2 + 40,
                total - span // 4, total - 3]
        cuts = [c for c in cuts if 1 <= c <= total] if not FAST else [1, total // 2, total - span // 2, total - 3]
        outcomes = {'old': 0, 'new': 0}
        for mode in ('drop', 'keep'):
            for cut in cuts:
                shutil.copyfile(template, disk.path)
                r = tool(disk.path, 'run', *target, f'cut={cut}', mode, env=guest)
                self.assertEqual(r['power_cut'], '1', (cut, mode))
                boot = tool(disk.path, 'boot')
                self.assertEqual(boot['result'], '0', (cut, mode, boot['_text']))
                self.assertEqual(disk.read(2047), bytes(512), (cut, mode))
                entry = disk.entry(0, 0)
                self.assertIn(entry, [(dr.C_START, dr.EXT_C_SECTORS), (dr.C_START, dr.EXT_C_NEW_SECTORS)], (cut, mode))
                outcomes['new' if entry[1] == dr.EXT_C_NEW_SECTORS else 'old'] += 1
                disk.fsck(entry[0], entry[1])
                with disk.path.open('rb') as stream:
                    found = dr.walk_planted(stream, dr.EXT_ROOT, dr.C_START * 512)
                self.assertEqual(dr.compare_planted(found, expected), [], (cut, mode))
                if entry[1] != dr.EXT_C_NEW_SECTORS:     # the old layout: the operation can simply be repeated
                    again = tool(disk.path, 'run', *target, env=guest)
                    self.assertEqual(again['result'], '0', (cut, mode, again['_text']))
        self.assertTrue(outcomes['old'] and outcomes['new'], outcomes)
        template.unlink()
        disk.unlink()
        print(f'PASS trial machine extension cut after {len(cuts)} of {total} writes (cache lost/kept): {outcomes}')

    def test_production_stack_owner_layout(self):
        """Disk Management model -> libdisk -> editor lease -> storage_resize
        -> resizer, a restart for C:, then fsck.fat and mtools on the image."""
        binary = build_stack()
        sectors = 64 << 21
        disk, c, d = self.owner_layout('stack', sectors, d_plan=D_PLAN[:8])
        c_list, d_list = disk.listing(2048), disk.listing(1048576)
        result = subprocess.run([str(binary), str(disk.path)], capture_output=True, text=True, timeout=1800,
                                env=dict(ENV, ASAN_OPTIONS='detect_leaks=0'))
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS stack: owner', result.stdout)
        self.assertEqual(disk.entry(0, 0), (2048, 2097152 - 2048))
        self.assertEqual(disk.entry(0, 1), (2097152, sectors - 2097152))
        self.check_volume(disk, 2048, 2097152 - 2048, c)
        self.check_volume(disk, 2097152, sectors - 2097152, d)
        self.assertEqual(disk.bpb(2048)['reserved'], 160)
        for name in ('STACK.BIN', 'AFTER.BIN'):
            self.assertEqual(run('mdir', '-b', '-i', disk.mt(2048), '::/' + name).returncode, 0, name)
        self.assertEqual(run('mdir', '-b', '-i', disk.mt(2097152), '::/AFTER.BIN').returncode, 0)
        binary.unlink()
        disk.unlink()


if __name__ == '__main__':
    unittest.main(argv=[sys.argv[0], *sys.argv[1:]])

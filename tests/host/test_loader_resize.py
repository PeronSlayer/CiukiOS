"""fx-diskresize: the loader completes an interrupted resize before reading C:.
fx-ldrresize: the loader mounts and reads volumes the resizer grew (1 to 60 GiB).

A real committed journal is made by the production resize glue
(tests/host/fs/fatresize_tool.c, power cut right after the commit), then
the production loader's resize_replay (src/boot/ciukldr/resize.inc) runs in
the bounded host executor of test_startup_menu.py on those sectors. Its
writes must equal the kernel replay's (fatresize_boot), the volume must
pass fsck.fat with every file intact, and the relocated MBR copy at 0:07BE
must hold the new entry; a damaged journal or an uncommitted header is left
alone. No firmware, QEMU or hardware.

fx-ldrresize: a 512 MiB FAT32 C: (the canonical geometry) is grown by the
same production resizer to 1, 4, 9.8 (the trial machine's 2048+20527104), 32
and 60 GiB, and the assembled loader runs its real start sequence on each
result: platform_collect over a firmware image whose RSDP sits in the F000h
segment (as on the trial machine) and whose ROM dword at F000:07CA is
0x00200000, then fat_mount (BPB, layout floor, SYSTEM) and every cluster of
SYSTEM/VMM.ELF. Before the fix fat_mount compared the volume size with
[FS:07CA] while FS was still F000h, so every volume above 0x200000 sectors
was refused with L:FAT32 although the BPB and the MBR agree.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/host'))
sys.path.insert(0, str(ROOT / 'tests/host/fs'))
sys.path.insert(0, str(ROOT / 'scripts/test'))
from loader_parser_machine import LoaderParserMachine, SYMBOLS
import test_fatresize as fr
import zlib

NAMES = (*SYMBOLS, 'resize_replay', 'disk_read', 'print', 'cluster', 'disk_op', 'disk_status', 'disk_edd', 'rz_batch',
         'rz_crc_step')


class PowerCut(Exception):
    pass


class Machine(LoaderParserMachine):
    def __init__(self, binary):
        super().__init__(binary, NAMES)

    def setup(self, disk, edd=False, limit=127, cut_after=None, native_crc=False):
        """edd: the BIOS offers INT 13h extensions (AH=42h/43h); limit: the most blocks one packet may carry
        (a larger one fails with CF=1, AH=1 and a zero block count, as a BIOS with a lower limit does);
        cut_after: the power fails after that many sector writes, in the middle of a packet if need be."""
        self.reset()
        self.budget = 40_000_000
        self.disk, self.writes, self.out = dict(disk), [], []
        self.calls, self.refused, self.limit, self.cut_after = [], 0, limit, cut_after
        self.hooks[self.symbols['print']] = self.print_hook
        self.hooks[self.symbols['disk_read']] = self.disk_hook
        if native_crc:      # big journals only: the executor would spend its budget on 8 shifts per byte
            self.hooks[self.symbols['rz_crc_step']] = self.crc_hook
        self.interrupts[0x13] = self.bios13
        self.var('disk_edd', int(edd), 8)

    def crc_hook(self):
        crc, begin, count = self.read('eax'), self.read('ds') * 16 + self.read('si'), self.read('cx')
        for byte in self.mem[begin:begin + count]:
            crc ^= byte
            for _ in range(8):
                crc = (crc >> 1) ^ 0xedb88320 if crc & 1 else crc >> 1
        self.write('eax', crc, 32)
        self.write('si', self.read('si') + count)
        self.write('cx', 0)

    def print_hook(self):
        address = 0x20000 + self.read('si')
        end = self.mem.index(0, address)
        self.out.append(self.mem[address:end].decode('ascii'))
        self.write('si', end + 1 - 0x20000)

    def put(self, lba, data):
        if self.cut_after is not None and len(self.writes) >= self.cut_after:
            raise PowerCut(lba)
        self.writes.append((lba, bytes(data)))
        self.disk[lba] = bytes(data)

    def disk_hook(self):
        """The one-sector path: the loader's disk_read (also used for writes with disk_op = 1)."""
        lba = self.read('eax')
        address = self.regs['es'] * 16 + self.read('bx')
        if self.var('disk_op', bits=8):
            self.put(lba, self.mem[address:address + 512])
        else:
            self.calls.append(('disk_read', lba, 1))
            self.mem[address:address + 512] = self.disk.get(lba, bytes(512))

    def bios13(self):
        ah = self.read('ah')
        if ah == 0:
            self.carry = False
            return
        assert ah in (0x42, 0x43), f'INT 13h AH={ah:02x}'
        assert self.read('dl') == 0, 'the packet must name the boot drive'
        dap = self.read('ds') * 16 + self.read('si')
        size, _, count, offset, segment, lba = struct.unpack_from('<BBHHHQ', self.mem, dap)
        assert size == 16 and count, (size, count)
        self.calls.append(('write' if ah == 0x43 else 'read', lba, count))
        if ah == 0x43:
            assert self.read('al') == 0, 'extended write without verify'
        if count > self.limit:
            self.refused += 1
            struct.pack_into('<H', self.mem, dap + 2, 0)
            self.write('ah', 1)
            self.carry = True
            return
        address = segment * 16 + offset
        assert 0x20000 <= address and address + count * 512 <= 0x30000, 'inside the loader segment'
        assert address >> 16 == (address + count * 512 - 1) >> 16, 'a packet must not cross a 64 KiB boundary'
        for i in range(count):
            if ah == 0x42:
                self.mem[address + 512 * i:address + 512 * i + 512] = self.disk.get(lba + i, bytes(512))
            else:
                self.put(lba + i, self.mem[address + 512 * i:address + 512 * i + 512])
        self.write('ah', 0)
        self.carry = False


def header_runs(sector):
    count = struct.unpack_from('<I', sector, 112)[0]
    return [struct.unpack_from('<II', sector, 120 + 8 * i) for i in range(count)]


@unittest.skipUnless(shutil.which('nasm') and shutil.which('ndisasm') and shutil.which('mkfs.fat'),
                     'requires NASM and dosfstools')
class LoaderResizeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        fr.build()
        base = ROOT / 'build/host'
        cls.folder = tempfile.TemporaryDirectory(prefix='loader-resize-', dir=base)
        source = Path(cls.folder.name) / 'resize.asm'
        binary = source.with_suffix('.bin')
        source.write_text('%include "src/boot/ciukldr.asm"\nsection .resize_symbols align=1\ndw '
                          + ','.join(NAMES) + '\n')
        subprocess.run(['nasm', '-f', 'bin', "-dCIUKI_VERSION='9.9 test'", str(source), '-o', str(binary)],
                       cwd=ROOT, check=True)
        cls.m = Machine(binary)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def committed_disk(self):
        """A FAT16 C: (MBR slot 0) grown 64 -> 72 MiB, cut right after its commit."""
        disk = fr.Disk('loader', 160 << 11)
        old, new = 64 << 11, 72 << 11
        disk.set_entry(0, 0, 2048, old, kind=0x0e, active=True)
        disk.format(2048, old, fat=16, spc=4, label='CIUKIOS')
        hashes = fr.fill(disk, 2048, [('/SYSTEM/', 0), ('/SYSTEM/VMM.ELF', 200000)] +
                         [(f'/F{i:02d}.TXT', 900 * i + 7) for i in range(20)])
        template = fr.OUT / 'loader-template.img'
        shutil.copyfile(disk.path, template)
        total = int(fr.tool(disk.path, 'run', 0, 0, 2048, old, 2048, new)['writes'])
        for cut in range(1, total + 1):
            shutil.copyfile(template, disk.path)
            fr.tool(disk.path, 'run', 0, 0, 2048, old, 2048, new, f'cut={cut}', 'keep')
            header = disk.read(2047)
            if header[:4] == b'CRSZ' and struct.unpack_from('<I', header, 8)[0] == 2:
                template.unlink()
                return disk, hashes, old, new
        raise AssertionError('no committed state found')

    def loader_view(self, disk):
        header = disk.read(2047)
        sectors = {2047: header, 0: disk.read(0)}
        for lba, count in header_runs(header):
            for i in range(count):
                sectors[lba + i] = disk.read(lba + i)
        return sectors

    def test_loader_replays_a_committed_journal_like_the_kernel(self):
        disk, hashes, old, new = self.committed_disk()
        self.assertEqual(disk.entry(0, 0), (2048, old))
        kernel = fr.OUT / 'loader-kernel.img'
        shutil.copyfile(disk.path, kernel)
        m = self.m
        m.setup(self.loader_view(disk))
        m.mem[0x7be:0x7ce] = disk.read(0)[446:462]
        self.assertTrue(m.run('resize_replay'))
        self.assertIn('Completing an interrupted disk resize', ''.join(m.out))
        first = len(m.writes)
        for lba, data in m.writes:
            disk.write(lba, data)
        self.assertEqual(disk.read(2047), bytes(512))
        self.assertEqual(disk.entry(0, 0), (2048, new))
        self.assertEqual(bytes(m.mem[0x7be:0x7ce]), disk.read(0)[446:462])
        self.assertEqual(struct.unpack_from('<I', bytes(m.mem[0x7c6:0x7ce]), 4)[0], new)
        disk.fsck(2048, new)
        self.assertEqual(disk.hashes(2048, list(hashes)), hashes)
        # The kernel's replay of the same journal writes the same sectors.
        boot = fr.run(fr.TOOL, kernel, 'boot')
        self.assertEqual(boot.returncode, 0, boot.stdout)
        self.assertIn('replayed=1', boot.stdout)
        with kernel.open('rb') as k:
            for lba, data in m.writes:
                k.seek(lba * 512)
                self.assertEqual(k.read(512), data, lba)
        # A second start finds nothing to do.
        m.setup(self.loader_view(disk))
        self.assertTrue(m.run('resize_replay'))
        self.assertEqual(m.writes, [])
        print(f'PASS loader replay: {first} sector writes identical to the kernel replay, fsck clean, '
              f'nothing left for the second start')
        kernel.unlink()
        disk.unlink()

    def spread_journal(self, disk):
        """The committed journal of committed_disk() cut into three out-of-order runs in the unpartitioned tail."""
        header = bytearray(disk.read(2047))
        runs = header_runs(header)
        self.assertEqual(len(runs), 1)
        lba, count = runs[0]
        self.assertGreaterEqual(count, 6)
        journal = [disk.read(lba + i) for i in range(count)]
        sizes = [count // 3, count // 3 + 1, count - 2 * (count // 3) - 1]
        bases = [(120 << 11) + 5, (100 << 11) + 3, (140 << 11) + 11]     # out of order, in the unpartitioned tail
        at, spread = 0, []
        for size, base in zip(sizes, bases):
            for i in range(size):
                disk.write(base + i, journal[at + i])
            spread.append((base, size))
            at += size
        for i in range(count):
            disk.write(lba + i, bytes(512))                                  # the loader must not read the old place
        struct.pack_into('<I', header, 112, len(spread))
        header[120:120 + 8 * 46] = bytes(8 * 46)
        for i, (base, size) in enumerate(spread):
            struct.pack_into('<II', header, 120 + 8 * i, base, size)
        struct.pack_into('<I', header, 12, 0)
        struct.pack_into('<I', header, 12, zlib.crc32(bytes(header)) & 0xffffffff)
        disk.write(2047, bytes(header))
        return spread

    def replay(self, disk, **mode):
        """The production resize_replay over the disk, then its writes applied to the file. Returns the machine."""
        m = self.m
        m.setup(self.loader_view(disk), **mode)
        m.mem[0x7be:0x7ce] = disk.read(0)[446:462]
        self.assertTrue(m.run('resize_replay'))
        self.assertIn('Completing an interrupted disk resize', ''.join(m.out))
        for written, data in m.writes:
            disk.write(written, data)
        return m

    def kernel_replay_matches(self, disk_before, m, name):
        """The kernel's replay (fatresize_boot) of the same journal writes the same sectors."""
        kernel = fr.OUT / name
        shutil.copyfile(disk_before, kernel)
        boot = fr.run(fr.TOOL, kernel, 'boot')
        self.assertEqual(boot.returncode, 0, boot.stdout)
        self.assertIn('replayed=1', boot.stdout)
        with kernel.open('rb') as k:
            for written, data in m.writes:
                k.seek(written * 512)
                self.assertEqual(k.read(512), data, written)
        kernel.unlink()

    def test_loader_replays_a_journal_spread_over_several_runs(self):
        """fx-accextend: the journal of a volume with many holes is placed in several runs (the longest
        free runs, fs/fatresize.c journal_place); the loader's run walk and the kernel's replay agree,
        with one-sector reads (no EDD) and with multi-sector extended packets."""
        for edd in (False, True):
            disk, hashes, old, new = self.committed_disk()
            spread = self.spread_journal(disk)
            before = fr.OUT / 'loader-before-runs.img'
            shutil.copyfile(disk.path, before)
            m = self.replay(disk, edd=edd)
            self.assertEqual(disk.read(2047), bytes(512))
            self.assertEqual(disk.entry(0, 0), (2048, new))
            disk.fsck(2048, new)
            self.assertEqual(disk.hashes(2048, list(hashes)), hashes)
            self.kernel_replay_matches(before, m, 'loader-kernel-runs.img')
            if edd:
                inside = [(lba, n) for (kind, lba, n) in m.calls if kind == 'read' and n > 1]
                self.assertTrue(inside)
                for lba, n in inside:    # no packet reaches over the end of a journal run
                    self.assertTrue(any(b <= lba and lba + n <= b + size for b, size in spread), (lba, n))
            print(f'PASS loader replay over {len(spread)} out-of-order journal runs (edd={edd}): {len(m.writes)} sector '
                  f'writes identical to the kernel replay, fsck clean, {len(m.calls)} reads+packets')
            before.unlink()
            disk.unlink()

    def test_loader_replay_chunks_under_every_bios_packet_limit(self):
        """fx-accextend: the replay carries up to 62 sectors per INT 13h packet (Phoenix EDD: at most 7Fh). A BIOS
        with a lower limit refuses the packet, the loader halves the chunk and goes on; one that takes only one
        sector at a time ends on the former single-sector path. Every case ends on the same disk."""
        disk, hashes, old, new = self.committed_disk()
        spread = self.spread_journal(disk)
        template = fr.OUT / 'loader-limit.img'
        shutil.copyfile(disk.path, template)
        result = None
        for limit in (127, 62, 31, 16, 5, 2, 1):
            shutil.copyfile(template, disk.path)
            m = self.replay(disk, edd=True, limit=limit)
            self.assertEqual(disk.read(2047), bytes(512), limit)
            self.assertEqual(disk.entry(0, 0), (2048, new), limit)
            self.assertEqual(disk.hashes(2048, list(hashes)), hashes, limit)
            image = disk.digest()
            self.assertEqual(image, result or image, limit)     # the same final disk whatever the BIOS limit is
            result = image
            biggest = max(n for _, _, n in m.calls)
            self.assertLessEqual(biggest, 62)
            self.assertLessEqual(m.refused, 5, limit)             # 62 -> 31 -> 15 -> 7 -> 3 -> 1: five refusals at the very worst
            if limit >= 62:
                self.assertEqual((m.refused, biggest > 1), (0, True), limit)
        disk.fsck(2048, new)
        template.unlink()
        disk.unlink()
        print('PASS loader replay under BIOS packet limits 127, 62, 31, 16, 5, 2 and 1: identical final disk, '
              'at most five refused packets')

    def test_loader_replay_cut_by_a_power_loss_completes_next_start(self):
        """fx-accextend (old-or-new): the replay is cut after k sector writes, in the middle of a packet too; the
        header is still committed and the next start's replay finishes the same layout."""
        disk, hashes, old, new = self.committed_disk()
        self.spread_journal(disk)
        template = fr.OUT / 'loader-cut.img'
        shutil.copyfile(disk.path, template)
        reference = self.replay(disk, edd=True)
        total, final = len(reference.writes), disk.digest()
        self.assertGreater(total, 20)
        cuts = sorted({1, 2, 3, total // 4, total // 2, total - 3, total - 2, total - 1})
        for k in cuts:
            shutil.copyfile(template, disk.path)
            m = self.m
            m.setup(self.loader_view(disk), edd=True, cut_after=k)
            m.mem[0x7be:0x7ce] = disk.read(0)[446:462]
            with self.assertRaises(PowerCut):
                m.run('resize_replay')
            for written, data in m.writes:
                disk.write(written, data)
            self.assertEqual(len(m.writes), k)
            header = disk.read(2047)
            self.assertEqual(struct.unpack_from('<I', header, 8)[0], 2, 'the header stays committed until every chunk is in')
            self.replay(disk, edd=True)           # the next start
            self.assertEqual(disk.digest(), final, k)
        disk.fsck(2048, new)
        self.assertEqual(disk.hashes(2048, list(hashes)), hashes)
        template.unlink()
        disk.unlink()
        print(f'PASS loader replay cut after {cuts} of {total} sector writes: the next start completes the same disk')

    @staticmethod
    def synthetic_journal(data_sectors, per_record=4096):
        """A committed journal of random data in one run, copied to LBA 1000000+: (disk, target data)."""
        import random
        rnd = random.Random(data_sectors)
        data = [rnd.randbytes(512) for _ in range(data_sectors)]
        records = -(-data_sectors // per_record)
        table = bytearray(512 * -(-records // 32))
        for i in range(records):
            at = i * per_record
            struct.pack_into('<III', table, 16 * i, 1000000 + at, min(per_record, data_sectors - at), len(table) // 512 + at)
        journal = bytes(table) + b''.join(data)
        sectors = len(journal) // 512
        disk = {100000 + i: journal[512 * i:512 * i + 512] for i in range(sectors)}
        header = bytearray(512)
        struct.pack_into('<IIII', header, 0, 0x5a535243, 1, 2, 0)
        header[48:64] = bytes([0x80, 0xfe, 0xff, 0xff, 0x0c, 0xfe, 0xff, 0xff]) + struct.pack('<II', 2048, 1 << 20)
        struct.pack_into('<I', header, 96, records)
        struct.pack_into('<II', header, 104, sectors, zlib.crc32(journal))
        struct.pack_into('<I', header, 112, 1)
        struct.pack_into('<II', header, 120, 100000, sectors)
        struct.pack_into('<I', header, 12, zlib.crc32(bytes(header)) & 0xffffffff)
        disk[2047] = bytes(header)
        return disk, data, sectors

    def test_loader_replay_int13_operations_with_and_without_extensions(self):
        """fx-accextend, host model of the replay cost: a 3,000-sector journal is read for its CRC, read again
        and written to the targets. One-sector INT 13h calls: 3 per journal sector; extended packets of up to 62
        sectors: about 3/62. The copied data and the cleared header are identical either way."""
        disk, data, journal = self.synthetic_journal(3000)
        figures = {}
        for edd in (False, True):
            m = self.m
            m.setup(disk, edd=edd, native_crc=True)
            m.budget = 100_000_000
            m.mem[0x7be:0x7ce] = bytes(16)
            self.assertTrue(m.run('resize_replay'))
            packets = [c for c in m.calls if c[0] in ('read', 'write')]
            singles = [c for c in m.calls if c[0] == 'disk_read']
            written = sum(c[2] for c in packets if c[0] == 'write')
            operations = len(singles) + len(packets) + len(m.writes) - written
            self.assertEqual([m.disk[1000000 + i] for i in range(3000)], data)
            self.assertEqual(m.disk[2047], bytes(512))
            figures[edd] = (operations, m.executed)
        self.assertGreaterEqual(figures[False][0], 3 * journal)
        self.assertLessEqual(figures[True][0], 3 * journal // 50)
        print(f'PASS loader replay INT 13h operations for {journal} journal sectors: {figures[False][0]} one-sector '
              f'calls vs {figures[True][0]} with EDD packets ({figures[False][1]} vs {figures[True][1]} instructions)')

    def test_damaged_or_uncommitted_journal_is_left_alone(self):
        disk, hashes, old, new = self.committed_disk()
        view = self.loader_view(disk)
        header = view[2047]
        lba, count = header_runs(header)[0]
        damaged = dict(view)
        damaged[lba + count - 1] = bytes(b ^ 0x55 for b in view[lba + count - 1])
        for edd in (False, True):      # the CRC pass reads the journal one sector or one packet at a time
            self.m.setup(damaged, edd=edd)
            self.assertTrue(self.m.run('resize_replay'))
            self.assertEqual(self.m.writes, [])
            self.assertEqual(self.m.out, [])
        scheduled = bytearray(header)
        struct.pack_into('<I', scheduled, 8, 1)
        self.m.setup({**view, 2047: bytes(scheduled)})
        self.assertTrue(self.m.run('resize_replay'))
        self.assertEqual(self.m.writes, [])
        torn = bytearray(header)
        torn[300] ^= 1
        self.m.setup({**view, 2047: bytes(torn)})
        self.assertTrue(self.m.run('resize_replay'))
        self.assertEqual(self.m.writes, [])
        print('PASS loader replay refuses a damaged journal, a damaged header and a scheduled request')
        disk.unlink()



# fx-ldrresize. Firmware fixture: EBDA segment 9F00h (empty), an ACPI 1.0
# RSDP at F73B0h (the trial machine's address), and a ROM dword at F07CAh
# that a 1 GiB C: passes and a 4 GiB one does not.
ROM_DWORD = 0x00200000
RSDP = 0xF73B0
MOUNT_NAMES = (*SYMBOLS, 'fat_mount', 'disk_raw', 'progress_require', 'cv_crc', 'layout_floor_check',
               'resize_replay', 'platform_collect', 'partition_field', 'cluster_validate',
               'file_seek', 'file_getc', 'kernel_name', 'fat_type', 'volume_sectors', 'cluster_count',
               'print', 'fat_error', 'cv_init')    # cv_init: NDISASM seed after the file_* data
KIB = 2                                  # sectors
GIB = 1 << 21                            # sectors
BASE = 1046528                           # the canonical C: (scripts: PART_LBA 2048, 512 MiB image)
TARGETS = (('1GiB', 2095104), ('4GiB', 4 * GIB - 2048), ('9.8GiB', 20527104),
           ('32GiB', 32 * GIB - 2048), ('60GiB', 60 * GIB - 2048),
           ('64GiB', 64 * GIB - 2048))      # fx-accextend: the whole 64 GiB disk acc-disk-extend-big extends C: to
KERNEL = 65539                           # 17 clusters of 4 KiB, the last one partial
PLAN = ([('/SYSTEM/', 0), ('/FILLER.BIN', 24 << 20), ('/SYSTEM/VMM.ELF', KERNEL), ('/SYSTEM/BOOT.CFG', 46)] +
        [(f'/SYSTEM/F{i:03d}.DAT', 700 + 13 * i) for i in range(140)])   # SYSTEM spans two clusters


class MountMachine(LoaderParserMachine):
    """The assembled loader over a whole-disk image file and a 1 MiB firmware view."""

    def __init__(self, binary):
        super().__init__(binary, MOUNT_NAMES)

    def boot(self, image, start, edd=True, heads=255):
        self.reset()
        self.edd, self.heads = edd, heads
        self.budget = 60_000_000
        self.mem.extend(bytes(0x100000 - len(self.mem)))
        self.mem[0x40e:0x410] = struct.pack('<H', 0x9f00)
        rsdp = bytearray(b'RSD PTR \0IBM   \0' + struct.pack('<I', 0x1ff0000))
        rsdp[8] = -sum(rsdp) & 0xff
        self.mem[RSDP:RSDP + 20] = rsdp
        self.mem[0xF07CA:0xF07CE] = struct.pack('<I', ROM_DWORD)
        self.image = image
        with image.open('rb') as f:
            self.mem[0x600:0x800] = f.read(512)       # the MBR relocates itself to 0:0600
        self.var('partition_field', start, 32)
        self.hooks[self.symbols['progress_require']] = lambda: None
        self.hooks[self.symbols['print']] = lambda: None

        def crc():
            begin, count = self.read('ds') * 16 + self.read('si'), self.read('cx')
            self.write('eax', zlib.crc32(self.mem[begin:begin + count]), 32)
        self.hooks[self.symbols['cv_crc']] = crc
        self.reads = []

        def sector(lba):
            self.reads.append(lba)
            with self.image.open('rb') as f:
                f.seek(lba * 512)
                data = f.read(512)
            assert len(data) == 512, lba
            return data

        # The production disk_raw runs; INT 13h answers as a BIOS does: EDD 3.0
        # (AH=41h/42h, IBM/Phoenix EDD) or, with edd=False, CHS only (AH=08h
        # geometry, AH=02h reads) with 1024 cylinders x heads x 63 sectors.
        def bios13():
            ah = self.read('ah')
            if ah == 0x41:
                self.carry = not self.edd
                if self.edd:
                    self.write('bx', 0xaa55); self.write('cx', 1)
            elif ah == 0x42 and self.edd:
                dap = self.read('ds') * 16 + self.read('si')
                count, offset, segment, lba = struct.unpack_from('<HHHQ', self.mem, dap + 2)
                assert count == 1
                self.mem[segment * 16 + offset:segment * 16 + offset + 512] = sector(lba)
                self.write('ah', 0); self.carry = False
            elif ah == 0x08:
                self.write('ch', 1023 & 0xff); self.write('cl', ((1023 >> 2) & 0xc0) | 63)
                self.write('dh', self.heads - 1); self.write('dl', 1); self.carry = False
            elif ah == 0x02 and not self.edd:
                ch, cl, dh = self.read('ch'), self.read('cl'), self.read('dh')
                lba = ((ch | (cl & 0xc0) << 2) * self.heads + dh) * 63 + (cl & 63) - 1
                address = self.read('es') * 16 + self.read('bx')
                self.mem[address:address + 512] = sector(lba)
                self.write('ah', 0); self.carry = False
            elif ah == 0x48:
                # Drive parameters for the kernel only (platform_collect); the
                # mount never reads them. The executor has no REP STOSB, so the
                # CHS-only BIOS also answers CF=0 here and leaves them as they are.
                self.carry = False
            else:
                raise AssertionError(f'INT 13h AH={ah:02x}: the mount path neither writes nor resets')
        self.interrupts[0x13] = bios13
        self.interrupts[0x1a] = lambda: setattr(self, 'carry', True)   # no PCI BIOS
        self.interrupts[0x15] = lambda: setattr(self, 'carry', True)   # no APM


@unittest.skipUnless(all(shutil.which(t) for t in ('nasm', 'ndisasm', 'mkfs.fat', 'mcopy', 'mmd', 'mtype', 'clang')),
                     'requires NASM, dosfstools, mtools and clang')
class ResizedVolumeMountTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        fr.build()
        cls.folder = tempfile.TemporaryDirectory(prefix='loader-mount-', dir=ROOT / 'build/host')
        source = Path(cls.folder.name) / 'mount.asm'
        binary = source.with_suffix('.bin')
        source.write_text('%include "src/boot/ciukldr.asm"\npartition_field equ B(partition_lba)\n'
                          'section .mount_symbols align=1\ndw ' + ','.join(MOUNT_NAMES) + '\n')
        subprocess.run(['nasm', '-f', 'bin', "-dCIUKI_VERSION='9.9 test'", str(source), '-o', str(binary)],
                       cwd=ROOT, check=True)
        cls.m = MountMachine(binary)
        disk = fr.Disk('ldrmount-base', 2048 + BASE)
        disk.set_entry(0, 0, 2048, BASE, kind=0x0c, active=True)
        disk.format(2048, BASE, fat=32, spc=8)
        cls.hashes = fr.fill(disk, 2048, PLAN)
        cls.base = disk

    @classmethod
    def tearDownClass(cls):
        cls.base.unlink()
        cls.folder.cleanup()

    def grown(self, name, sectors):
        disk = fr.Disk('ldrmount-' + name, 2048 + sectors)
        with self.base.path.open('rb') as src, disk.path.open('r+b') as dst:
            fd = src.fileno()
            pos, end = 0, os.fstat(fd).st_size
            while pos < end:                              # sparse copy of the data extents
                try:
                    data = os.lseek(fd, pos, os.SEEK_DATA)
                except OSError:
                    break
                hole = os.lseek(fd, data, os.SEEK_HOLE)
                dst.seek(data)
                dst.write(os.pread(fd, hole - data, data))
                pos = hole
        out = fr.tool(disk.path, 'run', 0, 0, 2048, BASE, 2048, sectors)
        self.assertEqual(out['result'], '0', out['_text'])
        self.assertEqual(disk.entry(0, 0), (2048, sectors))
        self.assertEqual(disk.bpb(2048)['total'], sectors)
        return disk

    def mount(self, disk, fs=None, edd=True, heads=255):
        """The loader's order: platform_collect (the RSDP scan ends in F000h),
        then fat_mount, optionally with FS forced; True when no fatal ran."""
        m = self.m
        m.boot(disk.path, 2048, edd, heads)
        self.assertTrue(m.run('platform_collect'))
        self.fs_after_collect = m.read('fs')
        if fs is not None:
            m.write('fs', fs)
        result=m.run('fat_mount')
        if result:
            with disk.path.open('rb') as f:
                mbr=f.read(512);f.seek(2048*512);vbr=f.read(512)
            handoff=m.info+0x20000
            self.assertEqual(struct.unpack_from('<4I',m.mem,handoff+0x1954),
                             (0x44494243,struct.unpack_from('<I',mbr,440)[0],
                              struct.unpack_from('<I',vbr,67)[0],struct.unpack_from('<I',mbr,458)[0]))
        return result

    def read_kernel(self):
        m = self.m
        expected = fr.content('/SYSTEM/VMM.ELF', KERNEL)
        m.write('eax', m.var('system_cluster', bits=32), 32)
        m.write('si', m.symbols['kernel_name'])
        self.assertTrue(m.run('directory_find'))
        self.assertFalse(m.carry)
        self.assertEqual(m.var('found_size', bits=32), KERNEL)
        self.assertTrue(m.run('file_open'))
        for offset in [*range(0, KERNEL, 4096), 4095, 32768, KERNEL - 1]:
            m.write('eax', offset, 32)
            self.assertTrue(m.run('file_seek'), offset)
            self.assertTrue(m.run('file_getc'), offset)
            self.assertFalse(m.carry)
            self.assertEqual(m.read('al'), expected[offset], offset)
        m.write('eax', KERNEL, 32)
        self.assertTrue(m.run('file_seek'))
        self.assertTrue(m.run('file_getc'))
        self.assertTrue(m.carry)

    def test_the_rom_dword_is_a_real_refusal_threshold(self):
        """The fixture reproduces the trial machine: the old [FS:07CA] check
        would have accepted the 1 GiB volume and refused the larger ones."""
        self.assertLess(TARGETS[0][1], ROM_DWORD)
        self.assertTrue(all(sectors > ROM_DWORD for _, sectors in TARGETS[1:]))
        with self.base.path.open('rb') as f:
            f.seek(0x1ca)
            self.assertEqual(struct.unpack('<I', f.read(4))[0], BASE)

    def test_the_loader_mounts_and_reads_resized_volumes(self):
        for name, sectors in TARGETS:
            with self.subTest(size=name):
                disk = self.grown(name, sectors)
                try:
                    for edd, heads in ((True, 255), (False, 255), (False, 16)):
                        bios = 'EDD' if edd else f'CHS 1024x{heads}x63'
                        self.assertTrue(self.mount(disk, edd=edd, heads=heads), f'L:FAT32 on the {name} volume, {bios}')
                        self.assertEqual(self.fs_after_collect, 0, 'platform_collect must preserve FS')
                        # fat_mount itself never depends on FS (firmware left it on the ROM).
                        self.assertTrue(self.mount(disk, fs=0xF000, edd=edd, heads=heads),
                                        f'L:FAT32 on the {name} volume, FS=F000h, {bios}')
                        m = self.m
                        self.assertEqual(m.var('fat_type', bits=8), 32)
                        self.assertEqual(m.var('volume_sectors', bits=32), sectors)
                        self.assertGreater(m.var('cluster_count', bits=32), 65524)
                        self.read_kernel()
                    print(f'PASS loader on a C: grown 512 MiB -> {name} ({sectors} sectors): mounted with FS=F000h '
                          f'through EDD and CHS-only BIOS reads, SYSTEM/VMM.ELF read, highest LBA read {max(m.reads)}')
                finally:
                    disk.unlink()

    def test_the_partition_length_still_bounds_the_volume(self):
        """The check itself stays: a BPB larger than its MBR entry is refused."""
        disk = self.grown('bound', TARGETS[1][1])
        try:
            self.assertTrue(self.mount(disk))
            sector = bytearray(disk.read(0))
            struct.pack_into('<I', sector, 0x1ca, TARGETS[1][1] - 8)
            disk.write(0, bytes(sector))
            self.assertFalse(self.mount(disk))
            self.assertFalse(self.mount(disk, fs=0xF000))
            self.assertFalse(self.mount(disk, fs=0))
        finally:
            disk.unlink()


if __name__ == '__main__':
    unittest.main()

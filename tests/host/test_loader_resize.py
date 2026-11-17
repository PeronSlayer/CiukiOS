"""fx-diskresize: the loader completes an interrupted resize before reading C:.

A real committed journal is made by the production resize glue
(tests/host/fs/fatresize_tool.c, power cut right after the commit), then
the production loader's resize_replay (src/boot/ciukldr/resize.inc) runs in
the bounded host executor of test_startup_menu.py on those sectors. Its
writes must equal the kernel replay's (fatresize_boot), the volume must
pass fsck.fat with every file intact, and the relocated MBR copy at 0:07BE
must hold the new entry; a damaged journal or an uncommitted header is left
alone. No firmware, QEMU or hardware.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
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

NAMES = (*SYMBOLS, 'resize_replay', 'disk_read', 'print', 'cluster', 'disk_op', 'disk_status')


class Machine(LoaderParserMachine):
    def __init__(self, binary):
        super().__init__(binary, NAMES)

    def setup(self, disk):
        self.reset()
        self.budget = 40_000_000
        self.disk, self.writes, self.out = dict(disk), [], []
        self.hooks[self.symbols['print']] = self.print_hook
        self.hooks[self.symbols['disk_read']] = self.disk_hook

    def print_hook(self):
        address = 0x20000 + self.read('si')
        end = self.mem.index(0, address)
        self.out.append(self.mem[address:end].decode('ascii'))
        self.write('si', end + 1 - 0x20000)

    def disk_hook(self):
        lba = self.read('eax')
        address = self.regs['es'] * 16 + self.read('bx')
        if self.var('disk_op', bits=8):
            self.writes.append((lba, bytes(self.mem[address:address + 512])))
            self.disk[lba] = bytes(self.mem[address:address + 512])
        else:
            self.mem[address:address + 512] = self.disk.get(lba, bytes(512))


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

    def test_damaged_or_uncommitted_journal_is_left_alone(self):
        disk, hashes, old, new = self.committed_disk()
        view = self.loader_view(disk)
        header = view[2047]
        lba, count = header_runs(header)[0]
        damaged = dict(view)
        damaged[lba + count - 1] = bytes(b ^ 0x55 for b in view[lba + count - 1])
        self.m.setup(damaged)
        self.assertTrue(self.m.run('resize_replay'))
        self.assertEqual(self.m.writes, [])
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


if __name__ == '__main__':
    unittest.main()

"""fx-dosc: the C: of a desktop DOS Box is read back from the user's profile.

A desktop DOS Box (a window without a Games title) keeps its C: in a sector
journal, namespace 0 of src/kernel/vm/dos_save.c, at
C:\\Windows\\Profiles\\<root>\\Settings\\DOS\\G0K2<UNIFIED.SHA>.COW. These
tests write that journal with the production C code (tests/host/dos/
journal_writer.c), place it with mtools in a throwaway FAT32 system volume
beside a cut, partitioned FAT16 UNIFIED.IMG, and read the installed tree back
through scripts/test/dos_games.py desktop_c() and win32_inventory.FatVolume,
as the calibration tool does on a run overlay. No guest, QEMU or image build.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import dos_games as games  # noqa: E402
from win32_inventory import FatVolume  # noqa: E402

PART_LBA = 63
ENV = dict(os.environ, MTOOLS_SKIP_CHECK='1')
PROFILE = '/Windows/Profiles/u000003e8/Settings/DOS'


def tool(*args):
    subprocess.run([str(a) for a in args], check=True, env=ENV, capture_output=True)


def mkdirs(image, *paths):
    for path in paths:
        tool('mmd', '-i', image, '::' + path)


@unittest.skipUnless(all(shutil.which(t) for t in ('clang', 'mkfs.fat', 'mcopy', 'mmd')), 'clang and dosfstools/mtools required')
class DesktopC(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='fx-dosc-', dir=parent)
        d = cls.dir = Path(cls.temp.name)
        cls.writer = d / 'journal_writer'
        subprocess.run(['clang', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-std=c17', '-Wall', '-Wextra', '-Werror',
                        '-O1', '-g', '-fsanitize=address,undefined', '-pthread',
                        '-I', ROOT / 'src/kernel/include', '-I', ROOT / 'src/kernel/fs',
                        ROOT / 'src/kernel/fs/fs_port.c', ROOT / 'src/kernel/lib/sha256.c',
                        ROOT / 'src/kernel/vm/dos_save.c', ROOT / 'tests/host/dos/journal_writer.c',
                        '-o', cls.writer], check=True, env=dict(os.environ, TMPDIR=str(d)))
        # The private disk: MBR, one 0Eh FAT16 partition at LBA 63 (the
        # unified layout), a staged batch file, then cut after its last used
        # sector as UNIFIED.IMG is (zeros follow).
        part = d / 'part.img'
        tool('mkfs.fat', '-F', '16', '-s', '4', '-C', part, 16384)
        full = d / 'full.img'
        mbr = bytearray(512)
        sectors = part.stat().st_size // 512
        mbr[446:462] = bytes([0x80, 1, 1, 0, 0x0e, 0xfe, 0xff, 0xff]) + struct.pack('<II', PART_LBA, sectors)
        mbr[510:512] = b'\x55\xaa'
        full.write_bytes(bytes(mbr) + bytes((PART_LBA - 1) * 512) + part.read_bytes())
        nested = '%s@@%d' % (full, PART_LBA * 512)
        mkdirs(nested, '/GAME', '/GAME/TEST')
        (d / 'G20RUN.BAT').write_bytes(b'@ECHO OFF\r\nGAME.EXE\r\n')
        tool('mcopy', '-i', nested, d / 'G20RUN.BAT', '::/GAME/TEST/G20RUN.BAT')
        data = full.read_bytes()
        last = len(data) // 512
        while last and not any(data[(last - 1) * 512:last * 512]):
            last -= 1
        cls.base = d / 'UNIFIED.IMG'
        cls.base.write_bytes(data[:last * 512])
        cls.sha = hashlib.sha256(cls.base.read_bytes()).hexdigest()
        # What the guest leaves after an installation: a new directory, a
        # 384 KiB program (more sectors than fit after the cut) and a config.
        cls.after = d / 'after.img'
        shutil.copy(full, cls.after)
        nested = '%s@@%d' % (cls.after, PART_LBA * 512)
        mkdirs(nested, '/GAME/TEST/DATA')
        cls.program = bytes((i * 131 + i // 4096) & 255 for i in range(384 * 1024))
        (d / 'GAME.EXE').write_bytes(cls.program)
        (d / 'SOUND.CFG').write_bytes(b'BLASTER=A220 I7 D1 H5 T6\r\n')
        tool('mcopy', '-i', nested, d / 'GAME.EXE', '::/GAME/TEST/GAME.EXE')
        tool('mcopy', '-i', nested, d / 'SOUND.CFG', '::/GAME/TEST/DATA/SOUND.CFG')
        cls.journal = d / 'journal.cow'
        cls.tail = d / 'tail.cow'
        for out, tail in ((cls.journal, ()), (cls.tail, (PART_LBA + 1,))):
            subprocess.run([str(a) for a in (cls.writer, cls.base, cls.after, cls.sha, out, *tail)],
                           check=True, capture_output=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def outer(self, name, journals):
        """A FAT32 system volume with UNIFIED.IMG/.SHA and the given
        {profile directory: journal file} entries."""
        image = self.dir / name
        image.unlink(missing_ok=True)
        tool('mkfs.fat', '-F', '32', '-C', image, 65536)
        mkdirs(image, '/SYSTEM', '/SYSTEM/DOS', '/Windows', '/Windows/Profiles')
        tool('mcopy', '-i', image, self.base, '::/SYSTEM/DOS/UNIFIED.IMG')
        sidecar = self.dir / 'UNIFIED.SHA'
        sidecar.write_bytes((self.sha + '\n').encode())
        tool('mcopy', '-i', image, sidecar, '::/SYSTEM/DOS/UNIFIED.SHA')
        for directory, journal in journals.items():
            parts = directory.strip('/').split('/')
            for i in range(2, len(parts)):
                subprocess.run(['mmd', '-i', image, '::/' + '/'.join(parts[:i + 1])], env=ENV, capture_output=True)
            tool('mcopy', '-i', image, journal, '::%s/%s' % (directory, games.journal_name(self.sha)))
        return image

    def tree(self, image, **kw):
        with image.open('rb') as stream:
            view = games.desktop_c(stream, **kw)
            if view is None:
                return None, None
            disk, offset, facts = view
            fat = FatVolume(disk, offset)
            entries = fat.walk()
            files = {path: fat.content(r) for path, r in entries.items() if not r['directory']}
            return files, facts

    def test_installed_tree_from_the_profile(self):
        files, facts = self.tree(self.outer('outer.img', {PROFILE: self.journal}))
        self.assertEqual(files['C:\\GAME\\TEST\\GAME.EXE'], self.program)
        self.assertEqual(files['C:\\GAME\\TEST\\DATA\\SOUND.CFG'], b'BLASTER=A220 I7 D1 H5 T6\r\n')
        self.assertEqual(files['C:\\GAME\\TEST\\G20RUN.BAT'], b'@ECHO OFF\r\nGAME.EXE\r\n')
        self.assertTrue(facts['sealed'])
        self.assertEqual(facts['tail'], 0)
        self.assertGreater(facts['rows'], len(self.program) // 512)
        self.assertEqual(facts['journal'], 'C:\\Windows\\Profiles\\u000003e8\\Settings\\DOS\\' + games.journal_name(self.sha))
        # The base itself is unchanged: the staged file only.
        with self.base.open('rb') as stream:
            plain = FatVolume(stream, PART_LBA * 512).walk()
        self.assertNotIn('C:\\GAME\\TEST\\GAME.EXE', plain)

    def test_uncommitted_tail_is_ignored(self):
        data = self.tail.read_bytes()
        sectors, facts = games.replay_journal(data, self.sha)
        self.assertEqual(facts['tail'], 1024)
        self.assertTrue(facts['sealed'])
        self.assertNotEqual(sectors.get(PART_LBA + 1), bytes([0xee]) * 512)
        files, _ = self.tree(self.outer('tail.img', {PROFILE: self.tail}))
        self.assertEqual(files['C:\\GAME\\TEST\\GAME.EXE'], self.program)

    def test_damage_stops_at_the_last_valid_commit(self):
        data = bytearray(self.journal.read_bytes())
        full, facts = games.replay_journal(bytes(data), self.sha)
        data[len(data) // 2] ^= 0x40
        partial, damaged = games.replay_journal(bytes(data), self.sha)
        self.assertLess(damaged['committed'], facts['committed'])
        self.assertLess(len(partial), len(full))
        self.assertFalse(damaged['sealed'])
        for lba, sector in partial.items():
            self.assertIn(lba, full)

    def test_identity_is_exact(self):
        data = self.journal.read_bytes()
        with self.assertRaisesRegex(ValueError, 'another base'):
            games.replay_journal(data, '0' * 64)
        with self.assertRaisesRegex(ValueError, 'another base'):
            games.replay_journal(data, self.sha, game=1)

    def test_absent_and_ambiguous(self):
        files, facts = self.tree(self.outer('none.img', {}))
        self.assertIsNone(files)
        two = self.outer('two.img', {PROFILE: self.journal,
                                     '/Windows/Profiles/u000003e9/Settings/DOS': self.tail})
        with self.assertRaisesRegex(ValueError, 'several profiles'):
            self.tree(two)
        files, facts = self.tree(two, profile='u000003e9')
        self.assertEqual(facts['tail'], 1024)
        self.assertEqual(files['C:\\GAME\\TEST\\GAME.EXE'], self.program)


if __name__ == '__main__':
    unittest.main()

"""fx-dosc: the C: of a desktop DOS Box is read back from the user's profile.

A desktop DOS Box (a window without a Games title) keeps its C: in a sector
journal, namespace 0 of src/kernel/vm/dos_save.c, at
C:\\Windows\\Profiles\\<root>\\Settings\\DOS\\G0K2<UNIFIED.SHA>.COW. These
tests write that journal with the production C code (tests/host/dos/
journal_writer.c), place it with mtools in a throwaway FAT32 system volume
beside a cut, partitioned FAT16 UNIFIED.IMG, and read the installed tree back
through scripts/test/dos_games.py desktop_c() and win32_inventory.FatVolume,
as the calibration tool does on a run overlay. Independent identity checks
use a minimal committed log and exact base bytes. No guest, QEMU or image build.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import io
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


class OuterVolume:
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

    def replace_sidecar(self, image, content):
        sidecar = self.dir / 'UNIFIED.SHA'
        sidecar.write_bytes(content)
        tool('mcopy', '-o', '-i', image, sidecar, '::/SYSTEM/DOS/UNIFIED.SHA')


@unittest.skipUnless(all(shutil.which(t) for t in ('clang', 'mkfs.fat', 'mcopy', 'mmd')), 'clang and dosfstools/mtools required')
class DesktopC(OuterVolume, unittest.TestCase):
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
                            ROOT / 'src/kernel/fs/fs_port.c', ROOT / 'src/kernel/fs/blkreq.c',
                            ROOT / 'src/kernel/lib/sha256.c',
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
        def write_journal(output, *mode):
            result = subprocess.run([str(a) for a in (cls.writer, cls.base, cls.after, cls.sha, output, *mode)],
                                    capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError('journal writer failed (%d):\n%s%s' %
                                   (result.returncode, result.stdout, result.stderr))
        for out, tail in ((cls.journal, ()), (cls.tail, (PART_LBA + 1,))):
            write_journal(out, *tail)
        cls.lazy_before, cls.lazy_after = d / 'lazy-before.cow', d / 'lazy-after.cow'
        for output, mode in ((cls.lazy_before, 'lazy-before'), (cls.lazy_after, 'lazy-after')):
            write_journal(output, mode)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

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

    def test_acceptance_dos_c_probe(self):
        # fx-accuninst: the acceptance disk check reads the same C: through
        # win32_inventory.probe (dos_c), and acceptance.disk_check judges it.
        import win32_inventory
        import acceptance
        image = self.outer('probe.img', {PROFILE: self.journal})
        spec = {'menu_links': False, 'dos_c': {'absent': ['C:\\GAME\\GONE'],
                                               'present': ['C:\\GAME\\TEST\\GAME.EXE', 'C:\\GAME\\TEST\\DATA']}}
        with image.open('rb') as stream:
            volume = FatVolume(stream)
            probe = win32_inventory.probe(volume, volume.walk(), {}, acceptance.disk_probe(spec))
        self.assertEqual(probe['dos_c']['journal'], 'C:\\Windows\\Profiles\\u000003e8\\Settings\\DOS\\' + games.journal_name(self.sha))
        self.assertEqual(acceptance.disk_check(spec, {'probe': probe})['status'], 'pass')
        spec['dos_c']['absent'] = ['C:\\GAME\\TEST']
        with image.open('rb') as stream:
            volume = FatVolume(stream)
            probe = win32_inventory.probe(volume, volume.walk(), {}, acceptance.disk_probe(spec))
        self.assertEqual(acceptance.disk_check(spec, {'probe': probe})['status'], 'fail')
        # Without any journal the probe says so and the check fails.
        empty = self.outer('probe-empty.img', {})
        with empty.open('rb') as stream:
            volume = FatVolume(stream)
            probe = win32_inventory.probe(volume, volume.walk(), {}, acceptance.disk_probe(spec))
        self.assertIn('no desktop DOS Box C:', probe['dos_c']['error'])

    def test_uncommitted_tail_is_ignored(self):
        data = self.tail.read_bytes()
        sectors, facts = games.replay_journal(data, self.sha)
        self.assertEqual(facts['tail'], 1024)
        self.assertTrue(facts['sealed'])
        self.assertNotEqual(sectors.get(PART_LBA + 1), bytes([0xee]) * 512)
        files, _ = self.tree(self.outer('tail.img', {PROFILE: self.tail}))
        self.assertEqual(files['C:\\GAME\\TEST\\GAME.EXE'], self.program)

    def test_forced_end_after_lazy_flush_keeps_install_without_seal(self):
        files, facts = self.tree(self.outer('lazy-after.img', {PROFILE: self.lazy_after}))
        self.assertEqual(files['C:\\GAME\\TEST\\GAME.EXE'], self.program)
        self.assertEqual(files['C:\\GAME\\TEST\\DATA\\SOUND.CFG'], b'BLASTER=A220 I7 D1 H5 T6\r\n')
        self.assertFalse(facts['sealed'])
        self.assertEqual(facts['tail'], 0)
        # One marker for the entire install burst, in addition to the initial
        # empty journal's marker: never a marker for each sector.
        self.assertEqual(self.lazy_after.stat().st_size, 1024 + facts['rows'] * 1024 + 512)

    def test_forced_end_before_lazy_flush_keeps_previous_frontier(self):
        files, facts = self.tree(self.outer('lazy-before.img', {PROFILE: self.lazy_before}))
        self.assertNotIn('C:\\GAME\\TEST\\GAME.EXE', files)
        self.assertIn('C:\\GAME\\TEST\\G20RUN.BAT', files)
        self.assertEqual(facts['committed'], 1024)
        self.assertEqual(facts['rows'], 0)
        self.assertGreater(facts['tail'], len(self.program))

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


@unittest.skipUnless(all(shutil.which(t) for t in ('mkfs.fat', 'mcopy', 'mmd', 'mdel')), 'dosfstools/mtools required')
class ReaderValidation(OuterVolume, unittest.TestCase):
    """Identity validation needs exact base bytes, not a DOS install or a
    sanitizer-instrumented writer. Use a minimal, committed empty wire log;
    DesktopC separately qualifies the production writer and installed tree."""
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='fx-dosc-reader-', dir=parent)
        cls.dir = Path(cls.temp.name)
        cls.base = cls.dir / 'UNIFIED.IMG'
        cls.base.write_bytes(b'x' * (65536 + 512))
        cls.sha = hashlib.sha256(cls.base.read_bytes()).hexdigest()
        header = bytearray(512)
        header[:8] = b'CSAVE01\0'
        struct.pack_into('<IIII', header, 8, 1, 0, 2, games.JOURNAL_SECTORS)
        header[24:36] = b'DFV2-FAT16-1'
        header[64:129] = cls.sha.encode() + b'\0'
        header[480:] = hashlib.sha256(header[:480]).digest()
        marker = bytearray(512)
        marker[:8] = b'CSCOM01\0'
        struct.pack_into('<III', marker, 8, 512, 0, 1)
        marker[32:64] = hashlib.sha256(header).digest()
        marker[480:] = hashlib.sha256(marker[:480]).digest()
        cls.journal = cls.dir / 'journal.cow'
        cls.journal.write_bytes(header + marker)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def view(self, image, **kw):
        # Materialize the returned disk while its backing stream is open.
        with image.open('rb') as stream:
            disk, offset, facts = games.desktop_c(stream, **kw)
            disk.seek(0)
            return io.BytesIO(disk.read(self.base.stat().st_size)), offset, facts

    def test_base_bytes_must_match_even_with_explicit_sha(self):
        image = self.outer('tampered.img', {PROFILE: self.journal})
        with image.open('r+b') as stream:
            fat = FatVolume(stream)
            record = fat.walk()['C:\\SYSTEM\\DOS\\UNIFIED.IMG']
            # A non-boot byte, beyond the first hash chunk; geometry is intact.
            stream.seek(fat.cluster_offset(record['first']) + record['size'] - 1)
            old = stream.read(1)
            stream.seek(-1, 1)
            stream.write(bytes([old[0] ^ 0x40]))
        for kw in ({}, {'base_sha': self.sha}):
            with self.subTest(kw=kw), self.assertRaisesRegex(ValueError, 'does not match base bytes'):
                self.view(image, **kw)

    def test_sidecar_is_strict_and_cannot_be_bypassed(self):
        image = self.outer('sidecar.img', {PROFILE: self.journal})
        for bad in (self.sha.encode(), (self.sha + '\nextra').encode(),
                    (self.sha.upper() + '\n').encode(), ('g' * 64 + '\n').encode(),
                    (self.sha + '\r\n').encode(), ('0' * 64 + '\n').encode()):
            self.replace_sidecar(image, bad)
            for kw in ({}, {'base_sha': self.sha}):
                with self.subTest(bad=bad, kw=kw), self.assertRaisesRegex(ValueError, 'UNIFIED.SHA'):
                    self.view(image, **kw)
        tool('mdel', '-i', image, '::/SYSTEM/DOS/UNIFIED.SHA')
        with self.assertRaisesRegex(ValueError, 'UNIFIED.SHA'):
            self.view(image, base_sha=self.sha)

    def test_explicit_sha_is_an_assertion(self):
        image = self.outer('assertion.img', {PROFILE: self.journal})
        with self.assertRaisesRegex(ValueError, 'explicit base_sha'):
            self.view(image, base_sha='0' * 64)
        disk, offset, facts = self.view(image, base_sha=self.sha)
        self.assertEqual(offset, 0)
        self.assertEqual(facts['base_sha256'], self.sha)
        self.assertEqual(disk.read(self.base.stat().st_size), self.base.read_bytes())

    def test_journal_must_match_verified_base(self):
        data = bytearray(self.journal.read_bytes())
        data[64:128] = b'0' * 64
        data[480:512] = hashlib.sha256(data[:480]).digest()
        wrong = self.dir / 'wrong.cow'
        wrong.write_bytes(data)
        image = self.outer('wrong-journal.img', {PROFILE: wrong})
        for kw in ({}, {'base_sha': self.sha}):
            with self.subTest(kw=kw), self.assertRaisesRegex(ValueError, 'another base'):
                self.view(image, **kw)

    def test_short_base_hash_read_fails(self):
        image = self.outer('short-hash.img', {PROFILE: self.journal})
        with image.open('rb') as stream:
            fat = FatVolume(stream)
            record = fat.walk()['C:\\SYSTEM\\DOS\\UNIFIED.IMG']
            start = fat.cluster_offset(record['first'])

            class ShortRead:
                def seek(self, *args):
                    return stream.seek(*args)

                def read(self, length):
                    # Metadata and FAT reads succeed; hashing must reject
                    # an in-file short read rather than invent zero bytes.
                    return stream.read(length - 1 if stream.tell() == start and length == 65536 else length)

            with self.assertRaisesRegex(ValueError, 'short nested DOS base read'):
                games.desktop_c(ShortRead(), base_sha=self.sha)


class MergedDiskTests(unittest.TestCase):
    def test_merged_disk_short_reads_and_cut_boundary(self):
        disk = games.MergedDisk(io.BytesIO(b'x' * 511), 0, 512, {})
        with self.assertRaisesRegex(ValueError, 'short nested DOS base read'):
            disk.read(512)
        # A partial final sector is real base data followed by cut-image zeros.
        disk = games.MergedDisk(io.BytesIO(b'x' * 513), 0, 513, {})
        disk.seek(510)
        self.assertEqual(disk.read(516), b'xxx' + bytes(513))
        disk = games.MergedDisk(io.BytesIO(b'x' * 512), 0, 513, {})
        disk.seek(512)
        with self.assertRaisesRegex(ValueError, 'short nested DOS base read'):
            disk.read(1)


if __name__ == '__main__':
    unittest.main()

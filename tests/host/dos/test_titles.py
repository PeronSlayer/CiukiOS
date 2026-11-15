"""fx-accuninst: DOS programs on a DOS Box's private C: (src/kernel/vm/dos_titles.c).

The production FAT driver, dos_save journal and program_tree walker run on
the host (tests/host/dos/titles_test.c) over an unified-style base (MBR, one
FAT16 partition at LBA 63) and a namespace-0 journal written by the
production journal writer (tests/host/dos/journal_writer.c). Checks:
listing (C:\\GAME\\<name> with a program file), removal as one journal
transaction, refusals that write nothing, a power cut at every record
boundary and torn tails (the whole title or nothing, fsck clean, verified
independently with scripts/test/dos_games.py replay_journal), a full
journal, and the bundled-title removal applied to a view (G10). No QEMU.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import os
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import dos_games  # noqa: E402
from win32_inventory import FatVolume  # noqa: E402

PART_LBA = 63
ENV = dict(os.environ, MTOOLS_SKIP_CHECK='1')
FLAGS = ['-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-pthread',
         '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs')]
FS = [str(ROOT / 'src/kernel/fs' / n) for n in ('fs_port.c', 'blkreq.c', 'cache.c', 'path.c', 'fat.c', 'partition.c',
                                               'program_tree.c')]


def tool(*args):
    subprocess.run([str(a) for a in args], check=True, env=ENV, capture_output=True)


@unittest.skipUnless(shutil.which('mkfs.fat') and shutil.which('mcopy') and shutil.which('fsck.fat') and shutil.which('clang'),
                     'clang, dosfstools and mtools required')
class TitleProtocolTests(unittest.TestCase):
    def test_versioned_wire_rows(self):
        parent=ROOT/'build/host/dos';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as temporary:
            binary=Path(temporary)/'titles_protocol'
            subprocess.run(['clang',*FLAGS,'-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                            str(ROOT/'tests/host/dos/titles_protocol_test.c'),str(ROOT/'src/kernel/lib/fmt.c'),
                            '-o',str(binary)],check=True,env=ENV)
            subprocess.run([binary],check=True,env=ENV)


@unittest.skipUnless(shutil.which('mkfs.fat') and shutil.which('mcopy') and shutil.which('fsck.fat') and shutil.which('clang'),
                     'clang, dosfstools and mtools required')
class TitlesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host/dos'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='fx-accuninst-', dir=parent)
        d = cls.dir = Path(cls.temp.name)
        env = dict(ENV, TMPDIR=str(d))
        cls.driver, cls.writer = d / 'titles_test', d / 'journal_writer'
        subprocess.run(['clang', *FLAGS, *FS, str(ROOT / 'src/kernel/lib/sha256.c'), str(ROOT / 'src/kernel/vm/dos_save.c'),
                        str(ROOT / 'src/kernel/vm/dos_titles.c'), str(ROOT / 'tests/host/dos/titles_test.c'),
                        '-o', str(cls.driver)], check=True, env=env)
        subprocess.run(['clang', *FLAGS, str(ROOT / 'src/kernel/fs/fs_port.c'), str(ROOT / 'src/kernel/fs/blkreq.c'),
                        str(ROOT / 'src/kernel/lib/sha256.c'), str(ROOT / 'src/kernel/vm/dos_save.c'),
                        str(ROOT / 'tests/host/dos/journal_writer.c'), '-o', str(cls.writer)], check=True, env=env)
        payload = d / 'payload.bin'
        payload.write_bytes(bytes(range(256)) * 300)
        # The unified-style base: a bundled title at the root.
        base_part = d / 'base.part'
        tool('mkfs.fat', '--invariant', '-F', '16', '-s', '2', '-C', base_part, 16384)
        tool('mmd', '-i', base_part, '::/WOLF3D')
        tool('mcopy', '-i', base_part, payload, '::/WOLF3D/WOLF3D.EXE')
        tool('mcopy', '-i', base_part, payload, '::/COMMAND.COM')
        # fx-bc-dos2: the session's startup batch, as the base ships it.
        auto = d / 'fdauto.bat'
        auto.write_bytes(b'@echo off\r\nSET PATH=C:\\SYSTEM;C:\\D48;C:\\\r\n')
        tool('mcopy', '-i', base_part, auto, '::/FDAUTO.BAT')
        # The user's DOS Box state: two installed titles, a folder without a
        # program and an unrelated file.
        user_part = d / 'user.part'
        shutil.copyfile(base_part, user_part)
        for folder in ('GAME', 'GAME/CIUKTEST', 'GAME/CIUKTEST/DATA', 'GAME/SECOND', 'GAME/KEEP', 'WORK'):
            tool('mmd', '-i', user_part, '::/' + folder)
        for target in ('GAME/CIUKTEST/CIUKTEST.COM', 'GAME/CIUKTEST/DATA/TEST.DAT', 'GAME/SECOND/RUN.BAT',
                       'GAME/KEEP/NOTE.TXT', 'WORK/LETTER.TXT'):
            tool('mcopy', '-i', user_part, payload, '::/' + target)
        # fx-bc-dos2: the user edited the startup batch and keeps a PIF on PATH.
        cls.user_auto = b'@echo off\r\nSET PATH=C:\\SYSTEM;C:\\D48;C:\\\r\nPATH %PATH%;C:\\UTILS\r\n'
        user_auto = d / 'user-fdauto.bat'
        user_auto.write_bytes(cls.user_auto)
        tool('mcopy', '-o', '-i', user_part, user_auto, '::/FDAUTO.BAT')
        tool('mmd', '-i', user_part, '::/UTILS')
        cls.pif = bytes(range(256)) * 4
        pif = d / 'tool.pif'
        pif.write_bytes(cls.pif)
        tool('mcopy', '-i', user_part, pif, '::/UTILS/TOOL.PIF')
        cls.base, cls.user = d / 'base.img', d / 'user.img'
        for part, image in ((base_part, cls.base), (user_part, cls.user)):
            sectors = part.stat().st_size // 512
            mbr = bytearray(512)
            mbr[446:462] = bytes([0x80, 1, 1, 0, 0x0e, 0xfe, 0xff, 0xff]) + struct.pack('<II', PART_LBA, sectors)
            mbr[510:512] = b'\x55\xaa'
            image.write_bytes(bytes(mbr) + bytes((PART_LBA - 1) * 512) + part.read_bytes())
        cls.sha = hashlib.sha256(cls.base.read_bytes()).hexdigest()
        cls.journal = d / 'G0K2.COW'
        subprocess.run([str(cls.writer), str(cls.base), str(cls.user), cls.sha, str(cls.journal)], check=True, env=env)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def run_driver(self, journal, *args, expect=0, env=None):
        out = subprocess.run([str(self.driver), str(self.base), str(journal), self.sha, *map(str, args)],
                             capture_output=True, text=True, env=dict(ENV, TMPDIR=str(self.dir), **(env or {})))
        self.assertEqual(out.returncode, expect, out.stdout + out.stderr)
        return out.stdout

    def copy(self, name):
        target = self.dir / name
        shutil.copyfile(self.journal, target)
        return target

    def view(self, journal):
        """Independent replay (dos_games.replay_journal) over the base: the
        FAT volume of the merged disk and its fsck verdict."""
        committed, _ = dos_games.replay_journal(Path(journal).read_bytes(), self.sha)
        image = bytearray(self.base.read_bytes())
        for lba, data in committed.items():
            if lba * 512 + 512 <= len(image):
                image[lba * 512:lba * 512 + 512] = data
        part = self.dir / 'check.part'
        part.write_bytes(bytes(image[PART_LBA * 512:]))
        fsck = subprocess.run(['fsck.fat', '-n', str(part)], capture_output=True, text=True)
        import io
        files = FatVolume(io.BytesIO(bytes(image)), PART_LBA * 512).walk()
        return files, fsck.returncode, fsck.stdout + fsck.stderr

    def test_private_file_reads_the_merged_view(self):
        """fx-bc-dos2 PRIVATE_FILE: the journal's file over the base's, read only."""
        def read(journal, path, *extra, expect=0):
            out = self.run_driver(journal, 'read', path, *extra, expect=expect)
            match = re.search(r'read error=(-?\d+) bytes=(\d+) sha=([0-9a-f]*)', out)
            self.assertIsNotNone(match, out)
            return int(match.group(1)), bytes.fromhex(match.group(3))
        before = self.journal.read_bytes()
        self.assertEqual(read(self.journal, 'C:\\FDAUTO.BAT'), (0, self.user_auto))
        self.assertEqual(read(self.journal, 'c:\\utils\\tool.pif'), (0, self.pif))
        self.assertEqual(read('-', 'C:\\FDAUTO.BAT'), (0, b'@echo off\r\nSET PATH=C:\\SYSTEM;C:\\D48;C:\\\r\n'))
        self.assertEqual(read('-', 'C:\\UTILS\\TOOL.PIF', expect=1)[0], -2)       # ENOENT in the base alone
        self.assertEqual(read(self.journal, 'C:\\UTILS', expect=1)[0], -21)          # EISDIR
        self.assertEqual(read(self.journal, 'C:\\UTILS\\TOOL.PIF', '512', expect=1)[0], -27)   # EFBIG
        for bad in ('D:\\FDAUTO.BAT', 'C:\\', 'C:FDAUTO.BAT', 'C:\\UTILS\\\\TOOL.PIF', 'C:\\TOOLONGNAME.PIF',
                    'C:\\UTILS\\TOOL.PIF\\', 'C:\\A\\B\\C\\D\\E\\F\\G\\H\\I'):
            self.assertEqual(read(self.journal, bad, expect=1)[0], -22, bad)
        self.assertEqual(read(self.journal, 'C:\\WORK\\LETTER.TXT\\X', expect=1)[0], -20)   # ENOTDIR
        self.assertEqual(self.journal.read_bytes(), before)                             # never written

    def test_private_directory_metadata_and_cursor(self):
        before = self.journal.read_bytes()
        self.assertIn('name=C: attr=16', self.run_driver(self.journal, 'stat', 'C:\\'))
        self.assertIn('name=TOOL.PIF attr=32 bytes=1024', self.run_driver(self.journal, 'stat', 'c:\\utils\\tool.pif'))
        self.assertIn('name=TOOL.PIF', self.run_driver(self.journal, 'entry', 'C:\\UTILS'))
        cursor = 0
        names = []
        while True:
            out = self.run_driver(self.journal, 'entry', 'C:\\GAME', str(cursor))
            match = re.search(r'cursor=(\d+) name=(\S*) attr=', out)
            self.assertIsNotNone(match, out)
            if not match[2]:
                break
            self.assertGreater(int(match[1]), cursor)
            cursor = int(match[1]); names.append(match[2])
        self.assertEqual(set(names), {'CIUKTEST', 'SECOND', 'KEEP'})
        for bad in ('D:\\UTILS', 'C:UTILS', 'C:\\..', 'C:\\UTILS\\', 'C:\\A\\B\\C\\D\\E\\F\\G\\H\\I'):
            self.assertIn('error=-22', self.run_driver(self.journal, 'stat', bad, expect=1))
        self.assertIn('error=-20', self.run_driver(self.journal, 'entry', 'C:\\FDAUTO.BAT', expect=1))
        self.assertIn('error=-2', self.run_driver('-', 'stat', 'C:\\UTILS', expect=1))
        self.assertEqual(self.journal.read_bytes(), before)

    def test_list_names_titles_with_programs_only(self):
        out = self.run_driver(self.journal, 'list')
        self.assertIn('list error=0 count=2', out)
        self.assertNotIn('OWN:', out)  # no ownership records from original installers
        self.assertRegex(out, r'title CIUKTEST kib=\d+ programs=1')
        self.assertRegex(out, r'title SECOND kib=\d+ programs=1')
        self.assertNotIn('KEEP', out)
        self.assertIn('list error=0 count=0', self.run_driver('-', 'list'))   # the base alone: no C:\GAME

    def test_remove_is_one_transaction_and_keeps_everything_else(self):
        journal = self.copy('remove.cow')
        before = journal.stat().st_size
        self.assertIn('remove error=0 kib=', self.run_driver(journal, 'remove', 'CIUKTEST'))
        files, fsck, report = self.view(journal)
        self.assertEqual(fsck, 0, report)
        self.assertNotIn(r'C:\GAME\CIUKTEST', files)
        for kept in (r'C:\GAME\SECOND\RUN.BAT', r'C:\GAME\KEEP\NOTE.TXT', r'C:\WORK\LETTER.TXT', r'C:\WOLF3D\WOLF3D.EXE'):
            self.assertIn(kept, files)
        out = self.run_driver(journal, 'list')
        self.assertIn('count=1', out)
        self.assertNotIn('CIUKTEST', out)
        # Exactly one commit marker was appended: records, then CSCOM01.
        data = journal.read_bytes()
        markers = [at for at in range(before, len(data), 512) if data[at:at + 8] == b'CSCOM01\0']
        self.assertEqual(markers, [len(data) - 512])

    def test_root_custom_shared_parent_and_unregistered_files(self):
        part = self.dir / 'custom.part'
        shutil.copyfile(self.dir / 'user.part', part)
        for folder in ('TOOLS', 'TOOLS/ODD', 'SHARED', 'CIUKOWN'):
            tool('mmd', '-i', part, '::/' + folder)
        for name in ('ROOT.EXE', 'TOOLS/ODD/RUN.EXE', 'SHARED/A.EXE', 'SHARED/B.EXE', 'SHARED/RT.DLL', 'HIDDEN.EXE'):
            tool('mcopy', '-i', part, self.dir / 'payload.bin', '::/' + name)
        records = {'ROOT': ('C:\\', [('O', r'C:\ROOT.EXE')]),
                   'NEST': (r'C:\TOOLS\ODD', [('O', r'C:\TOOLS\ODD\RUN.EXE')]),
                   'FIRST': (r'C:\SHARED', [('O', r'C:\SHARED\A.EXE'), ('S', r'C:\SHARED\RT.DLL')]),
                   'LAST': (r'C:\SHARED', [('O', r'C:\SHARED\B.EXE'), ('S', r'C:\SHARED\RT.DLL')])}
        for identity, (root, files) in records.items():
            manifest = self.dir / (identity + '.OWN')
            manifest.write_bytes(('CIUKDOS1\r\n' + root + '\r\n' + ''.join(k + '\t' + p + '\r\n' for k, p in files)).encode())
            tool('mcopy', '-i', part, manifest, '::/CIUKOWN/' + manifest.name)
        image, journal = self.dir / 'custom.img', self.dir / 'custom.cow'
        image.write_bytes(self.base.read_bytes()[:PART_LBA * 512] + part.read_bytes())
        tool(self.writer, self.base, image, self.sha, journal)
        listing = self.run_driver(journal, 'list')
        for identity in records:
            self.assertIn('title OWN:' + identity + ' ', listing)
        self.assertNotIn('HIDDEN', listing)
        self.assertIn('title CIUKTEST ', listing)  # legacy discovery coexists
        self.run_driver(journal, 'remove', 'OWN:FIRST')
        files, status, report = self.view(journal)
        self.assertEqual(status, 0, report)
        self.assertNotIn(r'C:\SHARED\A.EXE', files)
        for retained in (r'C:\SHARED\B.EXE', r'C:\SHARED\RT.DLL', r'C:\HIDDEN.EXE', r'C:\COMMAND.COM'):
            self.assertIn(retained, files)
        self.run_driver(journal, 'remove', 'OWN:ROOT')
        self.run_driver(journal, 'remove', 'OWN:NEST')
        files, status, report = self.view(journal)
        self.assertEqual(status, 0, report)
        self.assertNotIn(r'C:\ROOT.EXE', files)
        self.assertNotIn(r'C:\TOOLS\ODD\RUN.EXE', files)
        # A separately opened user's journal did not inherit the registrations.
        self.assertNotIn('title OWN:ROOT ', self.run_driver(self.journal, 'list'))

    def test_refusals_write_nothing(self):
        journal = self.copy('refuse.cow')
        size, digest = journal.stat().st_size, hashlib.sha256(journal.read_bytes()).hexdigest()
        for name, error in (('KEEP', -2), ('MISSING', -2), ('bad name', -22), ('TOOLONGNAME', -22)):
            with self.subTest(name=name):
                self.assertIn('remove error=%d' % error, self.run_driver(journal, 'remove', name, expect=1))
        self.assertEqual((journal.stat().st_size, hashlib.sha256(journal.read_bytes()).hexdigest()), (size, digest))
        self.assertIn('remove error=-30', self.run_driver('-', 'remove', 'CIUKTEST', expect=1))

    def publish(self, part, identity, root, files):
        record = self.dir / (identity + '.OWN')
        record.write_bytes(('CIUKDOS1\r\n' + root + '\r\n' + ''.join(k + '\t' + p + '\r\n' for k, p in files)).encode())
        tool('mcopy', '-o', '-i', part, record, '::/CIUKOWN/' + record.name)

    def journal_for(self, part, name):
        image, journal = self.dir / (name + '.img'), self.dir / (name + '.cow')
        image.write_bytes(self.base.read_bytes()[:PART_LBA * 512] + part.read_bytes())
        tool(self.writer, self.base, image, self.sha, journal)
        return journal

    def test_records_do_not_broaden_shared_parent_or_shadow_legacy_identity(self):
        part = self.dir / 'overlap.part'
        shutil.copyfile(self.dir / 'user.part', part)
        tool('mmd', '-i', part, '::/CIUKOWN')
        # The id matches a legacy directory, but the actual destination is root.
        tool('mcopy', '-i', part, self.dir / 'payload.bin', '::/ROOT.EXE')
        self.publish(part, 'CIUKTEST', 'C:\\', [('O', r'C:\ROOT.EXE')])
        self.publish(part, 'EXACT', r'C:\GAME\SECOND', [('O', r'C:\GAME\SECOND\RUN.BAT')])
        journal = self.journal_for(part, 'overlap')
        listing = self.run_driver(journal, 'page')
        for identity in ('CIUKTEST', 'OWN:CIUKTEST', 'OWN:EXACT'):
            self.assertIn('title ' + identity + ' ', listing)
        self.assertNotIn('title SECOND ', listing)  # exact record supersedes tree inference
        before = journal.read_bytes()
        self.assertIn('remove error=-13', self.run_driver(journal, 'remove', 'SECOND', expect=1))
        self.assertEqual(journal.read_bytes(), before)  # stale inferred selection is refused
        self.run_driver(journal, 'remove', 'OWN:CIUKTEST')
        files, fsck, report = self.view(journal)
        self.assertEqual(fsck, 0, report)
        self.assertNotIn(r'C:\ROOT.EXE', files)
        self.assertIn(r'C:\GAME\CIUKTEST\CIUKTEST.COM', files)
        self.run_driver(journal, 'remove', 'CIUKTEST')
        self.assertNotIn(r'C:\GAME\CIUKTEST', self.view(journal)[0])
        # An assertion against a base file never authorizes its deletion.
        self.publish(part, 'BASE', 'C:\\', [('O', r'C:\COMMAND.COM')])
        journal = self.journal_for(part, 'protected')
        before = journal.read_bytes()
        self.assertIn('remove error=-13', self.run_driver(journal, 'remove', 'OWN:BASE', expect=1))
        self.assertEqual(journal.read_bytes(), before)

    def test_pages_reach_mixed_records_and_inferred_installs(self):
        part = self.dir / 'pages.part'
        shutil.copyfile(self.dir / 'user.part', part)
        tool('mmd', '-i', part, '::/CIUKOWN')
        for i in reversed(range(36)):
            identity = 'R%03d' % i
            tool('mmd', '-i', part, '::/GAME/' + identity)
            tool('mcopy', '-i', part, self.dir / 'payload.bin', '::/GAME/' + identity + '/RUN.EXE')
            path = 'C:\\GAME\\' + identity + r'\RUN.EXE'
            self.publish(part, identity, 'C:\\GAME\\' + identity, [('O', path)])
            inferred = 'I%03d' % i
            tool('mmd', '-i', part, '::/GAME/' + inferred)
            tool('mcopy', '-i', part, self.dir / 'payload.bin', '::/GAME/' + inferred + '/RUN.EXE')
        journal = self.journal_for(part, 'pages')
        identities, after = [], ''
        while True:
            page = self.run_driver(journal, 'page', after)
            current = re.findall(r'^title (\S+) ', page, re.M)
            self.assertTrue(current)
            self.assertLessEqual(len(current), 8)
            identities += current
            if 'more=0' in page:
                break
            after = current[-1]
        expected = ['CIUKTEST', 'SECOND'] + ['I%03d' % i for i in range(36)] + ['OWN:R%03d' % i for i in range(36)]
        self.assertEqual(identities, sorted(expected))
        # A deleted cursor still has an unambiguous successor.
        self.run_driver(journal, 'remove', 'I000')
        self.assertIn('title I001 ', self.run_driver(journal, 'page', 'I000'))

    def test_legacy_capacity_keeps_nine_ordinary_titles(self):
        part=self.dir/'legacy-nine.part'
        shutil.copyfile(self.dir/'user.part',part)
        for i in range(7):
            tool('mmd','-i',part,'::/GAME/OLD%d' % i)
            tool('mcopy','-i',part,self.dir/'payload.bin','::/GAME/OLD%d/RUN.EXE' % i)
        journal=self.journal_for(part,'legacy-nine')
        listing=self.run_driver(journal,'list')
        self.assertIn('list error=0 count=9',listing)
        self.assertEqual(set(re.findall(r'^title (\S+) ',listing,re.M)),
                         {'CIUKTEST','SECOND'} | {'OLD%d' % i for i in range(7)})
        page=self.run_driver(journal,'page')
        self.assertIn('page error=0 count=8 more=1',page)

    def test_power_cut_at_every_record_boundary(self):
        journal = self.copy('cut.cow')
        before = journal.stat().st_size
        old_files, _, _ = self.view(journal)
        self.run_driver(journal, 'remove', 'CIUKTEST')
        after = journal.read_bytes()
        self.assertGreater(len(after), before)
        states = set()
        for cut in range(before, len(after) + 1, 512):
            cut_journal = self.dir / ('cut-%d.cow' % cut)
            cut_journal.write_bytes(after[:cut])
            files, fsck, report = self.view(cut_journal)
            self.assertEqual(fsck, 0, (cut, report))
            present = {p for p in files if p.startswith(r'C:\GAME\CIUKTEST')}
            if cut < len(after):
                self.assertEqual(present, {p for p in old_files if p.startswith(r'C:\GAME\CIUKTEST')}, cut)
                states.add('before')
            else:
                self.assertFalse(present)
                states.add('after')
            # The kernel's own replay agrees and truncates the uncommitted tail.
            listing = self.run_driver(cut_journal, 'list')
            self.assertEqual('CIUKTEST' in listing, cut < len(after), (cut, listing))
            cut_journal.unlink()
        self.assertEqual(states, {'before', 'after'})
        # A torn last record (bad checksum) is the state before as well.
        torn = bytearray(after); torn[-600] ^= 0x40
        torn_journal = self.dir / 'torn.cow'; torn_journal.write_bytes(bytes(torn))
        self.assertIn('CIUKTEST', self.run_driver(torn_journal, 'list'))

    def test_explicit_removal_reboot_and_power_cut_preserve_shared_files(self):
        part = self.dir / 'owned-cut.part'
        shutil.copyfile(self.dir / 'user.part', part)
        tool('mmd', '-i', part, '::/CIUKOWN')
        tool('mcopy', '-i', part, self.dir / 'payload.bin', '::/CUSTOM.EXE')
        self.publish(part, 'CRASH', 'C:\\', [('O', r'C:\CUSTOM.EXE'), ('S', r'C:\COMMAND.COM')])
        journal = self.journal_for(part, 'owned-cut')
        before = journal.stat().st_size
        self.run_driver(journal, 'remove', 'OWN:CRASH')
        after = journal.read_bytes()
        self.assertEqual([at for at in range(before, len(after), 512) if after[at:at + 8] == b'CSCOM01\0'],
                         [len(after) - 512])
        for cut in range(before, len(after) + 1, 512):
            interrupted = self.dir / 'owned-interrupted.cow'
            interrupted.write_bytes(after[:cut])
            files, fsck, report = self.view(interrupted)
            self.assertEqual(fsck, 0, (cut, report))
            for path in (r'C:\CUSTOM.EXE', r'C:\CIUKOWN\CRASH.OWN'):
                self.assertEqual(path in files, cut < len(after), (cut, path))
            for retained in (r'C:\COMMAND.COM', r'C:\GAME\CIUKTEST\CIUKTEST.COM'):
                self.assertIn(retained, files)
            listing = self.run_driver(interrupted, 'list')  # production reopen/replay
            self.assertEqual('title OWN:CRASH ' in listing, cut < len(after), (cut, listing))
            interrupted.unlink()
        torn = bytearray(after);torn[-600] ^= 0x40
        interrupted.write_bytes(torn)
        self.assertIn('title OWN:CRASH ', self.run_driver(interrupted, 'list'))
        # The other user's independently opened journal was never changed.
        self.assertNotIn('OWN:CRASH', self.run_driver(self.journal, 'list'))

    def test_full_journal_refuses_without_a_partial_removal(self):
        journal = self.copy('full.cow')
        size = journal.stat().st_size
        out = self.run_driver(journal, 'remove', 'CIUKTEST', expect=1, env={'TITLES_QUOTA': str(size + 4096)})
        self.assertIn('remove error=-28', out)
        files, fsck, report = self.view(journal)
        self.assertEqual(fsck, 0, report)
        self.assertIn(r'C:\GAME\CIUKTEST\CIUKTEST.COM', files)
        self.assertIn('CIUKTEST', self.run_driver(journal, 'list'))

    def test_bundled_removal_applied_to_a_view_once(self):
        first = self.run_driver('-', 'first', 'WOLF3D')
        cluster = int(first.split('cluster=')[1])
        self.assertGreaterEqual(cluster, 2)
        journal = self.copy('apply.cow')
        self.assertIn('apply error=0 removed=0', self.run_driver(journal, 'apply', 'WOLF3D', cluster + 1))   # not the bundled copy
        self.assertIn('apply error=0 removed=1', self.run_driver(journal, 'apply', 'WOLF3D', cluster))
        files, fsck, report = self.view(journal)
        self.assertEqual(fsck, 0, report)
        self.assertNotIn(r'C:\WOLF3D', files)
        self.assertIn(r'C:\GAME\CIUKTEST\CIUKTEST.COM', files)   # the user's data stays
        size = journal.stat().st_size
        self.assertIn('apply error=0 removed=0', self.run_driver(journal, 'apply', 'WOLF3D', cluster))   # idempotent
        self.assertEqual(journal.stat().st_size, size)
        # The base itself is never written.
        self.assertEqual(hashlib.sha256(self.base.read_bytes()).hexdigest(), self.sha)


if __name__ == '__main__':
    unittest.main()

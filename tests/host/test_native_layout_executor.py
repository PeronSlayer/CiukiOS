"""fx-layout-exec: the kernel migration executor on the installed-system fixture.

The fixture of test_native_layout_migrate (three accounts, desktop files, Start
menu, saves, Telegram data, settings, bundled and third-party programs, games
on C: and a separate E:) is migrated by the production executor on the fake
block device: request, dry run, journalled relocations, commit, boot probe;
then rollback with data written after the migration, refusal, automatic undo
and finalization. The cut matrices take the disk as a power cut leaves it after
a barrier, a directory, FAT or record-boundary write (NLX_SAMPLE=1: after every
one of them; the suite default is every fifth) and optionally after every
NLX_STRIDE-th event of the sequential record payloads, start again from it in a
fresh process, cut every seventh resume once more, and require the uncut run's
tree.
"""
import hashlib
import importlib.util
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('nlx_base', ROOT / 'tests/host/test_native_layout_migrate.py')
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)
migrate = base.migrate
KERNEL = ('fs_port.c', 'blkreq.c', 'cache.c', 'path.c', 'fat.c', 'vfs.c', 'fs_ro.c', 'iso9660.c', 'native_namespace.c',
          'native_activation.c', 'native_plan.c', 'native_layout.c', 'native_layout_io.c', 'native_executor.c')
HIDDEN = ('/system/update', '/system/rollback')
# tests/host/suite_groups.json partitions the cut matrices with this variable: comma-separated shards of
# matrix_shards() (the fixture's NLX_SHARD); unset, a matrix cuts all of its points in one process.
SHARDS_ENV = 'CIUKI_NLX_SHARDS'
SHARDS = 4


def matrix_shards():
    """The disjoint shards whose union is every cut point a matrix keeps: the partition's universe."""
    return [f'{k}/{SHARDS}' for k in range(SHARDS)]


def selected_shards(test):
    """The shards this run cuts: all of them in one matrix (None), or the partition's selection."""
    selected = os.environ.get(SHARDS_ENV)
    wanted = [name for name in (selected or '').split(',') if name]
    test.assertEqual(sorted(set(wanted) - set(matrix_shards())), [], 'unknown shard in ' + SHARDS_ENV)
    return [name for name in matrix_shards() if name in wanted] if selected else [None]


def visible(entries):
    return sorted(e for e in entries if not any(e[0].casefold() == h or e[0].casefold().startswith(h + '/') for h in HIDDEN))


@unittest.skipUnless(shutil.which('mkfs.fat') and shutil.which('mmove'), 'requires dosfstools and mtools')
class ExecutorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fixture_mib = 256 if os.environ.get('NLX_SCALE') else 40
        base.MigrationTests.setUpClass.__func__(cls)
        cls.program = cls.work / 'native_executor_test'
        cls.matrix = cls.work / 'native_executor_matrix'
        # Single starts run under AddressSanitizer and UBSan; the cut matrices start thousands of
        # processes and run the same sources optimized with LeakSanitizer alone.
        for program, flags in ((cls.program, ['-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']),
                               (cls.matrix, ['-O2', '-fsanitize=leak'])):
            subprocess.run(['clang', '-std=c17', '-g', '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
                            '-Wl,--gc-sections', '-Wl,--wrap=nl_plan_cursor_next', *flags, '-DFS_HOST', '-D_GNU_SOURCE', '-pthread',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                            '-I', str(ROOT / 'tests/host/fs'), str(ROOT / 'tests/host/fs/native_executor_test.c'),
                            str(ROOT / 'tests/host/fs/fake.c'), str(ROOT / 'src/kernel/lib/sha256.c'),
                            *[str(ROOT / 'src/kernel/fs' / k) for k in KERNEL], '-o', str(program)], check=True)
        cls.accounts = cls.work / 'accounts.txt'
        cls.accounts.write_text(''.join(f'{uid} {old} {migrate.USERS}/{folder}\n' for old, (uid, folder) in sorted(
            base.ACCOUNTS.items(), key=lambda item: item[1][0])))
        listing = cls.work / 'bundled.lst'
        listing.write_text(''.join(entry + '\n' for entry in base.BUNDLED))
        base.run('mcopy', '-i', cls.base, listing, '::/System/Assets/native-layout/bundled.lst')
        cls.original = sorted(migrate.scan(cls.base))
        cls.requested = cls.work / 'requested.img'
        shutil.copyfile(cls.base, cls.requested)
        cls.tool('request', cls.requested, 1)

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    @classmethod
    def tool(cls, *arguments, env=None, timeout=3600, program=None):
        result = subprocess.run([str(program or cls.program), *map(str, arguments)], capture_output=True, text=True, timeout=timeout,
                                env=dict(os.environ, TMPDIR=str(cls.work), **(env or {})))
        if result.returncode:
            raise AssertionError(result.stdout[-4000:] + result.stderr[-4000:])
        return result.stdout

    def boot(self, volume, **env):
        out = self.tool('boot', volume, self.accounts, env=env)
        fields = dict(f.split('=') for f in [l for l in out.splitlines() if l.startswith('RESULT')][0].split('\t')[1:])
        return {k: int(v) for k, v in fields.items()}, out

    def copy(self, source, name):
        target = self.work / name
        shutil.copyfile(source, target)
        return target

    def migrated(self, name):
        volume = self.copy(self.requested, name)
        result, out = self.boot(volume, NLX_ORACLE='1')
        self.assertEqual((result['error'], result['result'], result['layout'], result['withheld']), (0, 1, 1, 0))
        self.assertIn('Do not switch off.', out)
        self.assertIn('Planning: items 0/1 (0%)', out)
        self.assertIn('Committing: items 1/1 (100%)', out)
        for percent in range(0, 101, 5):
            self.assertRegex(out, rf'Moving: items \d+/\d+ \(\d+%\) - milestone {percent}%')
        return volume

    def test_restart_pins_go_with_the_relocated_folder(self):
        """fx-inuse round 3: a restart pin of an object the migration relocates is carried to the object's new slot
        (the lead's decision: a pending restart job is not cancelled by the migration), and back by the inverse; a
        stale pin of the same slot (another first cluster) is not carried."""
        volume = self.copy(self.requested, 'pins.img')
        result, out = self.boot(volume, NLX_PIN='/Windows/Desktop', NLX_PIN_TO='/CiukiOS/Shared/Desktop')
        self.assertEqual((result['error'], result['result'], result['layout']), (0, 1, 1), out)
        self.assertRegex(out, r'(?m)^PIN\tcarried\tmoves=1\t', out[-3000:])
        self.tool('request', volume, 2)
        result, out = self.boot(volume, NLX_PIN='/CiukiOS/Shared/Desktop', NLX_PIN_TO='/Windows/Desktop')
        self.assertEqual((result['error'], result['result']), (0, 2), out)
        self.assertRegex(out, r'(?m)^PIN\tcarried\tmoves=1\t', out[-3000:])
        print([l for l in out.splitlines() if l.startswith('PIN')][0])

    def test_stale_generations_and_unreadable_metadata_do_not_move_profiles(self):
        for accounts, owners in (('8', '1'), ('7', '2'), ('7', '1')):
            volume = self.copy(self.base, f'stale-{accounts}-{owners}.img')
            # The last case is an unsealed legacy request on a managed disk.
            env = {} if (accounts, owners) == ('7', '1') else dict(NLX_ACCOUNTS='7', NLX_OWNERS='1')
            self.tool('request', volume, 1, env=env)
            result, out = self.boot(volume, NLX_ACCOUNTS=accounts, NLX_OWNERS=owners)
            self.assertEqual((result['error'], result['result'], result['layout']), (0, 3, 0), out)
            self.assertIn(b'blocker=17\n', migrate._read(volume, '/System/Update/MIGRATE.BAD'))
            self.assertEqual(visible(migrate.scan(volume)), visible(self.original))
        volume = self.copy(self.requested, 'generation-error.img')
        result, out = self.boot(volume, NLX_GENERATION_ERROR='1', NLX_EXPECT_ERROR='1')
        self.assertNotEqual(result['error'], 0, out)
        self.assertEqual(visible(migrate.scan(volume)), visible(self.original))

    def test_move_into_an_earlier_rule_source_matches_the_stateless_planner(self):
        volume = self.copy(self.requested, 'earlier-rule.img')
        # Remove a bundled entry, then put it inside Program Files. Its move
        # into Programs must be visited even though Programs left first.
        base.run('mdeltree', '-i', volume, '::/Programs/terminal')
        base.run('mmd', '-i', volume, '::/Program Files/terminal')
        data = self.work / 'earlier-data'
        data.write_text('earlier rule source')
        base.run('mcopy', '-i', volume, data, '::/Program Files/terminal/readme.txt')
        result, out = self.boot(volume, NLX_ORACLE='1')
        self.assertEqual((result['error'], result['result'], result['layout']), (0, 1, 1), out)
        self.assertEqual(migrate._read(volume, '/CiukiOS/System/Applications/terminal/readme.txt'), b'earlier rule source')

    @unittest.skipUnless(os.environ.get('NLX_SCALE'), 'opt-in installed-tree scale measurement')
    def test_index_cost_scales_with_installed_entries(self):
        measured = []
        for scale in (1, 3):
            volume = self.copy(self.requested, f'scale-{scale}.img')
            stage = self.work / f'scale-files-{scale}'
            # Same shapes as the executor handoff: 270-file DOS game dirs,
            # 1,220-file Windows game dirs and a 700-file SYSTEM directory.
            for parent, count, files in (('Games', 20 * scale, 270), ('WinGames', 7 * scale, 1220),
                                         ('SystemFiles', scale, 700)):
                directory = stage / parent
                for game in range(count):
                    target = directory / f'g{game:03d}'
                    target.mkdir(parents=True)
                    for index in range(files):
                        (target / f'f{index:04d}.dat').write_bytes(b'installed data')
                destination = {'Games': '/', 'WinGames': '/Program Files', 'SystemFiles': '/Windows/SYSTEM'}[parent]
                for target in sorted(directory.iterdir()):
                    base.run('mcopy', '-s', '-i', volume, target, '::' + destination + '/')
            began = time.monotonic()
            result, out = self.boot(volume)
            elapsed = time.monotonic() - began
            self.assertEqual((result['error'], result['result'], result['layout']), (0, 1, 1), out)
            stats = [tuple(map(int, row)) for row in re.findall(r'planner index: entries=(\d+) scans=(\d+) lookups=(\d+)', out)]
            self.assertEqual(len(stats), 2, out)
            entries = sum(row[0] for row in stats)
            scans = sum(row[1] for row in stats)
            lookups = sum(row[2] for row in stats)
            measured.append((entries, scans, lookups, elapsed))
            physical_entries = len(self.original) + scale * (20 * 271 + 7 * 1221 + 701)
            print(f'SCALE factor={scale} physical_entries={physical_entries} indexed_entries={entries} scans={scans} '
                  f'lookups={lookups} executor_ms={result["executor_ms"]} wall={elapsed:.3f}s', flush=True)
            # One representative of every large physical subtree keeps bytes.
            for path in ('/g000/f0000.dat', '/Programs/g000/f0000.dat',
                         '/CiukiOS/System/Compat/Windows/SYSTEM/g000/f0000.dat'):
                self.assertEqual(migrate._read(volume, path), b'installed data')
        self.assertLess(measured[1][2], 4 * measured[0][2])
        self.assertLess(measured[1][1], 4 * measured[0][1])

    def test_migration_reaches_the_host_planners_tree(self):
        volume = self.migrated('forward.img')
        reference = self.copy(self.base, 'host.img')
        self.assertTrue(migrate.migrate(reference, base.ACCOUNTS, base.BUNDLED, self.work / 'marker.tmp'))
        fold = lambda entries: sorted((p.casefold(), d) for p, d in entries)
        self.assertEqual(fold(visible(migrate.scan(volume))), fold(visible(migrate.scan(reference))))
        for path in base.FILES:  # every byte where the host planner put it
            if path == '/System/Rollback/System/VMM.ELF':
                continue  # set aside, checked below
            target = migrate.Plan([(path, False)], base.ACCOUNTS, base.BUNDLED).target(path)
            self.assertEqual(migrate._read(volume, target), path.encode(), path)
        rows = lambda data: sorted(l.casefold() for l in data.decode().splitlines())
        self.assertEqual(rows(migrate._read(volume, migrate.image.MARKER)), rows(migrate._read(reference, migrate.image.MARKER)))
        self.assertIsNone(migrate._read(volume, '/System/Rollback/System/VMM.ELF'))  # no loader can start the old kernel
        self.assertEqual(migrate._read(volume, '/System/Rollback/System/VMM.NLM'), b'/System/Rollback/System/VMM.ELF')
        self.assertIsNone(migrate._read(volume, '/System/Update/MIGRATE.REQ'))
        # A further start changes nothing; the journal stays for the inverse.
        again, _ = self.boot(volume)
        self.assertEqual((again['error'], again['result'], again['layout'], again['rebinds']), (0, 0, 1, 0))
        self.assertEqual(hashlib.sha256(self.other.read_bytes()).hexdigest(), self.other_sha)

    def test_rollback_returns_the_installed_tree_and_the_data_written_after(self):
        volume = self.migrated('undo.img')
        new = self.work / 'new'
        new.write_text('saved after the migration')
        after = {'/CiukiOS/Users/CiukiUser/Documents/Saves/DOOM/DOOMSAV1.DSG': '/Windows/Profiles/u000003e9/Documents/Saves/DOOM/DOOMSAV1.DSG',
                 '/CiukiOS/Users/CiukiUser/Desktop/New after trial.txt': '/Windows/Profiles/u000003e9/Documents/Desktop/New after trial.txt',
                 '/CiukiOS/Users/CiukiUser/Documents/letter.txt': '/Windows/Profiles/u000003e9/Documents/letter.txt',
                 '/CiukiOS/Users/CiukiUser/AppData/Local/cache.bin': '/Windows/Profiles/u000003e9/Local Settings/Application Data/cache.bin',
                 '/CiukiOS/Users/Guest/top.txt': '/Windows/Profiles/u000001f5/top.txt',
                 '/CiukiOS/Shared/Desktop/Everyone.lnk': '/Windows/Desktop/Everyone.lnk',  # the folder itself came from there
                 '/CiukiOS/System/Settings/new.cfg': '/System/Settings/new.cfg',
                 '/Programs/Quake III Arena/baseq3/q3config.cfg': '/Program Files/Quake III Arena/baseq3/q3config.cfg'}
        for path in after:
            base.run('mcopy', '-i', volume, new, '::' + path)
        base.run('mmd', '-i', volume, '::/CiukiOS/Users/CiukiUser/Documents/New Folder')
        base.run('mcopy', '-i', volume, new, '::/CiukiOS/Users/CiukiUser/Documents/New Folder/inside.txt')
        base.run('mdel', '-i', volume, '::/CiukiOS/Users/Guest/Documents/notes.txt')  # deleted during the trial: stays deleted
        self.assertIn('TRIAL\t1', self.tool('request', volume, 2))
        result, out = self.boot(volume)
        self.assertEqual((result['error'], result['result'], result['user'], result['layout'], result['unbinds']), (0, 2, 1, 0, 1), out)
        listing = visible(migrate.scan(volume))
        expected = set(visible(self.original)) | {(p, False) for p in after.values()}
        expected |= {('/Windows/Profiles/u000003e9/Documents/New Folder', True), ('/Windows/Profiles/u000003e9/Documents/New Folder/inside.txt', False)}
        expected.discard(('/Windows/Profiles/u000001f5/Documents/notes.txt', False))
        self.assertEqual(sorted(set(listing) ^ expected), [])
        for path in after.values():
            self.assertEqual(migrate._read(volume, path), b'saved after the migration', path)
        for path in base.FILES:
            if path != '/Windows/Profiles/u000001f5/Documents/notes.txt':
                self.assertEqual(migrate._read(volume, path), path.encode(), path)
        update = [p for p, _ in migrate.scan(volume) if p.casefold().startswith('/system/update/')]
        self.assertEqual(update, ['/System/Update/NATIVE.OLD'], update)  # journal, run record, request and park are gone
        self.assertIn(b'view\t/Windows/Profiles/u000003e9\t/CiukiOS/Users/CiukiUser\n', migrate._read(volume, '/System/Update/NATIVE.OLD'))
        self.assertEqual(migrate._read(volume, '/System/Rollback/System/VMM.ELF'), b'/System/Rollback/System/VMM.ELF')
        # The volume can migrate again.
        self.tool('request', volume, 1)
        result, _ = self.boot(volume)
        self.assertEqual((result['error'], result['result'], result['layout']), (0, 1, 1))

    def test_blocker_refuses_before_any_move(self):
        volume = self.copy(self.requested, 'blocked.img')
        extra = self.work / 'extra'
        extra.write_text('x')
        base.run('mcopy', '-i', volume, extra, '::/Windows/Desktop/Welcome.lnk')
        before = sorted(migrate.scan(volume))
        result, _ = self.boot(volume)
        self.assertEqual((result['error'], result['result'], result['layout'], result['withheld']), (0, 3, 0, 0))
        self.assertIn(b'blocker=01\n', migrate._read(volume, '/System/Update/MIGRATE.BAD'))
        self.assertIsNone(migrate._read(volume, '/System/Update/MIGRATE.REQ'))
        left = sorted(e for e in migrate.scan(volume) if e[0] != '/System/Update/MIGRATE.BAD')
        self.assertEqual(left, [e for e in before if e[0] != '/System/Update/MIGRATE.REQ'])
        again, _ = self.boot(volume)
        self.assertEqual((again['error'], again['result'], again['layout']), (0, 0, 0))

    def test_refused_owner_rebind_is_undone_automatically(self):
        volume = self.copy(self.requested, 'refused.img')
        result, out = self.boot(volume, NLX_FAIL_REBIND='1')
        self.assertEqual((result['error'], result['result'], result['user'], result['layout'], result['withheld']), (0, 2, 0, 0, 0), out)
        self.assertEqual(visible(migrate.scan(volume)), visible(self.original))
        self.assertIn(b'blocker=18\n', migrate._read(volume, '/System/Update/MIGRATE.BAD'))
        self.assertEqual(migrate._read(volume, '/System/Rollback/System/VMM.ELF'), b'/System/Rollback/System/VMM.ELF')

    def test_other_identity_is_not_resumed(self):
        cut = self.copy(self.requested, 'identity.img')
        subprocess.run([str(self.program), 'boot', str(cut), str(self.accounts)], env=dict(os.environ, NLX_CUT='30000'), capture_output=True)
        # another volume serial: the journal is refused and the volume withheld
        with cut.open('r+b') as stream:
            stream.seek(67)
            serial = stream.read(4)
            stream.seek(67)
            stream.write(bytes([serial[0] ^ 1]) + serial[1:])
            stream.seek(6 * 512 + 67)
            stream.write(bytes([serial[0] ^ 1]) + serial[1:])
        result, out = self.boot(cut, NLX_EXPECT_ERROR='1')
        self.assertNotEqual(result['error'], 0, out)
        self.assertEqual((result['layout'], result['withheld']), (9, 1), out)

    def test_finalization_removes_the_journal_and_keeps_layout_one(self):
        volume = self.migrated('final.img')
        self.tool('request', volume, 3)
        result, out = self.boot(volume)
        self.assertEqual((result['error'], result['result'], result['layout']), (0, 4, 1), out)
        update = sorted(p for p, _ in migrate.scan(volume) if p.casefold().startswith('/system/update/'))
        self.assertEqual(update, ['/System/Update/NATIVE.LAY'])
        self.assertIsNone(migrate._read(volume, '/System/Rollback/System/VMM.NLM'))
        again, _ = self.boot(volume)
        self.assertEqual((again['error'], again['result'], again['layout']), (0, 0, 1))

    def test_every_cut_of_the_rollback_end_resumes(self):
        """Every cut point (no sampling) of the rollback's last phase: unbind, checkpoint OLD,
        the layout-0 selector, the journal's retirement and the cleanup. A start cut between
        the checkpoint OLD and the selector once resumed into an invalid OLD -> ROLLBACK_REQUESTED
        transition (-EINVAL) and withheld the volume forever."""
        volume = self.migrated('undo-end-base.img')
        self.tool('request', volume, 2)
        probe = self.copy(volume, 'undo-end-probe.img')
        result, _ = self.boot(probe)
        self.assertEqual((result['error'], result['result'], result['user']), (0, 2, 1))
        first = max(1, result['events'] - int(os.environ.get('NLX_END_EVENTS', '2500')))
        scratch = self.copy(volume, 'undo-end-cuts.img')
        out = self.tool('matrix', scratch, self.work / 'undo-end-cuts.img.cut', self.accounts, '100000',
                        timeout=4 * 3600, program=self.matrix, env=dict(NLX_FROM=str(first)))
        line = [l for l in out.splitlines() if l.startswith('MATRIX')][-1]
        print('executor rollback end ' + line + f'\tfrom={first}')

    def cuts(self, source, name):
        """Cut points: every barrier, the event after it, every directory, FAT and record-boundary
        write, plus every NLX_STRIDE-th event inside the sequential record payloads (default: none).
        The suite cuts every NLX_SAMPLE-th point (default 5, about 20 minutes per matrix on the
        development host); NLX_SAMPLE=1 cuts all of them (about 70 minutes per matrix)."""
        lines = []
        for shard in selected_shards(self):
            scratch = self.copy(source, name)
            out = self.tool('matrix', scratch, self.work / (name + '.cut'), self.accounts, os.environ.get('NLX_STRIDE', '100000'),
                            timeout=8 * 3600, program=self.matrix,
                            env=dict(NLX_SAMPLE=os.environ.get('NLX_SAMPLE', '5'), **({'NLX_SHARD': shard} if shard else {})))
            line = [l for l in out.splitlines() if l.startswith('MATRIX')][-1]
            fields = dict(f.split('=') for f in line.split('\t')[1:])
            self.assertGreater(int(fields['cuts']), 1000, line)  # structural points found; every NLX_SAMPLE-th was cut
            self.assertGreater(int(fields['verified']), 0, line)  # cuts of this run (of its shard) resumed to the tree
            lines.append(line + (f'\tshard={shard}' if shard else ''))
        return '\n'.join(lines)

    def test_every_cut_of_the_migration_resumes_to_the_same_volume(self):
        print('executor forward ' + self.cuts(self.requested, 'forward-cuts.img'))

    def test_every_cut_of_the_rollback_resumes_to_the_same_volume(self):
        volume = self.migrated('undo-base.img')
        new = self.work / 'new2'
        new.write_text('saved after the migration')
        for path in ('/CiukiOS/Users/CiukiUser/Documents/letter.txt', '/CiukiOS/Users/CiukiUser/Desktop/New after trial.txt',
                     '/CiukiOS/Shared/Desktop/Everyone.lnk'):
            base.run('mcopy', '-i', volume, new, '::' + path)
        self.tool('request', volume, 2)
        print('executor rollback ' + self.cuts(volume, 'undo-cuts.img'))


if __name__ == '__main__':
    unittest.main()

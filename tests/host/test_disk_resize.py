"""fx-accresize: the acc-disk-resize acceptance case (scripts/test/disk_resize.py).

Host evidence only: no QEMU, no image. The recipe, the suite file, the case
validation, the partition-table edit, the kernel record patterns against the
real log formats of src/kernel/fs/storage_resize.c, and the overlay checks on
a small real FAT32 volume (mkfs.fat) behind a stub host.
"""
import contextlib
import copy
import json
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
from pathlib import Path
from unittest.mock import MagicMock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance  # noqa: E402
import disk_resize as dr  # noqa: E402
import resources as res  # noqa: E402

SCRATCH = ROOT / 'build/host/disk-resize'


def mbr(entries):
    out = bytearray(512)
    for i, (start, sectors) in enumerate(entries):
        out[446 + 16 * i:462 + 16 * i] = dr.entry(start, sectors)
    out[510:512] = b'\x55\xaa'
    return bytes(out)


class RecipeTests(unittest.TestCase):
    def test_geometry_is_the_owner_case(self):
        self.assertEqual((dr.D_START, dr.D_NEW_START, dr.C_NEW_SECTORS), (1048576, 2097152, 2095104))
        self.assertEqual(dr.D_NEW_SECTORS // dr.MIB, 3072)
        self.assertEqual(dr.C_NEW_SECTORS // dr.MIB, 1023)       # ~1 GiB
        self.assertGreater(dr.D_SECTORS // dr.D_CLUSTER_SECTORS, 65525)   # a legal FAT32 volume
        self.assertGreater(dr.C_START, 2047)                    # the resize header sector stays in the MBR gap

    def test_suite_file_equals_the_recipe(self):
        suite = json.loads((ROOT / dr.SUITE).read_text())
        self.assertEqual(suite['cases'], [dr.case_recipe()])
        self.assertTrue(suite['acceptance'])

    def test_case_validates_and_refuses_edits(self):
        case = dr.case_recipe()
        self.assertEqual(acceptance.validate_case(case, ROOT), acceptance.KIND)
        for key, value in (('disk_resize', False), ('timeout', 600), ('profile', 'qemu-e500'), ('resets', 0),
                           ('steps', case['steps'][:-1]), ('forbid', [])):
            changed = copy.deepcopy(case)
            changed[key] = value
            with self.subTest(key=key), self.assertRaises(res.Refusal):
                acceptance.validate_case(changed, ROOT)
        extra = copy.deepcopy(case)
        extra['disk'] = {'files': [{'path': 'C:\\X'}]}
        with self.assertRaises(res.Refusal):
            acceptance.validate_case(extra, ROOT)

    def test_the_three_boots_and_the_ui_order(self):
        names = [s['name'] for s in acceptance.expand_steps(dr.case_recipe()['steps'])]
        order = ['b1-desktop', 'd1-window', 'd1-apply', 'd1-online', 'c1-window', 'c1-apply', 'c1-scheduled',
                 'c1-reset', 'b2-desktop', 'b2-startup', 'b2-restart', 'b2-power', 'b2-reset',
                 'b3-loader', 'b3-kernel', 'b3-desktop', 'b3-volume', 'b3-quiet', 'b3-shutdown', 'b3-power', 'b3-off']
        positions = [names.index(n) for n in order]
        self.assertEqual(positions, sorted(positions))
        self.assertEqual(len(set(names)), len(names))
        # fx-ldrresize: the third start is the first whose loader reads the grown C:.
        self.assertEqual(dr.case_recipe()['resets'], 2)
        self.assertIn('resized-boot', dr.case_recipe()['items']['18'])

    def test_third_start_records(self):
        case = dr.case_recipe()
        steps = {s['name']: s for s in acceptance.expand_steps(case['steps'])}
        assertions = {a['name']: a for a in case['assertions']}
        self.assertRegex('[loader] stage=handoff completed=1 stalled=0 failed=0', assertions['third-start-loader']['pattern'])
        self.assertRegex('[storage] free_count clusters=261357 free=184599 elapsed_ms=177 source=background',
                         steps['b3-volume']['wait'])
        self.assertRegex('[resize] start-up disk=0 state=1: running the scheduled resize', steps['b3-volume']['fail'])
        for fatal in ('L:FAT32', 'L:DISK', 'L:NO_VMM', 'L:ELF_RAM', 'L:LAYOUT_RECOVERY'):
            self.assertTrue(any(re.search(p, fatal) for p in case['forbid']), fatal)
        for fine in ('L:SELECT_ERROR', 'L:STARTUP=1', 'L:ROLLBACK', 'SELECT_READY'):
            self.assertFalse(any(re.search(p, fine) for p in case['forbid']), fine)

    def test_typed_values(self):
        steps = {s['name']: s for s in dr.case_recipe()['steps'] if 'name' in s}
        texts = lambda name: [a['text'] for a in steps[name]['actions'] if 'text' in a]
        self.assertEqual(texts('d1-apply'), ['512', '3072'])
        self.assertEqual(texts('c1-apply'), ['1023'])

    def test_patterns_match_the_kernel_records(self):
        steps = {s['name']: s for s in acceptance.expand_steps(dr.case_recipe()['steps'])}
        online = '[resize] online disk=0 result=0 state=0 replayed=0 held=12 journal=3 records=9 runs=1 reason=none'
        self.assertRegex(online, steps['d1-online']['wait'])
        scheduled = '[resize] scheduled disk=0 2048+1046528 -> 2048+2095104 result=0'
        self.assertRegex(scheduled, steps['c1-scheduled']['wait'])
        startup = ['[resize] start-up disk=0 state=1: running the scheduled resize',
                   '[resize] start-up disk=0 result=0 state=0 replayed=0 held=4 journal=2 records=7 runs=1 reason=none']
        for pattern, line in zip(steps['b2-startup']['wait'], startup):
            self.assertRegex(line, pattern)
        for bad in ('[resize] online disk=0 result=-16 state=0 replayed=0 held=0 journal=0 records=0 runs=0 reason=busy',
                    '[resize] scheduled disk=0 2048+1046528 -> 2048+2095104 result=0'):
            self.assertTrue(any(re.search(p, bad) for p in steps['d1-online']['fail']))
        census = '[storage] free_count clusters=917504 free=917000 elapsed_ms=4000 source=background'
        self.assertRegex(census, steps['b1-census']['wait'])
        self.assertTrue(any(re.search(p, '[resize] online disk=0 result=-5 x') for p in dr.case_recipe()['forbid']))
        self.assertFalse(any(re.search(p, online) for p in dr.case_recipe()['forbid']))


class FixtureTests(unittest.TestCase):
    def test_content_is_deterministic_and_sized(self):
        for _, size, seed in dr.C_FILES + dr.D_FILES:
            self.assertEqual(len(dr.content(seed, min(size, 100000))), min(size, 100000))
        self.assertEqual(dr.content('c1', 4097), dr.content('c1', 4097))
        self.assertNotEqual(dr.content('c1', 64), dr.content('c2', 64))
        files = dr.expected_files()
        self.assertEqual({k: len(v) for k, v in files.items()}, {'C': 3, 'D': 3})
        self.assertEqual(len({sha for rows in files.values() for _, _, sha in rows}), 6)

    def test_partition_table_edit(self):
        canonical = mbr([(dr.C_START, dr.C_SECTORS)])
        edited = dr.with_partition_two(canonical)
        table = dr.parse_table(edited)
        self.assertEqual(table[0], dr.parse_table(canonical)[0])
        self.assertEqual(table[1], (0, 0x0c, dr.D_START, dr.D_SECTORS))
        self.assertEqual(edited[:446], canonical[:446])
        self.assertEqual(edited[446 + 32:], canonical[446 + 32:])
        self.assertEqual(table[2][1:], (0, 0, 0))
        with self.assertRaises(res.Refusal):
            dr.with_partition_two(edited)                       # already has partition 2
        with self.assertRaises(res.Refusal):
            dr.with_partition_two(mbr([(4096, dr.C_SECTORS)]))  # not the canonical C:
        with self.assertRaises(res.Refusal):
            dr.parse_table(b'\0' * 512)

    def test_staging_refuses_a_foreign_overlay(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            run = Path(temp) / 'run'
            run.mkdir()
            other = Path(temp) / 'other.qcow2'
            other.write_bytes(b'x')
            with self.assertRaises(res.Refusal):
                dr.stage(MagicMock(), dr.case_recipe(), Path(temp) / 'img', other, run, ROOT)


@unittest.skipUnless(all(shutil.which(t) for t in ('mkfs.fat', 'fsck.fat', 'mcopy', 'mtype')), 'mtools/dosfstools absent')
class VerifyTests(unittest.TestCase):
    """verify() on small real FAT32 volumes (65525 clusters of 512 bytes) behind a stub host."""

    SECTORS = 70000

    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH)
        self.dir = Path(self.temp.name)
        self.addCleanup(self.temp.cleanup)
        self.start = {'c': 2048, 'd': 2048 + self.SECTORS}
        self.volumes = {}
        files = dr.expected_files()
        for key, drive in (('c', 'C'), ('d', 'D')):
            path = self.dir / (key + '.img')
            subprocess.run(['truncate', '-s', str(self.SECTORS * 512), str(path)], check=True)
            subprocess.run(['mkfs.fat', '-F', '32', '-s', '1', '-h', str(self.start[key]), str(path)],
                           check=True, capture_output=True)
            self.volumes[key] = path
        # one tiny planted file per drive, hashed like the fixture would
        self.fixture = {'files': {}, 'expected_after': {'c': {'start': self.start['c'], 'sectors': self.SECTORS},
                                                        'd': {'start': self.start['d'], 'sectors': self.SECTORS}}}
        for key, drive, folder in (('c', 'C', 'TESTS'), ('d', 'D', 'RESIZE')):
            data = dr.content(key, 700)
            source = self.dir / ('src-' + key)
            source.write_bytes(data)
            env = {'MTOOLS_SKIP_CHECK': '1', 'PATH': '/usr/bin:/bin'}
            subprocess.run(['mmd', '-i', str(self.volumes[key]), '::/' + folder], check=True, env=env)
            subprocess.run(['mcopy', '-i', str(self.volumes[key]), str(source), '::/%s/F.BIN' % folder], check=True, env=env)
            import hashlib
            self.fixture['files'][drive] = [('/%s/F.BIN' % folder, 700, hashlib.sha256(data).hexdigest())]

    def host(self, table, sha_override=None, fsck=0):
        host = MagicMock()
        host.overlay_read.return_value = table
        which = iter(['c', 'd'])

        @contextlib.contextmanager
        def export(overlay, directory, offset, size):
            yield self.volumes[next(which)]
        host.export_readonly.side_effect = export

        def digest(volume, directory, path):
            r = subprocess.run(['mtype', '-i', str(volume), '::' + path], capture_output=True,
                               env={'MTOOLS_SKIP_CHECK': '1', 'PATH': '/usr/bin:/bin'})
            import hashlib
            return {'size': len(r.stdout), 'sha256': sha_override or hashlib.sha256(r.stdout).hexdigest()}
        host.file_digest.side_effect = digest
        host.checker.return_value = {'returncode': fsck, 'output': 'fsck output'}
        return host

    def table(self):
        return mbr([(self.start['c'], self.SECTORS), (self.start['d'], self.SECTORS)])

    def verify(self, host):
        import native_paths
        with unittest.mock.patch.object(native_paths, 'detect', return_value=MagicMock(physical=lambda p: p)):
            return dr.verify(host, dr.case_recipe(), self.dir / 'run.qcow2', self.dir, self.fixture)

    def test_a_good_overlay_passes(self):
        row = self.verify(self.host(self.table()))
        self.assertEqual(row['status'], 'pass', row.get('error'))
        self.assertEqual(row['resize']['C']['total_sectors'], 69984)   # mkfs.fat rounds down
        self.assertTrue(all(f['match'] for f in row['files']))
        self.assertEqual(len(row['files']), 6)   # fsck, BPB, 1 file per drive

    def test_wrong_table_changed_file_and_fsck_failure_fail(self):
        wrong = mbr([(self.start['c'], self.SECTORS), (self.start['d'] + 2048, self.SECTORS)])
        self.assertEqual(self.verify(self.host(wrong))['status'], 'fail')
        self.assertEqual(self.verify(self.host(self.table(), sha_override='0' * 64))['status'], 'fail')
        self.assertEqual(self.verify(self.host(self.table(), fsck=1))['status'], 'fail')

    def test_bpb(self):
        with self.volumes['c'].open('rb') as stream:
            per, spc, hidden, total, fat32 = dr.bpb(stream.read(512))
        self.assertEqual((per, spc, hidden, total, fat32), (512, 1, self.start['c'], 69984, True))
        with self.assertRaises(ValueError):
            dr.bpb(b'\0' * 512)

    def test_failed_row(self):
        row = dr.failed('boom')
        self.assertEqual((row['status'], row['check']), ('fail', dr.CHECK))


if __name__ == '__main__':
    unittest.main()

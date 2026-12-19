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
        self.assertEqual(suite['cases'], [dr.case_recipe(), dr.extend_recipe()])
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
        # fx-extendacc: since upd12o a clean FAT32 mount trusts FSInfo and no background census record follows.
        self.assertRegex('[storage] clean_mount clusters=261357 free=184599 source=fsinfo', steps['b3-volume']['wait'])
        self.assertNotRegex('[storage] free_count clusters=261357 free=184599 elapsed_ms=177 source=background',
                            steps['b3-volume']['wait'])
        for bad in ('[resize] start-up disk=0 state=1: running the scheduled resize',
                    '[storage] clean_mount clusters=261357 free=261357 source=counting'):
            self.assertTrue(any(re.match(p, bad) for p in steps['b3-volume']['fail']), bad)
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
        self.assertRegex(census, steps['b1-census']['wait'])        # a data volume counted in the background
        self.assertRegex('[storage] clean_mount clusters=917504 free=917000 source=fsinfo', steps['b1-census']['wait'])
        self.assertNotRegex('[storage] clean_mount clusters=917504 free=917504 source=counting', steps['b1-census']['wait'])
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


# ---- fx-accextend: acc-disk-extend-big ---------------------------------------------------------

class ExtendRecipeTests(unittest.TestCase):
    def test_geometry_is_the_trial_machine(self):
        self.assertEqual(dr.EXT_C_SECTORS, 20527104)                       # DISKPART: 10023 MB at 1 MiB
        self.assertEqual(dr.EXT_C_SECTORS // dr.MIB, 10023)
        self.assertEqual(dr.EXT_DISK_SECTORS, 134217728)                   # 64 GiB
        self.assertEqual(dr.EXT_C_NEW_SECTORS, dr.EXT_DISK_SECTORS - dr.C_START)
        self.assertGreater(dr.EXT_DISK_SECTORS, dr.EXT_C_NEW_SECTORS)
        self.assertGreater(dr.C_START, 2047)                               # the resize header stays in the MBR gap
        self.assertLess(dr.EXT_DISK_SECTORS, 0x10000000)                   # under the LBA28 bound the resizer enforces
        # the canonical C: (2048+1046528) grows to 2048+20527104: the same extent as the machine's
        self.assertLess(dr.C_SECTORS, dr.EXT_C_SECTORS)

    def test_suite_has_both_cases_and_validates(self):
        suite = json.loads((ROOT / dr.SUITE).read_text())
        self.assertEqual([c['id'] for c in suite['cases']], [dr.CASE_ID, dr.EXT_CASE_ID])
        case = dr.extend_recipe()
        self.assertEqual(acceptance.validate_case(case, ROOT), acceptance.KIND)
        self.assertEqual((case['profile'], case['resets'], case['item']), ('qemu-t23', 2, 18))
        for key, value in (('disk_resize', False), ('timeout', 600), ('profile', 'qemu-e500'), ('resets', 1),
                           ('steps', case['steps'][:-1]), ('forbid', []), ('id', 'acc-disk-extend-small')):
            changed = copy.deepcopy(case)
            changed[key] = value
            with self.subTest(key=key), self.assertRaises(res.Refusal):
                acceptance.validate_case(changed, ROOT)
        extra = copy.deepcopy(case)
        extra['disk'] = {'files': [{'path': 'C:\\X'}]}
        with self.assertRaises(res.Refusal):
            acceptance.validate_case(extra, ROOT)
        # the two recipes never accept each other's id
        mixed = dr.case_recipe()
        mixed['id'] = dr.EXT_CASE_ID
        with self.assertRaises(res.Refusal):
            acceptance.validate_case(mixed, ROOT)

    def test_the_operation_is_the_machines_diskpart_sequence(self):
        steps = {s['name']: s for s in dr.extend_recipe()['steps'] if 'name' in s}
        texts = lambda name: [a['text'] for a in steps[name]['actions'] if 'text' in a]
        self.assertEqual(texts('x1-type'), ['terminal'])
        self.assertEqual(texts('x1-diskpart'), ['diskpart'])
        self.assertEqual(texts('x1-select'), ['select volume c'])
        self.assertEqual(texts('x1-extend'), ['extend'])
        self.assertEqual(texts('x1-exit'), ['exit'])
        self.assertEqual(texts('x2-diskfree'), ['fsutil volume diskfree c:', 'diskpart', 'list volume', 'exit'])
        names = [s['name'] for s in acceptance.expand_steps(dr.extend_recipe()['steps'])]
        order = ['b1-desktop', 'x1-window', 'x1-diskpart', 'x1-select', 'x1-extend', 'x1-scheduled', 'x1-exit',
                 'x1-restart', 'x1-reset', 'b2-desktop', 'b2-startup', 'b2-restart', 'b2-reset', 'b3-loader',
                 'b3-kernel', 'b3-desktop', 'b3-volume', 'b3-quiet', 'x2-window', 'x2-diskfree', 'b3-shutdown', 'b3-off']
        positions = [names.index(n) for n in order]
        self.assertEqual(positions, sorted(positions))
        self.assertEqual(len(set(names)), len(names))

    def test_patterns_match_the_kernel_records(self):
        steps = {s['name']: s for s in acceptance.expand_steps(dr.extend_recipe()['steps'])}
        scheduled = '[resize] scheduled disk=0 2048+20527104 -> 2048+134215680 result=0'
        self.assertRegex(scheduled, steps['x1-scheduled']['wait'])
        self.assertTrue(re.search(steps['x1-scheduled']['fail'], '[resize] scheduled disk=0 2048+20527104 -> 2048+134215680 result=-28'))
        # The record of storage_resize.c log_result (fx-accextend): the fields precede the reason.
        source = (ROOT / 'src/kernel/fs/storage_resize.c').read_text()
        self.assertIn('runs=%u "\n                   "elapsed_ms=%u peak_kib=%u low_free_kib=%u reason=%s"', source)
        startup = ['[resize] start-up disk=0 state=1: running the scheduled resize',
                   '[resize] start-up disk=0 result=0 state=1 replayed=0 held=218628 journal=218721 records=2952 runs=1 '
                   'elapsed_ms=106743 peak_kib=216831 low_free_kib=299696 reason=none']
        for pattern, line in zip(steps['b2-startup']['wait'], startup):
            self.assertRegex(line, pattern)
        match = re.search(steps['b2-startup']['wait'][1], startup[1])
        self.assertEqual((match['x_held'], match['x_journal'], match['x_runs'], match['x_resize_ms'], match['x_peak_kib'],
                          match['x_low_kib']), ('218628', '218721', '1', '106743', '216831', '299696'))
        self.assertTrue(re.search(steps['b2-startup']['fail'], '[resize] start-up disk=0 result=-28 state=1 replayed=0 held=0 '
                                  'journal=0 records=0 runs=0 elapsed_ms=3 peak_kib=0 low_free_kib=0 reason=not enough free space'))
        # fx-extendacc: the records of image aa926f0b (upd12o): C: mounted on FSInfo before and after the
        # extension; the background census record no longer follows a clean mount.
        grown = '[storage] clean_mount clusters=16744203 free=16510781 source=fsinfo'
        match = re.match(steps['b3-volume']['wait'], grown)
        self.assertEqual((match['b3_clusters'], match['b3_free']), ('16744203', '16510781'))
        match = re.match(steps['b1-mount']['wait'], '[storage] clean_mount clusters=2560860 free=2331991 source=fsinfo')
        self.assertEqual((match['b1_clusters'], match['b1_free']), ('2560860', '2331991'))
        census = '[storage] free_count clusters=16744203 free=16503672 elapsed_ms=21000 source=background'
        self.assertNotRegex(census, steps['b3-volume']['wait'])
        counting = '[storage] clean_mount clusters=16744203 free=16744203 source=counting'
        self.assertNotRegex(counting, steps['b3-volume']['wait'])
        self.assertTrue(any(re.match(p, counting) for p in steps['b3-volume']['fail']))
        self.assertRegex(counting, steps['b1-mount']['fail'])
        self.assertTrue(steps['b1-mount'].get('required', True))
        # The kernel's own format string (src/kernel/fs/fat.c fat_trust_clean).
        fat = (ROOT / 'src/kernel/fs/fat.c').read_text()
        self.assertIn('"[storage] clean_mount clusters=%u free=%u source=%s"', fat)
        self.assertIn('v->free_unknown ? "counting" : "fsinfo"', fat)
        forbid = dr.extend_recipe()['forbid']
        for bad in ('[owner] store unavailable volume=0000 fresh=0 error=-5; volume stays unmanaged', 'L:FAT32',
                    '[resize] start-up disk=0 result=-12 state=1'):
            self.assertTrue(any(re.search(p, bad) for p in forbid), bad)
        self.assertFalse(any(re.search(p, startup[1]) for p in forbid))

    def test_kernel_records_the_guest_parser_reads(self):
        text = '\n'.join(['[mm] usable RAM 523260 KiB, free DMA 2203 pages, free NORMAL 126816 pages',
                          '[resize] start-up disk=0 result=0 state=1 replayed=0 held=1 journal=2 records=3 runs=1 elapsed_ms=4 peak_kib=5 low_free_kib=6 reason=none',
                          '[storage] system volume settle drive=C pending=0 mode=rw steps=40 ms=9000 log_dir=0',
                          '[storage] clean_mount clusters=16744203 free=16510819 source=fsinfo',
                          '[storage] clean_mount clusters=16744203 free=16510781 source=fsinfo'])
        text = '[storage] clean_mount clusters=2560860 free=2331991 source=fsinfo\n' + text
        with tempfile.TemporaryDirectory(dir=SCRATCH if SCRATCH.is_dir() else None) as temp:
            (Path(temp) / 'serial.log').write_text(text + '\n')
            records = dr.guest_records(temp)
            self.assertEqual(records['startup'], [('0', '0', '1', '2', '3', '1', '4', '5', '6')])
            self.assertEqual(records['mount_before'], [('2560860', '2331991', 'fsinfo')])
            self.assertEqual(records['mount_after'], [('16744203', '16510819', 'fsinfo'), ('16744203', '16510781', 'fsinfo')])
            self.assertEqual(len(records['mount']), 3)
            self.assertEqual(records['settle'], [('0', 'rw', '40', '9000')])
            self.assertEqual(records['memory'], [('523260', '2203', '126816')])
            self.assertEqual(dr.guest_records(Path(temp) / 'absent'), {})


class ExtendPlanTests(unittest.TestCase):
    def test_plan_is_deterministic_and_the_machines_size(self):
        plan = dr.extend_plan()
        self.assertEqual(plan, dr.extend_plan())
        kinds = {}
        for f in plan['files']:
            kinds[f['kind']] = kinds.get(f['kind'], 0) + 1
        self.assertEqual((kinds['anchor'], kinds['frag'], kinds['bulk']), (600, 120, 1900))
        self.assertEqual(len(plan['kept']), 2620)
        self.assertEqual(len(plan['dirs']), 380)
        mib = sum(f['size'] for f in plan['kept']) >> 20
        self.assertTrue(500 <= mib <= 650, mib)       # on top of the image's ~370 MiB: ~930 MB in all
        self.assertGreaterEqual(sum(f['size'] for f in plan['files'] if f['kind'] == 'spacer'),
                                1.2 * sum(f['size'] for f in plan['files'] if f['kind'] == 'frag'))
        # one tree: unique paths, folders before their children, a 15-level chain, the fragmented files at its end
        paths = [f['path'].casefold() for f in plan['files']]
        self.assertEqual(len(set(paths)), len(paths))
        seen = set()
        for d in plan['dirs']:
            self.assertTrue('/' not in d or d.rsplit('/', 1)[0] in seen, d)
            seen.add(d)
        self.assertEqual(max(d.count('/') for d in plan['dirs']), 14)
        self.assertEqual(dr.EXT_LEAF.count('/'), 14)
        self.assertTrue(all(f['path'].startswith(dr.EXT_LEAF + '/') for f in plan['files'] if f['kind'] == 'frag'))
        for f in plan['files']:
            parent = f['path'].rsplit('/', 1)[0]
            self.assertIn(parent, plan['dirs'])
        # spacers and anchors interleave in the copy order
        order = [f['kind'] for f in plan['anchor_order']]
        self.assertEqual(order[0], 'anchor')
        self.assertEqual(sorted(set(order)), ['anchor', 'spacer'])
        self.assertLess(max(len(list(g)) for g in _runs(order)), 12)
        # the content generator is pinned: a change would orphan every recorded hash
        self.assertEqual(hashlib_sha(dr.ext_content('ext:ANCHOR/A0000.BIN', 5000)),
                         '6d533acd1f9a0fc0f8410d6f0649741bd608b22427271ecc53992cceefbdddae')
        self.assertEqual(dr.ext_content('x', 0), b'')

    def test_scale_shrinks_the_plan(self):
        small = dr.extend_plan(0.05)
        self.assertLess(len(small['kept']), 200)
        self.assertGreaterEqual(len(small['dirs']), 16)
        self.assertEqual(small, dr.extend_plan(0.05))


def _runs(items):
    import itertools
    return (g for _, g in itertools.groupby(items))


def hashlib_sha(data):
    import hashlib
    return hashlib.sha256(data).hexdigest()


TOOLS = ('mkfs.fat', 'fsck.fat', 'mcopy', 'mdel', 'mmd', 'mdir')


@unittest.skipUnless(all(shutil.which(t) for t in TOOLS), 'mtools/dosfstools absent')
class ExtendVolumeTests(unittest.TestCase):
    """The plant, the walk and the verification on a real 300 MiB FAT32 volume (4 KiB clusters,
    160 reserved sectors) at a twentieth of the machine's size."""

    START = 2048
    SECTORS = 300 * dr.MIB

    @classmethod
    def setUpClass(cls):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(dir=SCRATCH)
        cls.dir = Path(cls.temp.name)
        cls.volume = cls.dir / 'c.img'
        subprocess.run(['truncate', '-s', str(cls.SECTORS * 512), str(cls.volume)], check=True)
        subprocess.run(['mkfs.fat', '--invariant', '-F', '32', '-s', '8', '-R', '160', '-h', str(cls.START), '-n', 'CIUKIOS',
                        str(cls.volume)], check=True, capture_output=True)
        cls.plan = dr.extend_plan(0.05)
        dr.write_extend_sources(cls.dir, cls.plan)
        cls.expected = dr.extend_expected(cls.plan)
        cls.planted = dr.plant_extend(str(cls.volume), cls.dir, cls.plan, dr.EXT_ROOT)
        for tree in ('ext-anchor', 'ext-frag', 'ext-bulk'):
            shutil.rmtree(cls.dir / tree)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def walk(self):
        with self.volume.open('rb') as stream:
            return dr.walk_planted(stream, dr.EXT_ROOT)

    def test_planted_tree_is_clean_complete_and_fragmented(self):
        subprocess.run(['fsck.fat', '-n', str(self.volume)], check=True, capture_output=True)
        found = self.walk()
        self.assertEqual(dr.compare_planted(found, self.expected), [])
        self.assertEqual(self.planted['files'], len(self.plan['kept']))
        self.assertEqual(sum(1 for r in found.values() if r[3]), len(self.plan['dirs']))
        self.assertGreaterEqual(dr.fragmented(found), len([f for f in self.plan['kept'] if f['kind'] == 'frag']) // 2)
        frag = [found[f['path']] for f in self.plan['kept'] if f['kind'] == 'frag']
        self.assertTrue(any(r[2] > 1 for r in frag))
        deleted = [f for f in self.plan['files'] if f['kind'] == 'spacer']
        self.assertFalse(any(f['path'] in found for f in deleted), 'spacers are deleted again')

    def test_free_space_keeps_holes(self):
        with self.volume.open('rb') as stream:
            runs = dr.free_runs(stream)
            census = dr.fat_census(stream)
        self.assertEqual(sum(length for _, length in runs), census['free'])
        self.assertGreaterEqual(len(runs), 1)
        self.assertEqual((census['cluster_sectors'], census['reserved'], census['hidden']), (8, 160, self.START))

    def test_the_comparison_names_what_differs(self):
        found = self.walk()
        wrong = list(self.expected)
        wrong[0] = (wrong[0][0], wrong[0][1], '0' * 64)
        self.assertEqual(dr.compare_planted(found, wrong), ['differs ' + wrong[0][0][len(dr.EXT_ROOT) + 1:]])
        self.assertEqual(dr.compare_planted(found, self.expected[1:])[0][:20], '1 unplanned files, e')
        missing = self.expected + [(dr.EXT_ROOT + '/NOPE.TXT', 1, '0' * 64)]
        self.assertEqual(dr.compare_planted(found, missing), ['missing NOPE.TXT'])

    def test_reset_free_hint_forgets_the_next_free_cluster(self):
        copy = self.dir / 'hint.img'
        shutil.copyfile(self.volume, copy)
        with copy.open('rb') as stream:
            stream.seek(512 + 492)
            before = struct.unpack('<I', stream.read(4))[0]
        dr.reset_free_hint(str(copy))
        with copy.open('rb') as stream:
            stream.seek(512 + 492)
            self.assertEqual(struct.unpack('<I', stream.read(4))[0], 0xffffffff)
        self.assertNotEqual(before, 0xffffffff)
        blank = self.dir / 'zero.img'
        blank.write_bytes(bytes(4096))
        with self.assertRaises(ValueError):
            dr.reset_free_hint(str(blank))                   # a file that does not hold a FSInfo sector
        copy.unlink()

    def wrong_fsinfo(self):
        """A copy of the volume whose FSI_Free_Count is 612 clusters low (the shape of an unclean stop)."""
        copy = self.dir / 'fsinfo.img'
        if not copy.exists():
            shutil.copyfile(self.volume, copy)
            with copy.open('r+b') as stream:
                info = struct.unpack_from('<H', stream.read(512), 48)[0]
                stream.seek(info * 512 + 488)
                free = struct.unpack('<I', stream.read(4))[0]
                stream.seek(info * 512 + 488)
                stream.write(struct.pack('<I', free - 612))
        return copy

    def test_fsinfo_free_reads_the_count_and_refuses_what_is_no_fsinfo(self):
        with self.volume.open('rb') as stream:
            census = dr.fat_census(stream)
        self.assertEqual(census['fsinfo_free'], census['free'])        # mkfs.fat and mtools keep it exact
        with self.wrong_fsinfo().open('rb') as stream:
            self.assertEqual(dr.fat_census(stream)['fsinfo_free'], census['free'] - 612)
        boot = self.volume.read_bytes()[:512]
        sector = bytes(512)
        self.assertIsNone(dr.fsinfo_free(boot, lambda at, n: sector))   # no signatures
        fat16 = bytearray(boot)
        fat16[22:24] = b'\x10\x00'
        self.assertIsNone(dr.fsinfo_free(bytes(fat16), lambda at, n: self.volume.read_bytes()[at:at + n]))

    # -- verify_extend on this volume behind a stub host ----------------------------------------
    def stub(self, table=None, header=bytes(512), fsck=0, volume=None):
        volume = volume or self.volume
        total = struct.unpack_from('<I', self.volume.read_bytes()[:512], 32)[0]
        host = MagicMock()
        mbr_bytes = table or mbr([(self.START, total)])

        def read(overlay, offset, length):
            return header if offset == 2047 * 512 else mbr_bytes
        host.overlay_read.side_effect = read

        @contextlib.contextmanager
        def export(overlay, directory, offset, size):
            yield volume
        host.export_readonly.side_effect = export
        host.checker.return_value = {'returncode': fsck, 'output': 'fsck output'}
        return host, total

    def fixture(self, total):
        with self.volume.open('rb') as stream:
            before = dr.fat_census(stream)
        return {'expected_after': {'c': {'start': self.START, 'sectors': total}}, 'root_physical': dr.EXT_ROOT,
                'files': {'C': self.expected}, 'fragmented': dr.fragmented(self.walk()), 'before': before}

    def serial(self, directory, clusters=None, free=None, startup=True, mode='rw', source='fsinfo', before=None, after=2):
        """A guest log of the three starts: C: mounted on FSInfo before the start-up resize (the staged
        figures, or `before`) and `after` times after it (the grown volume: here the same volume)."""
        with self.volume.open('rb') as stream:
            c = dr.fat_census(stream)
        mount = '[storage] clean_mount clusters=%d free=%d source=%s'
        lines = ['[mm] usable RAM 523260 KiB, free DMA 2203 pages, free NORMAL 126816 pages',
                 mount % (before or (c['clusters'], c['free'], 'fsinfo'))]
        if startup:
            lines.append('[resize] start-up disk=0 result=0 state=1 replayed=0 held=10 journal=11 records=2 runs=1 '
                         'elapsed_ms=900 peak_kib=2048 low_free_kib=300000 reason=none')
        for k in range(after):
            lines.append(mount % (c['clusters'] if clusters is None else clusters,
                                  c['free'] + 50 - 20 * k if free is None else free, source))
        lines.append('[storage] system volume settle drive=C pending=0 mode=%s steps=5 ms=1000 log_dir=0' % mode)
        (Path(directory) / 'serial.log').write_text('\n'.join(lines) + '\n')

    def run_verify(self, host, total, **serial):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as directory:
            if serial is not None:
                self.serial(directory, **serial)
            return dr.verify(host, dr.extend_recipe(), self.dir / 'run.qcow2', directory, self.fixture(total))

    def test_a_good_overlay_passes_and_reports_the_guest_figures(self):
        host, total = self.stub()
        row = self.run_verify(host, total)
        self.assertEqual(row['status'], 'pass', row.get('error'))
        self.assertEqual(len(row['files']), 4)           # fsck, BPB, FSInfo free count, the planted files
        self.assertTrue(all(f['match'] for f in row['files']))
        self.assertIn('C: FSInfo free count', row['files'][2]['path'])
        detail = row['resize']
        self.assertEqual((detail['resize']['elapsed_ms'], detail['resize']['peak_kib'],
                          detail['settle']['ms'], detail['memory']['free_normal_pages']), (900, 2048, 1000, 126816))
        self.assertEqual((len(detail['mounts']['before']), len(detail['mounts']['after'])), (1, 2))
        self.assertEqual(detail['C']['fsinfo_free'], detail['C']['free'])
        self.assertEqual(detail['C']['cluster_sectors'], 8)
        host.checker.assert_called_once()
        self.assertEqual(host.checker.call_args.args[2], 1800)     # fsck.fat gets 30 minutes on a 64 GiB volume

    def test_the_expected_rows_may_live_in_the_run_directory(self):
        host, total = self.stub()
        fixture = self.fixture(total)
        fixture['files'] = {'C': len(self.expected)}
        fixture['expected_file'] = dr.EXT_EXPECTED
        with tempfile.TemporaryDirectory(dir=SCRATCH) as directory:
            self.serial(directory)
            (Path(directory) / dr.EXT_EXPECTED).write_text(json.dumps(self.expected))
            row = dr.verify(host, dr.extend_recipe(), self.dir / 'run.qcow2', directory, fixture)
            self.assertEqual(row['status'], 'pass', row.get('error'))
            self.assertEqual(dr.expected_rows(directory, fixture), [tuple(r) for r in self.expected])

    def test_every_check_can_fail(self):
        host, total = self.stub()
        cases = {
            'extent': (dict(table=mbr([(self.START, total - 4096)])), {}),
            'extra entry': (dict(table=mbr([(self.START, total), (total + 4096, 4096)])), {}),
            'header left': (dict(header=b'CRSZ' + bytes(508)), {}),
            'fsck': (dict(fsck=1), {}),
            'no resize record': ({}, dict(startup=False)),
            'mount size': ({}, dict(clusters=16744203)),
            'mount free below the FAT': ({}, dict(free=0)),
            'mount free far above the FAT': ({}, dict(free=10 ** 8)),
            'mount counted, not FSInfo': ({}, dict(source='counting')),
            'one mount after the resize': ({}, dict(after=1)),
            'staged figures differ': ({}, dict(before=(1, 1, 'fsinfo'))),
            'read only': ({}, dict(mode='ro')),
            'FSInfo free count wrong': (dict(volume=self.wrong_fsinfo()), {}),
        }
        for name, (stub_args, serial_args) in cases.items():
            host, total = self.stub(**stub_args)
            with self.subTest(name):
                row = self.run_verify(host, total, **serial_args)
                self.assertEqual(row['status'], 'fail')
        # a changed byte, a missing file and a foreign file
        found = self.walk()
        bad = [(self.expected[0][0], self.expected[0][1], '0' * 64)] + list(self.expected[1:])
        host, total = self.stub()
        fixture = self.fixture(total)
        fixture['files'] = {'C': bad}
        with tempfile.TemporaryDirectory(dir=SCRATCH) as directory:
            self.serial(directory)
            row = dr.verify(host, dr.extend_recipe(), self.dir / 'run.qcow2', directory, fixture)
        self.assertEqual(row['status'], 'fail')
        self.assertIn('c-files', row['error'])
        self.assertTrue(found)


class ExtendStagingTests(unittest.TestCase):
    def test_staging_refuses_a_foreign_overlay_and_a_changed_canonical_c(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            run = Path(temp) / 'run'
            run.mkdir()
            other = Path(temp) / 'other.qcow2'
            other.write_bytes(b'x')
            with self.assertRaises(res.Refusal):
                dr.stage(MagicMock(), dr.extend_recipe(), Path(temp) / 'img', other, run, ROOT)
            # the canonical image is a 512 MiB raw disk with C: at 2048+1046528
            image = Path(temp) / 'img'
            changed = bytearray(mbr([(2048, 1000000)]))
            changed[450] = 0x0c
            with image.open('wb') as stream:
                stream.write(bytes(changed))
                stream.truncate(600 * 1024 * 1024)
            overlay = run / 'run.qcow2'
            overlay.write_bytes(b'x')
            with self.assertRaises(res.Refusal):
                dr.stage(MagicMock(), dr.extend_recipe(), image, overlay, run, ROOT)

    def test_the_production_resizer_builds_and_refuses_what_it_should(self):
        if not shutil.which('clang'):
            self.skipTest('clang absent')
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            tool = dr.build_resizer(Path(temp) / 'resizer')
            self.assertTrue(tool.is_file())
            disk = Path(temp) / 'blank.img'
            subprocess.run(['truncate', '-s', str(64 * 1024 * 1024), str(disk)], check=True)
            result = dr.run_resizer(tool, disk, 2048, 100000, 2048, 120000)
            self.assertNotEqual(result.get('result'), '0')       # no partition table: refused, nothing written
            self.assertIn('error', result)


def grow_case(**fields):
    base = {'id': 'grow', 'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23', 'item': 9, 'title': 'grow',
            'timeout': 60, 'expected': {'evidence_kind': 'acceptance'}, 'steps': [{'name': 'a', 'wait': '^A$'}],
            'disk_grow': {'disk_mib': 1024, 'reason': 'the title needs more than the canonical C: has free'}}
    base.update(fields)
    return base


class GrowDeclarationTests(unittest.TestCase):
    """fx-hlspace: the `disk_grow` declaration of an acceptance case."""

    def test_geometry_is_the_hardware_image_disk(self):
        self.assertEqual(dr.grow_geometry({'disk_mib': 1024, 'reason': 'r'}), (2097152, 2095104))
        self.assertEqual(dr.grown_extent({'c': {'start': 2048, 'sectors': 2095104}}), (2048 * 512, 2095104 * 512))
        self.assertIsNone(dr.grown_extent(None))
        self.assertEqual(dr.validate_grow(grow_case()), {'disk_mib': 1024, 'reason': 'the title needs more than the canonical C: has free'})
        self.assertEqual(acceptance.validate_case(grow_case()), acceptance.KIND)

    def test_bad_declarations_are_refused(self):
        bad = [{'disk_mib': 1024}, {'reason': 'r'}, {'disk_mib': 1024, 'reason': ''}, {'disk_mib': 1024, 'reason': '  '},
               {'disk_mib': 1023, 'reason': 'r'}, {'disk_mib': 512, 'reason': 'r'}, {'disk_mib': 65537, 'reason': 'r'},
               {'disk_mib': True, 'reason': 'r'}, {'disk_mib': '1024', 'reason': 'r'}, {'disk_mib': 1024.0, 'reason': 'r'},
               {'disk_mib': 1024, 'reason': 'r', 'extra': 1}, {'disk_mib': 1024, 'reason': 'x' * 601}, [1024], None]
        for spec in bad:
            with self.subTest(spec=spec), self.assertRaises(res.Refusal):
                acceptance.validate_case(grow_case(disk_grow=spec))
        # A case's own base image is not the canonical C:; a resize case stages its own layout.
        with self.assertRaises(res.Refusal):
            acceptance.validate_case(grow_case(base_image={'path': 'build/x.img', 'reason': 'r'}))
        with self.assertRaises(res.Refusal):
            dr.validate_grow({**dr.case_recipe(), 'disk_grow': {'disk_mib': 1024, 'reason': 'r'}})

    def test_staging_refuses_a_foreign_overlay_and_a_changed_canonical_c(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            run = Path(temp) / 'run'
            run.mkdir()
            other = Path(temp) / 'other.qcow2'
            other.write_bytes(b'x')
            host = MagicMock()
            with self.assertRaises(res.Refusal):
                dr.stage_grow(host, grow_case(), Path(temp) / 'img', other, run, ROOT)
            image = Path(temp) / 'img'
            changed = bytearray(mbr([(2048, 1000000)]))
            changed[450] = 0x0c
            with image.open('wb') as stream:
                stream.write(bytes(changed))
                stream.truncate(600 * 1024 * 1024)
            overlay = run / 'run.qcow2'
            overlay.write_bytes(b'x')
            with unittest.mock.patch.object(dr.shutil, 'which', return_value='/usr/bin/clang'), \
                    self.assertRaises(res.Refusal):
                dr.stage_grow(host, grow_case(), image, overlay, run, ROOT)
            self.assertEqual(host.method_calls, [])   # nothing exported, nothing written


def file_sha(path):
    import hashlib
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b''):
            digest.update(chunk)
    return digest.hexdigest()


GROW_TOOLS = ('clang', 'mkfs.fat', 'fsck.fat', 'mcopy', 'mtype', 'qemu-img', 'qemu-io', 'qemu-storage-daemon')


@unittest.skipUnless(all(shutil.which(t) for t in GROW_TOOLS) and Path('/dev/fuse').exists(),
                     'clang, dosfstools, mtools, qemu-img/qemu-io/qemu-storage-daemon or FUSE absent')
class GrowStagingTests(unittest.TestCase):
    """stage_grow end to end with the runner's real Host (qemu-img, qemu-io, the FUSE slices) on a
    sparse 512 MiB disk with the canonical C: (2048+1046528, FAT32, 4 KiB clusters, 160 reserved
    sectors) and a qcow2 overlay backed by it, as acc-hl's run overlay is."""

    FILES = (('/SYSTEM/KERNEL.BIN', 3 * 1024 * 1024 + 17, 'k'), ('/SYSTEM/SMALL.TXT', 9, 's'),
             ('/PROGRAMS/APP/DATA.BIN', 700 * 1024 + 5, 'a'))

    def test_canonical_c_grows_to_one_gib_and_keeps_every_file(self):
        sys.path.insert(0, str(ROOT / 'scripts/test'))
        import run as runner
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            temp = Path(temp).resolve()
            image = temp / 'ciukios.img'
            with image.open('wb') as stream:
                table = bytearray(mbr([(dr.C_START, dr.C_SECTORS)]))
                stream.write(bytes(table))
                stream.truncate(1048576 * 512)
            subprocess.run(['mkfs.fat', '--invariant', '--offset=%d' % dr.C_START, '-h', str(dr.C_START), '-F', '32',
                            '-s', '8', '-R', '160', '-n', 'CIUKIOS', str(image), str(dr.C_SECTORS // 2)],
                           check=True, capture_output=True)
            env = {'MTOOLS_SKIP_CHECK': '1', 'PATH': '/usr/bin:/bin'}
            volume = '%s@@%d' % (image, dr.C_START * 512)
            for folder in ('/SYSTEM', '/PROGRAMS', '/PROGRAMS/APP'):
                subprocess.run(['mmd', '-i', volume, '::' + folder], check=True, env=env)
            expected = {}
            for path, size, seed in self.FILES:
                data = dr.content(seed, size)
                source = temp / 'source.bin'
                source.write_bytes(data)
                subprocess.run(['mcopy', '-i', volume, str(source), '::' + path], check=True, env=env)
                source.unlink()
                expected[path] = hashlib_sha(data)
            image_sha = file_sha(image)
            run_dir = temp / 'run'
            run_dir.mkdir()
            overlay = run_dir / 'run.qcow2'
            subprocess.run(['qemu-img', 'create', '-q', '-f', 'qcow2', '-b', str(image), '-F', 'raw', str(overlay)], check=True)
            host = runner.Host()
            fixture = dr.stage_grow(host, grow_case(), image, overlay, run_dir, ROOT)
            # The overlay is a 1 GiB disk; the backing image is untouched.
            info = json.loads(subprocess.run(['qemu-img', 'info', '--output=json', str(overlay)], check=True,
                                             capture_output=True, text=True).stdout)
            self.assertEqual(info['virtual-size'], 1024 * 1024 * 1024)
            self.assertEqual(file_sha(image), image_sha)
            self.assertEqual((fixture['disk_mib'], fixture['disk_sectors'], fixture['c']), (1024, 2097152, {'start': 2048, 'sectors': 2095104}))
            table = dr.parse_table(host.overlay_read(overlay, 0, 512))
            self.assertEqual(table[0][1:], (0x0c, 2048, 2095104))
            before, after = fixture['before'], fixture['after']
            self.assertEqual((after['cluster_sectors'], after['reserved'], after['hidden']), (8, 160, 2048))
            self.assertEqual(after['fsinfo_free'], after['free'])
            self.assertEqual(after['used_bytes'], before['used_bytes'])
            self.assertGreater(after['free_bytes'] - before['free_bytes'], 500 * 1024 * 1024)
            self.assertFalse((run_dir / 'resizer').exists())     # the host-built resizer is removed
            with host.export_readonly(overlay, run_dir, *dr.grown_extent(fixture)) as view:
                for path, sha in expected.items():
                    self.assertEqual(host.file_digest(view, run_dir, path)['sha256'], sha, path)
                self.assertEqual(subprocess.run(['fsck.fat', '-n', view], capture_output=True).returncode, 0)
            print('PASS fx-hlspace disk_grow: canonical C: 2048+1046528 -> 2048+2095104 on a 1 GiB overlay, '
                  'free %d -> %d MiB, used unchanged, files intact, %.1f s' %
                  (before['free_bytes'] >> 20, after['free_bytes'] >> 20, fixture['staging_seconds']))


class GrownInventoryTests(unittest.TestCase):
    """overlay_delta reads a grown run's C: at the grown extent (fx-hlspace)."""

    def test_the_after_view_uses_the_grown_extent(self):
        import win32_inventory as inventory
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            image = Path(temp) / 'img'
            image.write_bytes(mbr([(dr.C_START, dr.C_SECTORS)]))
            views = []

            @contextlib.contextmanager
            def export(overlay, directory, offset, size):
                views.append((offset, size))
                yield str(image)
            host = MagicMock()
            host.export_readonly.side_effect = export
            with unittest.mock.patch.object(inventory, 'FatVolume'), \
                    unittest.mock.patch.object(inventory, 'delta', return_value={'added': []}):
                inventory.overlay_delta(host, image, 'run.qcow2', temp)
                inventory.overlay_delta(host, image, 'run.qcow2', temp, after=(2048 * 512, 2095104 * 512))
                for wrong in ((4096 * 512, 2095104 * 512), (2048 * 512, 1000 * 512)):
                    with self.assertRaises(ValueError):
                        inventory.overlay_delta(host, image, 'run.qcow2', temp, after=wrong)
            self.assertEqual(views, [(2048 * 512, dr.C_SECTORS * 512), (2048 * 512, 2095104 * 512)])


if __name__ == '__main__':
    unittest.main()

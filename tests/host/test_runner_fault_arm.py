"""fx-dosclose round 2: runner fault armed after a serial marker (scripts/test/fault_arm.py).

Unit tests of the declaration, the QMP insertion and the fixture sector
resolver, plus end-to-end runs through run.py with the scripted QEMU
(tests/host/fake_qemu.py asserts the blockdev-add/blockdev-reopen order,
the -drive node names and that the marker line came first).
SPDX-License-Identifier: GPL-2.0-only
"""
import json
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import fault_arm  # noqa: E402
import resources as res  # noqa: E402
import run as runner  # noqa: E402
from evidence import EvidenceError  # noqa: E402

USB_FIXTURE = {'generator': 'mkfs.fat', 'fat_type': 16, 'seed': 1, 'transport': 'usb', 'files': 2}


def armed_case(**fault):
    base = {'layer': 'host-block-backend', 'target': 'usb', 'arm': {'after': r'^FAULT-ARM ready$'},
            'iotype': 'write', 'errno': 5, 'once': False, 'file': 'F00000.TXT'}
    base.update(fault)
    return {'id': 'armed', 'probe': 'boot', 'fault': base, 'fixtures': [dict(USB_FIXTURE)]}


class FakeQMP:
    def __init__(self, fail=None):
        self.calls = []
        self.fail = fail

    def command(self, name, arguments=None):
        self.calls.append((name, arguments))
        if name == self.fail:
            raise RuntimeError('QMP error fixture')
        return {}


def tools_available():
    return all(shutil.which(t) for t in ('mkfs.fat', 'mcopy'))


class DeclarationTests(unittest.TestCase):
    def test_valid_declarations(self):
        spec = fault_arm.validate(armed_case())
        self.assertEqual((spec['target'], spec['iotype'], spec['errno'], spec['once'], spec['file']),
                         ('usb', 'write', 5, False, 'F00000.TXT'))
        spec = fault_arm.validate(armed_case(file=None, sector='marker', arm={'after': r'lba=(?P<lba>\d+)'}))
        self.assertEqual(spec['sector'], 'marker')
        spec = fault_arm.validate(armed_case(file=None, iotype='flush'))
        self.assertIsNone(spec['sector'])
        spec = fault_arm.validate({**armed_case(file=None, sector=123, target='boot'), 'fixtures': []})
        self.assertEqual((spec['target'], spec['sector']), ('boot', 123))
        self.assertTrue(fault_arm.armed(armed_case()))
        self.assertFalse(fault_arm.armed({'fault': {'layer': 'host-block-backend', 'event': 'write_aio', 'errno': 5}}))

    def test_refusals(self):
        bad = [
            dict(layer='guest'),
            dict(target='ide1'),
            dict(arm='FAULT'),
            dict(arm={'after': ''}),
            dict(arm={'after': '('}),
            dict(arm={'after': 'x', 'occurrence': 0}),
            dict(arm={'after': 'x', 'extra': 1}),
            dict(iotype='read'),
            dict(errno=0),
            dict(errno='5'),
            dict(once='no'),
            dict(sector=5),                                   # sector and file
            dict(file=None),                                  # a write fault names its sector
            dict(file=None, iotype='flush', sector=5),        # a flush has no sector
            dict(file=None, sector='marker'),                 # marker without a lba group
            dict(file=None, sector=-1),
            dict(file='long name.txt'),
            dict(file='F00000.TXT', target='boot'),
            dict(event='write_aio'),                          # unknown field
        ]
        for fault in bad:
            with self.subTest(fault=fault), self.assertRaises(res.Refusal):
                fault_arm.validate(armed_case(**fault))
        for extra in ({'disk_cache': 'none'}, {'disk_cache': 'directsync'}, {'crash_cut': {'index': 1}}):
            with self.subTest(extra=extra), self.assertRaises(res.Refusal):
                fault_arm.validate({**armed_case(), **extra})

    def test_qmp_payloads(self):
        spec = fault_arm.validate(armed_case())
        add = fault_arm.blkdebug_options(spec, 4242)
        self.assertEqual(add, {'driver': 'blkdebug', 'node-name': 'ciuki-fault', 'image': 'ciuki-usb-file',
                               'inject-error': [{'event': 'none', 'iotype': 'write', 'errno': 5,
                                                 'once': False, 'sector': 4242}]})
        self.assertEqual(fault_arm.reopen_options(spec),
                         {'options': [{'driver': 'raw', 'node-name': 'ciuki-usb-fmt', 'file': 'ciuki-fault'}]})
        with self.assertRaises(EvidenceError):
            fault_arm.blkdebug_options(spec, None)
        flush = fault_arm.validate(armed_case(file=None, iotype='flush', once=True))
        self.assertNotIn('sector', fault_arm.blkdebug_options(flush, None)['inject-error'][0])
        boot = fault_arm.validate({**armed_case(file=None, sector=7, target='boot'), 'fixtures': []})
        self.assertEqual(fault_arm.blkdebug_options(boot, 7)['image'], 'ciuki-boot-qcow2')
        self.assertEqual(fault_arm.reopen_options(boot)['options'][0]['node-name'], 'ciuki-boot-fmt')


class ArmTests(unittest.TestCase):
    def test_arms_once_after_the_marker(self):
        arm = fault_arm.FaultArm(fault_arm.validate(armed_case(arm={'after': r'^FAULT-ARM ready$', 'occurrence': 2})), 900)
        qmp = FakeQMP()
        self.assertFalse(arm.step(qmp))
        arm.observe('FAULT-ARM ready later\n', 1.0)          # anchored: no match
        arm.observe('FAULT-ARM ready\r\n', 1.5)              # first occurrence
        self.assertFalse(arm.step(qmp))
        self.assertEqual(qmp.calls, [])
        arm.observe('FAULT-ARM ready\n', 2.25)
        self.assertTrue(arm.step(qmp))
        self.assertEqual([c[0] for c in qmp.calls], ['blockdev-add', 'blockdev-reopen'])
        self.assertEqual(qmp.calls[0][1]['inject-error'][0]['sector'], 900)
        arm.observe('FAULT-ARM ready\n', 3.0)
        self.assertTrue(arm.step(qmp))
        self.assertEqual(len(qmp.calls), 2)                   # never twice
        evidence = arm.evidence()
        self.assertEqual((evidence['observed_matches'], evidence['armed']['host_elapsed_seconds'],
                          evidence['armed']['sector']), (2, 2.25, 900))
        arm.finish()

    def test_marker_sector_and_failures(self):
        spec = fault_arm.validate(armed_case(file=None, sector='marker',
                                             arm={'after': r'^\[probe\] fault lba=(?P<lba>\d+)$'}))
        arm = fault_arm.FaultArm(spec)
        arm.observe('[probe] fault lba=81234', 0.5)
        qmp = FakeQMP()
        self.assertTrue(arm.step(qmp))
        self.assertEqual(qmp.calls[0][1]['inject-error'][0]['sector'], 81234)
        failing = fault_arm.FaultArm(spec)
        failing.observe('[probe] fault lba=1', 0.1)
        with self.assertRaisesRegex(EvidenceError, 'QMP insertion failed'):
            failing.step(FakeQMP(fail='blockdev-reopen'))
        unseen = fault_arm.FaultArm(fault_arm.validate(armed_case()), 5)
        with self.assertRaisesRegex(EvidenceError, 'never observed'):
            unseen.finish()
        optional = fault_arm.FaultArm(fault_arm.validate(armed_case(arm={'after': 'x', 'required': False})), 5)
        optional.finish()


@unittest.skipUnless(tools_available(), 'mkfs.fat/mcopy unavailable')
class FixtureSectorTests(unittest.TestCase):
    def test_root_file_sector_on_fat12_16_32(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as scratch:
            scratch = Path(scratch)
            for kind, mib in ((12, 4), (16, 32), (32, 64)):
                image = scratch / f'fat{kind}.img'
                with image.open('wb') as stream:
                    stream.truncate(mib * 1024 ** 2)
                subprocess.run(['mkfs.fat', '--invariant', '-F', str(kind), '-i', '00000001', str(image)],
                               check=True, capture_output=True)
                for n in range(3):
                    source = scratch / f'F{n:05d}.TXT'
                    source.write_bytes(f'Ciuki fixture root file {n}\n'.encode() * (40 if n == 1 else 4))
                    subprocess.run(['mcopy', '-i', str(image), str(source), '::/'], check=True, capture_output=True)
                read = fault_arm.image_reader(image)
                for n in range(3):
                    lba = fault_arm.fat_file_sector(read, f'F{n:05d}.TXT')
                    with self.subTest(kind=kind, file=n):
                        self.assertEqual(read(lba * 512, 26), f'Ciuki fixture root file {n}\n'[:26].encode())
                with self.assertRaises(res.Refusal):
                    fault_arm.fat_file_sector(read, 'ABSENT.TXT')

    def test_runner_fixture_sector(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as scratch:
            manifest = runner.Host().fat_fixture(USB_FIXTURE, Path(scratch), 0)
            read = fault_arm.image_reader(manifest['path'])
            lba = fault_arm.fat_file_sector(read, 'F00000.TXT')
            self.assertEqual(read(lba * 512, 28), b'Ciuki fixture root file 0\nCi')


class DriveArgumentTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=ROOT / 'build')
        self.root = Path(self.temp.name)
        self.firmware = self.root / 'bios.bin'
        self.firmware.write_bytes(b'firmware fixture')
        self.profile = dict(name='qemu-t23', machine='pc-i440fx-9.2', cpu='pentium3', accelerator='tcg',
                            ram_mib=512, vga='std', audio='AC97')

    def tearDown(self):
        self.temp.cleanup()

    def drives(self, case):
        case = {**case, 'timeout': 2, 'expected': {'terminal': 'END', 'predicates': []}}
        args, _ = runner.qemu_args('fixture', self.profile, case, '12345678', self.root / 'run.qcow2', self.firmware)
        return [args[i + 1] for i, a in enumerate(args) if a == '-drive']

    def test_usb_target_named_nodes_without_blkdebug(self):
        boot, usb = self.drives(armed_case())
        self.assertNotIn('blkdebug', boot + usb)
        self.assertTrue(boot.startswith('file=' + str(self.root / 'run.qcow2') + ',format=qcow2'))
        self.assertIn('id=ciuki-usb,if=none', usb)
        self.assertIn('node-name=ciuki-usb-fmt', usb)
        self.assertIn('file.node-name=ciuki-usb-file', usb)
        self.assertIn('file.filename=fixture-0.img', usb)
        self.assertIsNone(runner.blkdebug_config(armed_case(), self.root))
        self.assertFalse((self.root / 'blkdebug.conf').exists())

    def test_boot_target_raw_over_qcow2(self):
        case = {**armed_case(file=None, sector=2048, target='boot'), 'fixtures': []}
        (boot,) = self.drives(case)
        graph = json.loads(boot.split(',format=', 1)[0][10:].replace(',,', ','))
        self.assertEqual((graph['driver'], graph['node-name']), ('raw', 'ciuki-boot-fmt'))
        self.assertEqual((graph['file']['driver'], graph['file']['node-name']), ('qcow2', 'ciuki-boot-qcow2'))
        self.assertIn(',format=raw,', boot)
        self.assertIn('id=ciuki-boot-drive', boot)
        self.assertNotIn('blkdebug', boot)

    def test_usb_target_requires_a_usb_fixture(self):
        with self.assertRaisesRegex(res.Refusal, 'USB fixture'):
            self.drives({**armed_case(), 'fixtures': []})


class CandidateSuiteTests(unittest.TestCase):
    """tests/suites/fx-dosclose.json: the lead-run QEMU candidate."""
    def test_candidate_loads_and_acceptance_limits_hold(self):
        path = ROOT / 'tests/suites/fx-dosclose.json'
        (case,) = runner.load(path)['cases']
        self.assertEqual(case['id'], 'candidate-dosclose-lost-write')
        spec = fault_arm.validate(case)
        self.assertEqual((spec['target'], spec['file'], spec['once']), ('usb', 'F00000.TXT', False))
        self.assertTrue(spec['pattern'].search('[launch-stage] name=dosbox pid=12 stage=vm-create window=DosClose'))
        self.assertFalse(spec['pattern'].search('[launch-stage] name=dosbox pid=12 stage=vm-create window=Other'))
        import acceptance
        # fx-dosclose round 3: the case validates as a whole (round 2's
        # assertion bound "boot" named no step and the runner refused it).
        self.assertEqual(runner.case_kind(case), 'acceptance')
        original = json.loads(path.read_text())['cases'][0]
        for change, reason in (({'fault': {**original['fault'], 'arm': None}}, 'arm'),
                               ({'fault': {k: v for k, v in original['fault'].items() if k != 'arm'} | {'event': 'write_aio'}}, 'event|arm'),
                               ({'fixtures': original['fixtures'] * 2}, 'fixture'),
                               ({'fixtures': [{**original['fixtures'][0], 'transport': 'ide'}]}, 'USB|usb')):
            with self.subTest(change=list(change)), self.assertRaisesRegex(res.Refusal, reason):
                acceptance.validate_case({**original, **change}, ROOT)

    def test_candidate_round3_answer_and_lines(self):
        """Round 3: the INT 24h answer works for Fail and for Abort, the
        abort path relaunches without re-arming, and the waits match the
        kernel's write-fault record (mount.c, resident= field)."""
        path = ROOT / 'tests/suites/fx-dosclose.json'
        (case,) = runner.load(path)['cases']
        steps = {s.get('name'): s for s in case['steps']}
        keys = [a['keys'] for a in steps['answer']['actions'] if 'keys' in a]
        self.assertEqual(keys, ['f', 'a', 'esc'])
        self.assertNotIn('fail-key', steps)
        self.assertIs(steps['aborted']['required'], False)
        for name in ('re-run', 're-type', 're-vm', 're-focus'):
            self.assertEqual(steps[name]['requires'], ['aborted'])
            self.assertEqual(steps[name]['check'], 'abort-path')
        spec = fault_arm.validate(case)
        relaunch = '[launch-stage] name=dosbox pid=40 stage=vm-create window=DosClose2'
        self.assertTrue(re.search(steps['re-vm']['wait'], relaunch))
        self.assertFalse(spec['pattern'].search(relaunch))
        # fx-dosclose4: the default stick is write-through, so the storage
        # writer prints one record with the counts since its last pass
        # (QEMU run e530d946: faults=6 lost=2, disk=UINT32_MAX for USB).
        self.assertNotIn('recorded', steps)
        self.assertEqual(steps['lost']['since'], 'append')
        lost = '[storage] write fault drive=E disk=4294967295 faults=6 lost=2 hard_error=recorded scope=sector fallback=lost resident=0'
        self.assertTrue(re.search(steps['lost']['wait'], lost))
        self.assertTrue(re.search(steps['lost']['wait'], lost.replace('faults=6 lost=2', 'faults=3 lost=1')))
        for wrong in (('resident=0', 'resident=1'), ('fallback=lost', 'fallback=retry'),
                      ('hard_error=recorded', 'hard_error=pending'), ('lost=2', 'lost=0')):
            self.assertFalse(re.search(steps['lost']['wait'], lost.replace(*wrong)), wrong)
        # The kernel's format string produces exactly these fields.
        mount = (ROOT / 'src/kernel/fs/mount.c').read_text()
        self.assertIn('"[storage] write fault drive=%c disk=%u faults=%u lost=%u hard_error=%s scope=sector '
                      'fallback=%s resident=%u"', mount)
        bounds = {a['name']: (a['from'], a['to']) for a in case['assertions']}
        self.assertEqual(bounds['no-mutation-fault'][0], 'answer')
        self.assertEqual(bounds['no-revocation'][0], 'start')


@unittest.skipUnless(tools_available(), 'mkfs.fat/mcopy unavailable')
class EndToEndTests(unittest.TestCase):
    """run.py with the scripted QEMU: the arm happens after the marker line
    and only then does the guest finish."""
    def setUp(self):
        from test_runner import RunnerTests
        self.harness = RunnerTests('test_pass_hash_limits_and_overlay_retention')
        self.harness.setUp()
        self.harness.case.update(fixtures=[dict(USB_FIXTURE)], fault=armed_case()['fault'])

    def tearDown(self):
        self.harness.tearDown()

    def test_armed_after_marker_then_pass(self):
        after = [{'event': 'DATA', 'tick': '10000'}, {'event': 'END', 'status': 'PASS'}]
        result, _ = self.harness.run_fake(records=[{'event': 'BEGIN'}, 'FAULT-ARM ready'],
                                          on_qmp={'blockdev-reopen#1': after})
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        armed = result['fault_arm']['armed']
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as scratch:
            manifest = runner.Host().fat_fixture(USB_FIXTURE, Path(scratch), 0)
            expected = fault_arm.fat_file_sector(fault_arm.image_reader(manifest['path']), 'F00000.TXT')
        self.assertEqual(armed['sector'], expected)
        self.assertEqual([q['execute'] for q in armed['qmp']], ['blockdev-add', 'blockdev-reopen'])
        self.assertEqual(armed['line'], 'FAULT-ARM ready')

    def test_missing_marker_fails_the_case(self):
        result, _ = self.harness.run_fake()
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('armed fault marker never observed', result['reason'])
        self.assertIsNone(result['fault_arm']['armed'])


if __name__ == '__main__':
    unittest.main()

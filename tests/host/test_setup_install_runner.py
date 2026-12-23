"""fx-isoinstall: host-only state machine, serial and disk oracle controls."""
import copy
from contextlib import contextmanager, nullcontext
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance as acc
import resources as res
import run as runner
import setup_install as install


def case(variant='default', phase=None):
    suite = 'f9-setup-matrix' if variant in install.MATRIX_VARIANTS else 'f9-setup-install'
    row = copy.deepcopy(next(c for c in json.loads((ROOT / ('tests/suites/' + suite + '.json')).read_text())['cases']
                             if c['variant'] == variant))
    if phase: row.update(_install_phase=phase, _install_boot=1)
    return row


class QMP:
    def __init__(self): self.events = []; self.calls = []
    def command(self, name, args=None, **kw): self.calls.append((name, args, kw))
    def input_events(self, events, **kw): self.calls.append(('input-send-event', events, kw))


class Definitions(unittest.TestCase):
    def test_install_budget_caps_keep_refusal_short_and_existing_suite_unchanged(self):
        for variant in install.VARIANTS:
            budget = (900 if variant == 'sata-cd' else
                      5400 if variant in install.MATRIX_VARIANTS else 7200)
            for phase in (None, *install.PHASES):
                selected = case(variant, phase)
                self.assertEqual(selected['timeout'], budget)
                self.assertEqual(install.validate_case(selected), install.KIND)
                with self.assertRaises(res.Refusal):
                    install.validate_case({**selected, 'timeout': budget + 1})

    def test_disk_observers_drain_but_deliberate_copy_cut_does_not(self):
        import quiesce
        for phase in ('install', 'firstboot', 'persisted'):
            self.assertEqual(quiesce.consumers(case(phase=phase)), ('installed_disk',))
        self.assertEqual(quiesce.consumers(case('interrupted', 'interrupt')), ())

    def test_load_select_and_runtime_only_media(self):
        suite = runner.load_suite('f9-setup-install')
        self.assertTrue(any(c.get('_smoke') for c in suite['cases']))
        selected = runner.select_cases(suite, [case()['id']])
        self.assertEqual(len([c for c in selected['cases'] if not c.get('_smoke')]), 1)
        for variant in install.VARIANTS:
            for phase in install.PHASES:
                c = case(variant, phase)
                profile = runner.load(ROOT / ('tests/profiles/' + c['profile'] + '.json'))
                args, request = runner.qemu_args('qemu', profile, c, '12345678', Path('/run/run.qcow2'), Path('/bios'))
                self.assertIsNone(request); self.assertNotIn('-fw_cfg', args)
                self.assertIn('-no-reboot', args); self.assertIn('-no-shutdown', args)
                self.assertNotIn('-snapshot', args)
                self.assertIn('cache=writethrough', ' '.join(args))
                self.assertEqual(args[args.index('-boot') + 1], 'order=d' if install.cd_boot(c) else 'order=c')
                self.assertEqual(str(ROOT / c['iso']) in ' '.join(args), install.cd_boot(c))
                self.assertEqual('index=1' in ' '.join(args), variant == 'second-disk')
                self.assertNotIn('ciukios.img', ' '.join(args))

    def test_unsafe_definitions_refused(self):
        for mutation in ({'selector': 'f0:boot'}, {'patches': []}, {'steps': []}, {'variant': 'other'},
                         {'iso': 'other.iso'}, {'blank_disk_bytes': 512}, {'profile': 'qemu-t23'},
                         {'timeout': 1}, {'expected': {}}, {'_install_phase': 'other'}):
            with self.subTest(mutation=mutation), self.assertRaises(res.Refusal):
                runner.case_kind({**case(), **mutation})

    def test_real_input_plan_passwords_defaults_and_no_second_boot_rewrites(self):
        pages = install.steps(case(phase='install'))
        user = next(s for s in pages if s['name'] == 'user')
        self.assertEqual([a['text'] for a in user['actions'] if 'text' in a], [install.USER, 'ISO-PC'])
        account = next(s for s in pages if s['name'] == 'account')
        self.assertEqual([a['secret'] for a in account['actions'] if 'secret' in a],
                         ['user', 'user', 'recovery', 'recovery'])
        self.assertIn('components=0x5f', next(s for s in pages if s['name'] == 'transaction')['wait'])
        components = next(s for s in pages if s['name'] == 'components')
        self.assertEqual(components['actions'], [install.keys('f10')])
        first = json.dumps(install.steps(case(phase='firstboot')))
        second = json.dumps(install.steps(case(phase='persisted')))
        self.assertIn('settings display set wallpaper_mode=tile', first)
        self.assertNotIn('settings display set', second); self.assertNotIn('echo ', second)
        self.assertIn('shutdown /s /t 0', second)
        for secret in install.PASSWORDS.values(): self.assertNotIn(secret, first)

    def test_recovery_requires_incomplete_disk_not_merely_welcome(self):
        c = {**case('interrupted', 'install'), '_install_recovery': True}
        disk = next(s for s in install.steps(c) if s['name'] == 'disk')
        self.assertIn('install=incomplete$', disk['wait'][1])
        self.assertTrue(any(s['name'] == 'published' for s in install.steps(c)))


class SessionTests(unittest.TestCase):
    def setUp(self):
        self.qmp = QMP()
        self.s = install.Session(case('interrupted', 'interrupt'), '12345678', Path('.'), ROOT)

    def feed(self, text): self.s.parser.feed((text + '\n').encode())

    def test_secret_keys_are_private_and_not_logged_as_typed_input(self):
        queue = self.s._expand([{'secret': 'recovery'}])
        log = []
        with patch.object(acc.time, 'sleep'):
            for item in queue: self.s._perform(item, self.qmp, 1)
        self.assertTrue(self.qmp.calls); self.assertFalse(self.s.state[0].get('stimuli'))
        self.assertTrue(all(call[2] == {'private': True} for call in self.qmp.calls))
        for secret in install.PASSWORDS.values():
            self.assertNotIn(secret.encode(), self.s.redact(('x' + secret).encode()))
        with self.assertRaises(runner.EvidenceError): self.s.parser.check()

    def test_cut_needs_positive_partial_copy_and_install_request(self):
        self.feed('[console] [setup] progress phase=3 bytes=1048576 total=9999999')
        with patch.object(acc.Session, 'tick'): self.s.tick(1, self.qmp)
        self.assertIsNone(self.s.cut)
        transaction = next(s for s in self.s.state if s['name'] == 'transaction')
        transaction.update(status='pass', first_line=1)
        for line in ('[console] [setup] progress phase=3 bytes=0 total=9999999',):
            self.feed(line)
        with patch.object(acc.Session, 'tick'): self.s.tick(2, self.qmp)
        self.assertIsNone(self.s.cut)
        self.feed('[console] [setup] progress phase=3 bytes=2097152 total=9999999')
        with patch.object(acc.Session, 'tick'): self.s.tick(3, self.qmp)
        self.assertTrue(self.s.done); self.assertEqual(self.s.cut['bytes'], 2097152)
        self.assertEqual(self.qmp.calls, [('stop', None, {})])
        self.assertFalse(self.s.cut['device_power_loss'])

    def test_spoofed_unanchored_or_wrong_phase_copy_does_not_cut(self):
        next(s for s in self.s.state if s['name'] == 'transaction').update(status='pass', first_line=0)
        for text in ('garbage [console] [setup] progress phase=3 bytes=1048576 total=9999999',
                     '[user 5] [setup] progress phase=3 bytes=1048576 total=9999999',
                     '[console] [setup] progress phase=4 bytes=1048576 total=9999999'):
            self.feed(text)
        with patch.object(acc.Session, 'tick'), self.assertRaises(runner.EvidenceError):
            self.s.tick(1, self.qmp)
        self.assertIsNone(self.s.cut)

    def test_failures_and_second_boot_wizard_are_forbidden(self):
        for text in ('[console] [setup] page=failed', '[console] [setup] status=stopped reason=copy',
                     '[console] [firstboot] step=entropy result=failed ms=5000',
                     '[console] [firstboot] step=games result=failed ms=5000',
                     '[user 5] [logon] automatic logon requested', 'CIUKI_TEST event=END status=PASS',
                     'Ciuki VMM panic fixture',
                     '[storage] write fault drive=C disk=0 faults=1 lost=0 hard_error=recorded scope=sector '
                     'fallback=retry resident=0'):
            s = install.Session(case(phase='firstboot'), '12345678', Path('.'), ROOT)
            s.parser.feed((text + '\n').encode())
            with self.subTest(text=text), self.assertRaises(runner.EvidenceError): s.parser.check()
        s = install.Session(case(phase='persisted'), '12345678', Path('.'), ROOT)
        s.parser.feed(b'[console] [firstboot] summary=ready\n')
        with self.assertRaises(runner.EvidenceError): s.parser.check()
        # After the first boot's clean shutdown no ScanDisk may start; the
        # first boot itself (after Setup's drained power off) is not judged.
        line = b'[scandisk] start drive=C reasons=0x9 scheduled=1 thorough=1\n'
        s = install.Session(case(phase='persisted'), '12345678', Path('.'), ROOT)
        s.parser.feed(line)
        with self.assertRaises(runner.EvidenceError): s.parser.check()
        s = install.Session(case(phase='firstboot'), '12345678', Path('.'), ROOT)
        s.parser.feed(line)
        s.parser.check()

    def test_busy_game_registration_can_be_deferred(self):
        s = install.Session(case(phase='firstboot'), '12345678', Path('.'), ROOT)
        s.parser.feed(b'[console] [firstboot] step=games result=deferred ms=600000\n')
        s.parser.check()

    def test_summary_wait_covers_a_full_wizard_before_deferred_games(self):
        # A network wait, games deadline and the other automatic steps may
        # all consume their budgets before the summary is presented.
        import iso_selftest as iso
        iso_case = json.loads((ROOT / 'tests/suites/f9-iso-selftest.json').read_text())['cases'][0]
        sessions = [install.Session(case(variant, 'firstboot'), '12345678', Path('.'), ROOT)
                    for variant in install.VARIANTS if variant != 'sata-cd']
        sessions.append(iso.Session({**iso_case, '_iso_phase': 'firstboot'}, '12345678', Path('.'), ROOT))
        for s in sessions:
            index = next(i for i, step in enumerate(s.steps) if step['name'] == 'wizard-finish')
            s.steps = [s.steps[index]]; s.state = [s.state[index]]
            s.tick(0, self.qmp)
            worst = install.firstboot_budget.AUTOMATIC_MS / 1000
            s.tick(worst, self.qmp)
            self.assertFalse(s.failed or s.timeout_dump, s.pending())
            games_ms = install.firstboot_budget.STEP_LIMITS_MS['games']
            s.parser.feed(f'[console] [firstboot] step=games result=deferred ms={games_ms}\n'.encode())
            s.parser.feed(b'[console] [firstboot] summary=ready\n')
            for after in range(1, 13): s.tick(worst + after, self.qmp)
            self.assertTrue(s.done)
            self.assertFalse(s.failed)

    def test_summary_wait_still_times_out_at_derived_budget(self):
        s = install.Session(case(phase='firstboot'), '12345678', Path('.'), ROOT)
        index = next(i for i, step in enumerate(s.steps) if step['name'] == 'wizard-finish')
        s.steps = [s.steps[index]]; s.state = [s.state[index]]
        s.tick(0, self.qmp)
        s.tick(install.firstboot_budget.SUMMARY_TIMEOUT_SECONDS, self.qmp)
        self.assertIsNotNone(s.timeout_dump)
        self.assertEqual(s.timeout_dump['kind'], 'timeout')

    def test_setup_error_immediately_fails_every_variant_with_the_complete_record(self):
        error = ('[console] [setup] error class=2 errno=0 phase=0 attempt=0 '
                 'lba=0 count=0 retryable=0 path=System/' + 'a' * 250)
        for variant in install.VARIANTS:
            for phase in install.PHASES:
                s = install.Session(case(variant, phase), '12345678', Path('.'), ROOT)
                s.parser.feed((error + '\r\n').encode())
                with self.subTest(variant=variant, phase=phase), self.assertRaises(runner.EvidenceError) as caught:
                    s.tick(1, self.qmp)
                self.assertIn(error, str(caught.exception))
                self.assertIsNone(s.cut)
        s = install.Session(case(), '12345678', Path('.'), ROOT)
        for prefix in ('garbage ', '[user 3] '):
            s.parser.feed((prefix + error + '\n').encode())
        s.parser.check()

    def test_unexpected_reset_cannot_be_accepted_as_an_interruption(self):
        next(s for s in self.s.state if s['name'] == 'transaction').update(status='pass', first_line=0)
        self.feed('[console] [setup] progress phase=3 bytes=1048576 total=9999999')
        self.qmp.events.append({'event': 'RESET', 'data': {'reason': 'guest-reset'}})
        with self.assertRaises(runner.EvidenceError): self.s.tick(1, self.qmp)
        self.assertIsNone(self.s.cut)

    def test_marker_order_and_missing_publication_never_complete(self):
        self.s = install.Session(case(phase='install'), '12345678', Path('.'), ROOT)
        # Isolate the actual production publication step, using the existing
        # acceptance state machine and parser, not a duplicate regex checker.
        self.s.steps = [self.s.steps[-1]]
        self.s.state = [self.s.state[-1]]
        self.feed('[console] [setup] status=complete release=' + 'a'*64 + ' disk=0 letter=E')
        self.feed('[console] [setup] progress phase=4 bytes=0 total=0')
        self.feed('[console] [setup] progress phase=5 bytes=0 total=0')
        self.s.tick(1, self.qmp); self.s.tick(2, self.qmp)
        self.assertFalse(self.s.done)
        self.feed('[console] [setup] status=complete release=' + 'a'*64 + ' disk=0 letter=E')
        self.s.tick(3, self.qmp); self.s.tick(4, self.qmp)
        self.assertTrue(self.s.done); self.assertFalse(self.s.failed)


class OrchestrationTests(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / 'build/runner-host-tests'; scratch.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(dir=scratch); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.iso = self.root / install.setup_cd.ISO
        self.iso.parent.mkdir(parents=True); self.iso.write_bytes(b'canonical ISO')
        self.calls = []; self.checked = []
        self.fail_phase = self.raise_phase = None
        self.clean = True; self.peer_changed = False; self.persist_changed = False
        self.host = object()

    def boot(self, root, suite, selected, profile, image, executable, firmware, **kw):
        phase = selected['_install_phase']; self.calls.append((phase, kw.get('shared_overlay')))
        if phase == self.raise_phase: raise res.Refusal('fixture preflight')
        directory = root / 'build/test-runs' / suite / selected['_run_id'] / ('boot-' + str(selected['_install_boot']))
        directory.mkdir(parents=True)
        if kw.get('shared_overlay') is None:
            (directory / 'run.qcow2').write_bytes(b'target')
            if selected['variant'] == 'second-disk': (directory / 'untouched.qcow2').write_bytes(b'blank')
        return {'run_id': selected['_run_id'], 'image': {'sha256': runner.sha(image)},
                'outcome': 'fail' if phase == self.fail_phase else 'pass', 'reason': 'fixture',
                'cut_point': {'type': 'cut'} if phase == 'interrupt' else None,
                'install_phase': phase, 'cleanup': {'clean': self.clean}}, directory

    def disk(self, host, shared, directory, root, phase):
        self.assertTrue(self.clean); self.checked.append(phase)
        return {'persistence': {'file': 'profile/ISOCHK.TXT', 'file_sha256':
                               'changed' if self.persist_changed and phase == 'persisted' else 'fixed',
                               'settings': 'profile/Settings/desktop.cfg', 'setting': 'wallpaper_mode=tile'}}

    def run_install(self, variant):
        with patch.object(install, 'disk_check', side_effect=self.disk), \
             patch.object(install.setup_cd, 'verify_disk', return_value={'unchanged': not self.peer_changed}) as peer:
            result, parent = install.run_case(self.root, 'suite', case(variant), {}, self.iso,
                                              'qemu', Path('bios'), self.host, False, 'qemu-img', self.boot, runner.sha)
        return result, parent, peer.call_count

    def test_three_cold_launches_share_only_the_target_and_delete_after_success(self):
        result, parent, _ = self.run_install('default')
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual([x[0] for x in self.calls], ['install', 'firstboot', 'persisted'])
        self.assertIsNone(self.calls[0][1]); self.assertEqual(self.calls[1][1], self.calls[2][1])
        self.assertFalse(self.calls[1][1].exists()); self.assertTrue((parent / 'result.json').exists())
        self.assertEqual(len(result['installation_boots']), 3)

    def test_interruption_is_followed_by_complete_reinstallation_and_both_hdd_boots(self):
        result, _, _ = self.run_install('interrupted')
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual(self.checked, ['interrupt', 'install', 'firstboot', 'persisted'])
        self.assertEqual(len(set(str(p) for _, p in self.calls[1:])), 1)

    def test_second_disk_whole_logical_check_after_each_boot(self):
        result, parent, checks = self.run_install('second-disk')
        self.assertEqual(result['outcome'], 'pass'); self.assertEqual(checks, 3)
        self.assertFalse((parent / 'boot-1/untouched.qcow2').exists())

    def test_peer_mutation_blocks_following_boots_and_retains_disks(self):
        self.peer_changed = True
        result, parent, checks = self.run_install('second-disk')
        self.assertEqual(result['outcome'], 'fail'); self.assertEqual(checks, 1)
        self.assertEqual(len(self.calls), 1)
        self.assertTrue((parent / 'boot-1/run.qcow2').exists())
        self.assertTrue((parent / 'boot-1/untouched.qcow2').exists())

    def test_failed_or_unclean_boot_never_exports_and_never_continues(self):
        for clean in (True, False):
            self.fail_phase = 'install'; self.clean = clean; self.calls.clear(); self.checked.clear()
            result, _, _ = self.run_install('default')
            self.assertEqual(result['outcome'], 'fail'); self.assertEqual(len(self.calls), 1)
            self.assertFalse(self.checked)

    def test_later_preflight_failure_overwrites_incremental_pass(self):
        self.raise_phase = 'firstboot'
        result, parent, _ = self.run_install('default')
        self.assertEqual(result['outcome'], 'fail')
        self.assertEqual(json.loads((parent / 'result.json').read_text())['outcome'], 'fail')
        self.assertTrue((parent / 'boot-1/run.qcow2').exists())

    def test_changed_profile_bytes_fail_the_second_boot(self):
        self.persist_changed = True
        result, _, _ = self.run_install('default')
        self.assertEqual(result['outcome'], 'fail'); self.assertIn('persistence changed', result['reason'])


class DiskOracleTests(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / 'build/runner-host-tests'; scratch.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(dir=scratch); self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name)
        sys.path.insert(0, str(ROOT / 'sdk/libdisk'))
        import gen_boot
        self.gen = gen_boot

    def mbr(self, interrupted):
        source = 'src/boot/setup_stub_mbr.asm' if interrupted else 'src/boot/mbr.asm'
        data = bytearray(self.gen.assemble('nasm', source, self.directory))
        data[446] = 0x80; data[450] = 0x0c
        struct.pack_into('<II', data, 454, 2048, install.setup_cd.SIZE//512 - 2048)
        return bytes(data)

    def test_exact_production_stub_required_after_cut_and_canonical_code_after_publish(self):
        host = type('Host', (), {})()
        for cut in (False, True):
            data = self.mbr(cut)
            host.overlay_read = lambda *args: data
            measured = install.mbr_check(host, Path('disk'), self.directory, ROOT, cut)
            self.assertEqual(measured['incomplete_stub'], cut)
            with self.assertRaises(runner.EvidenceError):
                install.mbr_check(host, Path('disk'), self.directory, ROOT, not cut)
            for offset in (0, 446, 450, 455, 511):
                changed = bytearray(data); changed[offset] ^= 0x80
                host.overlay_read = lambda *args: bytes(changed)
                with self.subTest(offset=offset), self.assertRaises(runner.EvidenceError):
                    install.mbr_check(host, Path('disk'), self.directory, ROOT, cut)

    def test_independent_profile_bytes_settings_and_durable_state_controls(self):
        import win32_inventory as inv
        import native_paths
        state = b'phase=installed\nfirstboot=pending\nfirstboot=done\n'
        cfg = b'version=1\n'
        rows = {'C:\\SYSTEM\\SETUP.STATE': state, 'C:\\SYSTEM\\BOOT.CFG': cfg,
                'C:\\WINDOWS\\PROFILES\\U000003E8\\Documents\\ISOCHK.TXT': install.CONTENTS,
                'C:\\WINDOWS\\PROFILES\\U000003E8\\Settings\\desktop.cfg': install.SETTING}
        path = self.directory / 'volume'; path.write_bytes(b'fixture')
        @contextmanager
        def exported(*args): yield path
        host = type('Host', (), {'export_readonly': exported})()
        def check(phase='persisted', native=False):
            files = {p.upper(): {'path': p, 'directory': False, 'size': len(v)} for p, v in rows.items()}
            fat = type('Fat', (), {'walk': lambda s: files, 'content': lambda s, r: rows[r['path']]})()
            with patch.object(install, 'mbr_check', return_value={'offset': 0, 'size': 512}), \
                 patch.object(inv, 'FatVolume', return_value=fat), \
                 (nullcontext() if native else patch.object(native_paths, 'from_fat', return_value=native_paths.Layout(0))):
                return install.disk_check(host, Path('disk'), self.directory, ROOT, phase)
        self.assertEqual(check()['persistence']['file_sha256'], hashlib.sha256(install.CONTENTS).hexdigest())
        for key, value in list(rows.items()):
            del rows[key]
            with self.subTest(missing=key), self.assertRaises(runner.EvidenceError): check()
            rows[key] = value
        for key, value in list(rows.items()):
            rows[key] = b'wrong\n'
            if key.endswith('BOOT.CFG'): rows[key] = b'setup=1\n'
            with self.subTest(corrupt=key), self.assertRaises(runner.EvidenceError): check()
            rows[key] = value
        rows['C:\\SYSTEM\\SETUP.STATE'] = b'phase=format\n'
        self.assertEqual(check('interrupt')['durable_phase'], 'format')
        rows['C:\\CiukiOS\\System\\SETUP.STATE'] = rows.pop('C:\\SYSTEM\\SETUP.STATE')
        self.assertEqual(check('interrupt')['durable_phase'], 'format')
        rows['C:\\SYSTEM\\SETUP.STATE'] = rows.pop('C:\\CiukiOS\\System\\SETUP.STATE')
        for late in (b'phase=copy\n', b'phase=configure\n', b'phase=installed\n'):
            rows['C:\\SYSTEM\\SETUP.STATE'] = late
            with self.subTest(late=late), self.assertRaises(runner.EvidenceError): check('interrupt')
        rows.clear()
        rows.update({'C:\\System\\Update\\NATIVE.LAY': b'CIUKI-NATIVE-LAYOUT 1\nend\n',
                     'C:\\CiukiOS\\System\\SETUP.STATE': state,
                     'C:\\SYSTEM\\BOOT.CFG': cfg,
                     'C:\\CiukiOS\\Users\\isotester\\Documents\\ISOCHK.TXT': install.CONTENTS,
                     'C:\\CiukiOS\\Users\\isotester\\Settings\\desktop.cfg': install.SETTING})
        self.assertIn('CiukiOS', check(native=True)['persistence']['file'])


class RunnerBoundaryTests(unittest.TestCase):
    """Real runner collectors, child ownership, QMP and retention; fake guest."""
    def setUp(self):
        scratch = ROOT / 'build/runner-host-tests'; scratch.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(dir=scratch); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.iso = self.root / install.setup_cd.ISO
        self.iso.parent.mkdir(parents=True); self.iso.write_bytes(b'canonical ISO fixture')
        self.bios = self.root / 'bios'; self.bios.write_bytes(b'bios fixture')
        self.cgroup = self.root / 'cgroup'; self.cgroup.mkdir()
        (self.cgroup / 'memory.events').write_text('oom 0\noom_kill 0\n')
        self.img = self.root / 'fake-img'
        self.img.write_text('''#!/usr/bin/env python3
import json,pathlib,sys
if sys.argv[1]=='create':
    assert sys.argv[2:4]==['-f','qcow2'] and len(sys.argv)==6
    pathlib.Path(sys.argv[-2]).write_bytes(b'qcow fixture')
else:
    assert sys.argv[1:5]==['map','--output=json','-f','qcow2']
    print(json.dumps([{'start':0,'length':4294967296,'zero':True}]))
''')
        self.img.chmod(0o755)
        self.script = self.root / 'scenario.json'
        self.profile = runner.load(ROOT / 'tests/profiles/qemu-desktop-2002.json')

    def run_boundary(self, variant, error=None):
        from test_runner import FakeHost
        host = FakeHost(self.cgroup)
        phases = []
        def compact_steps(c):
            out = [install.step('loader', r'^SELECT_READY$', [install.keys('n', .01)])]
            if c['_install_phase'] == 'interrupt':
                out += [install.step('transaction', install.SETUP + 'install fixture$'),
                        install.step('copy-cut', install.SETUP + r'progress phase=3 bytes=[1-9]\d* total=\d+$')]
            elif c['_install_phase'] == 'install':
                out += [install.step('published', install.SETUP + 'complete fixture$')]
            else:
                out += [install.step('shutdown', install.FIRSTBOOT + 'fixture-ready$',
                                     [install.keys('f10', .01)], arm='shutdown'),
                        install.step('off', wait_event='SHUTDOWN')]
            for step in out: step['timeout'] = 3
            return out
        def boot(*args, **kw):
            c = args[2]; phases.append(c['_install_phase'])
            hook = (['[console] [setup] install fixture',
                     '[console] [setup] progress phase=3 bytes=1048576 total=9999999']
                    if c['_install_phase'] == 'interrupt' else
                    ['[console] [setup] complete fixture'] if c['_install_phase'] == 'install' else
                    ['[console] [firstboot] fixture-ready'])
            if error: hook = [error]
            self.script.write_text(json.dumps({'normal_boot': True, 'records': ['SELECT_READY'], 'writer': True,
                'on_key': {'n': hook, 'f10': [{'qmp_event': {'event': 'SHUTDOWN', 'data': {'reason': 'guest-shutdown'}}}]}}))
            return runner._run_boot(*args, **kw)
        def disk(*args):
            self.assertIsNotNone(host.process.poll(), 'disk oracle ran on a live guest')
            return {'persistence': {'file': 'file', 'file_sha256': 'hash', 'settings': 'settings', 'setting': 'tile'}}
        with patch.dict(os.environ, CIUKI_FAKE_SCRIPT=str(self.script)), \
             patch.object(runner, 'git_identity', return_value={'revision': 'fixture', 'dirty': False}), \
             patch.object(install, 'steps', side_effect=compact_steps), \
             patch.object(install, 'disk_check', side_effect=disk), \
             res.ExclusiveLock(self.root / 'common.lock'):
            result, parent = install.run_case(self.root, 'suite', case(variant), self.profile, self.iso,
                str(ROOT / 'tests/host/fake_qemu.py'), self.bios, host, False, str(self.img), boot, runner.sha)
        if error:
            self.assertEqual(result['outcome'], 'fail')
            self.assertIn(error, result['reason'])
            self.assertFalse(host.scope_pids(self.cgroup))
            self.assertEqual(len(result['installation_boots']), 1)
            self.assertFalse(result['installation_boots'][0]['timeout']['occurred'])
            return result
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertFalse(host.scope_pids(self.cgroup))
        self.assertEqual(phases[-3:], ['install', 'firstboot', 'persisted'])
        self.assertFalse(list(parent.glob('**/*.qcow2')))
        for row in result['installation_boots']:
            self.assertTrue(row['cleanup']['clean']); self.assertIsNone(row['selector'])
            self.assertEqual(row['image']['sha256'], row['image']['sha256_after'])
            self.assertIn('MemoryMax=1500M', row['qemu']['scope_arguments'])
        return result

    def test_real_runner_three_launches_and_shutdown_events(self): self.run_boundary('default')
    def test_real_runner_setup_error_fails_without_a_page_timeout_or_further_boots(self):
        self.run_boundary('default', '[console] [setup] error class=2 errno=0 phase=0 attempt=0 lba=0 count=0 retryable=0 path=System')
    def test_real_runner_second_disk_survives_all_launches(self):
        result = self.run_boundary('second-disk')
        self.assertTrue(all(b['second_disk']['unchanged'] for b in result['installation_boots']))
    def test_real_runner_kills_only_owned_scope_and_restarts_same_disk(self):
        result = self.run_boundary('interrupted')
        self.assertEqual(result['installation_boots'][0]['cut_point']['bytes'], 1048576)
        self.assertEqual(len(result['installation_boots']), 4)


if __name__ == '__main__': unittest.main()

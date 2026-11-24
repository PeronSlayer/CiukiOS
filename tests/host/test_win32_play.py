"""Authored PE inputs and synthetic call/measurement traces; never guest proof."""
import copy
import hashlib
import json
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(ROOT / 'tests/host'))
from scripts.win32 import acceptance_census as ac, fixtures
import win32_play as play
from win32_evidence import Parser, EvidenceError
from test_win32_evidence import canned, wire, HOST, IMAGE, PAYLOAD


class PlayTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.providers = self.root / 'providers'; self.providers.mkdir()
        (self.providers / 'provider.dll').write_bytes(fixtures.synthetic({'id': 'provider', 'features': ['dll', 'exports']}))
        self.binary = self.root / 'authored.exe'
        self.binary.write_bytes(fixtures.synthetic({'id': 'importer', 'features': ['import-name']}))
        self.coverage = self.root / 'provider-coverage.json'
        self.coverage.write_text(json.dumps({'exports': [{'name': 'FixtureValue', 'status': 'implemented', 'directive': 'f5-test'}]}))
        self.record = {'id': 'play-01', 'probe': 'win32-fixture', 'scene': 'default-play',
            'payload_sha256': PAYLOAD,
            'paths': sorted(play.PATHS), 'binaries': [{'path': 'authored.exe',
                'sha256': hashlib.sha256(self.binary.read_bytes()).hexdigest()}],
            'providers': ['providers'], 'coverage': ['provider-coverage.json'],
            'requirements': [], 'exit_codes': [0], 'hardware_policy': None}

    def resolver(self):
        return play.resolver_for(self.record, self.root)

    def test_missing_private_workload_is_explicit_and_never_falls_back(self):
        spec = {'manifest': play.PRIVATE + '/workloads.json', 'record': 'play-11'}
        with self.assertRaisesRegex(ValueError, 'workload missing in this checkout: legacy/local/win32-play/workloads.json'):
            play.load(spec, self.root)
        # A symlink to another checkout must be rejected before reading it.
        outside = self.root / 'another-checkout'
        (outside / play.PRIVATE).mkdir(parents=True)
        (outside / spec['manifest']).write_text('private data must never be read')
        (self.root / 'legacy/local').mkdir(parents=True)
        (self.root / play.PRIVATE).symlink_to(outside / play.PRIVATE, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, 'symlink'):
            play.load(spec, self.root)

    def parser(self, mutate=None, trace=None):
        rows = [r for r in canned() if r.get('segment') not in ('install', 'uninstall') and r.get('case') != 'install']
        at = next(i for i, r in enumerate(rows) if r.get('case') == 'loader')
        rows[at:at] = [
            {'event': 'DATA', 'case': 'launch', 'segment': 'start', 'pid': 7, 'kind': 'command', 'id': 1},
            {'event': 'DATA', 'case': 'name', 'segment': 'start', 'id': 1, 'field': 'path',
             'offset': 0, 'bytes': 8, 'hex': b'GAME.EXE'.hex()}]
        at = next(i for i, r in enumerate(rows) if r.get('case') == 'frames')
        rows[at:at] = [
            {'event': 'DATA', 'case': 'audio_open', 'segment': 'play', 'pid': 7, 'stream_id': 1, 'rate': 44100, 'channels': 1},
            {'event': 'DATA', 'case': 'cpu', 'segment': 'play', 'pid': 7, 'busy_ms': 90000, 'elapsed_ms': 180000},
            *[{'event': 'DATA', 'case': 'path', 'segment': 'play', 'pid': 7, 'kind': kind, 'status': 'PASS'} for kind in sorted(play.PATHS - {'exit'})]]
        at = next(i for i, r in enumerate(rows) if r.get('case') == 'process' and r.get('op') == 'exit')
        rows.insert(at, {'event': 'DATA', 'case': 'path', 'segment': 'exit', 'pid': 7, 'kind': 'exit', 'status': 'PASS'})
        if mutate:
            mutate(rows)
        parser = Parser('1234abcd', self.record['probe'], IMAGE, PAYLOAD, 'default-play')
        for i, row in enumerate(rows, 1):
            parser.feed(wire(row, i, self.record['probe']))
        lines = [b'[win32] start pid=7 exe=GAME.EXE pe=0:0',
            b'[win32] demand pid=7 op=begin version=1',
            b'[win32] demand pid=7 op=library dll=provider.dll symbol=- ok=1',
            b'[win32] demand pid=7 op=lookup dll=provider.dll symbol=#7 ok=1',
            b'[win32] demand pid=7 op=end count=2 dropped=0',
            b'[win32] exit pid=7 code=00000000 reason=normal peak_commit=123456']
        if trace:
            trace(lines)
        for line in lines:
            parser.observe_line(line)
        return parser

    def verdict(self, parser=None):
        return play.evaluate(self.record, parser or self.parser(), HOST, self.resolver(), self.root)

    def test_plan_private_generic_identity_and_all_path_categories(self):
        plan = {'schema_version': 1, 'records': [self.record]}
        self.assertEqual(play.validate(plan), plan)
        folder = self.root / play.PRIVATE; folder.mkdir(parents=True)
        (folder / 'workloads.json').write_text(json.dumps(plan))
        self.assertEqual(play.load({'manifest': play.PRIVATE + '/workloads.json', 'record': 'play-01'}, self.root), self.record)
        for change in (lambda p: p['records'][0].update(id='private-title'),
                       lambda p: p['records'][0]['paths'].remove('network'),
                       lambda p: p['records'].append(copy.deepcopy(p['records'][0]))):
            bad = copy.deepcopy(plan); change(bad)
            with self.assertRaises(ValueError): play.validate(bad)
        with self.assertRaises(ValueError): play.load({'manifest': 'provider-coverage.json', 'record': 'play-01'}, self.root)

    def test_real_pe_normal_ordinal_delay_census_and_runtime_alias(self):
        rows = play.static_demand(self.record, self.resolver(), self.root)
        self.assertEqual([(r['dll'], r['symbol'], r['resolution']) for r in rows],
                         [('provider.dll', 'FixtureValue', 'implemented')])
        # A genuine PE export table supplies the #7 alias; no guessed name.
        result = self.verdict()
        self.assertEqual(result['outcome'], 'pass', result)
        self.assertEqual(next(r for r in result['demand']['rows'] if r['symbol'] == '#7')['resolution'], 'implemented')
        self.binary.write_bytes(fixtures.synthetic({'id': 'mixed', 'features': ['import-mixed', 'delay']}))
        self.record['binaries'][0]['sha256'] = hashlib.sha256(self.binary.read_bytes()).hexdigest()
        rows = play.static_demand(self.record, self.resolver(), self.root)
        self.assertIn('#11', [r['symbol'] for r in rows])
        llvm = subprocess.run(['llvm-readobj', '--coff-imports', str(self.binary)], check=True, capture_output=True, text=True)
        self.assertIn('provider.dll', llvm.stdout)
        self.assertEqual(self.verdict()['outcome'], 'not_run')

    def test_hash_mismatch_traversal_and_symlink_are_refused(self):
        self.binary.write_bytes(self.binary.read_bytes() + b'changed')
        with self.assertRaisesRegex(ValueError, 'hash mismatch'): self.verdict()
        for path in ('../outside', '/outside'):
            with self.assertRaises(ValueError): play.local_file(path, self.root)
        (self.root / 'link').symlink_to(self.binary)
        with self.assertRaises(ValueError): play.local_file('link', self.root)

    def test_required_clean_failure_named_ordinal_stub_and_optional_probe(self):
        self.coverage.write_text(json.dumps({'FixtureValue': 'unsupported; clean error'}))
        # A reasoned directive is needed even for implemented providers;
        # the unsupported codec shape supplies the known module directive.
        self.coverage.write_text(json.dumps({'exports': [{'name': 'FixtureValue', 'status': 'unsupported; clean error', 'directive': 'f5-test'}]}))
        self.assertEqual(self.verdict()['outcome'], 'fail')
        self.record['requirements'] = [{'dll': 'provider.dll', 'symbol': 'FixtureValue',
                                       'required': False, 'reason': 'Optional feature has a working fallback.'}]
        self.assertEqual(self.verdict()['outcome'], 'pass')
        self.record['requirements'][0]['required'] = True
        self.assertEqual(self.verdict()['outcome'], 'fail')
        self.record['requirements'] = []
        parser = self.parser(trace=lambda ls: ls.insert(-1, b'[win32] stub provider.dll!FixtureValue pid=7 tid=1'))
        self.assertEqual(self.verdict(parser)['outcome'], 'fail')

    def test_missing_failed_lookup_optional_miss_and_uncovered_branch(self):
        parser = self.parser(trace=lambda ls: ls.__setitem__(3,
            b'[win32] demand pid=7 op=lookup dll=provider.dll symbol=Optional ok=0'))
        self.assertEqual(self.verdict(parser)['outcome'], 'fail')
        self.record['requirements'] = [{'dll': 'provider.dll', 'symbol': 'Optional', 'required': False, 'reason': 'Feature probe.'}]
        self.assertEqual(self.verdict(parser)['outcome'], 'pass')
        self.record['requirements'] = [{'dll': 'provider.dll', 'symbol': 'NeverLookedUp', 'required': True, 'reason': 'Required intro helper.'}]
        self.assertEqual(self.verdict()['outcome'], 'not_run')

    def test_loss_missing_end_overflow_and_unrelated_pid_cannot_supply_evidence(self):
        mutations = [lambda ls: ls.pop(4),
                     lambda ls: ls.__setitem__(4, b'[win32] demand pid=7 op=end count=3 dropped=0'),
                     lambda ls: ls.__setitem__(4, b'[win32] demand pid=7 op=end count=2 dropped=1'),
                     lambda ls: ls.__setitem__(1, b'[win32] demand pid=8 op=begin version=1')]
        for change in mutations:
            with self.subTest(change=change):
                self.assertEqual(self.verdict(self.parser(trace=change))['outcome'], 'not_run')

    def test_first_frame_silence_missing_path_cpu_and_forced_exit_cannot_pass(self):
        def remove(case):
            return lambda rows: rows.__setitem__(slice(None), [r for r in rows if r.get('case') != case])
        for case in ('path', 'cpu', 'audio', 'fps', 'commit', 'progress', 'input'):
            with self.subTest(case=case):
                self.assertNotEqual(self.verdict(self.parser(mutate=remove(case)))['outcome'], 'pass')
        def silent(rows):
            next(r for r in rows if r.get('case') == 'audio')['non_silent_frames'] = 0
        self.assertEqual(self.verdict(self.parser(mutate=silent))['outcome'], 'fail')
        parser = self.parser(trace=lambda ls: ls.__setitem__(-1, b'[win32] exit pid=7 code=00000000 reason=killed'))
        self.assertEqual(self.verdict(parser)['outcome'], 'fail')
        self.assertEqual(play.evaluate(self.record, self.parser(), HOST, self.resolver(), self.root, hardware=True)['outcome'], 'not_run')

    def test_malformed_cpu_and_path_records_are_rejected(self):
        def bad_cpu(rows):
            next(r for r in rows if r.get('case') == 'cpu')['busy_ms'] = 180001
        with self.assertRaises(EvidenceError): self.parser(mutate=bad_cpu)
        def bad_path(rows):
            next(r for r in rows if r.get('case') == 'path')['kind'] = 'export-present'
        with self.assertRaises(EvidenceError): self.parser(mutate=bad_path)

    def test_timeout_payload_conflicting_aliases_and_unknown_trace_never_pass(self):
        self.assertEqual(play.evaluate(self.record, self.parser(), HOST, self.resolver(), self.root, timeout=True)['outcome'], 'fail')
        self.record['payload_sha256'] = 'f'*64
        with self.assertRaisesRegex(ValueError, 'identity mismatch'): self.verdict()
        self.record['payload_sha256'] = PAYLOAD
        self.record['requirements'] = [
            {'dll': 'provider.dll', 'symbol': 'FixtureValue', 'required': False, 'reason': 'Optional'},
            {'dll': 'provider.dll', 'symbol': '#7', 'required': True, 'reason': 'Required'}]
        with self.assertRaisesRegex(ValueError, 'conflicting ordinal/name'): self.verdict()
        self.record['requirements'] = []
        with self.assertRaisesRegex(ValueError, 'unknown demand operation'):
            self.verdict(self.parser(trace=lambda ls: ls.insert(3, b'[win32] demand pid=7 op=unknown')))

    def test_unhandled_required_stub_fails_and_reasoned_optional_stub_is_retained(self):
        def stub(rows):
            at = next(i for i,r in enumerate(rows) if r.get('case') == 'frames')
            rows.insert(at, {'event': 'DATA', 'case': 'stub', 'segment': 'play', 'pid': 7,
                             'dll': 'provider.dll', 'name': 'Optional', 'handled': 0})
        parser = self.parser(mutate=stub)
        self.assertEqual(self.verdict(parser)['outcome'], 'fail')
        self.record['requirements'] = [{'dll': 'provider.dll', 'symbol': 'Optional',
                                       'required': False, 'reason': 'Unused optional feature.'}]
        self.assertEqual(self.verdict(parser)['outcome'], 'pass')

    def capture(self):
        folder = self.root / play.PRIVATE; folder.mkdir(parents=True)
        (folder / 'workloads.json').write_text(json.dumps({'schema_version': 1, 'records': [self.record]}))
        parser = self.parser()
        serial = b''.join(wire(r, i, self.record['probe']) for i, r in enumerate(parser.records, 1))
        for kind, rows in parser.kernel.items():
            for row in rows:
                serial += ('[win32] ' + kind + ' ' + ' '.join(k+'='+v for k,v in row.items() if k != 'kind') + '\n').encode()
        (folder / 'serial.log').write_bytes(serial)
        (folder / 'identity.json').write_text(json.dumps({'run': '1234abcd', 'probe': self.record['probe'],
            'image_sha256': IMAGE, 'payload_sha256': PAYLOAD, 'scene': self.record['scene'], 'host_checks': HOST}))
        return {'manifest': play.PRIVATE + '/workloads.json', 'record': 'play-01',
                'serial': play.PRIVATE + '/serial.log', 'identity': play.PRIVATE + '/identity.json'}

    def test_acceptance_replays_capture_and_refuses_first_frame_or_other_image(self):
        import acceptance
        spec = self.capture()
        gate = play.verify_capture(spec, IMAGE, self.root)
        self.assertEqual(gate['outcome'], 'pass', gate)
        with self.assertRaisesRegex(ValueError, 'image mismatch'): play.verify_capture(spec, 'c'*64, self.root)
        case = {'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23', 'id': 'authored-play',
            'item': 2, 'timeout': 600, 'title': 'Authored play', 'expected': {'evidence_kind': 'acceptance'},
            'steps': [{'name': 'first-frame', 'check': 'game', 'wait': '^first-frame$'}], 'play_gate': spec}
        acceptance.validate_case(case, self.root)
        session = acceptance.Session(case, '1234abcd', self.root / 'run', self.root)
        session.precheck()
        session.state[0]['status'] = 'pass'  # canned first-frame step completed
        result = {'outcome': 'pass', 'image': {'sha256': IMAGE}}
        self.assertEqual(session.finish(result)['play_gate']['outcome'], 'pass')
        (self.root / spec['serial']).write_text('[display] present_lease=first-frame pid=7\n')
        result = {'outcome': 'pass', 'image': {'sha256': IMAGE}}
        session.finish(result)
        self.assertEqual(result['outcome'], 'not_run')

    def test_runner_references_all_require_private_plans(self):
        import win32_runner
        suite = json.loads((ROOT / 'tests/suites/f5-titles.json').read_text())
        self.assertTrue(all(c['win32'].get('play_gate') for c in suite['cases']))
        for case in suite['cases']:
            with self.assertRaises(win32_runner.Blocked) as caught:
                win32_runner.precheck(case)
            self.assertIn('play_gate_pending', [b['kind'] for b in caught.exception.blockers])

    def test_owner_authored_lan_fixture_can_supply_network_path(self):
        suite = json.loads((ROOT / 'tests/suites/lan-t23.json').read_text())
        folder = self.root / 'tests/suites'; folder.mkdir(parents=True)
        (folder / 'lan-t23.json').write_text(json.dumps(suite))
        recipe = suite['cases'][0]
        hashes = {'lan2-ipx.exe': 'c'*64, 'lan2-directplay.exe': 'd'*64, 'lan2-departure.exe': 'e'*64}
        result = {'suite': 'lan-t23', 'case': recipe['id'], 'outcome': 'pass', 'pes': hashes,
            'image': {'sha256': IMAGE, 'sha256_after': IMAGE}, 'cleanup': {'clean': True},
            'guests': [{'case': g['id'], 'evidence': {'outcome': 'pass', 'cleanup': {'clean': True},
                'image': {'sha256': IMAGE}, 'lan_fixture': {'pes': hashes}}} for g in recipe['guests']]}
        path = self.root / 'lan-result.json'; path.write_text(json.dumps(result))
        host = {**HOST, 'lan_fixture_result': path.name}
        def without_network(rows):
            rows[:] = [r for r in rows if not (r.get('case') == 'path' and r['kind'] == 'network')]
        parser = self.parser(mutate=without_network)
        self.assertEqual(play.evaluate(self.record, parser, host, self.resolver(), self.root)['outcome'], 'pass')
        result['guests'][0]['evidence']['outcome'] = 'fail'; path.write_text(json.dumps(result))
        self.assertEqual(play.evaluate(self.record, parser, host, self.resolver(), self.root)['outcome'], 'fail')
        result['image']['sha256'] = 'e'*64; path.write_text(json.dumps(result))
        with self.assertRaisesRegex(ValueError, 'LAN image mismatch'):
            play.evaluate(self.record, parser, host, self.resolver(), self.root)

    # --- fx-bc-q3gate -------------------------------------------------------
    def intro_excused(self):
        self.record['paths'] = sorted(play.PATHS - {'intro'})
        self.record['not_applicable'] = [{'path': 'intro', 'reason': 'Intro cinematics are decoded inside the title renderer.'}]

    def without_intro(self, rows):
        rows[:] = [r for r in rows if not (r.get('case') == 'path' and r['kind'] == 'intro')]

    def test_intro_not_applicable_is_explicit_reasoned_and_per_record(self):
        parser = self.parser(mutate=self.without_intro)
        self.assertEqual(self.verdict(parser)['outcome'], 'not_run')   # a declared path stays missing
        self.intro_excused()
        other = copy.deepcopy(self.record); other.update(id='play-02', not_applicable=[])
        other['paths'] = sorted(play.PATHS)
        play.validate({'schema_version': 1, 'records': [self.record, other]})
        result = self.verdict(parser)
        self.assertEqual(result['outcome'], 'pass', result)
        self.assertEqual(set(result['not_applicable']), {'intro'})
        # An observed intro failure still fails an excused path.
        def failed_intro(rows):
            for r in rows:
                if r.get('case') == 'path' and r['kind'] == 'intro':
                    r['status'] = 'FAIL'
        self.assertEqual(self.verdict(self.parser(mutate=failed_intro))['outcome'], 'fail')
        for change in (lambda r: r.pop('not_applicable'),                                 # undeclared absence
                       lambda r: r['paths'].append('intro'),                              # both declared and excused
                       lambda r: r['not_applicable'][0].update(reason='n/a'),             # unreasoned
                       lambda r: r['not_applicable'][0].update(path='audio'),             # only the intro path
                       lambda r: r['not_applicable'].append(dict(r['not_applicable'][0]))):
            bad = copy.deepcopy(self.record); change(bad)
            with self.subTest(change=change), self.assertRaises(ValueError):
                play.validate({'schema_version': 1, 'records': [bad, other]})
        # Excused paths never cover the plan's category union.
        with self.assertRaisesRegex(ValueError, 'must cover'):
            play.validate({'schema_version': 1, 'records': [self.record]})
        self.assertNotIn('intro=', play.observer_parameters({**self.record, 'observer': self.observer()}))
        self.assertEqual(int(next(l for l in play.observer_parameters({**self.record, 'observer': self.observer()}).split('\r\n')
                                  if l.startswith('paths='))[6:]) & (1 << play.PATH_ORDER.index('intro')), 0)

    def observer(self):
        return {'exe': 'D:\\GAME\\GAME.EXE', 'renderer': 'gl', 'play_ms': 180000, 'progress_address': 0x00401000,
                'progress_start': 1, 'checkpoint': 'scene-start', 'inputs': [{'id': 1, 'message': 0x100, 'key': 13}]}

    def test_provider_store_must_be_the_one_the_identified_image_carries(self):
        store = self.providers / 'builtin-store.json'
        store.write_text(json.dumps({'dlls': [{'name': 'provider.dll', 'path': 'provider.dll',
            'sha256': hashlib.sha256((self.providers / 'provider.dll').read_bytes()).hexdigest()}]}))
        self.assertEqual(self.verdict()['provider_binding']['status'], 'unverified')
        manifest = self.root / play.BUILD_MANIFEST; manifest.parent.mkdir(parents=True)
        manifest.write_text(json.dumps({'image_sha256': IMAGE, 'win32': {'manifest_sha256': 'e' * 64}}))
        result = self.verdict()
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('provider_store_image_mismatch', result['failures'])
        manifest.write_text(json.dumps({'image_sha256': IMAGE, 'win32': {'manifest_sha256': hashlib.sha256(store.read_bytes()).hexdigest()}}))
        result = self.verdict()
        self.assertEqual((result['outcome'], result['provider_binding']['status']), ('pass', 'match'))
        manifest.write_text(json.dumps({'image_sha256': 'c' * 64, 'win32': {'manifest_sha256': 'e' * 64}}))
        self.assertEqual(self.verdict()['provider_binding']['status'], 'unverified')

    def run_result(self, payload=PAYLOAD, mutate=None):
        self.record['probe'] = 'win32-play'; self.record['id'] = 'play-11'
        folder = self.root / play.PRIVATE; folder.mkdir(parents=True, exist_ok=True)
        (folder / 'workloads.json').write_text(json.dumps({'schema_version': 1, 'records': [self.record]}))
        parser = self.parser(mutate=mutate)
        serial = b''.join(wire(r, i, 'win32-play') for i, r in enumerate(parser.records, 1))
        for kind, rows in parser.kernel.items():
            for row in rows:
                serial += ('[win32] ' + kind + ' ' + ' '.join(k+'='+v for k,v in row.items() if k != 'kind') + '\n').encode()
        run = self.root / 'build/test-runs/f5-play/1234abcd'; run.mkdir(parents=True)
        (run / 'serial.log').write_bytes(serial)
        result = {'run_id': '1234abcd', 'suite': 'f5-play', 'case': 'win32-play-11-qemu-t23', 'probe': 'win32-play',
                  'selector': 'f5:win32-play run=1234abcd', 'outcome': 'pass',
                  'image': {'sha256': IMAGE, 'sha256_after': IMAGE},
                  'artifacts': {'serial.log': {'sha256': hashlib.sha256(serial).hexdigest(), 'size': len(serial)}},
                  'win32': {'tier': 'titles', 'workload': 'play-11', 'scene': 'default-play', 'image_sha256': IMAGE,
                            'payload_sha256': payload, 'host_checks': HOST}}
        (run / 'result.json').write_text(json.dumps(result))
        return run / 'result.json', result

    def test_capture_export_feeds_the_acceptance_replay_and_refuses_other_runs(self):
        path, result = self.run_result()
        spec = {'manifest': play.PRIVATE + '/workloads.json', 'record': 'play-11',
                'serial': play.PRIVATE + '/play-11-serial.log', 'identity': play.PRIVATE + '/play-11-identity.json'}
        identity = play.export_capture(path, spec, self.root)
        self.assertEqual((identity['run'], identity['probe'], identity['payload_sha256']), ('1234abcd', 'win32-play', PAYLOAD))
        self.assertEqual(play.verify_capture(spec, IMAGE, self.root)['outcome'], 'pass')
        for change in (lambda r: r['win32'].update(payload_sha256='f' * 64),
                       lambda r: r['win32'].update(workload='play-12'),
                       lambda r: r.update(probe='win32-sc', selector='f5:win32-sc run=1234abcd'),
                       lambda r: r['image'].update(sha256_after='c' * 64),
                       lambda r: r['artifacts']['serial.log'].update(sha256='0' * 64)):
            bad = copy.deepcopy(result); change(bad); path.write_text(json.dumps(bad))
            with self.subTest(change=change), self.assertRaises(ValueError):
                play.export_capture(path, spec, self.root)

    def test_generic_play_case_names_no_title_and_merges_the_private_capture(self):
        import win32_runner as wr, win32_fixtures
        case = json.loads((ROOT / 'tests/suites/f5-play.json').read_text())['cases'][0]
        self.assertEqual(wr.validate_case(case), 'titles')
        tracked = json.dumps(case) + json.dumps(next(r for r in json.loads((ROOT / 'tests/win32/workloads.json').read_text())['workloads']
                                                   if r['id'] == 'play-11'))
        # No title of the workload manifest, no executable name, no lead path.
        for row in json.loads((ROOT / 'tests/win32/workloads.json').read_text())['workloads']:
            if row['id'] != 'play-11':
                self.assertNotRegex(tracked.lower(), r'\b' + re.escape(row['title'].lower().split()[0].rstrip(':')) + r'\b')
        self.assertNotRegex(tracked.lower(), r'\.exe|lead-scratch')
        for key, value in (('script', 'tests/win32/scripts/x.json'), ('screens', {}), ('edition', 'x')):
            bad = copy.deepcopy(case); bad['win32'][key] = value
            with self.assertRaises(wr.res.Refusal): wr.validate_case(bad)
        bad = copy.deepcopy(case); bad['win32']['launch']['path'] = 'D:\\GAME.EXE'
        with self.assertRaises(wr.res.Refusal): wr.validate_case(bad)
        # Without the private plan (or its capture/observer) nothing runs.
        with self.assertRaises(wr.Blocked) as caught: wr.precheck(case, self.root)
        self.assertEqual([b['kind'] for b in caught.exception.blockers], ['play_gate_pending'])
        # Mirror the tracked manifests into the authored root, then supply a
        # private capture block: the merged case is fully validated.
        for name in ('tests/win32/workloads.json',):
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_bytes((ROOT / name).read_bytes())
        source = json.loads((ROOT / 'tests/win32/scripts/diablo-shareware-title.json').read_text())
        script = {**source, 'workload': 'play-11', 'status': 'reference-qualified'}
        folder = self.root / play.PRIVATE; folder.mkdir(parents=True)
        (folder / 'play-11-script.json').write_text(json.dumps(script))
        title = json.loads((ROOT / 'tests/suites/f5-titles.json').read_text())['cases'][0]['win32']
        screens = {k: {**v, 'sha256': 'a' * 64} for k, v in title['screens'].items() if k != 'focus-desktop'}
        checkpoints = [c for c in title['checkpoints'] if c['screen'] in screens]
        script['segments'] = [seg for seg in script['segments'] if seg['name'] != 'focus']
        (folder / 'play-11-script.json').write_text(json.dumps(script))
        self.record.update(id='play-11', probe='win32-play', observer=self.observer(),
                           capture={'script': play.PRIVATE + '/play-11-script.json', 'screens': screens,
                                    'checkpoints': checkpoints, 'progress': title['progress'], 'edition': 'private'})
        other = copy.deepcopy(self.record); other['id'] = 'play-03'; del other['capture']
        (folder / 'workloads.json').write_text(json.dumps({'schema_version': 1, 'records': [self.record, other]}))
        merged = wr.private_case(case, self.root)
        self.assertEqual(merged['win32']['launch']['path'], self.observer()['exe'])
        self.assertEqual(wr.validate_case(merged, self.root), 'titles')
        self.assertEqual(wr.load_script(merged, self.root)[0], folder / 'play-11-script.json')
        # A tracked script path is refused for a private capture.
        moved = copy.deepcopy(merged); moved['win32']['script'] = 'tests/win32/scripts/diablo-shareware-title.json'
        with self.assertRaises(wr.res.Refusal): wr.load_script(moved, self.root)
        # The mastered tree lives beside the private plan.
        row = win32_fixtures.workload_row('play-11', self.root)
        self.assertEqual(win32_fixtures.source_directory(row, case['fixtures'][0], self.root), folder / 'play-11' / 'installed')
        # With every private field present the generic case has no blocker.
        selector = self.root / 'src/kernel/probes/selector.c'; selector.parent.mkdir(parents=True)
        selector.write_bytes((ROOT / 'src/kernel/probes/selector.c').read_bytes())
        wr.precheck(case, self.root)
        del self.record['observer']
        (folder / 'workloads.json').write_text(json.dumps({'schema_version': 1, 'records': [self.record, other]}))
        with self.assertRaises(wr.Blocked) as caught: wr.precheck(case, self.root)
        self.assertEqual([b['kind'] for b in caught.exception.blockers], ['play_gate_pending'])

    def test_application_local_multimodule_hashes_and_transitive_imports(self):
        folder = self.root / play.PRIVATE / 'play-01/installed/app'
        folder.mkdir(parents=True)
        app = folder / 'app.exe'
        app.write_bytes(fixtures.synthetic({'id': 'app', 'features': ['import-name'], 'dll': 'local.dll'}))
        library = folder / 'local.dll'
        library.write_bytes(fixtures.synthetic({'id': 'local', 'features': ['dll', 'exports', 'import-name']}))
        pin = lambda path: {'path': path.relative_to(self.root).as_posix(), 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
        self.record['binaries'] = [pin(app)]
        self.record['application_local'] = {'directory': folder.relative_to(self.root).as_posix(), 'dlls': [pin(library)]}
        rows = play.static_demand(self.record, self.resolver(), self.root)
        self.assertEqual([(r['dll'], r['resolution']) for r in rows],
                         [('local.dll', 'implemented'), ('provider.dll', 'implemented')])
        self.assertEqual(self.resolver().resolve('LOCAL.DLL', '#7')['provider'], 'application-local')
        self.assertEqual(self.verdict()['outcome'], 'pass')
        # An export table closes local demand only for the pinned bytes.
        library.write_bytes(library.read_bytes() + b'changed')
        result = self.verdict()
        self.assertEqual(result['outcome'], 'not_run')
        self.assertIn('application-local-hash-mismatch:local.dll', result['missing'])
        self.record['application_local']['dlls'] = []
        self.assertIn('application-local-hash-unrecorded:local.dll', self.verdict()['missing'])
        library.unlink()
        self.record['application_local']['dlls'] = [pin(app) | {'path': library.relative_to(self.root).as_posix()}]
        self.assertIn('application-local-file-absent:local.dll', self.verdict()['missing'])

    @staticmethod
    def timing(rows, p10=20000, gaps=(), dropped=0):
        index = next(i for i, r in enumerate(rows) if r.get('case') == 'frames')
        rows[index:index] = [
            {'event': 'DATA', 'case': 'timing', 'segment': 'play', 'pid': 7,
             'p10_us': p10, 'gap_count': len(gaps), 'gap_dropped': dropped},
            *[{'event': 'DATA', 'case': 'gap', 'segment': 'play', 'pid': 7, 'start_ms': a, 'end_ms': b} for a, b in gaps]]

    def test_hardware_relative_t23_policy_exact_boundaries_and_loading_epochs(self):
        path, _ = self.run_result(mutate=self.timing)
        spec = {'manifest': play.PRIVATE + '/workloads.json', 'record': 'play-11',
                'serial': play.PRIVATE + '/t23-serial.log', 'identity': play.PRIVATE + '/t23-identity.json'}
        identity = play.export_capture(path, spec, self.root)
        identity['profile'] = 't23'
        (self.root / spec['identity']).write_text(json.dumps(identity))
        self.record['hardware_policy'] = {'reference': spec, 'loading_epochs': []}
        def verdict(p10=25000, gaps=(), dropped=0, fps=24000):
            def mutate(rows):
                self.timing(rows, p10, gaps, dropped)
                for row in rows:
                    if row.get('case') == 'frames': row['game_frames'] = fps * 180000 // 1000000
                    if row.get('case') == 'fps': row.update(avg_milli=fps, samples=fps * 180000 // 1000000)
            return play.evaluate(self.record, self.parser(mutate=mutate), HOST, self.resolver(), self.root, hardware=True)
        self.assertEqual(verdict()['outcome'], 'pass') # 80% FPS and 125% p10, inclusive
        self.assertIn('hardware_average_fps', verdict(fps=23900)['failures'])
        self.assertIn('hardware_p10_frame_time', verdict(p10=25001)['failures'])
        self.assertIn('hardware_frame_gap', verdict(gaps=[(500, 1000)])['failures'])
        self.record['hardware_policy']['loading_epochs'] = [{'start_ms': 300, 'end_ms': 800}]
        self.assertEqual(verdict(gaps=[(500, 1000)])['outcome'], 'pass') # play begins at 200 ms
        self.record['hardware_policy']['loading_epochs'] = [{'start_ms': 551, 'end_ms': 800}]
        self.assertIn('hardware_frame_gap', verdict(gaps=[(500, 1000)])['failures'])
        self.assertEqual(verdict(dropped=1)['outcome'], 'not_run')
        self.assertEqual(verdict(gaps=[(100, 900)])['outcome'], 'not_run')
        identity['profile'] = 'qemu-t23'
        (self.root / spec['identity']).write_text(json.dumps(identity))
        self.assertEqual(verdict()['outcome'], 'not_run')
        identity.update(profile='t23', image_sha256='f'*64)
        (self.root / spec['identity']).write_text(json.dumps(identity))
        self.assertEqual(verdict()['outcome'], 'not_run')

    def test_play_case_script_and_screen_deadlines_share_acceptance_guest_clock(self):
        import win32_runner as wr
        from acceptance import GuestTime
        session = wr.Session.__new__(wr.Session)
        session.parser = Parser('1234abcd', 'win32-play', IMAGE, PAYLOAD, 'default-play')
        self.assertIsInstance(session.parser.guest_time, GuestTime)
        session.parser.guest_time.host_origin = 1000
        session.tier = 'titles'
        session.script = {'timeout_ms': 580000}
        session.player = type('Player', (), {'started_at': 0})()
        now = [0]
        session.parser.clock = lambda: now[0]
        session.parser.feed(b'[kernel] tick_ms=0')
        now[0] = 2
        session.parser.feed(b'[kernel] tick_ms=1000')
        clock = session.parser.guest_time
        self.assertEqual(clock.rate, .5)
        self.assertFalse(clock.expired(1600, 600, 1600))
        self.assertTrue(clock.expired(1600, 600, 2200))
        self.assertFalse(session.script_expired(600000))
        self.assertTrue(session.script_expired(1160000))
        wait = {'started_ms': 2000, 'timeout_ms': 30000}
        self.assertFalse(session.screen_expired(wait, 33000))
        self.assertTrue(session.screen_expired(wait, 62000))
        # Stop emitting timestamps: the same finite 0.1..4 bound still applies.
        self.assertTrue(clock.expired(1600, 600, 7000))
        # Protocol guest_ms samples are absolute, and update the shared clock.
        now[0] = 4
        session.parser.feed(wire({'event': 'BEGIN', 'image_sha256': IMAGE}, 1, 'win32-play'))
        session.parser.feed(wire({'event': 'DATA', 'case': 'identity', 'payload_sha256': PAYLOAD,
                                 'scene': 'default-play'}, 2, 'win32-play'))
        session.parser.feed(wire({'event': 'DATA', 'case': 'segment', 'segment': 'start', 'op': 'begin',
                                 'guest_ms': 2000, 'icount': 0}, 3, 'win32-play'))
        self.assertEqual(clock.last_serial_guest_ms, 2000)
        self.assertEqual(clock.rate, .5)
        # The guest controller already has the required 560 guest-second cap.
        controller = (ROOT / 'src/kernel/probes/play_title_probe.inc').read_text()
        self.assertIn('deadline=g_ticks+560000;', controller)
        self.assertIn('g_ticks<deadline', controller)

    def reference_result(self):
        # Author a complete reference-run result with actual PPM bytes and serial.
        def launch(rows):
            for row in rows:
                if row.get('case') == 'name' and row.get('id') == 1:
                    raw = self.observer()['exe'].encode()
                    row.update(bytes=len(raw), hex=raw.hex())
                if row.get('case') == 'progress': row['checkpoint'] = 'scene-start'
        path, result = self.run_result(mutate=launch)
        private = self.root / play.PRIVATE
        for name in ('tests/win32/workloads.json', 'src/kernel/probes/selector.c'):
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_bytes((ROOT / name).read_bytes())
        script = {'schema_version': 1, 'clock': 'host-monotonic-ms', 'timeout_ms': 580000,
                  'workload': 'play-11', 'scene': 'default-play', 'status': 'reference-pending',
                  'segments': [{'name': 'start', 'steps': [
                      {'input_id': 1, 'at_ms': 0, 'measure_latency': True, 'events': [
                          {'type': 'key', 'data': {'down': True, 'key': {'type': 'qcode', 'data': 'ret'}}}]},
                      {'input_id': 2, 'at_ms': 50, 'events': [
                          {'type': 'key', 'data': {'down': False, 'key': {'type': 'qcode', 'data': 'ret'}}}]}]},
                      {'name': 'play', 'steps': []}, {'name': 'exit', 'steps': []}]}
        script_path = private / 'script.json'; script_path.write_text(json.dumps(script))
        screens = {name: {'role': role, 'region': [0, 0, 1, 1]} for name, role in
                   [('menu', 'menu'), ('play-a', 'play'), ('play-b', 'play'), ('desktop', 'desktop')]}
        checkpoints = [{'name': name, 'screen': name, 'after': {'case': 'segment', 'segment': 'play', 'op': 'begin'}} for name in screens]
        capture = {'script': script_path.relative_to(self.root).as_posix(), 'screens': screens, 'edition': 'Authored fixture',
                   'checkpoints': checkpoints, 'progress': {'checkpoints': ['play-a', 'play-b'], 'must_differ': True}}
        request = {'observer': self.observer(), 'capture': capture}
        request_path = private / 'reference.json'; request_path.write_text(json.dumps(request))
        result['outcome'] = 'not_run'
        result['reason'] = 'private play reference collected; review frames and adopt explicitly'
        result['timeout'] = {'occurred': False}
        result['win32'].update(script={'path': capture['script'], 'sha256': hashlib.sha256(script_path.read_bytes()).hexdigest()},
            checkpoints_triggered=list(screens), frames=[], play_reference={'request': request_path.relative_to(self.root).as_posix(),
                'sha256': hashlib.sha256(request_path.read_bytes()).hexdigest(), **copy.deepcopy(request)})
        for i, name in enumerate(screens):
            pixels = bytes([i+1, 0, 0]) * (256 * 300)
            ppm = b'P6\n256 300\n255\n' + pixels
            filename = 'screen-' + name + '.ppm'
            (path.parent / filename).write_bytes(ppm)
            result['artifacts'][filename] = {'sha256': hashlib.sha256(ppm).hexdigest()}
            result['win32']['frames'].append({'name': name, 'region_sha256': hashlib.sha256(pixels[:3]).hexdigest(), 'calibration': True})
        path.write_text(json.dumps(result))
        return path, result, {'manifest': play.PRIVATE + '/workloads.json', 'record': 'play-11'}

    def test_reference_adoption_replays_and_preserves_hardlinks(self):
        import win32_runner as wr
        path, result, spec = self.reference_result()
        plan = self.root / spec['manifest']
        hardlink = plan.with_name('hardlink.json'); hardlink.hardlink_to(plan)
        case = json.loads((ROOT / 'tests/suites/f5-play.json').read_text())['cases'][0]
        # This launches a reference without first adopting a guessed observer.
        reference_case = {**case, '_win32_play_reference': play.PRIVATE + '/reference.json'}
        wr.precheck(reference_case, self.root)
        self.assertNotIn('observer', play.load(spec, self.root))
        adopted = play.adopt_reference(path, spec, self.root)
        self.assertEqual(adopted['run'], result['run_id'])
        record = play.load(spec, self.root)
        self.assertEqual(record['observer'], self.observer())
        self.assertEqual(hardlink.read_bytes(), plan.read_bytes())
        self.assertTrue(all(c['sha256'] for c in record['capture']['screens'].values()))
        script = json.loads((self.root / record['capture']['script']).read_text())
        self.assertEqual(script['status'], 'reference-qualified')
        wr.precheck(case, self.root)
        capture_spec = {**spec, 'serial': play.PRIVATE + '/play-11-serial.log', 'identity': play.PRIVATE + '/play-11-identity.json'}
        self.assertEqual(play.verify_capture(capture_spec, IMAGE, self.root)['outcome'], 'pass')

    def test_reference_adoption_refuses_missing_pins_capture_or_changed_inputs(self):
        path, result, spec = self.reference_result()
        baseline = (self.root / spec['manifest']).read_bytes()
        for change in (lambda r: r['win32'].pop('play_reference'),
                       lambda r: r['artifacts'].pop('serial.log'),
                       lambda r: r['artifacts'].pop('screen-menu.ppm'),
                       lambda r: r['win32'].update(frames=[]),
                       lambda r: r['win32']['script'].update(sha256='0'*64),
                       lambda r: r['win32']['play_reference'].update(sha256='0'*64),
                       lambda r: r['win32'].update(checkpoints_triggered=[]),
                       lambda r: r['win32']['host_checks'].update(game_progress=False)):
            bad = copy.deepcopy(result); change(bad); path.write_text(json.dumps(bad))
            with self.subTest(change=change), self.assertRaises((ValueError, EvidenceError)):
                play.adopt_reference(path, spec, self.root)
            self.assertEqual((self.root / spec['manifest']).read_bytes(), baseline)
        path.write_text(json.dumps(result))
        (path.parent / 'screen-menu.ppm').unlink()
        with self.assertRaisesRegex(ValueError, 'screen capture absent'):
            play.adopt_reference(path, spec, self.root)

    def test_codec_inventory_classifies_clean_failures_and_constants(self):
        self.assertEqual(list(ac.coverage_rows({'dlls': [{'name': 'msvfw32.dll', 'coverage': {
            'ICOpen': 'implemented', 'ICDraw': 'unsupported; clean error', 'GUID': 'constant'}}]})), [
                ('msvfw32.dll', 'ICOpen', 'implemented', None),
                ('msvfw32.dll', 'ICDraw', 'unsupported', None),
                ('msvfw32.dll', 'GUID', 'implemented', None)])


if __name__ == '__main__':
    unittest.main()

"""fx-updatedist round 3 (item 8): the host-testable parts of the CiukiOS Update QEMU scenarios
(scripts/test/update_scenario.py, tests/suites/f9-update.json): suite selection and validation, the
signed inputs (taken by name, a key file refused unopened, signature against the trusted public key,
sizes, SHA-256, sequences, expiry), the generated acceptance steps, the guest setup files on the FAT
stick (HOSTS, the machine trust store, update.cfg on the qemu channel), the fixture serving the
inputs (feed, replay feed, a cut download resumed with Range), the QEMU arguments and the verdict.
No QEMU, no production key: a P-256 key generated in the test signs the feeds.
SPDX-License-Identifier: MIT"""
import datetime as dt
import http.client
import json
import re
import os
from pathlib import Path
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance  # noqa: E402
import https_fixture  # noqa: E402
import resources as res  # noqa: E402
import run  # noqa: E402
import update_scenario as us  # noqa: E402

TOOLS = all(shutil.which(t) for t in ('openssl', 'mkfs.fat', 'mcopy', 'mtype'))
SUITE = json.loads((ROOT / 'tests/suites/f9-update.json').read_text())


def package(files=("/System/VMM.ELF", "/Programs/x"), payload=b"p" * 5000) -> bytes:
    manifest = "\n".join(["cup=1", "version=1.0 Beta 2", "target_identity=" + "b" * 64, "apply=restart",
                          *(f"file add 10 {'c' * 64} {f}" for f in files)]).encode()
    signature = b"s" * 72
    return struct.pack("<4sIII", b"CUP1", len(manifest), len(signature), len(payload)) + manifest + signature + payload


@unittest.skipUnless(TOOLS, 'needs openssl, dosfstools, mtools')
class ScenarioTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / 'build/test-runs').mkdir(parents=True, exist_ok=True)
        cls.runs = Path(tempfile.mkdtemp(prefix='update-scenario-', dir=ROOT / 'build/test-runs'))
        cls.key, cls.pub = cls.runs / 'k' / 'k.pem', cls.runs / 'k' / 'p.pem'
        cls.key.parent.mkdir()
        subprocess.run(['openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-noout', '-out', cls.key], check=True,
                       capture_output=True, timeout=60)
        subprocess.run(['openssl', 'ec', '-in', cls.key, '-pubout', '-out', cls.pub], check=True, capture_output=True, timeout=60)
        cls.make = us.make_update()

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.runs, ignore_errors=True)

    # ---- helpers ----
    def feed(self, site, sequence, records=(), expires='2027-12-31T00:00:00Z', channel='qemu'):
        header = {'format': '1', 'channel': channel, 'sequence': str(sequence), 'issued': '2026-12-17T10:00:00Z', 'expires': expires}
        text = self.make.feed_text(header, list(records))
        site.mkdir(parents=True, exist_ok=True)
        (site / 'feed.txt').write_bytes(text)
        (site / 'feed.sig').write_bytes(self.make.sign_feed(text, self.key))
        return text

    def tree(self, name, scenario, packages=1, data=None):
        base = self.runs / 'inputs' / name
        site = base / 'updates/qemu'
        records = []
        for n in range(packages):
            blob = data or package()
            (site / 'packages').mkdir(parents=True, exist_ok=True)
            (site / 'packages' / f'p{n}.cup').write_bytes(blob)
            records.append({'from_identity': 'a' * 64, 'from_version': '1.0 Beta 1', 'edition': 'base', 'to_identity': 'b' * 64,
                            'version': '1.0 Beta 2', 'url': f'packages/p{n}.cup', 'size': str(len(blob)),
                            'sha256': __import__('hashlib').sha256(blob).hexdigest(), 'restart': 'restart',
                            'notes_it': 'notes/n-it.html', 'notes_en': 'notes/n-en.html', 'free_space': '9000000'})
        self.feed(site, 5, records)
        (site / 'site.json').write_text('{}\n')
        if scenario == 'rollback':
            self.feed(base / 'updates/replay/qemu', 4)
        return base

    def spec(self, base, scenario):
        return {'scenario': scenario, 'inputs': base.relative_to(ROOT).as_posix()}

    def facts(self, base, scenario, **kw):
        return us.inputs(ROOT, self.spec(base, scenario), pub=self.pub, now=kw.get('now'))

    # ---- suite selection and validation ----
    def test_suite_cases_select_and_validate(self):
        self.assertEqual([c['id'] for c in SUITE['cases']], ['update-check', 'update-resume', 'update-install', 'update-rollback'])
        for case in SUITE['cases']:
            self.assertEqual(run.case_kind(case), 'acceptance')
            self.assertEqual(case['update']['inputs'], 'build/test-runs/update-inputs/' + case['update']['scenario'])
        self.assertEqual(len(run.select_cases(SUITE, ['update-install'])['cases']), 1)
        good = SUITE['cases'][0]
        for bad, why in (({**good, 'update': {**good['update'], 'scenario': 'downgrade'}}, 'scenario'),
                         ({**good, 'update': {**good['update'], 'inputs': '/tmp/x'}}, 'inputs'),
                         ({**good, 'update': {**good['update'], 'inputs': 'build/test-runs/update-inputs/../../x'}}, 'inputs'),
                         ({**good, 'update': {'scenario': 'check'}}, 'scenario, inputs'),
                         ({**good, 'profile': 'qemu-desktop-2002'}, 'profile'),
                         ({**good, 'steps': []}, 'keys'),
                         ({**good, 'timeout': 60}, 'timeout')):
            with self.assertRaisesRegex(res.Refusal, why):
                run.case_kind(bad)

    def test_acceptance_script_selects_the_suite(self):
        """The lead's command (scripts/test/acceptance.sh --suite f9-update) is accepted: --list
        validates the suite as run.py does before a boot, without QEMU or an image."""
        out = subprocess.run(['bash', str(ROOT / 'scripts/test/acceptance.sh'), '--suite', 'f9-update', '--list'],
                             cwd=ROOT, capture_output=True, text=True, timeout=300)
        self.assertEqual(out.returncode, 0, out.stderr[-2000:])
        self.assertIn('f9-update: 4 cases valid', out.stdout)
        refused = subprocess.run(['bash', str(ROOT / 'scripts/test/acceptance.sh'), '--suite', 'f9-nothing', '--list'],
                                 cwd=ROOT, capture_output=True, text=True, timeout=300)
        self.assertEqual(refused.returncode, 2)

    def test_generated_steps(self):
        for scenario in us.SCENARIOS:
            for kernel in (True, False):
                facts = us.placeholder_facts(scenario)
                if facts['records']:
                    facts['records'][0]['kernel'] = kernel
                case = us.generated({**SUITE['cases'][0], 'update': {'scenario': scenario, 'inputs': 'build/test-runs/update-inputs/x'}},
                                    facts, 'feedc0de')
                self.assertEqual(run.case_kind(case), 'acceptance')     # the full acceptance validator
                names = [s.get('name') or s['template'] for s in case['steps']]
                self.assertEqual(names[:5], ['boot', 'usb-ready', 't1-terminal', 't1-focus', 'prep'])
                waits = json.dumps(case['steps'])
                self.assertIn('[update] feed channel=qemu sequence=2 result=0', waits.replace('\\\\', ''))
                self.assertEqual(case['devices'], {'network': 'i82559er'})
                self.assertNotIn('selector', case)                         # a normal boot: no fw_cfg request
                if scenario == 'install':
                    self.assertEqual(case['resets'], 2 if kernel else 1)
                    self.assertIn('t2-focus', names)
                    self.assertIn('target=' + '1' * 64, waits)
                if scenario == 'rollback':
                    self.assertIn('sequence=1 result=-116', waits.replace('\\\\', ''))
                if scenario == 'resume':
                    self.assertIn('cache verify bytes=100000 result=0', waits.replace('\\\\', ''))

    # ---- signed inputs ----
    def test_inputs_taken_by_name_and_checked(self):
        base = self.tree('good', 'resume')
        facts = self.facts(base, 'resume')
        self.assertEqual((facts['sequence'], len(facts['records']), facts['cut']), (5, 1, facts['records'][0]['size'] * 2 // 5))
        self.assertTrue(facts['records'][0]['kernel'])
        self.assertEqual(facts['root'], base / 'updates')
        # a release output's local records are listed, never served nor opened
        (base / 'states').mkdir()
        (base / 'states/releases.json').write_text('{}')
        os.chmod(base / 'states/releases.json', 0)
        self.assertIn('states/releases.json', self.facts(base, 'resume')['files'])
        os.chmod(base / 'states/releases.json', 0o600)
        # a key beside the inputs is refused by its name, unopened (mode 0: opening it would fail differently)
        for name in ('update-private.pem', 'updates/qemu/leaf.key', 'updates/qemu/packages/x.pem', 'notes.txt'):
            target = base / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b'-----BEGIN PRIVATE KEY-----\n')
            os.chmod(target, 0)
            with self.assertRaisesRegex(res.Refusal, 'is not a signed update file'):
                self.facts(base, 'resume')
            os.chmod(target, 0o600)
            target.unlink()
        os.symlink(base / 'updates/qemu/feed.txt', base / 'updates/qemu/notes.html')
        with self.assertRaisesRegex(res.Refusal, 'symbolic link'):
            self.facts(base, 'resume')
        (base / 'updates/qemu/notes.html').unlink()

    def test_inputs_refusals(self):
        base = self.tree('bad', 'install')
        self.facts(base, 'install')
        with self.assertRaisesRegex(res.Refusal, 'does not verify'):            # another key than the image trusts
            us.inputs(ROOT, self.spec(base, 'install'), pub=ROOT / 'config/update-public-key.pem')
        with self.assertRaisesRegex(res.Refusal, 'expired'):
            self.facts(base, 'install', now=dt.datetime(2028, 1, 1))
        (base / 'updates/qemu/packages/p0.cup').write_bytes(package(payload=b'q' * 5000))
        with self.assertRaisesRegex(res.Refusal, 'does not match the feed'):
            self.facts(base, 'install')
        (base / 'updates/qemu/packages/p0.cup').unlink()
        with self.assertRaisesRegex(res.Refusal, 'not in the inputs'):
            self.facts(base, 'install')
        two = self.tree('two', 'install', packages=2)
        with self.assertRaisesRegex(res.Refusal, 'exactly one package'):
            self.facts(two, 'install')
        self.facts(self.tree('none', 'check', packages=0), 'check')
        with self.assertRaisesRegex(res.Refusal, 'exactly one package'):
            self.facts(self.runs / 'inputs/none', 'resume')
        other = self.tree('stable', 'check', packages=0)
        self.feed(other / 'updates/qemu', 5, channel='stable')
        with self.assertRaisesRegex(res.Refusal, 'channel stable, not qemu'):
            self.facts(other, 'check')
        (other / 'updates/qemu/feed.sig').write_bytes(b'')
        with self.assertRaisesRegex(res.Refusal, 'feed.txt:|feed.sig size|channel'):
            self.facts(other, 'check')
        broken = self.tree('broken', 'install', data=b'NOTCUP' * 10)
        with self.assertRaisesRegex(res.Refusal, 'not a CUP1 package'):
            self.facts(broken, 'install')
        with self.assertRaisesRegex(res.Refusal, 'not a directory'):
            us.inputs(ROOT, {'scenario': 'check', 'inputs': 'build/test-runs/update-inputs/absent'}, pub=self.pub)
        old = self.tree('roll', 'rollback', packages=0)
        self.assertEqual(self.facts(old, 'rollback')['replay_sequence'], 4)
        self.feed(old / 'updates/replay/qemu', 5)
        with self.assertRaisesRegex(res.Refusal, 'must be older'):
            self.facts(old, 'rollback')
        shutil.rmtree(old / 'updates/replay')
        with self.assertRaisesRegex(res.Refusal, 'replay/qemu/feed.txt and feed.sig are required'):
            self.facts(old, 'rollback')

    # ---- the guest setup files ----
    def test_stick_and_scripts(self):
        self.assertEqual(us.prep_script(),
                         b'@echo off\r\necho 10.0.2.100 ciukios.com > /System/Settings/HOSTS\r\n'
                         b'ciuki-update trust add %1:\\FIXTURE.CER > %1:\\TRUST.TXT\r\n'
                         b'ciuki-update config automatic=off feed=https://ciukios.com/updates channel=qemu > %1:\\CONFIG.TXT\r\n')
        self.assertIn(b'config feed=https://ciukios.com/updates/replay > %1:\\CONFIG2.TXT', us.run_script('rollback'))
        self.assertEqual(us.run_script('install'), b'@echo off\r\nciuki-update install > %1:\\INSTALL.TXT\r\n'
                                                   b'ciuki-update status > %1:\\END.TXT\r\n')
        for script in (*(us.run_script(s) for s in us.SCENARIOS), us.after_script()):   # fx-f9update: END last
            self.assertTrue(script.endswith(b'ciuki-update status > %1:\\END.TXT\r\n'), script)
        self.assertNotIn(b'Settings/Security', us.prep_script())        # never a personal store (round 3)
        directory = self.runs / 'stick'
        directory.mkdir()
        certs = directory / 'certs'
        ca_id = https_fixture.update_certificates(certs)
        stick = us.make_stick(directory, certs, 'install')
        listing = subprocess.run(['mdir', '-b', '-i', str(stick), '::/'], capture_output=True, text=True, check=True).stdout
        self.assertEqual(sorted(Path(p).name for p in listing.split()), ['AFTER.BAT', 'FIXTURE.CER', 'PREP.BAT', 'RUN.BAT'])
        cer = subprocess.run(['mtype', '-i', str(stick), '::/FIXTURE.CER'], capture_output=True, check=True).stdout
        self.assertEqual(__import__('hashlib').sha256(cer).hexdigest(), ca_id)
        self.assertFalse(any(b'PRIVATE' in subprocess.run(['mtype', '-i', str(stick), '::/' + n], capture_output=True).stdout
                             for n in ('FIXTURE.CER', 'PREP.BAT', 'RUN.BAT', 'AFTER.BAT')))
        # what the guest writes back, read after the run
        out = directory / 'TRUST.TXT'
        out.write_bytes(('root=%s\r\nresult=ok error=0\r\n' % ca_id).encode())
        subprocess.run(['mcopy', '-i', str(stick), str(out), '::/TRUST.TXT'], check=True)
        self.assertEqual(us.stick_files(stick), {'TRUST.TXT': {'root': ca_id, 'result': 'ok', 'error': '0'}})

    # ---- the fixture serving the inputs ----
    def test_fixture_serves_inputs(self):
        base = self.tree('served', 'rollback')
        facts = self.facts(base, 'rollback')
        certs = self.runs / 'served-certs'
        us.https_fixture.update_certificates(certs)
        size = len((base / 'updates/qemu/packages/p0.cup').read_bytes())
        server = https_fixture.FixtureServer(us.CERTS, updates=facts['root'], update_certs=certs, update_cut=size * 2 // 5).start()
        trusting = ssl.create_default_context(cafile=str(certs / 'ca.pem'))
        def get(path, headers=None):
            raw = socket.create_connection(('127.0.0.1', server.https_port), timeout=10)
            tls = trusting.wrap_socket(raw, server_hostname='ciukios.com')
            try:
                connection = http.client.HTTPConnection('ciukios.com')
                connection.sock = tls
                connection.request('GET', path, headers={'Host': 'ciukios.com', **(headers or {})})
                response = connection.getresponse()
                try:
                    body = response.read()
                except http.client.IncompleteRead as cut:
                    body = cut.partial
                return response.status, body
            finally:
                tls.close()
        try:
            self.assertEqual(get('/updates/qemu/feed.txt'), (200, (base / 'updates/qemu/feed.txt').read_bytes()))
            self.assertEqual(get('/updates/replay/qemu/feed.txt'), (200, (base / 'updates/replay/qemu/feed.txt').read_bytes()))
            first = get('/updates/qemu/packages/p0.cup')
            self.assertEqual((first[0], len(first[1])), (200, size * 2 // 5))
            again = get('/updates/qemu/packages/p0.cup', {'Range': 'bytes=%d-' % (size * 2 // 5)})
            self.assertEqual(again[0], 206)
            self.assertEqual(first[1] + again[1], (base / 'updates/qemu/packages/p0.cup').read_bytes())
            self.assertEqual(get('/updates/states/releases.json')[0], 404)
        finally:
            server.stop()
        requests = server.snapshot()['requests']
        package_rows = [r for r in requests if r.get('update') == 'qemu/packages/p0.cup']
        self.assertEqual([(r['status'], r['cut'], r['range']) for r in package_rows],
                         [(200, True, None), (206, False, 'bytes=%d-' % (size * 2 // 5))])

    # ---- QEMU arguments ----
    def test_qemu_arguments(self):
        stick = self.runs / 'stick.img'
        stick.write_bytes(b'\0' * 512)
        case = {'devices': {'network': 'i82559er'}, '_update': {}, '_update_ports': (4001, 4002), '_update_usb': str(stick)}
        args = acceptance.qemu_args(case)
        netdev = args[args.index('-netdev') + 1]
        self.assertTrue(netdev.startswith('user,id=ciuknet0,restrict=on,guestfwd=tcp:10.0.2.100:80-cmd:'))
        self.assertIn('guestfwd=tcp:10.0.2.100:443-cmd:', netdev)
        self.assertIn('relay 127.0.0.1 4002', netdev)
        self.assertIn('i82559er,netdev=ciuknet0,mac=52:54:00:12:34:56,romfile=', args)
        self.assertIn('usb-storage,id=upd-stick,bus=upd-uhci.0,drive=upd-usb', args)
        with self.assertRaisesRegex(res.Refusal, 'fixture ports'):
            acceptance.qemu_args({**case, '_update_ports': None})
        with self.assertRaisesRegex(res.Refusal, 'build/test-runs'):
            acceptance.qemu_args({**case, '_update_usb': '/etc/hostname'})

    # ---- the verdict ----
    def test_judge(self):
        ca = 'e' * 64
        record = {'url': 'packages/p0.cup', 'size': 1000, 'sha256': 'c' * 64, 'to_identity': 'b' * 64, 'kernel': True}
        base_files = {'TRUST.TXT': {'root': ca, 'result': 'ok'}, 'CONFIG.TXT': {'channel': 'qemu', 'result': 'ok'}}
        feed = [{'scheme': 'https', 'sni': 'ciukios.com', 'path': '/updates/qemu/' + n, 'status': 200} for n in ('feed.txt', 'feed.sig')]
        facts = {'scenario': 'check', 'sequence': 5, 'records': [], 'cut': None}
        self.assertEqual(us.judge(facts, feed, {**base_files, 'CHECK.TXT': {'result': 'up-to-date', 'sequence': '5'}}, ca), [])
        problems = us.judge(facts, feed + [{'scheme': 'http', 'path': '/updates/qemu/feed.txt', 'status': 200}],
                            {**base_files, 'CHECK.TXT': {'result': 'tls'}}, ca)
        self.assertTrue(any('HTTPS' in p for p in problems) and any('CHECK.TXT' in p for p in problems))
        self.assertTrue(any('TRUST.TXT' in p for p in us.judge(facts, feed, {'CHECK.TXT': {'result': 'up-to-date', 'sequence': '5'}}, ca)))
        pkg = lambda **kw: {'scheme': 'https', 'sni': 'ciukios.com', 'path': '/updates/qemu/packages/p0.cup', 'update': 'qemu/packages/p0.cup', **kw}
        resume = {'scenario': 'resume', 'sequence': 5, 'records': [record], 'cut': 400}
        rows = feed + [pkg(status=200, cut=True, bytes=400, range=None), pkg(status=206, cut=False, bytes=600, range='bytes=400-')]
        self.assertEqual(us.judge(resume, rows, {**base_files, 'DOWNLOAD.TXT': {'download': 'ok', 'held': '1000'}}, ca), [])
        self.assertTrue(us.judge(resume, rows[:3], {**base_files, 'DOWNLOAD.TXT': {'download': 'ok', 'held': '1000'}}, ca))
        install = {'scenario': 'install', 'sequence': 5, 'records': [record], 'cut': None}
        good = {**base_files, 'INSTALL.TXT': {'result': '0', 'disposition': 'waiting-user', 'sha256': 'c' * 64},
                'STATUS.TXT': {'identity': 'b' * 64}, 'AFTER.TXT': {'result': 'up-to-date'}}
        whole = feed + [pkg(status=200, cut=False, bytes=1000, range=None)]
        self.assertEqual(us.judge(install, whole, good, ca), [])
        self.assertTrue(any('identity' in p for p in us.judge(install, whole, {**good, 'STATUS.TXT': {'identity': 'a' * 64}}, ca)))
        roll = {'scenario': 'rollback', 'sequence': 5, 'records': [], 'cut': None, 'replay_sequence': 4}
        replay = feed + [{'scheme': 'https', 'sni': 'ciukios.com', 'path': '/updates/replay/qemu/feed.txt', 'status': 200}]
        files = {**base_files, 'CHECK.TXT': {'result': 'up-to-date', 'sequence': '5'},
                 'CONFIG2.TXT': {'feed': 'https://ciukios.com/updates/replay'}, 'REPLAY.TXT': {'result': 'old-feed'}}
        self.assertEqual(us.judge(roll, replay, files, ca), [])
        self.assertTrue(any('old-feed' in p for p in us.judge(roll, replay, {**files, 'REPLAY.TXT': {'result': 'found'}}, ca)))

    # ---- fx-f9update: the runner's step order -----------------------------------
    def scenario_case(self, scenario, kernel=True):
        facts = us.placeholder_facts(scenario)
        if facts['records']:
            facts['records'][0]['kernel'] = kernel
        return us.generated({**SUITE['cases'][0], 'update': {'scenario': scenario, 'inputs': 'build/test-runs/update-inputs/x'}},
                            facts, 'feedc0de')

    def test_no_step_types_and_waits(self):
        """acceptance.py runs a step as wait -> settle -> actions: a step that types never waits for what its
        typing produces (bf180dbc's run step waited 600 s for RUN.BAT's record and never typed RUN.BAT).
        Every generated step of the four scenarios either types or waits; every typed batch is followed by
        a wait for a record of that batch; PREP.BAT's end is a record its last command writes."""
        self.assertEqual(acceptance.STEP_KEYS & {'wait', 'wait_event', 'actions'}, {'wait', 'wait_event', 'actions'})
        for scenario in us.SCENARIOS:
            for kernel in (True, False):
                case = self.scenario_case(scenario, kernel)
                # The boot template's own steps (loader menu, logon) wait for the screen they then answer:
                # a record that precedes their keys. Every step this module writes is checked.
                for s in case['steps']:
                    self.assertFalse('template' not in s and s.get('actions') and (s.get('wait') or s.get('wait_event')),
                                     '%s: step %s types and waits' % (scenario, s.get('name')))
                steps = acceptance.expand_steps(case['steps'])
                for index, s in enumerate(steps):
                    typed = ' '.join(a.get('text', '') for a in s.get('actions', []))
                    if '.BAT' in typed:
                        following = steps[index + 1]
                        waits = acceptance.patterns(following.get('wait'), 'wait')
                        self.assertTrue(waits, '%s: nothing waits for %s' % (scenario, typed))
                        self.assertNotIn('since', following)            # searched from the typing on
                        if 'PREP.BAT' in typed:
                            self.assertEqual(waits[0], us.SETTINGS_SAVED % '0')
                            self.assertEqual(following['fail'], us.SETTINGS_SAVED % r'-\d+')
                            self.assertEqual(waits[-1], us.WRITTEN_BACK)
                            self.assertGreaterEqual(following['settle'], 1)   # the Terminal leaves the batch
                        else:
                            self.assertEqual(waits, [us.LAUNCH])
                            # Round 2 (finding 6): a line the Terminal did not take is typed once more, after Esc.
                            self.assertEqual(following['fallback']['actions'],
                                             [{'keys': 'esc', 'pause': 0.5}, *s['actions']], scenario)
                            self.assertEqual(following['fallback']['counts_as'], 'pass')
                            # Round 2 (finding 2): AFTER.BAT is typed into a new Terminal: PREP.BAT's settle.
                            self.assertEqual(s['settle'], us.NEW_TERMINAL_SETTLE if 'AFTER.BAT' in typed else us.TYPE_SETTLE)
                            done, end = steps[index + 2], steps[index + 3]
                            self.assertTrue(acceptance.patterns(done.get('fail'), 'fail'), '%s: %s fails early' % (scenario, done['name']))
                            self.assertTrue(done['name'].endswith('-done') and done.get('wait') and not done.get('actions'))
                            self.assertEqual(acceptance.patterns(end['wait'], 'wait'), [us.LAUNCH, us.WRITTEN_BACK])
                names = [s['name'] for s in steps]
                for typed, waited in (('prep', 'prep-done'), ('run', 'run-started')):
                    self.assertEqual(names.index(waited), names.index(typed) + 1)
                self.assertLess(names.index('run-end'), names.index('close' if scenario != 'install' else 'close-terminal'))
                if scenario == 'install':
                    for typed, waited in (('after', 'after-started'), ('after-started', 'after-done'), ('after-done', 'after-end')):
                        self.assertEqual(names.index(waited), names.index(typed) + 1)
                    self.assertEqual(names[-1], 'close')
                self.assertEqual(run.case_kind(case), 'acceptance')

    class Guest:
        """The guest's serial records, produced only by the keys that cause them (QMP input of the runner):
        the Terminal's focus after the Run box's Enter, PREP.BAT's records after its Enter, RUN.BAT's after
        its Enter; a batch's records are written when its line is entered, never before."""
        def __init__(self, parser, batches):
            self.parser, self.batches, self.enters, self.events, self.commands, self.keys = parser, list(batches), 0, [], [], []

        def command(self, name, arguments=None, private=False):
            self.commands.append(name)
            if name == 'screendump':
                Path(arguments['filename']).write_bytes(b'P6\n1 1\n255\n\0\0\0')
            return {}

        def input_events(self, events, private=False):
            self.keys += [e for e in events if e['data']['down']]
            for event in events:
                if event['data']['down'] and event['data']['key']['data'] == 'ret':
                    self.enters += 1
                    for line in (self.batches.pop(0) if self.batches else []):
                        self.parser.feed(line.encode() + b'\n')

    def drive(self, case, batches, until=4000.0):
        from unittest import mock
        with mock.patch.object(acceptance.time, 'sleep', lambda s: None):
            session = us.Session(case, 'feedc0de', self.runs / ('session-' + case['id']))
            session.vars['usb'] = 'E'                      # captured by usb-ready on a real boot
            guest = self.Guest(session.parser, batches)
            now = 0.0
            while now < until and not session.done and not session.failed:
                session.tick(now, guest)
                now += 0.5
        return session, guest

    LAUNCH = '[launch-stage] name=ciuki-update pid=%d spawn_us=1 elf_us=2 read_bytes=3 disk_bytes=0 disk_requests=0 dma_ms=0'
    WRITTEN = '[storage] quick_removal drive=E fs=fat result=0 marked_clean=1 cleans=%d ms=20'
    FOCUS = '[user 49] [desktop] focus pid=14 window=4 titled=1 internal=0 app=terminal'
    FEED = '[update] feed channel=qemu sequence=%d result=%d'

    def guest_runs(self):
        launch, written, feed = self.LAUNCH, self.WRITTEN, self.FEED
        prep = [launch % 15, launch % 16, '[sysvc] setting saved uid=1000 setting=14 bytes=142 result=0', written % 2]
        runs = {'check': [launch % 17, feed % (2, 0), launch % 18, written % 3],
                'rollback': [launch % 17, feed % (2, 0), launch % 18, '[sysvc] setting saved uid=1000 setting=14 bytes=150 result=0',
                             launch % 19, feed % (1, -116), launch % 20, written % 3],
                'resume': [launch % 17, feed % (2, 0), '[update] cache begin bytes=100000 result=0',
                           '[update] cache verify bytes=100000 result=0', launch % 18, written % 3],
                'install': [launch % 17, feed % (2, 0), '[update] cache begin bytes=100000 result=0',
                            '[update] cache verify bytes=100000 result=0', '[update] cache action=5 uid=1000 result=0 disposition=1',
                            launch % 18, written % 3]}
        after = [launch % 30, feed % (2, 0), launch % 31, written % 4]
        return prep, runs, after

    def slices(self, case):
        """The parts of a case the guest model drives: from the Terminal to the last step, except the restart
        (power, reset, second boot: the boot template's), for install split at the restart and resumed at the
        second Terminal (t2-terminal .. close: AFTER.BAT, after-end, close)."""
        names = [s.get('name') for s in case['steps']]
        if 'restart' not in names:
            return [case['steps'][names.index('t1-terminal'):]]
        return [case['steps'][names.index('t1-terminal'):names.index('restart')], case['steps'][names.index('t2-terminal'):]]

    def test_runner_order_with_a_guest_model(self):
        """The generated steps, driven by the real acceptance session against a guest whose records appear only after
        the Enter that causes them: every scenario reaches its last step (install: also AFTER.BAT through after-end
        and close after the restart); the step shape of ca3fc9272 (typing and waiting in one step) times out, as in
        QEMU run bf180dbc."""
        prep, runs, after = self.guest_runs()
        for scenario, records in runs.items():
            for kernel in ((True, False) if scenario == 'install' else (True,)):
                case = self.scenario_case(scenario, kernel)
                parts = self.slices(case)
                batches = [[[self.FOCUS], prep, records], [[self.FOCUS], after]]
                ran = []
                for number, (steps, part) in enumerate(zip(parts, batches)):
                    session, guest = self.drive({**case, 'id': 'update-%s-%d' % (scenario, number), 'steps': steps}, part)
                    self.assertFalse(session.failed, '%s: %s' % (scenario, session.failed))
                    self.assertTrue(session.done, scenario)
                    self.assertEqual(guest.enters, len(part), scenario)
                    self.assertEqual([r['status'] for r in session.state], ['pass'] * len(session.state), scenario)
                    self.assertFalse(any(r.get('fallback_used') for r in session.state), scenario)
                    ran += [r['name'] for r in session.state]
                self.assertEqual(ran[-1], 'close', scenario)
                self.assertIn('run-end', ran)
                if scenario == 'install':
                    self.assertEqual(ran[-5:], ['after', 'after-started', 'after-done', 'after-end', 'close'])
        # ca3fc9272's step: RUN.BAT typed in the step that waits for its record; the wait runs first.
        case = self.scenario_case('check')
        names = [s.get('name') for s in case['steps']]
        old = [*case['steps'][names.index('t1-terminal'):names.index('prep-done') + 1],
               us.step('run', actions=[{'text': '<<usb>>:\\RUN.BAT <<usb>>'}, {'keys': 'ret'}], wait=us.feed_wait(2), timeout=600, settle=5)]
        session, guest = self.drive({**case, 'id': 'update-old', 'steps': old}, [[self.FOCUS], prep, runs['check']], until=1500.0)
        self.assertIn('step run: timeout after 600 s', session.failed or '')
        self.assertEqual(guest.enters, 2)                # RUN.BAT was never typed

    def test_dropped_line_is_typed_again(self):
        """Round 2 (finding 6): the Terminal dropped RUN.BAT's Enter once (no records): run-started types the line again
        after Esc and the case goes on; dropped twice, run-started fails after both waits, never at run-done."""
        prep, runs, _ = self.guest_runs()
        case = self.scenario_case('check')
        steps = self.slices(case)[0]
        session, guest = self.drive({**case, 'id': 'update-dropped-once', 'steps': steps}, [[self.FOCUS], prep, [], runs['check']])
        self.assertFalse(session.failed, session.failed)
        self.assertTrue(session.done)
        self.assertEqual(guest.enters, 4)
        started = next(r for r in session.state if r['name'] == 'run-started')
        self.assertEqual((started['status'], started.get('fallback_used')), ('pass', True))
        typed = [e['data']['key']['data'] for e in guest.keys]
        self.assertEqual(typed.count('esc'), 1)
        session, guest = self.drive({**case, 'id': 'update-dropped-twice', 'steps': steps}, [[self.FOCUS], prep, [], []], until=1500.0)
        self.assertIn('step run-started: timeout after 240 s', session.failed or '')
        self.assertEqual(guest.enters, 4)

    def test_feed_refusal_ends_run_done(self):
        """Round 2 (finding 6): a refused feed record ends run-done at once (here a bad signature, -EILSEQ, as a failed
        trust add or a wrong fixture would give), not after its 600 s; the rollback scenario's expected -116 passes
        and any other refusal of its replayed feed fails."""
        prep, runs, _ = self.guest_runs()
        launch, written, feed = self.LAUNCH, self.WRITTEN, self.FEED
        for scenario, records, refused in (
                ('check', [launch % 17, feed % (2, -84), launch % 18, written % 3], 'sequence=2 result=-84'),
                ('install', [launch % 17, '[update] feed channel=qemu sequence=2 result=-22 expired'], 'result=-22 expired'),
                ('rollback', [launch % 17, feed % (2, 0), launch % 18, launch % 19, feed % (1, -22)], 'sequence=1 result=-22'),
                ('rollback', [launch % 17, feed % (2, -116)], 'sequence=2 result=-116')):
            case = self.scenario_case(scenario)
            steps = self.slices(case)[0]
            session, guest = self.drive({**case, 'id': 'update-refused-' + scenario, 'steps': steps}, [[self.FOCUS], prep, records],
                                        until=300.0)
            self.assertIn('step run-done: failure line', session.failed or '', scenario)
            self.assertIn(refused, session.failed, scenario)
        self.assertFalse(re.search(us.feed_refused(1, allowed=-116), feed % (1, -116)))
        self.assertTrue(re.search(us.feed_refused(1, allowed=-116), feed % (1, -1160)))

    def test_session_drive_letter(self):
        case = us.generated(SUITE['cases'][0], us.placeholder_facts('check'), 'feedc0de')
        session = us.Session(case, 'feedc0de', self.runs / 'session')
        with self.assertRaisesRegex(Exception, 'stick was not observed'):
            session._expand([{'text': '<<usb>>:\\PREP.BAT <<usb>>'}])
        session.vars['usb'] = 'E'
        typed = session._expand([{'text': '<<usb>>:\\PREP.BAT <<usb>>'}])
        self.assertTrue(typed)
        self.assertNotIn('<<usb>>', json.dumps(typed))


if __name__ == '__main__':
    unittest.main()

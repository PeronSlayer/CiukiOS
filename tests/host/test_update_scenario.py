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
        self.assertEqual(us.run_script('install'), b'@echo off\r\nciuki-update install > %1:\\INSTALL.TXT\r\n')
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

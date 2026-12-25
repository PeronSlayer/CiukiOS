"""Installed ISO diagnostic runner: negative oracles, lifecycle and local TLS.

No QEMU, systemd scope, canonical build or production endpoint request.
"""
# SPDX-License-Identifier: MIT
from contextlib import contextmanager
import copy
import email.message
import hashlib
import http.client
import io
import json
import os
from pathlib import Path
import ssl
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import iso_selftest as iso
import logupload_fixture as endpoint
import quiesce
import resources as res
import run as runner


def case(p=None):
    row = json.loads((ROOT / 'tests/suites/f9-iso-selftest.json').read_text())['cases'][0]
    if p: row.update(_iso_phase=p, _iso_boot=1)
    return row


def archive(files):
    data = io.BytesIO()
    with zipfile.ZipFile(data, 'w', compression=zipfile.ZIP_DEFLATED) as z:
        for name, value in files.items():
            info = zipfile.ZipInfo(name); info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, value)
    return data.getvalue()


BUILD = (b'schema=1\nsource_dirty=0\nsource_commit=' + b'a'*40 + b'\nkernel_elf_sha256=' + b'b'*64 +
         b'\nbuild_manifest_id=' + b'c'*64 + b'\nbuild_date=2026-12-15T00:00:00Z\n')


REPORT = b'complete report checked by separate acc-selftest oracle\n'
BASELINE = (b'raw validated report\n', REPORT)
DESTINATION = {'CIUKILOG.ZIP': {'directory': False, 'size': 1, 'sha256': 'seed'},
               'PREP.BAT': {'directory': False, 'size': 1, 'sha256': 'fixture'}}


def bundle(mode='normal'):
    modes = {'normal': 'desktop', 'safe': 'safe mode', 'rescue': 'rescue (Setup CD, installed disk read-only)'}
    missing = ''.join('missing  ' + name + ' log:fixture size=0 read=0 written=0 stored=0 not present\r\n'
                      for name in ('LOGS/SCANDISK.LOG', 'LOGS/SETUP.LOG', 'SELFTEST/AREAREPORT.TXT', 'SYSTEM/BASE.TXT'))
    # Fixed synthetic fixture data, not a measured date or guest result.
    return {'MANIFEST.TXT': ('format=1\r\nmode=' + modes[mode] + '\r\n'
                            'ok       SYSTEM/BUILD.TXT file:/System/BUILD.TXT size=1 read=1 written=1 stored=1\r\n'
                            'missing  LOGS/SFC.LOG log:SFC.LOG size=0 read=0 written=0 stored=0 not present\r\n'
                            'ok SELFTEST/SELFTEST.LOG log:SELFTEST.LOG size=1 read=1 written=1 stored=1\r\n' + missing +
                            'privacy filter replacements: identity=1 address=1 text=1\r\n').encode(),
            'README.TXT': b'CiukiOS diagnostic archive\n',
            'HARDWARE/CIUKIREP.TXT': b'[CPU]\nVendor: GenuineIntel\n[Memory map]\nusable bytes=536870912\n[PCI devices]\n[Build identity]\n'
                                   b'Kernel build: 12345678\n' + b'b'*64 + b'\n' + b'c'*64,
            'SYSTEM/BUILD.TXT': BUILD,
            'SELFTEST/SELFTEST.LOG': REPORT,
            'CRASH/CRASH9.TXT': b'[win32] exe=portable_game.exe user=<user>\n'}


def multipart(data=None, extra=(), omit=()):
    boundary = 'CiukiIsoFixtureBoundary'
    fields = [('client', 'ciukios'), ('version', 'CiukiOS fixture 12345678'), ('lang', 'en'),
              ('description', 'Synthetic fixture only'), *extra]
    body = bytearray()
    for name, value in fields:
        if name in omit: continue
        body.extend(('--' + boundary + '\r\nContent-Disposition: form-data; name="' + name +
                     '"\r\n\r\n' + value + '\r\n').encode())
    body.extend(('--' + boundary + '\r\nContent-Disposition: form-data; name="log"; filename="CIUKILOG.ZIP"\r\n'
                 'Content-Type: application/zip\r\n\r\n').encode())
    body.extend(data if data is not None else archive(bundle()))
    body.extend(('\r\n--' + boundary + '--\r\n').encode())
    headers = {'Host': 'ciukios.com', 'Content-Type': 'multipart/form-data; boundary=' + boundary,
               'Content-Length': str(len(body))}
    return bytes(body), headers


class Definitions(unittest.TestCase):
    def test_suite_and_every_phase_uses_real_input_and_quiesces(self):
        suite = runner.load_suite('f9-iso-selftest')
        self.assertTrue(any(c.get('_smoke') for c in suite['cases']))
        for p in iso.PHASES:
            c = case(p)
            self.assertEqual(runner.case_kind(c), iso.KIND)
            self.assertEqual(quiesce.consumers(c), ('installed_diagnostics',))
            session = iso.Session(c, '12345678', Path('.'), ROOT)
            self.assertTrue(session.steps)
            text = json.dumps(iso.steps(c))
            self.assertNotIn('ciukios.img', text)
            self.assertNotIn('-fw_cfg', text)
            for secret in iso.install.PASSWORDS.values(): self.assertNotIn(secret, text)
        self.assertEqual(iso.steps(case('selftest'))[0]['actions'], [{'keys': 't'}])
        self.assertEqual(iso.steps(case('safe'))[0]['actions'], [{'keys': 'f5'}])
        names = [s['name'] for s in iso.steps(case('normal'))]
        self.assertLess(names.index('usb-ready'), names.index('installed-welcome'))
        self.assertIn('prepare-fixture', names)

    def test_selftest_types_installed_secret_before_waiting_for_report(self):
        steps = iso.steps(case('selftest'))
        names = [s['name'] for s in steps]
        self.assertLess(names.index('st-begin'), names.index('installed-welcome'))
        self.assertLess(names.index('installed-display'), names.index('st-end'))
        self.assertLess(names.index('st-end'), names.index('st-log'))
        normal = {s['name']: s for s in iso.steps(case('normal'))}
        for s in steps:
            if s['name'].startswith('installed-'):
                self.assertEqual(s, normal[s['name']])
        typed = next(s for s in steps if s['name'] == 'installed-typed')
        self.assertEqual(typed['actions'][-2:], [{'secret': 'user'}, {'keys': 'ret'}])
        self.assertEqual(sum(a.get('secret') == 'user' for s in steps for a in s.get('actions', [])), 1)

    def test_unsafe_definitions_refused(self):
        for change in ({'selector': 'f0:boot'}, {'steps': []}, {'fixtures': []}, {'patches': []},
                       {'profile': 'qemu-desktop-2002'}, {'iso': 'other.iso'}, {'_iso_phase': 'other'},
                       {'_iso_port': 0}, {'_iso_port': True}, {'_iso_boot': '../other'}, {'_iso_profile': '/../other'},
                       {'blank_disk_bytes': 512}, {'timeout': 1}):
            with self.subTest(change=change), self.assertRaises(res.Refusal):
                runner.case_kind({**case(), **change})

    def test_qemu_network_is_restricted_and_only_uses_local_forwarding(self):
        profile = runner.load(ROOT / 'tests/profiles/qemu-t23.json')
        for p in iso.PHASES:
            args, request = runner.qemu_args('qemu', profile, {**case(p), '_iso_port': 12345},
                                             '12345678', Path('/run/run.qcow2'), Path('/bios'))
            self.assertIsNone(request)
            text = ' '.join(args)
            self.assertNotIn('-fw_cfg', args); self.assertNotIn('-snapshot', args)
            self.assertNotIn('ciukios.img', text); self.assertNotIn('ciukios.com', text)
            if p == 'offline' or p.startswith('rescue'): self.assertNotIn('-netdev', args)
            else:
                backend = args[args.index('-netdev') + 1]
                self.assertIn('restrict=on', backend)
                self.assertIn('guestfwd=tcp:10.0.2.100:443-cmd:', backend)
                self.assertIn('relay 127.0.0.1 12345', backend)
            self.assertEqual(args[args.index('-boot') + 1],
                             'order=d' if p == 'install' or p.startswith('rescue') else 'order=c')
        with self.assertRaises(res.Refusal):
            iso.qemu_args({**case('normal'), '_iso_usb': '/etc/passwd'}, ROOT, Path('/run/run.qcow2'))

    def test_secret_redaction_drive_capture_and_owned_device_removal(self):
        s = iso.Session(case('normal'), '12345678', Path('.'), ROOT)
        with self.assertRaises(iso.EvidenceError): s._expand([{'text': '<<usb>>:\\PREP.BAT'}])
        s.vars['usb'] = 'E'
        self.assertTrue(s._expand([{'text': '<<usb>>:\\PREP.BAT'}]))
        actions = s._expand([{'secret': 'user'}])
        self.assertTrue(all(a['private'] for a in actions))
        class QMP:
            def command(self, *args): self.called = args
        qmp = QMP()
        s._perform(s._expand([{'remove_usb': True}])[0], qmp, 1)
        self.assertEqual(qmp.called, ('device_del', {'id': 'iso-stick'}))
        s.parser.feed(b'Ciuki VMM panic fixture\n')
        with self.assertRaises(iso.EvidenceError): s.parser.check()
        s = iso.Session(case('selftest'), '12345678', Path('.'), ROOT)
        s.parser.feed(b'CIUKI_TEST v=1 run=0badf00d seq=1 probe=selftest event=BEGIN format=1 build=12345678 os=fixture\n')
        s.parser.check()


class Oracles(unittest.TestCase):
    def test_archive_modes_build_privacy_and_missing_reasons(self):
        for mode in ('normal', 'safe', 'rescue'):
            result = iso.audit_bundle(archive(bundle(mode)), mode, BUILD, '12345678', REPORT)
            self.assertEqual(result['privacy_canaries'], 'absent')
            self.assertEqual(result['missing_part_reasons'][0]['reason'], 'not present')
        mutations = []
        for name in ('HARDWARE/CIUKIREP.TXT', 'SELFTEST/SELFTEST.LOG', 'SYSTEM/BUILD.TXT'):
            files = bundle(); del files[name]; mutations.append(files)
        for value in iso.CANARIES:
            files = bundle(); files['CRASH/CRASH9.TXT'] += value.encode(); mutations.append(files)
        files = bundle(); files['SYSTEM/BUILD.TXT'] = BUILD.replace(b'b'*64, b'd'*64); mutations.append(files)
        files = bundle(); files['MANIFEST.TXT'] = files['MANIFEST.TXT'].replace(b' not present', b''); mutations.append(files)
        files = bundle(); files['MANIFEST.TXT'] = files['MANIFEST.TXT'].replace(b'ok       ', b'planned  '); mutations.append(files)
        files = bundle(); files['CRASH/CRASH9.TXT'] = b'empty'; mutations.append(files)
        files = bundle(); files['HARDWARE/CIUKIREP.TXT'] = b'wrong hardware'; mutations.append(files)
        for files in mutations:
            with self.subTest(files=list(files)), self.assertRaises((ValueError, iso.EvidenceError)):
                iso.audit_bundle(archive(files), 'normal', BUILD, '12345678', REPORT)
        with self.assertRaises(iso.EvidenceError):
            iso.audit_bundle(archive(bundle('safe')), 'normal', BUILD, '12345678', REPORT)

    def test_bad_zip_crc_traversal_duplicates_and_expansion(self):
        for data in (b'not a zip', archive({'wrong.txt': b'x'}), archive({'../bad': b'x', 'MANIFEST.TXT': b'x'}),
                     archive({'MANIFEST.TXT': b'x', 'manifest.txt': b'y'}),
                     archive({'MANIFEST.TXT': b'x', 'large': b'0'*(16*1024**2 + 1)})):
            with self.assertRaises((ValueError, zipfile.BadZipFile)): endpoint.zip_members(data)
        raw = bytearray(archive(bundle())); raw[14] ^= 0x80
        # A mismatched local/central name is rejected independently of CRC.
        raw[30] ^= 0x20
        with self.assertRaises(zipfile.BadZipFile): endpoint.zip_members(raw)
        raw = bytearray(archive(bundle()))
        central = raw.index(b'PK\x01\x02'); raw[central + 16] ^= 1
        with self.assertRaises(zipfile.BadZipFile): endpoint.zip_members(raw)

    def test_protocol_exact_fields_and_limits(self):
        body, headers = multipart()
        data, fields = endpoint.multipart('/report/upload.php?client=ciukios&lang=en', headers, body)
        self.assertEqual(data, archive(bundle())); self.assertEqual(fields['client'], 'ciukios')
        for extra, omit in (([('website', '')], []), ([('client', 'other')], []), ([], ['version']),
                            ([('unexpected', 'x')], [])):
            body, headers = multipart(extra=extra, omit=omit)
            with self.assertRaises(ValueError):
                endpoint.multipart('/report/upload.php?client=ciukios&lang=en', headers, body)
        body, headers = multipart()
        for path, h in (('/wrong', headers), ('/report/upload.php?client=ciukios&lang=en', {**headers, 'Host': 'other'})):
            with self.assertRaises(ValueError): endpoint.multipart(path, h, body)
        script = iso.prep_script('a'*64)
        self.assertIn(b'10.0.2.100 ciukios.com', script)
        self.assertNotIn(b'PRIVATE KEY', script)
        self.assertIn(b'@echo off', script)
        self.assertIn(b'"%2/AppData/Local/CiukiOS/Logs/CRASH9.TXT"', script)
        self.assertNotIn(b'%USERPROFILE%', script)


class Lifecycle(unittest.TestCase):
    def setUp(self):
        base = ROOT / 'build/runner-host-tests'; base.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(dir=base); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.image = self.root / iso.setup_cd.ISO; self.image.parent.mkdir(parents=True)
        self.image.write_bytes(b'canonical ISO fixture')
        self.calls = []; self.inspections = []
        self.bad_phase = self.dirty_phase = self.mutated_phase = None
        self.last = None
        owner = self
        class Server:
            def __init__(self, *args): self.port = 12345; self.requests = []; self.connection_attempts = 0
            def __enter__(self): return self
            def __exit__(self, *args): pass
        self.stack = __import__('contextlib').ExitStack(); self.addCleanup(self.stack.close)
        self.stack.enter_context(patch.object(endpoint, 'Server', Server))
        self.stack.enter_context(patch.object(endpoint, 'certificates', return_value='a'*64))
        self.stack.enter_context(patch.object(iso, 'make_usb', side_effect=self.usb))
        self.stack.enter_context(patch.object(iso, 'inspect', side_effect=self.inspect))
        self.stack.enter_context(patch.object(iso.install, 'disk_check', side_effect=lambda *a:
            {'persistence': {'file': 'file', 'file_sha256': 'fixed',
                             'settings': r'C:\CiukiOS\Users\isotester\Settings\desktop.cfg', 'setting': 'value'}}))
        self.stack.enter_context(patch.object(iso, 'usb_inventory', return_value=DESTINATION))
        self.stack.enter_context(patch.object(iso, 'filtered_selftest', return_value=REPORT))
        self.hashes = []
        self.stack.enter_context(patch.object(iso, 'logical_hash', side_effect=self.logical_hash))

    def usb(self, directory, *_):
        target = directory / 'usb.img'; target.write_bytes(b'USB fixture'); return target

    def inspect(self, host, shared, usb, directory, p, requests, baseline, destination_before):
        self.assertNotEqual(p, self.dirty_phase)
        self.inspections.append(p)
        if p == 'selftest':
            self.assertIsNone(baseline)
            (directory / 'SELFTEST.LOG').write_bytes(BASELINE[0])
        else:
            self.assertEqual(baseline, BASELINE)
            self.assertEqual(destination_before, DESTINATION)
        return {'fixture': p}

    def logical_hash(self, host, shared, directory):
        self.hashes.append(self.last)
        return 'changed' if self.last == self.mutated_phase else 'fixed'

    def boot(self, root, suite, selected, profile, image, executable, firmware, **kw):
        p = selected['_iso_phase']; self.last = p
        self.calls.append((p, kw['shared_overlay']))
        directory = root / 'build/test-runs' / suite / selected['_run_id'] / ('boot-' + str(selected['_iso_boot']))
        directory.mkdir(parents=True)
        if kw['shared_overlay'] is None: (directory / 'run.qcow2').write_bytes(b'installed target')
        return {'image': {'sha256': runner.sha(image)}, 'outcome': 'fail' if p == self.bad_phase else 'pass',
                'reason': 'fixture', 'cleanup': {'clean': p != self.dirty_phase}}, directory

    def run_case(self):
        return iso.run_case(self.root, 'suite', case(), {'name': 'qemu-t23'}, self.image,
                            'qemu', Path('bios'), object(), False, 'qemu-img', self.boot, runner.sha)

    def test_all_phases_share_installed_disk_and_only_clean_success_removes_it(self):
        result, parent = self.run_case()
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual([p for p, _ in self.calls], list(iso.PHASES))
        self.assertIsNone(self.calls[0][1])
        self.assertEqual(len(set(path for _, path in self.calls[1:])), 1)
        self.assertFalse(self.calls[1][1].exists())
        self.assertEqual(len(self.hashes), 6)
        self.assertEqual(self.inspections, list(iso.PHASES[3:]))
        self.assertFalse(list(parent.glob('fixture-*/usb.img')))
        self.assertTrue((parent / 'result.json').is_file())

    def test_guest_failure_blocks_following_phases_and_preserves_disks(self):
        self.bad_phase = 'normal'
        result, parent = self.run_case()
        self.assertEqual(result['outcome'], 'fail')
        self.assertEqual(self.calls[-1][0], 'normal'); self.assertNotIn('normal', self.inspections)
        self.assertTrue(self.calls[1][1].exists())
        self.assertEqual(json.loads((parent / 'result.json').read_text())['outcome'], 'fail')

    def test_teardown_failure_never_exports_or_inspects(self):
        self.dirty_phase = 'rescue'
        result, _ = self.run_case()
        self.assertEqual(result['outcome'], 'fail')
        self.assertEqual(len(self.hashes), 1)  # pre-boot hash only
        self.assertNotIn('rescue', self.inspections)

    def test_any_logical_rescue_write_blocks_even_when_guest_passed(self):
        self.mutated_phase = 'rescue'
        result, _ = self.run_case()
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('changed installed disk', result['reason'])
        self.assertNotIn('rescue', self.inspections)


class RunnerBoundary(unittest.TestCase):
    def test_real_runner_dispatch_collectors_ownership_and_retention(self):
        # Reuse the established fake process/QMP/FIFO boundary. This invokes
        # neither QEMU nor systemd: FakeHost launches only fake_qemu.py.
        import test_setup_install_runner as existing
        from test_runner import FakeHost
        existing.RunnerBoundaryTests.setUp(self)
        host = FakeHost(self.cgroup)
        profile = runner.load(ROOT / 'tests/profiles/qemu-t23.json')
        class Server:
            def __init__(self, *a): self.port=12345; self.requests=[]; self.connection_attempts=0
            def __enter__(self): return self
            def __exit__(self, *a): pass
        def compact(c):
            return [iso.step('loader', '^SELECT_READY$', [iso.install.keys('n', .01)]),
                    iso.step('done', '^DONE$', timeout=3)]
        def usb(directory, *_):
            target = directory / 'usb.img'; target.write_bytes(b'USB fixture'); return target
        def disk(*args):
            self.assertIsNotNone(host.process.poll(), 'inspected a live fake guest')
            return {'persistence': {'file': 'file', 'file_sha256': 'hash',
                                     'settings': r'C:\CiukiOS\Users\isotester\Settings\desktop.cfg', 'setting': 'value'}}
        def diagnostics(host, shared, usb, directory, p, requests, *args):
            if p == 'selftest': (directory / 'SELFTEST.LOG').write_bytes(BASELINE[0])
            return disk()
        self.script.write_text(json.dumps({'normal_boot': True, 'records': ['SELECT_READY'],
                                           'writer': True, 'on_key': {'n': ['DONE']}}))
        with patch.dict(os.environ, CIUKI_FAKE_SCRIPT=str(self.script)), \
             patch.object(runner, 'git_identity', return_value={'revision': 'fixture', 'dirty': False}), \
             patch.object(iso.install, 'steps', side_effect=compact), \
             patch.object(iso, 'steps', side_effect=compact), \
             patch.object(iso.install, 'disk_check', side_effect=disk), \
             patch.object(iso, 'inspect', side_effect=diagnostics), \
             patch.object(iso, 'usb_inventory', return_value=DESTINATION), \
             patch.object(iso, 'filtered_selftest', return_value=REPORT), \
             patch.object(iso, 'logical_hash', return_value='same logical bytes'), \
             patch.object(iso, 'make_usb', side_effect=usb), \
             patch.object(endpoint, 'certificates', return_value='a'*64), \
             patch.object(endpoint, 'Server', Server), \
             res.ExclusiveLock(self.root / 'common.lock'):
            result, parent = runner.run_case(self.root, 'suite', case(), profile, self.iso,
                str(ROOT / 'tests/host/fake_qemu.py'), self.bios, host=host, qemu_img=str(self.img))
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertFalse(host.scope_pids(self.cgroup))
        self.assertFalse(list(parent.glob('**/*.qcow2')))
        self.assertEqual(len(result['diagnostic_boots']), len(iso.PHASES))
        for i, row in enumerate(result['diagnostic_boots'], 1):
            self.assertTrue(row['cleanup']['clean']); self.assertIsNone(row['selector'])
            self.assertEqual(row['evidence_kind'], iso.KIND)
            self.assertTrue((parent / ('boot-' + str(i)) / 'serial.log').is_file())
            self.assertEqual(row['image']['sha256'], row['image']['sha256_after'])


class EvidenceTests(unittest.TestCase):
    def setUp(self):
        base = ROOT / 'build/runner-host-tests'; base.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(dir=base); self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name)
        self.serial = self.directory / 'serial.log'

    def test_logon_wait_and_failure_reason_survive_production_privacy_filter(self):
        data = (b'PASS desktop.start ms=135000 pid=77 frames=40 logon_ms=120000 wait_ms=10000 '
                b'deaths=0 restarts=0 session=1 session_ms=5000\n'
                b'FAIL desktop.start ms=600000 pid=0 frames=1 logon_ms=600000 wait_ms=0 '
                b'deaths=0 restarts=0 session=0 session_ms=0 reason=no_logon\n')
        self.assertEqual(iso.filtered_selftest(ROOT, self.directory, data), data)

    def test_installed_partition_is_read_from_overlay_mbr(self):
        mbr = bytearray(512); mbr[510:] = b'\x55\xaa'
        struct.pack_into('<II', mbr, 454, 2048, 4096)
        class Host:
            def overlay_read(self, *args): return mbr
        self.assertEqual(iso.partition(Host(), 'overlay'), (2048*512, 4096*512))
        struct.pack_into('<II', mbr, 454, 2048, iso.setup_cd.SIZE//512)
        with self.assertRaises(iso.EvidenceError): iso.partition(Host(), 'overlay')

    def test_selftest_disk_serial_comparison_is_mandatory(self):
        fixtures = ROOT / 'tests/host/fixtures/selftest'
        data = (fixtures / 't23.txt').read_bytes()
        serial = (fixtures / 't23.serial').read_bytes()
        @contextmanager
        def view(*a): yield lambda *a: data
        self.serial.write_bytes(serial)
        with patch.object(iso, 'volume', side_effect=view):
            result = iso.inspect(None, None, None, self.directory, 'selftest', [])
            self.assertEqual(result['selftest']['status'], 'pass')
            self.assertEqual((self.directory / 'SELFTEST.LOG').read_bytes(), data)
            self.serial.write_bytes(serial.replace(b'build=12345678', b'build=87654321'))
            with self.assertRaises(iso.EvidenceError):
                iso.inspect(None, None, None, self.directory, 'selftest', [])
            self.serial.write_bytes(serial.split(b'event=END')[0])
            with self.assertRaises(iso.EvidenceError):
                iso.inspect(None, None, None, self.directory, 'selftest', [])

    def test_saved_uploaded_byte_identity_and_zero_upload_modes(self):
        data = archive(bundle())
        self.serial.write_bytes(b'Ciuki VMM F0 build 12345678 - CiukiOS\n[collector] code=C10C2026\n'
                                b'[net] dhcp state=bound iface=en0 ip=10.0.2.15 gw=0.0.0.0 dns=0.0.0.0,0.0.0.0 mask=255.255.255.0 lease=86400\n')
        @contextmanager
        def view(*a): yield lambda path, *a: BASELINE[0] if path.endswith('SELFTEST.LOG') else BUILD
        receipt = {'status': 'pass', 'sha256': hashlib.sha256(data).hexdigest(), 'code': endpoint.CODE,
                   'fields': {'version': 'CiukiOS 12345678'}}
        with patch.object(iso, 'volume', side_effect=view), \
             patch.object(iso, 'usb_inventory', return_value=DESTINATION), \
             patch.object(iso, 'usb_bundle', return_value=data):
            self.assertEqual(iso.inspect(None, None, None, self.directory, 'normal', [receipt], BASELINE, DESTINATION)['bundle']['bytes'], len(data))
            observed=self.serial.read_bytes()
            for bad in (observed.replace(b'gw=0.0.0.0',b'gw=10.0.2.2'),
                        observed.replace(b'mask=255.255.255.0',b'mask=255.255.0.0'),
                        observed.replace(b'ip=10.0.2.15',b'ip=0.0.0.0'),
                        observed.replace(b'dhcp state=bound',b'dhcp state=offer')):
                self.serial.write_bytes(bad)
                with self.assertRaises(iso.EvidenceError):
                    iso.inspect(None,None,None,self.directory,'normal',[receipt],BASELINE,DESTINATION)
            self.serial.write_bytes(observed)
            for wrong in ([], [receipt, receipt], [{**receipt, 'sha256': 'wrong'}], [{**receipt, 'status': 'fail'}]):
                with self.assertRaises(iso.EvidenceError):
                    iso.inspect(None, None, None, self.directory, 'normal', wrong, BASELINE, DESTINATION)
            with self.assertRaises(iso.EvidenceError):
                iso.inspect(None, None, None, self.directory, 'unchecked', [receipt], BASELINE, DESTINATION)
            self.assertEqual(iso.inspect(None, None, None, self.directory, 'offline', [], BASELINE, DESTINATION)['uploads'], [])
        with patch.object(iso, 'volume', side_effect=view), \
             patch.object(iso, 'usb_inventory', return_value=DESTINATION), \
             patch.object(iso, 'usb_bundle', return_value=iso.seed_bundle()):
            self.assertEqual(iso.inspect(None, None, None, self.directory, 'removal', [], BASELINE, DESTINATION)['previous_bundle'], 'unchanged')
            with self.assertRaises(iso.EvidenceError):
                iso.inspect(None, None, None, self.directory, 'cancel', [receipt], BASELINE, DESTINATION)
        with patch.object(iso, 'volume', side_effect=view), \
             patch.object(iso, 'usb_inventory', return_value=DESTINATION), \
             patch.object(iso, 'usb_bundle', return_value=data), self.assertRaises(iso.EvidenceError):
            iso.inspect(None, None, None, self.directory, 'rescue-cancel', [], BASELINE, DESTINATION)

    def test_retained_report_persistence_and_exports_across_every_mode(self):
        fixtures = ROOT / 'tests/host/fixtures/selftest'
        raw = (fixtures / 't23.txt').read_bytes()
        self.serial.write_bytes((fixtures / 't23.serial').read_bytes())
        persisted = raw
        @contextmanager
        def view(*a):
            yield lambda path, *a: persisted if path.endswith('SELFTEST.LOG') else BUILD
        with patch.object(iso, 'volume', side_effect=view):
            self.assertEqual(iso.inspect(None, None, None, self.directory, 'selftest', [])['selftest']['status'], 'pass')
        filtered = iso.filtered_selftest(ROOT, self.directory, raw)
        baseline = (raw, filtered)
        self.assertNotEqual(filtered, raw)
        self.assertNotIn(b'00:02:b3:11:22:33', filtered)
        self.assertNotIn(b'192.168.1.23', filtered)
        self.assertIn(b'free_pages=32000', filtered)
        self.serial.write_bytes(b'Ciuki VMM F0 build 12345678 - CiukiOS\n[collector] code=C10C2026\n'
                                b'[net] dhcp state=bound iface=en0 ip=10.0.2.15 gw=0.0.0.0 dns=0.0.0.0,0.0.0.0 mask=255.255.255.0 lease=86400\n')
        for mode, phase in (('normal', 'normal'), ('normal', 'unchecked'), ('safe', 'safe'), ('rescue', 'rescue')):
            files = bundle(mode); files['SELFTEST/SELFTEST.LOG'] = filtered
            data = archive(files)
            requests = [{'status': 'pass', 'sha256': hashlib.sha256(data).hexdigest(), 'code': endpoint.CODE,
                         'fields': {'version': 'CiukiOS 12345678'}}] if phase == 'normal' else []
            with self.subTest(mode=mode), patch.object(iso, 'volume', side_effect=view), \
                 patch.object(iso, 'usb_inventory', return_value=DESTINATION), \
                 patch.object(iso, 'usb_bundle', return_value=data):
                result = iso.inspect(None, None, None, self.directory, phase, requests, baseline, DESTINATION)
                self.assertEqual(result['bundle']['selftest_sha256'], hashlib.sha256(filtered).hexdigest())
                # Valid ZIP and self-test bytes cannot excuse a corrupted persisted report.
                for bad in (b'corrupt', raw[:len(raw)//2], raw.replace(b'free_pages=32000', b'free_pages=31000')):
                    persisted = bad
                    with self.assertRaisesRegex(iso.EvidenceError, 'persisted SELFTEST.LOG'):
                        iso.inspect(None, None, None, self.directory, phase, [], baseline, DESTINATION)
                persisted = raw
                for bad in (b'corrupt', filtered[:len(filtered)//2], raw,
                            filtered.replace(b'free_pages=32000', b'free_pages=31000')):
                    files['SELFTEST/SELFTEST.LOG'] = bad
                    with patch.object(iso, 'usb_bundle', return_value=archive(files)), \
                         self.assertRaisesRegex(iso.EvidenceError, 'exported SELFTEST.LOG'):
                        iso.inspect(None, None, None, self.directory, phase, [], baseline, DESTINATION)
                files['SELFTEST/SELFTEST.LOG'] = filtered
                files['MANIFEST.TXT'] = files['MANIFEST.TXT'].replace(
                    b'ok SELFTEST/SELFTEST.LOG', b'partial SELFTEST/SELFTEST.LOG')
                with patch.object(iso, 'usb_bundle', return_value=archive(files)), \
                     self.assertRaisesRegex(iso.EvidenceError, 'partial, replaced or duplicated'):
                    iso.inspect(None, None, None, self.directory, phase, [], baseline, DESTINATION)
                with self.assertRaisesRegex(iso.EvidenceError, 'baseline absent'):
                    iso.inspect(None, None, None, self.directory, phase, [], None, DESTINATION)

    def test_destination_inventory_rejects_extra_files_for_create_cancel_and_removal(self):
        self.serial.write_bytes(b'fixture serial\n')
        @contextmanager
        def view(*a): yield lambda path, *a: BASELINE[0] if path.endswith('SELFTEST.LOG') else BUILD
        for phase in iso.PHASES[4:]:
            for name in ('CIUKIL01.ZIP', 'CIUK1234.TMP', 'OTHER', 'subdir'):
                after = {**DESTINATION, name: {'directory': name == 'subdir', 'size': 0}}
                with self.subTest(phase=phase, name=name), \
                     patch.object(iso, 'volume', side_effect=view), \
                     patch.object(iso, 'usb_inventory', return_value=after), \
                     self.assertRaisesRegex(iso.EvidenceError, 'destination inventory changed'):
                    iso.inspect(None, None, None, self.directory, phase, [], BASELINE, DESTINATION)
        changed = copy.deepcopy(DESTINATION)
        changed['CIUKILOG.ZIP']['sha256'] = 'new archive'
        self.assertTrue(iso.audit_destination(DESTINATION, changed, False))
        with self.assertRaises(iso.EvidenceError): iso.audit_destination(DESTINATION, changed, True)
        changed['PREP.BAT']['sha256'] = 'changed fixture'
        with self.assertRaises(iso.EvidenceError): iso.audit_destination(DESTINATION, changed, False)
        with self.assertRaises(iso.EvidenceError): iso.audit_destination(DESTINATION, {}, True)


class LocalTLS(unittest.TestCase):
    def test_strict_certificate_chain_and_memorybio_without_listener(self):
        base = ROOT / 'build/host'; base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='iso-strict-tls-', dir=base) as tmp:
            certs = Path(tmp) / 'certs'
            endpoint.certificates(certs)
            verify = ['openssl', 'verify', '-x509_strict', '-purpose', 'sslserver',
                      '-CAfile', str(certs / 'ca.pem'), '-verify_hostname']
            result = subprocess.run([*verify, 'ciukios.com', str(certs / 'leaf.pem')],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([*verify, 'wrong.invalid', str(certs / 'leaf.pem')], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            for name in ('ca', 'leaf'):
                text = subprocess.check_output(['openssl', 'x509', '-in', str(certs / (name + '.pem')), '-text', '-noout'])
                for label in (b'Subject Key Identifier', b'Authority Key Identifier', b'Basic Constraints: critical', b'Key Usage: critical'):
                    self.assertIn(label, text)
                if name == 'leaf':
                    self.assertIn(b'TLS Web Server Authentication', text)
                    self.assertIn(b'DNS:ciukios.com', text)
            client = ssl.create_default_context(cafile=str(certs / 'ca.pem'))
            # Add strict checks on older Python too; never clear default flags.
            client.verify_flags |= ssl.VERIFY_X509_STRICT
            server = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            server.load_cert_chain(str(certs / 'leaf.pem'), str(certs / 'leaf.key'))
            def handshake(hostname, context=client):
                ci, co, si, so = (ssl.MemoryBIO() for _ in range(4))
                peers = (context.wrap_bio(ci, co, server_hostname=hostname), server.wrap_bio(si, so, server_side=True))
                done = [False, False]
                for _ in range(100):
                    for i, peer in enumerate(peers):
                        if not done[i]:
                            try: peer.do_handshake(); done[i] = True
                            except ssl.SSLWantReadError: pass
                    si.write(co.read()); ci.write(so.read())
                    if all(done): return peers[0]
                self.fail('MemoryBIO handshake did not finish')
            peer = handshake('ciukios.com')
            self.assertEqual(peer.getpeercert()['subjectAltName'], (('DNS', 'ciukios.com'),))
            with self.assertRaises(ssl.SSLCertVerificationError): handshake('wrong.invalid')
            with self.assertRaises(ssl.SSLCertVerificationError): handshake('ciukios.com', ssl.create_default_context())

    def test_synthetic_ca_and_real_fat16_peripheral(self):
        base = ROOT / 'build/host'; base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='iso-usb-', dir=base) as tmp:
            directory = Path(tmp); certs = directory / 'certs'
            ca_id = endpoint.certificates(certs)
            self.assertEqual(len(ca_id), 64)
            usb = iso.make_usb(directory, certs, ca_id)
            self.assertEqual(iso.usb_bundle(usb), iso.seed_bundle())
            self.assertEqual(usb.stat().st_size, iso.USB_SIZE)
            before = iso.usb_inventory(usb)
            self.assertEqual(set(before), {'CIUKILOG.ZIP', 'FIXTURE.CER', 'PREP.BAT'})
            for name in ('CIUKIL01.ZIP', 'CIUK1234.TMP'):
                extra = directory / name; extra.write_bytes(b'unexpected publication')
                subprocess.run(['mcopy', '-i', str(usb), str(extra), '::/' + name], check=True)
                after = iso.usb_inventory(usb)
                self.assertIn(name, after)
                for interrupted in (False, True):
                    with self.assertRaises(iso.EvidenceError): iso.audit_destination(before, after, interrupted)
            with usb.open('rb') as stream:
                fat = iso.inventory.FatVolume(stream)
                self.assertEqual(fat.kind, 16)
                records = fat.walk()
                self.assertTrue(any(p.endswith('\\FIXTURE.CER') for p in records))
                self.assertFalse(any(p.endswith('\\CA.KEY') or p.endswith('\\LEAF.KEY') for p in records))

    def test_actual_tls_protocol_and_certificate_refusal_loopback_only(self):
        base = ROOT / 'build/host'; base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='iso-tls-', dir=base) as tmp:
            directory = Path(tmp); certs = directory / 'certs'
            endpoint.certificates(certs)
            try: server = endpoint.Server(directory, certs)
            except PermissionError as error:
                self.skipTest('sandbox denies loopback listener: ' + str(error))
            with server:
                context = ssl.create_default_context(cafile=str(certs / 'ca.pem'))
                context.verify_flags |= ssl.VERIFY_X509_STRICT
                # HTTPConnection's transport is loopback; TLS reference name
                # and the HTTP Host field are independently the production name.
                import socket
                raw = socket.create_connection(('127.0.0.1', server.port), timeout=10)
                wrapped = context.wrap_socket(raw, server_hostname='ciukios.com')
                body, headers = multipart()
                connection = http.client.HTTPConnection('127.0.0.1', server.port, timeout=10)
                connection.sock = wrapped
                connection.request('POST', '/report/upload.php?client=ciukios&lang=en', body, headers)
                response = connection.getresponse()
                self.assertEqual(response.status, 200); self.assertEqual(response.read(), b'OK C10C2026\n')
                connection.close()
                self.assertEqual(server.requests[0]['sha256'], hashlib.sha256(archive(bundle())).hexdigest())
                with socket.create_connection(('127.0.0.1', server.port), timeout=10) as raw:
                    with self.assertRaises(ssl.SSLCertVerificationError):
                        context.wrap_socket(raw, server_hostname='wrong.invalid')
                self.assertEqual(len(server.requests), 1)


if __name__ == '__main__':
    unittest.main()

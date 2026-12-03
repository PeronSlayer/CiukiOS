"""Download acceptance fixture/runner and hostile disk-oracle controls; no guest."""
import copy
import hashlib
import http.client
import io
from contextlib import contextmanager
import tempfile
from unittest.mock import patch
import json
from pathlib import Path
import ssl
import sys
import unittest
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance
import browser_download as dl
import https_fixture
import run as runner


class DownloadAcceptance(unittest.TestCase):
    def test_truncated_failure_wait_renews_only_on_receive_progress(self):
        from tests.host.test_acceptance import FakeQMP, drive
        prefix = '[console] [netsurf] download event='
        case = copy.deepcopy(next(c for c in self.cases() if c['id'] == 'beta-download-truncated'))
        self.assertEqual(case['steps'][-1]['name'], 'failure-cleanup')
        for stalled in (False, True):
            rows = [(0, prefix + 'create quota=268435456')]
            rows += [(t, prefix + 'progress phase=receive bytes=' +
                      str((1 if stalled else t) * 154 * 1024)) for t in range(1, 107)]
            rows.append((107, prefix + 'transport-error'))
            with self.subTest(stalled=stalled), tempfile.TemporaryDirectory() as folder:
                session = acceptance.Session(case, '12345678', Path(folder), ROOT)
                drive(session, FakeQMP(parser=session.parser), until=110, step=.5, lines=rows)
                self.assertEqual(bool(session.failed), stalled, session.state)
                self.assertTrue(session.done or session.failed, session.state)
                if stalled:
                    self.assertEqual(session.state[-1]['failure_kind'], 'timeout')

    def test_progress_budgets_outlive_img25_rate_and_expire_when_idle(self):
        # The real recipe needs ~213 s at img25's measured 154 KiB/s.
        # Replay beyond its former 90 s step and 180 s outer deadlines.
        from tests.host.test_acceptance import FakeQMP, drive
        prefix = '[console] [netsurf] download event='
        case = copy.deepcopy(next(c for c in self.cases() if c['id'] == 'beta-download-large'))
        case['steps'] = [case['steps'][1]]
        rows = [(t, prefix + 'progress phase=receive bytes=' + str(t * 154 * 1024))
                for t in range(1, 213)]
        rows.append((213, prefix + 'complete bytes=33554432'))
        with tempfile.TemporaryDirectory() as folder:
            session = acceptance.Session(case, '12345678', Path(folder), ROOT)
            drive(session, FakeQMP(parser=session.parser), until=215, step=.5, lines=rows)
            self.assertTrue(session.done and not session.failed, session.state)
        budget, history, deadline = dl.ProgressBudget(), [], 180
        for t, line in rows[:-1]:
            history.append({'text': line})
            deadline = budget.observe(history, t, deadline, 180)
            self.assertLess(t, deadline)
        self.assertEqual(deadline, 212 + 180)
        # Duplicates, backwards counts, readiness, unrelated phases/garbage,
        # and counts above the actual download quota do not renew the timer.
        for text in (rows[-2][1], prefix + 'progress phase=receive bytes=1',
                     prefix + 'progress phase=receive bytes=268435457',
                     prefix + 'progress phase=receive bytes=' + '9' * 5000,
                     prefix + 'progress phase=unknown bytes=33554432', 'POLLIN'):
            history.append({'text': text})
            self.assertEqual(budget.observe(history, 390, deadline, 180), deadline)
        stalled = [(1, prefix + 'progress phase=receive bytes=1024'),
                   *[(t, prefix + 'progress phase=receive bytes=1024') for t in range(2, 95)]]
        with tempfile.TemporaryDirectory() as folder:
            session = acceptance.Session(case, '12345678', Path(folder), ROOT)
            drive(session, FakeQMP(parser=session.parser), until=100, step=.5, lines=stalled)
            self.assertTrue(session.failed)
            self.assertEqual(session.state[0]['failure_kind'], 'timeout')

    def test_receive_cannot_renew_save_and_each_phase_starts_at_zero(self):
        rows = [{'text': '[netsurf] download event=progress phase=receive bytes=33554432'}]
        budget = dl.ProgressBudget()
        self.assertEqual(budget.observe(rows, 80, 90, 90, 'save'), 90)
        rows.append({'text': '[console] [netsurf] download event=progress phase=save bytes=65536'})
        self.assertEqual(budget.observe(rows, 89, 90, 30, 'save'), 119)
        # Historical progress before this step's cursor cannot extend it.
        budget = dl.ProgressBudget(start=len(rows))
        self.assertEqual(budget.observe(rows, 100, 110, 30), 110)

    def cases(self):
        return json.loads((ROOT / 'tests/suites/beta-download.json').read_text())['cases']

    def test_cases_and_fixture_gate(self):
        profile = json.loads((ROOT / 'tests/profiles/qemu-t23.json').read_text())
        cases = self.cases()
        self.assertEqual(len(cases), 9)
        for c in cases:
            acceptance.validate_case(c)
            self.assertTrue(runner.browser_case(c))
            args, request = runner.qemu_args('/qemu', profile, {**c, '_browser_ports': (1234, 1235)}, '12345678',
                                            ROOT / 'build/test-runs/fake/run.qcow2', Path('/bios'))
            self.assertEqual(request, dl.selector(c).format(run_id='12345678'))
            self.assertEqual(args.count('-netdev'), 1)
            self.assertIn('guestfwd=', args[args.index('-netdev') + 1])
            self.assertTrue(any('opt/it.alcybercloud.ciukios/test,string=f6:browser' in a for a in args))
            self.assertTrue(c['disk'].get('absent'))
        integrated = {c['id']: c for c in runner.load_suite('acc-t23')['cases']}
        for c in cases:self.assertEqual(c, integrated[c['id']])
        with self.assertRaises(ValueError):dl.validate({'route': '../../private'})

    def test_input_precedes_its_result_wait(self):
        # Execute the actual recipes through Session. Replies exist only
        # after the corresponding key: fabricated pre-action serial replies
        # would conceal a wait-before-input deadlock in the case itself.
        from tests.host.test_acceptance import FakeQMP, drive
        prefix = '[console] [netsurf] download event='
        replies = {
            'small': {'ret#1': [prefix + 'saved bytes=1024'],
                      'ret#2': ['[user 8] [desktop] window pid=9 window=4 owner=0 modal=0 state=shown title=CiukNote_-_beta-small.txt']},
            'large': {'ret#1': [prefix + 'saved bytes=33554432']},
            'chunked': {'ret#1': [prefix + 'saved bytes=33554432']},
            'cancel': {'delete': [prefix + 'cancel phase=progress']},
            'duplicate': {'ret#1': [prefix + 'save-error errno=17'], 'ret#2': [prefix + 'saved bytes=1024']},
            'denied': {'ret#1': [prefix + 'save-error errno=13'], 'ret#2': [prefix + 'saved bytes=1024']},
            'cancel-save': {'esc': [prefix + 'cancel phase=save']},
        }
        for case in self.cases():
            route = case['id'].removeprefix('beta-download-')
            with self.subTest(case=case['id']), tempfile.TemporaryDirectory() as folder:
                session = acceptance.Session(case, '12345678', Path(folder), ROOT)
                qmp = FakeQMP(on_key=replies.get(route, {}), parser=session.parser)
                lines = [(0, prefix + 'create quota=268435456')]
                if route == 'truncated': lines.append((0.1, prefix + 'transport-error'))
                elif route == 'full': lines.append((0.1, prefix + 'storage-error errno=28'))
                elif route != 'cancel':
                    lines.append((0.1, prefix + 'complete bytes=' + ('33554432' if route in ('large', 'chunked') else '1024')))
                with patch.object(acceptance.time, 'sleep', lambda _: None):
                    drive(session, qmp, until=130, lines=lines)
                self.assertTrue(session.done and not session.failed, session.state)
                self.assertTrue(all(row['status'] == 'pass' for row in session.state), session.state)
                if route in replies: self.assertTrue(qmp.inputs)

    def test_probe_allowlist_is_narrow(self):
        for text, good in [
            ('L:SELECT_SOURCE=fw_cfg', True), ('L:SELECT_SOURCE=bootcfg', False),
            ('CIUKI_TEST v=1 run=12345678 seq=000001 probe=browser event=BEGIN', True),
            ('CIUKI_TEST v=1 run=87654321 seq=000001 probe=browser event=DATA case=x', False),
            ('CIUKI_TEST v=1 run=12345678 seq=000003 probe=browser event=END status=FAIL', False),
            ('CIUKI_TEST v=1 run=12345678 seq=000002 probe=other event=DATA case=x', False),
            ('Ciuki VMM panic: failure', False)]:
            t = acceptance.Timeline('12345678', browser_download=True)
            t.feed(text.encode())
            self.assertEqual(t.failure is None, good, text)
        t = acceptance.Timeline('12345678')
        t.feed(b'L:SELECT_SOURCE=fw_cfg')
        self.assertIsNotNone(t.failure)

    def test_disk_failure_controls(self):
        c = next(c for c in self.cases() if c['id'] == 'beta-download-large')
        want = c['disk']['files'][0]
        absence = {'absent': [{'pattern': p, 'count': 0, 'present': []} for p in c['disk']['absent']]}
        delta = {'added': [{'kind': 'file', **want}], 'probe': absence}
        self.assertEqual(acceptance.disk_check(c['disk'], delta)['status'], 'pass')
        for field, value in [('sha256', '0' * 64), ('size', want['size'] - 1)]:
            bad = copy.deepcopy(delta)
            bad['added'][0][field] = value
            self.assertEqual(acceptance.disk_check(c['disk'], bad)['status'], 'fail')
        for bad in ({}, {'probe': absence}, {'error': 'unreadable overlay'}, {**delta, 'probe': {}}):
            self.assertEqual(acceptance.disk_check(c['disk'], bad)['status'], 'fail')
        bad = copy.deepcopy(delta)
        bad['probe']['absent'][0].update(count=1, present=[r'C:\Documents\.netsurf-left'])
        self.assertEqual(acceptance.disk_check(c['disk'], bad)['status'], 'fail')

    def test_fixture_wire_without_sockets(self):
        class Socket:
            def __init__(self, data):self.data=data
            def makefile(self, *args):return io.BytesIO(self.data)
        for route in ('small', 'chunked', 'truncated', 'empty', 'empty-chunked'):
            handler=https_fixture.Handler.__new__(https_fixture.Handler)
            records=[]
            class Server:
                scheme='https'
                observe=staticmethod(records.append)
            handler.server=Server();handler.connection=object()
            handler.request_version='HTTP/1.1';handler.requestline='GET /dl/'+route+' HTTP/1.1'
            handler.command='GET';handler.path='/dl/'+route;handler.wfile=io.BytesIO()
            handler._download(route)
            response=http.client.HTTPResponse(Socket(handler.wfile.getvalue()));response.begin()
            self.assertEqual(response.status,200)
            self.assertIn('attachment;',response.getheader('Content-Disposition'))
            h=hashlib.sha256();count=0
            try:
                while data:=response.read(16384):h.update(data);count+=len(data)
            except http.client.IncompleteRead:
                self.assertEqual(route,'truncated')
            if route=='truncated':self.assertEqual(count,dl.ROUTES[route]//2)
            else:self.assertEqual((count,h.hexdigest()),(dl.ROUTES[route],dl.digest(count)))
            self.assertEqual(records[0]['bytes'],count)

    def test_full_disk_fixture_staging_and_failure_cleanup(self):
        import dos_games,dos_fixtures,win32_inventory
        out=ROOT/'build/host/beta-download';out.mkdir(parents=True,exist_ok=True)
        class Fat:
            kind=32;clusters=16;cluster_bytes=1024*1024
            def __init__(self, stream):
                self.fat=b'\0'*72
                if Fat.calls:self.fat=b'\0'*8+b'\xff\xff\xff\x0f'*12+b'\0'*16
                Fat.calls+=1
        class Host:
            @contextmanager
            def export_writable(self, overlay, directory, offset, size):
                self.args=(overlay,directory,offset,size)
                volume=Path(directory)/'volume';volume.write_bytes(b'fixture');yield volume
        case={'browser_download':{'route':'full'}}
        with tempfile.TemporaryDirectory(dir=out) as name:
            directory=Path(name);overlay=directory/'run.qcow2';host=Host()
            for failure in (False,True):
                Fat.calls=0
                def copy(args):
                    self.assertEqual(args[0],'mcopy')
                    self.assertEqual(Path(args[3]).stat().st_size,12*1024*1024)
                    if failure:raise ValueError('injected copy failure')
                import native_paths  # img53L: the synthetic volume is a layout-0 one
                with patch.object(dos_games,'partition',return_value=(512,32*1024*1024)), \
                     patch.object(native_paths,'detect',return_value=native_paths.Layout(0)), \
                     patch.object(dos_fixtures,'run',side_effect=copy),patch.object(win32_inventory,'FatVolume',Fat):
                    if failure:
                        with self.assertRaisesRegex(ValueError,'injected'):dl.stage(host,case,Path('canonical'),overlay,directory)
                    else:self.assertEqual(dl.stage(host,case,Path('canonical'),overlay,directory)['free_bytes'],4*1024*1024)
                self.assertFalse((directory/'download-fill.bin').exists())
                self.assertEqual(host.args,(overlay,directory,512,32*1024*1024))

    def test_fixture_https_streams(self):
        server = https_fixture.FixtureServer(ROOT / 'tests/suites/fixtures/f6-browser').start()
        self.addCleanup(server.stop)
        # Trust only the authored fixture CA, with its fixture.test SNI/name.
        context = ssl.create_default_context(cafile=str(ROOT / 'tests/suites/fixtures/f6-browser/ca.pem'))
        import socket
        for route in ('small', 'large', 'chunked', 'truncated'):
            connection = http.client.HTTPSConnection('fixture.test', server.https_port, context=context, timeout=30)
            connection._create_connection = lambda addr, timeout, source_address=None: socket.create_connection(('127.0.0.1', addr[1]), timeout)
            try:
                connection.request('GET', '/dl/' + route)
                response = connection.getresponse()
                self.assertEqual(response.status, 200)
                self.assertIn('attachment;', response.getheader('Content-Disposition'))
                digest = hashlib.sha256()
                count = 0
                while data := response.read(16384):
                    digest.update(data);count += len(data)
                size = dl.ROUTES[route]
                if route == 'truncated':
                    self.assertLess(count, size)
                else:
                    self.assertEqual(count, size)
                    self.assertEqual(digest.hexdigest(), dl.digest(size))
            finally:
                connection.close()

    def test_fixture_outlives_a_reader_that_stalls(self):
        """fx-b2acc (acc-t23 fed1324f/0ae74786): the listener gave a connection
        up after 5 host seconds without room to write, 1.8 seconds of a guest
        at 0.36 of the host's time, and the guest saw a reset in mid-body
        (7.5 of 32 MiB). The limit is a hang guard at the slowest admitted
        guest rate; a reader that stops for longer than the old limit with
        the listener's buffers full still receives the whole body."""
        import guest_time, socket, time
        server = https_fixture.FixtureServer(ROOT / 'tests/suites/fixtures/f6-browser').start()
        self.addCleanup(server.stop)
        peer = socket.create_connection(('127.0.0.1', server.http_port), timeout=30)
        self.addCleanup(peer.close)
        peer.sendall(b'GET /dl/large HTTP/1.1\r\nHost: fixture.test\r\n\r\n')
        head = b''
        while b'\r\n\r\n' not in head:
            head += peer.recv(4096)
        head, body = head.split(b'\r\n\r\n', 1)
        self.assertIn(b'200', head.split(b'\r\n')[0])
        time.sleep(6.5)                      # nothing is read: the listener's write waits on full buffers
        digest = hashlib.sha256(body); count = len(body)
        while data := peer.recv(65536):
            digest.update(data); count += len(data)
        size = dl.ROUTES['large']
        self.assertEqual(count, size)        # before the fix: the listener closed after 5 s, a few MiB arrived
        self.assertEqual(digest.hexdigest(), dl.digest(size))
        served = [r for r in server.snapshot()['requests'] if r.get('path') == '/dl/large']
        self.assertEqual(served[0]['bytes'], size)
        self.assertEqual(https_fixture.CONNECTION_STALL, https_fixture.CONNECTION_STALL_GUEST / guest_time.GUEST_RATE_MIN)
        self.assertGreaterEqual(https_fixture.CONNECTION_STALL, 50)

    def test_relay_waits_for_room_without_spinning(self):
        """fx-b2acc: the guestfwd relay's output is the non-blocking socket of
        its input; with the guest side full it spun on EAGAIN for the whole
        transfer, one host CPU per connection. It waits for room now: the
        CPU time it uses while its peer reads nothing stays small."""
        import resource, socket, subprocess, sys, time
        server = https_fixture.FixtureServer(ROOT / 'tests/suites/fixtures/f6-browser').start()
        self.addCleanup(server.stop)
        guest, child = socket.socketpair()
        relay = subprocess.Popen([sys.executable, '-B', str(ROOT / 'scripts/test/https_fixture.py'), 'relay', '127.0.0.1', str(server.http_port)],
                                 stdin=child, stdout=child, stderr=subprocess.DEVNULL)
        child.close()
        try:
            guest.sendall(b'GET /dl/large HTTP/1.1\r\nHost: fixture.test\r\n\r\n')
            guest.settimeout(30); self.assertTrue(guest.recv(4096))
            before = resource.getrusage(resource.RUSAGE_CHILDREN)
            time.sleep(3.0)                  # the relay's output is full
            relay.kill(); relay.wait()
            after = resource.getrusage(resource.RUSAGE_CHILDREN)
            used = (after.ru_utime + after.ru_stime) - (before.ru_utime + before.ru_stime)
            self.assertLess(used, 1.0, 'the relay used %.2f s of CPU in 3 s of waiting' % used)   # before the fix: about 3 s
        finally:
            if relay.poll() is None:
                relay.kill(); relay.wait()
            guest.close()


if __name__ == '__main__':
    unittest.main()

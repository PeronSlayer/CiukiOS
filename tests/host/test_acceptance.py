"""fx-accept: the acceptance runner (scripts/test/acceptance.py), its run.py
integration, the acc-t23 suite, the site snapshots of the HTTPS fixture, the
ISO generators and the guest record formats the suite matches. Host evidence
only: no QEMU (tests/host/fake_qemu.py stands in), no image.
"""
import copy
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import acceptance  # noqa: E402
import acceptance_selftest as st  # noqa: E402
import https_fixture  # noqa: E402
import iso_fixtures  # noqa: E402
import loader_model  # noqa: E402
import resources as res  # noqa: E402
import run as runner  # noqa: E402
import win32_inventory  # noqa: E402
import qmp as qmp_client  # noqa: E402
from evidence import EvidenceNotRun  # noqa: E402
from test_normal_boot import frame as desktop_frame  # noqa: E402
from test_runner import FakeHost, DRAINED  # noqa: E402

D = '[user 7] [desktop]'
SCRATCH = ROOT / 'build/host/acceptance'
SCRATCH.mkdir(parents=True, exist_ok=True)
HAVE_XORRISO = shutil.which('xorriso') is not None


class ResponsivenessAttributionTests(unittest.TestCase):
    def replay(self, change=None):
        texts = [D + ' window-thread pid=12 window=4 tid=23 hwnd=9']
        texts += ['[win32] activity pid=12 tid=23 task=56 start_ms=%u end_ms=%u user_ms=800 kernel_ms=10 blocked_ms=0' % (i, i+1000)
                  for i in range(1000, 8000, 1000)]
        texts.insert(5, D + ' not-responding pid=12 window=4 state=1 cause=ping sent_ns=1000000000 now_ns=6000000000')
        texts.append(D + ' not-responding pid=12 window=4 state=0 cause=pong now_ns=8000000000')
        if change:
            texts = change(texts)
        rows = [{'i': i, 'boot': 1, 'text': text} for i, text in enumerate(texts)]
        hit = next(r for r in rows if 'state=1' in r['text'])
        return acceptance.responsiveness_gap(hit, rows)

    def test_runnable_user_work_reports_the_cpu_split(self):
        gap = self.replay()
        self.assertEqual(gap['classification'], 'tcg-user-work')
        self.assertEqual((gap['user_ms'], gap['kernel_ms'], gap['blocked_ms']), (5600, 70, 0))

    def test_6800_ms_user_work_without_syscall_returns_is_cpu_bound(self):
        def samples(texts):
            # These are the independent one-second scheduler snapshots. No
            # syscall completion record occurs during this seven-second gap.
            return [s.replace('user_ms=800 kernel_ms=10',
                              'user_ms=800 kernel_ms=0' if 'start_ms=7000 ' in s
                              else 'user_ms=1000 kernel_ms=0') for s in texts]
        gap=self.replay(samples)
        self.assertEqual(gap['classification'], 'tcg-user-work')
        self.assertEqual((gap['user_ms'],gap['kernel_ms'],gap['blocked_ms']), (6800,0,0))
        gap=self.replay(lambda t: samples(t)+[
            '[win32] syscall-slow pid=12 tid=23 task=56 name=CloseHandle start_ms=7000 end_ms=7251 ms=251 wait=drive blocked_ms=251'])
        self.assertEqual(gap['classification'], 'ciukios-wait')

    def test_every_slow_syscall_blocks_even_without_sleep(self):
        gap = self.replay(lambda t: t + ['[win32] syscall-slow pid=12 tid=23 task=56 name=ReadFile start_ms=7000 end_ms=7400 ms=400 wait=none blocked_ms=0'])
        self.assertEqual(gap['classification'], 'ciukios-wait')

    def test_wait_timeout_overrun_keeps_system_attribution(self):
        # Deliberate on-time waits now emit no syscall-slow record. A real
        # overrun keeps the existing grammar and must still block acceptance.
        gap = self.replay(lambda t: t + ['[win32] syscall-slow pid=12 tid=23 task=56 name=Wait op=257 action=0 start_ms=6000 end_ms=7251 ms=1251 wait=thread blocked_ms=1251'])
        self.assertEqual(gap['classification'], 'ciukios-wait')
        gap = self.replay(lambda t: [s.replace('blocked_ms=0', 'blocked_ms=1000') for s in t])
        self.assertEqual(gap['classification'], 'ciukios-wait') # absence of slow rows never proves CPU work

    def test_blocked_thread_is_not_exempt(self):
        gap = self.replay(lambda t: [s.replace('blocked_ms=0', 'blocked_ms=300') for s in t])
        self.assertEqual(gap['classification'], 'ciukios-wait')
        self.assertEqual((gap['blocked_total_ms'], gap['declared_wait_ms']), (2100, None))  # pre-fx-acc10 records

    def test_blocked_split_names_the_declared_waits_without_exempting_them(self):
        """fx-acc10: the VISE installer on beta-img10 was blocked for 7-30 s
        with no slow syscall; the gap now says how much of that was a declared
        wait and in which call. The classification stays fail-closed."""
        def waits(texts):
            out = []
            for s in texts:
                if s.startswith('[win32] activity ') and 'start_ms=3000 ' in s:
                    s = s.replace('user_ms=800 kernel_ms=10 blocked_ms=0',
                                  'user_ms=1 kernel_ms=2 blocked_ms=997 wait_ms=990 longest=Sleep:2147483648:5:990')
                elif s.startswith('[win32] activity '):
                    s += ' wait_ms=0'
                out.append(s)
            return out
        gap = self.replay(waits)
        self.assertEqual(gap['classification'], 'ciukios-wait')
        self.assertEqual(gap['blocked_total_ms'], 997)
        self.assertEqual(gap['declared_wait_ms'], 990)
        self.assertEqual(gap['longest_calls'], [('Sleep', 990)])

    def test_blocked_split_names_the_ipc_peer(self):
        """fx-q3ping: acc-quake3 63fa5d2f's installer gaps were chains of
        515 ms IPCReceive calls; the record now names the service waited on."""
        def waits(texts):
            out = []
            for s in texts:
                if s.startswith('[win32] activity ') and 'start_ms=3000 ' in s:
                    s = s.replace('user_ms=800 kernel_ms=10 blocked_ms=0',
                                  'user_ms=0 kernel_ms=1 blocked_ms=990 wait_ms=990 '
                                  'longest=IPCReceive:2147483648:64:515 peer=33:registry')
                elif s.startswith('[win32] activity '):
                    s += ' wait_ms=0'
                out.append(s)
            return out
        gap = self.replay(waits)
        self.assertEqual(gap['classification'], 'ciukios-wait')
        self.assertEqual(gap['longest_calls'], [('IPCReceive@registry', 515)])

    def test_blocked_split_ignores_an_unformatted_peer_name(self):
        """fx-q3kernel: before klog had string precision, beta-img14's records
        (acc-t23 5820ad31) printed `peer=6:%.15s`; the peer is its pid then."""
        def waits(texts):
            out = []
            for s in texts:
                if s.startswith('[win32] activity ') and 'start_ms=3000 ' in s:
                    s = s.replace('user_ms=800 kernel_ms=10 blocked_ms=0',
                                  'user_ms=0 kernel_ms=1 blocked_ms=990 wait_ms=990 '
                                  'longest=IPCReceive:2147483648:64:515 peer=6:%.15s')
                elif s.startswith('[win32] activity '):
                    s += ' wait_ms=0'
                out.append(s)
            return out
        gap = self.replay(waits)
        self.assertEqual(gap['longest_calls'], [('IPCReceive@6', 515)])

    def test_missing_samples_recovery_or_thread_identity_fail_closed(self):
        for change in (lambda t: t[1:], lambda t: t[:-1],
                       lambda t: [s for s in t if 'start_ms=3000 ' not in s],
                       lambda t: [s.replace('tid=23 task=', 'tid=24 task=') for s in t],
                       lambda t: [s.replace('user_ms=800 kernel_ms=10', 'user_ms=10 kernel_ms=800') for s in t]):
            with self.subTest(change=change):
                self.assertEqual(self.replay(change)['classification'], 'unattributed')

    def test_other_threads_do_not_hide_or_invent_a_ui_wait(self):
        gap = self.replay(lambda t: t + ['[win32] syscall-slow pid=12 tid=99 task=70 start_ms=7000 end_ms=7400 ms=400 wait=server'])
        self.assertEqual(gap['classification'], 'tcg-user-work')

    def test_suppressed_records_and_long_aggregates_fail_closed(self):
        gap = self.replay(lambda t: t + ['[win32] syscall-suppressed pid=12 tid=23 task=56 start_ms=6000 end_ms=8000 count=1 max_ms=400'])
        self.assertEqual(gap['classification'], 'ciukios-wait')
        gap = self.replay(lambda t: [s for s in t if not s.startswith('[win32] activity ')] +
                          ['[win32] activity pid=12 tid=23 task=56 start_ms=1000 end_ms=8000 user_ms=6000 kernel_ms=0 blocked_ms=0'])
        self.assertEqual(gap['classification'], 'unattributed')


def struct_unpack(fmt, data, offset):
    return struct.unpack_from(fmt, data, offset)


def ppm(colour, width=320, height=320):
    return b'P6\n%d %d\n255\n' % (width, height) + bytes(colour) * (width * height)


def case(**fields):
    base = {'id': 'fixture', 'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23', 'item': 1,
            'title': 'fixture', 'timeout': 60, 'expected': {'evidence_kind': 'acceptance'}, 'steps': []}
    base.update(fields)
    return base


def boot_lines(display='mode=280 1024x768x32 saved=0 safe=0', build='f5242070d0b4'):
    return ['L:SELECT_SOURCE=menu', 'Ciuki VMM F0 build %s - CiukiOS' % build, '[supervisor] bootstrap: spawning /Programs/desktop',
            '[supervisor] desktop pid=3 pgid=3', '%s display start %s' % (D, display)]


class FakeQMP:
    """The QMP surface Session uses: commands, input batches, events, screendumps."""
    def __init__(self, frames=None, on_key=None, parser=None):
        self.events = []; self.commands = []; self.inputs = []; self.private_inputs = 0
        self.frames = list(frames or [ppm((0, 0, 0))]); self.shots = 0
        self.on_key = dict(on_key or {}); self.counts = {}; self.parser = parser
        self.withhold_screendump = None   # fx-hlacc3: as qmp.QMP
        self.timeout_dump_lines = ['[hungtask] dump reason=sysrq-t seq=1 tasks=1',
                                   '[hungtask] task name=desktop state=R', '[hungtask] dump-end seq=1 lines=3 truncated=0']

    def command(self, name, arguments=None, private=False):
        if name == 'screendump' and self.withhold_screendump:
            raise qmp_client.ScreendumpWithheld('screendump withheld: ' + self.withhold_screendump)
        self.commands.append((name, '<private>' if private else arguments))
        if name == 'send-key' and self.parser:
            for line in self.timeout_dump_lines:
                self.parser.feed(line.encode() + b'\n')
        if name == 'screendump':
            Path(arguments['filename']).write_bytes(self.frames[min(self.shots, len(self.frames) - 1)])
            self.shots += 1
        return {}

    def input_events(self, events, private=False):
        if private:
            # fx-hlacc3: the keys of a private input are not kept by this fake either.
            self.private_inputs += 1
            return self.command('input-send-event', None, private=True)
        self.inputs.append(events)
        for event in events:
            if event['data']['down']:
                key = event['data']['key']['data']
                self.counts[key] = self.counts.get(key, 0) + 1
                for item in self.on_key.get('%s#%d' % (key, self.counts[key]), self.on_key.get(key, [])):
                    if isinstance(item, dict):
                        self.events.append(item)
                    else:
                        self.parser.feed(item.encode() + b'\n')

    def pressed(self):
        return [e['data']['key']['data'] for batch in self.inputs for e in batch if e['data']['down']]


def drive(session, qmp, until=30.0, step=0.05, lines=(), clock=None):
    """Tick the session on a virtual clock; lines are (time, text)."""
    pending = sorted(lines, key=lambda x: x[0]); now = 0.0
    session.parser.clock = clock
    while now < until and not session.done and not session.failed:
        while pending and pending[0][0] <= now:
            session.parser.feed(pending.pop(0)[1].encode() + b'\n')
        session.tick(now, qmp)
        now += step
    return now


class Base(unittest.TestCase):
    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH); self.dir = Path(self.temp.name)
        self.sleep = patch.object(acceptance.time, 'sleep', lambda s: None); self.sleep.start()

    def tearDown(self):
        self.sleep.stop(); self.temp.cleanup()

    def session(self, c, frames=None, on_key=None):
        acceptance.validate_case(c)
        s = acceptance.Session(c, '00000000', self.dir, ROOT, read_ppm=runner.read_ppm,
                               observe_screen=runner.observe_normal_boot_screen)
        return s, FakeQMP(frames, on_key, s.parser)


class GuestTimeTests(Base):
    def sample(self, session, host, text):
        session.parser.clock = lambda: host
        session.parser.feed(text.encode() + b'\n')

    def slow(self, session):
        self.sample(session, 0, '[win32] start tick_ms=1000')
        self.sample(session, 2, '[storage] barrier start_ms=1500 end_ms=2000 ms=999999')
        self.assertEqual(session.parser.guest_time.rate, .5)

    def test_measured_cd_failure_rate_and_latest_timestamp_are_reported(self):
        s, _ = self.session(case(steps=[{'name': 'clock'}]))
        self.sample(s, 133.77, '[desktop] first-stats window_tick_ms=43838')
        self.sample(s, 166.66, '[win32] start pid=12 tick_ms=59349')
        self.assertAlmostEqual(s.parser.guest_time.rate, .4716023, places=6)
        self.sample(s, 226.57, '[storage] barrier start_ms=88000 end_ms=88743')
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        self.assertEqual(summary['guest_time']['last_serial_guest_ms'], 88743)
        text = '\n'.join(acceptance.describe({'case': 'fixture', 'evidence': result}))
        self.assertIn('last_serial_guest_ms=88743', text)
        self.assertIn('guest/host=0.491', text)

    def test_duration_duplicate_older_and_batched_records_do_not_reset_anchor(self):
        s, _ = self.session(case(steps=[{'name': 'clock'}]))
        self.slow(s)
        for host, text in [(3, '[win32] read ms=80000 elapsed_ms=99999'),
                           (4, '[win32] old start_ms=500 end_ms=1900'),
                           (4, '[win32] same tick_ms=2000'),
                           (2, '[win32] batched tick_ms=2200')]:
            self.sample(s, host, text)
        self.assertEqual(s.parser.guest_time.rate, .5)
        self.sample(s, 6, '[win32] tick_ms=4000')
        self.assertEqual(s.parser.guest_time.rate, .5)

    def test_boot_resets_calibration_and_ignores_malformed_fields(self):
        s, _ = self.session(case(steps=[{'name': 'clock'}]))
        self.slow(s)
        self.sample(s, 3, '[win32] tick_ms=123oops start_ms=-1 end_ms=nan')
        self.assertEqual(s.parser.guest_time.last_serial_guest_ms, 2000)
        self.sample(s, 4, 'L:CPU signature=12345678')
        self.assertIsNone(s.parser.guest_time.last_serial_guest_ms)
        self.assertEqual(s.parser.guest_time.rate, .5)
        self.sample(s, 5, '[win32] tick_ms=100')
        self.sample(s, 7, '[win32] tick_ms=2100')
        self.assertEqual(s.parser.guest_time.rate, 1)

    def test_rate_changes_reprice_only_unobserved_time(self):
        s, _ = self.session(case(steps=[{'name': 'clock'}]))
        self.sample(s, 0, '[win32] tick_ms=0')
        self.sample(s, 100, '[win32] tick_ms=10000')
        clock = s.parser.guest_time
        self.assertEqual(clock.deadline(0, 60), 600)
        self.sample(s, 120, '[win32] tick_ms=30000')
        self.assertEqual(clock.deadline(0, 60), 150)
        self.assertFalse(clock.expired(60, 60, 121))
        self.assertTrue(clock.expired(60, 60, 151))
        self.sample(s, 150, '[win32] tick_ms=33000')
        self.assertAlmostEqual(clock.deadline(0, 60), 420)
        self.assertFalse(clock.expired(60, 60, 151))
        # A deadline already inside observed history uses that interval.
        self.assertEqual(clock.deadline(100, 10), 110)

    def test_case_clock_survives_guest_timestamp_reset(self):
        s, _ = self.session(case(steps=[{'name': 'clock'}]))
        self.sample(s, 0, '[win32] tick_ms=0')
        self.sample(s, 100, '[win32] tick_ms=10000')
        self.sample(s, 110, 'L:CPU signature=12345678')
        clock = s.parser.guest_time
        self.assertEqual(clock.deadline(0, 60), 600)
        self.sample(s, 120, '[win32] tick_ms=1000')
        self.sample(s, 130, '[win32] tick_ms=2000')
        self.assertAlmostEqual(clock.deadline(0, 60), 600)

    def test_uncalibrated_stalled_and_extreme_rates_have_finite_bounds(self):
        clock = acceptance.GuestTime()
        self.assertEqual(clock.deadline(10, 60), 70)
        for measured, budget in ((.001, 600), (100, 15), (.47, 60/.47)):
            with self.subTest(rate=measured):
                clock.measured_rate = measured
                self.assertAlmostEqual(clock.deadline(10, 60), 10+budget)
                self.assertFalse(clock.expired(70, 60, 10+budget-.01))
                self.assertTrue(clock.expired(70, 60, 10+budget+.01))

    def test_slow_guest_serial_event_settle_and_action_steps(self):
        for step in ({'wait': '^done$'}, {'wait_event': 'SHUTDOWN', 'arm': 'shutdown'},
                     {'settle': 3}, {'actions': [{'sleep': 3}]}):
            with self.subTest(step=step):
                s, qmp = self.session(case(steps=[{'name': 'slow', 'timeout': 2, **step}]))
                self.slow(s)
                s.tick(2, qmp)
                s.tick(4.1, qmp)  # host budget expired, guest budget has not
                self.assertIsNone(s.failed)
                self.assertFalse([c for c in qmp.commands if c[0] == 'send-key'])
                if 'wait' in step:
                    self.sample(s, 5, 'done')
                if 'wait_event' in step:
                    qmp.events.append({'event': 'SHUTDOWN', 'data': {'reason': 'guest-shutdown'}})
                s.tick(5.1, qmp)
                self.assertTrue(s.done, s.pending())
                self.assertIsNone(s.failed)

    # fx-accsleep: scripted settle and action sleeps are not charged to the
    # step timeout (fx-cxaccrun had charged them: acc-t23 on 161aa55a failed
    # ten DOS cases with "timeout after 60 s waiting for ?").
    def fast(self, session):
        self.sample(session, 0, '[win32] start tick_ms=1000')
        self.sample(session, 2, '[storage] barrier start_ms=8000 end_ms=9000')
        self.assertEqual(session.parser.guest_time.rate, 4)

    def run_clock(self, session, qmp, start, until, rate=None, last=None, lines=(), step=.25):
        """Tick on a virtual host clock; a guest at `rate` (guest s per host s)
        emits tick_ms every host second until `last`; lines are (host, text)."""
        pending = sorted(lines); now = start; guest = None
        while now <= until and not session.done and not session.failed:
            if rate is not None and (last is None or now <= last) and abs(now - round(now)) < 1e-9:
                guest = session.parser.guest_time.estimate(now) if guest is None else guest + rate
                self.sample(session, now, '[win32] activity tick_ms=%d' % round(guest * 1000))
            while pending and pending[0][0] <= now:
                self.sample(session, now, pending.pop(0)[1])
            session.parser.clock = lambda: now
            session.tick(now, qmp)
            now = round(now + step, 6)
        return now

    def test_action_only_step_sleeps_beyond_timeout_pass(self):
        for name, calibrate, rate in (('fast', self.fast, 4), ('slow', self.slow, .5)):
            for step in ({'actions': [{'sleep': 30}]}, {'settle': 30},
                         {'settle': 5, 'actions': [{'sleep': 20}, {'keys': 'ret'}, {'sleep': 20}]}):
                with self.subTest(guest=name, step=step):
                    s, qmp = self.session(case(steps=[{'name': 'action', 'timeout': 2, **step}]))
                    calibrate(s)
                    end = self.run_clock(s, qmp, 2, 120, rate=rate)
                    self.assertTrue(s.done, s.pending())
                    self.assertIsNone(s.failed)
                    self.assertEqual(s.state[0]['status'], 'pass')
                    scripted = step.get('settle', 0) + sum(a.get('sleep', 0) for a in step.get('actions', []))
                    self.assertGreaterEqual(end - 2, scripted)   # the whole script ran, in host time
                    self.assertNotIn('send-key', [c[0] for c in qmp.commands])
                    self.assertNotIn('timeout_dumps', s.state[0])

    def hexen_steps(self):
        hexen = next(c for c in json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases']
                     if c['id'] == 'acc-dos-hexen')
        names = [st.get('name') for st in hexen['steps']]
        steps = hexen['steps'][names.index('start-game'):names.index('enter-game') + 1]
        self.assertEqual([st['name'] for st in steps], ['start-game', 'graphics', 'fullscreen', 'enter-game'])
        shapes = {st['name']: st for st in steps}
        # The shapes this test exists for: action-only, default 60 s timeout,
        # scripted time well beyond it.
        self.assertEqual(shapes['start-game']['actions'][0], {'sleep': 120})
        self.assertEqual(shapes['enter-game']['settle'], 5)
        self.assertEqual([a['sleep'] for a in shapes['enter-game']['actions'] if 'sleep' in a], [45, 4, 4, 4, 12])
        for name in ('start-game', 'enter-game'):
            self.assertNotIn('timeout', shapes[name]); self.assertNotIn('wait', shapes[name])
        return copy.deepcopy(steps)

    def test_acc_dos_hexen_start_and_enter_game_shapes_pass(self):
        for name, calibrate, rate in (('fast', self.fast, 4), ('slow', self.slow, .5)):
            with self.subTest(guest=name):
                s, qmp = self.session(case(steps=self.hexen_steps()))
                calibrate(s)
                # The game asks for its graphics mode after the Enter of
                # start-game (host ~123 s), then enters full screen.
                lines = [(124, '[dosvm] fullscreen_request vm=1 generation=11248 mode=19'),
                         (125, '[dosvm] fullscreen=1 vm=1 generation=11248 mode=19')]
                end = self.run_clock(s, qmp, 2, 400, rate=rate, lines=lines)
                self.assertTrue(s.done, s.pending())
                self.assertIsNone(s.failed)
                self.assertEqual([r['status'] for r in s.state], ['pass'] * 4)
                self.assertEqual(qmp.pressed(), ['ret', 'esc', 'ret', 'ret', 'ret'])
                self.assertEqual((s.vars['game_vm'], s.vars['game_gen']), ('1', '11248'))
                self.assertNotIn('send-key', [c[0] for c in qmp.commands])
                self.assertGreaterEqual(s.state[0]['finished'] - s.state[0]['started'], 123)
                self.assertGreaterEqual(s.state[3]['finished'] - s.state[3]['started'], 5 + 45 + 4 + 4 + 4 + 12)
                self.assertLess(end, 400)

    def test_stalled_guest_fails_at_the_next_wait_with_dump(self):
        s, qmp = self.session(case(steps=[{'name': 'action', 'timeout': 2, 'actions': [{'sleep': 30}]},
                                         {'name': 'after', 'timeout': 2, 'wait': '^never$'}]))
        self.slow(s)
        # The guest stops emitting timestamps at host 3, during the sleep.
        self.run_clock(s, qmp, 2, 32.75, rate=.5, last=3)
        self.assertEqual(s.state[0]['status'], 'pass')
        self.assertIsNone(s.failed)
        started = s.state[1]['started']
        self.assertGreaterEqual(started, 30)
        # Stalled: the last measured rate (0.5) converts the 2 guest-second
        # budget armed at the wait's start into 4 host seconds.
        self.run_clock(s, qmp, 33, started + 3.9)
        self.assertIsNone(s.failed)
        self.assertNotIn('send-key', [c[0] for c in qmp.commands])
        self.run_clock(s, qmp, started + 4, started + 6)
        self.assertIn('step after: timeout after 2 s waiting for ^never$', s.failed)
        self.assertEqual(s.state[1]['failure_kind'], 'timeout')
        dump = s.state[1]['timeout_dumps'][0]
        self.assertEqual(dump['status'], 'complete')
        self.assertGreaterEqual(dump['requested'], started + 4)
        self.assertIn('[hungtask] task name=desktop state=R', dump['lines'])
        self.assertEqual([c[0] for c in qmp.commands], ['send-key', 'screendump'])

    def test_screen_barrier_and_screen_settle_use_guest_budget(self):
        s, qmp = self.session(case(steps=[{'name': 'visual', 'timeout': 60,
            'actions': [{'wait_screen': {'region': [0, 0, 1, 1], 'sha256': 'f'*64, 'timeout': 2}}]}]))
        self.slow(s)
        s.tick(2, qmp); s.tick(4.1, qmp)
        self.assertIsNone(s.failed)
        s.tick(6.1, qmp)
        self.assertIn('wait_screen timed out', s.failed)
        self.assertEqual(s.state[0]['timeout_dumps'][0]['status'], 'complete')
        s, qmp = self.session(case(steps=[{'name': 'settle', 'screen_settle': {'changed': True, 'timeout': 2}}]))
        self.slow(s)
        s._pace_hash = lambda *args, **kwargs: None
        s.tick(2, qmp); s.tick(4.1, qmp)
        self.assertFalse(s.done)
        s.tick(6.1, qmp)
        self.assertTrue(s.done)
        self.assertEqual(s.state[0]['screen_settle'], 'timeout')

    def test_wizard_page_timeout_uses_guest_time(self):
        helpers = SessionTests()
        wizard = helpers.quake3_wizard()
        next(page for page in wizard['pages'] if page['name'] == 'welcome')['timeout'] = 30
        s, qmp = self.session(helpers.page_case(wizard))
        self.slow(s)
        self.sample(s, 2, '[win32] start pid=12 exe=C:\\Q3ADemo.exe')
        for line in helpers.page(4, 'Welcome'):
            self.sample(s, 2, line)
        s.tick(2, qmp)
        s.tick(33, qmp)  # Welcome has a 30 guest-second page limit.
        self.assertIsNone(s.failed)
        s.tick(63, qmp)
        self.assertIn('wizard stopped on page welcome', s.failed)
        self.assertEqual(s.state[1]['timeout_dumps'][0]['status'], 'complete')

    def test_dump_waits_for_fresh_matching_end_before_screenshot(self):
        s, qmp = self.session(case(steps=[{'name': 'hung', 'timeout': 1, 'wait': '^never$'}]))
        qmp.timeout_dump_lines = []
        self.sample(s, 0, '[hungtask] dump-end seq=5 lines=2 truncated=0')
        s.tick(0, qmp); s.tick(1, qmp)
        self.assertEqual(qmp.commands, [('send-key', {'keys': [{'type': 'qcode', 'data': k}
                         for k in ('alt', 'print', 't')], 'hold-time': 100})])
        self.sample(s, 2, '[hungtask] dump reason=auto seq=6 tasks=1')
        self.sample(s, 2, '[hungtask] dump-end seq=6 lines=2 truncated=0')
        s.tick(2, qmp)
        self.assertIsNone(s.failed)
        self.sample(s, 3, '[hungtask] dump reason=sysrq-t seq=7 tasks=1')
        self.sample(s, 3, '[hungtask] task name=registry state=D')
        self.sample(s, 3, '[hungtask] dump-end seq=8 lines=3 truncated=0')
        s.tick(3, qmp)
        self.assertIsNone(s.failed)
        self.sample(s, 4, '[hungtask] dump-end seq=7 lines=3 truncated=0')
        s.tick(4, qmp)
        self.assertIn('timeout after 1 s', s.failed)
        self.assertEqual(qmp.commands[-1][0], 'screendump')
        dump = s.state[0]['timeout_dumps'][0]
        self.assertEqual((dump['status'], dump['finished']), ('complete', 4))
        self.assertIn('[hungtask] task name=registry state=D', dump['lines'])
        self.assertFalse(any('seq=5 ' in line for line in dump['lines']))

    def test_missing_dump_is_bounded_in_host_time_and_preserves_optional_policy(self):
        s, qmp = self.session(case(steps=[{'name': 'hung', 'timeout': 1, 'wait': '^never$', 'required': False},
                                         {'name': 'after'}]))
        self.slow(s); qmp.timeout_dump_lines = []
        s.tick(2, qmp); s.tick(4.1, qmp)
        s.tick(14, qmp)
        self.assertFalse(s.done)
        self.assertFalse([c for c in qmp.commands if c[0] == 'screendump'])
        s.tick(14.1, qmp); s.tick(14.2, qmp)
        self.assertTrue(s.done)
        self.assertIsNone(s.failed)
        self.assertEqual(s.state[0]['timeout_dumps'][0]['status'], 'timeout')
        self.assertEqual([c[0] for c in qmp.commands], ['send-key', 'screendump'])

    def test_fallback_waits_for_dump_and_final_timeout_requests_another(self):
        s, qmp = self.session(case(steps=[{'name': 'fallback', 'wait': '^never$', 'timeout': 1,
                     'fallback': {'timeout': 1, 'actions': [{'keys': 'ret'}]}}]))
        qmp.timeout_dump_lines = []
        s.tick(0, qmp); s.tick(1, qmp); s.tick(10.9, qmp)
        self.assertEqual(qmp.pressed(), [])
        s.tick(11, qmp); s.tick(11.1, qmp)
        self.assertEqual(qmp.pressed(), ['ret'])
        s.tick(12.1, qmp); s.tick(22.1, qmp)
        self.assertIsNotNone(s.failed)
        self.assertEqual(len(s.state[0]['timeout_dumps']), 2)
        self.assertEqual([c[0] for c in qmp.commands].count('send-key'), 2)

    def test_stimuli_after_a_dump_wait_for_its_queued_key_releases(self):
        """fx-hlfinish (acc-hl 79aafa7d, step engine-exit): QEMU queues the
        send-key presses and releases of the dump request behind hold-time
        delays on its virtual clock (ui/input.c qmp_send_key, kbd_timer on
        QEMU_CLOCK_VIRTUAL), which follows the guest under -icount; every
        other key goes through input-send-event, which bypasses that queue.
        The fallback Enter, sent 0.72 s after the request on a guest at 0.65,
        arrived with Alt held (Alt+Enter, which the desktop takes as its
        full-screen shortcut) and the finish page never saw it. A stimulus now waits for
        2 x 3 keys x 100 ms of guest time after the request (plus a margin)."""
        queued = 2 * 3 * 0.1
        for name, calibrate, rate in (('slow', self.slow, .5), ('fast', self.fast, 4)):
            with self.subTest(guest=name):
                s, qmp = self.session(case(steps=[{'name': 'finish', 'wait': '^never$', 'timeout': 1,
                    'fallback': {'timeout': 60, 'actions': [{'keys': 'ret'}]}}]))
                calibrate(s)
                now = 2.0; requested = pressed = None
                while now < 30 and pressed is None:
                    s.parser.clock = lambda: now
                    s.tick(now, qmp)
                    if requested is None and s.state[0].get('timeout_dumps'):
                        requested = now
                    if qmp.pressed():
                        pressed = now
                    now = round(now + .05, 6)
                self.assertIsNotNone(requested)
                self.assertEqual(qmp.pressed(), ['ret'])
                self.assertEqual([c[0] for c in qmp.commands].count('send-key'), 1)
                dump = s.state[0]['timeout_dumps'][0]
                self.assertEqual((dump['status'], dump['finished']), ('complete', s._rel(requested)))
                self.assertGreaterEqual(pressed - requested, queued / rate - 1e-6)
                self.assertLessEqual(pressed - requested, (queued + .4) / rate + .35)
                self.assertGreaterEqual(dump['input_resumed'], s._rel(requested) + queued / rate - 1e-3)
                self.assertIsNone(s.failed)

    def test_qmp_error_retains_timeout_and_private_screenshot_hold(self):
        s, qmp = self.session(case(steps=[{'name': 'hung', 'timeout': 1, 'wait': '^never$'}]))
        qmp.withhold_screendump = acceptance.PRIVATE_SCREEN
        command = qmp.command
        def refuse(name, arguments=None):
            if name == 'send-key':
                raise RuntimeError('input device absent')
            return command(name, arguments)
        qmp.command = refuse
        s.tick(0, qmp); s.tick(1, qmp)
        self.assertIsNotNone(s.failed)
        self.assertEqual(s.state[0]['failure_kind'], 'timeout')
        self.assertEqual(s.state[0]['timeout_dumps'][0]['status'], 'qmp-error')
        self.assertIn('input device absent', s.state[0]['timeout_dumps'][0]['error'])
        self.assertEqual(qmp.shots, 0)

    def test_case_timeout_cannot_become_optional_or_known_failure(self):
        s, qmp = self.session(case(steps=[{'name': 'hung', 'wait': '^never$', 'required': False,
                           'known_failure': {'directive': 'fixture', 'on': 'timeout'}}, {'name': 'after'}]))
        s.tick(0, qmp)
        s.case_timeout(60, qmp)
        self.assertIsNotNone(s.failed)
        self.assertEqual([r['status'] for r in s.state], ['fail', 'not_run'])


class KeysAndValidationTests(Base):
    def test_chords_and_us_layout_text(self):
        self.assertEqual(acceptance.chord('Ctrl+Esc'), ['ctrl', 'esc'])
        self.assertEqual(acceptance.chord('meta_l+r'), ['meta_l', 'r'])
        self.assertEqual(acceptance.chord('alt+ret'), ['alt', 'ret'])
        typed = acceptance.text_chords('"C:\\Q 3"')
        self.assertEqual(typed, [['shift', 'apostrophe'], ['shift', 'c'], ['shift', 'semicolon'], ['backslash'],
                                 ['shift', 'q'], ['spc'], ['3'], ['shift', 'apostrophe']])
        for bad in ('ctrl+ctrl', 'hyper', '', 'a+b+c+d+e'):
            with self.assertRaises(ValueError):
                acceptance.chord(bad)
        with self.assertRaises(ValueError):
            acceptance.text_chords('caff\u00e8')

    def test_templates_expand_to_the_loader_key_and_records(self):
        normal = acceptance.expand_steps([{'template': 'boot', 'prefix': 'b1', 'check': 'boot'}])
        self.assertEqual([s['name'] for s in normal], ['b1-loader', 'b1-kernel', 'b1-desktop', 'b1-display'])
        self.assertEqual(normal[0]['actions'], [{'keys': 'n'}])
        self.assertTrue(all(s['check'] == 'boot' for s in normal))
        self.assertIn('safe=0$', normal[3]['wait'])
        # sec-user-06: PID 1's desktop or the one LOGON's SESSION_LAUNCH published.
        for line in ('[supervisor] desktop pid=3 pgid=3', '[security] session 1 desktop pid=8 pgid=8 uid=1000 gid=545 groups=544,545'):
            self.assertRegex(line, normal[2]['wait'])
        safe = acceptance.expand_steps([{'template': 'boot-safe', 'prefix': 's1'}])
        self.assertEqual(safe[0]['actions'], [{'keys': 'f5'}])
        self.assertEqual(safe[1]['wait'][0], r'^L:STARTUP=3$')
        # Safe mode never logs on automatically: the blank CiukiUser logs on at Welcome.
        self.assertEqual([s['name'] for s in safe], ['s1-loader', 's1-kernel', 's1-welcome', 's1-typed', 's1-auth', 's1-desktop', 's1-display'])
        self.assertIn('safe=1$', safe[-1]['wait'][0])
        for bad in ({'template': 'boot', 'prefix': 'B1'}, {'template': 'nope', 'prefix': 'b1'},
                    {'template': 'boot', 'prefix': 'b1', 'name': 'x'}, {'template': 'boot', 'prefix': 'b1', 'timeout': 10}):
            with self.subTest(step=bad), self.assertRaises(res.Refusal):
                acceptance.expand_steps([bad])

    def test_validation_refuses_malformed_cases(self):
        good = case(steps=[{'name': 'a', 'wait': '^x(?P<v>\\d+)$'}, {'name': 'b', 'wait': '^y <<v>>$'}])
        acceptance.validate_case(good)
        bad = [
            case(steps=[{'name': 'a', 'wait': 'x'}]),                                    # not anchored
            case(steps=[{'name': 'a', 'wait': '^y <<v>>$'}]),                            # placeholder never captured
            case(steps=[{'name': 'a', 'wait_event': 'RESET'}]),                          # reset not armed
            case(steps=[{'name': 'a', 'wait_event': 'SHUTDOWN'}]),                       # shutdown not armed
            case(steps=[{'name': 'a', 'actions': [{'media': {'insert': 'x'}}]}]),       # undeclared medium
            case(steps=[{'name': 'a', 'wizard': {'keys': ['ret']}}]),                   # wizard without a wait
            case(steps=[{'name': 'a', 'wait': '^x', 'known_failure': {'note': 'n'}}]),  # no directive
            case(steps=[{'name': 'a', 'wait': '^x', 'known_failure': {'directive': 'd', 'on': 'never'}}]),
            case(steps=[{'name': 'a', 'requires': ['b']}, {'name': 'b'}]),              # later step
            case(steps=[{'name': 'a'}, {'name': 'a'}]),                                 # duplicate name
            case(steps=[{'name': 'a', 'bogus': 1}]),
            case(items={'1': ['nope']}, steps=[{'name': 'a'}]),
            case(gate='nope', steps=[{'name': 'a'}]),
            case(media={'std': {'generator': 'xorriso'}}, steps=[{'name': 'a'}]),     # media need an empty drive
            case(devices={'optical': 'iso'}, steps=[{'name': 'a'}]),
            case(timeout=10, steps=[{'name': 'a'}]),
            case(steps=[]),                                                             # nothing to do
            case(assertions=[{'name': 'x', 'pattern': '^x'}], steps=[{'name': 'a'}]),  # no bound
            case(assertions=[{'name': 'x', 'pattern': '^x <<nope>>', 'min': 1}], steps=[{'name': 'a'}]),
        ]
        for index, c in enumerate(bad):
            with self.subTest(index=index), self.assertRaises(res.Refusal):
                acceptance.validate_case(c)

    def test_qemu_arguments_of_acceptance_cases(self):
        profile = runner.load(ROOT / 'tests/profiles/qemu-t23.json')
        cd = case(devices={'optical': 'empty', 'network': 'i82559er'}, steps=[{'name': 'a'}])
        args, request = runner.qemu_args('qemu-system-i386', profile, cd, '12345678', self.dir / 'run.qcow2', self.dir / 'bios.bin')
        self.assertIsNone(request)
        self.assertNotIn('-fw_cfg', args)
        self.assertIn('-no-reboot', args); self.assertIn('-no-shutdown', args)
        self.assertEqual(args[args.index('-device', args.index('if=none,id=ciuki-optical,readonly=on')) + 1],
                         'ide-cd,drive=ciuki-optical,bus=ide.1,unit=0')
        self.assertIn('i82559er,netdev=ciuknet0,mac=52:54:00:12:34:56,romfile=', args)
        restart = case(resets=1, steps=[{'name': 'a', 'arm': 'reset'}, {'name': 'b', 'wait_event': 'RESET'}])
        args, _ = runner.qemu_args('qemu-system-i386', profile, restart, '12345678', self.dir / 'run.qcow2', self.dir / 'bios.bin')
        self.assertNotIn('-no-reboot', args); self.assertIn('-no-shutdown', args)
        self.assertEqual(runner.case_kind(restart), 'acceptance')


class LowResourceTests(Base):
    TEXT = ('Drive C: is running low on disk space.|To free space by deleting old or unnecessary files, '
            'click Disk Cleanup.')

    def notice(self, kind='message', title='Low disk space', text=None, icon='warning'):
        return '%s %s icon=%s title="%s" text="%s"' % (D, kind, icon, title, self.TEXT if text is None else text)

    def session(self, c, frames=None, on_key=None, acknowledge=True):
        s, qmp = super().session(c, frames, on_key)
        send = qmp.input_events
        def input_events(events):
            send(events)
            if not acknowledge or not any(e['data']['down'] and e['data']['key']['data'] == 'esc' for e in events):
                return
            pending = s.ctx.get('lowres', {}).get('pending', {})
            if pending:
                # The production shell closes a balloon before its message.
                first = min(pending.values(), key=lambda n: n['notice']['kind'] != 'notify')
                kind = first['notice']['kind']
                record = first['row']['text'].replace('] ' + kind + ' ', '] ' + kind + '-closed ', 1)
                s.parser.feed(record.encode() + b'\n')
        qmp.input_events = input_events
        return s, qmp

    def definition(self, **fields):
        return case(steps=[{'name': 'returned', 'wait': '^RETURNED$', 'timeout': 1},
                           {'name': 'cleanup', 'wait': '^CLEANUP$', 'timeout': 1},
                           {'name': 'desktop', 'settle': 3, 'dismiss_low_resources': 'cleanup',
                            'screen': {'geometry': [1024, 768], 'desktop': True}}], **fields)

    def replay(self, notices=(), frames=None, extra=(), **fields):
        s, qmp = self.session(self.definition(**fields), frames=frames or [desktop_frame()])
        drive(s, qmp, until=30, lines=[(0, 'RETURNED'), (0, 'CLEANUP'), *notices, *extra])
        return s, qmp

    def test_no_notice_means_no_input_and_same_desktop_check(self):
        s, qmp = self.replay()
        self.assertTrue(s.done)
        self.assertEqual(qmp.pressed(), [])
        self.assertEqual(s.observations, [])
        self.assertEqual(s.state[-1]['screen']['failures'], [])

    def test_message_and_balloon_cancel_with_two_escapes_and_retain_records(self):
        notices = [self.notice(), self.notice('notify')]
        s, qmp = self.replay([(1, n) for n in notices])
        self.assertTrue(s.done, s.failed)
        self.assertEqual(qmp.pressed(), ['esc', 'esc'])
        self.assertEqual([o['record'] for o in s.observations], notices)
        self.assertEqual([o['line'] for o in s.observations], [3, 4])
        self.assertTrue(all(o['action'] == 'closed' and o['closed_line'] > o['line'] for o in s.observations))
        self.assertTrue(all('-closed icon=warning' in o['closed_record'] for o in s.observations))
        self.assertGreaterEqual(s.observations[0]['action_t'] - s.observations[1]['action_t'], 0.5)
        self.assertGreaterEqual(s.state[-1]['finished'] - max(o['action_t'] for o in s.observations), 3)
        result = {'outcome': 'pass'}
        s.finish(result)
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual(result['acceptance']['observations'], s.observations)

    def test_low_disk_dialog_or_balloon_can_appear_alone(self):
        for kind in ('message', 'notify'):
            with self.subTest(kind=kind):
                s, qmp = self.replay([(1, self.notice(kind))])
                self.assertTrue(s.done, s.failed)
                self.assertEqual(qmp.pressed(), ['esc'])

    def test_resource_exhaustion_fails_even_with_a_clean_desktop(self):
        memory = 'There is not enough memory available. Save your work and close programs you are not using.'
        for kind in ('message', 'notify'):
            for title, text in (('Out of disk space', self.TEXT.replace('is running low on', 'has no free')),
                                ('Out of memory', memory), ('Out of memory', memory + '|game: 400 KiB resident')):
                for when in (-1, 1):
                    with self.subTest(kind=kind, title=title, when=when, text=text):
                        s, qmp = self.replay([(when, self.notice(kind, title, text))])
                        self.assertIn('resource exhaustion', s.failed)
                        self.assertEqual(qmp.pressed(), [])
                        result = {'outcome': 'pass'}
                        s.finish(result)
                        self.assertEqual(result['outcome'], 'fail')

    def test_popup_frame_is_removed_by_input_before_the_screen_check(self):
        s, qmp = self.session(self.definition(), frames=[desktop_frame(background=0xe8e8e8)])
        send = qmp.input_events
        def input_events(events):
            send(events)
            if len(qmp.pressed()) == 2:
                qmp.frames = [desktop_frame()]
        qmp.input_events = input_events
        drive(s, qmp, lines=[(0, 'RETURNED'), (0, 'CLEANUP'), (1, self.notice()), (1, self.notice('notify'))])
        self.assertTrue(s.done, s.failed)
        self.assertEqual(qmp.pressed(), ['esc', 'esc'])
        self.assertEqual(qmp.shots, 1)
        self.assertEqual(s.state[-1]['screen']['failures'], [])

    def test_warning_opened_during_gameplay_is_retained_until_cleanup(self):
        s, qmp = self.session(self.definition(), frames=[desktop_frame(background=0xe8e8e8)])
        send = qmp.input_events
        def input_events(events):
            self.assertEqual(s.state[1]['status'], 'pass')
            send(events)
            if len(qmp.pressed()) == 2:
                qmp.frames = [desktop_frame()]
        qmp.input_events = input_events
        drive(s, qmp, lines=[(0, self.notice()), (0, self.notice('notify')),
                            (1, 'RETURNED'), (2, 'CLEANUP')])
        self.assertTrue(s.done, s.failed)
        self.assertEqual(qmp.pressed(), ['esc', 'esc'])
        self.assertEqual([o['line'] for o in s.observations], [1, 2])
        self.assertEqual(s.state[-1]['screen']['failures'], [])

    def test_passing_screenshot_retains_open_warning_until_serial_closure(self):
        c = self.definition()
        c['steps'].insert(0, {'name': 'previous-desktop', 'screen': {'desktop': True}})
        # Default Ciuki Blue dialog face passes the desktop colour heuristic.
        s, qmp = self.session(c, frames=[desktop_frame(background=0xdce4ec)])
        drive(s, qmp, lines=[(0, self.notice()), (0, self.notice('notify')),
                            (1, 'RETURNED'), (1, 'CLEANUP')])
        self.assertTrue(s.done, s.failed)
        self.assertEqual(s.state[0]['screen']['failures'], [])
        self.assertEqual(qmp.pressed(), ['esc', 'esc'])
        self.assertEqual([o['line'] for o in s.observations], [1, 2])
        self.assertTrue(all(o['action'] == 'closed' for o in s.observations))

    def test_passing_screenshot_cannot_acknowledge_an_ignored_escape(self):
        c = self.definition()
        c['steps'][-1]['timeout'] = 10
        c['steps'].insert(0, {'name': 'previous-desktop', 'screen': {'desktop': True}})
        s, qmp = self.session(c, frames=[desktop_frame(background=0xdce4ec)], acknowledge=False)
        drive(s, qmp, until=40, lines=[(0, self.notice()), (1, 'RETURNED'), (1, 'CLEANUP')])
        self.assertEqual(s.state[0]['screen']['failures'], [])
        self.assertIn('awaiting serial closure', s.failed)
        self.assertEqual(qmp.pressed(), ['esc'])
        self.assertEqual(s.observations[0]['action'], 'esc-requested')
        self.assertNotIn('screen', s.state[-1])

    def test_error_before_passing_screenshot_remains_a_blocking_failure(self):
        for closed in (False, True):
            with self.subTest(closed=closed):
                c = self.definition()
                c['steps'].insert(0, {'name': 'previous-desktop', 'screen': {'desktop': True}})
                s, qmp = self.session(c, frames=[desktop_frame(background=0xdce4ec)])
                lines = [(0, self.notice(title='Disk write failed', icon='error'))]
                if closed:
                    lines.append((0, self.notice('message-closed', title='Disk write failed', icon='error')))
                drive(s, qmp, lines=[*lines, (1, 'RETURNED'), (1, 'CLEANUP')])
                self.assertEqual(s.state[0]['screen']['failures'], [])
                self.assertIn('unexpected shell notice at line 1', s.failed)
                self.assertEqual(qmp.pressed(), [])

    def test_only_matching_serial_closure_retires_a_warning(self):
        for close in (self.notice('notify-closed'), self.notice('message-closed').replace('[user 7]', '[user 8]'),
                      self.notice('message-closed', text=self.TEXT.replace('C:', 'D:'))):
            with self.subTest(close=close):
                c = self.definition(); c['steps'][-1]['timeout'] = 10
                s, qmp = self.session(c, frames=[desktop_frame()], acknowledge=False)
                drive(s, qmp, until=40, lines=[(0, self.notice()), (0, close), (0, 'RETURNED'), (0, 'CLEANUP')])
                self.assertIn('awaiting serial closure', s.failed)
                self.assertEqual(qmp.pressed(), ['esc'])

    def test_already_closed_or_expired_notices_do_not_send_escape(self):
        s, qmp = self.replay([(1, self.notice()), (1, self.notice('notify'))],
                             extra=[(2, self.notice('notify-closed')), (2, self.notice('message-closed'))])
        self.assertTrue(s.done, s.failed)
        self.assertEqual(qmp.pressed(), [])
        self.assertEqual(s.observations, [])

    def test_stale_or_ambiguous_close_cannot_clear_a_new_warning(self):
        histories = ((self.notice('message-closed'), self.notice()),
                     (self.notice(), self.notice(), self.notice('message-closed')))
        for history in histories:
            with self.subTest(history=history):
                c = self.definition(); c['steps'][-1]['timeout'] = 10
                s, qmp = self.session(c, frames=[desktop_frame()], acknowledge=False)
                drive(s, qmp, lines=[*((0, n) for n in history), (0, 'RETURNED'), (0, 'CLEANUP')])
                self.assertIn('awaiting serial closure', s.failed)
                self.assertEqual(qmp.pressed(), ['esc'])

    def test_previous_dismissal_is_not_replayed_for_the_next_game(self):
        c = self.definition()
        for step in self.definition()['steps']:
            step = {**step, 'name': 'next-' + step['name']}
            if 'wait' in step:
                step['wait'] = step['wait'].replace('^', '^NEXT-')
            if 'dismiss_low_resources' in step:
                step['dismiss_low_resources'] = 'next-cleanup'
            c['steps'].append(step)
        s, qmp = self.session(c, frames=[desktop_frame()])
        drive(s, qmp, lines=[(0, self.notice()), (0, self.notice('notify')),
                            (0, 'RETURNED'), (0, 'CLEANUP'), (5, 'NEXT-RETURNED'), (5, 'NEXT-CLEANUP')])
        self.assertTrue(s.done, s.failed)
        self.assertEqual(qmp.pressed(), ['esc', 'esc'])
        self.assertEqual([o['step'] for o in s.observations], ['desktop', 'desktop'])

    def test_clear_screen_does_not_clear_exhaustion_and_reboot_does(self):
        for reboot in (False, True):
            with self.subTest(reboot=reboot):
                c = self.definition()
                c['steps'].insert(0, {'name': 'previous-desktop', 'screen': {'desktop': True}})
                s, qmp = self.session(c, frames=[desktop_frame()])
                lines = [(0, self.notice(title='Out of memory', text='No memory available.'))]
                if reboot:
                    lines.append((0.5, 'L:CPU signature=00000680'))
                drive(s, qmp, lines=[*lines, (1, 'RETURNED'), (1, 'CLEANUP')])
                self.assertEqual(qmp.pressed(), [])
                if reboot:
                    self.assertTrue(s.done, s.failed)
                else:
                    self.assertIn('resource exhaustion', s.failed)

    def test_failed_desktop_records_failure_and_runs_later_games(self):
        for fault in ('screen', 'exhaustion'):
            with self.subTest(fault=fault):
                c = self.definition()
                c['steps'][-1]['on_fail'] = 'continue'
                for game in ('wolf3d', 'war2', 'duke3d', 'quake'):
                    c['steps'].append({'name': game + '-launch', 'actions': [{'keys': 'n'}]})
                frame = desktop_frame(background=0xe8e8e8) if fault == 'screen' else desktop_frame()
                s, qmp = self.session(c, frames=[frame])
                lines = [(0, 'RETURNED'), (0, 'CLEANUP')]
                if fault == 'exhaustion':
                    lines.append((1, self.notice(title='Out of memory')))
                drive(s, qmp, lines=lines)
                self.assertTrue(s.done, s.failed)
                self.assertEqual(s.state[2]['status'], 'fail')
                self.assertTrue(all(step['status'] == 'pass' for step in s.state[3:]))
                self.assertEqual(qmp.pressed(), ['n'] * 4)
                result = {'outcome': 'pass'}
                s.finish(result)
                self.assertEqual(result['outcome'], 'fail')

    def test_records_between_return_and_cleanup_and_late_balloon_are_seen(self):
        s, qmp = self.session(self.definition(), frames=[desktop_frame()])
        drive(s, qmp, until=30, lines=[(0, 'RETURNED'), (0, self.notice()), (0.5, 'CLEANUP'),
                                      (4, self.notice('notify'))])
        self.assertTrue(s.done, s.failed)
        self.assertEqual(qmp.pressed(), ['esc', 'esc'])
        self.assertEqual(len(s.observations), 2)

    def test_unrelated_or_malformed_notice_is_not_dismissed(self):
        for bad in (self.notice(title='Disk write failed', icon='error'),
                    self.notice(title='Low disk space', icon='error'),
                    self.notice(text='A disk write failed.'),
                    self.notice(title='Save changes?', icon='question'),
                    self.notice('notify', title='Device failed', icon='warning'),
                    self.notice()[:-1]):
            with self.subTest(bad=bad):
                s, qmp = self.replay([(1, self.notice()), (1, bad)])
                self.assertTrue(s.failed)
                self.assertEqual(qmp.pressed(), [])
                self.assertEqual(s.state[-1]['status'], 'fail')

    def test_unrelated_dialog_arriving_between_escapes_blocks_next_press(self):
        s, qmp = self.session(self.definition(), frames=[desktop_frame()],
                              on_key={'esc': [self.notice(title='Write failed', icon='error')]})
        drive(s, qmp, lines=[(0, 'RETURNED'), (0, 'CLEANUP'), (1, self.notice()), (1, self.notice('notify'))])
        self.assertTrue(s.failed)
        self.assertEqual(qmp.pressed(), ['esc'])

    def test_warning_does_not_excuse_missing_cleanup_or_failed_game_assertion(self):
        s, qmp = self.session(self.definition(), frames=[desktop_frame()])
        drive(s, qmp, lines=[(0, 'RETURNED'), (0, self.notice())])
        self.assertTrue(s.failed)
        self.assertEqual(qmp.pressed(), [])
        self.assertEqual(s.state[-1]['status'], 'not_run')
        s, _ = self.replay([(1, self.notice())], extra=[(1, 'GAME_FAILED')],
                           assertions=[{'name': 'game-health', 'pattern': '^GAME_FAILED$', 'max': 0}])
        result = {'outcome': 'pass'}
        s.finish(result)
        self.assertEqual(result['outcome'], 'fail')
        self.assertEqual(len(result['acceptance']['observations']), 1)

    def test_failed_cleanup_with_continue_never_allows_dismissal(self):
        c = self.definition()
        c['steps'][1]['on_fail'] = 'continue'
        s, qmp = self.session(c, frames=[desktop_frame()])
        drive(s, qmp, lines=[(0, self.notice()), (0, 'RETURNED')])
        self.assertEqual(s.state[1]['status'], 'fail')
        self.assertIn('successful cleanup', s.failed)
        self.assertEqual(qmp.pressed(), [])

    def test_previous_boot_cleanup_never_authorizes_input(self):
        c = self.definition()
        c['steps'][1]['settle'] = 1
        s, qmp = self.session(c, frames=[desktop_frame()])
        drive(s, qmp, lines=[(0, 'RETURNED'), (0, 'CLEANUP'),
                            (0.5, 'L:CPU signature=00000680'), (0.5, self.notice())])
        self.assertEqual(s.state[1]['status'], 'pass')
        self.assertIn('successful cleanup', s.failed)
        self.assertEqual(qmp.pressed(), [])

    def test_warning_does_not_excuse_an_obstructed_or_wrong_sized_desktop(self):
        for frame in (desktop_frame(background=0xe8e8e8), desktop_frame(width=800, height=600)):
            with self.subTest(size=len(frame)):
                s, qmp = self.replay([(1, self.notice())], frames=[frame])
                self.assertEqual(qmp.pressed(), ['esc'])
                self.assertIn('screen check failed', s.failed)
                self.assertEqual(s.state[-1]['status'], 'fail')

    def test_repeated_warnings_are_bounded(self):
        s, qmp = self.replay([(1, self.notice())] * (acceptance.MAX_RESOURCE_RECORDS + 1))
        self.assertIn('dismissal bound', s.failed)
        self.assertEqual(qmp.pressed(), [])

    def test_dismissal_deadline_and_existing_failure_remain_effective(self):
        c = self.definition(); c['steps'][-1]['timeout'] = 4
        s, qmp = self.session(c, frames=[desktop_frame()])
        drive(s, qmp, lines=[(0, 'RETURNED'), (0, 'CLEANUP'), (1, self.notice())])
        self.assertIn('dismissal timeout', s.failed)
        s, _ = self.replay([(1, self.notice())], extra=[(1, 'GAME_FAILED')], forbid=['^GAME_FAILED$'])
        self.assertEqual(s.parser.failure['text'], 'GAME_FAILED')
        result = {'outcome': 'fail', 'reason': 'forbidden game failure'}
        s.finish(result)
        self.assertEqual((result['outcome'], result['reason']), ('fail', 'forbidden game failure'))
        self.assertEqual(len(result['acceptance']['observations']), 1)

    def test_dismissal_requires_earlier_wait_and_desktop_oracle(self):
        for anchor in (None, False, {}, 'absent', 'desktop'):
            c = self.definition(); c['steps'][-1]['dismiss_low_resources'] = anchor
            with self.subTest(anchor=anchor), self.assertRaises(res.Refusal):
                acceptance.validate_case(c)
        for screen in (None, {'desktop': False}):
            c = self.definition(); c['steps'][-1]['screen'] = screen
            with self.subTest(screen=screen), self.assertRaises(res.Refusal):
                acceptance.validate_case(c)


class War2VesaReentryTests(Base):
    """fx-accdos round 2 (lead decision 2026-11-24): acc-dos-games expects
    War2's VESA re-entry to full screen after the Alt+Enter return (Windows
    95/98, KB Q135176), then an Alt+Enter back to the window. The records
    replay the order of acc-t23 run ac708a36 (serial lines 2122-2308)."""
    VM, GEN = 1, 11248

    def war2_steps(self, drop=()):
        games = next(c for c in json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases']
                     if c['id'] == 'acc-dos-games')
        names = [s.get('name') for s in games['steps']]
        steps = games['steps'][names.index('war2-vm'):names.index('war2-close') + 1]
        return [s for s in steps if s['name'] not in drop]

    def rec(self, text):
        return text.format(vm=self.VM, gen=self.GEN)

    def fs_return(self):
        return self.rec('[dosvm] fullscreen=0 vm={vm} generation={gen} result=0 suspended=0 revoke_result=0 '
                        'restore_result=0 cause=hotkey')

    def perf(self, n):
        return [self.rec('[dosvm] perf vm={vm} gen={gen} exits=38065 gp=37761 pf=37 db=1 timer=256 other=10 pm=5389 '
                         'busy_pm=594 idle_2f=0 idle_28=29 idle_16=10 idle_hlt=0')] * n

    def replay(self, auto_return, drop=(), later=()):
        """auto_return: the records after the first Alt+Enter (ret#1)."""
        enter = lambda mode: [self.rec('[dosvm] fullscreen_request vm={vm} generation={gen} mode=%d' % mode),
                              self.rec('[dosvm] fullscreen=1 vm={vm} generation={gen} mode=%d' % mode)]
        usage = lambda u: self.rec('[console] dosbox: screen usage vm={vm} generation={gen} usage=%s source=alt-enter saved=1' % u)
        on_key = {
            'ret#1': auto_return,
            # war2-vesa-return: back to the window; the windowed SVGA layout and its samples follow.
            'ret#2': [self.fs_return(), self.rec('[dosvm-window] video vm={vm} gen={gen} vbe=101 width=640 height=480 text=0'),
                      *self.perf(3)],
            # war2-graphics' Alt+Enter: full screen by the hotkey; war2-fs-enter's Alt+Enter: back.
            'ret#3': [*enter(257), usage('graphics')],
            'ret#4': [self.fs_return(), usage('window'), *self.perf(2)],
        }
        s, qmp = self.session(case(timeout=7200, steps=self.war2_steps(drop)), on_key=on_key)
        lines = [(0, '[launch-stage] name=dosbox pid=13 stage=vm-create window=Warcraft II'),
                 *[(1, l) for l in enter(3)],
                 (1, self.rec('[console] dosbox: fullscreen auto vm={vm} generation={gen} usage=full graphics=0 result=entered')),
                 *later]
        drive(s, qmp, until=2000, step=0.5, lines=lines)
        return {r['name']: r for r in s.state}, qmp

    def immediate(self):
        # ac708a36: the hotkey lands during War2's VESA setup (mode 101h set in full
        # screen); War2's next VESA call from the window re-enters at once, before
        # the DOS Box's usage record that ends war2-fs-auto-return.
        return [self.rec('[dosvm] fullscreen_mode vm={vm} generation={gen} mode=257 result=0'), self.fs_return(),
                self.rec('[dosvm] fullscreen_request vm={vm} generation={gen} mode=257'),
                self.rec('[dosvm] fullscreen=1 vm={vm} generation={gen} mode=257'),
                self.rec('[console] dosbox: screen usage vm={vm} generation={gen} usage=window source=alt-enter saved=1')]

    def test_case_declares_the_reentry_between_the_return_and_the_windowed_steps(self):
        names = [s['name'] for s in self.war2_steps()]
        self.assertEqual(names[names.index('war2-fs-auto-return'):names.index('war2-graphics') + 1],
                         ['war2-fs-auto-return', 'war2-vesa-reentry', 'war2-vesa-return', 'war2-fs-auto-fallback', 'war2-graphics'])
        step = {s['name']: s for s in self.war2_steps()}
        self.assertEqual(step['war2-vesa-reentry']['requires'], ['war2-fs-auto-return'])
        self.assertEqual(step['war2-vesa-reentry']['since'], 'boot')
        self.assertEqual(step['war2-vesa-reentry']['actions'][-1], {'keys': 'alt+ret'})
        self.assertEqual(step['war2-vesa-return']['requires'], ['war2-vesa-reentry'])
        self.assertIn('Q135176', step['war2-vesa-reentry']['note'])

    def test_reentry_before_the_usage_record_then_alt_enter_back_reaches_close(self):
        state, qmp = self.replay(self.immediate())
        for name in ('war2-vm', 'war2-fs-auto', 'war2-fs-auto-entered', 'war2-fs-auto-return', 'war2-vesa-reentry',
                     'war2-vesa-return', 'war2-graphics', 'war2-fs-request', 'war2-fs-enter', 'war2-fs-return', 'war2-window',
                     'war2-close'):
            self.assertEqual(state[name]['status'], 'pass', (name, state[name]))
        self.assertEqual(state['war2-fs-auto-fallback']['status'], 'skipped')
        # The re-entry matched War2's own entry, which precedes the usage record.
        self.assertEqual(state['war2-vesa-reentry']['matched'][-1]['text'],
                         self.rec('[dosvm] fullscreen=1 vm={vm} generation={gen} mode=257'))
        self.assertLess(state['war2-vesa-reentry']['matched'][-1]['line'], state['war2-fs-auto-return']['matched'][-1]['line'])
        self.assertEqual(qmp.pressed(), ['alt', 'ret'] * 4 + ['alt', 'f4'])

    def test_later_reentry_from_the_mode_13h_intro_also_counts(self):
        # The return lands during War2's mode-13h intro: the VM's VBE state is
        # cleared, so its next 4F02h re-enters with the BIOS mode in the record.
        auto = [self.fs_return(),
                self.rec('[console] dosbox: screen usage vm={vm} generation={gen} usage=window source=alt-enter saved=1')]
        later = [(300, self.rec('[dosvm] fullscreen_request vm={vm} generation={gen} mode=19')),
                 (300, self.rec('[dosvm] fullscreen=1 vm={vm} generation={gen} mode=19'))]
        state, _ = self.replay(auto, later=later)
        self.assertEqual(state['war2-vesa-reentry']['status'], 'pass', state['war2-vesa-reentry'])
        self.assertEqual(state['war2-window']['status'], 'pass', state['war2-window'])

    def test_hotkey_entry_is_not_the_vesa_reentry(self):
        # A second Alt+Enter changes the remembered usage: not the VESA path.
        auto = self.immediate()[:2] + [
            self.rec('[console] dosbox: screen usage vm={vm} generation={gen} usage=window source=alt-enter saved=1'),
            self.rec('[dosvm] fullscreen_request vm={vm} generation={gen} mode=257'),
            self.rec('[dosvm] fullscreen=1 vm={vm} generation={gen} mode=257'),
            self.rec('[console] dosbox: screen usage vm={vm} generation={gen} usage=graphics source=alt-enter saved=1')]
        state, _ = self.replay(auto)
        self.assertEqual(state['war2-vesa-reentry']['status'], 'fail')
        self.assertIn('failure line', state['war2-vesa-reentry']['reason'])

    def test_previous_case_reproduces_the_ac708a36_failure(self):
        # Without the re-entry steps nobody returns War2 to its window: the
        # windowed SVGA record never comes and war2-graphics times out (900 s).
        state, qmp = self.replay(self.immediate(), drop=('war2-vesa-reentry', 'war2-vesa-return'))
        self.assertEqual(state['war2-fs-auto-return']['status'], 'pass')
        self.assertEqual(state['war2-graphics']['status'], 'fail')
        self.assertIn('timeout after 900 s waiting for ^\\[dosvm-window\\] video', state['war2-graphics']['reason'])
        self.assertEqual(state['war2-window']['status'], 'not_run')


class SessionTests(Base):
    def test_tcg_gap_assertion_retains_raw_count_and_hardware_rule(self):
        spec = {'name': 'response', 'pattern': r'^\[user \d+\] \[desktop\] not-responding .*state=1 ', 'max': 0,
                'tcg_user_work': True}
        s, _ = self.session(case(steps=[{'name': 'done', 'wait': '^DONE$'}], assertions=[spec]))
        rows = [D + ' window-thread pid=12 window=4 tid=23 hwnd=9']
        rows += ['[win32] activity pid=12 tid=23 task=56 start_ms=%u end_ms=%u user_ms=%u kernel_ms=0 blocked_ms=0' % (i, i+1000, 800 if i==7000 else 1000)
                 for i in range(1000, 8000, 1000)]
        rows += [D + ' not-responding pid=12 window=4 state=1 cause=ping sent_ns=1000000000 now_ns=6000000000',
                 D + ' not-responding pid=12 window=4 state=0 cause=pong now_ns=8000000000']
        for row in rows:
            s.parser.feed(row.encode())
        result = s.evaluate()['assertions'][0]
        self.assertEqual((result['status'], result['raw_count'], result['count']), ('pass', 1, 0))
        self.assertEqual(result['gaps'][0]['classification'], 'tcg-user-work')
        self.assertEqual(result['gaps'][0]['user_ms'],6800)
        s.case['assertions'][0]['tcg_user_work'] = False
        self.assertEqual(s.evaluate()['assertions'][0]['status'], 'fail')
        s.case['assertions'][0]['tcg_user_work'] = True
        s.parser.feed(b'[win32] syscall-slow pid=12 tid=23 task=56 name=ReadFile start_ms=7000 end_ms=7251 ms=251 wait=transport blocked_ms=251')
        self.assertEqual(s.evaluate()['assertions'][0]['status'], 'fail')
        with self.assertRaises(res.Refusal):
            acceptance.validate_case(case(profile='hardware-t23', steps=[{'name': 'done', 'wait': '^DONE$'}], assertions=[spec | {'tcg_user_work': True}]))

    def boot_case(self, **fields):
        return case(steps=[{'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 0.1},
                           {'name': 'b1-screen', 'check': 'boot', 'screen': {'geometry': [1024, 768], 'desktop': True}},
                           *fields.pop('more', [])], **fields)

    def test_normal_boot_presses_n_and_captures(self):
        c = self.boot_case(assertions=[{'name': 'no-error', 'check': 'boot', 'from': 'b1-loader', 'to': 'b1-screen', 'max': 0,
                                        'pattern': r'^\[user \d+\] \[desktop\] (?:notify|message) icon=(?:error|warning) '}],
                           figures=[{'name': 'display', 'pattern': r'^\[user \d+\] \[desktop\] display start ', 'reducer': 'first'}])
        s, qmp = self.session(c, frames=[desktop_frame()], on_key={'n': boot_lines()})
        drive(s, qmp, lines=[(0.0, 'L:CPU signature=00000673'), (0.1, 'SELECT_READY')])
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), ['n'])
        self.assertEqual(s.vars['b1_build'], 'f5242070d0b4')
        self.assertEqual((s.vars['b1_width'], s.vars['b1_height'], s.vars['b1_saved']), ('1024', '768', '0'))
        self.assertEqual([r['status'] for r in s.state], ['pass'] * 5)
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual(summary['checks'], {'boot': {'status': 'pass', 'items': 6}})
        self.assertEqual(summary['figures']['display']['text'], D + ' display start mode=280 1024x768x32 saved=0 safe=0')
        self.assertEqual(s.screens, ['screen-04-b1-screen.ppm'])
        self.assertEqual(summary['steps'][4]['screen']['failures'], [])

    def test_wrong_geometry_and_error_notice_fail_the_boot(self):
        c = self.boot_case(assertions=[{'name': 'no-error', 'check': 'boot', 'from': 'b1-loader', 'max': 0,
                                        'pattern': r'^\[user \d+\] \[desktop\] (?:notify|message) icon=(?:error|warning) '}])
        s, qmp = self.session(c, frames=[desktop_frame(640, 480)],
                              on_key={'n': boot_lines('mode=274 640x480x32 saved=0 safe=0') +
                                      [D + ' message icon=error title="Display Settings" text="x"']})
        drive(s, qmp, lines=[(0.0, 'SELECT_READY')])
        self.assertEqual(s.failed, 'step b1-screen: screen check failed: geometry 640x480 differs from declared 1024x768')
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        self.assertEqual(result['outcome'], 'fail')
        self.assertEqual(summary['assertions'][0]['status'], 'fail')
        self.assertEqual(summary['assertions'][0]['count'], 1)

    def test_safe_template_and_wrong_menu_choice(self):
        c = case(steps=[{'template': 'boot-safe', 'prefix': 's1', 'settle': 0.1}])
        # sec-user-06: LOGON does not log on automatically in Safe mode.
        lines = ['L:STARTUP=3', 'L:SELECT_SOURCE=menu', 'Ciuki VMM F0 build f5242070d0b4 - CiukiOS',
                 '[supervisor] bootstrap: trusted logon pid=4', '[user 5] [logon] automatic logon not applicable safe=1',
                 '[user 10] [logon-ui] view mode=welcome view=list items=3 accounts=1 status=none']
        logon = ['[user 5] [logon] authenticated uid=1000; starting session', '[user 5] [logon] session 1 created uid=1000',
                 '[security] session 1 desktop pid=8 pgid=8 uid=1000 gid=545 groups=544,545',
                 D + ' display start mode=274 640x480x32 saved=0 safe=1',
                 '[user 5] [logon] session 1 running uid=1000 start_ms=700']
        s, qmp = self.session(c, on_key={'f5': lines, 'ret#1': ['[user 10] [logon-ui] view mode=welcome view=typed items=5 accounts=1 status=none'],
                                         'ret#3': logon})
        drive(s, qmp, until=60, lines=[(0.0, 'SELECT_READY')])
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed()[:4], ['f5', 'up', 'up', 'ret'])
        self.assertEqual(qmp.pressed().count('ret'), 3)   # list, name (empty password follows), submit
        c = case(steps=[{'template': 'boot', 'prefix': 'b1', 'settle': 0.1}])
        s, qmp = self.session(c, on_key={'n': ['L:SAFE=1'] + boot_lines()})
        drive(s, qmp, lines=[(0.0, 'SELECT_READY')])
        self.assertIn('failure line', s.failed)

    def test_power_transient_refusal_still_requires_completion(self):
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        power_steps = [step for scenario in suite['cases'] for step in scenario.get('steps', [])
                       if step.get('name') in ('s1-power', 'b2-power', 'b3-power', 'is5-power')]
        self.assertEqual(len(power_steps), 4)
        for step in power_steps:
            reboot = step['check'] == 'restart'
            action = 'reboot' if reboot else 'power off'
            refusal = f'[power] {action} request by pid 5 refused'
            records = [f'[power] {action} requested by pid 5 attempt=2 progress=1 storage=ready',
                       '[storage] completion drive=C kind=durable result=0 generation=1',
                       '[power] stage=reset fallback=8042-triple-fault' if reboot else
                       '[power] stage=acpi-off state=quiescent']
            for outcome in ('complete', 'missing', 'native-failure'):
                with self.subTest(step=step['name'], outcome=outcome):
                    s, qmp = self.session(case(steps=[copy.deepcopy(step)], timeout=300))
                    lines = [(0.0, refusal)]
                    if outcome == 'complete':
                        lines += [(0.5 + i * 0.1, record) for i, record in enumerate(records)]
                    elif outcome == 'native-failure':
                        lines.append((0.5, '[power] native quiesce failed error=-16'))
                    drive(s, qmp, until=301, lines=lines)
                    if outcome == 'complete':
                        self.assertTrue(s.done, s.state)
                        self.assertFalse(s.failed)
                    else:
                        self.assertIn('failure line' if outcome == 'native-failure' else step['name'], s.failed)
        logon_steps = [step for scenario in suite['cases'] for step in scenario.get('steps', [])
                       if step.get('name') in ('wprestart-power', 'wpoff-power')]
        self.assertEqual(len(logon_steps), 2)
        for step in logon_steps:
            with self.subTest(terminal_logon=step['name']):
                s, qmp = self.session(case(steps=[copy.deepcopy(step)], timeout=300))
                drive(s, qmp, lines=[(0.0, '[user 5] [logon] power request refused: -16 progress=128')])
                self.assertIn('failure line', s.failed)

    def test_safe_restart_follows_display_then_activation(self):
        # Reduced replay of 80285757, preserving production record order.
        # Use the actual case's Restart actions and power/reset predicates.
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        scenario = next(c for c in suite['cases'] if c['id'] == 'acc-safe-restart-shutdown')
        steps = copy.deepcopy(scenario['steps'][:5])
        boot = ['L:STARTUP=3', 'L:SELECT_SOURCE=menu', 'Ciuki VMM F0 build c18eff9cbd6d - CiukiOS',
                '[user 27] [logon] automatic logon not applicable safe=1',
                '[user 28] [logon-ui] view mode=welcome view=list items=3 accounts=1 status=none']
        auth = ['[user 27] [logon] authenticated uid=1000; starting session',
                '[user 27] [logon] session 1 created uid=1000',
                '[security] session 1 desktop pid=7 pgid=7 uid=1000 gid=545 groups=544,545']
        display = '[user 30] [desktop] display start mode=322 640x480x32 saved=0 safe=1'
        running = '[user 27] [logon] session 1 running uid=1000 start_ms=8249'
        power = ['[power] reboot requested by pid 5 attempt=1 progress=1 storage=ready',
                 '[storage] completion drive=C kind=durable result=0 generation=1',
                 '[power] stage=reset fallback=8042-triple-fault',
                 {'event': 'RESET', 'data': {'guest': True, 'reason': 'guest-reset'}}]
        for missing in (None, 'display', 'running', 'current-boot-display', 'failed-start'):
            with self.subTest(missing=missing):
                records = auth + ([] if missing in ('display', 'current-boot-display') else [display])
                records += [running] if missing != 'running' else []
                if missing == 'failed-start':
                    records = auth + [display, '[user 27] [logon] session start failed: -5']
                s, qmp = self.session(case(steps=steps, resets=1), on_key={
                    'f5': boot,
                    'ret#1': ['[user 28] [logon-ui] view mode=welcome view=typed items=5 accounts=1 status=none'],
                    'ret#3': records, 'ret#4': power})
                # A previous boot's display must never satisfy this boot.
                if missing == 'current-boot-display':
                    s.parser.feed(display.encode() + b'\n')
                drive(s, qmp, until=360, lines=[(0.0, 'SELECT_READY')])
                if missing is None:
                    self.assertTrue(s.done, s.state)
                    self.assertFalse(s.failed)
                    self.assertEqual(qmp.pressed()[-7:], ['esc', 'esc', 'ctrl', 'esc', 'u', 'r', 'ret'])
                    self.assertEqual(s.vars['s1_mode'], '322')
                    observed = next(row for row in s.state if row['name'] == 's1-display')['matched']
                    self.assertEqual([row['text'] for row in observed], [display, running])
                else:
                    self.assertIn('failure line' if missing == 'failed-start' else 's1-display', s.failed)
                    self.assertNotIn('ctrl', qmp.pressed())

    def test_explicit_normal_logon_uses_the_same_readiness_order(self):
        boot = ['L:SELECT_SOURCE=menu', 'Ciuki VMM F0 build c18eff9cbd6d - CiukiOS',
                '[user 5] [logon-ui] view mode=welcome view=list items=3 accounts=1 status=none']
        records = ['[user 4] [logon] authenticated uid=1000; starting session',
                   '[user 4] [logon] session 2 created uid=1000',
                   '[security] session 2 desktop pid=8 pgid=8 uid=1000 gid=545 groups=544,545',
                   D + ' display start mode=280 1024x768x32 saved=280 safe=0',
                   '[user 4] [logon] session 2 running uid=1000 start_ms=700']
        s, qmp = self.session(case(steps=[{'template': 'boot-logon', 'prefix': 'b2', 'user': 'CiukiUser'}]),
                              on_key={'n': boot,
                                      'ret#1': ['[user 5] [logon-ui] view mode=welcome view=typed items=5 accounts=1 status=none'],
                                      'ret#3': records})
        drive(s, qmp, until=60, lines=[(0.0, 'SELECT_READY')])
        self.assertTrue(s.done, s.state)
        self.assertEqual(s.vars['b2_session'], '2')
        self.assertEqual(s.vars['b2_saved'], '280')

    def test_failure_kinds_known_failures_and_continue(self):
        steps = [{'name': 'enter', 'check': 'fs', 'wait': '^entered$', 'fail': '^refused$', 'timeout': 2,
                  'known_failure': {'directive': 'f3-29', 'on': 'pattern'}, 'on_fail': 'continue'},
                 {'name': 'back', 'check': 'fs', 'requires': ['enter'], 'wait': '^back$'},
                 {'name': 'after', 'check': 'main', 'wait': '^after$'}]
        s, qmp = self.session(case(steps=steps))
        drive(s, qmp, lines=[(0.0, 'refused'), (0.5, 'after')])
        self.assertTrue(s.done)
        self.assertEqual([r['status'] for r in s.state], ['known_fail', 'not_run', 'pass'])
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual(summary['checks']['fs']['status'], 'known_fail')
        self.assertEqual(acceptance.outcome_label({'outcome': 'pass', 'evidence': result}), 'PASS*')
        # A timeout is not the known refusal: it fails, and the script goes on.
        s, qmp = self.session(case(steps=steps))
        drive(s, qmp, lines=[(0.0, 'after')], until=10)
        self.assertEqual([r['status'] for r in s.state], ['fail', 'not_run', 'pass'])
        self.assertEqual(s.state[0]['failure_kind'], 'timeout')
        result = {'outcome': 'pass'}
        s.finish(result)
        self.assertEqual((result['outcome'], result['reason']), ('fail', 'acceptance checks failed: fs'))
        # A required step without on_fail stops the script.
        s, qmp = self.session(case(steps=[{'name': 'a', 'wait': '^a$', 'fail': '^bad$'}, {'name': 'b', 'wait': '^b$'}]))
        drive(s, qmp, lines=[(0.0, 'bad'), (0.1, 'a'), (0.2, 'b')])
        self.assertIn('failure line 1: bad', s.failed)
        self.assertEqual([r['status'] for r in s.state], ['fail', 'not_run'])
        # A step that is not required records an optional failure only.
        s, qmp = self.session(case(steps=[{'name': 'a', 'wait': '^a$', 'timeout': 1, 'required': False}, {'name': 'b', 'wait': '^b$'}]))
        drive(s, qmp, lines=[(0.0, 'b')], until=5)
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual(summary['checks']['main'], {'status': 'pass', 'items': 2, 'optional_failures': 1})

    def test_fallback_and_unless(self):
        steps = [{'name': 'menu', 'check': 'game', 'wait': '^start (?P<pid>\\d+)$', 'timeout': 1, 'on_fail': 'continue'},
                 {'name': 'run', 'check': 'diag', 'unless': ['menu'], 'required': False, 'actions': [{'keys': 'f1'}]},
                 {'name': 'run-start', 'check': 'diag', 'unless': ['menu'], 'required': False, 'wait': '^start (?P<pid>\\d+)$'},
                 {'name': 'frame', 'check': 'game', 'wait': '^frame <<pid>>$', 'timeout': 2,
                  'fallback': {'actions': [{'keys': 'f2'}], 'timeout': 2, 'counts_as': 'pass'}}]
        s, qmp = self.session(case(steps=steps), on_key={'f1': ['start 9'], 'f2': ['frame 9']})
        drive(s, qmp, until=10)
        self.assertTrue(s.done)
        self.assertEqual(qmp.pressed(), ['f1', 'f2'])
        self.assertEqual([r['status'] for r in s.state], ['fail', 'pass', 'pass', 'pass'])
        self.assertTrue(s.state[3]['fallback_used'])
        # The Start menu path worked: the Run fallback is skipped and not counted.
        s, qmp = self.session(case(steps=steps), on_key={'f1': ['start 9']})
        drive(s, qmp, lines=[(0.0, 'start 4'), (0.1, 'frame 4')])
        self.assertEqual([r['status'] for r in s.state], ['pass', 'skipped', 'skipped', 'pass'])
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        self.assertNotIn('diag', summary['checks'])
        # A fallback that counts as a failure stops a required step.
        steps[3]['fallback']['counts_as'] = 'fail'
        s, qmp = self.session(case(steps=steps), on_key={'f2': ['frame 4']})
        drive(s, qmp, lines=[(0.0, 'start 4')], until=10)
        self.assertEqual(s.failed, 'step frame passed only through its fallback')

    def test_events_resets_and_shutdown(self):
        steps = [{'name': 'restart', 'arm': 'reset', 'actions': [{'keys': 'r'}]},
                 {'name': 'reset', 'wait_event': 'RESET', 'timeout': 5},
                 {'name': 'boot2', 'wait': '^SELECT_READY$', 'actions': [{'keys': 's'}], 'arm': 'shutdown'},
                 {'name': 'off', 'wait_event': 'SHUTDOWN', 'timeout': 5}]
        reset = {'event': 'RESET', 'data': {'guest': True, 'reason': 'guest-reset'}}
        off = {'event': 'SHUTDOWN', 'data': {'guest': True, 'reason': 'guest-shutdown'}}
        s, qmp = self.session(case(resets=1, steps=steps), on_key={'r': ['L:CPU signature=1', 'SELECT_READY', reset], 's': [off]})
        drive(s, qmp)
        self.assertTrue(s.done, s.state)
        self.assertEqual([o['event'] for o in s.observations], ['RESET', 'SHUTDOWN'])
        self.assertEqual(s.parser.boot, 1)
        for events, why in (([reset], 'unexpected guest reset'),
                            ([{'event': 'RESET', 'data': {'guest': False, 'reason': 'host-qmp-system-reset'}}], 'unexpected reset'),
                            ([{'event': 'SHUTDOWN', 'data': {'guest': True, 'reason': 'guest-reset'}}], 'unexpected shutdown')):
            s, qmp = self.session(case(steps=[{'name': 'a', 'wait': '^never$', 'timeout': 5}]))
            qmp.events.extend(events)
            drive(s, qmp, until=1)
            self.assertIn(why, s.failed)
        # Two resets for a case that declares one.
        s, qmp = self.session(case(resets=1, steps=steps), on_key={'r': [reset, reset]})
        drive(s, qmp)
        self.assertIn('unexpected guest reset', s.failed)

    def test_orderly_restart_firmware_reset_is_bounded(self):
        # Run 5e363ccb: an orderly Restart followed by SeaBIOS's hard reset
        # 35.795 ms later. Keep the real case's power predicates unchanged.
        scenario = next(c for c in json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases']
                        if c['id'] == 'acc-safe-restart-shutdown')
        power = copy.deepcopy(next(s for s in scenario['steps'] if s.get('name') == 's1-power'))
        steps = [{'name': 'restart', 'arm': 'reset'}, power,
                 {'name': 'reset', 'wait_event': 'RESET'}, {'name': 'boot', 'wait': '^SELECT_READY$'}]
        records = ['[power] reboot requested by pid 5 attempt=1 progress=0 storage=pending',
                   '[storage] completion drive=C kind=durable result=0 incomplete=0 generation=0',
                   '[power] stage=reset fallback=8042-triple-fault']
        def event(microseconds):
            return {'event': 'RESET', 'data': {'guest': True, 'reason': 'guest-reset'},
                    'timestamp': {'seconds': 1793277774, 'microseconds': microseconds}}
        first, follow = event(244371), event(280166)
        for fault in (None, 'batched', 'missing-stage', 'stale-stage', 'missing-flush', 'late',
                      'backwards', 'no-timestamp', 'third', 'new-boot', 'host'):
            with self.subTest(fault=fault):
                s, qmp = self.session(case(resets=1, steps=steps))
                if fault == 'stale-stage':
                    s.parser.feed((records[-1] + '\n').encode())
                s.tick(0, qmp)  # arms the actual request
                for record in records:
                    if fault in ('missing-stage', 'stale-stage') and record == records[-1]:
                        continue
                    if fault == 'missing-flush' and record == records[1]:
                        continue
                    s.parser.feed((record + '\n').encode())
                a, b = copy.deepcopy(first), copy.deepcopy(follow)
                if fault == 'late':
                    b['timestamp']['seconds'] += 4
                if fault == 'backwards':
                    b['timestamp']['seconds'] -= 1
                if fault == 'no-timestamp':
                    a.pop('timestamp'); b.pop('timestamp')
                if fault == 'host':
                    b['data']['reason'] = 'host-qmp-system-reset'
                qmp.events.append(a)
                if fault == 'batched':
                    qmp.events.append(b)
                s.tick(0.1, qmp)
                if fault == 'new-boot':
                    s.parser.feed(b'L:CPU signature=1\n')
                if fault != 'batched':
                    qmp.events.append(b)
                s.tick(0.2, qmp)
                if fault == 'third':
                    qmp.events.append(event(300000)); s.tick(0.3, qmp)
                if fault not in (None, 'batched'):
                    self.assertIn('unexpected', s.failed)
                else:
                    s.parser.feed(b'SELECT_READY\n'); s.tick(0.3, qmp)
                    self.assertTrue(s.done, s.state)
                    self.assertEqual(s.resets, 1)
                    self.assertEqual(s.observations[-1]['firmware_followup'], True)

    def test_forbidden_lines_and_abandon(self):
        s, qmp = self.session(case(steps=[{'name': 'a', 'wait': '^never$', 'timeout': 50}], forbid='^\\[desktop\\] bad'))
        for line in ('ok', 'Ciuki VMM panic: halting.', '[desktop] bad'):
            s.parser.feed(line.encode() + b'\n')
        self.assertEqual(s.parser.failure['line'], 2)
        self.assertRaises(acceptance.EvidenceError, s.parser.check)
        s.tick(0.0, qmp)
        s.abandon('forbidden serial line 2')
        self.assertEqual(s.state[0]['status'], 'fail')
        self.assertEqual(s.failed, 'forbidden serial line 2')

    def test_quake3_rejects_error_balloon_and_accounts_waits_for_exit(self):
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        quake = next(c for c in suite['cases'] if c['id'] == 'acc-quake3')
        s, qmp = self.session(case(steps=[{'name': 'game', 'wait': '^done$'}], forbid=quake['forbid']))
        s.parser.feed(b'[user 40] [desktop] notify icon=error title="Taskbar & Start Menu" text=" (15)"\n')
        self.assertIsNotNone(s.parser.failure)
        accounts = next(c for c in suite['cases'] if c['id'] == 'acc-accounts')
        closed = copy.deepcopy(next(x for x in accounts['steps'] if x.get('name') == 'b1-win32-closed'))
        closed['check'] = 'boot'
        s, qmp = self.session(case(steps=[{'name': 'start', 'wait': r'^\[win32\] start pid=(?P<boot_win32>\d+) '}, closed]))
        drive(s, qmp, until=1, lines=[(0.0, '[win32] start pid=15 exe=C:\\WINDOWS\\CDPLAYER.EXE '),
                                   (0.5, D + ' focus pid=0 window=0 titled=0 internal=-1 app=desktop')])
        self.assertFalse(s.done)
        s.parser.feed(b'[win32] exit pid=15 code=00000000 reason=normal peak_commit=1\n')
        s.tick(2, qmp)
        self.assertTrue(s.done, s.state)

    def test_wizard_presses_only_on_installer_pages_and_closes_files(self):
        focus = D + ' focus pid=%s window=%d titled=%d internal=%d app=%s'
        steps = [{'name': 'start', 'wait': '^\\[win32\\] start pid=(?P<setup>\\d+) '},
                 {'name': 'install', 'wait': '^\\[win32\\] exit pid=<<setup>> code=\\S+ reason=normal ', 'timeout': 600,
                  'wizard': {'keys': ['ret', 'y'], 'then': 'ret', 'idle': 6, 'max': 5,
                             'focus': r'^\[user \d+\] \[desktop\] focus ',
                             'press_when': r'^\[user \d+\] \[desktop\] focus pid=<<setup>> window=\d+ titled=0 internal=0 ',
                             'close_when': r'^\[user \d+\] \[desktop\] focus pid=\d+ window=\d+ titled=1 internal=0 app=files$',
                             'close_keys': ['alt+f4']}}]
        s, qmp = self.session(case(steps=steps), frames=[ppm((10, 10, 10)), ppm((20, 20, 20))],
                              on_key={'ret#1': [focus % (12, 2, 0, 0, '-')],               # welcome -> licence
                                      'y#1': [focus % (12, 3, 1, 0, '-')],                 # licence -> titled progress
                                      'alt#1': [focus % (12, 4, 0, 0, '-')],               # Files closed -> last page
                                      'ret#2': ['[win32] exit pid=12 code=00000000 reason=normal peak_commit=1']})
        lines = [(0.0, '[win32] start pid=12 exe=C:\\Q3ADemo.exe pe=1:2 shims='), (0.5, focus % (12, 1, 0, 0, '-')),
                 (40.0, focus % (14, 9, 1, 0, 'files'))]
        drive(s, qmp, until=200, lines=lines)
        self.assertTrue(s.done, s.state)
        # Enter, Y, then nothing while the titled progress window holds the
        # focus, Alt+F4 on the Files window, Enter on the last page.
        self.assertEqual(qmp.pressed(), ['ret', 'y', 'alt', 'f4', 'ret'])
        log = s.state[1]['wizard']
        self.assertEqual([e['kind'] for e in log], ['press', 'press', 'close', 'press'])
        self.assertTrue(all(e['idle'] >= 6 for e in log))
        self.assertGreaterEqual(log[2]['t'], 40)
        self.assertFalse((self.dir / acceptance.PACE_FILE).exists())

    def quake3_wizard(self):
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        quake = next(c for c in suite['cases'] if c['id'] == 'acc-quake3')
        return copy.deepcopy(next(s['wizard'] for s in quake['steps'] if s.get('name') == 'install'))

    def page_case(self, wizard):
        return case(steps=[{'name': 'start', 'wait': '^\\[win32\\] start pid=(?P<setup>\\d+) '},
                           {'name': 'install', 'wait': '^\\[win32\\] exit pid=<<setup>> code=\\S+ reason=normal ', 'timeout': 3000,
                            'wizard': wizard}])

    WINDOW = D + ' window pid=%d window=%d owner=%d modal=%d state=%s title=%s'
    FOCUS = D + ' focus pid=%d window=%d titled=%d internal=0 app=%s'

    def page(self, window, title, focus=True, modal=1, owner=3):
        """A DialogBox page as Installer VISE shows it (run c634b7c6): created
        untitled, hidden, titled in WM_INITDIALOG, then shown."""
        W = self.WINDOW
        lines = [W % (12, window, owner, modal, 'shown', '-'), W % (12, window, owner, modal, 'hidden', '-'),
                 W % (12, window, owner, modal, 'hidden', title), W % (12, window, owner, modal, 'shown', title)]
        return lines + ([self.FOCUS % (12, window, 1, title)] if focus else [])

    def test_page_wizard_follows_the_installer_pages_by_title(self):
        """fx-acc1 (acceptance run c634b7c6): the Welcome page stayed 3000 s
        because the focus-driven wizard pressed only while an untitled
        window held the focus; the page, titled before it was shown, never
        did (the focus was on the setup frame). The suite's own Quake III
        page specs: Enter, Y on the licence, Enter, nothing on the progress
        window, Alt+F4 on a Files window, Enter on Finished."""
        W, F = self.WINDOW, self.FOCUS
        closed = lambda window, title: W % (12, window, 3, 1, 'closed', title)
        s, qmp = self.session(self.page_case(self.quake3_wizard()), frames=[ppm((10, 10, 10)), ppm((20, 20, 20))], on_key={
            # Welcome -> licence: the page closes, the frame holds the focus, the next page appears.
            'ret#1': [closed(4, 'Welcome'), F % (12, 3, 1, 'Quake_3_Arena_Demo_Setup'), *self.page(5, 'Software_License_Agreement')],
            'y#1': [closed(5, 'Software_License_Agreement'), *self.page(6, 'Choose_Destination_Location')],
            'ret#2': [closed(6, 'Choose_Destination_Location'), *self.page(7, 'Start_Installation')],
            # The progress window: owned, modeless, titled at creation.
            'ret#3': [closed(7, 'Start_Installation'), W % (12, 8, 3, 0, 'shown', 'IDS_TITLE'), F % (12, 8, 1, 'IDS_TITLE'),
                      W % (12, 8, 3, 0, 'shown', 'Setup')],
            'alt#1': [F % (12, 3, 1, 'Quake_3_Arena_Demo_Setup'), *self.page(9, 'Finished')],
            'ret#4': ['[win32] exit pid=12 code=00000000 reason=normal peak_commit=1']})
        lines = [(0.0, '[win32] start pid=12 exe=C:\\Q3ADemo.exe pe=1:2 shims='),
                 (0.5, W % (12, 2, 0, 0, 'shown', 'IDS_TITLE')), (1.0, W % (12, 2, 0, 0, 'closed', 'IDS_TITLE')),
                 (1.5, W % (12, 3, 0, 0, 'shown', 'Quake_3_Arena_Demo_Setup')), (1.5, F % (12, 3, 1, 'Quake_3_Arena_Demo_Setup')),
                 # The welcome page; the old image left the focus on the frame (window 3), same process.
                 *[(2.0, line) for line in self.page(4, 'Welcome', focus=False)],
                 # The copy ends: the progress window closes, VISE opens a Files window over the setup.
                 (300.0, W % (12, 8, 3, 0, 'closed', 'Setup')), (300.5, F % (14, 20, 1, 'files'))]
        drive(s, qmp, until=600, lines=lines)
        self.assertTrue(s.done, (s.failed, s.state[1]))
        self.assertEqual(qmp.pressed(), ['ret', 'y', 'ret', 'ret', 'alt', 'f4', 'ret'])
        log = s.state[1]['wizard']
        self.assertEqual([(e['kind'], e['page']) for e in log],
                         [('press', 'welcome'), ('press', 'licence'), ('press', 'destination'), ('press', 'page'),
                          ('close', None), ('press', 'finished')])
        self.assertTrue(all(e['idle'] >= 6 for e in log))
        pages = [(e['page'], e['title']) for e in s.state[1]['pages']]
        self.assertIn(('welcome', 'Welcome'), pages)
        # The progress window retitled in the same turn stays one page.
        self.assertEqual([p for p in pages if p[0] == 'copy'], [('copy', 'Setup')])
        self.assertEqual(pages[-1], ('finished', 'Finished'))
        self.assertGreaterEqual(log[4]['t'], 300)   # nothing pressed while the progress window was up

    def test_page_wizard_names_the_page_it_stopped_on(self):
        s, qmp = self.session(self.page_case(self.quake3_wizard()), frames=[ppm((10, 10, 10))])
        lines = [(0.0, '[win32] start pid=12 exe=C:\\Q3ADemo.exe pe=1:2 shims='),
                 (1.0, self.WINDOW % (12, 3, 0, 0, 'shown', 'Quake_3_Arena_Demo_Setup')),
                 (1.0, self.FOCUS % (12, 3, 1, 'Quake_3_Arena_Demo_Setup')),
                 *[(2.0, line) for line in self.page(4, 'Welcome', focus=False)]]
        drive(s, qmp, until=400, lines=lines)
        self.assertTrue(s.failed)
        self.assertIn('wizard stopped on page welcome (title Welcome, window 4) for 30', s.state[1]['reason'])
        self.assertEqual(s.state[1]['failure_kind'], 'timeout')
        # One press, then the retries 60 s apart (max_retries 2).
        self.assertEqual(qmp.pressed(), ['ret', 'ret', 'ret'])
        times = [e['t'] for e in s.state[1]['wizard']]
        self.assertGreaterEqual(times[1] - times[0], 60)

    def test_page_wizard_presses_only_while_the_installer_holds_the_focus(self):
        """The desktop (pid 0) or another program holding the focus gets no
        installer key; a page past its timeout with no page at all is named
        by the page before it."""
        wizard = self.quake3_wizard()
        s, qmp = self.session(self.page_case(wizard), frames=[ppm((10, 10, 10))])
        lines = [(0.0, '[win32] start pid=12 exe=C:\\Q3ADemo.exe pe=1:2 shims='),
                 *[(2.0, line) for line in self.page(4, 'Welcome', focus=False)],
                 (2.1, self.FOCUS % (0, 0, 0, 'desktop'))]
        drive(s, qmp, until=200, lines=lines)
        self.assertEqual(qmp.pressed(), [])
        s, qmp = self.session(self.page_case(wizard), frames=[ppm((10, 10, 10))],
                              on_key={'ret#1': [self.WINDOW % (12, 4, 3, 1, 'closed', 'Welcome')]})
        lines = [(0.0, '[win32] start pid=12 exe=C:\\Q3ADemo.exe pe=1:2 shims='),
                 *[(2.0, line) for line in self.page(4, 'Welcome')]]
        drive(s, qmp, until=400, lines=lines)
        self.assertTrue(s.failed)
        self.assertIn('no installer page shown after page welcome (title Welcome, window 4)', s.state[1]['reason'])

    def test_page_wizard_validation(self):
        wizard = self.quake3_wizard()
        for change, message in (({'pid': None}, 'pid'), ({'pid': 'other'}, 'not captured'), ({'keys': ['ret']}, 'replace'),
                                ({'pages': []}, 'page specs'), ({'pages': [{'name': 'a', 'title': '('}]}, 'title expression'),
                                ({'pages': [{'name': 'a', 'title': 'x', 'keys': ['nokey']}]}, 'unknown key'),
                                ({'pages': [{'name': 'a', 'title': 'x'}, {'name': 'a', 'title': 'y'}]}, 'unique'),
                                ({'retry': 1}, 'retry'), ({'max_retries': 9}, 'max_retries')):
            spec = {**wizard, **change}
            spec = {k: v for k, v in spec.items() if v is not None}
            with self.subTest(change=change):
                with self.assertRaises(res.Refusal) as caught:
                    acceptance.validate_case(self.page_case(spec))
                self.assertIn(message, str(caught.exception))

    def test_wizard_waits_for_a_still_screen(self):
        steps = [{'name': 'install', 'wait': '^done$', 'timeout': 60,
                  'wizard': {'keys': ['ret'], 'idle': 6, 'max': 1}}]
        frames = [ppm((i, 0, 0)) for i in range(30)]      # a changing progress page for 30 polls
        s, qmp = self.session(case(steps=steps), frames=frames, on_key={'ret': ['done']})
        drive(s, qmp, until=60)
        self.assertTrue(s.done)
        self.assertGreaterEqual(s.state[0]['wizard'][0]['t'], 35)

    @staticmethod
    def caret_frame(on, width=320, height=320, colour=(200, 200, 200)):
        """fx-idlework: a still screen whose focused edit shows a 2x16 caret
        (on/off), the change a blinking caret makes every half second."""
        pixels = bytearray(bytes(colour) * (width * height))
        if on:
            for y in range(100, 116):
                for x in (40, 41):
                    pixels[(y * width + x) * 3:(y * width + x) * 3 + 3] = b'\0\0\0'
        return b'P6\n%d %d\n255\n' % (width, height) + bytes(pixels)

    def caret_case(self, **extra):
        return case(steps=[{'name': 'start', 'wait': '^\\[win32\\] start pid=(?P<setup>\\d+) '},
                           {'name': 'install', 'wait': '^done$', 'timeout': 120,
                            'wizard': {'keys': ['ret'], 'idle': 4, 'max': 1, 'focus': r'^\[user \d+\] \[desktop\] focus ',
                                       'press_when': r'^\[user \d+\] \[desktop\] focus pid=<<setup>> ', **extra}}])

    def test_wizard_presses_over_a_blinking_caret(self):
        """fx-idlework: a focused edit's caret changes a few pixels every half
        second, so the work area is never still for `idle` seconds; once the
        installer's focus record has stayed for focus_stable seconds and only
        such small boxes changed, the wizard presses (rule small)."""
        frames = [self.caret_frame(k % 2 == 0) for k in range(400)]
        s, qmp = self.session(self.caret_case(), frames=frames, on_key={'ret': ['done']})
        lines = [(0.0, '[win32] start pid=12 exe=C:\\SETUP.EXE pe=1:2 shims='), (0.5, D + ' focus pid=12 window=4 titled=1 internal=0 app=Setup')]
        drive(s, qmp, until=120, lines=lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), ['ret'])
        press = s.state[1]['wizard'][0]
        self.assertEqual(press['rule'], 'small')
        self.assertGreaterEqual(press['t'], 12)          # focus_stable default max(3 x 4, 12)
        wait = s.state[1]['wizard_wait']
        self.assertGreater(wait['small_changes'], 5)
        self.assertEqual(wait['last_change_box'], [40, 100, 2, 16])
        self.assertEqual(wait['blocked'].get('screen not still', 0), wait['polls'] - wait['unreadable'] - 1 - wait['blocked'].get('focus not matched', 0))
        # focus_stable 0 keeps the old rule: never still, never pressed.
        s, qmp = self.session(self.caret_case(focus_stable=0), frames=frames)
        drive(s, qmp, until=200, lines=lines)
        self.assertTrue(s.failed)
        self.assertEqual(qmp.pressed(), [])
        self.assertGreater(s.state[1]['wizard_wait']['blocked']['screen not still'], 100)
        self.assertEqual(s.state[1]['wizard_wait']['still_max_s'], 0.0)

    @staticmethod
    def progress_frame(filled, width=320, height=320, colour=(200, 200, 200)):
        """fx-b2acc: a still dialog whose progress bar (at most 240x16 px, a
        small change) is `filled` pixels long."""
        pixels = bytearray(bytes(colour) * (width * height))
        for y in range(100, 116):
            start = (y * width + 40) * 3
            pixels[start:start + 3 * filled] = b'\0\0\x80' * filled
        return b'P6\n%d %d\n255\n' % (width, height) + bytes(pixels)

    def test_wizard_does_not_press_while_a_progress_bar_grows(self):
        """fx-b2acc (acc-installer-vendor-jazz2, run 2f22281a): the installer's
        extraction dialog kept the focus for focus_stable seconds while only
        its progress bar changed; rule small pressed Enter on its Cancel
        button and the installation was cancelled (exit code 8). A bar that
        grows shows a new picture at every poll: nothing is pressed until
        the work ends and the screen is still (rule still)."""
        lines = [(0.0, '[win32] start pid=12 exe=C:\\SETUP.EXE pe=1:2 shims='), (0.5, D + ' focus pid=12 window=9 titled=1 internal=0 app=Extracting')]
        growing = [self.progress_frame(k) for k in range(1, 241)]
        for extra in ({}, {'small_backoff': 16}):
            with self.subTest(extra=extra):
                s, qmp = self.session(self.caret_case(**extra), frames=growing, on_key={'ret': ['done']})
                drive(s, qmp, until=100, lines=lines)
                self.assertEqual(qmp.pressed(), [], s.state[1].get('wizard'))      # before the fix: ['ret'] after 12 s, rule small
                self.assertFalse(s.done)
                wait = s.state[1]['wizard_wait']
                self.assertGreater(wait['small_changes'], 60)
                self.assertEqual(wait['large_changes'], 0)
                self.assertEqual(wait['last_block']['reason'], 'screen not still')
        # The work ends after 30 polls: the still page is answered by rule still.
        s, qmp = self.session(self.caret_case(), frames=growing[:30], on_key={'ret': ['done']})
        drive(s, qmp, until=100, lines=lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), ['ret'])
        press = s.state[1]['wizard'][0]
        self.assertEqual(press['rule'], 'still')
        self.assertGreaterEqual(press['t'], 30)
        # A caret that starts to blink after the bar has ended is still answered by rule small.
        frames = growing[:20] + [self.progress_frame(20) if k % 2 else self.caret_over(self.progress_frame(20)) for k in range(300)]
        s, qmp = self.session(self.caret_case(), frames=frames, on_key={'ret': ['done']})
        drive(s, qmp, until=120, lines=lines)
        self.assertTrue(s.done, s.state)
        press = s.state[1]['wizard'][0]
        self.assertEqual(press['rule'], 'small')
        self.assertGreaterEqual(press['t'], 20 + 12)

    @staticmethod
    def caret_over(frame, width=320):
        """The same picture with a 2x16 caret drawn at (200, 200)."""
        header, pixels = frame[:frame.index(b'255\n') + 4], bytearray(frame[frame.index(b'255\n') + 4:])
        for y in range(200, 216):
            for x in (200, 201):
                pixels[(y * width + x) * 3:(y * width + x) * 3 + 3] = b'\0\0\0'
        return header + bytes(pixels)
    def test_ta_keyboard_run_requires_its_windows98_exit_code(self):
        """Round 2: dialog MFC returns the final Enter's wParam, VK_RETURN.
        Only this case expects 13; a different code or a crash still fails."""
        import installer_cases
        suite = {c['id']: c for c in installer_cases.build()['cases']}
        ta = suite['acc-installer-vendor-ta']
        start = next(s for s in ta['steps'] if s.get('name') == 'installer-start')
        finish = next(s for s in ta['steps'] if s.get('name') == 'installer-exit')
        self.assertTrue(finish.get('required', True))
        self.assertNotIn('known_failure', finish)
        self.assertIn('CWinApp::ExitInstance', finish['note'])
        self.assertIn('https://', finish['note'])
        for record, passed in (
                ('exit pid=12 code=0000000d reason=normal ', True),
                ('exit pid=12 code=00000000 reason=normal ', False),
                ('exit pid=12 code=00000001 reason=normal ', False),
                ('exit pid=12 code=0000000e reason=normal ', False),
                ('crash pid=12 code=0000000d ', False)):
            with self.subTest(record=record):
                s, qmp = self.session(case(steps=[start, {k: v for k, v in finish.items() if k != 'wizard'}]))
                drive(s, qmp, until=10, lines=[
                    (0.0, r'[win32] start pid=12 exe=D:\Total_Annihilation.exe pe=3468ec9a:01493000 shims= tick_ms=1'),
                    (1.0, '[win32] ' + record)])
                self.assertEqual(s.done, passed, s.state)
                self.assertEqual(bool(s.failed), not passed, s.state)
        wise = next(s for s in suite['acc-installer-wise32']['steps'] if s.get('name') == 'installer-exit')
        self.assertEqual(wise['wait'], r'^\[win32\] exit pid=<<inst>> code=00000000 reason=normal ')

    PROGRESS_START = '[win32] start pid=12 exe=D:\\Python-2.2.exe pe=3905ad98:00007000 shims= tick_ms=45077'
    PROGRESS_EXIT = '[win32] exit pid=12 code=00000000 reason=normal peak_commit=1 peak_handles=1 threads=1'

    def progress_run(self, wizard, copy_seconds, answer_press=None, repaint_every=None):
        """fx-instwin32: the Wise run of acc-installer-wise32. One wizard page,
        then the "Installing" window for copy_seconds (its bar is a small
        change every poll, as a caret is), then the final page: a larger
        change and a new focus record. Enter ends the installer only on the
        final page, as its Finish button does. answer_press: the press on
        the progress window that it answers with its next page (a change
        larger than small_px at the next poll). repaint_every: the window
        repaints more than its bar every so many polls, unasked."""
        import installer_cases
        steps = [{'name': 'installer-start', 'wait': r'^\[win32\] start pid=(?P<inst>\d+) '},
                 {**installer_cases.completed_step('completed', []), 'wizard': wizard}]
        final_at = copy_seconds + wizard.get('start_after', 0) + 1
        shades = [(200, 200, 200), (150, 150, 200), (200, 150, 150), (150, 200, 150)]

        def progress(k, shade):
            if repaint_every:
                shade = k // repaint_every
            return self.caret_frame(k % 2 == 0, colour=shades[shade % len(shades)])
        frames = [progress(k, 0) for k in range(copy_seconds)] + [ppm((90, 90, 90))]
        s, qmp = self.session(case(timeout=3000, steps=steps), frames=frames)
        focus = D + ' focus pid=12 window=%d titled=1 internal=0 app=%s'
        pending = [(0.0, self.PROGRESS_START), (0.5, focus % (8, 'Installing')), (final_at, focus % (9, 'Python_2.2_Installation'))]
        s.parser.clock = None
        now = 0.0
        while now < copy_seconds + 200 and not s.done and not s.failed:
            while pending and pending[0][0] <= now:
                s.parser.feed(pending.pop(0)[1].encode() + b'\n')
            before = len(qmp.pressed())
            s.tick(now, qmp)
            if len(qmp.pressed()) > before:
                if now >= final_at:
                    s.parser.feed(self.PROGRESS_EXIT.encode() + b'\n')
                elif len(qmp.pressed()) == answer_press:
                    for k in range(qmp.shots, copy_seconds):
                        qmp.frames[k] = progress(k, 1)
            now += 0.25
        return s, qmp, final_at

    def test_wizard_keeps_presses_for_the_page_after_a_long_progress_window(self):
        """fx-instwin32 (acc-installer-wise32, image 97a4e40b2c9a5805): the
        copy phase of Python 2.2 lasted 874 guest seconds; the wizard pressed
        Enter on "Installing" every 12 s (rule small: only the bar changed),
        32 of its 40 presses were gone 390 s into it and "Installation
        Completed!" waited for Finish until the step's 1200 s ran out. With
        small_backoff the unanswered presses are spaced out and the final
        page is confirmed; the budget and the awaited record are the same."""
        import installer_cases
        suite = {c['id']: c for c in installer_cases.build()['cases']}
        step = next(x for x in suite['acc-installer-wise32']['steps'] if x.get('name') == 'installer-exit')
        wizard = step['wizard']
        self.assertEqual((wizard['max'], wizard['idle'], step['timeout']), (40, 4, 1200))       # nothing loosened
        self.assertEqual(step['wait'], r'^\[win32\] exit pid=<<inst>> code=00000000 reason=normal ')
        self.assertEqual(step['fail'], [r'^\[win32\] exit pid=<<inst>> code=(?!00000000 )', r'^\[win32\] crash pid=<<inst>> '])
        self.assertTrue(step.get('required', True))
        s, qmp, final_at = self.progress_run(wizard, 700)
        self.assertTrue(s.done, s.state[1].get('wizard_wait'))
        log = s.state[1]['wizard']
        on_progress = [e for e in log if 'app=Installing' in e['focus']]
        self.assertTrue(all(e['rule'] == 'small' for e in on_progress))
        gaps = [round(b['t'] - a['t']) for a, b in zip(on_progress, on_progress[1:])]
        # focus_stable (12 s) three times, then 2, 4, 8 and at most 16 times it; a poll is 1 s.
        self.assertEqual(wizard['small_backoff'], 16)
        self.assertEqual(gaps[:6], [12, 12, 24, 48, 96, 192])
        self.assertTrue(all(g == 192 for g in gaps[6:]), gaps)
        self.assertEqual([e.get('backoff') for e in on_progress[:7]], [None, None, None, 2, 4, 8, 16])
        self.assertLess(len(on_progress), 10)
        last = log[-1]
        self.assertIn('window=9', last['focus'])
        self.assertLess(last['t'] - final_at, 8)             # the new page is not held back by the old window's spacing
        self.assertEqual(len(qmp.pressed()), len(on_progress) + 1)
        self.assertGreater(s.state[1]['wizard_wait']['blocked']['unanswered presses back off'], 400)
        # The same run without it: the presses are used up on the progress
        # window and Finish is never pressed (the failure of the directive).
        plain = {k: v for k, v in wizard.items() if k != 'small_backoff'}
        s, qmp, final_at = self.progress_run(plain, 700)
        self.assertFalse(s.done)
        self.assertEqual(len(qmp.pressed()), 40)
        self.assertTrue(all('app=Installing' in e['focus'] for e in s.state[1]['wizard']))
        self.assertEqual(s.state[1]['wizard_wait']['last_block']['reason'], 'presses used up')
        self.assertIn('window=9', s.state[1]['wizard_wait']['last_focus'])

    def test_wizard_backoff_starts_again_when_the_window_answers(self):
        """A change larger than small_px right after a press (the next page
        of the same window) is an answer: the small rule is back at
        focus_stable, so pages with a caret are pressed as before
        fx-instwin32. A larger change nobody asked for (the progress window
        repainting more than its bar) is not: it does not buy three more
        presses 12 s apart, or a long copy would use the presses up again."""
        import installer_cases
        wizard = installer_cases.wizard()
        s, qmp, final_at = self.progress_run(wizard, 400, answer_press=5)
        self.assertTrue(s.done, s.state[1].get('wizard_wait'))
        on_progress = [e for e in s.state[1]['wizard'] if 'app=Installing' in e['focus']]
        gaps = [round(b['t'] - a['t']) for a, b in zip(on_progress, on_progress[1:])]
        self.assertEqual(gaps[:4], [12, 12, 24, 48])              # presses 1..5, the fifth is answered
        # focus_stable again after the answer (one poll later), three times, before it doubles.
        # The first caret picture on the new page is also new, so this
        # lane's new-picture rule adds one poll after staging's page change.
        self.assertEqual(gaps[4:8], [14, 12, 12, 24])
        self.assertEqual([e.get('backoff') for e in on_progress[3:9]], [2, 4, None, None, None, 2])
        # Unasked repaints every 90 s for 900 s: five presses in all on the
        # progress window (12, 24, 36, 60 s and one more 48 s after a
        # repaint), then none while the window never stays 96 s without
        # one; the final page is confirmed at once all the same.
        s, qmp, final_at = self.progress_run(wizard, 900, repaint_every=90)
        self.assertTrue(s.done, s.state[1].get('wizard_wait'))
        on_progress = [e for e in s.state[1]['wizard'] if 'app=Installing' in e['focus']]
        self.assertEqual(len(on_progress), 5)
        self.assertEqual([e.get('backoff') for e in on_progress], [None, None, None, 2, 4])
        self.assertLess(s.state[1]['wizard'][-1]['t'] - final_at, 8)
        self.assertGreaterEqual(s.state[1]['wizard_wait']['large_changes'], 9)
        for value in (1, 65, 2.0, True):
            with self.subTest(small_backoff=value), self.assertRaises(res.Refusal):
                acceptance.validate_case(self.caret_case(small_backoff=value))
        with self.assertRaises(res.Refusal) as caught:
            acceptance.validate_case(self.page_case({**self.quake3_wizard(), 'small_backoff': 8}))
        self.assertIn('without pages', str(caught.exception))

    def test_wizard_refuses_enter_on_a_cancel_only_dialog(self):
        """A quiet extraction dialog is still work, even if its bar stalls.
        Match the process and caption: Win32 HWNDs are not desktop IDs."""
        ui = '[win32] ui pid=%d hwnd=0000004a api=CreateDialog title="%s" text="Extracting" buttons=%08x result=%s'
        for pid, title, buttons, result, blocked in (
                (12, 'Extracting', 4, 'pending', True),
                (13, 'Extracting', 4, 'pending', False),
                (12, 'Other dialog', 4, 'pending', False),
                (12, 'Extracting', 6, 'pending', False),
                (12, 'Extracting', 4, '0', False)):
            with self.subTest(pid=pid, title=title, buttons=buttons, result=result):
                s, qmp = self.session(self.caret_case(), frames=[ppm((10, 10, 10))], on_key={'ret': ['done']})
                lines = [(0.0, self.PROGRESS_START), (0.2, ui % (pid, title, buttons, result)),
                         (0.5, D + ' focus pid=12 window=9 titled=1 internal=0 app=Extracting')]
                drive(s, qmp, until=30, lines=lines)
                self.assertEqual(qmp.pressed(), [] if blocked else ['ret'], s.state)
                if blocked:
                    self.assertEqual(s.state[1]['wizard_wait']['last_block']['reason'], 'only Cancel button')
                    self.assertEqual(s.ctx['wizard']['presses'], 0)
        # The actual Jazz2 records: a 32-byte UI title, a 24-byte focus token,
        # and HWND 0x4a versus desktop window 9.
        s, qmp = self.session(self.caret_case(), frames=[ppm((10, 10, 10))])
        drive(s, qmp, until=30, lines=[(0.0, self.PROGRESS_START),
              (0.2, ui % (12, 'Estrazione di Jazz Jackrabbit 2 ', 4, 'pending')),
              (0.5, D + ' focus pid=12 window=9 titled=1 internal=0 app=Estrazione_di_Jazz_Jackr')])
        self.assertEqual(qmp.pressed(), [], s.state)
        self.assertEqual(s.state[1]['wizard_wait']['last_block']['reason'], 'only Cancel button')
        # A later result retires the guard, including when HWND is reused.
        s, qmp = self.session(self.caret_case(), frames=[ppm((10, 10, 10))], on_key={'ret': ['done']})
        drive(s, qmp, until=30, lines=[(0.0, self.PROGRESS_START),
              (0.2, ui % (12, 'Extracting', 4, 'pending')),
              (0.5, D + ' focus pid=12 window=9 titled=1 internal=0 app=Extracting'),
              (15.0, ui % (12, 'Extracting', 4, '0')),
              (15.1, ui % (12, 'Extracting', 2, 'pending'))])
        self.assertTrue(s.done, s.state)
        self.assertGreaterEqual(s.state[1]['wizard'][0]['t'], 15)

    def test_page_wizard_refuses_enter_on_a_cancel_only_dialog(self):
        wizard = self.quake3_wizard()
        s, qmp = self.session(self.page_case(wizard), frames=[ppm((10, 10, 10))])
        drive(s, qmp, until=30, lines=[(0.0, self.PROGRESS_START),
              (0.2, '[win32] ui pid=12 hwnd=0000004a api=CreateDialog title="Welcome" text="" buttons=00000004 result=pending'),
              (0.4, D + ' window pid=12 window=9 owner=1 modal=1 state=shown title=Welcome'),
              (0.5, D + ' focus pid=12 window=9 titled=1 internal=0 app=Welcome')])
        self.assertEqual(qmp.pressed(), [], s.state)
        self.assertEqual(s.state[1]['wizard_wait']['last_block']['reason'], 'only Cancel button')

    def test_wizard_records_why_it_did_not_press(self):
        """fx-idlework (acc-installers inno2, 2026-11-20): the step timed out
        with no wizard entry at all; result.json now says whether the screen
        never settled or the focus never matched."""
        frames = [ppm((k % 250, 0, 0)) for k in range(300)]      # the whole work area changes every poll
        s, qmp = self.session(self.caret_case(), frames=frames)
        lines = [(0.0, '[win32] start pid=12 exe=C:\\SETUP.EXE pe=1:2 shims='), (0.5, D + ' focus pid=12 window=4 titled=1 internal=0 app=Setup')]
        drive(s, qmp, until=200, lines=lines)
        self.assertTrue(s.failed)
        wait = s.state[1]['wizard_wait']
        self.assertGreater(wait['large_changes'], 100)
        self.assertEqual(wait['small_changes'], 0)
        self.assertEqual(wait['last_block']['reason'], 'screen not still')
        self.assertIn('pid=12', wait['last_focus'])
        # A still screen whose focus belongs to another program.
        s, qmp = self.session(self.caret_case(), frames=[ppm((10, 10, 10))])
        lines = [(0.0, '[win32] start pid=12 exe=C:\\SETUP.EXE pe=1:2 shims='), (0.5, D + ' focus pid=10 window=1 titled=1 internal=0 app=welcome')]
        drive(s, qmp, until=200, lines=lines)
        self.assertTrue(s.failed)
        self.assertEqual(qmp.pressed(), [])
        wait = s.state[1]['wizard_wait']
        self.assertEqual(wait['last_block']['reason'], 'focus not matched')
        self.assertGreater(wait['still_max_s'], 100)
        self.assertIn('app=welcome', wait['last_focus'])

    def test_installer_autoplay_prompt_is_brought_forward_before_esc(self):
        """fx-idlework: acc-installers inno2/inno3 (2026-11-20) pressed Esc
        while the AutoPlay prompt was behind the logon Welcome window, so the
        key reached Welcome and the prompt stayed open. The generated steps
        bring it forward (Alt+Tab) and press Esc only afterwards; a prompt
        that holds the focus is not switched away from."""
        import installer_cases
        steps = installer_cases.insert_steps('inst')
        self.assertEqual([s['name'] for s in steps], ['media-insert', 'media-mount', 'media-autoplay', 'autoplay-front', 'autoplay-close'])
        self.assertNotIn('actions', steps[2])
        front = steps[3]
        self.assertEqual(front['fallback']['actions'], [{'keys': 'alt+tab'}])
        prompt_focus = D + ' focus pid=0 window=7 titled=1 internal=6 app=AutoPlay'
        self.assertRegex(prompt_focus, front['wait'])
        self.assertNotRegex(D + ' focus pid=10 window=1 titled=1 internal=0 app=welcome', front['wait'])
        self.assertEqual(steps[4]['actions'], [{'keys': 'esc'}])
        # The enum value the pattern names.
        header = (ROOT / 'apps/desktop/shell.h').read_text()
        kinds = re.search(r'enum \{ (DESK_INTERNAL_NONE,[^}]*)\}', header).group(1)
        names = [k.split('/*')[0].strip() for k in re.sub(r'/\*.*?\*/', '', kinds).split(',')]
        self.assertEqual(names.index('DESK_INTERNAL_AUTOPLAY'), installer_cases.AUTOPLAY_INTERNAL)
        probe = (0.0, D + ' autoplay probe drive=D entries=1 run_kind=0 music=0 pictures=0 result=0')
        for behind in (True, False):
            with self.subTest(behind=behind):
                c = case(steps=[{k: v for k, v in s.items()} for s in steps[2:]])
                s, qmp = self.session(c, on_key={'alt#1': [prompt_focus]} if behind else None)
                lines = [probe] + ([] if behind else [(0.2, D + ' autoplay prompt drive=D default=0'), (0.3, prompt_focus)])
                drive(s, qmp, until=40, lines=lines)
                self.assertTrue(s.done, s.state)
                self.assertEqual(qmp.pressed(), ['alt', 'tab', 'esc'] if behind else ['esc'])
                self.assertEqual(s.state[1]['status'], 'pass')
                self.assertEqual(bool(s.state[1].get('fallback_used')), behind)

    def test_screen_settle_small_changes_keep_the_interval(self):
        """fx-idlework2: Win+R opens Run, whose focused edit blinks its caret
        every 530 ms: a plain `stable` 1.5 s ended only at the 30 s timeout.
        With `small_px` the caret's 2x16 box neither restarts the interval nor
        counts as the change the step waits for."""
        dialog = lambda on: self.caret_frame(on, colour=(90, 90, 200))
        frames = [ppm((200, 200, 200))] * 2 + [dialog(k % 2 == 0) for k in range(200)]
        for small, settled in ((None, 'timeout'), (16384, 'stable')):
            with self.subTest(small=small):
                settle = {'changed': True, 'stable': 1.5, 'timeout': 30, **({'small_px': small} if small else {})}
                steps = [{'name': 'open', 'actions': [{'keys': 'meta_l+r'}], 'screen_settle': settle},
                         {'name': 'typed', 'actions': [{'text': 'ab'}]}]
                s, qmp = self.session(case(steps=steps), frames=frames)
                end = drive(s, qmp, until=60)
                self.assertTrue(s.done, s.state)
                self.assertEqual(s.state[0]['screen_settle'], settled)
                if small:
                    self.assertLess(end, 8)
                    self.assertGreater(s.state[0]['small_changes'], 1)
                else:
                    self.assertGreaterEqual(end, 30)
        # A caret toggle alone is not the awaited change (the dialog never opened).
        steps = [{'name': 'open', 'actions': [{'keys': 'meta_l+r'}],
                  'screen_settle': {'changed': True, 'stable': 1.5, 'timeout': 10, 'small_px': 16384}}]
        s, qmp = self.session(case(steps=steps), frames=[self.caret_frame(k % 2 == 0) for k in range(200)])
        drive(s, qmp, until=30)
        self.assertEqual(s.state[0]['screen_settle'], 'timeout')
        for bad in (0, -1, 1.5, 1 << 21, '16384'):
            with self.subTest(bad=bad), self.assertRaises(res.Refusal) as caught:
                acceptance.validate_case(case(steps=[{'name': 'open', 'actions': [{'keys': 'meta_l+r'}],
                                                      'screen_settle': {'stable': 1, 'small_px': bad}}]))
            self.assertIn('small_px', str(caught.exception))

    def test_suites_bring_autoplay_forward_and_settle_over_a_caret(self):
        """fx-idlework2: acc-hl, acc-worms and acc-t23 meet the AutoPlay prompt
        as acc-installers does (fx-idlework): the probe, then the prompt's
        focus (Alt+Tab when it opened behind Welcome), then its key; no step
        presses a key on the prompt line itself. Every Run dialog and every
        installer page the suites pace by the screen tolerates a caret."""
        import installer_cases
        focus = D + ' focus pid=0 window=7 titled=1 internal=%d app=AutoPlay' % installer_cases.AUTOPLAY_INTERNAL
        seen = {}
        for suite in ('acc-hl', 'acc-worms', 'acc-t23', 'acc-installers'):
            raw = json.loads((ROOT / 'tests/suites' / (suite + '.json')).read_text())
            for c in raw['cases']:
                steps = c.get('steps', [])
                if not steps:
                    continue
                acceptance.validate_case(c)
                for i, step in enumerate(steps):
                    waits = step.get('wait') if isinstance(step.get('wait'), list) else [step.get('wait') or '']
                    if any('autoplay prompt' in w for w in waits):
                        self.assertNotIn('actions', step, (suite, c['id'], step['name']))
                    if any('autoplay probe' in w for w in waits) and steps[i + 1:i + 2] and \
                            steps[i + 1].get('name', '').endswith('autoplay-front'):
                        front, close = steps[i + 1], steps[i + 2]
                        self.assertRegex(focus, front['wait'])
                        self.assertNotRegex(D + ' focus pid=10 window=1 titled=1 internal=0 app=welcome', front['wait'])
                        self.assertEqual(front['fallback']['actions'], [{'keys': 'alt+tab'}])
                        self.assertTrue(close['name'].endswith('autoplay-close') and close['actions'])
                        self.assertNotIn('actions', step)
                        seen[suite] = seen.get(suite, 0) + 1
                    settle = step.get('screen_settle')
                    # The DOS installer replays are the generated recipe of dos_games.py (dos_calibrate.bootstrap).
                    if settle and 'dos_install' not in c and any(a.get('keys') == 'meta_l+r' for a in step.get('actions', [])):
                        self.assertEqual(settle.get('small_px'), 16384, (suite, c['id'], step['name']))
                    if suite in ('acc-hl', 'acc-worms') and settle and step.get('check') == 'engine':
                        # Installer pages pace by the screen; the copy waits on its progress
                        # bar, whose small changes must keep it waiting.
                        self.assertEqual('small_px' in settle, step['name'] != 'copy-wait', (suite, step['name']))
        # fx-betacases: acc-t23's fifth CD case is acc-win16-install.
        self.assertEqual(seen, {'acc-hl': 3, 'acc-worms': 2, 'acc-t23': 5, 'acc-installers': 46})
        # acc-hl's install case through the runner: prompt behind Welcome, then in front.
        raw = json.loads((ROOT / 'tests/suites/acc-hl.json').read_text())
        steps = raw['cases'][0]['steps']
        names = [s.get('name') for s in steps]
        start = names.index('hl-autoplay')
        self.assertEqual(names[start:start + 3], ['hl-autoplay', 'hl-autoplay-front', 'hl-autoplay-close'])
        probe = (0.0, D + ' autoplay probe drive=D entries=4 run_kind=1 music=0 pictures=0 result=0')
        for behind in (True, False):
            with self.subTest(behind=behind):
                c = case(steps=[dict(s) for s in steps[start:start + 3]])
                s, qmp = self.session(c, on_key={'alt#1': [focus]} if behind else None)
                lines = [probe] + ([] if behind else [(0.2, focus), (0.3, D + ' autoplay prompt drive=D default=0')])
                drive(s, qmp, until=40, lines=lines)
                self.assertTrue(s.done, s.state)
                self.assertEqual(qmp.pressed(), ['alt', 'tab', 'esc'] if behind else ['esc'])
                self.assertEqual(bool(s.state[1].get('fallback_used')), behind)

    def test_hl_install_answers_the_post_copy_pages_by_their_buttons(self):
        """fx-gamesquit (acc-hl 5ceebbb2): after the copy the IS5 engine shows
        an OK-only MessageBox (DirectX is current), then the optional
        components page. OK gets Enter (N is no key of an OK box), the
        components page gets Enter (Avanti), no N is pressed, and the case
        waits for the engine's exit before it shuts down. fx-hlfinish (acc-hl
        79aafa7d): the engine then shows its finish page "Installazione
        completa" and waits, as SdFinish does on Windows 98; Enter = Fine with
        the default answers starts hl.exe and ends the engine. Both install
        cases cancel that first run at its CD-key prompt."""
        raw = json.loads((ROOT / 'tests/suites/acc-hl.json').read_text())
        # The 79aafa7d serial record of the finish page (serial 25845).
        page = ('[win32] ui pid=16 hwnd=00000073 api=CreateDialog title="Installazione completa" text="L\'installazione '
                'di Half-Life sul computer in dotazione   terminata." buttons=80001002 result=pending')
        for c in raw['cases'][:2]:
            names = [x.get('name') for x in c['steps']]
            self.assertNotIn('post-1', names, c['id'])
            at = names.index('post-info')
            self.assertEqual(names[at:at + 5], ['post-info', 'post-question', 'post-components', 'finish', 'engine-exit'], c['id'])
            self.assertEqual(names[at + 5:at + 8], ['hl-setup-launch', 'hl-setup-key', 'hl-setup-exit'], c['id'])
            self.assertLess(at + 7, names.index('w-shutdown'), c['id'])
            finish = c['steps'][at + 3]
            self.assertRegex(page, finish['wait'].replace('<<engine>>', '16'))
            self.assertEqual(finish['actions'][-1], {'keys': 'ret'})
            exit_step = c['steps'][at + 4]
            self.assertNotIn('required', exit_step)
            self.assertEqual(exit_step['fallback']['actions'][-1], {'keys': 'ret'})
            self.assertEqual(c['steps'][at + 6]['actions'], [{'keys': 'esc'}])
        steps = raw['cases'][0]['steps']
        names = [x.get('name') for x in steps]
        start = names.index('engine-start')
        chosen = [dict(steps[start])] + [dict(x) for x in steps[names.index('post-info'):names.index('hl-setup-exit') + 1]]
        for x in chosen:
            x.pop('screen_settle', None)
        E = '[win32] ui pid=13 hwnd=%s api=%s title="%s" text="%s" buttons=%s result=%s'
        lines = [(0.1, '[win32] start pid=13 exe=C:\\WINDOWS\\TEMP\\_INS0432._MP pe=1:2 shims= tick_ms=1'),
                 (1.0, E % ('0000005a', 'MessageBox', 'Informazioni', ' Il programma di setup ha rintracciato', '00000002', 'pending'))]
        s, qmp = self.session(case(steps=chosen, timeout=3000))
        def answered(keys):
            if keys == ['ret'] and len(sent) == 1:
                # OK closes the box and the components page opens.
                return [(E % ('0000005a', 'MessageBox', 'Informazioni', 'x', '00000002', '1')),
                        (E % ('0000005e', 'CreateDialog', 'Selezione componenti', 'Per favore', '80001202', 'pending'))]
            if keys == ['ret'] and len(sent) == 2:
                # Avanti: the components page goes, the finish page waits.
                return [(E % ('0000005e', 'CreateDialog', 'Selezione componenti', 'Per favore', '80001202', '0')),
                        (E % ('00000073', 'CreateDialog', 'Installazione completa', 'L installazione', '80001002', 'pending'))]
            if keys == ['ret'] and len(sent) == 3:
                # Fine: hl.exe starts, the engine ends, hl.exe asks for its key.
                return [(E % ('00000073', 'CreateDialog', 'Installazione completa', 'L installazione', '80001002', '0')),
                        '[win32] start pid=14 exe=C:\\SIERRA\\Half-Life\\hl.exe pe=1:2 shims= tick_ms=2',
                        '[win32] exit pid=13 code=00000000 reason=normal peak_commit=1 peak_handles=1 threads=1',
                        '[win32] ui pid=14 hwnd=00000085 api=CreateDialog title="" text="Static" buttons=00000006 result=pending']
            if keys == ['esc']:
                return ['[win32] exit pid=14 code=00000000 reason=normal peak_commit=1 peak_handles=1 threads=1']
            return []
        sent = []
        send = qmp.input_events
        def input_events(events):
            send(events)
            down = [e['data']['key']['data'] for e in events if e['data']['down']]
            if down:
                sent.append(down)
                for text in answered(down):
                    s.parser.feed(text.encode() + b'\n')
        qmp.input_events = input_events
        drive(s, qmp, until=600, lines=lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), ['ret', 'ret', 'ret', 'esc'])
        status = {r.get('name'): r.get('status') for r in s.state}
        self.assertEqual([status[n] for n in ('post-info', 'post-components', 'finish', 'engine-exit', 'hl-setup-launch',
                                               'hl-setup-key', 'hl-setup-exit')], ['pass'] * 7)
        self.assertFalse(any(r.get('fallback_used') for r in s.state))

    def test_screen_settle_waits_for_a_change_then_stillness(self):
        steps = [{'name': 'open', 'actions': [{'keys': 'meta_l+r'}], 'screen_settle': {'changed': True, 'stable': 1.5, 'timeout': 30}},
                 {'name': 'typed', 'actions': [{'text': 'ab'}]}]
        frames = [ppm((1, 1, 1))] * 3 + [ppm((2, 2, 2))] * 2 + [ppm((3, 3, 3))]
        s, qmp = self.session(case(steps=steps), frames=frames)
        end = drive(s, qmp, until=30)
        self.assertTrue(s.done)
        self.assertEqual(s.state[0]['screen_settle'], 'stable')
        self.assertEqual(qmp.pressed(), ['meta_l', 'r', 'a', 'b'])
        self.assertLess(end, 10)
        self.assertEqual(s.state[1]['stimuli'], [{'t': s.state[1]['stimuli'][0]['t'], 'typed': 2}])

    def test_windows_assertions_figures_and_perf(self):
        perf = '[dosvm] perf vm=1 gen=3 exits=%d gp=1 pf=2 db=0 timer=5 other=0 pm=0 busy_pm=%d idle_2f=0 idle_28=0 idle_16=0 idle_hlt=0'
        steps = [{'name': 'graphics', 'wait': ['^\\[dosvm-window\\] video vm=(?P<g_vm>\\d+) gen=(?P<g_gen>\\d+) vbe=0 width=320 height=200 text=0$',
                                              '^\\[dosvm\\] perf vm=<<g_vm>> gen=<<g_gen>> exits=[1-9]\\d* ']},
                 {'name': 'exit', 'wait': '^end$'}, {'name': 'later', 'wait': '^later$', 'timeout': 1, 'required': False},
                 {'name': 'never', 'requires': ['later']}]
        c = case(steps=steps,
                 assertions=[{'name': 'mode', 'pattern': '^\\[dosvm-window\\] video vm=<<g_vm>> gen=<<g_gen>> vbe=0 width=320 ',
                              'from': 'graphics', 'to': 'exit', 'min': 1, 'max': 1},
                             {'name': 'skipped-window', 'pattern': '^x', 'from': 'never', 'max': 0}],
                 figures=[{'name': 'perf', 'pattern': '^\\[dosvm\\] perf(?:_port|_cost)? vm=<<g_vm>> ', 'from': 'graphics', 'to': 'exit',
                           'reducer': 'dosvm_perf'}])
        s, qmp = self.session(c)
        lines = ['[dosvm-window] video vm=1 gen=3 vbe=0 width=720 height=400 text=1', perf % (0, 0),
                 '[dosvm-window] video vm=1 gen=3 vbe=0 width=320 height=200 text=0', perf % (900, 950),
                 '[dosvm] perf_port vm=1 port=03da exits=500 us=700', '[dosvm] perf_cost vm=1 cause=vga_io exits=500 us=900',
                 perf % (1100, 990), 'end', perf % (5, 10)]
        drive(s, qmp, lines=[(i * 0.1, line) for i, line in enumerate(lines)], until=10)
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        figure = summary['figures']['perf']
        self.assertEqual((figure['samples'], figure['exits_median'], figure['busy_pm_max']), (3, 900, 990))
        self.assertEqual(figure['top_ports'], [{'port': '03da', 'exits': 500, 'us': 700}])
        self.assertEqual(figure['top_costs'], [{'cause': 'vga_io', 'exits': 500, 'us': 900}])
        self.assertEqual([a['status'] for a in summary['assertions']], ['pass', 'not_run'])
        self.assertEqual(result['outcome'], 'pass')

    def test_pending_case_is_not_run(self):
        s, _ = self.session(case(pending={'directive': 'fx-is5boot', 'requires': ['no/such/file'], 'reason': 'later'}))
        with self.assertRaises(EvidenceNotRun) as caught:
            s.precheck()
        self.assertIn('pending fx-is5boot: later (missing no/such/file)', str(caught.exception))

    @unittest.skipUnless(HAVE_XORRISO, 'xorriso required')
    def test_media_placeholders_and_qmp_media_actions(self):
        c = case(devices={'optical': 'empty'},
                 media={'std': {'generator': 'xorriso', 'level': 3, 'label': 'CIUKI_STD'},
                        'vs0': {'generator': 'xorriso', 'level': 3, 'volume_sequence': 0}},
                 steps=[{'name': 'insert', 'actions': [{'media': {'insert': 'vs0'}}]},
                        {'name': 'listed', 'wait': '^probe entries=<<media_vs0_root>>$'},
                        {'name': 'eject', 'actions': [{'media': {'eject': True}}]}])
        s, qmp = self.session(c)
        prepared = s.prepare()
        self.assertEqual([m['name'] for m in prepared], ['std', 'vs0'])
        self.assertEqual(prepared[1]['volume_sequence'], 0)
        self.assertEqual(s.vars['media_vs0_root'], str(len(prepared[1]['root_entries'])))
        self.assertEqual(prepared[1]['root_entries'], ['/DATA', '/LONG_DIRECTORY', '/README.TXT'])
        drive(s, qmp, lines=[(0.5, 'probe entries=3')])
        self.assertTrue(s.done)
        media = [c for c in qmp.commands if c[0] in ('blockdev-change-medium', 'eject')]
        self.assertEqual(media[0], ('blockdev-change-medium', {'device': 'ciuki-optical', 'filename': prepared[1]['path'],
                                                               'format': 'raw', 'read-only-mode': 'read-only'}))
        self.assertEqual(media[1], ('eject', {'device': 'ciuki-optical', 'force': True}))
        self.assertEqual(s.media_unchanged(), [])
        Path(prepared[0]['path']).write_bytes(b'changed')
        self.assertEqual(s.media_unchanged(), ['std'])


FAKE_KEY = 'K7Q2-81WX-5PZ3-09MN'   # fx-hlacc3: a made-up value, never a real key


class PathConditionTests(Base):
    """fx-d3dsav round 7: `when` skips the steps of the program path a run did
    not take; `since` an earlier step searches from that step's window."""
    STEPS = [{'name': 'program', 'check': 'launch', 'wait': '^start$'},
             {'name': 'device', 'check': 'render', 'wait': '^(?P<route>device|fallback) ready$'},
             {'name': 'gamma', 'check': 'render', 'wait': '^gamma$', 'timeout': 5, 'when': {'route': '^device$'}},
             {'name': 'outcome', 'check': 'render', 'wait': '^RESULT (?P<path>hardware|fallback)$', 'timeout': 5,
              'since': 'program'}]

    def run_lines(self, steps, rows, until=20):
        s, qmp = self.session(case(steps=copy.deepcopy(steps)))
        drive(s, qmp, until=until, lines=[(0.0, row) for row in rows])
        return s

    def test_when_skips_the_other_path_and_counts_nothing(self):
        s = self.run_lines(self.STEPS, ['start', 'fallback ready', 'RESULT fallback'])
        self.assertTrue(s.done, s.state)
        self.assertEqual([r['status'] for r in s.state], ['pass', 'pass', 'skipped', 'pass'])
        self.assertEqual(s.state[2]['reason'], 'when route=fallback does not match ^device$')
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual(summary['checks']['render'], {'status': 'pass', 'items': 2})   # the skipped step is not counted
        # The hardware path runs the step and needs its record.
        s = self.run_lines(self.STEPS, ['start', 'device ready', 'gamma', 'RESULT hardware'])
        self.assertEqual([r['status'] for r in s.state], ['pass'] * 4)
        s = self.run_lines(self.STEPS, ['start', 'device ready', 'RESULT hardware'])
        self.assertIn('step gamma: timeout', s.failed)

    def test_when_on_a_variable_never_captured_does_not_run(self):
        steps = copy.deepcopy(self.STEPS)
        steps[1].update(timeout=1, on_fail='continue')
        s = self.run_lines(steps, ['start', 'RESULT fallback'])
        self.assertEqual([r['status'] for r in s.state], ['pass', 'fail', 'not_run', 'pass'])
        self.assertEqual(s.state[2]['reason'], 'when <<route>> was never captured')

    def test_since_an_earlier_step_finds_a_line_another_step_consumed(self):
        # The e50fc996 model: an alternative of an earlier step matched the
        # RESULT line, so a cursor search after it waits until its timeout.
        greedy = [{'name': 'program', 'wait': '^start$'}, {'name': 'device', 'wait': '^fallback ready$'},
                  {'name': 'gamma', 'wait': '^(gamma|RESULT fallback)$'},
                  {'name': 'outcome', 'wait': '^RESULT fallback$', 'timeout': 5}]
        rows = ['start', 'fallback ready', 'RESULT fallback']
        s = self.run_lines(greedy, rows)
        self.assertIn('step outcome: timeout', s.failed)
        greedy[3]['since'] = 'program'
        s = self.run_lines(greedy, rows)
        self.assertTrue(s.done, s.state)
        self.assertEqual([r['status'] for r in s.state], ['pass'] * 4)
        self.assertEqual(s.state[3]['first_line'], s.state[0]['first_line'])
        # The window is the named step's (from the line after the previous
        # step's match), not the case's: an earlier match is not taken.
        launched = [{'name': 'launch', 'wait': '^launch$'}, *greedy]
        s = self.run_lines(launched, ['RESULT fallback', 'launch', 'start', 'fallback ready', 'gamma'])
        self.assertIn('step outcome: timeout', s.failed)
        self.assertEqual(s.state[4]['first_line'], 2)
        # The keywords keep their meaning.
        self.assertEqual(acceptance.SINCE, ('cursor', 'boot', 'case'))

    def test_validation_of_when_and_since(self):
        acceptance.validate_case(case(steps=copy.deepcopy(self.STEPS)))
        def with_step(index, **fields):
            steps = copy.deepcopy(self.STEPS)
            steps[index].update(fields)
            return case(steps=steps)
        bad = [with_step(2, when={'path': '^hardware$'}),          # captured only by a later step
               with_step(2, when={'nope': '^device$'}),            # never captured
               with_step(2, when={'route': 'device'}),             # not line-anchored
               with_step(2, when={'route': '^<<route>>$'}),        # no placeholders
               with_step(2, when={'route': '^(device$'}),          # invalid pattern
               with_step(2, when={}), with_step(2, when=['route']),
               with_step(0, since='outcome'),                      # a later step
               with_step(3, since='outcome'),                      # itself
               with_step(3, since='nowhere'), with_step(3, since=['program'])]
        for index, c in enumerate(bad):
            with self.subTest(index=index), self.assertRaises(res.Refusal):
                acceptance.validate_case(c)


class D3dsavSuiteTests(Base):
    """fx-d3dsav round 7: tests/suites/acc-d3dsav.json replayed over the
    program's records. QEMU (GL provider refused) records are those of the
    runs on image aa926f0b: 48fc5683 (d3d7, pass), e50fc996 (d3d8: outcome
    timed out after the gamma step took the RESULT line) and 86b11673 (d3d8
    windowed, pass); the Savage path's are the records tests/win32/d3d/d3dsav.c
    writes on a HAL device."""
    START = r'[win32] start pid=12 exe=C:\System\Win32\Fixtures\d3dsav.exe pe=00000000:0000a000 shims= tick_ms=53096'
    # fx-d3dsav round 13 (merge with fx-wormsdd): no load-time classification
    # records any more; the program's QueryInterface(IID_IDirect3D7) records
    # the request. fx-d3dctx: fx-d3dquery round 2 (9fefc6aa5) removed that
    # record and Wine's provider-choice record with the QueryInterface
    # handover; the authored DirectDraw writes both again (direct3d.c
    # dd_direct3d_query, provider.c dd_provider_open), the choice from
    # ddraw.dll. The QEMU rows below are the records of the QEMU runs
    # a12a86a4 (d3d7), 56a480b5 (d3d7-2d) and 0d5bfb73 (d3d7-retarget) of
    # image a2a28c938ca2fdfd (6ee6fa421) with those two records added where
    # the fixed code writes them (BASE_A12A86A4 below is the d3d7 run as it was).
    REQUESTED = ['[win32] load check=direct3d:requested module=ddraw.dll pid=12 tid=36']
    REFUSED = '[win32] load check=direct3d:authored-fallback-gl-refused module=ddraw.dll pid=12 tid=36'
    NO_HAL = '[win32] load check=direct3d:create-device-no-hal module=ddraw.dll pid=12 tid=36'
    QEMU = {
        'acc-d3dsav-d3d7': ['[user 71] [d3dsav] start api=7 frames=120 windowed=0', '[user 71] [d3dsav] watchdog ms=180000',
                            REFUSED, NO_HAL,
                            '[user 71] [d3dsav] path=fallback api=7 reason=no-hal-device createdevice=8007000e',
                            '[user 71] [d3dsav] RESULT pass path=fallback api=7'],
        # fx-d3dctx: "7 60 2" on the authored fallback (run 56a480b5): DirectDraw 2D at the normal level.
        'acc-d3dsav-d3d7-2d': ['[user 71] [d3dsav] start api=7 frames=60 windowed=0',
                               '[user 71] [d3dsav] normal2d requested api=7', '[user 71] [d3dsav] watchdog ms=150000',
                               REFUSED,
                               '[user 71] [d3dsav] normal2d path=fallback ddcaps2=00020800 judged=1',
                               '[user 71] [d3dsav] normal2d offscreen bits=32 masks=00ff0000,0000ff00,000000ff lock=0 blt=0 '
                               'stretch_fill=0',
                               '[user 71] [d3dsav] frame=60 total_ms=998',
                               '[user 71] [d3dsav] frames=60 ms=998 min_ms=1 max_ms=356 lost=0',
                               '[user 71] [d3dsav] normal2d primary samples=260 mismatches=0',
                               '[user 71] [d3dsav] normal2d window dc=1 samples=260 mismatches=0 judged=1',
                               '[user 71] [d3dsav] RESULT pass path=fallback api=7 mode=normal2d judged=1'],
        # fx-d3dsav round 12: "7 60 r" on the authored fallback (no HAL device: the retarget steps skip).
        'acc-d3dsav-d3d7-retarget': ['[user 71] [d3dsav] start api=7 frames=60 windowed=0',
                                     '[user 71] [d3dsav] retarget7 requested api=7', '[user 71] [d3dsav] watchdog ms=150000',
                                     REFUSED, NO_HAL,
                                     '[user 71] [d3dsav] path=fallback api=7 reason=no-hal-device createdevice=8007000e',
                                     '[user 71] [d3dsav] RESULT pass path=fallback api=7'],
        'acc-d3dsav-d3d8': ['[user 71] [d3dsav] start api=8 frames=120 windowed=0', '[user 71] [d3dsav] watchdog ms=180000',
                            '[win32] load check=direct3d8:no-hal-gl-refused module=d3d8.dll pid=12 tid=36',
                            '[user 71] [d3dsav] path=fallback api=8 reason=no-hal-device createdevice=8876086a',
                            '[user 71] [d3dsav] RESULT pass path=fallback api=8'],
        'acc-d3dsav-d3d8-windowed': ['[user 71] [d3dsav] start api=8 frames=120 windowed=1',
                                     '[user 71] [d3dsav] watchdog ms=180000',
                                     '[win32] load check=direct3d8:no-hal-gl-refused module=d3d8.dll pid=12 tid=36',
                                     '[user 71] [d3dsav] path=fallback api=8 reason=no-hal-device createdevice=8876086a',
                                     '[user 71] [d3dsav] RESULT pass path=fallback api=8'],
    }
    CASES = ['[user 71] [d3dsav] case=modulate validate=00000000 passes=1', '[user 71] [d3dsav] render thread=40 cases=1',
             '[user 71] [d3dsav] frames=120 ms=4000 min_ms=30 max_ms=40 fps_x10=300']
    SAVAGE = {
        'acc-d3dsav-d3d7': ['[user 71] [d3dsav] start api=7 frames=120 windowed=0',
                            '[win32] load check=direct3d:wined3d-gl module=ddraw.dll pid=12 tid=36',
                            '[user 71] [d3dsav] device api=7 ops=0000104f stages=2 textures=2 raster=00000000 '
                            'ddcaps2=a0080000 dxt1=1',
                            '[user 71] [d3dsav] device7 windowed=0 width=640 height=480', *CASES,
                            '[user 71] [d3dsav] RESULT pass path=hardware api=7 cases=1 windowed=0'],
        # fx-d3dsav round 12: the records d3dsav.c writes in "r" mode on a HAL device.
        'acc-d3dsav-d3d7-retarget': [
            '[user 71] [d3dsav] start api=7 frames=60 windowed=0', '[user 71] [d3dsav] retarget7 requested api=7',
            '[win32] load check=direct3d:wined3d-gl module=ddraw.dll pid=12 tid=36',
            '[user 71] [d3dsav] device api=7 ops=0000104f stages=2 textures=2 raster=00000000 ddcaps2=a0000000 dxt1=1',
            '[user 71] [d3dsav] device7 windowed=0 width=640 height=480',
            '[user 71] [d3dsav] case=modulate validate=00000000 passes=1',
            '[win32] load check=direct3d:primary-device-state-kept module=wineddraw.dll pid=12 tid=36',
            '[win32] load check=direct3d:primary-contents-kept module=wineddraw.dll pid=12 tid=36',
            '[user 71] [d3dsav] retarget7 primary ms=35 state rt=1 zenable=1 lighting=0 cull=1 fogcolor=00123456 '
            'viewport=640x480 depth=1 clear=00000000',
            '[user 71] [d3dsav] retarget7 contents texture_samples=64 texture_mismatches=0 blt_samples=64 '
            'blt_mismatches=0 sprite_samples=4096 sprite_mismatches=0',
            '[user 71] [d3dsav] retarget7 setrendertarget=00000000', '[user 71] [d3dsav] render thread=40 cases=1',
            '[user 71] [d3dsav] frames=60 ms=2000 min_ms=30 max_ms=40 fps_x10=300',
            '[user 71] [d3dsav] RESULT pass path=hardware api=7 cases=1 windowed=0 mode=retarget'],
        'acc-d3dsav-d3d8': ['[user 71] [d3dsav] start api=8 frames=120 windowed=0',
                            '[user 71] [d3dsav] device api=8 ops=0000104f stages=2 textures=2 raster=00000000 '
                            'caps2=a00a0000 dxt1=1', '[user 71] [d3dsav] device8 windowed=0',
                            '[user 71] [d3dsav] gamma=hardware readback=1 caps2=a00a0000', *CASES,
                            '[user 71] [d3dsav] RESULT pass path=hardware api=8 cases=1 windowed=0'],
        'acc-d3dsav-d3d8-windowed': ['[user 71] [d3dsav] start api=8 frames=120 windowed=1',
                                     '[user 71] [d3dsav] device api=8 ops=0000104f stages=2 textures=2 raster=00000000 '
                                     'caps2=a00a0000 dxt1=1', '[user 71] [d3dsav] device8 windowed=1',
                                     '[user 71] [d3dsav] gamma=unsupported caps2=a00a0000', *CASES,
                                     '[user 71] [d3dsav] RESULT pass path=hardware api=8 cases=1 windowed=1'],
    }

    @classmethod
    def setUpClass(cls):
        cls.cases = {c['id']: c for c in json.loads((ROOT / 'tests/suites/acc-d3dsav.json').read_text())['cases']}

    def replay(self, case_id, program, mutate=None, requested=True):
        c = copy.deepcopy(self.cases[case_id])
        if mutate:
            mutate(c)
        rows = [self.START, *(self.REQUESTED if case_id.startswith('acc-d3dsav-d3d7') and requested else []),
                *program]
        # Every record arrives in the batch after the Run command's Enter,
        # the worst case for steps whose alternatives overlap.
        s, qmp = self.session(c, frames=[desktop_frame()], on_key={'n': boot_lines(), 'ret': rows})
        drive(s, qmp, until=1300, step=0.5, lines=[(0.0, 'SELECT_READY')])
        return s

    def statuses(self, s):
        return {r['name']: r['status'] for r in s.state if not r['name'].startswith('b1-')}

    def test_cases_validate(self):
        for c in self.cases.values():
            acceptance.validate_case(c)

    def test_fallback_records_pass_and_skip_the_hardware_steps(self):
        for case_id, program in self.QEMU.items():
            with self.subTest(case=case_id):
                s = self.replay(case_id, program)
                self.assertIsNone(s.failed, s.state)
                self.assertTrue(s.done)
                states = self.statuses(s)
                self.assertEqual(states['outcome'], 'pass')
                self.assertEqual(s.vars['d3d_path'], 'fallback')
                if case_id == 'acc-d3dsav-d3d8':
                    self.assertEqual(states['gamma'], 'skipped')
                self.assertTrue(all(v in ('pass', 'skipped') for v in states.values()), states)

    # fx-d3dctx: the D3D7 records of run a12a86a4 as the base code wrote them
    # (serial.log lines 714-1281, the program's and DirectDraw's records):
    # the authored fallback as designed, but no request and no choice record.
    BASE_A12A86A4 = ['[user 71] [d3dsav] start api=7 frames=120 windowed=0', '[user 71] [d3dsav] watchdog ms=180000',
                     NO_HAL, '[user 71] [d3dsav] path=fallback api=7 reason=no-hal-device createdevice=8007000e',
                     '[user 71] [d3dsav] RESULT pass path=fallback api=7']

    def test_a12a86a4_failure_reproduced_without_the_process_records(self):
        """fx-d3dctx: the QEMU failure of acc-d3dsav-d3d7, -2d and -retarget on image a2a28c938ca2fdfd: the
        program passed on the authored fallback, the case timed out at its first selection step."""
        s = self.replay('acc-d3dsav-d3d7', self.BASE_A12A86A4, requested=False)
        self.assertIn('step direct3d-request: timeout after 60 s', s.failed)
        # The request record alone is not enough: the provider choice is the next step.
        s = self.replay('acc-d3dsav-d3d7', self.BASE_A12A86A4)
        self.assertIn('step provider-choice: timeout after 120 s', s.failed)
        # The choice written as Wine's DirectDraw wrote it before fx-d3dquery (module=wineddraw.dll) is not
        # the authored DirectDraw's record.
        program = [*self.BASE_A12A86A4[:2], self.REFUSED.replace('module=ddraw.dll', 'module=wineddraw.dll'),
                   *self.BASE_A12A86A4[2:]]
        s = self.replay('acc-d3dsav-d3d7', program)
        self.assertIn('step provider-choice: timeout', s.failed)
        # The fixed code's records pass.
        s = self.replay('acc-d3dsav-d3d7', self.QEMU['acc-d3dsav-d3d7'])
        self.assertIsNone(s.failed, s.state)
        self.assertEqual(s.vars['d3d_choice'], 'authored-fallback-gl-refused')

    def test_e50fc996_failure_reproduced_by_the_old_gamma_step(self):
        def old(c):
            steps = {st.get('name'): st for st in c['steps']}
            steps['gamma']['wait'] = (r'^\[user \d+\] \[d3dsav\] (gamma=hardware readback=1 caps2=[0-9a-f]{8}'
                                      r'|RESULT pass path=fallback api=8)$')
            del steps['gamma']['when'], steps['outcome']['since']
        s = self.replay('acc-d3dsav-d3d8', self.QEMU['acc-d3dsav-d3d8'], old)
        self.assertIn('step outcome: timeout after 600 s', s.failed)

    def test_hardware_records_pass_with_their_path_steps(self):
        for case_id, program in self.SAVAGE.items():
            with self.subTest(case=case_id):
                s = self.replay(case_id, program)
                self.assertIsNone(s.failed, s.state)
                states = self.statuses(s)
                self.assertTrue(all(v == 'pass' for v in states.values()), states)
                self.assertEqual(s.vars['d3d_path'], 'hardware')
        # On the hardware path the gamma record is required.
        program = [r for r in self.SAVAGE['acc-d3dsav-d3d8'] if 'gamma=' not in r]
        s = self.replay('acc-d3dsav-d3d8', program)
        self.assertIn('step gamma: timeout', s.failed)

    def test_retarget_contents_lost_fail_at_once(self):
        """fx-d3dsav round 12: lost video-memory contents end the run with its RESULT fail line, which fails
        the case at once instead of a timeout; the hardware path needs WineD3D's kept-state/contents records."""
        program = [r for r in self.SAVAGE['acc-d3dsav-d3d7-retarget'] if 'retarget7 contents' not in r
                   and 'setrendertarget' not in r and not r.startswith('[user 71] [d3dsav] render')
                   and 'frames=60 ms' not in r and 'RESULT' not in r]
        program += ['[user 71] [d3dsav] retarget7 contents texture_samples=64 texture_mismatches=64 blt_samples=64 '
                    'blt_mismatches=64 sprite_samples=4096 sprite_mismatches=0 first=4,4 have=00000000 want=00000865',
                    '[user 71] [d3dsav] RESULT fail stage=retarget7-contents hr=ffffffff']
        s = self.replay('acc-d3dsav-d3d7-retarget', program)
        # Every record arrives in one batch: the first step watching for it names the line.
        self.assertIn('failure line', s.failed)
        self.assertIn('RESULT fail stage=retarget7-contents', s.failed)
        # Without WineD3D's records of the kept state and contents the hardware path does not pass.
        program = [r for r in self.SAVAGE['acc-d3dsav-d3d7-retarget'] if 'primary-contents-kept' not in r]
        s = self.replay('acc-d3dsav-d3d7-retarget', program)
        self.assertIn('step primary-kept-records: timeout', s.failed)

    def test_windowed_case_fails_at_once_on_the_full_screen_switch(self):
        # A HAL without windowed rendering (a 16 bpp desktop): d3dsav.exe
        # switches to full screen itself and passes there; the windowed case
        # names the switch instead of waiting 300 s for a windowed device.
        program = ['[user 71] [d3dsav] start api=8 frames=120 windowed=1',
                   '[user 71] [d3dsav] device api=8 ops=0000104f stages=2 textures=2 raster=00000000 caps2=a0020000 dxt1=1',
                   '[user 71] [d3dsav] windowed refused api=8 reason=caps2 caps2=a0020000 hr=8876086a switch=fullscreen',
                   '[user 71] [d3dsav] device8 windowed=0', *self.CASES,
                   '[user 71] [d3dsav] RESULT pass path=hardware api=8 cases=1 windowed=0']
        s = self.replay('acc-d3dsav-d3d8-windowed', program)
        self.assertIn('step device-or-no-hal: failure line', s.failed)
        self.assertIn('windowed refused api=8 reason=caps2', s.failed)
        # The same records pass the full-screen case's device step (no switch there: no "w").
        self.assertIsNone(re.search(next(st for st in self.cases['acc-d3dsav-d3d8']['steps']
                                         if st.get('name') == 'device-or-no-hal')['wait'], program[2]))


def mpq_program(tables_at=0x6000, offset=0x1000):
    """fx-scstart: a self-authored stand-in for a Blizzard disc's INSTALL.EXE
    (no commercial bytes): an 'MZ' stub, then at OFFSET a MoPaQ 1.0 archive
    whose file data fills it up to TABLES_AT, then a 16-entry hash table with
    one file and a 1-entry block table, both encrypted with the standard keys."""
    import media_integrity as mi
    name, data = 'INSTALL.INS', bytes(range(256)) * ((tables_at - 32) // 256)
    hashes = bytearray(b'\xff' * 16 * 16)
    struct.pack_into('<IIHHI', hashes, (mi.mpq_hash(name, 0) & 15) * 16, mi.mpq_hash(name, 1), mi.mpq_hash(name, 2), 0, 0, 0)
    hash_at = 32 + len(data)
    block_at = hash_at + len(hashes)
    size = block_at + 16
    header = struct.pack('<4sIIHHIIII', b'MPQ\x1a', 32, size, 0, 3, hash_at, block_at, 16, 1)
    blocks = struct.pack('<IIII', 32, len(data), len(data), 0x80000000)
    body = header + data + mi.mpq_encrypt(bytes(hashes), mi.mpq_hash('(hash table)', 3)) + \
        mi.mpq_encrypt(blocks, mi.mpq_hash('(block table)', 3))
    return b'MZ' + bytes(offset - 2) + body


def repeat_tail(raw, at, sector=2048):
    """The damage of the owner's copy: one sector repeated from AT to the end."""
    copy_of = raw[at:at + sector]
    tail = (copy_of * ((len(raw) - at) // sector + 1))[:len(raw) - at]
    return raw[:at] + tail


class MediaIntegrityTests(Base):
    """fx-scstart: `pending.intact` and scripts/test/media_integrity.py. The
    acc-starcraft run on image 44d7c2bc failed at its licence step because the
    owner's INSTALL.EXE copy repeats one 2048-byte sector over its last 266 MB:
    the MoPaQ hash table at its end decrypts to nothing, install.exe finds no
    file of its archive and exits 1. Such a copy now makes the case
    required-pending before any image is mastered or QEMU starts."""
    REL = 'legacy/local/sc/INSTALL.EXE'

    def write(self, raw):
        path = self.dir / 'root' / self.REL
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(raw)
        return path

    def starcraft_case(self, **pending):
        return case(pending={'directive': 'fx-scinst', 'requires': [self.REL], 'reason': 'local-only',
                             'intact': [{'path': self.REL, 'format': 'mpq'}], **pending},
                    steps=[{'name': 'start', 'wait': '^start$'}])

    def precheck(self, c):
        acceptance.validate_case(c)
        s = acceptance.Session(c, '00000000', self.dir, self.dir / 'root', read_ppm=runner.read_ppm,
                               observe_screen=runner.observe_normal_boot_screen)
        s.precheck()

    def test_intact_and_damaged_archives(self):
        import media_integrity as mi
        raw = mpq_program()
        self.assertIsNone(mi.check(self.write(raw), 'mpq'))
        # The owner's damage: from a sector boundary before the tables to the end.
        damaged = repeat_tail(raw, 0x4000)
        self.assertEqual(len(damaged), len(raw))
        hash_at = 0x1000 + struct.unpack_from('<I', raw, 0x1000 + 16)[0]
        self.assertGreater(hash_at, 0x4000)
        reason = mi.check(self.write(damaged), 'mpq')
        self.assertRegex(reason, r'^MoPaQ tables do not decrypt: \d+ of 16 hash entries \(table at %d\)' % hash_at)
        # Only what opening the archive needs is checked: a repeated sector inside a file's
        # data, before the tables, is not seen (the program reads that file and decides).
        self.assertIsNone(mi.check(self.write(raw[:0x2800] + raw[0x2000:0x2800] + raw[0x3000:]), 'mpq'))
        self.assertIn('no MoPaQ archive header', mi.check(self.write(b'MZ' + bytes(0x3000)), 'mpq'))
        # Header present but the file cut inside the archive: its size no longer reaches the end.
        self.assertIn('no MoPaQ archive header', mi.check(self.write(raw[:-8]), 'mpq'))
        header = bytearray(raw)
        struct.pack_into('<I', header, 0x1000 + 16, 0x7fffffff)   # hash table position beyond the archive
        self.assertIn('hash table at', mi.check(self.write(bytes(header)), 'mpq'))
        self.assertRegex(mi.check(self.dir / 'absent.exe', 'mpq'), '^unreadable: ')
        with self.assertRaises(ValueError):
            mi.check(self.write(raw), 'zip')

    def test_intact_copy_runs_and_damaged_copy_is_required_pending(self):
        raw = mpq_program()
        self.write(raw)
        self.precheck(self.starcraft_case())
        self.write(repeat_tail(raw, 0x4000))
        for blocking in (False, True):
            with self.subTest(blocking=blocking), self.assertRaises(EvidenceNotRun) as caught:
                self.precheck(self.starcraft_case(blocking=blocking))
            # Never a quiet pending: the verdict counts it (INCOMPLETE), the release gate stays open.
            self.assertRegex(str(caught.exception), r'^required pending fx-scinst: damaged private copy '
                             r'legacy/local/sc/INSTALL\.EXE \(mpq\): MoPaQ tables do not decrypt')
            row = {'case': 'acc-starcraft-install', 'outcome': 'not_run', 'reason': str(caught.exception)}
            self.assertEqual(acceptance.verdict([row])[0], 'INCOMPLETE')
        # A missing file is still the ordinary pending declaration (checked before the structure).
        (self.dir / 'root' / self.REL).unlink()
        with self.assertRaises(EvidenceNotRun) as caught:
            self.precheck(self.starcraft_case())
        self.assertEqual(str(caught.exception), 'pending fx-scinst: local-only (missing %s)' % self.REL)

    def test_intact_declarations_are_validated(self):
        for intact in ([{'path': 'legacy/local/other/INSTALL.EXE', 'format': 'mpq'}],
                       [{'path': self.REL, 'format': 'zip'}], [{'path': self.REL}], {'path': self.REL}):
            with self.subTest(intact=intact), self.assertRaises(res.Refusal) as caught:
                acceptance.validate_case(self.starcraft_case(intact=intact))
            self.assertIn('pending.intact', str(caught.exception))
        suite = json.loads((ROOT / 'tests/suites/acc-starcraft.json').read_text())
        star = next(c for c in suite['cases'] if c['id'] == 'acc-starcraft-install')
        acceptance.validate_case(star)
        self.assertEqual(star['pending']['intact'], [{'path': 'legacy/local/starcraft/INSTALL.EXE', 'format': 'mpq'}])

    @unittest.skipUnless(next((p for p in (ROOT, iso_fixtures.main_tree(ROOT))
                               if (p / 'legacy/local/starcraft/INSTALL.EXE').is_file()), None),
                         "local only: the owner's StarCraft copy (legacy/local/starcraft)")
    def test_owner_copy_verdict(self):
        """The owner's copy as acc-starcraft's precheck sees it (header search and tables only;
        nothing of the file is kept or printed). The copy of 23 November is damaged; a new copy of
        the disc passes and the case runs."""
        import media_integrity as mi
        main = iso_fixtures.main_tree(ROOT)
        path = next(p / 'legacy/local/starcraft/INSTALL.EXE' for p in (ROOT, main)
                    if (p / 'legacy/local/starcraft/INSTALL.EXE').is_file())
        reason = mi.check(path, 'mpq')
        if reason is None:
            self.skipTest('the owner\'s copy is intact (replaced after fx-scstart)')
        self.assertRegex(reason, r'^MoPaQ tables do not decrypt: ')


class PrivatePayloadTests(Base):
    PATH = '/Programs/Example Installer/setup.exe'

    def make_payload(self, folder):
        folder.mkdir(parents=True)
        (folder / 'setup.exe').write_bytes(b'authored installer fixture')
        (folder / 'payload.json').write_text(json.dumps({
            'schema_version': 1, 'name': 'example-installer',
            'files': [{'source': 'setup.exe', 'path': self.PATH}]}))

    def precheck(self):
        c = case(private_payloads=[self.PATH], steps=[{'name': 'launch', 'wait': '^done$'}])
        acceptance.validate_case(c)
        acceptance.Session(c, '00000000', self.dir, root=self.dir).precheck()

    def test_default_discovery_and_missing_file(self):
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaisesRegex(EvidenceNotRun, 'required private payload absent'):
                self.precheck()
            folder = self.dir / 'legacy/local/payloads/example'
            self.make_payload(folder)
            self.precheck()
            (folder / 'setup.exe').unlink()
            with self.assertRaisesRegex(EvidenceNotRun, 'manifests unavailable or invalid'):
                self.precheck()

    def test_override_relative_absolute_and_none(self):
        self.make_payload(self.dir / 'local-payloads/example')
        for value in ('local-payloads', str(self.dir / 'local-payloads')):
            with patch.dict(os.environ, CIUKI_PRIVATE_PAYLOADS=value):
                self.precheck()
        with patch.dict(os.environ, CIUKI_PRIVATE_PAYLOADS='none'):
            with self.assertRaisesRegex(EvidenceNotRun, 'required private payload absent'):
                self.precheck()

    def test_requirement_validation(self):
        for paths in (None, [], 'bad', ['/system/setup.exe'], ['/Programs/../setup.exe'],
                      ['/Programs/Installers/setup.exe'], ['/Programs/a' + 'b' * 300],
                      ['/Programs//setup.exe'], ['/Programs/x/'], ['/Programs/a\\b']):
            with self.subTest(paths=paths), self.assertRaises(res.Refusal):
                acceptance.validate_case(case(private_payloads=paths, steps=[{'name': 'launch', 'wait': '^done$'}]))


class PrivateInputTests(Base):
    """fx-hlacc3: the private_text action (the Half-Life CD key of acc-hl):
    typed from legacy/local at run time, never written to qmp.log, the
    timeline/serial capture, result.json or an exception, and no screendump
    while the field may show it."""
    def tree(self, value=FAKE_KEY):
        root = self.dir / 'tree'
        if value is not None:
            (root / 'legacy/local/halflife').mkdir(parents=True, exist_ok=True)
            (root / 'legacy/local/halflife/cdkey').write_text(value + '\n', encoding='latin-1')
        else:
            root.mkdir(parents=True, exist_ok=True)
        return root

    def key_case(self):
        return case(steps=[{'name': 'start', 'wait': r'^START pid=(?P<p>\d+)$'},
                           {'name': 'key', 'wait': r'^PROMPT <<p>> hwnd=(?P<h>[0-9a-f]+)$',
                            'actions': [{'private_text': 'halflife/cdkey'}, {'keys': 'ret'}]},
                           {'name': 'key-done', 'requires': ['key'], 'wait': r'^RESULT <<h>> 1$', 'fail': [r'^RESULT <<h>> 2$']},
                           {'name': 'after', 'requires': ['key-done'], 'wait': r'^AFTER$', 'actions': [{'screendump': 'after'}]},
                           {'name': 'end', 'wait': r'^END$'}])

    def private_session(self, root):
        c = self.key_case(); acceptance.validate_case(c)
        s = acceptance.Session(c, '00000000', self.dir, root, read_ppm=runner.read_ppm)
        return s, FakeQMP(parser=s.parser)

    def run_lines(self, s, qmp, lines, until=20.0):
        """run.py's loop: every serial line passes Session.redact before the timeline."""
        pending = sorted(lines); now = 0.0; seen = []
        while now < until and not s.done and not s.failed:
            while pending and pending[0][0] <= now:
                line = s.redact(pending.pop(0)[1].encode() + b'\n'); seen.append(line); s.parser.feed(line)
            s.tick(now, qmp)
            seen.append(qmp.withhold_screendump)
            now += 0.05
        return seen

    def test_key_typed_redacted_and_screens_withheld(self):
        s, qmp = self.private_session(self.tree())
        held = []
        original = s._private_clear
        def clear():
            held.append(qmp.withhold_screendump); original()
        s._private_clear = clear
        lines = [(0.0, 'START pid=16'), (0.5, 'PROMPT 16 hwnd=7e'),
                 # A guest that echoed the field (CiukiOS never logs edit text): redacted.
                 (4.0, 'echo %s and %s' % (FAKE_KEY, FAKE_KEY.replace('-', '').lower())),
                 (5.0, 'RESULT 7e 1'), (6.0, 'AFTER'), (7.0, 'END')]
        self.run_lines(s, qmp, lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual([r['status'] for r in s.state], ['pass'] * 5)
        # The key's characters went out as private input batches (down and up per character), then Enter.
        self.assertEqual(qmp.private_inputs, 2 * len(FAKE_KEY))
        self.assertEqual(qmp.pressed(), ['ret'])
        # Screens were held from the typing until key-done passed, then taken again.
        self.assertEqual(held, [acceptance.PRIVATE_SCREEN])
        self.assertIsNone(qmp.withhold_screendump)
        self.assertIn('screen-03-after.ppm', s.screens)
        result = {'outcome': 'pass'}
        summary = s.finish(result)
        blob = json.dumps([summary, result, s.state, [r['text'] for r in s.parser.lines], qmp.commands])
        for form in (FAKE_KEY, FAKE_KEY.replace('-', ''), FAKE_KEY.lower(), FAKE_KEY.replace('-', '').lower(), FAKE_KEY[:9]):
            self.assertNotIn(form, blob)
        self.assertIn('echo <private> and <private>', blob)
        self.assertIn({'t': s.state[1]['stimuli'][0]['t'], 'private_text': 'halflife/cdkey'}, s.state[1]['stimuli'])

    def test_failed_confirmation_takes_no_screen(self):
        s, qmp = self.private_session(self.tree())
        lines = [(0.0, 'START pid=16'), (0.5, 'PROMPT 16 hwnd=7e'), (4.0, 'RESULT 7e 2')]
        self.run_lines(s, qmp, lines)
        self.assertEqual(s.failed, 'step key-done: failure line 3: RESULT 7e 2')
        self.assertEqual(qmp.withhold_screendump, acceptance.PRIVATE_SCREEN)
        self.assertFalse([c for c in qmp.commands if c[0] == 'screendump'])
        self.assertFalse(list(self.dir.glob('*.ppm')))
        # run.py's final capture is refused the same way (an OSError it ignores).
        with self.assertRaises(OSError):
            qmp.command('screendump', {'filename': str(self.dir / 'screen-fail.ppm')})

    def test_missing_file_is_not_run_with_its_reason(self):
        s, qmp = self.private_session(self.tree(None))
        self.run_lines(s, qmp, [(0.0, 'START pid=16'), (0.5, 'PROMPT 16 hwnd=7e'), (1.0, 'END')])
        self.assertTrue(s.done, s.state)
        self.assertEqual([r['status'] for r in s.state], ['pass', 'not_run', 'not_run', 'not_run', 'pass'])
        self.assertEqual(s.state[1]['reason'], 'private input legacy/local/halflife/cdkey is not on this workstation')
        self.assertFalse(qmp.private_inputs)

    def test_untypeable_or_empty_value_fails_without_the_value(self):
        for value in ('k\u00e9y-' + FAKE_KEY, '   '):
            with self.subTest(value=len(value)):
                s, qmp = self.private_session(self.tree(value))
                self.run_lines(s, qmp, [(0.0, 'START pid=16'), (0.5, 'PROMPT 16 hwnd=7e')])
                self.assertRegex(s.failed, r'^step key: private input legacy/local/halflife/cdkey is empty, unreadable or holds')
                self.assertNotIn(FAKE_KEY, json.dumps(s.state) + s.failed)
                self.assertFalse(qmp.private_inputs)
                self.assertIsNone(qmp.withhold_screendump)

    def test_qmp_log_keeps_no_private_argument(self):
        class Transport:
            def __init__(self):
                self.out = [b'{"QMP": {"version": {}, "capabilities": []}}\n']
            def sendall(self, payload):
                request = json.loads(payload)
                if request.get('arguments') == {'events': [acceptance.key_event('z', True)]}:
                    self.out.append(json.dumps({'error': {'class': 'GenericError', 'desc': "refused 'z'"},
                                                'id': request['id']}).encode() + b'\n')
                else:
                    self.out.append(json.dumps({'return': {}, 'id': request['id']}).encode() + b'\n')
            def recv(self, n):
                return self.out.pop(0)
        log_path = self.dir / 'qmp.log'
        with log_path.open('w+b') as log:
            client = qmp_client.QMP(None, log, transport=Transport())
            for char in FAKE_KEY:
                for chord in acceptance.text_chords(char):
                    client.input_events([acceptance.key_event(k, True) for k in chord], private=True)
            with self.assertRaises(RuntimeError) as refused:
                client.input_events([acceptance.key_event('z', True)], private=True)
            self.assertNotIn("'z'", str(refused.exception))
            client.input_events([acceptance.key_event('ret', True)])
            client.withhold_screendump = acceptance.PRIVATE_SCREEN
            with self.assertRaises(qmp_client.ScreendumpWithheld):
                client.command('screendump', {'filename': str(self.dir / 'x.ppm')})
        text = log_path.read_text()
        self.assertEqual(text.count('"arguments": "<private>"'), len(FAKE_KEY) + 1)
        self.assertNotIn("refused 'z'", text)
        self.assertNotIn('"k7q2', text.lower())
        for char in set(FAKE_KEY.lower()) - {'-'}:
            self.assertNotIn('"data": "%s"' % char, text)
        self.assertIn('"data": "ret"', text)
        self.assertNotIn('screendump', text)

    def test_validation_keeps_screens_away_from_the_field(self):
        good = self.key_case()
        acceptance.validate_case(good)
        def variant(edit):
            c = copy.deepcopy(good); edit(c['steps']); return c
        bad = [
            variant(lambda st: st[1]['actions'].append({'screendump': 'key'})),
            variant(lambda st: st[1].update(screen_settle={'stable': 1})),
            variant(lambda st: st[2].update(actions=[{'screendump': 'done'}])),
            variant(lambda st: st[2].pop('wait')),
            variant(lambda st: st[1]['actions'].append({'private_text': 'halflife/cdkey'})),
            variant(lambda st: st[1]['actions'].__setitem__(0, {'private_text': '../secret'})),
            variant(lambda st: st[1]['actions'].__setitem__(0, {'private_text': '/abs/key'})),
            variant(lambda st: st[0].update(fallback={'actions': [{'private_text': 'halflife/cdkey'}]})),
            variant(lambda st: st.__delitem__(slice(2, None))),
        ]
        for index, c in enumerate(bad):
            with self.subTest(index=index), self.assertRaises(res.Refusal):
                acceptance.validate_case(c)

    def test_base_image_is_a_case_parameter(self):
        tree = self.dir / 'tree'; (tree / 'build/hw').mkdir(parents=True)
        spec = {'path': 'build/hw/hl.img', 'env': 'CIUKI_ACC_TEST_IMAGE', 'reason': 'installed title'}
        c = case(base_image=spec, steps=[{'name': 'a'}])
        acceptance.validate_case(c)
        with patch.dict(os.environ, {}, clear=False):
            os.environ.pop('CIUKI_ACC_TEST_IMAGE', None)
            self.assertEqual(acceptance.base_image(c, tree), (None, 'base image absent (build/hw/hl.img, $CIUKI_ACC_TEST_IMAGE): installed title'))
            (tree / 'build/hw/hl.img').write_bytes(b'x')
            self.assertEqual(acceptance.base_image(c, tree), ((tree / 'build/hw/hl.img').resolve(), None))
            other = self.dir / 'other.img'; other.write_bytes(b'y')
            os.environ['CIUKI_ACC_TEST_IMAGE'] = str(other)
            self.assertEqual(acceptance.base_image(c, tree), (other.resolve(), None))
            os.environ.pop('CIUKI_ACC_TEST_IMAGE')
        self.assertEqual(acceptance.base_image(case(steps=[{'name': 'a'}]), tree), (None, None))
        for bad in ({'path': '/home/x.img', 'reason': 'r'}, {'path': 'build/../x.img', 'reason': 'r'},
                    {'path': 'build/x.img'}, {'path': 'build/x.img', 'reason': 'r', 'env': 'HOME'}):
            with self.subTest(bad=bad), self.assertRaises(res.Refusal):
                acceptance.validate_case(case(base_image=bad, steps=[{'name': 'a'}]))

    def test_acc_hl_cases_type_the_key_after_the_prompt(self):
        suite = json.loads((ROOT / 'tests/suites/acc-hl.json').read_text())
        for c in suite['cases']:
            acceptance.validate_case(c)
            names = [s.get('name') for s in c['steps']]
            if c['id'] == 'acc-hl-install':
                self.assertNotIn('hl-key', names); continue
            key = c['steps'][names.index('hl-key')]
            self.assertEqual(key['actions'][0], {'private_text': 'halflife/cdkey'})
            self.assertEqual(names[names.index('hl-key') + 1], 'hl-key-done')
            self.assertLess(names.index('hl-run-start'), names.index('hl-key'))
            self.assertLess(names.index('hl-key-done'), names.index('hl-intro'))
            for later in names[names.index('hl-intro'):names.index('hl-exit') + 1]:
                self.assertIn('hl-key-done', c['steps'][names.index(later)].get('requires', []), later)
        play = next(c for c in suite['cases'] if c['id'] == 'acc-hl-play')
        self.assertEqual(play['base_image']['path'], 'build/hw/ciukios-test1024-hl.img')
        gl = next(c for c in suite['cases'] if c['id'] == 'acc-hl-gl')
        names = [s.get('name') for s in gl['steps']]
        self.assertEqual(names[names.index('engine-exit') + 1:names.index('engine-exit') + 4],
                         ['hl-setup-launch', 'hl-setup-key', 'hl-setup-exit'])
        # c68b3d46 serial records the patterns are written for.
        prompt = '[win32] ui pid=16 hwnd=00000085 api=CreateDialog title="" text="Static" buttons=00000006 result=pending'
        self.assertRegex(prompt, gl['steps'][names.index('hl-key')]['wait'].replace('<<hl>>', '16'))
        closed = '[win32] ui pid=14 hwnd=0000007e api=CreateDialog title="" text="" buttons=00000006 result=2'
        fails = gl['steps'][names.index('hl-key-done')]['fail']
        self.assertRegex(closed, fails[0].replace('<<hl>>', '14').replace('<<key_hwnd>>', '0000007e'))

    def test_acc_hl_installs_on_its_own_one_gib_disk(self):
        """fx-hlspace (acc-hl ae1ba497, image a2a28c93): on the canonical 512 MiB image the
        Half-Life setup answered "Non avete abbastanza spazio libero" after the destination page:
        it needs about 400 MB on C:, the canonical C: had about 100 MiB free after boot and never
        had 400 MB. The installing cases grow their own run overlay to the hardware images' 1 GiB
        and extend C: before the first boot (disk_grow); the play case starts from its own image."""
        import disk_resize
        suite = json.loads((ROOT / 'tests/suites/acc-hl.json').read_text())
        self.assertEqual(suite['image'], 'full')
        grown = {}
        for c in suite['cases']:
            acceptance.validate_case(c)
            if 'disk_grow' in c:
                grown[c['id']] = disk_resize.grow_geometry(c['disk_grow'])
                self.assertEqual(c['disk_grow']['disk_mib'], 1024)
                self.assertIn('fx-hlspace', c['disk_grow']['reason'])
                self.assertNotIn('base_image', c)
                # The disk evidence reads the grown C:, where the installed files are
                # (required in acc-hl-install; acc-hl-gl's own verdict is the game).
                self.assertEqual(c['disk']['required'], c['id'] == 'acc-hl-install')
                self.assertIn('C:\\SIERRA\\Half-Life\\hl.exe', [f['path'] for f in c['disk']['files']])
        self.assertEqual(grown, {'acc-hl-install': (2097152, 2095104), 'acc-hl-gl': (2097152, 2095104)})
        play = next(c for c in suite['cases'] if c['id'] == 'acc-hl-play')
        self.assertNotIn('disk_grow', play)
        self.assertIn('1 GiB disk', play['base_image']['reason'])

    def test_acc_hl_launcher_new_game_by_mnemonic_then_skill(self):
        """fx-hlacc3 round 2 (acc-hl-play 802cca85): the launcher menu was on
        screen, but the case waited for the engine window without choosing New
        Game. The steps now wait for the launcher's records, press N (the
        '&New Game' mnemonic; Enter would press IDOK, '&Quit'), wait for the
        skill dialog, press M ('&Medium'/'&Medio') and only then wait for the
        engine window."""
        suite = json.loads((ROOT / 'tests/suites/acc-hl.json').read_text())
        # 802cca85 serial lines (pid 12), in their order.
        menu = ['[win32] window pid=12 hwnd=0000040a event=show title="&New Game" class="Button"',
                '[user 71] [user32] ownerdraw hwnd=1034 id=1016 parent=1032 item=196x26 at=50,180 clip=0,0-196,26 type=2',
                '[win32] ui pid=12 hwnd=00000408 api=CreateDialog title="Half-Life" text="" buttons=80000002 result=pending']
        for c in suite['cases']:
            if c['id'] == 'acc-hl-install':
                continue
            acceptance.validate_case(c)
            names = [s.get('name') for s in c['steps']]
            step = {n: c['steps'][names.index(n)] for n in ('hl-menu-ready', 'hl-newgame', 'hl-skill-done', 'hl-window', 'hl-records')}
            self.assertEqual(names[names.index('hl-menu-ready'):names.index('hl-window') + 1],
                             ['hl-menu-ready', 'hl-newgame', 'hl-skill-done', 'hl-cd-check', 'hl-window'])
            self.assertNotIn('hl-launcher-menu', names)
            waits = step['hl-menu-ready']['wait']
            self.assertEqual(len(waits), len(menu))
            for pattern, line in zip(waits, menu):
                self.assertRegex(line, pattern.replace('<<hl>>', '12'))
            launcher = re.search(waits[-1].replace('<<hl>>', '12'), menu[-1]).group('launcher')
            self.assertEqual(launcher, '00000408')
            self.assertEqual(step['hl-menu-ready']['actions'][-1], {'keys': 'n'})
            self.assertEqual(step['hl-newgame']['actions'][-1], {'keys': 'm'})
            self.assertEqual(step['hl-newgame']['fallback']['actions'], [{'keys': 'alt+n'}])
            for s in step.values():   # no Enter while the launcher or the skill dialog has the keyboard
                self.assertNotIn({'keys': 'ret'}, s.get('actions', []))
            for title in ('&Medium', '&Medio'):
                self.assertRegex('[win32] window pid=12 hwnd=0000042b event=show title="%s" class="Button"' % title,
                                 step['hl-newgame']['wait'][0].replace('<<hl>>', '12'))
            opened = '[win32] ui pid=12 hwnd=0000042a api=CreateDialog title="" text="" buttons=84000004 result=pending'
            self.assertEqual(re.search(step['hl-newgame']['wait'][1].replace('<<hl>>', '12'), opened).group('skill'), '0000042a')
            quit_ = '[win32] ui pid=12 hwnd=00000408 api=CreateDialog title="Half-Life" text="" buttons=80000002 result=1'
            self.assertTrue(any(re.search(f.replace('<<hl>>', '12').replace('<<launcher>>', launcher), quit_)
                                for f in step['hl-newgame']['fail']))
            done = step['hl-skill-done']
            closed = '[win32] ui pid=12 hwnd=0000042a api=CreateDialog title="" text="" buttons=84000004 result=%s'
            sub = lambda p: p.replace('<<hl>>', '12').replace('<<skill>>', '0000042a')
            for result, chosen in (('32', True), ('1', True), ('2', False)):
                self.assertEqual(bool(re.search(sub(done['wait']), closed % result)), chosen, result)
            self.assertRegex(closed % '2', sub(done['fail'][0]))
            self.assertIn('hl-skill-done', step['hl-window']['requires'])
            self.assertIn('hl-skill-done', step['hl-records']['requires'])

    def test_acc_hl_cd_check_fails_fast_on_the_insert_cd_dialog(self):
        """fx-hlacc3 round 3 (acc-hl-play 9850381e): after the skill choice
        the launcher refused the medium and opened its 'insert the Half-Life
        CD' dialog; the case waited 180 s for the engine window. hl-cd-check
        now passes on the engine DLL load (T23 hl-upd6-1650, the owner's disc)
        and fails at once on that dialog."""
        suite = json.loads((ROOT / 'tests/suites/acc-hl.json').read_text())
        refused = '[win32] window pid=12 hwnd=00000431 event=show title="&Ok" class="Button"'   # 9850381e line 2383
        loaded = {'sw': '[win32] demand pid=12 op=library dll=sw.dll symbol=- ok=1',              # hl-upd6-1650 (pid 24 there)
                  'hw': '[win32] demand pid=12 op=library dll=hw.dll symbol=- ok=1'}
        other = '[win32] demand pid=12 op=library dll=mciavi32.dll symbol=- ok=1'
        for c in suite['cases']:
            if c['id'] == 'acc-hl-install':
                continue
            acceptance.validate_case(c)
            self.assertEqual(c['media']['hl']['env'], 'CIUKI_ACC_HL_CD')
            names = [s.get('name') for s in c['steps']]
            check = c['steps'][names.index('hl-cd-check')]
            self.assertEqual(check['requires'], ['hl-key-done', 'hl-skill-done'])
            sub = lambda pattern: pattern.replace('<<hl>>', '12')
            for engine, line in loaded.items():
                self.assertEqual(re.search(sub(check['wait']), line).group('engine'), engine)
            self.assertIsNone(re.search(sub(check['wait']), other))
            self.assertRegex(refused, sub(check['fail'][0]))
            self.assertNotRegex(loaded['hw'], sub(check['fail'][0]))
            for later in ('hl-window', 'hl-game-screen', 'hl-records'):
                self.assertIn('hl-cd-check', c['steps'][names.index(later)]['requires'], later)
            self.assertNotIn('known_failure', check)   # a refused medium blocks the case

    def test_media_image_env_override(self):
        """fx-hlacc3 round 3: $CIUKI_ACC_HL_CD replaces a case's local disc
        image by the same legacy/local or build/lead-scratch rule."""
        suite = json.loads((ROOT / 'tests/suites/acc-hl.json').read_text())
        base = copy.deepcopy(next(c for c in suite['cases'] if c['id'] == 'acc-hl-play'))
        good = {**base, 'media': {'hl': {'generator': 'xorriso', 'image': 'build/lead-scratch/x/cd.iso', 'env': 'CIUKI_ACC_X_CD'}}}
        acceptance.validate_case(good)
        for spec in ({'generator': 'xorriso', 'env': 'CIUKI_ACC_X_CD'},
                     {'generator': 'xorriso', 'image': 'build/lead-scratch/x/cd.iso', 'env': 'HOME'}):
            with self.subTest(spec=spec), self.assertRaises(res.Refusal):
                acceptance.validate_case({**base, 'media': {'hl': spec}})
        def fake_command(argv):
            listing = "'/':\n'DATA.TAG'\n" if argv[:2] == ['xorriso', '-indev'] else str(ROOT / '.git') + '\n'
            return subprocess.CompletedProcess(argv, 0, listing, '')
        lead = ROOT / 'build/lead-scratch'
        created = not lead.exists()
        lead.mkdir(parents=True, exist_ok=True)
        try:
            with tempfile.TemporaryDirectory(dir=lead) as private, tempfile.TemporaryDirectory(dir=ROOT / 'build') as run:
                dump = Path(private) / 'disc.iso'
                dump.write_bytes(bytes(4096))
                name = dump.relative_to(ROOT).as_posix()
                spec = {'image': 'build/lead-scratch/absent/cd.iso', 'env': 'CIUKI_ACC_X_CD', 'label': 'HALFLIFE'}
                with patch.object(iso_fixtures, 'command', fake_command), patch.dict(os.environ, {'CIUKI_ACC_X_CD': name}):
                    manifest = iso_fixtures.attach_image(spec, run, 'cd')
                self.assertEqual((manifest['path'], manifest['image'], manifest['root_entries']), (str(dump), name, ['/DATA.TAG']))
                with patch.object(iso_fixtures, 'command', fake_command), \
                        patch.dict(os.environ, {'CIUKI_ACC_X_CD': '/etc/x.iso'}), self.assertRaises(ValueError):
                    iso_fixtures.attach_image(spec, run, 'cd')
                with patch.object(iso_fixtures, 'command', fake_command), patch.dict(os.environ, {'CIUKI_ACC_X_CD': ''}), \
                        self.assertRaises(ValueError):   # unset: the declared image (absent here)
                    iso_fixtures.attach_image(spec, run, 'cd')
        finally:
            if created:
                shutil.rmtree(lead, ignore_errors=True)


class DiskAndSummaryTests(unittest.TestCase):
    SPEC = {'check': 'disk', 'menu_link_target': 'quake3.exe',
            'files': [{'path': r'C:\Q3Ademo\quake3.exe', 'size': 3, 'sha256': 'ab'}, {'path': r'C:\Q3Ademo\demoq3\pak0.pk3', 'size': 9}]}

    def test_disk_check(self):
        delta = {'added': [{'path': r'C:\Q3ADEMO\QUAKE3.EXE', 'kind': 'file', 'size': 3, 'sha256': 'ab'},
                           {'path': r'C:\Q3Ademo\demoq3\pak0.pk3', 'kind': 'file', 'size': 9, 'sha256': 'cd'}],
                 'links': [{'path': r'C:\WINDOWS\Start Menu\Programs\Quake 3 Arena Demo\quake3.lnk', 'target': r'C:\Q3Ademo\quake3.exe'}],
                 'menu_links': [r'C:\WINDOWS\Start Menu\Programs\Quake 3 Arena Demo\quake3.lnk']}
        self.assertEqual(acceptance.disk_check(self.SPEC, delta)['status'], 'pass')
        for change in ({'menu_links': []}, {'added': delta['added'][:1]},
                       {'added': [{**delta['added'][0], 'sha256': 'zz'}, delta['added'][1]]}):
            with self.subTest(change=list(change)):
                self.assertEqual(acceptance.disk_check(self.SPEC, {**delta, **change})['status'], 'fail')
        self.assertEqual(acceptance.disk_check(self.SPEC, {'error': 'no overlay'})['status'], 'fail')

    def test_every_menu_link_listed_and_the_found_one_named(self):
        """fx-hlacc3: acc-hl c68b3d46 listed the first 20 of 20+ rewritten
        system links and could not say whether a Half-Life link existed."""
        system = [r'C:\WINDOWS\Start Menu\Programs\Accessories\Tool %02d.lnk' % i for i in range(30)]
        game = r'C:\CiukiOS\Users\CiukiUser\Start Menu\Programs\Sierra\Half-Life\Half-Life.lnk'
        delta = {'added': [{'path': r'C:\SIERRA\Half-Life\hl.exe', 'kind': 'file', 'size': 3, 'sha256': 'ab'}],
                 'links': [*({'path': p, 'target': '/Programs/files'} for p in system), {'path': game, 'target': r'C:\SIERRA\Half-Life\hl.exe'}],
                 'menu_links': sorted([*system, game])}
        spec = {'check': 'disk', 'menu_link_target': 'hl.exe', 'files': [{'path': r'C:\SIERRA\Half-Life\hl.exe'}]}
        out = acceptance.disk_check(spec, delta)
        self.assertEqual((out['status'], out['menu_link_count'], len(out['menu_links']), len(out['link_targets'])), ('pass', 31, 31, 31))
        self.assertEqual(out['menu_link_found'], [{'path': game, 'target': r'C:\SIERRA\Half-Life\hl.exe'}])
        missing = acceptance.disk_check(spec, {**delta, 'links': delta['links'][:-1], 'menu_links': sorted(system)})
        self.assertEqual((missing['status'], missing['menu_link_found'], missing['menu_link_count']), ('fail', [], 30))

    def test_base_image_case_is_judged_on_its_final_disk(self):
        """fx-hlacc3 round 2 (acc-hl-play 802cca85): the case started from an
        image with Half-Life installed; hl.exe, hw.dll and the shortcut were on
        that image, so the run's delta held none of them and the check said
        'missing' and 'menu links 0'. A base-image case reads the final disk."""
        link = r'C:\CiukiOS\Users\CiukiUser\Start Menu\Programs\Sierra\Half-Life\Half-Life.lnk'
        target = r'C:\SIERRA\Half-Life\hl.exe'
        fields = [b'Half-Life', target.encode(), b'', b'', b'']
        # A v4 link (IPersistFile::Save of an existing target writes its 32-byte identity), as IS5's shortcut is.
        raw_link = b'CIUKLNK4' + struct.pack('<8I', 1, 0, *map(len, fields), 0) + bytes(32) + b''.join(fields)
        contents = {target.upper(): b'MZ hl', r'C:\SIERRA\HALF-LIFE\HW.DLL': b'MZ hw', link.upper(): raw_link,
                    r'C:\WINDOWS\START MENU\PROGRAMS\ACCESSORIES\NOTEPAD.LNK': b'foreign'}
        def record(path, first):
            return {'path': path, 'directory': False, 'size': len(contents[path.upper()]), 'stamp': 1, 'first': first}
        class Volume:
            def __init__(self, records, data=None):
                self.records, self.data = records, data or contents
            def walk(self):
                return self.records
            def content(self, r):
                return self.data[r['path'].upper()]
        paths = [target, r'C:\SIERRA\Half-Life\hw.dll', link, r'C:\WINDOWS\Start Menu\Programs\Accessories\Notepad.lnk']
        base = {p.upper(): record(p, i + 2) for i, p in enumerate(paths)}
        spec = {'check': 'disk', 'required': False, 'menu_link_target': 'hl.exe',
                'files': [{'path': target}, {'path': r'C:\SIERRA\Half-Life\hw.dll'}]}
        case = {'base_image': {'path': 'build/hw/x.img', 'reason': 'r'}, 'disk': spec}
        probe = acceptance.disk_probe(spec, case)
        self.assertEqual(probe['state'], {'files': [target, r'C:\SIERRA\Half-Life\hw.dll'], 'menu_links': True})
        self.assertNotIn('state', acceptance.disk_probe(spec) or {})
        delta = win32_inventory.delta(Volume(base), Volume(dict(base)), probe)
        self.assertEqual((delta['added'], delta['changed'], delta['menu_links']), ([], [], []))
        old = acceptance.disk_check(spec, delta)   # the round-1 reading of 802cca85
        self.assertEqual((old['status'], [f['present'] for f in old['files']], len(old['menu_links'])), ('fail', [False, False], 0))
        out = acceptance.disk_check(spec, delta, case)
        self.assertEqual((out['status'], out['scope'], [f['origin'] for f in out['files']], out['menu_link_count']),
                         ('pass', 'final', ['base', 'base'], 2))
        self.assertEqual(out['menu_link_found'], [{'path': link, 'target': target, 'origin': 'base'}])
        text = '\n'.join(acceptance.describe({'outcome': 'pass', 'case': 'acc-hl-play', 'evidence': {'acceptance': {
            'steps': [], 'assertions': [], 'figures': {}, 'disk': out}}}))
        self.assertIn('(final disk of the base image)', text)
        self.assertIn('hl.exe=ok(base)', text)
        self.assertIn('disk menu link: %s -> %s (base)' % (link, target), text)
        # The run rewrote the shortcut with other bytes (a new target): its origin is the run.
        moved = r'C:\GAMES\Half-Life\hl.exe'
        fields2 = [b'Half-Life', moved.encode(), b'', b'', b'']
        raw2 = b'CIUKLNK3' + struct.pack('<8I', 7, 0, *map(len, fields2), 0) + b''.join(fields2)   # minimized
        after = dict(base); after[link.upper()] = {**base[link.upper()], 'stamp': 2, 'size': len(raw2)}
        rewritten = acceptance.disk_check(spec, win32_inventory.delta(Volume(base), Volume(after, {**contents, link.upper(): raw2}), probe), case)
        self.assertEqual(rewritten['menu_link_found'], [{'path': link, 'target': moved, 'origin': 'run'}])
        # hw.dll gone from the final disk, or no shortcut to hl.exe: fail.
        gone = {k: v for k, v in base.items() if not k.endswith('HW.DLL')}
        self.assertEqual(acceptance.disk_check(spec, win32_inventory.delta(Volume(base), Volume(gone), probe), case)['status'], 'fail')
        nolink = {k: v for k, v in base.items() if k != link.upper()}
        missing = acceptance.disk_check(spec, win32_inventory.delta(Volume(base), Volume(nolink), probe), case)
        self.assertEqual((missing['status'], missing['menu_link_found'], missing['menu_link_count']), ('fail', [], 1))
        # The probe never ran (an older runner): fail, never a silent pass.
        self.assertEqual(acceptance.disk_check(spec, {**delta, 'probe': {}}, case)['status'], 'fail')
        with self.assertRaises(res.Refusal):
            acceptance.validate_case({**json.loads((ROOT / 'tests/suites/acc-hl.json').read_text())['cases'][2],
                                      'disk': {**spec, 'installed': {'min_files': 1}}})

    def test_native_shell_roots_and_layout_aware_disk_comparisons(self):
        import native_paths
        for root in (r'C:\CiukiOS\Shared', r'C:\CiukiOS\Users\BeforeRename',
                     r'c:\ciukios\users\MiXeD'):
            link = root + r'\Start Menu\Programs\Quake III\quake3.lnk'
            self.assertTrue(win32_inventory.is_link(link))
            self.assertTrue(win32_inventory.is_menu_link(link))
            self.assertTrue(win32_inventory.is_link(root + r'\Desktop\quake3.lnk'))
        for bad in (r'C:\CiukiOS\Users\BeforeRename\Downloads\Start Menu\Programs\x.lnk',
                    r'C:\CiukiOS\System\Profiles\Default\Start Menu\Programs\x.lnk',
                    r'C:\CiukiOS\SharedOther\Start Menu\Programs\x.lnk',
                    r'C:\CiukiOS\Users\..\Start Menu\Programs\x.lnk'):
            self.assertFalse(win32_inventory.is_link(bad), bad)
            self.assertFalse(win32_inventory.is_menu_link(bad), bad)
        logical = r'C:\WINDOWS\Start Menu\Programs\Quake III\quake3.lnk'
        physical = r'C:\CiukiOS\Shared\Start Menu\Programs\Quake III\quake3.lnk'
        layout = native_paths.Layout(1)
        self.assertEqual(win32_inventory.path_class(r'C:\CiukiOS\System\Logs\boot.txt', layout), 'excluded')
        self.assertEqual(win32_inventory.path_class(r'C:\CiukiOS\System\Drivers\driver.sys', layout), 'system')
        marker = {'path': r'C:\System\Update\NATIVE.LAY', 'directory': False}
        class Volume:
            def content(self, record):
                return b'CIUKI-NATIVE-LAYOUT 1\nend\n'
        probe = win32_inventory.probe(Volume(), {marker['path'].upper(): marker,
                                               physical.upper(): {'path': physical}}, {},
                                      {'absent': [r'^C:\\WINDOWS\\Start Menu\\Programs\\Quake III\\quake3\.lnk$']})
        self.assertEqual(probe['absent'][0]['count'], 1)
        delta = {'layout': 1, 'path_views': layout.rows, 'added': [{'kind': 'file', 'path': physical, 'size': 8}],
                 'menu_links': [physical], 'links': [{'path': physical, 'target': r'C:\Q3Ademo\quake3.exe'}]}
        self.assertEqual(acceptance.disk_check({'files': [{'path': logical, 'size': 8}], 'menu_link_target': 'quake3.exe'}, delta)['status'], 'pass')

    def test_personal_installer_shortcuts_are_inventoried(self):
        path = r'C:\WINDOWS\Profiles\u000003e8\Start Menu\Programs\Quake 3 Arena Demo\quake3.lnk'
        target = r'C:\Q3Ademo\quake3.exe'
        label = b'quake3'
        fields = [label, target.encode(), b'', b'', b'']
        raw = b'CIUKLNK3' + struct.pack('<8I', 1, 0, *map(len, fields), 0) + b''.join(fields)
        class Volume:
            def __init__(self, records):
                self.records = records
            def walk(self):
                return self.records
            def content(self, record):
                return raw
        record = {'path': path, 'directory': False, 'size': len(raw), 'stamp': 1, 'first': 2}
        delta = win32_inventory.delta(Volume({}), Volume({path.upper(): record}))
        self.assertEqual(delta['menu_links'], [path])
        self.assertEqual(delta['links'], [{'path': path, 'target': target}])
        spec = {'files': [{'path': path, 'size': len(raw)}], 'menu_link_target': 'quake3.exe'}
        self.assertEqual(acceptance.disk_check(spec, delta)['status'], 'pass')
        for bad in (r'C:\Games\Start Menu\Programs\quake3.lnk',
                    r'C:\WINDOWS\Profiles\u000003e8\Downloads\quake3.lnk',
                    r'C:\WINDOWS\Profiles\u000003e8\..\Start Menu\Programs\quake3.lnk',
                    r'C:\WINDOWS\Profiles\\Start Menu\Programs\quake3.lnk'):
            self.assertFalse(win32_inventory.is_menu_link(bad), bad)
            self.assertFalse(win32_inventory.is_link(bad), bad)
        self.assertTrue(win32_inventory.is_link(r'C:\WINDOWS\Profiles\u000003e8\Documents\Desktop\game.lnk'))

    def rows(self):
        def acc(item, checks, items=None, title='t'):
            return {'item': item, 'title': title, 'blocking': True, 'checks': {k: {'status': v, 'items': 1} for k, v in checks.items()},
                    'steps': [], 'assertions': [], 'figures': {}, **({'items': items} if items else {})}
        return [
            {'case': 'acc-desktop-cd', 'outcome': 'pass', 'result': '/nonexistent/a/result.json',
             'evidence': {'acceptance': acc(1, {'boot': 'pass', 'cd': 'pass', 'cd-empty': 'known_fail'},
                                            {'1': {'checks': ['boot'], 'status': 'pass'},
                                             '4': {'checks': ['cd', 'cd-empty'], 'status': 'known_fail'}}),
                          'image': {'sha256': 'ab' * 32}, 'build_manifest': {'revision': 'r1', 'dirty': False},
                          'timing': {'host_monotonic_elapsed_seconds': 301.2}}},
            {'case': 'acc-dos-games', 'outcome': 'fail', 'evidence': {'reason': 'acceptance checks failed: doom',
                                                                     'acceptance': acc(3, {'doom': 'fail'})}},
            {'case': 'acc-netsurf-site-1', 'item': 5, 'title': 'site', 'outcome': 'not_run',
             'evidence': {'reason': 'site snapshots absent: 0 of 2'}},
            {'case': 'acc-installshield5', 'item': 9, 'title': 'is5', 'outcome': 'not_run',
             'evidence': {'reason': 'pending fx-is5boot: later'}},
        ]

    def test_summary_page_and_verdicts(self):
        rows = self.rows()
        rows[1]['evidence']['acceptance']['figures'] = {
            'doom-window-perf': {'samples': 12, 'exits_median': 900, 'exits_max': 1500, 'busy_pm_median': 950,
                                 'top_ports': [{'port': '03da', 'exits': 4000, 'us': 9000}], 'top_costs': [{'cause': 'vga_io', 'exits': 4000, 'us': 9000}]},
            'doom-end': {'count': 1, 'lines': [{'line': 3, 'text': 'diagnostic only'}], 'page': False}}
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            text = acceptance.write_summary('acc-t23', rows, Path(temp) / 'summary.txt')
            self.assertEqual((Path(temp) / 'summary.txt').read_text(), text)
        self.assertIn('image ' + 'ab' * 32 + '  build r1', text)
        self.assertIn('verdict BLOCKED: FAIL 1, NOT_RUN 2, PASS* 1', text)
        self.assertIn('blocking failures: acc-dos-games', text)
        self.assertIn('not run: acc-netsurf-site-1', text)
        self.assertIn('items: 1 PASS  3 FAIL  4 PASS*  5 NOT_RUN  9 NOT_RUN', text)
        self.assertIn('[1,4] PASS*    acc-desktop-cd - t (301 s)', text)
        self.assertIn('      item 4 PASS* (cd, cd-empty)', text)
        self.assertIn('reason: acceptance checks failed: doom', text)
        self.assertIn('doom-window-perf: samples=12 exits med=900 max=1500 busy_pm med=950 ports 03da:4000/9000us cost vga_io:9000us', text)
        self.assertNotIn('diagnostic only', text)
        self.assertIn('evidence: /nonexistent/a/serial.log', text)
        self.assertEqual(acceptance.verdict(rows[:1]), ('ACCEPTED', [], []))
        self.assertEqual(acceptance.verdict([rows[0], rows[3]])[0], 'ACCEPTED')      # a pending item does not block
        self.assertEqual(acceptance.verdict([rows[0], rows[2]])[0], 'INCOMPLETE')
        self.assertEqual(acceptance.verdict([])[0], 'INCOMPLETE')
        nonblocking = dict(rows[1], blocking=False)
        self.assertEqual(acceptance.verdict([rows[0], nonblocking])[0], 'ACCEPTED')

    def test_summarize_command(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            path = Path(temp) / 'summary.json'
            path.write_text(json.dumps({'suite': 'acc-t23', 'cases': self.rows()}))
            with patch('sys.stdout'):
                self.assertEqual(acceptance.main(['summarize', str(path)]), 0)
            self.assertIn('verdict BLOCKED', (Path(temp) / 'summary.txt').read_text())


class UninstallTests(unittest.TestCase):
    """fx-accuninst: the uninstall cases, their records and the absence probes of the run's C:."""
    CASES = ('acc-uninstall-dos', 'acc-uninstall-win32', 'acc-uninstall-bundled')
    IMAGE = r'C:\SYSTEM\DOS\UNIFIED.IMG'

    @classmethod
    def setUpClass(cls):
        raw = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        cls.cases = {c['id']: c for c in raw['cases']}
        cls.order = [c['id'] for c in raw['cases']]

    @staticmethod
    def c_format(source, prefix):
        """The C format string of a record (programs.c, main.c, app.c), as Python %."""
        match = re.search(r'"(\[control\] ' + re.escape(prefix) + r'[^"]*)\\n"', source)
        assert match, prefix
        return match[1].replace('%llu', '%d').replace('%08x', '%08x')

    def records(self):
        programs = (ROOT / 'apps/control/programs.c').read_text()
        main = (ROOT / 'apps/control/main.c').read_text()
        app = (ROOT / 'apps/control/app.c').read_text()
        summary = self.c_format(programs, 'programs count=')
        entry = self.c_format(programs, 'program index=')
        remove = self.c_format(programs, 'remove name=')
        begin = self.c_format(main, 'remove begin ')
        select = self.c_format(app, 'programs select ')
        u = '[user 61] '
        kernel = lambda source, prefix: re.search(r'klog\("(\[dosvm\] ' + re.escape(prefix) + r'[^"]*)"', source)[1]
        disk = (ROOT / 'src/kernel/vm/dosvm_disk.c').read_text()
        titles = (ROOT / 'src/kernel/vm/dosvm_titles.c').read_text()
        self.kernel = {'open': kernel(disk, 'desktop-c vm=%u generation=%u action=open'),
                       'close': kernel(disk, 'desktop-c vm=%u generation=%u action=close'),
                       'remove': kernel(titles, 'titles remove '), 'apply': kernel(titles, 'titles apply ')}
        return {'summary': u + summary % (57, 0, 9, 0x0a1b2c3d, 0, 0), 'summary-failed': u + summary % (0, 0, 0, 0, 0, -5),
                'summary-dos': lambda dos: u + summary % (57, 0, 9, 0x0a1b2c3d, dos, 0),
                'entry': lambda kind, protected, kb, name, index=12: u + entry % (index, kind, protected, kb, name),
                'select': lambda kind, name: u + select % (12, kind, 1, name),
                'begin': lambda kind, name: u + begin % (kind, name),
                'remove': lambda name, kind, result: u + remove % (name, kind, result)}

    @staticmethod
    def match(pattern, line, values):
        for name, value in values.items():
            pattern = pattern.replace('<<%s>>' % name, re.escape(value))
        return re.match(pattern, line)

    def test_cases_follow_the_installs_and_validate(self):
        last_install = max(i for i, n in enumerate(self.order) if n.startswith('acc-install-'))
        positions = [self.order.index(n) for n in self.CASES]
        self.assertEqual(positions, sorted(positions))
        self.assertGreater(min(positions), last_install)
        for name in self.CASES:
            self.assertEqual(acceptance.validate_case(self.cases[name]), 'acceptance')
        dos = self.cases['acc-uninstall-dos']
        self.assertNotIn('pending', dos)   # G1 commissioned: an active blocking case
        self.assertTrue(dos['blocking'] and dos['steps'])
        for name in self.CASES:
            c = self.cases[name]
            self.assertNotIn('pending', c)
            self.assertIs(c['disk']['menu_links'], False)
            self.assertTrue(acceptance.disk_probe(c['disk']))
        self.assertEqual(self.cases['acc-uninstall-bundled']['resets'], 1)

    def test_win32_patterns_match_the_record_formats(self):
        r = self.records()
        name = 'Ciuki Installer Fixture'
        steps = {s['name']: s for s in acceptance.expand_steps(self.cases['acc-uninstall-win32']['steps'])}
        values = {'inst': '41', 'cp': '61', 'un': '70', 'au': '71'}
        lines = {
            'inst-start': [r'[win32] start pid=41 exe=C:\System\Win32\Fixtures\ciuki-installer-fixture.exe pe=00000000:00010000 shims='],
            'inst-exit': ['[win32] exit pid=41 code=00000000 reason=normal peak_commit=1 peak_handles=2 threads=1'],
            'cp-list': ['[user 9] [desktop] launch name=control pid=61 error=0 ms=30', r['summary'], r['entry']('win32', 0, 0, name)],
            'rm-selected': [r['select']('win32', name)],
            'rm-begin': [r['begin']('win32', name)],
            'rm-uninstaller': [r'[win32] start pid=70 exe=C:\Program_Files\Ciuki_Installer_Fixture\uninstall.exe pe=00000000:00010000 shims=',
                               r'[win32] start pid=71 exe=C:\WINDOWS\TEMP\_nsu.tmp\Au_.exe pe=00000000:00010000 shims='],
            'rm-result': [r['remove'](name, 'win32', 0)],
            'list-after': [r['summary'], r['entry']('native', 1, 12, 'calc', 0)],
            'rm-close': ['[win32] exit pid=71 code=00000000 reason=normal peak_commit=1 peak_handles=2 threads=1']}
        for step, samples in lines.items():
            waits = acceptance.patterns(steps[step]['wait'], step)
            self.assertEqual(len(waits), len(samples), step)
            for pattern, line in zip(waits, samples):
                self.assertTrue(self.match(pattern, line, values), (step, pattern, line))
        failure = steps['rm-result']['fail'][0]
        self.assertTrue(self.match(failure, r['remove'](name, 'win32', -11), values))
        self.assertFalse(self.match(failure, r['remove'](name, 'win32', 0), values))
        self.assertTrue(self.match(steps['cp-list']['fail'][1], r['summary-failed'], values))
        leftover = {a['name']: a for a in self.cases['acc-uninstall-win32']['assertions']}['list-without-program']['pattern']
        self.assertTrue(self.match(leftover, r['entry']('win32', 0, 0, name), values))
        self.assertFalse(self.match(leftover, r['entry']('win32', 0, 0, name + ' 2'), values))
        wizard = steps['rm-result']['wizard']
        self.assertTrue(self.match(wizard['press_when'], '[user 9] [desktop] focus pid=71 window=5 titled=1 internal=0 app=win32', values))
        self.assertFalse(self.match(wizard['press_when'], '[user 9] [desktop] focus pid=61 window=4 titled=1 internal=0 app=control', values))

    def test_bundled_patterns_match_the_record_formats(self):
        r = self.records()
        name = 'Wolfenstein 3D (shareware)'
        c = self.cases['acc-uninstall-bundled']
        steps = {s['name']: s for s in acceptance.expand_steps(c['steps'])}
        values = {'cp': '61', 'cp2': '88', 'dos_pid': '70', 'dos2_pid': '90'}
        k = self.kernel
        lines = {'dos-vm': ['[launch-stage] name=dosbox pid=70 stage=vm-create window=Before',
                            '[dosvm-window] video vm=3 gen=1 vbe=0 width=640 height=400 text=1'],
                 'dos-closed': [k['close'] % (3, 1, 0, 0)],
                 'dos2-vm': ['[launch-stage] name=dosbox pid=90 stage=vm-create window=After',
                             '[dosvm-window] video vm=4 gen=1 vbe=0 width=640 height=400 text=1'],
                 'cp-list': ['[user 9] [desktop] launch name=control pid=61 error=0 ms=30', r['summary'],
                             r['entry']('bundled-dos', 0, 1384, name)],
                 'rm-selected': [r['select']('bundled-dos', name)],
                 'rm-begin': [r['begin']('bundled-dos', name)],
                 'rm-result': [r['remove'](name, 'bundled-dos', 0)],
                 'list-after': [r['summary'], r['entry']('bundled-dos', 0, 2000, 'DOOM (shareware)', 0)],
                 'cp2-list': ['[user 9] [desktop] launch name=control pid=88 error=0 ms=30', r['summary'],
                              r['entry']('bundled-dos', 0, 2000, 'DOOM (shareware)', 0)]}
        for step, samples in lines.items():
            for pattern, line in zip(acceptance.patterns(steps[step]['wait'], step), samples):
                self.assertTrue(self.match(pattern, line, values), (step, pattern, line))
        assertions = {a['name']: a for a in c['assertions']}
        for key in ('list-without-title', 'not-back-after-restart'):
            self.assertTrue(self.match(assertions[key]['pattern'], r['entry']('bundled-dos', 0, 1384, name), values))
            self.assertFalse(self.match(assertions[key]['pattern'], r['entry']('bundled-dos', 0, 1384, 'DOOM (shareware)'), values))
        self.assertTrue(self.match(assertions['other-titles-kept']['pattern'], r['entry']('bundled-dos', 0, 2000, 'DOOM (shareware)'), values))
        self.assertTrue(self.match(assertions['view-dropped-title-once']['pattern'], k['apply'] % (0, 2, 1, 0), values))
        self.assertFalse(self.match(assertions['view-dropped-title-once']['pattern'], k['apply'] % (0, 2, 0, 0), values))
        disk = c['disk']
        self.assertEqual(disk['unchanged'], [r'C:\SYSTEM\DOS\UNIFIED.IMG', r'C:\SYSTEM\DOS\UNIFIED.SHA'])
        self.assertIn(r'C:\WOLF3D', disk['dos_c']['absent'])
        self.assertIn(r'C:\GAME\KEEP\NOTE.TXT', disk['dos_c']['present'])
        self.assertNotIn('nested_absent', disk)   # G10: the base keeps the title
        # The removal targets the first catalogue title; its package and kernel directory.
        catalog = (ROOT / 'apps/desktop/catalog.h').read_text()
        self.assertIn('{"Wolfenstein 3D (shareware)", "Wolfenstein 3D", "\\\\WOLF3D\\\\WOLF3D.EXE", "tango-dos-game", 1}', catalog)
        self.assertIn('"wolf3d-shareware"', (ROOT / 'apps/control/programs.c').read_text())
        self.assertIn('{"WOLF3D","DOOM","QUAKE","WAR2","DUKE3D"}', (ROOT / 'src/kernel/fs/program_tree.c').read_text())

    def test_dos_patterns_match_the_record_formats(self):
        r = self.records()
        name = 'CIUKTEST (MS-DOS program)'
        c = self.cases['acc-uninstall-dos']
        steps = {s['name']: s for s in acceptance.expand_steps(c['steps'])}
        k = self.kernel
        values = {'cp': '61', 'dos_pid': '70'}
        lines = {'dos-vm': ['[launch-stage] name=dosbox pid=70 stage=vm-create window=Uninstall',
                            '[dosvm-window] video vm=3 gen=1 vbe=0 width=640 height=400 text=1'],
                 'dos-focus': ['[user 9] [desktop] focus pid=70 window=5 titled=1 internal=0 app=dosbox'],
                 'dos-closed': [k['close'] % (3, 1, 0, 0)],
                 'cp-list': ['[user 9] [desktop] launch name=control pid=61 error=0 ms=30', r['summary-dos'](1),
                             r['entry']('dos-c', 0, 96, name)],
                 'rm-selected': [r['select']('dos-c', name)],
                 'rm-begin': [r['begin']('dos-c', name)],
                 'rm-result': [k['remove'] % ('CIUKTEST', 96, 0), r['remove'](name, 'dos-c', 0)],
                 'list-after': [r['summary-dos'](0), r['entry']('native', 1, 12, 'calc', 0)]}
        for step, samples in lines.items():
            waits = acceptance.patterns(steps[step]['wait'], step)
            self.assertEqual(len(waits), len(samples), step)
            for pattern, line in zip(waits, samples):
                self.assertTrue(self.match(pattern, line, values), (step, pattern, line))
        self.assertFalse(self.match(steps['dos-closed']['wait'], k['close'] % (3, 1, 1, -5), values))
        self.assertTrue(self.match(steps['rm-result']['fail'][1], k['remove'] % ('CIUKTEST', 0, -16), values))
        assertions = {a['name']: a for a in c['assertions']}
        self.assertTrue(self.match(assertions['desktop-c-opened']['pattern'], k['open'] % (3, 1, 0, 0, 268435456, 1), values))
        self.assertFalse(self.match(assertions['desktop-c-opened']['pattern'], k['open'] % (3, 1, 0, 0, 268435456, 0), values))
        self.assertTrue(self.match(assertions['list-without-title']['pattern'], r['entry']('dos-c', 0, 96, name), values))
        self.assertTrue(self.match(assertions['listed-once-as-title']['pattern'], r['summary-dos'](1), values))
        typed = [a['text'] for a in steps['dos-commands']['actions'] if 'text' in a]
        self.assertIn(r'COPY C:\COMMAND.COM C:\GAME\CIUKTEST\CIUKTEST.COM', typed)
        self.assertFalse(any('CIUKOWN' in line for line in typed))  # inferred original-installer regression
        self.assertEqual(c['disk']['dos_c'], {'absent': [r'C:\GAME\CIUKTEST'],
                                              'present': [r'C:\GAME\KEEP\NOTE.TXT', r'C:\COMMAND.COM']})

    def test_custom_dos_ownership_probe(self):
        c = self.cases['acc-uninstall-dos-custom']
        acceptance.validate_case(c)
        commands = next(s['actions'] for s in c['steps'] if s.get('name') == 'dos-commands')
        typed = [a['text'] for a in commands if 'text' in a]
        self.assertIn(r'ECHO C:\TOOLS\SHARED>>C:\CIUKOWN\CIUKTEST.TMP', typed)
        self.assertIn(r'ECHO O C:\TOOLS\SHARED\CIUKTEST.COM>>C:\CIUKOWN\CIUKTEST.TMP', typed)
        self.assertFalse(any('NOTE.TXT>>' in line for line in typed))
        self.assertEqual(c['disk']['dos_c']['present'], [r'C:\TOOLS\SHARED\NOTE.TXT', r'C:\COMMAND.COM'])
        self.assertIn(r'C:\CIUKOWN\CIUKTEST.OWN', c['disk']['dos_c']['absent'])
        self.records()
        steps = {s['name']: s for s in acceptance.expand_steps(c['steps'])}
        self.assertTrue(self.match(steps['rm-result']['wait'][0],
                                   self.kernel['remove'] % ('OWN:CIUKTEST', 96, 0), {'cp': '61'}))

    def test_dos_c_and_unchanged_checks(self):
        spec = {'menu_links': False, 'unchanged': [r'C:\SYSTEM\DOS\UNIFIED.IMG'],
                'dos_c': {'absent': [r'C:\WOLF3D'], 'present': [r'C:\GAME\KEEP\NOTE.TXT']}}
        acceptance.validate_case(case(disk=spec, steps=[{'name': 'go', 'wait': '^L:CPU signature='}]))
        good = {'paths': [{'path': r'C:\WOLF3D', 'want': 'absent', 'present': False},
                          {'path': r'C:\GAME\KEEP\NOTE.TXT', 'want': 'present', 'present': True}], 'journal': 'x'}
        delta = {'added': [], 'changed': [{'path': r'C:\SYSTEM\DOS\GONE1.FLG', 'kind': 'file'}], 'removed': [], 'probe': {'dos_c': good}}
        self.assertEqual(acceptance.disk_check(spec, delta)['status'], 'pass')
        for bad in ({**delta, 'changed': [{'path': r'C:\System\DOS\UNIFIED.IMG', 'kind': 'file'}]},
                    {**delta, 'removed': [{'path': r'C:\SYSTEM\DOS\UNIFIED.IMG', 'kind': 'file'}]},
                    {**delta, 'probe': {'dos_c': {'paths': [dict(good['paths'][0], present=True), good['paths'][1]]}}},
                    {**delta, 'probe': {'dos_c': {'paths': [good['paths'][0], dict(good['paths'][1], present=False)]}}},
                    {**delta, 'probe': {'dos_c': {'error': 'no desktop DOS Box C: journal for the base', 'paths': []}}},
                    {**delta, 'probe': {}}):
            with self.subTest(bad=bad):
                self.assertEqual(acceptance.disk_check(spec, bad)['status'], 'fail')
        self.assertEqual(acceptance.disk_probe(spec), {'dos_c': spec['dos_c']})
        for wrong in ({'dos_c': {}}, {'dos_c': {'absent': ['WOLF3D']}}, {'dos_c': {'other': [r'C:\X']}},
                      {'unchanged': ['relative']}):
            with self.subTest(wrong=wrong), self.assertRaises(res.Refusal):
                acceptance.validate_case(case(disk={'menu_links': False, **wrong}, steps=[{'name': 'go', 'wait': '^L:CPU signature='}]))

    def test_disk_spec_validation(self):
        good = {'menu_links': False, 'absent': [r'^C:\\Gone$']}
        steps = [{'name': 'go', 'wait': '^L:CPU signature='}]
        acceptance.validate_case(case(disk=good, steps=steps))
        for bad in ({'menu_links': False},
                    {'absent': [r'C:\\Gone$']},
                    {'registry_absent': ['^HKLM\\\\X$'] * 33},
                    {'text_absent': [{'path': 'relative.txt', 'pattern': '^x'}]},
                    {'text_absent': [{'path': r'C:\x.txt', 'pattern': 'x'}]},
                    {'nested_absent': {'image': r'C:\SYSTEM\DOS\UNIFIED.IMG', 'paths': []}},
                    {'nested_absent': {'image': r'C:\SYSTEM\DOS\UNIFIED.IMG', 'paths': ['WOLF3D']}},
                    {'absent': [r'^C:\\Gone$'], 'unknown': 1}):
            with self.subTest(bad=bad), self.assertRaises(res.Refusal):
                acceptance.validate_case(case(disk=bad, steps=steps))
        self.assertIsNone(acceptance.disk_probe({'files': [{'path': r'C:\x'}]}))

    def test_registry_present_probe(self):
        """fx-inst-acceptance: `registry_present` needs every expression to match a committed hive key."""
        uninstall = 'HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CiukiShellAudit'
        keys = {uninstall.upper(): (uninstall, {})}
        spec = {'menu_links': False, 'registry_present': [r'^HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CiukiShellAudit$']}
        acceptance.validate_case(case(disk=spec, steps=[{'name': 'go', 'wait': '^L:CPU signature='}]))
        self.assertEqual(acceptance.disk_probe(spec), {'registry_present': spec['registry_present']})
        probe = win32_inventory.probe(None, {}, keys, acceptance.disk_probe(spec))
        self.assertEqual(probe['registry_present'][0]['count'], 1)
        self.assertEqual(acceptance.disk_check(spec, {'probe': probe})['status'], 'pass')
        gone = win32_inventory.probe(None, {}, {}, acceptance.disk_probe(spec))
        self.assertEqual(gone['registry_present'][0]['count'], 0)
        self.assertEqual(acceptance.disk_check(spec, {'probe': gone})['status'], 'fail')
        self.assertEqual(acceptance.disk_check(spec, {})['status'], 'fail')   # the probe never ran
        for probe_result, wanted in ((probe, 'disk registry_present: present'), (gone, 'disk registry_present: missing: ')):
            text = acceptance.describe({'outcome': 'fail', 'case': 'x', 'evidence': {'acceptance': {
                'item': 9, 'title': 't', 'checks': {}, 'steps': [], 'assertions': [], 'figures': {},
                'disk': acceptance.disk_check(spec, {'probe': probe_result})}}})
            self.assertTrue(any(line.startswith(wanted) for line in text), text)
        for bad in ({'registry_present': ['^HKLM\\\\X$'] * 33}, {'registry_present': ['(']}):
            with self.subTest(bad=bad), self.assertRaises(res.Refusal):
                acceptance.validate_case(case(disk={'menu_links': False, **bad}, steps=[{'name': 'go', 'wait': '^L:CPU signature='}]))

    def test_absence_probe_and_check(self):
        texts = {r'C:\SYSTEM\SECURITY\REGISTRY\MACHINE\PROGRAMS.REG':
                 b'; ciuki-registry generation=4\n[Programs]\n[Programs\\BundledGames]\n[Programs\\BundledGames\\doom-shareware]\nInstalled = 1\n'}
        class Volume:
            def content(self, record):
                return texts[record['path'].upper()]
        def row(path, directory=False):
            return {'path': path, 'directory': directory, 'size': 1, 'first': 3, 'stamp': 1}
        files = {p.upper(): row(p, d) for p, d in ((r'C:\Program Files\Kept', True), (r'C:\WINDOWS\Desktop\Kept.lnk', False),
                                                    (r'C:\System\Security\Registry\Machine\Programs.reg', False))}
        keys = {'HKLM\\SOFTWARE\\MICROSOFT\\WINDOWS\\CURRENTVERSION\\UNINSTALL\\KEPT':
                ('HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Kept', {})}
        spec = {'menu_links': False, 'absent': [r'^C:\\Program Files\\Gone(?:\\|$)', r'^C:\\.*\\Gone\.lnk$'],
                'registry_absent': [r'^HK(?:LM|U\\[^\\]+)\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Gone$'],
                'text_absent': [{'path': r'C:\System\Security\Registry\Machine\Programs.reg',
                                 'pattern': r'^\[Programs\\BundledGames\\wolf3d-shareware\]'}]}
        probe = win32_inventory.probe(Volume(), files, keys, acceptance.disk_probe(spec))
        verdict = acceptance.disk_check(spec, {'added': [], 'changed': [], 'links': [], 'menu_links': [], 'probe': probe})
        self.assertEqual(verdict['status'], 'pass', verdict)
        # Each leftover kind fails the check on its own.
        leftovers = [(dict(files, **{r'C:\PROGRAM FILES\GONE\A.EXE': row(r'C:\Program Files\Gone\a.exe')}), keys, dict(texts)),
                     (dict(files, **{r'C:\WINDOWS\PROFILES\U1\DESKTOP\GONE.LNK': row(r'C:\WINDOWS\Profiles\u1\Desktop\Gone.lnk')}), keys, dict(texts)),
                     (files, dict(keys, x=('HKU\\u1\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\gone', {})), dict(texts)),
                     (files, keys, {k: v + b'[Programs\\BundledGames\\wolf3d-shareware]\n' for k, v in texts.items()})]
        for leftover_files, leftover_keys, leftover_texts in leftovers:
            texts_backup = dict(texts); texts.clear(); texts.update(leftover_texts)
            probe = win32_inventory.probe(Volume(), leftover_files, leftover_keys, acceptance.disk_probe(spec))
            texts.clear(); texts.update(texts_backup)
            with self.subTest(probe=probe):
                self.assertEqual(acceptance.disk_check(spec, {'probe': probe})['status'], 'fail')
        # A probe that never ran, or a registry root that is missing, proves nothing.
        self.assertEqual(acceptance.disk_check(spec, {})['status'], 'fail')
        missing = {k: v for k, v in files.items() if not k.endswith('PROGRAMS.REG')}
        self.assertEqual(acceptance.disk_check(spec, {'probe': win32_inventory.probe(Volume(), missing, keys, spec)})['status'], 'fail')
        text = acceptance.describe({'outcome': 'fail', 'case': 'x', 'evidence': {'acceptance': {
            'item': 9, 'title': 't', 'checks': {}, 'steps': [], 'assertions': [], 'figures': {},
            'disk': acceptance.disk_check(spec, {'probe': win32_inventory.probe(Volume(), leftovers[0][0], keys, spec)})}}})
        self.assertIn('disk absent: still present: C:\\Program Files\\Gone\\a.exe', '\n'.join(text) if isinstance(text, list) else text)

    @unittest.skipUnless(shutil.which('mkfs.fat') and shutil.which('mmd'), 'dosfstools and mtools required')
    def test_nested_unified_base(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            env = dict(os.environ, MTOOLS_SKIP_CHECK='1')
            inner = Path(temp) / 'inner.img'
            with inner.open('wb') as stream:
                stream.truncate(16 * 1024 * 1024)
            subprocess.run(['mkfs.fat', '--invariant', '-F', '16', '-s', '2', inner], check=True, capture_output=True, env=env)
            for name in ('WOLF3D', 'DOOM'):
                subprocess.run(['mmd', '-i', inner, '::/' + name], check=True, env=env)
            data = inner.read_bytes()
            mbr = bytearray(512); mbr[510:512] = b'\x55\xaa'; mbr[0x1be + 4] = 0x0e
            struct.pack_into('<II', mbr, 0x1be + 8, 63, len(data) // 512)
            for label, image in (('partitioned', bytes(mbr) + bytes(62 * 512) + data), ('superfloppy', data)):
                path = Path(temp) / (label + '.img'); path.write_bytes(image)
                class Outer:
                    def __init__(self, stream):
                        self.stream, self.offset = stream, 0
                    def chain(self, first):
                        return list(range(first, first + (len(image) + 4095) // 4096))
                    def cluster_offset(self, cluster):
                        return (cluster - 2) * 4096
                    def read(self, at, length):
                        self.stream.seek(at); return self.stream.read(length)
                files = {self.IMAGE: {'path': self.IMAGE, 'directory': False, 'size': len(image), 'first': 2}}
                spec = {'nested_absent': {'image': self.IMAGE, 'paths': [r'C:\WOLF3D', r'C:\QUAKE']}}
                with path.open('rb') as stream, self.subTest(label=label):
                    probe = win32_inventory.probe(Outer(stream), files, {}, spec)
                    self.assertEqual(probe['nested_absent']['paths'], [{'path': r'C:\WOLF3D', 'present': True},
                                                                      {'path': r'C:\QUAKE', 'present': False}])
                    self.assertEqual(acceptance.disk_check(spec, {'probe': probe})['status'], 'fail')
                    spec['nested_absent']['paths'] = [r'C:\QUAKE']
                    self.assertEqual(acceptance.disk_check(spec, {'probe': win32_inventory.probe(Outer(stream), files, {}, spec)})['status'], 'pass')
            fragmented = {self.IMAGE: {'path': self.IMAGE, 'directory': False, 'size': 8192, 'first': 2}}
            class Broken:
                stream, offset = None, 0
                def chain(self, first):
                    return [2, 4]
            probe = win32_inventory.probe(Broken(), fragmented, {}, {'nested_absent': {'image': self.IMAGE, 'paths': [r'C:\WOLF3D']}})
            self.assertIn('not contiguous', probe['nested_absent']['error'])
            self.assertEqual(acceptance.disk_check({'nested_absent': {'image': self.IMAGE, 'paths': [r'C:\WOLF3D']}},
                                                   {'probe': probe})['status'], 'fail')


class SelftestAcceptanceTests(Base):
    # Serial line 448 quoted in integration-11 run 29674d44/result.json.
    ADMISSION = (b'CIUKI_TEST v=1 run=8defb872 seq=000030 probe=vm-window event=DATA group=admission '
                 b'free=450666496 reserved=0 resident=0 outstanding=0 request=50331648 headroom=33554432 admitted=1')

    @staticmethod
    def definition():
        return copy.deepcopy(next(c for c in json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases']
                                  if c['id'] == 'acc-selftest'))

    @staticmethod
    def fixtures(changes=None, dos_records=False):
        folder = ROOT / 'tests/host/fixtures/selftest'
        log = (folder / 't23.txt').read_text()
        serial = (folder / 't23.serial').read_text()
        # Change paired fixture observations and their totals, preserving the
        # recorded continuations and details. Only use short first records.
        for check, (status, reason) in (changes or {}).items():
            log = re.sub(r'^PASS ' + re.escape(check) + r' ms=(\d+)[^\n]*',
                         lambda m: '%s %s ms=%s reason=%s' % (status.upper(), check, m[1], reason), log, flags=re.M)
            serial = re.sub(r'(check=' + re.escape(check) + r' status=)pass ms=(\d+)[^\n]*',
                            lambda m: m[1] + '%s ms=%s reason=%s' % (status, m[2], reason), serial)
            serial = re.sub(r'^CIUKI_TEST [^\n]* check=' + re.escape(check) + r' part=\d+[^\n]*\n', '', serial, flags=re.M)
        parsed = st.report.parse_log(log)
        c = parsed['counts']
        totals = 'passed=%d failed=%d skipped=%d checks=%d ms=%d' % (
            c['passed'], c['failed'], c['skipped'], c['checks'], parsed['summary']['ms'])
        log = re.sub(r'^SUMMARY .*$', 'SUMMARY ' + totals, log, flags=re.M)
        log = re.sub(r'^Self-test complete: .*$', 'Self-test complete: %d passed, %d failed, %d skipped' % (
            c['passed'], c['failed'], c['skipped']), log, flags=re.M)
        serial = re.sub(r'event=END .*', 'event=END status=%s %s' % ('FAIL' if c['failed'] else 'PASS', totals), serial)
        serial = serial.encode('ascii')
        if dos_records:
            rows = []
            for row in serial.splitlines():
                if b'check=dos.window status=' in row:
                    rows.append(SelftestAcceptanceTests.ADMISSION.replace(b'run=8defb872', b'run=0badf00d'))
                if b'check=dos.return status=' in row:
                    # The ordinary VM's guest, verbose and lifecycle records
                    # share the controller's run and sequence in output.c.
                    for fields in (b'group=guest vm=1 generation=1 part=1 parts=1 data=465354455354',
                                   b'group=vm_perf_disk vm=1 gen=1 n=1 reads=1 bytes=512 max=1 hits=0',
                                   b'group=vm_stop vm=1 generation=1 reason=0 vector=0 eip=00000000 address=00000000 error=0 code=0000000000000000',
                                   b'group=vm_cleanup vm=1 generation=1 data_loss=0 error=0'):
                        rows.append(b'CIUKI_TEST v=1 run=0badf00d seq=000000 probe=vm-window event=DATA ' + fields)
                rows.append(row)
            serial = b'\n'.join(re.sub(rb' seq=\d+ ', b' seq=%06d ' % i, row)
                                for i, row in enumerate(rows, 1)) + b'\n'
        return log, serial

    def test_case_definition_census_and_budget(self):
        c = self.definition()
        self.assertEqual(runner.case_kind(c), 'acceptance')
        self.assertEqual(c['profile'], 'qemu-t23')
        self.assertEqual(c['timeout'], 2100)
        self.assertEqual(c['selftest'], {'known_failures': {}})
        steps = acceptance.expand_steps(c['steps'])
        self.assertEqual(steps[0]['actions'], [{'keys': 't'}])
        self.assertEqual(steps[-2]['wait'], st.END)
        self.assertEqual(steps[-1]['wait'], st.LOG_END)
        args, _ = runner.qemu_args('/qemu', PROFILE, c, '12345678', self.dir / 'run.qcow2', self.dir / 'bios')
        self.assertNotIn('-fw_cfg', args)
        self.assertIn('i82559er,netdev=ciuknet0,mac=52:54:00:12:34:56,romfile=', args)
        source = (ROOT / 'src/kernel/core/selftest_checks.c').read_text()
        table = source[source.index('const struct selftest_check selftest_phase1[]'):]
        self.assertEqual(tuple(re.findall(r'\{ "([^"]+)", \d+, \w+ \}', table)), st.CHECKS)
        suite = runner.load_suite('acc-t23')['cases']
        extra = [c for c in suite if 'dos_game' in c or 'guests' in c or c['id'].startswith(('acc-install-', 'acc-uninstall-'))]
        # A promoted installer is bounded by its measured run (lead 2026-10-30):
        # min(7200, max(2400, ceil(1.5 * measured_seconds))); the others keep 2400 s.
        for c in extra:
            if 'dos_install' in c:
                self.assertEqual(c['timeout'], min(7200, max(2400, -(-3 * c['dos_install']['measured_seconds'] // 2))), c['id'])
        allowance = sum(c['timeout'] if 'dos_install' in c else 2400 for c in extra)
        allowance += sum(c['timeout'] for c in suite if 'browser_download' in c)
        # fx-beta-acc-dd8 (lead 2026-11-03): the indexed DirectDraw gates carry their own budget.
        allowance += sum(c['timeout'] for c in suite if c['id'].startswith('acc-indexed-ddraw-'))
        # fx-beta-dosproof adds one bounded supplemental extender fixture.
        allowance += sum(c['timeout'] for c in suite if c.get('dos_extenders'))
        # Certificate refusals are independent bounded boots beside the
        # snapshot cases; they do not consume the original trial budget.
        allowance += sum(c['timeout'] for c in suite if 'browser_certificate' in c)
        # fx-betacases (beta item 12): the Win16 install-and-run gate is one more bounded boot.
        allowance += sum(c['timeout'] for c in suite if c['id'] == 'acc-win16-install')
        self.assertEqual(7200 * 4 + allowance - sum(c['timeout'] for c in suite), 60)

    def test_pass_allowed_skip_known_fail_fail_and_summary(self):
        spec = self.definition()['selftest']
        log, serial = self.fixtures({'power.thinkpad_ec': ('skip', 'not_a_thinkpad')})
        ok = st.evaluate(log, serial, spec)
        self.assertEqual(ok['status'], 'pass', ok)
        self.assertEqual(ok['counts'], {'PASS': 40, 'SKIP': 2, 'PASS*': 0, 'FAIL': 0})   # fx-gap61 round 4: 42 checks
        self.assertIn('PASS=40 SKIP=2 PASS*=0 FAIL=0 first_failure=-', st.describe(ok))
        log, serial = self.fixtures({'desktop.start': ('fail', 'tcg_fixture')})
        failed = st.evaluate(log, serial, spec)
        self.assertEqual(failed['status'], 'fail')
        self.assertEqual(failed['first_failure'], 'desktop.start')
        self.assertEqual(failed['counts']['FAIL'], 1)
        self.assertIn('first_failure=desktop.start', st.describe(failed))
        spec['known_failures']['desktop.start'] = {'directive': 'fixture-directive', 'reason': 'tcg_fixture'}
        known = st.evaluate(log, serial, spec)
        self.assertEqual(known['status'], 'known_fail', known)
        self.assertEqual(known['counts']['PASS*'], 1)
        self.assertIn('PASS*: desktop.start (fixture-directive)', st.describe(known))
        spec['known_failures']['desktop.start']['reason'] = 'another_defect'
        self.assertEqual(st.evaluate(log, serial, spec)['status'], 'fail')
        for evidence, label in ((ok, 'PASS'), (known, 'PASS*'), (failed, 'FAIL')):
            s = acceptance.Session(self.definition(), '00000000', self.dir)
            for state in s.state:
                state['status'] = 'pass'
            result = {'outcome': 'pass'}
            summary = s.finish(result, selftest=evidence)
            row = {'case': 'acc-selftest', 'outcome': result['outcome'], 'evidence': result}
            self.assertEqual(summary['checks']['selftest']['status'], evidence['status'])
            self.assertEqual(acceptance.outcome_label(row), label)
            text = acceptance.write_summary('acc-t23', [row], self.dir / 'summary.txt')
            self.assertIn(st.describe(evidence), text)

    def test_unexpected_skip_and_invalid_evidence_cannot_be_known_failures(self):
        spec = self.definition()['selftest']
        for check, reason in [('desktop.start', 'no_desktop'), ('power.thinkpad_ec', 'not_built'),
                              ('security.registry_backup', 'no_answer'), ('audio.device', 'no_device')]:
            log, serial = self.fixtures({check: ('skip', reason)})
            out = st.evaluate(log, serial, spec)
            self.assertEqual((out['status'], out['first_failure']), ('fail', check), out)
        log, serial = self.fixtures()
        bad_pairs = [
            ('', serial), (log + 'RUNNING dos.window\n', serial),
            (log, serial.replace(b'run=0badf00d', b'run=11111111')),
            (log, serial.replace(b'build=12345678', b'build=87654321')),
            (log, serial.replace(b'event=END', b'event=DATA')),
            (log, serial[:serial.rfind(b'CIUKI_TEST')]),
            (log.replace('error=0\n', 'error=5\n'), serial),
            (log.replace('PASS desktop.start', 'PASS other.check'), serial),
            (log, serial.replace(b'passed=41', b'passed=40')),
            (log, serial.replace(b'kind=uhci', b'kind=ohci')),
        ]
        for disk, capture in bad_pairs:
            with self.subTest(disk=disk[:30], capture=capture[-100:]):
                out = st.evaluate(disk, capture, spec)
                self.assertEqual(out['status'], 'fail', out)
                self.assertTrue(out['problems'], out)
                self.assertTrue(out['first_failure'].startswith('evidence:'), out)

    def test_profile_policy_validation_and_narrow_record_exception(self):
        for field, value in [('selftest', None), ('profile', 'qemu-desktop-2002'), ('devices', {}),
                             ('selftest', {'known_failures': {'desktop.start': {'directive': 'x'}}})]:
            c = self.definition(); c[field] = value
            with self.assertRaises(res.Refusal): acceptance.validate_case(c)
        c = self.definition(); del c['selftest']
        with self.assertRaises(res.Refusal): acceptance.validate_case(c)
        line = self.fixtures()[1].splitlines()[0]
        normal = acceptance.Timeline('host'); normal.feed(line)
        self.assertIsNotNone(normal.failure)
        special = acceptance.Session(self.definition(), 'host', self.dir).parser
        special.feed(line)
        self.assertIsNone(special.failure)
        special.feed(line.replace(b'probe=selftest', b'probe=other'))
        self.assertIsNotNone(special.failure)

    def test_dos_runtime_data_is_allowed_only_in_selftest(self):
        normal = acceptance.Timeline('host')
        normal.feed(self.ADMISSION)
        self.assertIsNotNone(normal.failure)
        special = acceptance.Session(self.definition(), 'host', self.dir).parser
        special.feed(self.ADMISSION)
        self.assertIsNone(special.failure)
        log, serial = self.fixtures(dos_records=True)
        for row in serial.splitlines():
            special.feed(row)
        self.assertIsNone(special.failure)
        self.assertEqual(st.evaluate(log, serial, self.definition()['selftest'])['status'], 'pass')
        log, serial = self.fixtures({'dos.return': ('fail', 'exit_forced')}, dos_records=True)
        failed = st.evaluate(log, serial, self.definition()['selftest'])
        self.assertEqual((failed['status'], failed['first_failure']), ('fail', 'dos.return'))

    def test_dos_runtime_exception_keeps_probe_and_failure_guards(self):
        denied = [self.ADMISSION.replace(b'probe=vm-window', b'probe=' + name)
                  for name in (b'vm-boot', b'vm-fullscreen', b'vm-game', b'other')]
        denied += [self.ADMISSION.replace(b'event=DATA', b'event=' + event)
                   for event in (b'BEGIN', b'END', b'ARM', b'ERROR')]
        denied += [self.ADMISSION.replace(b'v=1', b'v=2'),
                   self.ADMISSION.replace(b'run=8defb872', b'run=invalid'),
                   self.ADMISSION.replace(b'seq=000030', b'seq=invalid'),
                   self.ADMISSION.replace(b'group=admission ', b'group=admission! '),
                   self.ADMISSION.replace(b'group=admission ', b''),
                   b'Ciuki VMM panic: failure', b'Ciuki VMM double fault',
                   b'L:SELECT_SOURCE=bootcfg']
        for row in denied:
            with self.subTest(row=row):
                special = acceptance.Session(self.definition(), 'host', self.dir).parser
                special.feed(row)
                self.assertIsNotNone(special.failure)
        explicit = acceptance.Timeline('host', selftest=True, forbid=(r'^CIUKI_TEST .* group=admission ',))
        explicit.feed(self.ADMISSION)
        self.assertIsNotNone(explicit.failure)

    def test_loader_t_and_wait_for_final_write(self):
        c = self.definition()
        s, qmp = self.session(c)
        log, serial = self.fixtures(dos_records=True)
        for line in ['L:CPU signature=00000673', 'SELECT_READY']:
            s.parser.feed(line.encode())
        s.tick(0, qmp)
        self.assertIn('t', qmp.pressed())
        for line in ['L:SELFTEST=1', *boot_lines()[:2]]:
            s.parser.feed(line.encode())
        for line in serial.splitlines()[:-1]:
            s.parser.feed(line)
        for now in range(1, 6): s.tick(now, qmp)
        self.assertFalse(s.done)
        self.assertEqual(s.pending()['step'], 'st-log')
        s.parser.feed(serial.splitlines()[-1])
        for now in range(6, 10): s.tick(now, qmp)
        self.assertTrue(s.done, s.pending())
        self.assertIsNone(s.failed)

    def test_readonly_fat_extraction_and_own_record_timing(self):
        log, serial = self.fixtures()
        volume, image = self.fat_fixture(log.encode('ascii'))
        (self.dir / 'serial.log').write_bytes(serial)
        from contextlib import contextmanager
        calls = []
        class Host:
            @contextmanager
            def export_readonly(host, overlay, directory, offset, size):
                calls.append((overlay, offset, size))
                yield volume
        timeline = acceptance.Timeline('different-host-id', selftest=True)
        clock = iter(range(len(serial.splitlines())))
        timeline.clock = lambda: next(clock)
        for line in serial.splitlines(): timeline.feed(line)
        overlay = self.dir / 'run.qcow2'
        out = st.extract(Host(), image, overlay, self.dir, self.definition()['selftest'], timeline)
        self.assertEqual(out['status'], 'pass', out)
        self.assertEqual(out['timing']['host_seconds'], 80)
        self.assertEqual(out['timing']['guest_ms'], 53346)
        self.assertEqual(calls, [(overlay, 512, 6000 * 512)])
        self.assertEqual((self.dir / 'SELFTEST.LOG').read_text(), log)
        self.assertEqual(volume.read_bytes()[0:3], b'\xeb\x3c\x90')
        # Corrupt/missing report evidence fails closed.
        with volume.open('r+b') as stream:
            stream.seek(25 * 512); stream.write(b'\0' * 32)
        missing = st.extract(Host(), image, overlay, self.dir, self.definition()['selftest'], timeline)
        self.assertEqual(missing['status'], 'fail')
        self.assertIn('missing C:', missing['first_failure'])

    def fat_fixture(self, payload):
        """Small authored FAT16 partition, real reader/cluster chain, no tools."""
        data = bytearray(6000 * 512)
        data[:3] = b'\xeb\x3c\x90'
        struct.pack_into('<HBHBHHBHHHII', data, 11, 512, 1, 1, 1, 16, 6000, 0xf8, 24, 32, 64, 0, 0)
        data[510:512] = b'\x55\xaa'
        def entry(at, name, attr, cluster, size=0):
            data[at:at + 11] = name
            data[at + 11] = attr
            struct.pack_into('<H', data, at + 26, cluster)
            struct.pack_into('<I', data, at + 28, size)
        entry(25 * 512, b'SYSTEM     ', 0x10, 2)
        entry(26 * 512, b'LOGS       ', 0x10, 3)
        entry(27 * 512, b'SELFTESTLOG', 0x20, 4, len(payload))
        clusters = (len(payload) + 511) // 512
        for cluster in range(2, 4 + clusters):
            nxt = cluster + 1 if 4 <= cluster < 3 + clusters else 0xffff
            struct.pack_into('<H', data, 512 + cluster * 2, nxt)
        data[28 * 512:28 * 512 + len(payload)] = payload
        volume = self.dir / 'volume.raw'; volume.write_bytes(data)
        mbr = bytearray(512); mbr[510:512] = b'\x55\xaa'
        struct.pack_into('<II', mbr, 454, 1, 6000)
        image = self.dir / 'canonical.raw'; image.write_bytes(mbr)
        return volume, image


class SuiteTests(unittest.TestCase):
    """tests/suites/acc-t23.json: the owner's list, in order, fully declared."""
    @classmethod
    def setUpClass(cls):
        cls.suite = runner.load_suite('acc-t23')
        cls.raw = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())

    def test_runtime_session_startup_and_first_win32_predicates(self):
        case = next(c for c in self.raw['cases'] if c['id'] == 'acc-desktop-cd')
        acceptance.validate_case(case)
        assertions = {a['name']: a for a in case['assertions']}
        records = {
            'boot-logon-session': '[user 35] [logon] session 1 running uid=1000 start_ms=1224',
            'boot-startup-snapshot': '[console] startup: snapshot ready entries=2',
            'boot-first-win32': '[win32] start pid=52 exe=C:\\WINDOWS\\CDPLAYER.EXE pe=00000000:00010000 shims=',
        }
        for name, line in records.items():
            pattern = assertions[name]['pattern'].replace('<<boot_win32>>', '52')
            self.assertIsNotNone(re.search(pattern, line), name)
        self.assertIsNone(re.search(assertions['boot-startup-snapshot']['pattern'], '[console] startup: snapshot failed: 32'))
        steps = {s.get('name'): s for s in case['steps']}
        self.assertEqual(steps['b1-session-startup']['since'], 'boot')
        self.assertEqual(steps['b1-win32-command']['actions'][0]['text'], r'C:\WINDOWS\CDPLAYER.EXE')
        self.assertEqual(steps['b1-win32-window']['actions'], [{'keys': 'alt+f4'}])

    def test_accounts_autologon_keeps_the_first_boot_runtime_checks(self):
        boot = next(c for c in self.raw['cases'] if c['id'] == 'acc-desktop-cd')
        accounts = next(c for c in self.raw['cases'] if c['id'] == 'acc-accounts')
        acceptance.validate_case(accounts)
        steps = {s.get('name'): s for s in accounts['steps']}
        for step in boot['steps']:
            if step.get('name', '').startswith(('b1-session-', 'b1-win32-')):
                self.assertEqual(steps[step['name']], {**step, 'check': 'autologon'})
        assertions = {a['name']: a for a in accounts['assertions']}
        for name in ('boot-logon-session', 'boot-startup-snapshot', 'boot-first-win32'):
            self.assertEqual(assertions[name]['check'], 'autologon')
        pattern = assertions['boot-logon-session']['pattern'].replace('<<b1_session>>', '1')
        self.assertRegex('[user 35] [logon] session 1 running uid=1000 start_ms=1224', pattern)
        self.assertNotRegex('[user 35] [logon] session 2 running uid=1001 start_ms=2400', pattern)

    def test_the_owner_list_in_order(self):
        self.assertTrue(self.suite['acceptance'])
        self.assertNotIn('prerequisites', self.raw)
        ids = [c['id'] for c in self.suite['cases']]
        original = ['acc-desktop-cd', 'acc-quake3', 'acc-dos-games', 'acc-netsurf-site-1', 'acc-netsurf-site-2',
                    'acc-safe-restart-shutdown', 'acc-installshield5']
        self.assertEqual(ids[:len(original)], original)
        additions = ids[len(original):]
        self.assertIn('acc-accounts', additions)
        self.assertEqual(len([c for c in self.suite['cases'] if c.get('dos_game')]), 20)
        self.assertEqual(len([c for c in self.suite['cases'] if c.get('dos_extenders')]), 1)
        self.assertGreaterEqual(len([i for i in additions if i.startswith('acc-ipx-')]), 6)
        covered = set()
        for c in self.suite['cases']:
            covered |= {int(n) for n in c.get('items', {str(c['item']): []})}
            self.assertEqual(c['profile'], 'qemu-t23')
            self.assertTrue(c['title'])
        self.assertEqual(covered, set(range(1, 19)))   # sec-user-06: items 10..18 are the account trials
        self.assertEqual(self.suite['cases'][0]['gate'], 'boot')

    def test_cases_are_valid_and_bounded(self):
        total = 0
        for c in self.suite['cases']:
            with self.subTest(case=c['id']):
                kind = runner.case_kind(c)
                total += c['timeout']
                if kind == 'acceptance':
                    if 'guests' in c:
                        self.assertEqual(len(c['guests']), 2)
                        for guest in c['guests']:
                            self.assertEqual(runner.case_kind(guest), 'acceptance')
                            self.assertEqual(guest['steps'][0]['template'], 'boot')
                        continue
                    steps = acceptance.expand_steps(c['steps'])
                    if c['id'].startswith('acc-install-'):
                        self.assertTrue(steps)
                        if 'dos_install' in c:
                            self.assertNotIn('pending', c)
                            self.assertTrue(c['dos_install']['steps'])
                        else:
                            self.assertEqual(c['pending']['directive'], 'fx-games20c')
                            self.assertEqual(c['pending']['requires'], [])
                    else:
                        self.assertEqual(bool(steps), not c.get('pending'))
                    if steps and 'browser_download' not in c:
                        self.assertIn(c['steps'][0].get('template'), ('boot', 'boot-safe', 'boot-selftest'))
                    for step in steps:
                        for action in step.get('actions', []):
                            if 'keys' in action:
                                for k in (action['keys'] if isinstance(action['keys'], list) else [action['keys']]):
                                    acceptance.chord(k)
                else:
                    self.assertEqual(kind, 'probe')
                    request = c['selector'].format(run_id='12345678')
                    self.assertLessEqual(len(request), 64)
                    parsed = loader_model.selector(request, 'fw_cfg', True)
                    self.assertEqual((parsed['phase'], parsed['probe']), (6, 'browser'))
                    self.assertTrue(runner.browser_case(c))
                    self.assertEqual(c['device_exceptions'], {'network': 'i82559er'})
        # fx-games20 adds twenty independent games and their bounded LAN pairs;
        # fx-accuninst the independent uninstall cases, each one bounded boot.
        extra = [c for c in self.suite['cases'] if 'dos_game' in c or 'guests' in c or c['id'].startswith(('acc-install-', 'acc-uninstall-'))]
        self.assertTrue(all(c['timeout'] <= (7200 if 'dos_install' in c else 2400) for c in extra))
        self.assertLessEqual(total, 7200 * 4 + sum(7200 if 'dos_install' in c else 2400 for c in extra)
                             + sum(c['timeout'] for c in self.suite['cases'] if 'browser_download' in c))

    def test_no_site_host_names_in_tracked_files(self):
        # The owner's site list is private: snapshots are served by number.
        text = (ROOT / 'tests/suites/acc-t23.json').read_text()
        source = ROOT / 'build/downloads/ns-sites-2026-10-26'
        hosts = [p.name for p in source.iterdir()] if source.is_dir() else []
        for host in hosts:
            self.assertNotIn(host, text)
        for c in self.raw['cases']:
            if 'browser_sites' in c:
                self.assertEqual(set(c['browser_sites']), {'source', 'env', 'count'})
                self.assertRegex(c['selector'], r'url=https://fixture\.test/site/[12]/$')

    def test_quake3_disk_pins_match_the_host_test(self):
        quake = next(c for c in self.raw['cases'] if c['id'] == 'acc-quake3')
        exe = next(f for f in quake['disk']['files'] if f['path'].endswith('quake3.exe'))
        q3 = (ROOT / 'tests/host/win32/installers/test_quake3.py')
        if q3.is_file():
            source = q3.read_text()
            self.assertIn(exe['sha256'], source)
            self.assertIn(str(next(f for f in quake['disk']['files'] if f['path'].endswith('pak0.pk3'))['size']), source)
        # The public image and Setup CD no longer bundle the demo installer.
        path = '/Programs/Quake III Arena Demo/Q3ADemo.exe'
        self.assertEqual(quake['private_payloads'], [path])
        typed = next(a['text'] for s in quake['steps'] if s.get('name') == 'run-installer' for a in s['actions'] if 'text' in a)
        self.assertEqual(typed, '"C:' + path.replace('/', '\\') + '"')
        self.assertNotIn('pending', quake)  # all original steps and evidence still run

    def test_games_follow_the_catalogue(self):
        catalog = (ROOT / 'apps/desktop/catalog.h').read_text()
        titles = re.findall(r'\{"[^"]+", "([^"]+)", "\\\\[^"]+", "tango-dos-game", 1\}', catalog)
        self.assertEqual(sorted(titles), sorted(['Wolfenstein 3D', 'DOOM', 'Quake', 'Warcraft II', 'Duke Nukem 3D']))
        games = next(c for c in self.raw['cases'] if c['id'] == 'acc-dos-games')
        windows = [re.search(r'window=(.*)\$$', s['wait'])[1].replace('\\ ', ' ') for s in games['steps'] if s.get('name', '').endswith('-vm')]
        self.assertEqual(sorted(windows), sorted(titles))
        # Letters in the sorted Start Menu Games folder (customize_io.h sh_folder_scan: groups first, then by label;
        # Classic Games is the only group and sorts first either way).
        labels = sorted(re.findall(r'\{"([^"]+)", "[^"]+", "\\\\[^"]+", "tango-dos-game", 1\}', catalog) + ['Classic Games'], key=str.casefold)
        for step in games['steps']:
            if not step.get('name', '').endswith('-launch'):
                continue
            keys = step['actions'][0]['keys']
            letters = keys[keys.index('g') + 2:-1]
            hot = 0
            for letter in letters:
                found = [i for i, label in enumerate(labels) if label[0].lower() == letter]
                hot = next((i for i in found if i > hot), found[0])
            title = step['name'].split('-')[0]
            expected = {'doom': 'DOOM', 'wolf3d': 'Wolfenstein', 'war2': 'Warcraft', 'duke3d': 'Duke', 'quake': 'Quake'}[title]
            self.assertTrue(labels[hot].startswith(expected), (title, labels[hot]))


class RecordFormatTests(unittest.TestCase):
    """The suite matches the guest's own record formats (C sources)."""
    @staticmethod
    def render(source, needle, **values):
        """The first printf format containing needle, rendered with sample values."""
        text = (ROOT / source).read_text()
        match = re.search(r'"((?:[^"\\]|\\.)*%s(?:[^"\\]|\\.)*)"' % re.escape(needle), text)
        assert match, (source, needle)
        fmt = match[1].replace('\\"', '"').replace('\\n', '')
        names = iter(values.get('order', []))
        def value(m):
            spec = m[0]
            if spec == '%%':
                return '%'
            name = next(names, None)
            if name is not None and name in values:
                return str(values[name])
            return {'s': 'x', 'c': 'D', 'x': '1a', 'd': '0'}.get(spec[-1], '1')
        return re.sub(r'%(?:%|[-0-9.]*(?:ll|z|l)?[udxsc])', value, fmt)

    def assertMatches(self, pattern, line):
        self.assertRegex(line, re.compile(acceptance.PLACEHOLDER.sub(lambda m: '(?:x|1|D|' + r'\d+' + ')', pattern)))

    def test_desktop_records(self):
        display = '[user 7] ' + self.render('apps/desktop/desktop.c', 'display start mode=',
                                             order=['mode', 'w', 'h', 'bpp', 'saved', 'safe'], w=1024, h=768, bpp=32, safe=0)
        self.assertEqual(display, '[user 7] [desktop] display start mode=1 1024x768x32 saved=1 safe=0')
        self.assertMatches(acceptance.boot_template('b1', 'boot')[3]['wait'], display)
        focus = '[user 7] ' + self.render('apps/desktop/input.c', 'focus pid=', order=['pid', 'w', 'titled', 'internal', 'app'],
                                           pid=12, titled=0, internal=0, app='files')
        self.assertEqual(focus, '[user 7] [desktop] focus pid=12 window=1 titled=0 internal=0 app=files')
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        wizard = next(s['wizard'] for c in suite['cases'] for s in c.get('steps', []) if 'wizard' in s)
        self.assertRegex(focus.replace('titled=0', 'titled=1'), wizard['close_when'])
        self.assertEqual(acceptance.FOCUS_RECORD.match(focus)['pid'], '12')
        # fx-acc1: the program-window record the page wizard follows.
        window = '[user 7] ' + self.render('apps/desktop/input.c', 'window pid=', order=['pid', 'w', 'owner', 'modal', 'state', 'title'],
                                            pid=12, w=4, owner=3, modal=1, state='shown', title='Welcome')
        self.assertEqual(window, '[user 7] [desktop] window pid=12 window=4 owner=3 modal=1 state=shown title=Welcome')
        record = acceptance.WINDOW_RECORD.match(window)
        self.assertEqual((record['pid'], record['window'], record['owner'], record['modal'], record['state'], record['title']),
                         ('12', '4', '3', '1', 'shown', 'Welcome'))
        states = re.findall(r'"(hidden|minimized|shown|closed)"', (ROOT / 'apps/desktop/input.c').read_text() +
                            (ROOT / 'apps/desktop/client.c').read_text())
        self.assertEqual(set(states), {'hidden', 'minimized', 'shown', 'closed'})
        self.assertFalse(acceptance.WINDOW_RECORD.match(window.replace('title=Welcome', 'title=Two words')))
        welcome = acceptance.Session._page_spec(wizard, {'title': 'Welcome', 'modal': True})
        self.assertEqual(welcome['name'], 'welcome')
        self.assertEqual(acceptance.Session._page_spec(wizard, {'title': 'IDS_TITLE', 'modal': False})['name'], 'copy')
        hung = '[user 7] ' + self.render('apps/desktop/client.c', 'not-responding pid=', order=['pid', 'w', 'state'], pid=12, state=1)
        self.assertRegex(hung, r'^\[user \d+\] \[desktop\] not-responding pid=12 window=\d+ state=1 ')
        notice = '[user 7] ' + self.render('apps/desktop/shell.c', '[desktop] %s icon=%s title=', order=['kind', 'icon'],
                                            kind='message', icon='error')
        self.assertRegex(notice, r'^\[user \d+\] \[desktop\] (?:notify|message) icon=(?:error|warning) ')
        probe = '[user 7] ' + self.render('apps/desktop/autoplay.c', 'autoplay probe drive=', order=['drive', 'entries', 'kind', 'music', 'pictures', 'result'],
                                           drive='D', entries=3, result=0)
        self.assertRegex(probe, r'^\[user \d+\] \[desktop\] autoplay probe drive=D entries=3 run_kind=\d+ music=\d+ pictures=\d+ result=0$')
        prompt = '[user 7] ' + self.render('apps/desktop/autoplay.c', 'autoplay prompt drive=', order=['drive', 'default'], drive='D')
        self.assertRegex(prompt, r'^\[user \d+\] \[desktop\] autoplay prompt drive=D default=\d+$')
        launch = '[user 7] ' + self.render('apps/desktop/autoplay.c', 'autoplay launch action=', order=['action', 'pid'], action=0, pid=0)
        self.assertRegex(launch, r'^\[user \d+\] \[desktop\] autoplay launch action=0 pid=-?\d+$')
        files = '[user 7] ' + self.render('apps/desktop/desktop.c', 'launch name=%.40s pid=', order=['name', 'pid', 'error'],
                                           name='files', pid=31, error=0)
        self.assertRegex(files, r'^\[user \d+\] \[desktop\] launch name=files pid=(?P<cd_files>[1-9]\d*) error=0 ')
        dialog = '[console] ' + self.render('apps/desktop/client.c', 'end task dialog kind=', order=['kind', 'pid'], kind='dos', pid=40)
        self.assertRegex(dialog, r'^\[console\] \[desktop\] end task dialog kind=dos pid=40 ')

    def test_desktop_console_records_are_single_lines(self):
        """fx-acc1 (acceptance run f63df5ab, serial lines 1402-1408): every
        write() of a program is its own [console] line, and newlib's
        unbuffered stderr wrote each fprintf conversion separately, so
        "end task dialog kind=dos pid=6 session=0" arrived as seven lines and
        the DOS games' close step never matched it. fx-autorun: the SDK C
        runtime makes stderr line buffered for every native program before
        main (the desktop's own setvbuf is gone); every record the desktop
        writes ends with a newline, so none is held back."""
        crt = (ROOT / 'sdk/crt/start.c').read_text()
        start = crt[crt.index('void __ciuki_start(uint32_t *stack) {'):]
        self.assertLess(start.index('__sinit(&main_reent);'), start.index('stdio_line_buffering();'))
        self.assertLess(start.index('stdio_line_buffering();'), start.index('exit(main(argc,argv,environ));'))
        self.assertIn('stderr->_flags=(short)((stderr->_flags&~__SNBF)|__SLBF);', crt)
        self.assertNotIn('setvbuf(stderr', (ROOT / 'apps/desktop/desktop.c').read_text())
        unterminated, other = [], []
        for path in sorted((ROOT / 'apps/desktop').glob('*.c')):
            text = path.read_text()
            for match in re.finditer(r'fprintf\(\s*stderr\s*,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', text):
                literal = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', match[1]))
                if not literal.endswith('\\n'):
                    unterminated.append((path.name, literal[:60]))
            other += [(path.name, m[0]) for m in re.finditer(r'\b(?:fputs|fwrite|vfprintf|perror|fputc|putc)\s*\([^;]*\bstderr\b', text)]
        self.assertEqual(unterminated, [])
        # settings_io.c and compositor.c (fx-ptdesk's [desktop] repair record)
        # write whole records they formatted with a final newline.
        self.assertEqual(sorted({name for name, _ in other}), ['compositor.c', 'settings_io.c'])
        compositor = (ROOT / 'apps/desktop/compositor.c').read_text()
        self.assertIn('screen=%ux%u\\n",', compositor)
        self.assertIn('fputs(r->line,stderr);', compositor)
        settings = (ROOT / 'apps/desktop/settings_io.c').read_text()
        self.assertIn('"[desktop] stage=%s us=%llu%s\\n"', settings)

    def test_dosbox_full_screen_records(self):
        """fx-dosfull: the DOS Box's automatic full screen, its refusal and the
        remembered usage are one console line each (stderr line buffered as
        the desktop's, fx-acc1), and the acc-dos-games patterns match them."""
        source = (ROOT / 'apps/dosbox/dosbox.c').read_text()
        body = source[source.index('int main(int argc, char **argv)\n{'):]
        head = body[:body.index('int channel = 3')]
        self.assertIn('#ifdef __i386__', head)
        self.assertIn('setvbuf(stderr, NULL, _IOLBF, BUFSIZ);', head)
        for match in re.finditer(r'fprintf\(\s*stderr\s*,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', source):
            self.assertTrue(''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', match[1])).endswith('\\n'), match[0])
        refused = '[console] ' + self.render('apps/dosbox/dosbox.c', 'result=refused error=%d continuation=windowed',
                                             order=['vm', 'gen', 'usage', 'graphics', 'error'], usage='graphics', graphics=1, error=0)
        self.assertEqual(refused, '[console] dosbox: fullscreen auto vm=1 generation=1 usage=graphics graphics=1 result=refused error=0 continuation=windowed')
        usage = '[console] ' + self.render('apps/dosbox/dosbox.c', 'dosbox: screen usage vm=',
                                           order=['vm', 'gen', 'usage', 'origin', 'saved'], usage='window', origin='alt-enter', saved=1)
        self.assertEqual(usage, '[console] dosbox: screen usage vm=1 generation=1 usage=window source=alt-enter saved=1')
        entered = '[console] ' + self.render('apps/dosbox/dosbox.c', 'result=entered',
                                             order=['vm', 'gen', 'usage', 'graphics'], usage='graphics', graphics=1)
        games = next(c for c in json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases'] if c['id'] == 'acc-dos-games')
        steps = {s['name']: s for s in games['steps'] if 'name' in s}
        for g in ('doom', 'wolf3d', 'war2', 'duke3d', 'quake'):
            with self.subTest(game=g):
                self.assertMatches(steps[g + '-fs-auto-fallback']['wait'], refused)
                self.assertMatches(steps[g + '-fs-auto-return']['wait'][1], usage)
                self.assertMatches(steps[g + '-fs-auto-fallback']['fail'], usage)
                self.assertNotRegex(entered, steps[g + '-fs-auto-fallback']['wait'].replace('<<%s_vm>>' % g, '1').replace('<<%s_gen>>' % g, '1'))
                assertion = next(a for a in games['assertions'] if a['name'] == g + '-fs-auto-refused-once')
                self.assertMatches(assertion['pattern'], refused)
                # The automatic request precedes the window record (QEMU) or replaces it until the return (hardware).
                self.assertEqual(steps[g + '-graphics']['since'], 'boot')
                self.assertEqual(steps[g + '-fs-auto-fallback']['unless'], [g + '-fs-auto-entered'])

    def test_kernel_records(self):
        cases = (
            ('src/kernel/vm/dosvm_vga.c', '[dosvm-window] video vm=', {'order': ['vm', 'gen', 'vbe', 'w', 'h', 'text'], 'vm': 1, 'gen': 2,
             'vbe': 0, 'w': 320, 'h': 200, 'text': 0},
             r'^\[dosvm-window\] video vm=(?P<g_vm>\d+) gen=(?P<g_gen>\d+) vbe=[0-9a-f]+ width=(?P<w>[1-9]\d{2,3}) height=(?P<h>[1-9]\d{2,3}) text=0$'),
            ('src/kernel/vm/dosvm_perf.inc', '[dosvm] perf vm=', {'order': ['vm', 'gen', 'exits'], 'vm': 1, 'gen': 2, 'exits': 900},
             r'^\[dosvm\] perf vm=1 gen=2 exits=[1-9]\d* '),
            ('src/kernel/vm/dosvm_fullscreen.c', '[dosvm] fullscreen_request vm=', {'order': ['vm', 'gen', 'mode'], 'vm': 1, 'gen': 2, 'mode': 19},
             r'^\[dosvm\] fullscreen_request vm=1 generation=2 mode=(?P<m>\d+)$'),
            ('src/kernel/vm/dosvm_fullscreen.c', '[dosvm] fullscreen=1 vm=', {'order': ['vm', 'gen', 'mode'], 'vm': 1, 'gen': 2},
             r'^\[dosvm\] fullscreen=1 vm=1 generation=2 mode=\d+$'),
            ('src/kernel/vm/dosvm_fullscreen.c', '[dosvm] fullscreen=0 vm=', {'order': ['vm', 'gen', 'result'], 'vm': 1, 'gen': 2, 'result': 0},
             r'^\[dosvm\] fullscreen=0 vm=1 generation=2 result=0 '),
            ('src/kernel/vm/dosvm_fullscreen.c', 'fullscreen_refused vm=%u generation=%u error=%d continuation=windowed',
             {'order': ['vm'], 'vm': 1}, r'^\[dosvm\] fullscreen_(?:refused|transport_fault) vm=1 '),
            ('src/kernel/vm/dosvm.c', '[dosvm] lifecycle stage=cleanup vm=', {'order': ['vm', 'gen', 'result'], 'vm': 1, 'gen': 2, 'result': 0},
             r'^\[dosvm\] lifecycle stage=cleanup vm=1 generation=2 result=0 '),
            ('src/kernel/vm/dosvm_client.c', '[launch-stage] name=dosbox pid=', {'order': ['pid', 'window'], 'pid': 40, 'window': 'Duke Nukem 3D'},
             r'^\[launch-stage\] name=dosbox pid=(?P<p>\d+) stage=vm-create window=Duke\ Nukem\ 3D$'),
            ('src/kernel/core/power.c', '[power] %s requested by pid %u attempt=', {'order': ['what'], 'what': 'reboot'},
             r'^\[power\] reboot requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$'),
            ('src/kernel/core/power.c', '[power] %s requested by pid %u attempt=', {'order': ['what'], 'what': 'power off'},
             r'^\[power\] power off requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$'),
            ('src/kernel/core/power.c', 'stage=reset fallback=8042-triple-fault', {}, r'^\[power\] stage=reset fallback=8042-triple-fault$'),
            ('src/kernel/core/power.c', '[power] stage=%s-off state=quiescent', {'order': ['p'], 'p': 'acpi'},
             r'^\[power\] stage=(?:(?:acpi|apm)-off state=quiescent$|acpi-s5-off )'),
            ('src/kernel/fs/mount.c', '[storage] completion drive=%c kind=durable result=%d incomplete=%u generation=%u group=',
             {'order': ['d', 'r', 'i'], 'd': 'C', 'r': 0, 'i': 0}, r'^\[storage\] completion drive=C kind=durable result=0 incomplete=0 '),
            ('src/kernel/drivers/optical.c', '[storage] optical slot=', {'order': ['slot', 'drive', 'gen', 'result', 'reason'],
             'drive': 'D', 'result': 3, 'reason': 'mounted'},
             r'^\[storage\] optical slot=\d+ drive=(?P<cd>[A-Z]) mode=ro generation=\d+ result=\d+ reason=mounted$'),
            # fx-emptydrive: an empty drive's record names the letter it keeps.
            ('src/kernel/drivers/optical.c', '[storage] optical slot=', {'order': ['slot', 'drive', 'gen', 'result', 'reason'],
             'drive': 'D', 'result': -123, 'reason': 'no_medium'},
             r'^\[storage\] optical slot=\d+ drive=D mode=ro generation=\d+ result=-?\d+ reason=no_medium$'),
            ('src/kernel/proc/win32/diagnostics.c', '[win32] start pid=%u exe=%s pe=%08x:%08x shims=%s',
             {'order': ['pid', 'exe'], 'pid': 12, 'exe': 'C:\\Documents\\Desktop\\Quake_III_Arena_Demo\\Q3ADemo.exe'},
             r'^\[win32\] start pid=(?P<setup>\d+) exe=\S*[Qq]3[Aa][Dd][Ee][Mm][Oo]\.[Ee][Xx][Ee] '),
            ('src/kernel/proc/win32/diagnostics.c', '[win32] exit pid=', {'order': ['pid', 'code', 'reason'], 'pid': 12, 'code': '00000000',
             'reason': 'normal'}, r'^\[win32\] exit pid=12 code=\S+ reason=normal '),
            ('src/kernel/proc/supervisor.c', '[supervisor] desktop pid=', {'order': ['pid', 'pgid']},
             r'^\[supervisor\] desktop pid=(?P<d>\d+) pgid=\d+'),
            ('src/kernel/core/init.c', '[init] flag safe_mode=', {'order': ['safe'], 'safe': 1}, r'^\[init\] flag safe_mode=1 '),
            ('src/kernel/fs/mount.c', '[scandisk] start drive=', {'order': ['d'], 'd': 'C'}, r'^\[scandisk\] start drive=C '),
        )
        for source, needle, values, pattern in cases:
            with self.subTest(needle=needle):
                path = source
                if not (ROOT / path).read_text().count(needle):
                    path = next(str(p.relative_to(ROOT)) for p in (ROOT / 'src/kernel').rglob('*.c') if needle in p.read_text())
                line = self.render(path, needle, **values)
                self.assertRegex(line, pattern)

    def test_loader_menu_strings(self):
        menu = (ROOT / 'src/boot/ciukldr/menu.inc').read_text()
        startup = (ROOT / 'src/boot/ciukldr/startup.inc').read_text()
        self.assertIn("menu_text db 'SELECT_READY',13,10", menu)
        self.assertIn("cmp al, 'n'", menu)                   # N: Normal at once
        self.assertIn("startup_selected db 'L:STARTUP=',0", startup)
        self.assertRegex(startup, r"mov al, '3'\n\s+cmp ah, 0x3f")      # F5 (3F00h): item 3, Safe mode
        self.assertIn('CBI_F_SAFE_MODE | CBI_F_SAFE_STORAGE, CBI_F_STEP', startup)

    def test_first_frame_record_of_the_display_lease(self):
        source = (ROOT / 'src/kernel/core/display_present.c').read_text()
        if 'present_lease=first-frame' not in source:
            self.skipTest('the fx-q3vise first-frame record (main 93d4ce76d) is not in this tree yet')
        line = self.render('src/kernel/core/display_present.c', 'present_lease=first-frame pid=', order=['pid', 'token', 'ms', 'path'],
                           pid=44, token=2, ms=1234, path='copy')
        self.assertRegex(line, r'^\[display\] present_lease=first-frame pid=44 token=\d+ ms=(?P<ms>\d+) path=\S+$')


@unittest.skipUnless(HAVE_XORRISO, 'xorriso required')
class IsoFixtureTests(unittest.TestCase):
    def test_volume_sequence_label_and_root_entries(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            temp = Path(temp)
            plain = iso_fixtures.generate({'level': 3, 'label': 'CIUKI_STD'}, temp, media_name='std')
            zero = iso_fixtures.generate({'level': 3, 'label': 'CIUKI_VS0', 'volume_sequence': 0}, temp, media_name='vs0')
            joliet = iso_fixtures.generate({'level': 3, 'joliet': True, 'volume_sequence': 0}, temp, media_name='joliet')
            self.assertEqual(Path(plain['path']).name, 'media-std.iso')
            self.assertTrue((temp / 'media-vs0-manifest.json').is_file())
            for manifest, number in ((plain, 1), (zero, 0), (joliet, 0)):
                data = Path(manifest['path']).read_bytes()
                offsets = iso_fixtures.descriptor_offsets(manifest['path'])
                self.assertEqual(len(offsets), 2 if manifest['joliet'] else 1)
                for offset in offsets:
                    self.assertEqual(data[offset + 124:offset + 128], number.to_bytes(2, 'little') + number.to_bytes(2, 'big'))
                self.assertEqual(manifest['sha256'], iso_fixtures.sha(manifest['path']))
            self.assertEqual(data[16 * 2048 + 40:16 * 2048 + 48], b'CIUKI_F4')    # the default label
            self.assertEqual(Path(plain['path']).read_bytes()[16 * 2048 + 40:16 * 2048 + 49], b'CIUKI_STD')
            self.assertEqual(plain['root_entries'], ['/DATA', '/LONG_DIRECTORY', '/README.TXT'])
            self.assertEqual(zero['volume_sequence_sectors'], [16])
            self.assertEqual(len(joliet['root_entries']), 4)
            for bad in ({'label': 'lower'}, {'label': 'X' * 33}, {'volume_sequence': 70000}):
                with self.subTest(spec=bad), self.assertRaises(ValueError):
                    iso_fixtures.generate({'level': 3, **bad}, temp, media_name='bad' + str(len(str(bad))))
            out = temp / 'cli'
            done = subprocess.run([sys.executable, str(ROOT / 'scripts/test/iso_fixtures.py'), '--out', str(out), '--volume-sequence', '0'],
                                  capture_output=True, text=True, check=True)
            self.assertEqual(json.loads(done.stdout)['volume_sequence'], 0)


class InstallShield5MediumTests(unittest.TestCase):
    """fx-acc1 item 9: the generated InstallShield 5 test medium of
    acc-installshield5 (iso_fixtures.is5_files): authored bytes only, admitted
    and decoded by the production bootstrap code (sdk/win32/is5boot)."""
    CHECK = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "private.h"
static unsigned char *load(const char *path, unsigned *n) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long size = ftell(f); rewind(f);
    unsigned char *p = malloc(size ? (size_t)size : 1);
    if (p && fread(p, 1, (size_t)size, f) != (size_t)size) { free(p); p = 0; }
    fclose(f); *n = (unsigned)size; return p;
}
int main(int argc, char **argv) {
    unsigned n = 0, size = 0;
    unsigned char *stub = load(argv[1], &n);
    if (!stub || !is5_ne(stub, n)) { puts("FAIL stub"); return 1; }
    unsigned char *raw = load(argv[2], &size); struct is5_archive a;
    if (!raw || !is5_directory(raw, size, &a)) { puts("FAIL directory"); return 1; }
    if ((int)a.count * 3 != argc - 3) { puts("FAIL count"); return 1; }
    for (unsigned i = 0; i < a.count; i++) {
        struct is5_member *m = a.member + i; unsigned want = 0;
        unsigned char *expected = load(argv[5 + 3 * i], &want), *out = malloc(want ? want : 1);
        if (!expected || strcmp(m->original, argv[3 + 3 * i]) || strcmp(m->runtime, argv[4 + 3 * i]) || m->expanded != want ||
            !is5_dcl(raw + m->offset, m->packed, out, want) || memcmp(out, expected, want)) { printf("FAIL member %u\n", i); return 1; }
        free(out); free(expected);
    }
    printf("PASS %u members\n", a.count);
    free(raw); free(stub); return 0;
}
'''

    def test_admitted_and_decoded_by_the_production_bootstrap(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            temp = Path(temp)
            files = iso_fixtures.is5_files()
            for name, data in files.items():
                (temp / name).write_bytes(data)
            members = [('INSTALL.EXE', '_INS0000._MP', iso_fixtures.is5_engine_pe()),
                       ('zdata.dll', 'ZDataI51.dll', b'CiukiOS IS5 test support file 1\r\n'),
                       ('WUTL95i.DLL', '_WUTL951.DLL', b'CiukiOS IS5 test support file 2\r\n')]
            arguments = []
            for k, (name, runtime, data) in enumerate(members):
                (temp / ('member%d' % k)).write_bytes(data)
                arguments += [name, runtime, str(temp / ('member%d' % k))]
            (temp / 'check.c').write_text(self.CHECK)
            binary = temp / 'check'
            subprocess.run(['clang', '-std=c17', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                            '-I', str(ROOT / 'sdk/win32/is5boot'), str(ROOT / 'sdk/win32/is5boot/archive.c'),
                            str(temp / 'check.c'), '-o', str(binary)], check=True)
            done = subprocess.run([str(binary), str(temp / 'SETUP.EXE'), str(temp / '_INST32I.EX_'), *arguments],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            self.assertIn('PASS 3 members', done.stdout)
            # A corrupted stream or a library NE header is refused by the same code.
            broken = bytearray(files['_INST32I.EX_']); broken[-1] ^= 0xff
            (temp / 'broken').write_bytes(broken)
            self.assertNotEqual(subprocess.run([str(binary), str(temp / 'SETUP.EXE'), str(temp / 'broken'), *arguments],
                                               capture_output=True).returncode, 0)
            library = bytearray(files['SETUP.EXE']); library[0x80 + 13] |= 0x80
            (temp / 'library').write_bytes(library)
            self.assertNotEqual(subprocess.run([str(binary), str(temp / 'library'), str(temp / '_INST32I.EX_'), *arguments],
                                               capture_output=True).returncode, 0)
        # The kernel admission (is5boot.h is5_redirect) reads the same header
        # fields and needs SETUP.INS and _INST32I.EX_ beside the stub.
        admission = (ROOT / 'src/kernel/proc/win32/is5boot.h').read_text()
        for needle in ('"SETUP.INS","_INST32I.EX_"', 'ne[54]!=2', '(is5_word(ne+12)&0x8000)'):
            self.assertIn(needle, admission)
        self.assertEqual(sorted(files), ['SETUP.EXE', 'SETUP.INI', 'SETUP.INS', 'SETUP.LID', '_INST32I.EX_'])
        self.assertIn(b'[Startup]', files['SETUP.INI'])
        self.assertIn(b'[Languages]', files['SETUP.LID'])
        self.assertEqual(iso_fixtures.is5_files(), files)   # deterministic

    def test_engine_pe_layout(self):
        pe = iso_fixtures.is5_engine_pe()
        self.assertEqual(len(pe), 1536)
        self.assertEqual(pe[:2], b'MZ')
        self.assertEqual(pe[0x40:0x44], b'PE\0\0')
        machine, sections = struct_unpack('<HH', pe, 0x44)
        self.assertEqual((machine, sections), (0x14c, 1))
        magic = struct_unpack('<H', pe, 0x58)[0]
        entry, = struct_unpack('<I', pe, 0x58 + 16)
        subsystem, = struct_unpack('<H', pe, 0x58 + 68)
        self.assertEqual((magic, subsystem), (0x10b, 2))
        self.assertTrue(0x1000 <= entry < 0x1400)
        for name in (b'kernel32.dll', b'CreateFileA', b'GetCurrentDirectoryA', b'WriteFile', b'CloseHandle', b'ExitProcess',
                     iso_fixtures.IS5_ENGINE_LOG.encode()):
            self.assertIn(name, pe)
        self.assertIn(b'\x6a' + bytes([iso_fixtures.IS5_ENGINE_EXIT]) + b'\xff\x15', pe)   # push 42; call [ExitProcess]

    @unittest.skipUnless(os.environ.get('CIUKI_IS5_WINE') and shutil.which('wine'), 'set CIUKI_IS5_WINE=1 to run the engine under Wine')
    def test_engine_runs_under_wine(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            temp = Path(temp)
            (temp / 'engine.exe').write_bytes(iso_fixtures.is5_engine_pe('C:\\windows\\temp\\is5engine.txt'))
            env = dict(os.environ, WINEPREFIX=str(temp / 'prefix'), WINEDEBUG='-all')
            done = subprocess.run(['wine', 'engine.exe'], cwd=temp, env=env, capture_output=True, text=True, timeout=600)
            self.assertEqual(done.returncode, iso_fixtures.IS5_ENGINE_EXIT, done.stderr[-2000:])
            written = (temp / 'prefix/drive_c/windows/temp/is5engine.txt').read_text()
            self.assertTrue(written.endswith(temp.name), written)

    @unittest.skipUnless(HAVE_XORRISO, 'xorriso absent')
    def test_medium_iso(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            manifest = iso_fixtures.generate({'level': 3, 'label': 'CIUKI_IS5', 'content': 'is5'}, temp, media_name='is5')
            self.assertEqual(manifest['root_entries'], ['/README.TXT', '/SETUP.EXE', '/SETUP.INI', '/SETUP.INS', '/SETUP.LID', '/_INST32I.EX_'])
            files = iso_fixtures.is5_files()
            for entry in manifest['entries']:
                name = entry['path'][1:]
                if name in files:
                    self.assertEqual(entry['sha256'], hashlib.sha256(files[name]).hexdigest(), name)
            self.assertEqual(manifest['content'], 'is5')
            with self.assertRaises(ValueError):
                iso_fixtures.generate({'level': 3, 'content': 'other'}, temp, media_name='other')

    def test_case_records(self):
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        c = next(c for c in suite['cases'] if c['id'] == 'acc-installshield5')
        self.assertFalse(c.get('pending'))
        self.assertEqual(c['media']['is5']['content'], 'is5')
        acceptance.validate_case(c)
        steps = {s['name']: s for s in acceptance.expand_steps(c['steps'])}
        start = RecordFormatTests.render('src/kernel/proc/win32/diagnostics.c', '[win32] start pid=%u exe=%s pe=%08x:%08x shims=%s',
                                         order=['pid', 'exe'], pid=21, exe='C:\\System\\Win32\\is5boot.exe')
        self.assertRegex(start, steps['is5-helper']['wait'])
        self.assertRegex(start.replace('C:\\System\\Win32\\is5boot.exe', '/System/Win32/is5boot.exe'), steps['is5-helper']['wait'])
        self.assertNotRegex(start.replace('is5boot.exe', 'SETUP.EXE'), steps['is5-helper']['wait'])
        engine = start.replace('pid=21', 'pid=22').replace('C:\\System\\Win32\\is5boot.exe', 'C:\\WINDOWS\\TEMP\\_INS1234._MP')
        self.assertRegex(engine, steps['is5-engine']['wait'])
        exit_line = RecordFormatTests.render('src/kernel/proc/win32/diagnostics.c', '[win32] exit pid=', order=['pid', 'code', 'reason'],
                                             pid=22, code='0000002a', reason='normal')
        variables = {'is5_engine': '22', 'is5_helper': '21'}
        fill = lambda p: acceptance.PLACEHOLDER.sub(lambda m: variables[m[1]], p)
        self.assertRegex(exit_line, fill(steps['is5-engine-exit']['wait']))
        self.assertTrue(any(re.match(fill(p), exit_line.replace('0000002a', '00000000')) for p in steps['is5-engine-exit']['fail']))
        self.assertFalse(any(re.match(fill(p), exit_line) for p in steps['is5-engine-exit']['fail']))
        self.assertRegex(exit_line.replace('pid=22', 'pid=21'), fill(steps['is5-helper-exit']['wait']))
        box = '[user 7] ' + RecordFormatTests.render('apps/desktop/input.c', 'window pid=', order=['pid', 'w', 'owner', 'modal', 'state', 'title'],
                                                     pid=21, w=9, owner=0, modal=0, state='shown', title='CiukiOS_IS5_Test')
        self.assertTrue(any(re.match(fill(p), box) for p in steps['is5-helper-exit']['fail']))
        self.assertEqual(c['disk']['files'][0]['sha256'], hashlib.sha256(b'D:\\').hexdigest())
        self.assertEqual(c['disk']['files'][0]['path'], iso_fixtures.IS5_ENGINE_LOG)
        self.assertIs(c['disk']['menu_links'], False)
        self.assertEqual(steps['run-setup']['actions'][0]['text'], 'D:\\SETUP.EXE')
        # A disk check without Start-menu links passes on its files alone.
        delta = {'added': [{'path': 'C:/Documents/is5engine.txt', 'kind': 'file', 'size': 3, 'sha256': c['disk']['files'][0]['sha256']}]}
        self.assertEqual(acceptance.disk_check(c['disk'], delta)['status'], 'pass')
        self.assertEqual(acceptance.disk_check({k: v for k, v in c['disk'].items() if k != 'menu_links'}, delta)['status'], 'fail')


class Win16InstallCaseTests(unittest.TestCase):
    """fx-betacases (beta item 12): acc-win16-install, a 16-bit setup and the
    16-bit program it installs from the Win16 installer CD. The sample records
    are produced from the format strings of the code that writes them, so a
    changed record breaks this test before a QEMU run does."""

    @classmethod
    def setUpClass(cls):
        raw = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        cls.order = [c['id'] for c in raw['cases']]
        cls.case = next(c for c in raw['cases'] if c['id'] == 'acc-win16-install')
        cls.steps = {s['name']: s for s in acceptance.expand_steps(cls.case['steps'])}

    @staticmethod
    def fmt(path, prefix, call='klog('):
        """The printf format of the first `<call>"<prefix>..."` of a source file, as Python %."""
        source = (ROOT / path).read_text()
        match = re.search(re.escape(call) + r'\s*"(' + re.escape(prefix) + r'[^"]*)"', source)
        assert match, (path, prefix)
        return re.sub(r'%(?:ll)?u', '%d', match[1]).replace('%.40s', '%s')

    def records(self):
        k = lambda prefix: self.fmt('src/kernel/proc/win32/win16.c', prefix)
        d = lambda prefix, call: self.fmt('src/kernel/proc/win32/diagnostics.c', prefix, call)
        p = lambda prefix: self.fmt('apps/w32srv/progman.c', prefix, 'ws_log(s, ')
        desk = lambda prefix: self.fmt('apps/desktop/input.c', prefix, 'snprintf(line, sizeof(line),')
        user = '[user 7] '   # sys_debug_write (src/kernel/core/syscall.c): "[user %u] %s"
        self.assertIn('klog("[user %u] %s"', (ROOT / 'src/kernel/core/syscall.c').read_text())
        return {
            'host': lambda pid: k('[win32] win16 host pid=') % (pid, 1, 1, 0x40000000, 0x1000000),
            'host-exit': lambda pid, reason: k('[win32] win16 host-exit pid=') % (pid, 1, 1, reason, 0),
            # fx-safedisc round 8: the start record names the inherited layer shims (inherited=).
            'start': lambda pid, exe: d('[win32] start pid=', 'w32_log(') % (pid, exe, 0, 0x10000, '', '', 1234),
            'exit': lambda pid, code: d('[win32] exit pid=', 'klog(') % (pid, code, 'normal', 4096, 9, 1),
            'stop': lambda pid: d('[win32] win16 host-stop ', 'klog(') % ('win16-load-error-8', 'SETUP.EXE', pid),
            'window': lambda pid: user + desk('[desktop] window pid=') % (pid, 12, 0, 0, 'shown', 'CiukiOS_Setup'),
            'focus': lambda pid: user + desk('[desktop] focus pid=') % (pid, 12, 1, 0, 'win32'),
            'group': user + p('[win32] progman op=CreateGroup group=') % ('CiukiOS Apps', ''),
            'item': user + p('[win32] progman op=AddItem group=%s item=%s target=') % ('CiukiOS Apps', 'Notepad16', '/CIUKI/NOTEPAD16.EXE'),
            'missing': user + p('[win32] progman op=AddItem group=%s result=target-missing') % ('CiukiOS Apps',),
        }

    def match(self, pattern, line, values):
        for name, value in values.items():
            pattern = pattern.replace('<<%s>>' % name, re.escape(value))
        return re.match(pattern, line)

    def test_case_is_active_valid_and_follows_installshield5(self):
        self.assertEqual(acceptance.validate_case(self.case), 'acceptance')
        self.assertNotIn('pending', self.case)
        self.assertTrue(self.case['blocking'])
        self.assertEqual(self.case['item'], 9)
        self.assertEqual(self.order.index('acc-win16-install'), self.order.index('acc-installshield5') + 1)
        self.assertEqual(self.case['media']['w16']['content'], 'win16')
        self.assertEqual(self.steps['run-type']['actions'][0]['text'], 'D:\\SETUP.EXE D:')
        self.assertEqual(self.steps['app-run-type']['actions'][0]['text'], 'C:\\CIUKI\\NOTEPAD16.EXE')
        self.assertEqual(self.steps['app-close']['actions'], [{'keys': 'alt+f4'}])

    def test_patterns_match_the_record_formats(self):
        r = self.records()
        values = {'inst': '41', 'app': '52'}
        lines = {
            'installer-start': [r['host'](41)],
            'installer-ui': [r['window'](41)],
            'installer-progman': [r['group'], r['item']],
            'installer-exit': [r['exit'](41, 0)],
            'app-start': [r['host'](52)],
            'app-window': [r['window'](52)],
            'app-focus': [r['focus'](52)],
            'app-exit': [r['exit'](52, 0)]}
        for step, samples in lines.items():
            waits = acceptance.patterns(self.steps[step]['wait'], step)
            self.assertEqual(len(waits), len(samples), step)
            for pattern, line in zip(waits, samples):
                self.assertTrue(self.match(pattern, line, values), (step, pattern, line))
        # Another process's records never satisfy the case's pid-bound waits.
        self.assertFalse(self.match(self.steps['app-window']['wait'], r['window'](41), values))
        fails = self.steps['installer-exit']['fail']
        self.assertTrue(any(self.match(f, r['exit'](41, 4), values) for f in fails))     # step 4: the LZ expansion failed
        self.assertFalse(any(self.match(f, r['exit'](41, 0), values) for f in fails))
        self.assertTrue(any(self.match(f, r['stop'](41), values) for f in fails))
        self.assertTrue(any(self.match(f, r['missing'], values) for f in self.steps['installer-progman']['fail']))
        assertions = {a['name']: a for a in self.case['assertions']}
        self.assertTrue(self.match(assertions['installer-host-exit']['pattern'], r['host-exit'](41, 'normal'), values))
        self.assertFalse(self.match(assertions['installer-host-exit']['pattern'], r['host-exit'](41, 'abnormal'), values))
        self.assertTrue(self.match(assertions['app-host-exit']['pattern'], r['host-exit'](52, 'normal'), values))
        self.assertTrue(re.match(assertions['no-win16-stop']['pattern'], r['stop'](41)))
        self.assertTrue(self.match(assertions['installer-named']['pattern'], r['start'](41, 'D:\\SETUP.EXE'), values))
        self.assertTrue(self.match(assertions['app-named']['pattern'], r['start'](52, 'C:\\CIUKI\\NOTEPAD16.EXE'), values))
        self.assertFalse(self.match(assertions['app-named']['pattern'], r['start'](52, 'C:\\System\\Win16\\win16host.exe'), values))

    def test_progman_records_carry_the_user_prefix_in_every_suite(self):
        """Class audit: w32srv's PROGMAN records reach the serial log through DEBUG_WRITE ("[user N] "), so a
        pattern anchored on "[win32] progman" never matches (acc-installer-progman before fx-betacases)."""
        source = (ROOT / 'apps/w32srv/shell_fs.c').read_text()
        self.assertIn('CU_CALL(DEBUG_WRITE', source)
        group = self.fmt('apps/w32srv/progman.c', '[win32] progman op=CreateGroup group=', 'ws_log(s, ')
        item = self.fmt('apps/w32srv/progman.c', '[win32] progman op=AddItem group=%s item=%s target=', 'ws_log(s, ')
        error = self.fmt('apps/w32srv/progman.c', '[win32] progman op=AddItem group=%s item=%s result=error', 'ws_log(s, ')
        suite = json.loads((ROOT / 'tests/suites/acc-installers.json').read_text())
        case = next(c for c in suite['cases'] if c['id'] == 'acc-installer-progman')
        step = next(s for s in case['steps'] if s.get('name') == 'progman-group')
        lines = ['[user 9] ' + group % ('Ciuki Audit', ''), '[user 9] ' + item % ('Ciuki Audit', 'Audit Item', '/WINDOWS/TEMP/ONCE.EXE')]
        for pattern, line in zip(step['wait'], lines):
            self.assertTrue(re.match(pattern, line), (pattern, line))
            self.assertFalse(re.match(pattern, line[len('[user 9] '):]))
        self.assertTrue(re.match(step['fail'][0], '[user 9] ' + error % ('Ciuki Audit', 'Audit Item', 13)))
        for suite_name in ('acc-t23', 'acc-installers'):
            text = (ROOT / ('tests/suites/%s.json' % suite_name)).read_text()
            self.assertNotIn('"^\\\\[win32\\\\] progman', text, suite_name)

    def test_disk_pins_are_the_medium_bytes(self):
        disk = self.case['disk']
        files = {f['path']: f for f in disk['files']}
        dll, readme = iso_fixtures.win16_dll(), iso_fixtures.WIN16_README
        self.assertEqual(files['C:\\WINDOWS\\SYSTEM\\CIUKIDLL.DLL'], {'path': 'C:\\WINDOWS\\SYSTEM\\CIUKIDLL.DLL', 'size': len(dll),
                                                                     'sha256': hashlib.sha256(dll).hexdigest()})
        self.assertEqual(files['C:\\CIUKI\\README.TXT']['sha256'], hashlib.sha256(readme).hexdigest())
        self.assertEqual(files['C:\\CIUKI\\NOTEPAD16.EXE'], {'path': 'C:\\CIUKI\\NOTEPAD16.EXE'})
        self.assertEqual(disk['menu_link_target'], 'NOTEPAD16.EXE')
        # The setup installs a newer shared DLL only when its version is 1.2 (install16.c version_newer).
        source = (ROOT / 'tests/host/win16/apps/install16.c').read_text()
        self.assertIn('return fixed->dwFileVersionMS < 0x00010002L;', source)
        self.assertEqual(iso_fixtures.WIN16_DLL_VERSION[0], 0x00010002)
        self.assertIn('[AddItem(C:\\\\CIUKI\\\\NOTEPAD16.EXE,Notepad16)]', source)
        self.assertIn('[CreateGroup(CiukiOS Apps)]', source)
        self.assertIn('mkdir(app);', source)

    def test_medium_content_is_declared(self):
        with self.assertRaises(ValueError):
            iso_fixtures.generate({'level': 3, 'content': 'win17'}, SCRATCH / 'win16-medium', media_name='bad')
        bad = copy.deepcopy(self.case)
        bad['media']['w16']['content'] = 'win17'
        with self.assertRaises(Exception):
            acceptance.validate_case(bad)


class SiteFixtureTests(unittest.TestCase):
    INDEX = (b'<html><head><link href="https://www.example-owner.test/build/assets/app-9f3a.css" rel="stylesheet">'
             b'<script src="/build/assets/app-77aa.js"></script></head><body>'
             b'<a href="https://www.example-owner.test/it/progetti">p</a><img src="/images/logo.svg">'
             b'<a href="https://elsewhere.test/x">e</a><a href="//www.example-owner.test">h</a></body></html>')

    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH); self.dir = Path(self.temp.name)
        site = self.dir / 'snap' / 'www.example-owner.test'
        (site / 'images').mkdir(parents=True)
        (site / 'index.html').write_bytes(self.INDEX)
        (site / 'app.css').write_bytes(b'body{background:url(/images/logo.svg)}')
        (site / 'app.js').write_bytes(b'var a=1;')
        (site / 'images/logo.svg').write_bytes(b'<svg/>')
        (site / 'headers.txt').write_bytes(b'private capture metadata')
        other = self.dir / 'snap' / 'blog.example-owner.test'
        other.mkdir()
        (other / 'index.html').write_bytes(b'<p>second</p>')
        (self.dir / 'snap' / 'not-a-site').mkdir()

    def tearDown(self):
        self.temp.cleanup()

    def test_load_sites_by_number(self):
        sites = https_fixture.load_sites({'source': 'snap', 'count': 2}, self.dir)
        self.assertEqual(sorted(sites), ['1', '2'])
        self.assertEqual(sites['1']['host'], 'blog.example-owner.test')
        self.assertEqual(sites['2']['files'], ['app.css', 'app.js', 'images/logo.svg', 'index.html'])
        with patch.dict(os.environ, {'CIUKI_NS_SITES': str(self.dir / 'snap')}):
            self.assertEqual(sorted(https_fixture.load_sites({'source': 'nowhere', 'env': 'CIUKI_NS_SITES', 'count': 1}, ROOT)), ['1'])
        with self.assertRaises(EvidenceNotRun):
            https_fixture.load_sites({'source': 'snap', 'count': 3}, self.dir)
        with self.assertRaises(https_fixture.SitesAbsent):
            https_fixture.load_sites({'source': 'missing', 'count': 1}, self.dir)
        for bad in ({'source': 'snap'}, {'source': '/abs', 'count': 1}, {'source': '../x', 'count': 1},
                    {'source': 'snap', 'count': 1, 'sites': {}}, {'source': 'snap', 'count': 1, 'env': 'lower'}):
            with self.subTest(declaration=bad), self.assertRaises(ValueError):
                https_fixture.load_sites(bad, self.dir)

    def test_served_rewritten_aliased_and_recorded(self):
        sites = https_fixture.load_sites({'source': 'snap', 'count': 2}, self.dir)
        with https_fixture.FixtureServer(ROOT / 'tests/suites/fixtures/f6-browser', sites=sites) as server:
            def get(path):
                connection = http.client.HTTPConnection('127.0.0.1', server.http_port, timeout=5)
                connection.request('GET', path, headers={'Host': 'fixture.test'})
                response = connection.getresponse(); body = response.read(); connection.close()
                return response.status, response.getheader('Content-Type'), body
            status, kind, body = get('/site/2/')
            self.assertEqual((status, kind), (200, 'text/html; charset=utf-8'))
            self.assertIn(b'href="https://fixture.test/site/2/build/assets/app-9f3a.css"', body)
            self.assertIn(b'src="https://fixture.test/site/2/build/assets/app-77aa.js"', body)
            self.assertIn(b'href="https://fixture.test/site/2/it/progetti"', body)
            self.assertIn(b'src="https://fixture.test/site/2/images/logo.svg"', body)
            self.assertIn(b'href="https://fixture.test/site/2"', body)
            self.assertIn(b'href="https://elsewhere.test/x"', body)
            self.assertNotIn(b'example-owner', body)
            self.assertEqual(get('/site/2/build/assets/app-9f3a.css')[2], b'body{background:url(https://fixture.test/site/2/images/logo.svg)}')
            self.assertEqual(get('/site/2/build/assets/app-77aa.js')[:2], (200, 'application/javascript; charset=utf-8'))
            self.assertEqual(get('/site/2/images/logo.svg')[2], b'<svg/>')
            self.assertEqual(get('/site/2/headers.txt')[0], 404)
            self.assertEqual(get('/site/2/../../etc/passwd')[0], 404)
            self.assertEqual(get('/site/2/it/progetti')[0], 404)
            self.assertEqual(get('/site/9/')[0], 404)
            self.assertEqual(get('/site/2')[0], 301)
            self.assertEqual(get('/site/1/')[2], b'<p>second</p>')
            self.assertEqual(get('/page')[0], 200)
            snapshot = server.snapshot()
        self.assertEqual(snapshot['sites'], {'1': {'files': 1}, '2': {'files': 4}})
        self.assertNotIn('example-owner', json.dumps(snapshot))
        css = next(r for r in snapshot['requests'] if r.get('path') == '/site/2/build/assets/app-9f3a.css')
        self.assertEqual((css['site'], css['alias'], css['file']), ('2', 'app.css', 'app.css'))
        report = acceptance.browser_sites_report(
            {'outcome': 'pass', 'browser_fixture': snapshot},
            '[console] [netsurf] fetch url=https://fixture.test/site/2/ stage=done code=200 errno=0\n'
            '[console] [netsurf] fetch url=https://elsewhere.test/x stage=error code=0 errno=110\n'
            '[console] [netsurf] layout slow elapsed_us=9 class=local accepted=0\n')
        self.assertEqual((report['fixture_fetch_errors'], report['other_host_fetch_errors'], report['layout_rejections']), ([], 1, 1))
        self.assertIn('/site/2/it/progetti', report['missing_from_snapshot'])
        result = {'outcome': 'pass', 'browser_fixture': snapshot}
        acceptance.browser_sites_report(result, '[console] [netsurf] fetch url=https://fixture.test/site/2/x.css stage=error code=0\n')
        self.assertEqual((result['outcome'], result['reason']), ('fail', 'NetSurf fetch errors on fixture-served site resources'))


class RunnerIntegrationTests(unittest.TestCase):
    """acceptance cases through run.run_case and the scripted QEMU boundary."""
    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH); self.root = Path(self.temp.name)
        self.image = self.root / 'image.raw'; self.image.write_bytes(b'canonical immutable image')
        self.firmware = self.root / 'bios.bin'; self.firmware.write_bytes(b'firmware fixture')
        self.cgroup = self.root / 'cgroup'; self.cgroup.mkdir()
        (self.cgroup / 'memory.events').write_text('oom 0\noom_kill 0\n')
        self.img = self.root / 'fake-img'
        self.img.write_text('#!/usr/bin/env python3\nimport pathlib,sys\nassert sys.argv[1:4]==["create","-f","qcow2"]\n'
                            'pathlib.Path(sys.argv[-1]).write_bytes(b"fixture overlay")\n')
        self.img.chmod(0o755)
        self.script = self.root / 'scenario.json'
        self.screen = self.root / 'desktop.ppm'; self.screen.write_bytes(desktop_frame())
        self.patches = [patch.object(runner, 'git_identity', return_value={'revision': 'fixture', 'dirty': False}),
                        patch.dict(os.environ, {'CIUKI_FAKE_SCRIPT': str(self.script)})]
        for p in self.patches:
            p.start()
        self.profile = runner.load(ROOT / 'tests/profiles/qemu-t23.json')

    def tearDown(self):
        for p in reversed(self.patches):
            p.stop()
        self.temp.cleanup()

    def run_case(self, c, **scenario):
        scenario = {'normal_boot': True, 'screen': str(self.screen), **scenario}
        self.script.write_text(json.dumps(scenario))
        host = FakeHost(self.cgroup)
        with res.ExclusiveLock(self.root / 'shared.lock'):
            result, directory = runner.run_case(self.root, 'acc-fixture', c, self.profile, self.image,
                                                str(ROOT / 'tests/host/fake_qemu.py'), self.firmware, host=host, qemu_img=str(self.img))
        self.assertEqual(host.scope_pids(self.cgroup), [])
        if getattr(host, 'tx', None) is not None:
            os.close(host.tx); os.close(host.rx)
        self.assertEqual(json.loads((directory / 'result.json').read_text())['outcome'], result['outcome'])
        return result, directory

    def test_installed_fixture_lineage_is_retained_without_changing_verdict(self):
        c = case(base_image={'path': 'build/fixture.img', 'reason': 'installed fixture'},
                 steps=[{'name': 'done', 'wait': '^DONE$'}])
        sidecar = runner.fixture_lineage.sidecar(self.image)
        record = {'schema_version': 1, 'base_disk_sha256': 'a' * 64,
                  'fixture_sha256': runner.sha(self.image), 'source_result_sha256': 'b' * 64}
        for state in ('valid', 'missing', 'stale'):
            sidecar.unlink(missing_ok=True)
            if state != 'missing':
                sidecar.write_text(json.dumps({**record, **({'fixture_sha256': 'c' * 64} if state == 'stale' else {})}))
            with self.subTest(state=state):
                result, directory = self.run_case(c, records=['DONE'])
                self.assertEqual(result['outcome'], 'pass', result['reason'])
                persisted = json.loads((directory / 'result.json').read_text())['image']
                if state == 'valid':
                    self.assertEqual(persisted['lineage'], record)
                else:
                    self.assertNotIn('lineage', persisted)
                    self.assertIn('lineage_error', persisted)

    def test_timeout_dump_is_captured_before_failure_screenshot_in_real_loop(self):
        dump = ['[hungtask] dump reason=sysrq-t seq=4 tasks=1 now_ms=12345',
                '[hungtask] task name=registry state=D',
                '[hungtask] dump-end seq=4 lines=3 truncated=0']
        result, directory = self.run_case(case(steps=[{'name': 'hung', 'wait': '^never$', 'timeout': 1}]),
                                          records=['[win32] tick_ms=12000'], on_send_key=dump)
        self.assertEqual(result['outcome'], 'fail')
        self.assertTrue(result['timeout']['occurred'])
        step = result['acceptance']['steps'][0]
        self.assertEqual(step['timeout_dumps'][0]['status'], 'complete')
        self.assertEqual(step['timeout_dumps'][0]['lines'], dump)
        self.assertIn(dump[1], (directory / 'serial.log').read_text())
        commands = [json.loads(line)['execute'] for line in (directory / 'fake-qmp.jsonl').read_text().splitlines()]
        self.assertLess(commands.index('send-key'), commands.index('screendump'))
        self.assertEqual(result['acceptance']['guest_time']['last_serial_guest_ms'], 12000)

    def test_case_budget_is_guest_scaled_and_dump_survives_outer_deadline(self):
        # Short authored budgets exercise the production outer loop without
        # a 30-second sleep; JSON validation has its own existing tests.
        c = case(timeout=.2, steps=[{'name': 'hung', 'wait': '^never$', 'timeout': 60}])
        dump = ['[hungtask] dump reason=sysrq-t seq=5 tasks=0',
                '[hungtask] dump-end seq=5 lines=2 truncated=0']
        original = acceptance.GuestTime.expired
        observed = []
        def expired(clock, deadline, seconds, now):
            observed.append((seconds, clock.rate))
            return original(clock, deadline, seconds, now)
        with patch.object(acceptance, 'validate_case', return_value=acceptance.KIND), \
             patch.object(acceptance.GuestTime, 'rate', new_callable=lambda: property(lambda clock: .5)), \
             patch.object(acceptance.GuestTime, 'expired', expired):
            result, directory = self.run_case(c, on_send_key=dump)
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('case guest-time deadline exceeded', result['reason'])
        self.assertIn((.2, .5), observed)
        self.assertEqual(result['acceptance']['steps'][0]['timeout_dumps'][0]['status'], 'complete')
        self.assertGreaterEqual(result['timing']['host_monotonic_elapsed_seconds'], .4)
        self.assertTrue((directory / 'screen-00-fail.ppm').is_file())

    def test_private_play_precheck_uses_the_running_checkout(self):
        def local_only(spec, root):
            self.assertEqual(root, self.root)
            raise ValueError('private sustained-play workload missing in this checkout: ' + spec['manifest'])
        spec = {'manifest': 'legacy/local/win32-play/workloads.json', 'record': 'play-11',
                'serial': 'legacy/local/win32-play/play-11-serial.log',
                'identity': 'legacy/local/win32-play/play-11-identity.json'}
        with patch.object(acceptance.win32_play, 'load', side_effect=local_only) as loader:
            result, directory = self.run_case(case(id='private-play', play_gate=spec,
                                                  steps=[{'name': 'unreached', 'wait': '^NEVER$'}]))
        loader.assert_called_once()
        self.assertEqual(result['outcome'], 'not_run')
        self.assertIn('workload missing in this checkout: legacy/local/win32-play/workloads.json', result['reason'])
        self.assertFalse((directory / 'run.qcow2').exists())

    def test_missing_private_payload_stops_before_overlay_or_boot(self):
        with patch.dict(os.environ, CIUKI_PRIVATE_PAYLOADS='none'):
            result, directory = self.run_case(case(private_payloads=['/Programs/Example/setup.exe'],
                                                  steps=[{'name': 'unreached', 'wait': '^NEVER$'}]))
        self.assertEqual(result['outcome'], 'not_run')
        self.assertIn('required private payload absent', result['reason'])
        self.assertFalse((directory / 'run.qcow2').exists())

    def restart_case(self):
        quick = [{'keys': ['ctrl+esc', 'u'], 'pause': 0.05}]
        return case(
            id='restart', resets=1, timeout=60, items={'1': ['boot'], '7': ['restart'], '8': ['off']},
            steps=[{'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 0.1, 'timeout': 60},
                   {'name': 'b1-screen', 'check': 'boot', 'screen': {'geometry': [1024, 768], 'desktop': True}},
                   {'name': 'restart', 'check': 'restart', 'arm': 'reset', 'actions': [*quick, {'keys': 'r', 'pause': 0.05}, {'keys': 'ret'}]},
                   {'name': 'power', 'check': 'restart', 'timeout': 20,
                    'wait': [r'^\[power\] reboot requested by pid \d+ ', r'^\[storage\] completion drive=C kind=durable result=0 ',
                             r'^\[power\] stage=reset fallback=8042-triple-fault$'],
                    'fail': r'^\[storage\] shutdown (?:busy|refused) '},
                   {'name': 'reset', 'check': 'restart', 'wait_event': 'RESET', 'timeout': 20},
                   {'template': 'boot', 'prefix': 'b2', 'check': 'restart', 'settle': 0.1, 'timeout': 60},
                   {'name': 'shutdown', 'check': 'off', 'arm': 'shutdown', 'actions': [*quick, {'keys': 's', 'pause': 0.05}, {'keys': 'ret'}]},
                   {'name': 'off', 'check': 'off', 'wait_event': 'SHUTDOWN', 'timeout': 20}],
            assertions=[{'name': 'clean', 'check': 'restart', 'pattern': r'^\[scandisk\] start drive=C ', 'from': 'b2-loader', 'max': 0}])

    def restart_scenario(self):
        reset = {'qmp_event': {'event': 'RESET', 'data': {'guest': True, 'reason': 'guest-reset'}}}
        off = {'qmp_event': {'event': 'SHUTDOWN', 'data': {'guest': True, 'reason': 'guest-shutdown'}}}
        return {'records': ['L:CPU signature=00000673', 'SELECT_READY'],
                'on_key': {'n#1': boot_lines(), 'n#2': boot_lines(build='second'),
                           'r#1': ['[power] reboot requested by pid 3 attempt=1 progress=0 storage=pending',
                                   '[storage] completion drive=C kind=durable result=0 incomplete=0 generation=1 group=1',
                                   '[power] stage=reset fallback=8042-triple-fault', reset, {'delay': 0.2},
                                   'L:CPU signature=00000673', 'SELECT_READY'],
                           's#1': ['[power] power off requested by pid 3 attempt=1 progress=0 storage=pending', off]}}

    def test_restart_and_shutdown_pass(self):
        result, directory = self.run_case(self.restart_case(), **self.restart_scenario())
        self.assertEqual(result['outcome'], 'pass', (result['reason'], result.get('acceptance', {}).get('steps')))
        self.assertEqual(result['evidence_kind'], 'acceptance')
        self.assertIsNone(result['selector'])
        args = result['qemu']['arguments']
        self.assertNotIn('-no-reboot', args); self.assertIn('-no-shutdown', args); self.assertNotIn('-fw_cfg', args)
        acc = result['acceptance']
        self.assertEqual({k: v['status'] for k, v in acc['checks'].items()}, {'boot': 'pass', 'restart': 'pass', 'off': 'pass'})
        self.assertEqual([o['event'] for o in acc['observations']], ['RESET', 'SHUTDOWN'])
        self.assertEqual(acc['boots'], 2)
        self.assertEqual(acc['variables']['b2_build'], 'second')
        self.assertEqual(acc['items']['8'], {'checks': ['off'], 'status': 'pass'})
        self.assertEqual(sorted(p.name for p in directory.iterdir()), ['result.json', 'screen-04-b1-screen.ppm', 'serial.log'])
        self.assertIn(b'[power] stage=reset fallback=8042-triple-fault\n', (directory / 'serial.log').read_bytes())

    def test_unarmed_reset_forbidden_line_and_timeout_fail(self):
        scenario = self.restart_scenario()
        scenario['on_key']['n#1'] = boot_lines() + [{'qmp_event': {'event': 'RESET', 'data': {'guest': True, 'reason': 'guest-reset'}}}]
        result, directory = self.run_case(self.restart_case(), **scenario)
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('unexpected guest reset', result['reason'])
        self.assertTrue((directory / 'run.qcow2').is_file())          # a failing run keeps its overlay
        self.assertTrue((directory / 'screen-fail.ppm').is_file())
        scenario = self.restart_scenario()
        scenario['on_key']['n#1'] = boot_lines()[:2] + ['Ciuki VMM panic: halting.', 'more diagnostics']
        result, directory = self.run_case(self.restart_case(), **scenario)
        self.assertEqual(result['outcome'], 'fail')
        self.assertRegex(result['reason'], r'^forbidden serial line \d+: Ciuki VMM panic')
        self.assertIn(b'more diagnostics', (directory / 'serial.log').read_bytes())
        # No stimulus after a forbidden line: the step in progress is the failure.
        statuses = [step['status'] for step in result['acceptance']['steps']]
        self.assertEqual(statuses[statuses.index('fail') + 1:], ['not_run'] * (len(statuses) - statuses.index('fail') - 1))
        self.assertEqual(statuses[:statuses.index('fail')], ['pass'] * statuses.index('fail'))
        result, _ = self.run_case(case(id='late', timeout=30, steps=[{'name': 'w', 'wait': '^never$', 'timeout': 1}]),
                                  records=['L:CPU signature=1'])
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('step w: timeout after 1 s waiting for ^never$', result['reason'])
        self.assertEqual(result['acceptance']['steps'][0]['failure_kind'], 'timeout')

    def test_pending_case_never_launches_qemu(self):
        c = case(id='later', pending={'directive': 'fx-is5boot', 'requires': ['docs/design/no-such-design.md'], 'reason': 'not merged'})
        result, directory = self.run_case(c)
        self.assertEqual(result['outcome'], 'not_run')
        self.assertIn('pending fx-is5boot', result['reason'])
        self.assertFalse((directory / 'fake-arguments.json').exists())

    def test_required_pending_install_case_is_incomplete_without_launch(self):
        c = case(id='install-calibration', pending={'directive': 'fx-games20c', 'requires': [],
                 'blocking': True, 'reason': 'needs-lead-calibration: installer destination and sound menu'})
        result, directory = self.run_case(c)
        self.assertEqual(result['outcome'], 'not_run')
        self.assertTrue(result['reason'].startswith('required pending fx-games20c'))
        self.assertFalse((directory / 'fake-arguments.json').exists())
        state = acceptance.verdict([{'case': c['id'], 'outcome': result['outcome'], 'evidence': result}])
        self.assertEqual(state, ('INCOMPLETE', [], [c['id']]))

    @unittest.skipUnless(HAVE_XORRISO, 'xorriso required')
    def test_generated_media_insert_and_eject(self):
        c = case(id='cd', timeout=60, devices={'optical': 'empty'},
                 media={'std': {'generator': 'xorriso', 'level': 3, 'label': 'CIUKI_STD'}},
                 steps=[{'name': 'insert', 'check': 'cd', 'actions': [{'media': {'insert': 'std'}}]},
                        {'name': 'mount', 'check': 'cd', 'timeout': 20,
                         'wait': [r'^\[storage\] optical slot=\d+ drive=(?P<cd>[A-Z]) mode=ro generation=\d+ result=\d+ reason=mounted$',
                                  r'^\[user \d+\] \[desktop\] autoplay probe drive=<<cd>> entries=<<media_std_root>> ']},
                        {'name': 'eject', 'check': 'cd', 'actions': [{'media': {'eject': True}}]},
                        {'name': 'gone', 'check': 'cd', 'timeout': 20,
                         'wait': r'^\[storage\] optical slot=\d+ drive=<<cd>> mode=ro generation=\d+ result=-?\d+ reason=no_medium$'}])
        scenario = {'records': ['L:CPU signature=1'],
                    'on_qmp': {'blockdev-change-medium#1': ['[storage] optical slot=2 drive=D mode=ro generation=2 result=3 reason=mounted',
                                                            D + ' autoplay probe drive=D entries=3 run_kind=0 music=0 pictures=0 result=0'],
                               'eject#1': ['[storage] optical slot=2 drive=D mode=ro generation=3 result=-123 reason=no_medium']}}
        result, directory = self.run_case(c, **scenario)
        self.assertEqual(result['outcome'], 'pass', (result['reason'], result.get('acceptance', {}).get('steps')))
        args = result['qemu']['arguments']
        self.assertIn('ide-cd,drive=ciuki-optical,bus=ide.1,unit=0', args)
        media = result['acceptance_media'][0]
        self.assertEqual((media['name'], media['label'], media['root_entries']), ('std', 'CIUKI_STD', ['/DATA', '/LONG_DIRECTORY', '/README.TXT']))
        self.assertEqual(result['acceptance']['media']['std']['path'], 'media-std.iso')
        self.assertFalse(any(p.suffix == '.iso' for p in directory.iterdir()))   # passing runs keep no images

    def test_disk_inventory_of_an_installer_case(self):
        c = case(id='inst', timeout=60, disk=DiskAndSummaryTests.SPEC,
                 steps=[{'name': 'go', 'check': 'install', 'wait': '^L:CPU signature='}])
        good = {'added': [{'path': r'C:\Q3Ademo\quake3.exe', 'kind': 'file', 'size': 3, 'sha256': 'ab'},
                          {'path': r'C:\Q3Ademo\demoq3\pak0.pk3', 'kind': 'file', 'size': 9, 'sha256': 'x'}],
                'links': [{'path': 'C:\\WINDOWS\\Start Menu\\Programs\\Q\\quake3.lnk', 'target': '<foreign>'}],
                'menu_links': ['C:\\WINDOWS\\Start Menu\\Programs\\Q\\quake3.lnk']}
        with patch.object(runner.win32_inventory, 'overlay_delta', return_value=good) as delta:
            result, _ = self.run_case(c, records=['L:CPU signature=1', DRAINED])
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertEqual(delta.call_count, 1)
        self.assertEqual(result['acceptance']['disk']['status'], 'pass')
        with patch.object(runner.win32_inventory, 'overlay_delta', return_value={**good, 'menu_links': []}):
            result, _ = self.run_case(c, records=['L:CPU signature=1', DRAINED])
        self.assertEqual((result['outcome'], result['reason']), ('fail', 'acceptance checks failed: disk'))

    def test_disk_grow_is_staged_before_boot_and_read_at_the_grown_extent(self):
        """fx-hlspace: a disk_grow case stages its overlay once, before QEMU starts, records the
        fixture, and its disk inventory reads the grown C: (2048+2095104), not the image's."""
        import disk_resize
        c = case(id='grow', timeout=60, disk=DiskAndSummaryTests.SPEC,
                 disk_grow={'disk_mib': 1024, 'reason': 'the title needs more than the canonical C: has free'},
                 steps=[{'name': 'go', 'check': 'install', 'wait': '^L:CPU signature='}])
        good = {'added': [{'path': r'C:\Q3Ademo\quake3.exe', 'kind': 'file', 'size': 3, 'sha256': 'ab'},
                          {'path': r'C:\Q3Ademo\demoq3\pak0.pk3', 'kind': 'file', 'size': 9, 'sha256': 'x'}],
                'links': [{'path': 'C:\\WINDOWS\\Start Menu\\Programs\\Q\\quake3.lnk', 'target': '<foreign>'}],
                'menu_links': ['C:\\WINDOWS\\Start Menu\\Programs\\Q\\quake3.lnk']}
        fixture = {'disk_mib': 1024, 'disk_sectors': 2097152, 'c': {'start': 2048, 'sectors': 2095104}}
        order = []

        def stage(host, staged, image, overlay, directory, root, cancel_event=None):
            order.append('stage')
            self.assertTrue(Path(overlay).is_file())               # the run overlay exists already
            self.assertFalse((Path(directory) / 'fake-qmp.jsonl').exists())   # QEMU has not started
            self.assertEqual(staged['disk_grow'], c['disk_grow'])
            return fixture
        with patch.object(disk_resize, 'stage_grow', side_effect=stage) as staged, \
                patch.object(runner.win32_inventory, 'overlay_delta', return_value=good) as delta:
            result, directory = self.run_case(c, records=['L:CPU signature=1', DRAINED])
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertEqual((staged.call_count, order), (1, ['stage']))
        self.assertEqual(result['disk_grow_fixture'], fixture)
        self.assertEqual(json.loads((directory / 'result.json').read_text())['disk_grow_fixture'], fixture)
        self.assertEqual(delta.call_args.kwargs, {'after': (2048 * 512, 2095104 * 512)})
        # Without the declaration nothing is staged and the inventory reads the image's own C:.
        plain = {k: v for k, v in c.items() if k != 'disk_grow'}
        with patch.object(disk_resize, 'stage_grow') as staged, \
                patch.object(runner.win32_inventory, 'overlay_delta', return_value=good) as delta:
            result, _ = self.run_case(plain, records=['L:CPU signature=1', DRAINED])
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertEqual(staged.call_count, 0)
        self.assertNotIn('disk_grow_fixture', result)
        self.assertEqual(delta.call_args.kwargs, {})
        # A staging refusal ends the case before QEMU starts.
        with patch.object(disk_resize, 'stage_grow', side_effect=res.Refusal('clang is missing')):
            result, directory = self.run_case(c, records=['L:CPU signature=1', DRAINED])
        self.assertNotEqual(result['outcome'], 'pass')
        self.assertFalse((directory / 'fake-qmp.jsonl').exists())

    def test_large_installer_diagnostics_keep_complete_lines_and_a_bound(self):
        # Wise emits normal, distinct file probes while copying thousands
        # of files. The former 4 MiB total was reported as a broken line.
        c = case(id='diagnostics', timeout=60, serial_log_bytes=8*1024**2,
                 steps=[{'name': 'go', 'wait': '^DIAGNOSTICS_DONE$'}])
        lines = ['[win32] file-fail api=GetFileAttributes path=' + 'x'*450] * 9000
        result, directory = self.run_case(c, records=[], delayed_records=[*lines, 'DIAGNOSTICS_DONE'], delay=.1)
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        length = (directory/'serial.log').stat().st_size
        self.assertGreater(length, res.LOG_CAP)
        self.assertLessEqual(length, c['serial_log_bytes'])
        # The same complete lines with the default budget fail honestly.
        c.pop('serial_log_bytes')
        result, _ = self.run_case(c, records=[], delayed_records=[*lines, 'DIAGNOSTICS_DONE'], delay=.1)
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('serial log cap reached', result['reason'])

    def test_disk_absence_probe_through_runner(self):
        spec = {'menu_links': False, 'absent': [r'^C:\\Program Files\\Gone(?:\\|$)']}
        c = case(id='uninst', timeout=60, disk=spec, steps=[{'name': 'go', 'check': 'uninstall', 'wait': '^L:CPU signature='}])
        clean = {'added': [], 'changed': [], 'links': [], 'menu_links': [],
                 'probe': {'absent': [{'pattern': spec['absent'][0], 'count': 0, 'present': []}]}}
        with patch.object(runner.win32_inventory, 'overlay_delta', return_value=clean) as delta:
            result, _ = self.run_case(c, records=['L:CPU signature=1', DRAINED])
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertEqual(delta.call_args.args[4], {'absent': spec['absent']})
        self.assertEqual(result['acceptance']['disk']['absence']['absent'][0]['count'], 0)
        left = {**clean, 'probe': {'absent': [{'pattern': spec['absent'][0], 'count': 1, 'present': [r'C:\Program Files\Gone']}]}}
        with patch.object(runner.win32_inventory, 'overlay_delta', return_value=left):
            result, _ = self.run_case(c, records=['L:CPU signature=1', DRAINED])
        self.assertEqual((result['outcome'], result['reason']), ('fail', 'acceptance checks failed: disk'))

    def test_quiesce_disk_check_follows_the_drained_record(self):
        # fx-quiesce, acc-t23 B6 2bcc4822 beta-download-cancel: the last step
        # matched the cancel record; QMP quit followed at once and the overlay
        # still held the staging file NetSurf had unlinked into the cache.
        spec = {'menu_links': False, 'absent': [r'^C:\\Documents\\\.netsurf-']}
        c = case(id='cancel', timeout=60, disk=spec,
                 steps=[{'name': 'cancel-progress', 'wait': r'^(?:\[console\] )?\[netsurf\] download event=cancel phase=progress$'}])
        clean = {'added': [], 'changed': [], 'links': [], 'menu_links': [],
                 'probe': {'absent': [{'pattern': spec['absent'][0], 'count': 0, 'present': []}]}}
        seen = []
        def delta(host, image, overlay, directory, probe):
            seen.append((directory / 'fake-stopped').exists())
            lines = (directory / 'serial.log').read_text().splitlines()
            seen.append(lines.index(DRAINED) > lines.index('[console] [netsurf] download event=cancel phase=progress'))
            return clean
        with patch.object(runner.win32_inventory, 'overlay_delta', side_effect=delta):
            result, directory = self.run_case(c, records=['[console] [netsurf] download event=cancel phase=progress'],
                                              delayed_records=['[console] [netsurf] input target=chrome widget=dialog type=1 code=339 value=0 last=0',
                                                               DRAINED], delay=.5)
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertEqual(seen, [True, True])
        q = result['quiesce']
        self.assertEqual((q['status'], q['consumers']), ('drained', ['disk']))
        self.assertEqual(q['record_line'], 3)
        # No record: the case fails closed and its disk verdict is still recorded.
        with patch.object(runner.win32_inventory, 'overlay_delta', return_value=clean), \
             patch.object(runner.quiesce, 'QUIESCE_SECONDS', 1.0):
            result, directory = self.run_case(c, records=['[console] [netsurf] download event=cancel phase=progress'])
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('write-behind not drained', result['reason'])
        self.assertEqual(result['acceptance']['steps'][0]['status'], 'pass')
        self.assertEqual(result['quiesce']['status'], 'timeout')
        self.assertTrue((directory / 'screen-fail.ppm').is_file())

    def test_quiesce_shut_down_cases_are_unchanged(self):
        # The guest's own Shut Down drained storage; QEMU is stopped (-no-shutdown).
        spec = {'menu_links': False, 'absent': [r'^C:\\Program Files\\Gone(?:\\|$)']}
        off = {'qmp_event': {'event': 'SHUTDOWN', 'data': {'guest': True, 'reason': 'guest-shutdown'}}}
        c = case(id='off', timeout=60, disk=spec,
                 steps=[{'name': 'go', 'wait': '^L:CPU signature=', 'arm': 'shutdown', 'actions': [{'keys': 's'}]},
                        {'name': 'off', 'wait_event': 'SHUTDOWN', 'timeout': 20}])
        clean = {'added': [], 'changed': [], 'links': [], 'menu_links': [],
                 'probe': {'absent': [{'pattern': spec['absent'][0], 'count': 0, 'present': []}]}}
        with patch.object(runner.win32_inventory, 'overlay_delta', return_value=clean):
            result, _ = self.run_case(c, records=['L:CPU signature=1'], on_key={'s': ['[power] power off requested by pid 3', off]})
        self.assertEqual(result['outcome'], 'pass', result['reason'])
        self.assertEqual(result['quiesce'], {'status': 'guest_shutdown', 'consumers': ['disk']})

    def test_selftest_offline_evidence_through_runner(self):
        from contextlib import contextmanager
        self.dir = self.root
        log, serial = SelftestAcceptanceTests.fixtures(dos_records=True)
        volume, self.image = SelftestAcceptanceTests.fat_fixture(self, log.encode('ascii'))
        c = SelftestAcceptanceTests.definition()
        c['timeout'] = 30  # scripted host boundary; never wait the TCG ceiling
        records = ['L:CPU signature=00000673', 'SELECT_READY']
        after_t = ['L:SELFTEST=1', *boot_lines()[:2], *serial.decode('ascii').splitlines(), DRAINED]
        exports = []
        @contextmanager
        def exported(host, overlay, directory, offset, size):
            self.assertEqual(host.scope_pids(self.cgroup), [])
            exports.append((offset, size))
            yield volume
        with patch.object(FakeHost, 'export_readonly', exported):
            result, directory = self.run_case(c, records=records, on_key={'t': after_t})
        self.assertEqual(result['outcome'], 'pass', result.get('reason'))
        evidence = result['acceptance']['selftest']
        self.assertEqual(evidence['counts'], {'PASS': 41, 'SKIP': 1, 'PASS*': 0, 'FAIL': 0})   # fx-gap61 round 4: 42 checks (NW-1 PCI ID added)
        self.assertIn('timing', evidence)
        self.assertEqual(exports, [(512, 6000 * 512)])
        self.assertFalse((directory / 'run.qcow2').exists())
        self.assertEqual((directory / 'SELFTEST.LOG').read_text(), log)
        self.assertIn('SELFTEST.LOG', result['retention']['passing_files'])

    def test_site_snapshots_absent_or_served(self):
        c = {'id': 'site', 'probe': 'browser', 'profile': 'qemu-t23', 'item': 5, 'title': 'site',
             'selector': 'f6:browser run={run_id} url=https://fixture.test/site/1/', 'device_exceptions': {'network': 'i82559er'},
             'browser_sites': {'source': 'build/downloads/ns-sites-none', 'env': 'CIUKI_TEST_SITES', 'count': 1}, 'timeout': 30,
             'expected': {'terminal': 'END', 'predicates': [{'where': {'event': 'DATA', 'case': 'page'}, 'fields': {'status': {'eq': 200}},
                                                             'exact_count': 1}]}}
        result, directory = self.run_case(c, normal_boot=False)
        self.assertEqual(result['outcome'], 'not_run')
        self.assertIn('site snapshots absent', result['reason'])
        self.assertFalse((directory / 'fake-arguments.json').exists())
        site = self.root / 'snap' / 'www.example-owner.test'; site.mkdir(parents=True)
        (site / 'index.html').write_text('<p>x</p>')
        records = [{'event': 'BEGIN'}, {'event': 'DATA', 'case': 'page', 'status': '200'}, {'event': 'END', 'status': 'PASS'},
                   '[console] [netsurf] fetch url=https://fixture.test/site/1/ stage=done code=200 errno=0']
        with patch.dict(os.environ, {'CIUKI_TEST_SITES': str(self.root / 'snap')}):
            result, _ = self.run_case(c, normal_boot=False, records=records)
            self.assertEqual(result['outcome'], 'pass', result['reason'])
            self.assertEqual(result['browser_fixture']['sites'], {'1': {'files': 1}})
            self.assertEqual(result['browser_sites']['fetches_done'], 1)
            result, _ = self.run_case(c, normal_boot=False, records=records + [
                '[console] [netsurf] fetch url=https://fixture.test/site/1/app.css stage=error code=0 errno=104'])
            self.assertEqual((result['outcome'], result['reason']), ('fail', 'NetSurf fetch errors on fixture-served site resources'))
        self.assertNotIn('example-owner', json.dumps(result))


class MainTests(unittest.TestCase):
    def test_case_selection_gate_and_summary(self):
        suite = runner.load_suite('acc-t23')
        picked = runner.select_cases(suite, ['acc-quake3', 'acc-netsurf-site-2'])
        self.assertEqual([c['id'] for c in picked['cases']], ['acc-quake3', 'acc-netsurf-site-2'])
        with self.assertRaises(res.Refusal):
            runner.select_cases(suite, ['nope'])
        with self.assertRaises(res.Refusal):
            runner.select_cases({'cases': [{'id': 'boot', 'probe': 'boot'}]}, ['boot'])

    def test_main_runs_cases_independently_until_a_gate_and_writes_the_page(self):
        calls = []
        def fake_run(root, suite, c, profile, image, executable, firmware, keep=False):
            if calls:
                checkpoint=json.loads((root/'build/test-runs/acc-t23/summary.json').read_text())
                self.assertEqual((checkpoint['cases'][-1]['case'],checkpoint['cases'][-1]['outcome']),('acc-netsurf-live','not_run'))
                self.assertNotEqual(acceptance.verdict(checkpoint['cases'])[0],'ACCEPTED')
            calls.append(c['id'])
            failed = (c['id'] in ('acc-quake3', 'acc-desktop-cd') and self.gate_fails or c['id'] == 'acc-quake3'
                      or c['id'] == 'beta-download-large' and self.download_fails)
            result = {'run_id': 'r' + str(len(calls)), 'outcome': 'fail' if failed else 'pass', 'reason': 'x',
                      'acceptance': {'item': c.get('item'), 'title': c.get('title'), 'checks': {'boot': {'status': 'fail' if failed else 'pass'}}},
                      'image': {'sha256': 'cd' * 32}, 'build_manifest': {'revision': 'r'}}
            directory = SCRATCH / 'main' / c['id']; directory.mkdir(parents=True, exist_ok=True)
            return result, directory
        out = SCRATCH / 'main-root'
        (out / 'build/test-runs').mkdir(parents=True, exist_ok=True)
        image = out / 'image.raw'; image.write_bytes(b'image')
        # run.main classifies every case (case_kind -> validate_case), and the DOS game cases read
        # the title catalog and its pins from ROOT: give the scratch root the real ones.
        real = Path(acceptance.__file__).resolve().parents[2]
        for rel in ('tests/dos-titles', 'config/dos-titles.json', 'third_party/games'):
            link = out / rel
            if not link.exists():
                link.parent.mkdir(parents=True, exist_ok=True); link.symlink_to(real / rel)
        for gate_fails, download_fails, expected in ((False, False, len(SUITE['cases'])),
                                                    (False, True, len(SUITE['cases'])), (True, False, 1)):
            self.gate_fails = gate_fails; self.download_fails = download_fails; calls.clear()
            (out / 'build/test-runs/acc-t23').mkdir(parents=True, exist_ok=True)
            with patch.object(runner, 'ROOT', out), patch.object(runner, 'run_case', fake_run), \
                    patch.object(runner, 'load_suite', lambda name: copy.deepcopy(SUITE)), \
                    patch.object(runner.res, 'common_lock', lambda root: root / 'lock'), \
                    patch.object(runner.res, 'SlotLock', NoLock), patch.object(runner.Host, 'preflight', lambda self, root: 3), \
                    patch.object(runner.shutil, 'which', lambda name: '/usr/bin/true'), \
                    patch.object(runner, 'find_firmware', lambda executable: image), \
                    patch.object(runner, 'load', lambda path: PROFILE if 'profiles' in str(path) else json.loads(Path(path).read_text())), \
                    patch.object(runner.browser_wan, 'acceptance_row', return_value={
                        'case':'acc-netsurf-live', 'item':5, 'title':'Live sites', 'blocking':True,
                        'outcome':'not_run', 'reason':'private evidence missing'}) as live_gate, \
                    patch('sys.stdout'):
                (out / 'config').mkdir(exist_ok=True)
                (out / 'config/toolchain.json').write_text(json.dumps({'qemu_machine': PROFILE['machine']}))
                code = runner.main(['acc-t23', '--image', str(image)])
            self.assertEqual(code, 1)
            live_gate.assert_called_once_with(image, required_environments=('qemu-t23',))
            self.assertEqual(len(calls), expected)
            page = (out / 'build/test-runs/acc-t23/summary.txt').read_text()
            self.assertIn('verdict BLOCKED', page)
            data = json.loads((out / 'build/test-runs/acc-t23/summary.json').read_text())
            self.assertEqual(len(data['cases']), len(SUITE['cases'])+1)
            self.assertEqual((data['cases'][-1]['case'],data['cases'][-1]['outcome']),('acc-netsurf-live','not_run'))
            if gate_fails:
                self.assertEqual(data['cases'][1]['reason'], 'gate acc-desktop-cd failed')
                self.assertEqual(data['cases'][1]['item'], 2)


class NoLock:
    def __init__(self, path): pass
    def __enter__(self): return self
    def __exit__(self, *a): return False


SUITE = runner.load_suite('acc-t23')
PROFILE = runner.load(ROOT / 'tests/profiles/qemu-t23.json')


if __name__ == '__main__':
    unittest.main()

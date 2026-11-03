"""fx-bioquiet: the calibration settle on a VGA text screen that blinks.

After Bio Menace quits, its order screen stays on the DOS prompt with
attribute-blink cells (Attribute Mode Control bit 3, attribute bit 7) beside
the blinking cursor. The DOS window renders both phase clocks from guest time
(src/kernel/vm/dosvm_internal.h DOSVM_CURSOR_TICKS / DOSVM_BLINK_TICKS), so a
screen whose content never changes cycles through four states. The harness
samples once per host second, and under `-icount shift=1,sleep=on` the guest
clock ran at 0.659 of the host's in acc-t23 run f89dc35c: the samples alias the
cycle and every 3 s window showed three or four states. The old quiet() rule
(one state, or two toggling) never matched for 300 s.

Host only: no QEMU, no runner lock (the session test drives
dos_calibrate.Session over acceptance's FakeQMP on a virtual clock).
"""
import random
import re
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import dos_calibrate as cal  # noqa: E402

HEADER = (ROOT / 'src/kernel/vm/dosvm_internal.h').read_text()
CURSOR_TICKS = int(re.search(r'#define DOSVM_CURSOR_TICKS (\d+)u', HEADER)[1])
BLINK_TICKS = int(re.search(r'#define DOSVM_BLINK_TICKS (\d+)u', HEADER)[1])
VGA_SOURCE = (ROOT / 'src/kernel/vm/dosvm_vga.c').read_text()
RECORD_CAP = int(re.search(r'#define DOSVM_WINDOW_VIDEO_RECORDS (\d+)u', VGA_SOURCE)[1])

PERF = ('[dosvm] perf vm=1 gen=7899 exits=246 gp=246 pf=0 db=0 timer=0 other=0 pm=0 busy_pm=3 '
        'idle_2f=0 idle_28=%d idle_16=0 idle_hlt=0')
TEXT = '[dosvm-window] video vm=1 gen=7899 vbe=0 width=640 height=400 text=1'
GRAPHICS = '[dosvm-window] video vm=1 gen=7899 vbe=0 width=320 height=200 text=0'
F89_RATIO = 0.659          # guest/host clock after the quit in run f89dc35c (194 guest s in 300 host s)
CADENCE = 1.025            # SAMPLE_PERIOD on run.py's 25 ms tick


def text_state(content, guest_ms, blink=True, cursor=True):
    """What the DOS window shows: dosvm_vga.c dosvm_vga_present's phases."""
    return (content,
            blink and (guest_ms // BLINK_TICKS) & 1,
            cursor and (guest_ms // CURSOR_TICKS) & 1)


def replay(settle, ratio, cadence=CADENCE, offset=0.0, content=lambda t: 'prompt', idle=None, phases=True,
           until=None, jitter=0.0, seed=0):
    """Poll one settle with samples of a text screen; returns (status, host t)."""
    rnd = random.Random(seed); t = 0.0
    until = until if until is not None else settle.spec['timeout'] + 1
    while t <= until:
        status = settle.poll(t, None, text_state(content(t), int(offset + t * ratio * 1000)), idle, phases)
        if status is not None:
            return status, t
        t += cadence + rnd.uniform(0, jitter)
    return None, t


def idle_watch(records=8):
    watch = cal.IdleWatch()
    for _ in range(records):
        watch.feed(PERF % 41, (1, 7899))
    return watch


class PhaseModelTests(unittest.TestCase):
    def test_kernel_phase_clocks_make_four_states_per_second(self):
        # The model the regression depends on: a static text screen with
        # blinking cells and a cursor shows 2 x 2 states, one cycle per second.
        self.assertEqual((CURSOR_TICKS, BLINK_TICKS), (250, 500))
        states = {text_state('prompt', ms) for ms in range(0, 1000)}
        self.assertEqual(len(states), cal.TEXT_PHASES)
        self.assertEqual(cal.VIDEO_RECORDS_MAX, RECORD_CAP)


class QuietRuleTests(unittest.TestCase):
    def test_old_rules_are_kept(self):
        constant = [(t, 'A') for t in range(6)]
        self.assertTrue(cal.quiet(constant, 5, 4, phases=True))
        change = [(t, 'A' if t < 3 else 'B') for t in range(6)]
        self.assertFalse(cal.quiet(change, 5, 4, phases=True))     # B is new: not quiet until A left
        blink = [(t, 'AB'[t % 2]) for t in range(6)]
        self.assertTrue(cal.quiet(blink, 5, 4, phases=False))
        cycle = [(t, 'ABC'[t % 3]) for t in range(30)]
        self.assertFalse(cal.quiet(cycle, 29, 3))                  # graphics or unknown mode: strict

    def test_a_text_cycle_of_recurring_states_is_quiet(self):
        cycle = [(t, 'ABCD'[t % 4]) for t in range(30)]
        self.assertTrue(cal.quiet(cycle, 29, 3, phases=True))
        self.assertFalse(cal.quiet(cycle[:4], 3, 3, phases=True))  # first sight of each state: not yet

    def test_new_states_are_never_quiet(self):
        counter = [(t, 'copied %d%%' % t) for t in range(60)]
        self.assertFalse(cal.quiet(counter, 59, 3, phases=True))
        five = [(t, 'ABCDE'[t % 5]) for t in range(60)]
        self.assertFalse(cal.quiet(five, 59, 5, phases=True))     # more states than cursor x blink
        # A new screen whose phases cycle: quiet only once every state of the
        # window recurred, never on its first appearance.
        new = [(t, 'ABCD'[t % 4] if t < 20 else 'WXYZ'[t % 4]) for t in range(40)]
        first = next(t for t in range(20, 40) if cal.quiet(new[:t + 1], t, 3, phases=True))
        self.assertEqual(first, 23 + 3)                             # the last new state (t=23) left the window

    def test_lookback_is_bounded(self):
        # States seen only long before (an earlier screen) are not evidence.
        old = [(t, 'ABCD'[t % 4]) for t in range(4)] + [(t, 'E') for t in range(4, 40)]
        late = old + [(40, 'A'), (41, 'B'), (42, 'A'), (43, 'B'), (44, 'C')]
        self.assertFalse(cal.quiet(late, 44, 3, phases=True))
        self.assertGreater(40 - 3, cal.phase_lookback(3))


class SettleReplayTests(unittest.TestCase):
    """The failing step, sound-setup-20 of acc-install-biomenace: Y to quit,
    then an idle settle of 3 s within 300 s, changed=True from the game's
    320x200 graphics screen."""
    STEP = {'settle': {'kind': 'idle', 'seconds': 3, 'timeout': 300, 'changed': True}, 'expectation': None}

    def settle(self):
        return cal.Settle(self.STEP, 0, {('game-menu', 0, 0)}, idle_from=0)

    def test_the_f89dc35c_prompt_settles(self):
        status, t = replay(self.settle(), F89_RATIO, idle=idle_watch())
        self.assertEqual(status, 'idle')
        self.assertLess(t, 30)

    def test_the_f89dc35c_prompt_never_settled_under_the_strict_rule(self):
        # The defect: without the text phases the same screen is unmatched.
        status, t = replay(self.settle(), F89_RATIO, idle=idle_watch(), phases=False)
        self.assertEqual(status, 'unmatched')

    def test_every_clock_ratio_settles(self):
        # Guest/host ratios 0.43-0.66 were measured on the acc-t23 runs; the
        # settle may not depend on them.
        for seconds in (3, 5):
            step = {'settle': {'kind': 'quiet', 'seconds': seconds, 'timeout': 300, 'changed': False}, 'expectation': None}
            worst = 0.0
            for ratio in [r / 100 for r in range(20, 201, 3)]:
                for seed in range(6):
                    offset = random.Random(seed).uniform(0, 1000)
                    status, t = replay(cal.Settle(step, 0), ratio, offset=offset, jitter=0.06, seed=seed)
                    self.assertEqual(status, 'quiet', (seconds, ratio, seed))
                    worst = max(worst, t)
            self.assertLess(worst, 2 * (cal.phase_lookback(seconds) + seconds), seconds)

    def test_a_cursor_only_prompt_and_a_steady_screen_still_settle(self):
        step = {'settle': {'kind': 'quiet', 'seconds': 3, 'timeout': 60, 'changed': False}, 'expectation': None}
        for ratio in (0.43, 0.6, 0.659, 1.0):
            status, _ = replay(cal.Settle(step, 0), ratio, content=lambda t: 'C:\\>')
            self.assertEqual(status, 'quiet')

    def test_a_progressing_text_screen_is_unmatched(self):
        step = {'settle': {'kind': 'quiet', 'seconds': 3, 'timeout': 60, 'changed': False}, 'expectation': None}
        status, _ = replay(cal.Settle(step, 0), F89_RATIO, content=lambda t: 'file %d' % int(t))
        self.assertEqual(status, 'unmatched')

    def test_a_busy_guest_is_not_idle_even_on_a_cycling_screen(self):
        watch = cal.IdleWatch()
        for _ in range(8):
            watch.feed(PERF.replace('busy_pm=3', 'busy_pm=500') % 0, (1, 7899))
        status, _ = replay(self.settle(), F89_RATIO, idle=watch)
        self.assertEqual(status, 'unmatched')


class VideoWatchTests(unittest.TestCase):
    def test_text_phases_follow_the_window_mode_records(self):
        watch = cal.VideoWatch()
        self.assertFalse(watch.text_phases())                      # mode unknown
        watch.feed(TEXT, (1, 7899)); self.assertTrue(watch.text_phases())
        watch.feed(GRAPHICS, (1, 7899)); self.assertFalse(watch.text_phases())
        watch.feed(TEXT.replace('vm=1', 'vm=2'), (1, 7899)); self.assertFalse(watch.text_phases())   # another VM
        watch.feed(TEXT, (1, 7899)); self.assertTrue(watch.text_phases())
        while watch.records < RECORD_CAP:
            watch.feed(TEXT, (1, 7899))
        self.assertFalse(watch.text_phases())                      # records stopped: the mode is no longer known


try:
    import run as runner  # noqa: E402
    from test_acceptance import FakeQMP, boot_lines, drive, ppm  # noqa: E402
    from test_dos_calibrate import VM_LINES, Base, short_steps  # noqa: E402
    from test_dos_games20 import catalog_root  # noqa: E402
    HELPERS = None
except ImportError as error:   # pragma: no cover - reported as a skip
    HELPERS = str(error)


class CyclingQMP(FakeQMP if HELPERS is None else object):
    """Once the DOS window is up, screendumps cycle through `cycle` (an aliased blink)."""
    cycle = (); active = staticmethod(lambda: False); turn = 0

    def command(self, name, arguments=None):
        if name == 'screendump' and self.active():
            self.commands.append((name, arguments))
            Path(arguments['filename']).write_bytes(self.cycle[self.turn % len(self.cycle)])
            self.turn += 1
            return {}
        return super().command(name, arguments)


@unittest.skipIf(HELPERS is not None, HELPERS)
class SessionWiringTests(Base if HELPERS is None else unittest.TestCase):
    """Session.tick hands the window's mode to the settle."""
    def setUp(self):
        super().setUp()
        self.catalog = catalog_root(self.root / 'catalog')
        self.patches = [patch.object(cal, 'BOOT_SETTLE', 0), patch.object(cal, 'VM_SETTLE', 0)]
        for p in self.patches:
            p.start()

    def tearDown(self):
        for p in self.patches:
            p.stop()
        super().tearDown()

    def explore(self, video_line):
        value = short_steps(settle={'kind': 'quiet', 'seconds': 3, 'timeout': 60, 'changed': False})
        case = cal.bootstrap(value['title'])
        case['_dos_calibrate'] = {'title': value['title'], 'steps': value, 'archive_dir': None, 'text_records': False, 'replace': False}
        cal.validate_case(case)
        session = cal.Session(case, 'abcd1234', self.root, self.catalog, read_ppm=runner.read_ppm, observe_screen=None)
        session.output.mkdir(parents=True); session.prepared = True
        lines = VM_LINES[:2] + [video_line]
        qmp = CyclingQMP(frames=[ppm((0, 0, 0))], on_key={'n#1': boot_lines(), 'ret#1': lines}, parser=session.parser)
        qmp.cycle = [ppm((10, 10, 10)), ppm((20, 20, 20)), ppm((30, 30, 30))]   # three states, sampled in turn
        qmp.active = lambda: session.video.latest is not None
        drive(session, qmp, until=400.0, step=0.05, lines=[(0, 'L:CPU signature=1'), (0.1, 'SELECT_READY')])
        self.assertTrue(session.rows, session.failed)
        return session.rows[0]['result']

    def test_a_text_window_cycling_three_states_is_quiet(self):
        self.assertEqual(self.explore(VM_LINES[2]), 'quiet')

    def test_a_graphics_window_cycling_three_states_is_not(self):
        self.assertEqual(self.explore(VM_LINES[2].replace('text=1', 'text=0')), 'unmatched')


if __name__ == '__main__':
    unittest.main()

"""fx-upd12xfails round 2: a calibration key the game never saw is pressed again.

acc-install-wolf3d failed on upd12x (runs 1ca73a63 and 6c526b60) because one
Wolf3D menu key reached the DOS VM together with its release: the kernel's
exposure record says `why=queued us=106` (the guest read the make after the
host had already released the key), Wolf3D samples its Keyboard[] table, so
the Confirm dialog never saw the `y` and the route fell out of step. Lead
decision (directive fx-upd12xfails, round 2): the harness presses again only
a key whose record proves the game never saw it; the product is unchanged.

Host only: no QEMU, no runner lock. dos_calibrate.Session runs over
acceptance's FakeQMP on a virtual clock; a scripted "game" answers each
calibration key with a screen change (seen) or nothing (lost) and prints the
key's exposure record a few seconds later, as dosvm_kbd_report does.
"""
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import acceptance  # noqa: E402
import dos_calibrate as cal  # noqa: E402
import dos_keys  # noqa: E402

try:
    import run as runner  # noqa: E402
    from test_acceptance import FakeQMP, boot_lines, ppm  # noqa: E402
    from test_dos_calibrate import VM_LINES, Base, short_steps  # noqa: E402
    from test_dos_games20 import catalog_root  # noqa: E402
    HELPERS = None
except ImportError as error:   # pragma: no cover - reported as a skip
    HELPERS = str(error)

# Verbatim records of the failing runs (lead checkout, build/test-runs/acc-t23).
WOLF_Y_1CA73A63 = ('[dosvm] key vm=1 gen=6521 seq=555 code=015 mbits=0 rbits=0 why=queued us=106 '
                   'fg=0 excluded=0 hold=0 lost=0')
WOLF_DOWN_6C526B60 = ('[dosvm] key vm=1 gen=6695 seq=530 code=150 mbits=0 rbits=0 why=queued us=110 '
                      'fg=0 excluded=0 hold=0 lost=0')
WOLF_DOWN_LIVE = ('[dosvm] key vm=1 gen=6695 seq=526 code=150 mbits=0 rbits=0 why=live us=30710 '
                  'fg=28603816 excluded=0 hold=0 lost=0')
PROMPT_RET = ('[dosvm] key vm=1 gen=6521 seq=99 code=01c mbits=0 rbits=1 why=bios us=30936 '
              'fg=0 excluded=0 hold=0 lost=7')


class RecordTests(unittest.TestCase):
    def test_the_failing_records_parse_and_prove_the_key_unseen(self):
        y = dos_keys.exposure(WOLF_Y_1CA73A63)
        self.assertEqual((y['vm'], y['gen'], y['seq'], y['code'], y['why'], y['us']), (1, 6521, 555, 0x015, 'queued', 106))
        self.assertIn(y['why'], dos_keys.NEVER_SEEN)
        self.assertIn(dos_keys.exposure(WOLF_DOWN_6C526B60)['why'], dos_keys.NEVER_SEEN)
        for seen in (WOLF_DOWN_LIVE, PROMPT_RET):
            self.assertNotIn(dos_keys.exposure(seen)['why'], dos_keys.NEVER_SEEN)
        self.assertIsNone(dos_keys.exposure('[dosvm] kbd vm=1 gen=6521 events=2 queued=2'))

    def test_set1_codes_match_the_recorded_keys(self):
        # The codes the VM printed for the calibration's keys in 1ca73a63/6c526b60.
        for key, code in (('y', 0x015), ('ret', 0x01c), ('esc', 0x001), ('up', 0x148), ('down', 0x150),
                          ('c', 0x02e), ('shift', 0x02a), ('spc', 0x039), ('l', 0x026), ('semicolon', 0x027)):
            self.assertEqual(dos_keys.SET1[key], code, key)
        # Every key a calibration can name has a code, except the three without one unambiguous code.
        self.assertEqual(set(acceptance.QCODES) - set(dos_keys.SET1), {'pause', 'print', 'menu'})
        self.assertEqual(len(set(dos_keys.SET1.values())), len(dos_keys.SET1))

    def test_only_a_single_plain_key_step_is_watched(self):
        def step(*actions):
            return {'actions': list(actions)}
        self.assertEqual(cal.repress_code(step({'keys': ['y'], 'hold': 0.2})), 0x015)
        self.assertEqual(cal.repress_code(step({'keys': ['down'], 'pause': 0.8, 'hold': 0.2})), 0x150)
        self.assertEqual(cal.repress_code(step({'keys': 'enter'})), 0x01c)          # an alias
        self.assertIsNone(cal.repress_code(step({'keys': ['down', 'down']})))       # a later key was already sent
        self.assertIsNone(cal.repress_code(step({'keys': ['shift+tab']})))          # a chord
        self.assertIsNone(cal.repress_code(step({'text': 'Y'})))
        self.assertIsNone(cal.repress_code(step({'text': 'C:'}, {'keys': ['ret']})))
        self.assertIsNone(cal.repress_code(step({'keys': ['pause']})))
        self.assertIsNone(cal.repress_code(step({'keys': ['apps']})))               # qcode menu
        self.assertIsNone(cal.repress_code(step()))


class GameQMP(FakeQMP if HELPERS is None else object):
    """A DOS game behind the FakeQMP. After the bootstrap's ret#1 (the Run
    dialog's command), every ret press is a calibration key: `script[n]` says
    what press n does, ('live'|'queued'|'none', screen_changes). The record is
    printed `delay` s after the press (one report interval of guest time)."""
    def __init__(self, script, delay=3.0, **kwargs):
        super().__init__(**kwargs)
        self.script = list(script); self.delay = delay; self.now = 0.0; self.later = []
        self.state = 0; self.presses = 0; self.seq = 100; self.active = lambda: False

    def input_events(self, events, private=False):
        super().input_events(events, private)
        for event in events:
            if event['data']['down'] and event['data']['key']['data'] == 'ret' and self.counts['ret'] > 1:
                why, changes = self.script[self.presses] if self.presses < len(self.script) else ('live', True)
                self.presses += 1; self.seq += 2
                if changes:
                    self.state += 1
                if why != 'none':
                    us = 106 if why == 'queued' else 40000
                    self.later.append((self.now + self.delay, '[dosvm] key vm=1 gen=7 seq=%d code=01c mbits=0 rbits=0 '
                                       'why=%s us=%d fg=0 excluded=0 hold=0 lost=0' % (self.seq, why, us)))

    def command(self, name, arguments=None, private=False):
        if name == 'screendump' and self.active():
            self.commands.append((name, arguments))
            Path(arguments['filename']).write_bytes(ppm((10 * (self.state % 20), 40, 40)))
            return {}
        return super().command(name, arguments, private)


@unittest.skipIf(HELPERS is not None, HELPERS)
class RepressSessionTests(Base if HELPERS is None else unittest.TestCase):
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

    def explore(self, script, delay=3.0, settle=None, actions=None, records=True):
        value = short_steps(settle=settle or {'kind': 'quiet', 'seconds': 3, 'timeout': 60, 'changed': True})
        for step in value['steps']:
            step['actions'] = [dict(a) for a in (actions or [{'keys': ['ret'], 'pause': 0.8, 'hold': 0.2}])]
        case = cal.bootstrap(value['title'])
        case['_dos_calibrate'] = {'title': value['title'], 'steps': value, 'archive_dir': None, 'text_records': False, 'replace': False}
        cal.validate_case(case)
        session = cal.Session(case, 'abcd1234', self.root, self.catalog, read_ppm=runner.read_ppm, observe_screen=None)
        session.output.mkdir(parents=True); session.prepared = True
        # A VM that prints exposure records shows one for the prompt's first key (a BIOS read).
        prompt = ['[dosvm] key vm=1 gen=7 seq=1 code=01c mbits=0 rbits=1 why=bios us=30000 fg=0 excluded=0 hold=0 lost=0']
        qmp = GameQMP(script, delay, frames=[ppm((0, 0, 0))], on_key={'n#1': boot_lines(), 'ret#1': VM_LINES + (prompt if records else [])},
                      parser=session.parser)
        if not records:
            qmp.delay = 1e9
        qmp.active = lambda: session.video.latest is not None
        pending = [(0, 'L:CPU signature=1'), (0.1, 'SELECT_READY')]
        now = 0.0
        while now < 600.0 and not session.done and not session.failed:
            qmp.now = now
            due = sorted(pending + qmp.later, key=lambda x: x[0])
            for when, text in [x for x in due if x[0] <= now]:
                session.parser.feed(text.encode() + b'\n')
            pending = [x for x in pending if x[0] > now]; qmp.later = [x for x in qmp.later if x[0] > now]
            session.tick(now, qmp)
            now += 0.05
        self.assertTrue(session.done, session.failed)
        return session, qmp

    def test_a_key_the_game_never_saw_is_pressed_again(self):
        # Step 2's press: queued, the screen stays (the Confirm dialog of 1ca73a63); the re-press is seen.
        session, qmp = self.explore([('live', True), ('queued', False), ('live', True)])
        self.assertEqual(len(session.rows), 4)   # one step per install20 phase
        self.assertNotIn('represses', session.rows[0])
        first, second = session.rows[1:3]
        self.assertEqual(first['result'], 'quiet')
        self.assertEqual(len(first['represses']), 1)
        repress = first['represses'][0]
        self.assertEqual((repress['key'], repress['why'], repress['us']), ('ret', 'queued', 106))
        self.assertEqual(sum(1 for s in first['stimuli'] if s.get('keys') == 'ret'), 2)
        self.assertNotIn('represses', second)
        self.assertEqual(qmp.presses, 5)

    def test_a_seen_key_is_never_pressed_again_and_its_record_is_awaited(self):
        session, qmp = self.explore([('live', True), ('live', True)], delay=5.0)
        self.assertEqual(qmp.presses, 4)
        self.assertTrue(all('represses' not in r for r in session.rows))
        # The quiet settle (3 s) would end before the record (5 s after the press); it waits for it.
        self.assertGreaterEqual(session.rows[0]['elapsed'], 5.0)

    def test_a_queued_key_that_moved_the_screen_is_not_pressed_again(self):
        # A game that latches the last make (Wolf3D IN_Ack's LastScan) saw the key.
        session, qmp = self.explore([('live', True), ('queued', True), ('live', True)])
        self.assertEqual(qmp.presses, 4)
        self.assertTrue(all('represses' not in r for r in session.rows))
        self.assertEqual([r['result'] for r in session.rows], ['quiet'] * 4)

    def test_a_step_without_a_baseline_is_not_pressed_again(self):
        # The first step has no previous screen to compare with: a change cannot be excluded.
        session, qmp = self.explore([('queued', False), ('live', True)])
        self.assertEqual(qmp.presses, 4)
        self.assertTrue(all('represses' not in r for r in session.rows))

    def test_an_image_without_exposure_records_never_waits(self):
        # Images before fx-dosreg and the runner's scripted fakes print no key records:
        # nothing can prove a key unseen, and no settle waits for a record.
        session, qmp = self.explore([('none', True)] * 4, records=False)
        self.assertEqual(qmp.presses, 4)
        self.assertTrue(all('represses' not in r for r in session.rows))
        self.assertLess(session.rows[1]['elapsed'], cal.REPRESS_RECORD_WAIT)

    def test_re_presses_are_bounded(self):
        script = [('live', True)] + [('queued', False)] * (cal.REPRESS_MAX + 1) + [('live', True)]
        session, qmp = self.explore(script)
        first = session.rows[1]
        self.assertEqual(len(first['represses']), cal.REPRESS_MAX)
        self.assertEqual(first['result'], 'unmatched')    # the screen never left the baseline
        self.assertEqual(qmp.presses, cal.REPRESS_MAX + 4)

    def test_without_a_record_the_settle_proceeds_after_the_wait(self):
        session, qmp = self.explore([('none', True)] * 4)
        self.assertEqual(qmp.presses, 4)
        self.assertTrue(all('represses' not in r for r in session.rows))
        self.assertGreaterEqual(session.rows[0]['elapsed'], cal.REPRESS_RECORD_WAIT)

    def test_a_record_of_an_earlier_press_is_not_attributed_again(self):
        # Press 1 is lost; its record arrives only after press 2 of the next step was
        # sent would be the 6c526b60 order. Here the step waits for press 1's record,
        # so press 2's (live) record is the next one with a higher seq.
        session, qmp = self.explore([('live', True), ('queued', False), ('live', True), ('queued', True)], delay=4.0)
        self.assertEqual(len(session.rows[1]['represses']), 1)
        self.assertNotIn('represses', session.rows[2])
        self.assertEqual(qmp.presses, 5)

    def test_a_multi_key_step_is_never_pressed_again(self):
        session, qmp = self.explore([('queued', False)] * 8, actions=[{'keys': ['ret', 'ret'], 'pause': 0.8, 'hold': 0.2}])
        self.assertEqual(qmp.presses, 8)
        self.assertTrue(all('represses' not in r for r in session.rows))


if __name__ == '__main__':
    unittest.main()

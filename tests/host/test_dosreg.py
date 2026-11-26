"""fx-dosreg: DOS game stimuli against guest time, without a guest or media.

Three acc-t23 cases failed on image 5cfff0de (runs ba3e9d77, b76dcfb3 and
197f5275). The serial logs show no change in the DOS VM; the keys of three
host-timed recipes met the game at the wrong moment. The figures below are
read from those logs (docs/validation/fx-dosreg.md lists the lines). They
establish recipe margins, not a runtime pass: the lead explores and promotes.
The review state of each step file is pinned in test_dos_calibrate.py; the
tests here hold before and after a promotion.
"""
import copy
from pathlib import Path
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance
import dos_gameplay
import dos_games
import dos_keys
import dos_output

SCRATCH = ROOT / 'build/host/dosreg-unit'
SCRATCH.mkdir(parents=True, exist_ok=True)


def key(vm, generation, seq, code, why, us, fg=0, lost=0):
    return ('[dosvm] key vm=%u gen=%u seq=%u code=%03x mbits=0 rbits=0 why=%s us=%u fg=%u excluded=0 hold=0 lost=%u'
            % (vm, generation, seq, code, why, us, fg, lost))


class KeyDeliveryTests(unittest.TestCase):
    def test_the_records_of_the_failed_runs_are_weak_deliveries(self):
        # Hocus Pocus b76dcfb3, serial 2242-2437: Esc, Q and Enter held 68-70 ms,
        # the confirming Y read after its release, then Q for 4 ms.
        hocus = [key(1, 9485, 147, 0x001, 'live', 68530, 23557290),
                 key(1, 9485, 149, 0x010, 'live', 68595, 35910592),
                 key(1, 9485, 151, 0x01c, 'live', 70396, 31823200),
                 key(1, 9485, 153, 0x015, 'queued', 109),
                 key(1, 9485, 155, 0x010, 'live', 4384, 3708552),
                 key(1, 9485, 157, 0x01c, 'live', 59255, 2753548),
                 key(1, 9485, 159, 0x015, 'live', 72663, 47008808)]
        result = dos_keys.assess(hocus, 1, 9485)
        self.assertEqual((result['records'], result['guest_handler'], result['shortest_us']), (7, 7, 109))
        self.assertEqual([(r['line'], r['code'], r['why'], r['us']) for r in result['weak']],
                         [(4, '015', 'queued', 109), (5, '010', 'live', 4384)])
        # Duke Nukem II ba3e9d77, serial 1718: the first skip key, 16.6 ms.
        self.assertEqual(dos_keys.assess([key(1, 9457, 127, 0x02d, 'live', 16558, 16255396)], 1, 9457)['weak'][0]['us'], 16558)
        # The same lines carry the kernel's literal format.
        self.assertEqual(hocus[3], '[dosvm] key vm=1 gen=9485 seq=153 code=015 mbits=0 rbits=0 why=queued us=109 '
                                   'fg=0 excluded=0 hold=0 lost=0')

    def test_bios_translated_keys_other_vms_and_other_text_are_not_judged(self):
        lines = [key(1, 9485, 113, 0x034, 'bios', 580, lost=56),      # typed at the prompt: INT 16h buffers it
                 key(2, 9485, 5, 0x015, 'queued', 109),               # another VM
                 key(1, 9486, 5, 0x015, 'queued', 109),               # another generation
                 '[dosvm] key vm=1 gen=9485 seq=1 code=015 why=queued us=109',   # not the record
                 '[dosvm] kbd vm=1 gen=9485 events=1 queued=1 in60=0',
                 key(1, 9485, 200, 0x148, 'no-foreground', 90000),
                 key(1, 9485, 201, 0x01d, 'uncalibrated', 10),
                 key(1, 9485, 202, 0x01d, 'live', dos_keys.WEAK_US)]
        result = dos_keys.assess(lines, 1, 9485)
        self.assertEqual((result['records'], result['guest_handler']), (4, 3))
        self.assertEqual(result['exposure_records_lost'], 56)
        self.assertEqual([(r['code'], r['why']) for r in result['weak']], [('148', 'no-foreground')])
        self.assertEqual(dos_keys.assess([], 1, 9485),
                         {'records': 0, 'guest_handler': 0, 'shortest_us': None, 'weak': [], 'exposure_records_lost': 0})

    def test_a_weak_key_names_the_input_step_that_sent_it_and_the_list_is_bounded(self):
        rows = [{'i': i, 't': float(i), 'text': text} for i, text in enumerate(
            ['boot', key(1, 7, 1, 0x01c, 'live', 100), 'x', key(1, 7, 2, 0x015, 'queued', 109), key(1, 7, 3, 0x010, 'live', 4384)])]
        steps = [{'name': 'vm', 'status': 'pass', 'first_line': 0},                       # no stimuli: never named
                 {'name': 'enter-game', 'status': 'pass', 'first_line': 1, 'stimuli': []},
                 {'name': 'quit', 'status': 'pass', 'first_line': 3, 'stimuli': []},
                 {'name': 'returned', 'status': 'fail', 'first_line': 4},
                 {'name': 'cleanup', 'status': 'not_run', 'stimuli': []}]
        weak = dos_keys.assess(rows, 1, 7, steps)['weak']
        self.assertEqual([(r['line'], r['t'], r['step'], r['seq']) for r in weak],
                         [(2, 1.0, 'enter-game', 1), (4, 3.0, 'quit', 2), (5, 4.0, 'quit', 3)])
        many = dos_keys.assess([key(1, 7, n, 0x015, 'queued', 1) for n in range(dos_keys.MAX_WEAK + 9)], 1, 7)
        self.assertEqual((many['records'], len(many['weak'])), (dos_keys.MAX_WEAK + 9, dos_keys.MAX_WEAK))

    def test_the_acceptance_result_carries_the_summary_and_the_verdict_is_unchanged(self):
        title = dos_games.load()[0][0]
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            session = acceptance.Session(dos_games.acceptance_case(title), '12345678', tmp)
            texts = []
            for second in range(31):
                for path in ('pcm', 'opl', 'sink'):
                    n = second * 48000
                    texts.append('[dos-output] vm=2 gen=7 path=%s frames=%d energy=%d,%d nonzero=%d,%d rate=48000 starved=0 fifo=0 halts=0'
                                 % (path, n, n * 10000, n * 10000, n, n))
            for i, text in enumerate(texts):
                session.parser.clock = lambda: i // 3
                session.parser.feed((text + '\n').encode())
            session.parser.feed((key(2, 7, 9, 0x015, 'queued', 109) + '\n').encode())
            session.parser.feed(b'[dpmi] exit vm=2 client=1 mode=pm int=21 ax=4c00 code=00 exceptions=0 depth=0 age_ms=0\n')
            session.vars.update(game_vm='2', game_gen='7')
            session.launched = 103; session.output_clock_origin = 100
            for row in session.state:
                row.update(status='pass', first_line=0, last_line=len(session.parser.lines), finished=session.parser.lines[-1]['t'] - 3)
            tone = struct.pack('<hhhh', 100, -100, -100, 100) * (48000 * 20 // 2)
            session.audio_waveform = dos_output.waveform(tone, continuous=True)
            result = {'outcome': 'pass'}; session.finish(result)
            self.assertEqual(result['outcome'], 'pass')
            summary = result['acceptance']['dos_keys']
            self.assertEqual((summary['records'], [r['us'] for r in summary['weak']]), (1, [109]))
            self.assertNotIn('dos_keys', result['acceptance']['checks'])


# Duke Nukem II, run ba3e9d77 (image 5cfff0de), kernel milliseconds:
# full screen 75742 (serial 1260), intro movie first frame 84877 (1398, after
# the RANGEA.IMF lookup at 1378), first frame of the mode 0Dh screen that ends
# the movie 112166 (1692; the STORY.MNI lookup follows at 1710). The first
# skip key left the host 65.04 s after the full-screen record and was waiting
# in the 8042 at that mode switch (serial 1689, wait_ms=21).
DUKE_FULLSCREEN, DUKE_MOVIE, DUKE_STORY = 75742, 84877, 112166
DUKE_HOST_TO_KEY = 65.04
DUKE_MARGIN = 2.0   # kernel seconds inside the movie, each side
# Kernel seconds per host second of a busy qemu-t23 guest (-icount shift=1,
# sleep=on): 0.34 on image 02395c2c (fx-duke2ready), 0.44-0.58 on d23a3dd3 and
# 5cfff0de; an idle guest runs at 1.
RATES = (0.34, 0.44, 0.50, 0.56, 0.58, 0.65, 0.90)


def first_key_after_fullscreen(case):
    """Host seconds from the full-screen record to the first key of enter-game."""
    step = next(s for s in case['steps'] if s.get('name') == 'enter-game')
    seconds = step['settle']
    for action in step['actions']:
        if 'keys' in action:
            return seconds
        seconds += action['sleep']
    raise AssertionError('enter-game sends no key')


def inside_movie(host_seconds, rate):
    at = host_seconds * rate
    return ((DUKE_MOVIE - DUKE_FULLSCREEN) / 1000 + DUKE_MARGIN <= at
            <= (DUKE_STORY - DUKE_FULLSCREEN) / 1000 - DUKE_MARGIN)


class DukeIntroTests(unittest.TestCase):
    def test_the_measured_run_had_no_margin_left(self):
        rate = (DUKE_STORY - DUKE_FULLSCREEN) / 1000 / DUKE_HOST_TO_KEY
        self.assertAlmostEqual(rate, 0.560, places=3)
        self.assertIn(round(rate, 2), RATES)
        # The reviewed 60 s wait: the key and the end of the movie coincide.
        old = copy.deepcopy(dos_gameplay.load_steps('duke2'))
        old['enter'][0] = {'wait': 60}
        at = first_key_after_fullscreen(dos_gameplay.recipe(old))
        self.assertEqual(at, 65)
        self.assertAlmostEqual(at * rate, (DUKE_STORY - DUKE_FULLSCREEN) / 1000, delta=0.05)
        self.assertFalse(inside_movie(at, rate))
        # A slower guest kept it inside; three percent slower it is still
        # within two seconds of the movie's end.
        self.assertTrue(inside_movie(at, 0.50))
        self.assertFalse(inside_movie(at, rate * 0.97))
        self.assertLess(at * rate * 0.97, (DUKE_STORY - DUKE_FULLSCREEN) / 1000)

    def test_the_candidate_key_lands_inside_the_movie_at_every_measured_rate(self):
        plan = dos_gameplay.load_steps('duke2')
        at = first_key_after_fullscreen(dos_gameplay.recipe(plan))
        self.assertEqual(at, 35)
        for rate in RATES:
            with self.subTest(rate=rate):
                self.assertTrue(inside_movie(at, rate))
        # The keys themselves and their spacing are the reviewed ones.
        self.assertEqual(plan['enter'][1:], ['x', {'wait': 8}, 'x', {'wait': 8}, 'x', {'wait': 8}, 's',
                                             {'wait': 5}, 'ret', {'wait': 5}, 'ret', {'wait': 50}])


# Hocus Pocus, run b76dcfb3: the longest time the game left a raised interrupt
# unserved was 206 kernel ms ([vm-audio] cadence ack_max_ms, serial 3795;
# 151 ms on image d23a3dd3). Its sound driver writes the OPL from the timer interrupt through
# a delay loop the status-poll accelerator does not retire (1.8 million
# trapped reads of 220h and of 222h in the run), so IRQ 1 waits behind it.
HOCUS_STALL = 0.206
HOCUS_RATES = (0.44, 0.47, 0.55, 0.58)


def guest_press(hold, rate):
    """Kernel seconds a key stays down for a host hold."""
    return hold * rate


class HocusHoldTests(unittest.TestCase):
    def test_a_standard_hold_can_end_before_the_game_reads_the_make(self):
        for rate in HOCUS_RATES:
            with self.subTest(rate=rate):
                self.assertLess(guest_press(dos_games.GAME_HOLD, rate), HOCUS_STALL)

    def test_the_candidate_quit_keys_outlast_the_longest_measured_stall(self):
        plan = dos_gameplay.load_steps('hocus')
        held = [item for item in plan['quit'] if isinstance(item, dict) and 'key' in item]
        self.assertEqual([item['key'] for item in held], ['esc', 'q', 'ret', 'y', 'q', 'ret', 'y'])
        self.assertFalse([item for item in plan['quit'] if isinstance(item, str)])
        for item in held:
            for rate in HOCUS_RATES:
                with self.subTest(key=item['key'], rate=rate):
                    # After the worst stall the make is still down for at least
                    # what an undisturbed standard hold gives the game.
                    self.assertGreaterEqual(guest_press(item['hold'], rate) - HOCUS_STALL,
                                            guest_press(dos_games.GAME_HOLD, rate))
            # A deliberate press, below the 500 ms typematic delay in guest time.
            self.assertLess(guest_press(item['hold'], max(HOCUS_RATES)), 0.5)
        # Waits between the keys and the reviewed entry barrier are untouched.
        self.assertEqual([item for item in plan['quit'] if isinstance(item, dict) and 'wait' in item],
                         [{'wait': 4}, {'wait': 2}, {'wait': 4}, {'wait': 10}, {'wait': 3}, {'wait': 4}, {'wait': 6}])
        actions = dos_games.input_actions(plan['quit'])
        self.assertEqual([a['hold'] for a in actions if 'keys' in a], [0.7] * 7)


class BlakeStoneQuitTests(unittest.TestCase):
    def test_the_candidate_does_not_cross_the_menu_fade(self):
        # Run 197f5275: the first Esc opened the control panel (SAVEGAM?.BS1
        # lookup, serial 2620) and the second arrived 5.02 host seconds later,
        # about 2.5 kernel seconds, while the panel was still fading in; Y was
        # ignored and the two Enters chose NEW MISSION and a mission (final
        # frame: "Start a NEW game? (Y/N)"). The fx-accdos53L candidate asks
        # the quit confirmation from gameplay with F10: no menu, no fade.
        plan = dos_gameplay.load_steps('blakestone')
        self.assertEqual(plan['quit'][:3], ['f10', {'wait': 4}, 'y'])
        self.assertNotIn('esc', [k for k in plan['quit'] if isinstance(k, str)])


if __name__ == '__main__':
    unittest.main()

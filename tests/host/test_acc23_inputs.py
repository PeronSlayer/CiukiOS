"""Host regressions for the DOS acceptance stimuli, without a guest or media.

The application models follow Duke2Reconstructed ReadOptionsFile/ReadInput and
Cosmore TitleLoop/WaitSpinner/ProcessGameInput, cited in fx-acc23 validation.
Blake Stone's PollKeyboardButtons/PollControls sample the attack key state.
They establish recipe defects, not a runtime pass or measured frame bound.
"""
import copy
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance
import dos_gameplay
import dos_games


def actions(title, phase):
    case = dos_games.acceptance_case(title)
    return next(s['actions'] for s in case['steps'] if s.get('name') == phase)


def keys(rows):
    return [(key, row['hold']) for row in rows for key in row.get('keys', [])]


def cosmo_quit(presses, title_sees_enter, sample_phase):
    """Sampled gameplay, confirmation, Hall of Fame and both title timings.

    CheckHighScoreAndShow always intervenes after leaving gameplay. Enter
    dismisses that table; TitleLoop may also observe Enter still down and
    consume its release before opening the menu. Q works at title or menu.
    The 1/4 guest-speed ratio is a stress parameter, not a runtime bound.
    """
    state = 'game'
    origin = None
    for key, hold in presses:
        if state in ('game', 'title', 'menu') and key in ('q', 'esc'):
            if state == 'game' and hold / 4 < sample_phase:
                continue  # live make and break both fall between samples
            origin, state = state, 'confirm'
        elif state == 'confirm':
            if key == 'y':
                state = 'scores' if origin == 'game' else 'dos'
            else:
                state = origin
        elif state == 'scores':
            state = 'menu' if title_sees_enter else 'title'
        elif state == 'title':
            state = 'menu'
        elif state == 'menu' and key in ('ret', 'b', 'spc'):
            state = 'game'
    return state


def blake_play_inputs(rows, interval_ms, phase_ms):
    """Sample attack and forward movement, with AutoCharge release/recharge.

    PollControls copies buttonheld before polling Keyboard[]. T_Player fires
    on a new sampled edge, not every IRQ1 make. The 1/4 guest speed and
    60..200 ms polling intervals are stress parameters, not measured bounds.
    """
    spans, now = [], 0
    for row in acceptance.Session._expand(None, rows):
        if 'sleep' in row:
            now += row['sleep'] * 250
        else:
            if 'chord' in row:
                spans.append((now, now + row['hold'] * 250, row['chord']))
            now += max(row.get('hold', 0), row.get('pause', 0)) * 250
    held, ready, shots, forward_ms = False, 0, 0, 0
    for at in range(phase_ms, int(now) + 1001, interval_ms):
        down = any(start <= at < end and 'ctrl' in chord for start, end, chord in spans)
        if any(start <= at < end and 'up' in chord for start, end, chord in spans):
            forward_ms += interval_ms
        if down and not held and at >= ready:
            shots += 1
            # Initial attack frames: 12 ticks; recharge: 50 ticks, at 70 Hz.
            ready = at + 62000 / 70
        held = down
    return shots, forward_ms / 1000


class InputsTests(unittest.TestCase):
    def test_explicit_hold_survives_expansion_and_does_not_spill_into_typing(self):
        inputs = ['up', {'key': 'alt', 'hold': .5}, 'ctrl', 'ret',
                  {'wait': 3}, {'key': 'q', 'hold': 1}]
        dos_games.validate_inputs(inputs)
        rows = dos_games.input_actions(inputs)
        self.assertEqual(keys(rows), [('up', .2), ('alt', .5), ('ctrl', .2), ('ret', .2), ('q', 1)])
        self.assertIn({'sleep': 3}, rows)
        for row in rows:
            acceptance.validate_action(row, 'acc23')
        expanded = acceptance.Session._expand(None, rows)
        self.assertEqual([(r['chord'], r['hold']) for r in expanded if 'chord' in r],
                         [(['up'], .2), (['alt'], .5), (['ctrl'], .2), (['ret'], .2), (['q'], 1)])

    def test_hold_records_are_bounded_and_count_toward_key_limit(self):
        for hold in (.01, .2, 1, 2):
            dos_games.validate_inputs([{'key': 'q', 'hold': hold}])
        bad = [{'key': 'q', 'hold': h} for h in (0, -.1, .009, 2.01, True, '1', float('nan'), float('inf'))]
        bad += [{'key': 'q'}, {'key': 'invalid', 'hold': 1}, {'key': ['q'], 'hold': 1},
                {'key': 'q', 'hold': 1, 'wait': 3}, {'wait': True}, {'wait': 121}]
        for item in bad:
            with self.subTest(item=item), self.assertRaises(ValueError):
                dos_games.validate_inputs(['ret', item])
        with self.assertRaises(ValueError):
            dos_games.validate_inputs([{'key': 'q', 'hold': 1}] * 65)
        with self.assertRaises(ValueError):
            dos_games.validate_inputs([{'wait': 1}])

    def test_duke_triggers_digital_fire_inside_scored_play(self):
        title = next(t for t in dos_games.load()[0] if t['id'] == 'duke2')
        # The installed options bind jump=1Dh, fire=38h. Jump has no SB_14
        # sample in this edition. A Ctrl press cannot stand in for digital fire.
        play = keys(actions(title, 'play'))
        self.assertIn(('ctrl', .2), play)
        shots = [hold for key, hold in play if key == 'alt']
        self.assertGreaterEqual(len(shots), 4)
        self.assertTrue(all(hold >= .5 for hold in shots))
        for role in ('single', 'host', 'join'):
            case = dos_games.acceptance_case(title, role)
            self.assertEqual(case['dos_game']['title'], 'duke2')
            self.assertIn('digital', [s.get('name') for s in case['steps']])
            self.assertIn('returned', [s.get('name') for s in case['steps']])

    def test_cosmo_samples_quit_and_dismisses_scores_before_title_quit(self):
        title = next(t for t in dos_games.load()[0] if t['id'] == 'cosmo')
        presses = keys(actions(title, 'quit'))
        old = [(k, .2) for k in ('q', 'y', 'ret', 'q', 'y')]
        # Supplied live Q exposures are 53.6--58.0 ms, below 13/140 s.
        # Model a slower guest at 1/4 host speed and all 1 ms sample phases.
        # This is a stress model; real exposure still needs lead replay.
        self.assertEqual([k for k, _ in presses], ['q', 'y', 'ret', 'q', 'y'])
        for title_sees_enter in (False, True):
            self.assertEqual(cosmo_quit(old, title_sees_enter, .093), 'game')
            self.assertEqual(cosmo_quit(old, title_sees_enter, .001), 'dos')
            for phase_ms in range(1, 94):
                self.assertEqual(cosmo_quit(presses, title_sees_enter, phase_ms / 1000), 'dos')

    def test_blake_samples_repeated_fire_during_scored_play(self):
        title = next(t for t in dos_games.load()[0] if t['id'] == 'blakestone')
        play = actions(title, 'play')
        old = dos_games.input_actions(['up', 'ctrl'])
        # The supplied scored Ctrl exposure is 46,129 us. A 200 ms host
        # press at 1/4 speed can fit entirely between application samples.
        self.assertEqual(blake_play_inputs(old, 100, 20)[0], 0)
        # Lead decision (84bb7396c, promoted on image e7c7f2c2; confirmed for fx-integfix11 on 2026-11-29): play
        # fires in place, because the forward walk ran into a guard that killed the agent while F10 was pressed;
        # the PCM certification is the acceptance case's digital step below, kept. Every polling interval and
        # phase samples the first Ctrl hold (250 ms at 1/4 speed) as a new edge; the second falls in the 62-tick
        # recharge, so it is not counted. The left-button fire (mouse row) adds one more attack.
        self.assertTrue(any(isinstance(r.get('mouse'), dict) and r['mouse'].get('button') == 'left' for r in play))
        for interval in (60, 100, 160, 200):
            for phase in range(interval):
                with self.subTest(interval=interval, phase=phase):
                    shots, forward_seconds = blake_play_inputs(play, interval, phase)
                    self.assertGreaterEqual(shots, 1)
                    self.assertLess(forward_seconds, 0.25)   # in place: one 50 ms Up tap at most
        self.assertEqual(title['audio'], 'both')
        self.assertEqual(title['music'], 'opl')
        case = dos_games.acceptance_case(title)
        for name in ('digital', 'opl', 'returned', 'cleanup'):
            self.assertIn(name, [s.get('name') for s in case['steps']])
        # Exploration exercises the same play inputs before its trailing
        # observation sleep; the menu/entry shot is never scored as play.
        explored = dos_gameplay.recipe(dos_gameplay.load_steps('blakestone'))
        self.assertEqual(next(s['actions'] for s in explored['steps'] if s.get('name') == 'play'), play)

    def test_changed_recipes_require_fresh_lead_review(self):
        # fx-acc23 left these three recipes unverified and uncalibrated; the lead reviewed and promoted them
        # (f8586efb5, rebound on 753d8c8c in f6f92553b). A review covers exactly the steps it ran: a verified
        # step file carries the reviewed identity and the catalogue's phases (promotion copies them), and a
        # step file changed after its review (Blake Stone, fx-accdos53L 3c1646bcf) is unverified with a stale
        # identity until the lead explores it again. Duke Nukem II's catalogue quit appends two attract-loop
        # retries after the reviewed draft (e72202c45); test_dos_calibrate pins the same delta.
        # fx-dosreg: Duke Nukem II's step file is a candidate again. Only the wait before the first
        # intro skip differs from the catalogue (60 s there, the instant the intro movie ended on
        # image 5cfff0de); every key, the play phase and the reviewed quit are the catalogue's.
        # Lead promotion 84bb7396c (image e7c7f2c2): Duke Nukem II's reviewed candidate became the catalogue
        # entry (30 s first wait) and the appended attract-loop retries are gone: every phase is the plan's.
        duke_retries = []
        titles = {t['id']: t for t in dos_games.load()[0]}
        for ident in ('duke2', 'cosmo', 'blakestone'):
            title = titles[ident]
            plan = dos_gameplay.load_steps(ident)
            calibration = title['calibration']
            self.assertIsNotNone(calibration)
            self.assertEqual(calibration['reviewer'], 'Lead')
            reviewed = calibration['steps_identity'] == dos_gameplay.steps_identity(plan)
            self.assertEqual(plan['verified'], reviewed, ident)
            for phase in ('enter', 'play', 'quit') if plan['verified'] or ident == 'duke2' else ('enter', 'play'):
                extra = duke_retries if (ident, phase) == ('duke2', 'quit') else []
                expected = plan[phase] + extra
                if (ident, phase) == ('duke2', 'enter') and not plan['verified']:
                    self.assertEqual(plan['enter'][0], {'wait': 30})
                    self.assertEqual(title['enter'][0], {'wait': 60})
                    expected = title['enter'][:1] + plan['enter'][1:]
                self.assertEqual(expected, title[phase])
            modified = copy.deepcopy(plan)
            modified['quit'][0] = {'key': 'q', 'hold': .75}
            self.assertNotEqual(dos_gameplay.steps_identity(plan), dos_gameplay.steps_identity(modified))
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        for ident in ('duke2', 'cosmo', 'blakestone'):
            self.assertEqual(next(c for c in suite['cases'] if c['id'] == 'acc-dos-' + ident),
                             dos_games.acceptance_case(titles[ident]))


if __name__ == '__main__':
    unittest.main()

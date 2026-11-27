"""fx-endsession round 2: the acceptance runner and the installer cases.

Lead decisions of 2026-11-26 (docs/directives/fx-endsession.md, Round 2):
1. an installer case closes the programs the installer left open before Shut
   Down, as a user does (runner step `close_programs`), and the shutdown
   check that follows is not loosened;
2. the wizard sends its keys only to the installer's own windows, by process
   identity (wizard `programs`), never to the Welcome window or another
   program.

The serial lines are those of the run that failed (acc-installer-inno5 on
image e7c7f2c2, docs/validation/fx-endsession.md): the installer's stub (pid
12), its setup process (pid 13), the Welcome window of the logon (pid 10) and
the Inno Setup compiler the last page started (pid 15) with its main window
and its modal Welcome dialog.
"""
import copy
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import acceptance  # noqa: E402
import installer_cases  # noqa: E402
import resources as res  # noqa: E402
from test_acceptance import Base, D, case, drive  # noqa: E402

START = '[win32] start pid=%d exe=%s pe=2a425e19:000b4000 shims= tick_ms=1'
EXIT = '[win32] exit pid=%d code=00000000 reason=normal peak_commit=1 peak_handles=2 threads=1'
FOCUS = D + ' focus pid=%d window=%d titled=1 internal=0 app=%s'
WINDOW = D + ' window pid=%d window=%d owner=%d modal=%d state=%s title=%s'
WELCOME = FOCUS % (10, 1, 'welcome')
DESKTOP = D + ' focus pid=0 window=0 titled=0 internal=-1 app=desktop'
STUB = r'D:\isetup-5.2.3.exe'
SETUP = r'C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp\is-4KPLH.tmp\isetup-5.2.3.tmp'
COMPIL = r'C:\Program_Files\Inno_Setup_5\Compil32.exe'
# What Shut Down must still show, unchanged by this round (scripts/test/installer_cases.py shutdown_steps).
SD_POWER = {'name': 'sd-power', 'check': 'shutdown', 'timeout': 240,
            'wait': [r'^\[power\] power off requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$',
                     r'^\[storage\] completion drive=C kind=durable result=0 ',
                     r'^\[power\] stage=(?:(?:acpi|apm)-off state=quiescent$|acpi-s5-off )'],
            'fail': [r'^\[power\] no qualified soft-off provider', r'^\[power\] native quiesce failed']}
SD_OFF = {'name': 'sd-off', 'check': 'shutdown', 'wait_event': 'SHUTDOWN', 'timeout': 120}


def generated(case_id='acc-installer-inno5'):
    return next(c for c in installer_cases.build()['cases'] if c['id'] == case_id)


def step_of(c, name):
    return copy.deepcopy(next(s for s in c['steps'] if s.get('name') == name))


class WizardIdentityTests(Base):
    """Decision 2: Enter goes to the installer's own processes only."""

    def wizard_case(self, wizard=None):
        c = generated()
        exit_step = step_of(c, 'installer-exit')
        if wizard is not None:
            exit_step['wizard'] = wizard
        for key in ('required', 'known_failure'):
            exit_step.pop(key, None)
        return case(steps=[{'name': 'before', 'wait': '^BEGIN$'}, step_of(c, 'installer-start'), exit_step], timeout=600)

    def test_generated_wizard_names_the_installer_family(self):
        cases = installer_cases.build()['cases']
        wizards = [(c['id'], s['name'], s['wizard']) for c in cases for s in c.get('steps', []) if 'wizard' in s]
        self.assertGreater(len(wizards), 30)
        for case_id, name, wizard in wizards:
            with self.subTest(case=case_id, step=name):
                self.assertEqual(wizard['programs'], 'installer-start')
                names = [s.get('name') for s in next(c for c in cases if c['id'] == case_id)['steps']]
                self.assertLess(names.index('installer-start'), names.index(name))

    def test_enter_never_reaches_welcome_or_a_program_started_before_the_installer(self):
        s, qmp = self.session(self.wizard_case(), on_key={
            'ret#1': [START % (13, SETUP), FOCUS % (13, 5, 'Setup')],            # the stub starts the real setup
            'ret#2': [WINDOW % (13, 5, 0, 0, 'closed', 'Setup'), WELCOME],       # last page: the window closes, Welcome has the focus
        })
        lines = [(0.0, START % (9, r'C:\WINDOWS\CDPLAYER.EXE')),                 # a program the user started earlier
                 (0.0, WELCOME), (0.5, 'BEGIN'),
                 (1.0, START % (12, STUB)), (1.5, FOCUS % (12, 4, 'InnoSetupLdrWindow')),
                 (60.0, FOCUS % (9, 3, 'CD_Player')),                            # the earlier program comes to the front
                 (120.0, WELCOME),
                 (180.0, EXIT % 13), (180.0, EXIT % 12)]
        drive(s, qmp, until=200, lines=lines)
        self.assertTrue(s.done, s.state)
        # One Enter on the stub, one on the setup process it started; none in
        # the 50 s Welcome held the focus, none in the 60 s CD Player did.
        self.assertEqual(qmp.pressed(), ['ret', 'ret'])
        log = s.state[2]['wizard']
        self.assertEqual([(e['pid'], e['exe']) for e in log], [(12, STUB), (13, SETUP)])
        waits = s.state[2]['wizard_wait']
        self.assertGreater(waits['blocked'].get('focus on another program', 0), 60)
        self.assertNotIn('focus not matched', waits['blocked'])

    def test_before_this_round_the_same_wizard_pressed_enter_on_welcome(self):
        # The wizard as generated until round 1 (no `programs`): the defect.
        old = {k: v for k, v in step_of(generated(), 'installer-exit')['wizard'].items() if k != 'programs'}
        s, qmp = self.session(self.wizard_case(old), on_key={'ret#1': [WELCOME], 'ret#3': [EXIT % 12]})
        drive(s, qmp, until=120, lines=[(0.5, 'BEGIN'), (1.0, START % (12, STUB)), (1.5, FOCUS % (12, 4, 'Setup'))])
        self.assertTrue(s.done, s.state)
        focuses = [e['focus'] for e in s.state[2]['wizard']]
        self.assertEqual(sum('app=welcome' in f for f in focuses), 2)            # Enter on Welcome, twice
        # The same lines with the generated wizard: one Enter, on the installer.
        s, qmp = self.session(self.wizard_case(), on_key={'ret#1': [WELCOME]})
        drive(s, qmp, until=120, lines=[(0.5, 'BEGIN'), (1.0, START % (12, STUB)), (1.5, FOCUS % (12, 4, 'Setup')),
                                        (110.0, EXIT % 12)])
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), ['ret'])

    def test_a_process_that_ended_is_no_target_and_a_new_boot_forgets_the_old_ones(self):
        programs = acceptance.Programs()
        s, _ = self.session(case(steps=[{'name': 'a', 'wait': '^never$', 'timeout': 50}]))
        for line in ('L:CPU signature=1', START % (12, STUB), WINDOW % (12, 4, 0, 0, 'shown', 'Setup'), FOCUS % (12, 4, 'Setup'),
                     '[win32] start pid=12 prio=realtime\u2192high'):
            s.parser.feed(line.encode('utf-8', 'backslashreplace') + b'\n')
        programs.scan(s.parser.lines)
        self.assertEqual(set(programs.live), {'12'})
        self.assertEqual(programs.live['12']['exe'], STUB)
        self.assertEqual(acceptance.Programs.open_windows(programs.live['12']), ['Setup'])
        self.assertEqual(programs.focus['pid'], '12')
        self.assertEqual(programs.since(programs.live['12']['line'] + 1), {})
        for line in (WINDOW % (12, 4, 0, 0, 'hidden', 'Setup'), START % (13, SETUP), EXIT % 12):
            s.parser.feed(line.encode() + b'\n')
        programs.scan(s.parser.lines)
        self.assertEqual(set(programs.live), {'13'})
        s.parser.feed(b'L:CPU signature=1\n')
        programs.scan(s.parser.lines)
        self.assertEqual(programs.live, {})
        self.assertIsNone(programs.focus)

    def test_validation(self):
        base = {'focus': r'^\[user \d+\] \[desktop\] focus ', 'keys': ['ret']}
        def steps(wizard, first='start'):
            return [{'name': first, 'wait': '^S$'}, {'name': 'install', 'wait': '^E$', 'wizard': wizard}]
        acceptance.validate_case(case(steps=steps({**base, 'programs': 'start'})))
        for wizard in ({**base, 'programs': 'later'}, {**base, 'programs': 'install'}, {**base, 'programs': 7},
                       {'keys': ['ret'], 'programs': 'start'}):
            with self.subTest(wizard=wizard), self.assertRaises(res.Refusal):
                acceptance.validate_case(case(steps=steps(wizard)))


class CloseProgramsTests(Base):
    """Decision 1: what the installer left open is closed before Shut Down."""

    def close_case(self, extra=None, **spec):
        c = generated()
        closing = step_of(c, 'installer-leftovers')
        closing['close_programs'].update(spec)
        closing.update(extra or {})
        return case(steps=[{'name': 'before', 'wait': '^BEGIN$'}, step_of(c, 'installer-start'),
                           {'name': 'installer-exit', 'wait': r'^\[win32\] exit pid=<<inst>> ', 'timeout': 600},
                           closing, {'name': 'after', 'wait': '^AFTER$', 'timeout': 600}], timeout=900)

    @staticmethod
    def closing(session):
        return next(row for row in session.state if row['name'] == 'installer-leftovers')

    def started(self):
        """Up to the moment the installer has exited (inno5 serial lines 2594-2927)."""
        return [(0.0, WELCOME), (0.5, 'BEGIN'), (1.0, START % (12, STUB)), (2.0, START % (13, SETUP)),
                (3.0, WINDOW % (13, 9, 7, 0, 'shown', 'Setup_-_Inno_Setup')), (3.0, FOCUS % (13, 9, 'Setup_-_Inno_Setup')),
                (10.0, START % (15, COMPIL)),
                (11.0, WINDOW % (13, 9, 7, 0, 'closed', 'Setup_-_Inno_Setup')), (11.0, WELCOME),
                (12.0, EXIT % 13), (13.0, EXIT % 12)]

    def test_generated_step_and_unchanged_shutdown_check(self):
        cases = installer_cases.build()['cases']
        self.assertEqual(json.loads((ROOT / 'tests/suites/acc-installers.json').read_text())['cases'], cases)
        for c in cases:
            with self.subTest(case=c['id']):
                names = [s.get('name') for s in c['steps']]
                at = names.index('sd-shutdown')
                self.assertEqual(names[at - 1], 'installer-leftovers')
                closing = c['steps'][at - 1]
                self.assertEqual(closing['close_programs']['since'], 'installer-start')
                self.assertEqual(closing['close_programs']['keys'], ['alt+f4'])
                self.assertEqual(closing['check'], 'shutdown')
                self.assertIs(closing['required'], False)
                # Never by loosening the shutdown check: required, same records.
                self.assertEqual(c['steps'][at + 1], SD_POWER)
                self.assertEqual(c['steps'][at + 2], SD_OFF)
                self.assertNotIn('required', c['steps'][at])
                self.assertIn('shutdown', c['items']['9'])
                acceptance.validate_case(c)

    def test_other_suites_close_before_their_shutdown(self):
        expected = {'acc-t23': {'acc-installshield5': ('is5-leftovers', 'is5-shutdown', 'is5-power'),
                                'acc-uninstall-win32': ('sd-leftovers', 'sd-shutdown', 'sd-power')},
                    'acc-starcraft': {'acc-starcraft-install': ('sc-leftovers', 'sc-shutdown', 'sc-power')},
                    'acc-hl': {c: ('w-leftovers', 'w-shutdown', 'w-power') for c in ('acc-hl-install', 'acc-hl-gl', 'acc-hl-play')},
                    'acc-worms': {c: ('w-leftovers', 'w-shutdown', 'w-power')
                                  for c in ('acc-worms-cd-install', 'acc-worms-cd-install-menu')}}
        for suite, cases in expected.items():
            raw = json.loads((ROOT / 'tests/suites' / (suite + '.json')).read_text())
            for case_id, (closing, shutdown, power) in cases.items():
                with self.subTest(suite=suite, case=case_id):
                    c = next(x for x in raw['cases'] if x['id'] == case_id)
                    acceptance.validate_case(c)
                    steps = acceptance.expand_steps(c['steps'])
                    names = [s['name'] for s in steps]
                    at = names.index(shutdown)
                    self.assertEqual(names[at - 1], closing)
                    self.assertEqual(steps[at - 1]['close_programs']['keys'], ['alt+f4'])
                    self.assertIs(steps[at - 1]['required'], False)
                    self.assertEqual(steps[at].get('arm'), 'shutdown')
                    self.assertEqual(steps[at + 1]['name'], power)
                    self.assertEqual(steps[at + 1]['wait'], SD_POWER['wait'])
                    self.assertEqual(steps[at + 1]['fail'], SD_POWER['fail'])
                    self.assertNotIn('required', steps[at + 1])
        star = next(c for c in json.loads((ROOT / 'tests/suites/acc-starcraft.json').read_text())['cases']
                    if c['id'] == 'acc-starcraft-install')
        self.assertEqual(next(s for s in star['steps'] if s.get('name') == 'install-exit')['wizard']['programs'], 'setup-start')

    def test_nothing_left_open_passes_without_a_key(self):
        s, qmp = self.session(self.close_case())
        lines = [(0.0, WELCOME), (0.5, 'BEGIN'), (1.0, START % (12, STUB)), (5.0, EXIT % 12), (40.0, 'AFTER')]
        end = drive(s, qmp, until=60, lines=lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), [])
        self.assertEqual(self.closing(s)['close_programs'], {'closed': [], 'left_running': [], 'actions': []})
        # `quiet`: three seconds without a new process after the installer's exit.
        self.assertGreaterEqual(self.closing(s)['finished'], 8.0)
        self.assertLess(self.closing(s)['finished'], 9.5)
        self.assertGreaterEqual(end, 40)

    def test_inno5_compiler_is_brought_forward_and_closed(self):
        """The failing run: Compil32 opened behind Welcome with its modal
        Welcome dialog. The user brings it forward and closes the dialog,
        then the program; only then does the case go on to Shut Down."""
        main = WINDOW % (15, 20, 16, 0, '%s', 'Untitled_-_Inno_Setup_Compiler_5.2.3')
        dialog = WINDOW % (15, 21, 16, 0, '%s', 'Welcome')
        s, qmp = self.session(self.close_case(), on_key={
            'tab#1': [FOCUS % (15, 21, 'Welcome')],                                        # Alt+Tab: the compiler comes forward
            'f4#1': [dialog % 'closed', FOCUS % (15, 20, 'Untitled_-_Inno_Setup_Compiler_5.2.3')],
            'f4#2': [main % 'closed', WINDOW % (15, 16, 0, 0, 'closed', 'Untitled_-_Inno_Setup_Compiler_5.2.3'), WELCOME, EXIT % 15]})
        lines = self.started() + [
            (20.0, WINDOW % (15, 16, 0, 0, 'hidden', 'Inno_Setup_Compiler')),              # 7 s to its first window, as measured
            (20.5, WINDOW % (15, 16, 0, 0, 'shown', 'Untitled_-_Inno_Setup_Compiler_5.2.3')), (20.5, main % 'shown'),
            (21.0, dialog % 'shown'),
            (21.0, '[console] [desktop] foreground refused pid=15 window=21 why=activate foreground=10 input=10 lock=0'),
            (200.0, 'AFTER')]
        drive(s, qmp, until=220, lines=lines)
        self.assertTrue(s.done, s.state)
        # Alt+Tab once, Alt+F4 on the dialog, Alt+F4 on the main window. No
        # Enter, no Esc, nothing while Welcome alone was on the screen.
        self.assertEqual(qmp.pressed(), ['alt', 'tab', 'alt', 'f4', 'alt', 'f4'])
        record = self.closing(s)['close_programs']
        self.assertEqual(record['closed'], [{'pid': 15, 'exe': COMPIL, 'presses': 2}])
        self.assertEqual(record['left_running'], [])
        self.assertEqual([a['kind'] for a in record['actions']], ['front', 'close', 'close'])
        self.assertEqual([a.get('pid') for a in record['actions']], [None, 15, 15])
        self.assertIn('app=welcome', record['actions'][0]['focus'])
        self.assertTrue(all(a['idle'] >= 3 for a in record['actions']))
        self.assertEqual(self.closing(s)['status'], 'pass')
        # The program had started but shown nothing when the step began: it
        # was waited for (grace), not taken for "nothing left".
        self.assertGreater(record['actions'][0]['t'], 21.0)

    def test_alt_tab_reaches_a_window_further_down_the_list(self):
        s, qmp = self.session(self.close_case(), on_key={
            'tab#1': [FOCUS % (8, 2, 'files')],                                  # first attempt: one Tab, a Files window
            'tab#3': [FOCUS % (15, 20, 'Compiler')],                             # second attempt: two Tabs, the program
            'f4#1': [WINDOW % (15, 20, 0, 0, 'closed', 'Compiler'), EXIT % 15]})
        lines = self.started() + [(14.0, WINDOW % (15, 20, 0, 0, 'shown', 'Compiler')), (100.0, 'AFTER')]
        drive(s, qmp, until=120, lines=lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), ['alt', 'tab', 'alt', 'tab', 'tab', 'alt', 'f4'])
        self.assertEqual([a['keys'] for a in self.closing(s)['close_programs']['actions']],
                         [['alt+tab x1'], ['alt+tab x2'], ['alt+f4']])
        # Each Alt is held across its Tabs: down, Tabs, up.
        alt = [(e['data']['key']['data'], e['data']['down']) for batch in qmp.inputs for e in batch][:4]
        self.assertEqual(alt, [('alt', True), ('tab', True), ('tab', False), ('alt', False)])

    def test_a_program_in_front_is_closed_without_alt_tab_and_a_minimized_one_counts(self):
        s, qmp = self.session(self.close_case(), on_key={'f4#1': [EXIT % 15], 'tab#1': [FOCUS % (16, 30, 'Readme')],
                                                         'f4#2': [EXIT % 16]})
        lines = self.started() + [(14.0, WINDOW % (15, 20, 0, 0, 'shown', 'Compiler')), (14.0, FOCUS % (15, 20, 'Compiler')),
                                  (14.0, START % (16, r'C:\WINDOWS\WRITE.EXE')),
                                  (15.0, WINDOW % (16, 30, 0, 0, 'minimized', 'Readme')), (100.0, 'AFTER')]
        drive(s, qmp, until=120, lines=lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), ['alt', 'f4', 'alt', 'tab', 'alt', 'f4'])
        self.assertEqual(sorted(p['pid'] for p in self.closing(s)['close_programs']['closed']), [15, 16])

    def test_a_background_process_without_a_window_is_left_to_the_end_of_session(self):
        s, qmp = self.session(self.close_case())
        lines = self.started() + [(14.0, WINDOW % (15, 16, 0, 0, 'hidden', 'TApplication')), (100.0, 'AFTER')]
        drive(s, qmp, until=120, lines=lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), [])
        record = self.closing(s)['close_programs']
        self.assertEqual(record['left_running'], [{'pid': 15, 'exe': COMPIL}])
        self.assertEqual(record['closed'], [])
        # `grace`: twenty seconds after its last record (the hidden window at 14 s).
        self.assertGreaterEqual(self.closing(s)['finished'], 34.0)
        self.assertLess(self.closing(s)['finished'], 36.0)

    def test_a_program_started_before_the_installer_is_not_touched(self):
        s, qmp = self.session(self.close_case())
        lines = [(0.0, START % (9, r'C:\WINDOWS\CDPLAYER.EXE')), (0.0, WINDOW % (9, 3, 0, 0, 'shown', 'CD_Player')),
                 (0.0, FOCUS % (9, 3, 'CD_Player')), (0.5, 'BEGIN'), (1.0, START % (12, STUB)), (5.0, EXIT % 12), (40.0, 'AFTER')]
        drive(s, qmp, until=60, lines=lines)
        self.assertTrue(s.done, s.state)
        self.assertEqual(qmp.pressed(), [])
        self.assertEqual(self.closing(s)['close_programs'], {'closed': [], 'left_running': [], 'actions': []})

    def test_a_program_that_does_not_close_is_named_and_the_case_goes_on_to_shut_down(self):
        s, qmp = self.session(self.close_case(max=3))
        lines = self.started() + [(14.0, WINDOW % (15, 20, 0, 0, 'shown', 'Compiler')), (14.0, FOCUS % (15, 20, 'Compiler')),
                                  (100.0, 'AFTER')]
        drive(s, qmp, until=120, lines=lines)
        self.assertTrue(s.done, s.state)                                      # not required: the shutdown steps judge
        self.assertEqual(qmp.pressed(), ['alt', 'f4'] * 3)
        self.assertEqual(self.closing(s)['status'], 'fail')
        reason = self.closing(s)['reason']
        self.assertIn(COMPIL + ' (pid 15, windows Compiler) is still open after 3 presses of alt+f4', reason)
        self.assertIn('the window in front is ' + FOCUS % (15, 20, 'Compiler'), reason)
        self.assertEqual(s.state[-1]['status'], 'pass')
        # Required, it stops the case there.
        s, qmp = self.session(self.close_case(extra={'required': True}, max=3))
        drive(s, qmp, until=120, lines=lines)
        self.assertIn('is still open after 3 presses', s.failed)

    def test_a_window_that_cannot_be_brought_forward_and_the_timeout_are_named(self):
        s, qmp = self.session(self.close_case(front_max=2))
        lines = self.started() + [(14.0, WINDOW % (15, 20, 0, 0, 'shown', 'Compiler')), (100.0, 'AFTER')]
        drive(s, qmp, until=120, lines=lines)
        self.assertEqual(qmp.pressed(), ['alt', 'tab', 'alt', 'tab', 'tab'])
        self.assertIn('could not bring a window of %s (pid 15, windows Compiler) forward in 2 attempts; the focus stays on %s'
                      % (COMPIL, WELCOME), self.closing(s)['reason'])
        # A screen that never stays still: no key is sent, the timeout names what is open.
        frames = [bytes(b'P6\n320 320\n255\n') + bytes((n % 251, 0, 0)) * (320 * 320) for n in range(400)]
        s, qmp = self.session(self.close_case(extra={'timeout': 60}), frames=frames)
        drive(s, qmp, until=200, lines=[(t, text) for t, text in lines if text != 'AFTER'] + [(190.0, 'AFTER')])
        self.assertEqual(qmp.pressed(), [])
        self.assertEqual(self.closing(s)['status'], 'fail')
        self.assertIn('timeout after 60 s: programs still open: %s (pid 15, windows Compiler)' % COMPIL, self.closing(s)['reason'])

    def test_validation(self):
        def steps(spec, **extra):
            return [{'name': 'start', 'wait': '^S$'}, {'name': 'close', 'close_programs': spec, **extra}]
        for spec in ({}, {'since': 'start'}, {'since': 'start', 'keys': ['alt+f4', 'ret'], 'idle': 2, 'max': 4, 'quiet': 0,
                                               'grace': 30, 'front_max': 3, 'focus_stable': 9, 'small_px': 100, 'region': [0, 0, 10, 10]}):
            acceptance.validate_case(case(steps=steps(spec)))
        for spec in ({'since': 'close'}, {'since': 'missing'}, {'keys': []}, {'keys': ['nokey']}, {'keys': 'alt+f4'}, {'max': 0},
                     {'front_max': 99}, {'idle': 0}, {'grace': -1}, {'press': 1}, {'region': [0, 0, 1]}, 'alt+f4'):
            with self.subTest(spec=spec), self.assertRaises(res.Refusal):
                acceptance.validate_case(case(steps=steps(spec)))
        for extra in ({'wait': '^X$'}, {'wait_event': 'SHUTDOWN', 'arm': 'shutdown'},
                      {'wait': '^X$', 'fallback': {'actions': [{'keys': 'ret'}]}},
                      {'wait': '^X$', 'wizard': {'keys': ['ret']}}):
            with self.subTest(extra=extra), self.assertRaises(res.Refusal):
                acceptance.validate_case(case(steps=steps({}, **extra)))


if __name__ == '__main__':
    unittest.main()

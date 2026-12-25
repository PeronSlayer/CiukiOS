"""fx-b4inst: the acceptance steps that failed on image f0ef0899 while the guest did what they ask.

Host evidence only (no QEMU): the serial records of the failing runs are replayed through the
runner's step machine (tests/host/test_acceptance.py `drive`).

* acc-installer-shellexec-dir (run 7c9dd39a): compat.exe read its child's file while the child
  still held it with dwShareMode 0 (CompatFixtureTests, the fixture's source over a model).
* acc-installer-ghost-studio (run 447c5901): KERNEL32 read the settings files at every locale
  query (RegionalSnapshotTests); the wizard's answers were spent on the backdrop window meanwhile
  (GhostWizardTests, the wizard's `owned` rule). The Diablo case's USER replay is in the USER
  harness (tests/host/win32/user32/b4inst_test.inc, run by tests.host.win32.user32.test_user32).
* acc-installer-dos-pipe (run c9bd0070): the desktop's `dos run` record is the desktop's own
  stderr line, printed by the kernel with the `[console] ` tag; the step's expression took only
  `[user N] ` and timed out while PIPE.EXE ran and COMPAT.EXE ended with exit code 0.
* acc-accounts and su-09-lock (run a8bbc68e): `sectest saver` posts SC_SCREENSAVE through the
  kernel's screen command and prints its result; the desktop starts the saver when it reads the
  command. Two processes, no order between their lines: on f0ef0899 the desktop's record came
  first and the ordered wait never found it after sectest's line.

  nice -n 19 python3 -B -m unittest tests.host.test_b4inst -v
"""
import copy
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import acceptance  # noqa: E402
import installer_cases  # noqa: E402
from test_acceptance import Base, D, case, drive  # noqa: E402

# Serial records as captured (build/codex/evidence/<case>/serial.log of image f0ef0899).
DOS_AGENT = '[win32] dos agent pid=13 kind=1'
DOS_RUN = '[console] desktop: dos run pid=13 flags=1 result=0'            # acc-installer-dos-pipe line 930
SAVER_RESULT = '[console] sectest saver result=0'                         # acc-accounts line 1496
SAVER_START = '[user 91] [desktop] saver start kind=1 source=command'     # acc-accounts line 1495
# The expressions before fx-b4inst.
OLD_DOS_RUN = r'^(?:\[user \d+\] )?(?:\[desktop\] |desktop: )dos run pid=\d+ flags=1 result=0$'
OLD_SAVER = {'name': 'saver-start', 'check': 'saver-lock', 'timeout': 5,
             'wait': [r'^\[console\] sectest saver result=0$',
                      r'^\[user \d+\] \[desktop\] saver start kind=\d+ source=command$']}


def suite_case(suite, case_id):
    return next(c for c in json.loads((ROOT / 'tests/suites' / suite).read_text())['cases'] if c['id'] == case_id)


class Replay(Base):
    def run_lines(self, steps, rows, until=20):
        s, qmp = self.session(case(steps=copy.deepcopy(steps)))
        drive(s, qmp, until=until, lines=[(0.0, row) for row in rows])
        return s


HOST_FLAGS = ['-std=c17', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL', '-fsanitize=address,undefined',
              '-fno-sanitize-recover=all', '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include')]
OUT = ROOT / 'build/host/b4inst'


class CompatFixtureTests(unittest.TestCase):
    """acc-installer-shellexec-dir (run 7c9dd39a): compat.exe read its child's file while the child still held it
    with dwShareMode 0 and took ERROR_SHARING_VIOLATION for "no file". The fixture's own source runs over a model
    of that interleaving (tests/host/win32/installers/compat_share_test.c)."""
    def test_the_fixture_waits_for_the_writer_and_judges_the_same_bytes(self):
        OUT.mkdir(parents=True, exist_ok=True)
        program = OUT / 'compat_share'
        subprocess.run(['clang', *HOST_FLAGS, str(ROOT / 'tests/host/win32/installers/compat_share_test.c'), '-o', str(program)],
                       check=True)
        done = subprocess.run([program], capture_output=True, text=True, env=os.environ.copy())
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertEqual(done.stdout.count('PASS '), 5, done.stdout)


class RegionalSnapshotTests(unittest.TestCase):
    """acc-installer-ghost-studio (run 447c5901): KERNEL32 read the settings files from the disk at every locale
    query, about 170 times a second in that installer. The production reader over modeled files and a virtual
    clock (tests/host/win32/regional_cache_test.c); the reader's own cases stay in test_kernel32."""
    FLAGS = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
             '-fno-sanitize-recover=all', '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include')]

    def build_and_run(self, source, name):
        OUT.mkdir(parents=True, exist_ok=True)
        program = OUT / name
        subprocess.run(['clang', *self.FLAGS, str(ROOT / source), '-o', str(program)], check=True)
        return subprocess.run([program], capture_output=True, text=True, env=os.environ.copy(), timeout=60)

    def test_locale_queries_are_answered_from_the_kept_snapshot(self):
        done = self.build_and_run('tests/host/win32/regional_cache_test.c', 'regional_cache')
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertEqual(done.stdout.count('PASS '), 4, done.stdout)

    def test_the_reader_cases_of_g24_still_pass(self):
        done = self.build_and_run('tests/host/win32/regional_io_test.c', 'regional_reader')
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)


class DosPipeRecordTests(Replay):
    def step(self):
        generated = next(c for c in installer_cases.build()['cases'] if c['id'] == 'acc-installer-dos-pipe')
        step = copy.deepcopy(next(s for s in generated['steps'] if s.get('name') == 'dos-run-stdio'))
        step['timeout'] = 5
        return step

    def test_the_expression_before_did_not_take_the_kernel_console_tag(self):
        self.assertIsNone(re.match(OLD_DOS_RUN, DOS_RUN))
        s = self.run_lines([{**self.step(), 'wait': [r'^\[win32\] dos agent pid=\d+ kind=1$', OLD_DOS_RUN]}],
                           [DOS_AGENT, DOS_RUN])
        self.assertIn('step dos-run-stdio: timeout', s.failed)

    def test_the_captured_record_passes_the_generated_step(self):
        s = self.run_lines([self.step()], [DOS_AGENT, DOS_RUN])
        self.assertTrue(s.done, s.state)
        self.assertEqual([m['text'] for m in s.state[0]['matched']], [DOS_AGENT, DOS_RUN])

    def test_the_other_decorations_still_pass(self):
        for record in ('[user 43] [desktop] dos run pid=13 flags=1 result=0', 'desktop: dos run pid=13 flags=1 result=0',
                       '[user 43] desktop: dos run pid=13 flags=1 result=0'):
            s = self.run_lines([self.step()], [DOS_AGENT, record])
            self.assertTrue(s.done, record)

    def test_nothing_else_is_accepted(self):
        # The same judgement as before: this program's STDIO run, started without an error.
        for record in ('[console] desktop: dos run pid=13 flags=0 result=0',     # a window run, not STDIO descriptors
                       '[console] desktop: dos run pid=13 flags=1 result=-5',    # the desktop refused the run
                       '[console] dosbox: dos run pid=13 flags=1 result=0',      # another program's line
                       '[kernel] desktop: dos run pid=13 flags=1 result=0',
                       'x [console] desktop: dos run pid=13 flags=1 result=0'):
            s = self.run_lines([self.step()], [DOS_AGENT, record])
            self.assertIn('step dos-run-stdio: timeout', s.failed, record)
        # The kernel's agent record is still required first, and its failure records still end the step.
        s = self.run_lines([self.step()], [DOS_RUN])
        self.assertIn('step dos-run-stdio: timeout', s.failed)
        s = self.run_lines([self.step()], ['[win32] dos agent pid=13 kind=1 check=spawn error=2', DOS_RUN])
        self.assertIn('failure line', s.failed)

    def test_the_committed_suite_is_the_generated_one(self):
        committed = suite_case('acc-installers.json', 'acc-installer-dos-pipe')
        generated = next(c for c in installer_cases.build()['cases'] if c['id'] == 'acc-installer-dos-pipe')
        self.assertEqual(committed, generated)


class SaverRecordOrderTests(Replay):
    """Both records are required; neither order is."""
    CASES = (('acc-t23.json', 'acc-accounts'), ('sec-users.json', 'su-09-lock'))

    def steps(self, suite, case_id):
        steps = [copy.deepcopy(s) for s in suite_case(suite, case_id)['steps']
                 if s.get('name') in ('saver-type', 'saver-command', 'saver-start')]
        for s in steps:
            s.pop('actions', None); s.pop('settle', None)
            if 'wait' in s:
                s['timeout'] = 5
        # saver-type only types: here it is the step whose window the next ones begin after.
        steps[0]['wait'] = '^typed$'
        return steps

    def test_the_ordered_wait_before_lost_the_desktop_record_that_came_first(self):
        prelude = {'name': 'saver-type', 'check': 'saver-lock', 'wait': '^typed$'}
        s = self.run_lines([prelude, OLD_SAVER], ['typed', SAVER_START, SAVER_RESULT])   # image f0ef0899
        self.assertIn('step saver-start: timeout', s.failed)
        self.assertEqual([m['text'] for m in s.state[1]['matched']], [SAVER_RESULT])
        s = self.run_lines([prelude, OLD_SAVER], ['typed', SAVER_RESULT, SAVER_START])   # images 97a4e40b, fa01b1c5
        self.assertTrue(s.done, s.state)

    def test_either_order_passes(self):
        for suite, case_id in self.CASES:
            steps = self.steps(suite, case_id)
            self.assertEqual([s['name'] for s in steps], ['saver-type', 'saver-command', 'saver-start'], case_id)
            for rows in (['typed', SAVER_START, SAVER_RESULT], ['typed', SAVER_RESULT, SAVER_START]):
                s = self.run_lines(steps, rows)
                self.assertTrue(s.done, (case_id, rows, s.state))
                self.assertEqual(s.state[1]['matched'][0]['text'], SAVER_RESULT)
                self.assertEqual(s.state[2]['matched'][0]['text'], SAVER_START)

    def test_each_record_is_still_required(self):
        for suite, case_id in self.CASES:
            steps = self.steps(suite, case_id)
            s = self.run_lines(steps, ['typed', SAVER_START])                  # sectest never reported
            self.assertIn('step saver-command: timeout', s.failed, case_id)
            s = self.run_lines(steps, ['typed', SAVER_RESULT])                 # the desktop never started the saver
            self.assertIn('step saver-start: timeout', s.failed, case_id)
            s = self.run_lines(steps, ['typed', '[console] sectest saver result=-13', SAVER_START])   # refused
            self.assertIn('step saver-command: timeout', s.failed, case_id)
            s = self.run_lines(steps, ['typed', SAVER_RESULT, '[user 91] [desktop] saver start kind=1 source=idle'])
            self.assertIn('step saver-start: timeout', s.failed, case_id)

    def test_a_saver_record_from_before_the_request_is_not_taken(self):
        # The window is the request's: a start the idle timer or an earlier command made does not count.
        for suite, case_id in self.CASES:
            s = self.run_lines(self.steps(suite, case_id), [SAVER_START, 'typed', SAVER_RESULT])
            self.assertIn('step saver-start: timeout', s.failed, case_id)

    def test_the_steps_that_follow_and_the_assertions_are_unchanged(self):
        for suite, case_id in self.CASES:
            c = suite_case(suite, case_id)
            names = [s.get('name') for s in c['steps']]
            at = names.index('saver-start')
            self.assertEqual(names[at - 2:at + 2], ['saver-type', 'saver-command', 'saver-start', 'saver-locked'], case_id)
            start = c['steps'][at]
            self.assertEqual((start['since'], start['settle'], start['actions']), ('saver-command', 3, [{'keys': 'shift'}]))
            for a in c.get('assertions', []):
                if a.get('from') == 'saver-start':
                    self.assertIn(a['to'], names, a['name'])


# Ghost Installer Studio (run 447c5901): the records of its windows, as the desktop wrote them.
GHOST = r'D:\GIStudioDemo.exe'
TITLE = 'Installazione_Ghost_Installer_Studio_Demo'
APP = 'Installazione_Ghost_Inst'
G_START = '[win32] start pid=12 exe=%s pe=2a425e19:00055000 shims= tick_ms=43062' % GHOST
G_EXIT = '[win32] exit pid=12 code=00000000 reason=normal peak_commit=1 peak_handles=2 threads=1'
G_WINDOW = D + ' window pid=12 window=%d owner=%d modal=0 state=%s title=' + TITLE
G_FOCUS = D + ' focus pid=12 window=%d titled=1 internal=0 app=' + APP


def page(window, previous=None):
    """A wizard page appears: created hidden with its owner (the backdrop, window 7), shown, focused; the page
    before it is closed."""
    rows = [G_WINDOW % (window, 7, 'hidden'), G_WINDOW % (window, 7, 'shown'), G_FOCUS % window]
    if previous:
        rows.append(G_WINDOW % (previous, 7, 'closed'))
    return rows


class GhostWizardTests(Base):
    """acc-installer-ghost-studio: the answers Enter, Enter, Enter, Tab, Space (language, welcome, readme, the
    licence's check box) and then Enter go to the pages, whatever time the first page takes to appear."""

    def ghost_case(self, owned=True):
        c = next(c for c in installer_cases.build()['cases'] if c['id'] == 'acc-installer-ghost-studio')
        steps = {s['name']: copy.deepcopy(s) for s in c['steps'] if s.get('name') in ('installer-start', 'installer-exit')}
        if not owned:
            del steps['installer-exit']['wizard']['owned']
        return case(steps=[{'name': 'before', 'wait': '^BEGIN$'}, steps['installer-start'], steps['installer-exit']], timeout=3000)

    def replay(self, owned, page_delay):
        """The backdrop (window 7, no owner) is shown and focused 2 s after the start; the language page appears
        `page_delay` seconds later. Each page answers its key: Enter opens the next one; on the licence page
        (window 11) Enter does nothing until Tab and Space have ticked the check box."""
        state = {'ticked': 0}
        s, qmp = self.session(self.ghost_case(owned))
        pressed = []

        def on(key):
            focus = s.programs.focus['window'] if s.programs.focus else None
            pressed.append((key, focus))
            if focus == '11':
                if key == 'tab':
                    state['ticked'] = 1
                elif key == 'spc' and state['ticked'] == 1:
                    state['ticked'] = 2
                elif key == 'ret' and state['ticked'] == 2:
                    feed([G_WINDOW % (11, 7, 'closed'), G_EXIT])
            elif key == 'ret' and focus in ('8', '9', '10'):
                feed(page(int(focus) + 1, int(focus)))

        def feed(rows):
            for row in rows:
                s.parser.feed(row.encode() + b'\n')

        original = qmp.input_events

        def input_events(events, private=False):
            original(events, private)
            for event in events:
                if event['data']['down']:
                    on(event['data']['key']['data'])
        qmp.input_events = input_events
        lines = [(0.5, 'BEGIN'), (1.0, G_START), (3.0, G_WINDOW % (7, 0, 'hidden')), (3.0, G_WINDOW % (7, 0, 'shown')),
                 (3.0, G_FOCUS % 7)] + [(3.0 + page_delay, row) for row in page(8)]
        drive(s, qmp, until=400, lines=lines)
        return s, pressed

    def test_the_generated_wizard_presses_only_on_owned_windows(self):
        wizard = next(s for s in self.ghost_case()['steps'] if s['name'] == 'installer-exit')['wizard']
        self.assertIs(wizard['owned'], True)
        self.assertEqual((wizard['keys'], wizard['then'], wizard['programs']), (['ret', 'ret', 'ret', 'tab', 'spc'], 'ret', 'installer-start'))

    def test_before_the_answers_were_spent_on_the_backdrop(self):
        # 28 s between the backdrop and the language page, as the run measured (host seconds 312 to 340).
        s, pressed = self.replay(owned=False, page_delay=28)
        self.assertFalse(s.done)
        self.assertEqual(pressed[:6], [('ret', '7'), ('ret', '7'), ('ret', '7'), ('tab', '7'), ('spc', '7'), ('ret', '7')])
        self.assertEqual({key for key, window in pressed if window == '11'}, {'ret'})   # the check box is never ticked

    def test_the_answers_wait_for_the_first_page(self):
        for delay in (28, 90, 1.5):
            s, pressed = self.replay(owned=True, page_delay=delay)
            self.assertTrue(s.done, (delay, pressed, s.state[2].get('wizard_wait')))
            self.assertEqual(pressed, [('ret', '8'), ('ret', '9'), ('ret', '10'), ('tab', '11'), ('spc', '11'), ('ret', '11')], delay)
            waits = s.state[2]['wizard_wait']
            if delay > 10:
                self.assertGreater(waits['blocked'].get('focus on an unowned window', 0), 3, delay)
            self.assertEqual([(e['pid'], e['exe']) for e in s.state[2]['wizard']], [(12, GHOST)] * 6)

    def test_owned_is_validated(self):
        base = {'keys': ['ret'], 'focus': r'^\[user \d+\] \[desktop\] focus pid=\d+ ', 'programs': 'start'}

        def steps(wizard):
            return [{'name': 'start', 'wait': '^start$'}, {'name': 'install', 'wait': '^done$', 'wizard': wizard}]
        acceptance.validate_case(case(steps=steps({**base, 'owned': True})))
        for wizard in ({**base, 'owned': False}, {**base, 'owned': 1}, {k: v for k, v in {**base, 'owned': True}.items() if k != 'programs'}):
            with self.assertRaises(acceptance.res.Refusal, msg=wizard):
                acceptance.validate_case(case(steps=steps(wizard)))

    def test_no_other_generated_case_changed(self):
        cases = installer_cases.build()['cases']
        owned = [c['id'] for c in cases for s in c.get('steps', []) if s.get('wizard', {}).get('owned')]
        self.assertEqual(owned, ['acc-installer-ghost-studio'])
        committed = json.loads((ROOT / 'tests/suites/acc-installers.json').read_text())['cases']
        self.assertEqual(committed, cases)


if __name__ == '__main__':
    unittest.main()

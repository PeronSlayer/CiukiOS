"""fx-hlfinish (acc-hl 79aafa7d): the Half-Life installer's finish page with the production USER alone.

The whole production fixture (test_user32.test_production_user32) runs the same case among every other USER
test; this module selects it (CIUKI_HLFINISH_ONLY), so its result does not depend on the earlier cases.
"""
import os
import subprocess
import unittest
from pathlib import Path
from tests.host.win32.user32.test_user32 import build_fixture

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/win32/user32/hlfinish'


class HlfinishTests(unittest.TestCase):
    def test_finish_page_takes_enter_and_not_alt_enter(self):
        binary = build_fixture(OUT)
        (ROOT / 'build/host/win32/user32').mkdir(parents=True, exist_ok=True)
        result = subprocess.run([binary], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120,
                                env=dict(os.environ, CIUKI_HLFINISH_ONLY='1',
                                         ASAN_OPTIONS='detect_leaks=0:detect_stack_use_after_return=0'))
        output = result.stdout
        self.assertEqual(result.returncode, 0, output[-4000:])
        traces = [line for line in output.splitlines() if line.startswith('TRACE fx-hlfinish loop=')]
        self.assertEqual(len(traces), 17, output[-4000:])
        for line in traces:
            # The desktop activated the shown page, the page was active and focused when Enter came.
            self.assertIn('B+;', line)
            self.assertIn('before Enter focus=page-child active=page', line)
            self.assertIn('pressed=1 refused=0', line)
        self.assertIn('TRACE fx-hlfinish Alt+Enter on the finish page: keydowns=0 sys_return=1 pressed=0', output)
        self.assertIn('PASS fx-hlfinish Enter presses Fine on a hidden-then-shown modeless page', output)
        # fx-hostred2c: the WinHelp popup cases share this fake window manager and run in the same selection.
        self.assertIn('PASS fx-hostred2c an activation the thread requests while another of its windows is active', output)
        self.assertIn('PASS fx-hostred2c round 2 an activation the window manager starts inside the thread', output)


if __name__ == '__main__':
    unittest.main()

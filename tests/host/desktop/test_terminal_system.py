"""fx-sshcmd round 2: the system commands of cmd (apps/terminal/admin_system.c).

XCOPY, CLEANMGR, PRINTERS, STARTUP, DISPLAY3D, WATCHDOG, CIUKI-ACCEL, BOOTCFG, POWERCFG,
SHUTDOWN /H /L and LOGOFF through the console front-end on fake providers
(tests/host/desktop/terminal_system_test.c). The fixture is built with the
Terminal's own fixture builder (test_terminal.TerminalTests.build_fixture).
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

from tests.host.desktop import test_terminal

ROOT = Path(__file__).resolve().parents[3]


class TerminalSystemTests(unittest.TestCase):
    def test_system_commands(self):
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='terminal-system-', dir=parent) as temp:
            builder = test_terminal.TerminalTests('test_console')
            binary, env = builder.build_fixture(Path(temp), 'terminal_system_test')
            env['ASAN_OPTIONS'] = 'detect_leaks=1'
            result = subprocess.run([str(binary), temp], env=env, capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('terminal-system: PASS', result.stdout)
            self.assertIn('terminal-system: fx-sshfix round 3 SHUTDOWN /F and the computer', result.stdout)
            self.assertIn('terminal-system: fx-hangdiag2 WATCHDOG PASS', result.stdout)
            self.assertIn('terminal-system: fx-glacc CIUKI-ACCEL PASS', result.stdout)
            print(result.stdout.strip())


if __name__ == '__main__':
    unittest.main()

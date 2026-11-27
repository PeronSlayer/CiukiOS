"""fx-sshcmd round 2: SETTINGS and the same-user console bridge (host)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess
import tempfile
import unittest

from tests.host.desktop import test_terminal

ROOT = Path(__file__).resolve().parents[3]


class TerminalSettingsTests(unittest.TestCase):
    def test_sshrun_arguments(self):
        """SSH dispatch -> cmd argv adapter -> bridge -> Run's launcher seam."""
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='sshrun-', dir=parent) as temp:
            harness = test_terminal.TerminalTests('test_console')
            binary, env = harness.build_fixture(Path(temp), 'sshrun_test')
            result = subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('sshrun: PASS', result.stdout)
            print(result.stdout.strip().splitlines()[-1])

    def test_settings_command(self):
        """SETTINGS on fake providers: live through the bridge, saved for the next logon, refusals, power store."""
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='terminal-settings-', dir=parent) as temp:
            harness = test_terminal.TerminalTests('test_console')
            binary, env = harness.build_fixture(Path(temp), 'terminal_settings_test')
            result = subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('terminal-settings: PASS', result.stdout)
            print(result.stdout.strip())

    def test_console_bridge_service(self):
        """The console desktop's bridge service: peer admission, frame-thread queue, replies, malformed requests."""
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='console-bridge-', dir=parent) as temp:
            binary = Path(temp) / 'console_bridge'
            subprocess.run(['clang', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_POSIX_C_SOURCE=200809L',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-pthread',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'apps/desktop/console_bridge.c'), str(ROOT / 'tests/host/desktop/console_bridge_test.c'),
                            '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('console-bridge: PASS', result.stdout)
            self.assertIn('console bridge refused uid=1001', result.stdout)
            print(result.stdout.strip().splitlines()[-1])

    def test_registration(self):
        """The bridge is linked into the desktop, its client into cmd and the Terminal, and the desktop starts it."""
        build = (ROOT / 'apps/desktop/build_desktop.py').read_text()
        self.assertIn('"console_bridge.c", "console_bridge_desktop.c"', build)
        self.assertIn('"../terminal/settings_native.c", "../desktop/settings.c"', build)
        desktop = (ROOT / 'apps/desktop/desktop.c').read_text()
        self.assertIn('desk_console_bridge_start(d)', desktop)
        self.assertIn('desk_console_bridge_tick(d)', desktop)
        run = (ROOT / 'apps/sshd/shell/run.c').read_text()
        self.assertIn('"--console-launch"', run)


if __name__ == '__main__':
    unittest.main()

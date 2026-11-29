"""Exercise the actual guest main-loop ordering after an indefinite idle wait."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]


class ServerLoopTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = ROOT / 'build/host/win32/server-loop'
        out.mkdir(parents=True, exist_ok=True)
        cls.binary = out / 'server-loop'
        sources = [ROOT / 'tests/host/win32/server_loop_test.c']
        sources += [ROOT / 'apps/w32srv' / (name + '.c') for name in
                    ('registry', 'storage', 'defaults', 'directory', 'protocol', 'identity')]
        subprocess.run([
            'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-I' + str(ROOT / 'src/kernel/include'),
            '-I' + str(ROOT / 'sdk/win32/include'),
            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
            *map(str, sources), '-o', str(cls.binary)], check=True)

    def execute(self, mode):
        result = subprocess.run([str(self.binary), str(mode)], capture_output=True,
                                text=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS main-loop', result.stdout)
        print(result.stdout, end='')

    def test_slow_rpc_attribution_and_budget(self):
        self.execute(4)

    def test_session_window_after_idle(self):
        self.execute(0)

    def test_power_window_after_idle(self):
        self.execute(1)

    def test_shutdown_countdown_after_idle(self):
        self.execute(2)

    def test_credentials_checked_once_per_connection(self):
        self.execute(5)

    def test_foreign_credentials_refused_at_accept(self):
        self.execute(6)

    def test_console_notification_enrollment(self):
        self.execute(3)

    def test_reply_to_vanished_client(self):
        # fx-upd12xfails: acc-installer-gentee fcac7276, w32srv ended by SIGPIPE.
        self.execute(7)

    def test_watch_channel_to_closed_desktop(self):
        self.execute(8)

    def test_failed_sigpipe_ignore_is_logged_and_service_continues(self):
        # fx-upd12xfails round 3: one policy for every service.
        self.execute(9)


if __name__ == '__main__':
    unittest.main()

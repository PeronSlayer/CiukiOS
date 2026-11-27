"""fx-deskstall2: frame-debt replay through production desktop functions."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from .test_memory_footprint import ROOT, build_footprint


class DesktopStallTests(unittest.TestCase):
    def test_native_poll_mailboxes(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='deskstall2-poll-', dir=parent) as tmp:
            folder = Path(tmp)
            # Match test_win32_adapter's production lifecycle harness policy.
            env = dict(os.environ, TMPDIR=tmp, ASAN_OPTIONS='detect_leaks=0')
            native = folder / 'native.c'
            native.write_text('#include "' + str(ROOT / 'apps/desktop/win32_native.c') + '"\n'
                              '#include "' + str(ROOT / 'tests/host/desktop/win32_poll_mailbox_test.h') + '"\n')
            fixture = folder / 'fixture.c'
            text = (ROOT / 'tests/host/desktop/win32_native_lifecycle_test.c').read_text()
            text = text.replace('int main(void)', 'void fx_deskstall2_poll(struct desktop *);\nint main(void)')
            last = text.rindex('    return 0;')
            fixture.write_text(text[:last] + '    fx_deskstall2_poll(&session);\n' + text[last:])
            sources = [native, fixture, *(ROOT / 'apps/desktop' / (name + '.c') for name in
                       ('win32_restart', 'win32_service', 'win32_launch', 'protocol'))]
            binary = folder / 'poll'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-D_POSIX_C_SOURCE=200809L', '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-Wl,--wrap=kill', '-Wl,--wrap=clock_gettime',
                            '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(ROOT / 'sdk/win32/include'), '-I', str(ROOT / 'tests/host/desktop'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                            *map(str, sources), '-pthread', '-o', str(binary)], check=True, env=env)
            result = subprocess.run([binary], capture_output=True, text=True, env=env, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            self.assertEqual(result.stdout.count('PASS fx-deskstall2 Win32'), 3)
            print(result.stdout, end='')

    def test_registry_daily_off_thread(self):
        """fx-animfluid: the Registry Checker backup of the day never blocks the desktop's start."""
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='deskstall2-daily-', dir=out) as tmp:
            binary = Path(tmp) / 'daily'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-macro-redefined', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-DFS_HOST', '-pthread', '-I', 'src/kernel/include', '-I', 'apps/libdeskui',
                            '-I', 'apps/desktop', '-I', 'apps/accessories', '-idirafter', 'sdk/sysroot-overlay/include',
                            'tests/host/desktop/recovery_daily_test.c', 'apps/sysrecovery/scanreport.c',
                            '-o', str(binary)], cwd=ROOT, check=True)
            result = subprocess.run([binary], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            self.assertIn('PASS fx-animfluid registry-daily:', result.stdout)
            self.assertIn('thread=worker', result.stderr)
            print(result.stdout, end='')

    def test_frame_debt(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='deskstall2-', dir=parent) as tmp:
            # Same process-lifetime cache policy as the existing harness.
            env = dict(os.environ, TMPDIR=tmp, ASAN_OPTIONS='detect_leaks=0')
            binary = build_footprint(Path(tmp), env)
            for case in ('completion', 'worker', 'new-input', 'new-work', 'idle-stall', 'ownership', 'turn-cost', 'lease', 'startup', 'menu-rescan', 'menu-watch'):
                with self.subTest(case=case):
                    result = subprocess.run([binary, '--deskstall2', case], capture_output=True,
                                            text=True, env=env, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
                    self.assertIn('false_stalls=0', result.stdout)
                    if case == 'turn-cost':
                        self.assertIn('[desktop] turn-cost ', result.stdout)
                        self.assertIn(' frames=49 scene_px=1960000 ', result.stdout)
                    if case == 'menu-rescan':
                        self.assertIn('MENU-RESCAN unchanged_answer_px=0 ', result.stdout)
                    if case == 'menu-watch':
                        self.assertIn('MENU-WATCH watched=', result.stdout)
                        self.assertIn(' opens_without_scan=3 ', result.stdout)
                    if case == 'startup':
                        self.assertIn('[desktop] startup entry_ms=200 ', result.stdout)
                    if case == 'idle-stall':
                        self.assertIn('PASS fx-idlewatch: 21097 ms idle stall retained', result.stdout)
                    print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()

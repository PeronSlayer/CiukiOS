"""fx-sshcmd round 2: NET USER/LOCALGROUP/SHARE/CONFIG, PROGRAMS, SETUP, SC and SCHTASKS (apps/terminal/admin_users.c)."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
_spec = importlib.util.spec_from_file_location('terminal_suite', Path(__file__).with_name('test_terminal.py'))
_terminal = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_terminal)


class TerminalUsersTests(unittest.TestCase):
    def build(self, temp):
        spec = importlib.util.spec_from_file_location('terminal_lua', ROOT / 'apps/lua/build_lua.py')
        lua = importlib.util.module_from_spec(spec); spec.loader.exec_module(lua)
        archive = ROOT / 'build/downloads/newlib/lua-5.4.8.tar.gz'
        pin = json.loads((ROOT / 'config/sdk-pins.json').read_text())['lua']['source']['sha256']
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), pin)
        source = lua.extract(archive, temp, 'lua-5.4.8') / 'src'
        upstream = sorted(p for p in source.glob('*.c') if p.name not in ('lua.c', 'luac.c'))
        toolkit = ['draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon']
        modules = ('app', 'core', 'admin', 'admin_users', 'admin_system', 'settings', 'console', 'console_io', 'commands', 'format', 'script', 'lua')
        sources = [*(ROOT / f'apps/libdeskui/{s}.c' for s in toolkit),
                   *(ROOT / f'apps/terminal/{s}.c' for s in modules),
                   ROOT / 'apps/tasks/model.c', ROOT / 'apps/files/model.c', *_terminal.TERMINAL_EXTRA,
                   ROOT / 'apps/systools/sched.c',   # the Scheduled Tasks store the fake providers hand to SCHTASKS
                   ROOT / 'apps/control/accounts_client.c', ROOT / 'src/kernel/lib/sha256.c',   # User Accounts' name rules
                   ROOT / 'apps/desktop/compositor.c', ROOT / 'apps/desktop/theme.c',
                   ROOT / 'tests/host/desktop/fake_vfs.c', ROOT / 'tests/host/desktop/console_pipes.c',
                   ROOT / 'tests/host/desktop/terminal_users_test.c', *upstream]
        sources = list(dict.fromkeys(sources))
        binary = temp / 'terminal-users'
        env = dict(os.environ, TMPDIR=str(temp), TZ='UTC0')
        subprocess.run(['clang', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-D_POSIX_C_SOURCE=200809L', '-DLUA_COMPAT_5_3', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I', str(source), '-I', str(ROOT / 'src/kernel/include'),
                        *(str(s) for s in sources), '-lm', '-o', str(binary)], check=True, env=env)
        return binary, env

    def test_users_commands(self):
        """Accounts, sharing, programs, Windows Setup, services and scheduled tasks on the GUI providers' fakes."""
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='terminal-users-', dir=parent) as temp:
            binary, env = self.build(Path(temp))
            result = subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('terminal-users: PASS', result.stdout)
            print(result.stdout.strip())

    def test_registration(self):
        """The module's providers and sources are on the term_users line of the build."""
        build = (ROOT / 'apps/desktop/build_desktop.py').read_text()
        line = next(l for l in build.splitlines() if l.strip().startswith('term_users ='))
        for source in ('admin_users.c', 'admin_users_native.c', 'accounts_client.c', 'provider.c', 'netshare/config.c',
                       'programs.c', 'components.c', 'sched.c'):
            self.assertIn(source, line)


if __name__ == '__main__':
    unittest.main()

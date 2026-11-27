"""fx-deskstall broker isolation: production mailbox, restart and renderer."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from .test_desktop import SHELL_SOURCES

ROOT = Path(__file__).resolve().parents[3]


class Win32StorageTests(unittest.TestCase):
    def test_blocked_registry_and_restart(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='win32-storage-', dir=parent) as tmp:
            binary = Path(tmp) / 'storage'
            env = dict(os.environ, TMPDIR=tmp)
            sources = [ROOT / 'tests/host/desktop/win32_storage_test.c', ROOT / 'tests/host/desktop/fake.c',
                       *(ROOT / 'apps/desktop' / f'{name}.c' for name in ('client', 'protocol', 'input', 'compositor', 'theme', 'win32_restart')),
                       *SHELL_SOURCES,
                       *(ROOT / 'apps/libdeskui' / f'{name}.c' for name in ('icons', 'icon_map', 'iconx', 'fileicon'))]
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-pthread',
                            '-D_POSIX_C_SOURCE=200809L', '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(ROOT / 'sdk/win32/include'),
                            *(str(p) for p in sources), '-o', str(binary)], check=True, env=env)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env=env, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('bound_us=20000', result.stdout)
            self.assertIn('PASS fx-deskstall2 broker mailbox:', result.stdout)
            print(result.stdout.strip())

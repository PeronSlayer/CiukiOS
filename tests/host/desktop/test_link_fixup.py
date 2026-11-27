"""fx-layout L5: structured shell link and recent-list fix-up helper.
  nice -n 19 python3 -B -m unittest tests.host.desktop.test_link_fixup
"""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[3]


class LinkFixupTests(unittest.TestCase):
    def test_links_and_recent_list(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='link-fixup-', dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp)
            binary = folder / 'link-fixup'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'), '-D_POSIX_C_SOURCE=200809L',
                            '-D_DEFAULT_SOURCE', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                            str(ROOT / 'tests/host/desktop/link_fixup_test.c'), str(ROOT / 'apps/libdeskui/recent.c'),
                            str(ROOT / 'src/kernel/lib/sha256.c'),
                            '-o', str(binary)], check=True, env=env)
            work = folder / 'tree'
            work.mkdir()
            result = subprocess.run([str(binary), str(work)], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS link fix-up files:', result.stdout)
            print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()

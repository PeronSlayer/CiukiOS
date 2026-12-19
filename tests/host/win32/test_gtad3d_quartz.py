"""fx-gtad3d round 4, item 4: GTA III's intro movies through the production
ActiveMovie graph (sdk/win32/audio/active_graph.c) on host threads, with the
Windows USER and MCI rules it depends on (tests/host/win32/codecs/
gtad3d_quartz_test.c): Logo.mpg plays in a child video window while the
program holds a full-screen Direct3D 8 lease, a click on the window skips it,
GTAtitles.mpg ends normally, and the main thread must present its next frames.

Each mode must fail on the directive's base (6ee6fa421): there the window
thread retrieves the click only after the MCI service thread's frame pass
releases the MCI lock, and the final release of the skipped clip deadlocks
(the child video window's WM_PARENTNOTIFY reaches the program's thread while
it waits for the graph without dispatching). CIUKI_GTAD3D_SKIP_BASE=1 runs
only the tree under test."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/win32/gtad3d-quartz'
BASE = '6ee6fa421'
TEST = ROOT / 'tests/host/win32/codecs/gtad3d_quartz_test.c'
FLAGS = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
         '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/win32/codecs'),
         '-I' + str(ROOT / 'sdk/win32/audio'), '-I' + str(ROOT / 'src/kernel/include'),
         '-pthread', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
PASS = ('PASS gtad3d-quartz: click skip of Logo.mpg, GTAtitles.mpg ends with EC_COMPLETE, '
        'the main thread presents its next frames under the lease')
PASS_ATTACH = ('PASS gtad3d-quartz: click skip of Logo.mpg, a graph whose worker ended fails CoCreateInstance, '
               'the main thread presents its next frames under the lease')
# (CIUKI_GTAD3D_KEEP_CHILD, CIUKI_GTAD3D_ATTACH_FAIL): the plain case; the
# video window kept a child at its destruction; the second graph's worker
# ending at its DLL thread attach, with a CloseInterfaces that resets the
# owner first (the T23 boot 190 picture on the base: the main thread waits on
# the graph's response event, no worker thread is left).
MODES = ((0, 0), (1, 0), (0, 1))


def build(graph, name):
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / name
    subprocess.run(['clang', *FLAGS, str(graph), str(TEST), '-o', str(exe)], check=True, timeout=300)
    return exe


def run(exe, keep_child, attach_fail=0):
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', CIUKI_GTAD3D_KEEP_CHILD=str(keep_child),
               CIUKI_GTAD3D_ATTACH_FAIL=str(attach_fail))
    p = subprocess.run([str(exe)], env=env, capture_output=True, text=True, errors='replace', timeout=120)
    lines = (p.stdout + p.stderr).splitlines()
    return p.returncode, '\n'.join(lines[-12:])


class GtaD3dQuartz(unittest.TestCase):
    def test_skip_then_complete_reaches_next_frame(self):
        exe = build(ROOT / 'sdk/win32/audio/active_graph.c', 'fixed')
        for keep_child, attach_fail in MODES:
            with self.subTest(keep_child=keep_child, attach_fail=attach_fail):
                code, out = run(exe, keep_child, attach_fail)
                self.assertEqual(code, 0, out)
                self.assertIn(PASS_ATTACH if attach_fail else PASS, out)
                self.assertIn('while the slow frame held the MCI lock', out)

    @unittest.skipIf(os.environ.get('CIUKI_GTAD3D_SKIP_BASE') == '1', 'base run disabled')
    def test_base_fails(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source = OUT / 'base_active_graph.c'
        source.write_bytes(subprocess.run(['git', '-C', str(ROOT), 'show', BASE + ':sdk/win32/audio/active_graph.c'],
                                          check=True, capture_output=True, timeout=60).stdout)
        exe = build(source, 'base')
        for keep_child, attach_fail in MODES:
            with self.subTest(keep_child=keep_child, attach_fail=attach_fail):
                code, out = run(exe, keep_child, attach_fail)
                self.assertNotEqual(code, 0, out)
                self.assertNotIn('PASS gtad3d-quartz', out)
                self.assertIn('CHECK click-late', out)
                self.assertIn('DEADLOCK the main thread made no progress', out)
                self.assertIn('thread main: WaitForSingleObject(event,INFINITE) [plain wait]', out)
                if attach_fail:
                    self.assertIn('at stage "GTAtitles.mpg playing"', out)
                    self.assertIn('thread graph worker: exited (thread attach failed)', out)


if __name__ == '__main__':
    unittest.main()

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
only the tree under test.

Round 5 (base d4356355a) adds the end of GTAtitles.mpg while the program
waits without answering messages (WaitForCompletion, GetEvent, or a plain
wait on the event handle) and the mouse moves over the owned video window,
and End Task's WM_CLOSE reaching the program inside a graph call, so the
final Release is nested in a sent message. On the base the worker blocks in
SendMessage(WM_SETCURSOR) or the End Task thread in SendMessage(WM_CLOSE),
and the main thread never presents its next frame. The graph's own round 5
cases (active_graph_test.c, CIUKI_GRAPH_CASE) check that the graph stays
running after EC_COMPLETE and that EC_COMPLETE reaches an application that
cancelled default handling; both fail on the base."""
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


def run(exe, keep_child, attach_fail=0, wait=0, nested=0):
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', CIUKI_GTAD3D_KEEP_CHILD=str(keep_child),
               CIUKI_GTAD3D_ATTACH_FAIL=str(attach_fail), CIUKI_GTAD3D_WAIT=str(wait),
               CIUKI_GTAD3D_NESTED=str(nested))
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


BASE5 = 'd4356355a'
# Round 6 (review r2 finding 1): the round-5 commit loses the end of a running graph seeked to its duration.
BASE6 = '7024872ce'
GRAPH_TEST = ROOT / 'tests/host/win32/codecs/active_graph_test.c'
GRAPH_ENDPOINT = ROOT / 'tests/host/win32/codecs/graph_mci_endpoint.c'
# CIUKI_GTAD3D_WAIT: 1 WaitForCompletion(INFINITE), 2 GetEvent(INFINITE),
# 3 WaitForSingleObject on the GetEventHandle event; none answers messages.
WAIT_MAIN = {1: 'thread main: WaitForCompletion(INFINITE), not pumping',
             2: 'thread main: WaitForSingleObject(event,INFINITE) [plain wait]',
             3: 'thread main: WaitForSingleObject(event,INFINITE) [plain wait]'}
PASS_WAIT = ('PASS gtad3d-quartz: GTAtitles.mpg ends while the program waits unpumped (mode {}) and the mouse '
             'moves over the video window, the main thread presents its next frames under the lease')
# CIUKI_GTAD3D_NESTED: 1 inside IMediaSeeking::GetCurrentPosition, 2 inside
# IMediaControl::Pause (the transition updates the graph's events after the
# nested final Release ended its threads and closed its handles).
NESTED_CALL = {1: 'GetCurrentPosition', 2: 'Pause'}
PASS_NESTED = ("PASS gtad3d-quartz: End Task's WM_CLOSE inside a graph call ({}) releases the graph without a hang, "
               'the main thread presents its next frames under the lease')
GRAPH_PASS = {'running': 'PASS graph round 5: running after EC_COMPLETE',
              'cancel': 'PASS graph round 5: EC_COMPLETE reaches the application with default handling cancelled',
              'fallback': 'PASS graph round 5: without a notification window the worker polls MCI',
              'seekend': 'PASS graph round 6: a seek to the duration ends the running stream at once'}
GRAPH_BASE = {'running': 'active-graph: EXPECT running: GetState after EC_COMPLETE is 0, not State_Running (2)',
              'cancel': 'active-graph: EXPECT cancel: 0 notify messages for EC_COMPLETE with default handling cancelled'}


def base_source(rev, name):
    OUT.mkdir(parents=True, exist_ok=True)
    source = OUT / name
    source.write_bytes(subprocess.run(['git', '-C', str(ROOT), 'show', rev + ':sdk/win32/audio/active_graph.c'],
                                      check=True, capture_output=True, timeout=60).stdout)
    return source


def build_graph_test(graph, name):
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / name
    # The flags of test_codecs.test_activemovie_com_graph_worker_vtable_and_pe.
    subprocess.run(['clang', *FLAGS, '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections,-z,start-stop-gc',
                    str(graph), str(GRAPH_TEST), str(GRAPH_ENDPOINT), '-o', str(exe)], check=True, timeout=300)
    return exe


def run_graph_case(exe, case):
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', CIUKI_GRAPH_CASE=case)
    p = subprocess.run([str(exe)], env=env, capture_output=True, text=True, errors='replace', timeout=120)
    lines = (p.stdout + p.stderr).splitlines()
    return p.returncode, '\n'.join(lines[-12:])


class GtaD3dQuartzRound5(unittest.TestCase):
    def test_unpumped_waits_and_nested_release(self):
        exe = build(ROOT / 'sdk/win32/audio/active_graph.c', 'fixed5')
        for wait in (1, 2, 3):
            with self.subTest(wait=wait):
                code, out = run(exe, 0, wait=wait)
                self.assertEqual(code, 0, out)
                self.assertIn(PASS_WAIT.format(wait), out)
                self.assertIn('message windows=2/2', out)
        for nested in (1, 2):
            with self.subTest(nested=nested):
                code, out = run(exe, 0, nested=nested)
                self.assertEqual(code, 0, out)
                self.assertIn(PASS_NESTED.format(NESTED_CALL[nested]), out)
                self.assertIn('nested refusals=1', out)

    def test_graph_cases(self):
        exe = build_graph_test(ROOT / 'sdk/win32/audio/active_graph.c', 'graph5')
        for case, line in GRAPH_PASS.items():
            with self.subTest(case=case):
                code, out = run_graph_case(exe, case)
                self.assertEqual(code, 0, out)
                self.assertIn(line, out)

    @unittest.skipIf(os.environ.get('CIUKI_GTAD3D_SKIP_BASE') == '1', 'base run disabled')
    def test_base_fails(self):
        exe = build(base_source(BASE5, 'base5_active_graph.c'), 'base5')
        for wait in (1, 2, 3):
            with self.subTest(wait=wait):
                code, out = run(exe, 0, wait=wait)
                self.assertNotEqual(code, 0, out)
                self.assertNotIn('PASS gtad3d-quartz', out)
                self.assertIn('DEADLOCK the main thread made no progress', out)
                self.assertIn('at stage "GTAtitles.mpg playing"', out)
                self.assertIn(WAIT_MAIN[wait], out)
                self.assertIn('thread graph worker: SendMessage(msg=0x20) to the main thread', out)
        for nested in (1, 2):
            with self.subTest(nested=nested):
                code, out = run(exe, 0, nested=nested)
                self.assertNotEqual(code, 0, out)
                self.assertNotIn('PASS gtad3d-quartz', out)
                self.assertIn('DEADLOCK the main thread made no progress', out)
                self.assertIn('thread End Task: SendMessage(msg=0x10) to the main thread', out)
        graph = build_graph_test(OUT / 'base5_active_graph.c', 'graph-base5')
        for case, line in GRAPH_BASE.items():
            with self.subTest(case=case):
                code, out = run_graph_case(graph, case)
                self.assertNotEqual(code, 0, out)
                self.assertNotIn('PASS graph round 5', out)
                self.assertIn(line, out)


    @unittest.skipIf(os.environ.get('CIUKI_GTAD3D_SKIP_BASE') == '1', 'base run disabled')
    def test_round6_base_fails(self):
        graph = build_graph_test(base_source(BASE6, 'base6_active_graph.c'), 'graph-base6')
        code, out = run_graph_case(graph, 'seekend')
        self.assertNotEqual(code, 0, out)
        self.assertNotIn('PASS graph round 6', out)
        self.assertIn('active-graph: EXPECT seekend: SetPositions(duration) gave hr 0x80004005', out)


if __name__ == '__main__':
    unittest.main()

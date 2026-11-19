"""fx-inst-engines: GUI threads on the H1 adapter (an authored PE, no vendor bytes).

The Wise 32-bit installers (Half-Life Uplink) run a progress window in a worker thread, driven by a 150 ms timer and
ended by the flag the main thread sets, which the thread reads on its next message; NSIS reports from its install
thread to the UI thread with SendMessage. The adapter (h1_game.c) had one GUI queue, the main thread's:

* a worker's SendMessage failed (error 1400) and a send to a worker's window was refused;
* a worker's USER wake bits (MARK: QS_TIMER, QS_PAINT) were dropped, so after its first timer tick its GetMessage
  waited for ever and the main thread, which waits for the thread, never finished;
* PostQuitMessage of a worker ended the main thread's queue.

tests/win32/fixtures/h1-threads/windowthread.c does all three; exit 0 means: the worker's SendMessage to the main
window and the main thread's send to the worker's window were answered, the worker's timer ticked at least twice
and the worker ended after the flag.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_h1_threads
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT))
from scripts.win32 import installer_fixture
from . import census

SOURCE = ROOT / 'tests/win32/fixtures/h1-threads/windowthread.c'
USER32 = ('RegisterClassA', 'CreateWindowExA', 'DefWindowProcA', 'SendMessageA', 'PeekMessageA', 'GetMessageA',
          'TranslateMessage', 'DispatchMessageA', 'PostQuitMessage', 'SetTimer', 'MsgWaitForMultipleObjects')


class WindowThreadTests(unittest.TestCase):
    def test_worker_window_thread_with_timer_and_cross_thread_sends(self):
        with tempfile.TemporaryDirectory(prefix='h1threads-', dir=ROOT / 'build/host/win32') as temp:
            temp = Path(temp)
            installer_fixture.authored_pe(temp, 'windowthread.exe', SOURCE,
                                          {name: 'user32' for name in USER32})
            families = dict(census.FAMILIES, threads=('GUI thread fixture', temp, 'windowthread.exe', 60))
            with patch.dict(census.FAMILIES, families, clear=True):
                result = census.run_one('threads', 60)
        if result['stage'].startswith('skipped'):
            self.skipTest(result['stage'])
        self.assertNotEqual(result['stage'], 'harness-error', result)
        self.assertFalse(result['timeout'], result)
        self.assertEqual(result['processes'][0]['exit'], 0, result)


if __name__ == '__main__':
    unittest.main()

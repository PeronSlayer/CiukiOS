"""fx-turncost: the desktop loop's fixed work on turns woken by client traffic alone."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from .test_memory_footprint import ROOT, build_footprint


class TurnCostTests(unittest.TestCase):
    def test_main_loop_uses_the_replayed_turn(self):
        """desktop.c main() runs the services through the functions the
        replay drives (turncost_test.h); no host harness runs main()."""
        source = (ROOT / 'apps/desktop/desktop.c').read_text()
        main = source[source.index('int main(int argc, char **argv)\n{'):]
        for text in ('{ desktop_turn_w32(d,gate); desktop_wait("storage-poll"); storage_poll(d,now); }',
                     'desktop_watchdog_work(d); desktop_stage(STALL_IPC);\n        desktop_receive_clients(d,gate);',
                     'now=monotonic(); desktop_turn_heartbeat(d,now,gate);',
                     'int redraw=desktop_turn_frame(d,gate,&render_ready);',
                     'if (!gate && victim_pid<0) desktop_turn_reap(d);',
                     'desk_turn_due_begin(&turn_due,now);',
                     'uint64_t due=desk_turn_due_next(&turn_due);',
                     'desk_turn_due_sleep(&turn_due,sleep_now,wait);',
                     'turn_due.ipc_only=!gate && desktop_wake_ipc_only(fds,fd_slot,nfds,watched,ready);'):
            self.assertIn(text, main)
        # The heartbeat, the Win32 poll and waitpid run only through them.
        self.assertNotIn('desk_heartbeat(d,now)', main)
        self.assertNotIn('desk_w32_poll(d)', main)
        self.assertNotIn('waitpid(-1,', main)
        # The deferred deadline bounds the sleep before its record is taken.
        self.assertLess(main.index('uint64_t due=desk_turn_due_next(&turn_due);'), main.index('loop_turn(wait);'))
        # The wake is classified after the poll's error paths (EINTR keeps a full turn).
        self.assertLess(main.index('if (ready<0) {'), main.index('turn_due.ipc_only=!gate'))
        self.assertLess(main.index('desk_turn_due_sleep(&turn_due,sleep_now,wait);'), main.index('int ready=poll(fds,nfds,'))

    def test_turn_services(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='turncost-', dir=parent) as tmp:
            env = dict(os.environ, TMPDIR=tmp, ASAN_OPTIONS='detect_leaks=0')
            binary = build_footprint(Path(tmp), env)
            text = ''
            for case in ('policy', 'replay', 'frameprep', 'painter'):
                result = subprocess.run([binary, '--turncost', case], capture_output=True, text=True,
                                        env=env, timeout=180)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
                text += result.stdout
            self.assertIn('PASS fx-turncost policy:', text)
            self.assertIn('PASS fx-u13glerror production turns:', text)
            self.assertIn('PASS fx-turncost replay:', text)
            self.assertIn('PASS fx-uiperf round 4 painter:', text)
            self.assertIn('PASS fx-uiperf frame-prep:', text)   # fx-uiperf round 2
            # The production turn-cost record prints above 150 ms busy per 2 s,
            # which this host's turns do not reach; TURNCOST carries its marks.
            self.assertIn('AFTER [desktop] lease window_ms=', text)
            self.assertIn('AFTER [desktop] turn-due ', text)
            self.assertIn('TURNCOST before ', text)
            self.assertIn('TURNCOST after ', text)
            (ROOT / 'build/codex').mkdir(parents=True, exist_ok=True)
            (ROOT / 'build/codex/fx-turncost-replay.log').write_text(text)
            print(text, end='')


if __name__ == '__main__':
    unittest.main()

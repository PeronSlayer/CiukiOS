#!/usr/bin/env python3
"""fx-dinputdirect: mouse input routed to the full-screen lease holder through
the production i8042 queue and proc/lease_input.c (lease_input_test.c), the
desktop's arming and position hand-back (desktop/v3_test.c lease_route_*),
and USER's dispatch of the routed records (win32/user32/user32_test.c).
Host only. SPDX-License-Identifier: GPL-2.0-only"""
from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/lease-input'


def harness():
    """The i8042 harness, adapted exactly as scripts/test/host_kernel_tests.sh does."""
    source = (ROOT / 'tests/host/i8042_test.c').read_text()
    old = '!strcmp(name, "firmware-queue") && fn && !arg && prio == P_DEVICE'
    assert source.count(old) == 1
    source = source.replace(old, old.replace('P_DEVICE', 'P_INTERACTIVE'))
    source += '''
bool fwinput_pending(void)
{
    return fw_count || fake_fw_state == BIOSVM_DISABLED_BACKEND;
}
uint64_t biosvm_input_reflections(void) { return 0; }
void biosvm_set_input_wait(struct kwait *q) { CHECK(q != 0); }
void biosvm_input_snapshot(struct biosvm_input_diag *out) { memset(out, 0, sizeof(*out)); }
'''
    # fx-scperf round 3: the lease test reads every kernel record, not only
    # the last one (lease_input_test.c lease_test_log).
    log = 'vsnprintf(last_log, sizeof(last_log), fmt, ap);'
    assert source.count(log) == 1
    source = 'void lease_test_log(const char *line);\n' + source.replace(log, log + ' lease_test_log(last_log);')
    # The adapted copy lives in OUT; its relative production includes are
    # resolved from tests/host as in the original.
    (OUT / 'fwqueue_i8042_test.c').write_text(source.replace('#include "../../', '#include "' + str(ROOT) + '/'))


class LeaseInputTests(unittest.TestCase):
    def test_kernel_routing(self):
        OUT.mkdir(parents=True, exist_ok=True)
        harness()
        binary = OUT / 'lease_input_test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                        '-I', str(OUT), '-I', str(ROOT), '-I', str(ROOT / 'tests/host'),
                        str(ROOT / 'tests/host/lease_input_test.c'),
                        str(ROOT / 'tests/host/entropy/unavailable_stub.c'), '-o', str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True,
                                env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('lease input: PASS', result.stdout)
        self.assertIn('lease input: PASS fx-scperf', result.stdout)
        # fx-wormsmouse: SetCursorPos on the route (Worms Armageddon's recentring camera).
        self.assertIn('lease input: PASS fx-wormsmouse loop', result.stdout)
        self.assertIn('lease input: PASS fx-wormsmouse race and call', result.stdout)
        # fx-wormsmouse round 2: the warp's records in fx-sclat's latency split.
        self.assertIn('lease input: PASS fx-sclat', result.stdout)
        self.assertIn('lease input: PASS fx-wormsmouse with fx-sclat', result.stdout)
        # fx-wormsmouse round 3: cursor-delivery statistics only after a successful copy.
        self.assertIn('lease input: PASS fx-wormsmouse round 3 delivery statistics', result.stdout)
        # fx-w32wake round 2: the route's Win32 wake through the production work
        # queue (core/work.c) with its ring forced full.
        self.assertIn('lease input: PASS fx-w32wake round 2 (work ring full', result.stdout)
        # fx-w32wake round 3: the PS/2 interrupt's hand-off (drivers/i8042.c
        # input_irq -> input_work) through the same queue, ring forced full.
        self.assertIn('lease input: PASS fx-w32wake round 3 (PS/2 hand-off with the work ring full', result.stdout)
        # fx-hlmenu4 round 4 (review F2): a tablet's motion during the route ends the route's position.
        self.assertIn('lease input: PASS fx-hlmenu4 round 4 absolute pointer', result.stdout)
        self.assertIn('lease input: PASS fx-hlmenu5 geometry', result.stdout)
        self.assertIn('lease input: PASS fx-cursorshm publication', result.stdout)
        self.assertIn(', 0 failures', result.stdout)

    def test_desktop_lease_turn(self):
        """fx-scperf: the production frame/receive stages and main loop skip
        drawing and quiet-client reads during a raw lease. The skip and its
        record are also exercised by desktop/v3_test.c."""
        source = (ROOT / 'apps/desktop/desktop.c').read_text()
        # The production turn stages are shared with the host turn replay.
        # Check their complete admission and their use by the actual loop.
        start = source.index('static int desktop_turn_frame(')
        frame = source[start:source.index('\n}', start)]
        self.assertIn('int lease_frame=!gate && (d->v3_lease_state==1 && !d->v3_lease_composed);', frame)
        self.assertIn('*ready=!lease_frame && (gate || desk_frame_due(d,monotonic()));', frame)
        self.assertIn('int redraw=*ready ? desk_redraw(d) : -1;', frame)
        self.assertIn('desk_lease_turns.renders_skipped++; desk_lease_frame_skipped(d);', frame)
        self.assertIn('if (!gate) desktop_watchdog_frame(d,presents_before,lease_frame ? 0 : redraw);', frame)
        self.assertTrue('int redraw=desktop_turn_frame(d,gate,&render_ready);' in source,
                        'main must dispatch the production frame stage')
        start = source.index('static void desktop_receive_clients(')
        ipc = source[start:source.index('\n}', start)]
        quiet = 'int quiet=!gate && (d->v3_lease_state==1 && !d->v3_lease_composed) && rx_polled_valid;'
        self.assertEqual(source.count(quiet), 1)
        self.assertIn(quiet, ipc)
        self.assertIn('desk_receive_skip(d,i,rx_polled_ns)', ipc)
        self.assertIn('rx_polled_fd[i]==d->clients[i].channel', ipc)
        self.assertIn('desk_receive_turn(d,i,desktop_receive);', ipc)
        self.assertIn('rx_polled_valid=0;', ipc)
        self.assertTrue('desktop_receive_clients(d,gate);' in source,
                        'main must dispatch the production receive stage')
        # The poll's result: a channel without input or hang-up is quiet; the
        # proof time is the time before the poll (it was already empty then).
        poll = source[source.index('/* fx-scperf round 3: which clients this poll found quiet'):]
        poll = poll[:poll.index('if (!gate && desk_serialkeys_service)')]
        self.assertIn('!(fds[k].revents&(POLLIN|POLLHUP|POLLERR|POLLNVAL))', poll)
        self.assertIn('rx_polled_ns=sleep_now; rx_polled_valid=1;', poll)
        self.assertLess(source.index('if (ready<0) {'), source.index('rx_polled_ns=sleep_now; rx_polled_valid=1;'))
        # User32 reads without a capture only through the cover-only descriptor.
        user = (ROOT / 'sdk/win32/user32/desktop.c').read_text()
        self.assertIn('int fd = taken ? CIUKI_INPUT_LEASE_FD : CIUKI_INPUT_LEASE_COVER_FD;', user)
        kernel = (ROOT / 'src/kernel/proc/syscalls_desktop.c').read_text()
        self.assertIn('if ((int32_t)tf->ebx == CIUKI_INPUT_LEASE_COVER_FD)', kernel)


if __name__ == '__main__':
    unittest.main()

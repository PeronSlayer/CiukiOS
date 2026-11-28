#!/usr/bin/env python3
"""fx-pollherd round 2: the input poll's wake latency after the i8042
interrupt with the device worker busy, on the production work queue
(core/work.c), waits and timers (core/sync.c) and poll heads
(ciuki/pollwait.h): before fx-pollherd (kwait_wake_irq on the shared
queue), round 1 (the device class walk on a worker latch) and round 2 (the
input queue's own head walked in the decoder's turn). The harness asserts
that round 2 wakes the poll in the decoder's own turn and is never later
than round 1 or before; docs/validation/fx-pollherd.md records the figures.
Host only. SPDX-License-Identifier: GPL-2.0-only"""
from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/pollherd'


class PollherdLatencyTests(unittest.TestCase):
    def test_input_wake_under_busy_worker(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'latency'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                        '-I', str(ROOT / 'tests/host'), str(ROOT / 'tests/host/pollherd_latency_test.c'),
                        '-o', str(binary)], check=True)
        run = subprocess.run([str(binary)], capture_output=True, text=True,
                             env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
        print(run.stdout, end='')
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('PASS fx-pollherd input latency:', run.stdout)
        # The busiest case: before needs one ring continuation per visited
        # waiter; round 2 needs no turn after the decoder's.
        self.assertIn('full ring (64) + 2 latches of 100 us, 24 pollers: decoder turn=6;', run.stdout)
        self.assertIn('round1 turns=12 us=1068 round2 turns=6 us=522', run.stdout)


if __name__ == '__main__':
    unittest.main()

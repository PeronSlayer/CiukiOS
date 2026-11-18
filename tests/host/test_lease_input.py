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


if __name__ == '__main__':
    unittest.main()

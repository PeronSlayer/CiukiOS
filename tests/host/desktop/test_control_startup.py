"""fx-animfluid round 4: the Control Panel's deferred start (control_startup_test.c).

The Home page's first frame is built and painted without one host read and
without one icon file read; the loads then run one a step and the finished
window equals a complete start. CIUKI_RECORD_CONTROL_STARTUP=1 pins the two
review frames (first frame, filled frame) after they have been viewed."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location('cp_startup_harness', ROOT / 'tests/host/desktop/test_control_completion.py')
harness = importlib.util.module_from_spec(spec)
spec.loader.exec_module(harness)


class ControlStartupTests(unittest.TestCase):
    def test_deferred_home_start(self):
        harness.RECORD = os.environ.get('CIUKI_RECORD_CONTROL_STARTUP') == '1'
        try:
            harness.ControlCompletionTests().harness('startup', 'tests/host/desktop/control_startup_test.c')
        finally:
            harness.RECORD = False


if __name__ == '__main__':
    unittest.main()

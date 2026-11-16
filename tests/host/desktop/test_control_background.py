"""fx-cpia3 Background mappings and persistence, including the desktop worker."""
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location('background_harness', ROOT / 'tests/host/desktop/test_control_completion.py')
HARNESS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(HARNESS)
class BackgroundTests(unittest.TestCase):
    def test_background(self):
        HARNESS.ControlCompletionTests().harness('background', 'tests/host/desktop/control_background_test.c',
                                               ['apps/desktop/wallpaper_io.c'])
if __name__ == '__main__':
    unittest.main()

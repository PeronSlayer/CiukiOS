"""fx-cpfunc: production applet Apply/Cancel/durable-write/reopen contracts."""
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import unittest

HERE = Path(__file__).resolve().parent
SPEC = importlib.util.spec_from_file_location("cp_preferences_harness", HERE / "test_control_completion.py")
HARNESS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(HARNESS)


class ControlPreferencesTests(unittest.TestCase):
    def test_preferences(self):
        HARNESS.ControlCompletionTests().harness(
            "preferences", "tests/host/desktop/control_preferences_test.c")


if __name__ == "__main__":
    unittest.main()

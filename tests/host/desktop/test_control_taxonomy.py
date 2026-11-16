"""fx-cpia: actual panel events and reproducible bilingual setting index."""
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[3]
spec=importlib.util.spec_from_file_location('cp_taxonomy_harness',ROOT/'tests/host/desktop/test_control_completion.py')
harness=importlib.util.module_from_spec(spec)
spec.loader.exec_module(harness)
class TaxonomyTests(unittest.TestCase):
    def test_navigation_and_transactions(self):
        harness.ControlCompletionTests().harness('taxonomy','tests/host/desktop/control_taxonomy_test.c')
    def test_search_index(self):
        subprocess.run(['python3','-B','apps/control/setting_search.py','--check'],cwd=ROOT,check=True)
if __name__=='__main__':
    unittest.main()

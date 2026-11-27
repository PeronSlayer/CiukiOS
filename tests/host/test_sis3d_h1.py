"""SiS H1 uses the unified production GL family harness.

UBSan default. CIUKI_DISPLAY_ASAN=1 adds ASan/LSan without altering options.
Run separately from other host suites.
"""
from pathlib import Path
import sys
import unittest
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
from tests.host.win32.gl.test_gl import Sis300GLTests as SisH1Tests

if __name__=='__main__':unittest.main()

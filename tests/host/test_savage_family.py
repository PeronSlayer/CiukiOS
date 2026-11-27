"""All 23 upstream Savage IDs, output/depth combinations and runtime ownership."""
from pathlib import Path
import subprocess,unittest,os
ROOT=Path(__file__).resolve().parents[2]
class SavageFamilyTests(unittest.TestCase):
    def test_family_registers(self):
        subprocess.run(['python3','-B',str(ROOT/'tests/host/test_savage_ddx.py'),
                        *([] if os.environ.get('CIUKI_DISPLAY_ASAN') else ['--ubsan'])],check=True)
if __name__=='__main__':unittest.main()

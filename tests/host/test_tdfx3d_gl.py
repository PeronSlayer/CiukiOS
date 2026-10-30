"""H1 workload through real GL/GDI/copied wire and the 3dfx fake engine.

No game payloads. Uses the GL suite's unchanged ASan/UBSan/leak settings.
"""
import unittest
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tests.host.win32.gl.test_gl import TdfxGLTests

if __name__ == '__main__':
    unittest.main()

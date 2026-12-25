"""Production NV03 registry/marker/mode glue over the complete upstream DDX."""
from pathlib import Path
import subprocess
import unittest
import test_riva_ddx as ddx

ROOT=Path(__file__).resolve().parents[2]

class Riva128(unittest.TestCase):
    def test_adapter(self):
        helper=ddx.RivaDdx()
        helper.setUpClass()
        try:
            objects,out,_=helper.build()
            binary=out/'owner'
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-O1','-g','-Wall','-Wextra','-Werror',
                '-Wno-unused-function','-Wno-unused-parameter',*ddx.SAN,'-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT),'-I',str(ROOT/'sdk/utah-historical'),
                str(ROOT/'tests/host/riva128_adapter_test.c'),str(ROOT/'src/kernel/drivers/video/drm/drm.c'),
                str(ROOT/'src/kernel/drivers/video/render3d.c'),str(ROOT/'sdk/utah-historical/riva_client.c'),str(ROOT/'sdk/utah-historical/riva_wire.c'),str(ROOT/'src/kernel/drivers/video/riva128/engine.c'),
                *(str(ROOT/'src/kernel/drivers/video/riva128'/n) for n in ('nv3_3d_owner.c','nv3_3d_verify.c','nv3_3d_exec.c')),
                str(ROOT/'src/kernel/drivers/video/swdib.c'),str(ROOT/'tests/host/display_driver_stubs.c'),
                *map(str,objects),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)
        finally:
            helper.tearDownClass()

if __name__=='__main__':
    unittest.main()

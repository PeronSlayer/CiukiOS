"""Production Cirrus DDX owner, leases, fallback and display transactions."""
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tests/host'))
from test_cirrus_ddx import RECIPE,DDX,SAN,run
class CirrusDriver(unittest.TestCase):
    def test_scenarios(self):
        folder=ROOT/'build/host';folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cirrus-owner-',dir=folder) as temp:
            out=Path(temp);objects=[]
            for i,source in enumerate(RECIPE['sources']()):
                obj=out/f'{i}.o'
                run(['clang','-std=gnu99','-O1','-g','-w',*RECIPE['includes'](False),'-DHAVE_CONFIG_H',
                     '-DHAVE_XORG_CONFIG_H','-fsanitize=address','-c',source,'-o',obj]);objects.append(obj)
            binary=out/'owner'
            video=ROOT/'src/kernel/drivers/video'
            run(['clang','-std=c17','-D_DEFAULT_SOURCE','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function',
                 '-Wno-unused-parameter',*SAN,'-DCIRRUS_HOST','-I',ROOT/'src/kernel/include','-I',DDX/'ciuki',
                 ROOT/'tests/host/cirrus_driver_test.c',video/'cirrus/driver.c',video/'cirrus/ddx.c',video/'registry.c',
                 ROOT/'tests/host/display_driver_stubs.c',*objects,'-o',binary])
            for scenario in ('identity','stub_bar','module_exit','activation16','activation24','boot24','previous_attempt','claim_tail','map_regs',
                             'refused_frame','mode_provider','mode_cache','hang','laguna_cursor_hang'):
                with self.subTest(scenario=scenario):run([binary,scenario],timeout=30)
    def test_target_glue(self):
        build=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        with tempfile.TemporaryDirectory(prefix='cirrus-target-',dir=ROOT/'build/host') as t:
            for name in ('driver','ddx'):
                run(['clang',*build['CFLAGS'],'-I',ROOT/'src/kernel/include','-c',
                     ROOT/f'src/kernel/drivers/video/cirrus/{name}.c','-o',Path(t)/f'{name}.o'])
if __name__=='__main__':unittest.main()

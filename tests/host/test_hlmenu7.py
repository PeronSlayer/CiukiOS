"""Boot 174 work/format/first-show regressions on production USER and GDI."""
import os
from pathlib import Path
import subprocess
import unittest
from tests.host.test_hlmenu5 import old_sources, user_env, no_core
from tests.host.win32.user32.test_user32 import build_fixture

ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/host/hlmenu7'
BASE='b04d3d76f'


def instrument_dib(source, target):
    text=source.read_text()
    marker='for (int x = left; x < right; x++, dp += db) {'
    assert marker in text
    text=text.replace('#include "internal.h"','#include "'+str(ROOT/'sdk/win32/gdi32/internal.h')+'"')
    text='#include <stdint.h>\nextern uint64_t hm7_scalar;\n'+text.replace(marker,marker+'\n    hm7_scalar++;')
    target.parent.mkdir(parents=True,exist_ok=True)
    target.write_text(text)
    return target


class Hlmenu7Tests(unittest.TestCase):
    def test_round2(self):
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        for label in ('review','fixed'):
            old=old_sources(tuple('sdk/win32/user32/'+s for s in
                ('desktop.c','display.c','paint.c','windows.c')), 'a9e936758') if label=='review' else {}
            binary=build_fixture(OUT/('r2-'+label),substitute=old,
                extra_sources=(ROOT/'tests/host/win32/user32/hlmenu7_work.c',),
                extra_flags=('-DHLMENU7_WORK',),extra_libraries=(
                    '-Wl,--wrap=gdi_dib_copy_rect','-Wl,--wrap=w32_gdi_copy_surface',
                    '-Wl,--wrap=w32_gdi_move_surface','-Wl,--wrap=gdi_resident_copy_written'))
            for case in ('deadline','lease-progress','scrollwindow','scrolldc','resize','restore'):
                with self.subTest(revision=label,case=case):
                    result=subprocess.run([binary],env=dict(user_env(),CIUKI_HLMENU7_ONLY='r2-'+case),
                        capture_output=True,text=True,timeout=180,preexec_fn=no_core)
                    output=result.stdout+result.stderr
                    (OUT/('r2-'+label+'-'+case+'.log')).write_text(output)
                    print('\n'.join(line for line in output.splitlines() if line.startswith(
                        ('TRACE fx-hlmenu7','PASS fx-hlmenu7','USER CHECK'))),flush=True)
                    if label=='review' and case!='scrolldc':
                        self.assertNotEqual(result.returncode,0,output)
                        self.assertIn('USER CHECK',output)
                        if case=='lease-progress':
                            self.assertIn('u32_paint_hold_due()==1',output)
                        print('PASS fx-hlmenu7 a9e936758 rejected '+case,flush=True)
                    else:
                        self.assertEqual(result.returncode,0,output)
                        self.assertIn('PASS fx-hlmenu7 r2',output)

    def test_boot174(self):
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        for label in ('base','fixed'):
            old=old_sources(('sdk/win32/user32/display.c','sdk/win32/user32/paint.c',
                             'sdk/win32/user32/windows.c','sdk/win32/user32/gdi_bridge.c','sdk/win32/gdi32/dib.c',
                             'sdk/win32/gdi32/objects.c'),BASE) if label=='base' else {}
            dib=ROOT/'sdk/win32/gdi32/dib.c'
            old[dib]=instrument_dib(old.get(dib,dib),OUT/label/'dib.c')
            binary=build_fixture(OUT/label,substitute=old,
                extra_sources=(ROOT/'tests/host/win32/user32/hlmenu7_work.c',),
                extra_flags=('-DHLMENU7_WORK',),extra_libraries=(
                    '-Wl,--wrap=gdi_dib_copy_rect','-Wl,--wrap=w32_gdi_copy_surface',
                    '-Wl,--wrap=w32_gdi_move_surface','-Wl,--wrap=gdi_resident_copy_written'))
            for case in ('clip','page-native','page-primary','first-show','first-show-lazy','resident95-native','dib','adjacent','formats-hidden'):
                with self.subTest(revision=label,case=case):
                    result=subprocess.run([binary],env=dict(user_env(),CIUKI_HLMENU7_ONLY=case),
                        capture_output=True,text=True,timeout=180,preexec_fn=no_core)
                    output=result.stdout+result.stderr
                    (OUT/(label+'-'+case+'.log')).write_text(output)
                    print('\n'.join(line for line in output.splitlines() if line.startswith(('TRACE fx-hlmenu7','PASS fx-hlmenu7','USER CHECK'))),flush=True)
                    if label=='base' and case not in ('resident95-native','dib'):
                        self.assertNotEqual(result.returncode,0,output)
                        self.assertIn('USER CHECK',output)
                        print('PASS fx-hlmenu7 '+BASE+' rejected '+case,flush=True)
                    else:
                        self.assertEqual(result.returncode,0,output)
                        self.assertIn('PASS fx-hlmenu7',output)


if __name__=='__main__':
    unittest.main()

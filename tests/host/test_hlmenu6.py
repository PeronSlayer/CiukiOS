"""Boot 167 numeric replays; production USER/GDI and desktop, no private data."""
import os
from pathlib import Path
import subprocess
import unittest
from tests.host.test_hlmenu5 import old_sources, old_gdi_sources, user_env, no_core

ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/host/hlmenu6'
BASE='ce92d3f41'
ROUND2_BASE='73788b07c'
ROUND3_BASE='abd0029ca'
ROUND4_BASE='f8c8f223b'
ROUND5_BASE='ff7d01b5e'
ROUND6_BASE='20c09be71'
ROUND7_BASE='463d1ba1c'
ROUND8_BASE='180a7edb2'
ROUND9_BASE='7fd3a3e6e'


def measured_display(path,tag):
    """Count actual visibility-loop iterations, without replacing its logic."""
    text=path.read_text()
    begin=text.index('static void visible_area(')
    end=text.index('\n}',begin)
    body=text[begin:end]
    needle='struct u32_window *q = &u32_windows[j];'
    assert body.count(needle)==1
    body=body.replace(needle,'hm6_visibility_visits++;\n    '+needle)
    text=text[:begin]+body+text[end:]
    text='unsigned long hm6_visibility_visits;\n'+text
    target=OUT/(tag+'-measured-display.c');target.parent.mkdir(parents=True,exist_ok=True)
    # Keep the substituted source's relative internal include.
    text=text.replace('#include "internal.h"','#include "'+str(ROOT/'sdk/win32/user32/internal.h')+'"')
    target.write_text(text)
    return target


class Hlmenu6Tests(unittest.TestCase):
    def test_round11_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'round11-user')
        base=build_fixture(OUT/'round11-user-base',substitute=old_sources(
            ('sdk/win32/user32/paint.c',),'504e2da20'))
        for transport in ('ram','native','primary'):
            for scenario in (s+h for s in ('parent-paint','child-frame','top-frame','parent-open')
                             for h in ('','-handoff')):
                case=scenario+'-'+transport
                with self.subTest(case=case):
                    env=dict(user_env(),CIUKI_HLMENU6_ONLY='r11-'+case)
                    for label,binary in (('fixed',fixed),('base',base)):
                        result=subprocess.run([binary],env=env,capture_output=True,text=True,
                                              timeout=60,preexec_fn=no_core)
                        (OUT/('round11-'+label+'-'+case+'.log')).write_text(result.stdout+result.stderr)
                        if label=='base' and not scenario.startswith('top-frame'):
                            self.assertNotEqual(result.returncode,0,result.stdout+result.stderr)
                            self.assertIn('USER CHECK',result.stdout+result.stderr)
                            print('PASS fx-hlmenu6 r11 504e2da20 rejected '+case,flush=True)
                        else:
                            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                            self.assertIn('PASS fx-hlmenu6 r11',result.stdout)
                            print('PASS fx-hlmenu6 r11 '+label+' '+case,flush=True)

    def test_round9_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        source=ROOT/'sdk/win32/user32/display.c'
        fixed=build_fixture(OUT/'round9-user',substitute={source:measured_display(source,'r9-fixed')})
        # Compile the complete immutable parent GDI with its own private
        # layouts. Keep current test-only exports/glyphs out of production.
        old=old_gdi_sources(ROUND9_BASE)
        old.update(old_sources(('sdk/win32/user32/gdi_bridge.c',
                                'tests/host/win32/user32/gdi_host.c'),ROUND9_BASE))
        host=old[ROOT/'tests/host/win32/user32/gdi_host.c']
        host.write_text(host.read_text()+'\n#define USER32_GDI_TEST_THREADS_EXIST\n#include "'+str(
            ROOT/'tests/host/win32/user32/gdi_test_hooks.h')+'"\n')
        old[source]=measured_display(source,'r9-base')
        base=build_fixture(OUT/'round9-user-base',substitute=old)
        cases=[scenario+'-native' for scenario in
               ('partial-fill','partial-copy','partial-fill-handoff','partial-copy-handoff')]
        cases += [path+handoff+'-'+transport for transport in ('ram','native','primary')
                  for path in ('null','line','text','colors') for handoff in ('','-handoff')]
        cases += ['generated-'+transport for transport in ('ram','native','primary')]
        for case in cases:
            with self.subTest(case=case):
                env=dict(user_env(),CIUKI_HLMENU6_ONLY='r9-'+case)
                result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=360)
                (OUT/('round9-user-'+case+'.log')).write_text(result.stdout+result.stderr)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print('\n'.join(line for line in result.stdout.splitlines()
                                if line.startswith(('TRACE fx-','PASS '))),flush=True)
                rejected=subprocess.run([base],env=env,capture_output=True,text=True,
                                        timeout=360,preexec_fn=no_core)
                (OUT/('round9-base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                print('PASS fx-hlmenu6 r9 '+ROUND9_BASE+' rejected USER '+case,flush=True)

        # Alternate order to distribute host noise over both revisions.
        import re
        import statistics
        samples={'base':[],'fixed':[]}
        for repetition in range(20):
            for label,binary in ((('base',base),('fixed',fixed)) if repetition%2==0 else
                                 (('fixed',fixed),('base',base))):
                result=subprocess.run([binary],env=dict(user_env(),CIUKI_HLMENU6_ONLY='bench'),
                                      capture_output=True,text=True,timeout=180)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                (OUT/f'round9-bench-{label}-{repetition}.log').write_text(result.stdout+result.stderr)
                match=re.search(r'page first_us=(\d+) repaint_us=(\d+)',result.stdout)
                self.assertIsNotNone(match,result.stdout)
                samples[label].append(tuple(map(int,match.groups())))
        import json
        (OUT/'round9-bench.json').write_text(json.dumps(samples,indent=2)+'\n')
        for label,rows in samples.items():
            print('TRACE fx-hlmenu6 r9 benchmark '+label+' runs='+str(len(rows))+
                  ' median_first_us='+str(statistics.median(r[0] for r in rows))+
                  ' median_repaint_us='+str(statistics.median(r[1] for r in rows)),flush=True)

    def test_round8_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'round8-user')
        base=build_fixture(OUT/'round8-user-base',substitute=old_sources(
            ('sdk/win32/user32/gdi_bridge.c','sdk/win32/user32/paint.c',
             'sdk/win32/user32/classic.c'),ROUND8_BASE))
        for transport in ('ram','native','primary'):
            for scenario in ('scrollbar','ncpaint','scrollbar-handoff','ncpaint-handoff','generated'):
                case=scenario+'-'+transport
                with self.subTest(case=case):
                    env=dict(user_env(),CIUKI_HLMENU6_ONLY='r8-'+case)
                    result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=360)
                    (OUT/('round8-user-'+case+'.log')).write_text(result.stdout+result.stderr)
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                    print('\n'.join(line for line in result.stdout.splitlines()
                                    if line.startswith(('TRACE fx-','PASS '))),flush=True)
                    rejected=subprocess.run([base],env=env,capture_output=True,text=True,
                                            timeout=360,preexec_fn=no_core)
                    (OUT/('round8-base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                    self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                    self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                    self.assertIn('path=scrollbar' if scenario=='generated'
                                  else 'path='+scenario.split('-')[0],rejected.stdout)
                    print('PASS fx-hlmenu6 r8 '+ROUND8_BASE+' rejected USER '+case,flush=True)

    def test_round7_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'round7-user')
        base=build_fixture(OUT/'round7-user-base',substitute=old_sources(
            ('sdk/win32/user32/display.c','sdk/win32/user32/paint.c'),ROUND7_BASE))
        for transport in ('ram','native','primary'):
            for scenario in ('race','retained','race-handoff','retained-handoff',
                             'compose-race','generated-race','generated-retained','generated-compose-race',
                             *(('rollback',) if transport=='ram' else ())):
                case=scenario+'-'+transport
                with self.subTest(case=case):
                    env=dict(user_env(),CIUKI_HLMENU6_ONLY='r7-'+case)
                    result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=360)
                    (OUT/('round7-user-'+case+'.log')).write_text(result.stdout+result.stderr)
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                    print('\n'.join(line for line in result.stdout.splitlines()
                                    if line.startswith(('TRACE fx-','PASS '))),flush=True)
                    rejected=subprocess.run([base],env=env,capture_output=True,text=True,
                                            timeout=360,preexec_fn=no_core)
                    (OUT/('round7-base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                    self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                    self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                    print('PASS fx-hlmenu6 r7 '+ROUND7_BASE+' rejected USER '+case,flush=True)

    def test_round6_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'round6-user')
        base=build_fixture(OUT/'round6-user-base',substitute=old_sources(
            ('sdk/win32/user32/display.c','sdk/win32/user32/paint.c'),ROUND6_BASE))
        for case in ('held-ram','held-native','held-primary','allocation','regrant',
                     'harvest-native','harvest-primary',
                     'generated-handoff-native','generated-handoff-primary',
                     'generated-ram','generated-native','generated-primary'):
            with self.subTest(case=case):
                env=dict(user_env(),CIUKI_HLMENU6_ONLY='r6-'+case)
                result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=360)
                (OUT/('round6-user-'+case+'.log')).write_text(result.stdout+result.stderr)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print('\n'.join(line for line in result.stdout.splitlines()
                                if line.startswith(('TRACE fx-','PASS '))),flush=True)
                rejected=subprocess.run([base],env=env,capture_output=True,text=True,
                                        timeout=360,preexec_fn=no_core)
                (OUT/('round6-base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                print('PASS fx-hlmenu6 r6 '+ROUND6_BASE+' rejected USER '+case,flush=True)

    def test_round5_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'round5-user')
        old=old_sources(
            ('sdk/win32/user32/display.c','sdk/win32/user32/paint.c',
             'sdk/win32/user32/desktop.c','sdk/win32/gdi32/resident.c'),ROUND5_BASE)
        # This comparison isolates the old resident behavior. Round 9 added
        # a private status out-parameter; the old API reported only success.
        # Preserve its body and legacy reporting for the current callers.
        resident=old[ROOT/'sdk/win32/gdi32/resident.c']
        with resident.open('a') as source:
            source.write('\n#include "'+str(ROOT/'sdk/win32/gdi32/paint.h')+'"\n')
            source.write('''
int gdi_resident_copy_written(struct w32_dib *d, const RECT *r,
    const struct w32_dib *s, POINT p, int *stored) {
  int result=gdi_resident_copy(d,r,s,p);
  if (stored) *stored=result>0;
  return result;
}
/* Link-only adaptation: the old engine always synchronizes destination
 * contents; preserve that behavior rather than adding the new shortcut. */
int gdi_resident_overwrite(const struct w32_dib *s) {
  return gdi_resident_read(s);
}
/* This comparison replaces only resident.c. Its historical engine
 * predates the optional GDI paint observer and emits no markers. */
#include <ciuki/abi.h>
struct ciuki_w32_paint_call gdi_paint;
struct gdi_paint_interval gdi_interval;
void gdi_paint_begin(unsigned k) { (void)k; }
void gdi_paint_source(struct dc *d) { (void)d; }
void gdi_paint_bitmap(const struct bitmap *b,const struct w32_dib *s,int get) {
  (void)b;(void)s;(void)get;
}
void gdi_paint_surface(const struct w32_dib *a,const struct w32_dib *b,RECT r) {
  (void)a;(void)b;(void)r;
}
void gdi_paint_raster(struct dc *d,RECT r,struct dc *s,const struct w32_dib *b,
                      int w,int h,DWORD rop,HBRUSH brush) {
  (void)d;(void)r;(void)s;(void)b;(void)w;(void)h;(void)rop;(void)brush;
}
''')
        base=build_fixture(OUT/'round5-user-base',substitute=old)
        for case in ('desktop-primary','desktop-native','desktop-ram','desktop-primary-stopped',
                     'compose-primary','compose-native',
                     'primary-copy','primary-readback','hidden-primary','scroll-primary','resize-primary','destroy-primary','retire-idle-ram','alloc-ram','legacy-ram',
                     *('generated-'+transport+'-'+str(phase)
                       for transport in ('primary','ram','native') for phase in range(3))):
            with self.subTest(case=case):
                env=dict(user_env(),CIUKI_HLMENU6_ONLY='r5-'+case)
                result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=360)
                (OUT/('round5-user-'+case+'.log')).write_text(result.stdout+result.stderr)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print('\n'.join(line for line in result.stdout.splitlines()
                                if line.startswith(('TRACE fx-','PASS '))),flush=True)
                if case in ('alloc-ram','legacy-ram'):
                    print('PASS fx-hlmenu6 r5 new private backing contract '+case,flush=True)
                    continue
                rejected=subprocess.run([base],env=env,capture_output=True,text=True,timeout=360,preexec_fn=no_core)
                (OUT/('round5-base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                if case in ('destroy-primary','retire-idle-ram'):
                    self.assertEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                    print('PASS fx-hlmenu6 r5 existing contract '+case+' also passes '+ROUND5_BASE,flush=True)
                    continue
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                print('PASS fx-hlmenu6 r5 '+ROUND5_BASE+' rejected USER '+case,flush=True)

    def test_round4_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'round4-user')
        base=build_fixture(OUT/'round4-user-base',substitute=old_sources(
            ('sdk/win32/user32/paint.c','sdk/win32/user32/display.c'),ROUND4_BASE))
        for case in ('primary','trees','trees-native','trees-refused','activation',
                     'generated-ram','generated-native','generated-refused',
                     'children-generated-native','children-generated-refused'):
            with self.subTest(case=case):
                env=dict(user_env(),CIUKI_HLMENU6_ONLY='r4-'+case)
                result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=360)
                (OUT/('round4-user-'+case+'.log')).write_text(result.stdout+result.stderr)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print('\n'.join(line for line in result.stdout.splitlines()
                                if line.startswith(('TRACE fx-','PASS '))),flush=True)
                rejected=subprocess.run([base],env=env,capture_output=True,text=True,timeout=360,preexec_fn=no_core)
                (OUT/('round4-base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                if case.startswith('children-'):
                    self.assertEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                    print('PASS fx-hlmenu6 r4 existing child schedules also pass '+ROUND4_BASE+' '+case,flush=True)
                    continue
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                print('PASS fx-hlmenu6 r4 '+ROUND4_BASE+' rejected USER '+case,flush=True)

    def test_round3_desktop(self):
        from tests.host.desktop.test_v3 import build_fixture
        env=dict(os.environ)
        fixed=build_fixture(OUT/'round3-desktop',env)
        base=build_fixture(OUT/'round3-desktop-base',env,substitute=old_sources(
            ('apps/desktop/client.c',),ROUND3_BASE))
        for case in ('pointer-foreground','pointer-foreground-ordinary',
                     'pointer-foreground-minimize','pointer-foreground-ordinary-minimize'):
            with self.subTest(case=case):
                result=subprocess.run([fixed,'--hlmenu6-r2-only',case],env=env,capture_output=True,text=True,timeout=60)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print(result.stdout,end='',flush=True)
                rejected=subprocess.run([base,'--hlmenu6-r2-only',case],env=env,capture_output=True,text=True,
                                        timeout=60,preexec_fn=no_core)
                (OUT/('round3-base-desktop-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('Assertion',rejected.stderr)
                print('PASS fx-hlmenu6 r3 '+ROUND3_BASE+' rejected desktop '+case,flush=True)

    def test_round3_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'round3-user')
        base=build_fixture(OUT/'round3-user-base',substitute=old_sources(
            ('sdk/win32/user32/paint.c','sdk/win32/user32/windows.c','sdk/win32/user32/runtime.c',
             'sdk/win32/user32/display.c'),ROUND3_BASE))
        for case in ('child-progress','hidden-deadline','reset-replaced','generated'):
            with self.subTest(case=case):
                env=dict(user_env(),CIUKI_HLMENU6_ONLY='r3-'+case)
                result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=360)
                (OUT/('round3-user-'+case+'.log')).write_text(result.stdout+result.stderr)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print('\n'.join(line for line in result.stdout.splitlines()
                                if case!='generated' or line.startswith(('TRACE fx-','PASS '))),flush=True)
                rejected=subprocess.run([base],env=env,capture_output=True,text=True,timeout=360,preexec_fn=no_core)
                (OUT/('round3-base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                print('PASS fx-hlmenu6 r3 '+ROUND3_BASE+' rejected USER '+case,flush=True)

    def test_round2_desktop(self):
        from tests.host.desktop.test_v3 import build_fixture
        env=dict(os.environ)
        fixed=build_fixture(OUT/'round2-desktop',env)
        base=build_fixture(OUT/'round2-desktop-base',env,substitute=old_sources(
            ('apps/desktop/client.c','apps/desktop/input.c'),ROUND2_BASE))
        for case in ('restore-intent','pointer-helper','pointer-ordinary'):
            with self.subTest(case=case):
                result=subprocess.run([fixed,'--hlmenu6-r2-only',case],env=env,capture_output=True,text=True,timeout=60)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print(result.stdout,end='',flush=True)
                rejected=subprocess.run([base,'--hlmenu6-r2-only',case],env=env,capture_output=True,text=True,
                                        timeout=60,preexec_fn=no_core)
                (OUT/('round2-base-desktop-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('Assertion',rejected.stderr)
                print('PASS fx-hlmenu6 r2 '+ROUND2_BASE+' rejected desktop '+case,flush=True)

    def test_round2_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'round2-user')
        base=build_fixture(OUT/'round2-user-base',substitute=old_sources(
            ('sdk/win32/user32/paint.c','sdk/win32/user32/display.c'),ROUND2_BASE))
        for case in ('reset-refused','paint-sibling','paint-sibling-same','paint-sibling-open','paint-sibling-native'):
            with self.subTest(case=case):
                env=dict(user_env(),CIUKI_HLMENU6_ONLY='r2-'+case)
                result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=180)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print(result.stdout,end='',flush=True)
                rejected=subprocess.run([base],env=env,capture_output=True,text=True,timeout=180,preexec_fn=no_core)
                (OUT/('round2-base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                print('PASS fx-hlmenu6 r2 '+ROUND2_BASE+' rejected USER '+case,flush=True)

    def test_desktop(self):
        from tests.host.desktop.test_v3 import build_fixture
        env=dict(os.environ)
        fixed=build_fixture(OUT/'desktop',env)
        base=build_fixture(OUT/'desktop-base',env,substitute=old_sources(
            ('apps/desktop/client.c','apps/desktop/input.c'),BASE))
        for case in ('input','restore'):
            with self.subTest(case=case):
                result=subprocess.run([fixed,'--hlmenu6-only',case],env=env,capture_output=True,text=True,timeout=60)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print(result.stdout,end='',flush=True)
                rejected=subprocess.run([base,'--hlmenu6-only',case],env=env,capture_output=True,text=True,
                                        timeout=60,preexec_fn=no_core)
                (OUT/('base-desktop-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('Assertion',rejected.stderr)
                print('\n'.join(line for line in rejected.stdout.splitlines() if 'TRACE fx-hlmenu6' in line),flush=True)
                print('PASS fx-hlmenu6 base rejected desktop '+case,flush=True)

    def test_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        source=ROOT/'sdk/win32/user32/display.c'
        fixed=build_fixture(OUT/'user',substitute={source:measured_display(source,'fixed')})
        old=old_sources(('sdk/win32/user32/input.c','sdk/win32/user32/paint.c','sdk/win32/user32/display.c'),BASE)
        old[source]=measured_display(old[source],'base')
        base=build_fixture(OUT/'user-base',substitute=old)
        for case in ('input','paint','paint-long','paint-native','paint-native-refused','modes','bench'):
            with self.subTest(case=case):
                env=dict(user_env(),CIUKI_HLMENU6_ONLY=case)
                result=subprocess.run([fixed],env=env,capture_output=True,text=True,timeout=180)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print(result.stdout,end='',flush=True)
                rejected=subprocess.run([base],env=env,capture_output=True,text=True,timeout=180,preexec_fn=no_core)
                (OUT/('base-user-'+case+'.log')).write_text(rejected.stdout+rejected.stderr)
                if case=='bench':
                    print('\n'.join(line for line in rejected.stdout.splitlines() if 'TRACE fx-hlmenu6' in line),flush=True)
                self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
                self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                print('PASS fx-hlmenu6 base rejected USER '+case,flush=True)


if __name__=='__main__':
    unittest.main()

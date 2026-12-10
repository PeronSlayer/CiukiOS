"""Display continuity on production code; no VM or image build.

Sandbox family runs set CIUKI_SKIP_H1=1 and CIUKI_DDX_NATIVE_ONLY=1; the lead
can omit them to run the original family gates including their i386 checks.
"""
import os
from pathlib import Path
import resource
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/modeseam'
PARENT_REV = '9f622ae7f'  # fx-modeseam directive base; stable after integration
CASES = ('launch', 'menu-game', 'game-menu', 'exit', 'direct', 'grace', 'grow')


def no_core():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def parent_fixture():
    OUT.mkdir(parents=True,exist_ok=True)
    for name in ('display.c','display_present.c'):
        data=subprocess.check_output(['git','show',PARENT_REV+':src/kernel/core/'+name],cwd=ROOT,text=True)
        (OUT/('parent-'+name)).write_text(data)
    fixture=(ROOT/'tests/host/display_test.c').read_text()
    fixture=fixture.replace('"../../src/kernel/core/display.c"','"'+str(OUT/'parent-display.c')+'"')
    fixture=fixture.replace('"../../src/','"'+str(ROOT/'src')+'/')
    (OUT/'display_test.c').write_text(fixture)
    fixture=(ROOT/'tests/host/display_present_modes_test.c').read_text()
    (OUT/'modes.c').write_text(fixture.replace('"display_test.c"','"'+str(OUT/'display_test.c')+'"'))


class ModeseamTests(unittest.TestCase):
    def test_resource_join(self):
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'kernel_sync_test'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-I'+str(ROOT/'src/kernel/include'),
                        str(ROOT/'tests/host/kernel_sync_test.c'),str(ROOT/'tests/host/entropy/unavailable_stub.c'),
                        '-o',str(binary)],check=True)
        run=subprocess.run([str(binary)],capture_output=True,text=True,env=os.environ,timeout=120)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        print(run.stdout,end='')

    def test_mode_families(self):
        from tests.host.fullscreen_models import MODELS,build_model
        from tests.host.test_presenter_display import PresenterTests
        env=dict(os.environ)
        program,_=PresenterTests().build('tests/host/fullscreen_lifecycle_test.c',[
            '-fsanitize=address,undefined',str(ROOT/'src/kernel/core/display_present.c'),'-ldl'])
        parent_fixture()
        source=(ROOT/'tests/host/fullscreen_lifecycle_test.c').read_text()
        source=source.replace('"display_present_modes_test.c"','"'+str(OUT/'modes.c')+'"')
        source=source.replace('"../../src/','"'+str(ROOT/'src')+'/')
        (OUT/'parent-lifecycle.c').write_text(source)
        parent,_=PresenterTests().build(str(OUT/'parent-lifecycle.c'),[
            '-fsanitize=address,undefined',str(OUT/'parent-display_present.c'),
            '-I'+str(ROOT/'tests/host'),'-I'+str(ROOT/'src/kernel/core'),'-ldl'])
        families=os.environ.get('CIUKI_MODESEAM_FAMILIES',','.join(MODELS)).split(',')
        for family in families:
            self.assertIn(family,MODELS)
            library=build_model(family,OUT/'families')
            run=subprocess.run([str(program),family,str(library)],env=env,capture_output=True,text=True,timeout=120)
            (OUT/(family+'.log')).write_text(run.stdout+run.stderr)
            self.assertEqual(run.returncode,0,run.stdout+run.stderr)
            self.assertIn('PASS fx-modeseam actual family='+family,run.stdout)
            rejected=subprocess.run([str(parent),family,str(library)],env=env,capture_output=True,
                                    text=True,timeout=120,preexec_fn=no_core)
            self.assertNotEqual(rejected.returncode,0)
            self.assertIn('a.token!=old',rejected.stderr)
            print('PASS fx-modeseam parent rejection family='+family,flush=True)
            print(run.stdout,end='',flush=True)

    def test_desktop_sequences(self):
        from tests.host.desktop.test_v3 import build_fixture
        env=dict(os.environ)
        binary=build_fixture(OUT/'desktop',env)
        run=subprocess.run([str(binary),'--modeseam-only'],env=env,capture_output=True,text=True,timeout=60)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        print(run.stdout,end='')

    def test_boot162_sequences_and_parent(self):
        from tests.host.test_presenter_display import PresenterTests
        OUT.mkdir(parents=True, exist_ok=True)
        flags = ['-fsanitize=address,undefined', '-I'+str(ROOT/'tests/host'), '-ldl']
        source = 'tests/host/modeseam_test.c'
        fixed, env = PresenterTests().build(source, flags+[str(ROOT/'src/kernel/core/display_present.c')])
        env['ASAN_OPTIONS'] = os.environ.get('ASAN_OPTIONS', '')
        fixed_copy = OUT/'fixed'
        fixed_copy.write_bytes(fixed.read_bytes()); fixed_copy.chmod(0o755)
        for case in CASES:
            run = subprocess.run([str(fixed_copy), case], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
            print(run.stdout, end='')

        # Compile the same assertions against the immutable parent code. Only
        # include paths change; the fixture remains the real display/fbdev.
        parent_fixture()
        parent_flags = flags+[str(OUT/'parent-display_present.c'), '-I'+str(ROOT/'src/kernel/core'),
                              '-DMODESEAM_FIXTURE="'+str(OUT/'modes.c')+'"']
        parent, _ = PresenterTests().build(source, parent_flags)
        parent_copy = OUT/'parent-assertions'
        parent_copy.write_bytes(parent.read_bytes()); parent_copy.chmod(0o755)
        for case in CASES:
            run = subprocess.run([str(parent_copy), case], env=env, capture_output=True, text=True,
                                 timeout=60, preexec_fn=no_core)
            self.assertNotEqual(run.returncode, 0, case+' unexpectedly passes parent')
            self.assertIn('Assertion', run.stderr)
            print('PASS fx-modeseam parent rejection case='+case)
        parent, _ = PresenterTests().build(source, parent_flags+['-DMODESEAM_PARENT_REPLAY'])
        for case in CASES[:4]:
            run = subprocess.run([str(parent), case], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
            print(run.stdout, end='')


if __name__ == '__main__':
    unittest.main()

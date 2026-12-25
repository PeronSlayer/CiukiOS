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
ROUND1_REV = '2a31db2c1'  # fx-modeseam round 1 (review: DO NOT SHIP); stable after integration
CASES = ('launch', 'menu-game', 'game-menu', 'exit', 'direct', 'grace', 'grow')
# Round 2: each reproduces a review finding and fails on the round 1 sources.
ROUND2_CASES = ('grace-gap', 'h1-desktop-mode', 'h2-refuse', 'h2-untouched', 'h3-indexed',
                'h3-unsupported', 'm4-neighbour', 'l5-firmware')
ROUND3_REV = '735de4145'
ROUND3_CASES = ('r3-registry', 'r3-selftest', 'r3-recover-refuse', 'r3-recover-publish', 'r3-recover-commit', 'r3-recover-prepare', 'r3-black')
GUARD_CASES = ('h3-own-session',)  # Savage/nv2d switch_supported: no needless leave


def no_core():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def source_fixture(rev, tag, names):
    """The production fixture over immutable sources of REV (paths under
    src/kernel); everything else, including headers, is this tree's."""
    OUT.mkdir(parents=True,exist_ok=True)
    fixture=(ROOT/'tests/host/display_test.c').read_text()
    for name in names:
        data=subprocess.check_output(['git','show',rev+':src/kernel/'+name],cwd=ROOT,text=True)
        target=OUT/(tag+'-'+Path(name).name)
        target.write_text(data)
        fixture=fixture.replace('"../../src/kernel/'+name+'"','"'+str(target)+'"')
    fixture=fixture.replace('"../../src/','"'+str(ROOT/'src')+'/')
    (OUT/(tag+'-display_test.c')).write_text(fixture)
    modes=(ROOT/'tests/host/display_present_modes_test.c').read_text()
    (OUT/(tag+'-modes.c')).write_text(modes.replace('"display_test.c"','"'+str(OUT/(tag+'-display_test.c'))+'"'))
    return OUT/(tag+'-modes.c'), OUT/(tag+'-display_present.c')


def parent_fixture():
    modes,_=source_fixture(PARENT_REV,'parent',('core/display.c','core/display_present.c'))
    (OUT/'modes.c').write_bytes(modes.read_bytes())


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
        # Round 2 (review M1, H2): the same cases on the round 1 desktop units.
        OUT.mkdir(parents=True,exist_ok=True)
        substitute={}
        for name in ('client.c','input.c'):
            target=OUT/('round1-desktop-'+name)
            text=subprocess.check_output(['git','show',ROUND1_REV+':apps/desktop/'+name],cwd=ROOT,text=True)
            # fx-hlreturn round 6: today's v3 fixture reads the next end of a
            # DESK_V3_PLACE_MODE hold; round 1 holds no window (as
            # tests/host/test_hlmenu5.py old_sources).
            if name=='client.c' and 'uint64_t desk_mode_show_deadline(' not in text:
                text+='\nuint64_t desk_mode_show_deadline(const struct desktop *d) {(void)d;return UINT64_MAX;}\n'
            target.write_text(text)
            substitute[ROOT/'apps/desktop'/name]=target
        round1=build_fixture(OUT/'desktop-round1',env,substitute=substitute)
        for case in ('m1-console','m1-dialog','h2-resume'):
            run=subprocess.run([str(binary),'--modeseam-only',case],env=env,capture_output=True,text=True,timeout=60)
            self.assertEqual(run.returncode,0,run.stdout+run.stderr)
            rejected=subprocess.run([str(round1),'--modeseam-only',case],env=env,capture_output=True,text=True,
                                    timeout=60,preexec_fn=no_core)
            self.assertNotEqual(rejected.returncode,0,case+' unexpectedly passes round 1')
            self.assertIn('Assertion',rejected.stderr)
            print('PASS fx-modeseam round 1 rejection desktop case='+case,flush=True)

    def test_user32_sequences(self):
        """USER's CDS after a revoke (M3) and a refused CDS keeping its mode
        (H2), on production USER, and rejected by the round 1 display.c."""
        from tests.host.win32.user32.test_user32 import build_fixture
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:detect_stack_use_after_return=0')
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        binary=build_fixture(OUT/'user32')
        run=subprocess.run([str(binary)],env=dict(env,CIUKI_MODESEAM_ONLY='all'),capture_output=True,text=True,timeout=300)
        self.assertEqual(run.returncode,0,(run.stdout+run.stderr)[-6000:])
        for line in ('PASS fx-modeseam USER M3','PASS fx-modeseam USER H2'):
            self.assertIn(line,run.stdout)
        print('\n'.join(l for l in run.stdout.splitlines() if 'fx-modeseam' in l),flush=True)
        target=OUT/'round1-user32-display.c'
        target.write_text(subprocess.check_output(['git','show',ROUND1_REV+':sdk/win32/user32/display.c'],cwd=ROOT,text=True))
        # This historical presenter draws directly into shared pixels; the
        # current flush's private-backing publication step is a no-op here.
        with target.open('a') as source:
            source.write('\nBOOL u32_display_publish(struct u32_window *w) {(void)w;return 1;}\n')
            # fx-hlfps: today's paint.c asks whether a paint scan is open.
            source.write('\nBOOL u32_paint_scanning(void) {return scan.active;}\n')
        round1=build_fixture(OUT/'user32-round1',extra_includes=(ROOT/'sdk/win32/user32',),
                             substitute={ROOT/'sdk/win32/user32/display.c':target})
        for case in ('m3','h2'):
            rejected=subprocess.run([str(round1)],env=dict(env,CIUKI_MODESEAM_ONLY=case),capture_output=True,
                                    text=True,timeout=300,preexec_fn=no_core)
            self.assertNotEqual(rejected.returncode,0,case+' unexpectedly passes round 1')
            self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
            print('PASS fx-modeseam round 1 rejection USER case='+case,flush=True)

    def test_boot162_sequences_and_parent(self):
        from tests.host.test_presenter_display import PresenterTests
        OUT.mkdir(parents=True, exist_ok=True)
        flags = ['-fsanitize=address,undefined', '-I'+str(ROOT/'tests/host'), '-ldl']
        source = 'tests/host/modeseam_test.c'
        fixed, env = PresenterTests().build(source, flags+[str(ROOT/'src/kernel/core/display_present.c')])
        env['ASAN_OPTIONS'] = os.environ.get('ASAN_OPTIONS', '')
        fixed_copy = OUT/'fixed'
        fixed_copy.write_bytes(fixed.read_bytes()); fixed_copy.chmod(0o755)
        for case in CASES+ROUND2_CASES+ROUND3_CASES+GUARD_CASES:
            run = subprocess.run([str(fixed_copy), case], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
            print(run.stdout, end='')
        for case in CASES[:4]:
            run = subprocess.run([str(fixed_copy), case, 'strict'], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)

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
            # Review "tests": the parent's own protocol (revoke, then a fresh
            # grant) must fail the behavioural invariant itself, the desktop's
            # mode or composition between two modes of one program.
            run = subprocess.run([str(parent), case, 'strict'], env=env, capture_output=True, text=True,
                                 timeout=60, preexec_fn=no_core)
            self.assertNotEqual(run.returncode, 0, case+' parent protocol keeps the screen')
            self.assertIn('desktop_sets==0 && desktop_composes==0', run.stderr)
            print('PASS fx-modeseam parent behaviour rejection case='+case+' (desktop between modes)')

    def test_round3_records(self):
        import tempfile
        from tests.host.test_testerlogs import build
        lines=(
            '[display] mode-switch mode=273 rollback=application previous=279 result=0 failed=-5',
            '[display] mode-transition pid=42 call=grant token=123 mode=273 replace=1 mode_sets=5 desktop_composes=0 result=-5 retained_mode=279',
            '[display] present_lease=rollback-application mode=279 result=0 failed=-5',
        )
        with tempfile.TemporaryDirectory(prefix='modeseam-records-',dir=ROOT/'build/host') as temp:
            binary=Path(temp)/'filter'
            build(temp,ROOT/'tests/host/testerlogs_review4_test.c',binary)
            result=subprocess.run([str(binary),'--filter'],input='\n'.join(lines)+'\n',
                                  capture_output=True,text=True,check=True,timeout=60)
        self.assertEqual(result.stdout.split('\n')[:len(lines)],list(lines))
        print('PASS fx-modeseam recovery records survive the production collection filter',flush=True)

    def test_round3_chain(self):
        from tests.host.modeseam_chain import build_chain
        program=build_chain('chain')
        env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','detect_leaks=0')+':detect_stack_use_after_return=0',CIUKI_MODESEAM_ONLY='chain')
        registry=subprocess.run([str(program)],env=dict(env,CIUKI_MODESEAM_ONLY='registry'),
                                capture_output=True,text=True,timeout=120)
        self.assertEqual(registry.returncode,0,registry.stdout+registry.stderr)
        self.assertIn('PASS fx-modeseam USER registry:',registry.stdout)
        print('PASS fx-modeseam registry USER current desktop authority',flush=True)
        for fault in range(1,5):
            run=subprocess.run([str(program)],env=dict(env,CIUKI_CHAIN_CASE=str(fault)),
                               capture_output=True,text=True,timeout=120)
            (OUT/('chain-'+str(fault)+'.log')).write_text(run.stdout+run.stderr)
            self.assertEqual(run.returncode,0,run.stdout+run.stderr)
            self.assertIn('PASS fx-modeseam chain:',run.stdout)
            print('PASS fx-modeseam production USER/desktop/kernel fault='+str(fault),flush=True)
        modes,present=source_fixture(ROUND3_REV,'chain-round2',('core/display.c','core/display_present.c','drivers/fbdev.c'))
        parent=build_chain('chain-round2',substitute=(modes,present))
        registry=subprocess.run([str(parent)],env=dict(env,CIUKI_MODESEAM_ONLY='registry'),
                                capture_output=True,text=True,timeout=120,preexec_fn=no_core)
        self.assertNotEqual(registry.returncode,0,'registry cases unexpectedly pass round 2 USER')
        self.assertIn('USER CHECK',registry.stdout+registry.stderr)
        print('PASS fx-modeseam registry USER rejects round 2',flush=True)
        for fault in range(1,5):
            run=subprocess.run([str(parent)],env=dict(env,CIUKI_CHAIN_CASE=str(fault)),
                               capture_output=True,text=True,timeout=120,preexec_fn=no_core)
            (OUT/('chain-round2-'+str(fault)+'.log')).write_text(run.stdout+run.stderr)
            self.assertNotEqual(run.returncode,0,'production chain unexpectedly passes round 2')
            self.assertIn('Assertion',run.stderr)
            print('PASS fx-modeseam production chain rejects round 2 fault='+str(fault),flush=True)

    def test_round3_rejects_round2(self):
        from tests.host.test_presenter_display import PresenterTests
        modes, present = source_fixture(ROUND3_REV, 'round2',
                                        ('core/display.c', 'core/display_present.c', 'drivers/fbdev.c'))
        flags = ['-fsanitize=address,undefined', '-I'+str(ROOT/'tests/host'), '-ldl', str(present),
                 '-I'+str(ROOT/'src/kernel/core'), '-I'+str(ROOT/'src/kernel/drivers'),
                 '-DMODESEAM_FIXTURE="'+str(modes)+'"']
        program, env = PresenterTests().build('tests/host/modeseam_test.c', flags)
        for case in ROUND3_CASES:
            run = subprocess.run([str(program), case], env=env, capture_output=True, text=True,
                                 timeout=60, preexec_fn=no_core)
            (OUT/('round2-'+case+'.log')).write_text(run.stdout+run.stderr)
            self.assertNotEqual(run.returncode, 0, case+' unexpectedly passes round 2')
            self.assertIn('Assertion', run.stderr)
            print('PASS fx-modeseam round 2 rejection case='+case, flush=True)

    def test_round2_rejects_round1(self):
        """Every round 2 case fails on the round 1 sources (2a31db2c1) at a
        behavioural assertion: the session, provider, geometry, tuple or
        claim it checks, never at a protocol the round 1 code lacks."""
        from tests.host.test_presenter_display import PresenterTests
        modes, present = source_fixture(ROUND1_REV, 'round1',
                                        ('core/display.c', 'core/display_present.c', 'drivers/fbdev.c'))
        flags = ['-fsanitize=address,undefined', '-I'+str(ROOT/'tests/host'), '-ldl', str(present),
                 '-I'+str(ROOT/'src/kernel/core'), '-I'+str(ROOT/'src/kernel/drivers'),
                 '-DMODESEAM_FIXTURE="'+str(modes)+'"']
        program, env = PresenterTests().build('tests/host/modeseam_test.c', flags)
        copy = OUT/'round1-assertions'
        copy.write_bytes(program.read_bytes()); copy.chmod(0o755)
        for case in ROUND2_CASES:
            run = subprocess.run([str(copy), case], env=env, capture_output=True, text=True,
                                 timeout=60, preexec_fn=no_core)
            (OUT/('round1-'+case+'.log')).write_text((run.stdout+run.stderr)[-20000:])
            self.assertNotEqual(run.returncode, 0, case+' unexpectedly passes round 1')
            self.assertIn('Assertion', run.stderr)
            self.assertNotIn('ciuki_w32_display_record_valid', run.stderr)
            print('PASS fx-modeseam round 1 rejection case='+case, flush=True)


if __name__ == '__main__':
    unittest.main()

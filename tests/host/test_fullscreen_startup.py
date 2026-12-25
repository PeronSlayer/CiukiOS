"""Bounded visible-console interval with production loader I/O and desktop.

All binaries/fixtures are prepared before ShowWindow. H0 only: no PE execution.
Sanitizer options are inherited. No image, QEMU or H1 gate.
"""
from pathlib import Path
import os
import shutil
import subprocess
import unittest
from tests.host.win32 import test_kernel_loader as loader_model
from tests.host.win32.user32.test_user32 import build_fixture as build_user
from tests.host.desktop.test_v3 import build_fixture as build_desktop
from scripts.win32 import fixtures
ROOT=Path(__file__).resolve().parents[2]

class FullscreenStartupTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out=ROOT/'build/host/presenter/startup';cls.out.mkdir(parents=True,exist_ok=True)
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        loader_model.KernelLoaderTests.setUpClass()
        cls.user=build_user(cls.out/'user',gl=True)
        cls.desktop=build_desktop(cls.out/'desktop',os.environ)
        # Same independently specified fully raw PE layout as the loader's
        # existing protection gate: 8 MiB of actual file-backed image bytes.
        raw=fixtures.template();fixtures.put(raw,0x86,1,2)
        for offset,value in ((4,0x800000),(8,0),(28,0x10000000),(56,0x801000),(60,0x1000)):
            fixtures.put(raw,fixtures.O+offset,value)
        for offset,value in ((8,0x800000),(16,0x800000),(20,0x1000)):
            fixtures.put(raw,fixtures.TABLE+offset,value)
        (loader_model.KernelLoaderTests.images/'startup-raw.exe').write_bytes(raw[:0x1000]+bytes(0x800000))
        cls.worker=cls.out/'worker.py'
        cls.worker.write_text('''import os,re,subprocess,time
from pathlib import Path
cfg='''+repr(dict(loader=str(loader_model.KernelLoaderTests.program),images=str(loader_model.KernelLoaderTests.images),desktop=str(cls.desktop)))+'''
# Inject a blocking startup-I/O regression at the workload boundary. The
# enclosing USER assertion, not this worker, must reject its elapsed cost.
if os.environ.get('CIUKI_FSLIFE_SLOW_STARTUP'):time.sleep(3.25)
for name,minimum in [('import-mixed.exe',1),('startup-raw.exe',0x800000)]:
    p=subprocess.run([cfg['loader'],cfg['images'],'load','/'+name,'/','observe'],capture_output=True,text=True,timeout=20)
    print(p.stdout+p.stderr,flush=True)
    assert p.returncode==0 and 'PASS load' in p.stdout and 'KERNEL_MODEL teardown PASS' in p.stdout
    io=re.search(r'FILE_IO opens=(\\d+) reads=(\\d+) bytes=(\\d+)',p.stdout);assert io,p.stdout
    opens,reads,total=map(int,io.groups())
    assert ((opens==1 and 1<=reads<=2049 and 0x800000<=total<=0x802000) if name=='startup-raw.exe' else
            (1<=opens<=2 and 1<=reads<=4 and 0<total<=16384)),(opens,reads,total)
    costs=re.search(r'loader_calls=(\\d+)',p.stdout);assert costs and 1<=int(costs[1])<=128
p=subprocess.run([cfg['desktop'],'--console-startup'],capture_output=True,text=True,timeout=20)
print(p.stdout+p.stderr,flush=True)
assert p.returncode==0 and 'idle_frames=0 show_frames=1 bound=1' in p.stdout
print('PASS fx-fslife startup workload: named+ordinal binding, 8 MiB file-backed I/O, bounded desktop composition',flush=True)
''')
    def run_user(self,slow=False):
        # A private state root (user32_test.c run()): the cleanup below must not see the state-* directories
        # of the USER fixtures other sweep units run at the same time in build/host/win32/user32.
        state=self.out/'user32-state';state.mkdir(parents=True,exist_ok=True)
        env=dict(os.environ,CIUKI_FSLIFE_STARTUP_WORKER=str(self.worker),CIUKI_USER32_STATE_ROOT=str(state))
        env['ASAN_OPTIONS']=os.environ.get('ASAN_OPTIONS','')+':detect_stack_use_after_return=0'
        if slow:env['CIUKI_FSLIFE_SLOW_STARTUP']='1'
        try:
            result=subprocess.run([self.user],capture_output=True,text=True,env=env,timeout=60)
        finally:
            # The expected failed-budget process exits before its normal
            # server teardown. Remove this invocation's fixtures (its own root).
            for path in state.glob('state-*'):shutil.rmtree(path)
        (self.out/('slow.log' if slow else 'normal.log')).write_text(result.stdout+result.stderr)
        return result
    def test_bounded_console_startup_and_injected_regression(self):
        normal=self.run_user()
        self.assertEqual(normal.returncode,0,normal.stdout+normal.stderr)
        self.assertIn('PASS fx-fslife console startup bounded: workload=1',normal.stdout)
        self.assertIn('PASS fx-fslife startup workload:',normal.stdout)
        slow=self.run_user(True)
        self.assertNotEqual(slow.returncode,0,slow.stdout+slow.stderr)
        self.assertIn('ns<=3000000000ull',slow.stdout+slow.stderr)
        self.assertIn('PASS fx-fslife startup workload:',slow.stdout)
        print('\n'.join(line for line in normal.stdout.splitlines() if 'FILE_IO ' in line or 'fx-fslife' in line))
        print('PASS fx-fslife injected blocking startup I/O rejected by the show-to-mode bound')
if __name__=='__main__':unittest.main()

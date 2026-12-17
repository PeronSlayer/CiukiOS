"""Terminate the real runner around sleeping stand-ins; never launch QEMU/systemd."""
import ctypes
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]

# Exercise main, the real case collector, overlay creation, and the runner lock.
# Only the external host boundary and suite/profile inputs are substituted.
HARNESS = r'''
import json, os, signal, subprocess, sys, time
from pathlib import Path
sys.path.insert(0, sys.argv[1] + '/scripts/test')
import run as runner
import runner_lifetime as life
import resources as res
root = Path(sys.argv[2]); mode = sys.argv[3]
os.environ['CIUKI_SLEEP_MODE'] = mode
class Host(runner.Host):
    def preflight(self, path): return 3 * res.GIB
    def launch(self, args, cwd):
        self.helper = life.spawn([sys.executable, str(root/'sleeper'), 'helper'], cwd=cwd,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.process = subprocess.Popen([sys.executable, str(root/'sleeper'), 'qemu'], cwd=cwd,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        start_new_session=True)
        # A termination while launch has not returned must still register both.
        if mode == 'launch':
            (root/'launch-ready').touch()
            while not (root/'release-launch').exists(): time.sleep(.01)
        return self.process
    def verify(self, unit): return {}, root/'cgroup'
    def scope_pids(self, cgroup): return life.group_pids(self.process.pid)
    def kill_scope(self, unit, sig):
        (root/'cleanup-started').touch()
        try: os.killpg(self.process.pid, getattr(signal, sig))
        except ProcessLookupError: pass
    def own_qemu_count(self, unit): return 0
    def unowned_qemu_count(self): return 0
    def connect_qmp(self, path, log):
        if mode == 'exception': raise TypeError('injected collector exception')
        if mode == 'helper-run':
            life.run([sys.executable, str(root/'sleeper'), 'blocking'], cwd=path.resolve().parent)
        raise OSError('fixture has no QMP')
runner.ROOT = root
runner.Host = Host
res.common_lock = lambda root: root/'runner.lock'
case = {'id':'sleep', 'probe':'boot', 'profile':'qemu-t23', 'timeout':120,
        'expected':{'terminal':'END', 'predicates':[]}}
runner.load_suite = lambda name: {'schema_version':1, 'image':'full', 'cases':[case]}
profile = {'name':'qemu-t23','machine':'pc-i440fx-9.2','cpu':'pentium3',
           'accelerator':'tcg','ram_mib':512,'vga':'std','audio':'none'}
runner.load = lambda path: profile
runner.shutil.which = lambda name: str(root/'fake-img') if name == 'qemu-img' else str(root/'sleeper')
runner.find_firmware = lambda executable: root/'bios.bin'
runner.git_identity = lambda root: {'revision':'fixture','dirty':False}
if mode == 'finalization':
    def broken_teardown(*args): raise TypeError('injected finalization exception')
    runner.teardown = broken_teardown
if mode == 'parallel':
    from concurrent.futures import ThreadPoolExecutor
    import threading
    def pair(root, suite, case, profile, image, executable, firmware, **kwargs):
        cancelled = threading.Event()
        with ThreadPoolExecutor(max_workers=2) as pool:
            futures = [pool.submit(runner._run_boot, root, suite+'/guest-'+str(i), case,
                                   profile, image, executable, firmware, host=Host(),
                                   cancel_event=cancelled) for i in range(2)]
            try: return futures[0].result()
            finally: cancelled.set()
    runner.run_case = pair
os.environ['PATH'] = str(root) + os.pathsep + os.environ['PATH']
sys.exit(runner.main(['f0-fixture', '--image', str(root/'image.raw')]))
'''

SLEEPER = r'''
import json, os, signal, subprocess, sys, time
from pathlib import Path
kind = sys.argv[1]
mode = os.environ.get('CIUKI_SLEEP_MODE')
if mode != 'cooperative' and not (mode == 'leader-exit' and kind == 'qemu'):
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
child = None
if kind == 'qemu':
    child = subprocess.Popen([sys.executable, __file__, 'child'])
Path(kind + '.pid').write_text(str(os.getpid()))
if kind == 'qemu':
    while not Path('child.pid').exists(): time.sleep(.01)
    # Force QMP connection in the collector, including the exception test.
    Path('q').touch()
while True: time.sleep(1)
'''


class InterruptTests(unittest.TestCase):
    def setUp(self):
        scratch = ROOT/'build/runner-host-tests'
        scratch.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=scratch)
        self.root = Path(self.temp.name)
        self.process = None
        # Reap orphaned stand-in grandchildren here, avoiding zombie groups
        # under a container init that does not reap promptly. This is test-only.
        self.libc = ctypes.CDLL(None, use_errno=True)
        self.old_subreaper = ctypes.c_int()
        self.assertEqual(self.libc.prctl(37, ctypes.byref(self.old_subreaper), 0, 0, 0), 0)
        self.assertEqual(self.libc.prctl(36, 1, 0, 0, 0), 0)
        (self.root/'image.raw').write_bytes(b'immutable canonical fixture')
        (self.root/'bios.bin').write_bytes(b'firmware')
        (self.root/'sleeper').write_text(SLEEPER)
        (self.root/'cgroup').mkdir()
        (self.root/'config').mkdir()
        (self.root/'config/toolchain.json').write_text('{"qemu_machine":"pc-i440fx-9.2"}')
        img = self.root/'qemu-img'
        img.write_text('#!' + sys.executable + '\nimport pathlib,sys\n'
                       'pathlib.Path(sys.argv[-1]).write_bytes(b"fixture overlay")\n')
        img.chmod(0o755)

    def tearDown(self):
        # Cleanup even on a failed assertion; never leave stand-ins behind.
        for path in self.root.rglob('*.pid'):
            try: os.kill(int(path.read_text()), signal.SIGKILL)
            except ProcessLookupError: pass
        if self.process is not None:
            if self.process.poll() is None: self.process.kill()
            self.process.wait(timeout=5)
            self.process.stdout.close()
        until = time.monotonic() + 2
        while time.monotonic() < until:
            try:
                pid, _ = os.waitpid(-1, os.WNOHANG)
                if not pid: time.sleep(.01)
            except ChildProcessError: break
        self.libc.prctl(36, self.old_subreaper.value, 0, 0, 0)
        self.temp.cleanup()

    def wait_for(self, predicate, seconds=10):
        until = time.monotonic() + seconds
        while time.monotonic() < until:
            value = predicate()
            if value: return value
            if self.process.poll() is not None:
                self.fail('runner exited before ready: ' + self.process.stdout.read().decode())
            time.sleep(.01)
        self.fail('stand-in readiness deadline')

    def launch(self, mode):
        previous = set(self.root.rglob('child.pid'))
        self.process = subprocess.Popen([sys.executable, '-B', '-c', HARNESS, str(ROOT), str(self.root), mode],
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        paths = self.wait_for(lambda: list(set(self.root.rglob('child.pid')) - previous))
        directory = paths[0].parent
        self.wait_for(lambda: (directory/'helper.pid').exists() and (directory/'qemu.pid').exists())
        return directory

    def assert_stopped(self, directory):
        pids = [int((directory/(name+'.pid')).read_text()) for name in ('qemu', 'helper', 'child')]
        if (directory/'blocking.pid').exists(): pids.append(int((directory/'blocking.pid').read_text()))
        # Adopted grandchildren are now ours; remove their zombie records too.
        until = time.monotonic() + 2
        while time.monotonic() < until:
            for pid in pids:
                try: os.waitpid(pid, os.WNOHANG)
                except ChildProcessError: pass
            if all(not Path('/proc/%d' % pid).exists() for pid in pids): break
            time.sleep(.01)
        for pid in pids:
            with self.assertRaises(ProcessLookupError): os.kill(pid, 0)
        for pgid in pids[:2]:
            with self.assertRaises(ProcessLookupError): os.killpg(pgid, 0)
        return pids

    def test_signals_stop_every_group_and_retain_interrupted_evidence(self):
        for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
            with self.subTest(signal=sig):
                directory = self.launch('sleep')
                started = time.monotonic()
                self.process.send_signal(sig)
                # Another signal during teardown must not interrupt cleanup.
                time.sleep(.1)
                self.process.send_signal(signal.SIGTERM)
                output, _ = self.process.communicate(timeout=10)
                self.assertEqual(self.process.returncode, 128+sig, output.decode())
                self.assertLess(time.monotonic()-started, 10)
                pids = self.assert_stopped(directory)
                result = json.loads((directory/'result.json').read_text())
                self.assertEqual(result['outcome'], 'interrupted')
                self.assertEqual(result['interruption']['signal'], sig)
                self.assertTrue(result['cleanup']['clean'], result['cleanup'])
                self.assertTrue((directory/'run.qcow2').exists())
                self.assertTrue((directory/'serial.log').exists())
                log = (directory/'cleanup.log').read_text()
                for pid in pids: self.assertIn('pid=%d signal=SIGKILL' % pid, log)
                summary = json.loads((directory.parent/'summary.json').read_text())
                self.assertEqual(summary['outcome'], 'interrupted')
                self.assertEqual(summary['cases'][-1]['outcome'], 'interrupted')
                # The actual slot lock was released with the exiting runner.
                sys.path.insert(0, str(ROOT/'scripts/test'))
                import resources as res
                with res.SlotLock(self.root/'runner.lock'): pass
                self.process.stdout.close()
                self.process = None

    def test_signal_during_launch_is_deferred_until_child_is_registered(self):
        directory = self.launch('launch')
        self.wait_for(lambda: (self.root/'launch-ready').exists())
        self.process.send_signal(signal.SIGTERM)
        time.sleep(.05)
        (self.root/'release-launch').touch()
        output, _ = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 143, output.decode())
        self.assert_stopped(directory)
        self.assertEqual(json.loads((directory/'result.json').read_text())['outcome'], 'interrupted')
        self.assertTrue((directory/'run.qcow2').exists())

    def test_unexpected_exception_stops_groups_and_records_failure(self):
        directory = self.launch('exception')
        output, _ = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 1, output.decode())
        pids = self.assert_stopped(directory)
        result = json.loads((directory/'result.json').read_text())
        self.assertEqual(result['outcome'], 'fail')
        self.assertEqual(result['runner_exception']['type'], 'TypeError')
        self.assertTrue(result['cleanup']['clean'], result['cleanup'])
        self.assertTrue((directory/'run.qcow2').exists())
        for pid in pids: self.assertIn('pid=%d' % pid, (directory/'cleanup.log').read_text())

    def test_exception_in_ordinary_finalization_still_stops_every_group(self):
        directory = self.launch('finalization')
        output, _ = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 1, output.decode())
        self.assert_stopped(directory)
        result = json.loads((directory/'result.json').read_text())
        self.assertEqual(result['outcome'], 'fail')
        self.assertIn('injected finalization exception', result['reason'])
        self.assertTrue(result['cleanup']['clean'], result['cleanup'])
        self.assertTrue((directory/'run.qcow2').exists())

    def test_first_signal_during_exception_cleanup_cannot_abort_it(self):
        directory = self.launch('exception')
        self.wait_for(lambda: (self.root/'cleanup-started').exists())
        self.process.send_signal(signal.SIGTERM)
        output, _ = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 143, output.decode())
        self.assert_stopped(directory)
        result = json.loads((directory/'result.json').read_text())
        self.assertEqual(result['outcome'], 'interrupted')
        self.assertTrue(result['cleanup']['clean'], result['cleanup'])

    def test_descendant_is_killed_after_group_leader_exits_on_term(self):
        directory = self.launch('leader-exit')
        self.process.send_signal(signal.SIGTERM)
        output, _ = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 143, output.decode())
        pids = self.assert_stopped(directory)
        events = json.loads((directory/'result.json').read_text())['cleanup']['signals']
        self.assertIn({'pid': pids[2], 'signal': 'SIGKILL'}, events)
        self.assertNotIn({'pid': pids[0], 'signal': 'SIGKILL'}, events)

    def test_cooperative_groups_need_no_kill(self):
        directory = self.launch('cooperative')
        self.process.send_signal(signal.SIGTERM)
        output, _ = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 143, output.decode())
        self.assert_stopped(directory)
        events = json.loads((directory/'result.json').read_text())['cleanup']['signals']
        self.assertTrue(events)
        self.assertTrue(all(event['signal'] == 'SIGTERM' for event in events), events)

    def test_signal_while_waiting_for_a_helper_preserves_its_kill_log(self):
        directory = self.launch('helper-run')
        self.wait_for(lambda: (directory/'blocking.pid').exists())
        self.process.send_signal(signal.SIGTERM)
        output, _ = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 143, output.decode())
        pids = self.assert_stopped(directory)
        result = json.loads((directory/'result.json').read_text())
        self.assertEqual(result['outcome'], 'interrupted')
        self.assertTrue(result['cleanup']['clean'], result['cleanup'])
        for pid in pids: self.assertIn('pid=%d' % pid, (directory/'cleanup.log').read_text())

    def test_signal_stops_all_parallel_guests_before_runner_exits(self):
        self.launch('parallel')
        paths = self.wait_for(lambda: (paths if len(paths := list(self.root.rglob('child.pid'))) == 2 else None))
        self.wait_for(lambda: all((path.parent/'helper.pid').exists() and
                                 (path.parent/'qemu.pid').exists() for path in paths))
        self.process.send_signal(signal.SIGINT)
        output, _ = self.process.communicate(timeout=10)
        self.assertEqual(self.process.returncode, 130, output.decode())
        for path in paths:
            self.assert_stopped(path.parent)
            result = json.loads((path.parent/'result.json').read_text())
            self.assertEqual(result['outcome'], 'interrupted')
            self.assertTrue(result['cleanup']['clean'], result['cleanup'])
            self.assertTrue((path.parent/'run.qcow2').exists())
        summary = json.loads((self.root/'build/test-runs/f0-fixture/summary.json').read_text())
        self.assertEqual(summary['outcome'], 'interrupted')
        self.assertEqual(len(summary['cases']), 2)


if __name__ == '__main__':
    unittest.main()

"""fx-acc10: the runner's FUSE export teardown never fails a run on EBUSY.

acc-install-keen4 (beta-img10 run 3adb48f7), acc-dos-duke3d and acc-dos-cosmo
(beta-img9 runs 888119d6, 503167f9) passed every check and then failed on
`[Errno 16] Device or resource busy: .../check-volume.raw`: 2.4-2.5 s after the
export started, the old 2 s SIGTERM grace had expired, SIGKILL left the FUSE
mount with a dead connection (ENOTCONN), and unlink(2) of a mountpoint is EBUSY.

No QEMU and no runner lock: the integration test starts qemu-storage-daemon on
a 4 MiB scratch qcow2 under build/host and stops it with SIGSTOP, the state of
a daemon that does not act on SIGTERM. Run:
  nice -n 19 python3 -B -m unittest tests.host.test_fuse_export
"""
import errno
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import run as runner          # noqa: E402
import resources as res       # noqa: E402

SCRATCH = ROOT / 'build/host/fuse-export'


def mountinfo_line(path, kind='fuse', source='/dev/fuse'):
    escaped = path.replace('\\', '\\134').replace(' ', '\\040').replace('\t', '\\011').replace('\n', '\\012')
    return '91 27 0:61 / %s ro,nosuid,nodev,noatime shared:1 - %s %s ro,user_id=1000,group_id=1000\n' % (escaped, kind, source)


class MountInfoTests(unittest.TestCase):
    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH); self.root = Path(self.temp.name)
        self.info = self.root / 'mountinfo'

    def tearDown(self):
        self.temp.cleanup()

    def test_fuse_mountpoints_are_found_with_escaped_names(self):
        target = '/runs/acc t23/3adb48f7/check-volume.raw'
        self.info.write_text(mountinfo_line('/', 'btrfs', '/dev/sda2') + mountinfo_line(target) +
                             mountinfo_line('/runs/other', 'fuse.sshfs'))
        self.assertTrue(res.fuse_mounted(target, self.info))
        self.assertFalse(res.fuse_mounted('/runs/acc t23/3adb48f7', self.info))
        self.assertFalse(res.fuse_mounted('/', self.info))          # not FUSE
        self.assertEqual(res.fuse_mounts_below('/runs/acc t23', self.info), [target])
        self.assertEqual(res.fuse_mounts_below('/runs/acc', self.info), [])   # a prefix is not a parent
        self.assertEqual(res.fuse_mounts_below('/runs', self.info), [target, '/runs/other'])

    def test_unreadable_mountinfo_is_no_mount(self):
        self.assertFalse(res.fuse_mounted('/x', self.root / 'absent'))
        self.assertEqual(res.fuse_mounts_below('/x', self.root / 'absent'), [])

    def test_prune_detaches_a_stale_export_before_removing_the_run(self):
        runs = self.root / 'runs'; runs.mkdir()
        for i in range(7):
            d = runs / ('run%d' % i); d.mkdir(); (d / 'serial.log').write_text('x')
            os.utime(d / 'serial.log', (100 + i, 100 + i)); os.utime(d, (100 + i, 100 + i))
        stale = str((runs / 'run0' / 'check-volume.raw').resolve())
        detached = []
        with patch.object(res, 'fuse_mounts_below', lambda p: [stale] if Path(p).name == 'run0' else []), \
                patch.object(res, 'fuse_detach', lambda p: detached.append(p) or True):
            res.prune(runs, keep=5, active_seconds=0)
        self.assertEqual(detached, [stale])
        self.assertEqual(sorted(p.name for p in runs.iterdir()), ['run2', 'run3', 'run4', 'run5', 'run6'])


class FakeDaemon:
    def __init__(self, exits_on_term=True):
        self.pid, self.returncode, self.exits_on_term, self.signals = 4242, None, exits_on_term, []

    def poll(self):
        return self.returncode

    def terminate(self):
        self.signals.append('TERM')
        if self.exits_on_term: self.returncode = 0

    def kill(self):
        self.signals.append('KILL'); self.returncode = -9

    def wait(self, timeout=None):
        if self.returncode is None: raise subprocess.TimeoutExpired('qemu-storage-daemon', timeout)
        return self.returncode


class Log:
    def __init__(self): self.data = b''
    def write(self, data): self.data += data
    def flush(self): pass


class StopTests(unittest.TestCase):
    """stop_fuse_export with the mount table and unlink scripted."""
    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH); self.root = Path(self.temp.name)
        self.target = self.root / 'check-volume.raw'; self.target.write_bytes(b'')

    def tearDown(self):
        self.temp.cleanup()

    def test_default_grace_is_longer_than_the_failed_runs(self):
        # The three failures ended 2.40-2.53 s after the export began.
        self.assertGreaterEqual(runner.FUSE_STOP_GRACE, 10)

    def test_clean_daemon_exit_unlinks_without_a_record(self):
        daemon, log = FakeDaemon(), Log()
        with patch.object(res, 'fuse_mounted', return_value=False):
            record = runner.stop_fuse_export(daemon, self.target, log)
        self.assertEqual(daemon.signals, ['TERM']); self.assertFalse(record['killed']); self.assertFalse(record['detached'])
        self.assertFalse(self.target.exists()); self.assertEqual(log.data, b'')

    def test_killed_daemon_mount_is_detached_and_recorded(self):
        daemon, log, mounted = FakeDaemon(exits_on_term=False), Log(), [True]
        with patch.object(res, 'fuse_mounted', side_effect=lambda t: mounted[0]), \
                patch.object(res, 'fuse_detach', side_effect=lambda t: mounted.__setitem__(0, False) or True):
            record = runner.stop_fuse_export(daemon, self.target, log, grace=0)
        self.assertEqual(daemon.signals, ['TERM', 'KILL'])
        self.assertTrue(record['killed']); self.assertTrue(record['detached']); self.assertFalse(self.target.exists())
        self.assertIn(b'ignored SIGTERM', log.data); self.assertIn(b'lazy unmount done', log.data)

    def test_ebusy_is_retried_then_refused_as_runner_cleanup(self):
        daemon, log = FakeDaemon(), Log()
        busy = OSError(errno.EBUSY, 'Device or resource busy')
        clock = iter([0.0, 0.0, 0.0, 0.5, 1.0, 9.0])
        with patch.object(res, 'fuse_mounted', return_value=False), \
                patch.object(Path, 'unlink', side_effect=busy):
            with self.assertRaisesRegex(res.Refusal, 'runner cleanup: .*stays mounted'):
                runner.stop_fuse_export(daemon, self.target, log, retry=2, clock=lambda: next(clock), sleep=lambda s: None)
        # A transient EBUSY clears on retry.
        calls = []
        def flaky(self_, missing_ok=False):
            calls.append(1)
            if len(calls) == 1: raise busy
        with patch.object(res, 'fuse_mounted', return_value=False), patch.object(Path, 'unlink', flaky):
            runner.stop_fuse_export(FakeDaemon(), self.target, log, sleep=lambda s: None)
        self.assertEqual(len(calls), 2)

    def test_other_unlink_errors_are_not_retried(self):
        with patch.object(res, 'fuse_mounted', return_value=False), \
                patch.object(Path, 'unlink', side_effect=OSError(errno.EACCES, 'denied')):
            with self.assertRaises(res.Refusal):
                runner.stop_fuse_export(FakeDaemon(), self.target, Log(), sleep=lambda s: (_ for _ in ()).throw(AssertionError))


@unittest.skipUnless(shutil.which('qemu-storage-daemon') and shutil.which('qemu-img') and
                     (shutil.which('fusermount3') or shutil.which('fusermount')) and os.path.exists('/dev/fuse'),
                     'qemu-storage-daemon, qemu-img, fusermount3 and /dev/fuse are required')
class RealDaemonTests(unittest.TestCase):
    """The evidence state, reproduced: a daemon that does not act on SIGTERM."""
    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH); self.root = Path(self.temp.name).resolve()
        subprocess.run(['qemu-img', 'create', '-q', '-f', 'qcow2', str(self.root / 'run.qcow2'), '4M'], check=True)
        self.daemons = []
        real = subprocess.Popen
        test = self

        class Recorded(real):
            def __init__(self, *args, **kwargs):
                super().__init__(*args, **kwargs); test.daemons.append(self)
        self.popen = patch.object(runner.subprocess, 'Popen', Recorded); self.popen.start()

    def tearDown(self):
        self.popen.stop()
        for daemon in self.daemons:
            if daemon.poll() is None: daemon.kill(); daemon.wait()
        for mount in res.fuse_mounts_below(self.root): res.fuse_detach(mount)
        self.temp.cleanup()

    def export(self):
        return runner.Host().export_readonly(self.root / 'run.qcow2', self.root, 0, 1024 * 1024)

    def test_clean_export_leaves_nothing(self):
        with self.export() as view:
            with open(view, 'rb') as stream: self.assertEqual(len(stream.read(4096)), 4096)
            self.assertTrue(res.fuse_mounted(view))
        self.assertFalse((self.root / 'check-volume.raw').exists())
        self.assertEqual(res.fuse_mounts_below(self.root), [])
        self.assertNotIn(b'[runner]', (self.root / 'export.log').read_bytes())

    def test_stuck_daemon_is_killed_and_its_mount_detached(self):
        target = self.root / 'check-volume.raw'
        start = time.monotonic()
        with patch.object(runner, 'FUSE_STOP_GRACE', 0.5):
            with self.export() as view:
                with open(view, 'rb') as stream: stream.read(512)
                os.kill(self.daemons[0].pid, signal.SIGSTOP)
        self.assertLess(time.monotonic() - start, 30)
        self.assertEqual(self.daemons[0].returncode, -signal.SIGKILL)
        self.assertFalse(os.path.lexists(target))
        self.assertEqual(res.fuse_mounts_below(self.root), [])
        log = (self.root / 'export.log').read_text()
        self.assertIn('ignored SIGTERM', log); self.assertIn('lazy unmount done', log)

    def test_the_old_teardown_fails_on_ebusy_in_the_same_state(self):
        """Baseline: SIGKILL without a detach leaves the mountpoint, and unlink is EBUSY."""
        target = self.root / 'check-volume.raw'
        with patch.object(runner, 'FUSE_STOP_GRACE', 0.5), patch.object(res, 'fuse_detach', return_value=False), \
                patch.object(runner, 'FUSE_UNLINK_RETRY', 0.2):
            with self.assertRaisesRegex(res.Refusal, r'Errno 16|Device or resource busy'):
                with self.export() as view:
                    os.kill(self.daemons[0].pid, signal.SIGSTOP)
        # The evidence directories' state: still mounted, the daemon gone
        # (their lstat answers ENOTCONN once the cached attributes expire).
        self.assertTrue(res.fuse_mounted(target))
        self.assertEqual(self.daemons[0].returncode, -signal.SIGKILL)


if __name__ == '__main__':
    unittest.main()

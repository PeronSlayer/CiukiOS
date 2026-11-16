#!/usr/bin/env python3
"""Unattended, resumable unsampled native-layout cut matrices (host only).

Run with nice -n 19. One harness at a time. A successful cut is checkpointed
only after all its resumes match the uncut reference; interruption repeats at
most the current cut. Source, binaries and pristine fixtures are fingerprinted
before resuming. No image build, QEMU or sanitizer override.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tests.host.test_native_layout_executor import ExecutorTests, base


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def sources():
    paths = [Path(__file__), ROOT / 'tests/host/test_native_layout_executor.py',
             ROOT / 'tests/host/test_native_layout_migrate.py', ROOT / 'tests/host/fs/native_executor_test.c',
             ROOT / 'tests/host/fs/fake.c', ROOT / 'tests/host/fs/fake.h', ROOT / 'src/kernel/lib/sha256.c']
    for directory in ('src/kernel/fs', 'src/kernel/include/ciuki', 'src/shared'):
        paths.extend(p for p in (ROOT / directory).iterdir() if p.suffix in ('.h', '.c', '.inc'))
    paths.extend((ROOT / 'scripts').glob('native_layout*.py'))
    return {str(p.relative_to(ROOT)): digest(p) for p in sorted(set(paths))}


def save(path, state):
    temporary = path.with_suffix('.new')
    temporary.write_text(json.dumps(state, indent=2) + '\n')
    temporary.replace(path)


def initialize(work):
    print('Preparing production FAT fixtures and sanitizer harnesses', flush=True)
    ExecutorTests.setUpClass()
    cls = ExecutorTests
    try:
        forward = cls.work / 'pristine-forward.img'
        shutil.copyfile(cls.requested, forward)
        rollback = cls.work / 'pristine-rollback.img'
        shutil.copyfile(cls.requested, rollback)
        test = cls('test_migration_reaches_the_host_planners_tree')
        result, out = test.boot(rollback)
        if (result['error'], result['result'], result['layout']) != (0, 1, 1):
            raise RuntimeError(out)
        trial = cls.work / 'trial-data'
        trial.write_text('saved after the migration')
        for path in ('/CiukiOS/Users/CiukiUser/Documents/letter.txt',
                     '/CiukiOS/Users/CiukiUser/Desktop/New after trial.txt',
                     '/CiukiOS/Shared/Desktop/Everyone.lnk'):
            base.run('mcopy', '-i', rollback, trial, '::' + path)
        cls.tool('request', rollback, 2)
        files = dict(program=str(cls.matrix), accounts=str(cls.accounts), forward=str(forward), rollback=str(rollback))
        state = dict(version=1, sources=sources(), files=files,
                     hashes={key: digest(Path(value)) for key, value in files.items()},
                     done=[], wall_seconds={})
        save(work / 'state.json', state)
        cls.temporary._finalizer.detach()  # owned by this persistent runner now
        return state
    except BaseException:
        cls.temporary.cleanup()
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work', type=Path, default=ROOT / 'build/host/native-layout-matrices')
    parser.add_argument('--phase', choices=('forward', 'rollback', 'both'), default='both')
    parser.add_argument('--status', action='store_true')
    parser.add_argument('--stop-after', type=int, help='stop after this many verified cuts, to exercise resume')
    args = parser.parse_args()
    work = args.work.resolve()
    if not work.is_relative_to(ROOT / 'build/host'):
        parser.error('--work must be below this worktree build/host')
    if args.stop_after is not None and args.stop_after < 1:
        parser.error('--stop-after must be positive')
    work.mkdir(parents=True, exist_ok=True)
    # Share the filesystem runner lock as well as the saved-run lock.
    import fcntl
    (ROOT / 'build/host/fs').mkdir(parents=True, exist_ok=True)
    with (ROOT / 'build/host/fs/test.lock').open('w') as fs_lock, (work / 'lock').open('w') as lock:
        fcntl.flock(fs_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        state_path = work / 'state.json'
        if args.status:
            print(state_path.read_text() if state_path.exists() else 'No initialized run')
            return 0
        # A saved run has one fixed workload. Inherited harness reproducer,
        # fault and count-only settings must not change its initial fixture
        # or silently turn resumes into a different experiment.
        for key in tuple(os.environ):
            if key.startswith('NLX_'):
                del os.environ[key]
        state = json.loads(state_path.read_text()) if state_path.exists() else initialize(work)
        if state['sources'] != sources():
            raise RuntimeError('Sources changed: use a new --work directory; old cut evidence cannot be reused')
        for key, path in state['files'].items():
            if digest(Path(path)) != state['hashes'][key]:
                raise RuntimeError('Pristine fixture or harness changed: ' + key)
        phases = ('forward', 'rollback') if args.phase == 'both' else (args.phase,)
        for phase in phases:
            if phase in state['done']:
                print(phase + ': already complete', flush=True)
                continue
            checkpoint = work / (phase + '.checkpoint')
            first = int(checkpoint.read_text()) + 1 if checkpoint.exists() else 1
            scratch, cut = work / 'running.img', work / 'cut.img'
            shutil.copyfile(state['files'][phase], scratch)
            env = dict(os.environ, TMPDIR=str(work), NLX_SAMPLE='1', NLX_FROM=str(first), NLX_CHECKPOINT=str(checkpoint))
            # Only these controls belong to a saved run. Sampling/count-only/
            # reproducer options inherited from a shell must not skip its cuts.
            for key in ('NLX_COUNT', 'NLX_ONLY', 'NLX_CUT', 'NLX_LIMIT', 'NLX_KEEP'):
                env.pop(key, None)
            if args.stop_after:
                env['NLX_LIMIT'] = str(args.stop_after)
            print(f'{phase}: every structural cut, resume event {first}; log {work / (phase + ".log")}', flush=True)
            began = time.monotonic()
            with (work / (phase + '.log')).open('a') as log:
                process = subprocess.Popen([state['files']['program'], 'matrix', str(scratch), str(cut),
                                            state['files']['accounts'], '100000'], stdout=subprocess.PIPE,
                                           stderr=subprocess.STDOUT, text=True, env=env, start_new_session=True)
                matrix = None
                try:
                    for line in process.stdout:
                        log.write(line)
                        if line.startswith(('PROGRESS', 'MATRIX', 'PAUSED', 'FAIL')):
                            print(phase + ': ' + line.rstrip(), flush=True)
                            log.flush()
                        if line.startswith('MATRIX\t'):
                            matrix = line.rstrip()
                    code = process.wait()
                except BaseException:
                    os.killpg(process.pid, signal.SIGTERM)
                    try:
                        process.wait(timeout=10)
                    except subprocess.TimeoutExpired:
                        os.killpg(process.pid, signal.SIGKILL)
                        process.wait()
                    state['wall_seconds'][phase] = state['wall_seconds'].get(phase, 0) + time.monotonic() - began
                    save(state_path, state)
                    raise
                finally:
                    process.stdout.close()
            elapsed = time.monotonic() - began
            state['wall_seconds'][phase] = state['wall_seconds'].get(phase, 0) + elapsed
            if code == 0 and matrix:
                state['done'].append(phase)
                state.setdefault('results', {})[phase] = matrix
                scratch.unlink(missing_ok=True)
                cut.unlink(missing_ok=True)
            save(state_path, state)
            print(f'{phase}: exit={code} wall={elapsed:.1f}s cumulative={state["wall_seconds"][phase]:.1f}s', flush=True)
            if code or not matrix:
                return code or 1
        return 0


if __name__ == '__main__':
    raise SystemExit(main())

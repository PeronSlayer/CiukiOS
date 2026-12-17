"""Exception-safe ownership of the runner's sessions and interrupted evidence."""
from contextlib import contextmanager
from contextvars import ContextVar
from datetime import datetime, timezone
from functools import wraps
import json
import os
from pathlib import Path
import signal
import subprocess
import threading
import time


SIGNALS = (signal.SIGTERM, signal.SIGINT, signal.SIGHUP)
GRACE = 2.0
_boot = ContextVar('runner_boot', default=None)
_controller = None


class Interrupted(BaseException):
    def __init__(self, signum):
        self.signum = signum
        super().__init__('runner interrupted by ' + signal.Signals(signum).name)


def interrupted():
    return _controller is not None and _controller.signum is not None


def checkpoint():
    if interrupted():
        raise Interrupted(_controller.signum)


@contextmanager
def defer_interrupt():
    """Finish registering a spawned child before a signal can unwind Python.

    Do not mask signals in the OS: the child must inherit normal signal masks.
    Handlers only set a flag during this short, main-thread critical section.
    """
    controller = _controller
    main = controller is not None and threading.current_thread() is threading.main_thread()
    if main:
        controller.deferred += 1
    try:
        yield
    finally:
        if main:
            controller.deferred -= 1
            if not controller.deferred and controller.signum and not controller.unwinding:
                controller.unwinding = True
                raise Interrupted(controller.signum)


def spawn(args, **kwargs):
    """All long-lived helpers have their own session, just like QEMU."""
    with defer_interrupt():
        checkpoint()
        process = subprocess.Popen(args, start_new_session=True, **kwargs)
        owner = _boot.get() or _controller
        if owner is not None:
            owner.processes.append(process)
    return process


def run(args, *, input=None, capture_output=False, timeout=None, check=False, **kwargs):
    """subprocess.run semantics with ownership surviving an asynchronous exception."""
    if input is not None:
        kwargs['stdin'] = subprocess.PIPE
    if capture_output:
        kwargs.update(stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    with spawn(args, **kwargs) as process:
        try:
            stdout, stderr = process.communicate(input, timeout=timeout)
        except BaseException:
            owner = _boot.get() or _controller
            with defer_interrupt():
                stop([process], [], owner.events if owner is not None else [])
            raise
        result = subprocess.CompletedProcess(args, process.returncode, stdout, stderr)
        if check:
            result.check_returncode()
        owner = _boot.get() or _controller
        if owner is not None and not group_pids(process.pid):
            owner.processes.remove(process)
        return result


def check_output(args, **kwargs):
    return run(args, stdout=subprocess.PIPE, check=True, **kwargs).stdout


def group_pids(pgid):
    """Include descendants after their session leader exits; zombies cannot run."""
    found = []
    for path in Path('/proc').glob('[0-9]*/stat'):
        try:
            fields = path.read_text().rsplit(')', 1)[1].split()
            if fields[0] != 'Z' and int(fields[2]) == pgid:
                found.append(int(path.parent.name))
        except (OSError, ValueError, IndexError):
            continue
    return found


def stop(processes, scopes, events):
    """TERM all owned groups/scopes, wait once, KILL survivors, then reap.

    Scope kills are required too: systemd may start QEMU outside its wrapper's
    process group. Never infer scope death from the wrapper's return code.
    """
    errors = []
    def members():
        pids = {pid for process in processes for pid in group_pids(process.pid)}
        for host, unit, cgroup in scopes:
            try:
                if cgroup is None:
                    _, cgroup = host.verify(unit)
                pids.update(host.scope_pids(cgroup))
            except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
                message = str(error) or type(error).__name__
                if message not in errors:
                    errors.append(message)
        return sorted(pids)
    def send(signum):
        pids = members()
        for host, unit, _ in scopes:
            try:
                host.kill_scope(unit, signal.Signals(signum).name)
            except (OSError, subprocess.SubprocessError) as error:
                errors.append(str(error))
        for process in processes:
            if not group_pids(process.pid):
                continue
            try:
                os.killpg(process.pid, signum)
            except ProcessLookupError:
                pass
            except OSError as error:
                errors.append(str(error))
        for pid in pids:
            events.append({'pid': pid, 'signal': signal.Signals(signum).name})
    def wait():
        until = time.monotonic() + GRACE
        while True:
            for process in processes:
                process.poll()
            if not members() and not errors:
                return True
            if time.monotonic() >= until:
                return False
            time.sleep(.025)
    send(signal.SIGTERM)
    if not wait():
        send(signal.SIGKILL)
        wait()
    for process in processes:
        try:
            process.wait(timeout=1)
        except subprocess.TimeoutExpired:
            pass
    remaining = members()
    return {'clean': not remaining and not errors, 'remaining_children': remaining,
            'kill_errors': errors, 'signals': events}


class Boot:
    def __init__(self):
        self.processes = []
        self.scopes = []
        self.result = self.directory = None
        self.close = []
        self.events = []

    def finish(self, error):
        events = self.events
        cleanup = stop(self.processes, self.scopes, events)
        for close in self.close:
            try:
                close()
            except Exception as close_error:
                cleanup.setdefault('close_errors', []).append(str(close_error))
        for process in self.processes:
            if process.stdout:
                process.stdout.close()
        if self.result is None:
            return
        result = self.result
        result.update(outcome='interrupted' if interrupted() or isinstance(error, Interrupted) else 'fail',
                      reason=str(error) or type(error).__name__,
                      runner_exception={'type': type(error).__name__, 'text': str(error)},
                      cleanup=cleanup, operator_confirmation=False,
                      utc_end=datetime.now(timezone.utc).isoformat())
        if interrupted():
            result['interruption'] = {'signal': _controller.signum,
                                      'name': signal.Signals(_controller.signum).name}
        with (self.directory / 'cleanup.log').open('a') as log:
            for event in events:
                log.write('[runner] pid=%d signal=%s\n' % (event['pid'], event['signal']))
            for message in cleanup['kill_errors']:
                log.write('[runner] cleanup error: ' + message + '\n')
        path = self.directory / 'result.json'
        path.write_text(json.dumps(result, indent=2) + '\n')
        if _controller is not None:
            _controller.results.append((result, path))


def protected_boot(function):
    @wraps(function)
    def guarded(*args, **kwargs):
        owner = Boot()
        token = _boot.set(owner)
        try:
            return function(*args, **kwargs)
        except BaseException as error:
            # A first termination arriving during exception cleanup must not
            # cut that cleanup short either.
            with defer_interrupt():
                owner.finish(error)
            raise
        finally:
            _boot.reset(token)
    return guarded


def current_boot():
    return _boot.get()


def set_summary(path, suite):
    if _controller is not None:
        _controller.summary = (path, suite)


def write_interrupted_summary(controller):
    if not controller.signum or controller.summary is None:
        return
    path, suite = controller.summary
    # Keep this invocation's checkpoints; never import a previous invocation's
    # summary when interrupted before the first case completes.
    summary = {'schema_version': 1, 'suite': suite, 'cases': [], 'outcome': 'interrupted',
               'interruption': {'signal': controller.signum,
                                'name': signal.Signals(controller.signum).name}}
    if path.exists() and path.stat().st_mtime_ns >= controller.started_ns:
        summary['cases'] = json.loads(path.read_text()).get('cases', [])
    for result, result_path in controller.results:
        summary['cases'].append({'case': result['case'], 'run_id': result['run_id'],
                                 'outcome': result['outcome'], 'result': str(result_path),
                                 'evidence': result})
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name('.summary.%d.tmp' % os.getpid())
    temporary.write_text(json.dumps(summary, indent=2) + '\n')
    temporary.replace(path)
    path.with_suffix('.txt').write_text('INTERRUPTED: %s (%s)\n' %
                                      (suite, signal.Signals(controller.signum).name))
    if controller.events:
        with path.with_name('cleanup.log').open('a') as log:
            for event in controller.events:
                log.write('[runner] pid=%d signal=%s\n' % (event['pid'], event['signal']))


def protected_main(function):
    @wraps(function)
    def guarded(*args, **kwargs):
        global _controller
        controller = Boot()
        controller.signum = None
        controller.deferred = 0
        controller.unwinding = False
        controller.results = []
        controller.summary = None
        controller.started_ns = time.time_ns()
        previous = _controller
        _controller = controller
        handlers = {sig: signal.getsignal(sig) for sig in SIGNALS}
        def handle(signum, frame):
            if controller.signum is None:
                controller.signum = signum
            if not controller.deferred and not controller.unwinding:
                controller.unwinding = True
                raise Interrupted(controller.signum)
        try:
            try:
                for sig in SIGNALS:
                    signal.signal(sig, handle)
                status = function(*args, **kwargs)
            except Interrupted:
                status = None
            finally:
                controller.unwinding = True
                stop(controller.processes, [], controller.events)
                write_interrupted_summary(controller)
            return 128 + controller.signum if controller.signum else status
        finally:
            for sig, handler in handlers.items():
                signal.signal(sig, handler)
            _controller = previous
    return guarded

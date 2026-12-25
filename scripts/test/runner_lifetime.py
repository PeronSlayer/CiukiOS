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
import sys
import threading
import time

# Fixture builders are also imported as packages by standalone host tools.
# Both import spellings must share the runner's ownership controller.
sys.modules.setdefault('runner_lifetime', sys.modules[__name__])
sys.modules.setdefault('scripts.test.runner_lifetime', sys.modules[__name__])


SIGNALS = (signal.SIGTERM, signal.SIGINT, signal.SIGHUP)
GRACE = 2.0
_boot = ContextVar('runner_boot', default=None)
_controller = None


class Interrupted(BaseException):
    def __init__(self, signum):
        self.signum = signum
        super().__init__('runner interrupted by ' + signal.Signals(signum).name)


class Aborted(BaseException):
    """A main-thread exception is shutting down the worker pool."""


def interrupted():
    return _controller is not None and _controller.signum is not None


def checkpoint():
    if interrupted():
        raise Interrupted(_controller.signum)
    if _controller is not None and _controller.aborting:
        raise Aborted('runner worker pool aborted')


def interrupt_now(controller):
    controller.unwinding = True
    raise Interrupted(controller.signum)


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
                interrupt_now(controller)


@contextmanager
def ownership(*, cleanup=False):
    """Publish children/boots atomically against main-thread cancellation."""
    with defer_interrupt():
        if _controller is None:
            yield
        else:
            with _controller.registry_lock:
                if not cleanup:
                    checkpoint()
                yield


def spawn(args, *, _cleanup=False, **kwargs):
    """All long-lived helpers have their own session, just like QEMU."""
    with ownership(cleanup=_cleanup):
        process = subprocess.Popen(args, start_new_session=True, **kwargs)
        owner = _boot.get() or _controller
        if owner is not None:
            owner.processes.append(process)
    return process


def run(args, *, input=None, capture_output=False, timeout=None, check=False, _cleanup=False, **kwargs):
    """subprocess.run semantics with ownership surviving an asynchronous exception."""
    if _controller is None and _boot.get() is None:
        if input is not None:
            kwargs['input'] = input
        if capture_output:
            kwargs['capture_output'] = True
        if timeout is not None:
            kwargs['timeout'] = timeout
        if check:
            kwargs['check'] = True
        return subprocess.run(args, **kwargs)
    if input is not None:
        kwargs['stdin'] = subprocess.PIPE
    if capture_output:
        kwargs.update(stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    with managed_process(args, _cleanup=_cleanup, **kwargs) as process:
        stdout, stderr = process.communicate(input, timeout=timeout)
        result = subprocess.CompletedProcess(args, process.returncode, stdout, stderr)
        if check:
            result.check_returncode()
        return result


@contextmanager
def managed_process(args, **kwargs):
    """Unlike Popen.__exit__, stop the group before waiting on an exception."""
    process = spawn(args, **kwargs)
    try:
        yield process
    except BaseException:
        owner = _boot.get() or _controller
        with defer_interrupt():
            stop([process], [], owner.events if owner is not None else [])
        raise
    finally:
        # On cancellation the writer and its descendants have already stopped.
        process.__exit__(None, None, None)
        owner = _boot.get() or _controller
        with ownership(cleanup=True):
            if owner is not None and process in owner.processes and not group_pids(process.pid):
                owner.processes.remove(process)


def check_output(args, **kwargs):
    if _controller is None and _boot.get() is None:
        return subprocess.check_output(args, **kwargs)
    return run(args, stdout=subprocess.PIPE, check=True, **kwargs).stdout


def find_library(name):
    """Keep ctypes' implicit ldconfig/compiler/binutils children in one group."""
    if _controller is None and _boot.get() is None:
        import ctypes.util
        return ctypes.util.find_library(name)
    return json.loads(check_output([
        sys.executable, '-c',
        'import ctypes.util, json, sys; print(json.dumps(ctypes.util.find_library(sys.argv[1])))',
        name], text=True))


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
    processes, scopes = list(processes), list(scopes)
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
        self.completed = False

    def finish(self, error):
        if self.completed:
            return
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
        with (self.directory / 'cleanup.log').open('a') as log:
            for event in events:
                log.write('[runner] pid=%d signal=%s\n' % (event['pid'], event['signal']))
            for message in cleanup['kill_errors']:
                log.write('[runner] cleanup error: ' + message + '\n')
        path = self.directory / 'result.json'
        if _controller is not None:
            _controller.results.append((result, path))
            _controller.failed_results.append((result, path))
        refresh_interruption(result)
        path.write_text(json.dumps(result, indent=2) + '\n')


def refresh_interruption(result):
    if interrupted():
        result.update(outcome='interrupted',
                      interruption={'signal': _controller.signum,
                                    'name': signal.Signals(_controller.signum).name})


def stop_active(controller):
    # Never hold registry_lock while waiting for children or running control
    # helpers. Workers may need it to finish their own bounded teardown.
    with controller.cleanup_lock:
        with controller.registry_lock:
            owners = [controller, *controller.boots]
        for owner in owners:
            stop(owner.processes, owner.scopes, owner.events)


@contextmanager
def worker_guard():
    """Exit this guard BEFORE Executor.__exit__ joins blocked workers.

    Signal handlers only set state and raise; Python forbids taking thread
    locks in them. Group cleanup runs here in ordinary main-thread control
    flow, releasing even worker pipe reads before executor shutdown waits.
    """
    try:
        yield
    except BaseException:
        if _controller is not None:
            with defer_interrupt():
                _controller.aborting = True
                stop_active(_controller)
        raise


def complete_boot():
    """Commit completion with artifact deletion; caller holds ownership()."""
    owner = current_boot()
    owner.completed = True
    if _controller is not None:
        _controller.results.append((owner.result, owner.directory / 'result.json'))


def protected_boot(function):
    @wraps(function)
    def guarded(*args, **kwargs):
        owner = Boot()
        token = _boot.set(owner)
        try:
            with ownership():
                if _controller is not None:
                    _controller.boots.append(owner)
            return function(*args, **kwargs)
        except BaseException as error:
            # A first termination arriving during exception cleanup must not
            # cut that cleanup short either.
            with defer_interrupt():
                if _controller is None:
                    owner.finish(error)
                else:
                    with _controller.cleanup_lock:
                        owner.finish(error)
            raise
        finally:
            with ownership(cleanup=True):
                if _controller is not None and owner in _controller.boots:
                    _controller.boots.remove(owner)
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
        row = next((row for row in summary['cases'] if row.get('result') == str(result_path)), None)
        if row is None:
            row = {'case': result['case'], 'run_id': result['run_id'], 'result': str(result_path)}
            summary['cases'].append(row)
        row.update(outcome=result['outcome'], evidence=result)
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
        controller.aborting = False
        controller.results = []
        controller.failed_results = []
        controller.summary = None
        controller.boots = []
        controller.registry_lock = threading.RLock()
        controller.cleanup_lock = threading.RLock()
        controller.started_ns = time.time_ns()
        controller.finalizing = False
        previous = _controller
        _controller = controller
        handlers = {sig: signal.getsignal(sig) for sig in SIGNALS}
        def handle(signum, frame):
            if controller.signum is None:
                controller.signum = signum
            # A collector may have caught an earlier Interrupted. A new signal
            # must still escape it; only active cleanup defers further raises.
            if not controller.deferred and not controller.finalizing:
                interrupt_now(controller)
        try:
            caught = None
            status = None
            try:
                for sig in SIGNALS:
                    signal.signal(sig, handle)
                status = function(*args, **kwargs)
            except BaseException as error:
                caught = error
            finally:
                controller.finalizing = True
                with defer_interrupt():
                    controller.unwinding = True
                    stop_active(controller)
                    # A first signal can arrive during evidence I/O itself.
                    # Replay publication if that changed the interruption state;
                    # completed cases retain their verdict/artifact boundary.
                    while True:
                        signum = controller.signum
                        if signum:
                            for result, path in controller.failed_results:
                                refresh_interruption(result)
                                path.write_text(json.dumps(result, indent=2) + '\n')
                        write_interrupted_summary(controller)
                        if controller.signum == signum:
                            break
            if controller.signum:
                return 128 + controller.signum
            if caught is not None:
                raise caught
            return status
        finally:
            for sig, handler in handlers.items():
                signal.signal(sig, handler)
            _controller = previous
    return guarded

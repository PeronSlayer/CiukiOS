"""fx-triwin32 row 30: a real NetSurf process for HHCTRL's hosted view under H1.

HHCTRL (sdk/win32/help/help_browser.c) starts /Programs/netsurf and shows its
surface in a child window. build() links the host NetSurf (sdk/netsurf/build.py
--host) once more with the production surface driver it leaves out, over
memfd surfaces (tests/host/netsurf/native_surface.c). NativeBrowsers starts
that program for the confined adapter (h1_native.c, service request kind 9).
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import ctypes
import errno
import fcntl
import importlib.util
import os
from pathlib import Path
import signal
import struct
import subprocess
import time

ROOT = Path(__file__).resolve().parents[4]
HOST = ROOT / 'build/external/netsurf-host'
NATIVE_PATH = '/Programs/netsurf'
SPAWN, KILL, WAIT = range(3)
PIDFD_GETFD = 438   # pidfd_getfd(2), Linux 5.6


def build(out):
    """The host browser with the `ciuki` framebuffer; the recipe's cached tree is only read."""
    spec = importlib.util.spec_from_file_location('netsurf_recipe_help', ROOT / 'sdk/netsurf/build.py')
    recipe = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(recipe)
    recipe.build(host=True)
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    tree, prefix = HOST / 'source', HOST / 'prefix'
    flags = ['clang', '-std=gnu17', '-O2', '-Wall', '-Wextra', '-Werror', '-DCIUKI_NETSURF', '-D__ciuki__', '-DCIUKI_HOST', '-D_GNU_SOURCE',
             '-include', str(ROOT / 'tests/host/desktop/replay_base.h'), '-I' + str(HOST / 'native-headers'),
             '-I' + str(ROOT), '-I' + str(prefix / 'include'), '-I' + str(tree / 'libnsfb/src'),
             '-I' + str(tree / 'libnsfb/src/surface')]
    objects = []
    for source in (tree / 'libnsfb/src/surface/ciuki.c', ROOT / 'tests/host/netsurf/native_surface.c'):
        target = out / (source.stem + '.o')
        subprocess.run([*flags, '-c', str(source), '-o', str(target)], check=True, timeout=120)
        objects.append(target)
    # chrome.c defines these two itself in a host build (same initial values): its definitions win.
    subprocess.run(['llvm-objcopy', '--weaken-symbol=ciuki_browser_active', '--weaken-symbol=ciuki_browser_channel',
                    str(objects[0])], check=True, timeout=60)
    program = out / 'netsurf'
    browser = sorted((tree / 'netsurf/build/Linux-framebuffer').glob('*.o'))
    libraries = sorted((prefix / 'lib').glob('*.a'))
    subprocess.run(['clang', '-o', str(program), *map(str, [*browser, *objects]), '-Wl,-u,du_system_clipboard_text_set',
                    '-Wl,-u,du_system_clipboard_text_get', '-Wl,--start-group', *map(str, libraries), '-Wl,--end-group',
                    '-lm', '-lpthread'], check=True, timeout=300)
    return program


class NativeBrowsers:
    """Starts, signals and reaps the browser for one Services run."""
    def __init__(self, program, directory):
        self.program, self.directory = Path(program), Path(directory)
        self.directory.mkdir(parents=True, exist_ok=True)
        self.log = self.directory / 'netsurf.log'
        self.running, self.launches, self.statuses = set(), [], []
        self.libc = ctypes.CDLL(None, use_errno=True)

    def call(self, adapter, raw, cap):
        action, first, second = struct.unpack_from('<3I', raw)
        if action == SPAWN:
            return self.spawn(adapter, first, second, raw), b''
        if first not in self.running:
            return -errno.ECHILD if action == WAIT else -errno.ESRCH, b''
        if action == KILL:
            os.kill(first, second)
            return 0, b''
        if action == WAIT:
            return first, struct.pack('<i', self.wait(first, 20))
        return -errno.ENOSYS, b''

    def spawn(self, adapter, count, descriptors, raw):
        pairs = [struct.unpack_from('<2I', raw, 12 + 8 * i) for i in range(descriptors)]
        text = bytes(raw[12 + 8 * descriptors:]).split(b'\0')
        path, arguments = text[0].decode(), [x.decode() for x in text[1:1 + count]]
        if path != NATIVE_PATH:
            return -errno.ENOENT
        process = os.pidfd_open(adapter)
        mine, actions = [], []
        try:
            for source, target in pairs:
                # The adapter's own end, moved above every child number so that no dup2 replaces a later source.
                fd = self.libc.syscall(PIDFD_GETFD, process, source, 0)
                if fd < 0:
                    raise OSError(ctypes.get_errno(), 'pidfd_getfd')
                mine.append(fcntl.fcntl(fd, fcntl.F_DUPFD_CLOEXEC, 64))
                os.close(fd)
                actions.append((os.POSIX_SPAWN_DUP2, mine[-1], target))
            actions[:0] = [(os.POSIX_SPAWN_OPEN, 1, str(self.log), os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o644),
                           (os.POSIX_SPAWN_DUP2, 1, 2)]
            # The one host addition: where the image's /system/netsurf is on this machine.
            command = [*arguments, '--ciuki-resources=' + str(HOST / 'stage/system/netsurf')]
            pid = os.posix_spawn(str(self.program), command, {'HOME': str(self.directory)}, file_actions=actions)
        finally:
            os.close(process)
            for fd in mine:
                os.close(fd)
        self.running.add(pid)
        self.launches.append(arguments)
        return pid

    def wait(self, pid, seconds):
        deadline = time.monotonic() + seconds
        while True:
            done, status = os.waitpid(pid, os.WNOHANG)
            if done:
                self.running.discard(pid)
                self.statuses.append(status)
                return status
            if time.monotonic() > deadline:
                raise TimeoutError('the browser ignored its termination')
            time.sleep(0.005)

    def close(self):
        for pid in list(self.running):
            os.kill(pid, signal.SIGKILL)
            self.wait(pid, 10)

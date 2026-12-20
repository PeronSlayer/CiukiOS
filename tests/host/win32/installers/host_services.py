"""H1 installer service over copied records; no host shell, no PE emulation.

The i386 process retains its seccomp filter. A native parent supplies fixture
files, the real w32srv model, and actual child adapter processes. This module
is test-only and is never linked into CiukiOS or staged in an image.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import ctypes as C
from dataclasses import dataclass
from datetime import datetime, timezone
import errno
import fnmatch
import os
from pathlib import Path
import select
import socket
import shutil
import stat
import struct
import subprocess
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent
LIMIT = 1024 * 1024
# sdk/win32/include/w32/server.h W32R_MAX: the reply buffer apps/w32srv/protocol.c
# dispatches every request into, whatever the client's own capacity.
W32R_MAX = 65536 + 4096 + 1021 + 64
MAGIC = 0x32494643
REQUEST_TIMEOUT = 30
FILE, SYSTEM, PROCESS = 0x109, 0x10a, 0x10b
NPIPE_ARGS = 72   # src/kernel/include/ciuki/abi.h struct ciuki_npipe_args
OBJECT, WAIT = 0x100, 0x101
# fx-winerecord: SendMessage between two H1 processes (h1_game.c relay, request kind 7). The record is
# op, tid, peer, token, flags, bytes, value, error and the 28-byte struct ciuki_w32_message; the send's
# bytes follow it (START: the copied buffer; REPLY: WM_GETTEXT's output), as do GET's and POLL's.
RELAY = struct.Struct('<8I7I')
RELAY_START, RELAY_POLL, RELAY_CANCEL, RELAY_PENDING, RELAY_GET, RELAY_REPLY = range(1, 7)
# fx-xprocwin: PostMessage to a thread of another adapter process (POST), and the receiver's FETCH of the
# messages posted to it (the 28-byte struct ciuki_w32_message records, in order).
RELAY_POST, RELAY_FETCH = 7, 8
POSTED = struct.Struct('<7I')
POSTED_LIMIT = 10000   # Windows' per-queue posted-message limit (USERPostMessageLimit): ERROR_NOT_ENOUGH_QUOTA
RELAY_NOTIFY, RELAY_OUTPUT, RELAY_REPLIED = 1, 2, 4
RELAY_TOKEN = 0x80000000   # relayed tokens; an adapter's own send tokens count up from 1
RELAY_BYTES = 65536        # the kernel's copy limit of a send (src/kernel/proc/win32/message.c)


# fx-inst-engines: the native programs the image ships in /Programs (scripts/build_image.py, the image's own layout).
# The registry's file associations name them (apps/w32srv/defaults.c: txtfile -> "/Programs/ciuknote" "%1"), so a
# ShellExecute of a readme starts one. H1 has no native programs: such a launch gets a stand-in that has already
# exited with 0 (the user closed the viewer), and is counted in Services.native_launches.
import re as _re
NATIVE_PROGRAMS = frozenset(m.casefold() for m in _re.findall(r'"(/Programs/[A-Za-z0-9_.-]+)"\s*:',
                                                           (ROOT / 'scripts/build_image.py').read_text()))


# fx-oopcom: the CreateProcess creation flags the kernel's W32_PROCESS call accepts, read from the kernel header so
# the adapter can never accept a flag the guest refuses. H1 accepted DETACHED_PROCESS (combase's RPCSS and
# LocalServer32 starts) while the kernel answered ERROR_INVALID_PARAMETER: every out-of-process activation passed on
# H1 and failed on the T23 (InstallShield 6, boot 153: "iKernel.exe could not be launched. The parameter is
# incorrect."). W32_SPAWN_WIN16_ATTACH is kernel32-private and has no H1 meaning.
def _spawn_masks():
    text = _re.sub(r'/\*.*?\*/', '', (ROOT / 'src/kernel/include/ciuki/w32_core.h').read_text(), flags=_re.S)
    defines = dict(_re.findall(r'^#define\s+(W32_SPAWN_[A-Z0-9_]+)\s+((?:[^\n\\]|\\\n)+)', text, _re.M))

    def value(name):   # an OR of hexadecimal constants and other W32_SPAWN_ names, as the header writes them
        result = 0
        for term in defines[name].replace('\\\n', ' ').strip().strip('()').split('|'):
            term = term.strip().strip('()').strip()
            result |= value(term) if term.startswith('W32_SPAWN_') else int(term.rstrip('uU'), 16)
        return result
    return value('W32_SPAWN_CREATION_FLAGS') & ~value('W32_SPAWN_WIN16_ATTACH'), value('W32_SPAWN_PRIORITY_FLAGS')


SPAWN_CREATION_FLAGS, SPAWN_PRIORITY_FLAGS = _spawn_masks()


class _Exited:
    def __init__(self, pid):
        self.pid, self.returncode = pid, 0

    def poll(self):
        return 0

    def wait(self, timeout=None):
        return 0

    def kill(self):
        pass


class NativeStandIn:
    """A shipped native program started by a Win32 caller: exited at once with 0 (see NATIVE_PROGRAMS)."""
    def __init__(self, label, command, pid):
        self.process, self.output, self.command = _Exited(pid), '', command
        self.session = type('NativeSession', (), {'image': label, 'pid': pid})()

    def finish(self, timeout):
        return 0, ''


# fx-hlrun: the Liberation faces gdi32 loads as its system fonts.
FONTS = ROOT / 'assets/fonts/liberation'
FALLBACK_FONTS = ROOT / 'assets/fonts/fallback'


def build_bridge(out, fonts=False):
    """The fixture w32srv library. With fonts, the production font service
    (apps/w32srv/fonts.c, libfont, FreeType) answers gdi32's glyph requests,
    so windows render their text (Services(fonts=True) stages the faces)."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    sources = [ROOT / 'apps/w32srv' / (n + '.c') for n in
               ('registry', 'storage', 'directory', 'defaults', 'posix_io', 'progman', 'restart', 'shell_fs')]
    sources += [ROOT / 'apps/desktop/installer_registry.c', ROOT / 'apps/desktop/protocol.c', HERE / 'service_bridge.c',
                ROOT / 'apps/libdeskui/clipstore.c', HERE / 'clip_service.c',   # fx-bc-w32q: the desktop clipboard store
                HERE / 'h1_npipe.c']   # fx-inst-ikernel: call-102 named pipes shared by the run's processes
    flags = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include')]
    extra, link = [], []
    if fonts:
        import sys
        if str(ROOT) not in sys.path:
            sys.path.insert(0, str(ROOT))
        from sdk.freetype import build as freetype
        archive = freetype.build(out / 'freetype', flags=['-O2', '-fPIC'])
        extra = ['-DH1_FONTS', '-D_GNU_SOURCE', '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                 *freetype.includes()]
        sources += [ROOT / 'apps/w32srv/fonts.c', ROOT / 'sdk/libfont/font.c']
        link = [str(archive), '-lm']
    library = out / ('installer-services-fonts.so' if fonts else 'installer-services.so')
    subprocess.run([*flags, *extra, '-fPIC', '-shared', '-Wl,--no-undefined', *map(str, sources), *link,
                    '-o', str(library)], check=True)
    return library, flags, sources


class Registry:
    def __init__(self, library, root):
        self.lib = C.CDLL(str(library))
        signatures = {
            'create': (C.c_void_p, [C.c_char_p]),
            'destroy': (C.c_uint32, [C.c_void_p]),
            'exchange': (C.c_uint32, [C.c_void_p, C.c_uint32, C.c_void_p, C.c_uint32,
                                     C.c_void_p, C.c_uint32, C.POINTER(C.c_uint32)]),
            'exit': (C.c_uint32, [C.c_void_p, C.c_uint32]),
            'observe': (C.c_uint32, [C.c_void_p, C.c_uint32]),
            'restart_begin': (C.c_uint32, [C.c_void_p]),
            'restart_phase': (C.c_uint32, [C.c_void_p]),
            'restart_tick': (C.c_int, [C.c_void_p]),
            'restart_next': (C.c_uint32, [C.c_void_p, C.c_void_p, C.c_uint32]),
            'restart_end': (C.c_uint32, [C.c_void_p]),
            'probe_reset': (None, []),
            'probe_checkpoint': (C.c_int, [C.c_void_p, C.c_uint32, C.c_uint32, C.c_void_p, C.c_uint32]),
            'probe_publish': (C.c_uint32, [C.c_void_p, C.c_uint32]),
            'snapshot': (C.c_uint32, [C.c_void_p, C.c_void_p, C.c_uint32]),
            'fault': (None, [C.c_void_p, C.c_uint32]),
            'profile': (C.c_uint32, [C.c_void_p, C.c_char_p, C.c_char_p]),
            'clip': (C.c_uint32, [C.c_void_p, C.c_uint32, C.c_void_p, C.c_uint32,
                                 C.c_void_p, C.c_uint32, C.POINTER(C.c_uint32)]),
            # fx-xf5 round 3: a W32R_HIVE request with the hive's open files (service_bridge.c).
            'hive': (C.c_uint32, [C.c_void_p, C.c_uint32, C.c_int, C.c_int, C.c_void_p, C.c_uint32,
                                 C.c_void_p, C.c_uint32, C.POINTER(C.c_uint32)]),
        }
        for name, (result, args) in signatures.items():
            function = getattr(self.lib, 'installer_service_' + name)
            function.restype, function.argtypes = result, args
            setattr(self, '_' + name, function)
        # fx-inst-ikernel: the named-pipe broker (h1_npipe.c).
        self._np_call = self.lib.h1np_call
        self._np_call.restype = C.c_int32
        self._np_call.argtypes = [C.c_uint32, C.c_uint32, C.c_void_p, C.c_char_p, C.c_void_p, C.c_uint32, C.c_uint32]
        self._np_exit = self.lib.h1np_exit
        self._np_exit.restype, self._np_exit.argtypes = None, [C.c_uint32]
        self._np_live = self.lib.h1np_live
        self._np_live.restype, self._np_live.argtypes = C.c_uint32, []
        self.lock = threading.RLock()
        self.trace = []
        self.ctx = self._create(os.fsencode(root))
        if not self.ctx:
            raise RuntimeError('w32srv fixture initialization failed')

    def select_profile(self, name, root):
        """fx-scinst: the logon's profile selection (service_bridge.c installer_service_profile);
        0 or the registry service's Win32 error."""
        with self.lock:
            return self._profile(self.ctx, name.encode(), root.encode())

    def clip(self, pid, raw, cap):
        """fx-bc-w32q: one desktop clipboard request (service_bridge.c installer_service_clip)."""
        if not 0 <= cap <= LIMIT or len(raw) > LIMIT:
            return 87, b''
        with self.lock:
            out, used = C.create_string_buffer(max(cap, 1)), C.c_uint32()
            error = self._clip(self.ctx, pid, raw, len(raw), out, cap, C.byref(used))
            return error, out.raw[:used.value]

    def hive_exchange(self, pid, fds, raw, cap):
        """fx-xf5 round 3: RegLoadKey/RegUnLoadKey's request with the session's open hive file and log
        (host descriptors, -1 none), as the broker receives them over the kernel link (service_bridge.c
        installer_service_hive)."""
        if not 0 <= cap <= LIMIT or len(raw) > LIMIT:
            return 87, b''
        with self.lock:
            room = max(cap, W32R_MAX)
            out, used = C.create_string_buffer(room), C.c_uint32()
            error = self._hive(self.ctx, pid, fds[0], fds[1], raw, len(raw), out, room, C.byref(used))
            self.trace.append(bytes(raw))
            if not error and used.value > cap:
                return 13, b''
            return error, out.raw[:used.value]

    def exchange(self, pid, raw, cap):
        if not 0 <= cap <= LIMIT or len(raw) > LIMIT:
            return 87, b''
        with self.lock:
            # fx-filedlg: as the production service (protocol.c wr_packet)
            # the request is dispatched into a W32R_MAX reply; a reply larger
            # than the client's buffer is the client's ERROR_INVALID_DATA
            # (sdk/win32/ntdll/server.c exchange). With the client's capacity
            # here, every atom request (which needs W32R_DATA + W32R_NAME of
            # room) failed with 87, unlike the guest: GlobalAddAtom, and with
            # it COMCTL32's SetWindowSubclass, never worked on this host.
            room = max(cap, W32R_MAX)
            out, used = C.create_string_buffer(room), C.c_uint32()
            error = self._exchange(self.ctx, pid, raw, len(raw), out, room, C.byref(used))
            if used.value > room:
                raise RuntimeError('registry reply exceeds copied buffer')
            if len(raw) >= 40 and struct.unpack_from('<I', raw, 4)[0] in (2, 4, 6, 7):
                self.trace.append(bytes(raw))
            if not error and used.value > cap:
                return 13, b''
            return error, out.raw[:used.value]

    def npipe(self, pid, raw, cap):
        """fx-inst-ikernel: one call-102/close/dup/fcntl gate call of a pipe
        descriptor (h1_game.c npipe_gate): nr, ecx, edx, the 72-byte
        ciuki_npipe_args, its name bytes, then the WRITE data. The reply is
        the record and the READ/PEEK bytes; status H1_NP_BLOCK (-1000) asks
        the adapter to retry with its lock released."""
        if len(raw) < 12 + NPIPE_ARGS:
            return -22, b''
        nr, ecx, edx = struct.unpack_from('<3I', raw)
        args = C.create_string_buffer(bytes(raw[12:12 + NPIPE_ARGS]), NPIPE_ARGS)
        action, name_bytes, size = (struct.unpack_from('<I', raw, 12 + i)[0] for i in (8, 20, 48))
        at = 12 + NPIPE_ARGS
        named = nr == 102 and action in (1, 2, 5)
        name = bytes(raw[at:at + name_bytes]) if named else None
        if named:
            if name_bytes > 256 or len(raw) < at + name_bytes:
                return -22, b''
            at += name_bytes
        data = None
        if nr == 102 and action == 10:      # WRITE: the bytes follow
            if len(raw) != at + size:
                return -22, b''
            data = C.create_string_buffer(bytes(raw[at:]), max(size, 1))
        elif nr == 102 and action in (6, 9):  # PEEK/READ: room for the bytes
            if size > LIMIT - NPIPE_ARGS or cap < NPIPE_ARGS + size:
                return -22, b''
            data = C.create_string_buffer(max(size, 1))
        status = self._np_call(pid, nr, args, name, data, ecx, edx)
        out = args.raw[:NPIPE_ARGS]
        if not status and nr == 102 and action in (6, 9):
            result = struct.unpack_from('<I', out, 52)[0]
            out += data.raw[:min(result, size)]
        return status, out

    def npipe_exit(self, pid):
        self._np_exit(pid)

    def npipe_live(self):
        return self._np_live()

    def observe(self, stage):
        with self.lock:
            return self._observe(self.ctx, stage)

    def snapshot(self):
        with self.lock:
            out = C.create_string_buffer(LIMIT)
            used = self._snapshot(self.ctx, out, len(out))
        if not used: raise RuntimeError('registry snapshot bounds')
        raw, at, result = out.raw[:used], 0, {}
        while at < len(raw):
            kind, hive, pn, nn, type_, dn = struct.unpack_from('<6I', raw, at)
            at += 24
            path = raw[at:at + pn].decode(); at += pn
            name = raw[at:at + nn].decode(); at += nn
            data = raw[at:at + dn]; at += dn
            key = ('HKLM', 'HKU', 'HKCC', 'HKDD')[hive] + '\\' + path
            if kind: key += '@' + name
            result[key.casefold()] = [type_, data.hex()] if kind else 'key'
        return result

    def close(self):
        with self.lock:
            if self.ctx:
                error = self._destroy(self.ctx)
                self.ctx = None
                if error:
                    raise RuntimeError(f'hive flush failed: {error}')


@dataclass
class Handle:
    kind: int
    value: object
    name: str = ''
    share: int = 7
    access: int = 0
    flags: int = 0


# fx-hlis5: FAT 8.3 aliases (Microsoft FAT32 File System Specification 1.03,
# "The Basis-Name Generation Algorithm" and "The Numeric-Tail Generation
# Algorithm"), which the kernel's GetShortPathName returns for long names
# (src/kernel/proc/win32/files.c W32_F_FULLPATH flags 1, px_node alias).
SHORT_CHARS = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789$%'-_@~`!(){}^#&")


def short_aliases(names):
    """{name: 8.3 spelling} for one directory: a valid 8.3 name is its own
    spelling; a long name gets BASIS~N.EXT with the first numeric tail not
    already taken, the names taken in sorted order."""
    def valid(part, limit):
        return 0 < len(part) <= limit and all(c.upper() in SHORT_CHARS for c in part)

    def clean(part):
        return ''.join(c if c in SHORT_CHARS else '_' for c in part.upper().replace(' ', '').replace('.', ''))
    result, taken = {}, set()
    ordered = sorted(names, key=str.casefold)
    for name in ordered:
        stem, dot, ext = name.rpartition('.') if '.' in name.lstrip('.') else (name, '', '')
        if valid(stem, 8) and (not dot or valid(ext, 3)):
            result[name] = name
            taken.add(name.casefold())
    for name in ordered:
        if name in result:
            continue
        stem, dot, ext = name.rpartition('.') if '.' in name.lstrip('.') else (name, '', '')
        basis, extension = clean(stem.lstrip('.')) or '_', clean(ext)[:3]
        for tail in range(1, 1000000):
            suffix = '~%d' % tail
            alias = basis[:8 - len(suffix)] + suffix + ('.' + extension if extension else '')
            if alias.casefold() not in taken:
                break
        result[name] = alias
        taken.add(alias.casefold())
    return result


def winerror(error):
    return {errno.ENOENT: 2, errno.ENOTDIR: 3, errno.EACCES: 5, errno.EPERM: 5,
            errno.EBADF: 6, errno.EEXIST: 183, errno.ENOSPC: 112,
            errno.ENOTEMPTY: 145, errno.EROFS: 19, errno.ENAMETOOLONG: 206,
            errno.EINVAL: 87}.get(error.errno, 31)


def ready(sock, event, deadline):
    poll = select.poll()
    poll.register(sock.fileno(), event)
    while True:
        milliseconds = None
        if deadline is not None:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError('H1 transport deadline')
            milliseconds = max(1, int(remaining * 1000))
        if poll.poll(milliseconds):
            return


def receive(sock, count, deadline=None, partial=None):
    if deadline is None and sock.gettimeout() is not None:
        deadline = time.monotonic() + sock.gettimeout()
    result = bytearray() if partial is None else partial
    while len(result) < count:
        ready(sock, select.POLLIN, deadline)
        try:
            part = os.read(sock.fileno(), count - len(result))
        except BlockingIOError:
            continue
        if not part:
            if not result:
                return None
            raise EOFError('truncated H1 service message')
        result += part
    return bytes(result)


def send(sock, raw):
    deadline = time.monotonic() + (sock.gettimeout() or REQUEST_TIMEOUT)
    remaining = memoryview(raw)
    while remaining:
        ready(sock, select.POLLOUT, deadline)
        try:
            count = os.write(sock.fileno(), remaining)
        except BlockingIOError:
            continue
        if count <= 0:
            raise EOFError('closed H1 service transport')
        remaining = remaining[count:]


class SendRelay:
    """fx-winerecord: the kernel's send records for a send whose receiver is a thread of another adapter
    process of the run (src/kernel/proc/win32/message.c message_call; Wine 10.0 server/queue.c send_message
    finds the receiver by thread ID in any process). Microsoft, SendMessage: "If the specified window was
    created by a different thread, the system switches to that thread"; "Messages sent between threads are
    processed only when the receiving thread executes message retrieval code"; the sender is blocked and
    "will process incoming nonqueued messages while waiting". One adapter process knows only its own threads
    (h1_game.c sent_message), so START hands the record here; the receiver's process asks for its pending
    sends (PENDING, GET), REPLY stores the result and the sender's POLL collects it. H1 thread IDs are the
    adapter threads' Linux TIDs, so a receiver's process is the live session whose process has that TID.
    When a process ends, its sends are dropped and the sends it had not answered complete with
    ERROR_SERVICE_NOT_ACTIVE (1062), as w32_messages_thread_died and w32_queue_destroy do."""
    def __init__(self, service):
        self.service = service
        self.sends = {}
        self.posted = {}   # fx-xprocwin: (receiver pid, tid) -> posted ciuki_w32_message tuples, in order
        self.next = 1
        self.lock = threading.Lock()

    def owner(self, tid):
        for session in list(self.service.sessions):
            if (session.pid and not session.closed and not session.terminating and tid and
                    os.path.exists(f'/proc/{session.pid}/task/{tid}')):
                return session
        return None

    @staticmethod
    def refused(message, flags, bytes_, lparam, foreign):
        """The kernel's refusals of a send's message (message_call START/SEND/NOTIFY), or 0."""
        pointer, string = message in (0xc, 0xd, 0x4a), message in (0x1a, 0x1b)
        if bytes_ > RELAY_BYTES or (not pointer and not string and bytes_) or (pointer and not bytes_):
            return 87
        if flags & RELAY_NOTIFY and string and (bytes_ or lparam) and foreign:
            return 1159   # ERROR_MESSAGE_SYNC_ONLY
        if string and not bytes_ and lparam and foreign:
            return 87
        if foreign and message in (1, 0x81, 0x24, 0x2b, 0x2c, 0x46, 0x47, 0x83):
            return 87
        return 0

    def call(self, pid, raw, cap):
        if len(raw) < RELAY.size:
            return -22, b''
        op, tid, peer, token, flags, bytes_, value, error, *message = RELAY.unpack_from(raw)
        data = bytes(raw[RELAY.size:])
        reply = lambda **f: RELAY.pack(*(f.get(k, v) for k, v in zip(
            ('op', 'tid', 'peer', 'token', 'flags', 'bytes', 'value', 'error'),
            (op, tid, peer, token, flags, bytes_, value, error))), *f.get('message', message))
        with self.lock:
            if op == RELAY_START:
                receiver = self.owner(peer)
                if not receiver or receiver.pid == pid:
                    return 0, reply(token=0, error=1444)
                output = message[1] == 0xd
                if output and data or not output and len(data) != bytes_:
                    return -22, b''
                refusal = self.refused(message[1], flags, bytes_, message[3], True)
                if refusal:
                    return 0, reply(token=0, error=refusal)
                if not output and message[1] in (0x1a, 0x1b) and bytes_ and data[-1]:
                    return 0, reply(token=0, error=87)   # an unterminated copied string
                token = RELAY_TOKEN | self.next
                self.next = self.next % 0x7fffffff + 1
                self.sends[token] = {'sender': (pid, tid), 'receiver': (receiver.pid, peer),
                                     'notify': bool(flags & RELAY_NOTIFY), 'output': output, 'bytes': bytes_,
                                     'message': message, 'buffer': bytearray(data if not output else bytes_),
                                     'delivered': False, 'replied': False, 'value': 0, 'error': 0}
                return 0, reply(token=token, error=0)
            if op == RELAY_POST:
                # fx-xprocwin: the kernel's W32_MSG_POST towards a thread of another process (message.c):
                # 1444 without such a thread, 87 for a pointer message, 1159 for a string message with one.
                receiver = self.owner(peer)
                if not receiver or receiver.pid == pid:
                    return 0, reply(error=1444)
                if message[1] in (0xc, 0xd, 0x4a):
                    return 0, reply(error=87)
                if message[1] in (0x1a, 0x1b) and message[3]:
                    return 0, reply(error=1159)
                queue = self.posted.setdefault((receiver.pid, peer), [])
                if len(queue) >= POSTED_LIMIT:
                    return 0, reply(error=1816)
                queue.append(tuple(message))
                return 0, reply(error=0)
            if op == RELAY_FETCH:
                queue = self.posted.get((pid, tid), [])
                count = min(len(queue), bytes_ // POSTED.size, (cap - RELAY.size) // POSTED.size)
                taken, self.posted[(pid, tid)] = queue[:count], queue[count:]
                return 0, reply(value=count, bytes=count * POSTED.size, error=0) + b''.join(
                    POSTED.pack(*m) for m in taken)
            if op == RELAY_PENDING:
                # value: how many wait; token: the newest, so the adapter marks a send it has not seen yet
                # as new input (QS_SENDMESSAGE in its changed bits, as the kernel's enqueue does).
                # fx-xprocwin: bytes, how many posted messages wait.
                waiting = [key for key, s in self.sends.items() if s['receiver'] == (pid, tid) and not s['delivered']]
                return 0, reply(value=len(waiting), token=max(waiting, default=0), error=0,
                                bytes=len(self.posted.get((pid, tid), [])))
            if op == RELAY_GET:
                for key, s in self.sends.items():
                    if s['receiver'] != (pid, tid) or s['delivered']:
                        continue
                    if bytes_ < s['bytes']:
                        return 0, reply(token=0, bytes=s['bytes'], error=122)
                    if RELAY.size + s['bytes'] > cap:
                        return -22, b''
                    s['delivered'] = True
                    return 0, reply(token=key, bytes=s['bytes'], error=0, message=s['message']) + bytes(s['buffer'])
                return 0, reply(token=0, bytes=0, error=0)
            s = self.sends.get(token)
            if op == RELAY_REPLY:
                if not s or s['receiver'] != (pid, tid) or not s['delivered'] or s['replied']:
                    return 0, reply(error=6)
                if s['output']:
                    if len(data) > s['bytes']:
                        return 0, reply(error=87)
                    s['buffer'][:len(data)] = data
                s['value'], s['replied'] = value, True
                if s['notify']:
                    del self.sends[token]
                return 0, reply(error=0)
            if not s or s['sender'] != (pid, tid):
                return 0, reply(error=6)
            if op == RELAY_CANCEL:
                del self.sends[token]
                return 0, reply(token=0, error=0)
            if op == RELAY_POLL:
                if not s['replied']:
                    return 0, reply(flags=0, error=0)
                del self.sends[token]
                out = bytes(s['buffer']) if s['output'] and not s['error'] else b''
                if RELAY.size + len(out) > cap:
                    return -22, b''
                return 0, reply(token=0, flags=RELAY_REPLIED, value=s['value'], error=s['error'],
                                bytes=len(out)) + out
            return -22, b''

    def exited(self, pid):
        with self.lock:
            for key in [k for k in self.posted if k[0] == pid]:
                del self.posted[key]   # fx-xprocwin: a dead queue's posted messages go with it
            for key, s in list(self.sends.items()):
                if s['sender'][0] == pid:
                    del self.sends[key]
                elif s['receiver'][0] == pid and not s['replied']:
                    if s['notify']:
                        del self.sends[key]
                    else:
                        s['replied'], s['error'] = True, 1062


class Services:
    def __init__(self, root, library, program=None, fonts=False):
        self.root = Path(root).resolve()
        self.program = program
        for name in ('C/WINDOWS/TEMP', 'C/WINDOWS/SYSTEM', 'C/WINDOWS/SYSTEM32',
                     'C/WINDOWS/Desktop', 'C/WINDOWS/Start Menu/Programs',
                     'C/Program Files', 'C/System/Win32/Fixtures', 'D', 'hives'):
            (self.root / name).mkdir(parents=True, exist_ok=True)
        if fonts:
            # fx-hlrun: as the image stages them, the pinned system faces
            # in C:\WINDOWS\FONTS for gdi32 (a library built with
            # build_bridge(fonts=True) rasterises them from FONTS).
            (self.root / 'C/WINDOWS/FONTS').mkdir(parents=True, exist_ok=True)
            # fx-bc-w32q round 3: the image's /System/fonts holds the Liberation
            # faces and the pinned fallback faces (Wine's Symbol, the Wingdings
            # replacement, DejaVu Sans; the image script stages both folders);
            # H1 stages the same set.
            system = self.root / 'System/fonts'
            system.mkdir(parents=True, exist_ok=True)
            for face in [*FONTS.glob('*.ttf'), *FALLBACK_FONTS.glob('*.ttf')]:
                for target in (self.root / 'C/WINDOWS/FONTS' / face.name, system / face.name):
                    if not target.is_file():
                        shutil.copyfile(face, target)
            os.environ['CIUKI_H1_FONTS'] = str(system)
        self.registry = Registry(library, self.root)
        self.sessions, self.children, self.failures, self.trace = [], [], [], []
        self.named = {}
        self.locks = {}                     # fx-inst-msi: path -> [(description, start, length, exclusive)]
        self.metadata = {}
        # fx-xf5 round 3 (lead decision 3): the FAT attribute byte (0x27 bits) of each file object the
        # adapter created or changed, (st_dev, st_ino) -> attributes, kept as the kernel's VFS keeps them
        # in the directory entry (it follows a rename; Session.fat_attributes).
        self.attributes = {}
        self.lock = threading.RLock()
        self.next_pid = 100
        self.disk_full = False
        self.wait_timeout_once = False
        self.request_timeout = REQUEST_TIMEOUT
        self.spawning = threading.local()   # fx-hlis5: STARTUPINFO of the spawn in progress
        self.environment = None             # fx-hlis5: session environment block, None: fixed
        # fx-instexit round 2: the kernel's session views of a logon session, (logical, physical) DOS
        # spellings (src/kernel/fs/native_namespace.inc, scope 3); none: the Windows 98 machine tree.
        self.views = ()
        self.native_launches = []           # fx-inst-engines: (image, command) of native program stand-ins
        self.relay = SendRelay(self)        # fx-winerecord: sends to a thread of another adapter process

    def session(self, cwd='C:\\WINDOWS\\TEMP'):
        with self.lock:
            self.next_pid += 1
            result = Session(self, self.next_pid, cwd)
            self.sessions.append(result)
            return result

    def native_stand_in(self, image, command):
        """A NativeStandIn for a shipped native program (NATIVE_PROGRAMS), None for any other image."""
        if image.replace('\\', '/').casefold() not in NATIVE_PROGRAMS:
            return None
        with self.lock:
            self.next_pid += 1
            child = NativeStandIn(image, command, 0x40000000 + self.next_pid)
            self.native_launches.append((image, command))
            self.trace.append(('spawn-native', image, child.process.pid))
        return child

    def start(self, image, command, cwd='C:\\WINDOWS\\TEMP', flags=0, desktop=False):
        native = self.native_stand_in(image, command)
        if native:
            return native
        Session(self, 0, cwd).path(image).stat()  # fail before allocating child handles
        # fx-bc-w32q round 4: a child of a program that has the desktop has
        # it too (game-exec), as every program on the image's desktop does.
        return self.start_adapter(['game-exec' if desktop else 'installer-exec', image, command], image, cwd, flags)

    def start_adapter(self, arguments, label, cwd='C:\\WINDOWS\\TEMP', flags=0):
        if self.program is None:
            raise RuntimeError('an H1 executable is required for child creation')
        parent, child = socket.socketpair()
        session = self.session(cwd)
        # Inherited handles (bInheritHandles): same numbers in the child; a file descriptor is duplicated
        # (it shares the offset, as an inherited Windows file handle does), other objects are shared.
        for number, h in (getattr(self.spawning, 'inherit', None) or {}).items():
            session.handles[number] = Handle(h.kind, os.dup(h.value) if h.kind == 7 else h.value, h.name, h.share,
                                             h.access, h.flags)
            session.next_handle = max(session.next_handle, number)
        log = tempfile.TemporaryFile(dir=self.root)
        try:
            process = subprocess.Popen([str(self.program), *arguments,
                                        str(child.fileno())], pass_fds=(child.fileno(),),
                                       stdout=log, stderr=subprocess.STDOUT,
                                       start_new_session=bool(flags & 0x200))
        except BaseException:
            parent.close(); log.close()
            raise
        finally:
            child.close()
        # The PE learns its process identity from the adapter (its Linux
        # PID); w32srv authenticates window records by the caller's PID, so
        # the serving session carries that same identity. Nothing has been
        # dispatched for this session yet.
        with self.lock:
            session.pid = process.pid
            session.image = label  # the parent image directory of its own spawns
            session.desktop = arguments[0] == 'game-exec'  # its children get the desktop too
            session.startup = getattr(getattr(self, 'spawning', None), 'startup', None)
        worker = threading.Thread(target=session.serve, args=(parent,), daemon=True)
        result = Child(process, worker, log, session)
        with self.lock:
            self.children.append(result)
            self.trace.append(('spawn', label, process.pid))
        worker.start()
        return result

    def run(self, image, args='', timeout=120):
        command = '"' + image + '"' + (' ' + args if args else '')
        child = self.start(image, command)
        code, output = child.finish(timeout)
        if self.failures:
            raise RuntimeError(str(self.failures))
        return code, output

    def restart(self, checkpoint=lambda: None, interrupt=lambda event: None):
        """Production journal/Wininit/RunOnce sequence; observe while durable."""
        reg = self.registry
        with reg.lock:
            error = reg._restart_begin(reg.ctx)
        if error:
            raise RuntimeError(f'restart begin {error}')
        checkpoint()
        interrupt('journal_persisted')
        for _ in range(1024):
            with reg.lock:
                if reg._restart_phase(reg.ctx) != 1:
                    break
                reg._restart_tick(reg.ctx)
            interrupt('wininit_tick')
        else:
            raise RuntimeError('restart WININIT made no progress')
        interrupt('wininit_retired')
        for _ in range(128):
            command = C.create_string_buffer(2048)
            with reg.lock:
                error = reg._restart_next(reg.ctx, command, len(command))
            if error == 259:
                break
            if error:
                raise RuntimeError(f'RunOnce handoff {error}')
            text = command.value.decode('utf-8')
            interrupt('runonce_consumed')
            image = text[1:text.index('"', 1)] if text.startswith('"') else text.split()[0]
            code, output = self.start(image, text).finish(60)
            if code:
                raise RuntimeError(f'RunOnce child {code}: {output}')
            interrupt('runonce_executed')
        else:
            raise RuntimeError('unbounded RunOnce queue')
        with reg.lock:
            error = reg._restart_end(reg.ctx)
        if error:
            raise RuntimeError(f'restart end {error}')

    def close(self):
        errors = []
        # Kill every live descendant before joining any service thread: a
        # parent's thread may be serving an INFINITE wait on a child (the
        # IS5 bootstrap waits for its engine) and only returns once that
        # child has exited too.
        for child in list(self.children):
            try:
                if child.process.poll() is None:
                    child.session.terminating = True
                    child.process.kill()
            except Exception as error:
                errors.append(repr(error))
        for child in list(self.children):
            try:
                child.finish(10)
            except Exception as error:
                errors.append(repr(error))
        for session in self.sessions:
            try:
                session.close()
            except Exception as error:
                errors.append(repr(error))
        try:
            temporary = list((self.root / 'C/WINDOWS/TEMP').iterdir())
        except Exception as error:
            errors.append(repr(error)); temporary = []
        for path in temporary:
            try:
                if path.is_dir() and not path.is_symlink(): shutil.rmtree(path)
                else: path.unlink()
            except Exception as error:
                errors.append(repr(error))
        try:
            self.registry.close()
        except Exception as error:
            errors.append(repr(error))
        if errors or self.failures:
            raise RuntimeError(str(errors + self.failures))

    def assert_quiescent(self, temporary=()):
        for child in self.children:
            if child.process.poll() is not None: child.finish(10)
        alive = [c.process.pid for c in self.children if c.process.poll() is None or c.worker.is_alive()]
        if alive:
            raise AssertionError(f'surviving installer descendants: {alive}')
        actual = {p.relative_to(self.root / 'C/WINDOWS/TEMP').as_posix()
                  for p in (self.root / 'C/WINDOWS/TEMP').rglob('*')}
        if actual != set(temporary):
            raise AssertionError(f'unexpected temporary files: {actual ^ set(temporary)}')

    def finish_descendants(self, timeout=60):
        deadline = time.monotonic() + timeout
        index = 0
        while index < len(self.children):
            code, output = self.children[index].finish(max(0.001, deadline - time.monotonic()))
            if code: raise AssertionError(f'descendant exit {code}: {output}')
            index += 1


class OpenedProcess:
    """fx-comclean: a process handle from OpenProcess. It waits on and queries
    the process as the creator's handle does, but leaves the child's output
    log to its creator (Child.finish reads it once)."""
    def __init__(self, child):
        self.child, self.process = child, child.process

    @property
    def terminated(self):
        return self.child.terminated

    def finish(self, timeout):
        self.process.wait(timeout=timeout)
        return self.process.returncode, None


class Child:
    def __init__(self, process, worker, log, session):
        self.process, self.worker, self.log, self.session = process, worker, log, session
        self.output = None
        self.terminated = None   # fx-comclean: TerminateProcess's exit code (the host process is killed)

    def finish(self, timeout):
        try:
            self.process.wait(timeout=timeout)
        except subprocess.TimeoutExpired as error:
            self.session.terminating = True
            self.process.kill(); self.process.wait()
            error.add_note('H1 timeout: ' + self.session.diagnostic())
            raise
        self.worker.join(timeout=10)
        if self.worker.is_alive():
            raise RuntimeError('H1 service thread did not stop')
        if self.output is None:
            self.log.seek(0)
            self.output = self.log.read().decode('utf-8', errors='replace')
            self.log.close()
        return self.process.returncode, self.output


class Session:
    def __init__(self, service, pid, cwd):
        self.service, self.pid, self.cwd = service, pid, cwd
        self.handles, self.next_handle = {}, 0x100
        self.terminating = False
        self.closed = False                 # fx-winerecord: ended (SendRelay routes nothing to it)
        self.desktop = False
        self.last_operation = 'none'
        self.last_reply = 'none'
        self.pending_header, self.pending_payload = bytearray(), bytearray()
        self.expected_payload = None

    def search(self, image):
        """The kernel's CreateProcess search (src/kernel/proc/win32/process.c,
        the Windows order): an explicit path is used as given; a bare name,
        with .exe appended when it has no extension, is looked up in the
        parent's image directory, the parent's current directory,
        C:\\WINDOWS\\SYSTEM and C:\\WINDOWS. The adapter's loader would treat a
        bare name as a DLL search (fx-is5boot: the IS5 engine's final launch).
        fx-inst-engines: an explicit path gets .exe too when its last component
        has no extension, as the kernel's executable() does; KERNEL32's
        unquoted command-line split search ("C:\\Program Files\\X\\uninstall /x")
        tries "C:\\Program" first, which Windows looks up as C:\\Program.exe."""
        if not image:
            return image
        last = image.replace('/', '\\').replace(':', '\\').rsplit('\\', 1)[-1]
        if '.' not in last and image[0] == '/' and image[1:2] not in ('/', '\\'):
            # A native program ("/Programs/ciuknote") by its own name first, as the kernel's executable() tries it.
            if image.casefold() in NATIVE_PROGRAMS:
                return image
            try:
                if self.path(image).is_file():
                    return image
            except OSError:
                pass
        name = image if '.' in last else image + '.exe'
        if any(c in image for c in '\\/:'):
            return name
        parent = getattr(self, 'image', '') or ''
        directories = [parent.rsplit('\\', 1)[0]] if '\\' in parent else []
        directories += [self.cwd, 'C:\\WINDOWS\\SYSTEM', 'C:\\WINDOWS']
        for directory in directories:
            candidate = directory.rstrip('\\') + '\\' + name
            try:
                if self.path(candidate).is_file():
                    return self.fullpath(candidate)
            except OSError:
                continue
        return image

    def short_path(self, full):
        """GetShortPathName of an existing path: each component in its 8.3
        spelling, no trailing separator (the kernel walks the resolved
        nodes, src/kernel/proc/win32/files.c W32_F_FULLPATH)."""
        parts = [x for x in full[3:].split('\\') if x]
        spelled = full[:3]
        for i, part in enumerate(parts):
            directory = self.path(spelled)
            if not directory.is_dir():
                raise FileNotFoundError(errno.ENOENT, 'short path')
            names = [p.name for p in directory.iterdir()]
            match = [n for n in names if n.casefold() == part.casefold()]
            if not match:
                match = [n for n, alias in short_aliases(names).items() if alias.casefold() == part.casefold()]
            if not match:
                raise FileNotFoundError(errno.ENOENT, 'short path')
            spelled += ('\\' if i else '') + short_aliases(names)[match[0]]
        return spelled

    # fx-xf5 round 3 (lead decision 3): FAT attributes with the kernel's VFS semantics
    # (src/kernel/proc/win32/files.c W32_F_OPEN/W32_F_ATTR/W32_F_DELETE/W32_F_MOVE,
    # src/kernel/proc/posixpath.c px_open/px_rename, src/kernel/fs/fat.c): SetFileAttributes keeps
    # attributes & 0x27; a new file has the archive bit, or exactly the 0x27 bits CreateFile names; a write
    # or a truncation sets the archive bit; a read-only file refuses an open for writing or deleting, a
    # DeleteFile and a rename (ERROR_ACCESS_DENIED). A host file the adapter never touched has none, or
    # the read-only bit when the fixture made it read-only on the host (a CD, a protected folder).
    def fat_attributes(self, st):
        stored = self.service.attributes.get((st.st_dev, st.st_ino))
        if stored is None:
            return 0 if st.st_mode & 0o222 else 1
        return stored

    def archive(self, fd):
        st = os.fstat(fd)
        self.service.attributes[(st.st_dev, st.st_ino)] = self.fat_attributes(st) | 0x20

    def forget_attributes(self, st):
        self.service.attributes.pop((st.st_dev, st.st_ino), None)

    def add(self, handle):
        self.next_handle += 4
        self.handles[self.next_handle] = handle
        return self.next_handle

    def fullpath(self, name):
        name = name.replace('/', '\\')
        if len(name) >= 778 or '\0' in name:
            raise OSError(errno.ENAMETOOLONG, 'guest path')
        if name.startswith('\\\\'):
            raise PermissionError(errno.EACCES, 'UNC outside fixture')
        if len(name) >= 2 and name[1] == ':':
            drive, rest = name[0].upper(), name[2:]
            if rest and not rest.startswith('\\'):
                raise OSError(errno.EINVAL, 'drive-relative path unsupported')
        else:
            drive = self.cwd[0]
            rest = name if name.startswith('\\') else self.cwd[2:] + '\\' + name
        if drive not in 'CD':
            raise PermissionError(errno.EACCES, 'fixture drive')
        parts = []
        for part in rest.split('\\'):
            if part in ('', '.'):
                continue
            if part == '..':
                if parts:
                    parts.pop()
            else:
                if ':' in part:
                    raise OSError(errno.EINVAL, 'invalid component')
                parts.append(part)
        return drive + ':\\' + '\\'.join(parts)

    def path(self, name, writing=False):
        full = self.fullpath(name)
        # fx-instexit round 2: a session view, as the kernel resolves it (nl_namespace_map: complete
        # components, compared without case; the rest of the path follows the target).
        for source, target in getattr(self.service, 'views', ()):
            if full.casefold() == source.casefold() or full.casefold().startswith(source.casefold() + '\\'):
                full = target + full[len(source):]
                break
        if writing and full[0] == 'D':
            raise PermissionError(errno.EACCES, 'read-only CD fixture drive')
        if writing and (full[3:].casefold() == 'system' or full[3:].casefold().startswith('system\\') or full[3:] == ''):
            raise PermissionError(errno.EACCES, 'protected system store')
        current = self.service.root / full[0]
        for part in full[3:].split('\\'):
            if not part:
                continue
            if current.is_dir():
                names = [p.name for p in current.iterdir()]
                matches = [n for n in names if n.casefold() == part.casefold()]
                if matches:
                    part = matches[0]
                elif '~' in part:
                    # fx-hlis5: an 8.3 alias (GetShortPathName) names its long entry.
                    matches = [n for n, alias in short_aliases(names).items() if alias.casefold() == part.casefold()]
                    if matches:
                        part = matches[0]
            current /= part
            if current.is_symlink():
                raise PermissionError(errno.EACCES, 'symlink outside fixture')
        return current

    def handle_path(self, h, writing=False):
        # A handle follows the object through renames. Never trust its old
        # spelling for authority; /proc is adapter-only, not PE I/O. An
        # unlinked open object still has valid descriptor-based metadata.
        current = os.readlink(f'/proc/self/fd/{h.value}')
        if not os.fstat(h.value).st_nlink and current.endswith(' (deleted)'):
            current = current[:-10]
        current = Path(current)
        try:
            relative = current.relative_to(self.service.root)
        except ValueError:
            raise PermissionError(errno.EACCES, 'handle outside fixture') from None
        parts = relative.parts
        if not parts or parts[0] not in ('C', 'D'):
            raise PermissionError(errno.EACCES, 'handle outside fixture drive')
        return self.path(parts[0] + ':\\' + '\\'.join(parts[1:]), writing)

    def close(self):
        errors = []
        self.closed = True
        self.service.relay.exited(self.pid)  # fx-winerecord: its sends end, as at a kernel thread exit
        with self.service.lock:
            for handle in list(self.handles):
                try: self.close_handle(handle)
                except Exception as error: errors.append(repr(error))
        if self.service.registry.ctx:
            with self.service.registry.lock:
                self.service.registry._exit(self.service.registry.ctx, self.pid)
        self.service.registry.npipe_exit(self.pid)   # its pipe descriptors close, as at a kernel exit
        if errors: raise RuntimeError(str(errors))

    def close_handle(self, handle):
        h = self.handles.pop(handle)
        if h.kind == 7:
            os.close(h.value)
            # The description's byte-range locks end with it (Windows
            # releases a handle's locks when it is closed).
            locks = self.service.locks.get(h.name, [])
            locks[:] = [lock for lock in locks if lock[0] != id(h)]
            if h.flags & 0x04000000 and not any(other.kind == 7 and other.name == h.name
                                                 for session in self.service.sessions
                                                 for other in session.handles.values()):
                try:
                    gone = os.stat(h.name)
                    os.unlink(h.name)
                    self.forget_attributes(gone)
                except FileNotFoundError:
                    pass
        if h.kind in (3, 4) and h.name:
            if not any(other.value is h.value for session in self.service.sessions
                       for other in session.handles.values()):
                self.service.named.pop((h.kind, h.name.casefold()), None)

    @staticmethod
    def string(raw, offset):
        if not offset:
            return None
        if offset >= len(raw):
            raise ValueError('pointer offset outside message')
        end = raw.find(0, offset)
        if end < 0 or end - offset >= 32768:
            raise ValueError('unterminated copied string')
        return bytes(raw[offset:end]).decode('utf-8')

    def describe(self, op, raw):
        """Names in a complete kind-1 request: the FILE path, the spawned image."""
        try:
            if op == FILE and len(raw) >= 72:
                named = self.string(raw, struct.unpack_from('<I', raw, 24)[0])
                return ' path=' + repr(named) if named is not None else ''
            if op == PROCESS and len(raw) >= 72:
                spawned = self.string(raw, struct.unpack_from('<I', raw, 16)[0])
                return ' image=' + repr(spawned) if spawned is not None else ''
        except ValueError:
            pass
        return ''

    @staticmethod
    def describe_registry(raw):
        if len(raw) < 40:
            return ''
        fields = struct.unpack_from('<10I', raw)
        text = f' key=0x{fields[2]:x}'
        if len(raw) >= 40 + fields[7] + fields[8]:
            text += (' path=' + repr(bytes(raw[40:40 + fields[7]]).rstrip(b'\0').decode('utf-8', 'replace')) +
                     ' name=' + repr(bytes(raw[40 + fields[7]:40 + fields[7] + fields[8]]).rstrip(b'\0').decode('utf-8', 'replace')))
        return text

    @staticmethod
    def reply_error(out, status):
        if status != 0:
            return ''
        if len(out) >= 72:
            op = struct.unpack_from('<I', out, 8)[0]
            index = {FILE: 17, PROCESS: 15, OBJECT: 15, WAIT: 12, SYSTEM: 11}.get(op)
            if index is not None and len(out) >= (index + 1) * 4:
                return f' error={struct.unpack_from("<I", out, index * 4)[0]}'
        elif len(out) >= 8:
            return f' error={struct.unpack_from("<I", out, 4)[0]}'
        return ''

    def diagnostic(self):
        return (f'last served operation={self.last_operation}; last reply={self.last_reply}; '
                f'partial header={len(self.pending_header)}/16:{self.pending_header[:128].hex()}; '
                f'partial payload={len(self.pending_payload)}/{self.expected_payload}:'
                f'{self.pending_payload[:128].hex()}')

    def serve(self, sock):
        try:
            with sock:
                sock.setblocking(False)
                while True:
                    self.pending_header, self.pending_payload = bytearray(), bytearray()
                    self.expected_payload = None
                    kind = None
                    complete = False
                    detail = ''
                    try:
                        # One deadline covers the header and the entire body;
                        # a peer dribbling bytes cannot reset it indefinitely.
                        deadline = time.monotonic() + self.service.request_timeout
                        header = receive(sock, 16, deadline, self.pending_header)
                        if header is None:
                            break
                        magic, kind, size, cap = struct.unpack('<4I', header)
                        self.expected_payload = size
                        if magic != MAGIC or size > LIMIT or cap > LIMIT:
                            raise ValueError('invalid H1 frame')
                        raw = receive(sock, size, deadline, self.pending_payload)
                        if raw is None:
                            raise EOFError('missing H1 payload')
                        complete = True
                        operation = f'kind={kind} size={size} cap={cap}'
                        if kind == 1 and len(raw) >= 20:
                            op, action = struct.unpack_from('<I', raw, 8)[0], struct.unpack_from('<I', raw, 16)[0]
                            operation += f' op=0x{op:x} action={action}'
                            detail = self.describe(op, raw)
                        elif kind == 2 and len(raw) >= 8:
                            operation += f' registry_op={struct.unpack_from("<I", raw, 4)[0]}'
                            detail = self.describe_registry(raw)
                        self.last_operation = operation
                        status, out = self.dispatch(kind, raw, cap)
                        if len(out) > cap:
                            raise ValueError('oversized H1 reply')
                    except Exception as error:
                        # A session the test is ending may be killed between
                        # two requests (fx-hlrun: a polling wait loop).
                        if self.terminating and isinstance(error, (BrokenPipeError, ConnectionResetError, EOFError)):
                            break
                        status, out = (-errno.ETIMEDOUT if isinstance(error, TimeoutError)
                                       else -errno.EINVAL if isinstance(error, (ValueError, struct.error))
                                       else -errno.EIO), b''
                        with self.service.lock:
                            self.service.failures.append((self.pid, repr(error), self.diagnostic()))
                    # Even a malformed/truncated/timed-out request receives one
                    # error reply. After incomplete framing close the stream:
                    # late bytes cannot safely become another request header.
                    sock.settimeout(self.service.request_timeout)
                    send(sock, struct.pack('<iI', status, len(out)) + out)
                    self.last_reply = f'status={status} bytes={len(out)}'
                    # fx-inst-ikernel: a pipe call that would block is
                    # retried by the adapter, and a polling wait (timeout 0,
                    # h1_game.c thread_wait) repeats every millisecond: neither
                    # is traced (a DCOM installer made millions, and the trace
                    # list outgrew the memory cap).
                    polled = (complete and kind == 1 and len(raw) >= 36 and
                              struct.unpack_from('<I', raw, 8)[0] == WAIT and not struct.unpack_from('<I', raw, 32)[0])
                    # fx-winerecord: a relayed send is traced when it starts; its polls are not
                    polled = polled or (complete and kind == 7 and len(raw) >= 4 and
                                        struct.unpack_from('<I', raw)[0] != RELAY_START)
                    if not (kind == 6 and status == -1000) and not polled:
                        with self.service.lock:
                            # f5-15B: the sixth element names the request (paths,
                            # spawned image, registry path/name) and the reply's
                            # Win32 error; the operation string is unchanged.
                            self.service.trace.append(('reply', self.pid, self.last_operation, status, len(out),
                                                       detail + self.reply_error(out, status)))
                    if not complete:
                        break
        except BaseException as error:
            if not (self.terminating and isinstance(error, (BrokenPipeError, ConnectionResetError, EOFError))):
                with self.service.lock:
                    self.service.failures.append((self.pid, repr(error)))
        finally:
            try:
                self.close()
            except Exception as error:
                with self.service.lock:
                    self.service.failures.append((self.pid, repr(error)))

    def dispatch(self, kind, raw, cap):
        if not 0 <= cap <= LIMIT or len(raw) > LIMIT or (kind == 1 and cap < len(raw)):
            return -22, b''
        if kind == 2:
            return self.service.registry.exchange(self.pid, raw, cap)
        if kind == 8:  # fx-xf5 round 3: W32R_HIVE with the hive's open files (h1_services.c h1_installer_hive)
            if len(raw) < 8:
                return -22, b''
            fds = []
            for number in struct.unpack_from('<2I', raw, 0):
                h = self.handles.get(number) if number else None
                if number and (h is None or h.kind != 7):
                    return 6, b''   # ERROR_INVALID_HANDLE, as the kernel's GIVE (EBADF)
                fds.append(h.value if h else -1)
            return self.service.registry.hive_exchange(self.pid, fds, bytes(raw[8:]), cap)
        if kind == 5:  # fx-bc-w32q: desktop clipboard (h1_game.c DESK_V3_CLIPBOARD)
            error, out = self.service.registry.clip(self.pid, raw, cap)
            return (0 if not error else -int(error)), out
        if kind == 6:  # fx-inst-ikernel: a named-pipe gate call (h1_npipe.c)
            return self.service.registry.npipe(self.pid, raw, cap)
        if kind == 7:  # fx-winerecord: a send to a thread of another adapter process (h1_game.c relay)
            return self.service.relay.call(self.pid, raw, cap)
        if kind == 9:  # fx-triwin32: a native child process (tests/host/win32/wine/h1_native.c), when the test has one
            native = getattr(self.service, 'native', None)
            return native.call(self.pid, raw, cap) if native else (-errno.ENOSYS, b'')
        if kind == 3:  # startup cwd, copied before any PE executes
            return 0, self.cwd.encode() + b'\0'
        if kind == 4:
            # fx-hlis5: the creator's STARTUPINFO flags/show and the session
            # environment (h1_services.c h1_installer_init); none: fixed values.
            startup = getattr(self, 'startup', None)
            environment = getattr(self.service, 'environment', None)
            if not startup and environment is None:
                return -22, b''
            flags, show = startup or (0, 0)
            return 0, struct.pack('<II', flags, show) + (environment or b'')
        if kind != 1 or len(raw) < 16:
            return -22, b''
        version, size, op, reserved = struct.unpack_from('<4I', raw)
        expected = {FILE: 72, PROCESS: 72, OBJECT: 72, WAIT: 56, SYSTEM: 48}
        if version != 1 or reserved or expected.get(op) != size or len(raw) < size:
            return -22, b''
        data = bytearray(raw)
        a = list(struct.unpack_from('<' + 'I' * (size // 4), raw))
        try:
            if op == FILE:
                with self.service.lock:
                    self.file(a, data)
            elif op == PROCESS:
                image, command, cwd = (self.string(raw, a[i]) for i in (4, 5, 6))
                # The reused advpack launches its waited child with
                # CREATE_DEFAULT_ERROR_MODE | CREATE_NEW_PROCESS_GROUP.
                # Each adapter starts with fresh core DLL error-mode state.
                # fx-inst-engines: also the priority classes (0x20 normal, 0x40 idle, 0x80 high) and
                # CREATE_SUSPENDED (0x4), which Jazz Jackrabbit 2's uninstaller combines (0x44) to
                # re-launch a temporary copy of itself. H1 starts a suspended child at once (the
                # adapter has no cross-process thread control); a parent that finishes configuring the
                # child before ResumeThread is the one case this approximates.
                # bInheritHandles (a[9]) is honoured as the kernel does (process.c w32_handles_inherit): the child
                # gets, under the same numbers, every handle created inheritable (a file opened with the 0x10000
                # flag, an object created with the inherit flag). The Gentee uninstaller re-launches a temporary
                # copy of itself with bInheritHandles = TRUE; the host refused it ("Can't run process ...").
                # fx-oopcom: exactly the kernel's mask (SPAWN_CREATION_FLAGS, w32_core.h), with its one-priority-class
                # rule; combase starts RPCSS.EXE and every LocalServer32 EXE with DETACHED_PROCESS.
                priority = a[10] & SPAWN_PRIORITY_FLAGS
                if a[10] & ~SPAWN_CREATION_FLAGS or priority & (priority - 1) or a[9] not in (0, 1):
                    self.service.trace.append(('spawn-refused', hex(a[10]), a[9]))
                    raise OSError(errno.EINVAL, 'unsupported spawn flags/inheritance')
                # fx-hlis5: the caller's STARTUPINFO (flags, show) for the
                # child's parameters; bit 31 marks a supplied record.
                spawning = getattr(self.service, 'spawning', None)
                if spawning is not None:
                    spawning.startup = (a[16] & 0xffff, (a[16] >> 16) & 0x7fff) if a[16] & 0x80000000 else None
                    spawning.inherit = {number: h for number, h in self.handles.items()
                                        if a[9] and (h.kind == 7 and h.flags & 0x10000 or h.kind in (1, 2, 3, 4) and h.flags & 1)}
                try:
                    child = self.service.start(self.search(image), command, cwd or self.cwd, a[10],
                                               desktop=self.desktop)
                finally:
                    if spawning is not None:
                        spawning.startup = None
                        spawning.inherit = None
                a[11], a[12] = self.add(Handle(1, child)), self.add(Handle(2, child))
                a[13], a[14], a[15] = child.process.pid, child.process.pid, 0
            elif op == OBJECT:
                with self.service.lock:
                    self.object(a, raw)
            elif op == WAIT:
                self.wait(a, raw)
            elif op == SYSTEM:
                self.system(a)
        except (OSError, KeyError) as error:
            index = {FILE: 17, PROCESS: 15, OBJECT: 15, WAIT: 12, SYSTEM: 11}[op]
            a[index] = 6 if isinstance(error, KeyError) else winerror(error)
        struct.pack_into('<' + 'I' * len(a), data, 0, *a)
        return 0, bytes(data)

    def file(self, a, raw):
        action, handle, path, path2, offset, count = a[4:10]
        writing = action in (8, 9, 10, 11, 12, 13) or (action == 1 and
            (bool(a[10] & 0x40010000) or bool(a[13] & 0x04000000) or a[12] in (1, 2, 4, 5)))
        name = self.string(raw, path)
        # As the kernel (src/kernel/proc/win32/files.c open_always_read,
        # fx-installers): OPEN_ALWAYS (4) for reading an existing file opens
        # it without writing, also on a read-only CD; only creating a missing
        # file writes. Setup self-extractors open their own image this way
        # (fx-instcensus: InstallShield SFX on D: failed with 19).
        open_always_read = (action == 1 and a[12] == 4 and not a[10] & 0x40010000 and
                            not a[13] & 0x04000000 and name is not None)
        if open_always_read:
            try:
                open_always_read = self.path(name, False).exists()
            except OSError:
                open_always_read = False
            writing = writing and not open_always_read
        p = self.path(name, writing) if name is not None else None
        def output(data):
            if not offset or offset > len(raw) or len(data) > count or count > len(raw) - offset:
                raise OSError(errno.EINVAL, 'output outside copied buffer')
            raw[offset:offset + len(data)] = data
        a[16], a[17] = 0, 0
        if action == 1:
            # fx-instcensus: FILE_FLAG_DELETE_ON_CLOSE as the kernel does
            # (files.c delete_on_close): the file goes when its last handle
            # closes. NSIS 2.x opens its unpacked data block that way; the
            # earlier refusal (120) ended every NSIS setup with exit 2.
            access, share, disposition = a[10:13]
            exists = p.exists()
            if disposition not in range(1, 6):
                raise OSError(errno.EINVAL, 'disposition')
            # fx-inst-engines: a directory opens only with FILE_FLAG_BACKUP_SEMANTICS (0x02000000), OPEN_EXISTING, no
            # write access and no delete-on-close; anything else is ERROR_ACCESS_DENIED, as the kernel answers
            # (src/kernel/proc/win32/files.c W32_F_OPEN, Windows 95/98 CreateFile cannot open a directory as a file).
            # The host opened the CD root for the Blizzard Storm setup (Diablo shareware), whose ReadFile then
            # failed with 31 and ended in "SFile read error" instead of treating the open as a missing file.
            if exists and p.is_dir() and (not a[13] & 0x02000000 or disposition != 3 or access & 0x40000000 or
                                          a[13] & 0x04000000):
                a[17] = 5
                return
            for session in self.service.sessions:
                for h in session.handles.values():
                    if h.kind == 7 and h.name == str(p) and ((access & 0x80000000 and not h.share & 1) or
                        (access & 0x40000000 and not h.share & 2) or
                        (h.access & 0x80000000 and not share & 1) or (h.access & 0x40000000 and not share & 2)):
                        a[17] = 32
                        return
            if exists and not p.is_dir():
                fat = self.fat_attributes(p.stat())
                if fat & 1 and (access & 0x40000000 or access & 0x10000 or a[13] & 0x04000000):
                    a[17] = 5   # fx-xf5 round 3: a read-only file (px_open EACCES, W32_F_OPEN's delete check)
                    return
                if disposition == 2 and fat & 6 and (a[13] & 6) != (fat & 6):
                    a[17] = 5   # CREATE_ALWAYS over a hidden or system file without the same bits
                    return
            flags = os.O_RDWR if access & 0x40000000 and access & 0x80000000 else os.O_WRONLY if access & 0x40000000 else os.O_RDONLY
            flags |= {1: os.O_CREAT | os.O_EXCL, 2: os.O_CREAT | os.O_TRUNC,
                      3: 0, 4: 0 if open_always_read else os.O_CREAT, 5: os.O_TRUNC}[disposition]
            try:
                fd = os.open(p, flags, 0o600)
            except FileExistsError:
                a[17] = 80
                return
            a[16] = self.add(Handle(7, fd, str(p), share, access, a[13]))
            if not exists:
                created = os.fstat(fd)   # fx-xf5 round 3: FAT create, then the 0x27 bits CreateFile names
                self.service.attributes[(created.st_dev, created.st_ino)] = (a[13] & 0x27) or 0x20
            elif disposition in (2, 5):
                self.archive(fd)
            if exists and disposition in (2, 4):
                a[17] = 183
            self.service.trace.append(('open', str(p), disposition))
        elif action in (2, 3, 4, 5, 6):
            h = self.handles[handle]
            if h.kind != 7:
                raise KeyError(handle)
            if action in (3, 5):
                self.handle_path(h, True)
            if action in (2, 3):
                if action == 2:
                    data = os.pread(h.value, count, a[14] | a[15] << 32) if a[13] & 0x10000 else os.read(h.value, count)
                    # ReadFile with nNumberOfBytesToRead == 0 succeeds with 0
                    # bytes (Windows; the kernel's W32_F_READ does the same).
                    # The adapter copies no buffer for it, so there is no
                    # output region to validate. NSIS 2.51's MoveFileOnReboot
                    # reads the whole freshly created, empty WININIT.INI.
                    if count: output(data)
                    a[16] = len(data)
                else:
                    if self.service.disk_full:
                        raise OSError(errno.ENOSPC, 'injected full fixture volume')
                    if offset > len(raw) or count > len(raw) - offset:
                        raise OSError(errno.EINVAL, 'input outside copied buffer')
                    data = bytes(raw[offset:offset + count])
                    a[16] = os.pwrite(h.value, data, a[14] | a[15] << 32) if a[13] & 0x10000 else os.write(h.value, data)
                    if a[16]: self.archive(h.value)
                    self.service.trace.append(('write', h.name, a[16]))
            elif action == 4:
                position = a[14] | a[15] << 32
                if position & (1 << 63): position -= 1 << 64
                position = os.lseek(h.value, position, a[13])
                a[14], a[15] = position & 0xffffffff, position >> 32
            elif action == 5:
                os.ftruncate(h.value, os.lseek(h.value, 0, os.SEEK_CUR))
                self.archive(h.value)
            else:
                os.fsync(h.value)
        elif action in (7, 8, 9):
            fd = None
            if p is None:
                h = self.handles[handle]
                if h.kind != 7:
                    raise KeyError(handle)
                p = self.handle_path(h, action in (8, 9))
                fd = h.value
            try:
                st = p.stat() if fd is None else os.fstat(fd)
            except FileNotFoundError:
                # fx-scinst, as the kernel's W32_F_STAT: a name below a missing folder is
                # ERROR_PATH_NOT_FOUND (3), a missing name in an existing folder 2.
                if action == 7 and fd is None and not p.parent.is_dir():
                    a[17] = 3
                    return
                raise
            target = (st.st_dev, st.st_ino)
            metadata = self.service.metadata.get(target)
            if action == 7:
                output(self.info(st, p.name if p else '', metadata, self.fat_attributes(st)))
            elif action == 8:
                self.service.attributes[target] = a[13] & 0x27   # fx-xf5 round 3: W32_F_ATTR keeps flags & 39
                mode = st.st_mode
                mode = mode & ~0o222 if a[13] & 1 else mode | 0o200
                if fd is None: os.chmod(p, mode)
                else: os.fchmod(fd, mode)
            else:
                if not offset or count not in (832, 844, 848) or offset > len(raw) or count > len(raw) - offset:
                    raise OSError(errno.EINVAL, 'timestamp input')
                # 848 = sizeof(struct ciuki_w32_file_info) since fx-ntfsreparse (reparse_tag);
                # 844 = sizeof(struct ciuki_w32_file_info) since f5-12B amendment 4
                # (file_id and volume_serial appended); 832 is the pre-identity layout.
                current = list(struct.unpack_from('<5H', self.info(st, '', metadata), 12))
                incoming = struct.unpack_from('<5H', raw, offset + 12)
                for mask, indices in ((1, (0, 1)), (2, (2,)), (4, (3, 4))):
                    if a[13] & mask:
                        for index in indices: current[index] = incoming[index]
                self.service.metadata[target] = current
        elif action in (10, 11):
            for session in self.service.sessions:
                for h in session.handles.values():
                    if h.kind == 7 and h.name == str(p) and not h.share & 4:
                        a[17] = 32
                        return
            if action == 10:
                st = p.stat()
                if not stat.S_ISDIR(st.st_mode) and self.fat_attributes(st) & 1:
                    a[17] = 5   # fx-xf5 round 3: W32_F_DELETE refuses a read-only file
                    return
                p.unlink()
                self.forget_attributes(st)
            else:
                target = self.path(self.string(raw, path2), True)
                if target.exists() and not a[13] & 1:
                    a[17] = 183
                    return
                if self.fat_attributes(p.stat()) & 1:
                    a[17] = 5   # fx-xf5 round 3: px_rename refuses a read-only file (EACCES)
                    return
                p.rename(target)
        elif action == 12:
            # The kernel (src/kernel/proc/win32/files.c, W32_F_MKDIR): a missing parent is
            # ERROR_PATH_NOT_FOUND (3), not ERROR_FILE_NOT_FOUND (2); setup programs create
            # the parent and retry on exactly that code (the RollerCoaster Tycoon demo setup
            # failed with "a file or files could not be copied" on 2).
            try:
                p.mkdir()
            except FileNotFoundError:
                a[17] = 3
                return
        elif action == 13:
            st = p.stat()
            p.rmdir()
            self.forget_attributes(st)
        elif action == 14:
            if not p.is_dir(): raise NotADirectoryError(errno.ENOTDIR, 'cwd')
            self.cwd = self.fullpath(name)
        elif action in (15, 16):
            full = self.cwd if action == 15 else self.fullpath(name)
            if action == 16 and a[13] & 1:
                full = self.short_path(full)
            text = full.encode() + b'\0'
            a[16] = len(text)
            if len(text) > count: a[17] = 122
            else: output(text)
        elif action in (17, 18):
            if action == 17:
                pattern = p.name.casefold()
                wanted = '*' if pattern == '*.*' else pattern
                # Win32 *.* also matches names with no dot.
                matches = sorted(((q.name, q) for q in p.parent.iterdir() if fnmatch.fnmatchcase(q.name.casefold(),
                    wanted)), key=lambda q: q[0].casefold())
                # fx-wormsauto: a FAT subdirectory lists "." and ".." first
                # (the kernel's vfs_find_first returns its directory entries);
                # a search of an empty subdirectory therefore never fails.
                # IMAGEHLP's SearchTreeForFile stops at the first failing
                # FindFirstFile, so without them the Worms CD autorun never
                # found the installed Flash Player under C:\WINDOWS.
                if p.parent.parent != self.service.root:
                    matches = [(dot, p.parent) for dot in ('.', '..') if fnmatch.fnmatchcase(dot, wanted)] + matches
                if not matches: a[17] = 2; return
                handle = self.add(Handle(13, iter(matches)))
                a[16] = handle
            try: name, entry = next(self.handles[handle].value)
            except StopIteration: a[17] = 18; return
            st = entry.stat()
            output(self.info(st, name, None, self.fat_attributes(st)))
        elif action in (20, 21):
            # fx-inst-msi: W32_F_LOCK/W32_F_UNLOCK (LockFile[Ex]/UnlockFile[Ex]),
            # byte-range locks of one open file description as the kernel
            # keeps them (src/kernel/proc/win32/files.c): flags bit 1
            # exclusive; a lock overlapping another description's
            # exclusive lock, or an exclusive lock overlapping any other,
            # fails with ERROR_LOCK_VIOLATION (H1 never blocks, as with
            # LOCKFILE_FAIL_IMMEDIATELY); unlock names an exact range or fails
            # with ERROR_NOT_LOCKED. Structured storage (OLE32 StgCreateDocfile,
            # StgOpenStorage) takes these locks on every compound file.
            h = self.handles[handle]
            if h.kind != 7:
                raise KeyError(handle)
            if not h.access & 0xc0000000 or a[13] & ~3:
                a[17] = 87
                return
            start, length = a[14] | a[15] << 32, count | a[11] << 32
            locks = self.service.locks.setdefault(h.name, [])
            if action == 21:
                for lock in locks:
                    if lock[:3] == (id(h), start, length):
                        locks.remove(lock)
                        return
                a[17] = 158
                return
            exclusive = bool(a[13] & 2)
            if length and any(start < s + n and s < start + length and (exclusive or other)
                              for _, s, n, other in locks if n):
                a[17] = 33
                return
            locks.append((id(h), start, length, exclusive))
        elif action == 19:
            free = 128 * 1024 * 1024
            # fx-redsw32: the whole struct ciuki_w32_disk_info (160 bytes since fx-ntfsbeta
            # round 2, a 100-byte label; 124 since fx-cxrevcd): filesystem_flags at +156 as the
            # kernel answers a FAT volume (files.c W32_F_DISK, FILE_CASE_PRESERVED_NAMES |
            # FILE_UNICODE_ON_DISK); KERNEL32 now returns it as is.
            output(struct.pack('<10I100s16sI', 12, 3, 0x4349554b, 4096, 512, 255,
                               free, 0, 256 * 1024 * 1024, 0, b'CIUKI-FIXTURE', b'FAT32', 2 | 4))
        else:
            a[17] = 120

    @staticmethod
    def info(st, name, metadata=None, fat=None):
        size = st.st_size if not stat.S_ISDIR(st.st_mode) else 0
        if fat is None:
            fat = 0 if st.st_mode & 0o222 else 1
        # fx-xf5 round 3: the kernel's file_info, the entry's attributes or FILE_ATTRIBUTE_NORMAL alone.
        attributes = (16 if stat.S_ISDIR(st.st_mode) else 0) | (fat & 0x27) or 128
        def dos_date(value):
            t = datetime.fromtimestamp(value, timezone.utc)
            if t.year < 1980: return 33, 0
            return (min(t.year, 2107) - 1980) << 9 | t.month << 5 | t.day, t.hour << 11 | t.minute << 5 | t.second // 2
        create_date, create_time = dos_date(st.st_ctime)
        access_date, _ = dos_date(st.st_atime)
        write_date, write_time = dos_date(st.st_mtime)
        dates = metadata or (create_date, create_time, access_date, write_date, write_time)
        return struct.pack('<III5HBB768s40s', attributes, size & 0xffffffff, size >> 32,
                           *dates, 0, 0, name.encode(), b'')

    def object(self, a, raw):
        action, kind, handle = a[4:7]
        a[15] = 0
        if action in (1, 2) and kind in (3, 4, 5):
            name = self.string(raw, a[11])
            value = {'set': bool(a[12]) or kind == 4, 'manual': bool(a[13]) or kind == 4}
            if kind == 5:
                # fx-wormsauto: semaphores as the kernel keeps them
                # (src/kernel/proc/win32/objects.c: 0 < maximum <= INT32_MAX,
                # initial <= maximum; signaled while the count is positive).
                # The Visual Basic 5 runtime creates its App.PrevInstance
                # semaphore at start-up and quits without it.
                if action == 1 and (not a[13] or a[13] > 0x7fffffff or a[12] > a[13]):
                    a[15] = 87
                    return
                value = {'set': a[12] > 0, 'manual': True, 'count': a[12], 'maximum': a[13]}
            if name:
                key = (kind, name.casefold())
                if action == 2 and key not in self.service.named:
                    a[15] = 2
                    return
                if key in self.service.named:
                    value = self.service.named[key]
                    if action == 1: a[15] = 183
                else: self.service.named[key] = value
            a[14] = self.add(Handle(kind, value, name or '', flags=a[10] & 1))
        elif action == 2 and kind == 1:
            # fx-comclean: OpenProcess by id, as the kernel opens a process's
            # identity object (src/kernel/proc/win32/objects.c: SYNCHRONIZE and
            # query access to any process, error 6 for an unknown id). H1 ids
            # are the Linux PIDs of the sessions; the newest one wins.
            with self.service.lock:
                found = [c for c in self.service.children if c.process.pid == a[12]]
            if not found:
                a[15] = 6
                return
            live = [c for c in found if c.process.poll() is None]
            a[14] = self.add(Handle(1, OpenedProcess((live or found)[-1]), '', access=a[9], flags=a[10] & 1))
        elif action == 3:
            self.close_handle(handle); a[14] = 1
        elif action == 9:
            h = self.handles[handle]
            a[5], a[10] = h.kind, h.flags
            if h.kind in (1, 2):
                code = h.value.process.poll()
                if code is not None and getattr(h.value, 'terminated', None) is not None:
                    code = h.value.terminated   # the code TerminateProcess gave, as the kernel keeps it
                a[14], a[16] = 259 if code is None else code & 0xffffffff, h.value.process.pid
            else: a[14] = 0
        elif action == 8 and self.handles[handle].kind == 5:
            h = self.handles[handle].value
            if not a[12] or a[12] > h['maximum'] - h['count']:
                a[15] = 298  # ERROR_TOO_MANY_POSTS
                return
            a[14] = h['count']
            h['count'] += a[12]
            h['set'] = True
        elif action in (5, 6, 8):
            h = self.handles[handle]
            h.value['set'] = action != 6
            a[14] = 1
        elif action == 11:
            self.handles[handle].flags = a[12] & 1
            a[14] = 1
        elif action == 4 and a[7] == a[8] == 0xffffffff:
            # fx-inst-ikernel: DuplicateHandle within the calling process
            # (both process handles GetCurrentProcess()): a file handle gets
            # its own descriptor of the same open file, an event, mutex or
            # process handle names the same object; DUPLICATE_CLOSE_SOURCE
            # (1) closes the original. The H1 section model keeps a copy of
            # a mapped file's handle, as a Windows section references its file.
            h = self.handles[handle]
            value = os.dup(h.value) if h.kind == 7 else h.value
            a[14] = self.add(Handle(h.kind, value, h.name, h.share, h.access, h.flags))
            if a[10] & 1:
                self.close_handle(handle)
        else: a[15] = 120

    def wait(self, a, raw):
        pointer, count, all_, timeout = a[4], a[5], a[6], a[8]
        if count > 64 or pointer > len(raw) or count * 4 > len(raw) - pointer:
            raise OSError(errno.EINVAL, 'wait array')
        handles = [self.handles[v] for v in struct.unpack_from('<' + 'I' * count, raw, pointer)]
        if self.service.wait_timeout_once and any(h.kind == 1 for h in handles):
            self.service.wait_timeout_once = False
            a[11], a[12] = 258, 0
            return
        deadline = float('inf') if timeout == 0xffffffff else time.monotonic() + timeout / 1000
        while True:
            ready = [(h.value.process.poll() is not None if h.kind in (1, 2) else bool(h.value['set'])) for h in handles]
            if handles and (all(ready) if all_ else any(ready)):
                selected = list(range(count)) if all_ else [ready.index(True)]
                for index in selected:
                    h = handles[index]
                    if h.kind in (1, 2): h.value.finish(10)
                    if h.kind == 3 and not h.value['manual']: h.value['set'] = False
                    if h.kind == 5:
                        h.value['count'] -= 1
                        h.value['set'] = h.value['count'] > 0
                a[11], a[12] = selected[0], 0
                self.service.trace.append(('wait', self.pid, selected[0]))
                return
            if time.monotonic() >= deadline:
                a[11], a[12] = 258, 0
                return
            time.sleep(0.001)

    def system(self, a):
        a[11] = 0
        if a[4] == 1:
            value = (time.time_ns() // 100) + 116444736000000000
            a[7], a[8] = value & 0xffffffff, value >> 32
        elif a[4] == 2:
            a[7], a[8], a[9] = 65536, 32768, 0
        elif a[4] == 6:
            time.sleep(0)
        elif a[4] == 3:
            child = self.handles[a[5]]
            if child.kind != 1: raise KeyError(a[5])
            child.value.session.terminating = True
            if child.value.process.poll() is None:
                child.value.terminated = a[6]
            child.value.process.kill()
            a[10] = 1
        else: a[11] = 120

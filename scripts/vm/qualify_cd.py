#!/usr/bin/env python3
"""fx-vmgate: Setup CD boot and CD install qualification on VirtualBox, VMware and QEMU.

    python3 scripts/vm/qualify_cd.py --hypervisor {virtualbox,vmware,qemu} \\
        --gate {cd-boot,cd-install} --iso build/f0/ciukios-setup.iso \\
        --disk-sha256 <sha> --out build/vm-gates/<hypervisor>-<gate>

The VM is the published one: scripts/vm/ciukios-virtualbox.sh,
scripts/vm/ciukios-vmware.py (its own VMX copy gains only the host-side VNC
keys) or the release QEMU launcher (release_stable.qemu_launchers()[0]) with
the Setup CD and a blank 4 GiB disk. Input is the runner's own page sequence
(scripts/test/setup_install.py steps(), imported, never copied) translated to
PS/2 set-1 scancodes (VBoxManage controlvm keyboardputscancode), X keysyms over
the Workstation VNC server (RFB 3.8, RFC 6143) or QMP input-send-event. Serial
lines are judged with the runner's patterns, forbid lists and Setup oracle
(setup_cd.Parser, f9-setup-real); write-behind is drained before a hard power
off (quiesce.Drain). Every wait is bounded (cd-boot 15 min, cd-install 120 min).
The ISO, the disk hash and this checkout must match build-manifest.json and
cd-manifest.json beside the ISO (or --source-commit names their revision).
The VM is always powered off and deleted (its folder is kept if the power off
cannot be seen); --out keeps serial.log, PNG screenshots, report.json and
qualify.log. The tool prints the scripts/release_gates.py record
invocation; it never records a gate.
Procedure and sources: docs/release-process.md, "CD gates on VirtualBox,
VMware and QEMU".
"""
import argparse
from contextlib import ExitStack
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shlex
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance as acc  # noqa: E402
import quiesce  # noqa: E402
import resources as res  # noqa: E402
import setup_cd  # noqa: E402
import setup_install  # noqa: E402

HYPERVISORS = ('virtualbox', 'vmware', 'qemu')
GATES = ('cd-boot', 'cd-install')
BUDGET = {'cd-boot': 15 * 60, 'cd-install': 120 * 60}   # directive fx-vmgate "Bounds"
RETRY_SECONDS = 30                   # a hypervisor still releasing the VM after a power off
OFF_SECONDS = 60                     # power off, session unlock, VMX lock release
GUARDED_SIGNALS = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)
COMMIT = re.compile(r'[0-9a-f]{40}')
# Files that define what a gate run does. They must match the commit the media
# were built from (rv-vmgate finding 9); the tool itself may be newer.
DEFINITION_FILES = ('scripts/test/setup_install.py', 'scripts/test/acceptance.py', 'scripts/test/setup_cd.py',
                    'scripts/test/quiesce.py', 'tests/suites/f9-setup-install.json',
                    'tests/suites/f9-setup-real.json', 'tests/suites/fixtures/setup-welcome.json',
                    'scripts/vm/ciukios-virtualbox.sh', 'scripts/vm/ciukios-vmware.py',
                    'scripts/vm/ciukios-vmware.vmx.in', 'scripts/release_stable.py')
REAL_SUITE = 'tests/suites/f9-setup-real.json'
INSTALL_SUITE = 'tests/suites/f9-setup-install.json'
INSTALL_CASE = 'setup-install-default'
DISK_BYTES = setup_cd.SIZE           # 4 GiB: VirtualBox 4096 MB VDI, VMware 4GB VMDK
QEMU_MEMORY = 'MemoryMax=1500M'      # AGENTS.md: every QEMU under this scope
MIN_AVAILABLE = 2 * res.GIB          # resources.preflight's per-guest margin
ALLOWED_OUT = re.compile(r'(?:serial\.log|qualify\.log|report\.json|[a-z0-9-]+\.png)')
SERIAL_CAP = 64 * 1024**2
LOG_CAP = 8 * 1024**2
READ_CHUNK = 1024**2
LINE_CAP = 64 * 1024
STATE_POLL = 2.0
POLL = 0.2
WELCOME_EXTRA = 60                   # seconds for the Setup oracle after page=welcome
COMPLETION_SETTLE = 3
PRIVATE = b'<private>'


class Refusal(RuntimeError):
    """The host or the arguments refuse a run (exit 2, nothing started)."""


class ToolError(RuntimeError):
    """A hypervisor tool call failed (FAIL, with cleanup)."""


class StepFailure(RuntimeError):
    """The guest did not do what the step requires (FAIL, with cleanup)."""


class Interrupted(RuntimeError):
    signal_name = 'signal'


def utc():
    return datetime.now(timezone.utc).isoformat(timespec='seconds')


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as stream:
        while True:
            block = stream.read(READ_CHUNK)
            if not block:
                return digest.hexdigest()
            digest.update(block)


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


# ---- keys ------------------------------------------------------------------
# PS/2 scancodes as the host sees them through the i8042 (Brouwer, "Keyboard
# scancodes", section 1: translated set 2, i.e. set 1/XT codes; the table the
# VBoxManage manual cites for keyboardputscancode). Break = make | 0x80; keys
# above 0xff carry the e0 prefix. QEMU's QKeyCode names (acceptance.QCODES)
# are the vocabulary, so every backend presses the same physical keys.
SET1 = {'esc': 0x01, 'minus': 0x0c, 'equal': 0x0d, 'backspace': 0x0e, 'tab': 0x0f,
        'bracket_left': 0x1a, 'bracket_right': 0x1b, 'ret': 0x1c, 'ctrl': 0x1d,
        'semicolon': 0x27, 'apostrophe': 0x28, 'grave_accent': 0x29, 'shift': 0x2a,
        'backslash': 0x2b, 'comma': 0x33, 'dot': 0x34, 'slash': 0x35, 'shift_r': 0x36,
        'alt': 0x38, 'spc': 0x39, 'caps_lock': 0x3a, 'f11': 0x57, 'f12': 0x58,
        'ctrl_r': 0xe01d, 'alt_r': 0xe038, 'home': 0xe047, 'up': 0xe048, 'pgup': 0xe049,
        'left': 0xe04b, 'right': 0xe04d, 'end': 0xe04f, 'down': 0xe050, 'pgdn': 0xe051,
        'insert': 0xe052, 'delete': 0xe053, 'meta_l': 0xe05b, 'meta_r': 0xe05c, 'menu': 0xe05d}
SET1.update({k: 0x02 + i for i, k in enumerate('1234567890')})        # 1..9 0x02..0x0a, 0 0x0b
SET1.update({k: 0x10 + i for i, k in enumerate('qwertyuiop')})
SET1.update({k: 0x1e + i for i, k in enumerate('asdfghjkl')})
SET1.update({k: 0x2c + i for i, k in enumerate('zxcvbnm')})
SET1.update({'f%d' % n: 0x3a + n for n in range(1, 11)})
# Brouwer section 1.1: PrtSc without modifiers, Pause (no break code).
SET1_SEQUENCES = {'print': ([0xe0, 0x2a, 0xe0, 0x37], [0xe0, 0xb7, 0xe0, 0xaa]),
                  'pause': ([0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5], [])}

# X11 keysyms (X.Org keysymdef.h). VMware's "us" VNC keymap
# (/usr/lib/vmware/vnckeymap/us) maps each to the set-1 code above; the
# unshifted keysym plus Shift_L is the same physical chord QEMU sends.
KEYSYMS = {'esc': 0xff1b, 'backspace': 0xff08, 'tab': 0xff09, 'ret': 0xff0d, 'ctrl': 0xffe3,
           'ctrl_r': 0xffe4, 'shift': 0xffe1, 'shift_r': 0xffe2, 'alt': 0xffe9, 'alt_r': 0xffea,
           'meta_l': 0xffeb, 'meta_r': 0xffec, 'menu': 0xff67, 'caps_lock': 0xffe5, 'spc': 0x20,
           'minus': 0x2d, 'equal': 0x3d, 'bracket_left': 0x5b, 'bracket_right': 0x5d,
           'semicolon': 0x3b, 'apostrophe': 0x27, 'grave_accent': 0x60, 'backslash': 0x5c,
           'comma': 0x2c, 'dot': 0x2e, 'slash': 0x2f, 'home': 0xff50, 'left': 0xff51, 'up': 0xff52,
           'right': 0xff53, 'down': 0xff54, 'pgup': 0xff55, 'pgdn': 0xff56, 'end': 0xff57,
           'insert': 0xff63, 'delete': 0xffff, 'print': 0xff61, 'pause': 0xff13}
KEYSYMS.update({c: ord(c) for c in 'abcdefghijklmnopqrstuvwxyz0123456789'})
KEYSYMS.update({'f%d' % n: 0xffbd + n for n in range(1, 13)})


def scancodes(qcode, down):
    """Set-1 bytes of one key transition."""
    if qcode in SET1_SEQUENCES:
        return list(SET1_SEQUENCES[qcode][0 if down else 1])
    if qcode not in SET1:
        raise ValueError('no set-1 scancode for key ' + qcode)
    code = SET1[qcode]
    low = code & 0xff if down else (code & 0xff) | 0x80
    return ([0xe0] if code > 0xff else []) + [low]


def chord_scancodes(keys):
    """Make codes in order, break codes in reverse (acceptance._press)."""
    return ([b for k in keys for b in scancodes(k, True)],
            [b for k in reversed(keys) for b in scancodes(k, False)])


def keysym(qcode):
    if qcode not in KEYSYMS:
        raise ValueError('no X keysym for key ' + qcode)
    return KEYSYMS[qcode]


# ---- images ----------------------------------------------------------------
PNG_SIGNATURE = b'\x89PNG\r\n\x1a\n'
MAX_SIDE = 4096


def png_encode(width, height, rgb):
    if len(rgb) != width * height * 3:
        raise ValueError('RGB buffer size mismatch')
    stride = width * 3
    raw = b''.join(b'\x00' + bytes(rgb[y * stride:(y + 1) * stride]) for y in range(height))

    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff)
    return (PNG_SIGNATURE + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def png_decode(data):
    """8-bit RGB/RGBA non-interlaced PNG -> (width, height, RGB bytes)."""
    if data[:8] != PNG_SIGNATURE:
        raise ValueError('not a PNG file')
    pos, idat, header = 8, [], None
    while pos + 12 <= len(data):
        length, tag = struct.unpack_from('>I4s', data, pos)
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b'IHDR':
            header = struct.unpack('>IIBBBBB', body)
        elif tag == b'IDAT':
            idat.append(body)
        elif tag == b'IEND':
            break
    if header is None:
        raise ValueError('PNG without IHDR')
    width, height, depth, kind, _, _, interlace = header
    if depth != 8 or kind not in (2, 6) or interlace or not 0 < width <= MAX_SIDE or not 0 < height <= MAX_SIDE:
        raise ValueError('unsupported PNG layout')
    bpp = 3 if kind == 2 else 4
    stride = width * bpp
    raw = zlib.decompressobj().decompress(b''.join(idat), height * (stride + 1) + 1)
    if len(raw) < height * (stride + 1):
        raise ValueError('truncated PNG data')
    pixels = bytearray(height * stride)
    previous = bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind_filter = raw[start]
        line = bytearray(raw[start + 1:start + 1 + stride])
        if kind_filter == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xff
        elif kind_filter == 2:
            for i in range(stride):
                line[i] = (line[i] + previous[i]) & 0xff
        elif kind_filter == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + previous[i]) >> 1)) & 0xff
        elif kind_filter == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = previous[i]
                c = previous[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 0xff
        elif kind_filter != 0:
            raise ValueError('invalid PNG filter')
        pixels[y * stride:(y + 1) * stride] = line
        previous = line
    if bpp == 3:
        return width, height, bytes(pixels)
    rgb = bytearray(width * height * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = pixels[0::4], pixels[1::4], pixels[2::4]
    return width, height, bytes(rgb)


def ppm_decode(data):
    """Binary P6 (QEMU screendump) -> (width, height, RGB bytes)."""
    match = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    if not match:
        raise ValueError('not a P6 screendump')
    width, height = int(match[1]), int(match[2])
    if not 0 < width <= MAX_SIDE or not 0 < height <= MAX_SIDE:
        raise ValueError('screendump size out of range')
    pixels = data[match.end():match.end() + width * height * 3]
    if len(pixels) != width * height * 3:
        raise ValueError('truncated screendump')
    return width, height, pixels


def welcome_observation(path):
    """The runner's Welcome text oracle (setup_cd.observe_screen) on our PNG."""
    try:
        return setup_cd.observe_screen(path, {'reference': setup_cd.REFERENCE}, ROOT,
                                       lambda p: png_decode(Path(p).read_bytes()))
    except (OSError, ValueError, setup_cd.EvidenceError) as error:
        return {'artifact': Path(path).name, 'failures': ['unreadable: ' + str(error)]}


# ---- RFB 3.8 client (RFC 6143) ---------------------------------------------
class RFBError(RuntimeError):
    pass


class RFB:
    """Security type None, raw encoding and DesktopSize; KeyEvent and full
    FramebufferUpdateRequest only. Server messages 0-3 are parsed (6.6/7.6)."""
    ENCODINGS = (0, -223)   # Raw (7.7.1), DesktopSize pseudo-encoding (7.8.2)

    def __init__(self, host, port, timeout=10.0):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        try:
            self._handshake()
        except BaseException:
            self.sock.close()
            raise

    def _exact(self, count):
        data = bytearray()
        while len(data) < count:
            chunk = self.sock.recv(min(count - len(data), READ_CHUNK))
            if not chunk:
                raise RFBError('RFB server closed the connection')
            data += chunk
        return bytes(data)

    def _u8(self):
        return self._exact(1)[0]

    def _u16(self):
        return struct.unpack('>H', self._exact(2))[0]

    def _u32(self):
        return struct.unpack('>I', self._exact(4))[0]

    def _reason(self):
        """A U32 length and that many bytes (7.1.2, 7.1.3, 7.3.2 name): keep
        4096 bytes, read and drop the rest so the stream stays in step."""
        length = self._u32()
        kept = self._exact(min(length, 4096))
        remaining = length - len(kept)
        while remaining:
            remaining -= len(self._exact(min(remaining, READ_CHUNK)))
        return kept.decode('latin-1', 'replace')

    def _handshake(self):
        version = self._exact(12)                                  # 7.1.1
        match = re.fullmatch(rb'RFB (\d{3})\.(\d{3})\n', version)
        if not match or (int(match[1]), int(match[2])) < (3, 8):
            raise RFBError('RFB server version %r; 3.8 required' % version)
        self.sock.sendall(b'RFB 003.008\n')
        count = self._u8()                                          # 7.1.2
        if count == 0:
            raise RFBError('RFB server refused: ' + self._reason())
        types = self._exact(count)
        if 1 not in types:
            raise RFBError('RFB server offers no None security (types %s)' % list(types))
        self.sock.sendall(b'\x01')
        if self._u32() != 0:                                        # 7.1.3
            raise RFBError('RFB security failed: ' + self._reason())
        self.sock.sendall(b'\x01')                                  # 7.3.1 ClientInit, shared
        self.width, self.height = struct.unpack('>HH', self._exact(4))   # 7.3.2 ServerInit
        self._exact(16)
        self.name = self._reason()
        self._resize(self.width, self.height)
        # 7.5.1 SetPixelFormat: 32 bpp, depth 24, little-endian, true colour,
        # max 255, shifts R16 G8 B0 -> bytes B, G, R, X per pixel.
        self.sock.sendall(struct.pack('>B3x', 0) + struct.pack('>BBBBHHHBBB3x', 32, 24, 0, 1, 255, 255, 255, 16, 8, 0))
        self.sock.sendall(struct.pack('>BxH', 2, len(self.ENCODINGS)) +                 # 7.5.2
                          b''.join(struct.pack('>i', e) for e in self.ENCODINGS))

    def _resize(self, width, height):
        if not 0 < width <= MAX_SIDE or not 0 < height <= MAX_SIDE:
            raise RFBError('RFB framebuffer size %dx%d out of range' % (width, height))
        self.width, self.height = width, height
        self.frame = bytearray(width * height * 4)

    def key(self, sym, down):
        self.sock.sendall(struct.pack('>BBxxI', 4, 1 if down else 0, sym))            # 7.5.4

    def request(self, incremental=False):
        self.sock.sendall(struct.pack('>BBHHHH', 3, 1 if incremental else 0, 0, 0, self.width, self.height))  # 7.5.3

    def _message(self):
        """One server message; True after a FramebufferUpdate (7.6)."""
        kind = self._u8()
        if kind == 0:
            self._exact(1)
            resized = False
            for _ in range(self._u16()):
                x, y, w, h, encoding = struct.unpack('>HHHHi', self._exact(12))
                if encoding == -223:
                    self._resize(w, h)
                    resized = True
                elif encoding == 0:
                    if x + w > self.width or y + h > self.height:
                        raise RFBError('RFB rectangle outside the framebuffer')
                    data = self._exact(w * h * 4)
                    for row in range(h):
                        start = ((y + row) * self.width + x) * 4
                        self.frame[start:start + w * 4] = data[row * w * 4:(row + 1) * w * 4]
                else:
                    raise RFBError('RFB server sent unrequested encoding %d' % encoding)
            return 'resized' if resized else 'update'
        if kind == 1:
            self._exact(3)
            self._exact(self._u16() * 6)
        elif kind == 2:
            pass
        elif kind == 3:
            self._exact(3)
            remaining = self._u32()
            while remaining:
                remaining -= len(self._exact(min(remaining, READ_CHUNK)))
        else:
            raise RFBError('unknown RFB server message %d' % kind)
        return None

    def screenshot(self, timeout=30.0):
        deadline = time.monotonic() + timeout
        self.request(False)
        while True:
            if time.monotonic() > deadline:
                raise RFBError('no RFB framebuffer update within %.0f s' % timeout)
            outcome = self._message()
            if outcome == 'resized':
                self.request(False)
            elif outcome == 'update':
                rgb = bytearray(self.width * self.height * 3)
                rgb[0::3], rgb[1::3], rgb[2::3] = self.frame[2::4], self.frame[1::4], self.frame[0::4]
                return self.width, self.height, bytes(rgb)

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


# ---- host tools --------------------------------------------------------------
def tail(data, limit=400):
    text = data.decode('utf-8', 'replace') if isinstance(data, bytes) else str(data)
    text = ' '.join(text.split())
    return text[-limit:]


class Tools:
    """Bounded subprocess calls; private calls never reveal their argv."""
    def __init__(self, log, env=None):
        self.log = log
        self.env = env

    def run(self, argv, timeout=60, check=True, private=False, cwd=None, quiet=False):
        shown = (argv[0] + ' ' + ' '.join(argv[1:3]) + ' <private input>') if private else shlex.join(argv)
        if not quiet and not private:
            self.log.write('run: ' + shown)
        # Output goes to files, not pipes: `vmrun start ... nogui` exits at once
        # but vmware-vmx inherits its stdout/stderr and keeps them open while the
        # VM runs, so a pipe never reached EOF and the call hung until its
        # timeout (shakedown 2026-12-23 on Workstation, vmrun 1.17.0).
        with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
            try:
                done = subprocess.run(argv, stdout=out, stderr=err, timeout=timeout, env=self.env, cwd=cwd,
                                      stdin=subprocess.DEVNULL)
            except subprocess.TimeoutExpired:
                raise ToolError('%s: no answer within %d s' % (shown, timeout)) from None
            except OSError as error:
                raise ToolError('%s: %s' % (shown, error.strerror or error)) from None
            out.seek(0)
            err.seek(0)
            result = subprocess.CompletedProcess(argv, done.returncode, out.read(), err.read())
        if check and result.returncode:
            detail = '' if private else ': ' + tail(result.stderr or result.stdout)
            raise ToolError('%s: exit status %d%s' % (shown, result.returncode, detail))
        return result


class Log:
    """qualify.log: timestamped, capped, never holds private input. Without
    a path it keeps its lines (capped) until open(): nothing is created in
    --out before every refusal check has passed (rv-vmgate finding 8)."""
    def __init__(self, path=None, private=()):
        self.stream = None
        self.pending = []
        self.size = 0
        self.private = [p.decode() for p in private]
        self.start = time.monotonic()
        if path is not None:
            self.open(path)

    def open(self, path):
        self.stream = open(path, 'w', encoding='utf-8')
        self.stream.write(''.join(self.pending))
        self.stream.flush()
        self.pending = []

    def write(self, text):
        for value in self.private:
            text = text.replace(value, PRIVATE.decode())
        line = '%s +%7.1fs %s\n' % (utc(), time.monotonic() - self.start, text)
        if self.size + len(line) > LOG_CAP:
            return
        self.size += len(line)
        if self.stream is None:
            self.pending.append(line)
            return
        self.stream.write(line)
        self.stream.flush()

    def close(self):
        if self.stream is not None:
            self.stream.close()


class SerialFollower:
    """Lines of a serial capture file that a hypervisor appends to."""
    def __init__(self, path):
        self.path = Path(path)
        self.offset = 0
        self.partial = b''

    def poll(self):
        try:
            with open(self.path, 'rb') as stream:
                if os.fstat(stream.fileno()).st_size < self.offset:
                    self.offset = 0   # the file was recreated
                stream.seek(self.offset)
                data = stream.read(READ_CHUNK)
        except FileNotFoundError:
            return []
        self.offset += len(data)
        data = self.partial + data
        lines = data.split(b'\n')
        self.partial = lines.pop()
        if len(self.partial) > LINE_CAP:
            lines.append(self.partial)
            self.partial = b''
        return [line + b'\n' for line in lines]

    def flush(self):
        rest, self.partial = self.partial, b''
        return [rest + b'\n'] if rest else []


# ---- backends ----------------------------------------------------------------
class Backend:
    name = ''
    disk_format = ''

    def __init__(self, work, iso, tools, log, sleep, deadline):
        self.work = Path(work)
        self.iso = Path(iso)
        self.tools = tools
        self.log = log
        self.sleep = sleep
        self.deadline = deadline
        self.boots = 0
        self.controls = []
        self.configuration = {}
        self.clock = time.monotonic        # qualify() sets the gate's clock

    def validate(self):
        """Refusals that need no VM, checked before anything is created."""

    def serial_rotate(self):
        path = self.serial_path
        if path.exists():
            path.replace(path.with_name('serial-%d.consumed' % self.boots))

    def events(self):
        return []

    def guest_reset(self):
        return False


class VirtualBox(Backend):
    name = 'virtualbox'
    disk_format = 'vdi'
    SCRIPT = ROOT / 'scripts/vm/ciukios-virtualbox.sh'

    def __init__(self, work, iso, tools, log, sleep, deadline, vboxmanage='VBoxManage', run_id='0'):
        super().__init__(work, iso, tools, log, sleep, deadline)
        self.vbox = shutil.which(vboxmanage) or vboxmanage
        self.vm = 'CiukiOS-vmgate-' + run_id
        self.base = self.work / 'virtualbox'
        self.directory = self.base / self.vm
        self.created = False
        self.controls = ['VBoxManage startvm --type headless (no GUI window)',
                         'VBoxManage controlvm keyboardputscancode (PS/2 set-1 keys)',
                         'VBoxManage controlvm screenshotpng (screenshots)',
                         'VBoxManage controlvm poweroff (hard power off after the install and on cleanup)',
                         'VBoxManage storageattach --medium emptydrive (CD removed after the install)',
                         'COM1 file serial.log read by the tool (published setting)']

    @property
    def serial_path(self):
        return self.directory / 'serial.log'

    @property
    def disk(self):
        return self.directory / 'ciukios.vdi'

    def manage(self, *args, **kw):
        return self.tools.run([self.vbox, *args], **kw)

    def version(self):
        return {'name': 'Oracle VirtualBox', 'version': tail(self.manage('--version', quiet=True).stdout, 80)}

    def create(self):
        env = dict(self.tools.env or os.environ, VBOXMANAGE=self.vbox)
        self.created = True   # createvm may register before a later step fails
        Tools(self.log, env).run(['bash', str(self.SCRIPT), str(self.iso), self.vm, str(self.base)],
                                 timeout=180, cwd=str(ROOT))
        settings = self.directory / (self.vm + '.vbox')
        info = self.manage('showvminfo', self.vm, '--machinereadable', quiet=True).stdout.decode('utf-8', 'replace')
        memory = re.search(r'^memory=(\d+)$', info, re.M)
        self.configuration = {'kind': '.vbox', 'published_script': 'scripts/vm/ciukios-virtualbox.sh',
                              'script_sha256': sha256_file(self.SCRIPT), 'file': settings.name,
                              'sha256': sha256_file(settings), 'memory_mib': int(memory[1]) if memory else None}
        return self.configuration

    def start(self, cd=False):
        self.boots += 1
        self.serial_rotate()
        self.persist(('startvm', self.vm, '--type', 'headless'), 'VBoxManage startvm', timeout=120)

    def persist(self, args, what, timeout=60):
        """A call retried for RETRY_SECONDS: after a power off VBoxHeadless can
        still hold the session lock ("already locked for a session (or being
        unlocked)", Machine::lockMachine) although VMState is already
        poweroff (rv-vmgate finding 1)."""
        until = self.clock() + RETRY_SECONDS
        while True:
            result = self.manage(*args, check=False, timeout=timeout)
            if not result.returncode:
                return result
            detail = tail(result.stderr or result.stdout, 300)
            if self.clock() >= until:
                raise ToolError('%s: exit status %d: %s' % (what, result.returncode, detail))
            self.log.write('%s failed (%s); retrying' % (what, detail[-160:]))
            self.sleep(1)

    def machine_info(self):
        """showvminfo --machinereadable text, or None when the call failed."""
        result = self.manage('showvminfo', self.vm, '--machinereadable', check=False, quiet=True)
        return None if result.returncode else result.stdout.decode('utf-8', 'replace')

    @staticmethod
    def info_state(info):
        """VMState short names of VBoxManageInfo.cpp machineStateToName (v7.2.4).
        Only an explicit stopped state is a power off; a failed call or any
        other state (starting, stopping, paused, ...) counts as on
        (rv-vmgate finding 2). MachineState_Stuck prints "gurumeditation"."""
        match = re.search(r'^VMState="([^"]*)"', info or '', re.M)
        if match is None:
            return 'running'
        return {'poweroff': 'off', 'saved': 'off', 'aborted': 'aborted', 'aborted-saved': 'aborted',
                'gurumeditation': 'aborted'}.get(match[1], 'running')

    @staticmethod
    def session_open(info):
        """showVMInfo prints SessionName only while SessionState != Unlocked."""
        return info is None or re.search(r'^SessionName=', info, re.M) is not None

    def state(self):
        return self.info_state(self.machine_info())

    def registered(self):
        """True/False from a successful 'list vms'; None if it never answered."""
        for attempt in range(5):
            result = self.manage('list', 'vms', check=False, quiet=True)
            if not result.returncode:
                names = re.findall(r'^"(.*)" \{[0-9a-fA-F-]+\}$', result.stdout.decode('utf-8', 'replace'), re.M)
                return self.vm in names
            self.sleep(1)
        return None

    def press(self, keys, hold, private):
        make, release = chord_scancodes(keys)
        self.manage('controlvm', self.vm, 'keyboardputscancode', *('%02x' % b for b in make), private=private,
                    quiet=True)
        self.sleep(hold)
        if release:
            self.manage('controlvm', self.vm, 'keyboardputscancode', *('%02x' % b for b in release),
                        private=private, quiet=True)

    def screenshot(self, path):
        self.manage('controlvm', self.vm, 'screenshotpng', str(path), timeout=60)
        return png_decode(Path(path).read_bytes())[:2]

    def power_off(self):
        # Any state but a power off, including aborted and gurumeditation whose
        # process keeps the session (rv-vmgate2 Low 1).
        if self.state() != 'off':
            self.manage('controlvm', self.vm, 'poweroff', timeout=120, check=False)
        return self.wait_off()

    def wait_off(self, seconds=OFF_SECONDS):
        """Stopped and its session unlocked, so storageattach, startvm and
        unregistervm can lock the machine."""
        until = self.clock() + seconds
        while True:
            info = self.machine_info()
            if info is not None and self.info_state(info) != 'running' and not self.session_open(info):
                return True
            if self.clock() >= until:
                return False
            self.sleep(1)

    def detach_cd(self):
        self.persist(('storageattach', self.vm, '--storagectl', 'IDE', '--port', '1', '--device', '0',
                      '--type', 'dvddrive', '--medium', 'emptydrive'), 'VBoxManage storageattach (CD detach)')

    def cleanup(self):
        result = {'powered_off': True, 'unregistered': True}
        if not self.created or self.registered() is False:
            return result
        result['powered_off'] = self.power_off()
        # The canonical ISO lies outside the VM folder; --delete removes hard
        # disks, states, logs and the settings only. Detach it anyway first.
        try:
            self.detach_cd()
        except ToolError as error:
            self.log.write('cleanup: ' + str(error))
        result['unregistered'] = False
        for _ in range(15):
            if not self.manage('unregistervm', self.vm, '--delete', check=False, timeout=120).returncode:
                result['unregistered'] = True
                break
            self.sleep(1)
        if not result['unregistered'] and self.registered() is False:
            result['unregistered'] = True
        return result


class VMware(Backend):
    name = 'vmware'
    disk_format = 'vmdk'
    CREATE = ROOT / 'scripts/vm/ciukios-vmware.py'

    def __init__(self, work, iso, tools, log, sleep, deadline, vmrun='vmrun', vdiskmanager='vmware-vdiskmanager',
                 vnc_port=None, rfb_factory=RFB, allow_nonlocal_vnc=False, proc=Path('/proc')):
        super().__init__(work, iso, tools, log, sleep, deadline)
        self.vmrun = shutil.which(vmrun) or vmrun
        self.vdiskmanager = shutil.which(vdiskmanager) or vdiskmanager
        self.directory = self.work / 'vmware'
        self.vmx = self.directory / 'ciukios.vmx'
        self.port = vnc_port or free_port()
        self.rfb_factory = rfb_factory
        self.rfb = None
        self.created = False
        self.allow_nonlocal_vnc = allow_nonlocal_vnc
        self.proc = Path(proc)
        self.listeners = None
        self.foreign_listed = set()
        # msg.autoAnswer: a nogui VM answers its own dialogs with the default
        # instead of waiting for a host prompt (rv-vmgate finding 5).
        self.host_lines = ['# fx-vmgate host-side controls, not guest devices: Workstation VNC server, '
                           'no host dialogs',
                           'RemoteDisplay.vnc.enabled = "TRUE"',
                           'RemoteDisplay.vnc.port = "%d"' % self.port,
                           'RemoteDisplay.vnc.ip = "127.0.0.1"',
                           'RemoteDisplay.vnc.keyMap = "us"',
                           'msg.autoAnswer = "TRUE"']
        self.controls = ['vmrun -T ws start nogui (no GUI window)',
                         'VMX copy + ' + '; '.join(l for l in self.host_lines[1:]) + ' (no VNC password)',
                         'RFB 3.8 KeyEvent X keysyms and FramebufferUpdateRequest screenshots',
                         'vmrun -T ws stop hard (hard power off after the install and on cleanup)',
                         'ide1:0.startConnected = "FALSE" in the VMX copy (CD removed after the install)',
                         'COM1 file serial.log read by the tool (published setting)']

    @property
    def serial_path(self):
        return self.directory / 'serial.log'

    @property
    def disk(self):
        return self.directory / 'ciukios.vmdk'

    def version(self):
        result = self.tools.run([self.vmrun], check=False, quiet=True)
        text = (result.stdout + result.stderr).decode('utf-8', 'replace')
        match = re.search(r'vmrun version \S+', text)
        info = {'name': 'VMware Workstation', 'vmrun': match[0] if match else 'unknown'}
        try:
            config = Path('/etc/vmware/config').read_text(errors='replace')
            fields = dict(re.findall(r'^(product\.version|product\.buildNumber) = "([^"]*)"', config, re.M))
            info['installed_config'] = fields
        except OSError:
            pass
        info['version'] = info['vmrun']
        return info

    def vmx_version(self):
        """Workstation's own version line from the VM's vmware.log."""
        try:
            with open(self.directory / 'vmware.log', 'rb') as stream:
                head = stream.read(65536).decode('utf-8', 'replace')
        except OSError:
            return None
        match = re.search(r'version=(\S+) build=(\S+)', head)
        return '%s %s' % (match[1], match[2]) if match else None

    def create(self):
        self.created = True
        self.tools.run([sys.executable, str(self.CREATE), str(self.iso), str(self.directory),
                        '--disk-manager', self.vdiskmanager], timeout=180)
        published = self.vmx.read_bytes()
        memory = re.search(rb'^memsize = "(\d+)"$', published, re.M)
        with open(self.vmx, 'a', encoding='utf-8') as stream:
            stream.write('\n'.join(self.host_lines) + '\n')
        self.configuration = {'kind': '.vmx', 'published_script': 'scripts/vm/ciukios-vmware.py',
                              'template_sha256': sha256_file(ROOT / 'scripts/vm/ciukios-vmware.vmx.in'),
                              'file': self.vmx.name, 'published_sha256': sha256_bytes(published),
                              'host_control_lines': self.host_lines[1:], 'sha256': sha256_file(self.vmx),
                              'memory_mib': int(memory[1]) if memory else None}
        return self.configuration

    def run_vm(self, *args, **kw):
        return self.tools.run([self.vmrun, '-T', 'ws', *args], **kw)

    @property
    def lock_dir(self):
        """<vmx>.lck: Workstation's locking subdirectory for the .vmx, present
        while the VM is powered on and removed when it powers off."""
        return self.vmx.with_name(self.vmx.name + '.lck')

    def start(self, cd=False):
        if not cd and self.detach_cd():
            # VMware wrote its own copy of the VMX back after the detach.
            self.log.write('the VMX copy had ide1:0 connected again; disconnected before the boot')
            self.configuration['cd_detach_reapplied'] = self.configuration.get('cd_detach_reapplied', 0) + 1
        self.boots += 1
        self.serial_rotate()
        until = self.clock() + RETRY_SECONDS
        while True:
            result = self.run_vm('start', str(self.vmx), 'nogui', timeout=180, check=False)
            if not result.returncode:
                break
            detail = tail(result.stdout + result.stderr, 300)
            if self.clock() >= until:
                raise ToolError('vmrun start: exit status %d: %s' % (result.returncode, detail))
            self.log.write('vmrun start failed (%s); retrying' % detail[-160:])
            self.sleep(1)
        self.connect()

    def connect(self, seconds=60):
        self.close_rfb()
        until = self.clock() + seconds
        while True:
            try:
                self.rfb = self.rfb_factory('127.0.0.1', self.port)
                self.log.write('rfb: connected to 127.0.0.1:%d (%dx%d)' % (self.port, self.rfb.width, self.rfb.height))
                break
            except (OSError, RFBError) as error:
                if self.clock() >= until:
                    raise ToolError('VMware VNC server on 127.0.0.1:%d: %s' % (self.port, error)) from None
                self.sleep(1)
        # The VNC server has no password: it must listen on loopback only
        # (rv-vmgate finding 7). /proc/net/tcp and tcp6 name every listener.
        self.listeners = listener_addresses(self.port, self.proc)
        exposed = [a for a in self.listeners if not loopback(a)] if self.listeners else ['unknown']
        if exposed:
            where = ', '.join(self.listeners) if self.listeners else 'no listener found in /proc/net/tcp{,6}'
            if not self.allow_nonlocal_vnc:
                self.close_rfb()
                raise ToolError('the passwordless VNC server on port %d is not bound to loopback only (%s); '
                                'RemoteDisplay.vnc.ip was not honoured. Rerun with --allow-nonlocal-vnc only '
                                'on a trusted network' % (self.port, where))
            self.log.write('warning: VNC listener %s accepted by --allow-nonlocal-vnc' % where)

    def close_rfb(self):
        if self.rfb is not None:
            self.rfb.close()
            self.rfb = None

    def is_this_vmx(self, text):
        path = Path(text)
        if path == self.vmx:
            return True
        try:
            return os.path.samefile(path, self.vmx)
        except OSError:
            return False

    def state(self):
        """On while vmrun list names this VMX (the same file, however it is
        spelt) or its lock directory exists; a failed list counts as on.
        rv-vmgate findings 2-4: never report a power off without evidence."""
        result = self.run_vm('list', check=False, quiet=True)
        if result.returncode:
            return 'running'
        listed = [l.strip() for l in result.stdout.decode('utf-8', 'replace').splitlines()[1:] if l.strip()]
        ours = [p for p in listed if self.is_this_vmx(p)]
        for other in sorted(set(listed) - set(ours) - self.foreign_listed):
            self.foreign_listed.add(other)
            self.log.write('vmrun list names %s, not this VMX path' % other)
        return 'running' if ours or self.lock_dir.exists() else 'off'

    def press(self, keys, hold, private):
        if self.rfb is None:
            raise ToolError('no VNC connection')
        try:
            for key in keys:
                self.rfb.key(keysym(key), True)
            self.sleep(hold)
            for key in reversed(keys):
                self.rfb.key(keysym(key), False)
        except OSError as error:
            raise ToolError('VNC key event failed: %s' % error) from None

    def screenshot(self, path):
        if self.rfb is None:
            raise ToolError('no VNC connection')
        try:
            width, height, rgb = self.rfb.screenshot()
        except (OSError, RFBError) as error:
            raise ToolError('VNC screenshot failed: %s' % error) from None
        Path(path).write_bytes(png_encode(width, height, rgb))
        return width, height

    def power_off(self):
        """vmrun stop hard whatever vmrun list says (rv-vmgate finding 4); an
        error from a VM that is already off is expected and ignored."""
        self.close_rfb()
        self.run_vm('stop', str(self.vmx), 'hard', timeout=120, check=False)
        return self.wait_off()

    def wait_off(self, seconds=OFF_SECONDS):
        """Off in vmrun list and the .vmx lock directory gone: the VMX process
        has stopped writing its configuration."""
        until = self.clock() + seconds
        while True:
            if self.state() == 'off':
                self.close_rfb()
                return True
            if self.clock() >= until:
                return False
            self.sleep(1)

    CD_LINE = re.compile(r'^[ \t]*ide1:0\.startConnected[ \t]*=[ \t]*"([^"]*)"[ \t]*$', re.I | re.M)

    def detach_cd(self):
        """ide1:0.startConnected = "FALSE" in the VMX copy, written only once
        the VM is off and its lock directory is gone (a running VM writes
        its .vmx), matched without regard to case and read back
        (rv-vmgate finding 3). True when the file had to be changed."""
        if not self.wait_off():
            raise ToolError('VMware still runs the VM or holds %s; the CD cannot be detached' % self.lock_dir.name)
        text = self.vmx.read_text(encoding='utf-8')
        values = self.CD_LINE.findall(text)
        if not values:
            # A missing key means connected (Workstation may drop it when it
            # rewrites the file): add it (rv-vmgate2 Low 2).
            self.vmx.write_text(text + ('' if text.endswith('\n') or not text else '\n') +
                                'ide1:0.startConnected = "FALSE"\n', encoding='utf-8')
            changed = True
        elif len(values) != 1 or values[0].upper() not in ('TRUE', 'FALSE'):
            raise ToolError('VMX copy has %d ide1:0.startConnected lines (%s); expected one' % (len(values), values))
        else:
            changed = values[0].upper() != 'FALSE'
        if changed and values:
            self.vmx.write_text(self.CD_LINE.sub('ide1:0.startConnected = "FALSE"', text), encoding='utf-8')
        back = [v.upper() for v in self.CD_LINE.findall(self.vmx.read_text(encoding='utf-8'))]
        if back != ['FALSE']:
            raise ToolError('the VMX copy did not keep ide1:0.startConnected = "FALSE" (read back %s)' % back)
        self.configuration['after_install_sha256'] = sha256_file(self.vmx)
        return changed

    def log_tail(self, lines=30):
        try:
            with open(self.directory / 'vmware.log', 'rb') as stream:
                stream.seek(max(0, os.fstat(stream.fileno()).st_size - 16384))
                return stream.read().decode('utf-8', 'replace').splitlines()[-lines:]
        except OSError:
            return []

    def cleanup(self):
        result = {'powered_off': True, 'unregistered': True}
        self.close_rfb()
        if self.created and self.vmx.exists():
            result['powered_off'] = self.power_off()
        return result

    def report(self):
        return {'port': self.port, 'listeners': self.listeners, 'allow_nonlocal_vnc': self.allow_nonlocal_vnc}


class QEMU(Backend):
    name = 'qemu'
    disk_format = 'qcow2'

    def __init__(self, work, iso, tools, log, sleep, deadline, qemu='qemu-system-x86_64', qemu_img='qemu-img',
                 run_id='0', systemd_run='systemd-run', qmp_factory=None):
        super().__init__(work, iso, tools, log, sleep, deadline)
        self.qemu = shutil.which(qemu) or qemu
        self.qemu_img = shutil.which(qemu_img) or qemu_img
        self.systemd_run = systemd_run
        self.run_id = run_id
        self.directory = self.work / 'qemu'
        self.process = None
        self.qmp = None
        self.qmp_log = None
        self.qmp_factory = qmp_factory
        self.argv = []
        self.accelerator = None
        sock = self.directory / 'qmp.sock'
        if len(str(sock)) > 100:
            runtime = Path(os.environ.get('XDG_RUNTIME_DIR') or self.directory)
            sock = runtime / ('ciuki-vmgate-%s.qmp' % run_id)
        self.socket = sock
        self.controls = ['systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 (host memory cap)',
                         '-display none (no window)', '-no-shutdown (guest power off stops QEMU for the tool)',
                         '-serial file:serial.log (COM1 capture, as the package README says)',
                         '-qmp unix socket (input-send-event keys, screendump, quit)',
                         '-cdrom <ISO> -boot d on the Setup boot only (blank disk ciukios.qcow2 as the launcher names it)']

    @property
    def serial_path(self):
        return self.directory / 'serial.log'

    @property
    def disk(self):
        return self.directory / 'ciukios.qcow2'

    def version(self):
        result = self.tools.run([self.qemu, '--version'], quiet=True)
        return {'name': 'QEMU', 'version': tail(result.stdout.splitlines()[0] if result.stdout else b'', 120)}

    def launcher(self):
        sys.path.insert(0, str(ROOT / 'scripts'))
        import release_stable
        return release_stable.qemu_launchers()[0], release_stable.QEMU_OPTIONS

    def validate(self):
        # QEMU option values separate their keys with commas (rv-vmgate finding 8:
        # refuse, exit 2, before anything exists).
        if ',' in str(self.iso) or ',' in str(self.directory) or ',' in str(self.socket):
            raise Refusal('QEMU -cdrom/-serial/-qmp paths must not contain commas')

    def create(self):
        self.validate()
        self.directory.mkdir(parents=True, exist_ok=False)
        text, options = self.launcher()
        script = self.directory / 'run-qemu.sh'
        script.write_text(text, encoding='utf-8')
        self.tools.run([self.qemu_img, 'create', '-q', '-f', 'qcow2', '-o', 'compat=1.1',
                        str(self.disk), str(DISK_BYTES)], timeout=60)
        memory = re.search(r'(?:^| )-m (\d+)(?: |$)', options)
        self.configuration = {'kind': 'argv', 'published_launcher': 'release_stable.qemu_launchers()[0]',
                              'launcher_sha256': sha256_bytes(text.encode()), 'qemu_options': options,
                              'memory_mib': int(memory[1]) if memory else None}
        return self.configuration

    def boot_argv(self, cd):
        extra = ['-display', 'none', '-no-shutdown', '-serial', 'file:serial.log',
                 '-qmp', 'unix:%s,server=on,wait=off' % self.socket]
        if cd:
            extra += ['-cdrom', str(self.iso), '-boot', 'd']
        unit = 'ciuki-vmgate-%s-%d.scope' % (self.run_id, self.boots)
        return [self.systemd_run, '--user', '--scope', '--quiet', '--unit=' + unit,
                '-p', QEMU_MEMORY, '-p', 'MemorySwapMax=0', '-p', 'RuntimeMaxSec=14400', '--',
                'env', 'QEMU=' + self.qemu, 'sh', str(self.directory / 'run-qemu.sh'), *extra]

    def start(self, cd=False):
        self.boots += 1
        self.serial_rotate()
        self.socket.unlink(missing_ok=True)
        argv = self.boot_argv(cd)
        self.argv.append(argv)
        if self.boots == 1:
            self.configuration['argv'] = argv
            self.configuration['sha256'] = sha256_bytes(json.dumps(argv).encode())
        self.log.write('run: ' + shlex.join(argv))
        output = open(self.directory / ('qemu-%d.out' % self.boots), 'wb')
        try:
            self.process = subprocess.Popen(argv, cwd=str(self.directory), stdin=subprocess.DEVNULL, stdout=output,
                                            stderr=subprocess.STDOUT, start_new_session=True)
        finally:
            output.close()
        self.qmp_log = open(self.directory / ('qmp-%d.log' % self.boots), 'wb')
        until = self.clock() + 60
        while True:
            try:
                self.qmp = (self.qmp_factory or qmp_client)(self.socket, self.qmp_log)
                break
            except (OSError, RuntimeError, ValueError) as error:
                if self.process.poll() is not None or self.clock() >= until:
                    raise ToolError('QEMU did not open QMP: %s; output: %s' % (error, self.output_tail())) from None
                self.sleep(0.5)
        try:
            kvm = self.ask('query-kvm')
            self.accelerator = 'kvm' if kvm.get('enabled') else 'tcg'
        except (OSError, RuntimeError, ValueError, AttributeError):
            self.accelerator = 'unknown'

    def output_tail(self):
        path = self.directory / ('qemu-%d.out' % self.boots)
        try:
            with open(path, 'rb') as stream:
                stream.seek(max(0, os.fstat(stream.fileno()).st_size - 2048))
                return tail(stream.read(), 400)
        except OSError:
            return ''

    def events(self):
        return self.qmp.events if self.qmp is not None else []

    def guest_reset(self):
        return any(e.get('event') == 'RESET' for e in self.events())

    def ask(self, name, arguments=None):
        """One QMP request through scripts/test/qmp.py."""
        return self.qmp.command(name, arguments)

    def state(self):
        if self.process is None or self.process.poll() is not None:
            return 'off'
        try:
            status = self.ask('query-status')
        except (OSError, RuntimeError, ValueError, TimeoutError):
            return 'off' if self.process.poll() is not None else 'running'
        if status.get('status') == 'shutdown' or any(
                e.get('event') == 'SHUTDOWN' and e.get('data', {}).get('reason') == 'guest-shutdown'
                for e in self.events()):
            return 'off'
        return 'running'

    def press(self, keys, hold, private):
        try:
            self.qmp.input_events([acc.key_event(k, True) for k in keys], private=private)
            self.sleep(hold)
            self.qmp.input_events([acc.key_event(k, False) for k in reversed(keys)], private=private)
        except (OSError, RuntimeError, ValueError, TimeoutError) as error:
            raise ToolError('QMP input-send-event failed' + ('' if private else ': %s' % error)) from None

    def screenshot(self, path):
        ppm = self.directory / 'screen.ppm'
        try:
            self.ask('screendump', {'filename': str(ppm)})
            width, height, rgb = ppm_decode(ppm.read_bytes())
        except (OSError, RuntimeError, ValueError, TimeoutError) as error:
            raise ToolError('QMP screendump failed: %s' % error) from None
        finally:
            ppm.unlink(missing_ok=True)
        Path(path).write_bytes(png_encode(width, height, rgb))
        return width, height

    def power_off(self):
        if self.process is None:
            return True
        if self.process.poll() is None and self.qmp is not None:
            try:
                self.ask('quit')
            except (OSError, RuntimeError, ValueError, TimeoutError):
                pass
        for sig in (None, signal.SIGTERM, signal.SIGKILL):
            if sig is not None and self.process.poll() is None:
                try:
                    os.killpg(self.process.pid, sig)
                except (ProcessLookupError, PermissionError):
                    pass
            try:
                self.process.wait(timeout=10)
                break
            except subprocess.TimeoutExpired:
                continue
        if self.qmp is not None:
            try:
                self.qmp.close()
            except OSError:
                pass
            self.qmp = None
        if self.qmp_log is not None:
            self.qmp_log.close()
            self.qmp_log = None
        self.socket.unlink(missing_ok=True)
        return self.process.poll() is not None

    def wait_off(self, seconds=60):
        return self.state() != 'running'

    def detach_cd(self):
        """The next launch omits -cdrom/-boot d: the launcher's default empty CD."""

    def cleanup(self):
        return {'powered_off': self.power_off(), 'unregistered': True}


def qmp_client(path, log):
    """scripts/test/qmp.py's client on a socket we close if QEMU is not
    listening yet (its own connect path would leak the socket)."""
    from qmp import QMP as Client
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        sock.settimeout(.3)
        sock.connect(str(path))
        return Client(path, log, transport=sock)
    except BaseException:
        sock.close()
        raise


def free_port(low=5901, high=5999):
    for port in range(low, high + 1):
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
            try:
                probe.bind(('0.0.0.0', port))
                return port
            except OSError:
                continue
    raise Refusal('no free VNC port in 5901-5999')


def listener_addresses(port, proc=Path('/proc')):
    """Every address a TCP listener on port is bound to, from /proc/net/tcp
    and /proc/net/tcp6 (state 0A is TCP_LISTEN). The kernel prints each
    32-bit word of the address with %08X in host byte order
    (net/ipv4/tcp_ipv4.c get_tcp4_sock, net/ipv6/tcp_ipv6.c get_tcp6_sock)."""
    found = []
    for name, family in (('tcp', socket.AF_INET), ('tcp6', socket.AF_INET6)):
        try:
            rows = (Path(proc) / 'net' / name).read_text().splitlines()[1:]
        except OSError:
            continue
        for row in rows:
            fields = row.split()
            if len(fields) <= 3 or fields[3] != '0A' or ':' not in fields[1]:
                continue
            address, hexport = fields[1].rsplit(':', 1)
            try:
                if int(hexport, 16) != port:
                    continue
                raw = b''.join(struct.pack('=I', int(address[i:i + 8], 16)) for i in range(0, len(address), 8))
                found.append(socket.inet_ntop(family, raw))
            except (ValueError, OSError):
                continue
    return found


def loopback(address):
    """127.0.0.0/8, ::1 or an IPv4-mapped loopback address."""
    if address.startswith('::ffff:'):
        address = address[len('::ffff:'):]
    return address == '::1' or address.startswith('127.')


# ---- host preflight ----------------------------------------------------------
def busy_reasons(proc=Path('/proc'), self_pid=None):
    """Processes that forbid a gate run: any QEMU, the runner, another VM."""
    self_pid = os.getpid() if self_pid is None else self_pid
    found = []
    for entry in sorted(proc.glob('[0-9]*'), key=lambda p: int(p.name)):
        if int(entry.name) == self_pid:
            continue
        try:
            comm = (entry / 'comm').read_text().strip()
            argv = [a.decode('utf-8', 'replace') for a in (entry / 'cmdline').read_bytes().split(b'\0') if a]
        except OSError:
            continue
        if comm.startswith('qemu-system'):
            found.append('qemu-system process %s' % entry.name)
        elif any(a == 'scripts/test/run.py' or a.endswith('/scripts/test/run.py') for a in argv):
            found.append('runner scripts/test/run.py process %s' % entry.name)
        elif comm in ('VBoxHeadless', 'VirtualBoxVM', 'VBoxSDL'):
            found.append('VirtualBox VM process %s (%s)' % (entry.name, comm))
        elif comm == 'vmware-vmx':
            found.append('VMware VM process %s' % entry.name)
    return found


def acquire_locks(stack, base):
    """The runner's common lock and every slot (resources.py): no runner,
    LAN group or other qualify_cd run can start beside this gate."""
    paths = [Path(base)] + res.slot_paths(base, res.SLOT_MAX)
    for path in paths:
        try:
            stack.enter_context(res.ExclusiveLock(path))
        except res.Refusal:
            raise Refusal('%s is held: a runner or another qualify_cd run is active' % path) from None
    return [str(p) for p in paths]


def preflight(stack, lock_base, proc=Path('/proc'), memory=None):
    locks = acquire_locks(stack, lock_base)
    busy = busy_reasons(proc)
    if busy:
        raise Refusal('host busy: ' + '; '.join(busy))
    builds = res.heavy_builds() if proc == Path('/proc') else []
    if builds:
        raise Refusal('heavy build active: %s' % builds)
    available = res.available_memory() if memory is None else memory
    if available < MIN_AVAILABLE:
        raise Refusal('MemAvailable %d MiB is below %d MiB' % (available // 2**20, MIN_AVAILABLE // 2**20))
    return {'locks': locks, 'mem_available': available}


# ---- step driver -------------------------------------------------------------
def install_case(phase):
    suite = json.loads((ROOT / INSTALL_SUITE).read_text())
    case = dict(next(c for c in suite['cases'] if c['id'] == INSTALL_CASE))
    case.update(_install_phase=phase, _install_boot={'install': 1, 'firstboot': 2, 'persisted': 3}[phase],
                _install_recovery=False)
    setup_install.validate_case(case)
    return case


def real_case():
    suite = json.loads((ROOT / REAL_SUITE).read_text())
    case = suite['cases'][0]
    setup_cd.validate_case(case)
    return case


def private_values():
    return [v.encode('ascii') for v in setup_install.PASSWORDS.values()]


class Driver:
    """Runs setup_install step dicts against a backend, like acceptance.Session
    (wait patterns in order after the cursor, fail patterns, <<name>>
    captures, settle, actions; the cursor moves to the end of the serial when
    a step starts its actions; arm/wait_event SHUTDOWN for the guest power
    off). Host monotonic time bounds each step and the whole gate."""
    def __init__(self, gate, backend, session, timeline, cd_parser=None, drain=None):
        self.gate = gate
        self.backend = backend
        self.session = session
        self.timeline = timeline
        self.cd_parser = cd_parser
        self.drain = drain
        self.cursor = 0
        self.vars = {}
        self.armed = False
        self.next_state = 0
        self.powered_off = False
        self.records = []

    # -- serial --
    def collect(self):
        """Serial written up to a power off the tool caused or observed."""
        self.pump(final=True, check_state=False)

    def pump(self, final=False, check_state=True):
        gate = self.gate
        lines = self.gate.follower.poll() + (self.gate.follower.flush() if final else [])
        for raw in lines:
            line = gate.redact(raw, self.timeline)
            gate.serial_write(line)
            self.timeline.feed(line)
            text = line.rstrip(b'\r\n').decode('ascii', 'backslashreplace')
            if self.cd_parser is not None:
                self.cd_parser.feed(line)
            if self.drain is not None:
                self.drain.observe(text, gate.clock() - gate.started)
        if self.timeline.failure:
            raise StepFailure(self.timeline.failure_reason())
        if self.timeline.boot > 1 or self.backend.guest_reset():
            raise StepFailure('unexpected guest reset: a second loader start in one power-on')
        now = gate.clock()
        if check_state and now >= self.next_state:
            self.next_state = now + STATE_POLL
            state = self.backend.state()
            if state == 'aborted':
                raise StepFailure('the VM aborted (hypervisor state aborted)')
            if state != 'running':
                if not self.armed:
                    raise StepFailure('unexpected power off of the VM')
                self.powered_off = True

    def idle(self, seconds):
        until = self.gate.clock() + seconds
        while True:
            self.pump()
            self.gate.check_deadline()
            remaining = until - self.gate.clock()
            if remaining <= 0:
                return
            self.gate.sleep(min(POLL, remaining))

    def substitute(self, pattern, strict=True):
        missing = []

        def value(match):
            if match[1] not in self.vars:
                missing.append(match[1])
                return 'x'
            return re.escape(self.vars[match[1]])
        compiled = re.compile(acc.PLACEHOLDER.sub(value, pattern))
        if missing:
            if strict:
                raise StepFailure('pattern uses <<%s>> before it was captured' % missing[0])
            return None
        return compiled

    def scan(self, compiled, start):
        for row in self.timeline.lines[start:]:
            match = compiled.match(row['text'])
            if match:
                return row, match
        return None, None

    # -- steps --
    def run(self, steps, before=None, after=None):
        before, after = before or {}, after or {}
        for step in steps:
            record = {'name': step['name'], 'status': 'running', 'started': utc(), 't_start': self.gate.rel()}
            self.records.append(record)
            self.gate.log.write('step %s: start' % step['name'])
            try:
                self.step(step, record, before.get(step['name']))
            except BaseException as error:
                record.update(status='fail', reason=str(error)[:400], finished=utc(), t_end=self.gate.rel())
                raise
            record.update(status='pass', finished=utc(), t_end=self.gate.rel())
            self.gate.log.write('step %s: pass' % step['name'])
            if step['name'] in after:
                after[step['name']](record)
        return self.records

    def step(self, step, record, before):
        gate = self.gate
        start = self.cursor
        if step.get('arm') == 'shutdown':
            self.armed = True
        deadline = gate.clock() + step.get('timeout', acc.DEFAULT_TIMEOUT)
        waits = acc.patterns(step.get('wait'), 'wait')
        fails = acc.patterns(step.get('fail'), 'fail')
        wait_from, index = start, 0
        while True:
            self.pump()
            if step.get('wait_event'):
                if step['wait_event'] != 'SHUTDOWN':
                    raise StepFailure('unsupported wait_event ' + step['wait_event'])
                if self.powered_off:
                    record['event'] = 'guest power off'
                    break
            else:
                for pattern in fails:
                    compiled = self.substitute(pattern, strict=False)
                    if compiled is not None:
                        row, _ = self.scan(compiled, start)
                        if row:
                            raise StepFailure('step %s: failure line %d: %s' % (step['name'], row['i'] + 1, row['text'][:200]))
                while index < len(waits):
                    row, match = self.scan(self.substitute(waits[index]), wait_from)
                    if not row:
                        break
                    self.vars.update({k: v for k, v in match.groupdict().items() if v is not None})
                    record.setdefault('matched', []).append({'line': row['i'] + 1, 'text': row['text'][:200]})
                    wait_from = row['i'] + 1
                    self.cursor = max(self.cursor, wait_from)
                    index += 1
                if index >= len(waits):
                    break
            what = step.get('wait_event') or waits[index]
            gate.check_deadline('in step %s waiting for %s' % (step['name'], what))
            if gate.clock() >= deadline:
                raise StepFailure('step %s: timeout after %d s waiting for %s' % (step['name'], step.get('timeout', 60), what))
            gate.sleep(POLL)
        self.idle(step.get('settle', 0))
        if before is not None:
            before(record)
        queue = self.session._expand(step.get('actions', []))
        if queue:
            self.pump()
            self.cursor = max(self.cursor, len(self.timeline.lines))
        stimuli = record.setdefault('stimuli', [])
        for item in queue:
            if 'chord' in item:
                self.backend.press(item['chord'], item['hold'], bool(item.get('private')))
                kind = 'private' if item.get('private') else 'typed' if item.get('typed') else None
                if kind and stimuli and stimuli[-1].get(kind) is not None:
                    stimuli[-1][kind] += 1
                elif kind:
                    stimuli.append({kind: 1})
                else:
                    stimuli.append({'keys': '+'.join(item['chord'])})
                self.idle(item['pause'])
            elif 'sleep' in item:
                stimuli.append({'sleep': item['sleep']})
                self.idle(item['sleep'])
            else:
                raise StepFailure('unsupported action in step %s' % step['name'])


# ---- gate ----------------------------------------------------------------------
class Gate:
    def __init__(self, hypervisor, gate, backend, out, log, iso_sha256, clock=time.monotonic, sleep=time.sleep,
                 budget=None, run_id='0'):
        self.hypervisor = hypervisor
        self.gate = gate
        self.backend = backend
        self.out = Path(out)
        self.log = log
        self.iso_sha256 = iso_sha256
        self.clock = clock
        self.sleep = sleep
        self.budget = BUDGET[gate] if budget is None else budget
        self.run_id = run_id
        self.started = clock()
        self.deadline = self.started + self.budget
        self.private = private_values()
        self.serial = open(self.out / 'serial.log', 'wb')
        self.serial_size = 0
        self.serial_lines = 0
        self.serial_dropped = 0
        self.tail_lines = []
        self.follower = None
        self.boots = []
        self.screens = []
        self.observations = {}
        self.credential_leak = False

    def rel(self):
        return round(self.clock() - self.started, 1)

    def check_deadline(self, context=''):
        if self.clock() >= self.deadline:
            raise StepFailure('%s exceeded its %d-second bound%s' % (self.gate, self.budget,
                                                                    ' ' + context if context else ''))

    def redact(self, raw, timeline=None):
        line = raw
        for value in self.private:
            if value in line:
                line = line.replace(value, PRIVATE)
                if not self.credential_leak:
                    self.credential_leak = True
                    if timeline is not None and not timeline.failure:
                        timeline.failure = {'line': len(timeline.lines) + 1, 'text': '<redacted credential>',
                                            'pattern': 'fixture credential reached serial'}
        return line

    def serial_write(self, line):
        self.serial_lines += 1
        self.tail_lines.append(line.rstrip(b'\r\n').decode('ascii', 'backslashreplace')[:240])
        del self.tail_lines[:-40]
        if self.serial_size + len(line) > SERIAL_CAP:
            self.serial_dropped += 1
            return
        self.serial_size += len(line)
        self.serial.write(line)
        self.serial.flush()

    def screenshot(self, name):
        path = self.out / (name + '.png')
        width, height = self.backend.screenshot(path)
        entry = {'name': path.name, 'width': width, 'height': height, 't': self.rel(),
                 'sha256': sha256_file(path)}
        self.screens.append(entry)
        self.log.write('screenshot %s %dx%d' % (path.name, width, height))
        return entry

    def power_on(self, label, cd):
        self.log.write('boot %s: power on%s' % (label, ' from the Setup CD' if cd else ' from the installed disk'))
        self.backend.start(cd=cd)
        self.follower = SerialFollower(self.backend.serial_path)
        boot = {'label': label, 'cd': cd, 'started': utc(), 't_start': self.rel(),
                'serial_first_line': self.serial_lines + 1, 'steps': []}
        self.boots.append(boot)
        return boot

    def finish_boot(self, boot, driver, power):
        driver.collect()
        boot.update(finished=utc(), t_end=self.rel(), serial_last_line=self.serial_lines, power=power,
                    steps=driver.records)

    def run(self):
        if self.gate == 'cd-boot':
            return self.cd_boot()
        return self.cd_install()

    # -- cd-boot --
    def cd_boot(self):
        case = real_case()
        expected = case['expected']
        session = setup_install.Session(install_case('install'), self.run_id, self.backend.work, ROOT)
        timeline = acc.Timeline(self.run_id)
        parser = setup_cd.Parser(self.run_id, case['probe'], expected)
        boot = self.power_on('setup-cd', True)
        driver = Driver(self, self.backend, session, timeline, cd_parser=parser)
        steps = session.steps[:2]                    # loader (N at SELECT_READY), kernel
        after = {'loader': lambda record: setattr(parser, 'menu_sent', True)}
        try:
            driver.run(steps, after=after)
            self.await_setup(driver, parser, expected, boot)
            self.observations['welcome'] = welcome_observation(self.out / self.screenshot('welcome')['name'])
            if parser.failure:
                raise StepFailure(parser.failure_reason())
        finally:
            boot['steps'] = driver.records
        if not self.backend.power_off():
            raise StepFailure('the VM did not power off')
        self.finish_boot(boot, driver, 'host hard power off')
        if parser.failure:
            raise StepFailure(parser.failure_reason())
        disk = self.disk_unchanged()
        self.observations['blank_disk'] = disk
        if not disk['unchanged']:
            raise StepFailure('the blank disk changed during the Setup CD boot')
        return {'setup_serial': parser.summary()}

    def await_setup(self, driver, parser, expected, boot, extra=None):
        """setup_cd.Parser: every serial_contains line, no serial_absent line."""
        until = self.deadline if extra is None else self.clock() + extra
        while True:
            driver.pump()
            if parser.failure:
                raise StepFailure(parser.failure_reason())
            if parser.desktop_seen:
                break
            if self.clock() >= until:
                parser.check()
            self.check_deadline('waiting for the Setup CD serial lines')
            self.sleep(POLL)
        order = [s for s in sorted(parser.seen, key=lambda s: first_line(driver.timeline, s))]
        boot['setup_serial_order'] = order
        boot['setup_serial_order_matches_case'] = order == [s for s in expected['serial_contains'] if s in order]
        driver.idle(expected['settle_seconds'])

    # -- cd-install --
    def cd_install(self):
        real = real_case()
        parser = setup_cd.Parser(self.run_id, real['probe'], real['expected'])
        case = install_case('install')
        session = setup_install.Session(case, self.run_id, self.backend.work, ROOT)
        boot = self.power_on('install', True)
        driver = Driver(self, self.backend, session, session.parser, cd_parser=parser, drain=quiesce.Drain(case))

        def welcome(record):
            self.await_setup(driver, parser, real['expected'], boot, extra=WELCOME_EXTRA)
            self.observations['welcome'] = welcome_observation(self.out / self.screenshot('welcome')['name'])
            driver.cd_parser = None          # Setup now installs: "[setup] install disk=" is expected
        before = {'welcome': welcome, 'summary': lambda record: self.screenshot('summary')}
        after = {'loader': lambda record: setattr(parser, 'menu_sent', True)}
        try:
            driver.run(session.steps, before=before, after=after)
            driver.idle(COMPLETION_SETTLE)
            self.screenshot('completion')
            self.drain(driver)
        finally:
            boot['steps'] = driver.records
        if not self.backend.power_off():
            raise StepFailure('the VM did not power off after the installation')
        self.finish_boot(boot, driver, 'host hard power off after the write-behind drained')
        self.backend.detach_cd()
        self.log.write('CD detached')
        cold = []
        for number, phase in enumerate(('firstboot', 'persisted'), 1):
            case = install_case(phase)
            session = setup_install.Session(case, self.run_id, self.backend.work, ROOT)
            boot = self.power_on('cold-boot-%d' % number, False)
            driver = Driver(self, self.backend, session, session.parser)
            name = 'installed-boot%d' % number
            try:
                driver.run(session.steps, before={'run-terminal': lambda record, n=name: self.screenshot(n)})
            finally:
                boot['steps'] = driver.records
            if not driver.powered_off:
                raise StepFailure('cold boot %d: no guest power off' % number)
            # QEMU (-no-shutdown) stays paused after the guest's power off
            # and holds the disk: end it before the next boot.
            if not self.backend.power_off():
                raise StepFailure('cold boot %d: the VM did not stop after the guest power off' % number)
            self.finish_boot(boot, driver, 'guest shutdown')
            user = next((m['text'] for s in driver.records if s['name'] == 'installed-auth'
                         for m in s.get('matched', [])), None)
            cold.append({'boot': number, 'phase': phase, 'logged_on': True, 'logon': user,
                         'shutdown': 'guest', 'screenshot': name + '.png'})
        self.observations['cold_boots'] = cold
        return {'setup_serial': parser.summary(), 'cold_boots': cold}

    def drain(self, driver):
        """quiesce.Drain: an idle writeback record after the last line seen,
        as the runner waits before its quit, then the hard power off."""
        drain = driver.drain
        while True:
            driver.pump()
            if drain.ready(self.clock() - self.started, self.backend.events()):
                self.observations['write_behind'] = drain.summary()
                return
            self.check_deadline()
            self.sleep(POLL)

    def disk_unchanged(self):
        """qemu-img map over the powered-off disk: every extent zero, as
        setup_cd.verify_disk proves the runner's blank disk unchanged."""
        qemu_img = getattr(self.backend, 'qemu_img', None) or 'qemu-img'
        result = self.backend.tools.run([qemu_img, 'map', '--output=json', '-f', self.backend.disk_format,
                                         str(self.backend.disk)], timeout=120)
        entries = json.loads(result.stdout)
        offset, zero = 0, True
        for entry in entries:
            if entry.get('start') != offset or type(entry.get('length')) is not int or entry['length'] <= 0:
                raise StepFailure('incomplete qemu-img map of the blank disk')
            offset += entry['length']
            zero = zero and entry.get('zero') is True
        return {'format': self.backend.disk_format, 'virtual_size': offset, 'expected_size': DISK_BYTES,
                'unchanged': zero and offset == DISK_BYTES, 'extents': len(entries),
                'method': 'qemu-img map --output=json: every extent reads as zero'}


def first_line(timeline, text):
    for row in timeline.lines:
        if text in row['text']:
            return row['i']
    return len(timeline.lines)


# ---- report ------------------------------------------------------------------
NOTE_LIMIT = 900


def gate_note(report):
    """One line for release_gates.py --note. The verdict and observations
    come before the host controls, and only the controls (all listed in
    report.json) are shortened to stay within NOTE_LIMIT characters."""
    hv = report.get('hypervisor', {})
    version = hv.get('vmx') or hv.get('version') or 'unknown'
    conf = report.get('configuration', {})
    media = report['media']
    parts = ['%s %s' % (hv.get('name', report['hypervisor_id']), version),
             'config %s %s sha256 %s, %s MiB' % (conf.get('published_script') or conf.get('published_launcher', '?'),
                                                 conf.get('kind', '?'), str(conf.get('sha256', '?'))[:16],
                                                 conf.get('memory_mib', '?')),
             'ISO sha256 %s' % media['iso_sha256'][:16],
             'disk sha256 %s' % media['disk_sha256'][:16]]
    if media.get('manifests', {}).get('git_dirty'):
        parts.append('manifests say git_dirty (media built from uncommitted changes)')
    source = report.get('source', {})
    if source.get('source_commit_option'):
        parts.append('tool checkout %s, --source-commit' % str(source.get('tool_head'))[:12])
    vnc = report.get('vnc') or {}
    if vnc.get('allow_nonlocal_vnc') and vnc.get('listeners') is not None and \
            not all(loopback(a) for a in vnc['listeners'] or ['?']):
        parts.append('VNC listener %s accepted by --allow-nonlocal-vnc' % ','.join(vnc['listeners'] or ['unknown']))
    obs = report.get('observations', {})
    if report['result'] == 'PASS':
        serial = report.get('outcome', {}).get('setup_serial', {})
        parts.append('Setup serial %d/%d lines' % (len(serial.get('serial_matched', [])),
                                                  len(serial.get('serial_required', []))))
        welcome = obs.get('welcome', {})
        if 'mismatch_fraction' in welcome:
            parts.append('Welcome screenshot (text mask mismatch %.4f%s)' % (
                welcome['mismatch_fraction'], '' if not welcome.get('failures') else ', REVIEW welcome.png'))
        else:
            parts.append('Welcome screenshot')
        if report['gate'] == 'cd-boot':
            parts.append('blank disk unchanged, hard power off')
        else:
            parts.append('install status=complete, write-behind drained, CD detached')
            parts.append('cold boots %d/2: logon, terminal, guest shutdown' % len(obs.get('cold_boots', [])))
    else:
        parts.append('FAIL: ' + report.get('reason', '')[:200])
    head = '; '.join(p.replace('\n', ' ') for p in parts)
    controls = 'host controls: ' + ', '.join(c.split(' (')[0] for c in report.get('host_controls', []))
    room = NOTE_LIMIT - len(head) - 2
    if room < len(controls):
        controls = controls[:max(room - 4, 0)].rstrip() + ' ...' if room > 20 else ''
    return (head + ('; ' + controls if controls else ''))[:NOTE_LIMIT]


def gate_command(report, output):
    return shlex.join(['python3', 'scripts/release_gates.py', 'record', '--gate', report['gate_id'],
                       '--result', report['result'], '--disk-sha256', report['media']['disk_sha256'],
                       '--iso-sha256', report['media']['iso_sha256'], '--source-commit', report['source']['commit'],
                       '--output', str(output), '--note', gate_note(report), '--by', 'lead'])


def source_identity(revision, root=ROOT):
    """This checkout: HEAD, tracked changes, and which DEFINITION_FILES differ
    (working tree against the media revision; None if git cannot compare)."""
    def git(*args):
        return subprocess.run(['git', *args], cwd=root, capture_output=True, text=True, timeout=60)
    head = git('rev-parse', 'HEAD')
    dirty = git('status', '--porcelain', '--untracked-files=no')
    changes = None
    if COMMIT.fullmatch(revision or ''):
        diff = git('diff', '--name-only', revision, '--', *DEFINITION_FILES)
        if not diff.returncode:
            changes = sorted(diff.stdout.split())
    return {'head': head.stdout.strip(), 'tracked_changes': bool(dirty.stdout.strip()), 'definition_changes': changes}


def media_identity(iso, iso_sha256, disk_sha256):
    """The media must be the ones the build recorded beside the ISO
    (rv-vmgate finding 9): cd-manifest.json iso.sha256, build-manifest.json
    image_sha256, and one git_revision in both manifests."""
    directory = Path(iso).parent
    manifests = {}
    for name in ('build-manifest.json', 'cd-manifest.json'):
        path = directory / name
        try:
            data = path.read_bytes()
            manifests[name] = (json.loads(data), sha256_bytes(data))
        except (OSError, ValueError) as error:
            raise Refusal('%s beside the ISO is missing or unreadable: %s' % (name, error)) from None
    build, build_sha = manifests['build-manifest.json']
    cd, cd_sha = manifests['cd-manifest.json']
    if not isinstance(build, dict) or not isinstance(cd, dict):
        raise Refusal('the build manifests beside the ISO are not JSON objects')
    cd_iso = cd.get('iso') if isinstance(cd.get('iso'), dict) else {}
    cd_build = cd.get('build') if isinstance(cd.get('build'), dict) else {}
    if iso_sha256 != cd_iso.get('sha256'):
        raise Refusal('the ISO SHA-256 %s is not cd-manifest.json iso.sha256 %s: a stale or foreign ISO'
                      % (iso_sha256, cd_iso.get('sha256')))
    build_cd = build.get('cd') if isinstance(build.get('cd'), dict) else {}
    if build_cd.get('iso_sha256') not in (None, iso_sha256):
        raise Refusal('build-manifest.json cd.iso_sha256 %s names another ISO' % build_cd.get('iso_sha256'))
    if disk_sha256 != build.get('image_sha256'):
        raise Refusal('--disk-sha256 %s is not build-manifest.json image_sha256 %s'
                      % (disk_sha256, build.get('image_sha256')))
    if cd_build.get('disk_image_sha256') != disk_sha256:
        raise Refusal('the ISO was built for disk %s (cd-manifest.json build.disk_image_sha256), not %s'
                      % (cd_build.get('disk_image_sha256'), disk_sha256))
    if cd_build.get('source_matches_build') is not True:
        raise Refusal('cd-manifest.json build.source_matches_build is %r: the ISO was not built from the disk '
                      "image's revision" % cd_build.get('source_matches_build'))
    revision = build.get('git_revision')
    if not isinstance(revision, str) or not COMMIT.fullmatch(revision) or cd_build.get('git_revision') != revision:
        raise Refusal('build-manifest.json git_revision %s and cd-manifest.json build.git_revision %s must be '
                      'the same full commit' % (revision, cd_build.get('git_revision')))
    return {'git_revision': revision,
            'git_dirty': bool(build.get('git_dirty')) or bool(cd_build.get('git_dirty')),
            'build_manifest_sha256': build_sha, 'cd_manifest_sha256': cd_sha,
            'manifest_directory': str(directory)}


def check_source(media, source, source_commit=None):
    """HEAD must be the media revision, or --source-commit must name it;
    either way the files that define the run must equal that revision's."""
    revision = media['git_revision']
    if source_commit is not None:
        if source_commit != revision:
            raise Refusal('--source-commit %s is not the media revision %s' % (source_commit, revision))
    elif source.get('head') != revision:
        raise Refusal('this checkout is at %s but the media were built from %s: run the tool in the tree that '
                      'built them, or pass --source-commit %s' % (source.get('head'), revision, revision))
    changes = source.get('definition_changes')
    if changes is None:
        raise Refusal('cannot compare the gate definition files with %s (git diff failed)' % revision)
    if changes:
        raise Refusal('gate definition files differ from the media revision %s: %s' % (revision, ', '.join(changes)))
    return {'commit': revision, 'tool_head': source.get('head'), 'tracked_changes': source.get('tracked_changes'),
            'source_commit_option': source_commit is not None, 'definition_files': list(DEFINITION_FILES),
            'definition_changes': []}


def scrub_outputs(out, private):
    """Defence in depth: no fixture credential in any retained file."""
    leaked = []
    for path in sorted(Path(out).iterdir()):
        data = path.read_bytes()
        if any(value in data for value in private):
            for value in private:
                data = data.replace(value, PRIVATE)
            path.write_bytes(data)
            leaked.append(path.name)
    return leaked


# ---- main --------------------------------------------------------------------
def make_backend(options, work, tools, log, sleep, deadline, run_id):
    iso = Path(options.iso).absolute()
    if options.hypervisor == 'virtualbox':
        backend = VirtualBox(work, iso, tools, log, sleep, deadline, options.vboxmanage, run_id)
    elif options.hypervisor == 'vmware':
        backend = VMware(work, iso, tools, log, sleep, deadline, options.vmrun, options.vdiskmanager,
                         options.vnc_port, allow_nonlocal_vnc=options.allow_nonlocal_vnc)
    else:
        return QEMU(work, iso, tools, log, sleep, deadline, options.qemu, options.qemu_img, run_id)
    backend.qemu_img = shutil.which(options.qemu_img) or options.qemu_img   # blank-disk map only
    return backend


def parse(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--hypervisor', required=True, choices=HYPERVISORS)
    parser.add_argument('--gate', required=True, choices=GATES)
    parser.add_argument('--iso', required=True, type=Path)
    parser.add_argument('--disk-sha256', required=True)
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('--vboxmanage', default='VBoxManage')
    parser.add_argument('--vmrun', default='vmrun')
    parser.add_argument('--vdiskmanager', default='vmware-vdiskmanager')
    parser.add_argument('--qemu', default='qemu-system-x86_64')
    parser.add_argument('--qemu-img', default='qemu-img')
    parser.add_argument('--source-commit', help='the commit the media were built from, when this checkout '
                        'is at another commit (it must equal the manifests\' git_revision)')
    parser.add_argument('--allow-nonlocal-vnc', action='store_true',
                        help='VMware: accept a passwordless VNC listener that is not bound to loopback only')
    parser.add_argument('--vnc-port', type=int, help=argparse.SUPPRESS)
    options = parser.parse_args(argv)
    if not re.fullmatch(r'[0-9a-f]{64}', options.disk_sha256):
        parser.error('--disk-sha256 must be 64 lowercase hex digits')
    if options.source_commit is not None and not COMMIT.fullmatch(options.source_commit):
        parser.error('--source-commit must be 40 lowercase hex digits')
    return options


def guard_signals():
    """rv-vmgate finding 6: SIGINT, SIGTERM and SIGHUP cannot abort the
    cleanup. They are blocked first (children started by the cleanup
    inherit the mask), then set to SIG_IGN. signal.signal() first runs a
    Python handler still pending from before the block: retry after it."""
    signal.pthread_sigmask(signal.SIG_BLOCK, GUARDED_SIGNALS)
    early = []
    for sig in GUARDED_SIGNALS:
        while True:
            try:
                signal.signal(sig, signal.SIG_IGN)
                break
            except KeyboardInterrupt:
                early.append('SIGINT')
            except Interrupted as error:
                early.append(error.signal_name)
    return early


def release_signals(previous):
    """Unblock (a pending signal meets SIG_IGN and is dropped), then put the
    caller's handlers back."""
    signal.pthread_sigmask(signal.SIG_UNBLOCK, GUARDED_SIGNALS)
    for sig, handler in previous.items():
        signal.signal(sig, handler)


def pending_signals():
    return sorted(signal.Signals(s).name for s in signal.sigpending() if s in GUARDED_SIGNALS)


def qualify(options, *, lock_base=None, proc=Path('/proc'), memory=None, work_root=None, budget=None,
            clock=time.monotonic, sleep=time.sleep, backend_factory=make_backend, source=None):
    """One gate run; returns (exit status, report). Exit 0 PASS, 1 FAIL; every
    Refusal (exit 2) is raised before --out or the work folder exists."""
    out = Path(options.out).absolute()
    iso = Path(options.iso).absolute()
    if not iso.is_file():
        raise Refusal('ISO not found: %s' % iso)
    if out.exists() and (not out.is_dir() or any(out.iterdir())):
        raise Refusal('--out must be a new or empty directory: %s' % out)
    iso_sha = sha256_file(iso)
    media = media_identity(iso, iso_sha, options.disk_sha256)
    source_info = check_source(media, source if source is not None else source_identity(media['git_revision']),
                               getattr(options, 'source_commit', None))
    with ExitStack() as stack:
        host = preflight(stack, lock_base or res.common_lock(ROOT), proc, memory)
        run_id = secrets.token_hex(4)
        work = Path(work_root or ROOT / 'build/vm-gates/.work') / ('%s-%s-%s' % (options.hypervisor, options.gate, run_id))
        private = private_values()
        log = Log(private=private)            # held in memory until --out exists
        tools = Tools(log)
        deadline = clock() + (BUDGET[options.gate] if budget is None else budget)
        backend = backend_factory(options, work, tools, log, sleep, deadline, run_id)
        backend.clock = clock
        backend.validate()
        # rv-vmgate finding 8: every refusal above ran before these.
        out.mkdir(parents=True, exist_ok=True)
        work.mkdir(parents=True, exist_ok=False)
        log.open(out / 'qualify.log')
        report = {'schema_version': 1, 'tool': 'scripts/vm/qualify_cd.py', 'directive': 'fx-vmgate',
                  'hypervisor_id': options.hypervisor, 'gate': options.gate,
                  'gate_id': '%s-%s' % (options.hypervisor, options.gate), 'run_id': run_id,
                  'result': 'FAIL', 'reason': 'incomplete', 'utc_start': utc(), 'host': host,
                  'source': source_info, 'bounds_seconds': BUDGET[options.gate]}
        log.write('fx-vmgate %s on %s, run %s' % (options.gate, options.hypervisor, run_id))
        log.write('media revision %s (manifests beside the ISO), tool checkout %s%s' % (
            media['git_revision'], source_info['tool_head'],
            ', --source-commit' if source_info['source_commit_option'] else ''))
        if media['git_dirty']:
            log.write('warning: the manifests say the media were built from a tree with uncommitted changes')
        report['media'] = {'iso': str(iso), 'iso_size': iso.stat().st_size, 'iso_sha256': iso_sha,
                           'disk_sha256': options.disk_sha256, 'blank_disk_bytes': DISK_BYTES, 'manifests': media}
        report['host_controls'] = backend.controls
        gate = Gate(options.hypervisor, options.gate, backend, out, log, iso_sha, clock, sleep, budget, run_id)
        previous = {sig: signal.getsignal(sig) for sig in GUARDED_SIGNALS}

        def interrupt(signum, frame):
            error = Interrupted('interrupted by ' + signal.Signals(signum).name)
            error.signal_name = signal.Signals(signum).name
            raise error
        for sig in (signal.SIGTERM, signal.SIGHUP):
            signal.signal(sig, interrupt)
        try:
            report['hypervisor'] = backend.version()
            report['configuration'] = backend.create()
            report['outcome'] = gate.run()
            report['result'], report['reason'] = 'PASS', 'all pass criteria met'
        except (StepFailure, ToolError, Refusal, res.Refusal, Interrupted, KeyboardInterrupt, OSError, ValueError,
                setup_cd.EvidenceError) as error:
            report['reason'] = str(error) or type(error).__name__
            log.write('FAIL: ' + report['reason'])
            report['last_serial_lines'] = gate.tail_lines[-40:]
            try:
                if backend.state() == 'running':
                    report['failure_screenshot'] = gate.screenshot('failure')['name']
            except (ToolError, OSError, ValueError, RFBError) as shot:
                report['failure_screenshot_error'] = str(shot)[:200]
            if isinstance(backend, VMware):
                report['vmware_log_tail'] = backend.log_tail()
        finally:
            ignored = guard_signals()
            try:
                finish(report, backend, gate, log, out, iso, iso_sha, work, private, clock, ignored)
            finally:
                release_signals(previous)
    return (0 if report['result'] == 'PASS' else 1), report


def finish(report, backend, gate, log, out, iso, iso_sha, work, private, clock, ignored):
    """Cleanup and the report, with the guarded signals ignored."""
    cleanup = {}
    try:
        cleanup.update(backend.cleanup())
    except (ToolError, OSError) as error:
        cleanup['error'] = str(error)[:300]
    if isinstance(backend, VMware):
        if backend.vmx_version():
            report.setdefault('hypervisor', {})['vmx'] = backend.vmx_version()
        report['vnc'] = backend.report()
    if isinstance(backend, QEMU):
        report['qemu'] = {'accelerator': backend.accelerator, 'argv': backend.argv}
    if cleanup.get('powered_off') and cleanup.get('unregistered', True):
        for _ in range(10):   # hypervisor lock files can outlive the stop by a moment
            shutil.rmtree(work, ignore_errors=True)
            if not work.exists():
                break
            time.sleep(1)
    else:
        # Never delete the folder of a VM that may still run: the lead inspects it.
        log.write('the VM was not seen powered off and unregistered; its folder stays: %s' % work)
        cleanup['work_kept'] = str(work)
    cleanup['work_removed'] = not work.exists()
    try:
        work.parent.rmdir()
    except OSError:
        pass
    gate.serial.close()
    report['cleanup'] = cleanup
    report['boots'] = gate.boots
    report['screenshots'] = gate.screens
    report['observations'] = gate.observations
    report['serial'] = {'lines': gate.serial_lines, 'bytes': gate.serial_size, 'dropped': gate.serial_dropped}
    report['iso_sha256_after'] = sha256_file(iso) if iso.is_file() else None
    if report['result'] == 'PASS':
        problems = []
        if report['iso_sha256_after'] != iso_sha:
            problems.append('the ISO changed or vanished during the run')
        if not (cleanup.get('powered_off') and cleanup.get('unregistered') and cleanup['work_removed']):
            problems.append('cleanup incomplete: %s' % cleanup)
        if gate.credential_leak:
            problems.append('a fixture credential reached the serial line')
        if problems:
            report['result'], report['reason'] = 'FAIL', '; '.join(problems)
    report['utc_end'] = utc()
    report['duration_seconds'] = round(clock() - gate.started, 1)
    output = out / 'qualify.log'
    report['signals_ignored_during_cleanup'] = sorted(set(ignored) | set(pending_signals()))
    if report['signals_ignored_during_cleanup']:
        log.write('ignored during cleanup: %s' % ', '.join(report['signals_ignored_during_cleanup']))
    report['release_gates_command'] = gate_command(report, os.path.relpath(output, ROOT))
    log.write('%s: %s' % (report['result'], report['reason']))
    log.write('report: %s' % (out / 'report.json'))
    log.close()
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    leaked = scrub_outputs(out, private)
    stray = [p.name for p in out.iterdir() if not ALLOWED_OUT.fullmatch(p.name)]
    if leaked or stray:
        report['result'] = 'FAIL'
        report['reason'] = 'output check: credential in %s; unexpected files %s' % (leaked, stray)
        report['release_gates_command'] = gate_command(report, os.path.relpath(output, ROOT))
        (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


def main(argv=None):
    options = parse(argv)
    try:
        status, report = qualify(options)
    except (Refusal, res.Refusal) as error:
        print('[qualify-cd] refused: %s' % error, file=sys.stderr)
        return 2
    print('%s %s: %s (%s)' % (report['gate_id'], report['result'], report['reason'], Path(options.out) / 'report.json'))
    print('Record it (the tool never records a gate):')
    print(report['release_gates_command'])
    return status


if __name__ == '__main__':
    sys.exit(main())

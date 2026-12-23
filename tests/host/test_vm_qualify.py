"""fx-vmgate: scripts/vm/qualify_cd.py against fakes only (no VM, QEMU or runner).

Covers the PS/2 set-1 and X keysym mapping of every key setup_install.steps()
presses, the RFB 3.8 client against an in-process server, the step driver on
a synthetic serial log built from the runner's own patterns (no passing
f9-setup-install/f9-setup-real serial log exists in build/test-runs or
build/lead-scratch/u14c), the busy-host refusal, secrets, and cleanup on
timeout through fake VBoxManage, vmrun and QEMU (QMP) executables on PATH.
"""
from contextlib import ExitStack, redirect_stderr
import io
import json
import os
from pathlib import Path
import socket
import stat
import struct
import sys
import tempfile
import threading
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/vm'))
import qualify_cd as q  # noqa: E402

acc = q.acc
install = q.setup_install
SECRETS = [v.encode() for v in install.PASSWORDS.values()]
SHA = 'ab' * 32
VMWARE_KEYMAP = Path('/usr/lib/vmware/vnckeymap/us')

BOOT = ['L:CPU signature=00000623 family=00000006 model=00000002 stepping=00000003', 'L:STAGE menu',
        'SELECT_READY', 'CiukiOS 1.0.0 Beta 1: N Normal / S Safe / L Log / H Hardware / P Probe (3 s)']
KERNEL = ['L:SELECT_SOURCE=menu', 'L:STAGE handoff', 'Ciuki VMM F0 build dc799d8ecf1c - CiukiOS']
# Real Setup CD records in their observed order (lead diag-setupwel serial,
# 2026-12-14, ISO dc799d8ec); f9-setup-real lists them in another order.
SETUP = ['[storage] setup_mode=1 writable=0',
         '[setup] candidate slot=2 session=0 catalog=85 image_block=86 image_sectors=835380 result=0 reason=ok',
         '[setup] media bound slot=2 system=C iso=D result=0',
         '[supervisor] setup pid=2 pgid=2 setup_capability=1',
         '[console] [setup] start version=1 design=640x480',
         '[console] [setup] source_open path=/mnt/d/CDMANIFE.JSN result=0',
         '[console] [setup] source path=D:\\CDMANIFE.JSN result=0',
         '[console] [setup] source path=C:\\SYSTEM\\RELEASE.JSON result=0',
         '[console] [setup] source path=D:\\LICENSES\\INDEX.TXT result=0',
         '[console] [setup] source path=C:\\system\\licenses result=0',
         '[console] [setup] answers path=D:\\SETUP.INF result=-2',
         '[console] [setup] mode=interactive answers=none hardware=supported']
PAGE = '[console] [setup] page='
COMPLETE = ['[console] [setup] install disk=0 components=0x5f unattended=0',
            '[console] [setup] progress phase=3 bytes=4096 total=8192',
            '[console] [setup] progress phase=4 bytes=0 total=0',
            '[console] [setup] progress phase=5 bytes=0 total=0',
            '[console] [setup] status=complete release=' + 'c' * 64 + ' disk=0 letter=C',
            '[storage] writeback drained seq=7 state=idle errors=0 accepted=12 tick_ms=90000']
LOGON = ['[user 7] [logon-ui] view mode=welcome view=list items=3 accounts=1 status=ready']
AUTH = ['[user 6] [logon] authenticated uid=1000; starting session',
        '[user 6] [logon] session 1 created uid=1000',
        '[security] session 1 desktop pid=9 pgid=9 uid=1000 gid=1000 groups=1000,544',
        '[user 9] [desktop] display start mode=3 1024x768x32 saved=0 safe=0',
        '[user 6] [logon] session 1 running uid=1000 start_ms=4120']
TERMINAL = ['[user 9] [desktop] focus pid=12 window=3 titled=1 internal=0 app=Terminal']
OFF = 'POWEROFF'


def install_stages():
    pages = ['licence', 'hardware', 'disk', 'components', 'user', 'account', 'network', 'summary']
    stages = [(None, BOOT), (('n',), KERNEL + SETUP + [PAGE + 'welcome'])]
    for page in pages:
        lines = [PAGE + page] + (['[console] [setup] destination disk=0 install=none'] if page == 'disk' else [])
        stages.append((('f10',), lines))
    return stages + [(('f10',), COMPLETE)]


def cold_stages(first):
    stages = [(None, BOOT), (('n',), KERNEL + (['[user 5] [accounts] first boot: provisioning seed promoted retries=0']
                                              if first else []) + LOGON),
              (('ret',), ['[user 7] [logon-ui] view mode=welcome view=typed field=name']),
              (('ret',), []),
              (('ret',), AUTH + (['[console] [firstboot] summary=ready'] if first else []))]
    if first:
        stages.append((('f10',), ['[console] [firstboot] state=done']))
    stages.append((('ret',), TERMINAL))
    stages += [(('ret',), [])] * (2 if first else 1)
    return stages + [(('ret',), OFF)]


def expected_chords(phases):
    out = []
    for phase in phases:
        session = install.Session(q.install_case(phase), 'feedf00d', '/nonexistent', ROOT)
        steps = session.steps[:2] if phase == 'cd-boot' else session.steps
        for step in steps:
            out += [(tuple(i['chord']), bool(i.get('private'))) for i in session._expand(step.get('actions', []))
                    if 'chord' in i]
    return out


class Clock:
    def __init__(self):
        self.now = 1000.0

    def __call__(self):
        return self.now

    def sleep(self, seconds):
        self.now += max(seconds, 0.001)


class Result:
    def __init__(self, stdout=b'', returncode=0):
        self.stdout, self.stderr, self.returncode = stdout, b'', returncode


class FakeTools:
    def __init__(self, zero=True):
        self.zero = zero
        self.calls = []

    def run(self, argv, **kw):
        self.calls.append(argv)
        if argv[1:2] == ['map']:
            if self.zero:
                return Result(json.dumps([{'start': 0, 'length': q.DISK_BYTES, 'zero': True, 'data': False}]).encode())
            return Result(json.dumps([{'start': 0, 'length': 1 << 20, 'zero': False, 'data': True},
                                      {'start': 1 << 20, 'length': q.DISK_BYTES - (1 << 20), 'zero': True}]).encode())
        return Result()


class FakeBackend(q.Backend):
    """A scripted guest: each boot's stages are released by the chord that
    the real Setup/LOGON/desktop reacts to; OFF powers the guest off."""
    name = 'fake'
    disk_format = 'vdi'

    def __init__(self, work, boots, tools=None, sleep=None, extra=None):
        super().__init__(work, Path('/fake.iso'), tools or FakeTools(), None, sleep, 0)
        self.script = list(boots)
        self.presses, self.events_log, self.boots_started = [], [], 0
        self.running = False
        self.extra = extra or {}
        self.controls = ['fake input']
        self.qemu_img = 'qemu-img'
        self.work.mkdir(parents=True, exist_ok=True)

    @property
    def serial_path(self):
        return self.work / 'serial.log'

    @property
    def disk(self):
        return self.work / 'disk.vdi'

    def version(self):
        return {'name': 'Fake', 'version': '1.0'}

    def create(self):
        return {'kind': '.vbox', 'published_script': 'scripts/vm/ciukios-virtualbox.sh', 'sha256': '0' * 64}

    def emit(self, lines):
        if lines == OFF:
            self.running = False
            self.events_log.append('guest-off')
            return
        with open(self.serial_path, 'a') as stream:
            stream.write(''.join(line + '\n' for line in lines))

    def start(self, cd=False):
        self.boots += 1
        self.serial_rotate()
        self.events_log.append('start cd=%s' % cd)
        self.stages = list(self.script.pop(0))
        self.running = True
        self.emit(self.stages.pop(0)[1])

    def press(self, keys, hold, private):
        self.presses.append((tuple(keys), private))
        if self.stages and self.stages[0][0] == tuple(keys):
            lines = self.stages.pop(0)[1]
            key = (len(self.presses), tuple(keys))
            self.emit(lines if key not in self.extra else self.extra[key](lines))

    def screenshot(self, path):
        Path(path).write_bytes(q.png_encode(4, 2, bytes(24)))
        self.events_log.append('screenshot ' + Path(path).name)
        return 4, 2

    def state(self):
        return 'running' if self.running else 'off'

    def power_off(self):
        self.events_log.append('power_off')
        self.running = False
        return True

    def detach_cd(self):
        self.events_log.append('detach_cd')

    def cleanup(self):
        self.events_log.append('cleanup')
        self.running = False
        return {'powered_off': True, 'unregistered': True}


class Harness(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix='vmgate-'))
        self.addCleanup(lambda: __import__('shutil').rmtree(self.tmp, ignore_errors=True))
        self.iso = self.tmp / 'ciukios-setup.iso'
        self.iso.write_bytes(b'CD001' * 100)
        self.proc = self.tmp / 'proc'
        self.proc.mkdir()
        self.lock = self.tmp / 'locks/.qemu.lock'

    def options(self, hypervisor='virtualbox', gate='cd-install', out='out', extra=()):
        return q.parse(['--hypervisor', hypervisor, '--gate', gate, '--iso', str(self.iso), '--disk-sha256', SHA,
                        '--out', str(self.tmp / out), *extra])

    def qualify(self, options, factory, **kw):
        return q.qualify(options, lock_base=self.lock, proc=self.proc, memory=8 * q.res.GIB,
                         work_root=self.tmp / 'work', source={'commit': '1' * 40, 'tracked_changes': False},
                         backend_factory=factory, **kw)

    def run_fake(self, boots, gate='cd-install', budget=None, tools=None, extra=None):
        clock = Clock()
        holder = {}
        self.runs = getattr(self, 'runs', 0) + 1
        self.out = 'out' if self.runs == 1 else 'out%d' % self.runs

        def factory(options, work, real_tools, log, sleep, deadline, run_id):
            holder['backend'] = FakeBackend(work, boots, tools, sleep, extra=extra)
            return holder['backend']
        status, report = self.qualify(self.options(gate=gate, out=self.out), factory, clock=clock, sleep=clock.sleep,
                                      budget=budget)
        return status, report, holder['backend']

    def out_files(self, out='out'):
        return sorted(p.name for p in (self.tmp / out).iterdir())

    def assert_no_secret(self, out='out'):
        for path in (self.tmp / out).iterdir():
            data = path.read_bytes()
            for value in SECRETS:
                self.assertNotIn(value, data, path.name)


class KeyMapping(unittest.TestCase):
    def test_every_steps_key_has_make_and_break(self):
        chords = {c for c, _ in expected_chords(['install', 'firstboot', 'persisted'])}
        keys = {k for c in chords for k in c}
        self.assertTrue({'n', 'f10', 'tab', 'spc', 'ret', 'up', 'ctrl', 'shift', 'meta_l', 'minus', 'dot',
                         'slash', 'equal'} <= keys)
        for chord in chords:
            make, release = q.chord_scancodes(list(chord))
            self.assertEqual(len(make), len(release))
            expected_break = []
            for key in reversed(chord):
                codes = q.scancodes(key, True)
                expected_break += [b if b == 0xe0 else b | 0x80 for b in codes]
                self.assertTrue(all(b < 0x80 or b == 0xe0 for b in codes), key)
            self.assertEqual(release, expected_break)

    def test_known_codes(self):
        self.assertEqual(q.chord_scancodes(['f10']), ([0x44], [0xc4]))
        self.assertEqual(q.chord_scancodes(['n']), ([0x31], [0xb1]))
        self.assertEqual(q.chord_scancodes(['up']), ([0xe0, 0x48], [0xe0, 0xc8]))
        self.assertEqual(q.chord_scancodes(['ctrl', 'a']), ([0x1d, 0x1e], [0x9e, 0x9d]))
        self.assertEqual(q.chord_scancodes(['meta_l', 'r']), ([0xe0, 0x5b, 0x13], [0x93, 0xe0, 0xdb]))
        self.assertEqual([q.scancodes(k, True) for k in ('ret', 'tab', 'spc', '1', '0', 'minus', 'dot', 'slash', 'equal')],
                         [[0x1c], [0x0f], [0x39], [0x02], [0x0b], [0x0c], [0x34], [0x35], [0x0d]])
        self.assertEqual(q.chord_scancodes(['print']), ([0xe0, 0x2a, 0xe0, 0x37], [0xe0, 0xb7, 0xe0, 0xaa]))
        self.assertEqual(q.chord_scancodes(['pause']), ([0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5], []))

    def test_text_uses_left_shift_for_capitals_and_symbols(self):
        chords = acc.text_chords('ISO-PC')
        self.assertEqual(chords, [['shift', 'i'], ['shift', 's'], ['shift', 'o'], ['minus'], ['shift', 'p'], ['shift', 'c']])
        self.assertEqual(q.chord_scancodes(chords[0]), ([0x2a, 0x17], [0x97, 0xaa]))
        self.assertEqual(q.chord_scancodes(acc.text_chords('>')[0]), ([0x2a, 0x34], [0xb4, 0xaa]))
        self.assertEqual([q.keysym(k) for k in chords[0]], [0xffe1, ord('i')])

    def test_every_qcode_has_scancode_and_keysym(self):
        for qcode in acc.QCODES:
            self.assertTrue(q.scancodes(qcode, True))
            self.assertIsInstance(q.keysym(qcode), int)
        self.assertEqual(q.keysym('f10'), 0xffc7)
        self.assertEqual(q.keysym('meta_l'), 0xffeb)

    @unittest.skipUnless(VMWARE_KEYMAP.is_file(), 'VMware Workstation VNC keymap not installed')
    def test_vmware_us_keymap_agrees_with_set1(self):
        table = {}
        for line in VMWARE_KEYMAP.read_text().splitlines():
            fields = line.split('#')[0].split('=')
            if len(fields) == 2:
                table[int(fields[0], 16)] = int(fields[1], 16)
        for qcode, sym in q.KEYSYMS.items():
            if qcode in ('print', 'pause'):
                continue   # VMware uses the modifier forms; steps() never presses them
            code = q.SET1[qcode]
            self.assertEqual(table[sym], (0x100 | (code & 0xff)) if code > 0xff else code, qcode)


class Images(unittest.TestCase):
    def test_png_round_trip_and_filters(self):
        width, height = 5, 5
        rgb = bytes((x * 37 + y * 11 + c * 5) & 0xff for y in range(height) for x in range(width) for c in range(3))
        self.assertEqual(q.png_decode(q.png_encode(width, height, rgb)), (width, height, rgb))
        # Every PNG filter type (RFC 2083 6.3) on an RGBA image.
        bpp, stride = 4, width * 4
        rgba = bytes((x * 29 + y * 13 + c * 7) & 0xff for y in range(height) for x in range(width) for c in range(4))
        rows, previous = b'', bytes(stride)
        for y in range(height):
            line = rgba[y * stride:(y + 1) * stride]
            kind = y % 5
            out = bytearray()
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = previous[i]
                c = previous[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = [0, a, b, (a + b) >> 1, a if pa <= pb and pa <= pc else b if pb <= pc else c][kind]
                out.append((line[i] - pred) & 0xff)
            rows += bytes([kind]) + bytes(out)
            previous = line

        def chunk(tag, data):
            return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
        png = (q.PNG_SIGNATURE + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)) +
               chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))
        expected = bytearray(width * height * 3)
        expected[0::3], expected[1::3], expected[2::3] = rgba[0::4], rgba[1::4], rgba[2::4]
        self.assertEqual(q.png_decode(png), (width, height, bytes(expected)))

    def test_ppm(self):
        self.assertEqual(q.ppm_decode(b'P6\n2 1\n255\n' + bytes(range(6))), (2, 1, bytes(range(6))))
        with self.assertRaises(ValueError):
            q.ppm_decode(b'P6\n2 1\n255\n' + bytes(3))


class FakeRFBServer(threading.Thread):
    """RFC 6143 server side: 3.8 handshake, ServerInit, then answers each
    FramebufferUpdateRequest with a Bell and raw (optionally resized) frames."""
    def __init__(self, width=4, height=2, security=(1,), version=b'RFB 003.008\n', resize=None):
        super().__init__(daemon=True)
        self.listener = socket.socket()
        self.listener.bind(('127.0.0.1', 0))
        self.listener.listen(4)
        self.port = self.listener.getsockname()[1]
        self.width, self.height, self.security, self.version, self.resize = width, height, security, version, resize
        self.received = {'keys': [], 'requests': [], 'client_version': None, 'pixel_format': None, 'encodings': None}
        self.stop = False

    def pixel(self, x, y):
        return (x * 40 + 10) & 0xff, (y * 90 + 20) & 0xff, (x * y * 30 + 30) & 0xff

    def exact(self, conn, count):
        data = b''
        while len(data) < count:
            chunk = conn.recv(count - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    def run(self):
        while not self.stop:
            try:
                conn, _ = self.listener.accept()
            except OSError:
                return
            try:
                self.serve(conn)
            except (ConnectionError, OSError):
                pass
            finally:
                conn.close()

    def serve(self, conn):
        conn.sendall(self.version)
        self.received['client_version'] = self.exact(conn, 12)
        conn.sendall(bytes([len(self.security)]) + bytes(self.security))
        if not self.security:
            return
        self.received['security'] = self.exact(conn, 1)[0]
        conn.sendall(struct.pack('>I', 0))
        self.received['shared'] = self.exact(conn, 1)[0]
        name = b'fake-vmx'
        conn.sendall(struct.pack('>HH', self.width, self.height) + bytes(16) + struct.pack('>I', len(name)) + name)
        while True:
            kind = self.exact(conn, 1)[0]
            if kind == 0:
                self.received['pixel_format'] = self.exact(conn, 19)
            elif kind == 2:
                _, count = struct.unpack('>BH', self.exact(conn, 3))
                self.received['encodings'] = list(struct.unpack('>%di' % count, self.exact(conn, 4 * count)))
            elif kind == 4:
                self.received['keys'].append(bytes([4]) + self.exact(conn, 7))
            elif kind == 3:
                body = self.exact(conn, 9)
                self.received['requests'].append(body)
                conn.sendall(b'\x02')   # Bell first: the client must skip it
                if self.resize:
                    self.width, self.height = self.resize
                    self.resize = None
                    conn.sendall(struct.pack('>BxH', 0, 1) + struct.pack('>HHHHi', 0, 0, self.width, self.height, -223))
                    continue
                pixels = b''.join(bytes([b, g, r, 0]) for y in range(self.height) for x in range(self.width)
                                  for r, g, b in [self.pixel(x, y)])
                conn.sendall(struct.pack('>BxH', 0, 1) + struct.pack('>HHHHi', 0, 0, self.width, self.height, 0) + pixels)

    def expected_rgb(self):
        return b''.join(bytes(self.pixel(x, y)) for y in range(self.height) for x in range(self.width))

    def close(self):
        self.stop = True
        self.listener.close()


class RFBClient(unittest.TestCase):
    def server(self, **kw):
        server = FakeRFBServer(**kw)
        server.start()
        self.addCleanup(server.close)
        return server

    def test_handshake_keys_and_raw_frame_to_png(self):
        server = self.server()
        client = q.RFB('127.0.0.1', server.port)
        self.addCleanup(client.close)
        client.key(q.keysym('f10'), True)
        client.key(q.keysym('f10'), False)
        width, height, rgb = client.screenshot()
        self.assertEqual(server.received['client_version'], b'RFB 003.008\n')
        self.assertEqual(server.received['security'], 1)
        self.assertEqual(server.received['shared'], 1)
        self.assertEqual(server.received['pixel_format'],
                         b'\x00\x00\x00' + struct.pack('>BBBBHHHBBB3x', 32, 24, 0, 1, 255, 255, 255, 16, 8, 0))
        self.assertEqual(server.received['encodings'], [0, -223])
        self.assertEqual(server.received['keys'], [b'\x04\x01\x00\x00\x00\x00\xff\xc7', b'\x04\x00\x00\x00\x00\x00\xff\xc7'])
        self.assertEqual(server.received['requests'][0], struct.pack('>BHHHH', 0, 0, 0, 4, 2))
        self.assertEqual((width, height, rgb), (4, 2, server.expected_rgb()))
        path = Path(tempfile.mkdtemp(prefix='vmgate-png-')) / 'shot.png'
        self.addCleanup(lambda: __import__('shutil').rmtree(path.parent, ignore_errors=True))
        path.write_bytes(q.png_encode(width, height, rgb))
        self.assertEqual(q.png_decode(path.read_bytes()), (4, 2, server.expected_rgb()))

    def test_desktop_size_then_full_request(self):
        server = self.server(resize=(3, 3))
        client = q.RFB('127.0.0.1', server.port)
        self.addCleanup(client.close)
        width, height, rgb = client.screenshot()
        self.assertEqual((width, height, rgb), (3, 3, server.expected_rgb()))
        self.assertEqual(server.received['requests'][1], struct.pack('>BHHHH', 0, 0, 0, 3, 3))

    def test_refusals(self):
        with self.assertRaisesRegex(q.RFBError, 'no None security'):
            q.RFB('127.0.0.1', self.server(security=(2,)).port)
        with self.assertRaisesRegex(q.RFBError, '3.8 required'):
            q.RFB('127.0.0.1', self.server(version=b'RFB 003.003\n').port)


class Preflight(Harness):
    def make_proc(self, pid, comm, argv):
        entry = self.proc / str(pid)
        entry.mkdir()
        (entry / 'comm').write_text(comm + '\n')
        (entry / 'cmdline').write_bytes(b'\0'.join(a.encode() for a in argv) + b'\0')

    def test_busy_host_refusals(self):
        self.make_proc(10, 'bash', ['bash'])
        self.assertEqual(q.busy_reasons(self.proc, self_pid=1), [])
        self.make_proc(11, 'qemu-system-i386', ['qemu-system-i386', '-m', '512'])
        self.make_proc(12, 'python3', ['python3', '-B', '/x/CiukiOS/scripts/test/run.py', 'acc-t23'])
        self.make_proc(13, 'VBoxHeadless', ['/usr/lib/virtualbox/VBoxHeadless'])
        self.make_proc(14, 'vmware-vmx', ['/usr/lib/vmware/bin/vmware-vmx'])
        reasons = q.busy_reasons(self.proc, self_pid=1)
        self.assertEqual(len(reasons), 4, reasons)
        with ExitStack() as stack, self.assertRaisesRegex(q.Refusal, 'host busy: qemu-system process 11'):
            q.preflight(stack, self.lock, self.proc, 8 * q.res.GIB)
        status = self.options(out='refused')
        with self.assertRaises(q.Refusal):
            self.qualify(status, lambda *a: self.fail('no backend may be created'))
        self.assertFalse((self.tmp / 'refused').exists())
        self.assertFalse((self.tmp / 'work').exists())

    def test_locks_exclude_runner_slots_and_a_second_run(self):
        with ExitStack() as first:
            info = q.preflight(first, self.lock, self.proc, 8 * q.res.GIB)
            self.assertEqual(len(info['locks']), 1 + q.res.SLOT_MAX)
            with ExitStack() as second, self.assertRaisesRegex(q.Refusal, 'is held'):
                q.preflight(second, self.lock, self.proc, 8 * q.res.GIB)
        slot = q.res.slot_paths(self.lock, q.res.SLOT_MAX)[3]
        with q.res.ExclusiveLock(slot), ExitStack() as stack, self.assertRaisesRegex(q.Refusal, 'slot3 is held'):
            q.preflight(stack, self.lock, self.proc, 8 * q.res.GIB)
        with ExitStack() as stack, self.assertRaisesRegex(q.Refusal, 'MemAvailable'):
            q.preflight(stack, self.lock, self.proc, q.res.GIB)

    def test_out_must_be_new_and_sha_checked(self):
        (self.tmp / 'used').mkdir()
        (self.tmp / 'used/report.json').write_text('{}')
        with self.assertRaisesRegex(q.Refusal, 'new or empty'):
            self.qualify(self.options(out='used'), lambda *a: None)
        errors = io.StringIO()
        with self.assertRaises(SystemExit), redirect_stderr(errors):
            q.parse(['--hypervisor', 'qemu', '--gate', 'cd-boot', '--iso', 'x', '--disk-sha256', 'ABC', '--out', 'o'])
        self.assertIn('64 lowercase hex', errors.getvalue())


class Driver(Harness):
    def test_cd_install_passes_with_runner_sequence(self):
        status, report, backend = self.run_fake([install_stages(), cold_stages(True), cold_stages(False)])
        self.assertEqual((status, report['result']), (0, 'PASS'), report.get('reason'))
        self.assertEqual(backend.presses, expected_chords(['install', 'firstboot', 'persisted']))
        self.assertEqual([e for e in backend.events_log if not e.startswith('screenshot')],
                         ['start cd=True', 'power_off', 'detach_cd', 'start cd=False', 'guest-off', 'power_off',
                          'start cd=False', 'guest-off', 'power_off', 'cleanup'])
        self.assertEqual([s['name'] for s in report['screenshots']],
                         ['welcome.png', 'summary.png', 'completion.png', 'installed-boot1.png', 'installed-boot2.png'])
        self.assertEqual([b['label'] for b in report['boots']], ['install', 'cold-boot-1', 'cold-boot-2'])
        self.assertEqual(report['boots'][0]['setup_serial_order_matches_case'], False)
        self.assertEqual(len(report['outcome']['setup_serial']['serial_matched']), 12)
        self.assertEqual(report['observations']['write_behind']['status'], 'drained')
        self.assertEqual([c['logon'] for c in report['outcome']['cold_boots']],
                         ['[user 6] [logon] authenticated uid=1000; starting session'] * 2)
        steps = report['boots'][1]['steps']
        self.assertEqual(steps[-1], {**steps[-1], 'name': 'powered-off', 'status': 'pass', 'event': 'guest power off'})
        typed = next(s for s in steps if s['name'] == 'installed-typed')['stimuli']
        self.assertEqual(typed, [{'typed': 9}, {'keys': 'ret'}, {'private': len(install.PASSWORDS['user'])}, {'keys': 'ret'}])
        self.assertEqual(self.out_files(), ['completion.png', 'installed-boot1.png', 'installed-boot2.png', 'qualify.log',
                                            'report.json', 'serial.log', 'summary.png', 'welcome.png'])
        self.assert_no_secret()
        self.assertFalse((self.tmp / 'work').exists())
        command = report['release_gates_command']
        self.assertIn('scripts/release_gates.py record --gate virtualbox-cd-install --result PASS', command)
        self.assertIn('--disk-sha256 %s --iso-sha256 %s --source-commit %s' % (SHA, report['media']['iso_sha256'], '1' * 40),
                      command)
        self.assertIn("cold boots 2/2", command)
        self.assertTrue(command.endswith('--by lead'))
        serial = (self.tmp / 'out/serial.log').read_text()
        self.assertEqual(serial.count('SELECT_READY'), 3)

    def test_cd_boot_passes_and_checks_the_blank_disk(self):
        tools = FakeTools()
        status, report, backend = self.run_fake([install_stages()[:2]], gate='cd-boot', tools=tools)
        self.assertEqual(status, 0, report.get('reason'))
        self.assertEqual(backend.presses, [(('n',), False)])
        self.assertEqual(report['observations']['blank_disk']['unchanged'], True)
        self.assertEqual(tools.calls[-1], ['qemu-img', 'map', '--output=json', '-f', 'vdi', str(backend.disk)])
        self.assertEqual([e for e in backend.events_log], ['start cd=True', 'screenshot welcome.png', 'power_off', 'cleanup'])
        self.assertIn('blank disk unchanged, hard power off', report['release_gates_command'])
        status, report, _ = self.run_fake([install_stages()[:2]], gate='cd-boot', tools=FakeTools(zero=False))
        self.assertEqual((status, report['reason']), (1, 'the blank disk changed during the Setup CD boot'))

    def test_cd_boot_absent_line_fails(self):
        stages = install_stages()[:2]
        stages[1] = (('n',), KERNEL + SETUP[:3] + ['[setup] media missing'] + SETUP[3:])
        status, report, backend = self.run_fake([stages], gate='cd-boot')
        self.assertEqual(status, 1)
        self.assertIn('[setup] media missing', report['reason'])
        self.assertEqual(backend.events_log[-1], 'cleanup')

    def test_forbidden_setup_error_fails(self):
        stages = install_stages()
        stages[4] = (('f10',), ['[console] [setup] error code=-5 path=C:\\CIUKIOS'])
        status, report, backend = self.run_fake([stages])
        self.assertEqual(status, 1)
        self.assertIn('forbidden serial line', report['reason'])
        self.assertIn('[console] [setup] error code=-5 path=C:\\CIUKIOS', report['last_serial_lines'])
        self.assertEqual(report['failure_screenshot'], 'failure.png')
        self.assertIn('cleanup', backend.events_log)
        self.assertIn('--result FAIL', report['release_gates_command'])

    def test_secret_on_serial_is_redacted_and_fails(self):
        def echo(lines):
            return lines + ['[console] typed ' + install.PASSWORDS['user']]
        stages = install_stages()
        extra = {}
        # The account page's F10 (after both secrets) makes the fake echo one.
        presses = expected_chords(['install'])
        index = max(i for i, (chord, private) in enumerate(presses) if private)
        extra[(index + 2, ('f10',))] = echo
        status, report, _ = self.run_fake([stages], extra=extra)
        self.assertEqual(status, 1)
        self.assertIn('<redacted credential>', report['reason'])
        self.assertIn('[console] typed <private>', (self.tmp / 'out/serial.log').read_text())
        self.assert_no_secret()

    def test_timeout_unexpected_reset_and_power_off(self):
        status, report, backend = self.run_fake([[(None, ['L:CPU signature=1'])]], gate='cd-boot')
        self.assertEqual(status, 1)
        self.assertRegex(report['reason'], r'^step loader: timeout after 600 s waiting for \^SELECT_READY\$')
        self.assertEqual(backend.events_log[-1], 'cleanup')
        status, report, _ = self.run_fake([[(None, ['L:CPU signature=1'])]], gate='cd-boot', budget=30)
        self.assertRegex(report['reason'], r'^cd-boot exceeded its \d+-second bound in step loader waiting for \^SELECT_READY\$$')
        stages = install_stages()
        stages[3] = (('f10',), BOOT)
        status, report, _ = self.run_fake([stages])
        self.assertIn('unexpected guest reset', report['reason'])
        stages = install_stages()
        stages[3] = (('f10',), OFF)
        status, report, _ = self.run_fake([stages])
        self.assertEqual(report['reason'], 'unexpected power off of the VM')


FAKE_VBOX = r'''#!/usr/bin/env python3
import json, os, shutil, sys
D = os.environ['FAKE_VBOX_DIR']; S = os.path.join(D, 'state.json')
state = json.load(open(S)) if os.path.exists(S) else {'vms': {}, 'stage': 0}
args = sys.argv[1:]
with open(os.path.join(D, 'calls.log'), 'a') as f:
    f.write(json.dumps(args) + '\n')
def save():
    json.dump(state, open(S, 'w'))
def emit(vm, stage):
    lines = stage['lines']
    if lines == 'POWEROFF':
        vm['state'] = 'poweroff'; return
    with open(vm['uart'], 'a') as f:
        f.write(''.join(l + '\n' for l in lines))
cmd = args[0] if args else ''
if cmd == '--version':
    print('7.2.22r175245'); sys.exit(0)
if cmd == 'showvminfo':
    vm = state['vms'].get(args[1])
    if not vm: sys.exit(1)
    print('name="%s"\nmemory=%s\nVMState="%s"' % (args[1], vm.get('memory', 0), vm['state'])); sys.exit(0)
if cmd == 'createvm':
    name = args[args.index('--name') + 1]; base = args[args.index('--basefolder') + 1]
    d = os.path.join(base, name); os.makedirs(d, exist_ok=True)
    open(os.path.join(d, name + '.vbox'), 'w').write('<VirtualBox/>\n')
    state['vms'][name] = {'state': 'poweroff', 'dir': d}; save(); sys.exit(0)
if cmd == 'modifyvm':
    vm = state['vms'][args[1]]
    vm['memory'] = args[args.index('--memory') + 1]
    vm['uart'] = args[args.index('--uart-mode1') + 2]; save(); sys.exit(0)
if cmd == 'createmedium':
    open(args[args.index('--filename') + 1], 'wb').write(b'<<< VDI >>>'); sys.exit(0)
if cmd == 'storageattach':
    vm = state['vms'][args[1]]
    vm[args[args.index('--type') + 1]] = args[args.index('--medium') + 1]; save(); sys.exit(0)
if cmd == 'startvm':
    vm = state['vms'][args[1]]; vm['state'] = 'running'
    stages = json.load(open(os.path.join(D, 'guest.json')))
    emit(vm, stages[0]); state['stage'] = 1; save(); sys.exit(0)
if cmd == 'controlvm':
    vm = state['vms'][args[1]]
    if vm['state'] != 'running': sys.exit(1)
    if args[2] == 'keyboardputscancode':
        stages = json.load(open(os.path.join(D, 'guest.json')))
        codes = [int(x, 16) for x in args[3:]]
        if state['stage'] < len(stages) and stages[state['stage']]['trigger'] == codes:
            emit(vm, stages[state['stage']]); state['stage'] += 1
    elif args[2] == 'screenshotpng':
        shutil.copy(os.path.join(D, 'shot.png'), args[3])
    elif args[2] == 'poweroff':
        vm['state'] = 'poweroff'
    save(); sys.exit(0)
if cmd == 'unregistervm':
    vm = state['vms'].pop(args[1])
    if '--delete' in args:
        for name in os.listdir(vm['dir']):
            if name.endswith(('.vdi', '.vbox')): os.unlink(os.path.join(vm['dir'], name))
    save(); sys.exit(0)
if cmd == 'storagectl':
    sys.exit(0)
sys.exit(2)
'''

FAKE_QEMU_IMG = r'''#!/usr/bin/env python3
import json, sys
args = sys.argv[1:]
if args[0] == 'map':
    print(json.dumps([{'start': 0, 'length': 4294967296, 'depth': 0, 'present': False, 'zero': True, 'data': False}]))
elif args[0] == 'create':
    open(args[-2], 'wb').write(b'QFI\xfb')
'''

FAKE_VMRUN = r'''#!/usr/bin/env python3
import json, os, sys
D = os.environ['FAKE_VMRUN_DIR']; S = os.path.join(D, 'state.json')
state = json.load(open(S)) if os.path.exists(S) else {'running': []}
args = sys.argv[1:]
with open(os.path.join(D, 'calls.log'), 'a') as f:
    f.write(json.dumps(args) + '\n')
if not args:
    print('\nvmrun version 1.17.0.25688693\n\nUsage: vmrun [AUTHENTICATION-FLAGS] COMMAND [PARAMETERS]'); sys.exit(255)
assert args[:2] == ['-T', 'ws']
cmd = args[2]
if cmd == 'start':
    state['running'].append(args[3])
    open(os.path.join(os.path.dirname(args[3]), 'vmware.log'), 'w').write(
        '2026-12-24T09:00:00.000Z In(05) vmx Log for VMware Workstation pid=42 version=17.6.4 build=build-25688693 option=Release\n')
elif cmd == 'list':
    print('Total running VMs: %d' % len(state['running']))
    for vmx in state['running']: print(vmx)
elif cmd == 'stop':
    if args[3] not in state['running']:
        print('Error: The virtual machine is not powered on'); sys.exit(255)
    state['running'].remove(args[3])
json.dump(state, open(S, 'w'))
'''

FAKE_VDISK = r'''#!/usr/bin/env python3
import sys
open(sys.argv[-1], 'wb').write(b'KDMV')
'''

FAKE_SYSTEMD_RUN = r'''#!/usr/bin/env python3
import os, sys
args = sys.argv[1:]
with open(os.environ['FAKE_QEMU_LOG'], 'a') as f:
    f.write('systemd-run ' + ' '.join(args[:args.index('--')]) + '\n')
rest = args[args.index('--') + 1:]
os.execvp(rest[0], rest)
'''

FAKE_QEMU = r'''#!/usr/bin/env python3
import json, os, socket, sys
args = sys.argv[1:]
if args == ['--version']:
    print('QEMU emulator version 11.1.4\nCopyright (c) 2003-2026 Fabrice Bellard and the QEMU Project developers'); sys.exit(0)
if args[:2] == ['-accel', 'help']:
    print('Accelerators supported in QEMU binary:\ntcg'); sys.exit(0)
with open(os.environ['FAKE_QEMU_LOG'], 'a') as f:
    f.write('qemu ' + json.dumps(args) + '\n')
path = args[args.index('-qmp') + 1][len('unix:'):].split(',')[0]
serial = args[args.index('-serial') + 1][len('file:'):]
open(serial, 'w').write('L:CPU signature=00000623\n')
server = socket.socket(socket.AF_UNIX); server.bind(path); server.listen(1)
conn, _ = server.accept(); stream = conn.makefile('rwb')
def send(value):
    stream.write(json.dumps(value).encode() + b'\n'); stream.flush()
send({'QMP': {'version': {'qemu': {'major': 11, 'minor': 1, 'micro': 4}}, 'capabilities': []}})
for line in stream:
    command = json.loads(line); name = command['execute']; result = {}
    if name == 'query-status': result = {'status': 'running', 'running': True}
    elif name == 'query-kvm': result = {'enabled': False, 'present': True}
    elif name == 'screendump':
        open(command['arguments']['filename'], 'wb').write(b'P6\n640 480\n255\n' + bytes(640 * 480 * 3))
    send({'return': result, 'id': command.get('id')})
    if name == 'quit':
        sys.exit(0)
'''


class FakeExecutables(Harness):
    def setUp(self):
        super().setUp()
        self.bin = self.tmp / 'bin'
        self.bin.mkdir()
        self.state = self.tmp / 'state'
        self.state.mkdir()
        env = {'PATH': str(self.bin) + os.pathsep + os.environ['PATH'], 'FAKE_VBOX_DIR': str(self.state),
               'FAKE_VMRUN_DIR': str(self.state), 'FAKE_QEMU_LOG': str(self.state / 'qemu.log')}
        saved = {k: os.environ.get(k) for k in env}
        os.environ.update(env)

        def restore():
            for key, value in saved.items():
                if value is None:
                    os.environ.pop(key, None)
                else:
                    os.environ[key] = value
        self.addCleanup(restore)
        for name, text in (('VBoxManage', FAKE_VBOX), ('qemu-img', FAKE_QEMU_IMG), ('vmrun', FAKE_VMRUN),
                           ('vmware-vdiskmanager', FAKE_VDISK), ('systemd-run', FAKE_SYSTEMD_RUN),
                           ('qemu-system-x86_64', FAKE_QEMU)):
            path = self.bin / name
            path.write_text(text)
            path.chmod(path.stat().st_mode | stat.S_IXUSR)
        (self.state / 'shot.png').write_bytes(q.png_encode(640, 480, bytes(640 * 480 * 3)))

    def guest(self, stages):
        rows = [{'trigger': None if t is None else q.chord_scancodes(list(t))[0], 'lines': lines} for t, lines in stages]
        (self.state / 'guest.json').write_text(json.dumps(rows))

    def calls(self):
        return [json.loads(line) for line in (self.state / 'calls.log').read_text().splitlines()]

    def test_virtualbox_cd_boot_through_published_script(self):
        self.guest(install_stages()[:2])
        status, report = self.qualify(self.options(gate='cd-boot'), q.make_backend)
        self.assertEqual(status, 0, report.get('reason'))
        calls = self.calls()
        names = [c[0] for c in calls]
        self.assertEqual(names[:10], ['--version', 'showvminfo', 'createvm', 'modifyvm', 'storagectl', 'createmedium',
                                      'storageattach', 'storageattach', 'showvminfo', 'startvm'])
        modify = calls[3]
        for option in ('--memory', '512', '--chipset', 'piix3', '--keyboard', 'ps2', '--uart-mode1', 'file'):
            self.assertIn(option, modify)
        self.assertIn(['controlvm', calls[2][2], 'keyboardputscancode', '31'], calls)
        self.assertIn(['controlvm', calls[2][2], 'keyboardputscancode', 'b1'], calls)
        self.assertIn(['controlvm', calls[2][2], 'poweroff'], calls)
        self.assertEqual(calls[-1], ['unregistervm', calls[2][2], '--delete'])
        detach = calls.index(['storageattach', calls[2][2], '--storagectl', 'IDE', '--port', '1', '--device', '0',
                              '--type', 'dvddrive', '--medium', 'emptydrive'])
        self.assertLess(detach, len(calls) - 1)
        self.assertEqual(report['hypervisor']['version'], '7.2.22r175245')
        self.assertEqual(report['configuration']['kind'], '.vbox')
        self.assertEqual(report['configuration']['memory_mib'], 512)
        self.assertIn('.vbox sha256 %s, 512 MiB' % report['configuration']['sha256'][:16], report['release_gates_command'])
        self.assertEqual(report['observations']['welcome']['artifact'], 'welcome.png')
        self.assertTrue(self.iso.is_file())
        self.assertEqual(self.out_files(), ['qualify.log', 'report.json', 'serial.log', 'welcome.png'])
        self.assertFalse((self.tmp / 'work').exists())

    def test_virtualbox_cleanup_on_timeout(self):
        self.guest([(None, [])])
        status, report = self.qualify(self.options(gate='cd-boot'), q.make_backend, budget=3)
        self.assertEqual(status, 1)
        self.assertRegex(report['reason'], r'^cd-boot exceeded its \d+-second bound in step loader waiting for \^SELECT_READY\$$')
        name = self.calls()[2][2]
        self.assertIn(['controlvm', name, 'poweroff'], self.calls())
        self.assertEqual(self.calls()[-1], ['unregistervm', name, '--delete'])
        self.assertEqual(report['cleanup'], {'powered_off': True, 'unregistered': True, 'work_removed': True})
        self.assertEqual(report['failure_screenshot'], 'failure.png')
        self.assertEqual(json.loads((self.state / 'state.json').read_text())['vms'], {})
        self.assertEqual(self.out_files(), ['failure.png', 'qualify.log', 'report.json', 'serial.log'])
        self.assertFalse((self.tmp / 'work').exists())
        self.assertIn('--result FAIL', report['release_gates_command'])

    def test_vmware_cleanup_on_timeout_with_vnc(self):
        server = FakeRFBServer(width=640, height=480)
        server.start()
        self.addCleanup(server.close)
        options = self.options(hypervisor='vmware', gate='cd-boot', extra=['--vnc-port', str(server.port)])
        status, report = self.qualify(options, q.make_backend, budget=3)
        self.assertEqual(status, 1)
        self.assertRegex(report['reason'], r'^cd-boot exceeded its \d+-second bound in step loader waiting for \^SELECT_READY\$$')
        calls = self.calls()
        vmx = calls[1][3]
        self.assertEqual(calls[1], ['-T', 'ws', 'start', vmx, 'nogui'])
        self.assertIn(['-T', 'ws', 'stop', vmx, 'hard'], calls)
        self.assertEqual(json.loads((self.state / 'state.json').read_text())['running'], [])
        self.assertEqual(report['failure_screenshot'], 'failure.png')
        self.assertEqual(q.png_decode((self.tmp / 'out/failure.png').read_bytes())[:2], (640, 480))
        self.assertEqual(report['hypervisor']['vmx'], '17.6.4 build-25688693')
        conf = report['configuration']
        self.assertEqual(conf['host_control_lines'], ['RemoteDisplay.vnc.enabled = "TRUE"',
                                                      'RemoteDisplay.vnc.port = "%d"' % server.port,
                                                      'RemoteDisplay.vnc.ip = "127.0.0.1"',
                                                      'RemoteDisplay.vnc.keyMap = "us"'])
        published = q.ROOT / 'scripts/vm/ciukios-vmware.py'
        self.assertTrue(published.is_file())
        self.assertNotEqual(conf['published_sha256'], conf['sha256'])
        self.assertEqual(report['cleanup']['work_removed'], True)
        self.assertFalse(Path(vmx).parent.exists())
        self.assertEqual(self.out_files(), ['failure.png', 'qualify.log', 'report.json', 'serial.log'])

    def test_vmware_vmx_copy_and_cd_detach(self):
        log = q.Log(self.tmp / 'x.log')
        self.addCleanup(log.close)
        backend = q.VMware(self.tmp / 'w', self.iso, q.Tools(log), log, lambda s: None, 0, vnc_port=5977)
        backend.create()
        text = backend.vmx.read_text()
        spec = __import__('importlib.util').util.spec_from_file_location('vmware_config', backend.CREATE)
        module = __import__('importlib.util').util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertTrue(text.startswith(module.render(self.iso.resolve(), backend.directory.absolute())))
        self.assertTrue(text.endswith('RemoteDisplay.vnc.keyMap = "us"\n'))
        self.assertIn('ide1:0.startConnected = "TRUE"', text)
        backend.detach_cd()
        self.assertIn('ide1:0.startConnected = "FALSE"', backend.vmx.read_text())
        self.assertNotIn('ide1:0.startConnected = "TRUE"', backend.vmx.read_text())

    def test_qemu_published_launcher_and_cleanup_on_timeout(self):
        holder = {}

        def factory(options, work, tools, log, sleep, deadline, run_id):
            holder['b'] = q.QEMU(work, Path(options.iso).absolute(), tools, log, sleep, deadline, 'qemu-system-x86_64',
                                 'qemu-img', run_id, systemd_run=str(self.bin / 'systemd-run'))
            return holder['b']
        status, report = self.qualify(self.options(hypervisor='qemu', gate='cd-boot'), factory, budget=4)
        self.assertEqual(status, 1, report)
        self.assertRegex(report['reason'], r'^cd-boot exceeded its \d+-second bound in step loader waiting for \^SELECT_READY\$$')
        log = (self.state / 'qemu.log').read_text().splitlines()
        self.assertTrue(log[0].startswith('systemd-run --user --scope --quiet --unit=ciuki-vmgate-'))
        self.assertIn('-p MemoryMax=1500M -p MemorySwapMax=0', log[0])
        argv = json.loads(log[1][len('qemu '):])
        sys.path.insert(0, str(ROOT / 'scripts'))
        import release_stable
        launcher = ['-accel', 'tcg'] + release_stable.QEMU_OPTIONS.split()
        self.assertEqual(argv[:len(launcher)], launcher)
        self.assertEqual(argv[len(launcher):len(launcher) + 6], ['-display', 'none', '-no-shutdown', '-serial',
                                                                   'file:serial.log', '-qmp'])
        self.assertEqual(argv[-4:], ['-cdrom', str(self.iso.absolute()), '-boot', 'd'])
        self.assertEqual(report['qemu']['accelerator'], 'tcg')
        self.assertEqual(report['failure_screenshot'], 'failure.png')
        self.assertEqual(q.png_decode((self.tmp / 'out/failure.png').read_bytes())[:2], (640, 480))
        self.assertEqual(report['cleanup'], {'powered_off': True, 'unregistered': True, 'work_removed': True})
        self.assertEqual(holder['b'].process.poll(), 0)
        self.assertEqual(report['configuration']['qemu_options'], release_stable.QEMU_OPTIONS)
        self.assertEqual(self.out_files(), ['failure.png', 'qualify.log', 'report.json', 'serial.log'])
        cold = holder['b'].boot_argv(False)
        self.assertNotIn('-cdrom', cold)
        self.assertNotIn('-boot', cold)


if __name__ == '__main__':
    unittest.main()

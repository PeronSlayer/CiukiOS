"""fx-cxzmodem: production engines, independent wire vectors and real tty peers.

No download or package installation at test time. Set CIUKI_SZ/CIUKI_RZ to
extracted lrzsz executables, or install sz/rz on PATH. Missing peers are SKIP,
never qualification. Temporary files, child processes and ptys are cleaned up.
"""
# SPDX-License-Identifier: MIT
import binascii
import os
from pathlib import Path
import pty
import select
import shutil
import struct
import subprocess
import tempfile
import time
import tty
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
FLAGS = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all']


def quote(data):
    return b''.join(bytes((24, ord('l') if c == 127 else ord('m') if c == 255 else c ^ 64))
                    if c & 127 < 32 or c in (127, 255) else bytes((c,)) for c in data)


def header(kind, position=0, fcs=0):
    body = bytes((kind,)) + struct.pack('<I', position)
    if fcs == 32:
        return b'*\x18C' + quote(body + struct.pack('<I', zlib.crc32(body)))
    crc = struct.pack('>H', binascii.crc_hqx(body, 0))
    if fcs == 16:
        return b'*\x18A' + quote(body + crc)
    return b'**\x18B' + (body + crc).hex().encode() + b'\r\n' + (b'' if kind in (3, 8) else b'\x11')


def data_packet(data, fcs, end=b'k'):
    checked = data + end
    crc = struct.pack('<I', zlib.crc32(checked)) if fcs == 32 else struct.pack('>H', binascii.crc_hqx(checked, 0))
    return quote(data) + b'\x18' + end + quote(crc)


def payload(size):
    # All bytes, runs, @CR (Telenet), flow control, DEL/FF, real Ctrl-Z tail.
    raw = bytes(range(256)) * (size // 256 + 1)
    return (raw[:size - 1] + b'\x1a') if size else b''


def y_packet(number, data):
    """Independent CRC-16 block oracle (including filename and null headers)."""
    assert len(data) in (128, 1024)
    return bytes((1 if len(data) == 128 else 2, number, number ^ 255)) + data + struct.pack('>H', binascii.crc_hqx(data, 0))


def executable(variable, names):
    if os.environ.get(variable):
        path = Path(os.environ[variable]).resolve()
        if not os.access(path, os.X_OK):
            raise RuntimeError(f'{variable} is not executable: {path}')
        return str(path)
    for name in names:
        if path := shutil.which(name):
            return path
    return None


class WireProcess:
    """Independent vector driver; exact bytes through pipes, no engine oracle."""
    def __init__(self, case, args):
        self.case = case
        self.p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        case.addCleanup(self.close)

    def close(self):
        if self.p.poll() is None:
            self.p.kill()
        self.p.wait()
        for stream in (self.p.stdin, self.p.stdout, self.p.stderr):
            stream.close()

    def send(self, data):
        # Deliberately split escapes and four-byte checksums.
        for at in range(0, len(data), 7):
            self.p.stdin.write(data[at:at + 7])
            self.p.stdin.flush()

    def expect(self, expected):
        received = bytearray()
        deadline = time.monotonic() + 5
        while len(received) < len(expected) and time.monotonic() < deadline:
            if select.select([self.p.stdout], [], [], .1)[0]:
                got = os.read(self.p.stdout.fileno(), len(expected) - len(received))
                if not got:
                    break
                received.extend(got)
        self.case.assertEqual(bytes(received), expected)

    def done(self):
        self.p.wait(timeout=5)
        self.case.assertEqual(self.p.returncode, 0, self.p.stderr.read().decode())


class TransferPeerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host/transfer-peer'
        parent.mkdir(parents=True, exist_ok=True)
        cls.scratch = tempfile.TemporaryDirectory(dir=parent)
        cls.addClassCleanup(cls.scratch.cleanup)
        cls.folder = Path(cls.scratch.name)
        cls.adapter = cls.folder / 'adapter'
        subprocess.run([*FLAGS, str(ROOT / 'tests/host/desktop/transfer_peer.c'),
                        str(ROOT / 'apps/serial/transfer.c'), str(ROOT / 'apps/serial/xmodem.c'),
                        '-o', str(cls.adapter)], check=True)

    def test_independent_receive(self):
        for fcs in (16, 32):
            with self.subTest(fcs=fcs), tempfile.TemporaryDirectory(dir=self.folder) as work:
                target = Path(work) / 'out.bin'
                wire = WireProcess(self, [str(self.adapter), 'z', 'receive', str(target)])
                wire.expect(header(1, 0x20000400))
                meta = b'vector.bin\x001041 12345670 0\x00'
                wire.send(header(4, 0, fcs) + data_packet(meta, fcs))
                wire.expect(header(9))
                content = payload(1041)
                # Invalid header and data CRCs must not commit any payload.
                bad = bytearray(header(10, 0, fcs));bad[-1] ^= 1
                wire.send(bad)
                wire.expect(header(9))
                corrupt = bytearray(data_packet(content[:1024], fcs));corrupt[100] ^= 1
                wire.send(header(10, 0, fcs) + corrupt)
                wire.expect(header(9))
                self.assertEqual(target.read_bytes(), b'')
                # The historical ZEOF rule avoids a duplicate restart request.
                wire.send(header(11, len(content)))
                wire.send(header(10, 0, fcs) + data_packet(content[:1024], fcs, b'j'))
                wire.expect(header(3, 1024))
                wire.send(data_packet(content[1024:], fcs))
                wire.expect(header(3, len(content)))
                wire.send(header(11, len(content)))
                wire.expect(header(1, 0x20000400))
                wire.send(header(8))
                wire.expect(header(8))
                wire.done()
                self.assertEqual(target.read_bytes(), content)
                print(f'independent receive CRC-{fcs}: PASS (bad CRC, stale EOF, streaming, exact binary)')

    def test_independent_send_resume(self):
        for fcs in (16, 32):
            with self.subTest(fcs=fcs), tempfile.TemporaryDirectory(dir=self.folder) as work:
                source = Path(work) / 'source.bin';content = payload(2081);source.write_bytes(content)
                os.utime(source, (1000000000, 1000000000))
                wire = WireProcess(self, [str(self.adapter), 'zcr', 'send', str(source)])
                wire.expect(header(0))
                wire.send(header(1, 1024 | (0x20000000 if fcs == 32 else 0)))
                meta = b'peer.bin\x002081 ' + b'%o' % 1000000000 + b' 0\x00'
                wire.expect(header(4, 3 << 24, fcs) + data_packet(meta, fcs))
                offset = 377
                wire.send(header(9, offset))
                while offset < len(content):
                    end = min(offset + 1024, len(content))
                    wire.expect(header(10, offset, fcs) + data_packet(content[offset:end], fcs))
                    offset = end;wire.send(header(3, offset))
                wire.expect(header(11, len(content)))
                wire.send(header(1, 1024 | (0x20000000 if fcs == 32 else 0)))
                wire.expect(header(8));wire.send(header(8));wire.expect(b'OO');wire.done()
                print(f'independent send CRC-{fcs}: PASS (ZCRESUM, ZRPOS=377, CRC and quoting oracle)')

    def test_independent_receive_resume(self):
        for fcs in (16, 32):
            with self.subTest(fcs=fcs), tempfile.TemporaryDirectory(dir=self.folder) as work:
                target = Path(work) / 'partial';content = payload(2081)
                target.write_bytes(content[:377])
                wire = WireProcess(self, [str(self.adapter), 'zcr', 'receive', str(target)])
                wire.expect(header(1, 0x20000400))
                wire.send(header(4, 3 << 24, fcs) + data_packet(b'vector.bin\x002081 12345670 0\x00', fcs))
                wire.expect(header(9, 377))
                wire.send(header(10, 377, fcs) + data_packet(content[377:1401], fcs, b'i') +
                          data_packet(content[1401:], fcs, b'h'))
                wire.send(header(11, len(content)));wire.expect(header(1, 0x20000400))
                wire.send(header(8));wire.expect(header(8));wire.done()
                self.assertEqual(target.read_bytes(), content)
                print(f'independent receive resume CRC-{fcs}: PASS (persistent prefix, ZRPOS=377, exact binary)')

    def test_independent_yg(self):
        """Forsberg section 5/Figure 6: no header/data/null ACK, ACK only EOT."""
        for size in (0, 128, 2081):
            with self.subTest(direction='receive', size=size), tempfile.TemporaryDirectory(dir=self.folder) as work:
                target = Path(work) / 'out.bin';content = payload(size)
                wire = WireProcess(self, [str(self.adapter), 'yg', 'receive', str(target)])
                wire.expect(b'G')
                meta = b'vector.bin\x00' + str(size).encode() + b'\x00'
                wire.send(y_packet(0, meta.ljust(128, b'\x00')))
                wire.expect(b'G')  # ACK,G here is a protocol error.
                for number, at in enumerate(range(0, size, 1024), 1):
                    block = content[at:at + 1024]
                    wire.send(y_packet(number, block.ljust(128 if len(block) <= 128 else 1024, b'\x1a')))
                wire.send(b'\x04');wire.expect(b'\x06G')  # No data ACKs may precede EOT's ACK.
                wire.send(y_packet(0, bytes(128)));wire.done()
                self.assertEqual(wire.p.stdout.read(), b'')
                self.assertEqual(target.read_bytes(), content)
        for size in (0, 128):
            with self.subTest(direction='send', size=size), tempfile.TemporaryDirectory(dir=self.folder) as work:
                source = Path(work) / 'source.bin';content = payload(size);source.write_bytes(content)
                wire = WireProcess(self, [str(self.adapter), 'yg', 'send', str(source)])
                wire.send(b'G')
                meta = b'peer.bin\x00' + str(size).encode() + b'\x00'
                wire.expect(y_packet(0, meta.ljust(128, b'\x00')))
                wire.send(b'G')  # No ACK for the filename block.
                if size: wire.expect(y_packet(1, content))
                wire.expect(b'\x04');wire.send(b'\x06G')
                wire.expect(y_packet(0, bytes(128)))
                wire.done()  # Sender must finish without a null-header ACK.
                self.assertEqual(wire.p.stdout.read(), b'')
        print('independent YMODEM-G: PASS (G-only header, no data/null ACK, EOT ACK,G)')

    def bridge(self, left, right, left_dir, right_dir, interrupt=None, capture_right_output=False):
        """Two raw ptys, bounded fragmented relay; no loopback/self peer shortcut."""
        masters, slaves, children, logs, readers = [], [], [], [], []
        trace = [bytearray(), bytearray()]
        try:
            for side, (args, cwd) in enumerate(((left, left_dir), (right, right_dir))):
                master, slave = pty.openpty();masters.append(master);slaves.append(slave)
                tty.setraw(slave);os.set_blocking(master, False)
                log = tempfile.TemporaryFile(dir=self.folder);logs.append(log)
                # lrzsz G sends the null header without waiting for ACK, then
                # io_mode(0) calls tcflush(TCIOFLUSH). On a pty that can erase
                # output before the relay reads it. Capture its stdout in a
                # pipe so exit cannot discard bytes already written. Its tty
                # input and Ciuki's input/output still use the two raw ptys;
                # the relay preserves the same fragmentation and wire bytes.
                piped = side == 1 and capture_right_output
                children.append(subprocess.Popen(args, cwd=cwd, stdin=slave,
                                                 stdout=subprocess.PIPE if piped else slave, stderr=log))
                reader = children[-1].stdout.fileno() if piped else master
                os.set_blocking(reader, False);readers.append(reader)
            # Keep the slaves until both processes exit: a transient peer exit
            # must not turn a pending final response into EIO on its tty master.
            pending = [bytearray(), bytearray()];deadline = time.monotonic() + 45
            active_readers = list(readers)
            while time.monotonic() < deadline:
                readable, writable, _ = select.select(active_readers, [masters[i] for i in range(2) if pending[i]], [], .01)
                for reader in readable:
                    side = readers.index(reader)
                    try:
                        chunk = os.read(reader, 127)
                    except BlockingIOError:
                        continue
                    if chunk:
                        trace[side].extend(chunk);pending[1-side].extend(chunk)
                    else:
                        active_readers.remove(reader)
                for master in writable:
                    side = masters.index(master)
                    try:
                        n = os.write(master, pending[side][:37])
                    except BlockingIOError:
                        continue
                    del pending[side][:n]
                if interrupt is not None and interrupt.exists() and interrupt.stat().st_size >= 4096:
                    # SIGKILL both processes during a real in-progress session.
                    for child in children:
                        if child.poll() is None: child.kill()
                    break
                if all(child.poll() is not None for child in children) and not any(pending) and not readable:
                    break
            else:
                diagnostics = []
                for log in logs:
                    log.seek(0);diagnostics.append(log.read().decode(errors='replace'))
                self.fail(f'pty transfer timed out: status={[p.poll() for p in children]}, '
                          f'pending={[len(p) for p in pending]}, '
                          f'trace={[(len(t), t[-160:].hex()) for t in trace]}\n' + '\n'.join(diagnostics))
            for child in children: child.wait(timeout=5)
            diagnostics = []
            for log in logs:
                log.seek(0);diagnostics.append(log.read().decode(errors='replace'))
            if interrupt is None:
                self.assertEqual([p.returncode for p in children], [0, 0], '\n'.join(diagnostics))
            else:
                self.assertTrue(interrupt.exists() and 0 < interrupt.stat().st_size < 65573, diagnostics)
            return trace, diagnostics
        finally:
            for child in children:
                if child.poll() is None: child.kill()
                child.wait()
                if child.stdout is not None: child.stdout.close()
            for fd in masters + slaves: os.close(fd)
            for log in logs: log.close()

    def test_pty_adapter(self):
        """Validate the relay itself even when no external package is installed."""
        for protocol in ('z', 'zcr', 'y', 'yg', 'k', 'x', 'x1', 'xsum'):
            with self.subTest(protocol=protocol), tempfile.TemporaryDirectory(dir=self.folder) as work:
                source, target = Path(work) / 'source', Path(work) / 'target'
                # XMODEM has no length; an aligned, non-pad tail is unambiguous.
                content = payload(4096)[:-1] + b'!';source.write_bytes(content)
                self.bridge([str(self.adapter), protocol, 'send', str(source)],
                            [str(self.adapter), protocol, 'receive', str(target)], work, work)
                self.assertEqual(target.read_bytes(), content)
                print(f'pty harness {protocol}: PASS (production pair; not independent peer evidence)')

    def test_pty_crash_resume(self):
        """Exercise the kill/restart harness without claiming external evidence."""
        for sending in (True, False):
            with self.subTest(sending=sending), tempfile.TemporaryDirectory(dir=self.folder) as work:
                source, target = Path(work) / 'source', Path(work) / 'target'
                content = payload(65573);source.write_bytes(content)
                sender = [str(self.adapter), 'zcr', 'send', str(source)]
                receiver = [str(self.adapter), 'zcr', 'receive', str(target)]
                left, right = (sender, receiver) if sending else (receiver, sender)
                self.bridge(left, right, work, work, interrupt=target)
                partial = target.read_bytes()
                self.assertEqual(partial, content[:len(partial)])
                _, logs = self.bridge(left, right, work, work)
                self.assertEqual(target.read_bytes(), content)
                self.assertIn(f'resume={len(partial)}\n', logs[1 if sending else 0])
                self.assertIn(f'seek={len(partial)}\n', logs[0 if sending else 1])
                print(f'pty crash harness {"send" if sending else "receive"}: PASS partial={len(partial)} (production pair only)')

    def test_lrzsz(self):
        sz, rz = executable('CIUKI_SZ', ('sz', 'lsz')), executable('CIUKI_RZ', ('rz', 'lrz'))
        if not sz or not rz:
            if os.environ.get('CIUKI_REQUIRE_LRZSZ') == '1':
                self.fail('required lrzsz unavailable: set CIUKI_SZ/CIUKI_RZ')
            self.skipTest('independent lrzsz unavailable: install/extract package and set CIUKI_SZ/CIUKI_RZ')
        for peer in (sz, rz):
            result = subprocess.run([peer, '--version'], capture_output=True, text=True, check=True)
            print(result.stdout.strip())
        for protocol, mode in (('z', []), ('zcr', ['-r']), ('y', ['--ymodem']),
                               ('yg', ['--ymodem']), ('x', ['--xmodem']), ('x1', ['--xmodem', '-k']),
                               ('xsum', ['--xmodem'])):
            for sending in (True, False):
                # lrzsz supports YMODEM-G only as a sender (lsz.1); rz has
                # no -G option. Keep our outgoing G evidence in the unit suite.
                if protocol == 'yg' and sending: continue
                for size in (0, 4096, 65573):
                    # XMODEM lacks a length field and cannot disambiguate tail
                    # padding. Keep its witnesses aligned and with a real ! tail.
                    if protocol.startswith('x') and size != 4096: continue
                    with self.subTest(protocol=protocol, sending=sending, size=size):
                        self.lrzsz_transfer(protocol, mode, sending, size, sz, rz)

    def lrzsz_transfer(self, protocol, mode, sending, size, sz, rz):
        with tempfile.TemporaryDirectory(dir=self.folder) as work:
            a, b = Path(work) / 'a', Path(work) / 'b';a.mkdir();b.mkdir()
            content = payload(size)
            if protocol.startswith('x'): content = content[:-1] + b'!'
            (a / 'peer.bin').write_bytes(content)
            adapter = [str(self.adapter), protocol, 'send' if sending else 'receive',
                       str((a if sending else b) / 'peer.bin')]
            peer = ([rz, '-b', '-y', *[m for m in mode if m != '-k']] +
                    (['peer.bin'] if protocol.startswith('x') else [])) if sending else [sz, '-b', '-e', *mode, 'peer.bin']
            if protocol in ('x', 'x1') and sending: peer.insert(1, '-c')
            trace, diagnostics = self.bridge(adapter, peer, a if sending else b, b if sending else a,
                                             capture_right_output=protocol == 'yg' and not sending)
            self.assertEqual((b / 'peer.bin').read_bytes(), content)
            # A real CRC-32 header in both directions is mandatory.
            if protocol.startswith('z'): self.assertIn(b'*\x18C', trace[0 if sending else 1])
            if protocol == 'yg':
                self.assertEqual(bytes(trace[0]), b'GG\x06G')
                # Only the empty filename signals end of batch; lrzsz may
                # retain metadata/padding in the rest of the header's data.
                null = trace[1][-133:]
                self.assertEqual(null[:4], b'\x01\x00\xff\x00')
                self.assertEqual(null[-2:], struct.pack('>H', binascii.crc_hqx(null[3:-2], 0)))
            print(f'lrzsz {protocol} {"send" if sending else "receive"} {size}: PASS bytes={len(content)}')

    def test_lrzsz_yg_receive(self):
        """Round 2 gate: 20 consecutive passes of all three G receive sizes."""
        sz = executable('CIUKI_SZ', ('sz', 'lsz'))
        if not sz:
            if os.environ.get('CIUKI_REQUIRE_LRZSZ') == '1':
                self.fail('required lrzsz unavailable: set CIUKI_SZ')
            self.skipTest('independent lrzsz unavailable: set CIUKI_SZ')
        for attempt in range(1, 21):
            for size in (0, 4096, 65573):
                self.lrzsz_transfer('yg', ['--ymodem'], False, size, sz, None)
            print(f'lrzsz yg receive repetition {attempt}/20: PASS (all three sizes)', flush=True)

    def test_lrzsz_crash_resume(self):
        sz, rz = executable('CIUKI_SZ', ('sz', 'lsz')), executable('CIUKI_RZ', ('rz', 'lrz'))
        if not sz or not rz:
            if os.environ.get('CIUKI_REQUIRE_LRZSZ') == '1':
                self.fail('required lrzsz unavailable: crash/resume unqualified')
            self.skipTest('independent lrzsz unavailable: crash/resume unqualified')
        for sending in (True, False):
            with self.subTest(sending=sending), tempfile.TemporaryDirectory(dir=self.folder) as work:
                a, b = Path(work) / 'a', Path(work) / 'b';a.mkdir();b.mkdir()
                content = payload(65573);(a / 'peer.bin').write_bytes(content)
                adapter = [str(self.adapter), 'zcr', 'send' if sending else 'receive',
                           str((a if sending else b) / 'peer.bin')]
                peer = [rz, '-b', '-r'] if sending else [sz, '-b', '-e', '-r', 'peer.bin']
                target = b / 'peer.bin'
                self.bridge(adapter, peer, a if sending else b, b if sending else a, interrupt=target)
                partial = target.read_bytes()
                self.assertEqual(partial, content[:len(partial)])
                trace, logs = self.bridge(adapter, peer, a if sending else b, b if sending else a)
                self.assertEqual(target.read_bytes(), content)
                # lrzsz rounds a restart down to a block boundary on some
                # releases; require a nonzero ZRPOS on wire, not a full restart.
                restart_positions = []
                back = bytes(trace[1 if sending else 0])
                marker = b'**\x18B09'
                for fragment in back.split(marker)[1:]:
                    body = bytes.fromhex(fragment[:8].decode())
                    restart_positions.append(struct.unpack('<I', body)[0])
                self.assertTrue(any(0 < p <= len(partial) for p in restart_positions), (restart_positions, logs))
                print(f'lrzsz crash/resume {"send" if sending else "receive"}: PASS partial={len(partial)} ZRPOS={restart_positions} bytes={len(content)}')

    def test_ckermit(self):
        kermit = executable('CIUKI_KERMIT', ('kermit', 'ckermit'))
        if not kermit:
            self.skipTest('optional C-Kermit not installed')
        for sending in (True, False):
            with self.subTest(sending=sending), tempfile.TemporaryDirectory(dir=self.folder) as work:
                a, b = Path(work) / 'a', Path(work) / 'b';a.mkdir();b.mkdir()
                content = payload(11011);(a / 'peer.bin').write_bytes(content)
                adapter = [str(self.adapter), 'k', 'send' if sending else 'receive',
                           str((a if sending else b) / 'peer.bin')]
                # Remote mode uses stdin/stdout for packets. -i is binary;
                # omit -l so C-Kermit doesn't select a separate serial device.
                peer = [kermit, '-Y', '-i', '-r'] if sending else [kermit, '-Y', '-i', '-s', 'peer.bin']
                self.bridge(adapter, peer, a if sending else b, b if sending else a)
                self.assertEqual((b / 'peer.bin').read_bytes(), content)
                print(f'C-Kermit {"send" if sending else "receive"}: PASS bytes={len(content)}')


if __name__ == '__main__':
    unittest.main()

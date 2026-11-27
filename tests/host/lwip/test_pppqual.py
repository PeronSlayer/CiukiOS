"""fx-pppqual: CiukiOS Dial-Up Networking (client), Dial-Up Server, Direct
Cable Connection and the Microsoft VPN Adapter (PPTP) against INDEPENDENT
peers: the host distribution's pppd 2.5.4 and chat (ppp-project), and
pptpd 1.5.0 (poptop) built from its release tarball.

The CiukiOS side is the production provider (src/kernel/net/lwip/dialup.c,
pptp.c) on the pinned lwIP 2.2.1 stack (tests/host/lwip/pppqual_test.c).
Its COM port is a pty master; pppd opens the slave. pppd's kernel half
(/dev/ppp, the N_PPP line discipline, MPPE, VJ (slhc), the pppN interface) is provided
in user space by tests/host/lwip/pppqual_kernel.c (LD_PRELOAD), because
/dev/ppp is root-only on the host; every PPP protocol decision stays in
pppd's own code. Everything runs in an unprivileged user + mount + network
namespace: a private /etc/ppp, /run (and so /dev/log: a local syslog sink),
TUN interfaces; the host's network services are never touched.

Witnesses are recorded PASS, FAIL or GAP (a recorded qualification limit,
never counted as a pass) in build/host/pppqual/results.json; see
docs/validation/fx-pppqual.md. The test skips when pppd, chat, unshare,
ip, ping or the namespace are unavailable; the PPTP witnesses need
build/downloads/pppqual/pptpd-1.5.0.tar.gz (SHA-256 below).
Run with nice -n 19; no QEMU, no image."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import hashlib
import json
import os
import pty
import re
import select
import shutil
import signal
import socket
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pppqual'
PPTPD_TAR = ROOT / 'build/downloads/pppqual/pptpd-1.5.0.tar.gz'
PPTPD_SHA256 = '6a724284b1ce00ea23f7d7608d081843a10c8a8d87d951cb2ea86e70aa1b4e77'
ROW = 'NW-11'
ENCRYPTED_PASSWORD, ENCRYPT_DATA, DEFAULT_ROUTE, DIRECT, VPN = 1, 2, 4, 8, 16
CABLE_GUEST, CABLE_HOST, ANSWER, COMPRESS = 32, 64, 128, 512
OFFLINE, DIALING, NEGOTIATING, CONNECTED, FAILED = range(5)
EACCES = -13
USER, PASSWORD = 'ciuki', 'Woof98!'
ISP = ('10.66.0.1', '10.66.0.2', '10.66.0.53', '10.66.0.54')
CABLE = ('169.254.55.1', '169.254.55.2')
LAN = ('10.88.0.1', '10.88.0.2')            # pptpd side, CiukiOS side
TUNNEL = ('192.168.77.1', '192.168.77.10', '192.168.77.53')
BEYOND = '10.99.0.1'                       # a host behind the ISP (namespace loopback)
ECHO_PORT = 7777
# fx-pppqual round 2: the computer names the server roles challenge with
# (abi.h CIUKI_DUN_ANSWER: the user field of a server role).
SERVER_NAME, HOST_NAME, DEFAULT_NAME = 'CIUKI-DUN', 'CIUKIHOST', 'CIUKIOS'


def build_pptpd():
    """pptpd/pptpctrl from the poptop 1.5.0 release, private prefix."""
    if not PPTPD_TAR.exists():
        return None
    if hashlib.sha256(PPTPD_TAR.read_bytes()).hexdigest() != PPTPD_SHA256:
        raise RuntimeError('pptpd-1.5.0.tar.gz does not match the recorded SHA-256')
    prefix = OUT / 'pptpd'
    if (prefix / 'sbin/pptpd').exists() and (prefix / 'sbin/pptpctrl').exists():
        return prefix
    src = OUT / 'pptpd-src'
    shutil.rmtree(src, ignore_errors=True)
    src.mkdir(parents=True)
    with tarfile.open(PPTPD_TAR) as t:
        t.extractall(src, filter='data')
    tree = src / 'pptpd-1.5.0'
    for command in (['./configure', '--prefix=' + str(prefix), '--sbindir=' + str(prefix / 'sbin')],
                    ['make', 'pptpd', 'pptpctrl']):
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, cwd=tree, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    (prefix / 'sbin').mkdir(parents=True, exist_ok=True)
    for name in ('pptpd', 'pptpctrl'):
        shutil.copy2(tree / name, prefix / 'sbin' / name)
    shutil.rmtree(src, ignore_errors=True)
    return prefix


PPP_COMMIT = '28a7472'     # ppp-project tag v2.5.4 ("Update for 2.5.4 release")
FIX_PATCH = ROOT / 'build/downloads/pppqual/ppp-9117cd9561.patch'
FIX_SHA256 = 'e06eb4e7e03cfa00e8abc0212e47324da03e5fc7b78bc67621451016db8cc831'


def build_fixed_pppd():
    """pppd 2.5.4 plus upstream commit 9117cd9561 (2026-10-24, "pppd: Fix the
    MPPE receive key with MS-CHAPv1 (#650)"): the host's 2.5.4 zeroes its
    MS-CHAPv1 MPPE receive key. Used only for the MS-CHAPv1 + MPPE witness."""
    checkout = ROOT / 'build/downloads/pppqual/ppp-2.5.4'
    binary = OUT / 'pppd-src/pppd/pppd'
    if binary.exists():
        return binary
    if not (checkout / '.git').exists() or not FIX_PATCH.exists():
        return None
    if hashlib.sha256(FIX_PATCH.read_bytes()).hexdigest() != FIX_SHA256:
        raise RuntimeError('ppp-9117cd9561.patch does not match the recorded SHA-256')
    head = subprocess.run(['git', '-C', str(checkout), 'rev-parse', '--short=7', 'HEAD'], capture_output=True,
                          text=True).stdout.strip()
    if head != PPP_COMMIT:
        raise RuntimeError('ppp checkout is not tag v2.5.4: ' + head)
    src = OUT / 'pppd-src'
    shutil.rmtree(src, ignore_errors=True)
    src.mkdir(parents=True)
    archive = subprocess.run(['git', '-C', str(checkout), 'archive', '--format=tar', 'HEAD'], capture_output=True,
                             check=True).stdout
    subprocess.run(['tar', 'x', '-C', str(src)], input=archive, check=True)
    for command in (['patch', '-p1', '--batch', '-i', str(FIX_PATCH)], ['autoreconf', '-fi'],
                    ['./configure', '--sysconfdir=/etc', '--with-pam=no', '--disable-plugins', '--disable-eaptls',
                     '--disable-peap', '--without-pcap'], ['make', '-C', 'pppd', 'pppd']):
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, cwd=src, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return binary


class IdleModem:
    """A modem on hook between calls: answers the Dial-Up Server's
    re-initialisation (AT... -> OK) on the pty slave, never rings."""

    def __init__(self, fd):
        self.fd, self.thread, self.answered, self.running = fd, None, [], False

    def start(self):
        import fcntl
        import termios
        import tty
        # A pppd killed at the hang-up leaves TIOCEXCL set on the line.
        fcntl.ioctl(self.fd, termios.TIOCNXCL)
        tty.setraw(self.fd)
        self.running = True
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        buffer = b''
        import tty
        while self.running:
            tty.setraw(self.fd)     # pppd restores the cooked mode when it exits
            if not select.select([self.fd], [], [], 0.05)[0]:
                continue
            try:
                buffer += os.read(self.fd, 256)
            except OSError:
                return
            while b'\r' in buffer or b'\n' in buffer:
                command, buffer = re.split(b'[\r\n]', buffer, maxsplit=1)
                command = command[command.rfind(b'AT'):] if b'AT' in command else b''
                if command:
                    self.answered.append(command.decode(errors='replace'))
                    os.write(self.fd, b'\r\nOK\r\n')

    def stop(self):
        self.running = False
        if self.thread:
            self.thread.join(2)
            self.thread = None


class Endpoint:
    """The CiukiOS process (pppqual_test.c) driven by line commands."""

    def __init__(self, inside, tag, line=None, lan=False):
        argv = [str(OUT / 'endpoint')]
        fds = []
        if line is not None:
            argv += ['--line', str(line)]
            fds.append(line)
        if lan:
            argv += ['--lan', 'ciuki0', LAN[1], LAN[0]]
        self.log = open(inside.work / (tag + '.endpoint.err'), 'w')
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='print_stacktrace=1')
        self.p = subprocess.Popen(argv, pass_fds=fds, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=self.log, env=env)
        self.buffer, self.lines, self.inbound = b'', [], []
        if not self.readline(20).startswith('STARTED'):
            raise RuntimeError('endpoint did not start')

    def readline(self, timeout):
        end = time.time() + timeout
        while b'\n' not in self.buffer:
            left = end - time.time()
            if left <= 0 or not select.select([self.p.stdout], [], [], left)[0]:
                return ''
            chunk = os.read(self.p.stdout.fileno(), 4096)
            if not chunk:
                return ''
            self.buffer += chunk
        line, self.buffer = self.buffer.split(b'\n', 1)
        line = line.decode(errors='replace')
        self.lines.append(line)
        if line.startswith('INBOUND-TCP '):
            self.inbound.append(int(line.split()[1]))
        return line

    def cmd(self, text, timeout=60):
        self.p.stdin.write((text + '\n').encode())
        self.p.stdin.flush()
        got, end = [], time.time() + timeout
        while time.time() < end:
            line = self.readline(end - time.time())
            if not line:
                break
            if line.startswith('INBOUND-TCP '):
                continue
            got.append(line)
            if line.startswith(('DONE', 'ERR')):
                return line.startswith('DONE'), got
        return False, got + ['TIMEOUT ' + text]

    def wait(self, state, ms):
        ok, lines = self.cmd('wait %d %d' % (state, ms), ms / 1000 + 20)
        return ok, parse_state(lines), lines

    def status(self):
        return parse_state(self.cmd('status')[1])

    def close(self):
        try:
            if self.p.poll() is None:
                self.cmd('quit', 10)
            self.p.wait(10)
        except Exception:
            self.p.kill()
            self.p.wait()
        self.log.close()
        return self.p.returncode


def parse_state(lines):
    for line in reversed(lines):
        if line.startswith('STATE '):
            fields = dict(f.split('=', 1) for f in line.split()[1:])
            return {'state': int(fields['state']), 'error': int(fields['error']), 'address': fields['address'],
                    'peer': fields['peer'], 'dns': fields['dns'].split(','), 'rx': int(fields['rx']),
                    'tx': int(fields['tx']), 'dtr_drops': int(fields['dtr_drops'])}
    return {'state': -1, 'error': 0, 'address': '', 'peer': '', 'dns': [], 'rx': 0, 'tx': 0, 'dtr_drops': 0}


class Inside:
    """Runs as root of the private user namespace (see PppQualification)."""

    def __init__(self, work):
        self.work = Path(work)
        self.fixed_pppd = None
        self.results, self.procs = [], []
        self.etc = self.work / 'etc-ppp'
        self.syslog = self.work / 'syslog.txt'

    def record(self, witness, ok, detail='', gap=False):
        # The summary (head) and the protocol trace (tail) both stay.
        detail = detail.strip()
        if len(detail) > 3000:
            detail = detail[:1200] + '\n[...]\n' + detail[-1800:]
        self.results.append({'row': ROW, 'witness': witness, 'ok': bool(ok) and not gap, 'gap': gap and bool(ok),
                             'detail': detail})
        tag = 'GAP ' if gap and ok else 'PASS ' if ok else 'FAIL '
        print(tag + witness + ('' if ok and not gap else '\n    ' + detail.replace('\n', '\n    ')), flush=True)
        return ok

    # ---- environment ----------------------------------------------------------
    def setup(self):
        subprocess.run(['mount', '-t', 'tmpfs', '-o', 'size=16m', 'tmpfs', '/run'], check=True)
        # pppd reads ~/.ppprc of uid 0 (the host's /root, unreadable here) and
        # would print a warning on its tty, which pptpd sees as a bad frame.
        subprocess.run(['mount', '-t', 'tmpfs', '-o', 'size=1m', 'tmpfs', '/root'], check=True)
        os.makedirs('/run/systemd/journal', exist_ok=True)
        # /dev/log -> /run/systemd/journal/dev-log: pptpd and pppd log here.
        sink = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        sink.bind('/run/systemd/journal/dev-log')
        threading.Thread(target=self.syslog_sink, args=(sink,), daemon=True).start()
        self.etc.mkdir(parents=True, exist_ok=True)
        (self.etc / 'options').write_text('')
        self.secrets([])
        subprocess.run(['mount', '--bind', str(self.etc), '/etc/ppp'], check=True)
        subprocess.run(['ip', 'link', 'set', 'lo', 'up'], check=True)
        subprocess.run(['ip', 'addr', 'add', BEYOND + '/32', 'dev', 'lo'], check=True)
        threading.Thread(target=self.echo_server, daemon=True).start()

    def syslog_sink(self, sink):
        with open(self.syslog, 'ab', buffering=0) as f:
            while True:
                f.write(sink.recv(65536).rstrip(b'\n') + b'\n')

    def echo_server(self):
        """The independent peer's TCP echo service (Linux TCP/IP)."""
        listener = socket.socket()
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind(('0.0.0.0', ECHO_PORT))
        listener.listen(8)
        while True:
            c, _ = listener.accept()
            threading.Thread(target=self.echo_one, args=(c,), daemon=True).start()

    @staticmethod
    def echo_one(c):
        with c:
            while True:
                d = c.recv(65536)
                if not d:
                    return
                c.sendall(d)

    def secrets(self, entries):
        """pap-secrets/chap-secrets: (client, server, secret, addresses)."""
        text = ''.join('"%s" %s "%s" %s\n' % e for e in entries)
        for name in ('pap-secrets', 'chap-secrets'):
            path = self.etc / name
            path.write_text(text)
            os.chmod(path, 0o600)

    def pppd(self, tag, device, options, connect=None, binary='pppd', vj=False):
        log = self.work / (tag + '.pppd.log')
        shim = self.work / (tag + '.shim.log')
        for p in (log, shim):
            if p.exists():
                p.unlink()
        # novj unless the witness qualifies VJ (round 2: the shim has slhc).
        argv = [binary, 'nodetach', 'debug', 'logfile', str(log), device, '57600', 'local', 'nocrtscts',
                *([] if vj else ['novj']), 'nopersist', 'lcp-echo-interval', '0', *options]
        if connect:
            argv += ['connect', connect]
        env = dict(os.environ, HOME=str(self.work), LD_PRELOAD=str(OUT / 'pppqual_kernel.so'),
                   PPPQUAL_SHIM_LOG=str(shim))
        out = open(self.work / (tag + '.pppd.out'), 'w')
        p = subprocess.Popen(argv, env=env, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                             start_new_session=True)
        p.tag, p.log, p.shim, p.out = tag, log, shim, out
        self.procs.append(p)
        return p

    def chat_ready(self, p, timeout=15):
        """chat logs its first expect once it owns the configured tty: a modem
        that is powered on before the CiukiOS side writes to the line."""
        end = time.time() + timeout
        while time.time() < end and p.poll() is None:
            if 'expect (' in self.text(p.log) or 'send (' in self.text(p.log):
                time.sleep(0.2)
                return True
            time.sleep(0.05)
        return False

    @staticmethod
    def stop(p, sig=signal.SIGTERM, timeout=15):
        if p.poll() is None:
            p.send_signal(sig)
        try:
            p.wait(timeout)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
        p.out.close()
        return p.returncode

    @staticmethod
    def text(path):
        try:
            return Path(path).read_text(errors='replace')
        except FileNotFoundError:
            return ''

    def counts(self, p):
        return self.counts_text(self.text(p.shim))

    def evidence(self, p, ep=None, extra=''):
        lines = '\n'.join((ep.lines[-12:] if ep else []))
        log = '\n'.join(l for l in self.text(p.log).splitlines() if not l.startswith('COUNTS'))[-1800:]
        return '%s\n-- endpoint --\n%s\n-- pppd %s (exit %s) --\n%s\n-- shim --\n%s' % (
            extra, lines, p.tag, p.returncode, log, '\n'.join(self.text(p.shim).splitlines()[-4:]))

    # ---- data checks --------------------------------------------------------------
    def inbound_tcp(self, address, size=30000):
        """Linux TCP -> CiukiOS echo service (port 7) through the link."""
        data = os.urandom(size)
        try:
            with socket.create_connection((address, 7), timeout=20) as c:
                c.settimeout(20)
                sender = threading.Thread(target=lambda: (c.sendall(data), c.shutdown(socket.SHUT_WR)))
                sender.start()
                got = b''
                while len(got) < size:
                    d = c.recv(65536)
                    if not d:
                        break
                    got += d
                sender.join(20)
            return got == data, 'inbound %d/%d bytes' % (len(got), size)
        except OSError as e:
            return False, 'inbound TCP: %s' % e

    def ping(self, address):
        r = subprocess.run(['ping', '-n', '-c', '3', '-i', '0.3', '-W', '3', address], capture_output=True, text=True)
        return r.returncode == 0, r.stdout.strip().splitlines()[-2:] if r.stdout else r.stderr

    @staticmethod
    def snmp():
        """Linux IP/TCP counters of this private network namespace."""
        lines = Path('/proc/net/snmp').read_text().splitlines()
        out = {}
        for head, values in zip(lines[::2], lines[1::2]):
            proto = head.split(':')[0]
            out.update({proto + '.' + k: int(v) for k, v in zip(head.split()[1:], values.split()[1:])})
        return out

    def vj_check(self, shim_text, log, ep):
        """RFC 1144 both ways: IPCP IP-Compression-Protocol (RFC 1332 3.2)
        acked in both directions, compressed and uncompressed TCP frames sent
        and received by the peer's slhc stand-in without a rejected frame,
        and no IP/TCP checksum error on either side (a header rebuilt wrongly
        fails the TCP checksum, which VJ carries unchanged)."""
        acked = (re.search(r'rcvd \[IPCP ConfAck id=0x\w+ <compress VJ [0-9a-f]{2} [0-9a-f]{2}>', log) is not None and
                 re.search(r'sent \[IPCP ConfAck id=0x\w+ <compress VJ [0-9a-f]{2} [0-9a-f]{2}>', log) is not None)
        c = self.counts_text(shim_text)
        n = lambda k: int(c.get(k, 0))
        frames = n('rx_vjc') > 0 and n('rx_vju') > 0 and n('tx_vjc') > 0 and n('tx_vju') > 0 and n('vj_err') == 0
        linux = self.snmp()
        ok_stats, stats = ep.cmd('stats')
        line = next((l for l in stats if l.startswith('STATS ')), 'STATS')
        ciuki = dict(f.split('=') for f in line.split()[1:])
        clean = (linux.get('Tcp.InCsumErrors', 0) == 0 and linux.get('Ip.InHdrErrors', 0) == 0 and ok_stats and
                 ciuki.get('tcp_chkerr') == '0' and ciuki.get('ip_chkerr') == '0')
        return acked and frames and clean, ('IPCP VJ acked both ways: %s; shim rx_vjc=%d rx_vju=%d tx_vjc=%d tx_vju=%d '
                                            'vj_err=%d vj_tossed=%d; Linux InCsumErrors=%s InHdrErrors=%s; CiukiOS %s' % (
                                                acked, n('rx_vjc'), n('rx_vju'), n('tx_vjc'), n('tx_vju'), n('vj_err'),
                                                n('vj_tossed'), linux.get('Tcp.InCsumErrors'),
                                                linux.get('Ip.InHdrErrors'), line))

    def data(self, ep, peer_side, ciuki_side, size_out=20000, size_in=30000):
        """Both directions through the link: CiukiOS TCP to the peer's echo
        service, Linux ICMP echo and TCP to CiukiOS."""
        ok_out, out = ep.cmd('tcp %s %d %d' % (peer_side, ECHO_PORT, size_out), 60)
        ok_ping, ping = self.ping(ciuki_side)
        ok_in, inbound = self.inbound_tcp(ciuki_side, size_in)
        for _ in range(50):
            if ep.inbound:
                break
            ep.readline(0.1)
        detail = 'out: %s; ping: %s; %s; CiukiOS echoed %s' % (out[-1:], ping, inbound, ep.inbound)
        return ok_out and ok_ping and ok_in and size_in in ep.inbound, detail

    # ---- serial line --------------------------------------------------------------
    def line(self):
        master, slave = pty.openpty()
        os.set_inheritable(master, True)
        return master, slave, os.ttyname(slave)

    # ---- scenarios: Dial-Up Networking client --------------------------------------
    ISP_CHAT = "chat -s -v -t 15 ATE0V1 OK ATDT 'CONNECT 33600'"

    def isp(self, tag, auth, extra=(), binary='pppd', vj=False):
        """An ISP: chat plays the answering modem, pppd is the access server."""
        master, slave, device = self.line()
        ep = Endpoint(self, tag, line=master)
        p = self.pppd(tag, device, ['%s:%s' % ISP[:2], 'ms-dns', ISP[2], 'ms-dns', ISP[3], 'name', 'isp',
                                    'nodefaultroute', *auth, *extra], connect=self.ISP_CHAT, binary=binary, vj=vj)
        self.chat_ready(p)
        return master, slave, ep, p

    def finish(self, ep, p, master, slave):
        ep.close()
        if p.poll() is None:
            self.stop(p)
        else:
            p.out.close()
        for fd in (master, slave):
            try:
                os.close(fd)
            except OSError:
                pass

    def client_ok(self, tag, witness, flags, auth, user=USER, password=PASSWORD, data=True, mppe=None, extra=(),
                  checks=None, binary='pppd', vj=False):
        master, slave, ep, p = self.isp(tag, auth, extra, binary, vj)
        ok, detail = True, ''
        try:
            ep.cmd('connect %d 1 %s %s 5551234' % (flags, user, password))
            up, st, _ = ep.wait(CONNECTED, 45000)
            log = self.text(p.log)
            ok = up and st['address'] == ISP[1] and st['peer'] == ISP[0] and st['dns'] == [ISP[2], ISP[3]]
            detail = 'state %s' % st
            if ok and data:
                good, d = self.data(ep, ISP[0], ISP[1])
                ok, detail = ok and good, detail + '; ' + d
            if ok and mppe:
                c = self.counts(p)
                shim = self.text(p.shim)
                good = (('MPPE compressor start: %s' % mppe) in shim and ('MPPE decompressor start: %s' % mppe) in shim
                        and int(c.get('rx_mppe', 0)) > 0 and int(c.get('tx_mppe', 0)) > 0 and
                        int(c.get('tx_ip', 0)) == 0 and 'MPPE decrypt error' not in shim)
                ok, detail = ok and good, detail + '; shim counts %s' % c
            if ok and checks:
                good, d = checks(ep, p, self.text(p.log))
                ok, detail = ok and good, detail + '; ' + d
            if ok and vj:
                good, d = self.vj_check(self.text(p.shim), self.text(p.log), ep)
                ok, detail = ok and good, detail + '; ' + d
            disconnect_ok = ep.cmd('disconnect')[0]
            down, st, _ = ep.wait(OFFLINE, 20000)
            code = p.wait(20)
            log = self.text(p.log)
            terminated = 'LCP terminated by peer' in log
            ok = ok and disconnect_ok and down and st['error'] == 0 and terminated
            detail += '; disconnect: state %s, pppd exit %s, LCP terminated by peer: %s' % (st, code, terminated)
        except Exception as e:      # recorded, the next witness still runs
            ok, detail = False, detail + '; exception %r' % e
        self.finish(ep, p, master, slave)
        return self.record(witness, ok, self.evidence(p, ep, detail))

    def client_fails(self, tag, witness, flags, auth, error, user=USER, password=PASSWORD, extra=(), log_check=None):
        master, slave, ep, p = self.isp(tag, auth, extra)
        ok, detail = False, ''
        try:
            ep.cmd('connect %d 1 %s %s 5551234' % (flags, user, password))
            _, st, _ = ep.wait(FAILED, 60000)
            code = p.wait(30)
            log = self.text(p.log)
            ok = st['state'] == FAILED and (error is None or st['error'] == error) and st['address'] == '0.0.0.0'
            if log_check:
                ok = ok and re.search(log_check, log) is not None
            detail = 'state %s, pppd exit %s' % (st, code)
        except Exception as e:
            detail += 'exception %r' % e
        self.finish(ep, p, master, slave)
        return self.record(witness, ok, self.evidence(p, ep, detail))

    @staticmethod
    def auth_check(method):
        """pppd acked <auth chap METHOD> in LCP and reports the peer authenticated."""
        def check(ep, p, log):
            acked = re.search(r'rcvd \[LCP ConfAck id=0x\w+ [^\]]*<auth chap %s>' % re.escape(method), log) is not None
            success = re.findall(r'sent \[CHAP Success[^\]]*\]', log)
            ok = acked and 'Peer %s authenticated with CHAP' % USER in log and bool(success)
            if method == 'MS-v2':
                ok = ok and 'S=' in success[-1]       # RFC 2759 authenticator response, verified by CiukiOS
            return ok, 'LCP auth chap %s acked, %s' % (method, success[-1:])
        return check

    def dun_client(self):
        self.secrets([(USER, '*', PASSWORD, '*')])
        cases = os.environ.get('PPPQUAL_CASES')     # diagnostic: tags to run
        if cases:
            keep = set(cases.split(','))
            real_ok, real_fails = self.client_ok, self.client_fails
            self.client_ok = lambda tag, *a, **k: real_ok(tag, *a, **k) if tag in keep else None
            self.client_fails = lambda tag, *a, **k: real_fails(tag, *a, **k) if tag in keep else None
            if 'dun-hangup' not in keep:
                self.isp_hangup = lambda: None
        lcp = lambda ep, p, log: (
            all(s in log for s in ('rcvd [LCP ConfAck', '<asyncmap 0x0>', '<pcomp>', '<accomp>',
                                    'Protocol-Reject for \'IPv6 Control Protocol\'')) and
            re.search(r'sent \[IPCP ConfNak id=0x\w+ <addr 10\.66\.0\.2> <ms-dns1 10\.66\.0\.53> <ms-dns2 10\.66\.0\.54>\]',
                      log) is not None and
            re.search(r'rcvd \[CCP ConfRej id=0x\w+ <deflate 15> <deflate\(old#\) 15> <bsd v1 15>\]', log) is not None,
            'LCP ACCM/PFC/ACFC acked, IPV6CP Protocol-Reject, IPCP Nak with address and DNS, Deflate/BSD rejected')
        self.client_ok('dun-pap', 'DUN client, PAP: Hayes dial answered (ATE0V1, ATDT, CONNECT), LCP/PAP/IPCP with '
                       'address and DNS (RFC 1661/1334/1332/1877), TCP both ways and ICMP, Disconnect = LCP '
                       'Terminate', 0, ['auth', 'require-pap'], checks=lcp)
        self.client_ok('dun-gateway', 'DUN client, Use default gateway on remote network (Resource Kit ch. 19, '
                       'wrkc19_9): a host beyond the server is reached through the PPP link', DEFAULT_ROUTE,
                       ['auth', 'require-pap'], data=False,
                       checks=lambda ep, p, log: (lambda r: (r[0], 'TCP to %s: %s' % (BEYOND, r[1][-1:])))(
                           ep.cmd('tcp %s %d 4000' % (BEYOND, ECHO_PORT), 60)))
        self.client_ok('dun-no-gateway', 'DUN client without the default-gateway option: only the link peer is '
                       'routed (no route to a host beyond it)', 0, ['auth', 'require-pap'], data=False,
                       checks=lambda ep, p, log: (lambda r: (not r[0], 'TCP to %s: %s' % (BEYOND, r[1][-1:])))(
                           ep.cmd('tcp %s %d 100' % (BEYOND, ECHO_PORT), 60)))
        self.client_ok('dun-chap', 'DUN client, Require encrypted password: CHAP-MD5 (RFC 1994), data both ways',
                       ENCRYPTED_PASSWORD, ['auth', 'require-chap'],
                       checks=self.auth_check('MD5'))
        self.client_ok('dun-mschap', 'DUN client, Require encrypted password: MS-CHAP v1 (RFC 2433), data both ways',
                       ENCRYPTED_PASSWORD, ['auth', 'require-mschap'],
                       checks=self.auth_check('MS'))
        self.client_ok('dun-mschap2', 'DUN client, Require encrypted password: MS-CHAPv2 (RFC 2759), data both ways',
                       ENCRYPTED_PASSWORD, ['auth', 'require-mschap-v2'],
                       checks=self.auth_check('MS-v2'))
        mppe_log = lambda bits: (lambda ep, p, log: ('MPPE %s-bit stateless compression enabled' % bits in log,
                                                     'pppd: MPPE %s-bit stateless' % bits))
        self.client_ok('dun-mppe128', 'DUN client, Require data encryption: MS-CHAPv2 + MPPE 128-bit stateless '
                       '(RFC 3078/3079), encrypted data both ways', ENCRYPT_DATA,
                       ['auth', 'require-mschap-v2', 'require-mppe-128'], mppe='128-bit stateless', checks=mppe_log(128))
        self.client_ok('dun-mppe40', 'DUN client, Require data encryption: MS-CHAPv2 + MPPE 40-bit stateless',
                       ENCRYPT_DATA, ['auth', 'require-mschap-v2', 'require-mppe-40'], mppe='40-bit stateless',
                       checks=mppe_log(40))
        if self.fixed_pppd:
            self.client_ok('dun-mschap1-mppe', 'DUN client, Require data encryption with MS-CHAP v1 keys (RFC 3079 '
                           'section 2): MPPE 128-bit; peer pppd 2.5.4 + upstream fix 9117cd9561', ENCRYPT_DATA,
                           ['auth', 'require-mschap', 'require-mppe-128'], mppe='128-bit stateless',
                           checks=mppe_log(128), binary=str(self.fixed_pppd))
        else:
            self.record('DUN client, MS-CHAP v1 + MPPE', True, 'patched pppd unavailable', gap=True)
        self.record('Host pppd 2.5.4 defect: with MS-CHAP v1 its MPPE receive key is zero (mppe_set_keys clears the '
                    'shared buffer), so no MS-CHAPv1 + MPPE peer can be decrypted by it; fixed upstream in 9117cd9561 '
                    '(#650, 2026-10-24), not in a release', True, 'peer defect, observed with the host pppd: shim log '
                    '"MPPE receive master key 000...0"; the witness above uses the fixed build', gap=True)
        self.client_ok('dun-mppe-stateful', 'DUN client, Require data encryption, server that also allows MPPE '
                       'stateful mode (pppd mppe-stateful): CiukiOS requests stateless (H bit), both settle stateless, '
                       'data both ways', ENCRYPT_DATA, ['auth', 'require-mschap-v2', 'require-mppe-128', 'mppe-stateful'],
                       mppe='128-bit stateless', checks=mppe_log(128))
        self.client_ok('dun-compress', 'DUN client, Enable software compression (MPPC offered) to a server '
                       'without MPPC: CCP settles without compression, data both ways', COMPRESS,
                       ['auth', 'require-pap'],
                       checks=lambda ep, p, log: (True, 'CCP: %s' % re.findall(r'(?:rcvd|sent) \[CCP [^\]]*\]', log)[:8]))
        self.client_ok('dun-compress-mppe', 'DUN client, software compression + Require data encryption to an MPPE '
                       'server without MPPC: MPPE only', COMPRESS | ENCRYPT_DATA,
                       ['auth', 'require-mschap-v2', 'require-mppe-128'], mppe='128-bit stateless', checks=mppe_log(128))
        self.client_ok('dun-echo', 'DUN client answers LCP Echo-Requests (RFC 1661 5.8): pppd lcp-echo-interval 1 '
                       'keeps the link for 6 s', 0, ['auth', 'require-pap'],
                       extra=['lcp-echo-interval', '1', 'lcp-echo-failure', '2'],
                       checks=lambda ep, p, log: (time.sleep(6) or (p.poll() is None and
                                                  self.text(p.log).count('rcvd [LCP EchoRep') >= 4),
                                                  '%d Echo-Replies' % self.text(p.log).count('rcvd [LCP EchoRep')))
        # fx-pppqual round 2: Van Jacobson TCP/IP header compression.
        self.client_ok('dun-vj', 'DUN client, VJ TCP/IP header compression (RFC 1144; IPCP option 0x002d, RFC 1332 '
                       '3.2) with pppd: compressed and uncompressed TCP both ways, data both ways, no checksum error',
                       0, ['auth', 'require-pap'], vj=True)
        self.client_ok('dun-vj-mppe', 'DUN client, VJ inside MPPE 128-bit (Require data encryption; RFC 1144 under '
                       'RFC 3078): VJ frames encrypted both ways, data both ways', ENCRYPT_DATA,
                       ['auth', 'require-mschap-v2', 'require-mppe-128'], mppe='128-bit stateless', checks=mppe_log(128),
                       vj=True)
        self.client_fails('dun-encpw-vs-pap', 'DUN client, Require encrypted password refuses a PAP-only server '
                          '(Resource Kit ch. 19: only CHAP/MS-CHAP)', ENCRYPTED_PASSWORD, ['auth', 'require-pap'], None,
                          log_check=r'rcvd \[LCP ConfNak id=0x\w+ <auth chap|rcvd \[LCP ConfRej id=0x\w+ <auth pap>')
        self.client_fails('dun-encdata-vs-plain', 'DUN client, Require data encryption refuses a server without '
                          'MPPE (no unencrypted data)', ENCRYPT_DATA, ['auth', 'require-mschap-v2', 'nomppe'], None)
        self.client_fails('dun-pap-badpw', 'DUN client, wrong password with PAP: authentication failure reported',
                          0, ['auth', 'require-pap'], EACCES, password='wrong', log_check=r'PAP peer authentication failed')
        self.client_fails('dun-mschap2-badpw', 'DUN client, wrong password with MS-CHAPv2 (E=691): authentication '
                          'failure reported', ENCRYPTED_PASSWORD, ['auth', 'require-mschap-v2'], EACCES, password='wrong',
                          log_check=r'failed CHAP authentication|CHAP Failure')
        self.isp_hangup()

    def isp_hangup(self):
        """The ISP ends the call (pppd SIGTERM: LCP Terminate-Request)."""
        master, slave, ep, p = self.isp('dun-hangup', ['auth', 'require-pap'])
        ok, detail = False, ''
        try:
            ep.cmd('connect 0 1 %s %s 5551234' % (USER, PASSWORD))
            up, st, _ = ep.wait(CONNECTED, 45000)
            self.stop(p)
            _, st2, _ = ep.wait(OFFLINE, 20000)
            st2 = ep.status()
            ok = up and st2['state'] in (OFFLINE, FAILED) and st2['address'] == '0.0.0.0'
            detail = 'connected %s; after the server hung up %s' % (up, st2)
        except Exception as e:
            detail = 'exception %r' % e
        self.finish(ep, p, master, slave)
        return self.record('DUN client, the server ends the call: link down reported, address and DNS released',
                           ok, self.evidence(p, ep, detail))

    # ---- scenarios: Dial-Up Server ------------------------------------------------
    # First call: chat answers the server's modem initialisation, then rings.
    # Later calls: the modem is already initialised (IdleModem answered the
    # re-initialisation after the previous call), chat only rings.
    FIRST_CALL = "chat -s -v -t 20 ATE0V1 OK ATS0=0 OK '' RING ATA 'CONNECT 33600'"
    NEXT_CALL = "chat -s -v -t 20 '' RING ATA 'CONNECT 33600'"

    def caller(self, tag, device, auth, password='letmein', first=False, vj=False):
        return self.pppd(tag, device, ['noauth', 'noipdefault', 'nodefaultroute', 'user', 'remote', 'password',
                                       password, 'name', 'remote', *auth],
                         connect=self.FIRST_CALL if first else self.NEXT_CALL, vj=vj)

    def challenge_name(self, logs, name):
        """The peer pppd received CHAP/MS-CHAP Challenges whose Name field
        (RFC 1994 4.1) is the CiukiOS computer name, never lwIP's default."""
        names = [n for log in logs for n in re.findall(r'rcvd \[CHAP Challenge id=0x\w+ <[0-9a-f]+>, name = "([^"]*)"\]',
                                                        self.text(log))]
        return bool(names) and all(n == name for n in names), 'Challenge names %s' % names

    def status_follows_phase(self, ep, p, drops, witness):
        """Round 2, decision 2: after the caller's Terminate-Request the
        server shows monitoring (DIALING, no address) at once, before the
        hang-up that ends LCP's Stopping timer (FSM_DEFTIMEOUT)."""
        start, seen = time.time(), None
        p.send_signal(signal.SIGTERM)          # the caller hangs up: LCP Terminate-Request
        while time.time() - start < 10:
            st = ep.status()
            if st['state'] == DIALING and st['address'] == '0.0.0.0':
                seen = (time.time() - start, st)
                break
            time.sleep(0.02)
        self.drop_time = None
        ok, detail, code = self.after_call(ep, p, modem=self.modem, drops=drops)
        hangup = self.drop_time - start if self.drop_time else None
        log = self.text(p.log)
        good = (ok and seen is not None and seen[0] < 2 and seen[1]['dtr_drops'] == drops and
                'rcvd [LCP TermAck' in log and hangup is not None and hangup > seen[0] + 1)
        self.record(witness, good, self.evidence(p, ep, 'monitoring shown %s after the Terminate-Request (%s); hang-up '
                                                     '(DTR drop) %s s after it; %s, caller exit %s' % (
                                                         '%.2f s' % seen[0] if seen else 'never', seen[1] if seen else '',
                                                         '%.1f' % hangup if hangup else None, detail, code)))
        return good

    def server_call(self, ep, p, witness, data=True, extra=''):
        up, st, _ = ep.wait(CONNECTED, 45000)
        ok = up and st['address'] == CABLE[0] and st['peer'] == CABLE[1]
        detail = 'server %s' % st
        if ok and data:
            good, d = self.data(ep, CABLE[1], CABLE[0])
            ok, detail = good, detail + '; ' + d
        return self.record(witness, ok, self.evidence(p, ep, detail + extra))

    def after_call(self, ep, p, modem, drops, timeout=30):
        """The server ends a call by dropping DTR (AT&D2 hang-up): the modem
        drops carrier, so a caller pppd still running loses its line at once
        (SIGKILL: pppd would keep reading the pty while it handles SIGHUP and
        swallow the server's next AT command), and the modem is on hook again: IdleModem answers
        the server's re-initialisation. Then, past the server's 3 s
        initialisation timeout, the server must still be monitoring."""
        end, st = time.time() + timeout, {}
        while time.time() < end:
            st = ep.status()
            if st['dtr_drops'] > drops:
                self.drop_time = time.time()
                break
            time.sleep(0.05)
        else:
            return False, 'no DTR drop: %s' % st, None
        code = p.poll()
        if code is None:
            p.kill()
            code = 'killed at the DTR drop (%s)' % p.wait()
        p.out.close()
        modem.answered.clear()
        modem.start()
        time.sleep(5)
        st = ep.status()
        modem.stop()
        ok = st['state'] == DIALING and st['error'] == 0 and st['address'] == '0.0.0.0' and bool(modem.answered)
        return ok, 'after the call: %s, DTR drops %d -> %d, re-initialisation %s' % (
            st, drops, st['dtr_drops'], modem.answered), code

    def dial_up_server(self):
        self.secrets([])
        master, slave, device = self.line()
        modem = self.modem = IdleModem(slave)
        ep = Endpoint(self, 'dunsrv', line=master)
        p = None
        try:
            p = self.caller('srv-pap', device, ['refuse-chap', 'refuse-mschap', 'refuse-mschap-v2', 'refuse-eap'],
                            first=True)
            self.chat_ready(p)
            # Round 2: the user field of a server role is the computer name.
            bad, bad_lines = ep.cmd('connect %d 1 %s letmein -' % (ANSWER, 'A' * 16))
            st = ep.status()
            self.record('Dial-Up Server: a computer name longer than 15 characters is refused (EINVAL), nothing starts',
                        not bad and 'ERR connect -22' in bad_lines and st['state'] == OFFLINE, '\n'.join(bad_lines))
            ok, lines = ep.cmd('connect %d 1 %s letmein -' % (ANSWER, SERVER_NAME))
            st = ep.status()
            self.record('Dial-Up Server: Allow caller access starts monitoring (DIALING, no address)',
                        ok and st['state'] == DIALING and st['address'] == '0.0.0.0', '\n'.join(lines + ep.lines[-3:]))
            self.server_call(ep, p, 'Dial-Up Server, PAP caller (pppd): modem init ATE0V1/ATS0=0, RING, ATA, '
                             'CONNECT; share-level password, any caller name, 169.254.55.1/.2, TCP both ways and ICMP')
            drops = ep.status()['dtr_drops']
            self.status_follows_phase(ep, p, drops, 'Dial-Up Server, caller hang-up (LCP Terminate-Request): the status '
                                      'shows monitoring at once (round 2), the server hangs up (DTR drop) after LCP '
                                      'Stopping, re-initialises the modem and monitors again')
            p = self.caller('srv-chap', device, ['refuse-pap', 'refuse-mschap', 'refuse-mschap-v2', 'refuse-eap'])
            self.server_call(ep, p, 'Dial-Up Server, second call answered on the same line: CHAP-MD5 caller '
                             '(RFC 1994), data both ways')
            drops = ep.status()['dtr_drops']
            ok = ep.cmd('drop')[0]
            first = ep.status()
            good, detail, code = self.after_call(ep, p, modem, drops)
            detail = 'status right after Disconnect User: %s; %s' % (first, detail)
            self.record('Dial-Up Server, Disconnect User: the caller gets LCP Terminate-Request, the server hangs up '
                        'and keeps monitoring', ok and good and 'LCP terminated by peer' in self.text(p.log),
                        self.evidence(p, ep, detail + ', caller exit %s' % code))
            for tag, auth, name in (('srv-mschap', ['refuse-pap', 'refuse-chap', 'refuse-mschap-v2', 'refuse-eap'],
                                     'MS-CHAP v1 (RFC 2433)'),
                                    ('srv-mschap2', ['refuse-pap', 'refuse-chap', 'refuse-mschap', 'refuse-eap'],
                                     'MS-CHAPv2 (RFC 2759)')):
                p = self.caller(tag, device, auth)
                self.server_call(ep, p, 'Dial-Up Server, %s caller, data both ways' % name)
                drops = ep.status()['dtr_drops']
                p.send_signal(signal.SIGTERM)
                self.after_call(ep, p, modem, drops)
            ok, detail = self.challenge_name([self.work / (t + '.pppd.log') for t in ('srv-chap', 'srv-mschap',
                                                                                     'srv-mschap2')], SERVER_NAME)
            self.record('Dial-Up Server challenges with the computer name (round 2; RFC 1994 4.1 Name, RFC 2433, RFC '
                        '2759): CHAP-MD5, MS-CHAP and MS-CHAPv2 callers receive name "%s"' % SERVER_NAME, ok, detail)
            p = self.caller('srv-badpw', device, ['refuse-pap', 'refuse-chap', 'refuse-mschap', 'refuse-eap'],
                            password='wrong')
            drops = ep.status()['dtr_drops']
            ok, detail, code = self.after_call(ep, p, modem, drops, 60)
            log = self.text(p.log)
            self.record('Dial-Up Server, wrong password (MS-CHAPv2 caller): refused with CHAP Failure, the server '
                        'hangs up and keeps monitoring', ok and re.search(r'rcvd \[CHAP Failure', log) is not None,
                        self.evidence(p, ep, detail + ', caller exit %s' % code))
            ok = ep.cmd('disconnect')[0]
            _, st, _ = ep.wait(OFFLINE, 20000)
            self.record('Dial-Up Server, No caller access: the server stops normally (OFFLINE, no error)',
                        ok and st['state'] == OFFLINE and st['error'] == 0, '\n'.join(ep.lines[-6:]))
        except Exception as e:
            self.record('Dial-Up Server sequence', False, 'exception %r\n%s' % (e, '\n'.join(ep.lines[-10:])))
        modem.stop()
        if p:
            self.finish(ep, p, master, slave)
        else:
            ep.close()
        # Require encrypted password, software compression and (round 2) VJ:
        # one call each.
        for tag, flags, auth, expect, witness in (
                ('srv-encpw', ANSWER | ENCRYPTED_PASSWORD, ['refuse-chap', 'refuse-mschap', 'refuse-mschap-v2',
                                                            'refuse-eap'], False,
                 'Dial-Up Server, Require encrypted password: a PAP-only caller is refused, monitoring continues'),
                ('srv-encpw-ok', ANSWER | ENCRYPTED_PASSWORD, ['refuse-pap', 'refuse-eap'], True,
                 'Dial-Up Server, Require encrypted password: an encrypted-password caller connects, data'),
                ('srv-compress', ANSWER | COMPRESS, ['refuse-eap'], True,
                 'Dial-Up Server, software compression offered to a caller without MPPC: plain data both ways'),
                ('srv-vj', ANSWER, ['refuse-pap', 'refuse-chap', 'refuse-mschap', 'refuse-eap'], True,
                 'Dial-Up Server, VJ TCP/IP header compression (RFC 1144) with an MS-CHAPv2 pppd caller: compressed '
                 'and uncompressed TCP both ways, data both ways, no checksum error')):
            master, slave, device = self.line()
            modem = IdleModem(slave)
            ep = Endpoint(self, tag, line=master)
            vj = tag == 'srv-vj'
            p = self.caller(tag, device, auth, first=True, vj=vj)
            self.chat_ready(p)
            ep.cmd('connect %d 1 %s letmein -' % (flags, SERVER_NAME))
            if vj:
                up, st, _ = ep.wait(CONNECTED, 45000)
                ok, detail = up and st['address'] == CABLE[0] and st['peer'] == CABLE[1], 'server %s' % st
                if ok:
                    good, d = self.data(ep, CABLE[1], CABLE[0])
                    ok, detail = good, detail + '; ' + d
                if ok:
                    good, d = self.vj_check(self.text(p.shim), self.text(p.log), ep)
                    ok, detail = good, detail + '; ' + d
                self.record(witness, ok, self.evidence(p, ep, detail))
            elif expect:
                self.server_call(ep, p, witness)
            else:
                ok, detail, code = self.after_call(ep, p, modem, 0, 60)
                log = self.text(p.log)
                # The server asks for CHAP; the PAP-only caller Naks with PAP; the
                # server never proposes PAP and no PAP AuthAck is sent.
                refused = (re.search(r'rcvd \[LCP ConfReq[^\]]*<auth chap', log) is not None and
                           re.search(r'rcvd \[LCP ConfReq[^\]]*<auth pap>', log) is None)
                self.record(witness, ok and refused and 'rcvd [PAP AuthAck' not in log,
                            self.evidence(p, ep, detail + ', caller exit %s, PAP refused in LCP: %s' % (code, refused)))
            ep.cmd('disconnect')
            ep.wait(OFFLINE, 20000)
            modem.stop()
            self.finish(ep, p, master, slave)

    # ---- scenarios: Direct Cable Connection ------------------------------------------
    def dcc_host(self, tag, witness, password, auth, expect_ok=True, guest_password='letmein', name=None,
                 challenge=None):
        master, slave, device = self.line()
        ep = Endpoint(self, tag, line=master)
        p = None
        try:
            ep.cmd('connect %d 1 %s %s -' % (CABLE_HOST, name or '-', password or '-'))
            options = ['noauth', 'noipdefault', 'nodefaultroute', 'name', 'laptop', 'user', 'laptop', *auth]
            if guest_password:
                options += ['password', guest_password]
            # Linux guest recipe for a Windows DCC host: send CLIENT, expect CLIENTSERVER.
            p = self.pppd(tag, device, options, connect="chat -s -v -t 20 '' 'CLIENT\\c' CLIENTSERVER")
            self.chat_ready(p)
            if expect_ok:
                up, st, _ = ep.wait(CONNECTED, 45000)
                ok = up and st['address'] == CABLE[0] and st['peer'] == CABLE[1] and st['dns'] == ['0.0.0.0', '0.0.0.0']
                detail = 'host %s' % st
                if ok:
                    good, d = self.data(ep, CABLE[1], CABLE[0])
                    ok, detail = good, detail + '; ' + d
                self.stop(p)
                _, st2, _ = ep.wait(OFFLINE, 20000)
                ok = ok and st2['state'] == OFFLINE and st2['error'] == 0
                detail += '; guest hung up: host %s' % st2
            else:
                code = p.wait(60)
                st = ep.status()
                ok = code != 0 and st['address'] == '0.0.0.0'
                detail = 'guest exit %s, host %s' % (code, st)
        except Exception as e:
            ok, detail = False, 'exception %r' % e
        self.finish(ep, p, master, slave) if p else ep.close()
        result = self.record(witness, ok, self.evidence(p, ep, detail) if p else detail)
        if challenge and p:
            good, d = self.challenge_name([p.log], challenge)
            self.record('DCC host challenges with %s (round 2): the guest pppd receives name "%s"' % (
                'the computer name' if name else 'the default computer name when none is configured', challenge),
                good, d)
        return result

    def dcc_guest(self, tag, witness, user, password, auth, error=None):
        master, slave, device = self.line()
        ep = Endpoint(self, tag, line=master)
        p = None
        try:
            options = ['%s:%s' % CABLE, 'name', 'dcchost', 'nodefaultroute', *auth]
            # Linux host recipe for a Windows DCC guest: expect CLIENT, send CLIENTSERVER.
            p = self.pppd(tag, device, options, connect="chat -s -v -t 30 CLIENT 'CLIENTSERVER\\c'")
            self.chat_ready(p)
            ep.cmd('connect %d 1 %s %s -' % (CABLE_GUEST, user, password))
            if error is None:
                up, st, _ = ep.wait(CONNECTED, 60000)
                ok = up and st['address'] == CABLE[1] and st['peer'] == CABLE[0] and st['dns'] == ['0.0.0.0', '0.0.0.0']
                detail = 'guest %s' % st
                if ok:
                    good, d = self.data(ep, CABLE[0], CABLE[1])
                    ok, detail = good, detail + '; ' + d
                ep.cmd('disconnect')
                _, st2, _ = ep.wait(OFFLINE, 20000)
                code = p.wait(20)
                ok = ok and st2['state'] == OFFLINE and 'LCP terminated by peer' in self.text(p.log)
                detail += '; disconnect: guest %s, host pppd exit %s' % (st2, code)
            else:
                _, st, _ = ep.wait(FAILED, 60000)
                ok = st['state'] == FAILED and st['error'] == error
                detail = 'guest %s' % st
        except Exception as e:
            ok, detail = False, 'exception %r' % e
        self.finish(ep, p, master, slave) if p else ep.close()
        return self.record(witness, ok, self.evidence(p, ep, detail) if p else detail)

    def direct_cable(self):
        self.secrets([('laptop', '*', 'letmein', '*'), ('guest', '*', 'letmein', '*')])
        self.dcc_host('dcc-host-open', 'DCC host (no password) with a Linux pppd guest: CLIENT/CLIENTSERVER, PPP '
                      'server assigns 169.254.55.2, no DNS change, TCP both ways and ICMP, guest hang-up',
                      None, [], guest_password=None)
        self.dcc_host('dcc-host-mschap2', 'DCC host with a password: MS-CHAPv2 guest (any user name) connects, data',
                      'letmein', ['refuse-pap', 'refuse-chap', 'refuse-mschap', 'refuse-eap'], name=HOST_NAME,
                      challenge=HOST_NAME)
        self.dcc_host('dcc-host-chap', 'DCC host with a password: CHAP-MD5 guest connects, data', 'letmein',
                      ['refuse-pap', 'refuse-mschap', 'refuse-mschap-v2', 'refuse-eap'], challenge=DEFAULT_NAME)
        self.dcc_host('dcc-host-pap', 'DCC host with a password never accepts plaintext: PAP-only guest refused',
                      'letmein', ['refuse-chap', 'refuse-mschap', 'refuse-mschap-v2', 'refuse-eap'], expect_ok=False)
        self.dcc_host('dcc-host-badpw', 'DCC host with a password: wrong guest password refused', 'letmein',
                      ['refuse-pap', 'refuse-eap'], expect_ok=False, guest_password='wrong')
        self.dcc_guest('dcc-guest-open', 'DCC guest with a Linux pppd host: CLIENT/CLIENTSERVER, address 169.254.55.2 '
                       'from the host, no DNS change, TCP both ways and ICMP, Disconnect', '-', '-', ['noauth'])
        self.dcc_guest('dcc-guest-mschap2', 'DCC guest to a host requiring MS-CHAPv2 (user guest), data', 'guest',
                       'letmein', ['auth', 'require-mschap-v2'])
        self.dcc_guest('dcc-guest-badpw', 'DCC guest, wrong host password: authentication failure reported', 'guest',
                       'wrong', ['auth', 'require-mschap-v2'], error=EACCES)

    # ---- scenarios: PPTP ------------------------------------------------------------
    def pptp(self, prefix):
        if prefix is None:
            self.record('PPTP client against pptpd', True, 'pptpd tarball missing: ' + str(PPTPD_TAR), gap=True)
            return
        self.secrets([(USER, 'pptpd', PASSWORD, '*')])
        wrapper = self.work / 'pppd-wrapper.sh'
        wrapper.write_text('#!/bin/sh\nexec env HOME=%s LD_PRELOAD=%s PPPQUAL_SHIM_LOG=%s /usr/bin/pppd "$@"\n' % (
            self.work, OUT / 'pppqual_kernel.so', self.work / 'pptp.shim.log'))
        wrapper.chmod(0o755)
        cases = (
            ('pptp-mppe', ENCRYPT_DATA, ['require-mschap-v2', 'require-mppe-128'], True,
             'PPTP (Microsoft VPN Adapter) to pptpd 1.5.0 + pppd: TCP 1723 control, call, enhanced GRE, MS-CHAPv2 + '
             'MPPE 128 (Require data encryption), tunnel address and DNS, TCP both ways and ICMP, Disconnect clears '
             'the call and the control connection'),
            ('pptp-chap', ENCRYPTED_PASSWORD, ['require-chap'], True,
             'PPTP without data encryption: CHAP-MD5, data through the tunnel'),
            ('pptp-compress', ENCRYPT_DATA | COMPRESS, ['require-mschap-v2', 'require-mppe-128'], True,
             'PPTP with software compression offered to an MPPE server without MPPC: MPPE only'),
            ('pptp-badpw', ENCRYPT_DATA, ['require-mschap-v2', 'require-mppe-128'], False,
             'PPTP, wrong password: authentication failure reported, tunnel torn down'),
            ('pptp-vj', ENCRYPT_DATA, ['require-mschap-v2', 'require-mppe-128'], True,
             'PPTP with VJ TCP/IP header compression (RFC 1144) inside MPPE 128: compressed and uncompressed TCP both '
             'ways through the tunnel, no checksum error (round 2)'),
        )
        for tag, flags, auth, expect_ok, witness in cases:
            self.pptp_case(prefix, wrapper, tag, flags, auth, expect_ok, witness)

    def pptp_case(self, prefix, wrapper, tag, flags, auth, expect_ok, witness):
        pppd_log = self.work / (tag + '.pppd.log')
        shim = self.work / 'pptp.shim.log'
        for f in (pppd_log, shim):
            if f.exists():
                f.unlink()
        vj = tag == 'pptp-vj'
        (self.work / 'options.pptpd').write_text('\n'.join([
            'name pptpd', 'auth', *auth, 'ms-dns ' + TUNNEL[2], *([] if vj else ['novj']), 'nodefaultroute',
            'lcp-echo-interval 0',
            'debug', 'logfile ' + str(pppd_log), 'nopersist', '']))
        (self.work / 'pptpd.conf').write_text('debug\nppp %s\noption %s\nlocalip %s\nremoteip %s-20\n' % (
            wrapper, self.work / 'options.pptpd', TUNNEL[0], TUNNEL[1]))
        password = PASSWORD if expect_ok else 'wrong'
        ep = Endpoint(self, tag, lan=True)
        server, detail, ok = None, '', False
        mark = self.syslog.stat().st_size if self.syslog.exists() else 0
        try:
            subprocess.run('ip addr add %s/24 dev ciuki0 && ip link set ciuki0 up' % LAN[0], shell=True, check=True)
            server = subprocess.Popen([str(prefix / 'sbin/pptpd'), '-f', '-c', str(self.work / 'pptpd.conf'),
                                       '-l', LAN[0], '-p', str(self.work / 'pptpd.pid')], stdin=subprocess.DEVNULL,
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
            for _ in range(100):
                if subprocess.run('ss -ltnH | grep -q "%s:1723 "' % LAN[0], shell=True).returncode == 0:
                    break
                time.sleep(0.1)
            ep.cmd('connect %d 0 %s %s %s' % (flags, USER, password, LAN[0]))
            if expect_ok:
                up, st, _ = ep.wait(CONNECTED, 45000)
                ok = up and st['address'] == TUNNEL[1] and st['peer'] == TUNNEL[0] and st['dns'][0] == TUNNEL[2]
                detail = 'tunnel %s' % st
                if ok:
                    good, d = self.data(ep, TUNNEL[0], TUNNEL[1])
                    ok, detail = good, detail + '; ' + d
                if ok and flags & ENCRYPT_DATA:
                    c = self.counts_text(self.text(shim))
                    log = self.text(pppd_log)
                    good = ('MPPE 128-bit stateless compression enabled' in log and int(c.get('rx_mppe', 0)) > 0 and
                            int(c.get('tx_mppe', 0)) > 0 and int(c.get('tx_ip', 0)) == 0)
                    ok, detail = good, detail + '; shim counts %s' % c
                if ok and vj:
                    good, d = self.vj_check(self.text(shim), self.text(pppd_log), ep)
                    ok, detail = good, detail + '; ' + d
                ep.cmd('disconnect')
                _, st2, _ = ep.wait(OFFLINE, 20000)
                time.sleep(1)
                syslog = self.text(self.syslog)[mark:]
                # CiukiOS sends Call-Clear-Request (type 12); pptpd answers with
                # Call-Disconnect-Notify and then ends the control connection
                # itself (one call per connection in pptpd 1.5.0).
                cleared = ('Received PPTP Control Message (type: 12)' in syslog and
                           'Made a CALL DISCONNECT RPLY packet' in syslog and
                           'Received PPTP Control Message (type: 1)' in syslog and
                           'Received PPTP Control Message (type: 7)' in syslog)
                ok = ok and st2['state'] == OFFLINE and cleared
                detail += '; disconnect: %s, pptpd saw the clear: %s' % (st2, cleared)
            else:
                _, st, _ = ep.wait(FAILED, 60000)
                ok = st['state'] == FAILED and st['error'] == EACCES
                detail = 'tunnel %s' % st
        except Exception as e:
            ok, detail = False, detail + '; exception %r' % e
        ep.close()
        if server:
            os.killpg(server.pid, signal.SIGTERM)
            try:
                server.wait(10)
            except subprocess.TimeoutExpired:
                os.killpg(server.pid, signal.SIGKILL)
                server.wait()
        time.sleep(0.5)
        syslog = '\n'.join(l for l in self.text(self.syslog)[mark:].splitlines() if 'pptpd' in l or 'pptpctrl' in l)
        log = '\n'.join(self.text(pppd_log).splitlines()[-25:])
        return self.record(witness, ok, '%s\n-- endpoint --\n%s\n-- pptpd syslog --\n%s\n-- pppd --\n%s' % (
            detail, '\n'.join(ep.lines[-10:]), syslog[-1500:], log))

    @staticmethod
    def counts_text(text):
        found = re.findall(r'COUNTS (.*)', text)
        return dict(f.split('=') for f in found[-1].split()) if found else {}

    # ---- recorded limits ----------------------------------------------------------
    def limits(self):
        gaps = (
            ('Physical modem: the Hayes dialogue was answered by chat on a pty, not by a modem on a telephone line',
             'chat(8) plays the modem; no modem/telephone line on this host'),
            ('Original Windows 98 / Windows NT RAS peers (Dial-Up Server, DUN client, DCC host/guest, PPTP server)',
             'no original Windows peer available to the harness'),
            ('MPPC (RFC 2118) against an independent implementation',
             'pppd 2.5.4 and the Linux kernel have no MPPC; only the declined offer is witnessed here (the RFC 2118 '
             'codec has its own independent check in fx-gap61)'),
            ('MPPE stateful mode (RFC 3078 section 7.1, rekey every 256 packets, Reset-Request on loss) against an '
             'independent peer', 'pppd always requests stateless mode and CiukiOS requests stateless too; no peer '
             'here asks for stateful mode, which Windows 9x/NT RAS peers used before the H bit'),
            ('PPTP Stop-Control-Connection exchange (RFC 2637 2.3/2.4) and the 60 s idle Echo-Request',
             'pptpd 1.5.0 ends the control connection itself after the Call-Disconnect-Notify (one call per '
             'connection), so the StopCCRQ/StopCCRP path is not exercised by this peer; the runs are shorter than the '
             '60 s echo interval (both are covered by the RFC 2637 stub of fx-net-scope)'),
            ('Null-modem cable timing, RS-232 control lines and real UART speeds',
             'pty without baud rate or modem-control lines'),
            ('DCC naming and View Host (RFC 1002 node status, SMB) against a Windows host', 'not in this harness'),
        )
        for witness, detail in gaps:
            self.record(witness, True, detail, gap=True)

    def main(self):
        prefix = Path(sys.argv[3]) if len(sys.argv) > 3 and sys.argv[3] != '-' else None
        self.fixed_pppd = Path(sys.argv[4]) if len(sys.argv) > 4 and sys.argv[4] != '-' else None
        try:
            self.setup()
            # Round 2: the peer side's RFC 1144 codec is checked before it
            # judges CiukiOS's VJ frames.
            r = subprocess.run([str(OUT / 'vj_test')], capture_output=True, text=True, timeout=120)
            self.record('Harness self-check: the RFC 1144 codec given to the peer pppd (pppqual_vj.h, from RFC 1144 '
                        'appendix A and Linux slhc) round-trips every encoding, slot reuse and error recovery',
                        r.returncode == 0, (r.stdout + r.stderr)[-600:])
            # PPPQUAL_ONLY=dun,srv,dcc,pptp,limits narrows a diagnostic run;
            # the qualification run is the complete set.
            only = set(filter(None, os.environ.get('PPPQUAL_ONLY', '').split(',')))
            for name, step in (('dun', self.dun_client), ('srv', self.dial_up_server), ('dcc', self.direct_cable),
                               ('pptp', lambda: self.pptp(prefix)), ('limits', self.limits)):
                if not only or name in only:
                    step()
        except Exception as e:  # noqa: BLE001 - every witness is still written
            self.record('harness', False, 'exception %r' % e)
        finally:
            for p in self.procs:
                if p.poll() is None:
                    p.kill()
                    p.wait()
            (self.work / 'results.json').write_text(json.dumps(self.results, indent=1))
        return 0


class PppQualification(unittest.TestCase):
    def test_independent_peers(self):
        for tool in ('pppd', 'chat', 'unshare', 'ip', 'ping', 'ss', 'clang'):
            if not shutil.which(tool):
                raise unittest.SkipTest(tool + ' not available')
        namespace = ['unshare', '--map-root-user', '-nm', '--propagation', 'private']
        probe = subprocess.run(namespace + ['sh', '-c', 'ip link set lo up && test -c /dev/net/tun'], capture_output=True,
                               text=True)
        if probe.returncode:
            raise unittest.SkipTest('no unprivileged user/mount/network namespace with TUN: ' + probe.stderr.strip())
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import pppqual_build
        pppqual_build.build()
        prefix = build_pptpd()
        fixed = build_fixed_pppd()
        with tempfile.TemporaryDirectory(prefix='run-', dir=OUT) as work:
            command = namespace + ['nice', '-n', '19', sys.executable, '-I', str(Path(__file__).resolve()),
                                   '--inside', work, str(prefix) if prefix else '-', str(fixed) if fixed else '-']
            print('COMMAND:', ' '.join(command), flush=True)
            result = subprocess.run(command, capture_output=True, text=True, timeout=1800, stdin=subprocess.DEVNULL)
            print(result.stdout + result.stderr, end='', flush=True)
            path = Path(work) / 'results.json'
            self.assertTrue(path.exists(), 'inner run wrote no results')
            records = json.loads(path.read_text())
            (OUT / 'results.json').write_text(json.dumps(records, indent=1))
            logs = OUT / 'last-run-logs'
            shutil.rmtree(logs, ignore_errors=True)
            shutil.copytree(work, logs, ignore=shutil.ignore_patterns('etc-ppp', '*.pid'))
            failed = [r['witness'] for r in records if not r['ok'] and not r.get('gap')]
            gaps = [r for r in records if r.get('gap')]
            print('%d witnesses: %d passed, %d recorded limits (GAP), %d failed' % (
                len(records), len(records) - len(failed) - len(gaps), len(gaps), len(failed)), flush=True)
            self.assertFalse(failed, failed)
            self.assertEqual(result.returncode, 0)


if __name__ == '__main__':
    if len(sys.argv) >= 3 and sys.argv[1] == '--inside':
        sys.exit(Inside(sys.argv[2]).main())
    unittest.main()

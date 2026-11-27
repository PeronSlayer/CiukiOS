"""fx-peerqual: CiukiOS SMB client/server, NetBIOS names, password prompts and
password-list reuse and LPT capture against an INDEPENDENT peer: Samba smbd,
nmbd, smbclient and nmblookup from the host distribution.

Everything runs in an unprivileged user + mount + network namespace (two
network namespaces joined by a veth pair: CiukiOS 10.77.0.1/24, Samba
10.77.0.2/24); the host's real network services are never touched. smbd
needs setgroups(2), so the user namespace is created with --map-auto (newuidmap,
/etc/subuid). The test skips when Samba's smbd/nmbd, smbclient/nmblookup,
unshare/nsenter/ip or the namespace are unavailable.

Samba lookup order: CIUKI_SAMBA_ROOT (an extracted package root), the host's
smbd/nmbd, then build/downloads/samba-host/root (the distribution's samba
package extracted locally; its /usr/lib/samba modules are overlaid on the
host's in the private mount namespace). See docs/validation/fx-peerqual.md.

Run with nice -n 19; no QEMU, no image."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/peerqual'
PACKAGE = ROOT / 'build/downloads/samba-host/root'
SAN = ['-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
SERVER = ['apps/netshare/' + n + '.c' for n in (
    'config', 'secrets', 'locks', 'print', 'auth', 'server', 'metadata',
    'browser', 'election', 'registration', 'browse_client')] + [
    'apps/libprint/print.c',
    'third_party/bearssl/src/symcipher/des_ct.c',
    'third_party/bearssl/src/symcipher/des_ct_cbcenc.c',
    'third_party/bearssl/src/symcipher/des_support.c',
    'tests/host/net/peer_server_test.c']
CLIENT = ['tests/host/net/peer_client_test.c', 'src/kernel/fs/network_provider.c', 'src/kernel/fs/vfs_network.c',
          'src/kernel/fs/network_smb.c', 'apps/files/smb_client.c', 'apps/libprint/print.c', 'apps/libprint/netprint.c',
          'sdk/win32/mpr/router.c', 'sdk/win32/mpr/surface.c', 'sdk/win32/services/bytes.c',
          'sdk/win32/shell/strings.c', 'sdk/win32/kernel32/text.c']
CIUKI, SAMBA, BCAST = '10.77.0.1', '10.77.0.2', '10.77.0.255'


def pattern(n, seed):
    """The C harness pattern(): (i*131 + (i>>7) + seed) & 255."""
    return bytes(((i * 131 + (i >> 7) + seed) & 255) for i in range(n))


def samba_tools():
    """smbd/nmbd/smbpasswd and whether the package's modules need an overlay."""
    candidates = []
    if os.environ.get('CIUKI_SAMBA_ROOT'):
        candidates.append(Path(os.environ['CIUKI_SAMBA_ROOT']))
    smbd = shutil.which('smbd') or ('/usr/sbin/smbd' if Path('/usr/sbin/smbd').exists() else None)
    if smbd and not os.environ.get('CIUKI_SAMBA_ROOT'):
        bindir = Path(smbd).parent
        if (bindir / 'nmbd').exists() and (shutil.which('smbpasswd') or (bindir / 'smbpasswd').exists()):
            return {'smbd': smbd, 'nmbd': str(bindir / 'nmbd'),
                    'smbpasswd': shutil.which('smbpasswd') or str(bindir / 'smbpasswd'), 'overlay': None}
    candidates.append(PACKAGE)
    for root in candidates:
        bindir = root / 'usr/bin'
        if all((bindir / n).exists() for n in ('smbd', 'nmbd', 'smbpasswd')):
            lib = root / 'usr/lib/samba'
            return {'smbd': str(bindir / 'smbd'), 'nmbd': str(bindir / 'nmbd'), 'smbpasswd': str(bindir / 'smbpasswd'),
                    'overlay': str(lib) if lib.is_dir() else None}
    return None


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    server = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L', *SAN, '-DCP_ROOT="srvspool"',
              '-I' + str(ROOT / 'third_party/bearssl/src'), '-I' + str(ROOT / 'third_party/bearssl/inc'),
              *[str(ROOT / s) for s in SERVER], '-o', str(OUT / 'peer-server')]
    transport = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', *SAN, '-c', str(ROOT / 'tests/host/net/peer_transport.c'),
                 '-o', str(OUT / 'peer-transport.o')]
    client = ['clang', '-std=c17', '-DFS_HOST', '-DW32_HOST_MODEL', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L',
              *SAN, '-pthread', '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
              *[str(ROOT / s) for s in CLIENT], str(OUT / 'peer-transport.o'), '-o', str(OUT / 'peer-client')]
    for command in (server, transport, client):
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)


SMB_CONF = """[global]
 workgroup = CIUKINET
 netbios name = SAMBAPEER
 server string = Samba peer
 interfaces = {samba}/24
 bind interfaces only = yes
 pid directory = /mnt/samba/run
 lock directory = /mnt/samba/lock
 state directory = /mnt/samba/state
 cache directory = /mnt/samba/cache
 private dir = /mnt/samba/private
 ncalrpc dir = /mnt/samba/run/ncalrpc
 log file = /mnt/samba/log/log.%m
 log level = 1 auth_audit:3
 max log size = 0
 server min protocol = NT1
 server signing = {signing}
 ntlm auth = ntlmv1-permitted
 raw NTLMv2 auth = yes
 passdb backend = tdbsam:/mnt/samba/private/passdb.tdb
 map to guest = never
 wins support = yes
 local master = yes
 preferred master = yes
 os level = 33
 domain master = no
 load printers = no
 printing = bsd
 printcap name = /mnt/samba/printcap
 disable spoolss = no
 smb ports = 445 139
 usershare path =
[files]
 path = /mnt/samba/files
 read only = no
 valid users = ciuki
 force user = ciuki
[readonly]
 path = /mnt/samba/ro
 read only = yes
 valid users = ciuki
[lp]
 path = /mnt/samba/spool
 printable = yes
 valid users = ciuki
 force user = ciuki
 print command = cp -p %s /mnt/samba/printed/ && rm -f %s
 lpq command = /bin/true
 lprm command = /bin/true
"""
CLIENT_CONF = """[global]
 workgroup = CIUKINET
 netbios name = SAMBACLIENT
 client min protocol = NT1
 client max protocol = NT1
 client lanman auth = yes
 client ntlmv2 auth = no
 client plaintext auth = no
 interfaces = {samba}/24
 bind interfaces only = yes
 name resolve order = bcast
 log level = 0
"""


class Inside:
    """Runs as root of the private user namespace (see PeerQualification)."""

    def __init__(self, work, tools):
        self.work, self.tools = Path(work), tools
        self.results, self.procs = [], []
        self.ciuki = Path('/mnt/ciuki')
        self.samba = Path('/mnt/samba')

    def record(self, row, witness, ok, detail='', gap=False):
        """gap: a recorded qualification limit (the outcome the report names),
        listed as GAP and never counted as a pass."""
        self.results.append({'row': row, 'witness': witness, 'ok': bool(ok) and not gap, 'gap': gap and bool(ok),
                             'detail': detail.strip()[-1500:]})
        tag = 'GAP ' if gap and ok else 'PASS ' if ok else 'FAIL '
        print(tag + row + ': ' + witness + ('' if ok and not gap else '\n    ' + detail.strip()[-1500:]), flush=True)
        return ok

    def sh(self, command, **kw):
        kw.setdefault('check', True)
        return subprocess.run(command, shell=isinstance(command, str), **kw)

    def run(self, command, *, net_b=False, env=None, cwd=None, timeout=120):
        argv = (['nsenter', '--net=/proc/%d/ns/net' % self.holder.pid] if net_b else []) + command
        e = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', **(env or {}))
        r = subprocess.run(argv, capture_output=True, text=True, env=e, cwd=cwd, timeout=timeout, stdin=subprocess.DEVNULL)
        return r.returncode, r.stdout + r.stderr

    # ---- topology and peers -------------------------------------------------
    def topology(self):
        self.sh(['mount', '--bind', str(self.work), '/mnt'])
        if self.tools['overlay']:
            self.sh(['mount', '-t', 'overlay', 'overlay', '-o',
                     'lowerdir=%s:/usr/lib/samba' % self.tools['overlay'], '/usr/lib/samba'])
        passwd = Path('/mnt/passwd')
        passwd.write_text(Path('/etc/passwd').read_text() + 'ciuki:x:0:0:Samba peer account:/mnt:/bin/false\n')
        self.sh(['mount', '--bind', str(passwd), '/etc/passwd'])
        # nmbd's packet server socket and smbd's runtime state live in the
        # compiled-in /run/samba: a private tmpfs, never the host's /run.
        self.sh(['mount', '-t', 'tmpfs', '-o', 'size=16m', 'tmpfs', '/run'])
        os.makedirs('/run/samba', exist_ok=True)
        self.sh('ip link set lo up')
        self.holder = subprocess.Popen(['unshare', '-n', 'sleep', '3600'], stdin=subprocess.DEVNULL,
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(100):
            if os.readlink('/proc/%d/ns/net' % self.holder.pid) != os.readlink('/proc/self/ns/net'):
                break
            time.sleep(0.02)
        self.sh('ip link add v0 type veth peer name v1 netns /proc/%d/ns/net' % self.holder.pid)
        self.sh('ip addr add %s/24 dev v0 && ip link set v0 up' % CIUKI)
        self.sh(['nsenter', '--net=/proc/%d/ns/net' % self.holder.pid, 'sh', '-c',
                 'ip link set lo up && ip addr add %s/24 dev v1 && ip link set v1 up' % SAMBA])

    def wait_port(self, address, port, net_b=False):
        for _ in range(300):
            code, _ = self.run(['sh', '-c', 'ss -ltnH | grep -q "%s:%d "' % (address, port)], net_b=net_b)
            if code == 0:
                return True
            time.sleep(0.1)
        return False

    def start_samba(self, signing):
        for d in ('run', 'lock', 'state', 'cache', 'private', 'log', 'files', 'ro', 'spool', 'printed'):
            (self.samba / d).mkdir(parents=True, exist_ok=True)
        os.chmod(self.samba / 'spool', 0o1777)
        (self.samba / 'printcap').write_text('lp|Samba peer printer:\n')
        (self.samba / 'smb.conf').write_text(SMB_CONF.format(samba=SAMBA, signing=signing))
        (self.samba / 'client.conf').write_text(CLIENT_CONF.format(samba=SAMBA))
        for folder in ('files', 'ro'):
            (self.samba / folder / 'from-samba.bin').write_bytes(pattern(64, 3))
        conf = str(self.samba / 'smb.conf')
        self.sh([self.tools['smbpasswd'], '-c', conf, '-s', '-a', 'ciuki'], input=b'Secret1\nSecret1\n', capture_output=True)
        for daemon in ('smbd', 'nmbd'):
            log = open(self.samba / 'log' / (daemon + '.out'), 'a')
            # Own session: every smbd/nmbd child (samba-dcerpcd, rpcd_*) shares
            # its process group, which stop_samba signals. No pattern kills.
            self.procs.append(subprocess.Popen(['nsenter', '--net=/proc/%d/ns/net' % self.holder.pid, self.tools[daemon],
                                                '-s', conf, '-F', '--no-process-group'], stdout=log, stderr=log,
                                               stdin=subprocess.DEVNULL, start_new_session=True))
        ok = self.wait_port(SAMBA, 445, net_b=True) and self.wait_port(SAMBA, 139, net_b=True)
        # nmbd answers name queries a few seconds after it starts: wait for
        # a broadcast answer seen from the CiukiOS side (peer readiness only).
        for _ in range(60):
            code, _ = self.run(['nmblookup', '--configfile=/dev/null', '-B', BCAST, 'SAMBAPEER'])
            if code == 0:
                break
            time.sleep(0.5)
        # ... and for its WINS service, which first registers nmbd's own
        # names: the CiukiOS H-node registration is then witnessed at start
        # (a WINS server that comes up later is retried each 150 s period,
        # tests/host/net/netshare_browse_test.c).
        for _ in range(120):
            wins, _ = self.run(['nmblookup', '--configfile=/dev/null', '-U', SAMBA, '--recursion', 'SAMBAPEER#00'])
            if wins == 0:
                break
            time.sleep(0.5)
        ok = ok and code == 0 and wins == 0
        return self.record('setup', 'Samba %s (smbd+nmbd, signing %s) listening on %s:445/139' % (
            self.version(), signing, SAMBA), ok, (self.samba / 'log/smbd.out').read_text())

    @staticmethod
    def stop(p):
        """SIGTERM, then SIGKILL; a Samba daemon's whole process group."""
        group = p.args[0] == 'nsenter'
        for sig in (15, 9):
            try:
                os.killpg(p.pid, sig) if group else p.send_signal(sig)
            except ProcessLookupError:
                pass
            try:
                p.wait(10)
                break
            except subprocess.TimeoutExpired:
                continue
        if group:
            try:
                os.killpg(p.pid, 9)
            except ProcessLookupError:
                pass

    def stop_samba(self):
        for p in self.procs[:]:
            if p.args[0] == 'nsenter':
                self.stop(p)
                self.procs.remove(p)
        for _ in range(50):
            code, _ = self.run(['sh', '-c', 'ss -ltnH | grep -q ":445 "'], net_b=True)
            if code:
                break
            time.sleep(0.2)

    def version(self):
        return subprocess.run([self.tools['smbd'], '--version'], capture_output=True, text=True).stdout.strip()

    def start_ciuki(self):
        self.ciuki.mkdir(exist_ok=True)
        server = str(OUT / 'peer-server')
        (self.ciuki / 'tmp').mkdir(exist_ok=True)
        # TMPDIR: the print spool files (/system/temp on CiukiOS).
        env = {'PEER_LINK': CIUKI + '/24', 'PEER_WINS': SAMBA, 'TMPDIR': str(self.ciuki / 'tmp')}
        code, out = self.run([server, 'setup', str(self.ciuki)], env=env)
        if not self.record('setup', 'CiukiOS sharing configuration saved (ns_save, LM password list)', code == 0, out):
            return False
        log = open(self.ciuki / 'daemon.log', 'w')
        self.procs.append(subprocess.Popen([server, 'serve', str(self.ciuki)], stdout=log, stderr=log, stdin=subprocess.DEVNULL,
                                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1', **env)))
        ok = self.wait_port('0.0.0.0', 445) and self.wait_port('0.0.0.0', 139)
        return self.record('setup', 'CiukiOS sharing daemon (ns_daemon) listening on %s:445/139, UDP 137/138' % CIUKI, ok,
                           (self.ciuki / 'daemon.log').read_text())

    def auth_lines(self):
        text = ''
        for log in sorted((self.samba / 'log').glob('log.*')):
            text += log.read_text(errors='replace')
        return {line for line in text.splitlines() if line.startswith('Auth: ') or ' Auth: ' in line}

    # ---- Samba client -> CiukiOS server --------------------------------------
    def smbclient(self, share, password, commands, extra=(), cwd=None):
        conf = '--configfile=' + str(self.samba / 'client.conf')
        target = ['-L', CIUKI] if share is None else ['//CIUKIPC/' + share]
        auth = ['-N'] if password is None else [password, '-U', 'guest']
        cmd = ['smbclient', conf, *target, *auth, '-I', CIUKI, *extra] + (['-c', commands] if commands else [])
        return self.run(cmd, net_b=True, cwd=cwd or str(self.samba))

    def server_checks(self):
        shared = self.ciuki / 'shared'
        code, out = self.smbclient(None, None, None)
        listed = all(name in out for name in ('PUBLIC', 'READONLY', 'DEPENDS', 'OPEN')) and 'LASER' in out and 'Printer' in out
        self.record('NW-12 server', 'smbclient -L //CIUKIPC (RAP NetShareEnum over \\PIPE\\LANMAN, Unicode request)',
                    code == 0 and listed, out)
        upload = os.urandom(70000) + b'\x00\x1a\r\n'
        (self.samba / 'up.bin').write_bytes(upload)
        code, out = self.smbclient('PUBLIC', 'fullpw', 'put up.bin up.bin')
        self.record('NW-12 server', 'share-level Full password: smbclient put 70004 bytes; CiukiOS disk holds identical bytes',
                    code == 0 and (shared / 'up.bin').read_bytes() == upload, out)
        code, out = self.smbclient('PUBLIC', 'fullpw', 'get up.bin down.bin', extra=['-p', '139'])
        self.record('NW-12 server', 'TCP 139 RFC 1002 session (called name CIUKIPC): smbclient get returns identical bytes',
                    code == 0 and (self.samba / 'down.bin').read_bytes() == upload, out)
        code, out = self.smbclient('PUBLIC', 'fullpw', 'mkdir "Sub Dir"; rename up.bin "Sub Dir\\Long Name.bin"; '
                                   'ls "Sub Dir\\*"')
        moved = shared / 'Sub Dir' / 'Long Name.bin'
        self.record('NW-12 server', 'mkdir, rename into a long-name directory, list',
                    code == 0 and moved.exists() and moved.read_bytes() == upload and 'Long Name.bin' in out, out)
        code, out = self.smbclient('PUBLIC', 'fullpw', 'allinfo "Sub Dir\\Long Name.bin"')
        # SMB_QUERY_FILE_ALL_INFO is served; the 8.3 alternate name query
        # (level 0x108) is not (recorded gap), and smbclient only reports it.
        self.record('NW-12 server', 'allinfo: TRANS2 QUERY_PATH_INFORMATION SMB_QUERY_FILE_ALL_INFO times and size',
                    'write_time:' in out and 'create_time:' in out, out)
        code, out = self.smbclient('PUBLIC', 'fullpw', 'del "Sub Dir\\Long Name.bin"; rmdir "Sub Dir"')
        self.record('NW-12 server', 'delete and remove directory', code == 0 and not (shared / 'Sub Dir').exists(), out)
        code, out = self.smbclient('PUBLIC', 'wrongpw', 'ls')
        self.record('NW-12 server', 'wrong share password refused at tree connect',
                    code != 0 and any(s in out for s in ('NT_STATUS_WRONG_PASSWORD', 'NT_STATUS_ACCESS_DENIED', 'NT_STATUS_LOGON_FAILURE')), out)
        (shared / 'readme.txt').write_bytes(b'CiukiOS read-only witness\r\n')
        code, out = self.smbclient('READONLY', 'readpw', 'get readme.txt readme.txt')
        got = (self.samba / 'readme.txt').read_bytes() if (self.samba / 'readme.txt').exists() else b''
        self.record('NW-12 server', 'Read-Only share with its password: get succeeds',
                    code == 0 and got == b'CiukiOS read-only witness\r\n', out)
        code, out = self.smbclient('READONLY', 'readpw', 'put up.bin denied.bin')
        self.record('NW-12 server', 'Read-Only share: put refused (NT_STATUS_ACCESS_DENIED), nothing created',
                    'NT_STATUS_ACCESS_DENIED' in out and not (shared / 'denied.bin').exists(), out)
        code, out = self.smbclient('DEPENDS', 'readpw', 'put up.bin depends.bin')
        read_only = 'NT_STATUS_ACCESS_DENIED' in out and not (shared / 'depends.bin').exists()
        code2, out2 = self.smbclient('DEPENDS', 'fullpw', 'put up.bin depends.bin')
        self.record('NW-12 server', 'Depends on Password: read password is read-only, full password writes',
                    read_only and code2 == 0 and (shared / 'depends.bin').read_bytes() == upload, out + out2)
        code, out = self.smbclient('OPEN', None, 'put up.bin open.bin')
        self.record('NW-12 server', 'share without a password: anonymous put', code == 0 and (shared / 'open.bin').exists(), out)
        job = bytes(range(256)) * 16 + b'\x1a\x00\r\n\x0cEND'
        (self.samba / 'job.bin').write_bytes(job)
        code, out = self.smbclient('LASER', 'wrongpw', 'print job.bin')
        refused = code != 0
        code, out2 = self.smbclient('LASER', 'printpw', 'print job.bin')
        dcode, dout = self.run([str(OUT / 'peer-server'), 'deliver', str(self.ciuki)])
        printed = self.ciuki / 'printed.raw'
        self.record('NW-12 server', 'shared printer: wrong password refused; smbclient print -> CiukiOS spool -> FILE port holds the RAW bytes',
                    refused and code == 0 and dcode == 0 and printed.exists() and printed.read_bytes() == job, out + out2 + dout)

    def name_checks(self):
        conf = '--configfile=' + str(self.samba / 'client.conf')
        code, out = self.run(['nmblookup', conf, '-U', CIUKI, 'CIUKIPC'], net_b=True)
        self.record('NW-13 names', 'nmblookup unicast query CIUKIPC -> CiukiOS answers %s' % CIUKI, code == 0 and CIUKI + ' CIUKIPC<00>' in out, out)
        code, out = self.run(['nmblookup', conf, '-B', BCAST, 'CIUKIPC#20'], net_b=True)
        self.record('NW-13 names', 'nmblookup broadcast query CIUKIPC<20> -> answered', code == 0 and CIUKI + ' CIUKIPC<20>' in out, out)
        code, out = self.run(['nmblookup', conf, '-A', CIUKI], net_b=True)
        names = all(s in out for s in ('CIUKIPC         <00>', 'CIUKIPC         <20>', 'CIUKINET        <00> - <GROUP>'))
        self.record('NW-13 names', 'nmblookup -A (node status): CIUKIPC<00>/<20>, CIUKINET<00> group', code == 0 and names, out)
        out = ''
        for _ in range(40):
            # From the CiukiOS side: nmbd does not answer queries from its own address.
            code, out = self.run(['nmblookup', '--configfile=/dev/null', '-U', SAMBA, '--recursion', 'CIUKIPC#20'])
            if code == 0 and CIUKI + ' CIUKIPC<20>' in out:
                break
            time.sleep(0.5)
        self.record('NW-13 names', 'CiukiOS registered CIUKIPC<20> with the Samba WINS server (nmbd): WINS query returns %s' % CIUKI,
                    code == 0 and CIUKI + ' CIUKIPC<20>' in out, out)

    # ---- CiukiOS client -> Samba server --------------------------------------
    def client(self, case, **env):
        base = {'PEER_SERVER': 'SAMBAPEER', 'PEER_WINS': SAMBA, 'PEER_BCAST': BCAST, 'PEER_WORK': str(self.ciuki)}
        base.update(env)
        return self.run([str(OUT / 'peer-client'), case], env=base, cwd=str(self.ciuki))

    def client_checks(self, label=''):
        before = self.auth_lines()
        code, out = self.client('files')
        lines = sorted(self.auth_lines() - before)
        v2 = any('[NTLMv2]' in s and 'NT_STATUS_OK' in s for s in lines)
        witness = (self.samba / 'files/from-ciukios.bin')
        self.record('NW-12 client', 'Z: on \\\\SAMBAPEER\\files (name via WINS, TCP 445, NTLMv2 per Samba audit): file I/O, metadata, locks, volume' + label,
                    code == 0 and v2 and witness.exists() and witness.read_bytes() == pattern(4096, 11), out + '\n'.join(lines))
        if label:
            return
        before = self.auth_lines()
        code, out = self.client('files', PEER_PORTS='139', PEER_NTLM='1')
        lines = sorted(self.auth_lines() - before)
        v1 = any('[NTLMv1]' in s and 'NT_STATUS_OK' in s for s in lines)
        self.record('NW-12 client', 'TCP 139 RFC 1002 session to SAMBAPEER and NTLMv1 (Samba audit) file I/O', code == 0 and v1 and 'port 139' in out,
                    out + '\n'.join(lines))
        code, out = self.client('passwords')
        self.record('NW-12 client', 'MPR CONNECT_INTERACTIVE password sheet retry, password-list save/reuse, logoff/unlock, ACL refusal, printer', code == 0, out)
        for old in (self.samba / 'printed').glob('*'):
            old.unlink()
        code, out = self.client('print')
        jobs = sorted((self.samba / 'printed').glob('smbprn.*'), key=lambda p: p.stat().st_mtime_ns)
        first = bytes(((i * 131 + (i >> 7)) & 255) for i in range(9000))
        second = bytes((255 - (i * 7 & 255)) for i in range(9000))
        self.record('NW-12 client', 'spooler RAW job and Capture Printer Port LPT1 job reach the Samba print command unchanged',
                    code == 0 and len(jobs) == 2 and sorted(j.read_bytes() for j in jobs) == sorted([first, second]),
                    out + ' jobs=' + str([p.name for p in jobs]))
        code, out = self.client('shares')
        self.record('NW-12 client', 'RAP NetShareEnum on \\\\SAMBAPEER\\IPC$ (Network Neighborhood share list)', code == 0, out)
        code, out = self.client('names', PEER_REGISTERED='CIUKIPC', PEER_REGISTERED_AT=CIUKI, PEER_EXPECT=SAMBA)
        self.record('NW-13 names', 'CiukiOS NBNS codec: WINS and broadcast queries for SAMBAPEER<20>, unknown name, WINS answer for CIUKIPC',
                    code == 0, out)

    def browse_checks(self):
        conf = '--configfile=' + str(self.samba / 'client.conf')
        out, seen = '', False
        for _ in range(18):
            code, out = self.run(['smbclient', conf, '-L', 'SAMBAPEER', '-I', SAMBA, '-U', 'ciuki%Secret1'], net_b=True)
            code2, out2 = self.run(['smbclient', conf, '-L', CIUKI, '-N'], net_b=True)
            out += out2
            if 'CIUKIPC' in out.split('Server ')[-1] or 'SAMBAPEER' in out2.split('Server ')[-1]:
                seen = True
                break
            time.sleep(5)
        self.record('NW-12 browse', 'browse list of CIUKINET (NetServerEnum2 on either master) names the other computer', seen, out)

    def signing_checks(self):
        """Samba 4.25 never activates SMB1 signing on a raw (non-SPNEGO) NT LM
        0.12 session setup, the only form Windows 98 and CiukiOS use: its
        SESSION_SETUP_ANDX reply carries "BSRSPYL " and later replies carry no
        MAC. Both outcomes are recorded as limits, with Samba's own client as
        the control. Decision needed: the CiukiOS client signing policy."""
        conf = '--configfile=' + str(self.samba / 'client.conf')
        for signing in ('auto', 'mandatory'):
            self.stop_samba()
            if not self.start_samba(signing):
                return
            code, out = self.client('files')
            self.record('NW-12 client', 'Samba server signing = %s: the CiukiOS client offers signing (MS-CIFS policy Enabled), '
                        'Samba leaves the raw NT1 session unsigned, the client refuses the unsigned tree-connect reply (EPROTO)' % signing,
                        code != 0 and 'returned -71' in out, out, gap=True)
            code, out = self.run(['smbclient', conf, '//SAMBAPEER/files', '-I', SAMBA, '-U', 'ciuki%Secret1',
                                  '--option=client use spnego=no', '--option=client ntlmv2 auth=yes',
                                  '--option=client signing=required', '-c', 'ls'], net_b=True)
            self.record('NW-12 client', 'control (signing = %s): Samba smbclient with raw NT1 session setup and client signing = required '
                        'is refused the same way (BAD SIG seq 1)' % signing, code != 0, out, gap=True)

    def main(self):
        try:
            self.topology()
            if self.start_samba('disabled') and self.start_ciuki():
                self.server_checks()
                self.name_checks()
                self.client_checks()
                self.browse_checks()
                self.signing_checks()
        except Exception as error:  # recorded, never hidden
            import traceback
            self.record('harness', 'exception', False, traceback.format_exc() + repr(error))
        finally:
            for p in self.procs:
                self.stop(p)
            daemon = self.ciuki / 'daemon.log'
            if daemon.exists() and daemon.read_text().strip():
                self.record('harness', 'CiukiOS daemon exits cleanly under ASan/UBSan (no sanitizer report)',
                            'ERROR: AddressSanitizer' not in daemon.read_text() and 'runtime error' not in daemon.read_text(),
                            daemon.read_text())
            if hasattr(self, 'holder'):
                self.holder.kill()
            (Path('/mnt') / 'results.json').write_text(json.dumps(self.results, indent=1))
        return 0 if all(r['ok'] or r.get('gap') for r in self.results) else 1


class PeerQualification(unittest.TestCase):
    def test_independent_peer(self):
        tools = samba_tools()
        if not tools:
            raise unittest.SkipTest('no Samba smbd/nmbd (host, CIUKI_SAMBA_ROOT or ' + str(PACKAGE) + ')')
        for tool in ('smbclient', 'nmblookup', 'unshare', 'nsenter', 'ip', 'ss', 'clang'):
            if not shutil.which(tool):
                raise unittest.SkipTest(tool + ' not available')
        namespace = ['unshare', '--map-root-user', '--map-auto', '--setgroups', 'allow', '-nm', '--propagation', 'private']
        probe = subprocess.run(namespace + ['sh', '-c', 'ip link set lo up'], capture_output=True, text=True)
        if probe.returncode:
            raise unittest.SkipTest('no unprivileged user/mount/network namespace with setgroups: ' + probe.stderr.strip())
        build()
        with tempfile.TemporaryDirectory(prefix='run-', dir=OUT) as work:
            command = namespace + ['nice', '-n', '19', sys.executable, '-I', str(Path(__file__).resolve()),
                                   '--inside', work, json.dumps(tools)]
            print('COMMAND:', ' '.join(command), flush=True)
            result = subprocess.run(command, capture_output=True, text=True, timeout=900, stdin=subprocess.DEVNULL)
            print(result.stdout + result.stderr, end='', flush=True)
            path = Path(work) / 'results.json'
            self.assertTrue(path.exists(), 'inner run wrote no results')
            records = json.loads(path.read_text())
            (OUT / 'results.json').write_text(json.dumps(records, indent=1))
            failed = [r['row'] + ': ' + r['witness'] for r in records if not r['ok'] and not r.get('gap')]
            gaps = [r for r in records if r.get('gap')]
            print('%d witnesses: %d passed, %d recorded limits (GAP), %d failed' % (
                len(records), len(records) - len(failed) - len(gaps), len(gaps), len(failed)), flush=True)
            self.assertFalse(failed, failed)
            self.assertEqual(result.returncode, 0)


if __name__ == '__main__':
    if len(sys.argv) == 4 and sys.argv[1] == '--inside':
        sys.exit(Inside(sys.argv[2], json.loads(sys.argv[3])).main())
    unittest.main()

"""fx-resolvqual: CiukiOS name resolution against INDEPENDENT peers: the
host distribution's dnsmasq (DHCP server and two DNS servers) and Samba nmbd
(a WINS server and a broadcast-only NetBIOS node).

The CiukiOS side is the production stack on the pinned lwIP 2.2.1 (DHCP
client and DNS wiring in stack.c, the kernel resolver in sockets.c, the
NetBIOS engine and its lwIP binding, the Win32 Winsock facade), built by
tests/host/lwip/resolvqual_build.py; its Ethernet port is a TAP device.

Everything runs in an unprivileged user + mount + network namespace: the
TAP device and the peers' veth ends meet on a bridge; each peer has its own
network namespace (dnsmasq 10.78.0.1 and 10.78.0.3, WINS 10.78.0.2, the
broadcast node 10.78.0.4); 10.78.0.8 and 10.78.0.9 are silent (no host).
The host's real network services are never touched.

Witnesses are recorded PASS, FAIL or GAP (a recorded qualification limit,
never counted as a pass) in build/host/resolvqual/results.json; see
docs/validation/fx-resolvqual.md. The test skips when dnsmasq, nmblookup,
unshare/nsenter/ip, /dev/net/tun, the namespace or Samba's nmbd (host,
CIUKI_SAMBA_ROOT or build/downloads/samba-host/root, as fx-peerqual) are
unavailable. Run with nice -n 19; no QEMU, no image."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/resolvqual'
PACKAGE = ROOT / 'build/downloads/samba-host/root'
SRV, WINS, DNS2, BCAST_NODE = '10.78.0.1', '10.78.0.2', '10.78.0.3', '10.78.0.4'
DEAD1, DEAD2 = '10.78.0.9', '10.78.0.8'
DOMAIN = 'corp.ciuki.test'
HOSTNAME = 'CIUKIPC'
MAC = '02:c1:0c:05:00:01'
WIN98_NODE = {1: 'b', 2: 'p', 4: 'm', 8: 'h'}


def nmbd_tool():
    """nmbd and the Samba module overlay, as fx-peerqual."""
    roots = [Path(os.environ['CIUKI_SAMBA_ROOT'])] if os.environ.get('CIUKI_SAMBA_ROOT') else []
    nmbd = shutil.which('nmbd') or ('/usr/sbin/nmbd' if Path('/usr/sbin/nmbd').exists() else None)
    if nmbd and not roots:
        return {'nmbd': nmbd, 'overlay': None}
    for root in roots + [PACKAGE]:
        if (root / 'usr/bin/nmbd').exists():
            lib = root / 'usr/lib/samba'
            return {'nmbd': str(root / 'usr/bin/nmbd'), 'overlay': str(lib) if lib.is_dir() else None}
    return None


class Endpoint:
    """The CiukiOS endpoint: one command line, answered by lines ending in
    DONE or ERR."""

    def __init__(self, binary, env):
        self.p = subprocess.Popen([binary], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  text=True, env=env, bufsize=1)
        self.lines, self.cv = [], threading.Condition()
        threading.Thread(target=self.reader, daemon=True).start()
        self.wait_line('READY', 30)

    def reader(self):
        for line in self.p.stdout:
            with self.cv:
                self.lines.append(line.rstrip('\n'))
                self.cv.notify_all()
        with self.cv:
            self.lines.append('EOF')
            self.cv.notify_all()

    def wait_line(self, prefix, timeout):
        end = time.time() + timeout
        with self.cv:
            while True:
                for i, line in enumerate(self.lines):
                    if line.startswith(prefix) or line == 'EOF':
                        out = self.lines[:i + 1]
                        del self.lines[:i + 1]
                        return out
                left = end - time.time()
                if left <= 0:
                    raise TimeoutError('endpoint: no %s; got %r' % (prefix, self.lines))
                self.cv.wait(left)

    def cmd(self, line, timeout=60):
        self.p.stdin.write(line + '\n')
        self.p.stdin.flush()
        end = time.time() + timeout
        got = []
        while True:
            got += self.wait_line('', max(0.1, end - time.time()))
            if got and (got[-1] == 'DONE' or got[-1].startswith('ERR') or got[-1] == 'EOF'):
                return got[-1] == 'DONE', '\n'.join(got)

    def field(self, line, prefix):
        """key=value pairs of the answer line with this prefix."""
        for text in line.splitlines():
            if text.startswith(prefix):
                return dict(re.findall(r'(\w+)=(\S*)', text))
        return {}

    def close(self):
        try:
            self.p.stdin.write('quit\n')
            self.p.stdin.flush()
            self.p.wait(20)
        except Exception:
            self.p.kill()
            self.p.wait()


class Inside:
    """Runs as root of the private user namespace (see ResolverQualification)."""

    def __init__(self, work, tool):
        self.work, self.tool = Path(work), tool
        self.results, self.procs, self.holders = [], [], {}
        self.ciuki = self.work / 'ciuki'
        self.dnsmasq = None

    # ---- records -------------------------------------------------------------
    def record(self, row, witness, ok, detail='', gap=False):
        """gap: a recorded qualification limit, listed as GAP, never a pass."""
        self.results.append({'row': row, 'witness': witness, 'ok': bool(ok) and not gap, 'gap': gap and bool(ok),
                             'detail': detail.strip()[-1500:]})
        tag = 'GAP ' if gap and ok else 'PASS ' if ok else 'FAIL '
        print(tag + row + ': ' + witness + ('' if ok and not gap else '\n    ' + detail.strip()[-1500:]), flush=True)
        return ok

    # ---- topology ------------------------------------------------------------
    def sh(self, command, **kw):
        kw.setdefault('check', True)
        return subprocess.run(command, shell=isinstance(command, str), **kw)

    def netns(self, name, address):
        holder = subprocess.Popen(['unshare', '-n', 'sleep', '3600'], stdin=subprocess.DEVNULL,
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(100):
            if os.readlink('/proc/%d/ns/net' % holder.pid) != os.readlink('/proc/self/ns/net'):
                break
            time.sleep(0.02)
        self.holders[name] = holder
        self.sh('ip link add v%s type veth peer name eth0 netns /proc/%d/ns/net' % (name, holder.pid))
        self.sh('ip link set v%s master br0 up' % name)
        self.inns(name, 'ip link set lo up && ip addr add %s/24 dev eth0 && ip link set eth0 up' % address)

    def inns(self, name, script, check=True, timeout=60):
        return subprocess.run(['nsenter', '--net=/proc/%d/ns/net' % self.holders[name].pid, 'sh', '-c', script],
                              capture_output=True, text=True, check=check, timeout=timeout, stdin=subprocess.DEVNULL)

    def topology(self):
        # Samba's messaging sockets live in its lock directory: a short path
        # (sun_path is 108 bytes), the work directory bound on /mnt.
        self.sh(['mount', '--bind', str(self.work), '/mnt'])
        if self.tool['overlay']:
            self.sh(['mount', '-t', 'overlay', 'overlay', '-o', 'lowerdir=%s:/usr/lib/samba' % self.tool['overlay'],
                     '/usr/lib/samba'])
        self.sh('ip link set lo up && ip link add br0 type bridge && ip link set br0 up')
        self.sh('ip tuntap add dev ciuki0 mode tap && ip link set ciuki0 master br0 up')
        self.netns('srv', SRV)
        self.inns('srv', 'ip addr add %s/24 dev eth0' % DNS2)
        self.netns('wins', WINS)
        self.netns('bc', BCAST_NODE)

    # ---- peers ---------------------------------------------------------------
    def spawn(self, ns, argv, log):
        out = open(log, 'a')
        p = subprocess.Popen(['nsenter', '--net=/proc/%d/ns/net' % self.holders[ns].pid] + argv, stdout=out,
                             stderr=out, stdin=subprocess.DEVNULL, start_new_session=True)
        self.procs.append(p)
        return p

    def stop(self, p):
        for sig in (15, 9):
            try:
                os.killpg(p.pid, sig)
            except ProcessLookupError:
                pass
            try:
                p.wait(10)
                break
            except subprocess.TimeoutExpired:
                continue
        if p in self.procs:
            self.procs.remove(p)

    def start_dhcp(self, node=8, wins=(WINS, '10.78.0.5'), lease='2m', dns=(SRV, DNS2), domain=True):
        """dnsmasq: DHCP server and the first DNS server (10.78.0.1)."""
        if self.dnsmasq:
            self.stop(self.dnsmasq)
        d = self.work / 'dnsmasq'
        d.mkdir(exist_ok=True)
        argv = ['dnsmasq', '--conf-file=/dev/null', '--keep-in-foreground', '--user=root', '--group=root', '--no-resolv',
                '--no-hosts', '--bind-interfaces', '--listen-address=' + SRV, '--pid-file=' + str(d / 'pid1'),
                '--dhcp-leasefile=' + str(d / 'leases'), '--dhcp-range=10.78.0.100,10.78.0.150,255.255.255.0,' + lease,
                '--dhcp-option=3,10.78.0.254', '--dhcp-option=6,' + ','.join(dns), '--local=/ciuki.test/',
                '--local=/78.10.in-addr.arpa/',
                '--host-record=alpha.%s,10.78.0.61' % DOMAIN, '--host-record=beta.ciuki.test,10.78.0.62',
                '--cname=www.%s,alpha.%s' % (DOMAIN, DOMAIN), '--log-facility=' + str(d / 'log1'), '--log-dhcp',
                '--log-queries']
        if domain:
            argv.append('--domain=' + DOMAIN)
        if wins:
            argv.append('--dhcp-option=44,' + ','.join(wins))
        if node:
            argv.append('--dhcp-option=46,%d' % node)
        self.dnsmasq = self.spawn('srv', argv, d / 'out1')
        for _ in range(100):
            if self.inns('srv', 'ss -lunH | grep -q "%s:53 "' % SRV, check=False).returncode == 0:
                return True
            time.sleep(0.05)
        return False

    def dnsmasq_log(self, which=1):
        path = self.work / 'dnsmasq' / ('log%d' % which)
        return path.read_text(errors='replace') if path.exists() else ''

    def start_dns2(self):
        d = self.work / 'dnsmasq'
        d.mkdir(exist_ok=True)
        self.spawn('srv', ['dnsmasq', '--conf-file=/dev/null', '--keep-in-foreground', '--user=root', '--group=root',
                           '--no-resolv', '--no-hosts', '--bind-interfaces', '--listen-address=' + DNS2,
                           '--pid-file=' + str(d / 'pid2'), '--local=/ciuki.test/',
                           '--host-record=secondonly.ciuki.test,10.78.0.63', '--host-record=nxprimary.ciuki.test,10.78.0.64',
                           '--host-record=alpha.%s,10.78.0.161' % DOMAIN, '--local=/78.10.in-addr.arpa/',
                           '--ptr-record=77.0.78.10.in-addr.arpa,second.ciuki.test', '--log-facility=' + str(d / 'log2'),
                           '--log-queries'], d / 'out2')

    def start_nmbd(self, ns, name, address, wins_server, aliases=''):
        d = Path('/mnt') / ('nmbd-' + ns)
        for sub in ('run', 'lock', 'state', 'cache', 'private', 'log'):
            (d / sub).mkdir(parents=True, exist_ok=True)
        conf = """[global]
 workgroup = CIUKINET
 netbios name = {name}
 {aliases}
 interfaces = {address}/24
 bind interfaces only = yes
 pid directory = {d}/run
 lock directory = {d}/lock
 state directory = {d}/state
 cache directory = {d}/cache
 private dir = {d}/private
 ncalrpc dir = {d}/run/ncalrpc
 log file = {d}/log/log.%m
 log level = {level}
 max log size = 0
 wins support = {wins}
 wins proxy = no
 dns proxy = no
 local master = no
 preferred master = no
 domain master = no
""".format(name=name, aliases=('netbios aliases = ' + aliases) if aliases else '', address=address, d=d,
           wins='yes' if wins_server else 'no', level=os.environ.get('RESOLVQUAL_NMBD_LOG', '1'))
        (d / 'smb.conf').write_text(conf)
        if wins_server:
            # Static WINS records (Samba wins.dat: "NAME#type" expiry address
            # flags; 66R a unique active name): the WINS answer of a name
            # that a broadcast node answers with its own address.
            expiry = int(time.time()) + 30 * 86400
            (d / 'state/wins.dat').write_text('VERSION 1 0\n' + ''.join(
                '"%s#%s" %d %s 66R\n' % (n, t, expiry, a) for n, t, a in (
                    ('DUALNAME', '20', '10.78.0.71'), ('DUALNAME', '00', '10.78.0.71'),
                    ('WINSONLY', '20', '10.78.0.72'), ('WINSONLY', '00', '10.78.0.72'))))
        # nmbd keeps sockets under the compiled-in /run/samba: each daemon
        # gets its own mount namespace with a private /run.
        script = 'mount -t tmpfs -o size=8m tmpfs /run && mkdir -p /run/samba && exec %s -s %s -F --no-process-group' % (
            self.tool['nmbd'], d / 'smb.conf')
        self.spawn(ns, ['unshare', '-m', '--propagation', 'private', 'sh', '-c', script], d / 'log/out')

    def nmblookup(self, ns, args, timeout=30):
        r = self.inns(ns, 'nmblookup --configfile=/dev/null ' + args, check=False, timeout=timeout)
        return r.returncode, r.stdout + r.stderr

    def peers(self):
        ok = self.start_dhcp()
        self.start_dns2()
        self.start_nmbd('wins', 'WINSPEER', WINS, True)
        self.start_nmbd('bc', 'DUALNAME', BCAST_NODE, False, 'BCASTONLY')
        wins = bcast = ''
        for _ in range(120):
            _, wins = self.nmblookup('bc', '-U %s --recursion "DUALNAME#20"' % WINS)
            _, bcast = self.nmblookup('srv', '-B 10.78.0.255 "BCASTONLY#20"')
            if '10.78.0.71 DUALNAME<20>' in wins and BCAST_NODE + ' BCASTONLY<20>' in bcast:
                break
            time.sleep(0.5)
        version = subprocess.run(['dnsmasq', '--version'], capture_output=True, text=True).stdout.splitlines()[0]
        nmbd = subprocess.run([self.tool['nmbd'], '--version'], capture_output=True, text=True).stdout.strip()
        return self.record('setup', '%s (DHCP %s, DNS %s and %s); %s WINS %s (static DUALNAME/WINSONLY), broadcast node %s '
                           '(DUALNAME, BCASTONLY)' % (version, SRV, SRV, DNS2, nmbd, WINS, BCAST_NODE),
                           ok and '10.78.0.71 DUALNAME<20>' in wins and BCAST_NODE + ' BCASTONLY<20>' in bcast, wins + bcast)

    # ---- the CiukiOS endpoint ---------------------------------------------------
    def settings(self):
        s = self.ciuki / 'system/settings'
        s.mkdir(parents=True, exist_ok=True)
        (s / 'HOSTS').write_text('# HOSTS\r\n127.0.0.1 localhost\r\n10.78.0.88 beta.ciuki.test betaalias # local\r\n')
        (s / 'LMHOSTS').write_text(
            '10.78.0.91 LMONLY\r\n'
            '10.78.0.98 DUALNAME #PRE\r\n'
            '10.78.0.99 PRENAME #PRE #DOM:CIUKIDOM\r\n'
            '#INCLUDE C:\\SYSTEM\\SETTINGS\\LMHOSTS.INC\r\n'
            '#BEGIN_ALTERNATE\r\n'
            '#INCLUDE C:\\SYSTEM\\SETTINGS\\MISSING.INC\r\n'
            '#INCLUDE D:\\SHARED\\ALT.INC\r\n'
            '#INCLUDE C:\\SYSTEM\\SETTINGS\\NEVER.INC\r\n'
            '#END_ALTERNATE\r\n')
        (s / 'LMHOSTS.INC').write_text('10.78.0.92 INCNAME\r\n')
        (s / 'NEVER.INC').write_text('10.78.0.94 NEVERNAME\r\n')
        alt = self.ciuki / 'mnt/d/SHARED'
        alt.mkdir(parents=True, exist_ok=True)
        (alt / 'ALT.INC').write_text('10.78.0.93 ALTNAME\r\n')

    def endpoint(self):
        self.settings()
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', RESOLVQUAL_TAP='ciuki0', RESOLVQUAL_ROOT=str(self.ciuki))
        self.e = Endpoint(str(OUT / 'endpoint'), env)
        ok, out = self.e.cmd('attach ' + HOSTNAME)
        ok2, out2 = self.e.cmd('wait-lease 20000', 30)
        return self.record('setup', 'CiukiOS endpoint (production stack on the TAP port) leases an address', ok and ok2,
                           out + out2)

    def config(self):
        ok, out = self.e.cmd('show')
        return self.e.field(out, 'CONFIG')

    def counters(self):
        ok, out = self.e.cmd('counters')
        return self.e.field(out, 'COUNTERS')

    def leased_ip(self):
        return self.config().get('address', '')

    # ---- DHCP ------------------------------------------------------------------
    def dhcp_checks(self):
        c = self.config()
        log = self.dnsmasq_log()
        ip = c.get('address', '')
        self.record('NW-2 DHCP', 'lease from dnsmasq: address in the scope, option 1 mask 255.255.255.0, option 3 router '
                    '10.78.0.254, option 51 lease 120 s (RFC 2131 3.1, RFC 2132 3.3/3.5/9.2)',
                    ip.startswith('10.78.0.1') and c.get('mask') == '255.255.255.0' and c.get('gateway') == '10.78.0.254'
                    and c.get('lease') == '120', str(c))
        self.record('NW-2 DHCP', 'option 6: both DNS servers in order (%s, %s) (RFC 2132 3.8; Resource Kit: up to three, '
                    'asked in order)' % (SRV, DNS2), c.get('dns', '').startswith('%s,%s' % (SRV, DNS2)), str(c))
        requested = ' '.join(re.findall(r'requested options: (.*)', log))
        self.record('NW-2 DHCP', 'parameter request list carries 1, 3, 6, 15, 44, 46, 47 (KB 121005 client options)',
                    all(('%d:' % n) in requested for n in (1, 3, 6, 15, 44, 46, 47)), requested)
        self.record('NW-2 DHCP', 'option 15 domain name %s becomes the DNS suffix of short names (RFC 2132 3.17; '
                    'Resource Kit "To set the DNS domain name")' % DOMAIN, c.get('search') == DOMAIN, str(c))
        self.record('NW-13 DHCP', 'options 44 (two WINS servers) and 46 (node type 8, h-node) reach the NetBIOS engine '
                    'policy (RFC 2132 8.5/8.7)', c.get('dhcp_wins', '').startswith('2:%s,10.78.0.5' % WINS)
                    and c.get('dhcp_node') == '8' and c.get('policy_node') == '8', str(c))
        leases = (self.work / 'dnsmasq/leases').read_text() if (self.work / 'dnsmasq/leases').exists() else ''
        self.record('NW-2 DHCP', 'option 12 host name %s registered with the lease (dnsmasq lease file)' % HOSTNAME,
                    (MAC + ' ' + ip + ' ' + HOSTNAME) in leases, leases)
        self.lease_started = time.time()

    def renew_checks(self):
        """T1 renewal (RFC 2131 4.4.5), explicit Renew/Release (WinIPCfg)."""
        ip = self.leased_ip()
        acks = lambda: len(re.findall(r'DHCPACK\(\w+\) %s ' % re.escape(ip), self.dnsmasq_log()))
        requests = lambda: len(re.findall(r'DHCPREQUEST\(\w+\) %s ' % re.escape(ip), self.dnsmasq_log()))
        deadline = self.lease_started + 150
        before = acks()
        while acks() < 2 and time.time() < deadline:
            time.sleep(1)
        c = self.config()
        self.record('NW-4 DHCP', 'T1 renewal: dnsmasq T1 60 s (option 58); lwIP renews with DHCPREQUEST for %s and the ACK '
                    'restarts the lease (RFC 2131 4.4.5)' % ip, acks() >= 2 and requests() >= 2 and c.get('address') == ip
                    and int(c.get('remaining', '0') or 0) > 60, 'acks=%d requests=%d %s' % (acks(), requests(), c))
        before = acks()
        ok, out = self.e.cmd('renew')
        time.sleep(1.5)
        self.record('NW-4 WinIPCfg', 'Renew: DHCPREQUEST/ACK for the same address at once', ok and acks() == before + 1
                    and self.leased_ip() == ip, out + ' acks=%d' % acks())
        ok, out = self.e.cmd('release')
        released = False
        for _ in range(50):
            if re.search(r'DHCPRELEASE\(\w+\) %s ' % re.escape(ip), self.dnsmasq_log()):
                released = True
                break
            time.sleep(0.1)
        time.sleep(0.5)
        leases = (self.work / 'dnsmasq/leases').read_text()
        c = self.config()
        self.record('NW-4 WinIPCfg', 'Release: DHCPRELEASE reaches dnsmasq, the lease file drops the address, the adapter has '
                    'no address, DNS suffix and DHCP WINS servers (RFC 2131 4.4.6)', ok and released and ip not in leases
                    and c.get('address') == '0.0.0.0' and c.get('search') == '-' and c.get('dhcp_wins', '').startswith('0:'),
                    out + leases + str(c))
        ok, out = self.e.cmd('renew')
        ok2, out2 = self.e.cmd('wait-lease 15000', 20)
        self.record('NW-4 WinIPCfg', 'Renew after Release acquires a lease again (DISCOVER/OFFER/REQUEST/ACK)',
                    ok and ok2 and self.leased_ip().startswith('10.78.0.1'), out + out2)

    # ---- DNS ---------------------------------------------------------------------
    def resolve(self, name, kind='resolve', timeout=60):
        ok, out = self.e.cmd('%s %s' % (kind, name), timeout)
        return self.e.field(out, kind.upper()), out

    def ws(self, cmd, arg, timeout=90):
        ok, out = self.e.cmd('%s %s' % (cmd, arg), timeout)
        tag = {'ws-name': 'WSNAME', 'ws-addr': 'WSADDR', 'ws-ai': 'WSAI', 'ws-ni': 'WSNI', 'ws-host': 'WSHOST'}[cmd]
        return self.e.field(out, tag), out

    def dns_checks(self):
        self.counters()
        r, out = self.resolve('alpha.' + DOMAIN)
        c = self.counters()
        self.record('NW-2 DNS', 'A record: alpha.%s -> 10.78.0.61 from the first server only (RFC 1035 3.4.1)' % DOMAIN,
                    r.get('status') == '0' and r.get('address') == '10.78.0.61' and c.get('dns_1') == '1' and 'dns_3' not in c,
                    out + str(c))
        r, out = self.resolve('www.' + DOMAIN)
        self.record('NW-2 DNS', 'CNAME: www.%s (alias of alpha) -> 10.78.0.61 (RFC 1034 3.6.2)' % DOMAIN,
                    r.get('status') == '0' and r.get('address') == '10.78.0.61', out)
        r, out = self.resolve('alpha')
        self.record('NW-2 DNS', 'short name: alpha + DHCP domain -> alpha.%s 10.78.0.61 (Resource Kit: the domain name is '
                    'appended to short names)' % DOMAIN, r.get('status') == '0' and r.get('address') == '10.78.0.61'
                    and 'query[A] alpha.%s' % DOMAIN in self.dnsmasq_log(), out)
        self.counters()
        r, out = self.resolve('nothere.ciuki.test')
        c = self.counters()
        self.record('NW-2 DNS', 'Name Error (NXDOMAIN) from the first server: status 1 "not found", the second server is '
                    'not asked (Resource Kit "Using DNS for Name Resolution"; Win95 RK; KB 216249; RFC 1035 4.1.1)',
                    r.get('status') == '1' and 'dns_3' not in c, out + str(c))
        r, out = self.resolve('nxprimary.ciuki.test')
        c = self.counters()
        self.record('NW-2 DNS', 'a name only the second server knows: the first server\'s Name Error ends the lookup '
                    '(no failover on a negative answer)', r.get('status') == '1' and 'dns_3' not in c, out + str(c))
        r, out = self.resolve('alpha.' + DOMAIN, 'resolveq')
        self.record('NW-7 Winsock', 'asynchronous resolver (v2 START/POLL, WSAAsyncGetHostByName path): alpha -> 10.78.0.61',
                    r.get('status') == '0' and r.get('address') == '10.78.0.61', out)
        # Winsock results.
        self.counters()
        h, out = self.ws('ws-name', 'alpha.' + DOMAIN)
        self.record('NW-7 Winsock', 'gethostbyname(alpha.%s): h_name = the FQDN, address 10.78.0.61' % DOMAIN,
                    h.get('ok') == '1' and h.get('name') == 'alpha.' + DOMAIN and h.get('addresses') == '10.78.0.61', out)
        h, out = self.ws('ws-name', 'www.' + DOMAIN)
        self.record('NW-7 Winsock', 'gethostbyname(www.%s) through a CNAME: address 10.78.0.61' % DOMAIN,
                    h.get('ok') == '1' and h.get('addresses') == '10.78.0.61', out)
        self.record('NW-7 Winsock', 'gethostbyname through a CNAME: h_name is the queried alias, not the canonical name, '
                    'and h_aliases is empty (Windows: h_name is the official name; lwIP returns only the address)',
                    h.get('ok') == '1' and h.get('name') == 'www.' + DOMAIN, out, gap=True)
        h, out = self.ws('ws-name', 'alpha')
        self.record('NW-7 Winsock', 'gethostbyname(alpha) through the DHCP suffix: address 10.78.0.61',
                    h.get('ok') == '1' and h.get('addresses') == '10.78.0.61', out)
        self.record('NW-7 Winsock', 'gethostbyname(alpha) through the suffix: h_name stays "alpha", not the FQDN that '
                    'answered (the kernel resolver does not return the queried name)', h.get('ok') == '1' and
                    h.get('name') == 'alpha', out, gap=True)
        h, out = self.ws('ws-name', 'nothere.ciuki.test')
        self.record('NW-7 Winsock', 'gethostbyname of an unknown name: WSAHOST_NOT_FOUND (11001) after DNS and NetBIOS',
                    h.get('ok') == '0' and h.get('error') == '11001', out)
        a, out = self.ws('ws-ai', 'alpha.' + DOMAIN)
        self.record('NW-7 Winsock', 'getaddrinfo(alpha.%s, "80"): 10.78.0.61 port 80' % DOMAIN,
                    a.get('result') == '0' and a.get('addresses') == '10.78.0.61:80', out)
        a, out = self.ws('ws-ai', 'nothere.ciuki.test')
        self.record('NW-7 Winsock', 'getaddrinfo of an unknown name: EAI_NONAME = WSAHOST_NOT_FOUND (11001)',
                    a.get('result') == '11001', out)
        h, out = self.ws('ws-addr', '10.78.0.61')
        self.record('NW-7 Winsock', 'gethostbyaddr(10.78.0.61): PTR 61.0.78.10.in-addr.arpa -> alpha.%s (RFC 1035 3.5)' % DOMAIN,
                    h.get('ok') == '1' and h.get('name') == 'alpha.' + DOMAIN, out)
        n, out = self.ws('ws-ni', '10.78.0.61')
        self.record('NW-7 Winsock', 'getnameinfo(10.78.0.61:80): host alpha.%s, service http' % DOMAIN,
                    n.get('result') == '0' and n.get('host') == 'alpha.' + DOMAIN and n.get('service') == 'http', out)
        self.counters()
        h, out = self.ws('ws-addr', '10.78.0.77')
        c = self.counters()
        self.record('NW-7 Winsock', 'gethostbyaddr(10.78.0.77): the first server\'s Name Error ends the lookup although the '
                    'second server has a PTR; fails with %s (WSANO_DATA 11004), one query, server 2 not asked' % h.get('error'),
                    h.get('ok') == '0' and h.get('error') == '11004' and c.get('dns_1') == '1' and 'dns_3' not in c,
                    out + str(c))
        # HOSTS and the local host name come before DNS (KB 172218).
        self.counters()
        h, out = self.ws('ws-name', 'beta.ciuki.test')
        c = self.counters()
        self.record('NW-6 HOSTS', 'HOSTS before DNS: beta.ciuki.test -> 10.78.0.88 from HOSTS (DNS has 10.78.0.62), no DNS '
                    'query (KB 172218 order: local name, HOSTS, DNS, NetBIOS)', h.get('addresses') == '10.78.0.88'
                    and not any(k.startswith('dns_') for k in c), out + str(c))
        h, out = self.ws('ws-name', 'betaalias')
        self.record('NW-6 HOSTS', 'HOSTS alias: h_name is the first name after the address (beta.ciuki.test; Microsoft '
                    'Learn hostent)', h.get('addresses') == '10.78.0.88' and h.get('name') == 'beta.ciuki.test', out)
        ip = self.leased_ip()
        self.counters()
        h, out = self.ws('ws-name', HOSTNAME.lower())
        c = self.counters()
        self.record('NW-7 Winsock', 'own host name first: gethostbyname(%s) -> %s without DNS or NetBIOS traffic (KB 172218 '
                    'step 1)' % (HOSTNAME.lower(), ip), h.get('addresses') == ip and not any(
                        k.startswith('dns_') or (k.startswith('nbns_') and k != 'nbns_broadcast') for k in c)
                    and c.get('nbns_broadcast') == '0', out + str(c))
        h, out = self.ws('ws-name', '%s.%s' % (HOSTNAME, DOMAIN))
        self.record('NW-7 Winsock', 'own FQDN (host name + DHCP domain) is the local name too',
                    h.get('addresses') == ip, out)
        h, out = self.ws('ws-host', '')
        self.record('NW-7 Winsock', 'gethostname: the configured host name %s (Microsoft Learn gethostname)' % HOSTNAME,
                    h.get('result') == '0' and h.get('name') == HOSTNAME, out)

    def static_dns_checks(self):
        """Static configuration: several DNS servers, failover on silence."""
        ok, out = self.e.cmd('static 10.78.0.20 255.255.255.0 10.78.0.254 %s,%s,0.0.0.0 %s' % (SRV, DNS2, DOMAIN))
        c = self.config()
        self.record('NW-2 static', 'static address, mask, gateway, DNS list and domain applied (Network applet, no DHCP)',
                    ok and c.get('address') == '10.78.0.20' and c.get('dns', '').startswith('%s,%s' % (SRV, DNS2))
                    and c.get('search') == DOMAIN and c.get('dhcp') == '0', out + str(c))
        r, out = self.resolve('alpha')
        self.record('NW-2 static', 'short name with the configured domain: alpha -> alpha.%s 10.78.0.61' % DOMAIN,
                    r.get('status') == '0' and r.get('address') == '10.78.0.61', out)
        ok, out = self.e.cmd('static 10.78.0.20 255.255.255.0 10.78.0.254 %s,%s,0.0.0.0 %s' % (DEAD1, DNS2, DOMAIN))
        self.counters()
        r, out = self.resolve('secondonly.ciuki.test', timeout=60)
        c = self.counters()
        # A silent server on the LAN never answers ARP: its queries stay in
        # lwIP's ARP queue, so the evidence is the time and the answer.
        self.record('NW-2 DNS', 'first server silent: after its retries the second server answers (secondonly -> 10.78.0.63); '
                    'elapsed %s ms; Resource Kit: "If no response is received, Windows 98 goes to the second server"' %
                    r.get('elapsed_ms'), r.get('status') == '0' and r.get('address') == '10.78.0.63' and c.get('dns_3') == '1'
                    and 5500 <= int(r.get('elapsed_ms', '0') or 0) <= 9000, out + str(c))
        ok, out = self.e.cmd('static 10.78.0.20 255.255.255.0 10.78.0.254 %s,%s,%s %s' % (DEAD1, DEAD2, DNS2, DOMAIN))
        self.counters()
        r, out = self.resolve('secondonly.ciuki.test', timeout=60)
        c = self.counters()
        self.record('NW-2 DNS', 'first and second servers silent: the third server answers (elapsed %s ms)' %
                    r.get('elapsed_ms'), r.get('status') == '0' and r.get('address') == '10.78.0.63' and c.get('dns_3') == '1'
                    and 13000 <= int(r.get('elapsed_ms', '0') or 0) <= 16000, out + str(c))
        ok, out = self.e.cmd('static 10.78.0.20 255.255.255.0 10.78.0.254 %s,%s,0.0.0.0 %s' % (DEAD1, DEAD2, DOMAIN))
        r, out = self.resolve('secondonly.ciuki.test', timeout=60)
        self.record('NW-2 DNS', 'no server answers: status 2 "try again" after every server\'s retries (elapsed %s ms)' %
                    r.get('elapsed_ms'), r.get('status') == '2' and 13000 <= int(r.get('elapsed_ms', '0') or 0) <= 16000, out)
        h, out = self.ws('ws-name', 'secondonly.ciuki.test', 120)
        self.record('NW-7 Winsock', 'gethostbyname with every DNS server silent: WSATRY_AGAIN (11002)',
                    h.get('ok') == '0' and h.get('error') == '11002', out)

    # ---- NetBIOS -------------------------------------------------------------------
    def nb(self, name, suffix='20', timeout=30):
        ok, out = self.e.cmd('nb %s %s' % (name, suffix), timeout)
        return self.e.field(out, 'NB'), out

    def set_node(self, node, wins=(WINS, '10.78.0.5')):
        """Restart the DHCP server with this option 46 (None: absent) and renew."""
        self.start_dhcp(node=node, wins=wins)
        ok, out = self.e.cmd('renew')
        time.sleep(3)   # the engine reads its configuration every 2 s
        self.e.cmd('nb-preload -')
        self.counters()
        return self.config()

    def node_checks(self):
        # The engine reads the lease's WINS servers and node type every 2 s
        # (netbios_runtime.c tick_core): the Release/Renew above just ended.
        time.sleep(3)
        self.e.cmd('nb-preload -')
        self.counters()
        own = self.leased_ip()
        c = self.config()
        n, out = self.nb('DUALNAME')
        k = self.counters()
        self.record('NW-13 h-node', 'DUALNAME<20> from WINS (10.78.0.71), WINS asked first, no broadcast (KB 119493: h-node '
                    'tries the WINS server, then broadcast)', c.get('policy_node') == '8' and n.get('retcode') == '0x00'
                    and n.get('addresses') == '10.78.0.71' and k.get('nbns_2') == '1' and k.get('nbns_broadcast') == '0',
                    out + str(k))
        n, out = self.nb('DUALNAME')
        k = self.counters()
        self.record('NW-13 cache', 'the answer is in the name cache: the second query sends nothing (KB 119493 step 2)',
                    n.get('addresses') == '10.78.0.71' and 'nbns_2' not in k and k.get('nbns_broadcast') == '0', out + str(k))
        n, out = self.nb('BCASTONLY')
        k = self.counters()
        self.record('NW-13 h-node', 'BCASTONLY<20>: WINS negative answer, then broadcast -> %s' % BCAST_NODE,
                    n.get('addresses') == BCAST_NODE and k.get('nbns_2') == '1' and k.get('nbns_broadcast') == '1',
                    out + str(k))
        n, out = self.nb('NOWHERE')
        k = self.counters()
        self.record('NW-13 h-node', 'unknown name: WINS (negative), three broadcasts at 750 ms, then failure '
                    '(BcastNameQueryCount 3, BcastQueryTimeout 750)', n.get('retcode') not in ('0x00', None)
                    and k.get('nbns_broadcast') == '3' and 2000 <= int(n.get('elapsed_ms', '0') or 0) <= 3500, out + str(k))
        # Registration with WINS and node status.
        ok, out = self.e.cmd('nb-add CIUKIAPP 03', 30)
        code, look = self.nmblookup('bc', '-U %s --recursion "CIUKIAPP#03"' % WINS)
        self.record('NW-13 WINS', 'NCB ADDNAME CIUKIAPP<03> registers with the WINS server: nmbd answers %s for it' % own,
                    ok and code == 0 and own + ' CIUKIAPP<03>' in look, out + look)
        ok, out = self.e.cmd('nb-astat BCASTONLY', 30)
        a = self.e.field(out, 'NBASTAT')
        self.record('NW-13 status', 'NCB ASTAT of BCASTONLY: node status (RFC 1002 4.2.17/18) from nmbd lists DUALNAME<00>, '
                    'BCASTONLY<20> and the CIUKINET<00> group', a.get('retcode') == '0x00' and 'DUALNAME<00>' in out and
                    'BCASTONLY<20>' in out and 'CIUKINET<00>G' in out, out)
        # Other node types from DHCP option 46.
        c = self.set_node(4)
        n, out = self.nb('DUALNAME')
        k = self.counters()
        self.record('NW-13 m-node', 'option 46 = 4 (m-node): DUALNAME<20> by broadcast first (%s), WINS not asked (KB 119493: '
                    'first b-node, then p-node)' % BCAST_NODE, c.get('policy_node') == '4' and n.get('addresses') == BCAST_NODE
                    and k.get('nbns_broadcast') == '1' and 'nbns_2' not in k, out + str(k) + str(c))
        n, out = self.nb('WINSONLY')
        k = self.counters()
        self.record('NW-13 m-node', 'WINSONLY<20>: three broadcasts unanswered, then WINS -> 10.78.0.72',
                    n.get('addresses') == '10.78.0.72' and k.get('nbns_broadcast') == '3' and k.get('nbns_2') == '1', out + str(k))
        c = self.set_node(2)
        n, out = self.nb('BCASTONLY')
        k = self.counters()
        self.record('NW-13 p-node', 'option 46 = 2 (p-node): BCASTONLY<20> asked of WINS only, never broadcast, unresolved '
                    '(RFC 1001 10.2)', c.get('policy_node') == '2' and n.get('retcode') not in ('0x00', None) and
                    k.get('nbns_broadcast') == '0' and k.get('nbns_2') == '1', out + str(k))
        n, out = self.nb('DUALNAME')
        self.record('NW-13 p-node', 'DUALNAME<20> from WINS (10.78.0.71)', n.get('addresses') == '10.78.0.71', out)
        c = self.set_node(1)
        n, out = self.nb('WINSONLY')
        k = self.counters()
        self.record('NW-13 b-node', 'option 46 = 1 (b-node): WINSONLY<20> broadcast only, WINS never asked, unresolved',
                    c.get('policy_node') == '1' and n.get('retcode') not in ('0x00', None) and 'nbns_2' not in k and
                    k.get('nbns_broadcast') == '3', out + str(k))
        n, out = self.nb('DUALNAME')
        self.record('NW-13 b-node', 'DUALNAME<20> by broadcast (%s)' % BCAST_NODE, n.get('addresses') == BCAST_NODE, out)
        c = self.set_node(None)
        self.record('NW-13 policy', 'WINS from DHCP without option 46: m-node (Resource Kit "Changing TCP/IP Node Types": '
                    'DHCP sets WINS -> NodeType 4)', c.get('policy_node') == '4' and c.get('dhcp_node') == '0', str(c))
        self.record('NW-13 policy', 'the same Resource Kit chapter also states "if WINS servers are specified and NodeType is '
                    'not, the default is 8 (h-node)" (MSTCP NodeType); CiukiOS follows the node-type table for DHCP WINS',
                    True, str(c), gap=True)
        self.e.cmd('wins 1 %s' % WINS)
        time.sleep(3)
        c = self.config()
        self.record('NW-13 policy', 'WINS set manually: h-node (NodeType 8)', c.get('policy_node') == '8', str(c))
        self.e.cmd('wins 2')
        time.sleep(3)
        c = self.config()
        self.record('NW-13 policy', 'WINS disabled: b-node (NodeType 1)', c.get('policy_node') == '1', str(c))
        self.e.cmd('wins 0')
        c = self.set_node(8)

    def lmhosts_checks(self):
        ok, out = self.e.cmd('nb-preload /system/settings/LMHOSTS')
        p = self.e.field(out, 'PRELOAD')
        self.counters()
        n, out2 = self.nb('DUALNAME')
        k = self.counters()
        self.record('NW-6 LMHOSTS', '#PRE: DUALNAME is answered from the preloaded cache (10.78.0.98) before WINS, nothing '
                    'sent (Resource Kit App. F: "#PRE entries ... are looked up and cached prior to WINS lookup")',
                    ok and p.get('records') == '5' and n.get('addresses') == '10.78.0.98' and 'nbns_2' not in k
                    and k.get('nbns_broadcast') == '0', out + out2 + str(k))
        n, out = self.nb('CIUKIDOM', '1c')
        self.record('NW-6 LMHOSTS', '#DOM:CIUKIDOM with #PRE: CIUKIDOM<1C> group record (10.78.0.99)',
                    n.get('addresses') == '10.78.0.99', out)
        self.e.cmd('nb-preload -')
        self.counters()
        h, out = self.ws('ws-name', 'LMONLY')
        k = self.counters()
        self.record('NW-6 LMHOSTS', 'LMHOSTS after WINS and broadcast: gethostbyname(LMONLY) -> 10.78.0.91 after DNS '
                    'NXDOMAIN, WINS negative, three broadcasts (KB 119493 h-node order)', h.get('addresses') == '10.78.0.91'
                    and k.get('nbns_2') == '1' and k.get('nbns_broadcast') == '3', out + str(k))
        h, out = self.ws('ws-name', 'INCNAME')
        self.record('NW-6 LMHOSTS', '#INCLUDE C:\\SYSTEM\\SETTINGS\\LMHOSTS.INC is followed: INCNAME -> 10.78.0.92',
                    h.get('addresses') == '10.78.0.92', out)
        h, out = self.ws('ws-name', 'ALTNAME')
        self.record('NW-6 LMHOSTS', '#BEGIN_ALTERNATE: the missing first include is skipped, D:\\SHARED\\ALT.INC answers '
                    'ALTNAME -> 10.78.0.93', h.get('addresses') == '10.78.0.93', out)
        h, out = self.ws('ws-name', 'NEVERNAME')
        self.record('NW-6 LMHOSTS', '#BEGIN_ALTERNATE: after one successful include the group is done (NEVERNAME unresolved)',
                    h.get('ok') == '0', out)
        self.record('NW-6 LMHOSTS', '#INCLUDE of a UNC path (\\\\server\\share\\lmhosts) needs the redirector, not linked '
                    'in this endpoint; covered by the fx-bc-net7 host fixtures', True, '', gap=True)

    def cache_expiry_checks(self):
        """CacheTimeout 360,000 ms: a long lease keeps the address while the
        monotonic clock is advanced."""
        self.start_dhcp(node=8, lease='1h')
        self.e.cmd('renew')
        time.sleep(3)
        self.e.cmd('nb-preload -')
        self.nb('WINSONLY')
        self.counters()
        self.e.cmd('clock 359000')
        n, out = self.nb('WINSONLY')
        k = self.counters()
        self.record('NW-13 cache', 'WINSONLY still cached 359 s later: no query (CacheTimeout default 360,000 ms, Resource '
                    'Kit ch. 31)', n.get('addresses') == '10.78.0.72' and 'nbns_2' not in k, out + str(k))
        self.e.cmd('clock 2000')
        n, out = self.nb('WINSONLY')
        k = self.counters()
        self.record('NW-13 cache', 'after 361 s the cached name has expired: WINS is asked again',
                    n.get('addresses') == '10.78.0.72' and k.get('nbns_2') == '1', out + str(k))

    def limits(self):
        self.record('NW-13 engine', 'the NetBIOS engine reads the lease\'s WINS servers and node type every 2 s: a name query '
                    'in the first 2 s after Release/Renew still uses the previous settings (observed in round 1 of this '
                    'harness; Windows 98 NetBT is told by the DHCP client)', True, '', gap=True)
        self.record('NW-6 #DOM', 'domain logon (#DOM Logon service, logon script, domain browse) has no domain controller to '
                    'qualify against: recorded limit (owner decision, fx-gap61 round 4)', True, '', gap=True)
        self.record('NW-2 DNS', 'server failures other than Name Error (SERVFAIL, REFUSED) move to the next server '
                    '(lwIP); no Windows 98 source states that case and dnsmasq here gives no SERVFAIL: not witnessed',
                    True, '', gap=True)
        self.record('NW-6 Domain Suffix Search Order', 'the Resource Kit list of up to five suffixes has no CiukiOS setting: '
                    'only the domain (configured or DHCP option 15) is appended; decision needed (ABI field)', True, '',
                    gap=True)

    def main(self):
        try:
            self.topology()
            if self.peers() and self.endpoint():
                self.dhcp_checks()
                self.dns_checks()
                self.renew_checks()
                self.node_checks()
                self.lmhosts_checks()
                self.static_dns_checks()
                self.e.cmd('dhcp')
                self.e.cmd('wait-lease 15000', 20)
                self.cache_expiry_checks()
                self.limits()
        except Exception as error:  # recorded, never hidden
            import traceback
            self.record('harness', 'exception', False, traceback.format_exc() + repr(error))
        finally:
            if hasattr(self, 'e'):
                self.e.close()
                log = ''.join(self.e.lines)
                self.record('harness', 'CiukiOS endpoint exits cleanly under ASan/UBSan',
                            self.e.p.returncode == 0 and 'ERROR: AddressSanitizer' not in log and 'runtime error' not in log,
                            log)
            for p in self.procs[:]:
                self.stop(p)
            for h in self.holders.values():
                h.kill()
            (self.work / 'results.json').write_text(json.dumps(self.results, indent=1))
        return 0 if all(r['ok'] or r.get('gap') for r in self.results) else 1


class ResolverQualification(unittest.TestCase):
    def test_independent_peers(self):
        tool = nmbd_tool()
        if not tool:
            raise unittest.SkipTest('no Samba nmbd (host, CIUKI_SAMBA_ROOT or ' + str(PACKAGE) + ')')
        for name in ('dnsmasq', 'nmblookup', 'unshare', 'nsenter', 'ip', 'ss', 'clang'):
            if not shutil.which(name):
                raise unittest.SkipTest(name + ' not available')
        if not os.access('/dev/net/tun', os.R_OK | os.W_OK):
            raise unittest.SkipTest('/dev/net/tun not available')
        namespace = ['unshare', '--map-root-user', '--map-auto', '--setgroups', 'allow', '-nm', '--propagation', 'private']
        probe = subprocess.run(namespace + ['sh', '-c', 'ip link set lo up'], capture_output=True, text=True)
        if probe.returncode:
            raise unittest.SkipTest('no unprivileged user/mount/network namespace: ' + probe.stderr.strip())
        sys.path.insert(0, str(ROOT / 'tests/host/lwip'))
        import resolvqual_build
        resolvqual_build.build()
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='run-', dir=OUT) as work:
            command = namespace + ['nice', '-n', '19', sys.executable, '-I', str(Path(__file__).resolve()),
                                   '--inside', work, json.dumps(tool)]
            print('COMMAND:', ' '.join(command), flush=True)
            result = subprocess.run(command, capture_output=True, text=True, timeout=1500, stdin=subprocess.DEVNULL)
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

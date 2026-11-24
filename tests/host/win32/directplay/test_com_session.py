"""Actual IDirectPlay4 COM sessions between fixture processes, under host Wine.

The authored lan2-directplay.exe (tests/win32/lan) runs as the host and the
joining peers, one process each as on the lan-t23 guests, against the cached
upper build's dplayx.dll and dpwsockx.dll. lan2-departure.exe adds a peer
that leaves by Close, DestroyPlayer or a killed process ([MC-DPL4CS]
3.1.5.14): the remaining peers must keep chatting and see the system
messages, and the 3-player fixture case must still pass around it. Host
Wine is only the Win32 runtime: its own dpwsockx cannot host a session. All processes share one
isolated user and network namespace (loopback plus a dummy link), so the
enumeration broadcast never leaves this machine. Linux has no AF_IPX, so the
IPX provider is covered by provider_test.c and the guest cases only.

Skips without wine, unprivileged user namespaces, the pinned Wine headers or
a cached upper build of the current DirectPlay patches. No QEMU, no image.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from scripts.win32 import wine_upper

ROOT = Path(__file__).resolve().parents[4]
# A candidate set (wine_upper.build output) can be named before it is recorded.
UPPER = Path(os.environ.get('CIUKI_DPLAY_UPPER', ROOT / 'build/win32/upper'))
PASS = 'PASS LAN2 DirectPlay COM enumerate/open/player/guaranteed chat/close'
DEPARTURE = 'PASS LAN2 DirectPlay departure: peer removed, system messages, chat continues'
FIXTURE = 'lan2-directplay.exe'
PROBE = 'lan2-departure.exe'
# Wine marks its PE builds "Wine builtin DLL" at offset 0x40 of the DOS stub;
# host Wine would then refuse them as native DLLs and load its own builtin.
MARKER = b'Wine builtin DLL'
NETWORK = ('ip link set lo up && ip link add d0 type dummy && ip addr add 10.77.0.1/24 dev d0 '
           '&& ip link set d0 up && ip route add default dev d0')


def cached_directplay():
    """The cached PEs, if they were built with the current DirectPlay patches."""
    try:
        built = json.loads((UPPER / 'build.json').read_text())
    except (OSError, ValueError):
        return None, 'no cached upper build (make build-full)'
    for name in wine_upper.PATCHES:
        if 'directplay' in name and built.get('patches', {}).get(name) != wine_upper.sha(
                ROOT / 'third_party/wine/patches' / name):
            return None, 'cached upper build predates ' + name
    pes = {}
    for name in ('dplayx.dll', 'dpwsockx.dll'):
        path = UPPER / 'pe' / name
        if not path.is_file() or wine_upper.sha(path) != built['dlls'][name]['sha256']:
            return None, 'cached ' + name + ' missing or changed'
        pes[name] = path
    return pes, None


class DirectPlayComSession(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shutil.which('wine') or not shutil.which('unshare') or not shutil.which('ip'):
            raise unittest.SkipTest('host wine, unshare or ip not available')
        probe = subprocess.run(['unshare', '-rn', 'sh', '-c', NETWORK], capture_output=True, text=True)
        if probe.returncode:
            raise unittest.SkipTest('no unprivileged user/network namespace: ' + probe.stderr.strip())
        if not (ROOT / 'build/external/wine-10.0/include/dplay.h').is_file():
            raise unittest.SkipTest('pinned Wine source not staged')
        pes, reason = cached_directplay()
        if not pes:
            raise unittest.SkipTest(reason)
        parent = ROOT / 'build/host/win32/directplay'
        parent.mkdir(parents=True, exist_ok=True)
        # A Wine prefix is several hundred MiB: keep it out of the /tmp tmpfs.
        cls.temp = tempfile.TemporaryDirectory(dir=parent)
        cls.directory = Path(cls.temp.name)
        spec = importlib.util.spec_from_file_location('lan_build', ROOT / 'tests/win32/lan/build.py')
        lan_build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(lan_build)
        lan_build.main(('directplay', 'departure'), cls.directory / 'pe')
        cls.app = cls.directory / 'app'
        cls.app.mkdir()
        for name in (FIXTURE, PROBE):
            shutil.copyfile(cls.directory / 'pe' / name, cls.app / name)
        for name, path in pes.items():
            data = bytearray(path.read_bytes())
            if data[0x40:0x40 + len(MARKER)] == MARKER:
                data[0x40:0x40 + len(MARKER)] = bytes(len(MARKER))
            (cls.app / name).write_bytes(bytes(data))
        cls.env = dict(os.environ, WINEPREFIX=str(cls.directory / 'prefix'), WINEDEBUG='-all',
                       DISPLAY='', WAYLAND_DISPLAY='',
                       WINEDLLOVERRIDES='mscoree,mshtml=;winemenubuilder.exe=d;dplayx,dpwsockx=n')
        boot = subprocess.run(['unshare', '-rn', 'sh', '-c', 'wineboot -i; wineserver -w'], env=cls.env,
                              capture_output=True, text=True, timeout=600)
        if boot.returncode:
            cls.temp.cleanup()
            raise unittest.SkipTest('wineboot failed: ' + boot.stderr[-400:])

    @classmethod
    def tearDownClass(cls):
        subprocess.run(['wineserver', '-k'], env=cls.env, capture_output=True)
        cls.temp.cleanup()

    def run_peers(self, label, peers):
        """Each peer: (role, program, arguments, start second, exit code or
        None, PASS line or None, seconds before SIGKILL or None). One process
        per peer, all in one isolated network namespace."""
        transcript = self.directory / label
        transcript.mkdir()
        script = [NETWORK, f'cd "{self.app}"']
        clock = 0
        for index, (role, program, arguments, at, code, text, kill) in enumerate(peers):
            if at > clock:
                script.append(f'sleep {at - clock}')
                clock = at
            script.append(f'(timeout 150 wine {program} {arguments} > "{transcript}/{index}.out" '
                          f'2>/dev/null; echo $? > "{transcript}/{index}.exit") &')
            if kill:
                # `wine X.exe` runs X in a process of its own (start.exe /exec)
                # whose command line is the Windows one, Z:\...\X.exe: SIGKILL
                # that process. The backslash and the bracket keep the pattern
                # from matching this script's own command line.
                pattern = '\\\\' + (program[:-5] + '[' + program[-5] + ']' + program[-4:] + ' '
                                     + arguments).replace('.', '\\.')
                script.append(f"(sleep {kill}; pkill -KILL -f '{pattern}') &")
        script += ['wait', 'wineserver -k 2>/dev/null; true']
        subprocess.run(['nice', '-n', '19', 'unshare', '-rn', 'sh', '-c', '\n'.join(script)], env=self.env,
                       capture_output=True, text=True, timeout=300)
        for index, (role, program, arguments, at, code, text, kill) in enumerate(peers):
            output = (transcript / f'{index}.out').read_text(errors='replace')
            status = (transcript / f'{index}.exit').read_text().strip()
            print(f'{label} {role}: exit={status} {output.strip()!r}')
            if code is not None:
                self.assertEqual(status, str(code), f'{role}: {output}')
            self.assertNotIn('FAIL', output, role)
            if text:
                self.assertIn(text, output, role)

    def session(self, peers, stagger):
        """Host first, then each joining peer `stagger` seconds apart."""
        extra = ' --peers=3' if peers == 3 else ''
        self.run_peers(f'session-{peers}', [
            ('host' if not index else f'join{index}', FIXTURE,
             ('host' if not index else 'join') + ' tcp' + extra,
             0 if not index else 2 + (index - 1) * stagger, 0, PASS, None) for index in range(peers)])

    def departure(self, leave, code):
        """Host (the group "team" holds its player and the leaver's), the
        leaver, then a staying peer that learns the group from the join; the
        leaver leaves once the stayer's player exists."""
        self.run_peers(f'departure-{leave}', [
            ('host', PROBE, 'host tcp --group --expect-group', 0, 0, DEPARTURE, None),
            ('leaver', PROBE, f'join tcp --leave={leave}', 2, code, None, None),
            ('stayer', PROBE, 'join tcp --expect-group', 6, 0, DEPARTURE, None)])

    def fixture_with_departure(self, leave):
        """The 3-player lan-t23 fixture case with a fourth, silent peer that
        joins and leaves while the fixture peers still chat to everyone."""
        if leave == 'kill':
            intruder = ('intruder', PROBE, 'join tcp --silent', 3, None, None, 7)
        else:
            intruder = ('intruder', PROBE, f'join tcp --silent --leave={leave} --hold=3000', 3, 0, None, None)
        self.run_peers(f'fixture-{leave}', [
            ('host', FIXTURE, 'host tcp --peers=3', 0, 0, PASS, None),
            ('join1', FIXTURE, 'join tcp --peers=3', 2, 0, PASS, None),
            intruder,
            ('join2', FIXTURE, 'join tcp --peers=3', 13, 0, PASS, None)])

    def test_host_and_joining_peer(self):
        """Enumerate, join a CiukiOS-built host, players, guaranteed chat, close."""
        self.session(2, 0)

    def test_three_peers_with_name_table_forwarding(self):
        """The later joiner reaches an established peer through AddForward/Ack."""
        self.session(3, 4)

    def test_departure_by_close(self):
        """Close: DELETEPLAYER for the player and the system player."""
        self.departure('close', 0)

    def test_departure_by_destroy_player(self):
        """DestroyPlayer: the leaver's machine stays, its player goes."""
        self.departure('destroy', 0)

    def test_departure_by_killed_process(self):
        """The host finds the machine gone and tells the staying peer."""
        self.departure('kill', 9)

    def test_fixture_three_players_with_peer_closing(self):
        self.fixture_with_departure('close')

    def test_fixture_three_players_with_peer_killed(self):
        self.fixture_with_departure('kill')


if __name__ == '__main__':
    unittest.main()

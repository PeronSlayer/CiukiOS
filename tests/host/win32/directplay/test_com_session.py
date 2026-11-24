"""Actual IDirectPlay4 COM sessions between fixture processes, under host Wine.

The authored lan2-directplay.exe (tests/win32/lan) runs as the host and the
joining peers, one process each as on the lan-t23 guests, against the cached
upper build's dplayx.dll and dpwsockx.dll. lan2-departure.exe adds a peer
that leaves by Close, DestroyPlayer or a killed process ([MC-DPL4CS]
3.1.5.14): the remaining peers must keep chatting and see the system
messages, and the 3-player fixture case must still pass around it. A killed
peer is removed only in a DPSESSION_KEEPALIVE session; the session host's
departure migrates the host role with DPSESSION_MIGRATEHOST (a later joiner
joins through the new host) and otherwise ends the session (DPSYS_SESSIONLOST)
([MC-DPL4CS] 3.1.7.1). lan2-groups.exe checks group traffic after the join.
Host Wine is only the Win32 runtime: its own dpwsockx cannot host a session. All processes share one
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
import re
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
LEFT = 'PASS LAN2 DirectPlay departure: left the session'
KEPT = 'PASS LAN2 DirectPlay departure: abnormally ended peer kept without KEEPALIVE'
LOST = 'PASS LAN2 DirectPlay departure: session lost, sends refused'
FIXTURE = 'lan2-directplay.exe'
PROBE = 'lan2-departure.exe'
GROUPS = 'lan2-groups.exe'
GROUPS_PASS = 'PASS LAN2 DirectPlay groups: create, members, shortcuts, destroy reach every machine'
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
        lan_build.main(('directplay', 'departure', 'groups'), cls.directory / 'pe')
        cls.app = cls.directory / 'app'
        cls.app.mkdir()
        for name in (FIXTURE, PROBE, GROUPS):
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

    def run_peers(self, label, peers, limit=150):
        """Each peer: (role, program, arguments, start second, exit code or
        None, PASS line or None, seconds before SIGKILL, or ('stop', seconds
        before SIGSTOP, latest second of the SIGKILL that follows the other
        peers' exit), or None). One process per
        peer, all in one isolated network namespace, at most `limit` seconds
        each. Returns the outputs by role."""
        transcript = self.directory / label
        transcript.mkdir()
        script = [NETWORK, f'cd "{self.app}"']
        clock = 0
        for index, (role, program, arguments, at, code, text, kill) in enumerate(peers):
            if at > clock:
                script.append(f'sleep {at - clock}')
                clock = at
            script.append(f'(timeout {limit} wine {program} {arguments} > "{transcript}/{index}.out" '
                          f'2>/dev/null; echo $? > "{transcript}/{index}.exit") &')
            if kill:
                # `wine X.exe` runs X in a process of its own (start.exe /exec)
                # whose command line is the Windows one, Z:\...\X.exe: signal
                # that process. The backslash and the bracket keep the pattern
                # from matching this script's own command line.
                pattern = '\\\\' + (program[:-5] + '[' + program[-5] + ']' + program[-4:] + ' '
                                     + arguments).replace('.', '\\.')
                if isinstance(kill, tuple):
                    # SIGKILL once every other peer has exited, at the latest
                    # at kill[2] seconds.
                    others = ' && '.join(f'[ -e "{transcript}/{other}.exit" ]'
                                         for other in range(len(peers)) if other != index)
                    script.append(f"(sleep {kill[1]}; pkill -STOP -f '{pattern}'; n={kill[1]}; "
                                  f"while [ $n -lt {kill[2]} ] && ! {{ {others}; }}; do sleep 1; n=$((n+1)); done; "
                                  f"pkill -KILL -f '{pattern}') &")
                else:
                    script.append(f"(sleep {kill}; pkill -KILL -f '{pattern}') &")
        script += ['wait', 'wineserver -k 2>/dev/null; true']
        subprocess.run(['nice', '-n', '19', 'unshare', '-rn', 'sh', '-c', '\n'.join(script)], env=self.env,
                       capture_output=True, text=True, timeout=limit + 150)
        outputs = {}
        for index, (role, program, arguments, at, code, text, kill) in enumerate(peers):
            output = (transcript / f'{index}.out').read_text(errors='replace')
            status = (transcript / f'{index}.exit').read_text().strip()
            print(f'{label} {role}: exit={status} {output.strip()!r}')
            if code is not None:
                self.assertEqual(status, str(code), f'{role}: {output}')
            self.assertNotIn('FAIL', output, role)
            if text:
                self.assertIn(text, output, role)
            outputs[role] = output
        return outputs

    def session(self, peers, stagger):
        """Host first, then each joining peer `stagger` seconds apart."""
        extra = ' --peers=3' if peers == 3 else ''
        self.run_peers(f'session-{peers}', [
            ('host' if not index else f'join{index}', FIXTURE,
             ('host' if not index else 'join') + ' tcp' + extra,
             0 if not index else 2 + (index - 1) * stagger, 0, PASS, None) for index in range(peers)])

    def departure(self, leave, code, keepalive=''):
        """Host (the group "team" holds its player and the leaver's), the
        leaver, then a staying peer that learns the group from the join; the
        leaver leaves once the session has three players."""
        self.run_peers(f'departure-{leave}', [
            ('host', PROBE, 'host tcp --group --expect-group' + keepalive, 0, 0, DEPARTURE, None),
            ('leaver', PROBE, f'join tcp --leave={leave}', 2, code, LEFT if code == 0 else None, None),
            ('stayer', PROBE, 'join tcp --expect-group', 6, 0, DEPARTURE, None)])

    def host_departure(self, label, session, leave, code, expect, late=False):
        """The session host leaves (Close or killed process) once two peers
        joined; with `late` a fourth peer joins afterwards, through the new
        host. Returns the outputs."""
        wait = ' --wait-for=late' if late else ''
        # `--second` is no option: it only tells the two peers' command lines apart.
        peers = [('host', PROBE, f'host tcp{session} --leave={leave}', 0, code, LEFT if code == 0 else None, None),
                 ('stayer1', PROBE, f'join tcp --gone=host{expect}{wait}', 2, 0, None, None),
                 ('stayer2', PROBE, f'join tcp --gone=host{expect}{wait} --second', 4, 0, None, None)]
        if late:
            peers.append(('late', PROBE, 'join tcp --late --gone=none', 14, 0, DEPARTURE, None))
        return self.run_peers(label, peers)

    def migrated(self, outputs):
        """Both peers saw the host's player destroyed and kept chatting; the
        one with the lowest system player id (the first joiner) got
        DPSYS_HOST ([MC-DPL4CS] 3.1.7.1; Wine's test_host_migration). If that
        new host finishes and closes first, the role migrates again, to the
        other peer, after its player's destroy message."""
        for role in ('stayer1', 'stayer2'):
            self.assertIn(DEPARTURE, outputs[role], role)
            self.assertRegex(outputs[role], r'sys destroy id=\w+ flags=00000000 name=host', role)
        first, second = outputs['stayer1'], outputs['stayer2']
        self.assertEqual(first.count('sys host'), 1)
        self.assertLess(first.index('name=host'), first.index('sys host'))
        self.assertLessEqual(second.count('sys host'), 1)
        if 'sys host' in second:
            left = re.search(r'sys destroy id=\w+ flags=00000000 name=stayer', second)
            self.assertTrue(left and left.start() < second.index('sys host'), second)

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
        """DPSESSION_KEEPALIVE: the host finds the machine gone and tells the
        staying peer."""
        self.departure('kill', 9, ' --keepalive')

    def test_killed_process_kept_without_keepalive(self):
        """Without DPSESSION_KEEPALIVE an abnormally ended peer stays in the
        session (DirectX SDK, DPSESSIONDESC2) and the others keep chatting."""
        self.run_peers('kept', [
            ('host', PROBE, 'host tcp --expect-kept', 0, 0, KEPT, None),
            ('leaver', PROBE, 'join tcp --leave=kill', 2, 9, None, None),
            ('stayer', PROBE, 'join tcp --expect-kept', 6, 0, KEPT, None)])

    def test_host_close_migrates(self):
        """DPSESSION_MIGRATEHOST: the host closes; the first joiner becomes
        the host and a later peer joins the session through it."""
        self.migrated(self.host_departure('host-close-migrate', ' --migrate', 'close', 0, '', late=True))

    def test_host_killed_migrates(self):
        """DPSESSION_MIGRATEHOST and KEEPALIVE: the host's process is killed;
        the others find it gone and the host role migrates."""
        self.migrated(self.host_departure('host-kill-migrate', ' --migrate --keepalive', 'kill', 9, '',
                                          late=True))

    def test_host_close_ends_session(self):
        """No DPSESSION_MIGRATEHOST: the host closes; the others get its
        player's DPSYS_DESTROYPLAYERORGROUP, then DPSYS_SESSIONLOST."""
        outputs = self.host_departure('host-close-lost', '', 'close', 0, ' --expect-lost')
        for role in ('stayer1', 'stayer2'):
            self.assertIn(LOST, outputs[role], role)
            self.assertLess(outputs[role].index('name=host'), outputs[role].index('sys sessionlost'), role)

    def test_host_killed_ends_session(self):
        """KEEPALIVE without MIGRATEHOST: the host's process is killed; the
        others get DPSYS_SESSIONLOST and keep the session's data."""
        outputs = self.host_departure('host-kill-lost', ' --keepalive', 'kill', 9, ' --expect-lost')
        for role in ('stayer1', 'stayer2'):
            self.assertIn(LOST, outputs[role], role)
            self.assertNotIn('name=host', outputs[role].split('sys sessionlost')[0].split('ready', 1)[1], role)

    def test_host_killed_kept_without_keepalive(self):
        """Without KEEPALIVE a killed host is not detected: the others keep
        their session and keep chatting."""
        outputs = self.host_departure('host-kill-kept', '', 'kill', 9, ' --expect-kept')
        for role in ('stayer1', 'stayer2'):
            self.assertIn(KEPT, outputs[role], role)

    def test_frozen_host_found_by_ping_timer(self):
        """KEEPALIVE and MIGRATEHOST, the host's process stopped (SIGSTOP):
        its connections stay open, so only the Ping Timer finds it (35 s
        period, eight unanswered pings, [MC-DPL4CS] 3.1.6.2); the host role
        migrates. About six minutes."""
        outputs = self.run_peers('host-frozen', [
            ('host', PROBE, 'host tcp --migrate --keepalive --timeout=600', 0, None, None, ('stop', 10, 560)),
            ('stayer1', PROBE, 'join tcp --gone=host --timeout=540', 2, 0, None, None),
            ('stayer2', PROBE, 'join tcp --gone=host --timeout=540 --second', 4, 0, None, None)], limit=600)
        self.migrated(outputs)

    def test_fixture_three_players_with_peer_closing(self):
        self.fixture_with_departure('close')

    def test_fixture_three_players_with_peer_killed(self):
        self.fixture_with_departure('kill')

    def test_group_traffic_after_join(self):
        """Groups, a subgroup, members and a shortcut made on two machines
        reach the others with their system messages; a later joiner gets them
        in the name table; member and shortcut removal and a DestroyGroup
        (subgroup first) reach all three ([MC-DPL4CS] 3.1.4.6-3.1.4.15,
        3.1.5.11-3.1.5.24)."""
        self.run_peers('groups', [
            ('host', GROUPS, 'host tcp', 0, 0, GROUPS_PASS, None),
            ('a', GROUPS, 'join tcp --role=a', 2, 0, GROUPS_PASS, None),
            ('b', GROUPS, 'join tcp --role=b', 8, 0, GROUPS_PASS, None)])


if __name__ == '__main__':
    unittest.main()

"""fx-inst-ikernel: DCOM local-server activation on the H1 adapter.

InstallShield 6/7 Setup.exe starts IKernel.exe as an out-of-process COM
server (HKCR\\CLSID\\{...}\\LocalServer32, CoCreateInstance with
CLSCTX_LOCAL_SERVER) and talks to it through standard-marshalled
interfaces. On CiukiOS that runs over Wine 10.0 combase/rpcrt4/rpcss
(fx-bc-oleoop) and the kernel's call-102 named pipes. On H1 every Win32
process is its own adapter, so the run's processes share one pipe
namespace in the fixture services (h1_npipe.c, kind 6).

- BrokerTests: the broker's call-102 semantics across two processes
  (fails on the old code: no broker, the gate answered ENOSYS).
- LocalServerTests: the authored client/LocalServer32 pair
  (src/probes/win32_oleoop/localsrv.c) runs on H1 with RPCSS.EXE, the
  production core DLLs and the qualified reused Wine DLLs, and passes
  every step (fails on the old code: CreateNamedPipe failed, the client's
  CoGetClassObject never reached the server).

Local and private data: none (authored fixtures only).
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import ctypes as C
import os
from pathlib import Path
import re
import shutil
import struct
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[4]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
OUT = Path(os.environ.get('CIUKI_IKERNEL_OUT', ROOT / 'build/host/win32/ikernel'))
BLOCK = -1000
CREATE, OPEN, LISTEN, DISCONNECT, WAIT, PEEK, INFO, SET_STATE, READ, WRITE, CANCEL = range(1, 12)
INBOUND, OUTBOUND, MESSAGE, READ_MESSAGE, NOWAIT = 1, 2, 4, 8, 0x10


def args(action, fd=0, mode=0, instances=0, timeout=0, size=0, name=b'', cancel=0):
    return struct.pack('<18I', 1, 72, action, fd & 0xffffffff, 0, len(name), mode, instances, 4096, 4096,
                       timeout, 0, size, 0, 0, 0, 0, cancel)


class Broker:
    def __init__(self, registry):
        self.registry = registry

    def call(self, pid, action, fd=0, mode=0, instances=0, timeout=0, name=b'', data=b'', size=0, cancel=0, nr=102):
        record = args(action, fd, mode, instances, timeout, len(data) if action == WRITE else size, name, cancel)
        raw = struct.pack('<3I', nr, 0, 0) + record + (name if action in (CREATE, OPEN, WAIT) else b'') + data
        status, out = self.registry.npipe(pid, raw, 72 + 65536)
        fields = struct.unpack_from('<18I', out) if len(out) >= 72 else ()
        return status, fields, out[72:]

    def close(self, pid, fd):
        return self.registry.npipe(pid, struct.pack('<3I', 35, 0, 0) + args(0, fd), 72)[0]

    def dup(self, pid, fd):
        return self.registry.npipe(pid, struct.pack('<3I', 43, 0, 0) + args(0, fd), 72)[0]


class BrokerTests(unittest.TestCase):
    """The named-pipe broker shared by an H1 run's processes."""

    @classmethod
    def setUpClass(cls):
        from tests.host.win32.installers import host_services
        cls.library, _, _ = host_services.build_bridge(OUT / 'services')
        cls.temp = tempfile.TemporaryDirectory(dir=OUT)
        (Path(cls.temp.name) / 'hives').mkdir()
        cls.registry = host_services.Registry(cls.library, cls.temp.name)
        cls.broker = Broker(cls.registry)

    @classmethod
    def tearDownClass(cls):
        cls.registry.close()
        cls.temp.cleanup()

    def tearDown(self):
        for pid in (7001, 7002, 7003):
            self.registry.npipe_exit(pid)
        self.assertEqual(self.registry.npipe_live(), 0)

    def test_two_processes_connect_transfer_and_close(self):
        b = self.broker
        name = b'LRPC\\IRPCSS'
        status, f, _ = b.call(7001, CREATE, mode=INBOUND | OUTBOUND | MESSAGE | READ_MESSAGE, instances=255, name=name)
        self.assertEqual(status, 0)
        server = f[3]
        self.assertTrue(40 <= server < 128)
        # LISTEN would block until a client opens: the adapter retries.
        self.assertEqual(b.call(7001, LISTEN, server)[0], BLOCK)
        self.assertEqual(b.call(7001, LISTEN, server, mode=NOWAIT)[0], -11)
        # WaitNamedPipe from the other process: a listening instance exists.
        self.assertEqual(b.call(7002, WAIT, name=b'lrpc\\irpcss', timeout=1)[0], 0)
        status, f, _ = b.call(7002, OPEN, mode=INBOUND | OUTBOUND, name=b'lrpc\\irpcss')
        self.assertEqual(status, 0)
        client = f[3]
        self.assertEqual(b.call(7001, LISTEN, server)[0], -106)       # EISCONN: connected meanwhile
        self.assertEqual(b.call(7001, READ, server, size=16)[0], BLOCK)  # nothing written yet
        self.assertEqual(b.call(7002, WRITE, client, data=b'request-1')[0], 0)
        self.assertEqual(b.call(7002, WRITE, client, data=b'request-2')[0], 0)
        status, f, data = b.call(7001, READ, server, size=4)
        self.assertEqual((status, data, f[15], bool(f[16] & 0x100)), (0, b'requ', 5, True))  # message mode: MORE
        status, f, data = b.call(7001, READ, server, size=64)
        self.assertEqual((status, data), (0, b'est-1'))
        status, f, data = b.call(7001, PEEK, server, size=64)
        self.assertEqual((status, data, f[14]), (0, b'request-2', 9))
        self.assertEqual(b.call(7001, WRITE, server, data=b'reply')[0], 0)
        status, f, data = b.call(7002, READ, client, size=64)
        self.assertEqual((status, data), (0, b'reply'))
        # A second process's descriptor numbers are its own.
        self.assertEqual(b.call(7003, READ, client, size=4)[0], -9)
        # The client's process exits: the server reads the rest, then EPIPE.
        self.registry.npipe_exit(7002)
        status, f, data = b.call(7001, READ, server, size=64)
        self.assertEqual((status, data), (0, b'request-2'))
        self.assertEqual(b.call(7001, READ, server, size=64)[0], -32)
        self.assertEqual(b.call(7001, DISCONNECT, server)[0], 0)
        self.assertEqual(b.close(7001, server), 0)
        self.assertEqual(b.call(7002, OPEN, name=name, mode=INBOUND)[0], -2)   # the name is gone

    def test_wait_reports_its_deadline_and_cancel_ends_a_blocked_call(self):
        b = self.broker
        status, f, _ = b.call(7001, CREATE, mode=INBOUND | OUTBOUND, instances=1, timeout=250, name=b'busy')
        server = f[3]
        status, f, _ = b.call(7002, OPEN, mode=INBOUND | OUTBOUND, name=b'busy')
        client = f[3]
        status, f, _ = b.call(7003, WAIT, name=b'busy')               # no listening instance
        self.assertEqual((status, f[14]), (BLOCK, 250))              # the name's default timeout
        self.assertEqual(b.call(7003, OPEN, mode=INBOUND, name=b'busy')[0], -16)  # EBUSY
        status, f, _ = b.call(7001, READ, server, size=8, mode=NOWAIT)
        self.assertEqual(status, -11)
        generation = f[17]
        self.assertEqual(b.call(7001, READ, server, size=8, cancel=generation)[0], BLOCK)
        status, f, _ = b.call(7001, CANCEL, server)
        self.assertEqual(status, 0)
        self.assertEqual(b.call(7001, READ, server, size=8, cancel=generation)[0], -125)  # ECANCELED
        copy = b.dup(7002, client)
        self.assertGreaterEqual(copy, 40)
        self.assertEqual(b.close(7002, client), 0)
        self.assertEqual(b.call(7002, WRITE, copy, data=b'x')[0], 0)  # the duplicate keeps the end
        self.assertEqual(b.close(7002, copy), 0)
        self.assertEqual(b.call(7001, READ, server, size=8)[2], b'x')

    def test_hostile_records_are_refused(self):
        b = self.broker
        self.assertEqual(self.registry.npipe(7001, b'\0' * 20, 72)[0], -22)
        bad = struct.pack('<3I', 102, 0, 0) + struct.pack('<18I', 2, 72, CREATE, *([0] * 15))
        self.assertEqual(self.registry.npipe(7001, bad, 72)[0], -22)
        self.assertEqual(b.call(7001, CREATE, mode=INBOUND, instances=1, name=b'x' * 257)[0], -22)
        self.assertEqual(b.call(7001, CREATE, mode=0, instances=1, name=b'x')[0], -22)
        self.assertEqual(b.call(7001, READ, 39, size=4)[0], -9)
        self.assertEqual(b.close(7001, 127), -9)


def h1_inputs(test):
    from tests.host.win32.wine import test_wine_upper as upper
    if not (upper.CORE / 'builtin-store.json').is_file() or not upper.local_build_matches():
        test.skipTest('H1 core outputs / qualified reused PEs absent (make apps upper)')
    rpcss = upper.BUILD / 'pe/rpcss.exe'
    if not rpcss.is_file():
        test.skipTest('RPCSS.EXE absent (make upper)')
    return upper, rpcss


def h1_run(test, medium, entry, seconds, expect_exit=True):
    """Run D:\\<entry> from `medium` in the H1 game-exec services with RPCSS.EXE
    staged as the image stages it; returns (service, child, exit code, log)."""
    from . import test_is5boot
    h1_inputs(test)
    scratch = tempfile.TemporaryDirectory(dir=OUT)
    test.addCleanup(scratch.cleanup)
    stack = patch.object(test_is5boot, 'CD', Path(medium)), patch.object(test_is5boot, 'OUT', OUT)
    for p in stack:
        p.start()
        test.addCleanup(p.stop)
    # cd_services stages RPCSS.EXE and the STDOLE type libraries as the image does.
    service = test_is5boot.cd_services(test, Path(scratch.name) / 'root', 'defaults=4000,60')
    child = service.start('D:\\' + entry, '"D:\\' + entry + '"', 'D:\\')
    code, output = child.finish(seconds)
    return service, child, code, output


def logs(service):
    from . import test_is5boot
    return {c.process.pid: test_is5boot.records(c) for c in list(service.children)}


def settle(service, seconds):
    """fx-oopcom: wait, bounded, until every child but RPCSS.EXE (a service
    that stays) has exited; the images still running. A LocalServer32 server
    leaves after its client's last release, so its last records ("revoke")
    may come after the client's exit: read the logs only after this."""
    deadline = time.monotonic() + seconds
    while True:
        running = [c.session.image for c in list(service.children)
                   if c.process.poll() is None and not c.session.image.lower().endswith('rpcss.exe')]
        if not running or time.monotonic() >= deadline:
            return running
        time.sleep(0.2)


class LocalServerTests(unittest.TestCase):
    """The authored LocalServer32 pair on H1: RPCSS.EXE, the server started
    with -Embedding, the class object and an object through the proxies."""

    def test_local_server_round_trip(self):
        from scripts.win32 import oleoop_fixture
        upper, _ = h1_inputs(self)
        medium = OUT / 'oleoop-medium'
        medium.mkdir(parents=True, exist_ok=True)
        image = oleoop_fixture.build(OUT / 'oleoop', [upper.CORE, upper.BUILD / 'pe'])
        shutil.copyfile(image, medium / 'oleoop.exe')
        service, child, code, output = h1_run(self, medium, 'oleoop.exe', 180)
        self.assertEqual(settle(service, 60), [])   # fx-oopcom: the server's revoke follows the client's exit
        text = '\n'.join(logs(service).values())
        steps = re.findall(r'OLEOOP (client|server) (\w+) hr=0x([0-9a-f]{8})', text)
        self.assertIn(('client', 'PASS', '00000000'), steps, text[-4000:])
        for role, step in (('client', 'getclassobject'), ('server', 'register'), ('client', 'createinstance'),
                           ('client', 'queryinterface'), ('server', 'revoke')):
            self.assertIn((role, step, '00000000'), steps)
        self.assertEqual(code, 0)
        images = [c.session.image.rsplit('\\', 1)[-1].lower() for c in service.children]
        self.assertIn('rpcss.exe', images)
        self.assertEqual(images.count('oleoop.exe'), 2)   # the client and its -Embedding server

    def test_oopcom_scenarios(self):
        """fx-oopcom: the LocalServer32 matrix of src/probes/win32_oleoop/oopcom.c
        (see its header): /RegServer with a type library, a single-threaded
        apartment server with a message loop (typelib, IDispatch, proxy/stub
        and IUnknown marshalling), a second client, REGCLS_SINGLEUSE, remote
        activation refused, a crash, a quitting and a silent server, the
        fx-comclean orphan cases (a client killed or exiting while it holds
        references: its server leaves; a second client keeps it alive; a
        holder of a proxy to the client's own object, killed or released
        normally, takes none of the client's references) and /UnregServer. Every server leaves by itself; no call waits forever."""
        from scripts.win32 import oleoop_fixture
        from . import test_is5boot
        upper, _ = h1_inputs(self)
        medium = OUT / 'oopcom-medium'
        medium.mkdir(parents=True, exist_ok=True)
        image = oleoop_fixture.build(OUT / 'oopcom', [upper.CORE, upper.BUILD / 'pe'], **oleoop_fixture.OOPCOM)
        shutil.copyfile(image, medium / 'oopcom.exe')
        service, child, code, output = h1_run(self, medium, 'oopcom.exe', 300)
        self.assertEqual(settle(service, 90), [])
        roles = {}
        for c in list(service.children):
            text = test_is5boot.records(c)
            found = re.findall(r'OOPCOM (\w+) (\S+) hr=0x([0-9a-f]{8})(?: value=(\d+))?', text)
            role = found[0][0] if found else c.session.image.rsplit('\\', 1)[-1].lower()
            code = c.terminated if c.terminated is not None else c.process.poll()   # fx-comclean: TerminateProcess's code
            roles.setdefault(role, []).append((code, {step: (hr, value) for _, step, hr, value in found}))
        client = roles.get('client', [(None, {})])
        steps = client[0][1]
        self.assertIn('PASS', steps, '\n'.join('%s %s' % (k, v) for k, v in steps.items()))
        for step in ('regserver', 'init', 'sta-create', 'sta-add', 'sta-pid', 'sta-echo', 'sta-dispatch',
                     'sta-getidsofnames', 'sta-invoke', 'sta-serviceprovider', 'sta-queryservice', 'sta-unknown',
                     'client2', 'single-first', 'single-second', 'remote', 'crash-create', 'crash-call',
                     'crash-after', 'quit', 'silent', 'orphan-killed', 'orphan-exit', 'orphan-stays',
                     'orphan-shared', 'orphan-share-killed', 'orphan-share-exit', 'orphan-share-gone',
                     'unregserver'):
            self.assertIn(step, steps)
        self.assertEqual(steps['remote'][0], '80040154')   # REGDB_E_CLASSNOTREG: no DCOM network activation
        for step in ('crash-call', 'crash-after', 'quit', 'silent'):
            self.assertGreaterEqual(int(steps[step][0], 16), 0x80000000, step)   # an error, in bounded time
        # fx-comclean: a holder ended without releasing (killed, then exiting);
        # the orphan server's last Release ran and it left within the bound.
        # Round 2: the holder of a proxy to the client's own object ends
        # (killed, then after its own release) and the client's calls still
        # succeed: RPCSS released only what the holder held.
        for step in ('orphan-killed', 'orphan-exit', 'orphan-stays', 'orphan-shared',
                     'orphan-share-killed', 'orphan-share-exit', 'orphan-share-gone'):
            self.assertEqual(steps[step][0], '00000000', (step, steps[step]))
        for step in ('orphan-killed', 'orphan-exit', 'orphan-shared', 'orphan-share-gone'):
            self.assertLess(int(steps[step][1]), 20000, step)
        holders = roles.get('holder', [])
        self.assertEqual(sorted(code for code, _ in holders), [0, 0, 99, 99, 99])   # exit twice, killed three times
        for _, holder_steps in holders:
            self.assertEqual(next(iter(holder_steps.values()))[0], '00000000')
        # The share holders called the client's own server (the same process).
        shared = [s for _, s in holders if 'share-kill' in s or 'share-exit' in s]
        self.assertEqual(len(shared), 2)
        for holder_steps in shared:
            pid = next(iter(holder_steps.values()))[1]
            self.assertEqual(pid, steps['orphan-share-killed'][1])
        self.assertEqual(code, 0)
        self.assertEqual(len(client), 1)
        # One single-threaded apartment server for both clients (REGCLS_MULTIPLEUSE,
        # no server for the remote request); two REGCLS_SINGLEUSE servers.
        # Four orphan servers: one per holder case (killed, exited), one for
        # orphan-stays/shared and one for the object shared with two holders.
        for role, count in (('regserver', 1), ('unregserver', 1), ('client2', 1), ('sta', 1), ('single', 2),
                            ('crash', 1), ('quit', 1), ('silent', 1), ('orphan', 4), ('holder', 5)):
            self.assertEqual(len(roles.get(role, [])), count, role)
        for role in ('regserver', 'unregserver', 'client2', 'sta', 'single', 'silent', 'orphan'):
            for exit_code, _ in roles[role]:
                self.assertEqual(exit_code, 0, role)
        for role in ('sta', 'single', 'orphan'):
            for _, server_steps in roles[role]:
                self.assertEqual(server_steps['register'][0], '00000000', role)
                self.assertEqual(server_steps['revoke'][0], '00000000', role)   # left after the last release
                self.assertNotIn('timeout', server_steps, role)
        self.assertEqual(steps['sta-pid'][1], roles['sta'][0][1]['register'][1])
        self.assertEqual(roles['crash'][0][0], 9)   # ended inside the call
        self.assertEqual(roles['quit'][0][0], 7)
        images = [c.session.image.rsplit('\\', 1)[-1].lower() for c in service.children]
        self.assertEqual(images.count('rpcss.exe'), 1)
        self.assertEqual(images.count('oopcom.exe'), 19)


FIXTURE_HOMES = {
    'user32.dll': ('CharNextExA', 'CharPrevExA', 'PostThreadMessageA', 'PeekMessageA', 'MsgWaitForMultipleObjectsEx'),
    'kernel32.dll': ('CreateFileA', 'WriteFile', 'ReadFile', 'CloseHandle', 'GetFileSize', 'CreateFileMappingA',
                     'MapViewOfFile', 'UnmapViewOfFile', 'DuplicateHandle', 'GetCurrentProcess', 'OutputDebugStringA',
                     'ExitProcess', 'LockFileEx', 'UnlockFileEx', 'LockFile', 'UnlockFile', 'GetLastError', 'TlsAlloc',
                     'TlsSetValue', 'TlsFree', 'IsBadReadPtr', 'IsBadWritePtr', 'GetCurrentThreadId', 'CreateEventA'),
}


def build_fixture(out):
    """tests/host/win32/installers/ikernel_fixture.c as an i386 PE whose
    imports are bound by name to the Windows 98 homes of its calls."""
    import subprocess
    from scripts.win32 import gdi32
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    obj = out / 'ikfix.obj'
    subprocess.run(['clang', *gdi32.FLAGS, '-c', str(Path(__file__).with_name('ikernel_fixture.c')), '-o', str(obj)],
                   check=True)
    names = subprocess.run(['llvm-nm', '-u', str(obj)], check=True, capture_output=True, text=True).stdout
    found = re.findall(r'\bU __imp__([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$', names, re.M)
    libraries = []
    for dll, homes in FIXTURE_HOMES.items():
        mine = sorted({f'{n}@{a}' for n, a in found if n in homes})
        definition = out / (dll.removesuffix('.dll') + '-ikfix.def')
        definition.write_text(f'LIBRARY {dll}\nEXPORTS\n' + ''.join(f' {n}\n' for n in mine))
        library = definition.with_suffix('.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(str(library))
    unplaced = {n for n, _ in found} - {n for homes in FIXTURE_HOMES.values() for n in homes}
    if unplaced:
        raise ValueError('ikernel fixture imports unplaced functions: ' + ', '.join(sorted(unplaced)))
    image = out / 'ikfix.exe'
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no', '/timestamp:0',
                    '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0', '/osversion:4.0',
                    '/out:' + str(image), str(obj), *libraries], check=True)
    return image


class EngineSurfaceTests(unittest.TestCase):
    """The calls InstallShield 6's self-extractor and engine depend on, as
    one authored PE on H1: CharNextExA/CharPrevExA, a read-write file
    mapping written back at UnmapViewOfFile, the file free again once the
    section and its views are gone, a growing read-write section and a
    same-process DuplicateHandle. On the old code the PE was refused at
    load (CharNextExA) and the H1 sections were read-only snapshots."""

    def test_engine_surface(self):
        h1_inputs(self)
        medium = OUT / 'ikfix-medium'
        medium.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(build_fixture(OUT / 'ikfix'), medium / 'ikfix.exe')
        service, child, code, output = h1_run(self, medium, 'ikfix.exe', 120)
        steps = dict((s, ok) for s, _, ok in re.findall(r'IKFIX (\S+) ([0-9a-f]{8}) (ok|FAIL)', output))
        for step in ('charnextex', 'charnextex-dbcs', 'charprevex', 'create', 'section', 'view', 'unmap', 'exclusive',
                     'written-back', 'grow', 'duplicate', 'lock', 'lock-conflict', 'unlock-unheld', 'unlock',
                     'lock-after-unlock', 'lock-owner-b', 'unlock-b', 'shared-a', 'shared-b',
                     'unlock-shared', 'lock-held-by-a', 'lock-freed-by-close', 'teb-nt-tail', 'stack-readable',
                     'stack-writable', 'wait-empty', 'post', 'wait-new-input', 'peek-keeps', 'wait-after-peek',
                     'wait-available', 'PASS'):
            self.assertEqual(steps.get(step), 'ok', (step, output[-3000:]))
        self.assertEqual(code, 0)


if __name__ == '__main__':
    unittest.main()

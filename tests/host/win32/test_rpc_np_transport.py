"""fx-bc-oleoop: Wine rpcrt4's local RPC transports and combase's RPCSS start,
compiled from the pinned Wine 10.0 sources with the recorded CiukiOS patches,
over the production kernel32 named pipes; i686 (-m32), ASan/UBSan/LSan.

The patched text is produced exactly as the upper-DLL recipe does it
(scripts/win32/wine_upper.py: the SHA-256-pinned archive, `patch --fuzz=0`
in PATCHES order). Before fx-bc-oleoop, patch 0001 removed the ncacn_np and
ncalrpc transports and patch 0002 made start_rpcss fail, so the sections
this test compiles do not exist there."""
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import wine_upper  # noqa: E402

FILES = ('dlls/rpcrt4/rpc_transport.c', 'dlls/combase/rpc.c', 'programs/rpcss/rpcss_main.c',
         'programs/rpcss/Makefile.in', 'include/wine/list.h',
         # fx-comclean: the rest of what patches 0040 and 0054 touch beside rpc.c
         # and rpcss_main.c, so that every patch reaching this set applies whole.
         'dlls/combase/combase_private.h', 'dlls/combase/apartment.c', 'dlls/combase/stubmanager.c',
         'dlls/combase/marshal.c', 'include/wine/irpcss.idl')


def patched_sources(out):
    """The FILES of the pinned archive after every recipe patch touching them."""
    pin = json.loads((ROOT / 'config/wine-pin.json').read_text())
    archive = wine_upper.ARCHIVE
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if digest != pin['archive_sha256']:
        raise AssertionError('Wine archive differs from config/wine-pin.json')
    tree = out / 'tree'
    if tree.exists():
        shutil.rmtree(tree)
    with tarfile.open(archive, 'r:xz') as tar:
        for name in FILES:
            member = tar.getmember('wine-10.0/' + name)
            target = tree / name
            target.parent.mkdir(parents=True, exist_ok=True)
            with tar.extractfile(member) as source:
                target.write_bytes(source.read())
    applied = []
    for name in wine_upper.PATCHES:
        if not name.endswith('.patch'):
            continue
        path = ROOT / 'third_party/wine/patches' / name
        touched = [line[6:].strip() for line in path.read_text().splitlines() if line.startswith('+++ b/')]
        if not any(t in FILES for t in touched):
            continue
        if any(t not in FILES for t in touched):
            raise AssertionError(name + ' touches files outside the tested set: ' + ', '.join(touched))
        subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i', str(path)], cwd=tree, check=True,
                       capture_output=True)
        applied.append(name)
    return tree, applied


def section(text, start, end, what):
    if start not in text:
        raise AssertionError(what + ' is absent from the patched Wine source (removed by a CiukiOS patch)')
    body = text[text.index(start):]
    if end not in body:
        raise AssertionError(what + ': end marker absent')
    return body[:body.index(end)]


class RpcLocalTransportTests(unittest.TestCase):
    def test_local_transports_and_rpcss_start(self):
        if not wine_upper.ARCHIVE.is_file():
            self.skipTest('pinned Wine archive absent: ' + str(wine_upper.ARCHIVE))
        out = ROOT / 'build/host/win32/rpcnp'
        out.mkdir(parents=True, exist_ok=True)
        tree, applied = patched_sources(out)
        self.assertEqual(applied[:2], ['0001-local-rpc-transport.patch', '0002-rpcss-process-activation.patch'])
        transport = (tree / 'dlls/rpcrt4/rpc_transport.c').read_text()
        (out / 'rpc_np_section.c').write_text(section(
            transport, '/**** ncacn_np support ****/', '/**** CiukiOS: ncacn_ip_tcp', 'the ncacn_np/ncalrpc transport'))
        # Only the local transports are registered (no TCP/HTTP code is built).
        tables = transport[transport.index('static const struct connection_ops conn_protseq_list[]'):]
        tables = tables[:tables.index('const struct protseq_ops *rpcrt4_get_protseq_ops')]
        self.assertEqual(sorted(set(p for p in ('ncacn_np', 'ncalrpc', 'ncacn_ip_tcp', 'ncacn_http')
                                    if '"%s"' % p in tables)), ['ncacn_np', 'ncalrpc'])
        code = re.sub(r'/\*.*?\*/', '', transport, flags=re.S)
        for nt_call in ('NtReadFile', 'NtWriteFile', 'NtFsControlFile', 'NtCancelIoFileEx',
                        'ImpersonateNamedPipeClient', 'GetNamedPipeClientProcessId'):
            self.assertFalse(nt_call + '(' in code, nt_call + ' is still called')
        combase = (tree / 'dlls/combase/rpc.c').read_text()
        (out / 'start_rpcss_section.c').write_text(section(
            combase, 'static BOOL start_rpcss(void)', 'static RPC_BINDING_HANDLE get_rpc_handle', 'start_rpcss'))
        # The upstream RPCSS calls, local-server activation and remoting are back.
        for upstream in ('hr = irpcss_get_class_object(get_irpcss_handle(), rclsid, objref);',
                         'hr = irpcss_server_register(get_irpcss_handle(), clsid, flags, obj, cookie);',
                         '(hr = create_server(rclsid, &process))', 'status = RpcServerUseProtseqEpW(',
                         'start_apartment_remote_unknown(apt);', 'create_local_service(rclsid)'):
            self.assertIn(upstream, combase)
        self.assertNotIn('OpenSCManagerW', section(
            combase, 'static BOOL start_rpcss(void)', 'static RPC_BINDING_HANDLE get_rpc_handle', 'start_rpcss'))
        rpcss = (tree / 'programs/rpcss/rpcss_main.c').read_text()
        self.assertIn('int WINAPI wWinMain(', rpcss)
        self.assertIn('CreateMutexW( NULL, FALSE, L"CiukiOS.RpcSs" )', rpcss)
        self.assertNotIn('StartServiceCtrlDispatcherW', rpcss)
        # fx-comclean (patch 0054): RPCSS gives back what an ended client held.
        # Round 2: the set belongs to the client process (a handle RPCSS waits
        # on), not to its RPCSS connections, and a loss reaches the server only
        # after RPCSS applied its note.
        self.assertIn('if (!(process = OpenProcess(SYNCHRONIZE, FALSE, pid)))', rpcss)
        self.assertIn('ret = WaitForMultipleObjects(count, handles, FALSE, INFINITE);', rpcss)
        self.assertNotIn('context_handle', (tree / 'include/wine/irpcss.idl').read_text())
        self.assertIn('[in] DWORD pid,', (tree / 'include/wine/irpcss.idl').read_text())
        marshal = (tree / 'dlls/combase/marshal.c').read_text()
        self.assertIn('ifproxy_note_refs(This, NORMALEXTREFS);', marshal)
        self.assertIn('if (!ifproxy_note_refs(This, -public_refs))', marshal)
        makefile = (tree / 'programs/rpcss/Makefile.in').read_text()
        self.assertIn('IMPORTS   = rpcrt4 advapi32 msvcrt', makefile)
        self.assertIn('-mwindows', makefile)
        shutil.copyfile(tree / 'include/wine/list.h', out / 'list.h')
        program = out / 'rpc-np-transport'
        k32 = 'sdk/win32/kernel32/'
        sources = ['tests/host/win32/rpc_np_transport_test.c', 'tests/host/win32/npipe_gate.c',
                   'tests/host/win32/npipe_unused.c', k32 + 'npipe.c', k32 + 'files.c', k32 + 'text.c',
                   k32 + 'wide.c', k32 + 'dirs.c']
        subprocess.run(['clang', '-m32', '-std=gnu17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-sign-compare',
                        '-Wno-missing-field-initializers', '-fshort-wchar', '-DW32_HOST_MODEL', '-DRPC_NP_TEST', '-pthread',
                        '-ffunction-sections', '-fdata-sections', '-fuse-ld=lld', '-Wl,--gc-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(out), '-I' + str(ROOT / 'tests/host/win32'),
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        *[str(ROOT / s) for s in sources], '-o', str(program)], check=True)
        result = subprocess.run([program], capture_output=True, text=True, timeout=180,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for line in ('PASS rpcrt4 towers and local identity', 'PASS rpcrt4 unavailable servers',
                     'PASS rpcrt4 ncalrpc endpoint=irpcss', 'PASS rpcrt4 ncacn_np endpoint=\\pipe\\epmapper',
                     'PASS combase start_rpcss starts=3', 'PASS rpc local transport workers='):
            self.assertIn(line, result.stdout)
        print(result.stdout, end='')

    def test_reference_notes(self):
        """fx-comclean round 2 (patch 0054): RPCSS keeps signed, capped counts
        per client process, a set is the process's (a handle RPCSS waits on),
        and combase lets a loss reach the server only after RPCSS applied its
        note (tests/host/win32/rpcss_refs_test.c over the patched sections)."""
        if not wine_upper.ARCHIVE.is_file():
            self.skipTest('pinned Wine archive absent: ' + str(wine_upper.ARCHIVE))
        out = ROOT / 'build/host/win32/rpcss-refs'
        out.mkdir(parents=True, exist_ok=True)
        tree, applied = patched_sources(out)
        self.assertIn('0054-combase-client-rundown.patch', applied)
        rpcss = (tree / 'programs/rpcss/rpcss_main.c').read_text()
        (out / 'rpcss_refs_section.c').write_text(section(
            rpcss, '/* CiukiOS (fx-comclean): the references a client process holds',
            '/* IRemUnknown::RemRelease', 'the RPCSS reference sets'))
        combase = (tree / 'dlls/combase/rpc.c').read_text()
        (out / 'rpcss_note_section.c').write_text(section(
            combase, '/* CiukiOS (fx-comclean): the public references this process holds on other',
            'static HRESULT rpcss_server_register', 'combase rpcss_note_refs'))
        shutil.copyfile(tree / 'include/wine/list.h', out / 'list.h')
        program = out / 'rpcss-refs'
        subprocess.run(['clang', '-m32', '-std=gnu17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-missing-field-initializers',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I' + str(out),
                        str(ROOT / 'tests/host/win32/rpcss_refs_test.c'), '-o', str(program)], check=True)
        result = subprocess.run([program], capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS rpcss reference notes sets=63', result.stdout)
        self.assertIn('PASS combase reference notes', result.stdout)
        print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()

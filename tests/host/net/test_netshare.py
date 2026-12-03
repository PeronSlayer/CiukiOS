"""fx-bc nw2 production server, real-toolkit UI and target compilation."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
import importlib.util
import hashlib
import json
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/netshare'
CORE = ['apps/netshare/config.c', 'apps/netshare/secrets.c', 'apps/netshare/locks.c', 'apps/netshare/print.c', 'apps/netshare/auth.c', 'apps/netshare/server.c',
        'apps/netshare/metadata.c',
        'apps/netshare/browser.c', 'apps/netshare/election.c', 'apps/netshare/registration.c', 'apps/netshare/browse_client.c', 'apps/libprint/print.c',
        'third_party/bearssl/src/symcipher/des_ct.c',
        'third_party/bearssl/src/symcipher/des_ct_cbcenc.c',
        'third_party/bearssl/src/symcipher/des_support.c']


class NetshareTests(unittest.TestCase):
    def test_review_1434(self):
        self.run_review(('ancestor-nt', 'ancestor-directory', 'ancestor-andx',
                         'ancestor-core', 'ancestor-new', 'ancestor-mkdir', 'ancestor-rename',
                         'ancestor-query', 'ancestor-set', 'ancestor-find',
                         'ancestor-peer', 'ancestor-subshare', 'ancestor-relative', 'ancestor-deep',
                         'ancestor-core-query', 'ancestor-attributes', 'ancestor-check',
                         'ancestor-delete', 'ancestor-rmdir', 'ancestor-rename-source',
                         'stamp-eof-noop', 'stamp-eof', 'stamp-core-noop', 'stamp-core-write',
                         'stamp-andx-write', 'stamp-core-read', 'stamp-andx-read',
                         'stamp-close', 'stamp-tree-close', 'stamp-session-close',
                         'stamp-atime-core', 'stamp-atime-andx', 'stamp-atime-core-write',
                         'stamp-atime-andx-write', 'stamp-atime-eof', 'stamp-atime-close'))

    def test_review_1219(self):
        self.run_review(('root-relative', 'root-invalid', 'root-high', 'root-type', 'root-tree', 'root-peer', 'root-pending',
                         'printer-read', 'printer-privilege', 'printer-unknown', 'printer-root', 'printer-legacy', 'printer-append', 'printer-read-close',
                         'delete-cancel', 'delete-query', 'delete-peer-cancel', 'delete-peer-query',
                         'delete-path-query', 'delete-closed-cancel', 'delete-option', 'print-disk', 'zero-andx', 'zero-eof'))

    def run_review(self, cases):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary = Path(tmp) / 'review'
            subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L',
                            '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-DCP_ROOT="spool"',
                            '-I'+str(ROOT/'third_party/bearssl/src'),
                            '-I'+str(ROOT/'third_party/bearssl/inc'),
                            *[str(ROOT/s) for s in CORE],
                            str(ROOT/'tests/host/net/netshare_review_test.c'), '-o', str(binary)], check=True)
            for case in cases:
                with self.subTest(case=case):
                    case_root = Path(tmp) / case
                    case_root.mkdir()
                    subprocess.run([str(binary), case, str(case_root)], check=True, cwd=case_root)

    def test_review(self):
        self.run_review(('nbns', 'close', 'wack', 'rap-comment',
                         'append-core', 'append-truncate', 'append-trans2', 'authorization',
                         'destructive-sharing', 'zero-range', 'shared-owner', 'generic-basic',
                         'audit-privilege', 'audit-maximum', 'audit-metadata-sharing',
                         'audit-readonly-delete', 'audit-delete-on-close', 'audit-legacy-mode',
                         'audit-share-root', 'audit-dispatch'))

    def test_browse(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary=Path(tmp)/'browse'
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I'+str(ROOT/'third_party/bearssl/src'),
                '-I'+str(ROOT/'third_party/bearssl/inc'),*[str(ROOT/s) for s in CORE],
                str(ROOT/'tests/host/net/netshare_browse_test.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)

    def test_domain_master_browser(self):
        """fx-gap61 round 3 NW-6/NW-12: <domain><1B> segment master and remote domain browsing."""
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary=Path(tmp)/'dmb'
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I'+str(ROOT/'third_party/bearssl/src'),
                '-I'+str(ROOT/'third_party/bearssl/inc'),*[str(ROOT/s) for s in CORE if s!='apps/netshare/browse_client.c'],
                str(ROOT/'tests/host/net/netshare_dmb_test.c'),'-o',str(binary)],check=True)
            run=Path(tmp)/'run'
            run.mkdir()
            subprocess.run([str(binary),str(run)],check=True)

    def test_idle_writes(self):
        """fx-netshare-io: an idle browser writes nothing; a change writes once."""
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary=Path(tmp)/'idle'
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I'+str(ROOT/'third_party/bearssl/src'),
                '-I'+str(ROOT/'third_party/bearssl/inc'),*[str(ROOT/s) for s in CORE],
                str(ROOT/'tests/host/net/netshare_idle_test.c'),'-o',str(binary)],check=True)
            run=Path(tmp)/'run'
            run.mkdir()
            subprocess.run([str(binary),str(run)],check=True)

    def test_session_clock(self):
        """fx-peerqual: a session stamped after the loop's clock reading is not dropped as idle."""
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary=Path(tmp)/'clock'
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I'+str(ROOT/'third_party/bearssl/src'),
                '-I'+str(ROOT/'third_party/bearssl/inc'),*[str(ROOT/s) for s in CORE],
                str(ROOT/'tests/host/net/netshare_clock_test.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary),tmp],check=True)

    def test_announcements(self):
        """fx-peerqual: looped-back broadcasts make no AnnouncementRequest storm (MS-BRWS 2.2.2, 3.2.5.1)."""
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary=Path(tmp)/'announce'
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I'+str(ROOT/'third_party/bearssl/src'),
                '-I'+str(ROOT/'third_party/bearssl/inc'),*[str(ROOT/s) for s in CORE],
                str(ROOT/'tests/host/net/netshare_announce_test.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary),tmp],check=True,timeout=120)

    def test_migration_retry(self):
        """fx-netnbhd: a failed v1 migration is not retried at every reload."""
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary=Path(tmp)/'migration'
            # The test includes config.c to count its lock directories.
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I'+str(ROOT/'third_party/bearssl/src'),
                '-I'+str(ROOT/'third_party/bearssl/inc'),*[str(ROOT/s) for s in CORE if s!='apps/netshare/config.c'],
                str(ROOT/'tests/host/net/netshare_migration_test.c'),'-o',str(binary)],check=True)
            run=Path(tmp)/'run'
            run.mkdir()
            env={k:v for k,v in os.environ.items() if k!='NS_TEST_SECURITY'}
            subprocess.run([str(binary),str(run)],check=True,env=env)
            print((run/'stderr.log').read_text(),end='')

    def test_neighborhood(self):
        """fx-netnbhd: the daemon's real view writer and Files' real reader."""
        OUT.mkdir(parents=True, exist_ok=True)
        spec=importlib.util.spec_from_file_location('netshare_icons',ROOT/'tests/host/desktop/icon_assets.py')
        icons=importlib.util.module_from_spec(spec)
        spec.loader.exec_module(icons)
        toolkit=['apps/libdeskui/'+s for s in ('draw.c','widgets.c','list.c','menu.c','dialog.c','controls.c','commdlg.c',
                 'textarea.c','icons.c','icon_map.c','iconx.c','fileicon.c')]+['apps/desktop/compositor.c','apps/desktop/theme.c']
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            include=Path(tmp)/'include/ciuki'
            include.mkdir(parents=True)
            for header in ('channel.h','surface.h'):
                (include/header).write_bytes((ROOT/'sdk/sysroot-overlay/include/ciuki'/header).read_bytes())
            binary=Path(tmp)/'neighborhood'
            # Profile and machine roots move under the run directory (cwd).
            common=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-pthread',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-DNS_PROFILES="Windows/Profiles/"','-DNS_CACHE="system/settings/browse.cache"']
            objects=[]
            def compile(sources,flags):
                for source in sources:
                    obj=Path(tmp)/(source.replace('/','_')+'.o')
                    subprocess.run([*common,*flags,'-c',str(ROOT/source),'-o',str(obj)],check=True)
                    objects.append(str(obj))
            # The daemon side as the other netshare tests build it ...
            compile(CORE+['tests/host/net/netshare_neighborhood_test.c'],
                    ['-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L','-I'+str(ROOT/'third_party/bearssl/src'),
                     '-I'+str(ROOT/'third_party/bearssl/inc')])
            # ... and Files' reader as the Files network-objects harness does.
            compile(toolkit+['tests/host/net/netshare_neighborhood_files.c'],
                    ['-D_POSIX_C_SOURCE=200809L','-I'+str(ROOT/'apps/libdeskui'),'-I'+str(ROOT/'apps/files'),
                     '-I'+str(ROOT/'src/kernel/include'),'-I'+str(Path(tmp)/'include'),*icons.defines()])
            subprocess.run([*common,*objects,'-o',str(binary)],check=True)
            run=Path(tmp)/'run'
            run.mkdir()
            subprocess.run([str(binary),str(run)],check=True,env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0'})

    def test_transport(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary=Path(tmp)/'transport'
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I'+str(ROOT/'third_party/bearssl/src'),
                '-I'+str(ROOT/'third_party/bearssl/inc'),*[str(ROOT/s) for s in CORE],
                str(ROOT/'tests/host/net/netshare_transport_test.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)

    def test_ui(self):
        OUT.mkdir(parents=True, exist_ok=True)
        frames=OUT/'frames'
        frames.mkdir(exist_ok=True)
        spec=importlib.util.spec_from_file_location('netshare_icons',ROOT/'tests/host/desktop/icon_assets.py')
        icons=importlib.util.module_from_spec(spec)
        spec.loader.exec_module(icons)
        toolkit=['draw.c','widgets.c','list.c','menu.c','dialog.c','controls.c','commdlg.c',
                 'textarea.c','icons.c','icon_map.c','iconx.c','fileicon.c']
        sources=[ROOT/'apps/libdeskui'/s for s in toolkit]
        sources += [ROOT/s for s in ('apps/desktop/compositor.c','apps/desktop/theme.c',
                    'apps/netshare/ui.c','apps/netshare/config.c','apps/netshare/secrets.c','apps/netshare/browser.c',
                    'apps/libprint/print.c', 'tests/host/desktop/print_spawn_stub.c',
                    'apps/netshare/auth.c','third_party/bearssl/src/symcipher/des_ct.c',
                    'third_party/bearssl/src/symcipher/des_ct_cbcenc.c',
                    'third_party/bearssl/src/symcipher/des_support.c','tests/host/net/netshare_ui_test.c')]
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary=Path(tmp)/'ui'
            subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L',
                '-O1','-g','-Wall','-Wextra','-Werror','-pthread','-fsanitize=address,undefined',
                '-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                '-DCP_ROOT="'+tmp+'/spool"',
                '-idirafter'+str(ROOT/'sdk/sysroot-overlay/include'),
                '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'third_party/bearssl/src'),
                '-I'+str(ROOT/'third_party/bearssl/inc'),*icons.defines(),*map(str,sources),'-o',str(binary)],check=True)
            result=subprocess.run([str(binary),tmp,str(frames)])
            actual={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(frames.glob('*.xrgb'))}
            self.assertEqual(actual,json.loads((ROOT/'tests/host/net/netshare-frames.json').read_text()))
            print('PASS seven reviewed Sharing frame SHA-256 pins',flush=True)
            self.assertEqual(result.returncode,0,'Sharing sanitizer process did not complete successfully')

    def test_server(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            binary = Path(tmp) / 'server'
            subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L',
                            '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I'+str(ROOT/'third_party/bearssl/src'),
                            '-I'+str(ROOT/'third_party/bearssl/inc'),
                            '-DCP_ROOT="'+tmp+'/spool"',
                            *[str(ROOT/s) for s in CORE],
                            str(ROOT/'tests/host/net/netshare_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary), tmp], check=True, env={**os.environ, 'TMPDIR': tmp})


if __name__ == '__main__':
    unittest.main()

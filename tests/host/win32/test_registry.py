"""Exact production hives, RPC, registry facade, version and compression."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT))
from scripts.win32 import facades,stubs,census

class RegistryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out=ROOT/'build/host/win32/registry'
        cls.out.mkdir(parents=True,exist_ok=True)
        cls.env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',TMPDIR=str(cls.out))
        cls.program=cls.out/'registry-tests'
        sources=[ROOT/'apps/w32srv'/n for n in ('registry.c','storage.c','defaults.c','directory.c','protocol.c','posix_io.c')]
        sources += [ROOT/'sdk/win32/advapi32'/n for n in ('registry.c','registry_ex.c','security.c','sidstring.c','text.c',
                                                         'identity.c')]  # sec-user-05: GetUserName/privileges
        sources += [ROOT/'sdk/win32/services/bytes.c',ROOT/'sdk/win32/version/version.c',ROOT/'apps/desktop/printconn_exec.c']  # fx-pointprint c20
        sources += [ROOT/'sdk/win32/lz32'/n for n in ('lz32.c','decode.c')]
        sources += [ROOT/'sdk/win32/lz32/mspack'/n for n in ('kwajd.c','szddd.c','lzssd.c','mszipd.c')]
        sources += [ROOT/'tests/host/win32/registry_test.c',ROOT/'tests/host/win32/registry_facades_test.c',
                    ROOT/'tests/host/win32/registry_identity_fixture.c',  # sec-user-05
                    ROOT/'tests/host/win32/registry_shims_fixture.c']  # fx-safedisc round 4: the secdrv@1 SCM
        subprocess.run(['clang','-std=c17','-DW32_HOST_MODEL','-DMSPACK_NO_DEFAULT_SYSTEM','-O1','-g','-Wall','-Wextra','-Werror',
                        '-Wno-unused-parameter','-Wno-sign-compare','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread',
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'sdk/win32/lz32/mspack'),
                        '-I'+str(ROOT/'src/kernel/include'),
                        # fx-d3d89 round 4: the faults case's fixture hive (registry_test.c __wrap_wr_defaults).
                        '-Wl,--wrap=wr_defaults',
                        *map(str,sources),'-o',str(cls.program)],check=True,env=cls.env)
        cls.store=facades.build(cls.out/'builtin')
        cls.image=cls.out/'builtin/version.dll'
        szdd=b'SZDD\x88\xf0\x27\x33At'+struct.pack('<I',5)+b'\x1fhello'
        (cls.out/'szdd.bin').write_bytes(szdd)
        (cls.out/'file.tx_').write_bytes(szdd)
        for method in (0,1,2):
            payload=b'hello' if method==0 else bytes(c^255 for c in b'hello') if method==1 else b'\x1fhello'
            (cls.out/f'kwaj{method}.bin').write_bytes(b'KWAJ\x88\xf0\x27\xd1'+struct.pack('<HHHI',method,18,1,5)+payload)
        # Independent MSZIP encoder, raw DEFLATE wrapped in KWAJ blocks.
        z=zlib.compressobj(wbits=-15);payload=b'CK'+z.compress(b'hello')+z.flush()
        (cls.out/'kwaj4.bin').write_bytes(b'KWAJ\x88\xf0\x27\xd1'+struct.pack('<HHHI',4,18,1,5)+struct.pack('<H',len(payload))+payload+b'\0\0')
        # LZH: five canonical fixed-length Huffman tables (type 0), literal
        # run length 5, then five 8-bit literal codes. MSB-first bitstream.
        bits='0000'*6+'0000'+'00100'+''.join(f'{c:08b}' for c in b'hello')
        bits+='0'*(-len(bits)%8)
        payload=int(bits,2).to_bytes(len(bits)//8,'big')
        (cls.out/'kwaj3.bin').write_bytes(b'KWAJ\x88\xf0\x27\xd1'+struct.pack('<HHHI',3,18,1,5)+payload)

    def execute(self,mode,*args):
        # REGISTRY_EXHAUSTIVE=1: the faults case cuts every byte of the production
        # hive instead of sampling its interior (about 480,000 cuts, about 21.5 h under
        # ASan since the DirectX 8.1 component). fx-d3d89 round 4: REGISTRY_EXHAUSTIVE=k/n
        # runs shard k of n of that walk, each within the 15-minute command cap.
        exhaustive=mode=='faults' and self.env.get('REGISTRY_EXHAUSTIVE','')
        whole=exhaustive=='1'
        # fx-bc-net7 round 4: every component table seeded into new hives (WSH,
        # OLE, Shell, WAB) lengthens each sampled cut's reload; the sampled
        # faults case measured 175-234 s under ASan here, so 180 s
        # failed on load alone. 600 s keeps a hang visible.
        p=subprocess.run([str(self.program),mode,*map(str,args)],capture_output=True,text=True,env=self.env,
                         timeout=86400 if whole else 900 if exhaustive else 600 if mode=='faults' else 180)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS',p.stdout)
        print(p.stdout,end='')
        return p.stdout

    def test_advapi32_shares_the_serialized_service_transport(self):
        # f5-10A amendment 1 item 3: the facade's registry client and USER use
        # the same ntdll w32_server_exchange (FastPebLock over the transaction).
        imports=census.inspect((self.out/'builtin/advapi32.dll').read_bytes())['imports']
        self.assertTrue(any(i['dll'].lower()=='ntdll.dll' and 'w32_server_exchange' in i['symbols'] for i in imports))
    def test_connection_lifetime_client_announcement(self):
        binary=self.out/'service-transport'
        sources=['sdk/win32/ntdll/server.c','sdk/win32/services/bytes.c',
                 'tests/host/win32/service_transport_test.c','apps/registry/broker.c',
                 'sdk/libreg/registry.c','sdk/libreg/storage.c','sdk/libreg/transport.c']
        sources+=['apps/w32srv/'+n+'.c' for n in ('registry','storage','defaults','directory','protocol','posix_io')]
        subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-DW32_HOST_MODEL',
                        '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all','-I'+str(ROOT/'sdk/win32/include'),
                        '-I'+str(ROOT/'src/kernel/include'),*[str(ROOT/s) for s in sources],
                        '-o',str(binary)],check=True)
        with tempfile.TemporaryDirectory(dir=self.out) as path:
            p=subprocess.run([binary,path],capture_output=True,text=True,timeout=20,
                             env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        print(p.stdout,end='')
    def test_user_profiles_identity_and_folders(self):
        # fx-scinst: the reused shell's former C:\\users values repaired at logon.
        self.assertIn('PASS fx-scinst registry: Shell Folders values',self.execute('users'))
    def test_registry_public_api_errors_and_aliases(self):self.execute('basics')
    def test_iso_mount_component(self):self.execute('iso')
    def test_desktop_icon_clsids(self):
        self.assertIn('PASS fx-cxdeskicons production broker',self.execute('desktop-icons'))
    def test_compatibility_reader_and_authorized_writer(self):self.execute('compat')
    def test_all_types_names_and_hive_limits(self):self.execute('limits')
    def test_every_torn_write_byte_and_fsync_stage(self):
        out=self.execute('faults')
        # fx-d3d89 round 4: a fixture hive cut at every byte, the production hive on a prime stride.
        self.assertRegex(out,r'fault fixture hive bytes=\d+ cuts=\d+ \(every byte\) seconds=')
        self.assertIn('PASS registry torn hive writes',out)
    def test_restart_timer_writer_exit_and_identity_lifetime(self):
        out=self.execute('lifecycle')
        self.assertIn('PASS fx-rtfm round 4 RegFile component',out)
        self.assertIn('PASS fx-updatedist UpdatePackage component',out)
    def test_ole_registration_table_matches_the_pinned_dlls(self):
        # fx-bc-w32q round 3: apps/w32srv/ole_defaults.inc is the OLE32,
        # OLEAUT32 and RICHED20 WINE_REGISTRY resources, regenerated exactly.
        sys.path.insert(0, str(ROOT))
        from scripts.win32 import wsh_registration as registration
        pe = Path(os.environ.get('CIUKI_UPPER_PE_DIR', ROOT/'build/win32/upper/pe'))
        if not all((pe/name).is_file() for name in registration.OLE_DLLS):
            self.skipTest('Wine upper DLLs not built')
        self.assertEqual(registration.render_ole(pe), (ROOT/'apps/w32srv/ole_defaults.inc').read_text())
    def test_shell_registration_table_matches_the_pinned_dll(self):
        # fx-bc-w32q round 4: apps/w32srv/shell_defaults.inc is SHELL32's
        # WINE_REGISTRY resources (HKCR and HKLM), regenerated exactly.
        sys.path.insert(0, str(ROOT))
        from scripts.win32 import wsh_registration as registration
        pe = Path(os.environ.get('CIUKI_UPPER_PE_DIR', ROOT/'build/win32/upper/pe'))
        if not all((pe/name).is_file() for name in registration.SHELL_DLLS):
            self.skipTest('Wine upper DLLs not built')
        self.assertEqual(registration.render_shell(pe), (ROOT/'apps/w32srv/shell_defaults.inc').read_text())
    def test_two_process_writers(self):self.execute('concurrent')
    def test_fx_q3resp_atom_process_crash(self):
        with tempfile.TemporaryDirectory(dir=self.out) as path:
            self.execute('atom-crash',path)
    def test_fx_q3resp_atom_journal(self):self.execute('atom-journal')
    def test_fx_acc4_lazy_window_directory(self):self.execute('lazy-directory')
    def test_fx_xprocwin_window_tree(self):self.execute('window-tree')
    def test_malformed_records_and_fragments(self):self.execute('malformed')
    def test_version_resources(self):self.execute('version',self.image)
    def test_version_language_forwarders(self):
        exports={n:e for e in census.inspect(self.image.read_bytes())['exports'] for n in e['names']}
        for name in ('VerLanguageNameA','VerLanguageNameW'):
            self.assertEqual(exports[name]['forwarder'],'kernel32.'+name)
        self.assertTrue({'GetFileVersionInfoA','GetFileVersionInfoW',
                         'GetFileVersionInfoSizeA','GetFileVersionInfoSizeW',
                         'VerFindFileA','VerFindFileW','VerInstallFileA','VerInstallFileW',
                         'VerQueryValueA','VerQueryValueW'} <= exports.keys())
    def test_szdd_and_all_kwaj_methods(self):self.execute('lz',self.out)
    def test_f5_20a_upper_registry_and_security(self):
        out=self.execute('upper')
        self.assertIn('PASS fx-safedisc round 5 ADVAPI32 SCM',out)   # Secdrv stop and delete succeed doing nothing
    def test_f5_20b_nt_delete_key_by_handle(self):self.execute('handle-delete')
    def test_fx_inst_engines_create_ignores_parent_access_mask(self):self.execute('create-under-read-handle')
    def test_fx_oopcom_subkey_delete_checks_the_target(self):self.execute('subkey-delete')
    def test_fx_followups8_separator_only_delete_name(self):
        self.assertIn('PASS fx-followups8 RegDeleteKey of a separator-only name',self.execute('separator-delete'))
    def test_xp_maximum_allowed_for_standard_users(self):self.execute('xp-access')  # sec-user-05
    def test_fx_safedisc_configuration_manager_keys(self):
        # fx-safedisc round 2 (D3): the CD-ROM drives' Windows 98 SE keys, volatile and read-only
        out=self.execute('cd-enum')
        self.assertIn('PASS fx-safedisc round 2 Configuration Manager keys',out)
        self.assertIn('PASS fx-safedisc round 5 HKLM\\Enum parents',out)   # review R2-2

    def test_f5_20a_decided_exports_in_facades(self):
        coverage=json.loads((self.out/'builtin/upper-coverage.json').read_text())
        decisions=[d for d in json.loads((ROOT/'config/wine-upper.json').read_text())['decisions']
                   if d.get('audit','f5-14b')=='f5-14b']
        for dll in ('advapi32.dll','version.dll'):
            expected={d['name']:d['action'] for d in decisions if d['owner']==dll and d['action'] in ('core-implement','core-w21-stub')}
            rows={r['name']:r for r in coverage[dll]}
            self.assertEqual(set(rows),set(expected))
            exports={n for e in census.inspect((self.out/'builtin'/dll).read_bytes())['exports'] for n in e['names']}
            self.assertTrue(set(rows)<=exports)
            # fx-inst-msi: a decided W21 export that the facade implements (ConvertSidToStringSidW, and
            # LookupPrivilegeValueW of sec-user-05) is closed in the record as an implemented core export.
            implemented={d['name'] for d in decisions if d['owner']==dll and
                         str(d.get('f5_20c','')).startswith('closed: implemented core export')}
            for name,row in rows.items():
                w21=expected[name]=='core-w21-stub' and name not in implemented
                self.assertEqual(row['status'],'W21 typed failure' if w21 else 'implemented',name)
        self.assertEqual(len(coverage['advapi32.dll']),47)

    def test_census_exports_and_builtin_store(self):
        self.assertEqual(stubs.verify_store(self.out/'builtin/builtin-store.json'),3)
        coverage=json.loads((self.out/'builtin/coverage.json').read_text())
        # fx-w32exports: 38 census names plus the 214 Windows 98 SE ADVAPI32 4.80
        # exports the facade lacked (scripts/win32/win98_exports.py).
        self.assertEqual({k:len(v) for k,v in coverage.items()},{'advapi32.dll':38+214,'version.dll':7,'lz32.dll':3})
        for dll,rows in coverage.items():
            exports={n for e in census.inspect((self.out/'builtin'/dll).read_bytes())['exports'] for n in e['names']}
            self.assertTrue(set(rows)<=exports)
            # fx-gap61 g61w32r3: the 39 Windows 98 CryptoAPI exports forward to ADVCRYPT.DLL.
            crypt={n:v for n,v in rows.items() if v.startswith('forwarder advcrypt.')}
            if dll=='advapi32.dll':self.assertEqual(crypt,{n:'forwarder advcrypt.'+n for n in facades.CRYPT_FORWARDS})
            else:self.assertEqual(crypt,{})
            self.assertTrue(set(rows.values())-set(crypt.values()) <= {'implemented','W21 stub',
                'forwarder kernel32.VerLanguageNameA','forwarder kernel32.VerLanguageNameW'})
        self.assertEqual(coverage['version.dll']['VerInstallFileA'],'implemented')
        self.assertEqual(coverage['version.dll']['VerFindFileA'],'implemented')
        self.assertTrue(all(v=='implemented' for v in coverage['lz32.dll'].values()))

    def test_upstream_source_pin(self):
        directory=ROOT/'sdk/win32/lz32/mspack'
        pin=json.loads((directory/'UPSTREAM.json').read_text())
        for name,digest in pin['files'].items():self.assertEqual(hashlib.sha256((directory/name).read_bytes()).hexdigest(),digest,name)

if __name__=='__main__':unittest.main()

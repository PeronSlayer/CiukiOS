"""fx-bc shell integration: independent UBSan runs and target compilation.

The existing ASan/LSan suites remain required. These checks also provide
functional evidence on hosts whose sandbox prevents LeakSanitizer inspection.
"""
import importlib.util
from pathlib import Path
import shutil
import os
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

class W32BShellTests(unittest.TestCase):
    def run_case(self, name, sources, args=False, extra_flags=(), env=None):
        out = ROOT/'build/host/fx-bc-w32b'
        out.mkdir(parents=True, exist_ok=True)
        binary = out/name
        command = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                   '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                   '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                   '-Wl,--gc-sections', '-pthread', '-I'+str(ROOT/'src/kernel/include'),
                   '-I'+str(ROOT/'sdk/win32/include'),
                   '-idirafter', str(ROOT/'sdk/sysroot-overlay/include'), *extra_flags]
        if name=='dos-ubsan':
            command += ['-include', str(ROOT/'tests/host/desktop/replay_base.h')]
        subprocess.run([*command, *(str(ROOT/s) for s in sources), '-o', str(binary)], check=True)
        with tempfile.TemporaryDirectory(dir=out) as scratch:
            result = subprocess.run([str(binary), *([scratch] if args else [])],
                                    capture_output=True, text=True, timeout=120, env=env)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS', result.stdout)

    def test_dos_drop_ubsan(self):
        (ROOT/'build/host/g5').mkdir(parents=True, exist_ok=True)
        self.run_case('dos-ubsan', ['apps/desktop/protocol.c', 'apps/desktop/win32_launch.c', 'apps/libdeskui/clipstore.c',
                                  'apps/libdeskui/clipboard.c', 'tests/host/desktop/dos_clipboard_test.c'])

    def test_printer_drop_ubsan(self):
        # Printers is the Point and Print UI too: the same libprint sources and Have Disk media fixture as
        # tests/host/test_printing.py (the maintained ASan build of this suite).
        sources = ['tests/host/desktop/printers_test.c', 'apps/libprint/print.c', 'tests/host/desktop/print_spawn_stub.c', 'apps/libprint/dialog.c',
                   'apps/files/model.c', 'apps/libprint/render.c', 'apps/accessories/acc.c',
                   'apps/accessories/viewer_model.c', 'apps/accessories/viewer_stb.c',
                   'apps/desktop/compositor.c', 'apps/desktop/theme.c', 'apps/desktop/protocol.c']
        sources += ['apps/libprint/pointprint_connect.c', 'apps/libprint/pointprint_native.c',
                    'apps/libprint/pointprint.c', 'apps/libprint/pointprint_package.c',
                    'apps/libprint/pointprint_binary.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c', 'src/kernel/lib/sha256.c']
        sources += ['apps/libprint/pointprint_'+n+'.c' for n in
                    ('local', 'inf', 'media', 'cab', 'copy', 'stage', 'package_stage', 'package_native', 'kwaj', 'store', 'install', 'client')]
        sources += ['apps/logon/logon_proto.c']   # fx-pointprint c20: relay mode maps errors with pp_win32_error (pointprint_client.c)
        sources += ['apps/libprint/w16render.c']   # fx-pointprint c30: Set&up... of a bound printer (cp_setup_start)
        sources += ['apps/libprint/nwcred.c', 'apps/libprint/netprint_netware.c', 'apps/libprint/netprint_order.c', 'apps/libprint/pointprint_ncp.c',
                    'apps/libprint/pointprint_ncp_ipx.c', 'apps/libprint/pointprint_ncp_login.c', 'apps/libprint/pointprint_ncp_sign.c',
                    'apps/libprint/pointprint_ipx_sock.c']   # fx-pointprint c21: Enter Network Password for NetWare (printers main.c)
        sources += ['apps/libprint/netprint_nds.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds.c', 'apps/libprint/pointprint_nds_name.c', 'apps/libprint/pointprint_nds_conn.c', 'apps/libprint/pointprint_nds_login.c',
                    'apps/libprint/pointprint_nds_auth.c']   # fx-pointprint c25: Service for NDS behind the NetWare provider
        sources += ['third_party/bearssl/src/' + n for n in ('int/i31_add.c', 'int/i31_bitlen.c', 'int/i31_decmod.c', 'int/i31_decode.c', 'int/i31_decred.c', 'int/i31_encode.c', 'int/i31_fmont.c',
                    'int/i31_iszero.c', 'int/i31_modpow.c', 'int/i31_montmul.c', 'int/i31_mulacc.c', 'int/i31_muladd.c', 'int/i31_ninv31.c', 'int/i31_reduce.c', 'int/i31_rshift.c',
                    'int/i31_sub.c', 'int/i31_tmont.c', 'int/i32_div32.c', 'int/i31_moddiv.c', 'codec/dec32be.c', 'codec/enc32be.c', 'codec/ccopy.c')]
        sources += ['sdk/win32/lz32/mspack/'+n+'.c' for n in ('kwajd', 'lzssd', 'mszipd', 'lzxd')]
        sources += ['sdk/libzip/'+n+'.c' for n in ('inflate', 'inftrees', 'inffast', 'zutil', 'adler32', 'crc32')]
        sources += ['apps/libdeskui/'+s+'.c' for s in
                    ('draw','widgets','list','menu','dialog','controls','commdlg','textarea','icons','icon_map','iconx','fileicon')]
        sources += ['apps/w32srv/'+n+'.c' for n in ('registry','storage','defaults','directory','protocol','posix_io')]
        out = ROOT/'build/host/fx-bc-w32b'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='media-', dir=out) as media_dir:
            media = Path(media_dir)
            (media/'disk').mkdir()
            vectors = runpy.run_path(str(ROOT/'tests/host/net/pointprint_binary_cases.py'))
            (media/'disk'/'SOURCE.DLL').write_bytes(vectors['ne']())
            vectors = runpy.run_path(str(ROOT/'tests/host/net/pointprint_media_cases.py'))
            (media/'Printer.INF').write_bytes(vectors['media_inf']().replace(b'Authored Printer', b'Authored Laser Printer'))
            env = dict(os.environ, CIUKI_PR_MEDIA=str(media/'Printer.INF'))
            self.run_case('printer-ubsan', sources, extra_flags=['-DHAVE_INTTYPES_H=1', '-I'+str(ROOT/'sdk/win32/lz32/mspack'), '-I'+str(ROOT/'third_party/bearssl/inc'),
                                                                 '-I'+str(ROOT/'third_party/bearssl/src'), '-Wno-sign-compare', '-Wno-implicit-fallthrough'], env=env)

    def test_shortcut_recovery_ubsan(self):
        sources = ['tests/host/desktop/file_operations_test.c', 'tests/host/desktop/fake_vfs.c', 'apps/files/model.c']
        sources += ['apps/w32srv/'+s+'.c' for s in ('registry','storage','defaults','directory','protocol','posix_io')]
        self.run_case('recovery-ubsan', sources, args=True)

    def target_headers(self,out):
        # fx-integfix11: the SDK headers generated from this tree (ciuki/abi.h,
        # firmware_abi.h, input_abi.h, tz*.h, desktop.h, raw.h) by the SDK
        # builder's own generate(), then the overlay, ahead of the installed
        # sysroot: an SDK built from an older tree (a shared copy in a
        # worktree) cannot supply a stale ABI. build_desktop.py refuses such
        # an SDK for the image for the same reason.
        spec=importlib.util.spec_from_file_location('fx_bc_w32b_sdk',ROOT/'sdk/build_sdk.py')
        builder=importlib.util.module_from_spec(spec); spec.loader.exec_module(builder)
        tree=out/'tree-sdk'
        shutil.rmtree(tree,ignore_errors=True)
        for sub in ('include/ciuki','lib','work'): (tree/sub).mkdir(parents=True)
        builder.generate(tree/'include',tree/'lib',tree/'work')
        self.assertEqual((tree/'include/ciuki/abi.h').read_bytes(),(ROOT/'src/kernel/include/ciuki/abi.h').read_bytes())
        return tree

    def test_i686_native_objects(self):
        out = ROOT/'build/host/fx-bc-w32b/native'
        out.mkdir(parents=True, exist_ok=True)
        tree=self.target_headers(out)
        sources = ['apps/files/model.c', 'apps/files/app.c', 'apps/desktop/shell.c',
                   'apps/desktop/desktop.c', 'apps/desktop/client.c', 'apps/desktop/folder.c',
                   'apps/files/registry_transport.c',
                   'apps/desktop/win32_launch.c', 'apps/desktop/win32_native.c',
                   'apps/dosbox/clipboard.c', 'apps/dosbox/dosbox.c',
                   'apps/printers/main.c', 'apps/accessories/viewer_model.c',
                   'apps/accessories/viewer_stb.c', 'apps/libprint/render.c']
        for source in sources:
            with self.subTest(source=source):
                subprocess.run([str(ROOT/'build/tools/ciuki-sdk/bin/ciuki-cc'), '-O2',
                            '-Wall', '-Wextra', '-Werror', '-I'+str(tree/'include'),
                            '-I'+str(ROOT/'sdk/sysroot-overlay/include'), '-I'+str(ROOT/'apps/desktop'),
                            '-I'+str(ROOT/'sdk/win32/include'),
                            '-idirafter'+str(ROOT/'src/kernel/include'), '-c', str(ROOT/source),
                            '-o', str(out/(source.replace('/','_')+'.o'))], check=True)
        print('CHECK fx-bc i686 objects: '+str(len(sources))+' native compilation units; failures reported per source')

    def test_i686_printers_link(self):
        out=ROOT/'build/host/fx-bc-w32b/native'
        out.mkdir(parents=True,exist_ok=True)
        tree=self.target_headers(out)
        # locale.c uses the same pinned upstream private table header as the SDK builder.
        sdk_root=(ROOT/'build/tools/ciuki-sdk/sysroot').resolve().parent
        locale_headers=list((sdk_root/'work').glob('newlib*/newlib/libc/locale/setlocale.h'))
        self.assertEqual(len(locale_headers),1,'prepared newlib locale headers required')
        sources=[ROOT/p for p in ('apps/printers/main.c','apps/files/model.c','sdk/libciuki/locale.c',
            'apps/files/registry_transport.c','apps/libprint/print.c', 'tests/host/desktop/print_spawn_stub.c','apps/libprint/render.c','apps/libprint/dialog.c',
            'apps/accessories/acc.c','apps/accessories/viewer_model.c','apps/accessories/viewer_stb.c',
            'apps/desktop/protocol.c','apps/desktop/compositor.c','apps/desktop/theme.c')]
        # The Point and Print sources of apps/desktop/build_desktop.py (sources["printers"]); the list lagged behind since fx-pointprint.
        sources+=[ROOT/'apps/libprint/pointprint.c']
        sources+=[ROOT/('apps/libprint/pointprint_'+n+'.c') for n in ('copy','stage','native','inf','media','cab','kwaj','binary','package',
            'package_stage','package_native','connect','local','store','install','client')]
        sources+=[ROOT/'apps/logon/logon_proto.c',ROOT/'apps/logon/client_ciuki.c',ROOT/'sdk/pe/pe.c',ROOT/'sdk/win16/ne/ne.c',ROOT/'src/kernel/lib/sha256.c']
        sources+=[ROOT/'apps/libprint/w16render.c']   # fx-pointprint c30: the driver's Setup (cp_setup_start)
        sources+=[ROOT/('apps/libprint/'+n+'.c') for n in ('nwcred','netprint_netware','netprint_order','pointprint_ncp','pointprint_ncp_ipx','pointprint_ncp_login','pointprint_ncp_sign','pointprint_ipx_sock')]   # fx-pointprint c21
        sources+=[ROOT/('apps/libprint/'+n+'.c') for n in ('netprint_nds','netware_config','pointprint_nds','pointprint_nds_name','pointprint_nds_conn','pointprint_nds_login','pointprint_nds_auth')]   # fx-pointprint c25
        sources+=[ROOT/'third_party/bearssl/src'/n for n in ('int/i31_add.c','int/i31_bitlen.c','int/i31_decmod.c','int/i31_decode.c','int/i31_decred.c','int/i31_encode.c','int/i31_fmont.c',
            'int/i31_iszero.c','int/i31_modpow.c','int/i31_montmul.c','int/i31_mulacc.c','int/i31_muladd.c','int/i31_ninv31.c','int/i31_reduce.c','int/i31_rshift.c','int/i31_sub.c',
            'int/i31_tmont.c','int/i32_div32.c','int/i31_moddiv.c','codec/dec32be.c','codec/enc32be.c','codec/ccopy.c')]
        sources+=[ROOT/'sdk/win32/lz32/mspack'/(n+'.c') for n in ('lzxd','kwajd','lzssd','mszipd')]
        sources+=[ROOT/'sdk/libzip'/(n+'.c') for n in ('inflate','inftrees','inffast','zutil','adler32','crc32')]
        sources+=sorted((ROOT/'apps/libdeskui').glob('*.c'))
        binary=out/'printers'
        subprocess.run([str(ROOT/'build/tools/ciuki-sdk/bin/ciuki-cc'),'-O2',
            '-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections',
            '-I'+str(tree/'include'),'-I'+str(ROOT/'sdk/sysroot-overlay/include'),
            '-I'+str(locale_headers[0].parent),'-I'+str(ROOT/'apps/desktop'),'-I'+str(ROOT/'sdk/win32/include'),
            '-DHAVE_INTTYPES_H=1','-I'+str(ROOT/'sdk/win32/lz32/mspack'),
            '-I'+str(ROOT/'third_party/bearssl/inc'),'-I'+str(ROOT/'third_party/bearssl/src'),
            '-idirafter'+str(ROOT/'src/kernel/include'),*map(str,sources),'-lreg','-o',str(binary)],check=True)
        self.assertEqual(binary.read_bytes()[:7],b'\x7fELF\x01\x01\x01')
        print('PASS fx-bc native i686 Printers ELF: complete toolkit/registry/model/spool link, no image build')

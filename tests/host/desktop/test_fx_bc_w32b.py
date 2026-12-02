"""fx-bc shell integration: independent UBSan runs and target compilation.

The existing ASan/LSan suites remain required. These checks also provide
functional evidence on hosts whose sandbox prevents LeakSanitizer inspection.
"""
import importlib.util
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

class W32BShellTests(unittest.TestCase):
    def run_case(self, name, sources, args=False):
        out = ROOT/'build/host/fx-bc-w32b'
        out.mkdir(parents=True, exist_ok=True)
        binary = out/name
        command = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                   '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                   '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                   '-Wl,--gc-sections', '-pthread', '-I'+str(ROOT/'src/kernel/include'),
                   '-I'+str(ROOT/'sdk/win32/include'),
                   '-idirafter', str(ROOT/'sdk/sysroot-overlay/include')]
        if name=='dos-ubsan':
            command += ['-include', str(ROOT/'tests/host/desktop/replay_base.h')]
        subprocess.run([*command, *(str(ROOT/s) for s in sources), '-o', str(binary)], check=True)
        with tempfile.TemporaryDirectory(dir=out) as scratch:
            result = subprocess.run([str(binary), *([scratch] if args else [])],
                                    capture_output=True, text=True, timeout=60)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS', result.stdout)

    def test_dos_drop_ubsan(self):
        (ROOT/'build/host/g5').mkdir(parents=True, exist_ok=True)
        self.run_case('dos-ubsan', ['apps/desktop/protocol.c', 'apps/desktop/win32_launch.c', 'apps/libdeskui/clipstore.c',
                                  'apps/libdeskui/clipboard.c', 'tests/host/desktop/dos_clipboard_test.c'])

    def test_printer_drop_ubsan(self):
        sources = ['tests/host/desktop/printers_test.c', 'apps/libprint/print.c', 'apps/libprint/dialog.c',
                   'apps/files/model.c', 'apps/libprint/render.c', 'apps/accessories/acc.c',
                   'apps/accessories/viewer_model.c', 'apps/accessories/viewer_stb.c',
                   'apps/desktop/compositor.c', 'apps/desktop/theme.c', 'apps/desktop/protocol.c']
        sources += ['apps/libdeskui/'+s+'.c' for s in
                    ('draw','widgets','list','menu','dialog','controls','textarea','icons','icon_map','iconx','fileicon')]
        sources += ['apps/w32srv/'+n+'.c' for n in ('registry','storage','defaults','directory','protocol','posix_io')]
        self.run_case('printer-ubsan', sources)

    def test_shortcut_recovery_ubsan(self):
        sources = ['tests/host/desktop/file_operations_test.c', 'tests/host/desktop/fake_vfs.c', 'apps/files/model.c']
        sources += ['apps/w32srv/'+s+'.c' for s in ('registry','storage','defaults','directory','protocol','posix_io')]
        self.run_case('recovery-ubsan', sources, args=True)

    def test_i686_native_objects(self):
        out = ROOT/'build/host/fx-bc-w32b/native'
        out.mkdir(parents=True, exist_ok=True)
        tree = self.tree_sdk(out)
        sources = ['apps/files/model.c', 'apps/files/app.c', 'apps/desktop/shell.c',
                   'apps/desktop/desktop.c', 'apps/desktop/client.c', 'apps/desktop/folder.c',
                   'apps/files/registry_transport.c',
                   'apps/desktop/win32_launch.c', 'apps/desktop/win32_native.c',
                   'apps/dosbox/clipboard.c', 'apps/dosbox/dosbox.c',
                   'apps/printers/main.c', 'apps/accessories/viewer_model.c',
                   'apps/accessories/viewer_stb.c', 'apps/libprint/render.c']
        for source in sources:
            subprocess.run([str(ROOT/'build/tools/ciuki-sdk/bin/ciuki-cc'), '-O2',
                            '-Wall', '-Wextra', '-Werror', '-I'+str(tree/'include'),
                            '-I'+str(ROOT/'sdk/sysroot-overlay/include'), '-I'+str(ROOT/'apps/desktop'),
                            '-I'+str(ROOT/'sdk/win32/include'),
                            '-idirafter'+str(ROOT/'src/kernel/include'), '-c', str(ROOT/source),
                            '-o', str(out/(source.replace('/','_')+'.o'))], check=True)
        print('PASS fx-bc i686 objects: '+str(len(sources))+' native compilation units')

    def tree_sdk(self, out):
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

    def test_i686_printers_link(self):
        out=ROOT/'build/host/fx-bc-w32b/native'
        out.mkdir(parents=True,exist_ok=True)
        tree=self.tree_sdk(out)
        sources=[ROOT/p for p in ('apps/printers/main.c','apps/files/model.c',
            'apps/files/registry_transport.c','apps/libprint/print.c','apps/libprint/render.c','apps/libprint/dialog.c',
            'apps/accessories/acc.c','apps/accessories/viewer_model.c','apps/accessories/viewer_stb.c',
            'apps/desktop/protocol.c','apps/desktop/compositor.c','apps/desktop/theme.c')]
        sources+=sorted((ROOT/'apps/libdeskui').glob('*.c'))
        binary=out/'printers'
        subprocess.run([str(ROOT/'build/tools/ciuki-sdk/bin/ciuki-cc'),'-O2',
            '-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections',
            '-I'+str(tree/'include'),'-I'+str(ROOT/'sdk/sysroot-overlay/include'),
            '-I'+str(ROOT/'apps/desktop'),'-I'+str(ROOT/'sdk/win32/include'),
            '-idirafter'+str(ROOT/'src/kernel/include'),*map(str,sources),'-lreg','-o',str(binary)],check=True)
        self.assertEqual(binary.read_bytes()[:7],b'\x7fELF\x01\x01\x01')
        print('PASS fx-bc native i686 Printers ELF: complete toolkit/registry/model/spool link, no image build')

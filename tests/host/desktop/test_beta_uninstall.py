"""fx-beta-uninstall production ownership and bounded pagination model."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[3]

class BetaUninstallTests(unittest.TestCase):
    def test_ownership_sdk_compile(self):
        # Compile the native-only call sites against the committed SDK
        # overlay and existing newlib, without invoking a build recipe.
        parent=ROOT/'build/host/beta-uninstall';parent.mkdir(parents=True,exist_ok=True)
        sysroot=ROOT/'build/tools/ciuki-sdk/sysroot/include'
        self.assertTrue((sysroot/'reent.h').is_file(), 'existing Ciuki SDK sysroot required')
        resource=Path(subprocess.check_output(['clang','-print-resource-dir'],text=True).strip())/'include'
        with tempfile.TemporaryDirectory(dir=parent) as temporary:
            for source in ('sdk/libciuki/fileinfo.c','apps/control/programs.c','apps/control/main.c'):
                subprocess.run(['clang','--target=i686-unknown-elf','-march=pentiumpro','-mno-sse','-mno-sse2','-std=c17','-O1',
                                '-ffreestanding','-Wall','-Wextra','-Werror','-D__CIUKIOS__=1',
                                '-D_DEFAULT_SOURCE=1','-D__DYNAMIC_REENT__','-nostdinc',
                                '-isystem',str(resource),'-I'+str(ROOT/'sdk/sysroot-overlay/include'),
                                '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),'-isystem',str(sysroot),
                                '-c',str(ROOT/source),'-o',str(Path(temporary)/Path(source).name)+'.o'],check=True)

    def test_ownership_and_pages(self):
        parent = ROOT / 'build/host/beta-uninstall'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as temporary:
            folder = Path(temporary)
            for name in ('Custom/Shared', 'Custom/Check', 'System', 'mnt/e/Custom', 'Programs/Uninstaller',
                         'Windows/Profiles/u000003e8/Documents/Desktop', 'Windows/Profiles/u000003e9',
                         'Windows/Profiles/u000003e8/AppData/MyApp',
                         'Windows/Profiles/u000003e8/Start Menu/Programs/Pruned/Sub'):
                (folder / name).mkdir(parents=True, exist_ok=True)
            binary = folder / 'test'
            env = dict(os.environ, TMPDIR=temporary)
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-D_POSIX_C_SOURCE=200809L', '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-I' + str(ROOT / 'src/kernel/include'), str(ROOT / 'apps/control/programs.c'),
                            str(ROOT / 'apps/desktop/protocol.c'), str(ROOT / 'tests/host/desktop/beta_uninstall_test.c'),
                            '-Wl,--wrap=unlink,--wrap=rename,--wrap=fsync,--wrap=rmdir', '-o', str(binary)], check=True, env=env)
            result = subprocess.run([binary, folder], capture_output=True, text=True, env=env)
            print(result.stdout, end='', flush=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

if __name__ == '__main__':
    unittest.main()

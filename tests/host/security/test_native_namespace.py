"""fx-layout L3: layout-1 views under the production resolvers and policy.

Links the same production objects as test_file_enforcement.py plus the view
table and the native policy table, on the real FAT/VFS (fake block device).
"""
import os
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/security'
FAT = OUT / 'fat-native-namespace'   # fx-redssys: a private set; fake.c writes the images in place
OWNER = [f'src/kernel/fs/{name}.c' for name in (
    'owner', 'owner_wire', 'owner_store', 'owner_checkpoint', 'owner_roots', 'owner_vfs',
    'security_policy', 'security_path', 'native_policy', 'native_namespace', 'native_activation')]


class NativeNamespaceTests(unittest.TestCase):
    def test_generated_view_table_is_current(self):
        subprocess.run([sys.executable, '-B', str(ROOT / 'scripts/native_layout_views.py'), '--check'], check=True)

    def test_views_address_and_undefined(self):
        self.run_views('address,undefined')

    def test_views_undefined_only(self):
        self.run_views('undefined')

    def run_views(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, TMPDIR=str(OUT))
        subprocess.run(['python3', '-B', str(ROOT / 'tests/host/fs/fixtures.py'), '--out', str(FAT)], check=True, env=env)
        sources = ['tests/host/security/native_namespace_test.c', 'tests/host/proc/signal_legacy.c',
                   'tests/host/proc/media_legacy.c', 'tests/host/proc/desktop_legacy.c',
                   'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c',
                   'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
                   'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
                   'src/kernel/probes/f2_probes_files.c', 'src/kernel/lib/sha256.c',
                   'apps/files/model.c', *OWNER]
        sources.append('src/kernel/vm/dos_identity.c')
        program = OUT / 'native_namespace'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-Wl,--wrap=security_session_profile',
                        f'-fsanitize={sanitizers}', '-fno-sanitize-recover=all',
                        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                        '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                        *[str(ROOT / s) for s in sources], '-o', str(program)], check=True, env=env)
        result = subprocess.run([str(program), str(FAT / 'fat32.img'),
                                 str(FAT / 'fat16.img')],
                                env=env, capture_output=True, text=True, timeout=300)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('L3 native namespace: production native/Win32/legacy resolvers', result.stdout)
        self.assertIn('L3 Win32 listing of C:\\: no dev, mnt or tmp; the Recycle Bin folder with its hidden+system attributes PASS', result.stdout)


if __name__ == '__main__':
    unittest.main()

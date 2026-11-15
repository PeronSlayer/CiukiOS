"""fx-layout R3-5/R3-6: account profile roots on a layout-1 (native) system volume.

ACCOUNT: the production service on the fault-injecting adapters with an OWNER
that reports layout 1 (first boot, creation, collisions, rename, delete and
recreate, enrollment, every CREATE power cut) and owner_kernel.c's staging on
a real directory tree. OWNER: the production kernel store and codecs with the
kernel's layout fact selected by the harness (native_layout_active).
ASan/UBSan and default leak detection are retained.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/security'
SERVICE = ("crypto", "codec", "owner", "bootstrap", "protocol", "store", "service", "migration",
           "persist", "results", "auth", "enrollment", "manifest", "checkpoint", "logon", "recovery")
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
WARN = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror']
OWNER = [f'src/kernel/fs/{name}.c' for name in (
    'owner', 'owner_wire', 'owner_store', 'owner_checkpoint', 'owner_roots', 'security_policy')]


class NativeAccountTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='native-accounts-', dir=OUT)
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.env = dict(os.environ, TMPDIR=cls.tmp.name)
        cls.accounts = Path(cls.tmp.name) / 'native-accounts'
        sources = ['tests/host/security/native_accounts_test.c', 'tests/host/security/fake.c',
                   *[f'apps/accounts/{name}.c' for name in SERVICE], 'apps/accounts/owner_kernel.c',
                   'apps/desktop/users.c', 'src/kernel/lib/sha256.c']
        subprocess.run(['clang', *WARN, '-D_POSIX_C_SOURCE=200809L', *SANITIZE,
                        '-I', str(ROOT / 'apps/accounts'), '-I', str(ROOT / 'apps/desktop'),
                        '-I', str(ROOT / 'sdk/private'), '-I', str(ROOT / 'src/kernel/include'),
                        *[str(ROOT / name) for name in sources], '-pthread', '-o', str(cls.accounts)],
                       check=True, env=cls.env)

    def run_case(self, name, *args):
        result = subprocess.run([str(self.accounts), name, *map(str, args)], text=True, capture_output=True,
                                env=self.env, timeout=600)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS', result.stdout)

    def test_one_root_writer(self):
        self.run_case('helper')

    def test_first_boot_and_management(self):
        self.run_case('first-boot')

    def test_create_power_cuts(self):
        self.run_case('create-cuts')

    def test_enrollment(self):
        self.run_case('enrollment')

    def test_profile_staging(self):
        with tempfile.TemporaryDirectory(prefix='tree-', dir=self.tmp.name) as base:
            self.run_case('staging', base)

    def test_kernel_owner(self):
        program = Path(self.tmp.name) / 'native-owner'
        sources = ['tests/host/security/native_owner_test.c', 'tests/host/proc/signal_legacy.c',
                   'src/kernel/fs/fs_port.c', 'src/kernel/fs/path.c', 'src/kernel/lib/sha256.c',
                   'src/kernel/lib/fmt.c', 'src/kernel/lib/tzrule.c', 'src/kernel/probes/selector.c',
                   'src/kernel/fs/owner_service.c', *OWNER]
        # --wrap: the harness owns the layout fact whether or not the kernel's
        # own definition (native_namespace.c) is part of a later source list.
        subprocess.run(['clang', *WARN, '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-Wl,--wrap=native_layout_active', '-Wl,--wrap=main', *SANITIZE, '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L',
                        '-pthread', '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                        *[str(ROOT / name) for name in sources], '-o', str(program)], check=True, env=self.env)
        result = subprocess.run([str(program)], text=True, capture_output=True, env=self.env, timeout=600)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-layout OWNER', result.stdout)


if __name__ == '__main__':
    unittest.main()

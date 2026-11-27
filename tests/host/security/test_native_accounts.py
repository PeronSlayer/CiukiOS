"""fx-layout R3-5/R3-6: account profile roots on a layout-1 (native) system volume.

ACCOUNT: the production service on the fault-injecting adapters with an OWNER
that reports layout 1 (first boot, creation, collisions, rename, delete and
recreate, enrollment, every CREATE power cut) and owner_kernel.c's staging on
a real directory tree. OWNER: the production kernel store and codecs with the
kernel's layout fact selected by the harness (native_layout_active).
ASan/UBSan and default leak detection are retained.
"""
import os
import hashlib
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import sys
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
        # fx-layout-exec E-8: the kernel's CTBL/CAFR reader is retired; the
        # independent Python decoder below is the oracle of ACCOUNT's table.

    def run_case(self, name, *args):
        result = subprocess.run([str(self.accounts), name, *map(str, args)], text=True, capture_output=True,
                                env=self.env, timeout=600)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS', result.stdout)

    def test_one_root_writer(self):
        self.run_case('helper')

    def test_owner_timeout_diagnostic(self):
        self.run_case('owner-timeout')

    def test_owner_refusal_diagnostic(self):
        self.run_case('owner-refusal')

    def test_owner_slow_batch(self):
        """fx-ownertimeout: an admitted OWNER batch is not abandoned at 5 s."""
        self.run_case('owner-slow-batch')

    def test_management_eagain(self):
        for operation in ('create', 'rename', 'delete', 'password', 'type'):
            sites = ['binding', 'admit', 'allocation', 'database', 'database-rename',
                     'allocation-table', 'finish', 'snapshot-rename', 'bootstrap', 'read-state']
            if operation in ('create', 'delete'):
                sites += ['reserve', 'reserve-after', 'prepare', 'commit', 'intent', 'cleanup', 'stage',
                          'prepared-marker', 'commit-marker', 'done-marker', 'read-intent']
            else:
                sites += ['local', 'local-rename']
            if operation in ('create', 'password'):
                sites += ['entropy']
            for site in sites:
                with self.subTest(operation=operation, site=site):
                    self.run_case('manage-retry', operation, site)

    def test_revocation_during_management_retry(self):
        for site in ('entropy', 'reserve', 'commit'):
            with self.subTest(site=site):
                self.run_case('manage-cancel', site)

    def test_hard_io_failure_after_transient(self):
        self.run_case('manage-hard')

    def test_first_boot_and_management(self):
        table = Path(self.tmp.name) / 'allocations'
        result = subprocess.run([str(self.accounts), 'first-boot', str(table)], text=True, capture_output=True,
                                env=self.env, timeout=600)
        # Decode the emitted bytes even if the sandbox prevents LSan's exit
        # scan; the command's nonzero result remains a test failure below.
        self.assertTrue(table.exists(), result.stdout + result.stderr)
        spec = importlib.util.spec_from_file_location('l5_allocation_wire', ROOT / 'scripts/native_layout_schema.py')
        wire = importlib.util.module_from_spec(spec)
        sys.modules[spec.name] = wire
        spec.loader.exec_module(wire)
        data = table.read_bytes()
        header = wire.decode('table', data[:512])
        self.assertEqual(header['data_sha256'], hashlib.sha256(data[512:]).digest())
        self.assertEqual(header['count'] * 512, len(data) - 512)
        expected_profiles = {}
        for at in range(512, len(data), 512):
            row = wire.decode('allocation', data[at:at + 512])
            self.assertEqual(row['volume'], header['volume'])
            self.assertEqual(row['generation'], header['generation'])
            if row['state'] == 1:
                expected_profiles[row['uid']] = row['root_path'].split(b'\0', 1)[0].decode()
        # The fixture selector consumes the actual ACCOUNT table, including
        # retained roots after renames and retired allocations after deletion.
        import struct
        sys.path.insert(0, str(ROOT / 'scripts/test'))
        import native_paths
        blob = bytearray(64) + data
        blob[:8] = b'CIABLOB1'
        struct.pack_into('<IIQQ', blob, 8, len(blob), 0, header['sequence'], 0)
        blob[32:64] = hashlib.sha256(blob).digest()
        self.assertEqual(native_paths.allocation_profiles([bytes(blob)]), expected_profiles)
        print('L5 CAFR: independent wire decode, original login, retained deleted roots and OWNER stamps PASS', flush=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS', result.stdout)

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

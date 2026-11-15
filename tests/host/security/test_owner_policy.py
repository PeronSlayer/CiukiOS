"""H02: production OWNER, retained subjects, policy and FAT/native resolver."""
import os
import hashlib
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/security'
OWNER = [f'src/kernel/fs/{name}.c' for name in (
    'owner', 'owner_wire', 'owner_store', 'owner_checkpoint', 'owner_roots', 'security_policy')]


class OwnerPolicyTests(unittest.TestCase):
    def compile_run(self, name, sources, args=(), flags=(), timeout=180, marker='H02'):
        OUT.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, TMPDIR=str(OUT))
        command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                   '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs')]
        subprocess.run(command + list(flags) + [str(ROOT / s) for s in sources] + ['-o', str(OUT / name)],
                       check=True, env=env)
        result = subprocess.run([str(OUT / name), *map(str, args)], env=env,
                                capture_output=True, text=True, timeout=timeout)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(marker, result.stdout)

    def test_owner_transactions(self):
        self.compile_run('owner_policy', [
            'tests/host/security/owner_policy_test.c', 'tests/host/proc/signal_legacy.c',
            'src/kernel/fs/fs_port.c', 'src/kernel/fs/path.c', 'src/kernel/lib/sha256.c',
            'src/kernel/lib/fmt.c', 'src/kernel/lib/tzrule.c', 'src/kernel/probes/selector.c',
            'src/kernel/fs/owner_service.c',
            *OWNER])

    def test_resolved_names(self):
        subprocess.run(['python3', '-B', str(ROOT / 'tests/host/fs/fixtures.py')], check=True)
        self.compile_run('owner_names', [
            'tests/host/security/owner_names_test.c', 'tests/host/proc/signal_legacy.c',
            'tests/host/proc/media_legacy.c', 'tests/host/proc/desktop_legacy.c',
            'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c',
            'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
            'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
            'src/kernel/probes/f2_probes_files.c', 'src/kernel/lib/sha256.c',
            'src/kernel/fs/owner_vfs.c', 'src/kernel/fs/security_path.c', *OWNER],
            [ROOT / 'build/host/fs/fat32.img', ROOT / 'build/host/fs/fat16.img'])

    def test_owner_vfs_backend(self):
        subprocess.run(['python3', '-B', str(ROOT / 'tests/host/fs/fixtures.py')], check=True)
        self.compile_run('owner_vfs', [
            'tests/host/security/owner_policy_test.c', 'tests/host/proc/signal_legacy.c',
            'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c',
            'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
            'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
            'src/kernel/lib/sha256.c', 'src/kernel/lib/fmt.c', 'src/kernel/lib/tzrule.c',
            'src/kernel/probes/selector.c', 'src/kernel/fs/owner_vfs.c',
            'src/kernel/fs/owner_service.c', *OWNER],
            [ROOT / 'build/host/fs/fat32.img'], ['-DOWNER_REAL_VFS_TEST', '-Wno-unused-function'])

    def test_native_layout_storage(self, profile=None):
        subprocess.run(['python3', '-B', str(ROOT / 'tests/host/fs/fixtures.py')], check=True)
        external = ROOT / 'build/host/fs/fat16.img'
        before_external = None
        if profile is not None:
            env = dict(os.environ, MTOOLSRC=str(ROOT/'build/host/fs/mtoolsrc'), MTOOLS_SKIP_CHECK='1')
            subprocess.run(['mmd', '-i', str(external), '::/Games', '::/Games/External'], check=True, env=env)
            for name in ('GAME.EXE', 'save.dat'):
                subprocess.run(['mcopy', '-i', str(external), str(ROOT/'build/host/fs/seed.bin'),
                                '::/Games/External/'+name], check=True, env=env)
            with external.open('rb') as stream:
                before_external=hashlib.file_digest(stream,'sha256').digest()
        try:
            self.compile_run('native_layout_storage', [
            'tests/host/fs/test_native_layout.c', 'tests/host/fs/scan.c',
            'tests/host/proc/signal_legacy.c', 'tests/host/proc/media_legacy.c',
            'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
            'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
            'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
            'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
            'src/kernel/drivers/blkpart.c', 'src/kernel/lib/sha256.c', 'src/kernel/fs/native_layout.c',
            'src/kernel/fs/native_layout_io.c', 'src/kernel/fs/native_migration.c', 'src/kernel/fs/native_layout_measure.c',
            'src/kernel/fs/native_layout_update.c'],
                [ROOT / 'build/host/fs/fat32.img', *([] if profile is None else [str(profile)])], timeout=1800)
        finally:
            if before_external is not None:
                with external.open('rb') as stream:
                    self.assertEqual(hashlib.file_digest(stream,'sha256').digest(),before_external,
                                     'migration changed the foreign E: game/save volume')
        # Independently decode the production bytes with the L0 Python oracle.
        import importlib.util
        import sys
        spec = importlib.util.spec_from_file_location('native_layout_l2_wire', ROOT / 'scripts/native_layout_schema.py')
        wire = importlib.util.module_from_spec(spec)
        sys.modules[spec.name] = wire
        spec.loader.exec_module(wire)
        for kind in ('selector', 'checkpoint', 'intent', 'bundle'):
            values = wire.decode(kind, (ROOT / f'build/host/fs/nl-{kind}.bin').read_bytes())
            self.assertEqual(values['volume'], 77)
        if profile is not None:
            selected=wire.decode('selector',(ROOT/'build/host/fs/nl-bridge-selector.bin').read_bytes())
            self.assertEqual((selected['generation'],selected['layout'],selected['state'],selected['previous_generation']),
                             (2,0,1,1))
            detached=wire.decode('bundle',(ROOT/'build/host/fs/nl-bridge-bundle.bin').read_bytes())
            self.assertEqual(detached['generation'],2)

    def test_native_layout_fixture_matrix(self):
        for profile in range(6):
            with self.subTest(profile=profile):
                self.test_native_layout_storage(profile)

    def test_native_layout_storage_barrier(self):
        # Exact production suspend/error harness also named by the kernel
        # runner; retain this runner's inherited sanitizer policy unchanged.
        self.compile_run('native_layout_storage_barrier', [
            'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c',
            'src/kernel/fs/partition.c', 'src/kernel/fs/path.c', 'src/kernel/fs/fat.c',
            'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c',
            'src/kernel/fs/ntfs_fs.c', 'src/kernel/fs/ntfs_ro.c', 'src/kernel/fs/mount.c',
            'src/kernel/drivers/blkpart.c', 'src/kernel/lib/fmt.c',
            'tests/host/fs/test_storage_power_flush.c'], marker='PASS')


if __name__ == '__main__':
    unittest.main()

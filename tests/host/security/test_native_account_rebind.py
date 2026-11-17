"""Physical migration roots, real ACCOUNT/OWNER/FAT and cut-at-device-event tests."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from tests.host.security import test_system_owner as h15

ROOT, SERVICE, OWNER, SANITIZE, WARN = h15.ROOT, h15.SERVICE, h15.OWNER, h15.SANITIZE, h15.WARN


class NativeAccountRebindTests(unittest.TestCase):
    def test_physical_rebind_and_service_restart(self):
        # Independent host FAT fixture; no OS image build or boot.
        standalone = h15.SystemOwnerTests().volume()
        with tempfile.TemporaryDirectory(prefix='native-rebind-', dir=ROOT / 'build/host/security') as tmp:
            tmp = Path(tmp)
            image = tmp / 'volume.img'
            with image.open('wb') as target, standalone.open('rb') as source:
                target.seek(2048 * 512)
                shutil.copyfileobj(source, target)
            env = dict(os.environ, TMPDIR=str(tmp))
            include = [arg for p in ('apps/accounts', 'sdk/private', 'apps/desktop', 'src/kernel/include')
                       for arg in ('-I', str(ROOT / p))]
            objects = []
            user = [f'apps/accounts/{name}.c' for name in SERVICE]
            user += ['apps/accounts/kernel_adapter.c', 'apps/accounts/server.c', 'apps/accounts/owner_kernel.c',
                     'apps/accounts/firstboot.c', 'sdk/private/accounts_link.c', 'apps/desktop/users.c']
            for source in user:
                obj = tmp / (source.replace('/', '_') + '.o')
                subprocess.run(['clang', *WARN, '-D_POSIX_C_SOURCE=200809L', *SANITIZE, *include,
                                '-c', str(ROOT / source), '-o', str(obj)], check=True, env=env)
                objects.append(str(obj))
            kernel = ['tests/host/security/native_rebind_test.c', 'tests/host/proc/signal_legacy.c',
                      'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c',
                      'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
                      'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
                      'src/kernel/lib/sha256.c', 'src/kernel/lib/fmt.c', 'src/kernel/lib/tzrule.c',
                      'src/kernel/probes/selector.c', 'src/kernel/fs/owner_layout_roots.c',
                      'src/kernel/fs/native_plan.c', 'src/kernel/fs/native_layout.c',
                      'src/kernel/fs/native_layout_io.c', 'src/kernel/fs/native_executor.c',
                      'src/kernel/fs/native_namespace.c', 'src/kernel/fs/native_policy.c',
                      'src/kernel/drivers/blkpart.c', 'src/kernel/fs/partition.c', *OWNER]
            program = tmp / 'native-rebind'
            wraps = ('main', 'owner_vfs_backend', 'owner_open', 'vfs_stat', 'vfs_rename',
                     'acct_frame_alloc', 'native_layout_active')
            subprocess.run(['clang', *WARN, '-Wl,--gc-sections', *[f'-Wl,--wrap={s}' for s in wraps],
                            *SANITIZE, '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-Wno-unused-function', *include, '-I', str(ROOT / 'src/kernel/fs'),
                            *[str(ROOT / s) for s in kernel], *objects, '-o', str(program)], check=True, env=env)
            migration = tmp / 'migration.img'
            shutil.copyfile(image, migration)
            for volume, arguments in ((image, []), (migration, ['--executor'])):
                result = subprocess.run([str(program), str(volume), *arguments], capture_output=True, text=True, env=env, timeout=600)
                print('\n'.join(line for line in result.stdout.splitlines() if line.startswith(('PASS ', 'FAIL '))))
                with self.subTest(check='sanitizer-process-exit', mode=arguments):
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                with self.subTest(check='production-fixture', mode=arguments):
                    self.assertIn('PASS native ACCOUNT/OWNER rebind', result.stdout)
                if arguments:
                    with self.subTest(check='executor-integration'):
                        self.assertIn('PASS executor ACCOUNT/OWNER migration', result.stdout)
            # Check the restored FAT with an independent reader, without a copy.
            # fsck.fat has no offset option; mtools walks the partition in place.
            env.update(MTOOLS_SKIP_CHECK='1', MTOOLSRC=str(ROOT / 'build/host/fs/mtoolsrc'))
            listing = subprocess.run(['mdir', '-i', f'{image}@@{2048 * 512}', '-b',
                                      '::/Windows/Profiles/u000003e8/Documents'], capture_output=True, text=True, env=env)
            with self.subTest(check='independent-FAT-reader'):
                self.assertEqual(listing.returncode, 0, listing.stdout + listing.stderr)
                self.assertIn('trial.dat', listing.stdout)
                print('PASS independent mtools reader: inverse profile contains the current trial.dat')
            standalone = h15.SystemOwnerTests().volume()
            with image.open('wb') as target, standalone.open('rb') as source:
                target.seek(2048 * 512)
                shutil.copyfileobj(source, target)
            result = subprocess.run([str(program), str(image), 'create'], capture_output=True,
                                    text=True, env=env, timeout=600)
            print('\n'.join(line for line in result.stdout.splitlines() if line.startswith(('PASS ', 'native CREATE'))))
            with self.subTest(check='native-create'):
                self.assertIn('PASS native CREATE:', result.stdout, result.stdout + result.stderr)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()

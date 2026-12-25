"""H16 (sec-sysvc): SYSTEM services for administrator operations and logs.

Links the production call-99 adapter (proc/syscalls_sysvc.c), the services
(fs/sysvc.c, fs/sysvc_drivers.c), the NDIS package format, the native
syscalls/fd table/POSIX namespace, the legacy VFS tables and the managed-volume
policy/OWNER code on the real FAT/VFS (fake block device, in-memory OWNER
blobs, fake NDIS device observations). Administrator, standard user and Guest
for every service; the direct routes stay refused (K-Q4).
"""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/security'
FAT = OUT / 'fat-system-services'   # fx-redssys: a private set; fake.c writes the images in place
OWNER = [f'src/kernel/fs/{name}.c' for name in (
    'owner', 'owner_wire', 'owner_store', 'owner_checkpoint', 'owner_roots', 'owner_vfs',
    'security_policy', 'security_path', 'sysvc', 'sysvc_drivers',
    'sysvc_jobs')]  # sec-sysvc2: SYSTEM jobs and sealed boot settings


def build(name, fixture, extra=()):
    """The H16 program (shared with test_driver_pack_files.py, fx-ndis
    round 12 decision 4, and the runners that build the same fixture:
    test_policy_coverage.py, test_updateux.py), compiled into its own name
    over a private FAT fixture set: fake.c writes the images in place.
    extra: additional compiler flags (for example -DCIUKI_POLICY_COVERAGE)."""
    OUT.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, TMPDIR=str(OUT))
    subprocess.run(['python3', '-B', str(ROOT / 'tests/host/fs/fixtures.py'), '--out', str(fixture)], check=True, env=env)
    sources = ['tests/host/security/system_services_test.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/security/component_sfc_check.c', 'apps/sysrecovery/sfc.c', 'tests/host/security/update_stubs.c',
               'tests/host/proc/media_legacy.c', 'tests/host/proc/desktop_legacy.c',
               'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c',
               'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
               'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
               'src/kernel/probes/f2_probes_files.c', 'src/kernel/lib/sha256.c',
               'src/kernel/net/ipx_config.c', 'src/kernel/ndis/isa_store.c', 'src/kernel/ndis/isa_cm.c', 'src/kernel/ndis/package.c', 'src/kernel/ndis/config_store.c', 'src/kernel/ndis/setup_files.c', 'src/kernel/ndis/reg_effects.c', 'src/kernel/lib/tzrule.c', *OWNER]
    sources += ['apps/registry/driver_pack.c', 'apps/registry/driver_pack_checkpoint.c', 'apps/registry/driver_pack_capture.c',
                'apps/registry/broker.c', 'apps/control/driver_pack.c',
                'apps/w32srv/registry.c', 'apps/w32srv/storage.c', 'apps/w32srv/defaults.c',
                'apps/w32srv/directory.c', 'sdk/libreg/registry.c', 'sdk/libreg/transport.c']
    program = OUT / name
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-macro-redefined',
                    '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    # The v2 inventories exhaust 32768 saved sectors during
                    # the serial cut matrix. Retain every undo sector; keep
                    # the fake device's pending-write limit unchanged.
                    '-DFAKE_UNDO_LIMIT=131072u',
                    '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                    '-I.', '-Isdk/win32/include',
                    '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'), *extra,
                    *[str(ROOT / s) for s in sources], '-o', str(program)], check=True, env=env, cwd=ROOT)
    return program, env


class SystemServicesTests(unittest.TestCase):
    def test_system_services(self):
        program, env = build('system_services', FAT)
        result = subprocess.run([str(program), str(FAT / 'fat32.img'),
                                 str(FAT / 'fat16.img')],
                                env=env, capture_output=True, text=True, timeout=300)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('H16 sec-sysvc SYSTEM services', result.stdout)
        self.assertIn('PASS fx-safedisc round 8 SFC: a catalogue U record (user data) is accepted and never scanned', result.stdout)
        self.assertIn('fx-ota ssh H16 hold folder:', result.stdout)
        self.assertIn('PASS fx-updatedist round 7:', result.stdout)  # SECRET update folder, READ, reader flag
        self.assertIn('fx-sshfix round 3 H16 power.cfg power_hibernate:', result.stdout)
        # fx-ndis round 30 (Intel ANS stage (b)): components installed without a device.
        self.assertIn('H16 round 30 components:', result.stdout)


if __name__ == '__main__':
    unittest.main()

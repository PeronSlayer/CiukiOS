"""fx-shutdownL: production boot ordering, FAT logs/paging and terminal power."""
import os
from pathlib import Path
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host'
FAT = OUT / 'fs/shutdown-layout'   # fx-redssys: a private set; fake.c writes the images in place
FLAGS = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include')]


class ShutdownLayoutTests(unittest.TestCase):
    def test_shutdown(self):
        OUT.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, TMPDIR=str(OUT))

        def run(args):
            subprocess.run([str(x) for x in args], cwd=ROOT, env=env, check=True)

        def program(name, sources, extra=()):
            exe = OUT / name
            run([*FLAGS, *extra, *[ROOT / s for s in sources], '-o', exe])
            run([exe])

        program('runtime_init_test', ['tests/host/runtime_init_test.c'])
        program('power_runtime_test', ['tests/host/power_runtime_test.c',
                                       'tests/host/security/subject_fixture.c'],
                ['-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections'])
        for name in ('power', 'power_stage', 'power_s5', 'power_sleep', 'storage_power'):
            program(f'{name}_test', [f'tests/host/{name}_test.c'])
        program('power_sdk_test', ['tests/host/power_sdk_test.c'],
                ['-I', str(ROOT / 'sdk/sysroot-overlay/include')])
        program('power_platform_test', ['tests/host/power_platform_test.c',
                                       'src/kernel/core/apm.c', 'src/kernel/core/apm_ports.c'])
        for name in ('bootlog', 'blackbox'):
            program(f'{name}_test', [f'tests/host/{name}_test.c'],
                    ['-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread'])
        run(['python3', '-B', ROOT / 'tests/host/fs/fixtures.py', '--out', FAT])
        fs = ['fs_port', 'blkreq', 'cache', 'partition', 'path', 'fat', 'vfs',
              'fs_ro', 'iso9660', 'ntfs_fs', 'ntfs_ro', 'mount', 'pagefile',
              'native_namespace', 'native_activation', 'scandisk']
        sources = [f'src/kernel/fs/{name}.c' for name in fs]
        sources += ['src/kernel/core/bootlog.c', 'src/kernel/core/blackbox.c',
                    'apps/desktop/settings.c', 'apps/desktop/theme.c',
                    'src/kernel/drivers/blkpart.c', 'src/kernel/probes/fat_probes.c',
                    'src/kernel/lib/sha256.c', 'src/kernel/lib/fmt.c',
                    'tests/host/fs/fake.c', 'tests/host/fs/scan.c',
                    'tests/host/fs/test_shutdown_layout.c']
        exe = OUT / 'fs/test_shutdown_layout'
        run([*FLAGS, '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
             '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
             '-I', ROOT / 'src/kernel/fs', *[ROOT / s for s in sources], '-o', exe])
        run([exe, *[FAT / f'fat{bits}.img' for bits in (32, 12, 16)]])
        # fx-redsw32: build/host/fs is measured by the host_fs_tests artifacts
        # budget; like the shell groups, drop the ASan binaries after a pass.
        exe.unlink()
        # The dismount's lifetime guard is shared with native cwd/fd users
        # and the process-ending phase. Retain their production harnesses
        # in this focused group, under the same runner sanitizer policy.
        base = sources[:-1]
        for name in ('test_storage_namespace', 'test_power_end'):
            run(['python3', '-B', ROOT / 'tests/host/fs/fixtures.py', '--out', FAT])
            extra = ['tests/host/security/subject_fixture.c']
            if name == 'test_power_end':
                extra += [f'src/kernel/fs/{part}.c' for part in
                          ('update', 'update_manifest', 'update_delta')]
            exe = OUT / f'fs/{name}'
            run([*FLAGS, '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                 '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                 '-I', ROOT / 'src/kernel/fs',
                 *[ROOT / s for s in [*base, *extra, f'tests/host/fs/{name}.c']], '-o', exe])
            run([exe, *[FAT / f'fat{bits}.img' for bits in (32, 12, 16)]])
            exe.unlink()
        # fx-integfix11: the private fixture set (72 MB, fx-redssys) is measured by the
        # host_fs_tests artifacts budget whenever host_kernel_tests.sh or unittest ran this
        # module first (456.9 MB > 450 MB), so drop the set after a pass like the ASan binaries.
        shutil.rmtree(FAT)


if __name__ == '__main__':
    unittest.main()

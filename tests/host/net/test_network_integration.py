"""Real native and legacy frontends over the registered network provider."""
from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fx-bc-nw1'
SOURCES = ['tests/host/net/network_integration_test.c',
           'tests/host/proc/signal_legacy.c', 'tests/host/proc/media_legacy.c',
           'tests/host/proc/desktop_legacy.c', 'tests/host/fs/fake.c',
           'src/kernel/probes/f2_probes_files.c'] + [
    'src/kernel/fs/' + n + '.c' for n in (
        'fs_port', 'blkreq', 'cache', 'path', 'fat', 'vfs', 'fs_ro', 'iso9660',
        'network_provider', 'vfs_network')]


def compile_fixture(extra=(), *, profile=False):
    OUT.mkdir(parents=True, exist_ok=True)
    sources = list(SOURCES)
    binary = OUT/'network-integration-test'
    if profile:
        sources[0] = 'tests/host/net/network_profile_test.c'
        sources += ['src/kernel/fs/network_smb.c', 'apps/files/smb_client.c', 'src/kernel/fs/pwl_crypt.c', 'src/kernel/lib/sha256.c']
        binary = OUT/'network-profile-test'
    else:
        sources += ['src/kernel/vm/dos_file.c','src/kernel/vm/dos_unified.c','src/kernel/vm/dos_unified_ifs.c']
    cmd = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
           '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
           '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
           '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
           '-I', str(ROOT/'src/kernel/include'), '-I', str(ROOT/'src/kernel/fs'),
           *[str(ROOT/s) for s in sources], *extra,
           '-o', str(binary)]
    print('COMMAND:', ' '.join(cmd), flush=True)
    subprocess.run(cmd, check=True)
    return binary


class NetworkIntegrationTests(unittest.TestCase):
    def test_frontends(self):
        binary = compile_fixture()
        for mode in ('locks', 'directories', 'drives', 'times', 'mapped', 'searches', 'relative-searches', 'admission', 'printer', None):
            subprocess.run([binary] + ([mode] if mode else []), check=True, timeout=60,
                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_profiles(self):
        binary = compile_fixture(profile=True)
        subprocess.run([binary], check=True, timeout=60,
                       env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))


if __name__ == '__main__':
    unittest.main()

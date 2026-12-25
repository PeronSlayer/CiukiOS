"""Run the existing canonical filesystem groups affected by metadata write-behind.

Reuse their exact compiler/fixture commands; do not maintain a second version
of those groups. No QEMU or OS image. Invoke with nice -n 19.
"""
# SPDX-License-Identifier: GPL-2.0-only
import argparse
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[3]
GROUPS = ('cache', 'cache_reservation', 'cache_writeback', 'fat_transactions',
          'fat_concurrency', 't23_holds', 'cache_adaptive', 'writeback', 'fairness',
          'write_in_place', 'cluster_cursor', 'chaincache', 'w32write', 'vcache', 'fat_legacy', 'artifacts')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('groups', nargs='*', metavar='GROUP')
    args = parser.parse_args()
    if any(group not in GROUPS for group in args.groups): parser.error('unknown canonical group')
    source = (ROOT / 'scripts/test/host_fs_tests.sh').read_text()
    env = dict(os.environ, TMPDIR=str(ROOT / 'build/host/fs'))
    (ROOT / 'build/host/fs').mkdir(parents=True, exist_ok=True)
    (ROOT / 'build/host/fs/mtoolsrc').write_text('default_codepage=437\n')
    subprocess.run(['python3', '-B', 'tests/host/fs/fixtures.py'], cwd=ROOT, env=env, check=True)
    for group in args.groups or GROUPS:
        name = ('run_vcache_tests' if group == 'vcache' else
                'group_compile_fs' if group == 'fat_legacy' else 'group_' + group)
        match = re.search(r'^' + name + r'\(\) \{\n.*?^\}', source, re.M | re.S)
        if not match:
            raise RuntimeError(f'canonical group missing: {name}')
        # The concurrency group normally removes the preceding group's binary.
        # Running it alone still retains the exact canonical command sequence.
        if group == 'fat_concurrency':
            (ROOT / 'build/host/fs/test_fat_transactions').touch(exist_ok=True)
        print('CANONICAL GROUP ' + group, flush=True)
        subprocess.run(['bash', '-euo', 'pipefail', '-c', match.group() + '\n' + name],
                       cwd=ROOT, env=env, check=True, timeout=900 if group == 'fairness' else 300)
        if group == 'fat_legacy':
            subprocess.run(['python3', '-B', 'tests/host/fs/fixtures.py'], cwd=ROOT, env=env, check=True)
            for bits in (12, 16, 32):
                image=f'build/host/fs/fat{bits}.img'
                subprocess.run(['build/host/fs/test_fs', 'fault', image],
                               cwd=ROOT, env=env, check=True, timeout=300)
                subprocess.run(['build/host/fs/test_fs', 'write', image], cwd=ROOT, env=env, check=True, timeout=300)
                subprocess.run(['fsck.fat', '-n', image], cwd=ROOT, env=env, check=True)
                subprocess.run(['python3', '-B', 'tests/host/fs/verify.py', image], cwd=ROOT, env=env, check=True)


if __name__ == '__main__':
    main()

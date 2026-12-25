"""Focused production shutdown/restart/suspend and storage recovery host gates."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import argparse
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs'
COMMON = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
          '-fsanitize=address,undefined', '-ffunction-sections', '-fdata-sections',
          '-Wl,--gc-sections', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
          '-Isrc/kernel/include', '-Isrc/kernel/fs']
FS = [f'src/kernel/fs/{name}.c' for name in
      ('fs_port', 'blkreq', 'cache', 'partition', 'path', 'fat', 'vfs', 'fs_ro',
       'iso9660', 'ntfs_fs', 'ntfs_ro', 'mount')]
EXTRA = ['src/kernel/core/bootlog.c', 'src/kernel/core/blackbox.c',
         'src/kernel/drivers/blkpart.c', 'src/kernel/probes/fat_probes.c',
         'src/kernel/lib/sha256.c', 'src/kernel/lib/fmt.c',
         'tests/host/fs/fake.c', 'tests/host/fs/scan.c']


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    names=('test_storage_power_flush','test_writeback_drained','test_storage_namespace','test_storage',
           'test_log_recovery','test_powercuts','test_update_apply','test_power_end')
    parser.add_argument('names',nargs='*',metavar='NAME')
    # fx-hostfix round 2: the whole test_powercuts run exceeds a 15-minute
    # host-test bound; --part runs its slices (test_powercuts.c main: prelude,
    # cuts:P[:M[:A-[B]]], tail), each after a fresh fixture, in order.
    parser.add_argument('--part',action='append',default=[],metavar='PART',
                        help='a test_powercuts slice (repeatable; only with NAME test_powercuts)')
    args=parser.parse_args()
    if any(name not in names for name in args.names): parser.error('unknown storage gate')
    if args.part and args.names!=['test_powercuts']: parser.error('--part needs exactly the NAME test_powercuts')
    OUT.mkdir(parents=True, exist_ok=True)
    for name in args.names or names:
        sources = FS + EXTRA
        if name in ('test_storage_power_flush', 'test_writeback_drained'):   # sparse FAT32 model
            sources = FS + ['src/kernel/drivers/blkpart.c', 'src/kernel/lib/fmt.c']
        if name in ('test_storage_namespace', 'test_power_end'):
            sources = sources + ['tests/host/security/subject_fixture.c']
        if name in ('test_update_apply', 'test_power_end'):
            sources = sources + [f'src/kernel/fs/{n}.c' for n in
                                 ('update', 'update_manifest', 'update_delta')]
        binary = OUT / name
        run('clang', *COMMON, *sources, f'tests/host/fs/{name}.c', '-o', str(binary))
        images = [] if name in ('test_storage_power_flush', 'test_writeback_drained') else [
            str(OUT / f'fat{bits}.img') for bits in (32, 12, 16)]
        for part in args.part or [None]:
            if images: run('python3', '-B', 'tests/host/fs/fixtures.py')
            run(str(binary), *images, *(('--part', part) if part else ()))
        binary.unlink()


if __name__ == '__main__':
    main()

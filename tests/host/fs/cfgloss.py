"""fx-cfgloss: a rewritten file across restarts (Half-Life's config.cfg).
Three boots of tests/host/fs/cfgloss_paths.c on one FAT32 image of the
production geometry (4 KiB clusters): Win32 CREATE_ALWAYS/TRUNCATE_EXISTING,
the DOS device names CreateFile opens, the legacy VFS (DOS file API)
create/truncate, each boot ending with the Shut Down path (commit, detach).
fsck.fat checks the image after every boot.
SPDX-License-Identifier: GPL-2.0-only
"""
import os
from pathlib import Path
import subprocess
import time

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/cfgloss'
LIMIT = 900  # seconds per step


def run(*args, env=None):
    subprocess.run(args, cwd=ROOT, check=True, timeout=LIMIT, env=env)


def pattern(size, seed):
    return bytes(32 + (i + seed) % 90 for i in range(size))


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/cfgloss_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c']
    binary, image, staging = OUT / 'paths', OUT / 'fat32.img', OUT / 'staging'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=cache_reserve',
        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    env = dict(os.environ, MTOOLS_SKIP_CHECK='1', TZ='UTC')
    try:
        image.write_bytes(b'')
        with image.open('r+b') as f:
            f.truncate(288 * 1024 * 1024)
        run('mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image))
        run('mmd', '-i', str(image), '::/SIERRA', '::/SIERRA/Half-Life', '::/SIERRA/Half-Life/valve', env=env)
        staging.mkdir(exist_ok=True)
        old = time.mktime((2026, 12, 1, 10, 0, 0, 0, 0, -1))
        files = {'config.cfg': pattern(1779, 1), 'empty.cfg': b'', 'trunc.cfg': b'', 'dos.cfg': pattern(500, 9)}
        for name, data in files.items():
            path = staging / name
            path.write_bytes(data)
            os.utime(path, (old, old))
            run('mcopy', '-m', '-i', str(image), str(path), '::/SIERRA/Half-Life/valve/' + name, env=env)
            path.unlink()
        for step in ('boot1', 'boot2', 'boot3'):
            run(str(binary), str(image), step)
            run('fsck.fat', '-n', str(image))
    finally:
        for path in (image, binary):
            path.unlink(missing_ok=True)
        if staging.exists():
            for path in staging.iterdir():
                path.unlink()
            staging.rmdir()


if __name__ == '__main__':
    main()

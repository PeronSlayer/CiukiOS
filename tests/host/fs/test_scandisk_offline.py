"""fx-sshdisk: CHKDSK /F offline repair of a data volume (production storage layer).

No OS image or QEMU: real mkfs.fat volumes behind the shared synthesized MBR
fake (test_storage.c); fsck.fat -n checks the repaired volume.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import os
import subprocess

ROOT = Path(__file__).resolve().parents[3]
ENV = dict(os.environ, MTOOLS_SKIP_CHECK='1', LC_ALL='C.UTF-8')


def run(*args, **kw):
    subprocess.run(args, cwd=ROOT, check=True, env=ENV, **kw)


def main():
    out = ROOT / 'build/host/fs/scandisk-offline'
    out.mkdir(parents=True, exist_ok=True)
    sources = ['src/kernel/fs/' + name + '.c' for name in
               ('fs_port', 'blkreq', 'cache', 'partition', 'path', 'fat', 'vfs',
                'fs_ro', 'iso9660', 'ntfs_fs', 'ntfs_ro', 'mount', 'scandisk')]
    sources += ['src/kernel/core/bootlog.c', 'src/kernel/drivers/blkpart.c',
                'src/kernel/probes/fat_probes.c', 'src/kernel/lib/sha256.c',
                'src/kernel/lib/fmt.c', 'tests/host/fs/fake.c', 'tests/host/fs/scan.c',
                'tests/host/fs/test_scandisk_offline.c']
    binary = out / 'offline'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    c, unused, d = out / 'c.img', out / 'unused.img', out / 'd16.img'
    payload = out / 'payload.bin'
    try:
        for image, mib in ((c, 40), (unused, 2), (d, 16)):
            with image.open('wb') as f:
                f.truncate(mib * 1024 * 1024)
        run('mkfs.fat', '--invariant', '-F', '32', '-s', '1', str(c), stdout=subprocess.DEVNULL)
        run('mkfs.fat', '--invariant', '-F', '12', str(unused), stdout=subprocess.DEVNULL)
        run('mkfs.fat', '--invariant', '-F', '16', '-s', '4', str(d), stdout=subprocess.DEVNULL)
        payload.write_bytes(bytes(range(256)) * 200)
        run('mcopy', '-i', str(d), str(payload), '::KEEP.BIN')
        run(str(binary), str(c), str(unused), str(d))
        run('fsck.fat', '-n', str(d), stdout=subprocess.DEVNULL)
        listing = subprocess.run(['mdir', '-i', str(d), '-b', '::FOUND.000'], cwd=ROOT, env=ENV,
                                 capture_output=True, text=True, check=True).stdout
        assert 'FILE0000.CHK' in listing, listing
        print('PASS offline repair: fsck.fat -n clean, lost chain saved as FOUND.000\\FILE0000.CHK')
    finally:
        for p in (c, unused, d, payload, binary):
            p.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

"""fx-sshdisk Part B: exact free-space count on every FAT path (no QEMU).

Fresh mkfs.fat volumes per case, populated with mtools; the C harness
(tests/host/fs/test_freespace.c) runs the production FAT layer and the
ScanDisk engine over a file-backed device and compares the free count with
the active FAT read raw from the image. fsck.fat -n checks every result.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import os
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/freespace'
ENV = dict(os.environ, MTOOLS_SKIP_CHECK='1', LC_ALL='C.UTF-8')
SOURCES = ['src/kernel/fs/' + n + '.c' for n in
           ('fs_port', 'blkreq', 'cache', 'partition', 'path', 'fat', 'vfs', 'fs_ro', 'iso9660', 'scandisk')]
SOURCES += ['tests/host/fs/fake.c', 'tests/host/fs/test_freespace.c']

# (case, FAT bits, MiB, sectors per cluster)
CASES = [
    ('unknown-full', 32, 40, 1), ('no-fsinfo', 32, 40, 1), ('boot42', 32, 40, 1),
    ('dirty-recovery', 32, 40, 1), ('dirty-recovery', 16, 16, 4), ('boot42', 16, 16, 4),
    ('lazy-census', 32, 600, 8), ('scan-deferred', 32, 40, 1), ('scan-deferred', 16, 16, 4),
    ('scan-deferred', 12, 2, 1), ('removable', 32, 40, 1), ('removable', 32, 72, 1),
    ('removable', 16, 16, 4), ('removable', 12, 2, 1),
]


def run(*args, **kw):
    subprocess.run(args, cwd=ROOT, check=True, env=ENV, **kw)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    binary = OUT / 'test_freespace'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-macro-redefined',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-DFS_HOST',
        '-D_POSIX_C_SOURCE=200809L', '-pthread', '-Isrc/kernel/include', '-Isrc/kernel/fs',
        *SOURCES, '-o', str(binary))
    image = OUT / 'volume.img'
    payload = OUT / 'payload.bin'
    payload.write_bytes(bytes(range(256)) * 300)
    try:
        for case, bits, mib, spc in CASES:
            image.unlink(missing_ok=True)
            with image.open('wb') as f:
                f.truncate(mib * 1024 * 1024)
            run('mkfs.fat', '--invariant', '-F', str(bits), '-s', str(spc), str(image), stdout=subprocess.DEVNULL)
            run('mmd', '-i', str(image), '::DATA')
            for i in range(3):
                run('mcopy', '-i', str(image), str(payload), f'::DATA/F{i}.BIN')
            run(str(binary), case, str(image))
            if case == 'no-fsinfo':  # the case breaks the FSInfo signature on purpose
                print(f'PASS {case} FAT{bits} {mib} MiB')
                continue
            run('fsck.fat', '-n', str(image), stdout=subprocess.DEVNULL)
            print(f'PASS {case} FAT{bits} {mib} MiB: fsck.fat -n clean')
    finally:
        image.unlink(missing_ok=True)
        payload.unlink(missing_ok=True)
        binary.unlink(missing_ok=True)


if __name__ == '__main__':
    main()

"""Skip on real FAT32 fixtures, then the production loader on the saved FAT.
No OS image build or QEMU: NASM code runs in the bounded host executor.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tests/host'))
import test_startup_menu as startup


def main():
    out = ROOT / 'build/host/fs/scandisk-skip'
    out.mkdir(parents=True, exist_ok=True)
    sources = ['src/kernel/fs/' + name + '.c' for name in
               ('fs_port', 'blkreq', 'cache', 'partition', 'path', 'fat', 'vfs',
                'fs_ro', 'iso9660', 'ntfs_fs', 'ntfs_ro', 'mount', 'scandisk')]
    sources += ['src/kernel/core/bootlog.c', 'src/kernel/drivers/blkpart.c',
                'src/kernel/probes/fat_probes.c', 'src/kernel/lib/sha256.c',
                'src/kernel/lib/fmt.c', 'tests/host/fs/fake.c', 'tests/host/fs/scan.c',
                'tests/host/fs/test_scandisk_skip.c']
    binary = out / 'skip'
    def run(*args):
        subprocess.run(args, cwd=ROOT, check=True)
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(binary))
    names = [line.split()[-1] for line in subprocess.check_output(
        ['nm', '-g', '--defined-only', str(binary)], text=True).splitlines() if line.split()]
    assert len(names) == len(set(names)), 'duplicate external symbols'
    startup.StartupMenuTests.setUpClass()
    try:
        loader = startup.StartupMenuTests()
        for size, mode in ((40, 'immediate'), (72, 'lazy')):
            image, evidence = out / 'fixture.img', out / 'fat-sector.bin'
            try:
                with image.open('wb') as f:
                    f.truncate(size * 1024 * 1024)
                run('mkfs.fat', '--invariant', '-F', '32', '-s', '1', str(image))
                run(str(binary), str(image), mode, str(evidence))
                fat = evidence.read_bytes()
                m = loader.autoscan(fat, keys=[(30, 27, 1)])
                assert m.flags() == startup.model.CBI_F_SCANDISK_SKIP
                m = loader.autoscan(fat)
                assert m.flags() & startup.model.CBI_F_SCANDISK
                assert 'not shut down properly' in m.joined()
                print(f'PASS {mode}: production loader offers ScanDisk on next boot after Skip/shutdown')
            finally:
                image.unlink(missing_ok=True)
                evidence.unlink(missing_ok=True)
    finally:
        startup.StartupMenuTests.tearDownClass()
    sparse = out / 'settle'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=fs_normal_page_alloc',
        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs',
        *(s for s in sources[:-1] if s != 'src/kernel/probes/fat_probes.c'),
        'tests/host/fs/test_scandisk_settle.c', '-o', str(sparse))
    run(str(sparse))
    # fx-t23logs D3: a clean large C: is trusted (FSInfo), a dirty one checked.
    clean = out / 'clean'
    run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
        '-Isrc/kernel/include', '-Isrc/kernel/fs',
        *(s for s in sources[:-1] if s != 'src/kernel/probes/fat_probes.c'),
        'tests/host/fs/test_clean_mount.c', '-o', str(clean))
    run(str(clean))
    binary.unlink()
    sparse.unlink()
    clean.unlink()


if __name__ == '__main__':
    main()

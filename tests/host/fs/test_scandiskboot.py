"""fx-scandiskboot sparse large-volume production-worker qualification.

Use host_fs_tests.sh --scandiskboot for the common lock/sanitizer policy.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def main():
    with tempfile.TemporaryDirectory(prefix='scandiskboot-', dir=ROOT / 'build/host/fs') as tmp:
        sources = ['src/kernel/fs/' + name + '.c' for name in
                   ('fs_port', 'blkreq', 'cache', 'partition', 'path', 'fat', 'vfs',
                    'fs_ro', 'iso9660', 'ntfs_fs', 'ntfs_ro', 'mount', 'disklease')]
        sources += ['src/kernel/core/bootlog.c', 'src/kernel/drivers/blkpart.c',
                    'src/kernel/lib/sha256.c', 'src/kernel/lib/fmt.c']
        cases = ('test_scandiskboot', 'test_mount_budget', 'test_storage_census')
        selected = sys.argv[1:] or cases
        assert all(name in cases for name in selected)
        for name in selected:
            binary = Path(tmp) / name
            wrap = [] if name == 'test_mount_budget' else ['-Wl,--wrap=fs_normal_page_alloc']
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', *wrap,
                            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources,
                            f'tests/host/fs/{name}.c', '-o', str(binary)], cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True)


if __name__ == '__main__':
    main()

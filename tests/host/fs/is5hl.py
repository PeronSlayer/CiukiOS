"""Production Win32 destination/copy fixtures; no PE execution or boot image."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from scripts.test import iso_directory  # noqa: E402


def main(shortcuts=None):
    out = ROOT / 'build/host/fs/is5hl'
    out.mkdir(parents=True, exist_ok=True)
    sources = ['tests/host/fs/is5hl_paths.c', 'tests/host/proc/signal_legacy.c',
               'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
               'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
               'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
               'src/kernel/fs/iso9660.c', 'src/kernel/drivers/blkpart.c',
               'tests/host/fs/fake.c', 'src/kernel/probes/f2_probes_files.c']
    binary = out / 'paths'
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                    '-Wl,--wrap=cache_reserve', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L',
                    '-pthread', '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources,
                    '-o', str(binary)], cwd=ROOT, check=True)
    images = [out / 'c.img', out / 'e.img']
    cd_image = out / 'hlcd.iso'
    try:
        # Independently formatted sparse fixtures; neither shares a backing
        # file with the other partition or the filesystem runner's fixtures.
        for index, (image, mib) in enumerate(zip(images, (40, 48))):
            with image.open('wb') as target:
                target.truncate(mib * 1024 * 1024)
            subprocess.run(['mkfs.fat', '--invariant', '-F', '32', '-s', '1',
                            '-R', '160', '-i', f'00C1A00{index+1}', '-n', 'IS5_' + 'CE'[index],
                            str(image)], cwd=ROOT, check=True)
        # fx-hlacc3 round 3: an authored Joliet disc with the launcher's
        # mixed-case layout (no game payload).
        source = out / 'cd-src'
        shutil.rmtree(source, ignore_errors=True)
        (source / 'DirectX').mkdir(parents=True)
        (source / 'Media/previews/media').mkdir(parents=True)
        (source / 'valve.ico').write_bytes(bytes(range(256)) * 18 + bytes(102))
        (source / 'DirectX/D3DRM.DLL').write_bytes(b'MZ' + bytes(8998))
        (source / 'Media/previews/media/hw.mpg').write_bytes(bytes(3000))
        iso_directory.build(source, cd_image)
        subprocess.run([binary, *images, cd_image, *([shortcuts] if shortcuts else [])], cwd=ROOT, check=True,
                       timeout=90)
        for image in images:
            subprocess.run(['fsck.fat', '-n', image], cwd=ROOT, check=True)
    finally:
        for path in [binary, *images, cd_image]:
            path.unlink(missing_ok=True)
        shutil.rmtree(out / 'cd-src', ignore_errors=True)


if __name__ == '__main__':
    main(Path(sys.argv[1]) if len(sys.argv)>1 else None)

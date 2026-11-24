#!/usr/bin/env python3
"""Native DRM node over the production POSIX fd/syscall host fixture.

Uses only small FAT unit-test fixtures, never a CiukiOS image. ASan/UBSan
with default leak detection; --ubsan is an independent functional tier.
"""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[2]
out=ROOT/'build/host/mesa-files';out.mkdir(parents=True,exist_ok=True)
fixtures=out/'fat'   # fx-redssys: a private set; fake.c writes the images in place
subprocess.run([sys.executable,str(ROOT/'tests/host/fs/fixtures.py'),'--out',str(fixtures)],check=True)
san='undefined' if '--ubsan' in sys.argv else 'address,undefined'
flags=['-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-fsanitize='+san,'-fno-sanitize-recover=undefined',
 '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread',
 '-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT/'src/kernel/fs')]
units=['tests/host/mesa_files_test.c','tests/host/proc/signal_legacy.c','tests/host/proc/media_legacy.c',
 'tests/host/proc/desktop_legacy.c','src/kernel/fs/fs_port.c','src/kernel/fs/blkreq.c','src/kernel/fs/cache.c',
 'src/kernel/fs/path.c','src/kernel/fs/fat.c','src/kernel/fs/vfs.c','src/kernel/fs/fs_ro.c','src/kernel/fs/iso9660.c',
 'tests/host/fs/fake.c','src/kernel/probes/f2_probes_files.c']
binary=out/'files_test'
subprocess.run(['clang',*flags,*[str(ROOT/u) for u in units],'-o',str(binary)],check=True)
subprocess.run([str(binary),str(fixtures/'fat32.img'),str(fixtures/'fat16.img')],check=True)

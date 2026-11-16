"""Compile the changed kernel/native units; read an installed SDK, never modify it."""
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def main():
    sdk = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build/tools/ciuki-sdk'
    manifest = json.loads((sdk / 'manifest.json').read_text())
    cc = manifest['tools']['clang']['path']
    flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
    out = ROOT / 'build/host/fs'
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='scandiskboot-target-', dir=out) as tmp:
        work = Path(tmp)
        env = dict(os.environ, TMPDIR=tmp)
        headers = work / 'include/ciuki'
        headers.mkdir(parents=True)
        (headers / 'abi.h').symlink_to(ROOT / 'src/kernel/include/ciuki/abi.h')
        for name in ('fat', 'mount'):
            subprocess.run([cc, *flags, '-I', str(ROOT / 'src/kernel/include'), '-c',
                            str(ROOT / f'src/kernel/fs/{name}.c'), '-o', str(work / f'{name}.o')],
                           check=True, env=env)
        subprocess.run([cc, *flags, '-I', str(ROOT / 'src/kernel/include'), '-c',
                        str(ROOT / 'src/kernel/proc/syscalls_recovery.c'), '-o', str(work / 'recovery-kernel.o')],
                       check=True, env=env)
        resource = subprocess.check_output([cc, '-print-resource-dir'], text=True).strip()
        for name in ('sdk/libciuki/recovery.c', 'apps/desktop/desktop.c', 'apps/desktop/shell.c'):
            subprocess.run([cc, *manifest['flags'], '--sysroot=' + str(sdk / 'sysroot'),
                            '-nostdinc', '-isystem', str(sdk / 'sysroot/include'),
                            '-isystem', resource + '/include', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-I', str(work / 'include'), '-I', str(ROOT / 'sdk/sysroot-overlay/include'),
                            '-I', str(ROOT / 'sdk/win32/include'), '-idirafter', str(ROOT / 'src/kernel/include'),
                            '-c', str(ROOT / name), '-o', str(work / (name.replace('/', '-') + '.o'))],
                           check=True, env=env)
    print('PASS i686: FAT, mount, recovery syscall, SDK wrapper, desktop and tray; canonical kernel frame limits')


if __name__ == '__main__':
    main()

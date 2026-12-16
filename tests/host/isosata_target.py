"""Compile the native-only storage paths with canonical kernel flags, no image."""
# SPDX-License-Identifier: GPL-2.0-only
import ast
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
scope = {'ROOT': ROOT}
for node in ast.parse((ROOT / 'scripts/build_kernel.py').read_text()).body:
    if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and t.id in
            ('KERNEL_FRAME_LIMIT', 'CFLAGS') for t in node.targets):
        exec(compile(ast.Module(body=[node], type_ignores=[]), '<canonical-flags>', 'exec'), scope)
parent = ROOT / 'build/host'
parent.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix='isosata-target-', dir=parent) as tmp:
    for unit in ('fs/fat', 'fs/mount', 'fs/disklease', 'drivers/disk_dev', 'proc/posixpath',
                 'core/bootinfo', 'core/main'):
        subprocess.run(['clang', *scope['CFLAGS'], '-I', 'src/kernel/include', '-c',
                        f'src/kernel/{unit}.c', '-o', str(Path(tmp) / (unit.replace('/', '-') + '.o'))],
                       cwd=ROOT, check=True)
print('PASS fx-isosata canonical target compilation: FAT/conversion, mount, lease, raw devctl, namespace, bootinfo, entry')

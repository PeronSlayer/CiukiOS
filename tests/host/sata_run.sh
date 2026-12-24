#!/usr/bin/env bash
# fx-sata: independent register/media models, native ownership and donor oracles.
# The caller controls ASAN_OPTIONS; leak detection is never disabled here.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$root"
mkdir -p build/host
nice -n 19 python3 -B tests/host/sata_sources_test.py
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -I src/kernel/include -I tests/host/sata_linux \
    tests/host/sata_controller_test.c tests/host/sata_pdc_oracle.c src/kernel/drivers/sata_controller.c src/kernel/drivers/ata_eh.c \
    src/kernel/drivers/ata_quirks.c -o build/host/sata_controller_test
nice -n 19 build/host/sata_controller_test
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -I src/kernel/include \
    tests/host/sata_native_test.c -o build/host/sata_native_test
nice -n 19 build/host/sata_native_test
nice -n 19 python3 -B - <<'PY'
import ast, collections, subprocess
from pathlib import Path
# Compile with the canonical flags without invoking the image builder.
tree = ast.parse(Path('scripts/build_kernel.py').read_text())
scope = {'ROOT': Path.cwd()}
for node in tree.body:
    if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and t.id in ('KERNEL_FRAME_LIMIT', 'CFLAGS') for t in node.targets):
        exec(compile(ast.Module(body=[node], type_ignores=[]), '<canonical-flags>', 'exec'), scope)
for unit in ('sata_controller', 'sata_native', 'ata', 'ata_chipset', 'ata_highpoint', 'ata_eh'):
    subprocess.run(['clang', *scope['CFLAGS'], '-I', 'src/kernel/include', '-c', f'src/kernel/drivers/{unit}.c',
                    '-o', f'build/host/{unit}-target.o'], check=True)
subprocess.run(['clang', *scope['CFLAGS'], '-I', 'src/kernel/include', '-c', 'src/kernel/core/devices.c',
                '-o', 'build/host/sata-devices-target.o'], check=True)
objects = [f'build/host/{unit}-target.o' for unit in ('sata_controller', 'sata_native', 'ata', 'ata_chipset', 'ata_highpoint', 'ata_eh')]
symbols = collections.Counter()
for obj in objects:
    for row in subprocess.check_output(['nm', '-g', '--defined-only', obj], text=True).splitlines():
        fields = row.split()
        if len(fields) == 3:
            symbols[fields[2]] += 1
assert all(n == 1 for n in symbols.values()), symbols
print('PASS SATA target objects: no duplicate external definitions')
PY

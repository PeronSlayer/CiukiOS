"""Whole pinned pixman and the production Render bridge for DDX fixtures.

Uses test_xddx_render.py's library sanitizer exceptions, with the compiler's
actual host long width. Test code retains all its own checks.
"""
from pathlib import Path
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]
XDDX = ROOT / 'src/kernel/drivers/video/xddx'


def objects(common, out):
    p = runpy.run_path(str(XDDX / 'pixman_build.py'))
    t = runpy.run_path(str(ROOT / 'tests/host/test_xddx_pixman.py'))
    top = p['extract'](ROOT / 'build/external')
    includes = p['generate'](out, top)
    config = out / 'gen/pixman-config.h'
    config.write_text(config.read_text().replace('#define SIZEOF_LONG 4', '#define SIZEOF_LONG __SIZEOF_LONG__'))
    result = []
    for i, source in enumerate(p['library_sources'](top)):
        obj = out / f'pixman-{i}.o'
        subprocess.run(['clang', *common, *t['LIBRARY_SANITIZER_EXEMPTIONS'],
                        *t['UNIT_SANITIZER_EXEMPTIONS'].get(source.name, []),
                        *p['PROJECT_FLAGS'], *includes, '-c', str(source), '-o', str(obj)], check=True)
        result.append(obj)
    bridge = out / 'render_pixman.o'
    subprocess.run(['clang', *common, '-Wall', '-Wextra', '-Werror', *includes,
                    '-I', str(XDDX / 'include'), '-c', str(XDDX / 'render_pixman.c'),
                    '-o', str(bridge)], check=True)
    return [*result, bridge]


def unique(objects):
    seen = {}
    rows = subprocess.check_output(['llvm-nm', '-g', '--defined-only', *map(str, objects)], text=True)
    for line in rows.splitlines():
        fields = line.split()
        if len(fields) != 3 or fields[1] not in 'ABCDGRST':
            continue
        name = fields[2]
        if name == '___asan_globals_registered' and fields[1] == 'C':
            continue
        if name in seen:
            raise RuntimeError(f'duplicate external definition before localization: {name}')
        seen[name] = True
    print(f'DDX/server/libdrm/pixman: {len(seen)} unique external definitions before localization PASS', flush=True)

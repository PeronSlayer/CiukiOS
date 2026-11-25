#!/usr/bin/env python3
"""Pristine pinned newlib math compilation views; see PATCHES.md."""
from pathlib import Path
import hashlib
import json
import re
import sys
ROOT = Path(__file__).resolve().parent.parent

def main():
    if sys.argv[1:] not in ([], ['--check']):
        raise SystemExit('usage: generate.py [--check]')
    record = json.loads((ROOT / 'UPSTREAM.json').read_text())
    expected = {record['archive']: record['archive_sha256'], **record['files']}
    sums = dict(reversed(l.split('  ', 1)) for l in (ROOT / 'SHA256SUMS').read_text().splitlines())
    if sums != expected:
        raise SystemExit('newlib math manifest mismatch')
    actual = {str(p.relative_to(ROOT)) for p in (ROOT / 'upstream').rglob('*') if p.is_file()}
    actual |= {'COPYING.NEWLIB', 'COPYING.LIBGLOSS'}
    if actual != set(record['files']):
        raise SystemExit('newlib math source inventory mismatch')
    for name, digest in expected.items():
        if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            raise SystemExit('newlib math hash mismatch: ' + name)
    for name in sorted(record['files']):
        if not name.endswith('.c') or name.endswith('math_err.c'):
            continue
        render(name, record, check='--check' in sys.argv)
    render('upstream/common/fdlibm.h', record, check='--check' in sys.argv)
    print(f'newlib math: archive and {len(record["files"])} pristine files verified; '
          f'{sum(n.endswith(".c") and not n.endswith("math_err.c") for n in record["files"])} source views and fdlibm header current')

def render(name, record, check):
    data = (ROOT / name).read_text()
    data = re.sub(r'(?m)^([ \t]*#[ \t]*include\b[^\n]*)$', r'// xddx compilation vocabulary: \1', data)
    label = 'newlib-4.5.0.20241231/' + record['original_paths'][name]
    prefix = '/* GENERATED: pristine source with include vocabulary replaced; see PATCHES.md. */\n'
    if name.endswith('.c'):
        prefix += '#include "xddx_libm.h"\n'
    prefix += '#line 1 "' + label + '"\n'
    output = prefix + data
    dest = ROOT / 'ciuki/gen' / Path(name).name
    if check:
        if not dest.is_file() or dest.read_text() != output:
            raise SystemExit('stale newlib math view: ' + str(dest))
    else:
        dest.parent.mkdir(exist_ok=True)
        dest.write_text(output)

if __name__ == '__main__':
    main()

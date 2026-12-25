#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Private Voodoo views: preserve fdlibm exponent bits without signed-shift UB."""
import hashlib
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
CHANGES = {
    'e_pow.c': ('j += (n<<20);', 'j += ((uint32_t)n << 20);'),
    'e_sqrt.c': ('ix0 += (m <<20);', 'ix0 += ((uint32_t)m << 20);'),
}


def generate(check=False):
    sums = dict((line.split('  ', 1)[1], line.split('  ', 1)[0])
                for line in (ROOT / 'SHA256SUMS').read_text().splitlines())
    for name, (old, new) in CHANGES.items():
        path = 'upstream/newlib/libm/math/' + name
        data = (ROOT / path).read_bytes()
        if hashlib.sha256(data).hexdigest() != sums[path]:
            raise ValueError('changed original source: ' + path)
        text = data.decode('ascii')
        if text.count(old) != 1:
            raise ValueError('changed original exponent expression: ' + path)
        result = ('/* MODIFIED by CiukiOS on 2026-12-20: unsigned exponent-field shift;\n'
                  ' * complete original fdlibm body and notices retained. See PATCHES.md. */\n' +
                  text.replace(old, new))
        result = '\n'.join(line.rstrip() for line in result.splitlines()) + '\n'
        output = ROOT / 'ciuki/gen' / name
        if check:
            if not output.is_file() or output.read_text() != result:
                raise ValueError('stale ' + str(output))
        else:
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_text(result)


if __name__ == '__main__':
    generate('--check' in sys.argv)

"""Whole Newlib 4.5.0.20241231 numeric conversions on the native heap.

Original algorithms and notices stay intact. Only platform includes,
private symbols, reentrancy storage and C-locale transport are adapted.
"""
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
UPSTREAM = ROOT / 'third_party/newlib-xddx-math/upstream/newlib/libc/stdlib'
UNITS = ('strtod.c', 'dtoa.c', 'mprec.c', 'gdtoa-gethex.c', 'gdtoa-hexnan.c')


def sources():
    out = ROOT / 'build/external/newlib-xddx-numeric/upstream'
    out.mkdir(parents=True, exist_ok=True)
    for name in (*UNITS, 'mprec.h', 'gdtoa.h'):
        text = (UPSTREAM / name).read_text()
        text = re.sub(r'^#include [^\n]*', lambda m: m[0] if m[0] in
                      ('#include "mprec.h"', '#include "gdtoa.h"') else '', text, flags=re.M)
        if name == 'strtod.c':
            old = '__int64_t L = (__int64_t)aadj;'
            if text.count(old) != 1:
                raise SystemExit('Newlib int64 conversion context changed')
            text = text.replace(old, '__int64_t L = xddx_numeric_i64(aadj);')
        text = '#include "numeric_config.h"\n' + text
        target = out / name
        if not target.is_file() or target.read_text() != text:
            target.write_text(text)
    return [out / n for n in UNITS]

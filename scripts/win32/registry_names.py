"""fx-regcase: registry key and value names compare as Windows compares them.

The identity rule of the generators that merge registration rows into the default hives (wsh_registration,
msi, wine_dx81, wine_help): one UTF-16 code unit at a time after the Windows XP uppercase table, the rule the
registry itself applies (sdk/libreg/upcase.h ciuki_reg_name_same, used by apps/w32srv wr_equal and sdk/libreg
reg_name_equal). The table is read from that header, so the generators and the registry share one copy;
tests/host/test_registry_names.py checks this function against the C one for every BMP unit.

Only identity uses this rule. The generators keep their established output order (str.casefold), which decides
the order rows are seeded in, not which names are the same.
SPDX-License-Identifier: MIT"""
from functools import lru_cache
from pathlib import Path
import re

HEADER = Path(__file__).resolve().parents[2] / 'sdk/libreg/upcase.h'
ROW = re.compile(r'\{0x([0-9a-f]{4}), 0x([0-9a-f]{4}), (\d+), (-?\d+)\}')


@lru_cache(maxsize=1)
def table():
    """{unit: uppercase unit} for every BMP unit the Windows XP table changes."""
    text = HEADER.read_text()
    body = text[text.index('runs[] = {'):text.index('};', text.index('runs[] = {'))]
    out = {}
    for first, last, step, delta in ROW.findall(body):
        for unit in range(int(first, 16), int(last, 16) + 1, int(step)):
            out[unit] = unit + int(delta)
    if len(out) != 636:
        raise ValueError('unexpected uppercase table in %s: %d mappings' % (HEADER, len(out)))
    return out


def name_key(name):
    """The text two registry names share exactly when the registry treats them as one name."""
    up = table()
    return ''.join(chr(up.get(ord(c), ord(c))) for c in name)

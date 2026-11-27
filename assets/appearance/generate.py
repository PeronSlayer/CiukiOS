#!/usr/bin/env python3
"""Reproduce the runtime catalogue from retained upstream records (no network)."""
# SPDX-License-Identifier: MIT
import json
from pathlib import Path
import re
import struct

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
COLOURS = ('Scrollbar Background ActiveTitle InactiveTitle Menu Window WindowFrame MenuText '
           'WindowText TitleText ActiveBorder InactiveBorder AppWorkspace Hilight HilightText '
           'ButtonFace ButtonShadow GrayText ButtonText InactiveTitleText ButtonHilight '
           'ButtonDkShadow ButtonLight InfoText InfoWindow ButtonAlternateFace HotTrackingColor '
           'GradientActiveTitle GradientInactiveTitle').split()


def records():
    inf = (HERE / 'reactos-classic.inf').read_text()
    ros = {}
    for sid, cid, colour in re.findall(r'New Schemes\\(\d+)\\Sizes\\0","Color #(\d+)",0x00010001,(0x[0-9a-fA-F]+)', inf):
        value = int(colour, 16) & 0xffffff
        ros.setdefault(int(sid), {})[int(cid)] = ((value & 255) << 16) | (value & 0xff00) | (value >> 16)
    metrics = {}
    standard = None
    for line in (HERE / 'winpaletter-classic.txt').read_text().splitlines():
        if line.startswith('#'):
            continue
        name, *fields = line.split('|')
        values = dict(field.split('=', 1) for field in fields)
        if name == 'Windows Classic (98)':
            standard = [int(''.join(f'{int(v):02x}' for v in values[key].split()), 16)
                        if key in values else ros[14][i] for i, key in enumerate(COLOURS)]
        else:
            metrics[name] = values
    # Keep the six original G23 selector indices stable; append the other entries.
    shared = 'Maple, Plum, Rainy Day, Slate, Teal and Wheat'
    specs = [
        ('Windows Standard', 14, 'Windows Default (9x & NT4 - Normal)'),
        ('High Contrast Black', 6, 'High Contrast Black, #1 & #2 (Normal)'),
        ('High Contrast White', 7, 'High Contrast White (Normal)'),
        ('Desert', 16, 'Desert (Normal)'), ('Rainy Day', 13, shared + ' (Normal)'),
        ('Ciuki Blue', None, None), ('Brick', 1, 'Brick (Normal)'), ('Eggplant', 2, 'Eggplant (Normal)'),
        ('High Contrast #1', 4, 'High Contrast Black, #1 & #2 (Normal)'),
        ('High Contrast #2', 5, 'High Contrast Black, #1 & #2 (Normal)'),
    ]
    for label, sid in [('High Contrast Black', 6), ('High Contrast White', 7), ('High Contrast #1', 4), ('High Contrast #2', 5)]:
        for size in ['large', 'extra large']:
            family = 'High Contrast White' if sid == 7 else 'High Contrast Black, #1 & #2'
            specs.append((f'{label} ({size})', sid, f'{family} ({size.title()})'))
    specs += [('Lilac', 8, 'Lilac (Normal)'), ('Lilac (large)', 8, 'Lilac (Large)'),
              ('Maple', 9, shared + ' (Normal)'), ('Marine (high color)', 10, 'Marine (Normal)'),
              ('Plum (high color)', 11, shared + ' (Normal)'), ('Pumpkin (large)', 12, 'Pumpkin (Large)'),
              ('Red, White, and Blue (VGA)', 22, 'Red, White and Blue (Normal)'),
              ('Rose', 15, 'Rose (Normal)'), ('Rose (large)', 15, 'Rose (Large)'),
              ('Slate', 18, shared + ' (Normal)'), ('Spruce', 3, 'Spruce (Normal)'),
              ('Storm (VGA)', 19, 'Storm (Normal)'), ('Teal (VGA)', 20, shared + ' (Normal)'),
              ('Wheat', 21, shared + ' (Normal)'),
              ('Windows Standard (large)', 14, 'Windows Default (9x & NT4 - Large)'),
              ('Windows Standard (extra large)', 14, 'Windows Default (9x & NT4 - Extra Large)')]
    result = []
    for name, sid, metric in specs:
        if sid is None:
            result.append(dict(name=name, colours=[0] * 29, sizes=[0] * 11, fonts=[]))
            continue
        key = metric if metric.startswith('Windows Default') else 'Classic Scheme - ' + metric
        values = metrics[key]
        ncm = bytes(map(int, (values.get('NonclientMetrics') or values['NonClientMetrics']).split()))
        icon = bytes(map(int, values['IconMetrics'].split()))
        u32 = lambda data, offset: struct.unpack_from('<I', data, offset)[0]
        fonts = []
        for data, offset in [(ncm, 24), (ncm, 92), (ncm, 160), (ncm, 220), (ncm, 280), (icon, 16)]:
            height = struct.unpack_from('<i', data, offset)[0]
            family = data[offset + 28:offset + 60].split(b'\0')[0].decode('ascii')
            fonts.append(dict(family=family, points=(abs(height) * 72 + 48) // 96,
                              style=(1 if u32(data, offset + 16) >= 700 else 0) | (2 if data[offset + 20] else 0)))
        sizes = ([u32(ncm, offset) for offset in [4, 8, 20, 88, 156]] + [u32(icon, 4), u32(icon, 8)]
                 + [u32(ncm, offset) for offset in [12, 16, 84, 152]])
        colours = standard if sid == 14 else [ros[sid][i] for i in range(29)]
        result.append(dict(name=name, ros_id=sid, metric=key, colours=colours, sizes=sizes, fonts=fonts))
    assert len(result) == 34 and len({r['name'] for r in result}) == 34
    return result


def header():
    out = ['/* SPDX-License-Identifier: GPL-2.0-or-later',
           ' * Generated by assets/appearance/generate.py. Colour data: ReactOS contributors;',
           ' * metrics and Windows Classic (98): Copyright (c) 2022–2026 Abdelrhman-AK (MIT).',
           ' * Sources and retained notices: assets/appearance/README.md. Do not edit. */',
           '#ifndef CIUKI_CLASSIC_SCHEMES_DATA_H', '#define CIUKI_CLASSIC_SCHEMES_DATA_H',
           '#include <stdint.h>', '#define CLASSIC_SCHEMES 34', '#define CLASSIC_NAME_MAX 64',
           'struct classic_font { const char *source_face; uint8_t points, style; };',
           'struct classic_scheme { const char *name; uint32_t colour[29]; uint8_t size[11]; struct classic_font font[6]; uint8_t contrast; };',
           'static const struct classic_scheme classic_schemes[CLASSIC_SCHEMES] = {']
    for r in records():
        out += ['    { ' + json.dumps(r['name']) + ',',
                '      {' + ','.join(f'0x{x:06x}u' for x in r['colours']) + '},',
                '      {' + ','.join(map(str, r['sizes'])) + '},',
                '      {' + (','.join('{%s,%d,%d}' % (json.dumps(f['family']), f['points'], f['style']) for f in r['fonts']) or '{0,0,0}') + '}, ' + str(int(r['name'].startswith('High Contrast'))) + ' },']
    return '\n'.join(out + ['};', '#endif', ''])


if __name__ == '__main__':
    target = ROOT / 'apps/desktop/classic_schemes_data.h'
    import sys
    if '--check' in sys.argv:
        assert target.read_text() == header(), 'Generated classic scheme data is stale'
    else:
        target.write_text(header())

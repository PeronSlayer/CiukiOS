"""Compare production selections to retained upstream records, independently of the generator."""
# SPDX-License-Identifier: MIT
import csv
from pathlib import Path
import re
import struct
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
DATA = ROOT / 'assets/appearance'
COLOURS = ('Scrollbar Background ActiveTitle InactiveTitle Menu Window WindowFrame MenuText '
           'WindowText TitleText ActiveBorder InactiveBorder AppWorkspace Hilight HilightText '
           'ButtonFace ButtonShadow GrayText ButtonText InactiveTitleText ButtonHilight '
           'ButtonDkShadow ButtonLight InfoText InfoWindow ButtonAlternateFace HotTrackingColor '
           'GradientActiveTitle GradientInactiveTitle').split()
# Catalogue provenance; every record is checked, not just representative colours.
SOURCES = {
    'Windows Standard': 14, 'Desert': 16, 'Rainy Day': 13, 'Brick': 1, 'Eggplant': 2,
    'High Contrast Black': 6, 'High Contrast White': 7, 'High Contrast #1': 4, 'High Contrast #2': 5,
    'Lilac': 8, 'Maple': 9, 'Marine (high color)': 10, 'Plum (high color)': 11,
    'Pumpkin (large)': 12, 'Red, White, and Blue (VGA)': 22, 'Rose': 15, 'Slate': 18,
    'Spruce': 3, 'Storm (VGA)': 19, 'Teal (VGA)': 20, 'Wheat': 21,
}


def source_data():
    colours = {}
    for line in (DATA / 'reactos-classic.inf').read_text().splitlines():
        row = next(csv.reader([line]))
        if len(row) < 5 or not row[2].startswith('Color #'):
            continue
        scheme = int(row[1].split('\\')[3])
        rgb = int(row[4], 16).to_bytes(4, 'little')[:3]
        colours.setdefault(scheme, {})[int(row[2][7:])] = int.from_bytes(rgb, 'big')
    metrics, standard = {}, {}
    for line in (DATA / 'winpaletter-classic.txt').read_text().splitlines():
        if line.startswith('#'):
            continue
        name, *fields = line.split('|')
        values = dict(part.split('=', 1) for part in fields)
        if name == 'Windows Classic (98)':
            standard = {key: int.from_bytes(bytes(map(int, value.split())), 'big') for key, value in values.items()}
        else:
            metrics[name] = {key.lower(): bytes(map(int, value.split())) for key, value in values.items()}
    return colours, standard, metrics


def metric_name(name):
    size = 'Extra Large' if '(extra large)' in name else 'Large' if '(large)' in name else 'Normal'
    if name.startswith('Windows Standard'):
        return f'Windows Default (9x & NT4 - {size})'
    if name.startswith('High Contrast'):
        family = 'High Contrast White' if name.startswith('High Contrast White') else 'High Contrast Black, #1 & #2'
    elif name in ('Maple', 'Plum (high color)', 'Rainy Day', 'Slate', 'Teal (VGA)', 'Wheat'):
        family = 'Maple, Plum, Rainy Day, Slate, Teal and Wheat'
    elif name == 'Red, White, and Blue (VGA)':
        family = 'Red, White and Blue'
    else:
        family = name.split(' (')[0]
    return f'Classic Scheme - {family} ({size})'


def ratio(fg, bg):
    def luminance(colour):
        channels = [(colour >> shift & 255) / 255 for shift in (16, 8, 0)]
        linear = [c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4 for c in channels]
        return sum(c * weight for c, weight in zip(linear, (.2126, .7152, .0722)))
    a, b = sorted((luminance(fg), luminance(bg)))
    return (b + .05) / (a + .05)


class ClassicSchemesTests(unittest.TestCase):
    def test_source_tables_metrics_and_persistence(self):
        folder = ROOT / 'build/host/classic-schemes'
        folder.mkdir(parents=True, exist_ok=True)
        binary = folder / 'classic-schemes'
        subprocess.run(['python3', str(DATA / 'generate.py'), '--check'], check=True)
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-I' + str(ROOT / 'apps/desktop'),
                        *[str(ROOT / p) for p in ('tests/host/desktop/classic_schemes_test.c',
                                                 'apps/desktop/settings.c', 'apps/desktop/theme.c')],
                        '-o', str(binary)], check=True)
        output = subprocess.run([binary], check=True, capture_output=True, text=True).stdout
        colours, standard, metrics = source_data()
        seen, hc, contrasts = {}, {}, []
        for line in output.splitlines():
            fields = line.split('|')
            if fields[0] == 'HC':
                hc[fields[1]] = int(fields[2])
                continue
            index, name, table, sizes, fonts = fields
            base = name if name in SOURCES else re.sub(r' \((?:extra )?large\)$', '', name)
            sid = SOURCES[base]
            expected = [standard.get(key, colours[sid][i]) if sid == 14 else colours[sid][i]
                        for i, key in enumerate(COLOURS)]
            actual = [int(c, 16) for c in table.split(',')]
            self.assertEqual(actual, expected, name)
            metric = metrics[metric_name(name)]
            ncm, icon = metric['nonclientmetrics'], metric['iconmetrics']
            number = lambda data, offset: int.from_bytes(data[offset:offset+4], 'little')
            expected_sizes = ([number(ncm, o) for o in (4, 8, 20, 88, 156)]
                              + [number(icon, o) for o in (4, 8)]
                              + [number(ncm, o) for o in (12, 16, 84, 152)])
            self.assertEqual(list(map(int, sizes.split(','))), expected_sizes, name)
            expected_fonts = []
            for data, off in [(ncm, 24), (ncm, 92), (ncm, 160), (ncm, 220), (ncm, 280), (icon, 16)]:
                height = abs(struct.unpack_from('<i', data, off)[0])
                expected_fonts += [(height * 3 + 2) // 4, (number(data, off+16) >= 700) | (bool(data[off+20]) << 1)]
            self.assertEqual(list(map(int, fonts.split(','))), expected_fonts, name)
            seen[name] = int(index)
            if name.startswith('High Contrast'):
                pairs = [(8, 5), (7, 4), (9, 2), (14, 13), (18, 15), (23, 24), (17, 15), (19, 3), (26, 5)]
                values = [ratio(actual[f], actual[b]) for f, b in pairs]
                self.assertTrue(all(value >= 4.5 for value in values[:6]), name)
                # Original disabled green on white is 1.37:1; do not recolour it.
                self.assertAlmostEqual(values[6], 1.37219 if sid == 7 else 15.304, places=3)
                contrasts.append(name + '|' + '|'.join(f'{value:.3f}' for value in values))
        self.assertEqual(len(seen), 33)
        self.assertEqual(len(hc), 12)
        for name, index in hc.items():
            self.assertEqual(index, seen[name])
        (folder / 'contrast-ratios.txt').write_text('Scheme|Window|Menu|Caption|Selection|Button|Tooltip|Disabled|Inactive caption|Link\n' + '\n'.join(contrasts) + '\n')

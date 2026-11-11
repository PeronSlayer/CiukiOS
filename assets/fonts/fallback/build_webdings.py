"""Offline OFL semantic Webdings replacement; requires FontTools 4.68.0.

fx-bc-acc1 FT-6. The Webdings byte -> Unicode identities are Unicode N4384's
annex mapping (webdings-map.tsv). Outlines come only from the unchanged Noto
Sans Symbols 2, Noto Sans Symbols and Noto Sans Math inputs (.source files,
SIL OFL 1.1). No Microsoft or Wine outlines are used. Line, decoration and
embedding metrics are the Wingdings replacement's (wingdings-metrics.json), so
both symbol faces share one line layout; per-glyph advances follow the source.
"""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import json
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from fontTools.ttLib.tables._c_m_a_p import CmapSubtable

HERE = Path(__file__).resolve().parent
SOURCES = ('NotoSansSymbols2', 'NotoSansSymbols', 'NotoSansMath')


def repertoire():
    rows = {}
    for line in (HERE / 'webdings-map.tsv').read_text().splitlines():
        if line and not line.startswith('#'):
            byte, unicode, _ = line.split('\t')
            code = int(byte, 16)
            if code in rows:
                raise ValueError('duplicate symbol byte')
            rows[code] = int(unicode, 16)
    if set(rows) != set(range(0x20, 0x100)) - {0x7f}:
        raise ValueError('unexpected Webdings repertoire')
    return rows


def build(output):
    record = json.loads((HERE / 'UPSTREAM.json').read_text())
    for name in [n + '.source' for n in SOURCES] + ['webdings-map.tsv', 'wingdings-metrics.json']:
        if hashlib.sha256((HERE / name).read_bytes()).hexdigest() != record['files'][name]:
            raise ValueError('changed symbol input: ' + name)
    metrics = json.loads((HERE / 'wingdings-metrics.json').read_text())
    upem = metrics['units_per_em']
    ascent, descent = metrics['os2']['usWinAscent'], metrics['os2']['usWinDescent']
    sources = [TTFont(HERE / (n + '.source')) for n in SOURCES]
    try:
        maps = [f.getBestCmap() for f in sources]
        sets = [f.getGlyphSet() for f in sources]
        order, glyphs, advances, cmap = ['.notdef'], {}, {}, {}

        def copy_glyph(name, source, source_name, advance):
            glyph_set = sets[source]
            bounds = BoundsPen(glyph_set)
            glyph_set[source_name].draw(bounds)
            pen = TTGlyphPen(None)
            if bounds.bounds is not None:
                x0, y0, x1, y1 = bounds.bounds
                scale = min(upem / sources[source]['head'].unitsPerEm, (advance - 64) / max(1, x1 - x0),
                            (ascent + descent - 128) / max(1, y1 - y0))
                tx = (advance - (x0 + x1) * scale) / 2
                ty = max(0, -descent + 64 - y0 * scale)
                ty = min(ty, ascent - 64 - y1 * scale)
                recording = DecomposingRecordingPen(glyph_set)
                glyph_set[source_name].draw(recording)
                recording.replay(TransformPen(pen, (scale, 0, 0, scale, tx, ty)))
            glyph = pen.glyph()
            glyphs[name] = glyph
            glyph.recalcBounds(None)
            advances[name] = (advance, getattr(glyph, 'xMin', 0))

        copy_glyph('.notdef', 0, '.notdef', 1024)
        for byte, cp in sorted(repertoire().items()):
            # The first input that has the authoritative identity; never a merely similar symbol.
            source = next((i for i, m in enumerate(maps) if cp in m), None)
            if source is None:
                raise ValueError(f'no licensed outline for U+{cp:04X}')
            name = f'wb{byte:02X}'
            source_name = maps[source][cp]
            advance = min(metrics['max_advance'], round(
                sources[source]['hmtx'].metrics[source_name][0] * upem / sources[source]['head'].unitsPerEm))
            copy_glyph(name, source, source_name, max(advance, 512))
            order.append(name)
            cmap[0xf000 + byte] = name

        font = FontBuilder(upem, isTTF=True)
        font.setupGlyphOrder(order)
        font.setupCharacterMap(cmap)
        symbol = CmapSubtable.newSubtable(4)
        symbol.platformID, symbol.platEncID, symbol.language = 3, 0, 0
        symbol.cmap = cmap
        font.font['cmap'].tables = [symbol]
        font.setupGlyf(glyphs)
        font.setupHorizontalMetrics(advances)
        font.setupHorizontalHeader(**metrics['hhea'])
        font.setupOS2(**metrics['os2'], ulCodePageRange1=0x80000000,
                      ulCodePageRange2=0, usWeightClass=400, usWidthClass=5)
        font.font['OS/2'].panose.bFamilyType = 5  # decorative / symbol
        font.setupNameTable({
            'familyName': 'Webdings', 'styleName': 'Regular',
            'uniqueFontIdentifier': 'CiukiWebSymbols-1.000',
            'fullName': 'Webdings', 'psName': 'CiukiWebSymbols',
            'version': 'Version 1.000; Ciuki semantic replacement',
            'copyright': 'Copyright 2022 The Noto Project Authors (https://github.com/notofonts/symbols, https://github.com/notofonts/math)',
            'description': 'Ciuki Web Symbols. OFL outlines semantically mapped for Webdings documents; no Microsoft outlines.',
            'licenseDescription': 'Licensed under the SIL Open Font License, Version 1.1. See NOTO-SYMBOLS-OFL.txt and NOTO-MATH-OFL.txt.',
            'licenseInfoURL': 'https://openfontlicense.org/',
        }, mac=False)
        for name in font.font['name'].names:
            name.platEncID = 0  # agree with the symbol cmap
        font.setupPost(**metrics['post'])
        font.font['head'].created = font.font['head'].modified = 2082844800 + 1723464000
        font.font.recalcTimestamp = False
        font.font.save(output)
    finally:
        for source in sources:
            source.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=HERE / 'webdings.ttf')
    build(parser.parse_args().output)

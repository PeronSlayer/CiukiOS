"""fx-syscolor round 2: the reused Wine 10.0 COMDLG32 (Explorer-style Open
box) and COMCTL32 (tab, report list view, tree view, progress, track bar) on
the H1 game-exec host (production PE DLLs and USER32, w32srv window model,
stand-in desktop), under the four schemes of the dialogs host frames: Ciuki
Blue and Platinum as a fresh profile has them, High Contrast Black chosen as
the scheme and accessibility High Contrast White over Ciuki Blue. The stand-in
desktop sends USER the same appearance record the desktop sends
(apps/desktop/settings.c cfg_win32_appearance through
tests/host/desktop/syscolor_dump.c; harness option "appearance="), dumps the
open windows when a box has been idle and closes it with Alt+F4.

  nice -n 19 python3 -B -m unittest tests.host.win32.wine.test_syscolor_frames

The PNGs go to build/codex/fx-syscolor-frames/wine-<scheme>-<open|controls>.png
for review by eye. Host evidence on the production DLLs, not a guest run.

Round 3 (lead decision 4): the eight frames are pinned by the SHA-256 of their
pixels in syscolor-frames-goldens.json, as the dialogs suite's scheme frames
(tests/host/win32/dialogs/syscolor-goldens.json). After reviewing a changed
frame by eye, re-pin with CIUKI_SYSCOLOR_PIN_WINE_FRAMES=1.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

from scripts.win32 import installer_fixture
from tests.host.win32.dialogs.test_dialogs import png
from tests.host.win32.wine import test_filedlg as fd

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build/host/win32/syscolor-frames'
SOURCE = ROOT / 'tests/win32/fixtures/comctl32/schemes.c'
GOLDENS = Path(__file__).resolve().parent / 'syscolor-frames-goldens.json'
REVIEW = ROOT / 'build/codex/fx-syscolor-frames'
IMPORTS = {name: 'user32' for name in ('SendMessageA', 'GetDlgItem', 'DialogBoxIndirectParamA', 'EndDialog',
                                       'GetSysColor')}
IMPORTS.update({'InitCommonControls': 'comctl32', 'GetOpenFileNameA': 'comdlg32'})
IMPORTS['GetLastError'] = 'kernel32'
SCHEMES = ('ciuki-blue', 'platinum', 'hc-black', 'hc-white')
LINE = re.compile(r'^SCHEMES open=(-?\d+) controls=(-?\d+) colours=([0-9a-f,]+)\r?$', re.M)


def records():
    """{tag: (appearance hex, caption flag)}, from the desktop's own mapping (syscolor_dump.c). fx-xprocwin
    round 4: the flag is DESK_INPUT_SKIN_CAPTION, which the desktop sends with the record."""
    dump = OUT / 'syscolor-dump'
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'apps/desktop'),
                    str(ROOT / 'tests/host/desktop/syscolor_dump.c'), str(ROOT / 'apps/desktop/settings.c'),
                    str(ROOT / 'apps/desktop/theme.c'), '-o', str(dump)], check=True)
    text = subprocess.run([str(dump)], check=True, capture_output=True, text=True).stdout.strip()
    pairs = dict(item.split('=', 1) for item in text.split(';'))
    return {tag: (value.split(':')[0], value.split(':')[1] == '1') for tag, value in pairs.items()}


def colours(hexrecord):
    """The 29 COLORREFs USER answers for a record (apps/desktop/appearance.h ap_colour_slot)."""
    probe = OUT / 'syscolor-record'
    header = ROOT / 'apps/desktop/appearance.h'
    # fx-xprocwin round 6: a probe built against an older appearance.h decodes records wrongly.
    if not probe.exists() or probe.stat().st_mtime < header.stat().st_mtime:
        source = OUT / 'syscolor-record.c'
        source.write_text('#include <stdio.h>\n#include "appearance.h"\n'
                          'int main(int c,char **v){struct appearance a;if(c!=2||!ap_decode(&a,v[1]))return 1;'
                          'for(int k=0;k<29;k++){unsigned x=ap_colour(&a,k);'
                          'printf("%06x%s",((x&255)<<16)|(x&0xff00)|(x>>16),k<28?",":"\\n");}return 0;}\n')
        subprocess.run(['clang', '-std=c17', '-O1', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'apps/desktop'),
                        str(source), '-o', str(probe)], check=True)
    return subprocess.run([str(probe), hexrecord], check=True, capture_output=True, text=True).stdout.strip()


def ppm(path):
    """(width, height, BGRX bytes) of a P6 frame the adapter wrote."""
    data = path.read_bytes()
    match = re.match(rb'P6\n(\d+) (\d+)\n255\n', data)
    width, height = int(match[1]), int(match[2])
    rgb = data[match.end():match.end() + width * height * 3]
    bgrx = bytearray(width * height * 4)
    bgrx[0::4], bgrx[1::4], bgrx[2::4] = rgb[2::3], rgb[1::3], rgb[0::3]
    return width, height, bytes(bgrx)


class SchemeFrameTests(unittest.TestCase):
    def test_wine_open_box_and_common_controls_under_four_schemes(self):
        OUT.mkdir(parents=True, exist_ok=True)
        fd.OUT.mkdir(parents=True, exist_ok=True)
        folder = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, folder, ignore_errors=True)
        image = installer_fixture.authored_pe(folder, 'schemes.exe', SOURCE, IMPORTS)
        schemes = records()
        self.assertEqual(set(schemes), set(SCHEMES))
        REVIEW.mkdir(parents=True, exist_ok=True)
        record, pinned = {}, {}
        for tag in SCHEMES:
            with self.subTest(scheme=tag):
                root = folder / tag / 'root'
                service = fd.services(self, root)
                shutil.copyfile(image, root / 'C/TEST/schemes.exe')
                run = folder / tag / 'run'
                (run / 'q3-frames').mkdir(parents=True)
                work = Path.cwd()
                os.chdir(run)  # the adapter writes its frames into ./q3-frames
                try:
                    child = service.start_adapter(
                        ['game-exec', 'C:\\TEST\\schemes.exe', '"C:\\TEST\\schemes.exe"',
                         'defaults=3000,2 answers=## gdiframes=1 appearance=' + schemes[tag][0] +
                         (' appearancecaption=1' if schemes[tag][1] else '')],
                        'C:\\TEST\\schemes.exe', cwd='C:\\TEST')
                    try:
                        code, output = child.finish(240)
                    except subprocess.TimeoutExpired:
                        child.log.seek(0)
                        code, output = None, child.log.read().decode('utf-8', errors='replace')
                finally:
                    os.chdir(work)
                (OUT / (tag + '.log')).write_text(output)
                line = LINE.search(output)
                self.assertIsNotNone(line, output[-4000:])
                # Both boxes were closed by Alt+F4 (Cancel), and the program read the scheme's colours.
                self.assertEqual((line[1], line[2]), ('0', '2'), output[-4000:])
                self.assertEqual(line[3], colours(schemes[tag][0]))
                self.assertEqual(code, 0, output[-4000:])
                self.assertNotIn('unhandled exception', output)
                want = [int(v, 16) for v in line[3].split(',')]
                face, window, highlight = want[15], want[5], want[13]
                for press, kind in ((1, 'open'), (2, 'controls')):
                    frames = sorted((run / 'q3-frames').glob('e%03d*.ppm' % press))
                    self.assertTrue(frames, (tag, kind, sorted(p.name for p in (run / 'q3-frames').iterdir())))
                    # The box is the largest window open before the press.
                    width, height, raw = max((ppm(p) for p in frames), key=lambda f: f[0] * f[1])
                    pixels = {}
                    for i in range(0, len(raw), 4):
                        c = raw[i + 2] | raw[i + 1] << 8 | raw[i] << 16   # COLORREF
                        pixels[c] = pixels.get(c, 0) + 1
                    name = 'wine-%s-%s' % (tag, kind)
                    (REVIEW / (name + '.png')).write_bytes(png(width, height, raw))
                    record[name] = {'width': width, 'height': height,
                                    'face': pixels.get(face, 0), 'window': pixels.get(window, 0),
                                    'highlight': pixels.get(highlight, 0)}
                    pinned[name] = hashlib.sha256(raw).hexdigest()
                    # The dialog face and the list/edit window colour are the scheme's.
                    self.assertGreater(pixels.get(face, 0), 5000, (name, record[name]))
                    self.assertGreater(pixels.get(window, 0), 1000, (name, record[name]))
                    if kind == 'controls':
                        # The progress bar's chunks are COLOR_HIGHLIGHT (the unfocused list view's
                        # LVS_SHOWSELALWAYS row is drawn in COLOR_3DFACE, as on Windows).
                        self.assertGreater(pixels.get(highlight, 0), 100, (name, record[name]))
        if not pinned:
            # fx-redsw32: every scheme skipped (H1 core outputs or reused PEs absent) or failed
            # (reported by its subtest); there are no frames to count or compare, and the
            # count below would report 0 != 8 instead of the cause.
            self.skipTest('no scheme frame produced (see the subtests)')
        (REVIEW / 'wine-manifest.json').write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
        print(json.dumps(record, indent=2, sort_keys=True))
        # Round 3 (lead decision 4): pinned by hash after review by eye; eight distinct frames.
        self.assertEqual(len(pinned), 2 * len(SCHEMES))
        self.assertEqual(len(set(pinned.values())), len(pinned))
        if os.environ.get('CIUKI_SYSCOLOR_PIN_WINE_FRAMES') == '1':
            GOLDENS.write_text(json.dumps(pinned, indent=2, sort_keys=True) + '\n')
        self.assertEqual(pinned, json.loads(GOLDENS.read_text()))

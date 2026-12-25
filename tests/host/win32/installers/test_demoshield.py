"""DemoShield CD menu reproduction on the existing installer H1 adapter.

No payload is fetched, copied into the worktree or modified. The lead supplies
CIUKI_DEMOSHIELD_CD (an external private copy of the CD) and
CIUKI_DEMOSHIELD_OUT (a separate external private scratch directory).
The original player runs with this tree's production DLLs. Frames, API
arguments/results and service calls stay in that external directory.
See docs/validation/demoshield.md and build/codex/demoshield-report.md.
"""
# SPDX-License-Identifier: MIT
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

from . import test_is5boot

ROOT = Path(__file__).resolve().parents[4]
WATCH = ('GDI32!CreateDCA', 'GDI32!CreateCompatibleBitmap', 'GDI32!CreateDIBitmap',
         'GDI32!BitBlt', 'GDI32!StretchDIBits', 'USER32!DispatchMessageA',
         'USER32!BeginPaint', 'WINMM!timeGetTime', 'KERNEL32!GetUserDefaultLCID')
OPTIONS = ('gdiframes=1 apicount=2 apilimit=40 defaults=8000,1 defaultsafter=8000 answers=# '
           'watchdog=45000 apiargs=' + ','.join(WATCH))


def external_directory(value):
    """Commercial inputs and screenshots must stay outside this worktree."""
    path = Path(value).expanduser().resolve()
    if path == ROOT or ROOT in path.parents or path in ROOT.parents:
        raise ValueError('DemoShield private directories must be outside the worktree')
    return path


def ppm_facts(raw):
    """Read the adapter's P6 RGB frame; reject a uniform/black 640x480 box.

    Nonblack pixels alone are insufficient (a border/caption is not a menu).
    These metrics detect a rendered scene, not its semantic correctness;
    the lead must also inspect the saved frames for the actual menu items.
    """
    match = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', raw)
    if not match:
        raise ValueError('not an adapter RGB PPM')
    width, height = map(int, match.groups())
    pixels = raw[match.end():]
    if not width or not height or len(pixels) != width * height * 3:
        raise ValueError('invalid PPM size')
    colors = set()
    nonblack = 0
    for at in range(0, len(pixels), 3):
        color = pixels[at:at + 3]
        nonblack += color != b'\0\0\0'
        if len(colors) < 33:
            colors.add(color)
    return {'width': width, 'height': height, 'colors_at_least': len(colors),
            'nonblack': nonblack, 'scene': width == 640 and height == 480 and
            len(colors) > 32 and nonblack > width * height // 8}


class DemoShieldFixtureTests(unittest.TestCase):
    """Authored parser/config vectors, runnable without H1 or private media."""
    def test_external_only(self):
        for path in (ROOT, ROOT / 'build/private', ROOT.parent):
            with self.subTest(path=path), self.assertRaises(ValueError):
                external_directory(path)
        # This empty fixture must stay external even with build-local TMPDIR.
        with tempfile.TemporaryDirectory(dir='/tmp') as directory:
            self.assertEqual(external_directory(directory), Path(directory).resolve())

    def test_black_border_and_nonuniform_frames(self):
        header = b'P6\n640 480\n255\n'
        black = bytes(640 * 480 * 3)
        self.assertFalse(ppm_facts(header + black)['scene'])
        self.assertFalse(ppm_facts(header + b'\xff\xff\xff' * 640 + black[640 * 3:])['scene'])
        scene = bytes(range(256)) * (640 * 480 * 3 // 256)
        self.assertTrue(ppm_facts(header + scene)['scene'])
        with self.assertRaises(ValueError):
            ppm_facts(header + scene[:-1])
        with self.assertRaises(ValueError):
            ppm_facts(b'not a frame')

    def test_api_watch_fits_existing_adapter(self):
        self.assertLess(len(','.join(WATCH)), 256)
        self.assertIn('answers=#', OPTIONS)  # close only; never choose Install
        self.assertNotIn('apitext=1', OPTIONS)
        self.assertIn('defaultsafter=8000', OPTIONS)

    def test_timed_close_despite_continuous_repaints(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'default-schedule'
            subprocess.run(['clang', '-std=c17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            str(Path(__file__).with_name('default_schedule_test.c')),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


class DemoShieldH1Tests(unittest.TestCase):
    def run_menu(self, locale):
        if os.environ.get('CIUKI_SKIP_H1') == '1':
            self.skipTest('i386 H1 unavailable in the implementer sandbox; lead rerun required')
        cd_value, out_value = os.environ.get('CIUKI_DEMOSHIELD_CD'), os.environ.get('CIUKI_DEMOSHIELD_OUT')
        if not cd_value or not out_value:
            self.skipTest('external private CD copy and output directory not supplied')
        cd, out = external_directory(cd_value), external_directory(out_value)
        self.assertFalse(cd == out or cd in out.parents or out in cd.parents,
                         'CD copy and scratch must be separate')
        entries = {p.name.casefold(): p for p in cd.iterdir()}
        for name in ('demo32.exe', 'ds32.dll', 'qiii.dbd'):
            self.assertIn(name, entries)
            self.assertTrue(entries[name].is_file())
        out.mkdir(parents=True, exist_ok=True)
        # A fresh unique run retains evidence and cannot erase a previous run.
        run = Path(tempfile.mkdtemp(prefix=locale + '-', dir=out))
        service = test_is5boot.cd_services(self, run / 'root', OPTIONS, fonts=True,
                                         profile='native', cd=cd, label='DemoShieldCD')
        settings = service.root / 'C/CiukiOS/Users/CiukiUser/Settings/desktop.cfg'
        settings.write_text('regional_locale=' + locale + '\n')
        (run / 'q3-frames').mkdir()
        previous = Path.cwd()
        child = None
        try:
            os.chdir(run)  # H1 writes its sampled PPMs relative to cwd
            child = service.start('D:\\demo32.exe', '"D:\\demo32.exe" D:\\QIII.DBD -q', cwd='D:\\')
            code, output = child.finish(55)
        finally:
            # Preserve diagnostics even on timeout/fault. All paths are private.
            if child is not None:
                (run / 'adapter.log').write_text(test_is5boot.records(child))
            with (run / 'services.log').open('w') as log:
                for entry in list(service.trace):
                    log.write(repr(entry) + '\n')
            os.chdir(previous)  # cd_services registered service.close as a cleanup
        frames = {p.name: ppm_facts(p.read_bytes()) for p in sorted((run / 'q3-frames').glob('*.ppm'))}
        (run / 'frames.json').write_text(json.dumps(frames, indent=2) + '\n')
        self.assertEqual(code, 0, 'original player did not exit normally; see external adapter.log')
        self.assertNotIn('GAME watchdog:', output)
        self.assertEqual(output.count('GAME default n=1 '), 1,
                         'bounded observation must send exactly one close action')
        self.assertFalse(service.failures)
        self.assertRegex(output, r'GAME api name=GDI32!CreateDCA calls=[1-9]\d* zero=0\b')
        self.assertIn('GAME apicall GDI32!CreateCompatibleBitmap ', output)
        self.assertIn('GAME apicall WINMM!timeGetTime ', output)
        self.assertRegex(output, r'GAME apiresult KERNEL32!GetUserDefaultLCID = (?:0x)?0*' +
                         ('410' if locale == 'it_IT' else '409') + r'\b')
        if locale == 'it_IT':
            self.assertTrue(any(entry[0] == 'reply' and 'op=0x109 action=1' in entry[2] and
                                'qiii.ita' in entry[5].lower() and entry[5].endswith(' error=2')
                                for entry in service.trace),
                            'Italian missing-file fallback not exercised; see external services.log')
        self.assertTrue(any(f['scene'] for f in frames.values()),
                        'no nonuniform 640x480 menu frame; see external frames.json/PPMs')
        print('PASS DemoShield H1 %s scene pixels; lead visual review required (external evidence)' % locale)

    def test_italian_missing_language_files(self):
        self.run_menu('it_IT')

    def test_english(self):
        self.run_menu('en_US')

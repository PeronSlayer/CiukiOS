"""fx-cpui: absolute model bounds audit, both schemes/languages, review frames.

Run sequentially with nice -n 19. --stage before retains defects for review;
normal runs require zero model failures. --record pins only reviewed frames.
Uses the existing localization frame harness's sanitizer configuration.
"""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import importlib.util
import json
import os
import re
import runpy
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location('cpui_lane', ROOT / 'tests/host/l10n/test_control_lane.py')
LANE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(LANE)
STAGE = 'after'
RECORD = False
DEST = ROOT / 'build/codex/fx-cpui'
POINTPRINT = runpy.run_path(str(ROOT / 'tests/host/pointprint_sources.py'))['POINTPRINT']
# fx-redsui (2026-11-24): control-ui-goldens.json re-pinned for 1134 frames: 1124 Windows Standard frames for fx-xprocwin
# round 6 (caption band = border + iCaptionHeight + 1, so window content sits 1 px lower and owned dialogs 3 px; best row offset of
# 1-3 px measured on all 1124, samples of every diff group viewed, nothing clipped; their file pickers also show C:\) and 10 Ciuki Blue sound/
# pattern picker frames for fx-uismall's Look in text (C:\ for /). The other 1114 frames are unchanged.
# fx-integfix10 (2026-11-28): 100 frames re-pinned and 52 added after merges that did not re-pin this suite, each diff
# group compared pixel by pixel with a render of 9b8ce3a38 (the pins' revision, which reproduces all 2272 pins):
# fx-netgaps round 1 (Internet Options General: "Temporary Internet Files" label and Cache Settings...; Connections:
# PAC URL, auto-dial, Work Offline; 64 dialog frames over that page differ only in pixels the bare page changed;
# 4 new Cache Settings dialog frames), fx-vcache (File System Properties as Windows 98's Hard Disk, Removable Disk and
# Troubleshooting tabs: 24 frames changed, 48 tab frames added) and fx-cdfit (SoundFont filter *.sf2;*.sf3, 4 frames).
# fx-u13integ2 / fx-u13uismall: seven queue columns use horizontal scrolling;
# printers-queue-port also captures the reachable rightmost column. All model
# bounds, column-width and overlap checks remain enabled.
# fx-u13integ2 lead notes / c28a97835: 78 pre-existing stale pins now include
# the wizard command rows/disabled Back, CiukiOS wording and fitting captions.
# These are pixel-identical to the lead's pre-integration-fix renderings.
# fx-hostred2 (2026-12-23): 64 control_l10n frames re-pinned, all the Device Manager page (control-devices*, and the
# system/drivers/performance tab1 and multimedia action222 frames that open it), every scheme and language. First
# changed by the wt/ndisfin merge 75e33e1ad (its parent f8027fe9e reproduces the old pins): fx-ndis round 32
# (c5ba58a3d) "View devices by type/connection" radios above a shorter scrolling tree, round 9 continuations
# (30ec44b79) "Remove package..." and "Driver files..."; designed in docs/design/ndis-driver-pack-install.md and
# docs/design/ndis-pack-inventory.md. Before/after
# viewed in both languages and schemes: no clipped label, overlap or missing control; zero model findings.
FIXTURES = ('control_l10n', 'control_dialogs_l10n', 'printers_review')


class ControlUITests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        LANE.ControlLaneTests.setUpClass.__func__(cls)
        if STAGE == 'before':
            # Preserve the original production code, while exercising it with
            # the same expanded fixtures and model checks as the fixed code.
            original = cls.folder / 'original'
            original.mkdir()
            (original / 'sdk').symlink_to(ROOT / 'sdk', target_is_directory=True)
            (original / 'apps/control').mkdir(parents=True)
            for name in ('desktop', 'libprint', 'files', 'accessories'):
                (original / 'apps' / name).symlink_to(ROOT / 'apps' / name, target_is_directory=True)
            cls.original = {}
            for source in ('apps/control/app.c', 'apps/control/access.inc', 'apps/control/display.c', 'apps/libdeskui/list.c', 'apps/printers/main.c'):
                target = original / source
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(subprocess.check_output(['git', 'show', f'HEAD:{source}'], cwd=ROOT))
                cls.original[source] = str(target)
            for path in (ROOT / 'apps/control').glob('*.inc'):
                target=original / 'apps/control' / path.name
                if not target.exists():
                    # Keep the baseline app and its private helpers coherent.
                    # Current pages may call helpers absent from HEAD's app.c.
                    target.write_bytes(subprocess.check_output(['git', 'show', f'HEAD:apps/control/{path.name}'], cwd=ROOT))
            (original / 'apps/printers/l10n.h').symlink_to(ROOT / 'apps/printers/l10n.h')
            tool = LANE.load('cpui_original_catalog', ROOT / 'scripts/l10n.py')
            catalog = subprocess.check_output(['git', 'show', 'HEAD:apps/desktop/po/it.po'], cwd=ROOT).decode()
            entries = [e for e in tool.parse_po(catalog) if not e.obsolete]
            header = next(e.strs[0] for e in entries if not e.msgid and e.context is None)
            entries = [e for e in entries if e.msgid or e.context is not None]
            (cls.folder / 'locale/it/LC_MESSAGES/desktop.mo').write_bytes(tool.mo_bytes(header, entries))

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    build = LANE.ControlLaneTests.build

    def test_all_pages_and_dialogs(self):
        from PIL import Image
        ft = LANE.load('cpui_freetype', ROOT / 'sdk/freetype/build.py')
        sources = ['src/kernel/lib/sha256.c', 'apps/desktop/power_policy.c',
                   'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c',
                   'apps/systools/devctl.c', 'apps/systools/profiles.c', 'apps/control/driver_pack_ui.c',
                   'apps/control/display.c', 'apps/control/fonts.c', 'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c',
                   *(f'apps/desktop/{n}.c' for n in ('protocol', 'settings', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')),
                   *LANE.TOOLKIT, 'tests/host/l10n/fit/overlap_test.c']
        includes = ['-DCIUKI_CPUI', '-I', str(ROOT / 'apps/control'), '-I', str(ROOT / 'apps/libdeskui'),
                    '-I', str(ROOT / 'tests/host/desktop'), '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *ft.includes()]
        if STAGE == 'before':
            includes.append('-DCIUKI_CPUI_BASELINE_BUILD')
        actual, defects = {}, []
        for fixture in FIXTURES:
            paths = [f'tests/host/l10n/{fixture}.c', *sources]
            if fixture == 'control_l10n':
                paths.insert(1, 'apps/control/app.c')
            if fixture == 'printers_review':
                paths = [f'tests/host/l10n/{fixture}.c', *LANE.TOOLKIT,
                         'tests/host/l10n/fit/overlap_test.c', 'apps/desktop/settings.c',
                         'apps/libprint/print.c', 'tests/host/desktop/print_spawn_stub.c', 'apps/libprint/dialog.c', 'apps/libprint/render.c',
                         'apps/files/model.c', 'apps/accessories/acc.c', 'apps/accessories/viewer_model.c',
                         'apps/accessories/viewer_stb.c', 'apps/desktop/compositor.c', 'apps/desktop/theme.c',
                         'apps/desktop/protocol.c', *POINTPRINT]   # c27: the Point and Print / NetWare units printers/main.c links (tests/host/pointprint_sources.py)
            if STAGE == 'before':
                paths = [self.original.get(p, p) for p in paths]
                if fixture in ('control_dialogs_l10n', 'printers_review'):
                    source = ROOT / paths[0]
                    target = source.parent  # Included fixture paths remain relative to their original directory.
                    copied = self.folder / f'original-{fixture}.c'
                    content = source.read_text()
                    for old, new in self.original.items():
                        content = content.replace('../../../' + old, new)
                    content = re.sub(r'#include "([\w.-]+)"',
                                     lambda m: '#include "' + str(target / m[1]) + '"'
                                     if (target / m[1]).exists() else m[0], content)
                    copied.write_text(content)
                    paths[0] = str(copied)
            flags = ['-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                     # the Point and Print / NetWare units: BearSSL's integer core, mspack, the Win32 headers (as tests/host/test_printing.py)
                     '-DHAVE_INTTYPES_H=1', '-I', str(ROOT / 'sdk/win32/include'), '-I', str(ROOT / 'sdk/win32/lz32/mspack'),
                     '-I', str(ROOT / 'third_party/bearssl/inc'), '-I', str(ROOT / 'third_party/bearssl/src'),
                     '-Wno-sign-compare', '-Wno-implicit-fallthrough'] if fixture == 'printers_review' else []
            binary = self.build(fixture, paths, [*includes, *flags, '-ffunction-sections', '-fdata-sections'],
                                [str(ft.host()), '-Wl,--gc-sections'])
            for scheme in ('Ciuki Blue', 'Windows Standard'):
                for language in ('en', 'it'):
                    key = f'{scheme.lower().replace(" ", "-")}-{language}'
                    out = self.folder / f'{fixture}-{key}'
                    out.mkdir()
                    env = {**self.base, **self.languages[language], 'CIUKI_CPUI_SCHEME': scheme,
                           'CIUKI_CPUI_FONTS': str(ROOT / 'assets/fonts/liberation')}
                    if STAGE == 'before':
                        env['CIUKI_CPUI_BASELINE'] = '1'
                    args = [str(self.folder / 'portrait.xrgb')] if fixture == 'control_l10n' else []
                    result = subprocess.run([binary, *args, out], capture_output=True, text=True, env=env, timeout=120)
                    target = DEST / STAGE / key
                    target.mkdir(parents=True, exist_ok=True)
                    (target / f'{fixture}.log').write_text(result.stdout + result.stderr)
                    self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
                    self.assertTrue(list(out.glob('*.xrgb')), fixture)
                    defects.extend(f'{key} {line}' for line in result.stdout.splitlines()
                                   if line.startswith(('MODEL ', 'ISSUE ', 'GEOMETRY ')))
                    for raw in sorted(out.glob('*.xrgb')):
                        data = raw.read_bytes()
                        dimensions = tuple(map(int, raw.with_suffix('.size').read_text().split()))
                        self.assertEqual(dimensions, (1024, 768))
                        Image.frombytes('RGB', dimensions, data, 'raw', 'BGRX').save(target / f'{raw.stem}.png')
                        actual[f'{key}/{raw.stem}'] = hashlib.sha256(data).hexdigest()
                        raw.unlink()
                        raw.with_suffix('.size').unlink()
                    print(f'PASS render {fixture} {key}', flush=True)
        manifest=DEST / STAGE / 'frames.json'
        merged=json.loads(manifest.read_text()) if len(FIXTURES)<3 and manifest.exists() else {}
        merged.update(actual)
        findings=DEST / STAGE / 'defects.txt'
        previous=findings.read_text().splitlines() if len(FIXTURES)<3 and findings.exists() else []
        findings.write_text('\n'.join(dict.fromkeys([*previous,*defects])) + '\n')
        manifest.write_text(json.dumps(merged, indent=2, sort_keys=True) + '\n')
        print(f'{len(actual)} frames; {len(defects)} model findings')
        if STAGE != 'before':
            self.assertEqual(defects, [], '\n'.join(defects[:30]))
            pins = ROOT / 'tests/host/desktop/control-ui-goldens.json'
            if RECORD:
                expected=json.loads(pins.read_text()) if len(FIXTURES)<3 and pins.exists() else {}
                expected.update(actual)
                pins.write_text(json.dumps(expected, indent=2, sort_keys=True) + '\n')
            expected=json.loads(pins.read_text())
            self.assertEqual(actual, {name: expected[name] for name in actual} if len(FIXTURES)<3 else expected)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--stage', choices=('before', 'after'), default='after')
    parser.add_argument('--record', action='store_true')
    parser.add_argument('--fixture', choices=FIXTURES)
    args = parser.parse_args()
    STAGE, RECORD = args.stage, args.record
    if args.fixture:
        FIXTURES = (args.fixture,)
    unittest.main(argv=[__file__])

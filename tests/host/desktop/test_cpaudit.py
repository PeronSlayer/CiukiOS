"""cpaudit: Control Panel applet audit on the production code paths.

Run with nice -n 19. --baseline builds the regression fixtures against the
previous sources (CIUKI_CPAUDIT_BASELINE, default ca6d8ef06, the trial
image's integration) and requires them to fail with their markers.
"""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]
BASELINE = RECORD = False
REVISION = os.environ.get('CIUKI_CPAUDIT_BASELINE', 'ca6d8ef06')


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def old_tree(work, files):
    """The named sources at REVISION, with the include layout they expect."""
    for name in files:
        target = work / 'old' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(subprocess.check_output(['git', 'show', f'{REVISION}:{name}'], cwd=ROOT))
    # Unchanged neighbours resolve to the current tree.
    for name in ('apps/desktop', 'apps/libdeskui', 'apps/files', 'apps/systools', 'sdk', 'src'):
        link = work / 'old' / name
        if not link.exists():
            link.parent.mkdir(parents=True, exist_ok=True)
            link.symlink_to(ROOT / name)
    for name in ('apps/control/l10n.h',):
        target = work / 'old' / name
        if not target.exists():
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, target)
    return work / 'old'


def build_programs(work, baseline):
    base, flags = ROOT, []
    fixture = ROOT / 'tests/host/desktop/cpaudit_programs_test.c'
    if baseline:
        base = old_tree(work, ['apps/control/programs.c', 'apps/control/programs.h', 'apps/control/programs_owned.inc'])
        flags = ['-DCPAUDIT_BASELINE']
        copy = work / 'old/tests/host/desktop/cpaudit_programs_test.c'
        copy.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(fixture, copy)
        fixture = copy
    binary = work / ('programs-old' if baseline else 'programs')
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_POSIX_C_SOURCE=200809L',
                    '-include', str(ROOT / 'tests/host/desktop/replay_base.h'), '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=undefined', '-I' + str(ROOT / 'src/kernel/include'), *flags,
                    str(base / 'apps/control/programs.c'), str(ROOT / 'apps/desktop/protocol.c'), str(fixture),
                    '-o', str(binary)], check=True, env=dict(os.environ, TMPDIR=str(work)))
    return binary


def program_tree(work, name):
    tree = work / name
    licenses = tree / 'system/licenses'
    licenses.mkdir(parents=True)
    for package in ('wolf3d-shareware', 'doom-shareware', 'quake-shareware', 'war2-demo', 'duke3d-shareware'):
        shutil.copyfile(ROOT / f'third_party/games/{package}/UPSTREAM.json', licenses / f'{package}-UPSTREAM.json')
    return tree


class ProgramsInventoryTests(unittest.TestCase):
    def test_programs_inventory(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cpaudit-programs-', dir=parent) as temporary:
            work = Path(temporary)
            env = dict(os.environ, TMPDIR=temporary, CPAUDIT_DUMP='1')
            old = subprocess.run([build_programs(work, True), program_tree(work, 'old-tree')],
                                 capture_output=True, text=True, env=env, timeout=600)
            print(old.stderr, end='', file=sys.stderr)
            self.assertNotEqual(old.returncode, 0)
            self.assertIn('CPAUDIT-1', old.stderr)
            print(f'PASS baseline regression: {REVISION} programs.c fails CPAUDIT-1 (registry enumerated per program folder)')
            if BASELINE:
                return
            result = subprocess.run([build_programs(work, False), program_tree(work, 'tree')],
                                    capture_output=True, text=True, env=env, timeout=600)
            print(''.join(l + '\n' for l in result.stdout.splitlines() if not l.startswith('ENTRY ')), end='')
            print(result.stderr, end='', file=sys.stderr)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            # The same listing as the previous engine, entry by entry.
            entries = lambda text: sorted(l for l in text.splitlines() if l.startswith('ENTRY '))
            # fx-sshchk (supersedes fx-accuninst's protected rows): the image's
            # in-box /Programs entries are Windows Setup components, not rows;
            # everything else is listed exactly as before.
            def inbox(line):
                fields = line[len('ENTRY '):].split('|')
                return fields[2].startswith('/Programs/') and fields[5] == '1'
            # fx-sshchk decision 1: the CiukiDOS kernel, Windows service and system fonts rows
            # moved to the CiukiOS Setup tab
            def system_part(line):
                fields = line[len('ENTRY '):].split('|')
                return fields[2].startswith('/System/') and fields[5] == '1'
            previous = [l for l in entries(old.stdout) if not inbox(l) and not system_part(l)]
            self.assertEqual(len([l for l in entries(old.stdout) if inbox(l)]), 35)
            self.assertEqual(len([l for l in entries(old.stdout) if system_part(l)]), 3)
            self.assertEqual(entries(result.stdout), previous)
            self.assertEqual(len(entries(result.stdout)), 78)
            print('PASS cpaudit Add/Remove: the indexed inventory lists exactly what the previous engine listed, less the 35 in-box programs and the 3 CiukiOS system parts (78 entries, icons and sizes)')


class ControlAuditTests(unittest.TestCase):
    """Every applet on the production panel code (app.c) with real data."""
    def test_applets(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        icons = module('cpaudit_icons', ROOT / 'tests/host/desktop/icon_assets.py')
        ft = module('cpaudit_ft', ROOT / 'sdk/freetype/build.py')
        library = ft.host()
        review = module('cpaudit_review', ROOT / 'tests/host/desktop/frame_review.py')
        sources = ['tests/host/desktop/cpaudit_test.c', 'apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c', 'apps/control/default_programs.c',
                   'src/kernel/lib/sha256.c', 'apps/desktop/power_policy.c',
                   'apps/systools/devctl.c', 'apps/systools/profiles.c',
                   'apps/control/driver_pack_ui.c', 'apps/control/display.c', 'apps/control/fonts.c',
                   'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c', 'apps/desktop/protocol.c',
                   *(f'apps/desktop/{n}.c' for n in ('settings', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')),
                   *(f'apps/libdeskui/{n}.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls',
                       'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon'))]
        with tempfile.TemporaryDirectory(prefix='cpaudit-applets-', dir=parent) as temporary:
            work = Path(temporary)
            paths = [ROOT / p for p in sources]
            flags = []
            if BASELINE:
                old = old_tree(work, ['apps/control/app.c', *(f'apps/control/{n}' for n in os.listdir(ROOT / 'apps/control')
                                      if n.endswith('.inc') and subprocess.run(['git', 'cat-file', '-e', f'{REVISION}:apps/control/{n}'],
                                                                              cwd=ROOT).returncode == 0),
                                      'apps/control/control.h', 'apps/desktop/settings_catalog.h'])
                (old / 'apps/control/default_programs.h').symlink_to(ROOT / 'apps/control/default_programs.h')
                paths[1] = old / 'apps/control/app.c'
                flags = ['-DCPAUDIT_BASELINE', '-include', str(old / 'apps/control/control.h'),
                         '-Wno-unused-variable', '-Wno-unused-function', '-Wno-unused-but-set-global']
            binary = work / 'applets'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                            '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=undefined', '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            f'-DCP_ROOT="{work / "spool"}"', *icons.defines(), *flags,
                            '-I', str(ROOT / 'apps/control'), '-I', str(ROOT / 'tests/host/desktop'),
                            '-I', str(ROOT / 'src/kernel/include'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *CONTROL_INCLUDES, *ft.includes(),
                            *(str(p) for p in paths), str(library), '-pthread', '-lm', '-o', str(binary)], check=True)
            frames = work / 'frames'
            (frames / 'applets').mkdir(parents=True)
            result = subprocess.run([binary, frames], text=True, capture_output=True, timeout=600,
                                    env={**os.environ, 'TMPDIR': temporary})
            print(result.stdout, end='')
            print(result.stderr, end='', file=sys.stderr)
            if BASELINE:
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('CPAUDIT-', result.stderr)
                print(f'PASS baseline regression: {REVISION} app.c fails the applet audit')
                return
            for path in sorted(frames.glob('**/*.xrgb')):
                review.capture('cpaudit-' + path.stem, path.read_bytes(), 560, 436)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            actual = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in frames.glob('*.xrgb')}
            pins = ROOT / 'tests/host/desktop/cpaudit-goldens.json'
            expected = json.loads(pins.read_text()) if pins.exists() else {}
            if RECORD:
                expected.update(actual)
                pins.write_text(json.dumps(expected, indent=2, sort_keys=True) + '\n')
            for key, value in actual.items():
                self.assertEqual(value, expected.get(key), key)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument('--baseline', action='store_true')
    parser.add_argument('--record', action='store_true')
    args, rest = parser.parse_known_args()
    BASELINE, RECORD = args.baseline, args.record
    unittest.main(argv=[sys.argv[0], *rest])

"""fx-bc-cp: actual toolkit/Print/spool integration and geographic selector.

Run sequentially with nice -n 19. Sanitizer settings are inherited unchanged.
--baseline verifies that each new regression fails with the original app code.
"""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import importlib.util
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]
BASELINE = RECORD = False


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


class ControlCompletionTests(unittest.TestCase):
    def harness(self, name, fixture, extra=(), extra_flags=(), baseline_marker=None, baseline_files=()):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        icons = module('cpc_icons', ROOT / 'tests/host/desktop/icon_assets.py')
        ft = module('cpc_ft', ROOT / 'sdk/freetype/build.py')
        library = ft.host()
        review = module('cpc_review', ROOT / 'tests/host/desktop/frame_review.py')
        sources = [fixture, 'apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c', 'src/kernel/lib/sha256.c', 'apps/desktop/power_policy.c',
                   'apps/systools/devctl.c', 'apps/systools/profiles.c',
                   'apps/control/driver_pack_ui.c', 'apps/control/display.c', 'apps/control/fonts.c',
                   'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c', 'apps/desktop/protocol.c',
                   *(f'apps/desktop/{n}.c' for n in ('settings', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')),
                   *(f'apps/libdeskui/{n}.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls',
                       'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon')), *extra]
        # Shared SHA users may also name it in extras; link each source once.
        sources = list(dict.fromkeys(sources))
        # Some fixtures already own this definition through their header.
        if not re.search(r'^\s*#\s*include\s+"present_stub\.h"', (ROOT / fixture).read_text(), re.M):
            sources.append('tests/host/desktop/present_stub.c')
        with tempfile.TemporaryDirectory(prefix='cp-completion-', dir=parent) as temporary:
            work = Path(temporary)
            paths = [ROOT / p for p in sources]
            baseline_flags = []
            if BASELINE:
                original = work / 'original'
                original.mkdir()
                (original / 'l10n.h').symlink_to(ROOT / 'apps/control/l10n.h')
                # The baseline is the panel before fx-bc-cp. Integration
                # branches that already carry it name an older revision in
                # CIUKI_CP_BASELINE; an identical revision has no baseline.
                revision = os.environ.get('CIUKI_CP_BASELINE', 'HEAD')
                same = True
                pending = ['app.c', 'datetime.inc', 'hardware.inc', *baseline_files]
                copied = set()
                while pending:
                    source = pending.pop(0)
                    if source in copied:
                        continue
                    copied.add(source)
                    content = subprocess.check_output(['git', 'show', f'{revision}:apps/control/{source}'], cwd=ROOT)
                    same = same and content == (ROOT / 'apps/control' / source).read_bytes()
                    # Keep the historical implementation coherent: mixing an
                    # old app.c with newer private .inc files adds unrelated
                    # callbacks and private-helper dependencies to a baseline.
                    pending += [name.decode() for name in re.findall(rb'^#include\s+"([\w-]+\.inc)"', content, re.M)]
                    if source == 'app.c':
                        # The copied C file loses its source-directory include
                        # precedence. Keep its domain even when a peer's -I
                        # directory comes first; old revisions also need the
                        # macros used by current shared .inc files.
                        localizer = ('#include ' + json.dumps(str(ROOT / 'apps/control/l10n.h'))).encode()
                        content = localizer + b'\n' + content.replace(b'#include "l10n.h"', localizer)
                    (original / source).write_bytes(content)
                if same:
                    print(f'NOTE baseline {name}: {revision} already carries this panel; set CIUKI_CP_BASELINE to a pre-fx-bc-cp revision')
                    return
                paths[1] = original / 'app.c'
                # Private panel fields can change with their implementation.
                # Compile every unit against the same historical layout;
                # mixing old power.inc with the current cp_app is invalid.
                header = original / 'control.h'
                header.write_bytes(subprocess.check_output(
                    ['git', 'show', f'{revision}:apps/control/control.h'], cwd=ROOT))
                baseline_flags = ['-include', str(header)]
            binary = work / name
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                            '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            f'-DCP_ROOT="{work / "spool"}"', *icons.defines(), *extra_flags, *baseline_flags,
                            '-I', str(ROOT / 'apps/control'), '-I', str(ROOT / 'tests/host/desktop'),
                            '-I', str(ROOT / 'src/kernel/include'),
                            *CONTROL_INCLUDES,
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *ft.includes(),
                            *(str(p) for p in paths), str(library), '-pthread', '-lm', '-o', str(binary)], check=True)
            frames = work / 'frames'
            frames.mkdir()
            args = [icons.portrait(), frames] if name == 'datetime' else [frames]
            result = subprocess.run([binary, *args], text=True, capture_output=True, timeout=30,
                                    env={**os.environ, 'TMPDIR': temporary})
            if BASELINE:
                if result.returncode == 0 and 'CIUKI_CP_BASELINE' not in os.environ:
                    # The committed HEAD already carries this feature (the default baseline only proves a
                    # regression before the feature lands); name a pre-feature revision to rerun the proof.
                    print(f'NOTE baseline {name}: HEAD already passes this fixture; set CIUKI_CP_BASELINE to a pre-feature revision')
                    return
                self.assertNotEqual(result.returncode, 0, result.stdout)
                self.assertIn(baseline_marker or ('1611' if name == 'datetime' else '1780'), result.stderr)
                print(f'PASS baseline regression {name}: original code fails the new control assertion')
                return
            for path in frames.glob('*.xrgb'):
                review.capture(path.stem, path.read_bytes(), 560, 436)
            self.assertIn('PASS', result.stdout, result.stderr)
            print(result.stdout.strip())
            actual = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in frames.glob('*.xrgb')}
            pins = ROOT / 'tests/host/desktop/control-completion-goldens.json'
            expected = json.loads(pins.read_text()) if pins.exists() else {}
            if RECORD:
                expected.update(actual)
                pins.write_text(json.dumps(expected, indent=2, sort_keys=True)+'\n')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for key, value in actual.items():
                self.assertEqual(value, expected.get(key), key)

    def test_datetime(self):
        self.harness('datetime', 'tests/host/desktop/datetime_control_test.c', ['src/kernel/lib/tzrule.c'])

    def test_printing_and_keyboard(self):
        self.harness('printing', 'tests/host/desktop/control_completion_test.c',
                     ['tests/host/desktop/control_completion_spool.c', 'apps/control/printing.c',
                      'apps/libprint/print.c', 'tests/host/desktop/print_spawn_stub.c', 'apps/libprint/render.c', 'apps/libprint/dialog.c'])

    def test_map_reproducible(self):
        generator = module('cpc_map', ROOT / 'assets/maps/generate.py')
        self.assertEqual(generator.generate(), (ROOT / 'apps/control/timezone_map.h').read_text())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument('--baseline', action='store_true')
    parser.add_argument('--record', action='store_true')
    args, rest = parser.parse_known_args()
    BASELINE, RECORD = args.baseline, args.record
    unittest.main(argv=[sys.argv[0], *rest])

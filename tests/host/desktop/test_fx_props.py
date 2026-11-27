"""fx-props: Properties use fx-cpui's absolute bounds/overlap/text gate.

Run with nice -n 19; ASan/UBSan is the default. --sanitizer=undefined is
supplemental evidence on sandboxes where LeakSanitizer cannot inspect tasks.
"""
import argparse
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
SANITIZER = 'address,undefined'


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    import sys
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


class PropertiesLayoutTests(unittest.TestCase):
    def test_production_sheets_in_both_languages_and_schemes(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        icons = load('props_icons', ROOT / 'tests/host/desktop/icon_assets.py')
        l10n = load('props_catalog', ROOT / 'scripts/l10n.py')
        deskui = load('props_deskui', ROOT / 'tests/host/desktop/test_deskui.py')
        with tempfile.TemporaryDirectory(prefix='fx-props-', dir=out) as temp:
            work = Path(temp)
            l10n.compile_all(ROOT, work / 'locale')
            inc = work / 'include/ciuki'
            inc.mkdir(parents=True)
            for name in ('channel.h', 'surface.h'):
                (inc / name).write_bytes((ROOT / 'sdk/sysroot-overlay/include/ciuki' / name).read_bytes())
            sources = ['tests/host/desktop/fx_props_layout.c', 'tests/host/desktop/fake_vfs.c',
                       'apps/files/app.c', 'apps/files/model.c', 'apps/files/transfer.c',
                       'apps/desktop/settings.c', 'tests/host/l10n/fit/overlap_test.c', *deskui.TOOLKIT]
            binary = work / 'props'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-D_POSIX_C_SOURCE=200809L', '-DCIUKI_CPUI',
                            '-fsanitize=' + SANITIZER, '-fno-sanitize-recover=all', '-pthread',
                            '-I' + str(work / 'include'), '-I' + str(ROOT / 'src/kernel/include'),
                            *icons.defines(), *(str(ROOT / s) for s in sources), '-o', str(binary)], check=True)
            env = {k: v for k, v in os.environ.items() if k not in ('LANG', 'LC_ALL', 'LC_MESSAGES')}
            env['CIUKI_LOCALE_DIR'] = str(work / 'locale')
            for scheme in ('Ciuki Blue', 'Windows Standard'):
                for language in ('en', 'it'):
                    key = scheme.replace(' ', '-').lower() + '-' + language
                    frames = work / key
                    frames.mkdir()
                    result = subprocess.run([binary, frames], capture_output=True, text=True, timeout=60,
                        env={**env, 'LC_ALL': 'C', 'LC_MESSAGES': 'it_IT' if language == 'it' else 'C',
                             'CIUKI_CPUI_SCHEME': scheme})
                    target = ROOT / 'build/codex/fx-props-layout' / key
                    target.mkdir(parents=True, exist_ok=True)
                    (target / 'result.log').write_text(result.stdout + result.stderr)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    findings = [line for line in result.stdout.splitlines() if line.startswith(('MODEL ', 'ISSUE ', 'GEOMETRY '))]
                    self.assertEqual(findings, [], '\n'.join(findings[:40]))
                    from PIL import Image
                    for raw in sorted(frames.glob('*.xrgb')):
                        size = tuple(map(int, raw.with_suffix('.size').read_text().split()))
                        Image.frombytes('RGB', size, raw.read_bytes(), 'raw', 'BGRX').save(target / (raw.stem + '.png'))
                    print('PASS fx-props geometry: ' + key, flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'undefined'), default=SANITIZER)
    args, rest = parser.parse_known_args()
    SANITIZER = args.sanitizer
    unittest.main(argv=[__file__, *rest])

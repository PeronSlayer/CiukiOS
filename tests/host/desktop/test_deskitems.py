"""fx-deskitems: the desktop's new-item editor target and the delete of shared desktop entries on the owner's
desktop (host replay of the production shell and folder code, ASan/UBSan; no QEMU or image build). Frames for
review in build/codex/deskitems/<language>."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from .test_window_resize import png
from . import icon_assets

ROOT = Path(__file__).resolve().parents[3]
DESKTOP = ('client', 'protocol', 'input', 'compositor', 'theme', 'shell', 'autoplay', 'autoplay_content', 'settings',
           'power_policy', 'wallpaper', 'keymap', 'folder')
LIBDESKUI = ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx',
             'fileicon')


class DeskItemsTests(unittest.TestCase):
    def test_deskitems(self):
        self.run_case()

    def run_case(self, mode="deskitems"):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='deskitems-', dir=parent) as tmp:
            folder = Path(tmp)
            env = dict(os.environ, TMPDIR=tmp, ASAN_OPTIONS='detect_leaks=0')
            common = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                      '-include', str(ROOT / 'tests/host/desktop/replay_base.h'), '-D_POSIX_C_SOURCE=200809L',
                      '-DCIUKI_DESK_CLIP_STATE', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                      *icon_assets.defines(), '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include')]
            sources = ['tests/host/desktop/desktop_folder_test.c', 'tests/host/desktop/fake.c', 'tests/host/desktop/fake_vfs.c',
                       *('apps/desktop/' + n + '.c' for n in DESKTOP), 'apps/files/model.c', 'apps/files/transfer.c',
                       *('apps/libdeskui/' + n + '.c' for n in LIBDESKUI)]
            objects = []
            for i, source in enumerate(sources):
                target = folder / f'{i}.o'
                subprocess.run([*common, *(['-Dfake_reset=fake_tree_reset'] if source.endswith('fake_vfs.c') else []),
                                '-c', str(ROOT / source), '-o', str(target)], check=True, env=env)
                objects.append(str(target))
            binary = folder / 'deskitems-test'
            subprocess.run(['clang', '-fsanitize=address,undefined', *objects, '-o', str(binary)], check=True, env=env)
            spec = importlib.util.spec_from_file_location('deskitems_portrait', ROOT / 'apps/desktop/convert_portrait.py')
            converter = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(converter)
            portrait = folder / 'portrait.xrgb'
            portrait.write_bytes(converter.convert(ROOT / 'assets/brand/ciuki-logo.png'))
            locale = folder / 'locale'
            subprocess.run(['python3', '-B', str(ROOT / 'scripts/l10n.py'), 'compile', '--out', str(locale)],
                           check=True, env=env, capture_output=True)
            for language, lc in (('en', 'en_US'), ('it', 'it_IT.UTF-8')):
                with self.subTest(language=language):
                    frames = folder / ('frames-' + language)
                    frames.mkdir()
                    lenv = {k: v for k, v in env.items() if k not in ('LC_ALL', 'LANG', 'CIUKI_SETTINGS', 'CIUKI_PROFILE_SETTINGS')}
                    lenv.update(LC_MESSAGES=lc, CIUKI_LOCALE_DIR=str(locale), DESKITEMS_LANGUAGE=language)
                    result = subprocess.run([str(binary), '--'+mode, str(frames), str(portrait)],
                                            capture_output=True, text=True, env=lenv, timeout=300)
                    self.assertEqual(result.returncode, 0, result.stdout + '\n' + result.stderr[-6000:])
                    expected=('PASS fx-cxdeskicons:',) if mode=='cxdeskicons' else ('PASS fx-deskitems new items', 'PASS fx-deskitems standard user',
                                 'PASS fx-deskitems refusal', 'PASS fx-deskitems administrator', 'PASS fx-deskitems: 8 frames')
                    for line in expected:
                        self.assertIn(line, result.stdout)
                    print(result.stdout.strip())
                    review = ROOT / 'build/codex' / mode / language
                    review.mkdir(parents=True, exist_ok=True)
                    for raw in sorted(frames.glob('*.xrgb')):
                        (review / (raw.stem + '.png')).write_bytes(png(raw.read_bytes(), 1024, 768))
                    if mode=='cxdeskicons':
                        import hashlib, json
                        pins=ROOT / 'tests/host/desktop/cxdeskicons-shell-goldens.json'
                        expected=json.loads(pins.read_text()) if pins.exists() else {}
                        actual={language+'/'+p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in frames.glob('*.xrgb')}
                        if os.environ.get('CIUKI_RECORD_CXDESKICONS')=='1':
                            expected.update(actual); pins.write_text(json.dumps(expected,indent=2,sort_keys=True)+'\n')
                        for key,value in actual.items(): self.assertEqual(value,expected.get(key),key)


if __name__ == '__main__':
    unittest.main()

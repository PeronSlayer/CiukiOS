"""deskicons: an item never loses its icon (ShellIconCache): cold and warm sessions, Refresh and a rescan that
finds three new shortcuts, a repaint with the icon cache busy (the frame after a lease or Stand by), and the
Start menu levels with a cold and a warm cache and right after an installer added items, and (fx-w32fix round 4)
the persistent cache overwritten in place (host, ASan/UBSan).

iconcache_test.h draws the production desktop and Start menu on real-size fixtures and checks, in every frame,
that each item shows the colour of its own icon. CIUKI_FRAMES=DIR keeps the frames as PNG for review.
ICONCACHE_TREE=DIR builds against another source tree (the code before the fix): the cache API is then absent
and the same frames show the lost icons (ICONCACHE_BASELINE)."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from . import icon_assets
from .test_window_resize import png

ROOT = Path(__file__).resolve().parents[3]
CASES = ("cold", "warm", "rescan", "lease", "startcold", "startwarm", "clip", "inplace")


def build(tree, baseline, folder, env):
    common = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
              '-include', str(ROOT / 'tests/host/desktop/replay_base.h'), '-D_POSIX_C_SOURCE=200809L', '-DCIUKI_DESK_CLIP_STATE',
              '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', *(['-DICONCACHE_BASELINE'] if baseline else []),
              *icon_assets.defines(), '-I', str(tree / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'),
              '-I', str(ROOT / 'tests/host/desktop')]
    own = [ROOT / 'tests/host/desktop' / n for n in ('desktop_folder_test.c', 'fake.c', 'fake_vfs.c', 'iconcache_fileicon.c')]
    tree_sources = [tree / 'apps/desktop' / (n + '.c') for n in ('client', 'protocol', 'input', 'compositor', 'theme', 'shell', 'autoplay', 'autoplay_content',
                    'settings', 'power_policy', 'wallpaper', 'keymap', 'folder')]
    tree_sources += [tree / 'apps/files' / n for n in ('model.c', 'transfer.c')]
    tree_sources += [tree / 'apps/libdeskui' / (n + '.c') for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx')]
    objects = []
    for i, source in enumerate([*own, *tree_sources]):
        target = folder / f'{i}.o'
        extra = ['-Dfake_reset=fake_tree_reset'] if source.name == 'fake_vfs.c' else []
        flags = ['-I', str(tree / 'apps/libdeskui')] if source.name == 'iconcache_fileicon.c' else []
        subprocess.run([*common, *extra, *flags, '-c', str(source), '-o', str(target)], check=True, env=env)
        objects.append(str(target))
    binary = folder / 'iconcache'
    subprocess.run(['clang', '-fsanitize=address,undefined', *objects, '-o', str(binary)], check=True, env=env)
    return binary


class IconCacheTests(unittest.TestCase):
    def run_cases(self, tree, baseline):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        results = {}
        with tempfile.TemporaryDirectory(prefix='iconcache-', dir=parent) as tmp:
            folder = Path(tmp)
            env = dict(os.environ, TMPDIR=tmp, ASAN_OPTIONS='detect_leaks=0')
            binary = build(tree, baseline, folder, env)
            spec = importlib.util.spec_from_file_location('iconcache_portrait', ROOT / 'apps/desktop/convert_portrait.py')
            converter = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(converter)
            portrait = folder / 'portrait.xrgb'
            portrait.write_bytes(converter.convert(ROOT / 'assets/brand/ciuki-logo.png'))
            review = os.environ.get('CIUKI_FRAMES')
            for case in CASES:
                frames = folder / f'frames-{case}'
                frames.mkdir()
                root = folder / f'root-{case}'
                root.mkdir()
                result = subprocess.run([str(binary), '--iconcache', case, str(frames), str(portrait), str(root)],
                                        capture_output=True, text=True, env=env, timeout=120)
                results[case] = result
                if review:
                    out = Path(review) / ('baseline' if baseline else 'after')
                    out.mkdir(parents=True, exist_ok=True)
                    for raw in frames.glob('*.xrgb'):
                        (out / (raw.stem + '.png')).write_bytes(png(raw.read_bytes(), 1024, 768))
        return results

    def test_icons_never_disappear(self):
        results = self.run_cases(ROOT, False)
        for case, result in results.items():
            with self.subTest(case=case):
                self.assertEqual(result.returncode, 0, result.stdout + '\n' + result.stderr[-3000:])
                self.assertIn('PASS iconcache', result.stdout)
                print(result.stdout.strip())

    @unittest.skipUnless(os.environ.get('ICONCACHE_TREE'), 'set ICONCACHE_TREE to the tree before the fix')
    def test_baseline_loses_icons(self):
        results = self.run_cases(Path(os.environ['ICONCACHE_TREE']), True)
        failing = [case for case, result in results.items() if result.returncode != 0]
        print('baseline fails:', ', '.join(failing))
        self.assertEqual(sorted(failing), sorted(CASES) if os.environ.get('ICONCACHE_ALL') else sorted(failing))
        self.assertTrue(failing, 'the code before the fix must show a lost icon')


if __name__ == '__main__':
    unittest.main()

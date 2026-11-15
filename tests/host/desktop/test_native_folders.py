"""fx-layout L5: the shell's folder-ID helpers and known-folder labels.
  nice -n 19 python3 -B -m unittest tests.host.desktop.test_native_folders
"""
# SPDX-License-Identifier: MIT
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[3]


class NativeFolderTests(unittest.TestCase):
    def test_folder_helpers(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='native-folders-', dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp)
            binary = folder / 'native-folders'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'), '-D_POSIX_C_SOURCE=200809L',
                            '-D_DEFAULT_SOURCE', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                            str(ROOT / 'tests/host/desktop/native_folders_test.c'), str(ROOT / 'apps/libdeskui/recent.c'),
                            '-o', str(binary)], check=True, env=env)
            # The production Italian catalogs (docs/design/localization.md).
            locale = folder / 'locale'
            subprocess.run(['python3', '-B', str(ROOT / 'scripts/l10n.py'), 'compile', '--out', str(locale)],
                           check=True, env=env, capture_output=True)
            result = subprocess.run([str(binary), str(locale)], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS fx-layout native shell folders:', result.stdout)
            self.assertIn('PASS fx-layout folder labels in Italian', result.stdout)
            print(result.stdout, end='')

    def test_labels_match_the_contract_table(self):
        """Every label is the contract's English display name and its
        Italian catalog entry is the contract's Italian display name."""
        folders = {f['id']: f for f in json.loads((ROOT / 'config/native-layout-folders.json').read_text())['folders']}
        header = (ROOT / 'apps/libdeskui/folder_labels.h').read_text()
        labels = [(int(i), text) for i, text in re.findall(r'\{(\d+),N_\("([^"]+)"\)\}', header)]
        self.assertGreaterEqual(len(labels), 30)
        self.assertEqual(len({i for i, _ in labels}), len(labels))
        catalog = dict(re.findall(r'^msgid "([^"]+)"\nmsgstr "([^"]*)"$', (ROOT / 'apps/libdeskui/po/it.po').read_text(), re.M))
        for folder_id, english in labels:
            with self.subTest(folder=folder_id):
                self.assertEqual(english, folders[folder_id]['english'])
                self.assertEqual(catalog[english], folders[folder_id]['italian'])
        # The folders the directive names are all labelled.
        for folder_id in (3, 5, 6, 8, 9, 10, 11, 12, 13, 23, 33, 45):
            self.assertIn(folder_id, {i for i, _ in labels})


if __name__ == '__main__':
    unittest.main()

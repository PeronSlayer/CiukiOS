#!/usr/bin/env python3
"""fx-redsd item 3: pinned build manifests record content only.

Lua, the desktop, TinyCC, Setup and the image pin the SHA-256 of the SDK
manifest; the desktop pins the Lua manifest and TinyCC the desktop manifest.
A timing field in any of them (build_seconds, compile_link_seconds) made an
otherwise identical rebuild, such as `make sdk` after the canonical build,
stale every payload pinned on it. The recipes print their timings instead.

Static checks on the recipes, plus the built manifests of this checkout when
present (no build is run here).
SPDX-License-Identifier: GPL-2.0-only
"""
import json
import os
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RECIPES = ('sdk/build_sdk.py', 'sdk/tests/check_sdk.py', 'apps/lua/build_lua.py',
           'apps/desktop/build_desktop.py', 'apps/sshd/build_sshd.py')
TIMING_KEY = re.compile(r'(seconds|elapsed|duration|_ns|_ms|timestamp)$')


def timing_keys(value, path=''):
    if isinstance(value, dict):
        for key, item in value.items():
            here = path + '.' + str(key)
            if TIMING_KEY.search(str(key)):
                yield here
            yield from timing_keys(item, here)
    elif isinstance(value, list):
        for index, item in enumerate(value):
            yield from timing_keys(item, f'{path}[{index}]')


class ManifestContent(unittest.TestCase):
    def test_recipes_write_no_timing_into_manifests(self):
        for name in RECIPES:
            text = (ROOT / name).read_text()
            # A timing value stored under a dictionary key ("x_seconds": ... or
            # evidence[...]['x_seconds']=...) ends up in a pinned manifest.
            found = re.findall(r"""["'](\w*(?:seconds|elapsed|duration)\w*)["']\s*\]?\s*[:=]""", text)
            self.assertEqual(found, [], name)

    def test_built_manifests_have_no_timing_fields(self):
        sdk = Path(os.environ.get('CIUKI_SDK', ROOT / 'build/tools/ciuki-sdk'))
        manifests = [sdk / 'manifest.json'] + [ROOT / 'build/apps' / n / 'manifest.json' for n in ('lua', 'desktop', 'tcc', 'sshd', 'setup')]
        present = [m for m in manifests if m.is_file()]
        if not present:
            raise unittest.SkipTest('no built manifest in this checkout')
        for manifest in present:
            data = json.loads(manifest.read_text())
            if manifest.parent == sdk and 'build_seconds' in data:
                raise unittest.SkipTest(str(sdk) + ' was built before fx-redsd (rebuild with make sdk)')
            self.assertEqual(list(timing_keys(data)), [], str(manifest))


if __name__ == '__main__':
    unittest.main()

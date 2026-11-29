#!/usr/bin/env python3
"""Historical user library target compilation; never execute i386 or PE.

Set CIUKI_HISTORICAL_SDK to an existing native SDK. Without it the ELF
profile reports a skip, not a native packaging pass. PE has no SDK dependency.
"""
from pathlib import Path
import json
import os
import re
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TARGET = runpy.run_path(str(ROOT / 'sdk/mesa-historical/target.py'))


class HistoricalTargets(unittest.TestCase):
    def check_profile(self, profile, sdk=None):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='gpuhist-target-', dir=parent) as tmp:
            folder = Path(tmp) / profile
            result = TARGET['build'](folder, profile=profile, sdk=sdk)
            self.assertEqual(result, json.loads((folder / 'manifest.json').read_text()))
            self.assertEqual(result['core_and_common_units'], 187)
            self.assertFalse(result['runtime_admitted'])
            self.assertIn('-nostdinc', result['flags'])
            self.assertIn('-mno-sse', result['flags'])
            self.assertNotIn('-mno-80387', result['flags'])
            self.assertFalse(any('-fsanitize=' in f for f in result['flags']))
            definitions = set()
            decoration = '_' if profile == 'pe' else ''
            for family, original_count in (('s3v', 14), ('trident', 5)):
                info = result['families'][family]
                self.assertEqual(info['original_driver_units'], original_count)
                # round 20: the s3v archive also holds the client library (s3v_session.c) and the X-less DRI loader (s3v_gl.c);
                # fx-tridentxp round 3: the trident archive the XP builder (trident_xp.c), the client library
                # (trident_client.c) and the X-less loader (trident_gl.c) (sdk/mesa-historical/build.py build)
                self.assertEqual(info['archive_members'],
                                 original_count + 193 + 2 * (family == 's3v') + 3 * (family == 'trident') + (profile == 'pe'))
                library = folder / info['library']
                current = TARGET['external_definitions'](library)
                self.assertFalse(definitions & current)
                definitions |= current
                prefix = decoration + 'gpuhist_' + family + '_'
                for name in ('api', '_mesa_create_context', '_tnl_CreateContext',
                             '_swrast_CreateContext', '_vbo_CreateContext', 'drmDMA'):
                    self.assertIn(prefix + name, current)
                # Verify actual object formats and the emitted instructions;
                # filename suffixes and command flags alone are insufficient.
                header = subprocess.check_output(['objdump', '-f', str(library)], text=True)
                self.assertEqual(header.count('file format ' + ('pe-i386' if profile == 'pe' else 'elf32-i386')),
                                 info['archive_members'])
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(library)], text=True)
                self.assertIsNone(re.search(r'%(?:xmm|ymm|zmm|mm)\d+\b', assembly))
                self.assertRegex(assembly, r'\bf(?:ld|st|add|mul)\w*\b')
                self.assertNotIn(decoration + 'ioctl', info['runtime_dependencies'])
                if profile == 'pe':
                    for unsupported in ('_ffs', '__imp____acrt_iob_func', '__imp___fdclass'):
                        self.assertNotIn(unsupported, info['runtime_dependencies'])
                self.assertTrue(any(s.removeprefix('__imp_').removeprefix(decoration).startswith('XML_')
                                    for s in info['runtime_dependencies']))
                print(f'{profile}/{family}: {info["archive_members"]} objects, '
                      f'{info["external_definitions"]} isolated definitions; runtime dependencies: '
                      + ', '.join(info['runtime_dependencies']), flush=True)
            print(f'{profile}: complete s3v/trident user archives, matching cores, '
                  'nm isolation/private closure, actual i686 format and x87/no-SIMD PASS', flush=True)

    def test_native(self):
        sdk = Path(os.environ.get('CIUKI_HISTORICAL_SDK', ROOT / 'build/tools/ciuki-sdk'))
        if not (sdk / 'manifest.json').is_file():
            self.skipTest('existing CiukiOS SDK required (CIUKI_HISTORICAL_SDK)')
        self.check_profile('native', sdk)

    def test_pe(self):
        self.check_profile('pe')


if __name__ == '__main__':
    unittest.main()

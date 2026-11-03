"""DirectPlay T1 refuses unqualified/altered PEs and a forged qualification bit."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import copy
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock
from scripts.win32 import upper_dlls, wine_upper

ROOT = Path(__file__).resolve().parents[4]


class Deployment(unittest.TestCase):
    def test_exact_hash_and_dllmain_evidence_are_both_required(self):
        record = json.loads(wine_upper.RECORD.read_text())
        parent = ROOT / 'build/host/win32/directplay'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as directory:
            folder = Path(directory)
            oracle = folder / 'qualification.json'
            for name in ('dplay.dll', 'dplayx.dll', 'dpwsockx.dll'):
                entry = record['dlls'][name]
                row = {'name': name, 'path': name, 'sha256': entry['sha256'],
                       'base': entry['base'], 'license': entry['license'], 'wine_reused': True}
                store = {'dlls': [row]}
                path = folder / name
                path.write_bytes(b'changed PE')
                with mock.patch.object(upper_dlls, 'UPPER_RECORD', oracle):
                    upper_dlls.dump(oracle, record)
                    with self.assertRaisesRegex(ValueError, 'mismatched reused Wine PE'):
                        upper_dlls.reject_unqualified_wine(folder, store)
                    # This hash matches bytes; evidence for that new hash does
                    # not exist. Changing only the boolean must not pass T1.
                    changed = copy.deepcopy(record)
                    digest = upper_dlls.sha(path)
                    row['sha256'] = changed['dlls'][name]['sha256'] = digest
                    changed['dlls'][name]['qualified'] = True
                    upper_dlls.dump(oracle, changed)
                    with self.assertRaisesRegex(ValueError, 'unqualified reused Wine PE'):
                        upper_dlls.reject_unqualified_wine(folder, store)
                    changed['dlls'][name]['qualified'] = False
                    upper_dlls.dump(oracle, changed)
                    with self.assertRaisesRegex(ValueError, 'unqualified reused Wine PE'):
                        upper_dlls.reject_unqualified_wine(folder, store)
                path.unlink()

    def test_image_readback_rejects_placeholders_changed_bytes_and_missing_h1(self):
        import hashlib
        import struct
        names = ('dplay.dll', 'dplayx.dll', 'dpwsockx.dll')
        parent = ROOT / 'build/host/win32/directplay'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as directory:
            image = Path(directory) / 'read-only-image'
            mbr = bytearray(2048); mbr[450] = 0x0c; mbr[510:512] = b'\x55\xaa'
            struct.pack_into('<II', mbr, 454, 1, 3); image.write_bytes(mbr)
            payloads = {n: b'MZ-qualified-fixture-' + n.encode() for n in names}
            record = {'dlls': {}, 'load': {'h0': {'dlls': {}, 'pe_sha256': {}},
                                           'h1': {'dlls': {}, 'pe_sha256': {}}}}
            rows = []
            for i, name in enumerate(names):
                digest = hashlib.sha256(payloads[name]).hexdigest(); base = 0x74000000 + i * 0x10000
                record['dlls'][name] = {'sha256': digest, 'qualified': True, 'base': base, 'size_of_image': 4096}
                record['load']['h0']['dlls'][name] = {'bound': True}
                record['load']['h1']['dlls'][name] = {'outcome': 'loaded', 'attach': [[name, 1]], 'detach': [[name, 1]]}
                for tier in ('h0', 'h1'): record['load'][tier]['pe_sha256'][name] = digest
                rows.append({'name': name, 'path': name, 'sha256': digest, 'base': base, 'size': 4096,
                             'version': [0, 0, 0, 0], 'wine_reused': True})
            def manifests():
                payloads['builtin-store.json'] = json.dumps({'dlls': rows}).encode()
                payloads['BUILTIN.BIN'] = struct.pack('<II', 1, len(rows)) + b''.join(
                    struct.pack('<64s65s3xII4H', r['name'].encode(), r['sha256'].encode(), r['base'], r['size'], *r['version']) for r in rows)
            def mtype(args):
                self.assertEqual(args[:3], ['mtype', '-i', str(image) + '@@512'])
                self.assertTrue(args[3].startswith('::/System/Win32/'))
                return payloads[args[3].removeprefix('::/System/Win32/')]
            manifests()
            # Model future genuine H1 qualification in an isolated test only.
            # The real DirectPlay entries stay pending in the production record.
            with mock.patch.object(wine_upper, 'QUALIFIED', set(names)), mock.patch.object(upper_dlls.subprocess, 'check_output', side_effect=mtype):
                self.assertEqual(upper_dlls.verify_directplay_image(image, record),
                                 {n: record['dlls'][n]['sha256'] for n in names})
                self.assertEqual(image.read_bytes(), bytes(mbr))
                raw = payloads[names[0]]; payloads[names[0]] = raw + b'changed'
                with self.assertRaisesRegex(ValueError, 'changed payload'):
                    upper_dlls.verify_directplay_image(image, record)
                payloads[names[0]] = raw
                rows[1]['wine_reused'] = False; manifests()
                with self.assertRaisesRegex(ValueError, 'placeholder or mismatched'):
                    upper_dlls.verify_directplay_image(image, record)
                rows[1]['wine_reused'] = True; manifests()
                payloads['BUILTIN.BIN'] += b'changed'
                with self.assertRaisesRegex(ValueError, 'binary manifest mismatch'):
                    upper_dlls.verify_directplay_image(image, record)
                manifests()
                record['load']['h1']['dlls'][names[2]]['attach'][0][1] = 0
                with self.assertRaisesRegex(ValueError, 'unqualified PE'):
                    upper_dlls.verify_directplay_image(image, record)

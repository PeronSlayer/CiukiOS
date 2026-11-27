"""Independent authored mixed-disc mastering/manifest checks; no guest runs."""
import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest

from scripts.test import cdaudio_fixtures
from tests.host.win32.media import cd_fixtures

ROOT = Path(__file__).resolve().parents[2]


class CDAudioAcceptance(unittest.TestCase):
    def test_three_tracks_reproducible_pcm_and_data(self):
        base = ROOT / 'build/host/cdaudio-acceptance'
        base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=base) as temp:
            a, b = Path(temp) / 'a', Path(temp) / 'b'
            first, second = cdaudio_fixtures.generate(a), cdaudio_fixtures.generate(b)
            self.assertEqual(first['files'], second['files'])
            self.assertEqual(first['tracks'], second['tracks'])
            self.assertEqual(first, json.loads((a / 'manifest.json').read_text()))
            toc, raw = cd_fixtures.parse(a / 'disc.cue')
            self.assertEqual([(t[0], t[1], t[4]) for t in toc],
                             [(1, 4, 0), (2, 0, 450), (3, 0, 1050)])
            self.assertEqual(len(raw) // 2352, first['leadout_lba'])
            self.assertEqual(first['leadout_lba'], 1650)
            self.assertEqual(raw[300*2352:450*2352], bytes(150*2352))
            for track in first['tracks'][1:]:
                start = track['index01_lba'] * 2352
                pcm = raw[start:start + track['sectors'] * 2352]
                self.assertEqual(len(pcm), 8 * 44100 * 4)
                self.assertEqual(hashlib.sha256(pcm).hexdigest(), track['pcm_sha256'])
                period = 32 if track['number'] == 2 else 64
                for i, (left, right) in enumerate(struct.iter_unpack('<hh', pcm)):
                    i %= 44100
                    self.assertEqual(left, 6000 if i // period % 2 else -6000)
                    self.assertEqual(right, 3000 if i // (period + 16) % 2 else -3000)
            self.assertNotEqual(first['tracks'][1]['pcm_sha256'], first['tracks'][2]['pcm_sha256'])
            iso = (a / 'data.iso').read_bytes()
            self.assertEqual(iso[16*2048:16*2048+7], b'\x01CD001\x01')
            self.assertIn(b'CiukiOS authored mixed-mode CD audio acceptance\r\n', iso)
            for name, info in first['files'].items():
                payload = (a / name).read_bytes()
                self.assertEqual(len(payload), info['bytes'])
                self.assertEqual(hashlib.sha256(payload).hexdigest(), info['sha256'])


if __name__ == '__main__':
    unittest.main()

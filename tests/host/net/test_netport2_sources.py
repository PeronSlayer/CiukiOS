"""Immutable original-unit provenance and packaged source integrity."""
import hashlib
import json
import re
import runpy
from pathlib import Path
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
DONOR = ROOT / 'third_party/linux-netport2-6.12'


class Netport2Sources(unittest.TestCase):
    def test_network_ledger_matches_sources(self):
        ledger = runpy.run_path(str(ROOT / 'scripts/hwledger.py'))
        generated, _ = ledger['build_families']()
        actual = json.loads((ROOT / 'config/hardware-support.json').read_text())['families']
        network = [f for f in generated if f['class'] == 'network']
        self.assertEqual(network, [f for f in actual if f['class'] == 'network'])
        self.assertEqual(ledger['overlap_errors'](network), [])
        implemented = {'net.realtek.8139cp', 'net.natsemi.dp83815', 'net.smsc.epic100', 'net.via.velocity', 'net.broadcom.b44', 'net.marvell.skge', 'net.marvell.sky2', 'net.3com.3c509', 'net.3com.3c515', 'net.ne2000.isapnp'}
        pending = set()
        for family in network:
            if family['id'] in implemented:
                self.assertEqual(family['functions']['network']['tier'], 'implemented')
            if family['id'] in pending:
                self.assertEqual(family['functions']['network']['tier'], 'absent')
                self.assertIsNone(family['owner']['driver'])

    def test_originals_and_source_archive(self):
        pin = json.loads((DONOR / 'UPSTREAM.json').read_text())
        self.assertEqual(pin['tag'], 'v6.12')
        self.assertEqual(len(pin['files']), 17)
        archive = DONOR / pin['archive']['file']
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), pin['archive']['sha256'])
        with tarfile.open(archive) as tf:
            self.assertEqual(len(tf.getmembers()), len(pin['files']))
            for record in pin['files']:
                data = (DONOR / record['path']).read_bytes()
                self.assertEqual(hashlib.sha256(data).hexdigest(), record['sha256'])
                self.assertEqual(hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest(), record['git_blob'])
                member = tf.getmember('linux-v6.12-netport2/' + record['path'])
                self.assertEqual(tf.extractfile(member).read(), data)
                self.assertEqual((member.uid, member.gid, member.mtime), (0, 0, 0))

    def test_release_source_and_credits(self):
        inventory = json.loads((ROOT / 'config/release-sources.json').read_text())['vendored']
        row = inventory['linux-netport2-6.12']
        self.assertEqual(row['source'], 'CIUKIOS.TXZ')
        self.assertEqual(row['shipped'], 'binary')
        includes = json.loads((ROOT / 'config/cd-components.json').read_text())['source_tree']['include']
        self.assertIn('third_party/linux-netport2-6.12/', includes)
        for notice in row['notices']:
            self.assertTrue((ROOT / notice).is_file())
        doc = (ROOT / 'docs/credits.md').read_text()
        line = next(line for line in doc.splitlines() if '| `third_party/linux-netport2-6.12/NOTICE.txt` |' in line)
        name, version, licence, _, status = [c.strip() for c in line.strip('|').split('|')]
        self.assertLessEqual(len(name), 40)
        self.assertLessEqual(len(version), 22)
        self.assertLessEqual(len(licence), 28)
        self.assertEqual(status, 'image')
        entries = re.findall(r'^CREDIT\(3, "([^"]*)", "([^"]*)", "([^"]*)"\)$',
                             (ROOT / 'apps/desktop/credits.inc').read_text(), re.M)
        self.assertEqual(entries.count((name, version, licence)), 1)


if __name__ == '__main__':
    unittest.main()

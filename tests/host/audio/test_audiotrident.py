"""Source provenance and exact upstream PCI/revision policy of audio ports."""
import hashlib
import json
from pathlib import Path
import re
import tarfile
import unittest
ROOT = Path(__file__).resolve().parents[3]
VENDOR = ROOT / 'third_party/linux-audiotrident'

def port_text(path):
    text = path.read_text()
    text = re.sub(r'\b(0x[0-9a-fA-F]+|[0-9]+)(\s*<<)', r'\1U\2', text)
    if path.name == 'trident_main.c':
        text = text.replace('voice->GVSel << 31', '(unsigned int)voice->GVSel << 31')
        text = re.sub(r'(?<!\))\b(voice->(?:CSO|ESO|Delta|Attribute))\s*<<', r'(unsigned int)\1 <<', text)
        text = re.sub(r'(ucontrol->value\.iec958\.status\[\d\])\s*<<', r'(unsigned int)\1 <<', text)
    text = re.sub(r"(&\s*)(0x[0-9a-fA-F]+)\b(?![uUlL])", r"\1\2U", text)
    return text

class AudioTridentSources(unittest.TestCase):
    def test_exact_blobs_and_archive(self):
        meta = json.loads((VENDOR / 'UPSTREAM.json').read_text())
        self.assertEqual(meta['tag'], 'v6.12')
        with tarfile.open(VENDOR / 'linux-v6.12-audiotrident-snapshot.tar.xz') as tar:
            self.assertEqual({p.name for p in tar.getmembers()}, {'linux-v6.12/' + row['path'] for row in meta['files']})
            for row in meta['files']:
                data = (VENDOR / 'upstream' / row['path']).read_bytes()
                self.assertEqual(hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest(), row['git_blob'])
                self.assertEqual(tar.extractfile('linux-v6.12/' + row['path']).read(), data)
    def test_only_documented_port_changes(self):
        for path in (VENDOR / 'port').rglob('*'):
            if path.is_file():
                source = VENDOR / 'upstream' / path.relative_to(VENDOR / 'port')
                self.assertEqual(path.read_text(), port_text(source), str(path))
    def test_all_upstream_units_compiled(self):
        import runpy
        recipe = runpy.run_path(str(ROOT / 'src/kernel/drivers/audiotrident/build.py'))
        self.assertEqual({p.stem for p in recipe['sources']()}, {'native', 'port', 'trident', 'trident_main', 'trident_memory', 'ens1370', 'ens1371', 'ak4531', 'util_mem'})
        self.assertEqual((VENDOR / 'upstream/sound/pci/ens1371.c').read_text(), '#define CHIP1371\n#include "ens1370.c"\n')
    def test_pci_tables_match_ledger(self):
        from scripts import hwledger as hw
        trident = hw.T('third_party/linux-audiotrident/upstream/sound/pci/trident/trident.c', 'snd_trident_ids')
        ens = hw.T('third_party/linux-audiotrident/upstream/sound/pci/ens1370.c', 'snd_audiopci_ids')
        self.assertEqual(trident.extract(ROOT)[0], {(0x1023, 0x2000), (0x1023, 0x2001), (0x1039, 0x7018)})
        self.assertEqual(ens.extract(ROOT)[0], {(0x1274, 0x5000), (0x1274, 0x1371), (0x1274, 0x5880), (0x1102, 0x8938)})
        families, errors = hw.build_families(ROOT)
        self.assertFalse(errors, errors)
        selected = [f for f in families if f['id'] in ('audio.trident.4dwave','audio.sis.7018','audio.ensoniq.es1370','audio.ensoniq.es1371','audio.ectiva.ev1938')]
        self.assertEqual({(int(i['vendor'],16),int(i['device'],16)) for f in selected for i in f['ids']}, trident.extract(ROOT)[0] | ens.extract(ROOT)[0])
        self.assertTrue(all(row['tier']=='implemented' for f in selected for row in f['functions'].values()))
    def test_revision_quirks_unchanged(self):
        # Every reset, SPDIF, amplifier and LineIO quirk remains byte-equivalent;
        # only unsigned numeric shifts are permitted elsewhere in this unit.
        original = VENDOR / 'upstream/sound/pci/ens1370.c'
        self.assertEqual((VENDOR / 'port/sound/pci/ens1370.c').read_text(), port_text(original))
        for name in ('es1371_amplifier_hack','es1371_ac97_reset_hack','es1371_spdif_present','ens1373_line_quirk'):
            self.assertIn(name, original.read_text())

if __name__ == '__main__':
    unittest.main()

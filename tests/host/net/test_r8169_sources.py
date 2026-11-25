"""Pinned donor integrity and exact early-chip PHY script preservation."""
# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import json
from pathlib import Path
import re
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
VENDOR = ROOT / 'third_party/linux-r8169-6.12'


class R8169Sources(unittest.TestCase):
    def test_phy_service_selection(self):
        phy = (VENDOR / 'upstream/realtek.c').read_text()
        table = phy.split('static struct phy_driver realtek_drvs[]', 1)[1]
        for identity, callback in (('0x001cc910', 'rtl8211_config_aneg'),
                                   ('0x001cc912', 'rtl8211b_resume'),
                                   ('0x001cc913', 'rtl8211c_config_init')):
            with self.subTest(identity=identity):
                record = table.split('PHY_ID_MATCH_EXACT(' + identity + ')', 1)[1].split('}, {', 1)[0]
                self.assertIn(callback, record)
        match = phy.split('static int rtlgen_match_phy_device(', 1)[1].split('\n}', 1)[0]
        self.assertIn('phydev->phy_id == RTL_GENERIC_PHYID', match)
        self.assertIn('!rtlgen_supports_2_5gbps(phydev)', match)
        self.assertRegex(phy, r'#define RTL_GENERIC_PHYID\s+0x001cc800')
        probe = phy.split('static bool rtlgen_supports_2_5gbps(', 1)[1].split('\n}', 1)[0]
        self.assertRegex(probe, r'phy_write\(phydev, RTL821x_PAGE_SELECT, 0xa61\);\s*'
                         r'val = phy_read\(phydev, 0x13\);\s*'
                         r'phy_write\(phydev, RTL821x_PAGE_SELECT, 0\);')
        self.assertIn('val & MDIO_PMA_SPEED_2_5G', probe)
        resume = phy.split('static int rtlgen_resume(', 1)[1].split('\n}', 1)[0]
        self.assertIn('genphy_resume(phydev)', resume)
        self.assertIn('msleep(20)', resume)

    def test_early_chip_firmware_and_led_exclusions(self):
        main = (VENDOR / 'upstream/r8169_main.c').read_text()
        phy = (VENDOR / 'upstream/r8169_phy_config.c').read_text()
        scripts = {2: 'rtl8169s', 3: 'rtl8169s', 4: 'rtl8169sb',
                   5: 'rtl8169scd', 6: 'rtl8169sce'}
        for version, script in scripts.items():
            with self.subTest(version=version):
                # Each early entry has a name only: no firmware operand.
                entry = re.search(r'\[RTL_GIGA_MAC_VER_0' + str(version) + r'\]\s*=\s*\{([^}]+)\}', main)[1]
                self.assertRegex(entry.strip(), r'^"[^"]+"$')
                self.assertRegex(phy, r'\[RTL_GIGA_MAC_VER_0' + str(version) +
                                 r'\]\s*=\s*' + script + r'_hw_phy_config\s*,')
        self.assertRegex(main, r'else if \(tp->mac_version > RTL_GIGA_MAC_VER_06\)\s*'
                         r'tp->leds = rtl8168_init_leds\(dev\);')

    def test_early_tally_layout_matches_upstream(self):
        upstream = (VENDOR / 'upstream/r8169_main.c').read_text()
        port = (ROOT / 'src/kernel/drivers/net_r8169.c').read_text()
        original = upstream.split('struct rtl8169_counters {', 1)[1].split('/* new since RTL8125 */', 1)[0]
        expected = [(int(bits), name) for bits, name in re.findall(r'__le(\d+)\s+(\w+)\s*;', original)]
        copied = port.split('struct r69_counters {', 1)[1].split('};', 1)[0]
        actual = []
        for bits, names in re.findall(r'uint(\d+)_t\s+([^;]+);', copied):
            actual.extend((int(bits), name.strip()) for name in names.split(','))
        self.assertEqual(expected, actual)
        self.assertEqual(sum(bits for bits, name in expected), 64 * 8)

    def test_original_blobs_and_source_archive(self):
        manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
        self.assertEqual(manifest['version'], 'v6.12')
        archive_path = VENDOR / manifest['archive']
        self.assertEqual(hashlib.sha256(archive_path.read_bytes()).hexdigest(), manifest['archive_sha256'])
        with tarfile.open(archive_path) as archive:
            self.assertEqual(set(archive.getnames()), set(manifest['files']))
            for name, entry in manifest['files'].items():
                with self.subTest(path=name):
                    data = (VENDOR / name).read_bytes()
                    self.assertEqual(hashlib.sha256(data).hexdigest(), entry['sha256'])
                    blob = b'blob ' + str(len(data)).encode() + b'\0' + data
                    self.assertEqual(hashlib.sha1(blob).hexdigest(), entry['git_blob_sha1'])
                    self.assertEqual(data, archive.extractfile(name).read())
                    self.assertEqual(archive.getmember(name).mtime, 0)

    def test_phy_scripts_are_exact_upstream_batches(self):
        upstream = (VENDOR / 'upstream/r8169_phy_config.c').read_text()
        port = (ROOT / 'src/kernel/drivers/net_r8169_phy.inc').read_text()
        for family in ('rtl8169s', 'rtl8169scd', 'rtl8169sce'):
            with self.subTest(family=family):
                function = upstream.split('static void ' + family + '_hw_phy_config', 1)[1]
                original = re.search(r'phy_reg_init\[\] = (\{.*?\n\t\});', function, re.S)[1]
                copied = re.search(r'r69_' + family + r'\[\] = (\{.*?\n\t\});', port, re.S)[1]
                self.assertEqual(original, copied)


if __name__ == '__main__':
    unittest.main()

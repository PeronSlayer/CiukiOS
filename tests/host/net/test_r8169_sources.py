"""Pinned donor integrity and frozen translation-reference comparisons.

The compiled original-unit XID/PHY/native callback evidence is in netlinux_run.py.
These retained oracles keep the independent pre-migration reference meaningful.
"""
# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import json
from pathlib import Path
import re
import runpy
import subprocess
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
VENDOR = ROOT / 'third_party/linux-r8169-6.12'


class R8169Sources(unittest.TestCase):
    def test_every_xid_against_upstream_admission(self):
        """Execute the frozen reference decoder; the donor table is the oracle.

        netlinux_run.py separately executes the production original-unit decoder.

        PCI aliases alone cannot distinguish later chips sharing 8168.
        Include unknown XIDs and all ignored/reserved TxConfig bits, rather
        than testing only one successful value for each supported version.
        """
        main = (VENDOR / 'upstream/r8169_main.c').read_text()
        table = main.split('} mac_info[] = {', 1)[1].split('\n\t};', 1)[0]
        active = re.sub(r'/\*.*?\*/', '', table, flags=re.S)
        records = [(int(mask, 16), int(value, 16), int(version))
                   for mask, value, version in re.findall(
                       r'\{\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*RTL_GIGA_MAC_VER_(\d+)', active)]
        self.assertEqual(len(records), 47)
        model = (ROOT / 'tests/host/net/r8169_test.inc').read_text()
        refused = model.split('later_xids[] = {', 1)[1].split('};', 1)[0]
        self.assertEqual({int(x, 16) for x in re.findall(r'0x[0-9a-f]+', refused)},
                         {value for mask, value, version in records if version > 6})
        port = (ROOT / 'tests/host/net/reference/net_r8169.c').read_text()
        decoder = 'static unsigned r69_version(' + port.split(
            'static unsigned r69_version(', 1)[1].split('\n}', 1)[0] + '\n}\n'
        program = '#include <stdint.h>\n#include <stdio.h>\n#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))\n'
        program += decoder + '''
int main(void)
{
    for (unsigned xid = 0; xid < 4096; xid++)
        printf("%u %u\\n", r69_version(xid << 20), r69_version((xid << 20) | 0xfffff));
    return 0;
}
'''
        out = ROOT / 'build/host/r8169_xid_oracle'
        out.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-x', 'c', '-', '-o', str(out)],
                       input=program, text=True, check=True)
        actual = subprocess.check_output([str(out)], text=True).splitlines()
        self.assertEqual(len(actual), 4096)
        for config, line in enumerate(actual):
            xid = config & 0xfcf  # rtl_init_one's TxConfig extraction
            version = next((v for mask, value, v in records if xid & mask == value), 0)
            expected = version if version in (2, 3, 4, 5, 6) else 0
            # Explicitly restored, separately documented historical paths.
            if not version:
                if not xid & 0xfc8:
                    expected = 1
                elif xid & 0x7c8 == 0x300:
                    expected = 11
            with self.subTest(txconfig=f'{config << 20:08x}'):
                self.assertEqual([int(v) for v in line.split()], [expected, expected])

    def test_every_named_chip_accounted_for(self):
        main = (VENDOR / 'upstream/r8169_main.c').read_text()
        table = main.split('} rtl_chip_infos[] = {', 1)[1].split('\n};', 1)[0]
        firmware = dict(re.findall(r'#define\s+(FIRMWARE_\w+)\s+"([^"]+)"', main))
        expected = []
        for version, body in re.findall(r'\[RTL_GIGA_MAC_VER_(\d+)\]\s*=\s*\{([^}]*)\}', table):
            name = re.search(r'"([^"]+)"', body)[1]
            fw = re.search(r'\bFIRMWARE_\w+', body)
            tier = 'implemented' if int(version) in (2, 3, 4, 5, 6, 11) else 'absent'
            expected.append((version, name, tier, firmware[fw[0]] if fw else 'none'))
        self.assertEqual(len(expected), 46)
        document = (ROOT / 'docs/design/rtl8169-port.md').read_text()
        actual = re.findall(r'^\| (\d+) \| ([^|]+) \| (implemented|absent) \| ([^|]+) \|$',
                            document, re.M)
        self.assertEqual([(v, name.strip(), tier, fw.strip()) for v, name, tier, fw in actual], expected)
        ledger = runpy.run_path(str(ROOT / 'scripts/hwledger.py'))
        families, errors = ledger['build_families']()
        self.assertEqual(errors, [])
        absent = next(f for f in families if f['id'] == 'net.realtek.r8169-later')
        versions = re.search(r'Absent named rtl_chip_infos MAC records: ([\d,]+)\.', absent['notes'])[1]
        self.assertEqual(versions.split(','), [v for v, name, tier, fw in expected if tier == 'absent'])
        self.assertEqual(absent['functions']['network']['tier'], 'absent')

    def test_first_pcie_source_paths(self):
        main = (VENDOR / 'upstream/r8169_main.c').read_text()
        phy = (VENDOR / 'upstream/r8169_phy_config.c').read_text()
        port = (ROOT / 'tests/host/net/reference/net_r8169.c').read_text()
        entry = re.search(r'\[RTL_GIGA_MAC_VER_11\]\s*=\s*\{([^}]+)\}', main)[1]
        self.assertRegex(entry.strip(), r'^"[^"]+"$')  # no firmware operand
        self.assertRegex(main, r'0x7c8, 0x300,\s*RTL_GIGA_MAC_VER_11')
        self.assertIn('if ((xid & 0x7c8) == 0x300) return 11;', port)
        script = phy.split('static void rtl8168bb_hw_phy_config(', 1)[1].split('\n}', 1)[0]
        self.assertRegex(script, r'phy_write\(phydev, 0x1f, 0x0001\);\s*'
                         r'phy_set_bits\(phydev, 0x16, BIT\(0\)\);\s*'
                         r'phy_write\(phydev, 0x10, 0xf41b\);\s*'
                         r'phy_write\(phydev, 0x1f, 0x0000\);')
        self.assertRegex(main, r'\[RTL_GIGA_MAC_VER_11\]\s*= rtl_hw_start_8168b')
        self.assertRegex(main, r'static void rtl_hw_start_8168b\([^}]+~Beacon_en', re.S)
        self.assertRegex(main, r'status & RxFIFOOver &&\s*tp->mac_version == RTL_GIGA_MAC_VER_11')
        self.assertIn('d->media_control == 11 && (cause & 0x40)', port)

    def test_complete_upstream_pci_ledger(self):
        ledger = runpy.run_path(str(ROOT / 'scripts/hwledger.py'))
        families, errors = ledger['build_families']()
        self.assertEqual(errors, [])
        for source, names in (
                (ROOT / 'third_party/linux-forcedeth/forcedeth.c',
                 ('net.nvidia.forcedeth', 'net.nvidia.forcedeth-later')),
                (VENDOR / 'upstream/r8169_main.c',
                 ('net.realtek.8169', 'net.realtek.r8169-later'))):
            with self.subTest(source=source.name):
                specs = [f for f in ledger['FAMILIES'] if f['id'] in names]
                later = next(s for s in specs if s['id'] == names[1])
                donor = later['source'].extract(ROOT)[0]
                aliases = {'REALTEK': 0x10ec, 'NCUBE': 0x10ff, 'DLINK': 0x1186,
                           'AT': 0x1259, 'USR': 0x16ec,
                           'PCI_VENDOR_ID_DLINK': 0x1186, 'PCI_VENDOR_ID_LINKSYS': 0x1737}
                expected = {(aliases[v] if v in aliases else int(v, 16), int(d, 16)) for v, d in donor}
                actual = {(int(e['vendor'], 16), int(e['device'], 16))
                          for f in families if f['id'] in names for e in f['ids']}
                self.assertEqual(actual, expected)
                self.assertEqual(later['functions']['network']['tier'], 'absent')
                self.assertEqual(next(f for f in families if f['id'] == names[0])['functions']['network']['tier'], 'implemented')

    def test_forcedeth_pinned_source_and_formats(self):
        vendor = ROOT / 'third_party/linux-forcedeth'
        manifest = json.loads((vendor / 'UPSTREAM.json').read_text())
        self.assertEqual(manifest['version'], 'Linux v6.12, forcedeth 0.64')
        for name, digest in manifest['files'].items():
            self.assertEqual(hashlib.sha256((vendor / name).read_bytes()).hexdigest(), digest)
        self.assertEqual(manifest['git_blob_sha1'], {
            'forcedeth.c': '720f577929dbf0a3386f84bf324e535e8e62b4c9',
            'GPL-2.0': 'ff0812fd89cc41fc1b1ed6732a621057d30ed2ad',
        })
        with tarfile.open(vendor / 'linux-v6.12-forcedeth-source.tar.gz') as archive:
            self.assertEqual(archive.getnames(),
                             ['linux-v6.12-forcedeth/GPL-2.0', 'linux-v6.12-forcedeth/forcedeth.c'])
            for name, digest in manifest['git_blob_sha1'].items():
                with self.subTest(path=name):
                    data = (vendor / name).read_bytes()
                    blob = b'blob ' + str(len(data)).encode() + b'\0' + data
                    self.assertEqual(hashlib.sha1(blob).hexdigest(), digest)
                    member = archive.getmember('linux-v6.12-forcedeth/' + name)
                    self.assertEqual(data, archive.extractfile(member).read())
                    self.assertTrue(member.isfile())
                    self.assertEqual((member.mtime, member.uid, member.gid, member.mode),
                                     (0, 0, 0, 0o644))
        sums = {name: digest for digest, name in
                (line.split() for line in (vendor / 'SHA256SUMS').read_text().splitlines())}
        self.assertEqual(sums, manifest['files'])
        donor = (vendor / 'forcedeth.c').read_text().split('static const struct pci_device_id pci_tbl[]', 1)[1]
        records = re.findall(r'PCI_DEVICE\(0x10DE, (0x[0-9A-F]+)\),\s*\.driver_data = ([^,]+)', donor)
        self.assertEqual(len(records), 40)
        self.assertEqual(manifest['matched_pci_ids'], ['10de:' + ident[2:].lower() for ident, flags in records[:11]])
        for n, (ident, flags) in enumerate(records[:11]):
            with self.subTest(identity=ident):
                self.assertEqual('DEV_HAS_LARGEDESC' in flags, n >= 3)
                self.assertEqual('DEV_HAS_HIGH_DMA' in flags, n >= 7)
                self.assertEqual('DEV_HAS_STATISTICS_V1' in flags, n >= 7)
                self.assertEqual('DEV_NEED_TIMERIRQ' in flags, n < 7)
                self.assertNotIn('DEV_HAS_MGMT_UNIT', flags)
                self.assertNotIn('DEV_HAS_POWER_CNTRL', flags)
                self.assertNotIn('DEV_HAS_PAUSEFRAME_TX', flags)

    def test_forcedeth_production_admission_and_capabilities(self):
        """Execute the production selectors against the independent donor.

        Family traffic models cannot prove that an alias selects every
        upstream capability bit, or that an unlisted ID stays refused.
        """
        donor = (ROOT / 'third_party/linux-forcedeth/forcedeth.c').read_text()
        defines = dict(re.findall(r'^#define\s+(DEV_\w+)\s+(0x[0-9a-fA-F]+)\b', donor, re.M))
        table = donor.split('static const struct pci_device_id pci_tbl[]', 1)[1]
        records = re.findall(r'PCI_DEVICE\(0x10DE, (0x[0-9A-F]+)\),\s*\.driver_data = ([^,]+)', table)
        self.assertEqual(len(records), 40)
        expected = []
        for identity, expression in records[:11]:  # contracted nForce through MCP04
            flags = 0
            for name in expression.strip().split('|'):
                flags |= int(defines[name.strip()], 16)
            expected.append((int(identity, 16), flags, 1))
        port = (ROOT / 'tests/host/net/reference/net_forcedeth.c').read_text()
        selectors = port.split('static bool nf_match(', 1)[1].split('static bool nf_idle(', 1)[0]
        program = '#include <stdio.h>\n#include <ciuki/registry.h>\n'
        program += '\n'.join('#define ' + name + ' ' + value for name, value in defines.items()) + '\n'
        program += 'static bool nf_match(' + selectors + '''
int main(void)
{
    for (unsigned id = 0; id <= 0xffff; id++) {
        struct pci_func p = { .vendor = 0x10de, .device = id, .class_code = 2 };
        unsigned flags = nf_capabilities(id);
        bool matched = nf_match(&p);
        if (flags || matched) printf("%u %u %u\\n", id, flags, matched);
        if (!matched) continue;
        for (unsigned vendor = 0; vendor <= 0xffff; vendor++) {
            p.vendor = vendor;
            if (nf_match(&p) != (vendor == 0x10de)) return 1;
        }
        p.vendor = 0x10de;
        for (unsigned cls = 0; cls <= 0xff; cls++) {
            p.class_code = cls;
            for (unsigned sub = 0; sub <= 0xff; sub++) {
                p.subclass = sub;
                if (nf_match(&p) != (cls == 2 && sub == 0)) return 2;
            }
        }
    }
    return 0;
}
'''
        out = ROOT / 'build/host/forcedeth_admission_oracle'
        out.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                        '-x', 'c', '-', '-o', str(out)], input=program, text=True, check=True)
        actual = [tuple(map(int, line.split())) for line in
                  subprocess.check_output([str(out)], text=True).splitlines()]
        self.assertEqual(actual, sorted(expected))

    def test_forcedeth_hardware_declarations_match_donor(self):
        """The register model shares this header with production.

        Compare it to the independently pinned donor so a changed register,
        descriptor flag or PHY constant cannot make both agree incorrectly.
        Only whitespace/comments, Linux's little-endian integer spelling and
        the unsigned one-bit shifts needed by UBSan are adapted here.
        """
        donor = (ROOT / 'third_party/linux-forcedeth/forcedeth.c').read_text()
        header = (ROOT / 'src/kernel/drivers/net_forcedeth_hw.h').read_text()
        start = '#define TX_WORK_PER_LOOP'
        end = '#define NV_RESTART_RX         0x2'

        def declarations(text):
            self.assertEqual(text.count(start), 1)
            self.assertEqual(text.count(end), 1)
            text = start + text.split(start, 1)[1].split(end, 1)[0] + end
            text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
            text = text.replace('__le32', 'uint32_t')
            text = re.sub(r'\b1u(?=\s*<<)', '1', text)
            return [re.sub(r'\s+', '', line) for line in text.splitlines() if line.strip()]

        expected = declarations(donor)
        self.assertEqual(len(expected), 459)
        self.assertEqual(declarations(header), expected)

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
        port = (ROOT / 'tests/host/net/reference/net_r8169.c').read_text()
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

    def test_historical_blobs_and_source_archive(self):
        """MAC 01/TBI's donor is independent of the v6.12 source subset."""
        manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
        historical = manifest['historical_adaptation']
        self.assertEqual(historical['version'], 'Linux v2.6.20-rc7, r8169 2.2LK')
        self.assertEqual(historical['git_blob_sha1'], '577babd4c9386559001b725e030f9b56b878a894')
        self.assertEqual(set(historical['files']),
                         {'historical/r8169-v2.6.20-rc7.c', 'historical/COPYING'})
        self.assertTrue(set(historical['files']).isdisjoint(manifest['files']))
        source = historical['files']['historical/r8169-v2.6.20-rc7.c']
        self.assertEqual(source['git_blob_sha1'], historical['git_blob_sha1'])
        self.assertEqual(source['path'], historical['path'])
        self.assertEqual(historical['files']['historical/COPYING']['git_blob_sha1'],
                         'ca442d313d86dc67e0a2e5d584b465bd382cbf5c')
        archive_path = VENDOR / historical['archive']
        self.assertEqual(hashlib.sha256(archive_path.read_bytes()).hexdigest(),
                         historical['archive_sha256'])
        with tarfile.open(archive_path) as archive:
            self.assertEqual(archive.getnames(), sorted(historical['files']))
            for name, entry in historical['files'].items():
                with self.subTest(path=name):
                    data = (VENDOR / name).read_bytes()
                    self.assertEqual(hashlib.sha256(data).hexdigest(), entry['sha256'])
                    blob = b'blob ' + str(len(data)).encode() + b'\0' + data
                    self.assertEqual(hashlib.sha1(blob).hexdigest(), entry['git_blob_sha1'])
                    self.assertEqual(data, archive.extractfile(name).read())
                    member = archive.getmember(name)
                    self.assertTrue(member.isfile())
                    self.assertEqual((member.mtime, member.uid, member.gid), (0, 0, 0))
                    self.assertEqual(member.mode, 0o644)
                    self.assertEqual((member.uname, member.gname), ('', ''))
                    self.assertEqual((member.uname, member.gname, member.mode), ('', '', 0o644))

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

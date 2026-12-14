#!/usr/bin/env python3
"""Pins, upstream table agreement, baseline IDs and generic AHCI class."""
import hashlib
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
PIN = ROOT / "third_party/linux-sata"
meta = json.loads((PIN / "UPSTREAM.json").read_text())
assert meta["ref"] == "v6.12"
for name, expected in meta["files"].items():
    assert hashlib.sha256((PIN / "upstream" / name).read_bytes()).hexdigest() == expected, name
core = (ROOT / "src/kernel/drivers/sata_controller.c").read_text()
sil = (PIN / "upstream/drivers/ata/sata_sil.c").read_text()
piix = (PIN / "upstream/drivers/ata/ata_piix.c").read_text()

def table(text, pattern):
    start = re.search(pattern, text).end()
    return text[start:text.index("};", start)]

def numeric_rows(text):
    return [tuple(int(x, 0) for x in re.findall(r"0x[\da-fA-F]+|\d+", row))
            for row in re.findall(r"\{([^{}]+)\}", re.sub(r"/\*.*?\*/", "", text, flags=re.S))]

assert numeric_rows(table(sil, r"sil_port\[\]\s*=\s*\{")) == numeric_rows(table(core, r"sil_regs\[4\]\[9\]\s*=\s*\{"))
for donor, adapter in (("ich5_map_db", "ich5_map"), ("ich6_map_db", "ich6_map"), ("ich6m_map_db", "ich6m_map")):
    body = table(piix, donor + r"\s*=\s*\{")
    body = body[body.index(".map = {"):]
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    values = {"P0": 0, "P1": 1, "P2": 2, "P3": 3, "IDE": -1, "NA": -2, "RV": -3}
    rows = [tuple(values[x] for x in re.findall(r"\b(?:P[0-3]|IDE|NA|RV)\b", row)) for row in re.findall(r"\{([^{}]+)\}", body)]
    actual = [tuple(map(int, re.findall(r"-?\d+", row))) for row in re.findall(r"\{([^{}]+)\}", table(core, adapter + r"\[\d+\]\[4\]\s*=\s*\{"))]
    assert rows == actual, donor

ids = [(int(v, 16), int(d, 16)) for v, d in re.findall(r"\{0x([\da-f]+),0x([\da-f]+),SATA_", core)]
assert len(ids) == 38  # includes the class-gated IDE/AHCI alternatives
ahci = (PIN / "upstream/drivers/ata/ahci.c").read_text()
assert re.search(r'/\* Generic, PCI class code for AHCI \*/\s*\{ PCI_ANY_ID, PCI_ANY_ID, PCI_ANY_ID, PCI_ANY_ID,\s*PCI_CLASS_STORAGE_SATA_AHCI, 0xffffff, board_ahci \}', ahci)
for device in ("2829", "2922"):
    assert re.search(r'PCI_VDEVICE\(INTEL, 0x' + device + r'\), board_ahci_pcs_quirk\s*\}', ahci)
pcs = ahci[ahci.index("static void ahci_intel_pcs_quirk(", ahci.index("static void ahci_intel_pcs_quirk(") + 1):]
pcs = pcs[:pcs.index("\n}")]
assert "AHCI_HFLAG_INTEL_PCS_QUIRK" in pcs and "tmp16 |= hpriv->port_map;" in pcs
assert "pci_read_config_word(pdev, PCS_6, &tmp16);" in pcs
assert "pci_write_config_word(pdev, PCS_6, tmp16);" in pcs
assert "max(ahci_nr_ports(hpriv->cap), fls(hpriv->port_map))" in ahci
ahci_h = (PIN / "upstream/drivers/ata/ahci.h").read_text()
assert re.search(r'PCS_6\s*= 0x92', ahci_h)
nv = (PIN / "upstream/drivers/ata/sata_nv.c").read_text()
pci_ids = dict(re.findall(r"^#define\s+(\w+)\s+(0x[\da-fA-F]+)\b", (PIN / "upstream/include/linux/pci_ids.h").read_text(), re.M))
for symbol in ("NFORCE2S_SATA", "NFORCE3S_SATA", "NFORCE3S_SATA2", "NFORCE_CK804_SATA", "NFORCE_CK804_SATA2", "NFORCE_MCP04_SATA", "NFORCE_MCP04_SATA2"):
    macro = "PCI_DEVICE_ID_NVIDIA_" + symbol
    assert macro in nv and (0x10de, int(pci_ids[macro], 0)) in ids, macro
for vendor, devices, donor in (
    (0x1095, [0x3112, 0x3114, 0x3512], "sata_sil.c"),
    (0x1106, [0x3149, 0x3249], "sata_via.c"),
    (0x1039, [0x0180, 0x0181], "sata_sis.c"),
    (0x10b9, [0x5287, 0x5289], "sata_uli.c"),
    (0x1166, [0x0240], "sata_svw.c"),
    (0x105a, [0x3371, 0x3373, 0x3375, 0x3376, 0x3570, 0x3571, 0x3574, 0x3577, 0x3d73, 0x3d75], "sata_promise.c"),
):
    source = (PIN / "upstream/drivers/ata" / donor).read_text().lower()
    for device in devices:
        assert (vendor, device) in ids and f"0x{device:04x}" in source
print(f"PASS SATA: {len(meta['files'])} exact Linux v6.12 pins, SiI and ICH table oracles, baseline match list")

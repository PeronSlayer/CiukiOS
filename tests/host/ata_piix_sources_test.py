#!/usr/bin/env python3
"""fx-piixmwdma: the PIIX/ICH multiword DMA path (src/kernel/drivers/ata_piix.c,
ata_eh.c and the host test tables in tests/host/ata_piix_mwdma_test.inc)
against the pinned Linux v6.12 donors (third_party/linux-sata/upstream,
sha256 in UPSTREAM.json): piix_port_info MWDMA/UDMA masks per PCI ID,
piix_set_timings (control bits, register masks, ISP/RTC table, UDMACTL),
do_pata_set_dmamode's needed_pio[], ata_id_xfermask word 63,
ata_down_xfermask_limit's MWDMA branch, ata_verify_xfer and the
libata-pata-timings.c cycle table and word 65 rule."""
import hashlib
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
PIN = ROOT / "third_party/linux-sata"
UP = PIN / "upstream"
meta = json.loads((PIN / "UPSTREAM.json").read_text())
assert meta["ref"] == "v6.12"
DONORS = ("drivers/ata/ata_piix.c", "drivers/ata/libata-core.c", "drivers/ata/libata-pata-timings.c",
          "include/linux/ata.h")
for name in DONORS:
    assert hashlib.sha256((UP / name).read_bytes()).hexdigest() == meta["files"][name], name

piix = (UP / "drivers/ata/ata_piix.c").read_text()
core = (UP / "drivers/ata/libata-core.c").read_text()
timings = (UP / "drivers/ata/libata-pata-timings.c").read_text()
ata_h = (UP / "include/linux/ata.h").read_text()
ours = (ROOT / "src/kernel/drivers/ata_piix.c").read_text()
ours_eh = (ROOT / "src/kernel/drivers/ata_eh.c").read_text()
test = (ROOT / "tests/host/ata_piix_mwdma_test.inc").read_text()
checks = 0


def ata_enum(name, seen=()):
    m = re.search(r"\b" + name + r"\s*=\s*([^,\n]+),", ata_h)
    assert m and name not in seen, name
    expr = re.sub(r"/\*.*?\*/", "", m.group(1)).strip()
    expr = re.sub(r"\b(ATA_[A-Z0-9_]+)\b", lambda r: str(ata_enum(r.group(1), seen + (name,))), expr)
    return int(eval(expr, {}))


def numbers(text):
    return [int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+", text)]


# piix_port_info[]: the MWDMA and UDMA masks of every PATA port type.
block = re.search(r"static struct ata_port_info piix_port_info\[\] = \{(.*?)\n\};", piix, re.S).group(1)
ports = {}
for name, body in re.findall(r"\[(\w+)\]\s*=[^{]*\{(.*?)\n\t\}", block, re.S):
    masks = dict(re.findall(r"\.(mwdma_mask|udma_mask)\s*=\s*(ATA_\w+)", body))
    ports[name] = tuple(ata_enum(masks[k]) if k in masks else 0 for k in ("mwdma_mask", "udma_mask"))
assert ports["piix_pata_mwdma"] == (0x06, 0) and ports["ich_pata_100_nomwdma1"] == (0x04, 0x3f)
checks += 1
# piix_pci_tbl: every generic PATA function (any subsystem) and its port type.
table = re.search(r"piix_pci_tbl\[\] = \{(.*?)\n\};", piix, re.S).group(1)
linux = {}
for dev, kind in re.findall(r"\{ 0x8086, 0x([0-9A-Fa-f]{4}), PCI_ANY_ID, PCI_ANY_ID, 0, 0, (\w+) \}", table):
    if "pata" in kind:
        linux[int(dev, 16)] = ports[kind]
assert len(linux) == 21, len(linux)
# The host test's detection table, which the C test holds the planner to.
rows = re.search(r"ports\[\] = \{(.*?)\};", test, re.S).group(1)
tested = {}
for dev, maximum, mwdma in re.findall(r"\{(0x[0-9a-f]{4}),(-?\d+),(\d+)\}", rows):
    tested[int(dev, 16)] = (int(mwdma), int(maximum))
assert set(tested) == set(linux), sorted(set(tested) ^ set(linux))
for dev, (mwdma, udma) in linux.items():
    assert tested[dev] == (mwdma, udma.bit_length() - 1), (hex(dev), tested[dev], mwdma, udma)
    checks += 1
assert "uint8_t mwdma = 0x06;" in ours and "case 0x27df: case 0x269e: s->maximum = 5; s->layout = 1; mwdma = 0x04; break;" in ours
checks += 1
# piix_check_450nx_errata clears both DMA masks of both ports; the planner
# assigns mwdma_mask only after the 450NX and channel-disabled refusals.
for port in (0, 1):
    for mask in ("mwdma_mask", "udma_mask"):
        assert f"host->ports[{port}]->{mask} = 0;" in piix
assert ours.index('"intel_450nx_erratum"') < ours.index('"channel_disabled"') < ours.index("s->mwdma_mask = mwdma;")
checks += 1

# piix_set_timings: ISP/RTC table, control bits, register masks, UDMACTL.
lt = re.search(r"u8 timings\[\]\[2\]\s*=\s*\{(.*?)\};", piix, re.S).group(1)
ot = re.search(r"static const uint8_t timing\[\]\[2\] = \{(.*?)\};", ours, re.S).group(1)
tt = re.search(r"static const uint8_t timings\[\]\[2\] = \{(.*?)\};", test, re.S).group(1)
assert numbers(lt) == numbers(ot) == numbers(tt) == [0, 0, 0, 0, 1, 0, 2, 1, 2, 3]
pairs = list(zip(numbers(lt)[::2], numbers(lt)[1::2]))
checks += 1
for needle in ("if (pio >= 2)\n\t\tcontrol |= 1;\t/* TIME1 enable */",
               "if (ata_pio_need_iordy(adev))\n\t\tcontrol |= 2;\t/* IE enable */",
               "if (adev->class == ATA_DEV_ATA)\n\t\tcontrol |= 4;\t/* PPE enable */",
               "if (adev->pio_mode < XFER_PIO_0 + pio)\n\t\t/* Enable DMA timing only */\n\t\tcontrol |= 8;",
               "master_data &= 0xff0f;", "master_data |= (control << 4);",
               "slave_data &= (ap->port_no ? 0x0f : 0xf0);",
               "slave_data |= ((timings[pio][0] << 2) | timings[pio][1])\n\t\t\t\t\t\t<< (ap->port_no ? 4 : 0);",
               "master_data &= 0xccf0;", "(timings[pio][0] << 12) |\n\t\t\t(timings[pio][1] << 8);",
               "master_data |= 0x4000;", "if (ap->udma_mask) {",
               "udma_enable &= ~(1 << (2 * ap->port_no + adev->devno));"):
    assert needle in piix, needle
    checks += 1
# ata_pio_need_iordy: PIO3 and up, or IDENTIFY word 49 bit 11 (IORDY).
assert "if (adev->pio_mode > XFER_PIO_2)\n\t\treturn 1;" in core and "if (ata_id_has_iordy(adev->id))\n\t\treturn 1;" in core
assert re.search(r"#define ata_id_has_iordy\(id\) \(\(id\)\[ATA_ID_CAPABILITY\] & \(1 << 11\)\)", ata_h)
assert ata_enum("ATA_ID_CAPABILITY") == 49
# Ours: TIME, IE (cap is word 49, bytes 98-99), PPE (word 0 bit 15 clear),
# DTE; the cleared bits of the 16-bit IDETIM write split into two bytes.
for needle in ("(pio >= 2 ? 1u : 0)", "(device_pio > 2 || (cap & 0x800) ? 2u : 0)", "(!(id[1] & 0x80) ? 4u : 0)",
               "(device_pio < pio ? 8u : 0)", "unsigned cap = id[98] | (unsigned)id[99] << 8;"):
    assert needle in ours, needle
master = (~0xccf0 & 0xffff) | 0x4000
slave = (~0xff0f & 0xffff) | 0x4000
assert f"ata_plan_add(p, port, u ? 0x{slave & 0xff:02x} : 0x{master & 0xff:02x}, control << (4 * u))" in ours
assert f"ata_plan_add(p, port + 1, u ? 0x{slave >> 8:02x} : 0x{master >> 8:02x}," in ours
assert "0x40 | (u ? 0 : (timing[pio][0] << 4) | timing[pio][1])" in ours
assert "ata_plan_add(p, 0x44, 0x0fu << (4 * s->channel),\n                           ((timing[pio][0] << 2) | timing[pio][1]) << (4 * s->channel))" in ours
assert "return s->maximum < 0 || ata_plan_add(p, 0x48, 1u << (2 * s->channel + u), 0);" in ours
checks += 6

# do_pata_set_dmamode, MWDMA branch: needed_pio[] drives the PIO timing.
m = re.search(r"const unsigned int needed_pio\[3\] = \{\s*(XFER_PIO_\d), (XFER_PIO_\d), (XFER_PIO_\d)\s*\};", piix)
needed = [int(x[-1]) for x in m.groups()]
assert needed == [0, 3, 4] and "piix_set_timings(ap, adev, pio);" in piix
assert numbers(re.search(r"piix_mwdma_pio\[3\] = \{(.*?)\}", ours).group(1)) == needed
test_needed = re.findall(r"needed(?:_pio)?\[3\] = \{(.*?)\}", test)
assert len(test_needed) == 2 and all(numbers(x) == needed for x in test_needed)
assert "piix_set_timings(s, u, piix_mwdma_pio[mode], (unsigned)pio, id, p)" in ours
checks += 1

# libata-pata-timings.c: the PIO and MWDMA cycles; ata_timing_compute
# lengthens an MWDMA0-2 cycle to word 65 when word 53 bit 1 is set.
rows = {mode: int(cycle) for mode, cycle in
        re.findall(r"^\t\{ (XFER_(?:PIO|MW_DMA)_\d),(?:\s*\d+,){7}\s*(\d+),\s*\d+ \},", timings, re.M)}
pio_cycle = [rows[f"XFER_PIO_{n}"] for n in range(5)]
assert pio_cycle == numbers(re.search(r"piix_pio_cycle\[\] = \{(.*?)\}", ours).group(1)) == [600, 383, 240, 180, 120]
assert [rows[f"XFER_MW_DMA_{n}"] for n in range(3)] == [480, 150, 120]
assert "if (id[ATA_ID_FIELD_VALID] & 2) {\t/* EIDE drive */" in timings
assert "} else if (speed >= XFER_MW_DMA_0 && speed <= XFER_MW_DMA_2)\n\t\t\tp.cycle = id[ATA_ID_EIDE_DMA_MIN];" in timings
assert ata_enum("ATA_ID_FIELD_VALID") == 53 and ata_enum("ATA_ID_EIDE_DMA_MIN") == 65
assert "unsigned valid = id[106] | (unsigned)id[107] << 8;" in ours and "unsigned ns = id[130] | (unsigned)id[131] << 8;" in ours
assert "ns > piix_pio_cycle[piix_mwdma_pio[mode]]" in ours
# The cycle of each needed_pio timing is its ISP + RTC clocks at 33 MHz
# (Intel 290550-001 2.3.10 IDETIM: ISP 5/4/3/2, RTC 4/3/2/1 clocks).
for mode in (2, 3, 4):
    isp, rtc = pairs[mode]
    assert ((5 - isp) + (4 - rtc)) * 30 == pio_cycle[mode], mode
test_cycles = numbers(re.search(r"static const unsigned cycle\[3\] = \{(.*?)\}", test).group(1))
assert test_cycles == [pio_cycle[n] for n in needed]
checks += 5

# ata_id_xfermask word 63; ata_down_xfermask_limit; ata_verify_xfer.
assert "mwdma_mask = id[ATA_ID_MWDMA_MODES] & 0x07;" in core and ata_enum("ATA_ID_MWDMA_MODES") == 63
assert "unsigned mask = id[126] & 7u & s->mwdma_mask;" in ours
assert ("} else if (mwdma_mask) {\n\t\t\thighbit = fls(mwdma_mask) - 1;\n\t\t\tmwdma_mask &= ~(1 << highbit);\n"
        "\t\t\tif (!mwdma_mask)\n\t\t\t\treturn -ENOENT;\n\t\t}") in core
assert ("} else if (mwdma) {\n            mwdma &= ~(1u << (fls8(mwdma) - 1));\n            if (!mwdma) return -1;\n"
        "        }") in ours_eh
assert "case ATA_DNXFER_FORCE_PIO:\n\t\tmwdma_mask = 0;\n\t\tudma_mask = 0;" in core
assert "case ATA_DNXFER_FORCE_PIO:\n        mwdma = 0;\n        udma = 0;" in ours_eh
assert "if ((dev->mwdma_mask || dev->udma_mask) && ata_is_pio(qc->tf.protocol))" in core
assert "if (!dma_command && (dev->xfer.mwdma_mask || dev->xfer.udma_mask)) return;" in ours_eh
checks += 5
print(f"PASS fx-piixmwdma Linux v6.12 ata_piix/libata donor oracle: {len(DONORS)} pins, {checks} table/sequence checks")

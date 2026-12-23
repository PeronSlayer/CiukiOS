#!/usr/bin/env python3
"""fx-piixmwdma: the PIIX/ICH multiword DMA path (src/kernel/drivers/ata_piix.c,
ata_eh.c and the host test tables in tests/host/ata_piix_mwdma_test.inc)
against the pinned Linux v6.12 donors (third_party/linux-sata/upstream and,
for libata-pata-timings.c, third_party/linux-pata-amd/upstream; sha256 in
each UPSTREAM.json): piix_port_info MWDMA/UDMA masks per PCI ID,
piix_set_timings (control bits, register masks, ISP/RTC table, UDMACTL),
do_pata_set_dmamode's needed_pio[], ata_id_xfermask word 63,
ata_down_xfermask_limit's MWDMA branch, ata_verify_xfer, the
libata-pata-timings.c cycle table and word 65 rule and (round 2) the
__ata_dev_quirks rows ported to src/kernel/drivers/ata_quirks.c."""
import hashlib
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
PINS = {name: ROOT / "third_party" / name for name in ("linux-sata", "linux-pata-amd")}
DONORS = (("linux-sata", "drivers/ata/ata_piix.c"), ("linux-sata", "drivers/ata/libata-core.c"),
          ("linux-pata-amd", "drivers/ata/libata-pata-timings.c"), ("linux-sata", "include/linux/ata.h"),
          ("linux-sata", "include/linux/libata.h"))
for pin, name in DONORS:
    meta = json.loads((PINS[pin] / "UPSTREAM.json").read_text())
    assert meta["ref"] == "v6.12", pin
    assert hashlib.sha256((PINS[pin] / "upstream" / name).read_bytes()).hexdigest() == meta["files"][name], name
# Round 2: one copy of libata-pata-timings.c, the linux-pata-amd pin.
assert "drivers/ata/libata-pata-timings.c" not in json.loads((PINS["linux-sata"] / "UPSTREAM.json").read_text())["files"]
assert not (PINS["linux-sata"] / "upstream/drivers/ata/libata-pata-timings.c").exists()


def donor(pin, name):
    return (PINS[pin] / "upstream" / name).read_text()


piix = donor("linux-sata", "drivers/ata/ata_piix.c")
core = donor("linux-sata", "drivers/ata/libata-core.c")
timings = donor("linux-pata-amd", "drivers/ata/libata-pata-timings.c")
ata_h = donor("linux-sata", "include/linux/ata.h")
libata_h = donor("linux-sata", "include/linux/libata.h")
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

# ---- round 2: __ata_dev_quirks (libata-core.c) and ata_quirks.c ----------
quirks_c = (ROOT / "src/kernel/drivers/ata_quirks.c").read_text()
chipset_c = (ROOT / "src/kernel/drivers/ata_chipset.c").read_text()
chipset_h = (ROOT / "src/kernel/include/ciuki/ata_chipset.h").read_text()
core_lines = core.splitlines()


def c_string(text):
    return None if text == "NULL" or text == "0" else json.loads(text)


# The pinned table, row by row with its line number, in order.
start = core_lines.index("static const struct ata_dev_quirks_entry __ata_dev_quirks[] = {") + 1
end = core_lines.index("};", start) + 1
assert (start, end) == (3947, 4218), (start, end)
row_re = re.compile(r'\{\s*("(?:[^"\\]|\\.)*")\s*,\s*("(?:[^"\\]|\\.)*"|NULL|0)\s*,\s*([^}]*?)\s*,?\s*\}')
table_text = "\n".join(core_lines[start:end - 1])
linux_rows = []
for m in row_re.finditer(table_text):
    line = start + 1 + table_text.count("\n", 0, m.start())
    flags = {f.strip() for f in m.group(3).split("|") if f.strip()}
    linux_rows.append((line, c_string(m.group(1)), c_string(m.group(2)), flags))
assert len(linux_rows) == sum(1 for text in core_lines[start:end - 1] if re.match(r'\t\{ "', text)) == 127, len(linux_rows)
assert all(f <= {"0"} or all(x.startswith("ATA_QUIRK_") for x in f) for _, _, _, f in linux_rows)
PORTED = {"ATA_QUIRK_NODMA", "ATA_QUIRK_IVB"}
expected = [(line, model, rev, flags) for line, model, rev, flags in linux_rows if flags & PORTED]
# Every ported row carries only the ported quirks (no mixed row is split).
assert all(flags <= PORTED for _, _, _, flags in expected)
assert [line for line, *_ in expected] == list(range(3949, 3979)) + [4064, 4066], [line for line, *_ in expected]
# Our rows, in order.
body = re.search(r"ata_quirk_rows\[\] = \{(.*?)\n\};", quirks_c, re.S).group(1)
ours_rows = [(c_string(m.group(1)), c_string(m.group(2)), {f.strip() for f in m.group(3).split("|")})
             for m in row_re.finditer(body)]
assert ours_rows == [(model, rev, flags) for _, model, rev, flags in expected], (ours_rows, expected)
checks += 1
# The cited lines and comments are the pinned ones.
for number, text in ((3947, "static const struct ata_dev_quirks_entry __ata_dev_quirks[] = {"),
                     (3948, "\t/* Devices with DMA related problems under Linux */"),
                     (4063, "\t/* Devices which get the IVB wrong */"),
                     (4065, "\t/* Maybe we should just add all TSSTcorp devices... */"),
                     (4220, "static unsigned int ata_dev_quirks(const struct ata_device *dev)"),
                     (4242, "}"), (4244, "static bool ata_dev_nodma(const struct ata_device *dev)"),
                     (4265, "static int ata_is_40wire(struct ata_device *dev)"),
                     (4361, "\tif (ata_dev_nodma(dev)) {"), (2821, "\tdev->quirks |= ata_dev_quirks(dev);"),
                     (1108, "void ata_id_c_string(const u16 *id, unsigned char *s,")):
    assert core_lines[number - 1] == text, (number, core_lines[number - 1])
for cited in ("lines 3947-4218", "lines 3948-3978", "lines 4063-4066", "lines 4220-4242", "lines 1108-1119"):
    assert cited in quirks_c, cited
assert "/* Devices with DMA related problems under Linux */" in body and "/* Devices which get the IVB wrong */" in body
checks += 1
# ata_dev_quirks: the first matching row wins; model and optional revision
# through glob_match against ata_id_c_string of words 27 (40) and 23 (8).
assert ("\twhile (ad->model_num) {\n\t\tif (glob_match(ad->model_num, model_num) &&\n"
        "\t\t    (!ad->model_rev || glob_match(ad->model_rev, model_rev))) {") in core
assert "\t\t\treturn ad->quirks;\n\t\t}\n\t\tad++;\n\t}\n\treturn 0;\n}" in core
assert "ata_id_c_string(dev->id, model_num, ATA_ID_PROD, sizeof(model_num));" in core
assert "ata_id_c_string(dev->id, model_rev, ATA_ID_FW_REV, sizeof(model_rev));" in core
assert "unsigned char model_num[ATA_ID_PROD_LEN + 1];" in core and "unsigned char model_rev[ATA_ID_FW_REV_LEN + 1];" in core
assert [ata_enum(n) for n in ("ATA_ID_PROD", "ATA_ID_PROD_LEN", "ATA_ID_FW_REV", "ATA_ID_FW_REV_LEN")] == [27, 40, 23, 8]
assert "char model[41], rev[9];" in quirks_c
assert "ata_identity_decode(model, id, 27, 40);" in quirks_c and "ata_identity_decode(rev, id, 23, 8);" in quirks_c
assert ("if (ata_glob_match(q->model, model) && (!q->rev || ata_glob_match(q->rev, rev)))\n"
        "            return q->quirks;") in quirks_c
# ata_id_c_string: len - 1 characters, then trailing spaces removed.
assert ("\tata_id_string(id, s, ofs, len - 1);\n\n\tp = s + strnlen(s, len - 1);\n"
        "\twhile (p > s && p[-1] == ' ')\n\t\tp--;\n\t*p = '\\0';") in core
shared = (ROOT / "src/shared/ata_identity.h").read_text()
assert "while (n < width && out[n]) n++;" in shared and "while (n && out[n - 1] == ' ') n--;" in shared
checks += 1
# Linux's first-match rule over the whole table equals ours over the ported
# rows only if no earlier unported row can match a device a later ported row
# matches. Two globs whose literal prefixes (before the first metacharacter)
# diverge match no common string; a literal model is tested directly.


def glob_match(pat, s):
    """lib/glob.c v6.12 glob_match, transcribed."""
    p = i = 0
    back_p = back_i = None
    while True:
        c = s[i] if i < len(s) else ""
        i += 1
        d = pat[p] if p < len(pat) else ""
        p += 1
        literal = False
        if d == "?":
            if c == "":
                return False
            continue
        if d == "*":
            if p >= len(pat):
                return True
            back_p, back_i = p, i - 1
            i -= 1
            continue
        if d == "[":
            if c == "":
                return False
            inverted = p < len(pat) and pat[p] == "!"
            k = p + inverted
            a = pat[k] if k < len(pat) else ""
            k += 1
            match = False
            while True:
                b = a
                if a == "":
                    literal = True
                    break
                if pat[k:k + 1] == "-" and pat[k + 1:k + 2] not in ("]", ""):
                    b = pat[k + 1]
                    k += 2
                elif pat[k:k + 1] == "-" and pat[k + 1:k + 2] == "":
                    literal = True
                    break
                match |= a <= c <= b
                a = pat[k] if k < len(pat) else ""
                k += 1
                if a == "]":
                    break
            if not literal:
                if match != inverted:
                    p = k
                    continue
                if c == "" or back_p is None:
                    return False
                p, i = back_p, back_i + 1
                back_i += 1
                continue
        if d == "\\" and not literal:
            d = pat[p] if p < len(pat) else ""
            p += 1
        if c == d:
            if d == "":
                return True
            continue
        if c == "" or back_p is None:
            return False
        p, i = back_p, back_i + 1
        back_i += 1


def literal_prefix(pat):
    return re.split(r"[*?\[\\]", pat, maxsplit=1)[0]


def disjoint(a, b):
    """True when no string matches both globs (a sufficient test)."""
    if a is None or b is None:
        return False
    plain_a, plain_b = literal_prefix(a) == a, literal_prefix(b) == b
    if plain_a:
        return not glob_match(b, a)
    if plain_b:
        return not glob_match(a, b)
    pa, pb = literal_prefix(a), literal_prefix(b)
    return not (pa.startswith(pb) or pb.startswith(pa))


ported_lines = {line for line, *_ in expected}
shadow = 0
for line, model, rev, flags in expected:
    for other_line, other_model, other_rev, other_flags in linux_rows:
        if other_line >= line:
            break
        if other_line in ported_lines:
            continue
        assert disjoint(model, other_model) or disjoint(rev, other_rev), (line, other_line)
        shadow += 1
between = [row for row in linux_rows if 3978 < row[0] < 4064]   # after the NODMA block, before the IVB rows
assert len(between) == 36 and shadow == 2 * len(between), (len(between), shadow)
checks += 1
# The transcription agrees with the C test's glob vectors.
vectors = re.findall(r'\{"((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)", (true|false)\}',
                     re.search(r"static void test_mwdma_glob\(void\)(.*?)\n\}\n", test, re.S).group(1))
assert len(vectors) == 43, len(vectors)
for pat, s, match in vectors:
    pat, s = json.loads('"' + pat + '"'), json.loads('"' + s + '"')
    assert glob_match(pat, s) == (match == "true"), (pat, s)
for _, model, rev, _ in expected:
    assert glob_match(model, model.replace("[02]", "0").replace("[34]", "3").replace("[HJN]", "H").replace("*", ""))
checks += 1
# libata.h bit numbers; ata_dev_xfermask's NODMA clause; ata_is_40wire.
names = re.findall(r"^\t(__ATA_QUIRK_\w+),", libata_h, re.M)
assert names.index("__ATA_QUIRK_NODMA") == 1 and names.index("__ATA_QUIRK_IVB") == 7
assert "#define ATA_QUIRK_NODMA (1u << 1)" in chipset_h and "#define ATA_QUIRK_IVB   (1u << 7)" in chipset_h
assert "\tif (ata_dev_nodma(dev)) {\n\t\txfer_mask &= ~(ATA_MASK_MWDMA | ATA_MASK_UDMA);" in core
assert "\treturn dev->quirks & ATA_QUIRK_NODMA;\n}" in core
assert "\tif (dev->quirks & ATA_QUIRK_IVB)\n\t\treturn ata_drive_40wire_relaxed(dev->id);\n\treturn ata_drive_40wire(dev->id);" in core
assert ("\tif (ata_id_is_sata(dev_id))\n\t\treturn false;\t/* SATA */\n\tif ((dev_id[ATA_ID_HW_CONFIG] & 0xE000) == 0x6000)"
        "\n\t\treturn false;\t/* 80 wire */\n\treturn true;") in ata_h
assert "\tif ((dev_id[ATA_ID_HW_CONFIG] & 0x2000) == 0x2000)\n\t\treturn false;\t/* 80 wire */\n\treturn true;" in ata_h
assert ata_enum("ATA_ID_HW_CONFIG") == 93
assert ("    if (quirks & ATA_QUIRK_IVB) return (hw & 0x2000) != 0x2000;\n    if (ata_identify_is_sata(id)) return false;\n"
        "    return (hw & 0xe000) != 0x6000;") in chipset_h and "unsigned hw = id[186] | (unsigned)id[187] << 8;" in chipset_h
nodma = chipset_c.index('if (quirks & ATA_QUIRK_NODMA) { s->reason = "nodma_quirk"; return -1; }')
assert nodma < chipset_c.index("bool udma = s->maximum >= 0") < chipset_c.index("if (mode < 0 && mwdma) {")
assert "(!s->cable80 || ata_is_40wire(id, quirks))" in chipset_c
checks += 1
print(f"PASS fx-piixmwdma Linux v6.12 ata_piix/libata donor oracle: {len(DONORS)} pins, {checks} table/sequence checks, "
      f"{len(expected)} __ata_dev_quirks rows ported of {len(linux_rows)}")

"""Pinned upstream inputs are the admission oracle, independent of native tables."""
import hashlib
import json
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[3]
vendor = {"INTEL": 0x8086, "SI": 0x1039, "NVIDIA": 0x10de,
          "AMD": 0x1022, "AL": 0x10b9}
base = root / "third_party/linux-audioroute"
manifest = json.loads((base / "UPSTREAM.json").read_text())
for path, digest in manifest["files"].items():
    assert hashlib.sha256((base / path).read_bytes()).hexdigest() == digest, path
text = (base / "upstream/sound/pci/intel8x0.c").read_text()
table = re.search(r"snd_intel8x0_ids\[\] = \{(.*?)\n};", text, re.S).group(1)
rows = re.findall(r"PCI_VDEVICE\((\w+), (0x[0-9a-f]+)\), (DEVICE_\w+)", table)
assert len(rows) == 23
out = ["/* Generated from pristine Linux v6.12 snd_intel8x0_ids. */",
       "static const struct { unsigned vendor, device, bytes; } upstream_ac97_ids[] = {"]
for v, d, kind in rows:
    size = 256 if kind == "DEVICE_ALI" else 64 if kind == "DEVICE_INTEL" else 128
    out.append(f"    {{0x{vendor[v]:04x}, {d}, {size}}},")
out.append("};\n")
Path(sys.argv[1]).write_text("\n".join(out))
print("AC97 upstream oracle: 23 IDs, complete reference hashes PASS")

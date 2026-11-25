#!/usr/bin/env python3
"""fx-nv30 round 3: the method tables of the CiukiOS pushbuffer verifier
(docs/design/f7-family-nvidia-nv30.md section 15, gpuplat decision D5).

Pre-NV50 nouveau has no upstream command verifier: Linux 6.1.100
nouveau_gem_ioctl_pushbuf (nouveau_gem.c) only validates buffers and applies
relocations before it CALLs or JMPs into the client's push buffer. The
verifier admits a method only if the upstream rnndb class definitions that
Mesa 21.3.9 ships define it for the bound class, or if the upstream nv30
Gallium driver writes it as a raw SUBC_3D(0x....) method. This script reads
exactly those upstream files from the shared tree third_party/mesa-21.3.9
and writes methods.h (one allow bitmap per class group, bit n = method 4n,
0x0000-0x1ffc). The host test checks that methods.h is this script's output.

Rules for the rnndb headers (headergen2 output): every register or register
group starts a block after a blank line; the first #define of a block is the
method (or the first element of an array "NAME(i0) (base + stride*(i0))",
expanded with NAME__LEN, or the __LEN of the shortest prefix group that has
one); the other defines of the block are its fields and values."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
NOUVEAU = ROOT / "third_party/mesa-21.3.9/src/gallium/drivers/nouveau"
HEADERS = {
    "3d": NOUVEAU / "nv30/nv30-40_3d.xml.h",
    "2d": NOUVEAU / "nv30/nv01_2d.xml.h",
    "m2mf": NOUVEAU / "nv_m2mf.xml.h",
    "object": NOUVEAU / "nv_object.xml.h",
}
DRIVER = sorted((NOUVEAU / "nv30").glob("nv30_*.c"))
WINSYS = NOUVEAU / "nv30/nv30_winsys.h"
OUT = HERE / "methods.h"
LIMIT = 0x2000

# Class groups: (C name, classes with their nv_object.xml.h names, method prefixes).
GROUPS = (
    ("NV61_VFY_RANKINE", (("NV30_3D_CLASS", 0x0397), ("NV35_3D_CLASS", 0x0497), ("NV34_3D_CLASS", 0x0697)),
     ("NV30_3D_", "NV35_3D_"), True),
    ("NV61_VFY_CURIE", (("NV40_3D_CLASS", 0x4097), ("NV44_3D_CLASS", 0x4497)), ("NV30_3D_", "NV35_3D_", "NV40_3D_"), True),
    ("NV61_VFY_M2MF", (("NV03_M2MF_CLASS", 0x0039),), ("NV03_M2MF_",), False),
    ("NV61_VFY_SURF2D", (("NV04_SURFACE_2D_CLASS", 0x0042), ("NV10_SURFACE_2D_CLASS", 0x0062)),
     ("NV04_SURFACE_2D_",), False),
    ("NV61_VFY_SWZSURF", (("NV04_SURFACE_SWZ_CLASS", 0x0052), ("NV20_SURFACE_SWZ_CLASS", 0x009e),
                          ("NV30_SURFACE_SWZ_CLASS", 0x039e), ("NV40_SURFACE_SWZ_CLASS", 0x309e)),
     ("NV04_SURFACE_SWZ_",), False),
    ("NV61_VFY_SIFM", (("NV04_SIFM_CLASS", 0x0077), ("NV05_SIFM_CLASS", 0x0063), ("NV10_SIFM_CLASS", 0x0089),
                       ("NV30_SIFM_CLASS", 0x0389), ("NV40_SIFM_CLASS", 0x3089)), ("NV03_SIFM_", "NV05_SIFM_"), False),
)
# Methods every graph object accepts (nv_object.xml.h): NOP and NOTIFY.
# NV40_GRAPH_PM_TRIGGER (performance counters) is a kernel facility and
# stays refused.
GENERIC = ("NV04_GRAPH_NOP", "NV04_GRAPH_NOTIFY")

STRIPES = []
DEFINE = re.compile(r"#define\s+(\w+)(\(i0\))?\s+(.*)$")
ARRAY = re.compile(r"\(0x([0-9a-fA-F]+)\s*\+\s*0x([0-9a-fA-F]+)\*\(i0\)\)")


def parse(path):
    """Method defines of one header: {name: [offsets]} and {name: value}."""
    blocks, block = [], []
    for line in path.read_text().splitlines():
        if not line.strip():
            if block:
                blocks.append(block)
            block = []
            continue
        m = DEFINE.match(line.strip())
        if m:
            block.append(m.groups())
    if block:
        blocks.append(block)
    values = {}
    for b in blocks:
        for name, arr, val in b:
            if not arr:
                try:
                    values[name] = int(val, 0)
                except ValueError:
                    pass
    methods = {}
    for b in blocks:
        name, arr, val = b[0]
        if name.startswith("RNNDB") or name.endswith(("__MASK", "__SHIFT", "__ESIZE", "__LEN", "__SIZE")):
            continue
        if arr:
            m = ARRAY.match(val.strip())
            if not m:
                raise SystemExit(f"{path.name}: unparsed array {name} {val}")
            base, stride = int(m.group(1), 16), int(m.group(2), 16)
            count, prefix = None, name
            while count is None and prefix:
                count = values.get(prefix + "__LEN")
                prefix = prefix.rpartition("_")[0]
            if count is None:
                # A stripe member without any __LEN (the fixed-function
                # lighting, register-combiner and texture clip-plane stripes
                # of nv30-40_3d.xml.h): only element 0 is admitted, its
                # length is not in the upstream definition.
                count = 1
                STRIPES.append(name)
            methods[name] = [base + stride * i for i in range(count)]
        else:
            if name not in values or name.endswith("_CLASS"):
                continue
            methods[name] = [values[name]]
    return methods, values


def raw_driver_methods():
    """Methods the upstream nv30 Gallium driver writes without an rnndb
    definition: BEGIN_NV04(push, SUBC_3D(0x....), n) in nv30_*.c (n
    incrementing methods) and the scalar NV30_3D_/NV40_3D_ defines of
    nv30_winsys.h ("XXX: rnn"). The NV40_3D_VTXTEX_* stripes of that header
    are not admitted: the driver exposes no vertex sampler
    (nv30_screen.c:344-346 return 0 for PIPE_SHADER_VERTEX)."""
    found = set()
    for path in DRIVER:
        for m in re.finditer(r"BEGIN_NV04\(push, SUBC_3D\(0x([0-9a-fA-F]+)\), (\d+)\)", path.read_text()):
            for i in range(int(m.group(2))):
                found.add((int(m.group(1), 16) + 4 * i, path.name))
    for m in re.finditer(r"#define (NV[34]0_3D_\w+) (0x[0-9a-fA-F]+)\s*$", WINSYS.read_text(), re.M):
        found.add((int(m.group(2), 16), WINSYS.name))
    return found


def indexed_driver_methods(methods, values):
    """Round 4 (lead decision 4): arrays the driver indexes by texture unit
    beyond their own __LEN. nv30_fragtex.c:139-140 writes
    TEX_FILTER_OPTIMIZATION(unit) for every enabled unit, and units reach
    the TEX block's NV30_3D_TEX_OFFSET__LEN (8; the family reports 8
    fragment samplers, sdk/gallium/nouveau/nv30_family.c), while the rnndb
    gives TEX_FILTER_OPTIMIZATION a __LEN of 4 (nv30-40_3d.xml.h:1277-1279;
    envytools rnndb/graph/nv30-40_3d.xml at 058c4f7092a2, 2015-06-29, the
    latest revision of that file, defines the same 4). Units 8-15 stay
    refused: no upstream definition (the rnndb TEX arrays stop at 8)."""
    text = (NOUVEAU / "nv30/nv30_fragtex.c").read_text()
    if "NV30_3D(TEX_FILTER_OPTIMIZATION(unit))" not in text:
        return set()
    offsets = methods["NV30_3D_TEX_FILTER_OPTIMIZATION"]          # the header's array, expanded to __LEN
    base, stride = offsets[0], offsets[1] - offsets[0]
    return {(base + stride * u, "nv30_fragtex.c") for u in range(values["NV30_3D_TEX_FILTER_OPTIMIZATION__LEN"],
                                                                  values["NV30_3D_TEX_OFFSET__LEN"])}


def build():
    parsed = {k: parse(p) for k, p in HEADERS.items()}
    every = {}
    for methods, _ in parsed.values():
        every.update(methods)
    objvalues = parsed["object"][1]
    raw = raw_driver_methods() | indexed_driver_methods(parsed["3d"][0], parsed["3d"][1])
    out, summary = [], []
    for cname, classes, prefixes, is3d in GROUPS:
        for oname, oclass in classes:
            if objvalues.get(oname) != oclass:
                raise SystemExit(f"nv_object.xml.h: {oname} is not {oclass:#06x}")
        bits = [0] * (LIMIT // 4 // 32)
        names = 0
        for name, offsets in every.items():
            if not name.startswith(prefixes) and name not in GENERIC:
                continue
            names += 1
            for off in offsets:
                if off % 4 or off >= LIMIT:
                    raise SystemExit(f"{name}: method {off:#x} outside 0x0000-0x1ffc")
                if off < 0x100:
                    continue  # subchannel/FIFO methods are never admitted from a client range
                bits[off // 128] |= 1 << ((off // 4) % 32)
        rawn = 0
        if is3d:
            for off, _ in sorted(raw):
                if 0x100 <= off < LIMIT and not off % 4:
                    bits[off // 128] |= 1 << ((off // 4) % 32)
                    rawn += 1
        count = sum(bin(w).count("1") for w in bits)
        summary.append((cname, [c for _, c in classes], names, rawn, count))
        out.append(f"/* {cname}: classes {', '.join(f'0x{c:04x}' for _, c in classes)}; "
                   f"{names} upstream definitions{f' + {rawn} raw driver methods' if rawn else ''}; "
                   f"{count} methods admitted */")
        out.append(f"static const uint32_t {cname.lower()}_methods[{len(bits)}] = {{")
        for i in range(0, len(bits), 8):
            out.append("    " + ", ".join(f"0x{w:08x}u" for w in bits[i:i + 8]) + ",")
        out.append("};")
    text = ["/* SPDX-License-Identifier: MIT", " * Generated by gen_methods.py from the upstream Mesa 21.3.9 files below;",
            " * do not edit. Bit n of a table admits method 4n of the class group.",
            *(f" *   {p.relative_to(ROOT)}" for p in HEADERS.values()),
            " *   raw SUBC_3D(0x....) methods of src/gallium/drivers/nouveau/nv30/nv30_*.c and",
            f" *   {WINSYS.relative_to(ROOT)} (scalar defines)",
            " */", "#ifndef CIUKI_NV61_METHODS_H", "#define CIUKI_NV61_METHODS_H",
            "#ifndef CIUKI_LINUXDRM_LINUX_H   /* the module side has the kernel's uintN_t (ciuki_linuxdrm.h) */",
            "#include <stdint.h>", "#endif",
            *out, "#endif", ""]
    return "\n".join(text), summary


def main():
    text, summary = build()
    if "--check" in sys.argv:
        if OUT.read_text() != text:
            raise SystemExit("methods.h is not the output of gen_methods.py")
    else:
        OUT.write_text(text)
    for cname, classes, names, rawn, count in summary:
        print(f"{cname}: {count} methods ({names} definitions, {rawn} raw)")
    print(f"{len(STRIPES)} stripe members without __LEN admitted at element 0 only")


if __name__ == "__main__":
    main()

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
    "ddx2d": ROOT / "third_party/xf86-video-nouveau-1.0.1/src/hwdefs/nv01_2d.xml.h",
    "ddxobject": ROOT / "third_party/xf86-video-nouveau-1.0.1/src/hwdefs/nv_object.xml.h",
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

# fx-ddxnouveau round 3: only the vocabulary actually used by the pinned
# pre-NV50 DDX, not the unused GDI text/line/font or colour-pattern engines.
# Values/array lengths are decoded from its pristine class header below.
DDX_GROUPS = (
    ("BETA1", (0x12,), ("NV01_BETA_DMA_NOTIFY", "NV01_BETA_BETA_1D31")),
    ("BETA4", (0x72,), ("NV04_BETA4_DMA_NOTIFY", "NV04_BETA4_BETA_FACTOR")),
    ("ROP", (0x43,), ("NV01_ROP_DMA_NOTIFY", "NV01_ROP_ROP")),
    ("PATTERN", (0x44,), ("NV01_PATTERN_DMA_NOTIFY", "NV01_PATTERN_COLOR_FORMAT",
        "NV01_PATTERN_MONOCHROME_FORMAT", "NV01_PATTERN_MONOCHROME_SHAPE", "NV04_PATTERN_PATTERN_SELECT",
        "NV01_PATTERN_MONOCHROME_COLOR", "NV01_PATTERN_MONOCHROME_PATTERN")),
    ("CLIP", (0x19,), ("NV01_CLIP_DMA_NOTIFY", "NV01_CLIP_POINT", "NV01_CLIP_SIZE")),
    ("RECT", (0x4a,), ("NV04_GDI_DMA_NOTIFY", "NV04_GDI_DMA_FONTS", "NV04_GDI_SURFACE", "NV04_GDI_ROP",
        "NV04_GDI_PATTERN", "NV04_GDI_OPERATION", "NV04_GDI_MONOCHROME_FORMAT", "NV04_GDI_COLOR_FORMAT",
        "NV04_GDI_COLOR1_A", "NV04_GDI_UNCLIPPED_RECTANGLE_POINT", "NV04_GDI_UNCLIPPED_RECTANGLE_SIZE")),
    ("BLIT", (0x5f, 0x9f), ("NV01_BLIT_DMA_NOTIFY", "NV01_BLIT_COLOR_KEY", "NV04_BLIT_SURFACES",
        "NV01_BLIT_CLIP", "NV01_BLIT_PATTERN", "NV01_BLIT_ROP", "NV01_BLIT_OPERATION",
        "NV01_BLIT_POINT_IN", "NV01_BLIT_POINT_OUT", "NV01_BLIT_SIZE", "NV15_BLIT_FLIP_SET_READ",
        "NV15_BLIT_FLIP_SET_WRITE", "NV15_BLIT_FLIP_MAX", "NV15_BLIT_FLIP_INCR_WRITE",
        "NV15_BLIT_FLIP_WAIT", "NV15_BLIT_FLIP_CRTC_INCR_READ")),
    ("IFC", (0x61, 0x8a), ("NV01_IFC_DMA_NOTIFY", "NV01_IFC_CLIP", "NV01_IFC_PATTERN", "NV01_IFC_ROP",
        "NV01_IFC_BETA", "NV04_IFC_BETA4", "NV04_IFC_SURFACE", "NV01_IFC_OPERATION", "NV01_IFC_COLOR_FORMAT",
        "NV01_IFC_POINT", "NV01_IFC_SIZE_OUT", "NV01_IFC_SIZE_IN", "NV04_IFC_COLOR")),
)
DDX_CLASSES = {
    0x12: "NV01_BETA_CLASS", 0x72: "NV04_BETA4_CLASS", 0x43: "NV03_ROP_CLASS",
    0x44: "NV04_PATTERN_CLASS", 0x19: "NV01_CLIP_CLASS", 0x4a: "NV04_GDI_CLASS",
    0x5f: "NV04_BLIT_CLASS", 0x9f: "NV15_BLIT_CLASS", 0x61: "NV04_IFC_CLASS", 0x8a: "NV10_IFC_CLASS",
}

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

def raw_ddx_methods(curie):
    """Pinned DDX raw 3D state bursts, separately for each architecture."""
    path = ROOT / 'third_party/xf86-video-nouveau-1.0.1/src' / ('nv40_exa.c' if curie else 'nv30_exa.c')
    found = set()
    # Ignore commented-out experiments; they are not part of the stream.
    source = re.sub(r'/\*.*?\*/|//[^\n]*', '', path.read_text(), flags=re.S)
    for m in re.finditer(r'BEGIN_NV04\(push, SUBC_3D\(0x([0-9a-fA-F]+)\),\s*(\d+)\)', source):
        for i in range(int(m[2])):
            found.add((int(m[1],16)+4*i,path.name))
    return found


def ddx_texture_matrices():
    """The complete NV30 fixed-function texture matrix stripe.

    The pinned DDX uploads 16 words at TEX_MATRIX(unit, 0) for a Render
    transform. This is a two-dimensional array, unlike parse()'s single
    index arrays. Its eight units follow TEX_MATRIX_ENABLE__LEN; the
    sixteen coefficients follow TEX_MATRIX__LEN. NV40 uses its vertex
    program instead (rnndb's stripe is NV30_3D-NV35_3D only).
    """
    folder = ROOT / 'third_party/xf86-video-nouveau-1.0.1/src'
    header = (folder / 'hwdefs/nv30-40_3d.xml.h').read_text()
    match = re.search(r'#define NV30_3D_TEX_MATRIX\(i0, i1\)\s+'
                      r'\((0x[0-9a-f]+) \+ (0x[0-9a-f]+)\*\(i0\) \+ (0x[0-9a-f]+)\*\(i1\)\)', header)
    if not match:
        raise SystemExit('DDX: missing two-dimensional TEX_MATRIX definition')
    counts = []
    for name in ('NV30_3D_TEX_MATRIX_ENABLE__LEN', 'NV30_3D_TEX_MATRIX__LEN'):
        count = re.search(r'#define ' + name + r'\s+(0x[0-9a-f]+)', header)
        if not count:
            raise SystemExit('DDX: missing ' + name)
        counts.append(int(count[1], 16))
    if 'BEGIN_NV04(push, NV30_3D(TEX_MATRIX(unit, 0)), 16);' not in (folder / 'nv30_exa.c').read_text():
        raise SystemExit('DDX: missing original Render matrix upload')
    base, unit_stride, word_stride = (int(value, 16) for value in match.groups())
    return {(base + unit_stride * unit + word_stride * word, 'nv30_exa.c TEX_MATRIX')
            for unit in range(counts[0]) for word in range(counts[1])}


def fragment_samplers():
    """The fragment sampler count upstream reports for every nv30/nv40 3D
    class (nv30_screen.c:399-401, PIPE_SHADER_CAP_MAX_TEXTURE_SAMPLERS and
    MAX_SAMPLER_VIEWS of PIPE_SHADER_FRAGMENT): the largest of the counts the
    screen returns (the vertex stage returns 0, nv30_screen.c:344-346)."""
    text = (NOUVEAU / "nv30/nv30_screen.c").read_text()
    counts = [int(n) for n in re.findall(
        r"case PIPE_SHADER_CAP_MAX_TEXTURE_SAMPLERS:\s*case PIPE_SHADER_CAP_MAX_SAMPLER_VIEWS:\s*return (\d+);", text)]
    if not counts:
        raise SystemExit("nv30_screen.c: no fragment sampler count")
    return max(counts)


def indexed_driver_methods(methods, values):
    """Texture-unit methods the driver writes beyond the rnndb array
    lengths: ({offsets for both 3D groups}, {CURIE-only offsets}).

    Round 7 (owner correction, directive addendum 2026-11-25 14:31: trust the
    hardware; replaces round-4 lead decision 4): the family reports
    upstream's sampler count, fragment_samplers() = 16 on every nv30/nv40
    class, and nv30_fragtex.c validates each dirty unit with
    NV30_3D(TEX_OFFSET(unit)) and the 7 registers after it (one 8-method
    burst, :126-137), NV30_3D(TEX_FILTER_OPTIMIZATION(unit)) (:139-140),
    NV30_3D(TEX_ENABLE(unit)) for a disabled unit (:142-143) and, on CURIE,
    NV40_3D(TEX_SIZE1(unit)) (:90-91). The rnndb arrays (Mesa's
    nv30-40_3d.xml.h; envytools rnndb/graph/nv30-40_3d.xml at its latest
    revision, 058c4f7092a2 of 2015-06-29) give the per-unit addressing:
    TEX_OFFSET..TEX_BORDER_COLOR at 0x1a00 + 0x20*unit, TEX_SIZE1 at 0x1840 +
    4*unit, TEX_FILTER_OPTIMIZATION at 0xb00 + 4*unit; their lengths stop at
    8, 8 and 4 units, and the address ranges units 8-15 occupy under those
    strides (0x1b00-0x1bff, 0x1860-0x187f, 0xb10-0xb3f) hold no other register
    in either file (the next ones are VTX_ATTR_4F at 0x1c00, VTX_ATTR_2F at
    0x1880 and UNK0B40 at 0xb40, exactly where a 16th unit ends). Units up to
    the reported count are admitted at those offsets; what the GPU then
    reads is bounded per enabled unit by verify.c textures()."""
    text = (NOUVEAU / "nv30/nv30_fragtex.c").read_text()
    needed = ("BEGIN_NV04(push, NV30_3D(TEX_OFFSET(unit)), 8);", "NV30_3D(TEX_FILTER_OPTIMIZATION(unit))",
              "NV30_3D(TEX_ENABLE(unit))", "NV40_3D(TEX_SIZE1(unit))")
    missing = [n for n in needed if n not in text]
    if missing:
        raise SystemExit(f"nv30_fragtex.c: no {missing}")
    units = fragment_samplers()

    def unit_offsets(name, count):
        offs = methods[name]                         # the header's array, expanded to __LEN
        base, stride = offs[0], offs[1] - offs[0]
        return {(base + stride * u, "nv30_fragtex.c") for u in range(count)}

    both = set()
    for name in ("NV30_3D_TEX_OFFSET", "NV30_3D_TEX_FORMAT", "NV30_3D_TEX_WRAP", "NV30_3D_TEX_ENABLE",
                 "NV30_3D_TEX_SWIZZLE", "NV30_3D_TEX_FILTER", "NV30_3D_TEX_NPOT_SIZE", "NV30_3D_TEX_BORDER_COLOR",
                 "NV30_3D_TEX_FILTER_OPTIMIZATION"):
        both |= unit_offsets(name, units)
    return both, unit_offsets("NV40_3D_TEX_SIZE1", units)


def build():
    parsed = {k: parse(p) for k, p in HEADERS.items()}
    every = {}
    for methods, _ in parsed.values():
        every.update(methods)
    objvalues = parsed["object"][1]
    units_both, units_curie = indexed_driver_methods(parsed["3d"][0], parsed["3d"][1])
    raw = raw_driver_methods() | units_both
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
            for off, _ in sorted(raw | raw_ddx_methods(cname == "NV61_VFY_CURIE") |
                                 (units_curie if cname == "NV61_VFY_CURIE" else ddx_texture_matrices())):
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
    for group, classes, names in DDX_GROUPS:
        for cls in classes:
            if parsed["ddxobject"][1].get(DDX_CLASSES[cls]) != cls:
                raise SystemExit(f"DDX nv_object.xml.h: {DDX_CLASSES[cls]} is not {cls:#06x}")
        bits = [0] * (LIMIT // 128)
        for name in (*GENERIC, *names):
            offsets = every.get(name)
            if offsets is None:
                raise SystemExit(f"missing DDX method {name}")
            for off in offsets:
                if off % 4 or not 0x100 <= off < LIMIT:
                    raise SystemExit(f"invalid DDX method {name}: {off:#x}")
                bits[off // 128] |= 1 << ((off // 4) % 32)
        count = sum(w.bit_count() for w in bits)
        summary.append((group, classes, len(names), 0, count))
        out.append(f"/* DDX {group}: classes {', '.join(f'0x{c:04x}' for c in classes)}; pinned named inventory, {count} methods */")
        out.append(f"static const uint32_t nv61_vfy_{group.lower()}_methods[64] = {{")
        for i in range(0, len(bits), 8):
            out.append("    " + ", ".join(f"0x{w:08x}u" for w in bits[i:i+8]) + ",")
        out.append("};")
    text = ["/* SPDX-License-Identifier: MIT", " * Generated by gen_methods.py from the upstream Mesa 21.3.9 files below;",
            " * do not edit. Bit n of a table admits method 4n of the class group.",
            *(f" *   {p.relative_to(ROOT)}" for p in HEADERS.values()),
            " *   raw SUBC_3D(0x....) methods of src/gallium/drivers/nouveau/nv30/nv30_*.c and",
            f" *   {WINSYS.relative_to(ROOT)} (scalar defines)",
            " *   raw SUBC_3D bursts of xf86-video-nouveau-1.0.1/src/nv30_exa.c and nv40_exa.c",
            " *   TEX_MATRIX 8x16 stripe of xf86-video-nouveau-1.0.1/src/hwdefs/nv30-40_3d.xml.h",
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

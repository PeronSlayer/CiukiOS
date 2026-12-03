#!/usr/bin/env python3
"""fx-kmod KM14-KM16: the module link and checks, the manifest generator and
its `.kmod_manifest` section, shared by the kernel build, the image build and
the update builder.

Sources (docs/design/kernel-modules.md KM2, KM5-KM7, KM14, KM16):
  * llvm-objcopy options `--dump-section`, `--add-section`, `--remove-section`,
    `--keep-global-symbol`, `--strip-unneeded`:
    https://llvm.org/docs/CommandGuide/llvm-objcopy.html
  * ELF32 and i386 relocation types (R_386_NONE/32/PC32/PLT32 = 0/1/2/4):
    System V i386 psABI, https://refspecs.linuxbase.org/elf/abi386-4.pdf
  * Linux `__versions` / Module.symvers: https://docs.kernel.org/kbuild/modules.html

The section rules, the placement of sections in the two runs and the
descriptor checks mirror src/kernel/core/kmod_elf.c on purpose: the build
refuses what the loader would refuse, and computes the page counts the
loader recomputes.

SPDX-License-Identifier: GPL-2.0-only
"""
from __future__ import annotations

import hashlib
import re
import shutil
import struct
import subprocess
import sys
from typing import NamedTuple
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# ---- constants shared with kmod.h -----------------------------------------
CKM_MAGIC = 0x314D4B43
CKM_CONTRACT = 1
CKM_INFO_BYTES = 52
CKM_PROVIDERS_MAX = 8
CKM_META_BYTES = 192
CKM_META_PROVIDER, CKM_META_PCI, CKM_META_ISAPNP, CKM_META_COMPANION = 1, 2, 3, 4
CKM_ANY16 = 0xFFFF
CKM_FB_BAR_MAX = 6                   # CKM_FB_BAR(5): a display PCI record's own BAR + 1 (0 = the provider's)
CKM_CLASS = {"display": 1, "audio": 2, "net": 3, "addin": 4}
CKM_VERSION_NAME_BYTES = 60
MANIFEST_MAGIC = 0x314D4D4B
MANIFEST_VERSION = 1
# fx-kmod K2: CKM_ATTEMPT_FILE_BYTES 36 (kmod.h); the manifest provider record is 192 bytes.
ATTEMPT_FILE_BYTES = 36
PROVIDER_FMT = f"<16s48s{3 * ATTEMPT_FILE_BYTES}sIIIII"
MANIFEST_HEADER, MANIFEST_MODULE, MANIFEST_PROVIDER, MANIFEST_DEVICE, MANIFEST_COMPANION = 64, 88, 192, 24, 16
PAGE = 4096
BAND_PAGES = 2048                    # [16 MiB, 24 MiB)
BAND_GUARD_PAGES = BAND_PAGES // 2   # KM6: at most half of the band
KMOD_MODULES_MAX = 24
NAME_RE = re.compile(r"^[A-Z0-9_]{1,8}\.CKM$")
ID_RE = re.compile(r"^[a-z0-9_-]{1,15}$")      # the DM8 key grammar (attempt.c key_path)
LEAF_RE = re.compile(r"^[A-Za-z0-9_.%-]{0,35}$")   # CKM_ATTEMPT_FILE_BYTES - 1 (fx-kmod K2)

SHT_NULL, SHT_PROGBITS, SHT_SYMTAB, SHT_STRTAB, SHT_RELA, SHT_NOBITS, SHT_REL, SHT_GROUP = 0, 1, 2, 3, 4, 8, 9, 17
SHF_WRITE, SHF_ALLOC, SHF_EXEC, SHF_MERGE, SHF_STRINGS, SHF_INFO_LINK, SHF_TLS = 1, 2, 4, 0x10, 0x20, 0x40, 0x400
SHN_UNDEF, SHN_ABS, SHN_COMMON, SHN_LORESERVE = 0, 0xFFF1, 0xFFF2, 0xFF00
STB_LOCAL, STB_GLOBAL, STB_WEAK = 0, 1, 2
R_386 = {0: "R_386_NONE", 1: "R_386_32", 2: "R_386_PC32", 4: "R_386_PLT32"}
PROBE_SECTIONS = {f".f{i}probes" for i in range(1, 7)}


class ModuleError(Exception):
    pass


def run(cmd, **kw):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if r.returncode:
        raise ModuleError(f"{' '.join(str(c) for c in cmd[:3])}...: exit {r.returncode}\n{r.stderr[-3000:]}")
    return r


# ---------------------------------------------------------------- ELF32 reader

class Section(NamedTuple):
    idx: int
    name: str
    type: int
    flags: int
    addr: int
    offset: int
    size: int
    link: int
    info: int
    align: int
    entsize: int


class Symbol(NamedTuple):
    idx: int
    name: str
    value: int
    size: int
    info: int
    other: int
    shndx: int

    @property
    def bind(self) -> int:
        return self.info >> 4

    @property
    def type(self) -> int:
        return self.info & 15


class Elf:
    """A little-endian ELF32 reader, enough for ET_REL modules and the kernel."""

    def __init__(self, data: bytes):
        self.data = data
        if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
            raise ModuleError("not an ELF32 little-endian file")
        (self.type, self.machine, _v, self.entry, self.phoff, self.shoff, _fl, _eh, self.phentsize, self.phnum,
         self.shentsize, self.shnum, self.shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
        if self.shentsize != 40 and self.shnum:
            raise ModuleError("bad section header size")
        if self.shoff + self.shnum * 40 > len(data):
            raise ModuleError("section table outside the file")
        raw = [struct.unpack_from("<IIIIIIIIII", data, self.shoff + i * 40) for i in range(self.shnum)]
        names_at = raw[self.shstrndx][4] if self.shnum else 0
        self.sections: list[Section] = []
        for i, r in enumerate(raw):
            self.sections.append(Section(i, self._cstr(names_at + r[0]), r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9]))
        self.symbols: list[Symbol] = []
        sym = next((s for s in self.sections if s.type == SHT_SYMTAB), None)
        self.symtab = sym
        if sym is not None:
            strs = self.sections[sym.link]
            for i in range(sym.size // 16):
                n, v, sz, info, other, shndx = struct.unpack_from("<IIIBBH", data, sym.offset + i * 16)
                self.symbols.append(Symbol(i, self._cstr(strs.offset + n), v, sz, info, other, shndx))
        self.phdrs = []
        for i in range(self.phnum):
            self.phdrs.append(struct.unpack_from("<IIIIIIII", data, self.phoff + i * self.phentsize))

    def _cstr(self, at: int) -> str:
        end = self.data.index(b"\0", at)
        return self.data[at:end].decode("latin-1")

    def find(self, name: str) -> list[Section]:
        return [s for s in self.sections if s.name == name]

    def content(self, s: Section) -> bytes:
        return b"" if s.type == SHT_NOBITS else self.data[s.offset:s.offset + s.size]

    def relocs(self, s: Section):
        for i in range(s.size // 8):
            off, info = struct.unpack_from("<II", self.data, s.offset + i * 8)
            yield off, info & 0xFF, info >> 8

    def symbol(self, name: str) -> Symbol | None:
        return next((y for y in self.symbols if y.name == name and y.idx), None)


# ------------------------------------------------------------ KM2 module checks

def classify(elf: Elf, s: Section) -> str:
    """The KM2 whitelist, as core/kmod_elf.c `classify` applies it."""
    n = s.name
    if s.idx == 0:
        if s.type != SHT_NULL:
            raise ModuleError("section 0 is not NULL")
        return "null"
    if s.flags & SHF_WRITE and s.flags & SHF_EXEC:
        raise ModuleError(f"section {n}: write+execute")
    if s.type == SHT_RELA:
        raise ModuleError(f"section {n}: SHT_RELA is refused")
    if s.type == SHT_GROUP:
        raise ModuleError(f"section {n}: SHT_GROUP is refused")
    if s.flags & SHF_TLS:
        raise ModuleError(f"section {n}: TLS")
    if s.align > PAGE or (s.align & (s.align - 1)):
        raise ModuleError(f"section {n}: alignment {s.align}")
    if n in PROBE_SECTIONS:
        raise ModuleError(f"section {n}: probe tables stay built in (KM2)")

    def pre(p: str) -> bool:
        return n == p or n.startswith(p + ".")

    extra = SHF_MERGE | SHF_STRINGS
    if s.flags & SHF_ALLOC:
        if pre(".text") and s.type == SHT_PROGBITS and (s.flags & ~extra) == (SHF_ALLOC | SHF_EXEC):
            return "text"
        if pre(".rodata") and s.type == SHT_PROGBITS and (s.flags & ~extra) == SHF_ALLOC:
            return "rodata"
        if n == ".ckm.info" and s.type == SHT_PROGBITS and s.flags == SHF_ALLOC:
            return "info"
        if pre(".data") and s.type == SHT_PROGBITS and s.flags == (SHF_ALLOC | SHF_WRITE):
            return "data"
        if pre(".bss") and s.type == SHT_NOBITS and s.flags == (SHF_ALLOC | SHF_WRITE):
            return "bss"
        raise ModuleError(f"section {n}: not allowed in a module (type {s.type} flags {s.flags:#x})")
    if s.type == SHT_SYMTAB and n == ".symtab":
        return "symtab"
    if s.type == SHT_STRTAB and n in (".strtab", ".shstrtab"):
        return "strtab"
    if s.type == SHT_REL and n.startswith(".rel") and not (s.flags & ~SHF_INFO_LINK):
        return "rel"
    if s.type == SHT_PROGBITS and not s.flags and n == ".ckm.meta":
        return "meta"
    if s.type == SHT_PROGBITS and not s.flags and n == ".ckm.versions":
        return "versions"
    if s.type == SHT_PROGBITS and not s.flags and n == ".ckm.versions_ext":
        return "versions_ext"
    raise ModuleError(f"section {n}: not allowed in a module (type {s.type} flags {s.flags:#x})")


def module_layout(elf: Elf) -> dict:
    """Sections -> the two runs (KM6), exactly as kmod_elf_check places them:
    text, rodata, .ckm.info in the RO run; data, bss in the RW run, each in
    section-index order, each section aligned."""
    if elf.type != 1 or elf.machine != 3 or elf.phnum:
        raise ModuleError("not an ELF32 i386 relocatable without program headers")
    kinds = {s.idx: classify(elf, s) for s in elf.sections}
    if sum(1 for k in kinds.values() if k == "symtab") != 1:
        raise ModuleError("exactly one .symtab expected")
    if sum(1 for k in kinds.values() if k == "info") != 1:
        raise ModuleError("exactly one .ckm.info expected")
    for name in (".ckm.versions", ".ckm.versions_ext"):
        sections = elf.find(name)
        if len(sections) > 1:
            raise ModuleError(f"duplicate {name} section")
        if sections:
            blob = elf.content(sections[0])
            if name == ".ckm.versions_ext":
                extended_versions(blob)
            elif len(blob) % 64:
                raise ModuleError("incomplete .ckm.versions record")
    lay = assign_runs(elf, kinds)
    if not lay["text_bytes"]:
        raise ModuleError("no .text")
    return lay


def assign_runs(elf: Elf, kinds: dict) -> dict:
    """The two runs (KM6) from a section classification: text, rodata, .ckm.info in
    the RO run; data, bss in the RW run; section-index order inside each kind; each
    section aligned (core/kmod_elf.c kmod_elf_check does the same)."""
    place: dict[int, tuple[str, int]] = {}
    ro = rw = text = 0

    def put(cursor: int, s: Section) -> tuple[int, int]:
        a = s.align or 1
        at = (cursor + a - 1) & ~(a - 1)
        return at, at + s.size

    for k in ("text", "rodata", "info"):
        for s in elf.sections:
            if kinds[s.idx] == k:
                at, ro = put(ro, s)
                place[s.idx] = ("ro", at)
        if k == "text":
            text = ro
    for k in ("data", "bss"):
        for s in elf.sections:
            if kinds[s.idx] == k:
                at, rw = put(rw, s)
                place[s.idx] = ("rw", at)
    return {"kinds": kinds, "place": place, "ro_bytes": ro, "text_bytes": text, "rw_bytes": rw,
            "ro_pages": (ro + PAGE - 1) // PAGE, "rw_pages": (rw + PAGE - 1) // PAGE}


def module_symbols(dbg: Path) -> dict:
    """KM12 host symbolization: the symbols of `<NAME>.dbg` (the unstripped ld -r
    output) by offset inside the RO run, the offset the kernel prints as
    `<NAME>+0x<off>`. Sections are classified by name (the dbg still holds
    debug sections and .ckm.meta as allocated data, which do not take part)."""
    elf = Elf(Path(dbg).read_bytes())
    kinds = {}
    for s in elf.sections:
        n, k = s.name, "none"
        if s.flags & SHF_ALLOC:
            if n == ".text" or n.startswith(".text."):
                k = "text"
            elif n == ".rodata" or n.startswith(".rodata."):
                k = "rodata"
            elif n == ".ckm.info":
                k = "info"
            elif n == ".data" or n.startswith(".data."):
                k = "data"
            elif n == ".bss" or n.startswith(".bss."):
                k = "bss"
        kinds[s.idx] = k
    lay = assign_runs(elf, kinds)
    rows = []
    for y in elf.symbols[1:]:
        where = lay["place"].get(y.shndx)
        if y.type not in (0, 1, 2) or not y.name or y.name.startswith((".L", "$")) or where is None or where[0] != "ro":
            continue
        rows.append((where[1] + y.value, y.name, y.size))
    return {"ro_bytes": lay["ro_bytes"], "text_bytes": lay["text_bytes"], "symbols": rows}


def check_relocations(elf: Elf, layout: dict) -> int:
    count = 0
    for s in elf.sections:
        if layout["kinds"][s.idx] != "rel":
            continue
        t = elf.sections[s.info]
        if elf.sections[s.link] is not elf.symtab or s.info not in layout["place"] or t.type == SHT_NOBITS:
            raise ModuleError(f"{s.name}: relocations must target an allocated, non-NOBITS section")
        for off, typ, sym in elf.relocs(s):
            if typ == 0:
                continue
            if typ not in R_386:
                raise ModuleError(f"{s.name}: relocation type {typ} (only R_386_NONE/32/PC32/PLT32 are accepted)")
            if t.size < 4 or off > t.size - 4:
                raise ModuleError(f"{s.name}: relocation offset {off:#x} outside {t.name}")
            if not sym or sym >= len(elf.symbols):
                raise ModuleError(f"{s.name}: relocation symbol {sym}")
            count += 1
    return count


def check_symbols(elf: Elf, layout: dict) -> tuple[list[Symbol], Symbol]:
    """-> (imports, descriptor). Exactly one defined global, `ckm_module`."""
    imports, descriptor = [], None
    info_idx = next(i for i, k in layout["kinds"].items() if k == "info")
    for y in elf.symbols[1:]:
        if y.shndx == SHN_COMMON:
            raise ModuleError(f"symbol {y.name}: SHN_COMMON is refused")
        if y.shndx >= SHN_LORESERVE and y.shndx != SHN_ABS:
            raise ModuleError(f"symbol {y.name}: reserved section index {y.shndx:#x}")
        if y.type == 6:
            raise ModuleError(f"symbol {y.name}: TLS")
        if y.bind == STB_LOCAL:
            continue
        if y.shndx == SHN_UNDEF:
            imports.append(y)
            continue
        if y.name != "ckm_module" or descriptor is not None:
            raise ModuleError(f"defined global symbol {y.name!r}: only ckm_module may stay global (KM2)")
        if y.shndx != info_idx or y.size != CKM_INFO_BYTES or y.bind != STB_GLOBAL:
            raise ModuleError("ckm_module must be a global of .ckm.info of 52 bytes")
        descriptor = y
    if descriptor is None:
        raise ModuleError("no ckm_module descriptor")
    return imports, descriptor


# ------------------------------------------------------------ .ckm.meta records

class Meta:
    def __init__(self):
        self.providers: list = []
        self.devices: list = []
        self.companions: list = []


def _cstring(raw: bytes, what: str, maxlen: int) -> str:
    if b"\0" not in raw:
        raise ModuleError(f".ckm.meta {what}: not NUL terminated")
    s = raw.split(b"\0", 1)[0]
    if len(s) > maxlen:
        raise ModuleError(f".ckm.meta {what}: longer than {maxlen}")
    if any(b != 0 for b in raw[len(s):]):
        raise ModuleError(f".ckm.meta {what}: bytes after the terminator")
    try:
        return s.decode("ascii")
    except UnicodeDecodeError:
        raise ModuleError(f".ckm.meta {what}: not ASCII") from None


def parse_meta(blob: bytes, class_id: int) -> Meta:
    """Well-formedness of the declarative records (KM2 `.ckm.meta`, KM14 step 4)."""
    if len(blob) % CKM_META_BYTES:
        raise ModuleError(f".ckm.meta size {len(blob)} is not a multiple of {CKM_META_BYTES}")
    m = Meta()
    for off in range(0, len(blob), CKM_META_BYTES):
        rec = blob[off:off + CKM_META_BYTES]
        kind = struct.unpack_from("<I", rec, 0)[0]
        if kind == CKM_META_PROVIDER:
            _, index, cls, bar = struct.unpack_from("<IIII", rec, 0)
            ident = _cstring(rec[16:32], "provider id", 15)
            name = _cstring(rec[32:80], "provider name", 47)
            # fx-kmod K2: CKM_ATTEMPT_FILE_BYTES 36 (35 chars, the DM8 keyed-leaf grammar); the mask
            # is the record's last word (kmod.h struct ckm_meta_provider).
            files = [_cstring(rec[80 + ATTEMPT_FILE_BYTES * i:80 + ATTEMPT_FILE_BYTES * (i + 1)], f"attempt file {i}",
                              ATTEMPT_FILE_BYTES - 1) for i in range(3)]
            mask = struct.unpack_from("<I", rec, 80 + 3 * ATTEMPT_FILE_BYTES)[0]
            if not ID_RE.match(ident):
                raise ModuleError(f".ckm.meta provider id {ident!r}: not 1-15 chars of [a-z0-9_-]")
            if not name:
                raise ModuleError(f".ckm.meta provider {ident}: empty name")
            if cls != class_id:
                raise ModuleError(f".ckm.meta provider {ident}: class {cls} differs from the module's {class_id}")
            if bar > 5:
                raise ModuleError(f".ckm.meta provider {ident}: framebuffer_bar {bar}")
            if mask >> 3:
                raise ModuleError(f".ckm.meta provider {ident}: attempt_3d_mask {mask:#x} beyond 3 files")
            for f in files:
                if not LEAF_RE.match(f) or "/" in f or "\\" in f or ":" in f:
                    raise ModuleError(f".ckm.meta provider {ident}: attempt file {f!r} is not a leaf")
            if cls != CKM_CLASS["display"] and (any(files) or mask or bar):
                raise ModuleError(f".ckm.meta provider {ident}: attempt files, mask and bar are display fields")
            m.providers.append({"index": index, "class_id": cls, "framebuffer_bar": bar, "id": ident, "name": name,
                                "attempt_files": files, "attempt_3d_mask": mask})
        elif kind in (CKM_META_PCI, CKM_META_ISAPNP):
            _, prov, vendor, device, sv, sd, cc, cm, sc, sm, pi, pm, fb = struct.unpack_from("<IIHHHH7B", rec, 0)
            if any(rec[24:]) or rec[23]:
                raise ModuleError(".ckm.meta device: reserved fields must be zero")
            if kind == CKM_META_PCI and not vendor:
                raise ModuleError(".ckm.meta PCI id with vendor 0")
            # fx-xddxinteg round 4: a display PCI record's own framebuffer BAR
            # (CKM_FB_BAR(n) = n + 1; 0 = the provider's), kmod.h.
            if fb and (kind != CKM_META_PCI or class_id != CKM_CLASS["display"]):
                raise ModuleError(".ckm.meta device: framebuffer_bar is a display PCI field")
            if fb > CKM_FB_BAR_MAX:
                raise ModuleError(f".ckm.meta device {vendor:04x}:{device:04x}: framebuffer_bar {fb - 1}")
            m.devices.append({"kind": kind, "provider": prov, "vendor": vendor, "device": device, "subvendor": sv,
                              "subdevice": sd, "class_code": cc, "class_mask": cm, "subclass": sc,
                              "subclass_mask": sm, "prog_if": pi, "prog_if_mask": pm, "framebuffer_bar": fb})
        elif kind == CKM_META_COMPANION:
            _, prov, mv, md, sv, sd, f0, f1 = struct.unpack_from("<IIHHHHBB", rec, 0)
            if any(rec[18:]):
                raise ModuleError(".ckm.meta companion: reserved fields must be zero")
            if f0 > f1 or f1 > 7:
                raise ModuleError(f".ckm.meta companion: function range {f0}..{f1}")
            m.companions.append({"provider": prov, "master_vendor": mv, "master_device": md, "sub_vendor": sv,
                                 "sub_device": sd, "fn_first": f0, "fn_last": f1})
        else:
            raise ModuleError(f".ckm.meta record kind {kind}")
    n = len(m.providers)
    if not 1 <= n <= CKM_PROVIDERS_MAX:
        raise ModuleError(f".ckm.meta: {n} providers (1..{CKM_PROVIDERS_MAX})")
    if [p["index"] for p in m.providers] != list(range(n)):
        raise ModuleError(".ckm.meta: provider indexes must be 0..n-1 in record order")
    # fx-kmod K2: one family may keep one driver ID for several providers of
    # one module (INTEL.CKM: the intel2d gen2 and gen3 providers, "intel2d"
    # before K2 too, so logs, attempt keys and driver= overrides keep their
    # meaning). Bindings and catalogue rows are per provider index, so the
    # loader never looks a provider up by ID. Two such providers must not
    # claim one device ID; across modules an ID stays unique (check_cross_module).
    ids = [p["id"] for p in m.providers]
    for pid in {i for i in ids if ids.count(i) > 1}:
        if class_id != CKM_CLASS["display"]:
            raise ModuleError(".ckm.meta: two providers with the same id")
        same = {i for i, x in enumerate(ids) if x == pid}
        seen: dict = {}
        for d in m.devices:
            if d["provider"] in same:
                key = (d["kind"], d["vendor"], d["device"], d["subvendor"], d["subdevice"])
                if seen.setdefault(key, d["provider"]) != d["provider"]:
                    raise ModuleError(f".ckm.meta: providers {pid!r} share device {d['vendor']:04x}:{d['device']:04x}")
    for kind_name, rows in (("device", m.devices), ("companion", m.companions)):
        for r in rows:
            if r["provider"] >= n:
                raise ModuleError(f".ckm.meta {kind_name}: provider {r['provider']} does not exist")
    for i in range(n):
        if not any(d["provider"] == i for d in m.devices):
            raise ModuleError(f".ckm.meta provider {m.providers[i]['id']}: no device ID")
    if m.companions and class_id != CKM_CLASS["display"]:
        raise ModuleError(".ckm.meta: companions are display records")
    return m


# ---------------------------------------------------------------- exports table

def read_exports_tsv(path: Path) -> dict:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import kmod_exports  # noqa: PLC0415
    return kmod_exports.parse_tsv(Path(path).read_text())


def stamp_versions(imports: list[Symbol], exports: dict) -> tuple[bytes, bytes]:
    """Fixed records for short names; CRC + full NUL name in the extended
    section for names >= 60 bytes (KM2, Linux extended modversions)."""
    missing, fixed, extended = [], bytearray(), bytearray()
    for name in sorted({y.name for y in imports}):
        e = exports.get(name)
        if e is None or name == "":
            missing.append(name)
            continue
        raw = name.encode("latin-1")  # Elf decodes symbol-table bytes with latin-1
        crc = struct.pack("<I", e["version"])
        if len(raw) < CKM_VERSION_NAME_BYTES:
            fixed += crc + raw.ljust(CKM_VERSION_NAME_BYTES, b"\0")
        else:
            extended += crc + raw + b"\0"
    if missing:
        raise ModuleError(f"undefined symbols that the kernel does not export ({len(missing)}): {', '.join(missing[:20])}")
    return bytes(fixed), bytes(extended)


def extended_versions(blob: bytes) -> dict[str, int]:
    """Validate the entire extended section, as kmod_elf_check does.
    Records have no padding; later CRCs need not be aligned."""
    out, off, previous = {}, 0, b""
    while off < len(blob):
        if len(blob) - off < 4:
            raise ModuleError(".ckm.versions_ext: incomplete CRC")
        version = struct.unpack_from("<I", blob, off)[0]
        start = off + 4
        end = blob.find(b"\0", start)
        if end < 0 or end - start < CKM_VERSION_NAME_BYTES:
            raise ModuleError(".ckm.versions_ext: incomplete or short name")
        name = blob[start:end]
        if name <= previous:
            raise ModuleError(".ckm.versions_ext: names must be strictly sorted and unique")
        out[name.decode("latin-1")] = version
        previous, off = name, end + 1
    return out


def module_versions(elf: Elf) -> dict[str, int]:
    """Read both version formats; module_layout has checked their sections."""
    out = {}
    for s in elf.find(".ckm.versions"):
        blob = elf.content(s)
        for off in range(0, len(blob), 64):
            name = blob[off + 4:off + 64].split(b"\0", 1)[0].decode("latin-1")
            out[name] = struct.unpack_from("<I", blob, off)[0]
    for s in elf.find(".ckm.versions_ext"):
        out.update(extended_versions(elf.content(s)))
    return out


def check_retains_pairs(imports: list[Symbol], exports: dict) -> None:
    """KM10.7: a module that imports a RETAINS registration imports its release."""
    names = {y.name for y in imports}
    for name in sorted(names):
        e = exports.get(name)
        if not e or not e["retains"]:
            continue
        table, release = e["retains"]
        if release != "none" and release not in names:
            raise ModuleError(f"imports {name} (retains {table}) without its release {release}")


def check_descriptor(elf: Elf, layout: dict, descriptor: Symbol, spec_name: str, class_id: int, meta: Meta,
                     exports_version: int, layout_version: int) -> None:
    """The scalar fields of the descriptor need no relocation, so the build can
    compare them with the manifest it is about to write (loader step 11)."""
    sec = elf.sections[descriptor.shndx]
    raw = elf.content(sec)[descriptor.value:descriptor.value + CKM_INFO_BYTES]
    magic, size, contract, ev, lv = struct.unpack_from("<5I", raw, 0)
    name = raw[20:33].split(b"\0", 1)[0].decode("latin-1")
    count = struct.unpack_from("<I", raw, 44)[0]
    if magic != CKM_MAGIC or size != CKM_INFO_BYTES or contract != 1:
        raise ModuleError("descriptor: bad magic, size or contract")
    if name != spec_name:
        raise ModuleError(f"descriptor name {name!r} differs from {spec_name!r}")
    if ev != exports_version or lv != layout_version:
        raise ModuleError(f"descriptor was built against exports {ev:08x}/layout {lv:08x}, the kernel has "
                          f"{exports_version:08x}/{layout_version:08x} (stale kmod_versions.h?)")
    if count != len(meta.providers):
        raise ModuleError(f"descriptor provider_count {count} differs from .ckm.meta ({len(meta.providers)})")
    # fx-kmod K2: the provider array's scalar fields too (loader step 11,
    # kmod_elf_validate: class equals the module's class, meta equals the
    # record's index). The array is reached through the relocation of the
    # descriptor's providers field (offset 48: symbol + implicit addend).
    rel = next((r for r in elf.sections if r.type == SHT_REL and r.info == descriptor.shndx), None)
    target = None
    for off, rtype, symidx in (elf.relocs(rel) if rel is not None else ()):
        if off == descriptor.value + 48 and rtype == 1 and symidx < len(elf.symbols):   # R_386_32
            y = elf.symbols[symidx]
            if 0 < y.shndx < len(elf.sections):
                target = (elf.sections[y.shndx], y.value + struct.unpack_from("<I", raw, 48)[0])
    if target is None:
        raise ModuleError("descriptor: the providers field has no R_386_32 relocation into the module")
    sec, at = target
    data = elf.content(sec)
    if at % 4 or at + 12 * count > len(data):
        raise ModuleError(f"descriptor: the provider array at {sec.name}+{at:#x} is outside its section")
    for i in range(count):
        cls, idx = struct.unpack_from("<II", data, at + 12 * i)
        if cls != class_id or idx != i:
            raise ModuleError(f"provider {i}: class {cls} meta {idx}, the loader needs class {class_id} meta {i} "
                              "(ckm_provider .meta is the record's index)")


# ----------------------------------------------------------------- module link

class ModuleBuild(NamedTuple):
    name: str
    class_name: str
    path: Path
    dbg: Path
    size: int
    sha256: bytes
    ro_bytes: int
    rw_bytes: int
    ro_pages: int
    rw_pages: int
    imports: list
    relocations: int
    meta: Meta
    globals_before: set
    text_bytes: int = 0


OBJCOPY_REMOVE = ["--remove-section=.modinfo", "--remove-section=.comment", "--remove-section=.llvm_addrsig",
                  "--remove-section=.note*", "--remove-section=.debug*", "--remove-section=.rel.debug*",
                  "--remove-section=.eh_frame", "--remove-section=.rel.eh_frame"]


def default_audit():
    import runpy  # noqa: PLC0415
    return runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["audit_disassembly"]


def link_module(name: str, class_name: str, objects: list[Path], outdir: Path, exports: dict,
                exports_version: int, layout_version: int, audit=None) -> ModuleBuild:
    """KM14 steps 3 and 4 for one module."""
    if not NAME_RE.match(name):
        raise ModuleError(f"module name {name!r}: not an upper-case 8.3 .CKM name")
    if class_name not in CKM_CLASS:
        raise ModuleError(f"module {name}: class {class_name!r}")
    outdir.mkdir(parents=True, exist_ok=True)
    work = outdir / "work"
    work.mkdir(exist_ok=True)
    stem = name.split(".")[0]
    rel = work / f"{stem}.rel.o"
    run(["ld.lld", "-m", "elf_i386", "-r", "-o", rel, *objects])
    pre = Elf(rel.read_bytes())
    globals_before = {y.name for y in pre.symbols[1:] if y.bind != STB_LOCAL and y.shndx != SHN_UNDEF}
    metas = pre.find(".ckm.meta")
    if len(metas) != 1:
        raise ModuleError(f"{name}: expected exactly one .ckm.meta section, found {len(metas)}")
    meta_bin = work / f"{stem}.meta.bin"
    meta_bin.write_bytes(pre.content(metas[0]))
    meta = parse_meta(pre.content(metas[0]), CKM_CLASS[class_name])
    imports = [y for y in pre.symbols[1:] if y.shndx == SHN_UNDEF and y.bind != STB_LOCAL]
    versions, extended = stamp_versions(imports, exports)
    ver_bin = work / f"{stem}.versions.bin"
    ver_bin.write_bytes(versions)
    ext_args = []
    if extended:
        ext_bin = work / f"{stem}.versions_ext.bin"
        ext_bin.write_bytes(extended)
        ext_args = [f"--add-section=.ckm.versions_ext={ext_bin}"]
    final = outdir / name
    run(["llvm-objcopy", "--keep-global-symbol=ckm_module", "--strip-unneeded", *OBJCOPY_REMOVE,
         "--remove-section=.ckm.meta", f"--add-section=.ckm.meta={meta_bin}",
         f"--add-section=.ckm.versions={ver_bin}", *ext_args, rel, final])
    dbg = outdir / f"{stem}.dbg"
    shutil.copyfile(rel, dbg)
    elf = Elf(final.read_bytes())
    lay = module_layout(elf)
    relocs = check_relocations(elf, lay)
    final_imports, descriptor = check_symbols(elf, lay)
    if {y.name for y in final_imports} != {y.name for y in imports}:
        raise ModuleError(f"{name}: the import set changed while stripping")
    check_retains_pairs(final_imports, exports)
    # Both version tables together equal the exports for exactly the imports.
    rows = module_versions(elf)
    for nm, ver in rows.items():
        if exports[nm]["version"] != ver:
            raise ModuleError(f"{name}: version of {nm} differs from exports.tsv")
    if set(rows) != {y.name for y in final_imports}:
        raise ModuleError(f"{name}: version sections do not cover exactly the imports")
    check_descriptor(elf, lay, descriptor, name, CKM_CLASS[class_name], meta, exports_version, layout_version)
    # fx-kmod K2: disassemble the unstripped link (the .dbg copy): the final
    # file's --strip-unneeded drops local function symbols, so its listing
    # would charge a static helper's instructions to the preceding global and
    # the kernel's per-function allowance (build_kernel.py
    # FPU_ALLOWED_PER_FUNCTION, e.g. intel2d_clflush_range) could not apply.
    dis = run(["llvm-objdump", "-d", "--no-show-raw-insn", dbg]).stdout
    bad = (audit or default_audit())(dis, {})
    if bad:
        raise ModuleError(f"{name}: FPU/SIMD instructions:\n" + "\n".join(bad[:20]))
    data = final.read_bytes()
    shutil.rmtree(work, ignore_errors=True)
    return ModuleBuild(name, class_name, final, dbg, len(data), hashlib.sha256(data).digest(), lay["ro_bytes"],
                       lay["rw_bytes"], lay["ro_pages"], lay["rw_pages"], sorted(y.name for y in final_imports),
                       relocs, meta, globals_before, lay["text_bytes"])


def check_weak_references(weak_undefined: set[str], modules: list[ModuleBuild]) -> None:
    """KM14 step 4: no built-in code may name (even weakly) a module symbol."""
    for m in modules:
        hit = sorted(weak_undefined & m.globals_before)
        if hit:
            raise ModuleError(f"built-in code has weak references to symbols that {m.name} defines: {hit[:8]}")


def check_scanners_defined(exports: dict, defined: set[str]) -> None:
    """KM10.7 build check against the real kernel objects: every RETAINS table that an
    export names has its `<table>_references` scanner DEFINED (kmod_exports.py already
    proved it is declared)."""
    tables = sorted({e["retains"][0] for n, e in exports.items() if n and e["retains"]})
    missing = [f"{t}_references" for t in tables if f"{t}_references" not in defined]
    if missing:
        raise ModuleError(f"RETAINS tables without a defined scanner in the kernel: {', '.join(missing)}")


def check_cross_module(modules: list[ModuleBuild]) -> None:
    """Provider ids are unique per class; two display providers may not claim one
    PCI ID (no nomination order exists in K1)."""
    seen_ids: dict[tuple[int, str], str] = {}
    pci: dict[tuple, str] = {}
    for m in modules:
        cls = CKM_CLASS[m.class_name]
        for p in m.meta.providers:
            k = (cls, p["id"])
            if k in seen_ids and seen_ids[k] != m.name:    # one module may repeat an ID (parse_meta)
                raise ModuleError(f"provider id {p['id']!r} is declared by {seen_ids[k]} and {m.name}")
            seen_ids[k] = m.name
        for d in m.meta.devices:
            if d["kind"] != CKM_META_PCI or cls not in (CKM_CLASS["display"], CKM_CLASS["addin"]):
                continue
            k = (d["vendor"], d["device"], d["subvendor"], d["subdevice"], d["class_code"], d["class_mask"])
            if k in pci and pci[k] != m.name:
                raise ModuleError(f"PCI ID {d['vendor']:04x}:{d['device']:04x} is claimed by {pci[k]} and {m.name}")
            pci[k] = m.name


def band_guard(modules: list[ModuleBuild]) -> dict:
    """KM6: the largest display, plus the largest audio, plus the two largest
    NIC modules must fit in half of the band (1,024 pages)."""
    def top(cls: str, n: int) -> list[int]:
        return sorted((m.ro_pages for m in modules if m.class_name == cls), reverse=True)[:n]
    parts = {"display": top("display", 1), "audio": top("audio", 1), "net": top("net", 2),
             "addin": top("addin", 1)}
    total = sum(sum(v) for v in parts.values())
    if total > BAND_GUARD_PAGES:
        raise ModuleError(f"band guard: {total} RO pages (largest display + audio + two NIC) exceed {BAND_GUARD_PAGES}")
    return {"pages": total, "limit": BAND_GUARD_PAGES, "parts": parts}


# -------------------------------------------------------------------- manifest

def pack_manifest(modules: list[ModuleBuild], exports_version: int, layout_version: int) -> bytes:
    """The KM7 blob (struct layouts of kmod.h). Modules in name order."""
    mods = sorted(modules, key=lambda m: m.name)
    if len(mods) > KMOD_MODULES_MAX:
        raise ModuleError(f"{len(mods)} modules exceed {KMOD_MODULES_MAX}")
    providers, devices, companions, module_rows = b"", b"", b"", b""
    n_prov = n_dev = n_comp = 0
    for mi, m in enumerate(mods):
        first = (n_prov, n_dev, n_comp)
        for p in m.meta.providers:
            providers += struct.pack(PROVIDER_FMT, p["id"].encode(), p["name"].encode(),
                                     b"".join(f.encode().ljust(ATTEMPT_FILE_BYTES, b"\0") for f in p["attempt_files"]),
                                     p["class_id"], mi, p["index"], p["framebuffer_bar"], p["attempt_3d_mask"])
        for d in m.meta.devices:
            devices += struct.pack("<IIHHHH7Bx", d["kind"], first[0] + d["provider"], d["vendor"], d["device"],
                                   d["subvendor"], d["subdevice"], d["class_code"], d["class_mask"], d["subclass"],
                                   d["subclass_mask"], d["prog_if"], d["prog_if_mask"], d.get("framebuffer_bar", 0))
        for c in m.meta.companions:
            companions += struct.pack("<IHHHHBB2x", first[0] + c["provider"], c["master_vendor"], c["master_device"],
                                      c["sub_vendor"], c["sub_device"], c["fn_first"], c["fn_last"])
        module_rows += struct.pack("<16sII32sII6I", m.name.encode(), CKM_CLASS[m.class_name], m.size, m.sha256,
                                   m.ro_pages, m.rw_pages, first[0], len(m.meta.providers), first[1],
                                   len(m.meta.devices), first[2], len(m.meta.companions))
        n_prov += len(m.meta.providers)
        n_dev += len(m.meta.devices)
        n_comp += len(m.meta.companions)
    off_mod = MANIFEST_HEADER
    off_prov = off_mod + len(module_rows)
    off_dev = off_prov + len(providers)
    off_comp = off_dev + len(devices)
    total = off_comp + len(companions)
    header = struct.pack("<13I12x", MANIFEST_MAGIC, MANIFEST_VERSION, total, len(mods), n_prov, n_dev, n_comp,
                         exports_version, layout_version, off_mod, off_prov, off_dev, off_comp)
    blob = header + module_rows + providers + devices + companions
    assert len(blob) == total and len(header) == MANIFEST_HEADER
    assert len(module_rows) == MANIFEST_MODULE * len(mods) and len(providers) == MANIFEST_PROVIDER * n_prov
    assert len(devices) == MANIFEST_DEVICE * n_dev and len(companions) == MANIFEST_COMPANION * n_comp
    return blob


def parse_manifest(blob: bytes) -> dict:
    """A host mirror of kmod_manifest_parse (checks, then the tables as dicts)."""
    if len(blob) < MANIFEST_HEADER:
        raise ModuleError("manifest: short header")
    (magic, ver, size, nm, np_, nd, nc, ev, lv, om, op, od, oc) = struct.unpack_from("<13I", blob, 0)
    if magic != MANIFEST_MAGIC or ver != MANIFEST_VERSION:
        raise ModuleError("manifest: bad magic or version")
    if size < MANIFEST_HEADER or size > len(blob):
        raise ModuleError("manifest: bad size")
    def table(off, count, entry):
        if off % 4 or off + count * entry > size:
            raise ModuleError("manifest: table outside the blob")
        return [blob[off + i * entry:off + (i + 1) * entry] for i in range(count)]
    mods = []
    for r in table(om, nm, MANIFEST_MODULE):
        f = struct.unpack("<16sII32sII6I", r)
        mods.append({"name": f[0].split(b"\0")[0].decode(), "class_id": f[1], "file_size": f[2], "sha256": f[3],
                     "ro_pages": f[4], "rw_pages": f[5], "first_provider": f[6], "provider_count": f[7],
                     "first_device": f[8], "device_count": f[9], "first_companion": f[10], "companion_count": f[11]})
    provs = []
    for r in table(op, np_, MANIFEST_PROVIDER):
        f = struct.unpack(PROVIDER_FMT, r)
        provs.append({"id": f[0].split(b"\0")[0].decode(), "name": f[1].split(b"\0")[0].decode(),
                      "attempt_files": [f[2][i * ATTEMPT_FILE_BYTES:(i + 1) * ATTEMPT_FILE_BYTES].split(b"\0")[0].decode()
                                        for i in range(3)],
                      "class_id": f[3], "module": f[4], "index": f[5], "framebuffer_bar": f[6], "attempt_3d_mask": f[7]})
    devs = [struct.unpack("<IIHHHH7Bx", r) for r in table(od, nd, MANIFEST_DEVICE)]
    comps = [struct.unpack("<IHHHHBB2x", r) for r in table(oc, nc, MANIFEST_COMPANION)]
    for m in mods:
        if m["first_provider"] + m["provider_count"] > np_ or m["first_device"] + m["device_count"] > nd \
                or m["first_companion"] + m["companion_count"] > nc:
            raise ModuleError("manifest: module ranges outside their tables")
    return {"exports_version": ev, "layout_version": lv, "modules": mods, "providers": provs, "devices": devs,
            "companions": comps, "size": size}


def render_manifest_c(blob: bytes, summary: str = "") -> str:
    rows = []
    for i in range(0, len(blob), 16):
        rows.append("    " + ", ".join(f"0x{b:02x}" for b in blob[i:i + 16]) + ",")
    return ("/* Generated by scripts/kmod_build.py (docs/design/kernel-modules.md KM7). Do not edit.\n"
            f" * {summary}\n * SPDX-License-Identifier: GPL-2.0-only */\n"
            "#include <stdint.h>\n\n"
            "__attribute__((used, section(\".kmod_manifest\"), aligned(4)))\n"
            f"const uint8_t kmod_manifest_blob[{len(blob)}] = {{\n" + "\n".join(rows) + "\n};\n")


# ------------------------------------------------------ .kmod_manifest in VMM.ELF

def check_vmm_manifest(elf_path: Path, expected: bytes | None = None, workdir: Path | None = None) -> bytes:
    """KM7/KM14 step 6 and KM16: exactly one `.kmod_manifest` PROGBITS section,
    flags A, bounds equal to the boundary symbols, inside the read-only PT_LOAD
    and [__text_start, __rodata_end), magic first; the bytes are read back
    with `llvm-objcopy --dump-section`. Returns the validated bytes."""
    elf = Elf(Path(elf_path).read_bytes())
    secs = elf.find(".kmod_manifest")
    if len(secs) != 1:
        raise ModuleError(f"{elf_path}: expected exactly one .kmod_manifest section, found {len(secs)}")
    s = secs[0]
    if s.type != SHT_PROGBITS or s.flags != SHF_ALLOC:
        raise ModuleError(f".kmod_manifest: type {s.type} flags {s.flags:#x} (need PROGBITS, A only)")
    def sym(n):
        y = elf.symbol(n)
        if y is None:
            raise ModuleError(f"{elf_path}: symbol {n} is missing")
        return y.value
    start, end = sym("__kmod_manifest_start"), sym("__kmod_manifest_end")
    text0, ro_end = sym("__text_start"), sym("__rodata_end")
    if s.addr != start or s.size != end - start:
        raise ModuleError(".kmod_manifest bounds differ from __kmod_manifest_start/_end")
    if ro_end != s.addr + s.size:
        raise ModuleError(".kmod_manifest does not end at __rodata_end")
    if not (text0 <= s.addr and s.addr + s.size <= ro_end):
        raise ModuleError(".kmod_manifest lies outside [__text_start, __rodata_end)")
    # Elf32_Phdr: type, offset, vaddr, paddr, filesz, memsz, flags, align
    loads = [p for p in elf.phdrs if p[0] == 1]
    inside = [p for p in loads if p[2] <= s.addr and s.addr + s.size <= p[2] + p[4]]
    if len(inside) != 1 or inside[0][6] != 4:
        raise ModuleError(".kmod_manifest is not inside one read-only (R) PT_LOAD")
    tmp = Path(workdir or Path(elf_path).parent) / "kmod_manifest.dump"
    run(["llvm-objcopy", "--dump-section", f".kmod_manifest={tmp}", elf_path, "/dev/null"])
    got = tmp.read_bytes()
    tmp.unlink()
    if got != elf.content(s):
        raise ModuleError("llvm-objcopy --dump-section disagrees with the section bytes")
    if len(got) < 4 or struct.unpack_from("<I", got, 0)[0] != MANIFEST_MAGIC:
        raise ModuleError(".kmod_manifest does not start with the manifest magic")
    if expected is not None and got != expected:
        raise ModuleError(".kmod_manifest bytes differ from the generated manifest")
    return got


def manifest_of_kernel(elf_path: Path, workdir: Path | None = None) -> dict | None:
    """KM16: the manifest of any VMM.ELF, or None for a kernel from before K1
    (no `.kmod_manifest` section)."""
    data = Path(elf_path).read_bytes()
    if data[:4] != b"\x7fELF":
        return None                     # not a kernel image at all: no section, so no modules
    if not Elf(data).find(".kmod_manifest"):
        return None
    return parse_manifest(check_vmm_manifest(elf_path, None, workdir))


def closure_errors(manifest: dict | None, files: dict[str, tuple[int, str]]) -> list[str]:
    """KM16 closure: `files` maps the lower-case identity paths below the modules folder to
    (size, sha256 hex). Every manifest module is present with its size and SHA-256,
    and nothing else ends in .ckm. A kernel without a manifest allows no .ckm."""
    errors = []
    listed = {m["name"].lower(): m for m in (manifest["modules"] if manifest else [])}
    present = {Path(p).name: v for p, v in files.items() if p.lower().endswith(".ckm")}
    for name, m in sorted(listed.items()):
        have = present.get(name)
        if have is None:
            errors.append(f"module {m['name']} is listed by the kernel manifest but absent")
        elif have[0] != m["file_size"] or have[1] != m["sha256"].hex():
            errors.append(f"module {m['name']} differs from the kernel manifest (size/SHA-256)")
    for name in sorted(set(present) - set(listed)):
        errors.append(f"module file {name} is not listed by the kernel manifest")
    return errors


# ------------------------------------------------------------------- the report

def report(modules: list[ModuleBuild], blob: bytes, band: dict) -> str:
    lines = [f"[kmod] manifest {len(blob)} bytes, {len(modules)} module(s), band guard {band['pages']}/{band['limit']} RO pages"]
    for m in sorted(modules, key=lambda m: m.name):
        lines.append(f"[kmod] {m.name} class={m.class_name} file={m.size} sha256={m.sha256.hex()[:16]} "
                     f"ro={m.ro_bytes}B/{m.ro_pages}p rw={m.rw_bytes}B/{m.rw_pages}p imports={len(m.imports)} "
                     f"relocs={m.relocations}")
    return "\n".join(lines)


def main(argv=None) -> int:
    import argparse
    ap = argparse.ArgumentParser(description="kmod manifest tools")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("manifest", help="print the manifest of a VMM.ELF")
    p.add_argument("elf", type=Path)
    args = ap.parse_args(argv)
    if args.cmd == "manifest":
        m = manifest_of_kernel(args.elf)
        if m is None:
            print("no .kmod_manifest section (a kernel from before K1)")
            return 0
        for mod in m["modules"]:
            print(mod["name"], mod["class_id"], mod["file_size"], mod["sha256"].hex(), mod["ro_pages"], mod["rw_pages"])
    return 0


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    try:
        sys.exit(main())
    except ModuleError as e:
        sys.exit(f"kmod_build: {e}")

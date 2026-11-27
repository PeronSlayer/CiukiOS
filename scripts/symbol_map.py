#!/usr/bin/env python3
"""fx-gamesquit round 3 (lead decision 1): the symbol map of a build.

The canonical image build (scripts/build_image.py) writes
`symbol-map.json.gz` beside the image (build output, never inside the
image): one record per module the build produced, with its load range and
its symbols as absolute addresses.

  - built-in PE DLLs and programs: ImageBase, SizeOfImage and the linker
    map lld-link writes beside the PE (`/map`, enabled for every link of
    `make apps` through the linker's `LINK` environment variable,
    apps/build_apps.py). A map is used only when it describes the same link
    (preferred load address, timestamp unless a /brepro "Repro mode" map, and
    every exported address of the PE present in it). Without one (a PE from
    a cached build that predates the maps, such as the Wine "upper" DLLs),
    the PE's export table: `symbols_from` says which;
  - native programs and services (ELF32 ET_EXEC, all linked at 0x400000):
    their `.symtab` (`--strip-debug` keeps it);
  - the kernel (build/f0/VMM.ELF, complete): its `.symtab`.

`identity` is the installed identity of the image (the SHA-256 of its
/System/SFC.LST, the value `ciuki-update status` reports and the deploy's
log folder name, scripts/make_update.py identity_of). scripts/ciuki_deploy.py
copies the map of the identity it deployed into that log folder.

  - kernel modules (fx-kmod KM12; /System/Modules/<NAME>.CKM): `kind` "ckm",
    the symbols of the unstripped `<NAME>.dbg` that scripts/kmod_build.py keeps
    beside the module (build/f0/modules, never inside the image), by offset in
    the module's read-only run: the kernel prints a module address as
    `<NAME>+0x<off>` (panic `eip=`/`calls=`, hang-diagnostic stacks), and
    `lookup --map <map> CIRRUS.CKM+0x1c4` or the symbolized logs turn it into
    `CIRRUS.CKM!function+0x..`. A module has no fixed address; `sha256` is the
    file's, the identity of the module the offsets belong to.

Profile records resolved (`profile`): `[3d] prof` (4 KiB pages) and
`[3d] prof64` (64-byte lines), whose `top=ADDR:COUNT,...` name the sampled
addresses of a present-lease holder (Win32 games and native programs), and
`[fault] ... eip=`. An address in 0x400000-0x6fffffff is resolved against
the native program the pid runs (`[launch-stage] name=<program> pid=<pid>`);
a Win32 program's own code (not built by CiukiOS) stays an address.

A module the Win32 loader placed away from its preferred base writes
`[win32] module pid=<pid> name=<dll> preferred=<hex> base=<hex> size=<hex>`
(fx-gamesquit round 4, sdk/win32/ldr/loader.c): that pid's addresses inside
it resolve against the map's module of that name at its preferred base, or,
for a module the build did not produce, as `<dll>+<rva>` (the offset from
its actual base, the RVA a disassembler of the DLL uses).

  symbol_map.py profile --map build/f0/symbol-map.json.gz <netlog>...
  symbol_map.py lookup --map <map> [--program desktop] 0x703e1234 ...
  symbol_map.py lookup --map <map> --relocated comcat.dll:7d000000:00a10000:00010000 00a11234
"""
# SPDX-License-Identifier: GPL-2.0-only
from __future__ import annotations

import argparse
import bisect
import gzip
import hashlib
import io
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FORMAT = 1
NAME = "symbol-map.json.gz"
NATIVE_LOW, NATIVE_HIGH = 0x400000, 0x70000000


# ---- PE ----------------------------------------------------------------

def pe_headers(data: bytes):
    """(image_base, size_of_image, timestamp, sections, export_dir) or None."""
    if len(data) < 0x40 or data[:2] != b"MZ":
        return None
    off = struct.unpack_from("<I", data, 0x3C)[0]
    if off + 24 > len(data) or data[off:off + 4] != b"PE\0\0":
        return None
    machine, nsections, timestamp = struct.unpack_from("<HHI", data, off + 4)
    opt_size = struct.unpack_from("<H", data, off + 20)[0]
    opt = off + 24
    if opt + opt_size > len(data) or struct.unpack_from("<H", data, opt)[0] != 0x10B:   # PE32 only
        return None
    image_base, = struct.unpack_from("<I", data, opt + 28)
    size_of_image, = struct.unpack_from("<I", data, opt + 56)
    count, = struct.unpack_from("<I", data, opt + 92)
    export = struct.unpack_from("<II", data, opt + 96) if count >= 1 else (0, 0)
    sections = []
    table = opt + opt_size
    for i in range(nsections):
        at = table + 40 * i
        if at + 40 > len(data):
            break
        name = data[at:at + 8].rstrip(b"\0").decode("latin-1")
        vsize, vaddr, raw_size, raw_ptr = struct.unpack_from("<IIII", data, at + 8)
        sections.append((name, vaddr, max(vsize, raw_size), raw_ptr, raw_size))
    return image_base, size_of_image, timestamp, sections, export


def pe_rva_offset(sections, rva):
    for _name, vaddr, size, raw_ptr, raw_size in sections:
        if vaddr <= rva < vaddr + size and rva - vaddr < raw_size:
            return raw_ptr + rva - vaddr
    return None


def pe_exports(data: bytes, headers):
    """[(absolute address, name)] of the export table; forwarders skipped."""
    image_base, _size, _ts, sections, (export_rva, export_size) = headers
    if not export_rva:
        return []
    at = pe_rva_offset(sections, export_rva)
    if at is None or at + 40 > len(data):
        return []
    nfunctions, nnames, functions, names, ordinals = struct.unpack_from("<IIIII", data, at + 20)
    fo, no, oo = (pe_rva_offset(sections, r) for r in (functions, names, ordinals))
    if fo is None or (nnames and (no is None or oo is None)):
        return []
    rvas = [struct.unpack_from("<I", data, fo + 4 * i)[0] for i in range(min(nfunctions, 65536))]
    named = {}
    for i in range(min(nnames, 65536)):
        name_rva = struct.unpack_from("<I", data, no + 4 * i)[0]
        index = struct.unpack_from("<H", data, oo + 2 * i)[0]
        so = pe_rva_offset(sections, name_rva)
        if so is None or index >= len(rvas):
            continue
        end = data.find(b"\0", so)
        named.setdefault(index, data[so:end].decode("latin-1"))
    out = []
    for index, rva in enumerate(rvas):
        if not rva or export_rva <= rva < export_rva + export_size:   # unused slot / forwarder
            continue
        out.append((image_base + rva, named.get(index, f"#ordinal{index}")))
    return out


MAP_LINE = re.compile(r"^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{8,16})\b")


def lld_map_symbols(text: str, image_base: int, timestamp: int, exports):
    """The symbols of an lld-link /map (Publics by Value and Static symbols)
    when it describes this link: the same preferred base, the PE's timestamp
    (a /brepro link's map says "Timestamp is 00000000 (Repro mode)"), and
    every exported address of the PE named in the map."""
    stamp = re.search(r"Timestamp is ([0-9a-fA-F]+)( \(Repro mode\))?", text)
    base = re.search(r"Preferred load address is ([0-9a-fA-F]+)", text)
    if not stamp or not base or int(base.group(1), 16) != image_base:
        return None
    if not stamp.group(2) and int(stamp.group(1), 16) != timestamp:
        return None
    out = []
    for line in text.splitlines():
        m = MAP_LINE.match(line)
        if m:
            address = int(m.group(2), 16)
            if address >= image_base:
                out.append((address, m.group(1)))
    if not {address for address, _name in exports} <= {address for address, _name in out}:
        return None
    return out


def pe_module(path: str, source: Path):
    data = source.read_bytes()
    headers = pe_headers(data)
    if headers is None:
        return None
    image_base, size, timestamp, _sections, _export = headers
    exports = pe_exports(data, headers)
    symbols, origin = exports, "exports"
    # Beside the PE (the default /map name), or a recipe's own object
    # directory (opengl32.py: <out>/opengl32-objects/opengl32.map).
    for map_file in (source.with_suffix(".map"), source.parent / f"{source.stem}-objects" / f"{source.stem}.map"):
        mapped = lld_map_symbols(map_file.read_text(errors="replace"), image_base, timestamp, exports) \
            if map_file.is_file() else None
        if mapped is not None:
            symbols, origin = mapped, "map"
            break
    return {"path": path, "kind": "pe", "base": image_base, "end": image_base + size,
            "ranges": [[image_base, image_base + size]], "symbols_from": origin,
            "symbols": finish(symbols, image_base + size)}


# ---- ELF ---------------------------------------------------------------

def elf_module(path: str, source: Path, kind: str = "elf"):
    data = source.read_bytes()
    if len(data) < 52 or data[:7] != b"\x7fELF\x01\x01\x01":
        return None
    etype, = struct.unpack_from("<H", data, 16)
    phoff, shoff = struct.unpack_from("<II", data, 28)
    phentsize, phnum, shentsize, shnum = struct.unpack_from("<HHHH", data, 42)
    if etype != 2 or not phnum:
        return None
    ranges = []
    for i in range(phnum):
        p_type, _off, vaddr, _paddr, _filesz, memsz = struct.unpack_from("<IIIIII", data, phoff + i * phentsize)
        if p_type == 1 and memsz:
            ranges.append([vaddr, vaddr + memsz])
    if not ranges:
        return None
    ranges.sort()
    low, high = ranges[0][0], max(end for _start, end in ranges)
    sections = [struct.unpack_from("<IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)] \
        if shoff and shentsize >= 40 else []
    symbols = []
    for sh in sections:
        if sh[1] != 2:   # SHT_SYMTAB
            continue
        strtab = sections[sh[6]] if sh[6] < len(sections) else None
        if not strtab:
            continue
        for at in range(sh[4], sh[4] + sh[5] - 15, 16):
            name_off, value, size, info, _other, shndx = struct.unpack_from("<IIIBBH", data, at)
            stype = info & 15
            if stype not in (0, 1, 2) or not shndx or shndx >= 0xff00 or not name_off or \
                    not any(start <= value < end for start, end in ranges):
                continue
            so = strtab[4] + name_off
            name = data[so:data.find(b"\0", so)].decode("latin-1")
            if not name or name.startswith((".L", "$")):
                continue
            symbols.append((value, name, size))
    return {"path": path, "kind": kind, "base": low, "end": high, "ranges": ranges, "symbols_from": "symtab",
            "symbols": finish(symbols, high)}


# ---- kernel modules (fx-kmod KM12) ------------------------------------------

def ckm_module(path: str, source: Path):
    """A `.CKM` of the image, with the symbols of its `<NAME>.dbg` sidecar (None
    without one: the kernel then prints offsets the host cannot name)."""
    dbg = source.with_suffix(".dbg")
    if not dbg.is_file():
        return None
    import importlib.util
    spec = importlib.util.spec_from_file_location("symbol_map_kmod_build", ROOT / "scripts/kmod_build.py")
    build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(build)
    info = build.module_symbols(dbg)
    return {"path": path, "kind": "ckm", "name": Path(path).name, "sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
            "base": 0, "end": info["ro_bytes"], "text_bytes": info["text_bytes"], "ranges": [[0, info["ro_bytes"]]],
            "symbols_from": "dbg", "symbols": finish(info["symbols"], info["ro_bytes"])}


# ---- map ---------------------------------------------------------------

def finish(symbols, end):
    """Sorted unique [address, size, name]; a missing size runs to the next
    symbol (or the module's end)."""
    rows = {}
    for row in symbols:
        address, name = row[0], row[1]
        size = row[2] if len(row) > 2 else 0
        if address not in rows or (size and not rows[address][1]):
            rows[address] = [address, size, name]
    ordered = [rows[a] for a in sorted(rows)]
    for i, row in enumerate(ordered):
        if not row[1]:
            row[1] = (ordered[i + 1][0] if i + 1 < len(ordered) else end) - row[0]
    return ordered


def built_here(source: Path, build_root: Path) -> bool:
    """Produced by this build (under build/, not a download or a vendor tree)."""
    try:
        rel = source.resolve().relative_to(Path(build_root).resolve())
    except ValueError:
        return False
    return rel.parts[:1] not in (("downloads",), ("external",)) or rel.parts[:2] == ("external", "netsurf-target")


def build_map(sources: dict, kernel: Path, identity: str, image_sha256: str, build_root: Path = ROOT / "build") -> dict:
    """The map of an image: `sources` maps image path -> built file."""
    modules = [elf_module("/System/VMM.ELF", Path(kernel), "kernel")]
    seen = set()
    for path, source in sorted(sources.items(), key=lambda item: item[0].casefold()):
        source = Path(source)
        if path.casefold() in seen or not source.is_file() or not built_here(source, build_root):
            continue
        with source.open("rb") as stream:
            head = stream.read(4)
        module = pe_module(path, source) if head[:2] == b"MZ" else \
            ckm_module(path, source) if head == b"\x7fELF" and path.casefold().endswith(".ckm") else \
            elf_module(path, source) if head == b"\x7fELF" else None
        if module and module["symbols"]:
            seen.add(path.casefold())
            modules.append(module)
    return {"format": FORMAT, "identity": identity, "image_sha256": image_sha256,
            "modules": [m for m in modules if m]}


def write_map(target: Path, mapping: dict) -> Path:
    raw = json.dumps(mapping, separators=(",", ":"), sort_keys=True).encode()
    buffer = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=buffer, mtime=0, compresslevel=9) as stream:
        stream.write(raw)
    target.write_bytes(buffer.getvalue())
    return target


def load_map(path: Path) -> dict:
    data = Path(path).read_bytes()
    mapping = json.loads(gzip.decompress(data) if data[:2] == b"\x1f\x8b" else data)
    if mapping.get("format") != FORMAT:
        raise SystemExit(f"symbol_map: {path}: unsupported format {mapping.get('format')}")
    return mapping


class Resolver:
    def __init__(self, mapping: dict):
        self.identity = mapping.get("identity")
        self.shared = []      # kernel and PE modules: one address space for all
        self.native = {}      # program basename (case-folded) -> module
        self.modules = {}     # kernel module name (upper case) -> module (fx-kmod)
        for m in mapping["modules"]:
            m["_addresses"] = [row[0] for row in m["symbols"]]
            if m["kind"] == "ckm":
                self.modules[m["name"].upper()] = m
            elif m["kind"] == "elf":
                self.native[Path(m["path"]).name.casefold()] = m
            else:
                self.shared.append(m)
        self.shared.sort(key=lambda m: m["base"])

    CKM_ADDRESS = re.compile(r"\b([A-Z0-9_]{1,8}\.CKM)\+0x([0-9a-fA-F]+)")

    def resolve_module(self, name: str, offset: int) -> str | None:
        """`<NAME>+0x<off>` of the kernel's records (offset in the module's RO run)."""
        m = self.modules.get(name.upper())
        if m is None:
            return None
        i = bisect.bisect_right(m["_addresses"], offset) - 1
        if offset >= m["end"] or i < 0 or offset >= m["symbols"][i][0] + m["symbols"][i][1]:
            return f"{m['name']}+{offset:#x}"
        start, size, symbol = m["symbols"][i]
        return f"{m['name']}!{symbol}" + (f"+{offset - start:#x}" if offset != start else "")

    def by_name(self, name: str):
        """The PE module of the map with this file name (case-insensitive)."""
        folded = Path(name.replace("\\", "/")).name.casefold()
        for m in self.shared:
            if m["kind"] == "pe" and Path(m["path"].replace("\\", "/")).name.casefold() == folded:
                return m
        return None

    def module_for(self, address: int, program: str | None = None):
        if NATIVE_LOW <= address < NATIVE_HIGH:
            m = self.native.get(Path(program).name.casefold()) if program else None
            return m if m and self.inside(m, address) else None
        for m in self.shared:
            if self.inside(m, address):
                return m
        return None

    @staticmethod
    def inside(m, address):
        return any(start <= address < end for start, end in m["ranges"])

    def resolve(self, address: int, program: str | None = None, relocated=()) -> str | None:
        """`relocated`: the pid's Relocation rows (`[win32] module` records),
        consulted first: a relocated DLL can occupy any address, also one a
        module of the map prefers."""
        for row in relocated:
            if row.base <= address < row.base + row.size:
                m = self.by_name(row.name)
                if m is None or m["base"] != row.preferred or m["end"] - m["base"] != row.size:
                    return f"{row.name}+{address - row.base:#x}"
                text = self.resolve(address - row.base + row.preferred)
                return f"{text} @{row.base:08x}" if text else f"{row.name}+{address - row.base:#x}"
        m = self.module_for(address, program)
        if m is None:
            return None
        name = Path(m["path"]).name
        i = bisect.bisect_right(m["_addresses"], address) - 1
        base = max(start for start, end in m["ranges"] if start <= address < end)
        if i < 0 or address >= m["symbols"][i][0] + m["symbols"][i][1]:
            return f"{name}+{address - base:#x}"
        start, size, symbol = m["symbols"][i]
        offset = address - start
        near = symbol + (f"+{offset:#x}" if offset else "")
        if m["symbols_from"] == "exports":
            # Only exported entry points are known: the address is the
            # module's; the preceding export is a hint, not its function.
            return f"{name}+{address - base:#x} ~{near}"
        return f"{name}!{near}"


class Relocation:
    """One `[win32] module` record: a module loaded away from its preferred base."""
    __slots__ = ("name", "preferred", "base", "size")

    def __init__(self, name: str, preferred: int, base: int, size: int):
        self.name, self.preferred, self.base, self.size = name, preferred, base, size

    @classmethod
    def parse(cls, text: str) -> "Relocation":
        """NAME:PREFERRED:BASE:SIZE (hex), the `lookup --relocated` form."""
        name, preferred, base, size = text.rsplit(":", 3)
        return cls(name, int(preferred, 16), int(base, 16), int(size, 16))


PROGRAM = re.compile(r"\[launch-stage\] name=(\S+) pid=(\d+)")
MODULE = re.compile(r"\[win32\] module pid=(\d+) name=(\S+) preferred=([0-9a-fA-F]{8}) base=([0-9a-fA-F]{8}) "
                    r"size=([0-9a-fA-F]{8})")
EXIT = re.compile(r"\[win32\] exit pid=(\d+) ")
PROFILE = re.compile(r"\[3d\] (prof|prof64) pid=(\d+).* top=(\S+)")
FAULT = re.compile(r"\[fault\] .*\bpid=(\d+).*\beip=([0-9a-fA-F]{8})")


def symbolize(lines, resolver: Resolver, out=sys.stdout, pid_filter=None):
    programs = {}
    relocations = {}   # pid -> [Relocation], until the pid exits (pids are reused)
    for line in lines:
        line = line.rstrip("\n")
        found = [(a, resolver.resolve_module(a[0], int(a[1], 16))) for a in resolver.CKM_ADDRESS.findall(line)]
        if found and pid_filter is None:
            print(line, file=out)
            for (name, off), text in found:
                print(f"    {name}+0x{off} {text or '?'}", file=out)
            continue
        m = PROGRAM.search(line)
        if m:
            programs[int(m.group(2))] = m.group(1)
            continue
        m = MODULE.search(line)
        if m:
            relocations.setdefault(int(m.group(1)), []).append(
                Relocation(m.group(2), int(m.group(3), 16), int(m.group(4), 16), int(m.group(5), 16)))
            continue
        m = EXIT.search(line)
        if m:
            relocations.pop(int(m.group(1)), None)
            continue
        m = PROFILE.search(line)
        if m:
            pid = int(m.group(2))
            if pid_filter is not None and pid != pid_filter:
                continue
            print(line, file=out)
            for item in m.group(3).split(","):
                if ":" not in item:
                    continue
                address, count = item.split(":", 1)
                value = int(address, 16)
                where = resolver.resolve(value, programs.get(pid), relocations.get(pid, ())) or "?"
                unit = "page" if m.group(1) == "prof" else "line"
                print(f"    {address} {count:>5} {unit} {where}", file=out)
            continue
        m = FAULT.search(line)
        if m and (pid_filter is None or int(m.group(1)) == pid_filter):
            pid, value = int(m.group(1)), int(m.group(2), 16)
            print(line, file=out)
            print(f"    eip {m.group(2)} {resolver.resolve(value, programs.get(pid), relocations.get(pid, ())) or '?'}",
                  file=out)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("profile", help="print [3d] prof/prof64 and [fault] records with symbols")
    p.add_argument("--map", type=Path, required=True)
    p.add_argument("--pid", type=int)
    p.add_argument("--identity", help="refuse a map of another identity")
    p.add_argument("logs", nargs="+", type=Path)
    q = sub.add_parser("lookup", help="resolve addresses")
    q.add_argument("--map", type=Path, required=True)
    q.add_argument("--program", help="the native program for 0x400000-range addresses")
    q.add_argument("--relocated", action="append", default=[], type=Relocation.parse, metavar="NAME:PREF:BASE:SIZE",
                   help="a [win32] module record: NAME loaded at BASE instead of PREF (hex)")
    q.add_argument("addresses", nargs="+")
    args = parser.parse_args(argv)
    mapping = load_map(args.map)
    if getattr(args, "identity", None) and not str(mapping.get("identity", "")).startswith(args.identity.lower()):
        raise SystemExit(f"symbol_map: the map is identity {mapping.get('identity')}, not {args.identity}")
    resolver = Resolver(mapping)
    if args.command == "lookup":
        for text in args.addresses:
            module = resolver.CKM_ADDRESS.fullmatch(text)
            if module:
                print(f"{text} {resolver.resolve_module(module.group(1), int(module.group(2), 16)) or '?'}")
                continue
            value = int(text, 16)
            print(f"{value:08x} {resolver.resolve(value, args.program, args.relocated) or '?'}")
        return 0
    for log in args.logs:
        with log.open(errors="replace") as stream:
            symbolize(stream, resolver, pid_filter=args.pid)
    return 0


if __name__ == "__main__":
    sys.exit(main())

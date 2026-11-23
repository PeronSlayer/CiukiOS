"""fx-mail (NW-9): the charset codecs of NetSurf's libparserutils for Mail and News.

Mail and News converts message text from its MIME charset to UTF-8 with the
complete upstream libparserutils 0.2.5 codecs (US-ASCII, ISO-8859-1..16,
Windows-1250..1258, UTF-8, UTF-16) shipped in the pinned NetSurf 3.11 source
release (config/netsurf.json "archive"; MIT licence, libparserutils/COPYING).
The files are read straight out of the pinned archive (size and SHA-256
checked, regular members only) into a private build folder, unchanged; the
alias table aliases.inc is generated there by upstream's own
build/make-aliases.pl from build/Aliases, as upstream's Makefile does. No
upstream file is modified and the shared build/external tree is never written.

prepare(folder, compiler, flags) returns (include flags, [archive]): a static
archive of the codec sources built with the given compiler, so the warning
set of the CiukiOS sources does not apply to unchanged upstream code.

fx-mail round 2: libparserutils has no codec for KOI8 or the CJK charsets
(NetSurf reaches them through iconv, which the CiukiOS port builds without:
-DWITHOUT_ICONV_FILTER). The same pinned archive ships the mapping tables
NetSurf's RISC OS distribution installs for its Iconv module and UnicodeLib
(netsurf/frontends/riscos/distribution/!Boot/Resources/!Unicode/Encodings:
KOI8-R, JIS X 0208, JIS X 0212, JIS X 0201 katakana, GB 2312, KS X 1001,
Big Five and the Microsoft CP932 extensions; 16-bit little-endian UCS-2
values, 0xFFFF unassigned; Apache-2.0, Acorn/Pace, with Unicode, Inc. data,
see 3rdParty/Iconv/COPYING). tables() copies their values unchanged into a
generated C file (unicode_tables.c) and the licence files beside it
(NOTICE-unicode-tables.txt); charset.c decodes with them.
"""
# SPDX-License-Identifier: MIT
import hashlib
import json
from pathlib import Path, PurePosixPath
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[2]
TOP = "netsurf-all-3.11/libparserutils/"
# Every upstream file the codecs need (include/, src/charset, src/utils headers).
MEMBERS = ("COPYING", "build/Aliases", "build/make-aliases.pl",
           "include/parserutils/errors.h", "include/parserutils/functypes.h", "include/parserutils/types.h",
           "include/parserutils/parserutils.h", "include/parserutils/charset/codec.h",
           "include/parserutils/charset/mibenum.h", "include/parserutils/charset/utf16.h",
           "include/parserutils/charset/utf8.h",
           "src/utils/utils.h", "src/utils/endian.h", "src/utils/errors.c",
           "src/charset/aliases.c", "src/charset/aliases.h", "src/charset/codec.c",
           "src/charset/codecs/codec_impl.h", "src/charset/codecs/codec_ascii.c",
           "src/charset/codecs/codec_8859.c", "src/charset/codecs/codec_ext8.c",
           "src/charset/codecs/codec_utf8.c", "src/charset/codecs/codec_utf16.c",
           "src/charset/codecs/8859_tables.h", "src/charset/codecs/ext8_tables.h",
           "src/charset/encodings/utf8.c", "src/charset/encodings/utf8impl.h",
           "src/charset/encodings/utf16.c")
SOURCES = ("src/charset/aliases.c", "src/charset/codec.c", "src/utils/errors.c",
           "src/charset/codecs/codec_ascii.c", "src/charset/codecs/codec_8859.c",
           "src/charset/codecs/codec_ext8.c", "src/charset/codecs/codec_utf8.c",
           "src/charset/codecs/codec_utf16.c", "src/charset/encodings/utf8.c",
           "src/charset/encodings/utf16.c")


RISCOS = "netsurf-all-3.11/netsurf/frontends/riscos/distribution/"
ENCODINGS = RISCOS + "!Boot/Resources/!Unicode/Encodings/"
# C array name -> (archive member below Encodings/, number of 16-bit entries).
TABLES = {"mail_koi8r": ("KOI8-R,ffd", 128),
          "mail_jis0208": ("ISO2022/G94x94/42[JIS208],ffd", 94 * 94),
          "mail_jis0212": ("ISO2022/G94x94/44[JIS212],ffd", 94 * 94),
          "mail_jis0201_kana": ("ISO2022/G94/49[JS201K],ffd", 94),
          "mail_gb2312": ("ISO2022/G94x94/41[GB2312],ffd", 94 * 94),
          "mail_ksx1001": ("ISO2022/G94x94/43[KS1001],ffd", 94 * 94),
          "mail_big5": ("BigFive,ffd", 94 * 157),
          "mail_cp932": ("Microsoft/CP932,ffd", 94 + 4 * 94 + 28)}
NOTICES = ("3rdParty/Iconv/COPYING", "3rdParty/Iconv/licenses/Apache-2.0")


def archive():
    pin = json.loads((ROOT / "config/netsurf.json").read_text())["archive"]
    path = ROOT / pin["file"]
    data = path.read_bytes()
    if len(data) != pin["size"] or hashlib.sha256(data).hexdigest() != pin["sha256"]:
        raise ValueError(f"changed pinned archive: {path}; no download or fallback")
    return path, pin["sha256"]


def extract(folder):
    """Upstream files under folder/libparserutils, plus the generated aliases.inc."""
    path, digest = archive()
    tree = folder / "libparserutils"
    stamp = folder / "source.stamp"
    key = hashlib.sha256((digest + "\n" + "\n".join(MEMBERS)).encode()).hexdigest()
    if stamp.exists() and stamp.read_text() == key and (tree / "src/charset/aliases.inc").exists():
        return tree
    wanted = {TOP + name: name for name in MEMBERS}
    found = set()
    with tarfile.open(path) as stream:
        for member in stream:
            if member.name not in wanted:
                continue
            if not member.isfile() or PurePosixPath(member.name).is_absolute() or ".." in PurePosixPath(member.name).parts:
                raise ValueError(f"unexpected archive member {member.name}")
            target = tree / wanted[member.name]
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(stream.extractfile(member).read())
            found.add(member.name)
    if found != set(wanted):
        raise ValueError(f"missing libparserutils members: {sorted(set(wanted) - found)}")
    # Upstream's generator, run as its Makefile runs it (relative paths, tree root as cwd).
    subprocess.run(["perl", "build/make-aliases.pl"], cwd=tree, check=True, capture_output=True)
    stamp.write_text(key)
    return tree


def tables(folder):
    """The RISC OS !Unicode tables as unicode_tables.c (values unchanged) and their notices."""
    path, digest = archive()
    out = folder / "unicode"
    source, stamp = out / "unicode_tables.c", out / "source.stamp"
    key = hashlib.sha256((digest + "\n" + repr(sorted(TABLES.items())) + repr(NOTICES)).encode()).hexdigest()
    if stamp.exists() and stamp.read_text() == key and source.exists():
        return source
    wanted = {ENCODINGS + member: name for name, (member, _) in TABLES.items()}
    wanted.update({RISCOS + n: n for n in NOTICES})
    data = {}
    with tarfile.open(path) as stream:
        for member in stream:
            if member.name not in wanted:
                continue
            if not member.isfile() or ".." in PurePosixPath(member.name).parts:
                raise ValueError(f"unexpected archive member {member.name}")
            data[wanted[member.name]] = stream.extractfile(member).read()
    if set(data) != set(wanted.values()):
        raise ValueError(f"missing !Unicode members: {sorted(set(wanted.values()) - set(data))}")
    lines = ["/* Generated by apps/mail/parserutils.py from the pinned NetSurf 3.11 archive,",
             " * netsurf/frontends/riscos/distribution/!Boot/Resources/!Unicode/Encodings",
             " * (Apache-2.0, Acorn Computers Ltd / Pace Micro Technology plc, Unicode, Inc. data;",
             " * NOTICE-unicode-tables.txt). Values unchanged: UCS-2, 0xFFFF unassigned. */"]
    for name, (member, count) in TABLES.items():
        raw = data[name]
        if len(raw) != count * 2:
            raise ValueError(f"{member}: {len(raw)} bytes, expected {count * 2}")
        values = [raw[i] | raw[i + 1] << 8 for i in range(0, len(raw), 2)]
        lines.append(f"/* {member} */")
        lines.append(f"const unsigned short {name}[{count}] = {{")
        lines.extend("    " + ",".join(f"0x{v:04x}" for v in values[i:i + 12]) + "," for i in range(0, count, 12))
        lines.append("};")
    out.mkdir(parents=True, exist_ok=True)
    source.write_text("\n".join(lines) + "\n")
    (out / "NOTICE-unicode-tables.txt").write_bytes(b"\n\n".join(data[n] for n in NOTICES))
    stamp.write_text(key)
    return source


def prepare(folder, compiler, flags, archiver="llvm-ar"):
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    tree = extract(folder)
    table_source = tables(folder)
    includes = ["-I", str(tree / "include")]
    library = folder / "libmailparserutils.a"
    key = hashlib.sha256("\n".join([str(compiler), *map(str, flags),
                                    *(hashlib.sha256((tree / s).read_bytes()).hexdigest() for s in SOURCES),
                                    hashlib.sha256((tree / "src/charset/aliases.inc").read_bytes()).hexdigest(),
                                    hashlib.sha256(table_source.read_bytes()).hexdigest()]).encode()).hexdigest()
    stamp = folder / "library.stamp"
    if library.exists() and stamp.exists() and stamp.read_text() == key:
        return includes, [str(library)]
    objects = []
    for source in SOURCES:
        obj = folder / "obj" / (source.replace("/", "_")[:-2] + ".o")
        obj.parent.mkdir(exist_ok=True)
        subprocess.run([str(compiler), *map(str, flags), "-w", *includes, "-I", str(tree / "src"),
                        "-c", str(tree / source), "-o", str(obj)], check=True)
        objects.append(str(obj))
    obj = folder / "obj" / "unicode_tables.o"
    subprocess.run([str(compiler), *map(str, flags), "-w", "-c", str(table_source), "-o", str(obj)], check=True)
    objects.append(str(obj))
    if library.exists():
        library.unlink()
    subprocess.run([archiver, "rcsD", str(library), *objects], check=True)   # deterministic, as sdk/netsurf/build.py
    stamp.write_text(key)
    return includes, [str(library)]

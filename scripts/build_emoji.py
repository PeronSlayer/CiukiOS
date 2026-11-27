#!/usr/bin/env python3
"""Verify pinned emoji sources, generate the UI index and lossless RLE atlases.

Requires rsvg-convert and Pillow only when converting; image staging reuses
verified outputs. No network access, no image build, no generated timestamps.
"""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import gzip
import io
import json
from pathlib import Path
import re
import struct
import subprocess
import tarfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "assets/emoji"
HEADER = ROOT / "apps/desktop/emoji_data.inc"
OUT = ROOT / "build/apps/emoji"
SIZES = (16, 20, 24)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def verify():
    pin = json.loads((SOURCE / "UPSTREAM.json").read_text())
    for name, record in pin["files"].items():
        if sha((SOURCE / name).read_bytes()) != record["sha256"]:
            raise ValueError("emoji source checksum: " + name)
    if "twemoji-16.0.1-svg.tar.gz" not in pin["files"]:
        raise ValueError("Twemoji source import incomplete; run scripts/build_emoji.py --import-source <release archive or SVG directory>")
    return pin


def import_source(path):
    """Import only the exact pinned SVG blobs; never extract arbitrary paths."""
    pin = json.loads((SOURCE / "UPSTREAM.json").read_text())
    expected = json.loads((SOURCE / "svg-source.json").read_text())
    if sha((SOURCE / "svg-source.json").read_bytes()) != pin["files"]["svg-source.json"]["sha256"]:
        raise ValueError("SVG source index checksum")
    data = {}
    if path.is_dir():
        for f in expected["files"]:
            data[f["name"]] = (path / f["name"]).read_bytes()
    else:
        with tarfile.open(path) as archive:
            wanted = {f["name"] for f in expected["files"]}
            for m in archive:
                if m.isfile() and "/assets/svg/" in "/" + m.name and Path(m.name).name in wanted:
                    name = Path(m.name).name
                    if name in data:
                        raise ValueError("duplicate SVG: " + name)
                    data[name] = archive.extractfile(m).read()
    for f in expected["files"]:
        raw = data.get(f["name"], b"")
        git_sha = hashlib.sha1(b"blob " + str(len(raw)).encode() + b"\0" + raw).hexdigest()
        if len(raw) != f["bytes"] or git_sha != f["git_blob_sha1"]:
            raise ValueError("missing/modified upstream SVG: " + f["name"])
    output = SOURCE / "twemoji-16.0.1-svg.tar.gz"
    # Stable order, uid/gid/mode/mtime and gzip header. No original source
    # paths, PNG set, JavaScript or timestamps are copied into the archive.
    packed = io.BytesIO()
    with tarfile.open(fileobj=packed, mode="w", format=tarfile.USTAR_FORMAT) as archive:
        for name in sorted(data):
            info = tarfile.TarInfo("assets/svg/" + name)
            info.size = len(data[name]); info.mode = 0o644
            archive.addfile(info, io.BytesIO(data[name]))
    with output.open("wb") as stream, gzip.GzipFile(filename="", mode="wb", fileobj=stream, mtime=0) as compressed:
        compressed.write(packed.getvalue())
    pin["files"][output.name] = {"url": pin["twemoji"]["url"], "sha256": sha(output.read_bytes()), "conversion": "SVG-only deterministic archive; original blobs verified by svg-source.json"}
    (SOURCE / "UPSTREAM.json").write_text(json.dumps(pin, indent=2, sort_keys=True) + "\n")


def key(s):
    return s.replace("\ufe0f", "")


def records():
    annotations = {}
    for language in ("en", "it"):
        entries = {}
        for name in (language + ".xml", language + "-derived.xml"):
            for a in ET.parse(SOURCE / name).iter("annotation"):
                entry = entries.setdefault(key(a.attrib["cp"]), {})
                entry["name" if a.get("type") == "tts" else "keywords"] = a.text or ""
        annotations[language] = entries
    groups, entries = [], {}
    for line in (SOURCE / "emoji-test.txt").read_text().splitlines():
        if line.startswith("# group: "):
            group = line[9:]
            groups.append(group)
        elif "; fully-qualified" in line:
            codes = line.split(";", 1)[0].split()
            seq = "".join(chr(int(c, 16)) for c in codes)
            name = re.split(r" E[0-9.]+ ", line, maxsplit=1)[1]
            entries[key(seq)] = (seq, groups.index(group), name)
    return groups, entries, annotations


def svgs():
    result = {}
    with tarfile.open(SOURCE / "twemoji-16.0.1-svg.tar.gz") as archive:
        for member in archive:
            if not member.isfile() or not member.name.endswith(".svg"):
                raise ValueError("unexpected Twemoji archive member")
            stem = Path(member.name).stem
            seq = "".join(chr(int(c, 16)) for c in stem.split("-"))
            result[key(seq)] = archive.extractfile(member).read().decode()
    return dict(sorted(result.items(), key=lambda item: item[0].encode()))


def cstring(s):
    # ASCII-only output, no variable-length hex escapes.
    return '"' + "".join("\\%03o" % b for b in s.encode()) + '"'


def index_text(images):
    groups, entries, annotations = records()
    lines = ["/* Generated by scripts/build_emoji.py; do not edit. */",
             "static const char *const emoji_keys[] = {"]
    lines += [cstring(s) + "," for s in images]
    lines += ["};", "static const char *const emoji_categories[] = {"]
    lines += [cstring(s) + "," for s in groups]
    lines += ["};", "struct emoji_meta { unsigned cell, category; const char *sequence, *en_name, *en_keys, *it_name, *it_keys; };",
              "static const struct emoji_meta emoji_metadata[] = {"]
    for cell, s in enumerate(images):
        if s not in entries:
            continue
        seq, category, fallback = entries[s]
        en = annotations["en"].get(s, {})
        it = annotations["it"].get(s, {})
        strings = (seq, en.get("name", fallback), en.get("keywords", fallback),
                   it.get("name", en.get("name", fallback)), it.get("keywords", en.get("keywords", fallback)))
        lines.append("{%d,%d,%s}," % (cell, category, ",".join(map(cstring, strings))))
    lines += ["};", "struct emoji_range { unsigned first, last; };"]
    properties = {}
    for filename in ("emoji-data.txt", "GraphemeBreakProperty.txt"):
        for line in (SOURCE / filename).read_text().splitlines():
            m = re.match(r"^([A-F0-9]+)(?:\.\.([A-F0-9]+))?\s*;\s*(\w+)", line)
            if m and m[3] in ("Emoji", "Emoji_Presentation", "Extended_Pictographic", "Extend"):
                properties.setdefault(m[3], []).append((int(m[1], 16), int(m[2] or m[1], 16)))
    for name, ranges in properties.items():
        lines.append("static const struct emoji_range emoji_%s[] = {" % name)
        lines += ["{0x%x,0x%x}," % r for r in sorted(ranges)]
        lines.append("};")
    return "\n".join(lines) + "\n"


def rle(pixels):
    out = bytearray()
    at = 0
    while at < len(pixels):
        colour = pixels[at:at+4]
        end = at + 4
        while end < len(pixels) and end - at < 255 * 4 and pixels[end:end+4] == colour:
            end += 4
        out.append((end - at) // 4)
        out.extend(colour)
        at = end
    return out


def build(out=OUT, check=False):
    pin = verify()
    images = svgs()
    expected = index_text(images)
    if check:
        if HEADER.read_text() != expected:
            raise ValueError("stale emoji index; run scripts/build_emoji.py --index")
    record = {"sources": pin, "index_sha256": sha(expected.encode()), "recipe_sha256": sha(Path(__file__).read_bytes())}
    manifest = out / "manifest.json"
    try:
        saved = json.loads(manifest.read_text())
        if saved["inputs"] == record and all(sha((out / n).read_bytes()) == digest for n, digest in saved["files"].items()) and set(saved["files"]) == {f"emoji-{s}.eca" for s in SIZES}:
            return {"/System/Fonts/" + name: out / name for name in saved["files"]}
    except (OSError, ValueError, KeyError):
        pass
    if check:
        raise ValueError("missing/stale emoji atlases; run scripts/build_emoji.py")
    from PIL import Image
    out.mkdir(parents=True, exist_ok=True)
    HEADER.write_text(expected)
    files = {}
    # One SVG sheet, rasterised independently at each target size. All SVG
    # children remain in their own viewport; no invented or redrawn artwork.
    columns = 64
    rows = (len(images) + columns - 1) // columns
    sheet = ['<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">' % (columns*36, rows*36, columns*36, rows*36)]
    for cell, svg in enumerate(images.values()):
        svg = re.sub(r'<\?xml.*?\?>', '', svg)
        # IDs are document-wide even across nested SVG viewports.
        svg = re.sub(r'\bid="([^"]+)"', lambda m: 'id="e%d_%s"' % (cell, m[1]), svg)
        svg = re.sub(r'url\(#([^)]+)\)', lambda m: 'url(#e%d_%s)' % (cell, m[1]), svg)
        svg = re.sub(r'href="#([^"]+)"', lambda m: 'href="#e%d_%s"' % (cell, m[1]), svg)
        svg = re.sub(r'<svg\b', '<svg x="%d" y="%d" width="36" height="36"' % ((cell % columns)*36, (cell // columns)*36), svg, count=1)
        # Upstream has only a viewBox, but avoid duplicate dimensions.
        sheet.append(svg)
    sheet.append('</svg>')
    encoded = "".join(sheet).encode()
    for size in SIZES:
        png = subprocess.run(["rsvg-convert", "--width", str(columns*size), "--height", str(rows*size)], input=encoded, capture_output=True, check=True).stdout
        atlas = Image.open(io.BytesIO(png)).convert("RGBA")
        chunks = [rle(atlas.crop(((cell % columns)*size, (cell // columns)*size, (cell % columns+1)*size, (cell // columns+1)*size)).tobytes()) for cell in range(len(images))]
        offsets = [16 + (len(chunks)+1)*4]
        for chunk in chunks:
            offsets.append(offsets[-1] + len(chunk))
        data = struct.pack("<4sIII", b"ECA1", size, len(chunks), offsets[-1]) + struct.pack("<%dI" % len(offsets), *offsets) + b"".join(chunks)
        name = f"emoji-{size}.eca"
        (out / name).write_bytes(data)
        files[name] = sha(data)
    manifest.write_text(json.dumps({"inputs": record, "files": files}, indent=2, sort_keys=True) + "\n")
    return {"/System/Fonts/" + name: out / name for name in files}


def payloads():
    result = build()
    for name in ("LICENSE", "LICENSE-GRAPHICS", "UNICODE-LICENSE", "README.md", "UPSTREAM.json"):
        result["/System/Fonts/EMOJI-" + name] = SOURCE / name
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--check", action="store_true")
    p.add_argument("--index", action="store_true")
    p.add_argument("--output", type=Path, default=OUT)
    p.add_argument("--import-source", type=Path)
    args = p.parse_args()
    if args.import_source:
        import_source(args.import_source)
    elif args.index:
        verify()
        HEADER.write_text(index_text(svgs()))
    else:
        build(args.output, args.check)

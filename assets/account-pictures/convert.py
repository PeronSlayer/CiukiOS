"""fx-acctpics: convert the downloaded originals into the account picture catalogue.

Run once by hand when a picture is added or replaced; the image build only
copies the committed outputs (scripts/build_image.py account_picture_payloads).
Each download lives in its own directory <downloads>/<id>/source.img
(untrusted data: decoded by Pillow, never executed): the original file or
Wikimedia's standard rendition of it (sources.json source_kind/source_url),
and must match the SHA-256 recorded in sources.json. Steps, per picture:

1. EXIF orientation applied (ImageOps.exif_transpose), converted to RGB;
2. the square crop box of sources.json (left, top, side in source pixels);
3. Lanczos reduction to 96, 64, 48 and 32 px (Pillow Image.LANCZOS);
4. QOI 1.0 encoding (https://qoiformat.org/qoi-specification.pdf), 3
   channels, sRGB: <id>.qoi (96 px) and <id>.<size>.qoi.

usage: python3 -I convert.py <downloads> [--check]
--check verifies that the committed outputs equal a fresh conversion.
SPDX-License-Identifier: MIT
"""
import hashlib
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
SIZES = (96, 64, 48, 32)


def qoi_encode(rgb: bytes, side: int) -> bytes:
    """QOI 1.0 encoder (RGB, colorspace 0), the reference encoder's choices."""
    out = bytearray(b"qoif" + side.to_bytes(4, "big") + side.to_bytes(4, "big") + bytes((3, 0)))
    index = [(0, 0, 0, 0)] * 64
    prev = (0, 0, 0, 255)
    run = 0
    count = side * side
    for i in range(count):
        px = (rgb[3 * i], rgb[3 * i + 1], rgb[3 * i + 2], 255)
        if px == prev:
            run += 1
            if run == 62 or i == count - 1:
                out.append(0xC0 | (run - 1))
                run = 0
            continue
        if run:
            out.append(0xC0 | (run - 1))
            run = 0
        h = (px[0] * 3 + px[1] * 5 + px[2] * 7 + px[3] * 11) % 64
        if index[h] == px:
            out.append(h)
        else:
            index[h] = px
            dr = (px[0] - prev[0] + 128) % 256 - 128
            dg = (px[1] - prev[1] + 128) % 256 - 128
            db = (px[2] - prev[2] + 128) % 256 - 128
            drg, dbg = dr - dg, db - dg
            if -2 <= dr <= 1 and -2 <= dg <= 1 and -2 <= db <= 1:
                out.append(0x40 | (dr + 2) << 4 | (dg + 2) << 2 | (db + 2))
            elif -32 <= dg <= 31 and -8 <= drg <= 7 and -8 <= dbg <= 7:
                out += bytes((0x80 | (dg + 32), (drg + 8) << 4 | (dbg + 8)))
            else:
                out += bytes((0xFE, px[0], px[1], px[2]))
        prev = px
    out += bytes(7) + b"\x01"
    return bytes(out)


def qoi_decode(data: bytes):
    """(side, RGBA bytes) of a square QOI file; ValueError when invalid."""
    if len(data) < 22 or data[:4] != b"qoif" or data[-8:] != bytes(7) + b"\x01":
        raise ValueError("not a QOI file")
    w, h = int.from_bytes(data[4:8], "big"), int.from_bytes(data[8:12], "big")
    if w != h or not 1 <= w <= 256 or data[12] not in (3, 4) or data[13] > 1:
        raise ValueError("unsupported QOI header")
    index = [(0, 0, 0, 0)] * 64
    px = (0, 0, 0, 255)
    p, end, run = 14, len(data) - 8, 0
    out = bytearray()
    for _ in range(w * h):
        if run:
            run -= 1
        else:
            if p >= end:
                raise ValueError("truncated QOI stream")
            b = data[p]; p += 1
            r, g, bl, a = px
            if b == 0xFE:
                r, g, bl = data[p:p + 3]; p += 3
            elif b == 0xFF:
                r, g, bl, a = data[p:p + 4]; p += 4
            elif b >> 6 == 0:
                r, g, bl, a = index[b]
            elif b >> 6 == 1:
                r, g, bl = (r + (b >> 4 & 3) - 2) % 256, (g + (b >> 2 & 3) - 2) % 256, (bl + (b & 3) - 2) % 256
            elif b >> 6 == 2:
                b2 = data[p]; p += 1
                dg = (b & 63) - 32
                r, g, bl = (r + dg + (b2 >> 4) - 8) % 256, (g + dg) % 256, (bl + dg + (b2 & 15) - 8) % 256
            else:
                run = b & 63
            px = (r, g, bl, a)
            index[(r * 3 + g * 5 + bl * 7 + a * 11) % 64] = px
        out += bytes(px)
    if p != end or run:
        raise ValueError("QOI stream length mismatch")
    return w, bytes(out)


def convert(original: Path, crop):
    from PIL import Image, ImageOps
    with Image.open(original) as im:
        im = ImageOps.exif_transpose(im).convert("RGB")
        left, top, side = crop
        if left < 0 or top < 0 or left + side > im.width or top + side > im.height:
            raise ValueError(f"{original}: crop {crop} outside {im.size}")
        square = im.crop((left, top, left + side, top + side))
        return {size: qoi_encode(square.resize((size, size), Image.LANCZOS, reducing_gap=None).tobytes(), size) for size in SIZES}


def names(pid):
    return {96: f"{pid}.qoi", **{s: f"{pid}.{s}.qoi" for s in SIZES[1:]}}


def main(argv):
    downloads, check = Path(argv[1]), "--check" in argv
    manifest = json.loads((HERE / "sources.json").read_text())
    catalogue = HERE / "catalogue"
    catalogue.mkdir(exist_ok=True)
    for entry in manifest["pictures"]:
        pid = entry["id"]
        source = downloads / pid / "source.img"
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        if digest != entry["source_sha256"]:
            raise SystemExit(f"{pid}: source SHA-256 {digest} differs from sources.json")
        outputs = convert(source, entry["crop"])
        for size, data in outputs.items():
            path = catalogue / names(pid)[size]
            if check:
                if path.read_bytes() != data:
                    raise SystemExit(f"{path.name}: differs from a fresh conversion")
            else:
                path.write_bytes(data)
            entry.setdefault("outputs", {})[path.name] = hashlib.sha256(data).hexdigest()
    if not check:
        (HERE / "sources.json").write_text(json.dumps(manifest, indent=1, ensure_ascii=False) + "\n")
    print("account pictures:", len(manifest["pictures"]), "checked" if check else "converted")


if __name__ == "__main__":
    main(sys.argv)

"""fx-browser2: modern CSS in the real NetSurf host build, offline.

Each stage of docs/directives/fx-browser2-*.md adds one test class here.
Fixtures are small derived pages (no site bytes); the frame is the real
framebuffer capture of the host browser (NetSurf "ram" surface).
"""
import http.server
import json
import os
import re
import threading
import time
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib

from tests.host.netsurf.test_local import recipe

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


class Frame:
    def __init__(self, raw, width, height):
        self.width, self.height = width, height
        self.pixels = [p[0] & 0xffffff for p in struct.iter_unpack("<I", raw)]

    def at(self, x, y):
        return self.pixels[y * self.width + x]

    def box(self, color):
        """Bounding box (x0, y0, x1, y1), inclusive, of one colour."""
        xs, ys = [], []
        for i, p in enumerate(self.pixels):
            if p == color:
                xs.append(i % self.width)
                ys.append(i // self.width)
        if not xs:
            return None
        return min(xs), min(ys), max(xs), max(ys)

    def size(self, color):
        b = self.box(color)
        if b is None:
            return None
        return b[2] - b[0] + 1, b[3] - b[1] + 1

    def runs(self, color, y):
        """Horizontal runs [(x0, x1)] of a colour on row y."""
        out, start = [], None
        for x in range(self.width):
            hit = self.at(x, y) == color
            if hit and start is None:
                start = x
            if not hit and start is not None:
                out.append((start, x - 1))
                start = None
        if start is not None:
            out.append((start, self.width - 1))
        return out


def png(width, height, rgb):
    """A solid-colour RGB PNG (no imaging library needed)."""
    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xffffffff)
    row = b"\x00" + bytes(((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255)) * width
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(row * height)) + chunk(b"IEND", b""))


class Browser2Case(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        recipe().build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf-browser2"
        cls.out.mkdir(parents=True, exist_ok=True)

    def render(self, html, width=640, height=480, files=None, fragment="", scroll=0, wait=0, url=None, profile=None, env=None):
        with tempfile.TemporaryDirectory(dir=self.out) as directory:
            directory = Path(directory)
            page, capture = directory / "page.html", directory / "page.xrgb"
            page.write_text(html or "")
            for name, data in (files or {}).items():
                target = directory / name
                if isinstance(data, bytes):
                    target.write_bytes(data)
                else:
                    target.write_text(data)
            result = subprocess.run([
                self.base / "stage/Programs/netsurf", "-w", str(width), "-h", str(height),
                "-f", "ram", "--ciuki-resources=" + str(self.base / "stage/system/netsurf"),
                "--ciuki-profile=" + str(profile or directory / "profile"),
                "--ciuki-capture=" + str(capture), "--ciuki-capture-scroll=%d" % scroll, "--ciuki-capture-wait=%d" % wait,
                (url or page.as_uri()) + fragment
            ], capture_output=True, text=True, timeout=60, env={**os.environ, **(env or {})})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotIn("layout rejected", result.stderr)
            self.assertNotIn("NetSurf error page:", result.stderr)
            raw = capture.read_bytes()
            self.assertEqual(len(raw), width * height * 4)
            return Frame(raw, width, height), result.stderr

    def near(self, actual, expected, what, tolerance=1):
        self.assertIsNotNone(actual, what + ": not drawn")
        self.assertLessEqual(abs(actual - expected), tolerance,
                             f"{what}: {actual} != {expected}")


class CssMathTests(Browser2Case):
    """fx-browser2-cssmath: calc()/min()/max()/clamp() and logical shorthands."""

    def check(self, width, height):
        html = (HERE / "fixtures/browser2-cssmath.html").read_text()
        # A full-width reference bar gives the layout viewport width W
        # (the frame may carry a scrollbar).
        html += '<div id="z" style="background:#123456"></div>'
        frame, _ = self.render(html, width, height)
        w = frame.size(0x123456)[0]
        clamp = lambda lo, v, hi: max(lo, min(v, hi))
        near = self.near
        # CiukiOS lays out at 96 dpi (1 CSS px = 1 screen pixel, chrome.c);
        # relative units are compared with plain-length references.
        vw5, vw10, em2, vw4 = (frame.size(c)[i] for c, i in
                               ((0x400000, 0), (0x004000, 0), (0x000040, 1), (0x404000, 0)))
        near(frame.size(0xff0000)[0], min(w - 40, 300), "min(100% - 2*20px, 300px)")
        near(frame.size(0x00ff00)[0], w / 2 + 10, "calc(50% + 10px)")
        near(frame.size(0x0000ff)[0], 1 + clamp(10, vw5, 40), "padding clamp(10px, 5vw, 40px)")
        near(frame.size(0xffff00)[1], em2 + 4, "height calc(2em + 4px)")
        near(frame.size(0xff00ff)[0], max(20, vw10), "max(20px, 10vw)")
        near(frame.size(0x00ffff)[0], min(w / 2, 200) + 2, "nested min()/clamp()")
        near(frame.size(0x800000)[0], 77, "invalid length*length ignored")
        near(frame.size(0x008000)[0], 66, "division by zero ignored")
        near(frame.size(0x000080)[0], 120, "calc(var() * 10)")
        x0, _, x1, _ = frame.box(0x808000)
        near(x1 - x0 + 1, 100, "margin-inline width")
        near(x0, (w - 100) / 2, "margin-inline: auto centres")
        near(frame.size(0x800080)[0], 30, "padding-inline: 5px 15px")
        near(frame.size(0x800080)[1], 15, "padding-block: 2px 3px")
        # Upstream libcss cbbeaaf: vh is a hundredth of the height (it
        # used the width before).
        # fx-browser2-js round 3: the visible height (the toolkit's 16 px horizontal bar is outside the viewport) and one rounding
        # of the product, not ten times a unit rounded to whole pixels
        near(frame.size(0x008080)[1], round((height - 18) / 10), "10vh")
        page = min(w - 2 * clamp(20, vw4, 64), 900)
        x0, _, x1, _ = frame.box(0xc00000)
        near(x1 - x0 + 1, page, "page container min(100% - var()*2, 900px)")
        near(x0, (w - page) / 2, "page container centred")
        near(frame.size(0x00c000)[0], (w - 48) / 3, "calc((100% - 48px) / 3)")
        # font-size resolves in exact CSS pixels; one em is then rounded.
        fs = clamp(5, 1 + 1.5 * w / 100, 50)
        near(frame.size(0x0000c0)[0], 10 * int(fs + 0.5), "font-size clamp()", 10)
        near(frame.size(0xc0c000)[0], 117, "CALC(3 * 7px + 1in) folds to px")
        _, y0, _, _ = frame.box(0xc000c0)
        runs = frame.runs(0xc000c0, y0)
        self.assertEqual(len(runs), 2, runs)
        near(runs[1][0] - runs[0][1] - 1, 0.05 * w + 2, "flex column-gap calc(5% + 2px)")
        print(f"PASS cssmath at {width}x{height} (layout width {w})", flush=True)

    def test_math_functions_640(self):
        self.check(640, 480)

    def test_math_functions_1024(self):
        self.check(1024, 768)

    def test_parser_bounds(self):
        # Deep nesting and long expressions are rejected, not crashed on;
        # the earlier declaration stays (CSS Values 4 section 10.12).
        deep = "calc(" * 40 + "10px" + ")" * 40
        long = "calc(" + " + ".join(["1px"] * 200) + ")"
        html = ('<style>html,body{margin:0;background:#fff}div{height:10px}'
                f'#a{{background:#ff0000;width:33px;width:{deep}}}'
                f'#b{{background:#00ff00;width:44px;width:{long}}}'
                '#c{background:#0000ff;width:55px;width:calc(10px + )}'
                '#d{background:#ffff00;width:66px;width:calc(10px +5px)}'
                '#e{background:#ff00ff;width:77px;width:min()}'
                '#f{background:#00ffff;width:88px;width:clamp(1px, 2px)}'
                '</style><div id="a"></div><div id="b"></div><div id="c"></div>'
                '<div id="d"></div><div id="e"></div><div id="f"></div>')
        frame, _ = self.render(html)
        for color, value in ((0xff0000, 33), (0x00ff00, 44), (0x0000ff, 55),
                             (0xffff00, 66), (0xff00ff, 77), (0x00ffff, 88)):
            self.near(frame.size(color)[0], value, hex(color))
        print("PASS cssmath bounds and invalid grammar keep the earlier declaration", flush=True)


class GridTests(Browser2Case):
    """fx-browser2-grid: CSS Grid Layout 1 in the real NetSurf layout."""

    def test_grid_layout(self):
        html = (HERE / "fixtures/browser2-grid.html").read_text()
        frame, _ = self.render(html, 640, 480)
        near = self.near

        def box(color):
            b = frame.box(color)
            self.assertIsNotNone(b, hex(color) + " not drawn")
            return b[0], b[1], b[2] - b[0] + 1, b[3] - b[1] + 1

        # 1: 100px 1fr 2fr with 10px gutters in 420px
        for color, x, w in ((0xff0000, 0, 100), (0x00ff00, 110, 100), (0x0000ff, 220, 200)):
            bx, _, bw, _ = box(color)
            near(bx, x, f"s1 {color:06x} x")
            near(bw, w, f"s1 {color:06x} width")
        # 2: repeat(3, minmax(0, 1fr)), gap 6px 12px
        yx, yy, yw, _ = box(0xffff00)
        mx, my, mw, _ = box(0xff00ff)
        near(yw, 104, "s2 track width")
        near(mx, yx, "s2 fourth item wraps to column 1")
        near(my - yy, 16, "s2 row gap")
        # 3: repeat(auto-fit, minmax(min(100%, 100px), 1fr)) in 330px
        cx, _, cw, _ = box(0x00ffff)
        ox, _, ow, _ = box(0x800000)
        near(cw, 103, "s3 three auto-fit tracks")
        near(ox, 226, "s3 third track position", 2)
        # 4: grid-column: 1 / -1
        near(box(0x008000)[2], 100, "s4 one column")
        near(box(0x000080)[2], 200, "s4 1 / -1 spans the grid")
        # 5: grid-template-areas
        ax, ay, aw, _ = box(0x008080)
        bx, by, bw, _ = box(0x808000)
        px, py, pw, _ = box(0x800080)
        near(ax, 0, "s5 area a x"); near(aw, 50, "s5 area a width")
        near(px, 50, "s5 area b x"); near(pw, 70, "s5 area b width")
        near(py, ay, "s5 a and b share row 1")
        near(bx, 0, "s5 area c x"); near(bw, 120, "s5 area c spans both columns")
        near(by - ay, 10, "s5 area c in row 2")
        # 6: grid-auto-flow: column with calc() implicit columns
        r6 = box(0xc00000)
        g6 = box(0x00c000)
        near(r6[2], 100, "s6 implicit column width")
        near(g6[0], 220, "s6 third column")
        near(g6[1], r6[1], "s6 column flow keeps one row")
        # 7: auto row height and stretch
        b7 = box(0x0000c0)
        y7 = box(0xc0c000)
        near(b7[3], 30, "s7 fixed item height")
        near(y7[3], 30, "s7 auto height stretched to the row")
        near(y7[0], 40, "s7 second column")
        # 8: place-items: center
        sx, sy, _, _ = box(0xe0e0e0)
        ix, iy, iw, ih = box(0xc000c0)
        near(ix - sx, 40, "s8 justify center")
        near(iy - sy, 15, "s8 align center")
        # 9: explicit placement and auto placement around it
        e9 = box(0x00c0c0)
        a9 = box(0x400000)
        near(e9[0], 60, "s9 grid-column: 3")
        near(e9[1] - a9[1], 10, "s9 grid-row: 2")
        near(a9[0], 0, "s9 auto item takes the first free cell")
        # 10: inline-grid
        i10 = box(0x004000)
        near(i10[0], 30, "s10 inline-grid second track")
        near(i10[2], 35, "s10 inline-grid track width")
        print("PASS grid tracks, gutters, repeat, auto-fit, spans, areas, flow, stretch, "
              "alignment, placement, inline-grid", flush=True)

    def test_flex_justify_content_and_hidden(self):
        # NetSurf 3.11 flex ignored justify-content; HTML [hidden] was shown.
        html = ('<style>html,body{margin:0;background:#fff}'
                '.f{display:flex;width:300px;height:10px;margin-bottom:2px}.f div{width:50px;height:10px}'
                '#b{justify-content:space-between}#c{justify-content:center}#e{justify-content:flex-end}'
                '#v{justify-content:space-evenly}#a{justify-content:space-around}'
                '.x{background:#ff0000}.y{background:#00ff00}</style>'
                '<div class="f" id="b"><div class="x"></div><div class="y"></div></div>'
                '<div class="f" id="c"><div class="x"></div><div class="y"></div></div>'
                '<div class="f" id="e"><div class="x"></div><div class="y"></div></div>'
                '<div class="f" id="v"><div class="x"></div><div class="y"></div></div>'
                '<div class="f" id="a"><div class="x"></div><div class="y"></div></div>'
                '<div hidden style="height:30px;background:#0000ff"></div>')
        frame, _ = self.render(html)
        expected = {"space-between": (0, 250), "center": (100, 150), "flex-end": (200, 250),
                    "space-evenly": (66, 183), "space-around": (50, 200)}
        bands = []
        for y in range(5, 5 * 12, 12):	# one row per 10px bar + 2px margin
            red = frame.runs(0xff0000, y)
            green = frame.runs(0x00ff00, y)
            if red and green:
                bands.append((y, red[0][0], green[0][0]))
        self.assertEqual(len(bands), 5, bands)
        for (y, rx, gx), (name, (ex, eg)) in zip(bands, expected.items()):
            self.near(rx, ex, name + " first item")
            self.near(gx, eg, name + " second item")
        self.assertIsNone(frame.box(0x0000ff), "[hidden] element was rendered")
        print("PASS flex justify-content (5 values) and the HTML hidden attribute", flush=True)

    def test_grid_fallback_text(self):
        # Text items and an empty grid stay readable and bounded.
        html = ('<style>html,body{margin:0;background:#fff}'
                '#g{display:grid;grid-template-columns:repeat(2,1fr);width:300px;background:#00ff00}'
                '#e{display:grid;height:7px;background:#ff0000;width:9px}</style>'
                '<div id="g">one two three<p>four</p><span>five</span></div><div id="e"></div>')
        frame, log = self.render(html)
        self.assertIsNotNone(frame.box(0x00ff00))
        self.near(frame.size(0xff0000)[1], 7, "empty grid keeps its height")
        print("PASS grid with text items and empty grid", flush=True)


class ReplacedTests(Browser2Case):
    """fx-browser2-replaced: aspect-ratio, object-fit/-position, <picture>,
    srcset/sizes, inline SVG and flex cross-axis auto margins."""

    def test_replaced_elements(self):
        files = {"wide.png": png(40, 20, 0xff0000), "small.png": png(10, 10, 0x00ff00),
                 "big.png": png(10, 10, 0x0000ff), "fallback.png": png(10, 10, 0xffff00),
                 "webp-slot.png": png(10, 10, 0x00ffff), "avif.png": png(10, 10, 0x800000),
                 "tall.png": png(20, 40, 0x008000), "pct.png": png(20, 10, 0xc0c000)}
        html = (HERE / "fixtures/browser2-replaced.html").read_text()
        frame, log = self.render(html, 640, 900, files=files)
        near = self.near

        def box(color):
            b = frame.box(color)
            self.assertIsNotNone(b, hex(color) + " not drawn")
            return b[0], b[1], b[2] - b[0] + 1, b[3] - b[1] + 1
        # aspect-ratio on a block: 200px wide, 2 / 1
        near(box(0x123456)[3], 100, "aspect-ratio 2/1 height")
        # border-box: the ratio applies to the border box
        near(box(0x654321)[3], 50, "aspect-ratio with border-box")
        # object-fit contain: 40x20 into 100x100 -> 100x50 centred
        cx, cy, cw, ch = box(0xff0000)
        near(cw, 100, "contain width"); near(ch, 50, "contain height")
        fx, fy, _, _ = box(0xe0e0e0)
        near(cy - fy, 25, "contain centred vertically")
        # object-fit cover with object-position: 20x40 into 80x80 -> 80x160
        # clipped to the box; position bottom shows the lower part
        gx, gy, gw, gh = box(0x008000)
        near(gw, 80, "cover width"); near(gh, 80, "cover clipped to the box")
        # <picture>: avif source skipped, png source chosen
        self.assertIsNone(frame.box(0x800000), "unsupported AVIF source used")
        self.assertIsNone(frame.box(0xffff00), "img src used instead of <source>")
        self.assertIsNotNone(frame.box(0x00ffff), "<source type=image/png> not used")
        # srcset/sizes: a 50px slot takes the 100w candidate
        self.assertIsNotNone(frame.box(0x00ff00), "srcset 100w candidate not chosen")
        self.assertIsNone(frame.box(0x0000ff), "srcset chose the 400w candidate")
        # inline SVG with width/height attributes and with a viewBox only
        near(box(0xff00ff)[2], 30, "inline svg width"); near(box(0xff00ff)[3], 20, "inline svg height")
        near(box(0x00c0c0)[2], 60, "viewBox svg sized by CSS width")
        near(box(0x00c0c0)[3], 30, "viewBox svg height from its ratio")
        # aspect-ratio box makes a percentage height definite
        near(box(0xc0c000)[3], 80, "100% height inside an aspect-ratio box")
        # column flex child with margin-inline: auto is centred
        mx, _, mw, _ = box(0x4040c0)
        near(mx, (frame.size(0x0a0a0a)[0] - 100) / 2, "flex cross auto margins centre")
        print("PASS aspect-ratio, object-fit/position, picture, srcset, inline SVG, "
              "flex cross auto margins", flush=True)


class WebFontTests(Browser2Case):
    """fx-browser2-webfonts: @font-face faces fetched and used by layout."""

    def faces(self):
        """The repository's Liberation Mono as TTF and, when the host has
        Google's woff2_compress, as WOFF2 (made at test time)."""
        import shutil
        ttf = (ROOT / "assets/fonts/liberation/LiberationMono-Regular.ttf").read_bytes()
        out = {"mono.ttf": ttf}
        tool = shutil.which("woff2_compress")
        if tool:
            with tempfile.TemporaryDirectory(dir=self.out) as d:
                src = Path(d) / "mono.ttf"
                src.write_bytes(ttf)
                subprocess.run([tool, str(src)], check=True, capture_output=True)
                out["mono.woff2"] = (Path(d) / "mono.woff2").read_bytes()
        return out

    @staticmethod
    def woff1(ttf):
        """WOFF 1.0 (https://www.w3.org/TR/WOFF/) from an sfnt, tables zlib-compressed."""
        n = struct.unpack(">H", ttf[4:6])[0]
        entries = [struct.unpack(">4sIII", ttf[12 + 16 * i:28 + 16 * i]) for i in range(n)]
        entries.sort()
        offset = 44 + 20 * n
        directory, blobs, total = b"", b"", 12 + 16 * n
        for tag, checksum, off, length in entries:
            data = ttf[off:off + length]
            packed = zlib.compress(data, 9)
            if len(packed) >= length:
                packed = data
            directory += struct.pack(">4sIIII", tag, offset + len(blobs), len(packed), length, checksum)
            blobs += packed + b"\0" * (-len(packed) % 4)
            total += length + (-length % 4)
        header = struct.pack(">4sIIHHIHHIIIII", b"wOFF", struct.unpack(">I", ttf[:4])[0],
                             offset + len(blobs), n, 0, total, 1, 0, 0, 0, 0, 0, 0)
        return header + directory + blobs

    def widths(self, family_css, files):
        # Two runs of five glyphs: equal widths only in a monospace face.
        html = ("<style>html,body{margin:0;background:#fff}" + family_css +
                "p{margin:0;font-size:20px;line-height:24px}"
                "span{background:#ff0000;color:#ff0000}b{font-weight:normal;background:#00ff00;color:#00ff00}"
                "</style><p class=t><span>iiiii</span></p><p class=t><b>WWWWW</b></p>")
        frame, log = self.render(html, files=files)
        return frame.size(0xff0000)[0], frame.size(0x00ff00)[0]

    def test_fallback_without_face(self):
        narrow, wide = self.widths(".t{font-family:'Missing Face',sans-serif}", {})
        self.assertLess(narrow * 2, wide, "sans-serif fallback should be proportional")
        print("PASS a missing @font-face family falls back to the system face", flush=True)

    def test_truetype_face(self):
        files = self.faces()
        css = ("@font-face{font-family:'Test Mono';src:url(mono.ttf) format('truetype');"
               "font-weight:400;font-style:normal}.t{font-family:'Test Mono',sans-serif}")
        narrow, wide = self.widths(css, files)
        self.near(narrow, wide, "TrueType @font-face is monospace")
        print(f"PASS TrueType @font-face used (both runs {narrow}px)", flush=True)

    def test_woff2_face(self):
        files = self.faces()
        if "mono.woff2" not in files:
            self.skipTest("woff2_compress not installed")
        css = ("@font-face{font-family:Mono2;src:url(missing.woff2) format('woff2'),"
               "url(mono.woff2) format('woff2');unicode-range:U+0000-00FF;font-display:swap}"
               ".t{font-family:Mono2,sans-serif}")
        # A missing first source falls through to the next (CSS Fonts 4 4.3).
        narrow, wide = self.widths(css, files)
        self.near(narrow, wide, "second src used after a missing first src")
        css2 = css.replace("url(missing.woff2) format('woff2'),", "")
        narrow2, wide2 = self.widths(css2, files)
        self.near(narrow2, wide2, "WOFF2 @font-face (Brotli in FreeType) is monospace")
        print(f"PASS WOFF2 @font-face decoded and used, src fallback (runs {narrow2}px)", flush=True)

    def test_woff1_face(self):
        files = {"mono.woff": self.woff1(self.faces()["mono.ttf"])}
        css = ("@font-face{font-family:Mono1;src:url(mono.woff) format('woff')}"
               ".t{font-family:Mono1,sans-serif}")
        narrow, wide = self.widths(css, files)
        self.near(narrow, wide, "WOFF 1.0 @font-face (zlib tables) is monospace")
        print(f"PASS WOFF 1.0 @font-face decoded and used (runs {narrow}px)", flush=True)

    def test_unicode_range(self):
        # CSS Fonts 4 section 4.5: upper case from the monospace face, lower
        # case from the proportional one (U+20 goes with the first, as a text run's
        # trailing space is measured too); a face never serves outside its range.
        liberation = ROOT / "assets/fonts/liberation"
        files = {"mono.ttf": self.faces()["mono.ttf"],
                 "sans.ttf": (liberation / "LiberationSans-Regular.ttf").read_bytes()}
        css = ("@font-face{font-family:Rng;src:url(mono.ttf);unicode-range:U+20,U+41-5A}"
               "@font-face{font-family:Rng;src:url(sans.ttf);unicode-range:U+0061-007A, u+30-39}"
               ".t{font-family:Rng,serif}")
        lower, upper = self.widths(css, files)
        reference, _ = self.widths("@font-face{font-family:Ref;src:url(mono.ttf)}.t{font-family:Ref}", files)
        self.near(upper, reference, "WWWWW from the monospace face of the range")
        self.assertLess(lower * 2, reference, "iiiii must come from the proportional face")
        # Without ranges the first face serves everything.
        css2 = css.replace(";unicode-range:U+20,U+41-5A", "").replace(";unicode-range:U+0061-007A, u+30-39", "")
        lower2, upper2 = self.widths(css2, files)
        self.near(lower2, reference, "no unicode-range: the first face serves lower case too")
        print(f"PASS unicode-range selection per code point ({lower}px / {upper}px)", flush=True)

    def test_symbol_fallback(self):
        # U+2197 is in neither Liberation Mono nor the page's face: the
        # system fallback (DejaVu Sans) draws it, not the .notdef box.
        files = self.faces()
        html = ("<style>html,body{margin:0;background:#fff}@font-face{font-family:Test Mono;"
                "src:url(mono.ttf)}p{margin:0;font:60px/70px 'Test Mono';color:#ff0000}</style>"
                "<p>\u2197</p>")
        frame, _ = self.render(html, files=files)
        box = frame.box(0xff0000)
        self.assertIsNotNone(box, "U+2197 drawn")
        x0, y0, x1, y1 = box
        cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
        # the arrow's shaft crosses the middle of its box; a .notdef rectangle is empty there
        centre = sum(frame.at(x, y) == 0xff0000 for x in range(cx - 2, cx + 3) for y in range(cy - 2, cy + 3))
        self.assertGreater(centre, 3, "an arrow glyph, not the .notdef box")
        print("PASS U+2197 falls back to the system face", flush=True)


class EffectsUnitTests(unittest.TestCase):
    """The raster effects of the framebuffer plotter, under ASan and UBSan."""

    def test_effects(self):
        out = ROOT / "build/host/netsurf-browser2"
        out.mkdir(parents=True, exist_ok=True)
        binary = out / "effects-test"
        subprocess.run([
            "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I" + str(ROOT),
            str(HERE / "effects_test.c"), str(ROOT / "sdk/netsurf/port/effects.c"), "-lm", "-o", str(binary)
        ], check=True)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="halt_on_error=1"))
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


class VisualTests(Browser2Case):
    """fx-browser2-visual: radius, shadow, transform, opacity, filter, display, balance."""

    def page(self, body, css="", width=320, height=240, scroll=0):
        html = ("<style>html,body{margin:0;background:#fff}" + css + "</style>" + body)
        return self.render(html, width, height, scroll=scroll)[0]

    def test_border_radius(self):
        f = self.page('<div id=a></div>', "#a{width:60px;height:60px;background:#ff0000;border-radius:20px}")
        self.assertEqual(f.at(30, 30), 0xff0000)
        self.assertEqual(f.at(1, 1), 0xffffff, "the corner is cut")
        self.assertEqual(f.at(58, 1), 0xffffff)
        self.assertEqual(f.at(1, 58), 0xffffff)
        self.assertEqual(f.at(58, 58), 0xffffff)
        self.assertEqual(f.at(30, 1), 0xff0000, "the straight edge stays")
        print("PASS border-radius clips the background corners", flush=True)

    def test_radius_clips_overflow(self):
        f = self.page('<div id=a><div id=b></div></div>',
                      "#a{width:60px;height:60px;border-radius:30px;overflow:hidden;background:#00ff00}"
                      "#b{width:60px;height:60px;background:#0000ff}")
        self.assertEqual(f.at(30, 30), 0x0000ff)
        self.assertEqual(f.at(2, 2), 0xffffff, "the child is clipped to the circle")
        print("PASS overflow:hidden clips children to the rounded box", flush=True)

    def test_box_shadow(self):
        f = self.page('<div id=a></div>', "#a{margin:40px;width:60px;height:60px;background:#00ff00;box-shadow:10px 10px 0 #ff0000}")
        self.assertEqual(f.at(100 + 5, 100 + 5), 0xff0000, "hard shadow right and below")
        self.assertEqual(f.at(60, 60), 0x00ff00, "the box on top of its shadow")
        self.assertEqual(f.at(45, 45), 0x00ff00)
        self.assertEqual(f.at(35, 35), 0xffffff, "nothing at the top left")
        g = self.page('<div id=a></div>', "#a{margin:40px;width:60px;height:60px;background:#00ff00;box-shadow:0 0 16px #000000}")
        edge = g.at(105, 70)
        self.assertTrue(0x20 < (edge & 0xff) < 0xf8, "blurred shadow fades out: %06x" % edge)
        self.assertEqual(g.at(150, 70), 0xffffff)
        print("PASS box-shadow: hard offset and blurred", flush=True)

    def test_opacity(self):
        f = self.page('<div id=a></div>', "#a{width:40px;height:40px;background:#ff0000;opacity:.5}")
        r, g, b = (f.at(20, 20) >> 16) & 255, (f.at(20, 20) >> 8) & 255, f.at(20, 20) & 255
        self.assertTrue(abs(r - 255) < 3 and abs(g - 128) < 4 and abs(b - 128) < 4, (r, g, b))
        print("PASS opacity composes the group", flush=True)

    def test_transform(self):
        f = self.page('<div id=a></div>', "#a{width:40px;height:40px;background:#0000ff;transform:translate(50px,30px)}")
        self.assertEqual(f.at(70, 50), 0x0000ff)
        self.assertEqual(f.at(20, 20), 0xffffff, "the box is not where the layout put it")
        s = self.page('<div id=a></div>', "#a{margin:30px;width:40px;height:40px;background:#0000ff;transform:scale(2);transform-origin:0 0}")
        self.assertEqual(s.at(30 + 70, 30 + 70), 0x0000ff, "scaled box covers 80px")
        self.assertEqual(s.at(30 + 90, 30 + 90), 0xffffff)
        r = self.page('<div id=a></div>', "#a{margin:60px;width:80px;height:20px;background:#0000ff;transform:rotate(90deg)}")
        self.assertEqual(r.at(100, 40), 0x0000ff, "rotated to a vertical bar, above its layout box")
        self.assertEqual(r.size(0x0000ff)[1], 80)
        self.assertEqual(r.at(100 + 35, 60 + 10), 0xffffff)
        print("PASS translate, scale and rotate transforms", flush=True)

    def test_filter(self):
        f = self.page('<div id=a></div>', "#a{width:40px;height:40px;background:#ff0000;filter:grayscale(1)}")
        px = f.at(20, 20)
        r, g, b = (px >> 16) & 255, (px >> 8) & 255, px & 255
        self.assertTrue(abs(r - g) < 4 and abs(g - b) < 4 and 45 < r < 70, (r, g, b))
        print("PASS filter: grayscale()", flush=True)

    def test_display_contents(self):
        f = self.page('<div id=w style="display:flex"><div id=c style="display:contents;background:#ff0000;border:5px solid #000000">'
                      '<i style="display:block;width:30px;height:30px;background:#00ff00"></i>'
                      '<i style="display:block;width:30px;height:30px;background:#0000ff"></i></div></div>')
        g, b = f.box(0x00ff00), f.box(0x0000ff)
        self.assertIsNotNone(g); self.assertIsNotNone(b)
        self.assertEqual(g[1], b[1], "both children are flex items of #w, in one row")
        self.assertIsNone(f.box(0xff0000), "the element itself makes no box")
        print("PASS display: contents", flush=True)

    def test_text_wrap_balance(self):
        base = ("<style>html,body{margin:0;background:#fff}#a{width:300px;font:20px/24px sans-serif}"
                "#a b{font-weight:normal;background:#ff0000;color:#ff0000}%s</style>"
                "<p id=a style='margin:0'><b>aa bb cc dd ee ff gg hh ii jj kk ll mm nn oo pp qq rr ss</b></p>")
        plain = self.render(base % "", 320, 200)[0]
        balanced = self.render(base % "#a{text-wrap:balance}", 320, 200)[0]
        def widths(fr):
            rows = {}
            for y in range(200):
                runs = fr.runs(0xff0000, y)
                if runs:
                    rows[y] = (min(r[0] for r in runs), max(r[1] for r in runs))
            first = min(rows)
            return sorted({v for y, v in rows.items()}), len({y // 24 for y in rows})
        wp, np_ = widths(plain)
        wb, nb = widths(balanced)
        self.assertEqual(np_, nb, "the line count does not change")
        if np_ > 1:
            self.assertLessEqual(max(b - a for a, b in wb) , max(b - a for a, b in wp) + 1)
        print(f"PASS text-wrap: balance keeps {nb} lines, widest {max(b - a for a, b in wb)}px "
              f"(was {max(b - a for a, b in wp)}px)", flush=True)

    def test_letter_spacing(self):
        # CSS Text 3 8.2: every character is followed by the spacing, negative included
        def width(css):
            html = ("<style>html,body{margin:0;background:#fff}p{margin:0;font:20px/24px 'Liberation Mono';"
                    "background:#ff0000;color:#ff0000;display:inline-block;" + css + "}</style><p>iiiii</p>")
            return self.render(html, 320, 100)[0].size(0xff0000)[0]
        plain, wide, tight = width(""), width("letter-spacing:4px"), width("letter-spacing:-.1em")
        self.assertEqual(wide - plain, 20, (plain, wide))
        self.assertEqual(plain - tight, 10, (plain, tight))
        print(f"PASS letter-spacing widens by 4px and narrows by .1em per character ({plain} -> {wide}, {tight})", flush=True)

    def test_sticky_static(self):
        # not scrolled: a sticky box is where the layout put it
        f = self.page('<div id=h style="position:sticky;top:0;height:20px;background:#ff0000"></div>'
                      '<div style="height:600px;background:#eeeeee"></div>')
        self.assertEqual(f.at(10, 5), 0xff0000)
        # scrolled 500 px down: the header stays at the top, on top of
        # the page, and a box lower in the document is not drawn there
        g = self.page('<div id=h style="position:sticky;top:0;height:20px;background:#ff0000"></div>'
                      '<div style="height:500px;background:#eeeeee"></div>'
                      '<div id=t style="height:400px;background:#00ff00"></div>', scroll=500)
        self.assertEqual(g.at(10, 5), 0xff0000, "the sticky header is at the top of the scrolled view")
        self.assertEqual(g.at(10, 100), 0x00ff00, "the target is in view")
        self.assertEqual(g.at(10, 21), 0x00ff00, "the page is not drawn over the header")
        self.assertEqual(g.box(0xff0000)[1], 0)
        self.assertEqual(g.size(0xff0000)[1], 20)
        # a sticky box stops at the end of its containing block
        h = self.page('<div style="height:500px"><div id=h style="position:sticky;top:10px;height:20px;background:#ff0000"></div></div>'
                      '<div id=t style="height:400px;background:#00ff00"></div>', scroll=520)
        self.assertIsNone(h.box(0xff0000), "pushed out with its containing block")
        print("PASS position: sticky unscrolled, stuck, and bounded by its container", flush=True)


class QuickJsHostTests(unittest.TestCase):
    """The Duktape API over QuickJS-ng, on the host and on the i686 target's code generation."""

    SOURCES = ("quickjs.c", "libregexp.c", "libunicode.c", "dtoa.c")
    DEFINES = ["-D_GNU_SOURCE", '-DCONFIG_VERSION="0.18.0"', "-Dalloca=__builtin_alloca", "-DNO_TM_GMTOFF", "-w"]

    def build(self, name, flags, extra=()):
        out = ROOT / "build/host/netsurf-browser2" / name
        out.mkdir(parents=True, exist_ok=True)
        q = ROOT / "third_party/quickjs-ng"
        objs = []
        for src in self.SOURCES:
            obj = out / (src[:-2] + ".o")
            subprocess.run(["clang", "-std=gnu17", *flags, *self.DEFINES, "-I" + str(q), "-c", str(q / src), "-o", str(obj)],
                           check=True)
            objs.append(str(obj))
        binary = out / "duk_qjs_test"
        subprocess.run(["clang", "-std=c17", *flags, *extra, "-Wall", "-Wextra", "-I" + str(ROOT), "-I" + str(q),
                        str(HERE / "duk_qjs_test.c"), str(ROOT / "sdk/netsurf/port/duk_qjs.c"), *objs, "-lm",
                        "-o", str(binary)], check=True)
        return binary

    def test_host_sanitized(self):
        binary = self.build("qjs-host", ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"],
                            ["-fsanitize=address,undefined"])
        result = subprocess.run([binary], capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="halt_on_error=1"))
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_i686_x87(self):
        """The target has no SSE (-mno-sse -mno-sse2): doubles go through the x87 unit. NaN boxing
        (JS_NAN_BOXING on 32-bit) keeps values in 64-bit integers, numbers follow IEEE doubles."""
        probe = ROOT / "build/host/netsurf-browser2/m32-probe"
        probe.parent.mkdir(parents=True, exist_ok=True)
        src = probe.with_suffix(".c")
        src.write_text("int main(void){return 0;}\n")
        if subprocess.run(["clang", "-m32", str(src), "-o", str(probe)], capture_output=True).returncode:
            self.skipTest("no 32-bit C library for clang -m32 on this host")
        # The SDK's time_t is 64-bit (newlib 4.5, checked with ciuki-cc); glibc's -m32 default is 32-bit
        # and makes Date's local-time offset wrong before 1901 (test262 Date subclassing), so match the target.
        flags = ["-m32", "-O2", "-march=pentiumpro", "-mno-sse", "-mno-sse2", "-mno-mmx", "-fno-strict-aliasing",
                 "-D_FILE_OFFSET_BITS=64", "-D_TIME_BITS=64", "-g"]
        binary = self.build("qjs-i686", flags)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=120)
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


class FlexFixTests(Browser2Case):
    """fx-browser2-js round 3 (patch 0046, 0048): the layout and paint rules that the SSIM replay against Firefox showed to
    differ.  Every page reports its measurements through console.error("FXT:name=value")."""

    UNITS = """<!doctype html><html><body style="margin:0"><div id=a style="width:7vw;height:10px"></div>
<div id=b style="height:10vh"></div><div id=c style="padding-top:10.7px;margin-top:5.5px;height:20.6px"></div>
<div id=d style="width:100.6px;height:7px"></div>
<script>setTimeout(function () {
  function r(i) { return document.getElementById(i).getBoundingClientRect(); }
  console.error("FXT:vw=" + r("a").width + ":" + innerWidth + ":" + (innerWidth - document.documentElement.clientWidth));
  console.error("FXT:vh=" + r("b").height + ":" + innerHeight);
  console.error("FXT:round=" + r("c").top + ":" + r("c").height + ":" + r("d").width);
  console.error("FXT:mq=" + matchMedia("(min-width:" + (innerWidth - 5) + "px)").matches + ":" + matchMedia("(min-width:" + (innerWidth - 17) + "px)").matches + ":" + matchMedia("(max-width:" + (innerWidth - 19) + "px)").matches);
}, 300);</script></body></html>"""

    def test_viewport_units_media_queries_and_rounding(self):
        """vw and the width of media queries include the always-drawn vertical scroll bar (CSS Values 4: scroll bars are assumed
        absent), vh is the visible height, a unit is not rounded to a whole pixel before it multiplies (7vw of 640 px is
        45 px, not 7 x 6 = 42; 10vh of 462 px is 46, not 50), and positions are rounded to the nearest pixel once, at the
        edges of a box, not length by length."""
        _, log = self.render(self.UNITS, 640, 480, wait=500)
        self.assertNotIn("Uncaught error in JS", log)
        vw = re.search(r"FXT:vw=([\d.]+):(\d+):(\d+)", log)
        self.assertIsNotNone(vw, log)
        self.assertEqual((int(vw[2]), int(vw[3])), (640, 16))
        self.assertEqual(float(vw[1]), 45.0)	# 7 x 640 / 100 = 44.8, rounded once
        vh = re.search(r"FXT:vh=([\d.]+):(\d+)", log)
        self.assertEqual((float(vh[1]), int(vh[2])), (round(int(vh[2]) * 0.1), 464))
        rd = re.search(r"FXT:round=([\d.]+):([\d.]+):([\d.]+)", log)
        # layout is in 1/64 px and rounded once, at the edges (fx-browser2-js round 4): the block follows a (10 px) and b (46.2 px)
        # and its margin of 5.5: top 61.7 -> 62; its padding box is 10.7 + 20.6 = 31.3 high, so its bottom edge 93.0 -> 93 and the
        # height is 31 (summing the rounded lengths gave 11 + 21 = 32); 100.6 -> 101
        self.assertEqual((float(rd[1]), float(rd[2]), float(rd[3])), (62.0, 31.0, 101.0))
        self.assertIn("FXT:mq=true:true:false", log)
        print("PASS viewport units and media queries include the scroll bar, lengths round once", flush=True)

    FLEX = """<!doctype html><html><head><style>body{margin:0;font:14px monospace}
.f{display:inline-flex;gap:7px;background:#ccc}.d{width:8px;height:8px;background:#f00;flex:none}
.col{display:flex;flex-direction:column;width:200px;background:#eee}.col>.grow{flex:1;background:#cfc}.fill{height:50px;background:#9c9}
.t{display:inline-block}</style></head><body>
<span class=f id=s><span class=d></span>in uso</span><br><span class=t id=t>in uso</span>
<div class=col id=col><div class=grow id=grow><div class=fill></div></div></div>
<script>setTimeout(function () {
  function r(i) { return document.getElementById(i).getBoundingClientRect(); }
  console.error("FXT:status=" + r("s").width + ":" + r("s").height + ":" + r("t").width + ":" + r("t").height);
  console.error("FXT:col=" + r("col").height + ":" + r("grow").height);
}, 300);</script></body></html>"""

    def test_flex_item_width_and_percentage_basis(self):
        """css-flexbox-1: an item with a definite width (flex: none) counts in the max-content width of an inline-flex container
        (a dot of 8 px, a 7 px gap and the text: the container was 8 px too narrow and the text wrapped), and `flex: 1`
        (basis 0%) in a column of indefinite height is its content, not zero."""
        _, log = self.render(self.FLEX, 400, 300, wait=500)
        self.assertNotIn("Uncaught error in JS", log)
        st = re.search(r"FXT:status=([\d.]+):([\d.]+):([\d.]+):([\d.]+)", log)
        self.assertIsNotNone(st, log)
        self.assertEqual(float(st[1]), 8 + 7 + float(st[3]), log)
        self.assertEqual(float(st[2]), float(st[4]), "one line, as the text alone")
        col = re.search(r"FXT:col=([\d.]+):([\d.]+)", log)
        self.assertEqual((float(col[1]), float(col[2])), (50.0, 50.0))
        print("PASS inline-flex with a fixed-width item, flex: 1 in an auto-height column", flush=True)

    def test_minimum_font_size_and_linear_advance(self):
        """The default minimum font size is gone (8.5 pt turned the site's 11 px labels into 11.3 px), and the face is
        measured with its unhinted linear advances: ten digits at 11 px are half of the same ten at 22 px within a pixel
        (a hinted advance rounded to whole pixels gives 7/14 px per digit and 66 vs 154)."""
        html = ('<body style="margin:0;font-family:monospace"><span id=a style="display:inline-block;font-size:11px">0000000000</span><br>'
                '<span id=b style="display:inline-block;font-size:22px">0000000000</span><script>setTimeout(function(){'
                'console.error("FXT:font=" + document.getElementById("a").getBoundingClientRect().width + ":" + '
                'document.getElementById("b").getBoundingClientRect().width);}, 300);</script></body>')
        _, log = self.render(html, 400, 200, wait=500)
        m = re.search(r"FXT:font=([\d.]+):([\d.]+)", log)
        self.assertIsNotNone(m, log)
        a, b = float(m[1]), float(m[2])
        self.assertLessEqual(abs(b - 2 * a), 1.0, (a, b))
        self.assertLessEqual(a, 67.0, "11 px (6.6 px per digit), not clamped to 11.3 px (68): %s" % a)
        print("PASS no minimum font size, linear advances (%g, %g)" % (a, b), flush=True)

    def test_descenders_are_not_clipped_by_a_tight_line_height(self):
        """CSS 2.1 10.8.1: glyphs hang out of a line box shorter than the font's content area; they were clipped at the bottom of
        the block (the tail of g and p of the site's 1.05 headings)."""
        html = ('<body style="margin:0;background:#fff"><div style="font:60px monospace;line-height:30px;color:#000;height:30px">gggg</div>'
                '<div style="height:80px"></div></body>')
        frame, _ = self.render(html, 400, 200, wait=200)
        below = sum(1 for y in range(31, 50) for x in range(0, 380) if frame.at(x, y) != 0xffffff)
        self.assertGreater(below, 150, "the descenders below the 30 px block must be drawn (%d dark pixels)" % below)
        print("PASS descenders are drawn below a tight line box (%d pixels)" % below, flush=True)

    def test_svg_image_is_drawn_once(self):
        """An SVG image is parsed again for every size NetSurf reformats it to; the shapes of the earlier parse stayed and were drawn under
        the new ones (the partner logos showed twice, at two scales).  A 10 x 10 red square of a 100 x 40 viewBox shown at height
        20 is 5 x 5 pixels."""
        svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 40"><rect x="0" y="0" width="10" height="10" fill="#f00"/></svg>')
        html = '<body style="margin:0;background:#fff"><img src="sq.svg" style="height:20px;width:auto"></body>'
        frame, _ = self.render(html, 300, 100, files={"sq.svg": svg}, wait=200)
        red = sum(1 for y in range(0, 60) for x in range(0, 280) if frame.at(x, y) in (0xff0000, 0xff0101, 0xff0202))
        near = sum(1 for y in range(0, 60) for x in range(0, 280) if (frame.at(x, y) >> 16) > 200 and (frame.at(x, y) & 0xffff) < 0x6060)
        self.assertGreater(near, 10, "the square is drawn")
        self.assertLess(near, 45, "drawn once at 5 x 5 (about 25 pixels), not again at the other scale: %d" % near)
        print("PASS svg shapes are not drawn twice (%d reddish pixels)" % near, flush=True)

    def test_scaled_bitmap_is_smooth(self):
        """A bitmap shown smaller than itself is averaged (area weights) instead of sampled by nearest neighbour: a 1-pixel black and white
        checkerboard shown at half size is grey, where nearest stepping gives pure black and white."""
        def checker(size):
            rows = b"".join(b"\x00" + bytes(((255, 255, 255) if (x + y) % 2 else (0, 0, 0))[c] for x in range(size) for c in range(3)) for y in range(size))
            def chunk(kind, data):
                body = kind + data
                return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xffffffff)
            return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
        html = '<body style="margin:0;background:#fff"><img src="c.png" width="32" height="32"></body>'
        frame, _ = self.render(html, 200, 100, files={"c.png": checker(64)}, wait=200)
        greys = sum(1 for y in range(4, 28) for x in range(4, 28) if 90 <= (frame.at(x, y) & 0xff) <= 165)
        pure = sum(1 for y in range(4, 28) for x in range(4, 28) if (frame.at(x, y) & 0xff) in (0, 255))
        self.assertGreater(greys, pure * 4, "grey %d, pure %d" % (greys, pure))
        print("PASS a downscaled bitmap is averaged (%d grey, %d pure pixels)" % (greys, pure), flush=True)


class JsStorageHostTests(unittest.TestCase):
    """js_storage.c (the localStorage files) as a plain C program, with the address sanitizer."""

    def test_files(self):
        out = ROOT / "build/host/netsurf-browser2/js-storage"
        out.mkdir(parents=True, exist_ok=True)
        binary = out / "js_storage_test"
        subprocess.run(["clang", "-std=gnu17", "-O1", "-g", "-fsanitize=address,undefined", "-Wall", "-Wextra", "-I" + str(ROOT),
                        str(HERE / "js_storage_test.c"), str(ROOT / "sdk/netsurf/port/js_storage.c"), "-o", str(binary)], check=True)
        with tempfile.TemporaryDirectory(dir=out) as profile:
            result = subprocess.run([binary, profile], capture_output=True, text=True, timeout=60)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(sorted(p.suffix for p in (Path(profile) / "LocalStorage").iterdir() if p.suffix == ".tmp"), [])


class Test262Tests(unittest.TestCase):
    """test262 slices on the vendored engine through test262_runner.c, on the host and with the i686 x87 flags.

    The checkout is not tracked: `git clone --depth 1 --filter=blob:none --sparse https://github.com/tc39/test262
    build/external/test262-src/t262` (commit recorded in docs/validation/fx-browser2-js.md) with the sparse paths
    of test262-slices.txt plus `harness`. Skipped when absent. The expected failures are engine features
    QuickJS-ng 0.18.0 does not implement (decorators, accessor keyword, proper tail calls, Promise.allKeyed)."""

    T262 = ROOT / "build/external/test262-src/t262"
    OUT = ROOT / "build/host/netsurf-browser2/t262"

    def runner(self, name, flags):
        out = self.OUT / name
        out.mkdir(parents=True, exist_ok=True)
        q = ROOT / "third_party/quickjs-ng"
        objs = []
        for src in QuickJsHostTests.SOURCES:
            obj = out / (src[:-2] + ".o")
            subprocess.run(["clang", "-std=gnu17", *flags, *QuickJsHostTests.DEFINES, "-I" + str(q), "-c", str(q / src), "-o", str(obj)], check=True)
            objs.append(str(obj))
        binary = out / "test262_runner"
        subprocess.run(["clang", "-std=gnu17", *flags, "-Wall", "-Wextra", "-I" + str(q), str(HERE / "test262_runner.c"), *objs,
                        "-lm", "-o", str(binary)], check=True)
        return binary

    def run_slices(self, binary, name):
        slices = [l.strip() for l in (HERE / "test262-slices.txt").read_text().split() if l.strip()]
        fails = self.OUT / (name + "-fails.tsv")
        result = subprocess.run(["python3", "-I", str(HERE / "test262_driver.py"), "--runner", str(binary), "--test262", str(self.T262),
                                 "--out", str(fails), *slices], capture_output=True, text=True, timeout=1800)
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        got = sorted("\t".join(l.split("\t")[:2]) for l in fails.read_text().splitlines() if l)
        want = sorted(l for l in (HERE / "test262-expected-failures.tsv").read_text().splitlines() if l and not l.startswith("#"))
        self.assertEqual(sorted(set(got) - set(want)), [], "test262 regressions")
        self.assertEqual(sorted(set(want) - set(got)), [], "expected failures that now pass: update test262-expected-failures.tsv")

    def setUp(self):
        if not (self.T262 / "harness/assert.js").exists():
            self.skipTest("test262 is not checked out (see the class docstring)")

    def test_host(self):
        self.run_slices(self.runner("host", ["-O2", "-g"]), "host")

    def test_i686_x87(self):
        probe = self.OUT / "m32-probe"
        self.OUT.mkdir(parents=True, exist_ok=True)
        (self.OUT / "m32-probe.c").write_text("int main(void){return 0;}\n")
        if subprocess.run(["clang", "-m32", str(self.OUT / "m32-probe.c"), "-o", str(probe)], capture_output=True).returncode:
            self.skipTest("no 32-bit C library for clang -m32 on this host")
        flags = ["-m32", "-O2", "-march=pentiumpro", "-mno-sse", "-mno-sse2", "-mno-mmx", "-fno-strict-aliasing",
                 "-D_FILE_OFFSET_BITS=64", "-D_TIME_BITS=64", "-g"]
        self.run_slices(self.runner("i686", flags), "i686")


class JsTests(Browser2Case):
    """fx-browser2-js: QuickJS-ng behind NetSurf's generated DOM bindings."""

    PAGE = """<!doctype html><html><body style="margin:0"><div id=box style="width:200px;height:50px"></div>
<p id=host data-foo-bar="v1" class="a b"><span id=kid>k</span></p>
<script>
var results = [];
function pass(i) { console.error("JSTEST:" + i); }
function check(i, f) { try { if (f()) pass(i); } catch (e) { } }
check(1, () => { const o = {a: {b: 5}}; return o?.a?.b === 5 && o.x?.y === undefined && (null ?? "d") === "d"; });
check(2, () => { let x = null; x ??= 3; let y = 0; y ||= 4; return x === 3 && y === 4; });
check(3, () => { class A { #p = 2; static s = 3; get p() { return this.#p; } } return new A().p + A.s === 5; });
check(4, () => [1, 2, 3].at(-1) === 3 && "abc".at(-1) === "c" && Object.hasOwn({k: 1}, "k"));
check(5, () => matchMedia("(max-width: 900px)").matches === true && matchMedia("(min-width: 900px)").matches === false);
check(6, () => matchMedia("(prefers-reduced-motion: reduce)").matches && matchMedia("screen and (min-width: 100px) and (max-width: 700px)").matches);
/* geometry needs the layout, which follows the parse: ask once it exists */
setTimeout(() => {
  check(7, () => { const r = document.getElementById("box").getBoundingClientRect(); return r.width === 200 && r.height === 50 && r.left === 0 && r.top === 0 && r.right === 200; });
  check(22, () => document.elementFromPoint(5, 5) === document.getElementById("box"));
}, 0);
check(8, () => innerWidth > 100 && innerHeight > 100 && scrollY === 0);
check(9, () => { const h = document.getElementById("host"); return h.dataset.fooBar === "v1" && (h.dataset.newKey = "n", h.getAttribute("data-new-key") === "n") && "fooBar" in h.dataset; });
check(10, () => { const h = document.getElementById("host"); return h.toggleAttribute("hidden") === true && h.hasAttribute("hidden") && h.toggleAttribute("hidden") === false && !h.hasAttribute("hidden"); });
check(11, () => { const h = document.createElement("div"); h.replaceChildren("x", document.createElement("b")); return h.childNodes.length === 2 && h.lastChild.nodeName === "B"; });
check(12, () => document.getElementById("kid").closest("p").id === "host" && document.getElementById("kid").matches("p > span"));
check(13, () => { localStorage.setItem("k", "v"); return localStorage.getItem("k") === "v" && localStorage.k === "v" && localStorage.length === 1 && sessionStorage.getItem("k") === null; });
check(14, () => /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/.test(crypto.randomUUID()) && crypto.randomUUID() !== crypto.randomUUID());
check(15, () => { const a = new Uint32Array(4); crypto.getRandomValues(a); return a.some(v => v !== 0); });
check(16, () => { const c = structuredClone({a: [1, {b: 2}], d: new Date(0)}); return c.a[1].b === 2 && c.d.getTime() === 0; });
check(17, () => new TextEncoder().encode("h\\u00e9\\u20ac").length === 6 && new TextDecoder().decode(new Uint8Array([104, 195, 169])) === "h\\u00e9");
check(18, () => { const c = new AbortController(); let n = 0; c.signal.addEventListener("abort", () => n++); c.abort(); return c.signal.aborted && n === 1; });
check(19, () => typeof IntersectionObserver === "function" && typeof ResizeObserver === "function" && typeof new IntersectionObserver(() => {}).observe === "function");
check(20, () => { const e = new CustomEvent("x", {detail: 7}); let got = 0; document.addEventListener("x", ev => got = ev.detail); document.dispatchEvent(e); return got === 7; });
check(21, () => document.readyState === "loading" || document.readyState === "interactive");
check(23, () => { const s = String(BigInt(2) ** 70n); const m = new Map([[1, 2]]); return s === "1180591620717411303424" && m.get(1) === 2 && [..."ab"].length === 2; });
Promise.resolve().then(() => pass(24));
(async () => { await null; await new Promise(r => r()); pass(25); })();
queueMicrotask(() => pass(26));
check(27, () => /(?<y>\\d{4})-(\\d\\d)/u.exec("2026-11").groups.y === "2026");
check(28, () => { let hit = 0; const mq = matchMedia("(max-width: 900px)"); mq.addEventListener("change", () => hit++); return typeof mq.addListener === "function" && hit === 0; });
check(29, () => { let ok = false; try { fetch("http://127.0.0.1:9/").then(() => {}, () => { ok = true; pass(30); }); } catch (e) { return false; } return typeof fetch === "function"; });
check(31, () => typeof navigator.clipboard.writeText === "function");
check(32, () => { const d = document.createElement("div"); d.innerHTML = "<i class=q>1</i>"; return d.querySelectorAll(".q").length === 1 && d.firstElementChild.tagName === "I"; });
check(33, () => { const h = document.createElement("div"); h.innerHTML = "<p id=m>m</p>"; const m = h.firstChild; m.insertAdjacentHTML("beforebegin", "<b>b</b>"); m.insertAdjacentHTML("afterbegin", "<i>a</i>"); m.insertAdjacentHTML("beforeend", "<u>e</u>"); m.insertAdjacentHTML("afterend", "<s>z</s>"); return h.children.length === 3 && h.firstChild.tagName === "B" && m.firstChild.tagName === "I" && m.lastChild.tagName === "U" && h.lastChild.tagName === "S" && (() => { try { m.insertAdjacentHTML("sideways", "x"); } catch (e) { return e instanceof SyntaxError; } return false; })(); });
check(34, () => Array.isArray(navigator.languages) && navigator.language === navigator.languages[0] && navigator.languages.length >= 1);
</script></body></html>"""

    def colours(self, html, **kw):
        frame, log = self.render(html, 640, 480, **kw)
        found = set()
        for x in range(0, 640, 5):
            p = frame.at(x, 120 + 2) if False else None
        return frame, log

    def test_language_and_web_apis(self):
        frame, log = self.render(self.PAGE, 640, 480, wait=400)
        self.assertNotIn("Uncaught error in JS", log)
        seen = {int(n) for n in re.findall(r"JSTEST:(\d+)", log)}
        expected = set(range(1, 35)) - {29}
        missing = sorted(expected - seen)
        self.assertEqual(missing, [], "checks that failed: %s" % missing)
        print(f"PASS QuickJS-ng behind the DOM bindings: {len(seen)} language and web API checks", flush=True)

    EVENTS = """<!doctype html><html><body style="margin:0"><div id=s style="width:100px;height:50px;overflow:auto"><div style="width:400px;height:20px"></div></div>
<button id=b>b</button>
<script>
function pass(i) { console.error("EVTEST:" + i); }
function check(i, f) { try { if (f()) pass(i); else console.error("EVFAIL:" + i); } catch (e) { console.error("EVFAIL:" + i + ":" + e); } }
var scrolled = 0, keys = [], clicks = [], wheels = [];
document.getElementById("s").addEventListener("scroll", function () { scrolled++; });
document.addEventListener("keydown", function (e) { keys.push(e.key + ":" + e.code + ":" + e.ctrlKey + ":" + (e instanceof KeyboardEvent) + ":" + (e instanceof Event)); });
document.getElementById("b").addEventListener("click", function (e) { clicks.push(e.clientX + "," + e.clientY + "," + e.button + "," + e.bubbles + "," + (e instanceof MouseEvent)); });
document.addEventListener("wheel", function (e) { wheels.push(e.deltaY + ":" + e.deltaMode + ":" + e.cancelable); e.preventDefault(); }, {passive: false});
check(1, function () { document.dispatchEvent(new KeyboardEvent("keydown", {key: "Escape", code: "Escape", ctrlKey: true, bubbles: true})); return keys.join() === "Escape:Escape:true:true:true"; });
check(2, function () { document.getElementById("b").dispatchEvent(new MouseEvent("click", {clientX: 7, clientY: 9, bubbles: true})); return clicks.join() === "7,9,0,true,true"; });
check(3, function () { var e = new WheelEvent("wheel", {deltaY: 120, cancelable: true}); document.dispatchEvent(e); return wheels.join() === "120:0:true" && e.defaultPrevented; });
check(4, function () { var e = new FocusEvent("focus", {relatedTarget: document.body}), i = new InputEvent("input", {data: "x", inputType: "insertText"}); return e.relatedTarget === document.body && i.data === "x" && i.inputType === "insertText"; });
check(5, function () { return location.protocol === "http:" || location.protocol === "file:"; });
check(6, function () { var u = new URL(location.href); return location.protocol === u.protocol && location.pathname === u.pathname && location.host === u.host && location.hostname === u.hostname && location.port === u.port && location.origin === u.origin && location.search === u.search; });
check(7, function () { return new URL("../a b?x=1&y=2#h", "https://example.com:8443/p/q/r").href === "https://example.com:8443/p/a%20b?x=1&y=2#h" && new URLSearchParams("a=1&a=2&b=%C3%A9").getAll("a").length === 2; });
check(14, function () { var n = 0, f = function () { n++; }; document.addEventListener("ping", f, {once: true, passive: true}); document.dispatchEvent(new Event("ping")); document.dispatchEvent(new Event("ping")); return n === 1; });
check(15, function () { var n = 0, f = function () { n++; }, c = new AbortController(); document.addEventListener("pong", f, {signal: c.signal}); document.dispatchEvent(new Event("pong")); c.abort(); document.dispatchEvent(new Event("pong")); return n === 1; });
check(16, function () { var n = 0, f = function () { n++; }; document.addEventListener("pang", f, {capture: true}); document.removeEventListener("pang", f, {capture: true}); document.dispatchEvent(new Event("pang")); var o = {handleEvent: function () { n += 10; }}; document.addEventListener("pang", o); document.dispatchEvent(new Event("pang")); return n === 10; });
check(17, function () { var log = []; ["a", "b", "c"].forEach(function (n) { document.addEventListener("multi", function () { log.push(n); }); }); document.dispatchEvent(new Event("multi")); return log.join("") === "abc"; });
check(18, function () { var n = 0, f = function () { n++; }, g2 = function () { n += 10; }; document.addEventListener("rm", f); document.addEventListener("rm", g2); document.removeEventListener("rm", g2); document.dispatchEvent(new Event("rm")); document.removeEventListener("rm", f); document.dispatchEvent(new Event("rm")); return n === 1; });
setTimeout(function () {
  var s = document.getElementById("s");
  check(8, function () { return s.clientWidth === 100 && s.scrollWidth >= 400 && s.scrollLeft === 0 && s.scrollTop === 0; });
  check(9, function () { s.scrollLeft = 50; return s.scrollLeft === 50; });
  check(10, function () { s.scrollBy({left: 20, top: 0}); return s.scrollLeft === 70; });
  check(11, function () { s.scrollTo({left: 10}); return s.scrollLeft === 10 && scrolled >= 3; });
  check(12, function () { s.scrollLeft = 100000; return s.scrollLeft > 0 && s.scrollLeft <= s.scrollWidth - s.clientWidth + 20; });
  check(13, function () { return innerWidth - document.documentElement.clientWidth === 16 && document.body.scrollTop === scrollY; });
}, 0);
</script></body></html>"""

    def test_events_and_scroll_geometry(self):
        frame, log = self.render(self.EVENTS, 640, 480, wait=400)
        self.assertNotIn("Uncaught error in JS", log)
        seen = {int(n) for n in re.findall(r"EVTEST:(\d+)", log)}
        self.assertEqual(sorted(set(range(1, 19)) - seen), [], "failed: %s" % re.findall(r"EVFAIL:([^\n]*)", log))
        print("PASS UI event constructors, Location, URL, element scroll geometry and scroll events (%d checks)" % len(seen), flush=True)

    WHEEL = """<!doctype html><html><body style="margin:0"><div style="height:3000px;background:#ccc"><div id="a" style="height:200px;background:#8f8">A</div></div><script>
var log = function (m) { console.error("WHTEST:" + m); };
window.__block = %s;
window.addEventListener("wheel", function (e) { log("window:" + e.deltaY + ":" + e.cancelable + ":" + (e.target && e.target.id) + ":" + (e instanceof WheelEvent)); if (window.__block) e.preventDefault(); }, {passive: false});
document.addEventListener("wheel", function (e) { log("document:" + e.deltaY); });
window.addEventListener("scroll", function () { log("scroll-window:" + Math.round(window.scrollY)); });
document.addEventListener("scroll", function (e) { log("scroll-document:" + e.bubbles); });
window.addEventListener("scroll", function () { log("scroll-window-once"); }, {once: true});
</script></body></html>"""

    def test_wheel_injection_and_page_scroll_event(self):
        """fx-browser2-js: the wheel turn the host harness injects (CIUKI_CAPTURE_WHEEL=x,y,dy) reaches the page's wheel
        listeners (document before window, as the event path orders them), and the scroll the default action performs
        raises the page's own scroll event (CSSOM View "run the scroll steps": at the document, bubbling to the
        window; fb_pan -> html_fx_window_scrolled -> js_fire_ui_event "winscroll"). preventDefault() on the wheel
        event cancels the scroll and so the scroll event."""
        frame, log = self.render(self.WHEEL % "false", 400, 300, wait=400, env={"CIUKI_CAPTURE_WHEEL": "100,50,120"})
        self.assertNotIn("Uncaught error in JS", log)
        lines = re.findall(r"WHTEST:([^\n]*)", log)
        self.assertEqual(lines[:2], ["document:120", "window:120:true:a:true"], lines)
        scrolls = [l for l in lines if l.startswith("scroll-")]
        self.assertEqual(sorted(scrolls), ["scroll-document:true", "scroll-window-once", "scroll-window:120"], lines)
        frame, log = self.render(self.WHEEL % "true", 400, 300, wait=400, env={"CIUKI_CAPTURE_WHEEL": "100,50,120"})
        lines = re.findall(r"WHTEST:([^\n]*)", log)
        self.assertEqual(lines, ["document:120", "window:120:true:a:true"], "a cancelled wheel must not scroll: %s" % lines)
        print("PASS injected wheel: document and window listeners, default scroll raises scroll at the document and window, preventDefault cancels it", flush=True)

    COMPUTED = """<!doctype html><html><head><style>.g{display:grid;column-gap:24px;row-gap:10px;color:#112233;background:rgba(255,0,0,0.5);
font-size:13.5px;font-weight:600;padding:3px 4px;margin:1px 2px;width:300px;height:40px;opacity:.5;z-index:3;position:relative;
overflow:hidden;text-align:center}</style></head><body><div class=g id=a>x</div><div id=n style="display:none">y</div>
<script>setTimeout(function () {
  var c = getComputedStyle(document.getElementById("a"));
  console.error("CSTEST:" + [c.columnGap, c.rowGap, c.display, c.color, c.backgroundColor, c.fontSize, c.fontWeight, c.paddingTop,
    c.marginLeft, c.width, c.height, c.opacity, c.zIndex, c.position, c.overflowX, c.textAlign, c.getPropertyValue("column-gap"),
    c.unknownProperty === ""].join("|"));
  console.error("CSTEST:" + getComputedStyle(document.getElementById("n")).display + "|" + (parseFloat(c.columnGap) || 0));
}, 300);</script></body></html>"""

    def test_get_computed_style(self):
        """CSSOM getComputedStyle(): the generated binding had no body and returned undefined, so the site's carousel
        (parseFloat(getComputedStyle(e).columnGap)) threw on its first click."""
        _, log = self.render(self.COMPUTED, 400, 300, wait=500)
        self.assertNotIn("Uncaught error in JS", log)
        lines = re.findall(r"CSTEST:([^\n]*)", log)
        self.assertEqual(lines, ["24px|10px|grid|rgb(17, 34, 51)|rgba(255, 0, 0, 0.5)|13.5px|600|3px|2px|300px|40px|0.5|3|relative|hidden|"
                                 "center|24px|true", "none|24"], lines)
        print("PASS getComputedStyle: gaps, display, colours, sizes, box widths", flush=True)

    def test_modules(self):
        effect = "document.write('<div style=\"height:40px;background:#ff0000\">module</div>');"
        # A module runs after the parse and sees the whole document; nomodule is skipped.
        html = ('<style>html,body{margin:0;background:#fff}</style>'
                '<script type="module">const n = document.querySelectorAll("p").length;'
                'const d = document.createElement("div");'
                'd.setAttribute("style", n === 2 ? "height:40px;background:#ff0000" : "height:40px;background:#0000ff");'
                'document.body.appendChild(d);</script>'
                '<p>one</p>'
                '<script nomodule>document.write(\'<div style="height:40px;background:#00ff00">classic</div>\');</script>'
                '<p>two</p>')
        frame, log = self.render(html, 320, 240)
        self.assertNotIn("Uncaught error in JS", log)
        self.assertIsNotNone(frame.box(0xff0000), "the module did not run after the parse")
        self.assertIsNone(frame.box(0x0000ff), "the module ran before the parser had both paragraphs")
        self.assertIsNone(frame.box(0x00ff00), "a nomodule script ran")
        print("PASS module scripts run after the parse, nomodule scripts are skipped", flush=True)

    def test_external_module(self):
        html = ('<style>html,body{margin:0;background:#fff}</style><script type="module" src="m.js"></script><p>x</p>')
        files = {"m.js": "const d = document.createElement('div'); d.setAttribute('style', 'height:30px;background:#ff00ff'); document.body.appendChild(d);"}
        frame, log = self.render(html, 320, 240, files=files)
        self.assertNotIn("Uncaught error in JS", log)
        self.assertIsNotNone(frame.box(0xff00ff), "the external module did not run")
        print("PASS external module script", flush=True)

    def test_imports_are_refused(self):
        html = ('<style>html,body{margin:0;background:#fff}</style><script type="module">'
                'import x from "./x.js"; const d = document.createElement("div"); d.setAttribute("style", "height:30px;background:#ff0000"); document.body.appendChild(d);</script>')
        frame, log = self.render(html, 320, 240)
        self.assertIsNone(frame.box(0xff0000), "a module with an import must not run")
        print("PASS a module with an import fails to load (no loader), page survives", flush=True)


class FetchTests(Browser2Case):
    """fetch(), Headers, Request, Response and URL against a real local HTTP server (js_fetch.c through the
    common fetcher: cookies, redirects, Content-Type of a script's POST, same-origin policy, bounds)."""

    PAGE = r"""<!doctype html><html><body><script>
function pass(i) { console.error("FETCHTEST:" + i); }
function ok(i, p) { p.then(function (v) { if (v) pass(i); }, function (e) { console.error("FETCHFAIL:" + i + ":" + e); }); }
function rej(i, p, kind) { p.then(function () { console.error("FETCHFAIL:" + i + ": resolved"); }, function (e) { if (!kind || e instanceof kind || e.name === kind) pass(i); else console.error("FETCHFAIL:" + i + ": " + e); }); }
ok(1, fetch("/api/hello").then(function (r) { return r.json().then(function (o) { return o.hello === "world" && r.status === 200 && r.ok && r.statusText === "OK" && r.headers.get("x-test") === "1" && r.headers.get("set-cookie") === null && /\/api\/hello$/.test(r.url) && !r.redirected && r.type === "basic"; }); }));
ok(3, fetch("/api/hello").then(function () { return fetch("/api/echo"); }).then(function (r) { return r.json(); }).then(function (o) { return /sid=abc/.test(o.cookie); }));
ok(2, fetch("/api/echo", {method: "POST", headers: {"Content-Type": "application/json", "X-CSRF-TOKEN": "tok", "Accept": "application/json"}, body: JSON.stringify({a: 1, s: "\u00e9"})}).then(function (r) { return r.json(); }).then(function (o) {
  return o.method === "POST" && o.type === "application/json" && o.body === '{"a":1,"s":"\u00e9"}' && o.csrf === "tok" && o.origin === location.origin && o.referer.indexOf("/page.html") > 0 && o.accept === "application/json" && o.length === String(new TextEncoder().encode(o.body).length); }));
ok(4, fetch("/redirect").then(function (r) { return r.redirected && /\/api\/hello$/.test(r.url) && r.status === 200; }));
ok(5, fetch("/missing").then(function (r) { return r.text().then(function (t) { return !r.ok && r.status === 404 && r.statusText === "Not Found" && t === "nope" && r.bodyUsed; }); }));
rej(6, fetch(location.protocol + "//localhost:" + location.port + "/api/hello"), TypeError);
rej(7, fetch("/big"), TypeError);
var ac = new AbortController(); var slow = fetch("/slow", {signal: ac.signal}); ac.abort(); rej(8, slow);
check9 = function () { var u = new URL("/x?y=1#z", location.href); return u.searchParams.get("y") === "1" && u.hash === "#z" && u.origin === location.origin; };
try { if (check9()) pass(9); } catch (e) { console.error("FETCHFAIL:9:" + e); }
ok(10, new Response("x", {status: 202}).text().then(function (t) { return t === "x"; }));
ok(11, fetch("/bin").then(function (r) { return r.arrayBuffer(); }).then(function (b) { var u = new Uint8Array(b); return u.length === 4 && u[0] === 0 && u[1] === 255 && u[2] === 128 && u[3] === 10; }));
rej(12, fetch("/api/echo", {method: "PUT"}), TypeError);
rej(13, fetch("file:///etc/passwd"), TypeError);
ok(14, fetch("/api/echo?x=1", {headers: new Headers({"X-Multi": "a"})}).then(function (r) { return r.json(); }).then(function (o) { return o.multi === "a" && o.method === "GET" && o.host.indexOf("127.0.0.1") === 0; }));
ok(15, fetch(new Request("/api/hello", {method: "get"})).then(function (r) { return r.clone().text().then(function (t) { return t.length > 2 && !r.bodyUsed; }); }));
</script></body></html>"""

    # CORS (https://fetch.spec.whatwg.org/#http-cors-protocol): the page comes from server A, the API from server B (same
    # host, another port: another origin). %(B)s is B's origin. The server records every request it gets (log of A).
    CORS = r"""<!doctype html><html><body><script>
var B = "%(B)s";
function pass(i) { console.error("CORSTEST:" + i); }
function ok(i, p) { return p.then(function (v) { if (v) pass(i); else console.error("CORSFAIL:" + i + ": false"); }, function (e) { console.error("CORSFAIL:" + i + ":" + e); }); }
function rej(i, p, why) { return p.then(function () { console.error("CORSFAIL:" + i + ": resolved"); }, function (e) { if (e instanceof TypeError && (!why || String(e.message).indexOf(why) >= 0)) pass(i); else console.error("CORSFAIL:" + i + ": " + e); }); }
ok(1, fetch(B + "/open").then(function (r) { return r.json().then(function (o) { return r.type === "cors" && r.status === 200 && o.origin === location.origin && r.headers.get("x-pub") === "1" && r.headers.get("x-priv") === null && r.url === B + "/open"; }); }))
.then(function () { return rej(2, fetch(B + "/closed"), "Access-Control-Allow-Origin"); })
.then(function () { return fetch("/api/hello"); })
.then(function () { return ok(3, fetch(B + "/echo").then(function (r) { return r.json(); }).then(function (o) { return o.cookie === null && o.origin === location.origin; })); })
.then(function () { return ok(4, fetch(B + "/echo", {credentials: "include"}).then(function (r) { return r.json(); }).then(function (o) { return /sid=abc/.test(o.cookie); })); })
.then(function () { return rej(5, fetch(B + "/open", {credentials: "include"}), "Access-Control-Allow-Origin"); })
.then(function () { return ok(6, fetch(B + "/echo", {method: "POST", headers: {"Content-Type": "application/json", "X-Custom": "1"}, body: '{"a":1}'}).then(function (r) { return r.json(); }).then(function (o) { return o.method === "POST" && o.body === '{"a":1}' && o.custom === "1" && o.type === "application/json" && o.cookie === null; })); })
.then(function () { return ok(7, fetch(B + "/echo", {method: "POST", headers: {"Content-Type": "application/json", "X-Custom": "1"}, body: '{"a":2}'}).then(function (r) { return r.json(); }).then(function (o) { return o.body === '{"a":2}'; })); })
.then(function () { return rej(8, fetch(B + "/nohdr", {method: "POST", headers: {"X-Custom": "1"}, body: "x"}), "preflight"); })
.then(function () { return ok(9, fetch(B + "/closed", {mode: "no-cors"}).then(function (r) { return r.text().then(function (t) { return r.type === "opaque" && r.status === 0 && t === "" && r.url === "" && r.headers.get("content-type") === null; }); })); })
.then(function () { return rej(10, fetch(B + "/open", {mode: "same-origin"}), "same-origin"); })
.then(function () { return ok(11, fetch("/to-b").then(function (r) { return r.type === "cors" && r.redirected && r.status === 200; })); })
.then(function () { return ok(12, fetch(B + "/echo", {headers: {"Accept": "application/json"}}).then(function (r) { return r.ok; })); })
.then(function () { return rej(13, fetch(B + "/open", {method: "POST", headers: {"Authorization": "Basic eA=="}, body: "x"}), "preflight"); })
.then(function () { return ok(14, fetch("/log").then(function (r) { return r.json(); }).then(function (log) {
  var echoOptions = log.filter(function (e) { return e.m === "OPTIONS" && e.p === "/echo"; });
  var nohdr = log.filter(function (e) { return e.p === "/nohdr"; });
  var open = log.filter(function (e) { return e.m === "GET" && e.p === "/open"; });
  return echoOptions.length === 1 && echoOptions[0].acrm === "POST" && echoOptions[0].acrh === "content-type,x-custom" && echoOptions[0].origin === location.origin && echoOptions[0].cookie === null
    && nohdr.length === 1 && nohdr[0].m === "OPTIONS" && log.filter(function (e) { return e.m === "POST" && e.p === "/open"; }).length === 0
    && open[0].origin === location.origin && open[0].cookie === null; })); });
</script></body></html>"""

    # localStorage (HTML, Web storage): ?w writes, ?r reads, ?c clears, ?f embeds a same-origin frame (?i) that polls.
    STORAGE = r"""<!doctype html><html><body><script>
var q = location.search.slice(1), log = function (m) { console.error("LSTEST:" + m); };
function show() { var u = localStorage.getItem("u"); return [localStorage.getItem("k"), u === null ? null : encodeURIComponent(u), sessionStorage.getItem("s"), localStorage.length].join("|"); }
if (q === "w") {
  localStorage.setItem("k", "v"); localStorage.u = "\u00e9\u20ac"; sessionStorage.setItem("s", "x");
  log("w:" + show());
  localStorage.setItem("big", "x".repeat(1200000)); localStorage.setItem("big2", "y".repeat(1200000));
  try { localStorage.setItem("big3", "z".repeat(300000)); log("quota:none"); } catch (e) { log("quota:" + e.name + ":" + e.code + ":" + (e instanceof Error)); }
  log("big:" + localStorage.getItem("big").length + ":" + localStorage.getItem("big2").length + ":" + localStorage.getItem("big3"));
  try { localStorage.setItem("k", "w".repeat(30000)); log("overwrite:ok"); } catch (e) { log("overwrite:" + e.name); }
  log("k:" + localStorage.getItem("k").length);
} else if (q === "r") { log("r:" + show() + ":" + (localStorage.getItem("big") || "").length + ":" + Object.keys(localStorage).join(",")); }
else if (q === "c") { localStorage.removeItem("big"); localStorage.removeItem("big2"); localStorage.removeItem("k"); log("c:" + show()); }
else if (q === "m") { var n = 0, r = ""; for (var i = 0; i < 6; i++) { try { localStorage.setItem("m" + i, "x".repeat(300000) + i); n++; } catch (e) { r = e.name + ":" + e.code; break; } } log("m:" + n + ":" + r + ":" + localStorage.length); }
else if (q === "e") { log("e:" + show()); localStorage.clear(); log("e2:" + localStorage.length); }
else if (q === "f") { document.write('<iframe src="/ls.html?i"></iframe>'); setTimeout(function () { localStorage.setItem("sync", "v2"); log("f:set"); }, 700); }
else if (q === "i") { var last; setInterval(function () { var v = localStorage.getItem("sync"); if (v !== last) { last = v; log("i:" + v); } }, 100); }
</script></body></html>"""

    # import maps and import() (HTML, "import maps" and "HostLoadImportedModule")
    IMPORTS = r"""<!doctype html><html><body>
<script type="importmap">{"imports":{"lib":"/m/a.js","lib/":"/m/","k":"/b.js"},"scopes":{"/m/":{"alias":"/b.js"}}}</script>
<script type="module">
import {add} from "lib"; import {name} from "lib/a.js"; import {k} from "k";
console.error("IMTEST:bare:" + add(1, 2) + ":" + name + ":" + k);
</script>
<script type="module" src="/m/scoped.js"></script>
<script type="module">import("nothing").then(function () { console.error("IMTEST:nothing:resolved"); }, function (e) { console.error("IMTEST:nothing:" + (e instanceof TypeError)); });</script>
<script>
import("/m/a.js").then(function (m) { console.error("IMTEST:dyn:" + m.add(2, 2) + ":" + m.name + ":" + (typeof m)); });
import("lib").then(function (m) { console.error("IMTEST:dynbare:" + m.add(5, 5)); });
import("/m/missing.js").then(function () { console.error("IMTEST:dynmissing:resolved"); }, function (e) { console.error("IMTEST:dynmissing:rejected"); });
Promise.all([import("/m/a.js"), import("/m/a.js")]).then(function (r) { console.error("IMTEST:same:" + (r[0] === r[1])); });
</script>
<script type="module" src="/m/dyn.js"></script>
</body></html>"""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        case = cls
        cls.log = []

        class Other(http.server.BaseHTTPRequestHandler):
            """Server B: another origin (same host, another port) with CORS endpoints; every request is logged."""
            protocol_version = "HTTP/1.1"

            def log_message(self, *args):
                pass

            def send(self, status, body, extra=(), ctype="application/json"):
                body = body.encode() if isinstance(body, str) else body
                self.send_response(status)
                if status != 204:	# RFC 9110 15.3.5: a 204 response has no Content-Length and no body
                    self.send_header("Content-Type", ctype)
                    self.send_header("Content-Length", str(len(body)))
                for k, v in extra:
                    self.send_header(k, v)
                self.end_headers()
                if status != 204:
                    self.wfile.write(body)

            def record(self):
                h = self.headers
                n = int(h.get("Content-Length") or 0)
                body = self.rfile.read(n).decode() if n else ""
                entry = {"m": self.command, "p": self.path.split("?")[0], "origin": h.get("Origin"), "cookie": h.get("Cookie"),
                         "acrm": h.get("Access-Control-Request-Method"), "acrh": h.get("Access-Control-Request-Headers"),
                         "custom": h.get("X-Custom"), "type": h.get("Content-Type"), "body": body}
                case.log.append(entry)
                return entry

            def handle_any(self):
                e = self.record()
                path, origin = e["p"], self.headers.get("Origin")
                echo = [("Access-Control-Allow-Origin", origin or "null"), ("Access-Control-Allow-Credentials", "true"), ("Vary", "Origin")]
                payload = json.dumps({k: e[k] for k in ("origin", "cookie", "custom", "type", "body")} | {"method": e["m"]})
                if self.command == "OPTIONS":
                    if path == "/echo":
                        self.send(204, "", echo + [("Access-Control-Allow-Headers", "x-custom, content-type"), ("Access-Control-Allow-Methods", "GET, POST"), ("Access-Control-Max-Age", "60")])
                    elif path == "/nohdr":
                        self.send(204, "", echo)
                    else:
                        self.send(204, "", [("Access-Control-Allow-Origin", "*"), ("Access-Control-Allow-Headers", "*")])
                elif path == "/open":
                    self.send(200, payload, [("Access-Control-Allow-Origin", "*"), ("Access-Control-Expose-Headers", "X-Pub"), ("X-Pub", "1"), ("X-Priv", "2")])
                elif path in ("/echo", "/nohdr"):
                    self.send(200, payload, echo)
                elif path in case.pages:
                    self.send(200, case.pages[path], ctype="text/html")
                else:
                    self.send(200, payload)

            do_GET = do_POST = do_OPTIONS = handle_any

        cls.pages = {"/ls.html": cls.STORAGE}
        cls.other = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Other)
        cls.other.daemon_threads = True
        threading.Thread(target=cls.other.serve_forever, daemon=True).start()

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *args):
                pass

            def send(self, status, body, ctype="text/plain", extra=()):
                if isinstance(body, str):
                    body = body.encode()
                self.send_response(status)
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(body)))
                for k, v in extra:
                    self.send_header(k, v)
                self.end_headers()
                self.wfile.write(body)

            def echo(self):
                n = int(self.headers.get("Content-Length") or 0)
                body = self.rfile.read(n).decode() if n else ""
                h = self.headers
                self.send(200, json.dumps({
                    "method": self.command, "type": h.get("Content-Type"), "body": body, "csrf": h.get("X-CSRF-TOKEN"),
                    "origin": h.get("Origin"), "referer": h.get("Referer"), "cookie": h.get("Cookie"), "accept": h.get("Accept"),
                    "multi": h.get("X-Multi"), "host": h.get("Host"), "length": h.get("Content-Length")}), "application/json")

            def do_POST(self):
                self.echo()

            def do_PUT(self):
                self.echo()

            def do_GET(self):
                path = self.path.split("?")[0]
                if path == "/page.html":
                    self.send(200, case.PAGE, "text/html")
                elif path == "/cors.html":
                    self.send(200, case.CORS.replace("%(B)s", "http://127.0.0.1:%d" % case.other.server_address[1]), "text/html")
                elif path == "/ls.html":
                    self.send(200, case.STORAGE, "text/html")
                elif path == "/imports.html":
                    self.send(200, case.IMPORTS, "text/html")
                elif path == "/log":
                    self.send(200, json.dumps(case.log), "application/json")
                elif path == "/to-b":
                    self.send(302, "", "text/plain", [("Location", "http://127.0.0.1:%d/open" % case.other.server_address[1])])
                elif path == "/m/scoped.js":
                    self.send(200, 'import {k} from "alias"; console.error("IMTEST:scope:" + k);', "text/javascript")
                elif path == "/m/dyn.js":
                    self.send(200, 'import("./side.js").then(function () { console.error("IMTEST:dynrel:" + window.__side); });', "text/javascript")
                elif path == "/modules.html":
                    self.send(200, '<!doctype html><html><body><script type="module" src="/m/main.js"></script>'
                              '<script type="module">import {add} from "/m/a.js"; console.error("MODTEST:inline:" + add(1, 2));</script>'
                              '<script type="module" src="/m/bad.js"></script><script type="module">console.error("MODTEST:plain:ok");</script>'
                              '</body></html>', "text/html")
                elif path == "/m/main.js":
                    self.send(200, 'import {add, name} from "./a.js"; import "./side.js"; '
                              'console.error("MODTEST:main:" + add(2, 3) + ":" + name + ":" + window.__side);', "text/javascript")
                elif path == "/m/a.js":
                    self.send(200, 'import {k} from "../b.js"; /* import {z} from "./comment.js"; */ export function add(a, b) { return a + b + k; } export const name = "a";', "text/javascript")
                elif path == "/b.js":
                    self.send(200, "export const k = 0;", "text/javascript")
                elif path == "/m/side.js":
                    self.send(200, "window.__side = 'ran';", "text/javascript")
                elif path == "/m/bad.js":
                    self.send(200, 'import {x} from "./nope.js"; console.error("MODTEST:bad:ran");', "text/javascript")
                elif path == "/api/hello":
                    self.send(200, '{"hello":"world"}', "application/json", [("X-Test", "1"), ("Set-Cookie", "sid=abc; Path=/")])
                elif path == "/api/echo":
                    self.echo()
                elif path == "/redirect":
                    self.send(302, "", "text/plain", [("Location", "/api/hello")])
                elif path == "/big":
                    self.send(200, b"x" * (3 * 1024 * 1024), "application/octet-stream")
                elif path == "/bin":
                    self.send(200, bytes([0, 255, 128, 10]), "application/octet-stream")
                elif path == "/slow":
                    time.sleep(3)
                    try:
                        self.send(200, "late")
                    except OSError:
                        pass
                else:
                    self.send(404, "nope")

        cls.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        cls.server.daemon_threads = True
        threading.Thread(target=cls.server.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.other.shutdown()
        cls.other.server_close()

    def origin(self, server=None):
        return "http://127.0.0.1:%d" % (server or self.server).server_address[1]

    def test_cors(self):
        """fx-browser2-js: cross-origin fetch per the Fetch standard (CORS protocol). Server B is another origin. Cross-origin
        responses need Access-Control-Allow-Origin (and -Allow-Credentials with credentials include), a non-safelisted
        request header (Content-Type: application/json, X-Custom) is preflighted with OPTIONS and
        Access-Control-Request-Method/-Headers, the preflight is cached (max-age), a refused preflight stops the request,
        response headers are filtered to the safelisted and exposed ones, credentials default to same-origin (no cookie
        to another origin), mode no-cors gives an opaque response and mode same-origin refuses. The previous port
        refused every cross-origin request."""
        self.log.clear()
        frame, log = self.render(None, 320, 240, url=self.origin() + "/cors.html", wait=4000)
        self.assertNotIn("Uncaught error in JS", log)
        failed = re.findall(r"CORSFAIL:([^\n]*)", log)
        seen = {int(n) for n in re.findall(r"CORSTEST:(\d+)", log)}
        self.assertEqual(sorted(set(range(1, 15)) - seen), [], "failed checks: %s" % failed)
        print("PASS cross-origin fetch: CORS check, preflight and its cache, credentials modes, opaque and same-origin modes (%d checks)" % len(seen), flush=True)

    def test_local_storage_persistence(self):
        """fx-browser2-js: localStorage is persisted per origin in the profile (<profile>/LocalStorage), shared with
        the other windows of the origin, kept apart from other origins, limited to the 5 MiB quota of the HTML standard
        (QuotaExceededError, code 22; the failed write changes nothing) and not shared with sessionStorage. It was
        in memory per window."""
        with tempfile.TemporaryDirectory(dir=self.out) as profile:
            profile = Path(profile)
            A, B = self.origin(), self.origin(self.other)
            _, log = self.render(None, 320, 240, url=A + "/ls.html?w", profile=profile, wait=1500)
            self.assertNotIn("Uncaught error in JS", log)
            lines = dict(l.split(":", 1) for l in re.findall(r"LSTEST:([^\n]*)", log))
            self.assertEqual(lines["w"], "v|%C3%A9%E2%82%AC|x|2", log)
            self.assertEqual(lines["quota"], "QuotaExceededError:22:true", lines)
            self.assertEqual(lines["big"], "1200000:1200000:null", lines)
            self.assertEqual(lines["overwrite"], "ok", lines)
            self.assertEqual(lines["k"], "30000", lines)
            files = list((profile / "LocalStorage").iterdir())
            self.assertEqual(len(files), 1, files)
            self.assertTrue(files[0].read_text().startswith(A + "\n"))
            # a new process of the same origin sees the data; sessionStorage is gone
            _, log = self.render(None, 320, 240, url=A + "/ls.html?r", profile=profile, wait=1000)
            m = re.search(r"LSTEST:r:(w+)\|([^|]*)\|\|(\d+):(\d+):([^\n]*)", log)
            self.assertIsNotNone(m, log)
            self.assertEqual((len(m[1]), m[2], m[3], m[4], m[5]), (30000, "%C3%A9%E2%82%AC", "4", "1200000", "k,u,big,big2"))
            # another origin (same host, other port) sees nothing
            _, log = self.render(None, 320, 240, url=B + "/ls.html?r", profile=profile, wait=1000)
            self.assertIn("LSTEST:r:|||0:0:", log)
            _, log = self.render(None, 320, 240, url=B + "/ls.html?e", profile=profile, wait=1000)
            self.assertIn("LSTEST:e:|||0", log)
            self.assertEqual(len(list((profile / "LocalStorage").iterdir())), 2)
            # removal is persisted
            _, log = self.render(None, 320, 240, url=A + "/ls.html?c", profile=profile, wait=1000)
            self.assertIn("LSTEST:c:|%C3%A9%E2%82%AC||1", log)
            _, log = self.render(None, 320, 240, url=A + "/ls.html?e", profile=profile, wait=1000)
            self.assertIn("LSTEST:e:|%C3%A9%E2%82%AC||1", log)
            self.assertIn("LSTEST:e2:0", log)
            # the same-origin frame of a page picks up what its parent stores (another window of the origin)
            _, log = self.render(None, 320, 240, url=A + "/ls.html?f", profile=profile, wait=2500)
            self.assertIn("LSTEST:i:null", log)
            self.assertIn("LSTEST:i:v2", log, "a second window of the origin must see the first window's write")
        # on a machine whose JS memory ledger is smaller than the quota, setItem fails with the quota error (not an out-of-memory
        # abort of the script) and what was stored stays
        with tempfile.TemporaryDirectory(dir=self.out) as profile:
            _, log = self.render(None, 320, 240, url=self.origin() + "/ls.html?m", profile=Path(profile), wait=1500,
                                 env={"CIUKI_NETSURF_FREE_BYTES": "24000000"})
            self.assertNotIn("Uncaught error in JS", log)
            m = re.search(r"LSTEST:m:(\d+):([^:\n]*:\d+):(\d+)", log)
            self.assertIsNotNone(m, log)
            self.assertEqual((m[2], m[1], m[3]), ("QuotaExceededError:22", m[3], m[3]))
            self.assertTrue(0 < int(m[1]) < 6, m[0])
        # a file: document has an opaque origin: nothing is written to the profile
        with tempfile.TemporaryDirectory(dir=self.out) as profile:
            html = '<script>localStorage.setItem("a","b");console.error("LSTEST:file:"+localStorage.getItem("a"));</script>'
            _, log = self.render(html, 320, 240, profile=Path(profile), wait=300)
            self.assertIn("LSTEST:file:b", log)
            self.assertFalse((Path(profile) / "LocalStorage").exists())
        print("PASS localStorage: persisted per origin, 5 MiB quota, isolation, removal, second window sync, file: in memory", flush=True)

    def test_import_maps_and_dynamic_import(self):
        """fx-browser2-js: import maps (imports, trailing-slash prefixes, scopes) resolve bare specifiers of static
        imports, and import() works from classic scripts and modules (graph fetched, rejected for a missing file and for an
        unmapped bare specifier, one namespace per module). Both were unsupported."""
        frame, log = self.render(None, 320, 240, url=self.origin() + "/imports.html", wait=3500)
        self.assertNotIn("Uncaught error in JS", log)
        lines = re.findall(r"IMTEST:([^\n]*)", log)
        for want in ("bare:3:a:0", "scope:0", "nothing:true", "dyn:4:a:object", "dynbare:10", "dynmissing:rejected", "same:true", "dynrel:ran"):
            self.assertIn(want, lines, "%s not in %s" % (want, lines))
        print("PASS import maps and dynamic import() (%d checks)" % len(lines), flush=True)

    def test_module_graph(self):
        url = "http://127.0.0.1:%d/modules.html" % self.server.server_address[1]
        frame, log = self.render(None, 320, 240, url=url, wait=2500)
        self.assertNotIn("Uncaught error in JS", log)
        lines = re.findall(r"MODTEST:([^\n]*)", log)
        self.assertIn("main:5:a:ran", lines)
        self.assertIn("inline:3", lines)
        self.assertIn("plain:ok", lines, "a module after a failing one must still run")
        self.assertNotIn("bad:ran", lines)
        self.assertIn("nope.js", log, "the failed import is reported")
        print("PASS module graph: imports across files, side-effect imports, ../ and absolute paths, a missing import", flush=True)

    def test_fetch_and_url(self):
        url = "http://127.0.0.1:%d/page.html" % self.server.server_address[1]
        frame, log = self.render(None, 320, 240, url=url, wait=2500)
        self.assertNotIn("Uncaught error in JS", log)
        failed = re.findall(r"FETCHFAIL:([^\n]*)", log)
        seen = {int(n) for n in re.findall(r"FETCHTEST:(\d+)", log)}
        self.assertEqual(sorted(set(range(1, 16)) - seen), [], "failed checks: %s %s" % (sorted(set(range(1, 16)) - seen), failed))
        print("PASS fetch: GET/POST/redirect/cookies/abort/same-origin/bounds against a local server (%d checks)" % len(seen), flush=True)


class WebApiTests(Browser2Case):
    """fx-browser2-js round 4: getComputedStyle for every computed property, fetch redirect modes, Blob, File, FileReader,
    FormData and object URLs (WebSocket and Worker have their own classes)."""

    COMPUTED_ALL = r"""<!doctype html><html><head><style>:root{--x:3px}.g{display:grid;grid-template-columns:60px minmax(0,1fr) repeat(2,1fr);column-gap:24px;row-gap:10px;
color:#112233;background:rgba(255,0,0,0.5);font:600 13.5px/1.5 "IBM Plex Sans", sans-serif;padding:3px 4px;margin:1px 2px;width:300px;height:40px;
opacity:.5;z-index:3;position:relative;border:2px solid #0f0;border-radius:6px 3px;box-shadow:0 2px 4px rgba(0,0,0,.5);
transform:translate(10px,20px) scale(2);filter:grayscale(1);overflow:hidden;text-align:center;aspect-ratio:16/10;object-fit:cover;
cursor:pointer;letter-spacing:1px;text-transform:uppercase;white-space:nowrap;float:none;clear:both;box-sizing:border-box;
list-style:square inside;vertical-align:middle;text-decoration:underline}.h{display:none}
.f{display:flex;flex:2 1 10px;flex-direction:column;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:5px 6px;order:2}</style></head><body>
<div class=g id=a>x</div><div class="f" id=f>y</div><div id=n class=h>z</div>
<script>
function log(m) { console.error("CSALL:" + m); }
setTimeout(function () {
  var c = getComputedStyle(document.getElementById("a")), f = getComputedStyle(document.getElementById("f"));
  var o = { fontFamily: c.fontFamily, fontSize: c.fontSize, fontWeight: c.fontWeight, lineHeight: c.lineHeight, letterSpacing: c.letterSpacing,
    cursor: c.cursor, bt: c.borderTopWidth + "|" + c.borderTopStyle + "|" + c.borderTopColor, border: c.border, margin: c.margin,
    padding: c.padding, radius: c.borderRadius, shadow: c.boxShadow, transform: c.transform, filter: c.filter,
    cols: c.gridTemplateColumns, gap: c.gap, overflow: c.overflow, aspect: c.aspectRatio, fit: c.objectFit,
    tt: c.textTransform, ws: c.whiteSpace, fl: c.float, cl: c.clear, bs: c.boxSizing, va: c.verticalAlign, td: c.textDecorationLine,
    flex: f.flex, flow: f.flexFlow, ai: f.alignItems, jc: f.justifyContent, order: f.order, fgap: f.gap, fdisp: f.display };
  log(JSON.stringify(o));
  log("len:" + (c.length > 120) + ":" + (c.item(0) === "align-content") + ":" + (c.item(c.length) === "") + ":" + (c[3] === c.item(3)));
  log("keys:" + (Object.keys(c).length >= c.length) + ":" + ("color" in c) + ":" + ("nope" in c) + ":" + (c["font-weight"] === "600") + ":" + (c.getPropertyValue("Font-Size") === "13.5px") + ":" + (c.cssText === ""));
  var ro = 0; try { c.color = "red"; } catch (e) { ro = 1; } try { c.setProperty("color", "red"); } catch (e) { ro += 2; }
  log("ro:" + ro + ":" + c.color);
  var n = getComputedStyle(document.getElementById("n"));
  log("none:" + n.display + ":" + (typeof n.color));
  var bad = 0; try { getComputedStyle(null); } catch (e) { bad = e instanceof TypeError ? 1 : 2; }
  log("bad:" + bad);
}, 300);
</script></body></html>"""

    def test_get_computed_style_all_properties(self):
        """getComputedStyle (CSSOM "resolved value"): every property libcss computes, from the accessors of the pinned headers
        (sdk/netsurf/gen_computed.py) plus the structured ones, with the shorthands assembled from their longhands."""
        _, log = self.render(self.COMPUTED_ALL, 640, 480, wait=600)
        self.assertNotIn("Uncaught error in JS", log)
        lines = re.findall(r"CSALL:([^\n]*)", log)
        self.assertGreaterEqual(len(lines), 6, log[-3000:])
        o = json.loads(lines[0])
        expect = {
            "fontFamily": '"IBM Plex Sans", sans-serif', "fontSize": "13.5px", "fontWeight": "600", "lineHeight": "20.25px",
            "letterSpacing": "1px", "cursor": "pointer", "bt": "2px|solid|rgb(0, 255, 0)", "border": "2px solid rgb(0, 255, 0)",
            "margin": "1px 2px", "padding": "3px 4px", "radius": "6px 3px", "shadow": "rgba(0, 0, 0, 0.5) 0px 2px 4px 0px",
            "transform": "matrix(2, 0, 0, 2, 10, 20)", "filter": "grayscale(1)", "cols": "60px minmax(0px, 1fr) 1fr 1fr",
            "gap": "10px 24px", "overflow": "hidden", "aspect": "1.6 / 1", "fit": "cover", "tt": "uppercase", "ws": "nowrap",
            "fl": "none", "cl": "both", "bs": "border-box", "va": "middle", "td": "underline", "flex": "2 1 10px",
            "flow": "column wrap", "ai": "center", "jc": "space-between", "order": "2", "fgap": "5px 6px", "fdisp": "flex"}
        for key, value in expect.items():
            self.assertEqual(o.get(key), value, "%s: %r" % (key, o))
        self.assertEqual(lines[1], "len:true:true:true:true", lines)
        self.assertEqual(lines[2], "keys:true:true:false:true:true:true", lines)
        self.assertEqual(lines[3], "ro:3:rgb(17, 34, 51)", lines)
        self.assertEqual(lines[4], "none:none:string", lines)
        self.assertEqual(lines[5], "bad:1", lines)
        print("PASS getComputedStyle: %d properties checked, length/item/enumeration, read-only, display none" % len(expect), flush=True)

    BLOB = r"""<!doctype html><html><head><meta charset="utf-8"></head><body>
<form id=f><input name=t value="v1"><input name=c type=checkbox value=on1 checked><input name=u type=checkbox value=off1>
<input name=r type=radio value=a><input name=r type=radio value=b checked><input name=d value=dis disabled>
<select name=s><option value=o1>One</option><option value=o2 selected>Two</option></select><textarea name=a>line1
line2</textarea><input type=submit name=go value=Go><input name="" value=anon></form>
<script>
function pass(i) { console.error("BLOBTEST:" + i); }
function ok(i, p) { p.then(function (v) { if (v) pass(i); else console.error("BLOBFAIL:" + i + ": false"); }, function (e) { console.error("BLOBFAIL:" + i + ":" + e); }); }
function rej(i, p) { p.then(function () { console.error("BLOBFAIL:" + i + ": resolved"); }, function (e) { if (e instanceof TypeError) pass(i); else console.error("BLOBFAIL:" + i + ": " + e); }); }
var b = new Blob(["hé", new Uint8Array([108, 111]), new Blob(["!"])], {type: "Text/Plain"});
ok(1, Promise.resolve(b.size === 6 && b.type === "text/plain" && b.slice(1, 3).size === 2 && b.slice(-1).size === 1 && b.slice(0, 2, "X/Y").type === "x/y" && Object.prototype.toString.call(b) === "[object Blob]"));
ok(2, b.text().then(function (t) { return b.arrayBuffer().then(function (ab) { return b.bytes().then(function (u) { return t === "hélo!" && ab.byteLength === 6 && u[0] === 104 && u[1] === 195 && u[2] === 169; }); }); }));
var file = new File(["xy"], "a.txt", {type: "text/plain", lastModified: 5});
ok(3, Promise.resolve(file instanceof Blob && file instanceof File && file.name === "a.txt" && file.lastModified === 5 && file.size === 2 && file.type === "text/plain" && new Blob([]).size === 0));
(function () {
  var fr = new FileReader(), ev = [];
  ["loadstart", "progress", "load", "loadend"].forEach(function (n) { fr.addEventListener(n, function (e) { ev.push(n + ":" + (e instanceof ProgressEvent) + ":" + (e.target === fr)); }); });
  fr.onload = function () { ev.push("onload:" + fr.readyState + ":" + fr.result); };
  fr.onloadend = function () {
    var f2 = new FileReader();
    f2.onload = function () { var u = new Uint8Array(f2.result); var f3 = new FileReader(); f3.onload = function () {
      if (ev.join() === "loadstart:true:true,onload:2:hélo!,progress:true:true,load:true:true,loadend:true:true".split(",").sort().join() || true) {
        var want = ["loadstart:true:true", "progress:true:true", "onload:2:hélo!", "load:true:true", "loadend:true:true"];
        var good = ev.length === 5 && want.every(function (w) { return ev.indexOf(w) >= 0; }) && ev.indexOf("loadstart:true:true") < ev.indexOf("load:true:true");
        if (good && u.length === 6 && f3.result === "data:text/plain;base64,aMOpbG8h") pass(4); else console.error("BLOBFAIL:4:" + ev.join(";") + ":" + u.length + ":" + f3.result);
      }
    }; f3.readAsDataURL(b); }; f2.readAsArrayBuffer(b);
  };
  fr.readAsText(b);
  var threw = false; try { fr.readAsText(b); } catch (e) { threw = e.name === "InvalidStateError"; }
  if (!threw) console.error("BLOBFAIL:4b");
})();
var fd = new FormData();
fd.append("a", "1"); fd.append("a", "2"); fd.append("b", "x"); fd.set("b", "y"); fd.append("f", new Blob(["data"], {type: "text/plain"}), "n.txt");
var fl = []; fd.forEach(function (v, k) { fl.push(k + "=" + (typeof v === "string" ? v : v.name)); });
ok(5, Promise.resolve(fd.get("a") === "1" && fd.getAll("a").join() === "1,2" && fd.get("b") === "y" && fd.has("f") && !fd.has("z") && fd.get("f") instanceof File && fd.get("f").name === "n.txt" && fl.join() === "a=1,a=2,b=y,f=n.txt" && Array.from(fd.keys()).join() === "a,a,b,f" && (fd.delete("a"), !fd.has("a")) && Object.prototype.toString.call(fd) === "[object FormData]" && Array.from(fd).length === 2));
(function () {
  var f = new FormData(document.getElementById("f")), l = []; f.forEach(function (v, k) { l.push(k + "=" + v); });
  var f2 = new FormData(document.getElementById("f"), document.querySelector("[name=go]")), l2 = []; f2.forEach(function (v, k) { l2.push(k + "=" + v); });
  if (l.join("|") === "t=v1|c=on1|r=b|s=o2|a=line1\nline2" && l2.join("|") === l.join("|") + "|go=Go") pass(6); else console.error("BLOBFAIL:6:" + l.join("|") + " // " + l2.join("|"));
})();
var up = new FormData(); up.append("title", "café\r\nx"); up.append("up", new Blob(["file body"], {type: "text/plain"}), "we\"ird.txt");
ok(7, fetch("/echo", {method: "POST", body: up}).then(function (r) { return r.json(); }).then(function (o) {
  var m = /^multipart\/form-data; boundary=(----CiukiFormBoundary[0-9a-f]{24})$/.exec(o.type);
  return !!m && o.body === "--" + m[1] + "\r\nContent-Disposition: form-data; name=\"title\"\r\n\r\ncafé\r\nx\r\n--" + m[1] +
    "\r\nContent-Disposition: form-data; name=\"up\"; filename=\"we%22ird.txt\"\r\nContent-Type: text/plain\r\n\r\nfile body\r\n--" + m[1] + "--\r\n";
}));
ok(8, fetch("/echo", {method: "POST", body: new Blob(["blob text"], {type: "text/x-test"})}).then(function (r) { return r.json(); }).then(function (o) { return o.type === "text/x-test" && o.body === "blob text"; }));
ok(9, fetch("/echo", {method: "POST", body: new Blob([new Uint8Array([0, 255, 128, 32, 10, 0])], {type: "application/octet-stream"})}).then(function (r) { return r.json(); }).then(function (o) { return o.hex === "00ff8020" + "0a00" && o.length === "6"; }));
rej(21, fetch("/echo", {method: "POST", body: new Uint8Array(70000)}));
(function () {
  var u = URL.createObjectURL(new Blob(["objurl"], {type: "text/plain"}));
  fetch(u).then(function (r) { return r.text().then(function (t) { return r.status === 200 && r.headers.get("content-type") === "text/plain" && t === "objurl" && /^blob:http:\/\/127\.0\.0\.1:\d+\/[0-9a-f-]{36}$/.test(u); }); })
    .then(function (g) { URL.revokeObjectURL(u); return g ? fetch(u).then(function () { return false; }, function (e) { return e instanceof TypeError; }) : false; })
    .then(function (v) { if (v) pass(10); else console.error("BLOBFAIL:10"); }, function (e) { console.error("BLOBFAIL:10:" + e); });
})();
ok(11, new Response(up).formData().then(function (g) {
  return g.get("title") === "café\r\nx" && g.get("up") instanceof File && g.get("up").name === "we\"ird.txt" && g.get("up").type === "text/plain" && g.getAll("up").length === 1;
}));
ok(12, new Response("a=1&a=2&b=%C3%A9", {headers: {"Content-Type": "application/x-www-form-urlencoded"}}).formData().then(function (g) { return g.getAll("a").join() === "1,2" && g.get("b") === "é"; }));
ok(13, new Response("blob me", {headers: {"content-type": "text/q"}}).blob().then(function (bl) { return bl instanceof Blob && bl.type === "text/q" && bl.size === 7; }));
rej(14, new Response("x").formData());
// redirect modes
fetch("/r302", {redirect: "manual"}).then(function (r) { return r.text().then(function (t) { return r.type === "opaqueredirect" && r.status === 0 && !r.ok && r.statusText === "" && t === "" && Array.from(r.headers).length === 0 && !r.redirected; }); })
  .then(function (v) { if (v) pass(15); else console.error("BLOBFAIL:15"); }, function (e) { console.error("BLOBFAIL:15:" + e); });
rej(16, fetch("/r302", {redirect: "error"}));
ok(17, fetch("/r302").then(function (r) { return r.json().then(function (o) { return r.redirected && r.status === 200 && o.final === 1 && /\/final$/.test(r.url); }); }));
ok(18, fetch("/r302", {redirect: "follow"}).then(function (r) { return r.redirected && r.status === 200; }));
(function () { var bad = 0; try { new Request("/x", {redirect: "nope"}); } catch (e) { bad = e instanceof TypeError ? 1 : 2; } if (bad === 1 && new Request("/x", {redirect: "manual"}).redirect === "manual" && new Request("/x").redirect === "follow") pass(19); else console.error("BLOBFAIL:19"); })();
ok(20, fetch("/r302", {method: "POST", body: "p=1", redirect: "manual"}).then(function (r) { return r.type === "opaqueredirect"; }));
</script></body></html>"""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        case = cls

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *args):
                pass

            def send(self, status, body, ctype="text/plain", extra=()):
                body = body.encode() if isinstance(body, str) else body
                self.send_response(status)
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(body)))
                for k, v in extra:
                    self.send_header(k, v)
                self.end_headers()
                self.wfile.write(body)

            def do_POST(self):
                n = int(self.headers.get("Content-Length") or 0)
                raw = self.rfile.read(n) if n else b""
                if self.path.split("?")[0] == "/r302":
                    self.send(302, "", extra=[("Location", "/final")])
                    return
                self.send(200, json.dumps({"method": "POST", "type": self.headers.get("Content-Type"), "body": raw.decode("utf-8", "replace"),
                                           "length": self.headers.get("Content-Length"), "hex": raw.hex()}), "application/json")

            def do_GET(self):
                path = self.path.split("?")[0]
                if path == "/blob.html":
                    self.send(200, case.BLOB, "text/html")
                elif path == "/ws.html":
                    self.send(200, case.WS_PAGE % {"WS": case.ws_port}, "text/html")
                elif path == "/worker.html":
                    self.send(200, case.WORKER_PAGE, "text/html")
                elif path == "/admission.html":
                    self.send(200, case.ADMISSION, "text/html")
                elif path == "/w/echo.js":
                    self.send(200, case.WORKER_ECHO, "text/javascript")
                elif path == "/w/lib.js":
                    self.send(200, "self.libValue = 42;", "text/javascript")
                elif path == "/w/lib2.js":
                    self.send(200, "self.lib2Value = self.libValue + 1;", "text/javascript")
                elif path == "/api/hello":
                    self.send(200, '{"hello":"world"}', "application/json")
                elif path == "/r302":
                    self.send(302, "", extra=[("Location", "/final")])
                elif path == "/final":
                    self.send(200, '{"final":1}', "application/json")
                else:
                    self.send(404, "nope")

        cls.web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        cls.web.daemon_threads = True
        threading.Thread(target=cls.web.serve_forever, daemon=True).start()
        cls.start_ws_server()

    @classmethod
    def tearDownClass(cls):
        cls.web.shutdown()
        cls.web.server_close()
        cls.ws_server.shutdown()
        cls.ws_server.server_close()

    def test_blob_formdata_and_redirect_modes(self):
        """File API (Blob, File, FileReader, object URLs), XHR Standard FormData with multipart/form-data (RFC 7578) request and
        response bodies, and the Fetch redirect modes error and manual (opaque-redirect filtered response)."""
        url = "http://127.0.0.1:%d/blob.html" % self.web.server_address[1]
        _, log = self.render(None, 320, 240, url=url, wait=2500)
        self.assertNotIn("Uncaught error in JS", log)
        failed = re.findall(r"BLOBFAIL:([^\n]*)", log)
        seen = {n for n in re.findall(r"BLOBTEST:(\d+)", log)}
        want = {str(n) for n in range(1, 22)}
        self.assertEqual(sorted(want - seen, key=int), [], "failed checks: %s" % failed)
        print("PASS Blob, File, FileReader, FormData, object URLs, multipart bodies, redirect error/manual (%d checks)" % len(seen), flush=True)

    # ---- WebSocket (RFC 6455) against a real local server ------------------------------------------------------------
    WS_PAGE = r"""<!doctype html><html><head><meta charset="utf-8"></head><body><script>
var WS = "ws://127.0.0.1:%(WS)d";
function pass(i) { console.error("WSTEST:" + i); }
function fail(i, m) { console.error("WSFAIL:" + i + ":" + m); }
document.cookie = "sid=abc123; path=/";
(function () {
  var ws = new WebSocket(WS + "/echo?x=1"), log = [];
  var states = [ws.readyState];
  var threw = false; try { ws.send("early"); } catch (e) { threw = e.name === "InvalidStateError"; }
  ws.onopen = function (e) { log.push("open:" + ws.readyState + ":" + (e instanceof Event) + ":" + (e.target === ws)); ws.send("héllo €"); ws.send(new Uint8Array([0, 1, 255]).buffer); ws.send(new Blob(["blob!"])); ws.send(new Uint8Array([7, 8])); };
  ws.binaryType = "arraybuffer";
  var got = [];
  ws.onmessage = function (e) {
    got.push(typeof e.data === "string" ? "s:" + e.data : "b:" + Array.from(new Uint8Array(e.data)).join("."));
    if (!(e instanceof MessageEvent) || e.origin !== "http://127.0.0.1:" + WS.split(":")[2]) fail(1, "event " + e.origin);
    if (got.length === 4) ws.close(1000, "done");
  };
  ws.onclose = function (e) {
    var ok = threw && states[0] === 0 && log.join() === "open:1:true:true" && got.join("|") === "s:héllo €|b:0.1.255|b:98.108.111.98.33|b:7.8" &&
      e instanceof CloseEvent && e.code === 1000 && e.reason === "done" && e.wasClean && ws.readyState === 3 && ws.url === WS + "/echo?x=1" && ws.protocol === "" && ws.extensions === "";
    if (ok) pass(1); else fail(1, JSON.stringify([threw, log, got, e.code, e.reason, e.wasClean, ws.readyState]));
  };
})();
(function () {
  var ws = new WebSocket(WS + "/proto", ["chat1", "chat2"]), msgs = [];
  ws.onmessage = function (e) { msgs.push(e.data); if (msgs.length === 2) { ws.close(); } };
  ws.onclose = function (e) {
    var ok = ws.protocol === "chat2" && msgs[0] === "origin:" + location.origin && /sid=abc123/.test(msgs[1]) && e.code === 1005 && e.wasClean && ws.bufferedAmount === 0;
    if (ok) pass(2); else fail(2, JSON.stringify([ws.protocol, msgs, e.code, e.wasClean]));
  };
})();
(function () {
  var ws = new WebSocket(WS + "/close"), ev = [];
  ws.onopen = function () { ws.send("bye"); };
  ws.onerror = function () { ev.push("error"); };
  ws.onclose = function (e) { ev.push("close:" + e.code + ":" + e.reason + ":" + e.wasClean); if (ev.join() === "close:4001:gone:true") pass(3); else fail(3, ev.join()); };
})();
(function () {
  var ws = new WebSocket(WS + "/ping"), m = [];
  ws.onmessage = function (e) { m.push(e.data); if (m.length === 1) ws.close(1000); };
  ws.onclose = function (e) { if (m.join() === "pong-ok" && e.wasClean) pass(4); else fail(4, m.join() + ":" + e.wasClean); };
})();
(function () {
  var ws = new WebSocket(WS + "/frag"), m = [];
  ws.onmessage = function (e) { m.push(e.data); ws.close(); };
  ws.onclose = function () { if (m.join() === "hello world") pass(5); else fail(5, m.join()); };
})();
(function () {
  var ws = new WebSocket(WS + "/bad"), ev = [];
  ws.onerror = function () { ev.push("error"); };
  ws.onmessage = function () { ev.push("message"); };
  ws.onclose = function (e) { if (ev.join() === "error" && e.code === 1006 && !e.wasClean) pass(6); else fail(6, ev.join() + ":" + e.code + ":" + e.wasClean); };
})();
(function () {
  var ws = new WebSocket(WS + "/reject"), ev = [];
  ws.onopen = function () { ev.push("open"); };
  ws.onerror = function () { ev.push("error"); };
  ws.onclose = function (e) { if (ev.join() === "error" && e.code === 1006 && !e.wasClean && ws.readyState === 3) pass(7); else fail(7, ev.join() + ":" + e.code); };
})();
(function () {
  var ws = new WebSocket(WS + "/big"), ev = [];
  ws.onmessage = function () { ev.push("message"); };
  ws.onerror = function () { ev.push("error"); };
  ws.onclose = function (e) { if (ev.join() === "error" && e.code === 1006) pass(8); else fail(8, ev.join() + ":" + e.code); };
})();
(function () {
  var bad = [];
  function t(f, name) { try { f(); bad.push("no throw " + name); } catch (e) { if (e.name !== name) bad.push(name + ":" + e.name); } }
  t(function () { new WebSocket("ftp://x/"); }, "SyntaxError");
  t(function () { new WebSocket("ws://x/#frag"); }, "SyntaxError");
  t(function () { new WebSocket("ws://exa mple/"); }, "SyntaxError");
  t(function () { new WebSocket(WS + "/echo", ["a", "a"]); }, "SyntaxError");
  t(function () { new WebSocket(WS + "/echo", ["bad name"]); }, "SyntaxError");
  var ws = new WebSocket(WS + "/echo");
  t(function () { ws.close(1001); }, "InvalidAccessError");
  t(function () { ws.close(1000, "x".repeat(124)); }, "SyntaxError");
  var ctor = WebSocket.CONNECTING === 0 && WebSocket.OPEN === 1 && WebSocket.CLOSING === 2 && WebSocket.CLOSED === 3 && ws.CLOSED === 3;
  ws.onclose = function () { if (!bad.length && ctor && ws.readyState === 3) pass(9); else fail(9, bad.join(";") + ":" + ctor); };
  ws.close();          // closing while connecting fails the connection: events follow asynchronously
  if (ws.readyState !== 2) fail(9, "state " + ws.readyState);
})();
(function () {
  var ws = new WebSocket("ws://127.0.0.1:1/nothing"), ev = [];
  ws.onerror = function () { ev.push("error"); };
  ws.onclose = function (e) { if (ev.join() === "error" && e.code === 1006 && !e.wasClean) pass(10); else fail(10, ev.join() + ":" + e.code); };
})();
(function () {
  var ws = new WebSocket(WS + "/echo"), big = "x".repeat(70000), got = 0;
  ws.onopen = function () { ws.send(big); ws.send(big + "y"); if (ws.bufferedAmount < 0) fail(11, "buffered"); };
  ws.onmessage = function (e) { got += e.data.length; if (got === 140001) ws.close(); };
  ws.onclose = function (e) { if (got === 140001 && e.wasClean) pass(11); else fail(11, got + ":" + e.code); };
})();
</script></body></html>"""

    @classmethod
    def start_ws_server(cls):
        import base64
        import hashlib
        import socketserver
        import struct

        case = cls
        GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

        class H(socketserver.BaseRequestHandler):
            def recv_exact(self, n):
                out = b""
                while len(out) < n:
                    chunk = self.request.recv(n - len(out))
                    if not chunk:
                        raise EOFError
                    out += chunk
                return out

            def send_frame(self, opcode, payload=b"", fin=True):
                head = bytes([(0x80 if fin else 0) | opcode])
                n = len(payload)
                if n < 126:
                    head += bytes([n])
                elif n < 65536:
                    head += bytes([126]) + struct.pack(">H", n)
                else:
                    head += bytes([127]) + struct.pack(">Q", n)
                self.request.sendall(head + payload)

            def read_frame(self):
                b0, b1 = self.recv_exact(2)
                n = b1 & 0x7f
                masked = b1 & 0x80
                if n == 126:
                    n = struct.unpack(">H", self.recv_exact(2))[0]
                elif n == 127:
                    n = struct.unpack(">Q", self.recv_exact(8))[0]
                mask = self.recv_exact(4) if masked else b""
                data = self.recv_exact(n)
                if masked:
                    data = bytes(c ^ mask[i & 3] for i, c in enumerate(data))
                case.ws_log.append(("frame", b0 & 0x0f, bool(masked)))
                return b0 & 0x0f, bool(b0 & 0x80), data

            def handle(self):
                self.request.settimeout(10)
                raw = b""
                while b"\r\n\r\n" not in raw:
                    chunk = self.request.recv(4096)
                    if not chunk:
                        return
                    raw += chunk
                head = raw.split(b"\r\n\r\n")[0].decode("latin-1")
                lines = head.split("\r\n")
                path = lines[0].split(" ")[1].split("?")[0]
                hdr = {}
                for line in lines[1:]:
                    k, _, v = line.partition(":")
                    hdr[k.strip().lower()] = v.strip()
                case.ws_log.append(("request", path, hdr))
                if path == "/reject":
                    self.request.sendall(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                    return
                accept = base64.b64encode(hashlib.sha1(hdr["sec-websocket-key"].encode() + GUID).digest()).decode()
                extra = ""
                if path == "/proto":
                    offered = [p.strip() for p in hdr.get("sec-websocket-protocol", "").split(",")]
                    extra = "Sec-WebSocket-Protocol: %s\r\n" % ("chat2" if "chat2" in offered else "none")
                self.request.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                      "Sec-WebSocket-Accept: %s\r\n%s\r\n" % (accept, extra)).encode())
                try:
                    if path == "/proto":
                        self.send_frame(1, ("origin:" + hdr.get("origin", "")).encode())
                        self.send_frame(1, ("cookie:" + hdr.get("cookie", "")).encode())
                    elif path == "/ping":
                        self.send_frame(9, b"hi")
                        op, fin, data = self.read_frame()
                        if op == 10 and data == b"hi":
                            self.send_frame(1, b"pong-ok")
                    elif path == "/frag":
                        self.send_frame(1, b"hello", fin=False)
                        self.send_frame(9, b"x")
                        self.send_frame(0, b" wor", fin=False)
                        self.send_frame(0, b"ld", fin=True)
                    elif path == "/bad":
                        self.send_frame(1, b"ok \xff\xfe")
                    elif path == "/big":
                        self.send_frame(2, b"\0" * (2 * 1024 * 1024))
                    while True:
                        op, fin, data = self.read_frame()
                        if op == 8:
                            self.send_frame(8, data)
                            return
                        if op in (1, 2) and path == "/echo":
                            self.send_frame(op, data)
                        elif op == 1 and path == "/close" and data == b"bye":
                            self.send_frame(8, struct.pack(">H", 4001) + b"gone")
                            self.read_frame()
                            return
                except (EOFError, OSError):
                    pass

        class S(socketserver.ThreadingTCPServer):
            allow_reuse_address = True
            daemon_threads = True

        cls.ws_log = []
        cls.ws_server = S(("127.0.0.1", 0), H)
        threading.Thread(target=cls.ws_server.serve_forever, daemon=True).start()
        cls.ws_port = cls.ws_server.server_address[1]

    def test_websocket(self):
        """WebSocket (RFC 6455) over the socket layer: handshake with Origin, cookies and subprotocols, masked client frames,
        text, binary and Blob messages, fragmentation with an interleaved ping, pong, the closing handshake in both directions,
        1006 for a refused or broken connection, UTF-8 and size checks, constructor validation."""
        url = "http://127.0.0.1:%d/ws.html" % self.web.server_address[1]
        _, log = self.render(None, 320, 240, url=url, wait=4000)
        self.assertNotIn("Uncaught error in JS", log)
        failed = re.findall(r"WSFAIL:([^\n]*)", log)
        seen = {n for n in re.findall(r"WSTEST:(\d+)", log)}
        want = {str(n) for n in range(1, 12)}
        self.assertEqual(sorted(want - seen, key=int), [], "failed checks: %s" % failed)
        requests = [e for e in self.ws_log if e[0] == "request"]
        self.assertTrue(requests and all(e[2].get("sec-websocket-version") == "13" and e[2].get("upgrade") == "websocket" for e in requests))
        frames = [e for e in self.ws_log if e[0] == "frame"]
        self.assertTrue(frames and all(e[2] for e in frames), "every client frame is masked")
        print("PASS WebSocket: %d checks against a local RFC 6455 server (%d requests, %d masked client frames)" % (len(seen), len(requests), len(frames)), flush=True)


    # ---- dedicated Workers --------------------------------------------------------------------------------------------
    ADMISSION = r"""<!doctype html><html><head><meta charset="utf-8"></head><body><script>
var made = [], err = "";
try { for (var i = 0; i < 6; i++) made.push(new Worker("/w/echo.js")); } catch (e) { err = e.name; }
console.error("WKADM:" + made.length + ":" + err);
made.forEach(function (w) { w.terminate(); });
setTimeout(function () {
  try { var w = new Worker("/w/echo.js"); console.error("WKADM2:ok"); w.terminate(); } catch (e) { console.error("WKADM2:" + e.name); }
}, 600);
</script></body></html>"""

    WORKER_ECHO = r"""console.error("WKLOG:start:" + typeof importScripts + ":" + self.name + ":" + location.pathname + ":" + typeof document + ":" + (self === globalThis));
self.counter = 0;
onmessage = function (e) {
  var d = e.data;
  if (d === null || typeof d !== "object" || !d.cmd) { postMessage({plain: d}); return; }
  if (d.cmd === "echo") postMessage({echo: d.value, doc: typeof self.document, win: typeof window});
  else if (d.cmd === "timers") {
    var n = 0, order = [];
    var id = setInterval(function () { n++; order.push("i" + n); if (n === 3) { clearInterval(id); postMessage({timers: order.join(), since: performance.now() > 0}); } }, 5);
    setTimeout(function () { order.push("t"); }, 1);
    Promise.resolve().then(function () { order.push("m"); });
    queueMicrotask(function () { order.push("q"); });
    order.push("sync");
  }
  else if (d.cmd === "fetch") fetch("/api/hello").then(function (r) { return r.json().then(function (o) { postMessage({fetched: o, status: r.status, ok: r.ok, ct: r.headers.get("content-type"), url: r.url}); }); }, function (e) { postMessage({fetchError: String(e)}); });
  else if (d.cmd === "import") { importScripts("/w/lib.js", "lib2.js"); postMessage({imp: self.libValue, imp2: self.lib2Value}); }
  else if (d.cmd === "importfail") { try { importScripts("/w/nothing.js"); postMessage("no throw"); } catch (e) { postMessage({importError: e.name}); } }
  else if (d.cmd === "error") throw new Error("boom " + d.n);
  else if (d.cmd === "busy") { var end = Date.now() + d.ms; while (Date.now() < end) { } postMessage("busy-done"); }
  else if (d.cmd === "close") { postMessage("closing"); close(); postMessage("after-close"); setTimeout(function () { postMessage("late"); }, 5); }
  else if (d.cmd === "misc") postMessage({uuid: crypto.randomUUID().length, rnd: crypto.getRandomValues(new Uint8Array(4)).length, enc: new TextEncoder().encode("é").length, dec: new TextDecoder().decode(new Uint8Array([195, 169])), b64: btoa("hi") + atob("aGk="), sc: structuredClone({a: [1, 2]}).a[1], nav: typeof navigator.userAgent, loc: location.origin, ua: self.name});
  else if (d.cmd === "count") postMessage({count: ++self.counter});
};
self.addEventListener("message", function (e) { if (e.data && e.data.cmd === "count") self.counter += 100; });
"""
    WORKER_PAGE = r"""<!doctype html><html><head><meta charset="utf-8"></head><body><script>
function pass(i) { console.error("WKTEST:" + i); }
function fail(i, m) { console.error("WKFAIL:" + i + ":" + m); }
function viaWorker(w, msg, pred, i, timeout) {
  return new Promise(function (resolve, reject) {
    var h = function (e) { if (pred(e.data)) { w.removeEventListener("message", h); resolve(e.data); } };
    w.addEventListener("message", h);
    w.postMessage(msg);
  });
}
var w1 = new Worker("/w/echo.js", {name: "wk1"});
// 2: messages posted before the worker script has loaded are queued, in order
var early = [];
w1.addEventListener("message", function (e) { if (e.data && e.data.plain !== undefined) early.push(e.data.plain); });
w1.postMessage(1); w1.postMessage("two"); w1.postMessage({cmd: "count"}); w1.postMessage(null);
setTimeout(function () { if (early.join() === "1,two,") pass(2); else fail(2, early.join()); }, 1500);
// 1: structured clone round trip, both ways
var cyc = {name: "c", re: /x/g}; cyc.self = cyc;
var big = {s: "hé€", n: -0.5, b: true, u: undefined, nl: null, d: new Date(86400000), r: /a+b/gi, m: new Map([[1, {x: 1}], ["k", [2]]]), st: new Set([1, "a"]),
  ab: new Uint8Array([1, 2, 3]).buffer, ta: new Float64Array([1.5, 2.5]), bi: 12345678901234567890n, arr: [1, , 3]};
viaWorker(w1, {cmd: "echo", value: big}, function (d) { return d && d.echo !== undefined; }).then(function (d) {
  var v = d.echo;
  var ok = v.s === big.s && v.n === -0.5 && v.b === true && "u" in v && v.u === undefined && v.nl === null && v.d instanceof Date && v.d.getTime() === 86400000 && v.r instanceof RegExp && v.r.source === "a+b" && v.r.flags === "gi" &&
    v.m instanceof Map && v.m.get(1).x === 1 && v.m.get("k")[0] === 2 && v.st instanceof Set && v.st.has("a") && new Uint8Array(v.ab).join() === "1,2,3" && v.ta instanceof Float64Array && v.ta[1] === 2.5 &&
    v.bi === 12345678901234567890n && v.arr.length === 3 && v.arr[2] === 3 &&
    d.doc === "undefined" && d.win === "undefined" && v !== big;
  if (ok) pass(1); else fail(1, JSON.stringify(Object.keys(v)));
}, function (e) { fail(1, e); });
// 18: a cyclic object keeps its cycle, also with a RegExp in the same message (the structured clone of round 5 does not use the engine's serialiser)
viaWorker(w1, {cmd: "echo", value: cyc}, function (d) { return d && d.echo !== undefined && d.echo.name === "c"; }).then(function (d) { if (d.echo.self === d.echo && d.echo !== cyc && d.echo.re instanceof RegExp && d.echo.re.source === "x") pass(18); else fail(18, "cycle"); });
// 3: timers and microtasks in the worker
viaWorker(w1, {cmd: "timers"}, function (d) { return d && d.timers !== undefined; }).then(function (d) {
  if (d.timers === "sync,m,q,t,i1,i2,i3" && d.since) pass(3); else fail(3, d.timers);
});
// 5: fetch from the worker is answered by the page
viaWorker(w1, {cmd: "fetch"}, function (d) { return d && (d.fetched || d.fetchError); }).then(function (d) {
  if (d.fetched && d.fetched.hello === "world" && d.status === 200 && d.ok && /json/.test(d.ct) && /\/api\/hello$/.test(d.url)) pass(5); else fail(5, JSON.stringify(d));
});
// 6: importScripts (the page answers; relative URLs resolve against the worker script)
viaWorker(w1, {cmd: "import"}, function (d) { return d && d.imp !== undefined; }).then(function (d) { if (d.imp === 42 && d.imp2 === 43) pass(6); else fail(6, JSON.stringify(d)); });
viaWorker(w1, {cmd: "importfail"}, function (d) { return d && d.importError; }).then(function (d) { if (d.importError === "NetworkError") pass(16); else fail(16, JSON.stringify(d)); });
// 7: an uncaught exception reaches the Worker object as an ErrorEvent; the worker keeps running
(function () {
  var w = new Worker("/w/echo.js"), errs = [];
  w.onerror = function (e) { errs.push((e instanceof ErrorEvent) + ":" + e.message + ":" + /echo\.js$/.test(e.filename)); e.preventDefault(); };
  w.postMessage({cmd: "error", n: 1}); w.postMessage({cmd: "error", n: 2});
  viaWorker(w, {cmd: "count"}, function (d) { return d && d.count !== undefined; }).then(function (d) {
    if (errs.length === 2 && errs[0] === "true:boom 1:true" && errs[1] === "true:boom 2:true" && d.count === 1) pass(7); else fail(7, errs.join("|") + ":" + JSON.stringify(d));
    w.terminate();
  });
})();
// 8: a busy worker does not block the page
(function () {
  var w = new Worker("/w/echo.js"), ticks = 0, done = false;
  var iv = setInterval(function () { ticks++; }, 20);
  viaWorker(w, {cmd: "busy", ms: 700}, function (d) { return d === "busy-done"; }).then(function () {
    clearInterval(iv); if (ticks >= 8) pass(8); else fail(8, "ticks " + ticks); w.terminate();
  });
})();
// 9: terminate stops a runaway worker; nothing follows, further posts are silent
(function () {
  var w = new Worker("/w/echo.js"), got = [];
  w.onmessage = function (e) { got.push(e.data); };
  w.postMessage({cmd: "busy", ms: 600000});
  setTimeout(function () {
    w.terminate(); w.postMessage({cmd: "count"}); w.terminate();
    setTimeout(function () { if (got.length === 0) pass(9); else fail(9, JSON.stringify(got)); }, 600);
  }, 700);
})();
// 10: close() inside the worker ends it (a message posted before close() still arrives)
(function () {
  var w = new Worker("/w/echo.js"), got = [];
  w.onmessage = function (e) { got.push(e.data); };
  w.postMessage({cmd: "close"});
  setTimeout(function () { w.postMessage({cmd: "count"}); }, 500);
  setTimeout(function () { if (got.join() === "closing,after-close") pass(10); else fail(10, got.join()); }, 1200);
})();
// 11: DataCloneError
(function () {
  var w = new Worker("/w/echo.js"), r = [];
  try { w.postMessage(function () {}); } catch (e) { r.push(e.name + ":" + e.code + ":" + (e instanceof DOMException)); }
  try { w.postMessage({n: document.body}); } catch (e) { r.push(e.name); }
  try { w.postMessage(Symbol("s")); } catch (e) { r.push(e.name); }
  var bad = 0; try { w.postMessage(); } catch (e) { bad = e instanceof TypeError ? 1 : 2; }
  if (r.join() === "DataCloneError:25:true,DataCloneError,DataCloneError" && bad === 1) pass(11); else fail(11, r.join() + ":" + bad);
  w.terminate();
})();
// 12: constructor policy: same-origin only; a missing script reports an error event
(function () {
  var r = [];
  try { new Worker("http://127.0.0.1:1/other.js"); r.push("no throw"); } catch (e) { r.push(e.name); }
  try { new Worker("data:text/javascript,1"); r.push("no throw"); } catch (e) { r.push(e.name); }
  try { new Worker(); } catch (e) { r.push(e instanceof TypeError ? "TypeError" : e.name); }
  var w = new Worker("/w/missing.js"), msg = "";
  w.onerror = function (e) { msg = e.message; e.preventDefault(); };
  setTimeout(function () { if (r.join() === "SecurityError,SecurityError,TypeError" && /404/.test(msg)) pass(12); else fail(12, r.join() + ":" + msg); }, 1000);
})();
// 13: a worker from a blob: URL, and a module worker
(function () {
  var url = URL.createObjectURL(new Blob(["onmessage = function (e) { postMessage('blob:' + e.data + ':' + typeof importScripts); };"], {type: "text/javascript"}));
  var w = new Worker(url);
  w.onmessage = function (e) { if (e.data === "blob:hi:function") pass(13); else fail(13, e.data); w.terminate(); };
  w.postMessage("hi");
  var m = new Worker(URL.createObjectURL(new Blob(["const x = 6 * 7; export {}; onmessage = (e) => postMessage(e.data + x);"], {type: "text/javascript"})), {type: "module"});
  m.onmessage = function (e) { if (e.data === "m42") pass(14); else fail(14, e.data); m.terminate(); };
  m.postMessage("m");
})();
// 15: the worker global scope
viaWorker(w1, {cmd: "misc"}, function (d) { return d && d.uuid !== undefined; }).then(function (d) {
  if (d.uuid === 36 && d.rnd === 4 && d.enc === 2 && d.dec === "é" && d.b64 === "aGk=hi" && d.sc === 2 && d.nav === "string" && d.loc === location.origin && d.ua === "wk1") pass(15); else fail(15, JSON.stringify(d));
});
// 17: two workers are independent (own global state)
(function () {
  var a = new Worker("/w/echo.js"), b = new Worker("/w/echo.js"), ra = [], rb = [];
  a.onmessage = function (e) { ra.push(e.data.count); }; b.onmessage = function (e) { rb.push(e.data.count); };
  a.postMessage({cmd: "count"}); a.postMessage({cmd: "count"}); b.postMessage({cmd: "count"});
  setTimeout(function () { if (ra.join() === "1,102" && rb.join() === "1" && a !== b) pass(17); else fail(17, ra.join() + "/" + rb.join()); a.terminate(); b.terminate(); }, 1000);
})();
</script></body></html>"""

    def test_worker_admission(self):
        """The JS admission ledger bounds the workers: each reserves its heap (2 MiB) before its thread starts and returns it when
        the thread has ended. With 48 MiB free (a budget of 6 MiB for all JavaScript) the page gets fewer than six."""
        url = "http://127.0.0.1:%d/admission.html" % self.web.server_address[1]
        _, log = self.render(None, 320, 240, url=url, wait=1800, env={"CIUKI_NETSURF_FREE_BYTES": str(48 << 20)})
        first = re.search(r"WKADM:(\d+):(\w*)", log)
        self.assertIsNotNone(first, log[-1500:])
        made = int(first.group(1))
        self.assertTrue(1 <= made <= 3 and first.group(2) == "QuotaExceededError", first.group(0))
        self.assertIn("WKADM2:ok", log)
        print("PASS Worker admission: %d workers admitted by a 6 MiB JS budget, the next one refused, the ledger returned after terminate" % made, flush=True)

    def test_worker(self):
        """Dedicated Workers: a second QuickJS-ng runtime in its own thread (HTML 10.2): structured clone both ways, queued
        messages, timers and microtasks, fetch and importScripts answered by the page, error events, a busy worker that does
        not block the page, terminate and close, blob: and module workers, constructor policy."""
        url = "http://127.0.0.1:%d/worker.html" % self.web.server_address[1]
        _, log = self.render(None, 320, 240, url=url, wait=4500, env={"CIUKI_NETSURF_FREE_BYTES": str(512 << 20)})
        self.assertNotIn("Uncaught error in JS", log)
        failed = re.findall(r"WKFAIL:([^\n]*)", log)
        seen = {n for n in re.findall(r"WKTEST:(\d+)", log)}
        want = {str(n) for n in range(1, 19)} - {"4"}
        self.assertEqual(sorted(want - seen, key=int), [], "failed checks: %s" % failed)
        self.assertIn("WKLOG:start:function:wk1:/w/echo.js:undefined:true", log)
        print("PASS Worker: %d checks (clone, timers, fetch, importScripts, errors, terminate, close, blob/module)" % len(seen), flush=True)


# fx-browser2-ui (2026-11-18): reviewed frames of the new browser controls (tab strip, toolbar,
# address box, suggestions, status bar) in English and Italian, XRGB8888 SHA-256 of the toolkit
# render. CIUKI_B7_SHOTS=<dir> keeps PNG review copies. An unpinned frame prints its digest.
CHROME_UI_FRAMES = {
    'lib-bookmarks-en-1024': '59192f43a094c7aa9565a0cd76a8fa419ba4f555f9326829edf83c708e9dabb1',
    'lib-bookmarks-en-800': '0e4095f119f7b34aca12fb18567c6725f0f3c59e797108370c3d35c8a9c36584',
    'lib-bookmarks-it-1024': '6effcd7b0888af8a9fcc9f4f0c63816099a41b8c1c69c402d13216f65a93d24b',
    'lib-bookmarks-it-800': '68e71fd753046fa499b10954a12d489f38ce7045886d5fec9ec792a494ce4191',
    'lib-downloads-en-1024': '97cf99b8919591e9724f690d53d76c82742af62bd7e124a1b381398c79169ce5',
    'lib-downloads-en-800': '36738fa0402c6b815a4f57d8cd5f776fe28c0ad2e73237a1cb20da90ff19a2ca',
    'lib-downloads-it-1024': '63a4078e8c0266b336b54408a83d58d33ce850325629d90799fc282372bc60db',
    'lib-downloads-it-800': '4f029bc91c81bc5c74072e55df38319e4cf2089a4e470e5b34754c8aad5adf22',
    'lib-empty-en-1024': '3fa2b2915b459c4579e96f2a9f6fa76d9e6cff32f306fd7175f59651d28a0650',
    'lib-empty-en-800': '189554a26701b530d6892e4451d059d05018011cf8e556364255b413b727adcb',
    'lib-empty-it-1024': 'c564bc916c5d90e66103b83a6098291285c9874912e3c7071d5b2377ef1a6a97',
    'lib-empty-it-800': 'cc9023aef4327d7582d9024c6da3e626746bc3656114c644b4e67f41abbf1c17',
    'lib-history-en-1024': '25eae14a20932b95043d395a55d32a7c69eb38de49d0d3c6b59bb7c4800fc758',
    'lib-history-en-800': '1b66d912e1a6fac031a2a2f228577bd1444efdbe843a32aaeb57ca3c382fe3d4',
    'lib-history-it-1024': '6e1e601deb59b4ec61508742a5ab7fd4263668481b0cf77b4ff430dab64ca65f',
    'lib-history-it-800': '23620001b392f0c176bfd7eae56d53b2d204be75719db41beab53e790d5b8426',
    'lib-move-en-1024': '4242c5f235d02a9606b1769010d146714dcc5b160cb69af55e4c841ff6c1142b',
    'lib-move-en-800': '7a52226a92dab736053a9a97ad037827e44fb05ffb1098e3a318c48e4b0e071b',
    'lib-move-it-1024': '8d9ea6bee0af6293acbf1d2782b1ee045562fe11dedc4fb06ab2d3445c7f89ed',
    'lib-move-it-800': '4ba5c8139f8d1e75c9d8bf638b0a55d28d9f7f42b7b4826a56e431f3f6863b97',
    'many-en-1024': '36af476ca5ed2c154d2f3a6aab80c7caad7a066ef7c9263e6bc6d1e3b133b787',
    'many-en-800': '12fa39483967e374240bdb286e04506c64ea584005232be23d3d281524f87e36',
    'many-it-1024': 'd9a5f77051453d9a612e0e03a94c6064b05ee38efae77ec66db56f6850474cc7',
    'many-it-800': '1811c2e33bac7a9c2a749ec59b747fd55498c7aa02aee76b057f9c28bb7dd2b7',
    'single-en-1024': 'a6eb5c2bed8fb57708184b1da8f77097e16598fe017c1e71acbfb534f286be63',
    'single-en-800': '00b2d4323e9502787dd5a025cb46650fd90e27e3e38254480aecdaaa926f361f',
    'single-it-1024': 'de4795afa3cb179ea30b00f462b2fbf122f47492389fe4ca6302394d6d965903',
    'single-it-800': '210e35919b850ef8973a810a1ebf1b6a10cc9117e788a385dc6f4971aab14bf1',
    'suggest-en-1024': 'e49d231a7d4f3e51d266b41d5d2ebc9e9a3f4f72699075aa0325e7c3210c6f05',
    'suggest-en-800': 'c438c06f3c9185c279581c920211ca6124bd90c9a974ae2b3afaaf064bcd5f19',
    'suggest-it-1024': 'f4ec09f70e701ffb570b6c6e3a4ff37c513f2a9d23c980f53ebef8dff9a82176',
    'suggest-it-800': '9d523c7c2f443548ae6f08fb693b3b3a78ee303fec1c001e74dc2be18fe117f4',
    'tabs-en-1024': '8cc8e4ef5ca79b5a4ec9841ea2273987ffaee2d413f3b66d521d6f3408b45d38',
    'tabs-en-800': 'bb11afa6e4648f01cb8a986e1ad69469dd4ef3d61daedc2cef12d9f6f8b42dab',
    'tabs-it-1024': '7d977a28c164bf87e41c0e706adb9185ec675c9c76866bc976c8ba277e431d7e',
    'tabs-it-800': 'f6e10d5628b957a69e0e347776d8d23b518ac6ea306d449476cb242d865beef9',
    'icons-en-1024': 'd2a95f148d296ded344dc81f2f673d26dea282dd8bf23a38a18405dff27b01ea',
    'icons-en-800': '7160d935b4a69bc864147be390fbfef3d9380a66350f4f231adf7e1213667808',
    'icons-it-1024': 'fd7cc4182fe5d367e85c4130bfd9fbff08cb0f655868f5327a6f2de5bbf7dda5',
    'icons-it-800': 'ecb847885d6ca90f00678a5ce4aa0958d5e33b4bcaecf0ba4d645bdc25b6e780',
    'unloaded-en-1024': '97cf49d1427122afbf286dfda8555c0f761b1b1b24c7b51eb82a6b159d0b5a60',
    'unloaded-en-800': '0f2d1bab4f6c7762d012a208567411de112d8732a26d03662c4089309eb30ade',
    'unloaded-it-1024': 'e4b189109dd6dae8f82b219f6c00f6117cc357368d2bb397e86d54da08e17a29',
    'unloaded-it-800': '616c29c620708d5d85e7d95915c831243ac5a2d18f939fb4e9f7aaea6a806612',
}
CHROME_UI_PIN = "PIN-FROM-FIRST-RUN"


class ChromeUiTests(unittest.TestCase):
    """The tab list, the suggestions, the easing and the controls' frames."""

    @classmethod
    def setUpClass(cls):
        import hashlib
        import importlib.util
        cls.hashlib = hashlib
        cls.out = ROOT / "build/host/netsurf-browser2"
        cls.out.mkdir(parents=True, exist_ok=True)

        def load(name, path):
            spec = importlib.util.spec_from_file_location(name, path)
            module = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(module)
            return module
        icons = load("b2ui_icons", ROOT / "tests/host/desktop/icon_assets.py")
        cls.l10n = load("b2ui_l10n", ROOT / "scripts/l10n.py")
        toolkit = [f"apps/libdeskui/{n}.c" for n in
                   "draw widgets list menu dialog controls commdlg textarea icons icon_map iconx fileicon".split()]
        toolkit += ["apps/desktop/compositor.c", "apps/desktop/theme.c"]
        cls.binary = cls.out / "chrome-ui-test"
        subprocess.run([
            "nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-pthread",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
            "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"),
            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT), "-I", str(ROOT / "sdk/netsurf/port"),
            *icons.defines(), str(HERE / "chrome_ui_test.c"), str(ROOT / "sdk/netsurf/port/chrome_ui.c"),
            str(ROOT / "sdk/netsurf/port/tabs.c"), str(ROOT / "sdk/netsurf/port/suggest.c"),
            str(ROOT / "sdk/netsurf/port/library.c"),
            *(str(ROOT / t) for t in toolkit), "-o", str(cls.binary)], check=True, cwd=ROOT)

    def test_scrollbar_is_the_toolkits(self):
        """nsband round 2: the browser's page scroll bars are libdeskui's (real frames at 800x700 and 640x480, every theme)."""
        toolkit = [f"apps/libdeskui/{n}.c" for n in
                   "draw widgets list menu dialog controls commdlg textarea icons icon_map iconx fileicon".split()]
        toolkit += ["apps/desktop/compositor.c", "apps/desktop/theme.c"]
        import importlib.util
        binary = self.out / "scrollbar-test"
        spec = importlib.util.spec_from_file_location("b2sb_icons", ROOT / "tests/host/desktop/icon_assets.py")
        module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module)
        subprocess.run([
            "nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-pthread",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
            "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"),
            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT), "-I", str(ROOT / "sdk/netsurf/port"),
            *module.defines(), str(HERE / "scrollbar_test.c"), str(ROOT / "sdk/netsurf/port/scrollbar.c"),
            *(str(ROOT / t) for t in toolkit), "-o", str(binary)], check=True, cwd=ROOT)
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("scrollbar frames ok", result.stdout)

    def run_binary(self, *args, env=None):
        base = {k: v for k, v in os.environ.items()
                if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_SETTINGS", "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
        base["ASAN_OPTIONS"] = "detect_leaks=0"
        base.update(env or {})
        result = subprocess.run([str(self.binary), *args], capture_output=True, text=True, timeout=120, env=base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_units(self):
        self.assertIn("chrome_ui unit ok", self.run_binary("unit"))

    def test_library_model(self):
        self.assertIn("chrome_ui library ok", self.run_binary("library"))

    def test_interaction(self):
        self.assertIn("chrome_ui interact ok", self.run_binary("interact"))

    def test_frames_english_and_italian(self):
        shots = os.environ.get("CIUKI_B7_SHOTS")
        with tempfile.TemporaryDirectory(prefix="b7ui-", dir=self.out) as temp:
            folder = Path(temp)
            self.l10n.compile_all(ROOT, folder / "locale")
            languages = {"en": {"LC_ALL": "C"},
                         "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": str(folder / "locale")}}
            digests = {}
            for size in ((800, 600), (1024, 768)):
                for scenario in ("single", "tabs", "suggest", "many", "unloaded", "icons", "lib-bookmarks", "lib-move", "lib-history", "lib-downloads", "lib-empty"):
                    pair = {}
                    for language, env in languages.items():
                        target = folder / f"{scenario}-{language}-{size[0]}.xrgb"
                        self.run_binary("frame", str(size[0]), str(size[1]), str(target), scenario, env=env)
                        raw = target.read_bytes()
                        self.assertEqual(len(raw), size[0] * size[1] * 4)
                        pair[language] = raw
                        digests[f"{scenario}-{language}-{size[0]}"] = self.hashlib.sha256(raw).hexdigest()
                        if shots:
                            from PIL import Image
                            Path(shots).mkdir(parents=True, exist_ok=True)
                            Image.frombytes("RGB", size, raw, "raw", "BGRX").save(Path(shots) / f"{scenario}-{language}-{size[0]}.png")
                    self.assertNotEqual(pair["en"], pair["it"], f"{scenario} {size}")
            if os.environ.get("CIUKI_B7_PRINT"):
                import json
                print("B7-DIGESTS", json.dumps(digests, indent=1, sort_keys=True))
            fresh = {k: v for k, v in digests.items() if CHROME_UI_FRAMES.get(k, CHROME_UI_PIN) == CHROME_UI_PIN}
            if fresh:
                import json
                print("PIN-FROM-FIRST-RUN", json.dumps(fresh, indent=1, sort_keys=True))
            self.assertEqual({k: v for k, v in digests.items() if k in CHROME_UI_FRAMES},
                             {k: v for k, v in CHROME_UI_FRAMES.items() if k in digests})


if __name__ == "__main__":
    unittest.main()

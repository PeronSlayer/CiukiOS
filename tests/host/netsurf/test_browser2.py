"""fx-browser2: modern CSS in the real NetSurf host build, offline.

Each stage of docs/directives/fx-browser2-*.md adds one test class here.
Fixtures are small derived pages (no site bytes); the frame is the real
framebuffer capture of the host browser (NetSurf "ram" surface).
"""
import os
import re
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

    def render(self, html, width=640, height=480, files=None, fragment="", scroll=0, wait=0):
        with tempfile.TemporaryDirectory(dir=self.out) as directory:
            directory = Path(directory)
            page, capture = directory / "page.html", directory / "page.xrgb"
            page.write_text(html)
            for name, data in (files or {}).items():
                target = directory / name
                if isinstance(data, bytes):
                    target.write_bytes(data)
                else:
                    target.write_text(data)
            result = subprocess.run([
                self.base / "stage/Programs/netsurf", "-w", str(width), "-h", str(height),
                "-f", "ram", "--ciuki-resources=" + str(self.base / "stage/system/netsurf"),
                "--ciuki-profile=" + str(directory / "profile"),
                "--ciuki-capture=" + str(capture), "--ciuki-capture-scroll=%d" % scroll, "--ciuki-capture-wait=%d" % wait,
                page.as_uri() + fragment
            ], capture_output=True, text=True, timeout=60)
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
        near(frame.size(0x008080)[1], int(height / 100 + 0.5) * 10, "10vh")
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
        flags = ["-m32", "-O2", "-march=pentiumpro", "-mno-sse", "-mno-sse2", "-mno-mmx", "-fno-strict-aliasing", "-g"]
        binary = self.build("qjs-i686", flags)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=120)
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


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
                for scenario in ("single", "tabs", "suggest", "many", "unloaded", "lib-bookmarks", "lib-move", "lib-history", "lib-downloads", "lib-empty"):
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

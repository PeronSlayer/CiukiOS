"""fx-nsresponsive: the browser never freezes the system; the page context menu.

Host evidence for docs/directives/fx-nsresponsive.md:

* TurnTests run the real host NetSurf build (sdk/netsurf/build.py, host=True)
  on a heavy page (generated here: 60 sections, tables, lists, 1,500 CSS
  rules, pictures and an inline script; with CIUKI_NETSURF_SITE_SNAPSHOTS
  also the owner's untracked alcybercloud.it captures) on the T23 cost model
  (--ciuki-clock-scale=32, CPU clock). The "[netsurf] turns" exit record
  gives the longest UI turn and its phases (sdk/netsurf/port/responsive.h).
  Bounds: fetch pump, input, redraw and present slices stay under two 60 Hz
  frames, box construction slices under 12 ms, and every long turn is a
  layout pass (the one slice NetSurf cannot interrupt, reported with its
  length); the background step (THREAD_PRIORITY_BELOW_NORMAL) is taken for
  every fetch-pump and scheduler phase and dropped before every input wait.
  The code before fx-nsresponsive (CIUKI_NETSURF_TURN_PRIORITY=0, the same
  binary) never lowers the step: the negative control fails the priority
  bound.
* The pointer/input latency bound is the kernel's: tests/host/
  scheduler_priorities_test.c raw_input_test (run by test_kernel_latency.py)
  replays the T23 page load with and without the raw-input reader boost.
* LoadTurnTests (round 3, T23 da2b6d17): the "[netsurf] work", "jscache" and
  "turn top" exit records split the longest turns by kind of work; a 790 KB
  module batch (the 1,264 ms T23 turn) is compiled on the background worker
  and the start page reads the prewarmed web.js; CIUKI_NETSURF_JS_CACHE=0 is
  the negative control. JsBytecodeTests run js_bytecode_test.c (cache keys,
  line numbers, toString, jobs, joins, budget) under ASan/UBSan.
* Round 4 (lead decision 2026-11-19: no browser turn over 12 ms): slice
  points in the long synchronous work (responsive.h) end the turn after
  CIUKI_TURN_SLICE_NS; turns over CIUKI_TURN_BUDGET_NS are traced
  (CIUKI_NETSURF_TURN_TRACE_US). SliceTests bound every turn of the start
  page, the Wikipedia-shaped page with the 790 KB module batch and the
  ignored Wikipedia capture, prove the painted frame identical with and
  without slices, and use CIUKI_NETSURF_TURN_SLICES=0 (the round 3 code) as
  the negative control. Browser area round 2: the twin touches its window
  surface at creation as CiukiOS does (no first-paint exception), and the
  font library, the QuickJS tokenisers and arena allocator are slice points.
* Browser area round 3 (lead decision 2026-11-20): YieldTests. Every due
  slice point outside plotting, libfont and the profile runs a yield turn
  (responsive.h) that handles the chrome's input and PING without touching
  the content; the host stand-in (CIUKI_NETSURF_YIELD_PROBE=1) proves the
  layout gap and the whole-load gap between two input-handling turns within
  the turn bound, the frames identical, and CIUKI_NETSURF_TURN_YIELD=0 (the
  round 2 code: input waited for the whole pass) as the negative control.
* Browser area round 4 (lead decision 2026-11-20: no input lag at all):
  AsyncTests. CIUKI_NETSURF_INPUT_PROBE plays input into the real front end
  during a layout pass of the loaded page: the wheel and a scroll-bar drag
  move the last painted frame in the yield turn (frames checked pixel by
  pixel, input-to-frame lag within one 60 Hz frame of the T23 model, the
  page after the pass identical to the same scroll without input), Stop
  cuts the pass at its next slice point (and the page recovers), and a
  click queued before a scroll opens the link the user saw. Negative
  controls: CIUKI_NETSURF_TURN_ASYNC=0, CIUKI_NETSURF_TURN_CANCEL=0,
  CIUKI_NETSURF_ASYNC_LAG=0.
* Browser area round 5 (lead decisions 2026-11-20): Round5Tests. The strips
  a scroll of the last frame uncovers take the page's canvas colour
  (CIUKI_NETSURF_ASYNC_BG=0: white), the horizontal wheel scrolls the last
  frame (CIUKI_NETSURF_TURN_ASYNC=0: it waits), Stop cuts a plain-text pass
  (CIUKI_NETSURF_TURN_CANCEL=0: it waits), a cut page is repainted when the
  navigation away ends without replacing it (CIUKI_NETSURF_CUT_RESUME=0: the
  stale frame stays), a cut pass leaves no state (CIUKI_NETSURF_CUT_RESET=0:
  round 4's lost spaces), and Bookmarks.html replaced by another window is
  parsed off the UI thread into the hotlist the UI thread's reader builds
  (CIUKI_NETSURF_BOOKMARKS_THREAD=0: read on the UI thread).
* ContextMenuTests build sdk/netsurf/port/context_menu.c with the toolkit and
  check every hit combination, keyboard and pointer interaction and rendered
  frames, in English and Italian.
"""
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
import urllib.parse

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
MS = 1000  # microseconds
# fx-nsresponsive round 4 bounds (T23 model): the turn budget is 12 ms
# (responsive.h CIUKI_TURN_BUDGET_NS). A turn ends at the first slice point
# after CIUKI_TURN_SLICE_NS (6 ms); the longest steps left between two slice
# points are 4-7 ms of the model (browser area round 2: a face file opened
# during a layout, the first step of a scheduler callback). The host clock is
# the UI thread's CPU time x32, so host noise (cache and frequency effects)
# is magnified too: the bound allows 50 % over the budget, and the traces
# list every turn over the budget itself.
WORK_TURN_US = 18 * MS
MAX_TURN_US = 18 * MS


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def heavy_page(folder):
    """A deterministic heavy page in the shape of an encyclopedia main page."""
    words = ("lorem ipsum dolor sit amet consectetur adipiscing elit sed do eiusmod tempor "
             "incididunt ut labore et dolore magna aliqua").split()
    state = [7]

    def rnd(n):
        state[0] = (state[0] * 1103515245 + 12345) & 0x7fffffff
        return state[0] % n
    css = [f".c{i} .d{i % 37} > a:hover, #s{i} p.t{i % 11}{{color:#{rnd(1 << 24):06x};margin:{i % 9}px {i % 5}px;"
           f"padding:{i % 7}px;border:1px solid #{rnd(1 << 24):06x}}}" for i in range(1500)]
    (folder / "heavy.css").write_text("\n".join(css))
    body = []
    for s in range(60):
        body.append(f'<h2 id="s{s}">Section {s}</h2><table class="c{s}"><tr>' +
                    "".join("<td>" + " ".join(words[rnd(len(words))] for _ in range(6)) + "</td>" for _ in range(6)) +
                    "</tr></table>")
        for p in range(12):
            body.append(f'<p class="t{p}">' + " ".join(
                (f'<a href="#s{rnd(60)}">{words[rnd(len(words))]}</a>' if rnd(10) == 0 else words[rnd(len(words))])
                for _ in range(60)) + "</p>")
        body.append("<ul>" + "".join("<li>" + " ".join(words[rnd(len(words))] for _ in range(8)) + "</li>"
                                     for _ in range(10)) + "</ul>")
        if s % 6 == 0:
            body.append(f'<img src="large.jpg" width="320" height="200" alt="photo {s}"><img src="disc.png" alt="disc">')
    for name in ("large.jpg", "disc.png"):
        (folder / name).write_bytes((HERE / "fixtures/fx24" / name).read_bytes())
    page = folder / "heavy.html"
    page.write_text('<!doctype html><html><head><title>Heavy page</title><link rel="stylesheet" href="heavy.css">'
                    '</head><body>' + "\n".join(body) +
                    '<script>var t=0;for(var i=0;i<200000;i++){t+=i%7;}document.title="Heavy page";</script>'
                    '</body></html>')
    return page


def records(text):
    turns = re.search(r"\[netsurf\] turns (.*)", text)
    exit_line = re.search(r"\[netsurf\] exit (.*)", text)
    assert turns and exit_line, text[-3000:]
    fields = dict(re.findall(r"(\w+)=(\w+)", turns.group(1)))
    fields.update({"exit_" + k: v for k, v in re.findall(r"(\w+)=(\w+)", exit_line.group(1))})
    long_turns = [dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", m))
                  for m in re.findall(r"\[netsurf\] turn long (.*)", text)]
    return fields, long_turns


class TurnTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        load("netsurf_recipe_responsive", ROOT / "sdk/netsurf/build.py").build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf-responsive"
        cls.out.mkdir(parents=True, exist_ok=True)

    def run_page(self, page, folder, priority=True, width=800, height=484, slices=True):
        profile = folder / ("profile-%d" % priority)
        profile.mkdir(exist_ok=True)
        capture = folder / "page.xrgb"
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="halt_on_error=1",
                   CIUKI_NETSURF_CPU_CLOCK="1", CIUKI_NETSURF_TURN_PRIORITY="1" if priority else "0",
                   CIUKI_NETSURF_TURN_SLICES="1" if slices else "0")
        result = subprocess.run([
            "nice", "-n", "19", self.base / "stage/Programs/netsurf", "-w", str(width), "-h", str(height),
            "--ciuki-resources=" + str(self.base / "stage/system/netsurf"), "--ciuki-clock-scale=32",
            "--ciuki-profile=" + str(profile), "--ciuki-capture=" + str(capture), page.as_uri()],
            capture_output=True, text=True, timeout=300, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
        self.assertEqual(capture.stat().st_size, width * height * 4)
        capture.unlink()
        return records(result.stderr)

    def check_bounds(self, fields, long_turns, label):
        layout_us = int(fields["exit_layout_max_us"])
        print(f"{label}: turns={fields['count']} long={fields['long']} max_us={fields['max_us']} phase={fields['phase']} "
              f"pump_max_us={fields['pump_max_us']} schedule_max_us={fields['schedule_max_us']} "
              f"input_max_us={fields['input_max_us']} redraw_max_us={fields['redraw_max_us']} "
              f"present_max_us={fields['present_max_us']} layout_max_us={layout_us} "
              f"box_slice_max_us={fields['exit_box_slice_max_us']} slices={fields['slices']} over={fields['over']} "
              f"span_max_us={fields['span_max_us']} lowered={fields['lowered']}", flush=True)
        self.assertGreater(int(fields["count"]), 20)
        for phase in ("pump", "input", "present"):
            self.assertLessEqual(int(fields[phase + "_max_us"]), 33 * MS, phase)
        self.assertLessEqual(int(fields["exit_box_slice_max_us"]), 12 * MS)
        # fx-nsresponsive round 4: the layout pass (about 0.8 s of the model
        # here) is sliced; the operation the held input waits for is longer
        # than any turn (span_max_us), and no turn comes near it.
        self.assertGreater(int(fields["slices"]), 0)
        self.assertGreaterEqual(int(fields["span_max_us"]), layout_us)
        self.assertLessEqual(int(fields["max_us"]), MAX_TURN_US)
        self.assertLessEqual(int(fields["schedule_max_us"]), WORK_TURN_US)
        self.assertLess(int(fields["max_us"]) * 10, layout_us)

    def test_heavy_page_turns_and_background_step(self):
        with tempfile.TemporaryDirectory(prefix="heavy-", dir=self.out) as name:
            folder = Path(name)
            page = heavy_page(folder)
            fields, long_turns = self.run_page(page, folder)
            self.check_bounds(fields, long_turns, "heavy page")
            # Negative control for the slices: the round 3 code (one turn per
            # layout pass) fails the bound.
            old_slices, _ = self.run_page(page, folder, slices=False)
            print(f"heavy page, slices off (before): max_us={old_slices['max_us']} over={old_slices['over']}", flush=True)
            self.assertEqual(int(old_slices["slices"]), 0)
            self.assertGreater(int(old_slices["max_us"]), 10 * MAX_TURN_US)
            # The background step around every pump and scheduler phase,
            # normal again before every input wait; no refusal.
            self.assertEqual(int(fields["refused"]), 0)
            # round 4: a turn ended at a slice point goes on in the same
            # (background) phase without a new step change
            self.assertGreaterEqual(int(fields["lowered"]) + int(fields["slices"]), int(fields["count"]))
            self.assertEqual(fields["lowered"], fields["raised"])
            # Negative control: the code before fx-nsresponsive never leaves
            # normal (the same binary, CIUKI_NETSURF_TURN_PRIORITY=0).
            old, _ = self.run_page(page, folder, priority=False)
            print(f"heavy page, before: lowered={old['lowered']} raised={old['raised']}", flush=True)
            self.assertEqual(int(old["lowered"]), 0)
            with self.assertRaises(AssertionError):
                self.assertGreaterEqual(int(old["lowered"]), int(old["count"]))

    @unittest.skipUnless(os.environ.get("CIUKI_NETSURF_SITE_SNAPSHOTS"),
                         "requires the lead's untracked site snapshots")
    def test_saved_sites(self):
        source = Path(os.environ["CIUKI_NETSURF_SITE_SNAPSHOTS"])
        for host in ("www.alcybercloud.it", "eduke32logs.alcybercloud.it"):
            with self.subTest(host=host), tempfile.TemporaryDirectory(prefix="site-", dir=self.out) as name:
                folder = Path(name)
                text = (source / host / "index.html").read_text()
                # Offline replay (test_modern.test_saved_sites): no remote resources.
                text = re.sub(r'\b(src|srcset|poster)\s*=\s*(["\']).*?\2',
                              r'\1="file:///nonexistent-ciuki-replay-resource"', text, flags=re.I | re.S)
                text = re.sub(r'<link\b[^>]*>', lambda m: '<style>' + (source / host / 'app.css').read_text() + '</style>'
                              if 'rel="stylesheet"' in m[0] and (source / host / 'app.css').exists() else '',
                              text, flags=re.I)
                page = folder / "index.html"
                page.write_text(text)
                fields, long_turns = self.run_page(page, folder, width=1024, height=600)
                print(f"{host}: " + " ".join(f"{k}={fields[k]}" for k in
                      ("count", "long", "max_us", "phase", "pump_max_us", "redraw_max_us", "lowered")), flush=True)
                for phase in ("pump", "input", "present"):
                    self.assertLessEqual(int(fields[phase + "_max_us"]), 33 * MS, (host, phase))
                # Round 4: the 49-67 ms full redraws and the layout passes are
                # sliced (paint bands, layout clock checks).
                self.assertLessEqual(int(fields["max_us"]), MAX_TURN_US, host)
                self.assertEqual(int(fields["refused"]), 0)
                self.assertGreaterEqual(int(fields["lowered"]) + int(fields["slices"]), int(fields["count"]))


def wiki_page(folder):
    """A deterministic page in the shape of a Wikipedia (Vector 2022) article:
    header, a left column whose pinned menu is position: sticky (top: 24px,
    as .vector-sticky-pinned-container), about 70 KB of article text with
    headings, tables, lists and pictures without a given size, and a footer
    (Wikipedia's main page: about 2,200 measured runs per layout pass). The
    frame bench lays it out a second time at the end (framebench.c)."""
    words = ("encyclopedia article history culture science river empire language region century "
             "population government music theory energy island museum").split()
    state = [11]

    def rnd(n):
        state[0] = (state[0] * 1103515245 + 12345) & 0x7fffffff
        return state[0] % n
    css = ("body{margin:0;font-family:sans-serif;font-size:14px;color:#202122}"
           ".header{height:56px;border-bottom:1px solid #a2a9b1;padding:8px 16px}"
           ".page{display:flex}.column{width:176px;flex:none}"
           ".pinned{position:sticky;top:24px;max-height:400px;overflow:hidden;background:#f8f9fa;"
           "border:1px solid #c8ccd1;padding:8px}"
           ".pinned a{display:block;padding:3px 0;color:#36c}"
           ".content{flex:1;padding:0 24px}h2{font-family:serif;border-bottom:1px solid #a2a9b1}"
           "table{border-collapse:collapse}td{border:1px solid #c8ccd1;padding:3px}"
           ".footer{border-top:1px solid #a2a9b1;padding:16px}")
    menu = "".join(f'<a href="#s{i}">{words[rnd(len(words))].title()} {i}</a>' for i in range(14))
    body = []
    for s in range(30):
        body.append(f'<h2 id="s{s}">{words[rnd(len(words))].title()} {s}</h2>')
        if s % 10 == 1:
            body.append('<img src="disc.png" alt="picture">')
        for _ in range(6):
            body.append("<p>" + " ".join(
                (f'<a href="#s{rnd(30)}">{words[rnd(len(words))]}</a>' if rnd(9) == 0 else words[rnd(len(words))])
                for _ in range(50)) + "</p>")
        if s % 3 == 0:
            body.append("<table>" + "".join("<tr>" + "".join(f"<td>{words[rnd(len(words))]} {rnd(1000)}</td>"
                                                           for _ in range(5)) + "</tr>" for _ in range(6)) + "</table>")
        if s % 4 == 0:
            body.append("<ul>" + "".join(f"<li>{words[rnd(len(words))]} {words[rnd(len(words))]}</li>"
                                         for _ in range(8)) + "</ul>")
    (folder / "disc.png").write_bytes((HERE / "fixtures/fx24/disc.png").read_bytes())
    page = folder / "wiki.html"
    page.write_text('<!doctype html><html><head><title>Article - Wikipedia shape</title><style>' + css +
                    '</style></head><body><div class="header">Header</div><div class="page"><div class="column">'
                    '<nav class="pinned">' + menu + '</nav></div><div class="content">' + "\n".join(body) +
                    '</div></div><div class="footer">Footer</div></body></html>')
    return page


def capture_page(folder):
    """The optional, ignored Wikipedia capture (test_nswiki.py, build/codex/wiki), prepared the same way."""
    import html as html_module
    capture = ROOT / "build/codex/wiki"
    if not all((capture / n).is_file() for n in ("Main_Page.html", "load-1.css", "load-2.css", "sources.txt")):
        return None
    text = (capture / "Main_Page.html").read_text()
    for source in (capture / "sources.txt").read_text().splitlines():
        filename, url = source.split(" ", 1)
        css = re.sub(r'url\((?![\s\"\x27]*data:)[^)]+\)', 'url(missing-image.png)', (capture / filename).read_text())
        (folder / filename).write_text(css)
        text = text.replace(html_module.escape(url, quote=True), filename)
    text = re.sub(r'(<img\b[^>]*?)\s(?:src|srcset)="[^"]*"', r'\1', text)
    text = re.sub(r'(<img\b[^>]*?)\s(?:src|srcset)="[^"]*"', r'\1', text)
    text = re.sub(r'(<script\b[^>]*?)src="[^"]*"', r'\1src="missing-startup.js"', text)
    page = folder / "Main_Page.html"
    page.write_text(text)
    return page


class ScrollFrameTests(unittest.TestCase):
    """fx-nsresponsive round 2 (T23 a92b2aa0, "NetSurf does not use hardware
    acceleration and even Wikipedia lags terribly"). The host frame bench
    (framebench.c) runs the real front end and mirrors every frame into the
    production Ciuki surface (surface.c) over the desktop channel model; the
    pan copy reaches it as DESK_SCROLL as on CiukiOS (nsfb_surface.c). Each
    frame is charged on the T23 model on both sides: the browser (plot,
    compare, copies to the shared surface) and the desktop (damage
    bookkeeping, composition and upload of DAMAGE, the proof, RAM move and
    engine copy of DESK_SCROLL). Bounds per 100 px scroll frame on an
    800x526 view:

    * the browser repaints at most half the view (a page with position:
      sticky was a full repaint every frame: CIUKI_NETSURF_STICKY_REPAINT=1
      is that code, and fails);
    * the moved rows are never compared or copied again (CIUKI_FRAME_BENCH_COPY=0,
      the copy as damage, examines the whole view and fails);
    * one DESK_SCROLL per frame; the desktop's modelled cost at most 18 ms
      (the frame a sticky box gets stuck), median 13.5 ms (before, at the
      integration head on the Wikipedia capture: 17 ms, the whole view
      composed and uploaded), and the browser's median at most 35 ms
      (before: 30-70 ms of plotting on Wikipedia);
    * an unchanged repaint rasterises no glyph (the 128-entry libfont cache
      re-rendered about 330 glyphs a frame on Wikipedia);
    * a second layout pass measures under a tenth of the first pass's
      strings (CIUKI_NETSURF_WIDTH_CACHE=128, the old capacity, measures
      most of them again and fails).
    """
    VIEW = 800 * 526

    @classmethod
    def setUpClass(cls):
        load("netsurf_recipe_scroll", ROOT / "sdk/netsurf/build.py").build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf-responsive"
        cls.out.mkdir(parents=True, exist_ok=True)

    def bench(self, page, **env):
        result = subprocess.run([
            "nice", "-n", "19", self.base / "stage/Programs/netsurf", "-w", "800", "-h", "542", "-f", "ram",
            "--ciuki-resources=" + str(self.base / "stage/system/netsurf"), "--ciuki-frame-bench", page.as_uri()],
            capture_output=True, text=True, timeout=300,
            env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="halt_on_error=1", **env))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
        frames = [dict(f.split("=", 1) for f in line.split()[2:])
                  for line in result.stderr.splitlines() if line.startswith("[netsurf] frame-bench kind=")]
        layouts = [dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", line))
                   for line in result.stderr.splitlines() if line.startswith("[netsurf] layout work ")]
        kinds = {}
        for frame in frames:
            kinds.setdefault(frame["kind"], []).append(frame)
        self.assertEqual(len(kinds.get("scroll", [])), 12, result.stderr[-3000:])
        return kinds, layouts

    @staticmethod
    def report(label, kinds):
        scroll = kinds["scroll"]
        med = lambda key: sorted(float(f[key]) for f in scroll)[len(scroll) // 2]
        print(f"{label}: scroll frame median browser_us={med('plot_us') + med('present_us'):.0f} "
              f"desktop_us={med('desktop_us'):.0f} update_px={med('update_px'):.0f} compared_px={med('compared_px'):.0f} "
              f"scroll_px={med('scroll_px'):.0f} client_bytes={med('client_bytes'):.0f} "
              f"desktop_bytes={med('desktop_bytes'):.0f} repaint_glyph_misses={kinds['repaint'][-1]['glyph_misses']}",
              flush=True)

    def check(self, label, kinds, layouts):
        self.report(label, kinds)
        scroll = kinds["scroll"]
        for frame in scroll:
            self.assertEqual(int(frame["scrolls"]), 1, frame)
            self.assertLessEqual(int(frame["update_px"]), self.VIEW // 2, frame)
            # examined pixels (compared or copied to the shared surface):
            # the repainted ones (and one per changed row), never the moved rows
            self.assertLessEqual(int(frame["compared_px"]) + int(frame["copied_px"]), int(frame["update_px"]) + 1024, frame)
            self.assertLessEqual(float(frame["desktop_us"]), 18000, frame)
            self.assertEqual(int(frame["ui_waits"]), 0, frame)
        browser = sorted(float(f["plot_us"]) + float(f["present_us"]) for f in scroll)
        self.assertLessEqual(browser[len(browser) // 2], 35000, scroll)
        desktop = sorted(float(f["desktop_us"]) for f in scroll)
        self.assertLessEqual(desktop[len(desktop) // 2], 13500, scroll)
        self.assertEqual(int(kinds["repaint"][-1]["glyph_misses"]), 0, kinds["repaint"])
        # the pans (copies, strips, sticky boxes) left exactly what a full
        # repaint draws: it publishes nothing
        self.assertEqual(int(kinds["verify"][0]["damage_px"]), 0, kinds["verify"])
        if len(layouts) >= 2 and layouts[0]["font_measures"] >= 500:
            self.assertLessEqual(layouts[1]["font_measures"] * 10, layouts[0]["font_measures"], layouts)

    def test_wiki_shaped_page(self):
        with tempfile.TemporaryDirectory(prefix="wiki-", dir=self.out) as name:
            page = wiki_page(Path(name))
            kinds, layouts = self.bench(page)
            self.check("wiki-shaped page", kinds, layouts)
            self.assertGreaterEqual(len(layouts), 2, layouts)
            # Negative controls, the same binary: the full repaint of sticky
            # pages, the copy as damage, the old width cache capacity.
            old, _ = self.bench(page, CIUKI_NETSURF_STICKY_REPAINT="1")
            self.report("wiki-shaped page, sticky full repaint (before)", old)
            self.assertTrue(all(int(f["update_px"]) == self.VIEW for f in old["scroll"]))
            with self.assertRaises(AssertionError):
                self.assertLessEqual(int(old["scroll"][0]["update_px"]), self.VIEW // 2)
            old, _ = self.bench(page, CIUKI_FRAME_BENCH_COPY="0")
            self.report("wiki-shaped page, copy as damage (before)", old)
            self.assertTrue(all(int(f["scrolls"]) == 0 for f in old["scroll"]))
            self.assertTrue(all(int(f["compared_px"]) + int(f["copied_px"]) > int(f["update_px"]) + 100000
                                for f in old["scroll"]), old["scroll"])
            _, old_layouts = self.bench(page, CIUKI_NETSURF_WIDTH_CACHE="128")
            print("wiki-shaped page, 128-slot width cache (before):",
                  [(l["pass"], l["font_measures"], l["width_hits"]) for l in old_layouts], flush=True)
            # the bound of check() fails: the second pass measures again
            self.assertGreater(old_layouts[1]["font_measures"] * 10, old_layouts[0]["font_measures"])

    def test_wikipedia_capture(self):
        with tempfile.TemporaryDirectory(prefix="wikicap-", dir=self.out) as name:
            page = capture_page(Path(name))
            if page is None:
                self.skipTest("ignored Wikipedia capture unavailable (build/codex/wiki)")
            kinds, layouts = self.bench(page)
            self.check("Wikipedia capture", kinds, layouts)


def module_batch(target):
    """A script shaped like a MediaWiki load.php module batch (mw.loader.implement
    of many small modules); T23 da2b6d17 received one of 791 KB before the
    1,264 ms turn."""
    out = ["(function(){var mw=window.mw||(window.mw={loader:{impl:{},implement:function(n,f){this.impl[n]=f;}}});"]
    i, size = 0, len(out[0])
    while size < target:
        body = (f'mw.loader.implement("ext.module{i}@{i * 7919 % 65536:04x}",function($,jQuery,require,module){{'
                f'var cfg={{name:"module{i}",enabled:true,limit:{i % 97},items:["a{i}","b{i}","c{i}"]}};'
                f'function init{i}(root){{var nodes=[];for(var k=0;k<cfg.limit;k++){{nodes.push({{id:"n"+k,text:"item "+k,'
                f'pattern:/^module{i}-[a-z0-9]+$/i}});}}return nodes.filter(function(n){{return n.id.length>1;}});}}'
                f'function render{i}(list){{return list.map(function(n){{return "<li>"+n.text+"</li>";}}).join("");}}'
                f'var api{i}={{init:init{i},render:render{i},version:"1.{i}",describe:function(){{return "Module {i}: '
                + "lorem ipsum dolor sit amet " * 6 + f'";}}}};module.exports=api{i};}});\n')
        out.append(body)
        size += len(body)
        i += 1
    out.append("})();document.title='modules '+Object.keys(mw.loader.impl).length;")
    return "".join(out)


def work_records(text):
    work = re.search(r"\[netsurf\] work (.*)", text)
    cache = re.search(r"\[netsurf\] jscache (.*)", text)
    assert work and cache, text[-3000:]
    top = [dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", m))
           for m in re.findall(r"\[netsurf\] turn top (.*)", text)]
    return (dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", work.group(1))),
            dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", cache.group(1))), top)


KINDS = ("js", "html", "css", "box", "layout", "image", "tls")


class LoadTurnTests(unittest.TestCase):
    """Round 3 (T23 da2b6d17, Wikipedia and the start page): what a long turn ran,
    by kind, and scripts compiled once and away from the UI thread
    (sdk/netsurf/port/js_bytecode.h). The real host NetSurf on the T23 model
    (UI-thread CPU time x32). Negative control: CIUKI_NETSURF_JS_CACHE=0, the same
    binary without the cache and the background compiler."""

    @classmethod
    def setUpClass(cls):
        load("netsurf_recipe_load", ROOT / "sdk/netsurf/build.py").build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf-responsive"
        cls.out.mkdir(parents=True, exist_ok=True)

    def run_url(self, url, folder, cache=True, width=1018, height=685):
        profile = folder / ("profile-%d" % cache)
        profile.mkdir(exist_ok=True)
        capture = folder / "page.xrgb"
        # "before" is the round 2 code: no script cache, no background
        # compile and (round 4) no slices
        env = dict(os.environ, CIUKI_NETSURF_CPU_CLOCK="1", CIUKI_NETSURF_JS_CACHE="1" if cache else "0",
                   CIUKI_NETSURF_TURN_SLICES="1" if cache else "0")
        result = subprocess.run([
            "nice", "-n", "19", self.base / "stage/Programs/netsurf", "-w", str(width), "-h", str(height),
            "--ciuki-resources=" + str(self.base / "stage/system/netsurf"), "--ciuki-clock-scale=32",
            "--ciuki-profile=" + str(profile), "--ciuki-capture=" + str(capture), url],
            capture_output=True, text=True, timeout=300, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
        capture.unlink()
        fields, _ = records(result.stderr)
        work, cache_stats, top = work_records(result.stderr)
        return fields, work, cache_stats, top

    def check_split(self, fields, work, top):
        # The kinds are exclusive parts of a turn; the top turns are the longest.
        self.assertEqual(len(top), 4)
        self.assertEqual(top[0]["us"], int(fields["max_us"]))
        for turn in top:
            self.assertLessEqual(sum(turn[k + "_us"] for k in KINDS), turn["us"] + 2 * MS, turn)
        self.assertEqual(sorted((t["us"] for t in top), reverse=True), [t["us"] for t in top])
        self.assertLessEqual(sum(work[k + "_us"] for k in KINDS), work["busy_us"] + 2 * MS)

    def test_module_batch_compiles_in_background(self):
        with tempfile.TemporaryDirectory(prefix="load-", dir=self.out) as name:
            folder = Path(name)
            page = wiki_page(folder)
            (folder / "modules.js").write_text(module_batch(790 * 1024))
            page.write_text(page.read_text().replace("</head>", '<script async src="modules.js"></script></head>', 1))
            fields, work, cache, top = self.run_url(page.as_uri(), folder)
            print("module batch: max_us=%s top_js_us=%d js_us=%d jobs_ok=%d hits=%d joins=%d job_max_ms=%d" % (
                fields["max_us"], top[0]["js_us"], work["js_us"], cache["jobs_ok"], cache["hits"], cache["joins"],
                cache["job_max_ms"]), flush=True)
            self.check_split(fields, work, top)
            # The batch and the start-up polyfill were compiled by the worker and read
            # back by the UI thread: no turn holds the batch's compile (about 1.3 s
            # on the T23 model, the 1,264 ms T23 turn).
            self.assertGreaterEqual(cache["jobs_ok"], 2)
            self.assertEqual(cache["jobs_failed"], 0)
            self.assertGreaterEqual(cache["hits"], 2)
            # Round 4: reading the batch's bytecode back and running it are
            # sliced too (QuickJS interrupt handler, allocator and progress
            # hook): no turn of the load holds more than one slice of it.
            self.assertLessEqual(max(t["js_us"] for t in top), WORK_TURN_US)
            self.assertLessEqual(int(fields["max_us"]), MAX_TURN_US)
            old_fields, old_work, old_cache, old_top = self.run_url(page.as_uri(), folder, cache=False)
            print("module batch, before: max_us=%s top_js_us=%d js_us=%d" % (
                old_fields["max_us"], old_top[0]["js_us"], old_work["js_us"]), flush=True)
            self.assertEqual(old_cache["jobs"] + old_cache["hits"], 0)
            # the batch compiled in one turn: 0.87-1.3 s of the model
            self.assertGreater(max(t["js_us"] for t in old_top), 10 * MAX_TURN_US)
            self.assertLess(int(fields["max_us"]) * 2, int(old_fields["max_us"]))

    def test_start_page_reads_prewarmed_polyfill(self):
        with tempfile.TemporaryDirectory(prefix="start-", dir=self.out) as name:
            folder = Path(name)
            fields, work, cache, top = self.run_url("about:welcome", folder)
            old_fields, old_work, _, old_top = self.run_url("about:welcome", folder, cache=False)
            print("start page: max_us=%s js_us=%d hits=%d joins=%d; before: max_us=%s js_us=%d" % (
                fields["max_us"], work["js_us"], cache["hits"], cache["joins"], old_fields["max_us"],
                old_work["js_us"]), flush=True)
            self.check_split(fields, work, top)
            # web.js came from the start-up worker (read, or waited for), never
            # compiled on the UI thread.
            self.assertEqual(cache["misses"], 0)
            self.assertGreaterEqual(cache["hits"], 1)
            self.assertLess(work["js_us"] * 3, old_work["js_us"] * 2)
            self.assertLess(int(fields["max_us"]) * 2, int(old_fields["max_us"]))
            self.assertLessEqual(int(fields["max_us"]), MAX_TURN_US)


class SliceTests(unittest.TestCase):
    """fx-nsresponsive round 4 (lead decision 2026-11-19): no browser turn over
    the 12 ms budget. The long synchronous work of a load (HTML and CSS
    parsing, DOM mutation events, box normalisation, the layout pass and its
    tree walks, QuickJS bytecode reads, script runs and collections, paints,
    profile saves) reaches a slice point at least every few milliseconds of
    the T23 model; there the turn ends with a channel read (on CiukiOS) and
    the work goes on in the next turn. Every turn over the budget is traced.
    Paint is progressive: bands of 64 rows, presented between slices.
    Negative control: CIUKI_NETSURF_TURN_SLICES=0, the round 3 code."""

    @classmethod
    def setUpClass(cls):
        load("netsurf_recipe_slices", ROOT / "sdk/netsurf/build.py").build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf-responsive"
        cls.out.mkdir(parents=True, exist_ok=True)

    def run_url(self, url, folder, slices=True, width=1018, height=685):
        profile = folder / ("profile-s%d" % slices)
        profile.mkdir(exist_ok=True)
        capture = folder / "page.xrgb"
        env = dict(os.environ, CIUKI_NETSURF_CPU_CLOCK="1", CIUKI_NETSURF_TURN_SLICES="1" if slices else "0",
                   CIUKI_NETSURF_TURN_TRACE_US=str(12 * MS))
        result = subprocess.run([
            "nice", "-n", "19", self.base / "stage/Programs/netsurf", "-w", str(width), "-h", str(height),
            "--ciuki-resources=" + str(self.base / "stage/system/netsurf"), "--ciuki-clock-scale=32",
            "--ciuki-profile=" + str(profile), "--ciuki-capture=" + str(capture), url],
            capture_output=True, text=True, timeout=300, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
        pixels = capture.read_bytes()
        capture.unlink()
        self.assertEqual(len(pixels), width * height * 4)
        fields, _ = records(result.stderr)
        work, _, _ = work_records(result.stderr)
        # the turns record is written at exit: traces after it are the host
        # capture and the exit itself, not turns of the load
        text = result.stderr[:result.stderr.index("[netsurf] turns ")]
        traces = [dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", m))
                  for m in re.findall(r"\[netsurf\] turn trace (.*)", text)]
        return fields, work, traces, hashlib.sha256(pixels).hexdigest()

    def check(self, label, url, folder, identical=True):
        fields, work, traces, digest = self.run_url(url, folder)
        old, old_work, _, old_digest = self.run_url(url, folder, slices=False)
        print(f"{label}: turns={fields['count']} busy_us={work['busy_us']} max_us={fields['max_us']} "
              f"phase={fields['phase']} over={fields['over']} slices={fields['slices']} span_max_us={fields['span_max_us']} "
              f"| slices off (before): turns={old['count']} busy_us={old_work['busy_us']} max_us={old['max_us']} "
              f"phase={old['phase']} over={old['over']}", flush=True)
        for turn in traces:
            print("   over budget:", " ".join(f"{k}={v}" for k, v in turn.items() if v), flush=True)
        # The same pixels: slices and paint bands change when, not what, is
        # drawn. The Wikipedia capture is not deterministic run to run even
        # with slices off (a throttled reflow sometimes lands after the
        # capture, rows 365-668 of the right column), so it is only reported.
        print(f"   frame {'identical' if digest == old_digest else 'different'} with slices off", flush=True)
        if identical:
            self.assertEqual(digest, old_digest)
        self.assertGreater(int(fields["slices"]), 0)
        self.assertEqual(int(old["slices"]), 0)
        self.assertLessEqual(int(fields["max_us"]), MAX_TURN_US)
        self.assertGreater(int(old["max_us"]), MAX_TURN_US)
        # Every turn over the budget is traced, and none goes past the bound
        # (browser area round 2: no exception for the first paint).
        self.assertEqual(len(traces), int(fields["over"]))
        for turn in traces:
            self.assertLessEqual(turn["us"], WORK_TURN_US, turn)
        return fields, old

    def test_start_page(self):
        with tempfile.TemporaryDirectory(prefix="slice-start-", dir=self.out) as name:
            self.check("start page", "about:welcome", Path(name))

    def test_wiki_shaped_page_with_module_batch(self):
        with tempfile.TemporaryDirectory(prefix="slice-batch-", dir=self.out) as name:
            folder = Path(name)
            page = wiki_page(folder)
            (folder / "modules.js").write_text(module_batch(790 * 1024))
            page.write_text(page.read_text().replace("</head>", '<script async src="modules.js"></script></head>', 1))
            self.check("wiki-shaped page + 790 KB batch", page.as_uri(), folder)

    def test_wikipedia_capture(self):
        with tempfile.TemporaryDirectory(prefix="slice-wiki-", dir=self.out) as name:
            folder = Path(name)
            page = capture_page(folder)
            if page is None:
                self.skipTest("ignored Wikipedia capture unavailable (build/codex/wiki)")
            self.check("Wikipedia capture", page.as_uri(), folder, identical=False)
            (folder / "modules.js").write_text(module_batch(790 * 1024))
            page.write_text(page.read_text().replace("</head>", '<script async src="modules.js"></script></head>', 1))
            self.check("Wikipedia capture + 790 KB batch", page.as_uri(), folder, identical=False)


def yield_records(text):
    line = re.search(r"\[netsurf\] yields (.*)", text)
    assert line, text[-3000:]
    return dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", line.group(1)))


class YieldTests(unittest.TestCase):
    """Browser area round 3 (lead decision 2026-11-20: input handled within
    one turn even during a Wikipedia layout). The layout's yield points (its
    clock checks and tree walks) run a restricted UI turn when the slice is
    due (responsive.h, "yield turns"). The host twin has no desktop channel:
    CIUKI_NETSURF_YIELD_PROBE=1 installs a stand-in turn, so the exit record
    "[netsurf] yields" says how often the pass handed control to the UI and
    layout_gap_max_us how much layout work (T23 model) ran between two such
    turns at most. What the surface does in a yield turn is proven by
    nsfb_test.c (test_surface.py) and the chrome rule by chrome_cursor_test.c.
    Negative control: CIUKI_NETSURF_TURN_YIELD=0 (the round 2 code, where
    the input read at a slice point waited for the whole pass). The frames
    with and without yield turns are identical: nothing in a yield turn
    touches the box tree, and its time is not charged to the layout limit."""

    @classmethod
    def setUpClass(cls):
        load("netsurf_recipe_yields", ROOT / "sdk/netsurf/build.py").build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf-responsive"
        cls.out.mkdir(parents=True, exist_ok=True)

    def run_url(self, url, folder, yields=True, width=1018, height=685):
        profile = folder / ("profile-y%d" % yields)
        profile.mkdir(exist_ok=True)
        capture = folder / "page.xrgb"
        env = dict(os.environ, CIUKI_NETSURF_CPU_CLOCK="1", CIUKI_NETSURF_YIELD_PROBE="1",
                   CIUKI_NETSURF_TURN_YIELD="1" if yields else "0", CIUKI_NETSURF_GAP_TRACE_US=str(MAX_TURN_US))
        result = subprocess.run([
            "nice", "-n", "19", self.base / "stage/Programs/netsurf", "-w", str(width), "-h", str(height),
            "--ciuki-resources=" + str(self.base / "stage/system/netsurf"), "--ciuki-clock-scale=32",
            "--ciuki-profile=" + str(profile), "--ciuki-capture=" + str(capture), url],
            capture_output=True, text=True, timeout=300, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
        pixels = capture.read_bytes()
        capture.unlink()
        self.assertEqual(len(pixels), width * height * 4)
        fields, _ = records(result.stderr)
        text = result.stderr[:result.stderr.index("[netsurf] turns ")]
        gaps = [dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", m))
                for m in re.findall(r"\[netsurf\] gap trace (.*)", text)]
        y = yield_records(result.stderr)
        y["traces"] = gaps
        return fields, y, hashlib.sha256(pixels).hexdigest()

    def check(self, label, url, folder, identical=True):
        fields, y, digest = self.run_url(url, folder)
        old, old_y, old_digest = self.run_url(url, folder, yields=False)
        print(f"{label}: layout_max_us={fields['exit_layout_max_us']} yields={y['count']} "
              f"layout_gap_max_us={y['layout_gap_max_us']} gap_max_us={y['gap_max_us']} yield_max_us={y['max_us']} "
              f"max_us={fields['max_us']} span_max_us={fields['span_max_us']} | yields off (before): "
              f"yields={old_y['count']} layout_gap_max_us={old_y['layout_gap_max_us']} span_max_us={old['span_max_us']}",
              flush=True)
        print(f"   frame {'identical' if digest == old_digest else 'different'} without yield turns", flush=True)
        for gap in y["traces"]:
            print("   gap over the bound:", " ".join(f"{k}={v}" for k, v in gap.items() if v), flush=True)
        if identical:
            self.assertEqual(digest, old_digest)
        self.assertGreater(y["count"], 0)
        self.assertEqual(old_y["count"], 0)
        # Input waits at most one turn during a layout pass: the layout work
        # between two yield turns stays within the turn bound.
        self.assertLessEqual(y["layout_gap_max_us"], MAX_TURN_US)
        # The round 2 code: the whole pass ran before input was handled.
        self.assertGreater(old_y["layout_gap_max_us"], 4 * MAX_TURN_US)
        self.assertGreaterEqual(old_y["layout_gap_max_us"] * 2, int(old["exit_layout_max_us"]))
        self.assertLessEqual(int(fields["max_us"]), MAX_TURN_US)
        return fields, y

    def test_wiki_shaped_page(self):
        with tempfile.TemporaryDirectory(prefix="yield-wiki-", dir=self.out) as name:
            folder = Path(name)
            self.check("wiki-shaped page", wiki_page(folder).as_uri(), folder)

    def test_heavy_page(self):
        with tempfile.TemporaryDirectory(prefix="yield-heavy-", dir=self.out) as name:
            folder = Path(name)
            self.check("heavy page", heavy_page(folder).as_uri(), folder)

    def test_wikipedia_capture(self):
        with tempfile.TemporaryDirectory(prefix="yield-capture-", dir=self.out) as name:
            folder = Path(name)
            page = capture_page(folder)
            if page is None:
                self.skipTest("ignored Wikipedia capture unavailable (build/codex/wiki)")
            self.check("Wikipedia capture", page.as_uri(), folder, identical=False)


def click_page(folder):
    """The heavy page with two links at the top: A (document rows 100-200) and
    C (rows 200-300). A click at row 150 before a 100 px scroll is aimed at A;
    after the scroll that row of the screen shows C."""
    page = heavy_page(folder)
    (folder / "a.html").write_text("<!doctype html><title>Page A</title><p>A")
    (folder / "c.html").write_text("<!doctype html><title>Page C</title><p>C")
    text = page.read_text().replace(
        "<body>", '<body style="margin:0"><div style="height:100px"></div>'
        '<a href="a.html" style="display:block;height:100px;background:#fdd">A</a>'
        '<a href="c.html" style="display:block;height:100px;background:#dfd">C</a>', 1)
    page.write_text(text)
    return page


def probe_records(text):
    actions = [dict((k, v if not v.isdigit() else int(v)) for k, v in re.findall(r"(\w+)=(\w+)", m))
               for m in re.findall(r"\[netsurf\] probe action=(.*)", text)]
    for a, m in zip(actions, re.findall(r"\[netsurf\] probe action=(\w[\w-]*)", text)):
        a["action"] = m
    lines = {}
    for name in ("async", "cancels", "lag", "yields", "turns"):
        m = re.search(r"\[netsurf\] %s (.*)" % name, text)
        if m:
            lines[name] = dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", m.group(1)))
    stop = re.search(r"\[netsurf\] probe stop ran after_us=(\d+)", text)
    queued = re.search(r"\[netsurf\] probe queued wheel served_after_us=(\d+) lag_us=(\d+)", text)
    title = re.search(r"NetSurf local title: (.*)", text)
    return actions, lines, (int(stop.group(1)) if stop else None), \
        ((int(queued.group(1)), int(queued.group(2))) if queued else None), (title.group(1) if title else None)


# Browser area round 4 (lead decision 2026-11-20): the target on the T23
# model is one frame of a 60 Hz desktop between input and the frame that
# shows it, during a layout pass.
FRAME_US = 16667
WIDTH, HEIGHT, BAR = 1018, 685, 16


class AsyncTests(unittest.TestCase):
    """Browser area round 4. During a layout pass the page keeps answering:
    the wheel and the scroll bars move the last painted frame in the yield
    turn (gui.c ciuki_frontend_yield_wheel/_pointer, patch 0067), Stop cuts
    the pass at its next slice point (responsive.h, budget.c), and page
    clicks queued before a scroll keep the offset they were aimed at
    (NSFB_EVENT_CIUKI_SCROLLED markers). The host twin has no desktop
    channel: CIUKI_NETSURF_INPUT_PROBE plays the input into the real front
    end during a layout pass of the loaded page (responsive.c host probe),
    CIUKI_NETSURF_PROBE_FRAMES keeps the frames after each action, and the
    final capture is taken after the pass and its catch-up. lag_us is the
    input-to-frame time of an input that arrived right after the previous
    input-handling turn (T23 model). Negative controls in the same binary:
    CIUKI_NETSURF_TURN_ASYNC=0 (the wheel and bar input wait for the pass),
    CIUKI_NETSURF_TURN_CANCEL=0 (Stop waits for the pass),
    CIUKI_NETSURF_ASYNC_LAG=0 (no markers: the queued click lands on what
    the scroll brought under it)."""

    @classmethod
    def setUpClass(cls):
        load("netsurf_recipe_async", ROOT / "sdk/netsurf/build.py").build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf-responsive"
        cls.out.mkdir(parents=True, exist_ok=True)
        cls.frames_out = ROOT / "build/host/netsurf-responsive/async-frames"
        if os.environ.get("CIUKI_NETSURF_KEEP_FRAMES") == "1":
            cls.frames_out.mkdir(parents=True, exist_ok=True)

    def run_probe(self, url, folder, spec, label, scroll=0, wait_ms=0, **env_extra):
        profile = folder / ("profile-" + label)
        profile.mkdir(exist_ok=True)
        frames = folder / ("frames-" + label)
        frames.mkdir(exist_ok=True)
        capture = folder / ("final-" + label + ".xrgb")
        env = dict(os.environ, CIUKI_NETSURF_CPU_CLOCK="1", CIUKI_NETSURF_INPUT_PROBE=spec,
                   CIUKI_NETSURF_PROBE_FRAMES=str(frames), **env_extra)
        args = [self.base / "stage/Programs/netsurf", "-w", str(WIDTH), "-h", str(HEIGHT),
                "--ciuki-resources=" + str(self.base / "stage/system/netsurf"), "--ciuki-clock-scale=32",
                "--ciuki-profile=" + str(profile), "--ciuki-capture=" + str(capture)]
        if scroll:
            args.append("--ciuki-capture-scroll=%d" % scroll)
        if wait_ms:
            args.append("--ciuki-capture-wait=%d" % wait_ms)
        result = subprocess.run(["nice", "-n", "19", *args, url], capture_output=True, text=True, timeout=300, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
        final = capture.read_bytes()
        self.assertEqual(len(final), WIDTH * HEIGHT * 4)
        shots = {int(f.stem.split("-")[1]): f.read_bytes() for f in frames.iterdir()}
        # CIUKI_NETSURF_KEEP_FRAMES=1 keeps the evidence frames (ignored
        # build/ tree, raw XRGB 1018x685) for viewing; 2.8 MB each
        if os.environ.get("CIUKI_NETSURF_KEEP_FRAMES") == "1":
            for n, data in shots.items():
                (self.frames_out / f"{label}-probe-{n}.xrgb").write_bytes(data)
            (self.frames_out / f"{label}-final.xrgb").write_bytes(final)
        return result.stderr, shots, final

    @staticmethod
    def rows(frame, y0, y1, x1=WIDTH - BAR):
        return b"".join(frame[(y * WIDTH) * 4:(y * WIDTH + x1) * 4] for y in range(y0, y1))

    def check_shift(self, before, after, dy, colour=b"\xff\xff\xff"):
        """after shows before moved up by dy in the page view (the browser
        widget, without the scroll bars), the uncovered strip in the page's
        canvas colour (browser area round 5; white for these pages but the
        saved Wikipedia page, whose canvas is #f8f9fa)."""
        view = HEIGHT - BAR
        self.assertEqual(self.rows(after, 0, view - dy), self.rows(before, dy, view))
        strip = self.rows(after, view - dy, view)
        self.assertEqual(set(strip[i:i + 3] for i in range(0, len(strip), 4)), {colour})

    def test_wheel_moves_last_frame(self):
        with tempfile.TemporaryDirectory(prefix="async-wheel-", dir=self.out) as name:
            folder = Path(name)
            url = wiki_page(folder).as_uri()
            spec = "frame@1;wheel@3:400,300;wheel@6:400,300"
            text, shots, final = self.run_probe(url, folder, spec, "wheel")
            off_text, off_shots, off_final = self.run_probe(url, folder, spec, "wheel-off", CIUKI_NETSURF_TURN_ASYNC="0")
            ref_text, _, ref_final = self.run_probe(url, folder, "frame@1", "wheel-ref", scroll=200)
            actions, lines, _, _, _ = probe_records(text)
            off_actions, off_lines, _, queued, _ = probe_records(off_text)
            wheels = [a for a in actions if a["action"] == "wheel"]
            print("wheel during a layout pass (wiki-shaped page):",
                  " | ".join(f"yield={a['yield']} lag_us={a['lag_us']} gap_us={a['gap_us']} apply_us={a['apply_us']}" for a in wheels),
                  "| async", lines["async"], "| layout_gap_max_us", lines["yields"]["layout_gap_max_us"], flush=True)
            print("   negative control (CIUKI_NETSURF_TURN_ASYNC=0): wheels", [a["how"] for a in off_actions if a["action"] == "wheel"],
                  "first served after_us=%d lag_us=%d" % queued, flush=True)
            self.assertEqual([a["how"] for a in wheels], ["applied", "applied"])
            for a in wheels:
                self.assertLessEqual(a["lag_us"], FRAME_US)
            self.assertEqual(lines["async"]["scrolls"], 2)
            self.assertEqual(lines["async"]["px"], 2 * 100 * (WIDTH - BAR))
            # the frames the user sees inside the pass: the last painted
            # frame moved by 100 px, then 200 px, the uncovered strip white
            self.check_shift(shots[0], shots[1], 100)
            self.check_shift(shots[0], shots[2], 200)
            # re-layout catches up: the frame after the pass is the page laid
            # out and scrolled by 200 px without any input during the pass
            self.assertEqual(hashlib.sha256(final).hexdigest(), hashlib.sha256(ref_final).hexdigest())
            # negative control: the wheel waited for the pass
            self.assertEqual([a["how"] for a in off_actions if a["action"] == "wheel"], ["queued", "queued"])
            self.assertEqual(off_shots[1], off_shots[0])
            self.assertGreater(queued[1], 4 * FRAME_US)
            self.assertEqual(off_lines["async"]["scrolls"], 0)

    def test_wheel_on_wikipedia_capture(self):
        with tempfile.TemporaryDirectory(prefix="async-wheel-capture-", dir=self.out) as name:
            folder = Path(name)
            page = capture_page(folder)
            if page is None:
                self.skipTest("ignored Wikipedia capture unavailable (build/codex/wiki)")
            spec = "frame@1;wheel@3:400,300;wheel@6:400,300;wheel@9:400,300"
            text, shots, _ = self.run_probe(page.as_uri(), folder, spec, "wheel-capture")
            actions, lines, _, _, _ = probe_records(text)
            wheels = [a for a in actions if a["action"] == "wheel"]
            print("wheel during a layout pass (saved Wikipedia main page):",
                  " | ".join(f"yield={a['yield']} lag_us={a['lag_us']} apply_us={a['apply_us']}" for a in wheels),
                  "| layout_gap_max_us", lines["yields"]["layout_gap_max_us"], "gap_max_us", lines["yields"]["gap_max_us"], flush=True)
            self.assertEqual([a["how"] for a in wheels], ["applied"] * 3)
            for a in wheels:
                self.assertLessEqual(a["lag_us"], FRAME_US)
            # round 5: the strips take the page's canvas colour (the record's fill=RRGGBB)
            fill = bytes.fromhex(re.search(r"\[netsurf\] async .* fill=(\w+)", text).group(1))[::-1]
            print("   strip colour (canvas):", fill[::-1].hex(), flush=True)
            for n, dy in ((1, 100), (2, 200), (3, 300)):
                self.check_shift(shots[0], shots[n], dy, fill)

    def test_scroll_bar_drag_moves_last_frame(self):
        with tempfile.TemporaryDirectory(prefix="async-bar-", dir=self.out) as name:
            folder = Path(name)
            url = wiki_page(folder).as_uri()
            x = WIDTH - BAR // 2
            # the thumb sits at the top of the bar at offset 0: grab it below
            # the arrow and drag it down 40 px, in three yield turns
            spec = f"frame@1;press@3:{x},30;move@4:{x},50;move@5:{x},70;release@6:{x},70"
            # the capture waits until the queued drag of the control has run
            text, shots, final = self.run_probe(url, folder, spec, "bar", wait_ms=1500)
            off_text, off_shots, off_final = self.run_probe(url, folder, spec, "bar-off", wait_ms=1500, CIUKI_NETSURF_TURN_ASYNC="0")
            actions, lines, _, _, _ = probe_records(text)
            off_actions, _, _, _, _ = probe_records(off_text)
            print("scroll bar drag during a layout pass:", " | ".join(f"{a['action']} {a['how']} lag_us={a['lag_us']}" for a in actions[1:]),
                  "| async", lines["async"], flush=True)
            print("   negative control:", [a["how"] for a in off_actions[1:]], flush=True)
            self.assertEqual([a["how"] for a in actions[1:]], ["applied"] * 4)
            for a in actions[1:]:
                self.assertLessEqual(a["lag_us"], FRAME_US)
            self.assertGreaterEqual(lines["async"]["scrolls"], 2)
            self.assertGreater(lines["async"]["px"], 0)
            self.assertNotEqual(self.rows(shots[3], 0, HEIGHT - BAR), self.rows(shots[0], 0, HEIGHT - BAR))
            # the same drag played after the pass (the negative control, where
            # it waited) ends on the same frame
            self.assertEqual(hashlib.sha256(final).hexdigest(), hashlib.sha256(off_final).hexdigest())
            self.assertEqual([a["how"] for a in off_actions[1:]], ["queued"] * 4)
            self.assertEqual(off_shots[3], off_shots[0])

    def test_stop_cancels_layout_pass(self):
        for label, page_of in (("wiki", wiki_page), ("capture", capture_page)):
            with self.subTest(page=label), tempfile.TemporaryDirectory(prefix="async-cancel-", dir=self.out) as name:
                folder = Path(name)
                page = page_of(folder)
                if page is None:
                    self.skipTest("ignored Wikipedia capture unavailable (build/codex/wiki)")
                url = page.as_uri()
                text, _, final = self.run_probe(url, folder, "cancel@5", label + "-cancel")
                off_text, _, off_final = self.run_probe(url, folder, "cancel@5", label + "-cancel-off", CIUKI_NETSURF_TURN_CANCEL="0")
                ref_text, _, ref_final = self.run_probe(url, folder, "frame@1", label + "-cancel-ref")
                _, lines, stop_after, _, _ = probe_records(text)
                _, off_lines, off_stop_after, _, _ = probe_records(off_text)
                print(f"Stop during a layout pass ({label}): stop ran after_us={stop_after} cancels {lines['cancels']}"
                      f" | negative control (CIUKI_NETSURF_TURN_CANCEL=0): stop ran after_us={off_stop_after}"
                      f" cancels {off_lines['cancels']}", flush=True)
                self.assertEqual(lines["cancels"]["requests"], 1)
                self.assertEqual(lines["cancels"]["layouts"], 1)
                # the pass stops at the next slice point and the Stop runs
                # within one frame of the request
                self.assertLessEqual(lines["cancels"]["cut_max_us"], MAX_TURN_US)
                self.assertLessEqual(stop_after, FRAME_US)
                self.assertEqual(off_lines["cancels"]["requests"], 0)
                self.assertGreater(off_stop_after, 2 * FRAME_US)
                # the page the Stop leaves is laid out again and painted as if
                # nothing had happened (the cut pass is never shown)
                if label == "wiki":
                    self.assertEqual(hashlib.sha256(final).hexdigest(), hashlib.sha256(ref_final).hexdigest())
                    self.assertEqual(hashlib.sha256(off_final).hexdigest(), hashlib.sha256(ref_final).hexdigest())

    def test_queued_click_hits_what_was_shown(self):
        with tempfile.TemporaryDirectory(prefix="async-click-", dir=self.out) as name:
            folder = Path(name)
            url = click_page(folder).as_uri()
            spec = "frame@1;click@3:50,150;wheel@4:400,300"
            text, shots, _ = self.run_probe(url, folder, spec, "click", wait_ms=3000)
            off_text, _, _ = self.run_probe(url, folder, spec, "click-off", wait_ms=3000, CIUKI_NETSURF_ASYNC_LAG="0")
            _, lines, _, _, title = probe_records(text)
            _, off_lines, _, _, off_title = probe_records(off_text)
            print(f"click on A queued during a layout pass, then a wheel step: page '{title}' markers={lines['async']['markers']}"
                  f" | negative control (no markers): page '{off_title}'", flush=True)
            # the frame the user had when clicking showed A at row 150 (pink);
            # after the wheel, that row shows C (green)
            px = lambda frame, x, y: frame[(y * WIDTH + x) * 4:(y * WIDTH + x) * 4 + 3]
            self.assertEqual(px(shots[0], 50, 150), b"\xdd\xdd\xff")   # #fdd in XRGB (B, G, R)
            self.assertEqual(px(shots[2], 50, 150), b"\xdd\xff\xdd")   # #dfd
            self.assertEqual(lines["async"]["markers"], 1)
            self.assertEqual(title, "Page A")
            self.assertEqual(off_title, "Page C")


DARK = "#1b2230"
DARK_XRGB = b"\x30\x22\x1b"   # B, G, R in the XRGB frame


def wide_dark_page(folder):
    """The Wikipedia-shaped page on a dark canvas (html background #1b2230,
    the body transparent: CSS 2.1 section 14.2, the root's background paints
    the canvas) and 2,400 px wide, so the page scrolls both ways."""
    page = wiki_page(folder)
    text = page.read_text().replace(
        "body{margin:0;font-family:sans-serif;font-size:14px;color:#202122}",
        "html{background:%s}body{margin:0;font-family:sans-serif;font-size:14px;color:#dde3ee}" % DARK, 1)
    text = text.replace('<div class="content">', '<div class="content"><div style="width:2400px;height:6px"></div>', 1)
    assert DARK in text and "2400px" in text
    page.write_text(text)
    return page


def text_page(folder, lines=60000):
    """A long text/plain document (about 4.6 MB): every pass over it walks
    each character (textplain.c), the plain-text twin of a heavy layout."""
    page = folder / "long.txt"
    page.write_text("".join("%06d the quick brown fox jumps over the lazy dog, 0123456789 abcdefghij\n" % i
                            for i in range(lines)))
    return page


def export_html(text):
    """CiukiOS's utf8_to_html (sdk/netsurf/port/utf8.inc) into ISO-8859-1."""
    out = []
    for ch in text:
        if ch in "&<>" or ord(ch) > 0xff:
            out.append("&#x%06x;" % ord(ch))
        else:
            out.append(ch)
    return "".join(out).encode("iso-8859-1")


def bookmarks_file(path, entries=1000):
    """A Bookmarks.html as NetSurf writes it (desktop/hotlist.c
    hotlist_export): folders nested three deep, the default folder, titles
    and addresses with Latin-1, characters outside it and markup characters."""
    state = [5]

    def rnd(n):
        state[0] = (state[0] * 1103515245 + 12345) & 0x7fffffff
        return (state[0] >> 16) % n
    names = ["Città", "Café & bar", "日本語 news", "<tags>", "Straße", 'Quote "this"', "Ünïcödé", "plain"]
    out = [b'<!DOCTYPE html PUBLIC "//W3C/DTD HTML 4.01//EN" "http://www.w3.org/TR/html4/strict.dtd">\n'
           b'<html>\n<head>\n<meta http-equiv="Content-Type" content="text/html; charset=iso-8859-1">\n'
           b'<title>NetSurf hotlist</title>\n</head>\n<body>\n<ul>\n']
    made, depth, folders = 0, 0, 0
    while made < entries:
        r = rnd(20)
        if r == 0 and depth < 3:
            folders += 1
            out.append(b"<h4>" + export_html("%s folder %d" % (names[rnd(len(names))], folders)) + b"</h4>\n" +
                       (b'<ul id="default">\n' if folders == 3 else b"<ul>\n"))
            depth += 1
        elif r == 1 and depth:
            out.append(b"</ul>\n")
            depth -= 1
        else:
            made += 1
            # addresses as nsurl writes them: percent-encoded, "&" kept
            url = "https://example.%d.org/path/%d?q=%s&lang=%s" % (rnd(50), made, urllib.parse.quote(names[rnd(len(names))]), "it")
            out.append(b'<li><a href="' + export_html(url) + b'">' + export_html("%s %d" % (names[rnd(len(names))], made)) +
                       b"</a></li>\n")
    out.append(b"</ul>\n" * depth + b"</ul>\n</body>\n</html>\n")
    path.write_bytes(b"".join(out))
    return path


class Round5Tests(unittest.TestCase):
    """Browser area round 5 (lead decisions 2026-11-20): the strips a scroll
    of the last frame uncovers take the page's canvas colour cached at the
    last complete paint (never white; CIUKI_NETSURF_ASYNC_BG=0 is the white
    of round 4); the horizontal wheel scrolls the last frame too
    (CIUKI_NETSURF_TURN_ASYNC=0: it waits for the pass); Stop cuts a
    plain-text pass (CIUKI_NETSURF_TURN_CANCEL=0: it waits); a page whose
    pass a command cut is laid out and repainted at once when the navigation
    away ends without replacing it (CIUKI_NETSURF_CUT_RESUME=0: the stale
    frame stays); and the bookmarks another window replaced are parsed off
    the UI thread into the same hotlist the UI thread's reader builds."""

    @classmethod
    def setUpClass(cls):
        AsyncTests.setUpClass.__func__(cls)

    run_probe = AsyncTests.run_probe
    rows = staticmethod(AsyncTests.rows)

    @staticmethod
    def colours(data):
        return set(data[i:i + 3] for i in range(0, len(data), 4))

    def check_vshift(self, before, after, dy, colour):
        view = HEIGHT - BAR
        self.assertEqual(self.rows(after, 0, view - dy), self.rows(before, dy, view))
        self.assertEqual(self.colours(self.rows(after, view - dy, view)), {colour})

    def check_hshift(self, before, after, dx, colour):
        view, w = HEIGHT - BAR, WIDTH - BAR
        for y in range(0, view):
            a = after[(y * WIDTH) * 4:(y * WIDTH + w) * 4]
            b = before[(y * WIDTH) * 4:(y * WIDTH + w) * 4]
            self.assertEqual(a[:(w - dx) * 4], b[dx * 4:], y)
            self.assertEqual(self.colours(a[(w - dx) * 4:]), {colour}, y)

    def test_strips_take_canvas_colour_and_hwheel_moves_frame(self):
        with tempfile.TemporaryDirectory(prefix="r5-dark-", dir=self.out) as name:
            folder = Path(name)
            url = wide_dark_page(folder).as_uri()
            spec = "frame@1;wheel@3:400,300;hwheel@6:400,300"
            # the captures wait until the control's queued steps have run
            text, shots, final = self.run_probe(url, folder, spec, "dark", wait_ms=1500)
            white_text, white_shots, _ = self.run_probe(url, folder, spec, "dark-white", CIUKI_NETSURF_ASYNC_BG="0")
            off_text, off_shots, off_final = self.run_probe(url, folder, spec, "dark-off", wait_ms=1500, CIUKI_NETSURF_TURN_ASYNC="0")
            # the reference: the same two steps taken before the pass (no
            # operation running), then the same pass
            _, _, ref_final = self.run_probe(url, folder, "frame@1", "dark-ref", wait_ms=1500, CIUKI_NETSURF_PROBE_PRESCROLL="100,100")
            actions, lines, _, _, _ = probe_records(text)
            _, white_lines, _, _, _ = probe_records(white_text)
            off_actions, off_lines, _, _, _ = probe_records(off_text)
            fill = re.search(r"\[netsurf\] async .* fill=(\w+)", text).group(1)
            white_fill = re.search(r"\[netsurf\] async .* fill=(\w+)", white_text).group(1)
            moves = [a for a in actions if a["action"] in ("wheel", "hwheel")]
            print("dark wide page, wheel then horizontal wheel during a layout pass:",
                  " | ".join(f"{a['action']} {a['how']} lag_us={a['lag_us']} apply_us={a['apply_us']}" for a in moves),
                  f"| async scrolls={lines['async']['scrolls']} hwheels={lines['async']['hwheels']} fills={lines['async']['fills']} fill={fill}",
                  f"| negative controls: ASYNC_BG=0 fill={white_fill}; TURN_ASYNC=0",
                  [a["how"] for a in off_actions if a["action"] in ("wheel", "hwheel")], flush=True)
            self.assertEqual([a["how"] for a in moves], ["applied", "applied"])
            for a in moves:
                self.assertLessEqual(a["lag_us"], FRAME_US)
            self.assertEqual(lines["async"]["hwheels"], 1)
            self.assertEqual(fill, DARK[1:])
            # the frames inside the pass: up 100 px, then left 100 px, the
            # uncovered strips in the page's canvas colour
            self.check_vshift(shots[0], shots[1], 100, DARK_XRGB)
            self.check_hshift(shots[1], shots[2], 100, DARK_XRGB)
            # negative control: round 4's white strips
            self.assertEqual(white_fill, "ffffff")
            self.check_vshift(white_shots[0], white_shots[1], 100, b"\xff\xff\xff")
            # re-layout catches up: the frame after the pass is the page
            # scrolled 100 px down and right before the pass, then laid out
            self.assertEqual(hashlib.sha256(final).hexdigest(), hashlib.sha256(ref_final).hexdigest())
            # negative control: both steps waited for the pass (the frame
            # did not move during it); they then take NetSurf's own wheel
            # path (browser_window_scroll_at_point first)
            self.assertEqual([a["how"] for a in off_actions if a["action"] in ("wheel", "hwheel")], ["queued", "queued"])
            self.assertEqual(off_shots[2], off_shots[0])
            self.assertEqual(off_lines["async"]["hwheels"], 0)

    def test_stop_cuts_plain_text_pass(self):
        with tempfile.TemporaryDirectory(prefix="r5-text-", dir=self.out) as name:
            folder = Path(name)
            url = text_page(folder).as_uri()
            text, _, final = self.run_probe(url, folder, "cancel@5", "text-cancel")
            off_text, _, off_final = self.run_probe(url, folder, "cancel@5", "text-cancel-off", CIUKI_NETSURF_TURN_CANCEL="0")
            _, _, ref_final = self.run_probe(url, folder, "frame@1", "text-ref")
            _, lines, stop_after, _, _ = probe_records(text)
            _, off_lines, off_stop_after, _, _ = probe_records(off_text)
            print(f"Stop during a plain-text pass: stop ran after_us={stop_after} cancels {lines['cancels']}"
                  f" | layout_gap_max_us={lines['yields']['layout_gap_max_us']}"
                  f" | negative control (CIUKI_NETSURF_TURN_CANCEL=0): stop ran after_us={off_stop_after}", flush=True)
            self.assertEqual(lines["cancels"]["requests"], 1)
            self.assertEqual(lines["cancels"]["layouts"], 1)
            self.assertLessEqual(lines["cancels"]["cut_max_us"], MAX_TURN_US)
            self.assertLessEqual(stop_after, FRAME_US)
            # the pass hands input over within the turn bound (the memory
            # admission scan of the whole text is sliced too)
            self.assertLessEqual(lines["yields"]["layout_gap_max_us"], MAX_TURN_US)
            self.assertEqual(off_lines["cancels"]["layouts"], 0)
            self.assertGreater(off_stop_after, 2 * FRAME_US)
            # the text is laid out again and painted as if nothing happened
            self.assertEqual(hashlib.sha256(final).hexdigest(), hashlib.sha256(ref_final).hexdigest())
            self.assertEqual(hashlib.sha256(off_final).hexdigest(), hashlib.sha256(ref_final).hexdigest())

    def test_failed_navigation_repaints_cut_page(self):
        with tempfile.TemporaryDirectory(prefix="r5-resume-", dir=self.out) as name:
            folder = Path(name)
            url = wiki_page(folder).as_uri()
            # the page the command navigates to never answers (a listening
            # socket that never accepts); Stop ends the navigation later,
            # after redraws ran while it was pending
            import socket
            server = socket.socket()
            server.bind(("127.0.0.1", 0))
            server.listen(4)
            self.addCleanup(server.close)
            nav = dict(CIUKI_NETSURF_PROBE_NAV="http://127.0.0.1:%d/slow" % server.getsockname()[1])
            text, shots, final = self.run_probe(url, folder, "frame@1;cancel-nav@3", "resume", wait_ms=1500, **nav)
            off_text, _, off_final = self.run_probe(url, folder, "frame@1;cancel-nav@3", "resume-off", wait_ms=1500,
                                                    CIUKI_NETSURF_CUT_RESUME="0", **nav)
            _, _, ref_final = self.run_probe(url, folder, "frame@1", "resume-ref", wait_ms=1500)
            _, lines, _, _, title = probe_records(text)
            _, off_lines, _, _, _ = probe_records(off_text)
            nav_after = int(re.search(r"probe nav-stop ran after_us=(\d+)", text).group(1))
            self.assertIn("[netsurf] probe nav stopped", text)
            self.assertIn("[netsurf] probe nav stopped", off_text)
            magenta = b"\xff\x00\xff"
            px = lambda frame, x, y: frame[(y * WIDTH + x) * 4:(y * WIDTH + x) * 4 + 3]
            print(f"Back (cut) then Stop: nav-stop ran after_us={nav_after} cancels {lines['cancels']}"
                  f" | negative control (CIUKI_NETSURF_CUT_RESUME=0): resumes={off_lines['cancels']['resumes']}"
                  f" stale pixel={px(off_final, 500, 400).hex()}", flush=True)
            self.assertEqual(px(shots[1], 500, 400), magenta)          # the stale frame of the cut pass
            self.assertEqual(lines["cancels"]["layouts"], 1)
            self.assertEqual(lines["cancels"]["resumes"], 1)
            self.assertLessEqual(lines["cancels"]["resume_max_us"], FRAME_US)
            self.assertLessEqual(nav_after, FRAME_US)
            # the old page is laid out and painted again, as before the cut
            self.assertEqual(hashlib.sha256(final).hexdigest(), hashlib.sha256(ref_final).hexdigest())
            # negative control: the stale frame stays
            self.assertEqual(off_lines["cancels"]["resumes"], 0)
            self.assertEqual(px(off_final, 500, 400), magenta)

    def test_cut_pass_leaves_no_state(self):
        """Defect of round 4 found by this round: a Stop that cut the layout
        pass while it measured a space left that box's space at 0 ("no
        space follows", layout.c), which no later pass resets, and intrinsic
        widths computed from interrupted measurements cached; the page then
        painted "governmentisland" for "government island". Round 4's test
        captured before the page settled. The cut lands at a time-based
        yield, so the test repeats it: every run must give the uncut frame
        once the page has settled (1.5 s).

        fx-redsb: where a time-based yield lands decides whether a cut
        interrupts a measurement, so a Stop at yield 3 showed round 4's
        defect in 0 to 5 of 6 runs depending on the host load (0/6 in the
        loaded hostfull5 run of 2026-11-22, 1/6 alone). The host probe
        action cancel-measure (responsive.c, budget.c) holds the same Stop
        until the check after the next real text measurement, which places
        the cut inside the measuring work: with CIUKI_NETSURF_CUT_RESET=0
        (round 4's code) a cut at the measurement after yield 1, 2 or 3 of
        this page painted a different frame in every run (3 of 3 each, and
        in the module run), after yield 4 in 3 of 3 runs alone and not in
        the module run (the edge), from yield 5 on never (the pass has left
        the text it measures first). The fixed code must give the uncut
        frame at all four; the negative control must differ at least once
        (a host that runs the pass slower in CPU time moves the yields
        earlier in the work, towards yield 1's text)."""
        with tempfile.TemporaryDirectory(prefix="r5-cutstate-", dir=self.out) as name:
            folder = Path(name)
            url = wiki_page(folder).as_uri()
            _, _, ref = self.run_probe(url, folder, "frame@1", "cutstate-ref", wait_ms=1500)
            ref = hashlib.sha256(ref).hexdigest()
            fixed, measured, old = [], [], []
            for run in range(6):
                _, _, final = self.run_probe(url, folder, "cancel@3", "cutstate-%d" % run, wait_ms=1500)
                fixed.append(hashlib.sha256(final).hexdigest() == ref)
            for at in range(1, 5):
                text, _, final = self.run_probe(url, folder, "cancel-measure@%d" % at, "cutstate-m%d" % at, wait_ms=1500)
                self.assertIn("[netsurf] probe action=cancel-measure n=0 yield=%d how=requested" % at, text)
                measured.append(hashlib.sha256(final).hexdigest() == ref)
                text, _, final = self.run_probe(url, folder, "cancel-measure@%d" % at, "cutstate-old-%d" % at,
                                                wait_ms=1500, CIUKI_NETSURF_CUT_RESET="0")
                self.assertIn("[netsurf] probe action=cancel-measure n=0 yield=%d how=requested" % at, text)
                old.append(hashlib.sha256(final).hexdigest() == ref)
            print(f"Stop at yield 3, frame 1.5 s later identical to the uncut page: {sum(fixed)}/6"
                  f" | Stop at the measurement after yield 1-4: {sum(measured)}/4"
                  f" | negative control (CIUKI_NETSURF_CUT_RESET=0): {sum(old)}/4", flush=True)
            self.assertEqual(fixed, [True] * 6)
            self.assertEqual(measured, [True] * 4)
            self.assertIn(False, old)

    def test_bookmarks_parsed_off_ui_thread(self):
        with tempfile.TemporaryDirectory(prefix="r5-bookmarks-", dir=self.out) as name:
            folder = Path(name)
            path = bookmarks_file(folder / "Bookmarks.html")
            netscape = folder / "Netscape.html"
            netscape.write_text('<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n<DL><p>\n'
                                '<DT><A HREF="https://example.org/">Example</A>\n</DL><p>\n')
            page = folder / "blank.html"
            page.write_text("<!doctype html><title>Blank</title><p>blank")
            results = {}
            for label, file in (("netsurf", path), ("netscape", netscape)):
                profile = folder / ("profile-" + label)
                profile.mkdir()
                env = dict(os.environ, CIUKI_NETSURF_CPU_CLOCK="1", CIUKI_NETSURF_BOOKMARKS_PROBE=str(file),
                           CIUKI_NETSURF_BOOKMARKS_DUMP=str(folder / (label + ".dump")))
                result = subprocess.run(["nice", "-n", "19", self.base / "stage/Programs/netsurf", "-w", str(WIDTH), "-h", str(HEIGHT),
                                         "--ciuki-resources=" + str(self.base / "stage/system/netsurf"), "--ciuki-clock-scale=32",
                                         "--ciuki-profile=" + str(profile), "--ciuki-capture=" + str(folder / "c.xrgb"), page.as_uri()],
                                        capture_output=True, text=True, timeout=300, env=env)
                self.assertEqual(result.returncode, 0, result.stderr[-3000:])
                line = re.search(r"\[netsurf\] bookmarks probe (.*)", result.stderr)
                self.assertIsNotNone(line, result.stderr[-3000:])
                print(label, line.group(0), flush=True)
                results[label] = dict((k, int(v)) for k, v in re.findall(r"(\w+)=(-?\d+)", line.group(1)))
            r = results["netsurf"]
            print(f"Bookmarks.html, {path.stat().st_size} bytes: entries={r['entries']} folders={r['folders']} same={r['same']}"
                  f" export_same={r['export_same']} | UI thread, rounds 1-4: {r['old_ui_us']} us of the T23 model"
                  f" | round 5: read and parse on the check's thread {r['thread_read_parse_us']} us, UI thread {r['records_ui_us']} us"
                  f" | Netscape-format file: parsed={results['netscape']['parsed']} (read on the UI thread as before)", flush=True)
            self.assertEqual(r["parsed"], 0)
            self.assertEqual(r["entries"], 1000)
            self.assertGreater(r["folders"], 10)
            self.assertEqual(r["same"], 1)          # the same hotlist as the UI thread's reader builds
            self.assertEqual(r["export_same"], 1)   # NetSurf's own export reads back the same
            self.assertLess(r["records_ui_us"] * 2, r["old_ui_us"])
            self.assertEqual(results["netscape"]["parsed"], 1)

    def test_bookmarks_replaced_by_another_window(self):
        """End to end on the real front end: while the browser runs, another
        window replaces Bookmarks.html (by rename, as profile.c replace) and
        publishes a new change token; the window's refresh check reads and
        parses the file on its thread and the UI thread builds the hotlist
        from the records (exit record "[netsurf] profile ... parsed=1").
        Negative control CIUKI_NETSURF_BOOKMARKS_THREAD=0: round 4's code,
        the UI thread reads the file (fallbacks=1). ui_max_us is the UI
        thread's whole adoption, host wall-clock time (not the T23 model)."""
        import threading
        import time
        fields = {}
        for label, extra in (("thread", {}), ("ui", {"CIUKI_NETSURF_BOOKMARKS_THREAD": "0"})):
            with tempfile.TemporaryDirectory(prefix="r5-bookmarks-e2e-", dir=self.out) as name:
                folder = Path(name)
                profile = folder / "profile"
                profile.mkdir()
                page = folder / "blank.html"
                page.write_text("<!doctype html><title>Blank</title><p>blank")
                replacement = bookmarks_file(folder / "new.html", entries=500)

                def other_window():
                    time.sleep(1.2)
                    temp = profile / "Bookmarks.tmp-other"
                    temp.write_bytes(replacement.read_bytes())
                    os.replace(temp, profile / "Bookmarks.html")
                    (profile / "Changed").write_text("other-window-%d" % time.monotonic_ns())
                worker = threading.Thread(target=other_window)
                env = dict(os.environ, CIUKI_NETSURF_CPU_CLOCK="1", CIUKI_NETSURF_PROFILE_POLL="1", **extra)
                worker.start()
                result = subprocess.run(["nice", "-n", "19", self.base / "stage/Programs/netsurf", "-w", str(WIDTH), "-h", str(HEIGHT),
                                         "--ciuki-resources=" + str(self.base / "stage/system/netsurf"), "--ciuki-clock-scale=32",
                                         "--ciuki-profile=" + str(profile), "--ciuki-capture=" + str(folder / "c.xrgb"),
                                         "--ciuki-capture-wait=4500", page.as_uri()],
                                        capture_output=True, text=True, timeout=300, env=env)
                worker.join()
                self.assertEqual(result.returncode, 0, result.stderr[-3000:])
                line = re.search(r"\[netsurf\] profile refreshes=.*", result.stderr)
                self.assertIsNotNone(line, result.stderr[-3000:])
                fields[label] = dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", line.group(0)))
                print(f"another window replaced Bookmarks.html (500 entries), {label}:", line.group(0), flush=True)
        f = fields["thread"]
        self.assertGreaterEqual(f["refreshes"], 1)
        self.assertEqual((f["bookmarks"], f["parsed"], f["unparsed"], f["fallbacks"], f["failed"]), (1, 1, 0, 0, 0))
        c = fields["ui"]
        self.assertEqual((c["bookmarks"], c["parsed"], c["unparsed"], c["fallbacks"]), (1, 0, 1, 1))


class JsBytecodeTests(unittest.TestCase):
    """js_bytecode_test.c with duk_qjs.c and QuickJS-ng, sanitized: cache keys,
    line numbers and Function.prototype.toString through the cache, background
    jobs (success, syntax error, abandoned, prewarm and join) and the budget."""

    def build(self):
        out = ROOT / "build/host/netsurf-responsive/jsbc"
        out.mkdir(parents=True, exist_ok=True)
        q = ROOT / "third_party/quickjs-ng"
        flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        objs = []
        for src in ("quickjs.c", "libregexp.c", "libunicode.c", "dtoa.c"):
            obj = out / (src[:-2] + ".o")
            if not obj.exists():
                subprocess.run(["nice", "-n", "19", "clang", "-std=gnu17", *flags, "-D_GNU_SOURCE", '-DCONFIG_VERSION="0.18.0"',
                                "-Dalloca=__builtin_alloca", "-DNO_TM_GMTOFF", "-w", "-I" + str(q), "-c", str(q / src),
                                "-o", str(obj)], check=True)
            objs.append(str(obj))
        binary = out / "js_bytecode_test"
        subprocess.run(["nice", "-n", "19", "clang", "-std=c17", *flags, "-Wall", "-Wextra", "-Werror", "-DCIUKI_JS_BYTECODE_TEST",
                        "-I" + str(ROOT),
                        "-I" + str(q), str(HERE / "js_bytecode_test.c"), str(ROOT / "sdk/netsurf/port/duk_qjs.c"), *objs,
                        "-lm", "-lpthread", "-o", str(binary)], check=True)
        return binary

    def test_cache_and_worker(self):
        binary = self.build()
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="halt_on_error=1")
        result = subprocess.run(["nice", "-n", "19", binary], capture_output=True, text=True, timeout=300, env=env)
        print(result.stdout, end="", flush=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
        # Negative control: the same binary with the cache off reads nothing back.
        off = subprocess.run(["nice", "-n", "19", binary, "nocache"], capture_output=True, text=True, timeout=300,
                             env=dict(env, CIUKI_NETSURF_JS_CACHE="0"))
        print(off.stdout, end="", flush=True)
        self.assertEqual(off.returncode, 0, off.stdout + off.stderr[-3000:])
        miss, hit = (float(x) for x in re.search(r"miss_ms=([\d.]+) hit_ms=([\d.]+)", off.stdout).groups())
        self.assertGreater(hit * 2, miss)


class ContextMenuTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = ROOT / "build/host/netsurf-responsive"
        cls.out.mkdir(parents=True, exist_ok=True)
        icons = load("ctx_icons", ROOT / "tests/host/desktop/icon_assets.py")
        cls.l10n = load("ctx_l10n", ROOT / "scripts/l10n.py")
        toolkit = [f"apps/libdeskui/{n}.c" for n in
                   "draw widgets list menu dialog controls commdlg textarea icons icon_map iconx fileicon".split()]
        toolkit += ["apps/desktop/compositor.c", "apps/desktop/theme.c"]
        cls.binary = cls.out / "context-menu-test"
        subprocess.run([
            "nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-pthread",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
            "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"),
            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT), "-I", str(ROOT / "sdk/netsurf/port"),
            *icons.defines(), str(HERE / "context_menu_test.c"), str(ROOT / "sdk/netsurf/port/context_menu.c"),
            *(str(ROOT / t) for t in toolkit), "-o", str(cls.binary)], check=True, cwd=ROOT)
        cls.locale = tempfile.TemporaryDirectory(prefix="ctx-locale-", dir=cls.out)
        cls.l10n.compile_all(ROOT, Path(cls.locale.name))
        cls.languages = {"en": {"LC_ALL": "C"},
                         "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": cls.locale.name}}

    @classmethod
    def tearDownClass(cls):
        cls.locale.cleanup()

    def run_binary(self, *args, env=None):
        base = {k: v for k, v in os.environ.items()
                if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_SETTINGS", "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
        base["ASAN_OPTIONS"] = "detect_leaks=0"
        base.update(env or {})
        result = subprocess.run([str(self.binary), *args], capture_output=True, text=True, timeout=120, env=base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_every_hit_in_both_languages(self):
        expected = {"en": "labels &Back|&Forward|&Reload|&Stop", "it": "labels &Indietro|&Avanti|A&ggiorna|I&nterrompi"}
        for language, env in self.languages.items():
            with self.subTest(language=language):
                text = self.run_binary("unit", env=env)
                self.assertIn("context_menu unit ok", text)
                self.assertIn(expected[language], text)
                self.assertIn("combinations 8192", text)
                print(language, text.strip().replace("\n", "; "), flush=True)

    def test_keyboard_and_pointer(self):
        for language, env in self.languages.items():
            with self.subTest(language=language):
                self.assertIn("context_menu interact ok", self.run_binary("interact", env=env))

    def test_frames(self):
        shots = os.environ.get("CIUKI_NSRESP_SHOTS")
        digests = {}
        with tempfile.TemporaryDirectory(prefix="ctx-frames-", dir=self.out) as name:
            folder = Path(name)
            for scenario in ("page", "link-image", "text", "edge"):
                pair = {}
                for language, env in self.languages.items():
                    target = folder / f"{scenario}-{language}.xrgb"
                    self.assertIn("frame ok", self.run_binary("frame", "640", "480", str(target), scenario, env=env))
                    raw = target.read_bytes()
                    self.assertEqual(len(raw), 640 * 480 * 4)
                    pair[language] = raw
                    digests[f"{scenario}-{language}"] = hashlib.sha256(raw).hexdigest()
                    if shots:
                        Path(shots).mkdir(parents=True, exist_ok=True)
                        (Path(shots) / target.name).write_bytes(raw)
                self.assertNotEqual(pair["en"], pair["it"], scenario)  # the labels follow the language
            # Deterministic: the same frame twice.
            again = folder / "again.xrgb"
            self.run_binary("frame", "640", "480", str(again), "page", env=self.languages["en"])
            self.assertEqual(hashlib.sha256(again.read_bytes()).hexdigest(), digests["page-en"])
        print("context menu frames", digests, flush=True)


if __name__ == "__main__":
    unittest.main()

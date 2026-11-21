"""fx-area-selftest: host checks of the area self-test (no QEMU, no image).

- the shared C model (apps/areatest/model.c): manifest, rows, report round
  trip, request gate of the desktop, log slices, T-boot merge (ASan/UBSan);
- the desktop protocol's AREATEST/AREATEST_RESULT parse (apps/desktop/protocol.c);
- config/area-selftest.lst covers every inventory row exactly once, and the C
  parser and the Python mirror (scripts/test/area_selftest.py) read it the same;
- the host summary tool on recorded reports (PASS, FAIL, incomplete, T-boot merge);
- fx-areashots: the screenshot side channel (apps/areatest/shots.c: request/ack protocol, names, crop, BMP writer,
  SHOT report lines), `summary`'s picture list and `shots-index`'s contact sheet;
- the wiring: build lists, staging, icon map, help text, SSH command, DOS fixture.
SPDX-License-Identifier: MIT"""
import importlib.util
import json
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host"
SAN = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *SAN]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


TOOL = load("area_selftest_tool", ROOT / "scripts/test/area_selftest.py")


def build(name, sources, extra=()):
    OUT.mkdir(parents=True, exist_ok=True)
    binary = OUT / name
    subprocess.run([*FLAGS, *extra, *map(str, sources), "-o", str(binary)], check=True, cwd=ROOT)
    return binary


class Model(unittest.TestCase):
    def test_model_unit_tests(self):
        binary = build("areatest_model_test", [ROOT / "tests/host/areatest/model_test.c", ROOT / "apps/areatest/model.c"])
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS areatest model", result.stdout)

    def test_caret_rule(self):
        # fx-areafix1: the settle detector ignores caret blinks (apps/desktop/caret_damage.h).
        binary = build("areatest_caret_test", [ROOT / "tests/host/areatest/caret_test.c"])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS areatest caret", result.stdout)

    def test_shots_unit_tests(self):
        binary = build("areatest_shots_test", [ROOT / "tests/host/areatest/shots_test.c", ROOT / "apps/areatest/shots.c", ROOT / "apps/areatest/model.c"])
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS areatest shots", result.stdout)

    def test_protocol_wire(self):
        binary = build("areatest_protocol_test", [ROOT / "tests/host/areatest/protocol_test.c", ROOT / "apps/desktop/protocol.c"],
                       ["-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                        "-I", str(ROOT / "sdk/sysroot-overlay/include")])
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS areatest protocol", result.stdout)


class RequestHandover(unittest.TestCase):
    """atfix: the request reaches /Programs/areatest on argv, not through a settings file."""

    def test_no_single_argument_launch(self):
        desk = (ROOT / "apps/desktop/areatest_desk.c").read_text()
        self.assertNotIn('desk_task_launch(d, "areatest"', desk)       # launch_prepare drops it for this program
        self.assertIn('desk_task_launch_args(d, "areatest"', desk)
        main = (ROOT / "apps/areatest/areatest_main.c").read_text()
        self.assertNotIn("read_text(AT_REQUEST_PATH", main)              # no system settings read by the program
        self.assertIn("at_request_from_args", main)

    def test_launch_through_production_launcher(self):
        # tests/host/desktop/test_desktop.py::test_shell_launcher runs `--areatest-launch`; keep the hook
        text = (ROOT / "tests/host/desktop/test_desktop.py").read_text()
        self.assertIn("--areatest-launch", text)
        self.assertIn('"apps/desktop/areatest_desk.c"', text)


class Manifest(unittest.TestCase):
    def setUp(self):
        self.manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        self.inventory = TOOL.inventory_rows(TOOL.INVENTORY.read_text())

    def test_every_inventory_row_once(self):
        self.assertEqual(TOOL.check_manifest(self.manifest, self.inventory), [])
        self.assertEqual(list(self.manifest.rows), self.inventory)          # same order, nothing extra
        self.assertGreaterEqual(len(self.inventory), 350)
        self.assertEqual(sorted(self.manifest.areas), list(range(9)))       # core plus the eight fx-areas lanes

    def test_directive_items_have_checks(self):
        """fx-area-selftest: programs and applets, Start menu icons, drag/scroll timing, GL and
        DirectDraw with a mode change and the input route, DOS video and Sound Blaster, installer,
        stand-by/resume, volume/brightness keys, and the T-boot evidence."""
        kinds = {c.kind for c in self.manifest.checks.values()}
        self.assertEqual(kinds, set(TOOL.KINDS))
        checks = self.manifest.checks
        panels = [c for c in checks.values() if c.program == "control"]
        app_c = (ROOT / "apps/control/app.c").read_text()
        pages = app_c.split("page_names[CP_PAGES] = {", 1)[1].split("};", 1)[0]
        for page in [p.strip().strip('"') for p in pages.split(",")]:
            self.assertIn(f"--panel={page}", {c.arg for c in panels}, page)       # every Control Panel applet
        shell = (ROOT / "apps/desktop/shell.c").read_text()
        import re
        menu = re.findall(r'\{"(\w+)", (?:N_\()?"[^"]+"\)?, "[a-z-]+", "(programs|accessories|entertainment|communications|system-tools|games)", NULL\}', shell)
        launched = {c.program for c in checks.values()}
        for name, _ in menu:
            if name in ("control",):
                continue
            self.assertIn(name, launched, f"Start menu program {name} has no launch check")
        for cid in ("gfx.gl_fullscreen", "gfx.ddraw_fullscreen"):
            self.assertTrue(any("present_lease=grant" in e for e in checks[cid].expect), cid)
        # fx-areafix1: the kernel routes the mouse only to a Win32 lease holder that captured it
        # (proc/lease_input.c); the DirectDraw fixture captures it, the native GL benchmark does not.
        self.assertTrue(any("lease route=armed" in e for e in checks["gfx.ddraw_fullscreen"].expect))
        self.assertFalse(any("lease route" in e for e in checks["gfx.gl_fullscreen"].expect))
        self.assertTrue(any("present_lease=first-frame" in e for e in checks["gfx.gl_fullscreen"].expect))
        fixture = (ROOT / "src/probes/win32_ddraw/exercise.c").read_text()
        self.assertIn("SetCapture(scene_window)", fixture)
        # a benchmark ends by itself: kind gl, with its own verdict line
        self.assertEqual(checks["gfx.gl_fullscreen"].kind, "gl")
        self.assertIn("[gfxdemo] benchmark seconds=5 *status=ok ", checks["gfx.gl_fullscreen"].expect)
        # fx-glwindow: the windowed check requires the hardware path (GPU window region), not RAM composition.
        self.assertEqual(checks["gfx.gl_window"].kind, "gl")
        self.assertIn("[gfxdemo] benchmark seconds=3 *status=ok backend=hardware *present=gpu-window ",
                      checks["gfx.gl_window"].expect)
        self.assertIn("[display] drawable=first-frame pid=%PID% ", checks["gfx.gl_window"].expect)
        self.assertIn("[gfxdemo] gpu_window=fallback ", checks["gfx.gl_window"].reject)
        self.assertIn('"gpu-window"', (ROOT / "apps/gfxdemo/app.c").read_text())
        self.assertIn('"[gfxdemo] gpu_window=%s result=%d frames=%llu\\n"', (ROOT / "apps/gfxdemo/main.c").read_text())
        self.assertEqual(checks["dos.video_sb"].program, "/System/AreaTest/AREADOS.COM")
        self.assertTrue(any("play_dma=" in e for e in checks["dos.video_sb"].expect))
        self.assertEqual(checks["inst.fixture"].kind, "installer")
        # fx-areafix1: install and uninstall are driven; arg is the registered uninstaller
        self.assertTrue(checks["inst.fixture"].arg.endswith("/uninstall.exe"))
        self.assertIn("[win32] exit pid=%PID% code=00000000 reason=normal ", checks["inst.fixture"].expect)
        self.assertEqual(checks["hw.standby"].kind, "standby")
        self.assertEqual(checks["hw.keys"].kind, "keys")
        # every T-boot check id named exists in the kernel's check table
        table = (ROOT / "src/kernel/core/selftest_checks.c").read_text()
        for c in checks.values():
            if c.kind == "kernel":
                self.assertIn(f'"{c.kernel}"', table, c.kernel)

    def test_gfx_predicates_name_emitted_records(self):
        """fx-areafix1: each GFX/installer predicate names a record its emitter still prints
        (upd12i: a predicate on a record the program never writes reads as a defect on hardware)."""
        emitted = {
            "[display] present_lease=grant pid=%PID% *result=0 ": ("src/kernel/core/display_present.c", "[display] present_lease=grant pid=%u"),
            "[display] present_lease=first-frame pid=%PID% ": ("src/kernel/core/display_present.c", "[display] present_lease=first-frame pid=%u "),
            "[gfxdemo] benchmark seconds=5 *status=ok ": ("apps/gfxdemo/main.c", "[gfxdemo] benchmark seconds=%u scene="),
            "[gfxdemo] benchmark seconds=3 *status=ok ": ("apps/gfxdemo/main.c", " status=%s "),
            # fx-glwindow: the windowed benchmark swaps on the GPU into the window region.
            "[gfxdemo] benchmark seconds=3 *status=ok backend=hardware *present=gpu-window ":
                ("apps/gfxdemo/main.c", " status=%s \"\n        \"backend=%s policy=%s"),
            "[display] drawable=first-frame pid=%PID% ": ("src/kernel/core/display_drawable.c", "[display] drawable=first-frame pid=%u "),
            "[input] lease route=armed holder=%PID% ": ("src/kernel/proc/lease_input.c", "[input] lease route=armed holder=%u "),
            "[win32] exit pid=%PID% code=00000000 reason=normal ": ("src/kernel/proc/win32/diagnostics.c", "[win32] exit pid=%u code=%08x reason=%s "),
        }
        checks = self.manifest.checks
        for cid in ("gfx.gl_fullscreen", "gfx.gl_window", "gfx.ddraw_fullscreen", "inst.fixture"):
            for pattern in checks[cid].expect:
                self.assertIn(pattern, emitted, f"{cid}: {pattern!r} has no known emitter")
                source, fmt = emitted[pattern]
                self.assertIn(fmt, (ROOT / source).read_text(), f"{cid}: {source} no longer prints {fmt!r}")

    def test_c_and_python_parse_alike(self):
        binary = build("areatest_manifest_dump", [ROOT / "tests/host/areatest/manifest_dump.c", ROOT / "apps/areatest/model.c"])
        dump = subprocess.run([str(binary), str(TOOL.MANIFEST)], capture_output=True, text=True, check=True).stdout.splitlines()
        expected = [f"area {a} {k} {n}" for a, (k, n) in sorted(self.manifest.areas.items())]
        for c in self.manifest.checks.values():
            preds = "".join(f"e:{e};" for e in c.expect) + "".join(f"r:{r};" for r in c.reject)
            expected.append(f"check {c.id} {c.kind} {c.area} {c.bound} {c.program}|{c.arg}|{c.kernel}|{preds}|{','.join(c.rows)}")
        expected += [f"row {r.id} {r.area} {r.gap}" for r in self.manifest.rows.values()]
        self.assertEqual(dump, expected)

    def test_refusals(self):
        bad = ["check x kind=menu area=1\n", "format 1\narea 1 s \"S\"\ncheck x kind=program area=1\n",
               "format 1\narea 1 s \"S\"\ncheck x kind=menu area=1 rows=ZZ-1\n",
               "format 1\narea 1 s \"S\"\ncheck x kind=win32 area=1 program=rel.exe\n"]
        for text in bad:
            with self.assertRaises(TOOL.ManifestError):
                TOOL.parse_manifest(text)
        m = TOOL.parse_manifest("format 1\narea 1 s \"S\"\nrow A-1 area=1\n")
        self.assertEqual(TOOL.check_manifest(m, ["A-1", "B-2"]),
                         ["inventory row B-2 missing from the manifest", "row A-1 has no check and no gap="])


REPORT = """CiukiOS area self-test format=1 run=0badc0de request=1234abcd build=93d4ce76 started=1700000000
CHECK PASS shell.menu kind=menu area=1 ms=812 pid=0 rows=SM-1,SM-2,SM-5,SM-6,SM-7,SM-9 menus=9 entries=88 duplicates=0
CHECK FAIL cp.display kind=program area=2 ms=20004 pid=41 rows=CP-5 reason=not_settled open_ms=900
"""


class Summary(unittest.TestCase):
    def run_tool(self, report, *extra):
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            path = Path(folder) / "AREAREPORT.TXT"
            path.write_text(report)
            args = ["summary", str(path), *extra]
            selftest = None
            for i, a in enumerate(extra):
                if a == "--selftest":
                    selftest = extra[i + 1]
            if selftest is not None:
                sp = Path(folder) / "SELFTEST.LOG"
                sp.write_text(selftest)
                args = ["summary", str(path), "--selftest", str(sp)]
            result = subprocess.run([sys.executable, str(ROOT / "scripts/test/area_selftest.py"), *args],
                                    capture_output=True, text=True)
            return result

    def test_incomplete_report(self):
        r = self.run_tool(REPORT + "RUNNING cp.mouse\n")
        self.assertEqual(r.returncode, 2, r.stdout + r.stderr)
        self.assertIn("complete=no", r.stdout)
        self.assertIn("FAIL check cp.display area=2 reason=not_settled rows=CP-5", r.stdout)

    def test_complete_report_with_failure_and_kernel_merge(self):
        report = REPORT + "SUMMARY checks=2 passed=1 failed=1\n"
        selftest = "CiukiOS self-test format=1 run=4c1d9a07\nPASS display.info ms=1\nFAIL power.apm ms=2 reason=not_connected\nDetails:\nPASS power.apm\n"
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            path = Path(folder) / "R.TXT"; path.write_text(report)
            log = Path(folder) / "SELFTEST.LOG"; log.write_text(selftest)
            r = subprocess.run([sys.executable, str(ROOT / "scripts/test/area_selftest.py"), "summary", str(path),
                                "--selftest", str(log), "--json"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        data = json.loads(r.stdout)
        self.assertTrue(data["complete"])
        self.assertEqual(data["checks"]["kernel.display.info"]["status"], "PASS")
        self.assertEqual(data["checks"]["kernel.power.apm"]["status"], "FAIL")
        self.assertEqual(data["checks"]["kernel.power.apm"]["reason"], "not_connected")
        self.assertEqual(data["rows"]["SM-2"]["status"], "PASS")
        self.assertEqual(data["rows"]["CP-5"]["status"], "FAIL")
        self.assertEqual(data["rows"]["DS-11"]["status"], "UNCHECKED")    # its driver checks never ran in this report
        self.assertEqual(data["rows"]["BT-15"]["status"], "UNCHECKED")

    def test_all_pass(self):
        m = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        lines = ["CiukiOS area self-test format=1 run=0badc0de request=1234abcd build=- started=1"]
        lines += [f"CHECK PASS {c.id} kind={c.kind} area={c.area} ms=1 pid=0 rows={','.join(c.rows) or '-'}" for c in m.checks.values()]
        lines.append("SUMMARY checks=1")
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            path = Path(folder) / "R.TXT"; path.write_text("\n".join(lines) + "\n")
            r = subprocess.run([sys.executable, str(ROOT / "scripts/test/area_selftest.py"), "summary", str(path)],
                               capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("area 2 control: checks pass=", r.stdout)


def write_shot_bmps(folder: Path, x=3, y=2, w=11, h=7):
    """The production BMP writer's output for a known panel (tests/host/areatest/bmp_dump.c); returns the crop."""
    binary = build("areatest_bmp_dump", [ROOT / "tests/host/areatest/bmp_dump.c", ROOT / "apps/areatest/shots.c"])
    result = subprocess.run([str(binary), str(folder / "whole.bmp"), str(folder / "crop.bmp"), str(x), str(y), str(w), str(h)],
                            capture_output=True, text=True)
    assert result.returncode == 0, result.stdout + result.stderr
    return tuple(int(v) for v in result.stdout.split())


def panel_pixel(x, y):
    return ((13 * x + y) & 255, (11 * x + 5 * y) & 255, (7 * x + 3 * y) & 255)   # red, green, blue


def png_rows(data: bytes):
    """Decodes the 8-bit RGB filter-0 PNG that png_encode writes (and checks its structure and CRCs)."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    at, chunks = 8, []
    while at < len(data):
        length, kind = struct.unpack_from(">I4s", data, at)
        payload = data[at + 8:at + 8 + length]
        crc, = struct.unpack_from(">I", data, at + 8 + length)
        assert crc == zlib.crc32(kind + payload) & 0xFFFFFFFF, kind
        chunks.append((kind, payload))
        at += 12 + length
    assert [k for k, _ in chunks] == [b"IHDR", b"IDAT", b"IEND"]
    width, height, depth, colour, _c, _f, interlace = struct.unpack(">IIBBBBB", chunks[0][1])
    assert (depth, colour, interlace) == (8, 2, 0)
    raw = zlib.decompress(chunks[1][1])
    stride = 1 + 3 * width
    assert len(raw) == stride * height
    assert all(raw[y * stride] == 0 for y in range(height))
    return width, height, [raw[y * stride + 1:(y + 1) * stride] for y in range(height)]


class ShotsTool(unittest.TestCase):
    """fx-areashots: the BMP the target writes, read by the host's contact sheet; summary and shots-index."""

    def test_writer_and_reader_agree_pixel_for_pixel(self):
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            folder = Path(folder)
            rect = write_shot_bmps(folder)
            self.assertEqual(rect, (3, 2, 11, 7))
            width, height, rows = TOOL.read_bmp((folder / "whole.bmp").read_bytes())
            self.assertEqual((width, height), (37, 23))
            for y in range(height):
                self.assertEqual(rows[y], b"".join(bytes(panel_pixel(x, y)) for x in range(width)), y)
            width, height, rows = TOOL.read_bmp((folder / "crop.bmp").read_bytes())
            self.assertEqual((width, height), (11, 7))
            for y in range(height):
                self.assertEqual(rows[y], b"".join(bytes(panel_pixel(3 + x, 2 + y)) for x in range(width)), y)
            self.assertEqual((folder / "crop.bmp").stat().st_size, 54 + ((11 * 3 + 3) & ~3) * 7)   # rows padded to four bytes
            # the PNG for the page holds the same pixels
            png = TOOL.png_encode(width, height, rows)
            pw, ph, prows = png_rows(png)
            self.assertEqual((pw, ph, prows), (11, 7, rows))
            try:
                from PIL import Image
            except ImportError:
                return
            (folder / "crop.png").write_bytes(png)
            image = Image.open(folder / "crop.png").convert("RGB")
            self.assertEqual(image.getpixel((4, 3)), panel_pixel(3 + 4, 2 + 3))
            bmp = Image.open(folder / "crop.bmp").convert("RGB")          # a general viewer reads the target's BMP too
            self.assertEqual(bmp.getpixel((4, 3)), panel_pixel(3 + 4, 2 + 3))

    def test_reader_refuses_what_the_writer_never_writes(self):
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            write_shot_bmps(Path(folder))
            good = (Path(folder) / "crop.bmp").read_bytes()
        for bad in (b"", b"BM", good[:60], b"XX" + good[2:], good[:28] + b"\x20\x00" + good[30:],   # 32 bits
                    good[:30] + b"\x01\x00\x00\x00" + good[34:],                                      # compressed
                    good[:18] + struct.pack("<i", 0) + good[22:], good[:18] + struct.pack("<i", 100000) + good[22:]):
            with self.assertRaises((ValueError, struct.error)):
                TOOL.read_bmp(bad)

    def test_summary_lists_the_pictures(self):
        report = REPORT.replace("duplicates=0", "duplicates=0 shots=2 shot_ms=2100").replace("open_ms=900", "open_ms=900 shot=none") + \
            "SHOT shell.menu shell.menu-menu-start.bmp\nSHOT shell.menu shell.menu-menu-start-programs.bmp\nSHOT shell.menu shell.menu-menu-start.bmp\n" \
            "SHOT bad name x.bmp\nSHOT shell.menu ../up.bmp\nSUMMARY checks=2 passed=1 failed=1\n"
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            path = Path(folder) / "AREAREPORT.TXT"
            path.write_text(report)
            text = subprocess.run([sys.executable, str(ROOT / "scripts/test/area_selftest.py"), "summary", str(path)],
                                  capture_output=True, text=True)
            data = subprocess.run([sys.executable, str(ROOT / "scripts/test/area_selftest.py"), "summary", str(path), "--json"],
                                  capture_output=True, text=True)
        self.assertEqual(text.returncode, 1, text.stdout + text.stderr)          # a check failed; pictures never change the verdict
        self.assertIn("shots: 2 pictures, 1 checks without an answer, 0 with a failed capture", text.stdout)
        self.assertIn("shots unanswered: cp.display", text.stdout)
        self.assertIn("SHOT shell.menu shell.menu-menu-start.bmp", text.stdout)
        self.assertIn("SHOT shell.menu shell.menu-menu-start-programs.bmp", text.stdout)
        self.assertNotIn("x.bmp", text.stdout)                                    # an invalid line is not a picture
        self.assertNotIn("up.bmp", text.stdout)
        self.assertEqual(json.loads(data.stdout)["shots"], [{"check": "shell.menu", "file": "shell.menu-menu-start.bmp"},
                                                            {"check": "shell.menu", "file": "shell.menu-menu-start-programs.bmp"}])
        # a report without pictures (a run without a waiter) still summarises
        plain = TOOL.parse_report(REPORT + "SUMMARY checks=1\n")
        self.assertEqual(plain.shots, [])
        self.assertEqual(TOOL.shot_lines(plain)[0], "shots: 0 pictures, 0 checks without an answer, 0 with a failed capture")

    def index(self, folder, *extra):
        return subprocess.run([sys.executable, str(ROOT / "scripts/test/area_selftest.py"), "shots-index", str(folder), *extra],
                              capture_output=True, text=True)

    def test_contact_sheet(self):
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            folder = Path(folder)
            shots = folder / "shots"
            shots.mkdir()
            write_shot_bmps(shots)
            (shots / "shell.menu-menu-start.bmp").write_bytes((shots / "whole.bmp").read_bytes())
            (shots / "cp.display-control.bmp").write_bytes((shots / "crop.bmp").read_bytes())
            (shots / "cp.mouse-control.bmp").write_bytes((shots / "crop.bmp").read_bytes())      # on disk, not in the report
            (shots / "stray.bmp").write_bytes(b"not a bmp")
            (shots / "whole.bmp").unlink()
            (shots / "crop.bmp").unlink()
            report = REPORT.replace("reason=not_settled", "reason=not_settled<img>").replace("CHECK FAIL", "CHECK FAIL") + \
                "SHOT shell.menu shell.menu-menu-start.bmp\nSHOT cp.display cp.display-control.bmp\n" \
                "SHOT cp.display cp.display-gone.bmp\nSUMMARY checks=2\n"
            (folder / "AREAREPORT.TXT").write_text(report)
            r = self.index(folder)
            self.assertEqual(r.returncode, 1, r.stdout + r.stderr)                   # the report names a picture the folder lacks
            self.assertIn("missing picture cp.display-gone.bmp", r.stdout)
            self.assertIn("shots-index: 3 listed, 2 not in the report, 1 missing", r.stdout)
            page = (folder / "index.html").read_text()
            self.assertIn("<title>CiukiOS area self-test screenshots</title>", page)
            self.assertIn("run 0badc0de", page)
            for name in ("shell.menu-menu-start.bmp", "cp.display-control.bmp", "cp.mouse-control.bmp", "stray.bmp"):
                self.assertIn(name, page)
            self.assertIn('src="shots/shell.menu-menu-start.png"', page)            # the PNG for the page, the BMP behind the link
            self.assertIn('href="shots/shell.menu-menu-start.bmp"', page)
            self.assertTrue((shots / "shell.menu-menu-start.png").is_file() and (shots / "cp.display-control.png").is_file())
            width, height, _rows = png_rows((shots / "shell.menu-menu-start.png").read_bytes())
            self.assertEqual((width, height), (37, 23))
            self.assertIn("37x23", page)
            self.assertIn("11x7", page)
            self.assertIn("shell.menu", page)
            self.assertIn("<br>menu<br>", page)                                       # check kind from the manifest
            self.assertIn("Area 1:", page)                                            # grouped by area
            self.assertIn("cp.mouse", page)                                           # the unlisted file found by its check-id prefix
            self.assertIn("unreadable", page)                                         # stray.bmp
            self.assertIn("missing", page)
            self.assertIn("not_settled&lt;img&gt;", page)                              # report text is escaped
            self.assertNotIn("<img>", page)
            self.assertIn("fail", page)                                               # the failed check's card is marked
            # --no-png points the page at the BMPs
            for png in shots.glob("*.png"):
                png.unlink()
            r = self.index(folder, "--no-png")
            self.assertEqual(r.returncode, 1)
            self.assertFalse(list(shots.glob("*.png")))
            self.assertIn('src="shots/shell.menu-menu-start.bmp"', (folder / "index.html").read_text())

    def test_contact_sheet_without_a_report_or_pictures(self):
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            folder = Path(folder)
            r = self.index(folder)
            self.assertEqual(r.returncode, 2, r.stdout + r.stderr)                   # nothing to show
            write_shot_bmps(folder)
            (folder / "crop.bmp").rename(folder / "cp.display-control.bmp")
            (folder / "whole.bmp").unlink()
            r = self.index(folder)                                                    # no report: pictures are matched by name
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn("0 listed, 1 not in the report, 0 missing", r.stdout)
            self.assertIn("cp.display", (folder / "index.html").read_text())
            self.assertEqual(self.index(folder / "nope").returncode, 2)
            self.assertEqual(self.index(folder, "--report", str(folder / "absent.txt")).returncode, 2)

    def test_driver_hooks_and_shared_capture(self):
        driver = (ROOT / "apps/areatest/areatest_main.c").read_text()
        for function in ("check_launch", "check_frames", "check_input", "check_files"):
            body = driver.split(f"static unsigned {function}(", 1)[1].split("\nstatic ", 1)[0]
            self.assertIn("shoot_window(", body, function)                           # a shot per window check, after its measurements
            self.assertIn("c->program, &status);", body, function)                     # fx-areafix2: and the overlap check
        self.assertIn("menu_shots(a, c, menu_tree.nk, menu_tree.kinds, menu_tree.parent, menu_tree.parent_index, menu_tree.label);", driver)   # the levels of the census's last pass
        launch = driver.split("static unsigned check_launch(", 1)[1].split("\nstatic ", 1)[0]
        self.assertLess(launch.index('"settled_ms"'), launch.index("shoot_window("))      # after the settle figure
        self.assertLess(launch.index("shoot_window("), launch.index("close_program(a, c, &o, 8000)", launch.index("shoot_window(")))
        menus = driver.split("static void menu_shots(", 1)[1].split("\n}\n", 1)[0]
        self.assertEqual(menus.count("shots.spent_ms +="), 2)                              # the menu's open, settle and close are shot time
        census = driver.split("static unsigned check_menu(", 1)[1].split("\nstatic ", 1)[0]
        self.assertLess(census.index('"missing_icons"'), census.index("menu_shots("))     # the census verdict is complete before any shot
        run = driver.split("static void run_check(", 1)[1].split("\nstatic ", 1)[0]
        self.assertIn("shots_check_begin();", run)
        self.assertIn("elapsed_ms(t0) - (unsigned)shots.spent_ms", run)                  # no bound or ms includes a shot's wait
        self.assertIn("shots_report(text, sizeof(text), &n);", driver)
        self.assertNotIn("ciuki_devctl", driver)                                         # the driver never captures
        self.assertIn("MENU_SHOW_DEPTH 4u", driver)
        self.assertIn("MENU_SHOW_CLOSE 0xffu", driver)
        shell_h = (ROOT / "apps/desktop/shell.h").read_text()
        self.assertIn("#define AT_SHOW_DEPTH 4u", shell_h)
        self.assertIn("#define AT_SHOW_CLOSE 0xffu", shell_h)
        waiter = (ROOT / "apps/sshd/shell/areatest.c").read_text()
        self.assertIn("shell_capture_panel(s,", waiter)
        self.assertNotIn("ciuki_devctl", waiter)                                         # one capture implementation
        screenshot = (ROOT / "apps/sshd/shell/screenshot.c").read_text()
        self.assertEqual(screenshot.count("DISPLAY_GET_CAPTURE, &q"), 2)
        self.assertIn("at_bmp_write(", screenshot)
        self.assertNotIn("put32", screenshot)                                            # the BMP writer exists once, in shots.c
        kernel = (ROOT / "src/kernel/proc/syscalls_file.c").read_text()
        self.assertIn("if (!security_sshd_lineage(p)) return -EPERM;", kernel)           # the kernel check is not widened
        protocol = (ROOT / "apps/desktop/protocol.h").read_text()
        self.assertIn("DESK_AT_INPUT, DESK_AT_MENU_SHOW, DESK_AT_LAST = DESK_AT_MENU_SHOW", protocol)
        # fx-areafix2 item 1: the covering windows follow fx-areafix1's words; a covered window fails "overlapped"
        self.assertIn("s->have_cover = a->payload_n >= 60;", driver)
        self.assertIn('at_set_reason(c, "overlapped");', driver)
        desk = (ROOT / "apps/desktop/areatest_desk.c").read_text()
        self.assertIn("content, w->caret_damages, ping, over, over_id, over_pid};", desk)

    def test_documented(self):
        text = (ROOT / "docs/design/area-selftest.md").read_text()
        for marker in ("## 7. Screenshots", "shot.req", "shot.ack", "shots-index", "DESK_AT_MENU_SHOW", "AT_SHOT_MISS_LIMIT"):
            self.assertIn(marker, text, marker)


class Wiring(unittest.TestCase):
    def test_build_and_staging(self):
        desktop = (ROOT / "apps/desktop/build_desktop.py").read_text()
        self.assertIn('"areatest": ["../areatest/areatest_main.c", "../areatest/model.c", "../areatest/shots.c"]', desktop)
        self.assertIn('"areatest_desk.c", "../areatest/model.c"', desktop)
        image = (ROOT / "scripts/build_image.py").read_text()
        self.assertIn('"/Programs/areatest": DESKTOP / "areatest"', image)
        self.assertIn('"/System/AreaTest/AREATEST.LST": ROOT / "config/area-selftest.lst"', image)
        self.assertIn('"/System/AreaTest/AREADOS.COM"', image)
        self.assertIn('"/System/AreaTest/BROWSER.HTM": ROOT / "src/probes/areatest/browser.html"', image)   # fx-gap61 NW-8
        self.assertTrue((ROOT / "src/probes/areatest/browser.html").is_file())
        sshd = (ROOT / "apps/sshd/build_sshd.py").read_text()
        self.assertIn('"areatest"]', sshd)
        self.assertIn('apps/areatest/model.c", objdir / "shell_areatest_model.o"', sshd)
        self.assertIn('apps/areatest/shots.c", objdir / "shell_areatest_shots.o"', sshd)      # fx-areashots
        self.assertIn('ROOT / "apps/areatest/shots.c", ROOT / "apps/areatest/shots.h"', sshd)  # the payload's input digest
        icons = (ROOT / "apps/libdeskui/icon_map.c").read_text()
        self.assertIn('{"program:areatest", "applications-system"}', icons)
        shell = (ROOT / "apps/desktop/shell.c").read_text()
        self.assertIn('{"areatest", N_("Area Self-Test"), "applications-system", "hidden", NULL, NULL}', shell)

    def test_desktop_gate(self):
        """The driver's powers exist only for the launch the trial watcher started."""
        desk = (ROOT / "apps/desktop/areatest_desk.c").read_text()
        self.assertIn("at_trial_ssh_enabled", desk)
        self.assertIn("at_request_should_launch", desk)
        self.assertIn('desk_task_launch_args(d, "areatest", args, AT_REQUEST_ARGC)', desk)
        self.assertIn("if (!c->selftest) { reply(d, i, p->serial, p->request, -EPERM, NULL, 0); return; }", desk)
        desktop = (ROOT / "apps/desktop/desktop.c").read_text()
        self.assertIn("c->selftest=desk_areatest_claim && desk_areatest_claim(program->name);", desktop)
        client = (ROOT / "apps/desktop/client.c").read_text()
        self.assertIn("if (c->taskman || c->sysapp || c->selftest) desk_task_windows(d, i, p.serial);", client)
        self.assertIn("int selftest_request = c->selftest && !c->taskman", client)
        header = (ROOT / "apps/desktop/areatest_desk.h").read_text()
        for name in ("poll", "claim", "request", "launch", "frames_pending", "frames_answer"):
            self.assertIn(f"#pragma weak desk_areatest_{name}", header)

    def test_ssh_command(self):
        builtins = (ROOT / "apps/sshd/shell/builtins.c").read_text()
        before_admin, after_admin = builtins.split('if (!s->admin)', 1)
        self.assertNotIn("shell_areatest", before_admin.split("shell_execute", 1)[1])   # administrators only
        self.assertIn('if (IS("ciuki-areatest")) return shell_areatest(s, argc, argv);', after_admin)
        self.assertIn("ciuki-areatest run|start|wait|report|status|shots", builtins)
        source = (ROOT / "apps/sshd/shell/areatest.c").read_text()
        self.assertIn('read_system_log("BOOT.LOG"', source)
        self.assertIn('read_system_log("SELFTEST.LOG"', source)

    @unittest.skipUnless(shutil.which("nasm"), "nasm")
    def test_dos_fixture_assembles(self):
        OUT.mkdir(parents=True, exist_ok=True)
        target = OUT / "AREADOS.COM"
        subprocess.run(["nasm", "-f", "bin", str(ROOT / "src/probes/dos/area_dos.asm"), "-o", str(target)], check=True)
        data = target.read_bytes()
        self.assertLess(len(data) + 0x100 + 2 * 2048, 0xF000)     # code, data and the DMA area fit under the stack
        self.assertIn(b"AREADOS frames=$", data)
        self.assertIn(b"BLASTER=", data)
        self.assertEqual(data[:3], bytes([0xFC, 0x31, 0xC0]))      # cld; xor ax,ax


if __name__ == "__main__":
    unittest.main()

"""fx-area-selftest: host checks of the area self-test (no QEMU, no image).

- the shared C model (apps/areatest/model.c): manifest, rows, report round
  trip, request gate of the desktop, log slices, T-boot merge (ASan/UBSan);
- the desktop protocol's AREATEST/AREATEST_RESULT parse (apps/desktop/protocol.c);
- config/area-selftest.lst covers every inventory row exactly once, and the C
  parser and the Python mirror (scripts/test/area_selftest.py) read it the same;
- the host summary tool on recorded reports (PASS, FAIL, incomplete, T-boot merge);
- the wiring: build lists, staging, icon map, help text, SSH command, DOS fixture.
SPDX-License-Identifier: MIT"""
import importlib.util
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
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
        for cid, seconds in (("gfx.gl_fullscreen", 5), ("gfx.gl_window", 3)):
            self.assertEqual(checks[cid].kind, "gl", cid)
            self.assertIn(f"[gfxdemo] benchmark seconds={seconds} *status=ok ", checks[cid].expect, cid)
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


class Wiring(unittest.TestCase):
    def test_build_and_staging(self):
        desktop = (ROOT / "apps/desktop/build_desktop.py").read_text()
        self.assertIn('"areatest": ["../areatest/areatest_main.c", "../areatest/model.c"]', desktop)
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
        self.assertIn("ciuki-areatest run|start|wait|report|status", builtins)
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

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
    def test_foreground_deferral(self):
        binary = build("foreground_deferral_test", [ROOT / "tests/host/desktop/foreground_deferral_test.c",
            ROOT / "apps/desktop/areatest_desk.c"], ["-D_POSIX_C_SOURCE=200809L",
            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
            "-I" + str(ROOT / "src/kernel/include"), "-I" + str(ROOT / "apps/desktop")])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS fx-fglock deferral:", result.stdout)
        self.assertIn("PASS fx-areafix gate:", result.stdout)
    def test_game_media(self):
        binary = build("areatest_game_media", [ROOT / "tests/host/areatest/game_media_test.c"],
                       ["-D_GNU_SOURCE", "-I", str(ROOT / "src/kernel/include")])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS game media:", result.stdout)

    def test_game_family(self):
        binary = build("areatest_game_family", [ROOT / "tests/host/areatest/game_family_test.c"],
                       ["-I", str(ROOT / "src/kernel/include")])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS game family:", result.stdout)

    def test_game_quit_sequence(self):
        binary = build("areatest_game_quit", [ROOT / "tests/host/areatest/game_quit_test.c",
                                              ROOT / "apps/areatest/model.c"])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS game quit sequences", result.stdout)

    def test_runtime_observers_and_pif(self):
        for name in ("widgets","pif"):
            binary=build("areatest_"+name,[ROOT / f"tests/host/areatest/{name}_test.c"],
                         ["-I",str(ROOT / "src/kernel/include")])
            result=subprocess.run([str(binary)],capture_output=True,text=True,timeout=30)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_runtime_printing(self):
        binary=build("areatest_printing",[ROOT / p for p in ("tests/host/areatest/printing_test.c","apps/libprint/print.c","apps/libprint/render.c")],
                     ["-D_POSIX_C_SOURCE=200809L","-pthread"])
        with tempfile.TemporaryDirectory(dir=OUT) as temporary:
            result=subprocess.run([str(binary),temporary],capture_output=True,text=True,timeout=30)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_settings_transaction(self):
        binary = build("areatest_settings_test", [ROOT / p for p in ("tests/host/areatest/settings_test.c",
                       "apps/desktop/settings.c", "apps/desktop/theme.c", "apps/desktop/access.c")],
                       ["-D_POSIX_C_SOURCE=200809L", "-I", str(ROOT / "src/kernel/include"), "-lm"])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_pointer(self):
        binary = build("areatest_pointer_test", [ROOT / "tests/host/areatest/pointer_test.c"])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_optional_media(self):
        binary = build("areatest_media_test", [ROOT / "tests/host/areatest/media_test.c"],
                       ["-D_GNU_SOURCE", "-I", str(ROOT / "src/kernel/include")])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS areatest optional media", result.stdout)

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


class RuntimeInfrastructure(unittest.TestCase):
    def test_rejects_unsafe_recipe_order(self):
        bad = ['pointer:click,caption;open:files', 'open:files;pointer:hover,network,99', 'settings:access;open:files', 'settings:restore;open:files', 'settings:save;settings:save;open:files', 'settings:save;open:files;settings:restore', 'scope:begin;scope:begin;open:files', 'scope:end;open:files', 'open:files;dropto:left,sub', 'open:files;anchor:a;close;open:files;dropto:left,sub', 'hold:rshift=8500;open:files', 'open:files;hold:rshift=0', 'open:files;hold:rshift=10001', 'open:files;path:a', 'clipempty;open:files;path:../a', 'uistate:tip=1;open:files', 'open:files;uistate:tip=2', 'printqueue:drivers;open:files', 'printqueue:prepare;printqueue:prepare;open:files']
        c=(ROOT / "tests/host/areatest/model_test.c").read_text()
        for recipe in bad:
            with self.assertRaises(TOOL.ManifestError,msg=recipe):
                TOOL.parse_steps(recipe)
            self.assertIn('"'+recipe+'"',c)


class RoundThreeRuntime(unittest.TestCase):
    BAD = ["open:files;watch:other", "open:files;watch:files;watch:help", "open:files;adopt:files",
           "open:files;watch:files;adopt:help", "open:files;use:0", "open:files;peer:files;use:1",
           "open:files;selected:-1", "open:files;marquee:one", "open:files;modifiers:alt", "open:files;dragto:sub",
           "open:files;dragend", "open:files;filesview:scrolled", "open:files;allended", "open:files;state:sized-n"]

    def test_invalid_sequences_match_c_oracle(self):
        c = (ROOT / "tests/host/areatest/model_test.c").read_text()
        for recipe in self.BAD:
            with self.assertRaises(TOOL.ManifestError, msg=recipe):
                TOOL.parse_steps(recipe)
            self.assertIn('"' + recipe + '"', c)

    def test_complete_row_recipes(self):
        m = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        for row in ("WM-5", "WM-7", "KB-11", "DT-1", "DD-4", "FM-19", "FM-38", "PR-4"):
            self.assertFalse(m.rows[row].gap, row)
            self.assertTrue(any(row in c.rows and c.id.startswith('cx3.') for c in m.checks.values()))
        for edge in ("n", "ne", "e", "se", "s", "sw", "w", "nw"):
            self.assertTrue(any('state:sized-' + edge + ';' in c.steps for c in m.checks.values()))
        for app in ("ciuknote", "wordpad", "paint", "viewer", "browser"):
            steps = TOOL.parse_steps(m.checks['cx3.print_' + app].steps)
            self.assertEqual(steps[0], ('printqueue', 'prepare'))
            self.assertIn(('printqueue', 'drain'), steps)
            self.assertTrue(any(v == 'contains' and o.startswith('Print/ps.out=') for v, o in steps))
        self.assertIn(('allended', ''), TOOL.parse_steps(m.checks['cx3.folder_lifecycle'].steps))


class CxRuntimeFixThree(unittest.TestCase):
    def test_shortcut_record(self):
        binary = build("areatest_link", [ROOT / "tests/host/areatest/link_test.c"],
                       ["-D_POSIX_C_SOURCE=200809L", "-I", str(ROOT / "src/kernel/include"),
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h")])
        with tempfile.TemporaryDirectory(dir=OUT) as temp:
            result = subprocess.run([str(binary), temp], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_cd_prerequisite_grammar(self):
        self.assertEqual(TOOL.parse_steps("fixture:cdrom;open:dosbox;ended")[0], ("fixture", "cdrom"))
        self.assertEqual(TOOL.parse_steps("open:files;link:sub=alpha.txt")[-1], ("link", "sub=alpha.txt"))
        for bad in ("open:files;fixture:cdrom", "fixture:cdrom;fixture:cdrom;open:files",
                    "open:files;link:sub=", "open:files;link:sub=../owner", "open:files;link:sub=/owner", "open:files;link:sub=."):
            with self.assertRaises(TOOL.ManifestError):
                TOOL.parse_steps(bad)

    def test_guest_instruction_flow(self):
        OUT.mkdir(parents=True, exist_ok=True)
        coms = []
        for stem in ("input", "lfn", "idle"):
            com = OUT / ("area_" + stem + ".com")
            subprocess.run(["nasm", "-f", "bin", str(ROOT / f"src/probes/dos/area_{stem}.asm"), "-o", str(com)], check=True)
            coms.append(com)
        binary = build("areatest_dos_runtime", [ROOT / "tests/host/areatest/dos_runtime_test.c"], ["-lx86emu"])
        result = subprocess.run([str(binary), *map(str, coms)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS DOS runtime fixtures", result.stdout)

    def test_recipes_and_staging(self):
        m = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        mapping = {"dos_idle": "DOS-4", "dos_input": "DOS-10", "dos_lfn_cd": "DOS-8",
                   "drag_move": "FM-14", "drag_copy": "FM-14", "drag_link": "FM-15", "replace_cancel": "FM-21"}
        for name, row in mapping.items():
            check = m.checks["cx5." + name]
            self.assertEqual(check.rows, [row])
            self.assertFalse(m.rows[row].gap)
            steps = TOOL.parse_steps(check.steps)
            if name in ("drag_copy", "drag_link"):
                modifier = "ctrl" if name == "drag_copy" else "ctrl+shift"
                self.assertLess(steps.index(("dragto", "sub")), steps.index(("modifiers", modifier)))
                self.assertLess(steps.index(("modifiers", modifier)), steps.index(("dragend", "")))
            if name.startswith("dos_"):
                command = next(o for v, o in steps if v == "open" and o.startswith("dosbox "))
                # Existing waited mode avoids the intentional early-exit hold;
                # the existing area option confines DOS profile writes to scratch.
                self.assertIn("--areatest --waited --executable D:\\System\\AreaTest\\", command)
                self.assertTrue(command.endswith(" --arguments x --directory D:\\"))
                self.assertEqual(steps[-1], ("ended", ""))
                self.assertTrue(check.expect and check.reject)
        for row in ("FM-31", "FM-33", "FM-34", "FM-35", "FM-36", "DOS-9", "DOS-11",
                    "ST-10", "ST-11", "ST-12", "ST-13", "ST-14", "PR-6", "PW-7"):
            self.assertTrue(m.rows[row].gap, row)
        image = load("cxrtfix3_image", ROOT / "scripts/build_image.py")
        with tempfile.TemporaryDirectory(dir=OUT) as temp:
            payloads, dirs = image.area_selftest_payloads(Path(temp))
            self.assertEqual(dirs, {"/System/AreaTest"})
            for name in ("AREAIN", "AREALFN", "AREAIDLE"):
                self.assertTrue(payloads[f"/System/AreaTest/{name}.COM"].is_file())
            self.assertEqual(payloads["/System/AreaTest/Long name witness.txt"].read_bytes(), b"AreaLFN42\n")

    def test_production_log_predicates(self):
        binary = build("areatest_cxrtfix3_predicates", [ROOT / p for p in
                       ("tests/host/areatest/cxrtfix3_predicates_test.c", "apps/areatest/model.c")])
        result = subprocess.run([str(binary), str(TOOL.MANIFEST)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


class CxRuntime(unittest.TestCase):
    """fx-cxrtw32dos: observed operations, safe clipboard and explicit gaps."""
    BAD = ["remember;open:ciuknote", "state:focused;open:ciuknote", "open:ciuknote;state:bogus",
           "open:ciuknote;state:restored", "open:ciuknote;remember;close;open:ciuknote;state:moved",
           "open:ciuknote;remember:now", "open:ciuknote;ended:now", "open:ciuknote;dialog;ended",
           "open:ciuknote;ended;keys:enter", "clipempty:now;open:ciuknote", "open:ciuknote;clipempty",
           "clipempty;clipempty;open:ciuknote", "open:ciuknote;cliptext:hello", "clipempty;open:ciuknote;cliptext:"]

    def test_grammar(self):
        c = (ROOT / "tests/host/areatest/model_test.c").read_text()
        for bad in self.BAD:
            with self.assertRaises(TOOL.ManifestError, msg=bad):
                TOOL.parse_steps(bad)
            self.assertIn('"' + bad + '"', c)
        for state in TOOL.UI_STATES:
            text = "open:ciuknote;remember;state:" + state + ";ended"
            self.assertEqual(TOOL.parse_steps(text)[2], ("state", state))

    def test_rows(self):
        manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        for row in manifest.rows.values():
            if row.id.split("-")[0] in ("DOS", "KB", "WM", "DD", "CB", "TB"):
                self.assertNotEqual(row.gap, "no_runtime_check_yet", row.id)
                self.assertLess(len(row.gap), 48, row.id)
        for name in ("cxwm.topmost", "cxwm.modal", "cxwm.max_restore", "cxwm.move_size", "cxwm.minimize",
                     "cxwm.close", "cxkb.alt_esc", "cxkb.menubar", "cxkb.context", "cxkb.tabs", "cxcb.edit", "cxcb.interchange"):
            check = manifest.checks[name]
            self.assertEqual(check.kind, "ui")
            steps = TOOL.parse_steps(check.steps)
            self.assertTrue(any(v in ("state", "ended", "dialog", "text") for v, _ in steps))
            for row in check.rows:
                self.assertFalse(manifest.rows[row].gap)
        for name in ("cxcb.edit", "cxcb.interchange"):
            self.assertEqual(TOOL.parse_steps(manifest.checks[name].steps)[0], ("clipempty", ""))
        self.assertIn("cliptext:Win32reply42", manifest.checks["cxcb.interchange"].steps)
        self.assertIn("text:roundtrip.txt=Win32reply42", manifest.checks["cxcb.interchange"].steps)

    def test_dos_memory_instruction_flow(self):
        """Execute every COM instruction with independently checked service arguments,
        then reject an injected failure at each fallible service. No guest OS/image."""
        OUT.mkdir(parents=True, exist_ok=True)
        com = OUT / "AREAMEM.COM"
        subprocess.run(["nasm", "-f", "bin", str(ROOT / "src/probes/dos/area_mem.asm"), "-o", str(com)], check=True)
        binary = build("areatest_memory_test", [ROOT / "tests/host/areatest/memory_test.c"], ["-lx86emu"])
        result = subprocess.run([str(binary), str(com)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS AREAMEM instruction flow:", result.stdout)
        manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        check = manifest.checks["cxdos.memory"]
        self.assertEqual(check.program, "/System/AreaTest/AREAMEM.COM")
        self.assertEqual(check.rows, ["DOS-7"])
        self.assertIn("fixture=AREAMEM result=pass", check.expect[0])
        source = (ROOT / "src/kernel/vm/dosvm_bios.c").read_text()
        self.assertIn('"GWPROOF", "PMWPROOF", "AREAMEM"', source)
        self.assertIn('klog("[dosproof] vm=%u gen=%u fixture=%s result=%s"', source)

    def test_native_scratch_does_not_enter_recent_documents(self):
        main = (ROOT / "apps/ciuknote/main.c").read_text()
        self.assertIn('else if (!strcmp(argv[i], "--areatest")) areatest = 1;', main)
        self.assertIn('if (!test && !areatest) a->recent = host_recent;', main)


class Manifest(unittest.TestCase):
    def setUp(self):
        self.manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        self.inventory = TOOL.inventory_rows(TOOL.INVENTORY.read_text())

    def test_every_inventory_row_once(self):
        self.assertEqual(TOOL.check_manifest(self.manifest, self.inventory), [])
        self.assertEqual(list(self.manifest.rows), self.inventory)          # same order, nothing extra
        self.assertGreaterEqual(len(self.inventory), 350)
        self.assertEqual(sorted(self.manifest.areas), list(range(9)))       # core plus the eight fx-areas lanes
        self.assertEqual(TOOL.inventory_duplicates(TOOL.INVENTORY.read_text()), [])   # fx-betacases: one row per ID

    def test_inventory_summary_counts_the_rows(self):
        """fx-betacases: the summary table equals the Status column of the feature rows (six cells each, the
        four status words), so a merge cannot leave it stale (it said 216/106/28 against 326/17/8 rows)."""
        text = TOOL.INVENTORY.read_text()
        counts, section = {}, None
        words = ("done (runtime)", "done (host)", "partial", "missing")
        for line in text.splitlines():
            if line.startswith("## "):
                section = line
                continue
            if not section or not re.match(r"## ([0-9]+\.|External-format)", section):
                continue
            m = re.match(r"^\| ([A-Z][A-Z0-9]*-[0-9]+[a-z]?) \|", line)
            if not m:
                continue
            cells = [c.strip() for c in re.split(r"(?<!\\)\|", line.strip())[1:-1]]
            self.assertEqual(len(cells), 6, m.group(1))
            self.assertIn(cells[3], words, m.group(1))
            column = "cp" if m.group(1).startswith("CP-") else "other"
            counts[(cells[3], column)] = counts.get((cells[3], column), 0) + 1
        summary = text[text.index("## Summary of the inventory"):text.index("## Reconciliation")]
        for word in words:
            row = re.search(r"^\| %s \| (\d+) \| (\d+) \|$" % re.escape(word), summary, re.M)
            self.assertIsNotNone(row, word)
            other = counts.get((word, "other"), 0)
            self.assertEqual((int(row[1]), int(row[2])), (other + counts.get((word, "cp"), 0), other), word)
        total = re.search(r"^\| \*\*total\*\* \| \*\*(\d+)\*\* \| \*\*(\d+)\*\* \|$", summary, re.M)
        self.assertEqual(int(total[1]), len(TOOL.inventory_rows(text)))
        self.assertEqual(int(total[1]) - int(total[2]), sum(v for (w, c), v in counts.items() if c == "cp"))

    def test_duplicate_inventory_rows_are_reported(self):
        text = ("## 24. Windows programs\n| W32-2 | a | b | partial | x | y |\n| W32-3 | a | b | partial | x | y |\n"
                "| W32-2 | a | b | done (host) | x | z |\n## Summary\n| W32-3 | not a feature row |\n")
        self.assertEqual(TOOL.inventory_rows(text), ["W32-2", "W32-3"])
        self.assertEqual(TOOL.inventory_duplicates(text), ["inventory row W32-2 appears 2 times"])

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
            expected.append(f"check {c.id} {c.kind} {c.area} {c.bound} {c.program}|{c.arg}|{c.kernel}|{preds}|{','.join(c.rows)}|{c.steps}")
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


class UiSessions(unittest.TestCase):
    """fx-rtfm: the scripted Files, common-dialog and interchange checks (kind ui, docs/design/area-selftest.md 10)."""

    # round 2 (lead decision 4): FM-3 (Files' arrangement record), CD-8 and XF-1..XF-4 (Win32 fixtures) are checked
    ROWS_CHECKED = ("FM-3", "FM-11", "FM-12", "FM-13", "FM-14", "FM-15", "FM-16", "FM-17", "FM-18", "FM-20", "FM-21", "FM-22",
                    "FM-23", "FM-24", "FM-29", "FM-32", "FM-37", "CD-1", "CD-3", "CD-7", "CD-8", "CD-9", "CD-10",
                    "XF-1", "XF-2", "XF-3", "XF-4", "XF-5", "XF-6", "FM-19", "FM-38")
    ROWS_REASONED = ("FM-31", "FM-33", "FM-34", "FM-35", "FM-36")
    BAD = ["", "keys:enter", "open:files;open:files", "open:files;gone", "open:files;dialog;close",
           "open:files;dialog;dialog", "open:Files", "open:files;frob:x", "open:files;keys:ctrl+", "open:files;keys:hyper+c",
           "open:files;keys:a+b+c+d+e+f+g", "open:files;type:a-b", "open:files;alt:files|menu|Edit", "open:files;alt:files|Edit",
           "open:files;alt:FILES|m|&Edit", "open:files;dialog:@files|Rename", "open:files;dialog:~", "open:files;title:a/b",
           "open:files;title:", "mkfile:/etc/x;open:files", "mkfile:../x;open:files", "mkfile:a//b;open:files", "exists:.;open:files",
           "mkfile:x=abc;open:files", "mkfile:x=67108865;open:files", "size:x;open:files", "text:x=;open:files", "count:.=x;open:files",
           "open:files;wait:0", "open:files;wait:60001", "open:files;close;settle", "open:files;settle:now", "open:files;;close",
           "mkdir:a*b;open:files", "open:files;close trailing",
           # round 3: run (no window: no window steps after it), contains, same
           "run:Regedit", "run:regedit;settle", "open:files;run:regedit", "run:regedit;same:a.reg;", "run:regedit;same:a=../b", "run:regedit;same:a=.", "run:regedit;contains:a", "run:regedit;contains:a=", "keys:enter;run:regedit",
           "media:usb;open:files", "open:files;media:ntfs", "mkfile:x;media:floppy;open:files"]

    def setUp(self):
        self.manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())

    @staticmethod
    def catalog(domain):
        """msgctxt/msgid -> msgstr of the domain's Italian catalogue (config/l10n.json)."""
        spec = json.loads((ROOT / "config/l10n.json").read_text())["domains"][domain]
        entries, current, field = {}, {"msgctxt": "", "msgid": "", "msgstr": ""}, None
        def flush():
            if current["msgid"]:
                entries[(current["msgctxt"], current["msgid"])] = current["msgstr"]
        for line in (ROOT / spec["catalog"] / "it.po").read_text().splitlines() + [""]:
            m = re.match(r'^(msgctxt|msgid|msgstr) "(.*)"$', line)
            if m:
                if m.group(1) == "msgctxt" or (m.group(1) == "msgid" and field == "msgstr"):
                    flush()
                    current = {"msgctxt": "", "msgid": "", "msgstr": ""}
                field = m.group(1)
                current[field] = m.group(2).encode().decode("unicode_escape")
            elif line.startswith('"') and field:
                current[field] += line[1:-1].encode().decode("unicode_escape")
            elif not line.strip():
                flush()
                current, field = {"msgctxt": "", "msgid": "", "msgstr": ""}, None
        return entries, spec["sources"][0]

    def test_rows(self):
        covered = {r for c in self.manifest.checks.values() for r in c.rows}
        for rid in self.ROWS_CHECKED:
            self.assertIn(rid, covered, rid)
            self.assertEqual(self.manifest.rows[rid].gap, "", rid)
        for rid in self.ROWS_REASONED:
            gap = self.manifest.rows[rid].gap
            self.assertTrue(gap and gap != "no_runtime_check_yet" and len(gap) < 48, rid)
        for row in self.manifest.rows.values():
            if row.id.split("-")[0] in ("FM", "CD", "XF"):
                self.assertNotEqual(row.gap, "no_runtime_check_yet", row.id)

    def test_python_refuses_what_c_refuses(self):
        # the same list is refused by at_ui_parse in tests/host/areatest/model_test.c (test_ui)
        for text in self.BAD:
            with self.assertRaises(TOOL.ManifestError, msg=text):
                TOOL.parse_steps(text)
        self.assertEqual(len(TOOL.parse_steps("open:files;close;")), 2)
        c_test = (ROOT / "tests/host/areatest/model_test.c").read_text()
        for text in self.BAD:
            self.assertIn('"' + text + '"', c_test, text)

    def test_translated_labels_exist(self):
        """Every access key and title a script looks up is a msgid of that domain (with its context), has an
        ASCII access key in English and Italian, and is used by the program's source."""
        for c in self.manifest.checks.values():
            if c.kind != "ui":
                continue
            for verb, operand in TOOL.parse_steps(c.steps):
                spec = operand[1:] if verb in ("dialog", "title") and operand.startswith("@") else operand if verb in ("alt", "letter") else None
                if spec is None:
                    continue
                domain, context, msgid = spec.split("|")
                entries, source = self.catalog(domain)
                self.assertIn((context, msgid), entries, f"{c.id}: {spec} not in {domain} it.po")
                code = "".join(path.read_text(errors="replace") for path in (ROOT / source).rglob("*") if path.suffix in (".c", ".h", ".inc"))
                self.assertIn(json.dumps(msgid), code, f"{c.id}: {msgid!r} not used by {source}")
                if verb in ("alt", "letter"):
                    for label in (msgid, entries[(context, msgid)] or msgid):
                        key = TOOL._ui_mnemonic(label)
                        self.assertTrue(key and key.isascii() and key.isalnum(), f"{c.id}: {label!r} has no typeable access key")

    def test_scripts_stay_in_the_scratch_folder(self):
        """Sessions open the scratch folder (or C:'s root for its Properties) and undo only their own operation:
        a Ctrl+Z after a Delete needs the Recycle Bin route (binpolicy first), or it would undo the user's last one."""
        for c in self.manifest.checks.values():
            if c.kind != "ui":
                continue
            steps = TOOL.parse_steps(c.steps)
            for verb, operand in steps:
                if verb == "open":
                    program, _, argument = operand.partition(" ")
                    # fx-t23verify: an authored Win32 fixture (its files stay in its own temporary folder) opened through the shell
                    fixture = program == "shell-open" and argument.startswith("/System/Win32/Fixtures/") and " " not in argument
                    dos_fixture = program == "dosbox" and argument in {
                        "--areatest --waited --executable D:\\System\\AreaTest\\" + name + ".COM --arguments x --directory D:\\"
                        for name in ("AREAIN", "AREALFN", "AREAIDLE")}
                    zip_fixture = program == "files" and argument == "zip:%S/stage.zip|"
                    self.assertTrue(argument in ("", "/") or argument.startswith("%S") or fixture or dos_fixture or zip_fixture or (program=="netsurf" and argument.startswith("file://%S/")) or (program=="control" and argument in ("--panel=network","--panel=power","--panel=display")) or (program=="dosbox" and argument=="--areatest --pif %S/probe.pif --properties"), f"{c.id}: {operand}")
                if verb == "keys" and "ctrl+z" in operand.split():
                    self.assertEqual(operand, "ctrl+z", c.id)   # alone, right after the operation it undoes
            deletes = any(v == "keys" and o in ("del", "shift+del") for v, o in steps)
            undo = any(v == "keys" and o == "ctrl+z" for v, o in steps)
            if deletes:
                self.assertEqual(steps[0][0], "binpolicy", c.id)
            if undo and any(v == "open" and o.startswith("files ") for v, o in steps):   # Files' Undo, not an edit control's
                self.assertTrue(any(v == "keys" and o in ("del", "f2") for v, o in steps), c.id)
            self.assertLess(len(c.steps), 640)
        self.assertIn('#define AT_SCRATCH_DIR AT_REPORT_DIR "/AreaTest"', (ROOT / "apps/areatest/model.h").read_text())

    def test_round3_verbs_and_the_registry_check(self):
        """Round 3: run (a windowless program that must end), contains, same, and mktext's \\n escapes; XF-5's check
        drives only REGEDIT's command line on the scratch key Desktop\\AreaTestXF5 and files in the scratch folder,
        removing the key first and last."""
        steps = TOOL.parse_steps("run:regedit /S x;mktext:a.reg=[Desktop\\K]\\nv = 1\\n;contains:a.reg=v = 1;same:a.reg=b.reg")
        self.assertEqual([v for v, _ in steps], ["run", "mktext", "contains", "same"])
        check = self.manifest.checks["xf.reg_cmdline"]
        self.assertEqual((check.kind, list(check.rows)), ("ui", ["XF-5"]))
        steps = TOOL.parse_steps(check.steps)
        runs = [o for v, o in steps if v == "run"]
        self.assertEqual(runs[0], "run:regedit /S /D Desktop\\AreaTestXF5".partition(":")[2])
        self.assertEqual(runs[-1].split()[:3], ["regedit", "/S", "/E"])
        self.assertEqual(runs[-2], "regedit /S /D Desktop\\AreaTestXF5")
        for operand in runs:
            words = operand.split()
            self.assertEqual(words[:2], ["regedit", "/S"], operand)   # silent: no message, no window
            for word in words[2:]:
                self.assertTrue(word in ("/D", "/E") or word.startswith("%S/") or word == "Desktop\\AreaTestXF5", operand)
        self.assertIn(("same", "back.reg=out.reg"), steps)
        self.assertIn(("contains", "out.reg=REGEDIT4"), steps)
        self.assertIn(("absent", "gone.reg"), steps)
        model = (ROOT / "apps/areatest/model.c").read_text()
        for verb in ('"run"', '"contains"', '"same"'):
            self.assertIn(verb, model)
        ui = (ROOT / "apps/areatest/ui.inc").read_text()
        self.assertIn("case AT_UI_RUN: return ui_run(a, c, st->operand);", ui)
        main = (ROOT / "apps/regedit/main.c").read_text()
        self.assertIn("re_cmd_parse(argc, argv, &command)", main)

    def test_files_sessions_use_a_private_undo(self):
        """Lead decision round 2, item 1: Files opened by a check journals in a private Undo context. The driver
        puts --areatest-undo before every Files GUI session's argument; Files is the only program that reads it, and no
        other source (menus, shortcuts, shell verbs, the desktop) spells it, so the normal UI never reaches it."""
        ui = (ROOT / "apps/areatest/ui.inc").read_text()
        self.assertIn("at_ui_private_argument(program, own_argument)", ui)
        self.assertIn('return program && !strcmp(program, "files") ? "--areatest-undo" : NULL;',
                      (ROOT / "apps/areatest/model.c").read_text())
        files = (ROOT / "apps/files/files.c").read_text()
        # fx-filesresident: a routed (resident) Files refuses the option; process-wide state stays the private copy's.
        self.assertIn('else if (!strcmp(argv[i],"--areatest-undo")) { if (routed) return 2; fm_undo_private=1;', files)
        self.assertEqual(files.count("if (fm_undo_private) (void)fm_undo_session_start(fm_native_vfs());"), 2)   # start and exit
        operations = (ROOT / "apps/files/operations.h").read_text()
        self.assertIn("#define FM_UNDO_FILE fm_session_file(fm_undo_private ? FM_SESSION_AREATEST_UNDO : FM_SESSION_UNDO)", operations)
        self.assertIn("#define FM_UNDO_LOCK_FILE fm_session_file(fm_undo_private ? FM_SESSION_AREATEST_UNDO_LOCK : FM_SESSION_UNDO_LOCK)", operations)
        spelled = sorted(str(path.relative_to(ROOT)) for top in ("apps", "sdk", "config", "scripts", "src")
                         for path in (ROOT / top).rglob("*") if path.is_file() and path.suffix in (".c", ".h", ".inc", ".py", ".lst", ".json", ".ini", ".reg", ".lnk", ".cfg")
                         and "--areatest-undo" in path.read_text(errors="replace"))
        self.assertEqual(spelled, ["apps/areatest/model.c", "apps/areatest/model.h", "apps/desktop/client.c", "apps/files/files.c", "apps/files/operations.h",
                                   "apps/files/operations.inc"])   # comments, the option and the one place that passes it
        uses_files = [c.id for c in self.manifest.checks.values() if c.kind == "ui" and any(v == "open" and o.split(" ")[0] == "files" for v, o in TOOL.parse_steps(c.steps))]
        self.assertGreaterEqual(len(uses_files), 10)

    def test_driver_hooks(self):
        driver = (ROOT / "apps/areatest/areatest_main.c").read_text()
        ui = (ROOT / "apps/areatest/ui.inc").read_text()
        self.assertIn('#include "ui.inc"', driver)
        self.assertIn("case AT_KIND_UI: s = check_ui(a, c, t0); break;", driver)
        for hook in ("at_ui_parse(c->steps", "ui_remove_tree(AT_SCRATCH_DIR, 0);", "ciuki_dpgettext(domain, context, msgid)",
                     "at_bin_policy(", "desk_session_path(cfg, sizeof(cfg), \"recycle.cfg\")", "close_program(a, c, &ui.o, 8000)",
                     "if (ui.o.reused) return -EBUSY;"):
            self.assertIn(hook, ui, hook)
        # Files' records the predicates name (apps/files/transfer.c job_record)
        # fm.arrange (FM-3): Files' arrangement record (apps/files/app.c arrange_record)
        self.assertIn('"[files] arrange pid=%u action=%s by=%s descending=%d view=%s auto=%d items=%u order=%s\\n"',
                      (ROOT / "apps/files/app.c").read_text())
        transfer = (ROOT / "apps/files/transfer.c").read_text()
        self.assertIn('"[files] job=%s start items=%u bytes=%llu"', transfer)
        # fx-inuse: the done record ends with the job's errno (error=0 when clean);
        # "errors=0" stays a prefix the area predicates match.
        self.assertIn('"[files] job=%s done ms=%u bytes=%llu rate_kbs=%u errors=%u error=%d"', transfer)
        # upd13d: the record keeps its upd13c form (anchored predicates in the
        # acceptance suites and the trial self-test end at title=).
        self.assertIn('"[desktop] window pid=%u window=%u owner=%u modal=%u state=%s title=%s"',
                      (ROOT / "apps/desktop/input.c").read_text())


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

    def test_aborted_run(self):
        """fx-areafix item 4: a run the driver stopped says so, after which check and why, and is not a pass."""
        report = REPORT + ("SUMMARY checks=2 passed=1 failed=1 skipped=0 kernel=0 aborted=1 "
                           "aborted_by=cp.display abort_reason=cleanup_failed\n")
        r = self.run_tool(report)
        self.assertEqual(r.returncode, 2, r.stdout + r.stderr)
        self.assertRegex(r.stdout, r"(?m)^ABORTED after=cp\.display reason=cleanup_failed pending=[1-9][0-9]*$")
        self.assertIn("FAIL check cp.display area=2 reason=not_settled", r.stdout)
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            path = Path(folder) / "R.TXT"; path.write_text(report)
            j = subprocess.run([sys.executable, str(ROOT / "scripts/test/area_selftest.py"), "summary", str(path), "--json"],
                               capture_output=True, text=True)
        self.assertEqual(json.loads(j.stdout)["aborted"], {"after": "cp.display", "reason": "cleanup_failed"})
        # not aborted: no line, no key value
        r = self.run_tool(REPORT + "SUMMARY checks=2 passed=1 failed=1\n")
        self.assertNotIn("ABORTED", r.stdout)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)

    def test_monitor_asleep_shot(self):
        """fx-areafix item 1: a capture refused because the monitor slept is named, not hidden in the failed count."""
        report = REPORT.replace("rows=CP-5 reason=not_settled open_ms=900",
                                "rows=CP-5 reason=not_settled open_ms=900 shot_failed=1 shot_error=monitor_asleep")
        r = self.run_tool(report + "SUMMARY checks=2 passed=1 failed=1\n")
        self.assertIn("shots failed, monitor asleep: cp.display", r.stdout)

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
        # fx-testsgreen: the waiter claims the request before it captures; the driver then waits for the end of the
        # write (AT_SHOT_SERVE_MS) so no picture is written while the next window's animation is measured
        self.assertLess(waiter.index("shot_ack(&r, AT_SHOT_CLAIMED"), waiter.index("shell_capture_panel(s,"))
        self.assertIn("if (ack.result == AT_SHOT_CLAIMED) { limit = (uint64_t)AT_SHOT_SERVE_MS * MS; continue; }", driver)
        screenshot = (ROOT / "apps/sshd/shell/screenshot.c").read_text()
        self.assertEqual(screenshot.count("DISPLAY_GET_CAPTURE, &q"), 2)
        self.assertIn("at_bmp_write(", screenshot)
        self.assertNotIn("put32", screenshot)                                            # the BMP writer exists once, in shots.c
        kernel = (ROOT / "src/kernel/proc/syscalls_file.c").read_text()
        self.assertIn("if (!security_sshd_lineage(p)) return -EPERM;", kernel)           # the kernel check is not widened
        protocol = (ROOT / "apps/desktop/protocol.h").read_text()
        self.assertIn("DESK_AT_INPUT, DESK_AT_MENU_SHOW, DESK_AT_END_TASK_DIALOG,\n       DESK_AT_DESKTOP, DESK_AT_POINTER, DESK_AT_TARGET, DESK_AT_OBSERVE, DESK_AT_RELOAD, DESK_AT_SCOPE,\n       DESK_AT_TERMINATE, DESK_AT_LAST = DESK_AT_TERMINATE", protocol)   # fx-q3stab: 9, fx-t23verify: 10 follows
        # fx-areafix2 item 1: the covering windows follow fx-areafix1's words; a covered window fails "overlapped"
        self.assertIn("s->have_cover = a->payload_n >= 60;", driver)
        self.assertIn('at_fail_reason(c, "overlapped");', driver)   # fx-areafix item 4: the first failure keeps its reason
        desk = (ROOT / "apps/desktop/areatest_desk.c").read_text()
        self.assertIn("content, w->caret_damages, ping, over, over_id, over_pid};", desk)

    def test_documented(self):
        text = (ROOT / "docs/design/area-selftest.md").read_text()
        for marker in ("## 7. Screenshots", "shot.req", "shot.ack", "shots-index", "DESK_AT_MENU_SHOW", "AT_SHOT_MISS_LIMIT",
                       "AT_SHOT_CLAIMED", "AT_SHOT_SERVE_MS", "cd_absent"):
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
        self.assertIn("at_watch_decide", desk)   # fx-sshchk item 6: at_request_should_launch + the run record
        # fx-sshchk item 6: the run record is on disk before the launch, a refused or cancelled request is consumed
        self.assertLess(desk.index("int e = run_store(&next);"), desk.index("int pid = desk_areatest_start(d, &q);"))
        self.assertIn("at_run_adopt(&watch.run, now)", desk)
        self.assertIn("if (action == AT_WATCH_REFUSE)", desk)
        shell = (ROOT / "apps/sshd/shell/areatest.c").read_text()
        self.assertIn('if (!strcmp(sub, "cancel")) return cancel(s, argc > 2 ? argv[2] : NULL);', shell)
        self.assertIn("if (run.state == AT_RUN_RUNNING) {", shell)
        driver = (ROOT / "apps/areatest/areatest_main.c").read_text()
        self.assertIn("cancelled(a, du_now())", driver)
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
        # fx-sshchk item 8: shell_scp_command has its own administrator check; the dispatcher's is in shell_execute
        before_admin, after_admin = builtins.split('int shell_execute', 1)[1].split('if (!s->admin)', 1)
        before_admin = 'shell_execute' + before_admin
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


class GameCheck(unittest.TestCase):
    """fx-gamecheck: the owner's games in the area self-test (kind game), the lead script and the records."""

    @classmethod
    def setUpClass(cls):
        cls.manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        cls.games = {cid: c for cid, c in cls.manifest.checks.items() if c.kind == "game"}

    def test_manifest_games(self):
        programs = {cid: (c.program, c.arg) for cid, c in self.games.items()}
        self.assertEqual(programs, {
            "games.q3.menu": ("/Programs/Q3DEMO/quake3.exe", "q3menu"),          # C:\Programs\Q3DEMO\quake3.exe
            "games.q3.timedemo": ("/Programs/Q3DEMO/quake3.exe", "q3demo"),
            "games.hl": ("/SIERRA/Half-Life/hl.exe", "hl"),                     # C:\SIERRA\Half-Life\hl.exe
            "games.worms": ("/Team17/Worms Armageddon/wa.exe", "worms"),        # C:\Team17\Worms Armageddon\wa.exe (default install folder, trial machine 2026-11-21)
            # fx-t23verify
            "games.q3.keys": ("/Programs/Q3DEMO/quake3.exe", "q3keys"),
            "games.hl.newgame": ("/SIERRA/Half-Life/hl.exe", "hlnew"),
            "games.worms.match": ("/Team17/Worms Armageddon/wa.exe", "wormsmatch keys=28_28_28"),
            "inst.starcraft": ("/mnt/d/SETUP.EXE", "scinstall"),                 # D:\SETUP.EXE, the owner's StarCraft CD
        })
        for cid, c in self.games.items():
            self.assertIn("W32-11", c.rows)
            if cid == "inst.starcraft":   # the installer runs as SETUP.EXE's child: its records carry another pid
                self.assertIn("[win32] crash pid=", c.reject); self.assertIn("exp1:", c.reject)
                continue
            self.assertTrue(cid.startswith("games."), cid)                      # `only=games` selects them all, alone
            self.assertIn("[win32] crash pid=%PID% ", c.reject, cid)            # a crash of the game fails it
            self.assertIn("[desktop] end task dialog kind=not-responding pid=%PID% ", c.reject, cid)   # fx-endtask: Not Responding for the game fails it
        self.assertGreaterEqual(self.games["games.q3.timedemo"].bound, 60000 + 120000 + 90000)   # launch, two minutes of play, quit
        hl = self.games["games.hl"]
        self.assertIn("[desktop] client_drop ", hl.reject)                       # fx-ghl: upd12j's dropped connection
        self.assertIn("desktop-connection-lost", hl.reject)
        self.assertIn("[win32] window pid=%PID% hwnd=* event=show title=*New Game", hl.expect)   # acc-hl's menu record
        for cid in ("games.q3.menu", "games.q3.timedemo", "games.q3.keys"):
            self.assertIn("[gl] provider=software reason=", self.games[cid].reject)   # software fallback fails Quake III
            self.assertTrue({"display lease=revoke pid=%PID% ", "display lease=revoke pid=%PID% *result=0"} & set(self.games[cid].expect))  # the lease was released
        self.assertIn("display lease=revoke pid=%PID% ", self.games["games.worms"].expect)
        self.assertEqual(self.manifest.rows["W32-11"].gap, "")                  # the row now has a runtime check

    def test_predicates_name_emitted_records(self):
        emitted = {
            "[win32] module pid=%PID% name=hw.dll ": ("src/kernel/proc/win32/diagnostics.c", '"[win32] module pid=%u name=%s preferred=%08x base=%08x size=%08x"'),
            "[gl] mesa phase=open result=opened error=0 ": ("sdk/win32/opengl32/mesa.c", 'static const char head[]="[gl] mesa phase=open result=";'),
            "[3d] present method=blit reason=drm-swap pid=%PID% ": ("src/kernel/core/display_present.c", '"[3d] present method=%s reason=%s pid=%u token=%u generation=%u error=%d"'),
            "[areatest] quit-fallback games.hl ": ("apps/areatest/game_quit.inc", 'mark("quit-fallback", c->id, "player_quit_failed");'),
            "[areatest] quit-fallback games.hl.newgame ": ("apps/areatest/game_quit.inc", 'mark("quit-fallback", c->id, "player_quit_failed");'),
            "[display] present_lease=grant pid=%PID% *result=0 ": ("src/kernel/core/display_present.c", "[display] present_lease=grant pid=%u"),
            "[display] present_lease=first-frame pid=%PID% ": ("src/kernel/core/display_present.c", "[display] present_lease=first-frame pid=%u "),
            "[display] present_lease=holder-fault pid=%PID%": ("src/kernel/core/display_present.c", "[display] present_lease=holder-fault pid=%u"),
            "display lease=revoke pid=%PID% ": ("apps/desktop/win32_presenter.c", "[win32] display lease=%s pid=%u serial="),
            "[win32] crash pid=%PID% ": ("src/kernel/proc/win32/diagnostics.c", "[win32] crash pid=%u tid="),
            "[win32] exit pid=%PID% *reason=crash": ("src/kernel/proc/win32/diagnostics.c", "[win32] exit pid=%u code=%08x reason=%s "),
            "[gl] provider=software reason=": ("sdk/win32/opengl32/mesa.c", "[gl] provider=software reason="),
            "[user32] create pid=%PID% *class=CiukiAVIWindow ": ("sdk/win32/user32/windows.c", "[user32] create pid=%u tid=%u hwnd=%u parent=%u class=%s shown=%u"),
            "[win32] window pid=%PID% hwnd=* event=show title=*New Game": ("src/kernel/proc/win32/diagnostics.c", "[win32] window pid=%u hwnd=%08x event=%s title=\\\"%s\\\""),
            "[desktop] window pid=%PID% *title=Half-Life": ("apps/desktop/input.c", "[desktop] window pid=%u window=%u owner=%u modal=%u state=%s title=%s"),
            "[desktop] client_drop ": ("apps/desktop/client.c", "[desktop] client_drop window=%u pending=%u"),
            "desktop-connection-lost": ("sdk/win32/user32/desktop.c", '"desktop-connection-lost"'),
            "[desktop] end task dialog kind=not-responding pid=%PID% ": ("apps/desktop/client.c", '"[desktop] end task dialog kind=%s pid=%u session=%d\\n",kind==DESK_HANG_DOS ? "dos" : "not-responding"'),
            # fx-t23verify
            "display lease=revoke pid=%PID% *result=0": ("apps/desktop/win32_presenter.c", "[win32] display lease=%s pid=%u serial=%u token=%u generation=%u mode=%u result=%d"),
            "[display] revoke_failed step=": ("src/kernel/drivers/fbdev.c", '"[display] revoke_failed step=accel-stop'),
            "quarantined reason=stop_failed": ("src/kernel/drivers/fbdev.c", 'adapter->quarantine("stop_failed")'),
            "[desktop] lease keys pid=%PID% ": ("apps/desktop/client.c", '"[desktop] lease keys pid=%u folded=%llu evicted=%llu resynced=%llu released=%llu owed=%llu'),
            "[win32] window pid=%PID% hwnd=* event=show title=*Half-Life* class=*Half-Life": ("src/kernel/proc/win32/diagnostics.c", '"[win32] window pid=%u hwnd=%08x event=%s title=\\"%s\\" class=\\"%s\\""'),
            "[gl] path=render3d phase=select": ("sdk/win32/opengl32/census.c", 'word(&l,"[gl] path="); word(&l,c->path_hardware ? "render3d" : worker);\n    word(&l," phase=select reason=");'),
            "[win32] fpu-unmasked pid=%PID% ": ("src/kernel/proc/win32/syscall.c", '"[win32] fpu-unmasked pid=%u tid=%u'),
            "direct3d-client": ("docs/validation/fx-wormsdd.md", "check=ddraw.dll:direct3d-client"),   # retired by fx-wormsdd; images before it
            "wineddraw": ("sdk/win32/ldr/loader.c", '"ddraw.dll:wineddraw.dll-delayed"'),
            # fx-wormsmatch round 2: USER's unvalidated-WM_PAINT record (the window's class name)
            "[user32] paint-unvalidated hwnd=* class=Worms2 ": ("sdk/win32/user32/messages.c", '"[user32] paint-unvalidated hwnd=%u class=%.64s count=%u '),
            "exp1:": ("src/kernel/proc/win32/diagnostics.c", 'api=%s title=\\"%s\\" text=\\"%s\\"'),
            "[win32] crash pid=": ("src/kernel/proc/win32/diagnostics.c", "[win32] crash pid=%u tid="),
            "reason=crash": ("src/kernel/proc/win32/diagnostics.c", "[win32] exit pid=%u code=%08x reason=%s "),
        }
        for cid, c in self.games.items():
            for pattern in c.expect + c.reject:
                self.assertIn(pattern, emitted, f"{cid}: {pattern!r} has no known emitter")
                source, fmt = emitted[pattern]
                self.assertIn(fmt, (ROOT / source).read_text(), f"{cid}: {source} no longer prints {fmt!r}")
        # the slice's own records (model.c slice_game_line)
        self.assertIn('"[3d] second pid=%u start_us=%llu end_us=%llu frames=%llu ', (ROOT / "src/kernel/drivers/video/s3savage/savage3d_owner.c").read_text())
        self.assertIn('"[display] present at=%s path=%s us=%u bytes=%u bands=%u reads=%u frames=%u ', (ROOT / "src/kernel/core/display_present.c").read_text())
        self.assertIn("result=blocked reason=%s", (ROOT / "src/kernel/drivers/video/render3d_probe_worker.h").read_text())
        self.assertIn('api=%s title=\\"%s\\" text=\\"%s\\"', (ROOT / "src/kernel/proc/win32/diagnostics.c").read_text())
        self.assertIn("[win32] start pid=%u exe=%s pe=%08x:%08x shims=%s ", (ROOT / "src/kernel/proc/win32/diagnostics.c").read_text())

    def test_halflife_fallback_reject(self):
        manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        for cid in ("games.hl", "games.hl.newgame"):
            predicate = f"[areatest] quit-fallback {cid} "
            self.assertIn(predicate, manifest.checks[cid].reject)

    def test_driver_recipes(self):
        games = (ROOT / "apps/areatest/games.inc").read_text() + (ROOT / "apps/areatest/game_quit.inc").read_text()
        driver = (ROOT / "apps/areatest/areatest_main.c").read_text()
        self.assertIn('#include "games.inc"', driver)
        self.assertIn("case AT_KIND_GAME: s = check_game(a, c, t0); break;", driver)
        pump = driver.split("static int pump(", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("if (beat.active && now >= beat.next) heartbeat(now);", pump)    # every wait keeps the heartbeat
        self.assertIn('mark("heartbeat", beat.id, extra);', driver)
        self.assertIn('mark("phase", c->id, phase);', games)
        # Quake III: console log, timedemo of the demo's own demos in a loop, quit by WM_CLOSE (End Task)
        for switch in ("+set logfile 2", "+set timedemo 1", "demo demo001", "demo demo002", "set nextdemo vstr gc_a", "+vstr gc_a"):
            self.assertIn(switch, games)
        self.assertIn("ran >= AT_GAME_RUN_MS && w.td.runs", games)
        self.assertIn("w.td.fps10_min < AT_GAME_FPS_FLOOR * 10u", games)
        # Half-Life: 96 key presses during the intro (fx-ghl), Z is no menu mnemonic
        self.assertEqual(games.count("game_keys(a, c, o, KEY_Z_CODE, 48, 60, keys)"), 2)   # fx-t23verify: in hl_menu (hl, hlnew)
        self.assertIn("#define KEY_Z_CODE 44u", games)
        self.assertIn('game_titled(a, "Half-Life", menu)', games)   # fx-t23verify: hl_menu, shared by hl and hlnew
        # Worms: Escape to the menu; an error box is error_dialog
        self.assertIn("game_keys(a, c, &o, KEY_ESCAPE_CODE, 2, 1500, &keys)", games)
        self.assertIn('game_titled(a, "Error", &e)', games)
        # launch as the Start menu does: the shortcut through shell-open, never a direct exec
        self.assertIn('launch(a, "shell-open", path)', games)
        self.assertIn("profile_location(12, user, sizeof(user)), profile_machine_folder(35,", games)
        self.assertIn('at_set_reason(c, "not_installed"); return AT_SKIP;', games)
        self.assertIn("game_desktop_back(a, c)", games)
        # fx-endtask: quit as a user (Alt+F4 to the focused game, End Task only after GAME_QUIT_KEYS_MS or when the
        # keys cannot reach it), the path recorded; desktop frames as a non-underflowing delta of the desktop's totals
        quit = games.split("static int game_quit(", 1)[1].split("\n}\n", 1)[0]
        self.assertLess(quit.index("game_close_keys(a, o)"), quit.index("end_task(a, o->window, o->pid)"))
        self.assertIn('at_figure(c->figures, sizeof(c->figures), "quit_via", via);', quit)
        # fx-q3stab round 2: "This program is not responding" opened for the game is answered with its End Task (a user's
        # key through the desktop), only for a process of the launch, so a game the self-test started always ends
        self.assertIn("dialog_end_task(a, a->family, a->family_count, &kind)", quit)
        self.assertIn('snprintf(via + n, sizeof(via) - n, ",%s", dialog_via(kind));', quit)
        self.assertIn('"dialog_error"', quit)
        self.assertIn('return kind == DESK_AT_HANG_DOS ? "dialog_yes" : "dialog_end_task";', driver)
        answer = driver.split("static int dialog_end_task(struct app *a, const uint32_t *pids, unsigned count, uint32_t *kind)\n{", 1)[1].split("\n}\n", 1)[0]
        self.assertLess(answer.index("at_dialog_action(h, AT_DIALOG_WORDS, pids, count)"), answer.index("send_chords(a, key, &keys)"))
        self.assertLess(answer.index("switch_to(a, window)"), answer.index("send_chords(a, key, &keys)"))   # keys go to the focused dialog
        self.assertIn("if (action == AT_DIALOG_IGNORE) return 0;", answer)
        closing = driver.split("static int close_program(", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("dialog_end_task(a, pids, 2, &kind)", closing)
        self.assertIn("if (!gone || answered) return -ETIMEDOUT;", closing)   # a program ended through the dialog still failed to close
        self.assertIn("case DESK_AT_END_TASK_DIALOG:", (ROOT / "apps/desktop/areatest_desk.c").read_text())
        self.assertIn('#define KEY_ALT_F4 "56+62"', games)
        close = games.split("static int game_close_keys(", 1)[1].split("\n}\n", 1)[0]
        self.assertLess(close.index("DESK_AT_WINDOW_FOCUSED"), close.index("send_chords(a, KEY_ALT_F4, &n)"))   # never Alt+F4 on the desktop (Shut Down)
        back = games.split("static int game_desktop_back(", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("at_counter_delta(before.frames, after.frames, &back)", back)
        self.assertNotIn("after.frames - before.frames", games + driver)
        self.assertIn('"stats_went_back"', games)
        self.assertIn("desk_stats_total(d, &total);", (ROOT / "apps/desktop/areatest_desk.c").read_text())
        # fx-endtask: the install path absent, the game is found from its Start menu shortcut by executable name
        self.assertIn("if (stat(c->program, &st) && game_find_installed(c))", games)
        self.assertIn("at_game_same_executable(game_scratch.target, f->program)", games)
        model = (ROOT / "apps/areatest/model.h").read_text()
        self.assertIn("#define AT_GAME_FPS_FLOOR 12u", model)
        self.assertIn("#define AT_GAME_HEARTBEAT_MS 5000u", model)
        self.assertIn("#define AT_GAME_RUN_MS 120000u", model)
        self.assertEqual(TOOL.GAME_RECIPES, tuple(re.search(r'AT_GAME_NAMES \{"none", (.*)\}', model).group(1).replace('"', "").split(", ")))

    def test_documented(self):
        text = (ROOT / "docs/design/area-selftest.md").read_text()
        for marker in ("## 9. Games", "only=games", "heartbeat", "t23_games.py", "AT_GAME_FPS_FLOOR", "qconsole.log"):
            self.assertIn(marker, text, marker)


GAME_REPORT = """CiukiOS area self-test format=1 run=0badc0de request=00c0ffee build=0.9 started=1000
EVALUATED driver_complete=1 log_slices=4 kernel_checks=0 shots=2
CHECK PASS games.q3.menu kind=game area=5 ms=61000 pid=67 rows=W32-11,DS-11 via=shortcut open_ms=4100 menu_ms=21000 quit_ms=900 desk_frames=3 gl_s=40 gl_fps=48 gl_p10=30 log=ok
CHECK {q3} games.q3.timedemo kind=game area=5 ms=150000 pid=68 rows=W32-11,DS-11{reason} via=shortcut td_runs=2 td_fps=21.6 td_min=20.0 gl_s=120 gl_fps=21 gl_p10=13
CHECK PASS games.hl kind=game area=5 ms=70000 pid=69 rows=W32-11 via=shortcut keys=96 menu_ms=40000 quit_ms=2000 desk_frames=4 log=ok
CHECK SKIP games.worms kind=game area=5 ms=0 pid=0 rows=W32-11,MM-10 reason=not_installed
SHOT games.q3.menu games.q3.menu-menu.bmp
SHOT games.hl games.hl-menu.bmp
{summary}"""


class LeadScript(unittest.TestCase):
    """fx-gamecheck: scripts/test/t23_games.py on copied reports (no SSH)."""

    def run_script(self, text, *extra):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "AREAREPORT.TXT"
            path.write_text(text)
            return subprocess.run([sys.executable, str(ROOT / "scripts/test/t23_games.py"), "--report", str(path), "--netlog", folder, *extra],
                                  capture_output=True, text=True, timeout=60)

    def test_verdicts(self):
        summary = "SUMMARY checks=4 passed=3 failed=0 skipped=1 unchecked=0 kernel=0 rows=3 rows_pass=3 rows_fail=0 rows_skip=0 rows_unchecked=0 rows_kernel=0 ms=1"
        ok = self.run_script(GAME_REPORT.format(q3="PASS", reason="", summary=summary))
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.assertIn("games.q3.timedemo    PASS\n", ok.stdout)
        self.assertIn("td_fps=21.6", ok.stdout)
        self.assertIn("reason=not_installed", ok.stdout)
        self.assertIn("screenshots: games.q3.menu-menu.bmp games.hl-menu.bmp", ok.stdout)
        bad = self.run_script(GAME_REPORT.format(q3="FAIL", reason=" reason=fps_low", summary=summary))
        self.assertEqual(bad.returncode, 1)
        self.assertIn("reason=fps_low", bad.stdout)
        self.assertIn("under the 12 fps floor", bad.stdout)
        only = self.run_script(GAME_REPORT.format(q3="FAIL", reason=" reason=fps_low", summary=summary), "--games", "hl")
        self.assertEqual(only.returncode, 0, only.stdout)                     # one game selected: the others are not judged
        self.assertNotIn("games.q3", only.stdout)
        skipped = self.run_script(GAME_REPORT.format(q3="PASS", reason="", summary=summary), "--games", "worms")
        self.assertEqual(skipped.returncode, 3)                               # nothing was played

    def test_incomplete_names_the_last_heartbeat(self):
        with tempfile.TemporaryDirectory() as folder:
            report = Path(folder) / "AREATEST.LOG"
            report.write_text(GAME_REPORT.format(q3="PENDING", reason="", summary="RUNNING games.q3.timedemo"))
            (Path(folder) / "boot-000041-0badc0de-1.log").write_text(
                "[user 9] [areatest] phase games.q3.timedemo timedemo\n"
                "[user 9] [areatest] heartbeat games.q3.timedemo phase=timedemo,t=95,pid=68,alive=1\n"
                "[3d] second pid=68 start_us=1 end_us=2 frames=1\n")
            r = subprocess.run([sys.executable, str(ROOT / "scripts/test/t23_games.py"), "--report", str(report), "--netlog", folder],
                               capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 2, r.stdout)
        self.assertIn("report incomplete", r.stdout)
        self.assertIn("heartbeat games.q3.timedemo phase=timedemo,t=95,pid=68,alive=1", r.stdout)

    def test_refuses_unknown_game(self):
        r = subprocess.run([sys.executable, str(ROOT / "scripts/test/t23_games.py"), "--report", "x", "--games", "doom"],
                           capture_output=True, text=True, timeout=60)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("unknown game", r.stderr)

    def test_missing_halflife_disc_is_not_run(self):
        report = GAME_REPORT.format(q3="PASS", reason="", summary="SUMMARY checks=4 passed=3 failed=0 skipped=1 unchecked=0 kernel=0 rows=3 rows_pass=3 rows_fail=0 rows_skip=0 rows_unchecked=0 rows_kernel=0 ms=1")
        report = report.replace("CHECK PASS games.hl ", "CHECK SKIP games.hl reason=hl_disc_absent ")
        result = self.run_script(report, "--games", "hl")
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn("NOT_RUN", result.stdout)

    def test_disc_path_is_data_and_is_validated_before_ssh(self):
        for path in ("relative.iso", "/one\ncommand", "C:/" + "x" * 1024):
            result = subprocess.run([sys.executable, str(ROOT / "scripts/test/t23_games.py"),
                                     "--host", "unused", "--hl-disc", path],
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 2)
            self.assertIn("one absolute machine-local path", result.stderr)

    def test_disc_configuration_transfer_and_failure(self):
        from types import SimpleNamespace
        from unittest.mock import patch
        script = load("t23_games_media_test", ROOT / "scripts/test/t23_games.py")
        args = SimpleNamespace(user="tester", host="fixture", key=None,
                               hl_disc="/media fixtures/$disc.iso", sc_key=None, no_shots=True, timeout=30)
        for failed in (False, True):
            calls = []
            def transfer(command, **kwargs):
                calls.append(command)
                if command[0] == "scp" and command[-1].endswith("/hl-disc.txt"):
                    self.assertEqual(Path(command[-2]).read_text(), args.hl_disc + "\n")
                    return SimpleNamespace(returncode=int(failed), stderr="fixture refusal")
                return SimpleNamespace(returncode=0, stderr="")
            OUT.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=OUT) as folder, \
                    patch.object(script.subprocess, "run", side_effect=transfer), \
                    patch.object(script.subprocess, "Popen") as launch:
                launch.return_value.stdout = []
                launch.return_value.wait.return_value = 0
                if failed:
                    with self.assertRaisesRegex(RuntimeError, "disc configuration failed"):
                        script.run_remote(args, "games.hl.newgame", Path(folder))
                    launch.assert_not_called()
                else:
                    self.assertEqual(script.run_remote(args, "games.hl.newgame", Path(folder)), 0)
                    self.assertEqual(launch.call_args.args[0][-1], "ciuki-areatest run only=games.hl.newgame")
            self.assertTrue(calls[0][-1].endswith("/hl-disc.txt"))
            self.assertFalse(any(args.hl_disc in command for command in calls))  # setting only, no ISO transfer

    def test_floor_matches_the_model(self):
        script = (ROOT / "scripts/test/t23_games.py").read_text()
        self.assertIn("FPS_FLOOR = 12", script)
        self.assertIn('"ciuki-areatest run only={selected}"', script.replace("f\"ciuki-areatest", "\"ciuki-areatest"))
        self.assertIn('"scp", "-O"', script)


VERIFY_REPORT = """CiukiOS area self-test format=1 run=0badc0de request=00c0ffee build=0.9 started=1000
EVALUATED driver_complete=1 log_slices=7 kernel_checks=0 shots=6
CHECK PASS games.q3.timedemo kind=game area=5 ms=150000 pid=68 rows=W32-11,DS-11 td_runs=2 desk_rows=760/768 desk_bands=24,24/24 revokes=1 revoke=0 log=ok
CHECK {keys} games.q3.keys kind=game area=5 ms=90000 pid=70 rows=W32-11,MM-10,KB-1{keys_reason} alt_tab=1 probe_control=1 keys_tested=5 keys_p=0 keys_r=0 keys_held=0 keys_owed=0 keys_released=0
CHECK PASS games.hl.newgame kind=game area=5 ms=200000 pid=71 rows=W32-11 skill_key=f play_s=55 cd_track=2 cd_path=analog log=ok
CHECK SKIP games.worms.match kind=game area=5 ms=0 pid=0 rows=W32-11,MM-10 reason=cd_absent
CHECK PASS desk.newfile kind=desk area=1 ms=4000 pid=0 rows=DT-6,DT-8,DT-5 edit_on=New_Text_Document.txt typed=qnewfilecheck.txt name=qnewfilecheck.txt deleted=1 log=ok
CHECK PASS input.backspace kind=ui area=1 ms=20000 pid=72 rows=CD-9,IN-5 steps=14 log=ok
CHECK SKIP inst.starcraft kind=game area=7 ms=0 pid=0 rows=W32-5,W32-11 reason=cd_absent
SHOT games.q3.timedemo games.q3.timedemo-desktop-after.bmp
SUMMARY checks=7 passed=5 failed=0 skipped=2 unchecked=0 kernel=0 rows=9 rows_pass=9 rows_fail=0 rows_skip=0 rows_unchecked=0 rows_kernel=0 ms=1"""


class T23Verify(unittest.TestCase):
    """fx-t23verify: the trial-machine checks of the owner's upd12o defects (docs/design/area-selftest.md section 11)."""

    @classmethod
    def setUpClass(cls):
        cls.manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        cls.games = (ROOT / "apps/areatest/games.inc").read_text()
        cls.driver = (ROOT / "apps/areatest/areatest_main.c").read_text()
        cls.desk = (ROOT / "apps/areatest/desk.inc").read_text()

    def test_checks_and_predicates(self):
        checks = self.manifest.checks
        expected = {"games.q3.timedemo": ("game", "q3demo"), "games.q3.keys": ("game", "q3keys"), "games.hl.newgame": ("game", "hlnew"),
                    "games.worms.match": ("game", "wormsmatch keys=28_28_28"), "desk.newfile": ("desk", "newfile"),
                    "input.backspace": ("ui", ""), "inst.starcraft": ("game", "scinstall")}
        for cid, (kind, arg) in expected.items():
            self.assertEqual((checks[cid].kind, checks[cid].arg), (kind, arg), cid)
        td = checks["games.q3.timedemo"]
        self.assertIn("display lease=revoke pid=%PID% *result=0", td.expect)   # item 1: the revoke result=0
        self.assertIn("[display] revoke_failed step=", td.reject)               # no revoke_failed
        self.assertIn("quarantined reason=stop_failed", td.reject)              # no stop_failed
        keys = checks["games.q3.keys"]
        self.assertIn("[desktop] lease keys pid=%PID% ", keys.expect)           # item 2: the lease's key record, owed= counted
        self.assertIn("KB-1", keys.rows)
        hl = checks["games.hl.newgame"]
        self.assertIn("[gl] path=render3d phase=select", hl.expect)             # item 3: the GL path
        self.assertIn("[win32] fpu-unmasked pid=%PID% ", hl.reject)
        self.assertIn("[win32] crash pid=%PID% ", hl.reject)
        worms = checks["games.worms.match"]
        self.assertIn("direct3d-client", worms.reject); self.assertIn("wineddraw", worms.reject)   # item 4: the authored DirectDraw
        self.assertIn("[user32] paint-unvalidated hwnd=* class=Worms2 ", worms.reject)   # fx-wormsmatch round 2: the black screen
        desk = checks["desk.newfile"]
        self.assertIn("[desktop] label-edit begin ", desk.expect)              # item 5: the editing name
        self.assertIn("[desktop] storage-result kind=folder command=5 ms=* error=0", desk.expect)
        ui = TOOL.parse_steps(checks["input.backspace"].steps)                   # item 6
        self.assertEqual(ui[0], ("open", "shell-open /System/Win32/Fixtures/rtfm-edit.exe"))
        keys_sent = [o for v, o in ui if v == "keys"]
        for key in ("backspace", "ctrl+a", "ctrl+c", "ctrl+v", "esc", "enter", "kp1 kp2 kp3", "numlock"):
            self.assertIn(key, keys_sent)
        self.assertEqual(keys_sent.count("numlock"), 2)                          # NumLock is put back as it was
        self.assertIn("[rtfm] edit text=*abcabc123* esc=1", checks["input.backspace"].expect)
        self.assertIn("exp1:", checks["inst.starcraft"].reject)                  # item 7
        self.assertEqual(TOOL.PREDICATES, 8)                                     # fx-wormsmatch round 2 (6 in fx-t23verify)
        self.assertIn("#define AT_PREDICATES 8u", (ROOT / "apps/areatest/model.h").read_text())
        # the C parser reads the manifest as the Python mirror does (Manifest.test_c_and_python_parse_alike) and validates
        r = subprocess.run([sys.executable, "-B", str(ROOT / "scripts/test/area_selftest.py"), "validate"], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_emitters(self):
        emitted = {
            "[areatest] quit-fallback games.hl ": ("apps/areatest/game_quit.inc", 'mark("quit-fallback", c->id, "player_quit_failed");'),
            "[areatest] quit-fallback games.hl.newgame ": ("apps/areatest/game_quit.inc", 'mark("quit-fallback", c->id, "player_quit_failed");'),
            "[desktop] label-edit begin ": ("apps/desktop/folder.c", '"[desktop] label-edit begin index=%d name=\\"%s\\"\\n"'),
            "[desktop] storage-result kind=folder command=3 ms=* error=0": ("apps/desktop/folder_async.inc", '"[desktop] storage-result kind=folder command=%d ms=%llu error=%d\\n"'),
            "[win32] exit pid=%PID% code=00000000 reason=normal ": ("src/kernel/proc/win32/diagnostics.c", "[win32] exit pid=%u code=%08x reason=%s "),
            "[rtfm] edit text=*abcabc123* esc=1": ("src/probes/win32_rtfm/exercise.c", 'char line[128] = "[rtfm] edit text=\\"";'),
            "[rtfm] FAIL edit.": ("src/probes/win32_rtfm/exercise.c", 'char line[96] = "[rtfm] FAIL ";'),
        }
        for pattern, (source, fmt) in emitted.items():
            self.assertIn(fmt, (ROOT / source).read_text(), f"{source} no longer prints {fmt!r} ({pattern!r})")
        # DF_TEXT = 3 and DF_RENAME = 5 (the storage-result commands the predicates name)
        enum = re.search(r"enum \{ (DF_NONE[^}]*)\}", (ROOT / "apps/desktop/folder.h").read_text()).group(1)
        names = [n.strip() for n in enum.split(",")]
        self.assertEqual((names.index("DF_TEXT"), names.index("DF_RENAME")), (3, 5))
        # the slice's own records (model.c slice_game_extra)
        self.assertIn('klog("[input] lease keys holder=%u presses=%llu releases=%llu repeats=%llu coalesced=%llu held=%u ', (ROOT / "src/kernel/proc/lease_input.c").read_text())
        self.assertIn('"[winmm] cdaudio slot=", slot, " path=", path, " reason=", reason, " track=", digits', (ROOT / "sdk/win32/audio/mcicd.c").read_text())
        self.assertIn('"[win32] file-fail pid=', (ROOT / "src/kernel/proc/win32/files.c").read_text())
        self.assertIn("quarantined reason=%s", (ROOT / "src/kernel/drivers/video/s3savage/owner.c").read_text())
        self.assertIn('"Three keys down for a button!"', (ROOT / "apps/areatest/model.h").read_text())   # cl_input.c IN_KeyDown

    def test_kernel_text_table_is_the_kernels(self):
        """The TEXT the driver sends after a press is the kernel's (i8042.c key_emit -> input_unshifted)."""
        def table(text, start):
            body = text[text.index(start):]
            body = body[body.index("{") + 1:body.index("};")]
            return dict(re.findall(r"\[(0x[0-9A-Fa-f]+)\]\s*=\s*('(?:\\\\.|[^'])'|\d+)", body))
        kernel = table((ROOT / "src/kernel/drivers/i8042.c").read_text(), "static const char us[0x59] = {")
        model = table((ROOT / "apps/areatest/model.c").read_text(), "    static const char us[0x59] = {")
        self.assertGreater(len(kernel), 40)
        self.assertEqual({int(k, 16): v for k, v in kernel.items()}, {int(k, 16): v for k, v in model.items()})

    def test_driver(self):
        games, driver, desk = self.games, self.driver, self.desk
        # every press is followed by the kernel's TEXT, as the keyboard sends it (fx-bksp's path)
        chords = driver.split("static int send_chords(struct app *a, const char *text, unsigned *keys)\n{", 1)[1].split("\n}\n", 1)[0]
        self.assertLess(chords.index("CIUKI_INPUT_KEY, code[k], 1"), chords.index("CIUKI_INPUT_TEXT, ch, 0"))
        self.assertIn("at_kernel_text(code[k])", chords)
        check = games.split("static unsigned check_game(", 1)[1]
        # item 1: the desktop before the game and after it, compared; Quake III fails desktop_garbage
        self.assertLess(check.index('game_desktop_shot(a, c, "desktop-before"'), check.index('launch(a, "shell-open", path)'))
        self.assertLess(check.index("game_desktop_back(a, c)"), check.index('game_desktop_shot(a, c, "desktop-after"'))
        self.assertIn('fail(c, &status, "desktop_garbage", 0)', check)
        self.assertIn("at_screen_cmp_row(&cmp, y, ra, rb)", games)
        # item 2: Alt+Tab before the launch, the probe's control, each key then the probe, the user's config back
        self.assertLess(check.index("send_chords(a, KEY_ALT_TAB, &n)"), check.index('game_desktop_shot(a, c, "desktop-before"'))
        self.assertIn('#define KEY_ALT_TAB "56+15"', games)
        keys = check.split("case AT_GAME_Q3KEYS:", 1)[1].split("case AT_GAME_HLNEW:", 1)[0]
        self.assertLess(keys.index("Q3_CONTROL_CHORD"), keys.index("Q3_PROBE_CHORD"))
        self.assertIn('fail(c, &status, "probe_unproven", 0)', keys)
        self.assertIn('fail(c, &status, "q3_key_stuck", 0)', keys)
        self.assertIn("q3_config_save(game_dir)", check)
        self.assertLess(check.index("q3_config_restore()"), check.index("game_desktop_back(a, c)"))
        self.assertIn("(void)unlink(q3_cfg)", check)
        self.assertIn('#define Q3_KEYS_ARGS "+set logfile 2 +exec " AT_Q3_KEYS_CFG " +map " AT_Q3_KEYS_MAP', games)
        # item 3: New Game (N), the skill dialog (E, then F), the play phase the report counts
        hl = check.split("case AT_GAME_HLNEW:", 1)[1].split("case AT_GAME_WORMSMATCH:", 1)[0]
        self.assertLess(hl.index("KEY_N_CODE"), hl.index("KEY_E_CODE"))
        self.assertLess(hl.index("KEY_E_CODE"), hl.index("KEY_F_CODE"))
        self.assertLess(hl.index('"skill_key"'), hl.index('game_phase(a, c, "play")'))
        # item 4: the route, then the play phase
        worms = check.split("case AT_GAME_WORMSMATCH:", 1)[1].split("case AT_GAME_SCINSTALL:", 1)[0]
        self.assertLess(worms.index('game_phase(a, c, "route")'), worms.index('game_phase(a, c, "play")'))
        # item 7: the owner's key is removed as soon as it is read and never kept in memory
        inst = check.split("case AT_GAME_SCINSTALL:", 1)[1].split("default:", 1)[0]
        self.assertLess(inst.index("read_small(SC_KEY_PATH"), inst.index("(void)unlink(SC_KEY_PATH)"))
        self.assertLess(inst.index("(void)unlink(SC_KEY_PATH)"), inst.index('game_phase(a, c, "licence")'))
        self.assertIn("memset(secret, 0, sizeof(secret));", inst)
        self.assertIn("memset(typed, 0, sizeof(typed));", inst)
        self.assertIn('at_set_reason(c, "cd_absent"); return AT_SKIP;', check)
        # item 5: the desktop's request, the editor on the new file, the typed text, the rename, the delete
        self.assertIn('#include "desk.inc"', driver)
        self.assertIn("case AT_KIND_DESK: s = check_desk(a, c, t0); break;", driver)
        self.assertLess(desk.index("at_call(a, DESK_AT_DESKTOP, 1, 0, 0, 2000)"), desk.index('"desktop|menu:desktop|&New"'))
        self.assertLess(desk.index('"editor_not_on_new_file"'), desk.index('"typed_text_wrong"'))
        self.assertLess(desk.index('"typed_text_wrong"'), desk.index('"rename_not_applied"'))
        self.assertIn("e = unlink(renamed) ? -errno : 0;", desk)

    def test_desktop_side(self):
        desk = (ROOT / "apps/desktop/areatest_desk.c").read_text()
        self.assertIn("int text = p->values[0] == CIUKI_INPUT_TEXT;", desk)
        self.assertIn("!p->values[1] || p->values[1] > 127 || p->values[2]", desk)
        self.assertIn("case DESK_AT_DESKTOP: {", desk)
        shell = (ROOT / "apps/desktop/shell.c").read_text()
        body = shell.split("int desk_shell_areatest_desktop(", 1)[1].split("\n}\n", 1)[0]
        self.assertLess(body.index("desk_focus(d, -1);"), body.index("desktop_menu_key(d);"))   # the background's own menu (KB-8)
        self.assertIn("d->sh.icon_selected = -1;", body)
        # the translated labels the driver presses exist in the desktop's catalogue
        catalogue = (ROOT / "apps/desktop/po/it.po").read_text()
        for context, msgid in (("menu:desktop", "&New"), ("menu:new", "&Text file")):
            self.assertIn(f'msgctxt "{context}"\nmsgid "{msgid}"', catalogue)
            self.assertIn(f'C_("{context}","{msgid}")', shell)
        model = (ROOT / "apps/areatest/model.h").read_text()
        self.assertIn('#define AT_DESK_NEWFILE_NAME "qnewfilecheck"', model)

    def test_edit_fixture(self):
        exercise = (ROOT / "src/probes/win32_rtfm/exercise.c").read_text()
        self.assertIn('#define RTFM_EDIT_EXPECT "abcabc123"', exercise)
        rtfm = load("rtfm_fixture_t23", ROOT / "scripts/win32/rtfm_fixture.py")
        self.assertEqual(rtfm.MODES["edit"], 6)
        self.assertEqual(rtfm.NAMES["edit"], "rtfm-edit.exe")
        for name in ("DialogBoxIndirectParamA", "EndDialog", "GetDlgItemTextA", "GetDlgItem", "SetFocus", "SetTimer"):
            self.assertIn(name, rtfm.DLLS["user32"])
        # the steps produce the fixture's expectation: "abcx" Backspace -> "abc"; Ctrl+A nothing; Shift+Home Ctrl+C End Ctrl+V
        # -> "abcabc"; NumLock and keypad 1 2 3 -> "abcabc123"
        steps = TOOL.parse_steps(self.manifest.checks["input.backspace"].steps)
        self.assertEqual([o for v, o in steps if v == "type"], ["abcx"])
        self.assertLess(steps.index(("keys", "esc")), steps.index(("keys", "enter")))

    def test_lead_script(self):
        def run(text, *extra):
            with tempfile.TemporaryDirectory() as folder:
                path = Path(folder) / "AREAREPORT.TXT"
                path.write_text(text)
                return subprocess.run([sys.executable, str(ROOT / "scripts/test/t23_games.py"), "--report", str(path), "--netlog", folder, *extra],
                                      capture_output=True, text=True, timeout=60)
        ok = run(VERIFY_REPORT.format(keys="PASS", keys_reason=""), "--games", "verify")
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        for cid in ("games.q3.timedemo", "games.q3.keys", "games.hl.newgame", "games.worms.match", "desk.newfile", "input.backspace", "inst.starcraft"):
            self.assertIn(cid, ok.stdout)
        self.assertIn("cd_track=2", ok.stdout)
        bad = run(VERIFY_REPORT.format(keys="FAIL", keys_reason=" reason=q3_key_stuck"), "--games", "q3keys")
        self.assertEqual(bad.returncode, 1, bad.stdout)
        self.assertIn("still held the key named by figure stuck", bad.stdout)
        self.assertNotIn("desk.newfile", bad.stdout)
        only = run(VERIFY_REPORT.format(keys="PASS", keys_reason=""), "--games", "newfile,backspace")
        self.assertEqual(only.returncode, 0, only.stdout)
        script = (ROOT / "scripts/test/t23_games.py").read_text()
        self.assertIn('"rm -f {REMOTE_DIR}/sckey.txt"', script.replace('f"rm -f', '"rm -f'))   # the key never stays on the machine
        self.assertIn('f"{target}:{REMOTE_DIR}/sckey.txt"', script)

    def test_documented(self):
        text = (ROOT / "docs/design/area-selftest.md").read_text()
        for marker in ("## 11. Trial-machine checks of the upd12o defects (fx-t23verify", "games.q3.keys", "games.hl.newgame",
                       "games.worms.match", "desk.newfile", "input.backspace", "inst.starcraft", "Three keys down for a button!",
                       "desktop_garbage", "--sc-key"):
            self.assertIn(marker, text, marker)


class CxRuntime(unittest.TestCase):
    AREAS = set('ST NW PR BT DT SD FT ER HP SS TM SY PW MM IN AX AC'.split())
    CHECKS = {'cx.floppy': {'ST-5'}, 'cx.ntfs': {'ST-16'}, 'cx.boot_log': {'BT-6'},
              'cx.codecs': {'MM-8'}, 'cx.winsock': {'NW-7'}, 'cx.fonts': {'FT-1', 'FT-2', 'FT-6'},
              'cx.scripts': {'AX-14'}}

    def test_coverage_and_explicit_limits(self):
        manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        selected = {c.id: set(c.rows) for c in manifest.checks.values() if c.id.startswith('cx.')}
        self.assertEqual(selected, self.CHECKS)
        self.assertFalse(TOOL.check_manifest(manifest, TOOL.inventory_rows(TOOL.INVENTORY.read_text())))
        for row in manifest.rows.values():
            if row.id.split('-')[0] in self.AREAS:
                self.assertNotEqual(row.gap, 'no_runtime_check_yet', row.id)
        for name in ('floppy', 'ntfs'):
            check = manifest.checks['cx.' + name]
            steps = TOOL.parse_steps(check.steps)
            self.assertEqual(steps[0], ('media', name))
            self.assertIn(('same', 'sub/alpha.txt=alpha.txt'), steps)
            arguments = [operand.partition(' ')[2] for verb, operand in steps if verb == 'open']
            self.assertTrue(arguments and all(arg.startswith('%S') for arg in arguments))

    def test_runtime_verdicts_are_positive_proofs(self):
        manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        for name in ('fonts', 'winsock', 'codecs'):
            check = manifest.checks['cx.' + name]
            self.assertEqual(check.kind, 'win32')
            self.assertIn('[win32] exit pid=%PID% code=00000000 reason=normal ', check.expect)
        scripts = TOOL.parse_steps(manifest.checks['cx.scripts'].steps)
        self.assertIn(('text', 'a.vbs.out=42'), scripts)
        self.assertIn(('text', 'a.js.out=42'), scripts)
        self.assertEqual([o for v, o in scripts if v == 'run'],
                         ['shell-open %S/a.vbs', 'shell-open %S/a.js'])
        self.assertIn('[logview] read pid=%PID% source=boot error=0 bytes={>0}', manifest.checks['cx.boot_log'].expect)


class Areafix(unittest.TestCase):
    """fx-areafix: the target-only paths the host cannot run end to end are wired to the tested parts."""

    def test_monitor_asleep_is_its_own_error(self):
        abi = (ROOT / "src/kernel/include/ciuki/abi.h").read_text()
        self.assertIn("#define CIUKI_DISPLAY_CAPTURE_ASLEEP ENXIO", abi)
        present = (ROOT / "src/kernel/core/display_present.c").read_text()
        # the asleep test comes before the absent-framebuffer -ENODEV
        self.assertLess(present.index("return -CIUKI_DISPLAY_CAPTURE_ASLEEP;"),
                        present.index("(f.bpp!=8 && f.bpp!=16 && f.bpp!=32)) return -ENODEV;"))
        screenshot = (ROOT / "apps/sshd/shell/screenshot.c").read_text()
        self.assertEqual(screenshot.count("capture_error(s, who, "), 2)
        self.assertIn("if (e == CIUKI_DISPLAY_CAPTURE_ASLEEP)", screenshot)
        catalog = (ROOT / "apps/sshd/shell/po/it.po").read_text()
        self.assertIn('msgid "%s: monitor asleep (power saving): nothing to capture until the display wakes\\n"', catalog)
        self.assertIn("monitor in sospensione", catalog)
        driver = (ROOT / "apps/areatest/areatest_main.c").read_text()
        self.assertIn('"shot_error", "monitor_asleep"', driver)

    def test_aborted_run_reaches_the_ssh_summary(self):
        shell = (ROOT / "apps/sshd/shell/areatest.c").read_text()
        self.assertIn(" aborted=1 aborted_by=%s abort_reason=%s", shell)
        self.assertIn("ABORTED after=%s reason=%s pending=%u", shell)
        self.assertIn("return complete && !manifest.aborted &&", shell)
        driver = (ROOT / "apps/areatest/areatest_main.c").read_text()
        self.assertIn("if (a->closed) at_manifest_abort(a->m, c->id, a->stop ? a->stop : \"stopped\");", driver)
        ui = (ROOT / "apps/areatest/ui.inc").read_text()
        self.assertIn('stop_run(a,"cleanup_failed")', ui)
        self.assertIn('stop_run(a,"settings_restore_failed")', ui)

    def test_display_required_and_launch_origin_wiring(self):
        client = (ROOT / "apps/desktop/client.c").read_text()
        self.assertIn("uint64_t monitor=required ? 0 : saver_monitor_seconds(d);", client)
        self.assertIn("uint64_t monitor=saver_display_required(d) ? 0 : saver_monitor_seconds(d);", client)
        self.assertIn("d->launch_pid_pending ? d->launch_pid_pending(d,c->pid)", client)
        native = (ROOT / "apps/desktop/win32_native.c").read_text()
        self.assertIn("c->launch_origin_pending=launch_pid_pending(d,a.pid);", native)
        self.assertIn("d->launch_pid_pending=launch_pid_pending;", native)
        desk = (ROOT / "apps/desktop/areatest_desk.c").read_text()
        self.assertIn("(void)desk_saver_display_required(d);   /* fx-areafix item 1", desk)
        self.assertIn("[desktop] areatest refused what=%s reason=%s pid=%u origin=%u pending=%d target=%u", desk)


if __name__ == "__main__":
    unittest.main()

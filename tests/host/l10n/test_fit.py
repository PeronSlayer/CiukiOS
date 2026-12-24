"""fx-l10nfit: translated text fits its control.

1. du_fit_labels (apps/libdeskui/widgets.c): push buttons, check boxes, radio
   buttons and static labels take the room their text needs; English layouts
   do not move (tests/host/l10n/fit/fit_labels_test.c, fails on the old code).
2. The text audit: the fx-l10n lane harnesses (Control Panel pages and tabs,
   Task Manager, Disk Management, the shell, common dialogs, logon screens and
   the applications) are rebuilt with -DCIUKI_TEXT_AUDIT through the compiler
   shim tests/host/l10n/fit/clang; every text run, ellipsis and control label
   is recorded (tests/host/l10n/fit/text_audit.c) in English and in Italian,
   and Italian may not add a text that is cut by its clip rectangle,
   shortened with an ellipsis or wider than its control
   (tests/host/l10n/fit/analyse.py). ALLOWED lists what is shortened by design.

CIUKI_L10N_SHOTS=<dir> keeps every frame of both languages as PNG
(build/codex/l10nfit/after). docs/validation/fx-l10nfit.md."""
# SPDX-License-Identifier: MIT
from concurrent.futures import ThreadPoolExecutor
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
FIT = ROOT / "tests/host/l10n/fit"
LANES = ("test_pilot", "test_control_lane", "test_desktop_lane", "test_apps")
TOOLKIT = [f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea",
                                              "icons", "icon_map", "iconx", "fileicon")]
# (harness, frame, kind, text): shortened by design, with the reason.
ALLOWED = {
    # The notification history lists one line per notification, as much of it as fits; the whole
    # text is in the balloon and in the entry's detail (English is shortened in the same row).
    ("capture history 1024x768", "history", "ellipsis"),
}
SIZES = {1024 * 768: (1024, 768), 800 * 600: (800, 600), 640 * 480: (640, 480), 640 * 440: (640, 440), 560 * 436: (560, 436),
         760 * 560: (760, 560), 504 * 440: (504, 440), 400 * 420: (400, 420), 560 * 420: (560, 420), 440 * 300: (440, 300)}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


ANALYSE = load("fit_analyse", FIT / "analyse.py")


class FitTests(unittest.TestCase):
    def test_controls_take_the_room_of_their_label(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="l10n-fit-", dir=parent) as temp:
            binary = Path(temp) / "fit_labels_test"
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra",
                            "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", str(ROOT / "apps/libdeskui"),
                            "-I", str(ROOT / "src/kernel/include"), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            str(FIT / "fit_labels_test.c"), str(FIT / "overlap_fixture.c"), str(FIT / "overlap_test.c"), *(str(ROOT / s) for s in TOOLKIT), str(ROOT / "apps/desktop/compositor.c"),
                            str(ROOT / "apps/desktop/theme.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS fit labels", result.stdout)

    def test_italian_text_fits_its_controls(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        clang = shutil.which("clang")
        self.assertTrue(clang)
        shots = os.environ.get("CIUKI_L10N_SHOTS")
        with tempfile.TemporaryDirectory(prefix="l10n-fit-", dir=parent) as temp:
            folder = Path(temp)
            (folder / "keep").mkdir()
            env = {k: v for k, v in os.environ.items() if k not in ("CIUKI_L10N_SHOTS", "LC_ALL", "LC_MESSAGES", "LANG")}
            env.update(CIUKI_FIT_CLANG=clang, PATH=f"{FIT}{os.pathsep}{env.get('PATH', '')}")
            if shots:
                Path(shots).mkdir(parents=True, exist_ok=True)
                env["CIUKI_TEXT_AUDIT_KEEP"] = str(folder / "keep")
                env["CIUKI_L10N_SHOTS"] = shots

            def lane(name):
                log = folder / f"{name}.log"
                result = subprocess.run(["nice", "-n", "19", sys.executable, "-m", "unittest", f"tests.host.l10n.{name}"], cwd=ROOT,
                                        env={**env, "CIUKI_TEXT_AUDIT": str(log)}, capture_output=True, text=True)
                return name, result, log

            # The lanes build in their own temporary folders and the sweep already runs them
            # as parallel units; run them at the same time here too (2026-12-24: 618 s in
            # series alone, 858 s under the sweep, near its 900 s bound).
            # With CIUKI_L10N_SHOTS the lanes share one keep folder and harness names: in series.
            with ThreadPoolExecutor(max_workers=1 if shots else len(LANES)) as pool:
                results = list(pool.map(lane, LANES))
            if shots:
                for name, result, log in results:
                    if log.exists(): shutil.copyfile(log, Path(shots) / f"{name}.audit.log")
                    (Path(shots) / f"{name}.out").write_text(result.stdout+result.stderr)
            report, frames = [], 0
            for name, result, log in results:
                self.assertEqual(result.returncode, 0, f"{name}: {result.stdout[-3000:]}{result.stderr[:3000]}{result.stderr[-3000:]}")
                self.assertTrue(log.exists(), f"{name}: no audit log (shim not used)")
                data = ANALYSE.parse(log)
                self.assertTrue(data["it"] and data["en"], name)
                frames += len(data["it"])
                report += [row for row in ANALYSE.compare(log) if row[:3] not in ALLOWED]
                for language, screens in data.items():
                    for (run, frame), events in screens.items():
                        report += [(run, frame, f"{language}:{kind}", text, w, cw)
                                   for kind, x, y, w, h, cx, cy, cw, ch, text in set(events)
                                   if kind.startswith("layout:")]
            self.assertGreaterEqual(frames, 140)
            if shots:
                from PIL import Image
                Path(shots).mkdir(parents=True, exist_ok=True)
                for raw in sorted((folder / "keep").glob("*.xrgb")):
                    size = SIZES.get(raw.stat().st_size // 4)
                    if size:
                        Image.frombytes("RGB", size, raw.read_bytes(), "raw", "BGRX").save(Path(shots) / f"{raw.stem}.png")
            self.assertEqual(report, [], "Italian text that does not fit its control:\n" +
                             "\n".join("  %s | %s | %s | %r needs %d px, has %d" % row for row in report))

    def test_analyser_reports_only_the_translation(self):
        """The analyser's rules on a synthetic log."""
        with tempfile.TemporaryDirectory() as temp:
            log = Path(temp) / "audit.log"
            run = lambda lang: "run\t%s\t/tmp/locale\t-\t/x/harness\x1fout\n" % ("C\t-" if lang == "en" else "-\tit_IT.UTF-8")
            log.write_text(
                run("en") +
                "draw\t-\t10\t20\t40\t15\t0\t0\t100\t50\tApply\n"
                "ellipsis\t-\t10\t40\t200\t15\t10\t0\t90\t50\tA long file name.txt\n"
                "draw\t-\t10\t20\t40\t15\t0\t0\t30\t50\tApply\n"          # partial repaint of a run seen whole
                "frame\tpage\n" +
                run("it") +
                "draw\t-\t10\t20\t70\t15\t10\t0\t60\t50\tApplica\n"         # cut: 70 px in a 60 px clip
                "ellipsis\t-\t10\t40\t200\t15\t10\t0\t90\t50\tA long file name.txt\n"   # content, same in both
                "box:button\t-\t0\t0\t96\t24\t0\t0\t80\t24\tSfoglia...\n"
                "ellipsis@taskbar-button\t-\t0\t0\t150\t15\t0\t0\t129\t15\tPannello di controllo\n"
                "frame\tpage\n", encoding="utf-8")
            rows = ANALYSE.compare(log)
            self.assertEqual([(r[2], r[3]) for r in rows], [("box:button", "Sfoglia..."), ("clip", "Applica")])


if __name__ == "__main__":
    unittest.main()

"""f2-33 Task Manager: model and widget host tests, pinned renders, QEMU case shape."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import importlib.util as _review_util  # optional PNG review copies (frame_review.py, any import mode)
_review_spec = _review_util.spec_from_file_location("frame_review", __file__.rsplit("/", 1)[0] + "/frame_review.py")
_review = _review_util.module_from_spec(_review_spec); _review_spec.loader.exec_module(_review)
capture_frame = _review.capture

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c",
           "apps/libdeskui/menu.c", "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c", "apps/libdeskui/textarea.c", "apps/desktop/compositor.c", "apps/desktop/theme.c",
           "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]
INCLUDES = ["-I", str(ROOT / "apps/tasks"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"),
            "-I", str(ROOT / "src/kernel/include")]
# Production renders at 400x420 on the f2-31 toolkit (9239aca) from fixed
# model data (tasks_view_test.c), reviewed 2026-10-11. Any toolkit or Task
# Manager visual change must update these deliberately.
# wt/ui-integ (2026-10-12): Tango store icons (wt/icons) and the ui-look theme, fonts and controls together;
# F2-64 recorded affected transient frames; remaining frames await lead review.
# 2026-10-15 (main after f2-63 + f2-64): pinned frames re-recorded on the combined tree (FreeType text in the f2-64 dialogs), reviewed against the 9a05ab9f renders.
RENDERS = {
    "tasks-applications.xrgb": "PIN-FROM-FIRST-RUN",
    "tasks-newtask.xrgb": "f5832304db6be0f6da3e7fc519dbcaba316f6f7ecd722970ecd3d39f7c93083f",   # fx-iconaudit: Ciuki Demo and Task Manager rows show their own icons (viewed)
    "tasks-performance.xrgb": "PIN-FROM-FIRST-RUN",
    "tasks-processes.xrgb": "PIN-FROM-FIRST-RUN",
}

# ui-look (2026-10-12): the new theme engine, fonts and controls changed every
# rendered frame. Entries set to PIN-FROM-FIRST-RUN print their new digest and
# are re-pinned by the lead after a visual review; pinned entries still compare.
PIN = "PIN-FROM-FIRST-RUN"


def assert_pins(test, actual, pinned, label):
    test.assertEqual(sorted(actual), sorted(pinned))
    fresh = {k: v for k, v in actual.items() if pinned[k] == PIN}
    if fresh:
        print(label, PIN, json.dumps(fresh, indent=1, sort_keys=True))
    test.assertEqual({k: v for k, v in actual.items() if pinned[k] != PIN}, {k: v for k, v in pinned.items() if v != PIN})


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


ICONS = load("tasks_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")


class TasksTests(unittest.TestCase):
    def test_real_startup_and_task_actions(self):
        from .test_desktop import SHELL_SOURCES
        sources = [f"apps/desktop/{n}.c" for n in ("protocol", "client", "input", "compositor", "theme")]
        sources += SHELL_SOURCES
        sources += [*ICONS.SOURCES, "apps/tasks/model.c", "apps/tasks/view.c",
                    "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c",
                    "tests/host/desktop/resize_transport.c", "tests/host/desktop/resize_client.c",
                    "tests/host/desktop/tasks_startup_test.c"]
        self.run_native("tasks-startup", sources, startup=True)

    def run_native(self, name, sources, capture=False, startup=False):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=name + "-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / name
            extra = []
            if startup:
                include = folder / "include"
                include.mkdir()
                (include / "ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
                extra = ["-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-I", str(include), "-pthread"]
            subprocess.run([*FLAGS, *extra, *INCLUDES, *ICONS.defines(), *(str(ROOT / s) for s in sources), "-o", str(binary)],
                           check=True, env=env)
            if startup:
                load("tasks_l10n_build", ROOT / "scripts/l10n.py").compile_all(ROOT, folder / "locale")
                for language in ("en_US", "it_IT.UTF-8"):
                    for theme in ("Ciuki Blue", "Platinum"):
                        with self.subTest(language=language, theme=theme):
                            child_env = {k: v for k, v in env.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG",
                                         "CIUKI_SETTINGS", "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
                            child_env.update(LC_MESSAGES=language, CIUKI_LOCALE_DIR=str(folder / "locale"))
                            result = subprocess.run([str(binary), theme], capture_output=True, text=True, env=child_env, timeout=30)
                            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                            print(language, theme, result.stdout.strip())
            else:
                subprocess.run([str(binary), *([str(folder)] if capture else [])], check=True, env=env)
            for p in folder.glob("*.xrgb"):
                capture_frame(p.stem, p.read_bytes(), 560, 420)
            return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(folder.glob("*.xrgb"))}

    def test_model(self):
        self.run_native("tasks-model", ["apps/tasks/model.c", "tests/host/desktop/tasks_model_test.c"])

    def test_view_and_renders(self):
        actual = self.run_native("tasks-view", ["apps/tasks/model.c", "apps/tasks/view.c", *TOOLKIT,
                                                "tests/host/desktop/tasks_view_test.c"], True)
        assert_pins(self, actual, RENDERS, "RENDERS")

    def test_qemu_case(self):
        sys.path.insert(0, str(ROOT / "scripts/test"))
        try:
            runner = load("tasks_case_runner", ROOT / "scripts/test/run.py")
            suite = json.loads((ROOT / "tests/suites/f2-desktop.json").read_text())
            cases = [c for c in suite["cases"] if c["id"].startswith("tasks-")]
            self.assertEqual([c["id"] for c in cases], ["tasks-qemu-t23"])
            case = cases[0]
            shell = next(c for c in suite["cases"] if c["id"] == "desktop-shell-qemu-t23")
            # Same probe, selector, deadline and evidence as the shell case.
            for field in ("probe", "profile", "selector", "timeout", "expected", "desktop_screen"):
                self.assertEqual(case[field], shell[field], field)
            runner.Actions(case["actions"])
            batches = case["actions"][0]["batches"]
            keys = [(e["data"]["key"]["data"], e["data"]["down"]) for b in batches for e in b["events"] if e["type"] == "key"]
            self.assertEqual(keys[:2], [("f9", True), ("f9", False)])   # F11 is the Files case
            self.assertEqual(keys[-2:], [("a", True), ("a", False)])
            self.assertEqual([k for k, _ in keys].count("a"), 2)         # only the counted A edges
            self.assertFalse({"f11", "f12"} & {k for k, _ in keys})
            typed = "".join(k for k, down in keys[2:-2] if down and len(k) == 1)
            self.assertEqual(typed, "ndemoe")                            # Alt+N, demo, Alt+E
            self.assertLessEqual(sum(b["pause_ms"] for b in batches), 12000)  # inside the 15 s window
            after = next(p for p in case["expected"]["predicates"] if p.get("where", {}).get("stage") == "after")
            self.assertEqual(after["fields"]["keys"], {"eq": 4})
        finally:
            sys.path.remove(str(ROOT / "scripts/test"))

    def test_menu_clicks_follow_the_image_inventory(self):
        """Every scripted case, in every suite, whose pointer clicks the Ciuki button reaches its program through
        Programs and the program's row of the Programs submenu (tests/host/desktop/shell_menu.py), with the
        image's /Programs. fx-bc-ux1 round 2: the CiukiOS Update row moved Programs 38 px down; the cases outside
        shell_menu.TARGETS (usb-wheel-uhci, files-usb-transfer-qemu-t23) kept the old path and clicked
        CiukiOS Update instead of Programs."""
        programs = sorted(set(re.findall(r'"/Programs/([A-Za-z0-9_.-]+)"', (ROOT / "scripts/build_image.py").read_text())) - {"desktop"})
        menu = load("tasks_shell_menu", ROOT / "tests/host/desktop/shell_menu.py")
        cases = menu.start_menu_cases(ROOT)
        self.assertTrue(cases)
        for (suite, case_id), clicks in cases.items():
            with self.subTest(suite=suite, case=case_id):
                self.assertIn(case_id, menu.TARGETS, "a Start-menu case the regenerator does not know")
                self.assertIn(suite, menu.SUITES)
                menu.check_launch(self, clicks, programs, menu.TARGETS[case_id], case_id)
        self.assertEqual(set(menu.TARGETS) - {c for _, c in cases}, set())
        # Every scripted launch path is already what --regenerate writes.
        changed = []
        for name in menu.SUITES:
            for case in json.loads((ROOT / name).read_text())["cases"]:
                if case["id"] in menu.TARGETS:
                    menu.launch_path(case, programs, changed)
                    if case["id"] in menu.ANCHORS: menu.anchor(case, changed)
        self.assertEqual(changed, [])

    def test_image_inventory(self):
        build = load("tasks_build", ROOT / "apps/desktop/build_desktop.py")
        if not (build.OUT / "manifest.json").is_file():
            self.skipTest("run python3 apps/desktop/build_desktop.py first")
        manifest = build.validate_payloads()
        self.assertIn("tasks", manifest["files"])
        self.assertIn("tasks", manifest["elf"])
        image = load("tasks_image", ROOT / "scripts/build_image.py")
        sources, _, _ = image.desktop_payloads()
        self.assertEqual(sources["/Programs/tasks"], build.OUT / "tasks")


if __name__ == "__main__":
    unittest.main()

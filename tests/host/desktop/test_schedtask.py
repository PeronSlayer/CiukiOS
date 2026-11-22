"""G30 Scheduled Tasks: folder, Add Scheduled Task wizard, properties and Maintenance Wizard
driven with synthetic input over a fake task file and clock; pinned renders. Run with nice -n 19."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import importlib.util as _review_util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

_review_spec = _review_util.spec_from_file_location("frame_review", __file__.rsplit("/", 1)[0] + "/frame_review.py")
_review = _review_util.module_from_spec(_review_spec); _review_spec.loader.exec_module(_review)

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c", "apps/libdeskui/menu.c",
           "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c", "apps/libdeskui/textarea.c", "apps/libdeskui/keymap.c", "apps/desktop/compositor.c",
           "apps/desktop/theme.c", "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]
SOURCES = ["apps/systools/schedtask_ui.c", "apps/systools/sched.c", "apps/systools/service.c", "tests/host/desktop/schedtask_test.c"]
PIN = "PIN-FROM-FIRST-RUN"
# fixd: visually reviewed combined G11/G19/G23/G30 integration frames (2026-10-24).
# fx-deskdebt: folder-tasks and wizard-program re-pinned after fx-icons (4358d62b5) gave Clock, Registry Editor and
# System Information their Haiku icons (reviewed as a zoomed old/new comparison 2026-10-27; no other pixel changed).
# fx-schtasks round 2: props-schedule re-pinned for the Advanced... button; props-schedule-nth and props-advanced-monthly are new
# (reviewed as rendered frames 2026-11-21). folder-tasks and wizard-program keep their baseline pins (the icon lane's).
# fx-schtasks: wizard-name and props-schedule re-pinned for the seven kind radios (When I log on, When the computer is
# idle; reviewed as rendered frames 2026-11-21); wizard-name-kinds, wizard-when-idle and props-schedule-idle are new.
# fx-suitereds: folder-tasks and wizard-program re-pinned after fx-iconaudit (bddcc5085, first changing commit found by
# bisection) gave Registry Editor and System Information their Tango icons (tango-registry-editor,
# tango-system-information; docs/validation/fx-iconaudit.md rows 141/145). Zoomed old/new comparison 2026-11-21: only
# those two 16 px icons changed (diff boxes 16x33 px at the icon column), no other pixel.
RENDERS = {
    "folder-empty": "c031cef9e1f45e434e3ca6addcc03fb1e4d75bf5f8c602795e39d32793a5e3b7",
    "folder-tasks": "9b8715dd58a5510a1041b01605337a6da975f91673566f00d8093ba07fd4aa74",
    "maint-finish": "9f66c0d90b5735082b0cb946aa3b50c879450bd497e38dec1767290b2b4ab7bc",
    "maint-slot": "763a3111e12b071a046057a868838e6adaac58f227ebaabbba76580eb7c47966",
    "maint-welcome": "b297aa940dbddda220ee23e49866478c08946f6a741352af25742655233f59e9",
    "props-advanced-monthly": "5c2e4f50ed1020b35f4deff1419e1fc61ee64f993faed23cec3615d2369fcafc",
    "props-schedule": "6d73e27a839912b37fb766212946282ffd03584c3b6c5cb008c438dc6176e597",
    "props-schedule-idle": "1bfd2ab6e263961571c19b17496b6501c3eed1d272375129f9e9c5b8843a3f9b",
    "props-schedule-nth": "aa553d8959c5a09bdb37ec3cd01c35bd58d7c058cd1575992251b5cd5ab9093a",
    "props-settings": "e7be053eca1ae67708908d955821857d71547182f927d655021f4420747f8c8e",
    "props-task": "20b3a86de1d2166f56ef1e2fe794774b612ab8e0f762f8fbc5e85c74e597c879",
    "wizard-finish": "373e0da66c10c02f24abd210062cc1376d50071adad9063ba5a759bf66c3622e",
    "wizard-name": "3fc863f1c58a6ce11276d01634acf66d115bca9c99094ff1de041f0240e1813b",
    "wizard-name-kinds": "35f1146bc4f7277a4728018c3277fe32900a8f176439d41df4212bf96d635e74",
    "wizard-program": "a172e296c6c3e18c0660872be189fceb5add4edf5fb84dc80a09f5c0ab6ac590",
    "wizard-welcome": "aba2b02842ae479e2d1d8f044395a7c69ef0a39cca6d0c1401324ddbf02ebc8e",
    "wizard-when-daily": "48f5783d8d30fbb763fc74a6e678fe8d0a06d37c8ebd8441b8b3734b22adc6d6",
    "wizard-when-idle": "5b8d0699c882ec755e057f5c363f909f02096d06e835edbec5f7da3087bbaaba",
    "wizard-when-weekly": "3347092bb35a91b185a9916b5497c48b21f60f5794b238fbd10dbe1e4b35583c"
}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class SchedtaskTests(unittest.TestCase):
    def test_windows_and_renders(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="schedtask-", dir=parent) as temp:
            folder = Path(temp)
            renders = folder / "renders"; renders.mkdir()
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            icons = load("schedtask_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
            binary = folder / "schedtask_test"
            subprocess.run([*FLAGS, *icons.defines(), "-I", str(ROOT / "apps/systools"), "-I", str(ROOT / "apps/libdeskui"),
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(ROOT / s) for s in [*SOURCES, *TOOLKIT]), "-lm", "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary), str(renders)], env=env, capture_output=True, text=True, timeout=300)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS schedtask", result.stdout)
            actual = {}
            for p in sorted(renders.glob("*.xrgb")):
                width, height = map(int, p.with_suffix(".size").read_text().split())
                _review.capture(p.stem, p.read_bytes(), width, height)
                actual[p.stem] = hashlib.sha256(p.read_bytes()).hexdigest()
            self.assertEqual(sorted(actual), sorted(RENDERS))
            fresh = {k: v for k, v in actual.items() if RENDERS[k] == PIN}
            if fresh:
                print("RENDERS", PIN, json.dumps(fresh, indent=1, sort_keys=True))
            if os.environ.get("CIUKI_UPDATE_SCHEDTASK_GOLDENS") == "1":
                import re
                source = Path(__file__)
                updated = re.sub(r'RENDERS = \{.*?\n\}', "RENDERS = " + json.dumps(actual, indent=4, sort_keys=True), source.read_text(), count=1, flags=re.S)
                source.write_text(updated)
                RENDERS.update(actual)
            self.assertEqual({k: v for k, v in actual.items() if RENDERS[k] != PIN},
                             {k: v for k, v in RENDERS.items() if v != PIN})
            # Same input, same pixels.
            again = folder / "again"; again.mkdir()
            subprocess.run([str(binary), str(again)], env=env, check=True, capture_output=True)
            for p in sorted(again.glob("*.xrgb")):
                self.assertEqual(hashlib.sha256(p.read_bytes()).hexdigest(), actual[p.stem], p.stem)


if __name__ == "__main__":
    unittest.main()

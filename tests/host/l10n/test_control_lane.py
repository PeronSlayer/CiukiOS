"""fx-l10n control lane: Control Panel (every page and tab), Task Manager and
Disk Management drawn in Italian from the compiled catalogs.

- English stays pixel-identical with no catalog, with an explicit English
  language and with LC_ALL=C (the production goldens are untouched);
- Italian differs from English and adds no text-fit problem: every button,
  check box, radio button, group title, tab strip and list header that fits
  in English fits in Italian, and no label runs into another control
  (layout_audit.h);
- the lane's areas have no unmarked English literal (scripts/l10n.py lint)
  and the catalogs are complete.
CIUKI_L10N_SHOTS=<dir> keeps PNG review copies (build/codex/fx-l10n/cp)."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]
TOOLKIT = [f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea",
                                              "icons", "icon_map", "iconx", "fileicon")]
FLAGS = ["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
# Review copies kept for the lead (key screens of the lane).
SHOTS = ("control-home", "control-display", "control-power", "control-access", "control-system", "control-devices-tab1",
         "control-regional", "control-datetime", "control-sounds", "control-programs", "control-keyboard", "control-network",
         "tasks-applications", "tasks-processes", "tasks-performance", "diskmgmt-overview", "diskmgmt-new")


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def issues(text):
    found = {}
    for line in text.splitlines():
        if line.startswith("ISSUE "):
            _, frame, wid, kind, why, need, *rest = line.split(" ")
            found[(frame, wid, kind, why)] = int(need)
    return found


class ControlLaneTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temporary = tempfile.TemporaryDirectory(prefix="l10n-cp-", dir=parent)
        cls.folder = Path(cls.temporary.name)
        l10n = load("cp_l10n_tool", ROOT / "scripts/l10n.py")
        l10n.compile_all(ROOT, cls.folder / "locale")
        baseline = os.environ.get("CIUKI_LAYOUT_BASELINE")
        if baseline and (Path(baseline) / "control-it.po").exists():
            entries = [e for e in l10n.parse_po((Path(baseline) / "control-it.po").read_text()) if not e.obsolete]
            header = next(e.strs[0] for e in entries if not e.msgid and e.context is None)
            entries = [e for e in entries if e.msgid or e.context is not None]
            (cls.folder / "locale/it/LC_MESSAGES/control.mo").write_bytes(l10n.mo_bytes(header,entries))
        cls.base = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_SETTINGS",
                                                                      "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
        cls.base.update(TMPDIR=str(cls.folder), ASAN_OPTIONS="detect_leaks=0")
        cls.languages = {
            "en": {"LC_ALL": "C"},
            "en-no-catalog": {"LC_MESSAGES": "it_IT", "CIUKI_LOCALE_DIR": str(cls.folder / "missing")},
            "en-explicit": {"LC_MESSAGES": "en_US", "CIUKI_LOCALE_DIR": str(cls.folder / "locale")},
            "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": str(cls.folder / "locale")},
        }
        icons = load("cp_l10n_icons", ROOT / "tests/host/desktop/icon_assets.py")
        cls.icon_defines = icons.defines()
        portrait = load("cp_l10n_portrait", ROOT / "apps/desktop/convert_portrait.py")
        (cls.folder / "portrait.xrgb").write_bytes(portrait.convert(ROOT / "assets/brand/ciuki-logo.png"))

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def build(self, name, sources, includes, extra=()):
        binary = self.folder / name
        baseline = os.environ.get("CIUKI_LAYOUT_BASELINE")
        if baseline:
            sources = [str(Path(baseline) / Path(s).name) if s in ("apps/libdeskui/dialog.c", "apps/libdeskui/commdlg.c") else s for s in sources]
            includes = [*includes,"-I",str(ROOT / "apps/libdeskui")]
        subprocess.run([*FLAGS, *CONTROL_INCLUDES, *self.icon_defines, *includes, "-I", str(ROOT / "src/kernel/include"),
                        *(str(ROOT / s) for s in sources), *extra, "-pthread", "-lm", "-o", str(binary)],
                       check=True, env=self.base, cwd=ROOT)
        return binary

    def run_languages(self, binary, args=()):
        """Frames and audit output per language; returns (frames, issues)."""
        frames, found = {}, {}
        for language, extra in self.languages.items():
            out = self.folder / f"{binary.name}-{language}"
            out.mkdir()
            result = subprocess.run([str(binary), *args, str(out)], env={**self.base, **extra}, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr[-4000:])
            frames[language] = {p.stem: p.read_bytes() for p in sorted(out.glob("*.xrgb"))}
            found[language] = issues(result.stdout)
            sizes = {p.stem: tuple(map(int, p.read_text().split())) for p in out.glob("*.size")}
            shots = os.environ.get("CIUKI_L10N_SHOTS")
            if shots and language in ("en", "it"):
                from PIL import Image
                Path(shots).mkdir(parents=True, exist_ok=True)
                for stem, data in frames[language].items():
                    Image.frombytes("RGB", sizes[stem], data, "raw", "BGRX").save(Path(shots) / f"{stem}-{language}.png")
        return frames, found

    def check(self, frames, found):
        digest = {lang: {k: hashlib.sha256(v).hexdigest() for k, v in f.items()} for lang, f in frames.items()}
        self.assertTrue(digest["en"])
        # Regional Settings shows the session's display language in its combo box
        # (fx-l10n infra): with LC_MESSAGES=it_IT and no catalog it reads "Italiano".
        self.assertEqual({k: v for k, v in digest["en"].items() if not k.startswith("control-regional")},
                         {k: v for k, v in digest["en-no-catalog"].items() if not k.startswith("control-regional")})
        self.assertEqual(digest["en"], digest["en-explicit"])
        self.assertEqual(sorted(digest["en"]), sorted(digest["it"]))
        same = [k for k in digest["en"] if digest["en"][k] == digest["it"][k]]
        self.assertEqual(same, [], "frames not translated")
        new = {k: v for k, v in found["it"].items() if k not in found["en"] or v > found["en"][k]}
        self.assertEqual(new, {}, "Italian text that does not fit")

    def test_control_panel_pages(self):
        ft = load("cp_l10n_freetype", ROOT / "sdk/freetype/build.py")
        sources = ["tests/host/l10n/control_l10n.c", "apps/control/app.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c", "src/kernel/lib/sha256.c", "apps/desktop/power_policy.c",
                   "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c", "apps/control/display.c",
                   "apps/control/fonts.c", "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c",
                   *(f"apps/desktop/{n}.c" for n in ("protocol", "settings", "sounds", "wallpaper", "image", "compositor", "theme")),
                   *TOOLKIT]
        includes = ["-I", str(ROOT / "apps/control"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "tests/host/desktop"),
                    "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), *ft.includes()]
        baseline = os.environ.get("CIUKI_LAYOUT_BASELINE")
        if baseline:
            sources[sources.index("apps/control/app.c")] = str(Path(baseline) / "app.c")
            includes.append("-DCIUKI_LAYOUT_BASELINE")
        binary = self.build("control_l10n", sources, includes, [str(ft.host())])
        frames, found = self.run_languages(binary, [str(self.folder / "portrait.xrgb")])
        self.assertGreaterEqual(len(frames["it"]), 70)
        self.check(frames, found)

    def test_task_manager(self):
        sources = ["tests/host/l10n/tasks_l10n.c", "apps/tasks/model.c", "apps/tasks/view.c", *TOOLKIT,
                   "apps/desktop/compositor.c", "apps/desktop/theme.c"]
        includes = ["-I", str(ROOT / "apps/tasks"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop")]
        baseline = os.environ.get("CIUKI_LAYOUT_BASELINE")
        if baseline:
            sources[sources.index("apps/tasks/view.c")] = str(Path(baseline) / "view.c")
            includes = ["-I", baseline, *includes]
        frames, found = self.run_languages(self.build("tasks_l10n", sources, includes))
        self.assertEqual(sorted(frames["it"]), ["tasks-applications", "tasks-performance", "tasks-processes"])
        self.check(frames, found)

    def test_control_panel_dialogs(self):
        if os.environ.get("CIUKI_LAYOUT_BASELINE"):
            self.skipTest("baseline evidence uses the original page action routes")
        ft = load("dialogs_l10n_freetype", ROOT / "sdk/freetype/build.py")
        sources = ["tests/host/l10n/control_dialogs_l10n.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c",
                   "src/kernel/lib/sha256.c", "apps/desktop/power_policy.c",
                   "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c", "apps/control/display.c",
                   "apps/control/fonts.c", "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c",
                   *(f"apps/desktop/{n}.c" for n in ("protocol", "settings", "sounds", "wallpaper", "image", "compositor", "theme")), *TOOLKIT]
        includes = ["-I", str(ROOT / "apps/control"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "tests/host/desktop"),
                    "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), *ft.includes()]
        frames, found = self.run_languages(self.build("control_dialogs_l10n", sources, includes, [str(ft.host())]))
        self.assertGreaterEqual(len(frames["it"]), 17)
        self.check(frames, found)

    def test_disk_management(self):
        sources = ["tests/host/l10n/diskmgmt_l10n.c", "apps/systools/diskmgmt_view.c", "apps/desktop/compositor.c",
                   "apps/desktop/theme.c", *TOOLKIT]
        frames, found = self.run_languages(self.build("diskmgmt_l10n", sources, []))
        self.assertEqual(sorted(frames["it"]), ["diskmgmt-new", "diskmgmt-overview"])
        self.check(frames, found)

    def test_lint_and_catalogs(self):
        l10n = load("cp_l10n_lint", ROOT / "scripts/l10n.py")
        cfg = l10n.load_config(ROOT)
        findings = l10n.lint(ROOT, cfg, {"control"}).get("control", [])
        self.assertEqual(findings, [], "unmarked user-visible literals in the control lane")
        for name, spec in cfg["domains"].items():
            if spec["area"] != "control":
                continue
            errors, messages, _entries = l10n.check_domain(ROOT, cfg, name)
            self.assertEqual(errors, [], name)
        self.assertGreater(sum(len(l10n.check_domain(ROOT, cfg, n)[1]) for n, s in cfg["domains"].items() if s["area"] == "control"), 2500)

    def test_literal_ampersand_is_not_an_accelerator(self):
        l10n = load("cp_l10n_accel", ROOT / "scripts/l10n.py")
        self.assertEqual(l10n.accelerators("Date & Time"), [])
        self.assertEqual(l10n.accelerators("Taskbar & Start Menu"), [])
        self.assertEqual(l10n.accelerators("&Data e ora"), ["D"])
        self.assertEqual(l10n.accelerators("Fish && Chips"), [])
        self.assertEqual(l10n.accelerators("&?"), ["?"])


if __name__ == "__main__":
    unittest.main()

"""fx-l10n lane desktop: the desktop shell, libdeskui and LOGON_UI speak Italian
from their catalogs while English stays pixel-identical.

* every user-visible literal of apps/desktop, apps/libdeskui and apps/logon is
  marked (scripts/l10n.py lint --area desktop reports zero) and translated;
* the shared English data tables (catalog.h, settings_catalog.h, ...) have their
  labels in apps/desktop/l10n_shared.inc;
* the production renderers draw the main screens in Italian (Start menu,
  desktop and window menus, Shut Down, Run, a message box, the notification
  panels and history, End Task, the libdeskui file dialog, message boxes and
  common dialogs, the logon screens) and identically in English with no
  catalog, an explicit English language or LC_ALL=C;
* the dialog accelerators follow the label shown (Shut Down S/R/B/C/I in
  English, A/R/B/C/O in Italian), and the logon status classes survive
  translation.
CIUKI_L10N_SHOTS=<dir> keeps PNG review copies (build/codex/fx-l10n/desk)."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


L10N = load("lane_l10n", ROOT / "scripts/l10n.py")
DESKTOP = [ROOT / "apps/desktop" / n for n in ("client.c", "protocol.c", "input.c", "compositor.c", "theme.c", "image.c",
                                               "shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c",
                                               "settings_io.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c",
                                               "../files/transfer.c")]
TOOLKIT = [ROOT / "apps/libdeskui" / n for n in ("draw.c", "widgets.c", "list.c", "menu.c", "dialog.c", "controls.c", "commdlg.c",
                                                 "textarea.c", "icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
CAPTURE = DESKTOP + TOOLKIT + [ROOT / "tests/host/desktop" / n for n in ("fake.c", "compositor_capture.c")]
SHELL_MODES = ("start", "settings", "documents", "context", "icon-menu", "window-menu", "shutdown", "run", "message",
               "lowdisk", "notify", "history", "endtask", "about-general", "about-credits", "about-licences", "about-long")
# fx-sessionr3 H: CIUKI_L10N_EXPECT names the language the renderers must
# show (logon_render.c), instead of guessing it from one translated string.
LANGUAGES = {
    "en": {"LC_ALL": "C", "CIUKI_L10N_EXPECT": "en"},
    "en-no-catalog": {"LC_MESSAGES": "it_IT", "CIUKI_LOCALE_DIR": "{missing}", "CIUKI_L10N_EXPECT": "en"},
    "en-explicit": {"LC_MESSAGES": "en_US", "CIUKI_LOCALE_DIR": "{locale}", "CIUKI_L10N_EXPECT": "en"},
    "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": "{locale}", "CIUKI_L10N_EXPECT": "it"},
}


class DesktopLaneTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="l10n-desk-", dir=parent)
        cls.folder = Path(cls.temp.name)
        L10N.compile_all(ROOT, cls.folder / "locale")
        cls.base = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_SETTINGS",
                                                                     "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
        cls.base.update(TMPDIR=cls.temp.name, ASAN_OPTIONS="detect_leaks=0")
        cls.shots = os.environ.get("CIUKI_L10N_SHOTS")

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def env(self, language):
        extra = {k: v.format(locale=self.folder / "locale", missing=self.folder / "missing") for k, v in LANGUAGES[language].items()}
        return {**self.base, **extra}

    def save(self, name, data, width, height):
        if not self.shots:
            return
        from PIL import Image
        Path(self.shots).mkdir(parents=True, exist_ok=True)
        Image.frombytes("RGB", (width, height), data, "raw", "BGRX").save(Path(self.shots) / f"{name}.png")

    def compile(self, name, sources, *flags):
        binary = self.folder / name
        baseline = os.environ.get("CIUKI_LAYOUT_BASELINE")
        if baseline:
            sources = [Path(baseline) / Path(s).name if str(s).endswith(("apps/libdeskui/commdlg.c", "apps/libdeskui/dialog.c")) else s for s in sources]
        subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra",
                        "-Werror", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", *flags, *map(str, sources), "-o", str(binary)], check=True, env=self.base)
        return binary

    def frames(self, binary, language):
        out = self.folder / f"{binary.name}-{language}"
        out.mkdir(exist_ok=True)
        result = subprocess.run([str(binary), str(out)], env=self.env(language), capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return out, result.stdout

    # ---- catalogs and lint ------------------------------------------------
    def test_lint_and_catalogs(self):
        cfg = L10N.load_config(ROOT)
        findings = L10N.lint(ROOT, cfg, {"desktop"}).get("desktop", [])
        self.assertEqual(findings, [], "unmarked user-visible literals in apps/desktop, apps/libdeskui, apps/logon")
        for domain in ("desktop", "libdeskui", "logon"):
            errors, messages, entries = L10N.check_domain(ROOT, cfg, domain)
            self.assertEqual(errors, [], domain)
            self.assertGreater(len(messages), 100, domain)
            self.assertTrue(all(all(e.strs) for e in entries), domain)

    def test_shared_tables_listed(self):
        """Every label of the shared English data tables has its msgid in l10n_shared.inc."""
        listed = {m.msgid for m in L10N.extract_domain(ROOT, L10N.load_config(ROOT)["domains"]["desktop"])[0]}
        read = lambda n: (ROOT / "apps/desktop" / n).read_text()
        labels = re.findall(r'\{CP_\w+, CP_CAT_\w+, "[^"]+", "([^"]+)", "[a-z-]+"\}', read("settings_catalog.h"))
        labels += re.findall(r'\{"([^"]+)", "[a-z-]+"\}', read("settings_catalog.h").split("cp_categories[CP_CATEGORIES]")[1].split("};")[0])
        products = {"ScanDisk", "FreeCell", "Hearts", "CiukPaint", "WordPad"}
        labels += [l for l in re.findall(r'\{"\w+", "([^"]+)", "[a-z-]+", [01], "[^"]*"\}', read("catalog.h")) if l not in products]
        labels += re.findall(r'"([^"]+)"', read("appearance.h").split("names[AP_ITEMS]={")[1].split("};")[0])
        labels += re.findall(r'^    \{ "([^"]+)",', read("classic_schemes_data.h"), re.M)
        labels += [x for p in re.findall(r'X\("([^"]+)", "([^"]+)", \d+\)', read("high_contrast.h")) for x in p]
        labels += re.findall(r'X\(\w+, "[^"]+", "([^"]+)"', read("layout_catalog.h"))
        labels += re.findall(r'"([^"]+)"', read("credits.inc").split("#define CREDIT_GROUPS")[1].split("\n")[0])
        # Shared tables are looked up verbatim with D_("desktop", label).
        # Escaping the ampersand here hid the mismatched Taskbar catalog key.
        missing = sorted(set(labels) - listed)
        self.assertEqual(missing, [])

    # ---- renders ----------------------------------------------------------
    def test_shell_screens(self):
        icons = load("lane_icons", ROOT / "tests/host/desktop/icon_assets.py")
        binary = self.compile("capture", CAPTURE, "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-DCAPTURE_ICONS",
                              *icons.defines(), "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"))
        portrait = self.folder / "portrait.xrgb"
        portrait.write_bytes(load("lane_portrait", ROOT / "apps/desktop/convert_portrait.py").convert(ROOT / "assets/brand/ciuki-logo.png"))
        for mode in SHELL_MODES:
            frames = {}
            for language in LANGUAGES:
                target = self.folder / f"{mode}-{language}.xrgb"
                result = subprocess.run([str(binary), str(portrait), str(target), mode, "1024x768"], env=self.env(language),
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, mode + language + result.stdout + result.stderr)
                frames[language] = target.read_bytes()
                if language in ("en", "it"):
                    self.save(f"shell-{mode}-{language}", frames[language], 1024, 768)
            digest = {k: hashlib.sha256(v).hexdigest() for k, v in frames.items()}
            self.assertEqual(digest["en"], digest["en-no-catalog"], mode)
            self.assertEqual(digest["en"], digest["en-explicit"], mode)
            self.assertNotEqual(digest["en"], digest["it"], mode)

    def test_libdeskui_dialogs(self):
        binary = self.compile("dialogs", [ROOT / "tests/host/l10n/desk_dialogs_render.c", *TOOLKIT,
                                          ROOT / "apps/desktop/compositor.c", ROOT / "apps/desktop/theme.c"],
                              "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include"),
                              "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"))
        outputs = {}
        for language in LANGUAGES:
            out, stdout = self.frames(binary, language)
            self.assertIn("PASS desk dialogs rendered", stdout)
            outputs[language] = (out, dict(l.split(" ", 1)[1].split("=", 1) for l in stdout.splitlines() if l.startswith("LABEL ")))
        en, it = outputs["en"][1], outputs["it"][1]
        self.assertEqual((en["file.title"], en["file-save.title"], en["message.yes"], en["message.ok"]), ("Open", "Save As", "&Yes", "&OK"))
        self.assertEqual((it["file.title"], it["file-save.title"], it["message.yes"], it["replace.title"], it["font.title"],
                          it["color.title"], it["folder.title"]),
                         ("Apri", "Salva con nome", "&Sì", "Sostituisci", "Carattere", "Colore", "Cerca cartella"))
        for frame in sorted(p.name for p in outputs["en"][0].glob("*.xrgb")):
            data = {k: (v[0] / frame).read_bytes() for k, v in outputs.items()}
            self.assertEqual(data["en"], data["en-no-catalog"], frame)
            self.assertEqual(data["en"], data["en-explicit"], frame)
            self.assertNotEqual(data["en"], data["it"], frame)
            for language in ("en", "it"):
                self.save(f"dialog-{frame[:-5]}-{language}", data[language], 640, 480)

    def test_logon_screens(self):
        binary = self.compile("logon", [ROOT / "tests/host/l10n/logon_render.c", ROOT / "apps/logon/ui.c", ROOT / "apps/logon/logon_proto.c",
                                        ROOT / "apps/libdeskui/draw.c", ROOT / "apps/libdeskui/keymap.c", ROOT / "apps/desktop/theme.c"],
                              "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), "-I", str(ROOT / "src/kernel/include"),
                              "-I", str(ROOT / "apps/logon"))
        outputs = {language: self.frames(binary, language)[0] for language in LANGUAGES}
        names = sorted(p.name for p in outputs["en"].glob("*.xrgb"))
        self.assertGreaterEqual(len(names), 15)
        for frame in names:
            data = {k: (v / frame).read_bytes() for k, v in outputs.items()}
            self.assertEqual(data["en"], data["en-no-catalog"], frame)
            self.assertEqual(data["en"], data["en-explicit"], frame)
            self.assertNotEqual(data["en"], data["it"], frame)
            for language in ("en", "it"):
                self.save(f"logon-{frame[:-5]}-{language}", data[language], 640, 480)

    # ---- behaviour that depends on the shown text ---------------------------
    def test_translated_accelerators_and_status(self):
        """Regression (fx-l10n): keys and status classes compared English literals."""
        shell = (ROOT / "apps/desktop/shell.c").read_text()
        self.assertNotRegex(shell, r"code *== *0x1f\) sel = SD_SHUTDOWN")      # the old hard-wired S R B C H
        shared = (ROOT / "apps/desktop/shell_text_controls.inc").read_text()
        self.assertIn('du_form_dialog(', shared)
        self.assertIn('DU_RADIO', shared)
        self.assertIn('C_("dialog:shutdown",shutdown_names[k])', shared)
        ui = (ROOT / "apps/logon/ui.c").read_text()
        self.assertNotIn('strncmp(u->status,"The user name or password is incorrect"', ui)
        po = {e.key: e.strs[0] for e in L10N.parse_po((ROOT / "apps/desktop/po/it.po").read_text()) if e.msgid}
        keys = {}
        for label in ("Stand &by", "&Shut down", "&Restart", "Restart in &CiukiDOS mode", "H&ibernate"):
            text = po[("dialog:shutdown", label)]
            keys[label] = text[text.index("&") + 1].lower()
        self.assertEqual(len(set(keys.values())), 5, keys)
        # fx-deskgreen: the buttons belong to the dialog's context, and no access
        # key repeats in either language (a shared key only moves the focus, so
        # &Help used to turn H for &Hibernate into a focus toggle).
        self.assertIn('C_("dialog:shutdown","&Help")', shared)
        cfg = L10N.load_config(ROOT)
        _, messages, _ = L10N.check_domain(ROOT, cfg, "desktop")
        labels = [m.msgid for m in messages if m.context == "dialog:shutdown"]
        self.assertEqual(sorted(labels), sorted(["Stand &by", "&Shut down", "&Restart", "Restart in &CiukiDOS mode",
                                                 "H&ibernate", "OK", "Cancel", "&Help"]))
        for language, texts in (("en", labels), ("it", [po[("dialog:shutdown", label)] for label in labels])):
            used = [k.lower() for text in texts for k in L10N.accelerators(text)]
            self.assertEqual(len(used), len(set(used)), (language, texts))


if __name__ == "__main__":
    unittest.main()

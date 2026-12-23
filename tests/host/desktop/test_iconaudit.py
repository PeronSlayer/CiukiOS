"""fx-iconaudit: every program and menu entry has its own icon; a Windows 98 Start menu (host).

iconaudit_menu_test.c seeds the default All Users Programs tree into a host
folder with the production seed (apps/desktop/start_layout.h), scans it with
the production snapshot and opens Start, Programs, Accessories (Communications,
Entertainment, System Tools), Games, Developer, Settings and every Control
Panel category at 1024x768, in English and Italian. It lists every row
(menu, label, icon, subject). This test fails when two different subjects
share an icon, checks the layout and the translated names, and compares the
frames with iconaudit-goldens.json (CIUKI_RECORD_ICONAUDIT_GOLDENS=1 records
them after the lead has viewed every frame; CIUKI_FONT_REVIEW=DIR writes PNGs).
"""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
GOLDENS = ROOT / "tests/host/desktop/iconaudit-goldens.json"
# The one class icon: the bundled DOS games have no artwork of their own and show the
# MS-DOS game icon (Windows 98 shows the MS-DOS icon for every DOS program without one).
CLASS_ICONS = {"tango-dos-game"}
# The Ciuki identity (AGENTS.md: Computer, About and the other CiukiOS identity objects use the
# approved portrait): About CiukiOS and the System applet (System Properties) both show it.
IDENTITY = {"ciuki"}
# One subject reached two ways: the Printers folder from Settings and as its Control Panel applet.
SAME_SUBJECT = {"applet:printers": "program:printers",
                "applet:update": "program:update"}   # fx-updatedist: the applet opens CiukiOS Update itself
# Control Panel applets whose icon equals a program's or a Start menu command's. fx-areafix1 gave
# Accessibility Wizard, Internet Options, Visual Effects and Power Management their own icons (the
# trial census of shell.menu found them); a pair added here must name the lane that owns it.
CPAUDIT_PENDING = set()
# Applets still drawn with a generic icon (cpaudit lane, settings_catalog.h).
CPAUDIT_GENERIC = {"applet:default-programs"}      # application-x-executable


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def image_programs():
    # sdk/netsurf/build.py installs /Programs/netsurf (image_programs reads only literal paths).
    return sorted({*load("iconaudit_shell_menu", ROOT / "tests/host/desktop/shell_menu.py").image_programs(ROOT), "netsurf"})


class IconAuditMenuTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        desktop = load("iconaudit_desktop", ROOT / "tests/host/desktop/test_desktop.py")
        assets = load("iconaudit_assets", ROOT / "tests/host/desktop/icon_assets.py")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="iconaudit-", dir=parent)
        folder = Path(cls.temp.name)
        binary = folder / "iconaudit"
        sources = [ROOT / "apps/desktop" / f"{n}.c" for n in ("client", "protocol", "input", "compositor", "theme", "image")]
        sources += desktop.SHELL_SOURCES
        sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
        sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "iconaudit_menu_test.c")]
        sources += [ROOT / "apps/areatest/model.c"]   # fx-areafix1: the census rule of the trial self-test (shell.menu)
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                        "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", *assets.defines(),
                        "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                        *map(str, sources), "-o", str(binary)], check=True)
        l10n = load("iconaudit_l10n", ROOT / "scripts/l10n.py")
        l10n.compile_all(ROOT, folder / "locale")
        base = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_LOCALE_DIR")}
        languages = {"en": {"LC_ALL": "C"}, "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": str(folder / "locale")}}
        cls.rows, cls.frames = {}, {}
        for language, extra in languages.items():
            seed = folder / f"seed-{language}"
            result = subprocess.run([str(binary), str(assets.portrait()), str(folder), str(seed), language, *image_programs()],
                                    capture_output=True, text=True, timeout=300,
                                    env={**base, **extra, "ASAN_OPTIONS": "detect_leaks=0"})
            assert result.returncode == 0, result.stdout[-4000:] + result.stderr[-4000:]
            assert "PASS fx-iconaudit menus" in result.stdout, result.stdout[-2000:]
            cls.rows[language] = [line.split("\t")[1:] for line in result.stdout.splitlines() if line.startswith("ITEM\t")]
            cls.census = getattr(cls, "census", {})
            cls.census[language] = (result.stdout, [line for line in result.stdout.splitlines() if line.startswith("CENSUS_SUMMARY ")])
        for raw in sorted(folder.glob("iconaudit-*.xrgb")):
            cls.frames[raw.stem] = raw.read_bytes()
        review = os.environ.get("CIUKI_FONT_REVIEW")
        if review:
            from PIL import Image
            out = Path(review)
            out.mkdir(parents=True, exist_ok=True)
            for name, pixels in cls.frames.items():
                Image.frombytes("RGB", (1024, 768), pixels, "raw", "BGRX").save(out / (name + ".png"))

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def menu(self, language, name):
        return [(label, icon, what) for menu, label, icon, what in self.rows[language] if menu == name]

    def test_fx_gta3_fresh_start_menu_has_no_bookkeeping_files(self):
        # The first logon's seed of a fresh image profile (all image programs): folders and .lnk only;
        # the disk-tool seed record lives in the profile's Settings folder (iconaudit_menu_test.c).
        for language in ("en", "it"):
            self.assertIn("PASS fx-gta3 fresh Start menu:", self.census[language][0])

    def test_fx_itnames_games_edition_suffix_follows_the_language(self):
        # Round 2: "<title> (Games edition)" is stored in English in the shortcut; the Start menu translates the suffix.
        for language in ("en", "it"):
            self.assertIn("PASS fx-itnames r2 the Games edition shortcut suffix follows the language", self.census[language][0])

    def test_fx_gta3_seed_records_of_an_updated_machine(self):
        # Round 2 (F2, F3): an earlier release's four All Users dot files and a user's .fx-bc-disk-tools
        # through the production seeding (start_layout.h sh_seed_start_menus): a Standard session first
        # (SETTINGS and the All Users folders read-only), then the administrator's (iconaudit_menu_test.c).
        for language in ("en", "it"):
            out = self.census[language][0]
            self.assertIn("PASS fx-gta3 Standard session on an updated machine:", out)
            self.assertIn("PASS fx-gta3 machine records:", out)
            self.assertIn("PASS fx-gta3 a machine step left to do:", out)

    def test_no_two_programs_share_an_icon(self):
        for language in ("en", "it"):
            owners = {}
            for menu, label, icon, what in self.rows[language]:
                if what == "submenu" or icon in ("folder", "-") or icon in CLASS_ICONS | IDENTITY:
                    continue
                owners.setdefault(icon, set()).add(SAME_SUBJECT.get(what, what))
            shared = {icon: subjects for icon, subjects in owners.items() if len(subjects) > 1}
            pending = {icon: s for icon, s in shared.items() if frozenset(s) in CPAUDIT_PENDING}
            self.assertEqual({icon: sorted(s) for icon, s in shared.items() if icon not in pending}, {}, language)
            # A pending pair that no longer collides must leave the list.
            self.assertEqual({p for p in CPAUDIT_PENDING if p not in {frozenset(s) for s in shared.values()}}, set())
            # Generic fallbacks never stand for a program.
            for menu, label, icon, what in self.rows[language]:
                if what.startswith(("program:", "tool:", "applet:")) and what not in CPAUDIT_GENERIC:
                    self.assertNotIn(icon, ("application-x-executable", "text-x-generic-template"), (menu, label))
            self.assertTrue(all(any(what == g for _, _, _, what in self.rows[language]) for g in CPAUDIT_GENERIC))
        print(f"PASS icons: {len(self.rows['en'])} rows (EN) and {len(self.rows['it'])} (IT), no shared icon "
              f"outside the DOS game class and {len(CPAUDIT_PENDING)} applet pairs reported to cpaudit")

    def test_trial_census(self):
        """fx-areafix1: shell.menu of the trial self-test over the same menus (production census rows and
        apps/areatest/model.c at_menu_census_row): no two subjects on one picture, no entry without one."""
        for language in ("en", "it"):
            stdout, summary = self.census[language]
            self.assertEqual(len(summary), 1, language)
            figures = dict(item.split("=") for item in summary[0].split()[1:])
            bad = [line for line in stdout.splitlines() if line.startswith("CENSUS\t") and line.split("\t")[2] in ("duplicate", "missing", "bad")]
            self.assertEqual(bad, [], language)
            self.assertEqual((figures["duplicates"], figures["missing"]), ("0", "0"), language)
            self.assertGreaterEqual(int(figures["menus"]), 20, language)
            self.assertIn("PASS fx-areafix1 G20 shortcut names migrated", stdout)
        print(f"PASS census: {summary[0]}")

    def test_windows_98_layout(self):
        labels = lambda name: [label for label, _, _ in self.menu("en", name)]
        programs = labels("programs")
        self.assertEqual(programs, ["Accessories", "Developer", "Games", "StartUp", "DOS Box", "Files", "Mail and News", "NetSurf", "Terminal"])
        self.assertEqual(labels("accessories"), ["Communications", "Entertainment", "System Tools", "Briefcase", "Calculator",
                                                 "CiukNote", "CiukPaint", "Clock", "Image Viewer", "WordPad"])
        self.assertEqual(labels("communications"), ["Direct Cable Connection", "Phone Dialer", "Serial Terminal", "Telnet"])
        self.assertEqual(labels("entertainment"), ["CD Player", "Media Player", "Music Player", "Sound Recorder", "Volume Control"])
        # fx-startcollect: Collect logs for CiukiOS is a seeded shortcut beside Hardware Report, sorted by name as the folder's other entries.
        self.assertEqual(labels("system-tools"), ["Backup", "Character Map", "CiukiOS Update", "Clipboard Viewer", "Collect logs for CiukiOS",
                                                  "Disk Cleanup", "Disk Defragmenter",
                                                  "Disk Management", "Drive Converter (FAT32)", "Hardware Report", "Log Viewer",
                                                  "Registry Editor", "Resource Meter", "ScanDisk", "Scheduled Tasks",
                                                  "System Configuration", "System Information", "System Monitor", "Welcome to CiukiOS"])
        self.assertEqual(labels("classic-games"), ["FreeCell", "Hearts", "Minesweeper", "Solitaire"])
        self.assertEqual(labels("games")[0], "Classic Games")
        developer = labels("developer")
        for name in ("Lua", "CiukIDE", "Tiny C Compiler"):
            self.assertIn(name, developer)
        everything = {label for menu, label, _, _ in self.rows["en"] if menu not in ("start", "settings") and not menu.startswith("control-panel")}
        for gone in ("More... Open Folder", "Control Panel", "Printers", "Task Manager", "CiukiOS Help",
                     "Network Neighborhood and Sharing", "Security Test", "Disk Maintenance", "Quick View",
                     "Ciuki Demo", "Graphics Demo", "Hello", "libc smoke test"):
            self.assertNotIn(gone, everything)
        # Every program of the menus is one the image installs or a bundled Windows program.
        for name in ("programs", "accessories", "system-tools", "developer"):
            self.assertTrue(all(what.startswith(("program:", "tool:", "submenu", "menu:game")) for _, _, what in self.menu("en", name)), name)
        # Settings keeps Control Panel, Printers and Task Manager (Windows 98 Start > Settings).
        settings = labels("settings")
        for name in ("Control Panel", "Printers", "Task Manager"):
            self.assertIn(name, settings)
        print("PASS layout: Programs root, Accessories > Communications/Entertainment/System Tools, Developer, no Open Folder row")

    def test_fx_startcollect_collect_logs_shortcut(self):
        """fx-startcollect: the seeded Start menu has Collect logs for CiukiOS in System Tools (fresh seed, an earlier
        release's machine once through testerlogs-collect, never without Hardware Report, never back after a delete),
        with the subject and icon of its own and its name in the session's language."""
        for language, shown in (("en", "Collect logs for CiukiOS"), ("it", "Raccogli i registri per CiukiOS")):
            out = self.census[language][0]
            for record in ("PASS fx-startcollect fresh seed:", "PASS fx-startcollect no Hardware Report:",
                           "PASS fx-startcollect earlier release's machine:",
                           "PASS fx-startcollect earlier release's machine without Hardware Report:",
                           f"PASS fx-startcollect shown name ({language}): {shown}, icon document-save-as"):
                self.assertIn(record, out, language)
            rows = [(label, icon, what) for label, icon, what in self.menu(language, "system-tools") if what == "tool:collect-logs"]
            self.assertEqual(rows, [(shown, "document-save-as", "tool:collect-logs")], language)
            self.assertNotIn("Collect logs for CiukiOS" if language == "it" else "Raccogli i registri per CiukiOS",
                             [label for label, _, _ in self.menu(language, "system-tools")])
        print("PASS fx-startcollect: System Tools > Collect logs for CiukiOS (EN) / Raccogli i registri per CiukiOS (IT)")

    def test_italian_names_and_same_icons(self):
        it = {name: [label for label, _, _ in self.menu("it", name)] for name in ("programs", "accessories", "system-tools", "entertainment")}
        # Groups, then shortcuts, by the shown name (shell.c custom_folder_items without a .order).
        self.assertEqual(it["programs"][:4], ["Accessori", "Esecuzione automatica", "Giochi", "Sviluppo"])
        self.assertEqual(it["system-tools"][:3], ["Backup", "Benvenuti in CiukiOS", "CiukiOS Update"])   # fx-updatedist: the product name, as Start
        self.assertEqual(it["accessories"][:3], ["Comunicazioni", "Svago", "Utilità di sistema"])
        for name in ("Calcolatrice", "Mappa caratteri", "Pulitura disco", "Registratore di suoni", "Lettore CD"):
            self.assertTrue(any(name in labels for labels in it.values()), name)
        # One icon per subject in both languages (the order follows each language's names).
        for menu in {m for m, _, _, _ in self.rows["en"]}:
            self.assertEqual(sorted((i, w) for _, i, w in self.menu("en", menu)), sorted((i, w) for _, i, w in self.menu("it", menu)), menu)
        print("PASS Italian: seeded groups and shortcuts shown translated, same icons and subjects")

    def test_frames(self):
        digests = {name: hashlib.sha256(pixels).hexdigest() for name, pixels in self.frames.items()}
        self.assertEqual(len(digests), 2 * (10 + 8))   # 10 menus and 8 Control Panel categories, EN and IT
        if os.environ.get("CIUKI_RECORD_ICONAUDIT_GOLDENS") == "1":
            GOLDENS.write_text(json.dumps(digests, indent=2, sort_keys=True) + "\n")
        self.assertEqual(digests, json.loads(GOLDENS.read_text()))
        print(f"PASS frames: {len(digests)} frames equal iconaudit-goldens.json")


if __name__ == "__main__":
    unittest.main()

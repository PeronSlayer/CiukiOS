"""fx-area-shell: the desktop shell's screens with the production renderer and real catalogs, and guards for the
classes of defects the area review removed (docs/validation/fx-area-shell.md).

Frames: the shell's own screens (desktop background and icon menus, window menu, Run, Shut Down, a shell message,
Not Responding, notifications and their history, the volume slider, Alt+Tab, the desktop with a window) at
1024x768 and 800x600, English and Italian, rendered by compositor_capture.c with the shipped icon store
(-DCAPTURE_ICONS). Every frame was viewed before it was pinned (CIUKI_FONT_REVIEW=<dir> writes PNG copies);
CIUKI_RECORD_AREA_SHELL=1 rewrites area-shell-goldens.json after such a review (for example once fx-iconaudit
changes the icons these screens show). The Start menu frames belong to fx-iconaudit and are not pinned here.

Class guards (source and catalogs, so a new instance anywhere in the shell fails):
* no internal identifiers in user-visible shell text (worker, channel, broker, call numbers, errno, PID);
* menu shortcuts in their own column ("label\\tshortcut"), never padded with spaces;
* no ASCII stand-ins for arrows ("v", "^") drawn as text by the shell;
* Italian catalogs of the shell keep English only for words Italian Windows 98 also uses;
* Details/Date Deleted/Web view times drop seconds (TIME_NOSECONDS) while Properties keeps them;
* the shell's own dialogs (Run, Shut Down, About, messages, Not Responding, ...) have Close only.
SPDX-License-Identifier: MIT"""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
GOLDENS = ROOT / "tests/host/desktop/area-shell-goldens.json"
MODES = ("context", "icon-menu", "window-menu", "run", "shutdown", "message", "endtask", "notify", "history",
         "volume", "switcher", "desktop")
SIZES = ("1024x768", "800x600")
LANGUAGES = {"en": {"LC_ALL": "C"}, "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": "{locale}"}}
SHELL_CATALOGS = ("apps/desktop/po/it.po", "apps/libdeskui/po/it.po", "apps/files/po/it.po", "apps/logon/po/it.po")
# Words Italian Windows 98 itself shows in English (Risorse del computer > Desktop, Mouse, Password, ...),
# product names and key names. Anything else identical in both languages is an untranslated string.
SAME_IN_ITALIAN = {"Volume: %d%%", "Volume", "ScanDisk", "Desktop", "Input", "Multimedia", "Mouse", "Internet", "Telnet",
                   "Menu", "Password:", "Platinum", "CiukiOS Update", "&Computer...", "CiukiOS &Update...", "Files",
                   "Driver: %s", "Desktop >>", "Sc&ript:", "Home", "Compact Disc (%c:)", "File", "Backspace",
                   "File system:", "&Backup...", "&File", "Backup", "Files - %.*s", "&Password:", "Password",
                   "Copyright", "Script",
                   # fx-itterms (Windows 98 SE Italian media): the Start button and Magnifier keep their English names
                   # upd13d: verified in Italian Windows 98 SE main.cpl / mspcic.dll;
                   # systray.exe uses Stato PC Card (PCMCIA) and Interrompi for its tray control.
                   "Start", "Magnifier", "PC Card (PCMCIA)", "PC Card"}
JARGON = re.compile(r"\bworker\b|\bchannel\b|\bbroker\b|\bcall \d+|\berrno\b|\bPID\b|\bsyscall\b|\bmailbox\b|\bw32srv\b",
                    re.I)


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def catalog(path):
    """(msgctxt, msgid, msgstr) of a .po file, single-line entries joined."""
    l10n = load("area_shell_l10n", ROOT / "scripts/l10n.py")
    parsed = l10n.parse_po((ROOT / path).read_text(), path)
    entries = parsed[-1] if isinstance(parsed, tuple) else parsed
    return [(e.context, e.msgid, e.strs[0] if e.strs else "") for e in entries if not getattr(e, "obsolete", False)]


class AreaShellGuards(unittest.TestCase):
    def test_no_internal_identifiers_in_shell_text(self):
        found = [(path, ctx, msgid) for path in SHELL_CATALOGS for ctx, msgid, _ in catalog(path)
                 if JARGON.search(msgid) and "launch channel:" not in msgid]
        self.assertEqual(found, [])

    def test_menu_shortcuts_use_the_tab_column(self):
        padded = re.compile(r"\S {2,}(?:Ctrl|Alt|Shift|F\d|Del)\b")
        found = [(path, msgid) for path in SHELL_CATALOGS for ctx, msgid, _ in catalog(path)
                 if ctx and ctx.startswith(("menu:", "desktop undo")) and padded.search(msgid)]
        self.assertEqual(found, [])
        shell = (ROOT / "apps/desktop/shell.c").read_text()
        self.assertIn('C_("menu:window","&Close\\tAlt+F4")', shell)
        self.assertIn("static const char *menu_shortcut(", shell)

    def test_no_ascii_arrows_drawn_as_text(self):
        arrow = re.compile(r'du_(?:text|label)\w*\([^;]*,\s*(?:[^;]*\?\s*)?"[v^]"\s*(?::\s*"[v^]")?\s*,')
        button = re.compile(r'push_button\([^;]*,"[v^]",')
        for path in ("apps/desktop/shell.c", "apps/desktop/compositor.c"):
            text = (ROOT / path).read_text()
            self.assertIsNone(arrow.search(text), path)
            self.assertIsNone(button.search(text), path)

    def test_italian_shell_text_is_translated(self):
        found = [(path, msgid) for path in SHELL_CATALOGS for _, msgid, msgstr in catalog(path)
                 if msgstr == msgid and re.search(r"[a-z]{3}", msgid) and msgid not in SAME_IN_ITALIAN]
        self.assertEqual(found, [])

    def test_list_times_without_seconds(self):
        app = (ROOT / "apps/files/app.c").read_text()
        self.assertIn("static void list_time_text(", app)
        for use in ("list_time_text(t->modified", "list_time_text(t->deleted, sizeof(t->deleted), bin_item->deleted)", "list_time_text(modified,sizeof(modified),info->meta.modified)",
                    "list_time_text(x->modified,sizeof(x->modified),e->meta.modified)"):
            self.assertIn(use, app)
        # fx-bigfolders rounds 2-3: the visible row and Recycle Bin texts live in row_text()/the row slot.
        # Properties keep the full time (Windows 98 shows seconds there).
        self.assertIn("time_text(modified,sizeof(modified),info->modified)", app)
        self.assertIn('"10/14/26 17:46"', (ROOT / "tests/host/desktop/recycle_ui_test.c").read_text())

    def test_shell_dialogs_close_only(self):
        compositor = (ROOT / "apps/desktop/compositor.c").read_text()
        body = compositor.split("int desk_dialog_window(const struct desk_client *c)", 1)[1].split("\n}\n", 1)[0]
        for kind in ("ABOUT", "RUN", "SHUTDOWN", "MESSAGE", "POWER", "END_TASK", "SHORTCUT", "SHORTCUT_WIZARD"):
            self.assertIn("DESK_INTERNAL_" + kind + ":", body)
        # fx-integ13v: the Win32 frame fix gates Minimize/Maximize by their
        # individual styles. Dialogs still take the Close-only fallback;
        # the former unconditional Minimize spelling is no longer intended.
        frame_style = compositor.split("static struct desk_frame_style frame_style_at(", 1)[1].split("\n}\n", 1)[0]
        buttons = frame_style.split(".buttons=", 1)[1].split(",\n", 1)[0]
        self.assertIn("!desk_dialog_window(c) ? DESK_TB_CLOSE|", buttons)
        self.assertIn("(desk_can_minimize(c) ? DESK_TB_MINIMIZE : 0)", buttons)
        self.assertIn("(desk_can_zoom(c) ? DESK_TB_COLLAPSE : 0)", buttons)
        self.assertTrue(buttons.rstrip().endswith(": DESK_TB_CLOSE"), buttons)


class AreaShellFrames(unittest.TestCase):
    def test_shell_screens(self):
        lane = load("area_shell_lane", ROOT / "tests/host/l10n/test_desktop_lane.py")
        icons = load("area_shell_icons", ROOT / "tests/host/desktop/icon_assets.py")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        review = os.environ.get("CIUKI_FONT_REVIEW")
        with tempfile.TemporaryDirectory(prefix="area-shell-", dir=parent) as temp:
            folder = Path(temp)
            load("area_shell_po", ROOT / "scripts/l10n.py").compile_all(ROOT, folder / "locale")
            base = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_SETTINGS",
                                                                     "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
            base.update(TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "capture"
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra",
                            "-Werror", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-DCAPTURE_ICONS",
                            *icons.defines(), "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *map(str, lane.CAPTURE), "-o", str(binary)], check=True, env=base)
            portrait = folder / "portrait.xrgb"
            portrait.write_bytes(load("area_shell_portrait", ROOT / "apps/desktop/convert_portrait.py").convert(ROOT / "assets/brand/ciuki-logo.png"))
            digests = {}
            for mode in MODES:
                for size in SIZES:
                    width, height = map(int, size.split("x"))
                    for language, extra in LANGUAGES.items():
                        env = {**base, **{k: v.format(locale=folder / "locale") for k, v in extra.items()}}
                        target = folder / f"{mode}-{size}-{language}.xrgb"
                        result = subprocess.run([str(binary), str(portrait), str(target), mode, size], env=env,
                                                capture_output=True, text=True)
                        self.assertEqual(result.returncode, 0, mode + size + language + result.stdout + result.stderr)
                        data = target.read_bytes()
                        self.assertEqual(len(data), width * height * 4)
                        name = f"{mode}-{size}-{language}"
                        digests[name] = hashlib.sha256(data).hexdigest()
                        if review:
                            from PIL import Image
                            Path(review).mkdir(parents=True, exist_ok=True)
                            Image.frombytes("RGB", (width, height), data, "raw", "BGRX").save(Path(review) / f"{name}.png")
            for mode in MODES:
                for size in SIZES:
                    self.assertNotEqual(digests[f"{mode}-{size}-en"], digests[f"{mode}-{size}-it"], (mode, size))
            if os.environ.get("CIUKI_RECORD_AREA_SHELL"):
                GOLDENS.write_text(json.dumps(digests, indent=2, sort_keys=True) + "\n")
            self.assertEqual(digests, json.loads(GOLDENS.read_text()))


if __name__ == "__main__":
    unittest.main()

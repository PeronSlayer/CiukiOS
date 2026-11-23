"""fx-l10n lane setup-ext: CiukiOS's own Win32 texts and resource language.

- kernel32 FormatMessage: the Italian system table (l10n_win32_test.c).
- Every W32_TEXT("English", "Italian") pair of the core DLLs keeps access
  keys, ellipses and printf conversions, and every DLL that uses
  w32/ui_language.h imports GetUserDefaultUILanguage in its build recipe
  (a missing import is a link failure of the canonical build).
- USER's EDITMENU resource has an Italian twin with the same commands and
  unique access keys; ntdll exports the UI-language entry points that
  kernel32 publishes for LANG_NEUTRAL lookups (the lookup order itself is
  tests/host/win32/adapter/runtime_tests.c, test_loader.py).
"""
import os
import importlib.util
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
CORE = ROOT / "sdk/win32"
_spec = importlib.util.spec_from_file_location("win32_accent_lint", ROOT / "scripts/l10n.py")
_l10n = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_l10n)
PAIR = re.compile(r'W32_TEXT\(\s*("(?:[^"\\]|\\.)*")\s*,\s*("(?:[^"\\]|\\.)*")\s*\)')
CONVERSION = re.compile(r"%[-+ #0]*\d*(?:\.\d+)?[hlI]*[diouxXscp%]")
# DLL source directory -> build recipe whose kernel32 import list must name the export.
RECIPES = {"user32": "scripts/win32/user32.py", "mpr": "scripts/win32/mpr.py",
           "gdi32": "scripts/win32/gdi32.py", "shell": "scripts/win32/shell.py",
           "tapi32": None,   # tapi32.py derives its imports from the undefined symbols
           "wab32": None}    # wab32.py too (route(): every non-WAB/Reg/USER/comctl32 symbol -> kernel32)


def c_text(literal):
    body = literal[1:-1]
    return re.sub(r"\\x([0-9a-fA-F]{2})", lambda m: chr(int(m.group(1), 16)),
                  body.replace('\\"', '"').replace("\\\\", "\\"))


class Win32L10nTests(unittest.TestCase):
    def test_formatmessage_italian_system_table(self):
        out = ROOT / "build/host/win32/fx-l10n"
        out.mkdir(parents=True, exist_ok=True)
        program = out / "l10n-win32"
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-DW32_HOST_MODEL",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I" + str(CORE / "include"), "-I" + str(ROOT / "src/kernel/include"),
                        str(ROOT / "tests/host/win32/l10n_win32_test.c"), str(CORE / "kernel32/message.c"),
                        "-o", str(program)], check=True)
        done = subprocess.run([str(program)], capture_output=True, text=True, timeout=60,
                              env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("PASS l10n win32", done.stdout)

    def test_text_pairs_keep_keys_ellipses_and_conversions(self):
        pairs = 0
        for path in sorted(CORE.rglob("*.c")):
            for english, italian in PAIR.findall(path.read_text(errors="replace")):
                pairs += 1
                e, i = c_text(english), c_text(italian)
                where = f"{path.relative_to(ROOT)}: {e!r}"
                # Terms Italian Windows keeps in English; "Fax:" and "E-mail:" are
                # Italian loanwords (the Address Book's own Personal page says
                # "Indirizzi e-mail:", wab32/dialogs.c).
                if e not in ("OK", "Password:", "Unimodem Service Provider", "Dri&ver", "&Hardware (RTS/CTS)", "&Software (XON/XOFF)",
                             "Fax:", "E-mail:"):
                    self.assertNotEqual(e, i, where)
                self.assertEqual(e.replace("&&", "").count("&"), i.replace("&&", "").count("&"), where)
                self.assertEqual(e.endswith("..."), i.endswith("..."), where)
                self.assertEqual(CONVERSION.findall(e), CONVERSION.findall(i), where)
                self.assertNotIn("\\x", i, where)
                self.assertFalse(_l10n.italian_accent_errors(i), where)
        self.assertGreater(pairs, 30)

    def test_users_of_the_helper_import_it(self):
        users = {p.relative_to(CORE).parts[0] for p in CORE.rglob("*.c")
                 if "w32/ui_language.h" in p.read_text(errors="replace")}
        self.assertTrue({"user32", "mpr", "gdi32", "shell"} <= users, users)
        for directory in sorted(users):
            with self.subTest(directory=directory):
                self.assertIn(directory, RECIPES, "add the recipe of " + directory)
                if RECIPES[directory]:
                    self.assertIn("GetUserDefaultUILanguage", (ROOT / RECIPES[directory]).read_text())

    def test_edit_menu_has_an_italian_twin(self):
        text = (CORE / "user32/editmenu.rc").read_text()
        blocks = re.split(r"^LANGUAGE\s+", text, flags=re.M)[1:]
        menus = {}
        for block in blocks:
            language = block.split("\n", 1)[0].strip()
            menus[language] = re.findall(r'MENUITEM\s+"([^"]*)",\s*(0x[0-9a-fA-F]+)', block)
        self.assertEqual(set(menus), {"9, 1", "0x10, 1"})
        english, italian = menus["9, 1"], menus["0x10, 1"]
        self.assertEqual([i for _, i in english], [i for _, i in italian])
        keys = [label[label.index("&") + 1].lower() for label, _ in italian]
        self.assertEqual(len(keys), len(set(keys)), italian)
        self.assertEqual([label for label, _ in italian],
                         ["&Annulla", "&Taglia", "&Copia", "&Incolla", "&Elimina", "Seleziona t&utto"])

    def test_key_names_follow_the_italian_layout(self):
        """GetKeyNameText: the names of the layout (Windows' kbdit.dll for Italian)."""
        text = (CORE / "user32/layout.c").read_text()
        pairs = dict((c_text(e), c_text(i)) for e, i in re.findall(r'K\(("(?:[^"\\]|\\.)*"), ("(?:[^"\\]|\\.)*")\)', text))
        for english, italian in (("Enter", "Invio"), ("Caps Lock", "Bloc Maiusc"), ("Space", "Barra spaziatrice"),
                                 ("Page Up", "Pag su"), ("Page Down", "Pag gi\xf9"), ("End", "Fine"), ("Delete", "Canc"),
                                 ("Insert", "Ins"), ("Print Screen", "Stamp"), ("Scroll Lock", "Bloc Scorr"),
                                 ("Pause", "Pausa"), ("Num Lock", "Bloc Num"), ("Left Shift", "Maiusc"), ("Home", "Home")):
            self.assertEqual(pairs.get(english), italian, english)
        self.assertIn("(layout_info->hkl & 0x3ffu) == 0x10u", text)

    def test_ntdll_exports_ui_language_entry_points(self):
        exports = (CORE / "ntdll/ntdll.def").read_text().split()
        for name in ("NtQueryDefaultUILanguage", "NtQueryInstallUILanguage", "w32_set_ui_languages"):
            self.assertIn(name, exports)
        modules = (CORE / "kernel32/modules.c").read_text()
        self.assertIn("w32_set_ui_languages(GetUserDefaultUILanguage(), GetSystemDefaultUILanguage())", modules)
        # No core lookup pins US English any more (audio used 0x409).
        self.assertNotIn("0x409}", (CORE / "audio/files.c").read_text())


if __name__ == "__main__":
    unittest.main()

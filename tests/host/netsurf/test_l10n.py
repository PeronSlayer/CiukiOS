"""fx-l10n lane setup-ext: NetSurf in Italian, English unchanged.

The real framebuffer front end (host RAM surface) picks <resources>/it/Messages
and the Italian about: pages when the CiukiOS UI language is Italian
(chrome.c sets LANGUAGE from <ciuki/intl.h>); CiukiOS's own chrome and fetch
messages come from the "netsurf" catalog (sdk/netsurf/po/it.po); the patched
core sentences come from the Messages keys of patch 0028. No network, no SDL.
"""
import gettext
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
PORT = ROOT / "sdk/netsurf/port"


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def table(path):
    rows = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#") and ":" in line:
            key, value = line.split(":", 1)
            rows[key] = value
    return rows


class SupplementTests(unittest.TestCase):
    """Static checks, no build."""

    def test_italian_supplement_translates_every_ciukios_key(self):
        english, italian = table(PORT / "messages_ciuki.txt"), table(PORT / "messages_ciuki_it.txt")
        spec = re.compile(r"%[-+ #0]*\d*(?:\.\d+)?[a-z]*[diouxXsc%]")
        for key, value in english.items():
            with self.subTest(key=key):
                self.assertIn(key, italian)
                self.assertNotEqual(italian[key].strip(), "")
                self.assertEqual(spec.findall(value), spec.findall(italian[key]))
        # Patch 0028's keys keep the English sentences the code used to write.
        self.assertEqual(english["CiukiFetchFileError"], "Error %d while fetching file %s")
        self.assertEqual(english["CiukiProfileUnavailable"], "Profile unavailable; changes cannot be saved.")

    def test_build_refuses_a_partial_language(self):
        build = module("netsurf_build_l10n", ROOT / "sdk/netsurf/build.py")
        self.assertIn("it", build.LANGUAGES)
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            (folder / "en").write_text("Back:Back\nForward:Forward\n", encoding="utf-8")
            (folder / "it").write_text("Back:Indietro\n", encoding="utf-8")
            supplement = folder / "messages_ciuki_it.txt"
            supplement.write_text((PORT / "messages_ciuki_it.txt").read_text(encoding="utf-8"), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "lacks 1 key"):
                build.check_language(folder / "en", folder / "it", supplement, "it")
            (folder / "it").write_text("Back:Indietro\nForward:Avanti\n", encoding="utf-8")
            build.check_language(folder / "en", folder / "it", supplement, "it")
            lines = [line for line in supplement.read_text(encoding="utf-8").splitlines()
                     if not line.startswith("CiukiFetchFileError:")]
            supplement.write_text("\n".join(lines + ["CiukiFetchFileError:Errore durante il recupero"]) + "\n",
                                  encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "changes its conversions"):
                build.check_language(folder / "en", folder / "it", supplement, "it")

    def test_patch_0028_uses_messages_keys(self):
        patch = (ROOT / "sdk/netsurf/patches/0028-fx-l10n-messages.patch").read_text()
        english = table(PORT / "messages_ciuki.txt")
        for key in re.findall(r'"(Ciuki[A-Za-z]+)"', patch):
            with self.subTest(key=key):
                self.assertIn(key, english)
        self.assertNotIn('+\t\t\t"<p>Error %d while fetching file %s</p>', patch)

    def test_catalog_is_complete_and_chrome_reads_it(self):
        l10n = module("ciuki_l10n_netsurf", ROOT / "scripts/l10n.py")
        cfg = l10n.load_config(ROOT)
        self.assertIn("netsurf", cfg["domains"])
        errors, messages, _ = l10n.check_domain(ROOT, cfg, "netsurf")
        self.assertEqual(errors, [])
        self.assertGreater(len(messages), 150)
        with tempfile.TemporaryDirectory() as folder:
            subprocess.run(["python3", "-B", str(ROOT / "scripts/l10n.py"), "compile", "--out", folder],
                           check=True, capture_output=True, text=True)
            with open(Path(folder) / "it/LC_MESSAGES/netsurf.mo", "rb") as stream:
                catalog = gettext.GNUTranslations(stream)
        for english, italian in (("Back", "Indietro"), ("Reload", "Aggiorna"), ("Ready", "Pronto"),
                                 ("Set as &Wallpaper", "Imposta come &sfondo"), ("File Download", "Download del file"),
                                 ("Download cancelled.", "Download annullato."),
                                 ("The server refused the connection.", "Il server ha rifiutato la connessione.")):
            self.assertEqual(catalog.gettext(english), italian)
        # The front end selects the resource language from the UI language.
        chrome = (PORT / "chrome.c").read_text()
        self.assertIn('setenv("LANGUAGE",ciuki_intl_language_code(),1)', chrome)
        lint = subprocess.run(["python3", "-B", str(ROOT / "scripts/l10n.py"), "lint", "--area", "netsurf", "--max", "0"],
                              capture_output=True, text=True)
        self.assertEqual(lint.returncode, 0, lint.stdout + lint.stderr)


class RenderTests(unittest.TestCase):
    """The host front end in English and Italian (build cached by sdk/netsurf/build.py)."""

    @classmethod
    def setUpClass(cls):
        module("netsurf_recipe_l10n", ROOT / "sdk/netsurf/build.py").build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf"
        cls.out.mkdir(parents=True, exist_ok=True)

    def render(self, url, language):
        with tempfile.TemporaryDirectory(dir=self.out) as folder:
            capture = Path(folder) / "page.xrgb"
            env = {k: v for k, v in os.environ.items() if k not in ("LANGUAGE", "LC_ALL", "LC_MESSAGES")}
            env["LC_MESSAGES"] = language
            done = subprocess.run([str(self.base / "stage/Programs/netsurf"), "-w", "640", "-h", "480",
                                   "--ciuki-resources=" + str(self.base / "stage/system/netsurf"),
                                   "--ciuki-capture=" + str(capture), url],
                                  capture_output=True, text=True, timeout=60, env=env)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            return done.stderr, capture.read_bytes()

    def test_italian_resources_staged(self):
        stage = self.base / "stage/system/netsurf"
        for name in ("Messages", "welcome.html", "credits.html", "licence.html"):
            self.assertTrue((stage / "it" / name).is_file(), name)

    def test_pages_follow_the_ui_language(self):
        missing = Path("/nonexistent-fx-l10n/page.html").as_uri()
        log, english = self.render(missing, "en_US")
        self.assertIn("NetSurf local title: Not found", log)
        log, italian = self.render(missing, "it_IT")
        self.assertIn("NetSurf local title: Non trovato", log)
        self.assertNotEqual(english, italian)
        log, _ = self.render("about:welcome", "it_IT")
        self.assertIn("NetSurf local title: Benvenuti su NetSurf", log)
        log, _ = self.render("about:welcome", "C")
        self.assertIn("NetSurf local title: Welcome to NetSurf", log)
        # An explicit LANGUAGE still wins (upstream findfile.c order).
        with tempfile.TemporaryDirectory(dir=self.out) as folder:
            env = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES")}
            env.update(LC_MESSAGES="it_IT", LANGUAGE="en")
            done = subprocess.run([str(self.base / "stage/Programs/netsurf"), "-w", "320", "-h", "240",
                                   "--ciuki-resources=" + str(self.base / "stage/system/netsurf"),
                                   "--ciuki-capture=" + str(Path(folder) / "x.xrgb"), "about:welcome"],
                                  capture_output=True, text=True, timeout=60, env=env)
            self.assertIn("NetSurf local title: Welcome to NetSurf", done.stderr)


if __name__ == "__main__":
    unittest.main()

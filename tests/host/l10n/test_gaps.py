"""fx-l10n-gaps: the gaps the five lanes reported are closed and stay closed.

- the lint also catches &-accelerated labels, single-word labels passed to UI calls and format
  strings that carry a sentence, without flagging identifiers, keys, file names or path templates;
- every area is back to zero unmarked literals;
- ciuki_strerror() speaks Italian when the UI language is Italian, English otherwise;
- the ScanDisk report text is translated for the user and stays English for the log;
- the hardware report (hwreport) is marked, translated and keeps its English record keys;
- the Files disk-tool labels are translated by the desktop menu.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


L10N = load("gaps_l10n_tool", ROOT / "scripts/l10n.py")


def scratch_parent():
    parent = ROOT / "build/host"
    parent.mkdir(parents=True, exist_ok=True)
    return parent


class LintExtension(unittest.TestCase):
    def findings(self, source: str):
        with tempfile.TemporaryDirectory(prefix="l10n-gaps-lint-", dir=scratch_parent()) as temp:
            root = Path(temp)
            path = root / "x.c"
            path.write_text(source, encoding="utf-8")
            return [f[2] for f in L10N.lint_file(path, root)]

    def test_accelerator_labels_and_single_words(self):
        found = self.findings('const char *b[] = {"&OK", "&Save"};\n'
                              'void f(void){ du_set_text(w, "Close"); du_add(u, 1, 2, r, "Apply...");\n'
                              ' menu_item_text(m, "Browse"); }\n')
        for text in ("&OK", "&Save", "Close", "Apply...", "Browse"):
            self.assertIn(text, found)

    def test_format_strings_with_sentences(self):
        found = self.findings('void f(void){ snprintf(t, n, "%.60s\\n\\nType: System folder", a);\n'
                              ' snprintf(t, n, "%s appears more than once.", k); }\n')
        self.assertEqual(len(found), 2)

    def test_identifiers_keys_and_paths_stay_quiet(self):
        found = self.findings('void f(void){ strcmp(k, "Version"); reg_open("Software"); cfg_get("Publisher");\n'
                              ' snprintf(p, n, "%s/Application Data/NetSurf", h); snprintf(s, n, "%llu KB%s", a, b);\n'
                              ' snprintf(s, n, "%llu MiB", a); x = "Inconsolata"; y = "Windows"; z = "CiukiOS";\n'
                              ' snprintf(s, n, "%u:%02u", a, b); }\n')
        self.assertEqual(found, [])

    def test_ignore_marker_still_works(self):
        found = self.findings('const char *b[] = {"&2x"}; /* l10n-ignore: zoom factor */\n')
        self.assertEqual(found, [])

    def test_every_area_is_zero(self):
        cfg = L10N.load_config(ROOT)
        findings = L10N.lint(ROOT, cfg)
        for area in cfg["areas"]:
            self.assertEqual(findings.get(area, []), [], area)

    def test_catalogs_complete(self):
        cfg = L10N.load_config(ROOT)
        for name in cfg["domains"]:
            errors, _messages, _entries = L10N.check_domain(ROOT, cfg, name)
            self.assertEqual(errors, [], name)


class RuntimePaths(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="l10n-gaps-", dir=scratch_parent())
        cls.folder = Path(cls.temp.name)
        L10N.compile_all(ROOT, cls.folder / "locale", L10N.load_config(ROOT))
        cls.binary = cls.folder / "gaps"
        includes = cls.folder / "include"
        shutil.copytree(ROOT / "sdk/sysroot-overlay/include/ciuki", includes / "ciuki")
        subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                        "-I", str(includes), "-I", str(ROOT / "src/kernel/include"),
                        str(ROOT / "tests/host/l10n/gaps_test.c"), str(ROOT / "apps/hwreport/report.c"),
                        "-o", str(cls.binary)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_strerror_without_catalog_is_english(self):
        env = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_LOCALE_DIR")}
        env.update(CIUKI_LOCALE_DIR=str(self.folder / "missing"), ASAN_OPTIONS="detect_leaks=0", LC_ALL="it_IT.UTF-8")
        out = subprocess.run([str(self.binary), "strerror"], check=True, capture_output=True, text=True, env=env).stdout
        self.assertIn("ENOENT=No such file or directory", out)

    def run_mode(self, mode, language):
        env = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_SETTINGS",
                                                               "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
        env.update(CIUKI_LOCALE_DIR=str(self.folder / "locale"), ASAN_OPTIONS="detect_leaks=0", LC_ALL=language)
        return subprocess.run([str(self.binary), mode], check=True, capture_output=True, text=True, env=env).stdout

    def test_strerror(self):
        it = self.run_mode("strerror", "it_IT.UTF-8")
        self.assertIn("ENOENT=Impossibile trovare il file o la cartella", it)
        self.assertIn("EACCES=Accesso negato", it)
        self.assertIn("ENOSPC=Spazio su disco insufficiente", it)
        self.assertIn("ETIMEDOUT=Tempo esaurito per l'operazione", it)
        en = self.run_mode("strerror", "C")
        self.assertIn("ENOENT=No such file or directory", en)
        # fx-q3stab: EAGAIN is a busy resource, not newlib's "No more processes".
        self.assertIn("EAGAIN=Resource temporarily unavailable", en)
        self.assertIn("EAGAIN=Risorsa temporaneamente non disponibile", it)
        self.assertNotIn("Impossibile", en)
        for text in (it, en):          # unknown numbers and zero fall back to the C library
            self.assertRegex(text, r"UNKNOWN=.+")
            self.assertRegex(text, r"ZERO=.+")

    def test_files_operation_errors(self):
        en=self.run_mode("files-errors","C")
        it=self.run_mode("files-errors","it_IT.UTF-8")
        for text in ("Access is denied", "read-only", "free disk space", "already exists",
                     "not valid", "too long", "invalid or unsupported", "service is unavailable", "Too many files", "folder=New Folder"):
            self.assertIn(text,en)
        for text in ("Accesso negato", "sola lettura", "Spazio libero", "Esiste già", "non valido",
                     "troppo lungo", "non supportato", "non è disponibile", "Troppi file", "folder=Nuova cartella"):
            self.assertIn(text,it)
        self.assertNotIn("I/O error",en)
        self.assertNotIn("I/O error",it)

    def test_scandisk_translated_for_the_user_and_english_for_the_log(self):
        out = self.run_mode("scandisk", "it_IT.UTF-8")
        user, log = out.split("---- english log\n")
        self.assertIn("ScanDisk ha trovato errori in questa unità e li ha corretti tutti.", user)
        self.assertIn("byte di spazio totale su disco", user)
        self.assertIn("frammenti di file persi", user)
        self.assertIn("salvati in", user)
        self.assertNotIn("bytes total disk space", user)
        self.assertIn("ScanDisk found errors on this drive and fixed them all.", log)
        self.assertIn("bytes total disk space", log)
        english = self.run_mode("scandisk", "C").split("---- english log\n")[0]
        self.assertEqual(english, log)

    def test_scandisk_header_and_catalog_agree(self):
        header = (ROOT / "src/kernel/include/ciuki/scandisk_text.h").read_text(encoding="utf-8")
        start = header.index("scandisk_report_text_tr(")
        end = header.index("scandisk_tr_identity")
        literals = set()
        for m in re.finditer(r'tr\(((?:"(?:[^"\\]|\\.)*"\s*)+)\)', header[start:end]):
            literals.add(L10N.c_unescape("".join(re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1)))))
        cfg = L10N.load_config(ROOT)
        messages, _usage = L10N.extract_domain(ROOT, cfg["domains"]["sysrecovery"])
        self.assertTrue(literals, "no translated literal found")
        self.assertEqual(literals - {m.msgid for m in messages}, set())

    def test_hardware_report_translated_keys_english(self):
        it = self.run_mode("hwreport", "it_IT.UTF-8")
        self.assertIn("Rapporto hardware di CiukiOS", it)
        self.assertIn("Sezioni: CPU e mappa della memoria", it)
        self.assertIn("Inventario delle periferiche non disponibile", it)
        self.assertIn("[CPU]", it)                 # section tags and record keys stay English
        self.assertIn("[SMBIOS]", it)
        en = self.run_mode("hwreport", "C")
        self.assertTrue(en.startswith("CiukiOS Hardware Report\nCIUKIREP.TXT\n\nSections: CPU and memory map"))
        self.assertIn("Device inventory unavailable", en)
        self.assertNotIn("Rapporto", en)


class DiskToolLabels(unittest.TestCase):
    def test_menu_translates_the_files_labels(self):
        shell = (ROOT / "apps/desktop/shell.c").read_text(encoding="utf-8")
        self.assertIn('D_("files",fm_disk_tools[k].label)', shell)
        cfg = L10N.load_config(ROOT)
        messages, _usage = L10N.extract_domain(ROOT, cfg["domains"]["files"])
        self.assertIn("Disk Defragmenter", {m.msgid for m in messages})


if __name__ == "__main__":
    unittest.main()

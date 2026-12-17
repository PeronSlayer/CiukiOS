"""fx-l10n: message catalogs, scripts/l10n.py, the runtime and the repository catalogs."""
# SPDX-License-Identifier: MIT
import gettext
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
SCRATCH = ROOT / "build/host"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


L10N = load("l10n_tool", ROOT / "scripts/l10n.py")
CONFIG = {"languages": {"it": {"name": "Italiano", "lcid": "0x0410", "plural_forms": "nplurals=2; plural=(n != 1);"}},
          "domains": {"demo": {"sources": ["apps/demo"], "catalog": "apps/demo/po", "area": "apps"}},
          "areas": {"apps": "test"}, "lint_exclude": []}
SOURCE = r'''#include "l10n.h"
static const char *const names[] = {N_("Open"), NC_("menu:file", "&Save")};
void f(int n, char *b) {
    label(_("&Open"));
    label(C_("menu:file", "&Close"));
    label(C_("menu:file", "E&xit"));
    printf(P_("%u file", "%u files", n), n);
    label(_("Adjacent " "literals"));
    label(_("Tab\there \"quoted\""));
    label("Unmarked English text");
    label("Ignored English text"); /* l10n-ignore */
    fprintf(stderr, "Log line for developers %d\n", n);
    if (!strcmp(b, "Some Value")) return;
    label("icon-name");
}
'''
TRANSLATIONS = {
    (None, "Open"): ["Apri"], ("menu:file", "&Save"): ["&Salva"], (None, "&Open"): ["&Apri"],
    ("menu:file", "&Close"): ["&Chiudi"], ("menu:file", "E&xit"): ["&Esci"],
    (None, "%u file"): ["%u file", "%u file"], (None, "Adjacent literals"): ["Letterali adiacenti"],
    (None, 'Tab\there "quoted"'): ['Tab\tqui "tra virgolette"'],
}


class Fixture:
    def __init__(self, folder: Path):
        self.root = folder
        (folder / "config").mkdir(parents=True)
        (folder / "config/l10n.json").write_text(json.dumps(CONFIG))
        src = folder / "apps/demo"
        src.mkdir(parents=True)
        (src / "l10n.h").write_text('#define CIUKI_TEXT_DOMAIN "demo"\n')
        (src / "main.c").write_text(SOURCE)

    def run(self, *args):
        out, err = io.StringIO(), io.StringIO()
        import contextlib
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = L10N.main(["--root", str(self.root), *args])
        return code, out.getvalue() + err.getvalue()

    @property
    def po(self):
        return self.root / "apps/demo/po/it.po"

    def translate(self, table=TRANSLATIONS):
        entries = L10N.parse_po(self.po.read_text())
        for e in entries:
            if e.key in table:
                e.strs = list(table[e.key])
        body = [e for e in entries if e.msgid or e.context is not None]
        self.po.write_text(L10N.format_po("demo", "it", CONFIG["languages"]["it"]["plural_forms"], body))


class ToolTests(unittest.TestCase):
    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix="l10n-", dir=SCRATCH)
        self.fx = Fixture(Path(self.temp.name))

    def tearDown(self):
        self.temp.cleanup()

    def test_extract_scans_markers(self):
        messages, usage = L10N.extract_domain(self.fx.root, CONFIG["domains"]["demo"])
        keys = [m.key for m in messages]
        self.assertEqual(keys, [(None, "Open"), ("menu:file", "&Save"), (None, "&Open"), ("menu:file", "&Close"),
                                ("menu:file", "E&xit"), (None, "%u file"), (None, "Adjacent literals"),
                                (None, 'Tab\there "quoted"')])
        self.assertEqual(messages[5].plural, "%u files")
        self.assertEqual(usage["apps/demo/main.c"], {"N_", "NC_", "_", "C_", "P_"})

    def test_check_requires_catalog_then_complete_translation(self):
        code, out = self.fx.run("check")
        self.assertEqual(code, 1)
        self.assertIn("no catalog", out)
        self.assertEqual(self.fx.run("extract")[0], 0)
        code, out = self.fx.run("check")
        self.assertEqual(code, 1)
        self.assertIn("missing translation of '&Open'", out)
        self.fx.translate()
        code, out = self.fx.run("check")
        self.assertEqual(code, 0, out)

    def checked_after(self, edit, expected):
        self.fx.run("extract")
        self.fx.translate()
        text = self.fx.po.read_text()
        self.fx.po.write_text(edit(text))
        code, out = self.fx.run("check")
        self.assertEqual(code, 1, out)
        self.assertIn(expected, out)

    def test_check_refuses_broken_format_specifiers(self):
        self.checked_after(lambda t: t.replace('msgstr[1] "%u file"', 'msgstr[1] "%s file"'), "format specifiers")

    def test_check_refuses_lost_accelerator(self):
        self.checked_after(lambda t: t.replace('msgstr "&Apri"', 'msgstr "Apri"'), "accelerator")

    def test_check_refuses_missing_italian_accents(self):
        for word, correct in L10N.ITALIAN_ACCENTS.items():
            with self.subTest(word=word):
                self.assertTrue(L10N.italian_accent_errors(word))
                self.assertTrue(L10N.italian_accent_errors(word.upper()))
                self.assertFalse(L10N.italian_accent_errors(correct))
        self.assertTrue(L10N.italian_accent_errors("Proprie&ta"))
        self.assertTrue(L10N.italian_accent_errors("E' pronto. e’ disponibile."))
        self.assertFalse(L10N.italian_accent_errors("È pronto e disponibile. Si usa da qui. "
                         "La connessione stabilita, l'unità e un'altra proprietà, un po' di più."))
        self.checked_after(lambda t: t.replace('msgstr "Apri"', 'msgstr "Proprieta"'), "Italian accent")

    def test_check_refuses_duplicate_accelerator_in_a_menu(self):
        self.checked_after(lambda t: t.replace('msgstr "&Esci"', 'msgstr "&Chiudi tutto"'), "access key 'c' twice in menu:file (Italian)")

    # fx-rtfm round 2: access keys unique in one menu, dialog or page, English and Italian, catalogue
    # contexts and menus built in code (docs/design/localization.md section 10).
    def access_keys(self, menu_c, table=None, **config):
        (self.fx.root / "apps/demo/menu.c").write_text(menu_c)
        (self.fx.root / "config/l10n.json").write_text(json.dumps(dict(CONFIG, **config)))
        self.fx.run("extract")
        merged = dict(TRANSLATIONS)
        merged.update(table or {})
        entries = L10N.parse_po(self.fx.po.read_text())
        for e in entries:
            if e.key in merged:
                e.strs = list(merged[e.key])
            elif e.msgid and not any(e.strs):
                e.strs = [e.msgid]                       # untranslated test labels keep the English keys
        body = [e for e in entries if e.msgid or e.context is not None]
        self.fx.po.write_text(L10N.format_po("demo", "it", CONFIG["languages"]["it"]["plural_forms"], body))
        return self.fx.run("check")

    def test_check_refuses_duplicate_access_key_in_english_and_italian(self):
        code, out = self.access_keys('#include "l10n.h"\nvoid g(void) { label(C_("menu:file", "&Copy")); }\n')
        self.assertEqual(code, 1, out)
        self.assertIn("access key 'c' twice in menu:file (English): ['&Close', '&Copy']", out)
        self.assertIn("access key 'c' twice in menu:file (Italian): ['&Chiudi', '&Copy']", out)
        code, out = self.access_keys('#include "l10n.h"\nvoid g(void) { label(C_("menu:file", "C&opy")); }\n',
                                     {("menu:file", "C&opy"): ["&Copia"]})
        self.assertEqual(code, 1, out)
        self.assertNotIn("(English)", out)
        self.assertIn("access key 'c' twice in menu:file (Italian): ['&Chiudi', '&Copia']", out)

    MENUS = r'''#include "l10n.h"
struct du_menu_item { const char *label; int id; unsigned key, modifiers, flags; };
static const struct du_menu_item edit[] = {{N_("Cu&t"), 1, 0, 0, 0}, {N_("Se&nd To..."), 2, 0, 0, 0}, {NULL, 0, 0, 0, 1}, {N_("&Paste"), 3, 0, 0, 0}};
void build(struct du_menu_item *out, int busy)
{
    out[0] = (struct du_menu_item){_("&Undo"), 1, 0, 0, 0};
    out[1] = (struct du_menu_item){busy ? _("&Stop") : _("&Start"), 2, 0, 0, 0};
    out[2] = (struct du_menu_item){_("&Update"), 3, 0, 0, 0};
}
static void popup_add(const char *label) { (void)label; }
void popup(int kind)
{
    if (kind) { popup_add(_("&Open")); popup_add(_("&Options")); return; }
    popup_add(_("&Open")); popup_add(_("&Rename"));
}
'''
    MENUS_IT = {(None, "Cu&t"): ["&Taglia"], (None, "Se&nd To..."): ["&Invia a..."], (None, "&Paste"): ["&Incolla"],
                (None, "&Undo"): ["&Annulla"], (None, "&Stop"): ["&Arresta"], (None, "&Start"): ["A&vvia"],
                (None, "&Update"): ["A&ggiorna"], (None, "&Options"): ["&Opzioni"], (None, "&Rename"): ["&Rinomina"]}

    def test_check_refuses_duplicate_access_key_in_menus_built_in_code(self):
        code, out = self.access_keys(self.MENUS, self.MENUS_IT)
        self.assertEqual(code, 1, out)
        self.assertIn("access key 'i' twice in apps/demo/menu.c:edit (Italian): ['&Incolla', '&Invia a...']", out)
        self.assertIn("access key 'u' twice in apps/demo/menu.c:build()/out (English): ['&Undo', '&Update']", out)
        self.assertIn("access key 'a' twice in apps/demo/menu.c:build()/out (Italian): ['&Annulla', '&Arresta']", out)
        self.assertNotIn("(English): ['&Start', '&Stop']", out)   # one element's alternatives never collide
        self.assertNotIn("popup()", out)                           # builders count only where config names them
        code, out = self.access_keys(self.MENUS, self.MENUS_IT, access_key_builders={"apps/demo/menu.c": ["popup_add"]})
        self.assertIn("access key 'o' twice in apps/demo/menu.c:popup()#0 (English): ['&Open', '&Options']", out)
        self.assertNotIn("popup()#1", out)                         # a return or else starts another popup

    def test_access_key_exclusions_are_reviewed_and_never_stale(self):
        fixed = self.MENUS.replace('_("&Update")', '_("U&pdate")')
        table = dict(self.MENUS_IT)
        table.update({(None, "Se&nd To..."): ["In&via a..."], (None, "&Stop"): ["A&rresta"], (None, "U&pdate"): ["A&ggiorna"]})
        builders = {"apps/demo/menu.c": ["popup_add"]}
        exclusive = [{"domain": "demo", "group": "apps/demo/menu.c:popup()#0", "labels": ["&Open", "&Options"],
                      "reason": "test: never shown together"}]
        code, out = self.access_keys(fixed, table, access_key_builders=builders, access_key_exclusive=exclusive)
        self.assertEqual(code, 0, out)
        exclusive.append({"domain": "demo", "group": "menu:file", "labels": ["&Close", "E&xit"], "reason": "stale"})
        code, out = self.access_keys(fixed, table, access_key_builders=builders, access_key_exclusive=exclusive)
        self.assertEqual(code, 1, out)
        self.assertIn("access_key_exclusive entry menu:file ['&Close', 'E&xit'] matches no duplicate", out)

    def test_check_refuses_unused_entry_and_fuzzy(self):
        self.checked_after(lambda t: t + '\nmsgid "Gone"\nmsgstr "Andato"\n', "unused entry 'Gone'")
        self.checked_after(lambda t: t.replace('msgid "Open"\n', '#, fuzzy\nmsgid "Open"\n', 1), "fuzzy")

    def test_check_refuses_lost_ellipsis_and_header(self):
        self.checked_after(lambda t: t.replace('nplurals=2', 'nplurals=3'), "Plural-Forms")

    def test_check_requires_domain_header_and_include(self):
        self.fx.run("extract"); self.fx.translate()
        (self.fx.root / "apps/demo/l10n.h").write_text('#define CIUKI_TEXT_DOMAIN "other"\n')
        code, out = self.fx.run("check")
        self.assertIn('must define CIUKI_TEXT_DOMAIN "demo"', out)
        (self.fx.root / "apps/demo/l10n.h").write_text('#define CIUKI_TEXT_DOMAIN "demo"\n')
        main = self.fx.root / "apps/demo/main.c"
        main.write_text(main.read_text().replace('#include "l10n.h"\n', ""))
        code, out = self.fx.run("check")
        self.assertIn('without #include "l10n.h"', out)
        (self.fx.root / "apps/demo/shared.h").write_text('static inline const char *t(void) { return _("Open"); }\n')
        code, out = self.fx.run("check")
        self.assertIn("headers must not expand", out)

    def test_extract_keeps_translations_and_removes_unused(self):
        self.fx.run("extract"); self.fx.translate()
        main = self.fx.root / "apps/demo/main.c"
        main.write_text(main.read_text().replace('_("Adjacent " "literals")', '_("New string")'))
        code, out = self.fx.run("extract")
        self.assertIn("removed: 'Adjacent literals'", out)
        entries = {e.key: e for e in L10N.parse_po(self.fx.po.read_text())}
        self.assertEqual(entries[(None, "&Open")].strs, ["&Apri"])
        self.assertEqual(entries[(None, "New string")].strs, [""])
        self.assertNotIn((None, "Adjacent literals"), entries)

    def test_compile_is_deterministic_and_gnu_compatible(self):
        self.fx.run("extract"); self.fx.translate()
        out1, out2 = self.fx.root / "o1", self.fx.root / "o2"
        L10N.compile_all(self.fx.root, out1)
        L10N.compile_all(self.fx.root, out2)
        mo = out1 / "it/LC_MESSAGES/demo.mo"
        self.assertEqual(mo.read_bytes(), (out2 / "it/LC_MESSAGES/demo.mo").read_bytes())
        self.assertEqual((out1 / "manifest.json").read_text(), (out2 / "manifest.json").read_text())
        t = gettext.GNUTranslations(io.BytesIO(mo.read_bytes()))
        self.assertEqual(t.gettext("&Open"), "&Apri")
        self.assertEqual(t.pgettext("menu:file", "&Close"), "&Chiudi")
        self.assertEqual(t.ngettext("%u file", "%u files", 2), "%u file")
        if shutil.which("msgunfmt"):
            text = subprocess.run(["msgunfmt", str(mo)], capture_output=True, text=True, check=True).stdout
            self.assertIn('msgstr "&Apri"', text)
        if shutil.which("msgfmt"):
            subprocess.run(["msgfmt", "-c", "--check-accelerators=&", "-o", os.devnull, str(self.fx.po)],
                           check=True, capture_output=True)

    def test_compile_refuses_incomplete_catalogs(self):
        self.fx.run("extract")
        with self.assertRaises(L10N.L10nError):
            L10N.compile_all(self.fx.root, self.fx.root / "o")

    def test_lint_reports_unmarked_user_text_only(self):
        findings = L10N.lint(self.fx.root, CONFIG)["apps"]
        texts = [value for _domain, _rel, _line, value in findings]
        self.assertEqual(texts, ["Unmarked English text"])
        self.assertEqual(findings[0][2], 10)
        code, out = self.fx.run("lint", "--max", "0")
        self.assertEqual(code, 1)
        self.assertIn("lint apps: 1 unmarked literal(s)", out)

    def test_po_round_trip(self):
        self.fx.run("extract"); self.fx.translate()
        text = self.fx.po.read_text()
        entries = [e for e in L10N.parse_po(text) if e.msgid or e.context is not None]
        self.assertEqual(L10N.format_po("demo", "it", CONFIG["languages"]["it"]["plural_forms"], entries), text)


class RuntimeTests(unittest.TestCase):
    def test_c_runtime(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="intl-", dir=SCRATCH) as temp:
            folder = Path(temp)
            E = L10N.Entry
            entries = [E(None, "&Open", None, ["&Apri"]), E("menu:file", "Close", None, ["Chiudi"]),
                       E("toolbar", "Close", None, ["Chiudi barra"]), E(None, "Accented", None, ["àèéìòù ÀÈÉÌÒÙ € «»"]),
                       E(None, "%u file", "%u files", ["%u file", "%u file"]),
                       E(None, "%u folder", "%u folders", ["%u cartella", "%u cartelle"]),
                       E("status", "%u item", "%u items", ["%u elemento", "%u elementi"]),
                       E(None, "Empty translation", None, [""])]
            header = L10N.header_text("test", "it", "nplurals=2; plural=(n != 1);")
            catalogs = folder / "locale/it/LC_MESSAGES"
            catalogs.mkdir(parents=True)
            good = L10N.mo_bytes(header, entries)
            (catalogs / "test.mo").write_bytes(good)
            (catalogs / "bad.mo").write_bytes(good[:40])
            unsorted = bytearray(good)                     # swap the first two non-header originals' records
            o = int.from_bytes(good[12:16], "little")
            unsorted[o + 8:o + 16], unsorted[o + 16:o + 24] = good[o + 16:o + 24], good[o + 8:o + 16]
            (catalogs / "unsorted.mo").write_bytes(bytes(unsorted))
            settings = folder / "desktop.cfg"
            settings.write_text("theme=Ciuki Blue\nui_language=it\n")
            binary = folder / "intl_test"
            env = {**os.environ, "ASAN_OPTIONS": "detect_leaks=0"}
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-pthread",
                            "-D_POSIX_C_SOURCE=200809L", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            str(ROOT / "tests/host/l10n/intl_test.c"), "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary), str(folder / "locale"), str(settings)], capture_output=True, text=True, env=env)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS fx-l10n intl runtime", result.stdout)

    def test_weak_runtime_links_once_from_several_units(self):
        """Two translation units including the runtime link into one program with one state."""
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="intl-weak-", dir=SCRATCH) as temp:
            folder = Path(temp)
            include = f'#define CIUKI_TEXT_DOMAIN "x"\n#include "{ROOT}/sdk/libciuki/intl_runtime.h"\n'
            (folder / "a.c").write_text(include + "int a(void) { return ciuki_intl_set_language(\"it\"); }\n")
            (folder / "b.c").write_text(include + "int a(void);\n#include <stdio.h>\nint main(void) { a(); printf(\"%s\\n\", ciuki_intl_language_code()); return 0; }\n")
            subprocess.run(["clang", "-std=c17", "-Wall", "-Wextra", "-Werror", str(folder / "a.c"), str(folder / "b.c"),
                            "-o", str(folder / "p")], check=True)
            self.assertEqual(subprocess.run([str(folder / "p")], capture_output=True, text=True).stdout.strip(), "it")


class SettingsTests(unittest.TestCase):
    def test_setup_writes_the_machine_language(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        units = ["apps/control/configuration.c", "apps/desktop/settings.c", "apps/desktop/theme.c", "sdk/libreg/registry.c",
                 "sdk/libreg/storage.c", "sdk/libreg/transport.c", "src/kernel/net/config.c", "src/kernel/lib/tzrule.c",
                 "tests/host/l10n/configuration_test.c"]
        with tempfile.TemporaryDirectory(prefix="l10n-config-", dir=SCRATCH) as temp:
            binary = Path(temp) / "config-test"
            env = {**os.environ, "ASAN_OPTIONS": "detect_leaks=0"}
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-pthread",
                            "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-DCIUKI_CONFIG_USER", "-fsanitize=address,undefined",
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "sdk/libsetup/include"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *(str(ROOT / u) for u in units), "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary), str(ROOT / "config/desktop-defaults.cfg")], capture_output=True, text=True, env=env)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS fx-l10n Setup configuration", result.stdout)

    def test_trial_image_language_option_merges_the_machine_default(self):
        tool = load("ciuki_language_setup", ROOT / "scripts/ciuki_language_setup.py")
        existing = "regional_locale=en_US\nregional_date=yyyy-MM-dd\ntheme=Ciuki Blue\nkeyboard=us\nui_language=en\n"
        merged = tool.merge(existing, tool.values_for("it", "auto"))
        self.assertEqual(merged, "regional_locale=it_IT\nregional_date=yyyy-MM-dd\ntheme=Ciuki Blue\nkeyboard=it\nui_language=it\n")
        self.assertEqual(tool.merge("", tool.values_for("it", "keep")), "regional_locale=it_IT\nui_language=it\n")
        self.assertNotIn("ui_language", tool.merge(merged, tool.values_for("en", "keep")))
        # English UI on an Italian machine must not force a UTC initial zone.
        english_italy = tool.merge(merged, tool.values_for("en", "keep", "it_IT"))
        self.assertIn("regional_locale=it_IT\n", english_italy)
        self.assertNotIn("ui_language", english_italy)
        self.assertIn("keyboard=it\n", english_italy)
        self.assertEqual(tool.merge(english_italy, tool.values_for("en", "keep", "keep")), english_italy)
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="l10n-stage-", dir=SCRATCH) as temp:
            out = io.StringIO()
            import contextlib
            with contextlib.redirect_stdout(out):
                self.assertEqual(tool.main(["--stage", temp, "--language", "it"]), 0)
            text = (Path(temp) / "System/Settings/desktop.cfg").read_text()
            self.assertEqual(text, "regional_locale=it_IT\nui_language=it\nkeyboard=it\n")
            with contextlib.redirect_stdout(out):
                self.assertEqual(tool.main(["--stage", temp, "--language", "en", "--region", "it_IT", "--keyboard", "keep"]), 0)
            text = (Path(temp) / "System/Settings/desktop.cfg").read_text()
            self.assertEqual(text, "regional_locale=it_IT\nkeyboard=it\n")
            with self.assertRaises(SystemExit):
                tool.write_image(ROOT / "build/f0/ciukios.img", {})

    def test_win32_ui_language_reads_the_same_settings(self):
        regional = (ROOT / "sdk/win32/kernel32/regional_io.h").read_text()
        locale = (ROOT / "sdk/win32/kernel32/locale.c").read_text()
        modules = (ROOT / "sdk/win32/kernel32/modules.c").read_text()
        self.assertIn("cim_cfg_language", regional)
        self.assertIn("\\\\Settings\\\\desktop.cfg", regional)
        self.assertIn("GetUserDefaultUILanguage(void) { return k32_ui_language(0) ? IT : US; }", locale)
        self.assertIn("GetSystemDefaultUILanguage(void) { return k32_ui_language(1) ? IT : US; }", locale)
        self.assertNotIn("0x409, 1);", modules.split("FindResourceW")[1].split("}")[0])


class RepositoryTests(unittest.TestCase):
    def test_repository_catalogs_pass_the_build_check(self):
        result = subprocess.run(["python3", str(ROOT / "scripts/l10n.py"), "check"], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_setup_translates_every_libdisk_refusal_reason(self):
        """fx-vmpolish round 2: Setup shows libdisk's refusal reason (English)
        in the chosen language; the catalog must carry each text that
        disk_refusal_text can return, and the generic line for no reason."""
        body = (ROOT / "sdk/libdisk/disk.c").read_text()
        body = body.split("const char *disk_refusal_text", 1)[1].split("\n}\n", 1)[0]
        reasons = re.findall(r'case DISK_[A-Z_0-9]+: return "([^"]+)";', body)
        reasons = [r for r in reasons if r != "installable"]
        self.assertEqual(len(reasons), 9, reasons)
        po = {e.msgid: e.strs[0] for e in L10N.parse_po((ROOT / "apps/setup/po/it.po").read_text())}
        for text in reasons + ["Setup cannot install on this disk.", "Setup cannot install on this disk: %s."]:
            self.assertTrue(po.get(text), text)
            self.assertNotEqual(po[text], text)

    def test_every_domain_header_matches_config(self):
        cfg = L10N.load_config(ROOT)
        for name, spec in cfg["domains"].items():
            header = ROOT / spec["sources"][0] / "l10n.h"
            if header.exists():
                self.assertEqual(L10N.domain_text_domain(ROOT, spec), name)
            self.assertTrue((ROOT / spec["sources"][0]).is_dir(), name)

    def test_translations_use_only_desktop_font_glyphs(self):
        """Every translated character is in the compiled UI faces (font_codes.h):
        à è é ì ò ù and the other Latin-1 letters, € and typographic quotes."""
        codes = (ROOT / "apps/desktop/font_codes.h").read_text()
        extra = {int(x, 16) for x in re.findall(r"0x([0-9a-f]{4})", codes.split("desk_font_extra_codes[]")[1].split("};")[0])}
        covered = set(range(0x20, 0x7f)) | set(range(0xa0, 0x100)) | extra
        fonts = (ROOT / "apps/desktop/ui_fonts.h").read_text()
        self.assertEqual(int(re.search(r"#define DESK_FONT_CODES (\d+)", fonts).group(1)), 191 + len(extra))
        for ch in "àèéìòùÀÈÉÌÒÙ€’«»":
            self.assertIn(ord(ch), covered, ch)
        cfg = L10N.load_config(ROOT)
        for name, spec in cfg["domains"].items():
            po = ROOT / spec["catalog"] / "it.po"
            if not po.exists():
                continue
            for e in L10N.parse_po(po.read_text()):
                for s in e.strs:
                    # \r: Win32 MessageBox CR LF (Phone Dialer); \x01: Setup's heading
                    # markup (apps/setup), a control byte that is never drawn.
                    bad = sorted({c for c in s if ord(c) not in covered and c not in "\n\t\r\x01"})
                    self.assertFalse(bad, f"{po}: {e.msgid!r} uses glyphs outside the UI fonts: {bad}")

    def test_italian_plural_rule_matches_cldr(self):
        cfg = L10N.load_config(ROOT)
        self.assertEqual(cfg["languages"]["it"]["plural_forms"], "nplurals=2; plural=(n != 1);")

    def test_locale_folder_is_in_the_system_identity_and_update_set(self):
        image = (ROOT / "scripts/build_image.py").read_text()
        self.assertIn('"/system/locale/"', image.split("SFC_INCLUDE =")[1].split("IMAGE_BYTES")[0])
        self.assertIn("l10n_payloads", image)
        make = load("make_update_l10n", ROOT / "scripts/make_update.py")
        # The whole tuple: the baseline grows at its tail (dos bases, soundfonts), so a
        # fixed slice from the end silently stops covering the locale entry.
        self.assertIn("/system/locale/", make.INCLUDE)

    def test_check_runs_in_the_canonical_build(self):
        makefile = (ROOT / "Makefile").read_text()
        self.assertRegex(makefile, r"build-full: l10n-check")
        self.assertIn("scripts/l10n.py check", makefile)


if __name__ == "__main__":
    unittest.main()

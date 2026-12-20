"""fx-l10n lane apps: the applications draw their menus and dialogs in Italian from the
compiled catalogs, English stays pixel-identical with no catalog, every user-visible
literal of the lane's directories is marked, and the Phone Dialer's built-in Italian
table (a freestanding Win32 program without the intl runtime) matches the catalog.

CIUKI_L10N_SHOTS=<dir> keeps PNG review copies (build/codex/fx-l10n/apps).
CIUKI_L10N_WRITE_DIALER=1 regenerates the dialer table from apps/accessories/po/it.po."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent / "apps"
# The lane's directories (docs/directives/fx-l10n.md lane 4); hwreport belongs to the control lane.
DOMAINS = ("files", "ciuknote", "wordpad", "paint", "accessories", "mplayer", "music", "games", "terminal", "ciukide",
           "update", "dosbox", "serial", "gfxdemo", "demo", "sshshell", "mail")


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


L10N = load("apps_l10n_tool", ROOT / "scripts/l10n.py")
ICONS = load("apps_l10n_icons", ROOT / "tests/host/desktop/icon_assets.py")
SAN = ["-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
BASE_FLAGS = ["-O1", "-g", "-Wall", "-Wextra", "-Werror", *SAN]


def frames(folder: Path):
    """name -> (width, height, bytes) of every .xrgb in folder (size from .size or the app default)."""
    out = {}
    for p in sorted(folder.glob("*.xrgb")):
        size = p.with_suffix(".size")
        w, h = map(int, size.read_text().split()) if size.exists() else (640, 440)
        out[p.stem.split("-", 1)[1] if p.stem.startswith("s-") else p.stem] = (w, h, p.read_bytes())
    return out


class AppsItalianRenders(unittest.TestCase):
    """One compile per application; three runs: English (LC_ALL=C), Italian requested without
    catalogs (English fallback) and Italian with the compiled catalogs."""

    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="l10n-apps-", dir=parent)
        cls.folder = Path(cls.temp.name)
        L10N.compile_all(ROOT, cls.folder / "locale")
        base = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_SETTINGS",
                                                                 "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
        base.update(TMPDIR=cls.temp.name, ASAN_OPTIONS="detect_leaks=0")
        cls.base = base
        cls.languages = {
            "en": {"LC_ALL": "C"},
            "en-no-catalog": {"LC_MESSAGES": "it_IT", "CIUKI_LOCALE_DIR": str(cls.folder / "missing")},
            "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": str(cls.folder / "locale")},
        }

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def cc(self, *args):
        subprocess.run(["nice", "-n", "19", "clang", *args], check=True, env=self.base)

    def run_languages(self, name, command):
        """command(language folder) -> argv; returns {language: frames}."""
        result = {}
        for language, extra in self.languages.items():
            out = self.folder / f"{name}-{language}"
            out.mkdir()
            r = subprocess.run(command(out), env={**self.base, **extra}, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, f"{name} {language}: {r.stdout[-2000:]}{r.stderr[-2000:]}")
            result[language] = frames(out)
            self.assertTrue(result[language], f"{name} {language}: no frames")
        return result

    def check(self, name, result, must_differ):
        en, fallback, it = result["en"], result["en-no-catalog"], result["it"]
        self.assertEqual(sorted(en), sorted(it))
        for frame in en:
            self.assertEqual(hashlib.sha256(en[frame][2]).hexdigest(), hashlib.sha256(fallback[frame][2]).hexdigest(),
                             f"{name} {frame}: English must not change without a catalog")
        for frame in must_differ:
            self.assertNotEqual(en[frame][2], it[frame][2], f"{name} {frame}: not drawn in Italian")
        shots = os.environ.get("CIUKI_L10N_SHOTS")
        if shots:
            from PIL import Image
            Path(shots).mkdir(parents=True, exist_ok=True)
            for language in ("en", "it"):
                for frame, (w, h, data) in result[language].items():
                    Image.frombytes("RGB", (w, h), data, "raw", "BGRX").save(Path(shots) / f"{name}-{frame}-{language}.png")

    def test_ciuknote(self):
        t = load("l10n_ciuknote", ROOT / "tests/host/desktop/test_ciuknote.py")
        binary = self.folder / "ciuknote"
        self.cc(*t.FLAGS, *t.INCLUDES, "-I", str(ROOT / "tests/host/desktop"), *ICONS.defines(),
                *(str(ROOT / s) for s in t.APP if not s.endswith("ciuknote_test.c")), str(HERE / "ciuknote_capture.c"), "-o", str(binary))
        result = self.run_languages("ciuknote", lambda out: [str(binary), str(out / "s")])
        self.check("ciuknote", result, ("main", "menu-file", "menu-edit", "replace-bar", "prompt-changes"))

    def test_wordpad(self):
        t = load("l10n_wordpad", ROOT / "tests/host/desktop/test_wordpad.py")
        binary = self.folder / "wordpad"
        sources = [*t.CORE, *t.IMPORT, "apps/wordpad/app.c", "apps/wordpad/image.c", "apps/libdeskui/metafile.c", "apps/ciuknote/doc.c",
                   *t.TOOLKIT, *t.CLIPBOARD, "apps/libprint/print.c", "tests/host/desktop/print_spawn_stub.c", "apps/libprint/render.c"]
        self.cc(*t.FLAGS[1:], *t.INCLUDES, "-I", str(ROOT / "tests/host/desktop"), *ICONS.defines(), "-DWP_UNDO_BYTES=(1u<<20)",
                *(str(ROOT / s) for s in sources), str(HERE / "wordpad_capture.c"), "-lm", "-pthread", "-o", str(binary))
        self.base["WORDPAD_FIXTURES"] = str(self.folder)
        result = self.run_languages("wordpad", lambda out: [str(binary), str(out / "s")])
        self.check("wordpad", result, ("menu-file", "menu-edit", "menu-format", "paragraph", "pagesetup", "find", "open-error"))

    def test_paint(self):
        t = load("l10n_paint", ROOT / "tests/host/desktop/test_paint.py")
        binary = self.folder / "paint"
        sources = [*(f"apps/libdeskui/{s}.c" for s in t.TOOLKIT), "apps/desktop/compositor.c", "apps/desktop/theme.c", "apps/paint/paint.c",
                   "apps/paint/io.c", "apps/paint/stb.c", "apps/paint/xform.c", "apps/desktop/protocol.c", "apps/libdeskui/clipboard.c",
                   "apps/libdeskui/clipstore.c"]
        self.cc("-std=c11", *BASE_FLAGS, "-D_POSIX_C_SOURCE=200809L", "-DCIUKI_SYSTEM_CLIPBOARD=1", "-I", str(ROOT / "src/kernel/include"),
                "-I", str(ROOT / "tests/host/desktop"), *ICONS.defines(), *(str(ROOT / s) for s in sources), str(HERE / "paint_capture.c"),
                "-lm", "-o", str(binary))
        result = self.run_languages("paint", lambda out: [str(binary), str(out)])
        self.check("paint", result, ("menu-image", "attributes"))

    def test_calculator(self):
        t = load("l10n_accessories", ROOT / "tests/host/desktop/test_accessories.py")
        binary = self.folder / "calc"
        self.cc(*t.FLAGS[1:], *ICONS.defines(), *t.INCLUDES, "-I", str(ROOT / "tests/host/desktop"),
                *(str(ROOT / s) for s in [*t.TESTS["calc"], *t.TOOLKIT, "apps/accessories/acc.c"]), str(HERE / "calc_capture.c"),
                "-lm", "-o", str(binary))
        result = self.run_languages("calc", lambda out: [str(binary), str(out)])
        self.check("calc", result, ("standard", "menu-view", "scientific"))

    def test_minesweeper(self):
        t = load("l10n_games", ROOT / "tests/host/desktop/test_games.py")
        binary = self.folder / "mines"
        self.cc(*t.FLAGS[1:], *ICONS.defines(), *t.INCLUDES, "-I", str(ROOT / "tests/host/desktop"),
                *(str(ROOT / s) for s in [*t.TESTS["mines"], *t.TOOLKIT, "apps/accessories/acc.c"]), str(HERE / "mines_capture.c"),
                "-lm", "-o", str(binary))
        result = self.run_languages("mines", lambda out: [str(binary), str(out)])
        self.check("mines", result, ("menu-game", "best-times"))

    def test_files_subtree_report(self):
        binary = self.folder / "files-subtree-report"
        self.cc("-std=c17", *BASE_FLAGS, "-D_POSIX_C_SOURCE=200809L",
                "-I", str(ROOT / "src/kernel/include"),
                str(ROOT / "tests/host/l10n/files_subtree_report.c"),
                str(ROOT / "apps/files/model.c"), "-o", str(binary))
        for language, extra in self.languages.items():
            with self.subTest(language=language):
                r = subprocess.run([str(binary), "it" if language == "it" else "en"],
                                   env={**self.base, **extra}, capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn("PASS fx-isofollow transfer report", r.stdout)

    def test_files(self):
        include = self.folder / "files-include/ciuki"
        include.mkdir(parents=True)
        for h in ("channel.h", "surface.h"):
            shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / h, include / h)
        toolkit = load("l10n_deskui", ROOT / "tests/host/desktop/test_deskui.py").TOOLKIT
        sources = [*toolkit, "apps/desktop/client.c", "apps/desktop/protocol.c", "apps/desktop/input.c", "apps/desktop/shell.c",
                   "apps/desktop/autoplay.c", "apps/desktop/autoplay_content.c", "apps/desktop/folder.c", "apps/files/transfer.c",
                   "apps/desktop/settings.c", "apps/desktop/power_policy.c", "apps/desktop/wallpaper.c", "apps/desktop/keymap.c",
                   "apps/files/app.c", "apps/files/model.c", "tests/host/desktop/fake_vfs.c", "tests/host/desktop/resize_transport.c",
                   "tests/host/desktop/resize_client.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c"]
        objects = []
        for i, source in enumerate([*(ROOT / s for s in sources), HERE / "files_capture.c"]):
            obj = self.folder / f"files-{i}.o"
            posix = [] if source.name == "client.c" and source.parent.name == "desktop" else ["-D_POSIX_C_SOURCE=200809L"]
            self.cc("-std=c17", *BASE_FLAGS, *posix, "-I", str(ROOT / "src/kernel/include"), "-I", str(include.parent),
                    "-I", str(ROOT / "tests/host/desktop"), *ICONS.defines(), "-c", str(source), "-o", str(obj))
            objects.append(str(obj))
        binary = self.folder / "files"
        self.cc(*SAN, *objects, "-o", str(binary))
        portrait = self.folder / "portrait.xrgb"
        portrait.write_bytes(load("l10n_portrait", ROOT / "apps/desktop/convert_portrait.py").convert(ROOT / "assets/brand/ciuki-logo.png"))
        result = {}
        for language, extra in self.languages.items():
            out = self.folder / f"files-{language}"
            out.mkdir()
            for frame, path, menu in (("computer", "", "-1"), ("system-menu-view", "/system", "2")):
                r = subprocess.run([str(binary), str(portrait), str(out / f"{frame}.xrgb"), path, menu],
                                   env={**self.base, **extra}, capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-2000:])
                (out / f"{frame}.size").write_text("1024 768\n")
            result[language] = frames(out)
        self.check("files", result, ("computer", "system-menu-view"))


class AppsMarking(unittest.TestCase):
    def test_lane_directories_have_no_unmarked_literals(self):
        """Fails on the code before fx-l10n (3163 unmarked literals in the apps area)."""
        cfg = L10N.load_config(ROOT)
        exclude = set(cfg.get("lint_exclude", []))
        findings = []
        for name in DOMAINS:
            self.assertIn(name, cfg["domains"], name)
            for path in L10N.domain_files(ROOT, cfg["domains"][name]):
                if path.suffix in (".c", ".inc", ".h") and path.relative_to(ROOT).as_posix() not in exclude:
                    findings += L10N.lint_file(path, ROOT)
        self.assertEqual(findings, [])

    def test_lane_catalogs_are_complete(self):
        cfg = L10N.load_config(ROOT)
        for name in DOMAINS:
            errors, messages, entries = L10N.check_domain(ROOT, cfg, name)
            self.assertEqual(errors, [], name)
            self.assertTrue(messages, f"{name}: nothing marked")

    def test_menus_have_italian_names(self):
        """The Windows Italian menu names of the glossary (docs/design/localization.md 7.2)."""
        cfg = L10N.load_config(ROOT)
        want = {"&File": "&File", "&Edit": "&Modifica", "&View": "&Visualizza", "&Help": "&?", "F&ormat": "F&ormato",
                "&Insert": "&Inserisci", "Cu&t": "&Taglia", "&Copy": "&Copia", "&Paste": "I&ncolla"}
        seen = 0
        for name in DOMAINS:
            catalog = ROOT / cfg["domains"][name]["catalog"] / "it.po"
            for e in L10N.parse_po(catalog.read_text(encoding="utf-8"), str(catalog)):
                if e.context and (e.context.endswith("-bar") or e.context == "menu:bar") and e.msgid in want:
                    self.assertEqual(e.strs[0].replace("&", ""), want[e.msgid].replace("&", ""), f"{name} {e.context} {e.msgid}")
                    seen += 1
        self.assertGreater(seen, 20)


# ---- Phone Dialer: DIALER.EXE is freestanding Win32 (no libc, no intl runtime) and carries its own table.
DIALER = ROOT / "apps/accessories/dialer.c"
BEGIN = "/* BEGIN generated dialer table (tests/host/l10n/test_apps.py, CIUKI_L10N_WRITE_DIALER=1) */"
END = "/* END generated dialer table */"
LITERAL = r'"(?:[^"\\]|\\.)*"'


def dialer_table(text: str) -> str:
    head = text.split(BEGIN)[0]
    ids = {}
    for m in re.finditer(r'\bNC_\((' + LITERAL + r'),\s*(' + LITERAL + r')\)', head):
        ids[(L10N.c_unescape(m.group(1)[1:-1]), L10N.c_unescape(m.group(2)[1:-1]))] = 1
    for m in re.finditer(r'(?<![A-Za-z0-9_])N_\(((?:\s*' + LITERAL + r')+)\)', head):
        ids[(None, "".join(L10N.c_unescape(x[1:-1]) for x in re.findall(LITERAL, m.group(1))))] = 1
    catalog = ROOT / "apps/accessories/po/it.po"
    po = {e.key: e.strs[0] for e in L10N.parse_po(catalog.read_text(encoding="utf-8"), str(catalog)) if e.msgid and e.plural is None}
    table = {}
    for key in ids:
        italian = po.get(key)
        if not italian:
            raise AssertionError(f"dialer: no Italian for {key!r}")
        if table.get(key[1], italian) != italian:
            raise AssertionError(f"dialer: context-dependent translation of {key[1]!r} (dtr() ignores contexts)")
        table[key[1]] = italian

    def c(s):
        out = []
        for ch in s.encode("cp1252"):
            out.append({0x5c: "\\\\", 0x22: '\\"', 0x0a: "\\n", 0x0d: "\\r"}.get(ch) or (chr(ch) if 0x20 <= ch < 0x7f else "\\%03o" % ch))
        return '"' + "".join(out) + '"'
    rows = [f"    {{{c(en)}, {c(it)}}},  /* l10n-ignore */" for en, it in sorted(table.items(), key=lambda kv: kv[0].encode("utf-8"))]
    return "\n".join([BEGIN, "static const struct dialer_tr dialer_it[] = {", *rows, "};"])


class DialerTable(unittest.TestCase):
    def test_dialer_table_matches_the_catalog(self):
        text = DIALER.read_text(encoding="utf-8")
        self.assertIn(BEGIN, text)
        start = text.index(BEGIN)
        end = text.index("};", start) + 2
        expected = dialer_table(text)
        if os.environ.get("CIUKI_L10N_WRITE_DIALER") == "1" and text[start:end] != expected:
            DIALER.write_text(text[:start] + expected + text[end:], encoding="utf-8")
            text = DIALER.read_text(encoding="utf-8")
        self.assertEqual(text[start:end], expected, "run with CIUKI_L10N_WRITE_DIALER=1 after editing the accessories catalog")
        self.assertIn(END, text[end:])


if __name__ == "__main__":
    unittest.main()

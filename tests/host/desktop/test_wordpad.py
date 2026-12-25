"""G28 WordPad host tests: document model, RTF and text files, layout and pagination, the application against a fake
file system with fixed-advance fonts (pinned frames), the real Liberation faces through libfont, and the registration of
the program in the build, the image, the launcher catalogue and the shell. Scratch lives under build/host."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
import importlib.util as _review_util  # optional PNG review copies (frame_review.py, any import mode)
_review_spec = _review_util.spec_from_file_location("frame_review", __file__.rsplit("/", 1)[0] + "/frame_review.py")
_review = _review_util.module_from_spec(_review_spec); _review_spec.loader.exec_module(_review)
capture = _review.capture

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]

PIN = "PIN-FROM-FIRST-RUN"
# Frames of the application test (640x440 XRGB, fixed-advance fonts: bars instead of glyphs), produced by the
# production renderer. wp-formatted, wp-font-dialog and wp-preview-1 were reviewed as screenshots on 2026-10-24 (G28). G28b changed
# the ruler (units, tab stops, right marker) and the preview bar (a Print button): wp-font-dialog, wp-find, wp-paragraphs,
# wp-ruler-bullet and wp-preview-1 were reviewed again as screenshots (CIUKI_FONT_REVIEW=<folder> writes PNG copies), as were the new
# frames justified, options-dialog, ruler-units, nowrap-hscroll, ruler-drag, pictures, pictures-frame, insert-object, word-opened
# and word-picture; context, empty, formatted, opened and replace-bar differ from G28's only by the ruler and are pinned without a
# new review. wp-font-dialog was re-pinned after G16b added the Font Script combo (reviewed as a screenshot 2026-10-24).
# fx-deskdebt re-pinned every frame but preview-1 after fx-icons (4358d62b5) mapped program:clock, the Date/Time toolbar
# button, to the Haiku clock (reviewed as a zoomed old/new comparison 2026-10-27; no other pixel changed).
# fx-triui: links and object-link follow 6a8a098d0: the EMF SYSTEM_FONT is bold.
# Reviewed old/new captures; only the embedded A at (25,102)..(32,112) changes.
# A change here is a visible change of WordPad or libdeskui; none of these is guest evidence.
# fx-w98audit: the replace bar reads "Re&place with:" (unique access key P), reviewed.
# fx-w98audit round 2: Match case and Match whole word ("Whole w&ord") are real check boxes on the find bar; wp-find and wp-replace-bar re-pinned after review.
APP_SCREENS = {
    'wp-media-object.xrgb': '5d35dc63da3c5480a01e662b90716c5e6f88f35428114e30dacf680925c968ba',
    'wp-links.xrgb': 'f0c1c0f2183d986efcd2b0ccf54579504fad224914acda5c419b420299ef3994',  # fx-bc-ax8 Edit > Links, reviewed as a screenshot 2026-11-11
    'wp-context.xrgb': '580b907ea02be36ac5e8de0dfefe11a815a812a2f966d6c1f458770972f45465',
    'wp-empty.xrgb': 'fdce3bee93d4f53fbab66c84826e5b97a8ae2a7b3af5cc6e7acdd9ef90daf486',
    'wp-find.xrgb': '139434c31bbebaa07dcbefe5a094a8d062b5a4c47665d84009714bbd7d9fd3b1',
    'wp-font-dialog.xrgb': 'e89e3bff212c48341cf7d63d141b16d440ee76720201a7385d9c2f004e1e4894',
    'wp-formatted.xrgb': 'e33ff25ce1281954a6abb55dfa261fc88ece39b4f0855736652d2f71867c8e1f',
    'wp-insert-object.xrgb': '5e955258a575cc9891972de90ec237eb5791f271de93ea5c1dda1a656914fa53',
    'wp-justified.xrgb': 'e2687a09b93d702efa9ca6316fcd4ff70ff1fd49c2ef11cfb1cd7b10c9f13647',
    'wp-nowrap-hscroll.xrgb': '1cc1efb16fa91e23eae9f3f04be99f3cd2f0596666646c0fca24ee4f4c552d6a',
    'wp-opened.xrgb': '9fb4e1acaf42647b6adb8d56f6c397393c285c60c87fed06ac7ae138e0654bbc',
    'wp-options-dialog.xrgb': 'f92569d1d267eb050d0aad76c5fda9949e50f549461a1572f411a2e974505dcf',
    'wp-paragraphs.xrgb': '5b91037b3b711edb4ef8544f373af34f9f9e1c445d7e4364b11806889580816c',
    'wp-pictures-frame.xrgb': 'efa00753eaa370624faa8dc3a2de7688531cb7fd4bd011b969e502f10e48890d',
    'wp-pictures.xrgb': '0d81ec29be7abfc8eef2637076ab91f3dece54b7d7f3feaabd5920163cf4ae1d',
    'wp-registered-object.xrgb': 'd191bfcd4a27190a67c192a8efc3e62b00e1a7c8dcaa601ece9a9249bfd1a3de',
    'wp-docked-bars.xrgb': '400004cf241f47862949c4e7954ed9eed3cb5c308bf696ef084c31e9afc16461',  # fx-bc-ax8: format bar at the bottom (it never docks at a side), reviewed 2026-11-11
    'wp-floating-bars.xrgb': '2016feaf74bf0604e801a603d875274766b5938cf3e2d5199c2f2eee9a4bc4dc',  # fx-bc-ax8 floating Toolbar and Format Bar, reviewed as a screenshot 2026-11-11
    'wp-insert-ole-object.xrgb': 'f02e149a3e57039601652435ee8d250b59f32c78c0adfac242ae358a923b4277',
    'wp-tabs-alignment.xrgb': 'f5da80f04f4a4de9eed11a7e441b2f9d9aea41c0b84dcf04eb2ddbec20432a28',
    'wp-preview-1.xrgb': '8f7b08096501d7feb445019f4357a6be24ff8dafb3579b44dbcf4000c87dc184',
    'wp-send-failed.xrgb': '99f96bf1990a0d49779ff0d5008ec0be06ceff33173e7cb7f20982e966026ea7',  # fx-gap61 G3 round 2, reviewed as a screenshot 2026-11-19
    'wp-paste-special.xrgb': 'c5360c98cefe5f37435c20fa280b1001b2f0520e0e153ac31f8c14cff7f1f59d',  # fx-gap61 axr3 (Paste / Paste Link radios), reviewed as a screenshot 2026-11-19
    'wp-object-properties.xrgb': 'a4cb46c10f2643745e84ce2357e30dd4a4cc00f142e890d0d3911036677e2c78',  # fx-gap61 G3 round 2, reviewed as a screenshot 2026-11-19
    'wp-object-view.xrgb': 'c283085eeb190b218fe310fa57783d769428dd3876c1fe3c834c75e041cf6e2d',  # fx-gap61 G3 round 2, reviewed as a screenshot 2026-11-19
    'wp-paste-link.xrgb': 'e790fe48d275e1d7c3d8d4c4b1fc3cbc1f31f911bed7973a56707cb204f6e4e2',  # fx-gap61 axr3, reviewed as a screenshot 2026-11-19
    'wp-object-link.xrgb': '7a33a0a9cbc35e1344a270ea1b648bbcd066206d282a0144c78a992519d66fef',  # fx-gap61 G3 round 2, reviewed as a screenshot 2026-11-19
    'wp-replace-bar.xrgb': 'd8021899eaa2413129f59f131827bf324a5fd0cc3c249e4c331b264ca8e02109',
    'wp-ruler-bullet.xrgb': '179484ec54f9fae48c9417b93360c9c2badbc1a91d114227cfec2b773e9a1cb8',
    'wp-ruler-drag.xrgb': 'c37b34c1e74d99b140587ed299e9a5a6068f9a989eb197be7aede9a2cf33f554',
    'wp-ruler-units.xrgb': 'd9dd785536c5a30d284ce6dc1bbe76eec237a99fb11b0af5d6bd6d0c11bd6ae5',
    'wp-word-opened.xrgb': '3863ebec5fb4dbb701775ba16be88aba20a136ee51d471a2f17741a3811c9f21',
    'wp-word-picture.xrgb': '69d253c9f95a2f1472bf9c9463b3a7e2d05ae0c132f2dc078a9fc5148dd47db6',
}
FLAGS = ["-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
INCLUDES = ["-I", str(ROOT / "apps/wordpad"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"),
            "-I", str(ROOT / "src/kernel/include")]
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c", "apps/libdeskui/menu.c",
           "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c", "apps/libdeskui/textarea.c", "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c",
           "apps/desktop/compositor.c", "apps/desktop/theme.c", "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]
CORE = ["apps/wordpad/rich.c", "apps/wordpad/rtf.c", "apps/wordpad/layout.c", "apps/wordpad/objects.c"]
IMPORT = ["apps/wordpad/ole.c", "apps/wordpad/msword.c", "apps/wordpad/write.c", "apps/wordpad/export.c", "apps/wordpad/links.c", "apps/wordpad/linksrc.c"]
CLIPBOARD = ["apps/libdeskui/mediaobj.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "apps/desktop/protocol.c"]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


ICONS = load("wordpad_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")


class WordpadTests(unittest.TestCase):
    def scratch(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        return tempfile.TemporaryDirectory(prefix="wordpad-", dir=parent)

    def compile(self, folder, name, sources, extra=(), libs=()):
        binary = folder / name
        env = dict(os.environ, TMPDIR=str(folder))
        subprocess.run(["clang", *FLAGS, *INCLUDES, *ICONS.defines(), *extra, *(str(ROOT / s) for s in sources), *libs, "-lm", "-pthread", "-o", str(binary)],
                       check=True, env=env)
        return binary

    def run_binary(self, folder, binary, *args, **extra):
        env = dict(os.environ, TMPDIR=str(folder), ASAN_OPTIONS="detect_leaks=1", **extra)
        result = subprocess.run([str(binary), *args], env=env, capture_output=True, text=True, timeout=900)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_model_rtf_text_and_layout(self):
        with self.scratch() as temp:
            folder = Path(temp)
            binary = self.compile(folder, "model", [*CORE, "tests/host/desktop/wordpad_model_test.c"])
            self.assertIn("PASS wordpad model", self.run_binary(folder, binary))

    def test_link_source_reader(self):
        """fx-gap61 axr3: the OLE Link Source stream (File moniker, MS-OSHARED 2.3.7.8) read for Paste Link."""
        with self.scratch() as temp:
            folder = Path(temp)
            binary = self.compile(folder, "linksrc", ["apps/wordpad/linksrc.c", "tests/host/desktop/wordpad_linksrc_test.c"])
            self.assertIn("PASS wordpad Link Source reader", self.run_binary(folder, binary))

    def test_import_word_and_write(self):
        """OLE2 reader, Word 6 and 97 documents and Write files: built fixtures, a LibreOffice file, damaged files."""
        fixtures = load("wordpad_fixtures", ROOT / "tests/host/desktop/wordpad_fixtures.py")
        with self.scratch() as temp:
            folder = Path(temp)
            fixtures.generate(folder / "fx")
            binary = self.compile(folder, "import", [*CORE, *IMPORT, "apps/wordpad/image.c", "apps/libdeskui/metafile.c", "apps/libdeskui/clipstore.c", "apps/desktop/protocol.c", "tests/host/desktop/wordpad_import_test.c"])
            out = self.run_binary(folder, binary, str(folder / "fx"), str(ROOT / "tests/host/desktop/fixtures"))
            self.assertIn("PASS wordpad import", out)

    def test_import_metafile_metadata(self):
        fixtures = load("wordpad_fixtures", ROOT / "tests/host/desktop/wordpad_fixtures.py")
        with self.scratch() as temp:
            folder = Path(temp)
            fixtures.generate(folder / "fx")
            binary = self.compile(folder, "import-meta", [*CORE, *IMPORT, "apps/wordpad/image.c", "apps/libdeskui/metafile.c", "apps/libdeskui/clipstore.c", "apps/desktop/protocol.c", "tests/host/desktop/wordpad_import_test.c"])
            for name in ("w6-meta-header.doc", "write-meta-header.wri"):
                with self.subTest(name=name):
                    self.assertIn("PASS wordpad metafile import metadata", self.run_binary(folder, binary, str(folder / "fx"), str(ROOT / "tests/host/desktop/fixtures"), name))

    def test_picture_codec(self):
        """stb_image decoding (PNG, JPEG, GIF, DIB), the reduction of big pictures and PNG encoding."""
        fixtures = load("wordpad_fixtures", ROOT / "tests/host/desktop/wordpad_fixtures.py")
        with self.scratch() as temp:
            folder = Path(temp)
            fixtures.generate_images(folder / "img")
            binary = self.compile(folder, "image", [*CORE, "apps/wordpad/image.c", "apps/libdeskui/metafile.c", "apps/libdeskui/clipstore.c", "apps/desktop/protocol.c", "tests/host/desktop/wordpad_image_test.c"])
            self.assertIn("PASS wordpad image", self.run_binary(folder, binary, str(folder / "img")))

    def test_application_with_fake_file_system(self):
        with self.scratch() as temp:
            folder = Path(temp)
            fixtures = load("wordpad_fixtures", ROOT / "tests/host/desktop/wordpad_fixtures.py")
            fixtures.generate(folder / "fx")
            binary = self.compile(folder, "wordpad", [*CORE, *IMPORT, "apps/wordpad/app.c", "apps/wordpad/image.c", "apps/libdeskui/metafile.c", "apps/ciuknote/doc.c", *TOOLKIT, *CLIPBOARD,
                                                      "apps/libprint/print.c", "tests/host/desktop/print_spawn_stub.c", "apps/libprint/render.c", "tests/host/desktop/wordpad_test.c"],
                                  extra=["-DWP_UNDO_BYTES=(1u<<20)"])   # a small undo budget, to test the cap
            out = self.run_binary(folder, binary, str(folder / "wp"), WORDPAD_FIXTURES=str(folder / "fx"))
            self.assertIn("PASS wordpad", out)
            actual = {}
            for p in sorted(folder.glob("*.xrgb")):
                capture(p.stem, p.read_bytes(), 640, 440)
                actual[p.name] = hashlib.sha256(p.read_bytes()).hexdigest()
            self.assertEqual(sorted(actual), sorted(f"wp-{n}.xrgb" for n in (
                "empty", "formatted", "paragraphs", "font-dialog", "find", "opened", "context", "preview-1", "ruler-bullet", "replace-bar",
                "justified", "options-dialog", "ruler-units", "nowrap-hscroll", "ruler-drag", "pictures", "pictures-frame", "insert-object", "insert-ole-object", "registered-object", "docked-bars", "floating-bars", "word-opened", "word-picture", "tabs-alignment", "media-object", "links", "send-failed", "paste-special", "paste-link", "object-properties", "object-view", "object-link")))
            fresh = {k: v for k, v in actual.items() if APP_SCREENS[k] == PIN}
            if fresh:
                print("APP_SCREENS", PIN, json.dumps(fresh, indent=1, sort_keys=True))
            self.assertEqual({k: v for k, v in actual.items() if APP_SCREENS[k] != PIN}, {k: v for k, v in APP_SCREENS.items() if v != PIN})

    def test_pasted_emf_dimensions(self):
        with self.scratch() as temp:
            folder = Path(temp)
            binary = self.compile(folder, "emf-paste", [*CORE, *IMPORT, "apps/wordpad/app.c", "apps/wordpad/image.c", "apps/libdeskui/metafile.c", "apps/ciuknote/doc.c", *TOOLKIT, *CLIPBOARD,
                                                      "apps/libprint/print.c", "tests/host/desktop/print_spawn_stub.c", "apps/libprint/render.c", "tests/host/desktop/wordpad_test.c"],
                                  extra=["-DWP_UNDO_BYTES=(1u<<20)"])
            for size in ("emf-small", "emf-large"):
                with self.subTest(size=size):
                    self.assertIn("PASS wordpad EMF initial paste layout", self.run_binary(folder, binary, "", size))

    def test_media_activation_stage_ownership(self):
        """Actual WordPad activation/toolkit delivery: pending and transferred staging ownership."""
        with self.scratch() as temp:
            folder = Path(temp)
            binary = self.compile(folder, "media-stage", ["apps/libdeskui/mediaobj.c", "apps/desktop/protocol.c",
                                                         "apps/wordpad/image.c", "apps/wordpad/rich.c", "apps/libdeskui/metafile.c", "apps/libdeskui/clipstore.c",
                                                         "tests/host/desktop/wordpad_media_stage_test.c"],
                                  extra=["-idirafter", str(ROOT / "sdk/sysroot-overlay/include")])
            self.assertIn("PASS WordPad media staging", self.run_binary(folder, binary))

    def test_real_fonts(self):
        ft = load("wordpad_ft", ROOT / "sdk/freetype/build.py")
        with self.scratch() as temp:
            folder = Path(temp)
            sources = ["apps/wordpad/fonts.c", *CORE, "apps/libdeskui/text_ttf.c", "sdk/libfont/font.c", *TOOLKIT, "tests/host/desktop/wordpad_fonts_test.c"]
            binary = self.compile(folder, "fonts", sources, [*ft.includes(), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include")], [str(ft.host())])
            out = self.run_binary(folder, binary, str(ROOT / "assets/fonts/liberation") + "/")
            self.assertIn("PASS wordpad fonts", out)

    def test_registration(self):
        """The program is built, installed in /Programs, listed in the launcher and the Accessories menu, associated with
        .rtf and reachable from CiukNote."""
        build = load("wordpad_build", ROOT / "apps/desktop/build_desktop.py")
        self.assertIn("wordpad", build.ACCESSORIES)
        self.assertIn("wordpad", build.PROGRAMS)
        for source in build.ACCESSORIES["wordpad"]:
            self.assertTrue((ROOT / "apps/accessories" / source).resolve().is_file(), source)
        for source in ("ole.c", "msword.c", "write.c", "image.c"):   # G28b: the importers and the picture codec are part of the program
            self.assertIn(f"../wordpad/{source}", build.ACCESSORIES["wordpad"])
        builder = (ROOT / "apps/desktop/build_desktop.py").read_text()
        # fx-gap61 axr3: the lists grow as programs join them, so the checks name the entries, not the whole tuple.
        printing = re.search(r'for name in \(([^)]*)\):\s*\n\s*sources\[name\] \+= \["\.\./libprint/print\.c"', builder)
        self.assertTrue(printing and '"wordpad"' in printing.group(1))   # the shared printing code (G31; Help printing)
        self.assertIn("apps/wordpad", builder)
        font = re.search(r'\["-lfont"\] if name in \(([^)]*)\)', builder)
        self.assertTrue(font and '"wordpad"' in font.group(1))
        image = (ROOT / "scripts/build_image.py").read_text()
        self.assertIn('"/Programs/wordpad": DESKTOP / "wordpad"', image)
        catalog = (ROOT / "apps/desktop/catalog.h").read_text()
        self.assertRegex(catalog, r'\{"wordpad", "WordPad", "[a-z-]+", 1, "rtf\|doc\|wri"\}')
        shell = (ROOT / "apps/desktop/shell.c").read_text()
        self.assertRegex(shell, r'\{"wordpad", "WordPad", "[a-z-]+", "accessories", NULL(, "[A-Za-z ]*")?\}')
        self.assertRegex((ROOT / "apps/libdeskui/icon_map.c").read_text(), r'\{"program:wordpad", "[a-z-]+"\}')
        self.assertIn('"viewer","wordpad","lua"', (ROOT / "apps/control/programs.c").read_text())
        self.assertIn("rtf|doc|wri", catalog)
        topics = (ROOT / "apps/accessories/help_topics.c").read_text()
        for topic in ("wordpad", "wordpad-formatting", "wordpad-ruler", "wordpad-pictures", "wordpad-files", "wordpad-printing"):
            self.assertIn(f'{{"{topic}", ', topics)
        client = (ROOT / "apps/desktop/client.c").read_text()
        self.assertIn('c->program == DESK_APP_NOTE && !c->taskman', client)
        self.assertIn('!strcmp(p.title, "wordpad")', client)

    def test_sources_stay_toolkit_independent(self):
        """The model, the RTF code and the layout use no system call and no toolkit header."""
        for name in ("rich.c", "rtf.c", "layout.c", "rich.h", "layout.h", "ole.c", "ole.h", "msword.c", "write.c"):
            text = (ROOT / "apps/wordpad" / name).read_text()
            self.assertNotRegex(text, r'#include\s+"\.\./libdeskui|#include\s+<(unistd|fcntl|sys/)')


if __name__ == "__main__":
    unittest.main()

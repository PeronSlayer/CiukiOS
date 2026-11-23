"""About CiukiOS (fx-aboutui, replacing the f2-97 credits page tests): real-data golden frames of the three pages
at 640x480, 800x600 and 1024x768 in English and Italian through the production compositor and shell, the scrollable
lists through the real input paths, the keyboard/mouse/protocol interaction test, the summary model on the
repository's hardware-id table and the credits and licence data. Host only, no QEMU.

Frames: the summary is built by the production functions (about_facts.h) from the record shapes the kernel
returns for a ThinkPad T23 (compositor_capture.c, about_fixture) and the repository's pci-ids.json, so it
exercises the same code desktop.c's collector calls. Set CIUKI_FONT_REVIEW=<dir> to keep the frames as PNG."""
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
# Pinned on the production compositor with the host fixture (compositor_capture.c, version "1.0.0-beta.1", the T23 summary).
# fx-aboutui: new window (header band, summary, Credits, Licences, buttons); every frame viewed before recording
# (build/codex/aboutui-frames), English and Italian at the three sizes, a program's own About (ShellAbout), Platinum,
# Windows Standard, High Contrast Black and larger DPI (120, 144).
# fx-area-shell (2026-11-19): re-pinned. About is a dialog box (Close only, no minimise); each frame differs from
# HEAD 5daef784a's own output only in that 15x15 button box (pixel diff), whose pins were already stale at HEAD.
# fx-deskopen round 2 (2026-11-20): the 28 Credits and Licences frames re-pinned. Their cause is the credits data, not
# the renderer: the Mesa lanes added three rows to credits.inc after the fx-area-shell pin (6c26ac1bd libdrm_nouveau,
# 46fc89b0e 3dfx Glide 3, ee68f4838 Linux nouveau DRM and TTM) without re-pinning; with credits.inc of 6ac1135fc every
# one of the 73 frames equals its old pin. Frames viewed: the longer lists scroll further (thumb size, end rows).
# fx-usbstick round 4 (2026-11-22): 11 Credits and Licences frames re-pinned (scrolled end/PgDn and larger-DPI views).
# Cause: three credits rows (Linux exFAT driver, Linux usb-storage table, exfatprogs mkfs.exfat); with credits.inc of
# 1149ca17b every one of the 73 frames equals its old pin. Frames viewed: the lists end one or two rows later.
# fx-redsmisc (2026-11-22): the 34 Credits and Licences frames re-pinned for four credits.inc rows (Brotli decoder,
# X.Org xf86-video-mach64 and xf86-video-tdfx, QuickJS-ng; test_credits requires every tracked third_party directory).
# Frames viewed: the Brotli row follows FreeType and the rows below shift; the thumb is already at its minimum size,
# so the end-of-list frames and every General and program About frame keep their pins.
# fx-suitereds (2026-11-22): the 15 Italian General/program About frames re-pinned for the Italian label "Disk space (C:):"
# -> "Disco (C:):" (was "Spazio su disco (C:):", 114 px against 92 px for the widest English label): l10n test_fit's about-long
# frame ellipsized the longest sound adapter name in Italian only (358 px in 350) since fx-aboutui. Old/new diff: the summary
# group only, label column 18 px narrower, values moved left, nothing else.
# Merge of wt/beta-img53L into wt/usbstick (fx-usbstick round 5, 2026-11-22): the 36 Credits and Licences frames re-pinned
# on the merged tree. Cause: credits rows only, the four above plus "Linux ntfs3 LZNT1 codec" (e75318e9d, added after the
# fx-suitereds pin): with credits.inc of 9ea419a95 every one of the 73 frames equals the fx-suitereds pins. Frames viewed:
# the lists end later (exfatprogs in Tools), the thumb is shorter, and at 120/144 DPI the wider names move the second column.
GOLDENS = {
    "en-1024x768-about-app": "c3f424da486755f0234bf171c25b9aa57ba596c26bd65fa51a8d850e999c6ca2",
    "en-1024x768-about-app-dpi144": "63e8b612f4ce1f95a13455e2d23b14a6265c1cda3a89d64cbd399a81dc2a5d70",
    "en-1024x768-about-app-icon": "fdffe4ce5a386130824c1b9200bb644d3d67c8f364c5ba6acfe7bd2a92a3f0e1",
    "en-1024x768-about-credits": "cd5c716f4a0b37b977f90ef0017969621181dc0fc9451caedfe3df2aaeff488b",
    "en-1024x768-about-credits-dpi144": "6a027b59fe1774d0f9d53d939a5ff3fe3525cbd1d1e034588ed7761973ced8f4",
    "en-1024x768-about-general": "ac664e262472d903abd9c2284a43a7c1dc218f5e8d8f9b68a5915d1b91c03082",
    "en-1024x768-about-general-dpi144": "5939043f62aae10357649a2adfc993f6dcb0a973e3a7ae53c56d06accd9cfe14",
    "en-1024x768-about-licences": "ecf009b1f7eb736736a7ba510d0b5a17c9ca14f0d07c111a348cad1e20111dbd",
    "en-1024x768-about-licences-dpi144": "84e64e161a2b7d9c1d56f68d259260f8e6d4f4ecf2a28f950019f3bf93d200fa",
    "en-640x480-about-app": "510347f06862b04d1727c4adda2d79b58dc7348e5d2f1ff5ff7d70c7a208e7a1",
    "en-640x480-about-app-icon": "05110806357d9e93b4f82e578b610e4509ddb762ea6d5b5ace077383846c3c8d",
    "en-640x480-about-credits": "a008620ceadec3c091d20368730f6cf03620885cdaff7822224b35efd0f2a2b8",
    "en-640x480-about-general": "93794a02d537618888e1bfcbbddc1c2762bff193dcf3269dbcdb46a8f6d209af",
    "en-640x480-about-licences": "d49aaf069250b7ba79f3e5e0e13e09001238de5e6c02db4207740c4a79b78878",
    "en-800x600-about-app": "fac6a046906e031d81a6954dd1706988af15ca816a37974efc99ec24da42c30d",
    "en-800x600-about-app-dpi120": "198fe6bc0358b57a2d578b6ed31439f2f172864c2f6a4650e118d4fc8e5653ca",
    "en-800x600-about-app-high-contrast-black": "ff6f3b984dd6713b187644af352c0bf9015c223dbe19c4a95bcb4c42c3075cf0",
    "en-800x600-about-app-icon": "e34c268fd22b89a360b3c5e7ab79bf02b789bda23604bd17a4842cc774e75251",
    "en-800x600-about-app-icon-high-contrast-black": "77ae1c6d74065eafbd18593245e81e20470576284646971882ef06d17852b165",
    "en-800x600-about-app-icon-windows-standard": "7b44403f33925b0773ef3bb1b8cbc3b81ae2b1c8990ad31105bcde02485b2920",
    "en-800x600-about-app-windows-standard": "61307c5b98d4b6b6a603ff2dc9a814f4eb7e3a90936728e68911010dd05cdcba",
    "en-800x600-about-credits": "d5abd8555de174f3909837de3418fc3f6edd7f93cc529b9744218ab2f0831d88",
    "en-800x600-about-credits-dpi120": "f0e683d21615163f834e90e865dd2ec9b6464d1931d92b6adac43af1b5376378",
    "en-800x600-about-credits-end": "e9b230b4e4db4be4c4e1f0c9f0cd8d7b3b4904974778f66b8132caca955624e6",
    "en-800x600-about-credits-high-contrast-black": "ad33bd61375ba94a1326cc4bbcec5a494b65f8a9cec8f7b9ca36a68cef47df64",
    "en-800x600-about-credits-pgdn": "63b9164ce3fedef2c1857393d5071717df2621e064d9b0f1ae7344ead69f5b05",
    "en-800x600-about-credits-platinum": "d7d7bfe20427442bf733b389f3990e1968f9d4ae3ea87ae06fbd7e06f1dd9996",
    "en-800x600-about-credits-wheel": "17c857ebf4647840495b5a5d6505c2f7a6a1707dcf737c174670b2c2e2b42ca1",
    "en-800x600-about-credits-windows-standard": "80e521dbc1339b2d108c8ecd2607272f4733f8e2b543e7f64b321cee71021d63",
    "en-800x600-about-focus": "d32af2205bf7f29c5016ae2312da5d0d89a5949abb31c6c6b725048592fa9e45",
    "en-800x600-about-general": "ba74db5fbb0fc97b8b9fac5b6957737f53a97682591b5dec4c8fae27fe97174d",
    "en-800x600-about-general-dpi120": "f0531d404e6e8dd087d555330b2c1b2c3cb37e44009e208af5e78e1c928b5cbb",
    "en-800x600-about-general-high-contrast-black": "e9dbee172a6492896785b641cb3a0d0b4392d02271d1b69bfbf2c6d0c1d0462e",
    "en-800x600-about-general-platinum": "ddcb20bdeb14de325d4072a03dfc71b6824dc1dd322482996a54cf4122c1f973",
    "en-800x600-about-general-windows-standard": "4708be6f46d5dda7ce22b79ae522e8336f650ea0dc24dbfffc0ca49236dd3839",
    "en-800x600-about-licences": "9a8a8116e14be997fee03dadf1fb650c24cf047647ebbdbe70850518ac9d3bfc",
    "en-800x600-about-licences-dpi120": "aac56bdad8898e5ffda89b7cb1bb9bca3750debda0cdf4f7244909e75a8339a1",
    "en-800x600-about-licences-end": "ac72b4d6428a151ec2eea875432b0892d4323a2030117f2c6fde552016602d90",
    "en-800x600-about-licences-high-contrast-black": "00632cdf16068fa3d8dcdf5b2ffd47d8e0d248ba86451de3cd31ca61018b4145",
    "en-800x600-about-licences-platinum": "95833ca10b457ca0f8b56e0368cbae6ca630756aabd813c61abe294527dc2253",
    "en-800x600-about-licences-windows-standard": "42d3211bc1159c0ae1ac57e5e30587c87f8fe53f320485cbd407d2f1039ff2be",
    "en-800x600-about-long": "3928a3040d11fa3b6bfd7c8219620d04c7c7a7ef4e0b6d0cf68c367c61978783",
    "it-1024x768-about-app": "12001e83f511326a246f77e4d2b366e7c9054720b1754b34736fde97c511b8ae",
    "it-1024x768-about-app-icon": "9c0e537108754092ba3b563751649f2591b1fcf0af342b4728162a9cb157dbc5",
    "it-1024x768-about-credits": "b0a4a73d8c666f41a2cd4fbf5d343c1f041e4d5f672ac26973ed8caca44a0a8d",
    "it-1024x768-about-credits-dpi144": "4dc65474c247f22f5a6c2e63f1be99d17234693e51792af71584d150e7a6636d",
    "it-1024x768-about-focus": "7e03273c4ab37011aee74ed697793734d84cba4dafe8d390c88178e6cb7e9522",
    "it-1024x768-about-general": "48605c0630c11fa670d2d6e95c19c12da35608ddffaf090f89b0f6cd29f88b51",
    "it-1024x768-about-general-dpi144": "2047cc520c9d724832b7967ac002c674b7553c65b6786b9d02be401a836b4fd6",
    "it-1024x768-about-licences": "32c03f79a24b78a7750e5fafeaec2aa6381833d93cc27f971134e82b370bad98",
    "it-1024x768-about-licences-dpi144": "78c43335ed5a41ada84dba26b15156d72cfaa1b390a8d73eb8c893c8430f2bcd",
    "it-640x480-about-app": "00558dd5c1e3011f22e8d8cb3b3343bf47c80f480b2630902ae603c2cb0782ba",
    "it-640x480-about-app-icon": "3440dd9d28514af43e8e91a4e90a5ab3553671655a018c1332f2fb32a946656e",
    "it-640x480-about-credits": "0f4f76735daab104239945b3c04642426fdc93ea1fe2db8603f46617002a700f",
    "it-640x480-about-general": "2302c2a2d31fe0eb72dd0afe66564863c26668843945772a88c7593b3069ff93",
    "it-640x480-about-licences": "fbf3f28ea0cdca2874dcb09477668b44086a5651116b0455bdf1a9d9c1f8c10f",
    "it-800x600-about-app": "1fd163b28d623bfabce6ad1849a8f8109111d0ec38cdaf97eaec15ef13695b4a",
    "it-800x600-about-app-icon": "05908dbabe61c6bd72e79500a0c3f262a81cdabcf0a5c104334170514d5c2119",
    "it-800x600-about-credits": "53d8007e3bb6de4667d679a457805416197fb7d07f38ccb2cda68eb51b376c62",
    "it-800x600-about-credits-dpi120": "de5ed51d74ac23fa370addcb2f6845470b9873930bf7191cf25f30163a079731",
    "it-800x600-about-credits-high-contrast-black": "0d1fb368314951eac4ac98eb9d9d3d381881ad0a5b3e3edc94772208f9dd092f",
    "it-800x600-about-credits-platinum": "a5591c38089e188beb47dbcf87eefbe0d8196f6b9beee3ec818923a7e3d0c64c",
    "it-800x600-about-credits-windows-standard": "3336157e37e6bb8d1f3ed38ff00c02527f434da116ae20a9b8fef0bac6b1f1a5",
    "it-800x600-about-general": "0391ca646aa9a39168cbacec721391a658a8bcdb3f71d9a4c195599efe9f8e51",
    "it-800x600-about-general-dpi120": "421175e5ed0b9073f93f8861b9c8e976786c3615abec43e94d2888cc92bf5054",
    "it-800x600-about-general-high-contrast-black": "b1c304ad4362e3e025a80581057ab5918fa737aef0402620ef50c3774ba51c45",
    "it-800x600-about-general-platinum": "03326bdd984ea964f8e502dc02edc4deaa15c80b0cd73714b5b37a94d99b5a25",
    "it-800x600-about-general-windows-standard": "4909e4a02801959745ed69fb9e4e526b6eb08ec3349b616e1ecebd92ad9f3d9c",
    "it-800x600-about-licences": "5d171a98e8d953193a532abff2eb19758b77635d9a2b6592a797387a3bb35a0b",
    "it-800x600-about-licences-dpi120": "1b53fdf775037c317576269fbe37610bc1208cad2873ac238824708b4f5bf623",
    "it-800x600-about-licences-high-contrast-black": "97d700a5cd748da9181053e1fb57b1150fd444bd92854f335cc7ca4656a2da08",
    "it-800x600-about-licences-platinum": "3b539e5136ce77c8d72fc6f02e681e4703136d7fa761a5918280ab08f2a51c88",
    "it-800x600-about-licences-windows-standard": "e024db0653aa1a383e7ed25b4d6b5d2c74973b824c07507d6fe9f9d61a1f4966",
}
SIZES = ("640x480", "800x600", "1024x768")
PAGES = ("about-general", "about-credits", "about-licences")
# The scroll positions of the lists through the keyboard and the wheel (English, 800x600) and two states of the General page.
EXTRA = ("about-credits-end", "about-credits-pgdn", "about-credits-wheel", "about-licences-end", "about-focus", "about-long")
LANGUAGES = {"en": {"LC_ALL": "C"}, "it": {"LC_MESSAGES": "it_IT.UTF-8"}}
APP_MODES = ("about-app", "about-app-icon")
SCHEMES = ("Windows Standard", "High Contrast Black")


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def frame_list():
    names = [(lang, size, page, "") for lang in LANGUAGES for size in SIZES for page in PAGES]
    names += [("en", "800x600", mode, "") for mode in EXTRA] + [("it", "1024x768", "about-focus", "")]
    # The second skin (Platinum greys; the pages above are Ciuki Blue).
    names += [(lang, "800x600", page, "Platinum") for lang in LANGUAGES for page in PAGES]
    # A program's own About (ShellAbout): a native program's icon, and a Win32 window's own 32 x 32 icon.
    names += [(lang, size, mode, "") for lang in LANGUAGES for size in SIZES for mode in APP_MODES]
    # Classic Windows schemes (Windows Standard, High Contrast Black) and larger DPI settings (the layout follows the font metrics).
    names += [(lang, "800x600", page, variant) for variant in SCHEMES for lang in LANGUAGES for page in PAGES]
    names += [("en", "800x600", mode, variant) for variant in SCHEMES for mode in APP_MODES]
    names += [(lang, "800x600", page, "dpi120") for lang in LANGUAGES for page in PAGES] + [("en", "800x600", "about-app", "dpi120")]
    names += [(lang, "1024x768", page, "dpi144") for lang in LANGUAGES for page in PAGES] + [("en", "1024x768", "about-app", "dpi144")]
    return names


def key(lang, size, page, theme=""):
    return f"{lang}-{size}-{page}" + (f"-{theme.lower().replace(' ', '-')}" if theme else "")


def variant_env(variant):
    """Environment of a capture variant: a skin (Platinum), a classic scheme or a DPI."""
    if variant.startswith("dpi"):
        return {"ABOUT_DPI": variant[3:]}
    if variant in SCHEMES:
        return {"ABOUT_SCHEME": variant}
    return {"ABOUT_THEME": variant} if variant else {}


SOURCES = [*(ROOT / "apps/desktop" / f"{n}.c" for n in ("client", "protocol", "input", "compositor", "theme", "shell", "autoplay",
                                                       "autoplay_content", "settings", "power_policy", "settings_io", "wallpaper", "keymap", "folder")),
           *(ROOT / "apps/files" / n for n in ("model.c", "transfer.c")),
           *(ROOT / "apps/libdeskui" / f"{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea",
                                                          "icons", "icon_map", "iconx", "fileicon"))]
FLAGS = ["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-g",
         "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
         "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include")]


class AboutTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="about-", dir=parent)
        cls.folder = Path(cls.temp.name)
        cls.env = dict(os.environ, TMPDIR=str(cls.folder), ASAN_OPTIONS="detect_leaks=0")
        for name in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_LOCALE_DIR", "CIUKI_SETTINGS", "CIUKI_PROFILE_SETTINGS"):
            cls.env.pop(name, None)
        cls.hwids = str(ROOT / "assets/hwids/pci-ids.json")
        cls.env["ABOUT_HWIDS"] = cls.hwids
        load("about_l10n", ROOT / "scripts/l10n.py").compile_all(ROOT, cls.folder / "locale")

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def build(self, name, extra_sources):
        binary = self.folder / name
        subprocess.run([*FLAGS, *map(str, SOURCES), *map(str, extra_sources), "-o", str(binary)], check=True, env=self.env)
        return binary

    def language_env(self, lang):
        env = dict(self.env, **LANGUAGES[lang])
        if lang != "en":
            env["CIUKI_LOCALE_DIR"] = str(self.folder / "locale")
        return env

    def render(self, binary, portrait, lang, size, mode, theme=""):
        width, height = map(int, size.split("x"))
        target = self.folder / f"{key(lang, size, mode, theme)}.xrgb"
        env = dict(self.language_env(lang), **variant_env(theme))
        subprocess.run([str(binary), str(portrait), str(target), mode, size], check=True, env=env)
        data = target.read_bytes()
        self.assertEqual(len(data), width * height * 4)
        return data

    def frames(self):
        if not hasattr(type(self), "_frames"):
            binary = self.build("capture", [ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/compositor_capture.c"])
            portrait = self.folder / "portrait.xrgb"
            portrait.write_bytes(load("about_portrait", ROOT / "apps/desktop/convert_portrait.py").convert(ROOT / "assets/brand/ciuki-logo.png"))
            review = load("about_review", ROOT / "tests/host/desktop/frame_review.py")
            type(self)._frames = {}
            for lang, size, mode, theme in frame_list():
                data = self.render(binary, portrait, lang, size, mode, theme)
                type(self)._frames[key(lang, size, mode, theme)] = data
                review.capture(key(lang, size, mode, theme), data, *map(int, size.split("x")))
        return type(self)._frames

    def test_golden_frames(self):
        digests = {name: hashlib.sha256(data).hexdigest() for name, data in self.frames().items()}
        self.assertEqual(digests, GOLDENS)

    def test_languages_and_pages_differ(self):
        frames = self.frames()
        self.assertEqual(len(set(frames.values())), len(frames))
        for size in SIZES:
            for page in PAGES:
                self.assertNotEqual(frames[key("en", size, page)], frames[key("it", size, page)], (size, page))

    def test_scrolling_changes_only_the_list(self):
        frames = self.frames()
        top, end, pgdn, wheel = (frames[key("en", "800x600", m)] for m in ("about-credits", "about-credits-end", "about-credits-pgdn", "about-credits-wheel"))
        self.assertEqual(len({top, end, pgdn, wheel}), 4)
        row = 800 * 4
        # The window sits at x 127..673, y 45..: its title, tabs, introduction and column captions (rows 45..160) never scroll.
        for frame in (end, pgdn, wheel):
            self.assertEqual(frame[45 * row:160 * row], top[45 * row:160 * row])
        self.assertNotEqual(top[190 * row:380 * row], end[190 * row:380 * row])

    def test_interaction(self):
        binary = self.build("about_ui", [ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/about_ui_test.c"])
        result = subprocess.run([str(binary)], env=self.env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for passed in ("About keyboard", "About lists", "About actions", "About placement", "About protocol", "About program", "About v3 wire"):
            self.assertIn("PASS " + passed, result.stdout)

    def test_summary_model(self):
        binary = self.folder / "about_facts"
        subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                        str(ROOT / "tests/host/desktop/about_facts_test.c"), "-o", str(binary)], check=True, env=self.env)
        result = subprocess.run([str(binary), self.hwids], env=self.env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS About facts", result.stdout)

    def test_copy_report_on_the_clipboard(self):
        """The capture's about-copy mode presses Tab, Tab, Enter and prints what Copy put on the clipboard."""
        binary = self.build("capture-copy", [ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/compositor_capture.c"])
        portrait = self.folder / "portrait.xrgb"
        portrait.write_bytes(load("about_portrait_copy", ROOT / "apps/desktop/convert_portrait.py").convert(ROOT / "assets/brand/ciuki-logo.png"))
        env = dict(self.language_env("it"), ABOUT_CLIP=str(self.folder / "about.clip"))
        result = subprocess.run([str(binary), str(portrait), str(self.folder / "copy.xrgb"), "about-copy", "800x600"], env=env,
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        text = result.stdout.split("CLIPBOARD-BEGIN\n")[1].split("CLIPBOARD-END")[0]
        # Italian UI, English support report.
        self.assertTrue(text.startswith("CiukiOS 1.0.0 Beta 1\nBuild number: 5768\nBuild: "), text)
        for line in ("Processor: Mobile Intel Pentium III Processor-M (family 6, model 11, stepping 1, signature 000006B1, brand 6)",
                     "Cache: L1 16 KB data + 16 KB instruction, L2 512 KB", "Memory: 512 MB, 402 MB free",
                     "Display adapter: S3 Graphics SuperSavage/IXC 1014", "Screen mode: 800 x 600, 32-bit colour",
                     "Sound: Intel 82801CA/CAM AC97 Audio Controller", "Network: Intel PRO/100 Network Connection", "Disk C: 4.3 GB free of 6.0 GB", "Up time: 0:12:34"):
            self.assertIn(line + "\n", text)

    def test_first_page_has_no_internal_details(self):
        """The General page shows no identifiers, hashes, paths or licence text; they live on the Credits and Licences pages."""
        ui = (ROOT / "apps/desktop/about_ui.inc").read_text()
        page = ui[ui.index("static void about_general_page"):ui.index("static void about_column_headers")]
        for forbidden in ("build_identity", "/system/", "GPL", "MIT", "licenses", "g%.*s", "+build"):
            self.assertNotIn(forbidden, page, forbidden)
        self.assertIn("Classic computing, one woof at a time.", page)
        self.assertIn("Dedicated to Ciuki", page)

    def test_credit_names_are_in_the_dialog_data(self):
        text = (ROOT / "apps/desktop/credits.inc").read_text()
        for name in ("FreeDOS kernel", "Wine reused DLLs", "lwIP", "pixman", "Tango Icon Theme", "Ciuki portrait", "libmspack"):
            self.assertIn(name, text)
        ui = (ROOT / "apps/desktop/about_ui.inc").read_text()
        self.assertIn("/system/licenses", ui)          # every notice stays reachable: the Licence files button
        self.assertIn("#include \"credits.inc\"", ui)
        self.assertIsNone(re.search(r"MIT licence", ui))

    def test_help_entries_open_the_one_window(self):
        """Help > About CiukiOS and the About topic send DESK_LAUNCH "about" (no argument) instead of drawing a second About."""
        main = (ROOT / "apps/accessories/help_main.c").read_text()
        self.assertIn('sysreq_launch(&m->window,&m->about_serial,"about")', main)
        view = (ROOT / "apps/accessories/help_view.c").read_text()
        self.assertNotIn("About CiukiOS Help", view)
        self.assertIn('a->about(a->host)', view)
        client = (ROOT / "apps/desktop/client.c").read_text()
        self.assertIn('!strcmp(p.title, "about") && desk_about_argument_valid(p.argument)', client)
        self.assertIn('!strcmp(p.title,"about")', client)                 # ShellAbout from a Win32 program (v3 DESK_LAUNCH "ciukiabout:")
        protocol = (ROOT / "apps/desktop/protocol.c").read_text()
        self.assertIn('"ciukiabout:",11', protocol)


if __name__ == "__main__":
    unittest.main()

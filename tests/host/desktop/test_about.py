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
# fx-redsmisc (2026-11-22): the 34 Credits and Licences frames re-pinned for four credits.inc rows (Brotli decoder,
# X.Org xf86-video-mach64 and xf86-video-tdfx, QuickJS-ng; test_credits requires every tracked third_party directory).
# Frames viewed: the Brotli row follows FreeType and the rows below shift; the thumb is already at its minimum size,
# so the end-of-list frames and every General and program About frame keep their pins.
# fx-suitereds (2026-11-22): the 15 Italian General/program About frames re-pinned for the Italian label "Disk space (C:):"
# -> "Disco (C:):" (was "Spazio su disco (C:):", 114 px against 92 px for the widest English label): l10n test_fit's about-long
# frame ellipsized the longest sound adapter name in Italian only (358 px in 350) since fx-aboutui. Old/new diff: the summary
# group only, label column 18 px narrower, values moved left, nothing else.
# fx-redsui (2026-11-24): the 16 Windows Standard and High Contrast Black frames re-pinned for fx-xprocwin round 6 (lead
# decision 4: every scheme draws its caption band as border + iCaptionHeight + 1, Wine win32u SM_CYCAPTION); old/new
# review: the band is 2 px (Windows Standard) / 1 px (High Contrast Black) taller and the content moves down with it,
# nothing clipped or ellipsized; the skins' frames keep their pins.
# fx-ddxnouveau Round 4: Credits/Licences include the linked nouveau DRM,
# X.Org nouveau DDX and private libdrm rows (NOUVEAU61_LINK=True).
# Nine list/scrollbar hashes updated; reviewed English list frames at the
# three DPIs, every General/program frame and all other hashes unchanged.
GOLDENS = {
    # fx-mail round 3: the 36 Credits and Licences frames repinned after review (one more row: RISC OS !Unicode tables)
    "en-1024x768-about-app": "c3f424da486755f0234bf171c25b9aa57ba596c26bd65fa51a8d850e999c6ca2",
    "en-1024x768-about-app-dpi144": "63e8b612f4ce1f95a13455e2d23b14a6265c1cda3a89d64cbd399a81dc2a5d70",
    "en-1024x768-about-app-icon": "fdffe4ce5a386130824c1b9200bb644d3d67c8f364c5ba6acfe7bd2a92a3f0e1",
    "en-1024x768-about-credits": "b09bc67dbdfb9e66acd73d011fe9bbe6649bff9073744004c481fb62c74b0ea4",
    "en-1024x768-about-credits-dpi144": "c4ce9a63a53f20d04de0f970c96ecc8ffc9bdb97c8991760d8eba9e1ecd7b01c",
    "en-1024x768-about-general": "ac664e262472d903abd9c2284a43a7c1dc218f5e8d8f9b68a5915d1b91c03082",
    "en-1024x768-about-general-dpi144": "5939043f62aae10357649a2adfc993f6dcb0a973e3a7ae53c56d06accd9cfe14",
    "en-1024x768-about-licences": "d5305a7d1162523e88274cb6a1913a900c57161046ee47345b11485991e06b80",
    "en-1024x768-about-licences-dpi144": "94e2b1bacc6c66ffc915dd2a37bbc83999c0ca186585852dddee551f08b27bd1",
    "en-640x480-about-app": "510347f06862b04d1727c4adda2d79b58dc7348e5d2f1ff5ff7d70c7a208e7a1",
    "en-640x480-about-app-icon": "05110806357d9e93b4f82e578b610e4509ddb762ea6d5b5ace077383846c3c8d",
    "en-640x480-about-credits": "f3a41a845e4dd9a123a473e3cf0b02dfe0b96ef3364abd5793d90a8ccf4e5a62",
    "en-640x480-about-general": "93794a02d537618888e1bfcbbddc1c2762bff193dcf3269dbcdb46a8f6d209af",
    "en-640x480-about-licences": "21dff8914e3f4b03a211ab8d2896f69257141cbfdfaf3345c16794e0e65ec5e5",
    "en-800x600-about-app": "fac6a046906e031d81a6954dd1706988af15ca816a37974efc99ec24da42c30d",
    "en-800x600-about-app-dpi120": "198fe6bc0358b57a2d578b6ed31439f2f172864c2f6a4650e118d4fc8e5653ca",
    "en-800x600-about-app-high-contrast-black": "217ef02cc4ed8be4951c5524b18baea7f1b62cfd209bdf1501d20e3f3260a5ef",
    "en-800x600-about-app-icon": "e34c268fd22b89a360b3c5e7ab79bf02b789bda23604bd17a4842cc774e75251",
    "en-800x600-about-app-icon-high-contrast-black": "f30b44fced150f0c1f8689cc138e77842ea0e68cad89b8318caaf5fcbce36eea",
    "en-800x600-about-app-icon-windows-standard": "b6571ce95cb3b216ef3c390ae9bd340aa6e45246603f1e6d5fc971e7d4b9b923",
    "en-800x600-about-app-windows-standard": "4395067e6848e8ccd439b9bbaf01dfcabdd514780de09975c5d65088f4a6297b",
    "en-800x600-about-credits": "fa6e4e352753db67fdf287fb07e764ce75a31b28f8aa1fe2f4d38d05507645d5",
    "en-800x600-about-credits-dpi120": "d9fbeb3f5897b794df1266c35819e92596fe72898c27e2a874e9df97938e0715",
    "en-800x600-about-credits-end": "1e4af8b0da2f9c63f720259915d43f07994ea5e15e3960afcdaf0fe4b00dd57d",
    "en-800x600-about-credits-high-contrast-black": "3fd8e24d00f9b6292f8ca5ea137723c4b79f1bf15302e1f6ab86bea0c19a97d2",
    "en-800x600-about-credits-pgdn": "b5b230d8ff6773af20b784ec52f436a839f38fae39e21acf14b1bad190d5979f",
    "en-800x600-about-credits-platinum": "ec8890990f43188468ee6d9c3fb577fabc311c4f2e5f8a272a86dc66ab75848d",
    "en-800x600-about-credits-wheel": "435ad417ecff79afef3130edb869a739ab17f211e56829ca182c79e3753c73a3",
    "en-800x600-about-credits-windows-standard": "2b2486a1ec87fb48821b68c2584df58c32193e6e0531c1a0cc0c5471f7ba99a6",
    "en-800x600-about-focus": "d32af2205bf7f29c5016ae2312da5d0d89a5949abb31c6c6b725048592fa9e45",
    "en-800x600-about-general": "ba74db5fbb0fc97b8b9fac5b6957737f53a97682591b5dec4c8fae27fe97174d",
    "en-800x600-about-general-dpi120": "f0531d404e6e8dd087d555330b2c1b2c3cb37e44009e208af5e78e1c928b5cbb",
    "en-800x600-about-general-high-contrast-black": "3099249b0068a75b68014900139fcdf603c5a16ea597ed9a06df141bcbf45a52",
    "en-800x600-about-general-platinum": "ddcb20bdeb14de325d4072a03dfc71b6824dc1dd322482996a54cf4122c1f973",
    "en-800x600-about-general-windows-standard": "c1890d132f62e03fb8f1a9c79001ec2b5b164c8d71fc56849133c2bad2443f80",
    "en-800x600-about-licences": "5cfd05176c79be65f7704f72309bcf66bff1edbcde0d2cb2935f954585883d63",
    "en-800x600-about-licences-dpi120": "c94fb2aeaf0ace58f1ef1a57755f70a1bd019cd5c676e5b09d5e68de81a0c300",
    "en-800x600-about-licences-end": "e7ee89eb5eb9ebeb4b5d73e613f7243591ffd4b04773314628c306a99c64a687",
    "en-800x600-about-licences-high-contrast-black": "332502f961f04b3d2482be07790c2e36e4070483c7222a0cf60ed1b4ba34560f",
    "en-800x600-about-licences-platinum": "8a77bff529ef52f3a78d7815cf753886787a7a51ced3adede174a2609f46a6f3",
    "en-800x600-about-licences-windows-standard": "4b3ccb7667944cf3c60663dad3d5372bff79ce923ff77ba70b35469cf281e1a8",
    "en-800x600-about-long": "3928a3040d11fa3b6bfd7c8219620d04c7c7a7ef4e0b6d0cf68c367c61978783",
    "it-1024x768-about-app": "12001e83f511326a246f77e4d2b366e7c9054720b1754b34736fde97c511b8ae",
    "it-1024x768-about-app-icon": "9c0e537108754092ba3b563751649f2591b1fcf0af342b4728162a9cb157dbc5",
    "it-1024x768-about-credits": "cc05b30ef099c21e5054ede8eb645f3ee3847b3c8b71fa90b486f416d5fe46e1",
    "it-1024x768-about-credits-dpi144": "473640bbe192fd40876bd24b7572e204d7e0b83e4f6e1b75ded96cc57fbd28ee",
    "it-1024x768-about-focus": "7e03273c4ab37011aee74ed697793734d84cba4dafe8d390c88178e6cb7e9522",
    "it-1024x768-about-general": "48605c0630c11fa670d2d6e95c19c12da35608ddffaf090f89b0f6cd29f88b51",
    "it-1024x768-about-general-dpi144": "2047cc520c9d724832b7967ac002c674b7553c65b6786b9d02be401a836b4fd6",
    "it-1024x768-about-licences": "f84af05bd0d66cdbed8784a99add940f362f8df279dd1709ce42502c4de0ac89",
    "it-1024x768-about-licences-dpi144": "b0a60cd805645bb0071dc008f3c3055df06a4a98c6bbd387400a7364d7375a80",
    "it-640x480-about-app": "00558dd5c1e3011f22e8d8cb3b3343bf47c80f480b2630902ae603c2cb0782ba",
    "it-640x480-about-app-icon": "3440dd9d28514af43e8e91a4e90a5ab3553671655a018c1332f2fb32a946656e",
    "it-640x480-about-credits": "d6e5fcba8a92d8a14d7f826b4390ec323c53cb94c4d6a3cca0baab37ace1b8f1",
    "it-640x480-about-general": "2302c2a2d31fe0eb72dd0afe66564863c26668843945772a88c7593b3069ff93",
    "it-640x480-about-licences": "77cfdf2cc8f460d89f906d668e97b0f6af6457ecec12058346aedda9a016ca41",
    "it-800x600-about-app": "1fd163b28d623bfabce6ad1849a8f8109111d0ec38cdaf97eaec15ef13695b4a",
    "it-800x600-about-app-icon": "05908dbabe61c6bd72e79500a0c3f262a81cdabcf0a5c104334170514d5c2119",
    "it-800x600-about-credits": "5f455bab046006fad6738a76551af37a33a04250461240da547043b6b40d7906",
    "it-800x600-about-credits-dpi120": "c13c6cae442558e5a0b753c3c9892b9f55d4ca4e5d5a55c930869467a8a61505",
    "it-800x600-about-credits-high-contrast-black": "c1ed56eca880e1a79e297c4ba6e77d66ad4998a7aace86ff2c1ca27d63412cf3",
    "it-800x600-about-credits-platinum": "951a8a808b67b54020e74d59d5ca44ffa7995b7d63f84dc44bd58966380215dd",
    "it-800x600-about-credits-windows-standard": "737bac5de079c268351edfb3ad1758d04f6f169967545ebb4f5cd81d6b025d2f",
    "it-800x600-about-general": "0391ca646aa9a39168cbacec721391a658a8bcdb3f71d9a4c195599efe9f8e51",
    "it-800x600-about-general-dpi120": "421175e5ed0b9073f93f8861b9c8e976786c3615abec43e94d2888cc92bf5054",
    "it-800x600-about-general-high-contrast-black": "e340e0b3ac9e39cac80bf3c3ff2d57a2ca3ff382f63922434581e782d403f2f7",
    "it-800x600-about-general-platinum": "03326bdd984ea964f8e502dc02edc4deaa15c80b0cd73714b5b37a94d99b5a25",
    "it-800x600-about-general-windows-standard": "38ab3c05c12443f6008aad0d13a07f625e18d002743378fd9705326853afdb32",
    "it-800x600-about-licences": "ea5a55be3a28d99a2f17d5e6944161dff2dd50693a91be121af2d88847c9f0d6",
    "it-800x600-about-licences-dpi120": "6dd0aef931559e78849d7b9354d103296b7f0582669511c175fc1ae468cbc3db",
    "it-800x600-about-licences-high-contrast-black": "e99a1899186af190362c618b7d9051b3222d4adb07486f866ae2b790f4aac9fd",
    "it-800x600-about-licences-platinum": "9f614434f3173a587fb2a7cdc72412fc88e92483b3c2463085a1862e5a1600b6",
    "it-800x600-about-licences-windows-standard": "ba450facea72ac45290bd2d4a2c8afe722468e00f9c196ec5589e4c83b0c4d5d",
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

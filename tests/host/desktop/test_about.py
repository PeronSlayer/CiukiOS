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
GOLDENS = {
    "en-1024x768-about-app": "c3f424da486755f0234bf171c25b9aa57ba596c26bd65fa51a8d850e999c6ca2",
    "en-1024x768-about-app-dpi144": "63e8b612f4ce1f95a13455e2d23b14a6265c1cda3a89d64cbd399a81dc2a5d70",
    "en-1024x768-about-app-icon": "fdffe4ce5a386130824c1b9200bb644d3d67c8f364c5ba6acfe7bd2a92a3f0e1",
    "en-1024x768-about-credits": "13cafa6b4f7be59eae517db508b73519331e17280e6c330df51bcb114467a8ac",
    "en-1024x768-about-credits-dpi144": "9f230fc304d068f5ca839d79dfa8ad17d7bb707d23df7820f057b2ca29ba8b00",
    "en-1024x768-about-general": "ac664e262472d903abd9c2284a43a7c1dc218f5e8d8f9b68a5915d1b91c03082",
    "en-1024x768-about-general-dpi144": "5939043f62aae10357649a2adfc993f6dcb0a973e3a7ae53c56d06accd9cfe14",
    "en-1024x768-about-licences": "ac46f46941f1649c9c9603b250115938afaffd5c870232e4454049be53101eb7",
    "en-1024x768-about-licences-dpi144": "33c6d12c947ab1be3edc984c316fe2319649e219330ced202e2d4a7b1a330c89",
    "en-640x480-about-app": "510347f06862b04d1727c4adda2d79b58dc7348e5d2f1ff5ff7d70c7a208e7a1",
    "en-640x480-about-app-icon": "05110806357d9e93b4f82e578b610e4509ddb762ea6d5b5ace077383846c3c8d",
    "en-640x480-about-credits": "22220f0c1ef7358c9f543cfc626c1cfe3e70c098cff6d841f1b6b9d8dcecb070",
    "en-640x480-about-general": "93794a02d537618888e1bfcbbddc1c2762bff193dcf3269dbcdb46a8f6d209af",
    "en-640x480-about-licences": "9945088858c214f7cd3dc16e5c11fcf8cbadf407519d4567ac44730d58c02a8d",
    "en-800x600-about-app": "fac6a046906e031d81a6954dd1706988af15ca816a37974efc99ec24da42c30d",
    "en-800x600-about-app-dpi120": "198fe6bc0358b57a2d578b6ed31439f2f172864c2f6a4650e118d4fc8e5653ca",
    "en-800x600-about-app-high-contrast-black": "ff6f3b984dd6713b187644af352c0bf9015c223dbe19c4a95bcb4c42c3075cf0",
    "en-800x600-about-app-icon": "e34c268fd22b89a360b3c5e7ab79bf02b789bda23604bd17a4842cc774e75251",
    "en-800x600-about-app-icon-high-contrast-black": "77ae1c6d74065eafbd18593245e81e20470576284646971882ef06d17852b165",
    "en-800x600-about-app-icon-windows-standard": "7b44403f33925b0773ef3bb1b8cbc3b81ae2b1c8990ad31105bcde02485b2920",
    "en-800x600-about-app-windows-standard": "61307c5b98d4b6b6a603ff2dc9a814f4eb7e3a90936728e68911010dd05cdcba",
    "en-800x600-about-credits": "db22df4accc79e998aca789728afdd87c9dc09c90579ef95e9070aacd713ee33",
    "en-800x600-about-credits-dpi120": "2323f513a4d66cd536b8ee77d5e89066061d65a92661e616553ce775e9ca88b0",
    "en-800x600-about-credits-end": "59531dd8b3b852af3111e649a064553fdb04f1663b6674e2b6854d16eb6f9024",
    "en-800x600-about-credits-high-contrast-black": "66bb35db68647ed1500026808ca7373d7c8d82a10839607b3d50bdd7b7bd38ec",
    "en-800x600-about-credits-pgdn": "4997fe15049a57a621f965b2c460d863d82a1cfa97828e34c13e81057033f24e",
    "en-800x600-about-credits-platinum": "d204e2e4f62e27abf5af02ad4a9e3cfd1ac159e3af767af0c31931472872163b",
    "en-800x600-about-credits-wheel": "bb91286bc690533a7acb295593c251e018facc34c0efbe4761221a796b638ac9",
    "en-800x600-about-credits-windows-standard": "d3505ad85d7b60b0291fed71795c6ddb1fd7480f6a2cc7958677e0c4b75746ad",
    "en-800x600-about-focus": "d32af2205bf7f29c5016ae2312da5d0d89a5949abb31c6c6b725048592fa9e45",
    "en-800x600-about-general": "ba74db5fbb0fc97b8b9fac5b6957737f53a97682591b5dec4c8fae27fe97174d",
    "en-800x600-about-general-dpi120": "f0531d404e6e8dd087d555330b2c1b2c3cb37e44009e208af5e78e1c928b5cbb",
    "en-800x600-about-general-high-contrast-black": "e9dbee172a6492896785b641cb3a0d0b4392d02271d1b69bfbf2c6d0c1d0462e",
    "en-800x600-about-general-platinum": "ddcb20bdeb14de325d4072a03dfc71b6824dc1dd322482996a54cf4122c1f973",
    "en-800x600-about-general-windows-standard": "4708be6f46d5dda7ce22b79ae522e8336f650ea0dc24dbfffc0ca49236dd3839",
    "en-800x600-about-licences": "810f9f43703f06310ff00815fe3a2c4a0a3c9e82dcf78f6687a0cfe1a6a7081b",
    "en-800x600-about-licences-dpi120": "9425b531b3d82cbe992c5ee4a6420e9308b5cc1bca98a1dff6d2d819c3b7a855",
    "en-800x600-about-licences-end": "6f5dea36858e68097a61dc685580a10a93768eb40f5777e988630f2fcd368a5c",
    "en-800x600-about-licences-high-contrast-black": "2004d8fc1beb09e6cfe006117813d21e5b0d4f290275b5393cbcf5c077acb1ca",
    "en-800x600-about-licences-platinum": "6b4ca70762d2ea5dcd0a02a634b7e3f5d09f954ef2218f0348dfc3068db6ae85",
    "en-800x600-about-licences-windows-standard": "be52c6a6753b27bd2bf39b0d48a693703efcab43672350c3fed08631844ea794",
    "en-800x600-about-long": "3928a3040d11fa3b6bfd7c8219620d04c7c7a7ef4e0b6d0cf68c367c61978783",
    "it-1024x768-about-app": "066bf38b7a6e43f2ee646c9cbe1cfdde16e64c2d4c57a2504d6424d9df997dfa",
    "it-1024x768-about-app-icon": "c377c8102a2b2b543fc208acd09dcd31e6a10e566b89f06d4c7187da2699d605",
    "it-1024x768-about-credits": "07af6b33be417561151bfc870f2efa14e31e94acb3db239e9f3abd1d120bd7cd",
    "it-1024x768-about-credits-dpi144": "11088b80e7bd6e628813201aeb9334167556ffe17efd94613d4a4725867b389a",
    "it-1024x768-about-focus": "e2eaae29543abb71d49c18c35c96f224cbdfc65444b6d300912e57419d3f2465",
    "it-1024x768-about-general": "bbfa2f59a9d525c7a54eb5f4a139174eee5ce6f8e78a843628a63b382bbac798",
    "it-1024x768-about-general-dpi144": "3b99f09b7d99b2149f029be7e085327ed728c91369617d125d0fbc9692d3e7c2",
    "it-1024x768-about-licences": "90e09c1f226346c2798335b32e5cde52be315c6d3514d92f3038a3c949ded2ad",
    "it-1024x768-about-licences-dpi144": "bda1f148ef8a28a8adc417f91414797bea110ab61ef4ae0042ae28256f136ac2",
    "it-640x480-about-app": "b501bd06099f3db7c33e677bd139b43840e9957ba54077240169af82d1f186db",
    "it-640x480-about-app-icon": "7d41b5a0e37761630058cc6b2a6333b94849b5c09d8e941a99047d2e22f7c073",
    "it-640x480-about-credits": "1ea8e1e4df5a96082847ce4c58f0a18f37577e3d47e7b9db94d5ddadd8e7778d",
    "it-640x480-about-general": "2598aca15132797a7933dc6bfb5e7188bd8778245f5ecce4fcc60a45c2493050",
    "it-640x480-about-licences": "73aacd54268a7c685cb437c0f0fe90e1bbfe76e882a7d196d66d6556a1d7d372",
    "it-800x600-about-app": "fdbd414c7ddcac5ffbb3b5aa41a55fd31fec77a843e31f46b45f8dd51dcd80d6",
    "it-800x600-about-app-icon": "b9e0ecf36c4c7f1ad10fe2d89a0fd205333712f0e188ae96ced08c3ed8854e1e",
    "it-800x600-about-credits": "72fe3ab7a845a2960b1eb5ef99e5aa968b7362cf94a5d8daff7e6b91c9ee273c",
    "it-800x600-about-credits-dpi120": "9fd7a5650bf55b7eb9b61de49bbc0cf92420655c7496a515b6510f0244f14256",
    "it-800x600-about-credits-high-contrast-black": "1b706b13c0f3a7bf6fc21f0422692c24cace7eeff21d55f259a03c07c085098c",
    "it-800x600-about-credits-platinum": "7ae06fe8798b2b24fc5144a5d53e9531f2d195485906b5db565a7d1f4b3e37d7",
    "it-800x600-about-credits-windows-standard": "a9725671148de513161ab2d87b0558ef6b3196ba4c607f93a98807673aebd75f",
    "it-800x600-about-general": "b0a495d12f14daf4dc238f54dbe702edb69942dda549d5dd0f25f55906a12237",
    "it-800x600-about-general-dpi120": "57e72d5566422db3625b4c5865d989b142d08181918845d2fa0d7311e95d4cd0",
    "it-800x600-about-general-high-contrast-black": "533e2e5736d7850d5ad3ee6e108d693be8f6253b8e1bc70300dedcc14a26a023",
    "it-800x600-about-general-platinum": "3209d68c56003ce3955fcf454301217afd8627e2a1b5cb2ae3de7060c4a04581",
    "it-800x600-about-general-windows-standard": "3658de4a5ae798875f4ccebdfc08b61295447c865f351dcae026f4a13426f2dc",
    "it-800x600-about-licences": "0940a7cbde5268481f98c213cc98262a7d8fb47a75f35d2358df0490582461a6",
    "it-800x600-about-licences-dpi120": "e4927da9b292686b30301540d974d2823a1da1aa95b5156681d5f07f5b74e904",
    "it-800x600-about-licences-high-contrast-black": "94a4a12bdd160128744db76eadaa54a1ca9f57aa3888b0241dbb7022c10983d4",
    "it-800x600-about-licences-platinum": "ffcd9cc720d7591320bb337d4dfa3297ffb601ad8291f9a7acbdb6df25e0055d",
    "it-800x600-about-licences-windows-standard": "8745c91bb51d9c4d7fdd5891c3d6bdb3403e638a99dacd130ec1a68c3eaea659",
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

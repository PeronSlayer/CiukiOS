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
# fx-relaudit round 4 (2026-12-19): the 36 Credits and Licences frames re-pinned (CIUKI_RECORD_ABOUT_GOLDENS=1) for the
# XCDROM 2.2 and SHSUCDX 3.08a rows of credits.inc (DOS group). The SHSUCDX name is now the widest, so the Version/License
# column starts 29 px further right (31 px at 120 DPI, 45 px at 144 DPI). Old/new pixel diff: only the list's column header
# and rows change; the 37 General, program About and focus frames keep their pins. A sweep of every list position in all
# 32 list variants found no ellipsized row.
# fx-hostred (2026-12-23): the four 144 DPI Credits and Licences frames (en, it) re-pinned for the nine credits.inc
# rows added since (a6fb973b9, the Chrome9 landing 6f240df21/53bb97a3d/97ab31e1f, 0462bbc03). Old/new pixel diff: only
# the list's scrollbar thumb (882,215)-(896,230), 159 pixels, is 1 px shorter; the other 69 frames keep their pins,
# and with credits.inc as of 0b0e0e020 all 73 frames match the earlier pins.
GOLDENS = {
    # fx-mail round 3: the 36 Credits and Licences frames repinned after review (one more row: RISC OS !Unicode tables)
    "en-1024x768-about-app": "43bc0683c56d2dfd8e1774e06ed433c8ff27f68fd0ef320bd130de73e84bd1a2",
    "en-1024x768-about-app-dpi144": "032fd655eeb281f14cc6ae8dc41a641e3a7a0c6b721d07152722884c985fdf2e",
    "en-1024x768-about-app-icon": "b81374d0be7b9ded2ad18b1981c52f3aa4ebee74a56ded8f3697571c9321ea33",
    "en-1024x768-about-credits": "f40b2c18f20daf3134d3aa30b69f6cf90d5964a01ed3e58a88dbf1a27e18441b",
    "en-1024x768-about-credits-dpi144": "3da665237441218b301a1bf463b06c23b5d2f80b9691b2150c42d1fb952e8825",
    "en-1024x768-about-general": "e54607b558838cd327981c69dede8a79aaa73897b65fc82b7356a551102a5566",
    "en-1024x768-about-general-dpi144": "13c39da8c3529276c7b0808fa268daefb1ef026c973ca13964671a3ee8fc6d6e",
    "en-1024x768-about-licences": "91701cd02ff2dd1ca985636561872ff548be84866bb3081dfbe5cefaa09f5b45",
    "en-1024x768-about-licences-dpi144": "4e0230cedc161eee3259f6cf9620017eec9ad75c0f18f634909cf71f63fede69",
    "en-640x480-about-app": "5f885c044ca36e2fef4373abd577ea8cffb6064a7b130cb4458713bf9084318d",
    "en-640x480-about-app-icon": "349e35abae4d7a13cce332dbfe50ec1725cb8227a3284b034772c59f8db4b288",
    "en-640x480-about-credits": "0aa52f6f7fed520500b0c93691ac44fb467fa518022031be8a47e7dda2672625",
    "en-640x480-about-general": "1723ebb5ff95c78c8a09843d190bead832dd48955bf83c91cfb32ea246c09bb7",
    "en-640x480-about-licences": "7ebbaa298817aaebcaac69aeb439444157f0e847d3c1c72d4408c4700a7415d1",
    "en-800x600-about-app": "ee64e88222447f301cbb93da5fdde6ad986f8c5eb4e93f15dce9fbd2a2c96dac",
    "en-800x600-about-app-dpi120": "e3299ddbececb109bffb67344e6cb5f79793425e780c1fe78010594b504709ee",
    "en-800x600-about-app-high-contrast-black": "37b8b1116ff66ff2af9ad460bf4bea41b69510d73ab3579a1d25d3fe99b17b77",
    "en-800x600-about-app-icon": "7a83e929a89e9581698f37213323ebbb7a1b582061252118ed8f6c93ee0534e2",
    "en-800x600-about-app-icon-high-contrast-black": "f7ed1e970af0f7f35f1c27b9a4475cbd9b8a407fc67a4e8b8178d737cd912f76",
    "en-800x600-about-app-icon-windows-standard": "6577773ea2613d7beddd57033877eb7d5f4dc3eb9d397c9420780f8d3a09a3b8",
    "en-800x600-about-app-windows-standard": "681cb7c82e46dcb80568672af551c76c2af809249b45c5f5f720f339bb33daf4",
    "en-800x600-about-credits": "a44c8299a33bf2538fcc6e7eafdb6af581111c708142def99cb90708d452b2db",
    "en-800x600-about-credits-dpi120": "7070fffcd4660c3da6d3c7b3411e15ce9b4f769f9b1006c734583371bc27a828",
    "en-800x600-about-credits-end": "91206bf7056318ae04df1bd636caec26b5a35ef8c90dcfb46b4002c306bbeb43",
    "en-800x600-about-credits-high-contrast-black": "8661b167053256f108ec904a26035a8a94ad4d9f9cc5fa4f3d3a3b8d9d60c23c",
    "en-800x600-about-credits-pgdn": "ef90f13cf7a8582d0aade9c7736e41ebeb12fc5abd8f608faa70412d9f9ca719",
    "en-800x600-about-credits-platinum": "392126db131c1e0679433a5192eec494ccb02268b91559e023f22d1a336c3457",
    "en-800x600-about-credits-wheel": "afc2f1dda655616ed8b7de885fcac8469c4a360ffbf6fb1c6b8b024255f77560",
    "en-800x600-about-credits-windows-standard": "3d8c1d41fe59fe45377a653f84f5f3620782efe9c82c132bb0e2d92e4c7d5aa0",
    "en-800x600-about-focus": "5b6897d7e20ecce09f75e5bc4dbb54045ad71776b39b8f16ec23169ea90954bd",
    "en-800x600-about-general": "65eccdcbaec32aea0cd0e0fc986e709db85e112fb98bcd3b18df23e83400ee31",
    "en-800x600-about-general-dpi120": "b42da05c58a7d29c0627c1dd3803cbc05a84a8adbd990645cdb59965a9f04733",
    "en-800x600-about-general-high-contrast-black": "21f3dece826d4ff3697adc038ec83460fb5569cdec942a79fdfac199ec99a676",
    "en-800x600-about-general-platinum": "000b206da41b103261f6b9b073fe70cf74fb6154f3e0cb36ac060887f63062de",
    "en-800x600-about-general-windows-standard": "2edbf142488631f28f82c8ee98f4216758b20235a962516c4deba79e3aa9fe42",
    "en-800x600-about-licences": "338b5bef38428509e929eb32a664c44181d2ae56721776e6521422774939527b",
    "en-800x600-about-licences-dpi120": "aa8974ad0af13da86bcf1e8e81802514161afa630129c737cdb4e7b05a292fac",
    "en-800x600-about-licences-end": "8996e820b1a0ab820abe56bbc04e0bcfd20ddb626824f847239445dd88085adc",
    "en-800x600-about-licences-high-contrast-black": "7fc3470845ed77f2b3322a491677ba1b284116c2f6c86bc2b62ca11e08224143",
    "en-800x600-about-licences-platinum": "9df655f7a1244f91cb9c21b28bd1717e5d360fc035cdcc6861a1c0e8e9d77219",
    "en-800x600-about-licences-windows-standard": "fbc77538d8d66992180ea993758762a854c0a331b56d562c18c7eabaa48c18da",
    "en-800x600-about-long": "3158231712464a2edb1d98e3393ee1c968bf31bc2d8fec39b50f961e5ebee46a",
    "it-1024x768-about-app": "72fcb9a7bba467fc1294956e9e6dac95f3da22d2b02df550a9d7f6280cb23e5e",
    "it-1024x768-about-app-icon": "f22facc32696db7bfed9b62e649eda93aadaf901e916d18a1cf40afe5cefae40",
    "it-1024x768-about-credits": "d1ac5878358f0374ae305f83d1dccd7fd8d8b9e5826c0ec0f957172dda9a8e13",
    "it-1024x768-about-credits-dpi144": "00ae00ca4d4cd48fc4e335ffbe0f1416a0ce894e85c2b1045bb5ef265b84185c",
    "it-1024x768-about-focus": "5cb8eb317d6dbfcced3826ad0476ed93cfd6a91b584cff0a4f6b5399900fd9dc",
    "it-1024x768-about-general": "518df4f34343ed1bf8c93840ea996790b067fd21282068d73f2a5193f2dcdd5a",
    "it-1024x768-about-general-dpi144": "eeb105556182180a956c0bc9e0c9135394837ead0f0ae1db39bf2de570426518",
    "it-1024x768-about-licences": "c8803251819175cc4f9580f79183d0254fb438934b8b3ca8c6abb2ee28e20906",
    "it-1024x768-about-licences-dpi144": "b639202b0539563f5b3e1c24aac3359377b3f158865d59acdcf5bb5ed9725113",
    "it-640x480-about-app": "a6983b7c8ac5057568144d27a753a0a4a123b648e56eae73bd5f71f86ce38a06",
    "it-640x480-about-app-icon": "17b4ca05302ae68e3e4da32cd7f290f82572e14ca39a15d61f03ce6a1e67dde1",
    "it-640x480-about-credits": "e372d1e4b157c18ed73de598ddd6236f8432050b44dfd82a5456f4888e92e914",
    "it-640x480-about-general": "130157d164e9f442205e7c0ceb64870fde09c4c23a95c59148512868e5553233",
    "it-640x480-about-licences": "df9ef66f5f0cdef8b48374d1da5f41a60598af11fefbc88230149001b54bf7d9",
    "it-800x600-about-app": "79f559775e0f28712cdd7ca8847efdcc354dca91b158717ed6aec11c73944baf",
    "it-800x600-about-app-icon": "8842b6e72d513cb5711e544c3036a25c693a4e0c301e045c1c334deccdff2c9b",
    "it-800x600-about-credits": "1ce095df4bc8d431073d0d8a4518d917cb85e4da6d28bf2276b48a17a77f3539",
    "it-800x600-about-credits-dpi120": "02af16599ee7ee2746c601f5fbaf245489e052f1aabc77bf9e50a66c958ed5b5",
    "it-800x600-about-credits-high-contrast-black": "871912be6680dacb318a593af799f874dda7f95b068151cc9aead0c46f6c8707",
    "it-800x600-about-credits-platinum": "12c3935bbe3e6b4d0dea5407bf9e83bfb2ba1b71cedfd21ab1c96ba2d436afe2",
    "it-800x600-about-credits-windows-standard": "53cf9999a770c16d91701b2bb96cf5be138cd84cdcc257d1c152f20c32c2cdcf",
    "it-800x600-about-general": "79b67b38be0a444d82ed5abff075a478e9ad340c9c49d00ce86db31c7441b1dd",
    "it-800x600-about-general-dpi120": "6ab9df2b8da8626418c29dde0c77b78772529e4ccc9d55310fbc3fe122f4dd90",
    "it-800x600-about-general-high-contrast-black": "87f3d3ef1c4e0463207afb0e7387a59aa9db39e00b3126d08e0e1730f957341d",
    "it-800x600-about-general-platinum": "095dd00d8516522966621dc1440c95a10fe349bd1a2965127d64ad18f12ab70a",
    "it-800x600-about-general-windows-standard": "b22f9b821196adedee549581a5b16505fe4719ced79420fd4ec377c537527838",
    "it-800x600-about-licences": "ca6d23a42b383a6eafa258c2a8fd8c5cc7519575871d9c9841c304b704491c98",
    "it-800x600-about-licences-dpi120": "50d2b0daa3ae911b2323fe38564bef4c1f4b96bc2cd5f352324dc52dc6c5cfd8",
    "it-800x600-about-licences-high-contrast-black": "9dcaa363438af34fa141961055e9ba53acf09ab507dd19edc248524d8ae7fd0c",
    "it-800x600-about-licences-platinum": "110faa2a50801582995db6a94cc956f6197652999ed8a3fa7bc10ee56d1d0bf9",
    "it-800x600-about-licences-windows-standard": "c610f8ba70c9660c1a126bd5d659eea003f0d13895a26035012e6d1a8964f5f9",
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
        if os.environ.get("CIUKI_RECORD_ABOUT_GOLDENS") == "1":
            path = Path(__file__)
            text = path.read_text()
            for name, digest in digests.items():
                text = re.sub(r'("' + re.escape(name) + r'": ")[a-f0-9]{64}(?=")',
                              lambda m: m[1] + digest, text)
            path.write_text(text)
            GOLDENS.update(digests)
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
        for passed in ("About keyboard", "About lists", "About actions", "About focus damage", "About placement", "About protocol", "About program", "About v3 wire"):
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
                     "Display adapter: S3 Graphics SuperSavage/IXC 1014", "Screen mode: 800 x 600, 32-bit color",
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
        self.assertIsNone(re.search(r"MIT license", ui))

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

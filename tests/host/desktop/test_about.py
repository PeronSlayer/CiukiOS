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
GOLDENS = {
    "en-1024x768-about-app": "0ffc603bf14d15eb79820ff6fff2bb8006128e88182d080a5825efe7da4cb278",
    "en-1024x768-about-app-dpi144": "6c5f79b976748ccbb90866065c5875f545322c756ea923ba5b6f13190b4e68a2",
    "en-1024x768-about-app-icon": "4c105570f164e6315ddd62fc2cf90b92737c00c68729d30e58299d2b451aa154",
    "en-1024x768-about-credits": "13cafa6b4f7be59eae517db508b73519331e17280e6c330df51bcb114467a8ac",
    "en-1024x768-about-credits-dpi144": "e158ad12849bc0b0c2f3d477e5c2183a1b3cc76e1b31b8ef77b27d64b7d752a5",
    "en-1024x768-about-general": "7ad391f1075345ca74d30b01412b4147f6359727a0675c4f4a462f911122fb56",
    "en-1024x768-about-general-dpi144": "4c1ad902a8dd9c8ad547013919420537290db67ab064147d716494f0aaf5a203",
    "en-1024x768-about-licences": "ac46f46941f1649c9c9603b250115938afaffd5c870232e4454049be53101eb7",
    "en-1024x768-about-licences-dpi144": "982c7d02dc3e6fd0c98322c3d61f141e717fdf2d5e6e7dd3beb590cf5e8ceba1",
    "en-640x480-about-app": "9929ebb2dee5a0287ae65ded9846a80df1ad19f18f2e5a9a2f5711ab18e74dde",
    "en-640x480-about-app-icon": "b515c8251b69ab2c0df7632930b45c2ad6f9dd63633da59ecb2b15f2dd529940",
    "en-640x480-about-credits": "22220f0c1ef7358c9f543cfc626c1cfe3e70c098cff6d841f1b6b9d8dcecb070",
    "en-640x480-about-general": "63980820191bc88a5c3224cc0849c6f300913e2b5e5a688841b611666cbd47d9",
    "en-640x480-about-licences": "9945088858c214f7cd3dc16e5c11fcf8cbadf407519d4567ac44730d58c02a8d",
    "en-800x600-about-app": "7a54ee9edef626f9fd877465830c6e5a2653f4cb5230f8ceebdad466b51d8619",
    "en-800x600-about-app-dpi120": "67ce5cf8479450987973850133182136077020a20a9b6e315add90751c30bfed",
    "en-800x600-about-app-high-contrast-black": "877a449ff583da07be79a1cf9c4f7175b1fcf25352d459eae11221774b44d9e3",
    "en-800x600-about-app-icon": "a9b21daa29b930aaba37bc5f0eace06a7a386046477ae689d458dcea355a2f9f",
    "en-800x600-about-app-icon-high-contrast-black": "989884b92c292a32be30aeb0df619a6b43358b43d9542f656567975f47fe5f6c",
    "en-800x600-about-app-icon-windows-standard": "527afae7c036f0e14e069c2918bef75bb6c9b3e1cf014d1bc87db12cec3762c1",
    "en-800x600-about-app-windows-standard": "d51cf079bf5ef9f54594532522a98d3584ad5c33ff6336da405ca0e2f25f5eaa",
    "en-800x600-about-credits": "db22df4accc79e998aca789728afdd87c9dc09c90579ef95e9070aacd713ee33",
    "en-800x600-about-credits-dpi120": "7e602347d739d6519de4d9e2fa4f4a93490b5bc7e8f229287feca558a794e486",
    "en-800x600-about-credits-end": "b009d8f4e0369702cef7b8b6cf47686d07a957edf7768536b562d2914c502bc3",
    "en-800x600-about-credits-high-contrast-black": "66bb35db68647ed1500026808ca7373d7c8d82a10839607b3d50bdd7b7bd38ec",
    "en-800x600-about-credits-pgdn": "586bda1c50fce8d683def151b2cabf4f01a62ae99ba66e755dc80b072e1f5286",
    "en-800x600-about-credits-platinum": "d204e2e4f62e27abf5af02ad4a9e3cfd1ac159e3af767af0c31931472872163b",
    "en-800x600-about-credits-wheel": "bb91286bc690533a7acb295593c251e018facc34c0efbe4761221a796b638ac9",
    "en-800x600-about-credits-windows-standard": "d3505ad85d7b60b0291fed71795c6ddb1fd7480f6a2cc7958677e0c4b75746ad",
    "en-800x600-about-focus": "3ae6e3ed4837f1e4e5109f750ca71a1581b05fd83626896d2574cf504f99bca9",
    "en-800x600-about-general": "d727eee45ba8586b1e97eda823707f9ee5e6ebe226ddf0f12c2e275baabcaae3",
    "en-800x600-about-general-dpi120": "d9b09d200431f02da5232bc0ad89469f15d6a3d3dc8ec8d139926124eadb19d2",
    "en-800x600-about-general-high-contrast-black": "70e1c368f98a8d0c71e37dfbe1ca61644e844d11c0aada8aa979e36323fd4d13",
    "en-800x600-about-general-platinum": "e17d09575c4c252057cceab49277fec8d9af3f6858f3199b6ee265911cab1212",
    "en-800x600-about-general-windows-standard": "e9c8db7699a8e0391cf1b97a7efb35879ad197aeb0b9c1680031cf2d6316e494",
    "en-800x600-about-licences": "810f9f43703f06310ff00815fe3a2c4a0a3c9e82dcf78f6687a0cfe1a6a7081b",
    "en-800x600-about-licences-dpi120": "6ffada7defd93bfd1c3fe85cd2d3c632ec3ae951797f04fefb143e9690242f30",
    "en-800x600-about-licences-end": "012aae0045b5a66b3fd5218aba2c56aae7c5205a18bab9fb7af8e616f372cf9a",
    "en-800x600-about-licences-high-contrast-black": "2004d8fc1beb09e6cfe006117813d21e5b0d4f290275b5393cbcf5c077acb1ca",
    "en-800x600-about-licences-platinum": "6b4ca70762d2ea5dcd0a02a634b7e3f5d09f954ef2218f0348dfc3068db6ae85",
    "en-800x600-about-licences-windows-standard": "be52c6a6753b27bd2bf39b0d48a693703efcab43672350c3fed08631844ea794",
    "en-800x600-about-long": "eca3eb3b61f1f01e7892ab38c7065f8fc19da8b666f6d1c818f3c262553a102b",
    "it-1024x768-about-app": "cdde0704d61491be8ec63ae4800e68626f06c16c67d46e74a62ae020a6936c27",
    "it-1024x768-about-app-icon": "2b6dd14b97fdef48a33434a013361413afe7ed16ce0aba02adb37a738324d3e0",
    "it-1024x768-about-credits": "07af6b33be417561151bfc870f2efa14e31e94acb3db239e9f3abd1d120bd7cd",
    "it-1024x768-about-credits-dpi144": "5b5bbe1dac1c67971c3ad643f9c31e8e5c0826b60cc7b6eff783d72ecf2ca369",
    "it-1024x768-about-focus": "ac1a9eb1cb367958de504825d6663d01d1d165fd1ff6476e2400122fc5c6b5cb",
    "it-1024x768-about-general": "51af210f0a62e172e7f029a9b7c59faeccdcc4b548284ffe81791302194856ab",
    "it-1024x768-about-general-dpi144": "2e9c4cfc487dcc431ff6f60aeb186fe29ab142768ecb337a26ab306efed1cabb",
    "it-1024x768-about-licences": "90e09c1f226346c2798335b32e5cde52be315c6d3514d92f3038a3c949ded2ad",
    "it-1024x768-about-licences-dpi144": "22482713c6c4a6653ac5cc930f9cd56308f2cbbb2004efeb0285f19e5e2da0a5",
    "it-640x480-about-app": "6d8cd17993623d4594db4e289afc38a4ee5b5d1ff55ea06886dc51eaa698b8a1",
    "it-640x480-about-app-icon": "6411611245e8280e9d20b98d59052ef8dc53f97f16788825c9754038aeeb36c6",
    "it-640x480-about-credits": "1ea8e1e4df5a96082847ce4c58f0a18f37577e3d47e7b9db94d5ddadd8e7778d",
    "it-640x480-about-general": "035b2e33f989ac63dd14c130242e83459d8102ee1599cb36464d0b85422f0029",
    "it-640x480-about-licences": "73aacd54268a7c685cb437c0f0fe90e1bbfe76e882a7d196d66d6556a1d7d372",
    "it-800x600-about-app": "25d8c234ec9b0117ef0798385d5cc80ed7382c7beebc831c70ba0f9d684a961a",
    "it-800x600-about-app-icon": "3a4a91ddd32021933892ea68920b93379edc52be15211e123f285680f0814bf6",
    "it-800x600-about-credits": "72fe3ab7a845a2960b1eb5ef99e5aa968b7362cf94a5d8daff7e6b91c9ee273c",
    "it-800x600-about-credits-dpi120": "d536f773c40747ade9f7ac9f5264858d323a5528a2b87cd0683fcc5bc5491a1e",
    "it-800x600-about-credits-high-contrast-black": "1b706b13c0f3a7bf6fc21f0422692c24cace7eeff21d55f259a03c07c085098c",
    "it-800x600-about-credits-platinum": "7ae06fe8798b2b24fc5144a5d53e9531f2d195485906b5db565a7d1f4b3e37d7",
    "it-800x600-about-credits-windows-standard": "a9725671148de513161ab2d87b0558ef6b3196ba4c607f93a98807673aebd75f",
    "it-800x600-about-general": "638967a39b21044978f838dd7f0a7714ec61189d07c8445cf782c2845a83fc94",
    "it-800x600-about-general-dpi120": "10113c4022b3d39b128d7d990b1985e6aa82a46b4194bedf63a416be6b2a8607",
    "it-800x600-about-general-high-contrast-black": "4c4ed4dcf36e346a47e1230f61fb67e71a791715bff594b52043fd392f5e2fed",
    "it-800x600-about-general-platinum": "b6494b1d54ce5add934e994461df2a1623c054cc579aad3093071aa700db28e7",
    "it-800x600-about-general-windows-standard": "c3088e6ffce4d5ad0169f19d55dd393d14c5c1679f08b0659f10d3833239c352",
    "it-800x600-about-licences": "0940a7cbde5268481f98c213cc98262a7d8fb47a75f35d2358df0490582461a6",
    "it-800x600-about-licences-dpi120": "d52d88674b30d1b3c2c26dc003a924dab6d388b4dd14c08c83ef1ce645afe832",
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
                     "Cache: L1 16 KB data + 16 KB instruction, L2 512 KB", "Memory: 511 MB, 402 MB free",
                     "Display adapter: S3 Graphics SuperSavage/IXC 1014", "Screen mode: 800 x 600, 32-bit colour",
                     "Sound: Realtek AC97 Audio", "Network: Intel PRO/100 Network Connection", "Disk C: 4.3 GB free of 6.0 GB", "Up time: 0:12:34"):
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

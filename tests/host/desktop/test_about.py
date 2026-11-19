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
GOLDENS = {
    "en-1024x768-about-app": "4e802e85ee10c4cb3304be952177ae14d8aa85363662b0a9102333388ee466df",
    "en-1024x768-about-app-dpi144": "421141aae0a773c81decf98adf50513d31f58a4e9606b8d92d055ff5f5f0373e",
    "en-1024x768-about-app-icon": "dbdddc9f273ef59790031b66a5d929871790e89c1febf5191d48df256def2718",
    "en-1024x768-about-credits": "b739ff1bd5d5a3b9c2298e850eff31b51f9e4ba1625fb7dca64eef87a6e3e465",
    "en-1024x768-about-credits-dpi144": "72c106fac5dd65a8f62e485ed3c0c2965fff59fe62296794b4e2fa4c6c43c79e",
    "en-1024x768-about-general": "65a2430a60577f1da19f1f421c3d00d85167d8195d4b57cf7248eff0e0690be9",
    "en-1024x768-about-general-dpi144": "b3b6c12ba91b38d3b5700f4867a5f4d91e4b0204236255a4e8b90e335175667d",
    "en-1024x768-about-licences": "3f36563e1fab8b5e0ef2aff74f50851fd90bf021e99b6db36299408a190aa31e",
    "en-1024x768-about-licences-dpi144": "882d8859a82ed9efa8350321608d0837f6c6cb502bb70cc7fa6e14c99e3c8f1f",
    "en-640x480-about-app": "e49beffce5dbea55b3ff94b5fefc19540f1becc95e5e41b124753b3766f1fc04",
    "en-640x480-about-app-icon": "171e98357c1f7256c5af677ef1e06e65f1f4a2ea33116235319ddb90a5847cbc",
    "en-640x480-about-credits": "b2d35900e3fe0a0cc201bfaff8591d0e1662998721fc52d43ad1f0a4756c14e7",
    "en-640x480-about-general": "d8e3d3e0897232b33df60fea1f3772eb4f1539d52c51de82bd2097faa4869757",
    "en-640x480-about-licences": "339ef13de89b0503e287ff50ba188afd1406fc011999fc157a213ae173bd1c34",
    "en-800x600-about-app": "f3b84655854ccf976f90f67bfab2d51f64a6b7595b715ebc9796db8b4669b023",
    "en-800x600-about-app-dpi120": "cb91f521f97eb0a964bee1f1ba4ac014507314c5de444a33fd485952b92f599a",
    "en-800x600-about-app-high-contrast-black": "dacd7f22a36dbf6157911eb27f9d14f86adb7c5d00248b4ff266dfd05004d8bc",
    "en-800x600-about-app-icon": "1607eccb1e9fa6920dd686e8328aaaae7fa393a8510f627f2dc4153b34b54527",
    "en-800x600-about-app-icon-high-contrast-black": "95862e91d2d214f6cea578df27c1889fc5d1fe4478ca6728a92b62a07c37db19",
    "en-800x600-about-app-icon-windows-standard": "873a696102775e3f0760788eb2803a0c28578982037ccd8bd2cd74748e985708",
    "en-800x600-about-app-windows-standard": "087ad21d16abf3a5d3366483e83cd57886a5ddea3b83c70dfa4b299b537d4044",
    "en-800x600-about-credits": "397537bc53f409c297336f5d551ac1a4fd25cddc5cca833d3dbada41efe5d5c0",
    "en-800x600-about-credits-dpi120": "44039766c93c29d56876a994a3f783910a76b1106f66a84765f11ca1adb1ff47",
    "en-800x600-about-credits-end": "7e2d3be984bdf3b0ff936a186151bf74973e9b52664422aaa052d44d9812635d",
    "en-800x600-about-credits-high-contrast-black": "90e47a05d957925dd90bb526294616e4cff50c7b77d4cafa08b280a506d2ba9e",
    "en-800x600-about-credits-pgdn": "a95718cdfe8a10ff7268767743f8eecbde2a18006153feec48bf7d04414e5ef5",
    "en-800x600-about-credits-platinum": "50213cb45f1ca62473eedd66414ea6c37a0d53e3f8cefaa395b60d7bd6016a06",
    "en-800x600-about-credits-wheel": "98b252673c58f4b0334bcfe855d855b76990bbc7f7e862d8349c93c3d81f1102",
    "en-800x600-about-credits-windows-standard": "e75d1a11c285d1269d555946c5a77d7092c4fda74662f0c16a56bf5d5eca72da",
    "en-800x600-about-focus": "0ce31c4d2ff63d3e433396fc725e04cad0eca72583bc3a6d42919f2251274df1",
    "en-800x600-about-general": "37fed9607be0c5f7cb96529e5ac5c7978973f9f3d92a3d8af906993c67cc2211",
    "en-800x600-about-general-dpi120": "9b69890b16b3a29100fd5ae4f458069b316566c44a0e083f4b772702c407dadf",
    "en-800x600-about-general-high-contrast-black": "8e10f3826d3dd7727be101700cb4e014e7fd6481bcc47698f8148447a320de9a",
    "en-800x600-about-general-platinum": "c83ce7c1653858f02acc0858430f06fa427dc61aebef68878a301ec829a38ace",
    "en-800x600-about-general-windows-standard": "c911566154adf598692bf9b15bee48ed42d2e7eb04d60500b554082bab1ab479",
    "en-800x600-about-licences": "4e0462a42670970806660f1b389bc65b44d6ff8757b7417cc8518645652b8d19",
    "en-800x600-about-licences-dpi120": "a7e096f3096c4cce707046dc3b86ba1950fd4775edb3b71846cb06dd5ba17d2c",
    "en-800x600-about-licences-end": "a787a4cb753cd53804a0b5df0c5fd3ed401e49dcb52c890ac17eb5ee7f391b73",
    "en-800x600-about-licences-high-contrast-black": "06b949bacbb4f516a653ad737472fb7806527244ce4cbdb0316bdbe1ac638544",
    "en-800x600-about-licences-platinum": "d60621fe81c72b62c304437e6390f4b5911050ef0a644e94f1322f30cd79b492",
    "en-800x600-about-licences-windows-standard": "c74248571ad3654aa583cc50d333dff084ea8377083aa7987b8d96ae42052ce6",
    "en-800x600-about-long": "4aa23f11ad72840a9c3fb0643c11fdf17ce0b3d35b1e2d7a7f9f4fba624152c2",
    "it-1024x768-about-app": "40a8763e3ab50f003f70c83390e4510ed5ded31a14d28a676cceef47093bff40",
    "it-1024x768-about-app-icon": "78b7733d6916c41ae3cfe8e47170fae6a3bd834556005111aef180b1d06ca1dc",
    "it-1024x768-about-credits": "897a6a44832c11a2472fd4905367833a3dcae7dc3e466a56fc824dde1aad2f35",
    "it-1024x768-about-credits-dpi144": "e0a4673f3bd5a6c104f5d4754d94e1a494f3e5c84ea2bf579f5c302f3abb27b4",
    "it-1024x768-about-focus": "9ae26436fe8e01b1e2ab80ea6259715fc372b2aa751ee17cdf2d16e7ca5261ab",
    "it-1024x768-about-general": "36ec959ce718501d9fce25247a3190007525c53bd7208cb0e9d1a95368b15312",
    "it-1024x768-about-general-dpi144": "10a4df00556c70d0ebf78d300fae61e43ea876c0ba4d4d275606566fe5bc344e",
    "it-1024x768-about-licences": "7ab60f03e70f90a90e928ec16e127240eb0e8acd585fa51be03650fe237d5307",
    "it-1024x768-about-licences-dpi144": "df21dc811bee7f10a9c0609eb3264f375cc92870fa274ee675de13e57b8b380c",
    "it-640x480-about-app": "a4576cfac6566dad9e48c21f4ec51b4a7181b7f813b02184b3f362cb34bcbc30",
    "it-640x480-about-app-icon": "948e299829583d29d4d7e8d8665fee371476c184b07d190c35c8d813a8061383",
    "it-640x480-about-credits": "26e8f9c656bd905684dfba689c977a1995062f00bbab6e0591a8ad2c6fadbce2",
    "it-640x480-about-general": "bce9d3614f56d05f1d44efff74a2edb7de205e4d71ef32e1a6358e55217be905",
    "it-640x480-about-licences": "7e06f9abb435a89cd3c59e450840abf0bec3697796c72cc90a2ebb90fbb35b5f",
    "it-800x600-about-app": "80301a9f9a15625183150c51d9739ff13ff09c2544df28cebfbe44264c48656f",
    "it-800x600-about-app-icon": "7523c746c4b9386422175d2972f14b210bb1f1ce22e60cbedabecaf4e02842c9",
    "it-800x600-about-credits": "6a124b36c65e3a50c716d7ac5ad7f5693b1e501b564c26eb3c36481ecaadd345",
    "it-800x600-about-credits-dpi120": "6648a43b15ad0e7c7da53172a11213e7aadee91a9705a8dd2d7f0e334a282e7b",
    "it-800x600-about-credits-high-contrast-black": "8a8201b8237104adcbbf3039305cf9f0569116baed0806baaabf49c8ed433dc6",
    "it-800x600-about-credits-platinum": "6a31938c4f3e038bea8d7bba0e151ceba75b7b6944b31469a7cc8ca402650c87",
    "it-800x600-about-credits-windows-standard": "b56129973427b6c08cfbae29e6b9da8f05bcc6407c33f2bd2a4f568c1dbf6818",
    "it-800x600-about-general": "b975c07563c3de1a932347ac559dcb7112b0e4bcb4d373ca6bc87922f1f2243f",
    "it-800x600-about-general-dpi120": "39c55b72caadcdd30f7d8608d20008987c4eb4e73c04702881bc010efb3fae06",
    "it-800x600-about-general-high-contrast-black": "fc1fa660a5b7e35b6a48b54bb66ccf0f16a215491bd7eae60b63f33c837dc221",
    "it-800x600-about-general-platinum": "97400b679badf8d6690fc21aba33ef9618b5fa9a843e814a062f227b6ec25b84",
    "it-800x600-about-general-windows-standard": "b658cdee93e017ab5a97743accdc06e4d15bb632529774bd1f080fe4cfc0cb2b",
    "it-800x600-about-licences": "32bbbe652d7d91c53ca7b65bc47d4ed1613199d168c0763afe536e96da31fe4c",
    "it-800x600-about-licences-dpi120": "b4bd151f84d4b2e659a394203f0414934f777c0d7af11ade8610e4a20d8fc095",
    "it-800x600-about-licences-high-contrast-black": "cfe3465c708bca9f7dd0bc5057f8e0555299c7e165c082e19cf8228718834b43",
    "it-800x600-about-licences-platinum": "33b4e8081b94c1ef4f5a6f788984f3906779396043efa195a0eeee02682a69b7",
    "it-800x600-about-licences-windows-standard": "5d824f710df18ecbb9f77e5546cb6c21f56ffa242eac107ad24ebbe34e52b1a2",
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

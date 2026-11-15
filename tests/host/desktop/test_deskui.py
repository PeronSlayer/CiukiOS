"""libdeskui and Files host tests (f2-31). Scratch lives under build/host.

The C harnesses compile the production toolkit, model and Files controller
natively with ASan/UBSan. Rendered frames are pinned by SHA-256: a visual
change must be reviewed and re-pinned deliberately.
"""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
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
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c",
           "apps/libdeskui/menu.c", "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c", "apps/libdeskui/textarea.c", "apps/desktop/compositor.c", "apps/desktop/theme.c",
           "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]

# Reviewed frames (2026-10-11): an unpinned run prints the new digests. Convert
# the harness frames (XRGB8888, 400x300 toolkit, 760x520 Files) to PNG and
# re-pin only after a visual review.
# wt/ui-integ (2026-10-12): Tango store icons (wt/icons) and the ui-look theme, fonts and controls together;
# F2-64 recorded affected transient frames; remaining frames await lead review.
# 2026-10-15 (main after f2-63 + f2-64): pinned frames re-recorded on the combined tree (FreeType text in the f2-64 dialogs), reviewed against the 9a05ab9f renders.
# G16 (2026-10-24): deskui-open and the four Places frames re-pinned for the toolkit Open/Save As (New Folder, List/Details, Files of type).
# F4-30 (2026-10-18): only deskui-open changes for the shared Places pane;
# the four dialog-places-goldens.json frames cover mounted media and Save.
TOOLKIT_FRAMES = {
    'deskui-input.xrgb': '72e8a91f02bdb8b2b5ef0bafe23a9dc1332152aef2280790299cfb5951c16da6',
    'deskui-menu.xrgb': 'a9ffa04ca2ea5565a6a7ca8a99b32dc3c3b3d7e0edba6646be7d7ee31946cea9',
    'deskui-message.xrgb': '23bca4045904f0bdc3311b8578b025328a1baa30b2b202b2f872ec8242f36f41',
    'deskui-open.xrgb': 'f61f579f436666299669297bff40d933716f316fc9a0e04c2acc2aeee214caae',
    'deskui-popup.xrgb': '0d67abb32369b6a755ed7f5247dea1389049a56297cef185087485cd8ec8035c',
    'deskui-progress.xrgb': 'af6ac5d3e8525d71376d9d0768b53a9d45c4b0403e0289a1d2aab3837e7c9b76',
    'deskui-view0.xrgb': '9269da40f4bd59ba2b6331b8382dcd432b1dd1089456a608fbeef7986f823c05',
    'deskui-view1.xrgb': '26cc77326b0cc117215cd2389e275852a86b5a4a34109881bb8bb99e5e05758b',
    'deskui-view2.xrgb': 'dc03906560ba1b1543e63a6d5959f7541d75651eecde32496f6c21eb0d2fc8d0',
}
# G15 help widget frames.
HELP_TOOLKIT_FRAMES = {
    'help-dialog-button.xrgb': 'a6cd36f668060afff27e9250c7a4e377218f18e36ecf56d63ce149afa6b18aab',
    'help-dialog-whats-this.xrgb': '8dcf17399af218f5a5a0aca0d848b3326aff9fce0539db6eb8dea032523a56a2',
    'help-tooltip.xrgb': '08b3246e79f06ba9f6dbcc6e8b27624291927698ce530a64e62c85d95b6f8b42',
    'help-whats-this.xrgb': 'aec0b87a3abead1bf4a49be6f8b4a5e08138d1386dfd1b151db65d96994c04ea',
}
# fx-files-nav: Undo toolbar, Back/Forward arrows, address combo and Arrange Icons menu.
# FM-1: Small Icons in the View menu, the background context menu and its own frame.
# Host frames inspected; the lead reviews these intentional changes at integration.
# fx-integ18: reviewed band-details and replace-prompt with retained partial-batch Undo.
# fx-pins46: Details columns fit their data; all 35 frame pairs reviewed against dd6a10f74.
# fx-bc-fm1: every Files frame re-pinned after review for the Tools menu, the Windows 98 View/Edit order and named Undo.
FILES_FRAMES = {'files-about.xrgb': 'f16bc0fe178db439b1278677e377c60e76544da9f0efb375d9b58a699c72fb8b',
 'files-band-details.xrgb': '0569f0f77dcb922488702425da46a92b369c11ebbf19dd1080f818b6574f0247',
 'files-band-icons.xrgb': '44a1a22453ef4cc95dcca814361f669cb2a2093105bc6598f2268adbb564197e',
 'files-band-list.xrgb': '3aae5827c32f2de0b55b580ea0b198c999c0bb290e0cb808c20995d265d03ca8',
 'files-c-drive.xrgb': '55608172dc813bdedc0703a842535fd0cb43067227818be8b6c8ee5c06dfbf52',
 'files-computer.xrgb': '5c94344417487046aada191ec4b17209668216699ec3f04faf762d80499e0f29',
 'files-confirm-delete.xrgb': '5db1acc7d297615c6047b6c8e0706efa7ec22b9c2ea72a71d3eabd5437e59218',
 'files-context-background.xrgb': 'e80e21d90cb8c8f6e74171acaa532c95cf84bfffe6d4b9c1ce81e2d10c8fb574',
 'files-context-item.xrgb': 'be734bbf2e92bd6293b83d8d5feb7b98f324968d365dbb246d5b00e92646ae95',
 'files-copy-progress.xrgb': '87ae7a96b8acafc57301d520493946547e1511148d40d3ec181bd874f7bb122c',
 'files-cp1-system.xrgb': 'cbdfdd4d5f5627263592876b2f5d46092bf9c6145af5fc6192fb550736da1b8d',
 'files-cp2-new-folder.xrgb': '61ffe2cc6f1a875cb5f360e013410e30b1709d66a57f4c69f5206848250a6412',
 'files-cp3-renamed.xrgb': 'd223541c2abe50a0b4722335cc449b76919b0761d0ce1adf2cab27b0068095c3',
 'files-cp4-copied.xrgb': 'a29a7a7d36498442b7665cc81d115d5bd4dbd7fc2f4933d00f51eada0b14e89f',
 'files-cp5-deleted.xrgb': '8f1af567632ef783c84d8c90f04682ec9de17a1ba8a662bbcdfffc6ef5444898',
 'files-drop-target.xrgb': '6248f3b100be038abdd4c4c739c67c3b68246ecd3ee68286421ea6663a2f8444',
 'files-empty-cd-computer.xrgb': 'f428324ae0aafc93c869ed0f5a616b753b5018b15252bf549646a26c2af393f6',
 'files-empty-cd-insert.xrgb': 'f87c7bd1085e8559ac67413ac3231b983f83f3856d927160c044b5deb30a779f',
 'files-help.xrgb': '91f66affc83ab3ecbfdde2123b5fe85a1888d6b57c3125f31d18ce293bca589c',
 'files-menu-file.xrgb': 'f498f7c54e15200466fb23d328aa44d666b0add481f836cd5f91e3299ea447a8',
 'files-menu-view.xrgb': '07f2738bc7227ef119e14fe28c8f45559b6f2f79b6d93c34df896e4e68dc0a98',
 'files-multi-select.xrgb': 'ec981aa594354e78bf059974973e461f4c43873ebbd5d3edd50cebbbe30ee326',
 'files-programs-icons.xrgb': '89e27179042c6cf023602c6fcf3c7cf6e051980bf597b386204e8061a71e5ed1',
 'files-properties.xrgb': 'ea0823e5736f387126836cf3c6fcea6f856af610be3462159a2268d60966c748',
 'files-rename-error.xrgb': '4de870da832ce6a0aee2fc7cc5e129586fd83a1b7194378b86d41df1ac8a5a76',
 'files-replace-prompt.xrgb': 'e33bc3527cc35cdb9f9028dd9368f13a2876efe182f611a9d9bad35234537531',
 'files-root-details.xrgb': '94970029399ae63baf6d9dbbd6e07f78e82faee73995378a26ecbd6c6b0003b0',
 'files-small-icons.xrgb': 'dfe9579686f3c8327c728be2d92b3457ef5e0614790161194e715ddc89af440f',
 'files-sort-size-desc.xrgb': '5f67b01fa819708222c1c9364e8745ffc3d366002006927f0a466382d7ee5bab',
 'files-system-details.xrgb': '01c2e295d79d3b429bd64a6d8a7b876fc9536cd3b14275c3446695c70deca858',
 'files-system-icons.xrgb': 'aba7e44ab24fefcb8db3cf82ae79550956eaa2a3e8c4908866d56ba9d53106f3',
 'files-thumbnails-band.xrgb': 'a21ff419beb3c44ee0a42f07b3a6e47aec3ebfe2da95b434b185f0bf2bd724c5',
 'files-thumbnails-pending.xrgb': '9c8217efd6ffb76d476b27260ad65cd6f0ebfa8b08953eac8bdd5af9390b74e7',
 'files-thumbnails-ready.xrgb': '66b887a09ce870ac3b37d90c143779181315c76c41805c02899b676ad2984739',
 'files-tree.xrgb': 'f1a5f1d659d87942ab13efc7ee1db3985a1834a0a6c0c052ba23c0e7f47b9b95'}

# Shared marker for frames awaiting visual review.
PIN = "PIN-FROM-FIRST-RUN"

# fx-os-filesnav: reviewed Files, navigation and property frames include Favorites.
# fx-bc-fm1: re-pinned after review (Tools menu in the bar; surface-favorites now opens the Favorites menu).
# G6: reviewed property sheets, drive pie/counting, Version and Attributes;
# fx-dosfull: a DOS program's Screen page (Usage); fx-pif: its button to the other PIF pages
# (reviewed 2026-10-29: the button sits below the Usage group, inside the page).
# fx-pins46: reviewed Properties backgrounds with fitted Details columns; sheets unchanged.
G6_FRAMES = {'g6-attributes.xrgb': '41584842e853523e14193750d36d576ee6c6473ff98dc1d5ef83d51a5df23d8f',
 'g6-counting.xrgb': '0cd3618f09483f5375e02b0cac6ff3c3589070b55be46f6eab65bd9e28072515',
 'g6-dos-screen.xrgb': '9b485a235d0109104bb78b4dc1ea9ad7e3bf9b3020403fce96d783870f98a564',
 'g6-drive.xrgb': '624ba1a80234ee46c7068a346eb14e444e2b6ce6cb07690f71dcfa6da28dd13c',
 'g6-file.xrgb': 'bbf1c277eea3fd1344187a14ecdeafbf30509b7e179e40308a863739474c5489',
 'g6-folder.xrgb': '6b240498fabd6063bfe8b270b9e8eec516a0e94cfc1331491ef7c0833e9e4b53',
 'g6-script.xrgb': '15a02956f0f084ca4befa488131f86a70f1d5cb6a77f3b2880152d09f95e582d',
 'g6-sharing.xrgb': '7a5cf9e7407090705ba373f5b24d6dbd1eb85c0a80296829a64ae1970219f1bd',
 'g6-tools.xrgb': '1d199977b8e814b922739e828e5e6853d30c534cc09f6526c116b6fffa1a6303',
 'g6-version.xrgb': 'e80d9d036849abffabef7658712288c9ed3e0ccea0caddd475257e9f1e5d2331'}


# fx-files-nav: keyboard/mouse popup and warning frames, inspected before pinning.
# fx-pins46: reviewed against dd6a10f74; fx-accountsui fits Details data columns.
NAVIGATION_FRAMES = {'navigation-arrange.xrgb': '65a93679489b4cbba893fa69f65d42a37927d3edc5faac3fdf2b34fbdd0ae6db',
 'navigation-back-history.xrgb': '58c97a946037fde6f3b11017dfa02dc4f47c2d5b31d1ff27f9f50a46fd31eba3',
 'navigation-completion.xrgb': '20f8eb03701eb97c9400977ec3ed7010edffd3d925ad11da711f116c80ef18cf',
 'navigation-extension-warning.xrgb': '48ee031569427cb1d3438a0263c053af2f97c850361ce3f72ac7e2fcdde16cbb',
 'navigation-manual-icons.xrgb': '0ac4eb7fa1426eae8c1e3de83112881fba49d0cf63052df0eaeef9af3a7997d9',
 'surface-cancel-expansion.xrgb': 'c3db4bba6c90c7cf08c603dab48bd7347444c659c924e24c68001724e9ecd87e',
 'surface-computer-icons.xrgb': 'b40258f9515b68b2667fc5481f5686c254a17f7581c4a2beb3496f9de461a0ce',
 'surface-computer.xrgb': 'afee0e284d7eb9a9b0130b3d4a58df5bc95dbd64cf5767c263b0aa085c8467c3',
 'surface-expand-all.xrgb': 'b82c4356c423e99d2b51ac25dcea653ad788dfaf14b246baf35d02bf5f26d683',
 'surface-expansion-pending.xrgb': 'c3db4bba6c90c7cf08c603dab48bd7347444c659c924e24c68001724e9ecd87e',
 'surface-expansion-resize.xrgb': '32bc5f2231bc1e5bbcdf9cabf79f1abbcab9beab2f1e0f7f1d8cfaba5e699144',
 'surface-explore.xrgb': '97bf072731129260d53b281fd5dc8a86f15952d3e7ecb94799dd7e4611c663f9',
 'surface-explorer-bar.xrgb': 'f397e9b0b73a8ea3c0f3150a5b645103d64e7383d02631ef1724dde87aaa2197',
 'surface-favorites.xrgb': '677343fdce50d6c3ad8eb3724a1f38e5953746994e4eb4c9dbf7e6794f89f21e',
 'surface-hidden-bars.xrgb': '879f4d5ec58ef2a7517fd9cebd04167a99a039b3e37ae5680dca054284bf5603',
 'surface-open.xrgb': 'bb93034e88e1c602f134210cb317cea9a81b9054ca7ea95dc4482ed4372b15d6'}


def assert_pins(test, actual, pinned, label):
    test.assertEqual(sorted(actual), sorted(pinned))
    fresh = {k: v for k, v in actual.items() if pinned[k] == PIN}
    if fresh:
        print(label, PIN, json.dumps(fresh, indent=1, sort_keys=True))
    test.assertEqual({k: v for k, v in actual.items() if pinned[k] != PIN}, {k: v for k, v in pinned.items() if v != PIN})


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


ICONS = load("deskui_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")


class DeskuiTests(unittest.TestCase):
    portrait = None

    @classmethod
    def setUpClass(cls):
        cls.parent = ROOT / "build/host"
        cls.parent.mkdir(parents=True, exist_ok=True)

    def run_harness(self, name, sources, *args, frames=False, cflags=()):
        if "apps/files/vfs.c" in sources:
            sources = [*sources, "apps/files/smb_client.c"]
        with tempfile.TemporaryDirectory(prefix=name + "-", dir=self.parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            if name == "native-startup":
                env['ICONS_IO_LIMIT'] = '65536'  # guest regular-file short transfers
            binary = folder / name
            include = folder / "include/ciuki"
            include.mkdir(parents=True)
            headers=("channel.h", "surface.h", "media.h", "fileinfo.h", "spawn.h") if name=="files-launch-transport" else ("channel.h", "surface.h")
            for header in headers:
                shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / header, include / header)
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            *cflags, "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/files"), "-I", str(ROOT / "src/kernel/include"),
                            "-I", str(folder / "include"),
                            *ICONS.defines(), *(str(ROOT / s) for s in sources), "-o", str(binary)], check=True, env=env)
            output = folder / "frames"
            output.mkdir()
            extra = [str(a(folder)) if callable(a) else str(a) for a in args]
            result = subprocess.run([str(binary), *([str(output)] if frames else []), *extra],
                                    env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            stdout = result.stdout + (result.stderr if name in ("files-transfer", "native-startup", "files-operations-regression") else "")
            if name == "native-startup":
                identity = re.search(r'STARTUP identity (pid=\d+ window=0x[0-9a-f]+)', result.stdout)
                self.assertIsNotNone(identity, stdout)
                for record in ('[deskui] startup', '[files] startup', '[deskui] first-frame'):
                    self.assertEqual(result.stderr.count(record+' '+identity[1]+' '), 1, stdout)
            print(stdout.strip())
            if name == "files-ui":
                from PIL import Image
                review = ROOT / "build/f2-36"
                review.mkdir(parents=True, exist_ok=True)
                for stem in ("computer", "c-drive"):
                    raw = (output / f"files-{stem}.xrgb").read_bytes()
                    Image.frombytes("RGB", (760, 520), raw, "raw", "BGRX").save(review / f"files-{stem}.png")
            digests = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(output.glob("*.xrgb"))}
            for p in output.glob("*.xrgb"):
                width, height = (760, 520) if name in ("files-ui", "files-transfer") else (400, 300)
                if p.with_suffix('.size').exists():
                    width, height = map(int, p.with_suffix('.size').read_text().split())
                capture(p.stem, p.read_bytes(), width, height)
            return stdout, digests

    def check_frames(self, actual, pinned, label):
        if not pinned:
            print(label + "_FRAMES", json.dumps(actual, indent=1, sort_keys=True))
            self.fail(label + " frames are not pinned")
        assert_pins(self, actual, pinned, label + "_FRAMES")

    def test_update_regions_and_scroll(self):
        self.run_harness("update-regions", ["tests/host/desktop/update_regions_test.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"],
            cflags=("-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-pthread"))

    def test_toolkit_widgets_and_frames(self):
        _, digests = self.run_harness("deskui", ["tests/host/desktop/deskui_test.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c",
            "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c", "tests/host/desktop/resize_client_test.c"], frames=True)
        self.assertEqual(len(digests), 9)
        self.check_frames(digests, TOOLKIT_FRAMES, "TOOLKIT")

    def test_keyboard_navigation(self):
        stdout, _ = self.run_harness("tabnav", ["tests/host/desktop/tabnav_test.c", *TOOLKIT])
        self.assertIn("PASS fx-tabnav", stdout)

    def test_help_toolkit(self):
        """G15: tooltips, F1 WM_HELP, What's This?, the dialog ? button and the LAUNCH of CiukiOS Help."""
        stdout, digests = self.run_harness("help-toolkit", ["tests/host/desktop/help_toolkit_test.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c", "apps/libdeskui/clipboard.c",
            "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"],
            frames=True, cflags=("-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-pthread"))
        self.assertIn("PASS G15 libdeskui help", stdout)
        self.check_frames(digests, HELP_TOOLKIT_FRAMES, "HELP_TOOLKIT")

    def test_dialog_places(self):
        sources = ['tests/host/desktop/dialog_places_test.c',
                   *(s for s in TOOLKIT if s != 'apps/libdeskui/dialog.c')]
        _, digests = self.run_harness('places', sources, frames=True)
        expected = json.loads((ROOT/'tests/host/desktop/dialog-places-goldens.json').read_text())
        self.check_frames(digests, expected, 'PLACES')

    def test_common_controls_and_dialogs(self):
        """G16: combo box, trackbar, up-down, tooltips, edit undo, Open/Save As, Font, Color, Browse for Folder, Find and Replace."""
        stdout, digests = self.run_harness("common-dialogs", ["tests/host/desktop/common_dialogs_test.c", *TOOLKIT], frames=True)
        self.assertIn("PASS G16 common controls and dialogs", stdout)
        expected = json.loads((ROOT / "tests/host/desktop/common-dialogs-goldens.json").read_text())
        self.check_frames(digests, expected, "G16")

    def test_files_slow_listing_responsive(self):
        stdout, _ = self.run_harness("files-async", ["tests/host/desktop/files_async_test.c",
            "apps/files/app.c", "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"])
        self.assertIn("PASS Files worker", stdout)

    def test_files_transfer_worker(self):
        stdout, digests = self.run_harness("files-transfer", ["tests/host/desktop/files_transfer_test.c",
            "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c",
            *(f"apps/desktop/{n}.c" for n in ("client", "input", "shell", "autoplay", "autoplay_content",
                "settings", "power_policy", "settings_io", "wallpaper", "keymap", "folder"))], frames=True,
            cflags=("-include", str(ROOT / "tests/host/desktop/replay_base.h")))
        self.assertIn("PASS Files transfer worker", stdout)
        self.assertIn("[files] job=copy progress items=0 bytes=0", stdout)
        self.assertIn("[files] job=copy cancel", stdout)
        self.assertRegex(stdout, r"\[files\] job=copy done ms=\d+ bytes=0 rate_kbs=0 errors=1")
        expected = json.loads((ROOT / "tests/host/desktop/transfers-goldens.json").read_text())
        self.check_frames(digests, expected, "TRANSFERS")

    def test_files_external_writer_idle(self):
        def directory(folder):
            path=folder / "writer"; path.mkdir(); return path
        stdout, _ = self.run_harness("files-idle", ["tests/host/desktop/files_idle_test.c",
            "apps/files/model.c", "apps/files/transfer.c", "apps/files/vfs.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"], directory)
        self.assertIn("PASS Files idle", stdout)

    def test_find_files(self):
        stdout, digests = self.run_harness("files-search", ["tests/host/desktop/files_search_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"], frames=True)
        self.assertIn("PASS G7 model", stdout)
        self.assertIn("PASS G7 UI", stdout)
        self.check_frames(digests, json.loads((ROOT / "tests/host/desktop/find-goldens.json").read_text()), "FIND")

    def test_files_version(self):
        stdout, _ = self.run_harness("files-version", ["tests/host/desktop/files_version_test.c", "apps/files/vfs.c", "apps/files/model.c"])
        self.assertIn("PASS G6 PE Version", stdout)

    def test_files_properties(self):
        stdout, digests = self.run_harness("g6-properties", ["tests/host/desktop/files_properties_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", *TOOLKIT], frames=True)
        self.assertIn("PASS G6 Properties", stdout)
        self.check_frames(digests, G6_FRAMES, "G6")

    def test_files_cleanup(self):
        stdout, _ = self.run_harness("files-cleanup", ["tests/host/desktop/files_cleanup_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/model.c", "apps/files/vfs.c"])
        self.assertIn("PASS G29 Disk Cleanup model", stdout)

    def test_files_model(self):
        stdout, _ = self.run_harness("files-model", ["tests/host/desktop/files_model_test.c", "tests/host/desktop/fake_vfs.c",
                                                     "apps/files/model.c"])
        self.assertIn("PASS Files model", stdout)

    def test_files_native_operation_guard(self):
        stdout, _ = self.run_harness("files-operations-regression", [
            "tests/host/desktop/files_operations_regression_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/model.c"],
            cflags=("-DFILES_REGISTRY_GUARD_TEST",))
        self.assertIn("PASS fx-filesops native undo guard", stdout)
        self.assertEqual(stdout.count("[files] op=rename path=/work/old.txt errno=13"), 2)
        self.assertEqual(stdout.count("[files] op=rename path=/work/old.txt errno=12"), 1)
        self.assertEqual(stdout.count("[files] op=rename path=/work/old.txt errno=32"), 1)
        self.assertEqual(stdout.count("[files] op=rename path=/work/old.txt errno=16"), 3)
        self.assertEqual(stdout.count("[files] op=rename path=/work/old.txt errno="), 12)

    def test_files_registry_transport(self):
        stdout, _ = self.run_harness("files-registry-transport", [
            "tests/host/desktop/files_registry_transport_test.c", "apps/files/registry_transport.c"],
            cflags=("-DFILES_REGISTRY_BROKER_TEST",))
        self.assertIn("PASS fx-filesops registry transport", stdout)

    def test_files_invalid_name_before_guard(self):
        stdout, _ = self.run_harness("files-operations-regression", [
            "tests/host/desktop/files_operations_regression_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/model.c"], "--invalid",
            cflags=("-DFILES_REGISTRY_GUARD_TEST",))
        self.assertIn("PASS fx-filesops validation before undo guard", stdout)
        self.assertEqual(stdout.count("[files] op=rename"), 1)

    def test_files_profile_operations(self):
        for user in ("admin", "standard"):
            with self.subTest(user=user):
                stdout, _ = self.run_harness("files-profile-operations", [
                    "tests/host/desktop/files_profile_operations_test.c",
                    "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
                    "apps/files/transfer.c", *TOOLKIT], user)
                self.assertIn("PASS fx-filesops profile UI", stdout)

    def test_files_launch_transport(self):
        stdout, _ = self.run_harness("files-launch-transport", [
            "tests/host/desktop/files_launch_transport_test.c", "apps/desktop/protocol.c"],
            cflags=("-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"))
        self.assertIn("PASS Files native launch transport", stdout)

    def test_files_navigation(self):
        stdout, digests = self.run_harness("files-navigation", ["tests/host/desktop/files_navigation_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", *TOOLKIT], frames=True)
        self.assertIn("PASS navigation model", stdout)
        self.assertIn("PASS navigation UI", stdout)
        for case in ("presentation", "tree", "Computer", "Favorites"):
            self.assertIn("PASS surface " + case, stdout)
        self.assertIn("PASS missing start folder", stdout)   # fx-menuhold
        self.check_frames(digests, NAVIGATION_FRAMES, "NAVIGATION")

    def test_files_explorer_fm1(self):
        """fx-bc-fm1: Windows 98 Explorer menus/cascades, Tools, toolbar options, Explorer Bars, Favorites, multi-level Undo."""
        stdout, digests = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", "apps/desktop/settings.c", *TOOLKIT, "tests/host/l10n/fit/overlap_test.c"], frames=True)
        for case in ("menus", "Favorites", "toolbar", "Undo UI"):
            self.assertIn("PASS fx-bc-fm1 " + case, stdout)
        expected = json.loads((ROOT / "tests/host/desktop/files-explorer-goldens.json").read_text())
        self.check_frames(digests, expected, "FILES_EXPLORER")

    def test_files_explorer_parity(self):
        stdout, digests = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", "apps/desktop/settings.c", *TOOLKIT, "tests/host/l10n/fit/overlap_test.c"], "--parity", frames=True)
        self.assertEqual(stdout.count("PASS fx-explorer "), 6, stdout)
        self.assertEqual(len(digests), 11)
        self.check_frames(digests, json.loads((ROOT / "tests/host/desktop/files-parity-goldens.json").read_text()), "FILES_PARITY")

    def test_files_explorer_layout(self):
        from unittest.mock import patch
        l10n = load("explorer_l10n", ROOT / "scripts/l10n.py")
        with tempfile.TemporaryDirectory(prefix="explorer-l10n-", dir=self.parent) as tmp:
            l10n.compile_all(ROOT, Path(tmp) / "locale")
            for scheme in ("Ciuki Blue", "Windows Standard"):
                for language in ("en", "it"):
                    with self.subTest(scheme=scheme, language=language), patch.dict(os.environ, {
                            "LC_ALL": language + "_US" if language == "en" else "it_IT.UTF-8",
                            "CIUKI_LOCALE_DIR": str(Path(tmp) / "locale"), "CIUKI_EXPLORER_SCHEME": scheme,
                            **({"CIUKI_FONT_REVIEW": str(Path(os.environ["CIUKI_FONT_REVIEW"]) / (scheme.replace(" ", "-") + "-" + language))}
                               if os.environ.get("CIUKI_FONT_REVIEW") else {})}):
                        stdout, digests = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
                            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
                            "apps/files/transfer.c", "apps/desktop/settings.c", *TOOLKIT,
                            "tests/host/l10n/fit/overlap_test.c"], "--parity-layout", frames=True)
                        self.assertIn("PASS fx-explorer layout", stdout)
                        self.assertEqual(len(digests), 12)

    def explorer_regression(self, case):
        stdout, _ = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", "apps/desktop/settings.c", *TOOLKIT, "tests/host/l10n/fit/overlap_test.c"], case)
        self.assertIn("PASS fx-bc-fm1", stdout)

    def test_files_explorer_reload_favorites(self):
        self.explorer_regression("--reload-favorites")

    def test_files_explorer_reload_links(self):
        self.explorer_regression("--reload-links")

    def test_files_explorer_cache_full(self):
        self.explorer_regression("--cache-full")

    def test_files_explorer_bar_depth(self):
        self.explorer_regression("--bar-depth")

    def test_partition_tool(self):
        stdout, _ = self.run_harness("partition-tool", ["tests/host/partition_tool_test.c",
            "sdk/libdisk/disk.c", "sdk/libdisk/format.c", "sdk/libdisk/sha256.c"],
            lambda folder: folder / "disk.img", cflags=("-I", str(ROOT / "sdk/libdisk/include")))
        self.assertIn("PASS FDISK", stdout)

    def test_backup(self):
        def fixtures(folder):
            # Independent upstream synthetic writer, using only Go's standard
            # library. No network/module resolution or target execution.
            go=folder/"go";go.mkdir()
            for name in ("testqic.go","compress.go"):
                text=(ROOT/"tests/host/qic_reference"/name).read_text().replace("package testqic","package main",1)
                (go/name).write_text(text)
            (go/"main.go").write_text('package main\nimport ("os";"path/filepath")\nfunc main(){for _,v:=range []Variant{Win95,Win98}{for _,c:=range []bool{false,true}{n:="95";if v==Win98{n="98"};n+="-raw";if c{n=n[:2]+"-packed"};b:=Build(Options{Variant:v,Compress:c});if e:=os.WriteFile(filepath.Join(os.Args[1],"reference-"+n+".qic"),b,0600);e!=nil{panic(e)}}}}\n')
            env=dict(os.environ,GO111MODULE="off",GOMAXPROCS="1",GOCACHE=str(ROOT/"build/host/go-cache"))
            subprocess.run(["go","run",*(str(p) for p in sorted(go.glob("*.go"))),str(folder)],env=env,check=True)
            return folder
        stdout, _ = self.run_harness("backup", ["tests/host/desktop/backup_test.c",
            "apps/files/backup.c", "apps/files/vfs.c", "apps/files/model.c"],
            fixtures, cflags=("-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"))
        self.assertIn("PASS Backup", stdout)

    def test_network_objects(self):
        stdout, digests = self.run_harness("network-objects", [
            "tests/host/desktop/network_objects_test.c", *TOOLKIT],
            lambda folder: folder, frames=True, cflags=("-pthread",))
        self.assertIn("PASS Files network objects", stdout)
        self.assertEqual(digests, {
            "dialup-connected.xrgb": "b5d79cf4ed370ac8bc7ba2c1fc2cac86f00cdf9ebfebbab6e00f1509847a1914",
            "dialup-folder.xrgb": "fad08e33f52591e9e729761d62d8114a7ff1e9db5336f02b90178ba68d3f462b",
            "dialup-properties.xrgb": "cd560076e59c0f4701a0cd74e7d256054a6a806d45c38bc692e3d99961c512da",
            "dialup-server-types.xrgb": "a5d79820a84182c8d36f42f40abfec2528cdd5cb54e9ca09550618a1b476e4f0",
            "dialup-tcpip.xrgb": "a8c335c2f62ccb688c47116438d6b7d3b44f8d8d4f479868445b58f2dfede4e0",
            "dialup-vpn.xrgb": "ed094932cd809c38e595e11949d5ad99412a150542d6de47530336a7f5c54a33",   # fx-net-scope: Microsoft VPN Adapter
            "find-computer.xrgb": "3189a0ac0d78761a673b356594511f5607b61092ea0d6eb5d96d0cd18fae6999",
        })
        print("NETWORK_OBJECTS", json.dumps(digests, sort_keys=True))

    def test_files_disk_ui(self):
        stdout, _ = self.run_harness("files-disk-ui", ["tests/host/desktop/files_disk_ui_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", *TOOLKIT], frames=True)
        self.assertIn("PASS G29 disk dialogs", stdout)

    def files_ui(self):
        if DeskuiTests.portrait is None:
            converter = load("deskui_portrait", ROOT / "apps/desktop/convert_portrait.py")
            DeskuiTests.portrait = converter.convert(ROOT / "assets/brand/ciuki-logo.png")
        def portrait(folder):
            path = folder / "ciuki-portrait.xrgb"
            path.write_bytes(DeskuiTests.portrait)
            return path
        def pictures(folder):
            from PIL import Image
            fixture = folder / "pictures"
            fixture.mkdir()
            for ext in ("BMP", "PNG", "JPG", "GIF"):
                Image.new("RGB", (32, 16), (220, 80, 40)).save(fixture / ("Landscape." + ext))
            Image.new("RGB", (2049, 1024), (10, 20, 30)).save(fixture / "Oversized.PNG")   # one column over 2 Mi pixels
            return fixture
        return self.run_harness("files-ui", ["tests/host/desktop/files_ui_test.c", "tests/host/desktop/fake_vfs.c",
                                             "apps/files/app.c", "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT], portrait, pictures, frames=True)

    def test_files_ui_script_and_frames(self):
        stdout, digests = self.files_ui()
        self.assertIn("PASS Files UI", stdout)
        self.assertEqual(len(digests), 35)   # FM-1: Small Icons plus three thumbnail frames
        self.check_frames(digests, FILES_FRAMES, "FILES")

    def test_native_startup_stages(self):
        self.run_harness("native-startup", ["tests/host/desktop/native_startup_test.c",
            "tests/host/desktop/icon_io.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT,
            "apps/desktop/protocol.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c",
            "tests/host/desktop/resize_transport.c", "tests/host/desktop/resize_client.c",
            *(f"apps/desktop/{n}.c" for n in ("client", "input", "shell", "autoplay", "autoplay_content",
                "settings", "power_policy", "settings_io", "wallpaper", "keymap", "folder"))],
            cflags=("-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-pthread", "-Wl,--wrap=pread"))

    def test_files_qemu_script_targets(self):
        """files-qemu-t23 relative moves land on the harness's layout targets."""
        stdout, _ = self.files_ui()
        targets = dict((k, tuple(map(int, v.split(",")))) for k, v in re.findall(r"(\w+)=(-?\d+,-?\d+)", stdout.split("SCRIPT", 1)[1].splitlines()[0]))
        sys.path.insert(0, str(ROOT / "scripts/test"))
        try:
            runner = load("deskui_runner", ROOT / "scripts/test/run.py")
        finally:
            sys.path.remove(str(ROOT / "scripts/test"))
        suite = json.loads((ROOT / "tests/suites/f2-desktop.json").read_text())
        case = next(c for c in suite["cases"] if c["id"] == "files-qemu-t23")
        runner.Actions(case["actions"])
        self.assertEqual(case["profile"], "qemu-t23")
        self.assertEqual(case["checks"]["listing_contains"], ["CIUKI"])
        # 1024x768 (QEMU std VGA mode 0x144); the cursor starts at the centre.
        x, y, clicks, keys = 512, 384, [], []
        for batch in case["actions"][0]["batches"]:
            for event in batch["events"]:
                if event["type"] == "rel":
                    if event["data"]["axis"] == "x": x = min(max(x + event["data"]["value"], 0), 1023)
                    else: y = min(max(y + event["data"]["value"], 0), 767)
                elif event["type"] == "btn" and event["data"]["down"]: clicks.append((x, y))
                elif event["type"] == "key": keys.append((event["data"]["key"]["data"], event["data"]["down"]))
        # Ciuki button, Programs, then the Files row of the Programs submenu (tests/host/desktop/shell_menu.py).
        programs = sorted(set(re.findall(r'"/Programs/([A-Za-z0-9_.-]+)"', (ROOT / "scripts/build_image.py").read_text())) - {"desktop"})
        menu = load("deskui_shell_menu", ROOT / "tests/host/desktop/shell_menu.py")
        menu.check_launch(self, clicks, programs, "files")
        client = (4 + 3, 36 + 24)   # Files moves its frame to 4,36; content below the 24 px title
        expected = [targets[k] for k in ("view_title", "list_item", "places_system", "file_title", "new_folder")]
        self.assertEqual([(cx - client[0], cy - client[1]) for cx, cy in clicks[3:]], expected)
        self.assertEqual(keys[:2], [("f11", True), ("f11", False)])
        self.assertEqual(keys[-2:], [("a", True), ("a", False)])
        self.assertNotIn("a", [k for k, _ in keys[2:-2]])
        after = next(p for p in case["expected"]["predicates"] if p["where"].get("stage") == "after")
        self.assertEqual(after["fields"]["keys"], {"eq": 4})
        digests = [p for p in case["expected"]["predicates"] if p["where"].get("case") == "files-checkpoint"]
        self.assertEqual(sorted(p["where"]["checkpoint"] for p in digests), [1, 2, 3, 4, 5])
        self.assertGreater(sum(b["pause_ms"] for b in case["actions"][0]["batches"]) / 1000, 10)

    def test_icon_manifest(self):
        icons = load("deskui_icons", ROOT / "apps/desktop/convert_icons.py")
        record = icons.check()
        header = (ROOT / "apps/desktop/shell_icons.h").read_text()
        for name in icons.MEMBERS:
            size = icons.size_of(name)
            self.assertIn(f"desk_icon_{name}[{size * size}]", header)
            self.assertTrue(record["icons"][name]["source"].startswith(f"tango-icon-theme-0.8.90/{size}x{size}/"))


if __name__ == "__main__":
    unittest.main()

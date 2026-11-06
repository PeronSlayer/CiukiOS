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
FILES_FRAMES = {'files-about.xrgb': '9acdc53c21b9f454609fad85877f111a9bc39b5499b7a2e232dab045acd365ea',
 'files-band-details.xrgb': '78b5cbdd7e411b1a6341a44c4dd8803c8517f699a653ff6004d776998a4ae01c',
 'files-band-icons.xrgb': 'c3d37e64eaa293dc552486fbf2fca790c8bd72734d9aa9f547351ec00d9f32b8',
 'files-band-list.xrgb': 'c9ffd29119724bd1f44aacc85383b27b8889b8b8d06f3117bb62086a0dab829a',
 'files-c-drive.xrgb': '867b0d7965b0a0905681406e9537b17b42271c1d657add9286064146037ce6c5',
 'files-computer.xrgb': '024bda274fcdb728fc0cc046f6df60c9d3915e6a53b7b0ba9e3f0546507d4425',
 'files-confirm-delete.xrgb': 'cc2fc1d5bfb6ce492e02a89c74d0bce2e7a99f592ea2814a3cc763ca19a107cc',
 'files-context-background.xrgb': '35a574bfb9683ea6d0949e13c1506ae18f23f1d38c51446309cdca7edc29c8ef',
 'files-context-item.xrgb': '5c0778cdef517b1d59ac034612a0c3036a3a0cb9ca50bd11667b2575d89c1a89',
 'files-copy-progress.xrgb': '3d224286c28e9ffbfb1abe8bfbf1cd995ee978a631450f2390e84efa2f428d21',
 'files-cp1-system.xrgb': 'c3f802e6234220f2e1147505512919339346452778459116d4a4898f325a5506',
 'files-cp2-new-folder.xrgb': 'f58570398946778387f332711078d6adeb64e7e75c179811beeac89c69c0e42b',
 'files-cp3-renamed.xrgb': '6aca02d527b9242c8ef4dd34447f637afbc5d209e2924724059b2cb8db573aaf',
 'files-cp4-copied.xrgb': '27e65f8de1a72ccd3ce52c4acc4fa20250c0ca7e81f4765453810f660d0b4c4c',
 'files-cp5-deleted.xrgb': '1f7f641c7754be1869034ce1556d192edf1050f5ed54ed6463c822914fe50112',
 'files-drop-target.xrgb': '4c416cb879ebc8b7fb9af7afd784bfb6d5ae86b9369b8d88eb66a42341cc1e97',
 'files-empty-cd-computer.xrgb': '3e8686da7afccd6e87aea93bf9e24cd8e7b2c65af2369e5b73957fad00ca9767',
 'files-empty-cd-insert.xrgb': 'd017736fbfe9657ca95bddab0559670a842c81d00bd5a279126ddefe65269030',
 'files-help.xrgb': 'b2c24a6dd791cbe59f56d98f9d10fbdd293bbcfe442581804c1e778e2b71eb62',
 'files-menu-file.xrgb': 'fdc63a4967b7164744e43efe68c6c2045737c6cecd95d939f29e196c10838310',
 'files-menu-view.xrgb': '50310fa3c56e2599b0b540ac19af221944a9722bdeebcd1d55da87f285155cbd',
 'files-multi-select.xrgb': '02a5de74b906a7845767f19cc59773f790bd319133ebfd8cca5a4600ae4d4fa7',
 'files-programs-icons.xrgb': 'a4b9af66836a281b9481af6825aa5d2093e6a763c9d76ad6d2048911a4e58d49',
 'files-properties.xrgb': 'eb413e83ffd0ec85e43aae6341389ed99ebcdda3962329c8046c20048e1eee75',
 'files-rename-error.xrgb': '2d50aeda6b63c7ba39ea9a4d66e410e254a7bcc544c70432690a512a9635bc50',
 'files-replace-prompt.xrgb': 'ba88a4185dd17ef441b74f01c0725b1ef827685ab1e52a1151e2b9478f68fe0c',
 'files-root-details.xrgb': 'b0868e3f5936fbf7a486fe043533c8cd9ebffdb0c55f3eaa2e9eff4d59161c4d',
 'files-small-icons.xrgb': '0db82778531d5ba88bc710b35818d2ced1e3d33214385f999c04447c856d7d7d',
 'files-sort-size-desc.xrgb': '10b74345617361dd73de4dfb8115e624ab08a04fe0eb47c43acb02778e9995be',
 'files-system-details.xrgb': 'c0d9c238c0131070ae7cf05eab4e85674720e4bae21093a9c2e020f244aa71a0',
 'files-system-icons.xrgb': '13cbbf364c589aaf54dd15872afc65a769bf512dd4cb8a8f160bbfbd0ddccaa5',
 'files-thumbnails-band.xrgb': '15a49278ff2be0f1e87b5ca0fb8b87be9a1c9b64e0e4376e5ebca43e1cd0d3c9',
 'files-thumbnails-pending.xrgb': '696730cef928682029f020caca3bab5135346167501af4c16e5d0cb3a1490eed',
 'files-thumbnails-ready.xrgb': '224a4ba4a1c90d7b5169cdbdcfbd91a0133fd5848abfa974df04c96d95e5d8c0',
 'files-tree.xrgb': 'ee392d7ba42ec27b1f31ea13515c8b426c8eb8f2427478fc99e05cd15cf12f20'}

# Shared marker for frames awaiting visual review.
PIN = "PIN-FROM-FIRST-RUN"

# fx-os-filesnav: reviewed Files, navigation and property frames include Favorites.
# G6: reviewed property sheets, drive pie/counting, Version and Attributes;
# fx-dosfull: a DOS program's Screen page (Usage); fx-pif: its button to the other PIF pages
# (reviewed 2026-10-29: the button sits below the Usage group, inside the page).
G6_FRAMES = {'g6-attributes.xrgb': '26ea6f48b1c307fee4edcb065c9d811762d0ad6c3cd4132e7bc55f8a6478c94e',
 'g6-counting.xrgb': '108cb787be691df6540e59f45b2a35987037a74594f392f1e07ef071d0c528c1',
 'g6-dos-screen.xrgb': 'ad95cf6975f9fc86bc818305cb8eb3bc705bdceaf7ce8cb2a8705d8532086c48',
 'g6-drive.xrgb': 'fd12d80e863a7fe9dc7d9fe36419a9034c5995d7f1b38ce42169767d6b9842cd',
 'g6-file.xrgb': '8754dc6f5c52b1bc284466092938e6bde0650e506b7e3447b0718c6853915e5a',
 'g6-folder.xrgb': '966784ea4d99fc119b50e0a6bd7098d9d55fc551baae8e2ac9c035474ab46892',
 'g6-tools.xrgb': '7b70b2c0345f6fd78a9f759c58f60cf2036f5d684660cd8099659063a0d50055',
 'g6-version.xrgb': '65a70c3a3b5744ccd63adcc7236f06147768e22e47ab02b7972bc4ca0ba54a74'}


# fx-files-nav: keyboard/mouse popup and warning frames, inspected before pinning.
NAVIGATION_FRAMES = {'navigation-arrange.xrgb': '967b9ef4eea6d854f429d866277874d4ca0b7128b13514297d39686147a42d7e',
 'navigation-back-history.xrgb': '065f06a3121f81972ce3983bd34eb13ff21205665b964a9899c0db648ecb29d3',
 'navigation-completion.xrgb': '5df57997e511e435b3e415213b3c4075809f098933253fffb7c44d831bbeadf3',
 'navigation-extension-warning.xrgb': '7abc3685fcd6324793270e3a0bce411abd298f68a4e1e9fa1e794603f148f6e6',
 'navigation-manual-icons.xrgb': '2939ee170479dce50d1900706b07a8d5ac49cafd2bb90e872fdef225c8858a16',
 'surface-cancel-expansion.xrgb': '0cb8a9d922bfb8a67e7901a3a4c47af68b2e463875fc0cb04f5ecb23c29c5816',
 'surface-computer-icons.xrgb': 'c8e2a124890bc94d24ab0ccb7ef9265863a55e690f6819b97556b44c58df59b8',
 'surface-computer.xrgb': '5aa7f6c58dd1f2901aa01087cde2cd0c3adfa3099ff5d38af321f503eb203a98',
 'surface-expand-all.xrgb': '758c54ebc38b4731e08d7aa54fef2d325d20173c7252a09d9195a0650cc447f5',
 'surface-expansion-pending.xrgb': '0cb8a9d922bfb8a67e7901a3a4c47af68b2e463875fc0cb04f5ecb23c29c5816',
 'surface-expansion-resize.xrgb': 'addc469ea21031637c1afde0282cef0f8d30280bd9eb36b4c88c2e03739b8c3d',
 'surface-explore.xrgb': '86e1fd47694813b6ef3a875f4c721f842fadddb8eae8f5e0c3ff6b263cbbb345',
 'surface-explorer-bar.xrgb': '977e1f9fda89d28f1a4b4d59240ac52188cee103bd8fe018bd1fceb8505e8dd7',
 'surface-favorites.xrgb': 'c9d3839255c865314193fdddac97796bacb937f457b776f50eafea6e0d74a9c2',
 'surface-hidden-bars.xrgb': '5305a8da5020c1137a4b5a0f8693f295982535f47ea43cb2a220f70666136ca4',
 'surface-open.xrgb': '81c80c4f2a3394f74c9b2b31772a606300c529f4f3f00690129640dad0b2267c'}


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
            stdout = result.stdout + (result.stderr if name in ("files-transfer", "native-startup") else "")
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

    def test_partition_tool(self):
        stdout, _ = self.run_harness("partition-tool", ["tests/host/partition_tool_test.c",
            "sdk/libdisk/disk.c", "sdk/libdisk/format.c", "sdk/libdisk/sha256.c"],
            lambda folder: folder / "disk.img", cflags=("-I", str(ROOT / "sdk/libdisk/include")))
        self.assertIn("PASS FDISK", stdout)

    def test_backup(self):
        stdout, _ = self.run_harness("backup", ["tests/host/desktop/backup_test.c",
            "apps/files/backup.c", "apps/files/vfs.c", "apps/files/model.c"],
            lambda folder: folder, cflags=("-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"))
        self.assertIn("PASS Backup", stdout)

    def test_network_objects(self):
        stdout, digests = self.run_harness("network-objects", [
            "tests/host/desktop/network_objects_test.c", *TOOLKIT],
            lambda folder: folder, frames=True, cflags=("-pthread",))
        self.assertIn("PASS Files network objects", stdout)
        self.assertEqual(digests, {
            "dialup-connected.xrgb": "72ef235b30f5ee951e40676a5648d517b42e7bef03a0161d432398870ce1fcdd",
            "dialup-folder.xrgb": "4fead959887a764b1bea2ee458ca9f3d60912778ab2c78ac003ce2116ab21a17",
            "dialup-properties.xrgb": "d3f18dd94662c13632c8f366355d4dcf81d80a589720fcc5e5ea2bf10dc43c45",
            "dialup-server-types.xrgb": "3582fa5fc57bbf19074d890cb0adcba4ee0ea533d2f37b3fbb9681b5f5760e40",
            "dialup-tcpip.xrgb": "a8c335c2f62ccb688c47116438d6b7d3b44f8d8d4f479868445b58f2dfede4e0",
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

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
FILES_FRAMES = {'files-about.xrgb': 'ea5e4a113cc535de849163245cad0287bdf77ccccc6f9236eac0542e02f3d472',
 'files-band-details.xrgb': '660f8a2bee445ed4e3ec8f4673abb47fecf82c69b85266a8824042dfe6ab3ec7',
 'files-band-icons.xrgb': 'fc48b15dea19a7ab9629302ae5f821502695bc47c98ba90126bffab6ec456282',
 'files-band-list.xrgb': 'cca2faa9b2d4f9b909406229206dce40629ecc455504028ecf79fbfe3b9cde3b',
 'files-c-drive.xrgb': '00e24637a88cbe2f90523b88937dee1a4614143f935c5ba19a3ec8b4ba9f469f',
 'files-computer.xrgb': 'e4a472f14f0e1f697eec9a10b68403983b49b58672d05594c00dabad7d56769f',
 'files-confirm-delete.xrgb': 'c7b78cee347ce2fc291a31d5c41a1b4f4773d9f32fe182860c11a627387774f6',
 'files-context-background.xrgb': '8e1472e3be06334b561c77e3c311c1124d38ee794f1de8367266fd72d390fe34',
 'files-context-item.xrgb': 'fcd2c7ee802b9f729b2a1210db0bcf3a9e58f9e6b87c5c8b6ab65d70407b5345',
 'files-copy-progress.xrgb': 'b98aefc70d57dab1b99552daf814372e061d2c11c312b491d0c4c5912a71e650',
 'files-cp1-system.xrgb': 'adae3ec3e11f03d0fd5b3496d1a2d77e517a5969ae70866f071151fde67c791e',
 'files-cp2-new-folder.xrgb': 'b0ce518d1edfe9d788c8b989660d22974a3c9a52b808f00195c3fdb8f045ea83',
 'files-cp3-renamed.xrgb': 'fb9e009e253f937b4e42824f910214f412aca7009ee3e4e8eb951b203f650143',
 'files-cp4-copied.xrgb': '3715a33aea31f96a3ed44256903895e5de38029ef84c9b73520e058495304643',
 'files-cp5-deleted.xrgb': '25bf3aad537d0b6abe6d4f9e590d82c017c7aa261a2dc733a74056e923e8d0a5',
 'files-drop-target.xrgb': 'e29cdbbe1428dd0ca91aff7933224cc4e3843ff025ef1f37725d6bfe51c1880d',
 'files-empty-cd-computer.xrgb': 'd294983e726a9e9b8718e805a7ac47183101949bcc643256089597aea8b91610',
 'files-empty-cd-insert.xrgb': '4c5b653525b92653ee20ad7b34a222256fc42fd24540ef2dbb11b2878af56554',
 'files-help.xrgb': '3095d3fb13608fa285c97ff9479af6e5df2f46cdeb6ddc247203decb6e764607',
 'files-menu-file.xrgb': '84d3bcb61d6801074978068cd919aa70733c899f2c0da5a791cd1a8d1db96123',
 'files-menu-view.xrgb': '16a6ef80d78bfac3096eafe4776ce9cef80fe5fd6d3b5944662aab4ed8685060',
 'files-multi-select.xrgb': '72891041b8996317d42ee005749fde61a0c3029741390353ba33278b7ca7fd54',
 'files-programs-icons.xrgb': '1fb8a8138841c35031f73c5cc287decf363d12a95df969189ae6510102823b59',
 'files-properties.xrgb': '9d90dc19ad4c97284da43b473d7e663579e898d240d26db7121ceb3f346095bd',
 'files-rename-error.xrgb': 'b447d39bed9a6a3b4e97055c645f2409ed15facaa28c90fa0bf2ef20725aa5f0',
 'files-replace-prompt.xrgb': '21bf262f6890c98cee9a3ebeec73bc4d9756f81eee90031632f8867f95e0aaf2',
 'files-root-details.xrgb': '11caf1f47ddf1f04041c4bb47123eeaa2e79fa1767343252d96a760cf8c902d6',
 'files-small-icons.xrgb': '2ae6f3f49120f5d2a158aa45bfaa1b6146e5ab9c49b23e593867eeabe5f68cad',
 'files-sort-size-desc.xrgb': '4b19570de7c5fee2119b6f3b1c0450486c98974d136371374d6f4431d52c5b6c',
 'files-system-details.xrgb': '4f5a17e833dbb422e798b8eef2c684c08b4f65ccbc91453720f60d74e8e4a1f5',
 'files-system-icons.xrgb': '228c0892fffbe815abb4119a783b07e12e82eb0964b4cc9c6e6cac1b6fa30c4e',
 'files-thumbnails-band.xrgb': 'ba371a11afd0c14454e42bad837776cde3ee6f71ea18b4aa959aeaf6efa7b9ca',
 'files-thumbnails-pending.xrgb': 'bd0cd4b730908006eba34d8c999d0ee6430d3b828b5db394e967a5929ff10b72',
 'files-thumbnails-ready.xrgb': '6a58370aac51bff58513015e82be025628773a73b2d2174d34592ce6940c3840',
 'files-tree.xrgb': '6bf48da333e60845a46e6fe0cc314ac4d7c1fb62c1837ebdda7708768eebf648'}

# Shared marker for frames awaiting visual review.
PIN = "PIN-FROM-FIRST-RUN"

# fx-os-filesnav: reviewed Files, navigation and property frames include Favorites.
# fx-bc-fm1: re-pinned after review (Tools menu in the bar; surface-favorites now opens the Favorites menu).
# G6: reviewed property sheets, drive pie/counting, Version and Attributes;
# fx-dosfull: a DOS program's Screen page (Usage); fx-pif: its button to the other PIF pages
# (reviewed 2026-10-29: the button sits below the Usage group, inside the page).
# fx-pins46: reviewed Properties backgrounds with fitted Details columns; sheets unchanged.
G6_FRAMES = {'g6-attributes.xrgb': '8b6b0d36c81ff00ea3dff88f55cbee66128445c3d3da63d8dd1621d93594a835',
 'g6-counting.xrgb': '4376f9d7df309b7ad297990066d28ac681d4437865a8ce0c8e9769914bc130cb',
 'g6-dos-screen.xrgb': '64c5ce683ef5a4a4ac773caa6f7d9fdb569a148ce4f0af376b7978b41d988271',
 'g6-drive.xrgb': '689e68b3790c0bc282133428a7e77a0df3afc900cc6f8e1f37c4e280e18a13e4',
 'g6-file.xrgb': '512211e5a5f08c9b2fd1a24db6abdbd776e9f6bcf6f661a36627b2775d335674',
 'g6-folder.xrgb': '6cda2c8b6cb8a61535bc618e4a506956cc84c0a3bde679a748ad573c4c7b4a94',
 'g6-script.xrgb': 'cd8c5052867acf1bc5cca2ad0970f27373c78320da0f5bc5e0e79f81ff292d61',  # fx-bc-net7 Script page, reviewed
 'g6-sharing.xrgb': 'b47ab1c781436e10f07f8e7682c944bc6c7598b491ec5d4bfdd6d2d267b6291f',
 'g6-tools.xrgb': '5193d960b686082cc57a3ca6b67757ee02b86caa4d13c5d40651c06b9222a07d',
 'g6-version.xrgb': '4316466498693dfed5fa7443397ef3713747c5e79ec923bfe23e84f50bc4fc59'}


# fx-files-nav: keyboard/mouse popup and warning frames, inspected before pinning.
# fx-pins46: reviewed against dd6a10f74; fx-accountsui fits Details data columns.
NAVIGATION_FRAMES = {'navigation-arrange.xrgb': '6fc3959442fbe706bafb750e2d4fef58d2aa23c030e9e10a98b79b131a905fb0',
 'navigation-back-history.xrgb': '7b4ee3082fa40c94f4c47787bb8e2c4bbc798b6067b6a1f88057e114d733d887',
 'navigation-completion.xrgb': 'a84a291f6bc16c69b5353ea81e85d89e2d55c7bf81e387964f122cf3600fbef7',
 'navigation-extension-warning.xrgb': '0a25745240a578fae8fe5dc6bdcf9ed97ba8adf0d76e171f73727b316d7caa2b',
 'navigation-manual-icons.xrgb': '1150457b8a986dbfbfa7c2d58da89c8558caabb0d4cd3b9dedd6d6fded267bb6',
 'surface-cancel-expansion.xrgb': 'b6f0bae6491ae54acd118d350fbf4993570945a3caeffe9dfeafd68406ad4d34',
 'surface-computer-icons.xrgb': '680e57d2a40e5d4e2f768032b51e45f550214a3d3030130bcc2c313bbade92c3',
 'surface-computer.xrgb': 'c2983349995a5580b3a6b1a26ab5b637f50d4d1e27599b38f7ec65641ad4e495',
 'surface-expand-all.xrgb': 'da5beb82f84eeb5621526086a6113c4d7229f3d2af1cea015aee4491c9153b85',
 'surface-expansion-pending.xrgb': 'b6f0bae6491ae54acd118d350fbf4993570945a3caeffe9dfeafd68406ad4d34',
 'surface-expansion-resize.xrgb': '63f15dfe0279760d6102264c112a164f2cbd416c5e90d60c7ad7e6330776eb3c',
 'surface-explore.xrgb': '01c4410be9fdc3970bf75e62481b5efefbbb369e34b0d91445444a7d702804d9',
 'surface-explorer-bar.xrgb': '2b72ed1319cee98c118b0e58661e5f40ce20bdf3bd9bf85271b59daf82ffacac',
 'surface-favorites.xrgb': '4be678b5022970296f9d74d946f0557f402e82f741938a46e8d5b88de638dddf',
 'surface-hidden-bars.xrgb': '879f4d5ec58ef2a7517fd9cebd04167a99a039b3e37ae5680dca054284bf5603',
 'surface-open.xrgb': '63596c33bb6c8c4aa805a35847c5c687c9f27f6c6c37572b8dbf820ff8645b51'}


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

    def test_winhelp_popup_position(self):
        stdout, _ = self.run_harness("help-popup-position", ["tests/host/desktop/help_popup_position_test.c",
            "sdk/win32/user32/help.c", "sdk/win32/services/bytes.c"],
            cflags=("-DW32_HOST_MODEL", "-I"+str(ROOT/"sdk/win32/include"), "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"))
        self.assertIn("PASS Y03", stdout)

    def test_documents_win32_location(self):
        stdout, _ = self.run_harness("documents-shell", ["tests/host/desktop/documents_shell_test.c"],
            cflags=("-DW32_HOST_MODEL", "-I"+str(ROOT/"sdk/win32/include"), "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"))
        self.assertIn("PASS S02 Win32",stdout)

    def test_office_thumbnails(self):
        stdout, _ = self.run_harness("office-preview", ["tests/host/desktop/office_preview_test.c",
            "apps/files/office_preview.c", "apps/wordpad/ole.c", "apps/libdeskui/metafile.c",
            "apps/libdeskui/clipstore.c", "tests/host/desktop/fake_vfs.c", "apps/files/app.c",
            "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT], cflags=("-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"))
        self.assertIn("PASS S32", stdout)

    def test_documents_location(self):
        stdout, _ = self.run_harness("documents-location", ["tests/host/desktop/documents_test.c", "apps/files/app.c", "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT], lambda folder: folder)
        self.assertIn("PASS S02", stdout)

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
            "apps/files/transfer.c", *TOOLKIT], frames=True)
        for case in ("menus", "Favorites", "toolbar", "Undo UI"):
            self.assertIn("PASS fx-bc-fm1 " + case, stdout)
        expected = json.loads((ROOT / "tests/host/desktop/files-explorer-goldens.json").read_text())
        self.check_frames(digests, expected, "FILES_EXPLORER")

    def explorer_regression(self, case):
        stdout, _ = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", *TOOLKIT], case)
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

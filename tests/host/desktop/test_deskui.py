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
from unittest.mock import patch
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
# fx-w98ui (2026-11-15): input, menu, message, popup, progress, view0 and view2 re-pinned after review for the
# design-language list gutter (plain-text rows start under the column caption, no empty icon slot).
TOOLKIT_FRAMES = {
    'deskui-input.xrgb': '833d4dbf7f61a84da24006e5bb644f203f63186de8553ac95539be5aa15d1f81',
    'deskui-menu.xrgb': 'b3cb2e3686ac688a699a0e95bd33936d545c0f0d0b7c29de95727161ccd104f4',
    'deskui-message.xrgb': 'c9fcf655d31c722e5c0ed3f36782cf58ab914d6373600a7a8f1cc7c7ac9d33a4',
    'deskui-open.xrgb': 'f61f579f436666299669297bff40d933716f316fc9a0e04c2acc2aeee214caae',
    'deskui-popup.xrgb': 'dc2bad25cc14e3a8191eff607178b315ff63f76b5352d4a0f84b2e8682d72e90',
    'deskui-progress.xrgb': '05051fda30a7244bd4df8c569daccb75a811e2b783caa6046d4edc4f5b23ee10',
    'deskui-view0.xrgb': 'f9f97342914d1a1652e937a6887561bb4e410261d19fe478d4a3379def15b232',
    'deskui-view1.xrgb': '26cc77326b0cc117215cd2389e275852a86b5a4a34109881bb8bb99e5e05758b',
    'deskui-view2.xrgb': 'f61c16b04aac94a38300e7f84e569ecb439907964b39b608fe2f5ed21ed10e4e',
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
FILES_FRAMES = {'files-about.xrgb': 'bc3e3cd5f74173b2e4d0a5a9874d21bdf301ad07d60f47a52b157ece954245d6',
 'files-band-details.xrgb': '0aa614ad1313620097f21b1f12b947757f7dcddc7f4fa9bf7a33d5072ffc357e',
 'files-band-icons.xrgb': 'db7e838a901e7ecb68cb315da81736cda74b88c6f8754988dc070daa61857ec5',
 'files-band-list.xrgb': '257f190d949959b83721f9600432a30e068439e8538a0cdcc8168d6c61276da8',
 'files-c-drive.xrgb': '79fcbbbb4bb3bf8950df9a791e82ed0f48ed3cf354419009c646b9bf88c2c84d',
 'files-computer.xrgb': '56c3d27fe7b5e3be398828499784ff9db25139a7a4a2122db21b0c6f19f7e509',
 'files-confirm-delete.xrgb': '80a3a8041cd793e3ba67b47a8342edba437258b706bfdf6e29e0befd2006dade',
 'files-context-background.xrgb': '093ef6c75605b39c3d4b199d70ecb959bd6365d02f00c00be571288b089c013f',
 'files-context-item.xrgb': 'a5bcb12d27d02876e53b14204e0e590f993443ac6f89baa4fbce33e5b71a065d',
 'files-copy-progress.xrgb': '77776ccebb6673aee299c1940943e9802919cdfcb452f5370c5e69c481dfffd0',
 'files-cp1-system.xrgb': '3c68c4f159ea2395583880433452f3cfa51be0acbbbcb48b2e0cac20534a4c9e',
 'files-cp2-new-folder.xrgb': 'e940c75cde1f21b331d1392a13933fbbc289db9ba4076144080569309c816a3d',
 'files-cp3-renamed.xrgb': '05370ff4a999823c54ffd45a21b6037d6af7d1c44c4b5e0cbeac0eced015a561',
 'files-cp4-copied.xrgb': '3f10b72cbe4c93bb67e8fc4b140899ae108d9193ec56bac08a5d9d65b5442ad6',
 'files-cp5-deleted.xrgb': '09cdab91980783848119fda74454c5fc46a1cd8ede5d5490101a5361e1a82dbc',
 'files-drop-target.xrgb': '36564e8d2cc4c31565885129a314c23f47777a96576f651cc97e4977a837e66b',
 'files-empty-cd-computer.xrgb': '7fdedd788f1d0c8dc62226f2f3dab87d47053365d81c312b7e6a72b510808def',
 'files-empty-cd-insert.xrgb': '81f58d214b1fa1a734545cc114d1ba5b43b2775243209c38784c4bddeb19aec9',
 'files-help.xrgb': 'b8e17e24c38f9ef9e867deb09f83d914d0a9c7daf1f1ac2f74f8a8c64d2731f6',
 'files-menu-file.xrgb': '5c1f7c6189946c632c58a00f0f1f9817f0cebe22505dff6748b27c2b94758cc0',
 'files-menu-view.xrgb': 'b64fd7529b9897c4a988ac62d51b546752fcba739ce6df6671f6b6a32e3cb4ac',
 'files-multi-select.xrgb': '6223a694a9c91e0997901159c69688fed3128c5d2c5fd5d10fb94789d618cd95',
 'files-programs-icons.xrgb': 'fbbb099dff91164b0e45f225d5dff0fe4f424756f96f3540e606f71860877711',
 'files-properties.xrgb': '02a07a86ae4a0b1f30c59300bb3efc39df531cd25d49f2a4e83a60a32113606d',
 'files-rename-error.xrgb': '29284fea1d24d43a52c4b4f48d4cc7b252993e89c773dec909d0b13d08641b4d',
 'files-replace-prompt.xrgb': 'e6e2b20594eedbb7bce6d39811df401f5ea85001c9f523fa25d18a2c25d5bbb3',
 'files-root-details.xrgb': '6ced9db8820fc4b45233f5d59c8f71e2fd4cd596d959a9277da889c78b8c0bb1',
 'files-small-icons.xrgb': '38cc47569533a3b10d506343d8915b62d058780a60fa4daf5163cbdba29cf4d5',
 'files-sort-size-desc.xrgb': 'de1e5b7e34175b18200d010af4a8f760121aca514e3a44ae2a2928c360c7d0f6',
 'files-system-details.xrgb': '4ba8406277606b3479e2b51cf24659e5d6cd9657368c070f5c6147fd721eef79',
 'files-system-icons.xrgb': 'a7636e081732f9373e44e34166763c524065f46e8a2a33e2b06ed505a4453fc1',
 'files-thumbnails-band.xrgb': '66077084882684117f5099146d54a0be440fa3c3e5848974219dad048da91fae',
 'files-thumbnails-pending.xrgb': '0b6ffbcc7f10fa5109e1a4f66ab9a7eeccb76efc36584c71f44bd50bbf4b6f43',
 'files-thumbnails-ready.xrgb': '85602d264440be51bc091f3e85f42b0a4aacd30007e5f771254b3febb5e4ee73',
 'files-tree.xrgb': 'dbd610a97379bd5fddb5d5ffc7e6bdcc6eb2296cce90ee2a5b5526f2b41eaa2f'}

# Shared marker for frames awaiting visual review.
PIN = "PIN-FROM-FIRST-RUN"

# fx-os-filesnav: reviewed Files, navigation and property frames include Favorites.
# fx-bc-fm1: re-pinned after review (Tools menu in the bar; surface-favorites now opens the Favorites menu).
# G6: reviewed property sheets, drive pie/counting, Version and Attributes;
# fx-dosfull: a DOS program's Screen page (Usage); fx-pif: its button to the other PIF pages
# (reviewed 2026-10-29: the button sits below the Usage group, inside the page).
# fx-pins46: reviewed Properties backgrounds with fitted Details columns; sheets unchanged.
# fx-props: aligned General, Shortcut, Permissions and shared game settings; rendered frames inspected.
G6_FRAMES = {'fx-props-duke.xrgb': '7738ed6d1a4db0d96bfcecb77ad89c4bfa248cd16c5ba3fb7aeaa104fea63268',
 'fx-props-permissions.xrgb': '31dca110c8fdc706ad14ec30ab6bf3b164a1a0a248d4d5e37d5ea857c615537f',
 'fx-props-shortcut.xrgb': 'f0496ec28b02dd8b5ab2d436bbfe78863efacfc8186120676bb8a9113c689a86',
 'g6-attributes.xrgb': 'ef381979439011ce9934ff17ca626a10b7dc4a597e30fbd6f16172b956de9c2c',
 'g6-counting.xrgb': 'ed81a6b516cf3836c1ecf50a2f8f7b8e496bccebf16b4e9e596012eaa312868f',
 'g6-dos-screen.xrgb': '42bd88384772927fe4def8a07a1eeeab4e7a22a4848c7db081dd8d41f44ff5af',
 'g6-drive.xrgb': 'ab8c4e85f9ddacb638ea210f69824a89e2cef81399e6f878b6aa099126a87bb1',
 'g6-file.xrgb': '06b9c953c5bbe8179d99111aff042e365b7dbfb593ade183189a4dbcb8bcff0e',
 'g6-folder.xrgb': 'e59eee27afbdeb18b8c03674e6c01ee16ad7a881cf09deb35a429ca95f3d26a4',
 'g6-script.xrgb': 'e7927700301d7e7dcb425353ab23172236e2e08bd5ee18dcf2c78b94d94e6796',
 'g6-sharing.xrgb': '349def7ab5a15c1bd38b0bbea6c74b811570304ccf4c81b6e5238a21efdfc619',
 'g6-tools.xrgb': '44873a850ddd1132f914adfc5e13e84fa8057d0471c8f2c9bc7577272008d4ec',
 'g6-version.xrgb': 'bf2e5ac819bee91aca0bfe35845ed41f8e0307ddaf14c1d10375f42ea2bd3270'}


# fx-files-nav: keyboard/mouse popup and warning frames, inspected before pinning.
# fx-pins46: reviewed against dd6a10f74; fx-accountsui fits Details data columns.
NAVIGATION_FRAMES = {'navigation-arrange.xrgb': 'bb008588984d9e606315f004efe4093ba139ca8a1e63a502a865b77e4a672dcc',
 'navigation-back-history.xrgb': '7a80a6820ada74e9a114ab16ec066227b4e7403dd52c0a23ccb32b8cc335d847',
 'navigation-completion.xrgb': '6f6d940a44734a04068846fd6ce97c11744ecae111d5a17eedfaa0de85a38dc6',
 'navigation-extension-warning.xrgb': '4a6631a1f3c9100ca9f7c6096d832b320cfd296ec1bd3777729fe3f70ffcd0f8',
 'navigation-manual-icons.xrgb': '638166c9cd0faa39badee6645ed7c02a697597129c58121936fb5ddb802a49a8',
 'surface-cancel-expansion.xrgb': '283ebe5b0c37b5556712c66fb5320b59e5c6a7eb291b74ec93cecb9cd4b2c698',
 'surface-computer-icons.xrgb': 'abc88d1c60bdb20424e285af02cb970dfdba962ec1298498c04494ffda5028d8',
 'surface-computer.xrgb': '506a9f557f0d157601b28c56117ccdc43768ebd3f5ee64b2e6afcac69818b49d',
 'surface-expand-all.xrgb': 'b82c4356c423e99d2b51ac25dcea653ad788dfaf14b246baf35d02bf5f26d683',
 'surface-expansion-pending.xrgb': '283ebe5b0c37b5556712c66fb5320b59e5c6a7eb291b74ec93cecb9cd4b2c698',
 'surface-expansion-resize.xrgb': '32bc5f2231bc1e5bbcdf9cabf79f1abbcab9beab2f1e0f7f1d8cfaba5e699144',
 'surface-explore.xrgb': '2816446649c1f203b9d6ddaa194348ae69b6c2e6a625a8e8a4b4e48cb59e1ea0',
 'surface-explorer-bar.xrgb': 'e5bafeee635338ecc670b25b6b68f4712e734b76fc0321bac86cdf5a437ec37d',
 'surface-favorites.xrgb': 'f841bff4517c0d7f94a6d1aeaae3756807ba9cbd3edcb8b8b0390be872eb9792',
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
            headers=("channel.h", "surface.h", "media.h", "fileinfo.h", "spawn.h", "dosvm.h") if name=="files-launch-transport" else ("channel.h", "surface.h")
            for header in headers:
                shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / header, include / header)
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            *cflags, "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/files"),
                            "-I", str(folder / "include"), "-I", str(ROOT / "src/kernel/include"),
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

    def test_office_object_summary(self):
        stdout, _ = self.run_harness("office-summary", ["tests/host/desktop/object_summary_test.c"])
        self.assertIn("PASS fx-gaps-a Office SummaryInformation", stdout)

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

    def test_numeric_alt_files(self):
        """Committed text reaches the production Files list without invoking Open."""
        with patch.dict(os.environ, {"CIUKI_RFIX_CASE": "files-text"}):
            stdout, _ = self.run_harness("files-numeric-alt", ["tests/host/desktop/files_navigation_test.c",
                "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
                "apps/files/transfer.c", *TOOLKIT])
        self.assertIn("PASS fx-gaps-a", stdout)

    def test_files_navigation(self):
        stdout, digests = self.run_harness("files-navigation", ["tests/host/desktop/files_navigation_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", *TOOLKIT], frames=True)
        self.assertIn("PASS navigation model", stdout)
        self.assertIn("PASS navigation UI", stdout)
        for case in ("presentation", "tree", "Computer", "Favorites"):
            self.assertIn("PASS surface " + case, stdout)
        self.assertIn("PASS missing start folder", stdout)   # fx-menuhold
        self.assertIn("PASS fx-deskbasics missing profile folder", stdout)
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
        self.assertEqual(stdout.count("PASS fx-explorer "), 8, stdout)
        self.assertEqual(len(digests), 16)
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

    def test_files_explorer_second_pass(self):
        l10n = load("explorer2_l10n", ROOT / "scripts/l10n.py")
        with tempfile.TemporaryDirectory(prefix="explorer2-l10n-", dir=self.parent) as tmp:
            l10n.compile_all(ROOT, Path(tmp) / "locale")
            for language in ("en", "it"):
                with self.subTest(language=language), patch.dict(os.environ, {
                        "LC_ALL": "en_US" if language == "en" else "it_IT.UTF-8",
                        "CIUKI_LOCALE_DIR": str(Path(tmp) / "locale")}):
                    stdout, digests = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
                        "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
                        "apps/files/transfer.c", "apps/desktop/settings.c", *TOOLKIT,
                        "tests/host/l10n/fit/overlap_test.c"], "--second-pass", frames=True)
                    self.assertEqual(stdout.count("PASS fx-explorer2 "), 3, stdout)
                    # Retry dialogs for ENOSPC, EROFS, EBUSY only: access denied is a plain error.
                    self.assertEqual(len(digests), 3)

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
        # fx-w98ui: dialup-connected, dialup-folder and find-computer re-pinned after review (list gutter).
        self.assertEqual(digests, {
            "dialup-connected.xrgb": "1985d0c1bc5edf6c8b9bf669ca9268055f299a3caab811c9b9f1bc61b570a892",
            "dialup-folder.xrgb": "4b4a11426281643dc001611a0086a0bfe75e80411655c221f86fab09c77ef3c1",
            "dialup-properties.xrgb": "cd560076e59c0f4701a0cd74e7d256054a6a806d45c38bc692e3d99961c512da",
            "dialup-server-types.xrgb": "a5d79820a84182c8d36f42f40abfec2528cdd5cb54e9ca09550618a1b476e4f0",
            "dialup-tcpip.xrgb": "a8c335c2f62ccb688c47116438d6b7d3b44f8d8d4f479868445b58f2dfede4e0",
            "dialup-vpn.xrgb": "ed094932cd809c38e595e11949d5ad99412a150542d6de47530336a7f5c54a33",   # fx-net-scope: Microsoft VPN Adapter
            "find-computer.xrgb": "d161aa1edb57d6f21c48ac498f48c41105de8d1bdaac88f0d920e25cf3e6c781",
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

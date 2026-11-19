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
# fx-cpia2: view0/view1/view2 reviewed; tree selection stays inside its column.
TOOLKIT_FRAMES = {
    'deskui-input.xrgb': '833d4dbf7f61a84da24006e5bb644f203f63186de8553ac95539be5aa15d1f81',
    'deskui-menu.xrgb': 'b3cb2e3686ac688a699a0e95bd33936d545c0f0d0b7c29de95727161ccd104f4',
    'deskui-message.xrgb': 'c9fcf655d31c722e5c0ed3f36782cf58ab914d6373600a7a8f1cc7c7ac9d33a4',
    'deskui-open.xrgb': 'f61f579f436666299669297bff40d933716f316fc9a0e04c2acc2aeee214caae',
    'deskui-popup.xrgb': 'dc2bad25cc14e3a8191eff607178b315ff63f76b5352d4a0f84b2e8682d72e90',
    'deskui-progress.xrgb': '05051fda30a7244bd4df8c569daccb75a811e2b783caa6046d4edc4f5b23ee10',
    'deskui-view0.xrgb': 'eacd8f580afbe0d87d3d87488408dd4415b12c4a0e3326e6527b75cca0d8a6a6',
    'deskui-view1.xrgb': '0a1d3ad9448c53833d912f209452c054b06d0083d76724de1793106d1731b82e',
    'deskui-view2.xrgb': '6bc256e43381e3175dbd6eb7db7adc7f6249dbcd3e11b527604ac1abec8d0a67',
}
# G15 help widget frames.
# fx-suitesred (2026-11-17): help-tooltip re-pinned after review; the focused edit now shows the blinking caret (fx-caretblink), nothing else moved.
HELP_TOOLKIT_FRAMES = {
    'help-dialog-button.xrgb': 'a6cd36f668060afff27e9250c7a4e377218f18e36ecf56d63ce149afa6b18aab',
    'help-dialog-whats-this.xrgb': '8dcf17399af218f5a5a0aca0d848b3326aff9fce0539db6eb8dea032523a56a2',
    'help-tooltip.xrgb': '7c2f5c54742427ce90c2e14ad52beb0fc52bebdd10c9ece1e3635cb8eb760733',
    'help-whats-this.xrgb': 'aec0b87a3abead1bf4a49be6f8b4a5e08138d1386dfd1b151db65d96994c04ea',
}
# fx-files-nav: Undo toolbar, Back/Forward arrows, address combo and Arrange Icons menu.
# FM-1: Small Icons in the View menu, the background context menu and its own frame.
# Host frames inspected; the lead reviews these intentional changes at integration.
# fx-integ18: reviewed band-details and replace-prompt with retained partial-batch Undo.
# fx-pins46: Details columns fit their data; all 35 frame pairs reviewed against dd6a10f74.
# fx-bc-fm1: every Files frame re-pinned after review for the Tools menu, the Windows 98 View/Edit order and named Undo.
# fx-explorer3 (2026-11-16): reviewed Files/menu/tree frames for cascades,
# horizontal tree scrolling, complete expansion and focused-object commands.
FILES_FRAMES = {'files-about.xrgb': 'ab8be625fb3443adc6e0b087af935856d2219d28c877e6193b524d6162287b70',
 'files-band-details.xrgb': '0cef18173de2278430826e429e3a423f22f05c91d2186be2d62e6ac15cf39067',
 'files-band-icons.xrgb': 'c0cce78d6805d8d00867de099973048abd425c52064af5bb3957e252de88c06c',
 'files-band-list.xrgb': 'd63b2c0d39440132f2f16f2b0dd12dd697e94289ec4d7abf820ac47188f96836',
 'files-c-drive.xrgb': '7207cbdcaf4fe3ff15e4c9d2353a6f59c409b6086d09dd092d54fe43a95650f2',
 'files-computer.xrgb': '933b8d77a83acf116e5d1cbb29cd2003852daa60006680c55f7bc68c26e5309a',
 'files-confirm-delete.xrgb': 'f35d008967ff75302bd1c53e8095c62867974c02759da5745479ce50fd1f9fde',
 'files-context-background.xrgb': '7f680036f693bcbb9f1a73ebc35bc44ce5ffcbe40c80ee18d344012a8f6564c3',
 'files-context-item.xrgb': '897b2f7d8533322fc3becb12d6cef7b65108d755fb07ad689f6d253815660073',
 'files-copy-progress.xrgb': '5beb33957d0aca4fa899d076d6c2eba8726162226e5dc1b942abc0657f7f29d8',
 'files-cp1-system.xrgb': '2d675d4d705a5ebbda98b527e3e98394ccfa87370d10a0878fcef8dda7e472e2',
 'files-cp2-new-folder.xrgb': 'ec4595d1629bf6c13cd0b8d22c6509c40d3d2aa39380d58b4011f1a56f0cbc7c',
 'files-cp3-renamed.xrgb': 'c22aa2e944988fe96aac2b9af10aa3526bc509fa0ca8b540ac1bb3a4a225a0b4',
 'files-cp4-copied.xrgb': 'e964eeb5d4cd8b7ae7147feef41bc1cb8a310a360183d1c4ac3d5dd5ab422ae4',
 'files-cp5-deleted.xrgb': 'e1f9e19b799a7c46a10fb1f18b00207b0b6464edd4c41102e5d15b5dce9c8d2b',
 'files-drop-target.xrgb': '6285946cd7504abbba33a2aeec31736415a44343209e300e6b98f42dc5fefd88',
 'files-empty-cd-computer.xrgb': '1c28e69c34809120dc35e4e0a533b1869701b3a2567a115a7fcbb0642a7dbd46',
 'files-empty-cd-insert.xrgb': 'fb91c051d8df578ce5bf1eb39b7d92789da15116f7cab8cfb61d94eab7afaf08',
 'files-help.xrgb': '356ba0625f7aced0f46ba8c5dbad619f45df41ec5a28e1944c253dc9fb420ca5',
 'files-menu-file.xrgb': '070711aa2c5cdb6a318957faede1adb8a8a5c64ed657012f1b680695388bee71',
 'files-menu-view.xrgb': '9189d1896a12a44d0240ea2c6f929c3f11208c6127ab98804e4cd9dcda8a65fd',
 'files-multi-select.xrgb': 'd2014799ae217db4aa45d48796b6d6c05bd8d6d17eec85078ab07f723c5464fa',
 'files-programs-icons.xrgb': '062360b3a40a830a0064c9e2e8c8b36e96f157a65e39a3c000367828b4154db1',
 'files-properties.xrgb': '2f58c9f6282aa92244f5592de8b485c9149da912701238d3f58b741341527841',
 'files-rename-error.xrgb': '95ddb195e66ac67c750b20ff5be3f7aafa7acc26e965b6572876fc6342e2a911',
 'files-replace-prompt.xrgb': '90f86ccb57a3b8935a49336eacdd3b2929d22ddcf9c0794a3d09adf50bcf2fb4',
 'files-root-details.xrgb': '1daf0bc2f5370e72ea2bef8ade66614dee97d58fae3a93737f32c5ea1ab58f53',
 'files-small-icons.xrgb': 'dcc18049e7f751688ade2fe33653c215f4e4ff2716373ca0557bfde644d80ef9',
 'files-sort-size-desc.xrgb': '2eae368eca2feab5c8d637a94bd0ecda5de33f2c768637abd97053b649d7e9c8',
 'files-system-details.xrgb': '905ee1b495a6895dc4792996aec87c2b380d3a3627cdcdad540f5d170d42cc75',
 'files-system-icons.xrgb': '886681515f6786bdcd82d6af20304592406ff4cfb44af632a56aa1365c822d70',
 'files-thumbnails-band.xrgb': 'e8faac47e501128a356a1a94ec8ec897ef09389995860e99806e3015d9cab8b2',
 'files-thumbnails-pending.xrgb': '99352881368ea2621b220bab8e1455fc6e6500890b0c3b0cf48e609e0df54b4a',
 'files-thumbnails-ready.xrgb': '4e24db9be54ff89d71fd8e84a1f559c38dc755196677506211b087ebfef9edb2',
 'files-tree.xrgb': '835201da998880fcb75398914da1ef84b7c2d897047cc303819a197181b8bb27'}

# Shared marker for frames awaiting visual review.
PIN = "PIN-FROM-FIRST-RUN"

# fx-os-filesnav: reviewed Files, navigation and property frames include Favorites.
# fx-bc-fm1: re-pinned after review (Tools menu in the bar; surface-favorites now opens the Favorites menu).
# G6: reviewed property sheets, drive pie/counting, Version and Attributes;
# fx-dosfull: a DOS program's Screen page (Usage); fx-pif: its button to the other PIF pages
# (reviewed 2026-10-29: the button sits below the Usage group, inside the page).
# fx-pins46: reviewed Properties backgrounds with fitted Details columns; sheets unchanged.
# fx-props: aligned General, Shortcut, Permissions and shared game settings; rendered frames inspected.
# fx-w98audit: files-tree re-pinned (the script now visits /system/Ciuki for the folder-into-itself case first; reviewed).
# fx-w98audit: g6-file without the Contains: row (a file); files-context-background and files-menu-view show Arrange Icons as a cascade (reviewed).
G6_FRAMES = {'fx-props-duke.xrgb': '88581a9fb94bb546484e93aab7bf898bc96b623b0c8022b1324117e1aa4bac79',
 'fx-props-permissions.xrgb': '551730dbc55b7ca3c93e172e94896769c81a3b97ba7222cc9dfab8ba7f1a05ca',
 'fx-props-shortcut.xrgb': '61c70e9b70a2a876e967e977b49ddac9b9cfe1889aa5111b0416ab2b82f6dc12',
 'g6-attributes.xrgb': '3d552ee651ff2dc0ede5c096b17096a579b9f47bebe56f50b310543707f610a4',
 'g6-counting.xrgb': 'fe813f863d422183f283c490a8fc09ece0f707be19897b9a15cb91c189cc54b7',
 'g6-dos-screen.xrgb': 'b1c0ae3c2e7df28bdb2449931b127bf838ddda25451e56003a870399382a190c',
 'g6-drive.xrgb': 'b2f8025767f3b450b9970a9c7c7fbf3239206bdc0d067f6fa4d48f71e271fb5f',
 'g6-file.xrgb': '3fc40268e1c30e01fc454e76b63473df115126955780b165ac3d13a40b9dd076',
 'g6-folder.xrgb': '69f421916a4ee369ecd2dae02f76e22e22455bf7f6df7378d517b530820cb615',
 'g6-script.xrgb': 'f89e757087a902253106d738b47dca7308dfe163326c66bc5e198f04991fc593',
 'g6-sharing.xrgb': '526e17afb6860bd4a41e23006d7457b641877eea1d9242dffa9413ee7c1b3999',
 'g6-tools.xrgb': '23336316af4fcc9cebadb59c91b690ca5c7216ffa20c8ef3e57e9b845ce99329',
 'g6-version.xrgb': 'b3724cb6b05f1ef22f3f395140de4aeecc380728ac4fe904b42b709233b177ed'}


# fx-files-nav: keyboard/mouse popup and warning frames, inspected before pinning.
# fx-pins46: reviewed against dd6a10f74; fx-accountsui fits Details data columns.
NAVIGATION_FRAMES = {'navigation-arrange.xrgb': '5ff43d4964533869145b754a4e6acb7fb0e32c086038f51683e6d1a75f4515f0',
 'navigation-back-history.xrgb': '9adf98bfaab54d084069bfd221ef3df3b6da8da838c1ec765b668e336af3f1d6',
 'navigation-completion.xrgb': '119f6fb23a86d99d2b78142e33933353df9b0586925a1c48faf6cb6ed9ebc371',
 'navigation-extension-warning.xrgb': '4bbaef140498e763650eea669316dbcf499ef0b4cfdebcd79250b9088076b3be',
 'navigation-manual-icons.xrgb': 'b1a83ddb4446d3067169c4ca329c30319d142a1587d769f6e56f82859fec4298',
 'surface-cancel-expansion.xrgb': 'c39b65575cb5a6b99dbffa88dd4aa3fe8b5c56ae5a727dc7c4416b260c090bbf',
 'surface-computer-icons.xrgb': 'a6ce2b6ff7ea7e53849184a77ff6fadb748aa1ab683b2e345289d3705c874756',
 'surface-computer.xrgb': '5ab01b24b180d8e9ce794657d10f5cb89e3d386d49a77e78a135794cd31ea55f',
 'surface-expand-all.xrgb': 'e6b68ade21620fbbe820e0426838d2d9e74b01856c50d01002a40a17378b93f2',
 'surface-expansion-pending.xrgb': 'c39b65575cb5a6b99dbffa88dd4aa3fe8b5c56ae5a727dc7c4416b260c090bbf',
 'surface-expansion-resize.xrgb': 'a98f8b686478a40b6d6388334c4afbb147eeb4439382a3aec8a8b494feb64c66',
 'surface-explore.xrgb': '5a353049431ed0b924177f3b9a9c38cfa4e2ee4864a91190aab1fad236727631',
 'surface-explorer-bar.xrgb': '874aca8fdb63054aeae997d6f788e755e6a33af9c19a9d20eb09ac634e1058d5',
 'surface-favorites.xrgb': 'f6b6b47deef0b1215c912d1507533d0633144672e39dc808647833c865105f9c',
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
            headers=("channel.h", "surface.h", "media.h", "fileinfo.h", "spawn.h", "dosvm.h") if name=="files-launch-transport" else ("channel.h", "surface.h", "recovery.h") if name=="update-restart-transport" else ("channel.h", "surface.h")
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

    def test_update_restart_transport(self):
        """fx-smallfix: Restart now from the Update window parses, is admitted and reports a refusal."""
        stdout, _ = self.run_harness("update-restart-transport", [
            "tests/host/desktop/update_restart_transport_test.c", "apps/desktop/protocol.c"],
            cflags=("-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"))
        self.assertIn("PASS CiukiOS Update restart transport", stdout)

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

    def test_files_explorer_review_regressions(self):
        l10n = load("explorer3_l10n", ROOT / "scripts/l10n.py")
        with tempfile.TemporaryDirectory(prefix="explorer3-l10n-", dir=self.parent) as tmp:
            l10n.compile_all(ROOT, Path(tmp) / "locale")
            for language in os.environ.get("CIUKI_EXPLORER3_LANG", "en it").split():
                with self.subTest(language=language), patch.dict(os.environ, {
                        "LC_ALL": "en_US" if language == "en" else "it_IT.UTF-8",
                        "CIUKI_LOCALE_DIR": str(Path(tmp) / "locale"),
                        **({"CIUKI_FONT_REVIEW": str(Path(os.environ["CIUKI_FONT_REVIEW"]) / language)} if os.environ.get("CIUKI_FONT_REVIEW") else {})}):
                    stdout, _ = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
                        "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
                        "apps/files/transfer.c", "apps/desktop/settings.c", *TOOLKIT,
                        "tests/host/l10n/fit/overlap_test.c"], "--third-pass", frames=True)
                    self.assertEqual(stdout.count("PASS fx-explorer3 "), 11, stdout)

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
                    # Retry/Cancel for in-use, media, capacity and access refusals.
                    self.assertEqual(len(digests), 5)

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
        # fx-gap61 NW-11: dialup-server-types re-pinned after review (Enable software compression, on by default).
        self.assertEqual(digests, {
            "dialup-connected.xrgb": "1985d0c1bc5edf6c8b9bf669ca9268055f299a3caab811c9b9f1bc61b570a892",
            "dialup-folder.xrgb": "4b4a11426281643dc001611a0086a0bfe75e80411655c221f86fab09c77ef3c1",
            "dialup-properties.xrgb": "cd560076e59c0f4701a0cd74e7d256054a6a806d45c38bc692e3d99961c512da",
            "dialup-server-types.xrgb": "6ed08a395cb4a42a432eecc1973dfaf52309971978b58051dc6aefdf7d91df12",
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
        self.assertIn(("down", True), keys[2:-2])
        self.assertIn(("ret", True), keys[2:-2])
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

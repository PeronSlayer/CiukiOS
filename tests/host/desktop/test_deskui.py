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
# fx-nestdlg (2026-11-22): five stacked levels, the caption flash after a press on a disabled owner
# (inverted, then active again) and a progress window below its error box, reviewed as PNG (800x600).
NESTDLG_FRAMES = {
    "nestdlg-file-overwrite.xrgb": "b18172fc7a30b8f556fb505919a141ea0235d79fb9020b846252dc547359c759",  # fx-uismall: owned prompt in the embedded renderer, reviewed
    "nestdlg-five-levels.xrgb": "ce705b1708a5a925ab0ff4318412d06fb84455dc5bf06296a32b0a4bf8a864d8",
    "nestdlg-flash-done.xrgb": "ce705b1708a5a925ab0ff4318412d06fb84455dc5bf06296a32b0a4bf8a864d8",
    "nestdlg-flash-inverted.xrgb": "1b1519e717dc010d46415e3605d9d4447613bcc606efc0f1b9accc6793c3d300",
    "nestdlg-progress-prompt.xrgb": "14b6ab59711625b41ab1af09c93e74029b62dd9572801b01f686cd83c6b17869",
    # fx-nestdlg round 2, reviewed 2026-11-22: a sixth dialog refused, Level 5 intact, caption in its flash phase.
    "nestdlg-refused.xrgb": "0cddc6cee6fa90468a1ee8bc82b0a3cdc1b0650abe02aacb76de9c1229749b13",
}
TOOLKIT_FRAMES = {
    'deskui-input.xrgb': '833d4dbf7f61a84da24006e5bb644f203f63186de8553ac95539be5aa15d1f81',
    'deskui-menu.xrgb': 'b3cb2e3686ac688a699a0e95bd33936d545c0f0d0b7c29de95727161ccd104f4',
    'deskui-message.xrgb': 'c9fcf655d31c722e5c0ed3f36782cf58ab914d6373600a7a8f1cc7c7ac9d33a4',
    'deskui-open.xrgb': 'e3bd4b573e1dbe1473a3c82125e20b4c73d77a55072b4c90b7042a20b3dc03b7',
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
# filesperf3 (2026-11-20): confirm-delete, cp1-cp4, menu-file, multi-select, sort-size-desc and system-details re-pinned
# after review: Details columns keep their fixed default widths (Windows 98), so 'Configuration Settings' ends in an ellipsis.
FILES_FRAMES = {'files-about.xrgb': 'ff7ac92c1a44bb3fea224018a7223508daeb28c9e25349dee8ffc7486fb792f4',
 'files-band-details.xrgb': '0115520e1d9ad0f03a35c35f1f1945a6407ddbba5430dcca61eb1f75e555c95a',
 'files-band-icons.xrgb': 'c0cce78d6805d8d00867de099973048abd425c52064af5bb3957e252de88c06c',
 'files-band-list.xrgb': 'd63b2c0d39440132f2f16f2b0dd12dd697e94289ec4d7abf820ac47188f96836',
 'files-c-drive.xrgb': '4e71506e23daf6e3fedf4aa9473f4f733170c0450c5da794cdbbb2cc0f2cfe52',
 'files-computer.xrgb': '5119817d6d2b9c0b319f2d5208cb192e7cad44dc488b64df17421a869ccdeaea',
 'files-confirm-delete.xrgb': 'b74917f40b760987cce4b16e0fd043cd406688a5bc6d7560728fd97c108c9d58',
 'files-context-background.xrgb': '7eb92a0daafd74bfe3594c11d2cc9c90a2b6fb46619c64cf46a57b542ed1e1c5',
 'files-context-item.xrgb': '67c405817ad4e750200525da40cfe5ef2662a3ef516db8af199c663bf7d11aae',
 'files-copy-progress.xrgb': 'd2a9d786bd52de9992801b2c74a4f17c1f5115b5722348064f82eec5bbbb1018',
 'files-cp1-system.xrgb': '6316a7c33427cd802464ec3c8b676d2d5bc2e2cd32c416469c24b27c3a325b71',
 'files-cp2-new-folder.xrgb': '1e578340c5e9a12af5c6c2865684ce19029cff622194c201d36d4ec9c73618e8',   # fx-renameedit: the New Folder label editor (toolkit), reviewed
 'files-cp3-renamed.xrgb': '4f368b0ed768250c9a721e27a6f7b5b841fa991288ffe1a990429aadfee9b9ca',
 'files-cp4-copied.xrgb': 'c4866676fe1ee1c70cd3ddcba72d8e5f58ead17173aef1b5d6d9a9d50f5899e7',
 'files-cp5-deleted.xrgb': 'e1f9e19b799a7c46a10fb1f18b00207b0b6464edd4c41102e5d15b5dce9c8d2b',
 'files-drop-target.xrgb': 'a5bb4dc8b77161841876e5e0fa2df814247955f99f8e96075d5211b440f22ba8',
 'files-empty-cd-computer.xrgb': '2447d698a586b45ff0e5dd3752590890d55b24cc1eb6970a75d9a492b3ae7c5e',
 'files-empty-cd-insert.xrgb': '63f4b48184810be51c828b110723f03d914e269f458cd7d45969f18f6305cc3e',
 'files-help.xrgb': 'e51e7f0610ef23a0186fd0cfe91bb62bfcf3f710dbec74b4c82ff20614c41590',
 'files-menu-file.xrgb': 'cae8426040eeb59a5c6a003bab75ae0bdaafdc21a3c97dbbabccc446038765a4',
 'files-menu-view.xrgb': '571d53807e3773c1c9a050efa1a9fb434dd58cd5694343869f3f9bada561f76f',
 'files-multi-select.xrgb': 'ed28274de21392e78459a8f909e0befe9ae220f62c433ee18b280b60044ce398',
 'files-programs-icons.xrgb': '833d063cd06a081b0dcda1e495107bbee54f2e259542ddbd2c13e335224f0278',
 'files-properties.xrgb': '2f58c9f6282aa92244f5592de8b485c9149da912701238d3f58b741341527841',
 'files-rename-error.xrgb': '95ddb195e66ac67c750b20ff5be3f7aafa7acc26e965b6572876fc6342e2a911',
 'files-replace-prompt.xrgb': '258eafc6a4edc2ab2fbed1624237339e14e5b59135899b24e06eef33e3585ee7',
 'files-root-details.xrgb': '2d9ff034b45fd0665ca8141cfa2cdc2a742120424e4182b6a519fe84bbdd9adb',
 'files-small-icons.xrgb': 'dcc18049e7f751688ade2fe33653c215f4e4ff2716373ca0557bfde644d80ef9',
 'files-sort-size-desc.xrgb': '70a8300564af0ea8834c5d8213994bda3888eb7c500d5befa79da7317138f336',
 'files-system-details.xrgb': '876e0129b3a62b39741017b0705893c268dbe9d27de63060c4a8ead52877c20d',
 'files-system-icons.xrgb': '886681515f6786bdcd82d6af20304592406ff4cfb44af632a56aa1365c822d70',
 'files-thumbnails-band.xrgb': 'e8faac47e501128a356a1a94ec8ec897ef09389995860e99806e3015d9cab8b2',
 'files-thumbnails-pending.xrgb': '0526afaea4564def856c00cdc8bf674d97a30a9af218e6d99e44d9772ea05dc9',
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
# fx-rtfm round 3 (item 4): six frames re-pinned when files_properties_test kept Files' session records apart from the
# fixtures' slots (fake_vfs.h fake_session_prefix): only the Modified times behind the dialogs moved.
G6_FRAMES = {'fx-areafix-life2-program-page.xrgb': '365a016afcb226164c201b082c0f4ce7d4bb845e04f73ad203da165b56c408a0',   # fx-areafix-life2: console shortcut Program page
             'fx-ntfswrite-r4-progress.xrgb': '8a7a2628900a0c096d790d7641c2a7c4669e087b0de69adbc25a1cedc29557b0',   # fx-ntfswrite round 4 (reviewed 2026-11-22; re-pinned after the fx-rtfm merge, times only, 2026-11-23): Applying attributes..., half done
             'fx-ntfswrite-r4-tints.xrgb': '09597ed3a3619634bb98c2b3d8c3a10550c56e6ea7a7fa22144cf7a3b72d8760',      # fx-ntfswrite round 4 (reviewed 2026-11-22): compressed blue, encrypted green (Details); re-pinned 2026-12-01 after fx-explorerkeys r2 D5 (a folder just opened has no focus rectangle)
             'fx-props-duke.xrgb': '72149e338736f09c50809761b5e2946fa68755306ee7a37107da474a9ad465c9',
 'fx-props-permissions.xrgb': '95fb3ba90afa09bd52ccc25f5fd55c8374d6b68526a989751f4b67a4ec7c127b',
 'fx-props-shortcut.xrgb': '4555b4f4f619aff95e8c78058e0559c89aa24e270d0baa78f184453c22036502',
 'g6-attributes.xrgb': 'e8ed3a5c789635caa42fc621718be5eb8a5c1b5c2b5582d8543fba7aca31e99a',
 'g6-counting.xrgb': '2b58fcb6c8a25bb9ffece8413969f8fd01e63337463707a6e9eb581b8875b1b7',
 'g6-dos-screen.xrgb': 'b1c0ae3c2e7df28bdb2449931b127bf838ddda25451e56003a870399382a190c',
 'g6-drive.xrgb': 'ce1217b1ac5e39c9a361a85a0dec0f7c4e0056c21b4d67bf80c2dafc3914ac11',
 'g6-file.xrgb': '71e94d5c5447e852260da7b5074daf46558571e2c3ffdd3cf11ac9f01b616432',
 'g6-folder.xrgb': '5a843baf8d28575f3487071089842feb0890dff5a038323ca9312cfb90e25431',
 'g6-script.xrgb': 'f2668da688e4bca0ae457212cde116c04274d76dd2ffb1b99b76e18caec282b7',
 'g6-sharing.xrgb': '47a0d22faf0190e64e90c1c5570ab15c43701ea41c1b443b5d61259c52277fd2',
 'g6-tools.xrgb': '23336316af4fcc9cebadb59c91b690ca5c7216ffa20c8ef3e57e9b845ce99329',
 'g6-version.xrgb': '2c9403c7368c4687d6aaddf081363a723cb4e2ccdad91c71032e77d1eae71095'}


# fx-files-nav: keyboard/mouse popup and warning frames, inspected before pinning.
# fx-pins46: reviewed against dd6a10f74; fx-accountsui fits Details data columns.
NAVIGATION_FRAMES = {'navigation-arrange.xrgb': 'd1c8581515462c90f7692ddc234d3b9c0634ebeccce1dc61197bc5b6f4ebba9d',
 'navigation-back-history.xrgb': '248a5f119a52bf8ca77eeffd9b03216ad6a4b2272bbfe1aba5ee58de86ef14cc',
 'navigation-completion.xrgb': '4e4e75cfa4c5cfd4f7c317d5d455ab2edd6df8fbce71254e7f94eec007634a5f',
 'navigation-extension-warning.xrgb': 'e2cd4175787933b270800df56be50ea84a65c4a006542e04cff481856f73f67c',
 'navigation-manual-icons.xrgb': 'a7d9ff8e8c57d8e7e9d415cb2bc0451c8284167dd73cc85e6a0809e09d897064',
 'surface-cancel-expansion.xrgb': 'ce0cda2987d13c832861193a7750d2354ef2001a3ec39189397105ee750cd5c7',
 'surface-computer-icons.xrgb': 'a6ce2b6ff7ea7e53849184a77ff6fadb748aa1ab683b2e345289d3705c874756',
 'surface-computer.xrgb': 'cec0f9dc7b461be7b5e36ac4c36f96282503b5f8b8581244f283319d8d7819f1',
 'surface-expand-all.xrgb': '43ec5a22d9326be5e21b224291b2f365b952f0c1a228ac356341588050ce8c0d',
 'surface-expansion-pending.xrgb': 'ce0cda2987d13c832861193a7750d2354ef2001a3ec39189397105ee750cd5c7',
 'surface-expansion-resize.xrgb': '390da3515298258cc413d6a2da9d18ad4c1c2bfd51180eaa752aed6d097c3b34',
 'surface-explore.xrgb': '6433eec72c019a70437f4c3a3db30a9e770c52460edaf8cfd9b8ef124b9a0b61',
 'surface-explorer-bar.xrgb': '80ccb17b3ca7e6476a27aa2ee9c526705ab02d87cc2a712a0232b5e5a23ec34e',
 'surface-favorites.xrgb': 'b4557e1016194551058915d17978a716caed2e6361851d1263baed9cfc02796a',
 'surface-hidden-bars.xrgb': '41f71b939060cea23b80fffaf6cfd63756646bea1505c5665f0a5a85038be04e',
 'surface-open.xrgb': '73e2a7dbf65b6ac8c730b18768d339edf73ab6a819301384da431a4563478b1e'}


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
            if name == "network-objects":
                import runpy
                l10n = runpy.run_path(str(ROOT / "scripts/l10n.py"))
                l10n["compile_all"](ROOT, folder / "locale")
                env["CIUKI_LOCALE_DIR"] = str(folder / "locale")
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

    def test_uismall_dialogs_en_it(self):
        l10n = load("uismall_l10n", ROOT / "scripts/l10n.py")
        with tempfile.TemporaryDirectory(prefix="uismall-l10n-", dir=self.parent) as tmp:
            l10n.compile_all(ROOT, Path(tmp) / "locale")
            expected = json.loads((ROOT / "tests/host/desktop/uismall-goldens.json").read_text())
            for language in ("en", "it"):
                with self.subTest(language=language), patch.dict(os.environ, {
                    "LC_ALL": "en_US" if language == "en" else "it_IT.UTF-8",
                    "CIUKI_LOCALE_DIR": str(Path(tmp) / "locale"), "CIUKI_UISMALL_REVIEW": "1",
                    **({"CIUKI_FONT_REVIEW": str(Path(os.environ["CIUKI_FONT_REVIEW"]) / language)} if os.environ.get("CIUKI_FONT_REVIEW") else {})}):
                    stdout, frames = self.run_harness("uismall", ["tests/host/desktop/common_dialogs_test.c", *TOOLKIT], frames=True)
                    self.assertIn("PASS fx-uismall translated picker", stdout)
                    self.check_frames(frames, expected[language], "UISMALL_" + language)

    def test_update_regions_and_scroll(self):
        self.run_harness("update-regions", ["tests/host/desktop/update_regions_test.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"],
            cflags=("-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-pthread"))

    def test_clipboard_wait(self):
        """fx-explorerperf round 5: a native program waiting in a clipboard call keeps Windows' 10,000 posted messages,
        answers a RENDER meanwhile and declines a render its producer does not make (clipwait_test.c)."""
        stdout, _ = self.run_harness("clipwait", ["tests/host/desktop/clipwait_test.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c", "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"],
            cflags=("-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-pthread"))
        self.assertIn("PASS fx-explorerperf round 5 clipboard wait", stdout)

    def test_toolkit_widgets_and_frames(self):
        _, digests = self.run_harness("deskui", ["tests/host/desktop/deskui_test.c", *TOOLKIT,
            "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c",
            "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c", "tests/host/desktop/resize_client_test.c"], frames=True)
        self.assertEqual(len(digests), 9)
        self.check_frames(digests, TOOLKIT_FRAMES, "TOOLKIT")

    def test_modifier_state_and_edit_commands(self):
        stdout, _ = self.run_harness("modkeys", ["tests/host/desktop/modkeys_test.c", *TOOLKIT])
        self.assertIn("PASS fx-modkeys toolkit", stdout)

    def test_nested_dialogs(self):
        """fx-nestdlg: nested modal dialogs inside the window (the owned-window path is owned_dialogs_test.c)."""
        stdout, digests = self.run_harness("nested-dialogs", ["tests/host/desktop/nested_dialogs_test.c", *TOOLKIT], frames=True,
                                           cflags=("-Wl,--wrap=malloc", "-Wl,--wrap=free"))
        for line in ("PASS fx-nestdlg five levels", "PASS fx-nestdlg progress window owns its error box",
                     "PASS fx-nestdlg on_result runs for the owner", "PASS fx-nestdlg full depth"):
            self.assertIn(line, stdout)
        self.check_frames(digests, NESTDLG_FRAMES, "NESTDLG")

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
        self.assertIn("PASS fx-sshchk round 5 dialogs read Folder Options from the registry", stdout)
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
        self.assertIn("PASS fx-areafix-life2 Program page", stdout)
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
        self.assertIn("PASS folder cache", stdout)   # filesperf
        self.assertIn("PASS fx-deskbasics missing profile folder", stdout)
        self.check_frames(digests, NAVIGATION_FRAMES, "NAVIGATION")

    def test_files_zip(self):
        """XF-6: read-only folder, real minizip, Extract All and refusal frames."""
        zf = load("files_zip_fixtures", ROOT / "tests/host/zip/zipfixtures.py")
        def fixture(folder):
            entries = [zf.Entry("SETUP.EXE", b"installer", method=0), zf.Entry("DATA/payload.txt", b"payload"),
                       zf.Entry("readme.txt", b"read me")]
            for name, data in {
                "installer.zip": zf.build(entries),
                "encrypted.zip": zf.build([zf.Entry("secret", b"x", password=b"password")]),
                "truncated.zip": zf.build(entries)[:-5],
                "traversal.zip": zf.build([zf.Entry("../escape", b"x")]),
                "zip64.zip": zf.build([zf.Entry("SETUP.EXE", b"zip64", zip64=True)], zip64_eocd=True),
            }.items(): (folder / name).write_bytes(data)
            return folder
        sources = ["tests/host/desktop/files_zip_test.c", "tests/host/desktop/fake_vfs.c", "apps/files/zip.c",
                   "apps/files/app.c", "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT,
                   *(str(p.relative_to(ROOT)) for p in sorted((ROOT / "sdk/libzip").glob("*.c")))]
        sources += ["apps/w32srv/" + n + ".c" for n in ("registry", "storage", "defaults", "directory", "protocol", "posix_io")]
        l10n = load("files_zip_l10n", ROOT / "scripts/l10n.py")
        actual = {}
        with tempfile.TemporaryDirectory(prefix="zip-locale-", dir=self.parent) as temp:
            l10n.compile_all(ROOT, Path(temp))
            for language in ("en", "it"):
                locale = {"LC_ALL": "C"} if language=="en" else {"LC_ALL": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": temp}
                review = os.environ.get("CIUKI_FONT_REVIEW")
                if review: locale["CIUKI_FONT_REVIEW"] = str(Path(review) / language)
                with patch.dict(os.environ, locale):
                    stdout, actual[language] = self.run_harness("files-zip", sources, fixture, frames=True, cflags=("-DUSE_FILE32API", "-I", str(ROOT / "sdk/win32/include")))
                self.assertIn("PASS XF-6 ZIP UI", stdout)
        # fx-zipopen: 11 states per language reviewed with real association metadata,
        # saved ZIP navigation, the explicit context action and Open With selection.
        pins = json.loads((ROOT / "tests/host/desktop/files-zip-goldens.json").read_text())
        if not pins:
            print("FILES_ZIP_GOLDENS", json.dumps(actual, indent=2, sort_keys=True))
            self.fail("ZIP frames need visual review and pins")
        for language in actual: self.check_frames(actual[language], pins[language], "FILES_ZIP_" + language)

    def test_files_extract_progress(self):
        """fx-extractprogress: Extract All progress dialog, Cancel, close during the operation, 4,000-file run, archive dates."""
        zf = load("files_extract_fixtures", ROOT / "tests/host/zip/zipfixtures.py")
        import struct, calendar
        def fixture(folder):
            big = [zf.Entry("D%02d/F%04d.TXT" % (i // 100, i), (b"%04d" % i) * 12, method=0) for i in range(4000)]
            (folder / "big.zip").write_bytes(zf.build(big))
            old = zf.dos_datetime(1996, 4, 18, 21, 30, 0)
            entries = [
                zf.Entry("DOS.TXT", b"a", date=old),
                zf.Entry("UT.TXT", b"b", date=old, extra=zf.extra_timestamp(1000000000)),
                zf.Entry("NTFS.TXT", b"c", date=old, extra=zf.extra_ntfs(1234567890)),
                zf.Entry("BOTH.TXT", b"d", date=old, extra=zf.extra_timestamp(1100000000) + zf.extra_ntfs(1200000000)),
                zf.Entry("NOMT.TXT", b"e", date=old, extra=struct.pack("<HHB", 0x5455, 1, 0) + zf.extra_ntfs(1300000000)),
                zf.Entry("BAD.TXT", b"f", date=zf.dos_datetime(2001, 2, 3, 4, 5, 6), extra=struct.pack("<HHB", 0x5455, 1, 1)),   # flags claim a mtime, no room for it
                zf.Entry("TRAIL.TXT", b"g", date=zf.dos_datetime(2002, 3, 4, 5, 6, 8), extra=zf.extra_timestamp(1000000000) + struct.pack("<HHH", 0x000A, 2, 0)),   # a valid field then a short NTFS block: UnZip skips 0x000a, the UT time stays
                zf.Entry("OVERRUN.TXT", b"l", date=zf.dos_datetime(2002, 3, 4, 5, 6, 10), extra=zf.extra_timestamp(1000000000) + struct.pack("<HH", 0x1234, 100) + b"xx"),   # a block running past the field ends the scan; what was found stays
                zf.Entry("OVERRUN1.TXT", b"m", date=zf.dos_datetime(2002, 3, 4, 5, 6, 12), extra=struct.pack("<HH", 0x1234, 100) + b"xx" + zf.extra_timestamp(1000000000)),   # overrun before the UT block: never reached, DOS time
                zf.Entry("NTFSBAD.TXT", b"k", date=zf.dos_datetime(2004, 5, 6, 7, 8, 10), extra=struct.pack("<HHIHH", 0x000A, 8, 0, 1, 24)),   # NTFS block (never read): DOS time
                zf.Entry("UX.TXT", b"n", date=old, extra=struct.pack("<HHII", 0x5855, 8, 1040000000, 1050000000)),
                zf.Entry("PKUNIX.TXT", b"o", date=old, extra=struct.pack("<HHII", 0x000D, 8, 1040000000, 1060000000)),
                zf.Entry("UXSHORT.TXT", b"p", date=zf.dos_datetime(2001, 2, 4, 4, 5, 6), extra=struct.pack("<HHI", 0x5855, 4, 1040000000)),   # UX shorter than 8 bytes: DOS time
                zf.Entry("UT_UX.TXT", b"q", date=old, extra=zf.extra_timestamp(1000000000) + struct.pack("<HHII", 0x5855, 8, 1, 1050000000)),   # UX after UT: ignored
                zf.Entry("UX_UT.TXT", b"r", date=old, extra=struct.pack("<HHII", 0x5855, 8, 1, 1050000000) + zf.extra_timestamp(1000000000)),   # UT after UX: UT
                zf.Entry("UX_UTNOMT.TXT", b"s", date=zf.dos_datetime(2001, 2, 4, 4, 5, 8), extra=struct.pack("<HHII", 0x5855, 8, 1, 1050000000) + struct.pack("<HHB", 0x5455, 1, 0)),   # UT without mtime discards the UX time: DOS
                zf.Entry("UX2_UX.TXT", b"t", date=zf.dos_datetime(2001, 2, 4, 4, 5, 10), extra=struct.pack("<HHHH", 0x7855, 4, 0, 0) + struct.pack("<HHII", 0x5855, 8, 1, 1050000000)),   # UX after Ux: ignored
                zf.Entry("UT_UT.TXT", b"u", date=old, extra=zf.extra_timestamp(1000000000) + zf.extra_timestamp(1100000000)),   # the last block wins
                zf.Entry("UT_UTNOMT.TXT", b"v", date=zf.dos_datetime(2001, 2, 4, 4, 5, 12), extra=zf.extra_timestamp(1000000000) + struct.pack("<HHB", 0x5455, 1, 0)),   # the last UT replaces the earlier: no mtime, DOS
                zf.Entry("HIGH.TXT", b"w", date=old, extra=zf.extra_timestamp(0x90000000)),   # bit 31 set with a pre-2038 DOS time: block ignored, DOS time
                zf.Entry("HIGH2038.TXT", b"x", date=zf.dos_datetime(2038, 1, 19, 0, 0, 0), extra=zf.extra_timestamp(0x90000000)),   # bit 31 set with a DOS time >= 2038-01-18: trusted (unsigned)
                zf.Entry("ZERO.TXT", b"h", date=zf.dos_datetime(2003, 3, 3, 3, 3, 2), extra=zf.extra_timestamp(0)),
                zf.Entry("BADDATE.TXT", b"i", date=(0, ((2000 - 1980) << 9) | 1)),
                # Round 4: UnZip reads the LOCAL header's extra field and DOS time (close_outfile), never the central one
                zf.Entry("LOC_UT.TXT", b"y", date=old, local_extra=zf.extra_timestamp(1000000000), central_extra=zf.extra_timestamp(1100000000)),   # fields disagree: the local one
                zf.Entry("LOC_ONLY.TXT", b"z", date=old, local_extra=zf.extra_timestamp(1000000000), central_extra=b""),   # time only in the local header
                zf.Entry("CEN_ONLY.TXT", b"A", date=old, local_extra=b"", central_extra=zf.extra_timestamp(1100000000)),   # time only in the central record: DOS time (no central fallback)
                zf.Entry("LOC_DOS.TXT", b"B", date=zf.dos_datetime(2001, 2, 3, 4, 5, 6), local_date=zf.dos_datetime(1996, 4, 18, 21, 30, 0), local_extra=zf.extra_timestamp(0x90000000), central_extra=b""),   # bit 31 judged against the LOCAL DOS time (1996): ignored
                zf.Entry("LOC_DOS2.TXT", b"C", date=zf.dos_datetime(1996, 4, 18, 21, 30, 0), local_date=zf.dos_datetime(2038, 1, 19, 0, 0, 0), local_extra=zf.extra_timestamp(0x90000000), central_extra=b""),   # local DOS time >= 2038: trusted
                zf.Entry("OLD/", b"", method=0, date=zf.dos_datetime(1995, 6, 7, 8, 9, 10)),
                zf.Entry("OLD/IN.TXT", b"j", date=zf.dos_datetime(2005, 1, 2, 3, 4, 6)),
            ]
            (folder / "dated.zip").write_bytes(zf.build(entries))
            return folder
        sources = ["tests/host/desktop/files_extract_test.c", "tests/host/desktop/fake_vfs.c", "apps/files/zip.c",
                   "apps/files/app.c", "apps/files/model.c", "apps/files/transfer.c", "apps/files/clipboard.c",
                   "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "apps/desktop/protocol.c", *TOOLKIT,
                   *(str(p.relative_to(ROOT)) for p in sorted((ROOT / "sdk/libzip").glob("*.c")))]
        sources += ["apps/w32srv/" + n + ".c" for n in ("registry", "storage", "defaults", "directory", "protocol", "posix_io")]
        l10n = load("files_extract_l10n", ROOT / "scripts/l10n.py")
        actual = {}
        with tempfile.TemporaryDirectory(prefix="extract-locale-", dir=self.parent) as temp:
            l10n.compile_all(ROOT, Path(temp))
            for language in ("en", "it"):
                locale = {"LC_ALL": "C"} if language == "en" else {"LC_ALL": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": temp}
                review = os.environ.get("CIUKI_FONT_REVIEW")
                if review: locale["CIUKI_FONT_REVIEW"] = str(Path(review) / language)
                with patch.dict(os.environ, locale):
                    stdout, actual[language] = self.run_harness("files-extract", sources, fixture, frames=True,
                        cflags=("-DUSE_FILE32API", "-DCIUKI_SYSTEM_CLIPBOARD", "-pthread", "-I", str(ROOT / "sdk/win32/include")))
                self.assertIn("PASS fx-extractprogress progress dialog", stdout)
                self.assertIn("PASS fx-extractprogress archive dates", stdout)
        pins = json.loads((ROOT / "tests/host/desktop/files-extract-goldens.json").read_text())
        if not pins:
            print("FILES_EXTRACT_GOLDENS", json.dumps(actual, indent=2, sort_keys=True))
            self.fail("Extract progress frames need visual review and pins")
        for language in actual: self.check_frames(actual[language], pins[language], "FILES_EXTRACT_" + language)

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
        # fx-integfix11 (2026-11-29): explorer-desktop-namespace and explorer-tree-context re-pinned. Rendered at
        # fx-cxdeskicons (0315431de) and its parent from exported trees: the parent gives the old pins, 0315431de
        # exactly the new digests (My Documents draws the documents-folder picture), as recycle-goldens.json.
        self.check_frames(digests, json.loads((ROOT / "tests/host/desktop/files-parity-goldens.json").read_text()), "FILES_PARITY")

    def test_files_renameedit(self):
        """fx-renameedit: Files' inline rename in every view, Ciuki Blue and High Contrast Black (toolkit label editor)."""
        stdout, digests = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", "apps/desktop/settings.c", *TOOLKIT, "tests/host/l10n/fit/overlap_test.c"], "--renameedit", frames=True)
        self.assertIn("PASS fx-renameedit Files:", stdout)
        self.assertEqual(len(digests), 94)   # round 2: + 7 folder-tree frames per look
        # fx-redsui (2026-11-24): the 47 files-rename-hc-black-* pins re-pinned for fx-xprocwin round 6 (a non-skin scheme's
        # menu row is iMenuHeight + 1 = 19 px in the unchanged 20 px bar: menu-bar text 1 px lower, nothing else), reviewed.
        self.check_frames(digests, json.loads((ROOT / "tests/host/desktop/renameedit-goldens.json").read_text())["files"], "RENAMEEDIT_FILES")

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
                    self.assertIn("PASS fx-inuse Files job log", stdout)
                    # Retry/Cancel for in-use, media, capacity and access refusals.
                    self.assertEqual(len(digests), 5)

    def explorer_regression(self, case):
        stdout, _ = self.run_harness("files-explorer", ["tests/host/desktop/files_explorer_test.c",
            "tests/host/desktop/fake_vfs.c", "apps/files/app.c", "apps/files/model.c",
            "apps/files/transfer.c", "apps/desktop/settings.c", *TOOLKIT, "tests/host/l10n/fit/overlap_test.c"], case)
        self.assertIn("PASS fx-bc-fm1", stdout)

    def test_files_explorer_reload_favorites(self):
        self.explorer_regression("--reload-favorites")

    def test_area_pointer_geometry(self):
        self.explorer_regression("--areatest-point")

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
        self.assertIn("PASS fx-areafix-life2 Dial-Up Networking", stdout)
        # fx-w98ui: dialup-connected, dialup-folder and find-computer re-pinned after review (list gutter).
        # fx-gap61 NW-11: dialup-server-types re-pinned after review (Enable software compression, on by default).
        # fx-areafix-life2: dialup-connected re-pinned (the busy note says the connection stays while the
        # window is open: the call runs in this window); dialup-close-question is the close-time question.
        self.assertEqual(digests, {
            "dialup-close-question.xrgb": "e1f2010f5e0c9127d8cf2f69fea503c22ded7aefd86d816a919187a80aa2a2ec",
            "dialup-connected.xrgb": "79ae311f0ed2faa81046942f8d779044ca36750d0828c8c41f1fc1d1077345b7",
            "dialup-folder.xrgb": "4b4a11426281643dc001611a0086a0bfe75e80411655c221f86fab09c77ef3c1",
            "dialup-properties.xrgb": "cd560076e59c0f4701a0cd74e7d256054a6a806d45c38bc692e3d99961c512da",
            "dialup-server-types.xrgb": "6ed08a395cb4a42a432eecc1973dfaf52309971978b58051dc6aefdf7d91df12",
            "dialup-tcpip.xrgb": "a8c335c2f62ccb688c47116438d6b7d3b44f8d8d4f479868445b58f2dfede4e0",
            "dialup-vpn.xrgb": "ed094932cd809c38e595e11949d5ad99412a150542d6de47530336a7f5c54a33",   # fx-net-scope: Microsoft VPN Adapter
            "find-computer.xrgb": "d161aa1edb57d6f21c48ac498f48c41105de8d1bdaac88f0d920e25cf3e6c781",
            "find-computer-it.xrgb": "389363c06adf45976d8e276f8e47d1c90596ea66f3ffcd1f76d15327b247d386",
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
                                             "apps/files/app.c", "apps/files/model.c", "apps/files/transfer.c", *TOOLKIT], portrait, pictures, frames=True,
                                cflags=("-Wl,--wrap=pthread_create",))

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

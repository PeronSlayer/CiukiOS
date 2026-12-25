"""Native production desktop tests with fake surfaces/channels; never boots QEMU."""
# SPDX-License-Identifier: MIT
import concurrent.futures
import errno
import hashlib
import json
import importlib.util
import os
import re
import shutil
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import importlib.util as _review_util  # optional PNG review copies (frame_review.py, any import mode)
_review_spec = _review_util.spec_from_file_location("frame_review", __file__.rsplit("/", 1)[0] + "/frame_review.py")
_review = _review_util.module_from_spec(_review_spec); _review_spec.loader.exec_module(_review)
capture = _review.capture
from unittest.mock import patch
import zlib

sys.dont_write_bytecode = True
# F2-81: intentional two-bar shell/theme changes; docs/design/desktop-shell.md.

ROOT = Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]
# The desktop shell's units (apps/desktop/build_desktop.py SHELL, without the stb decoder) and the toolkit
# primitives it draws with: every host build of the production desktop links them.
SHELL_SOURCES = [ROOT / "apps/desktop" / n for n in ("shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c", "settings_io.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")] + \
                [ROOT / "apps/libdeskui" / n for n in ("draw.c","widgets.c","list.c","menu.c","dialog.c", "controls.c", "commdlg.c","textarea.c")] + \
                [ROOT / "apps/desktop/firstboot_games.c"] + \
                [ROOT / "sdk/libreg" / n for n in ("registry.c", "storage.c", "hardware.c", "transport.c")]

# F2-62: production shell, menus and modal frames; lead reviews the paired PNGs.
# F2-63: re-recorded for the pinned FreeType UI atlases (build/host/f2-63 before/after).
# 2026-10-15 (main after f2-63 + f2-64): the three dialogs frames re-recorded on the combined tree (f2-64 message boxes in FreeType), reviewed against the 9a05ab9f renders.
# F2-67: recorded caption controls and owner-centred shell messages; paired PNGs await lead review.
# F2-67 + F2-68: caption changes and selection rendering combined; shared frames re-recorded.
# F4-30 (2026-10-18): reviewed Places in the shared Open/Save dialog;
# only the dialog frames change.
# 2026-10-18 (main after f4-30 + f2-81): the dialogs frames re-recorded on the combined tree (Places pane in the two-bar shell), reviewed by the lead.
# F2-82: intentional orb geometry, well and sphere changes in shell frames.
# F2-83: shaded bars, coverage rims and task buttons; desktop-shell.md.
# G16 (2026-10-24): the two dialogs frames show the toolkit Open dialog (New Folder, List/Details, Files of type).
# F2-99: only the new software arrow/shadow footprint differs (integ-fix1 pixel comparison).
# Fix C (2026-10-24): reviewed G16b/G28b dialogs in the G23 appearance tree; see build/codex/fixc-report.md.
# fx-suitefix2: both complete frames visually reviewed after the integrated UI lanes.
RUN_GOLDEN = "ad59e7c271e7a5292b99c0d32f43c4fc3d59fa6b9bd7e6958fe4aabadef2227e"   # fx-area-shell: dialog caption without minimise, drawn combo arrow; reviewed
SHUTDOWN_GOLDEN = "0ef9647eecac4ae685569c27ce3ad76a664c933cf9914b4a7c9b2338b6731299"   # fx-area-shell: dialog caption without minimise, drawn combo arrow; reviewed
# fx-w98audit: the two dialogs frames show the Start menu with "&Log Off..." (access key L), reviewed.
# fx-redsui (2026-11-24): both *-dialogs frames re-pinned for fx-uismall's Look in text (C:\Documents\ciuki for
# /Documents/ciuki); the pixel diff is confined to the Look in field (532,267)-(644,279), reviewed.
LOOK_GOLDENS = {
    "ciuki-blue-desktop.ppm": "91cd0a1e9f5989e629d054aae8766f67dd8dd6a3b75272f0e8b7702d4f96c61f",
    "ciuki-blue-dialogs.ppm": "9633766b4788d78263deaf0ba6164c1330b7e80bb8ab00195bf30ad6571fee7e",
    "ciuki-blue-tray-disabled.ppm": "76e1cd6447490270edfa78d546354f08a3b59e5e01174bdc55df95f96e0b545f",
    "ciuki-blue-tray-media.ppm": "86867cae93aac1642176c38a89438e95afb26c0655e7100e274e7cd3dba01444",
    "platinum-desktop.ppm": "531b58274dac3516a66fab09690374bf8373f6e244943b21ea53874025c7f3c0",
    "platinum-dialogs.ppm": "04b04cc6746cae382aa0d3dd069dd351077342485d2bcd38ffdca29b81941abe",
    "platinum-tray-disabled.ppm": "84c4cfa570375c8235def9e60890d3ac4159fa00dbb50552ef00daf20ccd3820",
    "platinum-tray-media.ppm": "2349d04fa1ce271b2501f4183a430d7c73983d0ae7164d397a3eaf6e5191c732"
}

# Public set-1 codes the kernel reports for the QMP qcodes of the desktop cases (E0 keys | 0x100).
QCODES = {**{c: s for c, s in zip("qwertyuiop", range(0x10, 0x1a))}, **{c: s for c, s in zip("asdfghjkl", range(0x1e, 0x27))},
          **{c: s for c, s in zip("zxcvbnm", range(0x2c, 0x33))}, **{c: s for c, s in zip("1234567890", range(0x02, 0x0c))},
          "spc": 0x39, "ret": 0x1c, "esc": 0x01, "tab": 0x0f, "backspace": 0x0e, "shift": 0x2a, "ctrl": 0x1d, "alt": 0x38,
          "dot": 0x34, "slash": 0x35, "comma": 0x33, "minus": 0x0c, "f1": 0x3b, "f2": 0x3c, "f4": 0x3e, "f5": 0x3f,
          "f9": 0x43, "f10": 0x44, "f11": 0x57, "f12": 0x58, "up": 0x148, "down": 0x150, "left": 0x14b, "right": 0x14d,
          "meta_l": 0x15b, "home": 0x147, "end": 0x14f, "delete": 0x153}
# Pacing and guest-speed models of tests/host/desktop/app_replay.c.
REPLAY_MODELS = {
    # The declared pauses; a launched program's first turn 0.8 s after its spawn.
    "declared": ["--start-delay-ms", "800"],
    # The first QEMU run of files-qemu-t23 (2026-10-11): 0.19 s per 60 ms batch and 0.33 s per 100 ms batch
    # (runner loop plus QMP under TCG); programs ready 2.5 s after their spawn; slower desktop and program turns.
    "measured": ["--overhead-ms", "90", "--pause-scale-pct", "240", "--start-delay-ms", "2500",
                 "--desktop-cost-ms", "60", "--app-cost-ms", "20"],
}
# Programs ready only 8 s after their spawn, longer than every script's wait after a launch, at the runner
# pace of images 639bcca5/2fdd515a (about 110 ms per 100 ms batch): on 2fdd515a files-qemu-t23 clicked
# into a Files window that was not ready (keys=0, survivor_exit:0). The desktop holds the scripted input
# until the launched program's first frame (desktop.c scenario_hold) and replays it with its spacing.
REPLAY_MODELS["late-start"] = ["--overhead-ms", "10", "--start-delay-ms", "8000", "--desktop-cost-ms", "60",
                               "--app-cost-ms", "20"]
# The F12 shell case also runs with a slow desktop turn (300 ms per loop): its final stage (the
# demo's reap) then lands after the last input event, as on QEMU image d964369f (keys=0 there).
SHELL_MODELS = {**REPLAY_MODELS, "slow-desktop": ["--start-delay-ms", "800", "--desktop-cost-ms", "300"],
                # f2-65, image eb774bb9: the desktop repainted the idle screen on every loop at interactive
                # priority and its normal-priority clients got under 1 % of the CPU. The Start-menu demo then
                # answered its close request only after DESK_CLOSE_NS, the desktop terminated it (status 15),
                # the case stayed at stage 5 and reported keys=0 motion=47 buttons=12. One second per program
                # turn reproduces that failure without the demo's per-turn queue drain.
                "slow-client": ["--start-delay-ms", "800", "--app-cost-ms", "1000"],
                # A desktop loop of 1 ms: a settled interaction stage must not present frames on every loop.
                "fast-desktop": ["--start-delay-ms", "800", "--desktop-cost-ms", "1"]}
# The probe's interaction window (src/kernel/probes/f2_probes_desktop.c, interaction stage): 60 s, 180 s
# once an app case (files=1/note=1) reports. The Task Manager scenario sends no app flag, so it keeps 60 s.
TASKS_WINDOW_S = 60
APP_WINDOW_S = 180


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def payload_fixture_bytes(sources, directories):
    """Room for payloads, FAT metadata and cluster/directory allocation slack."""
    mib = 1024 * 1024
    total = sum(source.stat().st_size for source in sources.values())
    # mkfs.fat selects FAT/cluster geometry from the volume size. Allow 25%
    # (at least 16 MiB) for metadata/headroom plus a maximum 64 KiB cluster
    # of slack per file/directory. Keep the old minimum, round up to MiB.
    margin = max((total + 3) // 4, 16 * mib)
    required = total + margin + 64 * 1024 * (len(sources) + len(directories))
    return max(64 * mib, ((required + mib - 1) // mib) * mib)


def xrgb_to_rgb(data):
    rgb = bytearray(len(data) // 4 * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = data[2::4], data[1::4], data[0::4]
    return bytes(rgb)


def write_png(path, width, height, rgb):
    """An 8-bit RGB PNG of review renders (CIUKI_WALL_FRAMES); never evidence."""
    raw = b"".join(b"\0" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def control_frame(test, name, pixels, width, height):
    """Pinned production applet frames; PNGs are review copies."""
    path=ROOT / "tests/host/desktop/control-goldens.json"
    expected=json.loads(path.read_text()) if path.exists() else {}
    digest=hashlib.sha256(pixels).hexdigest()
    capture(name,pixels,width,height)  # retain the failing frame for review before changing a pin
    if os.environ.get("CIUKI_RECORD_CONTROL_GOLDENS") == "1":
        expected[name]=digest
        path.write_text(json.dumps(expected,indent=2,sort_keys=True)+"\n")
    else:
        test.assertEqual(digest,expected.get(name),name)


class DesktopTests(unittest.TestCase):
    def test_shell_suite_uses_existing_runner(self):
        path = str(ROOT / "scripts/test")
        sys.path.insert(0, path)
        try:
            runner = load("desktop_shell_runner_test", ROOT / "scripts/test/run.py")
            suite = json.loads((ROOT / "tests/suites/f2-desktop.json").read_text())
            shell = [c for c in suite["cases"] if c["id"].startswith("desktop-shell-")]
            self.assertEqual({c["profile"] for c in shell}, {"qemu-t23", "qemu-e500"})
            self.assertEqual(len(shell), 2)
            for case in shell:
                self.assertTrue(case["desktop_screen"])
                runner.Actions(case["actions"])
                batches = case["actions"][0]["batches"]
                keys = [e["data"] for b in batches for e in b["events"] if e["type"] == "key"]
                self.assertEqual([(k["key"]["data"], k["down"]) for k in keys],
                                 [("f12", True), ("f12", False), ("meta_l", True), ("r", True),
                                  ("r", False), ("meta_l", False)] +
                                 [(key, down) for key in ("d", "e", "m", "o", "ret", "a") for down in (True, False)])
                predicate = next(p for p in case["expected"]["predicates"] if p.get("where", {}).get("stage") == "after")
                self.assertEqual(predicate["fields"]["keys"], {"eq": 4})
        finally:
            sys.path.remove(path)

    def test_run_dialog_layout_frame(self):
        """qa4: the Run dialog draws its explanation once (no overlapping lines), Windows 98 layout."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-run-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "capture"
            sources = [ROOT / "apps/desktop" / n for n in ("client.c", "protocol.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "compositor_capture.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(p) for p in sources), "-o", str(binary)], check=True, env=env)
            c = load("capture_portrait_run", ROOT / "apps/desktop/convert_portrait.py")
            source = folder / "portrait.xrgb"
            source.write_bytes(c.convert(ROOT / "assets/brand/ciuki-logo.png"))
            target = folder / "run.xrgb"
            subprocess.run([str(binary), str(source), str(target), "run"], check=True, env=env)
            pixels = target.read_bytes()
            self.assertEqual(len(pixels), 640*480*4)
            capture("desktop-run", pixels, 640, 480)
            actual = hashlib.sha256(pixels).hexdigest()
            if RUN_GOLDEN == "PIN-FROM-FIRST-RUN": print("RUN_GOLDEN", actual)
            else: self.assertEqual(actual, RUN_GOLDEN)

    def test_shutdown_dialog_layout_frame(self):
        """Visual audit E: Shut Down CiukiOS is the Windows 98 dialog: icon, question, radio group, OK / Cancel / Help."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-shutdown-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "capture"
            sources = [ROOT / "apps/desktop" / n for n in ("client.c", "protocol.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "compositor_capture.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(p) for p in sources), "-o", str(binary)], check=True, env=env)
            c = load("capture_portrait_shutdown", ROOT / "apps/desktop/convert_portrait.py")
            source = folder / "portrait.xrgb"
            source.write_bytes(c.convert(ROOT / "assets/brand/ciuki-logo.png"))
            target = folder / "shutdown.xrgb"
            subprocess.run([str(binary), str(source), str(target), "shutdown"], check=True, env=env)
            pixels = target.read_bytes()
            self.assertEqual(len(pixels), 640*480*4)
            capture("desktop-shutdown", pixels, 640, 480)
            actual = hashlib.sha256(pixels).hexdigest()
            if SHUTDOWN_GOLDEN == "PIN-FROM-FIRST-RUN": print("SHUTDOWN_GOLDEN", actual)
            else: self.assertEqual(actual, SHUTDOWN_GOLDEN)

    def test_plain_screen_digest_and_shell_portrait(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-screen-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "capture"
            sources = [ROOT / "apps/desktop" / n for n in ("client.c", "protocol.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "compositor_capture.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(p) for p in sources), "-o", str(binary)], check=True, env=env)
            c = load("capture_portrait", ROOT / "apps/desktop/convert_portrait.py")
            portrait = c.convert(ROOT / "assets/brand/ciuki-logo.png")
            source = folder / "portrait.xrgb"
            source.write_bytes(portrait)
            for mode in ("plain", "shell", "about"):
                target = folder / (mode + ".xrgb")
                subprocess.run([str(binary), str(source), str(target), mode], check=True, env=env)
                pixels = target.read_bytes()
                self.assertEqual(len(pixels), 640*480*4)
                capture("desktop-" + mode, pixels, 640, 480)
                if mode == "plain":
                    # F2-62: the missing-settings desktop now uses Ciuki Blue.
                    # F2-63: re-recorded for the pinned FreeType UI atlases.
                    # F2-99: original cursor silhouette and software shadow.
                    # fx-13: cursor set scaled to the classic 13x19 arrow.
                    # fx-startbar: the plain compositor's top bar is 24 px with its outline row.
                    pinned = "29c86cf6ea93bd4f92e8f97aec8dd6ce001ce22990aab879f052d39e06580102"
                    actual = hashlib.sha256(pixels).hexdigest()
                    self.assertEqual(actual, pinned)
                else:
                    # The Ciuki button at the left end of the top bar (desktop.h DESK_START_*) shows the
                    # approved portrait area-averaged to 24 px (shell.c desk_shell_icon "ciuki"), centred
                    # in the orb and pressed in by 1 px while the menu is open
                    # ("shell" mode). Every cell the portrait covers fully is the exact average of its
                    # source block.
                    geometry=json.loads((ROOT / "apps/desktop/start-orb.json").read_text())
                    size=geometry["portrait"]["size"]
                    shift=geometry["portrait"]["pressed_shift"] if mode == "shell" else 0
                    x0=geometry["orb_box"][0]+geometry["portrait"]["offset"][0]+shift
                    y0=geometry["orb_box"][1]+geometry["portrait"]["offset"][1]+shift
                    full = 0
                    for y in range(size):
                        for x in range(size):
                            block = [portrait[(yy*256+xx)*4:(yy*256+xx)*4+3]
                                     for yy in range(y*256//size, (y+1)*256//size) for xx in range(x*256//size, (x+1)*256//size)]
                            ink = [b for b in block if b != bytes((0x64, 0x55, 0x37))]
                            if len(ink) != len(block):
                                continue
                            # fx-t31-ui: the C2 medallion masks the portrait to its inscribed circle.
                            if any((2*cx-size)**2+(2*cy-size)**2 > size*size for cx in (x, x+1) for cy in (y, y+1)):
                                continue
                            full += 1
                            expected = bytes(sum(b[k] for b in ink) // len(ink) for k in range(3))
                            offset = ((y0+y)*640+x0+x)*4
                            self.assertEqual(pixels[offset:offset+3], expected, (mode, x, y))
                    self.assertGreater(full, 100)

    def test_look_reference_frames(self):
        """ui-look: every theme renders the reference desktop and dialogs frames, and the themes differ."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-look-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            flags = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                     "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include")]
            plain = [ROOT / "tests/host/desktop/fake.c", *(ROOT / "apps/desktop" / f"{n}.c" for n in
                                                           ("client", "protocol", "input", "compositor", "theme",
                                                            "shell", "autoplay", "autoplay_content", "settings", "power_policy", "wallpaper", "keymap", "image", "folder"))]
            plain += [ROOT / "apps/files" / n for n in ("model.c","transfer.c")]
            posix = [ROOT / "tests/host/desktop/look_capture.c", *(ROOT / "apps/libdeskui" / f"{n}.c" for n in
                                                                   ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea",
                                                                    "icons", "icon_map", "iconx", "fileicon"))]
            icons = load("look_icon_assets", ROOT / "tests/host/desktop/icon_assets.py").defines()
            objects = []
            for k, source in enumerate([*plain, *posix]):
                target = folder / f"{k}-{source.stem}.o"
                subprocess.run([*flags, *(["-D_POSIX_C_SOURCE=200809L", *icons] if source in posix else []), "-c", str(source),
                                "-o", str(target)], check=True, env=env)
                objects.append(str(target))
            binary = folder / "look"
            subprocess.run(["clang", "-fsanitize=address,undefined", *objects, "-o", str(binary)], check=True, env=env)
            c = load("look_portrait", ROOT / "apps/desktop/convert_portrait.py")
            (folder / "portrait.xrgb").write_bytes(c.convert(ROOT / "assets/brand/ciuki-logo.png"))
            frames = folder / "frames"; frames.mkdir()
            subprocess.run([str(binary), str(folder / "portrait.xrgb"), str(frames)], check=True, env=env, capture_output=True)
            names = sorted(p.name for p in frames.glob("*.ppm"))
            self.assertEqual(names, sorted(f"{t}-{w}.ppm" for t in ("platinum", "ciuki-blue")
                                           for w in ("desktop", "dialogs", "tray-disabled", "tray-media")))
            digests = {n: hashlib.sha256((frames / n).read_bytes()).hexdigest() for n in names}
            for n in names:
                capture("look-" + Path(n).stem, (frames / n).read_bytes())
            self.assertEqual(len(set(digests.values())), 8)
            # Desktop icon labels over the default wallpaper, the owner's Ciuk2 scene (owner feedback 2026-10-12:
            # labels must stay readable on any wallpaper): look_capture's wallpaper mode renders the six desktop
            # icons with Documents selected, and the same desktop with the icons off.
            wall = folder / "wall"; wall.mkdir()
            subprocess.run([str(binary), str(folder / "portrait.xrgb"), str(wall), str(ROOT / "assets/wallpapers/ciuki/Ciuk2.png")],
                           check=True, env=env, capture_output=True)
            for p in wall.glob("*.ppm"):
                capture("look-" + p.stem, p.read_bytes())
            for theme in ("platinum", "ciuki-blue"):
                with self.subTest(theme=theme):
                    self.check_icon_labels(wall / f"{theme}-wallpaper.ppm", wall / f"{theme}-wallpaper-plain.ppm")
            target = os.environ.get("CIUKI_LOOK_FRAMES")
            if target:
                Path(target).mkdir(parents=True, exist_ok=True)
                for n in [*names, *(p.name for p in wall.glob("*.ppm"))]:
                    shutil.copy2(frames / n if (frames / n).exists() else wall / n, Path(target) / n)
            print("LOOK_FRAMES", json.dumps(digests, sort_keys=True))
            self.assertEqual(digests, LOOK_GOLDENS)

    def check_icon_labels(self, icons_ppm, plain_ppm):
        """shell.c draw_icons: 48 px icons in 96 x 94 cells from (8, 34) down the left edge; each label block (the
        cell's last 40 rows) holds white Inter 13 text over a soft dark halo blended into the wallpaper; the selected
        label (Documents) sits in a translucent rounded box; nothing is drawn outside the cells."""
        def pixels(path):
            data = path.read_bytes()
            magic, w, h, depth, raster = data.split(maxsplit=4)
            self.assertEqual((magic, int(w), int(h), depth), (b"P6", 1024, 768, b"255"))
            return raster
        icons, plain = pixels(icons_ppm), pixels(plain_ppm)
        row = 1024 * 3
        # fx-startbar: the grid starts 10 px below the 24 px top bar.
        top = json.loads((ROOT / "apps/desktop/start-orb.json").read_text())["bar_height"] + 10
        x0, y0, cw, ch, label_top, cells = 8, top, 96, 94, 54, 4   # G19: Network Neighborhood is the fourth default icon
        for y in range(768):
            a, b = icons[y * row:(y + 1) * row], plain[y * row:(y + 1) * row]
            if y0 <= y < y0 + cells * ch:
                self.assertEqual((a[:x0 * 3], a[(x0 + cw) * 3:]), (b[:x0 * 3], b[(x0 + cw) * 3:]), y)
            else:
                self.assertEqual(a, b, y)
        luma = lambda p: 299 * p[0] + 587 * p[1] + 114 * p[2]
        for k in range(cells):
            white = darker = lighter = 0
            levels, colours = set(), set()
            for y in range(y0 + k * ch + label_top, y0 + (k + 1) * ch):
                for x in range(x0, x0 + cw):
                    at = y * row + x * 3
                    p, q = icons[at:at + 3], plain[at:at + 3]
                    colours.add(p)
                    if p != q and min(p) >= 230:                # white glyph cores
                        white += 1
                    elif luma(p) < luma(q):
                        darker += 1
                        levels.add((luma(q) - luma(p)) // 2000)
                    elif p != q:
                        lighter += 1                                # anti-aliased glyph edges (and the selection box)
            self.assertGreater(white, 15, k)                        # the text
            self.assertGreater(darker, 300, k)                      # the halo around it
            self.assertGreater(len(levels), 12, k)                  # soft (many levels), not a hard outline
            if k != 1:
                self.assertGreater(darker, 2 * lighter, k)          # a halo darkens; only the glyph edges lighten
            else:
                self.assertGreater(len(colours), 200)               # translucent box: the wallpaper shows through

    def test_wallpaper_fill(self):
        """wallpaper_mode=fill: the uniform cover scale and centred crop against the stretch it crops (4:3, wide,
        tall, up and down), the desktop.cfg mode names and values, the default (Ciuk2, fill) and its round trip,
        and the owner's Ciuk2 scene decoded as the desktop decodes it (wallpaper_test.c)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-wallpaper-", dir=parent) as temp:
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = Path(temp) / "wallpaper-test"
            sources = [ROOT / "tests/host/desktop/wallpaper_test.c",
                       *(ROOT / "apps/desktop" / f"{n}.c" for n in ("settings", "power_policy", "wallpaper", "theme", "image"))]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined", "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *map(str, sources), "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary), str(ROOT / "assets/wallpapers/ciuki/Ciuk2.png")], check=True, env=env,
                                    capture_output=True, text=True)
        # 1448x1086 is 4:3: in the 1024x704 work area of 1024x768 it scales by 1024/1448 to 1024x768 and loses
        # 32 rows (45 source rows) at the top and at the bottom, nothing at the sides.
        self.assertIn("fill Ciuk2: 1448x1086 into 1024x704: scaled 1024x768, crop 0 columns and 32 rows per side", result.stdout)
        self.assertIn("PASS wallpaper fill", result.stdout)
        print(result.stdout.strip())

    def test_default_desktop_wallpaper(self):
        """The default desktop at 1024x768 as the production shell draws it: the desktop.cfg defaults
        (/system/wallpapers/Ciuk2.png, fill) with the owner's scene decoded. The scene reaches both sides of the
        work area (no desktop-colour bands) and run.py's normal-boot screen heuristic passes on the frame.
        CIUKI_WALL_FRAMES=<dir> keeps default-desktop.png for review."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-default-wall-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "capture"
            sources = [ROOT / "apps/desktop" / n for n in ("client.c", "protocol.c", "input.c", "compositor.c", "theme.c", "image.c")]
            sources += SHELL_SOURCES + [ROOT / "tests/host/desktop" / n for n in ("fake.c", "compositor_capture.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c","icon_map.c","iconx.c","fileicon.c")]
            icons=load("wall_icons",ROOT / "tests/host/desktop/icon_assets.py")
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-Wall", "-Wextra", "-Werror", "-DCAPTURE_DECODE",
                            "-DCAPTURE_ICONS",*icons.defines(),
                            "-fsanitize=address,undefined", "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *map(str, sources), "-o", str(binary)], check=True, env=env)
            c = load("wall_portrait", ROOT / "apps/desktop/convert_portrait.py")
            (folder / "portrait.xrgb").write_bytes(c.convert(ROOT / "assets/brand/ciuki-logo.png"))
            path = str(ROOT / "scripts/test")
            sys.path.insert(0,path)
            try:
                runner = load("desktop_wall_runner",ROOT / "scripts/test/run.py")
            finally:
                sys.path.remove(path)
            for width,height in ((1024,768),(800,600)):
                geometry=f"{width}x{height}"
                target=folder / "default.xrgb"
                result=subprocess.run([str(binary),str(folder / "portrait.xrgb"),str(target),
                    "wallfile="+str(ROOT / "assets/wallpapers/ciuki/Ciuk2.png"),geometry],
                    check=True,env=env,capture_output=True,text=True)
                self.assertIn("WALLPAPER /system/wallpapers/Ciuk2.png 1448x1086 mode=fill",result.stdout)
                data=target.read_bytes(); self.assertEqual(len(data),width*height*4)
                rgb=xrgb_to_rgb(data)
                ppm=folder / "default.ppm"
                ppm.write_bytes(f"P6\n{width} {height}\n255\n".encode()+rgb)
                observed=runner.observe_normal_boot_screen(ppm,{"geometry":[width,height]})
                self.assertEqual(observed["failures"],[],geometry)
                self.assertLessEqual(observed["regions"]["background"]["fraction"],0.02)
                # This independent observer verifies the exact approved portrait's new position.
                self.assertTrue(runner.desktop_mark_visible(ppm),geometry)
                frames=os.environ.get("CIUKI_WALL_FRAMES")
                if frames:
                    Path(frames).mkdir(parents=True,exist_ok=True)
                    write_png(Path(frames) / f"default-desktop-{geometry}.png",width,height,rgb)
                desktop=bytes(((runner.DESK_BACKGROUND>>16)&255,(runner.DESK_BACKGROUND>>8)&255,runner.DESK_BACKGROUND&255))
                for x in (0,width-1):
                    self.assertFalse(any(rgb[(y*width+x)*3:(y*width+x)*3+3]==desktop
                                         for y in range(32,height-32)),(geometry,x))
                print("DEFAULT_DESKTOP",geometry,json.dumps({k:v["fraction"] for k,v in observed["regions"].items()},sort_keys=True))

    def test_control_display_positions(self):
        """Control Panel Display page: Center/Tile/Stretch/Fit/Fill in two rows under the monitor, clear of the
        other widgets; each saves its desktop.cfg mode and the preview follows it (control_test.c).
        CIUKI_WALL_FRAMES=<dir> keeps the rendered pages as PNG."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="control-display-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "control-test"
            icons = load("control_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")   # the guest's /system/icons store
            sources = ["tests/host/desktop/control_test.c", "apps/control/app.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c", "src/kernel/lib/sha256.c", "apps/desktop/power_policy.c", "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c", "apps/control/display.c", "apps/control/fonts.c", "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c", "apps/desktop/protocol.c",
                       *(f"apps/desktop/{n}.c" for n in ("settings", "sounds", "wallpaper", "image", "compositor", "theme")),
                       *(f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"))]
            ft = load("control_freetype", ROOT / "sdk/freetype/build.py"); library = ft.host()
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", *icons.defines(),
                            "-I", str(ROOT / "apps/control"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *CONTROL_INCLUDES, *ft.includes(), *(str(ROOT / s) for s in sources), str(library), "-pthread", "-lm", "-o", str(binary)], check=True, env=env)
            c = load("control_portrait", ROOT / "apps/desktop/convert_portrait.py")
            (folder / "portrait.xrgb").write_bytes(c.convert(ROOT / "assets/brand/ciuki-logo.png"))
            renders = folder / "renders"
            renders.mkdir()
            result = subprocess.run([str(binary), str(folder / "portrait.xrgb"), str(ROOT / "assets/wallpapers/ciuki"), str(renders)],
                                    check=False, env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn("PASS control display", result.stdout)
            self.assertIn("PASS fx-sshfix round 3 machine hibernation: the Hibernate tab", result.stdout)
            names = sorted(p.stem for p in renders.glob("*.xrgb"))
            self.assertEqual(names, ["control-display-fill", "control-display-fit", "control-display-migrated-fill", "control-home", "control-keyboard", "control-mouse", "control-mouse-pointers", "control-taskbar"])
            # Retain every frame before a pin mismatch stops the comparison.
            for name in names:
                width, height = map(int, (renders / f"{name}.size").read_text().split())
                capture(f"positions-{name}",(renders / f"{name}.xrgb").read_bytes(),width,height)
            for name in names:
                width, height = map(int, (renders / f"{name}.size").read_text().split())
                # Own namespace: test_devices pins control-keyboard in its initial state,
                # this harness after Save ("Saved and applied.").
                control_frame(self,f"positions-{name}",(renders / f"{name}.xrgb").read_bytes(),width,height)
            frames = os.environ.get("CIUKI_WALL_FRAMES")
            if frames:
                Path(frames).mkdir(parents=True, exist_ok=True)
                for name in names:
                    width, height = map(int, (renders / f"{name}.size").read_text().split())
                    write_png(Path(frames) / f"{name}.png", width, height, xrgb_to_rgb((renders / f"{name}.xrgb").read_bytes()))
        print(result.stdout.strip())

    def test_control_display_modes(self):
        """f2-37: mode transactions, query ABI, adapter page and review renders."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="control-modes-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "control-modes-test"
            icons = load("control_modes_icons", ROOT / "tests/host/desktop/icon_assets.py")
            sources = ["tests/host/desktop/control_modes_test.c", "apps/control/app.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c", "src/kernel/lib/sha256.c", "apps/desktop/power_policy.c", "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c", "apps/control/display.c", "apps/control/fonts.c", "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c",
                       *(f"apps/desktop/{n}.c" for n in ("protocol", "settings", "sounds", "wallpaper", "image", "compositor", "theme")),
                       *(f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"))]
            ft = load("control_modes_freetype", ROOT / "sdk/freetype/build.py"); library = ft.host()
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", *icons.defines(),
                            "-I", str(ROOT / "apps/control"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *CONTROL_INCLUDES, *ft.includes(), *(str(ROOT / s) for s in sources), str(library), "-pthread", "-lm", "-o", str(binary)], check=True, env=env)
            c = load("control_modes_portrait", ROOT / "apps/desktop/convert_portrait.py")
            (folder / "portrait.xrgb").write_bytes(c.convert(ROOT / "assets/brand/ciuki-logo.png"))
            renders = folder / "renders"; renders.mkdir()
            result = subprocess.run([str(binary), str(renders), str(folder / "portrait.xrgb")],
                                    check=False, env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn("PASS control display modes", result.stdout)
            for raw in renders.glob("*.xrgb"):
                width,height=map(int,raw.with_suffix(".size").read_text().split())
                capture(raw.stem,raw.read_bytes(),width,height)
            for raw in renders.glob("*.xrgb"):
                width,height=map(int,raw.with_suffix(".size").read_text().split())
                control_frame(self,raw.stem,raw.read_bytes(),width,height)
            frames = os.environ.get("CIUKI_WALL_FRAMES")
            if frames:
                Path(frames).mkdir(parents=True, exist_ok=True)
                for raw in renders.glob("*.xrgb"):
                    width, height = map(int, raw.with_suffix(".size").read_text().split())
                    write_png(Path(frames) / f"{raw.stem}.png", width, height, xrgb_to_rgb(raw.read_bytes()))
        print(result.stdout.strip())

    def test_control_display_async(self):
        """f2-88: Display Properties never decodes or blocks on the UI thread."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="control-async-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "control-async-test"
            icons = load("control_async_icons", ROOT / "tests/host/desktop/icon_assets.py")
            sources = ["tests/host/desktop/control_async_test.c", "tests/host/desktop/control_display_status_test.c", "tests/host/desktop/control_channel_host.c", "apps/control/decoder.c", "apps/control/app.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c", "src/kernel/lib/sha256.c", "apps/desktop/power_policy.c", "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c", "apps/control/display.c", "apps/control/fonts.c", "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c",
                       *(f"apps/desktop/{n}.c" for n in ("protocol", "settings", "sounds", "wallpaper", "image", "compositor", "theme")),
                       *(f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"))]
            ft = load("control_async_freetype", ROOT / "sdk/freetype/build.py"); library = ft.host()
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            '-DCP_THUMB_DIR="thumbnails"', "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", *icons.defines(),
                            "-I", str(ROOT / "apps/control"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include"),
                            "-I", str(ROOT / "tests/host/desktop"), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *CONTROL_INCLUDES, *ft.includes(), *(str(ROOT / s) for s in sources), str(library), "-pthread", "-lm", "-o", str(binary)], check=True, env=env)
            image = load("control_async_image", ROOT / "scripts/build_image.py")
            image.wallpaper_thumbnail_payloads(folder / "thumbnails")
            portrait = load("control_async_portrait", ROOT / "apps/desktop/convert_portrait.py")
            (folder / "portrait.xrgb").write_bytes(portrait.convert(ROOT / "assets/brand/ciuki-logo.png"))
            result = subprocess.run([str(binary), str(folder), str(folder / "portrait.xrgb")], check=False, env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS control async display", result.stdout)
            frames = {p.stem: hashlib.sha256(p.read_bytes()).hexdigest() for p in folder.glob("control-thumbnail-*.xrgb")}
            pins=ROOT / "tests/host/desktop/control-thumbnail-goldens.json"
            if os.environ.get("CIUKI_RECORD_CONTROL_GOLDENS") == "1":
                pins.write_text(json.dumps(frames,indent=2,sort_keys=True)+"\n")
            for raw in folder.glob("control-thumbnail-*.xrgb"):
                capture(raw.stem,raw.read_bytes(),560,436)
            self.assertEqual(frames, json.loads(pins.read_text()))
        print(result.stdout.strip())

    def test_control_decoder_worker(self):
        """f2-88c: real completion wait, single CPU and built-in thumbnail path."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="control-decoder-", dir=parent) as temp:
            binary = Path(temp) / "control-decoder-test"
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            sources = ["tests/host/desktop/control_decoder_test.c", "tests/host/desktop/control_channel_host.c", "apps/control/decoder.c", "apps/control/display.c", "apps/desktop/wallpaper.c", "apps/desktop/image.c",
                       "apps/desktop/settings.c", "apps/desktop/theme.c", "apps/desktop/protocol.c", "apps/desktop/compositor.c", "apps/desktop/sounds.c"]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            '-DCP_THUMB_DIR="thumbnails"',
                            "-I", str(ROOT / "apps/control"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *(str(ROOT / s) for s in sources), "-pthread", "-lm", "-o", str(binary)], check=True, env=env)
            thumbs = Path(temp) / "thumbnails"
            thumbs.mkdir()
            for i in range(1, 4):
                (thumbs / f"Ciuk{i}-192x144.raw").write_bytes(bytes((0x33, 0x22, 0x11, 0)) * (192 * 144))
            # 2x2 24-bit BMP, two padded scanlines.
            import struct
            bmp = struct.pack("<2sIHHI", b"BM", 70, 0, 0, 54) + struct.pack("<IiiHHIIiiII", 40, 2, 2, 1, 24, 0, 16, 0, 0, 0, 0)
            (Path(temp) / "user.bmp").write_bytes(bmp + bytes((0x33, 0x22, 0x11, 0x66, 0x55, 0x44, 0, 0)) * 2)
            result = subprocess.run([str(binary), temp, str(ROOT / "assets/wallpapers/ciuki/Ciuk2.png")], check=False, env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS control decoder", result.stdout)
        print(result.stdout.strip())

    def test_stfiles_pointer_preparation(self):
        self.test_shell_launcher(pointer_only=True)

    def test_areatest_launcher(self):
        self.test_shell_launcher(areatest_only=True)

    def test_shell_launcher(self, pointer_only=False, areatest_only=False):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-launch-", dir=parent) as temp:
            folder = Path(temp)
            inc = folder / "include/ciuki"
            inc.mkdir(parents=True)
            for name in ("channel.h", "surface.h", "spawn.h", "proc.h", "audio.h", "net.h", "media.h", "power.h", "display.h", "registry.h", "audio_preference.h", "fileinfo.h"):
                shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / name, inc / name)
            for name in ("runtime.h", "raw.h"):
                (inc / name).write_text("/* supplied by host harness */\n")
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            binary = folder / "launch-test"
            sources = [ROOT / "apps/desktop" / n for n in ("client.c", "protocol.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "shell_launch_test.c", "customize_launch_fixture.c")]
            sources += [ROOT / "apps/desktop/users.c", ROOT / "apps/desktop/users_io.c", ROOT / "apps/desktop/schedsvc.c", ROOT / "apps/systools/sched.c"]   # fx-schtasks round 2: schedsvc.c asks st_boot_identity
            sources += [ROOT / "apps/desktop/image.c", ROOT / "apps/desktop/wallpaper_io.c"]  # shell_service's workers
            sources += [ROOT / "apps/desktop/areatest_desk.c", ROOT / "apps/desktop/selftest_frames.c", ROOT / "apps/areatest/model.c"]  # atfix: the self-test's launch
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            bridge = folder / "kernel-poll.o"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections",
                            "-DCIUKI_DESKTOP_SPAWN_HOST", "-I", str(ROOT / "src/kernel/include"),
                            "-c", str(ROOT / "tests/host/proc/desktop_test.c"), "-o", str(bridge)], check=True, env=env)
            sources += [bridge, ROOT / "tests/host/proc/signal_legacy.c", ROOT / "src/kernel/lib/fmt.c"]
            sources += [ROOT / "src/kernel/probes/selector.c", ROOT / "src/kernel/lib/sha256.c"]
            compile_command = ["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-DDESK_POLL_LEDGER_TEST",
                            "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-I", str(folder / "include"), "-I", str(ROOT / "apps/desktop"),
                            "-I", str(ROOT / "src/kernel/include")]
            # Review P2: replay registration failures and successful mailbox
            # consumption with the production broker, not the weak host stub.
            broker_binary = folder / "broker-test"
            broker_sources = [ROOT / "apps/desktop" / n for n in
                              ("win32_native.c", "win32_launch.c", "win32_service.c", "win32_restart.c")]
            # Only the boundary fixture uses glibc's fopencookie. Keep GNU
            # feature macros out of production units with POSIX-only headers.
            launcher_source = ROOT / "tests/host/desktop/shell_launch_test.c"
            launcher_object = folder / "launcher.o"
            broker_object = folder / "broker-launcher.o"
            object_flags = [arg for arg in compile_command if not arg.startswith("-Wl,")]
            variants = [(launcher_object, [])]
            if not pointer_only:
                variants.append((broker_object, ["-DDESK_BROWSER_BROKER_TEST"]))
            for target, flags in variants:
                subprocess.run([*object_flags, "-D_GNU_SOURCE", *flags,
                                *CONTROL_INCLUDES,
                                "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                                "-c", str(launcher_source), "-o", str(target)], check=True, env=env)
            sources = [launcher_object if p == launcher_source else p for p in sources]
            if pointer_only or areatest_only:
                subprocess.run([*compile_command, *(str(p) for p in sources), "-o", str(binary)],
                               check=True, env=env)
                result = subprocess.run([str(binary), "--areatest-launch" if areatest_only else "--areatest-shots"], env=env,
                                        capture_output=True, text=True, timeout=60)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                if areatest_only:
                    for record in ("PASS atfix areatest launch", "PASS fx-areafix1 console programs",
                                   "PASS fx-areafix-life2 Close on exit", "PASS fx-isoclean gfxdemo:",
                                   "PASS fx-areafix display required:", "PASS fx-areafix resident Files:",
                                   "PASS fx-areafix cleanup under a user's session:"):
                        self.assertIn(record, result.stdout)
                else:
                    self.assertIn("PASS fx-u13stfiles production pointer preparation:", result.stdout)
                print(result.stdout, end="")
                return
            broker_inputs = [broker_object if p == launcher_object else p for p in sources]
            subprocess.run([*compile_command, "-DDESK_BROWSER_BROKER_TEST",
                            *CONTROL_INCLUDES,
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *(str(p) for p in broker_inputs + broker_sources), "-pthread", "-o", str(broker_binary)],
                           check=True, env=env)
            broker = subprocess.run([str(broker_binary), "--browser-reopen"],
                                    env=dict(env, CIUKI_DESK_DIAG="1"), capture_output=True, text=True)
            self.assertEqual(broker.returncode, 0, broker.stdout + broker.stderr)
            self.assertIn("PASS fx-dlreopen broker:", broker.stdout)
            print(broker.stdout, end="")
            # fx-deskstall: the same repository harness sanitizer environment
            # also exercises the production storage mailbox and restart FSM.
            storage_binary=folder/'win32-storage-test'
            storage_sources=[ROOT/'tests/host/desktop/win32_storage_test.c',ROOT/'tests/host/desktop/fake.c',
                *(ROOT/'apps/desktop'/f'{name}.c' for name in ('client','protocol','input','compositor','theme','win32_restart')),
                *SHELL_SOURCES,
                *(ROOT/'apps/libdeskui'/f'{name}.c' for name in ('icons','icon_map','iconx','fileicon'))]
            subprocess.run([*compile_command,*CONTROL_INCLUDES,
                            *(str(p) for p in storage_sources),'-pthread','-o',str(storage_binary)],check=True,env=env)
            storage=subprocess.run([str(storage_binary)],check=True,capture_output=True,text=True,env=env,timeout=30)
            self.assertIn('PASS fx-deskstall broker:',storage.stdout)
            print(storage.stdout,end='')
            subprocess.run([*compile_command, *(str(p) for p in sources), "-o", str(binary)],
                           check=True, env=env)
            subprocess.run([str(binary), "--program-icons"], check=True, env=env)
            subprocess.run([str(binary), "--power-capacity"], check=True, env=env)
            # fx-endsession: the end-of-session state machine alone (G3, the T23 rounds, fx-endsession)
            endsession = subprocess.run([str(binary), "--end-session"], env=env, capture_output=True, text=True, timeout=300)
            self.assertEqual(endsession.returncode, 0, endsession.stdout + endsession.stderr)
            for name in ("refusal:", "hidden window:", "undeliverable:", "unattended:", "unattended questions:", "attended:",
                         "AutoEndTasks:", "AutoEndTasks questions:", "HungAppTimeout:", "AutoEndTasks refusal:", "AutoEndTasks power stage:"):
                self.assertIn("PASS fx-endsession " + name, endsession.stdout)
            print(endsession.stdout, end="")
            subprocess.run([str(binary), "--native-cwd"], check=True, env=env)
            subprocess.run([str(binary), "--files-computer"], check=True, env=env)
            subprocess.run([str(binary), "--deskprops"], check=True, env=env)
            # Replay the production property button's actual sender chunks into
            # the real desktop/resident route, not a synthetic receiver payload.
            deskprops_ui = load("deskprops_ui", ROOT / "tests/host/desktop/test_deskui.py")
            properties = deskprops_ui.DeskuiTests(methodName="test_files_properties")
            properties.setUpClass()
            wire = folder / "deskprops-wire.bin"
            with patch.dict(os.environ, {"CIUKI_DESKPROPS_WIRE": str(wire)}):
                properties.test_files_properties()
            self.assertTrue(wire.is_file())
            subprocess.run([str(binary), "--deskprops-wire", str(wire)], check=True, env=env)
            subprocess.run([str(binary), "--music-midi"], check=True, env=env)
            subprocess.run([str(binary), "--mail-send"], check=True, env=env)   # fx-gap61 axr3
            subprocess.run([str(binary), "--g26c-path"], check=True, env=env)
            # fx-deskspin: the shortcut worker during the first-logon seed and a program start
            deskspin = subprocess.run([str(binary), "--deskspin"], env=env, capture_output=True, text=True, timeout=120)
            self.assertEqual(deskspin.returncode, 0, deskspin.stdout + deskspin.stderr)
            self.assertIn("PASS fx-deskspin:", deskspin.stdout)
            self.assertIn("PASS fx-restoreframe deskspin:", deskspin.stdout)   # a lease's end holds the paced scan
            print(deskspin.stdout, end="")
            # fx-picfreeze: a lost output descriptor (EBADF) and the display watchdog
            picfreeze = subprocess.run([str(binary), "--picfreeze"], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(picfreeze.returncode, 0, picfreeze.stdout + picfreeze.stderr)
            self.assertIn("PASS fx-picfreeze:", picfreeze.stdout)
            self.assertIn("present-recover error=9 display=0 output=9 action=recreated", picfreeze.stderr)
            print(picfreeze.stdout, end="")
            # fx-leasecompose: the desktop composes over a paused lease in another mode
            # (the composition surface follows the leased mode), and a kernel that refuses
            leasecompose = subprocess.run([str(binary), "--leasecompose"], env=env, capture_output=True, text=True, timeout=120)
            self.assertEqual(leasecompose.returncode, 0, leasecompose.stdout + leasecompose.stderr)
            self.assertIn("PASS fx-leasecompose:", leasecompose.stdout)
            self.assertIn("PASS fx-leasecompose refusals:", leasecompose.stdout)
            self.assertIn("[desktop] lease-compose-stall ", leasecompose.stdout)
            self.assertIn(" poll=surface-create poll_error=12", leasecompose.stdout)
            # fx-hlquit: the trial's unread counter, a larger lease, a mode change with the dialog open
            self.assertIn("PASS fx-hlquit unread display counter:", leasecompose.stdout)
            self.assertIn(" poll=read poll_error=9", leasecompose.stdout)
            self.assertIn("PASS fx-hlquit larger lease:", leasecompose.stdout)
            self.assertIn("PASS fx-hlquit mode change with a dialog open:", leasecompose.stdout)
            # fx-hlquit round 2: a temporary mode keeps the session's geometry; the revived display poll paths
            for what in ("640x480x16", "640x480x8", "1280x1024x16"):
                self.assertIn("PASS fx-hlquit temporary mode " + what, leasecompose.stdout)
            for name in ("Display Properties:", "saved boot mode:", "regenerated:", "temporary then permanent:"):
                self.assertIn("PASS fx-hlquit " + name, leasecompose.stdout)
            # every composition that ended had presented frames in the leased mode's size
            ended = [line for line in leasecompose.stderr.splitlines() if line.startswith("[desktop] lease-compose ms=")]
            self.assertEqual(len(ended), 13, leasecompose.stderr)   # five leases, three fx-hlquit cases, five fx-hlquit round 2 compositions
            for line in ended:
                self.assertNotIn(" frames=0 ", line)
                self.assertNotIn(" presents=0 ", line)
            print("\n".join(line for line in leasecompose.stdout.splitlines() if line.startswith(("PASS", "fx-leasecompose:"))))
            reopen = subprocess.run([str(binary), "--browser-reopen"], check=True,
                                    env=dict(env, CIUKI_DESK_DIAG="1"), capture_output=True, text=True)
            print(reopen.stdout, end="")
            self.assertIn("PASS filesperf3 shell-open result:", reopen.stdout)
            # The kernel adds this prefix in the guest. Use the real host
            # desktop diagnostics, not a fabricated completion record.
            records = ["[user 8] " + line for line in broker.stderr.splitlines()]
            for suite in ("beta-download", "acc-t23"):
                case = next(c for c in json.loads((ROOT / f"tests/suites/{suite}.json").read_text())["cases"]
                            if c["id"] == "beta-download-small")
                pattern = next(s["wait"] for s in case["steps"] if s["name"] == "reopen")
                matched = [line for line in records if re.search(pattern, line)]
                self.assertEqual(len(matched), 1, broker.stderr)
                for wrong in ("Files", "CiukNote", "CiukNote_-_other.txt"):
                    self.assertNotRegex(matched[0].replace("CiukNote_-_beta-small.txt", wrong), pattern)
                self.assertNotRegex(matched[0].replace("state=shown", "state=minimized"), pattern)
            # atfix: runs first, independent of the long default scenario
            areatest = subprocess.run([str(binary), "--areatest-launch"], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(areatest.returncode, 0, areatest.stdout + areatest.stderr)
            self.assertIn("PASS atfix areatest launch", areatest.stdout)
            self.assertIn("PASS fx-areafix1 console programs", areatest.stdout)
            self.assertIn("PASS fx-areafix-life2 Close on exit", areatest.stdout)
            self.assertIn("PASS fx-areafix display required:", areatest.stdout)
            self.assertIn("PASS fx-areafix resident Files:", areatest.stdout)
            self.assertIn("PASS fx-areafix cleanup under a user's session:", areatest.stdout)
            print(areatest.stdout, end="")
            opened = subprocess.run([str(binary), "--fglock-selftest-open"], env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(opened.returncode, 0, opened.stdout + opened.stderr)
            self.assertIn("PASS fx-fglock shell-open self-test:", opened.stdout)
            print(opened.stdout, end="")
            # fx-areashots: the screenshot rectangle and the Start menu levels the driver asks the desktop to show
            shots = subprocess.run([str(binary), "--areatest-shots"], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(shots.returncode, 0, shots.stdout + shots.stderr)
            self.assertIn("PASS areashots desktop", shots.stdout)
            print(shots.stdout, end="")
            # fx-q3stab round 2: the driver reads "This program is not responding" and presses its End Task
            endtask = subprocess.run([str(binary), "--areatest-endtask"], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(endtask.returncode, 0, endtask.stdout + endtask.stderr)
            self.assertIn("PASS fx-q3stab areatest end task", endtask.stdout)
            print(endtask.stdout, end="")
            subprocess.run([str(binary)], check=True, env=env)
            subprocess.run([str(binary), "--launch-input"], check=True, env=env)
            # fx-8: a 3891 ms spawn (T23 423b803a NetSurf) runs on the launcher
            # worker while the input thread keeps presenting frames and taking input.
            result = subprocess.run([str(binary), "--launch-async"], check=True, env=env, timeout=30, capture_output=True, text=True)
            self.assertIn("PASS fx-8 launch: input thread returned", result.stdout)
            self.assertIn("PASS fx-8 client LAUNCH", result.stdout)
            self.assertIn("PASS stuck DOS Box: Run starts control", result.stdout)
            self.assertIn("PASS fx-uiperf D2: the resident Files starts at session idle", result.stdout)   # fx-uiperf round 2
            print(result.stdout, end="")
            subprocess.run([str(binary), "--autoplay-startup"], check=True, env=env, timeout=20)
            subprocess.run([str(binary), "--slow-stick-folder"], check=True, env=env, timeout=20)
            subprocess.run([str(binary), "--slow-media-panel"], check=True, env=env, timeout=15)
            subprocess.run([str(binary), "--late-media"], check=True, env=env, timeout=15)
            subprocess.run([str(binary), "--media-retry"], check=True, env=env, timeout=15)
            subprocess.run([str(binary), "--media-state-change"], check=True, env=env, timeout=15)
            result = subprocess.run([str(binary), "--poll-handles"], check=True, env=env, capture_output=True, text=True)
            print(result.stdout, end="")
            for kind, fd in (("net", 20), ("mixer", 21), ("media", 22)):
                self.assertRegex(result.stdout, rf"case=handle server=desktop cycle=1 pid=2 fd={fd} stage=restored kind={kind}")

    def test_dosbox_autorun(self):
        """/Programs/dosbox COMMAND (Programs > Games): the typed key events (apps/dosbox/autorun.h)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="dosbox-autorun-", dir=parent) as temp:
            binary = Path(temp) / "autorun-test"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-I", str(ROOT / "src/kernel/include"), str(ROOT / "tests/host/desktop/dosbox_autorun_test.c"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], check=True, capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
            self.assertIn("PASS dosbox autorun", result.stdout)

    def test_dosbox_loading(self):
        # fx-4b: 20 verify wait, 21 mismatch; G3: 22 end of session; G17: 23-26 toolbar, properties
        # and session end with the toolbar; fx-23: 27-28 CREATE on its worker (PING answered, owner stop).
        # dec2: 29-30 EXIT at the prompt with Close on exit on/off.
        # 31-32 a program's return after 12 s closes it; an early return keeps "Finished - <name>".
        # fx-dosfull: 33-37 full screen at the first graphics mode, the user's Alt+Enter remembered,
        # a refusal keeps the window once and stores nothing, mode-change re-entry, busy retry.
        self.dosbox_loading_replay(range(38), True)

    def test_dosbox_shipped_fullscreen(self):
        """The shipped FULL default enters before launch and retains ownership
        across text-to-graphics; the user's Alt+Enter return is remembered."""
        self.dosbox_loading_replay((58,), False)

    def test_dosbox_stuckfire_toolbar(self):
        """fx-stuckfire: a release over the toolbar reaches the program whose press it took (70)."""
        self.dosbox_loading_replay((70,), False)

    def test_dosbox_save_quota(self):
        self.dosbox_loading_replay((18, 19), False)

    def test_dosbox_fullscreen_recovery(self):
        self.dosbox_loading_replay((45, 46, 47, 48, 49), False)

    def test_dosbox_network_shortcut(self):
        self.dosbox_loading_replay((38, 39, 40, 41), False)

    def test_dosbox_dos_mode(self):
        # 42 warning, 43 global physical prompt, 44 custom program profile:
        # all ask the desktop to restart without creating a VM or window.
        self.dosbox_loading_replay((42, 43, 44), False)

    def test_dosbox_ciukidos_drive_check(self):
        """fx-gap61 DOS-9: the area self-test's drive check (61 ok, 62 export refused)."""
        self.dosbox_loading_replay((61, 62), False)

    def test_dosbox_waited(self):
        """fx-dosfromwin: DOS_RUN's waited mode (59 Close on exit on, 60 off)."""
        self.dosbox_loading_replay((59, 60), False)

    def test_dosbox_waited_directory(self):
        """fx-instexit: a waited program whose working directory the guest did not enter ends the caller's
        wait with ENOTDIR (63 Close on exit on, 64 off) and one that enters it a moment late still runs (65)."""
        self.dosbox_loading_replay((63, 64, 65), False)

    def test_dosbox_parameters_prompt(self):
        """fx-openwith round 3: the "?" prompt of a program set to MS-DOS mode (66 OK, 67 Escape) and of a waited program (68); round 4: the CiukiDOS-mode suggestion is answered over the VM (69)."""
        self.dosbox_loading_replay((66, 67, 68, 69), False)

    def test_dos_launch_descriptors(self):
        """fx-instexit: the handed DOS_PIPE/DOS_RUN descriptors are made inheritable for the DOS Box's spawn mapping."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="launch-fds-", dir=parent) as temp:
            binary = Path(temp) / "launch-fds-test"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            str(ROOT / "tests/host/desktop/launch_fds_test.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS fx-instexit launch descriptors:", result.stdout)

    def test_dosbox_restart_launch_fields(self):
        for scenario in range(50, 58):
            with self.subTest(scenario=scenario):
                self.dosbox_loading_replay((scenario,), False)

    def dosbox_loading_replay(self, scenarios, event_cases):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="dosbox-loading-", dir=parent) as temp:
            folder = Path(temp)
            inc = folder / "include/ciuki"
            inc.mkdir(parents=True)
            for name in ("dosvm.h", "channel.h", "surface.h", "font.h"):
                shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / name, inc / name)
            shutil.copy2(ROOT / "apps/desktop/protocol.h", inc / "desktop.h")
            binary = folder / "loading-test"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            '-DDOSBOX_SETTINGS_DIR="'+str(folder/"prefs")+'"', '-DDOSBOX_PIF_ROOT="'+str(folder/"c")+'"', "-I", str(folder / "include"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/dosbox_loading_test.c"), str(ROOT / "apps/desktop/protocol.c"),
                            "-o", str(binary)], check=True)
            for scenario in scenarios:
                result = subprocess.run([str(binary), str(scenario)], capture_output=True, text=True,
                                        timeout=30, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
                self.assertEqual(result.returncode, 0, f"scenario {scenario}: {result.stderr}")
                if scenario in (59, 60):
                    self.assertIn("PASS fx-dosfromwin waited scenario=%d " % scenario, result.stdout)
                    continue
                if scenario in (63, 64, 65):
                    # fx-instexit: a waited program whose working directory the guest did not enter.
                    self.assertIn("PASS fx-instexit waited scenario=%d " % scenario, result.stdout)
                    record = "dosbox: working directory not entered vm=1 generation=9 want=D:\\DOOM got=D:\\ error=0"
                    self.assertEqual(result.stderr.count(record), 0 if scenario == 65 else 1, result.stderr)
                    if scenario != 65:
                        self.assertIn("dosbox: pipe ended status=-%d" % errno.ENOTDIR, result.stderr)
                    continue
                if scenario == 69:
                    self.assertIn("PASS fx-openwith round 4 suggestion scenario=69 ", result.stdout)
                    continue
                if scenario in (66, 67, 68):
                    self.assertIn("PASS fx-openwith round 3 \"?\" scenario=%d " % scenario, result.stdout)
                    continue
                if 50 <= scenario <= 57:
                    self.assertIn("PASS fx-bc restart scenario=%d " % scenario, result.stdout)
                    continue
                if scenario in (61, 62):
                    self.assertIn("PASS fx-gap61 CiukiDOS drive check scenario=%d " % scenario, result.stdout)
                    continue
                if 33 <= scenario <= 37: self.assertIn("PASS fx-dosfull scenario=%d " % scenario, result.stdout)
                if scenario == 70: self.assertIn("PASS fx-stuckfire scenario=70 ", result.stdout)
                if 45 <= scenario <= 49: self.assertIn("PASS fx-fsframe scenario=%d " % scenario, result.stdout)
                expected = ("PASS fx-dosmode scenario=%d " % scenario if 42 <= scenario <= 44 else
                            "PASS G17 DOS program lifecycle" if 23 <= scenario <= 26 else
                            "PASS fx-23 slow CREATE" if scenario == 27 else
                            "PASS fx-23 close during CREATE" if scenario == 28 else "PASS dosbox loading replay")
                self.assertIn(expected, result.stdout, f"scenario {scenario}")
                if scenario in (31, 32):
                    record = "dosbox: program returned vm=1 generation=9 early=%d" % (scenario == 32)
                    self.assertEqual(result.stderr.count(record), 1, result.stderr)
                if scenario==0: print(result.stdout.strip())
            for events in ((1, 2) if event_cases else ()):
                for scenario in (0, 1, 3, 5, 8):
                    result = subprocess.run([str(binary), str(scenario), str(events)], capture_output=True, text=True,
                                            timeout=30, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
                    self.assertEqual(result.returncode, 0, f"scenario {scenario}, events {events}: {result.stderr}")
                    self.assertIn("PASS no-VIDEO events", result.stdout)

    def test_tango_icon_provenance(self):
        c = load("shell_icon_test", ROOT / "apps/desktop/convert_icons.py")
        record = c.check()
        self.assertEqual(set(record["icons"]), set(c.MEMBERS))
        self.assertEqual(record["archive_sha256"], c.ARCHIVE_SHA)

    def test_power_policy_model(self):
        """G11: Windows 98 power schemes, persistence, meter, alarms and the broadcast rule (power_policy_test.c)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="power-policy-", dir=parent) as temp:
            out = Path(temp) / "power-policy-test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/power_policy_test.c"), str(ROOT / "apps/desktop/power_policy.c"),
                            "-o", str(out)], check=True, env=dict(os.environ, TMPDIR=temp))
            result = subprocess.run([str(out)], capture_output=True, text=True, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS power policy: PBT_APMPOWERSTATUSCHANGE", result.stdout)
            self.assertIn("PASS fx-sshfix round 3 machine hibernation", result.stdout)

    def test_native_production_model(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-", dir=parent) as temp:
            # This sandbox runs under ptrace, which LeakSanitizer cannot inspect.
            # ASan/UBSan stay enabled; fake live-fd/map counters check lifetimes.
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            out = Path(temp) / "desktop-test"
            sources = [ROOT / "apps/desktop" / n for n in
                       ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "desktop_test.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            subprocess.run(["cc", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(s) for s in sources), "-o", str(out)], check=True, env=env)
            subprocess.run([str(out)], check=True, env=env)

    def test_icon_typeahead_run(self):
        """fx-uninst32: desktop icon type-ahead on the production shell: a run of letters keeps the focused
        icon while it matches (two icons sharing a prefix), one repeated letter cycles."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-typeahead-", dir=parent) as temp:
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0", DESKTOP_TEST_ONLY="typeahead")
            out = Path(temp) / "desktop-test"
            sources = [ROOT / "apps/desktop" / n for n in
                       ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "desktop_test.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            subprocess.run(["cc", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(s) for s in sources), "-o", str(out)], check=True, env=env)
            result = subprocess.run([str(out)], capture_output=True, text=True, env=env, timeout=600)
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-uninst32 desktop type-ahead", result.stdout)

    def test_resize_window_manager(self):
        """fx-resize round 2: the window manager's resize model alone (desktop_test.c test_resize): the whole status
        grip sizes the window, a maximised proposal under backpressure stays a proposal (review F1, scenarios A and
        B), and maximising a window that already fills the work area still reports the state (F6)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-resize-", dir=parent) as temp:
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0", DESKTOP_TEST_ONLY="resize")
            out = Path(temp) / "desktop-test"
            sources = [ROOT / "apps/desktop" / n for n in
                       ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "desktop_test.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            subprocess.run(["cc", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(s) for s in sources), "-o", str(out)], check=True, env=env)
            result = subprocess.run([str(out)], capture_output=True, text=True, env=env, timeout=600)
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("maximised proposals under backpressure, maximise of a filled frame", result.stdout)

    def test_powerdisp_shell(self):
        """fx-powerdisp: battery gauge, flyout, brightness slider, OSD, per-source brightness and the
        scheme's monitor timer on the production shell, both themes, 800x600 and 1024x768, English and
        Italian (compiled catalogs). POWERDISP_FRAMES=<dir> keeps the frames as PPM."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="powerdisp-", dir=parent) as temp:
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0", DESKTOP_TEST_ONLY="power",
                       CIUKI_LOCALE_DIR=str(Path(temp) / "locale"))
            subprocess.run([sys.executable, str(ROOT / "scripts/l10n.py"), "compile", "--out", str(Path(temp) / "locale")],
                           check=True, env=env, capture_output=True)
            out = Path(temp) / "desktop-test"
            sources = [ROOT / "apps/desktop" / n for n in
                       ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "desktop_test.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            subprocess.run(["cc", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(s) for s in sources), "-o", str(out)], check=True, env=env)
            result = subprocess.run([str(out)], capture_output=True, text=True, env=env, timeout=600)
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-powerdisp shell", result.stdout)
            self.assertIn("(8 cases)", result.stdout)
            self.assertIn("PASS fx-powerdisp DPMS", result.stdout)
            self.assertIn("PASS fx-sshfix round 3 desktop forced sleep and machine settings", result.stdout)

    def test_rclick_input_path(self):
        """fx-rclick: right/middle/wheel through desk_input on the production shell (background, icon at
        release, top bar, taskbar, window content), linked with the session-end card (session_screen.c and
        LOGON_UI's ui.c/frame.c) exactly as the desktop binary links them."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="rclick-", dir=parent) as temp:
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0", DESKTOP_TEST_ONLY="rclick")
            flags = ["-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra",
                     "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
            card = []
            for source in ("apps/libdeskui/keymap.c", "apps/libdeskui/screen.c", "apps/logon/logon_proto.c",
                           "apps/desktop/session_screen.c", "apps/desktop/session_compose.c",
                           "apps/logon/ui.c", "apps/logon/frame.c"):
                obj = Path(temp) / (Path(source).stem + "-card.o")
                subprocess.run(["cc", *flags, "-I", str(ROOT / "apps/logon"), "-I", str(ROOT / "apps/accounts"),
                                "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "sdk/private"),
                                "-idirafter" + str(ROOT / "src/kernel/include"), "-c", str(ROOT / source),
                                "-o", str(obj)], check=True, env=env, capture_output=True)
                card.append(obj)
            out = Path(temp) / "desktop-test"
            sources = [ROOT / "apps/desktop" / n for n in
                       ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c")] + SHELL_SOURCES
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "desktop_test.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            subprocess.run(["cc", *flags, "-Werror", "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(s) for s in sources), *(str(o) for o in card), "-o", str(out)], check=True, env=env)
            result = subprocess.run([str(out)], capture_output=True, text=True, env=env, timeout=600)
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-rclick", result.stdout)

    def test_approved_portrait_determinism(self):
        c = load("desktop_conversion_test", ROOT / "apps/desktop/convert_portrait.py")
        source = ROOT / "assets/brand/ciuki-logo.png"
        before = hashlib.sha256(source.read_bytes()).hexdigest()
        a, b = c.convert(source), c.convert(source)
        self.assertEqual(a, b)
        self.assertEqual(len(a), 256*256*4)
        self.assertEqual(hashlib.sha256(a).hexdigest(), c.ARRAY_SHA256)
        self.assertEqual(hashlib.sha256(source.read_bytes()).hexdigest(), before)
        self.assertEqual(a[:4], bytes((0x64,0x55,0x37,0)))
        self.assertTrue(all(a[i] == 0 for i in range(3, len(a), 4)))
        damaged = bytearray(source.read_bytes()); damaged[16] ^= 1
        with patch.object(Path, "read_bytes", return_value=bytes(damaged)):
            with self.assertRaisesRegex(ValueError, "source SHA-256"):
                c.convert(source)
        with self.assertRaisesRegex(ValueError, "PNG CRC"):
            c.decode(bytes(damaged))
        print("PASS portrait: pinned source/array SHA-256, repeat determinism, XRGB bytes, corrupt rejection")

    def test_build_provenance_and_payloads(self):
        build = load("desktop_provenance_test", ROOT / "apps/desktop/build_desktop.py")
        if not (build.OUT / "manifest.json").is_file():
            self.skipTest("run python3 apps/desktop/build_desktop.py first")
        m = build.validate_payloads()
        self.assertEqual(set(m["files"]), {"desktop", "shell-launch", "demo", "gfxdemo", "dosbox", "files", "diskmaint", "tasks", "ciuknote", "ciukide", "control", "terminal", "regedit", "diskmgmt", "libdeskui.a",
                                           "sectest", "netshare", "ciuki-update", "cmd",  # cmd: fx-sshcmd console command prompt in C:\WINDOWS\COMMAND (the SSH session shell);
                                        # ciuki-update: fx-ota, in C:\WINDOWS\COMMAND; peer server and graphical workgroup browser; U6-4: retained in the image; hidden from Start and Add/Remove Programs.
                                           "ciuki-portrait.xrgb",  # f3-02 /Programs/dosbox; desktop shell /Programs/control
                                           "tango.cis", "TANGO.TXT", "AUTHORS.TXT", "CREDITS.TXT",  # Tango store
                                           "briefcase", "calc", "charmap", "clock", "help", "hwreport", "mixer", "mplayer", "music", "paint", "viewer", "mines", "solitaire", "freecell", "hearts", "serial", "dcc", "clipbrd", "logview", "printers", "printspool", "quickview", "msconfig", "recorder", "resmeter", "schedtask", "scandisk", "sysinfo", "sysmon", "wordpad",
                                           "mail", "telnet", "welcome", "update",
                                           "areatest",  # areatest: the area self-test driver (fx-areatest); legacy-recovery accessories, the f9-07 Hardware Report, system tools and games
                                           "fatresz"} | set(build.ICON_FILES))  # fatresz: fx-isoresize (9213a391d), FAT resize and move as the separate GPL-3 program /System/fatresz
        self.assertEqual(m["icons"]["store_sha256"], m["files"]["tango.cis"])
        expected = build.inputs()
        self.assertTrue(build.current_build(expected))
        expected["cflags"] = []
        self.assertFalse(build.current_build(expected))
        image = load("desktop_image_test", ROOT / "scripts/build_image.py")
        sources, directories, metadata = image.desktop_payloads()
        licenses = image.desktop_license_payloads()
        accessories = {f"/Programs/{n}" for n in ("calc", "charmap", "clipbrd", "clock", "help", "mixer", "viewer")}
        expected_paths = {"/System/Win32/shell-launch", "/Programs/desktop", "/System/tests/demo", "/System/tests/gfxdemo", "/Programs/dosbox", "/Programs/files", "/Programs/tasks",
                                        "/Programs/terminal", "/Programs/ciuknote", "/Programs/ciukide", "/Programs/control", "/Programs/regedit", "/Programs/diskmgmt", "/Programs/paint", "/Programs/calc", "/Programs/charmap", "/Programs/clock", "/Programs/help", "/Programs/mixer", "/Programs/viewer", "/Programs/mplayer", "/Programs/music", "/Programs/mines", "/Programs/solitaire", "/Programs/freecell", "/Programs/hearts", "/Programs/serial", "/Programs/dcc", "/Programs/hwreport", "/Programs/clipbrd", "/Programs/logview", "/Programs/printers", "/System/printspool", "/Programs/msconfig", "/Programs/recorder", "/Programs/resmeter", "/Programs/scandisk", "/Programs/schedtask", "/Programs/sysinfo", "/Programs/sysmon", "/Programs/wordpad",
                                        "/Programs/mail", "/Programs/telnet",  # fx-bc-net7
                                        "/Programs/welcome", "/Programs/update",  # fx-bc-ux1: Welcome to CiukiOS and CiukiOS Update (catalog.h)
                                        "/System/tests/sectest",  # U6-4: retained runtime probe, hidden from the menus.
                                        "/WINDOWS/COMMAND/ciuki-update",  # fx-ota: the CiukiOS Update command, off the Start menu.
                                        "/WINDOWS/COMMAND/cmd",  # fx-sshcmd: the console command prompt the SSH session runs.
                                        "/Programs/diskmaint",  # fx-bc: unattended Maintenance Wizard worker.
                                        "/Programs/briefcase",
                                        "/Programs/quickview",  # FM-32: opened from a file's Quick View command, hidden from the menus.
                                        "/Programs/netshare",  # fx-bc-nw1/nw2: Network Neighborhood and Sharing (catalog.h).
                                        "/Programs/areatest",  # fx-areatest: the area self-test driver.
                                        "/System/fatresz",  # fx-isoresize (9213a391d): FAT resize and move, a separate GPL-3 program.
                                        "/system/settings/desktop.cfg",  # machine desktop defaults (config/desktop-defaults.cfg)
                                        "/system/assets/ciuki-portrait.xrgb",
                                        *licenses, "/system/fonts/LICENSES.TXT",
                                        *image.font_payloads()[0],
                                        *image.radeon_firmware_payloads(),  # desktop_payloads adds the Radeon CP firmware (D-F5)
                                        *image.account_picture_payloads()[0],  # fx-acctpics: account picture catalogue + notices
                                        *(f"/system/fonts/{p.name}" for p in (ROOT / "assets/fonts/native").glob("*.CFN") if p.name != "INCONLAT.CFN"),  # INCONLAT: the kernel console range, not a desktop face
                                        *(f"/system/icons/{name}" for name in build.ICON_FILES),
                                        "/system/icons/TANGO.TXT", "/system/icons/AUTHORS.TXT", "/system/icons/CREDITS.TXT",
                                        "/system/wallpapers/Ciuk1.png", "/system/wallpapers/Ciuk2.png", "/system/wallpapers/Ciuk3.png",
                                        "/System/hwids/pci-ids.json", "/System/hwids/usb-ids.json",
                                        "/system/sounds/scheme.cfg", "/system/cursors/hourglass.ani", "/system/cursors/working.ani",
                                        *(f"/System/cache/wallpaper/{n}" for n in metadata["wallpaper_cache"]["files"]),
                                        *(f"/System/cache/wallpaper/thumbnails/{n}" for n in metadata["wallpaper_thumbnails"]["files"]),
                                        *(f"/system/sounds/{n}" for n in metadata["sounds"]["files"] if n != "scheme.cfg"),
                                        *build.module("image_emoji_assets", ROOT / "scripts/build_emoji.py").payloads()}  # fx-emoji: colour emoji atlases and Twemoji/CLDR notices
        self.assertEqual(set(sources), expected_paths)
        self.assertTrue({"/Programs", "/System", "/System/Win32", "/System/cache", "/System/cache/wallpaper", "/system/assets", "/system/icons", "/system/settings", "/system/wallpapers", "/Documents/Music", "/Documents/Pictures"} <= directories)
        self.assertEqual(metadata["portrait"]["array_sha256"], m["files"]["ciuki-portrait.xrgb"])
        self.assertEqual(metadata["icons"]["store_sha256"], m["files"]["tango.cis"])
        records = image.payload_records(sources)
        self.assertEqual(len(records), len(expected_paths))
        self.assertEqual({r["path"] for r in records}, expected_paths)
        for r in records:
            if r["path"] in licenses:
                self.assertEqual(r["sha256"], hashlib.sha256(licenses[r["path"]].read_bytes()).hexdigest())
            elif r["path"].startswith("/System/fonts/"):
                self.assertEqual(r["sha256"], metadata["fonts"]["files"][r["path"]])
            elif r["path"].startswith("/system/fonts/"):
                source = str(sources[r["path"]].relative_to(ROOT))
                self.assertEqual(r["sha256"], m["inputs"]["sources"][source])
            elif r["path"].startswith("/system/sounds/"):
                self.assertEqual(r["sha256"], metadata["sounds"]["files"][Path(r["path"]).name])
            elif r["path"].startswith("/System/hwids/"):
                # f2-43: hardware id tables generated into assets/hwids, byte-identical.
                self.assertEqual(r["sha256"], hashlib.sha256((ROOT / "assets/hwids" / Path(r["path"]).name).read_bytes()).hexdigest())
            elif r["path"].startswith("/System/firmware/"):
                self.assertEqual(r["sha256"], hashlib.sha256(sources[r["path"]].read_bytes()).hexdigest())
            elif r["path"].startswith("/system/cursors/"):
                self.assertEqual(r["sha256"], hashlib.sha256((ROOT / "assets/cursors" / Path(r["path"]).name).read_bytes()).hexdigest())
            elif r["path"].startswith("/system/wallpapers/"):
                # The owner's adaptive Ciuki scenes, byte-identical to the assets (misc/ciukios_bg/adaptive hashes).
                self.assertEqual(r["sha256"], hashlib.sha256((ROOT / "assets/wallpapers/ciuki" / Path(r["path"]).name).read_bytes()).hexdigest())
            elif r["path"].startswith("/System/cache/wallpaper/thumbnails/"):
                self.assertEqual(r["sha256"], metadata["wallpaper_thumbnails"]["files"][Path(r["path"]).name]["sha256"])
            elif r["path"].startswith("/System/cache/wallpaper/"):
                self.assertEqual(r["sha256"], metadata["wallpaper_cache"]["files"][Path(r["path"]).name]["sha256"])
            elif Path(r["path"]).name in m["files"]:
                self.assertEqual(r["sha256"], m["files"][Path(r["path"]).name])   # a desktop build output
            else:
                # Copied assets (account pictures, emoji atlases and notices, desktop defaults):
                # byte-identical to the source file the image builder names.
                self.assertEqual(r["sha256"], hashlib.sha256(Path(sources[r["path"]]).read_bytes()).hexdigest())
        # Private wallpapers (third_party/win_bg, local only) never enter the image.
        self.assertFalse(any("win_bg" in str(v) or Path(k).suffix.lower() == ".bmp" for k, v in sources.items()))
        print("PASS desktop/demo/Files ELF, SDK/source/output provenance, payload size/SHA-256 inventory")

    @unittest.skipUnless(all(shutil.which(t) for t in ("mkfs.fat", "mcopy", "mmd", "mdir")),
                         "requires mtools and mkfs.fat")
    def test_actual_desktop_payload_fat_readback(self):
        image = load("desktop_fat_test", ROOT / "scripts/build_image.py")
        if not (image.DESKTOP / "manifest.json").is_file():
            self.skipTest("build desktop first")
        sources, directories, _ = image.desktop_payloads()
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-fat-", dir=parent) as temp:
            env = dict(os.environ, TMPDIR=temp)
            volume = Path(temp) / "fixture.fat"
            with volume.open("wb") as f:
                f.truncate(payload_fixture_bytes(sources, directories))
            subprocess.run(["mkfs.fat", str(volume)], check=True, env=env, stdout=subprocess.DEVNULL)
            image.populate_payloads(volume, sources, directories)
            with patch.object(image, "PART_LBA", 0):
                image.check_payloads(volume, image.payload_records(sources), directories)
        print("PASS real FAT read-back: desktop, demo, Files, portrait sizes/SHA-256")

    @unittest.skipUnless(all(shutil.which(t) for t in ("mkfs.fat", "mcopy", "mmd", "mdir")),
                         "requires mtools and mkfs.fat")
    def test_payload_fixture_growth_and_license_readback(self):
        # Exercise capacity growth independently of canonical SDK/ELF build
        # prerequisites, using real licence files and a payload larger than
        # the entire former fixture. The production copier/checker read all.
        image = load("desktop_fixture_growth", ROOT / "scripts/build_image.py")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-growth-", dir=parent) as temp:
            folder = Path(temp)
            payload = folder / "grown.bin"
            with payload.open("wb") as stream:
                stream.write(b"grown payload start")
                stream.seek(64 * 1024 * 1024 + 123)
                stream.write(b"grown payload end")
            # Generate the same real notices as the SDK, without requiring an
            # installed target SDK for this independent FAT copier fixture.
            notices = folder / "sdk" / "licenses"
            load("fixture_freetype", ROOT / "sdk/freetype/build.py").notices(notices)
            load("fixture_tinygl", ROOT / "sdk/libgl/build.py").notices(notices)
            # fx-mail round 3 added a generated Unicode notice. Generate the
            # actual notice from the pinned archive without a target build.
            desktop = folder / "desktop"
            load("fixture_mail_parserutils", ROOT / "apps/mail/parserutils.py").tables(desktop / "temp/mail-parserutils")
            with patch.object(image, "SDK", notices.parent), patch.object(image, "DESKTOP", desktop):
                sources = image.desktop_license_payloads()
            self.assertEqual(sum(p.startswith("/system/licenses/lwip-") for p in sources), 3)
            sources["/Programs/grown.bin"] = payload
            directories = {"/Programs", "/System", "/system/licenses"}
            # Licence payloads also stage firmware (r128 CCE, Matrox WARP) under
            # their own folders: create every parent the copier needs.
            directories |= {str(Path(p).parent) for p in sources if str(Path(p).parent) != "/"}
            size = payload_fixture_bytes(sources, directories)
            self.assertGreater(size, sum(p.stat().st_size for p in sources.values()))
            self.assertEqual(size % (1024 * 1024), 0)
            self.assertEqual(payload_fixture_bytes({}, set()), 64 * 1024 * 1024)
            volume = folder / "fixture.fat"
            with volume.open("wb") as stream:
                stream.truncate(size)
            subprocess.run(["mkfs.fat", str(volume)], check=True, stdout=subprocess.DEVNULL,
                           env=dict(os.environ, TMPDIR=temp))
            image.populate_payloads(volume, sources, directories)
            with patch.object(image, "PART_LBA", 0):
                image.check_payloads(volume, image.payload_records(sources), directories)
        print("PASS growing FAT fixture: >64 MiB payload and all desktop licences read back by size/SHA-256")

    def test_stale_output_rejected(self):
        build = load("desktop_stale_test", ROOT / "apps/desktop/build_desktop.py")
        if not (build.OUT / "manifest.json").is_file():
            self.skipTest("build desktop first")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="desktop-stale-", dir=parent) as temp:
            dest = Path(temp)
            for name in ("manifest.json", *sorted(build.OUTPUTS)):
                shutil.copy2(build.OUT / name, dest / name)
            with patch.object(build, "OUT", dest):
                self.assertTrue(build.current_build(build.inputs()))
                (dest / "ciuki-portrait.xrgb").write_bytes(b"wrong portrait")
                with self.assertRaisesRegex(ValueError, "stale desktop"):
                    build.validate_payloads()
        print("PASS stale/tampered portrait rejected before image payload acceptance")


class AppCaseReplayTests(unittest.TestCase):
    """files-qemu-t23, tasks-qemu-t23 and ciuknote-qemu-t23 replayed on the host: their exact QMP batches,
    through a model of QEMU's PS/2 devices and the kernel's i8042 decoder, into the production desktop (gate
    mode, the probe's interaction stage, scenario keys and launches) and the production Files, CiukNote,
    Task Manager and demo with libdeskui at the 1024x768 geometry of the QEMU profiles. See app_replay.c
    for what the virtual kernel models and what it does not."""
    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="desktop-replay-", dir=parent)
        folder = Path(cls.temp.name)
        cls.env = dict(os.environ, TMPDIR=str(folder), ASAN_OPTIONS="detect_leaks=0")
        include = folder / "include/ciuki"
        include.mkdir(parents=True)
        for name in ("channel.h", "surface.h", "spawn.h", "proc.h", "audio.h", "net.h", "media.h", "power.h", "display.h", "registry.h", "audio_preference.h", "fileinfo.h", "dosvm.h"):
            shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / name, include / name)
        # Host stand-ins: CU_PTR keeps the whole pointer, the report call takes it (desktop_gate_test.c does the same).
        (include / "runtime.h").write_text("/* app replay */\n#include <ciuki/abi.h>\n#include <stdint.h>\n"
                                           "#define CU_PTR(p) ((uintptr_t)(p))\n"
                                           "static inline int ciuki_error(uint32_t r) { return r >= (uint32_t)-4095 ? -(int32_t)r : 0; }\n")
        (include / "raw.h").write_text("/* app replay */\n#include <stdint.h>\n"
                                       "uint32_t ciuki_raw_probe_report(uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);\n")
        common = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined",
                  "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                  "-I", str(folder / "include"), "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "apps/libdeskui"),
                  "-I", str(ROOT / "apps/tasks"), "-I", str(ROOT / "src/kernel/include")]
        host = ROOT / "tests/host/desktop"
        icons = load("replay_icon_assets", host / "icon_assets.py")   # the guest's /system/icons store
        os_calls = ["-D_DEFAULT_SOURCE", "-include", str(host / "replay_os.h")]   # the replay's virtual kernel
        posix = ["-D_POSIX_C_SOURCE=200809L"]
        ft = load("replay_freetype", ROOT / "sdk/freetype/build.py")
        font_flags = [*posix, *ft.includes(), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include")]
        units = [("replay_desktop", os_calls, host / "replay_desktop.c"),
                 *((f"desktop_{n}", [], ROOT / f"apps/desktop/{n}.c") for n in ("client", "protocol", "input", "compositor", "theme",
                                                                                  "shell", "autoplay", "autoplay_content", "sounds", "clipboard", "settings", "power_policy", "settings_io", "wallpaper", "wallpaper_io", "keymap", "image", "folder")),
                 *((f"deskui_{n}", posix, ROOT / f"apps/libdeskui/{n}.c") for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea")),
                 *((f"deskui_{n}", posix + icons.defines(), ROOT / f"apps/libdeskui/{n}.c") for n in ("icons", "icon_map", "iconx", "fileicon")),
                 ("deskui_client", os_calls, ROOT / "apps/libdeskui/client.c"),
                 ("deskui_recent", os_calls, ROOT / "apps/libdeskui/recent.c"),   # CiukNote's recent list (off in --test runs)
                 *((f"deskui_{n}", posix, ROOT / f"apps/libdeskui/{n}.c") for n in ("clipboard", "clipfile", "clipstore")),   # the shared clipboard (G5)
                 *((f"libprint_{n}", posix, ROOT / f"apps/libprint/{n}.c") for n in ("dialog", "print", "render")),   # Page Setup and Print (G31) for CiukNote
                 ("files_main", os_calls + ["-Dmain=files_main"], ROOT / "apps/files/files.c"),
                 ("files_people", posix, ROOT / "apps/files/people.c"),
                 ("files_app", posix + ["-include", str(host / "replay_files_worker.h")], ROOT / "apps/files/app.c"), ("files_model", posix, ROOT / "apps/files/model.c"),
                 ("files_backup", posix, ROOT / "apps/files/backup.c"),
                 # fx-xf6: Files opens ZIP folders through apps/files/zip.c on the SDK's libzip (sdk/build_sdk.py compiles it
                 # with -DUSE_FILE32API, as test_deskui's files-zip harness does); fx-redsui: the replay links them too.
                 ("files_zip", [*posix, "-DUSE_FILE32API"], ROOT / "apps/files/zip.c"),
                 *((f"libzip_{p.stem}", [*posix, "-DUSE_FILE32API"], p) for p in sorted((ROOT / "sdk/libzip").glob("*.c"))),
                 ("files_transfer", posix + ["-include", str(host / "replay_files_worker.h")], ROOT / "apps/files/transfer.c"),
                 ("note_main", os_calls + ["-Dmain=ciuknote_main"], ROOT / "apps/ciuknote/main.c"),
                 ("note_app", posix, ROOT / "apps/ciuknote/app.c"), ("note_doc", posix, ROOT / "apps/ciuknote/doc.c"),
                 ("note_fonts", font_flags, ROOT / "apps/ciuknote/fonts.c"),
                 ("font", font_flags, ROOT / "sdk/libfont/font.c"),
                 ("text_ttf", font_flags, ROOT / "apps/libdeskui/text_ttf.c"),
                 ("tasks_main", os_calls + ["-Dmain=tasks_main"], ROOT / "apps/tasks/tasks.c"),
                 ("tasks_model", posix, ROOT / "apps/tasks/model.c"), ("tasks_view", posix, ROOT / "apps/tasks/view.c"),
                 ("demo", os_calls + ["-Dmain=demo_main"], ROOT / "apps/demo/demo.c"),
                 ("survivor_demo", os_calls + ["-Dmain=survivor_demo_main"], ROOT / "apps/demo/demo.c"),
                 ("fake_vfs", posix, host / "fake_vfs.c"),
                 ("harness", ["-D_DEFAULT_SOURCE"], host / "app_replay.c"),
                 ("users", posix, ROOT / "apps/desktop/users.c"),
                 ("users_io", posix, ROOT / "apps/desktop/users_io.c"),
                 ("sha256", posix, ROOT / "src/kernel/lib/sha256.c")]
        def compile_unit(unit):
            name, flags, source = unit
            target = folder / f"{name}.o"
            subprocess.run([*common, *flags, "-c", str(source), "-o", str(target)], check=True, env=cls.env)
            return target
        with concurrent.futures.ThreadPoolExecutor(max_workers=1) as pool:
            objects = list(pool.map(compile_unit, units))
        cls.binary = folder / "app_replay"
        subprocess.run(["clang", "-fsanitize=address,undefined", "-pthread", *map(str, objects), str(ft.host()), "-o", str(cls.binary)],
                       check=True, env=cls.env)
        cls.suite = json.loads((ROOT / "tests/suites/f2-desktop.json").read_text())
        cls.suite["cases"] += json.loads((ROOT / "tests/suites/f1-usb.json").read_text())["cases"]
        # The image's /Programs, as the desktop scans it (the menu lists it without the desktop itself).
        cls.programs = sorted({"demo", "gfxdemo", "libc_smoke", "sectest"} | set(re.findall(r'"/Programs/([A-Za-z0-9_.-]+)"', (ROOT / "scripts/build_image.py").read_text())))

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def replay(self, case_id, kind, model, args=None):
        case = next(c for c in self.suite["cases"] if c["id"] == case_id)
        lines = []
        for batch in case["actions"][0]["batches"]:
            lines.append(f"B {batch['pause_ms']}")
            for event in batch["events"]:
                data = event["data"]
                if event["type"] == "key": lines.append(f"K {QCODES[data['key']['data']]} {int(data['down'])}")
                elif event["type"] == "rel": lines.append(f"R {0 if data['axis'] == 'x' else 1} {data['value']}")
                # usb-wheel-uhci: the harness has no wheel model; its pulses (before the
                # Start path) keep only their batch pause here.
                elif event["type"] == "btn" and data["button"].startswith("wheel-"): continue
                elif event["type"] == "btn": lines.append(f"M {('left', 'right', 'middle').index(data['button']) + 1} {int(data['down'])}")
                else: self.fail(event)
        script = Path(self.temp.name) / f"{case_id}.script"
        script.write_text("\n".join(lines) + "\n")
        result = subprocess.run([str(self.binary), "--script", str(script), "--case", kind, "--bin", ",".join(self.programs),
                                 "--limit-s", "200", *(["--trace"] if kind == "files" else []),
                                 *(args if args is not None else SHELL_MODELS[model])],
                                # The app threads share the harness locale. Files opts into
                                # it with setlocale(), so keep machine-readable timings in C.
                                capture_output=True, text=True, env={**self.env, "LC_ALL": "C"}, timeout=300)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        # fx-deskgreen: the virtual kernel must serve every call the toolkit makes for its owned
        # windows (F_DUPFD_CLOEXEC since fx-tgtray3); a refused call puts menus, tips and dialogs
        # back inside the window and the case no longer replays the guest's behaviour.
        for line in (result.stdout + result.stderr).splitlines():
            self.assertNotRegex(line, r"\[deskui\] .*window failed:", case_id)
        out = {"checkpoints": [], "system": [], "text": result.stdout}
        for line in result.stdout.splitlines():
            head, _, rest = line.partition(" ")
            if head == "CHECKPOINT_AT": out["checkpoints"].append((int(rest.split()[0]), float(rest.split()[1])))
            elif head == "SYSTEM": out["system"].append(rest)
            elif head == "FILE": out["file"] = rest.split()
            elif head in ("PROBE", "GATE", "PS2", "USB", "TIMING", "RESULT", "DESKTOP", "PRESENTS"):
                out[head] = dict(kv.split("=", 1) for kv in re.findall(r'(\w+=(?:"[^"]*"|\S+))', rest))
        print(f"REPLAY {case_id} {model}: " + " | ".join(l for l in result.stdout.splitlines()
                                                         if l.startswith(("PROBE", "GATE", "PS2", "TIMING", "CHECKPOINT_AT"))))
        return case, out

    def check(self, case_id, kind, checkpoints, window, models=REPLAY_MODELS):
        for model, args in models.items():
            with self.subTest(model=model):
                case, out = self.replay(case_id, kind, model, args)
                self.assertEqual(out["RESULT"]["success"], "1", out["text"][-3000:])
                # Every checkpoint, in order, each reported once (the probe's checkpoint_order rule).
                self.assertEqual([n for n, _ in out["checkpoints"]], list(range(1, checkpoints + 1)))
                self.assertEqual(int(out["PROBE"]["checkpoint"]), checkpoints)
                after = next(p for p in case["expected"]["predicates"] if p["where"].get("stage") == "after")
                self.assertEqual(int(out["PROBE"]["keys"]), after["fields"]["keys"]["eq"])
                gate = {k: int(v) for k, v in out["GATE"].items()}
                self.assertGreaterEqual(gate["keys"], 2)
                self.assertGreaterEqual(gate["buttons"], 2)
                self.assertGreaterEqual(gate["motion"], 1)
                # Nothing the QEMU PS/2 queues would drop or carry into a later batch.
                self.assertEqual(out["PS2"]["dropped_bytes"], "0")
                self.assertEqual(out["PS2"]["leftover_batches"], "0")
                timing = out["TIMING"]
                self.assertEqual(timing["batches"].split("/")[0], timing["batches"].split("/")[1])
                # The probe ENDs 3 s after its interaction record: the runner must have sent every batch by then.
                self.assertLessEqual(float(timing["last_batch"]), float(timing["success"]) + 3.0)
                self.assertLess(float(timing["success"]), window - 1.0)
                yield model, out

    def test_files_case_replay(self):
        for _, out in self.check("files-qemu-t23", "files", 5, APP_WINDOW_S):
            self.assertEqual(out["DESKTOP"]["app_done"], "1")
            # The host checker lists ::/SYSTEM for CIUKI (the renamed folder); the copy was deleted again.
            self.assertIn("Ciuki", out["system"])
            # fx-explorer: like Windows 98 the title names the folder; the full path
            # only with Folder Options > "Display the full path in title bar".
            self.assertIn('title="Files - Ciuki"', out["text"])
            self.assertNotIn('title="Files - C:\\System\\Ciuki"', out["text"])

    def test_shell_case_replay(self):
        """desktop-shell-qemu-t23 (F12): the hidden demo launched through Run, dragged by its title, closed and
        reaped (stage 6), then the final a press and release. The reap completes without input, so the desktop
        must report it on its own: otherwise the probe keeps the keys=0 of the last input's report."""
        for model, out in self.check("desktop-shell-qemu-t23", "shell", 0, TASKS_WINDOW_S, SHELL_MODELS):
            # f2-69: the guest creates/drops all 100 victims before ARM. Its
            # menu demo opens at (110,142), so the unchanged (60,80) title
            # press misses it without the scenario's live geometry targeting.
            self.assertIn("HISTORY windows=100 cascade=101 focus=0", out["text"], model)
            self.assertEqual(out["DESKTOP"]["shell_stage"], "6", model)
            self.assertEqual(out["DESKTOP"]["notice"], '"shell stage 6 programs %d"' % (len(self.programs) - 1), model)
            self.assertEqual(int(out["PROBE"]["keys"]), 4, model)
            # The demo was reaped with status 0 (not terminated by the close timeout).
            self.assertRegex(out["text"], r"(?m)^PROC pid=105 ppid=3 name=demo state=0 status=0$", model)
            self.assertRegex(out["text"], r"(?m)^PROC pid=4 ppid=3 name=demo state=1 status=0$", model)
            # f2-65: once the case has settled the desktop presents only what changed (the clock at most).
            # Before, the interaction stage presented a complete frame on every loop: 47 per second with
            # the declared desktop, about 500 per second with the 1 ms one.
            presents = {k: int(v) for k, v in out["PRESENTS"].items()}
            self.assertGreaterEqual(presents["idle_ms"], 1000, model)
            idle_frames_per_s = presents["idle_px"] * 1000 / presents["frame_px"] / presents["idle_ms"]
            self.assertLessEqual(idle_frames_per_s, 2.0, (model, presents))

    def test_usb_shell_case_replay(self):
        """The actual UHCI/OHCI scripts, translated set-1 keys and source=USB,
        through the production desktop's F12 selector, launch, drag, close/reap.
        No repeats are needed; keyboard edges remain independent of the mouse.
        """
        orb=json.loads((ROOT / "apps/desktop/start-orb.json").read_text())["orb_box"]
        centre=(orb[0]+orb[2]//2,orb[1]+orb[3]//2)
        models = {"usb-10ms": ["--usb-poll-ms", "10", "--start-delay-ms", "800"],
                  "usb-late-start": ["--usb-poll-ms", "10", *REPLAY_MODELS["late-start"]]}
        # fx-bc-ux1 round 2: usb-wheel-uhci follows the same Start path (it kept
        # the pre-Update Programs row and opened CiukiOS Update instead).
        for case_id in ("usb-input-uhci", "usb-input-ohci", "usb-wheel-uhci"):
            for model, out in self.check(case_id, "shell", 0, TASKS_WINDOW_S, models):
                self.assertIn("HISTORY windows=100 cascade=101 focus=0", out["text"], model)
                self.assertEqual(out["DESKTOP"]["shell_stage"], "6", model)
                self.assertRegex(out["text"], r"(?m)^PROC pid=4 ppid=3 name=demo state=1 status=0$", model)
                self.assertEqual(out["PROBE"]["keys"], "4", model)
                self.assertEqual(out["USB"]["read_keys"], "18")
                self.assertEqual(out["USB"]["pending_mouse"], "0")
                self.assertEqual(out["USB"]["pending_keys"], "0")
                self.assertEqual((out["USB"]["first_click_x"], out["USB"]["first_click_y"]),
                                 tuple(map(str,centre)))

    def test_usb_shell_slow_poll_misses_start(self):
        """The evidence has 1.4--2.5 s between USB reports, versus 20--100 ms
        runner pauses. QEMU merges same-button motion before it is polled;
        the move onto Start cancels the tail of the corner clamp; the click
        lands on the corner pixel, which the Start tab covers since fx-startbar.
        """
        # fx-hostfix: since b473a951b (fx-isoclean, Win+R launch) the script compresses into 43 reports, not 27;
        # at one report per 2 s poll, 60 model seconds (29 polls) cut the run with 7 mouse reports pending
        # (pending_mouse=7, below). 120 s lets every report reach the guest, as 60 s did for the old script.
        _, out = self.replay("usb-input-uhci", "shell", "usb-slow",
                             ["--usb-poll-ms", "2000", "--start-delay-ms", "800", "--limit-s", "120", "--trace"])
        self.assertEqual(out["RESULT"]["success"], "0")
        self.assertEqual(out["DESKTOP"]["shell_test"], "1")
        # fx-startbar: the Start tab reaches the screen's corner, so the merged click at (0, 0) now opens
        # the Start menu (stage 1, Fitts's law); the later program clicks still miss.
        self.assertEqual(out["DESKTOP"]["shell_stage"], "1")
        self.assertEqual(out["PROBE"]["keys"], "0")
        self.assertEqual(out["GATE"]["keys"], "2")
        self.assertEqual(out["USB"]["read_keys"], "18")
        # fx-bc-ux1: 37 (the regenerated path to Programs, 38 px lower, split into one more report). fx-hostfix:
        # 63 since b473a951b's Win+R script, every one of its 43 reports delivered; the pointer ends at 112,182
        # as with the old script.
        self.assertEqual(out["GATE"]["motion"], "63")
        self.assertEqual(out["GATE"]["buttons"], "12")
        reports = re.findall(r'USB mouse report dx=(-?\d+) dy=(-?\d+) buttons=(\d+)', out["text"])
        orb=json.loads((ROOT / "apps/desktop/start-orb.json").read_text())["orb_box"]
        tail=tuple(str(orb[i]+orb[i+2]//2-127) for i in range(2))+("0",)
        # fx-hostfix: b473a951b's script clamps with nine moves (batches 2-10), the old one with six; the last
        # merges with the move onto Start, so eight full reports (five before) precede the tail.
        self.assertEqual(reports[:10], [("-127", "-127", "0")] * 8 +
                         [tail, ("0", "0", "1")])
        self.assertGreater(int(out["USB"]["compressed"]), 0)
        self.assertEqual((out["USB"]["first_click_x"], out["USB"]["first_click_y"]), ("0", "0"))
        self.assertEqual(out["USB"]["pending_mouse"], "0")
        self.assertEqual(out["USB"]["pending_keys"], "0")

    def test_shell_case_firmware_input_order(self):
        """desktop-shell-qemu-e500 on image 639bcca5: stage 6 reached, keys=0, motion=47 buttons=12. On the
        firmware input path the guest reads the controller bytes through the BIOS VM; while it does not read
        them, the 8042 serves a pending keyboard byte before the queued aux bytes, so the A press reaches the
        desktop before the close click. The model stalls the reader from the close click's batch for 400 ms
        (the A batch follows 200 ms later): the A edges precede the click (reordered=2) and must still count."""
        case = next(c for c in self.suite["cases"] if c["id"] == "desktop-shell-qemu-e500")
        batches = case["actions"][0]["batches"]
        # fx-hostfix: since b473a951b (fx-isoclean) the case launches demo through Win+R ("demo", Enter), so the
        # first key after F12 is no longer the A press; the modelled stall belongs to the close click before A.
        first_key = next(i for i, b in enumerate(batches)
                         if any(e["type"] == "key" and e["data"]["down"] and e["data"]["key"]["data"] == "a" for e in b["events"]))
        close = max(i for i, b in enumerate(batches[:first_key])
                    if any(e["type"] == "btn" and e["data"]["down"] for e in b["events"]))
        stall = ["--i8042-byte-ms", "1", "--i8042-stall-batch", str(close), "--i8042-stall-ms", "400"]
        models = {"firmware-stall": ["--start-delay-ms", "800", *stall],
                  "firmware-stall-late": [*REPLAY_MODELS["late-start"], "--i8042-byte-ms", "2", *stall[2:]]}
        for model, out in self.check("desktop-shell-qemu-e500", "shell", 0, TASKS_WINDOW_S, models):
            self.assertEqual(out["DESKTOP"]["notice"], '"shell stage 6 programs %d"' % (len(self.programs) - 1), model)
            self.assertEqual(out["PS2"]["reordered"], "2", model)
            # fx-hostfix: 83 motion events since b473a951b regenerated the pointer path (Win+R launch); the stalled
            # reader must deliver what every unstalled replay of the same script delivers (desktop-shell-qemu-t23,
            # usb-input-*: keys=4 motion=83 buttons=12), as 47 did for the old script.
            self.assertEqual((out["PROBE"]["keys"], out["PROBE"]["motion"], out["PROBE"]["buttons"]), ("4", "83", "12"), model)

    def test_tasks_case_replay(self):
        for _, out in self.check("tasks-qemu-t23", "tasks", 0, TASKS_WINDOW_S):
            self.assertEqual(out["DESKTOP"]["tasks_stage"], "7")

    def test_ciuknote_case_replay(self):
        case = next(c for c in self.suite["cases"] if c["id"] == "ciuknote-qemu-t23")
        for _, out in self.check("ciuknote-qemu-t23", "ciuknote", 3, APP_WINDOW_S):
            self.assertEqual(out["DESKTOP"]["app_done"], "1")
            path, data = out["file"]
            self.assertEqual(path, "/system/tests/note.txt")
            self.assertEqual(hashlib.sha256(bytes.fromhex(data)).hexdigest(), case["checks"]["files"][0]["sha256"])


def load_tests(loader, tests, pattern):
    # Discovery finds these sibling modules itself. Explicit desktop runs include
    # both refinement groups once, without duplicating them during discovery.
    if pattern is None:
        for name in ("test_interaction", "test_text_selection", "test_start_orb"):
            tests.addTests(loader.loadTestsFromModule(load(name, ROOT / "tests/host/desktop" / (name + ".py"))))
    return tests


# fx-integfix11: the explicit run (with the three sibling modules) takes about 24 minutes on the
# lane host, beyond the 15-minute bound of one runner command. `--group NAME` runs one part of exactly
# that suite; the parts are measured to take 2-5 minutes each (build/codex/integfix11-report.md) and
# every case belongs to exactly one part: a case no group names falls into "rest", so running every
# group (`--group all-parts` prints the names) runs every case once. Without --group nothing changes.
GROUPS = {
    "replay": ("test_files_case_replay", "test_shell_case_replay", "test_shell_case_firmware_input_order",
               "test_usb_shell_case_replay", "test_ciuknote_case_replay", "test_tasks_case_replay",
               "test_usb_shell_slow_poll_misses_start"),
    "launcher": ("test_shell_launcher", "test_dos_launch_descriptors", "test_dosbox_autorun", "test_dosbox_loading",
                 "test_dosbox_shipped_fullscreen", "test_dosbox_save_quota", "test_dosbox_fullscreen_recovery",
                 "test_dosbox_network_shortcut", "test_dosbox_dos_mode", "test_dosbox_ciukidos_drive_check",
                 "test_dosbox_waited", "test_dosbox_waited_directory", "test_dosbox_restart_launch_fields"),
    "frames": ("test_look_reference_frames", "test_plain_screen_digest_and_shell_portrait",
               "test_run_dialog_layout_frame", "test_shutdown_dialog_layout_frame", "test_default_desktop_wallpaper",
               "test_wallpaper_fill"),
    "control": ("test_control_display_positions", "test_control_display_modes", "test_control_display_async",
                "test_control_decoder_worker", "test_icon_typeahead_run", "test_native_production_model"),
    "input": ("test_rclick_input_path", "test_powerdisp_shell", "test_power_policy_model"),
    "siblings": ("test_interactions_and_frames", "test_text_controls_and_clipboard", "test_generated_shared_geometry",
                 "test_no_shared_bar_height", "test_render_hits_layering_damage_and_goldens"),
}


def group_of(test):
    name = test.id().rsplit(".", 1)[-1]
    return next((group for group, names in GROUPS.items() if name in names), "rest")


def explicit_cases():
    def walk(suite):
        for item in suite:
            if isinstance(item, unittest.TestSuite):
                yield from walk(item)
            else:
                yield item
    loader = unittest.TestLoader()
    return list(walk(loader.loadTestsFromModule(sys.modules[__name__], pattern=None)))   # load_tests adds the siblings


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--group":
        cases = explicit_cases()
        names = [*GROUPS, "rest"]
        if sys.argv[2] == "all-parts":
            for group in names:
                print(group, sum(group_of(case) == group for case in cases))
            raise SystemExit(0)
        if sys.argv[2] not in names:
            raise SystemExit(f"unknown group {sys.argv[2]!r}; groups: {' '.join(names)}")
        selected = unittest.TestSuite(case for case in cases if group_of(case) == sys.argv[2])
        if not selected.countTestCases() and sys.argv[2] != "rest":
            raise SystemExit(f"group {sys.argv[2]} selects no case")
        result = unittest.TextTestRunner(verbosity=2).run(selected)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()

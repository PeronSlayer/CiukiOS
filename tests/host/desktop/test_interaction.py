"""Window interaction replay, raster goldens and optional paired review frames."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tarfile
import io
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
GOLDENS = ROOT / "tests/host/desktop/interaction-goldens.json"
# fx-resize (2026-12-09): 35 frames re-recorded (CIUKI_RECORD_INTERACTION=1) for the sizing border without a grip.
# Old/new region review: every difference is the frame grip's ridges at a window's bottom right corner (11x11 boxes;
# 24x21 in maximize-outline, where the animation scales the frame); docs/validation/fx-resize.md.
# fx-u13integ2 / fx-u13anim: motion captures sample 75 ms of playback after
# real preparation turns, rather than spending playback time on preparation.


def replay(reference=False):
    parent = ROOT / "build/host/f2-67"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as temp:
        folder = Path(temp)
        source = ROOT
        if reference:
            source = folder / "reference"
            source.mkdir()
            archive = subprocess.run(["git", "archive", "HEAD", "apps/desktop", "apps/libdeskui", "apps/files", "apps/dosbox/autorun.h",
                                      "apps/control/job.h", "apps/control/profile_lock.h", "apps/w32srv/console_protocol.h",
                                      "apps/accessories/acc.h", "apps/accessories/briefcase.h", "apps/accessories/com_bridge.h",
                                      "apps/logon/logon_proto.h", "sdk/libciuki", "sdk/libreg/casefold.h",
                                      "sdk/sysroot-overlay/include/ciuki/intl.h", "sdk/win32/include/w32",
                                      "third_party/wine/clipboard/codepages.h", "third_party/pixman", "third_party/stb/stb_image.h", "assets/cursors",
                                      "tests/host/desktop/fake.c", "tests/host/desktop/fake.h",
                                      "tests/host/desktop/interaction_test.c"],
                                     cwd=ROOT, check=True, capture_output=True).stdout
            with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
                tar.extractall(source, filter="data")
        sources = [source / f"apps/desktop/{n}.c" for n in
                   ("client", "input", "protocol", "compositor", "theme", "shell", "autoplay", "autoplay_content",
                    "settings", "power_policy", "wallpaper", "keymap", "folder")]
        sources += [source / f"apps/libdeskui/{n}.c" for n in
                    ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon")]
        sources += [source / "apps/files/model.c", source / "apps/files/transfer.c", source / "tests/host/desktop/fake.c",
                    source / "tests/host/desktop/interaction_test.c"]
        binary = folder / "interaction"
        env = {**os.environ, "ASAN_OPTIONS": "detect_leaks=0"}
        objects = []
        for index, path in enumerate(sources):
            obj = folder / f"{index}.o"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            *(["-D_POSIX_C_SOURCE=200809L"] if "libdeskui" in str(path) else []),
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(source / "apps/desktop"), "-I", str(source / "apps/libdeskui"),
                            "-I", str(ROOT / "src/kernel/include"), "-c", str(path), "-o", str(obj)],
                           check=True, env=env)
            objects.append(str(obj))
        subprocess.run(["clang", "-fsanitize=address,undefined", *objects, "-o", str(binary)], check=True, env=env)
        frames = folder / "frames"
        frames.mkdir()
        result = subprocess.run([str(binary), str(frames)], env=env, text=True, capture_output=True)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        digests = {}
        for frame in sorted(frames.glob("*.ppm")):
            raw = frame.read_bytes()
            digests[frame.stem] = hashlib.sha256(raw).hexdigest()
            if os.environ.get("CIUKI_INTERACTION_FRAMES"):
                from PIL import Image
                dest = Path(os.environ["CIUKI_INTERACTION_FRAMES"])
                dest.mkdir(parents=True, exist_ok=True)
                Image.open(io.BytesIO(raw)).save(dest / (frame.stem + ".png"))
        return digests, result.stdout


class InteractionTests(unittest.TestCase):
    def test_interactions_and_frames(self):
        actual, output = replay()
        print(output, end="")
        if os.environ.get("CIUKI_RECORD_INTERACTION"):
            GOLDENS.write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n")
        self.assertEqual(actual, json.loads(GOLDENS.read_text()))


if __name__ == "__main__":
    if "--reference" in __import__("sys").argv:
        _, output = replay(reference=True)
        print(output, end="")
    else:
        unittest.main()

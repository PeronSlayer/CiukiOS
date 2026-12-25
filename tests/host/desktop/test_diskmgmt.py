"""Disk Management's production toolkit, with frame pins and optional PNG review."""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("frame_review", Path(__file__).with_name("frame_review.py"))
review = importlib.util.module_from_spec(spec)
spec.loader.exec_module(review)
toolkit = ["draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"]


class DiskManagementTests(unittest.TestCase):
    update_goldens = False

    def setUp(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        temporary = tempfile.TemporaryDirectory(prefix="diskmgmt-ui-", dir=parent)
        self.addCleanup(temporary.cleanup)
        self.work = Path(temporary.name)

    def compile(self, native=False):
        work = self.work
        binary = work / ("native" if native else "test")
        sources = ["tests/host/desktop/diskmgmt_native_test.c" if native else "tests/host/desktop/diskmgmt_test.c",
                   "apps/systools/diskmgmt_view.c", "apps/desktop/compositor.c", "apps/desktop/theme.c",
                   *(f"apps/libdeskui/{s}.c" for s in toolkit)]
        includes = []
        if native:
            # Use only these two SDK declarations; the host keeps its own libc.
            headers = work / "include/ciuki"
            headers.mkdir(parents=True)
            for name in ("media.h", "security.h"):
                (headers / name).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / name).read_bytes())
            includes = ["-I" + str(work / "include")]
        subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g",
                        "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=undefined", "-ffunction-sections", "-fdata-sections",
                        "-Wl,--gc-sections", *([] if native else ["-Wl,--wrap=du_text_fit"]), *includes, "-Isrc/kernel/include", *sources,
                        "-pthread", "-lm", "-o", str(binary)], cwd=ROOT, check=True)
        return binary

    def test_frame_pins(self):
        work = self.work
        binary = self.compile()
        subprocess.run([binary, work], cwd=ROOT, check=True)
        actual = {}
        for frame in sorted(work.glob("*.xrgb")):
            data = frame.read_bytes()
            actual[frame.name] = hashlib.sha256(data).hexdigest()
            review.capture(frame.stem, data, 760, 560)
        pins = ROOT / "tests/host/desktop/diskmgmt-goldens.json"
        if self.update_goldens:
            pins.write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n")
        self.assertEqual(json.loads(pins.read_text()), actual)
        print(f"PASS diskmgmt frame pins: {len(actual)} frames")

    def test_native_operations(self):
        subprocess.run([self.compile(native=True)], cwd=ROOT, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--update-goldens", action="store_true")
    args, remaining = parser.parse_known_args()
    DiskManagementTests.update_goldens = args.update_goldens
    unittest.main(argv=[sys.argv[0], *remaining])

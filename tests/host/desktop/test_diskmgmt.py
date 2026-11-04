"""Disk Management's production toolkit, with frame pins and optional PNG review."""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
parser = argparse.ArgumentParser()
parser.add_argument("--update-goldens", action="store_true")
args = parser.parse_args()
spec = importlib.util.spec_from_file_location("frame_review", Path(__file__).with_name("frame_review.py"))
review = importlib.util.module_from_spec(spec)
spec.loader.exec_module(review)
toolkit = ["draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"]
with tempfile.TemporaryDirectory(prefix="diskmgmt-ui-", dir=ROOT / "build/host") as tmp:
    work = Path(tmp)
    binary = work / "test"
    sources = ["tests/host/desktop/diskmgmt_test.c", "apps/systools/diskmgmt_view.c", "apps/desktop/compositor.c", "apps/desktop/theme.c", *(f"apps/libdeskui/{s}.c" for s in toolkit)]
    subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-Isrc/kernel/include", *sources, "-pthread", "-lm", "-o", str(binary)], cwd=ROOT, check=True)
    subprocess.run([binary, work], cwd=ROOT, check=True)
    actual = {}
    for frame in sorted(work.glob("*.xrgb")):
        data = frame.read_bytes()
        actual[frame.name] = hashlib.sha256(data).hexdigest()
        review.capture(frame.stem, data, 760, 560)
    pins = ROOT / "tests/host/desktop/diskmgmt-goldens.json"
    if args.update_goldens:
        pins.write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n")
    assert json.loads(pins.read_text()) == actual, actual
    print(f"PASS diskmgmt frame pins: {len(actual)} frames")
    # Use only these two SDK declarations; the host keeps its own libc.
    headers = work / "include/ciuki"
    headers.mkdir(parents=True)
    for name in ("media.h", "security.h"):
        (headers / name).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / name).read_bytes())
    native = work / "native"
    sources[0] = "tests/host/desktop/diskmgmt_native_test.c"
    subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-I" + str(work / "include"), "-Isrc/kernel/include", *sources, "-pthread", "-lm", "-o", str(native)], cwd=ROOT, check=True)
    subprocess.run([native], cwd=ROOT, check=True)

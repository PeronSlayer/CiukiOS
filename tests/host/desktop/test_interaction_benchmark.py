"""fx-t23desk: desktop interaction cost at 1024x768x32 (drag, menu, caret, idle cache turns).

Unit mode (default) builds with ASan/UBSan and asserts the bounded-work
properties. --benchmark builds -O2 without SSE (the trial CPU's compiler
flags differ; compare before/after on the same host) and prints the figures.
--reference REV benchmarks a git revision's apps/ sources with this harness.
Run with nice -n 19; timing is never asserted.
"""
# SPDX-License-Identifier: MIT
import argparse
import importlib.util
import io
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
SOURCES = ["apps/desktop/" + n + ".c" for n in
           ("client", "protocol", "input", "compositor", "theme", "shell", "autoplay", "autoplay_content", "settings",
            "power_policy", "settings_io", "wallpaper", "keymap", "folder")]
SOURCES += ["apps/files/model.c", "apps/files/transfer.c"]
SOURCES += ["apps/libdeskui/" + n + ".c" for n in
            ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map",
             "iconx", "fileicon")]
HARNESS = ["tests/host/desktop/fake.c", "tests/host/desktop/interaction_benchmark.c"]
THEMES = ("Platinum", "Ciuki Blue")


def assets():
    spec = importlib.util.spec_from_file_location("interaction_assets", ROOT / "tests/host/desktop/icon_assets.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.portrait(), module.store()


def build(folder, sanitize, reference=None):
    tree = ROOT
    if reference:
        tree = folder / "reference"
        tree.mkdir()
        data = subprocess.run(["git", "archive", "--format=tar", reference, "apps/desktop", "apps/libdeskui", "apps/files"],
                              cwd=ROOT, check=True, capture_output=True).stdout
        with tarfile.open(fileobj=io.BytesIO(data)) as archive:
            archive.extractall(tree, filter="data")
        # The reference has no cache_check_px counter: count nothing there.
        header = tree / "apps/desktop/desktop.h"
        text = header.read_text()
        if "cache_check_px" not in text:
            text = text.replace("    uint64_t direct_px;", "    uint64_t cache_check_px;\n    uint64_t direct_px;", 1)
            header.write_text(text)
    flags = (["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
             if sanitize else ["-O2", "-fno-strict-aliasing", "-fno-builtin", "-mno-sse", "-mno-sse2", "-mno-mmx"])
    binary = folder / "interaction"
    subprocess.run(["clang", "-std=c17", *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                    "-I", str(tree / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                    "-I", str(tree / "apps/libdeskui"), "-I", str(ROOT / "tests/host/desktop"),
                    *(str(tree / s) for s in SOURCES), *(str(ROOT / s) for s in HARNESS), "-o", str(binary)],
                   check=True)
    return binary


def run(binary, theme, check):
    portrait, store = assets()
    args = [str(binary), str(portrait), str(store), theme] + (["check"] if check else [])
    return subprocess.run(args, capture_output=True, text=True,
                          env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})


class InteractionTests(unittest.TestCase):
    def test_bounded_interaction_work(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="fx-t23desk-", dir=parent) as temp:
            binary = build(Path(temp), sanitize=True)
            for theme in THEMES:
                with self.subTest(theme=theme):
                    result = run(binary, theme, check=True)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn("PASS interaction benchmark", result.stdout)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--benchmark", action="store_true")
    parser.add_argument("--reference", help="git revision for the apps/ sources")
    args, rest = parser.parse_known_args()
    if args.benchmark:
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="fx-t23desk-bench-", dir=parent) as temp:
            binary = build(Path(temp), sanitize=False, reference=args.reference)
            for theme in THEMES:
                result = run(binary, theme, check=False)
                print(result.stdout, end="")
                if result.returncode:
                    print(result.stderr)
                    raise SystemExit(result.returncode)
    else:
        unittest.main(argv=[__file__, *rest])

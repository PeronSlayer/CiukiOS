"""fx-nsheap: libnslog's filter parser with the build host's flex (patch 0070).

NetSurf parses its built-in log filter in nslog_init() before anything else.
libnslog's nslog_filter_from_text() pushed the buffer that filter__scan_string()
had already made current, so the buffer was on flex's stack twice; flex 2.6.5
and later delete every stack entry in yylex_destroy() (westes/flex cab0bbc85c4e)
and freed it twice, which damaged newlib's free lists before the browser's first
window (fault in _malloc_r on a link holding "lhos"). This test builds libnslog
from the pinned NetSurf archive exactly as its src/Makefile does (bison, then
flex, with the tools on PATH), under ASan and UBSan:

- with patch 0070 every parse is free of heap errors and keeps its meaning;
- without it, with a flex of 2.6.5 or later, ASan reports the use after free
  and the double free (the defect the patch removes); with an older flex the
  defect is latent and that check is skipped.
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import tarfile
import unittest
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parents[3]
PATCH = ROOT / "sdk/netsurf/patches/0070-libnslog-filter-single-buffer.patch"
HARNESS = ROOT / "tests/host/netsurf/nslog_filter_test.c"
OUT = ROOT / "build/host/nslog-filter"
TOP = "netsurf-all-3.11"


def flex_version():
    text = subprocess.run(["flex", "--version"], check=True, capture_output=True, text=True).stdout
    match = re.search(r"(\d+)\.(\d+)\.(\d+)", text)
    if not match:
        raise AssertionError("unrecognised flex version: " + text)
    return tuple(int(part) for part in match.groups())


def extract_libnslog(folder):
    """The libnslog directory of the pinned archive (config/netsurf.json), regular files only."""
    pin = json.loads((ROOT / "config/netsurf.json").read_text())["archive"]
    archive = ROOT / pin["file"]
    if archive.stat().st_size != pin["size"] or hashlib.sha256(archive.read_bytes()).hexdigest() != pin["sha256"]:
        raise AssertionError("changed pinned NetSurf archive")
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    with tarfile.open(archive) as stream:
        members = []
        for member in stream.getmembers():
            path = PurePosixPath(member.name)
            if path.parts[:2] != (TOP, "libnslog"):
                continue
            if path.is_absolute() or ".." in path.parts or not (member.isfile() or member.isdir()):
                raise AssertionError("unexpected archive member " + member.name)
            members.append(member)
        stream.extractall(folder, members=members, filter="data")
    return folder / TOP


def build(variant, patched):
    tree = extract_libnslog(OUT / variant)
    if patched:
        subprocess.run(["patch", "--batch", "--fuzz=0", "-p1", "-i", str(PATCH)], cwd=tree, check=True,
                       capture_output=True)
    lib = tree / "libnslog"
    gen = lib / "gen"
    gen.mkdir()
    # libnslog/src/Makefile: bison 3 takes api.prefix in braces; the lexer is
    # generated after the parser header and included through filter-lexer.c.
    subprocess.run(["nice", "-n", "19", "bison", "-d", "-t", "--define=api.prefix={filter_}", "--report=all",
                    "--output=" + str(gen / "filter-parser.c"), "--defines=" + str(gen / "filter-parser.h"),
                    "src/filter-parser.y"], cwd=lib, check=True, capture_output=True)
    subprocess.run(["nice", "-n", "19", "flex", "--outfile=" + str(gen / "filter-lexer.inc"),
                    "--header-file=" + str(gen / "filter-lexer.h"), "src/filter-lexer.l"],
                   cwd=lib, check=True, capture_output=True)
    (gen / "filter-lexer.c").write_text('#include "filter-lexer.inc"\n')
    binary = OUT / variant / "nslog-filter-test"
    subprocess.run(["nice", "-n", "19", "clang", "-std=c99", "-O1", "-g", "-fno-omit-frame-pointer",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                    "-D_GNU_SOURCE", "-D_DEFAULT_SOURCE", "-D_POSIX_C_SOURCE=200809L",
                    "-I", str(lib / "include"), "-I", str(lib / "src"), "-I", str(gen),
                    str(lib / "src/core.c"), str(lib / "src/filter.c"), str(gen / "filter-parser.c"),
                    str(gen / "filter-lexer.c"), str(HARNESS), "-o", str(binary)], check=True, capture_output=True)
    return binary


def run(binary):
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:abort_on_error=0", UBSAN_OPTIONS="print_stacktrace=1")
    return subprocess.run([str(binary)], capture_output=True, text=True, timeout=60, env=env)


class NslogFilterTests(unittest.TestCase):
    def test_patched_parser_frees_each_buffer_once(self):
        result = run(build("patched", True))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS nslog filter", result.stdout)
        self.assertNotIn("AddressSanitizer", result.stderr)
        self.assertNotIn("runtime error", result.stderr)

    def test_unpatched_parser_double_frees_with_flex_2_6_5_or_later(self):
        version = flex_version()
        if version < (2, 6, 5):
            self.skipTest("flex %d.%d.%d keeps the 2.6.4 yylex_destroy(); the double push is latent" % version)
        result = run(build("unpatched", False))
        self.assertNotEqual(result.returncode, 0, "the unpatched parser ran clean with this flex")
        self.assertIn("heap-use-after-free", result.stderr)
        self.assertIn("filter_lex_destroy", result.stderr)

    def test_patch_removes_only_the_second_push(self):
        text = PATCH.read_text()
        removed = [line for line in text.splitlines() if line.startswith("-") and not line.startswith("---")]
        added = [line for line in text.splitlines() if line.startswith("+") and not line.startswith("+++")]
        self.assertIn("-\tfilter_push_buffer_state(buffer);", removed)
        self.assertFalse(any("push_buffer_state" in line for line in added))
        self.assertIn("+\t(void)filter__scan_string((char *)input);", added)
        # build.py applies every patch in sdk/netsurf/patches, in name order, with --fuzz=0.
        build_py = (ROOT / "sdk/netsurf/build.py").read_text()
        self.assertIn('sorted((HERE / "patches").glob("*.patch"))', build_py)
        self.assertIn('"--fuzz=0"', build_py)


if __name__ == "__main__":
    unittest.main()

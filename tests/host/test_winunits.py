"""fx-winunits: sizes are shown as Windows shows them (KB, MB, GB, TB), never KiB/MiB/GiB/TiB.

Guards (1) every string literal of the applications and SDK libraries, (2) every message catalog
(msgid and msgstr), (3) the bilingual setting-search index and the NetSurf message supplements, and
runs (4) the shared formatter ciuki_format_size* (sdk/sysroot-overlay/include/ciuki/sizefmt.h) in
the C locale against the Windows StrFormatByteSize figures. Comments, code identifiers, logs of the
kernel and ABI names are not user interface and are not scanned.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
BAD = re.compile(r"\b[KMGTPE]iB(?:ytes)?\b|\b[KMGT]iB\b")
STRING = re.compile(r'"(?:[^"\\\n]|\\.)*"')
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
SKIP_DIRS = ("apps/sshd", "sdk/mesa", "sdk/newlib", "sdk/freetype", "sdk/private", "sdk/tests")


def sources():
    for top in ("apps", "sdk"):
        for folder, _, names in os.walk(ROOT / top):
            relative = Path(folder).relative_to(ROOT).as_posix()
            if any(relative == s or relative.startswith(s + "/") for s in SKIP_DIRS):
                continue
            for name in names:
                if name.endswith((".c", ".h", ".inc")):
                    yield Path(folder) / name


def literals(text):
    """String literals of C text with the comments blanked first (strings inside comments stay out)."""
    def blank(match):
        return re.sub(r"[^\n]", " ", match.group())
    # A literal may hold "//" ("http://"): remove comments only outside literals.
    out, i = [], 0
    while i < len(text):
        m = STRING.match(text, i)
        if m:
            out.append(m.group()); i = m.end(); continue
        c = COMMENT.match(text, i)
        if c:
            out.append(blank(c)); i = c.end(); continue
        out.append(text[i]); i += 1
    return STRING.findall("".join(out))


class UiUnits(unittest.TestCase):
    def test_no_binary_prefix_in_ui_strings(self):
        found = []
        for path in sources():
            for text in literals(path.read_text(encoding="utf-8", errors="replace")):
                if BAD.search(text):
                    found.append(f"{path.relative_to(ROOT)}: {text[:90]}")
        self.assertEqual(found, [], "UI strings must say KB/MB/GB/TB")

    def test_no_binary_prefix_in_catalogs(self):
        found = []
        paths = list((ROOT / "apps").glob("*/po/*.po")) + list((ROOT / "sdk").glob("*/po/*.po"))
        self.assertTrue(paths)
        for path in paths:
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                if BAD.search(line):
                    found.append(f"{path.relative_to(ROOT)}:{number}")
        self.assertEqual(found, [])

    def test_netsurf_supplements_use_windows_labels(self):
        port = ROOT / "sdk/netsurf/port"
        for name in ("messages_ciuki.txt", "messages_ciuki_it.txt"):
            rows = {}
            for line in (port / name).read_text(encoding="utf-8").splitlines():
                if ":" in line and not line.startswith("#"):
                    key, value = line.split(":", 1)
                    rows[key] = value
            for key, label in (("KiBytes", "KB"), ("MiBytes", "MB"), ("GiBytes", "GB"), ("TiBytes", "TB")):
                self.assertEqual(rows.get(key, "").strip(), label, f"{name}: {key}")

    def test_shared_formatter_matches_windows(self):
        compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not compiler:
            self.skipTest("no host C compiler")
        program = r'''
#include <ciuki/sizefmt.h>
#include <stdio.h>
int main(void){
    const unsigned long long v[]={0,1,1023,1024,1536,10240,1048576,1310720,134217728ull,1073741824ull,1717986918ull,17179869184ull,1099511627776ull,532,1340,23506,2400016,2400000000ull,1024000,1065353216ull};
    char b[48];
    for(unsigned i=0;i<sizeof v/sizeof *v;i++){ciuki_format_size(b,sizeof b,v[i]);printf("%s\n",b);}
    ciuki_format_size_kb(b,sizeof b,131072);printf("%s\n",b);
    ciuki_format_size_kb(b,sizeof b,8192);printf("%s\n",b);
    return 0;
}'''
        with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as work:
            source = Path(work) / "t.c"; source.write_text(program)
            exe = Path(work) / "t"
            subprocess.run([compiler, "-Wall", "-Werror", "-I", str(ROOT / "sdk/sysroot-overlay/include"), str(source), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True, env={"LC_ALL": "C"}).stdout.split("\n")
        # fx-winunits2: Microsoft's StrFormatByteSize examples (532, 1340, 23506, 2400016, 2400000000) and the unit
        # change at 1000 of a unit (shlwapi's table: 1,024,000 bytes is "0.97 MB", 1016 MB is "0.99 GB").
        self.assertEqual(out[:22], ["0 bytes", "1 bytes", "1023 bytes", "1.00 KB", "1.50 KB", "10.0 KB", "1.00 MB",
                                    "1.25 MB", "128 MB", "1.00 GB", "1.59 GB", "16.0 GB", "1.00 TB",
                                    "532 bytes", "1.30 KB", "22.9 KB", "2.28 MB", "2.23 GB", "0.97 MB", "0.99 GB",
                                    "128 MB", "8.00 MB"])


if __name__ == "__main__":
    unittest.main()

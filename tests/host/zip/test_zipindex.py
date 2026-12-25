"""fx-explorerperf: the member index Files keeps per archive (apps/files/zip.c), with real archives and the
production reader under ASan, UBSan and LSan (zipindex_test.c)."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE))
import zipfixtures as zf  # noqa: E402


def fixtures(folder):
    Entry = zf.Entry
    stamp = zf.extra_timestamp(1103980454)
    nested = [Entry("A/", is_dir=True), Entry("A/B/c.txt", b"deep c\n", extra=stamp), Entry("A/d.txt", b"d"),
              Entry("E/f.txt", b"implied folder"), Entry("g.txt", b"g" * 200), Entry("H/", is_dir=True),
              Entry("Mixed/Case.TXT", b"case"), Entry("A/B/", is_dir=True)]
    (folder / "nested.zip").write_bytes(zf.build(nested))
    (folder / "nested2.zip").write_bytes(zf.build(nested + [Entry("A/new.txt", b"new member")]))
    (folder / "utf8.zip").write_bytes(zf.build([Entry("Caffè/x.txt", b"x"), Entry("à la carte.txt", b"y")]))
    (folder / "conflict.zip").write_bytes(zf.build([Entry("a", b"x"), Entry("A", b"y")]))
    (folder / "filedir.zip").write_bytes(zf.build([Entry("a", b"x"), Entry("a/b", b"y")]))
    (folder / "unsafe.zip").write_bytes(zf.build([Entry("../escape", b"x")]))
    (folder / "encrypted.zip").write_bytes(zf.build([Entry("secret", b"x", password=b"pw")]))
    (folder / "method.zip").write_bytes(zf.build([Entry("old", b"x", method=6)]))
    (folder / "truncated.zip").write_bytes(zf.build(nested)[:-5])
    z64 = [Entry("D%d/S%d/F%d%d.TXT" % (a, b, b, c), ("zip64 F%d%d\n" % (b, c)).encode(), zip64=True)
           for a in range(3) for b in range(2) for c in range(2)]
    (folder / "zip64.zip").write_bytes(zf.build(z64, zip64_eocd=True))
    (folder / "flat.zip").write_bytes(zf.build([Entry("FILE%04d.TXT" % i, b"flat %04d\n" % i, method=0) for i in range(4000)]))
    for i in range(9):
        (folder / ("lru%d.zip" % i)).write_bytes(zf.build([Entry("only%d.txt" % i, b"lru")]))


class ZipIndexTests(unittest.TestCase):
    def test_index(self):
        (ROOT / "build/host").mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="zipindex-", dir=ROOT / "build/host") as temp:
            folder = Path(temp)
            data = folder / "fixtures"; data.mkdir(); fixtures(data)
            scratch = folder / "scratch"; scratch.mkdir()
            tool = folder / "zipindex"
            sources = [HERE / "zipindex_test.c", ROOT / "apps/files/zip.c", ROOT / "apps/files/model.c", ROOT / "apps/files/vfs.c",
                       ROOT / "apps/files/smb_client.c", *sorted((ROOT / "sdk/libzip").glob("*.c"))]
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-DUSE_FILE32API", "-I", str(ROOT / "src/kernel/include"), "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined", *map(str, sources), "-lpthread", "-o", str(tool)], check=True)
            env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", TZ="UTC")
            p = subprocess.run(["nice", "-n", "19", str(tool), str(data), str(scratch)], env=env, capture_output=True, text=True, timeout=600)
            print(p.stdout, end="")
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr[-6000:])
            self.assertIn("PASS zip index", p.stdout)


if __name__ == "__main__":
    unittest.main()

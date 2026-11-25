"""fx-testerlogs: Collect logs for CiukiOS (bundle, privacy filter, adapters); no guest image.

testerlogs_review_test.c: the reproductions of the round-1 design review.
testerlogs_test.c: the ZIP writer read back by the XF-6 reader, the privacy
filter fixtures, the boot selection and every failure path; the archive it
writes is opened here again with Python's zipfile (CRC of every member) and
searched for the fixtures' personal strings. testerlogs_native_test.c: the
running system's adapter (log service, older-kernel fallback, EPERM, names,
Safe Mode, atomic save, medium change, full disk, cancel)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
SAN = ["-fsanitize=" + os.environ.get("CIUKI_TESTERLOGS_SANITIZERS", "address,undefined"), "-fno-sanitize-recover=undefined"]
CORE = [ROOT / "apps/hwreport/bundle.c", ROOT / "apps/hwreport/scrub.c", ROOT / "apps/hwreport/archive.c",
        *sorted((ROOT / "sdk/libzip").glob("*.c"))]
SECRETS = [b"Mario", b"mario", b"Giulia", b"STUDIO", b"ROSSI", b"192.168.1.37", b"93.184.216.34", b"00:0c:29:ab:cd:ef",
           b"pool.ntp.org", b"example", b"lettera", b"MARIO_USB", b"FotoVacanze", b"mare.jpg", b"Giochi", b"segreto"]


def build(temp, source, output, extra=()):
    subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-DUSE_FILE32API", *SAN, *extra,
                    "-I", str(ROOT / "src/kernel/include"), str(source), *map(str, CORE), "-o", str(output)],
                   check=True, env={**os.environ, "TMPDIR": temp})


class TesterLogs(unittest.TestCase):
    def test_bundle_filter_and_zip(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-", dir=parent) as temp:
            binary = Path(temp) / "bundle"
            build(temp, ROOT / "tests/host/testerlogs_test.c", binary)
            archive = Path(temp) / "CIUKILOG.ZIP"
            result = subprocess.run([str(binary), str(archive)], check=True, capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp})
            for line in ("PASS zip writer", "PASS privacy filter", "PASS bundle"):
                self.assertIn(line, result.stdout)
            with zipfile.ZipFile(archive) as z:
                self.assertIsNone(z.testzip())
                names = z.namelist()
                for name in ("README.TXT", "MANIFEST.TXT", "BOOT/BOOT.LOG", "BOOT/BOOT1.LOG", "BOOT/BOOT2.LOG",
                             "STATE/RECORDS.TXT", "STATE/DRIVERS.TXT", "HARDWARE/CIUKIREP.TXT"):
                    self.assertIn(name, names)
                self.assertEqual(len(names), len(set(names)))
                for info in z.infolist():
                    self.assertIn(info.compress_type, (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED))
                    self.assertEqual(info.flag_bits & 0x0809, 0)   # no encryption, descriptor or UTF-8 names
                    data = z.read(info)
                    for secret in SECRETS:
                        self.assertNotIn(secret, data, f"{secret!r} in {info.filename}")
                manifest = z.read("MANIFEST.TXT").decode("ascii")
                self.assertIn("boot 2 BOOT2.LOG end=failed kept=1", manifest)
                self.assertIn("missing  SYSTEM/BASE.TXT", manifest)

    def test_review_reproductions(self):
        """Round 2: build/codex/review-testerlogs-1.md findings 1-5 and 10-12
        (the same file builds against the round-1 sources, where 30 of its
        35 cases fail)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-review-", dir=parent) as temp:
            binary = Path(temp) / "review"
            build(temp, ROOT / "tests/host/testerlogs_review_test.c", binary)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env={**os.environ, "TMPDIR": temp})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("\n0 of ", result.stdout)
            self.assertNotIn("FAIL", result.stdout)

    def test_collect_adapter(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-native-", dir=parent) as temp:
            includes = Path(temp) / "include"
            shutil.copytree(ROOT / "sdk/sysroot-overlay/include/ciuki", includes / "ciuki")
            binary = Path(temp) / "native"
            build(temp, ROOT / "tests/host/testerlogs_native_test.c", binary, ("-I", str(includes)))
            root = Path(temp) / "root"
            root.mkdir()
            result = subprocess.run([str(binary), str(root)], check=True, capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp})
            self.assertIn("PASS collect adapter", result.stdout)
            self.assertIn("PASS collect adapter round 2", result.stdout)


if __name__ == "__main__":
    unittest.main()

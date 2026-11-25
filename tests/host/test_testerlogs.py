"""fx-testerlogs: Collect logs for CiukiOS (bundle, privacy filter, adapters); no guest image.

testerlogs_review_test.c: the reproductions of the round-1 design review.
testerlogs_review3_test.c: the reproductions of the round-2 design review
(build/codex/review-testerlogs-2.md, round 3); the tag table and the kernel
task names of scrub.c are checked against the sources.
testerlogs_test.c: the ZIP writer read back by the XF-6 reader, the privacy
filter fixtures, the boot selection and every failure path; the archive it
writes is opened here again with Python's zipfile (CRC of every member) and
searched for the fixtures' personal strings. testerlogs_native_test.c: the
running system's adapter (log service, older-kernel fallback, EPERM, names,
Safe Mode, atomic save, medium change, full disk, cancel)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import json
import os
import re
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

    def test_review3_reproductions(self):
        """Round 3: build/codex/review-testerlogs-2.md P1-1..P1-5 and the bundle
        parts of P2-8..P2-10 (against the round-2 sources 31 of its 37
        round-2-buildable cases fail)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-review3-", dir=parent) as temp:
            binary = Path(temp) / "review3"
            build(temp, ROOT / "tests/host/testerlogs_review3_test.c", binary)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env={**os.environ, "TMPDIR": temp})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("\n0 of ", result.stdout)
            self.assertNotIn("FAIL", result.stdout)

    # Bracketed literals of the sources that are not record tags: key hints
    # and check boxes of UI text ("[b]", "[x]"), array or format fragments
    # ("[i]", "[name]", "[file0]"), a listbox entry ("[directory]"), web
    # page console output a NetSurf port prints ("[error]") and this test's
    # own comments.
    NOT_TAGS = {"b", "d", "i", "k", "x", "id", "obj", "name", "file0", "i-7", "at-n", "tag", "directory", "error",
                "console", "blackbox"}

    def test_component_tags_cover_the_sources(self):
        """Round 3 (P1-1): every "[tag]" format string of src/kernel, apps and sdk
        is in scrub.c's one component table (or listed above as not a tag), and
        every kernel task name literal is in its kernel_tasks table."""
        scrub = (ROOT / "apps/hwreport/scrub.c").read_text()
        table = re.search(r"component_tags\[\]=\{(.*?)\{0,0\}\};", scrub, re.S).group(1)
        tags = set(re.findall(r'\{"([a-z0-9-]+)",', table))
        numbered = set(re.findall(r'\{"([a-z0-9-]+)",[^}]*NUMBERED', table))
        tasks = set(re.findall(r'"([a-z0-9_.-]+)"', re.search(r"kernel_tasks\[\]=\{(.*?)0\};", scrub, re.S).group(1)))
        found, dynamic, literal_tasks = set(), set(), set()
        for tree in ("src/kernel", "apps", "sdk"):
            for path in (ROOT / tree).rglob("*"):
                if path.suffix not in (".c", ".h", ".inc") or not path.is_file():
                    continue
                text = path.read_text(errors="replace")
                found.update(re.findall(r'"\[([a-z0-9][a-z0-9_-]*)\]', text))
                dynamic.update(re.findall(r'"\[([a-z0-9_-]*)%[0-9]*[ud]\]', text))
                literal_tasks.update(re.findall(r'(?:task_create_kernel|task_create_user|sys_thread_new)\(\s*"([^"]+)"', text))
        missing = sorted(t for t in found - self.NOT_TAGS if t not in tags and t.rstrip("0123456789") not in numbered)
        self.assertEqual(missing, [], "record tags missing from scrub.c component_tags")
        self.assertEqual(sorted(dynamic - numbered - {""}), [], "numbered tags missing")   # "[%u]" is an index, not a tag
        self.assertEqual(sorted(literal_tasks - tasks), [], "kernel task names missing from scrub.c kernel_tasks")

    def test_collect_adapter(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-native-", dir=parent) as temp:
            includes = Path(temp) / "include"
            shutil.copytree(ROOT / "sdk/sysroot-overlay/include/ciuki", includes / "ciuki")
            binary = Path(temp) / "native"
            build(temp, ROOT / "tests/host/testerlogs_native_test.c", binary, ("-I", str(includes), str(ROOT / "apps/hwreport/hwmanifest.c"),
                  str(ROOT / "apps/hwreport/report.c")))
            root = Path(temp) / "root"
            root.mkdir()
            result = subprocess.run([str(binary), str(root)], check=True, capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp})
            self.assertIn("PASS collect adapter", result.stdout)
            self.assertIn("PASS collect adapter round 2", result.stdout)
            self.assertIn("PASS collect adapter round 3", result.stdout)
            archive = root / "mnt/f/CIUKILOG.ZIP"
            with zipfile.ZipFile(archive) as z:
                self.assertIsNone(z.testzip())
                data = z.read("HARDWARE/HWMANIFEST.JSON")
                manifest = json.loads(data)
                self.assertEqual(manifest["smbios"]["vendor"], "IBM")
                pci, usb = manifest["devices"]
                self.assertEqual([pci[k] for k in ("vendor", "device", "subsystem_vendor", "subsystem_device", "revision")],
                                 ["5333", "8c2e", "1014", "01fc", "05"])
                self.assertEqual(pci["name"], "IBM")
                self.assertEqual((usb["bus"], usb["vendor"], usb["device"]), ("usb", "046d", "c52b"))
                for secret in (b"Rossi", b"10.0.0.7", b"STUDIO-ROSSI"):
                    self.assertNotIn(secret, data)
            ledger = Path(temp) / "ledger.json"
            shutil.copy(ROOT / "config/hardware-support.json", ledger)
            subprocess.run(["python3", "-B", str(ROOT / "scripts/hwledger.py"), "--ledger", str(ledger),
                            "ingest", str(archive), "--report-id", "collector-fixture"], check=True, capture_output=True)
            evidence = json.loads(ledger.read_text())["evidence"]
            self.assertTrue(any(e["family"] == "display.s3.savage" and e["observed"]["revision"] == "05"
                                for e in evidence))


if __name__ == "__main__":
    unittest.main()

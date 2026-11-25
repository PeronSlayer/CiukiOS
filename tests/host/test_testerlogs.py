"""fx-testerlogs: Collect logs for CiukiOS (bundle, privacy filter, adapters); no guest image.

testerlogs_review_test.c: the reproductions of the round-1 design review.
testerlogs_review3_test.c: the reproductions of the round-2 design review
(build/codex/review-testerlogs-2.md, round 3). testerlogs_review4_test.c:
those of the round-3 review (build/codex/review-testerlogs-3.md, round 4);
its --filter mode filters the generated fuzz of every schema key. The
schema (apps/hwreport/log_schema.inc) must be current with the sources
(scripts/gen_log_schema.py --check), so a new tag, key or message text
fails here; the kernel task names of scrub.c are checked against them.
testerlogs_test.c: the ZIP writer read back by the XF-6 reader, the privacy
filter fixtures, the boot selection and every failure path; the archive it
writes is opened here again with Python's zipfile (CRC of every member) and
searched for the fixtures' personal strings. testerlogs_native_test.c: the
running system's adapter (log service, older-kernel fallback, EPERM, names,
Safe Mode, atomic save, medium change, full disk, cancel)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
_spec = importlib.util.spec_from_file_location("gen_log_schema", ROOT / "scripts/gen_log_schema.py")
GEN = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(GEN)
SAN = ["-fsanitize=" + os.environ.get("CIUKI_TESTERLOGS_SANITIZERS", "address,undefined"), "-fno-sanitize-recover=undefined"]
CORE = [ROOT / "apps/hwreport/bundle.c", ROOT / "apps/hwreport/scrub.c", ROOT / "apps/hwreport/archive.c",
        *sorted((ROOT / "sdk/libzip").glob("*.c"))]
SECRETS = [b"Mario", b"mario", b"Giulia", b"STUDIO", b"ROSSI", b"192.168.1.37", b"93.184.216.34", b"00:0c:29:ab:cd:ef",
           b"rossi-casa", b"example", b"lettera", b"MARIO_USB", b"FotoVacanze", b"mare.jpg", b"Giochi", b"segreto"]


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

    def test_review4_reproductions(self):
        """Round 4: build/codex/review-testerlogs-3.md P1-1..P1-7 and P2-9, and
        the lead's items (own file names, Uninstall command lines)."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-review4-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env={**os.environ, "TMPDIR": temp})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("\n0 of ", result.stdout)
            self.assertNotIn("FAIL", result.stdout)

    def test_schema_current(self):
        """Round 4: the generated schema matches the sources (a new tag, key
        or message text, or a changed declaration, makes this fail)."""
        result = subprocess.run(["nice", "-n", "19", sys.executable, "-B", str(ROOT / "scripts/gen_log_schema.py"), "--check"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_schema_classes_match(self):
        """The value classes of scrub.c (enum ls_class) are the generator's, in order."""
        scrub = (ROOT / "apps/hwreport/scrub.c").read_text()
        body = re.search(r"enum ls_class \{(.*?)\};", scrub, re.S).group(1)
        names = [n.strip() for n in body.replace("\n", " ").split(",") if n.strip()]
        self.assertEqual(names[-1], f"LS_ENUM={GEN.ENUM_BASE}")
        self.assertEqual([n.lower().removeprefix("ls_") for n in names[:-1]], list(GEN.CLASSES))

    def test_kernel_tasks_cover_the_sources(self):
        """Every kernel task name literal is in scrub.c's kernel_tasks table
        (a task= value names the kernel's own task, not a user's program)."""
        scrub = (ROOT / "apps/hwreport/scrub.c").read_text()
        tasks = set(re.findall(r'"([a-z0-9_.-]+)"', re.search(r"kernel_tasks\[\]=\{(.*?)0\};", scrub, re.S).group(1)))
        literal_tasks = set()
        for tree in ("src/kernel", "apps", "sdk"):
            for path in (ROOT / tree).rglob("*"):
                if path.suffix not in (".c", ".h", ".inc") or not path.is_file():
                    continue
                text = path.read_text(errors="replace")
                literal_tasks.update(re.findall(r'(?:task_create_kernel|task_create_user|sys_thread_new)\(\s*"([^"]+)"', text))
        self.assertEqual(sorted(literal_tasks - tasks), [], "kernel task names missing from scrub.c kernel_tasks")

    # The fuzz: values of the wrong class for every key of every schema; none
    # of their personal parts may survive. A hardware string is the one class
    # that keeps a plain name (round 2 finding 5: a known name never replaces
    # a vendor or product field), so the bare-word values are exempt there.
    FUZZ = [("alice", ("alice",), True), ("zqxsecretzq", ("zqxsecret",), True), ('"alice says hi"', ("alice", "says"), True),
            ("alice@example.com", ("alice", "example"), False), ("192.168.7.77", ("192.168.7.77",), False),
            ("00:11:22:33:44:55", ("00:11:22:33:44:55",), False), ("C:\\Users\\alice\\Documents\\diary.doc", ("alice", "diary"), False),
            ("http://alice.example.org/x", ("alice", "example"), False), ("10.1.2.3:8080", ("10.1.2.3",), False),
            ("/CiukiOS/Users/alice/Desktop/x.exe", ("alice",), False), ("\\\\alice-pc\\share\\x", ("alice",), False)]

    def test_schema_fuzz(self):
        """Round 4: a generated fuzz of each schema: for every tag and key, a
        record with a value of the wrong class (an account name, a word no
        source writes, an e-mail, IPv4, MAC, user paths, a URL, UNC); also as
        prose and as an unknown key. Values of the wrong class never survive."""
        schema, _ = GEN.build()
        lines, checks = [], []
        for tag, entry in sorted(schema.tags.items()):
            if tag == "console":
                continue   # [console] text that is no kernel record is program output (checked below)
            prefix = "" if tag == "" else (tag + " " if tag in GEN.PREFIX_TAGS else f"[{tag}] ")
            for key, patterns in sorted(entry["keys"].items()):
                if "#" in key or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_.-]*", key):
                    continue
                hardware = any(part[0] == "S" and part[1] == "hardware" for p in patterns for part in p)
                for value, secrets, plain in self.FUZZ:
                    if plain and hardware:
                        continue
                    lines.append(f"{prefix}{key}={value}")
                    checks.append(secrets)
            for value, secrets, _ in self.FUZZ:
                lines.append(f"{prefix}{value} done")
                checks.append(secrets)
                lines.append(f"{prefix}zqxkey={value}")
                checks.append(secrets + ("zqxkey",))
        for value, secrets, _ in self.FUZZ:
            for wrapper in ("[console] ", "[user 7] ", "[blackbox] [console] "):
                lines.append(f"{wrapper}{value} sunflower")
                checks.append(secrets + ("sunflower",))
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="testerlogs-fuzz-", dir=parent) as temp:
            binary = Path(temp) / "review4"
            build(temp, ROOT / "tests/host/testerlogs_review4_test.c", binary)
            result = subprocess.run([str(binary), "--filter"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                                    env={**os.environ, "TMPDIR": temp}, check=True)
        outputs = result.stdout.split("\n")
        self.assertGreaterEqual(len(outputs), len(lines))
        leaks = [f"{line!r} -> {out!r}" for line, out, secrets in zip(lines, outputs, checks)
                 if any(secret in out for secret in secrets)]
        self.assertGreater(len(lines), 20000)
        self.assertEqual(leaks[:20], [], f"{len(leaks)} of {len(lines)} fuzz lines kept a value of the wrong class")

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
            self.assertIn("PASS collect adapter round 3", result.stdout)
            self.assertIn("PASS collect adapter round 4", result.stdout)


if __name__ == "__main__":
    unittest.main()

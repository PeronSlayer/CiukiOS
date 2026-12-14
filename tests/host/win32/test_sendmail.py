"""Private Mail Recipient PE and its actual Simple MAPI descriptor handoff."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

class SendMailTests(unittest.TestCase):
    def test_real_helper_with_mocked_provider(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="sendmail-", dir=parent) as directory:
            binary = Path(directory) / "sendmail-test"
            env = dict(os.environ, ASAN_OPTIONS=os.environ.get("ASAN_OPTIONS", "detect_leaks=1"), TMPDIR=directory)
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                "-DW32_HOST_MODEL", "-DSENDMAIL_HOST", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-I" + str(ROOT / "sdk/win32/include"),
                "-I" + str(ROOT / "src/kernel/include"), "-I" + str(ROOT / "sdk/win32/tools"),
                str(ROOT / "tests/host/win32/sendmail_test.c"),
                str(ROOT / "sdk/win32/tools/sendmail.c"), "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env=env, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")

if __name__ == "__main__":
    unittest.main()

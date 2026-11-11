"""fx-bc-st2: ST-14 ACCOUNT/OWNER recovery bindings in the production account service.

ASan/UBSan with default leak detection, as the H03 account harness.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
CORE = ("crypto", "codec", "owner", "bootstrap", "protocol", "store", "service", "migration",
        "persist", "results", "auth", "enrollment", "manifest", "checkpoint", "logon", "recovery")


class AccountRecoveryTests(unittest.TestCase):
    def test_capture_and_import(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="account-recovery-", dir=parent) as temp:
            binary = Path(temp) / "test"
            sources = ["tests/host/security/account_recovery_test.c", "tests/host/security/fake.c",
                       *[f"apps/accounts/{name}.c" for name in CORE],
                       "apps/desktop/users.c", "src/kernel/lib/sha256.c"]
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g",
                            "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined", "-I", str(ROOT / "apps/accounts"),
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *[str(ROOT / name) for name in sources], "-pthread", "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_i686(self):
        cc = ROOT / "build/tools/ciuki-sdk/bin/ciuki-cc"
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="account-recovery-i686-", dir=parent) as temp:
            for unit in ("recovery", "service"):
                subprocess.run([str(cc), "-O2", "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=4096",
                                "-I" + str(ROOT / "apps/accounts"), "-I" + str(ROOT / "apps/desktop"),
                                "-idirafter" + str(ROOT / "src/kernel/include"), "-c",
                                str(ROOT / f"apps/accounts/{unit}.c"), "-o", str(Path(temp) / f"{unit}.o")],
                               check=True)
        print("PASS i686: apps/accounts/recovery.c and service.c, 4 KiB frame limit")


if __name__ == "__main__":
    unittest.main()

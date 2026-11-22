"""fx-bc-st2: ST-14 ACCOUNT/OWNER recovery bindings in the production account service.

ASan/UBSan with default leak detection, as the H03 account harness.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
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

    def test_end_to_end(self):
        """fx-bc-st2: broker capture -> Setup offline restore -> next-start import."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="recovery-e2e-", dir=parent) as temp:
            folder = Path(temp)
            (folder / "include").mkdir()
            (folder / "include/ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
            scratch = folder / "drive"
            scratch.mkdir()
            binary = folder / "test"
            sources = ["tests/host/security/recovery_e2e_test.c", "tests/host/security/fake.c",
                       "tests/host/rename_noreplace.c",   # fx-sfix-r7: CiukiOS rename never replaces
                       *[f"apps/accounts/{name}.c" for name in (*CORE, "recovery_boot")],
                       "apps/desktop/users.c", "src/kernel/lib/sha256.c", "apps/registry/recovery.c",
                       *[f"apps/sysrecovery/{name}.c" for name in
                         ("recovery_set", "recovery_store", "recovery_capture", "recovery_files", "recovery_offline", "regcheck")],
                       *[f"sdk/libreg/{name}.c" for name in ("registry", "storage", "hardware", "transport")],
                       "apps/files/backup.c", "apps/files/model.c"]
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g",
                            "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined", "-I", str(folder / "include"), "-I", str(ROOT / "apps/accounts"),
                            "-idirafter", str(ROOT / "sdk/win32/include"),
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *[str(ROOT / name) for name in sources], "-Wl,--wrap=rename", "-pthread", "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(scratch)], capture_output=True, text=True, timeout=300)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS System Recovery end to end", result.stdout)

    def test_broker_capture(self):
        """fx-w32fix round 4: the capture through the registry broker copies the hive from its memory."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="recovery-broker-", dir=parent) as temp:
            folder = Path(temp)
            (folder / "include").mkdir()
            (folder / "include/ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
            scratch = folder / "drive"
            scratch.mkdir()
            binary = folder / "test"
            sources = ["tests/host/security/recovery_broker_test.c", "apps/registry/broker.c", "apps/registry/recovery.c",
                       *[f"apps/sysrecovery/{name}.c" for name in
                         ("recovery_set", "recovery_store", "recovery_capture", "recovery_files", "regcheck")],
                       *[f"apps/w32srv/{name}.c" for name in ("registry", "storage", "defaults", "directory")],
                       *[f"sdk/libreg/{name}.c" for name in ("registry", "storage", "hardware", "transport")],
                       "apps/files/backup.c", "apps/files/model.c", "src/kernel/lib/sha256.c"]
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g",
                            "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined", "-Wno-misleading-indentation",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(folder / "include"), "-idirafter", str(ROOT / "sdk/win32/include"),
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *[str(ROOT / name) for name in sources], "-pthread", "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(scratch)], capture_output=True, text=True, timeout=300)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("fx-w32fix recovery broker: PASS", result.stdout)

    def test_i686(self):
        # fx-w32fix round 4: $CIUKI_SDK names another installed SDK (the integration line's)
        cc = Path(os.environ.get("CIUKI_SDK", ROOT / "build/tools/ciuki-sdk")) / "bin/ciuki-cc"
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="account-recovery-i686-", dir=parent) as temp:
            for unit in ("recovery", "service", "recovery_boot", "server", "protocol"):
                subprocess.run([str(cc), "-O2", "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=4096",
                                "-I" + str(ROOT / "apps/accounts"), "-I" + str(ROOT / "apps/desktop"), "-I" + str(ROOT / "sdk/private"),
                                "-idirafter" + str(ROOT / "src/kernel/include"), "-c",
                                str(ROOT / f"apps/accounts/{unit}.c"), "-o", str(Path(temp) / f"{unit}.o")],
                               check=True)
        print("PASS i686: apps/accounts recovery, recovery_boot, service, server and protocol, 4 KiB frame limit")


if __name__ == "__main__":
    unittest.main()

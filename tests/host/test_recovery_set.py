"""ST-14 private capture, offline recovery and sequential-media interfaces."""
# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class RecoverySetTests(unittest.TestCase):
    def test_transactions(self):
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="recovery-set-", dir=out) as temp:
            binary = Path(temp) / "test"
            sanitizer = os.environ.get("CIUKI_RECOVERY_SANITIZER", "address,undefined")
            env = {**os.environ, "TMPDIR": temp}
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=" + sanitizer, "-fno-sanitize-recover=all",
                            "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/recovery_set_test.c"),
                            str(ROOT / "apps/sysrecovery/recovery_set.c"),
                            str(ROOT / "src/kernel/lib/sha256.c"), "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env=env, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")

    def test_production_store(self):
        """fx-bc-st2: manifest, recovery-set file, Setup lease/journal, REGISTRY participant."""
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="recovery-store-", dir=out) as temp:
            binary = Path(temp) / "test"
            scratch = Path(temp) / "drive"
            scratch.mkdir()
            oracle = Path(temp) / "manifest.bin"
            env = {**os.environ, "TMPDIR": temp}
            (Path(temp) / "include").mkdir()
            (Path(temp) / "include/ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki",
                                                      target_is_directory=True)
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", str(Path(temp) / "include"), "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            str(ROOT / "tests/host/recovery_store_test.c"),
                            # fx-sfix-r7: CiukiOS rename never replaces an existing file
                            str(ROOT / "tests/host/rename_noreplace.c"), "-Wl,--wrap=rename",
                            str(ROOT / "apps/sysrecovery/recovery_set.c"),
                            str(ROOT / "apps/sysrecovery/recovery_store.c"),
                            str(ROOT / "apps/sysrecovery/recovery_capture.c"),
                            str(ROOT / "apps/sysrecovery/regcheck.c"),
                            *map(str, sorted((ROOT / "sdk/libreg").glob("*.c"))),
                            str(ROOT / "src/kernel/lib/sha256.c"), "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary), str(scratch), str(oracle)], capture_output=True, text=True,
                                    env=env, timeout=120)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("recovery store: 0 failures", result.stdout)
            print(result.stdout, end="")
            # Independent layout oracle for the persistent manifest.
            b = oracle.read_bytes()
            self.assertEqual(len(b), 288)
            self.assertEqual(b[:8], b"CIUKIRSM")
            self.assertEqual(struct.unpack_from("<IIQQQQIIII", b, 8),
                             (1, 288, 0x1122334455667788, 0x99, 7, 9, 1, 2, 3, 4))
            for i in range(4):
                size, generation = struct.unpack_from("<QQ", b, 64 + 48 * i)
                self.assertEqual(generation, {1: 7, 2: 9}.get(i, 100 + i))
                self.assertGreater(size, 0)
            self.assertEqual(hashlib.sha256(b[:256]).digest(), b[256:])
            print("PASS Python independent manifest layout and SHA-256 seal oracle")

    def test_i686(self):
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="recovery-i686-", dir=out) as temp:
            # fx-w32fix round 4: $CIUKI_SDK names another installed SDK (the integration line's)
            cc = Path(os.environ.get("CIUKI_SDK", ROOT / "build/tools/ciuki-sdk")) / "bin/ciuki-cc"
            for unit in ("apps/sysrecovery/recovery_set.c", "apps/sysrecovery/recovery_store.c",
                         "apps/sysrecovery/recovery_capture.c", "apps/sysrecovery/recovery_offline.c",
                         "apps/sysrecovery/regcheck.c", "apps/registry/broker.c",
                         "apps/registry/checker.c", "apps/registry/server.c", "apps/registry/recovery.c",
                         "apps/sysrecovery/recovery_files.c", "apps/control/display.c"):
                subprocess.run([str(cc), "-O2", "-Wall", "-Wextra", "-Werror",
                                "-I" + str(ROOT / "sdk/win32/include"),
                                "-idirafter" + str(ROOT / "src/kernel/include"), "-c", str(ROOT / unit),
                                "-o", str(Path(temp) / (Path(unit).stem + ".o"))], check=True)
            flags = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
            for unit in ("apm.c", "apm_platform.c", "power_platform.c", "power_source.c", "power_quiesce.c"):
                subprocess.run(["clang", *flags, "-I", str(ROOT / "src/kernel/include"),
                                "-c", str(ROOT / "src/kernel/core" / unit),
                                "-o", str(Path(temp) / (unit + ".o"))], check=True)
            # fx-bc-st2: the REGISTRY-only ACCOUNTS 10..13 policy (call-101 subject check).
            subprocess.run(["clang", *flags, "-I", str(ROOT / "src/kernel/include"),
                            "-c", str(ROOT / "src/kernel/proc/security.c"),
                            "-o", str(Path(temp) / "security.o")], check=True)
        print("PASS i686: all new/changed recovery, registry, display, security and APM units; canonical kernel flags")


if __name__ == "__main__":
    unittest.main()

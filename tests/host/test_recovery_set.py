"""ST-14 private capture, offline recovery and sequential-media interfaces."""
# SPDX-License-Identifier: GPL-2.0-only
import os
from pathlib import Path
import runpy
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

    def test_i686(self):
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="recovery-i686-", dir=out) as temp:
            cc = ROOT / "build/tools/ciuki-sdk/bin/ciuki-cc"
            for unit in ("apps/sysrecovery/recovery_set.c", "apps/registry/broker.c",
                         "apps/registry/checker.c", "apps/registry/server.c", "apps/control/display.c"):
                subprocess.run([str(cc), "-O2", "-Wall", "-Wextra", "-Werror",
                                "-I" + str(ROOT / "sdk/win32/include"),
                                "-idirafter" + str(ROOT / "src/kernel/include"), "-c", str(ROOT / unit),
                                "-o", str(Path(temp) / (Path(unit).stem + ".o"))], check=True)
            flags = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
            for unit in ("apm.c", "apm_platform.c", "power_platform.c", "power_source.c", "power_quiesce.c"):
                subprocess.run(["clang", *flags, "-I", str(ROOT / "src/kernel/include"),
                                "-c", str(ROOT / "src/kernel/core" / unit),
                                "-o", str(Path(temp) / (unit + ".o"))], check=True)
        print("PASS i686: all new/changed recovery, registry, display and APM units; canonical kernel flags")


if __name__ == "__main__":
    unittest.main()

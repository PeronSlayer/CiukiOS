#!/usr/bin/env python3
"""fx-picfreeze round 2: the desktop's descriptor guard (apps/desktop/fd_guard.c).

Builds fd_guard_test.c with apps/desktop/fd_guard.c on the host, linked as
build_desktop.py links the desktop (-Wl,--wrap=close,--wrap=dup2; the SDK
link also wraps newlib's _close_r, which glibc does not have), with frame
pointers as ciuki-cc builds it, runs it and checks the refusal records on
stderr: role, number, caller and frame addresses and the rate limit
(8 records, then every 64th refusal).
"""
# SPDX-License-Identifier: MIT
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]


class FdGuardTests(unittest.TestCase):
    def test_guard(self):
        source = (ROOT / "apps/desktop/build_desktop.py").read_text()
        self.assertIn('"desktop": ["fd_guard.c"', source)
        self.assertIn('"-Wl,--wrap=close,--wrap=_close_r,--wrap=dup2"] if name == "desktop"', source)
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            binary = Path(directory) / "fd_guard_test"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-fno-omit-frame-pointer",   # as ciuki-cc builds the desktop
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/fd_guard_test.c"), str(ROOT / "apps/desktop/fd_guard.c"),
                            "-Wl,--wrap=close,--wrap=dup2", "-o", str(binary)], check=True)   # no _close_r in glibc
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
        print(run.stdout, end="")
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("PASS fx-picfreeze r2", run.stdout)
        records = [line for line in run.stderr.splitlines() if line.startswith("[desktop] fd-guard ")]
        pattern = re.compile(r"\[desktop\] fd-guard op=(close|dup2) fd=(\d+) from=(-?\d+) role=(display|input|output) "
                             r"caller=(0x[0-9a-f]+) frames=((?:0x[0-9a-f]+|\(nil\)),(?:0x[0-9a-f]+|\(nil\)),(?:0x[0-9a-f]+|\(nil\))) "
                             r"refused=(\d+) action=kept$")
        parsed = [pattern.match(line) for line in records]
        self.assertTrue(all(parsed), records)
        counts = [int(m.group(7)) for m in parsed]
        self.assertEqual(counts, [1, 2, 3, 4, 5, 6, 7, 8, 64, 128, 192])
        ops = [(m.group(1), m.group(4)) for m in parsed[:5]]
        self.assertEqual(ops, [("close", "output"), ("close", "output"), ("dup2", "output"),
                               ("close", "display"), ("close", "input")])
        self.assertNotEqual(parsed[2].group(3), "-1")          # dup2 names its source
        self.assertTrue(all(int(m.group(5), 16) for m in parsed))   # a caller address
        # The frame walk reaches main's caller (libc) beyond the immediate caller.
        self.assertTrue(any(m.group(6).split(",")[0] not in ("(nil)", "0x0") for m in parsed), records)


if __name__ == "__main__":
    unittest.main()

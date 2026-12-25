"""fx-updatedist: the CiukiOS Update client (apps/update/ota.c) and its agent
(apps/update/agent.c) against an in-process HTTP double and a model of the
kernel download cache (tests/host/update/ota_test.c). The release-mode run
against make_update.py output with a real key is in test_update_release.py.
No QEMU, no image build. SPDX-License-Identifier: GPL-2.0-only"""
from pathlib import Path
import datetime as dt
import os
import runpy
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host"


def build(directory: Path) -> Path:
    """Compile ota_test (ASan/UBSan) into directory; returns the binary."""
    recipe = runpy.run_path(str(ROOT / "src/kernel/lib/bearssl/build.py"))
    binary = directory / "ota_test"
    sources = [ROOT / "tests/host/update/ota_test.c", ROOT / "apps/update/ota.c", ROOT / "sdk/netsurf/port/http.c",
               ROOT / "src/kernel/fs/update_manifest.c", ROOT / "src/kernel/fs/update_delta.c",
               ROOT / "src/kernel/fs/update_sign.c", ROOT / "src/kernel/lib/sha256.c", *recipe["sources"]()]
    env = dict(os.environ, TMPDIR=str(directory))
    subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all", *recipe["flags"](),
                    "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L",
                    "-I", ROOT / "src/kernel/include", "-I", ROOT / "src/kernel/fs", "-I", ROOT / "apps/desktop",
                    "-I", ROOT / "apps/libdeskui", *recipe["includes"](kernel=False),
                    "-idirafter", ROOT / "sdk/sysroot-overlay/include",
                    *sources, "-lz", "-o", binary], check=True, cwd=ROOT, env=env, timeout=900)
    return binary


class ClientTests(unittest.TestCase):
    def test_client_and_agent(self):
        OUT.mkdir(parents=True, exist_ok=True)
        directory = Path(tempfile.mkdtemp(prefix="update-client-", dir=OUT))
        try:
            binary = build(directory)
            result = subprocess.run([binary], capture_output=True, text=True, timeout=900, cwd=ROOT,
                                    env=dict(os.environ, TMPDIR=str(directory)))
            report = (result.stdout + result.stderr)[-6000:]
            self.assertEqual(result.returncode, 0, report)
            self.assertIn("ota_test:", result.stdout)
            self.assertIn(" 0 failures", result.stdout)
            print(result.stdout[-1500:])
            for line in ("PASS ota check", "PASS ota download", "PASS ota agent", "PASS ota round 2", "PASS ota round 3",
                         "PASS ota round 5", "PASS ota round 6", "PASS ota round 7"):
                self.assertIn(line, result.stdout)
            if shutil.which("openssl"):
                self.x509_dates(binary, directory)
        finally:
            shutil.rmtree(directory, ignore_errors=True)

    def x509_dates(self, binary, directory):
        """Round 3 (finding 5): the client's validity walk (ota_tls.h ota_x509_validity) reads what OpenSSL wrote,
        UTCTime before 2050 and GeneralizedTime from 2050 (RFC 5280 4.1.2.5)."""
        for name, start, end in (("utc", "20270101000000Z", "20270108123456Z"), ("gen", "20491231000000Z", "20500102030405Z")):
            key, der = directory / f"{name}.key", directory / f"{name}.der"
            subprocess.run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", key], check=True,
                           capture_output=True, timeout=60)
            made = subprocess.run(["openssl", "req", "-x509", "-key", key, "-subj", "/CN=ciukios.com", "-outform", "DER",
                                   "-out", der, "-not_before", start, "-not_after", end], capture_output=True, timeout=60)
            if made.returncode:
                self.skipTest("openssl req has no -not_before/-not_after (OpenSSL 3.4 or later)")
            got = subprocess.run([binary, "--x509", der], capture_output=True, text=True, timeout=60)
            self.assertEqual(got.returncode, 0, got.stdout + got.stderr)
            stamp = lambda t: int(dt.datetime.strptime(t, "%Y%m%d%H%M%SZ").replace(tzinfo=dt.timezone.utc).timestamp())
            self.assertEqual(got.stdout.split(), ["validity", str(stamp(start)), str(stamp(end))])


if __name__ == "__main__":
    unittest.main()

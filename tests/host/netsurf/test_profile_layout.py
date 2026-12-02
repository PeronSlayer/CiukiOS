"""img53L: NetSurf profile paths on both profile layouts (host)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[3]


class ProfileLayoutTests(unittest.TestCase):
    def test_trust_store_profile_root(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="ns-layout-", dir=parent) as scratch:
            binary = Path(scratch) / "profile-layout"
            subprocess.run(["clang", "-std=c17", "-D_DEFAULT_SOURCE", "-D_POSIX_C_SOURCE=200809L", "-DCIUKI_HOST",
                            "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "-I" + str(ROOT / "sdk/netsurf/port"),
                            "-I" + str(ROOT / "third_party/bearssl/inc"),
                            str(ROOT / "tests/host/netsurf/profile_layout_test.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS netsurf trust store", result.stdout)

    def test_chrome_user_paths_native(self):
        # The native session's NetSurf profile and logs follow the contract
        # folders (16 Roaming, 19 user logs), as on layout 0.
        text = (ROOT / "sdk/netsurf/port/chrome.c").read_text()
        body = text[text.index("static void select_user_paths(void)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("nl_location_native_path(root)", body)
        self.assertIn("nl_name_profile_suffix(16,native)", body)
        self.assertIn("nl_name_profile_suffix(19,native)", body)

    def test_native_private_profile_option(self):
        # Preprocess the actual argument loop without CIUKI_HOST: the old
        # host-only option reached upstream getopt in the installed browser.
        text = (ROOT / "sdk/netsurf/port/chrome.c").read_text()
        body = text[text.index("    for(int i=1;i<*argc;)"):]
        body = body[:body.index("    /* Before netsurf_init")]
        native = subprocess.run(["clang", "-E", "-P", "-x", "c", "-"], input=body,
                                text=True, capture_output=True, check=True).stdout
        self.assertIn("ciuki_profile_argument(a,&profile_path)", native)
        self.assertIn("if(!profile_requested)select_user_paths()", native)


if __name__ == "__main__":
    unittest.main()

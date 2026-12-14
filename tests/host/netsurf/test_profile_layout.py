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
        text = (ROOT / "sdk/netsurf/port/chrome.c").read_text()
        paths = text[text.index("static char user_profile_path"):]
        paths = paths[:paths.index("\n#endif")]
        writer = text[text.index("static void netsurf_log(const char *line)"):]
        writer = writer[:writer.index("\n}\n") + 3]
        arguments = text[text.index("    for(int i=1;i<*argc;)"):]
        arguments = arguments[:arguments.index("    /* Before netsurf_init")]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="ns-native-paths-", dir=parent) as scratch:
            scratch = Path(scratch)
            (scratch / "chrome_paths_impl.h").write_text(paths + "\n" + writer)
            (scratch / "chrome_arguments_impl.h").write_text(
                "static int native_arguments(int *argc,char **argv) {\n" + arguments + "return 0;\n}\n")
            binary = scratch / "native-log"
            subprocess.run(["clang", "-std=c17", "-D_DEFAULT_SOURCE", "-D_POSIX_C_SOURCE=200809L",
                            "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "-I" + str(ROOT), "-I" + str(scratch),
                            str(ROOT / "tests/host/netsurf/native_profile_log_test.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(scratch / "fallback.log")], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS native NetSurf", result.stdout)

    def test_native_private_profile_option(self):
        # Preprocess the actual argument loop without CIUKI_HOST: the old
        # host-only option reached upstream getopt in the installed browser.
        text = (ROOT / "sdk/netsurf/port/chrome.c").read_text()
        body = text[text.index("    for(int i=1;i<*argc;)"):]
        body = body[:body.index("    /* Before netsurf_init")]
        native = subprocess.run(["clang", "-E", "-P", "-x", "c", "-"], input=body,
                                text=True, capture_output=True, check=True).stdout
        self.assertIn("ciuki_profile_argument(a,&profile_path)", native)


if __name__ == "__main__":
    unittest.main()

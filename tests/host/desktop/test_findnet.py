"""Find People production storage and widgets, ASan/UBSan with leaks enabled."""
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

class FindNetTests(unittest.TestCase):
    def test_people_store_and_search_window(self):
        spec = importlib.util.spec_from_file_location("findnet_deskui", ROOT / "tests/host/desktop/test_deskui.py")
        deskui = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(deskui)
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="findnet-", dir=parent) as directory:
            folder = Path(directory)
            book = folder / "address-book"
            book.mkdir()
            sources = ["tests/host/desktop/find_people_test.c", "apps/files/people.c", *deskui.TOOLKIT,
                       "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c",
                       "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"]
            binary = folder / "find-people"
            include = folder / "include"
            include.mkdir()
            (include / "ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-D_POSIX_C_SOURCE=200809L", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include"),
                            "-I", str(include), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), *deskui.ICONS.defines(),
                            *(str(ROOT / s) for s in sources), "-pthread", "-Wl,--wrap=rename", "-o", str(binary)], check=True)
            result = subprocess.run([binary, book], capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"))
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")

if __name__ == "__main__":
    unittest.main()

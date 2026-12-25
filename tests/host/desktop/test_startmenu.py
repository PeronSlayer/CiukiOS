"""fx-startmenu: the trial's Start menu after an InstallShield setup (upd13s, boot 156).

startmenu_test.c rebuilds the owner's layout (All Users groups, the user's own
Start Menu with the root shortcut "Utility Sierra", the nested installer groups
Rockstar Games\\GTAIII, Sierra\\Half-Life, Team17\\Worms Armageddon, Favorites)
with shortcuts in the bytes the Win32 IShellLink::Save writes, scans it with the
production snapshot before and after the setup's folders appear, and lists
every menu reachable from Start with the production census: the root shortcut
heads Start, every group is its own submenu, no menu offers "More... Open
Folder"; then deep nesting and the capacity fallback (only the folder that is
cut offers Open Folder).
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class StartMenuTests(unittest.TestCase):
    def test_trial_start_menu(self):
        desktop = load("startmenu_desktop", ROOT / "tests/host/desktop/test_desktop.py")
        assets = load("startmenu_assets", ROOT / "tests/host/desktop/icon_assets.py")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="startmenu-", dir=parent) as temp:
            folder = Path(temp)
            binary = folder / "startmenu"
            sources = [ROOT / "apps/desktop" / f"{n}.c" for n in ("client", "protocol", "input", "compositor", "theme", "image")]
            sources += desktop.SHELL_SOURCES
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "startmenu_test.c")]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", *assets.defines(),
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *map(str, sources), "-o", str(binary)], check=True)
            env = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_LOCALE_DIR")}
            work = folder / "disk"
            work.mkdir()
            result = subprocess.run([str(binary), str(assets.portrait()), str(work)], capture_output=True, text=True,
                                    timeout=600, env={**env, "LC_ALL": "C", "ASAN_OPTIONS": "detect_leaks=0"})
            print(result.stdout[-3000:], end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-startmenu trial Start menu", result.stdout)
            self.assertNotIn("CHECK-FAIL", result.stdout)


if __name__ == "__main__":
    unittest.main()

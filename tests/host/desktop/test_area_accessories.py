"""fx-area-accessories: the self-test program table covers every accessory and system program of the directive."""
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
DIRECTIVE_PROGRAMS = {
    "calc", "charmap", "ciuknote", "wordpad", "paint", "clipbrd", "briefcase", "cdplayer", "mplayer", "music", "mixer",
    "viewer", "mail", "telnet", "serial", "dcc", "backup", "cleanup", "defrag", "diskmgmt", "convert", "hwreport",
    "logview", "resmeter", "scandisk", "schedtask", "msconfig", "sysinfo", "sysmon", "tasks", "regedit", "printers",
    "welcome", "help"}


def table():
    text = (ROOT / "apps/desktop/selftest_programs.h").read_text()
    return re.findall(r'DESK_ST\("([A-Z]{2}-\d+)", "([a-z0-9]+)", (DESK_ST_[A-Z0-9_]+), (\d+), (\d+)\)', text)


class AreaAccessoriesSelfTest(unittest.TestCase):
    def test_directive_programs_are_all_covered_once(self):
        names = [row[1] for row in table()]
        self.assertEqual(len(names), len(set(names)), "a program appears twice")
        self.assertEqual(DIRECTIVE_PROGRAMS - set(names), set(), "directive programs without a self-test row")

    def test_rows_exist_in_the_inventory_and_bounds_are_sane(self):
        inventory = (ROOT / "docs/design/os-feature-inventory.md").read_text()
        for row, name, kind, open_ms, load_ms in table():
            self.assertRegex(inventory, r"\| %s \|" % re.escape(row), f"{name}: unknown inventory row {row}")
            self.assertTrue(1000 <= int(open_ms) <= 10000 and 100 <= int(load_ms) <= 5000, name)

    def test_every_row_resolves_to_a_launchable_program(self):
        shell = (ROOT / "apps/desktop/shell.c").read_text()
        shell_names = dict(re.findall(r'\{"([a-z0-9_]+)", [^\n]*?, "(?:programs|accessories|system-tools|communications|entertainment|games|hidden|developer)", (NULL|"[^"]*")(?:, (?:NULL|"[^"]*"))?\}', shell))  # optional sixth field: the Start-menu folder path
        tools = re.findall(r'\{"([a-z]+)", N_\("[^"]+"\), "--disk-tool=\1"\}', (ROOT / "apps/files/disk_tools.h").read_text())
        spec = importlib.util.spec_from_file_location("area_build", ROOT / "apps/desktop/build_desktop.py")
        build = importlib.util.module_from_spec(spec); spec.loader.exec_module(build)
        for row, name, kind, _open, _load in table():
            if kind == "DESK_ST_NATIVE":
                self.assertIn(name, shell_names, f"{name}: not in the shell catalogue")
                self.assertIn(shell_names[name], ("NULL",), f"{name}: native row but the shell launches a Win32 target")
                self.assertIn(name, build.PROGRAMS, f"{name}: not built")
            elif kind == "DESK_ST_WIN32":
                self.assertIn(name, shell_names)
                self.assertNotEqual(shell_names[name], "NULL", f"{name}: Win32 row without a target")
            else:
                self.assertEqual(kind, "DESK_ST_DISK_TOOL")
                self.assertIn(name, tools, f"{name}: not a Files disk tool")


if __name__ == "__main__":
    unittest.main()

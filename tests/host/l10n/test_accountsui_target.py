"""Compile changed UI units with the production i686 ABI and 4 KiB frame cap."""
# SPDX-License-Identifier: MIT
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class AccountsUITarget(unittest.TestCase):
    def test_i686_frames(self):
        sdk = Path(os.environ.get("CIUKI_SDK", ROOT / "build/tools/ciuki-sdk"))
        manifest = json.loads((sdk / "manifest.json").read_text())
        compiler = manifest["tools"]["clang"]["path"]
        resource = subprocess.check_output([compiler, "-print-resource-dir"], text=True).strip()
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="accountsui-target-", dir=parent) as temp:
            flags = [compiler, *manifest["flags"], "--sysroot=" + str(sdk / "sysroot"), "-nostdinc",
                     "-isystem", str(sdk / "sysroot/include"), "-isystem", resource + "/include",
                     "-I" + str(ROOT / "sdk/sysroot-overlay/include"), "-include", str(ROOT / "src/kernel/include/ciuki/abi.h"),
                     "-idirafter" + str(ROOT / "src/kernel/include"), "-I" + str(ROOT / "sdk/win32/include"),
                     "-I" + str(ROOT / "apps/desktop"), "-Wframe-larger-than=4096", "-Werror"]
            for source in ("apps/control/app.c", "apps/control/main.c", "apps/tasks/view.c", "apps/files/app.c",
                           "apps/libdeskui/widgets.c", "apps/libdeskui/dialog.c", "apps/libdeskui/commdlg.c"):
                subprocess.run([*flags, "-c", str(ROOT / source), "-o", str(Path(temp) / (source.replace("/", "_") + ".o"))],
                               check=True, env={**os.environ, "TMPDIR": temp})
                print("PASS i686 / 4096-byte frame:", source)

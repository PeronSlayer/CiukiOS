"""Compile touched kernel/app units with production target flags; no image build.

The installed SDK is read-only. Inject the canonical ABI ahead of its cached
copy, and write every object to this worktree's host-test directory.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/diskmgmt-target"
SDK = ROOT / "build/tools/ciuki-sdk"
OUT.mkdir(parents=True, exist_ok=True)
env = dict(os.environ, TMPDIR=str(OUT), PYTHONDONTWRITEBYTECODE="1")
manifest = json.loads((SDK / "manifest.json").read_text())
clang = manifest["tools"]["clang"]["path"]
resource = subprocess.check_output([clang, "-print-resource-dir"], text=True).strip()
base = [clang, *manifest["flags"], "--sysroot=" + str(SDK / "sysroot"), "-nostdinc", "-isystem", str(SDK / "sysroot/include"), "-isystem", resource + "/include", "-include", str(ROOT / "src/kernel/include/ciuki/abi.h"), "-idirafter" + str(ROOT / "src/kernel/include"), "-I", str(ROOT / "sdk/libdisk/include"), "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "sdk/win32/include"), "-O2", "-Wall", "-Wextra", "-Werror"]
sources = ["apps/systools/diskmgmt_main.c", "apps/systools/diskmgmt_model.c", "apps/systools/diskmgmt_view.c", "apps/files/app.c", "apps/terminal/main.c", "apps/terminal/disktools.c", "apps/terminal/format.c", "apps/control/app.c", "apps/control/main.c", "apps/desktop/shell.c", "apps/desktop/client.c", "apps/desktop/compositor.c", "sdk/libdisk/disk.c", "sdk/libdisk/format.c", "sdk/libdisk/native.c", "sdk/libdisk/sha256.c"]
for source in sources:
    obj = OUT / (source.replace("/", "_") + ".o")
    subprocess.run([*base, "-c", str(ROOT / source), "-o", str(obj)], check=True, env=env)
spec = importlib.util.spec_from_file_location("diskmgmt_kernel", ROOT / "scripts/build_kernel.py")
kernel = importlib.util.module_from_spec(spec)
spec.loader.exec_module(kernel)
for source in ("src/kernel/fs/disklease.c", "src/kernel/fs/mount.c", "src/kernel/fs/fat.c", "src/kernel/fs/vfs.c", "src/kernel/proc/posixpath.c", "src/kernel/drivers/disk_dev.c", "src/kernel/drivers/media_dev.c"):
    obj = OUT / (source.replace("/", "_") + ".o")
    subprocess.run([clang, *kernel.CFLAGS, "-I", str(ROOT / "src/kernel/include"), "-c", str(ROOT / source), "-o", str(obj)], check=True, env=env)
print(f"PASS production i686 compilation: {len(sources)} app/SDK units and 7 kernel units (canonical frame limits)")

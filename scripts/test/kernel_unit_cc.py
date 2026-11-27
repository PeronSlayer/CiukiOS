#!/usr/bin/env python3
"""fx-kmod: compile kernel C files with scripts/build_kernel.py's flags
(i686, freestanding, -Werror, 4 KiB frame limit), as the canonical build does
for core/drivers/fs/... units. Usage: kernel_unit_cc.py <file.c>... (objects go to
build/host/kmod/kcc/). Exit status is clang's."""
import runpy, subprocess, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "src/kernel"
sys.dont_write_bytecode = True
bk = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))
lwip = runpy.run_path(str(SRC / "net/lwip/build.py"))
inc = lwip["includes"](lwip["source"]())
out = ROOT / "build/host/kmod/kcc"; out.mkdir(parents=True, exist_ok=True)
status = 0
for f in sys.argv[1:]:
    c = Path(f).resolve()
    o = out / (c.parent.name + "_" + c.stem + ".o")
    cmd = ["clang", *bk["CFLAGS"], *inc, "-I", str(SRC / "net/lwip/libc"), *bk["frame_flags"](c),
           '-DCIUKI_BUILD_ID="kmod-check"', '-DCIUKI_BUILD_HEX8="00000000"', '-DCIUKI_VERSION="0.0.0"',
           '-DCIUKI_VERSION_FULL="0.0.0"', "-DCIUKI_BUILD_EPOCH=0LL", "-DCIUKI_BUILD_NUMBER=0",
           "-DCIUKI_BUILD_DIRTY=1", "-I", str(SRC / "include"), "-c", str(c), "-o", str(o)]
    r = subprocess.run(cmd)
    print(f"kcc {c.relative_to(ROOT)} exit={r.returncode}")
    status = status or r.returncode
sys.exit(status)

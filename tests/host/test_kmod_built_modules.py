#!/usr/bin/env python3
"""fx-kmod K2: every module of a kernel build through the real loader core.

docs/design/kernel-modules.md KM9 steps 6-11 and KM14 step 4. The kernel
build (scripts/build_kernel.py) checks each module with the Python mirror of
the loader rules (scripts/kmod_build.py); this test runs the C loader the
kernel itself uses (core/kmod_elf.c, core/kmod_manifest.c) over the same
files, with the build's manifest.bin, its generated kmod_schemas.c and its
export list (exports.tsv: names, versions, kinds; synthetic addresses), so a
disagreement between the build and the loader fails on the host instead of
at boot (reason=import_version, layout, schema or meta). The C program is
tests/host/kmod_modules_test.c: step 4 (size and SHA-256), steps 6-11, and
per provider the mutated manifests the meta agreement must refuse.

The build output directory is KMOD_BUILD_OUT (a `build_kernel.py --out`
directory, or build/f0 after `make build-full`): <dir>/modules/*.CKM,
<dir>/modules/manifest.bin, <dir>/modules/exports.tsv and
<dir>/kmod-generated/kmod_schemas.c. SPDX-License-Identifier: GPL-2.0-only
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CODE_BASE, DATA_BASE = 0xC0100000, 0xC0800000


def build_dir() -> Path:
    return Path(os.environ.get("KMOD_BUILD_OUT", ROOT / "build/f0"))


def exports_header(tsv: Path) -> str:
    """modules_exports.h: KMOD_HOST_EXPORT lines in strcmp order (the loader's
    binary search compares bytes), and the two table versions."""
    versions, rows = {}, []
    for line in tsv.read_text().splitlines():
        if line.startswith("# kmod_exports_version="):
            for part in line[2:].split():
                k, v = part.split("=")
                versions[k] = int(v, 16)
            continue
        if not line or line.startswith("#"):
            continue
        name, version, kind = line.split("\t")[:3]
        rows.append((name.encode(), name, int(version, 16), kind))
    rows.sort()
    out = [f"#define KMOD_HOST_EXPORTS_VERSION 0x{versions['kmod_exports_version']:08x}u",
           f"#define KMOD_HOST_LAYOUT_VERSION 0x{versions['kmod_layout_version']:08x}u"]
    code = data = 0
    for _, name, version, kind in rows:
        if kind == "code":
            addr, code = CODE_BASE + 16 * code, code + 1
            k = "CKM_EXPORT_CODE"
        else:
            addr, data = DATA_BASE + 16 * data, data + 1
            k = "CKM_EXPORT_DATA"
        out.append(f'KMOD_HOST_EXPORT("{name}", 0x{addr:08x}u, 0x{version:08x}u, {k})')
    return "\n".join(out) + "\n"


class BuiltModules(unittest.TestCase):
    def test_every_module_loads(self):
        out = build_dir()
        mods = out / "modules"
        if not (mods / "manifest.bin").is_file():
            self.skipTest(f"no kernel build output in {out} (set KMOD_BUILD_OUT)")
        ckms = sorted(p.name for p in mods.glob("*.CKM"))
        self.assertTrue(ckms, "the build produced no module")
        work = Path(os.environ.get("TMPDIR", ROOT / "build/host"))
        work.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=work) as tmp:
            tmp = Path(tmp)
            (tmp / "modules_exports.h").write_text(exports_header(mods / "exports.tsv"))
            binary = tmp / "kmod_modules_test"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(tmp),
                            str(ROOT / "tests/host/kmod_modules_test.c"), str(ROOT / "src/kernel/lib/sha256.c"),
                            str(out / "kmod-generated/kmod_schemas.c"), "-o", str(binary)], check=True)
            r = subprocess.run([str(binary), str(out)], capture_output=True, text=True,
                               env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})
        print(r.stdout, end="")
        self.assertEqual(r.returncode, 0, r.stdout[-6000:] + r.stderr[-3000:])
        loaded = [line.split()[1] for line in r.stdout.splitlines()
                  if line.startswith("module ") and line.endswith("loaded, meta agrees")]
        self.assertEqual(sorted(loaded), ckms, "every .CKM in the build is a manifest module and loads")


if __name__ == "__main__":
    unittest.main()

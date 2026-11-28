#!/usr/bin/env python3
"""fx-kmod K1: build the loader fixture module FIXTURE.CKM the way the
canonical build makes a module (docs/design/kernel-modules.md KM2, KM14
step 3): kernel CFLAGS, ld.lld -m elf_i386 -r, debug/.comment/.note/
.llvm_addrsig dropped, every global but ckm_module localized, .ckm.meta
moved to a non-allocated section and both version formats stamped from
fixture_exports.h (59-, 60-, 61- and 200-byte import names).
Usage: make_fixture.py <out-dir>."""
import re, runpy, struct, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.dont_write_bytecode = True


def run(cmd):
    subprocess.run([str(c) for c in cmd], check=True)


def main(out: Path) -> int:
    out.mkdir(parents=True, exist_ok=True)
    cflags = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
    obj, rel, meta = out / "fixture_module.o", out / "fixture.r.o", out / "fixture.meta"
    run(["clang", *cflags, "-I", ROOT / "src/kernel/include", "-c", HERE / "fixture_module.c", "-o", obj])
    run(["ld.lld", "-m", "elf_i386", "-r", "-o", rel, obj])
    run(["llvm-objcopy", "--strip-debug", "--remove-section=.comment", "--remove-section=.note*",
         "--remove-section=.llvm_addrsig", "--keep-global-symbol=ckm_module", rel])
    run(["llvm-objcopy", "--dump-section", f".ckm.meta={meta}", rel])
    run(["llvm-objcopy", "--remove-section=.ckm.meta", "--remove-section=.rel.ckm.meta", rel])
    exports = {}
    for line in (HERE / "fixture_exports.h").read_text().splitlines():
        m = re.match(r"KMOD_FIXTURE_EXPORT\((\w+),\s*(0x[0-9a-f]+)u,\s*(0x[0-9a-f]+)u", line)
        if m:
            exports[m.group(1)] = int(m.group(3), 16)
    undefined = subprocess.run(["llvm-nm", "--undefined-only", "--format=just-symbols", str(rel)],
                               capture_output=True, text=True, check=True).stdout.split()
    versions, extended = out / "fixture.versions", out / "fixture.versions_ext"
    records, ext_records = b"", b""
    for name in sorted(undefined):
        if name not in exports:
            raise SystemExit(f"fixture import {name} is not in fixture_exports.h")
        if len(name.encode()) < 60:
            records += struct.pack("<I60s", exports[name], name.encode())
        else:
            ext_records += struct.pack("<I", exports[name]) + name.encode() + b"\0"
    versions.write_bytes(records)
    extended.write_bytes(ext_records)
    ckm = out / "FIXTURE.CKM"
    run(["llvm-objcopy", "--add-section", f".ckm.meta={meta}", "--add-section", f".ckm.versions={versions}",
         "--add-section", f".ckm.versions_ext={extended}", rel, ckm])
    print(f"fixture: {ckm} ({ckm.stat().st_size} bytes), imports {sorted(undefined)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(Path(sys.argv[1])))

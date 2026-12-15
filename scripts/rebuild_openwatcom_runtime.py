#!/usr/bin/env python3
"""Rebuild the mapped DOS C libraries from a CD runtime subset, without binary libraries.

Only pinned compiler/assembler/librarian executables are copied into the work
directory. Headers, aliases and every object/library are built from source.
The upstream makefiles choose the component libraries; their actual makefile
and OMF dependency records provide the input-closure evidence.
"""
# SPDX-License-Identifier: GPL-2.0-only
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess

import openwatcom_runtime as runtime
import release_rebuild_check as rebuild
import toolchain_prerequisites as prerequisites

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ("wcc", "wcc386", "wasm", "wlib", "wmake")


def omf_dependencies(data):
    """Watcom/Borland COMENT E9: flags, class, DOS time/date, length, name.

    Format and end marker follow upstream bld/wmake/c/mautoomf.c.
    """
    offset = 0
    while offset < len(data):
        if offset + 3 > len(data):
            raise ValueError("truncated OMF record")
        kind, size = struct.unpack_from("<BH", data, offset)
        record = data[offset + 3:offset + 3 + size]
        if len(record) != size or size == 0:
            raise ValueError("truncated OMF body")
        offset += 3 + size
        if kind == 0x88 and len(record) > 7 and record[1] == 0xE9:
            length = record[6]
            if length + 8 != len(record):
                raise ValueError("invalid OMF dependency length")
            yield record[7:7 + length].decode()


def build(archive, compiler, output, version, *, root=ROOT, omit=()):
    """A fresh subset-only build. omit is used by negative dependency tests."""
    spec, pin = runtime.load(root, version)
    if not prerequisites.matches(archive, pin["runtime_archive"]):
        raise ValueError(f"runtime archive pin mismatch: {archive}")
    output.mkdir(parents=True, exist_ok=False)
    source, tools, helper = output / "source", output / "tools/binl64", output / "helpers"
    source.mkdir()
    tools.mkdir(parents=True)
    helper.mkdir()
    rebuild.extract_source(archive, source)
    metadata = json.loads((source / "RUNTIME.json").read_text())
    for name, digest in metadata["files"].items():
        if rebuild.sha256(source / name) != digest:
            raise ValueError(f"runtime member mismatch: {name}")
    for name in omit:
        (source / str(prerequisites.safe_path(name))).unlink()
    compiler_pin = json.loads((root / "config/openwatcom-v2.json").read_text())
    for name in TOOLS:
        path = "binl64/" + name
        if not prerequisites.matches(compiler / path, compiler_pin["used_files"][path]):
            raise ValueError(f"runtime compiler mismatch: {path}")
        shutil.copyfile(compiler / path, tools / name)
        (tools / name).chmod(0o755)
    # No compiler h/, lib286/ or lib386/ is installed or put on a search path.
    env = dict(PATH=f"{helper}:{source / 'build/binbuild'}:{source / 'build'}:"
                    f"{source / 'bat'}:{tools}:/usr/bin:/bin",
               HOME=str(output), TMPDIR=str(output), LC_ALL="C", TZ="UTC", SOURCE_DATE_EPOCH=str(spec["epoch"]),
               OWROOT=str(source), WATCOM=str(tools.parent), DWATCOM=str(tools.parent),
               DEVDIR=str(source / "bld"), BUILD_PLATFORM="linux386", BLD_VER="19",
               DEFAULT_WINDOWING="0", DEBUG_BUILD="0", OWTOOLS="WATCOM", OWTOOLSVER="1300",
               OWOBJDIR="binbuild", OWBLDVER="20", OWBLDVERSTR="2.0", OWBLDVERTOOL="1300")
    inputs = set()
    commands = []
    log = output / "build.log"

    def run(args, cwd=source):
        commands.append(dict(cwd=cwd.relative_to(source).as_posix(), argv=args))
        result = subprocess.run(args, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        with log.open("ab") as stream:
            stream.write((repr(commands[-1]) + "\n").encode() + result.stdout)
        if result.returncode:
            raise ValueError(f"runtime build failed in {cwd.relative_to(source)}: "
                             + result.stdout.decode(errors="replace")[-4000:])
        return result.stdout.decode(errors="replace")

    def admit(name, cwd):
        path = (cwd / name).resolve()
        if not path.is_relative_to(source) or not path.is_file():
            raise ValueError(f"runtime dependency outside subset or missing: {path}")
        inputs.add(path.relative_to(source).as_posix())

    # GCC bootstraps the same helpers used by the upstream runtime recipes.
    # Build wmake and builder too: the shipped build.sh preboot must work.
    if version == "2.0":
        boot_env = env.copy()
        gcc_version = subprocess.check_output(["gcc", "-dumpversion"], text=True).strip().split(".")[0]
        env.update(OWTOOLS="GCC", OWTOOLSVER=gcc_version, CC="gcc -std=gnu99 -MMD")
        run(["bash", "build.sh", "preboot"])
        for name in ("wmake", "builder"):
            if not (source / "build/binbuild" / name).is_file():
                raise ValueError(f"upstream preboot omitted {name}; see build/binbuild/bootx.log")
        env = boot_env
        shutil.copyfile(source / "bld/wmake/binbuild/wsplice.exe", helper / "wsplice")
        (helper / "wsplice").chmod(0o755)
    else:
        # The 1.9 bootstrap wmake assumes a 32-bit host. Its splice generator
        # works natively; the pinned 2.0 wmake reads the unchanged 1.9 makefiles.
        objects = []
        for name in ("bld/builder/c/wsplice.c", "bld/watcom/c/clibext.c"):
            obj = helper / (Path(name).stem + ".o")
            run(["gcc", "-std=gnu99", "-D__UNIX__", "-MMD", "-I", "bld/watcom/h",
                 "-c", name, "-o", str(obj)])
            objects.append(str(obj))
        run(["gcc", *objects, "-o", str(helper / "wsplice")])
    run(["gcc", "-std=gnu99", "-D__UNIX__", "-MMD", "bld/lib_misc/c/aliasgen.c", "-o", str(helper / "aliasgen")])
    graph = helper / "graph.mak"
    graph.write_text("!include makefile\nciuki_runtime_graph : .SYMBOLIC\n"
                     "    @echo CIUKI_MAKEFILES=$(__MAKEFILES__)\n"
                     "    @echo CIUKI_LIBS=$(libs)\n")

    def make(directory, args=(), *, default=False, dump=False):
        command = ["wmake", "-h", *args]
        if dump:
            command += ["-f", str(graph), "ciuki_runtime_graph"]
        elif not default:
            command += ["all"]
        text = run(command, directory)
        if dump:
            match = re.search(r"^CIUKI_MAKEFILES=(.*)$", text, re.M)
            if not match:
                raise ValueError(f"no makefile closure in {directory}")
            for name in match[1].split():
                if Path(name) != graph:
                    admit(name, directory)
        return text

    make(source / "bld/hdr/dos")
    alias = source / "bld/clib/alias"
    (alias / "a").mkdir(exist_ok=True)
    make(alias / "gen", default=True)
    outputs = {}
    for library in spec["libraries"]:
        target = "msdos.086/ms" if library == "lib286/dos/clibs.lib" else "msdos.386/ms_r"
        merge = source / "bld/clib/library" / target
        if version == "2.0":
            flags = ["cc_386=*wcc386", "as_386=*wasm", "librarian_386=*wlib"]
        else:
            # Only obsolete assembler diagnostics and two new 2.0 warnings
            # differ; retain the upstream code, ABI, CPU and optimization flags.
            cpu = "086" if target.endswith("/ms") else "386"
            flags = ["as=*wasm", "librarian=*wlib", "sw_a_" + cpu + "=-fpc" +
                     ("-0" if cpu == "086" else "") + " -w4", "extra_c_flags=-wcd=303 -wcd=309"]
        text = make(merge, flags, dump=True)
        match = re.search(r"^CIUKI_LIBS=(.*)$", text, re.M)
        if not match or not match[1].strip() or "$" in match[1]:
            raise ValueError(f"unresolved runtime library graph: {merge}")
        for name in match[1].split():
            directory = (merge / name).resolve().parent
            if not directory.is_relative_to(source) or not (directory / "makefile").is_file():
                raise ValueError(f"missing runtime component makefile: {directory}")
            make(directory, flags)
            make(directory, flags, dump=True)
        make(merge, flags)
        path = merge / Path(library).name
        if not path.is_file() or path.stat().st_size < 100000:
            raise ValueError(f"runtime library absent or implausibly small: {path}")
        outputs[library] = dict(path=path.relative_to(output).as_posix(), sha256=rebuild.sha256(path), size=path.stat().st_size)
    for path in (source / "bld/clib").rglob("*.obj"):
        for name in omf_dependencies(path.read_bytes()):
            admit(name, path.parent)
    # Native generator dependencies from GCC, excluding its system headers.
    for base in (source / "bld/wmake/binbuild", source / "bld/builder/binbuild", helper):
        for path in base.glob("*.d"):
            value = path.read_text().replace("\\\n", " ").split(":", 1)[1]
            cwd = source if base == helper else base
            for name in value.split():
                admit(name, cwd)
    if version == "2.0" and "bld/d16api/include/dos16.h" not in inputs:
        raise ValueError("DOS32 hook387 did not record its DOS16 dependency")
    evidence = dict(version=version, source_archive_sha256=rebuild.sha256(archive),
                    compiler_source_version="2.0", binary_runtime_inputs=[], libraries=outputs,
                    source_inputs={n: rebuild.sha256(source / n) for n in sorted(inputs) if n in metadata["files"]},
                    generated_inputs=sorted(inputs - metadata["files"].keys()), commands=commands)
    (output / "evidence.json").write_text(json.dumps(evidence, indent=2) + "\n")
    return evidence


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--version", choices=("1.9", "2.0"), required=True)
    args = parser.parse_args()
    print(json.dumps(build(args.archive.resolve(), args.compiler.resolve(), args.output.resolve(), args.version), indent=2))

#!/usr/bin/env python3
"""fx-gpuplat round 2: the one object linker of the unmodified-upstream ports
(docs/design/gpu-platform-complete.md, sections 4.1 and 5).

Every port that compiles upstream units unchanged against a service header
links them into one relocatable object whose only global names are its seam
(the five identical ``combine()`` copies of drivers/agp, radeon2d/mesa,
mach64/mesa, nv2d/mesa and tdfx/linux do exactly that). This module is that
step once:

- ``combine(run, objects, output, exports)``: relocatable link, then only
  the symbols matching ``exports`` (fnmatch wildcards) stay global.

The shared Linux DRM layer (src/kernel/drivers/video/linuxdrm) is a library
that whole Linux modules link against, so its Linux names (drm_gem_*,
dma_fence_*, idr_*, ...) must stay reachable for them without ever meeting
a kernel symbol or another port's private copy of the same Linux name:

- ``combine_library(run, objects, output, seam)``: relocatable link; the
  seam names (``linuxdrm_*``) stay as they are, every other defined global
  is renamed to ``linuxdrm__<name>`` and stays global. Returns the renamed
  names (written to ``<output>.symbols``).
- ``combine_module(run, objects, output, exports, library_symbols)``: a
  whole module's relocatable link; its references to the library's names
  are renamed the same way, then only ``exports`` stay global.

The kernel link then sees the library once, under its own namespace.
``run`` executes one command (list of str); ``nm`` lists symbols.
"""
# SPDX-License-Identifier: GPL-2.0-only
from __future__ import annotations

import fnmatch
import subprocess
from pathlib import Path

LINKER = ("ld.lld", "-m", "elf_i386")
OBJCOPY = "llvm-objcopy"
NM = "llvm-nm"
NAMESPACE = "linuxdrm__"
# Toolchain-internal globals (sanitizer instrumentation of the host tests)
# are never part of a layer's interface: not renamed, never a clash.
TOOLCHAIN = ("__asan", "___asan", "__odr_asan", "__ubsan", "__sanitizer", "__lsan", "__sancov")


def _toolchain(name: str) -> bool:
    return name.startswith(TOOLCHAIN)


def _relocatable(run, objects, output: Path, linker=LINKER) -> Path:
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    return whole


def _symbols(path: Path, *flags: str, nm=NM) -> list[str]:
    out = subprocess.run([nm, *flags, str(path)], capture_output=True, text=True, check=True).stdout
    return sorted({line.split()[-1] for line in out.splitlines() if line.strip()})


def defined_globals(path: Path, nm=NM) -> list[str]:
    return _symbols(path, "--defined-only", "-g", nm=nm)


def undefined(path: Path, nm=NM) -> list[str]:
    return _symbols(path, "-u", nm=nm)


def combine(run, objects, output: Path, exports, linker=LINKER, objcopy=OBJCOPY) -> Path:
    """Relocatable link; only the names matching ``exports`` stay global."""
    output = Path(output)
    whole = _relocatable(run, objects, output, linker)
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in exports), str(whole), str(output)])
    whole.unlink()
    return output


def combine_library(run, objects, output: Path, seam=("linuxdrm_*",), linker=LINKER, objcopy=OBJCOPY,
                    nm=NM) -> list[str]:
    """Relocatable link of the shared layer: seam names kept, every other
    defined global renamed into the linuxdrm__ namespace (still global)."""
    output = Path(output)
    whole = _relocatable(run, objects, output, linker)
    renamed = [name for name in defined_globals(whole, nm)
               if not _toolchain(name) and not any(fnmatch.fnmatchcase(name, pattern) for pattern in seam)]
    table = output.with_suffix(".redefine")
    table.write_text("".join(f"{name} {NAMESPACE}{name}\n" for name in renamed))
    run([objcopy, f"--redefine-syms={table}", str(whole), str(output)])
    whole.unlink()
    table.unlink()
    output.with_suffix(".symbols").write_text("".join(f"{name}\n" for name in renamed))
    return renamed


def library_symbols(output: Path) -> list[str]:
    """The names combine_library renamed for ``output``."""
    return [line for line in Path(output).with_suffix(".symbols").read_text().split("\n") if line]


def combine_module(run, objects, output: Path, exports, library: list[str], linker=LINKER, objcopy=OBJCOPY,
                   nm=NM) -> Path:
    """Relocatable link of a whole module against the shared layer: its
    references to the layer's names take the namespace; only ``exports``
    (and the undefined references) stay global."""
    output = Path(output)
    whole = _relocatable(run, objects, output, linker)
    wanted = set(library)
    clash = [name for name in defined_globals(whole, nm) if name in wanted]
    if clash:
        whole.unlink()
        raise SystemExit(f"{output.name}: the module defines names of the shared layer: {clash[:8]}")
    refs = [name for name in undefined(whole, nm) if name in wanted]
    renamed = output.with_suffix(".renamed.o")
    if refs:
        table = output.with_suffix(".redefine")
        table.write_text("".join(f"{name} {NAMESPACE}{name}\n" for name in refs))
        run([objcopy, f"--redefine-syms={table}", str(whole), str(renamed)])
        table.unlink()
        whole.unlink()
    else:
        whole.rename(renamed)
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in exports), str(renamed), str(output)])
    renamed.unlink()
    return output

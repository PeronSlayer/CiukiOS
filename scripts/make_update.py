#!/usr/bin/env python3
"""fx-ota: CiukiOS update packages (.cup) on the development PC.

  make_update.py keygen [--key legacy/local/update-key/update-private.pem]
      Generate the ECDSA P-256 signing key (private, untracked) and write its
      public half to config/update-public-key.pem and
      src/kernel/include/ciuki/update_key.h (both tracked, replaced together).
  make_update.py build --base <build-manifest.json|ciukios.img> --image build/f0/ciukios.img
                       [--out build/f0/update/<version>.cup] [--key ...] [--base-image-sha256 HEX]
                       [--base-image <installed ciukios.img>] [--delta auto|always|never]
                       [--delta-threshold 0.5] [--budget BYTES [--rollback-bytes N] [--cluster-bytes 4096]]
                       [--free-bytes BYTES]
      Diff the canonical build (its build-manifest.json beside the image)
      against the base image's file set, extract the changed system files
      from the image with mcopy, write and sign the package, then verify it
      with the public key (openssl dgst -verify).
      fx-delta-update: a replaced file whose base bytes are known (--base is
      an image, or --base-image) ships as a CDL1 delta (`file patch`, cup=2)
      when the delta is below --delta-threshold of the file; `auto` emits
      patches only when the installed kernel reads them ("patch=cdl1" in its
      VMM.ELF). --budget (free bytes of the system volume before the upload)
      splits the update automatically into packages that each fit the
      kernel's own space check: the code (kernel, programs, services) stays
      in the first package, data trees (DEFERRABLE) move to later ones;
      each part gets <out>-<k>of<n>.cup and <out>-<k>of<n>.state.json (the
      next part's --base). --max-part-bytes also splits by complete package
      size (default: installed agent's limit; 32 MiB through img48 or when
      base bytes are unknown). A package-stream=u32 agent accepts containers
      up to 4,294,967,295 bytes subject to volume space and manifest limits.
      --defer keeps selected base data as before.
      Every build prints its conservative staging space requirement, including
      the uploaded package. --free-bytes refuses a plan exceeding that available
      space before writing any package; --budget separately requests splitting.
  make_update.py inspect <package.cup> [--pub config/update-public-key.pem] [--base-image ciukios.img]
      Print the manifest and verify the signature and every payload hash
      (with --base-image, also every patch's result).
  make_update.py soundfont --base <installed manifest|image> --out <optional.cup>
                          [--base-image <installed image>] [--folder <prepared banks>] [--free-bytes N]
      Build the separate signed optional full FluidR3 bank payload, preserving
      SFC identity and MIDI preferences. Normal OS updates leave it untouched.
  make_update.py serve [--dir build/f0/update] [--bind 0.0.0.0] [--port 8080]
      Plain HTTP on the LAN (http.server) for a CiukiOS that fetches by URL;
      the trial cycle (scripts/ciuki_deploy.py) copies packages over scp.
  make_update.py feed-init --channel beta --out <dir> --sequence N (--previous-feed F | --first-release) [--key ...]
      The first, header-only signed feed of a channel with no earlier release
      (computers installed from its ISO read "up to date"). Without an
      earlier feed --first-release is required, and refused when
      <dir>/states/releases.json (the release record) lists a release of
      the channel.
  make_update.py release --release release.json --notes notes.txt --out <dir> --sequence N
                         [--previous-feed <published feed.txt>] [--force] [--key ...]
      Per-release packages, the signed feed, notes and site.json under
      <dir>/updates/<channel>/ (only that tree is uploaded; <dir>/states/
      stays local). The sequence must exceed every earlier feed (the
      --previous-feed and a feed.txt in --out; --force does not bypass it),
      and every from_identity and to_identity of the previous feed must have
      a package (or be the new release's own target). Each signed feed adds a
      row to <dir>/states/releases.json.
  make_update.py feed-resign --feed <feed.txt> --sequence N [--valid-days 90]
      Renew a feed's sequence and expiry and sign it again.
  Every signing command checks first that the --key file exists.

Package layout (docs/design/ciukios-update.md 3.1; src/kernel/include/ciuki/update.h):
  "CUP1" | u32 manifest bytes | u32 signature bytes | u32 payload bytes |
  manifest text | DER ECDSA signature of SHA-256(manifest) | files' bytes (patches: their deltas) in order.
CDL1 delta (fs/update_delta.c, docs/design/ciukios-update.md 3.4):
  "CDL1" | u32 base bytes | u32 target bytes | u32 ops | ops; op = u32 word
  (bit 31 COPY, bits 0-30 length) + COPY: u32 base offset / ADD: the literal bytes.
Normal update manifests list system payloads and identity records. The explicit
soundfont command alone adds the optional full bank outside the SFC baseline.
"""
# SPDX-License-Identifier: GPL-2.0-only
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import html
import http.server
import importlib.util
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path
from functools import lru_cache

ROOT = Path(__file__).resolve().parent.parent
STOCK_PROGRAM_PATHS = tuple(row["path"].casefold() for row in
                            json.loads((ROOT / "config/stockapps.json").read_text())["programs"])
DEFAULT_KEY = ROOT / "legacy/local/update-key/update-private.pem"
PUBLIC_PEM = ROOT / "config/update-public-key.pem"
PUBLIC_HEADER = ROOT / "src/kernel/include/ciuki/update_key.h"
MAGIC = b"CUP1"
HEADER = struct.Struct("<4sIII")
# The mandatory baseline, exactly scripts/build_image.py SFC_INCLUDE.
INCLUDE = ("/system/tests/demo", "/system/tests/gfxdemo", "/system/tests/libc_smoke", "/system/tests/sectest", "/programs/", "/system/vmm.elf", "/system/fatresz", "/system/modules/", "/system/fonts/", "/system/icons/", "/system/assets/",
           "/system/hwids/", "/system/rescue/", "/system/cursors/", "/system/sounds/", "/system/win32/", "/system/netsurf/",
           "/system/wallpapers/", "/system/firmware/", "/windows/system/", "/windows/fonts/", "/windows/cdplayer.exe",
           "/windows/dialer.exe", "/system/services/", "/windows/command/", "/system/locale/", "/system/dos/bases/",
           "/system/areatest/", "/system/win16/", "/windows/hh.exe", "/windows/winhlp32.exe", "/windows/wscript.exe",
           "/windows/twain_32.dll", "/system/dos4gw.exe", "/system/licenses/",   # 2026-11-19: system payloads updates never refreshed (area self-test manifest missing on the trial machine)
           "/system/soundfonts/fluidr3_ciuki.sf2", "/system/soundfonts/fluidr3_ciuki.dls") + STOCK_PROGRAM_PATHS
UPDATE_ONLY = ("/system/dos/", "/system/web/", "/system/build.txt", "/system/sfc.lst")
UPDATE_INCLUDE = INCLUDE + UPDATE_ONLY
IDENTITY_LAST = ("/system/build.txt", "/system/sfc.lst")   # the identity switches last
PATH_MAX = 159
HEX = re.compile(r"^[0-9a-f]{64}$")
# fx-delta-update (docs/design/ciukios-update.md 3.4, docs/validation/fx-delta-update.md)
DELTA_MAGIC = b"CDL1"
DELTA_BLOCK = 256                 # source index granularity (bytes)
DELTA_MIN_BYTES = 64 * 1024       # smaller files always ship whole
DELTA_THRESHOLD = 0.5             # a patch only when its delta is below this fraction of the file
DELTA_OP_MAX = 0x7FFFFFFF
DELTA_OPS_MAX = 1 << 22           # UPDATE_DELTA_OPS_MAX
CAPABILITY = b"patch=cdl1"        # UPDATE_CAPABILITIES in the kernel image
STREAM_CAPABILITY = b"package-stream=u32"
OLD_AGENT_MAX = 32 << 20         # whole container, agents through img48
PACKAGE_MAX = (1 << 32) - 1      # update_source.bytes and FAT file length
MANIFEST_MAX = 256 << 10
FILES_MAX = 4096
# The kernel's space model (fs/update.c plan_space, update_in_place).
INPLACE_MIN_BYTES = 8 << 20
LOADER_FILES = ("/system/vmm.elf", "/system/dos/kernel.sys")
STAGE_MARGIN = 4 << 20
# Data trees an automatic split may move to a later package: no program or
# service depends on their exact version at the next start, so an
# intermediate system with the new code and the previous data still boots and
# accepts the next package (the img34 manual split deferred /System/DOS/).
DEFERRABLE = ("/system/dos/", "/system/fonts/", "/system/icons/", "/system/cursors/", "/system/sounds/",
              "/system/wallpapers/", "/system/assets/", "/system/netsurf/", "/system/web/", "/windows/fonts/")


# fx-isofix1: the sealed resize helper also travels with the core executables.
# fx-kmod KM16: a kernel and its modules are one unit. /system/modules/ is NOT in
# DEFERRABLE (module files are code that the kernel of the same package verifies),
# and every target, intermediate ones included, must satisfy the closure check below.
KMOD_UNIT = ("/system/vmm.elf", "/system/modules/", "/system/fatresz")
assert not any("/system/modules/".startswith(d) for d in DEFERRABLE)


def split_core_pool(changes):
    """The automatic splitter's first part (`core`) and the changes it may move to later
    parts (`pool`). The kernel, modules and sealed resize helper always travel
    in the first part together (KM16, fx-isofix1)."""
    core = [e for e in changes if e[3].casefold().startswith(KMOD_UNIT) or not e[3].casefold().startswith(DEFERRABLE)]
    pool = [e for e in changes if e[3].casefold().startswith(DEFERRABLE) and e not in core]
    return core, pool


def kmod_build():
    spec = importlib.util.spec_from_file_location("update_kmod_build", ROOT / "scripts/kmod_build.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def kmod_closure_errors(files: dict[str, tuple[str, int]], sources, scratch: Path) -> list[str]:
    """KM16 closure for ONE target file set (path -> (sha256, size)): the manifest is
    read from the target's own /System/VMM.ELF (its .kmod_manifest output section,
    validated first, through llvm-objcopy --dump-section); every listed module is in
    the same set with the recorded size and SHA-256, and no other .CKM is. A target
    kernel without the section predates K1 and must carry no .CKM."""
    kb = kmod_build()
    modules = {p.casefold(): (r[1], r[0]) for p, r in files.items() if p.casefold().startswith("/system/modules/")}
    vmm = next(((p, r) for p, r in files.items() if p.casefold() == "/system/vmm.elf"), None)
    if vmm is None:
        return ["the target has no /System/VMM.ELF"] if modules else []
    data = sources.find(vmm[0], vmm[1][0], vmm[1][1])
    if data is None:
        if not modules:
            # nothing to prove without the bytes: the target carries no module file
            print(f"make_update: the bytes of the target {vmm[0]} are unknown; module closure not checked "
                  "(no .CKM in the target)", file=sys.stderr)
            return []
        return [f"the bytes of the target {vmm[0]} are unknown (pass --base-image)"]
    scratch.mkdir(parents=True, exist_ok=True)
    kernel = scratch / "target-VMM.ELF"
    kernel.write_bytes(data)
    try:
        manifest = kb.manifest_of_kernel(kernel, scratch)
    except kb.ModuleError as error:
        if not modules and "not an ELF32" in str(error):
            return []          # a fixture or foreign kernel image: no section, no module file
        return [f"the target kernel's module manifest is invalid: {error}"]
    finally:
        kernel.unlink(missing_ok=True)
    return kb.closure_errors(manifest, modules)


def check_module_closure(parts, sources, scratch: Path):
    """Every target (each intermediate one and the last), after defer/split and before signing."""
    try:
        for k, files in enumerate(parts, 1):
            errors = kmod_closure_errors(files, sources, scratch)
            if errors:
                raise SystemExit(f"make_update: module closure of target {k}/{len(parts)}: " + "; ".join(errors))
    finally:
        try:
            scratch.rmdir()
        except OSError:
            pass


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def run(cmd, **kw):
    return subprocess.run(cmd, check=True, **kw)


# ---- keys ----
def public_point(private_pem: Path) -> bytes:
    der = run(["openssl", "ec", "-in", str(private_pem), "-pubout", "-outform", "DER"],
              capture_output=True, stderr=subprocess.DEVNULL).stdout
    point = der[-65:]
    if len(point) != 65 or point[0] != 4:
        raise SystemExit("make_update: the key is not an uncompressed P-256 point")
    return point


def write_public(private_pem: Path):
    pem = run(["openssl", "ec", "-in", str(private_pem), "-pubout"], capture_output=True,
              stderr=subprocess.DEVNULL).stdout
    PUBLIC_PEM.write_bytes(pem)
    point = public_point(private_pem)
    rows = []
    for i in range(0, 65, 13):
        rows.append("    " + ", ".join(f"0x{x:02x}" for x in point[i:i + 13]) + ",")
    PUBLIC_HEADER.write_text(
        "/* fx-ota: the CiukiOS update signing key, public half (ECDSA P-256,\n"
        " * uncompressed point 0x04 || X || Y; docs/design/ciukios-update.md 3.2).\n"
        " * Generated by `scripts/make_update.py keygen` from\n"
        " * legacy/local/update-key/update-private.pem (untracked; never committed).\n"
        " * The PEM copy is config/update-public-key.pem. Replace both together.\n"
        " * SPDX-License-Identifier: GPL-2.0-only */\n"
        "#ifndef CIUKI_UPDATE_KEY_H\n#define CIUKI_UPDATE_KEY_H\n#include <stdint.h>\n"
        "#define CIUKI_UPDATE_KEY_BYTES 65u\n"
        "static const uint8_t ciuki_update_public_key[CIUKI_UPDATE_KEY_BYTES] = {\n" + "\n".join(rows) + "\n};\n#endif\n")


def keygen(args):
    key = Path(args.key)
    if key.exists() and not args.force:
        raise SystemExit(f"make_update: {key} exists; --force replaces it (every image must then carry the new public key)")
    key.parent.mkdir(parents=True, exist_ok=True)
    previous = os.umask(0o077)   # L3: the private key is never readable by others, not even briefly
    try:
        run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", str(key)])
    finally:
        os.umask(previous)
    os.chmod(key, 0o600)
    write_public(key)
    print(f"private key {key} (untracked)\npublic key {PUBLIC_PEM} and {PUBLIC_HEADER}")


# ---- file sets ----
def manifest_files(manifest: dict, with_private: bool = False) -> dict[str, tuple[str, int]]:
    """path (as in the manifest) -> (sha256, size) for the update file set.
    fx-privpayload: records marked "private" (docs/design/private-payloads.md)
    are left out unless with_private (--with-private-payloads)."""
    files = {}
    for record in manifest["payloads"]:
        path = record["path"]
        if record.get("private") and not with_private:
            continue
        if path.casefold().startswith(UPDATE_INCLUDE):
            files[path] = (record["sha256"], int(record["size"]))
    return files


def private_paths(manifest: dict) -> frozenset:
    """Case-folded image paths of the private payload records (scripts/private_payloads.py)."""
    return frozenset(r["path"].casefold() for r in manifest.get("payloads", []) if r.get("private"))


def sfc_list_text(files: dict[str, tuple[str, int]], exclude=frozenset()) -> str:
    """scripts/build_image.py stage_sfc's exact text from the payload records
    (`exclude`: the case-folded private payload paths, outside the baseline)."""
    lines = []
    for name, (digest, size) in sorted(files.items(), key=lambda item: item[0].casefold()):
        # The image builder stages the Setup catalogue's native copy
        # (setup_components.NATIVE_CATALOG) after stage_sfc, so the image's
        # baseline does not list it (2026-11-27, upd12u --defer); mirror that.
        if name.casefold() != "/system/sfc.lst" and name.casefold() != "/system/build.txt" and \
                name.casefold() != "/system/assets/native-layout/setup.lst" and \
                name.casefold().startswith(INCLUDE) and name.casefold() not in exclude:
            lines.append(f"{digest} {size} {name}\n")
    return "; CiukiOS System File Checker baseline: sha256 size path\n" + "".join(lines)


def identity_of(files: dict[str, tuple[str, int]]) -> str:
    """The installed identity: SHA-256 of /System/SFC.LST (its payload record)."""
    for name, (digest, _) in files.items():
        if name.casefold() == "/system/sfc.lst":
            return digest
    raise SystemExit("make_update: the manifest has no /System/SFC.LST record")


def retain_dos_bases(new_files, old_files, sources, overrides, images=(), exclude=frozenset()):
    """Never retire a journal's immutable base during a system update.

    No package builder can census all installed profiles, so carry every
    existing BASES record forward. A changed UNIFIED requires verified old
    bytes, even when the caller supplied only a manifest.
    """
    current = "/system/dos/unified.img"
    old = {p.casefold(): (p, r) for p, r in old_files.items()}
    new = {p.casefold(): (p, r) for p, r in new_files.items()}
    changed = False
    for folded, (path, record) in old.items():
        if folded.startswith("/system/dos/bases/"):
            if folded in new and new[folded][1] != record:
                raise SystemExit(f"make_update: immutable DOS base changed: {path}")
            if folded not in new:
                # It is already installed and unchanged: retain its signed
                # record, without reshipping it or requiring a disk dump.
                new_files[path] = record
                changed = True

    payloads = []
    if current in old and current in new and old[current][1] != new[current][1]:
        path, record = old[current]
        data = sources.find(path, *record)
        if data is None:
            raise SystemExit("make_update: replaced DOS base bytes unavailable; pass --base-image")
        payloads.append(data)
    for image in images:
        payloads.append(mcopy_out(image, "/System/DOS/UNIFIED.IMG"))
    for data in payloads:
        if not data or len(data) % 512:
            raise SystemExit("make_update: retained DOS base must contain whole 512-byte sectors")
        digest = sha256_bytes(data)
        path = f"/System/DOS/BASES/{digest}.IMG"
        existing = next((p for p in new_files if p.casefold() == path.casefold()), None)
        record = (digest, len(data))
        if existing and new_files[existing] != record:
            raise SystemExit(f"make_update: retained DOS base record mismatch: {existing}")
        new_files[existing or path] = record
        overrides[existing or path] = data
        print(f"make_update: retained DOS base {existing or path} raw-payload={len(data)} bytes", file=sys.stderr)
        changed = True
    if changed:
        path = next(p for p in new_files if p.casefold() == "/system/sfc.lst")
        data = sfc_list_text(new_files, exclude).encode("ascii")
        overrides[path] = data
        new_files[path] = (sha256_bytes(data), len(data))
    return changed


def fat_volume(image: Path) -> str:
    """mtools volume spec: a bare FAT volume (host test fixtures) or the first
    MBR partition of a disk image (build/f0/ciukios.img: FAT32 at LBA 2048)."""
    with open(image, "rb") as f:
        sector = f.read(512)
    if len(sector) == 512 and (sector[82:87] == b"FAT32" or sector[54:57] == b"FAT"):
        return str(image)
    if len(sector) == 512 and sector[510:512] == b"\x55\xaa":
        start = int.from_bytes(sector[446 + 8:446 + 12], "little")
        if start:
            return f"{image}@@{start * 512}"
    return str(image)


def mcopy_physical(image: Path, path: str) -> bytes:
    """Raw FAT access; mtools does not know the kernel's logical views."""
    return run(["mcopy", "-n", "-i", fat_volume(image), "::" + path, "-"], capture_output=True).stdout


@lru_cache(maxsize=32)
def image_views(image: Path, stamp: tuple):
    """Cache per image version, never by the selected new-image layout.

    The marker and built-in table are also what native_layout_image.plan()
    uses to prove every `placed` entry is reachable by its logical name.
    """
    del stamp
    try:
        marker = mcopy_physical(image, "/System/Update/NATIVE.LAY")
    except subprocess.CalledProcessError:
        # Legacy images have no marker. A broken native marker is parsed
        # below and refused, never retried through the old logical tree.
        return None
    spec = importlib.util.spec_from_file_location("update_native_views", ROOT / "scripts/native_layout_views.py")
    views = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(views)
    try:
        return views, views.marker_views(marker)
    except ValueError as error:
        raise SystemExit(f"make_update: {image}: {error}") from error


def image_path(image: Path, path: str) -> str:
    image = Path(image).resolve()
    stat = image.stat()
    mapping = image_views(image, (stat.st_dev, stat.st_ino, stat.st_size, stat.st_mtime_ns, stat.st_ctime_ns))
    if mapping is None:
        return path
    views, rows = mapping
    return views.resolve(rows, path)


def mcopy_out(image: Path, path: str) -> bytes:
    """Read a logical builder/SFC/package path on either installed layout."""
    return mcopy_physical(image, image_path(image, path))


def base_files(base: Path, with_private: bool = False) -> tuple[dict[str, tuple[str, int]], str | None]:
    """The base's file set and image SHA-256 (None for an SFC.LST without a manifest).
    Private records require opt-in and builder provenance, never shell-folder discovery."""
    if base.suffix == ".json":
        manifest = json.loads(base.read_text())
        return manifest_files(manifest, with_private), manifest.get("image_sha256")
    if base.suffix == ".img":
        text = mcopy_out(base, "/System/SFC.LST").decode("ascii")
        files = {}
        for line in text.splitlines():
            if line.startswith(";") or not line.strip():
                continue
            digest, size, path = line.split(" ", 2)
            if path.casefold().startswith(UPDATE_INCLUDE):
                files[path] = (digest, int(size))
        files["/System/SFC.LST"] = (sha256_bytes(text.encode("ascii")), len(text))
        build = mcopy_out(base, "/System/BUILD.TXT")
        files["/System/BUILD.TXT"] = (sha256_bytes(build), len(build))
        # fx-delta-update: /System/DOS/ and /System/Web/ are update files outside
        # the SFC baseline (UPDATE_ONLY beyond SFC_INCLUDE): list and hash them, so an
        # image base knows them (they were shipped as `add` before) and a patch
        # can use them as bases.
        known = {p.casefold() for p in files}
        for folder in ("/System/DOS", "/System/Web"):
            physical = image_path(base, folder)
            listing = subprocess.run(["mdir", "-a", "-b", "-/", "-i", fat_volume(base), "::" + physical], capture_output=True, text=True)
            for line in listing.stdout.splitlines() if listing.returncode == 0 else []:
                path = line.strip()
                if not path.startswith("::/") or path.endswith("/"):
                    continue
                path = path[2:]
                if not path.casefold().startswith(physical.casefold() + "/"):
                    continue
                path = folder + path[len(physical):]   # retain the package's logical spelling
                if path.casefold() in known:
                    continue
                try:
                    data = mcopy_out(base, path)
                except subprocess.CalledProcessError:
                    continue                      # a folder
                files[path] = (sha256_bytes(data), len(data))
        print("hashing the base image (one pass) ...", file=sys.stderr, flush=True)
        h = hashlib.sha256()
        with base.open("rb") as stream:
            for chunk in iter(lambda: stream.read(4 << 20), b""):
                h.update(chunk)
        digest = h.hexdigest()
        if with_private:
            prior = base_provenance(base, digest)
            owned = private_paths(prior)
            files.update({p: r for p, r in manifest_files(prior, True).items() if p.casefold() in owned})
        return files, digest
    raise SystemExit("make_update: --base is a build-manifest.json or a ciukios.img")


def base_provenance(base: Path, digest: str | None) -> dict:
    """Only a build/state manifest can name previous private builder files.
    An image sidecar must describe these exact bytes, not another build."""
    path = base if base.suffix == ".json" else base.parent / "build-manifest.json"
    if not path.is_file():
        return {"payloads": []}
    manifest = json.loads(path.read_text())
    if base.suffix != ".json" and manifest.get("image_sha256") != digest:
        return {"payloads": []}
    return manifest


def partial_sfc(files, note: str, exclude=frozenset()) -> bytes:
    """SFC.LST of an intermediate file set. fx-delta-update: /System/DOS/ and
    /System/Web/ are outside the SFC baseline, so a part that changes only
    them would install the identity it started from (the deploy would see the
    target identity before the apply, and a failed apply as a success): a
    comment line naming the part keeps every intermediate identity distinct.
    SFC readers skip ';' lines (apps/sysrecovery/sfc.c, proc/syscalls_sysvc.c)."""
    return (sfc_list_text(files, exclude) + f"; partial update {note}\n").encode("ascii")


def defer_files(image: Path, new_files, old_files, defer, overrides, exclude=frozenset()):
    """A split update (2026-11-10, img34 base: a 106 MB package does not fit
    the 512 MiB system volume, whose staging needs the package plus twice its
    payload free): paths under a --defer prefix keep their base record, and
    SFC.LST is regenerated for that intermediate file set (the identity)."""
    prefixes = tuple(d.casefold() for d in defer)
    # Manual prefixes must not bypass the automatic splitter's atomic code
    # group. Check the original diff, including additions and removals, before
    # constructing an intermediate identity that would bless a mixed set.
    group = [e[3] for e in diff_entries(old_files, new_files) if e[3].casefold().startswith(KMOD_UNIT)]
    deferred = [p for p in group if p.casefold().startswith(prefixes)]
    applied = [p for p in group if not p.casefold().startswith(prefixes)]
    if deferred and applied:
        raise SystemExit("make_update: --defer splits the atomic kernel/modules/FATRESZ group; "
                         "defer all changed members or none. Deferred: " + ", ".join(deferred) +
                         "; not deferred: " + ", ".join(applied))
    sfc_key = next(p for p in new_files if p.casefold() == "/system/sfc.lst")
    image_sfc = mcopy_out(image, sfc_key)
    if sfc_list_text(new_files, exclude).encode("ascii") != image_sfc:
        raise SystemExit("make_update: --defer needs sfc_list_text to reproduce the image's SFC.LST")
    fold_old = {p.casefold(): p for p in old_files}
    result = {p: r for p, r in new_files.items() if not p.casefold().startswith(prefixes)}
    for folded, path in fold_old.items():
        if folded.startswith(prefixes) and folded not in IDENTITY_LAST:
            result[path] = old_files[path]
    text = partial_sfc(result, "deferring " + " ".join(defer) + f" toward {identity_of(new_files)}", exclude)
    result[sfc_key] = (sha256_bytes(text), len(text))
    overrides[sfc_key] = text
    return result


# ---- fx-delta-update: CDL1 deltas ----
def _match_len(a: bytes, i: int, b: bytes, j: int) -> int:
    """Length of the common run a[i:] == b[j:]."""
    n = min(len(a) - i, len(b) - j)
    k, step = 0, 1 << 16
    while k < n:
        m = min(step, n - k)
        if a[i + k:i + k + m] == b[j + k:j + k + m]:
            k += m
            continue
        if m <= 64:
            while k < n and a[i + k] == b[j + k]:
                k += 1
            return k
        step = max(64, m // 16)
    return k


def cdl_diff(source: bytes, target: bytes, limit: int | None = None) -> bytes | None:
    """A deterministic CDL1 delta of target against source, or None once it
    would reach `limit` bytes. rsync/xdelta-style block matching: the source
    is indexed at DELTA_BLOCK-aligned offsets by CRC-32 (verified byte by byte),
    every target position first tries the same offset (a disk image changes
    in place), then the index; matches extend forward and back."""
    block = DELTA_BLOCK
    index: dict[int, int] = {}
    view = memoryview(source)
    for off in range(0, len(source) - block + 1, block):
        index.setdefault(zlib.crc32(view[off:off + block]), off)
    tview = memoryview(target)
    ops: list[tuple[bool, int, int]] = []          # (copy, source offset or target offset, length)
    size = 16
    n, t, literal = len(target), 0, 0

    def emit(copy: bool, start: int, length: int):
        nonlocal size
        while length:
            part = min(length, DELTA_OP_MAX)
            if copy and ops and ops[-1][0] and ops[-1][1] + ops[-1][2] == start and ops[-1][2] + part <= DELTA_OP_MAX:
                ops[-1] = (True, ops[-1][1], ops[-1][2] + part)
            elif not copy and ops and not ops[-1][0] and ops[-1][1] + ops[-1][2] == start and ops[-1][2] + part <= DELTA_OP_MAX:
                ops[-1] = (False, ops[-1][1], ops[-1][2] + part)
                size += part
            else:
                ops.append((copy, start, part))
                size += 8 if copy else 4 + part
            start += part
            length -= part

    while t < n:
        s = -1
        if t + 16 <= n and t + 16 <= len(source) and target[t:t + 16] == source[t:t + 16]:
            s = t
        elif t + block <= n:
            cand = index.get(zlib.crc32(tview[t:t + block]))
            if cand is not None and source[cand:cand + block] == target[t:t + block]:
                s = cand
        if s < 0:
            t += 1
            if limit is not None and size + (t - literal) >= limit:
                return None
            continue
        while t > literal and s > 0 and target[t - 1] == source[s - 1]:
            t -= 1
            s -= 1
        if t > literal:
            emit(False, literal, t - literal)
        length = _match_len(source, s, target, t)
        emit(True, s, length)
        t += length
        literal = t
        if limit is not None and size >= limit:
            return None
    if n > literal:
        emit(False, literal, n - literal)
    if len(ops) > DELTA_OPS_MAX:
        return None
    out = bytearray(struct.pack("<4sIII", DELTA_MAGIC, len(source), len(target), len(ops)))
    for copy, start, length in ops:
        if copy:
            out += struct.pack("<II", 0x80000000 | length, start)
        else:
            out += struct.pack("<I", length) + target[start:start + length]
    if limit is not None and len(out) >= limit:
        return None
    return bytes(out)


def cdl_apply(source: bytes, delta: bytes) -> bytes:
    """The reference decoder, with the kernel's checks (fs/update_delta.c)."""
    if len(delta) < 16 or delta[:4] != DELTA_MAGIC:
        raise ValueError("not a CDL1 delta")
    _, base, target, count = struct.unpack_from("<4sIII", delta)
    if base != len(source) or count > DELTA_OPS_MAX:
        raise ValueError("CDL1 delta for another base")
    out, at = bytearray(), 16
    for _ in range(count):
        if at + 4 > len(delta):
            raise ValueError("truncated CDL1 delta")
        (word,) = struct.unpack_from("<I", delta, at)
        at += 4
        length = word & 0x7FFFFFFF
        if not length or length > target - len(out):
            raise ValueError("CDL1 op past the target")
        if word & 0x80000000:
            if at + 4 > len(delta):
                raise ValueError("truncated CDL1 delta")
            (start,) = struct.unpack_from("<I", delta, at)
            at += 4
            if start + length > base:
                raise ValueError("CDL1 copy past the base")
            out += source[start:start + length]
        else:
            if at + length > len(delta):
                raise ValueError("truncated CDL1 delta")
            out += delta[at:at + length]
            at += length
    if len(out) != target or at != len(delta):
        raise ValueError("CDL1 delta length mismatch")
    return bytes(out)


class Sources:
    """Bytes of a recorded file version: overrides (regenerated SFC.LST) or
    any of the images whose copy has the recorded hash."""
    def __init__(self, images):
        self.images = [Path(i) for i in images if i]
        self.known: dict[str, bytes] = {}

    def add(self, data: bytes):
        self.known[sha256_bytes(data)] = data

    def find(self, path: str, digest: str, size: int) -> bytes | None:
        if digest in self.known:
            return self.known[digest]
        for image in self.images:
            try:
                data = mcopy_out(image, path)
            except subprocess.CalledProcessError:
                continue
            if len(data) == size and sha256_bytes(data) == digest:
                self.known[digest] = data
                return data
        return None


def kernel_reads_patches(old_files, sources: Sources) -> bool | None:
    """Whether the installed kernel (the base's /System/VMM.ELF, which stages
    and applies the package) reads `file patch`: None when its bytes are unknown."""
    for path, (digest, size) in old_files.items():
        if path.casefold() == "/system/vmm.elf":
            data = sources.find(path, digest, size)
            return None if data is None else CAPABILITY in data
    return None


def installed_package_limit(old_files, sources: Sources) -> int:
    """Unknown base bytes must remain deployable to agents through img48."""
    for path, (digest, size) in old_files.items():
        if path.casefold() == "/system/vmm.elf":
            data = sources.find(path, digest, size)
            if data is not None and STREAM_CAPABILITY in data:
                return PACKAGE_MAX
    print("make_update: installed agent has no verified package-stream=u32 capability; "
          "agents up to img48 accept at most 32 MiB (33554432 bytes), splitting to that limit", file=sys.stderr)
    return OLD_AGENT_MAX


def package_extent(entries, payload_of) -> tuple[int, int]:
    """Conservative complete-container size: longest label/header, 80-byte signature."""
    manifest = len(manifest_text("x" * 47, "0" * 64, "0" * 64, "0" * 64, entries))
    return HEADER.size + manifest + 80 + sum(payload_of(e) for e in entries), manifest


def package_fits(entries, payload_of, limit: int) -> bool:
    package, manifest = package_extent(entries, payload_of)
    return package <= limit and manifest <= MANIFEST_MAX and len(entries) <= FILES_MAX


def package_version(version: str, part: int = 1, total: int = 1) -> str:
    """Bounded display label; full provenance stays in state and BUILD.TXT."""
    suffix = f"~{part}/{total}" if part < total else ""
    label = version + suffix
    if len(label) > 47:
        build = re.fullmatch(r"(.+)\+build\.([0-9a-f]{12})\.g([0-9a-f]{12})(-dirty)?", version)
        if build:
            release, build_hash, commit, dirty = build.groups()
            label = f"{release}+b{build_hash[:8]}.g{commit[:8]}{dirty or ''}{suffix}"
    if not label.isascii() or len(label) > 47:
        raise SystemExit(f"package version cannot fit the update agent's 47 ASCII bytes: {version}{suffix}")
    if label != version + suffix:
        print(f"make_update: compact manifest version: {version}{suffix} -> {label}; full version retained in state and BUILD.TXT", file=sys.stderr)
    return label


LAYOUT_MIGRATION = False  # set by `build --layout-migration`


def restart_path(path: str) -> bool:
    """Conservative static classes, mirrored by update_restart_path in the kernel.

    Runtime file/program holders can upgrade a live candidate to deferred.
    """
    p = path.casefold()
    if p in ("/system/sfc.lst", "/system/build.txt"):
        return False
    if p.startswith("/system/dos/") and p.endswith(".img"):
        return False  # VMs retain a VFS handle to the exact base they use.
    if p.endswith((".sys", ".vxd", ".drv", ".ko", ".ckm")):
        return True
    if p.startswith(("/programs/", "/library/", "/help/", "/documents/",
                     "/system/assets/", "/system/icons/", "/system/licenses/",
                     "/system/help/", "/system/docs/", "/system/fonts/", "/system/soundfonts/",
                     "/system/win32/", "/system/netsurf/", "/system/cursors/",
                     "/system/sounds/", "/system/wallpapers/", "/system/hwids/")):
        return False
    if p.startswith("/windows/"):
        return p.endswith((".sys", ".vxd", ".drv", ".ini", ".dat", ".cfg"))
    return True


def component_names(entries) -> str:
    groups = set()
    for e in entries:
        p = e[3].casefold()
        groups.add("Core system" if restart_path(p) else
                   "Help and documentation" if any(x in p for x in ("/help/", "/docs/", "/licenses/")) else
                   "DOS programs" if p.startswith("/system/dos/") else
                   "Web browser" if "/netsurf/" in p else
                   "Hardware information" if "/hwids/" in p else
                   "Fonts and sound" if "font" in p or "/sounds/" in p else
                   "Icons and artwork" if any(x in p for x in ("/icons/", "/assets/", "/cursors/", "/wallpapers/")) else
                   "Version records" if p in ("/system/sfc.lst", "/system/build.txt") else "Applications and libraries")
    return "; ".join(sorted(groups))


def check_headers(headers) -> dict:
    """fx-updatedist: extra manifest header lines of release mode (title replaces the default one)."""
    headers = dict(headers or {})
    for key, value in headers.items():
        if not re.fullmatch(r"[a-z_]+", key) or not isinstance(value, str) or not value or "\n" in value \
                or any(ord(c) < 32 or ord(c) > 126 for c in value):
            raise SystemExit(f"make_update: manifest header refused: {key}={value!r}")
    if len(headers.get("title", "")) > 63:
        raise SystemExit("make_update: manifest title longer than 63 bytes")
    return headers


def manifest_text(version: str, base_image: str, base_identity: str, target_identity: str, entries, headers=None) -> str:
    headers = check_headers(headers)
    created = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    patches = any(e[0] == "patch" for e in entries)
    # The device agent stores the version in char[48] (include/ciuki/update.h) and refuses a longer
    # one as a malformed manifest (img46 "-dirty" build, trial machine 2026-11-14).
    if len(version) > 47:
        raise SystemExit(f"package version too long for the update agent ({len(version)} > 47): {version}")
    lines = [f"cup={2 if patches else 1}", f"version={version}", f"created={created}", f"base_image_sha256={base_image}",
             f"base_identity={base_identity}", f"target_identity={target_identity}"]
    restart_files = sum(restart_path(e[3]) for e in entries)
    lines += [f"title={headers.pop('title', 'CiukiOS Update')}", f"apply={'restart' if restart_files or LAYOUT_MIGRATION else 'live'}",
              f"restart_files={restart_files}", f"components={component_names(entries)}"]
    # fx-layout-exec: the one package that installs the bridge also asks for the native layout. The agent
    # seals the request when this version is confirmed and the executor runs at the next start. Agents
    # without the executor ignore the key (unknown header keys are signed but not interpreted).
    if LAYOUT_MIGRATION:
        lines.append("capability=layout-migration=nlm1")
    lines += [f"{k}={v}" for k, v in headers.items()]
    for e in entries:
        action, size, digest, path = e[:4]
        if not 0 <= size <= PACKAGE_MAX:
            raise SystemExit(f"make_update: file size outside the manifest's u32 format: {path}")
        if action == "patch":
            base_size, base_digest, delta = e[4], e[5], e[6]
            if not 0 <= base_size <= PACKAGE_MAX or len(delta) > PACKAGE_MAX:
                raise SystemExit(f"make_update: patch size outside the manifest's u32 format: {path}")
            lines.append(f"file patch {size} {digest} {base_size} {base_digest} {len(delta)} {sha256_bytes(delta)} {path}")
        else:
            lines.append(f"file {action} {size} {digest if action != 'remove' else '-'} {path}")
    return "\n".join(lines) + "\n"


def check_path(path: str):
    if not path.startswith("/") or path.endswith("/") or len(path) > PATH_MAX or "\\" in path or "//" in path:
        raise SystemExit(f"make_update: path refused: {path}")
    if any(ord(c) < 32 or ord(c) > 126 for c in path) or any(p in (".", "..") for p in path.split("/")):
        raise SystemExit(f"make_update: path refused: {path}")


def require_key(key: Path):
    """The private key is a file given by path (never copied, never printed): refuse plainly before any work when it
    is missing, instead of an openssl error after the packages were built."""
    if not Path(key).is_file():
        raise SystemExit(f"make_update: the signing key {key} does not exist or is not a file; pass --key with the "
                         "path of the private key")


def sign(manifest: bytes, key: Path) -> bytes:
    require_key(key)
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as temp:
        m = Path(temp) / "manifest.txt"
        m.write_bytes(manifest)
        return run(["openssl", "dgst", "-sha256", "-sign", str(key), str(m)], capture_output=True).stdout


def verify(manifest: bytes, signature: bytes, pub: Path) -> bool:
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as temp:
        m, s = Path(temp) / "manifest.txt", Path(temp) / "manifest.sig"
        m.write_bytes(manifest)
        s.write_bytes(signature)
        result = subprocess.run(["openssl", "dgst", "-sha256", "-verify", str(pub), "-signature", str(s), str(m)],
                                capture_output=True)
        return result.returncode == 0


def diff_entries(old_files, new_files):
    """add/replace/remove entries in the kernel's order, identity files last."""
    entries = []
    fold_new = {p.casefold(): p for p in new_files}
    fold_old = {p.casefold(): p for p in old_files}
    for folded, path in sorted(fold_new.items()):
        if folded in IDENTITY_LAST:
            continue
        digest, size = new_files[path]
        if folded not in fold_old:
            entries.append(("add", size, digest, path))
        elif old_files[fold_old[folded]] != (digest, size):
            entries.append(("replace", size, digest, path))
    for folded, path in sorted(fold_old.items()):
        if folded not in fold_new and folded not in IDENTITY_LAST:
            entries.append(("remove", 0, "-", path))
    for folded in IDENTITY_LAST:
        if folded in fold_new:
            path = fold_new[folded]
            digest, size = new_files[path]
            if folded not in fold_old or old_files[fold_old[folded]] != (digest, size):
                entries.append(("replace" if folded in fold_old else "add", size, digest, path))
    for entry in entries:
        check_path(entry[3])
    return entries


class Builder:
    """One update from a base file set to the new image, as one package or a
    budget-driven sequence (fx-delta-update)."""
    def __init__(self, image: Path, sources: Sources, deltas: bool, threshold: float, overrides: dict[str, bytes]):
        self.image, self.sources, self.deltas, self.threshold = image, sources, deltas, threshold
        self.overrides = overrides
        self.delta_cache: dict[tuple[str, str], bytes | None] = {}

    def new_bytes(self, path: str, digest: str, size: int) -> bytes:
        # Intermediate split identities and the final retained-base SFC
        # share a path, but are different content-addressed payloads.
        data = self.sources.known.get(digest)
        if data is None:
            data = self.overrides.get(path)
        if data is None:
            data = mcopy_out(self.image, path)
        if len(data) != size or sha256_bytes(data) != digest:
            raise SystemExit(f"make_update: {path} in the image differs from its manifest record")
        self.sources.known[digest] = data
        return data

    def with_patches(self, entries, old_files):
        """replace -> patch where the delta is worth it (and the base bytes are known)."""
        if not self.deltas:
            return entries
        fold_old = {p.casefold(): p for p in old_files}
        out = []
        for e in entries:
            action, size, digest, path = e
            base = old_files.get(fold_old.get(path.casefold(), ""))
            if action != "replace" or size < DELTA_MIN_BYTES or base is None:
                out.append(e)
                continue
            key = (base[0], digest)
            if key not in self.delta_cache:
                source = self.sources.find(path, base[0], base[1])
                delta = None
                if source is not None:
                    delta = cdl_diff(source, self.new_bytes(path, digest, size), int(size * self.threshold))
                    if delta is not None and cdl_apply(source, delta) != self.new_bytes(path, digest, size):
                        raise SystemExit(f"make_update: the CDL1 delta of {path} does not reproduce the file")
                self.delta_cache[key] = delta
            delta = self.delta_cache[key]
            out.append(e if delta is None else ("patch", size, digest, path, base[1], base[0], delta))
        return out

    def payload_of(self, e) -> int:
        return 0 if e[0] == "remove" else len(e[6]) if e[0] == "patch" else e[1]


# ---- the kernel's space checks, mirrored (fs/update.c plan_space, update_stage) ----
def rounded(n: int, cluster: int) -> int:
    return (n + cluster - 1) // cluster * cluster if cluster > 1 else n


def in_place(path: str, size: int) -> bool:
    return size >= INPLACE_MIN_BYTES and path.casefold() not in LOADER_FILES


def space_model(entries, before, package_bytes: int, rollback_bytes: int, cluster: int, payload_of):
    """(bytes the staging needs free before the upload, the rollback set this
    apply leaves, the free-space change of the whole cycle) for one package
    over the file set `before` (path casefold -> size)."""
    staged = running = peak = copies = net = 0
    for e in entries:
        action, size, path = e[0], e[1], e[3]
        staged += rounded(payload_of(e), cluster)
        cur = before.get(path.casefold())
        old = rounded(cur, cluster) if cur is not None else 0
        if cur is not None:
            running += old
            copies += old
            peak = max(peak, running)
        if action == "remove":
            net -= old
            continue
        fresh = rounded(size, cluster)
        transient = fresh - old if in_place(path, size) else fresh
        peak = max(peak, running + transient)
        running += fresh - old
        peak = max(peak, running)
        net += fresh - old
    need = rounded(package_bytes, cluster) + staged + max(0, peak - rollback_bytes) + STAGE_MARGIN
    return need, copies, net + copies - rollback_bytes


def check_staging_space(parts, builder: Builder, old_files, free_bytes: int | None, rollback_bytes: int, cluster: int):
    """Preflight all parts before publication. --free-bytes is a refusal
    limit; it does not implicitly choose a different package split."""
    state, free, rollback = old_files, free_bytes, rollback_bytes
    for k, (files, entries) in enumerate(parts, 1):
        package, _ = package_extent(entries, builder.payload_of)
        need, copies, used = space_model(entries, {p.casefold(): s for p, (_, s) in state.items()},
                                        package, rollback, cluster, builder.payload_of)
        print(f"make_update: part {k}/{len(parts)} staging-required={need} bytes "
              f"free-bytes={free if free is not None else 'unspecified'} "
              f"package-upper-bound={package} rollback-set={copies}", file=sys.stderr)
        if free is not None:
            if need > free:
                raise SystemExit(f"make_update: part {k}/{len(parts)} staging requires {need} bytes free; "
                                 f"--free-bytes leaves {free}; no packages written")
            free -= used
        state, rollback = files, copies


def write_package(builder: Builder, entries, out: Path, key: Path, pub: Path, version: str, base_image: str,
                  base_identity: str, target_identity: str, max_part_bytes: int = PACKAGE_MAX, headers=None) -> Path:
    text = manifest_text(version, base_image, base_identity, target_identity, entries, headers).encode("ascii")
    if len(text) > MANIFEST_MAX or len(entries) > FILES_MAX:
        raise SystemExit("make_update: the manifest exceeds the kernel's limits (256 KiB, 4096 files); use --budget or --defer")
    signature = sign(text, key)
    if not verify(text, signature, pub):
        raise SystemExit("make_update: the signature does not verify with config/update-public-key.pem (key pair mismatch)")
    payload_bytes = sum(builder.payload_of(e) for e in entries)
    if HEADER.size + len(text) + len(signature) + payload_bytes > max_part_bytes:
        raise SystemExit(f"make_update: package exceeds --max-part-bytes ({max_part_bytes})")
    out.parent.mkdir(parents=True, exist_ok=True)
    temp = out.with_suffix(".cup.part")
    with temp.open("wb") as stream:
        stream.write(HEADER.pack(MAGIC, len(text), len(signature), payload_bytes))
        stream.write(text)
        stream.write(signature)
        for e in entries:
            if e[0] == "remove":
                continue
            stream.write(e[6] if e[0] == "patch" else builder.new_bytes(e[3], e[2], e[1]))
    temp.replace(out)
    patches = sum(1 for e in entries if e[0] == "patch")
    print(f"{out} files={len(entries)} patches={patches} payload={payload_bytes} base_identity={base_identity} "
          f"target_identity={target_identity} base_image={base_image} sha256={sha256_bytes(out.read_bytes())}")
    return out


def write_state(path: Path, base_image: str, files, private=frozenset(), version: str | None = None):
    path.write_text(json.dumps({**({"version_full": version} if version is not None else {}),
                                "image_sha256": base_image, "payloads": [
        {"path": p, "sha256": digest, "size": size, **({"private": True} if p.casefold() in private else {})}
        for p, (digest, size) in sorted(files.items())]}, indent=1) + "\n")


def build_packages(image: Path, base: Path, out: Path | None, key: Path, base_image_override: str | None,
                   pub: Path = PUBLIC_PEM, version: str | None = None, allow_same: bool = False,
                   defer: tuple[str, ...] = (), state_out: Path | None = None, base_image_file: Path | None = None,
                   delta: str = "auto", delta_threshold: float = DELTA_THRESHOLD, budget: int | None = None,
                   rollback_bytes: int = 0, cluster: int = 4096,
                   with_private_payloads: bool = False, max_part_bytes: int | None = None,
                   retain_dos_base: tuple[Path, ...] = (), free_bytes: int | None = None,
                   headers: dict | None = None) -> list[tuple[Path, Path | None]]:
    if free_bytes is not None and free_bytes < 0:
        raise SystemExit("make_update: --free-bytes must be nonnegative")
    manifest_path = image.parent / "build-manifest.json"
    manifest = json.loads(manifest_path.read_text())
    # The file set and cup=1/2 path roots stay unchanged. Prior private
    # manifests are needed to retire staged catalogues/objects on opt-in.
    every_private = private_paths(manifest)
    private = every_private if with_private_payloads else frozenset()
    new_files = manifest_files(manifest, with_private_payloads)
    old_files, base_image = base_files(base, with_private_payloads)
    prior = base_provenance(base, base_image)
    prior_private = private_paths(prior)
    if not with_private_payloads:
        old_files = {p: r for p, r in old_files.items() if p.casefold() not in every_private}

    def save_state(path, image_sha, files):
        # A public update leaves private files in place: carry their evidence
        # into its state so a later opt-in update can retire them correctly.
        folded = {p.casefold() for p in files}
        carried = {} if with_private_payloads else {
            p: r for p, r in manifest_files(prior, True).items() if p.casefold() in prior_private
            and p.casefold() not in folded}
        write_state(path, image_sha, {**carried, **files}, private | {p.casefold() for p in carried}, version)

    overrides: dict[str, bytes] = {}
    if defer and budget is not None:
        raise SystemExit("make_update: --defer and --budget are two ways to split; pass one")
    if defer:
        new_files = defer_files(image, new_files, old_files, defer, overrides, private)
    images = [base_image_file or (base if base.suffix == ".img" else None), image]
    sources = Sources(images)
    retained = retain_dos_bases(new_files, old_files, sources, overrides, retain_dos_base, private)
    if base_image_override:
        base_image = base_image_override
    base_image = base_image or "unknown"
    if base_image != "unknown" and not HEX.match(base_image):
        raise SystemExit("make_update: base image SHA-256 must be 64 lowercase hex digits")
    base_identity, target_identity = identity_of(old_files), identity_of(new_files)
    if base_identity == target_identity and not allow_same:
        raise SystemExit("make_update: the base already has this identity; nothing to update")
    version = version or manifest.get("version_full") or manifest.get("version", "unknown")
    for data in overrides.values():
        sources.add(data)
    installed_limit = installed_package_limit(old_files, sources)
    if max_part_bytes is not None and not HEADER.size < max_part_bytes <= PACKAGE_MAX:
        raise SystemExit(f"make_update: --max-part-bytes must be between {HEADER.size + 1} and {PACKAGE_MAX}")
    if max_part_bytes is not None and max_part_bytes > installed_limit:
        print(f"make_update: --max-part-bytes capped at installed agent limit {installed_limit}", file=sys.stderr)
    part_limit = min(installed_limit, max_part_bytes if max_part_bytes is not None else installed_limit)
    if delta not in ("auto", "always", "never"):
        raise SystemExit("make_update: --delta is auto, always or never")
    use_deltas = delta == "always"
    if delta == "auto":
        reads = kernel_reads_patches(old_files, sources)
        use_deltas = bool(reads)
        if reads is None:
            print("make_update: no base bytes for the installed kernel (pass --base-image): whole files only", file=sys.stderr)
        elif not reads:
            print("make_update: the installed kernel predates `file patch` (no patch=cdl1 marker): whole files only", file=sys.stderr)
    builder = Builder(image, sources, use_deltas, delta_threshold, overrides)
    extra = {"headers": headers} if headers else {}    # release mode only
    kmod_scratch = image.parent / ".kmod-closure"
    marker = "-private" if private or (with_private_payloads and prior_private) else ""      # a package with private payloads says so in its name
    stem = out or image.parent / "update" / f"{version.replace(' ', '_')}-{target_identity[:8]}{marker}.cup"
    entries = builder.with_patches(diff_entries(old_files, new_files), old_files)
    if budget is None and package_fits(entries, builder.payload_of, part_limit):
        check_module_closure([new_files], sources, kmod_scratch)
        check_staging_space([(new_files, entries)], builder, old_files, free_bytes, rollback_bytes, cluster)
        package = write_package(builder, entries, stem, key, pub, package_version(version), base_image, base_identity, target_identity,
                                part_limit, **extra)
        if retained and state_out is None:
            # This installed identity includes historical bases absent from
            # the pristine canonical image. Preserve the next update's base.
            state_out = stem.with_suffix(".state.json")
        if state_out:
            # The installed file set after this package: the --base of the next
            # package of a split update (--defer).
            save_state(state_out, base_image, new_files)
        return [(package, state_out)]
    print(f"make_update: planning parts with maximum {part_limit} bytes each", file=sys.stderr)
    parts = plan_split(image, builder, old_files, new_files, budget, rollback_bytes, cluster, private, part_limit)
    check_module_closure([files for files, _ in parts], sources, kmod_scratch)
    check_staging_space(parts, builder, old_files, free_bytes, rollback_bytes, cluster)
    labels = [package_version(version, k, len(parts)) for k in range(1, len(parts) + 1)]
    results = []
    state, identity = old_files, base_identity
    for k, (files, entries) in enumerate(parts, 1):
        name = stem if len(parts) == 1 else stem.with_name(f"{stem.stem}-{k}of{len(parts)}.cup")
        target = identity_of(files)
        label = labels[k - 1]
        package = write_package(builder, entries, name, key, pub, label, base_image, identity, target, part_limit, **extra)
        state_path = state_out if (k == len(parts) and state_out) else name.with_suffix(".state.json")
        save_state(state_path, base_image, files)
        results.append((package, state_path))
        state, identity = files, target
    return results


def plan_split(image: Path, builder: Builder, old_files, new_files, budget: int | None, rollback_bytes: int, cluster: int,
               exclude=frozenset(), max_part_bytes: int = PACKAGE_MAX):
    """Size-driven split: [(file set after the part, its entries)], each part
    within container/manifest limits and, when budget is given, passing the
    staging space check on the room previous parts leave. The first part holds every change outside
    DEFERRABLE (code and services move together, like the identity), then as
    many deferrable changes as fit; later parts take the rest in path order.
    Intermediate parts regenerate SFC.LST for their file set (defer_files);
    BUILD.TXT changes with the first part."""
    sfc_key = next(p for p in new_files if p.casefold() == "/system/sfc.lst")
    if sfc_list_text(new_files, exclude).encode("ascii") != builder.new_bytes(sfc_key, *new_files[sfc_key]):
        raise SystemExit("make_update: automatic splitting needs sfc_list_text to reproduce the image's SFC.LST")
    changes = [e for e in diff_entries(old_files, new_files) if e[3].casefold() not in IDENTITY_LAST]
    core, pool = split_core_pool(changes)
    fold_new = {p.casefold(): p for p in new_files}

    def files_after(state, chosen, first: bool):
        files = dict(state)
        fold = {p.casefold(): p for p in files}
        for e in chosen:
            folded = e[3].casefold()
            if folded in fold:
                del files[fold[folded]]
            if e[0] != "remove":
                files[fold_new[folded]] = new_files[fold_new[folded]]
        if first and "/system/build.txt" in fold_new:
            folded_files = {p.casefold(): p for p in files}
            if "/system/build.txt" in folded_files:
                del files[folded_files["/system/build.txt"]]
            files[fold_new["/system/build.txt"]] = new_files[fold_new["/system/build.txt"]]
        last = not [e for e in changes if e not in chosen_all + chosen]
        sfc_old = next((p for p in files if p.casefold() == "/system/sfc.lst"), None)
        if sfc_old:
            del files[sfc_old]
        if last:
            files[sfc_key] = new_files[sfc_key]
        else:
            text = partial_sfc(files, f"{len(parts) + 1} toward {identity_of(new_files)}", exclude)
            files[sfc_key] = (sha256_bytes(text), len(text))
            builder.sources.add(text)
        return files

    def attempt(state, chosen, first, rollback):
        files = files_after(state, chosen, first)
        entries = builder.with_patches(diff_entries(state, files), state)
        before = {p.casefold(): size for p, (_, size) in state.items()}
        package, _ = package_extent(entries, builder.payload_of)
        need, copies, used = space_model(entries, before, package, rollback, cluster, builder.payload_of)
        return files, entries, need, copies, used

    parts = []
    chosen_all: list = []
    state, free, rollback = old_files, budget, rollback_bytes
    def fits(result):
        folded = {p.casefold(): r for p, r in result[0].items()}
        # A split may install bases earlier, but never switch UNIFIED before
        # the bases required for that switch have reached the installed set.
        current = "/system/dos/unified.img"
        prior_current = next((r for p, r in old_files.items() if p.casefold() == current), None)
        if current in folded and current in fold_new and prior_current != new_files[fold_new[current]] and folded[current] == new_files[fold_new[current]]:
            if any(folded.get(p.casefold()) != r for p, r in new_files.items()
                   if p.casefold().startswith("/system/dos/bases/")):
                return False
        return (free is None or result[2] <= free) and package_fits(result[1], builder.payload_of, max_part_bytes)

    def refusal(result, what):
        if not package_fits(result[1], builder.payload_of, max_part_bytes):
            size, manifest = package_extent(result[1], builder.payload_of)
            return (f"make_update: {what} exceeds package/manifest limits: {size} bytes, maximum {max_part_bytes}; "
                    f"manifest={manifest}/{MANIFEST_MAX}, files={len(result[1])}/{FILES_MAX}. "
                    "Bootstrap a streaming agent (agents up to img48: 32 MiB) or supply a usable delta; "
                    "individual files and the code group cannot be fragmented")
        return f"make_update: {what} needs {result[2]} bytes free, the budget is {free}"

    first = True
    while first or len(chosen_all) < len(changes):
        chosen = list(core) if first else []
        result = attempt(state, chosen, first, rollback)
        if first and not fits(result):
            raise SystemExit(refusal(result, "the code part of the update"))
        for e in (pool if first else [c for c in changes if c not in chosen_all]):
            if e in chosen:
                continue
            trial = attempt(state, chosen + [e], first, rollback)
            if fits(trial):
                chosen.append(e)
                result = trial
        if not first and not chosen:
            left = [c for c in changes if c not in chosen_all]
            alone = attempt(state, [left[0]], first, rollback)
            raise SystemExit(refusal(alone, f"{left[0][3]} even alone"))
        chosen_all += chosen
        files, entries, need, copies, used = attempt(state, chosen, first, rollback)
        print(f"make_update: part {len(parts) + 1}: files={len(entries)} needs={need} free={free} rollback_set={copies}",
              file=sys.stderr)
        parts.append((files, entries))
        if free is not None:
            free -= used
        state, rollback, first = files, copies, False
    return parts


def build_package(image: Path, base: Path, out: Path | None, key: Path, base_image_override: str | None,
                  pub: Path = PUBLIC_PEM, version: str | None = None, allow_same: bool = False,
                  defer: tuple[str, ...] = (), state_out: Path | None = None, **options) -> Path:
    """One package (scripts/ciuki_deploy.py, --defer); build_packages splits."""
    parts = build_packages(image, base, out, key, base_image_override, pub, version, allow_same, defer, state_out, **options)
    if len(parts) != 1:
        raise SystemExit("make_update: the update needs several packages; use build_packages")
    return parts[0][0]


def soundfont_sources(folder=None):
    import importlib.util
    spec=importlib.util.spec_from_file_location("optional_bank_builder",ROOT / "scripts/build_image.py")
    image_builder=importlib.util.module_from_spec(spec);spec.loader.exec_module(image_builder)
    sources=image_builder.soundfont_payloads(folder,optional=True)[0]
    bank_folder=Path(folder or ROOT / "assets/audio/soundfonts")
    for name in ("LICENSE-FluidR3.txt","AUTHORS-FluidR3.txt"):
        source=bank_folder/name
        if not source.is_file():raise SystemExit("make_update: FluidR3 licence/author notice missing")
        sources["/system/licenses/"+name]=source
    return sources


def build_soundfont(base: Path, out: Path, key: Path, pub: Path = PUBLIC_PEM,
                   folder: Path | None = None, free_bytes: int | None = None,
                   base_image_file: Path | None = None) -> Path:
    """Explicit optional payload for the existing agent, outside normal diffs.

    Preserve SFC identity: this bank is not a required system file. Stage with
    ciuki-update, restart, then confirm; identity-based OS deploy shortcuts do
    not prove this optional payload was installed.
    """
    payloads=soundfont_sources(folder)
    old, image_sha = base_files(base)
    identity = identity_of(old)
    # Outside normal diffs, but existing bank/notice files still cost rollback
    # space. Recover their provenance for this explicit optional transaction.
    prior=base_provenance(base,image_sha)
    delivered={p.casefold() for p in payloads}
    for row in prior.get("payloads",[]):
        if row["path"].casefold() in delivered:
            old[row["path"]]=(row["sha256"],int(row["size"]))
    image_sha = image_sha or "unknown"
    if image_sha != "unknown" and not HEX.fullmatch(image_sha):
        raise SystemExit("make_update: invalid base image SHA-256")
    if free_bytes is not None and free_bytes < 0:
        raise SystemExit("make_update: --free-bytes must be nonnegative")
    source_image=base_image_file or (base if base.suffix==".img" else None)
    sources=Sources([source_image])
    limit=installed_package_limit(old,sources)
    overrides={p:Path(s).read_bytes() for p,s in sorted(payloads.items(),key=lambda item:item[0].casefold())}
    builder=Builder(base,sources,False,DELTA_THRESHOLD,overrides)
    present={p.casefold() for p in old}
    entries=[("replace" if path.casefold() in present else "add",len(data),sha256_bytes(data),path)
             for path,data in overrides.items()]
    if not package_fits(entries,builder.payload_of,limit):
        raise SystemExit("make_update: optional full bank requires a package-stream=u32 agent; pass --base-image for its capability")
    check_staging_space([(old,entries)],builder,old,free_bytes,0,4096)
    return write_package(builder,entries,out,key,pub,"FluidR3-GM-optional",image_sha,identity,identity,limit)


def parse_package(data: bytes):
    if len(data) < HEADER.size or data[:4] != MAGIC:
        raise SystemExit("make_update: not a CUP1 package")
    _, m, s, p = HEADER.unpack_from(data)
    if HEADER.size + m + s + p != len(data):
        raise SystemExit("make_update: package length does not match its header")
    manifest = data[HEADER.size:HEADER.size + m]
    signature = data[HEADER.size + m:HEADER.size + m + s]
    payload = data[HEADER.size + m + s:]
    return manifest, signature, payload


def inspect(args):
    data = Path(args.package).read_bytes()
    manifest, signature, payload = parse_package(data)
    ok = verify(manifest, signature, Path(args.pub))
    sys.stdout.write(manifest.decode("ascii"))
    at = 0
    base_image = Path(args.base_image) if getattr(args, "base_image", None) else None
    for line in manifest.decode("ascii").splitlines():
        if line.startswith("file patch "):
            # fx-delta-update: the delta's hash; with --base-image, its result too
            _, _, size, digest, base_size, base_digest, delta_size, delta_digest, path = line.split(" ", 8)
            chunk = payload[at:at + int(delta_size)]
            at += int(delta_size)
            if sha256_bytes(chunk) != delta_digest:
                print(f"PAYLOAD MISMATCH: {line}")
                ok = False
            elif base_image:
                base = Sources([base_image]).find(path, base_digest, int(base_size))
                try:
                    result = cdl_apply(base, chunk) if base is not None else None
                except ValueError:
                    result = None
                if result is None or len(result) != int(size) or sha256_bytes(result) != digest:
                    print(f"PATCH MISMATCH: {line}")
                    ok = False
        elif line.startswith("file ") and not line.startswith("file remove"):
            _, _, size, digest, _ = line.split(" ", 4)
            chunk = payload[at:at + int(size)]
            at += int(size)
            if sha256_bytes(chunk) != digest:
                print(f"PAYLOAD MISMATCH: {line}")
                ok = False
    print(f"signature={'valid' if ok else 'INVALID'} payload_bytes={len(payload)} package_sha256={sha256_bytes(data)}")
    return 0 if ok else 1


# ---------------------------------------------------------------------------------------------
# fx-updatedist: the signed update feed and the release command (docs/design/ciukios-update.md 14.2, 14.3)

FEED_DOMAIN = b"CiukiOS-update-feed-1\x00"      # 22 bytes, keeps a feed signature apart from a package signature
FEED_MAX = 65536
FEED_RECORDS_MAX = 64
FEED_U32 = (1 << 32) - 1
FEED_KEY = re.compile(r"^[a-z][a-z0-9_]{0,31}$")
FEED_DATE = re.compile(r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$")
FEED_URL = re.compile(r"^[A-Za-z0-9._-]+(/[A-Za-z0-9._-]+)*$")
FEED_HEADER_KEYS = ("format", "channel", "sequence", "issued", "expires")
FEED_RECORD_KEYS = ("from_identity", "edition", "to_identity", "version", "url", "size", "sha256", "restart",
                    "notes_it", "notes_en", "free_space")
FEED_STAGE_MARGIN = 4 << 20


def sign_feed(feed: bytes, key: Path) -> bytes:
    return sign(FEED_DOMAIN + feed, key)


def verify_feed(feed: bytes, signature: bytes, pub: Path) -> bool:
    return verify(FEED_DOMAIN + feed, signature, pub)


def _feed_date(value: str, what: str) -> dt.datetime:
    if not FEED_DATE.match(value):
        raise ValueError(f"{what} is not YYYY-MM-DDTHH:MM:SSZ: {value!r}")
    try:
        return dt.datetime.strptime(value, "%Y-%m-%dT%H:%M:%SZ")
    except ValueError:
        raise ValueError(f"{what} is not a valid date: {value!r}") from None


def _feed_number(value: str, what: str, low: int, high: int, leading_zero: bool = False):
    if not re.fullmatch(r"[0-9]+", value) or (not leading_zero and len(value) > 1 and value[0] == "0"):
        raise ValueError(f"{what} is not a plain decimal: {value!r}")
    if not low <= int(value) <= high:
        raise ValueError(f"{what} outside {low}..{high}: {value}")
    return int(value)


def _feed_url(value: str, what: str):
    if len(value.encode()) > 160 or not FEED_URL.match(value) or any(p in (".", "..") for p in value.split("/")):
        raise ValueError(f"{what} is not a relative path: {value!r}")


def parse_feed(text: bytes):
    """Strict reader of feed.txt (14.2): (header, records) or ValueError with the reason."""
    if len(text) > FEED_MAX:
        raise ValueError("feed larger than 65536 bytes")
    if any(b < 32 and b != 10 or b == 127 for b in text):
        raise ValueError("control byte (CR, NUL or other) in the feed")
    try:
        body = text.decode("utf-8")
    except UnicodeDecodeError:
        raise ValueError("feed is not UTF-8") from None
    if not body.endswith("\n"):
        raise ValueError("feed does not end with a line feed")
    header: dict[str, str] = {}
    records: list[dict[str, str]] = []
    current = header
    for number, line in enumerate(body[:-1].split("\n"), 1):
        key, eq, value = line.partition("=")
        if not eq or not FEED_KEY.match(key):
            raise ValueError(f"line {number} is not key=value with a valid key")
        if len(value.encode()) > 255:
            raise ValueError(f"line {number}: value longer than 255 bytes")
        if key == "package":
            if value != str(len(records) + 1):
                raise ValueError(f"line {number}: package number {value!r} out of order (expected {len(records) + 1})")
            if len(records) >= FEED_RECORDS_MAX:
                raise ValueError("more than 64 records")
            current = {}
            records.append(current)
            continue
        if records and key in FEED_HEADER_KEYS:
            raise ValueError(f"line {number}: header key {key} after package=")
        if key in current:
            raise ValueError(f"line {number}: duplicate key {key}")
        current[key] = value
    for key in FEED_HEADER_KEYS:
        if key not in header:
            raise ValueError(f"missing header key {key}")
    if header["format"] != "1":
        raise ValueError("unsupported feed format")
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,30}", header["channel"]):
        raise ValueError("bad channel")
    _feed_number(header["sequence"], "sequence", 1, FEED_U32)
    issued, expires = _feed_date(header["issued"], "issued"), _feed_date(header["expires"], "expires")
    if expires <= issued:
        raise ValueError("expires is not later than issued")
    for n, record in enumerate(records, 1):
        for key in FEED_RECORD_KEYS:
            if key not in record:
                raise ValueError(f"record {n}: missing key {key}")
        for key in ("from_identity", "to_identity", "sha256", "dos_sha256"):
            if key in record and not HEX.match(record[key]):
                raise ValueError(f"record {n}: {key} is not 64 lowercase hex digits")
        if not re.fullmatch(r"[a-z][a-z0-9-]{0,15}", record["edition"]):
            raise ValueError(f"record {n}: bad edition")
        for key in ("version", "from_version"):
            if key in record:
                raw = record[key].encode()
                if not 1 <= len(raw) <= 47 or any(ord(c) < 32 or ord(c) == 127 for c in record[key]):
                    raise ValueError(f"record {n}: bad {key}")
        for key in ("url", "notes_it", "notes_en"):
            _feed_url(record[key], f"record {n}: {key}")
        _feed_number(record["size"], f"record {n}: size", 1, FEED_U32)
        if record["restart"] not in ("live", "restart"):
            raise ValueError(f"record {n}: restart is live or restart")
        _feed_number(record["free_space"], f"record {n}: free_space", 0, (1 << 63) - 1)
    return header, records


def feed_text(header: dict, records: list[dict]) -> bytes:
    lines = [f"{k}={header[k]}" for k in FEED_HEADER_KEYS]
    for n, record in enumerate(records, 1):
        lines.append(f"package={n}")
        order = ["from_identity", "from_version", "edition", "dos_sha256", "to_identity", "version", "url", "size", "sha256",
                 "restart", "notes_it", "notes_en", "free_space"]
        lines += [f"{k}={record[k]}" for k in order if k in record]
    return ("\n".join(lines) + "\n").encode("utf-8")


def slug(label: str) -> str:
    return re.sub(r"[^a-z0-9.-]", "", label.lower().replace(" ", "-"))


def size_text(n: int) -> str:
    """Windows units (1024-based): 850 KB, 12.3 MB, 1.2 GB."""
    if n < 1024:
        return f"{n} bytes"
    if n < 1 << 20:
        return f"{max(1, round(n / 1024))} KB"
    if n < 1 << 30:
        return f"{n / (1 << 20):.1f} MB"
    return f"{n / (1 << 30):.1f} GB"


def _utc_now() -> dt.datetime:
    return dt.datetime.now(dt.timezone.utc).replace(microsecond=0, tzinfo=None)


def _stamp(when: dt.datetime) -> str:
    return when.strftime("%Y-%m-%dT%H:%M:%SZ")


def read_notes(path: Path) -> dict[str, list[str]]:
    sections: dict[str, list[str]] = {}
    current = None
    for line in path.read_text(encoding="utf-8").splitlines():
        m = re.fullmatch(r"\[(en|it)\]\s*", line)
        if m:
            current = m.group(1)
            if current in sections:
                raise SystemExit(f"make_update: notes section [{current}] repeated")
            sections[current] = []
        elif current is not None:
            sections[current].append(line)
        elif line.strip():
            raise SystemExit("make_update: notes text before the first [en]/[it] section")
    out = {}
    for lang in ("en", "it"):
        if lang not in sections:
            raise SystemExit(f"make_update: notes section [{lang}] is required")
        paragraphs = [" ".join(x.strip() for x in block.splitlines()) for block in "\n".join(sections[lang]).split("\n\n")]
        paragraphs = [p for p in paragraphs if p.strip()]
        if not paragraphs:
            raise SystemExit(f"make_update: notes section [{lang}] is empty")
        out[lang] = paragraphs
    return out


def notes_page(lang: str, label: str, paragraphs: list[str]) -> str:
    esc = html.escape
    body = "\n".join(f"<p>{esc(p)}</p>" for p in paragraphs)
    return (f'<!DOCTYPE html>\n<html lang="{lang}">\n<head>\n<meta charset="utf-8">\n'
            f'<meta name="viewport" content="width=device-width, initial-scale=1">\n'
            f'<title>CiukiOS {esc(label)}</title>\n</head>\n<body>\n<h1>CiukiOS {esc(label)}</h1>\n{body}\n</body>\n</html>\n')


def _resolve(base: Path, value: str | None) -> Path | None:
    if not value:
        return None
    p = Path(value)
    return p if p.is_absolute() else (base / p).resolve()


def free_space_bound(package_bytes: int, payload_bytes: int, manifest: str, old_files) -> int:
    """Conservative upper bound of the free bytes C: needs: the downloaded package, the staged payload (a second copy of
    the data), the base sizes of every replaced, patched or removed path (the rollback set), the largest new file (the
    biggest temporary during its apply) and a 4 MiB margin."""
    folded = {p.casefold(): r for p, r in old_files.items()}
    rollback, largest = 0, 0
    for line in manifest.splitlines():
        if not line.startswith("file "):
            continue
        parts = line.split(" ")
        action = parts[1]
        if action == "patch":
            rollback += int(parts[4])
            largest = max(largest, int(parts[2]))
            continue
        path = line.split(" ", 4)[4]
        if action in ("replace", "remove"):
            rollback += folded.get(path.casefold(), ("", 0))[1]
        if action != "remove":
            largest = max(largest, int(parts[2]))
    return package_bytes + payload_bytes + rollback + largest + FEED_STAGE_MARGIN


def earlier_feeds(out: Path, channel: str, previous: str | None) -> list[tuple[Path, dict, list]]:
    """The feeds a new feed of this channel follows: --previous-feed (the published feed.txt) and a feed.txt already in
    --out. Each must parse and name the same channel."""
    paths = []
    if previous:
        if not Path(previous).is_file():
            raise SystemExit(f"make_update: the previous feed {previous} does not exist")
        paths.append(Path(previous))
    if (Path(out) / "updates" / channel / "feed.txt").is_file():
        paths.append(Path(out) / "updates" / channel / "feed.txt")
    feeds = []
    for path in paths:
        try:
            header, records = parse_feed(path.read_bytes())
        except ValueError as error:
            raise SystemExit(f"make_update: {path} is not a valid feed: {error}") from None
        if header["channel"] != channel:
            raise SystemExit(f"make_update: {path} is the feed of channel {header['channel']}, not {channel}")
        feeds.append((path, header, records))
    return feeds


def sequence_guard(sequence: int, feeds) -> None:
    """Always on (round 2): a client refuses a feed whose sequence does not exceed the one it accepted, so a new feed
    must exceed every earlier one; --force replaces a file in --out but never lowers this bar."""
    for path, header, _ in feeds:
        if sequence <= int(header["sequence"]):
            raise SystemExit(f"make_update: --sequence must exceed {header['sequence']}, the sequence of {path} "
                             "(--force does not change this)")


def uncovered(feeds, records) -> list[str]:
    """The computers an earlier feed served that the new release neither updates (no record starts from that
    identity) nor already counts as current (a record ends at it, as in a re-release of the same build): they
    would read 'another version' and stay behind. Round 3 (review finding 4): both ends of every earlier record
    count, the computers it updated (to_identity) and the computers it still offered a package to and that may
    not have installed it yet (from_identity)."""
    known = {r["from_identity"] for r in records} | {r["to_identity"] for r in records}
    missing = {}
    for _, _, old in feeds:
        for r in old:
            for identity, label in ((r["to_identity"], r["version"]),
                                    (r["from_identity"], r.get("from_version") or "the version before " + r["version"])):
                if identity not in known:
                    missing.setdefault(identity, f"{label} {r['edition']} ({identity[:12]})")
    return sorted(missing.values())


RELEASE_RECORD = Path("states") / "releases.json"


def release_record(out: Path) -> list[dict]:
    """The release record of --out (round 3): one row per feed `release` signed there, {channel, version,
    sequence, issued}; [] when there is none. It stays local with states/ and is never uploaded."""
    path = Path(out) / RELEASE_RECORD
    if not path.is_file():
        return []
    try:
        data = json.loads(path.read_text())
        rows = data["releases"]
        if data.get("schema_version") != 1 or not isinstance(rows, list) or not all(
                isinstance(r, dict) and isinstance(r.get("channel"), str) for r in rows):
            raise ValueError("schema")
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise SystemExit(f"make_update: {path} is not a valid release record ({error}): it lists the releases made "
                         "from this --out; repair it before signing a feed") from None
    return rows


def record_release(out: Path, channel: str, version: str, sequence: int, issued: str) -> None:
    rows = release_record(out)
    rows.append({"channel": channel, "version": version, "sequence": sequence, "issued": issued})
    path = Path(out) / RELEASE_RECORD
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".new")
    temporary.write_text(json.dumps({"schema_version": 1, "releases": rows}, indent=1) + "\n")
    temporary.replace(path)


def release(args) -> int:
    key, pub = Path(args.key), Path(args.pub)
    require_key(key)
    spec_path = Path(args.release).resolve()
    spec = json.loads(spec_path.read_text())
    base_dir = spec_path.parent
    channel, label, date = spec["channel"], spec["version"], spec["date"]
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,30}", channel):
        raise SystemExit("make_update: bad channel")
    if not 1 <= len(label.encode()) <= 47 or any(ord(c) < 32 or ord(c) > 126 for c in label) or not slug(label):
        raise SystemExit("make_update: the release label must be 1-47 printable ASCII bytes")
    if not 1 <= args.sequence <= FEED_U32:
        raise SystemExit("make_update: --sequence out of range")
    if args.valid_days < 1:
        raise SystemExit("make_update: --valid-days must be positive")
    feeds = earlier_feeds(Path(args.out), channel, args.previous_feed)
    if not feeds:
        raise SystemExit(f"make_update: no earlier feed of channel {channel}: pass --previous-feed with the published "
                         "feed.txt (a channel's first feed is made by feed-init)")
    sequence_guard(args.sequence, feeds)
    notes = read_notes(Path(args.notes))
    site = Path(args.out) / "updates" / channel
    if (site / "feed.txt").exists() and not args.force:
        raise SystemExit(f"make_update: {site / 'feed.txt'} exists; pass --force to replace a published release")
    new_images = {ed: _resolve(base_dir, v["image"]) for ed, v in spec["new"].items()}
    for ed, image in new_images.items():
        if not re.fullmatch(r"[a-z][a-z0-9-]{0,15}", ed) or not (image.parent / "build-manifest.json").exists():
            raise SystemExit(f"make_update: edition {ed!r}: image or its build-manifest.json is missing")
    packages_dir = site / "packages"
    # The installed file set after each package (the next release's "state" for machines that took this
    # package): outside the published updates/ tree.
    states_dir = Path(args.out) / "states"
    records, entries, created = [], [], []
    # A release can be installed in several ways (fresh from its ISO, or reached by an update that also retained
    # an older DOS base), each with its own identity: list each as another "earlier" entry with the same version.
    # Their package names then carry the installed identity's first 8 hex digits.
    plan = []
    for earlier in spec["earlier"]:
        for ed in sorted(set(spec["new"]) & {k for k in earlier if k not in ("version", "date")}):
            state = _resolve(base_dir, earlier[ed]["state"])
            plan.append((earlier["version"], ed, state, _resolve(base_dir, earlier[ed].get("image")),
                         identity_of(base_files(state)[0])))
    seen = {}
    for e_label, ed, _, _, identity in plan:
        seen[(slug(e_label), ed)] = seen.get((slug(e_label), ed), 0) + 1
    if len({p[4] + p[1] for p in plan}) != len(plan):
        raise SystemExit("make_update: two earlier entries describe the same installed identity and edition")
    for e_label, ed, state, installed, identity in plan:
        suffix = f"-{identity[:8]}" if seen[(slug(e_label), ed)] > 1 else ""
        name = f"ciukios-{slug(label)}-from-{slug(e_label)}-{ed}{suffix}.cup"
        out = packages_dir / name
        headers = {"title": f"CiukiOS {label}", "release": label, "base_version": e_label, "edition": ed}
        states_dir.mkdir(parents=True, exist_ok=True)
        built = build_packages(new_images[ed], state, out, key, None, pub, base_image_file=installed, delta=args.delta,
                               headers=headers, state_out=states_dir / (name[:-4] + ".state.json"))
        created.extend(built)
        if len(built) != 1:
            for package, state_file in built:
                package.unlink(missing_ok=True)
                if state_file:
                    state_file.unlink(missing_ok=True)
            raise SystemExit(f"make_update: {name} does not fit one package (it would split); not a feed-able release")
        data = out.read_bytes()
        manifest, signature, payload = parse_package(data)
        if not verify(manifest, signature, pub):
            raise SystemExit(f"make_update: {name}: package signature does not verify")
        text = manifest.decode("ascii")
        fields = dict(line.split("=", 1) for line in text.splitlines() if "=" in line and not line.startswith("file "))
        old_files, _ = base_files(state)
        dos = next((r[0] for p, r in old_files.items() if p.casefold() == "/system/dos/unified.img"), None)
        record = {"from_identity": fields["base_identity"], "from_version": e_label, "edition": ed,
                  "to_identity": fields["target_identity"], "version": label, "url": f"packages/{name}",
                  "size": str(len(data)), "sha256": sha256_bytes(data), "restart": fields["apply"],
                  "notes_it": f"notes/{slug(label)}-it.html", "notes_en": f"notes/{slug(label)}-en.html",
                  "free_space": str(free_space_bound(len(data), len(payload), text, old_files))}
        if dos:
            record["dos_sha256"] = dos
        records.append(record)
        entries.append({"version": label, "date": date, "edition": ed, "from_version": e_label,
                        "from_identity": record["from_identity"], "to_identity": record["to_identity"],
                        "for_en": f"For computers with CiukiOS {e_label}" + (" (Games edition)" if ed == "games" else ""),
                        "for_it": f"Per i computer con CiukiOS {e_label}" + (" (edizione Giochi)" if ed == "games" else ""),
                        "file": name, "url": record["url"], "size": len(data), "size_text": size_text(len(data)),
                        "sha256": record["sha256"], "restart": record["restart"]})
    if not records:
        raise SystemExit("make_update: no earlier release shares an edition with the new one")
    stranded = uncovered(feeds, records)
    if stranded:
        for package, state_file in created:      # nothing of a refused release stays in --out
            package.unlink(missing_ok=True)
            if state_file:
                state_file.unlink(missing_ok=True)
        raise SystemExit("make_update: the new release has no package for computers the previous feed served: "
                         + ", ".join(stranded) + "; add their installed states to \"earlier\"")
    issued = _utc_now()
    header = {"format": "1", "channel": channel, "sequence": str(args.sequence), "issued": _stamp(issued),
              "expires": _stamp(issued + dt.timedelta(days=args.valid_days))}
    feed = feed_text(header, records)
    parse_feed(feed)
    signature = sign_feed(feed, key)
    if not verify_feed(feed, signature, pub):
        raise SystemExit("make_update: the feed signature does not verify with the public key")
    if verify(feed, signature, pub):
        raise SystemExit("make_update: the feed signature verifies without the domain prefix (cross-protocol risk)")
    (site / "notes").mkdir(parents=True, exist_ok=True)
    for lang in ("en", "it"):
        (site / "notes" / f"{slug(label)}-{lang}.html").write_text(notes_page(lang, label, notes[lang]), encoding="utf-8")
    (site / "feed.txt").write_bytes(feed)
    (site / "feed.sig").write_bytes(signature)
    (site / "site.json").write_text(json.dumps({
        "schema_version": 1, "channel": channel, "sequence": args.sequence, "issued": header["issued"],
        "expires": header["expires"],
        "latest": {"version": label, "date": date, "notes_it": f"notes/{slug(label)}-it.html",
                   "notes_en": f"notes/{slug(label)}-en.html"}, "packages": entries}, indent=2, sort_keys=True) + "\n")
    record_release(Path(args.out), channel, label, args.sequence, header["issued"])
    print(f"{site}: feed sequence {args.sequence}, {len(records)} packages, expires {header['expires']}")
    return 0


def feed_init(args) -> int:
    """The first feed of a channel with no earlier release (round 2): header only, signed, so computers installed
    from that release's ISO read 'up to date' instead of a missing feed. A later `release` names it as
    --previous-feed and exceeds its sequence."""
    key, pub, channel = Path(args.key), Path(args.pub), args.channel
    require_key(key)
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,30}", channel):
        raise SystemExit("make_update: bad channel")
    if not 1 <= args.sequence <= FEED_U32:
        raise SystemExit("make_update: --sequence out of range")
    if args.valid_days < 1:
        raise SystemExit("make_update: --valid-days must be positive")
    feeds = earlier_feeds(Path(args.out), channel, args.previous_feed)
    # Round 3 (review finding 4): a channel's first feed is said, not assumed. Without an earlier feed (the
    # --previous-feed or one in --out) the operator states --first-release, and the release record of --out must
    # not list a release of the channel: a header-only feed signed there would tell every computer that took
    # one of those packages "up to date" and hide the packages from the rest.
    listed = [r for r in release_record(Path(args.out)) if r["channel"] == channel]
    if not feeds:
        if listed:
            last = listed[-1]
            raise SystemExit(f"make_update: {Path(args.out) / RELEASE_RECORD} lists {len(listed)} earlier release(s) of "
                             f"channel {channel} (the last {last.get('version')}, sequence {last.get('sequence')}) "
                             "but no earlier feed is given: pass --previous-feed with the published feed.txt")
        if not args.first_release:
            raise SystemExit(f"make_update: no earlier feed of channel {channel}: pass --previous-feed with the published "
                             "feed.txt, or --first-release when the channel has never had a release")
    elif args.first_release:
        raise SystemExit(f"make_update: --first-release, but channel {channel} already has a feed "
                         f"({feeds[0][0]}): leave --first-release out")
    sequence_guard(args.sequence, feeds)
    for path, _, records in feeds:
        if records:
            raise SystemExit(f"make_update: {path} already offers {len(records)} packages; feed-init is only for a "
                             "channel with no earlier release (use release or feed-resign)")
    site = Path(args.out) / "updates" / channel
    if (site / "feed.txt").exists() and not args.force:
        raise SystemExit(f"make_update: {site / 'feed.txt'} exists; pass --force to replace it")
    issued = _utc_now()
    header = {"format": "1", "channel": channel, "sequence": str(args.sequence), "issued": _stamp(issued),
              "expires": _stamp(issued + dt.timedelta(days=args.valid_days))}
    feed = feed_text(header, [])
    parse_feed(feed)
    signature = sign_feed(feed, key)
    if not verify_feed(feed, signature, pub):
        raise SystemExit("make_update: the feed signature does not verify with the public key")
    site.mkdir(parents=True, exist_ok=True)
    (site / "feed.txt").write_bytes(feed)
    (site / "feed.sig").write_bytes(signature)
    (site / "site.json").write_text(json.dumps({
        "schema_version": 1, "channel": channel, "sequence": args.sequence, "issued": header["issued"],
        "expires": header["expires"], "latest": None, "packages": []}, indent=2, sort_keys=True) + "\n")
    print(f"{site}: header-only feed sequence {args.sequence}, expires {header['expires']}")
    return 0


def feed_resign(args) -> int:
    require_key(Path(args.key))
    feed_path = Path(args.feed)
    header, records = parse_feed(feed_path.read_bytes())
    if not 1 <= args.sequence <= FEED_U32 or args.sequence <= int(header["sequence"]):
        raise SystemExit(f"make_update: --sequence must exceed the current {header['sequence']}")
    issued = _utc_now()
    header.update(sequence=str(args.sequence), issued=_stamp(issued),
                  expires=_stamp(issued + dt.timedelta(days=args.valid_days)))
    feed = feed_text(header, records)
    parse_feed(feed)
    signature = sign_feed(feed, Path(args.key))
    if not verify_feed(feed, signature, Path(args.pub)):
        raise SystemExit("make_update: the feed signature does not verify with the public key")
    feed_path.write_bytes(feed)
    feed_path.with_name("feed.sig").write_bytes(signature)
    site = feed_path.with_name("site.json")
    if site.exists():
        data = json.loads(site.read_text())
        data.update(sequence=args.sequence, issued=header["issued"], expires=header["expires"])
        site.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    print(f"{feed_path}: sequence {args.sequence}, expires {header['expires']}")
    return 0


def lan_address() -> str:
    """The address of the interface that reaches the LAN (a UDP socket's own
    address toward a private destination; nothing is sent)."""
    import socket
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("192.168.255.254", 9))
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


def private_address(host: str) -> bool:
    """RFC 1918 and link-local/loopback clients only (the LAN)."""
    import ipaddress
    try:
        a = ipaddress.ip_address(host)
    except ValueError:
        return False
    return a.is_private or a.is_loopback or a.is_link_local


class LanHandler(http.server.SimpleHTTPRequestHandler):
    def handle_one_request(self):
        if not private_address(self.client_address[0]):
            self.close_connection = True
            return
        super().handle_one_request()


def serve(args):
    directory = Path(args.dir)
    directory.mkdir(parents=True, exist_ok=True)
    bind = args.bind or lan_address()
    if not private_address(bind):
        raise SystemExit(f"make_update: refusing to bind {bind}: not a LAN address (pass --bind)")
    handler = lambda *a, **k: LanHandler(*a, directory=str(directory), **k)  # noqa: E731
    with http.server.ThreadingHTTPServer((bind, args.port), handler) as server:
        print(f"serving {directory} on http://{bind}:{args.port}/ (LAN clients only; Ctrl+C stops)", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    k = sub.add_parser("keygen")
    k.add_argument("--key", default=str(DEFAULT_KEY))
    k.add_argument("--force", action="store_true")
    b = sub.add_parser("build")
    b.add_argument("--base", required=True, help="the base image's build-manifest.json or ciukios.img")
    b.add_argument("--image", default=str(ROOT / "build/f0/ciukios.img"), help="the new canonical image (its build-manifest.json beside it)")
    b.add_argument("--out")
    b.add_argument("--layout-migration", action="store_true",
                   help="add capability=layout-migration=nlm1: the confirmed update migrates the volume to the native layout")
    b.add_argument("--key", default=str(DEFAULT_KEY))
    b.add_argument("--pub", default=str(PUBLIC_PEM))
    b.add_argument("--base-image-sha256", help="the SHA-256 of the installed base image when the base manifest lacks it")
    b.add_argument("--version")
    b.add_argument("--allow-same-identity", action="store_true", help="tests: package a build against itself")
    b.add_argument("--defer", action="append", default=[], help="split update: keep the base version of paths under this prefix")
    b.add_argument("--state-out", help="split update: write the installed file set after this package (the next --base)")
    b.add_argument("--base-image", help="the installed image (its files are the bases of patches; default: --base when it is an image)")
    b.add_argument("--retain-dos-base", action="append", default=[],
                   help="also retain UNIFIED.IMG from this older OS image (repeatable)")
    b.add_argument("--delta", default="auto", choices=("auto", "always", "never"),
                   help="CDL1 patches for replaced files: auto = when the installed kernel reads them")
    b.add_argument("--delta-threshold", type=float, default=DELTA_THRESHOLD, help="largest delta, as a fraction of the file")
    b.add_argument("--budget", type=int, help="free bytes on the system volume before the upload: split automatically to fit")
    b.add_argument("--free-bytes", type=int,
                   help="refuse before writing packages if staging (including upload) exceeds this free space; does not request splitting")
    b.add_argument("--max-part-bytes", type=int, help="maximum complete package bytes; default: installed agent's limit "
                   "(32 MiB through img48 or unknown base, u32 container with package-stream=u32)")
    b.add_argument("--rollback-bytes", type=int, default=0, help="bytes of the rollback set already on the machine (purged by the next apply)")
    b.add_argument("--cluster-bytes", type=int, default=4096, help="the system volume's cluster size")
    b.add_argument("--with-private-payloads", action="store_true",
                   help="also ship the image's private payloads (owner's own machine only; docs/design/private-payloads.md)")
    sf = sub.add_parser("soundfont", help="build the separate optional full FluidR3 bank CUP")
    sf.add_argument("--base", required=True, help="installed build/state manifest or image")
    sf.add_argument("--base-image", help="installed image for agent capability checks with a manifest base")
    sf.add_argument("--out", required=True)
    sf.add_argument("--folder", help="prepared pinned SoundFont directory")
    sf.add_argument("--key", default=str(DEFAULT_KEY))
    sf.add_argument("--pub", default=str(PUBLIC_PEM))
    sf.add_argument("--free-bytes", type=int)
    i = sub.add_parser("inspect")
    i.add_argument("package")
    i.add_argument("--pub", default=str(PUBLIC_PEM))
    i.add_argument("--base-image", help="check every patch's result against this installed image")
    s = sub.add_parser("serve")
    s.add_argument("--dir", default=str(ROOT / "build/f0/update"))
    s.add_argument("--bind", help="LAN address to listen on (default: the interface toward the LAN)")
    s.add_argument("--port", type=int, default=8080)
    r = sub.add_parser("release", help="build the per-release packages, the signed feed, notes and site.json into --out")
    r.add_argument("--release", required=True, help="release.json: channel, version, date, new images, earlier releases")
    r.add_argument("--notes", required=True, help="text file with [en] and [it] sections")
    r.add_argument("--out", required=True)
    r.add_argument("--sequence", type=int, required=True)
    r.add_argument("--valid-days", type=int, default=90)
    r.add_argument("--previous-feed", help="the published feed.txt (required unless --out holds one): the sequence must "
                   "exceed it and every computer it updated must find a package")
    r.add_argument("--key", default=str(DEFAULT_KEY))
    r.add_argument("--pub", default=str(PUBLIC_PEM))
    r.add_argument("--delta", default="auto", choices=("auto", "always", "never"))
    r.add_argument("--force", action="store_true", help="replace an existing feed in --out (the sequence must still exceed it)")
    fi = sub.add_parser("feed-init", help="sign a header-only feed for a channel with no earlier release")
    fi.add_argument("--channel", required=True)
    fi.add_argument("--out", required=True)
    fi.add_argument("--sequence", type=int, required=True)
    fi.add_argument("--valid-days", type=int, default=90)
    fi.add_argument("--previous-feed", help="an earlier header-only feed of the channel: the sequence must exceed it")
    fi.add_argument("--first-release", action="store_true",
                    help="the channel has never had a release (required without --previous-feed or a feed in --out; "
                         "refused when the release record of --out lists one)")
    fi.add_argument("--key", default=str(DEFAULT_KEY))
    fi.add_argument("--pub", default=str(PUBLIC_PEM))
    fi.add_argument("--force", action="store_true", help="replace an existing feed in --out (the sequence must still exceed it)")
    fr = sub.add_parser("feed-resign", help="renew a feed's sequence and validity and sign it again")
    fr.add_argument("--feed", required=True)
    fr.add_argument("--sequence", type=int, required=True)
    fr.add_argument("--valid-days", type=int, default=90)
    fr.add_argument("--key", default=str(DEFAULT_KEY))
    fr.add_argument("--pub", default=str(PUBLIC_PEM))
    args = parser.parse_args(argv)
    if args.command in ("build", "soundfont"):
        require_key(Path(args.key))           # before reading images (sign() checks again for library callers)
    if args.command == "keygen":
        keygen(args)
    elif args.command == "build":
        global LAYOUT_MIGRATION
        LAYOUT_MIGRATION = args.layout_migration
        build_packages(Path(args.image), Path(args.base), Path(args.out) if args.out else None, Path(args.key),
                       args.base_image_sha256, Path(args.pub), args.version, args.allow_same_identity,
                       tuple(args.defer), Path(args.state_out) if args.state_out else None,
                       base_image_file=Path(args.base_image) if args.base_image else None, delta=args.delta,
                       delta_threshold=args.delta_threshold, budget=args.budget, rollback_bytes=args.rollback_bytes,
                       cluster=args.cluster_bytes, with_private_payloads=args.with_private_payloads,
                       max_part_bytes=args.max_part_bytes, retain_dos_base=tuple(Path(p) for p in args.retain_dos_base),
                       free_bytes=args.free_bytes)
    elif args.command == "soundfont":
        build_soundfont(Path(args.base),Path(args.out),Path(args.key),Path(args.pub),
                        Path(args.folder) if args.folder else None,args.free_bytes,
                        Path(args.base_image) if args.base_image else None)
    elif args.command == "inspect":
        return inspect(args)
    elif args.command == "release":
        return release(args)
    elif args.command == "feed-init":
        return feed_init(args)
    elif args.command == "feed-resign":
        return feed_resign(args)
    elif args.command == "serve":
        serve(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())

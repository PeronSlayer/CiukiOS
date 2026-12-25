#!/usr/bin/env python3
"""Build and statically verify the canonical Ciuki F0 MBR/FAT32 disk."""
# SPDX-License-Identifier: GPL-2.0-only
import argparse
import hashlib
import importlib.util
import errno
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
SECTOR = 512
PART_LBA = 2048
FAT_RESERVED = 160
BLACKBOX_DESCRIPTOR = 8
BLACKBOX_FIRST = 32
BLACKBOX_SECTORS = 128
# G14 boot-status sector CBS1 (src/kernel/include/ciuki/bootstat.h).
BOOTSTAT_SECTOR = 9
# fx-kmod KM11/R2-2: the raw CKA1 attempt store of audio/network modules,
# partition sectors 10 and 11 (docs/design/kernel-modules.md KM11). The
# image carries them as zero; the kernel binds and adopts them (all-zero
# only with the black-box descriptor present).
ATTEMPT_STORE_SECTOR = 10
ATTEMPT_STORE_SECTORS = 2
# fx-kmod KM7/KM15: kernel modules live in /system/Modules (folder ID 90,
# /CiukiOS/System/Modules on a native layout); the dbg sidecars stay out.
MODULES_DIR = "/system/Modules"
# G14 System File Checker baseline (docs/design/startup-recovery.md 2.6):
# system payloads only; mutable and regenerated data stays out.
SFC_INCLUDE = ("/system/tests/demo", "/system/tests/gfxdemo", "/system/tests/libc_smoke", "/system/tests/sectest", "/programs/", "/system/vmm.elf", "/system/fatresz", "/system/modules/", "/system/fonts/", "/system/icons/", "/system/assets/",
               "/system/hwids/", "/system/rescue/", "/system/cursors/", "/system/sounds/", "/system/win32/", "/system/netsurf/",
               "/system/wallpapers/", "/system/firmware/", "/windows/system/", "/windows/fonts/", "/windows/cdplayer.exe", "/windows/dialer.exe",
               "/system/services/", "/windows/command/",   # img34: command tools; fx-ota M4: accounts, logon, logon-ui, registry follow the kernel ABI; in the identity
               "/system/locale/",   # fx-l10n: compiled message catalogs (docs/design/localization.md)
               "/system/dos/bases/",  # fx-dosrebase: immutable journal bases
               "/system/areatest/", "/system/win16/", "/windows/hh.exe", "/windows/winhlp32.exe", "/windows/wscript.exe",
               "/windows/twain_32.dll", "/system/dos4gw.exe", "/system/licenses/",   # 2026-11-19: system payloads updates never refreshed (area self-test manifest missing on the trial machine)
               "/system/soundfonts/fluidr3_ciuki.sf2", "/system/soundfonts/fluidr3_ciuki.dls") + tuple(
                   row["path"].casefold() for row in json.loads((ROOT / "config/stockapps.json").read_text())["programs"])
# Optional/user banks are outside the mandatory baseline.
IMAGE_BYTES = 512 * 1024 * 1024
HEADER = struct.Struct("<4sHHIHH")
DEFAULT_CONFIG = b"safe=0 serial=1\n"
sys.dont_write_bytecode = True
SDK = ROOT / "build/tools/ciuki-sdk"
LUA = ROOT / "build/apps/lua"
DESKTOP = ROOT / "build/apps/desktop"
TEST_PATH = "/system/tests/lua-5.4.8-tests"
WALLPAPERS = ("Ciuk1.png", "Ciuk2.png", "Ciuk3.png")
WALLPAPER_SIZES = ((800, 600), (1024, 768), (1280, 800), (1280, 1024), (1400, 1050))


def default_settings_payloads():
    """Seed the fresh machine's region without baking in an RTC/DST bias."""
    return {"/system/settings/desktop.cfg": ROOT / "config/desktop-defaults.cfg"}


def wallpaper_cache_payloads(out=None):
    """Pre-render the default with the production C renderer, never a PIL substitute."""
    out = Path(out) if out is not None else DESKTOP / "wallpaper-cache"
    source = ROOT / "assets/wallpapers/ciuki/Ciuk2.png"
    # The cache identity of /system/ sources ignores the FAT mtime (f2-90b), so
    # the checkout time of the asset no longer affects the seeded file names.
    mtime = 0
    units = ("render_wallpaper.c", "wallpaper_io.c", "wallpaper.c", "image.c", "settings.c", "theme.c")
    inputs = {"sources": {name: sha256(ROOT / "apps/desktop" / name) for name in (*units, "wallpaper_io.h", "wallpaper.h", "settings.h", "theme.h", "ui_fonts.h", "desktop.h", "start-orb.h", "shell.h", "credits.inc", "protocol.h")},
              "stb_sha256": sha256(ROOT / "third_party/stb/stb_image.h"),
              "wallpaper_decoders": {str(p.relative_to(ROOT)): sha256(p) for p in
                  sorted([ROOT / "apps/desktop/image_jpeg.inc", ROOT / "apps/desktop/image_png.inc",
                          ROOT / "apps/desktop/personal_dir.h", ROOT / "apps/desktop/profile_path.h",
                          ROOT / "sdk/private/machine_folders.h",
                          *(ROOT / "third_party/ijg-wallpaper").glob("*.[ch]"),
                          *(ROOT / "third_party/zlib-wallpaper").glob("*.[ch]")])},
              "source_sha256": sha256(source), "source_size": source.stat().st_size}
    manifest = out / "manifest.json"
    try:
        record = json.loads(manifest.read_text())
        valid = record["inputs"] == inputs and len(record["files"]) == len(WALLPAPER_SIZES) and all(
            (out / name).stat().st_size == frame["size"] and sha256(out / name) == frame["sha256"]
            for name, frame in record["files"].items())
    except (OSError, ValueError, KeyError):
        valid = False
    if not valid:
        out.mkdir(parents=True, exist_ok=True)
        # Regenerate this derived staging directory, including obsolete keys.
        for path in out.glob("*.raw"):
            path.unlink()
        with tempfile.TemporaryDirectory(prefix="render-", dir=out) as temporary:
            tool = Path(temporary) / "render-wallpaper"
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(ROOT / "apps/desktop" / name) for name in units), "-o", str(tool)], check=True)
            result = subprocess.run(["nice", "-n", "19", str(tool), str(source), str(out), str(mtime)], check=True,
                                    capture_output=True, text=True)
        names = result.stdout.splitlines()
        require(len(names) == len(WALLPAPER_SIZES), "default wallpaper cache resolutions")
        record = {"inputs": inputs, "format": "XRGB8888 little-endian B,G,R,0", "mode": "fill", "colour": "2b4a63",
                  "source_path": "/system/wallpapers/Ciuk2.png", "files": {}}
        for name, (width, height) in zip(names, WALLPAPER_SIZES):
            require(Path(name).name == name and name.endswith(f"-{width}x{height}-fill.raw"), "wallpaper cache key")
            path = out / name
            require(path.stat().st_size == width * height * 4, "wallpaper cache frame size")
            record["files"][name] = {"sha256": sha256(path), "size": path.stat().st_size, "width": width, "height": height}
        manifest.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
    return {f"/System/cache/wallpaper/{name}": out / name for name in record["files"]}, record


def wallpaper_thumbnail_payloads(out=None):
    """Only asset staging: three small raw previews, never a disk-image build."""
    out = Path(out) if out is not None else DESKTOP / "wallpaper-cache/thumbnails"
    units = ("render_wallpaper.c", "wallpaper_io.c", "wallpaper.c", "image.c", "settings.c", "theme.c")
    inputs = {"sources": {name: sha256(ROOT / "apps/desktop" / name) for name in
                         (*units, "wallpaper_io.h", "wallpaper.h", "settings.h", "theme.h", "ui_fonts.h", "desktop.h", "start-orb.h", "shell.h", "protocol.h")},
              "stb_sha256": sha256(ROOT / "third_party/stb/stb_image.h"),
              "wallpaper_decoders": {str(p.relative_to(ROOT)): sha256(p) for p in
                  sorted([ROOT / "apps/desktop/image_jpeg.inc", ROOT / "apps/desktop/image_png.inc",
                          ROOT / "apps/desktop/personal_dir.h", ROOT / "apps/desktop/profile_path.h",
                          ROOT / "sdk/private/machine_folders.h",
                          *(ROOT / "third_party/ijg-wallpaper").glob("*.[ch]"),
                          *(ROOT / "third_party/zlib-wallpaper").glob("*.[ch]")])},
              "wallpapers": {name: sha256(ROOT / "assets/wallpapers/ciuki" / name) for name in WALLPAPERS},
              "format": "XRGB8888 little-endian B,G,R,0", "width": 192, "height": 144}
    names = {Path(name).stem + "-192x144.raw" for name in WALLPAPERS}
    manifest = out / "manifest.json"
    try:
        record = json.loads(manifest.read_text())
        valid = record["inputs"] == inputs and set(record["files"]) == names and all(
            frame["size"] == 192 * 144 * 4 and (out / name).stat().st_size == frame["size"] and
            sha256(out / name) == frame["sha256"] for name, frame in record["files"].items())
    except (OSError, ValueError, KeyError):
        valid = False
    if not valid:
        out.mkdir(parents=True, exist_ok=True)
        record = {"inputs": inputs, "files": {}}
        with tempfile.TemporaryDirectory(prefix="render-", dir=out) as temporary:
            tool = Path(temporary) / "render-wallpaper"
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(ROOT / "apps/desktop" / name) for name in units), "-o", str(tool)], check=True)
            for source in WALLPAPERS:
                name = Path(source).stem + "-192x144.raw"
                path = out / name
                subprocess.run(["nice", "-n", "19", str(tool), str(ROOT / "assets/wallpapers/ciuki" / source),
                                str(path), "thumbnail"], check=True)
                require(path.stat().st_size == 192 * 144 * 4, "system wallpaper thumbnail size")
                record["files"][name] = {"sha256": sha256(path), "size": path.stat().st_size,
                                         "width": 192, "height": 144, "source_path": "/system/wallpapers/" + source}
        manifest.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
    return {f"/System/cache/wallpaper/thumbnails/{name}": out / name for name in record["files"]}, record


def run(*args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True,
                   env=dict(os.environ, TZ="UTC", LC_ALL="C"))


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


# The loader (src/boot/ciukldr/elf.inc) refuses a kernel file above this size
# and reads the whole file at boot; the limit is read from the loader source so
# the two cannot drift apart. The installed kernel may use at most
# KERNEL_BUDGET_PERCENT of it (lead decision fx-6, 2026-10-23).
LOADER_ELF_INC = ROOT / "src/boot/ciukldr/elf.inc"
# Lead 2026-11-26: 80 % as a bridge until fx-kmod K2 moves the graphics families into loadable modules
# (the installed kernel is 12,664,128 bytes = 75.5 % on 01e2fc6d6 after the DRM/DDX/Mesa ports);
# the loader's own limit (src/boot/ciukldr/elf.inc) is unchanged. Back to 75 % once K2 lands.
KERNEL_BUDGET_PERCENT = 80


def loader_kernel_limit(source=None):
    """The loader's kernel file size limit in bytes, parsed from elf.inc."""
    text = Path(source or LOADER_ELF_INC).read_text()
    found = re.search(r"cmp\s+dword\s+\[found_size\]\s*,\s*(0x[0-9A-Fa-f]+|\d+)\s*(?:;[^\n]*)?\n\s*ja\s+elf_error", text)
    require(found is not None, "loader kernel size limit not found in elf.inc")
    return int(found.group(1), 0)


def check_kernel_budget(installed, limit=None):
    """Fail the build when the installed kernel uses more than KERNEL_BUDGET_PERCENT of the loader limit."""
    limit = loader_kernel_limit() if limit is None else limit
    size = Path(installed).stat().st_size
    require(size * 100 <= limit * KERNEL_BUDGET_PERCENT,
            f"installed kernel is {size} bytes, above {KERNEL_BUDGET_PERCENT} % of the loader limit "
            f"({limit} bytes, src/boot/ciukldr/elf.inc)")
    return size, limit


def elf32_layout(data, label="kernel"):
    """(entry, program headers, section names) of a little-endian ELF32 file."""
    require(data[:7] == b"\x7fELF\x01\x01\x01", f"{label} is not a little-endian ELF32 file")
    entry, phoff, shoff = struct.unpack_from("<III", data, 24)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from("<HHHHH", data, 42)
    require(phentsize == 32 and phnum >= 1 and (not shnum or shentsize == 40), f"{label} ELF header")
    phdrs = [struct.unpack_from("<8I", data, phoff + i * 32) for i in range(phnum)]
    names = []
    if shnum:
        sections = [struct.unpack_from("<10I", data, shoff + i * 40) for i in range(shnum)]
        strings = sections[shstrndx]
        table = data[strings[4]:strings[4] + strings[5]]
        names = [table[sec[0]:table.index(b"\0", sec[0])].decode("ascii") for sec in sections]
    return entry, phdrs, names


def strip_elf(full, installed, label="kernel"):
    """Write `installed`: `full` without its DWARF sections.

    llvm-objcopy --strip-debug drops only the debug sections; the loaded
    segments, the program headers and .symtab/.strtab stay. The same input
    gives the same bytes. The result is checked against `full`: same ELF
    type, entry and program headers, byte-identical file-backed segments, no
    debug section left."""
    tool = shutil.which("llvm-objcopy")
    require(tool is not None, "missing host tool: llvm-objcopy")
    full, installed = Path(full), Path(installed)
    installed.parent.mkdir(parents=True, exist_ok=True)
    installed.unlink(missing_ok=True)
    run(tool, "--strip-debug", full, installed)
    original, stripped = full.read_bytes(), installed.read_bytes()
    a, b = elf32_layout(original, label), elf32_layout(stripped, label)
    require(a[0] == b[0] and a[1] == b[1] and original[16:18] == stripped[16:18],
            f"stripped {label} changed its entry or program headers")
    # A linker-made first segment usually maps the ELF header itself (offset
    # 0). Only the section-table fields (e_shoff, e_shentsize, e_shnum,
    # e_shstrndx) legitimately change; every other header byte, and every
    # segment byte after the header, must be identical.
    require(original[:32] == stripped[:32] and original[36:46] == stripped[36:46],
            f"stripped {label} changed its ELF header")
    for _kind, offset, _vaddr, _paddr, filesz, _memsz, _flags, _align in a[1]:
        start = max(offset, 52)
        require(original[start:offset + filesz] == stripped[start:offset + filesz],
                f"stripped {label} changed a loaded segment")
    require(not [n for n in b[2] if n.startswith((".debug", ".zdebug"))], f"stripped {label} still has debug sections")
    return installed


def strip_kernel(full, installed):
    """The image's kernel (fx-6): see strip_elf."""
    return strip_elf(full, installed, "kernel")


def is_native_elf(path):
    """True for a little-endian ELF32 executable (ET_EXEC/ET_DYN with program
    headers): the files the loader runs. Relocatable objects (the SDK's crt
    files), archives, PE files and data are not."""
    with Path(path).open("rb") as stream:
        head = stream.read(52)
    if len(head) < 52 or head[:7] != b"\x7fELF\x01\x01\x01":
        return False
    etype = struct.unpack_from("<H", head, 16)[0]
    phnum = struct.unpack_from("<H", head, 44)[0]
    return etype in (2, 3) and phnum >= 1


def strip_payloads(sources, stage):
    """fx-12: replace every native ELF source by its --strip-debug copy.

    `sources` maps image path -> file; a native ELF entry is rewritten in
    place to a copy under `stage` (deterministic name, checked by strip_elf);
    other entries, PE files included, are untouched. The build/apps outputs
    keep the complete files. Entries already under `stage` are skipped.
    Returns one record per stripped file for build-manifest.json."""
    stage = Path(stage)
    records, done = [], {}
    for name, source in sorted(sources.items()):
        source = Path(source)
        if stage in source.parents or not is_native_elf(source):
            continue
        if source not in done:
            target = stage / hashlib.sha256(str(source).encode()).hexdigest()[:16] / source.name
            done[source] = strip_elf(source, target, f"payload {name}")
        installed = done[source]
        sources[name] = installed
        records.append({"path": name, "full_sha256": sha256(source), "full_bytes": source.stat().st_size,
                        "installed_sha256": sha256(installed), "installed_bytes": installed.stat().st_size})
    return records


def read_version():
    """SemVer identity (version, core, stage, number, display) from config/version.json, the single
    source of the CiukiOS version (validated by scripts/ciuki_version.py)."""
    spec = importlib.util.spec_from_file_location("ciuki_version", ROOT / "scripts/ciuki_version.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.load()


def voodoo_recipe():
    """scripts/win32/voodoo.py, loaded by path like the other build helpers (this script runs as
    python3 scripts/build_image.py, where the repository root is not on sys.path)."""
    spec = importlib.util.spec_from_file_location("ciuki_voodoo_recipe", ROOT / "scripts/win32/voodoo.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def glmodules_recipe():
    """scripts/win32/glmodules.py (fx-gpuhist round 18), loaded by path like voodoo_recipe."""
    spec = importlib.util.spec_from_file_location("ciuki_glmodules_recipe", ROOT / "scripts/win32/glmodules.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# fx-relaudit round 2: /system/licenses name -> third_party/ notice (exact bytes).
RELAUDIT_NOTICES = {
    "dosfsck-NOTICE.txt": "dosfsck/NOTICE.txt",
    "Linux-DRM-6.1.100-NOTICE.txt": "linux-drm-6.1.100/NOTICE.txt",
    "Linux-netport2-6.12-NOTICE.txt": "linux-netport2-6.12/NOTICE.txt",
    "Linux-netport2-6.12-PATCHES.md": "linux-netport2-6.12/PATCHES.md",
    "Linux-PCMCIA-6.12-NOTICE.txt": "linux-pcmcia-6.12/NOTICE.txt",
    "pcmciautils-018-COPYING.txt": "linux-pcmcia-6.12/pcmciautils/COPYING",
    "I740-DDX-COPYING.txt": "xf86-video-i740-1.3.6/upstream/COPYING",
    "MGA-DDX-NOTICE.txt": "xf86-video-mga-2.0.1/NOTICE.txt",
    "MGA-DDX-COPYING.txt": "xf86-video-mga-2.0.1/upstream/COPYING",
    "OpenChrome-DDX-NOTICE.txt": "xf86-video-openchrome-0.6.0/NOTICE.txt",
    "OpenChrome-DDX-COPYING.txt": "xf86-video-openchrome-0.6.0/upstream/COPYING",
    "R128-DDX-NOTICE.txt": "xf86-video-r128-6.12.1/NOTICE.txt",
    "R128-DDX-COPYING.txt": "xf86-video-r128-6.12.1/upstream/COPYING",
    "Trident-DDX-NOTICE.txt": "xf86-video-trident-1.4.0/NOTICE.txt",
    # Lead fix 2026-12-24 (1.0.0-beta.1 dry run): the notices of the imports
    # integrated since round 2 (Intel UXA, Chrome9 modesetting and KMS
    # support, ACPI backlight detection, X.Org font/Xv protocol and libXfont).
    "Intel-DDX-NOTICE.txt": "xf86-video-intel-2.21.15/NOTICE.txt",
    "Modesetting-DDX-NOTICE.txt": "xf86-video-modesetting-0.9.0/NOTICE.txt",
    "Modesetting-DDX-COPYING.txt": "xf86-video-modesetting-0.9.0/COPYING",
    "Linux-ACPI-6.1.100-NOTICE.txt": "linux-acpi-6.1.100/NOTICE.txt",
    "Linux-Chrome9-support-README.md": "linux-chrome9-support/README.md",
    "fontsproto-2.1.0-COPYING.txt": "fontsproto-2.1.0/COPYING",
    "libXfont-1.4.1-COPYING.txt": "libXfont-1.4.1/COPYING",
    "videoproto-2.3.2-Xv.h": "videoproto-2.3.2/Xv.h",
    "videoproto-2.3.2-Xvproto.h": "videoproto-2.3.2/Xvproto.h",
}


def desktop_license_payloads(nouveau61_link=None):
    """Desktop dependencies' licence/notice/provenance inventory.
    nouveau61_link: the kernel switch the notices follow (None: the value in
    scripts/build_kernel.py; tests pass the other value)."""
    sources = {f"/system/licenses/{name}": ROOT / "third_party/stb/LICENSE"
               for name in ("stb_image.txt", "stb_image_write.txt", "stb_vorbis.txt")}
    sources["/system/licenses/Wallpaper-IJG.txt"] = ROOT / "third_party/ijg-wallpaper/README"
    sources["/system/licenses/Wallpaper-IJG-UPSTREAM.md"] = ROOT / "third_party/ijg-wallpaper/UPSTREAM.md"
    sources["/system/licenses/Wallpaper-zlib.txt"] = ROOT / "third_party/zlib-wallpaper/LICENSE"
    sources["/system/licenses/Wallpaper-zlib-UPSTREAM.md"] = ROOT / "third_party/zlib-wallpaper/UPSTREAM.md"
    # Retained binary inputs reconciled by fx-audiomore's integration inventory.
    for name, source in (
        ("Forcedeth-NOTICE.txt", "linux-forcedeth/README.md"),
        ("Forcedeth-GPL-2.txt", "linux-forcedeth/GPL-2.0"),
        ("PATA-AMD-NOTICE.txt", "linux-pata-amd/NOTICE.txt"),
        ("PATA-AMD-GPL-2.txt", "linux-pata-amd/upstream/LICENSES/preferred/GPL-2.0"),
        ("R8169-GPL-2.txt", "linux-r8169-6.12/COPYING"),
        ("SiS900-NOTICE.txt", "linux-sis900/README.md"),
        ("SiS900-GPL-2.txt", "linux-sis900/GPL-2.0"),
        ("Linux-net-MII-NOTICE.txt", "linux-net-6.12/README.md"),
        ("Linux-net-MII-GPL-2.txt", "linux-net-6.12/GPL-2.0"),
        ("Linux-net-MII-syscall-note.txt", "linux-net-6.12/Linux-syscall-note"),
        ("SiS-DDX-NOTICE.txt", "xf86-video-sis-0.12.0/NOTICE.txt"),
        ("SiS-DDX-COPYING.txt", "xf86-video-sis-0.12.0/upstream/COPYING"),
    ):
        sources[f"/system/licenses/{name}"] = ROOT / "third_party" / source
    sources["/system/licenses/TIFF-fax.txt"] = ROOT / "third_party/tiff/LICENSE"
    sources["/system/licenses/TIFF-fax-UPSTREAM.json"] = ROOT / "third_party/tiff/UPSTREAM.json"
    sources["/system/licenses/Yamaha-DS1-NOTICE.txt"] = ROOT / "third_party/yamaha/NOTICE.txt"
    sources["/system/licenses/Yamaha-DS1-UPSTREAM.json"] = ROOT / "third_party/yamaha/UPSTREAM.json"
    sources["/system/licenses/minimp3.txt"] = ROOT / "third_party/minimp3/LICENSE"
    sources["/system/licenses/Linux-MII-NOTICE.txt"] = ROOT / "third_party/linux-net-6.12/README.md"
    sources["/system/licenses/Linux-MII-GPL-2.txt"] = ROOT / "third_party/linux-net-6.12/GPL-2.0"
    sources["/system/licenses/Linux-MII-syscall-note.txt"] = ROOT / "third_party/linux-net-6.12/Linux-syscall-note"
    # Historical sources retain their notices even while runtime ports are pending.
    sources["/system/licenses/Mesa-historical-NOTICE.txt"] = ROOT / "third_party/mesa-6.5.3-historical/NOTICE.txt"
    sources["/system/licenses/Mesa-historical-UPSTREAM.json"] = ROOT / "third_party/mesa-6.5.3-historical/UPSTREAM.json"
    sources["/system/licenses/ViRGE-historical-DRM-NOTICE.txt"] = ROOT / "third_party/historical-dri1-drm/s3v/NOTICE.txt"
    sources["/system/licenses/ViRGE-historical-DRM-UPSTREAM.json"] = ROOT / "third_party/historical-dri1-drm/s3v/UPSTREAM.json"
    sources["/system/licenses/Trident-historical-DRM-NOTICE.txt"] = ROOT / "third_party/historical-dri1-drm/trident/NOTICE.txt"
    sources["/system/licenses/Trident-historical-DRM-UPSTREAM.json"] = ROOT / "third_party/historical-dri1-drm/trident/UPSTREAM.json"
    sources["/system/licenses/ViRGE-historical-DDX-NOTICE.txt"] = ROOT / "third_party/historical-dri1-ddx/s3v/NOTICE.txt"
    sources["/system/licenses/ViRGE-historical-DDX-UPSTREAM.json"] = ROOT / "third_party/historical-dri1-ddx/s3v/UPSTREAM.json"
    sources["/system/licenses/Trident-historical-DDX-NOTICE.txt"] = ROOT / "third_party/historical-dri1-ddx/trident/NOTICE.txt"
    sources["/system/licenses/Trident-historical-DDX-UPSTREAM.json"] = ROOT / "third_party/historical-dri1-ddx/trident/UPSTREAM.json"
    sources["/system/licenses/Mesa-7.11.2-NOTICE.txt"] = ROOT / "third_party/mesa-7.11.2/NOTICE.txt"
    sources["/system/licenses/Mesa-7.11.2-UPSTREAM.json"] = ROOT / "third_party/mesa-7.11.2/UPSTREAM.json"
    sources["/system/licenses/Mesa-Bison-GPL-3.txt"] = ROOT / "third_party/mesa-7.11.2/docs/COPYING.GPL-3"
    sources["/system/licenses/Savage-DRM-NOTICE.txt"] = ROOT / "third_party/linux-savage-drm/NOTICE.txt"
    sources["/system/licenses/S3ViRGE-DDX-NOTICE.txt"] = ROOT / "third_party/xf86-video-s3virge-1.10.4/NOTICE.txt"
    sources["/system/licenses/S3ViRGE-DDX-UPSTREAM.json"] = ROOT / "third_party/xf86-video-s3virge-1.10.4/UPSTREAM.json"
    # fx-redsmisc: the other X.Org DDX drivers compiled into the kernel (scripts/build_kernel.py) keep their
    # upstream MIT/X11 notices in the image as well (docs/credits.md, System).
    for name, folder in (("Mach64", "xf86-video-mach64-6.9.7"), ("TDFX", "xf86-video-tdfx-1.5.0"),
                         ("Cirrus", "xf86-video-cirrus-1.5.3"),
                         ("Riva128", "xf86-video-nv-2.1.17")):
        sources[f"/system/licenses/{name}-DDX-NOTICE.txt"] = ROOT / "third_party" / folder / "NOTICE.txt"
        sources[f"/system/licenses/{name}-DDX-COPYING.txt"] = ROOT / "third_party" / folder / "upstream/COPYING"
        sources[f"/system/licenses/{name}-DDX-UPSTREAM.json"] = ROOT / "third_party" / folder / "UPSTREAM.json"
    sources["/system/licenses/Savage-DDX-COPYING.txt"] = ROOT / "third_party/xf86-video-savage-2.3.9/upstream/COPYING"
    sources["/system/licenses/Savage-DDX-README.md"] = ROOT / "third_party/xf86-video-savage-2.3.9/README.md"
    sources["/system/licenses/VESA-DDX-COPYING.txt"] = ROOT / "third_party/xf86-video-vesa-2.3.0/upstream/COPYING"
    sources["/system/licenses/VESA-DDX-UPSTREAM.json"] = ROOT / "third_party/xf86-video-vesa-2.3.0/UPSTREAM.json"
    sources["/system/licenses/Xorg-Server-1.7.7-COPYING.txt"] = ROOT / "third_party/xorg-server-headers/COPYING"
    sources["/system/licenses/Xorg-Server-1.7.7-UPSTREAM.json"] = ROOT / "third_party/xorg-server-headers/UPSTREAM.json"
    sources["/system/licenses/Savage-DRM-GPL-2.txt"] = ROOT / "third_party/linux-savage-drm/COPYING.GPL-2"
    sources["/system/licenses/Savage-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-savage-drm/UPSTREAM.json"
    # fx-agpport: Linux v6.1.100 agpgart, chipset backends and drm_agpsupport.c in the kernel.
    sources["/system/licenses/AGPGART-NOTICE.txt"] = ROOT / "third_party/linux-agpgart/NOTICE.txt"
    sources["/system/licenses/AGPGART-GPL-2.txt"] = ROOT / "third_party/linux-agpgart/COPYING.GPL-2"
    sources["/system/licenses/AGPGART-UPSTREAM.json"] = ROOT / "third_party/linux-agpgart/UPSTREAM.json"
    sources["/system/licenses/AGPGART-SHA256SUMS.txt"] = ROOT / "third_party/linux-agpgart/SHA256SUMS"
    # fx-usbhid: Linux v6.12 HID core, HID input mapping, hid-generic and quirks in the kernel.
    sources["/system/licenses/LinuxHID-NOTICE.txt"] = ROOT / "third_party/linux-hid/NOTICE.txt"
    sources["/system/licenses/LinuxHID-GPL-2.txt"] = ROOT / "third_party/linux-hid/COPYING.GPL-2"
    sources["/system/licenses/LinuxHID-UPSTREAM.json"] = ROOT / "third_party/linux-hid/UPSTREAM.json"
    sources["/system/licenses/LinuxHID-SHA256SUMS.txt"] = ROOT / "third_party/linux-hid/SHA256SUMS"
    # Integrated complete audio ports: exact notices declared by the release inventory.
    for prefix, folder in (("AudioRoute", "linux-audioroute"),
                           ("AudioTrident", "linux-audiotrident"),
                           ("EMU10K1", "linux-emu10k1"),
                           ("Crystal", "linux-crystal"),
                           ("Maestro3", "linux-maestro3")):
        sources[f"/system/licenses/{prefix}-NOTICE.txt"] = ROOT / "third_party" / folder / "NOTICE.txt"
        sources[f"/system/licenses/{prefix}-GPL-2.txt"] = ROOT / "third_party" / folder / "upstream/LICENSES/preferred/GPL-2.0"
    sources["/system/licenses/Crystal-firmware-COPYING.txt"] = ROOT / "third_party/linux-crystal/firmware/COPYING"
    sources["/system/licenses/Maestro3-firmware-WHENCE.txt"] = ROOT / "third_party/linux-maestro3/firmware/WHENCE.maestro3"
    # Already linked graphics inputs reconciled by the integration inventory check.
    for prefix, folder in (("Radeon-KMS", "linux-radeon-6.1.100"),
                           ("VMWGFX", "linux-vmwgfx-6.1.100")):
        for name, source in (("NOTICE.txt", "NOTICE.txt"), ("COPYING.txt", "COPYING"),
                             ("GPL-2.txt", "LICENSES/preferred/GPL-2.0"),
                             ("MIT.txt", "LICENSES/preferred/MIT"),
                             ("Linux-syscall-note.txt", "LICENSES/exceptions/Linux-syscall-note")):
            sources[f"/system/licenses/{prefix}-{name}"] = ROOT / "third_party" / folder / source
    sources["/system/licenses/libdrm-Radeon-NOTICE.txt"] = ROOT / "third_party/libdrm-2.4.110/NOTICE.txt"   # fx-nv30 round 8: one libdrm tree
    # fx-nv30 round 9: the GeForce FX-7 module's notices come with its kernel
    # switch (scripts/build_kernel.py NOUVEAU61_LINK, NOUVEAU61_NOTICES).
    kernel_spec = importlib.util.spec_from_file_location("ciuki_build_kernel_switches", ROOT / "scripts/build_kernel.py")
    kernel_recipe = importlib.util.module_from_spec(kernel_spec)
    kernel_spec.loader.exec_module(kernel_recipe)
    for name, source in kernel_recipe.NOUVEAU_DDX_NOTICES.items():
        sources[f"/system/licenses/{name}"] = ROOT / source
    if kernel_recipe.NOUVEAU61_LINK if nouveau61_link is None else nouveau61_link:
        for name, source in kernel_recipe.NOUVEAU61_NOTICES.items():
            sources[f"/system/licenses/{name}"] = ROOT / source
    sources["/system/licenses/VMware-DDX-NOTICE.txt"] = ROOT / "third_party/xf86-video-vmware-13.4.0/NOTICE.txt"
    sources["/system/licenses/VMware-DDX-COPYING.txt"] = ROOT / "third_party/xf86-video-vmware-13.4.0/upstream/COPYING"
    # fx-audiomore: notices for the complete additional baseline audio ports.
    for name, source in (("AudioMore-NOTICE.txt", "NOTICE.txt"),
                         ("AudioMore-GPL-2.txt", "upstream/LICENSES/preferred/GPL-2.0"),
                         ("AudioMore-Linux-syscall-note.txt", "upstream/LICENSES/exceptions/Linux-syscall-note"),
                         ("AudioMore-UPSTREAM.json", "UPSTREAM.json"),
                         ("AudioMore-SHA256SUMS.txt", "SHA256SUMS"),
                         ("AudioMore-PATCHES.txt", "PATCHES.md")):
        sources[f"/system/licenses/{name}"] = ROOT / "third_party/linux-audiomore" / source
    # fx-usbstick: Linux v6.12.118 exFAT (fs/exfat, fs/nls/nls_base.c) and the
    # usb-storage unusual-devices table (unusual_devs.h, usb_usual.h) in the kernel.
    for prefix, folder in (("LinuxExFAT", "linux-exfat"), ("LinuxUSBStorage", "linux-usb-storage")):
        sources[f"/system/licenses/{prefix}-NOTICE.txt"] = ROOT / f"third_party/{folder}/NOTICE.txt"
        sources[f"/system/licenses/{prefix}-GPL-2.txt"] = ROOT / f"third_party/{folder}/COPYING.GPL-2"
        sources[f"/system/licenses/{prefix}-UPSTREAM.json"] = ROOT / f"third_party/{folder}/UPSTREAM.json"
        sources[f"/system/licenses/{prefix}-SHA256SUMS.txt"] = ROOT / f"third_party/{folder}/SHA256SUMS"
    # fx-relbeta: notices of the other imports compiled into shipped binaries
    # (config/release-sources.json; the release dry run checks them byte for byte).
    for name, source in (("exfatprogs-NOTICE.txt", "exfatprogs/NOTICE.txt"),
                         ("exfatprogs-GPL-2.txt", "exfatprogs/COPYING"),
                         ("parted-fatresize-NOTICE.txt", "parted-fatresize/NOTICE"),
                         ("parted-fatresize-GPL-3.txt", "parted-fatresize/COPYING"),
                         ("libdrm-nouveau-NOTICE.txt", "libdrm-nouveau/NOTICE.txt"),
                         ("libtxc_dxtn-NOTICE.txt", "libtxc_dxtn/NOTICE.txt"),
                         ("vsbhda-DBOPL-GPL-2.txt", "vsbhda/LICENSE")):
        sources[f"/system/licenses/{name}"] = ROOT / "third_party" / source
    sources["/system/licenses/libdrm-intel-NOTICE.txt"] = ROOT / "third_party/libdrm-intel/NOTICE.txt"
    # fx-relaudit round 2: the remaining notices config/release-sources.json
    # declares for imports compiled into shipped binaries (VMM.ELF ports and
    # DDX drivers, DOSFSCK in UNIFIED.IMG), installed byte for byte.
    for name, source in RELAUDIT_NOTICES.items():
        sources[f"/system/licenses/{name}"] = ROOT / "third_party" / source
    sources["/system/licenses/fatresz-NOTICE.txt"] = ROOT / "apps/fatresz/NOTICE"
    for name, source in (("I915-NOTICE.txt", "NOTICE.txt"),
                         ("I915-COPYING.txt", "COPYING"),
                         ("I915-GPL-2.txt", "LICENSES/preferred/GPL-2.0"),
                         ("I915-MIT.txt", "LICENSES/preferred/MIT")):
        sources[f"/system/licenses/{name}"] = ROOT / "third_party/linux-i915-6.1.100" / source
    sources["/system/licenses/Mesa-MGA-NOTICE.txt"] = ROOT / "third_party/mesa-7.11.2/MGA-NOTICE.txt"
    sources["/system/licenses/Mesa-MGA-UPSTREAM.json"] = ROOT / "third_party/mesa-7.11.2/MGA-UPSTREAM.json"
    sources["/system/licenses/MGA-DRM-NOTICE.txt"] = ROOT / "third_party/linux-dri1-drm/mga/NOTICE.txt"
    sources["/system/licenses/MGA-DRM-GPL-2.txt"] = ROOT / "third_party/linux-dri1-drm/mga/COPYING.GPL-2"
    sources["/system/licenses/MGA-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-dri1-drm/mga/UPSTREAM.json"
    sources["/system/licenses/MGA-Firmware-MIT.txt"] = ROOT / "third_party/linux-firmware/matrox/LICENSE.mga"
    sources["/system/licenses/MGA-Firmware-WHENCE.txt"] = ROOT / "third_party/linux-firmware/matrox/WHENCE"
    sources["/system/licenses/SiS-DRM-NOTICE.txt"] = ROOT / "third_party/linux-dri1-drm/sis/NOTICE.txt"
    sources["/system/licenses/SiS-DRM-GPL-2.txt"] = ROOT / "third_party/linux-dri1-drm/sis/COPYING.GPL-2"
    sources["/system/licenses/SiS-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-dri1-drm/sis/UPSTREAM.json"
    sources["/system/licenses/I810-DRM-NOTICE.txt"] = ROOT / "third_party/linux-dri1-drm/i810/NOTICE.txt"
    sources["/system/licenses/I810-DRM-GPL-2.txt"] = ROOT / "third_party/linux-dri1-drm/i810/COPYING.GPL-2"
    sources["/system/licenses/I810-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-dri1-drm/i810/UPSTREAM.json"
    sources["/system/licenses/I810-DRM-SHA256SUMS"] = ROOT / "third_party/linux-dri1-drm/i810/SHA256SUMS"
    sources["/system/licenses/VIA-DRM-NOTICE.txt"] = ROOT / "third_party/linux-dri1-drm/NOTICE.txt"
    sources["/system/licenses/VIA-DRM-GPL-2.txt"] = ROOT / "third_party/linux-dri1-drm/COPYING.GPL-2"
    sources["/system/licenses/VIA-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-dri1-drm/UPSTREAM.json"
    sources["/system/licenses/VIA-DRM-SHA256SUMS.txt"] = ROOT / "third_party/linux-dri1-drm/SHA256SUMS"
    sources["/system/licenses/R128-DRM-NOTICE.txt"] = ROOT / "third_party/linux-dri1-drm/r128/NOTICE.txt"
    sources["/system/licenses/R128-DRM-GPL-2.txt"] = ROOT / "third_party/linux-dri1-drm/r128/COPYING.GPL-2"
    sources["/system/licenses/R128-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-dri1-drm/r128/UPSTREAM.json"
    sources["/system/licenses/R128-firmware-MIT.txt"] = ROOT / "third_party/linux-firmware/r128/COPYING.MIT"
    sources["/system/licenses/R128-firmware-NOTICE.txt"] = ROOT / "third_party/linux-firmware/r128/NOTICE.txt"
    sources["/System/firmware/r128_cce.bin"] = ROOT / "third_party/linux-firmware/r128/r128_cce.bin"
    sources["/system/licenses/Radeon-DRM-NOTICE.txt"] = ROOT / "third_party/linux-dri1-drm/radeon/NOTICE.txt"
    sources["/system/licenses/Radeon-DRM-GPL-2.txt"] = ROOT / "third_party/linux-dri1-drm/radeon/COPYING.GPL-2"
    sources["/system/licenses/Radeon-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-dri1-drm/radeon/UPSTREAM.json"
    sources["/system/licenses/Radeon-firmware-MIT.txt"] = ROOT / "third_party/linux-firmware/radeon/COPYING.MIT"
    sources["/system/licenses/Radeon-firmware-NOTICE.txt"] = ROOT / "third_party/linux-firmware/radeon/NOTICE.txt"
    # fx-gap61 (G5): 3dfx Banshee/Voodoo3/VSA-100 (Mesa tdfx + Glide3x h5 in
    # opengl32.dll; the Linux v6.2 tdfx DRM id table in the kernel).
    sources["/system/licenses/TDFX-DRM-NOTICE.txt"] = ROOT / "third_party/linux-dri1-drm/tdfx/NOTICE.txt"
    sources["/system/licenses/TDFX-DRM-GPL-2.txt"] = ROOT / "third_party/linux-dri1-drm/tdfx/COPYING.GPL-2"
    sources["/system/licenses/TDFX-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-dri1-drm/tdfx/UPSTREAM.json"
    sources["/system/licenses/Glide3x-LICENSE.txt"] = ROOT / "third_party/glide3x/LICENSE"
    sources["/system/licenses/Glide3x-NOTICE.txt"] = ROOT / "third_party/glide3x/NOTICE.txt"
    sources["/system/licenses/Glide3x-UPSTREAM.json"] = ROOT / "third_party/glide3x/UPSTREAM.json"
    # fx-voodoo12 round 4: Mesa 6.2.1 (the second GL core, linked into the
    # Voodoo Graphics/Voodoo2 modules); Glide sst1/cvg and Glide2x share the
    # Glide3x notices above.
    voodoo = voodoo_recipe()
    sources.update(voodoo.notice_sources())
    # fx-gpuhist round 18: Mesa 21.3.9 (Gallium core of the family modules), libdrm 2.4.110, the Utah-GLX
    # NV03 driver and the X11 client headers compiled into ciukigl-riva128.dll.
    sources.update(glmodules_recipe().notice_sources())
    # The integrated SATA adapters use the retained Linux v6.12 sequences.
    sources["/system/licenses/Linux-SATA-NOTICE.txt"] = ROOT / "third_party/linux-sata/README.md"
    sources["/system/licenses/Linux-SATA-GPL-2.txt"] = ROOT / "third_party/linux-sata/upstream/LICENSES/preferred/GPL-2.0"
    sources["/system/licenses/Linux-SATA-UPSTREAM.json"] = ROOT / "third_party/linux-sata/UPSTREAM.json"
    sources["/System/firmware/R100_cp.bin"] = ROOT / "third_party/linux-firmware/radeon/R100_cp.bin"
    sources["/System/firmware/R200_cp.bin"] = ROOT / "third_party/linux-firmware/radeon/R200_cp.bin"
    sources["/system/licenses/Mach64-DRM-NOTICE.txt"] = ROOT / "third_party/linux-dri1-drm/mach64/NOTICE.txt"
    sources["/system/licenses/Mach64-DRM-UPSTREAM.json"] = ROOT / "third_party/linux-dri1-drm/mach64/UPSTREAM.json"
    sources["/system/licenses/Mach64-DRM-SHA256SUMS"] = ROOT / "third_party/linux-dri1-drm/mach64/SHA256SUMS"
    sources["/system/licenses/libdrm-headers-NOTICE.txt"] = ROOT / "third_party/libdrm-headers/NOTICE.txt"
    sources["/system/licenses/Mesa-Wine-headers-NOTICE.txt"] = ROOT / "third_party/wine/mesa-headers/NOTICE.txt"
    sources["/system/licenses/QIC-NOTICE.txt"] = ROOT / "apps/files/qic.NOTICE"
    sources["/system/licenses/ActiveMovie-PL-MPEG-MIT.txt"] = ROOT / "third_party/pl_mpeg/LICENSE"
    sources["/system/licenses/ActiveMovie-PL-MPEG-NOTICE.txt"] = ROOT / "third_party/pl_mpeg/README.ciuki.md"
    sources["/system/licenses/ActiveMovie-FFmpeg-NOTICE.txt"] = ROOT / "third_party/ffmpeg/README.ciuki.md"
    sources["/system/licenses/ActiveMovie-LGPL-2.1.txt"] = ROOT / "sdk/win32/COPYING.LIB"
    # fx-mail round 3 (decision D5): Mail and News links the RISC OS !Unicode
    # tables of the pinned NetSurf 3.11 archive (Apache-2.0, Unicode data); the
    # desktop build writes their notices beside the generated table source
    # (apps/mail/parserutils.py tables(): Iconv COPYING and the Apache-2.0 text).
    sources["/system/licenses/Mail-Unicode-tables-NOTICE.txt"] = DESKTOP / "temp/mail-parserutils/unicode/NOTICE-unicode-tables.txt"
    sources["/system/licenses/NETSHARE-BearSSL.txt"] = ROOT / "third_party/bearssl/LICENSE.txt"
    sources["/system/licenses/NETSHARE-BearSSL-SOURCE.txt"] = ROOT / "third_party/bearssl/README.ciuki"
    sources["/system/licenses/HELP-LIBMSpack-LGPL.txt"] = ROOT / "sdk/win32/lz32/mspack/COPYING.LIB"
    sources["/system/licenses/HELP-LIBMSpack-NOTICE.txt"] = ROOT / "sdk/win32/lz32/NOTICE.md"
    sources["/system/licenses/HELP-LIBMSpack-UPSTREAM.json"] = ROOT / "sdk/win32/lz32/mspack/UPSTREAM.json"
    sources["/system/licenses/PointPrint-roots-SOURCE.txt"] = ROOT / "third_party/pointprint-roots/README.md"
    sources["/system/licenses/PointPrint-roots-NOTICE.txt"] = ROOT / "third_party/pointprint-roots/NOTICE.txt"
    for name in ("hwids-NOTICES.txt", "hwids-GPL-2.0.txt",
                 "linux-cmipci-v6.12-NOTICES.txt", "linux-cmipci-v6.12-GPL-2.0.txt"):
        sources[f"/system/licenses/{name}"] = ROOT / "docs/licenses" / name
    sources["/system/licenses/linux-ac97-NOTICES.txt"] = ROOT / "docs/licenses/linux-ac97-NOTICES.txt"
    sources["/system/licenses/maestro-NOTICES.txt"] = ROOT / "docs/licenses/maestro-NOTICES.txt"
    sources["/system/licenses/emu10k1-NOTICES.txt"] = ROOT / "docs/licenses/emu10k1-NOTICES.txt"
    sources["/system/licenses/f1-120-alsa-NOTICES.txt"] = ROOT / "docs/licenses/f1-120-alsa-NOTICES.txt"
    sources["/system/licenses/f1-120-GPL-2.0.txt"] = ROOT / "LICENSE"
    for name in ("FreeType-FTL.txt", "FreeType-LICENSE.txt", "FreeType-NOTICE.txt",
                 "TinyGL-LICENSE.txt", "TinyGL-NOTICE.txt", "opengl-engine-LGPL-2.1.txt"):
        sources[f"/system/licenses/{name}"] = SDK / "licenses" / name
    for name in ("lwip-2.2.1-BSD-3-Clause.txt", "lwip-2.2.1-NOTICES.txt"):
        sources[f"/system/licenses/{name}"] = ROOT / "docs/licenses" / name
    sources["/system/licenses/lwip-2.2.1-import.json"] = ROOT / "src/kernel/net/lwip/import.json"
    sources["/system/licenses/mppc-freebsd-14.1.0-NOTICES.txt"] = ROOT / "docs/licenses/mppc-freebsd-14.1.0-NOTICES.txt"
    sources["/system/licenses/linux-ntfs3-lznt-v6.12-NOTICES.txt"] = ROOT / "docs/licenses/linux-ntfs3-lznt-v6.12-NOTICES.txt"
    sources["/system/licenses/linux-ntfs3-fslog-v6.12-NOTICES.txt"] = ROOT / "docs/licenses/linux-ntfs3-fslog-v6.12-NOTICES.txt"
    for name in ("jitterentropy-3.7.0-LICENSE.bsd", "jitterentropy-3.7.0-LICENSE.gplv2",
                 "jitterentropy-3.7.0-NOTICES.txt"):
        sources[f"/system/licenses/{name}"] = ROOT / "docs/licenses" / name
    sources["/system/licenses/jitterentropy-3.7.0-import.json"] = ROOT / "config/jitterentropy.json"
    sources["/system/licenses/ata-chipset-NOTICES.txt"] = ROOT / "docs/licenses/ata-chipset-NOTICES.txt"
    sources["/system/licenses/acpica-20260930-NOTICE.txt"] = ROOT / "docs/licenses/acpica-20260930-NOTICE.txt"
    sources["/system/licenses/serial-mouse-NOTICE.txt"] = ROOT / "docs/licenses/serial-mouse-NOTICE.txt"
    sources["/system/licenses/ncpfs-2.2.6-9-NOTICES.txt"] = ROOT / "docs/licenses/ncpfs-2.2.6-9-NOTICES.txt"
    sources["/system/licenses/acpica-GPL-2.0.txt"] = ROOT / "LICENSE"
    sources["/system/licenses/radeon2d-NOTICES.txt"] = ROOT / "docs/licenses/radeon2d-NOTICES.txt"
    sources["/system/licenses/nv2d-NOTICES.txt"] = ROOT / "docs/licenses/nv2d-NOTICES.txt"
    sources["/system/licenses/riva128-NOTICES.txt"] = ROOT / "docs/licenses/riva128-NOTICES.txt"
    sources["/system/licenses/intel2d-NOTICES.txt"] = ROOT / "docs/licenses/intel2d-NOTICES.txt"
    sources["/system/licenses/unichrome-NOTICES.txt"] = ROOT / "docs/licenses/unichrome-NOTICES.txt"
    sources["/system/licenses/sis-2d-NOTICES.txt"] = ROOT / "docs/licenses/sis-2d-NOTICES.txt"
    sources["/system/licenses/matrox-linux-v6.12-NOTICES.txt"] = ROOT / "docs/licenses/matrox-linux-v6.12-NOTICES.txt"
    sources["/system/licenses/matrox-GPL-2.0.txt"] = ROOT / "LICENSE"
    sources["/system/licenses/vmware-svga-NOTICES.txt"] = ROOT / "docs/licenses/vmware-svga-NOTICES.txt"
    sources["/system/licenses/trident-blade-NOTICES.txt"] = ROOT / "docs/licenses/trident-blade-NOTICES.txt"
    sources["/system/licenses/trident-blade-GPL-2.0.txt"] = ROOT / "LICENSE"
    sources["/system/licenses/trident-blade-import.json"] = ROOT / "src/kernel/drivers/video/trident/import.json"
    sources["/system/licenses/trident-DDX-COPYING.txt"] = ROOT / "third_party/xf86-video-trident-1.4.0/upstream/COPYING"
    sources["/system/licenses/trident-math-COPYING.txt"] = ROOT / "third_party/newlib-xddx-math/upstream/COPYING.NEWLIB"
    sources["/system/licenses/haiku-mach64-NOTICES.txt"] = ROOT / "docs/licenses/haiku-mach64-NOTICES.txt"
    sources["/system/licenses/haiku-rage128-NOTICES.txt"] = ROOT / "docs/licenses/haiku-rage128-NOTICES.txt"
    sources["/system/licenses/haiku-r1beta5-3dfx-NOTICES.txt"] = ROOT / "docs/licenses/haiku-r1beta5-3dfx-NOTICES.txt"
    sources["/system/licenses/haiku-s3-r1beta5-NOTICES.txt"] = ROOT / "docs/licenses/haiku-s3-r1beta5-NOTICES.txt"
    sources["/system/licenses/intel-legacy-2d-NOTICES.txt"] = ROOT / "docs/licenses/intel-legacy-2d-NOTICES.txt"
    sources["/system/licenses/intel-legacy-2d-GPL-2.0.txt"] = ROOT / "LICENSE"
    sources["/system/licenses/neomagic-NOTICES.txt"] = ROOT / "docs/licenses/neomagic-NOTICES.txt"
    sources["/system/licenses/chipshiqv-NOTICES.txt"] = ROOT / "docs/licenses/chipshiqv-NOTICES.txt"
    sources["/system/licenses/chipshiqv-import.json"] = ROOT / "src/kernel/drivers/video/chipshiqv/import.json"
    sources["/system/licenses/linux-v6.12-touchpad-NOTICES.txt"] = ROOT / "docs/licenses/linux-v6.12-touchpad-NOTICES.txt"
    sources["/system/licenses/Natural-Earth-LICENSE.md"] = ROOT / "assets/maps/NATURAL-EARTH-LICENSE.md"
    sources["/system/licenses/timezone-map-NOTICE.md"] = ROOT / "assets/maps/README.md"
    sources["/system/licenses/IANA-zone-tab.txt"] = ROOT / "assets/maps/zone.tab"
    return sources


ACCOUNT_PICTURES = "/System/Assets/AccountPictures"   # libdeskui DU_ACCOUNT_PICTURE_ROOT, accounts ACCT_KERNEL_PICTURES


def account_picture_payloads(folder=None):
    """fx-acctpics: the account picture catalogue (assets/account-pictures).

    Every committed conversion listed in sources.json, checked against its
    recorded SHA-256 (hashlib directly: harnesses replace sha256() with a
    fixture), plus the provenance README and the CC0 text. Returns
    (sources, directories)."""
    folder = folder or ROOT / "assets/account-pictures"
    manifest = json.loads((folder / "sources.json").read_text())
    sources = {}
    for entry in manifest["pictures"]:
        require(entry["license"] in ("CC0", "Public domain"), "account picture licence: " + entry["id"])
        require(set(entry["outputs"]) == {f"{entry['id']}.qoi", *(f"{entry['id']}.{n}.qoi" for n in (64, 48, 32))},
                "account picture sizes: " + entry["id"])
        for name, expected in entry["outputs"].items():
            path = folder / "catalogue" / name
            require(hashlib.sha256(path.read_bytes()).hexdigest() == expected, "account picture hash: " + name)
            sources[f"{ACCOUNT_PICTURES}/{name}"] = path
    sources["/system/licenses/account-pictures-NOTICE.md"] = folder / "README.md"
    sources["/system/licenses/account-pictures-CC0-1.0.txt"] = folder / "CC0-1.0.txt"
    return sources, {ACCOUNT_PICTURES}


def area_selftest_payloads(folder):
    """fx-area-selftest (docs/design/area-selftest.md): the check manifest read by
    /Programs/areatest and ciuki-areatest, the DOS program of check
    dos.video_sb (AREADOS.COM, opened through the shell like any .COM) and the
    local page of check browser.local_page (BROWSER.HTM)."""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    target = folder / "AREADOS.COM"
    run("nasm", "-f", "bin", str(ROOT / "src/probes/dos/area_dos.asm"), "-o", target)
    memory = folder / "AREAMEM.COM"
    run("nasm", "-f", "bin", str(ROOT / "src/probes/dos/area_mem.asm"), "-o", memory)
    input_probe = folder / "AREAIN.COM"
    run("nasm", "-f", "bin", str(ROOT / "src/probes/dos/area_input.asm"), "-o", input_probe)
    lfn_probe = folder / "AREALFN.COM"
    run("nasm", "-f", "bin", str(ROOT / "src/probes/dos/area_lfn.asm"), "-o", lfn_probe)
    idle_probe = folder / "AREAIDLE.COM"
    run("nasm", "-f", "bin", str(ROOT / "src/probes/dos/area_idle.asm"), "-o", idle_probe)
    return {"/System/AreaTest/AREATEST.LST": ROOT / "config/area-selftest.lst",
            "/System/AreaTest/AREADOS.COM": target,
            "/System/AreaTest/AREAMEM.COM": memory,
            "/System/AreaTest/AREAIN.COM": input_probe,
            "/System/AreaTest/AREALFN.COM": lfn_probe,
            "/System/AreaTest/AREAIDLE.COM": idle_probe,
            "/System/AreaTest/Long name witness.txt": ROOT / "src/probes/areatest/long-name.txt",
            # fx-gap61 round 3 (NW-8): the local page of check browser.local_page
            "/System/AreaTest/BROWSER.HTM": ROOT / "src/probes/areatest/browser.html"}, {"/System/AreaTest"}


def desktop_payloads():
    """Validate desktop/demo ELFs and the exact converted portrait independently."""
    spec = importlib.util.spec_from_file_location("build_desktop", ROOT / "apps/desktop/build_desktop.py")
    desktop_build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(desktop_build)
    desktop = desktop_build.validate_payloads()
    sources = {"/System/Win32/shell-launch": DESKTOP / "shell-launch",
               "/Programs/desktop": DESKTOP / "desktop", "/System/tests/demo": DESKTOP / "demo", "/System/tests/gfxdemo": DESKTOP / "gfxdemo", "/Programs/dosbox": DESKTOP / "dosbox",
               "/Programs/files": DESKTOP / "files", "/Programs/tasks": DESKTOP / "tasks", "/Programs/ciuknote": DESKTOP / "ciuknote",
               "/Programs/regedit": DESKTOP / "regedit",
               "/Programs/hwreport": DESKTOP / "hwreport",
               "/Programs/printers": DESKTOP / "printers", "/System/printspool": DESKTOP / "printspool",
               "/Programs/netshare": DESKTOP / "netshare",
               "/Programs/resmeter": DESKTOP / "resmeter", "/Programs/schedtask": DESKTOP / "schedtask",
               "/Programs/diskmgmt": DESKTOP / "diskmgmt",
               "/System/fatresz": DESKTOP / "fatresz",
               "/Programs/sysinfo": DESKTOP / "sysinfo", "/Programs/sysmon": DESKTOP / "sysmon",
               "/System/tests/sectest": DESKTOP / "sectest",   # sec-user-06: runtime security probe
               "/Programs/areatest": DESKTOP / "areatest",   # fx-area-selftest: trial self-test driver
               "/WINDOWS/COMMAND/cmd": DESKTOP / "cmd",   # fx-sshcmd: the command interpreter without a window (the SSH session's prompt)
               "/WINDOWS/COMMAND/ciuki-update": DESKTOP / "ciuki-update",   # fx-ota: CiukiOS Update command (Win98 model: command tools in C:\\WINDOWS\\COMMAND, not on the Start menu)
               "/Programs/control": DESKTOP / "control", "/Programs/ciukide": DESKTOP / "ciukide",
               "/Programs/briefcase": DESKTOP / "briefcase", "/Programs/clipbrd": DESKTOP / "clipbrd", "/Programs/dcc": DESKTOP / "dcc", "/Programs/calc": DESKTOP / "calc", "/Programs/charmap": DESKTOP / "charmap", "/Programs/clock": DESKTOP / "clock",
               "/Programs/wordpad": DESKTOP / "wordpad", "/Programs/help": DESKTOP / "help", "/Programs/logview": DESKTOP / "logview", "/Programs/quickview": DESKTOP / "quickview", "/Programs/mixer": DESKTOP / "mixer", "/Programs/recorder": DESKTOP / "recorder", "/Programs/viewer": DESKTOP / "viewer",
               "/Programs/welcome": DESKTOP / "welcome", "/Programs/update": DESKTOP / "update",   # fx-bc-ux1
               "/Programs/mines": DESKTOP / "mines", "/Programs/solitaire": DESKTOP / "solitaire", "/Programs/freecell": DESKTOP / "freecell", "/Programs/hearts": DESKTOP / "hearts", "/Programs/serial": DESKTOP / "serial",
               "/Programs/mail": DESKTOP / "mail", "/Programs/telnet": DESKTOP / "telnet",   # fx-bc-net7: Mail and News, Telnet
               "/Programs/terminal": DESKTOP / "terminal",
               "/Programs/diskmaint": DESKTOP / "diskmaint",
               "/Programs/scandisk": DESKTOP / "scandisk", "/Programs/msconfig": DESKTOP / "msconfig",
               "/Programs/paint": DESKTOP / "paint", "/Programs/music": DESKTOP / "music", "/Programs/mplayer": DESKTOP / "mplayer",
               "/system/assets/ciuki-portrait.xrgb": DESKTOP / "ciuki-portrait.xrgb"}
    sources.update(desktop_license_payloads())
    pictures, picture_directories = account_picture_payloads()   # fx-acctpics
    sources.update(pictures)
    sources.update(radeon_firmware_payloads())
    # INCONLAT is the kernel's private A0h-FFh range, not a desktop CFN1 face.
    sources.update({f"/system/fonts/{p.name}": p for p in (ROOT / "assets/fonts/native").glob("*.CFN")
                    if p.name != "INCONLAT.CFN"})
    sources["/system/fonts/LICENSES.TXT"] = ROOT / "assets/fonts/LICENSES.TXT"
    font_sources, fonts = font_payloads()
    sources.update(font_sources)
    emoji = desktop_build.module("image_emoji_assets", ROOT / "scripts/build_emoji.py")
    sources.update(emoji.payloads())
    # Tango-first system store, selected PNGs, per-icon manifest and all notices.
    sources.update({f"/system/icons/{name}": DESKTOP / name for name in desktop_build.ICON_FILES})
    hwids = ROOT / "assets/hwids"
    sources["/System/hwids/pci-ids.json"] = hwids / "pci-ids.json"
    sources["/System/hwids/usb-ids.json"] = hwids / "usb-ids.json"
    metadata = {"manifest_sha256": sha256(DESKTOP / "manifest.json"),
                "protocol_version": desktop["protocol_version"],
                "elf": desktop["elf"], "portrait": desktop["portrait"], "icons": desktop["icons"], "fonts": fonts}
    # The owner's three adaptive Ciuki scenes (assets/wallpapers/ciuki, 1448x1086 PNG; Ciuk2 is the
    # default wallpaper of apps/desktop/settings.c). Seed the machine region
    # before boot resolves its local RTC; desktop.cfg stays mutable at runtime.
    sources.update(default_settings_payloads())
    # The owner may add PNG/JPEG/BMP files to /system/wallpapers. Never Microsoft's
    # third_party/win_bg bitmaps: see docs/desktop.md.
    sources.update({f"/system/wallpapers/{name}": ROOT / "assets/wallpapers/ciuki" / name for name in WALLPAPERS})
    cache_sources, cache = wallpaper_cache_payloads()
    sources.update(cache_sources)
    metadata["wallpaper_cache"] = cache
    thumbs, thumbnail_record = wallpaper_thumbnail_payloads()
    sources.update(thumbs)
    metadata["wallpaper_thumbnails"] = thumbnail_record
    sources.update({f"/system/cursors/{name}": ROOT / "assets/cursors" / name
                    for name in ("hourglass.ani", "working.ani")})
    sound_sources, sounds = sound_payloads()
    sources.update(sound_sources)
    metadata["sounds"] = sounds
    # The tests folder below holds demo, gfxdemo and sectest since fx-isoclean (b473a951b); the whole image
    # declares it too, and populate_payloads creates each folder once whatever its case.
    return sources, {"/WINDOWS", "/WINDOWS/SPOOL", "/WINDOWS/COMMAND", "/Documents", "/Documents/Updates", "/Documents/Music", "/Documents/Pictures", "/system/sounds", "/system/cursors", "/Programs", "/System", "/System/tests", "/System/Win32", "/System/hwids", "/System/firmware", "/System/cache", "/System/cache/wallpaper", "/System/cache/wallpaper/thumbnails", "/system/assets", "/system/icons", "/system/licenses", "/system/fonts", "/system/settings", "/system/wallpapers"} | picture_directories, metadata


def radeon_firmware_payloads():
    """D-F5: unchanged CP firmware and notices; MMIO backend never loads it."""
    folder = ROOT / "third_party/firmware/radeon"
    manifest = json.loads((folder / "sources.json").read_text())
    for name, expected in manifest["files"].items():
        require(sha256(folder / name) == expected, "Radeon firmware hash: " + name)
    return {"/System/firmware/" + name: folder / name for name in ("R100_cp.bin", "R200_cp.bin")} | {
        "/System/firmware/radeon-WHENCE.txt": folder / "WHENCE",
        "/System/firmware/radeon-LICENSE.txt": folder / "LICENSE"}


def font_payloads():
    """Pinned, unchanged Liberation files, independently of SDK/image builds."""
    folder = ROOT / "assets/fonts/liberation"
    record = json.loads((folder / "UPSTREAM.json").read_text())
    expected = {f"Liberation{family}-{style}.ttf" for family in ("Sans", "Serif", "Mono")
                for style in ("Regular", "Bold", "Italic", "BoldItalic")}
    require(set(record["files"]) == expected, "Liberation inventory must contain twelve faces")
    require({p.name for p in folder.glob("*.ttf")} == expected, "unexpected Liberation files")
    sources = {}
    for name, digest in record["files"].items():
        require(sha256(folder / name) == digest, f"changed Liberation font: {name}")
        sources[f"/System/fonts/{name}"] = folder / name
    require(sha256(folder / "LICENSE") == record["license_sha256"], "changed Liberation license")
    sources["/System/fonts/LIBERATION-LICENSE.txt"] = folder / "LICENSE"
    sources["/System/fonts/LIBERATION-UPSTREAM.json"] = folder / "UPSTREAM.json"
    sources["/System/fonts/LIBERATION-AUTHORS.txt"] = folder / "AUTHORS"
    require(sha256(folder / "AUTHORS") == record["authors_sha256"], "changed Liberation authors")
    fallback = ROOT / "assets/fonts/fallback"
    extra = json.loads((fallback / "UPSTREAM.json").read_text())
    for name, digest in extra["files"].items():
        require(sha256(fallback / name) == digest, f"changed fallback font payload: {name}")
        sources[f"/System/fonts/{name}"] = fallback / name
    sources["/System/fonts/FALLBACK-UPSTREAM.json"] = fallback / "UPSTREAM.json"
    sources["/System/fonts/FALLBACK-README.md"] = fallback / "README.md"
    return sources, {"version": record["version"], "record_sha256": sha256(folder / "UPSTREAM.json"),
                     "files": {name: sha256(source) for name, source in sorted(sources.items())},
                     "bytes": sum(p.stat().st_size for p in sources.values())}


def sound_payloads():
    """Validate and map the bounded provisional sound pack; no image build."""
    spec = importlib.util.spec_from_file_location("build_sounds", ROOT / "scripts/build_sounds.py")
    sound_build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(sound_build)
    sounds = sound_build.validate()
    sources = {f"/system/sounds/{name}":
               sound_build.OUTPUT / name for name in sounds["files"]}
    return sources, sounds


def application_payloads(stage=None):
    """Validate SDK/Lua/desktop provenance before creating an image.

    stage: scratch directory for the fx-12 debug-stripped copies of the native
    ELF payloads (the image installs those; the app-gate hash lines below are
    taken from them). Without it the sources stay the complete build/apps files."""
    spec = importlib.util.spec_from_file_location("build_lua", ROOT / "apps/lua/build_lua.py")
    lua_build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(lua_build)
    sdk = lua_build.validate_sdk()
    manifest = json.loads((LUA / "manifest.json").read_text())
    expected = {"archives": json.loads((ROOT / "config/sdk-pins.json").read_text())["lua"],
                "sdk_manifest_sha256": sha256(SDK / "manifest.json"),
                "app_sources": lua_build.inventory(ROOT / "apps/lua"),
                "cflags": lua_build.CFLAGS,
                "configuration": "generic; C89/Linux/POSIX/readline/dlopen off; int64/double"}
    require(lua_build.current_build(expected), "missing/stale Lua payloads; run make lua")
    inspect = lua_build.checker().inspect
    sources = {"/Programs/lua": LUA / "lua",
               "/System/tests/libc_smoke": SDK / "tests/libc_smoke.elf",
               "/system/tests/ciuki-f2.lua": LUA / "ciuki-f2.lua",
               f"{TEST_PATH}/ciuki-f2.lua": LUA / "ciuki-f2.lua",
               "/system/licenses/lua-5.4.8.txt": LUA / "LUA-LICENSE.txt",
               "/system/licenses/COPYING.NEWLIB": SDK / "licenses/COPYING.NEWLIB",
               "/system/licenses/SDK-MIT.txt": SDK / "licenses/SDK-MIT.txt"}
    for name in ("lua", "luac"):
        require(inspect(LUA / name) == manifest["elf"][name], f"Lua ELF evidence: {name}")
    for name in ("hello", "libc_smoke"):
        actual = inspect(SDK / f"tests/{name}.elf")
        recorded = sdk["test_evidence"][name]
        require(all(actual[k] == recorded[k] for k in actual), f"SDK ELF evidence: {name}")
    for name in manifest["test_files"]:
        sources[f"{TEST_PATH}/{name}"] = LUA / "lua-5.4.8-tests" / name
    desktop_sources, desktop_directories, desktop_metadata = desktop_payloads()
    sources.update(desktop_sources)
    netsurf_spec=importlib.util.spec_from_file_location("image_netsurf",ROOT / "sdk/netsurf/build.py")
    netsurf_build=importlib.util.module_from_spec(netsurf_spec)
    netsurf_spec.loader.exec_module(netsurf_build)
    netsurf_sources,netsurf_record=netsurf_build.payloads()
    sources.update(netsurf_sources)
    desktop_directories.update({str(Path(name).parent) for name in netsurf_sources})
    desktop_directories.add("/Documents/NetSurf")
    desktop_metadata["netsurf"]={"files":netsurf_record["files"],"elf":netsurf_record["elf"]}
    tcc_spec = importlib.util.spec_from_file_location("image_tcc", ROOT / "apps/tcc/build_tcc.py")
    tcc_build = importlib.util.module_from_spec(tcc_spec)
    tcc_spec.loader.exec_module(tcc_build)
    tcc_sources, tcc_directories, tcc_metadata = tcc_build.image_payloads()
    sources.update(tcc_sources)
    w32_spec = importlib.util.spec_from_file_location("image_w32srv", ROOT / "apps/w32srv/build_w32srv.py")
    w32_build = importlib.util.module_from_spec(w32_spec)
    w32_spec.loader.exec_module(w32_build)
    w32_sources, w32_directories, w32_metadata = w32_build.image_payloads()
    sources.update(w32_sources)
    accounts_spec = importlib.util.spec_from_file_location("image_accounts", ROOT / "apps/accounts/build_accounts.py")
    accounts_build = importlib.util.module_from_spec(accounts_spec)
    accounts_spec.loader.exec_module(accounts_build)
    # sec-int-01: the sealed account service at the kernel's fixed role image
    # path, plus its SYSTEM-only store directory (empty until provisioning).
    accounts_sources, accounts_directories, accounts_metadata = accounts_build.image_payloads()
    sources.update(accounts_sources)
    # sec-k06: the kernel's sealed REGISTRY role image and protected stores.
    registry_spec = importlib.util.spec_from_file_location("image_registry", ROOT / "apps/registry/build_registry.py")
    registry_build = importlib.util.module_from_spec(registry_spec)
    registry_spec.loader.exec_module(registry_build)
    registry_sources, registry_directories, registry_metadata = registry_build.image_payloads()
    sources.update(registry_sources)
    # end sec-k06
    # fx-pointprint continuation 17: the sealed Point and Print installer broker at the kernel's fixed role path.
    printbroker_spec = importlib.util.spec_from_file_location("image_printbroker", ROOT / "apps/printbroker/build_printbroker.py")
    printbroker_build = importlib.util.module_from_spec(printbroker_spec)
    printbroker_spec.loader.exec_module(printbroker_build)
    printbroker_sources, printbroker_directories, printbroker_metadata = printbroker_build.image_payloads()
    sources.update(printbroker_sources)
    # sec-user-03: LOGON/LOGON_UI replace the interim desktop when the account
    # service can publish accounts (build_logon.install_gate).
    logon_spec = importlib.util.spec_from_file_location("image_logon", ROOT / "apps/logon/build_logon.py")
    logon_build = importlib.util.module_from_spec(logon_spec)
    logon_spec.loader.exec_module(logon_build)
    logon_sources, logon_directories, logon_metadata = logon_build.image_payloads(accounts_metadata)
    sources.update(logon_sources)
    # end sec-user-03
    # fx-ota ssh: the SSH service image at the kernel's fixed role path, scp
    # and the remote shell; /System/Settings/SSH holds the authorized_keys
    # files the trial configuration installs (scripts/ciuki_ssh_setup.py).
    sshd_spec = importlib.util.spec_from_file_location("image_sshd", ROOT / "apps/sshd/build_sshd.py")
    sshd_build = importlib.util.module_from_spec(sshd_spec)
    sshd_spec.loader.exec_module(sshd_build)
    sshd_sources, sshd_directories, sshd_metadata = sshd_build.image_payloads()
    sources.update(sshd_sources)
    directories = {"/Programs", "/tmp", "/Documents", "/Documents/Desktop", "/System", "/system/tests",
                   "/system/licenses", "/system/assets", TEST_PATH}
    directories.update(f"{TEST_PATH}/{name}" for name in manifest["test_directories"])
    directories.update(desktop_directories)
    directories.update(tcc_directories)
    directories.update(w32_directories)
    directories.update(accounts_directories)
    metadata = {"sdk_manifest_sha256": expected["sdk_manifest_sha256"],
                "lua": {"version": manifest["version"],
                        "manifest_sha256": sha256(LUA / "manifest.json"),
                        "archives": expected["archives"], "elf": manifest["elf"],
                        "supplement_sha256": manifest["files"]["ciuki-f2.lua"],
                        "upstream_mode": manifest["upstream_mode"], "patches": manifest["patches"]}}
    metadata["desktop"] = desktop_metadata
    metadata["tcc"] = tcc_metadata
    metadata["w32srv"] = w32_metadata
    # sec-k06
    directories.update(registry_directories)
    metadata["registry"] = registry_metadata
    # end sec-k06
    directories.update(printbroker_directories)   # fx-pointprint continuation 17
    metadata["printbroker"] = printbroker_metadata
    metadata["accounts"] = accounts_metadata
    directories.update(logon_directories)   # sec-user-03
    metadata["logon"] = logon_metadata      # sec-user-03
    directories.update(sshd_directories)    # fx-ota ssh
    metadata["sshd"] = sshd_metadata        # fx-ota ssh
    metadata["native_elf"] = strip_payloads(sources, stage) if stage is not None else []
    # The gate's relative supplement argv uses TEST_PATH. Retain the f2-07
    # absolute path as an alias; both copies are separately verified in T1.
    # Runtime provenance cannot be recovered from a host-only build manifest.
    # Supply its application fields and immutable inventory in a small sidecar.
    provenance = LUA / "app-gate.meta"
    provenance.write_text(application_provenance(sources, manifest, sdk), encoding="ascii")
    sources["/system/tests/app-gate.meta"] = provenance
    return sources, directories, metadata


def application_provenance(sources, manifest, sdk):
    """Bounded wire format read/validated by f2_probes_app.c, never guest code.

    Lua's official procedure (https://www.lua.org/tests/) requires _U as the
    only supplied switch. The pinned all.lua derives the four omissions below;
    we retain every archive member and hash its actual image bytes in the guest.
    """
    fields = {
        "sdk_manifest_sha256": ("sha256", manifest["inputs"]["sdk_manifest_sha256"]),
        "newlib_source_sha256": ("sha256", sdk["newlib"]["sha256"]),
        "newlib_patch_hashes": ("json", sdk["newlib"]["patches"]),
        "application_source_sha256": ("sha256", manifest["inputs"]["archives"]["source"]["sha256"]),
        "application_tests_sha256": ("sha256", manifest["inputs"]["archives"]["tests"]["sha256"]),
        "declared_exclusions": ("json", {"_U": True, "_soft": True, "_port": True,
                                          "_nomsg": True, "T": None,
                                          "complete": "excluded_by_contract",
                                          "internal": "excluded_by_contract"}),
    }
    lines = []
    for name, (encoding, value) in fields.items():
        encoded = value if encoding == "sha256" else json.dumps(value, sort_keys=True, separators=(",", ":")).encode("ascii").hex()
        parts = (len(encoded) + 31) // 32
        for part in range(parts):
            lines.append(f"M {name} {part + 1} {parts} {encoding} {encoded[part*32:(part+1)*32]}\n")
    for path, source in sorted(sources.items()):
        if path == "/Programs/lua" or path == "/system/tests/ciuki-f2.lua" or path.startswith(TEST_PATH + "/"):
            require(len(path) <= 80, "app-gate payload path exceeds evidence bound")
            lines.append(f"P {path} {sha256(source)}\n")
    return "".join(lines)


def startup_disk_tools(rescue):
    """Pinned FreeDOS repair programs, original source archives retained."""
    result={}; notices=[]
    for row in json.loads((ROOT/"third_party/freedos/1.3/RESCUE-TOOLS.json").read_text()):
        if "binary" in row:
            path=ROOT/row["binary"];require(sha256(path)==row["sha256"],"rescue SYS identity")
            result["SYS.COM"]=path.read_bytes()
            notices.append(b"SYS: FreeDOS kernel 2043; GPL-2.0; corresponding kernel sources in distribution.")
            continue
        path=ROOT/row["archive"];require(sha256(path)==row["sha256"],"rescue tool archive identity")
        with zipfile.ZipFile(path) as z:
            for name,digest in row["members"].items():
                data=z.read(name);require(hashlib.sha256(data).hexdigest()==digest,"rescue tool member identity")
                if name.startswith("BIN/"):result[name[4:]]=data
                else:notices.append(data)
            require(row["source"] in z.namelist(),"rescue corresponding source missing")
            if path.name=="chkdsk.zip":
                import io
                with zipfile.ZipFile(io.BytesIO(z.read(row["source"]))) as src:
                    notices.append(src.read("COPYING"))
    fsck_spec=importlib.util.spec_from_file_location("ciuki_rescue_fsck",ROOT/"scripts/rescue_fsck.py")
    fsck=importlib.util.module_from_spec(fsck_spec);fsck_spec.loader.exec_module(fsck)
    result["DOSFSCK.EXE"]=fsck.build().read_bytes()
    notices.extend([(ROOT/"third_party/dosfsck/NOTICE.txt").read_bytes(), (ROOT/"third_party/dosfsck/COPYING").read_bytes(), (ROOT/"third_party/dosfsck/OPENWATCOM-LICENSE.txt").read_bytes(), (ROOT/"third_party/dosfsck/CAUSEWAY-README.txt").read_bytes()])
    result["TOOLS.TXT"]=b"FreeDOS repair tools. Original packages and corresponding sources: ciukidos-unified-source.tar.xz.\r\n"+b"\r\n\r\n".join(notices)
    for name,data in result.items():(rescue/name).write_bytes(data)
    return {"/system/rescue/"+name:rescue/name for name in result}


def startup_disk_payloads(dos_image, identity, license_dir, rescue):
    """Extract runtime diskette inputs from a qualified DOS file, no rebuild."""
    sources={}
    conformance_spec=importlib.util.spec_from_file_location("rescue_readback",ROOT/"scripts/dos_conformance.py")
    conformance=importlib.util.module_from_spec(conformance_spec);conformance_spec.loader.exec_module(conformance)
    # Runtime Startup Disk inputs, extracted from this build's qualified fork.
    # No second kernel build, boot profile or host rescue image is produced.
    rescue.mkdir(exist_ok=True)
    with dos_image.open("rb") as stream:
        mbr=stream.read(512)
    require(mbr[510:]==b"\x55\xaa" and mbr[450] in (6,14),"rescue source partition")
    start=struct.unpack_from("<I",mbr,454)[0]*512
    for name,key in (("KERNEL.SYS","kernel"),("COMMAND.COM","shell")):
        data=conformance.read_file(dos_image,"/"+name,start)
        require(hashlib.sha256(data).hexdigest()==identity[key]["sha256"],"rescue source identity: "+name)
        (rescue/name).write_bytes(data)
        sources["/system/rescue/"+name]=rescue/name
    # fx-l10n: the Italian FreeCOM for an Italian Startup Disk (apps/control/startup_disk.h).
    shell_it=identity.get("nls",{}).get("italian_shell")
    if shell_it:
        data=conformance.read_file(dos_image,shell_it["path"],start)
        require(hashlib.sha256(data).hexdigest()==shell_it["sha256"],"rescue source identity: Italian FreeCOM")
        (rescue/"IT").mkdir(exist_ok=True);(rescue/"IT"/"COMMAND.COM").write_bytes(data)
        sources["/system/rescue/IT/COMMAND.COM"]=rescue/"IT"/"COMMAND.COM"
    sources["/system/rescue/BOOT12.BIN"]=ROOT/"third_party/freedos/1.3/boot12.bin"
    notice=b"\n\n".join((license_dir/name).read_bytes() for name in ("CIUKIDOS.TXT","FDK-GPL2.TXT","FREECOM.TXT","SUPPL.TXT"))
    (rescue/"COPYING.TXT").write_bytes(notice)
    sources["/system/rescue/COPYING.TXT"]=rescue/"COPYING.TXT"
    cd_notice=[]
    # fx-relaudit round 2 (lead decision 1): XCDROM 2.2 and SHSUCDX come from
    # public tracked archives (third_party/xcdrom-2.2, the FreeDOS 1.3
    # package in third_party/freedos/1.3/rescue), never from the private
    # third_party/drivers collection.
    pins=json.loads((ROOT/"third_party/freedos/1.3/RESCUE.json").read_text())
    for row in pins:
        require(row["archive"].startswith(("third_party/freedos/1.3/rescue/","third_party/xcdrom-2.2/"))
                and ".." not in Path(row["archive"]).parts,"rescue CD archive must be a public tracked input")
        archive=ROOT/row["archive"]
        require(sha256(archive)==row["sha256"],"rescue CD archive identity")
        with zipfile.ZipFile(archive) as z:
            for name,digest in row["members"].items():
                data=z.read(name)
                require(hashlib.sha256(data).hexdigest()==digest,"rescue CD member identity")
                if name.lower().endswith((".sys",".com")):
                    name=Path(name).name.upper();(rescue/name).write_bytes(data)
                    sources["/system/rescue/"+name]=rescue/name
                else:cd_notice.append(data)
    (rescue/"CDNOTICE.TXT").write_bytes(b"\r\n\r\n".join(cd_notice))
    sources["/system/rescue/CDNOTICE.TXT"]=rescue/"CDNOTICE.TXT"
    sources.update(startup_disk_tools(rescue))
    return sources


def dos_payloads(out):
    """One required unified base, its probes and licenses; no fallback image."""
    sources, directories, metadata = {}, set(), {}
    dos_spec = importlib.util.spec_from_file_location("build_dos_image", ROOT / "scripts/build_dos_image.py")
    dos_build = importlib.util.module_from_spec(dos_spec)
    dos_spec.loader.exec_module(dos_build)
    dos_image, dos_manifest = dos_build.build()
    identity=dos_manifest.get("identity",{})
    require(dos_manifest.get("kernel")=="unified" and identity.get("profile",{}).get("ifs") is True and
            identity.get("kernel",{}).get("personality")=="ciukidos-fork", "canonical DOS requires the qualified unified IFS fork")
    sources["/system/dos/UNIFIED.IMG"] = dos_image
    sources["/system/dos/UNIFIED.SHA"] = dos_image.with_suffix(".SHA")
    sources["/system/dos/D48PLAN.TXT"] = dos_image.parent/"conformance/PLAN.TXT"
    directories.update(("/system/dos", "/system/dos/IT", "/system/licenses", "/Games"))
    metadata["dos"] = dos_manifest
    metadata["unified_dos"] = dos_manifest["unified_dos"]
    metadata["dos_conformance"] = {"reference": "host-harness-only", "kernel": "unified"}
    conformance_spec=importlib.util.spec_from_file_location("dos_conformance",ROOT/"scripts/dos_conformance.py")
    conformance=importlib.util.module_from_spec(conformance_spec); conformance_spec.loader.exec_module(conformance)
    unified=conformance.module("unified_system_disk",ROOT/"scripts/unified_dos.py")
    system_files,system_identity=unified.system_disk_payloads(out.parent/"system-disk")
    directories.add("/system/dos/sys")
    for name,path in system_files.items(): sources["/system/dos/sys/"+name]=path
    metadata["system_disk"]=system_identity
    sources.update(dos_realmode_payloads(dos_image, Path(out).parent, conformance))
    identity=dos_manifest["identity"]
    license_dir=ROOT/dos_manifest["licenses"]
    sources.update(startup_disk_payloads(dos_image,identity,license_dir,dos_image.parent/"rescue"))
    directories.update(("/system/rescue","/system/rescue/IT"))
    for name in ("CIUKIDOS.TXT","FDK-GPL2.TXT","FREECOM.TXT","SUPPL.TXT","SHARE.TXT","CIUKIDOS.JSN"):
        sources["/system/licenses/"+name]=license_dir/name
    games=conformance.module("build_games_disk",ROOT/"scripts/build_games_disk.py")
    packages=[]
    for package in games.PACKAGES:
        record, _, documents=games.package_files(package)
        packages.append(dict(record, name=package))
        for name, _ in documents:
            sources[f"/system/licenses/{package}-{name}"]=ROOT/games.GAMES/package/name
        sources[f"/system/licenses/{package}-UPSTREAM.json"]=ROOT/games.GAMES/package/"UPSTREAM.json"
    metadata["games"]={"kernel":"unified", "base":"/system/dos/UNIFIED.IMG", "packages":packages}
    free=games.free_hashes()
    return sources, directories, metadata, free


def dos_realmode_payloads(dos_image, out, conformance):
    """Expose the exact qualified unified kernel on the SAME physical C:.

    No second DOS kernel, nested disk boot, guest IFS or commercial payload.
    The lead's canonical build installs these alongside the V86 base.
    """
    import io
    nested = Path(dos_image).read_bytes()
    offset = conformance.reference_offset(nested)
    folder = Path(out) / "dos-realmode"
    folder.mkdir(parents=True, exist_ok=True)
    sources = {}
    for name in ("KERNEL.SYS", "COMMAND.COM"):
        target = folder / name
        target.write_bytes(conformance.read_file(io.BytesIO(nested), "/" + name, offset))
        sources["/system/dos/" + name] = target
    # fx-l10n: FreeCOM's Italian build for CiukiDOS mode (REALDOS.COM /IT),
    # the same pinned bytes as the guest's C:\IT\COMMAND.COM.
    (folder / "IT").mkdir(exist_ok=True)
    target = folder / "IT" / "COMMAND.COM"
    target.write_bytes(conformance.read_file(io.BytesIO(nested), "/IT/COMMAND.COM", offset))
    sources["/system/dos/IT/COMMAND.COM"] = target
    for name, defines in (("REALDOS.COM", []), ("WIN.COM", ["-dCIUKI_DOS_RETURN_ONLY=1"])):
        target = folder / name
        run("nasm", "-f", "bin", *defines, str(ROOT / "src/com/realmode.asm"), "-o", target)
        sources["/system/dos/" + name] = target
    # fx-gap61 DOS-9: the block driver that serves the user's CiukiDOS drive
    # (the DOS Box C:, exported before the restart) in CiukiDOS mode.
    target = folder / "CIUKIDSK.SYS"
    run("nasm", "-f", "bin", str(ROOT / "src/com/ciukidsk.asm"), "-o", target)
    sources["/system/dos/CIUKIDSK.SYS"] = target
    return sources


def verify_unified_payloads(candidate, manifest, placed=None):
    """Read the installed fork, sidecar and notices from the actual FAT32 image."""
    import io
    folded = {k.casefold(): v for k, v in (placed or {}).items()}
    def physical(path):
        """Layout 1 places the bytes under /CiukiOS; records keep logical names."""
        return folded.get(path.casefold(), path)
    spec=importlib.util.spec_from_file_location("dos_conformance",ROOT/"scripts/dos_conformance.py")
    conformance=importlib.util.module_from_spec(spec); spec.loader.exec_module(conformance)
    unified=conformance.module("unified_dos",ROOT/"scripts/unified_dos.py")
    nested=conformance.read_file(candidate,physical("/SYSTEM/DOS/UNIFIED.IMG"),PART_LBA*SECTOR)
    sidecar=conformance.read_file(candidate,physical("/SYSTEM/DOS/UNIFIED.SHA"),PART_LBA*SECTOR)
    require(sidecar==(unified.sha(nested)+"\n").encode(),"unified sidecar read-back")
    def read_unified(path):
        if path.startswith("/system/licenses/"):
            return conformance.read_file(candidate,physical(path),PART_LBA*SECTOR)
        return conformance.read_file(io.BytesIO(nested),path,conformance.reference_offset(nested))
    notices={p.name:p.read_bytes() for p in (ROOT/manifest["licenses"]).iterdir()}
    unified.readback(read_unified,manifest["identity"],notices)
    for name in ("KERNEL.SYS", "COMMAND.COM"):
        require(conformance.read_file(candidate,physical("/system/dos/"+name),PART_LBA*SECTOR)==read_unified("/"+name),
                "physical DOS must use the exact unified " + name)


def games_payloads(dos_image, out=None):
    """Owner decisions 2026-10-12/14: Wolfenstein 3-D, DOOM and Quake shareware are
    pre-installed. The games disk (the DOS system plus \\WOLF3D, \\DOOM and \\QUAKE,
    from the pinned archives in third_party/games) is the base of every
    /Programs/dosbox window VM (dosvm_disk.c, C:\\GAMES\\CIUKIGAM.IMG); the
    packages' licence documents and provenance go to /system/licenses.
    Returns sources, directories, metadata and the SHA-256 set of pinned
    shareware files the local-payload guard accepts. out: the disk's path
    (default build/f0/games/CIUKIGAM.IMG; host tests write elsewhere)."""
    spec = importlib.util.spec_from_file_location("build_games_disk", ROOT / "scripts/build_games_disk.py")
    games = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(games)
    image, manifest = games.build(out, dos_image)
    sources = {"/Games/CIUKIGAM.IMG": image}
    for record in manifest["licenses"]:
        sources[f"/system/licenses/{record['package']}-{record['name']}"] = ROOT / record["path"]
    for package in manifest["packages"]:
        sources[f"/system/licenses/{package['name']}-UPSTREAM.json"] = ROOT / games.GAMES / package["name"] / "UPSTREAM.json"
    metadata = {k: v for k, v in manifest.items() if k not in ("checkers", "geometry")}
    return sources, {"/Games", "/system/licenses"}, metadata, games.free_hashes()


def payload_records(sources):
    return [{"path": name, "sha256": sha256(source), "size": source.stat().st_size,
             "attributes": 32 | (1 if name.startswith("/WINDOWS/FONTS/") and source.parent in (ROOT / "assets/fonts/liberation", ROOT / "assets/fonts/fallback") else 0)}
            for name, source in sorted(sources.items())]


def populate_payloads(volume, sources, directories, placed=None):
    # FAT names are case-insensitive: lanes spell the same folder differently
    # (/System/Settings, /system/settings); create each folder once.
    # fx-layout R3-8: `sources` keeps the logical names (the per-name rules
    # below read them); `placed` maps each to its layout-1 physical path, and
    # `directories` are then the physical ones.
    placed = placed or {}
    made = set()
    for directory in sorted(directories, key=lambda p: (p.count("/"), p)):
        if directory.casefold() in made:
            continue
        made.add(directory.casefold())
        run("mmd", "-i", volume, "::" + directory)
    for name, source in sorted(sources.items()):
        target = placed.get(name, name)
        # All FAT timestamps come from mtools' SOURCE_DATE_EPOCH clock,
        # including wallpapers. -m would instead retain checkout mtimes.
        run("mcopy", "-i", volume, source, "::" + target)
        if name.startswith("/WINDOWS/FONTS/") and source.parent in (ROOT / "assets/fonts/liberation", ROOT / "assets/fonts/fallback"):
            run("mattrib", "-i", volume, "+r", "::" + target)


def check_payloads(image, payloads, directories):
    """Read every file from the final disk, rather than trusting the staging volume."""
    volume = f"{image}@@{PART_LBA * SECTOR}"
    for directory in sorted(directories):
        subprocess.run(["mdir", "-i", volume, "::" + directory], cwd=ROOT,
                       check=True, stdout=subprocess.DEVNULL)
    # A case-insensitive lookup alone would accept all-uppercase 8.3 names.
    # Check enumeration too: Files must display the owner's exact long names.
    display_names = {name for name in ("Programs", "Documents", "System", "Games")
                     if "/" + name in directories}
    if display_names:
        # -a: layout 1 keeps /System as a hidden anchor (native layout); its long name still counts.
        listing = subprocess.run(["mdir", "-a", "-b", "-i", volume, "::/"], cwd=ROOT,
                                 check=True, capture_output=True, text=True).stdout
        names = {line.rstrip("/").rsplit("/", 1)[-1] for line in listing.splitlines()}
        for name in sorted(display_names):
            require(name in names, f"directory display name: {name}")
    for payload in payloads:
        # mcopy's '-' destination writes raw file bytes to stdout without scratch copies.
        data = subprocess.run(["mcopy", "-i", volume, "::" + payload["path"], "-"],
                              cwd=ROOT, check=True, capture_output=True).stdout
        require(len(data) == payload["size"], f"payload size: {payload['path']}")
        require(hashlib.sha256(data).hexdigest() == payload["sha256"],
                f"payload SHA-256: {payload['path']}")
    print(f"T1 PASS: {len(payloads)} payloads read back with matching sizes/SHA-256; required directories")


def prepare_loader(raw):
    loader = bytearray(raw)
    require(16 < len(loader) <= 1023 * SECTOR and len(loader) % SECTOR == 0,
            "loader size")
    magic, version, _, _, entry, length = HEADER.unpack_from(loader)
    require(magic == b"CLDR" and version == 1 and length == 16, "loader header")
    require(16 <= entry < len(loader), "loader entry")
    struct.pack_into("<H", loader, 6, len(loader) // SECTOR)
    struct.pack_into("<I", loader, 8, zlib.crc32(loader[16:]))
    return loader


def initialize_blackbox(volume):
    """Reserve raw crash sectors outside allocation and BPB metadata."""
    descriptor = bytearray(SECTOR)
    struct.pack_into("<4sIII", descriptor, 0, b"CBB1", 1, BLACKBOX_FIRST, BLACKBOX_SECTORS)
    struct.pack_into("<I", descriptor, 508, zlib.crc32(descriptor[:508]))
    with volume.open("r+b") as stream:
        bpb = stream.read(SECTOR)
        require(struct.unpack_from("<H", bpb, 14)[0] == FAT_RESERVED, "blackbox reserved geometry")
        require(struct.unpack_from("<HH", bpb, 48) == (1, 6), "blackbox BPB overlap")
        stream.seek(BLACKBOX_DESCRIPTOR * SECTOR)
        stream.write(descriptor)
        stream.seek(BLACKBOX_FIRST * SECTOR)
        stream.write(bytes(BLACKBOX_SECTORS * SECTOR))


def kmod_module():
    spec = importlib.util.spec_from_file_location("image_kmod_build", ROOT / "scripts/kmod_build.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def module_payloads(kernel):
    """fx-kmod KM15: the .CKM files of build/f0/modules (beside the complete
    kernel) as image payloads, checked against the manifest compiled into that
    kernel: every manifest module has its file with the recorded size and
    SHA-256, no unlisted .CKM exists, and a kernel from before K1 (no
    .kmod_manifest section) carries none. The .dbg sidecars stay out of the
    image (like symbol-map.json.gz). Returns (sources, directories, records)
    where each record is {name, class, sha256, ro_pages, rw_pages, ids}."""
    kb = kmod_module()
    folder = Path(kernel).parent / "modules"
    files = sorted(folder.glob("*.CKM")) if folder.is_dir() else []
    manifest = kb.manifest_of_kernel(kernel)
    errors = kb.closure_errors(manifest, {f"{MODULES_DIR.lower()}/{p.name.lower()}": (p.stat().st_size, sha256(p)) for p in files})
    require(not errors, "kernel modules: " + "; ".join(errors))
    records = []
    classes = {v: k for k, v in kb.CKM_CLASS.items()}
    for m in (manifest["modules"] if manifest else []):
        providers = manifest["providers"][m["first_provider"]:m["first_provider"] + m["provider_count"]]
        devices = manifest["devices"][m["first_device"]:m["first_device"] + m["device_count"]]
        ids = [f"{'pci' if d[0] == kb.CKM_META_PCI else 'isapnp'}:{d[2]:04x}:{d[3]:04x}" for d in devices]
        records.append({"name": m["name"], "class": classes[m["class_id"]], "sha256": m["sha256"].hex(),
                        "ro_pages": m["ro_pages"], "rw_pages": m["rw_pages"], "providers": [p["id"] for p in providers],
                        "ids": ids})
    sources = {f"{MODULES_DIR}/{p.name}": p for p in files}
    return sources, ({MODULES_DIR} if files else set()), records


def check_modules_image(image, installed_kernel, payloads, placed=None):
    """fx-kmod KM15 T1: read the INSTALLED kernel's manifest and the module files
    back from the final disk (same bytes, same size, no unlisted .CKM in the
    modules folder)."""
    kb = kmod_module()
    manifest = kb.manifest_of_kernel(installed_kernel)
    volume = f"{image}@@{PART_LBA * SECTOR}"
    first = f"{MODULES_DIR}/{manifest['modules'][0]['name']}" if manifest and manifest["modules"] else MODULES_DIR + "/x"
    folder = (placed or {}).get(first, first).rsplit("/", 1)[0]
    listing = subprocess.run(["mdir", "-a", "-b", "-i", volume, "::" + folder], cwd=ROOT,
                             capture_output=True, text=True).stdout.splitlines()
    on_disk = {line.rstrip("/").rsplit("/", 1)[-1].lower() for line in listing if line.lower().endswith(".ckm")}
    listed = {m["name"].lower() for m in (manifest["modules"] if manifest else [])}
    require(on_disk == listed, f"modules folder holds {sorted(on_disk)}, the kernel manifest lists {sorted(listed)}")
    for m in (manifest["modules"] if manifest else []):
        path = f"{MODULES_DIR}/{m['name']}"
        data = subprocess.run(["mcopy", "-i", volume, "::" + (placed or {}).get(path, path), "-"],
                              cwd=ROOT, check=True, capture_output=True).stdout
        require(len(data) == m["file_size"] and hashlib.sha256(data).digest() == m["sha256"],
                f"module {m['name']} on the disk differs from the kernel manifest")
    require(not [p for p in payloads if p["path"].lower().endswith(".ckm")] or manifest is not None,
            "a .CKM payload with a kernel that has no manifest")
    print(f"T1 PASS: {len(listed)} kernel module(s) match the manifest in the installed kernel")


def bootstat_record():
    """A clean CBS1 record: CRC-32 over bytes 0-3 and 5-507 (byte 4 is the loader's)."""
    record = bytearray(SECTOR)
    record[:4] = b"CBS1"
    record[5] = 1
    struct.pack_into("<I", record, 508, zlib.crc32(bytes(record[5:508]), zlib.crc32(bytes(record[:4]))))
    return bytes(record)


def initialize_bootstat(volume):
    """Sector 9 of the reserved area (Setup's formatter leaves it zero)."""
    with volume.open("r+b") as stream:
        stream.seek(BOOTSTAT_SECTOR * SECTOR)
        require(stream.read(SECTOR) == bytes(SECTOR), "boot-status sector free")
        stream.seek(BOOTSTAT_SECTOR * SECTOR)
        stream.write(bootstat_record())


def initialize_attempt_store(volume):
    """fx-kmod KM11: partition sectors 10-11 (the CKA1 store) are zero in a new image."""
    with volume.open("r+b") as stream:
        stream.seek(ATTEMPT_STORE_SECTOR * SECTOR)
        require(stream.read(ATTEMPT_STORE_SECTORS * SECTOR) == bytes(ATTEMPT_STORE_SECTORS * SECTOR),
                "attempt-store sectors free")
        stream.seek(ATTEMPT_STORE_SECTOR * SECTOR)
        stream.write(bytes(ATTEMPT_STORE_SECTORS * SECTOR))


def stage_sfc(directory, sources, exclude=frozenset()):
    """/System/SFC.LST: 'sha256 size path' per system payload, the same
    records as build-manifest.json. Before BUILD.TXT, never itself.
    `exclude`: case-folded paths outside the baseline (fx-privpayload: private
    payloads are not system files; the installed identity does not depend on them)."""
    lines = []
    for name, source in sorted(sources.items(), key=lambda item: item[0].casefold()):
        folded = name.casefold()
        if folded.startswith(SFC_INCLUDE) and folded not in exclude:
            lines.append(f"{sha256(source)} {source.stat().st_size} {name}\n")
    directory.mkdir(parents=True, exist_ok=True)
    target = directory / "SFC.LST"
    target.write_text("; CiukiOS System File Checker baseline: sha256 size path\n" + "".join(lines), encoding="ascii")
    sources["/System/SFC.LST"] = target
    return len(lines)


def check_image(image, volume):
    with image.open("rb") as stream:
        mbr = stream.read(SECTOR)
        require(len(mbr) == SECTOR and mbr[510:] == b"\x55\xaa", "MBR signature")
        parts = [mbr[446+i*16:462+i*16] for i in range(4)]
        require(parts[0][0] == 0x80 and parts[0][4] == 0x0C, "active FAT32 LBA")
        start, count = struct.unpack_from("<II", parts[0], 8)
        require(start == PART_LBA and count == IMAGE_BYTES // SECTOR - start, "FAT32 BPB")
        require(all(p == bytes(16) for p in parts[1:]), "single partition")
        magic, version, sectors, crc, entry, length = HEADER.unpack(stream.read(16))
        require(magic == b"CLDR" and version == 1 and length == 16, "loader header")
        require(1 <= sectors <= 1023 and 16 <= entry < sectors * SECTOR, "loader extent")
        payload = stream.read(sectors * SECTOR - length)
        require(len(payload) == sectors * SECTOR - length, "FAT32 BPB")
        require(zlib.crc32(payload) == crc, "loader CRC32")
        gap = stream.read((PART_LBA - 1 - sectors) * SECTOR)
        require(gap == bytes(len(gap)), "reserved disk gap")
        bpb = stream.read(SECTOR)
    bps, spc, reserved, fats = struct.unpack_from("<HBHB", bpb, 11)
    require((bps, spc, reserved, fats) == (512, 8, FAT_RESERVED, 2), "FAT32 geometry")
    require(struct.unpack_from("<H", bpb, 17)[0] == 0, "FAT32 BPB")
    require(struct.unpack_from("<H", bpb, 22)[0] == 0, "FAT32 BPB")
    total = struct.unpack_from("<I", bpb, 32)[0]
    fat_size = struct.unpack_from("<I", bpb, 36)[0]
    require(total == count, "partition/BPB size")
    require((total - reserved - fats * fat_size) // spc >= 65525, "FAT32 cluster count")
    require(struct.unpack_from("<I", bpb, 44)[0] == 2, "root cluster")
    require(struct.unpack_from("<HH", bpb, 48) == (1, 6), "FSInfo/backup locations")
    require(bpb[510:] == b"\x55\xaa", "FAT32 BPB")
    with volume.open("rb") as stream:
        stream.seek(SECTOR)
        fsinfo = stream.read(SECTOR)
        require(struct.unpack_from("<I", fsinfo)[0] == 0x41615252, "FAT32 BPB")
        require(struct.unpack_from("<I", fsinfo, 484)[0] == 0x61417272, "FAT32 BPB")
        require(fsinfo[508:] == b"\0\0\x55\xaa", "FAT32 BPB")
        stream.seek(BLACKBOX_DESCRIPTOR * SECTOR)
        descriptor = stream.read(SECTOR)
        require(struct.unpack_from("<4sIII", descriptor) == (b"CBB1", 1, BLACKBOX_FIRST, BLACKBOX_SECTORS), "blackbox descriptor")
        require(struct.unpack_from("<I", descriptor, 508)[0] == zlib.crc32(descriptor[:508]), "blackbox descriptor checksum")
        stream.seek(BLACKBOX_FIRST * SECTOR)
        require(stream.read(BLACKBOX_SECTORS * SECTOR) == bytes(BLACKBOX_SECTORS * SECTOR), "blackbox empty ring")
        stream.seek(BOOTSTAT_SECTOR * SECTOR)
        require(stream.read(SECTOR) == bootstat_record(), "boot-status sector")
        stream.seek(ATTEMPT_STORE_SECTOR * SECTOR)
        require(stream.read(ATTEMPT_STORE_SECTORS * SECTOR) == bytes(ATTEMPT_STORE_SECTORS * SECTOR),
                "attempt-store sectors (CKA1, KM11) are zero")
        stream.seek(6 * SECTOR)
        require(stream.read(SECTOR) == bpb, "backup BPB")
        require(stream.read(SECTOR) == fsinfo, "backup FSInfo")
    run("fsck.fat", "-n", volume)
    print("T1 PASS: MBR, FAT32 geometry, fsck, loader size and CRC32")


# fx-gpuplat round 6 (lead decision N6): a firmware file keeps its Linux
# name below the FIRMWARE folder, with at most one subfolder level (the
# vendor directory of linux-firmware: /System/firmware/radeon/R300_cp.bin for
# request_firmware("radeon/R300_cp.bin")); the classic flat files stay. Each
# component is a plain name of [A-Za-z0-9._+-] (the shared DRM layer's rule,
# src/kernel/drivers/video/linuxdrm/firmware.c plain_name).
FIRMWARE_ROOT = "/System/firmware/"
FIRMWARE_MANIFEST = "manifest.txt"   # src/kernel/drivers/video/linuxdrm/firmware_kernel.h
_FIRMWARE_COMPONENT = re.compile(r"[A-Za-z0-9._+-]+")


def firmware_manifest_text(record):
    """The FIRMWARE folder's manifest the kernel's firmware hook checks every
    file against before a module gets it (firmware_kernel.c): one line per
    installed file, `<sha256> <bytes> <name below the folder>`, sorted."""
    lines = ["# CiukiOS firmware manifest 1: sha256 bytes name (scripts/build_image.py firmware_payloads)"]
    for row in sorted(record["files"], key=lambda r: r["path"]):
        lines.append(f'{row["sha256"]} {row["size"]} {row["path"][len(FIRMWARE_ROOT):]}')
    return "\n".join(lines) + "\n"


def firmware_payloads(folder=None, stage=None):
    """Ship pinned firmware and notices without enabling a hardware backend.
    With `stage` (a build folder), also the FIRMWARE folder's manifest.txt
    (firmware_manifest_text), written there and installed beside the files."""
    folder = Path(folder) if folder is not None else ROOT / "assets/firmware"
    record = json.loads((folder / "manifest.json").read_text())
    require(record.get("schema") == 1 and record.get("files"), "firmware inventory")
    sources = {}
    directories = {"/System", "/System/firmware"}
    for row in record["files"]:
        relative = Path(row["source"])
        path = row["path"]
        require(not relative.is_absolute() and ".." not in relative.parts,
                "firmware source path")
        below = path[len(FIRMWARE_ROOT):].split("/") if path.startswith(FIRMWARE_ROOT) else []
        require(1 <= len(below) <= 2 and
                all(_FIRMWARE_COMPONENT.fullmatch(c) and c not in (".", "..") for c in below) and
                below != [FIRMWARE_MANIFEST],
                "firmware destination path")
        require(path.casefold() not in {name.casefold() for name in sources},
                "duplicate firmware destination")
        source = folder / relative
        require(source.is_file(), f"firmware missing: {relative}")
        require(source.stat().st_size == row["size"] and sha256(source) == row["sha256"],
                f"firmware identity: {relative}")
        sources[path] = source
        if len(below) == 2:
            directories.add(FIRMWARE_ROOT + below[0])
    if stage is not None:
        stage = Path(stage)
        stage.mkdir(parents=True, exist_ok=True)
        manifest = stage / FIRMWARE_MANIFEST
        text = firmware_manifest_text(record)
        if not manifest.exists() or manifest.read_text() != text:
            manifest.write_text(text)
        sources[FIRMWARE_ROOT + FIRMWARE_MANIFEST] = manifest
    return sources, directories, record


def soundfont_inventory(folder=None):
    """Validate the source inventory; the full bank need not be on the disk."""
    folder=Path(folder or ROOT / "assets/audio/soundfonts")
    from importlib.util import spec_from_file_location, module_from_spec
    spec=spec_from_file_location("ciuki_soundfont_recipe", ROOT / "assets/audio/soundfonts/prepare.py")
    recipe=module_from_spec(spec);spec.loader.exec_module(recipe)
    inventory=folder / "inventory.json"
    require(inventory.is_file(), "FluidR3 banks missing: stage pinned archive and run assets/audio/soundfonts/prepare.py")
    record=json.loads(inventory.read_text())
    require(record.get("schema")==1 and record.get("archive_sha256")==recipe.ARCHIVE_SHA256, "FluidR3 source archive pin")
    banks=record.get("banks", [])
    require({b["file"] for b in banks}=={"FluidR3_GM.sf3", "FluidR3_Ciuki.sf2"} and len(banks)==2, "two FluidR3 banks required")
    for bank in banks:
        name=bank["file"]
        require(bank.get("license")=="MIT" and bank.get("gm_programs")==128 and bank.get("drum_bank")==128, "FluidR3 GM coverage/licence")
        require(type(bank.get("bytes")) is int and bank["bytes"]>0 and
                re.fullmatch(r"[0-9a-f]{64}",bank.get("sha256", "")), "FluidR3 bank record")
        if name=="FluidR3_GM.sf3":
            require(bank["sha256"]==recipe.SF3_SHA256 and bank["bytes"]==recipe.SF3_BYTES, "full FluidR3 pin")
        else:require(bank["bytes"]<=32*1024*1024, "reduced FluidR3 budget")
    sf3=record.get("sf3",{})
    require(sf3.get("input_sha256")==recipe.FULL_SHA256 and sf3.get("output_sha256")==recipe.SF3_SHA256 and
            sf3.get("converter")==recipe.ENCODER_VERSION and sf3.get("quality")==0.6 and
            sf3.get("converter_sha256")==sha256(ROOT/"assets/audio/soundfonts/sf3encode.c"), "SF3 conversion pin")
    return record


def soundfont_optional_records(folder=None):
    """Pinned CD-only records; catalogue generation needs no full-bank bytes."""
    return [{"path":"/system/SoundFonts/"+b["file"], "size":b["bytes"], "sha256":b["sha256"]}
            for b in soundfont_inventory(folder)["banks"] if b["file"]=="FluidR3_GM.sf3"]


def soundfont_payloads(folder=None, *, optional=False):
    """Validate only the requested distribution: reduced disk or full CD/CUP."""
    folder=Path(folder or ROOT / "assets/audio/soundfonts")
    record=soundfont_inventory(folder)
    sources={} if optional else {"/system/SoundFonts/soundfonts.json":folder/"inventory.json"}
    for bank in record["banks"]:
        name=bank["file"]
        if (name=="FluidR3_GM.sf3")!=optional:continue
        path=folder/name
        require(path.is_file() and path.stat().st_size==bank["bytes"] and sha256(path)==bank["sha256"], "FluidR3 bank size/hash")
        sources["/system/SoundFonts/"+name]=path
    for name in (() if optional else ("LICENSE-FluidR3.txt", "AUTHORS-FluidR3.txt")):
        require((folder/name).is_file(), "FluidR3 licence/author notice missing")
        sources["/system/licenses/"+name]=folder/name
    if not optional:
        sources.update(gm_collection_payload(folder, record))
    return sources, record


GM_COLLECTION = "/system/SoundFonts/FluidR3_Ciuki.dls"


def gm_collection_payload(folder, inventory):
    """fx-dxextras: the DirectMusic default GM collection, the DLS conversion
    of the reduced bank (assets/audio/soundfonts/sf2dls.py, record dls.json).
    Its Win32 path is the GMFilePath the w32srv defaults write
    (sdk/win32/include/w32/dxlevel.h W32_DX_GM_COLLECTION_PATH)."""
    record_path=folder/"dls.json"
    require(record_path.is_file(), "DirectMusic GM collection missing: run assets/audio/soundfonts/sf2dls.py")
    dls=json.loads(record_path.read_text())
    reduced=next(b for b in inventory["banks"] if b["file"]=="FluidR3_Ciuki.sf2")
    require(dls.get("schema")==1 and dls.get("file")=="FluidR3_Ciuki.dls" and dls.get("license")=="MIT" and
            dls.get("input_sha256")==reduced["sha256"] and dls.get("archive_sha256")==inventory["archive_sha256"] and
            dls.get("gm_programs")==128 and dls.get("drum_kits",0)>=1 and dls.get("bytes",0)<=32*1024*1024,
            "DirectMusic GM collection record")
    path=folder/dls["file"]
    require(path.is_file() and path.stat().st_size==dls["bytes"] and sha256(path)==dls["sha256"], "DirectMusic GM collection size/hash")
    header=(ROOT/"sdk/win32/include/w32/dxlevel.h").read_text()
    win32=re.search(r'#define W32_DX_GM_COLLECTION_PATH "([^"]+)"', header)[1].replace("\\\\","\\")
    require(win32.casefold()==("C:"+GM_COLLECTION.replace("/","\\")).casefold(), "GMFilePath and the staged GM collection differ")
    return {GM_COLLECTION: path}


def win32_payloads(folder=None):
    """T1: inspect every builtin before image mutation; payload readback hashes
    cover both manifests and every DLL. Never build or fetch from this path."""
    import struct
    from scripts.win32 import stubs
    folder=Path(folder or ROOT / "build/apps/win32")
    manifest=folder / "builtin-store.json"
    stubs.verify_store(manifest)
    store=json.loads(manifest.read_text())
    require(any(d["name"] == "ntdll.dll" for d in store["dlls"]), "missing builtin ntdll")
    binary=struct.pack("<II", 1, len(store["dlls"]))
    sources={"/System/Win32/builtin-store.json": manifest,
             "/System/Win16/win16host.exe": folder / "win16/win16host.exe",
             "/System/Win16/win16host.json": folder / "win16/win16host.json",
             "/System/Win32/is5boot.exe": folder / "is5boot.exe",
             # fx-dosfromwin: the DOS agent (kernel DOS spawn, sdk/win32/dosagent).
             "/System/Win32/dosagent.exe": folder / "dosagent.exe",
             # fx-ndis round 13: the device co-installer helper (apps/ndhelper).
             "/System/Win32/ndhelper.exe": folder / "ndhelper.exe",
             "/system/licenses/IS5-blast.txt": ROOT / "sdk/win32/is5boot/blast-LICENSE.txt",
             "/System/Win32/SHIMS.INI": ROOT / "assets/win32/SHIMS.INI",
             # fx-safedisc round 6: Windows 98 Setup's WIN.INI (mutable, outside
             # the SFC baseline) and its read-only default, which updates refresh
             # (kernel32 profile.c reads it while C:\WINDOWS\WIN.INI is absent).
             "/WINDOWS/WIN.INI": ROOT / "assets/win32/WIN.INI",
             "/System/Win32/WIN.INI": ROOT / "assets/win32/WIN.INI",
             "/System/Win32/BUILTIN.BIN": folder / "BUILTIN.BIN",
             "/system/licenses/WIN32-LGPL.txt": ROOT / "sdk/win32/COPYING.LIB",
             "/system/licenses/WIN32-NOTICE.txt": ROOT / "sdk/win32/NOTICE.md",
             "/system/licenses/GLU-SGI-B-2.0.txt": ROOT / "sdk/win32/glu32/LICENSE-SGI-B-2.0.txt",
             "/system/licenses/GLU-UPSTREAM.json": ROOT / "sdk/win32/glu32/UPSTREAM.json",
             "/system/licenses/GLU-PATCHES.txt": ROOT / "sdk/win32/glu32/PATCHES.md",
             "/system/licenses/TinySoundFont.txt":ROOT / "sdk/win32/audio/tsf/LICENSE"}
    for name in ("COPYRIGHT","README.md","UPSTREAM.json"):
        sources["/system/licenses/GSM-"+name]=ROOT / "third_party/audio/gsm" / name
    if any(d.get("origin")=="CiukiOS bounded P5 implementation" for d in store["dlls"]):
        sources["/System/Win32/cpcodec.exe"]=folder / "cpcodec.exe"
        sources["/System/Win32/codecs-inventory.json"]=folder / "codecs-inventory.json"
        for name in ("LICENSE","COPYING.LIB","AUTHORS","SOURCE-OFFER.txt","PATCHES.md","README.md","codecs-sources.json"):
            sources["/system/licenses/WINE-"+name]=ROOT / "third_party/wine" / name
    if any(d.get("origin")=="CiukiOS DirectSetup installation identity" for d in store["dlls"]):
        sources["/System/Win32/upper-builtins-inventory.json"]=folder / "upper-builtins-inventory.json"
    if any(d.get("origin")=="CiukiOS W21 stub for an absent delay-loaded DLL" for d in store["dlls"]):
        sources["/System/Win32/absent-dll-stubs-inventory.json"]=folder / "absent-dll-stubs-inventory.json"
    for dll in store["dlls"]:
        require(dll["path"] == dll["name"] and len(dll["name"]) < 64, "builtin path")
        sources["/System/Win32/" + dll["name"]]=folder / dll["path"]
        binary+=struct.pack("<64s65s3xII4H", dll["name"].encode("ascii"), dll["sha256"].encode("ascii"),
                            dll["base"], dll["size"], *dll["version"])
    require((folder / "BUILTIN.BIN").read_bytes() == binary, "builtin binary manifest")
    # f5-20D: the qualified reused Wine PEs from the cached upper build join
    # the image's builtin store, replacing only generated census placeholders,
    # verified by hash, with the Wine licence, notices and source offer.
    from scripts.win32 import upper_dlls
    staged, staged_dir = upper_dlls.stage_reused(folder, store)
    if staged_dir:
        from scripts.win32 import wsh
        staged = wsh.stage(staged_dir, staged)
        from scripts.win32 import wine_help
        staged, help_sources = wine_help.stage(staged_dir, staged, core=folder)
        sources.update(help_sources)
        # fx-d3dinteg: the Wine 9 graphics lane (wined3d, d3d8, d3d9 and Wine's
        # DirectDraw as wineddraw.dll, used only under the ddraw-wined3d shim),
        # verified against config/wine9-d3d.json, with its notices and patch.
        from scripts.win32 import wine9_d3d
        staged = wine9_d3d.stage(staged_dir, staged)
        sources.update(wine9_d3d.notice_sources())
        # fx-d3d89 round 2: the DirectX 8.1 runtime lane (DirectPlay 8,
        # DirectMusic, the DirectSound effect DMOs, Direct3D Retained Mode,
        # DirectDraw Ex, DxDiag; Wine 10.0), verified against
        # config/wine-dx81.json, also in C:\WINDOWS\SYSTEM as the DirectX 8.1
        # redistributable installs it; not runtime-qualified.
        from scripts.win32 import wine_dx81
        staged, dx81_sources = wine_dx81.stage(staged_dir, staged, core=folder)
        sources.update(dx81_sources)
        manifest = staged_dir / "builtin-store.json"
        sources["/System/Win32/builtin-store.json"] = manifest
        sources["/System/Win32/BUILTIN.BIN"] = staged_dir / "BUILTIN.BIN"
        for dll in staged["dlls"]:
            if upper_dlls.staged_entry(dll):
                sources["/System/Win32/" + dll["name"]] = staged_dir / dll["path"]
        for name in ("LICENSE", "COPYING.LIB", "AUTHORS", "SOURCE-OFFER.txt", "PATCHES.md", "README.md",
                     "musl-COPYRIGHT.txt", "zlib-NOTICE.txt"):
            sources["/system/licenses/WINE-" + name] = ROOT / "third_party/wine" / name
        store = staged
        sources["/WINDOWS/WSCRIPT.EXE"] = staged_dir / "wscript.exe"
        sources["/WINDOWS/COMMAND/CSCRIPT.EXE"] = staged_dir / "cscript.exe"
        sources["/System/Win32/reconcile.exe"] = staged_dir / "reconcile.exe"
        sources["/System/Win32/oleobject.exe"] = staged_dir / "oleobject.exe"
        sources["/System/Win32/twainscan.exe"] = staged_dir / "twainscan.exe"
        sources["/WINDOWS/TWAIN_32.DLL"] = staged_dir / "twain_32.dll"
        for name in ("jscript.dll", "vbscript.dll", "scrrun.dll", "wshom.ocx", "twain_32.dll"):
            sources["/WINDOWS/SYSTEM/" + name] = staged_dir / name
        sources["/system/licenses/WSH-build.json"] = wsh.CACHE / "build.json"
        # fx-bc-oleoop: RPCSS.EXE in the Windows 98 system directory, the
        # class table combase starts for CLSCTX_LOCAL_SERVER activation.
        programs, _ = upper_dlls.stage_programs(staged_dir)
        sources.update(programs)
        # fx-inst-ikernel: STDOLE2.TLB and STDOLE32.TLB in the system directory,
        # imported by every typelib-marshalled IDispatch interface.
        sources.update(upper_dlls.stage_typelibs(staged_dir))
        # fx-inst-msi: Windows Installer 2.0 lives in the Windows 98 system
        # directory (MSIEXEC.EXE above, from stage_programs): InstMsiA and
        # setup bootstrappers read GetFileVersionInfo of SYSTEM\MSI.DLL and
        # its helpers, as the Installer key's InstallerLocation names it.
        for name in upper_dlls.SYSTEM_DIRECTORY_DLLS:
            if any(d["name"] == name and d.get("wine_reused") is True for d in staged["dlls"]):
                sources["/WINDOWS/SYSTEM/" + name.upper()] = staged_dir / name
        # The authored MSIHND.DLL identity (scripts/win32/msi.py) completes
        # InstMsiA 2.0's file set when the engine itself is staged.
        if "/WINDOWS/SYSTEM/MSI.DLL" in sources and any(d["name"] == "msihnd.dll" for d in staged["dlls"]):
            sources["/WINDOWS/SYSTEM/MSIHND.DLL"] = folder / "msihnd.dll"
        if programs:   # the guest check of out-of-process OLE (docs/validation/fx-bc-oleoop.md)
            from scripts.win32 import oleoop_fixture
            sources["/System/Win32/oleoop.exe"] = oleoop_fixture.build(
                ROOT / "build/host/win32/oleoop", [folder, upper_dlls.UPPER_PE])
    # fx-voodoo12 round 4: the 3dfx Voodoo Graphics/Voodoo2 GL modules and
    # Glide DLLs in the Windows 98 system directory, where the 3dfx kits put
    # GLIDE2X.DLL/GLIDE3X.DLL; plain system DLLs (not builtins), so a game's
    # own glide2x.dll beside its executable still comes first (verified
    # against build/apps/win32/voodoo/voodoo.json; scripts/win32/voodoo.py).
    voodoo = voodoo_recipe()
    sources.update(voodoo.stage(folder / "voodoo"))
    # fx-gpuhist round 18: the GL modules opengl32 loads by name for the display driver model's families
    # (Gallium softpipe/svga/i915/nv30, Utah-GLX Riva 128), verified against
    # build/apps/win32/glmodules/glmodules.json (scripts/win32/glmodules.py).
    sources.update(glmodules_recipe().stage(folder / "glmodules"))
    fixtures=json.loads((folder / "fixtures.json").read_text())
    from scripts.win32 import stockapps
    stock_paths = {stockapps.fixture_name(row): row["path"] for row in stockapps.programs()}
    require(stock_paths.keys() <= fixtures["files"].keys(), "stock program launchers missing; rebuild Win32 payloads")
    sources["/System/Win32/Fixtures/fixtures.json"]=folder / "fixtures.json"
    for name,digest in fixtures["files"].items():
        require(Path(name).name == name, "fixture path")
        require(sha256(folder / "fixtures" / name) == digest, "fixture hash")
        sources["/System/Win32/Fixtures/" + name]=folder / "fixtures" / name
        if name in stock_paths:
            sources[stock_paths[name]] = folder / "fixtures" / name
        if name in ("assocopen.exe", "sendmail.exe"):
            sources["/System/Win32/" + name]=folder / "fixtures" / name
        if name == "codecs.exe":
            sources["/System/Win32/codecs.exe"]=folder / "fixtures" / name
        if name == "mplayer.exe":
            sources["/System/Win32/mplayer.exe"]=folder / "fixtures" / name
        if name == "cdplayer.exe":
            sources["/WINDOWS/CDPLAYER.EXE"]=folder / "fixtures" / name
        if name == "dialer.exe":   # fx-tapi: Phone Dialer, the RequestMakeCall recipient
            sources["/WINDOWS/DIALER.EXE"]=folder / "fixtures" / name
        if name == "telephon.exe":   # Control Panel > Telephony and Modems
            sources["/System/Win32/telephon.exe"]=folder / "fixtures" / name
    # Same pinned source bytes as the native store, visible to file pickers,
    # installers and GetFontData; installed faces share this writable folder.
    native_fonts,_=font_payloads()
    sources.update({"/WINDOWS/FONTS/"+Path(name).name:source for name,source in native_fonts.items() if name.endswith(".ttf")})
    return sources, {"/WINDOWS", "/WINDOWS/COMMAND", "/System/Win16", "/WINDOWS/SYSTEM", "/WINDOWS/SYSTEM32", "/WINDOWS/SYSTEM32/DRIVERS", "/WINDOWS/TEMP", "/WINDOWS/FONTS", "/WINDOWS/Desktop", "/WINDOWS/Start Menu", "/WINDOWS/Start Menu/Programs", "/WINDOWS/Start Menu/Programs/StartUp", "/WINDOWS/Application Data", "/Program Files", "/Program Files/Accessories", "/Program Files/Common Files", "/Documents", "/WINDOWS/CRASH", "/System", "/system/licenses", "/System/Win32", "/System/Win32/Fixtures", "/System/Win32/Fixtures/Help"}, {
        "manifest_sha256": sha256(manifest), "builtins": store["dlls"],
        "msvcrt_policy": store.get("msvcrt_policy")}


def registry_payloads(directory):
    """Seed the persistent identity root using libreg's UTF-8 text dialect."""
    revision, _ = git_identity()
    # JSON quoting shares the registry string escapes for this ASCII metadata.
    # ensure_ascii=False keeps the UTF-8 storage contract explicit.
    quote = lambda value: json.dumps(value, ensure_ascii=False)
    text = ("; ciuki-registry generation=1\n"
            "; System identity seeded by the image builder\n"
            "[System\\Version]\n"
            f"name = {quote('CiukiOS')}\n"
            f"version = {quote(read_version()['display'])}\n"
            f"build = {quote(revision)}\n"
            "[System\\Identity]\n"
            f"Tagline = {quote('Classic computing, one woof at a time.')}\n")
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / "System.reg"
    path.write_text(text, encoding="utf-8")
    # sec-k06: native machine roots use only the SYSTEM broker's backing tree.
    programs = directory / "Programs.reg"
    programs.write_text("; ciuki-registry generation=0\n[Programs]\n", encoding="utf-8")
    machine = "/System/Security/Registry/Machine"
    return {machine + "/System.reg": path, machine + "/Programs.reg": programs}, {
        "/System", "/System/Security", "/System/Security/Registry", machine}
    # end sec-k06


# ---- sec-user-02: ready-image account provisioning (user-security-contract.md 3.6, 5.2) ----
# A ready image (the canonical build/f0 image: QEMU, VirtualBox, VMware, raw
# disk) carries the exact section 3.6 READY seed and its UNPROVISIONED
# bootstrap.state, declared by explicit build metadata ("provisioning": kind
# "ready"), never inferred from a missing users.dat. The seed holds no secret:
# CiukiUser's empty verifier, its fresh salt and the per-install machine SID
# are created by ACCOUNT on the first boot of each copy. CiukiAdministrator and
# Guest stay disabled and unset. The Setup CD excludes these files
# (scripts/build_cd.py); Setup stages its own Setup seed instead.
PROVISION_DIRECTORY = "/System/Security"
PROVISION_SEED = PROVISION_DIRECTORY + "/provision.seed"
PROVISION_STATE = PROVISION_DIRECTORY + "/bootstrap.state"
PROVISION_DIRECTORIES = {"/System", PROVISION_DIRECTORY, "/WINDOWS", "/WINDOWS/Profiles"}
READY_RECORDS = ((500, 2, 3, "CiukiAdministrator"), (501, 2, 4, "Guest"), (1000, 9, 3, "CiukiUser"))


def ready_seed():
    """CIUKISEE version 2, generation 0, next_uid 1001, three records, origin 1,
    auto_logon_uid 1000; SHA-256 of the whole file with its digest field zeroed."""
    data = bytearray(96 + 256 * len(READY_RECORDS))
    data[0:8] = b"CIUKISEE"
    struct.pack_into("<IIQIIII", data, 8, 2, 96, 0, 1001, len(READY_RECORDS), 0, 256)
    struct.pack_into("<IIII", data, 52, 1, 1000, 0, 0)  # origin, auto_logon_uid, reserved (SID 40..52 zero)
    for index, (uid, flags, groups, name) in enumerate(READY_RECORDS):
        record = 96 + 256 * index
        struct.pack_into("<IIIIII", data, record, uid, flags, groups, 0, 0, 0)
        data[record + 24:record + 24 + len(name)] = name.encode("ascii")
    data[64:96] = hashlib.sha256(bytes(data)).digest()
    return bytes(data)


def format_serial(epoch):
    """fx-sshchk: the volume serial FORMAT gives a volume (MS-DOS 4.0 and later,
    Windows): from the date and time of the format. Microsoft's FAT
    specification (\"FAT: General Overview of On-Disk Format\", BS_VolID):
    \"usually generated by simply combining the current date and time into a
    32-bit value\"; FORMAT's combination is low word (month<<8|day) +
    (seconds<<8|hundredths), high word (hours<<8|minutes) + year, as the
    kernel's FORMAT (src/kernel/fs/mount.c storage_format_serial). The image's
    format time is its build clock (build-clock.json utc_epoch, UTC, no
    hundredths): every build gets its own serial, and the same build the same
    one (mkfs.fat --invariant alone gave every image 1234-ABCD)."""
    from datetime import datetime, timezone
    t = datetime.fromtimestamp(int(epoch), timezone.utc)
    low = ((t.month << 8 | t.day) + (t.second << 8)) & 0xFFFF
    high = ((t.hour << 8 | t.minute) + t.year) & 0xFFFF
    return (high << 16 | low) or 1


SETUP_CD_SIGNATURE = 0x4B554943  # reserved for the Setup CD's boot image (scripts/build_cd.py, lead decision O4)


def disk_signature(epoch):
    """fx-sshchk lead decision 5: the MBR disk signature (offset 0x1B8) of
    this build's image. Windows gives every disk its own signature when it
    initializes it (Disk Management, Setup: a random 32-bit value; Microsoft
    Learn, "Master Boot Record": the disk signature identifies the disk to the
    operating system); the image is reproducible, so the value comes from the
    build clock (build-clock.json utc_epoch, the volume serial's input):
    every build its own signature, the same build the same one. Never 0 and
    never the Setup CD's reserved value (the CD probe, src/kernel/fs/cdview.c,
    qualifies a medium by it). Setup CD installs keep libdisk's random one
    (sdk/libdisk/disk.c disk_plan_whole); installed disks are never changed."""
    import hashlib
    digest = hashlib.sha256(b"CiukiOS disk signature\0" + str(int(epoch)).encode()).digest()
    value = int.from_bytes(digest[:4], "little")
    while value in (0, SETUP_CD_SIGNATURE):
        value = (value + 1) & 0xFFFFFFFF
    return value


def volume_identity(volume):
    """ciuki_provision_volume_id (sdk/private/provision.h): partition LBA << 32 | FAT32 BPB serial."""
    with Path(volume).open("rb") as stream:
        boot = stream.read(SECTOR)
    require(len(boot) == SECTOR and boot[82:90] == b"FAT32   ", "FAT32 boot sector for the volume identity")
    serial = struct.unpack_from("<I", boot, 67)[0]
    require(serial != 0, "FAT32 volume serial")
    return PART_LBA << 32 | serial


def bootstrap_state(origin, volume_id, seed_digest):
    """CIUKIBST version 1, 160 bytes, state UNPROVISIONED, state_generation 1."""
    require(origin in (1, 2, 3) and volume_id and len(seed_digest) == 32 and any(seed_digest), "bootstrap.state inputs")
    data = bytearray(160)
    data[0:8] = b"CIUKIBST"
    struct.pack_into("<IIIIQ", data, 8, 1, 160, 1, origin, volume_id)
    data[32:64] = seed_digest
    struct.pack_into("<IIQ", data, 104, 1001, 0, 1)
    data[120:152] = hashlib.sha256(bytes(data)).digest()
    return bytes(data)


def ready_provisioning(directory, volume):
    """(sources, directories, metadata) of the ready seed for this formatted volume."""
    directory.mkdir(parents=True, exist_ok=True)
    seed = ready_seed()
    identity = volume_identity(volume)
    state = bootstrap_state(1, identity, hashlib.sha256(seed).digest())
    (directory / "provision.seed").write_bytes(seed)
    (directory / "bootstrap.state").write_bytes(state)
    metadata = {"kind": "ready", "origin": 1, "auto_logon_uid": 1000,
                "records": [{"uid": uid, "name": name, "flags": flags, "groups": groups} for uid, flags, groups, name in READY_RECORDS],
                "volume_id": f"0x{identity:016x}", "seed": PROVISION_SEED, "state": PROVISION_STATE,
                "seed_sha256": hashlib.sha256(seed).hexdigest(), "state_sha256": hashlib.sha256(state).hexdigest(),
                "setup_media": "excluded (scripts/build_cd.py); Setup stages its own origin-2 seed"}
    return ({PROVISION_SEED: directory / "provision.seed", PROVISION_STATE: directory / "bootstrap.state"},
            set(PROVISION_DIRECTORIES), metadata)


# ---- sec-user-02: no shipped executable in shared /Documents (contract 8.3, A1-5) ----
EXECUTABLE_SUFFIXES = (".exe", ".com", ".dll", ".bat", ".cmd", ".pif", ".scr", ".sys", ".drv", ".ocx", ".cpl",
                       ".vbs", ".vbe", ".js", ".jse", ".wsf", ".wsh", ".ps1", ".sh", ".msi", ".lua", ".ciuki")


def shared_executable(name, source):
    """Why a payload under /Documents would be executable, or None. Content
    decides as well as the name: PE/MZ, ELF, CiukiOS shell scripts and '#!'
    scripts without a suffix are all refused."""
    if name.casefold().endswith(EXECUTABLE_SUFFIXES):
        return "executable suffix"
    with Path(source).open("rb") as stream:
        head = stream.read(4)
    if head[:2] in (b"MZ", b"ZM"):
        return "MZ/PE image"
    if head == b"\x7fELF":
        return "ELF image"
    if head[:2] == b"#!":
        return "script"
    return None


def refuse_shared_executables(sources):
    """Static payload-map check: shared /Documents carries data only; bundled
    executables live in the protected /Programs/Installers store."""
    found = [f"{name} ({reason})" for name, source in sorted(sources.items())
             if name.casefold().startswith("/documents/") and (reason := shared_executable(name, source))]
    require(not found, "executable payload under shared /Documents: " + ", ".join(found))


def l10n_payloads(out):
    """fx-l10n: /System/Locale/<lang>/LC_MESSAGES/<domain>.mo, compiled from
    the checked catalogs (scripts/l10n.py; a missing or broken translation
    stops the build). Deterministic; inside the SFC identity (SFC_INCLUDE)."""
    spec = importlib.util.spec_from_file_location("image_l10n", ROOT / "scripts/l10n.py")
    l10n = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(l10n)
    try:
        sources, directories = l10n.image_payloads(Path(out), ROOT)
    except l10n.L10nError as error:
        raise SystemExit(f"message catalogs: {error}")
    record = json.loads((Path(out) / "manifest.json").read_text())
    return sources, directories, record


def private_module():
    spec = importlib.util.spec_from_file_location("image_private_payloads", ROOT / "scripts/private_payloads.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def add_private_payloads(sources, directories, metadata, stage):
    """fx-privpayload: the owner-local payloads of legacy/local/payloads (or
    $CIUKI_PRIVATE_PAYLOADS; 'none' disables), validated against this build's
    payload map. Shortcuts are generated under the stage. Returns the
    case-folded private image paths; empty (and nothing changed) without a
    manifest."""
    config = json.loads((ROOT / "config/cd-components.json").read_text())
    return private_module().install(sources, directories, metadata, Path(stage) / "private-payloads", config=config)


def build(kernel, out, boot_cfg):
    out.parent.mkdir(parents=True, exist_ok=True)
    # fx-12: debug-stripped copies of the native ELF payloads live here, beside
    # the output (large files stay out of /tmp), for the whole build.
    with tempfile.TemporaryDirectory(prefix=".image-strip-", dir=out.parent) as stage:
        build_with_stage(kernel, out, boot_cfg, Path(stage))


def build_with_stage(kernel, out, boot_cfg, stage):
    for tool in ("nasm", "mkfs.fat", "mmd", "mdir", "mcopy", "mattrib", "fsck.fat", "llvm-objcopy"):
        if not shutil.which(tool):
            raise SystemExit(f"missing host tool: {tool}")
    if not kernel.is_file():
        raise SystemExit(f"kernel not found: {kernel}")
    # Refuse a kernel compiled with another version before the long steps; the
    # record is absent only for kernels built before the version existed.
    build_clock = json.loads((kernel.parent / "build-clock.json").read_text())
    os.environ["SOURCE_DATE_EPOCH"] = str(build_clock["utc_epoch"])
    built = build_clock.get("version")
    wanted = read_version()["version"]
    require(built in (None, wanted),
            f"kernel built as '{built}', config/version.json says '{wanted}'; run make kernel")
    options = boot_cfg.read_bytes() if boot_cfg else DEFAULT_CONFIG
    if len(options) > 127 or b"\0" in options or any(c > 127 for c in options):
        raise SystemExit("BOOT.CFG must be <=127 ASCII bytes without NUL")
    sources, directories, metadata = application_payloads(stage)
    builtin_sources, builtin_directories, metadata["win32"] = win32_payloads()
    sources.update(builtin_sources)
    directories.update(builtin_directories)
    firmware_sources, firmware_directories, metadata["firmware"] = firmware_payloads(stage=out.parent / "firmware")
    sources.update(firmware_sources)
    directories.update(firmware_directories)
    bank_sources,metadata["soundfonts"]=soundfont_payloads()
    sources.update(bank_sources)
    directories.add("/system/SoundFonts")   # fx-midisf: the bundled banks' folder must exist before mcopy
    locale_sources, locale_directories, metadata["locale"] = l10n_payloads(stage / "locale")
    sources.update(locale_sources)
    directories.update(locale_directories)
    registry_sources, registry_directories = registry_payloads(out.parent / "registry")
    sources.update(registry_sources)
    directories.update(registry_directories)
    dos_sources, dos_directories, dos_metadata, free = dos_payloads(out)
    sources.update(dos_sources); directories.update(dos_directories); metadata.update(dos_metadata)
    area_sources, area_directories = area_selftest_payloads(out.parent / "areatest")   # fx-area-selftest
    sources.update(area_sources); directories.update(area_directories)
    # fx-privpayload: owner-local private payloads (docs/design/private-payloads.md).
    # Without a manifest nothing changes; with one, every record is marked private.
    private_paths = add_private_payloads(sources, directories, metadata, stage)
    # Only the builder map confers ownership. Keep fresh shell links in place.
    spec = importlib.util.spec_from_file_location("image_shell_links", ROOT / "scripts/shell_links.py")
    shell_links = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(shell_links)
    shell_links.stage(sources, directories, stage / "shell-links",
                      selected=[p for p in sources if p.casefold() not in private_paths])
    # Any other native ELF the builder staged (the Win32 and DOS stores hold PE
    # files and data, which stay untouched); application_payloads did its own.
    metadata["native_elf"] += strip_payloads(sources, stage)
    if private_paths:
        private_module().mark(metadata["native_elf"], private_paths)
    out.parent.mkdir(parents=True, exist_ok=True)
    # Large scratch files stay on disk beside the output, never in /tmp.
    with tempfile.TemporaryDirectory(prefix=".image-", dir=out.parent) as directory:
        scratch = Path(directory)
        mbr_path = scratch / "mbr.bin"
        loader_path = scratch / "ciukldr.bin"
        volume = scratch / "system.fat"
        cfg = scratch / "BOOT.CFG"
        cfg.write_bytes(options)
        # fx-6: the disk carries the kernel without DWARF (build/f0/VMM.ELF
        # stays complete for addr2line); the loader reads the whole file.
        installed_kernel = strip_kernel(kernel, scratch / "VMM.ELF")
        kernel_size, kernel_limit = check_kernel_budget(installed_kernel)
        installed_record = {"installed_kernel_sha256": sha256(installed_kernel), "installed_kernel_bytes": kernel_size,
                            "kernel_limit": kernel_limit}
        print(f"kernel: full {kernel.stat().st_size} bytes, installed {kernel_size} bytes "
              f"({kernel_size * 100 // kernel_limit} % of the {kernel_limit}-byte loader limit)")
        run("nasm", "-f", "bin", ROOT / "src/boot/mbr.asm", "-o", mbr_path)
        # The menu title carries the version; tests assemble the loader
        # without the define and get 'unknown'.
        run("nasm", "-f", "bin", f"-dCIUKI_VERSION='{read_version()['display']}'",
            ROOT / "src/boot/ciukldr.asm", "-o", loader_path)
        loader = prepare_loader(loader_path.read_bytes())
        loader_path.write_bytes(loader)
        sources.update({"/system/boot/MBR.BIN": mbr_path,"/system/boot/CIUKILDR.BIN":loader_path})
        directories.add("/system/boot")
        mbr = bytearray(mbr_path.read_bytes())
        require(len(mbr) == 512 and mbr[510:] == b"\x55\xaa", "MBR signature")
        struct.pack_into("<I", mbr, 440, disk_signature(build_clock["utc_epoch"]))  # fx-sshchk: per-build disk signature
        # CHS values are conventional saturated markers; boot uses LBA.
        struct.pack_into("<B3sB3sII", mbr, 446, 0x80, b"\x20\x21\0", 0x0C,
                         b"\xfe\xff\xff", PART_LBA,
                         IMAGE_BYTES // SECTOR - PART_LBA)
        partition_bytes = IMAGE_BYTES - PART_LBA * SECTOR
        with volume.open("wb") as stream:
            stream.truncate(partition_bytes)
        # fx-sshchk: --invariant keeps the format reproducible; -i after it
        # (mkfs.fat takes the later option) names the build's own serial.
        run("mkfs.fat", "--invariant", "-i", f"{format_serial(build_clock['utc_epoch']):08x}", "-a", "-F", "32", "-S", "512", "-s", "8",
            "-f", "2", "-R", str(FAT_RESERVED), "-b", "6", "-h", str(PART_LBA),
            "-n", "CIUKIOS", volume)
        initialize_blackbox(volume)
        initialize_bootstat(volume)
        initialize_attempt_store(volume)
        # sec-user-02: the ready seed bound to this formatted volume's identity.
        provision_sources, provision_directories, metadata["provisioning"] = ready_provisioning(scratch / "provision", volume)
        sources.update(provision_sources)
        directories.update(provision_directories)
        refuse_shared_executables(sources)
        sources.update({"/system/VMM.ELF": installed_kernel, "/system/BOOT.CFG": cfg})
        # fx-kmod KM15: the kernel modules and the manifest record that describes them.
        module_sources, module_directories, metadata["modules"] = module_payloads(kernel)
        sources.update(module_sources)
        directories.update(module_directories)
        # Stage final installed bytes after stripping and provisioning. SFC,
        # BUILD and SETUP describe this map later; including them here would
        # create a digest cycle. The active bridge remains on layout zero.
        layout_spec = importlib.util.spec_from_file_location("image_native_payloads", ROOT / "scripts/native_layout_payloads.py")
        layout_payloads = importlib.util.module_from_spec(layout_spec); layout_spec.loader.exec_module(layout_payloads)
        bundled = []
        for name, source in sources.items():
            if name.casefold().startswith("/programs/") and name.casefold() not in private_paths and is_native_elf(source):
                bundled.append("/Programs/" + name.split("/")[2])
        metadata["native_layout"] = layout_payloads.stage(sources, stage / "native-layout", bundled=bundled, exclude=private_paths)
        directories.update(("/System", "/System/Assets", "/System/Assets/native-layout"))
        stage_sfc(scratch / "sfc", sources, exclude=private_paths)
        # /System/BUILD.TXT: provenance quoted by the Hardware Report. It
        # carries no image hash (an image cannot contain its own SHA-256).
        revision, source_dirty = git_identity()
        identity_spec = importlib.util.spec_from_file_location("build_identity", ROOT / "scripts/build_identity.py")
        identity_module = importlib.util.module_from_spec(identity_spec)
        identity_spec.loader.exec_module(identity_module)
        identity_module.stage_identity(kernel, scratch / "identity", sources, metadata,
                       revision, source_dirty, wanted, installed_kernel=installed_kernel, exclude=private_paths)
        component_spec = importlib.util.spec_from_file_location("image_setup_components", ROOT / "scripts/setup_components.py")
        optional_components = importlib.util.module_from_spec(component_spec)
        component_spec.loader.exec_module(optional_components)
        optional_components.stage(json.loads((ROOT / "config/cd-components.json").read_text()), sources, scratch / "components",
                                  optional_records=soundfont_optional_records())
        payloads = payload_records(sources)
        if private_paths:
            private_module().mark(payloads, private_paths)
        # f3-06: owner-local game files never enter the canonical image; only
        # files pinned in the vendored shareware packages may equal one.
        dos_spec = importlib.util.spec_from_file_location("build_dos_image", ROOT / "scripts/build_dos_image.py")
        dos_build = importlib.util.module_from_spec(dos_spec)
        dos_spec.loader.exec_module(dos_build)
        dos_build.refuse_local_payloads({p["path"]: p["sha256"] for p in payloads}, free=free)
        # fx-layout R3-1/R3-4/R3-8: config/native-layout-image.json selects the
        # layout of new images. Every record above keeps its logical name;
        # layout 1 only places the bytes under /CiukiOS and writes the sealed
        # baseline marker the kernel selects the layout by.
        layout_image_spec = importlib.util.spec_from_file_location("image_native_layout", ROOT / "scripts/native_layout_image.py")
        layout_image = importlib.util.module_from_spec(layout_image_spec); layout_image_spec.loader.exec_module(layout_image)
        disk_directories, disk_payloads, placed = directories, payloads, None
        if layout_image.config_layout() == 1:
            _, disk_directories, marker, layout_report = layout_image.plan(
                sources, directories, bundled=bundled, is_native=is_native_elf)
            placed = layout_report.pop("placed")
            marker_path = scratch / "NATIVE.LAY"
            marker_path.write_bytes(marker)
            disk_payloads = [dict(p, path=placed[p["path"]]) for p in payloads]
            metadata["native_layout"].update(layout_report, marker_sha256=sha256(marker_path),
                                             placement={k: v for k, v in sorted(placed.items()) if k.casefold() != v.casefold()})
        populate_payloads(volume, sources, disk_directories, placed)
        if placed is not None:
            run("mcopy", "-i", volume, marker_path, "::" + layout_image.MARKER)
            run("mattrib", "-i", volume, "+h", "+s", "::" + layout_image.ANCHOR)
        # mtools updates the primary allocation hint but not its backup.
        with volume.open("r+b") as stream:
            stream.seek(SECTOR)
            fsinfo = stream.read(SECTOR)
            stream.seek(7 * SECTOR)
            stream.write(fsinfo)
        # Copy allocated extents, retaining sparsity of the FAT volume.
        candidate = scratch / "ciukios.img"
        with candidate.open("wb") as dest, volume.open("rb") as source:
            dest.truncate(IMAGE_BYTES)
            dest.write(mbr)
            dest.write(loader)
            cursor = 0
            while cursor < partition_bytes:
                try:
                    data = os.lseek(source.fileno(), cursor, os.SEEK_DATA)
                except OSError as exc:
                    if exc.errno == errno.ENXIO:  # ENXIO: no further allocated extent.
                        break
                    raise
                hole = min(os.lseek(source.fileno(), data, os.SEEK_HOLE), partition_bytes)
                source.seek(data)
                dest.seek(PART_LBA * SECTOR + data)
                while data < hole:
                    block = source.read(min(1024 * 1024, hole - data))
                    if not block:
                        raise RuntimeError("short volume read")
                    dest.write(block)
                    data += len(block)
                cursor = hole
        check_image(candidate, volume)
        check_payloads(candidate, disk_payloads, disk_directories)
        check_modules_image(candidate, installed_kernel, disk_payloads, placed)
        verify_unified_payloads(candidate, metadata["dos"], placed)
        os.replace(candidate, out)
        # The symbol map reads staged sources (SFC.LST and other scratch files of this
        # directory), so it is written before the scratch directory goes away.
        write_symbol_map(out, sources, kernel, sha256(out))
    # f9-01: the loader of this build beside the image; the Setup CD boot
    # image carries the same bytes (scripts/build_cd.py checks all three).
    (out.parent / "ciukldr.bin").write_bytes(loader)
    image_sha = sha256(out)
    write_manifest(out, kernel, image_sha, payloads, metadata, directories=directories, boot_cfg=options,
                   **installed_record)
    (out.parent/"dos-conformance.json").unlink(missing_ok=True)
    print(f"SHA256 {image_sha}  {out}")


def write_symbol_map(image, sources, kernel, image_sha):
    """fx-gamesquit round 3 (lead decision 1): symbol-map.json.gz beside the
    image, never inside it: every built-in PE and native program of `sources`
    and the complete kernel, keyed by the installed identity (the SHA-256 of
    /System/SFC.LST, the deploy's log folder name). scripts/symbol_map.py
    describes the format and resolves profile records with it."""
    spec = importlib.util.spec_from_file_location("image_symbol_map", ROOT / "scripts/symbol_map.py")
    symbols = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(symbols)
    sfc = next((Path(v) for k, v in sources.items() if k.casefold() == "/system/sfc.lst"), None)
    require(sfc is not None, "symbol map: the image has no /System/SFC.LST")
    mapping = symbols.build_map(sources, kernel, sha256(sfc), image_sha)
    target = symbols.write_map(Path(image).parent / symbols.NAME, mapping)
    counts = {}
    for module in mapping["modules"]:
        counts[module["symbols_from"]] = counts.get(module["symbols_from"], 0) + 1
    print(f"symbol map: {target} identity={mapping['identity'][:16]} modules={len(mapping['modules'])} "
          + " ".join(f"{k}={v}" for k, v in sorted(counts.items())))


def repository_path(path):
    """ROOT-relative POSIX path for a file under the checkout (build-manifest.json
    records carry no build-host directory, fx-relaudit round 2); a path outside
    the checkout (a host-test fixture) is kept as given."""
    # Lexical first: a worktree may link build/ subfolders into another
    # checkout, where resolve() would leave ROOT.
    for candidate in (Path(os.path.normpath(os.path.abspath(path))), Path(path).resolve()):
        if candidate.is_relative_to(ROOT):
            return candidate.relative_to(ROOT).as_posix()
    return str(path)


def git_identity():
    """Commit and dirty state of the sources that produce the image."""
    from build_source_identity import rebuild_identity
    restored = rebuild_identity()
    if restored is not None:
        return restored[0], False
    try:
        rev = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"],
                             capture_output=True, text=True, check=True).stdout.strip()
        dirty = subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=all",
                                "--", "src", "scripts", "sdk", "apps", "config", "tests", "Makefile"],
                               capture_output=True, text=True, check=True).stdout.strip()
        return rev, bool(dirty)
    except (subprocess.CalledProcessError, FileNotFoundError):
        return "unknown", "unknown"


def write_manifest(image, kernel, image_sha, payloads, metadata, *, directories=(), boot_cfg=DEFAULT_CONFIG,
                   installed_kernel_sha256=None, installed_kernel_bytes=None, kernel_limit=None):
    """build-manifest.json beside the image: read by scripts/test/run.py.

    `kernel` is the complete build/f0/VMM.ELF (DWARF included); the installed
    /system/VMM.ELF is its --strip-debug copy, described by the installed_*
    arguments (default: the complete kernel is the installed one)."""
    rev, dirty = git_identity()
    clock_record = json.loads((kernel.parent / "build-clock.json").read_text())
    full_sha = sha256(kernel)
    require(clock_record["kernel_sha256"] == full_sha, "kernel build-clock hash")
    if installed_kernel_sha256 is None:
        installed_kernel_sha256, installed_kernel_bytes = full_sha, kernel.stat().st_size
    if kernel_limit is None:
        kernel_limit = loader_kernel_limit()
    for record in payloads:
        if record["path"].casefold() == "/system/vmm.elf":
            require(record["sha256"] == installed_kernel_sha256 and record["size"] == installed_kernel_bytes,
                    "installed kernel differs from its payload record")
    manifest = {
        "schema_version": 1,
        # The version the kernel was compiled with (build() has checked it
        # against config/version.json).
        "version": clock_record.get("version", read_version()["version"]),
        "version_full": clock_record.get("version_full", "unknown"),
        "version_display": clock_record.get("version_display", read_version()["display"]),
        "build_number": clock_record.get("build_number", 0),
        "git_revision": rev,
        "git_dirty": dirty,
        "image": image.name,
        "image_sha256": image_sha,
        "blackbox": {"descriptor_sector": BLACKBOX_DESCRIPTOR, "first_sector": BLACKBOX_FIRST, "sectors": BLACKBOX_SECTORS, "reserved_sectors": FAT_RESERVED},
        # kernel / kernel_full_*: the complete ELF (addr2line, build-clock.json).
        # kernel_sha256 / kernel_installed_bytes: /system/VMM.ELF on the disk
        # (debug sections removed), the file BUILD.TXT and the CD quote.
        "kernel": repository_path(kernel),
        "kernel_sha256": installed_kernel_sha256,
        "kernel_installed_bytes": installed_kernel_bytes,
        "kernel_full_sha256": full_sha,
        "kernel_full_bytes": kernel.stat().st_size,
        "kernel_loader_limit": kernel_limit,
        "build_epoch": clock_record["utc_epoch"],
        "payloads": payloads,
        "directories": [{"path": p, "attributes": 16} for p in sorted(directories)],
        "boot_cfg_template": boot_cfg.decode("ascii"),
        "boot_cfg_sha256": hashlib.sha256(boot_cfg).hexdigest(),
        **metadata,
    }
    (image.parent / "build-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel", type=Path, required=True)
    parser.add_argument("--out", type=Path, default=ROOT / "build/f0/ciukios.img")
    parser.add_argument("--boot-cfg", type=Path)
    # Owner request 2026-11-10: a clean trial image with a 1 GiB system volume
    # (the 512 MiB one could not stage updates once games were installed).
    # The canonical image stays 512 MiB; only an explicit hardware image grows.
    parser.add_argument("--image-mib", type=int, default=512,
                        help="disk image size in MiB (FAT32 system volume = image minus the first 1 MiB)")
    args = parser.parse_args()
    if args.image_mib < 512 or args.image_mib > 4096:
        raise SystemExit("build_image: --image-mib is 512..4096")
    global IMAGE_BYTES
    IMAGE_BYTES = args.image_mib * 1024 * 1024
    build(args.kernel.resolve(), args.out.resolve(),
          args.boot_cfg.resolve() if args.boot_cfg else None)


if __name__ == "__main__":
    main()

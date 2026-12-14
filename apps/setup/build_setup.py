#!/usr/bin/env python3
"""Build /Programs/setup against production libdeskui, libsetup and libdisk.
Never links the host-only fake transaction backend; no image is built here."""
# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/apps/setup"
SDK = ROOT / "build/tools/ciuki-sdk"
SOURCES = tuple(f"apps/setup/{name}.c" for name in
                ("setup", "setup_info", "app", "pages", "hw", "catalog", "text", "view", "inf", "rescue", "native", "media", "report_link",
                 "accounts")) + (
                    "apps/desktop/settings.c", "apps/desktop/sounds.c",
                    # sec-user-02: account seed/state/store codecs shared with the ACCOUNT service
                    "apps/accounts/crypto.c", "apps/accounts/codec.c", "apps/accounts/bootstrap.c", "apps/accounts/persist.c",
                    "apps/accounts/storage_posix.c", "src/kernel/lib/sha256.c",
                    # fx-bc-st2: System Recovery (offline transaction, set file, Registry Checker import)
                    "apps/setup/recovery.c", "apps/sysrecovery/recovery_offline.c", "apps/sysrecovery/recovery_set.c", "apps/sysrecovery/recovery_store.c",
                    "apps/sysrecovery/regcheck.c",
                    # fx-testerlogs: Collect logs for CiukiOS from the installed disk (the desktop's collection code)
                    "apps/hwreport/bundle.c", "apps/hwreport/scrub.c", "apps/hwreport/archive.c",
                    "apps/hwreport/upload.c", "apps/hwreport/upload_native.c",
                    "sdk/netsurf/port/tls.c", "sdk/netsurf/port/http.c")
HEADERS = ("apps/setup/setup.h", "apps/setup/setup_info.h", "apps/setup/native.h", "apps/setup/report_link.h", "apps/hwreport/textframe.h",
           "sdk/libsetup/include/setup_txn.h", "sdk/libsetup/include/setup_inf.h",
           "sdk/private/provision.h", "apps/accounts/accounts.h", "apps/accounts/adapter.h", "apps/accounts/wire.h",
           "apps/accounts/production.h", "src/kernel/include/ciuki/sha256.h",
           "src/kernel/include/ciuki/tzdefault.h", "src/kernel/include/ciuki/tzdata.h",
           "apps/sysrecovery/recovery_set.h", "apps/sysrecovery/recovery.h", "sdk/private/registry_protocol.h",  # fx-bc-st2
           "apps/hwreport/bundle.h", "apps/hwreport/report.h", "apps/netshare/share.h", "third_party/stb/stb_image_write.h",  # fx-testerlogs
           "src/kernel/include/ciuki/bootstat.h", "src/kernel/include/ciuki/blackbox.h",  # fx-testerlogs round 2: raw records in Rescue
           "apps/hwreport/log_schema.inc", "apps/hwreport/upload.h", "apps/hwreport/l10n.h",
           "sdk/netsurf/port/tls.h", "sdk/netsurf/port/http.h", "sdk/netsurf/port/l10n.h",
           "sdk/netsurf/port/trust_store.h", "sdk/netsurf/port/client_identity.h",
           "sdk/netsurf/build.py", "sdk/netsurf/anchors.c", "third_party/cacert/CACERT.PEM",
           "apps/desktop/build_desktop.py", "sdk/libzip/zlib.h", "sdk/libzip/zconf.h") + tuple(
               str(p.relative_to(ROOT)) for p in sorted((ROOT / "third_party/bearssl").rglob("*")) if p.is_file())
LIBRARIES = (ROOT / "build/apps/desktop/libdeskui.a", SDK / "sysroot/lib/libsetup.a", SDK / "sysroot/lib/libdisk.a", SDK / "sysroot/lib/libreg.a", SDK / "sysroot/lib/libzip.a")
CFLAGS = ["-O2", "-Wall", "-Wextra", "-Werror"]


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def inputs():
    return {"sources": {name: digest(ROOT / name) for name in (*SOURCES, *HEADERS, "apps/setup/build_setup.py", "scripts/ciuki_version.py", "config/version.json")},
            "sdk_manifest_sha256": digest(SDK / "manifest.json"),
            "libraries": {str(p.relative_to(ROOT)): digest(p) for p in LIBRARIES}}


def build(validate_sdk=True):
    """Returns (ELF path, manifest record). validate_sdk=False only for
    evidence builds against an SDK built from other sources (recorded)."""
    lua = module("setup_sdk", ROOT / "apps/lua/build_lua.py")
    if validate_sdk:
        lua.validate_sdk()
    for library in LIBRARIES:
        if not library.is_file():
            raise RuntimeError(f"Setup requires the production library {library.relative_to(ROOT)}; build its owner first (never substitute sdk/libsetup/fake)")
    expected = {**inputs(), "sdk_validated": validate_sdk}
    manifest_path = OUT / "manifest.json"
    elf = OUT / "setup"
    try:
        record = json.loads(manifest_path.read_text())
        if record["inputs"] == expected and digest(elf) == record["sha256"]:
            return elf, record
    except (OSError, ValueError, KeyError):
        pass
    OUT.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, TMPDIR=str(OUT))
    version = module("setup_version", ROOT / "scripts/ciuki_version.py").load()
    desktop = module("setup_tls_recipe", ROOT / "apps/desktop/build_desktop.py")
    tls_flags, tls_libs = desktop.mail_tls(ROOT / "build/apps/desktop/temp/mail-tls")
    command = [str(SDK / "bin/ciuki-cc"), *CFLAGS, *tls_flags, "-I", str(ROOT / "sdk/libzip"),
               '-DCIUKI_HUMAN_NAME="' + version["human_name"] + '"', "-ffunction-sections", "-fdata-sections",
               "-I", str(ROOT / "apps/setup"), "-I", str(ROOT / "sdk/libsetup/include"),
               # sec-user-02: the kernel's ciuki/sha256.h for the shared account codecs (SDK headers win).
               "-idirafter" + str(ROOT / "src/kernel/include"),
               *(str(ROOT / name) for name in SOURCES), "-Wl,--gc-sections",
               # G5: libdeskui widgets reference the system clipboard weakly; -u pulls
               # clipboard.o out of the archive (no weak undefined symbol, check_sdk).
               "-Wl,-u,du_system_clipboard_text_set", "-Wl,-u,du_system_clipboard_text_get",
               *(str(p) for p in LIBRARIES), *tls_libs, "-o", str(elf)]
    subprocess.run(["nice", "-n", "19", *command], check=True, cwd=ROOT, env=env)
    record = {"schema_version": 1, "program": "/Programs/setup", "kind": "libdeskui Setup wizard (f9-03)",
              "inputs": expected, "command": command, "elf": lua.checker().inspect(elf),
              "sha256": digest(elf), "size": elf.stat().st_size, "guest_qualification": "not_run"}
    manifest_path.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
    return elf, record


if __name__ == "__main__":
    path, result = build(validate_sdk="--unvalidated-sdk" not in sys.argv[1:])
    print(f"[setup] {path.relative_to(ROOT)} {result['sha256']}")

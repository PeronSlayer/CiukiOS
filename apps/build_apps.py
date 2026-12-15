#!/usr/bin/env python3
"""Canonical SDK application inventory; each producer uses the same ELF checker."""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]

def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

def validate_payloads():
    desktop = load("apps_desktop", ROOT / "apps/desktop/build_desktop.py").validate_payloads()
    tcc = load("apps_tcc", ROOT / "apps/tcc/build_tcc.py").validate_payloads()
    lua = load("apps_lua", ROOT / "apps/lua/build_lua.py")
    sdk = lua.validate_sdk()
    checker = lua.checker()
    files = {"/System/Win32/shell-launch": {"source": "build/apps/desktop/shell-launch",
             "sha256": desktop["files"]["shell-launch"], "elf": desktop["elf"]["shell-launch"]}}
    for name in ("desktop", "dosbox", "files", "tasks", "ciuknote", "ciukide", "paint", "terminal", "hwreport", "resmeter", "schedtask", "sysinfo", "sysmon", "netshare"):
        files["/Programs/" + name] = {"source": "build/apps/desktop/" + name,
                               "sha256": desktop["files"][name], "elf": desktop["elf"][name]}
    for name in ("demo", "gfxdemo", "sectest"):
        files["/System/tests/" + name] = {"source": "build/apps/desktop/" + name,
            "sha256": desktop["files"][name], "elf": desktop["elf"][name]}
    source = "build/tools/ciuki-sdk/tests/libc_smoke.elf"
    path = ROOT / source
    files["/System/tests/libc_smoke"] = {"source": source,
        "sha256": hashlib.sha256(path.read_bytes()).hexdigest(), "elf": checker.inspect(path)}
    for name, source in (("lua", "build/apps/lua/lua"),):
        path = ROOT / source
        files["/Programs/" + name] = {"source": source, "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                               "elf": checker.inspect(path)}
    files["/Programs/tcc"] = {"source": "build/apps/tcc/tcc", "sha256": tcc["files"]["tcc"], "elf": tcc["elf"]}
    server = load("apps_w32srv", ROOT / "apps/w32srv/build_w32srv.py").validate_payloads()
    files["/System/Win32/w32srv"] = {"source": "build/apps/w32srv/w32srv", "sha256": server["files"]["w32srv"], "elf": server["elf"]}
    browser=load("apps_netsurf",ROOT / "sdk/netsurf/build.py").validate_payloads()
    files["/Programs/netsurf"]={"source":"build/external/netsurf-target/stage/Programs/netsurf",
                              "sha256":browser["files"]["Programs/netsurf"],"elf":browser["elf"]}
    accounts = load("apps_accounts", ROOT / "apps/accounts/build_accounts.py").validate_payloads()
    files[accounts["image_path"]] = {"source": "build/apps/accounts/accounts", "sha256": accounts["files"]["accounts"], "elf": accounts["elf"]}
    # sec-k06: sealed SYSTEM broker is an independent service image.
    registry = load("apps_registry", ROOT / "apps/registry/build_registry.py").validate_payloads()
    files[registry["image_path"]] = {"source": "build/apps/registry/registry", "sha256": registry["files"]["registry"], "elf": registry["elf"]}
    # end sec-k06
    # fx-pointprint continuation 17: the sealed Point and Print installer broker (role CIUKI_SECURITY_ROLE_PRINT).
    printbroker = load("apps_printbroker", ROOT / "apps/printbroker/build_printbroker.py").validate_payloads()
    files[printbroker["image_path"]] = {"source": "build/apps/printbroker/printbroker", "sha256": printbroker["files"]["printbroker"], "elf": printbroker["elf"]}
    # sec-user-03: sealed LOGON and LOGON_UI service images.
    logon = load("apps_logon", ROOT / "apps/logon/build_logon.py").validate_payloads()
    for name, path in logon["image_paths"].items():
        files[path] = {"source": "build/apps/logon/" + name, "sha256": logon["files"][name], "elf": logon["elf"][name]}
    # end sec-user-03
    # fx-ota ssh: the SSH service (Dropbear), scp and the remote shell.
    sshd = load("apps_sshd", ROOT / "apps/sshd/build_sshd.py").validate_payloads()
    for name, path in sshd["image_paths"].items():
        files[path] = {"source": "build/apps/sshd/" + name, "sha256": sshd["files"][name], "elf": sshd["elf"][name]}
    result = {"schema_version": 1, "sdk_manifest_sha256": hashlib.sha256((ROOT / "build/tools/ciuki-sdk/manifest.json").read_bytes()).hexdigest(),
              "applications": files, "newlib": sdk["newlib"], "guest_qualification": "not_run"}
    return result

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--jobs", "-j", type=int, default=2, choices=(1, 2))
    parser.add_argument("--source-archive", type=Path, default=ROOT / "build/downloads/newlib/lua-5.4.8.tar.gz")
    parser.add_argument("--tests-archive", type=Path, default=ROOT / "build/downloads/newlib/lua-5.4.8-tests.tar.gz")
    args = parser.parse_args()
    # fx-gamesquit round 3: every lld-link of this build also writes its
    # linker map beside its output (<output stem>.map). lld-link prepends the
    # LINK environment variable to its command line, as MSVC link.exe does, so
    # a recipe's own /map:<file> (opengl32.py reads it) still wins. The image
    # build's symbol map (scripts/symbol_map.py) takes the built-in PEs'
    # symbols from these maps; the PE bytes do not change (a side file).
    if "/map" not in os.environ.get("LINK", "").split():
        os.environ["LINK"] = ("/map " + os.environ.get("LINK", "")).strip()
    subprocess.run([sys.executable, "-B", str(ROOT / "apps/lua/build_lua.py"), "--jobs", str(args.jobs),
                    "--source-archive", str(args.source_archive), "--tests-archive", str(args.tests_archive)], check=True)
    load("apps_desktop_build", ROOT / "apps/desktop/build_desktop.py").build()
    load("apps_tcc_build", ROOT / "apps/tcc/build_tcc.py").build()
    load("win32_builtins", ROOT / "scripts/win32/builtins.py").build()
    # fx-voodoo12 round 4: the Voodoo Graphics/Voodoo2 GL modules and Glide
    # DLLs (build/apps/win32/voodoo, cached on their inputs; not builtins).
    load("win32_voodoo", ROOT / "scripts/win32/voodoo.py").build()
    # fx-gpuhist round 18: the Gallium family modules (softpipe, svga, i915, nv30) and the Riva 128
    # module opengl32 loads by name (build/apps/win32/glmodules, cached on their inputs).
    load("win32_glmodules", ROOT / "scripts/win32/glmodules.py").build()
    load("apps_w32srv_build", ROOT / "apps/w32srv/build_w32srv.py").build()
    load("apps_netsurf_build", ROOT / "sdk/netsurf/build.py").build()
    load("apps_accounts_build", ROOT / "apps/accounts/build_accounts.py").build()
    # sec-k06
    load("apps_registry_build", ROOT / "apps/registry/build_registry.py").build()
    # end sec-k06
    load("apps_printbroker_build", ROOT / "apps/printbroker/build_printbroker.py").build()   # fx-pointprint continuation 17
    load("apps_logon_build", ROOT / "apps/logon/build_logon.py").build()   # sec-user-03 (after the desktop: libdeskui)
    load("apps_sshd_build", ROOT / "apps/sshd/build_sshd.py").build()   # fx-ota ssh
    (ROOT / "build/apps/manifest.json").write_text(json.dumps(validate_payloads(), indent=2, sort_keys=True) + "\n")

if __name__ == "__main__":
    main()

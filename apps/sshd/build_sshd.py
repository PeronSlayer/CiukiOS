#!/usr/bin/env python3
"""fx-ota ssh: the CiukiOS SSH service (Dropbear 2026.94 ported to the static
Ciuki SDK), scp and the remote command shell.

Images:
  /System/Services/sshd   Dropbear server (kernel role CIUKI_SECURITY_ROLE_SSHD)
  /WINDOWS/COMMAND/scp          Dropbear scp (server side of `scp` transfers)
  /WINDOWS/COMMAND/ciuki-shell  the remote command shell (apps/sshd/shell)

The command-line tools live in C:\WINDOWS\COMMAND as on Windows 98 (lead
decision 2026-11-09): the desktop lists every ELF of /Programs in the Start
menu, and these are not programs for the user to start there.

The pinned upstream archive (config/dropbear.json, build/downloads/dropbear/)
is extracted under build/external/, the port patches of apps/sshd/patches/ are
applied, and the server, libtomcrypt and libtommath are compiled with
ciuki-cc using apps/sshd/port/config.h and localoptions.h instead of
./configure. Nothing is downloaded by this script (no download/fallback, as
for jitterentropy). SPDX-License-Identifier: MIT"""
import concurrent.futures
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import time

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
OUT = ROOT / "build/apps/sshd"
SDK = ROOT / "build/tools/ciuki-sdk"
PIN = ROOT / "config/dropbear.json"
SSHD_PATH = "/System/Services/sshd"
SCP_PATH = "/WINDOWS/COMMAND/scp"
SHELL_PATH = "/WINDOWS/COMMAND/ciuki-shell"
CFLAGS = ["-O2", "-Wall", "-Wextra", "-Werror"]
# Third-party code keeps upstream's warning level; -Werror is for our files.
# -Wno-error after the SDK's -Werror; libtommath's exptmod frames are 4.1-4.2 KiB
# (user stacks are far larger than the kernel's 4 KiB frame rule).
DROPBEAR_CFLAGS = ["-O2", "-Wall", "-Wno-error", "-Wno-unused-parameter", "-Wno-sign-compare",
                   "-Wno-unused-but-set-variable", "-Wno-unused-variable", "-Wno-pointer-sign",
                   "-fno-strict-aliasing", "-ffunction-sections", "-fdata-sections"]

# Upstream Makefile.in object lists (server build); sshpty.o and svr-authpasswd.o
# are replaced by the port (pty emulation, no crypt()).
COMMON = ["dbutil", "buffer", "dbhelpers", "dss", "bignum", "signkey", "rsa", "dbrandom", "queue", "atomicio", "compat",
          "fake-rfc2553", "ltc_prng", "ecc", "ecdsa", "sk-ecdsa", "crypto_desc", "curve25519", "ed25519", "sk-ed25519",
          "dbmalloc", "dbctype", "gensignkey", "gendss", "genrsa", "gened25519"]
SERVER = ["svr-kex", "svr-auth", "svr-authpubkey", "svr-authpubkeyoptions", "svr-session", "svr-service",
          "svr-chansession", "svr-runopts", "svr-agentfwd", "svr-main", "svr-x11fwd", "svr-forward", "svr-tcpfwd",
          "svr-streamfwd", "svr-authpam"]
CLISVR = ["common-session", "packet", "common-algo", "common-kex", "common-channel", "common-chansession", "termcodes",
          "loginrec", "tcp-accept", "listener", "process-packet", "dh_groups", "common-runopts", "circbuffer", "list",
          "netio", "chachapoly", "gcm", "kex-x25519", "kex-dh", "kex-ecdh", "kex-pqhybrid", "sntrup761", "mlkem768"]
SCP = ["scp", "progressmeter", "atomicio", "scpmisc", "compat", "dbctype"]
PORT = ["ciuki_compat", "ciuki_peer", "ciuki_text", "ciuki_guard", "ciuki_log", "ciuki_auth", "ciuki_spawn", "ciuki_pty", "ciuki_scp_compat"]
SHELL = ["main", "line", "builtins", "run", "screenshot", "logs", "paths", "areatest"]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def pin():
    return json.loads(PIN.read_text())


def patches():
    return sorted((HERE / "patches").glob("*.patch"))


def source():
    """The patched upstream tree under build/external, extracted from the pinned archive."""
    p = pin()
    archive = ROOT / p["archive"]
    if not archive.is_file() or archive.stat().st_size != p["bytes"] or digest(archive) != p["sha256"]:
        raise ValueError(f"missing/changed pinned Dropbear {p['version']} archive {archive}; no download/fallback")
    folder = ROOT / "build/external" / f"dropbear-{p['version']}"
    hashes = {q.name: digest(q) for q in patches()}
    stamp = folder / "ciuki-source-hashes.json"
    if stamp.exists():
        saved = json.loads(stamp.read_text())
        if saved.get("patches") == hashes and saved.get("sha256") == p["sha256"]:
            return folder
    if folder.exists():
        shutil.rmtree(folder)
    folder.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as stream:
        members = []
        for item in stream.getmembers():
            path = Path(item.name)
            if path.is_absolute() or ".." in path.parts or path.parts[0] != folder.name:
                raise ValueError("unsafe Dropbear archive member " + item.name)
            relative = Path(*path.parts[1:])
            wanted = (relative.parts and relative.parts[0] in p["directories"]) or str(relative) in p["files"]
            if wanted:
                if not (item.isfile() or item.isdir()):
                    raise ValueError("Dropbear import contains a non-regular file " + item.name)
                members.append(item)
        stream.extractall(folder.parent, members=members, filter="data")
    for name in p["files"]:
        if not (folder / name).is_file():
            raise ValueError("Dropbear archive lacks " + name)
    for patch in patches():
        subprocess.run(["patch", "--batch", "--fuzz=0", "-p1", "-i", str(patch)], cwd=folder, check=True,
                       stdout=subprocess.DEVNULL)
    # The Makefile's ifndef_wrapper.sh: every "#define X Y" wrapped in #ifndef X.
    lines = []
    for line in (folder / "src/default_options.h").read_text().splitlines():
        stripped = line.lstrip()
        if stripped.startswith("#define ") and len(stripped.split()) >= 3:
            lines += [f"#ifndef {stripped.split()[1]}", line, "#endif"]
        else:
            lines.append(line)
    (folder / "src/default_options_guard.h").write_text("\n".join(lines) + "\n")
    stamp.write_text(json.dumps({"patches": hashes, "sha256": p["sha256"]}, sort_keys=True) + "\n")
    return folder


def includes(src):
    return ["-I", str(HERE / "port"), "-I", str(HERE / "port/include"), "-I", str(src / "src"),
            "-I", str(src / "libtomcrypt/src/headers"), "-I", str(src / "libtommath"),
            "-include", str(HERE / "port/ciuki_port.h"), "-DLOCALOPTIONS_H_EXISTS", "-DDROPBEAR_SERVER"]


def crypto_sources(src):
    # *tab.c files are tables #included by their cipher/prng, not translation units.
    ltc = sorted(q for q in (src / "libtomcrypt/src").rglob("*.c") if not q.stem.endswith(("tab", "_tab")))
    ltm = sorted((src / "libtommath").glob("bn_*.c"))
    return ltc, ltm


def compile_all(src, objdir, jobs):
    objdir.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    cc = str(SDK / "bin/ciuki-cc")
    inc = includes(src)
    jobs_list = []

    def add(path, obj, flags, extra=()):
        jobs_list.append(([cc, *flags, *inc, *extra, "-c", str(path), "-o", str(obj)], path, obj))

    for name in sorted(set(COMMON + SERVER + CLISVR + SCP)):
        add(src / "src" / f"{name}.c", objdir / f"db_{name}.o", DROPBEAR_CFLAGS)
    ltc, ltm = crypto_sources(src)
    for path in ltc:
        add(path, objdir / ("ltc_" + "_".join(path.relative_to(src / "libtomcrypt/src").with_suffix("").parts) + ".o"),
            DROPBEAR_CFLAGS, ["-DLTC_SOURCE"])
    aes = src / "libtomcrypt/src/ciphers/aes/aes.c"
    add(aes, objdir / "ltc_ciphers_aes_aes_enc.o", DROPBEAR_CFLAGS, ["-DLTC_SOURCE", "-DENCRYPT_ONLY"])
    for path in ltm:
        add(path, objdir / f"ltm_{path.stem}.o", DROPBEAR_CFLAGS + ["-Wno-deprecated"])
    for name in PORT:
        add(HERE / "port" / f"{name}.c", objdir / f"port_{name}.o", CFLAGS + ["-ffunction-sections", "-fdata-sections"])
    for name in SHELL:
        add(HERE / "shell" / f"{name}.c", objdir / f"shell_{name}.o",
            CFLAGS + ["-ffunction-sections", "-fdata-sections", "-idirafter" + str(ROOT / "src/kernel/include")])
    add(ROOT / "src/kernel/lib/sha256.c", objdir / "shell_sha256.o",
        CFLAGS + ["-ffunction-sections", "-fdata-sections", "-idirafter" + str(ROOT / "src/kernel/include")])
    # fx-area-selftest: the area self-test model shared with /Programs/areatest
    add(ROOT / "apps/areatest/model.c", objdir / "shell_areatest_model.o",
        CFLAGS + ["-ffunction-sections", "-fdata-sections", "-idirafter" + str(ROOT / "src/kernel/include")])
    # fx-areashots: the screenshot request grammar and the BMP writer (ciuki-screenshot and the shot server)
    add(ROOT / "apps/areatest/shots.c", objdir / "shell_areatest_shots.o",
        CFLAGS + ["-ffunction-sections", "-fdata-sections", "-idirafter" + str(ROOT / "src/kernel/include")])
    failures = []

    def run(job):
        command, path, _obj = job
        r = subprocess.run(command, capture_output=True, text=True, env=env)
        return path, r

    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        for path, r in pool.map(run, jobs_list):
            if r.returncode:
                failures.append((path, r.stderr))
    if failures:
        for path, err in failures:
            print(f"[sshd] compile failed: {path}\n{err}", file=sys.stderr)
        raise SystemExit(f"[sshd] {len(failures)} compile failures")
    return [j[2] for j in jobs_list]


def link(objects, output, libs=()):
    cc = str(SDK / "bin/ciuki-cc")
    subprocess.run([cc, *[str(o) for o in objects], *libs, "-o", str(output)], check=True, cwd=ROOT)


def inputs():
    files = [q for q in HERE.rglob("*") if q.is_file() and "__pycache__" not in q.parts]
    files += [PIN, ROOT / "src/kernel/include/ciuki/abi.h", SDK / "manifest.json",
              ROOT / "apps/files/launch_arguments.h",  # Run/ciuki-run shared parser
              ROOT / "apps/areatest/model.c", ROOT / "apps/areatest/model.h",
              ROOT / "apps/areatest/shots.c", ROOT / "apps/areatest/shots.h",
              # fx-folderids: the user-mode folder-ID helper and its location table
              ROOT / "sdk/private/machine_folders.h", ROOT / "src/shared/native_locations.h",
              ROOT / "src/shared/native_machine_locations.inc"]
    return {str(q.relative_to(ROOT)): digest(q) for q in sorted(set(files))}


def validate_payloads():
    module("sshd_sdk_validator", ROOT / "apps/lua/build_lua.py").validate_sdk()
    record = json.loads((OUT / "manifest.json").read_text())
    if record["inputs"] != inputs():
        raise ValueError("stale sshd payload; run make apps")
    for name, expected in record["files"].items():
        if digest(OUT / name) != expected:
            raise ValueError("sshd payload changed: " + name)
    checker = module("sshd_elf_check", ROOT / "sdk/tests/check_sdk.py")
    for name in ("sshd", "scp", "ciuki-shell"):
        if checker.inspect(OUT / name) != record["elf"][name]:
            raise ValueError("sshd ELF evidence mismatch: " + name)
    return record


def build(jobs=4, compile_only=False):
    OUT.mkdir(parents=True, exist_ok=True)
    expected = inputs()
    if not compile_only:
        try:
            record = validate_payloads()
            print("[sshd] inputs and output hashes unchanged")
            return record
        except (ValueError, OSError, KeyError):
            pass
    start = time.monotonic()
    src = source()
    objdir = OUT / "obj"
    objects = compile_all(src, objdir, jobs)
    if compile_only:
        return None
    by_name = {Path(o).name: o for o in objects}
    server = [by_name[f"db_{n}.o"] for n in sorted(set(COMMON + SERVER + CLISVR))]
    server += [o for o in objects if Path(o).name.startswith(("ltc_", "ltm_", "port_")) and Path(o).name != "port_ciuki_scp_compat.o"]
    link(server, OUT / "sshd")
    scp = [by_name[f"db_{n}.o"] for n in SCP] + [by_name["port_ciuki_compat.o"], by_name["port_ciuki_log.o"],
                                                 by_name["port_ciuki_text.o"], by_name["port_ciuki_scp_compat.o"]]
    link(scp, OUT / "scp")
    shell = [o for o in objects if Path(o).name.startswith("shell_")] + [by_name["port_ciuki_log.o"], by_name["port_ciuki_text.o"]]
    link(shell, OUT / "ciuki-shell")
    checker = module("sshd_elf_build", ROOT / "sdk/tests/check_sdk.py")
    evidence = {name: checker.inspect(OUT / name) for name in ("sshd", "scp", "ciuki-shell")}
    (OUT / "LICENSE.dropbear").write_bytes((src / "LICENSE").read_bytes())
    record = {"inputs": expected, "files": {n: digest(OUT / n) for n in ("sshd", "scp", "ciuki-shell", "LICENSE.dropbear")},
              "elf": evidence, "image_paths": {"sshd": SSHD_PATH, "scp": SCP_PATH, "ciuki-shell": SHELL_PATH},
              "dropbear": {"version": pin()["version"], "sha256": pin()["sha256"],
                           "patches": {q.name: digest(q) for q in patches()}},
              "guest_qualification": "not_run"}   # fx-redsd item 3: no timing in a pinned manifest
    (OUT / "manifest.json").write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
    print(f"[sshd] built sshd, scp and ciuki-shell in {round(time.monotonic() - start, 3)} seconds")
    return record


def image_payloads():
    record = validate_payloads()
    sources = {SSHD_PATH: OUT / "sshd", SCP_PATH: OUT / "scp", SHELL_PATH: OUT / "ciuki-shell",
               "/system/licenses/dropbear-2026.94.txt": OUT / "LICENSE.dropbear"}
    directories = {"/System", "/System/Services", "/WINDOWS", "/WINDOWS/COMMAND", "/system/licenses", "/System/Settings",
                   "/System/Settings/SSH"}
    return sources, directories, {"manifest_sha256": digest(OUT / "manifest.json"), "elf": record["elf"],
                                  "image_paths": record["image_paths"], "dropbear": record["dropbear"]}


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--jobs", "-j", type=int, default=4)
    parser.add_argument("--compile-only", action="store_true")
    args = parser.parse_args()
    build(args.jobs, args.compile_only)

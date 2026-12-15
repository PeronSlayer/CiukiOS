"""CiukiDOS shell: the FreeCOM 0.85a fork (fx-batchpause), pinned inputs and build.

The fork is the pinned FreeCOM 0.85a source archive plus patch 0003, listed in
third_party/freedos/unified/ciuki/shell.json: the shell announces its
interactive prompt and the start and end of every batch file to the DOS VM
monitor (INT 2Fh AX=C149h BX=4853h CX=2). VER preserves the upstream
version/compiler/swap string and date format, with a deterministic build
date. Every input is hash-checked before extraction. The build is
upstream's own build.sh (Open Watcom, XMS swap) with the Open Watcom 1.9
tools pinned in config/openwatcom.json, once per shipped language.
No downloads, emulator, image build or alternate compiler.
SPDX-License-Identifier: GPL-2.0-only
"""
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import unified_dos as u  # noqa: E402
import unified_fork as fork  # noqa: E402

SHELL = u.VENDOR / "ciuki/shell.json"
PATCH = "ciuki/patches/0003-freecom-shell-state.patch"
# The version string VER prints (shell/ver.c shellver) and its fixed date.
IDENTITY = "0.85a - WATCOMC - XMS_Swap"
BUILD_DATE = "Nov 27 2026 00:00:00"
MODIFICATION = ("CiukiDOS shell: FreeCOM 0.85a with patch 0003 (shell state announced to the DOS VM "
                "monitor; upstream VER string and fixed build date; long-path buffers of fx-doslongpath)")
# The postimages patch 0003 pins: the shell state (fx-batchpause) and the
# long-path buffers (fx-doslongpath: PROMPT $P, getshortfilename, DIR's long
# names, TAB completion, the XMS-swap EXEC name).
CHANGED = {"include/batch.h", "shell/batch.c", "shell/command.c", "shell/ver.c",
           "lib/prprompt.c", "lib/lfnfuncs.c", "cmd/dir.c", "lib/filecomp.c", "lib/exec.c"}
# build.sh language -> the file a build root holds. The canonical builder
# installs them as /COMMAND.COM and /IT/COMMAND.COM (unified_dos.py).
LANGUAGES = (("english", "COMMAND.COM"), ("italian", "CMD-IT.COM"))
# The libraries Wlink may name in shell/command.map: FreeCOM's own, built in
# the same tree from the hash-checked sources, and the pinned Open Watcom 1.9
# small-model DOS C library (config/openwatcom.json support_files).
OWN_LIBRARIES = ("../cmd/cmds.lib", "../lib/freecom.lib", "../strings/strings.lib", "../suppl/suppl_s.lib")
RUNTIME_LIBRARY = "lib286/dos/clibs.lib"


def manifest():
    raw = SHELL.read_bytes()
    data = json.loads(raw)
    if (data.get("schema") != 1 or data.get("identity") != IDENTITY or data.get("date") != BUILD_DATE or
            data.get("modification") != MODIFICATION or data.get("license") != "GPL-2.0-or-later" or
            data.get("base") != "freecom-0.85a-sources.zip " + u.SOURCE_PINS["shell"][2] or
            data["patch"]["path"] != PATCH or
            set(data["changed"]) != CHANGED):
        raise ValueError("invalid shell fork manifest")
    patch = (u.VENDOR / PATCH).read_bytes()
    if u.sha(patch) != data["patch"]["sha256"]:
        raise ValueError("patch 0003 SHA-256 mismatch")
    return data, raw, patch


def shell_sources():
    """The pinned FreeCOM 0.85a sources with patch 0003: exact context, no
    offset or fuzz, every postimage hash-checked (unified_fork.apply_patch)."""
    data, _, patch = manifest()
    return fork.apply_patch(u.sources("shell"), patch, data["changed"], "patch 0003")


def link_audit(work, tools, pins):
    """Every library of the link is FreeCOM's own or the pinned C runtime."""
    text = (work / "shell/command.map").read_text(encoding="latin-1")
    used = re.search(r"\|\s+Libraries Used\s+\|\n[^\n]*\n\n((?:\S[^\n]*\n)+)", text)
    if not used:
        raise ValueError("shell link map has no library table")
    libraries = used.group(1).split()
    runtime = str(tools / RUNTIME_LIBRARY)
    unknown = [name for name in libraries if name not in OWN_LIBRARIES and name != runtime]
    if unknown or runtime not in libraries or set(OWN_LIBRARIES) - set(libraries):
        raise ValueError("shell links an unexpected library set: " + ", ".join(libraries))
    modules = re.findall(r"(?m)^Module:\s*(.+?)\((.+)\)\s*$", text)
    foreign = sorted({container for container, _ in modules
                      if container.endswith(".lib") and container not in OWN_LIBRARIES and container != runtime})
    if foreign or not modules:
        raise ValueError("shell link map names a foreign module container: " + ", ".join(foreign))
    import openwatcom_runtime
    openwatcom_runtime.audit_link_map(text, "1.9", tools, own=OWN_LIBRARIES, root=ROOT)
    return dict(libraries=[name if name != runtime else RUNTIME_LIBRARY for name in libraries],
                runtime=dict(path=RUNTIME_LIBRARY, sha256=pins["support_files"][RUNTIME_LIBRARY]["sha256"],
                             license=pins["license"], modules=sum(c == runtime for c, _ in modules)),
                modules=len(modules))


def build_shell(output, *, mtime=u.EPOCH):
    output = u.build_path(output)
    if output.exists():
        raise ValueError("fresh build root required")
    data, raw, patch = manifest()
    members = shell_sources()
    expected = {n: u.sha(b) for n, b in members.items()}
    output.mkdir(parents=True)
    evidence = dict(schema=1, status="blocked", modification=MODIFICATION, identity=IDENTITY, date=BUILD_DATE,
                    wall_date=datetime.now(timezone.utc).isoformat(), root=str(output), input_mtime=mtime,
                    source_hashes=expected, source_archive_sha256=u.SOURCE_PINS["shell"][2],
                    shell_manifest_sha256=u.sha(raw), patch_0003_sha256=u.sha(patch), shells={})
    try:
        tools, pins = u.prepare_tools()
        evidence["host"] = u.host_environment()
        evidence["tools"] = pins["tools"]
        env = dict(PATH=str(tools / "binl") + ":/usr/bin:/bin", WATCOM=str(tools), INCLUDE=str(tools / "h"),
                   LIB=str(tools / "lib286") + ":" + str(tools / "lib286/dos"),
                   LANG="C", LC_ALL="C", TZ="UTC", SOURCE_DATE_EPOCH=str(u.EPOCH), TMPDIR=str(output),
                   WLINK_LNK=str(tools / "binl/wlink.lnk"), WCC="", HOME=str(output))
        for language, name in LANGUAGES:
            work = u.extract(members, output / ("source-" + language), mtime)
            with (output / (language + ".log")).open("w") as log:
                subprocess.run(["bash", "build.sh", "wc", language], cwd=work, env=env, stdout=log,
                               stdin=subprocess.DEVNULL, stderr=subprocess.STDOUT, check=True,
                               preexec_fn=u.no_core)
            if fork.source_hashes(work, members) != expected:
                raise ValueError("source bytes changed during the " + language + " shell build")
            shell = (work / "command.com").read_bytes()
            if (shell[:2] != b"MZ" or not 64 * 1024 <= len(shell) <= 128 * 1024 or
                    IDENTITY.encode() + b"\0" not in shell or BUILD_DATE.encode() + b"\0" not in shell):
                raise ValueError("shell extent/identity invalid: " + language)
            (output / name).write_bytes(shell)
            evidence["shells"][language] = dict(file=name, sha256=u.sha(shell), size=len(shell),
                                               link=link_audit(work, tools, pins))
        evidence.update(status="ok")
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        evidence.update(status="blocked", error=str(error))
    (output / "build.json").write_text(json.dumps(evidence, indent=2, sort_keys=True) + "\n")
    return evidence


COMPARED = ("status", "modification", "identity", "date", "source_hashes", "source_archive_sha256",
            "shell_manifest_sha256", "patch_0003_sha256", "shells", "host", "tools")


def qualified(first, second):
    """Two successful builds of the tracked fork, in different roots and with
    different input times, with byte-identical shells. Returns the shells."""
    data, raw, patch = manifest()
    expected = {n: u.sha(b) for n, b in shell_sources().items()}
    if first.get("root") == second.get("root") or first.get("input_mtime") == second.get("input_mtime"):
        raise ValueError("shell fork needs two build roots and input times")
    for key in COMPARED:
        if key not in first or first[key] != second.get(key):
            raise ValueError("shell fork rebuilds differ: " + key)
    if (first["status"] != "ok" or first["identity"] != IDENTITY or first["source_hashes"] != expected or
            first["shell_manifest_sha256"] != u.sha(raw) or first["patch_0003_sha256"] != u.sha(patch) or
            set(first["shells"]) != {language for language, _ in LANGUAGES}):
        raise ValueError("shell fork qualification does not match the tracked fork")
    result = {}
    for language, name in LANGUAGES:
        blobs = [(u.build_path(record["root"]) / name).read_bytes() for record in (first, second)]
        pin = first["shells"][language]
        if blobs[0] != blobs[1] or u.sha(blobs[0]) != pin["sha256"] or len(blobs[0]) != pin["size"]:
            raise ValueError("rebuilt shell hash mismatch: " + language)
        result[language] = blobs[0]
    return result


def refresh(tree):
    """Developer step: regenerate patch 0003 and shell.json from an edited copy
    of the pinned sources (--checkout). Never used by the build or tests."""
    import difflib
    tree = Path(tree)
    base = u.sources("shell")
    chunks = []
    changed = {}
    for name in sorted(base):
        path = tree / name
        if not path.is_file():
            continue
        old = base[name].replace(b"\r\n", b"\n")
        new = path.read_bytes().replace(b"\r\n", b"\n")
        if old == new:
            continue
        diff = difflib.unified_diff(old.decode("latin-1").splitlines(keepends=True),
                                    new.decode("latin-1").splitlines(keepends=True),
                                    "a/" + name, "b/" + name, n=3)
        chunks.append("".join(diff).encode("latin-1"))
        newline = b"\r\n" if b"\r\n" in base[name] else b"\n"
        changed[name] = u.sha(new.replace(b"\n", newline))
    patch = b"".join(chunks)
    (u.VENDOR / PATCH).write_bytes(patch)
    data = dict(schema=1, identity=IDENTITY, date=BUILD_DATE, modification=MODIFICATION,
                license="GPL-2.0-or-later",
                base="freecom-0.85a-sources.zip " + u.SOURCE_PINS["shell"][2],
                patch=dict(path=PATCH, sha256=u.sha(patch)), changed=changed)
    SHELL.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    fork.apply_patch(base, patch, changed, "patch 0003")
    ledger_rows(write=True)
    return data


def ledger_rows(write=False):
    """The licence-ledger rows of the shell fork (component `ciuki-shell`)."""
    data = json.loads(SHELL.read_text())
    rows = [("ciuki-shell", fork.LEDGER_PREFIX + PATCH, data["patch"]["sha256"], "GPL-2.0-or-later",
             "file notices in the patch; owner grant docs/licenses/CiukiDOS-unified-kernel-GRANT.md",
             "fork modification of the pinned FreeCOM 0.85a sources (patch 0003)"),
            ("ciuki-shell", fork.LEDGER_PREFIX + "ciuki/shell.json", u.sha(SHELL.read_bytes()), "GPL-2.0-or-later",
             "fork manifest", "pins of patch 0003 and its postimages")]
    lines = ["\t".join(r) for r in rows]
    if write:
        text = u.LEDGER.read_text().splitlines()
        kept = [line for line in text if not line.startswith("ciuki-shell\t")]
        u.LEDGER.write_text("\n".join(kept + lines) + "\n")
    return lines


def checkout(dest):
    """Developer step: an editable copy of the fork sources (refresh's input)."""
    dest = u.build_path(dest)
    if dest.exists():
        raise ValueError("fresh checkout directory required")
    return u.extract(shell_sources(), dest)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--checkout":
        print(checkout(Path(sys.argv[2])))
    elif len(sys.argv) == 3 and sys.argv[1] == "--refresh":
        print(json.dumps(refresh(sys.argv[2]), indent=2, sort_keys=True))
    elif len(sys.argv) == 3 and sys.argv[1] == "--build":
        record = build_shell(Path(sys.argv[2]))
        print(json.dumps({"status": record["status"], "error": record.get("error"),
                          "shells": {k: (v["sha256"], v["size"]) for k, v in record["shells"].items()}},
                         sort_keys=True))
        sys.exit(record["status"] != "ok")
    else:
        sys.exit("usage: unified_shell.py --build OUT | --checkout OUT | --refresh EDITED_TREE")

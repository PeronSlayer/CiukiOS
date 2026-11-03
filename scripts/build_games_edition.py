#!/usr/bin/env python3
"""Offline Games release variant of an existing clean canonical FAT32 disk.

This is an explicitly declared release variant, never a test input or a build
dependency of make build-full. See docs/validation/fx-relbeta.md.
"""
# SPDX-License-Identifier: GPL-2.0-only
from __future__ import annotations

import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile
import struct
import os

import build_image
import build_games_disk

ROOT = Path(__file__).resolve().parents[1]
CATALOG = "tests/dos-titles/games20.json"
PINS = "config/dos-titles.json"
INSTALL_PLANS = "tests/dos-titles/install20.json"
SHA = re.compile(r"[0-9a-f]{64}")
DOS = re.compile(r"[A-Z0-9_-]{1,8}(?:\.[A-Z0-9_-]{1,3})?")


def require(ok, message):
    if not ok:
        raise ValueError("Games edition: " + message)


def digest(path):
    return build_image.sha256(Path(path))


def dos_path(name):
    require(isinstance(name, str) and 0 < len(name) <= 100 and
            all(DOS.fullmatch(part) for part in name.split("/")), "unsafe DOS path")
    return name


def validate_catalogue(catalogue, pins, expected_count=20):
    require(catalogue.get("schema_version") == pins.get("schema_version") == 1, "catalogue schema")
    titles, archives = catalogue["titles"], pins["titles"]
    for title in titles:
        require(any(p.get("id") == title["id"] for p in archives), f"{title['id']}: archive pin missing")
    require(len(titles) == len(archives) == expected_count, f"expected {expected_count} titles and archive pins")
    require(len({t["id"] for t in titles}) == len({p["id"] for p in archives}) == expected_count and
            {t["id"] for t in titles} == {p["id"] for p in archives}, "duplicate or missing title pin")
    require(len({t["target"] for t in titles}) == expected_count, "duplicate title directory")
    result = []
    for title in titles:
        ident = title["id"]
        require(isinstance(ident, str) and re.fullmatch(r"[a-z][a-z0-9-]{0,22}", ident), "unsafe title id")
        try:
            pin = next(p for p in archives if p["id"] == ident)
            dos_path(title["target"]); dos_path(title["executable"])
            require("/" not in title["target"] and "." not in title["target"] and
                    "/" not in title["executable"], "title directory or executable")
            require(isinstance(title["name"], str) and 0 < len(title["name"]) <= 25 and
                    all(32 <= ord(c) < 127 and c not in '\\"' for c in title["name"]), "title name")
            require(title.get("terms_reviewed") is True, "terms review required")
            require(pin.get("status") == "pinned" and isinstance(pin.get("sha256"), str) and
                    SHA.fullmatch(pin["sha256"]), "archive pin missing")
            installed = title["installed"]
            require(installed["directory"] == f"build/downloads/dos-titles/{ident}-installed", "installed directory")
            rows = installed["files"]
            require(isinstance(rows, list) and 0 < len(rows) <= 2048, "installed pin missing")
            names = set()
            for row in rows:
                name = dos_path(row["path"])
                require(name not in names and type(row["size"]) is int and row["size"] >= 0 and
                        isinstance(row["sha256"], str) and SHA.fullmatch(row["sha256"]), "invalid installed pin")
                names.add(name)
            require(title["executable"] in names and sum(r["size"] for r in rows) <= 96 * 1024**2,
                    "installed executable or byte budget")
            require(all("/".join(n.split("/")[:i]) not in names for n in names
                        for i in range(1, len(n.split("/")))), "installed path collision")
        except (ValueError, KeyError, TypeError) as error:
            raise ValueError(f"Games edition: {ident}: {error}") from error
        result.append((title, pin))
    return result


def install_path(title, name):
    return "/GAME/" + title["target"] + "/" + name


def shortcut(title):
    """Existing DOSC inventory/removal recognizes this exact private-C: token."""
    command = "C:\\GAME\\" + title["target"] + "\\" + title["executable"]
    fields = [title["name"] + " (Games edition)", "/Programs/dosbox", '"--name=' + title["name"] + '" "' + command + '"', "", ""]
    parts = [field.encode("utf-8") for field in fields]
    return b"CIUKLNK3" + struct.pack("<7Ii", 1, 0, *(len(p) for p in parts), 0) + b"".join(parts)


def notice_pins(title, pin, read_json):
    """Exact original terms, including notices outside the installed tree."""
    source = pin.get("provenance", pin["licence"]["source"])
    rows = []
    if source.startswith("third_party/games/") and source.endswith("/UPSTREAM.json"):
        require(".." not in Path(source).parts, "unsafe provenance path")
        upstream = read_json(source)
        require(upstream["sha256"] == pin["sha256"], f"{title['id']}: provenance archive pin mismatch")
        rows = [dict(r, directory=str(Path(source).parent)) for r in upstream.get("license_files", [])]
    licence = pin["licence"]
    if licence.get("sha256"):
        if not any(r["sha256"] == licence["sha256"] for r in rows):
            row = next((r for r in title["installed"]["files"] if r["sha256"] == licence["sha256"]), None)
            name = row["path"] if row else licence["source"].split("!")[-1]
            rows.append({"name": name, "sha256": licence["sha256"]})
    # Some provenance records cite byte-identical outer and inner notices.
    rows = list({(r["name"], r["sha256"]): r for r in rows}.values())
    require(rows, f"{title['id']}: missing licence pins")
    for row in rows:
        dos_path(row["name"])
        require(isinstance(row["sha256"], str) and SHA.fullmatch(row["sha256"]), "invalid licence pin")
    require(len({r["name"] for r in rows}) == len(rows), "duplicate licence names")
    return rows


def archive_notice(root, stage, title, pin, row, read_json):
    """Original terms can differ from the installer's calibrated copy. Keep both pins."""
    name = pin.get("archive", "")
    require(re.fullmatch(r"[a-zA-Z0-9_.-]{1,64}", name) is not None, "archive basename")
    candidates = [root / "third_party/games" / (title["id"] + "-shareware") / name]
    directory = row.get("directory")
    if directory:
        candidates.insert(0, root / directory / name)
    if pin.get("package"):
        require(re.fullmatch(r"[a-z0-9-]+", pin["package"]) is not None, "package directory")
        candidates.insert(0, root / "third_party/games" / pin["package"] / name)
    source = next((p for p in candidates if p.is_file()), candidates[0])
    checked_file(root, source, pin["sha256"], pin.get("size"))
    data = source.read_bytes()
    outer = build_games_disk.zip_members(data)
    collections = [outer]
    if not any(row["name"] in members and hashlib.sha256(members[row["name"]]).hexdigest() == row["sha256"]
               for members in collections):
        recipe = pin.get("unpack")
        if recipe is None and directory:
            recipe = read_json(directory + "/UPSTREAM.json").get("unpack")
        if recipe is None:
            plans = read_json(INSTALL_PLANS)
            recipe = next(p["extract"] for p in plans["titles"] if p["id"] == title["id"])
        require(recipe is not None, "original notice is not host-extractable")
        if recipe["format"] != "zip":
            _, members = build_games_disk.unpack({"unpack": recipe}, data)
            collections.append(members)
    notice = next((members[row["name"]] for members in collections if row["name"] in members and
                   hashlib.sha256(members[row["name"]]).hexdigest() == row["sha256"]), None)
    require(notice is not None, "original notice member pin mismatch: " + row["name"])
    output = stage / "notices" / title["id"] / row["name"]
    output.parent.mkdir(parents=True, exist_ok=True); output.write_bytes(notice)
    return output


def checked_file(root, path, sha, size=None):
    root = root.resolve()
    require(path.resolve().is_relative_to(root) and
            not any(p.is_symlink() for p in (path, *path.parents) if p.is_relative_to(root)),
            f"linked or escaped input: {path.name}")
    require(path.is_file() and digest(path) == sha and (size is None or path.stat().st_size == size),
            f"missing or changed pin: {path.name}")
    return path


def payloads(stage, root=ROOT, *, expected_count=20):
    """Stage metadata only; preserve every pinned installed byte, including sound setup."""
    root, stage = Path(root), Path(stage)
    read_json = lambda name: json.loads((root / name).read_text())
    titles = validate_catalogue(read_json(CATALOG), read_json(PINS), expected_count)
    sources, directories, notices, registrations = {}, {"/GAME", "/system/licenses"}, [], []
    for title, pin in titles:
        ident = title["id"]
        try:
            tree = root / title["installed"]["directory"]
            require(tree.is_dir(), "installed tree missing")
            found = {p.relative_to(tree).as_posix() for p in tree.rglob("*") if not p.is_dir()}
            require(found == {r["path"] for r in title["installed"]["files"]}, "installed tree differs from pin")
            require(not any(p.is_symlink() for p in tree.rglob("*")), "linked installed tree")
            for row in title["installed"]["files"]:
                sources[install_path(title, row["path"])] = checked_file(root, tree / row["path"], row["sha256"], row["size"])
            for row in notice_pins(title, pin, read_json):
                candidates = [tree / row["name"]]
                if row.get("directory"):
                    candidates.append(root / row["directory"] / row["name"])
                source = next((p for p in candidates if p.is_file() and digest(p) == row["sha256"]), None)
                if source is None:
                    source = archive_notice(root, stage, title, pin, row, read_json)
                checked_file(root, source, row["sha256"])
                name = f"/system/licenses/games/{ident}/{row['name']}"
                sources[name] = source
                notices.append({"title": ident, "path": name, "sha256": row["sha256"], "size": source.stat().st_size})
            stage.mkdir(parents=True, exist_ok=True)
            link = stage / (ident + ".lnk")
            link.write_bytes(shortcut(title))
            sources[f"/Windows/Start Menu/Programs/Games/{title['target']}.lnk"] = link
            registrations.append({"title": ident, "kind": "DOSC", "location": "dosc:C:\\GAME\\" + title["target"]})
        except (OSError, ValueError, KeyError) as error:
            raise ValueError(f"Games edition: {ident}: {error}") from error
    for name in sources:
        parent = Path(name).parent
        while str(parent) != "/":
            directories.add(parent.as_posix()); parent = parent.parent
    return sources, directories, {"notices": notices, "registrations": registrations, "catalogue_sha256": digest(root / CATALOG),
                                  "titles": [t["id"] for t, _ in titles]}


def run(*args):
    return subprocess.run([str(a) for a in args], check=True, capture_output=True,
                          env=dict(os.environ, LC_ALL="C"))


def volume_name(image):
    # Keep the release auditor's existing MBR/superfloppy recognition in one place.
    from release_stable import fat_volume
    name = fat_volume(Path(image))
    require(name is not None, "expected FAT volume")
    return name


def seed_dos(image, sources):
    """Populate a private copy of C:, or refuse its actual available capacity.

    No geometry/VM-limit change: this also works on small host fixture volumes.
    """
    volume = volume_name(image)
    offset = int(volume.split("@@")[1]) if "@@" in volume else 0
    with Path(image).open("r+b") as stream:
        stream.seek(offset); boot = stream.read(512)
        cluster = boot[13] * 512
        sectors = struct.unpack_from("<H", boot, 19)[0] or struct.unpack_from("<I", boot, 32)[0]
        stream.truncate(offset + sectors * 512)  # restore implicit zero tail of the cut DOS base
    listing = run("mdir", "-i", volume, "::/").stdout.decode()
    free = re.search(r"([\d ]+) bytes free", listing)
    require(free, "cannot measure DOS free space")
    available = int(free[1].replace(" ", ""))
    dirs = set()
    for name in sources:
        parent = Path(name).parent
        while str(parent) != "/":
            dirs.add(parent.as_posix()); parent = parent.parent
    # Include directory entries and a cluster rounding budget. Refuse before copying.
    required = sum((p.stat().st_size + cluster - 1) // cluster * cluster for p in sources.values()) + len(dirs) * 2 * cluster
    require(required <= available,
            f"pinned installations need {required} allocated bytes; DOS C: has {available} free bytes. "
            "A larger DOS geometry/runtime contract is required; no automatic resize.")
    for name in sorted(dirs, key=lambda n: (n.count("/"), n)):
        existing = run("mdir", "-b", "-i", volume, "::/").stdout.decode().splitlines()
        if name == "/GAME" and any(n.rstrip("/").upper() == "::/GAME" for n in existing):
            continue
        run("mmd", "-i", volume, "::" + name)
    for name, source in sources.items():
        run("mcopy", "-i", volume, source, "::" + name)
    for name, source in sources.items():
        data = run("mcopy", "-i", volume, "::" + name, "-").stdout
        require(len(data) == source.stat().st_size and hashlib.sha256(data).hexdigest() == digest(source),
                f"DOS installed readback: {name}")
    if not offset:
        run("fsck.fat", "-n", image)
    return {"required_bytes": required, "available_bytes_before": available}


def build(root=ROOT):
    """Lead-only variant build. Never called by a test runner or canonical recipe."""
    root = Path(root).resolve()
    base = root / "build/f0/ciukios.img"
    manifest = json.loads((base.parent / "build-manifest.json").read_text())
    revision, dirty = build_image.git_identity()
    require(dirty is False and revision == manifest["git_revision"] and manifest.get("git_dirty") is False,
            "variant and base require the same clean source commit")
    checked_file(root, base, manifest["image_sha256"])
    require(base.stat().st_size == build_image.IMAGE_BYTES,
            "canonical base hash/size mismatch")
    output = root / "build/games-edition"
    require(not output.exists() and not output.is_symlink(), "variant output already exists; inspect it before rebuilding")
    parent = root / "build/codex"; parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent, prefix="games-edition-") as temporary:
        stage = Path(temporary)
        sources, _, metadata = payloads(stage / "links", root)
        installed = {n: p for n, p in sources.items() if n.startswith("/GAME/")}
        sources = {n: p for n, p in sources.items() if not n.startswith("/GAME/")}
        nested = stage / "UNIFIED.IMG"
        run("mcopy", "-i", volume_name(base), "::/system/dos/UNIFIED.IMG", nested)
        metadata["capacity"] = seed_dos(nested, installed)
        sidecar = stage / "UNIFIED.SHA"; sidecar.write_text(digest(nested) + "\n")
        sources.update({"/system/dos/UNIFIED.IMG": nested, "/system/dos/UNIFIED.SHA": sidecar})
        metadata["installed"] = [{"path": n, "sha256": digest(p), "size": p.stat().st_size} for n, p in installed.items()]
        image = stage / "ciukios.img"
        run("cp", "--reflink=auto", "--sparse=always", "--", base, image)
        volume = volume_name(image)
        for name in sources:
            parent_path = Path(name).parent
            dirs = []
            while str(parent_path) != "/":
                dirs.append(parent_path.as_posix()); parent_path = parent_path.parent
            for directory in reversed(dirs):
                if subprocess.run(["mdir", "-i", volume, "::" + directory], capture_output=True).returncode:
                    run("mmd", "-i", volume, "::" + directory)
        for name, source in sources.items():
            run("mcopy", "-o", "-i", volume, source, "::" + name)
        # mtools updates the primary FAT32 allocation hint; keep its backup in
        # sync, as the canonical builder does. All other reserved bytes stay put.
        outer_offset = int(volume.split("@@")[1]) if "@@" in volume else 0
        with image.open("r+b") as stream:
            stream.seek(outer_offset + 512); fsinfo = stream.read(512)
            stream.seek(outer_offset + 7 * 512); stream.write(fsinfo)
        result = deepcopy(manifest)
        replaced = {n.casefold() for n in sources}
        result["payloads"] = [r for r in manifest["payloads"] if r["path"].casefold() not in replaced]
        result["payloads"] += build_image.payload_records(sources)
        if "dos" in result:
            result["dos"].update(image_sha256=digest(nested), size=nested.stat().st_size)
            result["dos"]["payloads"] = result["dos"].get("payloads", []) + metadata["installed"]
        result.update(edition="games", base_image_sha256=manifest["image_sha256"],
                      image_sha256=digest(image), games_edition=metadata)
        build_image.check_payloads(image, result["payloads"], set())
        require(digest(base) == manifest["image_sha256"], "canonical base changed during variant build")
        revision_after, dirty_after = build_image.git_identity()
        require((revision_after, dirty_after) == (revision, False), "source changed during variant build")
        final = stage / "result"; final.mkdir()
        image.rename(final / "ciukios.img")
        (final / "build-manifest.json").write_text(json.dumps(result, indent=2) + "\n")
        final.rename(output)
    print(f"Games edition SHA256 {result['image_sha256']}  {output / 'ciukios.img'}")
    return output


def main():
    argparse.ArgumentParser(description=__doc__).parse_args()
    try:
        build()
    except (ValueError, OSError, KeyError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"[games-edition] refused: {error}") from error


if __name__ == "__main__":
    main()

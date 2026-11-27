#!/usr/bin/env python3
"""Private payloads: owner-local, never-committed programs the canonical image
build installs only when a manifest is present on this workstation.

Discovery: <ROOT>/legacy/local/payloads/*/payload.json (legacy/local is
git-ignored; a payload directory may be a symlink, which is followed). The
environment variable CIUKI_PRIVATE_PAYLOADS=<directory> replaces that
directory; CIUKI_PRIVATE_PAYLOADS=none disables discovery. Without a manifest
nothing changes: no file, no directory, no build-manifest.json key.

Every installed file and shortcut is recorded with "private": true in
build-manifest.json and listed under its "private_payloads" key (image paths
only, never host paths). The Setup CD and update packages skip private records
unless explicitly asked (--with-private-payloads); release assembly refuses any
manifest that holds them. Design: docs/design/private-payloads.md.
"""
# SPDX-License-Identifier: GPL-2.0-only
import importlib.util
import json
import os
from pathlib import Path, PurePosixPath
import re

ROOT = Path(__file__).resolve().parents[1]
SCHEMA_VERSION = 1
ENV = "CIUKI_PRIVATE_PAYLOADS"
DISABLED = "none"
DEFAULT_DIR = Path("legacy/local/payloads")
MANIFEST = "payload.json"
METADATA_KEY = "private_payloads"
OPT_IN_FLAG = "--with-private-payloads"
# Files go below /Programs/ only: the native program store, inside the system
# component of config/cd-components.json. /Programs/Installers/ is the
# protected installer store with its own ACL contract (scripts/q3a_demo.py).
FILE_PREFIX = "/Programs/"
REFUSED_PREFIXES = ("/programs/installers/",)
START_MENU = "/WINDOWS/Start Menu/Programs"
DESKTOP = "/WINDOWS/Desktop"
NAME = re.compile(r"[a-z0-9][a-z0-9-]{0,31}")
LFN_FORBIDDEN = set('\\/:*?"<>|')
PATH_MAX = 159              # scripts/make_update.py check_path: an opt-in update can carry every file
LINK_PATH_MAX = 259         # FAT long path (MAX_PATH 260 with the terminator)
LABEL_BYTES = 63            # struct desk_launch_record.label is char[64]
FOLDER_DEPTH = 2            # apps/desktop/desktop.c links_depth: Start Menu\Programs is scanned 3 levels deep
TOP_KEYS = {"schema_version", "name", "files", "start_menu", "desktop"}
FILE_KEYS = {"source", "path"}
LINK_KEYS = {"label", "target", "arguments", "directory", "icon", "icon_index"}
START_KEYS = LINK_KEYS | {"folder"}


class PrivatePayloadError(ValueError):
    """A manifest the build refuses; the message names the manifest's payload, never a host path."""


def _module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def payload_directory(root=ROOT, env=None):
    """The discovery directory, or None when discovery is disabled."""
    env = os.environ if env is None else env
    value = env.get(ENV)
    if value is not None and value.strip().casefold() == DISABLED:
        return None
    if value:
        path = Path(value).expanduser()
        return path if path.is_absolute() else Path(root) / path
    return Path(root) / DEFAULT_DIR


def discover(root=ROOT, env=None):
    """payload.json of every payload directory (symlinks followed), sorted by
    directory name; directories whose name starts with '.' are ignored."""
    directory = payload_directory(root, env)
    if directory is None or not directory.is_dir():
        return []
    return [entry / MANIFEST for entry in sorted(directory.iterdir(), key=lambda p: p.name)
            if not entry.name.startswith(".") and entry.is_dir() and (entry / MANIFEST).is_file()]


def _fail(name, message):
    raise PrivatePayloadError(f"private payload {name}: {message}")


def _lfn(name, value, what, limit=255):
    """One FAT long-file-name component (Microsoft FAT specification, long name
    characters): no \\ / : * ? \" < > |, no control characters, no leading or
    trailing space, no trailing dot."""
    if not isinstance(value, str) or not value or value in (".", ".."):
        _fail(name, f"{what}: empty or reserved name")
    if any(c in LFN_FORBIDDEN or ord(c) < 32 or 127 <= ord(c) < 160 or 0xD800 <= ord(c) <= 0xDFFF for c in value):
        _fail(name, f"{what}: character not allowed in a FAT long name")
    if value != value.strip(" ") or value.endswith("."):
        _fail(name, f"{what}: leading/trailing space or trailing dot")
    if len(value.encode("utf-8")) > limit:
        _fail(name, f"{what}: longer than {limit} UTF-8 bytes")
    return value


def _link_path(name, value, what, capacity=260, required=False):
    """Shortcut target/directory/icon (shell_link.h desk_launch_valid): POSIX
    '/...' or a drive path 'C:\\...' / 'C:/...'; UTF-8 below the field capacity."""
    if value is None:
        value = ""
    if not isinstance(value, str):
        _fail(name, f"{what}: not a string")
    if not value:
        if required:
            _fail(name, f"{what}: empty")
        return value
    if any(ord(c) < 32 or 127 <= ord(c) < 160 for c in value) or len(value.encode("utf-8")) >= capacity:
        _fail(name, f"{what}: control character or longer than {capacity - 1} bytes")
    if not (value.startswith("/") or (len(value) >= 3 and value[0].isascii() and value[0].isalpha()
                                      and value[1] == ":" and value[2] in "\\/")):
        _fail(name, f"{what}: neither a /path nor a drive path")
    return value


def _image_path(name, value):
    if not isinstance(value, str) or not value.startswith(FILE_PREFIX) or value.endswith("/"):
        _fail(name, f"file path {value!r} is not a file below {FILE_PREFIX}")
    if value.casefold().startswith(REFUSED_PREFIXES):
        _fail(name, f"file path {value!r} is in the protected installer store")
    if len(value) > PATH_MAX or not all(32 <= ord(c) <= 126 for c in value):
        _fail(name, f"file path {value!r}: printable ASCII up to {PATH_MAX} characters")
    for part in value[1:].split("/"):
        _lfn(name, part, f"file path {value!r}")
    return value


def _source(name, folder, value):
    if not isinstance(value, str) or not value or "\\" in value:
        _fail(name, f"source {value!r}: not a relative path")
    pure = PurePosixPath(value)
    if pure.is_absolute() or any(part in ("..", ".", "") for part in value.split("/")):
        _fail(name, f"source {value!r}: absolute or '..'/'.' component")
    path = (folder / pure).resolve()
    if not path.is_file():
        _fail(name, f"source {value!r}: not a regular file")
    return path


def _keys(name, record, allowed, required, what):
    if not isinstance(record, dict):
        _fail(name, f"{what}: not an object")
    unknown = set(record) - allowed
    if unknown:
        _fail(name, f"{what}: unknown keys {sorted(unknown)}")
    missing = set(required) - set(record)
    if missing:
        _fail(name, f"{what}: missing keys {sorted(missing)}")


def _link_fields(name, record, what):
    label = _lfn(name, record["label"], f"{what} label", LABEL_BYTES)
    target = _link_path(name, record["target"], f"{what} target", required=True)
    arguments = record.get("arguments", "")
    if not isinstance(arguments, str) or any(ord(c) < 32 or 127 <= ord(c) < 160 for c in arguments) \
            or len(arguments.encode("utf-8")) >= 1024:
        _fail(name, f"{what} arguments: control character or longer than 1023 bytes")
    directory = _link_path(name, record.get("directory", ""), f"{what} directory")
    icon = _link_path(name, record.get("icon", ""), f"{what} icon")
    index = record.get("icon_index", 0)
    if type(index) is not int or not -2**31 <= index < 2**31:
        _fail(name, f"{what} icon_index: not a 32-bit integer")
    return {"label": label, "target": target, "arguments": arguments, "directory": directory,
            "icon": icon, "icon_index": index}


def load(manifest_path):
    """The validated manifest (schema version 1) with resolved sources and the
    image paths of its shortcuts; raises PrivatePayloadError."""
    manifest_path = Path(manifest_path)
    folder = manifest_path.parent
    try:
        data = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, ValueError) as error:
        raise PrivatePayloadError(f"private payload {folder.name}: unreadable {MANIFEST} ({error.__class__.__name__})")
    label = folder.name
    _keys(label, data, TOP_KEYS, ("schema_version", "name", "files"), MANIFEST)
    if data["schema_version"] != SCHEMA_VERSION or type(data["schema_version"]) is not int:
        _fail(label, f"schema_version {data['schema_version']!r} (supported: {SCHEMA_VERSION})")
    name = data["name"]
    if not isinstance(name, str) or not NAME.fullmatch(name):
        _fail(label, f"name {name!r} does not match {NAME.pattern}")
    files, links = [], []
    for key in ("files", "start_menu", "desktop"):
        if not isinstance(data.get(key, []), list):
            _fail(name, f"{key}: not a list")
    for index, record in enumerate(data["files"]):
        _keys(name, record, FILE_KEYS, FILE_KEYS, f"files[{index}]")
        files.append({"path": _image_path(name, record["path"]), "source": _source(name, folder, record["source"])})
    for index, record in enumerate(data.get("start_menu", [])):
        what = f"start_menu[{index}]"
        _keys(name, record, START_KEYS, ("label", "target"), what)
        fields = _link_fields(name, record, what)
        folder_name = record.get("folder", "")
        if not isinstance(folder_name, str):
            _fail(name, f"{what} folder: not a string")
        parts = [_lfn(name, part, f"{what} folder") for part in folder_name.split("/")] if folder_name else []
        if len(parts) > FOLDER_DEPTH:
            _fail(name, f"{what} folder: deeper than {FOLDER_DEPTH} levels (the Start menu would not show it)")
        links.append({"kind": "start_menu", "path": "/".join([START_MENU, *parts, fields["label"] + ".lnk"]), **fields})
    for index, record in enumerate(data.get("desktop", [])):
        what = f"desktop[{index}]"
        _keys(name, record, LINK_KEYS, ("label", "target"), what)
        fields = _link_fields(name, record, what)
        links.append({"kind": "desktop", "path": f"{DESKTOP}/{fields['label']}.lnk", **fields})
    for link in links:
        if len(link["path"].encode("utf-8")) > LINK_PATH_MAX:
            _fail(name, f"shortcut {link['label']!r}: image path longer than {LINK_PATH_MAX} bytes")
    if not files and not links:
        _fail(name, "no files and no shortcuts")
    return {"name": name, "files": files, "links": links}


def _component_entry(path, entry):
    prefix = entry[:-1] if entry.endswith("*") else entry
    folded, prefix = path.casefold(), prefix.casefold()
    return folded.startswith(prefix) if entry.endswith(("/", "*")) else folded == prefix


def _ancestors(path):
    parts = path.split("/")
    return ["/".join(parts[:k]) for k in range(2, len(parts))]


def plan(manifests, existing_sources, existing_directories=(), config=None):
    """Validate every manifest against the build's payload map (case-insensitive
    FAT names) and each other. Returns the loaded payloads."""
    loaded = [load(path) for path in manifests]
    names = [p["name"] for p in loaded]
    for name in names:
        if names.count(name) > 1:
            _fail(name, "name used by more than one manifest")
    taken = {p.casefold(): "an existing image file" for p in existing_sources}
    taken_dirs = {d.casefold() for d in existing_directories}
    file_ancestors = {a.casefold() for p in existing_sources for a in _ancestors(p)}
    rows = []
    if config:
        rows = [entry for row in (*config.get("components", []), *config.get("optional_components", []))
                for entry in row.get("paths", []) if entry != FILE_PREFIX]
    for payload in loaded:
        name = payload["name"]
        paths = [f["path"] for f in payload["files"]] + [l["path"] for l in payload["links"]]
        for path in paths:
            folded = path.casefold()
            if folded in taken:
                _fail(name, f"{path} collides with {taken[folded]} (FAT names are case-insensitive)")
            if folded in taken_dirs or folded in file_ancestors:
                _fail(name, f"{path} collides with an existing image directory")
            for ancestor in _ancestors(path):
                if ancestor.casefold() in taken:
                    _fail(name, f"{path} lies below the file {ancestor}")
            taken[folded] = f"private payload {name}"
            file_ancestors.update(a.casefold() for a in _ancestors(path))
        for path in (f["path"] for f in payload["files"]):
            hit = next((entry for entry in rows if _component_entry(path, entry)), None)
            if hit:
                _fail(name, f"{path} falls in the Setup component entry {hit!r}")
    return loaded


def _shell_link(root=None):
    """The one CiukiOS .lnk v3 encoder of the build (scripts/q3a_demo.py shell_link)."""
    return _module("private_payloads_link", Path(__file__).resolve().parent / "q3a_demo.py").shell_link


def payloads(out_dir, existing_sources=(), existing_directories=(), config=None, root=ROOT, env=None):
    """(sources, directories, metadata) of every discovered private payload.
    Shortcuts are generated under out_dir (the image build's stage). With no
    manifest the result is ({}, set(), {}) and out_dir is not created."""
    manifests = discover(root, env)
    if not manifests:
        return {}, set(), {}
    loaded = plan(manifests, existing_sources, existing_directories, config)
    shell_link = _shell_link(root)
    folded_dirs = {d.casefold() for d in existing_directories}
    sources, directories, records = {}, set(), []
    out = Path(out_dir)
    for payload in loaded:
        name = payload["name"]
        own_dirs = set()
        for item in payload["files"]:
            sources[item["path"]] = item["source"]
            own_dirs.update(_ancestors(item["path"]))
        folder = out / name
        folder.mkdir(parents=True, exist_ok=True)
        for index, link in enumerate(payload["links"]):
            try:
                data = shell_link(link["label"], link["target"], link["directory"], arguments=link["arguments"],
                                  icon=link["icon"], icon_index=link["icon_index"])
            except ValueError as error:
                _fail(name, f"shortcut {link['label']!r}: {error}")
            host = folder / f"{link['kind']}-{index}.lnk"
            host.write_bytes(data)
            sources[link["path"]] = host
            own_dirs.update(_ancestors(link["path"]))
        added = sorted(d for d in own_dirs if d.casefold() not in folded_dirs)
        directories.update(own_dirs)
        folded_dirs.update(d.casefold() for d in own_dirs)
        records.append({"name": name, "files": [f["path"] for f in payload["files"]],
                        "start_menu": [l["path"] for l in payload["links"] if l["kind"] == "start_menu"],
                        "desktop": [l["path"] for l in payload["links"] if l["kind"] == "desktop"],
                        "directories": added})
    return sources, directories, {METADATA_KEY: records}


def install(sources, directories, metadata, out_dir, config=None, root=ROOT, env=None):
    """scripts/build_image.py build_with_stage: add the private payloads to the
    build's maps in place. Returns the case-folded image paths of the private
    files and shortcuts (empty: nothing was changed)."""
    try:
        extra, extra_dirs, extra_meta = payloads(out_dir, sources, directories, config, root, env)
    except PrivatePayloadError as error:
        raise SystemExit(str(error))
    if not extra:
        return frozenset()
    # Private catalogue and objects carry the same provenance as their links.
    shell_links = _module("private_shell_links", Path(__file__).resolve().parent / "shell_links.py")
    shell_links.stage(extra, extra_dirs, Path(out_dir) / "shell-links", private=True)
    sources.update(extra)
    directories.update(extra_dirs)
    metadata.update(extra_meta)
    return frozenset(path.casefold() for path in extra)


def mark(records, private_paths):
    """Set "private": true on every record (payload, stripped ELF) of a private path."""
    for record in records:
        if record["path"].casefold() in private_paths:
            record["private"] = True
    return records


def private_paths(manifest):
    """Case-folded image paths of the private records of a build/CD manifest."""
    found = set()
    for key in ("payloads", "native_elf"):
        found.update(r["path"].casefold() for r in manifest.get(key) or [] if r.get("private"))
    found.update(r["path"].casefold() for r in (manifest.get("boot_image") or {}).get("files", []) if r.get("private"))
    for record in manifest.get(METADATA_KEY) or []:
        found.update(p.casefold() for key in ("files", "start_menu", "desktop") for p in record.get(key, []))
    return found


def private_directories(manifest):
    """Case-folded directories that only private payloads created."""
    return {d.casefold() for record in manifest.get(METADATA_KEY) or [] for d in record.get("directories", [])}


def found(manifest):
    """True when an image, CD or update manifest carries private payloads."""
    return bool(manifest.get(METADATA_KEY) or private_paths(manifest))


def refuse(manifest, what):
    """Release assembly: private payloads never leave this workstation."""
    if found(manifest):
        raise SystemExit(f"{what} contains private payloads ({METADATA_KEY}); a release never carries them. "
                         f"Rebuild the image with {ENV}={DISABLED} (or without manifests in {DEFAULT_DIR}/).")

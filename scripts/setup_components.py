"""Private Windows Setup catalogue, derived from the actual payload manifest.

No builds and no discovery of untracked files. The ISO's COMPONEN directory
uses numbered 8.3 names because the installed OS mounts the ISO, not its
El Torito FAT image. SPDX-License-Identifier: MIT
"""
import hashlib
import importlib.util
from pathlib import Path

CATALOG = "/system/SETUP.LST"
NATIVE_CATALOG = "/System/Assets/native-layout/SETUP.LST"
# fx-cdfit: ISO records share these files' blocks inside CIUKBOOT.IMG.
SHARED_BOOT_PATHS = ("/System/dos/UNIFIED.IMG",)


def native_catalogue(data, payload_map, optional_records=()):
    """Detached Setup projection, used only after layout qualification.

    Classify components with the old builder catalogue first. Only paths
    whose size/hash match the staged builder map can change. No scan of the
    installed system, user paths or new optional-component discovery.
    """
    spec=importlib.util.spec_from_file_location('setup_native_payloads',Path(__file__).with_name('native_layout_payloads.py'))
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    mapping = module.read_manifest(payload_map)
    rows = {}
    for row in mapping['files']:
        if set(row) != {'source', 'target', 'folder_id', 'bytes', 'sha256'} or row['source'].casefold() in rows:
            raise ValueError('malformed/duplicate payload projection')
        rows[row['source'].casefold()] = row
    for record in optional_records:
        path=record['path']
        if path.casefold() in rows:
            raise ValueError('optional payload collides with installed projection')
        ident,target=module.destination(path)
        rows[path.casefold()]=dict(source=path,target=target,folder_id=ident,
                                  bytes=record['size'],sha256=record['sha256'])
    lines = data.decode('ascii').splitlines()
    if not lines or lines[0] != 'CIUKICMP1':
        raise ValueError('unsupported Setup catalogue')
    targets, projected = set(), {}
    for i, line in enumerate(lines):
        fields = line.split('\t')
        if fields[0] == 'U':
            # fx-safedisc round 8: a user-data record names an F record's
            # destination; it follows the same projection.
            if len(fields) != 3 or fields[2].casefold() not in projected:
                raise ValueError('malformed Setup user-data record')
            fields[2] = projected[fields[2].casefold()]; lines[i] = '\t'.join(fields)
            continue
        if fields[0] != 'F':
            continue
        if len(fields) != 6:
            raise ValueError('malformed Setup file record')
        row = rows.get(fields[5].casefold())
        if row is None or str(row['bytes']) != fields[3] or row['sha256'] != fields[4]:
            raise ValueError('stale Setup payload projection')
        target = row['target']
        if (not isinstance(target, str) or not target.startswith('/') or len(target) >= 250 or
                any(c in target for c in '\r\n\t\\:') or
                any(p in ('', '.', '..') for p in target[1:].split('/')) or target.casefold() in targets):
            raise ValueError('unsafe/colliding Setup destination')
        targets.add(target.casefold()); projected[fields[5].casefold()] = target
        fields[5] = target; lines[i] = '\t'.join(fields)
    return ('\n'.join(lines)+'\n').encode('ascii')


def matches(path, entry):
    path, entry = path.casefold(), entry.casefold()
    return path.startswith(entry) if entry.endswith("/") else path == entry


def user_data(row):
    """fx-safedisc round 8: a row's user-data files (WIN.INI).

    Windows 98 Setup creates WIN.INI and programs then edit it (Resource Kit
    wrkc31_3.htm, wrkc25_5.htm); System File Checker cannot restore such
    Setup-created INI files (wrkc27_2.htm, "More Information about System
    File Checker"). A user-data file is a catalogue file installed when
    absent, never verified and never removed. Exact file paths only, each
    inside one of the row's own paths.
    """
    paths = row.get("user_data", [])
    if (not isinstance(paths, list) or not all(isinstance(p, str) for p in paths) or
            len({p.casefold() for p in paths}) != len(paths)):
        raise ValueError("invalid optional user data: " + row["id"])
    for path in paths:
        if (not path.startswith("/") or path.endswith("/") or "*" in path or
                len(path) >= 250 or any(c in path for c in "\r\n\t\\:") or
                any(p in ("", ".", "..") for p in path[1:].split("/")) or
                not any(matches(path, entry) for entry in row["paths"])):
            raise ValueError("invalid optional user data: " + str(path))
    return {p.casefold() for p in paths}


def catalogue(config, payloads):
    rows = config["optional_components"]
    if len(rows) > 16 or len({r["id"] for r in rows}) != len(rows):
        raise ValueError("optional component count or duplicate id")
    by_id = {r["id"]: r for r in rows}
    def visit(ident, seen):
        if ident not in by_id or ident in seen:
            raise ValueError("missing or circular optional dependency: " + ident)
        for dep in by_id[ident].get("requires", []):
            visit(dep, seen | {ident})
    for ident in by_id:
        visit(ident, set())
    kept = {r["id"]: user_data(r) for r in rows}
    files, selected, verified = [], set(), set()
    for record in sorted(payloads, key=lambda r: r["path"].casefold()):
        owners = [r for r in rows if any(matches(record["path"], p) for p in r["paths"])]
        if len(owners) > 1:
            raise ValueError("overlapping optional component: " + record["path"])
        if not owners:
            continue
        row = owners[0]
        selected.add(row["id"])
        if record["path"].casefold() not in kept[row["id"]]:
            verified.add(row["id"])
        files.append((row["id"], f"F{len(files):07d}.BIN", record))
    if selected - verified:
        # Control Panel lists a row by its verified files; user data alone
        # would make an empty, unremovable row.
        raise ValueError("optional component has only user data: " + ", ".join(sorted(selected - verified)))
    # fx-safedisc round 9 (review N2): a row in the catalogue carries every
    # user-data file it declares. A declared path without its payload would
    # leave no U record, and a payload that came back would then be verified
    # and removed as an ordinary file: refuse the drift instead.
    carried = {}
    for ident, _, record in files:
        carried.setdefault(ident, set()).add(record["path"].casefold())
    for ident in sorted(selected):
        missing = [p for p in by_id[ident].get("user_data", []) if p.casefold() not in carried[ident]]
        if missing:
            raise ValueError("optional user data has no payload: " + ident + " " + ", ".join(missing))
    if len(files) > 16384:
        raise ValueError("optional file count")
    lines = ["CIUKICMP1"]
    for row in rows:
        if row["id"] in selected:
            if (not row["id"] or len(row["id"]) >= 32 or len(row["title"]) >= 96 or
                    len(row["description"]) >= 256 or any(c in "\r\n\t" for field in
                    (row["id"], row["title"], row["description"]) for c in field)):
                raise ValueError("invalid optional component metadata")
            lines.append("\t".join(("C", row["id"], row["title"], row["description"])))
    for row in rows:
        if row["id"] not in selected:
            continue
        warning = row.get("warning", "")
        if len(warning) >= 256 or any(c in warning for c in "\r\n\t"):
            raise ValueError("invalid optional warning")
        if warning:
            lines.append("\t".join(("W", row["id"], warning)))
        for dep in row.get("requires", []):
            if dep not in selected:
                raise ValueError("optional dependency has no payload: " + dep)
            lines.append("\t".join(("D", row["id"], dep)))
    for ident, source, record in files:
        path = record["path"]
        if not path.startswith("/") or any(c in path for c in "\r\n\t\\:") or any(p in ("", ".", "..") for p in path[1:].split("/")):
            raise ValueError("unsafe optional payload path")
        if (len(path) >= 250 or type(record["size"]) is not int or not 0 <= record["size"] <= 0xffffffff or
                len(record["sha256"]) != 64 or any(c not in "0123456789abcdef" for c in record["sha256"])):
            raise ValueError("invalid optional payload size, path length or digest")
        lines.append("\t".join(("F", ident, source, str(record["size"]), record["sha256"], path)))
    # U records follow every F record, so F numbering and SFC.CMP's bit
    # indices are unchanged; the kernel's component job ignores them.
    for ident, source, record in files:
        if record["path"].casefold() in kept[ident]:
            lines.append("\t".join(("U", ident, record["path"])))
    return ("\n".join(lines) + "\n").encode("ascii"), files


def digest(source):
    h = hashlib.sha256()
    with Path(source).open("rb") as stream:
        for block in iter(lambda: stream.read(65536), b""):
            h.update(block)
    return h.hexdigest()


def stage(config, sources, folder, *, optional_records=()):
    records = [{"path": p, "size": Path(s).stat().st_size,
                "sha256": digest(s)} for p, s in sources.items() if any(
                    matches(p, entry) for row in config["optional_components"] for entry in row["paths"])]
    records = with_optional_records(records, optional_records)
    data, files = catalogue(config, records)
    folder.mkdir(parents=True, exist_ok=True)
    output = folder / "SETUP.LST"
    output.write_bytes(data)
    sources[CATALOG] = output
    if optional_records:
        # Catalogue files normally start installed. CD-only records start
        # absent, so the first component scan must not report a torn job.
        absent={r['path'].casefold() for r in optional_records}
        state=bytearray(32+16384//8);state[:32]=hashlib.sha256(data).digest()
        for i,(_,_,record) in enumerate(files):
            if record['path'].casefold() in absent:state[32+i//8]|=1<<(i%8)
        status=folder/'SFC.CMP';status.write_bytes(state)
        sources['/System/SFC.CMP']=status
    payload_map=sources.get('/System/Assets/native-layout/payload-map.json')
    if payload_map is not None:
        detached=folder/'NATIVE.LST'
        detached.write_bytes(native_catalogue(data,Path(payload_map).read_bytes(),optional_records))
        sources[NATIVE_CATALOG]=detached


def with_optional_records(records, optional_records):
    records=list(records)
    folded={r['path'].casefold() for r in records}
    for record in optional_records:
        if record['path'].casefold() in folded:
            raise ValueError('CD-only optional payload already installed')
        folded.add(record['path'].casefold()); records.append(record)
    return records


def stage_cd(config, records, sources, folder, *, optional_sources=None, shared_boot_paths=()):
    optional_sources=optional_sources or {}
    extra=[dict(path=p,size=Path(s).stat().st_size,sha256=digest(s)) for p,s in optional_sources.items()]
    data, files = catalogue(config, with_optional_records(records,extra))
    installed = Path(sources[CATALOG]).read_bytes()
    if data != installed:
        raise ValueError("Windows Setup catalogue differs from the built payload manifest")
    target = folder / "COMPONEN"
    target.mkdir(parents=True, exist_ok=True)
    (target / "SETUP.LST").write_bytes(data)
    # Empty ISO entries get patched to verified ranges inside the boot image.
    # Return their real sources' logical paths for digest/read-back accounting.
    shared = {}
    selected = {p.casefold() for p in shared_boot_paths}
    for _, name, record in files:
        source=optional_sources.get(record['path'],sources.get(record['path']))
        if record['path'].casefold() in selected:
            if (record['path'] not in sources or record['path'] in optional_sources or
                    Path(source).stat().st_size != record['size'] or digest(source) != record['sha256']):
                raise ValueError('shared component differs from boot payload: ' + record['path'])
            (target / name).write_bytes(b'')
            shared['COMPONEN/' + name] = record['path']
        else:
            # Hard links avoid another local staging copy for ordinary files.
            (target / name).hardlink_to(Path(source).resolve())
    return shared

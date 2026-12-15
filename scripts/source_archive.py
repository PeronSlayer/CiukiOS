"""Deterministic solid corresponding-source archives; upstream archives stay intact."""
import io
import hashlib
import json
import lzma
from pathlib import Path, PurePosixPath
import stat
import tarfile
import zipfile

REFERENCE_MEMBER = "ciukios/config/source-archive-references.json"
PRESET = 9 | lzma.PRESET_EXTREME


def reference_bytes(references):
    return (json.dumps({"schema_version": 1, "files": references}, sort_keys=True,
                       indent=2) + "\n").encode()


def pinned_references(root, config, selected, read, available, objects=None):
    """Find byte-identical inputs in verified archives already on this CD.

    This never replaces modified files, patches or the preferred source with
    generated output. Archive names and member names are recorded explicitly
    so an offline recipient can reconstruct the build tree.
    """
    if not config["source_tree"].get("deduplicate_pinned"):
        return {}
    by_size = {}
    hashes = {}
    for path in sorted(selected):
        if objects is None:
            data = read(path)
            key = (len(data), hashlib.sha256(data).hexdigest())
            by_size.setdefault(len(data), True)
        else:
            # At release time Git already supplies the exact blob oracle.
            # Avoid spawning one cat-file process per source file.
            key = objects[path]
        hashes.setdefault(key, []).append(path)
    references = {}
    for name, archive_path in sorted(available.items()):
        spec = config["archives"].get(name, {})
        if spec.get("kind") != "pinned":
            continue
        pin = json.loads(read(spec["pin"]))
        for key in spec["key"].split("."):
            pin = pin[key]
        digest = hashlib.sha256()
        with Path(archive_path).open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
        if digest.hexdigest() != pin:
            raise ValueError(f"source reference archive {name}: SHA-256 differs from pin")

        def match(data, member=None):
            sha = hashlib.sha256(data).hexdigest()
            key = ((len(data), sha) if objects is None else
                   hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest())
            for path in hashes.get(key, ()):
                row = {"archive": name, "archive_sha256": pin, "sha256": sha, "size": len(data)}
                if member is not None:
                    row["member"] = member
                references.setdefault(path, row)

        if objects is not None or Path(archive_path).stat().st_size in by_size:
            match(Path(archive_path).read_bytes())
        if zipfile.is_zipfile(archive_path):
            with zipfile.ZipFile(archive_path) as archive:
                for entry in archive.infolist():
                    regular = stat.S_IFMT(entry.external_attr >> 16) in (0, stat.S_IFREG)
                    if regular and not entry.is_dir() and (objects is not None or entry.file_size in by_size):
                        if archive.namelist().count(entry.filename) != 1:
                            raise ValueError(f"duplicate pinned archive member: {name}:{entry.filename}")
                        match(archive.read(entry), entry.filename)
        else:
            with tarfile.open(archive_path, "r|*") as archive:
                seen = set()
                for entry in archive:
                    if entry.name in seen:
                        raise ValueError(f"duplicate pinned archive member: {name}:{entry.name}")
                    seen.add(entry.name)
                    if entry.isfile() and (objects is not None or entry.size in by_size):
                        match(archive.extractfile(entry).read(), entry.name)
    return dict(sorted(references.items()))


def restore(root, sources):
    """Restore referenced bytes only; never extract upstream paths onto disk."""
    root, sources = Path(root), Path(sources)
    manifest = json.loads((root / REFERENCE_MEMBER.removeprefix("ciukios/")).read_text())
    if manifest.get("schema_version") != 1:
        raise ValueError("unsupported source reference schema")
    groups = {}
    for path, row in manifest["files"].items():
        for name in (path, row["archive"]):
            if (not name or name == "." or "\\" in name or ":" in name
                    or PurePosixPath(name).is_absolute() or ".." in PurePosixPath(name).parts):
                raise ValueError("unsafe source reference path")
        if "/" in row["archive"] or row["mode"] not in ("0644", "0755"):
            raise ValueError("invalid source reference archive/mode")
        groups.setdefault(row["archive"], []).append((path, row))

    def install(path, row, data):
        if len(data) != row["size"] or hashlib.sha256(data).hexdigest() != row["sha256"]:
            raise ValueError("source reference member hash mismatch")
        target = root / path
        if target.is_symlink() or any(p.is_symlink() for p in target.parents):
            raise ValueError("source reference destination is a symlink")
        if target.exists() and target.read_bytes() != data:
            raise ValueError(f"source reference would overwrite changed file: {path}")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        target.chmod(int(row["mode"], 8))

    for name, rows in sorted(groups.items()):
        archive_path = sources / name
        with archive_path.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        if any(row["archive_sha256"] != digest for _, row in rows):
            raise ValueError("source reference archive hash mismatch")
        members = {}
        for path, row in rows:
            if "member" not in row:
                install(path, row, archive_path.read_bytes())
            else:
                members.setdefault(row["member"], []).append((path, row))
        if not members:
            continue
        if zipfile.is_zipfile(archive_path):
            with zipfile.ZipFile(archive_path) as archive:
                names = archive.namelist()
                for member, destinations in members.items():
                    if names.count(member) != 1:
                        raise ValueError("missing/duplicate source reference member")
                    data = archive.read(member)
                    for path, row in destinations:
                        install(path, row, data)
        else:
            with tarfile.open(archive_path, "r|*") as archive:
                for entry in archive:
                    if entry.name in members:
                        if not entry.isfile():
                            raise ValueError("source reference is not a regular file")
                        data = archive.extractfile(entry).read()
                        for path, row in members.pop(entry.name):
                            install(path, row, data)
            if members:
                raise ValueError("missing source reference member")


def write(output, entries, epoch):
    """entries: iterable of (archive path, bytes, executable), sorted by path."""
    with lzma.open(output, "wb", format=lzma.FORMAT_XZ,
                   preset=PRESET) as compressed:
        with tarfile.open(fileobj=compressed, mode="w|", format=tarfile.PAX_FORMAT) as archive:
            for name, data, executable in entries:
                info = tarfile.TarInfo(name)
                info.mode = 0o755 if executable else 0o644
                info.size = len(data)
                info.mtime = epoch
                archive.addfile(info, io.BytesIO(data))


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description="Restore source inputs from the CD's pinned archives")
    parser.add_argument("--restore", type=Path, required=True, help="extracted ciukios directory")
    parser.add_argument("--sources", type=Path, required=True, help="CD SOURCES directory")
    args = parser.parse_args()
    restore(args.restore, args.sources)

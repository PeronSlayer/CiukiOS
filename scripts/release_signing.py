"""Detached signatures for release checksum files; no keys are created here."""
import json
import os
from pathlib import Path
import re
import subprocess


DEFAULT_KEYRING_DIRECTORY = "legacy/local/release-signing/gnupg"


def configuration(root):
    record = json.loads((Path(root) / "config/release-signing.json").read_text())
    if record.get("schema_version") != 1:
        raise ValueError("unsupported release signing configuration")
    return record


def key_id(root):
    record = configuration(root)
    key = record.get("key_id")
    if key is not None and (not isinstance(key, str) or not re.fullmatch(r"(?:[0-9A-Fa-f]{40}|[0-9A-Fa-f]{64})", key)):
        raise ValueError("release signing key_id must be a full OpenPGP fingerprint")
    return key.upper() if key else None


def configured_keyring(record):
    directory = record.get("keyring_directory", DEFAULT_KEYRING_DIRECTORY)
    if not isinstance(directory, str) or not directory.strip() or "\0" in directory:
        raise ValueError("release signing keyring_directory must be a nonempty directory path")
    return directory


def keyring_directory(root):
    directory = configured_keyring(configuration(root))
    # Do not resolve/stat the private directory: previews must not access it.
    return Path(root).absolute() / directory


def private_keyring_roots(root, record=None):
    """Lexical package paths only; never inspect a signing home or its keys.

    Include both the built revision's home (record) and the active signing
    configuration. Absolute homes inside the repository also need a relative
    spelling; external homes are matched if their full path is archived.
    """
    root = Path(os.path.abspath(root))
    records = [record or {}]
    if (root / "config/release-signing.json").is_file():
        records.append(configuration(root))
    directories = {DEFAULT_KEYRING_DIRECTORY, ".gnupg"}
    directories.update(configured_keyring(row) for row in records)
    roots = set()
    for directory in directories:
        absolute = Path(os.path.abspath(root / directory))
        roots.add(absolute.as_posix().lstrip("/") or ".")
        if absolute.is_relative_to(root):
            roots.add(absolute.relative_to(root).as_posix())
    return sorted(roots)


def signing_command(sums, key, *, keyring_directory):
    return ["gpg", "--homedir", str(keyring_directory), "--batch", "--yes", "--local-user", key or "<owner-key-fingerprint>",
            "--detach-sign", "--armor", "--output", str(sums) + ".asc", str(sums)]


def verify(sums, key, run=subprocess.run, *, keyring_directory):
    signature = Path(str(sums) + ".asc")
    if not key or not signature.is_file() or signature.is_symlink():
        raise ValueError(f"unsigned release checksums: {sums}")
    result = run(["gpg", "--homedir", str(keyring_directory), "--batch", "--status-fd", "1", "--verify", str(signature), str(sums)],
                 check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    # VALIDSIG names the signing subkey first and its primary key last. Match
    # the configured fingerprint rather than accepting any key in the keyring.
    valid = [line.split()[2:] for line in result.stdout.splitlines()
             if line.startswith("[GNUPG:] VALIDSIG ")]
    if not any(key in (fields[0], fields[-1]) for fields in valid if fields):
        raise ValueError(f"checksum signature is not from configured key: {sums}")


def sign(sums, key, dry_run=False, run=subprocess.run, *, keyring_directory):
    sums = Path(sums)
    if not sums.is_file() or sums.is_symlink():
        raise ValueError(f"missing checksum input: {sums}")
    args = signing_command(sums, key, keyring_directory=keyring_directory)
    if dry_run:
        # Never invoke GnuPG, use the owner's keyring or leave a fake signature.
        return {"input": sums.name, "status": "planned", "command": args}
    if not key:
        raise ValueError("publication requires config/release-signing.json key_id and the owner's signing key")
    signature = Path(str(sums) + ".asc")
    signature.unlink(missing_ok=True)
    try:
        run(args, check=True)
        verify(sums, key, run, keyring_directory=keyring_directory)
    except Exception:
        signature.unlink(missing_ok=True)
        raise
    return {"input": sums.name, "status": "signed", "command": args}

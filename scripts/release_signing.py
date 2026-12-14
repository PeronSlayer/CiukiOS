"""Detached signatures for release checksum files; no keys are created here."""
import json
from pathlib import Path
import re
import subprocess


def key_id(root):
    record = json.loads((Path(root) / "config/release-signing.json").read_text())
    if record.get("schema_version") != 1:
        raise ValueError("unsupported release signing configuration")
    key = record.get("key_id")
    if key is not None and (not isinstance(key, str) or not re.fullmatch(r"(?:[0-9A-Fa-f]{40}|[0-9A-Fa-f]{64})", key)):
        raise ValueError("release signing key_id must be a full OpenPGP fingerprint")
    return key.upper() if key else None


def signing_command(sums, key):
    return ["gpg", "--batch", "--yes", "--local-user", key or "<owner-key-fingerprint>",
            "--detach-sign", "--armor", "--output", str(sums) + ".asc", str(sums)]


def verify(sums, key, run=subprocess.run):
    signature = Path(str(sums) + ".asc")
    if not key or not signature.is_file() or signature.is_symlink():
        raise ValueError(f"unsigned release checksums: {sums}")
    result = run(["gpg", "--batch", "--status-fd", "1", "--verify", str(signature), str(sums)],
                 check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    # VALIDSIG names the signing subkey first and its primary key last. Match
    # the configured fingerprint rather than accepting any key in the keyring.
    valid = [line.split()[2:] for line in result.stdout.splitlines()
             if line.startswith("[GNUPG:] VALIDSIG ")]
    if not any(key in (fields[0], fields[-1]) for fields in valid if fields):
        raise ValueError(f"checksum signature is not from configured key: {sums}")


def sign(sums, key, dry_run=False, run=subprocess.run):
    sums = Path(sums)
    if not sums.is_file() or sums.is_symlink():
        raise ValueError(f"missing checksum input: {sums}")
    args = signing_command(sums, key)
    if dry_run:
        # Never invoke GnuPG, use the owner's keyring or leave a fake signature.
        return {"input": sums.name, "status": "planned", "command": args}
    if not key:
        raise ValueError("publication requires config/release-signing.json key_id and the owner's signing key")
    signature = Path(str(sums) + ".asc")
    signature.unlink(missing_ok=True)
    try:
        run(args, check=True)
        verify(sums, key, run)
    except Exception:
        signature.unlink(missing_ok=True)
        raise
    return {"input": sums.name, "status": "signed", "command": args}

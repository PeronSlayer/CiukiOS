#!/usr/bin/env python3
"""fx-ota ssh: install the owner's and the lead's SSH public keys into a
CiukiOS trial configuration (docs/design/ciukios-update.md, SSH lane).

  ciuki_ssh_setup.py --stage build/f0/trial-stage [--key legacy/local/ssh/owner_ed25519.pub ...]
                     [--account CiukiAdministrator] [--standard-account CiukiUser --standard-key K.pub]
                     [--trial-cfg key=value ...]
  ciuki_ssh_setup.py --image build/f0/ciukios-trial.img [same options]

What it writes (never private keys; only *.pub files are read):
  System/Settings/SSH/<account>/authorized_keys   one key per line, OpenSSH format
  System/Settings/trial.cfg                        ssh=1 plus trial=1 and any --trial-cfg pairs
                                                   (merged into an existing file's lines)
With --stage the files land in a staging folder the lead copies into the
image; with --image they are written straight into the FAT32 volume of a
*copy* of the image with mtools (partition at LBA 2048). The canonical
build/f0/ciukios.img is never modified: pass a copy (the lead's prepare
step) or let --image-from copy it first.
SPDX-License-Identifier: GPL-2.0-only"""
from __future__ import annotations

import argparse
import base64
import hashlib
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_KEYS = (ROOT / "legacy/local/ssh/owner_ed25519.pub", ROOT / "legacy/local/ssh/lead_ed25519.pub")
PART_OFFSET = 2048 * 512
TRIAL_DEFAULTS = {"ssh": "1", "trial": "1"}


def read_public_key(path: Path) -> str:
    """One OpenSSH public key line; refuses anything that is not a public key."""
    text = path.read_text(encoding="ascii", errors="strict").strip()
    if "PRIVATE KEY" in text or "\n" in text:
        raise SystemExit(f"{path}: not a single OpenSSH public key line")
    parts = text.split()
    if len(parts) < 2 or not parts[0].startswith(("ssh-", "ecdsa-")):
        raise SystemExit(f"{path}: not an OpenSSH public key (expected 'ssh-ed25519 AAAA... comment')")
    try:
        blob = base64.b64decode(parts[1], validate=True)
    except ValueError as e:
        raise SystemExit(f"{path}: key blob is not base64: {e}") from e
    length = int.from_bytes(blob[:4], "big")
    if blob[4:4 + length].decode("ascii", "replace") != parts[0]:
        raise SystemExit(f"{path}: key type does not match its blob")
    return text


def fingerprint(line: str) -> str:
    blob = base64.b64decode(line.split()[1])
    return "SHA256:" + base64.b64encode(hashlib.sha256(blob).digest()).decode().rstrip("=")


def merge_trial(existing: str, values: dict[str, str]) -> str:
    lines = []
    seen = set()
    for raw in existing.splitlines():
        line = raw.rstrip("\r")
        key = line.split("=", 1)[0].strip() if "=" in line and not line.lstrip().startswith(("#", ";")) else None
        if key in values:
            lines.append(f"{key}={values[key]}")
            seen.add(key)
        else:
            lines.append(line)
    for key, value in values.items():
        if key not in seen:
            lines.append(f"{key}={value}")
    return "\n".join(lines) + "\n"


def stage_tree(stage: Path, accounts: dict[str, list[str]], trial: dict[str, str]) -> list[Path]:
    written = []
    for account, keys in accounts.items():
        folder = stage / "System/Settings/SSH" / account
        folder.mkdir(parents=True, exist_ok=True)
        path = folder / "authorized_keys"
        path.write_text("".join(k + "\n" for k in keys), encoding="ascii")
        written.append(path)
    settings = stage / "System/Settings"
    settings.mkdir(parents=True, exist_ok=True)
    cfg = settings / "trial.cfg"
    existing = cfg.read_text(encoding="ascii", errors="replace") if cfg.exists() else ""
    cfg.write_text(merge_trial(existing, trial), encoding="ascii")
    written.append(cfg)
    return written


def mtools(image: Path, *args: str, check=True, capture=False) -> subprocess.CompletedProcess:
    volume = f"{image}@@{PART_OFFSET}"
    return subprocess.run([args[0], "-i", volume, *args[1:]], check=check, capture_output=capture, text=True)


def write_image(image: Path, accounts: dict[str, list[str]], trial: dict[str, str]) -> None:
    for tool in ("mcopy", "mmd"):
        if not shutil.which(tool):
            raise SystemExit(f"{tool} (mtools) is required for --image")
    with tempfile.TemporaryDirectory(prefix="ciuki-ssh-") as tmp:
        stage = Path(tmp)
        existing = mtools(image, "mcopy", "-n", "::/System/Settings/trial.cfg", "-", check=False, capture=True)
        settings = stage / "System/Settings"
        settings.mkdir(parents=True)
        if existing.returncode == 0:
            (settings / "trial.cfg").write_text(existing.stdout, encoding="ascii")
        for path in stage_tree(stage, accounts, trial):
            relative = path.relative_to(stage)
            parent = "::/" + str(relative.parent).replace("\\", "/")
            for depth in range(1, len(relative.parent.parts) + 1):
                mtools(image, "mmd", "::/" + "/".join(relative.parent.parts[:depth]), check=False, capture=True)
            mtools(image, "mcopy", "-o", str(path), parent + "/")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--key", action="append", type=Path, help="public key file for the administrator account (repeatable)")
    parser.add_argument("--account", default="CiukiAdministrator", help="the administrator account that receives --key")
    parser.add_argument("--standard-account", help="a standard account that receives --standard-key (read-only shell)")
    parser.add_argument("--standard-key", action="append", type=Path, default=[])
    parser.add_argument("--trial-cfg", action="append", default=[], metavar="KEY=VALUE",
                        help="extra trial.cfg lines (update lane 6.1: update_confirm=manual, fatal_restart_seconds=30, ...)")
    parser.add_argument("--no-trial", action="store_true", help="write ssh=1 only, not trial=1")
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--stage", type=Path, help="staging folder (System/Settings/... is created under it)")
    target.add_argument("--image", type=Path, help="a copy of the FAT32 image to write with mtools")
    parser.add_argument("--image-from", type=Path, help="copy this image to --image first (never writes the source)")
    args = parser.parse_args()
    keys = args.key or [p for p in DEFAULT_KEYS if p.exists()]
    if not keys:
        raise SystemExit("no public keys: pass --key or create legacy/local/ssh/{owner,lead}_ed25519.pub")
    accounts = {args.account: [read_public_key(p) for p in keys]}
    if args.standard_account:
        if not args.standard_key:
            raise SystemExit("--standard-account needs --standard-key")
        accounts[args.standard_account] = [read_public_key(p) for p in args.standard_key]
    trial = dict(TRIAL_DEFAULTS)
    if args.no_trial:
        trial.pop("trial")
    for item in args.trial_cfg:
        if "=" not in item:
            raise SystemExit(f"--trial-cfg wants KEY=VALUE, got {item}")
        key, value = item.split("=", 1)
        trial[key.strip()] = value.strip()
    if args.stage:
        written = stage_tree(args.stage, accounts, trial)
    else:
        if args.image_from:
            if args.image.resolve() == args.image_from.resolve():
                raise SystemExit("--image must differ from --image-from")
            shutil.copyfile(args.image_from, args.image)
        if args.image.resolve() == (ROOT / "build/f0/ciukios.img").resolve():
            raise SystemExit("refusing to modify the canonical build/f0/ciukios.img; pass a copy")
        write_image(args.image, accounts, trial)
        written = [args.image]
    for account, lines in accounts.items():
        for line in lines:
            print(f"{account}: {line.split()[0]} {fingerprint(line)} {' '.join(line.split()[2:])}")
    print("trial.cfg: " + " ".join(f"{k}={v}" for k, v in trial.items()))
    for path in written:
        print(f"written {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

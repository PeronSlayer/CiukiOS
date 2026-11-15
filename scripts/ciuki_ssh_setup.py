#!/usr/bin/env python3
"""fx-ota ssh: install the owner's and the lead's SSH public keys into a
CiukiOS trial configuration (docs/design/ciukios-update.md, SSH lane).

  ciuki_ssh_setup.py --stage build/f0/trial-stage [--key legacy/local/ssh/owner_ed25519.pub ...]
                     [--account-uid 1000] [--trial-cfg key=value ...]
  ciuki_ssh_setup.py --image <trial image> [same options]

What it writes (never private keys; only ssh-ed25519 *.pub lines are read,
the server accepts no other key type):
  System/Settings/SSH/u<uid hex>/authorized_keys  one key per line, OpenSSH format
                                                   (uid 1000 = CiukiUser: u000003e8, the enabled administrator of a fresh image; 500 = CiukiAdministrator stays disabled)
  System/Settings/trial.cfg                        ssh=1 plus trial=1 and any --trial-cfg pairs
  (both under CiukiOS/System/Settings on a native-layout image: img53L)
                                                   (merged into an existing file's lines)
Only administrator accounts may log in (design D2/D4), so the keys always
belong to an administrator uid. With --stage the files land in a staging
folder the image preparation copies in; with --image they are written with
mtools into the FAT32 volume (partition at LBA 2048) of the trial image the
build chain produces for the hardware or a QEMU run, never into the canonical
build/f0/ciukios.img (refused) and never by copying a whole image here.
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
# The keys trial.cfg may hold (docs/design/ciukios-update.md 6.1): the kernel's
# update_trial_parse refuses any other key and then discards the whole file.
TRIAL_KEYS = ("ssh", "trial", "update_fallback_boots", "update_confirm", "fatal_restart_seconds", "boot_watchdog_seconds")


def read_public_key(path: Path) -> str:
    """One OpenSSH public key line; refuses anything that is not a public key."""
    text = path.read_text(encoding="ascii", errors="strict").strip()
    if "PRIVATE KEY" in text or "\n" in text:
        raise SystemExit(f"{path}: not a single OpenSSH public key line")
    parts = text.split()
    if len(parts) < 2 or parts[0] != "ssh-ed25519":
        raise SystemExit(f"{path}: the CiukiOS server accepts ssh-ed25519 keys only (DROPBEAR_RSA/ECDSA off); "
                         "expected 'ssh-ed25519 AAAA... comment'")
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


def key_folder(uid: int) -> str:
    """The server's per-account folder: u<uid hex>, like the profile roots."""
    return f"u{uid:08x}"


# img53L: a native-layout volume (the layout marker below exists) keeps the
# machine settings physically in CiukiOS/System/Settings (contract folder 50);
# the logical /System/Settings the server and the kernel read is a view onto
# it, and the physical System/Settings of such a volume is a hidden legacy
# anchor nobody reads.
NATIVE_MARKER = "System/Update/NATIVE.LAY"
SETTINGS = {0: "System/Settings", 1: "CiukiOS/System/Settings"}


def stage_tree(stage: Path, accounts: dict[int, list[str]], trial: dict[str, str], layout: int = 0) -> list[Path]:
    written = []
    root = SETTINGS[layout]
    for uid, keys in accounts.items():
        folder = stage / root / "SSH" / key_folder(uid)
        folder.mkdir(parents=True, exist_ok=True)
        path = folder / "authorized_keys"
        path.write_text("".join(k + "\n" for k in keys), encoding="ascii")
        written.append(path)
    settings = stage / root
    settings.mkdir(parents=True, exist_ok=True)
    cfg = settings / "trial.cfg"
    existing = cfg.read_text(encoding="ascii", errors="replace") if cfg.exists() else ""
    cfg.write_text(merge_trial(existing, trial), encoding="ascii")
    written.append(cfg)
    return written


def mtools(image: Path, *args: str, check=True, capture=False) -> subprocess.CompletedProcess:
    volume = f"{image}@@{PART_OFFSET}"
    return subprocess.run([args[0], "-i", volume, *args[1:]], check=check, capture_output=capture, text=True)


def image_layout(image: Path) -> int:
    """1 when the volume carries the native layout marker, else 0."""
    probe = mtools(image, "mdir", "-b", "::/" + NATIVE_MARKER, check=False, capture=True)
    return 1 if probe.returncode == 0 else 0


def write_image(image: Path, accounts: dict[int, list[str]], trial: dict[str, str]) -> None:
    for tool in ("mcopy", "mmd"):
        if not shutil.which(tool):
            raise SystemExit(f"{tool} (mtools) is required for --image")
    layout = image_layout(image)
    with tempfile.TemporaryDirectory(prefix="ciuki-ssh-") as tmp:
        stage = Path(tmp)
        existing = mtools(image, "mcopy", "-n", f"::/{SETTINGS[layout]}/trial.cfg", "-", check=False, capture=True)
        settings = stage / SETTINGS[layout]
        settings.mkdir(parents=True)
        if existing.returncode == 0:
            (settings / "trial.cfg").write_text(existing.stdout, encoding="ascii")
        for path in stage_tree(stage, accounts, trial, layout):
            relative = path.relative_to(stage)
            parent = "::/" + str(relative.parent).replace("\\", "/")
            for depth in range(1, len(relative.parent.parts) + 1):
                mtools(image, "mmd", "::/" + "/".join(relative.parent.parts[:depth]), check=False, capture=True)
            mtools(image, "mcopy", "-o", str(path), parent + "/")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--key", action="append", type=Path, help="ssh-ed25519 public key file for the administrator account (repeatable)")
    parser.add_argument("--account-uid", type=int, default=1000, help="the administrator account uid (1000 = CiukiUser, enabled on a fresh image; 500 = CiukiAdministrator is disabled until an administrator enables it)")
    parser.add_argument("--trial-cfg", action="append", default=[], metavar="KEY=VALUE",
                        help="extra trial.cfg lines (update lane 6.1: update_confirm=manual, fatal_restart_seconds=30, ...)")
    parser.add_argument("--no-trial", action="store_true", help="write ssh=1 only, not trial=1")
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--stage", type=Path, help="staging folder (System/Settings/... is created under it)")
    parser.add_argument("--layout", type=int, choices=(0, 1), default=0,
                        help="--stage only: 1 stages CiukiOS/System/Settings for a native-layout image (--image detects it)")
    target.add_argument("--image", type=Path, help="the trial image (raw, FAT32 at LBA 2048) to write with mtools")
    args = parser.parse_args()
    keys = args.key or [p for p in DEFAULT_KEYS if p.exists()]
    if not keys:
        raise SystemExit("no public keys: pass --key or create legacy/local/ssh/{owner,lead}_ed25519.pub")
    if args.account_uid < 500 or args.account_uid == 501:
        raise SystemExit("--account-uid must be an administrator account (500 or a user uid), not SYSTEM or Guest")
    accounts = {args.account_uid: [read_public_key(p) for p in keys]}
    trial = dict(TRIAL_DEFAULTS)
    if args.no_trial:
        trial.pop("trial")
    for item in args.trial_cfg:
        if "=" not in item:
            raise SystemExit(f"--trial-cfg wants KEY=VALUE, got {item}")
        key, value = item.split("=", 1)
        if key.strip() not in TRIAL_KEYS:
            raise SystemExit(f"--trial-cfg {key.strip()}: trial.cfg accepts only {', '.join(TRIAL_KEYS)} (design 6.1)")
        trial[key.strip()] = value.strip()
    if args.stage:
        written = stage_tree(args.stage, accounts, trial, args.layout)
    else:
        if args.image.resolve() == (ROOT / "build/f0/ciukios.img").resolve():
            raise SystemExit("refusing to modify the canonical build/f0/ciukios.img; pass the chain's trial image")
        write_image(args.image, accounts, trial)
        written = [args.image]
    for uid, lines in accounts.items():
        for line in lines:
            print(f"uid {uid} ({key_folder(uid)}): {line.split()[0]} {fingerprint(line)} {' '.join(line.split()[2:])}")
    print("trial.cfg: " + " ".join(f"{k}={v}" for k, v in trial.items()))
    for path in written:
        print(f"written {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

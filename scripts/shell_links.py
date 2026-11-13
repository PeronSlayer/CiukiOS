"""Builder-owned shared links for the privileged boot installer.

Objects and manifests live in an existing cup=1/2 INCLUDE root. Shell path
names are UTF-8 manifest data, never update-agent paths. No folder discovery
on the installed machine can grant ownership.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
from pathlib import Path

ROOT = "/System/Assets/shell-links"
MAX_LINKS = 256
MAX_PATH_BYTES = 740  # leaves room for C:/Windows/ and VFS's terminator


def relative(path):
    folded = path.casefold()
    for prefix, result, depth in (("/windows/desktop/", "Desktop/", 1),
                                  ("/windows/start menu/programs/", "Start Menu/Programs/", 3)):
        if folded.startswith(prefix):
            tail = path[len(prefix):]
            parts = tail.split("/")
            if (len(parts) > depth or not tail.casefold().endswith(".lnk") or len(parts[-1]) <= 4
                    or any(not p or p in (".", "..") or p[0] == " " or p[-1] in " ."
                           or any(ord(c) < 32 or 127 <= ord(c) < 160 or c in '\\:*?"<>|~' for c in p) for p in parts)):
                raise ValueError(f"invalid builder shell path: {path}")
            name = result + tail
            if (len(name.encode("utf-8")) > MAX_PATH_BYTES or len("/Windows/" + name) > 259
                    or any(ord(c) >= 0xFFFE or 0xD800 <= ord(c) <= 0xDFFF for c in name)
                    or any(len(p) > 255 for p in parts)):
                raise ValueError(f"builder shell path too long: {path}")
            return name
    return None


def stage(sources, directories, out, *, private=False, selected=None):
    """Add one public/private catalogue and its objects to the build maps.

    selected is the explicit builder file set; private installation calls
    this before mixing its paths into the public map. Empty public catalogues
    are emitted too, permitting retirement of the previous link set.
    """
    group = "private" if private else "public"
    out = Path(out) / group
    records, added, seen = [], set(), set()
    for path in sorted(tuple(sources) if selected is None else selected, key=str.casefold):
        name = relative(path)
        if name is None:
            continue
        if name.casefold() in seen:
            raise ValueError(f"duplicate builder shell path: {path}")
        seen.add(name.casefold())
        data = sources[path].read_bytes()
        if not 0 < len(data) <= 4096:
            raise ValueError(f"builder shell link exceeds decoder bounds: {path}")
        digest = hashlib.sha256(data).hexdigest()
        dest = f"{ROOT}/{group}/{digest}.lnk"
        sources[dest] = sources[path]
        added.add(dest)
        records.append(f"{digest} {name}\n")
    other = sources.get(f"{ROOT}/{'public' if private else 'private'}.lst")
    other_count = len(other.read_bytes().splitlines()) if other else 0
    if len(records) + other_count > MAX_LINKS:
        raise ValueError("too many builder shell links")
    out.mkdir(parents=True, exist_ok=True)
    manifest = out / "links.lst"
    manifest.write_text("".join(records), encoding="utf-8")
    dest = f"{ROOT}/{group}.lst"
    sources[dest] = manifest
    added.add(dest)
    directories.update(("/System", "/System/Assets", ROOT, f"{ROOT}/{group}"))
    return frozenset(p.casefold() for p in added)

"""Small, synthetic installed games; no original game bytes or fixture Git writes."""
import hashlib
import json


def installed_fixture(root, count=1):
    titles, pins = [], []
    for i in range(count):
        ident = "fixture" + str(i)
        tree = root / "build/downloads/dos-titles" / (ident + "-installed")
        tree.mkdir(parents=True, exist_ok=True)
        files = {"GAME.EXE": b"MZ synthetic DOS fixture\n", "SOUND.CFG": b"port=220 irq=5\n",
                 "LICENSE.TXT": b"Synthetic fixture licence: freely redistributable.\n"}
        rows = []
        for name, data in files.items():
            (tree / name).write_bytes(data)
            rows.append({"path": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()})
        titles.append({"id": ident, "name": "Fixture " + str(i), "target": "FIX" + str(i),
                       "executable": "GAME.EXE", "terms_reviewed": True,
                       "installed": {"directory": str(tree.relative_to(root)), "files": rows}})
        pins.append({"id": ident, "sha256": "e" * 64, "status": "pinned", "licence": {
            "source": "fixture.zip!LICENSE.TXT", "sha256": rows[-1]["sha256"]}})
    for name, data in (("tests/dos-titles/games20.json", titles), ("config/dos-titles.json", pins)):
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps({"schema_version": 1, "titles": data}) + "\n")
    return titles, pins


def native_base_fixture(root, sources, *, moved_dos=False, games=True):
    """Canonical native Base, optionally pre-seeding moved Games replacements."""
    import native_layout_image

    # Distinct old bytes and read-only flags prove the Games files are replaced
    # at their physical destinations rather than installed beside stale copies.
    rows = [("/WINDOWS/FONTS/DejaVuSans.ttf", "font.ttf", b"Synthetic read-only font\n")]
    if games:
        rows += [
            ("/Windows/Start Menu/Programs/Games/FIX0.lnk", "old.lnk", b"Old shortcut\n"),
            ("/system/licenses/games/fixture0/LICENSE.TXT", "old-license.txt", b"Old notice\n")]
    for logical, name, data in rows:
        source = root / name
        source.write_bytes(data)
        sources[logical] = source
    _, directories, marker, report = native_layout_image.plan(sources, set())
    placed = report.pop("placed")
    if moved_dos:
        # A synthetic manifest override exercises both nested-image lookups and
        # the sidecar write without relying on today's pinned DOS placement.
        for name in ("UNIFIED.IMG", "UNIFIED.SHA"):
            placed["/system/dos/" + name] = "/CiukiOS/System/FixtureDOS/" + name
        directories.add("/CiukiOS/System/FixtureDOS")
    report.update(placement={k: v for k, v in placed.items() if k.casefold() != v.casefold()},
                  marker_sha256=hashlib.sha256(marker).hexdigest())
    return directories, marker, report

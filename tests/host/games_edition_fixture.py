"""Small, synthetic installed games; no original game bytes or fixture Git writes."""
import hashlib
import json


def installed_fixture(root, count=1):
    titles, pins = [], []
    for i in range(count):
        ident = "fixture" + str(i)
        tree = root / "build/downloads/dos-titles" / (ident + "-installed")
        tree.mkdir(parents=True, exist_ok=True)
        files = {"GAME.EXE": b"MZ synthetic DOS fixture\n", "SOUND.CFG": b"port=220 irq=7\n",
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

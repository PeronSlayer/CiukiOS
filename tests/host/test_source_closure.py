"""fx-isopkg: source closure fixtures have no dependency on package includes."""
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import source_closure as closure
import build_cd


class SourceClosureTests(unittest.TestCase):
    def tree(self):
        return {
            "scripts/build.py": b'''from pathlib import Path
import helper
ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "tests" / "host" / "proc"
data = (ROOT / "misc/photo.png").read_bytes()
for path in SRC.glob("*.asm"):
    consume(path)
config = ROOT / "config/fonts.json"
''',
            "scripts/helper.py": b'''from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
LOGO = ROOT / "assets/brand/ciuki-logo.png"
for folder in ("one", "two"):
    data = ROOT / f"third_party/{folder}/LICENSE"
''',
            "misc/photo.png": b"original",
            "assets/brand/ciuki-logo.png": b"approved",
            "tests/host/proc/payload.asm": b"payload",
            "tests/host/proc/new_payload.asm": b"new payload",
            "config/fonts.json": json.dumps({"font": "assets/fonts/upstream/font.ttf"}).encode(),
            "assets/fonts/upstream/font.ttf": b"font",
            "third_party/one/LICENSE": b"one",
            "third_party/two/LICENSE": b"two",
            "third_party/unused/secret.bin": b"not consumed",
            "legacy/local/private.zip": b"private",
        }

    def check(self, data, selected):
        return closure.check(data, data.__getitem__, selected, {}, {}, ("scripts/build.py",))

    def test_consumed_omission_is_found_independently(self):
        data = self.tree()
        for missing in ("misc/photo.png", "assets/brand/ciuki-logo.png", "tests/host/proc/payload.asm",
                        "assets/fonts/upstream/font.ttf", "scripts/helper.py", "third_party/two/LICENSE"):
            with self.subTest(missing=missing):
                result = self.check(data, set(data) - {missing, "legacy/local/private.zip"})
                self.assertTrue(any("missing build input: " + missing in f for f in result["findings"]))

    def test_new_glob_input_and_changed_recipe_are_found(self):
        data = self.tree()
        result = self.check(data, set(data) - {"tests/host/proc/new_payload.asm", "legacy/local/private.zip"})
        self.assertIn("tests/host/proc/new_payload.asm", "\n".join(result["findings"]))
        data["scripts/build.py"] += b'new = ROOT / "new-assets/new.png"\n'
        data["new-assets/new.png"] = b"new"
        result = self.check(data, set(data) - {"new-assets/new.png", "legacy/local/private.zip"})
        self.assertIn("new-assets/new.png", "\n".join(result["findings"]))

    def test_finite_loop_does_not_require_unrelated_vendor_data(self):
        data = self.tree()
        result = self.check(data, set(data) - {"third_party/unused/secret.bin", "legacy/local/private.zip"})
        self.assertEqual(result["findings"], [])

    def test_missing_import_is_caught_and_cycles_terminate(self):
        data = self.tree()
        data["scripts/helper.py"] += b"\nimport build\n"
        self.assertEqual(self.check(data, set(data) - {"legacy/local/private.zip"})["findings"], [])

    def test_private_and_inventory_local_only_members_are_refused(self):
        data = self.tree()
        data["third_party/owner-only/notes.txt"] = b"private"
        result = closure.check(data, data.__getitem__, set(data),
                               {"vendored": {"owner-only": {"local_only": True}}}, {}, ("scripts/build.py",))
        self.assertEqual(len(result["findings"]), 2)
        self.assertTrue(all("private/local-only" in f for f in result["findings"]))

    def test_inclusion_catalogue_does_not_supply_its_own_evidence(self):
        data = self.tree()
        data["scripts/build.py"] += b'config = ROOT / "config/cd-components.json"\n'
        data["config/cd-components.json"] = b'{"include": ["third_party/unused/"]}'
        result = self.check(data, set(data) - {"third_party/unused/secret.bin", "legacy/local/private.zip"})
        self.assertEqual(result["findings"], [])

    def test_consumed_download_archive_needs_a_source_pin(self):
        data = self.tree()
        path = "build/downloads/newlib/new-source.tar.gz"
        data["scripts/build.py"] += f'archive = ROOT / "{path}"\n'.encode()
        selected = set(data) - {"legacy/local/private.zip"}
        result = self.check(data, selected)
        self.assertIn("missing build archive: " + path, "\n".join(result["findings"]))
        result = closure.check(data, data.__getitem__, selected, {}, {}, ("scripts/build.py",),
                               {"NEW.TGZ": {"file": path, "kind": "pinned"}})
        self.assertEqual(result["findings"], [])
        self.assertEqual(result["build_archives"][0]["archives"], ["NEW.TGZ"])

    def test_root_filename_and_joinpath_are_not_silently_omitted(self):
        data = self.tree()
        data["scripts/build.py"] += b'open("build.cfg").read()\nfont = ROOT.joinpath("assets", "new-font.ttf")\n'
        data["build.cfg"] = b"configuration"
        data["assets/new-font.ttf"] = b"font"
        result = self.check(data, set(data) - {"build.cfg", "assets/new-font.ttf", "legacy/local/private.zip"})
        self.assertEqual(len(result["findings"]), 2)

    def test_cd_refuses_archive_declared_but_not_selected_for_medium(self):
        result = {"findings": [], "build_archives": [{"archives": ["NEEDED.TGZ"]}]}
        with patch.object(build_cd, "git", return_value=b"100644 " + b"a" * 40 + b" 0\tscripts/build.py\0"), \
             patch.object(closure, "repository_check", return_value=result):
            with self.assertRaisesRegex(ValueError, "build-input archives absent"):
                # Refuses before creating or reading any source archive.
                build_cd.source_tree_archive({"source_tree": {"include": ["scripts/"]}},
                                             Path("unused-fixture.txz"), 0, ["CIUKIOS.TXZ"])


if __name__ == "__main__":
    unittest.main()

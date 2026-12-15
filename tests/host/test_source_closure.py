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

    def test_glob_does_not_copy_its_directory_anchor(self):
        data = self.tree()
        data["tests/host/proc/uncompiled.bin"] = b"not an input"
        required = closure.discover(data, data.__getitem__, ("scripts/build.py",))
        self.assertIn("tests/host/proc/payload.asm", required)
        self.assertNotIn("tests/host/proc/uncompiled.bin", required)

    def test_dynamic_filename_preserves_its_literal_extension(self):
        data = {"scripts/build.py": b'base = dynamic_name()\nconsume(ROOT / "tests/specs" / base / (base + ".spec"))',
                "tests/specs/example/example.spec": b"required", "tests/specs/example/Makefile.in": b"not read"}
        required = closure.discover(data, data.__getitem__, ("scripts/build.py",))
        self.assertIn("tests/specs/example/example.spec", required)
        self.assertNotIn("tests/specs/example/Makefile.in", required)

    def test_output_archive_member_is_not_a_filesystem_input(self):
        data = {"scripts/build.py": b'info = tarfile.TarInfo("assets/svg/" + dynamic_name())\n'}
        self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_named_literal_loops_and_function_local_aliases(self):
        data = {"scripts/build.py": b'''ROOT = Path(__file__).resolve().parents[1]
NAMES = ("one.png", "two.png")
def wallpapers():
    folder = ROOT / "assets/wallpapers"
    for name in NAMES:
        consume(folder / name)
def fonts():
    folder = ROOT / "assets/fonts"
    for name in ("one.ttf",):
        consume(folder / name)
''', "assets/wallpapers/one.png": b"one", "assets/wallpapers/two.png": b"two",
                "assets/wallpapers/rejected.png": b"not selected", "assets/fonts/one.ttf": b"font"}
        result = self.check(data, set(data) - {"assets/wallpapers/two.png"})
        self.assertEqual(len(result["findings"]), 1)
        self.assertIn("missing build input: assets/wallpapers/two.png", result["findings"][0])
        required = closure.discover(data, data.__getitem__, ("scripts/build.py",))
        self.assertNotIn("assets/wallpapers/rejected.png", required)

    def test_unknown_loop_shadows_an_earlier_literal_loop(self):
        data = {"scripts/build.py": b'''def build():
    for source in ("unrelated.c",):
        compile(source)
    for source in catalogue():
        consume((ROOT / "assets/brand" / source).read_bytes())
''', "assets/brand/portrait.png": b"required"}
        result = self.check(data, {"scripts/build.py"})
        self.assertIn("missing build input: assets/brand/portrait.png", "\n".join(result["findings"]))

    def test_unresolved_dynamic_input_fails_closed(self):
        data = {"scripts/build.py": b'consume(ROOT / "assets/new" / dynamic_name())\n',
                "assets/existing/file.png": b"unrelated"}
        result = self.check(data, set(data))
        self.assertIn("unresolved build input: assets/new/*", "\n".join(result["findings"]))

    def test_unresolved_read_fails_closed(self):
        data = {"scripts/build.py": b'(ROOT / "assets/missing.png").read_bytes()\n'}
        self.assertIn("unresolved build input: assets/missing.png", "\n".join(self.check(data, set(data))["findings"]))

    def test_directory_read_by_helper_keeps_all_possible_members(self):
        data = {"scripts/build.py": b'hashes(ROOT / "assets/source")\n',
                "assets/source/input.dat": b"required", "assets/source/sub/other.dat": b"also required"}
        self.assertIn("missing build input: assets/source/input.dat",
                      "\n".join(self.check(data, set(data) - {"assets/source/input.dat"})["findings"]))

    def test_compiled_host_fixture_keeps_header_include_chain(self):
        data = {"scripts/build.py": b'run(["cc", "-I", "tests/include", "tests/host/main.c"])',
                "tests/host/main.c": b'#include "entry.h"\n',
                "tests/include/entry.h": b'#include "nested.h"\n',
                "tests/include/nested.h": b"required"}
        result = self.check(data, set(data) - {"tests/include/nested.h"})
        self.assertIn("missing build input: tests/include/nested.h", "\n".join(result["findings"]))

    def test_rglob_keeps_top_level_and_nested_inputs(self):
        data = {"scripts/build.py": b'for p in (ROOT / "tests/payloads").rglob("*.asm"): consume(p)',
                "tests/payloads/top.asm": b"top", "tests/payloads/sub/nested.asm": b"nested",
                "tests/payloads/host.log": b"unused"}
        required = closure.discover(data, data.__getitem__, ("scripts/build.py",))
        self.assertEqual(set(required), set(data) - {"tests/payloads/host.log"})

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

    def test_canonical_sdk_shell_wrapper_is_followed(self):
        root = Path(__file__).resolve().parents[2]
        for prefix in ("$TASK_ROOT", "${TASK_ROOT}", "$(ROOT)", "${ROOT}", "$ROOT"):
            with self.subTest(prefix=prefix):
                # The actual wrapper is the reviewed failure; exercise the
                # other supported root spellings without a separate entry point.
                wrapper = (root / "scripts/build_sdk.sh").read_bytes().replace(b"$TASK_ROOT/sdk", (prefix + "/sdk").encode())
                data = {
                    "Makefile": b"build-full: sdk\nsdk:\n\tbash scripts/build_sdk.sh\n",
                    "scripts/build_sdk.sh": wrapper,
                    "sdk/build_sdk.py": b'from pathlib import Path\nROOT = Path(__file__).resolve().parent.parent\nconsume(ROOT / "misc/sdk-only.txt")\n',
                    "misc/sdk-only.txt": b"required by SDK only",
                }
                result = closure.check(data, data.__getitem__, set(data) - {"misc/sdk-only.txt"}, {}, {}, ("Makefile",))
                self.assertIn("missing build input: misc/sdk-only.txt", "\n".join(result["findings"]))
                self.assertIn("sdk/build_sdk.py", result["recipes"])

    def test_json_derived_archive_is_independent_of_archive_inventory(self):
        # Match FreeType's pin() -> record["archive"] construction, with no
        # Makefile literal or full path elsewhere to hide a missed JSON suffix.
        data = {
            "sdk/freetype/build.py": b'''import json
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
def pin():
    return json.loads((ROOT / "config/pins.json").read_text())["freetype"]
def source():
    record = pin()
    alias = record
    archive = ROOT / "build/downloads/freetype" / alias["archive"]
    consume(archive)
''',
            "config/pins.json": b'{"freetype": {"archive": "from-json.tar.xz"}, "unused": {"archive": "unused.tar.xz"}}',
        }
        path = "build/downloads/freetype/from-json.tar.xz"
        archives = {"FTYPE.TXZ": {"file": path, "kind": "pinned"}}
        result = closure.check(data, data.__getitem__, set(data), {}, {}, ("sdk/freetype/build.py",), archives)
        self.assertEqual(result["findings"], [])
        self.assertEqual(result["build_archives"], [{"file": path, "archives": ["FTYPE.TXZ"], "status": "pinned source"}])
        result = closure.check(data, data.__getitem__, set(data), {}, {}, ("sdk/freetype/build.py",), {})
        self.assertIn("missing build archive: " + path, "\n".join(result["findings"]))

    def test_real_freetype_recipe_requires_ftype_pin(self):
        root = Path(__file__).resolve().parents[2]
        files = closure.git_tree(root)
        read = closure.reader(root, files)
        config = json.loads(read("config/cd-components.json"))
        inventory = json.loads(read("config/release-sources.json"))
        policy = json.loads(read("config/release-policy.json"))
        del config["archives"]["FTYPE.TXZ"]
        selected = {n for n in files if not any(closure.under(n, p) for p in closure.private_roots(inventory, policy))}
        result = closure.check(files, read, selected, inventory, policy,
                               ("sdk/freetype/build.py",), config["archives"])
        self.assertIn("missing build archive: build/downloads/freetype/freetype-2.13.3.tar.xz", "\n".join(result["findings"]))
        self.assertEqual(len(result["findings"]), 1)

    def test_real_ciukldr_include_chain_is_required(self):
        root = Path(__file__).resolve().parents[2]
        files = closure.git_tree(root)
        read = closure.reader(root, files)
        # Start from the real image recipe, without a broad src/ selection to
        # mask omitted assembler dependencies. convert.inc is nested in disk.inc.
        required = closure.discover(files, read, ("scripts/build_image.py",))
        for missing in ("disk.inc", "memory.inc", "convert.inc"):
            path = "src/boot/ciukldr/" + missing
            with self.subTest(missing=missing):
                self.assertTrue(path in required, "missing assembler dependency: " + path)
                result = closure.check(files, read, set(files) - {path}, {}, {},
                                       ("src/boot/ciukldr.asm",))
                self.assertIn("missing build input: " + path, "\n".join(result["findings"]))

    def test_nasm_relative_and_command_line_include_paths_and_cycles(self):
        for flags in ('"-I", "search/"', '"-Isearch/"', '"-i", "search/"', '"-isearch/"'):
            for command in (f'run(["nasm", {flags}, "src/main.asm"])',
                            f'run("nasm", {flags}, "src/main.asm")'):
                data = {"scripts/build.py": command.encode(),
                        "src/main.asm": b'%include "local.inc"\n%include "via-path.inc"\n',
                        "src/local.inc": b'%include "nested.inc"\n',
                        "src/nested.inc": b'%include "local.inc"\n',
                        "search/via-path.inc": b"db 1\n"}
                with self.subTest(command=command):
                    selected = {"scripts/build.py", "src/main.asm"}
                    result = self.check(data, selected)
                    for missing in set(data) - selected:
                        self.assertIn("missing build input: " + missing, "\n".join(result["findings"]))

    def test_nasm_shell_include_paths_are_followed(self):
        for flag in ('-I search/', '-Isearch/', '-i "search/"', '-i"search/"'):
            data = {"scripts/build.py": b'run("bash", "scripts/assemble.sh")',
                    "scripts/assemble.sh": f'nasm {flag} src/main.asm\n'.encode(),
                    "src/main.asm": b'%include "leaf.inc"\n',
                    "search/leaf.inc": b"db 1\n"}
            with self.subTest(flag=flag):
                result = self.check(data, set(data) - {"search/leaf.inc"})
                self.assertIn("missing build input: search/leaf.inc", "\n".join(result["findings"]))


if __name__ == "__main__":
    unittest.main()

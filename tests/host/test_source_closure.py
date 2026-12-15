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

    def test_root_glob_matches_are_required_and_absent_patterns_fail(self):
        for pattern in ('"*.bin"', 'pattern="*.bin"'):
            with self.subTest(pattern=pattern):
                data = {"scripts/build.py": f'for path in ROOT.glob({pattern}): open(path, "rb")'.encode(),
                        "payload.bin": b"required"}
                self.assertEqual(self.check(data, set(data))["findings"], [])
                self.assertIn("missing build input: payload.bin",
                              "\n".join(self.check(data, {"scripts/build.py"})["findings"]))
                del data["payload.bin"]
                self.assertIn("unresolved build input: *.bin",
                              "\n".join(self.check(data, set(data))["findings"]))

    def test_loop_path_expressions_resolve_and_validate_every_element(self):
        for iterable in ('[ROOT / "assets/missing.bin"]',
                         '(ROOT / "assets/missing.bin",)',
                         '{ROOT / "assets/missing.bin"}',
                         'paths'):
            with self.subTest(iterable=iterable):
                data = {"scripts/build.py": ('paths = [ROOT / "assets/missing.bin"]\n'
                        f'for path in {iterable}: open(path, "rb")').encode()}
                self.assertIn("unresolved build input: assets/missing.bin",
                              "\n".join(self.check(data, set(data))["findings"]))
                data["assets/missing.bin"] = b"now present"
                self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_path_expression_loop_rows_keep_correlated_targets(self):
        data = {"scripts/build.py": b'''rows = [(ROOT / "assets/one", "one.bin"), (ROOT / "assets/two", "two.bin")]
for folder, filename in rows:
    open(folder / filename, "rb")
''', "assets/one/one.bin": b"one", "assets/two/two.bin": b"two"}
        self.assertEqual(self.check(data, set(data))["findings"], [])
        del data["assets/two/two.bin"]
        self.assertIn("unresolved build input: assets/two/two.bin",
                      "\n".join(self.check(data, set(data))["findings"]))

    def test_aliased_keyword_containers_follow_all_reaching_definitions(self):
        for container in ('[ROOT / "assets/missing.bin"]',
                          '([ROOT / "assets/missing.bin"],)',
                          '{ROOT / "assets/missing.bin"}',
                          '{"source": ROOT / "assets/missing.bin"}'):
            for assignment in (f'paths = {container}',
                               f'paths = {container}\nalias = paths\npaths = alias',
                               f'paths = {container}\nif condition:\n    paths = [ROOT / "assets/present.bin"]',
                               f'if condition:\n    paths = {container}\nelse:\n    paths = [ROOT / "assets/present.bin"]'):
                with self.subTest(container=container, assignment=assignment):
                    data = {"scripts/build.py": (assignment + '\nconsume(sources=paths)').encode(),
                            "assets/present.bin": b"present"}
                    self.assertIn("unresolved build input: assets/missing.bin",
                                  "\n".join(self.check(data, set(data))["findings"]))
                    data["assets/missing.bin"] = b"now present"
                    self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_keyword_glob_patterns_validate_each_alternative(self):
        for helper in ('glob', 'rglob'):
            for pattern in ('"absent*.png"', '"*.txt" if condition else "absent*.png"'):
                with self.subTest(helper=helper, pattern=pattern):
                    data = {"scripts/build.py": f'(ROOT / "assets").{helper}(pattern={pattern})'.encode(),
                            "assets/readme.txt": b"unrelated"}
                    expected = "assets/" + ("**/" if helper == "rglob" else "") + "absent*.png"
                    self.assertIn("unresolved build input: " + expected,
                                  "\n".join(self.check(data, set(data))["findings"]))

    def test_unknown_glob_pattern_is_reported_even_when_directory_has_files(self):
        for pattern in ('unknown_pattern()', 'pattern=unknown_pattern()'):
            with self.subTest(pattern=pattern):
                data = {"scripts/build.py": f'(ROOT / "assets").glob({pattern})'.encode(),
                        "assets/readme.txt": b"a match cannot prove an unknown pattern"}
                self.assertIn("unresolved build input expression: unknown_pattern()",
                              "\n".join(self.check(data, set(data))["findings"]))

    def test_unknown_path_construct_is_reported_through_aliases_and_containers(self):
        for expression in ('(ROOT / "assets/present.bin").unknown_transform()',
                           'unknown_transform(ROOT / "assets/present.bin")',
                           '[unknown_transform(ROOT / "assets/present.bin")]',
                           '[ROOT / "assets/present.bin", unknown_transform()]',
                           'ROOT / "assets/present.bin" if condition else unknown_transform()'):
            with self.subTest(expression=expression):
                data = {"scripts/build.py": f'paths = {expression}\nalias = paths\nconsume(sources=alias)'.encode(),
                        "assets/present.bin": b"present"}
                self.assertIn("unresolved build input expression: alias",
                              "\n".join(self.check(data, set(data))["findings"]))

    def test_empty_or_unknown_explicit_read_bindings_are_findings(self):
        for prelude in ('path = unknown_transform()', 'path = []', 'path = ""',
                        'path = alias\nalias = path', 'for path in unknown_iterable():'):
            with self.subTest(prelude=prelude):
                consumer = '    open(path, "rb")' if prelude.startswith('for ') else 'open(path, "rb")'
                data = {"scripts/build.py": (prelude + '\n' + consumer).encode()}
                self.assertIn("unresolved build input expression: path",
                              "\n".join(self.check(data, set(data))["findings"]))

    def test_unknown_loop_alternative_cannot_disappear_beside_finite_rows(self):
        data = {"scripts/build.py": b'''paths = [ROOT / "assets/present.bin"] if condition else unknown_iterable()
for path in paths:
    open(path, "rb")
''', "assets/present.bin": b"present"}
        self.assertIn("unresolved build input expression: path",
                      "\n".join(self.check(data, set(data))["findings"]))

    def test_consumed_data_and_path_predicates_are_not_path_outputs(self):
        data = {"scripts/build.py": b'''consume((ROOT / "assets/present.bin").read_bytes())
consume(1 if (ROOT / "assets/present.bin").is_file() else 2)
consume([ROOT / "assets/present.bin", 123])
''', "assets/present.bin": b"present"}
        self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_helper_path_provenance_validates_inputs_outside_asset_frontiers(self):
        for path in ('misc/missing.bin', 'sdk/missing.c', 'payload.bin'):
            with self.subTest(path=path):
                data = {"scripts/build.py": f'paths = [ROOT / "{path}"]\nconsume(sources=paths)'.encode()}
                self.assertIn("unresolved build input: " + path,
                              "\n".join(self.check(data, set(data))["findings"]))
                data[path] = b"now present"
                self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_path_constructor_segments_and_unsupported_segment_unpacking(self):
        data = {"scripts/build.py": b'open(Path(ROOT, "assets", "missing.bin"), "rb")'}
        self.assertIn("unresolved build input: assets/missing.bin",
                      "\n".join(self.check(data, set(data))["findings"]))
        for expression in ('Path(*unknown_segments())', '(ROOT / "assets").glob()'):
            with self.subTest(expression=expression):
                data["scripts/build.py"] = f'open({expression}, "rb")'.encode()
                self.assertIn("unresolved build input expression:",
                              "\n".join(self.check(data, set(data))["findings"]))

    def test_unknown_output_open_is_exempt_and_root_file_read_is_invalid(self):
        data = {"scripts/build.py": b'open((ROOT / "assets/output.bin").unknown_transform(), "wb")'}
        self.assertEqual(self.check(data, set(data))["findings"], [])
        data["scripts/build.py"] = b'open(ROOT, "rb")'
        self.assertIn("unresolved build input: .",
                      "\n".join(self.check(data, set(data))["findings"]))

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

    def test_unresolved_open_and_helper_inputs_fail_closed(self):
        for expression in ('open(ROOT / "assets/missing.bin", "rb")',
                           '(ROOT / "assets/missing.bin").open("rb")',
                           'io.open(ROOT / "assets/missing.bin", mode="rb")',
                           'consume(ROOT / "assets/missing.bin")',
                           'consume(source=ROOT / "assets/missing.bin")',
                           'open(ROOT / "misc/missing.bin", "rb")',
                           'open("missing.cfg")',
                           'tarfile.open(ROOT / "assets/missing.tar", "r")',
                           'consume([ROOT / "assets/missing.bin"])',
                           'run(["cc", str(ROOT / "tests/missing.c")])'):
            with self.subTest(expression=expression):
                data = {"scripts/build.py": expression.encode()}
                self.assertIn("unresolved build input:", "\n".join(self.check(data, set(data))["findings"]))

    def test_explicit_file_read_cannot_resolve_to_a_directory(self):
        data = {"scripts/build.py": b'open(ROOT / "assets/folder", "rb")',
                "assets/folder/file.bin": b"a directory is not a readable file"}
        self.assertIn("unresolved build input: assets/folder",
                      "\n".join(self.check(data, set(data))["findings"]))

    def test_missing_bracketed_filename_is_not_excused_by_a_glob_match(self):
        data = {"scripts/build.py": b'consume(ROOT / "assets/font[1].ttf")',
                "assets/font1.ttf": b"a different filename"}
        self.assertIn("unresolved build input: assets/font[1].ttf",
                      "\n".join(self.check(data, set(data))["findings"]))

    def test_each_consumed_alternative_must_resolve(self):
        for consumer in ('consume(path)', 'path.read_bytes()', 'open(path, "rb")', 'path.open("rb")'):
            for choices in ('path = ROOT / ("assets/present.bin" if condition else "assets/missing.bin")',
                            'path = ROOT / ("assets/present.bin" or "assets/missing.bin")'):
                with self.subTest(consumer=consumer, choices=choices):
                    data = {"scripts/build.py": (choices + "\n" + consumer).encode(),
                            "assets/present.bin": b"present"}
                    self.assertIn("unresolved build input: assets/missing.bin",
                                  "\n".join(self.check(data, set(data))["findings"]))

    def test_finite_loop_rows_and_repeated_names_stay_correlated(self):
        data = {"scripts/build.py": b'''ROWS = (("one", "one.bin"), ("two", "two.bin"))
for folder, filename in ROWS:
    consume(ROOT / "assets" / folder / filename)
for module in ("one", "two"):
    (ROOT / "tests" / module / (module + ".c")).read_bytes()
''', "assets/one/one.bin": b"one", "assets/two/two.bin": b"two",
                "tests/one/one.c": b"one", "tests/two/two.c": b"two"}
        self.assertEqual(self.check(data, set(data))["findings"], [])
        for missing in ("assets/two/two.bin", "tests/two/two.c"):
            with self.subTest(missing=missing):
                incomplete = {p: b for p, b in data.items() if p != missing}
                self.assertIn("unresolved build input: " + missing,
                              "\n".join(self.check(incomplete, set(incomplete))["findings"]))

    def test_straight_line_reassignments_and_conditional_alternatives(self):
        data = {"scripts/build.py": b'''base = ROOT / "assets/one"
consume(base / "one.bin")
base = ROOT / "assets/two"
if condition:
    base = ROOT / "assets/three"
consume(base / "two.bin")
''', "assets/one/one.bin": b"one", "assets/two/two.bin": b"two",
                "assets/three/two.bin": b"three"}
        self.assertEqual(self.check(data, set(data))["findings"], [])
        del data["assets/three/two.bin"]
        self.assertIn("unresolved build input: assets/three/two.bin",
                      "\n".join(self.check(data, set(data))["findings"]))
        data["scripts/build.py"] = b'base = ROOT / "assets/one"; base = ROOT / "assets/two"; consume(base / "two.bin")'
        self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_conditional_arm_assignment_does_not_dominate_other_arm(self):
        data = {"scripts/build.py": b'''path = ROOT / "assets/missing.bin"
if condition:
    path = ROOT / "assets/present.bin"
else:
    open(path, "rb")
''', "assets/present.bin": b"present"}
        self.assertIn("unresolved build input: assets/missing.bin",
                      "\n".join(self.check(data, set(data))["findings"]))

    def test_exception_and_loop_assignments_keep_reaching_definitions(self):
        for body in ('''try:
    path = ROOT / "assets/present.bin"
except Exception:
    open(path, "rb")
''', '''try:
    risky()
except FirstError:
    path = ROOT / "assets/present.bin"
except SecondError:
    open(path, "rb")
''', '''try:
    path = ROOT / "assets/present.bin"
finally:
    open(path, "rb")
''', '''for item in items:
    path = ROOT / "assets/present.bin"
open(path, "rb")
''', '''while condition:
    path = ROOT / "assets/present.bin"
else:
    open(path, "rb")
''', '''for item in items:
    if condition:
        path = ROOT / "assets/present.bin"
    else:
        open(path, "rb")
'''):
            with self.subTest(body=body):
                data = {"scripts/build.py": ('path = ROOT / "assets/missing.bin"\n' + body).encode(),
                        "assets/present.bin": b"present"}
                self.assertIn("unresolved build input: assets/missing.bin",
                              "\n".join(self.check(data, set(data))["findings"]))

    def test_later_loop_assignment_can_reach_next_iteration_consumer(self):
        for header in ('for item in items:', 'while condition:'):
            with self.subTest(header=header):
                data = {"scripts/build.py": ('''path = ROOT / "assets/present.bin"
''' + header + '''
    open(path, "rb")
    path = ROOT / "assets/missing.bin"
''').encode(), "assets/present.bin": b"present"}
                self.assertIn("unresolved build input: assets/missing.bin",
                              "\n".join(self.check(data, set(data))["findings"]))

    def test_loop_target_reassignment_reaches_opposite_conditional_arm(self):
        data = {"scripts/build.py": b'''for path in ("assets/present.bin",):
    path = ROOT / "assets/missing.bin"
    if condition:
        path = ROOT / "assets/present.bin"
    else:
        open(path, "rb")
''', "assets/present.bin": b"present"}
        self.assertIn("unresolved build input: assets/missing.bin",
                      "\n".join(self.check(data, set(data))["findings"]))

    def test_loop_target_straight_line_reassignment_reaches_consumer(self):
        data = {"scripts/build.py": b'''for path in ("assets/present.bin",):
    path = ROOT / "assets/missing.bin"
    open(path, "rb")
''', "assets/present.bin": b"present"}
        self.assertIn("unresolved build input: assets/missing.bin",
                      "\n".join(self.check(data, set(data))["findings"]))

    def test_loop_target_reassignment_reaches_exception_handler(self):
        data = {"scripts/build.py": b'''for path in ("assets/present.bin",):
    path = ROOT / "assets/missing.bin"
    try:
        path = ROOT / "assets/present.bin"
    except Exception:
        open(path, "rb")
''', "assets/present.bin": b"present"}
        self.assertIn("unresolved build input: assets/missing.bin",
                      "\n".join(self.check(data, set(data))["findings"]))

    def test_loop_target_binding_and_conditional_assignment_both_reach_consumer(self):
        data = {"scripts/build.py": b'''for path in ("assets/initial.bin",):
    if condition:
        path = ROOT / "assets/assigned.bin"
    open(path, "rb")
''', "assets/initial.bin": b"initial", "assets/assigned.bin": b"assigned"}
        self.assertEqual(self.check(data, set(data))["findings"], [])
        for missing in ("assets/initial.bin", "assets/assigned.bin"):
            with self.subTest(missing=missing):
                incomplete = {p: b for p, b in data.items() if p != missing}
                self.assertIn("unresolved build input: " + missing,
                              "\n".join(self.check(incomplete, set(incomplete))["findings"]))

    def test_loop_target_binding_obeys_assignment_and_iteration_kills(self):
        for body in ('''    path = ROOT / "assets/missing.bin"
    path = ROOT / "assets/present.bin"
    open(path, "rb")
''', '''    open(path, "rb")
    path = ROOT / "assets/missing.bin"
'''):
            with self.subTest(body=body):
                data = {"scripts/build.py": ('path = ROOT / "assets/prior-missing.bin"\n'
                        'for path in ("assets/present.bin",):\n' + body).encode(),
                        "assets/present.bin": b"present"}
                self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_comprehension_binding_does_not_leak_into_loop_target(self):
        for iterable in ('("present.bin",)', 'catalogue()'):
            with self.subTest(iterable=iterable):
                data = {"scripts/build.py": ('''[path for path in ("comprehension-missing.bin",)]
for path in ''' + iterable + ''':
    open(ROOT / "assets" / path, "rb")
''').encode(), "assets/present.bin": b"present"}
                self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_keyword_containers_validate_each_nested_input(self):
        for argument in ('[ROOT / "assets/missing.bin"]',
                         '([ROOT / "assets/missing.bin"],)',
                         '{ROOT / "assets/missing.bin"}',
                         '[*[ROOT / "assets/missing.bin"]]'):
            with self.subTest(argument=argument):
                data = {"scripts/build.py": ('consume(sources=' + argument + ')').encode()}
                self.assertIn("unresolved build input: assets/missing.bin",
                              "\n".join(self.check(data, set(data))["findings"]))

    def test_loop_straight_line_reassignment_replaces_earlier_value(self):
        for suffix in ('', '    path = ROOT / "assets/later-missing.bin"\n'):
            data = {"scripts/build.py": ('''for item in items:
    path = ROOT / "assets/missing.bin"
    path = ROOT / "assets/present.bin"
    open(path, "rb")
''' + suffix).encode(), "assets/present.bin": b"present"}
            with self.subTest(suffix=suffix):
                self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_literal_read_metacharacters_require_exact_filename(self):
        for filename in ('missing?.bin', 'missing*.bin', 'missing[1].bin'):
            for consumer in ('open(path, "rb")', 'path.open("rb")', 'path.read_bytes()',
                             'path.read_text()', 'consume(path)'):
                with self.subTest(filename=filename, consumer=consumer):
                    path = 'assets/' + filename
                    data = {"scripts/build.py": (f'path = ROOT / "{path}"\n' + consumer).encode(),
                            "assets/missing1.bin": b"a different filename"}
                    self.assertIn("unresolved build input: " + path,
                                  "\n".join(self.check(data, set(data))["findings"]))
                    # A separate glob with identical spelling must not turn
                    # the literal read into a pattern through shared state.
                    data["scripts/build.py"] += f'\nconsume((ROOT / "assets").glob("{filename}"))'.encode()
                    self.assertIn("unresolved build input: " + path,
                                  "\n".join(self.check(data, set(data))["findings"]))
                    data[path] = b"the exact filename"
                    self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_explicit_glob_helpers_still_accept_patterns(self):
        for helper in ('glob', 'rglob'):
            data = {"scripts/build.py": f'for path in (ROOT / "assets").{helper}("missing?.bin"): open(path, "rb")'.encode(),
                    "assets/missing1.bin": b"matched"}
            with self.subTest(helper=helper):
                self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_unknown_fragments_do_not_turn_literal_fragments_into_patterns(self):
        data = {"scripts/build.py": b'consume(ROOT / "assets" / dynamic_name() / "file?.bin")',
                "assets/folder/file1.bin": b"wrong literal suffix"}
        self.assertIn("unresolved build input: assets/*/file?.bin",
                      "\n".join(self.check(data, set(data))["findings"]))
        data["assets/folder/file?.bin"] = b"exact literal suffix"
        self.assertEqual(self.check(data, set(data))["findings"], [])

    def test_output_open_is_not_a_source_read_but_mixed_modes_are(self):
        for opener in ('open(ROOT / "assets/output.bin", {mode})',
                       '(ROOT / "assets/output.bin").open({mode})'):
            with self.subTest(opener=opener):
                data = {"scripts/build.py": opener.format(mode='"wb"').encode()}
                self.assertEqual(self.check(data, set(data))["findings"], [])
                data["scripts/build.py"] = opener.format(mode='"rb" if condition else "wb"').encode()
                self.assertIn("unresolved build input: assets/output.bin",
                              "\n".join(self.check(data, set(data))["findings"]))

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

    def test_package_import_chain_and_initializers_are_required(self):
        data = {"scripts/build.py": b'from scripts.package import builtins\nbuiltins.build()\n',
                "scripts/package/__init__.py": b'from . import initialization\n',
                "scripts/package/initialization.py": b'initialized = True\n',
                "scripts/package/builtins.py": b'from . import fixture\n',
                "scripts/package/fixture.py": b'from .. import shared\n',
                "scripts/shared.py": b'consume(ROOT / "tests/host/payload.c")\n',
                "tests/host/payload.c": b"required"}
        self.assertEqual(self.check(data, set(data))["findings"], [])
        for missing in set(data) - {"scripts/build.py"}:
            with self.subTest(missing=missing):
                self.assertIn("missing build input: " + missing,
                              "\n".join(self.check(data, set(data) - {missing})["findings"]))

    def test_real_package_imports_retain_rtfm_build_inputs(self):
        root = Path(__file__).resolve().parents[2]
        files = closure.git_tree(root)
        required = closure.discover(files, closure.reader(root, files), ("apps/build_apps.py",))
        for path in ("scripts/win32/rtfm_fixture.py", "tests/host/win32/codecs/avi_layouts.py",
                     "tests/host/win16/app_fixtures.py", "tests/host/win16/apps/hello16.c"):
            with self.subTest(path=path):
                self.assertIn(path, required)

    def test_real_wallpaper_absent_from_file_universe_fails(self):
        root = Path(__file__).resolve().parents[2]
        files = closure.git_tree(root)
        missing = "assets/wallpapers/ciuki/Ciuk1.png"
        del files[missing]
        result = closure.check(files, closure.reader(root, files), set(files), {}, {}, ("scripts/build_image.py",))
        self.assertIn("unresolved build input: " + missing, "\n".join(result["findings"]))

    def test_conservative_frontiers_retain_generators_and_preferred_inputs(self):
        root = Path(__file__).resolve().parents[2]
        files = closure.git_tree(root)
        read = closure.reader(root, files)
        config = json.loads(read("config/cd-components.json"))
        self.assertNotIn("recipe_inputs", config["source_tree"])
        selected = closure.select(files, read, config)
        for prefix in ("tests/", "assets/", "third_party/DOSNavigator/", "third_party/audio/",
                       "third_party/ctmouse/", "third_party/doomgeneric/", "third_party/dosfsck/",
                       "third_party/freedos/", "third_party/jemm/", "third_party/nsis/",
                       "third_party/pointprint-roots/", "third_party/python-mako/", "third_party/wolf4sdl/",
                       "third_party/xf86-video-intel-2.21.15/", "third_party/xf86-video-ati-6.14.6/"):
            with self.subTest(prefix=prefix):
                self.assertIn(prefix, config["source_tree"]["include"])
                self.assertTrue({p for p in files if p.startswith(prefix)} <= selected)
        for path in ("assets/appearance/generate.py", "assets/maps/generate.py"):
            self.assertIn(path, selected)
        cursors = {p for p in files if p.startswith("assets/cursors/") and p.endswith(".svg")}
        self.assertEqual(len(cursors), 19)
        self.assertTrue(cursors <= selected)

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

    def test_cd_source_audit_is_advisory_including_archive_inferences(self):
        result = {"findings": ["unresolved expression"], "build_archives": [{"archives": ["NEEDED.TGZ"]}]}
        with patch.object(build_cd, "git", return_value=b"100644 " + b"a" * 40 + b" 0\tscripts/build.py\0"), \
             patch.object(closure, "repository_check", return_value=result), \
             patch.object(build_cd.source_archive, "pinned_references", return_value={}), \
             patch.object(build_cd.source_archive, "write") as write:
            build_cd.source_tree_archive({"source_tree": {"include": ["scripts/"]}},
                                         Path("unused-fixture.txz"), 0, ["CIUKIOS.TXZ"])
            write.assert_called_once()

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
        self.assertEqual([row for row in result["build_archives"]
                          if row["file"] == "build/downloads/freetype/freetype-2.13.3.tar.xz"],
                         [{"file": "build/downloads/freetype/freetype-2.13.3.tar.xz",
                           "archives": [], "status": "missing corresponding archive"}])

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

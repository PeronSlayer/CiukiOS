"""fx-privpayload: the generic private-payload hook of the image build
(docs/design/private-payloads.md). Dummy payloads under build/host only;
no image build, no QEMU.
SPDX-License-Identifier: GPL-2.0-only"""
from copy import deepcopy
import hashlib
import importlib.util
import inspect
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host"
sys.path.insert(0, str(ROOT / "scripts"))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


private = load("test_private_payloads_module", ROOT / "scripts/private_payloads.py")
image = load("test_private_payloads_image", ROOT / "scripts/build_image.py")
cd = load("test_private_payloads_cd", ROOT / "scripts/build_cd.py")
identity = load("test_private_payloads_identity", ROOT / "scripts/build_identity.py")
q3a = load("test_private_payloads_q3a", ROOT / "scripts/q3a_demo.py")
kernel_tests = load("test_private_payloads_kernel", ROOT / "tests/host/test_image_kernel.py")
CONFIG = json.loads((ROOT / "config/cd-components.json").read_text())
EXISTING = {"/Programs/desktop": None, "/Programs/files": None, "/system/VMM.ELF": None,
            "/WINDOWS/Desktop/Readme.lnk": None}
EXISTING_DIRS = {"/Programs", "/WINDOWS", "/WINDOWS/Desktop", "/WINDOWS/Start Menu", "/WINDOWS/Start Menu/Programs"}


def example_manifest(name="example-app", **changes):
    data = {
        "schema_version": 1,
        "name": name,
        "files": [{"source": "example", "path": f"/Programs/{name}"},
                  {"source": "example.ico", "path": f"/Programs/{name}.ico"}],
        "start_menu": [{"label": "Example Application", "folder": "", "target": f"/Programs/{name}", "arguments": "",
                        "directory": "/Programs", "icon": f"/Programs/{name}.ico", "icon_index": 0}],
        "desktop": [{"label": "Example Application", "target": f"/Programs/{name}", "arguments": "",
                     "directory": "/Programs", "icon": f"/Programs/{name}.ico", "icon_index": 0}],
    }
    data.update(changes)
    return data


def decode_link(data):
    """CiukiOS .lnk v3, field by field (apps/desktop/shell_link.h desk_link_decode)."""
    assert data[:8] == b"CIUKLNK3"
    show, icon_index, *lengths, hotkey = struct.unpack_from("<Ii5II", data, 8)
    fields, offset = [], 40
    for length in lengths:
        fields.append(data[offset:offset + length].decode("utf-8"))
        offset += length
    assert offset == len(data)
    return {"show": show, "icon_index": icon_index, "hotkey": hotkey,
            **dict(zip(("label", "target", "arguments", "directory", "icon"), fields))}


class Workspace(unittest.TestCase):
    def setUp(self):
        OUT.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix="private-payloads-", dir=OUT)
        self.addCleanup(self.temp.cleanup)
        self.work = Path(self.temp.name)
        self.root = self.work / "root"
        self.root.mkdir()
        self.stage = self.work / "stage"

    def payload(self, folder_name="example", manifest=None, parent=None):
        folder = (parent or self.root / "legacy/local/payloads") / folder_name
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "example").write_bytes(b"\x7fELF example program bytes")
        (folder / "example.ico").write_bytes(b"\0\0\1\0 example icon")
        (folder / "payload.json").write_text(json.dumps(manifest or example_manifest()))
        return folder

    def run_payloads(self, env=None, existing=EXISTING, directories=EXISTING_DIRS, config=CONFIG):
        # The shortcut encoder is scripts/q3a_demo.py of the real tree, whatever the root.
        return private.payloads(self.stage, existing, directories, config, root=self.root, env=env or {})


class RegressionTests(unittest.TestCase):
    def test_build_with_stage_calls_the_hook(self):
        """Fails on the code before fx-privpayload: no hook, no exclusion from SFC.LST/BUILD.TXT, no marks."""
        source = inspect.getsource(image.build_with_stage)
        self.assertIn("add_private_payloads(sources, directories, metadata, stage)", source)
        self.assertIn("stage_sfc(scratch / \"sfc\", sources, exclude=private_paths)", source)
        self.assertIn("exclude=private_paths)", source.split("stage_identity(", 1)[1].split("\n", 2)[1])
        self.assertIn("private_module().mark(payloads, private_paths)", source)
        self.assertIn("private_module().mark(metadata[\"native_elf\"], private_paths)", source)
        # The hook runs after every built-in payload and before the ELF strip.
        self.assertLess(source.index("soundfont_payloads("), source.index("add_private_payloads("))
        self.assertLess(source.index("add_private_payloads("), source.index("strip_payloads(sources, stage)"))


class DiscoveryTests(Workspace):
    def test_default_directory_absent_changes_nothing(self):
        self.assertEqual(private.discover(self.root, {}), [])
        self.assertEqual(self.run_payloads(), ({}, set(), {}))
        self.assertFalse(self.stage.exists())
        sources = {"/Programs/desktop": Path("/x")}
        directories = {"/Programs"}
        metadata = {"win32": {"x": 1}, "native_elf": []}
        before = deepcopy((sources, directories, metadata))
        result = private.install(sources, directories, metadata, self.stage, config=CONFIG, root=self.root, env={})
        self.assertEqual(result, frozenset())
        self.assertEqual((sources, directories, metadata), before)
        self.assertNotIn(private.METADATA_KEY, metadata)
        self.assertFalse(self.stage.exists())
        # An empty payload directory is the same as none.
        (self.root / "legacy/local/payloads").mkdir(parents=True)
        self.assertEqual(self.run_payloads(), ({}, set(), {}))

    def test_build_hook_without_manifest_adds_nothing(self):
        sources, directories = {"/Programs/desktop": Path("/x")}, {"/Programs"}
        metadata = {"native_elf": []}
        before = deepcopy((sources, directories, metadata))
        with patch.dict(os.environ, {private.ENV: str(self.work / "absent")}):
            self.assertEqual(image.add_private_payloads(sources, directories, metadata, self.stage), frozenset())
        self.assertEqual((sources, directories, metadata), before)
        self.assertFalse(self.stage.exists())

    def test_default_directory_and_symlinked_payload(self):
        outside = self.work / "elsewhere"
        self.payload("example-src", parent=outside)
        payloads = self.root / "legacy/local/payloads"
        payloads.mkdir(parents=True)
        (payloads / "example").symlink_to(outside / "example-src", target_is_directory=True)
        (payloads / ".disabled").mkdir()
        (payloads / ".disabled/payload.json").write_text("{}")
        (payloads / "no-manifest").mkdir()
        self.assertEqual(private.discover(self.root, {}), [payloads / "example/payload.json"])
        sources, _, metadata = self.run_payloads()
        self.assertEqual(sources["/Programs/example-app"], (outside / "example-src/example").resolve())
        self.assertEqual(metadata[private.METADATA_KEY][0]["name"], "example-app")

    def test_environment_override_and_none(self):
        custom = self.work / "custom"
        self.payload("one", parent=custom)
        self.payload("default")      # the default directory is ignored under the override
        manifests = private.discover(self.root, {private.ENV: str(custom)})
        self.assertEqual(manifests, [custom / "one/payload.json"])
        self.assertEqual(private.discover(self.root, {private.ENV: "relative"}), [])
        self.assertEqual(private.payload_directory(self.root, {private.ENV: "relative"}), self.root / "relative")
        for value in ("none", "NONE", " none "):
            self.assertIsNone(private.payload_directory(self.root, {private.ENV: value}))
            self.assertEqual(private.discover(self.root, {private.ENV: value}), [])
            self.assertEqual(self.run_payloads({private.ENV: value}), ({}, set(), {}))


class SchemaTests(Workspace):
    def refused(self, manifest=None, message="", existing=EXISTING, prepare=None, config=CONFIG):
        folder = self.payload(manifest=manifest)
        if prepare:
            prepare(folder)
        with self.assertRaisesRegex(private.PrivatePayloadError, message):
            self.run_payloads(existing=existing, config=config)
        shutil.rmtree(self.root / "legacy/local/payloads")

    def test_names(self):
        for name in ("Example", "-example", "example_app", "a" * 33, "", 7, "example app"):
            with self.subTest(name=name):
                self.refused(example_manifest(name=name) if isinstance(name, str) and name else {**example_manifest(), "name": name},
                             "name")
        self.refused({**example_manifest(), "schema_version": 2}, "schema_version")
        self.refused({**example_manifest(), "extra": 1}, "unknown keys")
        self.refused({k: v for k, v in example_manifest().items() if k != "files"}, "missing keys")
        self.refused(example_manifest(files=[], start_menu=[], desktop=[]), "no files and no shortcuts")

    def test_duplicate_names(self):
        self.payload("one")
        self.payload("two", manifest=example_manifest(files=[{"source": "example", "path": "/Programs/other"}],
                                                      start_menu=[], desktop=[]))
        with self.assertRaisesRegex(private.PrivatePayloadError, "more than one manifest"):
            self.run_payloads()

    def test_sources(self):
        def files(source):
            return example_manifest(files=[{"source": source, "path": "/Programs/example-app"}])
        for source, message in (("../example", "absolute or"), ("sub/../example", "absolute or"), ("/etc/hostname", "absolute or"),
                                ("./example", "absolute or"), ("missing", "not a regular file"), ("sub\\example", "relative"),
                                ("", "relative")):
            with self.subTest(source=source):
                self.refused(files(source), message)
        self.refused(files("folder"), "not a regular file", prepare=lambda f: (f / "folder").mkdir())
        # A symlinked source is followed to a regular file.
        target = self.work / "real-file"
        target.write_bytes(b"real")
        self.payload(manifest=files("linked"))
        (self.root / "legacy/local/payloads/example/linked").symlink_to(target)
        sources, _, _ = self.run_payloads()
        self.assertEqual(sources["/Programs/example-app"], target.resolve())

    def test_image_paths(self):
        for path, message in (("/system/example", "not a file below"), ("/WINDOWS/example", "not a file below"),
                              ("/Documents/example", "not a file below"), ("/programs/example", "not a file below"),
                              ("/Programs/", "not a file below"), ("/Programs/Installers/x/example", "installer store"),
                              ("/Programs/a/../b", "reserved name"), ("/Programs/a:b", "not allowed"),
                              ("/Programs/x" + "y" * 160, "printable ASCII"), ("/Programs/caf\u00e9", "printable ASCII"),
                              ("/Programs/trailing.", "trailing"), ("/Programs//double", "reserved name")):
            with self.subTest(path=path):
                self.refused(example_manifest(files=[{"source": "example", "path": path}]), message)

    def test_collisions(self):
        def files(*paths):
            return example_manifest(files=[{"source": "example", "path": p} for p in paths], start_menu=[], desktop=[])
        self.refused(files("/Programs/DESKTOP"), "collides with an existing image file")
        self.refused(files("/Programs/FILES"), "collides with an existing image file")
        self.refused(files("/Programs/x", "/Programs/X"), "collides with private payload")
        self.refused(files("/Programs/x", "/Programs/x/y"), "below the file")
        self.refused(files("/Programs/desktop/inner"), "below the file")
        self.refused(example_manifest(files=[{"source": "example", "path": "/Programs/x"}], start_menu=[],
                                      desktop=[{"label": "readme", "target": "/Programs/x"}]),
                     "collides with an existing image file")
        # Two payloads may not write the same file or shortcut.
        self.payload("one", manifest=files("/Programs/shared"))
        self.payload("two", manifest={**files("/Programs/SHARED"), "name": "other-app"})
        with self.assertRaisesRegex(private.PrivatePayloadError, "collides with private payload example-app"):
            self.run_payloads()
        shutil.rmtree(self.root / "legacy/local/payloads")
        # A Setup component row below /Programs/ (other than the system row's
        # /Programs/ itself) is refused: the file would join that component.
        config = deepcopy(CONFIG)
        config["optional_components"].append({"id": "example-row", "paths": ["/Programs/example-row/"]})
        self.refused(files("/Programs/example-row/tool"), "Setup component entry", config=config)
        self.refused(files("/Programs/tcc"), "collides|Setup component", existing={})

    def test_shortcuts(self):
        def link(**fields):
            record = {"label": "Example Application", "target": "/Programs/example-app", **fields}
            return example_manifest(start_menu=[record], desktop=[])
        for label in ("a/b", "a\\b", "a:b", "a*b", "a?b", 'a"b', "a<b", "a>b", "a|b", "tab\tlabel", "bell\x07",
                      "c1\u0085", " leading", "trailing ", "trailing.", "", ".", "x" * 64, "\u00e8" * 32):
            with self.subTest(label=label):
                self.refused(link(label=label), "label")
        for key, value, message in (("target", "Programs/example", "target"), ("target", "", "target"),
                                    ("target", "C:Programs", "target"), ("target", "/" + "x" * 259, "target"),
                                    ("directory", "relative", "directory"), ("icon", "icon.ico", "icon"),
                                    ("arguments", "a\nb", "arguments"), ("arguments", "x" * 1024, "arguments"),
                                    ("icon_index", True, "icon_index"), ("icon_index", "0", "icon_index"),
                                    ("icon_index", 2**31, "icon_index"), ("folder", "a/../b", "folder"),
                                    ("folder", "/Games", "folder"), ("folder", 3, "folder"), ("folder", "a/b/c", "deeper"),
                                    ("hotkey", 1, "unknown keys")):
            with self.subTest(key=key, value=value):
                self.refused(link(**{key: value}), message)
        # 63 UTF-8 bytes is the longest label; accented labels are allowed.
        self.payload(manifest=link(label="\u00e8" * 31 + "x", folder="Example Folder/Sub"))
        sources, directories, metadata = self.run_payloads()
        path = "/WINDOWS/Start Menu/Programs/Example Folder/Sub/" + "\u00e8" * 31 + "x.lnk"
        self.assertIn(path, sources)
        self.assertIn("/WINDOWS/Start Menu/Programs/Example Folder", directories)
        self.assertIn("/WINDOWS/Start Menu/Programs/Example Folder/Sub", directories)
        self.assertEqual(metadata[private.METADATA_KEY][0]["directories"],
                         ["/WINDOWS/Start Menu/Programs/Example Folder", "/WINDOWS/Start Menu/Programs/Example Folder/Sub"])


class ShortcutBytesTests(Workspace):
    def test_ciukigram_messaging_shell_entries(self):
        """Public dummy payload exercises the renamed menu/desktop catalogue labels."""
        manifest = example_manifest("telegram")
        for kind in ("start_menu", "desktop"):
            manifest[kind][0]["label"] = "CiukiGram Messaging"
        self.payload(manifest=manifest)
        sources, _, metadata = self.run_payloads()
        paths = ("/WINDOWS/Start Menu/Programs/CiukiGram Messaging.lnk",
                 "/WINDOWS/Desktop/CiukiGram Messaging.lnk")
        for path in paths:
            record = decode_link(sources[path].read_bytes())
            self.assertEqual(record["label"], "CiukiGram Messaging")
            self.assertEqual(record["target"], "/Programs/telegram")
        self.assertEqual(metadata[private.METADATA_KEY][0]["start_menu"], [paths[0]])
        self.assertEqual(metadata[private.METADATA_KEY][0]["desktop"], [paths[1]])
        self.assertFalse(any("Unofficial Telegram" in path for path in sources))

    def test_q3a_bytes_unchanged(self):
        """The generalised encoder keeps the earlier output for the existing call."""
        fields = [b"Read Me", b"C:\\Programs\\x\\README.txt", b"", b"C:\\Programs\\x", b""]
        expected = b"CIUKLNK3" + struct.pack("<Ii5II", 1, 0, *map(len, fields), 0) + b"".join(fields)
        self.assertEqual(q3a.shell_link("Read Me", "C:\\Programs\\x\\README.txt", "C:\\Programs\\x"), expected)

    def test_shortcut_fields(self):
        manifest = example_manifest()
        manifest["start_menu"][0].update(arguments="--example \"quoted arg\"", icon_index=-3, folder="Example Folder")
        manifest["desktop"][0].update(target="C:\\Programs\\example-app", directory="C:\\Programs", icon="C:\\Programs\\example-app.ico",
                                      icon_index=2)
        self.payload(manifest=manifest)
        sources, _, _ = self.run_payloads()
        start = sources["/WINDOWS/Start Menu/Programs/Example Folder/Example Application.lnk"]
        desktop = sources["/WINDOWS/Desktop/Example Application.lnk"]
        self.assertTrue(self.stage in start.parents and self.stage in desktop.parents, "staged, never in the payload folder")
        self.assertEqual(decode_link(start.read_bytes()), {
            "show": 1, "icon_index": -3, "hotkey": 0, "label": "Example Application", "target": "/Programs/example-app",
            "arguments": "--example \"quoted arg\"", "directory": "/Programs", "icon": "/Programs/example-app.ico"})
        self.assertEqual(decode_link(desktop.read_bytes()), {
            "show": 1, "icon_index": 2, "hotkey": 0, "label": "Example Application", "target": "C:\\Programs\\example-app",
            "arguments": "", "directory": "C:\\Programs", "icon": "C:\\Programs\\example-app.ico"})
        compiler = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
        if not compiler:
            self.skipTest("no C compiler for the desktop's own decoder")
        binary = self.work / "link_decode"
        subprocess.run([compiler, "-std=gnu11", "-O1", "-Wall", "-Werror", "-I", str(ROOT / "apps/desktop"),
                        "-I", str(ROOT / "src/kernel/include"), str(ROOT / "tests/host/private_payloads/link_decode.c"),
                        "-o", str(binary)], check=True, capture_output=True)
        for path in (start, desktop):
            fields = decode_link(path.read_bytes())
            lines = subprocess.run([str(binary), str(path)], capture_output=True, text=True, check=True).stdout.split("\n")
            self.assertEqual(lines[:4], ["valid", str(fields["show"]), str(fields["icon_index"]), "0"])
            self.assertEqual([bytes.fromhex(l).decode() for l in lines[4:9]],
                             [fields[k] for k in ("label", "target", "arguments", "directory", "icon")])


class RecordTests(Workspace):
    def test_metadata_records_and_marks(self):
        elf = kernel_tests.fixture_kernel(0x3000)
        folder = self.payload()
        (folder / "example").write_bytes(elf)
        sources = {name: self.work / name.strip("/").replace("/", "_") for name in ("/Programs/desktop", "/system/VMM.ELF")}
        for path in sources.values():
            path.write_bytes(b"public")
        directories = set(EXISTING_DIRS)
        metadata = {"native_elf": []}
        paths = private.install(sources, directories, metadata, self.stage, config=CONFIG, root=self.root, env={})
        original_paths = frozenset({"/programs/example-app", "/programs/example-app.ico",
                                           "/windows/start menu/programs/example application.lnk",
                                           "/windows/desktop/example application.lnk"})
        self.assertTrue(original_paths < paths)
        staged = {p for p in paths if p.startswith("/system/assets/shell-links/")}
        self.assertEqual(paths, original_paths | staged)
        self.assertIn("/system/assets/shell-links/private.lst", staged)
        self.assertEqual(len(staged), 2)  # identical desktop/menu bytes share one object
        self.assertEqual(metadata[private.METADATA_KEY], [{
            "name": "example-app", "files": ["/Programs/example-app", "/Programs/example-app.ico"],
            "start_menu": ["/WINDOWS/Start Menu/Programs/Example Application.lnk"],
            "desktop": ["/WINDOWS/Desktop/Example Application.lnk"], "directories": []}])
        self.assertTrue({"/WINDOWS/Desktop", "/WINDOWS/Start Menu/Programs", "/Programs"} <= directories)
        # fx-12: the private native ELF is still stripped; its record is marked.
        if shutil.which("llvm-objcopy"):
            stripped = private.mark(image.strip_payloads(sources, self.stage / "strip"), paths)
            self.assertEqual([r["path"] for r in stripped], ["/Programs/example-app"])
            self.assertTrue(stripped[0]["private"])
            self.assertTrue((self.stage / "strip") in sources["/Programs/example-app"].parents)
        records = private.mark(image.payload_records(sources), paths)
        marked = {r["path"] for r in records if r.get("private")}
        self.assertEqual({p.casefold() for p in marked}, paths)
        self.assertFalse(any(r.get("private") for r in records if r["path"] in ("/Programs/desktop", "/system/VMM.ELF")))
        text = json.dumps({"payloads": records, **metadata})
        self.assertNotIn(str(self.root), text, "no host path of a private file in the manifest")
        self.assertNotIn(str(self.work), text)
        self.assertEqual({k for r in records for k in r}, {"path", "sha256", "size", "attributes", "private"})
        # SFC.LST and the BUILD.TXT identity leave the private payloads out.
        count = image.stage_sfc(self.work / "sfc", dict(sources), exclude=paths)
        listing = (self.work / "sfc/SFC.LST").read_text()
        self.assertNotIn("example-app", listing)
        self.assertEqual(count, 2)
        self.assertEqual(image.stage_sfc(self.work / "sfc-all", dict(sources)), 4 + len(staged))
        kernel = self.work / "kernel/VMM.ELF"
        kernel.parent.mkdir()
        kernel.write_bytes(b"kernel")
        (kernel.parent / "build-clock.json").write_text(json.dumps(
            {"kernel_sha256": hashlib.sha256(b"kernel").hexdigest(), "utc_epoch": 1700000000}))
        meta = {}
        identity.stage_identity(kernel, self.work / "id", dict(sources), meta, "unknown", "unknown", "1.0.0", exclude=paths)
        self.assertNotIn("example", json.dumps(meta["build_identity"]["payloads"]))
        public = {k: v for k, v in sources.items() if k.casefold() not in paths}
        meta_public = {}
        identity.stage_identity(kernel, self.work / "id2", public, meta_public, "unknown", "unknown", "1.0.0")
        self.assertEqual(meta["build_manifest_id"], meta_public["build_manifest_id"],
                         "the identity of an image with private payloads equals the public one")
        # Detection by the release guards.
        manifest = {"payloads": records, **metadata}
        self.assertTrue(private.found(manifest))
        self.assertTrue(private.found({"payloads": records}))
        self.assertTrue(private.found({private.METADATA_KEY: metadata[private.METADATA_KEY]}))
        self.assertFalse(private.found({"payloads": [r for r in records if not r.get("private")]}))
        with self.assertRaisesRegex(SystemExit, "private payloads"):
            private.refuse(manifest, "test image")
        private.refuse({"payloads": []}, "clean image")


class DistributionTests(Workspace):
    def manifest(self):
        payloads = [{"path": p, "sha256": "0" * 64, "size": 1, "attributes": 32}
                    for p in ("/system/VMM.ELF", "/system/BOOT.CFG", "/Programs/desktop")]
        payloads += [{"path": p, "sha256": "1" * 64, "size": 1, "attributes": 32, "private": True}
                     for p in ("/Programs/example-app", "/WINDOWS/Desktop/Example Application.lnk",
                               "/WINDOWS/Start Menu/Programs/Example Folder/Example Application.lnk")]
        return {"payloads": payloads, private.METADATA_KEY: [{
            "name": "example-app", "files": ["/Programs/example-app"],
            "start_menu": ["/WINDOWS/Start Menu/Programs/Example Folder/Example Application.lnk"],
            "desktop": ["/WINDOWS/Desktop/Example Application.lnk"],
            "directories": ["/WINDOWS/Start Menu/Programs/Example Folder"]}]}

    def test_setup_cd_skips_by_default_and_includes_on_request(self):
        manifest = self.manifest()
        every, skipped, dirs = cd.private_selection(manifest)
        self.assertEqual(len(every), 3)
        self.assertEqual(skipped, every)
        self.assertEqual(dirs, {"/windows/start menu/programs/example folder"})
        public = [p["path"] for p in manifest["payloads"] if p["path"].casefold() not in skipped]
        assignment, _, _ = cd.eligibility(CONFIG, [*public, "/Programs/setup", "/system/RELEASE.JSON"], [])
        self.assertNotIn("/Programs/example-app", assignment)
        every, skipped, dirs = cd.private_selection(manifest, with_private_payloads=True)
        self.assertEqual((skipped, dirs), (set(), set()))
        paths = [p["path"] for p in manifest["payloads"]] + ["/Programs/setup", "/system/RELEASE.JSON"]
        with self.assertRaisesRegex(ValueError, "payload path without a component: /WINDOWS/Desktop"):
            cd.eligibility(CONFIG, paths, [])            # fails closed without the private list
        included = [p for p in paths if p.casefold() in every]
        assignment, present, _ = cd.eligibility(CONFIG, paths, [], included)
        self.assertEqual({assignment[p] for p in included}, {"system"})
        self.assertIn("system", present)
        # The image's own manifest without private payloads selects nothing.
        self.assertEqual(cd.private_selection({"payloads": manifest["payloads"][:3]}), (set(), set(), set()))
        source = inspect.getsource(cd.build)
        self.assertIn("p[\"path\"].casefold() not in skipped", source)
        self.assertIn("eligibility(config, cd_paths, games, included_private)", source)
        self.assertIn("p.casefold() not in private_physical_dirs", source)

    def test_release_assembly_refuses(self):
        import build_games_edition
        import package_windows_portable
        import release_stable
        manifest = self.manifest()
        folder = self.root / "build/f0"
        folder.mkdir(parents=True)
        (folder / "build-manifest.json").write_text(json.dumps(manifest))
        with self.assertRaisesRegex(SystemExit, "private payloads"):
            build_games_edition.build(self.root)
        image_path = folder / "ciukios.img"
        with self.assertRaisesRegex(SystemExit, "private payloads"):
            package_windows_portable.refuse_private_payloads(image_path)
        (folder / "build-manifest.json").write_text(json.dumps({"payloads": manifest["payloads"][:3]}))
        package_windows_portable.refuse_private_payloads(image_path)
        # Exercise the production input gates, including the Games validator
        # reached by inputs(), rather than inspecting their source spelling.
        (self.root / "config").mkdir()
        (self.root / "config/release-policy.json").write_text(json.dumps({"stable": {}}))
        public = {"payloads": manifest["payloads"][:3], "image_sha256": "0" * 64}
        for disk, cd, message in ((dict(manifest, image_sha256="0" * 64), {}, "disk image"),
                                  (public, manifest, "Setup CD")):
            (folder / "build-manifest.json").write_text(json.dumps(disk))
            (folder / "cd-manifest.json").write_text(json.dumps(cd))
            with self.assertRaisesRegex(release_stable.Refusal, message + ".*private payloads"):
                release_stable.inputs(self.root, "1.0.0-beta.1", None)
        games_image = self.root / "build/games-edition/ciukios.img"
        games_image.parent.mkdir(parents=True)
        games_image.write_bytes(b"games fixture")
        image_path.write_bytes(b"base fixture")
        iso_path = folder / "ciukios-setup.iso"
        iso_path.write_bytes(b"Setup fixture")
        version, commit = "1.0.0-beta.1", "2" * 40
        disk = dict(public, schema_version=1, version=version, version_full=version + "+build.fixture.g" + commit[:12],
                    git_revision=commit, git_dirty=False, image_sha256=release_stable.digest(image_path))
        cd = {"schema_version": 1, "build": dict(disk, source_revision=commit, source_matches_build=True,
                                               disk_image_sha256=disk["image_sha256"]),
              "iso": {"sha256": release_stable.digest(iso_path), "bytes": iso_path.stat().st_size}}
        (folder / "build-manifest.json").write_text(json.dumps(disk))
        (folder / "cd-manifest.json").write_text(json.dumps(cd))
        games_disk = dict(manifest, image_sha256="1" * 64)
        # Replace only the historical Git version oracle. inputs() checks real
        # fixture file hashes and must reach the production Games privacy gate.
        with patch.object(release_stable, "git_json", return_value={"version": version}):
            games_manifest = games_image.parent / "build-manifest.json"
            games_manifest.write_text(json.dumps(games_disk))
            with self.assertRaisesRegex(release_stable.Refusal, "games image.*private payloads"):
                release_stable.inputs(self.root, version, None)
            # A public manifest passes the privacy gate and reaches schema validation.
            games_manifest.write_text(json.dumps(public))
            with self.assertRaisesRegex(release_stable.Refusal, "unsupported games manifest schema"):
                release_stable.inputs(self.root, version, None)


@unittest.skipUnless(shutil.which("openssl") and shutil.which("mkfs.fat") and shutil.which("mcopy"),
                     "needs openssl, dosfstools, mtools")
class UpdatePackageTests(Workspace):
    def package(self, make, image_dir, base, key, pub, **options):
        out = self.work / f"update-{len(list(self.work.glob('*.cup')))}.cup"
        make.build_packages(image_dir / "ciukios.img", base, out, key, None, pub, allow_same=True, **options)
        manifest, _, _ = make.parse_package(out.read_bytes())
        return [line.split(" ", 4) for line in manifest.decode("ascii").splitlines() if line.startswith("file ")]

    def test_update_skips_by_default_and_includes_on_request(self):
        import make_update as make
        key, pub = self.work / "key.pem", self.work / "pub.pem"
        subprocess.run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", str(key)], check=True,
                       capture_output=True)
        subprocess.run(["openssl", "ec", "-in", str(key), "-pubout", "-out", str(pub)], check=True, capture_output=True)
        sha = lambda d: hashlib.sha256(d).hexdigest()
        public = {"/System/VMM.ELF": b"K" * 400, "/Programs/desktop": b"D" * 300}
        secret = {"/Programs/example-app": b"P" * 200,
                  "/System/Assets/shell-links/private.lst": b"private catalogue",
                  "/System/Assets/shell-links/private/" + "a" * 64 + ".lnk": b"private link"}
        public["/System/Assets/shell-links/public.lst"] = b"public catalogue"
        public["/System/Assets/shell-links/public/" + "b" * 64 + ".lnk"] = b"public link"
        exclude = frozenset(p.casefold() for p in secret)
        records = {p: (sha(d), len(d)) for p, d in {**public, **secret}.items()}
        sfc = make.sfc_list_text(records, exclude).encode("ascii")
        self.assertNotIn(b"example-app", sfc)
        self.assertEqual(sfc, make.sfc_list_text({p: records[p] for p in public}).encode("ascii"))
        files = {**public, **secret, "/System/SFC.LST": sfc, "/System/BUILD.TXT": b"schema=1\n"}
        image_dir = self.work / "new"
        image_dir.mkdir()
        volume = image_dir / "ciukios.img"
        with volume.open("wb") as stream:
            stream.truncate(16 * 1024 * 1024)
        subprocess.run(["mkfs.fat", "-F", "16", "-s", "4", "-n", "CIUKITEST", str(volume)], check=True, capture_output=True)
        for folder in ("/System", "/Programs", "/System/Assets", "/System/Assets/shell-links",
                       "/System/Assets/shell-links/private", "/System/Assets/shell-links/public"):
            subprocess.run(["mmd", "-i", str(volume), "::" + folder], check=True, capture_output=True)
        for name, data in files.items():
            source = self.work / ("payload-" + sha(data)[:12])
            source.write_bytes(data)
            subprocess.run(["mcopy", "-o", "-i", str(volume), str(source), "::" + name], check=True, capture_output=True)
        payloads = [{"path": p, "sha256": sha(d), "size": len(d), "attributes": 32, **({"private": True} if p in secret else {})}
                    for p, d in sorted(files.items())]
        (image_dir / "build-manifest.json").write_text(json.dumps(
            {"schema_version": 1, "version": "1.0.1 test", "image": "ciukios.img", "image_sha256": "cd" * 32, "payloads": payloads}))
        base = self.work / "base.json"
        base_files = {**public, "/Programs/desktop": b"d" * 300, "/System/SFC.LST": b"old", "/System/BUILD.TXT": b"old"}
        base.write_text(json.dumps({"image_sha256": "ab" * 32, "payloads": [
            {"path": p, "sha256": sha(d), "size": len(d)} for p, d in base_files.items()]}))
        default = self.package(make, image_dir, base, key, pub)
        self.assertNotIn("/Programs/example-app", [f[4] for f in default])
        self.assertIn("/Programs/desktop", [f[4] for f in default])
        opted = self.package(make, image_dir, base, key, pub, with_private_payloads=True)
        self.assertIn(["file", "add", str(len(secret["/Programs/example-app"])), sha(secret["/Programs/example-app"]),
                       "/Programs/example-app"], opted)
        # A public update leaves prior private files alone. An opt-in package
        # replaces the private catalogue and retires obsolete staged objects.
        retired = "/System/Assets/shell-links/private/" + "c" * 64 + ".lnk"
        old_private = {"/Programs/example-app": b"old private", retired: b"retired private link",
                       "/System/Assets/shell-links/private.lst": b"old private catalogue"}
        base.write_text(json.dumps({"image_sha256": "ab" * 32, "payloads": [
            {"path": p, "sha256": sha(d), "size": len(d), **({"private": True} if p in old_private else {})}
            for p, d in {**base_files, **old_private}.items()]}))
        self.assertNotIn("/Programs/example-app", [f[4] for f in self.package(make, image_dir, base, key, pub)])
        opted = self.package(make, image_dir, base, key, pub, with_private_payloads=True)
        self.assertIn("replace", [f[1] for f in opted if f[4] == "/Programs/example-app"])
        self.assertIn("replace", [f[1] for f in opted if f[4].endswith("/private.lst")])
        self.assertIn("remove", [f[1] for f in opted if f[4] == retired])
        public_state = self.work / "public.state.json"
        make.build_packages(volume, base, self.work / "public-state.cup", key, None, pub,
                            allow_same=True, state_out=public_state)
        carried = {r["path"] for r in json.loads(public_state.read_text())["payloads"] if r.get("private")}
        self.assertEqual(carried, set(old_private))
        later = self.package(make, image_dir, public_state, key, pub, with_private_payloads=True)
        self.assertIn("remove", [f[1] for f in later if f[4] == retired])
        # Retiring the last private payload must remove its whole catalogue
        # only on opt-in, even when the new build has no private metadata.
        manifest_path = image_dir / "build-manifest.json"
        saved_manifest = manifest_path.read_text()
        stripped = json.loads(saved_manifest)
        stripped["payloads"] = [r for r in stripped["payloads"] if not r.get("private")]
        manifest_path.write_text(json.dumps(stripped))
        public_only = self.package(make, image_dir, base, key, pub)
        self.assertFalse(any(f[4] in old_private for f in public_only))
        removed = self.package(make, image_dir, base, key, pub, with_private_payloads=True)
        self.assertTrue(set(old_private) <= {f[4] for f in removed if f[1] == "remove"})
        manifest_path.write_text(saved_manifest)
        # The state written after an opt-in package marks the private records.
        state = self.work / "state.json"
        make.build_packages(volume, base, self.work / "state.cup", key, None, pub, allow_same=True, state_out=state,
                            with_private_payloads=True)
        marked = [r["path"] for r in json.loads(state.read_text())["payloads"] if r.get("private")]
        self.assertEqual(set(marked), set(secret))
        # The default output name of an opt-in package says so.
        source = inspect.getsource(make.build_packages)
        self.assertIn('marker = "-private" if private or (with_private_payloads and prior_private) else ""', source)


if __name__ == "__main__":
    unittest.main()

"""Builder staging/provenance and unchanged legacy update roots.
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import hashlib
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "scripts" / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

stage = load("shell_links")
make = load("make_update")
image = load("build_image")

class ShellLinkStagingTests(unittest.TestCase):
    def setUp(self):
        folder = ROOT / "build/host"
        folder.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=folder)
        self.addCleanup(self.temp.cleanup)
        self.work = Path(self.temp.name)

    def source(self, name, data):
        path = self.work / name
        path.write_bytes(data)
        return path

    def test_public_private_unicode_fresh_and_sfc(self):
        public = "/WINDOWS/Desktop/Caf\u00e9.lnk"
        private = "/WINDOWS/Start Menu/Programs/Tools/Private.lnk"
        sources = {public: self.source("pub", b"public"), private: self.source("priv", b"private")}
        dirs = set()
        private_paths = stage.stage(sources, dirs, self.work / "stage", private=True, selected=[private])
        private_paths |= frozenset([private.casefold()])
        stage.stage(sources, dirs, self.work / "stage", selected=[public])
        self.assertEqual(sources[public].read_bytes(), b"public")  # original locations retained
        self.assertEqual(sources[private].read_bytes(), b"private")
        pub_manifest = sources[stage.ROOT + "/public.lst"].read_text()
        self.assertEqual(pub_manifest, hashlib.sha256(b"public").hexdigest() + " Desktop/Caf\u00e9.lnk\n")
        self.assertNotIn("Private", pub_manifest)
        self.assertEqual(len(private_paths), 3)
        payloads = image.payload_records(sources)
        load("private_payloads").mark(payloads, private_paths)
        manifest = {"payloads": payloads}
        normal = make.manifest_files(manifest)
        optin = make.manifest_files(manifest, True)
        self.assertFalse(any(p.startswith("/WINDOWS/") for p in optin))
        self.assertTrue(all(p.isascii() and len(p) <= 159 for p in optin))
        self.assertEqual(set(optin) - set(normal), {p for p in sources if p.casefold() in private_paths and p.startswith(stage.ROOT)})
        image.stage_sfc(self.work / "sfc", dict(sources), exclude=private_paths)
        sfc = (self.work / "sfc/SFC.LST").read_text()
        self.assertIn("/public.lst", sfc)
        self.assertNotIn("private", sfc)
        self.assertNotIn("/WINDOWS/", sfc)
        self.assertEqual(sfc, make.sfc_list_text(optin, private_paths))

    def test_existing_update_format_add_replace_remove(self):
        def files(content, name):
            sources = {"/WINDOWS/Desktop/" + name + ".lnk": self.source(name, content)}
            stage.stage(sources, set(), self.work / (name + "-stage"))
            return make.manifest_files({"payloads": image.payload_records(sources)})
        old = files(b"old", "Old")
        new = files(b"new", "New")
        entries = make.diff_entries(old, new)
        actions = {(e[0], e[3]) for e in entries}
        self.assertIn(("replace", stage.ROOT + "/public.lst"), actions)
        self.assertTrue(any(a == "add" and p.endswith(".lnk") for a, p in actions))
        self.assertTrue(any(a == "remove" and p.endswith(".lnk") for a, p in actions))
        text = make.manifest_text("test", "unknown", "1" * 64, "2" * 64, entries)
        self.assertTrue(text.startswith("cup=1\n"))
        self.assertNotIn("link-add", text)
        self.assertNotIn("/WINDOWS/", text)

    def test_empty_catalogue_retires_links(self):
        sources = {}
        stage.stage(sources, set(), self.work / "empty")
        self.assertEqual(sources[stage.ROOT + "/public.lst"].read_bytes(), b"")

    def test_reject_bad_builder_names_and_depth(self):
        for path in ("/Windows/Desktop/../a.lnk", "/Windows/Desktop/sub/a.lnk", "/Windows/Desktop/a.txt",
                     "/Windows/Start Menu/Programs/a/b/c/d.lnk", "/Windows/Desktop/A~1.lnk"):
            with self.subTest(path=path), self.assertRaises(ValueError):
                stage.relative(path)

    def test_private_image_provenance_requires_matching_hash(self):
        import json
        sidecar = self.work / "build-manifest.json"
        manifest = {"image_sha256": "1" * 64, "payloads": [
            {"path": stage.ROOT + "/private.lst", "sha256": "2" * 64, "size": 1, "private": True}]}
        sidecar.write_text(json.dumps(manifest))
        image_path = self.work / "ciukios.img"
        self.assertEqual(make.base_provenance(image_path, "3" * 64), {"payloads": []})
        self.assertEqual(make.base_provenance(image_path, "1" * 64), manifest)
        self.assertEqual(make.base_files(sidecar)[0], {})
        self.assertIn(stage.ROOT + "/private.lst", make.base_files(sidecar, True)[0])

    def test_boot_is_before_bootstrap_after_update_and_not_logon(self):
        source = (ROOT / "src/kernel/core/init.c").read_text()
        start = source.index("    if (update_boot_service)")
        installer = source.index("    if (shell_links_boot_service)")
        # fx-bootmap2 (41d7d04e3): the boot storage is allocated, so the call is guarded by it.
        bootstrap = source.index("    int native_files = boot_storage ? files_bootstrap(")
        self.assertLess(start, installer)
        self.assertLess(installer, bootstrap)

if __name__ == "__main__":
    unittest.main()

"""r1: offline release fixtures, real image conversions and publication refusals.

Only Git source-oracle responses and GitHub transport are replaced. mtools,
xorriso and qemu-img operate on a synthetic 40 MiB FAT32 disk and real ISO.
No QEMU process, image build recipe, Git mutation or network is used.
"""

from contextlib import redirect_stdout
from copy import deepcopy
import hashlib
import io
import json
from pathlib import Path
import re
import shlex
import shutil
import stat
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import release_stable as release
from games_edition_fixture import installed_fixture



def fake_sign(sums, key, dry_run=False, *, keyring_directory):
    if not dry_run:
        if not key:
            raise ValueError("unsigned release checksums")
        Path(str(sums) + ".asc").write_text("FIXTURE signature " + release.digest(sums))
    return {"input": Path(sums).name, "status": "planned" if dry_run else "signed"}


def fake_verify(sums, key, *, keyring_directory):
    if not key or Path(str(sums) + ".asc").read_text() != "FIXTURE signature " + release.digest(sums):
        raise ValueError("unsigned or altered release checksums")


COMMIT = "a" * 40
# fx-relbeta: the built commit's corresponding-source inventory for the fixture
# media (one vendored import, the pinned Wine archive) and its third_party/ tree.
FIXTURE_IMPORTS = ["wine"]
CACHE_NOTICE = b"Original synthetic package distribution terms\n"
FIXTURE_GATES = {"schema_version": 1, "gates": [{
    "id": "fixture-host", "kind": "host suite", "command": "fixture host check",
    "bindings": ["source_commit"], "required": True}]}
FIXTURE_INVENTORY = {
    "schema_version": 1,
    "vendored": {"wine": {"licence": "LGPL-2.1-or-later", "shipped": "binary", "source": "CIUKIOS.TXZ",
                          "notices": ["third_party/wine/COPYING.LIB"]}},
    "external": {"wine-10.0": {"file": "build/downloads/wine-10.0.tar.xz", "pin": "config/wine-pin.json",
                               "key": "archive_sha256", "licence": "LGPL-2.1-or-later", "shipped": "binary",
                               "source": "WINE100.TXZ", "notices": ["third_party/wine/COPYING.LIB"]}},
    "downloads": {"wine-10.0.tar.xz": {"external": ["wine-10.0"]},
                  "dos-titles": {"shipped": "data", "reason": "fixture Games edition trees"}},
    "private_roots": [], "allowed_host_text": []}


def run(*args):
    return subprocess.run([str(a) for a in args], check=True, capture_output=True)


def row(path, name=None):
    return {"path": name or path.name, "size": path.stat().st_size, "sha256": release.digest(path)}


def write_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value), encoding="utf-8")


def fixture(root, stage="stable"):
    version = "1.0.0" + ("-" + stage + ".1" if stage != "stable" else "")
    directory = root / "build/f0"
    directory.mkdir(parents=True)
    volume = root / "fixture.fat"
    with volume.open("wb") as stream:
        stream.truncate(40 * 1024 * 1024)
    run("mkfs.fat", "--invariant", "-F", "32", "-s", "1", volume)
    payloads = {"/system/VMM.ELF": b"synthetic fixture kernel\n",
                "/system/licenses/WINE-LGPL.txt": b"fixture component notice\n"}
    nested = root / "fixture-dos.img"
    with nested.open("wb") as stream: stream.truncate(16 * 1024 * 1024)
    run("mkfs.fat", "--invariant", "-F", "16", nested)
    payloads["/system/dos/UNIFIED.IMG"] = nested.read_bytes()
    payloads["/system/dos/UNIFIED.SHA"] = (release.digest(nested) + "\n").encode()
    for name in ("/system", "/system/licenses", "/system/dos"):
        run("mmd", "-i", volume, "::" + name)
    source = root / "payload"
    for name, data in payloads.items():
        source.write_bytes(data)
        run("mcopy", "-i", volume, source, "::" + name)
    image = directory / "ciukios.img"
    with image.open("wb") as stream, volume.open("rb") as source_stream:
        mbr = bytearray(512)
        # A BIOS entry stub keeps this FAT fixture distinct from a complete
        # empty LZMA stream header (all-zero boot code is ambiguous). Round 13
        # deliberately refuses trailing garbage after identified LZMA streams.
        mbr[:3] = b"\xeb\x3c\x90"
        struct.pack_into("<B3sB3sII", mbr, 446, 0x80, b"\0" * 3, 0x0C, b"\0" * 3,
                         2048, volume.stat().st_size // 512)
        mbr[510:] = b"\x55\xaa"
        stream.write(mbr)
        stream.seek(2048 * 512)
        shutil.copyfileobj(source_stream, stream)
    volume.unlink()
    disk = {"schema_version": 1, "version": version, "version_full": version + "+build.fixture.g" + COMMIT[:12], "git_revision": COMMIT,
            "git_dirty": False, "image": image.name, "image_sha256": release.digest(image),
            "payloads": [{"path": n, "size": len(b), "sha256": hashlib.sha256(b).hexdigest()}
                         for n, b in payloads.items()]}
    tree = root / "iso-tree"
    (tree / "SOURCES").mkdir(parents=True)
    (tree / "LICENSES").mkdir()
    shutil.copyfile(image, tree / "CIUKBOOT.IMG")
    for name in ("L0001.TXT", "INDEX.TXT", "SOURCES.TXT"):
        (tree / "LICENSES" / name).write_bytes(b"fixture component notice\n")
    wine = tree / "SOURCES/WINE100.TXZ"
    with tarfile.open(wine, "w:xz") as archive:
        data = b"fixture upstream Wine corresponding source\n"
        item = tarfile.TarInfo("wine-10.0/source.c")
        item.size = len(data)
        archive.addfile(item, io.BytesIO(data))
    config = {"source_tree": {"include": ["scripts/", "config/", "third_party/wine/"]},
              "archives": {"CIUKIOS.TXZ": {"kind": "source-tree"},
                           "WINE100.TXZ": {"kind": "pinned", "pin": "config/wine-pin.json", "key": "archive_sha256"}},
              "components": [{"id": "system", "class": "copyleft", "paths": ["/system/"],
                              "archives": ["CIUKIOS.TXZ", "WINE100.TXZ"],
                              "licence_files": ["third_party/wine/COPYING.LIB"]}]}
    blobs = {"config/version.json": json.dumps({"version": version}).encode(),
             "config/cd-components.json": json.dumps(config).encode(),
             "config/wine-pin.json": json.dumps({"archive_sha256": release.digest(wine)}).encode(),
             "config/wine-upper.json": b"{}\n", "scripts/win32/recipe.py": b"# fixture recipe\n",
             "third_party/wine/patches/0001.patch": b"fixture patch\n",
             "third_party/wine/SOURCE-OFFER.txt": b"fixture source offer\n",
             "third_party/wine/COPYING.LIB": b"fixture component notice\n",
             "CHANGELOG.md": f"# Changelog\n\n## {version} (unreleased)\n\nFixture release.\n\n## 0.9.2\nOld.\n".encode(),
             release.RELEASE_SOURCES: json.dumps(FIXTURE_INVENTORY).encode(),
             release.release_gates.INVENTORY: json.dumps(FIXTURE_GATES).encode(),
             release.TESTER_README: (ROOT / release.TESTER_README).read_bytes()}
    write_json(root / "config/release-signing.json", {"schema_version": 1, "key_id": "B" * 40})
    _, pins = installed_fixture(root, 20)
    # Exercise cache-only original terms through staging, release audit and packaging.
    archive = root / "build/downloads/dos-titles/fixture.zip"
    with zipfile.ZipFile(archive, "w") as stream:
        stream.writestr("LICENSE.TXT", CACHE_NOTICE)
    pins[0].update(archive=archive.name, size=archive.stat().st_size, sha256=release.digest(archive))
    pins[0]["licence"]["sha256"] = hashlib.sha256(CACHE_NOTICE).hexdigest()
    write_json(root / release.build_games_edition.PINS, {"schema_version": 1, "titles": pins})
    for name in (release.build_games_edition.CATALOG, release.build_games_edition.PINS):
        blobs[name] = (root / name).read_bytes()
    source_files = {}
    with tarfile.open(tree / "SOURCES/CIUKIOS.TXZ", "w:xz") as archive:
        for name, data in blobs.items():
            if name == "CHANGELOG.md":
                continue
            entry = tarfile.TarInfo("ciukios/" + name)
            entry.size = len(data)
            entry.mode = 0o644
            archive.addfile(entry, io.BytesIO(data))
            source_files[entry.name] = ("100644", hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest())
    # Release text is read from the built commit, outside this fixture's source-tree includes.
    for channel in ("alpha", "beta", "rc"):
        blobs[f"docs/release-notes-1.0-{channel}.md"] = f"# Fixture {channel} notes\n\n{channel} limitations.\n".encode()
    for package in release.build_games_disk.PACKAGES:
        blobs[f"third_party/games/{package}/UPSTREAM.json"] = json.dumps(
            {"install": {"files": []}, "license_files": []}).encode()
    iso = directory / "ciukios-setup.iso"
    run("xorriso", "-as", "mkisofs", "-quiet", "-iso-level", "1", "-o", iso, tree)
    cd = {"schema_version": 1,
          "build": {"version": disk["version"], "version_full": disk["version_full"], "git_revision": COMMIT, "git_dirty": False,
                    "source_revision": COMMIT, "source_matches_build": True,
                    "disk_image_sha256": disk["image_sha256"]},
          "iso": {"sha256": release.digest(iso), "bytes": iso.stat().st_size,
                  "limit_bytes": release.build_cd.CD_LIMIT_SECTORS * 2048,
                  "headroom_bytes": release.build_cd.CD_LIMIT_SECTORS * 2048 - iso.stat().st_size},
          "iso_tree": [row(p, p.relative_to(tree).as_posix()) for p in tree.rglob("*") if p.is_file()],
          # As build_cd records it: the boot image's bytes are bound to the ISO path.
          "boot_image": {"iso_path": "CIUKBOOT.IMG", "sha256": release.digest(tree / "CIUKBOOT.IMG"),
                         "bytes": (tree / "CIUKBOOT.IMG").stat().st_size, "files": deepcopy(disk["payloads"])},
          "archives": {p.name: row(p) for p in (tree / "SOURCES").iterdir()},
          "components": {"present": ["system"]}}
    policy = {"main": "suspended", "stable": {
        "requires_owner_approval": True, "owner_approved": True,
        "approval_record": "synthetic owner-approval fixture",
        "approved_image_sha256": disk["image_sha256"], "source_commit": COMMIT,
        "private_roots": list(release.PRIVATE_ROOTS)}}
    write_json(directory / "build-manifest.json", disk)
    write_json(directory / "cd-manifest.json", cd)
    write_json(root / "config/release-policy.json", policy)
    games_dir = root / "build/games-edition"
    games_dir.mkdir()
    games_image = games_dir / "ciukios.img"
    shutil.copyfile(image, games_image)
    sources, directories, metadata = release.build_games_edition.payloads(root / "staged", root)
    installed = {n: p for n, p in sources.items() if n.startswith("/GAME/")}
    sources = {n: p for n, p in sources.items() if not n.startswith("/GAME/")}
    release.build_games_edition.seed_dos(nested, installed)
    nested_sha = root / "fixture-dos.sha"; nested_sha.write_text(release.digest(nested) + "\n")
    sources.update({"/system/dos/UNIFIED.IMG": nested, "/system/dos/UNIFIED.SHA": nested_sha})
    volume_name = str(games_image) + "@@" + str(2048 * 512)
    directories = set()
    for n in sources:
        parent = Path(n).parent
        while str(parent) != "/": directories.add(str(parent)); parent = parent.parent
    for name in sorted(directories - {"/system", "/system/licenses", "/system/dos"}, key=lambda n: (n.count("/"), n)):
        run("mmd", "-i", volume_name, "::" + name)
    for name, path in sources.items(): run("mcopy", "-o", "-i", volume_name, path, "::" + name)
    games = dict(deepcopy(disk), edition="games", base_image_sha256=disk["image_sha256"],
                 image_sha256=release.digest(games_image), games_edition=metadata,
                 payloads=[r for r in disk["payloads"] if r["path"] not in sources] + [row(p, n) for n, p in sources.items()])
    write_json(games_dir / "build-manifest.json", games)
    policy["stable"]["approved_games_image_sha256"] = games["image_sha256"]
    write_json(root / "config/release-policy.json", policy)
    release.release_gates.record_run(root, FIXTURE_GATES["gates"][0],
                                    release.release_gates.identity(disk["image_sha256"], cd["iso"]["sha256"], COMMIT),
                                    "fixture", result="PASS", note="synthetic host evidence")
    # Local synthetic lead evidence for publication-policy tests. The actual
    # archive/build/comparison boundary has its own recipient rebuild fixtures.
    write_json(root / "build/codex/release-rebuild.json", {
        "schema_version": 1, "passed": True, "isolation": release.release_rebuild_check.ISOLATION,
        "command": release.release_rebuild_check.COMMAND,
        "build_commands": release.release_rebuild_check.BUILD_COMMANDS,
        "prerequisites": release.release_rebuild_check.toolchain_prerequisites.pins(ROOT),
        "inputs": {"image_sha256": disk["image_sha256"], "iso_sha256": cd["iso"]["sha256"]},
        "differences": [], "comparisons": [{"scope": scope, "checked": 1, "differences": []}
                                            for scope in ("disk", "setup", "iso")]})
    return disk, cd, policy, blobs, source_files


def validate_ovf(test, xml, vmdk, capacity):
    """Independent checks of DSP8023 1.0.0 / CIM schema rules used here.

    Restricted to our generated descriptor, not a replacement for the full
    DMTF schema or an importer. Namespace and sequence checks precede semantic
    device checks so wrong namespaces cannot pass by matching local names.
    """
    ns = {"o": "http://schemas.dmtf.org/ovf/envelope/1",
          "r": "http://schemas.dmtf.org/wbem/wscim/1/cim-schema/2/CIM_ResourceAllocationSettingData",
          "v": "http://schemas.dmtf.org/wbem/wscim/1/cim-schema/2/CIM_VirtualSystemSettingData"}
    attr = lambda name: "{" + ns["o"] + "}" + name
    doc = ET.fromstring(xml)
    test.assertEqual(doc.tag, attr("Envelope"))
    test.assertEqual([n.tag for n in doc], [attr(n) for n in (
        "References", "DiskSection", "NetworkSection", "VirtualSystem")])
    for section in doc.findall(".//o:DiskSection", ns) + doc.findall(".//o:NetworkSection", ns) + \
            doc.findall(".//o:VirtualSystem", ns) + doc.findall(".//o:OperatingSystemSection", ns) + \
            doc.findall(".//o:VirtualHardwareSection", ns):
        test.assertEqual(section[0].tag, attr("Info"))
        test.assertTrue(section[0].text)
    ref = doc.find("o:References/o:File", ns)
    test.assertEqual(set(ref.attrib), {attr("id"), attr("href"), attr("size")})
    test.assertEqual(ref.get(attr("href")), vmdk.name)
    test.assertEqual(int(ref.get(attr("size"))), vmdk.stat().st_size)
    disk = doc.find("o:DiskSection/o:Disk", ns)
    test.assertEqual(disk.get(attr("fileRef")), ref.get(attr("id")))
    test.assertEqual(int(disk.get(attr("capacity"))), capacity)
    test.assertEqual(disk.get(attr("capacityAllocationUnits")), "byte")
    test.assertEqual(disk.get(attr("format")), "http://www.vmware.com/interfaces/specifications/vmdk.html#streamOptimized")
    system = doc.find("o:VirtualSystem", ns)
    test.assertTrue(system.get(attr("id")))
    test.assertEqual(int(system.find("o:OperatingSystemSection", ns).get(attr("id"))), 1)
    hardware = system.find("o:VirtualHardwareSection", ns)
    test.assertEqual([n.tag for n in hardware[:2]], [attr("Info"), attr("System")])
    spec = hardware.find("o:System", ns)
    test.assertEqual([n.tag for n in spec], ["{" + ns["v"] + "}" + n for n in (
        "ElementName", "InstanceID", "VirtualSystemIdentifier", "VirtualSystemType")])
    # fx-vmpack: VMware virtual hardware 10, the qualified VMX's version.
    test.assertEqual(spec.find("v:VirtualSystemType", ns).text, "vmx-10")
    devices = {}
    ids = set()
    allowed = {"Address", "AddressOnParent", "AllocationUnits", "AutomaticAllocation", "Connection",
               "ElementName", "HostResource", "InstanceID", "Parent", "ResourceSubType", "ResourceType", "VirtualQuantity"}
    for item in hardware.findall("o:Item", ns):
        # DSP0243 1.0.0 8.2: the only Item attribute used is ovf:required="false".
        test.assertIn(dict(item.attrib), ({}, {attr("required"): "false"}))
        values = {}
        for n in item:
            test.assertTrue(n.tag.startswith("{" + ns["r"] + "}"))
            local = n.tag.split("}")[1]
            test.assertIn(local, allowed)
            test.assertNotIn(local, values)
            values[local] = n.text
        test.assertEqual(list(values), sorted(values))
        for required in ("InstanceID", "ResourceType"):
            test.assertIn(required, values)
        test.assertNotIn(values["InstanceID"], ids)
        ids.add(values["InstanceID"])
        for numeric in ("ResourceType", "VirtualQuantity", "Address", "AddressOnParent"):
            if numeric in values:
                test.assertRegex(values[numeric], r"^[0-9]+$")
        if "AutomaticAllocation" in values:
            test.assertIn(values["AutomaticAllocation"], ("true", "false", "0", "1"))
        kind = int(values["ResourceType"])
        # VirtualBox 7.1 ovfreader.cpp fails the import on a required Item of a
        # type it has no case for (24 display among them). Of the readable
        # types only the optional CD and sound card may be marked optional.
        if kind not in VBOX_OVF_TYPES:
            test.assertEqual(item.get(attr("required")), "false", f"ResourceType {kind} must be optional")
        elif kind not in (15, 35):
            test.assertNotIn(attr("required"), item.attrib, f"ResourceType {kind} must stay required")
        values["required"] = item.get(attr("required"), "true")
        devices.setdefault(kind, []).append(values)
    test.assertEqual({k: len(v) for k, v in devices.items()}, {3: 1, 4: 1, 5: 2, 10: 1, 15: 1, 17: 1, 24: 1, 35: 1})
    test.assertEqual(devices[3][0]["VirtualQuantity"], "1")
    test.assertEqual(devices[4][0]["VirtualQuantity"], "512")
    test.assertEqual(devices[4][0]["AllocationUnits"], "byte * 2^20")
    ide = {c["Address"]: c for c in devices[5]}
    test.assertEqual(set(ide), {"0", "1"})
    test.assertEqual({c["ResourceSubType"] for c in devices[5]}, {"PIIX4"})
    disk_item, cd = devices[17][0], devices[15][0]
    test.assertEqual((disk_item["Parent"], disk_item["AddressOnParent"]), (ide["0"]["InstanceID"], "0"))
    test.assertEqual(disk_item["HostResource"], "ovf:/disk/" + disk.get(attr("diskId")))
    test.assertEqual((cd["Parent"], cd["AddressOnParent"], cd["required"]), (ide["1"]["InstanceID"], "0", "false"))
    test.assertNotIn("HostResource", cd)
    network = doc.find("o:NetworkSection/o:Network", ns)
    test.assertEqual(devices[10][0]["Connection"], network.get(attr("name")))
    test.assertEqual(devices[10][0]["Connection"], "NAT")
    test.assertEqual(devices[10][0]["ResourceSubType"], "E1000")
    # The subtype VirtualBox's own export writes for OVFTool/VMware.
    test.assertEqual((devices[35][0]["ResourceSubType"], devices[35][0]["required"]), ("ensoniq1371", "false"))
    test.assertEqual(devices[24][0]["required"], "false")


# ResourceTypes with a case in VirtualBox 7.1.18 / 7.2.4 ovfreader.cpp
# (OVFReader::HandleVirtualSystemContent); any other required Item fails the import.
VBOX_OVF_TYPES = {3, 4, 5, 6, 10, 14, 15, 17, 20, 23, 35, 0x8000}


@unittest.skipUnless(all(shutil.which(t) for t in ("mkfs.fat", "mmd", "mcopy", "mdir", "xorriso", "qemu-img")),
                     "release fixture tools required")
class StableReleaseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temporary = tempfile.TemporaryDirectory(dir=parent, prefix="stable-release-test-")
        cls.root = Path(cls.temporary.name)
        cls.disk, cls.cd, cls.policy, cls.blobs, cls.source_files = fixture(cls.root)
        cls.games = json.loads((cls.root / "build/games-edition/build-manifest.json").read_text())

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def test_publication_requires_current_recipient_rebuild_evidence(self):
        path = self.root / "build/codex/release-rebuild.json"
        original = path.read_bytes()
        try:
            path.unlink()
            with self.assertRaisesRegex(release.Refusal, "corresponding-source rebuild blocked"):
                release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
            stale = json.loads(original)
            stale["inputs"]["iso_sha256"] = "0" * 64
            path.write_text(json.dumps(stale))
            with self.assertRaisesRegex(release.Refusal, "corresponding-source rebuild blocked"):
                release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
        finally:
            path.write_bytes(original)

    def setUp(self):
        self.calls = []
        self.network = []
        original_command = release.command
        def transport(*args, root=release.ROOT):
            self.calls.append(args)
            if args[:2] == ("git", "for-each-ref"):
                return "v0.9.2"
            if args[0] == "gh":
                self.network.append(args)
                if args[1] == "api":
                    return '[]'
                return "https://example.invalid/synthetic-release"
            return original_command(*args, root=root)
        for name, value in (("command", transport),
                            ("git_bytes", lambda root, commit, name: self.blobs[name]),
                            ("source_files", lambda *args: deepcopy(self.source_files)),
                            ("tracked_imports", lambda *args: list(FIXTURE_IMPORTS)),
                            ("verify_source_closure", lambda *args: {"required_files": len(self.source_files), "findings": []})):
            mock = patch.object(release, name, value)
            mock.start()
            self.addCleanup(mock.stop)
        for name, value in (("sign", fake_sign), ("verify", fake_verify)):
            mock = patch.object(release.release_signing, name, value)
            mock.start()
            self.addCleanup(mock.stop)
        self.reset_metadata()
        self.addCleanup(self.reset_metadata)
        releases = self.root / "build/releases"
        if releases.exists():
            shutil.rmtree(releases)
        self.addCleanup(lambda: shutil.rmtree(releases, ignore_errors=True))

    def reset_metadata(self):
        write_json(self.root / "config/release-policy.json", self.policy)
        write_json(self.root / "build/f0/build-manifest.json", self.disk)
        write_json(self.root / "build/f0/cd-manifest.json", self.cd)
        write_json(self.root / "build/games-edition/build-manifest.json", self.games)

    def info(self):
        return release.inputs(self.root, "1.0.0", self.disk["image_sha256"])

    def test_inputs_and_refusals(self):
        self.assertEqual(self.info()["commit"], COMMIT)
        cases = [("policy", ("stable", "owner_approved"), False, "approval"),
                 ("policy", ("stable", "requires_owner_approval"), False, "approval"),
                 ("policy", ("stable", "approval_record"), "", "approval"),
                 ("policy", ("stable", "approved_image_sha256"), "f" * 64, "approval"),
                 ("policy", ("stable", "source_commit"), "f" * 40, "source commit"),
                 ("disk", ("git_dirty",), True, "dirty"),
                 ("disk", ("git_dirty",), "0", "dirty"),
                 ("disk", ("git_revision",), "unknown", "source commit"),
                 ("disk", ("image_sha256",), "0" * 64, "approval"),
                 ("disk", ("version",), "0.9.2 alpha", "version"),
                 ("cd", ("build", "version_full"), "1.0.0+build.other.gabc", "metadata"),
                 ("cd", ("build", "git_dirty"), True, "dirty"),
                 ("cd", ("build", "source_revision"), "f" * 40, "source commit"),
                 ("cd", ("build", "git_revision"), "f" * 40, "source commit"),
                 ("cd", ("build", "source_matches_build"), False, "source commit"),
                 ("cd", ("build", "disk_image_sha256"), "f" * 64, "approval"),
                 ("cd", ("iso", "sha256"), "f" * 64, "hash/size"),
                 ("cd", ("iso", "bytes"), 0, "hash/size"),
                 # fx-privpayload: private payloads never reach a release; no opt-in.
                 ("disk", ("private_payloads",), [{"name": "example-app", "files": ["/Programs/example-app"]}], "private payloads"),
                 ("cd", ("private_payloads",), [{"name": "example-app", "files": ["/Programs/example-app"]}], "private payloads"),
                 ("games", ("private_payloads",), [{"name": "example-app", "files": ["/Programs/example-app"]}], "private payloads")]
        for which, keys, value, message in cases:
            with self.subTest(which=which, keys=keys):
                data = deepcopy(getattr(self, which))
                target = data
                for key in keys[:-1]:
                    target = target[key]
                target[keys[-1]] = value
                path = {"policy": "config/release-policy.json", "disk": "build/f0/build-manifest.json",
                        "cd": "build/f0/cd-manifest.json", "games": "build/games-edition/build-manifest.json"}[which]
                write_json(self.root / path, data)
                with self.assertRaisesRegex(release.Refusal, message):
                    self.info()
                self.reset_metadata()
        with self.assertRaisesRegex(release.Refusal, "version"):
            release.inputs(self.root, "../1", self.disk["image_sha256"])
        with self.assertRaisesRegex(release.Refusal, "SHA-256"):
            release.inputs(self.root, "1.0.0", "partial")
        self.assertFalse(release.clean(None))
        self.assertTrue(release.clean(0))

    def test_larger_games_disk_is_accepted_without_changing_base(self):
        image = self.root / "build/games-edition/ciukios.img"
        original_size = image.stat().st_size
        try:
            with image.open("r+b") as stream: stream.truncate(original_size + 1024**2)
            games = deepcopy(self.games); games["image_sha256"] = release.digest(image)
            policy = deepcopy(self.policy); policy["stable"]["approved_games_image_sha256"] = games["image_sha256"]
            write_json(image.with_name("build-manifest.json"), games)
            write_json(self.root / "config/release-policy.json", policy)
            info = self.info()
            self.assertGreater(info["games_image"].stat().st_size, info["image"].stat().st_size)
            self.assertEqual(release.digest(info["image"]), self.disk["image_sha256"])
        finally:
            with image.open("r+b") as stream: stream.truncate(original_size)

    def test_real_audit(self):
        self.assertTrue(all(row["status"] == "available" for row in
                            release.build_games_edition.public_input_status(self.root)))
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            info = self.info()
            tree, sources, notices = release.audit_inputs(info, Path(temporary))
            self.assertTrue((tree / "CIUKBOOT.IMG").is_file())
            self.assertEqual({p.name for p in sources}, {"CIUKIOS.TXZ", "WINE100.TXZ"})
            self.assertEqual(len(notices), 3)
            self.assertIn(CACHE_NOTICE, [p.read_bytes() for p in info["games_notices"]])

    def test_games_approval_commit_and_missing_pin_refused(self):
        for key, value, message in (("git_revision", "f" * 40, "source commit"),
                                    ("git_dirty", True, "dirty"),
                                    ("image_sha256", "f" * 64, "approval"),
                                    ("base_image_sha256", "f" * 64, "binding")):
            with self.subTest(key=key):
                games = deepcopy(self.games); games[key] = value
                write_json(self.root / "build/games-edition/build-manifest.json", games)
                with self.assertRaisesRegex(release.Refusal, message): self.info()
                self.reset_metadata()
        policy = deepcopy(self.policy); policy["stable"]["approved_games_image_sha256"] = None
        write_json(self.root / "config/release-policy.json", policy)
        with self.assertRaisesRegex(release.Refusal, "games-edition.*approval"): self.info()
        self.reset_metadata()
        with self.assertRaisesRegex(release.Refusal, "games-edition approval"):
            release.inputs(self.root, "1.0.0", self.disk["image_sha256"], "f" * 64)
        info = self.info()
        for case in ("pin", "notice", "changed-base"):
            with self.subTest(case=case), tempfile.TemporaryDirectory(dir=self.root) as temporary:
                current = deepcopy(info)
                catalogue = json.loads(self.blobs[release.build_games_edition.CATALOG])
                if case == "pin": catalogue["titles"][0]["installed"]["files"] = []
                elif case == "notice": current["games_disk"]["games_edition"]["notices"] = []
                else: current["games_disk"]["payloads"][0]["sha256"] = "f" * 64
                with patch.object(release, "git_json", side_effect=lambda root, commit, name:
                        catalogue if name == release.build_games_edition.CATALOG else json.loads(self.blobs[name])):
                    with self.assertRaises((ValueError, release.Refusal)):
                        release.audit_inputs(current, Path(temporary))

    def test_dry_run_packages_temporarily_and_is_offline(self):
        with io.StringIO() as output, redirect_stdout(output), patch.object(release, "package", wraps=release.package) as package:
            destination = release.release(self.root, "1.0.0", self.disk["image_sha256"], True)
            printed = output.getvalue()
        self.assertFalse(self.network)
        package.assert_called_once()
        self.assertFalse(destination.exists())
        self.assertFalse((self.root / "build/releases").exists())
        self.assertIn("v1.0.0", printed)
        for artifact in release.artifacts({"version": "1.0.0"}):
            self.assertIn(artifact, printed)
        self.assertIn("streamOptimized", printed)
        self.assertNotIn("--prerelease", printed)
        self.assertIn("--target " + COMMIT, printed)
        self.assertFalse(list((self.root / "build/codex").glob("stable-audit-*")))

    def test_unsigned_publication_is_refused_before_network(self):
        path = self.root / "config/release-signing.json"
        original = path.read_bytes()
        try:
            write_json(path, {"schema_version": 1, "key_id": None})
            with patch.object(release, "release_tags") as tags, patch.object(release, "package") as package, \
                    patch.object(release, "audit_inputs") as audit, \
                    self.assertRaisesRegex(release.Refusal, "unsigned publication"):
                release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
            tags.assert_not_called()
            package.assert_not_called()
            audit.assert_not_called()
            self.assertFalse(self.network)
        finally:
            path.write_bytes(original)

    def test_blocked_gates_refuse_signed_publication_before_preparation(self):
        inventory = deepcopy(FIXTURE_GATES)
        inventory["gates"][0]["id"] = "not-yet-run"
        original = self.blobs[release.release_gates.INVENTORY]
        self.addCleanup(self.blobs.__setitem__, release.release_gates.INVENTORY, original)
        self.blobs[release.release_gates.INVENTORY] = json.dumps(inventory).encode()
        with patch.object(release, "release_tags") as tags, patch.object(release, "package") as package, \
                patch.object(release, "audit_inputs") as audit, \
                patch.object(release.release_signing, "sign") as sign, redirect_stdout(io.StringIO()), \
                self.assertRaisesRegex(release.Refusal, "release gates blocked.*not-yet-run"):
            release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
        tags.assert_not_called()
        package.assert_not_called()
        audit.assert_not_called()
        sign.assert_not_called()
        self.assertFalse(self.network)
        self.assertFalse((self.root / "build/releases").exists())

    def test_package_every_conversion_checksums_and_publication(self):
        previous = self.root / "build/releases/v0.9.2"
        previous.mkdir(parents=True)
        (previous / "old").write_text("previous release")
        config = self.root / "config/release-signing.json"
        config.write_text(json.dumps({"schema_version": 1, "key_id": "B" * 40,
                                      "keyring_directory": "isolated-test-keyring"}))
        with io.StringIO() as output, redirect_stdout(output), \
             patch.object(release.release_signing, "sign", wraps=fake_sign) as sign, \
             patch.object(release.release_signing, "verify", wraps=fake_verify) as verify:
            destination = release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
        self.assertEqual(sign.call_count, 7)  # Prefix, global, edition checksum files.
        self.assertEqual(verify.call_count, 14)  # All seven, before and after staging.
        for call in (*sign.call_args_list, *verify.call_args_list):
            self.assertEqual(call.kwargs["keyring_directory"], self.root / "isolated-test-keyring")
        self.assertFalse((self.root / "isolated-test-keyring").exists())
        self.assertEqual(destination.name, "v1.0.0")
        self.assertFalse(previous.exists())
        self.assertEqual({p.name for p in destination.iterdir()}, set(release.artifacts({"version": "1.0.0"})) | {"base", "games", "vm"})
        for line in (destination / "SHA256SUMS").read_text().splitlines():
            sha, name = line.split("  ")
            self.assertEqual(sha, release.digest(destination / name))
        groups = release.edition_artifacts({"version": "1.0.0"})
        self.assertEqual(set(groups), {"base", "games", "vm"})
        for edition, names in groups.items():
            prefix = "ciukios-1.0.0-" + edition + "-"
            sums = (destination / (prefix + "SHA256SUMS")).read_text().splitlines()
            self.assertEqual({line.split("  ")[1] for line in sums}, set(names) - {prefix + "SHA256SUMS"})
            for line in sums:
                sha, name = line.split("  ")
                self.assertEqual(sha, release.digest(destination / name))
            with zipfile.ZipFile(destination / (prefix + "sources.zip")) as archive:
                self.assertIn("SOURCES/WINE100.TXZ", archive.namelist())
            # fx-relbeta: every group carries the built commit's tester README.
            self.assertEqual((destination / (prefix + "TESTERS.md")).read_bytes(), self.blobs[release.TESTER_README])
        with zipfile.ZipFile(destination / "ciukios-1.0.0-games-disk.zip") as archive:
            self.assertEqual(hashlib.sha256(archive.read("ciukios.img")).hexdigest(), self.games["image_sha256"])
        with zipfile.ZipFile(destination / "ciukios-1.0.0-games-notices.zip") as archive:
            self.assertEqual(len([n for n in archive.namelist() if "/games/" in n]), 20)
        disk_hash = self.disk["image_sha256"]
        stem = "ciukios-1.0.0"
        with zipfile.ZipFile(destination / (stem + "-base-disk.zip")) as archive:
            self.assertEqual(set(archive.namelist()), {"ciukios.img", "README.txt"})
            with archive.open("ciukios.img") as stream:
                self.assertEqual(hashlib.file_digest(stream, "sha256").hexdigest(), disk_hash)
            self.assertIn(b"CMOV", archive.read("README.txt"))
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            temp = Path(temporary)
            for suffix, disk_name, fmt in (("-vm-qemu.zip", "ciukios.qcow2", "qcow2"),
                                            ("-vm-vmware.zip", "ciukios.vmdk", "vmdk"),
                                            ("-vm-virtualbox.zip", "ciukios.vdi", "vdi")):
                with zipfile.ZipFile(destination / (stem + suffix)) as archive:
                    archive.extract(disk_name, temp)
                    self.assertEqual(archive.testzip(), None)
                    if fmt == "qcow2":
                        self.assertTrue(archive.getinfo("run-qemu.sh").external_attr >> 16 & stat.S_IXUSR)
                        launcher = archive.read("run-qemu.sh").decode()
                        self.assertIn("pc-i440fx-9.2", launcher)
                        self.assertIn("-cpu pentium3 -m 512 -smp 1", launcher)
                        self.assertIn("-rtc base=localtime", launcher)
                        self.assertIn("hvf", launcher)
                        self.assertIn(b"whpx", archive.read("run-qemu.cmd"))
                        self.assertNotIn(b"\n", archive.read("run-qemu.cmd").replace(b"\r\n", b""))
                    elif fmt == "vdi":
                        self.assertEqual(set(archive.namelist()), {"ciukios.vdi", "create-vm.sh", "create-vm.cmd", "README.txt"})
                        self.assertTrue(archive.getinfo("create-vm.sh").external_attr >> 16 & stat.S_IXUSR)
                        # fx-vmpack: the packaged scripts are the generators' output,
                        # whose devices VMPackageDevices compares with the document.
                        shell_vbox, cmd_vbox = release.vbox_scripts()
                        self.assertEqual(archive.read("create-vm.sh").decode(), shell_vbox)
                        self.assertEqual(archive.read("create-vm.cmd").decode(), cmd_vbox)
                        self.assertEqual(archive.read("README.txt").decode(), release.VBOX_README)
                        script = shell_vbox + cmd_vbox
                        for key in ("--memory 512", "--ioapic off", "--controller PIIX4", "--nic-type1 82540EM",
                                    "--audio-controller ac97", "--audio-codec stac9700", "--graphicscontroller vmsvga",
                                    "--medium emptydrive", "ciukios.vdi"):
                            self.assertIn(key, script)
                        self.assertIn("%VBM%", cmd_vbox)
                        self.assertIn('"%~dp0serial.log"', cmd_vbox)
                        self.assertIn('"$PWD/serial.log"', shell_vbox)
                    else:
                        self.assertEqual(set(archive.namelist()), {"ciukios.vmdk", "ciukios.vmx", "README.txt"})
                        vmx = archive.read("ciukios.vmx")
                        self.assertEqual(vmx.decode(), release.vmx())
                        for setting in (b'virtualDev = "es1371"', b'virtualDev = "e1000"', b'ide0:0.present = "TRUE"',
                                        b'svga.vramSize = "33554432"', b'chipset.motherboardLayout = "i440bx"'):
                            self.assertIn(setting, vmx)
                info = json.loads(run("qemu-img", "info", "--output=json", "-f", fmt, temp / disk_name).stdout)
                self.assertEqual(info["format"], fmt)
                if fmt == "vmdk":
                    self.assertEqual(info["format-specific"]["data"]["create-type"], "monolithicSparse")
                run("qemu-img", "compare", "-f", "raw", "-F", fmt, self.root / "build/f0/ciukios.img", temp / disk_name)
            ova = destination / (stem + "-vm-appliance.ova")
            with tarfile.open(ova) as archive:
                self.assertEqual(archive.getnames(), ["ciukios.ovf", "ciukios.mf", "ciukios-stream.vmdk"])
                xml = archive.extractfile("ciukios.ovf").read()
                for name in archive.getnames():
                    with archive.extractfile(name) as source, (temp / name).open("wb") as target:
                        shutil.copyfileobj(source, target)
                for line in (temp / "ciukios.mf").read_text().splitlines():
                    name, sha = re.fullmatch(r"SHA1\((.+)\)= ([0-9a-f]{40})", line).groups()
                    self.assertEqual(sha, release.digest(temp / name, "sha1"))
            self.assertEqual(ova.read_bytes()[257:263], b"ustar\0")
            validate_ovf(self, xml, temp / "ciukios-stream.vmdk", (self.root / "build/f0/ciukios.img").stat().st_size)
            run("qemu-img", "compare", "-f", "raw", "-F", "vmdk", self.root / "build/f0/ciukios.img", temp / "ciukios-stream.vmdk")
        self.assertEqual(release.digest(destination / (stem + "-base-setup.iso")), self.cd["iso"]["sha256"])
        with zipfile.ZipFile(destination / (stem + "-base-sources.zip")) as archive:
            self.assertEqual(set(archive.namelist()), {"SOURCES/CIUKIOS.TXZ", "SOURCES/WINE100.TXZ"})
        with zipfile.ZipFile(destination / (stem + "-base-notices.zip")) as archive:
            self.assertEqual(len(archive.namelist()), 3)
        notes = (destination / "RELEASE-NOTES.md").read_text()
        for value in (COMMIT, disk_hash, "Fixture release.", "not a hybrid USB", "Include the hypervisor, its version"):
            self.assertIn(value, notes)
        self.assertNotIn("Old.", notes)
        self.assertEqual(len(self.network), 4)
        publications = [c for c in self.network if c[1:3] == ("release", "create")]
        self.assertEqual([c[3] for c in publications], ["v1.0.0", "v1.0.0-games", "v1.0.0-vm"])
        for edition, publish in zip(("base", "games", "vm"), publications):
            self.assertIn(str(destination / edition / "SHA256SUMS"), publish)
            for other in {"base", "games", "vm"} - {edition}:
                self.assertFalse(any("ciukios-1.0.0-" + other + "-" in arg for arg in publish))
        release.prepared_releases(self.info(), destination)
        publish = publications[0]
        self.assertNotIn("--prerelease", publish)
        self.assertEqual(publish[publish.index("--target") + 1], COMMIT)

    def test_bad_fat_manifest_and_commercial_nested_payload(self):
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            scratch = Path(temporary)
            audit = release.PayloadAudit(self.root, [], set())
            for bad in (self.disk["payloads"][:-1], self.disk["payloads"] + [self.disk["payloads"][0]],
                        [dict(p, sha256="f" * 64) for p in self.disk["payloads"]]):
                with self.assertRaises(release.Refusal):
                    audit.fat(self.root / "build/f0/ciukios.img", scratch, bad)
            nested = scratch / "commercial.zip"
            with zipfile.ZipFile(nested, "w") as archive:
                archive.writestr("games/DOOM.WAD", b"commercial data")
            with self.assertRaisesRegex(release.Refusal, "commercial game"):
                audit.file(nested, "innocent.zip", scratch)

    def test_private_paths_content_and_archive_traversal(self):
        for name in ("legacy/local/a", "ciukios/third_party/mswin98rskt/book", "third_party/drivers/d.bin",
                     "../outside", "C:/drivers/a", "a/../../b", "a\nname"):
            with self.subTest(name=name), self.assertRaises(release.Refusal):
                release.safe_name(name)
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            scratch = Path(temporary)
            private = self.root / "third_party/drivers/secret.bin"
            private.parent.mkdir(parents=True, exist_ok=True)
            private.write_bytes(b"private driver pack content" * 10)
            self.addCleanup(lambda: shutil.rmtree(self.root / "third_party", ignore_errors=True))
            renamed = scratch / "renamed.bin"
            renamed.write_bytes(private.read_bytes())
            audit = release.PayloadAudit(self.root, [], set())
            with self.assertRaisesRegex(release.Refusal, "private payload content"):
                audit.file(renamed, "renamed.bin", scratch)
            for name in ("../secret", "third_party/mswin98rskt/renamed"):
                archive_path = scratch / "bad.zip"
                with zipfile.ZipFile(archive_path, "w") as archive:
                    archive.writestr(name, b"payload")
                with self.assertRaises(release.Refusal):
                    audit.file(archive_path, "bad.zip", scratch)

    def test_source_archive_mismatch_is_refused(self):
        source = self.root / "iso-tree/SOURCES/CIUKIOS.TXZ"
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            bad = Path(temporary) / "bad.txz"
            with tarfile.open(source, "r:xz") as original, tarfile.open(bad, "w:xz") as archive:
                for entry in original.getmembers():
                    data = original.extractfile(entry).read()
                    if entry.name.endswith("wine-upper.json"):
                        data += b"changed"
                    entry.size = len(data)
                    archive.addfile(entry, io.BytesIO(data))
            with self.assertRaisesRegex(release.Refusal, "differs from built commit"):
                release.verify_source_archive(bad, self.root, COMMIT, self.info()["config"])

    def test_source_archive_modes_links_and_duplicate_entries_are_refused(self):
        source = self.root / "iso-tree/SOURCES/CIUKIOS.TXZ"
        for case in ("mode", "link", "duplicate"):
            with self.subTest(case=case), tempfile.TemporaryDirectory(dir=self.root) as temporary:
                bad = Path(temporary) / "bad.txz"
                with tarfile.open(source, "r:xz") as original, tarfile.open(bad, "w:xz") as archive:
                    for i, entry in enumerate(original.getmembers()):
                        data = original.extractfile(entry).read()
                        if not i and case == "mode":
                            entry.mode = 0o755
                        if not i and case == "link":
                            entry.type = tarfile.SYMTYPE
                            entry.linkname = "other.c"
                            entry.size = 0
                        archive.addfile(entry, io.BytesIO(data))
                        if not i and case == "duplicate":
                            archive.addfile(entry, io.BytesIO(data))
                with self.assertRaises(release.Refusal):
                    release.verify_source_archive(bad, self.root, COMMIT, self.info()["config"])

    def test_ovf_schema_rule_checks_reject_invalid_descriptors(self):
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            disk = Path(temporary) / "ciukios-stream.vmdk"
            disk.write_bytes(b"descriptor-only fixture")
            xml = release.ovf_descriptor(disk, 4096, "1.0.0")
            validate_ovf(self, xml, disk, 4096)
            for before, after in ((b"/ovf/envelope/1", b"/ovf/envelope/9"),
                                  (b'ovf:fileRef="file1"', b'ovf:fileRef="missing"'),
                                  (b"ovf:/disk/disk1", b"ovf:/disk/missing"),
                                  (b">512<", b">1024<"),
                                  (b">PIIX4<", b">SATA<"),
                                  # fx-vmpack revert rows: the former descriptor's choices.
                                  (b">vmx-10<", b">vmx-07<"),
                                  (b">ensoniq1371<", b">ensoniq.es1371<"),
                                  (b'<ovf:Item ovf:required="false">\n        <rasd:ElementName>SVGA display',
                                   b"<ovf:Item>\n        <rasd:ElementName>SVGA display"),
                                  (b"<rasd:Parent>4</rasd:Parent>", b"<rasd:Parent>3</rasd:Parent>"),
                                  (b"<rasd:Address>1</rasd:Address>", b"<rasd:Address>0</rasd:Address>"),
                                  (b"<ovf:Item>\n        <rasd:AutomaticAllocation>true</rasd:AutomaticAllocation>\n"
                                   b"        <rasd:Connection>",
                                   b'<ovf:Item ovf:required="false">\n        <rasd:AutomaticAllocation>true'
                                   b"</rasd:AutomaticAllocation>\n        <rasd:Connection>"),
                                  (b">E1000<", b">PCNet32<")):
                with self.subTest(before=before):
                    self.assertIn(before, xml)
                    with self.assertRaises((AssertionError, AttributeError)):
                        validate_ovf(self, xml.replace(before, after), disk, 4096)

    def test_tar_links_and_special_files(self):
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            scratch = Path(temporary)
            path = scratch / "source.txz"
            audit = release.PayloadAudit(self.root, [], set())
            for target, allowed in (("../common/source.c", True), ("../../../escape", False),
                                     ("/absolute", False)):
                with tarfile.open(path, "w:xz") as archive:
                    entry = tarfile.TarInfo("upstream/tests/link.c")
                    entry.type = tarfile.SYMTYPE
                    entry.linkname = target
                    archive.addfile(entry)
                if allowed:
                    audit.file(path, "source.txz", scratch)
                else:
                    with self.assertRaisesRegex(release.Refusal, "unsafe source tar link"):
                        audit.file(path, "source.txz", scratch)
            with tarfile.open(path, "w:xz") as archive:
                entry = tarfile.TarInfo("upstream/device")
                entry.type = tarfile.CHRTYPE
                archive.addfile(entry)
            with self.assertRaisesRegex(release.Refusal, "special tar member"):
                audit.file(path, "source.txz", scratch)

    def test_accelerator_launcher_fallback_with_stub(self):
        # Execute only the generated shell glue against Python stubs, never QEMU.
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            scratch = Path(temporary)
            launcher = scratch / "run-qemu.sh"
            launcher.write_text(release.qemu_launchers()[0])
            uname = scratch / "uname"
            uname.write_text('#!/bin/sh\ncase "$1" in -s) echo Darwin;; *) echo x86_64;; esac\n')
            uname.chmod(0o755)
            emulator = scratch / "emulator-stub"
            emulator.write_text(
                "#!" + sys.executable + "\nimport json, pathlib, sys\n"
                "if sys.argv[1:] == ['-accel', 'help']:\n print('hvf\\ntcg'); sys.exit(0)\n"
                "with pathlib.Path(__file__).with_suffix('.log').open('a') as f:\n"
                " f.write(json.dumps(sys.argv[1:]) + '\\n')\n"
                "sys.exit(1 if sys.argv[2] == 'hvf' else 0)\n")
            emulator.chmod(0o755)
            import os
            environment = dict(os.environ, QEMU=str(emulator), PATH=str(scratch) + os.pathsep + os.environ["PATH"])
            result = subprocess.run(["sh", str(launcher), "-serial", "file:session.log"], env=environment,
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            calls = [json.loads(line) for line in emulator.with_suffix(".log").read_text().splitlines()]
            self.assertEqual([args[1] for args in calls], ["hvf", "tcg"])
            self.assertEqual(calls[-1][-2:], ["-serial", "file:session.log"])

    def test_upload_failure_retains_prepared_release(self):
        # Keep the three-package preparation guard active during transport failure.
        original_package = release.package
        def prepare(info, directory, scratch, sources, notices):
            original_package(info, directory, scratch, sources, notices)
            (directory / "prepared").write_text("all three packages prepared")
        original = release.command
        def fail_upload(*args, **kwargs):
            if args[:3] == ("gh", "release", "create"):
                raise release.Refusal("simulated upload failure")
            return original(*args, **kwargs)
        with patch.object(release, "package", prepare), patch.object(release, "command", fail_upload), \
                io.StringIO() as output, redirect_stdout(output):
            with self.assertRaisesRegex(release.Refusal, "upload failure"):
                release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
        self.assertTrue((self.root / "build/releases/v1.0.0/prepared").is_file())

    def test_missing_source_notices_and_unlisted_iso_refused(self):
        info = self.info()
        for case in ("source", "notices", "unlisted", "components", "pin"):
            with self.subTest(case=case), tempfile.TemporaryDirectory(dir=self.root) as temporary:
                current = deepcopy(info)
                if case == "source":
                    del current["cd"]["archives"]["WINE100.TXZ"]
                elif case == "notices":
                    current["config"]["components"][0]["licence_files"].append("missing-notice.txt")
                elif case == "unlisted":
                    current["cd"]["iso_tree"] = current["cd"]["iso_tree"][:-1]
                elif case == "components":
                    current["cd"]["components"]["present"] = []
                else:
                    current["config"]["archives"]["WINE100.TXZ"]["key"] = "wrong-pin"
                with self.assertRaises((release.Refusal, KeyError)):
                    release.audit_inputs(current, Path(temporary))

    def test_failed_preparation_preserves_old_release(self):
        previous = self.root / "build/releases/v0.9.2"
        previous.mkdir(parents=True)
        with patch.object(release, "package", side_effect=release.Refusal("conversion failed")), \
                io.StringIO() as output, redirect_stdout(output):
            with self.assertRaisesRegex(release.Refusal, "conversion failed"):
                release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
        self.assertTrue(previous.exists())
        self.assertFalse((previous.parent / "v1.0.0").exists())
        self.assertFalse(any(call[1:3] == ("release", "create") for call in self.network))

    def test_missing_edition_prevents_any_publication(self):
        original = release.package
        for missing in ("base", "games", "vm"):
            def incomplete(info, directory, *args):
                original(info, directory, *args)
                names = release.edition_artifacts(info)[missing]
                (directory / names[0]).unlink()
            with self.subTest(missing=missing), patch.object(release, "package", side_effect=incomplete), \
                 io.StringIO() as output, redirect_stdout(output):
                self.network.clear()
                with self.assertRaisesRegex(release.Refusal, "release not prepared"):
                    release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
                self.assertFalse(any(c[1:3] == ("release", "create") for c in self.network))

    def test_unrelated_output_and_existing_destination_refused(self):
        directory = self.root / "build/releases"
        directory.mkdir(parents=True)
        unrelated = directory / "unrelated.zip"
        unrelated.write_text("keep")
        with self.assertRaisesRegex(release.Refusal, "unrelated"):
            release.release(self.root, "1.0.0", self.disk["image_sha256"], True)
        unrelated.unlink()
        (directory / "v1.0.0").mkdir()
        with self.assertRaisesRegex(release.Refusal, "already exists"):
            release.release(self.root, "1.0.0", self.disk["image_sha256"], True)

    def test_prerelease_stages(self):
        for stage in ("alpha", "beta", "rc"):
            with self.subTest(stage=stage), tempfile.TemporaryDirectory(dir=self.root) as temporary:
                root = Path(temporary)
                disk, _, _, blobs, source_files = fixture(root, stage)
                version = "1.0.0-" + stage + ".1"
                with patch.object(release, "git_bytes", lambda root, commit, name: blobs[name]), \
                     patch.object(release, "source_files", lambda *args: deepcopy(source_files)):
                    with io.StringIO() as output, redirect_stdout(output):
                        release.release(root, version, disk["image_sha256"], True)
                        printed = output.getvalue()
                    self.assertIn('"tag": "v' + version + '"', printed)
                    self.assertIn("--prerelease", printed)
                    identities = release.release_identities({"version": version})
                    self.assertEqual({r["tag"] for r in identities.values()},
                                     {"v" + version, "v" + version + "-games", "v" + version + "-vm"})
                    self.assertEqual(printed.count("gh release create "), 3)
                    self.assertIn("Fixture " + stage + " notes", release.inputs(root, version, disk["image_sha256"])["channel_notes"])
                    with patch.object(release, "git_bytes", side_effect=lambda root, commit, name: b" " if name.endswith(f"{stage}.md") else blobs[name]):
                        with self.assertRaisesRegex(release.Refusal, "empty .* release notes"):
                            release.inputs(root, version, disk["image_sha256"])
                    policy_path = root / "config/release-policy.json"
                    policy = json.loads(policy_path.read_text())
                    policy['stable']['owner_approved'] = False
                    write_json(policy_path, policy)
                    with self.assertRaisesRegex(release.Refusal, "approval"):
                        release.inputs(root, version, disk["image_sha256"])

    def test_exact_tag_refusal_local_and_remote(self):
        for remote in (False, True):
            for suffix in ("", "-games", "-vm"):
                with self.subTest(remote=remote, suffix=suffix), patch.object(release, "release_tags", return_value=["v1.0.0" + suffix]):
                    with self.assertRaisesRegex(release.Refusal, "tag already exists"):
                        release.release(self.root, "1.0.0", self.disk["image_sha256"], not remote)

    def test_full_version_title_and_flag(self):
        for value, title in (("1.0.0", "CiukiOS 1.0.0"),
                             ("1.0.0-alpha.2", "CiukiOS 1.0.0 Alpha 2"),
                             ("1.0.0-beta.1", "CiukiOS 1.0.0 Beta 1"),
                             ("1.0.0-rc.1", "CiukiOS 1.0.0 Release Candidate 1")):
            self.assertEqual(release.release_title(value), title)
            info = dict(version=value, tag="v" + value, commit=COMMIT, title=title)
            command = release.publication_command(info, self.root)
            self.assertEqual("--prerelease" in command, "-" in value)

    def test_generated_public_files_name_no_pc_models(self):
        destination = None
        with io.StringIO() as output, redirect_stdout(output):
            destination = release.release(self.root, "1.0.0", self.disk["image_sha256"], False)
        texts = [destination / "RELEASE-NOTES.md"]
        for suffix in ("-base-disk.zip", "-vm-qemu.zip", "-vm-vmware.zip", "-vm-virtualbox.zip"):
            with zipfile.ZipFile(destination / ("ciukios-1.0.0" + suffix)) as archive:
                texts += [archive.read(n).decode() for n in archive.namelist() if n.endswith((".txt", ".sh", ".cmd", ".vmx"))]
        texts = [t.read_text() if isinstance(t, Path) else t for t in texts]
        texts.append(release.ovf_descriptor_text() if hasattr(release, "ovf_descriptor_text") else "")
        texts.append(" ".join(release.publication_command(
            {"tag": "v", "commit": COMMIT, "title": "t", "version": "1.0.0", "channel": "alpha"}, destination)))
        for text in texts:
            self.assertIsNone(release.PUBLIC_FORBIDDEN.search(text), text[:80])
        self.assertIsNone(release.PUBLIC_FORBIDDEN.search(release.DISK_README + release.VM_README))
        self.assertIsNotNone(release.PUBLIC_FORBIDDEN.search("a ThinkPad T23"))
        self.assertIsNotNone(release.PUBLIC_FORBIDDEN.search("Armada E500"))

    def test_real_changelog_and_public_doc_name_no_pc_models(self):
        for value in ("1.0.0-alpha.1", "1.0.0-alpha.2", "1.0.0-beta.1"):
            section = release.changelog_section((ROOT / "CHANGELOG.md").read_text(), value)
            if value != "1.0.0-alpha.1":
                self.assertIn("Known issues", section)
            self.assertIsNone(release.PUBLIC_FORBIDDEN.search(section))
        for channel in ("alpha", "beta", "rc"):
            doc = (ROOT / f"docs/release-notes-1.0-{channel}.md").read_text()
            self.assertIsNone(release.PUBLIC_FORBIDDEN.search(doc))

    def test_cli_refuses_without_approval(self):
        result = run(sys.executable, ROOT / "scripts/release_stable.py", "--help")
        self.assertIn(b"--dry-run", result.stdout)
        # Main entry point is the actual tracked default policy, never the fixture's grant.
        result = subprocess.run([sys.executable, str(ROOT / "scripts/release_stable.py"),
                                 "--version", "1.0.0", "--approved-image-sha256", "f" * 64,
                                 "--approved-games-image-sha256", "e" * 64, "--dry-run"],
                                capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("explicit owner approval", result.stderr)


class SmallReleaseTests(unittest.TestCase):
    def test_cd_size_budget_requires_limit_and_consistent_headroom(self):
        row = {"iso": {"bytes": 4096, "limit_bytes": 8192, "headroom_bytes": 4096}}
        self.assertEqual(release.cd_size(row)["headroom_sectors"], 2)
        for change in ({"limit_bytes": None}, {"limit_bytes": 8193}, {"headroom_bytes": 0},
                       {"bytes": 16384, "headroom_bytes": -8192}):
            with self.subTest(change=change), self.assertRaises(release.Refusal):
                release.cd_size({"iso": dict(row["iso"], **change)})

    def test_actual_git_source_oracle(self):
        # Read-only Git query against an existing tracked file, no fixture commits.
        commit = release.command("git", "rev-parse", "HEAD", root=ROOT)
        files = release.source_files(ROOT, commit, ["config/version.json"])
        data = release.git_bytes(ROOT, commit, "config/version.json")
        expected = hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest()
        self.assertEqual(files, {"ciukios/config/version.json": ("100644", expected)})

    def test_tag_discovery_keeps_exact_collision_and_ignores_prefixes(self):
        for version in ('1.0.0', '1.0.0-beta.1', '1.0.0-rc.1'):
            tag = 'v' + version
            with patch.object(release, 'command', side_effect=[tag + '\n' + tag + '0',
                 json.dumps([{'ref': 'refs/tags/' + tag}, {'ref': 'refs/tags/' + tag + '1'}])]) as command:
                self.assertIn(tag, release.release_tags(ROOT, version, True))
                self.assertEqual(command.call_count, 2)
                self.assertEqual(command.call_args_list[0].args[:2], ('git', 'for-each-ref'))
                self.assertEqual(command.call_args_list[0].args[3:], tuple(
                    'refs/tags/' + tag + suffix for suffix in ('', '-games', '-vm')))
            with patch.object(release, 'command', return_value=tag + '0') as command:
                self.assertNotIn(tag, release.release_tags(ROOT, version, False))
                self.assertEqual(command.call_count, 1)

    def test_local_edition_tags_with_real_git_matching(self):
        # Isolated loose refs to the existing commit: no commits, index or
        # tag changes in the source worktree, and no GitHub transport.
        commit = release.command('git', 'rev-parse', 'HEAD', root=ROOT)
        common = Path(release.command('git', 'rev-parse', '--git-common-dir', root=ROOT))
        objects = (ROOT / common / 'objects').resolve()
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary)
            run('git', 'init', '--bare', repo)
            (repo / 'objects/info/alternates').write_text(str(objects) + '\n')
            for version in ('1.0.0', '1.0.0-beta.1', '1.0.0-rc.1'):
                tag = 'v' + version
                unrelated = [repo / 'refs/tags' / (tag + suffix)
                             for suffix in ('0', '-games0', '-vm0')]
                for ref in unrelated:
                    ref.write_text(commit + '\n')
                for suffix in ('', '-games', '-vm'):
                    ref = repo / 'refs/tags' / (tag + suffix)
                    ref.write_text(commit + '\n')
                    self.assertEqual(release.release_tags(repo, version, False), [tag + suffix])
                    ref.unlink()
                self.assertEqual(release.release_tags(repo, version, False), [])
                for ref in unrelated:
                    ref.unlink()

    def test_full_version_changelog(self):
        both = "## Versioning\nscheme\n## 1.0.0-beta.1 (formerly labelled 1.0.1 beta)\nb\n## 1.0.0-alpha.2\na\n## 1.0.0\nstable"
        self.assertIn("\nb", release.changelog_section(both, "1.0.0-beta.1"))
        self.assertEqual(release.changelog_section(both, "1.0.0-alpha.2"), "## 1.0.0-alpha.2\na")
        self.assertEqual(release.changelog_section(both, "1.0.0"), "## 1.0.0\nstable")
        for value in ("1.0.0-beta.10", "1.0.1"):
            with self.assertRaises(release.Refusal):
                release.changelog_section(both, value)

    def test_push_prereleases_remain_suspended(self):
        policy = json.loads((ROOT / "config/release-policy.json").read_text())
        self.assertEqual(policy["main"], "suspended")
        self.assertFalse(policy["stable"]["owner_approved"])
        self.assertIsNone(policy["stable"]["approved_image_sha256"])


# fx-vmpack: the packaged VM configurations against the qualified machines in
# docs/validation/iso-vm-configurations.md. Cells are derived from the actual
# generated VMX, VBoxManage command lines and QEMU options; unknown values
# raise KeyError, so a changed device cannot fall back to descriptive text.
VM_DOC = ROOT / "docs/validation/iso-vm-configurations.md"
MIB = 1048576
EXACT_ROWS = ("Chipset / virtual hardware", "CPU / RAM", "Firmware", "NIC", "Sound", "Video", "Input")
PACKAGE_ROWS = ("Disk", "CD", "Serial", "First boot order")
# The devices of the former packages (before fx-vmpack), kept as revert rows.
FORMER_VBOX_MODIFY = ("VBoxManage modifyvm CiukiOS --memory 512 --vram 16 --cpus 1 --ioapic off --firmware bios "
                      "--graphicscontroller vboxvga --nic1 nat --nictype1 Am79C973 --audiocontroller ac97 "
                      "--audiocodec ad1980 --rtcuseutc off --boot1 disk --boot2 none --boot3 none --boot4 none")
FORMER_VMX = ('config.version = "8"\nvirtualHW.version = "7"\ndisplayName = "CiukiOS"\nguestOS = "other"\n'
              'firmware = "bios"\nmemsize = "512"\nnumvcpus = "1"\nide0:0.present = "TRUE"\n'
              'ide0:0.fileName = "ciukios.vmdk"\nethernet0.present = "TRUE"\nethernet0.virtualDev = "e1000"\n'
              'ethernet0.connectionType = "nat"\nethernet0.addressType = "generated"\nsound.present = "TRUE"\n'
              'sound.virtualDev = "es1371"\nsvga.present = "TRUE"\nrtc.diffFromUTC = "0"\n')


def doc_table(document, heading, column):
    """The first Markdown table under a '## ' heading, one column, backticks dropped."""
    section = document.split("\n## " + heading + "\n", 1)[1].split("\n## ", 1)[0]
    lines = []
    for line in section.splitlines():
        if line.startswith("|"):
            lines.append(line)
        elif lines:
            break
    header = [cell.strip() for cell in lines[0].strip("|").split("|")]
    rows = {}
    for line in lines[2:]:
        cells = [cell.strip().replace("`", "") for cell in line.strip("|").split("|")]
        if len(cells) != len(header) or cells[0] in rows:
            raise AssertionError("malformed table row: " + line)
        rows[cells[0]] = cells[header.index(column)]
    return rows


def flag_values(args):
    """VBoxManage/QEMU argv as (flag, values) pairs, in order."""
    pairs = []
    for arg in args:
        if arg.startswith("-"):
            pairs.append((arg, []))
        else:
            pairs[-1][1].append(arg)
    return [(flag, tuple(values)) for flag, values in pairs]


def one(pairs, flag):
    found = [values for name, values in pairs if name == flag]
    if len(found) != 1:
        raise AssertionError(f"{flag}: {len(found)} occurrences")
    return found[0][0] if len(found[0]) == 1 else found[0]


def conversion(name):
    """(format, options) of the packaging conversion that writes one disk member."""
    for args in release.conversion_commands(Path("ciukios.img"), Path("out")):
        if Path(args[-1]).name == name:
            fmt = args[args.index("-O") + 1]
            return fmt, dict(o.split("=") for o in args[args.index("-o") + 1].split(",")) if "-o" in args else {}
    raise AssertionError("no conversion writes " + name)


def vmware_cells(keys):
    flag = {"TRUE": True, "FALSE": False}
    for key in ("ethernet0.present", "ethernet0.startConnected", "sound.present", "sound.startConnected",
                "sound.autodetect", "ide0:0.present", "ide1:0.present", "serial0.present", "serial0.startConnected"):
        if not flag[keys[key]]:
            raise AssertionError(key + " is not enabled")
    if keys["chipset.motherboardLayout"] != "i440bx" or flag[keys["svga.autodetect"]] or int(keys["svga.vramSize"]) % MIB:
        raise AssertionError("VMware layout or SVGA memory not pinned")
    if "rtc.diffFromUTC" in keys:
        raise AssertionError("rtc.diffFromUTC moves the local-time CMOS clock")
    if any(flag[keys[k]] for k in ("usb.present", "ehci.present", "usb_xhci.present", "mouse.vusb.enable",
                                   "keyboard.vusb.enable")):
        raise AssertionError("USB input would replace PS/2")
    fmt, options = conversion(keys["ide0:0.fileName"])
    empty_cd = (keys["ide1:0.deviceType"] in ("atapi-cdrom", "cdrom-raw") and keys["ide1:0.fileName"] == "auto detect") \
        or (keys["ide1:0.deviceType"] == "cdrom-image" and keys["ide1:0.fileName"] in ("", "emptyBackingString"))
    if keys["bios.hddOrder"] != "ide0:0" or "/" in keys["serial0.fileName"] or not empty_cd:
        raise AssertionError("VMware media keys")
    return {
        "Chipset / virtual hardware": "440BX-compatible legacy PC, VM hardware " + keys["virtualHW.version"],
        "CPU / RAM": f'{keys["numvcpus"]} virtual CPU, {keys["memsize"]} MiB',
        "Firmware": {"bios": "BIOS (not EFI)"}[keys["firmware"]],
        "NIC": {"e1000": "e1000 (8086:100f)"}[keys["ethernet0.virtualDev"]] + ", "
               + {"nat": "NAT"}[keys["ethernet0.connectionType"]] + ", enabled and connected",
        "Sound": {"es1371": "ES1371 (1274:1371)"}[keys["sound.virtualDev"]] + ", enabled, host default output",
        "Video": f'VMware SVGA (15ad:0405), {int(keys["svga.vramSize"]) // MIB} MiB VRAM, 3D '
                 + {"TRUE": "enabled", "FALSE": "disabled"}[keys["mks.enable3d"]],
        "Input": "PS/2 keyboard and mouse",
        "Disk": f'Packaged {options["subformat"]} {fmt.upper()} {keys["ide0:0.fileName"]}, '
                + {"ide": "PIIX4 IDE (8086:7111)"}[options["adapter_type"]] + " primary master ide0:0, "
                + {"ata-hardDisk": "enabled"}[keys["ide0:0.deviceType"]],
        "CD": "Empty, PIIX4 IDE (8086:7111) secondary master ide1:0, present, "
              + {"FALSE": "not connected at power on", "TRUE": "connected at power on"}[keys["ide1:0.startConnected"]],
        "Serial": {"file": "COM1 file "}[keys["serial0.fileType"]] + keys["serial0.fileName"] + " in VM directory",
        "First boot order": {"hdd": "HDD", "cdrom,hdd": "CD, HDD"}[keys["bios.bootOrder"]],
    }


def vbox_calls(lines, serial):
    return [shlex.split(line.replace("@SERIAL@", shlex.quote(str(serial))))[1:] for line in lines]


def vbox_cells(calls, folder):
    modify = flag_values(next(c for c in calls if c[0] == "modifyvm")[2:])
    controller = flag_values(next(c for c in calls if c[0] == "storagectl")[2:])
    attached = {}
    for call in calls:
        if call[0] == "storageattach":
            pairs = flag_values(call[2:])
            if one(pairs, "--storagectl") != one(controller, "--name"):
                raise AssertionError("attachment on another controller")
            attached[one(pairs, "--type")] = pairs
    if set(attached) != {"hdd", "dvddrive"}:
        raise AssertionError("expected one disk and one optical drive")
    for key in ("--audio-enabled", "--audio-out", "--cable-connected1"):
        if one(modify, key) != "on":
            raise AssertionError(key + " is not on")
    if one(modify, "--audio-driver") != "default" or one(controller, "--bootable") != "on" \
            or one(controller, "--add") != "ide" or (one(modify, "--keyboard"), one(modify, "--mouse")) != ("ps2", "ps2"):
        raise AssertionError("VirtualBox audio driver, controller or input")
    if [one(modify, f"--boot{n}") for n in (2, 3, 4)] != ["none"] * 3:
        raise AssertionError("boot order beyond the disk")
    mode, path = one(modify, "--uart-mode1")
    if mode != "file" or Path(path) != folder / "serial.log":
        raise AssertionError("serial file outside the package folder")
    storage = {"PIIX4": "PIIX4 IDE (8086:7111)"}[one(controller, "--controller")]
    hdd, dvd = attached["hdd"], attached["dvddrive"]
    fmt, _ = conversion(one(hdd, "--medium"))
    return {
        "Chipset / virtual hardware": one(modify, "--chipset").upper() + ", ACPI " + one(modify, "--acpi")
                                      + ", IOAPIC " + one(modify, "--ioapic"),
        "CPU / RAM": f'{one(modify, "--cpus")} virtual CPU, {one(modify, "--memory")} MiB',
        "Firmware": {"bios": "BIOS (not EFI)"}[one(modify, "--firmware")],
        "NIC": {"82540EM": "Intel 82540EM e1000 (8086:100e)"}[one(modify, "--nic-type1")] + ", "
               + {"nat": "NAT"}[one(modify, "--nic1")] + ", enabled and connected",
        "Sound": {"ac97": "ICH AC'97 (8086:2415)"}[one(modify, "--audio-controller")] + " / "
                 + {"stac9700": "STAC9700 (83847600)"}[one(modify, "--audio-codec")] + ", enabled, host default output",
        "Video": {"vmsvga": "VMSVGA (15ad:0405)"}[one(modify, "--graphicscontroller")] + ", "
                 + one(modify, "--vram") + " MiB VRAM, 3D " + {"on": "enabled", "off": "disabled"}[one(modify, "--accelerate-3d")],
        "Input": "PS/2 keyboard and mouse",
        "Disk": f"Packaged {fmt.upper()} {one(hdd, '--medium')}, {storage} port {one(hdd, '--port')}/device "
                f"{one(hdd, '--device')}, enabled",
        "CD": {"emptydrive": "Empty"}[one(dvd, "--medium")] + f", {storage} port {one(dvd, '--port')}/device "
              f"{one(dvd, '--device')}, enabled",
        "Serial": {"16550A": "16550A"}[one(modify, "--uart-type1")] + " COM1 "
                  + {("0x3f8", "4"): "0x3f8 IRQ4"}[one(modify, "--uart1")] + ", absolute serial.log in the package folder",
        "First boot order": {"disk": "disk", "dvd": "DVD"}[one(modify, "--boot1")],
    }


def qemu_cells(options, gate=None):
    """Cells of the QEMU column (gate=extra launcher arguments of the ISO
    command) or of the QEMU package rows (gate=None)."""
    base = [name for name, _ in flag_values(shlex.split(options))]
    pairs = flag_values(shlex.split(options) + list(gate["args"] if gate else ()))
    names = [name for name, _ in pairs]
    if {"-bios", "-pflash", "-nodefaults", "-usb", "-serial", "-cdrom"} & set(base) or names.count("-device") != 1:
        raise AssertionError("QEMU launcher firmware, defaults, USB, serial or extra devices")
    drive = dict(o.split("=") for o in one(pairs, "-drive").split(","))
    fmt, _ = conversion(drive["file"])
    if (drive["format"], drive["if"], drive["index"]) != (fmt, "ide", "0"):
        raise AssertionError("system disk is not the converted IDE primary master")
    ide = {"pc-i440fx-9.2": "PIIX3 IDE (8086:7010)"}[one(pairs, "-machine")]
    boot = [values[0] for name, values in pairs if name == "-boot"][-1]  # QEMU: the last order wins
    cells = {
        "Chipset / virtual hardware": {"pc-i440fx-9.2": "i440FX/PIIX3 pc-i440fx-9.2, ACPI on"}[one(pairs, "-machine")],
        "CPU / RAM": f'{one(pairs, "-smp")} virtual CPU ({one(pairs, "-cpu")}), {one(pairs, "-m")} MiB',
        "Firmware": "BIOS (not EFI)",
        "NIC": {"user,model=e1000": "e1000 82540EM (8086:100e), user-mode NAT, enabled and connected"}[one(pairs, "-nic")],
        "Sound": {"AC97": "ICH AC'97 (8086:2415) / STAC9700 (83847600), enabled, host default output"}[one(pairs, "-device")],
        "Video": {"std": "Standard VGA (1234:1111), VBE through display.vesa, 16 MiB VRAM, no 3D"}[one(pairs, "-vga")],
        "Input": "PS/2 keyboard and mouse",
    }
    if gate:
        cells.update({
            "Disk": f"New {gate['size']} GiB {fmt}, {ide} primary master index {drive['index']}, enabled",
            "CD": {True: f"ISO, {ide} secondary master index 2, enabled"}["-cdrom" in names],
            "Serial": {"file:serial.log": "16550A COM1 0x3f8 IRQ4, file serial.log in the run directory"}[one(pairs, "-serial")],
            "First boot order": {"order=dc": "CD, HDD"}[boot],
        })
    else:
        if "-cdrom" in names:
            raise AssertionError("the package carries no ISO")
        cells.update({
            "Disk": f"Packaged {fmt} {drive['file']}, {ide} primary master index {drive['index']}, enabled",
            "CD": f"Empty default CD-ROM, {ide} secondary master index 2",
            "Serial": "16550A COM1 0x3f8 IRQ4, QEMU default backend",
            "First boot order": {"c": "HDD"}[boot],
        })
    return cells


class VMPackageDevices(unittest.TestCase):
    """Each package selects exactly the documented qualified devices."""
    COLUMNS = {"vmware": ("VMware Workstation BIOS", "VMware ZIP"), "vbox": ("VirtualBox 7.1 BIOS", "VirtualBox ZIP"),
               "qemu": ("QEMU 9.2 published launcher", "QEMU ZIP")}

    def setUp(self):
        self.doc = VM_DOC.read_text()
        self.folder = Path("/package folder with spaces")

    def assert_cells(self, package, cells, document=None, rows=EXACT_ROWS + PACKAGE_ROWS):
        document = self.doc if document is None else document
        exact, packaged = self.COLUMNS[package]
        expected = doc_table(document, "Exact hardware", exact)
        expected.update(doc_table(document, "Release VM packages (fx-vmpack)", packaged))
        for row in rows:
            self.assertEqual(cells[row], expected[row], f"{package}: {row}")

    def package_cells(self):
        return {"vmware": vmware_cells(release.vmx_settings(release.vmx())),
                "vbox": vbox_cells(vbox_calls(release.VBOX_CREATE, self.folder / "serial.log"), self.folder),
                "qemu": qemu_cells(release.QEMU_OPTIONS)}

    def test_each_package_declares_the_qualified_devices(self):
        for package, cells in self.package_cells().items():
            with self.subTest(package=package):
                self.assert_cells(package, cells)

    def test_identities_have_drivers_in_the_support_ledger(self):
        ledger = json.loads((ROOT / "config/hardware-support.json").read_text())
        families = {f["id"]: f for f in ledger["families"]}
        native = {(i["vendor"], i["device"]) for f in ledger["families"] for i in f.get("ids", [])
                  if i.get("bus") == "pci" and "vendor" in i and f.get("owner", {}).get("source")}
        codecs = {i["codec"] for i in families["audio.ac97.codecs"]["ids"]}
        texts = [c for cells in self.package_cells().values() for c in cells.values()]
        found = {pair for text in texts for pair in re.findall(r"\b([0-9a-f]{4}):([0-9a-f]{4})\b", text)}
        self.assertTrue({("8086", "100e"), ("8086", "100f"), ("15ad", "0405"), ("1274", "1371"),
                         ("8086", "2415"), ("8086", "7111"), ("8086", "7010")} <= found)
        for pair in found - {("1234", "1111")}:
            self.assertIn(pair, native, f"{pair} has no native driver")
        # QEMU's standard VGA has no native family; the class-matched VESA path owns it.
        self.assertNotIn(("1234", "1111"), native)
        self.assertIn({"bus": "pci", "class": "0300", "label": "VGA-compatible display controller"},
                      families["display.vesa"]["ids"])
        for codec in re.findall(r"\(([0-9a-f]{8})\)", " ".join(texts)):
            self.assertIn(codec, codecs)
        for family in ("net.intel.e1000", "audio.intel.ich-ac97", "audio.ac97.codecs", "audio.ensoniq.es1371"):
            self.assertTrue(all(f["tier"] == "implemented" for f in families[family]["functions"].values()), family)

    def test_vmware_package_is_the_qualified_template_in_its_installed_state(self):
        template = release.vmx_settings(release.VMWARE_TEMPLATE.read_text())
        package = release.vmx_settings(release.vmx())
        self.assertEqual(set(release.VMX_PACKAGE), {"displayName", "bios.bootOrder", "ide0:0.fileName",
                         "ide1:0.deviceType", "ide1:0.fileName", "ide1:0.autodetect", "ide1:0.startConnected",
                         "serial0.fileName"})
        self.assertEqual({k: v for k, v in package.items() if k not in release.VMX_PACKAGE},
                         {k: v for k, v in template.items() if k not in release.VMX_PACKAGE})
        self.assertEqual((template["bios.bootOrder"], template["ide1:0.startConnected"]), ("cdrom,hdd", "TRUE"))
        self.assertNotIn("rtc.diffFromUTC", package)

    def helper_modify(self):
        """modifyvm argv of scripts/vm/ciukios-virtualbox.sh, run against a recording stub."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent, prefix="vmpack-") as temporary:
            root = Path(temporary)
            iso = root / "setup.iso"
            iso.write_bytes(b"ISO")
            log, stub = root / "argv.jsonl", root / "VBoxManage"
            stub.write_text("#!" + sys.executable + "\nimport json, os, sys\n"
                            "open(os.environ['VBOX_TEST_LOG'], 'a').write(json.dumps(sys.argv[1:]) + '\\n')\n"
                            "sys.exit(1 if sys.argv[1] == 'showvminfo' else 0)\n")
            stub.chmod(0o755)
            import os
            result = subprocess.run(["bash", str(ROOT / "scripts/vm/ciukios-virtualbox.sh"), str(iso), "CiukiOS",
                                     str(root / "vms")], capture_output=True, text=True, timeout=60,
                                    env=dict(os.environ, VBOXMANAGE=str(stub), VBOX_TEST_LOG=str(log)))
            self.assertEqual(result.returncode, 0, result.stderr)
            calls = [json.loads(line) for line in log.read_text().splitlines()]
        return dict(flag_values(next(c for c in calls if c[0] == "modifyvm")[2:]))

    def test_virtualbox_package_runs_the_qualified_helper_options(self):
        package = dict(flag_values(vbox_calls(release.VBOX_CREATE, self.folder / "serial.log")[1][2:]))
        helper = self.helper_modify()
        # Installed state, host capture off and an explicit local RTC; nothing else.
        differences = {k for k in set(package) | set(helper) if package.get(k) != helper.get(k)}
        self.assertEqual(differences, {"--boot1", "--boot2", "--audio-in", "--uart-mode1", "--rtc-use-utc"})
        self.assertEqual((helper["--boot1"], helper["--boot2"]), (("dvd",), ("disk",)))
        self.assertEqual((package["--boot1"], package["--boot2"]), (("disk",), ("none",)))
        self.assertEqual((package["--audio-in"], package["--rtc-use-utc"]), (("off",), ("off",)))
        self.assertNotIn("--rtc-use-utc", helper)
        shell, cmd = release.vbox_scripts()
        shell_lines = [l for l in shell.splitlines() if l.startswith("VBoxManage ")]
        cmd_lines = [l for l in cmd.split("\r\n") if l.startswith("%VBM% ")]
        self.assertEqual(shell_lines, [l.replace("@SERIAL@", '"$PWD/serial.log"') for l in release.VBOX_CREATE])
        # Both scripts refuse an existing CiukiOS VM and VirtualBox before 7.1 ahead of createvm --register.
        self.assertEqual(cmd_lines[0], "%VBM% showvminfo CiukiOS >nul 2>&1")
        self.assertEqual(cmd_lines[1:], [l.replace("VBoxManage", "%VBM%", 1).replace("@SERIAL@", '"%~dp0serial.log"')
                                         for l in release.VBOX_CREATE])
        self.assertIn("if %VBV% LSS 701 (", cmd)
        self.assertLess(cmd.index("if %VBV% LSS 701"), cmd.index("%VBM% createvm"))
        self.assertLess(shell.index("7.0.*)"), shell.index("VBoxManage createvm"))
        self.assertEqual(cmd.count("if errorlevel 1 (pause & exit /b 1)"), len(release.VBOX_CREATE))

    def test_generated_shell_script_runs_the_declared_commands(self):
        # Execute only the generated glue against a recording stub, never VirtualBox.
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent, prefix="vmpack-") as temporary:
            folder = Path(temporary) / "Extracted VM $(folder)"
            folder.mkdir()
            (folder / "ciukios.vdi").write_bytes(b"VDI")
            script = folder / "create-vm.sh"
            script.write_text(release.vbox_scripts()[0])
            bin_dir = Path(temporary) / "bin"
            bin_dir.mkdir()
            log = Path(temporary) / "argv.jsonl"
            stub = bin_dir / "VBoxManage"
            stub.write_text("#!" + sys.executable + "\nimport json, os, sys\n"
                            "open(os.environ['VBOX_TEST_LOG'], 'a').write(json.dumps([os.getcwd(), *sys.argv[1:]]) + '\\n')\n"
                            "if sys.argv[1:2] == ['showvminfo']: sys.exit(0 if os.environ.get('VBOX_TEST_EXISTS') else 1)\n"
                            "if sys.argv[1:2] == ['--version']: print(os.environ['VBOX_TEST_VERSION'])\n")
            stub.chmod(0o755)
            import os

            def run(**extra):
                log.unlink(missing_ok=True)
                env = dict(os.environ, PATH=str(bin_dir) + os.pathsep + os.environ["PATH"],
                           VBOX_TEST_LOG=str(log), VBOX_TEST_VERSION="7.1.18r172030")
                env.update(extra)
                result = subprocess.run(["sh", str(script)], capture_output=True, text=True, timeout=60, cwd=temporary,
                                        env=env)
                return result, [json.loads(line) for line in log.read_text().splitlines()]
            # An existing CiukiOS VM or VirtualBox 7.0 is refused before anything is registered.
            for extra, calls_before in (({"VBOX_TEST_EXISTS": "1"}, 1), ({"VBOX_TEST_VERSION": "7.0.20r163906"}, 2)):
                with self.subTest(extra=extra):
                    result, calls = run(**extra)
                    self.assertEqual(result.returncode, 1)
                    self.assertEqual(len(calls), calls_before, calls)
            result, calls = run()
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual({call[0] for call in calls}, {str(folder)})
            self.assertEqual([call[1:] for call in calls[:2]], [["showvminfo", "CiukiOS"], ["--version"]])
            calls = calls[2:]
            self.assertEqual([call[1:] for call in calls], vbox_calls(release.VBOX_CREATE, folder / "serial.log"))
            self.assert_cells("vbox", vbox_cells([call[1:] for call in calls], folder))

    def test_qemu_gate_command_is_the_published_launcher(self):
        block = self.doc.split("For `qemu-cd-boot` and `qemu-cd-install`", 1)[1].split("```bash\n", 1)[1].split("```", 1)[0]
        lines = block.splitlines()
        self.assertIn("r.qemu_launchers()[0]", lines[1])
        self.assertEqual(release.qemu_launchers()[0].count(release.QEMU_OPTIONS), 2)
        size = re.fullmatch(r"qemu-img create -f qcow2 (\S+)/ciukios\.qcow2 ([0-9]+)G", lines[2])
        launch = shlex.split(lines[3])
        self.assertEqual(launch[:7], ["systemd-run", "--user", "--scope", "-p", "MemoryMax=1500M", "-p", "MemorySwapMax=0"])
        script = launch.index("sh") + 1
        self.assertEqual(Path(launch[script]).parent.as_posix(), size[1])
        cells = qemu_cells(release.QEMU_OPTIONS, {"args": launch[script + 1:], "size": size[2]})
        expected = doc_table(self.doc, "Exact hardware", self.COLUMNS["qemu"][0])
        for row in EXACT_ROWS + PACKAGE_ROWS:
            self.assertEqual(cells[row], expected[row], row)

    def test_revert_rows_former_devices_are_rejected(self):
        folder = self.folder
        former = list(release.VBOX_CREATE)
        former[1] = FORMER_VBOX_MODIFY
        cases = {"vbox former package": lambda: self.assert_cells(
                     "vbox", vbox_cells(vbox_calls(former, folder / "serial.log"), folder)),
                 "vmware former package": lambda: self.assert_cells(
                     "vmware", vmware_cells(release.vmx_settings(FORMER_VMX))),
                 "vmware UTC clock": lambda: vmware_cells(
                     release.vmx_settings(release.vmx() + 'rtc.diffFromUTC = "0"\n'))}
        for before, after in (("vmsvga", "vboxvga"), ("82540EM", "Am79C973"), ("stac9700", "ad1980"),
                              ("--vram 32", "--vram 16"), ("--accelerate-3d on", "--accelerate-3d off"),
                              ("--audio-out on", "--audio-out off"), ("--chipset piix3", "--chipset ich9"),
                              ("--medium emptydrive", "--medium ciukios-setup.iso"), ("--ioapic off", "--ioapic on")):
            changed = [line.replace(before, after) for line in release.VBOX_CREATE]
            self.assertNotEqual(changed, release.VBOX_CREATE, before)
            cases["vbox " + after] = lambda changed=changed: self.assert_cells(
                "vbox", vbox_cells(vbox_calls(changed, folder / "serial.log"), folder))
        for before, after in (('sound.virtualDev = "es1371"', 'sound.virtualDev = "hdaudio"'),
                              ('svga.vramSize = "33554432"', 'svga.vramSize = "16777216"'),
                              ('mks.enable3d = "TRUE"', 'mks.enable3d = "FALSE"'),
                              ('virtualHW.version = "10"', 'virtualHW.version = "7"'),
                              ('ide1:0.present = "TRUE"', 'ide1:0.present = "FALSE"'),
                              ('serial0.present = "TRUE"', 'serial0.present = "FALSE"')):
            text = release.vmx()
            self.assertIn(before, text)
            cases["vmware " + after] = lambda text=text.replace(before, after): self.assert_cells(
                "vmware", vmware_cells(release.vmx_settings(text)))
        for before, after in (("-device AC97", "-device sb16"), ("model=e1000", "model=pcnet"),
                              ("-vga std", "-vga cirrus"), ("-boot c", "-boot d"), ("-m 512", "-m 256")):
            self.assertIn(before, release.QEMU_OPTIONS)
            cases["qemu " + after] = lambda options=release.QEMU_OPTIONS.replace(before, after): self.assert_cells(
                "qemu", qemu_cells(options))
        for label, check in cases.items():
            with self.subTest(case=label), self.assertRaises((AssertionError, KeyError)):
                check()

    def test_document_cells_cannot_drift_from_the_packages(self):
        cells = self.package_cells()
        lines = self.doc.splitlines()
        section = lines.index("## Release VM packages (fx-vmpack)")
        for package, index in (("vmware", 2), ("vbox", 3), ("qemu", 4)):
            for row in PACKAGE_ROWS:
                number = next(n for n in range(section, len(lines)) if lines[n].startswith("| " + row + " |"))
                parts = lines[number].split("|")
                parts[index] = " unsupported fixture "
                changed = "\n".join(lines[:number] + ["|".join(parts)] + lines[number + 1:])
                with self.subTest(package=package, row=row), self.assertRaises(AssertionError):
                    self.assert_cells(package, cells[package], changed + "\n" + self.doc)


class OVAVirtualBoxImport(unittest.TestCase):
    """VirtualBox 7.1.18 generic OVF import of the descriptor, modelled from
    ovfreader.cpp and ApplianceImplImport.cpp (interpret, i_importMachineGeneric)
    and compared with the OVA table of iso-vm-configurations.md."""

    @staticmethod
    def vbox_import(xml):
        ns = {"o": release.OVF, "r": release.RASD, "v": release.VSSD}
        doc = ET.fromstring(xml)
        system_type = doc.find(".//v:VirtualSystemType", ns).text
        machine = {"graphics": "VBoxVGA", "vram": 4, "audio_out": False, "optical": False, "serial": False}
        for item in doc.findall(".//o:Item", ns):
            kind = int(item.find("r:ResourceType", ns).text)
            subtype = item.find("r:ResourceSubType", ns)
            if kind not in VBOX_OVF_TYPES:
                if item.get("{%s}required" % release.OVF, "true") != "false":
                    raise ValueError(f"Unknown resource type {kind} in hardware item")
            elif kind == 10:
                machine["nic"] = {"E1000": "I82540EM" if "virtualbox" in system_type.lower() else "I82545EM"}[subtype.text]
            elif kind == 35:
                machine["audio"] = ("AC97", "STAC9700")
            elif kind == 5:
                machine["ide"] = {"PIIX4": "PIIX4", "PIIX3": "PIIX3"}.get(subtype.text if subtype is not None else "", "PIIX4")
        return machine

    def test_descriptor_imports_with_the_documented_mapping(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as temporary:
            disk = Path(temporary) / "ciukios-stream.vmdk"
            disk.write_bytes(b"descriptor-only fixture")
            xml = release.ovf_descriptor(disk, 4096, "1.0.0")
        machine = self.vbox_import(xml)
        self.assertEqual((machine["nic"], machine["audio"], machine["ide"], machine["graphics"], machine["vram"]),
                         ("I82545EM", ("AC97", "STAC9700"), "PIIX4", "VBoxVGA", 4))
        rows = doc_table(VM_DOC.read_text(), "Release VM packages (fx-vmpack)", "VMware ZIP")  # parses first table
        self.assertIn("Disk", rows)
        ova = VM_DOC.read_text().split("### OVA descriptor and VirtualBox's importer", 1)[1].split("\n## ", 1)[0]
        table = {line.split("|")[1].strip(): line.split("|")[2] for line in ova.splitlines() if line.startswith("| ")}
        self.assertIn("82545EM (8086:100f)", table["E1000, NAT"])
        self.assertIn("output **off**", table["Sound `ensoniq1371`"])
        self.assertIn("VBoxVGA", table["Display (ResourceType 24)"])
        self.assertIn("4 MiB", table["Display (ResourceType 24)"])
        # Revert row: the former descriptor's required display Item fails the import.
        former = xml.replace(b'<ovf:Item ovf:required="false">\n        <rasd:ElementName>SVGA display',
                             b"<ovf:Item>\n        <rasd:ElementName>SVGA display")
        self.assertNotEqual(former, xml)
        with self.assertRaisesRegex(ValueError, "Unknown resource type 24"):
            self.vbox_import(former)
        self.assertEqual(self.vbox_import(xml.replace(b">vmx-10<", b">vmx-10 virtualbox-2.2<"))["nic"], "I82540EM")


if __name__ == "__main__":
    unittest.main()

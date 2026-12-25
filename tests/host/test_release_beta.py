"""fx-relbeta: candidate release dry run on fixture build outputs.

The fixture media of test_release_stable (a synthetic FAT32 Base disk, a real
ISO, the twenty-title Games variant) stand in for build/f0 and
build/games-edition. Only the Git source oracle is replaced; mtools, xorriso
and qemu-img run for real. No QEMU process, no image build, no network.
"""

from contextlib import redirect_stdout
from copy import deepcopy
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import release_stable as release
import test_release_stable as stable

VERSION = "1.0.0-beta.1"
UNAPPROVED = json.loads((ROOT / "config/release-policy.json").read_text())


def tools():
    return all(shutil.which(t) for t in ("mkfs.fat", "mmd", "mcopy", "mdir", "xorriso", "qemu-img"))


@unittest.skipUnless(tools(), "release fixture tools required")
class CandidateDryRunTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temporary = tempfile.TemporaryDirectory(dir=parent, prefix="beta-release-test-")
        cls.root = Path(cls.temporary.name)
        cls.disk, cls.cd, _, cls.blobs, cls.source_files = stable.fixture(cls.root, "beta")
        cls.games = json.loads((cls.root / "build/games-edition/build-manifest.json").read_text())

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def setUp(self):
        self.network = []
        self.blobs_now = dict(self.blobs)
        self.imports = list(stable.FIXTURE_IMPORTS)
        original = release.command

        def transport(*args, root=release.ROOT):
            if args[:2] == ("git", "for-each-ref"):
                return ""
            if args[0] == "gh":
                self.network.append(args)
                raise AssertionError("no GitHub transport in a dry run")
            return original(*args, root=root)
        for name, value in (("command", transport),
                            ("git_bytes", lambda root, commit, name: self.blobs_now[name]),
                            ("source_files", lambda *args: deepcopy(self.source_files)),
                            ("tracked_imports", lambda *args: list(self.imports)),
                            ("verify_source_closure", lambda *args: {"required_files": len(self.source_files), "findings": []})):
            mock = patch.object(release, name, value)
            mock.start()
            self.addCleanup(mock.stop)
        # The tracked default policy: suspended, no owner approval at all.
        stable.write_json(self.root / "config/release-policy.json", UNAPPROVED)
        self.addCleanup(lambda: shutil.rmtree(self.root / "build/releases", ignore_errors=True))

    def inventory(self, change):
        data = deepcopy(stable.FIXTURE_INVENTORY)
        change(data)
        self.blobs_now[release.RELEASE_SOURCES] = json.dumps(data).encode()

    def audit(self):
        info = release.inputs(self.root, VERSION, None)
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            release.audit_inputs(info, Path(temporary))
        return info

    def dry_run(self, **options):
        with io.StringIO() as output, redirect_stdout(output):
            try:
                release.release(self.root, VERSION, None, True, **options)
            finally:
                printed = output.getvalue()
        return printed

    def test_candidate_dry_run_without_owner_approval(self):
        target = self.root / "build/codex/relbeta-manifest.json"
        printed = self.dry_run(manifest_out=target)
        self.assertFalse(self.network)
        self.assertFalse((self.root / "build/releases").exists())

        self.assertIn("candidate: owner approval still required", printed)
        self.assertIn("publication commands: refused", printed)
        manifest = json.loads(target.read_text())
        self.assertTrue(manifest["mode"].startswith("candidate"))
        self.assertEqual(manifest["findings"], [])
        self.assertTrue(manifest["release_gates"]["ready"])
        self.assertEqual(manifest["release_gates"]["hashes"], release.release_gates.identity(
            self.disk["image_sha256"], self.cd["iso"]["sha256"], stable.COMMIT))
        self.assertEqual(manifest["signing"], {"key_id": "B" * 40, "configured": True})
        self.assertEqual(manifest["inputs"]["base_image"]["sha256"], self.disk["image_sha256"])
        self.assertEqual(manifest["inputs"]["games_image"]["sha256"], self.games["image_sha256"])
        rows = {r["artifact"]: r for r in manifest["artifacts"]}
        groups = release.edition_artifacts({"version": VERSION})
        self.assertEqual(set(rows), {n for names in groups.values() for n in names})
        stem = "ciukios-" + VERSION
        iso = rows[stem + "-base-setup.iso"]
        self.assertEqual((iso["sha256"], iso["size"]), (self.cd["iso"]["sha256"], self.cd["iso"]["bytes"]))
        disk = {m["name"]: m for m in rows[stem + "-base-disk.zip"]["members"]}
        self.assertEqual(disk["ciukios.img"]["sha256"], self.disk["image_sha256"])
        self.assertEqual(disk["README.txt"]["sha256"], hashlib.sha256(release.DISK_README.encode()).hexdigest())
        games = {m["name"]: m for m in rows[stem + "-games-disk.zip"]["members"]}
        self.assertEqual(games["ciukios.img"]["sha256"], self.games["image_sha256"])
        readme = hashlib.sha256(self.blobs[release.TESTER_README]).hexdigest()
        for edition in groups:
            self.assertEqual(rows[f"{stem}-{edition}-TESTERS.md"]["sha256"], readme)
            self.assertRegex(rows[f"{stem}-{edition}-NOTES.md"]["sha256"], r"^[0-9a-f]{64}$")
            sources = {m["name"] for m in rows[f"{stem}-{edition}-sources.zip"]["members"]}
            self.assertEqual(sources, {"SOURCES/CIUKIOS.TXZ", "SOURCES/WINE100.TXZ"})
        qemu = {m["name"]: m for m in rows[stem + "-vm-qemu.zip"]["members"]}
        self.assertRegex(qemu["ciukios.qcow2"]["sha256"], r"^[0-9a-f]{64}$")
        self.assertEqual(qemu["run-qemu.sh"]["sha256"], hashlib.sha256(release.qemu_launchers()[0].encode()).hexdigest())
        self.assertEqual({r["status"] for r in manifest["corresponding_source"]}, {"ok"})
        self.assertFalse(list((self.root / "build/codex").glob("stable-audit-*")))

    def test_test_key_allowlist_comes_from_built_revision(self):
        # This built fixture has no exceptions. A newer local configuration
        # must neither grant an exception nor affect its source audit.
        path = self.root / release.PUBLIC_TEST_KEYS
        path.write_text("invalid newer working-tree allowlist")
        self.addCleanup(path.unlink)
        info = self.audit()
        self.assertEqual(info["findings"], [])
        self.assertEqual(info["public_test_key_hits"], [])

    def test_candidate_never_publishes_and_cli_needs_both_hashes(self):
        with self.assertRaisesRegex(release.Refusal, "owner's approval"):
            release.release(self.root, VERSION, None, False)
        with self.assertRaisesRegex(release.Refusal, "base approval"):
            release.inputs(self.root, VERSION, None, "f" * 64)
        with self.assertRaisesRegex(release.Refusal, "dry run"):
            release.release(self.root, VERSION, self.disk["image_sha256"], False,
                            manifest_out=self.root / "build/codex/x.json")
        one = subprocess.run([sys.executable, str(ROOT / "scripts/release_stable.py"), "--version", VERSION,
                              "--approved-image-sha256", "f" * 64, "--dry-run"], capture_output=True, text=True)
        self.assertEqual(one.returncode, 2)
        self.assertIn("both approved hashes", one.stderr)
        # The approved mode still needs the owner's record in the policy.
        with self.assertRaisesRegex(release.Refusal, "explicit owner approval"):
            release.inputs(self.root, VERSION, self.disk["image_sha256"])

    def test_manifest_never_written_to_build_releases(self):
        with self.assertRaisesRegex(release.Refusal, "build/releases"):
            self.dry_run(manifest_out=self.root / "build/releases/manifest.json")

    def test_blocked_gates_and_missing_key_still_preview_all_editions(self):
        target = self.root / "build/codex/blocked-manifest.json"
        config = self.root / "config/release-signing.json"
        original = config.read_bytes()
        self.addCleanup(config.write_bytes, original)
        stable.write_json(config, {"schema_version": 1, "key_id": None})
        inventory = deepcopy(stable.FIXTURE_GATES)
        inventory["gates"][0]["id"] = "not-yet-run"
        self.blobs_now[release.release_gates.INVENTORY] = json.dumps(inventory).encode()
        with patch.object(release.release_signing, "sign", wraps=release.release_signing.sign) as sign:
            printed = self.dry_run(manifest_out=target)
        manifest = json.loads(target.read_text())
        self.assertIn("NOT RUN", printed)
        self.assertFalse(manifest["release_gates"]["ready"])
        self.assertEqual(manifest["signing"], {"key_id": None, "configured": False})
        self.assertEqual(manifest["selected_editions"], ["base", "games", "vm"])
        self.assertEqual(manifest["findings"], [])
        self.assertTrue(manifest["source_closure"])
        self.assertTrue(manifest["prepared_files"])
        self.assertTrue(manifest["signature_steps"])
        self.assertTrue(all(s["status"] == "planned" for s in manifest["signature_steps"]))
        self.assertTrue(all(c.kwargs == {"keyring_directory": release.release_signing.keyring_directory(self.root)}
                            and c.args[1:3] == (None, True) for c in sign.call_args_list))
        self.assertFalse(self.network)
        self.assertFalse((self.root / "build/releases").exists())

    def test_conversions_fill_vm_member_hashes(self):
        target = self.root / "build/codex/relbeta-converted.json"
        self.dry_run(manifest_out=target, conversions=True)
        rows = {r["artifact"]: r for r in json.loads(target.read_text())["artifacts"]}
        stem = "ciukios-" + VERSION
        for suffix, member in (("-vm-qemu.zip", "ciukios.qcow2"), ("-vm-vmware.zip", "ciukios.vmdk"),
                               ("-vm-virtualbox.zip", "ciukios.vdi"), ("-vm-appliance.ova", "ciukios-stream.vmdk")):
            members = {m["name"]: m for m in rows[stem + suffix]["members"]}
            self.assertRegex(members[member]["sha256"], r"^[0-9a-f]{64}$", suffix)
        self.assertIn("ciukios.ovf", {m["name"] for m in rows[stem + "-vm-appliance.ova"]["members"]})
        self.assertFalse(list((self.root / "build/codex").glob("stable-audit-*")))

    def test_selected_previews_work_without_games_output_but_publication_requires_all(self):
        image = self.root / "build/games-edition/ciukios.img"
        hidden = image.with_suffix(".fixture-hidden")
        image.rename(hidden)
        try:
            with self.assertRaisesRegex(release.Refusal, "Games edition needs"):
                self.dry_run()
            for editions in (("base",), ("vm",), ("base", "vm")):
                target = self.root / "build/codex/partial.json"
                self.dry_run(editions=editions, manifest_out=target)
                manifest = json.loads(target.read_text())
                self.assertEqual(set(manifest["selected_editions"]), set(editions))
                self.assertEqual(manifest["required_publication_editions"], ["base", "games", "vm"])
                self.assertIsNone(manifest["inputs"]["games_image"])
                self.assertTrue(all(s["status"] == "planned" for s in manifest["signature_steps"]))
                self.assertFalse(any(f["name"].endswith(".asc") for f in manifest["prepared_files"]))
        finally:
            hidden.rename(image)
        with self.assertRaisesRegex(release.Refusal, "publication requires all three"):
            release.release(self.root, VERSION, self.disk["image_sha256"], False, editions=("base",))

    def test_games_preview_alone(self):
        target = self.root / "build/codex/games-only.json"
        self.dry_run(editions=("games",), manifest_out=target)
        manifest = json.loads(target.read_text())
        self.assertEqual(manifest["selected_editions"], ["games"])
        self.assertEqual({row["edition"] for row in manifest["artifacts"]}, {"games"})

    def test_static_archive_inferences_are_advisory(self):
        closure = {"findings": ["unresolved expression"], "build_archives": [{"archives": ["MISSING.TGZ"]}]}
        with patch.object(release, "verify_source_closure", return_value=closure):
            self.audit()

    def test_corresponding_source_and_notice_findings(self):
        cases = {
            "unclassified import": (lambda d: None, ["wine", "linux-hid"], "unclassified import third_party/linux-hid/"),
            "absent import": (lambda d: d["vendored"].update(
                {"linux-hid": {"licence": "GPL-2.0", "shipped": "no", "reason": "x"}}), ["wine"], "absent import"),
            "not in source zip": (lambda d: d["vendored"].update(
                {"linux-hid": {"licence": "GPL-2.0", "shipped": "binary", "source": "CIUKIOS.TXZ",
                               "notices": ["third_party/wine/COPYING.LIB"]}}), ["wine", "linux-hid"],
                "third_party/linux-hid/ is not in CIUKIOS.TXZ"),
            "archive not on CD": (lambda d: d["external"]["wine-10.0"].update(source="WINE90.TXZ"), None,
                                  "WINE90.TXZ is not on the Setup CD"),
            "wrong pin": (lambda d: d["external"]["wine-10.0"].update(pin="config/other.json"), None,
                          "is not the CD's pinned copy"),
            "notice not installed": (lambda d: d["vendored"]["wine"].update(notices=["third_party/wine/patches/0001.patch"]),
                                     None, "notice third_party/wine/patches/0001.patch is not installed"),
            "notice absent": (lambda d: d["vendored"]["wine"].update(notices=["third_party/wine/NOPE"]), None,
                              "absent at the source commit"),
            "installed notice": (lambda d: d["external"]["wine-10.0"].update(installed_notices=["/system/licenses/none.txt"]),
                                 None, "installed notice /system/licenses/none.txt is absent"),
            "no notices": (lambda d: d["vendored"]["wine"].update(notices=[]), None, "shipped without notices"),
            "no source": (lambda d: d["vendored"]["wine"].update(source=None), None, "without a corresponding-source archive"),
            "vendored outside zip": (lambda d: d["vendored"]["wine"].update(source="WINE100.TXZ"), None,
                                     "vendored source must be in CIUKIOS.TXZ"),
            "no reason": (lambda d: d["vendored"]["wine"].update(shipped="no", reason=""), None, "without a reason"),
            "bad disposition": (lambda d: d["vendored"]["wine"].update(shipped="maybe"), None, "unknown disposition"),
            "unclassified download": (lambda d: d["downloads"].pop("dos-titles"), None,
                                      "unclassified build input build/downloads/dos-titles"),
            "mismatched download": (lambda d: d["downloads"].update({"dos-titles": {"external": ["wine-10.0"]}}), None,
                                    "mismatched external row wine-10.0"),
        }
        for label, (change, imports, message) in cases.items():
            with self.subTest(case=label):
                self.inventory(change)
                self.imports = imports or list(stable.FIXTURE_IMPORTS)
                info = self.audit()
                self.assertTrue(any(message in f for f in info["findings"]), info["findings"])
        self.inventory(lambda d: None)
        self.imports = list(stable.FIXTURE_IMPORTS)
        self.assertEqual(self.audit()["findings"], [])

    def test_findings_refuse_the_dry_run_after_printing_the_manifest(self):
        self.inventory(lambda d: d["vendored"]["wine"].update(source="NOPE.ZIP"))
        with io.StringIO() as output, redirect_stdout(output):
            with self.assertRaisesRegex(release.Refusal, "1 release finding.*NOPE.ZIP"):
                release.release(self.root, VERSION, None, True)
            printed = output.getvalue()
        self.assertIn('"artifact_manifest"', printed)
        self.assertIn("NOPE.ZIP is not on the Setup CD", printed)

    def test_missing_or_invalid_inventory_and_readme(self):
        del self.blobs_now[release.RELEASE_SOURCES]
        with self.assertRaisesRegex(release.Refusal, "release-sources.json"):
            self.audit()
        self.blobs_now[release.RELEASE_SOURCES] = json.dumps({"schema_version": 2}).encode()
        with self.assertRaisesRegex(release.Refusal, "schema"):
            self.audit()
        self.inventory(lambda d: d.update(private_roots=["../outside"]))
        with self.assertRaisesRegex(release.Refusal, "repository-relative"):
            self.audit()
        self.inventory(lambda d: None)
        del self.blobs_now[release.TESTER_README]
        self.assertIn(f"missing tester README {release.TESTER_README} at the source commit", self.audit()["findings"])

    def test_distributed_manifests_are_scanned(self):
        path = self.root / "build/f0/cd-manifest.json"
        original = path.read_text()
        self.addCleanup(path.write_text, original)
        data = json.loads(original)
        data["host_note"] = "/home/builder/CiukiOS/build/f0"
        path.write_text(json.dumps(data))
        info = release.inputs(self.root, VERSION, None)
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            release.audit_inputs(info, Path(temporary))
        self.assertIn("build-host home path in distributed manifest: cd-manifest.json", info["findings"])

    def test_workload_private_root_from_inventory(self):
        workload = self.root / "build/downloads/win32/setup.exe"
        workload.parent.mkdir(parents=True)
        data = (self.root / "build/f0/build-manifest.json").read_bytes()[:4096]
        workload.write_bytes(data)
        self.addCleanup(lambda: shutil.rmtree(self.root / "build/downloads/win32"))
        self.inventory(lambda d: (d.update(private_roots=["build/downloads/win32"]),
                                  d["downloads"].update({"win32": {"shipped": "no", "reason": "private workloads"}})))
        with tempfile.TemporaryDirectory(dir=self.root) as temporary:
            copy = Path(temporary) / "copy.bin"
            copy.write_bytes(data)
            audit = release.PayloadAudit(self.root, ["build/downloads/win32"], set())
            with self.assertRaisesRegex(release.Refusal, "private payload content"):
                audit.file(copy, "Programs/app/copy.bin", Path(temporary))
        self.assertEqual(self.audit()["findings"], [])   # the media do not carry it


class PrivateDataScanTests(unittest.TestCase):
    def setUp(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(dir=parent, prefix="beta-scan-test-")
        self.addCleanup(self.temporary.cleanup)
        self.work = Path(self.temporary.name)

    def write(self, name, data):
        path = self.work / name.replace("/", "_")
        path.write_bytes(data)
        return path

    def test_keys_logs_and_host_paths(self):
        key = b"x" * 70 + b"\n-----BEGIN OPENSSH PRIVATE KEY-----\nb3BlbnNzaC1rZXktdjE=\n"
        audit = release.PayloadAudit(self.work, [], set())
        audit.file(self.write("Programs/app/key.txt", key), "Programs/app/key.txt", self.work)
        audit.file(self.write("System/Logs/BOOT.LOG", b"[boot] owner trial\n"), "System/Logs/BOOT.LOG", self.work)
        audit.file(self.write("System/Logs/BOOT1.LOG", bytes(4096)), "System/Logs/BOOT1.LOG", self.work)
        audit.file(self.write("system/VMM.ELF", b"\x7fELF" + b"\0" * 100 + b"/home/builder/src/x.c\0"),
                   "system/VMM.ELF", self.work)
        audit.file(self.write("System/Services/dropbear_rsa_host_key", b"k" * 80), "System/Services/dropbear_rsa_host_key", self.work)
        audit.file(self.write("Documents/putty.txt", b"PuTTY-User-Key-File-3: ssh-ed25519\n"), "Documents/putty.txt", self.work)
        self.assertEqual(audit.findings, [
            "private key in installed file: Programs/app/key.txt",
            "owner log on the media: System/Logs/BOOT.LOG",
            "build-host home path in installed file: system/VMM.ELF",
            "private key file name: System/Services/dropbear_rsa_host_key",
            "private key in installed file: Documents/putty.txt"])

    def test_marker_across_a_block_boundary(self):
        data = b"a" * (1024 * 1024 - 10) + b"-----BEGIN RSA PRIVATE KEY-----\n"
        sha, kinds = release.digest_scan(self.write("big.bin", data))
        self.assertEqual(sha, hashlib.sha256(data).hexdigest())
        self.assertEqual(kinds, {"private key"})

    def test_nested_archives_label_and_source_key_guard(self):
        archive = self.work / "inner.zip"
        with zipfile.ZipFile(archive, "w") as stream:
            stream.writestr("keys/id_rsa", b"-----BEGIN RSA PRIVATE KEY-----\nMIIB\n" + b"z" * 64,
                            compress_type=zipfile.ZIP_DEFLATED)
        audit = release.PayloadAudit(self.work, [], set())
        audit.file(archive, "Programs/app/BUNDLE.ZIP", self.work)
        self.assertEqual(audit.findings, ["private key in installed file: Programs/app/BUNDLE.ZIP:keys/id_rsa",
                                          "private key file name: Programs/app/BUNDLE.ZIP:keys/id_rsa"])
        # Source text is exempt from host-path/log checks, never private blocks.
        sources = release.PayloadAudit(self.work, [], set())
        with self.assertRaisesRegex(release.Refusal, "private key in source archive"):
            sources.file(archive, "SOURCES/UPSTREAM.ZIP", self.work, scan=False)
        self.assertEqual(sources.findings, [])
        self.assertEqual(sources.installed, set())

    def test_pinned_and_allowed_bytes_are_exempt(self):
        data = b"documentation example /home/user/ path\n" + b"." * 64
        sha = hashlib.sha256(data).hexdigest()
        pinned = release.PayloadAudit(self.work, [], {sha})
        pinned.file(self.write("Games/X/HARDWARE.TXT", data), "Games/X/HARDWARE.TXT", self.work)
        self.assertEqual(pinned.findings, [])
        self.assertIn(sha, pinned.installed)
        # fx-relaudit round 2 (lead decision 5): allowed host text is bound to
        # its exact installed path and SHA-256, not to the digest alone, and it
        # excuses only the host-path kind.
        allowed = release.PayloadAudit(self.work, [], set(), {"games/x/notice.txt": sha})
        allowed.file(self.write("Games/X/NOTICE.TXT", data), "Games/X/NOTICE.TXT", self.work)
        self.assertEqual(allowed.findings, [])
        self.assertIn(sha, allowed.installed)
        elsewhere = release.PayloadAudit(self.work, [], set(), {"games/x/notice.txt": sha})
        elsewhere.file(self.write("Games/Y/NOTICE.TXT", data), "Games/Y/NOTICE.TXT", self.work)
        self.assertEqual(elsewhere.findings, ["build-host home path in installed file: Games/Y/NOTICE.TXT"])
        owner = release.PayloadAudit(self.work, [], set(), {"games/x/hardware.txt": sha})
        owner.file(self.write("Games/X/HARDWARE.TXT", data), "Games/X/HARDWARE.TXT", self.work)
        self.assertEqual(owner.findings, ["owner log on the media: Games/X/HARDWARE.TXT"])


class TesterReadmeTests(unittest.TestCase):
    INFO = {"version": VERSION}

    def readme(self):
        return (ROOT / release.TESTER_README).read_text(encoding="utf-8")

    def test_report_destination_links(self):
        self.assertEqual(release.report_destination.check_links(), [])
        for name in release.report_destination.DOCUMENTS:
            self.assertFalse(release.REPORT_PLACEHOLDER.search((ROOT / name).read_text()))

    def test_repository_readme_passes(self):
        self.assertEqual(release.check_tester_readme(self.readme(), self.INFO), [])
        for suffix in release.media_suffixes(self.INFO):
            self.assertIn(suffix, self.readme())

    def test_refusals(self):
        text = self.readme()
        cases = {
            "placeholder": (text + "\n[REPORT-DESTINATION: pending]", "unresolved report destination placeholder"),
            "destination": (text.replace(release.report_destination.report_url(), "https://invalid.test/"), "manual report destination"),
            "manual": (text.replace("Report a problem page", "page"), "manual report destination"),
            "form": (text.replace("through its form", ""), "manual report destination"),
            "e-mail": (text + "\ntester@example.org",
                       "e-mail address"),
            "pc model": (text + "\nTested on a ThinkPad.\n", "specific PC model"),
            "section": (text.replace("## Collect logs", "## Logs"), "section 'Collect logs'"),
            "artifact": (text.replace("-vm-appliance.ova", "-vm-appliance"), "does not name -vm-appliance.ova"),
            "hardware": (text.replace("CMOV", "cmov"), "does not name CMOV"),
            "collector": (text.replace("CIUKILOG.ZIP", "the archive"), "does not name CIUKILOG.ZIP"),
        }
        for label, (changed, message) in cases.items():
            with self.subTest(case=label):
                findings = release.check_tester_readme(changed, self.INFO)
                self.assertTrue(any(message in f for f in findings), findings)


class RepositoryInventoryTests(unittest.TestCase):
    """The tracked inventory against this checkout's tree and CD catalogue."""

    @classmethod
    def setUpClass(cls):
        cls.inventory = json.loads((ROOT / release.RELEASE_SOURCES).read_text())
        cls.config = json.loads((ROOT / "config/cd-components.json").read_text())
        listed = subprocess.run(["git", "ls-files", "-z", "--", "third_party/"], cwd=ROOT,
                                capture_output=True, check=True).stdout.split(b"\0")
        cls.imports = sorted({p.decode().split("/")[1] for p in listed if p})

    def test_every_import_is_classified(self):
        self.assertEqual(sorted(self.inventory["vendored"]), self.imports)
        for name, row in {**self.inventory["vendored"], **self.inventory["external"]}.items():
            with self.subTest(row=name):
                self.assertIn(row["shipped"], release.SHIPPED)
                if row["shipped"] in ("no", "reference"):
                    self.assertTrue(row["reason"].strip())
                else:
                    self.assertTrue(row.get("notices") or row.get("installed_notices") or row.get("notices_via"))
                for notice in row.get("notices", []):
                    self.assertTrue((ROOT / notice).is_file(), notice)

    def test_named_new_imports(self):
        vendored = self.inventory["vendored"]
        # fx-gpuhist round 18: the Gallium family modules and the Utah-GLX Riva 128 module are staged
        # in the image (scripts/win32/glmodules.py), so their sources ship.
        for name in ("mesa-21.3.9", "utah-glx-historical", "xorg-client-headers"):
            self.assertEqual((vendored[name]["shipped"], vendored[name]["source"]), ("binary", "CIUKIOS.TXZ"), name)
        for name in ("linux-agpgart", "linux-savage-drm", "linux-dri1-drm"):
            self.assertIn("6.1.100", vendored[name]["licence"])
            self.assertEqual(vendored[name]["source"], "CIUKIOS.TXZ")
        for name in [n for n in vendored if n.startswith("xf86-video-")] + ["xorg-server-headers"]:
            if name == "xf86-video-ati-6.14.6":  # xf86-video-intel ships in INTEL.CKM since fx-intelops
                self.assertEqual(vendored[name]["shipped"], "no")
                self.assertIn("admission", vendored[name]["reason"])
                continue
            self.assertEqual((vendored[name]["shipped"], vendored[name]["source"]), ("binary", "CIUKIOS.TXZ"))
        for name in ("historical-dri1-ddx", "historical-dri1-drm", "mesa-6.5.3-historical"):
            self.assertEqual((vendored[name]["shipped"], vendored[name]["source"]), ("binary", "CIUKIOS.TXZ"))
        # Protocol headers ship; the matching Mesa client/core still does
        # not. Do not turn kernel-family packaging into a GL client claim.
        self.assertIn("protocol headers only", " ".join(vendored["mesa-6.5.3-historical"]["in"]))
        # fx-tridentxp round 3: the trident client ships in its GL module like the s3v one (it was "host modules"
        # before); both remain host-model evidence, no silicon claim.
        reason = vendored["mesa-6.5.3-historical"]["reason"]
        self.assertIn("ciukigl-trident.dll", reason)
        # fx-gpumerge round 4: the i740 module (fx-i740 round 3) is the third, under the same claim
        self.assertIn("ciukigl-i740.dll", reason)
        # fx-gpumerge round 5: the SiS 315/330 module (fx-sis315 round 3) is the fourth, under the same claim
        self.assertIn("ciukigl-sis315.dll", reason)
        self.assertEqual(reason.count("host-model evidence only, no silicon run"), 4)

    def test_intel_and_pointprint_sources_and_installed_notices(self):
        import build_image
        installed = set(build_image.desktop_license_payloads().values())
        for name in ("libdrm-intel", "linux-i915-6.1.100", "pointprint-roots"):
            row = self.inventory["vendored"][name]
            self.assertEqual((row["shipped"], row["source"]),
                             ("data" if name == "pointprint-roots" else "binary", "CIUKIOS.TXZ"))
            for notice in row["notices"]:
                self.assertIn(ROOT / notice, installed)

    def test_binary_imports_are_carried_by_the_cd_catalogue(self):
        includes = self.config["source_tree"]["include"]
        archives = self.config["archives"]
        attached = {a for c in self.config["components"] for a in c["archives"]}
        for name, row in self.inventory["vendored"].items():
            if row["shipped"] != "binary":
                continue
            with self.subTest(row=name):
                if row["source"] == "CIUKIOS.TXZ":
                    for path in row.get("paths", [f"third_party/{name}/"]):
                        self.assertTrue(any(path.startswith(i) for i in includes if i.endswith("/")), path)
                else:
                    self.assertIn(row["source"], archives)
        for name, row in self.inventory["external"].items():
            with self.subTest(row=name):
                spec = archives[row["source"]]
                self.assertEqual((spec["kind"], spec["pin"], spec["key"], spec["file"]),
                                 ("pinned", row["pin"], row["key"], row["file"]))
                self.assertIn(row["source"], attached)
                self.assertTrue(release.build_cd.iso_names_ok(row["source"], False), row["source"])
                pin = json.loads((ROOT / row["pin"]).read_text())
                for key in row["key"].split("."):
                    pin = pin[key]
                self.assertRegex(pin, r"^[0-9a-f]{64}$")
                local = ROOT / row["file"]
                if local.is_file():   # this workstation's pinned download, when present
                    self.assertEqual(release.digest(local), pin)

    def test_download_mapping_and_private_roots(self):
        external = self.inventory["external"]
        for entry, rule in self.inventory["downloads"].items():
            with self.subTest(entry=entry):
                if "external" in rule:
                    for name in rule["external"]:
                        self.assertTrue(external[name]["file"].startswith("build/downloads/" + entry))
                else:
                    self.assertIn(rule["shipped"], release.SHIPPED)
                    self.assertTrue(rule["reason"].strip())
        mapped = {n for rule in self.inventory["downloads"].values() for n in rule.get("external", [])}
        self.assertEqual(mapped, set(external))
        for private in ("build/downloads/win32", "build/rskt"):
            self.assertIn(private, self.inventory["private_roots"])


if __name__ == "__main__":
    unittest.main()

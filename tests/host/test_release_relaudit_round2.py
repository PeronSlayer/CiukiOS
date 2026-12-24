"""fx-relaudit round 2: allowed upstream host text, raw boot-image extents,
produced-archive sources, build-host path flags, repository-relative
build-manifest paths and the installed notices.

Primary sources: Microsoft FAT32 File System Specification 1.03
(2000-12-06), sections 3-4 (BPB, data region, cluster N at (N - 2) x
sectors per cluster); mtools manual, mshowfat; Clang command line reference,
-ffile-prefix-map; FreeDOS 1.3 distribution verify.txt and package records.
"""
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "scripts")]
import release_stable as release

# A synthetic build-host path (the scanner's pattern); never a real account.
TEXT = b"envytools rnndb copyright notes\n  see /home/alice/src/rnndb/LICENSE\n"
LABEL = "CiukiOS/System/Licenses/Mesa-21.3.9-NOTICE.txt"
FLAG = f"-ffile-prefix-map={ROOT}=."


def sha(data):
    return hashlib.sha256(data).hexdigest()


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def mtools(*args):
    subprocess.run([str(a) for a in args], check=True, capture_output=True, timeout=60)


HAVE_MTOOLS = all(shutil.which(t) for t in ("mformat", "mcopy", "mmd", "mshowfat"))


class Base(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def auditor(self, allowed=None, free=()):
        return release.PayloadAudit(self.root, [], set(free), allowed, public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": []})

    def audit_file(self, data, name=LABEL, *, audit=None, **kwargs):
        audit = audit or self.auditor()
        path = self.root / "payload"
        path.write_bytes(data)
        audit.file(path, name, self.root, **kwargs)
        return audit


class AllowedHostTextTests(Base):
    """Lead decision 5: the verbatim upstream text, only in its exact file."""

    def test_exact_label_and_digest_pass_and_are_listed(self):
        audit = self.audit_file(TEXT, audit=self.auditor({LABEL.casefold(): sha(TEXT)}))
        self.assertEqual(audit.findings, [])
        self.assertEqual(audit.allowlist_hits, [{"allowed_host_text": True, "path": LABEL, "sha256": sha(TEXT),
                                                  "size": len(TEXT)}])

    def test_without_the_allowance_the_text_is_a_finding(self):
        audit = self.audit_file(TEXT)
        self.assertEqual(audit.findings, [f"build-host home path in installed file: {LABEL}"])

    def test_same_bytes_elsewhere_or_changed_bytes_are_findings(self):
        allowed = {LABEL.casefold(): sha(TEXT)}
        other = "CiukiOS/System/Licenses/Other-NOTICE.txt"
        audit = self.audit_file(TEXT, other, audit=self.auditor(allowed))
        self.assertEqual(audit.findings, [f"build-host home path in installed file: {other}"])
        # The same file inside another volume has another label.
        audit = self.audit_file(TEXT, LABEL, audit=self.auditor(allowed), where="nested.img:")
        self.assertEqual(audit.findings, [f"build-host home path in installed file: nested.img:{LABEL}"])
        changed = TEXT + b"/home/bob/extra/\n"
        audit = self.audit_file(changed, audit=self.auditor(allowed))
        self.assertEqual(audit.findings, [f"build-host home path in installed file: {LABEL}"])
        self.assertEqual(audit.allowlist_hits, [])

    def test_only_the_host_path_kind_is_excused(self):
        key = b"-----BEGIN PRIVATE KEY-----\nTESTONLY\n-----END PRIVATE KEY-----\n"
        data = TEXT + key
        try:
            audit = self.audit_file(data, audit=self.auditor({LABEL.casefold(): sha(data)}))
        except release.Refusal as error:   # a key may also refuse outright
            self.assertIn("key", str(error))
            return
        self.assertIn(f"private key in installed file: {LABEL}", audit.findings)
        self.assertNotIn(f"build-host home path in installed file: {LABEL}", audit.findings)

    def test_invalid_allowance_is_refused(self):
        for allowed in ({LABEL.casefold(): "x"}, {LABEL.casefold(): None}, {7: sha(TEXT)}):
            with self.subTest(allowed=allowed), self.assertRaisesRegex(release.Refusal, "invalid allowed host-text"):
                self.auditor(allowed)


class RawExtentTests(Base):
    """The raw El Torito boot image: host-path bytes pass only where they lie
    inside the allowed file's own FAT extent."""

    def test_host_paths_within_extents(self):
        raw = b"\0" * 100 + TEXT + b"\0" * 50
        path = self.root / "raw.img"
        path.write_bytes(raw)
        span = (100, 100 + len(TEXT))
        self.assertTrue(release.host_paths_within(path, [span]))
        self.assertTrue(release.host_paths_within(path, [(100, 120), (120, 100 + len(TEXT))]))
        self.assertFalse(release.host_paths_within(path, [(100, 110)]))
        self.assertFalse(release.host_paths_within(path, []))
        path.write_bytes(raw + b"/home/bob/outside/")
        self.assertFalse(release.host_paths_within(path, [span]))
        path.write_bytes(b"\0" * 4096)
        self.assertFalse(release.host_paths_within(path, [(0, 4096)]))

    def test_spans_across_block_boundaries_are_seen_once(self):
        path = self.root / "raw.img"
        at = 1024 * 1024 - 5
        path.write_bytes(b"\0" * at + b"/home/alice/x/" + b"\0" * 10)
        self.assertEqual(release.host_path_spans(path), [(at, at + len(b"/home/alice/"))])

    def test_boot_image_file_audit_uses_the_extents(self):
        raw = b"\0" * 100 + TEXT + b"\0" * 50
        extents = [(100, 100 + len(TEXT))]
        audit = self.audit_file(raw, "ciukboot.img", interpret=False, host_text_extents=extents)
        self.assertEqual(audit.findings, [])
        self.assertEqual(audit.allowlist_hits[0]["extents"], [[100, 100 + len(TEXT)]])
        audit = self.audit_file(raw + b"/home/bob/outside/", "ciukboot.img", interpret=False,
                                host_text_extents=extents)
        self.assertEqual(audit.findings, ["build-host home path in installed file: ciukboot.img"])
        audit = self.audit_file(raw, "ciukboot.img", interpret=False)
        self.assertEqual(audit.findings, ["build-host home path in installed file: ciukboot.img"])

    def make_volume(self, *, partition):
        image = self.root / "boot.img"
        if partition:
            # MBR with one FAT partition at LBA 2048 (1 MiB), as CIUKBOOT.IMG.
            mbr = bytearray(512)
            mbr[446 + 4] = 0x06
            struct.pack_into("<II", mbr, 446 + 8, 2048, 2880)
            mbr[510:] = b"\x55\xaa"
            image.write_bytes(bytes(mbr) + bytes(2048 * 512 - 512) + bytes(2880 * 512))
            volume = f"{image}@@{2048 * 512}"
            mtools("mformat", "-f", "1440", "-i", volume, "::")
        else:
            volume = str(image)
            mtools("mformat", "-C", "-f", "1440", "-i", volume, "::")
        mtools("mmd", "-i", volume, "::/LIC")
        filler = self.root / "filler.bin"
        filler.write_bytes(bytes(range(256)) * 7)
        mtools("mcopy", "-i", volume, str(filler), "::/LIC/A.BIN")
        notice = self.root / "notice.txt"
        content = (TEXT + b"x" * 700) * 3
        notice.write_bytes(content)
        mtools("mcopy", "-i", volume, str(notice), "::/LIC/NOTICE.TXT")
        return image, volume, content

    @unittest.skipUnless(HAVE_MTOOLS, "mtools required")
    def test_fat_file_extents_follow_the_cluster_chain(self):
        for partition in (False, True):
            with self.subTest(partition=partition):
                image, volume, content = self.make_volume(partition=partition)
                extents = release.fat_file_extents(image, "LIC/NOTICE.TXT", len(content), self.root)
                self.assertGreater(len(extents), 1)
                self.assertEqual(sum(e - s for s, e in extents), len(content))
                self.assertEqual(release.extent_digest(image, extents), sha(content))
                self.assertTrue(release.host_paths_within(image, extents))
                with self.assertRaisesRegex(release.Refusal, "cluster chain differs"):
                    release.fat_file_extents(image, "LIC/NOTICE.TXT", len(content) + 4096, self.root)
                # Another file with a host path lies outside that extent.
                other = self.root / "other.txt"
                other.write_bytes(b"/home/bob/elsewhere/\n")
                mtools("mcopy", "-i", volume, str(other), "::/LIC/OTHER.TXT")
                self.assertFalse(release.host_paths_within(image, extents))


class LicenceCopyTests(Base):
    """\\LICENSES copies on the Setup CD are named by INDEX.TXT."""

    ROW = {"path": "/system/licenses/Mesa-21.3.9-NOTICE.txt", "sha256": sha(TEXT), "size": len(TEXT)}

    def labels(self, text):
        index = self.root / "INDEX.TXT"
        index.write_text(text, encoding="utf-8")
        return release.licence_copy_labels([self.ROW], index)

    def test_exact_index_line_names_the_copy(self):
        line = f"L0104.TXT  {sha(TEXT)}  {len(TEXT)}  payload:/system/licenses/Mesa-21.3.9-NOTICE.txt\n"
        self.assertEqual(self.labels("header\n" + line), {"licenses/l0104.txt": sha(TEXT)})

    def test_other_or_changed_lines_name_nothing(self):
        for line in (f"L0104.TXT  {'0' * 64}  {len(TEXT)}  payload:/system/licenses/Mesa-21.3.9-NOTICE.txt",
                     f"L0104.TXT  {sha(TEXT)}  {len(TEXT) + 1}  payload:/system/licenses/Mesa-21.3.9-NOTICE.txt",
                     f"L0104.TXT  {sha(TEXT)}  {len(TEXT)}  payload:/system/licenses/Other.txt",
                     f"../X.TXT  {sha(TEXT)}  {len(TEXT)}  payload:/system/licenses/Mesa-21.3.9-NOTICE.txt",
                     f"L104.TXT  {sha(TEXT)}  {len(TEXT)}  payload:/system/licenses/Mesa-21.3.9-NOTICE.txt",
                     f"L0104.TXT  {sha(TEXT)}  {len(TEXT)}  payload:/system/licenses/Mesa-21.3.9-NOTICE.txt extra"):
            with self.subTest(line=line):
                self.assertEqual(self.labels(line + "\n"), {})
        self.assertEqual(release.licence_copy_labels([self.ROW], None), {})
        self.assertEqual(release.licence_copy_labels([], self.root / "missing"), {})

    def test_host_text_labels_use_the_physical_spelling(self):
        payloads = [{"path": self.ROW["path"], "sha256": sha(TEXT), "size": len(TEXT),
                     "physical_path": "/CiukiOS/System/Licenses/Mesa-21.3.9-NOTICE.txt"},
                    {"path": "/system/licenses/Other.txt", "sha256": sha(TEXT), "size": len(TEXT)}]
        self.assertEqual(release.host_text_labels([self.ROW], payloads, "ciukboot.img:"),
                         {"ciukboot.img:ciukios/system/licenses/mesa-21.3.9-notice.txt": sha(TEXT)})
        changed = [dict(payloads[0], sha256="0" * 64)]
        self.assertEqual(release.host_text_labels([self.ROW], changed), {})


class InventoryTests(Base):
    ROW = {"path": "/system/licenses/Mesa-21.3.9-NOTICE.txt", "sha256": sha(TEXT), "size": len(TEXT),
           "repository_path": "third_party/mesa-21.3.9/NOTICE.txt", "provenance": "lead decision 5"}

    def load(self, rows):
        inventory = {"schema_version": 1, "vendored": {}, "external": {}, "downloads": {}, "private_roots": [],
                     "allowed_host_text": rows}
        with patch.object(release, "git_json", return_value=inventory):
            return release.load_inventory({"root": self.root, "commit": "a" * 40})

    def test_valid_rows_load(self):
        self.assertEqual(self.load([self.ROW])["allowed_host_text"], [self.ROW])
        self.assertEqual(self.load([])["allowed_host_text"], [])

    def test_invalid_rows_are_refused(self):
        bad = [dict(self.ROW, path="/system/dos/X.TXT"), dict(self.ROW, path="system/licenses/X.txt"),
               dict(self.ROW, path="/system/licenses/../X.txt"), dict(self.ROW, sha256="x"),
               dict(self.ROW, size=0), dict(self.ROW, size="1"), dict(self.ROW, repository_path="/abs"),
               dict(self.ROW, provenance=" "), dict(self.ROW, extra=1),
               {k: v for k, v in self.ROW.items() if k != "provenance"}]
        for row in bad:
            with self.subTest(row=row), self.assertRaises(release.Refusal):
                self.load([row])
        with self.assertRaises(release.Refusal):
            self.load([self.ROW, dict(self.ROW, path=self.ROW["path"].upper().replace("/SYSTEM/LICENSES", "/system/licenses"))])
        with self.assertRaises(release.Refusal):
            self.load({"path": "x"})

    def test_rows_are_bound_to_the_tracked_text(self):
        info = {"root": self.root, "commit": "a" * 40}
        with patch.object(release, "git_bytes", return_value=TEXT):
            self.assertEqual(release.allowed_text_rows(info, {"allowed_host_text": [self.ROW]}), [self.ROW])
        for data in (TEXT + b"x", TEXT[:-1] + b"X"):
            with self.subTest(data=data), patch.object(release, "git_bytes", return_value=data), \
                    self.assertRaisesRegex(release.Refusal, "allowed host text differs"):
                release.allowed_text_rows(info, {"allowed_host_text": [self.ROW]})

    def test_the_mesa_notice_row_matches_the_tracked_file_and_install(self):
        inventory = json.loads((ROOT / release.RELEASE_SOURCES).read_text())
        rows = inventory["allowed_host_text"]
        self.assertEqual([r["path"] for r in rows], ["/system/licenses/Mesa-21.3.9-NOTICE.txt"])
        row = rows[0]
        data = (ROOT / row["repository_path"]).read_bytes()
        self.assertEqual((sha(data), len(data)), (row["sha256"], row["size"]))
        self.assertTrue(release.HOST_PATH.search(data))
        image = load("relaudit2_build_image", "scripts/build_image.py")
        self.assertEqual(image.desktop_license_payloads()[row["path"]], ROOT / row["repository_path"])


@unittest.skipUnless(shutil.which("git"), "git required")
class ProducedSourceTests(Base):
    """Lead decision 6: FreeDOS and dosfsck sources inside the produced UNIDOS.TXZ."""

    FILES = {"third_party/tool/a.c": b"int a;\n", "third_party/tool/sub/b.c": b"int b;\n",
             "third_party/tool/NOTICE.txt": b"notice\n"}

    def setUp(self):
        super().setUp()
        self.repo = self.root / "repo"
        self.repo.mkdir()
        self.git("init", "-q")
        for name, data in self.FILES.items():
            (self.repo / name).parent.mkdir(parents=True, exist_ok=True)
            (self.repo / name).write_bytes(data)
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "fixture")
        self.commit = self.git("rev-parse", "HEAD").strip()

    def git(self, *args):
        return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid", *args],
                              cwd=self.repo, check=True, capture_output=True, text=True, timeout=60).stdout

    def archive(self, members):
        path = self.root / "UNIDOS.TXZ"
        with tarfile.open(path, "w:xz") as tar:
            for name, data in members.items():
                info = tarfile.TarInfo(name)
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
        return path

    def findings(self, members, row, default_paths=("third_party/tool",)):
        return release.produced_source_findings("third_party/tool", row, list(default_paths), "UNIDOS.TXZ",
                                                self.archive(members), self.repo, self.commit)

    def test_matching_members_pass(self):
        members = {"ciukios/" + n: d for n, d in self.FILES.items()}
        self.assertEqual(self.findings(members, {"archive_members": {"ciukios/third_party/tool/": "third_party/tool/"}}), [])
        self.assertEqual(self.findings(members, {}, ["third_party/tool/a.c"]), [])
        renamed = {"upstream/tool-src.c": self.FILES["third_party/tool/a.c"]}
        self.assertEqual(self.findings(renamed, {"archive_members": {"upstream/tool-src.c": "third_party/tool/a.c"}}), [])

    def test_missing_differing_or_untracked_members_are_findings(self):
        row = {"archive_members": {"ciukios/third_party/tool/": "third_party/tool/"}}
        self.assertEqual(self.findings({"ciukios/other/a.c": b"x"}, row),
                         ["third_party/tool: UNIDOS.TXZ has no source member ciukios/third_party/tool/"])
        changed = {"ciukios/third_party/tool/a.c": b"int changed;\n"}
        self.assertEqual(self.findings(changed, row),
                         ["third_party/tool: UNIDOS.TXZ member ciukios/third_party/tool/a.c differs from "
                          "third_party/tool/a.c at the source commit"])
        extra = {"ciukios/third_party/tool/a.c": self.FILES["third_party/tool/a.c"],
                 "ciukios/third_party/tool/new.c": b"int n;\n"}
        self.assertEqual(self.findings(extra, row),
                         ["third_party/tool: UNIDOS.TXZ member ciukios/third_party/tool/new.c is not "
                          "third_party/tool/new.c at the source commit"])
        untracked = {"archive_members": {"x/": "untracked/"}}
        self.assertEqual(self.findings({"x/a.c": b"a"}, untracked),
                         ["third_party/tool: UNIDOS.TXZ member x/a.c is not untracked/a.c at the source commit"])

    def test_invalid_mappings_and_archives_are_findings(self):
        for mapping in ({"/abs/": "third_party/tool/"}, {"ciukios/x/": "third_party/tool"},
                        {"ciukios/x": "../tool"}, {"a/../b": "third_party/tool/a.c"}, ["x"], {"x": 1}):
            with self.subTest(mapping=mapping):
                found = self.findings({"ciukios/x": b"x"}, {"archive_members": mapping})
                self.assertEqual(found, ["third_party/tool: invalid archive_members for UNIDOS.TXZ"])
        broken = self.root / "UNIDOS.TXZ"
        broken.write_bytes(b"not a tar")
        found = release.produced_source_findings("t", {}, ["third_party/tool/a.c"], "UNIDOS.TXZ", broken,
                                                 self.repo, self.commit)
        self.assertTrue(found and "unreadable UNIDOS.TXZ" in found[0])

    def test_inventory_rows_from_the_produced_archive(self):
        inventory = json.loads((ROOT / release.RELEASE_SOURCES).read_text())
        cd = json.loads((ROOT / "config/cd-components.json").read_text())
        self.assertEqual(cd["archives"]["UNIDOS.TXZ"]["kind"], "produced")
        for name in ("freedos", "dosfsck", "xcdrom-2.2"):
            with self.subTest(name=name):
                self.assertEqual(inventory["vendored"][name]["source"], "UNIDOS.TXZ")
        tracked = set(subprocess.run(["git", "ls-files", "third_party/freedos"], cwd=ROOT, check=True,
                                     capture_output=True, text=True).stdout.splitlines())
        for prefix, target in inventory["vendored"]["freedos"]["archive_members"].items():
            with self.subTest(prefix=prefix):
                self.assertEqual(prefix.endswith("/"), target.endswith("/"))
                self.assertTrue(any(p == target or (target.endswith("/") and p.startswith(target)) for p in tracked))


class PrefixMapTests(unittest.TestCase):
    """Every recipe of the sixteen modules maps the repository root to `.`,
    and the cached recipes key their outputs on the files that set it."""

    @classmethod
    def setUpClass(cls):
        if not shutil.which("clang"):
            raise unittest.SkipTest("clang required")

    def test_flag_in_every_recipe(self):
        profiles = load("relaudit2_profiles", "sdk/gallium/profiles.py")
        mesa = load("relaudit2_mesa", "sdk/mesa/build.py")
        voodoo = load("relaudit2_voodoo_mesa", "sdk/voodoo/mesa/build.py")
        glide = load("relaudit2_glide_dll", "sdk/voodoo/glide/dll.py")
        historical = runpy.run_path(str(ROOT / "sdk/mesa-historical/build.py"))
        historical_target = load("relaudit2_mesa_historical_target", "sdk/mesa-historical/target.py")
        utah = load("relaudit2_utah_target", "sdk/utah-historical/target.py")
        from scripts.win32 import builtins, opengl32
        cc, pe_flags, _ = mesa.compile_flags(pe=True)
        vectors = {
            "gallium pe c (Mesa 21.3.9, libdrm, i740/SiS315)": profiles.target_flags("pe", "c"),
            "gallium pe c++": profiles.target_flags("pe", "c++"),
            "sdk/mesa 7.11.2 pe": pe_flags,
            "sdk/mesa 7.11.2 host": mesa.compile_flags()[1],
            "sdk/mesa 7.11.2 assembly": mesa.asm_flags(True, pe_flags, (), ROOT / "build"),
            "Glide2x/3x": glide.pe_flags()[1],
            "Voodoo Mesa 6.2.1": voodoo.target_flags("pe"),
            "Mesa 6.5.3 core flags": historical["flags"](ROOT / "build/Mesa-6.5.3"),
            "Mesa 6.5.3 s3v/trident pe": historical_target.compile_flags(ROOT / "build/Mesa-6.5.3", "pe", None,
                                                                         ROOT / "build"),
            "Utah-GLX riva128 pe": utah.target_flags("pe", None, []),
            "opengl32": opengl32.FLAGS,
            "ntdll": builtins.compile_flags(),
        }
        for label, flags in vectors.items():
            with self.subTest(label):
                self.assertIn(FLAG, flags)
        self.assertEqual(profiles.prefix_map_flags(), [FLAG])

    def test_cache_keys_cover_the_flag_recipes(self):
        from scripts.win32 import glmodules, voodoo
        gl_inputs, voodoo_inputs = set(glmodules.inputs()), set(voodoo.inputs())
        for path in ("sdk/gallium/profiles.py", "sdk/mesa/build.py", "sdk/mesa-historical/build.py",
                     "sdk/utah-historical/target.py"):
            with self.subTest(glmodules=path):
                self.assertIn(ROOT / path, gl_inputs)
        for path in ("sdk/gallium/profiles.py", "sdk/mesa/build.py", "sdk/voodoo/glide/dll.py",
                     "sdk/voodoo/mesa/build.py"):
            with self.subTest(voodoo=path):
                self.assertIn(ROOT / path, voodoo_inputs)

    def test_a_compiled_unit_carries_no_build_host_path(self):
        """The real Wine heap.c unit of ntdll (its __FILE__ names critical sections)."""
        from scripts.win32 import builtins
        core = ROOT / "sdk/win32"
        with tempfile.TemporaryDirectory() as temporary:
            obj = Path(temporary) / "heap.obj"
            subprocess.run(["clang", *builtins.compile_flags(), "-I" + str(core / "ntdll/wine_heap"),
                            "-I" + str(core / "ntdll/wine_heap/pe"), "-I" + str(ROOT / "third_party/wine/ntdll/include"),
                            "-c", str(core / "ntdll/heap.c"), "-o", str(obj)], check=True, capture_output=True,
                           timeout=600)
            data = obj.read_bytes()
        self.assertNotIn(str(ROOT).encode(), data)
        self.assertIsNone(release.HOST_PATH.search(data))
        self.assertIn(b"third_party\\wine\\ntdll\\heap.c", data)


class ManifestPathTests(unittest.TestCase):
    """build-manifest.json: the kernel, SDK size evidence and dos.licenses are
    repository-relative (the kernel case is in test_image_kernel)."""

    def test_repository_path_helpers(self):
        image = load("relaudit2_image_paths", "scripts/build_image.py")
        dos = load("relaudit2_dos_paths", "scripts/build_dos_image.py")
        sdk = load("relaudit2_check_sdk", "sdk/tests/check_sdk.py")
        for module in (image, dos, sdk):
            with self.subTest(module=module.__name__):
                self.assertEqual(module.repository_path(ROOT / "build/f0/VMM.ELF"), "build/f0/VMM.ELF")
                self.assertEqual(module.repository_path(ROOT / "build/f0/dos/../dos/unified-licenses"),
                                 "build/f0/dos/unified-licenses")
                self.assertEqual(module.repository_path("/elsewhere/fixture"), "/elsewhere/fixture")

    def test_dos_licenses_are_recorded_and_read_relative_to_the_checkout(self):
        dos = (ROOT / "scripts/build_dos_image.py").read_text()
        image = (ROOT / "scripts/build_image.py").read_text()
        self.assertIn('"licenses": repository_path(licenses)', dos)
        self.assertNotIn('"licenses": str(licenses)', dos)
        self.assertIn('license_dir=ROOT/dos_manifest["licenses"]', image)
        self.assertIn('(ROOT/manifest["licenses"]).iterdir()', image)
        self.assertIn('"kernel": repository_path(kernel)', image)

    def test_sdk_size_evidence_names_the_elf_relatively(self):
        sdk = load("relaudit2_check_sdk_inspect", "sdk/tests/check_sdk.py")
        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary)
            (work / "sdk").mkdir()
            (work / "sdk/manifest.json").write_text(json.dumps({"tools": {
                n: {"path": n} for n in ("llvm-readelf", "llvm-objdump", "llvm-size")}}))
            elf = work / "build/apps/demo/demo"
            elf.parent.mkdir(parents=True)
            elf.write_bytes(self.elf())

            def run(cmd):
                if cmd[0] == "llvm-size":
                    return f"   text\t   data\t    bss\t    dec\t    hex\tfilename\n     16\t      0\t      0\t     16\t     10\t{cmd[1]}\n"
                return ""

            with patch.object(sdk, "ROOT", work), patch.object(sdk, "SDK", work / "sdk"), \
                    patch.object(sdk, "run", side_effect=run), patch.object(sdk, "audit_code"):
                evidence = sdk.inspect(elf)
        self.assertTrue(evidence["size_output"].endswith("\tbuild/apps/demo/demo"), evidence["size_output"])
        self.assertNotIn(str(work), evidence["size_output"])

    def test_netsurf_size_evidence_names_the_install_path(self):
        """fx-relaudit round 4 (review r2 finding 6): sdk/netsurf/build.py rewrites the stage path that
        check_sdk.inspect actually prints (now repository-relative) to /Programs/netsurf. The statement
        is taken from build.py and run against the real inspect, for a stage inside and outside the checkout."""
        source = (ROOT / "sdk/netsurf/build.py").read_text()
        lines = [l.strip() for l in source.splitlines() if l.strip().startswith('elf["size_output"]=')]
        self.assertEqual(len(lines), 1, lines)
        sdk = load("relaudit4_check_sdk_netsurf", "sdk/tests/check_sdk.py")

        def run(cmd):
            if cmd[0] == "llvm-size":
                return f"   text\t   data\t    bss\t    dec\t    hex\tfilename\n     16\t      0\t      0\t     16\t     10\t{cmd[1]}\n"
            return ""

        with tempfile.TemporaryDirectory() as checkout, tempfile.TemporaryDirectory() as outside:
            work = Path(checkout)
            (work / "sdk").mkdir()
            (work / "sdk/manifest.json").write_text(json.dumps({"tools": {
                n: {"path": n} for n in ("llvm-readelf", "llvm-objdump", "llvm-size")}}))
            for stage in (work / "build/external/netsurf-target/stage", Path(outside) / "stage"):
                with self.subTest(stage=stage.relative_to(stage.parents[1])):
                    (stage / "Programs").mkdir(parents=True)
                    (stage / "Programs/netsurf").write_bytes(self.elf())
                    with patch.object(sdk, "ROOT", work), patch.object(sdk, "SDK", work / "sdk"), \
                            patch.object(sdk, "run", side_effect=run), patch.object(sdk, "audit_code"):
                        scope = {"checker": sdk, "stage": stage, "elf": sdk.inspect(stage / "Programs/netsurf")}
                        exec(lines[0], scope)
                    size = scope["elf"]["size_output"]
                    self.assertTrue(size.endswith("\t/Programs/netsurf"), size)
                    self.assertNotIn("stage", size)

    @staticmethod
    def elf():
        """ELF32 i386 ET_EXEC: RX, R and RW PT_LOAD pages plus PT_GNU_STACK."""
        data = bytearray(0x3000)
        data[:16] = b"\x7fELF\x01\x01\x01" + bytes(9)
        struct.pack_into("<HHIIIIIHHHHHH", data, 16, 2, 3, 1, 0x00400010, 52, 0, 0, 52, 32, 4, 40, 0, 0)
        loads = ((0x0000, 0x00400000, 5), (0x1000, 0x00401000, 4), (0x2000, 0x00402000, 6))
        for i, (offset, va, flags) in enumerate(loads):
            struct.pack_into("<8I", data, 52 + 32 * i, 1, offset, va, va, 0x100, 0x100, flags, 0x1000)
        struct.pack_into("<8I", data, 52 + 96, 0x6474E551, 0, 0, 0, 0, 0, 6, 16)
        return bytes(data)


class NoticeTests(unittest.TestCase):
    """The round-1 missing notices are installed under /system/licenses/."""

    ROWS = ("dosfsck", "linux-drm-6.1.100", "linux-netport2-6.12", "linux-pcmcia-6.12", "xf86-video-i740-1.3.6",
            "xf86-video-mga-2.0.1", "xf86-video-openchrome-0.6.0", "xf86-video-r128-6.12.1", "xf86-video-trident-1.4.0")
    # Installed elsewhere (the GPL text the DOS licence tree already carries).
    ELSEWHERE = {"third_party/dosfsck/COPYING"}

    def test_notices_are_in_the_image_licence_tree(self):
        image = load("relaudit2_image_notices", "scripts/build_image.py")
        payloads = image.desktop_license_payloads()
        for name, source in image.RELAUDIT_NOTICES.items():
            with self.subTest(name=name):
                self.assertEqual(payloads[f"/system/licenses/{name}"], ROOT / "third_party" / source)
        installed = {sha(Path(p).read_bytes()) for p in payloads.values() if Path(p).is_file()}
        inventory = json.loads((ROOT / release.RELEASE_SOURCES).read_text())
        for row in self.ROWS:
            for notice in inventory["vendored"][row]["notices"]:
                if notice in self.ELSEWHERE:
                    continue
                with self.subTest(notice=notice):
                    self.assertIn(sha((ROOT / notice).read_bytes()), installed)

    # Lead fix 2026-12-24: every shipped import's notices, so that a new
    # import cannot reach the release dry run without them (nine were missing
    # there for 1.0.0-beta.1). These are installed by other routes (the DOS
    # licence tree, the Wine/WineD3D, FreeDOS, firmware and CA trees, the
    # SDK and CD \LICENSES); the release dry run checks them on the media.
    OTHER_ROUTES = {
        "third_party/audio/gsm/COPYRIGHT", "third_party/brotli/LICENSE", "third_party/cacert/MPL-2.0.txt",
        "third_party/dosfsck/COPYING", "third_party/firmware/radeon/LICENSE", "third_party/firmware/radeon/WHENCE",
        "third_party/freedos/1.3/COPYING", "third_party/pixman/COPYING", "third_party/quickjs-ng/LICENSE",
        "third_party/tcc/COPYING", "third_party/wine/COPYING.LIB", "third_party/wine/LICENSE",
        "third_party/wine9-d3d/COPYING.LIB", "third_party/wine9-d3d/LICENSE",
    }

    def test_every_shipped_import_notice_is_installed(self):
        image = load("relaudit2_image_all_notices", "scripts/build_image.py")
        installed = {sha(Path(p).read_bytes()) for p in image.desktop_license_payloads().values()
                     if Path(p).is_file()}
        inventory = json.loads((ROOT / release.RELEASE_SOURCES).read_text())
        for section in ("vendored", "external"):
            for name, row in inventory[section].items():
                if row.get("shipped") in ("no", "reference"):
                    continue
                for notice in row.get("notices", []):
                    if notice in self.OTHER_ROUTES:
                        continue
                    with self.subTest(section=section, row=name, notice=notice):
                        self.assertIn(sha((ROOT / notice).read_bytes()), installed)


class StartupDiskSourceTests(unittest.TestCase):
    """Lead decision 1: SHSUCDX and XCDROM from public, tracked archives."""

    def test_rescue_archives_are_public_and_pinned(self):
        rows = json.loads((ROOT / "third_party/freedos/1.3/RESCUE.json").read_text())
        archives = {r["archive"] for r in rows}
        self.assertEqual(archives, {"third_party/xcdrom-2.2/xcdrom22.zip", "third_party/freedos/1.3/rescue/shsucdx.zip"})
        tracked = set(subprocess.run(["git", "ls-files", "--others", "--cached", "--exclude-standard", "third_party"],
                                     cwd=ROOT, check=True, capture_output=True, text=True).stdout.splitlines())
        for row in rows:
            with self.subTest(archive=row["archive"]):
                self.assertNotIn("third_party/drivers", row["archive"])
                self.assertIn(row["archive"], tracked)
                self.assertEqual(sha((ROOT / row["archive"]).read_bytes()), row["sha256"])
                with zipfile.ZipFile(ROOT / row["archive"]) as archive:
                    for member, digest in row["members"].items():
                        self.assertEqual(sha(archive.read(member)), digest, member)
        unified = (ROOT / "scripts/unified_dos.py").read_text()
        self.assertNotIn("third_party/drivers/", unified)
        with zipfile.ZipFile(ROOT / "third_party/xcdrom-2.2/xcdrom22.zip") as archive:
            self.assertEqual((ROOT / "third_party/xcdrom-2.2/COPYING").read_bytes(), archive.read("GNU_GPL.TXT"))


if __name__ == "__main__":
    unittest.main()

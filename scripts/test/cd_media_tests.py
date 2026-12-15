#!/usr/bin/env python3
"""f9-01 host tests: Setup CD media (boot image, ISO, eligibility, manifest)
and the kernel model (cdview, boot-CD identification, Setup-mode storage).

Synthetic, lawful fixtures only: a small canonical-style disk image built
from mbr.asm, ciukldr.asm and mkfs.fat/mtools, pinned stand-in archives and
NTFS/FAT/blank fixture disks. Everything stays in build/host/cd-media (never
/tmp); the fixture boot image is about 300 MB because the loader requires
FAT32 with 8 sectors per cluster (>= 65,525 clusters).
Run: nice -n 19 python3 scripts/test/cd_media_tests.py
"""
# SPDX-License-Identifier: GPL-2.0-only
import copy
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest import mock
from types import SimpleNamespace

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / "build/host/cd-media"
EPOCH = 1792590978
IDENTITY_ADDRESS = 0xC0100040
IDENTITY = "CIUKI-BUILD-IDENTITY host-fixture 1792590978"


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


cd = module("cd_media_build_cd", ROOT / "scripts/build_cd.py")
bi = module("cd_media_build_image", ROOT / "scripts/build_image.py")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def env():
    return dict(os.environ, TZ="UTC", LC_ALL="C", SOURCE_DATE_EPOCH=str(EPOCH))


def run(*args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, env=env(), cwd=ROOT, **kwargs)


def fake_kernel():
    """ELF32 with one PT_LOAD at 0xC0100000 (file offset 0x1000) holding the identity."""
    body = bytearray(0x200)
    text = (IDENTITY + "\n").encode()
    body[0x40:0x40 + len(text)] = text
    header = bytearray(52)
    header[:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHIIIIIHHHHHH", header, 16, 2, 3, 1, 0xC0100000, 52, 0, 0, 52, 32, 1, 40, 0, 0)
    ph = struct.pack("<IIIIIIII", 1, 0x1000, 0xC0100000, 0x00100000, len(body), len(body), 5, 0x1000)
    data = bytearray(0x1000 + len(body))
    data[:52] = header
    data[52:84] = ph
    data[0x1000:] = body
    return bytes(data)


PAYLOAD = {
    "/system/VMM.ELF": fake_kernel(),
    "/system/BOOT.CFG": b"safe=0 serial=1\n",
    **{"/System/tests/" + name: b"installed helper fixture\n"
       for name in ("demo", "gfxdemo", "libc_smoke", "sectest")},
    "/Programs/tcc": bytes((i * 7 + 3) & 255 for i in range(70000)),
    "/Programs/netsurf": b"netsurf placeholder\n" * 100,
    "/Programs/hwreport": b"\x7fELF placeholder hwreport program for the host fixture\n",
    "/System/Win32/kernel32.dll": bytes(range(256)) * 20,
    "/System/sdk/include/stdio.h": b"/* fixture */\n",
    "/system/licenses/WINE-LICENSE": b"Wine LGPL fixture notice\n",
    "/system/licenses/NetSurf-SOURCE.txt": b"NetSurf GPL-2.0 fixture\n",
    "/system/licenses/zlib.txt": b"zlib fixture\n",
    "/system/licenses/wolf3d-shareware-VENDOR.DOC": b"Apogee fixture\n",
    "/system/licenses/doom-shareware-README.TXT": b"id fixture\n",
    "/system/licenses/quake-shareware-SLICNSE.TXT": b"id fixture\n",
    "/system/licenses/war2-demo-VENDOR.TXT": b"Blizzard fixture\n",
    "/system/licenses/duke3d-shareware-LICENSE.TXT": b"3D Realms fixture\n",
    "/Games/CIUKIGAM.IMG": bytes(10240),
    "/system/dos/DOSBOOT.IMG": bytes([0xEB, 0x3C, 0x90]) + bytes(8189),
    "/System/dos/UNIFIED.IMG": b"unified DOS fixture\n" * 431,
    "/WINDOWS/FONTS/LiberationMono-Regular.ttf": b"font fixture" * 50,
    # fx-safedisc round 9: the windows row (kernel32.dll above) carries its
    # declared user data, as the image does (setup_components.py).
    "/WINDOWS/WIN.INI": b"[windows]\r\n",
    "/system/SoundFonts/soundfonts.json": b"{}\n",
    "/Documents/empty.txt": b"",
    "/Documents/A long Mixed Case name.txt": b"long name\n",
    # sec-user-02: the ready image's seed and state (excluded from the CD).
    "/System/Security/provision.seed": bi.ready_seed(),
    "/System/Security/bootstrap.state": bi.bootstrap_state(1, 2048 << 32 | 0x1234ABCD, hashlib.sha256(bi.ready_seed()).digest()),
    "/System/Services/accounts": b"\x7fELF placeholder account service for the host fixture\n",
}
# fx-setupcd R3: the diagnostic canonical CD has 420 boot-image notices.
# Exercise that count (beyond the former 256 inventory / 384 view bounds)
# using synthetic notice bytes, without copying any private build payload.
PAYLOAD.update({f"/system/licenses/notice-{i:04d}.txt": b"Synthetic licence notice\n"
                for i in range(412)})
# The image builder installs the Setup catalogue /system/SETUP.LST, derived
# from the payload map (scripts/setup_components.py); the CD build compares it
# with the media's own derivation, so the fixture installs the same file.
_components = module("cd_media_setup_components", ROOT / "scripts/setup_components.py")
PAYLOAD["/system/SETUP.LST"] = _components.catalogue(
    json.loads(cd.COMPONENTS.read_text()),
    [{"path": p, "sha256": hashlib.sha256(d).hexdigest(), "size": len(d)} for p, d in sorted(PAYLOAD.items())])[0]
DIRECTORIES = ["/Documents", "/Documents/Desktop", "/Games", "/Program Files", "/Program Files/Common Files",
               "/Programs", "/System", "/System/tests", "/System/Win32", "/System/licenses", "/System/dos", "/System/sdk",
               "/System/sdk/include", "/WINDOWS", "/WINDOWS/FONTS", "/WINDOWS/SYSTEM", "/System/SoundFonts", "/System/Security", "/System/Services"]
PROVISIONING = {"kind": "ready", "origin": 1, "seed": "/System/Security/provision.seed", "state": "/System/Security/bootstrap.state"}
CD_PAYLOAD = {p: d for p, d in PAYLOAD.items() if not p.casefold().startswith("/system/security/")}  # what Setup media carry


def assemble(work):
    mbr = work / "mbr.bin"
    loader = work / "ciukldr.bin"
    run("nasm", "-f", "bin", ROOT / "src/boot/mbr.asm", "-o", mbr)
    run("nasm", "-f", "bin", "-dCIUKI_VERSION='host fixture'", ROOT / "src/boot/ciukldr.asm", "-o", loader)
    return mbr.read_bytes(), bytes(bi.prepare_loader(loader.read_bytes()))


def make_disk_image(work, native=False):
    """A canonical-style disk image: MBR + signature, loader at LBA 1, FAT32 at 2048."""
    directory = work / "disk"
    directory.mkdir(parents=True)
    mbr_code, loader = assemble(work)
    volume = work / "disk.fat"
    sectors = 40 * 1024 * 2
    with volume.open("wb") as f:
        f.truncate(sectors * 512)
    run("mkfs.fat", "--invariant", "-F", "32", "-s", "1", "-n", "CIUKIOS", volume, stdout=subprocess.DEVNULL)
    staging = work / "payload"
    sources = {}
    for path, data in sorted(PAYLOAD.items()):
        source = staging / path.lstrip("/")
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_bytes(data)
        sources[path] = source
    placed = {p:p for p in sources}
    directories = DIRECTORIES
    layout_report = {}
    if native:
        layout = module('cd_fixture_native', ROOT/'scripts/native_layout_image.py')
        _, directories, marker, layout_report = layout.plan(sources, DIRECTORIES,
            bundled=[p for p,s in sources.items() if p.startswith('/Programs/') and s.read_bytes()[:4]==b'\x7fELF'])
        placed = layout_report.pop('placed')
        layout_report['placement'] = placed
        source = staging/'NATIVE.LAY'; source.write_bytes(marker)
        sources[layout.MARKER] = source; placed[layout.MARKER] = layout.MARKER
    for d in sorted(directories,key=lambda p:(p.count('/'),p)):
        run("mmd", "-i", volume, "::" + d)
    for path,source in sources.items():
        run("mcopy", "-i", volume, source, "::" + placed[path])
    if native:
        run("mattrib", "-i", volume, "+h", "+s", "::/System")
    run("mattrib", "-i", volume, "+r", "::" + placed["/WINDOWS/FONTS/LiberationMono-Regular.ttf"])
    mbr = bytearray(mbr_code)
    struct.pack_into("<I", mbr, 440, 0x4B554943)
    struct.pack_into("<B3sB3sII", mbr, 446, 0x80, b"\x20\x21\0", 0x0C, b"\xfe\xff\xff", 2048, sectors)
    image = directory / "ciukios.img"
    with image.open("wb") as f:
        f.write(mbr)
        f.write(loader)
        f.seek(2048 * 512)
        f.write(volume.read_bytes())
    head = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    identity = module("cd_media_version", ROOT / "scripts/ciuki_version.py").load()
    version = identity["version"]
    kernel = sha(PAYLOAD["/system/VMM.ELF"])
    # fx-6: the disk kernel has no debug sections; build-clock.json binds the complete ELF.
    full_kernel = sha(b"complete kernel with debug sections, not installed")
    archive = directory/'ciukidos-unified-source.tar.xz'
    import source_archive
    source_archive.write(archive, [("fixture-source.txt", b"Synthetic unified DOS corresponding-source fixture\n", False)], EPOCH)
    manifest = {"schema_version": 1, "version": version, "version_full": version + "+build.fixture.g" + head[:12],
                "version_display": identity["display"], "git_revision": head, "git_dirty": True,
                "image": "ciukios.img", "image_sha256": sha(image.read_bytes()), "kernel_sha256": kernel,
                "kernel_full_sha256": full_kernel,
                "build_epoch": EPOCH, "payloads": [{"path": p, "sha256": sha(d), "size": len(d)} for p, d in sorted(PAYLOAD.items())],
                "games": {"packages": [{"name": n} for n in ("wolf3d-shareware", "doom-shareware", "quake-shareware", "war2-demo", "duke3d-shareware")]},
                "provisioning": PROVISIONING,
                "unified_dos": {"corresponding_source": {"sha256": cd.sha256_file(archive)}}}
    if native:
        manifest['native_layout'] = layout_report
    (directory / "build-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    (directory / "build-clock.json").write_text(json.dumps({"utc_epoch": EPOCH, "kernel_sha256": full_kernel, "version": version}) + "\n")
    volume.unlink()
    return image, mbr_code, loader


def make_config(work):
    """The real component table; stand-in archives with their own pins; a
    narrow source tree so the fixture stays small."""
    config = json.loads(cd.COMPONENTS.read_text())
    sources = work / "sources"
    sources.mkdir()
    pins = {}
    for name in ("WINE100.TXZ", "NETSURF.TGZ", "JENT370.TGZ", "FDKERNEL.ZIP", "FDCOM.ZIP", "FDSHARE.ZIP"):
        data = f"{name} stand-in archive for the host fixture\n".encode()
        (sources / name).write_bytes(data)
        pins[name] = sha(data)
        config["archives"][name].update({"file": str((sources / name).relative_to(ROOT)), "pin": str((sources / "pins.json").relative_to(ROOT)),
                                         "key": name.replace(".", "_")})
    (sources / "pins.json").write_text(json.dumps({k.replace(".", "_"): v for k, v in pins.items()}))
    config["source_tree"]["include"] = ["Makefile", "LICENSE", "VERSION"]
    path = work / "components.json"
    path.write_text(json.dumps(config, indent=2))
    return path, config


def fixture_source_tree_archive(config, output, epoch, required_archives=None):
    """The media fixture is not a build of this repository or its upstreams.

    Real closure and pinned-reference behaviour have dedicated source tests.
    Keep the synthetic three-file bundle independent of those build inputs.
    """
    names = ("Makefile", "LICENSE", "VERSION")
    if config["source_tree"]["include"] != list(names):
        raise ValueError("unexpected media fixture source selection")
    import source_archive
    source_archive.write(output, (("ciukios/" + p, (ROOT / p).read_bytes(), False) for p in names), epoch)
    return len(names)


def build_fixture(*args, **kwargs):
    with mock.patch.object(cd, "source_tree_archive", fixture_source_tree_archive):
        return cd.build(*args, **kwargs)


def make_fixture_disks(work):
    blank = work / "blank.img"
    with blank.open("wb") as f:
        f.truncate(8 * 1024 * 1024)
    def wrap(volume, kind, out):
        mbr = bytearray(512)
        count = volume.stat().st_size // 512
        struct.pack_into("<B3sB3sII", mbr, 446, 0x00, b"\x20\x21\0", kind, b"\xfe\xff\xff", 2048, count)
        mbr[510:] = b"\x55\xaa"
        with out.open("wb") as f:
            f.write(mbr)
            f.seek(2048 * 512)
            f.write(volume.read_bytes())
        volume.unlink()
    fat = work / "fat.part"
    with fat.open("wb") as f:
        f.truncate(16 * 1024 * 1024)
    run("mkfs.fat", "--invariant", "-F", "16", "-n", "OCCUPIED", fat, stdout=subprocess.DEVNULL)
    note = work / "OCCUPIED.TXT"
    note.write_bytes(b"existing data that Setup must not touch\n")
    run("mcopy", "-i", fat, note, "::/OCCUPIED.TXT")
    wrap(fat, 0x06, work / "fat.img")
    ntfs = work / "ntfs.part"
    with ntfs.open("wb") as f:
        f.truncate(16 * 1024 * 1024)
    run("mkntfs", "-q", "-Q", "-F", "-s", "512", "-p", "2048", "-L", "OCCUPIED", ntfs, stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL)
    wrap(ntfs, 0x07, work / "ntfs.img")
    return blank, work / "fat.img", work / "ntfs.img"


class GeometryTests(unittest.TestCase):
    def plan(self, clusters):
        with mock.patch.object(Path, "stat", return_value=SimpleNamespace(st_size=clusters * 4096)):
            return cd.plan_geometry({"/payload": "unused"}, [])

    def test_payload_and_computed_reserve_fit_without_percentage(self):
        partition, plan = self.plan(100000)
        self.assertEqual(plan["planned_clusters"], 100001)  # includes the root directory
        self.assertEqual(plan["runtime_reserve_clusters"], 0)
        self.assertEqual(plan["minimum_padding_clusters"], 0)
        self.assertEqual(partition + cd.PART_LBA, 835380)
        self.assertEqual(plan["formatted_clusters"], 103938)
        cd.check_boot_capacity(cd.fat32_geometry(partition), plan)

    def test_minimum_and_rounding_boundaries(self):
        for clusters in (0, 65523, 65524, 65525, 65526, 98219, 100000, 103937, 103938, 200000):
            with self.subTest(clusters=clusters):
                partition, plan = self.plan(clusters)
                self.assertEqual(plan["planned_clusters"], max(65525, clusters + 1))
                self.assertEqual(plan["minimum_padding_clusters"], max(0, 65525 - clusters - 1))
                image = partition + cd.PART_LBA
                self.assertEqual(image % cd.IMAGE_GRANULE, 0)
                self.assertLess(plan["track_tail_sectors"], cd.SPT)
                facts = cd.fat32_geometry(partition)
                cd.check_boot_capacity(facts, plan)
                self.assertEqual((cd.PART_LBA + cd.FAT_RESERVED + 2 * facts["fat_sectors"]) * cd.SECTOR % cd.CD_BLOCK,
                                 0)
                # The preceding allowed geometry cannot fit this allocation.
                self.assertLess(cd.fat32_geometry(partition - cd.IMAGE_GRANULE)["clusters"],
                                plan["planned_clusters"])

    def test_shrink_below_fat32_minimum_is_refused(self):
        cd.check_boot_capacity({"clusters": 65525, "fat_sectors": 512})
        with self.assertRaisesRegex(ValueError, "FAT32 cluster count"):
            cd.check_boot_capacity({"clusters": 65524, "fat_sectors": 512}, {"planned_clusters": 1})
        with self.assertRaisesRegex(ValueError, "FAT32 cluster count"):
            cd.check_boot_capacity({"clusters": 65525, "fat_sectors": 511})
        with self.assertRaisesRegex(ValueError, "planned allocation"):
            cd.check_boot_capacity({"clusters": 65525, "fat_sectors": 512}, {"planned_clusters": 65526})

    def test_directory_growth_is_counted_before_sizing(self):
        names = {"/folder/" + str(i) + "a" * 120: "unused" for i in range(100)}
        with mock.patch.object(Path, "stat", return_value=SimpleNamespace(st_size=0)):
            _, plan = cd.plan_geometry(names, ["/folder"])
        self.assertEqual(plan["payload_clusters"], 0)
        self.assertEqual(plan["directory_clusters"], 11)  # root + ten grown directory clusters


class SharingTests(unittest.TestCase):
    def test_synthetic_source_producer_is_isolated_and_restored(self):
        original = cd.source_tree_archive
        config = {"source_tree": {"include": ["Makefile", "LICENSE", "VERSION"]}}
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "source.txz"
            def synthetic_build():
                return cd.source_tree_archive(config, output, EPOCH)
            with mock.patch.object(cd, "build", side_effect=synthetic_build):
                self.assertEqual(build_fixture(), 3)
            self.assertIs(cd.source_tree_archive, original)
            with tarfile.open(output, "r:xz") as archive:
                self.assertEqual(archive.getnames(), ["ciukios/" + p for p in ("Makefile", "LICENSE", "VERSION")])
                for member in archive:
                    self.assertEqual(archive.extractfile(member).read(),
                                     (ROOT / member.name.removeprefix("ciukios/")).read_bytes())

    def test_identical_files_share_without_truncating_hardlinked_sources(self):
        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary)
            boot_a, boot_b = work / "a", work / "b"
            boot_a.write_bytes(b"same notice")
            boot_b.write_bytes(boot_a.read_bytes())
            tree = work / "tree"
            (tree / "COMPONEN").mkdir(parents=True)
            (tree / "LICENSES").mkdir()
            (tree / "COMPONEN/F1.BIN").hardlink_to(boot_a)
            (tree / "LICENSES/L1.TXT").write_bytes(boot_a.read_bytes())
            (tree / "COMPONEN/SETUP.LST").write_bytes(b"catalogue differs")
            (tree / "LICENSES/EMPTY.TXT").touch()
            (tree / cd.MANIFEST_COPY).write_bytes(boot_a.read_bytes())
            iso_files = {p.relative_to(tree).as_posix(): p for p in tree.rglob("*") if p.is_file()}
            shared = {}
            sources = {"/b": boot_b, "/a": boot_a}
            cd.share_boot_files(tree, iso_files, sources, shared)
            self.assertEqual(shared, {"COMPONEN/F1.BIN": "/a", "LICENSES/L1.TXT": "/a"})
            self.assertEqual(boot_a.read_bytes(), b"same notice")
            self.assertEqual(boot_b.read_bytes(), b"same notice")
            for path in shared:
                self.assertEqual((tree / path).read_bytes(), b"")
                self.assertEqual(iso_files[path].read_bytes(), b"same notice")
            self.assertEqual((tree / "COMPONEN/SETUP.LST").read_bytes(), b"catalogue differs")
            self.assertEqual((tree / cd.MANIFEST_COPY).read_bytes(), b"same notice")
            # Repeated selection preserves the real sources behind existing placeholders.
            cd.share_boot_files(tree, iso_files, sources, shared)
            self.assertEqual(len(shared), 2)

    def test_repeated_aliases_reuse_one_verified_contiguous_run(self):
        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary)
            source = work / "payload"
            source.write_bytes(b"notice" * 800)
            boot = work / "boot-bytes"
            boot.write_bytes(bytes(2048) + source.read_bytes() + bytes(4096))
            shared = {"COMPONEN/F1.BIN": "/notice", "LICENSES/L1.TXT": "/notice"}
            with mock.patch.object(cd, "PART_LBA", 0), \
                 mock.patch.object(cd, "boot_image_facts", return_value={"sectors_per_cluster": 8,
                                   "bytes_per_sector": 512, "data_start": 4, "clusters": 10}), \
                 mock.patch.object(cd, "run", return_value=SimpleNamespace(stdout="::/native/notice <2-3>\n")) as run:
                rows = cd.shared_boot_extents(boot, shared, {"/notice": source}, {"/notice": "/native/notice"}, 0)
            self.assertEqual(run.call_count, 1)
            self.assertEqual(len(rows), 2)
            self.assertEqual(rows[1], dict(rows[0], path="LICENSES/L1.TXT"))
            self.assertEqual(rows[0]["boot_offset"], 2048)

    @staticmethod
    def record(name, block, size, directory=False):
        name = name.encode("ascii")
        row = bytearray(33 + len(name) + (len(name) % 2 == 0))
        row[0] = len(row)
        row[2:10] = struct.pack("<I", block) + struct.pack(">I", block)
        row[10:18] = struct.pack("<I", size) + struct.pack(">I", size)
        row[25] = 2 if directory else 0
        row[32] = len(name)
        row[33:33 + len(name)] = name
        return row

    def test_component_catalogue_and_licence_records_point_at_same_bytes(self):
        # A tiny byte fixture exercises the real directory parser and patcher.
        raw = bytearray(32 * 2048)
        raw[16 * 2048 + 156:16 * 2048 + 190] = self.record("\0", 19, 2048, True)
        root = (self.record(cd.BOOT_IMAGE + ";1", 22, 8 * 2048) +
                self.record("COMPONEN", 20, 2048, True) + self.record("LICENSES", 21, 2048, True))
        raw[19 * 2048:19 * 2048 + len(root)] = root
        component = self.record("F1.BIN;1", 0, 0) + self.record("SETUP.LST;1", 0, 0)
        raw[20 * 2048:20 * 2048 + len(component)] = component
        licence = self.record("L1.TXT;1", 0, 0)
        raw[21 * 2048:21 * 2048 + len(licence)] = licence
        data = b"catalogue or notice bytes"
        raw[23 * 2048:23 * 2048 + len(data)] = data
        rows = [dict(path=p, boot_offset=2048, size=len(data), sha256=hashlib.sha256(data).hexdigest())
                for p in ("COMPONEN/F1.BIN", "COMPONEN/SETUP.LST", "LICENSES/L1.TXT")]
        with tempfile.TemporaryDirectory() as temporary:
            fixture = Path(temporary) / "directory-bytes"
            fixture.write_bytes(raw)
            bad = [dict(rows[0]), dict(rows[1], sha256="0" * 64)]
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                cd.patch_shared_extents(fixture, bad)
            self.assertEqual(fixture.read_bytes(), raw)  # no partially published aliases
            cd.patch_shared_extents(fixture, rows)
            after = fixture.read_bytes()
            self.assertEqual(after[22 * 2048:], raw[22 * 2048:])  # boot bytes are untouched
            files = {}
            cd.iso_tree(io.BytesIO(after), 19, 2048, "", files, [])
            cd.check_shared_extents(io.BytesIO(after), files, rows)
            for row in rows:
                self.assertEqual(files[row["path"]], (23, len(data)))
            # Restoring a separately stored copy violates the shared-storage contract.
            wrong = dict(files, **{"LICENSES/L1.TXT": (24, len(data))})
            with self.assertRaisesRegex(ValueError, "pointer"):
                cd.check_shared_extents(io.BytesIO(after), wrong, rows)
            with self.assertRaisesRegex(ValueError, "not an empty file"):
                cd.patch_shared_extents(fixture, rows)


class Fixture:
    built = None

    @classmethod
    def get(cls):
        if cls.built:
            return cls.built
        if WORK.exists():
            shutil.rmtree(WORK)
        WORK.mkdir(parents=True)
        image, mbr_code, loader = make_disk_image(WORK)
        config_path, config = make_config(WORK)
        setup = WORK / "setup.elf"
        setup.write_bytes(b"\x7fELF placeholder setup program for the host fixture\n")
        outputs = {}
        for name in ("a", "b"):
            outputs[name] = build_fixture(image, WORK / name, setup, config_path=config_path, allow_source_mismatch=True)
        cls.built = {"image": image, "mbr_code": mbr_code, "loader": loader, "config_path": config_path, "config": config,
                     "setup": setup, "manifests": outputs, "a": WORK / "a", "b": WORK / "b"}
        return cls.built


def chs(lba):
    c, rest = divmod(lba, 255 * 63)
    h, s = divmod(rest, 63)
    return bytes((h, (s + 1) | ((c >> 8) & 3) << 6, c & 255))


class EligibilityTests(unittest.TestCase):
    def setUp(self):
        self.config = json.loads(cd.COMPONENTS.read_text())
        self.games = ["wolf3d-shareware", "doom-shareware", "quake-shareware", "war2-demo", "duke3d-shareware"]
        self.paths = sorted({*CD_PAYLOAD, "/Programs/setup", "/system/RELEASE.JSON"})
        self.assertIn("/Programs/hwreport", self.paths)

    def test_animated_cursor_payloads_have_system_sources(self):
        paths = [f"/system/cursors/{name}" for name in ("hourglass.ani", "working.ani")]
        assignment, present, required = cd.eligibility(self.config, paths, [])
        self.assertEqual(assignment, dict.fromkeys(paths, "system"))
        self.assertEqual(present, ["system"])
        self.assertIn("CIUKIOS.TXZ", required)

    def test_every_fixture_path_has_a_row(self):
        assignment, present, required = cd.eligibility(self.config, self.paths, self.games)
        self.assertEqual(assignment["/Programs/netsurf"], "netsurf")
        for name in ("demo", "gfxdemo", "libc_smoke", "sectest"):
            self.assertEqual(assignment["/System/tests/" + name], "system")
        self.assertEqual(assignment["/system/licenses/WINE-LICENSE"], "windows")
        self.assertEqual(assignment["/system/licenses/wolf3d-shareware-VENDOR.DOC"], "wolf3d")
        self.assertEqual(assignment["/system/licenses/war2-demo-VENDOR.TXT"], "war2-demo")
        self.assertEqual(assignment["/system/licenses/duke3d-shareware-LICENSE.TXT"], "duke3d-shareware")
        duke = next(c for c in self.config["components"] if c["id"] == "duke3d-shareware")
        self.assertIn("WRITTEN PERMISSION", duke["conditions"])
        war2 = next(c for c in self.config["components"] if c["id"] == "war2-demo")
        self.assertEqual((war2["class"], war2["package"]), ("bundled-shareware", "war2-demo"))
        self.assertIn("PRIOR signed written permission", war2["conditions"])
        self.assertEqual(assignment["/system/SoundFonts/soundfonts.json"], "system")
        self.assertIn("WINE100.TXZ", required)
        self.assertIn("NETSURF.TGZ", required)
        self.assertIn("CIUKIOS.TXZ", required)

    def test_setup_programs_payload_check(self):
        """f9-07 amendment 1: the Setup CD carries /Programs/hwreport next to /Programs/setup."""
        target = WORK / "setup-programs"
        shutil.rmtree(target, ignore_errors=True)
        target.mkdir(parents=True)
        elf = target / "elf"
        elf.write_bytes(b"\x7fELF fixture\n")
        text = target / "text"
        text.write_bytes(b"not an elf\n")
        both = {"/Programs/setup": elf, "/Programs/hwreport": elf, "/Programs/tcc": text}
        cd.check_setup_programs(both)
        cd.check_setup_programs({"/PROGRAMS/SETUP": elf, "/programs/HWREPORT": elf})   # FAT case-insensitive
        with self.assertRaisesRegex(ValueError, "Setup CD payload lacks /Programs/hwreport"):
            cd.check_setup_programs({"/Programs/setup": elf})
        with self.assertRaisesRegex(ValueError, "Setup CD payload lacks /Programs/setup"):
            cd.check_setup_programs({"/Programs/hwreport": elf})
        with self.assertRaisesRegex(ValueError, "/Programs/hwreport is not an ELF program"):
            cd.check_setup_programs({"/Programs/setup": elf, "/Programs/hwreport": text})
        # The program is a payload of the canonical disk image, so the CD takes it from there.
        self.assertEqual(cd.assign("/Programs/hwreport", self.config["components"])["id"], "system")
        self.assertIn("/Programs/hwreport", cd.SETUP_PROGRAMS)
        self.assertRegex((ROOT / "scripts/build_image.py").read_text(), r'"/Programs/hwreport": DESKTOP / "hwreport"')
        shutil.rmtree(target, ignore_errors=True)

    def test_path_without_component_fails(self):
        with self.assertRaisesRegex(ValueError, "payload path without a component: /Unlisted/file"):
            cd.eligibility(self.config, [*self.paths, "/Unlisted/file"], self.games)
        with self.assertRaisesRegex(ValueError, "without a component: /system/OTHER.BIN"):
            cd.eligibility(self.config, [*self.paths, "/system/OTHER.BIN"], self.games)

    def test_copyleft_without_archive_fails(self):
        config = copy.deepcopy(self.config)
        next(c for c in config["components"] if c["id"] == "netsurf")["archives"] = []
        with self.assertRaisesRegex(ValueError, "copyleft component netsurf lists no source archive"):
            cd.eligibility(config, self.paths, self.games)
        # A present copyleft component whose archive cannot be produced fails the build.
        assignment, present, required = cd.eligibility(self.config, [*self.paths, "/system/licenses/CIUKIDOS.TXT"], self.games)
        self.assertIn("dos-unified", present)
        self.assertIn("UNIDOS.TXZ", required)
        target = WORK / "eligibility"
        shutil.rmtree(target, ignore_errors=True)
        with self.assertRaisesRegex(ValueError, r"UNIDOS.TXZ is required but not produced \(f3-55: ciukidos-unified-source.tar.xz absent\)"):
            cd.build_archives(self.config, ["UNIDOS.TXZ"], target, EPOCH, WORK, {})
        # Produced beside the image, it must match the image build's manifest.
        produced = WORK / "unified-fixture"
        shutil.rmtree(produced, ignore_errors=True)
        produced.mkdir(parents=True)
        (produced / "ciukidos-unified-source.tar.xz").write_bytes(b"unified source fixture")
        record = {"unified_dos": {"corresponding_source": {"sha256": sha(b"unified source fixture")}}}
        archives = cd.build_archives(self.config, ["UNIDOS.TXZ"], target, EPOCH, produced, record)
        self.assertEqual(archives["UNIDOS.TXZ"]["sha256"], sha(b"unified source fixture"))
        record["unified_dos"]["corresponding_source"]["sha256"] = sha(b"other")
        with self.assertRaisesRegex(ValueError, "UNIDOS.TXZ: SHA-256 differs from build-manifest.json"):
            cd.build_archives(self.config, ["UNIDOS.TXZ"], target, EPOCH, produced, record)
        shutil.rmtree(produced, ignore_errors=True)
        for marker in ("/system/dos/UNIFIED.IMG", "/system/licenses/SHARE.TXT"):
            self.assertIn("UNIDOS.TXZ", cd.eligibility(self.config, [*self.paths, marker], self.games)[2])
        config = copy.deepcopy(self.config)
        config["archives"]["NETSURF.TGZ"]["file"] = "Makefile"
        with self.assertRaisesRegex(ValueError, "NETSURF.TGZ: SHA-256 differs"):
            cd.build_archives(config, ["NETSURF.TGZ"], target, EPOCH)
        shutil.rmtree(target, ignore_errors=True)

    def test_shareware_conditions(self):
        wolf = next(c for c in self.config["components"] if c["id"] == "wolf3d")
        self.assertEqual(wolf["class"], "bundled-shareware")
        self.assertIn("Apogee permission for bundles/CD-ROM (VENDOR.DOC [3][C]) not on file", wolf["conditions"])
        config = copy.deepcopy(self.config)
        next(c for c in config["components"] if c["id"] == "quake")["conditions"] = " "
        with self.assertRaisesRegex(ValueError, "bundled-shareware component quake lacks its conditions text"):
            cd.eligibility(config, self.paths, self.games)
        config = copy.deepcopy(self.config)
        next(c for c in config["components"] if c["id"] == "war2-demo")["conditions"] = ""
        with self.assertRaisesRegex(ValueError, "bundled-shareware component war2-demo lacks its conditions text"):
            cd.eligibility(config, self.paths, self.games)
        with self.assertRaisesRegex(ValueError, "games package heretic-shareware has no component row"):
            cd.eligibility(self.config, self.paths, [*self.games, "heretic-shareware"])

    def test_canonical_payload_is_covered(self):
        for candidate in (ROOT / "build/f0/build-manifest.json", ROOT / "build/f0-main/build-manifest.json"):
            if candidate.is_file():
                manifest = json.loads(candidate.read_text())
                # sec-user-02: build_cd.py leaves the ready image's account seed and
                # bootstrap.state off the Setup medium; eligibility never sees them.
                provisioning = manifest.get("provisioning") or {}
                ready_only = {provisioning[k].casefold() for k in ("seed", "state") if provisioning.get(k)}
                # fx-privpayload: private payloads stay off the medium by default.
                paths = [p["path"] for p in manifest["payloads"] if p["path"].casefold() not in ready_only
                         and not p.get("private")]
                paths += ["/Programs/setup", "/system/RELEASE.JSON"]
                games = [p["name"] for p in manifest.get("games", {}).get("packages", [])]
                cd.eligibility(self.config, paths, games)
                self.assertFalse(any("DMFAQ66" in p.upper() for p in paths))
                return
        self.skipTest("no canonical build-manifest.json in this tree")


class MediaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.f = Fixture.get()
        cls.a = cls.f["a"]
        cls.manifest = json.loads((cls.a / "cd-manifest.json").read_text())
        cls.boot = cls.a / "ciukios-setup-boot.img"
        cls.iso = cls.a / "ciukios-setup.iso"

    def test_shared_component_storage_and_rejection(self):
        rows = self.manifest['shared_boot_extents']
        boot_content = {(r['size'], r['sha256']) for r in self.manifest['boot_image']['files'] if r['size']}
        self.assertEqual({r['path'] for r in rows},
                         {r['path'] for r in self.manifest['iso_tree'] if (r['size'], r['sha256']) in boot_content})
        self.assertTrue({p.casefold() for p in _components.SHARED_BOOT_PATHS}.issubset(
                        {r['boot_path'].casefold() for r in rows}))
        self.assertIn('COMPONEN/SETUP.LST', {r['path'] for r in rows})
        self.assertTrue(any(r['path'].startswith('LICENSES/') for r in rows))
        with self.iso.open('rb') as stream:
            root = cd.read_block(stream, 16)[156:190]
            files = {}
            cd.iso_tree(stream, cd.both32(root, 2, 'extent'), cd.both32(root, 10, 'size'), '', files, [])
            cd.check_shared_extents(stream, files, rows)
            for row in rows:
                payload = PAYLOAD[row['boot_path']]
                self.assertEqual(files[row['path']],
                                 (files[cd.BOOT_IMAGE][0] + row['boot_offset']//2048, len(payload)))
                self.assertEqual(self.read(self.iso, files[row['path']][0]*2048, len(payload)), payload)
                self.assertEqual(self.read(self.boot, row['boot_offset'], len(payload)), payload)
                # Same bytes at any other LBA must still fail the storage contract.
                wrong = dict(files); wrong[row['path']] = (files[row['path']][0]+1, len(payload))
                with self.assertRaisesRegex(ValueError, 'pointer'):
                    cd.check_shared_extents(stream, wrong, [row])
            for field, value, error in (('boot_offset', 1, 'alignment'),
                                        ('boot_offset', self.boot.stat().st_size, 'outside'),
                                        ('sha256', '0'*64, 'SHA-256')):
                bad = dict(rows[0], **{field: value})
                with self.assertRaisesRegex(ValueError, error):
                    cd.check_shared_extents(stream, files, [bad])
        with self.assertRaisesRegex(ValueError, 'not an empty file'):
            cd.patch_shared_extents(self.iso, rows)

        row = next(r for r in rows if r['boot_path'].casefold() == '/system/dos/unified.img')
        logical = row['boot_path']
        sources = {logical: self.f['image'].parent.parent/'payload'/logical.lstrip('/')}
        shared = {row['path']: logical}
        # Allocation failures are fatal, with no fallback duplicate hidden in the ISO.
        clusters = -(-row['size']//4096)
        for listing, error in ((f'::{logical} <3-4> <6-7>\n', 'contiguous'),
                               (f'::{logical} <3>\n', 'bounds/length'),
                               (f'::{logical} <999999-1000001>\n', 'bounds/length'),
                               (f'::{logical} <3-{2+clusters}>\n', 'SHA-256')):
            with mock.patch.object(cd, 'run', return_value=SimpleNamespace(stdout=listing)):
                with self.assertRaisesRegex(ValueError, error):
                    cd.shared_boot_extents(self.boot, shared, sources, {}, EPOCH)
        facts = cd.boot_image_facts(self.boot)
        facts['data_start'] += 1
        with mock.patch.object(cd, 'boot_image_facts', return_value=facts):
            with self.assertRaisesRegex(ValueError, 'CD-aligned'):
                cd.shared_boot_extents(self.boot, shared, sources, {}, EPOCH)

    def test_projected_canonical_cd_fit(self):
        # Conservative bound from the lead's failed ISO: SF3 saving alone.
        # Leave the boot extent and source sizes unchanged here; removing the
        # installer and compressing sources can only improve that projection.
        self.assertTrue(set(_components.SHARED_BOOT_PATHS).issubset(
                        {r['boot_path'] for r in self.manifest['shared_boot_extents']}))
        inventory = json.loads((ROOT/'assets/audio/soundfonts/inventory.json').read_text())
        full = next(b for b in inventory['banks'] if b['file']=='FluidR3_GM.sf3')
        saved = (-(-148398306//cd.CD_BLOCK) - -(-full['bytes']//cd.CD_BLOCK))*cd.CD_BLOCK
        projected = 383366 * cd.CD_BLOCK - saved
        self.assertEqual(projected, 663701504)
        margin = cd.CD_LIMIT_SECTORS * cd.CD_BLOCK - projected
        self.assertGreater(margin - 2*1024*1024, 68*1024*1024)
        self.assertEqual(self.manifest['boot_image']['plan']['runtime_reserve_clusters'], 0)
        print(f'[cd-test] projected canonical bytes={projected} margin={margin}; not a completed canonical ISO')

    def test_no_account_state_on_setup_media(self):
        """sec-user-02 (contract 5.2): the ready seed/state stay off the CD; the
        sample answer file carries no password key."""
        files = [r["path"] for r in self.manifest["boot_image"]["files"]]
        self.assertFalse([p for p in files if p.casefold().startswith("/system/security/")])
        self.assertIn("/System/Services/accounts", files)
        listing = subprocess.run(["mdir", "-a", "-b", "-s", "-i", f"{self.boot}@@{2048 * 512}", "::/System"],
                                 capture_output=True, text=True, env=env()).stdout.casefold()
        self.assertNotIn("provision.seed", listing)
        self.assertNotIn("bootstrap.state", listing)
        self.assertIn("Version=2", cd.ANSWER_SAMPLE)
        self.assertFalse(re.search(r"(?im)^\s*\w*password\s*=", cd.ANSWER_SAMPLE))

    def read(self, path, offset, size):
        with path.open("rb") as f:
            f.seek(offset)
            return f.read(size)

    def test_boot_image_mbr_loader_and_chs(self):
        mbr = self.read(self.boot, 0, 512)
        self.assertEqual(mbr[:440], self.f["mbr_code"][:440])           # mbr.asm build
        self.assertEqual(struct.unpack_from("<I", mbr, 440)[0], 0x4B554943)
        entry = mbr[446:462]
        sectors = self.boot.stat().st_size // 512
        self.assertEqual((entry[0], entry[4]), (0x80, 0x0C))
        self.assertEqual(struct.unpack_from("<II", entry, 8), (2048, sectors - 2048))
        self.assertEqual(entry[1:4], chs(2048))
        self.assertEqual(entry[5:8], chs(sectors - 1))
        self.assertEqual((entry[5], entry[6] & 63), (254, 63))              # SeaBIOS: 255 heads x 63 sectors
        cylinders = ((entry[6] << 2) & 0x300) + entry[7] + 1
        self.assertEqual(cylinders * 255 * 63, sectors)
        self.assertEqual(mbr[462:510], bytes(48))
        self.assertEqual(mbr[510:], b"\x55\xaa")
        loader = self.f["loader"]
        self.assertEqual(self.read(self.boot, 512, len(loader)), loader)
        self.assertEqual((self.a / "ciukldr.bin").read_bytes(), loader)
        self.assertEqual(self.read(self.f["image"], 512, len(loader)), loader)   # the disk image's loader
        gap = self.read(self.boot, 512 + len(loader), 2047 * 512 - len(loader))
        self.assertEqual(gap, bytes(len(gap)))
        self.assertEqual(sectors % 4, 0)

    def test_boot_image_bpb_matches_every_loader_pin(self):
        source = (ROOT / "src/boot/ciukldr/disk.inc").read_text()
        reserved = int(re.search(r"%define CIUKI_FAT_RESERVED_SECTORS (\d+)", source).group(1))
        body = source.split(".bpb:", 1)[1].split("call cluster_validate", 1)[0]
        pins = re.findall(r"cmp (byte|word) \[sector\+(\d+)\], (\w+)", body)
        # The FAT16-capable loader now range-checks cluster size and reserved
        # sectors. Keep every remaining literal pin covered explicitly.
        self.assertEqual({(width, int(offset)) for width, offset, _ in pins}, {
            ("word", 510), ("word", 11), ("byte", 16), ("word", 17),
            ("word", 40), ("word", 42), ("word", 48), ("word", 50),
        })
        bpb = self.read(self.boot, 2048 * 512, 512)
        for width, offset, value in pins:
            expected = reserved if value == "CIUKI_FAT_RESERVED_SECTORS" else int(value, 0)
            actual = bpb[int(offset)] if width == "byte" else struct.unpack_from("<H", bpb, int(offset))[0]
            self.assertEqual(actual, expected, f"disk.inc pin {width} [sector+{offset}]")
        spc = bpb[13]
        self.assertTrue(0 < spc <= 64 and spc & (spc - 1) == 0)
        actual_reserved = struct.unpack_from("<H", bpb, 14)[0]
        self.assertGreaterEqual(actual_reserved, 32)
        self.assertEqual((spc, actual_reserved), (8, reserved))  # canonical CD geometry
        self.assertEqual(struct.unpack_from("<H", bpb, 19)[0], 0)  # FAT32 uses TotSec32
        self.assertEqual(struct.unpack_from("<H", bpb, 22)[0], 0)  # FAT32 uses FATSz32
        total, fat = struct.unpack_from("<II", bpb, 32)
        mbr = self.read(self.boot, 0, 512)
        self.assertLessEqual(total, struct.unpack_from("<I", mbr, 458)[0])
        clusters = (total - actual_reserved - 2 * fat) // spc
        self.assertTrue(65525 <= clusters <= 0x0FFFFFF5 and fat * 128 >= clusters + 2)
        self.assertEqual(clusters, self.manifest["boot_image"]["clusters"])
        self.assertEqual(struct.unpack_from("<I", bpb, 44)[0], 2)
        descriptor = self.read(self.boot, (2048 + 8) * 512, 512)
        self.assertEqual(struct.unpack_from("<4sIII", descriptor), (b"CBB1", 1, 32, 128))
        self.assertEqual(self.read(self.boot, (2048 + 32) * 512, 128 * 512), bytes(128 * 512))
        self.assertEqual(self.read(self.boot, (2048 + 6) * 512, 1024), self.read(self.boot, 2048 * 512, 1024))

    def test_boot_image_fsck_and_files(self):
        partition = WORK / "fsck.part"
        with self.boot.open("rb") as source, partition.open("wb") as dest:
            size = self.boot.stat().st_size - 2048 * 512
            dest.truncate(size)
            cd.copy_extents(source, 2048 * 512, dest, 0, size)
        try:
            result = subprocess.run(["fsck.fat", "-n", str(partition)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        finally:
            partition.unlink()
        volume = f"{self.boot}@@{2048 * 512}"
        cfg = run("mcopy", "-i", volume, "::/system/BOOT.CFG", "-", capture_output=True).stdout
        self.assertEqual(cfg, b"safe=0 serial=1 setup=1\n")
        release = json.loads(run("mcopy", "-i", volume, "::/system/RELEASE.JSON", "-", capture_output=True).stdout)
        disk = json.loads((self.f["image"].parent / "build-manifest.json").read_text())
        self.assertEqual(release["disk_image_sha256"], disk["image_sha256"])
        self.assertEqual(release["git_revision"], disk["git_revision"])
        self.assertEqual(release["version"], disk["version"])
        self.assertEqual(release["version_full"], disk["version_full"])
        self.assertEqual(self.manifest["build"]["version_full"], disk["version_full"])
        self.assertEqual(release["version_display"], disk["version_display"])
        self.assertEqual(release["boot_options"], cfg.decode())
        self.assertEqual(release["payload_files"], len(CD_PAYLOAD) + 2)       # + setup, RELEASE.JSON
        self.assertEqual(release["content_digest"], self.manifest["content_digest"])
        boot = self.manifest["boot_image"]
        self.assertEqual(boot["boot_cfg_template"].encode("ascii"), PAYLOAD["/system/BOOT.CFG"])
        self.assertEqual(boot["boot_cfg_sha256"], sha(PAYLOAD["/system/BOOT.CFG"]))
        self.assertIn("/Program Files/Common Files", [r["path"] for r in boot["directories"]])
        self.assertTrue(all(r["attributes"] & 16 for r in boot["directories"]))
        self.assertTrue(all(isinstance(r["attributes"], int) for r in boot["files"]))
        records = {r["path"]: r for r in boot["files"]}
        for path, data in CD_PAYLOAD.items():
            if path == "/system/BOOT.CFG":
                continue
            self.assertEqual(records[path]["sha256"], sha(data))
            self.assertEqual(run("mcopy", "-i", volume, "::" + path, "-", capture_output=True).stdout, data)
        self.assertEqual(records["/Programs/setup"]["sha256"], sha(self.f["setup"].read_bytes()))
        listing = run("mattrib", "-i", volume, "::/WINDOWS/FONTS/LiberationMono-Regular.ttf", capture_output=True, text=True).stdout
        self.assertIn("R", listing.split("::")[0])
        tree = run("mattrib", "-/", "-i", volume, "::/", capture_output=True, text=True).stdout
        for directory in ("::/Program Files/Common Files", "::/Documents/Desktop"):   # empty directories kept
            self.assertIn(directory, tree)

    def test_iso_descriptors_path_table_and_names(self):
        with self.iso.open("rb") as f:
            def block(n):
                f.seek(n * 2048)
                return f.read(2048)
            pvd = block(16)
            self.assertEqual(pvd[:7], b"\x01CD001\x01")
            self.assertEqual(pvd[40:72].rstrip(b" "), b"CIUKIOS_SETUP")
            space = struct.unpack_from("<I", pvd, 80)[0]
            self.assertEqual(space, struct.unpack_from(">I", pvd, 84)[0])
            self.assertEqual(space * 2048, self.iso.stat().st_size)
            self.assertEqual(struct.unpack_from("<H", pvd, 128)[0], 2048)
            types = []
            n = 16
            while True:
                d = block(n)
                types.append(d[0])
                if d[0] == 255:
                    break
                n += 1
            self.assertEqual(types, [1, 0, 255])                            # PVD, boot record, terminator; no Joliet SVD
            boot = block(17)
            self.assertEqual(boot[:7], b"\x00CD001\x01")
            self.assertEqual(boot[7:39], b"EL TORITO SPECIFICATION".ljust(32, b"\0"))
            catalog = struct.unpack_from("<I", boot, 0x47)[0]
            size = struct.unpack_from("<I", pvd, 132)[0]
            table = block(struct.unpack_from("<I", pvd, 140)[0])[:size]
            names, at = [], 0
            while at < size:
                length = table[at]
                names.append(table[at + 8:at + 8 + length])
                at += 8 + length + (length & 1)
            self.assertEqual(names, [b"\0", b"COMPONEN", b"LICENSES", b"SOURCES"])
            root = pvd[156:190]
            files = {}
            def walk(extent, length, prefix):
                data = b"".join(block(extent + i) for i in range(-(-length // 2048)))[:length]
                i = 0
                while i < length:
                    rl = data[i]
                    if not rl:
                        i = (i // 2048 + 1) * 2048
                        continue
                    rec = data[i:i + rl]
                    name = rec[33:33 + rec[32]]
                    i += rl
                    if name in (b"\0", b"\1"):
                        continue
                    self.assertEqual(rl, (33 + rec[32] + 1) & ~1, "no Rock Ridge system use area")
                    text = name.decode()
                    if rec[25] & 2:
                        self.assertRegex(text, r"^[A-Z0-9_]{1,8}$")
                        walk(struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0], prefix + text + "/")
                    else:
                        self.assertRegex(text, r"^[A-Z0-9_]{1,8}\.[A-Z0-9_]{0,3};1$")
                        files[prefix + text[:-2]] = (struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0])
            walk(struct.unpack_from("<I", root, 2)[0], struct.unpack_from("<I", root, 10)[0], "")
            cat = block(catalog)
            v, e = cat[:32], cat[32:64]
            self.assertEqual((v[0], v[1], v[2:4], v[30:32]), (1, 0, b"\0\0", b"\x55\xaa"))
            self.assertEqual(sum(struct.unpack("<16H", v)) & 0xFFFF, 0)       # checksum recomputed
            self.assertEqual((e[0], e[1]), (0x88, 4))
            self.assertEqual(struct.unpack_from("<H", e, 2)[0], 0)
            self.assertEqual((e[4], e[5]), (0x0C, 0))
            self.assertEqual(struct.unpack_from("<H", e, 6)[0], 1)
            rba = struct.unpack_from("<I", e, 8)[0]
            self.assertEqual(e[12:], bytes(20))
            self.assertEqual(files["BOOT.CAT"][0], catalog)
            extent, length = files["CIUKBOOT.IMG"]
            self.assertEqual(extent, rba)
            self.assertEqual(length, self.boot.stat().st_size)
            f.seek(extent * 2048)
            self.assertEqual(sha(f.read(length)), sha(self.boot.read_bytes()))
        self.assertEqual(self.manifest["iso"]["catalog"]["validation_entry_hex"], v.hex())
        self.assertEqual(self.manifest["iso"]["catalog"]["initial_entry_hex"], e.hex())
        expected = {"BOOT.CAT", "CDMANIFE.JSN", "CIUKBOOT.IMG", "SETUPINF.TXT", "LICENSES/INDEX.TXT", "LICENSES/SOURCES.TXT",
                    "SOURCES/CIUKIOS.TXZ", "SOURCES/WINE100.TXZ", "SOURCES/NETSURF.TGZ"}
        self.assertTrue(expected <= set(files), sorted(set(files)))
        self.assertEqual(set(files), {r["path"] for r in self.manifest["iso_tree"]})

    def test_iso_independent_extraction_matches_manifest(self):
        out = WORK / "extract"
        shutil.rmtree(out, ignore_errors=True)
        out.mkdir()
        try:
            run("xorriso", "-osirrox", "on", "-indev", self.iso, "-extract", "/", out, capture_output=True)
            found = {p.relative_to(out).as_posix(): p for p in out.rglob("*") if p.is_file()}
            records = {r["path"]: r for r in self.manifest["iso_tree"]}
            self.assertEqual(set(found), set(records))
            for path, record in records.items():
                data = found[path].read_bytes()
                self.assertEqual((len(data), sha(data)), (record["size"], record["sha256"]), path)
            sources = (out / "LICENSES/SOURCES.TXT").read_text()
            self.assertIn("section 3(a)", sources)
            for name, record in self.manifest["archives"].items():
                self.assertIn(f"\\SOURCES\\{name}  SHA-256 {record['sha256']}", sources)
            index = (out / "LICENSES/INDEX.TXT").read_text()
            self.assertIn("payload:/system/licenses/wolf3d-shareware-VENDOR.DOC", index)
            self.assertIn("repo:LICENSE", index)
            with __import__("tarfile").open(out / "SOURCES/CIUKIOS.TXZ", "r:xz") as archive:
                self.assertEqual(sorted(archive.getnames()), ["ciukios/LICENSE", "ciukios/Makefile", "ciukios/VERSION"])
                self.assertEqual(archive.extractfile("ciukios/Makefile").read(), (ROOT / "Makefile").read_bytes())
            sample = (out / "SETUPINF.TXT").read_text()
            self.assertIn("[Setup]\nVersion=2\n", sample)   # sec-user-02: schema 2, no password keys
            copy_ = json.loads((out / "CDMANIFE.JSN").read_text())
            self.assertEqual(copy_["boot_image"]["sha256"], self.manifest["boot_image"]["sha256"])
            self.assertNotIn("iso", copy_)
        finally:
            for p in [out, *out.rglob("*")]:
                if p.is_dir():
                    p.chmod(0o700)
            shutil.rmtree(out)

    def test_two_builds_are_byte_identical(self):
        b = self.f["b"]
        for name in ("ciukios-setup.iso", "ciukios-setup-boot.img", "cd-manifest.json"):
            self.assertEqual(sha((self.a / name).read_bytes()), sha((b / name).read_bytes()), name)

    def test_manifest_and_size_figures(self):
        iso = self.manifest["iso"]
        self.assertEqual(iso["sha256"], sha(self.iso.read_bytes()))
        self.assertEqual(iso["sectors"], -(-self.iso.stat().st_size // 2048))
        self.assertEqual(iso["limit_sectors"], 360000)
        self.assertEqual(iso["headroom_sectors"], 360000 - iso["sectors"])
        self.assertEqual(self.manifest["boot_image"]["sha256"], sha(self.boot.read_bytes()))
        self.assertGreaterEqual(self.manifest['boot_image']['clusters'],
                                self.manifest['boot_image']['plan']['planned_clusters'])
        self.assertTrue(self.manifest["boot_image"]["files"])
        self.assertIn("system", self.manifest["components"]["present"])
        # Keep the exact field evidence after the large fixtures are deleted.
        catalog = iso["catalog"]
        print(f"[cd-test] catalog block={catalog['block']} validation={catalog['validation_entry_hex']} "
              f"initial={catalog['initial_entry_hex']}")
        boot = self.manifest["boot_image"]
        print("[cd-test] boot " + json.dumps({k: boot[k] for k in (
            "image_sectors", "partition_sectors", "clusters", "end_chs", "bpb")}, sort_keys=True))

    def test_oversize_iso_fails_on_the_completed_iso(self):
        limit = self.manifest["iso"]["sectors"] - 1
        target = WORK / "oversize"
        with self.assertRaisesRegex(ValueError, rf"over the {limit}-sector CD-R limit"):
            build_fixture(self.f["image"], target, self.f["setup"], config_path=self.f["config_path"],
                     limit_sectors=limit, allow_source_mismatch=True)
        self.assertFalse((target / "ciukios-setup.iso").exists())
        shutil.rmtree(target, ignore_errors=True)


class KernelModelTests(unittest.TestCase):
    def test_cdview_identification_and_setup_storage(self):
        f = Fixture.get()
        disks = WORK / "disks"
        shutil.rmtree(disks, ignore_errors=True)
        disks.mkdir()
        blank, fat, ntfs = make_fixture_disks(disks)
        fs = ROOT / "src/kernel/fs"
        sources = [fs / n for n in ("fs_port.c", "blkreq.c", "cache.c", "partition.c", "path.c", "fat.c", "vfs.c", "fs_ro.c",
                                    "iso9660.c", "ntfs_fs.c", "ntfs_ro.c", "mount.c", "cdview.c", "native_namespace.c", "native_activation.c")]
        sources += [ROOT / "src/kernel/core/bootlog.c", ROOT / "src/kernel/core/blackbox.c", ROOT / "src/kernel/drivers/blkpart.c",
                    ROOT / "src/kernel/lib/sha256.c", ROOT / "src/kernel/lib/fmt.c", ROOT / "tests/host/fs/fake.c",
                    ROOT / "apps/setup/setup_info.c", ROOT / "tests/host/cd_media_test.c"]
        binary = WORK / "cd_media_test"
        subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                        "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-pthread", "-I", str(ROOT / "src/kernel/include"),
                        "-I", str(fs), *map(str, sources), "-o", str(binary)], check=True, cwd=ROOT)
        manifest = json.loads((f["a"] / "cd-manifest.json").read_text())
        disk = json.loads((f["image"].parent / "build-manifest.json").read_text())
        files = len(manifest["boot_image"]["files"])
        record = (f"[setup] media ok iso={manifest['content_digest']} image={disk['image_sha256']} "
                  f"payload={files} mode=placeholder")
        result = subprocess.run(["nice", "-n", "19", str(binary), str(f["a"] / "ciukios-setup.iso"), "safe=0 serial=1 setup=1\n",
                                 hex(IDENTITY_ADDRESS), IDENTITY, str(blank), str(fat), str(ntfs), record],
                                capture_output=True, text=True, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
        sys.stdout.write(result.stdout)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for disk_number in range(3):
            self.assertIn(f"[setup] writes disk={disk_number} count=0", result.stdout)
        self.assertIn(", 0 failures", result.stdout)

    def check_setup_namespace(self, iso, layout):
        binary = WORK / "setup_namespace_test"
        if not binary.exists():
            spec = module("setup_namespace_sources", ROOT / "tests/host/fs/storage_transitions.py")
            sources = [*spec.FS, *spec.EXTRA, "tests/host/security/subject_fixture.c",
                       "src/kernel/fs/cdview.c", "src/kernel/fs/native_namespace.c", "src/kernel/fs/native_activation.c",
                       "src/kernel/fs/network_provider.c",
                       "tests/host/setup/namespace_native.c", "tests/host/setup/namespace_test.c"]
            app = (ROOT / "apps/setup/app.c").read_text()
            (WORK / "setup_licences.inc").write_text(app[app.index("static int compare_names("):app.index("int st_text_load(")])
            subprocess.run(["nice", "-n", "19", "clang", *spec.COMMON, "-Wno-unused-function",
                            "-DUSE_FILE32API", "-idirafter", "sdk/sysroot-overlay/include",
                            "-Isdk/libsetup/include",
                            "-I", str(WORK),
                            "-Wl,--wrap=opendir,--wrap=readdir,--wrap=closedir,--wrap=open,--wrap=read,--wrap=close",
                            *sources, "-o", str(binary)], check=True, cwd=ROOT)
            symbols = subprocess.check_output(["nm", "-g", "--defined-only", str(binary)], text=True)
            names = [line.split()[-1] for line in symbols.splitlines() if line.split()]
            self.assertEqual(len(names), len(set(names)))
        result = subprocess.run([str(binary), str(iso), hex(IDENTITY_ADDRESS), IDENTITY, str(layout)],
                                cwd=ROOT, env=os.environ.copy(), capture_output=True, text=True)
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS Setup native namespace", result.stdout)

    def test_setup_native_namespace(self):
        self.check_setup_namespace(Fixture.get()["a"] / "ciukios-setup.iso", 0)

    def test_native_cd_placement_and_raw_boot_verification(self):
        f = Fixture.get()
        work = WORK/'native-input'; work.mkdir(exist_ok=True)
        image, _, _ = make_disk_image(work,native=True)
        target = WORK/'native-cd'
        manifest = build_fixture(image,target,f['setup'],config_path=f['config_path'],allow_source_mismatch=True)
        self.assertEqual(manifest['boot_image']['image_layout'],1)
        self.check_setup_namespace(target/'ciukios-setup.iso', 1)
        volume = f"{target/'ciukios-setup-boot.img'}@@{2048*512}"
        records = manifest['boot_image']['files']
        by_path = {r['path']:r for r in records}
        self.assertGreater(len(manifest['shared_boot_extents']), 1)
        for row in manifest['shared_boot_extents']:
            self.assertEqual(row['physical_path'], by_path[row['boot_path']]['physical_path'])
        self.assertEqual(by_path['/Programs/setup']['physical_path'],'/CiukiOS/System/Applications/setup')
        self.assertEqual(by_path['/System/Services/accounts']['physical_path'],'/CiukiOS/System/Services/accounts')
        for r in manifest['iso_tree']:
            if r['path'].startswith('SOURCES/'):
                self.assertEqual(r['physical_path'],'/CiukiOS/System/Sources/'+r['path'][8:])
        for r in records:
            data=run('mcopy','-i',volume,'::'+r.get('physical_path',r['path']),'-',capture_output=True).stdout
            self.assertEqual(sha(data),r['sha256'],r['path'])
        listing=run('mdir','-a','-b','-s','-i',volume,'::/',capture_output=True,text=True).stdout.casefold()
        self.assertNotIn('::/windows/',listing)
        self.assertNotIn('::/documents/',listing)
        self.assertNotIn('provision.seed',listing)
        self.assertNotIn('bootstrap.state',listing)
        marker=run('mcopy','-i',volume,'::/System/Update/NATIVE.LAY','-',capture_output=True).stdout
        self.assertIn(b'view\t/Programs/setup\t/CiukiOS/System/Applications/setup\n',marker)
        attrs=run('mattrib','-i',volume,'::/System',capture_output=True,text=True).stdout.split('::')[0]
        self.assertIn('H',attrs); self.assertIn('S',attrs)
        # The existing production cdview verifier reads the pinned anchor
        # directly; reuse its full media/storage model on the native CD.
        binary=WORK/'cd_media_test'
        if not binary.exists():
            self.test_cdview_identification_and_setup_storage()
        disk=json.loads((image.parent/'build-manifest.json').read_text())
        record=(f"[setup] media ok iso={manifest['content_digest']} image={disk['image_sha256']} "
                f"payload={len(records)} mode=placeholder")
        result=subprocess.run(['nice','-n','19',str(binary),str(target/'ciukios-setup.iso'),
            'safe=0 serial=1 setup=1\n',hex(IDENTITY_ADDRESS),IDENTITY,
            *(str(WORK/'disks'/p) for p in ('blank.img','fat.img','ntfs.img')),record],
            capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn(', 0 failures',result.stdout)
        again=build_fixture(image,WORK/'native-cd-again',f['setup'],config_path=f['config_path'],allow_source_mismatch=True)
        self.assertEqual(again['boot_image']['sha256'],manifest['boot_image']['sha256'])
        self.assertEqual(again['iso']['sha256'],manifest['iso']['sha256'])


class SuiteDefinitionTests(unittest.TestCase):
    def test_f9_cd_smoke_case_definitions(self):
        suite = json.loads((ROOT / "tests/suites/f9-cd-smoke.json").read_text())
        self.assertEqual(suite["image"], "setup-cd")
        cases = {c["id"]: c for c in suite["cases"]}
        for profile in ("qemu-t23", "qemu-desktop-1998", "qemu-desktop-2002"):
            case = cases[f"setup-cd-{profile}"]
            self.assertEqual((case["profile"], case["boot"]), (profile, "cdrom"))
            self.assertEqual([d["fixture"] for d in case["disks"]], ["blank", "occupied-fat"])
            serial = " ".join(case["expected"]["serial_contains"])
            for text in ("[storage] setup_mode=1 writable=0", "[setup] media ok iso=", "[setup] writes disk=0 count=0",
                         "[setup] writes disk=1 count=0", "L:"):
                self.assertIn(text, serial)
        real_suite = json.loads((ROOT / "tests/suites/f9-setup-real.json").read_text())
        self.assertEqual(suite["real_setup_suite"],"f9-setup-real")
        real = real_suite["cases"][0]
        self.assertIsNone(real["test_request"])
        self.assertEqual(real["boot_menu"]["key"], "N")
        self.assertEqual(real["blank_disk_bytes"],4096*1024**2)
        self.assertIn("[setup] mode=interactive answers=none hardware=supported", real["expected"]["serial_contains"])
        self.assertIn("[setup] status=stopped", real["expected"]["serial_absent"])
        self.assertIn("mode=placeholder", real["expected"]["serial_absent"])
        self.assertEqual(real["expected"]["screen"]["reference"],"tests/suites/fixtures/setup-welcome.json")
        refused = cases["setup-cd-memory-64"]
        self.assertEqual(refused["ram_mib"], 64)
        self.assertIn("[setup] refused reason=memory usable_kib=", " ".join(refused["expected"]["serial_contains"]))
        self.assertIn("[setup] media ok", " ".join(refused["expected"]["serial_absent"]))


def tearDownModule():
    # The fixture media are large; keep them only on request (diagnosis).
    if Fixture.built and not os.environ.get("CIUKI_KEEP_CD_FIXTURES"):
        shutil.rmtree(WORK, ignore_errors=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)

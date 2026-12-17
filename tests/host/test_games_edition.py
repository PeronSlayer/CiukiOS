"""Pinned one-title Games build/readback and canonical-input immutability."""
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import build_games_edition as edition
import native_layout_views
from games_edition_fixture import installed_fixture, native_base_fixture


def run(*args):
    result = subprocess.run([str(a) for a in args], capture_output=True)
    if result.returncode:
        raise AssertionError(f"{args}: {result.stderr.decode(errors='replace')}")
    return result


class ShortcutTests(unittest.TestCase):
    def test_fullscreen_start_option(self):
        data=edition.shortcut({"name": "Fixture", "target": "FIX0", "executable": "GAME.EXE"})
        self.assertEqual(data[:8], b"CIUKLNK3")
        fields=struct.unpack_from("<7Ii",data,8)
        start=40
        strings=[]
        for size in fields[2:7]:
            strings.append(data[start:start+size].decode("utf-8")); start+=size
        self.assertEqual(strings[1],"/Programs/dosbox")
        self.assertEqual(strings[2], '\"--name=Fixture\" --screen=full \"C:\\GAME\\FIX0\\GAME.EXE\"')
        self.assertEqual(start,len(data))

    def test_fullscreen_shortcut_inventory_and_removal(self):
        parent=ROOT/"build/host"; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent,prefix="fullscreen-shortcut-") as tmp:
            native=Path(tmp)/"native"
            for name in ("Games","Programs","Windows/Start Menu/Programs/Games","System","system/settings"):
                (native/name).mkdir(parents=True,exist_ok=True)
            link=native/"Windows/Start Menu/Programs/Games/FIX0.lnk"
            link.write_bytes(edition.shortcut({"name":"Fixture","target":"FIX0","executable":"GAME.EXE"}))
            helper=Path(tmp)/"inventory-test"
            run("clang","-std=c17","-O1","-g","-Wall","-Wextra","-Werror","-D_POSIX_C_SOURCE=200809L",
                "-fsanitize=undefined","-fno-sanitize-recover=undefined","-include",ROOT/"tests/host/desktop/replay_base.h",
                "-I"+str(ROOT/"src/kernel/include"),ROOT/"apps/control/programs.c",ROOT/"apps/desktop/protocol.c",
                ROOT/"tests/host/desktop/games_edition_test.c","-o",helper)
            self.assertIn(b"PASS",run(helper,native).stdout)


class NoticeArchiveTests(unittest.TestCase):
    def setUp(self):
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        temporary = tempfile.TemporaryDirectory(dir=parent, prefix="notice-cache-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.titles, self.pins = installed_fixture(self.root)
        self.original = b"Original package distribution terms\n"
        self.archive = self.root / "build/downloads/dos-titles/fixture.zip"
        with zipfile.ZipFile(self.archive, "w") as stream:
            stream.writestr("LICENSE.TXT", self.original)
        pin = self.pins[0]
        pin.update(archive=self.archive.name, size=self.archive.stat().st_size,
                   sha256=edition.digest(self.archive))
        pin["licence"]["sha256"] = hashlib.sha256(self.original).hexdigest()
        self.write_pins()

    def write_pins(self):
        (self.root / edition.PINS).write_text(json.dumps({"schema_version": 1, "titles": self.pins}))

    def test_cache_only_notice_preflight_and_staging_agree(self):
        rows = edition.public_input_status(self.root, expected_count=1)
        self.assertEqual(rows[0]["missing_or_changed"], [])
        self.assertEqual(rows[0]["status"], "available")
        stage = self.root / "stage"
        self.assertFalse(stage.exists())
        sources, _, metadata = edition.payloads(stage, self.root, expected_count=1)
        notice = sources["/system/licenses/games/fixture0/LICENSE.TXT"]
        self.assertEqual(notice.read_bytes(), self.original)
        self.assertEqual(metadata["notices"][0]["sha256"], self.pins[0]["licence"]["sha256"])
        self.assertEqual(edition.digest(sources["/GAME/FIX0/LICENSE.TXT"]),
                         self.titles[0]["installed"]["files"][-1]["sha256"])

    def assert_notice_unavailable(self):
        rows = edition.public_input_status(self.root, expected_count=1)
        self.assertEqual(rows[0]["status"], "missing inputs")
        self.assertIn("original notice LICENSE.TXT; provide pinned fixture.zip", rows[0]["missing_or_changed"])
        read_json = lambda name: json.loads((self.root / name).read_text())
        row = edition.notice_pins(self.titles[0], self.pins[0], read_json)[0]
        with self.assertRaises(ValueError):
            edition.archive_notice(self.root, self.root / "stage", self.titles[0], self.pins[0], row, read_json)
        self.assertFalse((self.root / "stage").exists())

    def test_changed_cache_archive_refused(self):
        data = bytearray(self.archive.read_bytes())
        data[-1] ^= 1
        self.archive.write_bytes(data)
        self.assert_notice_unavailable()

    def test_cache_archive_size_pin_enforced(self):
        self.pins[0]["size"] += 1
        self.write_pins()
        self.assert_notice_unavailable()

    def test_cache_archive_symlink_refused(self):
        target = self.root / "fixture.zip"
        self.archive.rename(target)
        self.archive.symlink_to(target)
        self.assert_notice_unavailable()

    def test_linked_download_cache_refused(self):
        downloads = self.root / "build/downloads"
        target = self.root / "download-target"
        downloads.rename(target)
        downloads.symlink_to(target, target_is_directory=True)
        self.assert_notice_unavailable()

    def test_standalone_linked_notice_preflight_and_staging_agree(self):
        directory = self.root / "third_party/games/fixture0-shareware"
        directory.mkdir(parents=True)
        target = self.root / "original-notice.txt"
        target.write_bytes(self.original)
        (directory / "LICENSE.TXT").symlink_to(target)
        upstream = directory / "UPSTREAM.json"
        upstream.write_text(json.dumps({"sha256": self.pins[0]["sha256"], "license_files": [
            {"name": "LICENSE.TXT", "sha256": hashlib.sha256(self.original).hexdigest()}]}))
        self.pins[0]["provenance"] = upstream.relative_to(self.root).as_posix()
        self.write_pins()
        rows = edition.public_input_status(self.root, expected_count=1)
        self.assertEqual(rows[0]["status"], "missing inputs")
        with self.assertRaisesRegex(ValueError, "linked or escaped input"):
            edition.payloads(self.root / "stage", self.root, expected_count=1)


@unittest.skipUnless(all(shutil.which(t) for t in ("mkfs.fat", "mcopy", "mmd", "mdir", "fsck.fat", "mattrib")), "requires FAT tools")
class GamesEditionTests(unittest.TestCase):
    def setUp(self):
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        temporary = tempfile.TemporaryDirectory(dir=parent, prefix="games-edition-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.titles, self.pins = installed_fixture(self.root)

    def payloads(self):
        return edition.payloads(self.root / "stage", self.root, expected_count=1)

    def test_public_input_preflight_lists_all_missing_or_changed_paths(self):
        rows = edition.public_input_status(self.root, expected_count=1)
        self.assertEqual(rows[0]["status"], "available")
        tree = self.root / self.titles[0]["installed"]["directory"]
        missing = tree / self.titles[0]["installed"]["files"][0]["path"]
        changed = tree / self.titles[0]["installed"]["files"][1]["path"]
        missing.unlink()
        changed.write_bytes(b"changed fixture")
        rows = edition.public_input_status(self.root, expected_count=1)
        self.assertIn(missing.relative_to(self.root).as_posix(), rows[0]["missing_or_changed"])
        self.assertIn(changed.relative_to(self.root).as_posix(), rows[0]["missing_or_changed"])
        self.assertFalse((self.root / "stage").exists())

    def check_title(self, sanitizer):
        sources, _, metadata = self.payloads()
        image = self.root / "dos.img"
        with image.open("wb") as stream: stream.truncate(16 * 1024**2)
        run("mkfs.fat", "--invariant", "-F", "16", image)
        installed = {n: p for n, p in sources.items() if n.startswith("/GAME/")}
        edition.seed_dos(image, installed)
        for row in self.titles[0]["installed"]["files"]:
            data = run("mcopy", "-i", image, "::/GAME/FIX0/" + row["path"], "-").stdout
            self.assertEqual(hashlib.sha256(data).hexdigest(), row["sha256"])
        self.assertEqual(run("mcopy", "-i", image, "::/GAME/FIX0/SOUND.CFG", "-").stdout, b"port=220 irq=5\n")
        self.assertEqual(metadata["registrations"], [{"title": "fixture0", "kind": "DOSC", "location": "dosc:C:\\GAME\\FIX0"}])
        notice = sources["/system/licenses/games/fixture0/LICENSE.TXT"]
        self.assertEqual(edition.digest(notice), self.pins[0]["licence"]["sha256"])
        native = self.root / "native"
        for name in ("Games", "Programs", "Windows/Start Menu/Programs/Games", "System", "system/settings"):
            (native / name).mkdir(parents=True, exist_ok=True)
        shutil.copyfile(sources["/Windows/Start Menu/Programs/Games/FIX0.lnk"], native / "Windows/Start Menu/Programs/Games/FIX0.lnk")
        helper = self.root / "inventory-test"
        flags = ["-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                 "-include", ROOT / "tests/host/desktop/replay_base.h", "-fno-sanitize-recover=undefined",
                 "-I" + str(ROOT / "src/kernel/include"), ROOT / "apps/control/programs.c",
                 ROOT / "apps/desktop/protocol.c", ROOT / "tests/host/desktop/games_edition_test.c", "-o", helper]
        run("clang", "-fsanitize=" + sanitizer, *flags)
        result = run(helper, native)
        self.assertIn(b"PASS", result.stdout)

    def test_one_title_bytes_menu_notice_and_uninstall(self):
        self.check_title("undefined")

    def test_one_title_with_asan_and_lsan(self):
        self.check_title("address,undefined")

    def test_real_catalogue_and_original_notice_pins(self):
        read = lambda name: json.loads((ROOT / name).read_text())
        titles = edition.validate_catalogue(read(edition.CATALOG), read(edition.PINS))
        self.assertEqual(len(titles), 20)
        for title, pin in titles:
            with self.subTest(title=title["id"]):
                self.assertTrue(edition.notice_pins(title, pin, read))

    def test_missing_changed_extra_or_linked_pin_names_title(self):
        source = self.root / self.titles[0]["installed"]["directory"] / "SOUND.CFG"
        original = source.read_bytes()
        for case in ("missing", "changed", "extra", "symlink"):
            with self.subTest(case=case):
                source.write_bytes(original)
                extra = source.parent / "EXTRA.TXT"
                if case == "missing": source.unlink()
                elif case == "changed": source.write_bytes(b"wrong settings")
                elif case == "extra": extra.write_text("unlisted")
                else:
                    source.unlink(); source.symlink_to(source.parent / "GAME.EXE")
                with self.assertRaisesRegex(ValueError, "fixture0"):
                    self.payloads()
                if source.is_symlink(): source.unlink()
                extra.unlink(missing_ok=True)
        source.write_bytes(original)
        self.payloads()

    def test_missing_catalogue_pins_or_terms_refused(self):
        for field in ("files", "sha256", "terms_reviewed"):
            titles, pins = deepcopy(self.titles), deepcopy(self.pins)
            if field == "files": titles[0]["installed"]["files"] = []
            elif field == "sha256": pins[0]["sha256"] = None
            else: titles[0][field] = False
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "fixture0"):
                edition.validate_catalogue({"schema_version": 1, "titles": titles}, {"schema_version": 1, "titles": pins}, 1)

    def test_original_notice_from_pinned_archive_keeps_installed_copy(self):
        original = b"Original package distribution terms\n"
        folder = self.root / "third_party/games/fixture-package"; folder.mkdir(parents=True)
        archive = folder / "fixture.zip"
        with zipfile.ZipFile(archive, "w") as stream: stream.writestr("LICENSE.TXT", original)
        pin = self.pins[0]
        pin.update(package="fixture-package", archive=archive.name, size=archive.stat().st_size,
                   sha256=edition.digest(archive))
        pin["licence"]["sha256"] = hashlib.sha256(original).hexdigest()
        (self.root / edition.PINS).write_text(json.dumps({"schema_version": 1, "titles": self.pins}))
        sources, _, _ = self.payloads()
        self.assertEqual(sources["/system/licenses/games/fixture0/LICENSE.TXT"].read_bytes(), original)
        installed = sources["/GAME/FIX0/LICENSE.TXT"]
        self.assertEqual(edition.digest(installed), self.titles[0]["installed"]["files"][-1]["sha256"])
        archive.unlink()
        with self.assertRaisesRegex(ValueError, "fixture0"):
            self.payloads()

    def test_capacity_refusal_before_installation(self):
        image = self.root / "small.img"
        with image.open("wb") as stream: stream.truncate(16 * 1024**2)
        run("mkfs.fat", "--invariant", "-F", "16", image)
        source = self.root / "huge"
        with source.open("wb") as stream: stream.truncate(17 * 1024**2)
        before = edition.digest(image)
        with self.assertRaisesRegex(ValueError, "Insufficient DOS capacity"):
            edition.seed_dos(image, {"/GAME/FIX0/HUGE.DAT": source})
        self.assertEqual(edition.digest(image), before)

    def test_larger_c_preserves_boot_and_files_and_seeds_above_128_mib(self):
        image = self.root / "larger.img"
        with image.open("wb") as stream: stream.truncate(128 * 1024**2)
        run("mkfs.fat", "--invariant", "-F", "16", "-s", "8", "-g", "16/63", image)
        marker = self.root / "BASE.TXT"; marker.write_bytes(b"Base contents preserved\n")
        run("mcopy", "-i", image, marker, "::/BASE.TXT")
        with image.open("rb") as stream: before_boot = stream.read(512)
        geometry = edition.build_dos_image.resize_fat16(image, edition.GAMES_DOS_SECTORS)
        self.assertEqual(geometry["disk_sectors"], 524288)
        self.assertEqual(run("mcopy", "-i", image, "::/BASE.TXT", "-").stdout, marker.read_bytes())
        with image.open("rb") as stream: after_boot = stream.read(512)
        self.assertEqual(before_boot[62:], after_boot[62:])
        huge = self.root / "HUGE.DAT"
        with huge.open("wb") as stream: stream.truncate(129 * 1024**2)
        capacity = edition.seed_dos(image, {"/GAME/FIX0/HUGE.DAT": huge}, edition.SAVE_HEADROOM)
        self.assertGreater(capacity["required_bytes"], 128 * 1024**2)
        self.assertGreaterEqual(capacity["available_bytes_after"], edition.SAVE_HEADROOM)
        self.assertEqual(image.stat().st_size, 256 * 1024**2)
        before = edition.digest(image)
        with self.assertRaisesRegex(ValueError, "128–504"):
            edition.build_dos_image.resize_fat16(image, edition.build_dos_image.MAX_SECTORS + 1)
        self.assertEqual(edition.digest(image), before)

    def test_partition_chs_tracks_resized_lba_endpoints(self):
        volume = self.root / "base.part"
        with volume.open("wb") as stream:
            stream.truncate((262144 - 63) * 512)
        run("mkfs.fat", "--invariant", "-F", "16", "-s", "8", "-g", "16/63", "-h", "63", volume)
        marker = self.root / "BASE.TXT"; marker.write_bytes(b"Partition contents preserved\n")
        run("mcopy", "-i", volume, marker, "::/BASE.TXT")
        original = bytearray(512)
        original[:16] = b"MBR bootstrap!!!"
        original[446:462] = bytes((0x80, 1, 1, 0, 0x0e, 1, 0x41, 4)) + struct.pack("<II", 63, 262144 - 63)
        original[510:] = b"\x55\xaa"
        for sectors, endpoint in ((262144, (260, 1, 1)), (524288, (520, 2, 2)),
                                  (edition.build_dos_image.MAX_SECTORS, (1023, 15, 63))):
            with self.subTest(sectors=sectors):
                image = self.root / "partition.img"
                with image.open("wb") as dest, volume.open("rb") as source:
                    dest.write(original); dest.seek(63 * 512)
                    shutil.copyfileobj(source, dest)
                edition.build_dos_image.resize_fat16(image, sectors)
                with image.open("rb") as stream:
                    mbr = stream.read(512)
                def decode(at):
                    head, packed, cylinder = mbr[at:at + 3]
                    return cylinder | ((packed & 0xc0) << 2), head, packed & 0x3f
                self.assertEqual(decode(447), (0, 1, 1))
                self.assertEqual(decode(451), endpoint)
                cylinder, head, sector = decode(451)
                self.assertEqual((cylinder * 16 + head) * 63 + sector - 1, sectors - 1)
                self.assertEqual(struct.unpack_from("<II", mbr, 454), (63, sectors - 63))
                self.assertEqual(mbr[:447], original[:447])
                self.assertEqual(mbr[450], original[450])
                self.assertEqual(mbr[462:], original[462:])
                self.assertEqual(run("mcopy", "-i", str(image) + "@@32256", "::/BASE.TXT", "-").stdout,
                                 marker.read_bytes())
                if sectors == 262144:
                    self.assertEqual(mbr, original)
                image.unlink()

    def test_variant_fixture_preserves_canonical_bytes_and_manifest(self):
        self.check_variant_fixture()

    def test_native_variant_preserves_moved_readonly_files_and_logical_manifest(self):
        self.check_variant_fixture(native=True)

    def test_native_variant_uses_recorded_dos_image_and_sidecar_placement(self):
        self.check_variant_fixture(native=True, moved_dos=True)

    def test_native_variant_places_games_absent_from_base(self):
        self.check_variant_fixture(native=True, base_games=False)

    def check_variant_fixture(self, *, native=False, moved_dos=False, base_games=True):
        # Real builder with synthetic Base size, clean-Git oracle and title count.
        nested = self.root / "dos.img"
        with nested.open("wb") as stream: stream.truncate(16 * 1024**2)
        run("mkfs.fat", "--invariant", "-F", "16", "-g", "16/63", "-h", "63", nested)
        marker = self.root / "BASE.TXT"; marker.write_bytes(b"Original DOS payload\n")
        run("mcopy", "-i", nested, marker, "::/BASE.TXT")
        partitioned = self.root / "partitioned.img"
        with partitioned.open("wb") as stream, nested.open("rb") as source:
            mbr = bytearray(512); mbr[446] = 0x80; mbr[450] = 0x0e
            struct.pack_into("<II", mbr, 454, 63, nested.stat().st_size // 512)
            mbr[510:] = b"\x55\xaa"; stream.write(mbr); stream.seek(63 * 512)
            shutil.copyfileobj(source, stream)
        partitioned.replace(nested)
        volume = self.root / "outer.fat"
        with volume.open("wb") as stream: stream.truncate(320 * 1024**2)
        run("mkfs.fat", "--invariant", "-a", "-F", "32", "-s", "8", "-R", "160", volume)
        sidecar = self.root / "dos.sha"; sidecar.write_text(edition.digest(nested) + "\n")
        base_sources = {"/system/dos/UNIFIED.IMG": nested, "/system/dos/UNIFIED.SHA": sidecar,
                        "/system/dos/BASE.TXT": marker}
        layout = {}
        directories = {"/system", "/system/dos"}
        if native:
            directories, layout_marker, layout = native_base_fixture(
                self.root, base_sources, moved_dos=moved_dos, games=base_games)
        placed = layout.get("placement", {})
        for name in sorted(directories, key=lambda n: (n.count("/"), n)):
            run("mmd", "-i", volume, "::" + name)
        for name, source in base_sources.items():
            run("mcopy", "-i", volume, source, "::" + placed.get(name, name))
            if name not in ("/system/dos/UNIFIED.IMG", "/system/dos/UNIFIED.SHA"):
                run("mattrib", "-i", volume, "+r", "::" + placed.get(name, name))
        if native:
            native_marker = self.root / "NATIVE.LAY"; native_marker.write_bytes(layout_marker)
            run("mcopy", "-i", volume, native_marker, "::/System/Update/NATIVE.LAY")
        folder = self.root / "build/f0"; folder.mkdir(parents=True)
        base = folder / "ciukios.img"
        with base.open("wb") as stream, volume.open("rb") as source:
            mbr = bytearray(512); mbr[450] = 0x0c
            struct.pack_into("<II", mbr, 454, 2048, volume.stat().st_size // 512); mbr[510:] = b"\x55\xaa"
            stream.write(mbr); stream.seek(2048 * 512); shutil.copyfileobj(source, stream)
        payloads = [{"path": n, "size": p.stat().st_size, "sha256": edition.digest(p),
                     "attributes": 32 if n in ("/system/dos/UNIFIED.IMG", "/system/dos/UNIFIED.SHA") else 33}
                    for n, p in base_sources.items()]
        manifest = folder / "build-manifest.json"
        base_manifest = {"schema_version": 1, "git_revision": "a" * 40, "git_dirty": False,
                         "version": "1.0.0-beta.1", "image_sha256": edition.digest(base), "payloads": payloads}
        if native:
            base_manifest["native_layout"] = layout
        manifest.write_text(json.dumps(base_manifest))
        before = {p: edition.digest(p) for p in (base, manifest)}
        games_placement = {
            "/Windows/Start Menu/Programs/Games/FIX0.lnk": "/CiukiOS/Shared/Start Menu/Programs/Games/FIX0.lnk",
            "/system/licenses/games/fixture0/LICENSE.TXT": "/CiukiOS/System/Licenses/games/fixture0/LICENSE.TXT",
        }
        if native and not base_games:
            for logical, physical in games_placement.items():
                self.assertNotIn(logical, base_sources)
                self.assertNotIn(logical, placed)
                for name in (logical, physical, str(Path(physical).parent)):
                    with self.subTest(absent_in_base=name):
                        self.assertNotEqual(subprocess.run(
                            ["mdir", "-i", edition.volume_name(base), "::" + name],
                            capture_output=True).returncode, 0)
        real_payloads = edition.payloads
        with patch.object(edition.build_image, "git_identity", return_value=("a" * 40, False)), \
             patch.object(edition.build_image, "IMAGE_BYTES", base.stat().st_size), \
             patch.object(edition, "payloads", side_effect=lambda stage, root: real_payloads(stage, root, expected_count=1)):
            output = edition.build(self.root)
        self.assertEqual({p: edition.digest(p) for p in before}, before)
        record = json.loads((output / "build-manifest.json").read_text())
        if native:
            placed = dict(placed, **games_placement)
            self.assertEqual(record["native_layout"]["placement"], placed)
        self.assertEqual(record["base_image_sha256"], before[base])
        self.assertNotEqual(record["image_sha256"], before[base])
        self.assertEqual(record["image_sha256"], edition.digest(output / "ciukios.img"))
        self.assertEqual(record["games_edition"]["geometry"]["disk_sectors"], 524288)
        self.assertEqual(record["games_edition"]["geometry"]["partition_start"], 63)
        attributes = run("mattrib", "-i", edition.volume_name(output / "ciukios.img"), "::/system/dos/BASE.TXT").stdout.decode()
        self.assertIn("R", attributes.split("::")[0])
        # A second canonical readback checks the published manifest, not just
        # the builder's internal staging records. Logical paths stay logical.
        edition.build_image.check_payloads(output / "ciukios.img",
            [dict(p, path=placed.get(p["path"], p["path"])) for p in record["payloads"]], set())
        paths = [p["path"] for p in record["payloads"]]
        self.assertEqual(len(paths), len(set(p.casefold() for p in paths)))
        for row in payloads:
            if row["path"] not in ("/system/dos/UNIFIED.IMG", "/system/dos/UNIFIED.SHA",
                                   "/Windows/Start Menu/Programs/Games/FIX0.lnk",
                                   "/system/licenses/games/fixture0/LICENSE.TXT"):
                self.assertIn(row, record["payloads"])
        volume_name = edition.volume_name(output / "ciukios.img")
        nested_bytes = run("mcopy", "-i", volume_name,
                           "::" + placed.get("/system/dos/UNIFIED.IMG", "/system/dos/UNIFIED.IMG"), "-").stdout
        self.assertEqual(run("mcopy", "-i", volume_name,
                             "::" + placed.get("/system/dos/UNIFIED.SHA", "/system/dos/UNIFIED.SHA"), "-").stdout,
                         (hashlib.sha256(nested_bytes).hexdigest() + "\n").encode())
        offset = edition.build_image.PART_LBA * 512
        with (output / "ciukios.img").open("rb") as stream:
            stream.seek(offset + 512); fsinfo = stream.read(512)
            stream.seek(offset + 7 * 512); self.assertEqual(stream.read(512), fsinfo)
        if native:
            for key, value in layout.items():
                if key not in ("placement", "files", "moved"):
                    self.assertEqual(record["native_layout"][key], value)
            self.assertEqual(record["native_layout"]["files"], len(record["payloads"]))
            self.assertEqual(record["native_layout"]["moved"], len(placed))
            self.assertFalse(any(p.startswith("/CiukiOS/") for p in paths))
            font = "/WINDOWS/FONTS/DejaVuSans.ttf"
            attributes = run("mattrib", "-i", volume_name, "::" + placed[font]).stdout.decode()
            self.assertIn("R", attributes.split("::")[0])
            for name in (font, "/Windows/Start Menu/Programs/Games/FIX0.lnk",
                         "/system/licenses/games/fixture0/LICENSE.TXT"):
                with self.subTest(absent_logical_path=name):
                    self.assertNotEqual(subprocess.run(["mdir", "-i", volume_name, "::" + name],
                                                      capture_output=True).returncode, 0)
            self.assertEqual(run("mcopy", "-i", volume_name, "::/System/Update/NATIVE.LAY", "-").stdout,
                             layout_marker)
            rows = native_layout_views.marker_views(layout_marker)
            for logical, physical in games_placement.items():
                self.assertIn(logical, paths)
                self.assertEqual(native_layout_views.resolve(rows, logical).casefold(), physical.casefold())
                data = run("mcopy", "-i", volume_name, "::" + physical, "-").stdout
                expected = next(p for p in record["payloads"] if p["path"] == logical)
                self.assertEqual(len(data), expected["size"])
                self.assertEqual(hashlib.sha256(data).hexdigest(), expected["sha256"])
            if not base_games:
                self.check_native_runtime(output / "ciukios.img", games_placement)
        self.assertGreaterEqual(record["games_edition"]["capacity"]["available_bytes_after"], edition.SAVE_HEADROOM)
        self.assertEqual(record["games_edition"]["outer_capacity"]["disk_bytes"], (output / "ciukios.img").stat().st_size)

    def check_native_runtime(self, image, placement):
        # Probe the unchanged Base marker and open the new files through the
        # production namespace/FAT/VFS, comparing with independent inputs.
        program = self.root / "games-native-test"
        kernel = [ROOT / "src/kernel/fs" / name for name in (
            "fs_port.c", "blkreq.c", "cache.c", "path.c", "fat.c", "vfs.c", "fs_ro.c", "iso9660.c",
            "native_namespace.c", "native_activation.c")]
        run("clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-pthread",
            "-I", ROOT / "src/kernel/include", "-I", ROOT / "src/kernel/fs", "-I", ROOT / "tests/host/fs",
            ROOT / "tests/host/fs/games_native_test.c", ROOT / "tests/host/fs/fake.c",
            ROOT / "src/kernel/lib/sha256.c", *kernel, "-o", program)
        shortcut = self.root / "expected.lnk"
        shortcut.write_bytes(edition.shortcut(self.titles[0]))
        notice = self.root / self.titles[0]["installed"]["directory"] / "LICENSE.TXT"
        args = []
        for logical, physical in placement.items():
            args += [logical, physical, shortcut if logical.endswith(".lnk") else notice]
        self.assertIn(b"PASS", run(program, image, *args).stdout)


if __name__ == "__main__":
    unittest.main()

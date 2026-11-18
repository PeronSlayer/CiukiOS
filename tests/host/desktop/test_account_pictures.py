"""fx-acctpics: the account picture catalogue and its helper.

- assets/account-pictures: 15 redistributable stock pictures (CC0 on
  Wikimedia Commons) with source, author, licence and download date in
  sources.json and README.md, and committed QOI conversions at 96, 64, 48
  and 32 px whose hashes match the manifest;
- libdeskui's helper (icons.c account_picture.inc, account_picture_test.c):
  the catalogue table, the deterministic default per uid, every size 8..128
  square and round, missing-picture fallbacks, the account service's path
  rule, and no picture at all when the catalogue is missing;
- one catalogue root for the account service (ACCT_KERNEL_PICTURES),
  libdeskui (DU_ACCOUNT_PICTURE_ROOT) and the image builder, in a folder
  every account may read (not the SECRET /System/Security);
- the image build installs every file with its notices, inside the System
  File Checker baseline and the update package's include set.
Host only; run with nice -n 19.
"""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
FOLDER = ROOT / "assets/account-pictures"
SIZES = (96, 64, 48, 32)


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def catalogue_ids():
    text = (ROOT / "apps/libdeskui/account_picture.inc").read_text()
    return re.findall(r'\{"([a-z-]+)\.qoi", NC_\("account picture", "[^"]+"\)\}', text)


class AccountPictureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = json.loads((FOLDER / "sources.json").read_text())
        cls.convert = load("acctpics_convert", FOLDER / "convert.py")

    def test_catalogue_manifest_and_files(self):
        ids = catalogue_ids()
        self.assertEqual(len(ids), 15)
        self.assertEqual([e["id"] for e in self.manifest["pictures"]], ids)
        readme = (FOLDER / "README.md").read_text()
        cc0 = (FOLDER / "CC0-1.0.txt").read_text()
        self.assertIn("CC0 1.0 Universal", cc0)
        names = set()
        for entry in self.manifest["pictures"]:
            pid = entry["id"]
            self.assertEqual(entry["license"], "CC0", pid)
            self.assertTrue(entry["page"].startswith("https://commons.wikimedia.org/wiki/File:"), pid)
            self.assertTrue(entry["original_url"].startswith("https://upload.wikimedia.org/"), pid)
            self.assertTrue(entry["source_url"].startswith(("https://upload.wikimedia.org/", "https://thumb.wikimedia.org/")), pid)
            self.assertIn(entry["source_kind"], ("original", "rendition"), pid)
            self.assertRegex(entry["downloaded"], r"^\d{4}-\d{2}-\d{2}$")
            self.assertRegex(entry["source_sha256"], r"^[0-9a-f]{64}$")
            self.assertTrue(entry["author"].strip() and entry["name_en"] and entry["name_it"], pid)
            for needle in (entry["page"], entry["author"], entry["name_en"], entry["name_it"]):
                self.assertIn(needle, readme, f"{pid}: README lacks {needle}")
            left, top, side = entry["crop"]
            self.assertTrue(left >= 0 and top >= 0 and side >= 96 and left + side <= entry["source_size"][0]
                            and top + side <= entry["source_size"][1], pid)
            expected = {f"{pid}.qoi", *(f"{pid}.{s}.qoi" for s in SIZES[1:])}
            self.assertEqual(set(entry["outputs"]), expected)
            for name, digest in entry["outputs"].items():
                data = (FOLDER / "catalogue" / name).read_bytes()
                self.assertEqual(hashlib.sha256(data).hexdigest(), digest, name)
                side_px, rgba = self.convert.qoi_decode(data)
                size = 96 if name == f"{pid}.qoi" else int(name.split(".")[1])
                self.assertEqual(side_px, size, name)
                self.assertEqual(data[12], 3, name)   # RGB, every pixel opaque
                self.assertTrue(all(rgba[i] == 255 for i in range(3, len(rgba), 4)), name)
                names.add(name)
        self.assertEqual(names, {p.name for p in (FOLDER / "catalogue").iterdir()}, "no stray catalogue files")
        total = sum((FOLDER / "catalogue" / n).stat().st_size for n in names)
        self.assertLess(total, 700 * 1024, "the catalogue stays small")
        print(f"PASS account picture catalogue: 15 CC0 pictures, 60 QOI files, {total} bytes, README and CC0 text")

    def test_qoi_codec_roundtrip(self):
        pixels = bytes((x * 7 + y * 3) % 256 for y in range(40) for x in range(40 * 3))
        data = self.convert.qoi_encode(pixels, 40)
        side, rgba = self.convert.qoi_decode(data)
        self.assertEqual(side, 40)
        self.assertEqual(bytes(b for i, b in enumerate(rgba) if i % 4 != 3), pixels)
        for bad in (data[:-1], b"qoif" + data[4:12] + b"\x05" + data[13:], data[:-8] + b"\x00" + data[-8:], data[:8] + (41).to_bytes(4, "big") + data[12:]):
            with self.assertRaises(ValueError):
                self.convert.qoi_decode(bad)

    def test_one_catalogue_root(self):
        kernel = re.search(r'#define ACCT_KERNEL_PICTURES "([^"]+)"', (ROOT / "apps/accounts/kernel_adapter.h").read_text()).group(1)
        toolkit = re.search(r'#define DU_ACCOUNT_PICTURE_ROOT "([^"]+)"', (ROOT / "apps/libdeskui/deskui.h").read_text()).group(1)
        image = load("acctpics_image", ROOT / "scripts/build_image.py")
        self.assertEqual(kernel, toolkit)
        self.assertEqual(image.ACCOUNT_PICTURES, toolkit)
        self.assertFalse(toolkit.lower().startswith("/system/security"), "SECRET: no account could read it")
        # The native layout's policy for the folder lets every account read it.
        policy = json.loads((ROOT / "config/native-layout-policy.json").read_text())["rules"]
        native = "/CiukiOS" + toolkit
        kind = max((r for r in policy if native.lower().startswith(r["path"].lower() + "/") or native.lower() == r["path"].lower()),
                   key=lambda r: len(r["path"]))["kind"]
        self.assertEqual(kind, "PROGRAM")
        kernel_policy = (ROOT / "src/kernel/fs/security_policy.c").read_text()
        self.assertIn('{"/System",POLICY_PROGRAM}', kernel_policy)
        self.assertNotRegex(kernel_policy, r'\{"/System/Assets[^"]*",POLICY_(SECRET|SEALED|DENY)\}')

    def test_image_installs_the_catalogue(self):
        image = load("acctpics_image_payloads", ROOT / "scripts/build_image.py")
        update = load("acctpics_update", ROOT / "scripts/make_update.py")
        sources, directories = image.account_picture_payloads()
        self.assertEqual(directories, {image.ACCOUNT_PICTURES})
        pictures = {k: v for k, v in sources.items() if k.startswith(image.ACCOUNT_PICTURES + "/")}
        self.assertEqual(len(pictures), 60)
        for destination, source in pictures.items():
            self.assertEqual(source, FOLDER / "catalogue" / destination.rsplit("/", 1)[1])
            folded = destination.lower()
            self.assertTrue(folded.startswith(image.SFC_INCLUDE), destination)   # System File Checker baseline
            self.assertTrue(folded.startswith(update.UPDATE_INCLUDE), destination)  # carried by the update package
            self.assertLessEqual(len(destination), update.PATH_MAX)
        self.assertEqual(sources["/system/licenses/account-pictures-NOTICE.md"], FOLDER / "README.md")
        self.assertEqual(sources["/system/licenses/account-pictures-CC0-1.0.txt"], FOLDER / "CC0-1.0.txt")
        # A changed file is refused before an image is written.
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="acctpics-image-", dir=parent) as temp:
            copy = Path(temp) / "account-pictures"
            shutil.copytree(FOLDER, copy)
            data = bytearray((copy / "catalogue/dog.48.qoi").read_bytes()); data[20] ^= 1
            (copy / "catalogue/dog.48.qoi").write_bytes(bytes(data))
            with self.assertRaisesRegex(ValueError, "account picture hash: dog.48.qoi"):
                image.account_picture_payloads(copy)
        # Harnesses that stub the generic sha256() helper keep a real check here.
        with patch.object(image, "sha256", lambda path: "fixture"):
            self.assertEqual(len(image.account_picture_payloads()[0]), 62)

    def test_helper(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="acctpics-", dir=parent) as temp:
            binary = Path(temp) / "account-picture-test"
            env = dict(os.environ, TMPDIR=temp)
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-D_POSIX_C_SOURCE=200809L", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-pthread", "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/accounts"),
                            "-I", str(ROOT / "src/kernel/include"), "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            *(str(ROOT / s) for s in ("tests/host/desktop/account_picture_test.c", "apps/libdeskui/icons.c",
                                                      "apps/accounts/codec.c", "apps/accounts/crypto.c", "src/kernel/lib/sha256.c")),
                            "-o", str(binary)], check=True, env=env)
            empty = Path(temp) / "empty"
            empty.mkdir()
            for args in ([str(FOLDER / "catalogue")], ["--every-size", str(FOLDER / "catalogue")], ["--missing", str(empty)]):
                result = subprocess.run([str(binary), *args], capture_output=True, text=True, env=env, timeout=120)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                print(result.stdout.strip())


if __name__ == "__main__":
    unittest.main()

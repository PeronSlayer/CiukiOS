"""fx-ota: update packages end to end on the host (docs/design/ciukios-update.md
sections 3 and 7): a throwaway ECDSA P-256 key pair, scripts/make_update.py
building a package from a small FAT image and two build manifests (base and
new), inspect's verification, and the kernel's own parser/verifier
(tests/host/update/update_test.c: fs/update_manifest.c, fs/update_sign.c on
BearSSL) checking the same package. No QEMU, no image build.
SPDX-License-Identifier: GPL-2.0-only"""
from pathlib import Path
import hashlib
import json
import os
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host"
MAKE = ROOT / "scripts/make_update.py"
sys.path.insert(0, str(ROOT / "scripts"))


def run(*cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=kw.pop("text", True), **kw)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


class Harness:
    """Shared build of the C test and a throwaway key pair."""
    def __init__(self):
        OUT.mkdir(parents=True, exist_ok=True)
        self.dir = Path(tempfile.mkdtemp(prefix="update-pkg-", dir=OUT))
        recipe = runpy.run_path(str(ROOT / "src/kernel/lib/bearssl/build.py"))
        self.binary = self.dir / "update_test"
        sources = [ROOT / "tests/host/update/update_test.c", ROOT / "src/kernel/fs/update_manifest.c",
                   ROOT / "src/kernel/fs/update_sign.c", ROOT / "src/kernel/lib/sha256.c", *recipe["sources"]()]
        run("clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
            "-fno-sanitize-recover=undefined", *recipe["flags"](), "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L",
            "-I", ROOT / "src/kernel/include", "-I", ROOT / "src/kernel/fs", *recipe["includes"](kernel=False),
            *sources, "-o", self.binary)
        self.key = self.dir / "test-private.pem"
        self.pub = self.dir / "test-public.pem"
        run("openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", self.key)
        run("openssl", "ec", "-in", self.key, "-pubout", "-out", self.pub)
        der = run("openssl", "ec", "-in", self.key, "-pubout", "-outform", "DER", text=False).stdout
        self.point = der[-65:].hex()

    def close(self):
        shutil.rmtree(self.dir, ignore_errors=True)


HARNESS = None


def setUpModule():
    global HARNESS
    HARNESS = Harness()


def tearDownModule():
    HARNESS.close()


@unittest.skipUnless(shutil.which("openssl") and shutil.which("mkfs.fat") and shutil.which("mcopy"), "needs openssl, dosfstools, mtools")
class UpdatePackageTests(unittest.TestCase):
    def manifest_for(self, files: dict, image_sha: str, version: str):
        payloads = [{"path": p, "sha256": sha256(d), "size": len(d), "attributes": 32} for p, d in sorted(files.items())]
        return {"schema_version": 1, "version": version, "version_full": version + " full", "image": "ciukios.img",
                "image_sha256": image_sha, "payloads": payloads}

    def system_files(self, kernel: bytes, tool: bytes | None, desktop: bytes):
        files = {"/System/VMM.ELF": kernel, "/Programs/desktop": desktop, "/System/fonts/UI.CFN": b"font-bytes" * 20,
                 "/Documents/readme.txt": b"user data, never in a package", "/System/Settings/performance.cfg": b"mutable"}
        if tool is not None:
            files["/WINDOWS/COMMAND/ciuki-update"] = tool
        # the identity files, as scripts/build_image.py stages them
        make = runpy.run_path(str(MAKE))
        records = {p: (sha256(d), len(d)) for p, d in files.items() if p.casefold().startswith(make["INCLUDE"])}
        sfc = make["sfc_list_text"](records).encode("ascii")
        files["/System/SFC.LST"] = sfc
        files["/System/BUILD.TXT"] = f"schema=1\nsource_commit=test\nkernel_elf_sha256={sha256(kernel)}\n".encode("ascii")
        return files

    def fat_image(self, path: Path, files: dict):
        with path.open("wb") as stream:
            stream.truncate(16 * 1024 * 1024)
        run("mkfs.fat", "-F", "16", "-s", "4", "-n", "CIUKITEST", path)
        made = set()
        for name, data in files.items():
            folder = name.rsplit("/", 1)[0]
            parts = folder.strip("/").split("/")
            for i in range(1, len(parts) + 1):
                sub = "/" + "/".join(parts[:i])
                if sub not in made and sub != "/":
                    run("mmd", "-i", path, "::" + sub)
                    made.add(sub)
            source = path.parent / ("payload-" + sha256(data)[:12])
            source.write_bytes(data)
            run("mcopy", "-o", "-i", path, source, "::" + name)

    def test_build_inspect_and_kernel_verify(self):
        h = HARNESS
        work = h.dir / "pkg"
        work.mkdir(exist_ok=True)
        old = self.system_files(b"K" * 5000, None, b"D" * 1200)
        new = self.system_files(b"N" * 6000, b"T" * 800, b"D" * 1200)   # kernel replaced, a tool added, desktop unchanged
        old["/Programs/oldtool"] = b"O" * 300                             # removed by the update
        old_files = {**old}
        make = runpy.run_path(str(MAKE))
        old_records = {p: (sha256(d), len(d)) for p, d in old_files.items() if p.casefold().startswith(make["INCLUDE"]) and p.casefold() not in ("/system/sfc.lst", "/system/build.txt")}
        old_files["/System/SFC.LST"] = make["sfc_list_text"](old_records).encode("ascii")
        base_manifest = work / "base-manifest.json"
        base_manifest.write_text(json.dumps(self.manifest_for(old_files, "ab" * 32, "1.0.0 test")))
        image_dir = work / "new"
        image_dir.mkdir(exist_ok=True)
        image = image_dir / "ciukios.img"
        self.fat_image(image, new)
        (image_dir / "build-manifest.json").write_text(json.dumps(self.manifest_for(new, "cd" * 32, "1.0.1 test")))
        out = work / "test.cup"
        result = run(sys.executable, "-I", MAKE, "build", "--base", base_manifest, "--image", image, "--out", out,
                     "--key", h.key, "--pub", h.pub)
        self.assertIn("files=", result.stdout)
        data = out.read_bytes()
        magic, m, s, p = struct.unpack_from("<4sIII", data)
        self.assertEqual(magic, b"CUP1")
        manifest = data[16:16 + m].decode("ascii")
        lines = manifest.splitlines()
        self.assertEqual(lines[0], "cup=1")
        self.assertIn("version=1.0.1 test full", lines)
        self.assertIn("base_image_sha256=" + "ab" * 32, lines)
        self.assertIn(f"base_identity={sha256(old_files['/System/SFC.LST'])}", lines)
        self.assertIn(f"target_identity={sha256(new['/System/SFC.LST'])}", lines)
        files = [l for l in lines if l.startswith("file ")]
        self.assertCountEqual([l.split()[1] for l in files], ["replace", "add", "remove", "replace", "replace"])
        paths = [l.split(" ", 4)[4] for l in files]
        self.assertEqual(paths[-2:], ["/System/BUILD.TXT", "/System/SFC.LST"], "the identity files switch last")
        self.assertIn("/System/VMM.ELF", paths)
        self.assertIn("/WINDOWS/COMMAND/ciuki-update", paths)
        self.assertIn("/Programs/oldtool", paths)
        self.assertNotIn("/Programs/desktop", paths, "unchanged files are not shipped")
        self.assertFalse(any("/Documents/" in p or "/System/Settings/" in p for p in paths), "only system files")
        self.assertEqual(p, 6000 + 800 + len(new["/System/BUILD.TXT"]) + len(new["/System/SFC.LST"]))
        # inspect verifies the signature with the public key and every payload hash
        inspect = run(sys.executable, "-I", MAKE, "inspect", out, "--pub", h.pub)
        self.assertIn("signature=valid", inspect.stdout)
        # the kernel's parser and BearSSL verifier accept the same bytes
        (work / "manifest.txt").write_bytes(data[16:16 + m])
        (work / "manifest.sig").write_bytes(data[16 + m:16 + m + s])
        check = run(h.binary, work / "manifest.txt", work / "manifest.sig", h.point, out)
        self.assertIn("update_test: 0 failures", check.stdout)
        self.assertIn("package: files=5", check.stdout)
        # a tampered payload byte fails inspect; a tampered manifest fails the signature
        broken = bytearray(data)
        broken[16 + m + s + 5] ^= 1
        (work / "broken.cup").write_bytes(broken)
        bad = subprocess.run([sys.executable, "-I", str(MAKE), "inspect", str(work / "broken.cup"), "--pub", str(h.pub)],
                             capture_output=True, text=True)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("PAYLOAD MISMATCH", bad.stdout)
        # the wrong key refuses the package
        wrong = subprocess.run([sys.executable, "-I", str(MAKE), "inspect", str(out), "--pub", str(ROOT / "config/update-public-key.pem")],
                               capture_output=True, text=True)
        self.assertIn("signature=INVALID", wrong.stdout)
        # same identity: nothing to update
        same = subprocess.run([sys.executable, "-I", str(MAKE), "build", "--base", str(image_dir / "build-manifest.json"), "--image", str(image),
                               "--out", str(work / "same.cup"), "--key", str(h.key), "--pub", str(h.pub)], capture_output=True, text=True)
        self.assertNotEqual(same.returncode, 0)
        self.assertIn("nothing to update", same.stderr)

    def test_public_key_header_matches_the_pem(self):
        """config/update-public-key.pem and ciuki/update_key.h are the same key."""
        der = run("openssl", "pkey", "-pubin", "-in", ROOT / "config/update-public-key.pem", "-outform", "DER", text=False).stdout
        point = der[-65:]
        header = (ROOT / "src/kernel/include/ciuki/update_key.h").read_text()
        body = header.split("{", 1)[1].split("}", 1)[0]
        values = bytes(int(x, 16) for x in body.replace("\n", " ").split(",") if x.strip())
        self.assertEqual(values, point)
        self.assertEqual(point[0], 4)
        # build_kernel.py compiles the verifier's BearSSL subset and includes its headers for update_sign.c
        build = (ROOT / "scripts/build_kernel.py").read_text()
        self.assertIn('lib/bearssl/build.py', build)
        self.assertIn('"update_sign.c"', build)

    def test_pure_checks_without_a_key(self):
        check = run(HARNESS.binary)
        self.assertIn("update_test: 0 failures", check.stdout)


if __name__ == "__main__":
    unittest.main()

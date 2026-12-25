"""fx-ota: update packages end to end on the host (docs/design/ciukios-update.md
sections 3 and 7): a throwaway ECDSA P-256 key pair, scripts/make_update.py
building a package from a small FAT image and two build manifests (base and
new), inspect's verification, and the kernel's own parser/verifier
(tests/host/update/update_test.c: fs/update_manifest.c, fs/update_sign.c on
BearSSL) checking the same package. No QEMU, no image build.
fx-delta-update: CDL1 patches (a UNIFIED.IMG-like FAT disk image whose
COMMAND.COM and CIUKISH.COM change, rebuilt through the kernel's decoder),
the kernel-capability gate, a wrong base caught by inspect, the budget-driven
split checked against the kernel's space model and replayed on a host model
of the file set, and --defer kept.
SPDX-License-Identifier: GPL-2.0-only"""
from pathlib import Path
import contextlib
import hashlib
import io
import json
import os
import runpy
import shutil
import struct
import subprocess
import sys
import random
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host"
MAKE = ROOT / "scripts/make_update.py"
sys.path.insert(0, str(ROOT / "scripts"))
import make_update as make


def run(*cmd, **kw):
    try:
        return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=kw.pop("text", True), **kw)
    except subprocess.CalledProcessError as error:
        print(error.stdout, error.stderr, file=sys.stderr)
        raise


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
                   ROOT / "src/kernel/fs/update_delta.c",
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
    def test_optional_soundfont_package_and_normal_update_preservation(self):
        self.optional_soundfont_case(False)

    def test_optional_soundfont_kernel_verification(self):
        self.optional_soundfont_case(True)

    def optional_soundfont_case(self,kernel):
        h=HARNESS;work=h.dir/('soundfont-kernel' if kernel else 'soundfont');work.mkdir()
        full='/System/SoundFonts/FluidR3_GM.sf2';reduced='/System/SoundFonts/FluidR3_Ciuki.sf2'
        old=self.system_set({full:b'full installed',reduced:b'reduced'},b'kernel '+make.STREAM_CAPABILITY)
        # Historical images included the full bank in their SFC baseline.
        old['/System/SFC.LST']+=f'{sha256(old[full])} {len(old[full])} {full}\n'.encode()
        image=work/'ciukios.img';self.fat_image(image,old)
        base=work/'base.json';base.write_text(json.dumps(self.manifest_for(old,'ab'*32,'old')))
        self.assertNotIn(full,make.base_files(base)[0])
        self.assertNotIn(full,make.base_files(image)[0])
        new=self.system_set({reduced:b'reduced'},b'updated kernel '+make.STREAM_CAPABILITY)
        image_dir=work/'new';image_dir.mkdir();new_image=image_dir/'ciukios.img';self.fat_image(new_image,new)
        (image_dir/'build-manifest.json').write_text(json.dumps(self.manifest_for(new,'cd'*32,'new')))
        normal=work/'normal.cup'
        make.build_package(new_image,base,normal,h.key,None,h.pub,delta='never')
        self.assertNotIn(full.encode(),make.parse_package(normal.read_bytes())[0])
        bank=work/'full.sf2';bank.write_bytes(b'full payload fixture'*256)
        optional_sources={full:bank}
        for name in ('LICENSE-FluidR3.txt','AUTHORS-FluidR3.txt'):
            notice=work/name;notice.write_text('Fixture '+name)
            optional_sources['/System/licenses/'+name]=notice
        optional=work/'optional.cup'
        with patch.object(make,'soundfont_sources',return_value=optional_sources):
            make.build_soundfont(base,optional,h.key,h.pub,free_bytes=16<<20,base_image_file=image)
            with self.assertRaisesRegex(SystemExit,'staging requires'):
                make.build_soundfont(base,work/'no-space.cup',h.key,h.pub,free_bytes=0,base_image_file=image)
        self.assertFalse((work/'no-space.cup').exists())
        text,sig,payload=make.parse_package(optional.read_bytes())
        expected_paths=sorted(optional_sources,key=str.casefold)
        self.assertEqual(payload,b''.join(optional_sources[p].read_bytes() for p in expected_paths))
        lines=text.decode().splitlines()
        self.assertIn('base_identity='+sha256(old['/System/SFC.LST']),lines)
        self.assertIn('target_identity='+sha256(old['/System/SFC.LST']),lines)
        self.assertEqual([l.split(' ',4)[4] for l in lines if l.startswith('file ')],expected_paths)
        manifest=work/'manifest.txt';signature=work/'manifest.sig';manifest.write_bytes(text);signature.write_bytes(sig)
        self.assertIn('signature=valid',run(sys.executable,'-I',MAKE,'inspect',optional,'--pub',h.pub).stdout)
        self.apply_model(dict(old),optional)
        with patch.object(make,'soundfont_sources',return_value=optional_sources), patch.object(make,'installed_package_limit',return_value=1024):
            with self.assertRaisesRegex(SystemExit,'requires a package-stream'):
                make.build_soundfont(base,work/'old-agent.cup',h.key,h.pub)
        self.assertFalse((work/'old-agent.cup').exists())
        if kernel:
            self.assertIn('update_test: 0 failures',run(h.binary,manifest,signature,h.point,optional).stdout)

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
        records = {p: (sha256(d), len(d)) for p, d in files.items() if p.casefold().startswith(make["UPDATE_INCLUDE"])}
        sfc = make["sfc_list_text"](records).encode("ascii")
        files["/System/SFC.LST"] = sfc
        files["/System/BUILD.TXT"] = f"schema=1\nsource_commit=test\nkernel_elf_sha256={sha256(kernel)}\n".encode("ascii")
        return files

    def fat_image(self, path: Path, files: dict, mib: int = 16):
        with path.open("wb") as stream:
            stream.truncate(mib * 1024 * 1024)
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
        old_records = {p: (sha256(d), len(d)) for p, d in old_files.items() if p.casefold().startswith(make["UPDATE_INCLUDE"]) and p.casefold() not in ("/system/sfc.lst", "/system/build.txt")}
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
        self.assertNotIn("capability=layout-migration=nlm1", lines)
        # fx-layout-exec: the same package with the layout migration capability: one signed
        # header line before the file lines, accepted by the same verifier.
        native = work / "native.cup"
        run(sys.executable, "-I", MAKE, "build", "--base", base_manifest, "--image", image, "--out", native,
            "--key", h.key, "--pub", h.pub, "--layout-migration")
        native_data = native.read_bytes()
        native_lines = native_data[16:16 + struct.unpack_from("<I", native_data, 4)[0]].decode("ascii").splitlines()
        self.assertIn("capability=layout-migration=nlm1", native_lines)
        first_file = next(i for i, line in enumerate(native_lines) if line.startswith("file "))
        self.assertLess(native_lines.index("capability=layout-migration=nlm1"), first_file)
        self.assertEqual([l for l in native_lines if not l.startswith(("created=", "capability="))],
                         [l for l in lines if not l.startswith("created=")])
        check = run(sys.executable, "-I", MAKE, "inspect", native, "--pub", h.pub)
        self.assertIn("signature=valid", check.stdout)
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

    # ---- fx-delta-update ----
    def records(self, files: dict) -> dict:
        make = runpy.run_path(str(MAKE))
        return {p: (sha256(d), len(d)) for p, d in files.items() if p.casefold().startswith(make["UPDATE_INCLUDE"])}

    def system_set(self, extra: dict, kernel: bytes) -> dict:
        """A system file set with its SFC.LST and BUILD.TXT, as build_image.py stages them."""
        make = runpy.run_path(str(MAKE))
        files = {"/System/VMM.ELF": kernel, "/Programs/desktop": b"D" * 1200, **extra}
        files["/System/SFC.LST"] = make["sfc_list_text"](self.records(files)).encode("ascii")
        files["/System/BUILD.TXT"] = f"schema=1\nkernel_elf_sha256={sha256(kernel)}\n".encode("ascii")
        return files

    def unified_pair(self, work: Path):
        """A UNIFIED.IMG-like FAT16 disk image and the same image with a new
        (Italian) COMMAND.COM and CIUKISH.COM written by mtools: the change
        moves clusters, FAT entries and directory entries, not only file bytes."""
        rng = random.Random(1110)
        inner = work / "inner"
        inner.mkdir(exist_ok=True)
        files = {"/COMMAND.COM": rng.randbytes(85480), "/CIUKISH.COM": rng.randbytes(384), "/KERNEL.SYS": rng.randbytes(71236),
                 "/DOOM/DOOM1.WAD": rng.randbytes(4 << 20), "/QUAKE/PAK0.PAK": rng.randbytes(6 << 20),
                 "/WOLF3D/WOLF3D.EXE": rng.randbytes(300000)}
        base = inner / "base.img"
        self.fat_image(base, files, mib=24)
        new = inner / "new.img"
        shutil.copyfile(base, new)
        italian = bytearray(files["/COMMAND.COM"])
        for _ in range(40):                     # translated messages, some longer
            at = rng.randrange(40000, len(italian) - 300)
            italian[at:at + 80] = rng.randbytes(80 + rng.randrange(0, 60))
        for _ in range(500):                    # relocated code
            italian[rng.randrange(0, 40000)] = rng.randrange(256)
        (inner / "COMMAND.COM").write_bytes(italian)
        (inner / "CIUKISH.COM").write_bytes(files["/CIUKISH.COM"] + b"Benvenuto in CiukiDOS\r\n$" * 12)
        run("mcopy", "-o", "-i", new, inner / "COMMAND.COM", "::/COMMAND.COM")
        run("mcopy", "-o", "-i", new, inner / "CIUKISH.COM", "::/CIUKISH.COM")
        return base.read_bytes(), new.read_bytes()

    def build(self, *args, check=True):
        h = HARNESS
        result = subprocess.run([sys.executable, "-I", str(MAKE), "build", *map(str, args), "--key", str(h.key), "--pub", str(h.pub)],
                                capture_output=True, text=True)
        if check and result.returncode:
            self.fail(f"make_update build failed: {result.stderr}")
        return result

    def test_legacy_package_carries_staged_shell_links(self):
        """One cup=1 package, accepted by the unchanged device parser."""
        h = HARNESS
        work = h.dir / "shell-links"
        work.mkdir()
        prefix = "/System/Assets/shell-links/"
        old = self.system_files(b"old kernel", None, b"desktop")
        new = self.system_files(b"new kernel", None, b"desktop")
        old[prefix + "public.lst"] = b"old catalogue"
        old[prefix + "public/" + "a" * 64 + ".lnk"] = b"retired object"
        new[prefix + "public.lst"] = b"new catalogue"
        new[prefix + "public/" + "b" * 64 + ".lnk"] = b"new object"
        new["/WINDOWS/Desktop/User.lnk"] = b"never an update target"
        make = runpy.run_path(str(MAKE))
        for files in (old, new):
            records = {p: (sha256(d), len(d)) for p, d in files.items() if p.casefold().startswith(make["UPDATE_INCLUDE"])}
            files["/System/SFC.LST"] = make["sfc_list_text"](records).encode("ascii")
        base = work / "base.json"
        base.write_text(json.dumps(self.manifest_for(old, "ab" * 32, "old")))
        image_dir = work / "new"
        image_dir.mkdir()
        image = image_dir / "ciukios.img"
        self.fat_image(image, new)
        (image_dir / "build-manifest.json").write_text(json.dumps(self.manifest_for(new, "cd" * 32, "new")))
        out = work / "single.cup"
        run(sys.executable, "-I", MAKE, "build", "--base", base, "--image", image, "--out", out,
            "--key", h.key, "--pub", h.pub)
        manifest, sig, _ = make["parse_package"](out.read_bytes())
        self.assertTrue(manifest.startswith(b"cup=1\n"))
        lines = manifest.decode("ascii").splitlines()
        self.assertTrue(any(l.startswith("file add ") and prefix in l for l in lines))
        self.assertTrue(any(l.startswith("file replace ") and l.endswith(prefix + "public.lst") for l in lines))
        self.assertTrue(any(l.startswith("file remove ") and prefix in l for l in lines))
        self.assertNotIn(b"/WINDOWS/Desktop", manifest)
        run(sys.executable, "-I", MAKE, "inspect", out, "--pub", h.pub)
        (work / "manifest.txt").write_bytes(manifest)
        (work / "manifest.sig").write_bytes(sig)
        verified = run(h.binary, work / "manifest.txt", work / "manifest.sig", h.point, out)
        self.assertIn("update_test: 0 failures", verified.stdout)

    def test_delta_unified_image(self):
        h = HARNESS
        work = h.dir / "delta"
        work.mkdir(exist_ok=True)
        old_unified, new_unified = self.unified_pair(work)
        self.assertEqual(len(old_unified), len(new_unified))
        make = runpy.run_path(str(MAKE))
        capable = b"\x7fELF" + b"K" * 4000 + make["CAPABILITY"] + b"K" * 1000
        old = self.system_set({"/System/DOS/UNIFIED.IMG": old_unified, "/System/DOS/UNIFIED.SHA": sha256(old_unified).encode()}, capable)
        new = self.system_set({"/System/DOS/UNIFIED.IMG": new_unified, "/System/DOS/UNIFIED.SHA": sha256(new_unified).encode(),
                               "/Programs/newtool": b"T" * 900}, capable + b"N" * 100)
        base_dir, new_dir = work / "base", work / "new"
        base_dir.mkdir(exist_ok=True)
        new_dir.mkdir(exist_ok=True)
        base_img, new_img = base_dir / "ciukios.img", new_dir / "ciukios.img"
        self.fat_image(base_img, old, mib=64)
        self.fat_image(new_img, new, mib=64)
        (new_dir / "build-manifest.json").write_text(json.dumps(self.manifest_for(new, "cd" * 32, "1.0.2 test")))
        out = work / "delta.cup"
        result = self.build("--base", base_img, "--image", new_img, "--out", out)
        self.assertIn("patches=1", result.stdout)
        retained_state = json.loads(out.with_suffix(".state.json").read_text())
        self.assertTrue(any("/BASES/" in r["path"] for r in retained_state["payloads"]))
        data = out.read_bytes()
        _, m, s, p = struct.unpack_from("<4sIII", data)
        lines = data[16:16 + m].decode("ascii").splitlines()
        self.assertEqual(lines[0], "cup=2")
        patch = [l for l in lines if l.startswith("file patch ")]
        self.assertEqual(len(patch), 1)
        _, _, size, digest, base_size, base_digest, delta_size, delta_digest, path = patch[0].split(" ", 8)
        self.assertEqual(path, "/System/DOS/UNIFIED.IMG")
        self.assertEqual((int(size), digest, int(base_size), base_digest), (len(new_unified), sha256(new_unified), len(old_unified), sha256(old_unified)))
        # the real change is ~5 KB of COMMAND.COM plus the directory and FAT sectors:
        # the package carries a few KB, not 24 MiB
        self.assertLess(int(delta_size), 64 * 1024)
        # Retention adds the old image; the replacement's patch stays small.
        self.assertLess(len(data)-len(old_unified), 256 * 1024)
        retained = f"/System/DOS/BASES/{sha256(old_unified)}.IMG"
        self.assertTrue(any(l.startswith(f"file add {len(old_unified)} ") and l.endswith(" " + retained) for l in lines))
        self.assertIn(f"raw-payload={len(old_unified)} bytes", result.stderr)
        self.assertIn("staging-required=", result.stderr)
        # the kernel's own decoder (fs/update_delta.c) rebuilds the image from the delta
        names = [l.split(" ")[1] for l in lines if l.startswith("file ")]
        offset = 16 + m + s
        for line in lines:
            if not line.startswith("file "):
                continue
            fields = line.split(" ")
            if fields[1] == "patch":
                break
            offset += 0 if fields[1] == "remove" else int(fields[2])
        delta = data[offset:offset + int(delta_size)]
        self.assertEqual(sha256(delta), delta_digest)
        (work / "unified.cdl").write_bytes(delta)
        (work / "unified-base.img").write_bytes(old_unified)
        applied = run(h.binary, "--delta", work / "unified-base.img", work / "unified.cdl", work / "unified-out.img")
        self.assertIn(f"result=0 bytes={len(new_unified)}", applied.stdout)
        self.assertIn(f"sha256={sha256(new_unified)}", applied.stdout)
        self.assertEqual((work / "unified-out.img").read_bytes(), new_unified)
        self.assertEqual(make["cdl_apply"](old_unified, delta), new_unified)
        # the kernel's parser and verifier accept the cup=2 package; inspect checks every patch's result
        (work / "manifest.txt").write_bytes(data[16:16 + m])
        (work / "manifest.sig").write_bytes(data[16 + m:16 + m + s])
        check = run(h.binary, work / "manifest.txt", work / "manifest.sig", h.point, out)
        self.assertIn("update_test: 0 failures", check.stdout)
        self.assertIn("cup=2 patches=1", check.stdout)
        inspect = run(sys.executable, "-I", MAKE, "inspect", out, "--pub", h.pub, "--base-image", base_img)
        self.assertIn("signature=valid", inspect.stdout)
        self.assertNotIn("MISMATCH", inspect.stdout)
        # a wrong base: inspect against the new image reports the patch (the kernel refuses it at staging, test_update_apply.c)
        wrong = subprocess.run([sys.executable, "-I", str(MAKE), "inspect", str(out), "--pub", str(h.pub), "--base-image", str(new_img)],
                               capture_output=True, text=True)
        self.assertNotEqual(wrong.returncode, 0)
        self.assertIn("PATCH MISMATCH", wrong.stdout)
        # deterministic: the same inputs give the same delta
        again = work / "again.cup"
        self.build("--base", base_img, "--image", new_img, "--out", again)
        adata = again.read_bytes()
        _, am, _, _ = struct.unpack_from("<4sIII", adata)
        self.assertEqual(adata[-p:], data[-p:])
        self.assertTrue(any(l.startswith("file patch ") for l in adata[16:16 + am].decode("ascii").splitlines()))
        # an installed kernel without the capability gets whole files (auto), or patches only when forced
        old_plain = self.system_set({"/System/DOS/UNIFIED.IMG": old_unified, "/System/DOS/UNIFIED.SHA": sha256(old_unified).encode()},
                                    b"\x7fELF" + b"K" * 5000)
        plain_img = work / "plain-base.img"
        self.fat_image(plain_img, old_plain, mib=64)
        plain = self.build("--base", plain_img, "--image", new_img, "--out", work / "plain.cup")
        self.assertIn("patches=0", plain.stdout)
        self.assertIn("predates `file patch`", plain.stderr)
        self.assertTrue(data[16:16 + m].startswith(b"cup=2\n"))
        # fx-dosrebase: the replaced UNIFIED.IMG is retained under /System/DOS/BASES,
        # so an old 32 MiB agent may receive the plan as numbered parts.
        parts = [work / "plain.cup"] if (work / "plain.cup").exists() else sorted(work.glob("plain-*of*.cup"))
        self.assertTrue(parts)
        plain_data = parts[0].read_bytes()
        self.assertTrue(plain_data[16:].startswith(b"cup=1\n"))
        self.assertGreater(sum(part.stat().st_size for part in parts), len(new_unified))
        forced = self.build("--base", plain_img, "--image", new_img, "--out", work / "forced.cup", "--delta", "always")
        self.assertIn("patches=1", forced.stdout)
        # a manifest base without bytes: whole files, said so
        (base_dir / "build-manifest.json").write_text(json.dumps(self.manifest_for(old, "ab" * 32, "1.0.1 test")))
        # fx-dosrebase: replacing UNIFIED.IMG retains the old base, whose bytes a
        # manifest-only base cannot supply: refused, naming --base-image.
        nobytes = self.build("--base", base_dir / "build-manifest.json", "--image", new_img, "--out", work / "nobytes.cup", check=False)
        self.assertNotEqual(nobytes.returncode, 0)
        self.assertIn("--base-image", nobytes.stdout + nobytes.stderr)
        withbytes = self.build("--base", base_dir / "build-manifest.json", "--base-image", base_img, "--image", new_img,
                               "--out", work / "withbytes.cup")
        self.assertIn("patches=1", withbytes.stdout)
        # the threshold: a delta must be smaller than that fraction of the file
        none = self.build("--base", base_img, "--image", new_img, "--out", work / "none.cup", "--delta-threshold", "0.0001")
        self.assertIn("patches=0", none.stdout)

    def apply_model(self, state: dict, package: Path):
        """The kernel's staging and apply on a host model of the file set
        (path -> bytes): every hash, the base of every patch, identities."""
        make = runpy.run_path(str(MAKE))
        data = package.read_bytes()
        _, m, s, p = struct.unpack_from("<4sIII", data)
        manifest = data[16:16 + m].decode("ascii").splitlines()
        header = dict(l.split("=", 1) for l in manifest if not l.startswith("file "))
        sfc = next(v for k, v in state.items() if k.casefold() == "/system/sfc.lst")
        self.assertEqual(header["base_identity"], sha256(sfc), f"{package.name} built for another installed version")
        at = 16 + m + s
        fold = {k.casefold(): k for k in state}
        for line in manifest:
            if not line.startswith("file "):
                continue
            fields = line.split(" ")
            action = fields[1]
            if action == "remove":
                path = line.split(" ", 4)[4]
                state.pop(fold.get(path.casefold(), path), None)
                continue
            if action == "patch":
                size, digest, base_size, base_digest, delta_size = int(fields[2]), fields[3], int(fields[4]), fields[5], int(fields[6])
                path = line.split(" ", 8)[8]
                current = state[fold[path.casefold()]]
                self.assertEqual((len(current), sha256(current)), (base_size, base_digest), f"wrong base for {path}")
                body = make["cdl_apply"](current, data[at:at + delta_size])
                at += delta_size
            else:
                size, digest = int(fields[2]), fields[3]
                path = line.split(" ", 4)[4]
                body = data[at:at + size]
                at += size
            self.assertEqual((len(body), sha256(body)), (size, digest), path)
            state.pop(fold.get(path.casefold(), path), None)
            state[path] = body
            fold = {k.casefold(): k for k in state}
        self.assertEqual(at, len(data))
        sfc = next(v for k, v in state.items() if k.casefold() == "/system/sfc.lst")
        self.assertEqual(sha256(sfc), header["target_identity"])
        return header, [l for l in manifest if l.startswith("file ")]

    def test_budget_split(self):
        for dirty in ("", "-dirty"):
            with self.subTest(dirty=dirty):
                self.budget_split("1.0.0-beta.1+build.0123456789ab.gabcdef012345" + dirty)

    def test_package_version_bounds(self):
        version_label = runpy.run_path(str(MAKE))["package_version"]
        version = "1.0.0-beta.1+build.0123456789ab.gabcdef012345"
        self.assertEqual(version_label(version), version)
        self.assertEqual(version_label("v1", 1, 2), "v1~1/2")
        self.assertEqual(version_label(version, 1, 2), "1.0.0-beta.1+b01234567.gabcdef01~1/2")
        self.assertEqual(version_label(version + "-dirty", 1, 12), "1.0.0-beta.1+b01234567.gabcdef01-dirty~1/12")
        self.assertEqual(version_label("x" * 47), "x" * 47)
        self.assertEqual(version_label(version + "-dirty"), "1.0.0-beta.1+b01234567.gabcdef01-dirty")
        self.assertLessEqual(len(version_label(version + "-dirty", 99, 100)), 47)
        for bad, part, total in (("x" * 48, 1, 1), ("x" * 47, 1, 2),
                                 ("x" * 30 + version, 1, 2), (version + " unknown", 1, 2), ("é", 1, 1)):
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                version_label(bad, part, total)

    def budget_split(self, version):
        h = HARNESS
        work = h.dir / ("split-dirty" if version.endswith("-dirty") else "split")
        work.mkdir(exist_ok=True)
        make = runpy.run_path(str(MAKE))
        rng = random.Random(1111)
        kernel = b"\x7fELF" + rng.randbytes(6000)
        old = self.system_set({"/System/DOS/UNIFIED.IMG": rng.randbytes(1500160), "/System/Wallpapers/a.bmp": rng.randbytes(1000000),
                               "/System/fonts/UI.CFN": b"font" * 100, "/Programs/oldtool": b"O" * 300}, kernel)
        new = self.system_set({"/System/DOS/UNIFIED.IMG": rng.randbytes(1500160), "/System/Wallpapers/a.bmp": rng.randbytes(1000000),
                               "/System/Wallpapers/b.bmp": rng.randbytes(1000000), "/System/fonts/UI.CFN": b"FONT" * 100,
                               "/Programs/newtool": b"T" * 800}, b"\x7fELF" + rng.randbytes(7000))
        base_img, new_img = work / "base.img", work / "new" / "ciukios.img"
        new_img.parent.mkdir(exist_ok=True)
        new["/System/BUILD.TXT"] += f"version_full={version}\n".encode("ascii")
        self.fat_image(base_img, old, mib=32)
        self.fat_image(new_img, new, mib=32)
        manifest = self.manifest_for(new, "cd" * 32, version)
        manifest["version_full"] = version
        (new_img.parent / "build-manifest.json").write_text(json.dumps(manifest))
        # The installed set deliberately contains more than the pristine
        # new image: it retains the base referenced by pre-update journals.
        retained = f"/System/DOS/BASES/{sha256(old['/System/DOS/UNIFIED.IMG'])}.IMG"
        new[retained] = old["/System/DOS/UNIFIED.IMG"]
        new["/System/SFC.LST"] = make["sfc_list_text"](self.records(new)).encode("ascii")
        budget = 13 * 1024 * 1024  # includes the retained 1.5 MB DOS base
        # too small for the code part: refused, nothing written
        small = self.build("--base", base_img, "--image", new_img, "--out", work / "small.cup", "--budget", 4 * 1024 * 1024, check=False)
        self.assertNotEqual(small.returncode, 0)
        self.assertIn("the code part of the update needs", small.stderr)
        # one package would need more than the budget (the old --defer case)
        whole = self.build("--base", base_img, "--image", new_img, "--out", work / "whole.cup", "--delta", "never")
        whole_pkg = work / "whole.cup"
        before = {p.casefold(): len(d) for p, d in old.items()}
        _, entries = self.apply_model(dict(old), whole_pkg)
        parsed = [(l.split(" ")[1], int(l.split(" ")[2]), l.split(" ")[3], l.split(" ", 4)[4]) for l in entries]
        need, _, _ = make["space_model"](parsed, before, whole_pkg.stat().st_size, 0, 4096, lambda e: 0 if e[0] == "remove" else e[1])
        self.assertGreater(need, budget)
        # Size alone also plans and signs a complete identity chain.
        max_part = 1700000
        sized = self.build("--base", base_img, "--image", new_img, "--out", work / "sized.cup",
                           "--max-part-bytes", max_part, "--delta", "never")
        size_parts = sorted(work.glob("sized-*of*.cup"))
        self.assertGreaterEqual(len(size_parts), 2, sized.stderr)
        size_state = dict(old)
        for part in size_parts:
            self.assertLessEqual(part.stat().st_size, max_part)
            self.apply_model(size_state, part)
            check = run(sys.executable, "-I", MAKE, "inspect", part, "--pub", h.pub)
            self.assertIn("signature=valid", check.stdout)
        self.assertEqual(size_state, new)
        # An indivisible data file is diagnosed before any part is written.
        tiny = self.build("--base", base_img, "--image", new_img, "--out", work / "tiny.cup",
                          "--max-part-bytes", 500000, "--delta", "never", check=False)
        self.assertNotEqual(tiny.returncode, 0)
        self.assertIn("cannot be fragmented", tiny.stderr)
        self.assertFalse(list(work.glob("tiny*")))
        # the automatic split
        result = self.build("--base", base_img, "--image", new_img, "--out", work / "upd.cup", "--budget", budget, "--delta", "never")
        parts = sorted(work.glob("upd-*of*.cup"))
        self.assertGreaterEqual(len(parts), 2, result.stderr)
        self.assertEqual(len(parts), int(parts[0].stem.rsplit("of", 1)[1]))
        rejected = self.build("--base", base_img, "--image", new_img, "--out", work / "invalid.cup",
                              "--budget", budget, "--delta", "never", "--version", "x" * 48, check=False)
        self.assertNotEqual(rejected.returncode, 0)
        self.assertIn("cannot fit", rejected.stderr)
        self.assertFalse(list(work.glob("invalid*")), "validate labels before writing any part")
        state = dict(old)
        free, rollback = budget, 0
        identities = []
        for k, part in enumerate(parts, 1):
            before = {p.casefold(): len(d) for p, d in state.items()}
            header, lines = self.apply_model(state, part)
            self.assertLessEqual(len(header["version"].encode("ascii")), 47)
            if k < len(parts):
                self.assertTrue(header["version"].endswith(f"~{k}/{len(parts)}"))
            else:
                self.assertEqual(header["version"], make["package_version"](version))
            self.assertIn(f"version_full={version}\n".encode("ascii"), state["/System/BUILD.TXT"])
            identities.append((header["base_identity"], header["target_identity"]))
            parsed = [(l.split(" ")[1], int(l.split(" ")[2]), l.split(" ")[3], l.split(" ", 4)[4]) for l in lines]
            need, copies, used = make["space_model"](parsed, before, part.stat().st_size, rollback, 4096,
                                                     lambda e: 0 if e[0] == "remove" else e[1])
            self.assertLessEqual(need, free, f"part {k} does not fit the free space the earlier parts leave")
            free -= used
            rollback = copies
            paths = [l.split(" ", 4)[4] for l in lines]
            self.assertEqual(paths[-1], "/System/SFC.LST", "the identity switches last in every part")
            if k == 1:
                for core in ("/System/VMM.ELF", "/Programs/newtool", "/Programs/oldtool", "/System/BUILD.TXT"):
                    self.assertIn(core, paths, "code, services and BUILD.TXT change together in the first part")
                self.assertIn("compact manifest version:", result.stderr)
            else:
                self.assertTrue(all(p.casefold().startswith(make["DEFERRABLE"]) or p == "/System/SFC.LST" for p in paths), paths)
            # the state file is the next part's --base
            state_file = part.with_suffix(".state.json")
            saved = json.loads(state_file.read_text())
            self.assertEqual(saved["version_full"], version)
            records = {r["path"]: (r["sha256"], r["size"]) for r in saved["payloads"]}
            self.assertEqual(records, {p: (sha256(d), len(d)) for p, d in state.items() if p.casefold().startswith(make["UPDATE_INCLUDE"])})
        for (_, target), (base, _) in zip(identities, identities[1:]):
            self.assertEqual(target, base, "each part is built for the identity the previous one installs")
        self.assertEqual(identities[-1][1], sha256(new["/System/SFC.LST"]))
        self.assertEqual({p: sha256(d) for p, d in state.items()}, {p: sha256(d) for p, d in new.items()},
                         "the parts together install the new image's file set")
        # one package when everything fits; --defer keeps working (the img34 hand split)
        roomy = self.build("--base", base_img, "--image", new_img, "--out", work / "roomy.cup", "--budget", 64 * 1024 * 1024, "--delta", "never")
        self.assertTrue((work / "roomy.cup").exists() and not list(work.glob("roomy-*of*.cup")), roomy.stderr)
        deferred = self.build("--base", base_img, "--image", new_img, "--out", work / "defer1.cup", "--defer", "/System/DOS/",
                              "--state-out", work / "defer1.json", "--delta", "never")
        self.assertIn("files=", deferred.stdout)
        self.assertEqual(json.loads((work / "defer1.json").read_text())["version_full"], version)
        state = dict(old)
        _, lines = self.apply_model(state, work / "defer1.cup")
        self.assertFalse(any("/System/DOS/" in l for l in lines))
        second = self.build("--base", work / "defer1.json", "--base-image", base_img, "--image", new_img,
                            "--out", work / "defer2.cup", "--delta", "never")
        self.assertIn("files=", second.stdout)
        self.apply_model(state, work / "defer2.cup")
        self.assertEqual({p: sha256(d) for p, d in state.items()}, {p: sha256(d) for p, d in new.items()})
        both = self.build("--base", base_img, "--image", new_img, "--out", work / "both.cup", "--defer", "/System/DOS/", "--budget", budget, check=False)
        self.assertNotEqual(both.returncode, 0)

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


class UpdateSizePlannerTests(unittest.TestCase):
    def fixture(self, sizes, core_size=1024):
        old = {"/System/VMM.ELF": ("11" * 32, 1000), "/System/SFC.LST": ("22" * 32, 80)}
        new = {"/System/VMM.ELF": ("33" * 32, core_size)}
        new.update({f"/System/assets/{i}.bin": ("44" * 32, size) for i, size in enumerate(sizes)})
        sfc = make.sfc_list_text(new).encode("ascii")
        new["/System/SFC.LST"] = (sha256(sfc), len(sfc))
        builder = make.Builder(Path("unused.img"), make.Sources([]), False, 0.5, {})
        builder.sources.add(sfc)
        return old, new, builder, sfc

    def plan(self, sizes, limit, budget=None, core_size=1024):
        old, new, builder, sfc = self.fixture(sizes, core_size)
        with patch.object(make, "mcopy_out", return_value=sfc):
            parts = make.plan_split(Path("unused.img"), builder, old, new, budget, 0, 4096,
                                    max_part_bytes=limit)
        state, free, rollback = old, budget, 0
        for files, entries in parts:
            self.assertTrue(make.package_fits(entries, builder.payload_of, limit))
            if free is not None:
                package, _ = make.package_extent(entries, builder.payload_of)
                need, copies, used = make.space_model(entries, {p.casefold(): s for p, (_, s) in state.items()},
                                                    package, rollback, 4096, builder.payload_of)
                self.assertLessEqual(need, free)
                free -= used
                rollback = copies
            self.assertEqual(entries[-1][3], "/System/SFC.LST")
            state = files
        self.assertEqual(state, new)
        return parts

    def test_size_only_over_32_mib(self):
        parts = self.plan([17 << 20, 17 << 20], make.OLD_AGENT_MAX)
        self.assertEqual(len(parts), 2)
        self.assertTrue(any(e[3] == "/System/VMM.ELF" for e in parts[0][1]))
        self.assertFalse(any(e[3] == "/System/VMM.ELF" for e in parts[1][1]))

    def test_size_and_disk_budget(self):
        self.assertEqual(len(self.plan([5 << 20] * 3, 11 << 20, 32 << 20)), 3)

    def test_new_agent_single_large_package(self):
        self.assertEqual(len(self.plan([40 << 20], make.PACKAGE_MAX)), 1)

    def test_indivisible_file_and_core_refused(self):
        with self.assertRaisesRegex(SystemExit, "cannot be fragmented"):
            self.plan([33 << 20], make.OLD_AGENT_MAX)
        with self.assertRaisesRegex(SystemExit, "code part.*exceeds"):
            self.plan([], make.OLD_AGENT_MAX, core_size=33 << 20)

    def test_container_boundaries(self):
        entries = [("add", 1, "aa" * 32, "/System/assets/a")]
        extent, _ = make.package_extent(entries, lambda e: e[1])
        self.assertTrue(make.package_fits(entries, lambda e: e[1], extent))
        self.assertFalse(make.package_fits(entries, lambda e: e[1], extent - 1))
        self.assertFalse(make.package_fits(entries, lambda e: make.PACKAGE_MAX, make.PACKAGE_MAX))
        many = entries * 4097
        self.assertFalse(make.package_fits(many, lambda e: 0, make.PACKAGE_MAX))
        manifest_full = [("remove", 0, "-", "/System/assets/" + str(i).zfill(4) + "x" * 135) for i in range(2000)]
        self.assertFalse(make.package_fits(manifest_full, lambda e: 0, make.PACKAGE_MAX))
        with self.assertRaisesRegex(SystemExit, "u32 format"):
            make.package_extent([("add", make.PACKAGE_MAX + 1, "aa" * 32, "/System/assets/a")], lambda e: e[1])

    def test_installed_capability_gate(self):
        kernel = "/System/VMM.ELF"
        for data, expected in ((b"img48 patch=cdl1", make.OLD_AGENT_MAX),
                               (b"cup=1,2 patch=cdl1 package-stream=u32", make.PACKAGE_MAX)):
            sources = make.Sources([])
            sources.add(data)
            self.assertEqual(make.installed_package_limit({kernel: (sha256(data), len(data))}, sources), expected)
        self.assertEqual(make.installed_package_limit({kernel: ("00" * 32, 1000)}, make.Sources([])), make.OLD_AGENT_MAX)

    def test_build_default_splits_for_old_agent(self):
        old, new, _, sfc = self.fixture([17 << 20, 17 << 20])
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            work = Path(tmp)
            (work / "build-manifest.json").write_text(json.dumps({"version": "size-default", "payloads": [
                {"path": p, "sha256": digest, "size": size} for p, (digest, size) in new.items()]}))
            for cap in (None, make.PACKAGE_MAX):
                with patch.object(make, "base_files", return_value=(old, "unknown")), \
                        patch.object(make.Sources, "find", return_value=None), \
                        patch.object(make, "mcopy_out", return_value=sfc), \
                        patch.object(make, "write_package", side_effect=lambda *args: args[2]) as write:
                    parts = make.build_packages(work / "ciukios.img", work / "missing.json", work / "out.cup",
                                                work / "key.pem", None, delta="never", max_part_bytes=cap)
                    self.assertEqual(len(parts), 2)
                    self.assertEqual(write.call_count, 2)
                    for call in write.call_args_list:
                        self.assertEqual(call.args[-1], make.OLD_AGENT_MAX)
                        self.assertTrue(make.package_fits(call.args[1], lambda e: 0 if e[0] == "remove" else e[1],
                                                          make.OLD_AGENT_MAX))
                    states = [json.loads(state.read_text()) for _, state in parts]
                    self.assertEqual(make.identity_of(make.manifest_files(states[-1])), make.identity_of(new))

    def test_free_bytes_single_and_split_preflight(self):
        # Check the public build path and that a later-part refusal cannot
        # publish an earlier package or state file. No payload/image writes.
        for sizes, limit in (([100000], make.OLD_AGENT_MAX), ([5 << 20, 5 << 20], 6 << 20)):
            old, new, _, sfc = self.fixture(sizes)
            with self.subTest(sizes=sizes), tempfile.TemporaryDirectory(dir=OUT) as tmp:
                work=Path(tmp)
                (work / "build-manifest.json").write_text(json.dumps({"version": "free-space", "payloads": [
                    {"path": p, "sha256": digest, "size": size} for p, (digest, size) in new.items()]}))
                with patch.object(make, "base_files", return_value=(old, "unknown")), \
                        patch.object(make.Sources, "find", return_value=None), \
                        patch.object(make, "mcopy_out", return_value=sfc), \
                        patch.object(make, "write_package", side_effect=lambda *args: args[2]) as write:
                    def build(free):
                        return make.build_packages(work / "ciukios.img", work / "missing.json", work / "out.cup",
                                                   work / "key.pem", None, delta="never", max_part_bytes=limit,
                                                   free_bytes=free)
                    with self.assertRaisesRegex(SystemExit, "--free-bytes.*nonnegative"):
                        build(-1)
                    log=io.StringIO()
                    with contextlib.redirect_stderr(log), self.assertRaisesRegex(SystemExit, "no packages written"):
                        build(0)
                    write.assert_not_called()
                    self.assertIn("staging-required=",log.getvalue())
                    self.assertFalse(list(work.glob("*.state.json")))
                    # Discover the conservative bound printed to the lead,
                    # then test its exact pass/fail boundary.
                    need=int(log.getvalue().split("staging-required=",1)[1].split()[0])
                    with self.assertRaisesRegex(SystemExit, "staging requires"):
                        build(need-1)
                    write.assert_not_called()
                    if len(sizes)==1:
                        self.assertEqual(len(build(need)),1)
                    else:
                        # Part one fits at this boundary. Part two sees the
                        # space consumed by it and refuses before any writes.
                        with self.assertRaisesRegex(SystemExit, "part 2/2.*no packages written"):
                            build(need)
                        write.assert_not_called()
                        self.assertFalse(list(work.glob("*.state.json")))
                        self.assertEqual(len(build(100 << 20)),2)

    def test_free_bytes_cli_is_forwarded(self):
        with patch.object(make,"build_packages") as build:   # --key: any existing file (round 2 checks it first)
            self.assertEqual(make.main(["build","--base","old.json","--free-bytes","123456","--key",str(MAKE)]),0)
            self.assertEqual(build.call_args.kwargs["free_bytes"],123456)

    def test_deploy_parts_order_and_stop(self):
        import ciuki_deploy as deploy
        from types import SimpleNamespace
        args = SimpleNamespace(package=None, base=str(MAKE), image="new.img", key_update="key.pem",
                               base_image_sha256=None, base_image=None, delta="auto", budget=None,
                               rollback_bytes=0, with_private_payloads=False, max_part_bytes=12345)
        parts = [(Path(f"part-{i}.cup"), Path(f"part-{i}.state.json")) for i in range(1, 4)]
        for fails in (False, True):
            runner = object.__new__(deploy.Deploy)  # no journal or network effects
            runner.args = args
            with patch.object(deploy.make_update, "build_packages", return_value=parts) as build, \
                    patch.object(runner, "deploy_one", side_effect=[(True, "ok"), (not fails, "second"), (True, "ok")]) as one, \
                    patch.object(deploy.shutil, "copyfile") as copied, \
                    patch.object(runner, "finish", return_value=0):
                runner.run()
                self.assertEqual(build.call_args.kwargs["max_part_bytes"], 12345)
                count = 2 if fails else 3
                self.assertEqual([c.args for c in one.call_args_list],
                                 [(p, f"{k}/3") for k, (p, _) in enumerate(parts[:count], 1)])
                self.assertEqual([c.args[0] for c in copied.call_args_list],
                                 [s for _, s in parts[:1 if fails else 3]])


class RetainedDosBaseTests(unittest.TestCase):
    def test_sfc_scope_matches_builder(self):
        import build_image
        self.assertEqual(make.INCLUDE, build_image.SFC_INCLUDE)
        self.assertIn("/system/dos/bases/", build_image.SFC_INCLUDE)

    def test_retain_previous_explicit_and_existing(self):
        previous, older = b"old".ljust(512, b"x"), b"older".ljust(1024, b"y")
        path = "/System/DOS/UNIFIED.IMG"
        old = {path: (sha256(previous), len(previous))}
        new = {path: (sha256(b"new"), 3), "/System/SFC.LST": ("0" * 64, 0)}
        sources = make.Sources([]); sources.add(previous); overrides = {}
        with patch.object(make, "mcopy_out", return_value=older) as extract:
            make.retain_dos_bases(new, old, sources, overrides, (Path("older-os.img"),))
        extract.assert_called_once_with(Path("older-os.img"), path)
        for data in (previous, older):
            retained = f"/System/DOS/BASES/{sha256(data)}.IMG"
            self.assertEqual(overrides[retained], data)
            self.assertIn(retained.encode(), overrides["/System/SFC.LST"])
        # A subsequent package must not remove bases absent from its image.
        for data in overrides.values(): sources.add(data)
        following = {path: new[path], "/System/SFC.LST": ("0" * 64, 0)}
        carried = {}
        make.retain_dos_bases(following, new, sources, carried)
        self.assertTrue(all(p in following for p in new if "/BASES/" in p))

    def test_unknown_previous_bytes_refused(self):
        path = "/System/DOS/UNIFIED.IMG"
        with self.assertRaisesRegex(SystemExit, "--base-image"):
            make.retain_dos_bases({path: ("b" * 64, 512)}, {path: ("a" * 64, 512)}, make.Sources([]), {})


if __name__ == "__main__":
    unittest.main()

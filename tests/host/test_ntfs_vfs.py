"""f4-04 T0: the production NTFS read-only mount path versus independent oracles.

Disk image (MBR, partition type 07h) -> storage -> shared cache -> ntfs_fs
adapter -> ntfs_ro library -> fs_ro views -> VFS, all compiled from the
production sources under ASan/UBSan. Names and hashes are compared with the
ntfs-3g tools' manifest (ntfsls/ntfscat), never with the parser's own output.

SPDX-License-Identifier: GPL-2.0-only
"""
import ctypes
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host/ntfs"
WORK = ROOT / "build/host/ntfs-vfs"
SPEC = importlib.util.spec_from_file_location("ntfs_fixtures", ROOT / "scripts/test/ntfs_fixtures.py")
FIX = importlib.util.module_from_spec(SPEC); SPEC.loader.exec_module(FIX)
# fx-ntfswrite: the chkdsk-style checker of the NTFS write tests.
SPEC_CHK = importlib.util.spec_from_file_location("ntfs_chkdsk", ROOT / "tests/host/ntfs_chkdsk.py")
CHK = importlib.util.module_from_spec(SPEC_CHK); SPEC_CHK.loader.exec_module(CHK)

SOURCES = ["tests/host/fs/test_ntfs.c", "src/kernel/fs/fs_port.c", "src/kernel/fs/blkreq.c", "src/kernel/fs/cache.c",
           "src/kernel/fs/partition.c", "src/kernel/fs/path.c", "src/kernel/fs/fat.c",
           "src/kernel/fs/vfs.c", "src/kernel/fs/fs_ro.c", "src/kernel/fs/iso9660.c",
           "src/kernel/fs/ntfs_fs.c", "src/kernel/fs/ntfs_ro.c", "src/kernel/fs/mount.c",
           "src/kernel/core/bootlog.c", "src/kernel/drivers/blkpart.c",
           "src/kernel/lib/sha256.c", "src/kernel/lib/fmt.c"]
# Mount refusal (manifest reason -> diagnostic, error) and the VFS name model
# are shared with the QEMU evidence checker in scripts/test/ntfs_fixtures.py.
REFUSALS = {code: (error, diagnostic) for code, (diagnostic, error) in FIX.REFUSAL.items()}


class NtfsVfs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        absent = [t for t in (*FIX.TOOLS, "clang") if not shutil.which(t)]
        if absent: raise unittest.SkipTest("NTFS fixture tools missing: " + ", ".join(absent))
        # Built once per generator under a lock shared with the other NTFS modules.
        cls.manifest = FIX.shared(OUT)
        cls.fixtures = {r["kind"]: r for r in cls.manifest["fixtures"]}
        WORK.mkdir(parents=True, exist_ok=True)
        cls.binary = WORK / "test_ntfs"
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-ffunction-sections", "-fdata-sections",
                        "-Wl,--gc-sections", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-pthread",
                        "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "src/kernel/fs"),
                        *[str(ROOT / s) for s in SOURCES], "-o", str(cls.binary)], check=True, capture_output=True)

    def disk(self, kind):
        image = OUT / self.fixtures[kind]["image"]
        self.assertEqual(FIX.sha(image), self.fixtures[kind]["image_sha256"], "fixture changed")
        path = WORK / (kind + ".disk")
        if not path.exists() or path.stat().st_mtime < image.stat().st_mtime: FIX.disk_image(image, path)
        return path

    def run_mode(self, kind, *mode, expect=0):
        disk = self.disk(kind); before = (FIX.sha(disk), FIX.sha(OUT / self.fixtures[kind]["image"]))
        result = subprocess.run([str(self.binary), str(disk), *mode], capture_output=True, text=True,
                                env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                                     "UBSAN_OPTIONS": "halt_on_error=1"})
        self.assertEqual(result.returncode, expect, result.stdout + "\n" + result.stderr)
        self.last_stderr=result.stderr
        self.assertEqual(before, (FIX.sha(disk), FIX.sha(OUT / self.fixtures[kind]["image"])), "read-only image changed")
        return result.stdout

    def tree(self, kind):
        out = self.run_mode(kind, "tree"); rows = {"M": None, "D": {}, "F": {}, "L": {}, "S": {}, "E": {}, "C": None}
        for line in out.splitlines():
            f = line.split("\t")
            if f[0] == "M": rows["M"] = dict(error=int(f[1]), diagnostic=f[2], drive=int(f[3]), omitted=int(f[4]))
            elif f[0] == "D": rows["D"][f[1]] = dict(attr=int(f[2]), alias=f[3])
            elif f[0] == "F": rows["F"][f[1]] = dict(size=int(f[2]), sha256=f[3], attr=int(f[4]), alias=f[5])
            elif f[0] == "L": rows["L"][f[1]] = int(f[2])
            elif f[0] == "S": rows["S"][f[1]] = int(f[2])
            elif f[0] == "E": rows["E"][f[1]] = int(f[2])
            elif f[0] == "C": rows["C"] = dict(kv.split("=") for kv in f[1].split())
        return rows

    def test_trees_hashes_and_listings_match_independent_manifest(self):
        # fx-ntfswrite round 2: the compressed kind too (LZNT1 read).
        for kind in ("clean", "fragmented", "negative", "mft-fragmented", "tail", "names", "attributes", "cluster-512",
                     "compressed"):
            with self.subTest(kind=kind):
                actual = self.tree(kind); self.assertEqual((actual["M"]["error"], actual["M"]["diagnostic"]), (0, "ntfs"))
                expected, omitted = FIX.vfs_view(self.fixtures[kind])
                directories = sorted(path for path, oracle in expected.items() if oracle == "directory")
                expected = {path: oracle for path, oracle in expected.items() if oracle != "directory"}
                self.assertEqual(sorted(actual["F"]), sorted(expected))
                self.assertEqual(sorted(actual["D"]), directories)
                for path, oracle in expected.items():
                    if oracle is None: continue
                    self.assertEqual({"size": actual["F"][path]["size"], "sha256": actual["F"][path]["sha256"]}, oracle, path)
                self.assertEqual((actual["S"], actual["E"], actual["L"]), ({}, {}, {}))
                c = actual["C"]
                self.assertEqual(int(c["omitted"]), omitted)
                self.assertEqual((c["writes"], c["flushes"], c["io_writes"], c["io_flushes"]), ("0", "0", "0", "0"))
                self.assertGreater(int(c["reads"]), 0)

    def test_dos_aliases_are_the_stored_names(self):
        actual = self.tree("clean")
        self.assertEqual(actual["F"]["/Long filename with spaces.txt"]["alias"], "LONGFI~1.TXT")
        # Entries without a stored DOS name get deterministic generated aliases.
        self.assertEqual(actual["F"]["/resident.txt"]["alias"], "RESIDENT.TXT")
        self.assertTrue(actual["F"]["/" + "n" * 240 + ".txt"]["alias"].startswith("NNNNNN~"))

    def test_unsupported_and_damaged_files_are_listed_but_never_opened(self):
        for kind, name, status in (("encrypted", "/allocated.bin", -95),
                                   ("reparse", "/allocated.bin", -95), ("runlist", "/allocated.bin", -5),
                                   ("attribute-list", "/fragment.bin", -5)):
            with self.subTest(kind=kind):
                actual = self.tree(kind); self.assertEqual(actual["M"]["error"], 0)
                self.assertEqual(actual["S"].get(name), status)
                self.assertNotIn(name, actual["F"])

    def test_sparse_file_over_4_gib_is_listed_as_large(self):
        actual = self.tree("sparse")
        self.assertEqual(actual["L"]["/huge.bin"], (1 << 32) + 65537)

    def test_large_directory_lists_every_entry(self):
        # fx-usbstick round 2: no directory entry limit (f4-04 refused /many
        # with ENOSPC); every entry is listed, hashed and matches ntfs-3g.
        actual = self.tree("large")
        self.assertEqual((actual["M"]["error"], actual["E"]), (0, {}))
        expected, omitted = FIX.vfs_view(self.fixtures["large"])
        expected = {path: oracle for path, oracle in expected.items() if oracle != "directory"}
        self.assertEqual(sorted(actual["F"]), sorted(expected))
        self.assertEqual(sum(path.startswith("/many/") for path in actual["F"]), self.fixtures["large"]["entries"])
        for path, oracle in expected.items():
            if oracle is not None:
                self.assertEqual({"size": actual["F"][path]["size"], "sha256": actual["F"][path]["sha256"]}, oracle, path)

    def test_ten_thousand_entry_directory(self):
        """fx-usbstick round 2: 10,000 files in one folder, written by
        libntfs-3g into a mkntfs image (50 with a stored DOS name), listed
        through the production view exactly once and checked against ntfsls;
        then a listing continues while files are created and removed through
        the VFS, and ntfsls/ntfsfix -n read the result back."""
        work = ROOT / "build/host/bigdir"; work.mkdir(parents=True, exist_ok=True)
        volume, disk, names = work / "ntfs-10000.vol", work / "ntfs-10000.disk", work / "ntfs-10000.txt"
        with volume.open("wb") as f: f.truncate(64 << 20)
        subprocess.run(["mkntfs", "-F", "-q", "-T", "-s", "512", "-c", "4096", "-p", "0", "-H", "16", "-S", "63",
                        str(volume)], check=True, capture_output=True)
        host = FIX.HostNtfs(volume); lib = host.lib; aliases = {}; files = []; with_data = []
        host.directory("many"); parent = host.inode("/many")
        for i in range(10000):
            name = (f"Fotograf\u00eda \u00f1 {i:05d}.jpg" if i % 1000 == 999 else
                    f"Holiday photo {i:05d}.jpeg" if i % 2 else f"DSC{i:05d}.JPG")
            files.append(name)
            if i % 1000 == 0: with_data.append((name, f"entry {i:05d}\n".encode())); continue  # ntfscp below
            utf = ctypes.create_string_buffer(name.encode("utf-16le"))
            node = lib.ntfs_create(parent, 0, utf, len(name), 0o100000)
            self.assertTrue(node, name)
            if i % 200 == 1:
                dos = f"HP{i:06d}.JPE"; aliases[name] = dos
                # Closes both inodes (ntfs-3g dir.h); the parent is reopened.
                self.assertEqual(lib.ntfs_set_ntfs_dos_name(node, parent, dos.encode(), len(dos), 0), 0, name)
                parent = host.inode("/many")
            else: self.assertEqual(lib.ntfs_inode_close(node), 0)
        self.assertEqual(lib.ntfs_inode_close(parent), 0); host.close()
        for name, data in with_data: FIX.populate(volume, work / "payload.tmp", "/many/" + name, data)
        def ntfsls(dos=False):  # ntfs-3g's own listing, without "." and ".."
            return [r["name"] for r in FIX.listing(volume, "/many", dos=dos) if r["name"] not in (".", "..")]
        self.assertEqual(sorted(ntfsls()), sorted(files))
        stored = set(ntfsls(dos=True))
        self.assertTrue(set(aliases.values()) <= stored)
        names.write_text("".join(f"A\t{n}\t{aliases[n]}\n" if n in aliases else n + "\n" for n in files), encoding="utf-8")
        FIX.disk_image(volume, disk)
        env = {**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1", "UBSAN_OPTIONS": "halt_on_error=1"}
        result = subprocess.run([str(self.binary), str(disk), "bigdir", str(names)], capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0, result.stdout[-3000:] + result.stderr[-3000:])
        self.assertIn("PASS bigdir", result.stdout)
        result = subprocess.run([str(self.binary), str(disk), "bigdir-rw", str(names)], capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0, result.stdout[-3000:] + result.stderr[-3000:])
        self.assertIn("PASS bigdir-rw", result.stdout)
        with disk.open("rb") as src, volume.open("wb") as dst:
            src.seek(2048 * 512); shutil.copyfileobj(src, dst)
        ordered = sorted(files, key=lambda n: n.encode())
        expected = sorted({*files, *(f"zz new {k:02d}.txt" for k in range(50))} - set(ordered[6000:6050]) - set(ordered[100:150]))
        self.assertEqual(sorted(ntfsls()), expected)
        check = subprocess.run(["ntfsfix", "-n", str(volume)], capture_output=True, text=True)
        self.assertEqual(check.returncode, 0, check.stdout + check.stderr)
        shutil.rmtree(work)

    def test_seventy_thousand_entry_directory(self):
        """fx-usbstick round 2: a folder past the NTFS core's former limits
        (65,536 index entries walked, 4,096 index blocks): 70,000 files with
        66-character names written by libntfs-3g, listed exactly once through
        the production view (mode bigdir), checked against ntfsls."""
        work = ROOT / "build/host/bigdir70k"; work.mkdir(parents=True, exist_ok=True)
        volume, disk, names = work / "ntfs-70000.vol", work / "ntfs-70000.disk", work / "ntfs-70000.txt"
        with volume.open("wb") as f: f.truncate(320 << 20)
        subprocess.run(["mkntfs", "-F", "-q", "-T", "-s", "512", "-c", "4096", "-p", "0", "-H", "16", "-S", "63",
                        str(volume)], check=True, capture_output=True)
        host = FIX.HostNtfs(volume); lib = host.lib; files = []
        host.directory("many"); parent = host.inode("/many")
        for i in range(70000):
            name = "DSC00000.JPG" if not i else f"Holiday photo from the summer trip to the seaside number {i:05d}.jpeg"
            files.append(name)
            if not i: continue  # ntfscp below, with data
            utf = ctypes.create_string_buffer(name.encode("utf-16le"))
            node = lib.ntfs_create(parent, 0, utf, len(name), 0o100000)
            self.assertTrue(node, name)
            self.assertEqual(lib.ntfs_inode_close(node), 0)
        self.assertEqual(lib.ntfs_inode_close(parent), 0); host.close()
        FIX.populate(volume, work / "payload.tmp", "/many/DSC00000.JPG", b"entry 00000\n")
        listed = [r["name"] for r in FIX.listing(volume, "/many") if r["name"] not in (".", "..")]
        self.assertEqual(sorted(listed), sorted(files))
        # More index blocks than the former 4,096 (16 MiB of $I30 at 4 KiB).
        info = subprocess.run(["ntfsinfo", "-F", "/many", str(volume)], capture_output=True, text=True)
        names.write_text("".join(n + "\n" for n in files), encoding="utf-8")
        FIX.disk_image(volume, disk)
        env = {**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1", "UBSAN_OPTIONS": "halt_on_error=1"}
        result = subprocess.run([str(self.binary), str(disk), "bigdir", str(names)], capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0, result.stdout[-3000:] + result.stderr[-3000:] + info.stdout[-2000:])
        self.assertIn("PASS bigdir", result.stdout)
        self.assertIn("listed=70000 once=70000", result.stdout)
        # libntfs-3g moved this folder's $INDEX_ROOT to an extension record
        # (attribute list). fx-ntfswrite: the write engine edits the root in
        # the record that holds it (round 2 refused these changes with
        # EOPNOTSUPP): create and delete there succeed, other folders stay
        # writable, and the volume checks clean (ntfsfix, the checker).
        d = CHK.Volume(str(volume))
        try:
            number = next(r["inode"] for r in FIX.listing(volume, "/") if r["name"] == "many")
            base = d.raw_record(number)
            self.assertFalse(d.attr(base, 0x90, "$I30"), "root still in the base record")
        finally: d.close()
        harness = work / "ntfs_rw_harness"
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-I", str(ROOT / "src/kernel/include"),
                        str(ROOT / "tests/host/fs/ntfs_rw_harness.c"), str(ROOT / "src/kernel/fs/ntfs_ro.c"),
                        str(ROOT / "src/kernel/lib/sha256.c"), "-o", str(harness)], check=True, capture_output=True)
        run = subprocess.run([str(harness), str(volume), "create", "/many/zz new.txt",
                              "rm", "/many/" + files[1], "create", "/elsewhere.txt", "umount"],
                             capture_output=True, text=True, env=env)
        self.assertEqual([l for l in run.stdout.splitlines() if l.startswith(("OK ", "ERR "))],
                         ["OK create 0", "OK rm 0", "OK create 0", "OK umount 0"], run.stdout[-2000:] + run.stderr[-2000:])
        check = subprocess.run(["ntfsfix", "-n", str(volume)], capture_output=True, text=True)
        self.assertEqual(check.returncode, 0, check.stdout + check.stderr)
        listed = {r["name"] for r in FIX.listing(volume, "/many")} - {".", ".."}
        self.assertEqual(listed, (set(files) - {files[1]}) | {"zz new.txt"})
        # Problems only: DSC00000.JPG was written by ntfscp, and libntfs-3g
        # (inode.c ntfs_inode_sync_file_name) refreshes the index copy of its
        # duplicated information but only the allocated size of the record's.
        self.assertEqual(CHK.check(str(volume))[0], [])
        shutil.rmtree(work)

    def test_behaviors(self):
        for kind in ("clean", "names", "attributes", "compressed", "encrypted", "reparse", "runlist",
                     "attribute-list", "sparse", "large", "index-cycle"):
            with self.subTest(kind=kind):
                self.assertIn("PASS behavior " + kind, self.run_mode(kind, "behavior", kind))

    def test_mount_refusals_carry_distinct_reasons_and_never_attach(self):
        for kind in ("fixup", "index", "sequence", "bitmap", "index-fixup", "index-vcn"):
            with self.subTest(kind=kind):
                out = self.run_mode(kind, "refusal")
                self.assertIn("R\t%d\t%s" % REFUSALS[self.fixtures[kind]["reason"]], out.splitlines())

    def test_dirty_clean_journal_attaches_read_only(self):
        for kind in ("dirty", "dirty-clean-log"):
            with self.subTest(kind=kind):
                actual=self.tree(kind)
                self.assertEqual((actual["M"]["error"],actual["M"]["diagnostic"]),(0,"ntfs"))
                self.assertIn("dirty flag: accepted read-only",self.last_stderr)
                actual=actual["F"]["/resident.txt"]
                self.assertEqual({"size":actual["size"],"sha256":actual["sha256"]},
                                 self.fixtures["clean"]["files"]["/resident.txt"])

    def test_journal_to_replay_and_hibernation_attach_read_only(self):
        # fx-ntfsbeta round 2 (libntfs-3g 2026.9.28 volume.c: the $LogFile
        # and hiberfil.sys checks gate only read-write mounts): the volume
        # attaches read-only and its tree matches ntfs-3g's own read.
        logs = {"ntfs_recovery_required": "journal needs replay or chkdsk: accepted read-only, not replayed",
                "ntfs_hibernated": "Windows hibernated or cached the volume: accepted read-only"}
        for kind in (*FIX.RO_FALLBACK, "dirty-log-recovery", "dirty-hibernated"):
            with self.subTest(kind=kind):
                actual = self.tree(kind)
                self.assertEqual((actual["M"]["error"], actual["M"]["diagnostic"]), (0, "ntfs"))
                self.assertIn(logs[self.fixtures[kind]["ro_reason"]], self.last_stderr)
                expected, omitted = FIX.vfs_view(self.fixtures[kind])
                files = {path: oracle for path, oracle in expected.items() if oracle != "directory"}
                self.assertEqual(sorted(actual["F"]), sorted(files))
                for path, oracle in files.items():
                    self.assertEqual({"size": actual["F"][path]["size"], "sha256": actual["F"][path]["sha256"]}, oracle, path)
                c = actual["C"]
                self.assertEqual((c["writes"], c["flushes"], c["io_writes"], c["io_flushes"]), ("0", "0", "0", "0"))

    def test_unmount_remount_stale_handles_and_generations(self):
        self.assertIn("PASS lifecycle", self.run_mode("clean", "lifecycle"))

    def test_failure_injection_at_every_read_and_allocation(self):
        self.assertIn("PASS faults", self.run_mode("clean", "faults"))


if __name__ == "__main__": unittest.main()

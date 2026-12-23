"""fx-ntfsreparse: NTFS junctions and symbolic links followed as Windows does.

Microsoft Learn (Reparse Points; Symbolic Links; Hard Links and Junctions;
Reparse Point Tags; CreateFile FILE_FLAG_OPEN_REPARSE_POINT; WIN32_FIND_DATA
dwReserved0) and docs/validation/fx-ntfsreparse.md: a junction
(IO_REPARSE_TAG_MOUNT_POINT) or a symbolic link (IO_REPARSE_TAG_SYMLINK,
absolute or relative, to a file or a folder) met anywhere in a path is
followed to its target, on the same volume, on another letter or on a
volume named by its GUID; at most 63 reparse points on one path (a loop or a
longer chain: ERROR_CANT_RESOLVE_FILENAME); delete, rename and
RemoveDirectory act on the link; FindFirstFile reports the tag; a target
volume that is not mounted is "path not found"; the target's access checks
and read-only state apply.

Every front end through production code, under ASan/UBSan:
- the legacy tables (vfs.c: DOS INT 21h, Win16, the kernel) on a disk of
  two NTFS partitions mounted by storage (tests/host/fs/test_ntfs.c mode
  reparse), and DOS INT 21h itself (tests/host/dos/ntfs_int21_test.c mode
  reparse);
- the POSIX resolver of the native API and Win32 (proc/win32/files.c,
  tests/host/win32/kernel32_ntfs.c mode reparse);
- Files (tests/host/desktop/files_model_test.c and
  files_properties_test.c, run by their own suites).
Each test fails on 25273361b, where every reparse point stopped the walk
(EOPNOTSUPP). The volumes are checked by ntfs-3g and the independent
checker afterwards.

SPDX-License-Identifier: GPL-2.0-only
"""
import ctypes as C
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host/ntfs-reparse"
SPEC = importlib.util.spec_from_file_location("ntfs_write_paths", ROOT / "tests/host/test_ntfs_write_paths.py")
W = importlib.util.module_from_spec(SPEC); SPEC.loader.exec_module(W)
FIX, RW = W.FIX, W.RW
SIGNATURE = 0x4B49_5543          # the MBR disk signature (offset 440)
GUID = "0badc0de-1234-5678-9abc-def012345678"
OTHER_GUID = "7e57da7a-0000-4000-8000-00000000c1a0"   # in the database, not mounted
CHAIN = 64                       # c00 -> c01 -> ... -> c63 -> Target


def sha(n, seed):
    return hashlib.sha256(RW.pattern(0, n, seed)).hexdigest()


def put_bytes(volume, path, data):
    """Exact bytes into an existing empty file's $DATA (libntfs-3g)."""
    host = FIX.HostNtfs(str(volume))
    try:
        ni = host.inode(path); a = host.lib.ntfs_attr_open(ni, 0x80, None, 0); assert a
        assert host.lib.ntfs_attr_pwrite(a, 0, len(data), C.c_char_p(data)) == len(data)
        host.lib.ntfs_attr_close(a); assert host.lib.ntfs_inode_close(ni) == 0
    finally: host.close()


def symlink(api, path, substitute, printed, relative):
    """IO_REPARSE_TAG_SYMLINK (Microsoft Learn, REPARSE_DATA_BUFFER):
    substitute and print names, Flags SYMLINK_FLAG_RELATIVE (1) or 0."""
    s = substitute.encode("utf-16le"); p = printed.encode("utf-16le")
    api.reparse(path, 0xA000000C, struct.pack("<HHHHI", 0, len(s), len(s), len(p), 1 if relative else 0) + s + p)


def mountdb(entries):
    """The mount manager's remote database (ReactOS drivers/filters/mountmgr
    mntmgr.h DATABASE_ENTRY): EntrySize, EntryReferences, then offset and
    length of the symbolic name ("\\??\\Volume{GUID}", UTF-16) and of the
    volume's unique ID, from the entry start."""
    out = b""
    for name, unique in entries:
        n = name.encode("utf-16le"); size = 16 + len(n) + len(unique)
        out += struct.pack("<IIHHHH", size, 1, 16, len(n), 16 + len(n), len(unique)) + n + unique
    return out


def hibernate(volume):
    """A hiberfil.sys that starts with "hibr": Windows was hibernated, the
    volume mounts read-only with its reason (fx-ntfsbeta round 2)."""
    RW.Harness.run(volume, "create", "/hiberfil.sys", "write", "/hiberfil.sys", 0, 4096, 0)
    d = RW.FullLayout(volume)
    try:
        for number in range(24, d.records):
            p = d.record(number)
            if p[:4] != b"FILE" or not FIX.get16(p, 22) & 1: continue
            names = [bytes(p[a + FIX.get16(p, a + 20) + 66:a + FIX.get16(p, a + 20) + 66 + 24])
                     for a in FIX.attributes(p) if FIX.get32(p, a) == 0x30]
            if "hiberfil.sys".encode("utf-16le") in names:
                a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x80)
                d.f.seek(d.physical(FIX.runs(p, a), 0)); d.f.write(b"hibr")
    finally: d.close()


def common_links(volume, letter):
    """The links both walkers follow, on volume ``letter``: /Target with
    kept.txt (700 bytes) and Sub/deep.txt (300); /Junction (same volume);
    /abs.txt (absolute symbolic link), /rel.txt and /Target/Sub/up.txt
    (relative, "..\\"), /SubLink (relative folder link); /Loop1 <-> /Loop2;
    a chain /c00 ... /c63 of junctions ending at /Target (from /c01: 63
    reparse points, from /c00: 64); /Gone to an unmounted letter."""
    chain = [f"/c{i:02d}" for i in range(CHAIN)]
    cmds = ["mkdir", "/Target", "mkdir", "/Target/Sub",
            "create", "/Target/kept.txt", "write", "/Target/kept.txt", 0, 700, 5,
            "create", "/Target/Sub/deep.txt", "write", "/Target/Sub/deep.txt", 0, 300, 6,
            "mkdir", "/Junction", "mkdir", "/Gone", "mkdir", "/SubLink", "mkdir", "/Loop1", "mkdir", "/Loop2",
            "create", "/abs.txt", "create", "/rel.txt", "create", "/Target/Sub/up.txt"]
    for c in chain: cmds += ["mkdir", c]
    rc, out, err = RW.Harness.run(volume, *cmds)
    assert rc == 0, out[-1000:] + err[-1000:]
    api = RW.ExtendApi(volume)
    try:
        api.junction("/Junction", f"{letter}:\\Target")
        api.junction("/Gone", "Q:\\Nowhere")
        symlink(api, "/abs.txt", f"\\??\\{letter}:\\Target\\kept.txt", f"{letter}:\\Target\\kept.txt", False)
        api.symlink("/rel.txt", "Target\\kept.txt")
        api.symlink("/Target/Sub/up.txt", "..\\kept.txt")
        api.symlink("/SubLink", "Target\\Sub")
        api.junction("/Loop1", f"{letter}:\\Loop2"); api.junction("/Loop2", f"{letter}:\\Loop1")
        for i, c in enumerate(chain):
            api.junction(c, f"{letter}:\\c{i + 1:02d}" if i + 1 < CHAIN else f"{letter}:\\Target")
    finally: api.close()
    return api


def encrypt_folder(volume, path):
    """Review L10: a folder with "Encrypt contents" as Windows XP leaves it,
    FILE_ATTRIBUTE_ENCRYPTED (0x4000) in its $STANDARD_INFORMATION and its
    index copy (as test_ntfs_write_paths.opaque_entries for a file); NTFS
    encrypts only $DATA, so its index stays plain."""
    number = RW.inode_of(volume, path)
    d = RW.FullLayout(volume)
    try:
        p = d.record(number)
        s = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x10)
        o = s + FIX.get16(p, s + 20) + 32; FIX.put32(p, o, FIX.get32(p, o) | 0x4000); d.save_record(number, p)
    finally: d.close()
    host = FIX.HostNtfs(str(volume))
    try:
        f = host.lib.ntfs_inode_update_times; f.argtypes = [C.c_void_p, C.c_int]; f.restype = None
        ni = host.inode(path); f(ni, 4); assert host.lib.ntfs_inode_close(ni) == 0
    finally: host.close()


def name_tags(volume, path):
    """The tags path's $FILE_NAME attributes carry at offset 60 and whether
    its $REPARSE_POINT is non-resident (the base record; the independent
    checker's Volume reader)."""
    number = RW.inode_of(volume, path)
    v = RW.CHK.Volume(str(volume))
    try:
        p = v.raw_record(number)
        tags = [struct.unpack_from("<I", v.value(a), 60)[0] for a in v.attr(p, 0x30, "")]
        reparse = v.attr(p, 0xC0, "")
        return tags, bool(reparse and reparse[0][8])
    finally: v.close()


class NtfsReparse(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        missing = [t for t in (*RW.TOOLS, "clang", "mmd") if not shutil.which(t)]
        if missing: raise unittest.SkipTest("missing tools: " + ", ".join(missing))
        OUT.mkdir(parents=True, exist_ok=True)
        RW.Harness.build()
        for name in ("test_ntfs", "ntfs_int21", "kernel32_ntfs"):
            subprocess.run([*W.FLAGS, *W.EXTRA.get(name, []), *[str(ROOT / s) for s in W.BUILDS[name]],
                            "-o", str(OUT / name)], check=True)
        subprocess.run(["python3", str(ROOT / "tests/host/fs/fixtures.py"), "--out", str(OUT / "fat")],
                       check=True, capture_output=True)

    def tearDown(self):
        for p in OUT.glob(f"{self._testMethodName}*"): p.unlink()

    def run_bin(self, name, *args, expect=0):
        p = subprocess.run([str(OUT / name), *map(str, args)], capture_output=True, text=True, env=W.ENV, timeout=900)
        self.assertNotIn("AddressSanitizer", p.stderr); self.assertNotIn("runtime error", p.stderr)
        if expect is not None: self.assertEqual(p.returncode, expect, p.stdout[-3000:] + p.stderr[-3000:])
        return p

    def consistent(self, volume):
        p = subprocess.run(["ntfsfix", "-n", str(volume)], capture_output=True, text=True, env=W.ENV)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(RW.CHK.check(volume)[0], [])

    # ---- the legacy tables: DOS INT 21h, Win16, the kernel ----------------
    def test_legacy_tables_follow_links_across_volumes(self):
        """Through storage: D: holds the links, E: (hibernated, read-only)
        the far target, named by letter and by its volume GUID (D:'s mount
        manager database maps it to E:'s unique ID, the MBR signature and
        the partition offset that mount.c publishes)."""
        links = RW.mkimg(OUT / f"{self._testMethodName}-d.vol", mib=48)
        target = RW.mkimg(OUT / f"{self._testMethodName}-e.vol", mib=32)
        RW.Harness.ok(self, target, "mkdir", "/Data", "create", "/Data/far.txt", "write", "/Data/far.txt", 0, 500, 7)
        hibernate(target)
        common_links(links, "D")
        RW.Harness.ok(self, links, "mkdir", "/Other", "mkdir", "/ByGuid", "mkdir", "/BadGuid",
                      "mkdir", "/System Volume Information",
                      "create", "/System Volume Information/MountPointManagerRemoteDatabase")
        start_d = 2048; start_e = start_d + links.stat().st_size // 512
        put_bytes(links, "/System Volume Information/MountPointManagerRemoteDatabase", mountdb([
            (f"\\??\\Volume{{{OTHER_GUID}}}", struct.pack("<IQ", SIGNATURE, 999 * 512)),
            (f"\\??\\Volume{{{GUID.upper()}}}", struct.pack("<IQ", SIGNATURE, start_e * 512))]))
        api = RW.ExtendApi(links)
        try:
            api.junction("/Other", "E:\\Data")
            api.junction("/ByGuid", f"Volume{{{GUID}}}\\Data")
            api.junction("/BadGuid", f"Volume{{{OTHER_GUID}}}\\Data")
        finally: api.close()
        disk = OUT / f"{self._testMethodName}.disk"
        mbr = bytearray(512); struct.pack_into("<I", mbr, 440, SIGNATURE)
        for i, (start, size) in enumerate(((start_d, links.stat().st_size), (start_e, target.stat().st_size))):
            e = 446 + 16 * i; mbr[e + 4] = 0x07
            mbr[e + 1:e + 4] = mbr[e + 5:e + 8] = bytes((0xfe, 0xff, 0xff))
            struct.pack_into("<II", mbr, e + 8, start, size // 512)
        mbr[510:512] = b"\x55\xaa"
        with disk.open("wb") as f:
            f.truncate((start_e * 512) + target.stat().st_size); f.write(mbr)
            for start, vol in ((start_d, links), (start_e, target)):
                f.seek(start * 512); f.write(vol.read_bytes())
        out = self.run_bin("test_ntfs", disk, "reparse").stdout
        m = next(l.split("\t") for l in out.splitlines() if l.startswith("M\t"))
        self.assertEqual(m[1:7], ["D", "0", "1", "E", "0", "0"], out[-2000:])
        rows = {f[1]: f[2:] for f in (l.split("\t") for l in out.splitlines()) if f[0] == "L"}
        kept, deep, far = ["0", "700", sha(700, 5)], ["0", "300", sha(300, 6)], ["0", "500", sha(500, 7)]
        none = lambda e: [str(e), "0", "-"]
        self.assertEqual(rows, {
            "junction_same": kept, "junction_same_deep": deep, "junction_other": far, "junction_guid": far,
            "guid_unknown": none(-20), "unmounted": none(-20),
            "symlink_absolute": kept, "symlink_relative": kept, "symlink_dotdot": kept, "symlink_dir": deep,
            "loop": none(-220), "chain63": kept, "chain64": none(-220),
            "stat_junction": ["0", "16"], "stat_symlink": ["0", "0"], "stat_through": ["0", "700"],
            "find_through": ["2"], "chdir": ["0"], "chdir_relative": ["0", "300"], "chdir_parent": ["0", "700"],
            "create_readonly_target": ["-30"], "mkdir_readonly_target": ["-30"],
            "create_through": ["0"], "created_in_target": ["0", "900"], "delete_through": ["0"],
            "rename_symlink": ["0"], "rename_junction": ["0"], "renamed_symlink": kept, "renamed_junction": kept,
            "delete_symlink": ["0"], "delete_absolute": ["0"], "rmdir_junction": ["0"], "rmdir_other": ["0"],
            "target_kept": kept, "target_deep": deep, "other_kept": ["0", "500"]}, out[-3000:])
        with disk.open("rb") as f:
            f.seek(start_d * 512); links.write_bytes(f.read(links.stat().st_size))
            f.seek(start_e * 512); self.assertEqual(f.read(target.stat().st_size), target.read_bytes())  # E: untouched
        self.consistent(links)
        names = RW.listing(links, "/")
        for gone in ("Junction", "Renamed Junction", "rel.txt", "renamed.txt", "abs.txt", "Other"):
            self.assertNotIn(gone, names)
        self.assertEqual(RW.listing(links, "/Target"), ["Sub", "kept.txt"])
        self.assertEqual(RW.cat(links, "/Target/kept.txt"), RW.pattern(0, 700, 5))

    def test_dos_int21_follows_links(self):
        """INT 21h on the guest's C: (native D:): open, find, chdir and
        attributes through a junction and symbolic links; a loop is "path
        not found" (DOS has no code of its own), a link is deleted and
        renamed by name."""
        volume = RW.mkimg(OUT / f"{self._testMethodName}.vol", mib=48)
        common_links(volume, "D")
        p = self.run_bin("ntfs_int21", volume, "reparse")
        self.assertIn("PASS fx-ntfsreparse DOS INT 21h", p.stdout, p.stdout[-2000:])
        self.consistent(volume)
        self.assertNotIn("rel.txt", RW.listing(volume, "/"))
        self.assertIn("RENAMED.TXT", RW.listing(volume, "/"))
        self.assertEqual(RW.cat(volume, "/Target/kept.txt"), RW.pattern(0, 700, 5))

    def test_rename_keeps_the_tag_of_nonresident_reparse_data(self):
        """Review L6 (fails on 25273361b: tag 0): a reparse point whose data
        went non-resident keeps its tag in the $FILE_NAME of its new name,
        in the record and the index (the checker compares both)."""
        volume = RW.mkimg(OUT / f"{self._testMethodName}.vol", mib=16)
        RW.Harness.ok(self, volume, "mkdir", "/Big", "create", "/Big file.bin")
        api = RW.ExtendApi(volume)
        try:
            api.junction("/Big", "E:\\" + "Deep folder\\" * 120)   # about 6 KiB of reparse data
            api.reparse("/Big file.bin", 0x80000017, bytes(range(256)) * 12)
        finally: api.close()
        for name in ("/Big", "/Big file.bin"): self.assertTrue(name_tags(volume, name)[1], name)
        RW.Harness.ok(self, volume, "mv", "/Big", "/Renamed big", "mv", "/Big file.bin", "/Renamed big file.bin")
        for name, tag in (("/Renamed big", 0xA0000003), ("/Renamed big file.bin", 0x80000017)):
            tags, nonresident = name_tags(volume, name)
            self.assertTrue(tags and nonresident, name)
            self.assertEqual(set(tags), {tag}, name)
        problems, minor = RW.CHK.check(volume)
        self.assertEqual(problems, []); self.assertEqual(minor, [])
        self.consistent(volume)

    # ---- the native API and Win32 ---------------------------------------
    def test_win32_and_native_follow_links(self):
        """C: is FAT (with C:\\System, protected from Win32 writes), E: the
        NTFS volume with the links and junctions to C:."""
        system = OUT / f"{self._testMethodName}-c.img"
        subprocess.run(["cp", "--sparse=always", str(OUT / "fat" / "fat32.img"), str(system)], check=True)
        subprocess.run(["mmd", "-i", str(system), "::/System"], check=True, capture_output=True,
                       env={**os.environ, "MTOOLS_SKIP_CHECK": "1"})
        volume = RW.mkimg(OUT / f"{self._testMethodName}-e.vol", mib=48)
        common_links(volume, "E")
        W.opaque_entries(volume)   # fx-ntfsbeta: /Opaque/secret.doc (EFS), for review L9
        RW.Harness.ok(self, volume, "mkdir", "/Secret folder", "create", "/Secret folder/plain.txt",
                      "write", "/Secret folder/plain.txt", 0, 400, 7)
        encrypt_folder(volume, "/Secret folder")   # review L10
        RW.Harness.ok(self, volume, "mkdir", "/ToC", "mkdir", "/SysLink", "mkdir", "/Odd")
        api = RW.ExtendApi(volume)
        try:
            api.junction("/ToC", "C:\\Fixture dir"); api.junction("/SysLink", "C:\\System")
            api.reparse("/Odd", 0x80000017, b"\x01\x00\x00\x00")   # IO_REPARSE_TAG_WOF: not followed, tag shown
        finally: api.close()
        p = self.run_bin("kernel32_ntfs", system, volume, "reparse")
        self.assertIn("PASS fx-ntfsreparse Win32", p.stdout, p.stdout[-3000:])
        self.assertIn("PASS fx-ntfsreparse native", p.stdout, p.stdout[-3000:])
        self.assertIn("PASS fx-ntfsreparse review L9", p.stdout, p.stdout[-3000:])
        self.assertIn("PASS fx-ntfsreparse review L10", p.stdout, p.stdout[-3000:])
        # fx-w32files items 1 and 5 (docs/directives/fx-w32files.md).
        self.assertIn("PASS fx-w32files item 1 NTFS", p.stdout, p.stdout[-3000:])
        self.assertIn("PASS fx-w32files item 5", p.stdout, p.stdout[-3000:])
        self.consistent(volume)
        self.assertEqual(RW.cat(volume, "/Target/kept.txt"), RW.pattern(0, 700, 5))
        self.assertNotIn("Junction", RW.listing(volume, "/"))
        self.assertIn("Moved link.txt", RW.listing(volume, "/"))
        self.assertEqual(RW.cat(volume, "/Secret folder/new.txt"), RW.pattern(0, 50, 9))


if __name__ == "__main__":
    unittest.main()

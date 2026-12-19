"""fx-bc-ntfsw: NTFS writes end to end through the VFS, DOS INT 21h and Win32.

Every program path reaches the NTFS write engine through production code:
- VFS (tests/host/fs/test_ntfs.c mode rw): disk image (MBR, type 07h) ->
  storage -> shared block cache -> ntfs_fs adapter -> fs_ro views -> vfs.c;
- DOS (tests/host/dos/ntfs_int21_test.c): the DOS bridge (INT 21h) -> vfs.c;
- Win32 (tests/host/win32/kernel32_ntfs.c): the Win32 file relay -> POSIX
  namespace and descriptions -> fs_ro.
Each result is read back with ntfs-3g (ntfscat, ntfsls, ntfsinfo,
ntfsresize --check, ntfsfix -n). The VFS path is also cut at every write
request reaching the device (power loss behind the write-back cache).
All binaries run under ASan/UBSan. On the f4-04 code every write here
returned EROFS, so each test fails there.

SPDX-License-Identifier: GPL-2.0-only
"""
import ctypes as C
import hashlib
import importlib.util
import copy
import tempfile
import os
from pathlib import Path
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host/ntfs-write"
SPEC = importlib.util.spec_from_file_location("ntfs_fixtures", ROOT / "scripts/test/ntfs_fixtures.py")
FIX = importlib.util.module_from_spec(SPEC); SPEC.loader.exec_module(FIX)
SPEC = importlib.util.spec_from_file_location("ntfs_rw_test", ROOT / "tests/host/test_ntfs_rw.py")
RW = importlib.util.module_from_spec(SPEC); SPEC.loader.exec_module(RW)
ENV = {**os.environ, "LC_ALL": "C.UTF-8", "TZ": "UTC", "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
       "UBSAN_OPTIONS": "halt_on_error=1"}
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
         "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer", "-ffunction-sections", "-fdata-sections",
         "-Wl,--gc-sections", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-pthread",
         "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "src/kernel/fs")]
FS = ["src/kernel/fs/fs_port.c", "src/kernel/fs/blkreq.c", "src/kernel/fs/cache.c", "src/kernel/fs/path.c",
      "src/kernel/fs/fat.c", "src/kernel/fs/vfs.c", "src/kernel/fs/fs_ro.c", "src/kernel/fs/ntfs_fs.c",
      "src/kernel/fs/ntfs_ro.c"]
BUILDS = {
    "test_ntfs": ["tests/host/fs/test_ntfs.c", *FS, "src/kernel/fs/partition.c", "src/kernel/fs/iso9660.c",
                  "src/kernel/fs/mount.c", "src/kernel/core/bootlog.c", "src/kernel/drivers/blkpart.c",
                  "src/kernel/lib/sha256.c", "src/kernel/lib/fmt.c"],
    "ntfs_int21": ["tests/host/dos/ntfs_int21_test.c", *FS, "src/kernel/vm/dos_file.c",
                   "src/kernel/vm/dos_file_volume.c", "src/kernel/vm/dos_unified.c", "src/kernel/vm/dos_unified_ifs.c"],
    "kernel32_ntfs": ["tests/host/win32/kernel32_ntfs.c", "tests/host/proc/signal_legacy.c",
                      "tests/host/proc/desktop_legacy.c", *FS, "src/kernel/fs/iso9660.c", "tests/host/fs/fake.c",
                      "src/kernel/probes/f2_probes_files.c"],
}
EXTRA = {"kernel32_ntfs": ["-Wl,--wrap=cache_reserve"]}


def pattern(off, n, seed):
    return bytes(((o * 131 + seed) & 0xff) for o in range(off, off + n))


def sparse_file(img, name, writes):
    """libntfs-3g writes leave holes: a sparse $DATA and FILE_ATTRIBUTE_SPARSE_FILE."""
    import ctypes as C
    host = FIX.HostNtfs(str(img))
    try:
        root = host.inode("/"); utf = C.create_string_buffer(name.encode("utf-16le"))
        p = host.lib.ntfs_create(root, 0, utf, len(name), 0o100000); assert p
        a = host.lib.ntfs_attr_open(p, 0x80, None, 0); assert a
        for off, data in writes:
            assert host.lib.ntfs_attr_pwrite(a, off, len(data), C.c_char_p(data)) == len(data)
        host.lib.ntfs_attr_close(a); host.lib.ntfs_inode_close(p); host.lib.ntfs_inode_close(root)
    finally: host.close()


def extract(disk, volume):
    """The NTFS partition of an FIX.disk_image disk (LBA 2048) as a volume file."""
    with open(disk, "rb") as src, open(volume, "wb") as dst:
        src.seek(2048 * 512)
        shutil.copyfileobj(src, dst)


def opaque_entries(volume):
    """fx-ntfsbeta round 2: what Windows 2000/XP leave on a volume that
    CiukiOS lists but never opens for its content: /Opaque/secret.doc,
    encrypted by EFS (flag 0x4000 in $STANDARD_INFORMATION, on its $DATA and
    in the index copy), /Opaque/Junction (IO_REPARSE_TAG_MOUNT_POINT to
    /Opaque/Target) and /Opaque/link.txt (IO_REPARSE_TAG_SYMLINK to
    Target\\kept.txt), each with its $Extend\\$Reparse entry (libntfs-3g)."""
    rc, out, err = RW.Harness.run(volume, "mkdir", "/Opaque", "mkdir", "/Opaque/Target",
                                  "create", "/Opaque/Target/kept.txt", "write", "/Opaque/Target/kept.txt", 0, 700, 5,
                                  "create", "/Opaque/secret.doc", "write", "/Opaque/secret.doc", 0, 30000, 1,
                                  "mkdir", "/Opaque/Junction", "create", "/Opaque/link.txt")
    assert rc == 0, out[-1000:] + err[-1000:]
    api = RW.ExtendApi(volume)
    try:
        api.junction("/Opaque/Junction", "E:\\Opaque\\Target"); api.symlink("/Opaque/link.txt", "Target\\kept.txt")
    finally: api.close()
    number = RW.inode_of(volume, "/Opaque/secret.doc")
    d = RW.FullLayout(volume)
    try:
        p, a = d.data_attr(number); FIX.put16(p, a + 12, 0x4000)
        s = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x10)
        o = s + FIX.get16(p, s + 20) + 32; FIX.put32(p, o, FIX.get32(p, o) | 0x4000); d.save_record(number, p)
    finally: d.close()
    host = FIX.HostNtfs(str(volume))      # the index copy of the flags, as Windows keeps it
    try:
        f = host.lib.ntfs_inode_update_times; f.argtypes = [C.c_void_p, C.c_int]; f.restype = None
        ni = host.inode("/Opaque/secret.doc"); f(ni, 4); assert host.lib.ntfs_inode_close(ni) == 0
    finally: host.close()
    out = RW.Harness.run(volume, "check")[1]
    assert "LINK /Opaque/secret.doc " in out and "LINK /Opaque/Junction " in out and "LINK /Opaque/link.txt " in out, out[-2000:]


class NtfsWritePaths(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        missing = [t for t in (*RW.TOOLS, "clang") if not shutil.which(t)]
        if missing: raise unittest.SkipTest("missing tools: " + ", ".join(missing))
        OUT.mkdir(parents=True, exist_ok=True)
        RW.Harness.build()
        for name, sources in BUILDS.items():
            subprocess.run([*FLAGS, *EXTRA.get(name, []), *[str(ROOT / s) for s in sources], "-o", str(OUT / name)],
                           check=True)
        # fx-redssys: a private set; fake.c writes the images in place.
        subprocess.run(["python3", str(ROOT / "tests/host/fs/fixtures.py"), "--out", str(OUT / "fat")], check=True, capture_output=True)

    def tearDown(self):
        for p in OUT.glob(f"{self._testMethodName}*"): p.unlink()

    def run_bin(self, name, *args, expect=0):
        p = subprocess.run([str(OUT / name), *map(str, args)], capture_output=True, text=True, env=ENV, timeout=600)
        self.assertNotIn("AddressSanitizer", p.stderr); self.assertNotIn("runtime error", p.stderr)
        if expect is not None: self.assertEqual(p.returncode, expect, p.stdout[-3000:] + p.stderr[-3000:])
        return p

    def ntfs3g_consistent(self, volume, dirty_ok=False):
        p = subprocess.run(["ntfsfix", "-n", str(volume)], capture_output=True, text=True, env=ENV)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        p = subprocess.run(["ntfsresize", "--check", "-f", str(volume)], capture_output=True, text=True, env=ENV)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        if not dirty_ok: self.assertEqual(RW.volume_flags(volume) & 1, 0, "dirty flag left set")
        rc, out, err = RW.Harness.run(volume, "check")
        self.assertIn("OK check 0", out, out[-1500:] + err[-1500:])

    def vfs_disk(self, name, populate=()):
        volume = RW.mkimg(OUT / f"{name}.vol", mib=64)
        for path, n, seed in populate:
            RW.Harness.ok(self, volume, "create", path, "write", path, 0, n, seed)
        disk = OUT / f"{name}.disk"; FIX.disk_image(volume, disk)
        return disk

    # ---- the VFS (Files, the desktop and every native caller) -------------
    def test_media_probe_mutations_and_host_checker(self):
        # The shared probe helper runs in test_ntfs under this script's
        # existing sanitizer policy; no policy changes in the runner tests.
        from tests.host.test_ntfs_runner import probe_records,parsed
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            # fx-ntfsbeta round 2: a journal to replay and a hibernated or
            # cached Windows mount read-only (libntfs-3g's fallback).
            for kind in ("clean","fragmented","names","compressed","dirty","hibernated","recovery","log-hibernated","log-fixup"):
                with self.subTest(kind=kind):
                    item=FIX.qemu_fixture({"kind":kind,"seed":1},Path(folder),0)
                    disk=Path(item["path"]); row=item["oracle"]
                    p=self.run_bin("test_ntfs",disk,"media")
                    records=parsed(probe_records(kind,row)).records
                    actual=[line.split("\t")[1:] for line in p.stdout.splitlines() if line.startswith("P\t")]
                    writable=FIX.writable_fixture(item)
                    self.assertEqual(actual,[[str(i),str(-17 if i==1 else -13 if i>=11 else 0)] for i in range(13)] if writable else [])
                    self.assertIn(f"M\t0\t{int(writable)}\t{row.get('ro_reason','none')}",p.stdout)
                    self.assertEqual(writable,kind in ("clean","fragmented","names","compressed"))
                    # fx-ntfsbeta: case-preserved Unicode names, compression
                    # (4 KiB clusters), FILE_READ_ONLY_VOLUME when read-only.
                    self.assertIn(f"V\t{'16' if writable else '80016'}\t\n",p.stdout)
                    initial=dict(wr_operations=0,wr_bytes=0,flush_operations=0)
                    final=dict(wr_operations=10,wr_bytes=5120,flush_operations=4) if writable else initial.copy()
                    FIX.verify_fixture(item,records,initial,final)
                    if writable:
                        wrong=copy.deepcopy(item); wrong["oracle"]["files"]["/invented"]={"size":0,"sha256":hashlib.sha256(b"").hexdigest()}
                        with self.assertRaises(ValueError): FIX.verify_fixture(wrong,records,initial,final)
                        with self.assertRaises(ValueError): FIX.verify_fixture(item,records,initial,initial)
                        # Actual wrong data must fail with correct records and
                        # positive QMP IO; then restore it to test the prefix.
                        data=disk.read_bytes(); at=data.index(FIX.RW_PAYLOAD)
                        with disk.open("r+b") as stream: stream.seek(at); stream.write(b"X")
                        with self.assertRaises(ValueError): FIX.verify_fixture(item,records,initial,final)
                        with disk.open("r+b") as stream: stream.seek(at); stream.write(FIX.RW_PAYLOAD[:1])
                    else:
                        with self.assertRaises(ValueError): FIX.verify_fixture(item,records,initial,dict(wr_operations=0,wr_bytes=0,flush_operations=1))
                    with disk.open("r+b") as stream: stream.write(b"bad")
                    with self.assertRaises(ValueError): FIX.verify_fixture(item,records,initial,final)
                    self.assertEqual(sorted(p.name for p in Path(folder).iterdir()),["fixture-0.img"])

    def test_vfs_renames_and_deletes_encrypted_files_and_reparse_points(self):
        """fx-ntfsbeta round 2 (fails on 1254b3c26): an EFS-encrypted file, a
        junction and a symbolic link through the VFS (DOS INT 21h, the native
        callers): stat and find answer, the EFS content is refused
        (EOPNOTSUPP), rename and delete work by name, the junction goes with
        rmdir and its target stays; ntfs-3g and the independent checker find
        the volume consistent afterwards. fx-ntfsreparse: the relative
        symbolic link now opens its target (Target\\kept.txt), and the
        junction is followed to "E:\\Opaque\\Target", on a letter nothing
        is mounted on here: path not found (ENOTDIR, DOS error 3)."""
        volume = RW.mkimg(OUT / f"{self._testMethodName}.vol", mib=64)
        opaque_entries(volume)
        disk = OUT / f"{self._testMethodName}.disk"; FIX.disk_image(volume, disk)
        out = self.run_bin("test_ntfs", disk, "opaque").stdout
        rows = {f[1]: f[2:] for f in (l.split("\t") for l in out.splitlines()) if f[0] == "O"}
        self.assertEqual(rows, {"open_efs": ["-95"], "open_link": ["0"], "through_junction": ["-20"],
                                "rename_efs": ["0"], "rename_link": ["0"], "rename_junction": ["0"],
                                "rename_onto_link": ["-17"], "old_name": ["-2"], "delete_junction": ["-13"],
                                "delete_efs": ["0"], "delete_link": ["0"], "rmdir_junction": ["0"],
                                "target": ["0", "700"]}, out[-2000:])
        extract(disk, volume)
        self.ntfs3g_consistent(volume)
        self.assertEqual(RW.CHK.check(volume)[0], [])
        self.assertEqual(RW.listing(volume, "/Opaque"), ["Target"])
        self.assertEqual(RW.listing(volume, "/Opaque/Target"), ["kept.txt"])
        self.assertEqual(RW.cat(volume, "/Opaque/Target/kept.txt"), RW.pattern(0, 700, 5))

    def test_vfs_mutations_read_back_by_ntfs3g(self):
        disk = self.vfs_disk(self._testMethodName)
        out = self.run_bin("test_ntfs", disk, "rw").stdout
        rows = {f[1]: f[2:] for f in (l.split("\t") for l in out.splitlines()) if f[0] == "R"}
        self.assertTrue(out.startswith("M\t0\tntfs\t1\t"), out[:200])
        expect = {"mkdir": "0", "mkdir2": "0", "mkdir_exists": "-17", "create": "0", "overwrite": "0", "gap": "0", "truncate": "0",
                  "readme": "0", "replace": "0", "commit": "0", "movesrc": "0", "rename": "0",
                  "rename_exists": "-17", "attrib": "0", "delete_ro": "-13", "open_ro": "-13", "times": "0",
                  "doomed": "0", "delete": "0", "rmdir_full": "-39", "mkdir3": "0", "rmdir": "0",
                  "delete_open": "-16", "find": "1", "flush": "0"}
        for key, value in expect.items(): self.assertEqual(rows[key][0], value, key)
        self.assertEqual(rows["stat_attr"], ["0", "3"])
        self.assertEqual(rows["free"], ["0", "1", "4096"])
        volume = OUT / f"{self._testMethodName}.check"; extract(disk, volume)
        self.ntfs3g_consistent(volume)
        save = pattern(0, 4000, 1) + pattern(4000, 3000, 2) + pattern(7000, 63000, 1)
        want = {"/Program Files/Game/Saved Game 01.sav": save, "/SPARSE.DAT": bytes(50000) + pattern(50000, 10, 3),
                "/README.TXT": pattern(0, 20, 5), "/Program Files/moved.txt": pattern(0, 300, 6)}
        for path, data in want.items():
            self.assertEqual(RW.cat(volume, path), data, path)
            self.assertIn(f"F\t{path}\t0\t{len(data)}\t{hashlib.sha256(data).hexdigest()}", out)
        self.assertEqual(RW.listing(volume, "/"), ["Program Files", "README.TXT", "SPARSE.DAT"])
        self.assertEqual(RW.listing(volume, "/Program Files"), ["Game", "moved.txt"])
        dos = subprocess.run(["ntfsls", "-x", "-p", "/Program Files/Game", str(volume)], capture_output=True, text=True).stdout
        self.assertIn("SAVEDG~1.SAV", dos)                         # generated 8.3 alias
        info = subprocess.run(["ntfsinfo", "-F", "/Program Files/moved.txt", str(volume)], capture_output=True, text=True).stdout
        self.assertIn("READONLY HIDDEN", info)
        info = subprocess.run(["ntfsinfo", "-F", "/SPARSE.DAT", str(volume)], capture_output=True, text=True).stdout
        self.assertIn("File Altered Time:\t Tue Mar  4 05:06:14 2003 UTC", info)
        self.assertEqual(set(RW.log_bytes(volume)), {0xff})

    def test_read_only_fallbacks_are_logged_and_write_nothing(self):
        disk = self.vfs_disk(self._testMethodName + "-noflush")
        digest = FIX.sha(disk)
        p = self.run_bin("test_ntfs", disk, "rw", "noflush", expect=3)
        self.assertIn("M\t0\tntfs\t0\tntfs_device_flush_unqualified", p.stdout)
        self.assertIn("[ntfs] mount: read-only reason=ntfs_device_flush_unqualified", p.stderr)
        self.assertEqual(FIX.sha(disk), digest)
        volume = RW.mkimg(OUT / f"{self._testMethodName}-dirty.vol", mib=64)
        d = FIX.Layout(volume); p_, a = d.data_attr(3, 0x70)
        FIX.put16(p_, a + FIX.get16(p_, a + 20) + 10, 1); d.save_record(3, p_); d.close()
        disk = OUT / f"{self._testMethodName}-dirty.disk"; FIX.disk_image(volume, disk); digest = FIX.sha(disk)
        p = self.run_bin("test_ntfs", disk, "rw", expect=3)
        self.assertIn("M\t0\tntfs\t0\tntfs_dirty", p.stdout)
        self.assertEqual(FIX.sha(disk), digest)

    def test_vfs_power_cut_behind_the_write_back_cache(self):
        keep = [("/keep/a.bin", 70000, 1), ("/keep/b.txt", 300, 2), ("/c.dat", 9000, 3)]
        base = self.vfs_disk(self._testMethodName + "-base", populate=[])
        volume = OUT / f"{self._testMethodName}-base.vol"
        RW.Harness.ok(self, volume, "mkdir", "/keep", *[x for p, n, s in keep for x in ("create", p, "write", p, 0, n, s)])
        FIX.disk_image(volume, base)
        before = {p: RW.cat(volume, p) for p, _, _ in keep}
        work = OUT / f"{self._testMethodName}-work.disk"
        shutil.copyfile(base, work)
        out = self.run_bin("test_ntfs", work, "rw").stdout
        total = int(out.split("requests=")[1].split()[0])
        self.assertGreater(total, 50)   # round 3 batches allocation: about 94 requests
        step = int(os.environ.get("NTFSW_CUT_STEP", "7"))
        checked = repaired = 0
        check = OUT / f"{self._testMethodName}.check"
        for n in sorted(set(range(1, total + 1, step)) | {total}):
            subprocess.run(["cp", "--reflink=auto", "--sparse=always", str(base), str(work)], check=True)
            self.run_bin("test_ntfs", work, "rw", n, expect=None)
            extract(work, check); where = f"cut at request {n}"
            if RW.volume_flags(check) & 1 == 0:
                # Nothing reached the disk, or the cut hit after the final flush.
                self.assertIn(RW.cat(check, "/keep/b.txt"), (before["/keep/b.txt"],), where)
            if RW.cat(check, "/keep/b.txt") is None:
                p = subprocess.run(["ntfsfix", "-n", str(check)], capture_output=True, text=True)
                self.assertIn("$MFTMirr does not match $MFT", p.stdout + p.stderr, where)
                subprocess.run(["ntfsfix", str(check)], capture_output=True); repaired += 1
            for path, data in before.items(): self.assertEqual(RW.cat(check, path), data, f"{where}: {path}")
            rc, out, err = RW.Harness.run(check, "check")
            self.assertIn("OK check 0", out, f"{where}: {out[-800:]}")
            checked += 1
        self.assertGreater(checked, 10)
        self.assertLessEqual(repaired, 3)

    def test_small_appends_through_the_vfs_batch_their_flushes(self):
        """Round 3 regression: 1 MiB of 512-byte appends through the VFS.
        The round-2 engine flushed the device at every cluster allocation
        (2047 flushes here, 15 now); allocation is now batched and ordered by
        one barrier per transaction."""
        disk = self.vfs_disk(self._testMethodName)
        out = self.run_bin("test_ntfs", disk, "appends").stdout
        flushes = int(out.split("flushes=")[1].split()[0])
        print(f"\n{self._testMethodName}: {flushes} device flushes for 1 MiB in 512-byte appends")
        self.assertLessEqual(flushes, 40)
        volume = OUT / f"{self._testMethodName}.check"; extract(disk, volume)
        self.ntfs3g_consistent(volume)
        self.assertEqual(RW.cat(volume, "/APPEND.LOG"), pattern(0, 1 << 20, 9))

    # ---- DOS INT 21h ------------------------------------------------------
    def test_dos_int21_file_services(self):
        volume = RW.mkimg(OUT / f"{self._testMethodName}.vol", mib=64)
        p = self.run_bin("ntfs_int21", volume)
        self.assertIn("PASS fx-bc-ntfsw DOS INT 21h", p.stdout)
        self.ntfs3g_consistent(volume)
        slot1 = bytearray(pattern(0, 50000, 1)); slot1[1000:1100] = pattern(1000, 100, 2)
        self.assertEqual(RW.cat(volume, "/SAVEGAME/SLOT1.DAT"), bytes(slot1))
        self.assertEqual(RW.cat(volume, "/SAVEGAME/SLOT2.DAT"), pattern(0, 300, 3))
        self.assertEqual(RW.cat(volume, "/EXTENDED.DAT"), pattern(0, 700, 4))
        self.assertEqual(RW.cat(volume, "/Long Directory Name/Saved Game With Long Name.sav"), b"long")  # rewritten through SAVEDG~1.SAV
        self.assertEqual(RW.listing(volume, "/"), ["EXTENDED.DAT", "Long Directory LFN", "Long Directory Name", "SAVEGAME"])
        # Round 3: the LFN functions (71xxh) through the unified IFS.
        self.assertEqual(RW.listing(volume, "/Long Directory LFN"), ["Renamed Long File.txt"])
        self.assertEqual(RW.cat(volume, "/Long Directory LFN/Renamed Long File.txt"), pattern(0, 600, 7))
        info = subprocess.run(["ntfsinfo", "-F", "/Long Directory LFN/Renamed Long File.txt", str(volume)],
                              capture_output=True, text=True).stdout
        self.assertIn("File Altered Time:\t Sat Feb  3 11:18:52 2001 UTC", info)
        self.assertIn("File attributes:\t ARCHIVE (0x00000020)", info)
        info = subprocess.run(["ntfsinfo", "-F", "/SAVEGAME/SLOT1.DAT", str(volume)], capture_output=True, text=True).stdout
        self.assertIn("File Altered Time:\t Fri Dec 31 10:20:30 1999 UTC", info)
        self.assertIn("File attributes:\t ARCHIVE (0x00000020)", info)

    # ---- Win32 --------------------------------------------------------------
    def test_win32_file_services(self):
        system = OUT / f"{self._testMethodName}-c.img"
        subprocess.run(["cp", "--sparse=always", str(OUT / "fat" / "fat32.img"), str(system)], check=True)
        volume = RW.mkimg(OUT / f"{self._testMethodName}-e.vol", mib=64)
        # fx-ntfswrite round 4: a sparse file of libntfs-3g (two islands of
        # one cluster each in 1 MiB): FILE_ATTRIBUTE_SPARSE_FILE.
        sparse_file(volume, "sparse.bin", ((70000, b"x" * 100), ((1 << 20) - 3, b"end")))
        # fx-ntfsbeta: the label ntfs-3g's ntfslabel writes ($VOLUME_NAME).
        subprocess.run(["ntfslabel", "-f", str(volume), "Ciuki Giochi è"], check=True, capture_output=True)
        opaque_entries(volume)
        p = self.run_bin("kernel32_ntfs", system, volume)
        self.assertIn("PASS fx-bc-ntfsw Win32", p.stdout)
        self.assertIn("PASS fx-ntfsbeta Win32 NTFS volume label and filesystem flags", p.stdout)
        # fx-ntfsbeta round 2: the label set through the media label request,
        # as ntfs-3g reads it.
        self.assertIn("PASS fx-ntfsbeta round 2 Win32 NTFS SetVolumeLabel", p.stdout)
        label = subprocess.run(["ntfslabel", str(volume)], capture_output=True, text=True,
                               env={**os.environ, "LC_ALL": "C.UTF-8"})
        self.assertEqual((label.returncode, label.stdout.rstrip("\n")), (0, "CiukiOS 🐶 Giochi è"))
        self.assertIn("PASS fx-ntfswrite round 4 Win32 FSCTL_GET/SET_COMPRESSION", p.stdout)
        self.assertIn("PASS fx-gap61 w32r4 NTFS change notification", p.stdout)
        self.assertIn("PASS fx-ntfsbeta round 2 Win32 EFS file, junction and symbolic link", p.stdout)
        self.ntfs3g_consistent(volume)
        # fx-ntfsbeta round 2: the independent checker (no $Extend\\$Reparse
        # entry of a deleted link left, every index and bitmap consistent).
        self.assertEqual(RW.CHK.check(volume)[0], [])
        self.assertEqual(RW.cat(volume, "/Games/Half-Life Demo/config settings.cfg"), pattern(0, 150000, 1))
        self.assertEqual(RW.cat(volume, "/log.txt"), b"line1\nline2\n")
        self.assertEqual(RW.cat(volume, "/Readme First.txt"), b"replaced")
        self.assertEqual(RW.listing(volume, "/"), ["Games", "Readme First.txt", "log.txt", "shared.dat", "sparse.bin"])
        # Round 4: compressed through FSCTL_SET_COMPRESSION, read by ntfs-3g.
        text = (b"CiukiOS compresses NTFS files as Windows XP does. " * 6000)[:300000]
        self.assertEqual(RW.cat(volume, "/Games/Packed/text.bin"), text)
        info = subprocess.run(["ntfsinfo", "-F", "/Games/Packed/text.bin", str(volume)], capture_output=True, text=True).stdout
        self.assertIn("COMPRESSED", info)
        self.assertEqual(RW.cat(volume, "/Games/Packed/new.txt"), text[:7000])
        # Round 3: written alternately through Win32 and a DOS-side handle, then cut by SetEndOfFile.
        self.assertEqual(RW.cat(volume, "/shared.dat"), pattern(0, 4096, 1))
        info = subprocess.run(["ntfsinfo", "-F", "/log.txt", str(volume)], capture_output=True, text=True).stdout
        self.assertIn("File Creation Time:\t Thu May  6 07:08:18 2004 UTC", info)
        self.assertIn("File Altered Time:\t Tue Oct 11 12:13:28 2005 UTC", info)
        info = subprocess.run(["ntfsinfo", "-F", "/Readme First.txt", str(volume)], capture_output=True, text=True).stdout
        self.assertIn("HIDDEN ARCHIVE (0x00000022)", info)


if __name__ == "__main__":
    unittest.main()

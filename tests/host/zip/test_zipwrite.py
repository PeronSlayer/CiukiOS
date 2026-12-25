"""fx-explorerperf round 5: writable compressed (zipped) folders (apps/files/zip_write.inc). zipwrite_test.c edits
real archives with the production writer under ASan, UBSan and LSan; every archive it leaves is then read here by
Python's zipfile, an independent reader: CRC-32 of every member (testzip), names, contents, flags and the PKWARE
APPNOTE.TXT records the writer promises (no data descriptor, EFS bit for UTF-8 names, Zip64 end records only when
needed, the Info-ZIP extended timestamp of an added file, comments kept, the Unicode Path field of a renamed member
dropped)."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE))
import zipfixtures as zf  # noqa: E402

NESTED = {"A/": b"", "A/B/c.txt": b"deep c\n", "A/d.txt": b"d", "E/f.txt": b"implied folder", "g.txt": b"g" * 200,
          "H/": b"", "Mixed/Case.TXT": b"case", "A/B/": b""}


def fixtures(folder):
    Entry = zf.Entry
    stamp = zf.extra_timestamp(1103980454)
    nested = [Entry(n, d, is_dir=n.endswith("/"), extra=stamp if n == "A/B/c.txt" else b"") for n, d in NESTED.items()]
    (folder / "nested.zip").write_bytes(zf.build(nested))
    old = b"old name.txt"
    upath = struct.pack("<HHBI", 0x7075, 5 + len(old), 1, zf.crc32(old)) + old   # APPNOTE 4.6.9
    (folder / "unicode.zip").write_bytes(zf.build([Entry("old name.txt", b"unicode path", extra=upath)]))
    (folder / "descriptor.zip").write_bytes(zf.build([Entry("streamed.txt", b"streamed " * 50, descriptor=True),
                                                      Entry("plain.txt", b"plain")]))
    (folder / "empty.zip").write_bytes(zf.empty_archive())
    (folder / "flat.zip").write_bytes(zf.build([Entry("FILE%04d.TXT" % i, b"flat %04d\n" % i, method=0) for i in range(4000)]))
    z64 = [Entry("D%d/S%d/F%d%d.TXT" % (a, b, b, c), ("zip64 F%d%d\n" % (b, c)).encode(), zip64=True)
           for a in range(3) for b in range(2) for c in range(2)]
    (folder / "zip64.zip").write_bytes(zf.build(z64, zip64_eocd=True))
    with zipfile.ZipFile(folder / "comment.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.comment = b"archive comment kept"
        info = zipfile.ZipInfo("keep.txt", (2004, 12, 25, 13, 14, 30)); info.comment = b"member comment kept"
        z.writestr(info, b"keep me")
        z.writestr(zipfile.ZipInfo("drop.txt", (2004, 12, 25, 13, 14, 30)), b"drop me")
    with zipfile.ZipFile(folder / "many.zip", "w", zipfile.ZIP_STORED) as z:
        for i in range(70000):
            z.writestr(zipfile.ZipInfo("M%05d.TXT" % i, (2004, 12, 25, 13, 14, 30)), b"m%05d" % i)
    big = bytes((i * 7919 + (i >> 8)) & 0xFF for i in range(2 << 20))
    (folder / "big.zip").write_bytes(zf.build([Entry("big.bin", big, method=0), Entry("small.txt", b"small")]))
    (folder / "stub.zip").write_bytes(zf.build([Entry("inner.txt", b"inner")], stub=b"MZ" + bytes(510)))
    (folder / "encrypted.zip").write_bytes(zf.build([Entry("secret", b"x", password=b"pw")]))
    # round 6: names in the OEM code page (IBM 437, no bit 11, as Windows XP wrote them) beside a UTF-8 one (bit 11)
    (folder / "oem.zip").write_bytes(zf.build([Entry("Caffè.txt".encode("cp437"), b"oem file", utf8=False),
                                               Entry("Città/".encode("cp437"), b"", is_dir=True, utf8=False),
                                               Entry("Città/più.txt".encode("cp437"), b"oem member", utf8=False),
                                               Entry("日本.txt", b"utf-8 member", utf8=True)]))
    # round 6: traditional PKWARE encryption (APPNOTE 6.1), one member with a data descriptor (its check byte is its time's)
    (folder / "protected.zip").write_bytes(zf.build([Entry("secret.txt", b"secret text " * 20, password=b"pw"),
                                                     Entry("streamed.txt", b"streamed secret " * 30, password=b"pw", descriptor=True),
                                                     Entry("plain.txt", b"plain"), Entry("Dir/", b"", is_dir=True)]))


def records(path):
    """(local flags, local extra, central flags, central extra) per name, from the raw records."""
    data = Path(path).read_bytes(); out = {}
    with zipfile.ZipFile(path) as z:
        for info in z.infolist():
            at = info.header_offset
            sig, _, lflags, _, _, _, _, _, _, nl, ml = struct.unpack_from("<IHHHHHIIIHH", data, at)
            assert sig == 0x04034B50
            out[info.filename] = (lflags, data[at + 30 + nl:at + 30 + nl + ml], info.flag_bits, info.extra)
    return out


def ids(extra):
    found, at = [], 0
    while at + 4 <= len(extra):
        i, n = struct.unpack_from("<HH", extra, at); found.append(i); at += 4 + n
    return found


def field(extra, wanted):
    at = 0
    while at + 4 <= len(extra):
        i, n = struct.unpack_from("<HH", extra, at)
        if i == wanted:
            return extra[at + 4:at + 4 + n]
        at += 4 + n
    return None


class ZipWriteTests(unittest.TestCase):
    def check_archive(self, path, names=None):
        with zipfile.ZipFile(path) as z:
            self.assertIsNone(z.testzip(), path.name)
            got = set(z.namelist())
            self.assertEqual(len(got), len(z.namelist()), f"{path.name}: duplicate names")
            if names is not None:
                self.assertEqual(got, set(names), path.name)
            for info in z.infolist():
                self.assertFalse(info.flag_bits & 8, f"{path.name} {info.filename}: a data descriptor was written")
            return z

    def read(self, path, name):
        with zipfile.ZipFile(path) as z:
            return z.read(name)

    def test_write(self):
        (ROOT / "build/host").mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="zipwrite-", dir=ROOT / "build/host") as temp:
            folder = Path(temp)
            data = folder / "fixtures"; data.mkdir(); fixtures(data)
            scratch = folder / "scratch"; scratch.mkdir()
            out = folder / "out"; out.mkdir()
            tool = folder / "zipwrite"
            sources = [HERE / "zipwrite_test.c", ROOT / "apps/files/zip.c", ROOT / "apps/files/model.c", ROOT / "apps/files/vfs.c",
                       ROOT / "apps/files/smb_client.c", *sorted((ROOT / "sdk/libzip").glob("*.c"))]
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-D_DEFAULT_SOURCE", "-DUSE_FILE32API", "-I", str(ROOT / "src/kernel/include"), "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined", *map(str, sources), "-lpthread", "-o", str(tool)], check=True, timeout=900)
            env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", TZ="UTC")
            p = subprocess.run(["nice", "-n", "19", str(tool), str(data), str(scratch), str(out)], env=env, capture_output=True, text=True, timeout=900)
            print(p.stdout[-20000:], end="")
            self.assertEqual(p.returncode, 0, p.stdout[-20000:] + p.stderr[-6000:])
            self.assertIn("PASS zip write", p.stdout)

            nested = set(NESTED)
            self.check_archive(out / "del_file.zip", nested - {"A/d.txt"})
            for name in nested - {"A/d.txt"}:
                self.assertEqual(self.read(out / "del_file.zip", name), NESTED[name], name)
            self.check_archive(out / "del_implied.zip", (nested - {"E/f.txt"}) | {"E/"})
            self.check_archive(out / "del_folder.zip", {"E/f.txt", "H/", "Mixed/Case.TXT"})
            self.check_archive(out / "ren_file.zip", (nested - {"g.txt"}) | {"Renamed.txt"})
            self.assertEqual(self.read(out / "ren_file.zip", "Renamed.txt"), b"g" * 200)
            self.check_archive(out / "ren_folder.zip", {n.replace("A/", "Alpha/", 1) if n.startswith("A/") else n for n in nested})
            self.assertEqual(self.read(out / "ren_folder.zip", "Alpha/B/c.txt"), b"deep c\n")
            self.check_archive(out / "ren_implied.zip", (nested - {"E/f.txt"}) | {"Echo/f.txt"})
            self.check_archive(out / "ren_case.zip", (nested - {"g.txt"}) | {"G.TXT"})
            self.assertEqual((out / "ren_same.zip").read_bytes(), (data / "nested.zip").read_bytes())
            self.check_archive(out / "ren_unicode.zip", {"nuovo è.txt"})
            lflags, lextra, cflags, cextra = records(out / "ren_unicode.zip")["nuovo è.txt"]
            self.assertFalse(lflags & 0x800 or cflags & 0x800, "round 6: a name code page 437 holds is written in it, without bit 11")
            self.assertNotIn(0x7075, ids(lextra) + ids(cextra), "the old Unicode Path field (APPNOTE 4.6.9) is dropped")
            self.check_archive(out / "descriptor.zip", {"kept.txt", "plain.txt"})
            self.assertEqual(self.read(out / "descriptor.zip", "kept.txt"), b"streamed " * 50)
            self.check_archive(out / "mkdir.zip", nested | {"A/New Folder/"})
            with zipfile.ZipFile(out / "mkdir.zip") as z:
                info = z.getinfo("A/New Folder/")
                self.assertTrue(info.is_dir() and info.external_attr & 0x10 and info.compress_type == 0)

            disk = scratch / "src"
            added = {"notes.txt", "empty.txt", "Caffè.txt", "Tree/", "Tree/inner.txt", "Tree/Deep/", "Tree/Deep/leaf.bin", "Tree/Empty/"}
            self.check_archive(out / "add_root.zip", nested | added)
            for name in added:
                if not name.endswith("/"):
                    self.assertEqual(self.read(out / "add_root.zip", name), (disk / name).read_bytes(), name)
            with zipfile.ZipFile(out / "add_root.zip") as z:
                notes = z.getinfo("notes.txt")
                self.assertEqual(notes.date_time, (2004, 12, 25, 13, 14, 14), "MS-DOS local time (APPNOTE 4.4.6), TZ=UTC")
                self.assertEqual(notes.compress_type, zipfile.ZIP_DEFLATED)
                self.assertEqual(notes.external_attr, 0x20); self.assertEqual(notes.create_version, 20)
                self.assertEqual(z.getinfo("Tree/").external_attr, 0x10)
                # round 6 (lead decision 4): the OEM code page (437 here) when the name is representable, no bit 11
                self.assertFalse(z.getinfo("Caffè.txt").flag_bits & 0x800)
            rec = records(out / "add_root.zip")["notes.txt"]
            self.assertIn(0x5455, ids(rec[1])); self.assertIn(0x5455, ids(rec[3]))
            for extra in (rec[1], rec[3]):
                self.assertEqual(field(extra, 0x5455), struct.pack("<BI", 1, 1103980454), "the extended timestamp holds the UTC time")
            self.check_archive(out / "add_sub.zip", nested | {"A/B/notes.txt"})
            self.check_archive(out / "add_replace.zip", nested)
            self.assertEqual(self.read(out / "add_replace.zip", "g.txt"), b"replacement g\n")
            self.check_archive(out / "add_merge.zip", nested | {"A/fresh.txt", "A/B/also.txt"})
            self.check_archive(out / "add_move.zip", nested | {"Moving/", "Moving/one.txt"})
            self.assertFalse((scratch / "moved" / "Moving").exists())
            self.check_archive(out / "created.zip", {"notes.txt", "Tree/", "Tree/inner.txt", "Tree/Deep/", "Tree/Deep/leaf.bin", "Tree/Empty/"})
            self.check_archive(out / "empty_new.zip", {"notes.txt"})
            self.assertEqual((out / "cancel.zip").read_bytes(), (data / "flat.zip").read_bytes())
            self.assertEqual((out / "full.zip").read_bytes(), (data / "big.zip").read_bytes())
            z64 = {"D%d/S%d/F%d%d.TXT" % (a, b, b, c) for a in range(3) for b in range(2) for c in range(2)}
            self.check_archive(out / "zip64.zip", z64 - {"D0/S0/F00.TXT"})
            raw = (out / "zip64.zip").read_bytes()
            self.assertNotIn(struct.pack("<I", 0x06064B50), raw[-200:], "no Zip64 end record when nothing needs it (APPNOTE 4.3.14)")
            with zipfile.ZipFile(out / "comment.zip") as z:
                self.assertIsNone(z.testzip()); self.assertEqual(z.namelist(), ["keep.txt"])
                self.assertEqual(z.comment, b"archive comment kept"); self.assertEqual(z.getinfo("keep.txt").comment, b"member comment kept")
            with zipfile.ZipFile(out / "many.zip") as z:
                self.assertEqual(len(z.namelist()), 69999); self.assertNotIn("M00000.TXT", z.namelist())
                self.assertEqual(z.read("M69999.TXT"), b"m69999")
            raw = (out / "many.zip").read_bytes()
            eocd = raw.rindex(struct.pack("<I", 0x06054B50))
            self.assertEqual(struct.unpack_from("<H", raw, eocd + 10)[0], 0xFFFF, "the 16-bit count is saturated (APPNOTE 4.4.1.4)")
            self.assertEqual(struct.unpack_from("<I", raw, eocd - 20)[0], 0x07064B50, "the Zip64 locator precedes it (APPNOTE 4.3.15)")
            self.check_archive(out / "flat.zip", {"FILE%04d.TXT" % i for i in range(4000)} - {"FILE2000.TXT"})
            self.check_archive(out / "index.zip", nested | {"Fresh/"})
            self.round6(data, out)
            leftovers = [p.name for p in out.iterdir() if p.name.startswith("~ZW")]
            self.assertEqual(leftovers, [], "no temporary archive is left")

    def raw_names(self, path):
        """name bytes and flags of every central record (the bytes the writer wrote, before any decoding)"""
        data = Path(path).read_bytes(); out = {}
        with zipfile.ZipFile(path) as z:
            for info in z.infolist():
                at = info.header_offset
                nl = struct.unpack_from("<H", data, at + 26)[0]
                out[info.filename] = (data[at + 30:at + 30 + nl], info.flag_bits)
        return out

    def round6(self, data, out):
        nested = set(NESTED)
        # names (lead decision 4): code page 437 or 850 without bit 11 when representable, UTF-8 with bit 11 otherwise
        names = self.raw_names(out / "names437.zip")
        self.assertEqual(names["Più è.txt"], ("Più è.txt".encode("cp437"), names["Più è.txt"][1]))
        self.assertFalse(names["Più è.txt"][1] & 0x800, "IBM 437 name, no bit 11")
        self.assertEqual(names["Prezzo €.txt"][0], "Prezzo €.txt".encode("utf-8"))
        self.assertTrue(names["Prezzo €.txt"][1] & 0x800, "the euro sign is not in 437: UTF-8 with bit 11 (APPNOTE 4.4.4)")
        with zipfile.ZipFile(out / "names850.zip") as z:
            info = [i for i in z.infolist() if i.filename not in nested][0]
            self.assertFalse(info.flag_bits & 0x800)
            raw = self.raw_names(out / "names850.zip")[info.filename][0]
            self.assertEqual(raw.decode("cp850"), "Søren.txt", "an Italian system writes code page 850")
        self.check_archive(out / "oem_read.zip")
        raw = {n.decode("cp437") if not f & 0x800 else n.decode("utf-8"): f for n, f in self.raw_names(out / "oem_read.zip").values()}
        self.assertIn("Tè.txt", raw); self.assertIn("日本.txt", raw); self.assertTrue(raw["日本.txt"] & 0x800)
        # the replace question (lead decision 5)
        self.check_archive(out / "ask_no_yes.zip", nested)
        self.assertEqual(self.read(out / "ask_no_yes.zip", "g.txt"), b"g" * 200, "No kept g.txt")
        self.assertEqual(self.read(out / "ask_no_yes.zip", "A/d.txt"), b"new d\n", "Yes replaced A/d.txt")
        self.check_archive(out / "ask_all.zip", nested)
        self.assertEqual(self.read(out / "ask_all.zip", "g.txt"), b"new g\n")
        self.assertEqual((out / "ask_cancel.zip").read_bytes(), (data / "nested.zip").read_bytes())
        self.assertEqual((out / "ask_folder_no.zip").read_bytes(), (data / "nested.zip").read_bytes())
        # moves and copies inside the archive
        self.check_archive(out / "rel_file.zip", (nested - {"g.txt"}) | {"A/g.txt"})
        self.assertEqual(self.read(out / "rel_file.zip", "A/g.txt"), b"g" * 200)
        self.check_archive(out / "rel_folder.zip", (nested - {"E/f.txt"}) | {"H/E/f.txt"})
        self.check_archive(out / "rel_out.zip", (nested - {"E/f.txt", "A/B/", "A/B/c.txt"}) | {"f.txt", "B/", "B/c.txt", "E/"})
        self.check_archive(out / "rel_copy.zip", nested | {"H/B/", "H/B/c.txt"})
        self.assertEqual(self.read(out / "rel_copy.zip", "H/B/c.txt"), b"deep c\n")
        self.check_archive(out / "rel_clash.zip", (nested - {"A/d.txt"}) | {"d.txt"})
        self.assertEqual(self.read(out / "rel_clash.zip", "d.txt"), b"d")
        # Add a Password: every file protected (APPNOTE 6.1), readable with it by an independent reader
        with zipfile.ZipFile(out / "encrypt.zip") as z:
            for info in z.infolist():
                if info.is_dir():
                    self.assertFalse(info.flag_bits & 1); continue
                self.assertTrue(info.flag_bits & 1, info.filename)
                self.assertFalse(info.flag_bits & 8, info.filename)
                with self.assertRaises(RuntimeError):
                    z.read(info.filename)
                self.assertEqual(z.read(info.filename, pwd=b"Ciuki"), NESTED[info.filename], info.filename)
        self.assertEqual((out / "decrypt_wrong.zip").read_bytes(), (out / "encrypt.zip").read_bytes())
        z = self.check_archive(out / "decrypt.zip", nested)
        with zipfile.ZipFile(out / "decrypt.zip") as z:
            for info in z.infolist():
                self.assertFalse(info.flag_bits & 1); self.assertEqual(z.read(info.filename), NESTED[info.filename])
        with zipfile.ZipFile(out / "protected_delete.zip") as z:
            self.assertEqual(set(z.namelist()), {"secret.txt", "streamed.txt", "Dir/"})
            self.assertEqual(z.read("secret.txt", pwd=b"pw"), b"secret text " * 20)
            self.assertEqual(z.read("streamed.txt", pwd=b"pw"), b"streamed secret " * 30)
            self.assertTrue(z.getinfo("streamed.txt").flag_bits & 8, "a kept protected member keeps its data descriptor")
        with zipfile.ZipFile(out / "protected_decrypt.zip") as z:
            self.assertIsNone(z.testzip())
            self.assertEqual(z.read("streamed.txt"), b"streamed secret " * 30)
        # the append: the old archive is a prefix of the new one, which an independent reader takes whole
        old = (data / "flat.zip").read_bytes(); new = (out / "append.zip").read_bytes()
        self.assertEqual(new[:len(old)], old, "the old archive's bytes never change")
        self.check_archive(out / "append.zip", {"FILE%04d.TXT" % i for i in range(4000)} | {"notes.txt"})
        self.assertEqual(self.read(out / "append.zip", "notes.txt"), b"notes from disk\n")
        self.check_archive(out / "append_rewrite.zip", {"FILE%04d.TXT" % i for i in range(4000)} | {"notes.txt"})
        self.assertEqual((out / "append_cancel.zip").read_bytes(), old)
        self.check_archive(out / "append_large.zip", nested | {"large.bin"})


if __name__ == "__main__":
    unittest.main()

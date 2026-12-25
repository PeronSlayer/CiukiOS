"""fx-explorerperf: T23 twin of the owner's Files trial (boot 96): My Computer with fixed, CD-ROM, USB and
floppy drives; cold folders and cached revisits under a changing free space; the owner's 797 MB / 3,997-member
compressed folder (a sparse fixture with the same layout and size), a Zip64 archive and a flat 4,000-member
archive; no settings write for a visit and one, behind, at the close (files_explorerperf_test.c). Round 3: a copy or drag
out of a compressed folder held mid-way (the clipboard's promise, the copy dialog, a Paste waiting elsewhere, Cancel, a
drag begun at once) and the 4,000-row revisits' return trip (compared on the worker, no second repaint).
Built at -O2 without sanitizers, as the guest is; run with nice -n 19. "GAP target" lines are the directive's
goals not met (reported); a "FAIL" line fails the test.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
_spec = importlib.util.spec_from_file_location("explorerperf_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
ICONS = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(ICONS)
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c",
           "apps/libdeskui/menu.c", "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c",
           "apps/libdeskui/textarea.c", "apps/desktop/compositor.c", "apps/desktop/theme.c",
           "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]
SOURCES = ["tests/host/desktop/files_explorerperf_test.c", "apps/files/model.c", "apps/files/transfer.c", "apps/files/vfs.c",
           "apps/files/smb_client.c", *TOOLKIT, "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c",
           "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"]
# round 2: the registry service answers HKCR (file types), built as its own host tests build it (no replay header)
REGISTRY = ["apps/w32srv/" + n + ".c" for n in ("registry", "storage", "defaults", "directory", "protocol", "posix_io")]
OWNER_SIZE = 797 * 1000 * 1000   # the owner's RetroRobaCiuki.zip: 797 MB, 3,997 members


class ZipWriter:
    """A ZIP written member by member (PKWARE APPNOTE.TXT 4.3.7 local header, 4.3.12 central header, 4.3.14-16
    end records, 4.5.3 Zip64 extra field). `gap` leaves a hole after each member, so a sparse file reaches the
    owner's archive size without its bytes; the central directory, as in every ZIP, is at the end."""

    def __init__(self, path, zip64=False):
        self.f = open(path, "wb"); self.zip64 = zip64; self.cd = bytearray(); self.n = 0

    def add(self, name, data=b"", directory=False, gap=0):
        raw = name.encode("utf-8") + (b"/" if directory else b"")
        method = 0 if directory or len(data) < 32 else 8
        body = data
        if method == 8:
            c = zlib.compressobj(6, zlib.DEFLATED, -15); body = c.compress(data) + c.flush()
        crc = zlib.crc32(data) & 0xFFFFFFFF
        offset = self.f.tell(); tm, dt = (13 << 11) | (14 << 5) | 15, ((2004 - 1980) << 9) | (12 << 5) | 25
        ver = 45 if self.zip64 else 20
        if self.zip64:
            lextra = struct.pack("<HHQQ", 1, 16, len(data), len(body)); lcs = lus = 0xFFFFFFFF
        else:
            lextra = b""; lcs, lus = len(body), len(data)
        self.f.write(struct.pack("<IHHHHHIIIHH", 0x04034B50, ver, 0, method, tm, dt, crc, lcs, lus, len(raw), len(lextra)))
        self.f.write(raw + lextra + body)
        if gap: self.f.seek(gap, os.SEEK_CUR)
        attr = (0o040755 << 16) | 0x10 if directory else (0o100644 << 16)
        if self.zip64:
            cextra = struct.pack("<HHQQQ", 1, 24, len(data), len(body), offset); ccs = cus = coff = 0xFFFFFFFF
        else:
            cextra = b""; ccs, cus, coff = len(body), len(data), offset
        self.cd += struct.pack("<IHHHHHHIIIHHHHHII", 0x02014B50, 0x031E, ver, 0, method, tm, dt, crc, ccs, cus,
                               len(raw), len(cextra), 0, 0, 0, attr, coff) + raw + cextra
        self.n += 1

    def close(self, size=None):
        if size:   # the central directory and end records end the file at `size`
            tail = len(self.cd) + 22 + (56 + 20 if self.zip64 else 0)
            assert self.f.tell() <= size - tail
            self.f.seek(size - tail)
        at = self.f.tell(); self.f.write(self.cd)
        if self.zip64:
            e64 = self.f.tell()
            self.f.write(struct.pack("<IQHHIIQQQQ", 0x06064B50, 44, 45, 45, 0, 0, self.n, self.n, len(self.cd), at))
            self.f.write(struct.pack("<IIQI", 0x07064B50, 0, e64, 1))
            self.f.write(struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, 0xFFFF, 0xFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0))
        else:
            self.f.write(struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, self.n, self.n, len(self.cd), at, 0))
        self.f.close()


def owner_archive(path, size=OWNER_SIZE):
    """4 top folders x 9 collections x 10 games x 10 files, with their directory entries (400), less 3 files:
    3,997 members, folders of 4 to 10 rows, 797 MB (sparse; `size` makes a smaller copy for a QEMU image)."""
    z = ZipWriter(path); files = []
    for top in ("DOS", "Windows", "Amiga", "Musica"):
        z.add(top, directory=True)
        for c in range(1, 10):
            z.add("%s/Collection %02d" % (top, c), directory=True)
            for g in range(1, 11):
                game = (c - 1) * 40 + g + ("DOS", "Windows", "Amiga", "Musica").index(top) * 10
                z.add("%s/Collection %02d/Game %03d" % (top, c, game), directory=True)
                for f in range(1, 11):
                    files.append(("%s/Collection %02d/Game %03d/FILE%02d.TXT" % (top, c, game, f), ("Ciuki %s %02d %03d %02d\r\n" % (top, c, game, f)).encode()))
    files = files[:-3]
    gap = (size - 4 * 1024 * 1024) // len(files)
    for name, data in files:
        z.add(name, data, gap=gap)
    z.close(size=size)
    return 400 + len(files)


def zip64_archive(path):
    z = ZipWriter(path, zip64=True)
    for a in range(10):
        for b in range(10):
            for c in range(10):
                n = a * 100 + b * 10 + c
                z.add("Folder %02d/Sub %02d/ITEM%03d.TXT" % (a, b, n), ("zip64 member %03d\r\n" % n).encode())
    z.close()


def flat_archive(path):
    z = ZipWriter(path)
    for i in range(4000):
        z.add("FILE%04d.TXT" % i, ("flat %04d\r\n" % i).encode())
    z.close()


def build_and_run(*args):
    parent = ROOT / "build/host"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="files-explorerperf-", dir=parent) as temp:
        folder = Path(temp)
        documents = folder / "c/Documents"; documents.mkdir(parents=True)
        # A solid 32-bpp ICO is an independent first-frame witness for both
        # mounted drives' AutoRun icons (scaled to 16 and 32 by production).
        bitmap = struct.pack('<IiiHHIIiiII',40,32,64,1,32,0,4096,0,0,0,0)
        bitmap += struct.pack('<I',0xff1795c1)*1024 + bytes(128)
        ico = struct.pack('<HHH',0,1,1) + struct.pack('<BBBBHHII',32,32,0,0,1,32,len(bitmap),22) + bitmap
        for drive in (folder/'c',folder/'c/mnt/d'):
            drive.mkdir(parents=True,exist_ok=True)
            (drive/'drive.ico').write_bytes(ico)
        members = owner_archive(documents / "RetroRobaCiuki.zip")
        assert members == 3997 and (documents / "RetroRobaCiuki.zip").stat().st_size == OWNER_SIZE
        zip64_archive(documents / "zip64.zip"); flat_archive(documents / "flat4000.zip")
        include = folder / "include/ciuki"; include.mkdir(parents=True)
        for header in ("channel.h", "surface.h"):
            shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / header, include / header)
        binary = folder / "files-explorerperf"
        env = dict(os.environ, TMPDIR=temp)
        env.pop("USERPROFILE", None)
        # The ZIP reader and minizip/zlib build as the consumer tests build them (no replay header), one at a time.
        objects = []
        for source in [ROOT / "apps/files/zip.c", *sorted((ROOT / "sdk/libzip").glob("*.c")), *(ROOT / r for r in REGISTRY)]:
            obj = folder / (source.stem + ".zo"); objects.append(str(obj))
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-DUSE_FILE32API",
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "sdk/win32/include"), "-c", str(source), "-o", str(obj)], check=True, env=env)
        # vfs.c asks for _DEFAULT_SOURCE (realpath, fx-isofollow 418b7d720); the forced replay header includes the
        # host headers before it. _XOPEN_SOURCE=700 declares realpath (realpath(3)) and, unlike _DEFAULT_SOURCE on glibc
        # 2.44, leaves _POSIX_C_SOURCE at the 200809L that model.c and transfer.c define themselves.
        subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-D_XOPEN_SOURCE=700", "-D_POSIX_C_SOURCE=200809L",
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                        "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/files"), "-I", str(folder / "include"),
                        "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "sdk/win32/include"), *ICONS.defines(), *(str(ROOT / s) for s in SOURCES), *objects,
                        "-lpthread", "-o", str(binary)], check=True, env=env)
        log = folder / "stderr.log"
        with open(log, "w") as err:
            result = subprocess.run(["nice", "-n", "19", str(binary), temp, *args], env=env, stdout=subprocess.PIPE, stderr=err, text=True, timeout=600)
        records = log.read_text(errors="replace")[-400000:]   # bounded: the [files] records of one window
        with open(log, errors="replace") as lines:   # round 2: the few icon-types / zip-stage records, from the whole log
            special = [l for l in lines if "] icon-types " in l or "] zip-stage " in l or "] paste-wait " in l or "] zip-edit " in l or
                       "] zip-watch " in l][:96]   # round 5: the archive changes and the delete-on-paste watch
        return result, records, "".join(special)


class FilesExplorerPerfTests(unittest.TestCase):
    def test_t23_twin(self):
        result, records, special = build_and_run("--strict")
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout[-6000:] + records[-3000:])
        self.assertIn("PASS explorerperf twin (0 failures)", result.stdout)
        self.assertNotIn("FAIL ", result.stdout)
        # the T23 records: every visit's worker pass wrote nothing; revisits and moves inside archives were cached
        io = re.findall(r"\[files\] folder-io pid=\d+ rows=(\d+) revalidate=([01]) .*? writes=(\d+) syncs=(\d+) renames=(\d+) mkdirs=(\d+) "
                        r"zip_members=(\d+) zip_cached=([01]) zip_reads=(\d+)", records)
        self.assertGreater(len(io), 20, records[-3000:])
        for rows, revalidate, writes, syncs, renames, mkdirs, members, cached, reads in io:
            self.assertEqual((writes, syncs, renames, mkdirs), ("0", "0", "0", "0"), records[-3000:])
        self.assertTrue(any(m == "3997" and c == "0" and int(r) <= 3 for _, _, _, _, _, _, m, c, r in io), records[-3000:])
        folder = re.findall(r"\[files\] folder pid=\d+ rows=(\d+) cached=([01]) loading_shown=([01]) click_to_rows_us=(\d+)", records)
        self.assertGreater(sum(c == "1" for _, c, _, _ in folder), 8, records[-3000:])
        saves = re.findall(r"\[files\] settings-save pid=\d+ reason=(\w+) bytes=(\d+) writes=(\d+) syncs=(\d+)", records)
        self.assertEqual([(r, s) for r, _, _, s in saves], [("close", "0")], records[-3000:])
        # round 2: one scoped icon refresh (the .avi registration another program changed), never a whole-cache one;
        # every copy out of the archive (two Ctrl+C, Copy To, a drag) recorded without an error
        icons = re.findall(r"\[files\] icon-types pid=\d+ ext=\.?(\w+) scope=(\w+)", special)
        self.assertEqual(icons, [("avi", "type")], records[-3000:])
        stages = re.findall(r"\[files\] zip-stage pid=\d+ purpose=([\w-]+) items=(\d+) error=(\d+) worker_us=\d+ files=(\d+) bytes=\d+ "
                            r"promise=([01]) shown=([01])", special)
        # round 3: every Copy and drag took the clipboard / began at once with a promise (Copy To hands its paths to the
        # folder dialog); the held copies showed the copy dialog; the two cancels ended with ECANCELED (125)
        # round 4: a drag's extraction runs when its drop asks for the data (the drag that ended without a drop made
        # none); the held drag copies showed the copy dialog
        self.assertEqual([(p, e, pr, sh) for p, _, e, _, pr, sh in stages],
                         [("copy", "0", "1", "0"), ("copy", "0", "1", "0"), ("copy-to", "0", "0", "0"), ("drag", "0", "1", "0"),
                          ("copy", "0", "1", "1"), ("copy", "125", "1", "1"), ("drag", "0", "1", "1"), ("drag", "125", "1", "1"),
                          ("cut", "0", "1", "0"), ("drag", "0", "1", "0"), ("move-to", "0", "0", "0")], special)
        # round 5: writable compressed folders. Every change of an archive is one record: Send To (create), New Folder
        # (mkdir) and its name typed in place (rename), a Paste (add), the same Paste again (round 6: Explorer's question
        # asked inside the change, Yes replaces: one record),
        # Delete, the members a pasted Cut and a Shift-drag moved out (move-out, after the watch saw the copies taken),
        # a drop on the .zip icon (add), round 6's drag between its folders (move) and the desktop's drop on its icon
        # (add), a cancelled Delete (ECANCELED, 125), Move To Folder (move-out)
        edits = re.findall(r"\[files\] zip-edit pid=\d+ kind=([\w-]+) items=(\d+) error=(\d+) worker_us=\d+ removed=(\d+) added=(\d+) "
                           r"written=([01]) shown=([01])", special)
        self.assertEqual([(k, e, w) for k, _, e, _, _, w, _ in edits],
                         [("create", "0", "1"), ("mkdir", "0", "1"), ("rename", "0", "1"), ("add", "0", "1"), ("add", "0", "1"),
                          ("delete", "0", "1"), ("move-out", "0", "1"), ("move-out", "0", "1"), ("add", "0", "1"),
                          ("move", "0", "1"), ("add", "0", "1"),   # round 6: a drag inside the archive, files --zip-drop
                          ("delete", "125", "0"),
                          ("move-out", "0", "1")], special)
        self.assertEqual([s for _, _, _, _, _, _, s in edits][-2], "1", "the cancelled change showed its progress dialog")
        watches = re.findall(r"\[files\] zip-watch pid=\d+ state=(\w+)", special)
        self.assertEqual(watches, ["start", "taken", "end"] * 3, special)   # a pasted Cut, a Shift-drag, Move To Folder
        waits = re.findall(r"\[files\] paste-wait pid=\d+ state=(\w+)(?: error=(\d+) items=(\d+))?", special)
        self.assertEqual(waits, [("start", "", ""), ("end", "0", "1"), ("start", "", ""), ("end", "0", "0")], special)
        # round 3: the 4,000-row revisits were compared on the worker (unchanged=1); the cold 4,000-entry folder (read within
        # the Loading grace) showed no partial listing first
        trip = re.findall(r"\[files\] folder-io pid=\d+ rows=(\d+) revalidate=([01]) .*? zip_members=(\d+) .*? unchanged=([01]) partials=(\d+)", records)
        self.assertEqual(len(trip), len(io), records[-3000:])
        self.assertTrue(any(r == "4000" and v == "1" and u == "1" and m == "0" for r, v, m, u, _ in trip), records[-3000:])
        self.assertTrue(any(r == "4000" and v == "1" and u == "1" and m == "4000" for r, v, m, u, _ in trip), records[-3000:])
        self.assertTrue(all(pa == "0" for r, v, m, u, pa in trip if r == "4000"), records[-3000:])
        print("FOLDER-IO RECORDS", len(io), "FOLDER RECORDS", len(folder), "cached", sum(c == "1" for _, c, _, _ in folder),
              "ICON-TYPES", icons, "ZIP-STAGE", stages)


if __name__ == "__main__":
    unittest.main()

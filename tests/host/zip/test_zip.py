#!/usr/bin/env python3 -I
"""Host tests for sdk/libzip (ciukizip over zlib 1.3.1 + minizip).

Builds tests/host/zip/ziptool.c with the library sources and drives it over fixtures
authored by zipfixtures.py, cross-checking every extracted byte against the python-side
originals.  Run:  nice -n 19 python3 -I tests/host/zip/test_zip.py
Set ZIP_SANITIZE=1 to build with -fsanitize=address,undefined.
Without sdk/libzip the tool does not build, so every test fails (new reader)."""
import io
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import zipfixtures as zf  # noqa: E402

ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
LIB = os.path.join(ROOT, "sdk", "libzip")
CC = os.environ.get("CC", "cc")

# error codes mirrored from ciukizip.h
OK, E_PARAM, E_IO, E_FORMAT, E_NOTFOUND, E_END, E_NOMEM, E_LIMIT, E_TOOBIG, E_BOMB, E_CRC, \
    E_ENCRYPTED, E_BADPASSWORD, E_LEGACY, E_METHOD, E_UNSAFE = 0, -1, -2, -3, -4, -5, -6, -7, -8, -9, \
    -10, -11, -12, -13, -14, -15


def parse(out):
    r = {"ents": [], "ext": {}, "open": None, "count": None, "comment": None, "step": []}
    for line in out.splitlines():
        t = line.split()
        if not t:
            continue
        if t[0] == "OPEN":
            r["open"] = int(t[1])
        elif t[0] == "COUNT":
            r["count"] = int(t[1])
        elif t[0] == "COMMENT":
            r["comment"] = (int(t[1]), int(t[2]), bytes.fromhex(t[3]) if len(t) > 3 and t[3] != "-" else b"")
        elif t[0] == "ENT":
            y, mo, d = (int(x) for x in t[12].split("-"))
            h, mi, s = (int(x) for x in t[13].split(":"))
            r["ents"].append(dict(
                idx=int(t[1]), rc=int(t[2]),
                name=bytes.fromhex(t[3]) if t[3] != "-" else b"",
                method=int(t[4]), flags=int(t[5]), csize=int(t[6]), usize=int(t[7]),
                crc=int(t[8], 16), is_dir=int(t[9]), safe=int(t[10]), enc=int(t[11]),
                date=(y, mo, d, h, mi, s), attr=int(t[14], 16)))
        elif t[0] == "EXT":
            r["ext"][int(t[1])] = (int(t[2]), int(t[3]))
        elif t[0] == "STEP":
            r["step"].append(int(t[1]))
        else:
            r.setdefault("other", []).append(t)
    return r


class ZipTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        os.makedirs(os.path.join(ROOT, "build"), exist_ok=True)
        cls.tmp = tempfile.mkdtemp(prefix="test-zip-", dir=os.path.join(ROOT, "build"))
        cls.tool = os.path.join(cls.tmp, "ziptool")
        srcs = [os.path.join(HERE, "ziptool.c")] + sorted(
            os.path.join(LIB, f) for f in os.listdir(LIB) if f.endswith(".c"))
        cmd = ["nice", "-n", "19", CC, "-std=gnu17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
               "-DUSE_FILE32API", "-I", LIB, "-o", cls.tool] + srcs
        if os.environ.get("ZIP_SANITIZE"):
            cmd[5:5] = ["-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode:
            raise RuntimeError("build failed:\n" + p.stdout + p.stderr)
        cls.pay = zf.sample_payloads()
        cls.n = 0

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    # -- helpers ------------------------------------------------------------
    def write(self, data, name=None):
        ZipTests.n += 1
        p = os.path.join(self.tmp, name or ("f%d.zip" % ZipTests.n))
        with open(p, "wb") as f:
            f.write(data)
        return p

    def run_tool(self, args, timeout=300):
        env = dict(os.environ, ASAN_OPTIONS=os.environ.get("ASAN_OPTIONS", "detect_leaks=1"))
        p = subprocess.run(["nice", "-n", "19", self.tool] + args, capture_output=True, text=True,
                           timeout=timeout, env=env)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(p.stderr, "", p.stderr)
        return p.stdout

    def dump(self, data, *opts, outdir=True):
        path = self.write(data)
        od = None
        args = list(opts)
        if outdir:
            od = path + ".out"
            os.makedirs(od)
            args += ["-o", od]
        res = parse(self.run_tool(args + ["dump", path]))
        res["dir"] = od
        return res

    def body(self, res, idx):
        with open(os.path.join(res["dir"], "%d.bin" % idx), "rb") as f:
            return f.read()

    def check_entries(self, res, expect):
        """expect: list of (name bytes, original bytes or None for dir)."""
        self.assertEqual(res["open"], OK)
        self.assertEqual(res["count"], len(expect))
        self.assertEqual(len(res["ents"]), len(expect))
        for i, (name, orig) in enumerate(expect):
            e = res["ents"][i]
            self.assertEqual(e["name"], name)
            self.assertEqual(e["rc"], OK, name)
            self.assertEqual(res["ext"][i][0], OK, name)
            if orig is None:
                self.assertEqual(e["is_dir"], 1)
                self.assertEqual(e["usize"], 0)
                continue
            self.assertEqual(e["usize"], len(orig))
            self.assertEqual(e["crc"], zf.crc32(orig))
            self.assertEqual(self.body(res, i), orig, name)

    # -- python zipfile archives ---------------------------------------------
    def zipfile_archive(self, compress_mix=True, stream=False, force64=False):
        bio = io.BytesIO()
        if stream:
            class NoSeek(io.RawIOBase):
                def __init__(s):
                    s.b = io.BytesIO()
                def writable(s): return True
                def write(s, d): return s.b.write(d)
                def tell(s): return s.b.tell()
            ns = NoSeek()
            zfo = zipfile.ZipFile(ns, "w")
        else:
            zfo = zipfile.ZipFile(bio, "w")
        items = []
        P = self.pay
        spec = [("stored/small.txt", P["small"], zipfile.ZIP_STORED),
                ("deflated/text.txt", P["text"], zipfile.ZIP_DEFLATED),
                ("deflated/rand.bin", P["rand"], zipfile.ZIP_DEFLATED),
                ("stored/mixed.bin", P["mixed"], zipfile.ZIP_STORED),
                ("deflated/mixed.bin", P["mixed"], zipfile.ZIP_DEFLATED),
                ("empty.txt", b"", zipfile.ZIP_STORED),
                ("empty_deflated.txt", b"", zipfile.ZIP_DEFLATED),
                ("uni/\u00fcn\u00ef/\u65e5\u672c\u8a9e.txt", P["small"], zipfile.ZIP_DEFLATED)]
        for name, data, method in spec:
            zi = zipfile.ZipInfo(name, (2004, 12, 25, 13, 14, 30))
            zi.compress_type = method
            zi.external_attr = 0o100644 << 16
            if stream:
                with zfo.open(zi, "w", force_zip64=force64) as w:
                    w.write(data)
            elif force64:
                with zfo.open(zi, "w", force_zip64=True) as w:
                    w.write(data)
            else:
                zfo.writestr(zi, data)
            items.append((name.encode("utf-8"), data))
        for d in ("emptydir/", "a/b/c/"):
            zi = zipfile.ZipInfo(d, (2004, 12, 25, 13, 14, 30))
            zi.external_attr = (0o40755 << 16) | 0x10
            zfo.writestr(zi, b"")
            items.append((d.encode(), None))
        zfo.comment = b"Ciuki archive comment"
        zfo.close()
        raw = ns.b.getvalue() if stream else bio.getvalue()
        return raw, items

    def test_zipfile_basic(self):
        raw, items = self.zipfile_archive()
        res = self.dump(raw)
        self.check_entries(res, items)
        self.assertEqual(res["comment"], (0, 21, b"Ciuki archive comment"))
        e = res["ents"][0]
        self.assertEqual((e["method"], e["date"]), (0, (2004, 12, 25, 13, 14, 30)))
        self.assertEqual(res["ents"][1]["method"], 8)
        self.assertEqual(res["ents"][0]["attr"] >> 16, 0o100644)
        # compressed sizes agree with python's view
        zi = zipfile.ZipFile(io.BytesIO(raw)).infolist()
        for e, z in zip(res["ents"], zi):
            self.assertEqual(e["csize"], z.compress_size)
            self.assertEqual(e["usize"], z.file_size)

    def test_zipfile_bit3_streamed(self):
        raw, items = self.zipfile_archive(stream=True)
        infos = zipfile.ZipFile(io.BytesIO(raw)).infolist()
        self.assertTrue(all(i.flag_bits & 8 for i in infos if not i.is_dir()))
        res = self.dump(raw)
        self.check_entries(res, items)
        self.assertTrue(all(e["flags"] & 8 for e in res["ents"] if not e["is_dir"]))

    def test_zipfile_force_zip64_local(self):
        raw, items = self.zipfile_archive(force64=True)
        res = self.dump(raw)
        self.check_entries(res, items)

    def test_zipfile_zip64_many_entries(self):
        bio = io.BytesIO()
        with zipfile.ZipFile(bio, "w") as z:
            for i in range(65540):
                z.writestr(zipfile.ZipInfo("e/%d" % i, (2004, 1, 1, 0, 0, 0)), b"%d" % i)
        raw = bio.getvalue()
        self.assertIn(b"PK\x06\x06", raw[-200:])      # zip64 end of central directory present
        res = self.dump(raw, "-e", "70000", outdir=False)
        self.assertEqual(res["open"], OK)
        self.assertEqual(res["count"], 65540)
        self.assertEqual(len(res["ents"]), 65540)
        self.assertEqual(res["ents"][65539]["name"], b"e/65539")
        self.assertTrue(all(res["ext"][i][0] == OK for i in (0, 65539)))
        # No implicit 65536-entry cap, including ZIP64.
        res = self.dump(raw, outdir=False)
        self.assertEqual(res["open"], OK)
        self.assertEqual(res["count"], 65540)

    # -- hand-built archives ---------------------------------------------------
    def test_zip64_central_and_eocd(self):
        P = self.pay
        ents = [zf.Entry("z64/small.txt", P["small"], 0, zip64=True),
                zf.Entry("z64/text.txt", P["text"], 8, zip64=True),
                zf.Entry("z64/desc.txt", P["mixed"], 8, zip64=True, descriptor=True),
                zf.Entry("plain.txt", P["small"], 8)]
        raw = zf.build(ents, zip64_eocd=True, comment=b"z64")
        res = self.dump(raw)
        self.check_entries(res, [(e.name, e.data) for e in ents])
        self.assertEqual(res["comment"][2], b"z64")

    def test_prefixed_stub_both_offset_conventions(self):
        P = self.pay
        ents = [zf.Entry("setup/a.txt", P["small"], 0), zf.Entry("setup/b.bin", P["mixed"], 8),
                zf.Entry("setup/d.bin", P["text"], 8, descriptor=True)]
        want = [(e.name, e.data) for e in ents]
        stubs = [b"M", b"MZ\x90" + b"\x00" * 509, bytes((i * 31) & 0xFF for i in range(70001)),
                 b"MZ" + b"PK\x03\x04junk" * 40 + b"PK\x05\x06" + b"\x00" * 18]
        for z64 in (False, True):
            for stub in stubs:
                for adjust in (False, True):
                    raw = zf.build(ents, zip64_eocd=z64, stub=stub, adjust=adjust, comment=b"sfx")
                    res = self.dump(raw)
                    self.check_entries(res, want)
                    self.assertEqual(res["comment"][2], b"sfx")

    def test_zipfile_after_stub(self):
        # python zipfile appended after a stub writes absolute offsets (zip -A style)
        bio = io.BytesIO()
        bio.write(b"MZ" + bytes(1000))
        with zipfile.ZipFile(bio, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("x/y.txt", self.pay["text"])
        res = self.dump(bio.getvalue())
        self.check_entries(res, [(b"x/y.txt", self.pay["text"])])

    def test_empty_and_comment_only(self):
        res = self.dump(zf.empty_archive(), outdir=False)
        self.assertEqual((res["open"], res["count"], res["ents"]), (OK, 0, []))
        self.assertEqual(res["comment"], (0, 0, b""))
        res = self.dump(zf.empty_archive(b"just a comment"), outdir=False)
        self.assertEqual((res["open"], res["count"], res["comment"][2]), (OK, 0, b"just a comment"))
        out = self.run_tool(["locate", self.write(zf.empty_archive()), "a", "1"])
        self.assertIn("LOCATE %d" % E_NOTFOUND, out)
        # python agrees that these are valid
        zipfile.ZipFile(io.BytesIO(zf.empty_archive())).close()

    def test_not_a_zip(self):
        for data in (b"", b"x", b"PK", bytes(21), bytes(22), b"MZ" + bytes(5000)):
            res = self.dump(data, outdir=False)
            self.assertIn(res["open"], (E_FORMAT, E_PARAM), data[:4])

    def test_truncated(self):
        raw, items = self.zipfile_archive()
        for cut in (1, 5, 22, 100, len(raw) // 2, len(raw) - 23):
            res = self.dump(raw[:-cut], outdir=False)
            self.assertEqual(res["open"], E_FORMAT, cut)

    def test_flipped_crc(self):
        P = self.pay
        ents = [zf.Entry("ok.txt", P["small"], 0),
                zf.Entry("badcrc_stored.txt", P["small"], 0, crc=0xDEADBEEF),
                zf.Entry("badcrc_deflated.txt", P["text"], 8, crc=0x12345678)]
        res = self.dump(zf.build(ents))
        self.assertEqual([res["ext"][i][0] for i in range(3)], [OK, E_CRC, E_CRC])
        # a corrupted stored byte
        raw = bytearray(zf.build([zf.Entry("s.txt", P["text"], 0)]))
        raw[40 + 100] ^= 0x01
        res = self.dump(bytes(raw))
        self.assertEqual(res["ext"][0][0], E_CRC)
        # corrupted deflate data never yields OK with wrong bytes
        raw = bytearray(zf.build([zf.Entry("d.txt", P["mixed"], 8)]))
        raw[200] ^= 0xFF
        res = self.dump(bytes(raw))
        self.assertIn(res["ext"][0][0], (E_FORMAT, E_CRC))

    def test_size_lies(self):
        P = self.pay
        d = P["text"]
        ents = [zf.Entry("short_claim.txt", d, 8, usize=len(d) - 10),
                zf.Entry("long_claim.txt", d, 8, usize=len(d) + 10),
                zf.Entry("stored_short_body.txt", d, 0, usize=len(d) + 5),
                zf.Entry("huge_csize.txt", d, 0, csize=0x7FFFFFFF)]
        res = self.dump(zf.build(ents))
        for i in range(4):
            self.assertNotEqual(res["ext"][i][0], OK, i)

    def test_unsafe_names(self):
        P = self.pay
        bad = [b"../evil", b"..\\evil", b"/abs/x", b"\\abs", b"C:\\x", b"C:/x", b"a/../../b", b"ok/..",
               b"...\\x", b"NUL", b"dir/COM1.txt", b"a\x01b", b"name:ads", b"ok\x00/../x"]
        good = [b"a/b.txt", b"dir/", b"A B/c.d", b"..a", b"a..b", b".hidden"]
        ents = [zf.Entry(n, P["small"], 0) for n in bad + good]
        raw = zf.build(ents)
        res = self.dump(raw)
        self.assertEqual(res["open"], OK)
        for i, n in enumerate(bad):
            e = res["ents"][i]
            self.assertEqual((e["rc"], e["safe"]), (E_UNSAFE, 0), n)
            self.assertEqual(res["ext"][i][0], E_UNSAFE, n)
        for j, n in enumerate(good, len(bad)):
            e = res["ents"][j]
            self.assertEqual((e["rc"], e["safe"]), (OK, 1), n)
            self.assertEqual(res["ext"][j][0], OK, n)
        # with the explicit opt-out, extraction works for the unsafe ones and the flag stays 0
        res = self.dump(raw, "-u")
        for i, n in enumerate(bad[:-1]):
            self.assertEqual(res["ents"][i]["safe"], 0)
            self.assertEqual(res["ext"][i][0], OK, n)
            self.assertEqual(self.body(res, i), P["small"])

    def test_safe_name_table(self):
        safe = ["a.txt", "dir/", "dir/sub/file.dat", "A B/c.d", "..a", "a..b", ".hidden", "./a", "a/./b",
                "\u00fcn\u00ef.txt", "COMX.txt", "CONSOLE", "COM10", "AUXILIARY", "lpt0", "a.b.c", "x/y/z/"]
        unsafe = ["", "/abs", "\\abs", "../x", "..\\x", "a/../b", "a\\..\\b", "a/..", "..", "...", "a/.../b",
                  "C:\\x", "C:x", "a:b", "nul", "NUL.txt", "dir/Con", "dir/com1.x", "LPT9", "aux ", "a\x01b",
                  "a*b", "a?b", "a<b", "a|b", 'a"b', "a>b", "dir/..   /x", "a\x7f", "con .txt", "x" * 1025,
                  "a/b/../../..", "foo/..", ".. "]
        for n in safe:
            self.assertEqual(self.run_tool(["safe", n]).strip(), "1", repr(n))
        for n in unsafe:
            self.assertEqual(self.run_tool(["safe", n]).strip(), "0", repr(n))
        self.assertEqual(self.run_tool(["safe", "x" * 1024]).strip(), "1")

    def test_encrypted(self):
        P = self.pay
        pw = b"Ciuki"
        ents = [zf.Entry("enc/stored.txt", P["small"], 0, password=pw),
                zf.Entry("enc/deflated.txt", P["text"], 8, password=pw),
                zf.Entry("enc/descr.txt", P["mixed"], 8, password=pw, descriptor=True),
                zf.Entry("enc/empty.txt", b"", 0, password=pw),
                zf.Entry("plain.txt", P["small"], 8)]
        raw = zf.build(ents)
        # python's zipfile decrypts our fixtures: cross-check the author
        zz = zipfile.ZipFile(io.BytesIO(raw))
        for e in ents[:4]:
            self.assertEqual(zz.read(e.name.decode(), pwd=pw), e.data)
        res = self.dump(raw)
        self.assertEqual([res["ext"][i][0] for i in range(5)], [E_ENCRYPTED] * 4 + [OK])
        self.assertTrue(all(res["ents"][i]["enc"] for i in range(4)))
        res = self.dump(raw, "-p", "Ciuki")
        self.assertEqual([res["ext"][i][0] for i in range(5)], [OK] * 5)
        for i, e in enumerate(ents):
            self.assertEqual(self.body(res, i), e.data)
        res = self.dump(raw, "-p", "wrong")
        codes = [res["ext"][i][0] for i in range(4)]
        self.assertTrue(all(c == E_BADPASSWORD for c in codes[:3]), codes)
        self.assertEqual(res["ext"][4][0], OK)       # password is ignored for plain entries

    def test_unsupported_methods(self):
        P = self.pay
        pl = b"\x00" * 64
        ents = [zf.Entry("m1_shrink", P["small"], 1, payload=pl), zf.Entry("m2_reduce1", P["small"], 2, payload=pl),
                zf.Entry("m5_reduce4", P["small"], 5, payload=pl), zf.Entry("m6_implode", P["small"], 6, payload=pl),
                zf.Entry("m9_deflate64", P["small"], 9, payload=pl), zf.Entry("m12_bzip2", P["small"], 12, payload=pl),
                zf.Entry("m14_lzma", P["small"], 14, payload=pl), zf.Entry("m99_aes", P["small"], 99, payload=pl),
                zf.Entry("strong", P["small"], 8, flags=0x40, password=b"x"),
                zf.Entry("ok", P["small"], 8)]
        res = self.dump(zf.build(ents), "-p", "x")
        self.assertEqual([res["ext"][i][0] for i in range(10)],
                         [E_LEGACY] * 4 + [E_METHOD] * 5 + [OK])
        for i in range(9):
            self.assertEqual(res["ents"][i]["rc"], OK)   # still enumerable

    def test_limits(self):
        P = self.pay
        z = P["zeros"]
        ents = [zf.Entry("zeros.bin", z, 8), zf.Entry("text.txt", P["text"], 8),
                zf.Entry("rand.bin", P["rand"], 8)]
        raw = zf.build(ents)
        res = self.dump(raw, outdir=False)
        self.assertEqual([res["ext"][i][0] for i in range(3)], [OK] * 3)
        # genuine deflate expansion is at most ~1032:1; a tighter ratio refuses the zeros
        ratio = lambda e: e["usize"] / e["csize"]
        self.assertGreater(ratio(res["ents"][0]), 900)
        self.assertLess(ratio(res["ents"][1]), 400)
        res = self.dump(raw, "-r", "500", outdir=False)
        self.assertEqual(res["ext"][0][0], E_BOMB)
        self.assertEqual(res["ext"][1][0], OK)
        # per-entry limit
        res = self.dump(raw, "-s", "100000", outdir=False)
        self.assertEqual([res["ext"][i][0] for i in range(3)], [E_TOOBIG, E_TOOBIG, OK] if len(P["rand"]) <= 100000 else [E_TOOBIG] * 3)
        # buffer too small
        res = self.dump(raw, "-b", "1000", outdir=False)
        self.assertEqual([res["ext"][i][0] for i in range(3)], [E_TOOBIG] * 3)
        # total budget: the second extraction no longer fits
        res = self.dump(raw, "-t", str(len(z) + 10), outdir=False)
        self.assertEqual([res["ext"][i][0] for i in range(3)], [OK, E_TOOBIG, E_TOOBIG])
        # forged header claiming a huge size with a tiny body
        forged = zf.build([zf.Entry("bomb", b"x", 8, usize=200 * 1024 * 1024)])
        res = self.dump(forged, "-s", str(1 << 40), "-b", str(300 * 1024 * 1024), outdir=False)
        self.assertEqual(res["ext"][0][0], E_FORMAT)
        # entry count limit
        res = self.dump(raw, "-e", "2", outdir=False)
        self.assertEqual(res["open"], E_LIMIT)
        # an over-long name is reported but does not stop the enumeration
        longname = "L" * 2000
        res = self.dump(zf.build([zf.Entry(longname, b"a", 0), zf.Entry("after.txt", b"b", 0)]), outdir=False)
        self.assertEqual([e["rc"] for e in res["ents"]], [E_LIMIT, OK])
        self.assertEqual(res["ents"][1]["name"], b"after.txt")

    def test_streamed_large_default_budgets(self):
        path = os.path.join(self.tmp, "large.zip")
        sizes = zf.write_large(path)
        res = parse(self.run_tool(["-c", "-S", "dump", path]))
        self.assertEqual(res["open"], OK)
        self.assertEqual(res["count"], 4)
        self.assertEqual([e["usize"] for e in res["ents"]], sizes)
        self.assertEqual([res["ext"][i] for i in range(4)], [(OK, n) for n in sizes])

    def test_streamed_errors_and_password(self):
        for entry, opts, expected in (
            (zf.Entry("empty", b""), [], OK),
            (zf.Entry("secret", b"secret", password=b"pw"), ["-p", "pw"], OK),
            (zf.Entry("secret", b"secret", password=b"pw"), ["-p", "wrong"], E_BADPASSWORD),
            (zf.Entry("secret", b"secret", password=b"pw"), [], E_ENCRYPTED),
            (zf.Entry("badcrc", b"abc", crc=0), [], E_CRC),
            (zf.Entry("short", b"abc", usize=100), [], E_FORMAT),
            (zf.Entry("../unsafe", b"abc"), [], E_UNSAFE),
            (zf.Entry("old", b"abc", method=6), [], E_LEGACY),
        ):
            with self.subTest(name=entry.name, opts=opts):
                res = self.dump(zf.build([entry]), "-S", *opts, outdir=False)
                self.assertEqual(res["ext"][0], (expected, 0 if expected else len(entry.data)))
        res = self.dump(zf.build([zf.Entry("file", b"abc")]), "-W", outdir=False)
        self.assertEqual(res["ext"][0], (E_IO, 0))

    def test_locate(self):
        P = self.pay
        ents = [zf.Entry("Dir/File.TXT", P["small"], 0), zf.Entry("dir/file.txt", P["text"], 8),
                zf.Entry("N" * 300, b"long", 0)]
        path = self.write(zf.build(ents))
        out = self.run_tool(["locate", path, "dir/file.txt", "1"])
        self.assertIn("LOCATE 0 " + b"dir/file.txt".hex(), out)
        out = self.run_tool(["locate", path, "DIR/FILE.TXT", "0"])
        self.assertIn("LOCATE 0 " + b"Dir/File.TXT".hex(), out)        # first match wins
        self.assertIn("EXT 0 %d" % len(P["small"]), out)
        out = self.run_tool(["locate", path, "DIR/FILE.TXT", "1"])
        self.assertIn("LOCATE %d" % E_NOTFOUND, out)
        out = self.run_tool(["locate", path, "N" * 300, "1"])
        self.assertIn("LOCATE 0 " + (b"N" * 300).hex(), out)
        out = self.run_tool(["locate", path, "N" * 2000, "1"])
        self.assertIn("LOCATE %d" % E_NOTFOUND, out)
        self.assertIn("MISS %d" % E_NOTFOUND, out)

    def test_callback_source_and_io_errors(self):
        raw, items = self.zipfile_archive()
        path = self.write(raw)
        ref = parse(self.run_tool(["dump", path]))
        cb = parse(self.run_tool(["-c", "dump", path]))
        self.assertEqual(ref["ents"], cb["ents"])
        self.assertEqual(ref["ext"], cb["ext"])
        # failing read callback: the very first read fails at open, later ones at extraction
        res = parse(self.run_tool(["-c", "-f", "0", "dump", path]))
        self.assertEqual(res["open"], E_IO)
        for options in ([], ["-S"]):
            seen = set()
            for n in (0, 1, 2, 5, 10, 30, 60, 100, 150, 200, 300, 500, 1000, 2000, 3000, 6000, 10000, 50000):
                r = parse(self.run_tool(["-c", *options, "-f", str(n), "dump", path]))
                seen.add(r["open"])
                for rc, _ in r["ext"].values():
                    self.assertIn(rc, (OK, E_IO), n)
            self.assertIn(E_IO, seen)
        self.assertIn(OK, seen)

    def test_extract_matches_python_for_whole_archive(self):
        raw, items = self.zipfile_archive()
        res = self.dump(raw)
        zz = zipfile.ZipFile(io.BytesIO(raw))
        for i, zi in enumerate(zz.infolist()):
            if not zi.is_dir():
                self.assertEqual(self.body(res, i), zz.read(zi))

    # -- fuzz --------------------------------------------------------------
    def fuzz_archives(self):
        P = self.pay
        small = [zf.Entry("a.txt", b"hello a\r\n" * 4, 0), zf.Entry("d/b.txt", b"deflate me " * 20, 8),
                 zf.Entry("dir/", b"", 0), zf.Entry("enc.bin", b"secret" * 9, 8, password=b"pw"),
                 zf.Entry("desc.bin", b"streamed " * 11, 8, descriptor=True)]
        yield "plain", zf.build(small, comment=b"fuzz comment")
        yield "zip64", zf.build([zf.Entry("a.txt", b"zip64 " * 9, 8, zip64=True),
                                 zf.Entry("b.txt", b"b" * 50, 0, zip64=True, descriptor=True)],
                                zip64_eocd=True, comment=b"c")
        yield "sfx", zf.build(small[:2], stub=b"MZ" + bytes(40), adjust=False)
        yield "sfx_adj", zf.build(small[:2], stub=b"MZ" + bytes(40), adjust=True, zip64_eocd=True)

    def test_fuzz_prefix_and_bitflip(self):
        for name, data in self.fuzz_archives():
            self.assertLess(len(data), 900, name)
            path = self.write(data, "fuzz-%s.zip" % name)
            out = self.run_tool(["fuzz", path], timeout=600)
            self.assertIn("FUZZ size=%d prefixes=%d" % (len(data), len(data) + 1), out)
            print("  fuzz %-8s %s" % (name, out.strip()))
        # the whole clean archive opens, every proper prefix of the plain one does not
        data = dict(self.fuzz_archives())["plain"]
        out = self.run_tool(["fuzz", self.write(data, "fuzz-plain2.zip")])
        self.assertIn("opened_prefix=1 ", out)


if __name__ == "__main__":
    unittest.main(verbosity=2)

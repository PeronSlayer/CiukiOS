"""fx-bc-ntfsw: NTFS write engine on mkntfs images, verified by ntfs-3g.

The production library (src/kernel/fs/ntfs_ro.c, ntfs_rw.h) is driven by the
host harness tests/host/fs/ntfs_rw_harness.c on file-backed volumes created
by mkntfs. Every result is read back by independent tools (ntfscat, ntfsls,
ntfsinfo, ntfsresize --check, ntfsfix -n, libntfs-3g), and by the library's
own strict read-only walk. Power cuts are modelled by the harness: write
requests are buffered until the library flushes, and a cut loses all, none,
the newest or every second request of the open window.

SPDX-License-Identifier: GPL-2.0-only
"""
import ctypes as C
import ctypes.util
import hashlib
import importlib.util
import os
from pathlib import Path
import random
import re
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host/ntfsw"
SPEC = importlib.util.spec_from_file_location("ntfs_fixtures", ROOT / "scripts/test/ntfs_fixtures.py")
FIX = importlib.util.module_from_spec(SPEC); SPEC.loader.exec_module(FIX)
# fx-ntfswrite: the independent chkdsk-style checker (stages 1-3).
SPEC_CHK = importlib.util.spec_from_file_location("ntfs_chkdsk", ROOT / "tests/host/ntfs_chkdsk.py")
CHK = importlib.util.module_from_spec(SPEC_CHK); SPEC_CHK.loader.exec_module(CHK)
TOOLS = ("mkntfs", "ntfscat", "ntfsls", "ntfsinfo", "ntfsfix", "ntfsresize")
ENV = {**os.environ, "LC_ALL": "C.UTF-8", "TZ": "UTC"}
FT_2023 = 116444736000000000 + 1700000000 * 10000000   # the harness clock


def pattern(off, n, seed):
    return bytes(((o * 131 + seed) & 0xff) for o in range(off, off + n))


def mkimg(path, mib=32, cluster=4096):
    path = Path(path)
    if path.exists(): path.unlink()
    with path.open("wb") as f: f.truncate(mib << 20)
    subprocess.run(["mkntfs", "-F", "-q", "-T", "-s", "512", "-c", str(cluster), "-p", "0",
                    "-H", "16", "-S", "63", str(path)], check=True, capture_output=True, env=ENV)
    return path


def cat(image, path):
    # -f: a volume left dirty by a power cut is still read (chkdsk pending).
    p = subprocess.run(["ntfscat", "-f", str(image), path], capture_output=True, env=ENV)
    return p.stdout if p.returncode == 0 else None


def listing(image, path):
    p = subprocess.run(["ntfsls", "-f", "-p", path, str(image)], capture_output=True, text=True, env=ENV)
    if p.returncode: raise AssertionError(f"ntfsls {path}: {p.stderr}")
    return sorted(x for x in p.stdout.splitlines() if x and x not in (".", ".."))


def volume_flags(image):
    d = FullLayout(image)
    try:
        p, a = d.data_attr(3, 0x70)
        return FIX.get16(p, a + FIX.get16(p, a + 20) + 10)
    finally: d.close()


def log_bytes(image):
    d = FullLayout(image)
    try:
        p, a = d.data_attr(2)
        mapping = FIX.runs(p, a); size = FIX.get64(p, a + 48); out = bytearray()
        for off in range(0, size, d.cluster):
            d.f.seek(d.physical(mapping, off)); out += d.f.read(d.cluster)
        return bytes(out[:size])
    finally: d.close()


def sha(path):
    return FIX.sha(path)


class Harness:
    binary = None

    @classmethod
    def build(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.binary = OUT / "ntfs_rw_harness"
        # AddressSanitizer/UBSan, as the f4-03 sanitize harness: workspace
        # overruns and undefined shifts fail the run, not only wrong bytes.
        flags = ["-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all", "-fno-omit-frame-pointer", "-I", str(ROOT / "src/kernel/include")]
        subprocess.run(["clang", *flags, str(ROOT / "tests/host/fs/ntfs_rw_harness.c"),
                        str(ROOT / "src/kernel/fs/ntfs_ro.c"), str(ROOT / "src/kernel/lib/sha256.c"),
                        "-o", str(cls.binary)], check=True)

    @classmethod
    def run(cls, image, *cmds, cut=None, lost="none", cutflush=None, fail=None):
        extra = ["--cut", str(cut), "--lost", lost] if cut else []
        if cutflush: extra = ["--cutflush", str(cutflush), "--lost", lost]
        if fail: extra += ["--failwrite", str(fail)]
        p = subprocess.run([str(cls.binary), str(image), *extra, *map(str, cmds)],
                           capture_output=True, text=True, env=ENV)
        return p.returncode, p.stdout, p.stderr

    @classmethod
    def ok(cls, test, image, *cmds):
        rc, out, err = cls.run(image, *cmds)
        test.assertEqual(rc, 0, out[-2000:] + err[-2000:])
        return out

    @classmethod
    def manifest(cls, test, image):
        """Read-only remount and strict walk: {path: (size, sha256, attrs, c, a, w)}, dirs."""
        rc, out, err = cls.run(image, "check")
        test.assertEqual(rc, 0, out[-2000:] + err[-2000:])
        files, dirs = {}, {""}
        for line in out.splitlines():
            if line.startswith("FILE "):
                parts = line.split(" ")
                files[" ".join(parts[1:-6])] = (int(parts[-6]), parts[-5], int(parts[-4], 16),
                                                int(parts[-3], 16), int(parts[-2], 16), int(parts[-1], 16))
            elif line.startswith("DIR "):
                dirs.add(" ".join(line.split(" ")[1:-1]))
        return files, dirs


# ---- phase 2 (XP-volume features): independent record-level checks ------
def _read_value(d, p, a):
    """Value of attribute a of record p: resident bytes or non-resident data."""
    if not p[a + 8]: return bytes(p[a + FIX.get16(p, a + 20):a + FIX.get16(p, a + 20) + FIX.get32(p, a + 16)])
    size = FIX.get64(p, a + 48); out = bytearray()
    for vcn, lcn, length in FIX.runs(p, a):
        for k in range(length):
            if lcn is None: out += bytes(d.cluster)
            else: d.f.seek((lcn + k) * d.cluster); out += d.f.read(d.cluster)
    return bytes(out[:size])


def attribute_list(d, p):
    """[(type, name, lowest_vcn, record, instance)] of the base record p, or None."""
    a = next((a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x20), None)
    if a is None: return None
    raw = _read_value(d, p, a); out = []; off = 0
    while off < len(raw):
        length = FIX.get16(raw, off + 4); nl, no = raw[off + 6], raw[off + 7]
        out.append((FIX.get32(raw, off), bytes(raw[off + no:off + no + nl * 2]).decode("utf-16le"),
                    FIX.get64(raw, off + 8), FIX.get64(raw, off + 16) & FIX.MASK, FIX.get16(raw, off + 24)))
        off += length
    return out


def record_problems(image):
    """MFT-level consistency the ntfs-3g tools do not check: $MFT bitmap
    against in-use flags, every in-use extension record named by its base's
    $ATTRIBUTE_LIST, every list entry naming an attribute that exists."""
    d = FullLayout(image); problems = []
    try:
        m = d.record(0)
        bmp = _read_value(d, m, next(a for a in FIX.attributes(m) if FIX.get32(m, a) == 0xb0))
        records = {}
        for n in range(d.records):
            try: p = d.record(n)
            except AssertionError: p = None
            in_use = bool(p is not None and p[:4] == b"FILE" and FIX.get16(p, 22) & 1)
            if n >= 24 and in_use != bool(bmp[n >> 3] & (1 << (n & 7))): problems.append(f"bitmap/in-use mismatch {n}")
            if in_use: records[n] = p
        for n, p in records.items():
            base = FIX.get64(p, 32) & FIX.MASK
            if not base: continue
            bp = records.get(base)
            entries = attribute_list(d, bp) if bp is not None else None
            if not entries or not any(e[3] == n for e in entries): problems.append(f"orphan extension record {n} of {base}")
        for n, p in records.items():
            if FIX.get64(p, 32): continue
            entries = attribute_list(d, p)
            for t, name, low, rec, inst in entries or ():
                q = records.get(rec)
                if q is None: problems.append(f"{n}: list names free record {rec}"); continue
                if not any(FIX.get32(q, a) == t and FIX.get16(q, a + 14) == inst and FIX.attr_name(q, a) == name and
                           (FIX.get64(q, a + 16) if q[a + 8] else 0) == low for a in FIX.attributes(q)):
                    problems.append(f"{n}: list entry {t:#x} {name!r} vcn {low} missing in {rec}")
    finally: d.close()
    return problems


def inode_of(image, path):
    parent, name = path.rsplit("/", 1)
    rows = FIX.listing(image, parent or "/")
    return next(r["inode"] for r in rows if r["name"] == name)


def dos_names(image, path):
    p = subprocess.run(["ntfsls", "-f", "-x", "-p", path, str(image)], capture_output=True, text=True, env=ENV)
    if p.returncode: raise AssertionError(p.stderr)
    return sorted(x for x in p.stdout.splitlines() if x and x not in (".", ".."))


def mft_bitmap_bit(image, number):
    """$MFT:$BITMAP bit of a record (fixture-side reader)."""
    d = FullLayout(image)
    try:
        p = d.record(0)
        a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0xb0)
        if not p[a + 8]: data = bytes(p[a + FIX.get16(p, a + 20):a + FIX.get16(p, a + 20) + FIX.get32(p, a + 16)])
        else:
            mapping = FIX.runs(p, a); size = FIX.get64(p, a + 48); data = b""
            for off in range(0, size, d.cluster): d.f.seek(d.physical(mapping, off)); data += d.f.read(d.cluster)
        return bool(data[number >> 3] >> (number & 7) & 1)
    finally: d.close()


def host_link(host, source, directory, name):
    """ntfs_link (libntfs-3g dir.h): a hard link made by ntfs-3g."""
    f = host.lib.ntfs_link; f.argtypes = [C.c_void_p, C.c_void_p, C.c_void_p, C.c_uint8]; f.restype = C.c_int
    ni = host.inode(source); dir_ni = host.inode(directory)
    utf = C.create_string_buffer(name.encode("utf-16le"))
    assert f(ni, dir_ni, utf, len(name)) == 0
    assert host.lib.ntfs_inode_close(dir_ni) == 0 and host.lib.ntfs_inode_close(ni) == 0


class FullLayout(FIX.Layout):
    """FIX.Layout maps $MFT from record 0's own extent; with an attribute
    list (review fix 1 fixture) the later extents live in extension records."""
    def __init__(self, image):
        super().__init__(image)
        m = self.record(0)
        if not any(FIX.get32(m, a) == 0x20 for a in FIX.attributes(m)): return
        lst = attribute_list(self, m)
        for e in lst:
            t, low, ref = e[0], e[2], e[3]
            if t != 0x80 or not low or not ref & ((1 << 48) - 1): continue
            q = self.record(ref & ((1 << 48) - 1))
            a = next(a for a in FIX.attributes(q) if FIX.get32(q, a) == 0x80 and FIX.get64(q, a + 16) == low)
            self.mapping = self.mapping + FIX.runs(q, a)
        self.mapping.sort()
        p = self.record(0); a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x80 and not p[a + 9])
        self.records = FIX.get64(p, a + 48) // self.record_size


def index_bytes(image):
    """Allocated bytes of every directory's $INDEX_ALLOCATION (fixture reader)."""
    d = FullLayout(image); total = 0
    try:
        for n in range(d.records):
            try: p = d.record(n)
            except AssertionError: continue
            if p[:4] != b"FILE" or not FIX.get16(p, 22) & 1: continue
            total += sum(FIX.get64(p, a + 40) for a in FIX.attributes(p)
                         if FIX.get32(p, a) == 0xa0 and p[a + 8] and FIX.get64(p, a + 16) == 0)
    finally: d.close()
    return total


def encode_runs(runs):
    """Mapping pairs with minimal signed widths (ntfs-3g, Windows)."""
    def signed(n):
        k = 1
        while not -(1 << (8 * k - 1)) <= n < (1 << (8 * k - 1)): k += 1
        return n.to_bytes(k, "little", signed=True)
    out = b""; prev = 0
    for vcn, lcn, length in runs:
        ln = signed(length); dn = signed(lcn - prev); prev = lcn
        out += bytes([len(ln) | len(dn) << 4]) + ln + dn
    return out + b"\0"


def mft_with_attribute_list(image, ext_number=16):
    """Fixture: $MFT's last $DATA cluster moves to an extension record listed
    by a new $ATTRIBUTE_LIST in record 0 (the layout Windows and ntfs-3g give
    a fragmented $MFT). Built with the fixture writer, then checked by
    ntfs-3g before use."""
    d = FullLayout(image)
    try:
        p = d.record(0); seq0 = FIX.get16(p, 16)
        data = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x80 and not p[a + 9])
        mapping = FIX.runs(p, data); vcn, lcn, length = mapping[-1]
        assert length >= 2
        first = mapping[:-1] + [(vcn, lcn, length - 1)]; last = [(vcn + length - 1, lcn + length - 1, 1)]
        # Record 0: the first extent ends one cluster earlier.
        mp = data + FIX.get16(p, data + 32); end = data + FIX.get32(p, data + 4)
        pairs = encode_runs(first); assert mp + len(pairs) <= end
        p[mp:end] = pairs + bytes(end - mp - len(pairs))
        FIX.put64(p, data + 24, vcn + length - 2)
        # The extension record: one $DATA extent, base reference to record 0.
        q = bytearray(d.record_size)
        usa_count = d.record_size // 512 + 1; first_attr = (48 + usa_count * 2 + 7) & ~7
        q[0:4] = b"FILE"; FIX.put16(q, 4, 48); FIX.put16(q, 6, usa_count); FIX.put16(q, 16, 1); FIX.put16(q, 18, 0)
        FIX.put16(q, 20, first_attr); FIX.put16(q, 22, 1); FIX.put32(q, 28, d.record_size)
        FIX.put64(q, 32, 0 | seq0 << 48); FIX.put16(q, 40, 1); FIX.put32(q, 44, ext_number); FIX.put16(q, 48, 1)
        ext_pairs = encode_runs(last); alen = (64 + len(ext_pairs) + 7) & ~7
        a = first_attr; FIX.put32(q, a, 0x80); FIX.put32(q, a + 4, alen); q[a + 8] = 1; FIX.put16(q, a + 10, 64)
        FIX.put16(q, a + 14, 0); FIX.put64(q, a + 16, vcn + length - 1); FIX.put64(q, a + 24, vcn + length - 1)
        FIX.put16(q, a + 32, 64); q[a + 64:a + 64 + len(ext_pairs)] = ext_pairs
        FIX.put32(q, a + alen, 0xffffffff); FIX.put32(q, 24, a + alen + 8)
        # $ATTRIBUTE_LIST in record 0, every attribute of record 0 plus the extent.
        entries = []
        for off in FIX.attributes(p):
            t = FIX.get32(p, off); nl = p[off + 9]; name = bytes(p[off + FIX.get16(p, off + 10):off + FIX.get16(p, off + 10) + nl * 2])
            low = FIX.get64(p, off + 16) if p[off + 8] else 0
            entries.append((t, name, low, 0 | seq0 << 48, FIX.get16(p, off + 14)))
        entries.append((0x80, b"", vcn + length - 1, ext_number | 1 << 48, 0))
        entries.sort(key=lambda e: (e[0], e[1], e[2]))
        value = b""
        for t, name, low, ref, inst in entries:
            rl = (26 + len(name) + 7) & ~7
            value += (t.to_bytes(4, "little") + rl.to_bytes(2, "little") + bytes([len(name) // 2, 26]) + low.to_bytes(8, "little")
                      + ref.to_bytes(8, "little") + inst.to_bytes(2, "little") + name).ljust(rl, b"\0")
        inst = FIX.get16(p, 40); FIX.put16(p, 40, inst + 1)
        alen = (24 + len(value) + 7) & ~7
        attr = bytearray(alen); FIX.put32(attr, 0, 0x20); FIX.put32(attr, 4, alen); FIX.put16(attr, 14, inst)
        FIX.put32(attr, 16, len(value)); FIX.put16(attr, 20, 24); attr[24:24 + len(value)] = value
        at = next(off for off in FIX.attributes(p) if FIX.get32(p, off) > 0x20)
        used = FIX.get32(p, 24); assert used + alen <= d.record_size
        p[at + alen:used + alen] = p[at:used]; p[at:at + alen] = attr; FIX.put32(p, 24, used + alen)
        # The list's own entry is not listed; fix the instance of entries is fine.
        d.save_record(0, p); d.save_record(ext_number, q)
        # $MFT:$BITMAP marks the extension record in use.
        bm = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0xb0)
        if p[bm + 8]:
            phys = d.physical(FIX.runs(p, bm), ext_number // 8 // d.cluster * d.cluster) + (ext_number // 8) % d.cluster
            d.f.seek(phys); byte = d.f.read(1)[0]; d.f.seek(phys); d.f.write(bytes([byte | 1 << (ext_number & 7)]))
        else:
            v = bm + FIX.get16(p, bm + 20) + ext_number // 8; p[v] |= 1 << (ext_number & 7); d.save_record(0, p)
    finally: d.close()


def _list_value(entries):
    """$ATTRIBUTE_LIST value of [(type, utf-16 name, lowest VCN, reference, instance)]."""
    value = b""
    for t, name, low, ref, inst in sorted(entries, key=lambda e: (e[0], e[1], e[2])):
        rl = (26 + len(name) + 7) & ~7
        value += (t.to_bytes(4, "little") + rl.to_bytes(2, "little") + bytes([len(name) // 2, 26]) + low.to_bytes(8, "little")
                  + ref.to_bytes(8, "little") + inst.to_bytes(2, "little") + name).ljust(rl, b"\0")
    return value


def move_to_extension(image, number, type_, name=""):
    """Fixture (fx-ntfswrite): attribute (type_, name) of base record number
    moves to a fresh extension record listed by the base's $ATTRIBUTE_LIST,
    created when missing: the layout libntfs-3g 2026.9.28 leaves when
    ntfs_attr_record_move_away (attrib.c) runs for index.c ntfs_ir_reparent
    ($INDEX_ROOT) or inode.c ntfs_inode_free_space (any attribute after the
    names). Written by the fixture, independent of the engine; callers check
    it with ntfs-3g and the chkdsk-style checker before use. Returns the
    extension record number."""
    d = FullLayout(image)
    try:
        p = d.record(number); seq0 = FIX.get16(p, 16)
        a = next(off for off in FIX.attributes(p) if FIX.get32(p, off) == type_ and FIX.attr_name(p, off) == name)
        moved = bytearray(p[a:a + FIX.get32(p, a + 4)])
        m = d.record(0)
        bm = next(off for off in FIX.attributes(m) if FIX.get32(m, off) == 0xb0)
        bits = _read_value(d, m, bm)
        ext = next(n for n in range(24, d.records) if not bits[n >> 3] >> (n & 7) & 1)
        try: seq = FIX.get16(d.record(ext), 16) or 1
        except AssertionError: seq = 1
        q = bytearray(d.record_size)
        usa_count = d.record_size // 512 + 1; first_attr = (48 + usa_count * 2 + 7) & ~7
        q[0:4] = b"FILE"; FIX.put16(q, 4, 48); FIX.put16(q, 6, usa_count); FIX.put16(q, 16, seq); FIX.put16(q, 18, 0)
        FIX.put16(q, 20, first_attr); FIX.put16(q, 22, 1); FIX.put32(q, 28, d.record_size)
        FIX.put64(q, 32, number | seq0 << 48); FIX.put16(q, 40, 1); FIX.put32(q, 44, ext); FIX.put16(q, 48, 1)
        FIX.put16(moved, 14, 0)
        q[first_attr:first_attr + len(moved)] = moved
        FIX.put32(q, first_attr + len(moved), 0xffffffff); FIX.put32(q, 24, first_attr + len(moved) + 8)
        utf = name.encode("utf-16le")
        lst = next((off for off in FIX.attributes(p) if FIX.get32(p, off) == 0x20), None)
        if lst is None:
            entries = []
            for off in FIX.attributes(p):
                if off == a: continue
                nm = bytes(p[off + FIX.get16(p, off + 10):off + FIX.get16(p, off + 10) + p[off + 9] * 2])
                entries.append((FIX.get32(p, off), nm, FIX.get64(p, off + 16) if p[off + 8] else 0,
                                number | seq0 << 48, FIX.get16(p, off + 14)))
            entries.append((type_, utf, 0, ext | seq << 48, 0))
            value = _list_value(entries)
            inst = FIX.get16(p, 40); FIX.put16(p, 40, inst + 1)
            alen = (24 + len(value) + 7) & ~7
            attr = bytearray(alen); FIX.put32(attr, 0, 0x20); FIX.put32(attr, 4, alen); FIX.put16(attr, 14, inst)
            FIX.put32(attr, 16, len(value)); FIX.put16(attr, 20, 24); attr[24:24 + len(value)] = value
            at = next(off for off in FIX.attributes(p) if FIX.get32(p, off) > 0x20)
            used = FIX.get32(p, 24); assert used + alen <= d.record_size, "no room for the list"
            p[at + alen:used + alen] = p[at:used]; p[at:at + alen] = attr; FIX.put32(p, 24, used + alen)
        else:
            assert not p[lst + 8], "a resident list"
            v = lst + FIX.get16(p, lst + 20); end = v + FIX.get32(p, lst + 16); off = v
            while off < end:
                nm = bytes(p[off + p[off + 7]:off + p[off + 7] + p[off + 6] * 2])
                if FIX.get32(p, off) == type_ and nm == utf and not FIX.get64(p, off + 8):
                    FIX.put64(p, off + 16, ext | seq << 48); FIX.put16(p, off + 24, 0)
                off += FIX.get16(p, off + 4)
        a = next(off for off in FIX.attributes(p) if FIX.get32(p, off) == type_ and FIX.attr_name(p, off) == name)
        FIX.replace_attr(p, a, b"")
        d.save_record(number, p); d.save_record(ext, q)
        if m[bm + 8]:
            phys = d.physical(FIX.runs(m, bm), ext // 8 // d.cluster * d.cluster) + (ext // 8) % d.cluster
            d.f.seek(phys); byte = d.f.read(1)[0]; d.f.seek(phys); d.f.write(bytes([byte | 1 << (ext & 7)]))
        else:
            m[bm + FIX.get16(m, bm + 20) + ext // 8] |= 1 << (ext & 7); d.save_record(0, m)
        return ext
    finally: d.close()


def holder(image, number, type_, name=""):
    """The record that holds attribute (type_, name) of base record number."""
    d = FullLayout(image)
    try:
        p = d.record(number)
        if any(FIX.get32(p, a) == type_ and FIX.attr_name(p, a) == name for a in FIX.attributes(p)): return number
        return next(e[3] for e in attribute_list(d, p) or () if e[0] == type_ and e[1] == name and not e[2])
    finally: d.close()


def full_record_folder(image, name):
    """Fixture: an ntfs-3g folder whose 1024-byte base record is completely
    full (a 255-character POSIX name plus a named stream sized to the last
    byte), so its first entry cannot be inserted in the root there."""
    host = FIX.HostNtfs(str(image))
    try: host.directory(name)
    finally: host.close()
    d = FullLayout(image)
    try: number = inode_of(image, "/" + name); used = FIX.get32(d.record(number), 24); size = d.record_size
    finally: d.close()
    host = FIX.HostNtfs(str(image))
    try:
        f = host.lib.ntfs_attr_add
        f.argtypes = [C.c_void_p, C.c_uint32, C.c_void_p, C.c_uint8, C.c_void_p, C.c_int64]; f.restype = C.c_int
        ni = host.inode("/" + name); nm = C.create_string_buffer("ab".encode("utf-16le"))
        vsize = size - used - 32; val = C.create_string_buffer(b"s" * vsize)
        assert f(ni, 0x80, nm, 2, val, vsize) == 0
        assert host.lib.ntfs_inode_close(ni) == 0
    finally: host.close()
    d = FullLayout(image)
    try: assert FIX.get32(d.record(number), 24) == size, "record not full"
    finally: d.close()
    return number


def sid(*parts):
    """A SID S-1-5-parts... (NT authority)."""
    return bytes([1, len(parts), 0, 0, 0, 0, 0, 5]) + b"".join(FIX.struct.pack("<I", p) for p in parts)


def descriptor(owner, aces):
    """A self-relative descriptor: DACL of (flags, mask, sid) allow ACEs,
    then owner and Administrators group (the order libntfs-3g's
    mergesecurityattr writes and the engine's sd_inherit produces)."""
    acl = bytearray(8)
    for flags, mask, s in aces:
        acl += bytes([0, flags]) + FIX.struct.pack("<HI", 8 + len(s), mask) + s
    acl[0] = 2; FIX.put16(acl, 2, len(acl)); FIX.put16(acl, 4, len(aces))
    group = sid(32, 544)
    head = bytearray(20); head[0] = 1; FIX.put16(head, 2, 0x8004)
    FIX.put32(head, 16, 20); FIX.put32(head, 4, 20 + len(acl)); FIX.put32(head, 8, 20 + len(acl) + len(owner))
    return bytes(head) + bytes(acl) + owner + group


class SecurityContext(C.Structure):
    """struct SECURITY_CONTEXT (libntfs-3g security.h)."""
    _fields_ = [("vol", C.c_void_p), ("mapping", C.c_void_p * 2), ("pseccache", C.c_void_p),
                ("uid", C.c_uint32), ("gid", C.c_uint32), ("tid", C.c_int32), ("umask", C.c_uint32)]


class SecurityApi:
    """libntfs-3g ntfs_set_ntfs_acl (the system.ntfs_acl attribute): the
    exact descriptor bytes go through update_secur_descr and setsecurityattr,
    which enter a new descriptor in $Secure ($SDS, $SDH, $SII) or reuse the
    id of an equal one."""
    def __init__(self, image):
        self.host = FIX.HostNtfs(str(image)); lib = self.host.lib
        lib.ntfs_set_ntfs_acl.argtypes = [C.c_void_p, C.c_void_p, C.c_char_p, C.c_size_t, C.c_int]
        lib.ntfs_set_ntfs_acl.restype = C.c_int
        self.scx = SecurityContext(vol=self.host.volume)

    def set(self, path, sd):
        ni = self.host.inode(path)
        try: assert self.host.lib.ntfs_set_ntfs_acl(C.byref(self.scx), ni, sd, len(sd), 0) == 0, path
        finally: assert self.host.lib.ntfs_inode_close(ni) == 0

    def close(self): self.host.close()


def security_id(image, path):
    """The security id in the $STANDARD_INFORMATION of path."""
    d = FullLayout(image)
    try:
        p = d.record(inode_of(image, path))
        a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x10)
        return FIX.get32(p, a + FIX.get16(p, a + 20) + 52)
    finally: d.close()


class Model:
    def __init__(self): self.files = {}; self.dirs = {""}
    def children(self, d):
        return sorted(x.rsplit("/", 1)[1] for x in list(self.files) + list(self.dirs) if x and x.rsplit("/", 1)[0] == d)


class NtfsRwTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        missing = [t for t in TOOLS if not shutil.which(t)]
        if missing: raise unittest.SkipTest("missing ntfs-3g tools: " + ", ".join(missing))
        Harness.build()

    def image(self, name, **kw):
        return mkimg(OUT / name, **kw)

    def tearDown(self):
        for p in OUT.glob(f"{self._testMethodName}*.img"): p.unlink()

    # ---- independent verification -------------------------------------
    def verify(self, image, model):
        files, dirs = Harness.manifest(self, image)
        want = {p: (len(b), hashlib.sha256(b).hexdigest()) for p, b in model.files.items()}
        self.assertEqual({p: v[:2] for p, v in files.items()}, want)
        self.assertEqual(dirs, model.dirs)
        p = subprocess.run(["ntfsfix", "-n", str(image)], capture_output=True, text=True, env=ENV)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        p = subprocess.run(["ntfsresize", "--check", "-f", str(image)], capture_output=True, text=True, env=ENV)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertNotIn("rror", p.stdout + p.stderr)
        for d in sorted(model.dirs):
            self.assertEqual(listing(image, d or "/"), model.children(d), d)
        for path, data in sorted(model.files.items()):
            self.assertEqual(cat(image, path), bytes(data), path)
        self.assertEqual(volume_flags(image) & 1, 0, "dirty flag left set after unmount")
        self.assertEqual(record_problems(image), [])
        self.assertEqual(CHK.check(image), ([], []))

    # ---- operations ------------------------------------------------------
    def test_operations_read_back_by_ntfs3g(self):
        img = self.image(self._testMethodName + ".img")
        before = log_bytes(img)
        self.assertEqual(set(before), {0xff})
        out = Harness.ok(self, img,
            "mkdir", "/Docs", "mkdir", "/Docs/Sub dir", "create", "/Docs/README.TXT", "write", "/Docs/README.TXT", 0, 120, 1,
            "create", "/Docs/Sub dir/long file name with spaces.bin", "write", "/Docs/Sub dir/long file name with spaces.bin", 0, 300000, 2,
            "create", "/gap.bin", "write", "/gap.bin", 70000, 10, 3,
            "create", "/resident.txt", "write", "/resident.txt", 0, 200, 4, "write", "/resident.txt", 150, 3000, 5,
            "create", "/mv me.txt", "write", "/mv me.txt", 0, 50, 6, "mv", "/mv me.txt", "/Docs/Sub dir/moved.txt",
            "create", "/case.txt", "mv", "/case.txt", "/CASE.TXT",
            "attrib", "/Docs/README.TXT", "3", "times", "/gap.bin", "1d0000000000000", "1d1000000000000", "1d2000000000000",
            "free")
        self.assertIn("OK free 0", out)
        m = Model(); m.dirs |= {"/Docs", "/Docs/Sub dir"}
        m.files["/Docs/README.TXT"] = pattern(0, 120, 1)
        m.files["/Docs/Sub dir/long file name with spaces.bin"] = pattern(0, 300000, 2)
        m.files["/gap.bin"] = bytes(70000) + pattern(70000, 10, 3)
        m.files["/resident.txt"] = pattern(0, 150, 4) + pattern(150, 3000, 5)
        m.files["/Docs/Sub dir/moved.txt"] = pattern(0, 50, 6)
        m.files["/CASE.TXT"] = b""
        self.verify(img, m)
        # Attributes and times: our walk and ntfs-3g's ntfsinfo agree.
        files, _ = Harness.manifest(self, img)
        self.assertEqual(files["/Docs/README.TXT"][2] & 0x27, 0x03)   # SetFileAttributes semantics: exactly RO+H
        self.assertEqual(files["/gap.bin"][3:], (0x1d0000000000000, 0x1d1000000000000, 0x1d2000000000000))
        self.assertEqual(files["/resident.txt"][3], FT_2023)
        info = subprocess.run(["ntfsinfo", "-f", "-F", "/Docs/README.TXT", str(img)], capture_output=True, text=True, env=ENV).stdout
        self.assertIn("READONLY HIDDEN", info)
        info = subprocess.run(["ntfsinfo", "-f", "-F", "/gap.bin", str(img)], capture_output=True, text=True, env=ENV).stdout
        self.assertIn("File Creation Time:\t Fri Nov 14 11:41:59 2014 UTC", info)
        # The journal is empty (all 0xFF) and the dirty flag clear after unmount.
        self.assertEqual(set(log_bytes(img)), {0xff})

    def test_mount_without_writes_leaves_the_volume_byte_identical(self):
        img = self.image(self._testMethodName + ".img")
        Harness.ok(self, img, "create", "/a.txt", "write", "/a.txt", 0, 5000, 1)
        digest = sha(img)
        Harness.ok(self, img, "manifest", "free", "sync")
        self.assertEqual(sha(img), digest)

    def test_large_directory_split_merge_and_rename(self):
        img = self.image(self._testMethodName + ".img", mib=64)
        rng = random.Random(7); m = Model(); m.dirs.add("/d")
        names = sorted({rng.choice(["f", "file_", "A Rather Long Name ", "x" * rng.randint(20, 200)]) + str(rng.randint(0, 10**9))
                        for _ in range(900)})
        cmds = ["mkdir", "/d"]
        for n in names: cmds += ["create", f"/d/{n}"]; m.files[f"/d/{n}"] = b""
        Harness.ok(self, img, *cmds)
        self.verify(img, m)
        rng.shuffle(names); cut = int(len(names) * 0.7); cmds = []
        for n in names[:cut]: cmds += ["rm", f"/d/{n}"]; del m.files[f"/d/{n}"]
        Harness.ok(self, img, *cmds)
        self.verify(img, m)
        cmds = []
        for i, n in enumerate(names[cut:]):
            cmds += ["mv", f"/d/{n}", f"/r{i}_{n[:100]}"]; m.files[f"/r{i}_{n[:100]}"] = m.files.pop(f"/d/{n}")
        cmds += ["rmdir", "/d"]; m.dirs.discard("/d")
        Harness.ok(self, img, *cmds)
        self.verify(img, m)

    def test_random_operations_against_a_model(self):
        for seed, cluster in ((11, 512), (12, 1024), (13, 4096)):
            with self.subTest(seed=seed, cluster=cluster):
                img = self.image(f"{self._testMethodName}{seed}.img", mib=48, cluster=cluster)
                rng = random.Random(seed); m = Model()
                for _ in range(4):
                    cmds = []
                    for _ in range(40):
                        r = rng.random(); files = sorted(m.files); dirs = sorted(m.dirs)
                        if r < 0.25 or not files:
                            p = f"{rng.choice(dirs)}/{rng.choice(['a', 'file', 'Long Name', 'dos8.txt', 'x' * rng.randint(1, 80)])}{rng.randint(0, 99999)}"
                            if p in m.files or p in m.dirs: continue
                            if rng.random() < 0.2: cmds += ["mkdir", p]; m.dirs.add(p)
                            else: cmds += ["create", p]; m.files[p] = bytearray()
                        elif r < 0.55:
                            p = rng.choice(files); b = m.files[p]
                            off = rng.choice([0, len(b), rng.randint(0, len(b) + 5000), rng.randint(0, 200000)])
                            n = rng.choice([1, 100, 700, 4096, rng.randint(1, 70000), rng.randint(1, 400000)]); s = rng.randint(0, 255)
                            cmds += ["write", p, off, n, s]
                            if off > len(b): b.extend(bytes(off - len(b)))
                            b[off:off + n] = pattern(off, n, s)
                        elif r < 0.65:
                            p = rng.choice(files); size = rng.choice([0, 10, 500, 5000, rng.randint(0, 300000)]); b = m.files[p]
                            cmds += ["truncate", p, size]
                            if size < len(b): del b[size:]
                            else: b.extend(bytes(size - len(b)))
                        elif r < 0.8:
                            p = rng.choice(files); cmds += ["rm", p]; del m.files[p]
                        elif r < 0.85:
                            empty = [d for d in dirs if d and not m.children(d)]
                            if empty: p = rng.choice(empty); cmds += ["rmdir", p]; m.dirs.discard(p)
                        else:
                            p = rng.choice(files); q = f"{rng.choice(dirs)}/m{rng.randint(0, 99999)}"
                            if q in m.files or q in m.dirs: continue
                            cmds += ["mv", p, q]; m.files[q] = m.files.pop(p)
                    Harness.ok(self, img, *cmds)
                    self.verify(img, m)

    def test_errors_leave_the_volume_unchanged_and_consistent(self):
        img = self.image(self._testMethodName + ".img")
        Harness.ok(self, img, "mkdir", "/d", "mkdir", "/d/e", "create", "/d/f", "create", "/g")
        cases = [(("create", "/d/F"), -17), (("mkdir", "/G"), -17), (("rmdir", "/d"), -39),
                 (("mv", "/d", "/d/e/inner"), -22), (("mv", "/g", "/d/f"), -17), (("rm", "/missing"), -2)]
        for cmd, error in cases:
            with self.subTest(cmd=cmd):
                digest = sha(img)
                rc, out, _ = Harness.run(img, *cmd)
                self.assertIn(f"ERR {cmd[0]} {error}", out)
                self.assertEqual(sha(img), digest, "a refused operation wrote to the volume")
        m = Model(); m.dirs |= {"/d", "/d/e"}; m.files = {"/d/f": b"", "/g": b""}
        self.verify(img, m)

    def test_full_volume_reports_enospc_without_leaking(self):
        img = self.image(self._testMethodName + ".img", mib=8)
        out = Harness.ok(self, img, "free"); free = int(out.split("FREE ")[1].split()[0])
        fill = free - 512 * 1024
        out = Harness.ok(self, img, "create", "/fill", "write", "/fill", 0, fill, 2, "free")
        left = int(out.split("FREE ")[1].split()[0])
        self.assertLess(left, 1024 * 1024)
        rc, out, _ = Harness.run(img, "create", "/big", "write", "/big", 0, 1024 * 1024, 1, "free")
        self.assertIn("ERR write -28", out)
        self.assertIn(f"FREE {left} ", out)                  # the refused extension leaked nothing
        m = Model(); m.files = {"/big": b"", "/fill": pattern(0, fill, 2)}
        self.verify(img, m)

    # ---- mount policy and the journal -----------------------------------
    def damaged(self, kind):
        img = self.image(f"{self._testMethodName}-{kind}.img")
        Harness.ok(self, img, "create", "/data.txt", "write", "/data.txt", 0, 100, 1)
        if kind == "hibernated":
            Harness.ok(self, img, "create", "/hiberfil.sys", "write", "/hiberfil.sys", 0, 4096, 0)
            d = FullLayout(img)
            for number in range(24, d.records):
                p = d.record(number)
                if p[:4] != b"FILE" or not FIX.get16(p, 22) & 1: continue
                if any(FIX.get32(p, a) == 0x30 and "hiberfil.sys" in FIX.attr_name(p, a) or
                       (FIX.get32(p, a) == 0x30 and bytes(p[a + FIX.get16(p, a + 20) + 66:a + FIX.get16(p, a + 20) + 66 + 24]) ==
                        "hiberfil.sys".encode("utf-16le")) for a in FIX.attributes(p)):
                    a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x80)
                    d.f.seek(d.physical(FIX.runs(p, a), 0)); d.f.write(b"hibr")
            d.close()
        else:
            d = FullLayout(img)
            if kind == "dirty":
                p, a = d.data_attr(3, 0x70); FIX.put16(p, a + FIX.get16(p, a + 20) + 10, 1); d.save_record(3, p)
            else:
                p, a = d.data_attr(2); mapping = FIX.runs(p, a)
                for page in range(2):
                    idx = bytearray(4096); idx[:4] = b"RSTR"
                    FIX.put16(idx, 4, 32); FIX.put16(idx, 6, 9); FIX.put16(idx, 32, 1)
                    FIX.put32(idx, 16, 4096); FIX.put32(idx, 20, 4096); FIX.put16(idx, 24, 64)
                    FIX.put16(idx, 26, 0); FIX.put16(idx, 28, 1)
                    FIX.put16(idx, 64 + 8, 1); FIX.put16(idx, 64 + 20, 64)
                    # client in use (0) / no client (0xffff); RESTART_VOLUME_IS_CLEAN (2)
                    FIX.put16(idx, 64 + 12, 0 if kind == "recovery" else 0xffff)
                    FIX.put16(idx, 64 + 14, 0 if kind == "recovery" else 2)
                    d.f.seek(d.physical(mapping, page * 4096)); d.f.write(FIX.refix(idx))
            d.close()
        return img

    def test_dirty_recovery_and_hibernated_volumes_are_refused(self):
        for kind, reason in (("dirty", 3), ("recovery", 4), ("hibernated", 5)):
            with self.subTest(kind=kind):
                img = self.damaged(kind); digest = sha(img)
                rc, out, _ = Harness.run(img, "create", "/new.txt")
                self.assertIn(f"reason={reason}", out)
                self.assertIn("ERR mount", out)
                self.assertEqual(sha(img), digest)

    def test_clean_windows_journal_is_emptied_before_the_first_write(self):
        img = self.damaged("clean-log")
        self.assertNotEqual(set(log_bytes(img)), {0xff})
        digest = sha(img)
        Harness.ok(self, img, "manifest")                     # read-write mount, no mutation
        self.assertEqual(sha(img), digest)
        Harness.ok(self, img, "create", "/after.txt", "write", "/after.txt", 0, 10, 9)
        self.assertEqual(set(log_bytes(img)), {0xff})
        m = Model(); m.files = {"/data.txt": pattern(0, 100, 1), "/after.txt": pattern(0, 10, 9)}
        self.verify(img, m)

    # ---- power cuts ------------------------------------------------------
    def test_power_cut_at_every_write_request(self):
        base = self.image(self._testMethodName + "-base.img")
        big = [f"/big/entry number {i:04d} with a fairly long name to fill index blocks" for i in range(120)]
        setup = ["mkdir", "/big", "mkdir", "/keep", "mkdir", "/olddir"]
        for b in big: setup += ["create", b]
        for path, n, s in (("/keep/a.bin", 50000, 1), ("/keep/r.txt", 300, 2), ("/mv.txt", 200, 3),
                           ("/grow.bin", 10000, 4), ("/shrink.bin", 200000, 5), ("/del.bin", 30000, 6)):
            setup += ["create", path, "write", path, 0, n, s]
        Harness.ok(self, base, *setup)
        before = {p: cat(base, p) for p in ["/keep/a.bin", "/keep/r.txt", "/mv.txt", "/grow.bin", "/shrink.bin", "/del.bin"] + big}
        removed = big[::4]
        seq = ["create", "/big/zzz new entry", "write", "/grow.bin", 10000, 150000, 7, "truncate", "/shrink.bin", 1000,
               "mv", "/mv.txt", "/big/moved here.txt", "rm", "/del.bin", "rmdir", "/olddir", "mkdir", "/newdir",
               "create", "/newdir/n.txt", "write", "/newdir/n.txt", 0, 5000, 9, "attrib", "/keep/r.txt", "3"]
        for b in removed: seq += ["rm", b]
        work = OUT / (self._testMethodName + "-work.img")
        shutil.copyfile(base, work)
        out = Harness.ok(self, work, *seq)
        total = int(out.split("WRITES ")[1].split()[0])
        self.assertGreater(total, 50)
        base_digest = sha(base)
        untouched = ["/keep/a.bin", "/keep/r.txt"] + [b for b in big if b not in removed]
        grown = pattern(10000, 150000, 7)
        step = int(os.environ.get("NTFSW_CUT_STEP", "3"))
        checked = mirror_repairs = 0
        cuts = sorted(set(range(1, total + 1, step)) | {total})
        for n in cuts:
            for mode in ("none", "all", "last", "odd"):
                subprocess.run(["cp", "--reflink=auto", "--sparse=always", str(base), str(work)], check=True)
                rc, out, _ = Harness.run(work, *seq, cut=n, lost=mode)
                self.assertIn(f"CUT {n}", out)
                checked += 1; where = f"cut {n} lost {mode}"
                # Either nothing reached the disk or $MFT says chkdsk is due.
                if volume_flags(work) & 1 == 0: self.assertEqual(sha(work), base_digest, where)
                if cat(work, "/keep/r.txt") is None:
                    # A cut between a mirrored record ($Volume) and its
                    # $MFTMirr copy: ntfs-3g refuses the mismatch, $MFT stays
                    # dirty and chkdsk (here ntfsfix) restores the copy.
                    p = subprocess.run(["ntfsfix", "-n", str(work)], capture_output=True, text=True, env=ENV)
                    self.assertIn("$MFTMirr does not match $MFT (record 3)", p.stdout + p.stderr, where)
                    self.assertEqual(volume_flags(work) & 1, 1, f"{where}: clean $MFT beside a stale $MFTMirr")
                    subprocess.run(["ntfsfix", str(work)], capture_output=True, env=ENV)
                    mirror_repairs += 1
                for p in untouched: self.assertEqual(cat(work, p), before[p], f"{where}: {p}")
                g = cat(work, "/grow.bin")
                self.assertIsNotNone(g, where); self.assertIn(len(g), (10000, 160000), where)
                self.assertEqual(g[:10000], before["/grow.bin"], where)
                if len(g) == 160000:   # a new size only ever exposes the new data
                    self.assertEqual(g[10000:], grown, where)
                self.assertIn(cat(work, "/shrink.bin"), (before["/shrink.bin"], before["/shrink.bin"][:1000]), where)
                m1, m2 = cat(work, "/mv.txt"), cat(work, "/big/moved here.txt")
                self.assertTrue(m1 == before["/mv.txt"] or m2 == before["/mv.txt"], where)
                for p in ["/del.bin"] + removed: self.assertIn(cat(work, p), (None, before[p]), f"{where}: {p}")
                c = cat(work, "/newdir/n.txt")
                self.assertTrue(c is None or pattern(0, 5000, 9).startswith(c) or c == bytes(len(c)), where)
                # Our read-only mount still walks every directory.
                rc, out, _ = Harness.run(work, "check")
                self.assertIn("OK check 0", out, where)
        self.assertGreater(checked, 40)
        # Only the two $Volume writes (dirty set, dirty clear), each cut
        # between its copies in four loss modes; $MFT is dirty in every one
        # of them (review fix 5: a barrier between the copies).
        self.assertLessEqual(mirror_repairs, 8)
        subprocess.run(["cp", "--reflink=auto", "--sparse=always", str(base), str(work)], check=True)
        Harness.run(work, *seq, cut=total // 2, lost="all")
        rc, out, _ = Harness.run(work, "create", "/refused")
        self.assertIn("reason=3", out)

    # ---- cross-implementation and reader regression -----------------------
    def test_ntfs3g_extends_a_tree_built_by_ciukios(self):
        img = self.image(self._testMethodName + ".img")
        cmds = ["mkdir", "/t"]
        for i in range(150): cmds += ["create", f"/t/ciuki file {i:03d} with a long enough name"]
        Harness.ok(self, img, *cmds)
        host = FIX.HostNtfs(str(img))
        try:
            for i in range(60): host.directory(f"ntfs-3g dir {i:03d}", "/t")
        finally: host.close()
        m = Model(); m.dirs |= {"/t"} | {f"/t/ntfs-3g dir {i:03d}" for i in range(60)}
        for i in range(150): m.files[f"/t/ciuki file {i:03d} with a long enough name"] = b""
        self.verify(img, m)
        cmds = []
        for i in range(0, 60, 2): cmds += ["rmdir", f"/t/ntfs-3g dir {i:03d}"]; m.dirs.discard(f"/t/ntfs-3g dir {i:03d}")
        Harness.ok(self, img, *cmds)
        self.verify(img, m)

    def test_reader_rejects_a_negative_run_length(self):
        """Regression (fails on the f4-03 reader): run lengths are signed in
        NTFS mapping pairs; a 1-byte 0xCC length is corrupt for ntfs-3g and
        Windows and must not be read as 204 clusters."""
        img = self.image(self._testMethodName + ".img", cluster=512)
        Harness.ok(self, img, "create", "/runs.bin", "write", "/runs.bin", 0, 204 * 512, 1)
        self.assertEqual(cat(img, "/runs.bin"), pattern(0, 204 * 512, 1))
        d = FullLayout(img)
        for number in range(24, d.records):
            p = d.record(number)
            if p[:4] != b"FILE" or not FIX.get16(p, 22) & 1: continue
            a = next((a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x80 and p[a + 8]), None)
            if a is None or FIX.get64(p, a + 48) != 204 * 512: continue
            mp = a + FIX.get16(p, a + 32)
            self.assertEqual(p[mp] & 15, 2)                 # correctly encoded: 2-byte length 0x00cc
            lcn = bytes(p[mp + 3:mp + 3 + (p[mp] >> 4)])
            raw = bytes([0x01 | (len(lcn) << 4), 0xcc]) + lcn + b"\0"
            p[mp:mp + len(raw)] = raw
            d.save_record(number, p); break
        else: self.fail("fixture file not found")
        d.close()
        self.assertIn(cat(img, "/runs.bin"), (None, b""))  # ntfs-3g: corrupt mapping pairs
        rc, out, _ = Harness.run(img, "check")
        self.assertIn("BAD /runs.bin -5", out)

    # ---- phase 2: XP-volume write features ---------------------------------
    def test_short_names_are_generated_like_windows(self):
        """Regression (fails on the phase-1 engine, which wrote no DOS alias):
        names that are not DOS names get a WIN32 + DOS pair, ~1..~4 then the
        hash form; lower-case 8.3 names stay one WIN32_AND_DOS name."""
        img = self.image(self._testMethodName + ".img")
        cmds = ["mkdir", "/Program Files", "create", "/readme.txt", "create", "/UPPER.TXT"]
        for i in range(6): cmds += ["create", f"/Long File Name {i}.text"]
        cmds += ["create", "/Program Files/My App.exe", "create", "/.profile", "create", "/a+b,c.txt"]
        Harness.ok(self, img, *cmds)
        names = dos_names(img, "/")
        for alias in ("LONGFI~1.TEX", "LONGFI~2.TEX", "LONGFI~3.TEX", "LONGFI~4.TEX", "PROGRA~1", "readme.txt",
                      "UPPER.TXT", "3028~1.PRO", "A_B_C~1.TXT"):
            self.assertIn(alias, names)
        # Round 3: the fifth and sixth take Windows' checksum form (vectors of
        # RtlGenerate8dot3Name, see test_short_names_match_windows_vectors).
        hashed = sorted(n for n in names if re.fullmatch(r"LO[0-9A-F]{4}~1\.TEX", n))
        self.assertEqual(hashed, ["LOA3F1~1.TEX", "LOA3FF~1.TEX"], names)
        self.assertNotIn("README.TXT", names)
        self.assertEqual(cat(img, "/PROGRA~1/MYAPP~1.EXE"), b"")
        # Rename and remove through either name drop the whole pair.
        Harness.ok(self, img, "write", "/LONGFI~1.TEX", 0, 3000, 5, "mv", "/LONGFI~1.TEX", "/Renamed Long Name.text",
                   "rm", "/Long File Name 1.text", "mv", "/Program Files/My App.exe", "/Program Files/SHORT.EXE")
        names = dos_names(img, "/")
        self.assertNotIn("LONGFI~1.TEX", names); self.assertNotIn("LONGFI~2.TEX", names)
        self.assertIn("RENAME~1.TEX", names)
        self.assertEqual(dos_names(img, "/Program Files"), ["SHORT.EXE"])
        self.assertEqual(cat(img, "/RENAME~1.TEX"), pattern(0, 3000, 5))
        m = Model(); m.dirs.add("/Program Files")
        m.files = {"/readme.txt": b"", "/UPPER.TXT": b"", "/.profile": b"", "/a+b,c.txt": b"",
                   "/Program Files/SHORT.EXE": b"", "/Renamed Long Name.text": pattern(0, 3000, 5)}
        for i in range(2, 6): m.files[f"/Long File Name {i}.text"] = b""
        self.verify(img, m)

    # Vectors computed by ReactOS RtlGenerate8dot3Name (sdk/lib/rtl/dos8dot3.c,
    # commit 30f2ad7949), compiled unchanged around a UNICODE_STRING shim with
    # AllowExtendedCharacters FALSE (the NTFS default); see
    # docs/validation/fx-bc-ntfsw.md, round 3. Each list is the order of
    # creation in one directory, so later names collide with earlier aliases.
    WINDOWS_8DOT3 = [
        ("/v1", [("Program Files A.txt", "PROGRA~1.TXT"), ("Program Files B.txt", "PROGRA~2.TXT"),
                 ("Program Files C.txt", "PROGRA~3.TXT"), ("Program Files D.txt", "PROGRA~4.TXT"),
                 ("Program Files E.txt", "PR5102~1.TXT"), ("Program Files F.txt", "PR5502~1.TXT"),
                 ("Program Files G.txt", "PR5902~1.TXT")]),
        ("/v2", [("My Documents 1", "MYDOCU~1"), ("My Documents 2", "MYDOCU~2"), ("My Documents 3", "MYDOCU~3"),
                 ("My Documents 4", "MYDOCU~4"), ("My Documents 5", "MY5AFB~1")]),
        ("/v3", [("a b.cfg", "AB26D3~1.CFG"), ("x y.cfg", "XY2064~1.CFG"), ("Setup [old].exe", "SETUP_~1.EXE"),
                 ("photo+1.jpeg", "PHOTO_~1.JPE"), ("na\u00efve.txt", "NAVE~1.TXT"), (".profile", "3028~1.PRO")]),
    ]

    def test_short_names_match_windows_vectors(self):
        """Regression (fails on the round-2 FNV-1a checksum and its 2-character
        bases without a checksum): 8.3 aliases equal Windows NT/XP's for every
        collision count, readable by ntfs-3g through the alias."""
        img = self.image(self._testMethodName + ".img")
        cmds = []
        for directory, pairs in self.WINDOWS_8DOT3:
            cmds += ["mkdir", directory]
            for long_name, _ in pairs: cmds += ["create", f"{directory}/{long_name}", "write", f"{directory}/{long_name}", 0, 10, len(long_name)]
        Harness.ok(self, img, *cmds)
        m = Model()
        for directory, pairs in self.WINDOWS_8DOT3:
            m.dirs.add(directory)
            self.assertEqual(sorted(dos_names(img, directory)), sorted(alias for _, alias in pairs), directory)
            for long_name, alias in pairs:
                data = pattern(0, 10, len(long_name)); m.files[f"{directory}/{long_name}"] = data
                self.assertEqual(cat(img, f"{directory}/{alias}"), data, alias)
        self.verify(img, m)

    # ---- round 3: barriers per transaction, not per cluster run -------------
    def test_small_appends_batch_their_barriers(self):
        """Regression (fails on round 2, which flushed the device once per
        append: 2047 barriers per MiB of 512-byte appends): appends inside the
        preallocated step need no barrier; the step grows by 1/8 of the file,
        and the excess is trimmed at the next ordering point."""
        img = self.image(self._testMethodName + ".img", mib=64)
        out = Harness.ok(self, img, "create", "/log.txt", "appends", "/log.txt", 2048, 512, 3)
        flushes = int(out.split("APPENDS 2048 512 FLUSHES ")[1].split()[0])
        self.assertLessEqual(flushes, 32, out[-500:])          # per MiB written
        m = Model(); m.files = {"/log.txt": pattern(0, 2048 * 512, 3)}
        self.verify(img, m)
        info = subprocess.run(["ntfsinfo", "-F", "/log.txt", str(img)], capture_output=True, text=True, env=ENV).stdout
        self.assertIn("Allocated size:\t\t 1048576 (0x100000)", info)   # the step was trimmed at unmount
        # Appends interleaved with namespace changes still publish and trim.
        out = Harness.ok(self, img, "appends", "/log.txt", 100, 700, 3, "create", "/other", "appends", "/log.txt", 50, 300, 3)
        size = 2048 * 512 + 100 * 700 + 50 * 300
        m.files = {"/log.txt": pattern(0, size, 3), "/other": b""}
        self.verify(img, m)

    def test_power_cut_during_appends_never_exposes_stale_clusters(self):
        """Valid data length (Windows ValidDataLength): after a cut, an
        appended file holds its old bytes, then the new ones, then possibly
        zeros up to its size; never the bytes a deleted file left in the
        clusters it now owns."""
        base = self.image(self._testMethodName + "-base.img", mib=32)
        Harness.ok(self, base, "create", "/stale.bin", "write", "/stale.bin", 0, 3 << 20, 99, "rm", "/stale.bin",
                   "create", "/keep.txt", "write", "/keep.txt", 0, 5000, 7,
                   "create", "/log.txt", "write", "/log.txt", 0, 10000, 3)
        seq = ["appends", "/log.txt", 400, 512, 3, "sync", "appends", "/log.txt", 300, 1000, 3]
        final = 10000 + 400 * 512 + 300 * 1000
        want = pattern(0, final, 3)  # the deleted file's bytes differ from want at every offset
        work = OUT / (self._testMethodName + "-work.img")
        shutil.copyfile(base, work)
        out = Harness.ok(self, work, *seq)
        total = int(out.split("WRITES ")[1].split()[0])
        step = max(1, total // int(os.environ.get("NTFSW_APPEND_CUTS", "40")))
        checked = 0
        for n in sorted(set(range(1, total + 1, step)) | {total}):
            for mode in ("none", "all", "odd"):
                subprocess.run(["cp", "--reflink=auto", "--sparse=always", str(base), str(work)], check=True)
                Harness.run(work, *seq, cut=n, lost=mode)
                where = f"cut {n} lost {mode}"
                if cat(work, "/keep.txt") is None:
                    subprocess.run(["ntfsfix", str(work)], capture_output=True, env=ENV)
                self.assertEqual(cat(work, "/keep.txt"), pattern(0, 5000, 7), where)
                got = cat(work, "/log.txt")
                self.assertIsNotNone(got, where)
                self.assertGreaterEqual(len(got), 10000, where); self.assertLessEqual(len(got), final, where)
                valid = 0                                                     # first difference from the data
                while valid < len(got) and got[valid:valid + 4096] == want[valid:valid + 4096]: valid += 4096
                valid = min(valid, len(got))
                while valid < len(got) and got[valid] == want[valid]: valid += 1
                self.assertTrue(got[valid:] == bytes(len(got) - valid), f"{where}: non-zero bytes past offset {valid}")
                rc, out, _ = Harness.run(work, "check")
                self.assertIn("OK check 0", out, where)
                checked += 1
        self.assertGreater(checked, 60)

    # ---- review fixes (Codex review of c0f7b559b) ----------------------------
    def mirror_state(self, img):
        """Flags of $Volume in record 3 of $MFT and of $MFTMirr."""
        d = FullLayout(img)
        try:
            out = []
            for base in (d.mft, d.mirror):
                d.f.seek(base + 3 * d.record_size); p = FIX.unfix(d.f.read(d.record_size))
                a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x70)
                out.append(FIX.get16(p, a + FIX.get16(p, a + 20) + 10))
            return tuple(out)
        finally: d.close()

    def test_dirty_flag_clear_never_leaves_a_stale_mirror(self):
        """Review fix 5 (fails on 05b9631fa: the $MFTMirr copy and the primary
        that clear the dirty flag shared one flush window, so a cut there
        could keep the primary alone: a clean volume beside a dirty mirror,
        which ntfs-3g refuses). Every flush is cut in every loss mode."""
        base = self.image(self._testMethodName + "-base.img")
        seq = ["create", "/a.txt", "write", "/a.txt", 0, 5000, 1]
        work = OUT / (self._testMethodName + "-work.img"); shutil.copyfile(base, work)
        out = Harness.ok(self, work, *seq)
        flushes = int(out.split("FLUSHES ")[1].split()[0])
        self.assertEqual(self.mirror_state(work), (0, 0))
        for n in range(1, flushes + 1):
            for mode in ("none", "all", "last", "first", "odd"):
                subprocess.run(["cp", "--reflink=auto", "--sparse=always", str(base), str(work)], check=True)
                Harness.run(work, *seq, cutflush=n, lost=mode)
                primary, mirror = self.mirror_state(work); where = f"flush {n} lost {mode}"
                # A clean primary needs an identical copy; a dirty one sends
                # Windows to chkdsk, which restores the copy.
                if not primary & 1: self.assertEqual(mirror, primary, where)
                if not primary & 1:
                    p = subprocess.run(["ntfsfix", "-n", str(work)], capture_output=True, text=True, env=ENV)
                    self.assertEqual(p.returncode, 0, f"{where}: {p.stdout} {p.stderr}")

    def test_link_count_counts_the_dos_alias(self):
        """Review fix 2 (fails on 05b9631fa: a WIN32 + DOS pair was written with
        link count 1, so ntfs-3g's delete freed the record after the first
        name and left the alias in the index; and an alias made by ntfs-3g
        was not counted by our delete, which kept an orphan record)."""
        img = self.image(self._testMethodName + ".img")
        Harness.ok(self, img, "create", "/Long File Name.txt", "write", "/Long File Name.txt", 0, 3000, 1,
                   "mkdir", "/Some Directory")
        d = FullLayout(img)
        try: self.assertEqual(FIX.get16(d.record(inode_of(img, "/Long File Name.txt")), 18), 2)
        finally: d.close()
        host = FIX.HostNtfs(str(img))
        try: host.delete("Long File Name.txt")
        finally: host.close()
        self.assertEqual(dos_names(img, "/"), ["SOMEDI~1"])
        m = Model(); m.dirs.add("/Some Directory"); self.verify(img, m)
        # An alias made by ntfs-3g (ntfs_set_ntfs_dos_name: link count 2),
        # deleted by Ciuki: both index entries and the record go.
        Harness.ok(self, img, "create", "/longername.text")
        host = FIX.HostNtfs(str(img))
        try: host.alias("longername.text", "LONGER~1.TEX")
        finally: host.close()
        number = inode_of(img, "/longername.text")
        d = FullLayout(img)
        try: self.assertEqual(FIX.get16(d.record(number), 18), 2)
        finally: d.close()
        Harness.ok(self, img, "rm", "/longername.text")
        d = FullLayout(img)
        try:
            p = d.record(number); self.assertEqual(FIX.get16(p, 22) & 1, 0, "record still in use")
        finally: d.close()
        self.assertFalse(mft_bitmap_bit(img, number), "MFT bitmap still set")
        self.verify(img, m)
        # Hard links (ntfs-3g) plus an alias: removing one link keeps the
        # record with the right count, removing the last frees it.
        Harness.ok(self, img, "create", "/Linked Long Name.dat", "write", "/Linked Long Name.dat", 0, 100, 2)
        host = FIX.HostNtfs(str(img))
        try: host_link(host, "/Linked Long Name.dat", "/Some Directory", "second.dat")
        finally: host.close()
        number = inode_of(img, "/Linked Long Name.dat")
        d = FullLayout(img)
        try: self.assertEqual(FIX.get16(d.record(number), 18), 3)
        finally: d.close()
        Harness.ok(self, img, "rm", "/Linked Long Name.dat")
        d = FullLayout(img)
        try: p = d.record(number); self.assertEqual((FIX.get16(p, 22) & 1, FIX.get16(p, 18)), (1, 1))
        finally: d.close()
        m.files = {"/Some Directory/second.dat": pattern(0, 100, 2)}; self.verify(img, m)
        Harness.ok(self, img, "rm", "/Some Directory/second.dat")
        self.assertFalse(mft_bitmap_bit(img, number))
        m.files = {}; self.verify(img, m)

    def test_rename_into_a_full_record_keeps_the_file(self):
        """Review fix 4 (fails on 05b9631fa: on a 1024-byte record, A.TXT with
        600 resident bytes renamed to a 204-character name returned ENOSPC
        after both names had left the index). The resident data now moves out
        first, as Windows does, and the rename succeeds; a case-only rename
        of a full record too."""
        img = self.image(self._testMethodName + ".img")
        long_name = "L" * 200 + ".txt"
        Harness.ok(self, img, "create", "/A.TXT", "write", "/A.TXT", 0, 600, 1, "sync", "mv", "/A.TXT", "/" + long_name)
        self.assertIsNone(cat(img, "/A.TXT"))
        self.assertEqual(cat(img, "/" + long_name), pattern(0, 600, 1))
        Harness.ok(self, img, "create", "/case.txt", "write", "/case.txt", 0, 700, 2, "mv", "/case.txt", "/CASE.TXT")
        m = Model(); m.files = {"/" + long_name: pattern(0, 600, 1), "/CASE.TXT": pattern(0, 700, 2)}
        self.verify(img, m)

    # ---- review fixes 2 (Codex review of c641847c6) ----------------------
    def free_bytes(self, image):
        rc, out, err = Harness.run(image, "free")
        m = re.search(r"FREE (\d+)", out)
        return int(m.group(1)) if m else None

    def vol_state(self, image):
        """What a failed operation must leave as it was: the strict walk (names,
        sizes, hashes), free space, ntfs-3g's checks, the dirty flag, the MFT
        checks, and the directories' index allocations."""
        rc, out, err = Harness.run(image, "check")
        self.assertEqual(rc, 0, out[-500:] + err[-500:])
        walk = sorted(l.rsplit(" ", 4)[0] if l.startswith("FILE ") else l.rsplit(" ", 1)[0]
                      for l in out.splitlines() if l.startswith(("FILE ", "DIR ")))
        problems = []
        for tool in (["ntfsfix", "-n"], ["ntfsresize", "--check", "-f"]):
            p = subprocess.run(tool + [str(image)], capture_output=True, text=True, env=ENV)
            if p.returncode or "rror" in p.stdout + p.stderr: problems.append(tool[0])
        if volume_flags(image) & 1: problems.append("dirty")
        problems += record_problems(image)
        problems += CHK.check(image)[0]   # fx-ntfswrite: the chkdsk-style stages too
        return walk, self.free_bytes(image), problems, index_bytes(image)

    def fault_sweep(self, name, setup, op, post=2):
        """Fails each write request of op once (--failwrite: a transient device
        error). The result is the state before op, or (op reported success)
        the state after it. Two outcomes are allowed besides: a failure after
        the index of the destination grew (names_prepare's splits stay, so free
        space is lower by exactly the index growth, nothing else differs), and,
        for the last two requests of an operation that frees a record or
        cleans up extension records after its commit point (post: the last
        three for a file with extension records, which follow its base out
        of use), the completed operation with the volume left dirty for
        chkdsk and only leaks. Returns the counts."""
        base = OUT / f"{self._testMethodName}-{name}.img"; work = OUT / f"{self._testMethodName}-{name}-w.img"
        mkimg(base); setup(base)
        shutil.copyfile(base, work)
        before = self.vol_state(work)
        out = Harness.ok(self, work, "writes", *op, "writes")
        first, last = (int(x) for x in re.findall(r"AT (\d+)", out))
        after = self.vol_state(work)
        self.assertEqual((before[2], after[2]), ([], []), name)
        self.assertNotEqual(before[0], after[0], name)
        counts = {"before": 0, "after": 0, "index": 0, "post": 0}
        for n in range(first + 1, last + 1):
            shutil.copyfile(base, work)
            rc, out, err = Harness.run(work, *op, fail=n)
            self.assertIn(f"FAILED {n}", out, name)
            done = all(l.startswith("OK") for l in out.splitlines()
                       if l.startswith(("OK ", "ERR ")) and not l.endswith(("umount 0", "umount -5")))
            st = self.vol_state(work); where = f"{name}: request {n} failed, op {'OK' if done else 'ERR'}, {st}"
            if done: self.assertEqual(st, after, where); counts["after"] += 1
            elif st == before: counts["before"] += 1
            elif (st[0] == before[0] and st[1] is not None and before[1] - st[1] == st[3] - before[3] > 0
                  # fx-ntfswrite: a root in an extension record whose store
                  # failed after the base's (bitmap, runs) leaves the new
                  # block marked and unreferenced: index growth, a leak.
                  and all(re.fullmatch(r"dir \d+: \$I30 block \d+ bit 1 reached 0", x) for x in st[2])):
                counts["index"] += 1
            else:
                self.assertGreaterEqual(n, last - (post - 1), where)
                self.assertEqual(st[0], after[0], where)
                self.assertTrue(st[2] and all(x in ("dirty", "$Volume: dirty flag set") or x.startswith("bitmap/in-use")
                                              or x.startswith("$MFT bitmap: record") and x.endswith("bit 1 in use 0")
                                              or x.startswith("$Bitmap: cluster") and x.endswith("marked 1, owned 0")
                                              or x.endswith("(leak)") or x.startswith("orphan extension record")
                                              or x.endswith("(orphan extension record)") for x in st[2]), where)
                counts["post"] += 1
        for p in (base, work): p.unlink()
        counts["requests"] = last - first
        return counts

    def test_rename_into_a_full_directory_keeps_the_source(self):
        """Review fixes 2, P1 (fails on c641847c6: on an 8 MiB volume with 4096
        bytes free, moving /A.TXT (600 bytes) into /d under a 204-character
        name returned ENOSPC after both names had left the index). Link first,
        as ntfs-3g's ntfs_fuse_rename: the destination index is prepared,
        keeping free the clusters the record step needs (names_reserve), and
        only a complete new link lets the old one go. Refused with 4 KiB free
        (the destination needs two index blocks, the data one cluster):
        nothing changes, free space included. With 8 KiB, the one index block
        that fitted stays (in use, accounted), nothing else changes. With
        12 KiB the rename succeeds."""
        target = "/d/" + "Z" * 204
        for spare, ok in ((4096, False), (8192, False), (12288, True)):
            img = self.image(f"{self._testMethodName}-{spare}.img", mib=8)
            cmds = ["mkdir", "/d", "create", "/A.TXT", "write", "/A.TXT", 0, 600, 1]
            for i in range(6): cmds += ["create", "/d/" + chr(65 + i) * 197]
            Harness.ok(self, img, *cmds)
            free = self.free_bytes(img)
            Harness.ok(self, img, "create", "/fill", "write", "/fill", 0, free - spare, 2)
            self.assertEqual(self.free_bytes(img), spare)
            before = self.vol_state(img)
            rc, out, err = Harness.run(img, "mv", "/A.TXT", target, "free")
            m = Model(); m.dirs.add("/d"); m.files = {"/d/" + chr(65 + i) * 197: b"" for i in range(6)}
            m.files["/fill"] = pattern(0, free - spare, 2)
            if ok:
                self.assertIn("OK mv 0", out, out[-500:] + err[-500:])
                m.files[target] = pattern(0, 600, 1); self.verify(img, m)
                continue
            self.assertIn("ERR mv -28", out, out[-500:] + err[-500:])
            st = self.vol_state(img)                               # remounted, ntfs-3g checks
            self.assertEqual((st[0], st[2]), (before[0], before[2]))
            # Free space is unchanged but for index blocks a split made and
            # kept (names_prepare: a valid tree, in use, no leak).
            self.assertEqual(before[1] - st[1], st[3] - before[3])
            self.assertIn(f"FREE {st[1]} ", out)                   # the same count in the mount
            if spare == 4096: self.assertEqual(st, before)         # the review's case: nothing at all
            m.files["/A.TXT"] = pattern(0, 600, 1); self.verify(img, m)

    def test_rename_of_a_file_full_of_links_leaks_nothing(self):
        """Review fixes 2, P2 (fails on c641847c6: a 150-byte /A.TXT with four
        hard links made by ntfs-3g; the rename moved the resident data and
        descriptor to clusters, then refused with ENOSPC and kept both clusters
        and two extension records). The data still moves out (one cluster),
        the new names go to an extension record (ntfs-3g's ntfs_attr_add), and
        the rename succeeds; refused on a full volume, nothing changes."""
        for full in (False, True):
            img = self.image(f"{self._testMethodName}-{int(full)}.img")
            Harness.ok(self, img, "create", "/A.TXT", "write", "/A.TXT", 0, 150, 1)
            host = FIX.HostNtfs(str(img))
            try:
                for i in range(4): host_link(host, "/A.TXT", "/", f"link{i}" + "x" * 60)
            finally: host.close()
            if full:
                free = self.free_bytes(img)
                Harness.ok(self, img, "create", "/fill", "write", "/fill", 0, free, 2)
                self.assertEqual(self.free_bytes(img), 0)
            before = self.vol_state(img)
            rc, out, err = Harness.run(img, "mv", "/A.TXT", "/" + "N" * 200)
            m = Model(); m.files = {f"/link{i}" + "x" * 60: pattern(0, 150, 1) for i in range(4)}
            if full:
                self.assertIn("ERR mv -28", out, out[-500:] + err[-500:])
                self.assertEqual(self.vol_state(img), before)
                m.files["/A.TXT"] = pattern(0, 150, 1); m.files["/fill"] = pattern(0, free, 2)
                self.verify(img, m); continue
            self.assertIn("OK mv 0", out, out[-500:] + err[-500:])
            self.assertEqual(before[1] - self.free_bytes(img), 4096)   # the data's one cluster, nothing else
            m.files["/" + "N" * 200] = pattern(0, 150, 1); self.verify(img, m)
            d = FullLayout(img)
            try:
                p = d.record(inode_of(img, "/" + "N" * 200))
                self.assertEqual(FIX.get16(p, 18), 6)                  # 4 links + long name + alias
                self.assertIsNotNone(attribute_list(d, p))
            finally: d.close()
            self.assertIn("NNNNNN~1", dos_names(img, "/"))

    def namespace_scenarios(self):
        long = "Long File Name.txt"
        def basic(img):
            Harness.ok(self, img, "mkdir", "/Dir Two", "create", "/" + long, "write", "/" + long, 0, 600, 1,
                       "create", "/case.txt", "write", "/case.txt", 0, 300, 2, "mkdir", "/Sub Folder",
                       "create", "/Sub Folder/inner file.dat", "write", "/Sub Folder/inner file.dat", 0, 5000, 3)
        def links(img):
            Harness.ok(self, img, "create", "/A.TXT", "write", "/A.TXT", 0, 150, 1, "mkdir", "/Other Dir")
            host = FIX.HostNtfs(str(img))
            try:
                for i in range(4): host_link(host, "/A.TXT", "/", f"link{i}" + "x" * 60)
                host_link(host, "/A.TXT", "/Other Dir", "elsewhere.dat")
            finally: host.close()
        def alias3g(img):
            Harness.ok(self, img, "create", "/longername.text", "write", "/longername.text", 0, 900, 4)
            host = FIX.HostNtfs(str(img))
            try: host.alias("longername.text", "LONGER~1.TEX")
            finally: host.close()
        def split(img):
            cmds = ["mkdir", "/d", "create", "/A.TXT", "write", "/A.TXT", 0, 600, 1]
            for i in range(6): cmds += ["create", "/d/" + chr(65 + i) * 197]
            Harness.ok(self, img, *cmds)
        def big(img):
            cmds = ["mkdir", "/big"]
            for i in range(120): cmds += ["create", f"/big/File number {i:03d} with a long name.txt"]
            for i in list(range(1, 40)) + list(range(41, 80)): cmds += ["rm", f"/big/File number {i:03d} with a long name.txt"]
            Harness.ok(self, img, *cmds)
        # fx-ntfswrite: a root and resident $DATA an attribute list keeps in
        # extension records, and a folder record full to the last byte.
        def moved(img):
            Harness.ok(self, img, "create", "/A.TXT", "write", "/A.TXT", 0, 600, 1)
            self.moved_root_folder(img)
            Harness.ok(self, img, *[x for i in range(30) for x in ("create", f"/Moved Root/entry {i:02d} with a long name to fill blocks")])
        def fullrec(img):
            full_record_folder(img, "D" * 255)
        def resext(img):
            Harness.ok(self, img, "create", "/res.txt", "write", "/res.txt", 0, 300, 3)
            move_to_extension(img, inode_of(img, "/res.txt"), 0x80, "")
        x60 = "x" * 60
        return {
            "rename": [("into a directory that splits", split, ["mv", "/A.TXT", "/d/" + "Z" * 204]),
                       ("across directories", basic, ["mv", "/" + long, "/Dir Two/Another Long Name.txt"]),
                       ("within a directory", basic, ["mv", "/" + long, "/Renamed Long Name.txt"]),
                       ("case only", basic, ["mv", "/case.txt", "/CASE.TXT"]),
                       ("to its own alias", basic, ["mv", "/" + long, "/longfi~1.txt"]),
                       ("of a directory", basic, ["mv", "/Sub Folder", "/Dir Two/Moved Folder"]),
                       ("through an ntfs-3g alias", alias3g, ["mv", "/LONGER~1.TEX", "/renamed through alias.text"]),
                       ("names to an extension record", links, ["mv", "/A.TXT", "/" + "N" * 200]),
                       ("of an ntfs-3g link to another directory", links, ["mv", "/link0" + x60, "/Other Dir/moved name.dat"]),
                       ("case only of an ntfs-3g link", links, ["mv", "/link1" + x60, "/LINK1" + x60.upper()]),
                       ("in a large directory", big, ["mv", "/big/File number 040 with a long name.txt", "/moved out of big.txt"]),
                       ("into a folder whose root is in an extension record", moved, ["mv", "/A.TXT", "/Moved Root/renamed into it.txt"]),
                       ("out of a folder whose root is in an extension record", moved, ["mv", "/Moved Root/first.txt", "/out.txt"])],
            "other": [("delete with an alias", basic, ["rm", "/" + long]),
                      ("delete with an ntfs-3g alias", alias3g, ["rm", "/longername.text"]),
                      ("delete of a link held in an extension record", links, ["rm", "/link2" + x60]),
                      ("delete in a large directory", big, ["rm", "/big/File number 040 with a long name.txt"]),
                      ("create with an alias", basic, ["create", "/Brand New Long Name.txt"]),
                      ("mkdir with an alias", basic, ["mkdir", "/Brand New Directory"]),
                      ("create in a large directory", big, ["create", "/big/File number 0405 inserted.txt"]),
                      ("create in a folder whose root is in an extension record", moved, ["create", "/Moved Root/entry 05b inserted.txt"]),
                      ("delete in a folder whose root is in an extension record", moved, ["rm", "/Moved Root/entry 07 with a long name to fill blocks"]),
                      ("first entry of a full folder record", fullrec, ["create", "/" + "D" * 255 + "/first.txt"]),
                      ("rewrite of resident data in an extension record", resext, ["write", "/res.txt", 100, 50, 5]),
                      ("resident data in an extension record made non-resident", resext, ["write", "/res.txt", 3000, 100, 6]),
                      ("delete of resident data in an extension record", resext, ["rm", "/res.txt"], 3)]}

    def run_sweeps(self, kind):
        totals = {}
        for name, setup, op, *post in self.namespace_scenarios()[kind]:
            with self.subTest(name):
                c = self.fault_sweep(name.replace(" ", "-"), setup, op, *post)
                for k, n in c.items(): totals[k] = totals.get(k, 0) + n
        print(f"\n{self._testMethodName}: {totals}")
        return totals

    def test_renames_survive_a_failed_write_anywhere(self):
        """Review fixes 2 (fails on c641847c6): every write request of each
        rename fails once; the source stays intact and nothing leaks."""
        self.assertGreater(self.run_sweeps("rename")["requests"], 100)

    def test_deletes_and_creates_survive_a_failed_write_anywhere(self):
        """Review fixes 2 (fails on c641847c6): the same for delete (aliases,
        ntfs-3g links in extension records, internal index entries), create
        and mkdir."""
        self.assertGreater(self.run_sweeps("other")["requests"], 40)

    def test_mft_with_attribute_list_grows_consistently(self):
        """Review fix 1 (fails on 05b9631fa: growing an $MFT whose $DATA continues
        in an extension record rewrote record 0's extent with the whole
        runlist and left the list and the extension extent as they were; the
        volume no longer mounted). The last extent takes the new runs, record
        0 the sizes; ntfs-3g mounts and reads every file."""
        img = self.image(self._testMethodName + ".img", mib=64)
        mft_with_attribute_list(img)
        for tool in (["ntfsfix", "-n"], ["ntfsresize", "--check", "-f"]):
            p = subprocess.run([*tool, str(img)], capture_output=True, text=True, env=ENV)
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)    # the fixture itself is valid
        d = FullLayout(img)
        try: records_before = d.records
        finally: d.close()
        cmds = []
        for i in range(150): cmds += ["create", f"/file{i:03d}.dat", "write", f"/file{i:03d}.dat", 0, 100, i % 250]
        Harness.ok(self, img, *cmds)
        d = FullLayout(img)
        try:
            self.assertGreater(d.records, records_before)                # $MFT grew
            self.assertIsNotNone(attribute_list(d, d.record(0)))       # still listed
            q = d.record(16); a = next(a for a in FIX.attributes(q) if FIX.get32(q, a) == 0x80)
            self.assertGreater(FIX.get64(q, a + 24), FIX.get64(q, a + 16))  # the last extent took the new runs
        finally: d.close()
        m = Model(); m.files = {f"/file{i:03d}.dat": pattern(0, 100, i % 250) for i in range(150)}
        self.verify(img, m)

    def sparse_file(self, img, name, writes):
        """libntfs-3g writes leave holes: a sparse $DATA (flag 0x8000)."""
        host = FIX.HostNtfs(str(img))
        try:
            root = host.inode("/"); utf = C.create_string_buffer(name.encode("utf-16le"))
            p = host.lib.ntfs_create(root, 0, utf, len(name), 0o100000); self.assertTrue(p)
            a = host.lib.ntfs_attr_open(p, 0x80, None, 0); self.assertTrue(a)
            for off, data in writes:
                self.assertEqual(host.lib.ntfs_attr_pwrite(a, off, len(data), C.c_char_p(data)), len(data))
            host.lib.ntfs_attr_close(a); host.lib.ntfs_inode_close(p); host.lib.ntfs_inode_close(root)
        finally: host.close()

    def test_filling_a_whole_sparse_run_is_kept(self):
        """Review fix 3 (fails on c0f7b559b/05b9631fa: the runlist change was
        detected by the run count; one hole replaced by one allocated run kept
        it, the record was not rewritten and the write read back as zeros)."""
        img = self.image(self._testMethodName + ".img", mib=32)
        self.sparse_file(img, "hole.bin", ((0, b"A" * 4096), (8192, b"C" * 4096)))
        Harness.ok(self, img, "write", "/hole.bin", 4096, 4096, 5, "sync")
        model = b"A" * 4096 + pattern(4096, 4096, 5) + b"C" * 4096
        self.assertEqual(cat(img, "/hole.bin"), model)
        m = Model(); m.files = {"/hole.bin": model}
        self.verify(img, m)

    def test_sparse_files_allocate_on_write(self):
        """Regression (fails on the phase-1 engine: sparse $DATA was refused):
        writes into holes allocate only the touched clusters, growth keeps
        holes, the 72-byte header carries the allocated (compressed) size."""
        img = self.image(self._testMethodName + ".img", mib=64)
        Harness.ok(self, img, "create", "/blocker")
        self.sparse_file(img, "sparse.bin", ((10 << 20, b"S" * 5000), (0, b"0123456789")))
        model = bytearray((10 << 20) + 5000); model[:10] = b"0123456789"; model[10 << 20:] = b"S" * 5000
        Harness.ok(self, img, "write", "/sparse.bin", 5000000, 7000, 3, "write", "/sparse.bin", 20000000, 100, 4,
                   "truncate", "/sparse.bin", 30000000, "write", "/sparse.bin", 29999990, 10, 6)
        model[5000000:5007000] = pattern(5000000, 7000, 3); model.extend(bytes(30000000 - len(model)))
        model[20000000:20000100] = pattern(20000000, 100, 4); model[29999990:] = pattern(29999990, 10, 6)
        d = FullLayout(img)
        try:
            p, a = d.data_attr(inode_of(img, "/sparse.bin"))
            self.assertEqual(FIX.get16(p, a + 12) & 0x8000, 0x8000)
            real = sum(length for _, lcn, length in FIX.runs(p, a) if lcn is not None)
            self.assertEqual(FIX.get64(p, a + 64), real * d.cluster)
            self.assertLessEqual(real, 10)           # 3 from ntfs-3g, 3 + 1 + 1 written, never the holes
        finally: d.close()
        Harness.ok(self, img, "truncate", "/sparse.bin", 6000000)
        m = Model(); m.files = {"/blocker": b"", "/sparse.bin": bytes(model[:6000000])}
        self.verify(img, m)

    def fragment(self, img, files, rounds, chunk=4096):
        # Exact allocation: preallocation (round 3) would hand out 64 KiB+ steps.
        cmds = ["exact"]
        for f in files: cmds += ["create", f]
        for i in range(rounds):
            for k, f in enumerate(files): cmds += ["write", f, i * chunk, chunk, k + 1]
        return Harness.run(img, *cmds)

    def has_list(self, img, path):
        d = FullLayout(img)
        try: return attribute_list(d, d.record(inode_of(img, path))) is not None
        finally: d.close()

    def test_runlist_spills_into_extension_records(self):
        """Regression (fails on the phase-1 engine with ENOSPC): a runlist
        that outgrows the base record moves to extension records listed by a
        rebuilt $ATTRIBUTE_LIST; append, shrink, rename and delete follow it."""
        img = self.image(self._testMethodName + ".img", mib=64)
        free = int(Harness.ok(self, img, "free").split("FREE ")[1].split()[0])
        def mft_bytes():
            d = FullLayout(img)
            try: return d.records * d.record_size
            finally: d.close()
        mft_before = mft_bytes()
        rc, out, err = self.fragment(img, ["/a.bin", "/b.bin"], 480)
        self.assertEqual(rc, 0, out[-500:] + err[-500:])
        self.assertTrue(self.has_list(img, "/a.bin"))
        a = b"".join(pattern(i * 4096, 4096, 1) for i in range(480)); b = b"".join(pattern(i * 4096, 4096, 2) for i in range(480))
        m = Model(); m.files = {"/a.bin": a, "/b.bin": b}
        self.verify(img, m)
        Harness.ok(self, img, "write", "/a.bin", 1000, 5000, 9, "write", "/a.bin", len(a), 70000, 8,
                   "truncate", "/b.bin", 300000, "mv", "/a.bin", "/A Long Fragmented Name.bin")
        a = bytearray(a); a[1000:6000] = pattern(1000, 5000, 9); a += pattern(len(a), 70000, 8)
        m.files = {"/A Long Fragmented Name.bin": bytes(a), "/b.bin": b[:300000]}
        self.verify(img, m)
        self.assertIn("AL", "".join(dos_names(img, "/")))
        Harness.ok(self, img, "truncate", "/A Long Fragmented Name.bin", 0, "rm", "/A Long Fragmented Name.bin", "rm", "/b.bin")
        m.files = {}
        self.verify(img, m)
        # Nothing leaked: every cluster is free again except $MFT growth
        # (extension records churned; the MFT never shrinks, as on Windows).
        self.assertIn(f"FREE {free - (mft_bytes() - mft_before)} ", Harness.ok(self, img, "free"))
        # More fragments than a stream holds (RUN_MAX, 1024): a clear EOPNOTSUPP.
        small = self.image(self._testMethodName + "-runs.img", mib=32, cluster=512)
        rc, out, _ = self.fragment(small, ["/c.bin", "/d.bin"], 1100, chunk=512)
        self.assertIn("ERR write -95", out)
        self.assertEqual(record_problems(small), [])

    def test_ntfs3g_attribute_list_file_is_writable(self):
        """Regression (fails on the phase-1 engine: EOPNOTSUPP): a file that
        libntfs-3g fragmented into an attribute list is written, extended,
        truncated, renamed and deleted."""
        img = self.image(self._testMethodName + ".img")
        Harness.ok(self, img, "create", "/fragment.bin", "create", "/blocker.bin")
        host = FIX.HostNtfs(str(img))
        try: host.fragment()
        finally: host.close()
        self.assertTrue(self.has_list(img, "/fragment.bin"))
        data = bytearray(b"".join(bytes([i % 251]) * 4096 for i in range(240)))
        Harness.ok(self, img, "write", "/fragment.bin", 4096 * 100 + 7, 9000, 4, "write", "/fragment.bin", len(data) + 5000, 300, 5)
        data[4096 * 100 + 7:4096 * 100 + 7 + 9000] = pattern(4096 * 100 + 7, 9000, 4)
        data += bytes(5000) + pattern(len(data) + 5000, 300, 5)
        m = Model(); m.files = {"/fragment.bin": bytes(data)}
        self.verify(img, m)
        Harness.ok(self, img, "truncate", "/fragment.bin", 500000, "mv", "/fragment.bin", "/Moved Fragment.bin")
        m.files = {"/Moved Fragment.bin": bytes(data[:500000])}
        self.verify(img, m)
        Harness.ok(self, img, "rm", "/Moved Fragment.bin")
        m.files = {}
        self.verify(img, m)

    def test_directory_with_an_attribute_list(self):
        """Directories whose $INDEX_ALLOCATION outgrows the base record (two
        long-named directories filled in turn fragment it) keep working."""
        img = self.image(self._testMethodName + ".img", mib=96)
        d1, d2 = "/" + "D" * 240 + "1", "/" + "D" * 240 + "2"
        Harness.ok(self, img, "mkdir", d1, "mkdir", d2)
        m = Model(); m.dirs |= {d1, d2}
        for batch in range(12):
            cmds = []
            for i in range(30):
                for d in (d1, d2):
                    f = f"{d}/{'f' * 200}{batch:02d}{i:03d}"; cmds += ["create", f]; m.files[f] = b""
            Harness.ok(self, img, *cmds)
            if self.has_list(img, d1): break
        self.assertTrue(self.has_list(img, d1))
        self.verify(img, m)
        cmds = []
        for i, f in enumerate(sorted(x for x in m.files if x.startswith(d1))):
            if i % 3: cmds += ["rm", f]; del m.files[f]
            elif i % 2: cmds += ["mv", f, f"{d2}/moved {i}"]; m.files[f"{d2}/moved {i}"] = m.files.pop(f)
        Harness.ok(self, img, *cmds)
        self.verify(img, m)
        cmds = [x for f in sorted(x for x in m.files if x.startswith(d1)) for x in ("rm", f)] + ["rmdir", d1]
        for f in [f for f in m.files if f.startswith(d1)]: del m.files[f]
        m.dirs.discard(d1)
        Harness.ok(self, img, *cmds)
        self.verify(img, m)

    def nonresident_bitmap(self, img, path):
        """Fixture: the $I30 bitmap of path moved to one free cluster, as
        Windows keeps large directories (independent of the engine)."""
        d = FullLayout(img)
        try:
            number = inode_of(img, path); p = d.record(number)
            a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0xb0 and FIX.attr_name(p, a) == "$I30")
            assert not p[a + 8]
            value = _read_value(d, p, a)
            bp, ba = d.data_attr(6)
            mapping = FIX.runs(bp, ba); raw = bytearray(_read_value(d, bp, ba))
            lcn = next(c for c in range(len(raw) * 8 // 2, len(raw) * 8) if not raw[c >> 3] & (1 << (c & 7)))
            raw[lcn >> 3] |= 1 << (lcn & 7)
            byte = lcn >> 3; d.f.seek(d.physical(mapping, byte)); d.f.write(bytes([raw[byte]]))
            d.f.seek(lcn * d.cluster); d.f.write(value + bytes(d.cluster - len(value)))
            nr = bytearray(80); FIX.put32(nr, 0, 0xb0); FIX.put32(nr, 4, 80); nr[8] = 1; nr[9] = 4
            FIX.put16(nr, 10, 64); FIX.put16(nr, 14, FIX.get16(p, a + 14)); FIX.put64(nr, 24, 0)
            FIX.put16(nr, 32, 72); FIX.put64(nr, 40, d.cluster); FIX.put64(nr, 48, len(value)); FIX.put64(nr, 56, len(value))
            nr[64:72] = "$I30".encode("utf-16le")
            dn = next(n for n in range(1, 9) if lcn < (1 << (n * 8 - 1)))
            nr[72:73 + 1 + dn] = bytes([0x01 | (dn << 4), 1]) + lcn.to_bytes(dn, "little")
            FIX.replace_attr(p, a, bytes(nr)); d.save_record(number, p)
        finally: d.close()

    def test_nonresident_index_bitmap(self):
        """Regression (fails on the phase-1 engine: EOPNOTSUPP): a directory
        whose $I30 $BITMAP is non-resident grows and shrinks its index."""
        img = self.image(self._testMethodName + ".img", mib=64)
        cmds = ["mkdir", "/big"]; m = Model(); m.dirs.add("/big")
        for i in range(60): f = f"/big/{'n' * 150} {i:04d}"; cmds += ["create", f]; m.files[f] = b""
        Harness.ok(self, img, *cmds)
        self.nonresident_bitmap(img, "/big")
        self.verify(img, m)                          # the fixture is valid for ntfs-3g and the reader
        cmds = []
        for i in range(60, 700): f = f"/big/{'n' * 150} {i:04d}"; cmds += ["create", f]; m.files[f] = b""
        Harness.ok(self, img, *cmds)                 # > 64 blocks: the bitmap grows past 8 bytes
        self.verify(img, m)
        cmds = []
        for i in range(0, 700, 2): f = f"/big/{'n' * 150} {i:04d}"; cmds += ["rm", f]; del m.files[f]
        Harness.ok(self, img, *cmds)
        self.verify(img, m)
        d = FullLayout(img)
        try:
            p = d.record(inode_of(img, "/big"))
            a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0xb0)
            self.assertEqual(p[a + 8], 1)
            self.assertGreater(FIX.get64(p, a + 48), 8)    # grew in place, still non-resident
            self.assertEqual(FIX.get64(p, a + 48) % 8, 0)
        finally: d.close()

    def test_full_directory_record_moves_its_bitmap_out(self):
        """A directory record too full for its growing resident bitmap gets a
        non-resident one (Windows behaviour). The record is filled by a
        resident $SECURITY_DESCRIPTOR fixture (no inheritable ACEs)."""
        img = self.image(self._testMethodName + ".img", mib=64)
        cmds = ["mkdir", "/full"]; m = Model(); m.dirs.add("/full")
        for i in range(400): f = f"/full/{'q' * 150} {i:04d}"; cmds += ["create", f]; m.files[f] = b""
        Harness.ok(self, img, *cmds)
        d = FullLayout(img)
        try:
            number = inode_of(img, "/full"); p = d.record(number)
            old = next((a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x50), None)
            if old is not None: FIX.replace_attr(p, old, b"")   # the fixture descriptor replaces it
            free = d.record_size - FIX.get32(p, 24)
            sd = None
            for k in range(1, 16):
                for n in range(0, 40):
                    owner = bytes([1, k, 0, 0, 0, 0, 0, 5]) + b"".join(FIX.struct.pack("<I", 21 + j) for j in range(k))
                    group = bytes([1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0])
                    acl = bytearray(8 + 20 * n); acl[0] = 2; FIX.put16(acl, 2, len(acl)); FIX.put16(acl, 4, n)
                    for j in range(n):
                        ace = acl[8 + 20 * j:8 + 20 * j + 20]
                        ace[0:8] = bytes([0, 0, 20, 0]) + FIX.struct.pack("<I", 0x120089)
                        ace[8:20] = bytes([1, 1, 0, 0, 0, 0, 0, 5]) + FIX.struct.pack("<I", 100 + j)
                        acl[8 + 20 * j:8 + 20 * j + 20] = ace
                    body = bytearray(20); body[0] = 1; FIX.put16(body, 2, 0x8004)
                    FIX.put32(body, 4, 20); FIX.put32(body, 8, 20 + len(owner)); FIX.put32(body, 16, 20 + len(owner) + 16)
                    blob = bytes(body) + owner + group + bytes(acl)
                    if 0 <= free - (24 + len(blob) + 7) // 8 * 8 < 8: sd = blob; break
                if sd: break
            self.assertIsNotNone(sd)
            attr = bytearray((24 + len(sd) + 7) // 8 * 8); FIX.put32(attr, 0, 0x50); FIX.put32(attr, 4, len(attr))
            FIX.put32(attr, 16, len(sd)); FIX.put16(attr, 20, 24); FIX.put16(attr, 14, FIX.get16(p, 40))
            FIX.put16(p, 40, FIX.get16(p, 40) + 1); attr[24:24 + len(sd)] = sd
            at = next(a for a in FIX.attributes(p) if FIX.get32(p, a) > 0x50)
            used = FIX.get32(p, 24); p[at + len(attr):used + len(attr)] = p[at:used]; p[at:at + len(attr)] = attr
            FIX.put32(p, 24, used + len(attr)); d.save_record(number, p)
        finally: d.close()
        self.verify(img, m)
        cmds = []
        for i in range(400, 700): f = f"/full/{'q' * 150} {i:04d}"; cmds += ["create", f]; m.files[f] = b""
        Harness.ok(self, img, *cmds)
        self.verify(img, m)
        d = FullLayout(img)
        try:
            p = d.record(inode_of(img, "/full"))
            entries = attribute_list(d, p) or []
            where = next((e[3] for e in entries if e[0] == 0xb0), None)
            q = d.record(where) if where is not None else p
            a = next(a for a in FIX.attributes(q) if FIX.get32(q, a) == 0xb0)
            self.assertEqual(q[a + 8], 1)         # the bitmap is non-resident now
        finally: d.close()

    def test_compressed_files_stay_read_only_with_erofs(self):
        img = OUT / (self._testMethodName + ".img")
        FIX.format_image(img, True)
        FIX.populate(img, OUT / (self._testMethodName + ".tmp"), "/compressed.bin", b"compress me\n" * 10000)
        (OUT / (self._testMethodName + ".tmp")).unlink()
        digest = sha(img)
        for cmd in (("write", "/compressed.bin", 0, 10, 1), ("truncate", "/compressed.bin", 5)):
            rc, out, _ = Harness.run(img, *cmd)
            self.assertIn(f"ERR {cmd[0]} -30", out)
        self.assertEqual(sha(img), digest)
        self.assertEqual(cat(img, "/compressed.bin"), b"compress me\n" * 10000)
        # fx-ntfswrite: rename and delete stay allowed; the compressed runs
        # (compression units with sparse tails) are freed by decoding their
        # mapping pairs (libntfs-3g runlist.c ntfs_mapping_pairs_decompress).
        Harness.ok(self, img, "mv", "/compressed.bin", "/Renamed Compressed.bin")
        self.assertEqual(cat(img, "/Renamed Compressed.bin"), b"compress me\n" * 10000)
        Harness.ok(self, img, "rm", "/Renamed Compressed.bin")
        self.verify(img, Model())

    def test_encrypted_files_refuse_data_writes_and_can_be_deleted(self):
        """fx-ntfswrite: an encrypted $DATA (flag 0x4000, the fixture kind
        of tests/host/test_ntfs_vfs.py) refuses writes and truncation with
        EROFS and nothing changes (ntfs-3g refuses them without efs_raw);
        rename and delete free everything."""
        img = self.image(self._testMethodName + ".img")
        Harness.ok(self, img, "create", "/secret.bin", "write", "/secret.bin", 0, 20000, 1)
        number = inode_of(img, "/secret.bin")
        d = FullLayout(img)
        try: p, a = d.data_attr(number); FIX.put16(p, a + 12, 0x4000); d.save_record(number, p)
        finally: d.close()
        digest = sha(img)
        for cmd in (("write", "/secret.bin", 0, 10, 1), ("truncate", "/secret.bin", 5)):
            rc, out, _ = Harness.run(img, *cmd)
            self.assertIn(f"ERR {cmd[0]} -30", out)
        self.assertEqual(sha(img), digest)
        Harness.ok(self, img, "mv", "/secret.bin", "/Moved Secret.bin", "rm", "/Moved Secret.bin")
        self.verify(img, Model())

    def cut_sweep(self, base, seq, check, step=3):
        work = OUT / (self._testMethodName + "-work.img")
        shutil.copyfile(base, work)
        out = Harness.ok(self, work, *seq)
        total = int(out.split("WRITES ")[1].split()[0])
        for n in sorted(set(range(1, total + 1, step)) | {total}):
            for mode in ("none", "all", "last", "odd"):
                subprocess.run(["cp", "--reflink=auto", "--sparse=always", str(base), str(work)], check=True)
                rc, out, _ = Harness.run(work, *seq, cut=n, lost=mode)
                where = f"cut {n} lost {mode}"
                if cat(work, "/keep.txt") is None:
                    p = subprocess.run(["ntfsfix", "-n", str(work)], capture_output=True, text=True, env=ENV)
                    self.assertIn("$MFTMirr does not match $MFT", p.stdout + p.stderr, where)
                    subprocess.run(["ntfsfix", str(work)], capture_output=True, env=ENV)
                self.assertEqual(cat(work, "/keep.txt"), pattern(0, 900, 7), where)
                check(work, where)
                rc, out, _ = Harness.run(work, "check")
                self.assertIn("OK check 0", out, where)
        return total

    def test_power_cut_during_spill_sparse_fill_and_aliases(self):
        base = self.image(self._testMethodName + "-base.img", mib=64)
        rc, out, err = self.fragment(base, ["/a.bin", "/b.bin"], 150)
        self.assertEqual(rc, 0, out[-300:] + err[-300:])
        Harness.ok(self, base, "create", "/keep.txt", "write", "/keep.txt", 0, 900, 7, "create", "/Long Name One.txt")
        self.sparse_file(base, "hole.bin", (((1 << 20) - 1, b"\0"),))
        self.assertFalse(self.has_list(base, "/a.bin"))
        old_a = cat(base, "/a.bin")
        seq = ["exact"]
        for i in range(150, 200): seq += ["write", "/a.bin", i * 4096, 4096, 1, "write", "/b.bin", i * 4096, 4096, 2]
        seq += ["mv", "/Long Name One.txt", "/Other Long Name.txt", "write", "/hole.bin", 300000, 10, 3]
        new_a = b"".join(pattern(i * 4096, 4096, 1) for i in range(200))
        probe = OUT / (self._testMethodName + "-probe.img"); shutil.copyfile(base, probe)
        Harness.ok(self, probe, *seq)
        self.assertTrue(self.has_list(probe, "/a.bin"))      # the sequence spills the runlist
        d = FullLayout(base)
        try:
            p, a = d.data_attr(inode_of(base, "/hole.bin"))
            self.assertEqual(FIX.get16(p, a + 12) & 0x8000, 0x8000)
        finally: d.close()
        def check(work, where):
            a = cat(work, "/a.bin")
            self.assertIsNotNone(a, where)
            self.assertTrue(new_a.startswith(a) and len(a) >= len(old_a), where)
            names = dos_names(work, "/")
            self.assertTrue("LONGNA~1.TXT" in names or "OTHERL~1.TXT" in names, where)
            h = cat(work, "/hole.bin")
            self.assertEqual(len(h), 1 << 20, where)
            self.assertIn(h[300000:300010], (bytes(10), pattern(300000, 10, 3)), where)
            self.assertEqual(h[:300000] + h[300010:], bytes((1 << 20) - 10), where)
        total = self.cut_sweep(base, seq, check, step=int(os.environ.get("NTFSW_CUT_STEP", "11")))
        self.assertGreater(total, 100)

    # ---- fx-ntfswrite: attributes an attribute list moved out of the base -
    def moved_root_folder(self, img, folder="/Moved Root"):
        """A folder with one file, whose $INDEX_ROOT the fixture then moves
        to an extension record; checked by ntfs-3g and the checker."""
        Harness.ok(self, img, "mkdir", folder, "create", folder + "/first.txt", "write", folder + "/first.txt", 0, 700, 1)
        number = inode_of(img, folder)
        ext = move_to_extension(img, number, 0x90, "$I30")
        self.assertEqual(holder(img, number, 0x90, "$I30"), ext)
        return number

    def test_folder_whose_index_root_is_in_an_extension_record(self):
        """fx-ntfswrite (fails on aa6d54f3e: every change refused with
        EOPNOTSUPP): a folder whose $INDEX_ROOT an attribute list keeps in an
        extension record (libntfs-3g ntfs_ir_reparent moves it there) takes
        create, write, extend, truncate, renames in, out and within, delete
        and rmdir, small and after it grew a multi-level index; ntfs-3g then
        extends the tree the engine built, and every state checks clean."""
        img = self.image(self._testMethodName + ".img", mib=64)
        Harness.ok(self, img, "create", "/outside.bin", "write", "/outside.bin", 0, 9000, 2)
        folder = "/Moved Root"; number = self.moved_root_folder(img, folder)
        ext = holder(img, number, 0x90, "$I30")
        m = Model(); m.dirs.add(folder)
        m.files = {folder + "/first.txt": pattern(0, 700, 1), "/outside.bin": pattern(0, 9000, 2)}
        self.verify(img, m)   # the fixture itself
        Harness.ok(self, img, "create", folder + "/new.txt", "write", folder + "/new.txt", 0, 5000, 4,
                   "write", folder + "/new.txt", 5000, 70000, 5, "truncate", folder + "/new.txt", 30000,
                   "mv", folder + "/first.txt", folder + "/First Renamed With A Long Name.txt",
                   "mv", "/outside.bin", folder + "/inside.bin", "mkdir", folder + "/Sub",
                   "create", folder + "/gone.txt", "rm", folder + "/gone.txt")
        new = (pattern(0, 5000, 4) + pattern(5000, 70000, 5))[:30000]
        m.dirs.add(folder + "/Sub")
        m.files = {folder + "/First Renamed With A Long Name.txt": pattern(0, 700, 1), folder + "/inside.bin": pattern(0, 9000, 2),
                   folder + "/new.txt": new}
        self.verify(img, m)
        self.assertEqual(holder(img, number, 0x90, "$I30"), ext)   # edited where it is
        names = [f"{folder}/entry {i:03d} with a long name to fill the index blocks" for i in range(160)]
        Harness.ok(self, img, *[x for n in names for x in ("create", n)])
        for n in names: m.files[n] = b""
        self.verify(img, m)
        self.assertNotEqual(holder(img, number, 0x90, "$I30"), number)
        host = FIX.HostNtfs(str(img))
        try:
            for i in range(40): host.directory(f"ntfs-3g dir {i:02d}", folder)
        finally: host.close()
        m.dirs |= {f"{folder}/ntfs-3g dir {i:02d}" for i in range(40)}
        self.verify(img, m)
        cmds = []
        for i, n in enumerate(names):
            if i % 3: cmds += ["rm", n]; del m.files[n]
            elif i % 2: cmds += ["mv", n, f"/moved out {i:03d}.txt"]; m.files[f"/moved out {i:03d}.txt"] = m.files.pop(n)
        for i in range(0, 40, 2): cmds += ["rmdir", f"{folder}/ntfs-3g dir {i:02d}"]; m.dirs.discard(f"{folder}/ntfs-3g dir {i:02d}")
        Harness.ok(self, img, *cmds)
        self.verify(img, m)
        cmds = [x for f in sorted(m.files) if f.startswith(folder + "/") for x in ("rm", f)]
        cmds += [x for d in sorted(m.dirs, reverse=True) if d.startswith(folder + "/") for x in ("rmdir", d)] + ["rmdir", folder]
        m.files = {f: b for f, b in m.files.items() if not f.startswith(folder + "/")}
        m.dirs = {d for d in m.dirs if d != folder and not d.startswith(folder + "/")}
        Harness.ok(self, img, *cmds)
        self.verify(img, m)

    def test_full_folder_record_moves_its_root_out(self):
        """fx-ntfswrite: the first entry of an ntfs-3g folder whose base
        record is full to the last byte has no room in the root there: the
        root moves to an extension record (libntfs-3g index.c ntfs_ir_reparent:
        ntfs_inode_add_attrlist, then ntfs_attr_record_move_away), and the
        folder then grows, shrinks and empties with every state clean."""
        img = self.image(self._testMethodName + ".img", mib=64)
        name = "D" * 255; folder = "/" + name
        number = full_record_folder(img, name)
        self.assertEqual(holder(img, number, 0x90, "$I30"), number)
        Harness.ok(self, img, "create", folder + "/first.txt", "write", folder + "/first.txt", 0, 3000, 1)
        self.assertNotEqual(holder(img, number, 0x90, "$I30"), number)
        m = Model(); m.dirs.add(folder); m.files[folder + "/first.txt"] = pattern(0, 3000, 1)
        self.verify(img, m)
        names = [f"{folder}/File number {i:03d} with a long name.txt" for i in range(120)]
        Harness.ok(self, img, *[x for n in names for x in ("create", n)])
        for n in names: m.files[n] = b""
        self.verify(img, m)
        cmds = [x for n in names[::2] for x in ("rm", n)] + ["mv", folder + "/first.txt", "/first out.txt"]
        for n in names[::2]: del m.files[n]
        m.files["/first out.txt"] = m.files.pop(folder + "/first.txt")
        Harness.ok(self, img, *cmds)
        self.verify(img, m)
        cmds = [x for n in names[1::2] for x in ("rm", n)] + ["rmdir", folder]
        for n in names[1::2]: del m.files[n]
        m.dirs.discard(folder)
        Harness.ok(self, img, *cmds)
        self.verify(img, m)

    def test_resident_data_in_an_extension_record(self):
        """fx-ntfswrite (fails on aa6d54f3e: EOPNOTSUPP): resident $DATA an
        attribute list keeps in an extension record (libntfs-3g inode.c
        ntfs_inode_free_space moves attributes after the names out of a full
        base) is rewritten and resized in that record (attrib.c
        ntfs_resident_attr_resize edits ctx->mrec), made non-resident when it
        outgrows it, then truncated, renamed and deleted."""
        img = self.image(self._testMethodName + ".img")
        Harness.ok(self, img, "create", "/small.txt", "write", "/small.txt", 0, 300, 3,
                   "create", "/second.txt", "write", "/second.txt", 0, 200, 4)
        number, other = inode_of(img, "/small.txt"), inode_of(img, "/second.txt")
        ext = move_to_extension(img, number, 0x80, ""); move_to_extension(img, other, 0x80, "")
        data = bytearray(pattern(0, 300, 3)); second = bytearray(pattern(0, 200, 4))
        m = Model(); m.files = {"/small.txt": bytes(data), "/second.txt": bytes(second)}
        self.verify(img, m)
        Harness.ok(self, img, "write", "/small.txt", 100, 50, 5, "write", "/small.txt", 250, 400, 6, "truncate", "/second.txt", 120)
        data[100:150] = pattern(100, 50, 5); data[250:] = pattern(250, 400, 6); second = second[:120]
        m.files = {"/small.txt": bytes(data), "/second.txt": bytes(second)}
        self.verify(img, m)
        self.assertEqual(holder(img, number, 0x80, ""), ext)   # still resident, in place
        d = FullLayout(img)
        try: p, a = d.data_attr(ext); self.assertEqual(p[a + 8], 0)
        finally: d.close()
        Harness.ok(self, img, "write", "/small.txt", 2000, 9000, 7, "truncate", "/second.txt", 6000)
        data += bytes(2000 - len(data)) + pattern(2000, 9000, 7); second += bytes(6000 - len(second))
        m.files = {"/small.txt": bytes(data), "/second.txt": bytes(second)}
        self.verify(img, m)
        Harness.ok(self, img, "truncate", "/small.txt", 10, "mv", "/small.txt", "/Small Renamed Long.txt", "rm", "/second.txt")
        m.files = {"/Small Renamed Long.txt": bytes(data[:10])}
        self.verify(img, m)
        Harness.ok(self, img, "rm", "/Small Renamed Long.txt")
        m.files = {}
        self.verify(img, m)

    def test_descriptors_are_found_through_the_secure_indexes(self):
        """fx-ntfswrite (fails on aa6d54f3e, whose linear $SDS scan gave up
        after 4096 entries or 1 MiB and fell back to the default descriptor):
        $Secure holds 4,200 descriptors entered by libntfs-3g
        (ntfs_set_file_security); a folder's descriptor, the newest, is found
        by its id in $SII and its inheritable ACE reaches the children the
        engine creates; a child whose inherited descriptor is already in
        $Secure gets that security id through $SDH (libntfs-3g security.c
        setsecurityattr: hash, then a whole-descriptor compare)."""
        img = self.image(self._testMethodName + ".img", mib=64)
        Harness.ok(self, img, "mkdir", "/parent", "create", "/other.txt")
        member = sid(21, 1, 2, 3, 4242)
        api = SecurityApi(img)
        try:
            for i in range(4200): api.set("/other.txt", descriptor(sid(21, 1, 2, 3, 1000 + i), [(0, 0x1f01ff, sid(32, 544))]))
            api.set("/parent", descriptor(sid(21, 1, 2, 3, 500), [(3, 0x1200a9, member), (0, 0x1f01ff, sid(32, 544))]))
        finally: api.close()
        self.assertGreater(security_id(img, "/parent"), 4200 + 256)
        Harness.ok(self, img, "create", "/parent/a.txt")
        d = FullLayout(img)
        try:
            p = d.record(inode_of(img, "/parent/a.txt"))
            a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x50)
            inherited = _read_value(d, p, a)
        finally: d.close()
        # The member's ACE, inherited (INHERITED_ACE), as Windows maps it for a file.
        self.assertIn(bytes([0, 0x10]) + FIX.struct.pack("<HI", 8 + len(member), 0x1200a9) + member, inherited)
        api = SecurityApi(img)
        try: api.set("/other.txt", inherited)
        finally: api.close()
        shared = security_id(img, "/other.txt")
        Harness.ok(self, img, "create", "/parent/b.txt")
        d = FullLayout(img)
        try:
            p = d.record(inode_of(img, "/parent/b.txt"))
            self.assertFalse(any(FIX.get32(p, a) == 0x50 for a in FIX.attributes(p)))
            a = next(a for a in FIX.attributes(p) if FIX.get32(p, a) == 0x10)
            self.assertEqual(FIX.get32(p, a + FIX.get16(p, a + 20) + 52), shared)
        finally: d.close()
        m = Model(); m.dirs.add("/parent"); m.files = {"/other.txt": b"", "/parent/a.txt": b"", "/parent/b.txt": b""}
        self.verify(img, m)

    def test_power_cut_in_a_folder_whose_root_is_in_an_extension_record(self):
        """fx-ntfswrite: power cuts at every write request (four loss modes)
        of creates that split the index and move the root, renames, deletes
        and resident-$DATA edits in extension records: each file is in its
        old or new state, ntfs-3g reads the volume, the read-only walk passes,
        and the chkdsk-style checker finds at most leaks (clusters, records or
        index blocks marked in use that nothing references, names chkdsk
        would recover) and the index keys a split cut short leaves twice
        (fx-bc-ntfsw.md crash ordering: duplicates, never losses),
        never a used cluster marked free or a damaged index (the FAT path's
        guarantee: lost clusters, no cross-links)."""
        base = self.image(self._testMethodName + "-base.img", mib=64)
        Harness.ok(self, base, "create", "/keep.txt", "write", "/keep.txt", 0, 900, 7,
                   "create", "/res.txt", "write", "/res.txt", 0, 300, 3)
        folder = "/Moved Root"; self.moved_root_folder(base, folder)
        move_to_extension(base, inode_of(base, "/res.txt"), 0x80, "")
        old = [f"{folder}/old entry {i:02d} with a long name to fill blocks" for i in range(30)]
        Harness.ok(self, base, *[x for n in old for x in ("create", n)])
        full = "D" * 255; full_record_folder(base, full)
        seq = ["create", "/" + full + "/first.txt", "write", "/res.txt", 100, 50, 5, "write", "/res.txt", 3000, 100, 6,
               "mv", folder + "/first.txt", folder + "/Renamed First.txt", "mv", old[0], "/moved out.txt"]
        seq += [x for i in range(12) for x in ("create", f"{folder}/new entry {i:02d} with a long name to fill blocks")]
        seq += [x for n in old[1:9] for x in ("rm", n)]
        res_old = pattern(0, 300, 3); res_mid = bytearray(res_old); res_mid[100:150] = pattern(100, 50, 5)
        res_new = bytes(res_mid) + bytes(3000 - 300) + pattern(3000, 100, 6)
        def leak(p):
            return (p.startswith("$Bitmap: cluster") and p.endswith("marked 1, owned 0")
                    or p.startswith("$MFT bitmap: record") and p.endswith("bit 1 in use 0")
                    or p.endswith("indexed 0 times") or p.endswith("(leak)") or p == "$Volume: dirty flag set"
                    or re.fullmatch(r"dir \d+: \$I30 block \d+ bit 1 reached 0", p)   # a block not yet linked
                    # a split cut between its parent and the old block's
                    # truncation (fx-bc-ntfsw.md: "duplicates, never losses")
                    or re.fullmatch(r"dir \d+: duplicate index key .*", p) or p.endswith("indexed 2 times"))
        def check(work, where):
            self.assertIn(cat(work, "/res.txt"), (res_old, bytes(res_mid), res_new), where)
            first = [cat(work, folder + "/first.txt"), cat(work, folder + "/Renamed First.txt")]
            self.assertIn(pattern(0, 700, 1), first, where)
            moved = [cat(work, old[0]), cat(work, "/moved out.txt")]
            self.assertIn(b"", moved, where)
            self.assertIsNotNone(listing(work, folder), where)
            problems, _ = CHK.check(work)
            for p in problems: self.assertTrue(leak(p), f"{where}: {p}")
        total = self.cut_sweep(base, seq, check, step=int(os.environ.get("NTFSW_CUT_STEP", "7")))
        self.assertGreater(total, 100)


if __name__ == "__main__":
    unittest.main()

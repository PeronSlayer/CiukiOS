"""fx-ntfswrite: an independent chkdsk-style consistency check of an NTFS
volume image, for host tests of the CiukiOS NTFS write engine.

Written from the on-disk layout (ntfs-3g include/ntfs-3g/layout.h, Linux
v6.12.118 fs/ntfs3/ntfs.h), sharing no code with src/kernel/fs/ntfs_ro.c.
It covers what Windows chkdsk checks in its three stages and what the
ntfs-3g tools (ntfsfix -n, ntfsresize --check) do not:

1. file records: multi-sector fixups, headers, attribute envelopes, unique
   instances; $MFT:$BITMAP against in-use flags; extension records named by
   their base's $ATTRIBUTE_LIST and every list entry naming an attribute
   that exists (type, name, instance, lowest VCN); non-resident streams
   continuous across extents with sizes in the first extent; every cluster
   owned once (no cross-links); $Bitmap equal to the owned clusters; the
   link count equal to the number of $FILE_NAME attributes;
2. indexes: every $I30 B-tree (root wherever the list puts it, blocks with
   their VCN and fixups, entries in collation order, leaves at one depth,
   the $I30 bitmap equal to the reachable blocks); every entry naming an
   in-use record of the same sequence that holds that $FILE_NAME; every
   $FILE_NAME indexed exactly once in its parent; WIN32 and DOS names in
   pairs;
3. security: a non-zero security id exists in $Secure:$SII; and
   (fx-ntfswrite round 2) $Secure itself: the $SII and $SDH B-trees
   (collation order: id; hash then id; blocks, depth, bitmap), every entry's
   data naming a $SDS entry whose 20-byte header repeats it, the descriptor
   hashing to it, inside one even 256 KiB block with an equal mirror copy
   256 KiB further, both copies inside $SDS's size; every $SII id in $SDH
   and the reverse (an $SII entry without its $SDH entry is an unused
   descriptor a cut leaves, reported as a leak);
4. (fx-ntfsbeta) $Extend/$ObjId:$O and $Extend/$Reparse:$R, the view
   indexes Windows 2000/XP keep of object ids and reparse points (B-tree
   checks as for $Secure, COLLATION_NTOFS_ULONGS): every file holding an
   $OBJECT_ID (key: its GUID, data: the file reference) or a
   $REPARSE_POINT (key: the tag and the file reference) indexed once with
   its reference, every entry naming an in-use record of that sequence
   holding that key (an entry naming a record no longer in use, a delete
   cut after its commit point, is reported as a leak: chkdsk deletes it);
plus the volume dirty flag. check() returns (problems, minor): minor lists
duplicated-information differences between an index entry and its record
(Windows chkdsk corrects those as "minor file name errors"), the root's
own "." entry excepted.

SPDX-License-Identifier: GPL-2.0-only
"""
import struct

MASK = (1 << 48) - 1


def u16(p, o): return struct.unpack_from("<H", p, o)[0]
def u32(p, o): return struct.unpack_from("<I", p, o)[0]
def u64(p, o): return struct.unpack_from("<Q", p, o)[0]


class Broken(Exception):
    pass


def unfix(raw, magic):
    p = bytearray(raw)
    if p[:4] != magic: raise Broken("magic %r" % bytes(p[:4]))
    off, count = u16(p, 4), u16(p, 6)
    if count != len(p) // 512 + 1 or off + count * 2 > 512: raise Broken("update sequence array")
    for i in range(1, count):
        if p[i * 512 - 2:i * 512] != p[off:off + 2]: raise Broken("torn multi-sector transfer")
        p[i * 512 - 2:i * 512] = p[off + i * 2:off + i * 2 + 2]
    return p


def mapping(a):
    """[(vcn, lcn or None, length)] of a non-resident attribute extent."""
    pos = u16(a, 32); lcn = 0; vcn = u64(a, 16); out = []; end = u32(a, 4)
    while True:
        if pos >= end: raise Broken("unterminated mapping pairs")
        h = a[pos]; pos += 1
        if not h: break
        ln, dn = h & 15, h >> 4
        if not 1 <= ln <= 8 or dn > 8 or pos + ln + dn > end: raise Broken("mapping pair header")
        length = int.from_bytes(a[pos:pos + ln], "little", signed=True); pos += ln
        if length <= 0: raise Broken("run length")
        if dn:
            lcn += int.from_bytes(a[pos:pos + dn], "little", signed=True); out.append((vcn, lcn, length))
        else: out.append((vcn, None, length))
        pos += dn; vcn += length
    if out and vcn != u64(a, 24) + 1: raise Broken("runs end at %d, extent at %d" % (vcn, u64(a, 24) + 1))
    return out


class Volume:
    def __init__(self, image):
        self.f = open(image, "rb")
        b = self.f.read(512)
        if b[3:11] != b"NTFS    ": raise Broken("boot sector")
        self.sector = u16(b, 11); self.cluster = self.sector * b[13]
        self.clusters = u64(b, 40) // b[13]
        self.mft_lcn = u64(b, 48)
        self.record_size = (1 << (256 - b[64])) if b[64] > 127 else b[64] * self.cluster
        self.index_size = (1 << (256 - b[68])) if b[68] > 127 else b[68] * self.cluster
        self.f.seek(self.mft_lcn * self.cluster)
        r0 = unfix(self.f.read(self.record_size), b"FILE")
        self.mft_runs = [(v, l, n) for v, l, n in mapping(self.attr(r0, 0x80, "")[0])]
        self.records = u64(self.attr(r0, 0x80, "")[0], 48) // self.record_size
        # $MFT extents in extension records (Windows keeps the first in record 0).
        lst = self.attr(r0, 0x20, "")
        if lst:
            for t, name, low, ref, inst in self.list_entries(r0, lst[0]):
                if t == 0x80 and not name and low and ref & MASK:
                    q = self.raw_record(ref & MASK)
                    for a in self.attrs(q):
                        if u32(q, a) == 0x80 and q[a + 8] and u64(q, a + 16) == low:
                            self.mft_runs += mapping(q[a:a + u32(q, a + 4)])
            self.mft_runs.sort()

    def close(self): self.f.close()

    def read(self, runs, size):
        out = bytearray()
        for vcn, lcn, n in sorted(runs):
            for k in range(n):
                if len(out) >= size: break
                if lcn is None: out += bytes(self.cluster)
                else: self.f.seek((lcn + k) * self.cluster); out += self.f.read(self.cluster)
        if len(out) < size: raise Broken("stream shorter than its size")
        return bytes(out[:size])

    def raw_record(self, n):
        off = n * self.record_size
        for vcn, lcn, k in self.mft_runs:
            if vcn * self.cluster <= off < (vcn + k) * self.cluster and lcn is not None:
                self.f.seek(lcn * self.cluster + off - vcn * self.cluster)
                return unfix(self.f.read(self.record_size), b"FILE")
        raise Broken("record %d outside $MFT" % n)

    @staticmethod
    def attrs(p):
        off = u16(p, 20); used = u32(p, 24); seen = 0
        while True:
            if off + 4 > used: raise Broken("attribute past bytes in use")
            if u32(p, off) == 0xffffffff: return
            n = u32(p, off + 4)
            if n < 24 or n % 8 or off + n > used: raise Broken("attribute length")
            seen += 1
            if seen > 512: raise Broken("attribute loop")
            yield off
            off += n

    @staticmethod
    def name(p, a):
        s = a + u16(p, a + 10); return bytes(p[s:s + p[a + 9] * 2]).decode("utf-16le", "surrogatepass")

    def attr(self, p, t, name):
        return [p[a:a + u32(p, a + 4)] for a in self.attrs(p) if u32(p, a) == t and self.name(p, a) == name]

    def value(self, a):
        if not a[8]: return bytes(a[u16(a, 20):u16(a, 20) + u32(a, 16)])
        return self.read(mapping(a), u64(a, 48))

    def list_entries(self, p, a):
        raw = self.value(a); out = []; off = 0
        while off < len(raw):
            n = u16(raw, off + 4)
            if n < 26 or n % 8 or off + n > len(raw): raise Broken("attribute list entry")
            nl, no = raw[off + 6], raw[off + 7]
            out.append((u32(raw, off), bytes(raw[off + no:off + no + nl * 2]).decode("utf-16le", "surrogatepass"),
                        u64(raw, off + 8), u64(raw, off + 16), u16(raw, off + 24)))
            off += n
        return out


def check(image):
    """(problems, minor) of the volume image; both empty when consistent."""
    problems, minor = [], []
    try:
        v = Volume(image)
    except (Broken, AssertionError, struct.error, IndexError) as e:
        return ["volume: %s" % e], []
    try:
        _check(v, problems, minor)
    except (Broken, struct.error, IndexError, UnicodeDecodeError) as e:
        problems.append("aborted: %r" % (e,))
    finally:
        v.close()
    return problems, minor


def _check(v, problems, minor):
    recs = {}
    for n in range(v.records):
        try: p = v.raw_record(n)
        except Broken as e:
            if n < 16: problems.append("record %d: %s" % (n, e))
            continue
        if not u16(p, 22) & 1: continue
        if u32(p, 28) != v.record_size or u32(p, 24) > v.record_size or u16(p, 20) % 8:
            problems.append("record %d: header" % n); continue
        if u16(p, 4) >= 48 and u32(p, 44) != n: problems.append("record %d: number field %d" % (n, u32(p, 44)))
        try:
            inst = [u16(p, a + 14) for a in v.attrs(p)]
        except Broken as e:
            problems.append("record %d: %s" % (n, e)); continue
        if len(set(inst)) != len(inst): problems.append("record %d: duplicate attribute instance" % n)
        if inst and max(inst) >= u16(p, 40): problems.append("record %d: next instance %d <= %d" % (n, u16(p, 40), max(inst)))
        recs[n] = p
    # $MFT:$BITMAP
    r0 = recs[0]
    bm = v.value(v.attr(r0, 0xb0, "")[0])
    for n in range(v.records):
        bit = bool(bm[n >> 3] >> (n & 7) & 1) if n >> 3 < len(bm) else False
        if n >= 24 and bit != (n in recs): problems.append("$MFT bitmap: record %d bit %d in use %d" % (n, bit, n in recs))
    upcase = v.value(v.attr(recs[10], 0x80, "")[0])
    up = struct.unpack("<65536H", upcase[:131072])
    owner = bytearray((v.clusters + 7) // 8)

    def own(lcn, k, who):
        for c in range(lcn, lcn + k):
            if c >= v.clusters: problems.append("%s: cluster %d past the volume" % (who, c)); return
            if owner[c >> 3] >> (c & 7) & 1: problems.append("%s: cluster %d cross-linked" % (who, c)); return
            owner[c >> 3] |= 1 << (c & 7)

    # Attributes of every base record, through its list.
    files = {}
    for n, p in recs.items():
        base = u64(p, 32)
        if base:
            b = recs.get(base & MASK)
            if b is None or u16(b, 16) != base >> 48 or u64(b, 32):
                problems.append("record %d: base %d not in use (orphan extension record)" % (n, base & MASK))
            continue
        lst = v.attr(p, 0x20, "")
        found = []   # (record number, record, attribute offset)
        if lst:
            if lst[0][8]:
                for rv_, lcn, k in mapping(lst[0]):
                    if lcn is not None: own(lcn, k, "record %d $ATTRIBUTE_LIST" % n)
            entries = v.list_entries(p, lst[0])
            keys = [(t, nm.upper(), low) for t, nm, low, r, i in entries]
            if keys != sorted(keys, key=lambda k: (k[0], k[1], k[2])): problems.append("record %d: attribute list not sorted" % n)
            named = set()
            for t, nm, low, ref, i in entries:
                q = recs.get(ref & MASK)
                if q is None or u16(q, 16) != ref >> 48 or ((ref & MASK) != n and (u64(q, 32) & MASK) != n):
                    problems.append("record %d: list names record %d (not its own)" % (n, ref & MASK)); continue
                hit = [a for a in v.attrs(q) if u32(q, a) == t and u16(q, a + 14) == i and v.name(q, a) == nm and
                       (u64(q, a + 16) if q[a + 8] else 0) == low]
                if len(hit) != 1: problems.append("record %d: list entry %#x %r vcn %d missing in %d" % (n, t, nm, low, ref & MASK)); continue
                found.append((ref & MASK, q, hit[0])); named.add((ref & MASK, hit[0]))
            listed = {ref & MASK for t, nm, low, ref, i in entries}
            for m, q in recs.items():
                if m != n and u64(q, 32) and u64(q, 32) & MASK == n and m not in listed:
                    # In use, naming this base, unknown to its list: a record
                    # leaked by a cut before the list named it (chkdsk frees it).
                    problems.append("record %d: unlisted extension record %d (leak)" % (n, m)); continue
                if (m == n or (u64(q, 32) and u64(q, 32) & MASK == n)):
                    for a in v.attrs(q):
                        if u32(q, a) != 0x20 and (m, a) not in named:
                            problems.append("record %d: attribute %#x in record %d not listed" % (n, u32(q, a), m))
        else:
            found = [(n, p, a) for a in v.attrs(p)]
        files[n] = found
        # streams
        streams = {}
        for m, q, a in found:
            streams.setdefault((u32(q, a), v.name(q, a)), []).append((m, q, a))
        names = 0
        for (t, nm), parts in streams.items():
            if t == 0x30: names += len(parts)
            if not any(q[a + 8] for m, q, a in parts):
                if len(parts) > 1 and t not in (0x30,): problems.append("record %d: %d resident %#x %r" % (n, len(parts), t, nm))
                continue
            if any(not q[a + 8] for m, q, a in parts): problems.append("record %d: %#x %r mixes resident and not" % (n, t, nm)); continue
            parts.sort(key=lambda x: u64(x[1], x[2] + 16))
            m0, q0, a0 = parts[0]
            if u64(q0, a0 + 16): problems.append("record %d: %#x %r has no extent at VCN 0" % (n, t, nm)); continue
            flags = u16(q0, a0 + 12); alloc, size, init = u64(q0, a0 + 40), u64(q0, a0 + 48), u64(q0, a0 + 56)
            vcn = 0; real = 0
            for m, q, a in parts:
                ext = q[a:a + u32(q, a + 4)]
                if u64(ext, 16) != vcn and not (u64(ext, 24) == 2 ** 64 - 1 and not vcn):
                    problems.append("record %d: %#x %r extent at %d, expected %d" % (n, t, nm, u64(ext, 16), vcn))
                try: rl = mapping(ext)
                except Broken as e: problems.append("record %d: %#x %r: %s" % (n, t, nm, e)); continue
                for rv, lcn, k in rl:
                    if lcn is not None: own(lcn, k, "record %d %#x %r" % (n, t, nm)); real += k
                    vcn = rv + k
            if alloc != vcn * v.cluster: problems.append("record %d: %#x %r allocated %d, runs cover %d" % (n, t, nm, alloc, vcn * v.cluster))
            if init > size or (size > alloc and not flags & 0x80ff): problems.append("record %d: %#x %r sizes %d/%d/%d" % (n, t, nm, alloc, size, init))
            if flags & 0x80ff and u16(q0, a0 + 32) >= 72 and u64(q0, a0 + 64) != real * v.cluster:
                problems.append("record %d: %#x %r compressed size %d, clusters %d" % (n, t, nm, u64(q0, a0 + 64), real * v.cluster))
        if u16(p, 18) != names and n >= 16: problems.append("record %d: link count %d, %d names" % (n, u16(p, 18), names))
    # $Bitmap
    lcnbmp = v.value(v.attr(recs[6], 0x80, "")[0])
    for c in range(v.clusters):
        a, b = lcnbmp[c >> 3] >> (c & 7) & 1, owner[c >> 3] >> (c & 7) & 1
        if a != b:
            problems.append("$Bitmap: cluster %d marked %d, owned %d" % (c, a, b))
            if len(problems) > 200: return
    # Indexes
    def collate(x, y):
        ux, uy = [up[c] for c in x], [up[c] for c in y]
        if ux != uy: return -1 if ux < uy else 1
        return 0 if x == y else (-1 if list(x) < list(y) else 1)

    indexed = {}
    for n, found in files.items():
        p = recs[n]
        if not u16(p, 22) & 2: continue
        ref = n | u16(p, 16) << 48
        root = [(q, a) for m, q, a in found if u32(q, a) == 0x90 and v.name(q, a) == "$I30"]
        if len(root) != 1: problems.append("dir %d: %d $I30 roots" % (n, len(root))); continue
        q, a = root[0]; rv = q[a + u16(q, a + 20):a + u16(q, a + 20) + u32(q, a + 16)]
        alloc_parts = [q[b:b + u32(q, b + 4)] for m, q, b in found if u32(q, b) == 0xa0 and v.name(q, b) == "$I30"]
        bmp_parts = [q[b:b + u32(q, b + 4)] for m, q, b in found if u32(q, b) == 0xb0 and v.name(q, b) == "$I30"]
        alloc = None
        if alloc_parts:
            alloc_parts.sort(key=lambda x: u64(x, 16)); runs = []
            for x in alloc_parts: runs += mapping(x)
            alloc = v.read(runs, u64(alloc_parts[0], 48))
        bits = None
        if bmp_parts:
            if not bmp_parts[0][8]: bits = v.value(bmp_parts[0])
            else:
                bmp_parts.sort(key=lambda x: u64(x, 16)); runs = []
                for x in bmp_parts: runs += mapping(x)
                bits = v.read(runs, u64(bmp_parts[0], 48))
        if (alloc is None) != (bits is None): problems.append("dir %d: $INDEX_ALLOCATION without $BITMAP or reverse" % n); continue
        block = u32(rv, 8); unit = 512 if block < v.cluster else v.cluster
        reach = set(); order = []; depths = set()

        def node(h, size, depth, where):
            first, end = u32(h, 0), u32(h, 4)
            if first < 16 or end > size or end > u32(h, 8) or first > end: raise Broken("dir %d %s: index header" % (n, where))
            pos = first
            while True:
                e = h[pos:]; ln, kl, fl = u16(e, 8), u16(e, 10), u16(e, 12)
                if ln < 16 or pos + ln > end or ln % 8: raise Broken("dir %d %s: entry length" % (n, where))
                if fl & 1:
                    child = u64(e, ln - 8)
                    if child * unit % block or alloc is None or (child * unit + block) > len(alloc):
                        raise Broken("dir %d %s: subnode %d" % (n, where, child))
                    k = child * unit // block
                    if k in reach: raise Broken("dir %d: block %d reached twice" % (n, k))
                    reach.add(k)
                    b = unfix(alloc[child * unit:child * unit + block], b"INDX")
                    if u64(b, 16) != child: problems.append("dir %d: block %d VCN field %d" % (n, child, u64(b, 16)))
                    node(b[24:], block - 24, depth + 1, "block %d" % child)
                if fl & 2:
                    if pos + ln != end: problems.append("dir %d %s: END not last" % (n, where))
                    if not fl & 1: depths.add(depth)
                    return
                if (u32(h, 12) & 1) != (fl & 1): problems.append("dir %d %s: node flag" % (n, where))
                fn = e[16:16 + kl]; units = fn[64]
                nm = struct.unpack("<%dH" % units, fn[66:66 + units * 2])
                order.append((nm, fn, u64(e, 0)))
                if not fl & 1: depths.add(depth)
                pos += ln

        try:
            node(rv[16:], len(rv) - 16, 0, "root")
        except (Broken, struct.error) as e:
            problems.append(str(e)); continue
        if len(depths) > 1: problems.append("dir %d: leaves at depths %s" % (n, sorted(depths)))
        seen = {order[0][0]} if order else set(); dup = False
        for i in range(1, len(order)):
            if collate(order[i - 1][0], order[i][0]) >= 0:
                text = bytes(order[i][1][66:66 + order[i][1][64] * 2]).decode("utf-16le", "replace")
                if order[i][0] not in seen:
                    problems.append("dir %d: entries out of order at %r" % (n, text)); break
                # A key met earlier in the walk: an index split cut short
                # after the parent was written, before the old block was
                # truncated (docs/validation/fx-bc-ntfsw.md, crash ordering:
                # "duplicates, never losses"; chkdsk deletes the copies).
                if not dup: problems.append("dir %d: duplicate index key %r" % (n, text)); dup = True
            seen.add(order[i][0])
        if bits is not None:
            blocks = len(alloc) // block
            for k in range(len(bits) * 8):
                bit = bits[k >> 3] >> (k & 7) & 1
                if k >= blocks:
                    if bit: problems.append("dir %d: $I30 bitmap bit %d past the allocation" % (n, k))
                elif bool(bit) != (k in reach): problems.append("dir %d: $I30 block %d bit %d reached %d" % (n, k, bit, k in reach))
        for nm, fn, fref in order:
            if u64(fn, 0) != ref: problems.append("dir %d: entry %r parent %#x" % (n, nm, u64(fn, 0)))
            key = (fref & MASK, n, bytes(fn[64:66 + fn[64] * 2]))
            indexed[key] = indexed.get(key, 0) + 1
            target = recs.get(fref & MASK)
            if target is None or u16(target, 16) != fref >> 48 or u64(target, 32):
                problems.append("dir %d: entry names record %d not in use (seq %d)" % (n, fref & MASK, fref >> 48)); continue
            names = [q[b + u16(q, b + 20):b + u16(q, b + 20) + u32(q, b + 16)] for m, q, b in files.get(fref & MASK, [])
                     if u32(q, b) == 0x30]
            same = [x for x in names if x[64:66 + x[64] * 2] == fn[64:66 + fn[64] * 2] and u64(x, 0) == ref]
            if not same: problems.append("dir %d: entry for record %d has no such $FILE_NAME" % (n, fref & MASK)); continue
            # The root's own "." entry is exempt: libntfs-3g 2026.9.28 inode.c
            # ntfs_inode_sync_file_name refreshes it from the root's
            # $STANDARD_INFORMATION, never the record's copy, while Linux
            # v6.12.118 fs/ntfs3 (frecord.c ni_write_inode) refreshes no
            # metafile at all. Other metafiles keep what format wrote.
            if not ((fref & MASK) == n == 5) and bytes(same[0][:66]) != bytes(fn[:66]):
                minor.append("dir %d: duplicated information of record %d" % (n, fref & MASK))
    # Every $FILE_NAME indexed once in its parent; WIN32/DOS pairs.
    for n, found in files.items():
        names = [q[b + u16(q, b + 20):b + u16(q, b + 20) + u32(q, b + 16)] for m, q, b in found if u32(q, b) == 0x30]
        for fn in names:
            parent = u64(fn, 0) & MASK
            if n == 5 and parent == 5: pass
            k = indexed.get((n, parent, bytes(fn[64:66 + fn[64] * 2])), 0)
            if k != 1: problems.append("record %d: $FILE_NAME %r in %d indexed %d times" %
                                       (n, bytes(fn[66:66 + fn[64] * 2]).decode("utf-16le", "replace"), parent, k))
        by_parent = {}
        for fn in names: by_parent.setdefault(u64(fn, 0) & MASK, []).append(fn[65])
        for parent, spaces in by_parent.items():
            if spaces.count(1) != spaces.count(2): problems.append("record %d: WIN32/DOS names unpaired in %d: %s" % (n, parent, spaces))
    # Security ids
    sec = recs.get(9)
    ids = set()
    if sec is not None:
        try:
            ids = _check_secure(v, files.get(9, []), problems)
        except (Broken, struct.error, IndexError) as e:
            problems.append("$Secure: %s" % e)
    try:
        _check_extend(v, recs, files, problems)
    except (Broken, struct.error, IndexError) as e:
        problems.append("$Extend: %s" % e)
    for n, found in files.items():
        si = [q[b:b + u32(q, b + 4)] for m, q, b in found if u32(q, b) == 0x10]
        if not si: problems.append("record %d: no $STANDARD_INFORMATION" % n); continue
        x = si[0]
        if u32(x, 16) >= 72:
            sid = u32(x, u16(x, 20) + 52)
            if sid and sid not in ids: problems.append("record %d: security id %d not in $SII" % (n, sid))
    vol = v.attr(recs[3], 0x70, "")[0]
    if u16(vol, u16(vol, 20) + 10) & 1: problems.append("$Volume: dirty flag set")


SDS_BLOCK = 0x40000


def sd_hash(d):
    """The $SDH hash of a descriptor (layout.h: rotate left 3, add each le32)."""
    h = 0
    for i in range(0, len(d) - len(d) % 4, 4):
        h = (u32(d, i) + ((h << 3) | (h >> 29))) & 0xffffffff
    return h


def _view_index(v, found, name, keylen, rule, problems, owner="$Secure", take=20):
    """[(key, data)] of view index `name` of `owner` ($Secure, or
    fx-ntfsbeta $ObjId and $Reparse) in key order, with the B-tree checks of
    the $I30 walk; data is the first `take` bytes of each entry's data."""
    parts = [(q, b) for m, q, b in found if v.name(q, b) == name]
    roots = [q[b:b + u32(q, b + 4)] for q, b in parts if u32(q, b) == 0x90]
    if len(roots) != 1: raise Broken("%s: %d roots" % (name, len(roots)))
    root = roots[0]; rv = root[u16(root, 20):u16(root, 20) + u32(root, 16)]
    if u32(rv, 0) != 0 or u32(rv, 4) != rule: raise Broken("%s: root type %#x rule %#x" % (name, u32(rv, 0), u32(rv, 4)))
    allocs = sorted([q[b:b + u32(q, b + 4)] for q, b in parts if u32(q, b) == 0xa0], key=lambda x: u64(x, 16))
    bmps = sorted([q[b:b + u32(q, b + 4)] for q, b in parts if u32(q, b) == 0xb0], key=lambda x: u64(x, 16) if x[8] else 0)
    alloc = bits = None
    if allocs:
        runs = []
        for x in allocs: runs += mapping(x)
        alloc = v.read(runs, u64(allocs[0], 48))
    if bmps:
        if not bmps[0][8]: bits = v.value(bmps[0])
        else:
            runs = []
            for x in bmps: runs += mapping(x)
            bits = v.read(runs, u64(bmps[0], 48))
    if (alloc is None) != (bits is None): raise Broken("%s: allocation without bitmap or reverse" % name)
    block = u32(rv, 8); unit = 512 if block < v.cluster else v.cluster
    out, reach, depths = [], set(), set()

    def node(h, size, depth, where):
        pos, end = u32(h, 0), u32(h, 4)
        if pos < 16 or end > size or end > u32(h, 8) or pos > end: raise Broken("%s %s: index header" % (name, where))
        while True:
            e = h[pos:]; ln, kl, fl = u16(e, 8), u16(e, 10), u16(e, 12)
            if ln < 16 or pos + ln > end or ln % 8: raise Broken("%s %s: entry length" % (name, where))
            if fl & 1:
                c = u64(e, ln - 8)
                if alloc is None or c * unit % block or c * unit + block > len(alloc): raise Broken("%s %s: subnode %d" % (name, where, c))
                k = c * unit // block
                if k in reach: raise Broken("%s: block %d reached twice" % (name, k))
                reach.add(k)
                b = unfix(alloc[c * unit:c * unit + block], b"INDX")
                if u64(b, 16) != c: problems.append("%s %s: block %d VCN field %d" % (owner, name, c, u64(b, 16)))
                node(b[24:], block - 24, depth + 1, "block %d" % c)
            if fl & 2:
                if pos + ln != end: problems.append("%s %s %s: END not last" % (owner, name, where))
                if not fl & 1: depths.add(depth)
                return
            if (u32(h, 12) & 1) != (fl & 1): problems.append("%s %s %s: node flag" % (owner, name, where))
            doff, dlen = u16(e, 0), u16(e, 2)
            if kl != keylen or doff < 16 + kl or dlen < take or doff + dlen > ln - (8 if fl & 1 else 0):
                raise Broken("%s %s: entry layout" % (name, where))
            out.append((bytes(e[16:16 + kl]), bytes(e[doff:doff + take])))
            if not fl & 1: depths.add(depth)
            pos += ln

    node(rv[16:], len(rv) - 16, 0, "root")
    if len(depths) > 1: problems.append("%s %s: leaves at depths %s" % (owner, name, sorted(depths)))
    if bits is not None:
        blocks = len(alloc) // block
        for k in range(len(bits) * 8):
            bit = bits[k >> 3] >> (k & 7) & 1
            if k >= blocks:
                if bit: problems.append("%s %s: bitmap bit %d past the allocation" % (owner, name, k))
            elif bool(bit) != (k in reach): problems.append("%s %s: block %d bit %d reached %d" % (owner, name, k, bit, k in reach))
    keys = [struct.unpack("<%dI" % (keylen // 4), k) for k, d in out]
    if any(keys[i - 1] >= keys[i] for i in range(1, len(keys))): problems.append("%s %s: keys out of order" % (owner, name))
    return out


def _extend_child(files, name):
    """The record number of $Extend\\name (record 11's child), None if absent."""
    for n, found in files.items():
        for m, q, b in found:
            if u32(q, b) != 0x30: continue
            fn = q[b + u16(q, b + 20):b + u16(q, b + 20) + u32(q, b + 16)]
            if u64(fn, 0) & MASK == 11 and bytes(fn[66:66 + fn[64] * 2]).decode("utf-16le", "replace") == name:
                return n
    return None


def _check_extend(v, recs, files, problems):
    """$Extend\\$ObjId:$O and $Extend\\$Reparse:$R against the files (module
    docstring, 4). Keys: ntfs-3g layout.h OBJECT_ID_INDEX_KEY (the GUID, data
    OBJECT_ID_INDEX_DATA: the file reference first) and REPARSE_INDEX_KEY
    (le32 tag, then the file reference with its sequence number)."""
    for fname, iname, keylen, take, kind in (("$ObjId", "$O", 16, 8, 0x40), ("$Reparse", "$R", 12, 0, 0xc0)):
        want = {}
        for m, found in files.items():
            for q, b in [(q, b) for x, q, b in found if u32(q, b) == kind]:
                val = v.value(q[b:b + u32(q, b + 4)]); ref = m | u16(recs[m], 16) << 48
                if len(val) < (16 if kind == 0x40 else 8):
                    problems.append("record %d: %#x value of %d bytes" % (m, kind, len(val))); continue
                key = bytes(val[:16]) if kind == 0x40 else struct.pack("<IQ", u32(val, 0), ref)
                if key in want: problems.append("%s: record %d repeats the key of record %d" % (fname, m, want[key] & MASK))
                want[key] = ref
        n = _extend_child(files, fname)
        if n is None:
            if want: problems.append("$Extend: no %s for %d files" % (fname, len(want)))
            continue
        got = {}
        for key, data in _view_index(v, files[n], iname, keylen, 0x13, problems, owner=fname, take=take):
            ref = u64(data, 0) if kind == 0x40 else u64(key, 4)
            target = recs.get(ref & MASK)
            if target is None or u16(target, 16) != ref >> 48 or u64(target, 32):
                problems.append("%s %s: entry names record %d not in use (seq %d) (leak)" % (fname, iname, ref & MASK, ref >> 48))
                continue
            if want.get(key) != ref:
                problems.append("%s %s: entry for record %d without that key" % (fname, iname, ref & MASK)); continue
            got[key] = ref
        for key, ref in want.items():
            if key not in got: problems.append("%s %s: record %d not indexed" % (fname, iname, ref & MASK))


def _check_secure(v, found, problems):
    """The ids of $SII, after checking $SII, $SDH and $SDS (module docstring)."""
    sds_parts = sorted([q[b:b + u32(q, b + 4)] for m, q, b in found if u32(q, b) == 0x80 and v.name(q, b) == "$SDS"],
                       key=lambda x: u64(x, 16))
    if not sds_parts or not sds_parts[0][8]: raise Broken("no non-resident $SDS")
    runs = []
    for x in sds_parts: runs += mapping(x)
    size, init = u64(sds_parts[0], 48), u64(sds_parts[0], 56)
    sds = v.read(runs, size)
    if init < size: sds = sds[:init] + bytes(size - init)
    sii = _view_index(v, found, "$SII", 4, 0x10, problems)
    sdh = _view_index(v, found, "$SDH", 8, 0x12, problems)
    by_id = {}
    for key, data in sii:
        sid = u32(key, 0); h, did, off, ln = struct.unpack("<IIQI", data)
        if did != sid: problems.append("$Secure $SII: key %#x names id %#x" % (sid, did)); continue
        if ln < 40 or off % 16 or off & SDS_BLOCK or (off + ln - 1) & SDS_BLOCK or off + SDS_BLOCK + ln > size:
            problems.append("$Secure $SII %#x: $SDS entry at %#x length %d (size %#x)" % (sid, off, ln, size)); continue
        first, mirror = sds[off:off + ln], sds[off + SDS_BLOCK:off + SDS_BLOCK + ln]
        if bytes(first[:20]) != data: problems.append("$Secure $SII %#x: $SDS header differs" % sid)
        if first != mirror: problems.append("$Secure $SII %#x: $SDS mirror copy differs" % sid)
        if sd_hash(first[20:]) != h: problems.append("$Secure $SII %#x: descriptor hash %#x, entry %#x" % (sid, sd_hash(first[20:]), h))
        by_id[sid] = data
    in_sdh = set()
    for key, data in sdh:
        kh, kid = struct.unpack("<II", key); h, did = struct.unpack_from("<II", data)
        if (kh, kid) != (h, did): problems.append("$Secure $SDH: key %#x/%#x names %#x/%#x" % (kh, kid, h, did)); continue
        if kid not in by_id: problems.append("$Secure $SDH: id %#x not in $SII" % kid); continue
        if by_id[kid] != data: problems.append("$Secure $SDH %#x: data differs from $SII" % kid)
        in_sdh.add(kid)
    for sid in sorted(set(by_id) - in_sdh):
        problems.append("$Secure $SII %#x: no $SDH entry, an unused descriptor (leak)" % sid)
    return set(by_id)

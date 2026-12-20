"""fx-ntfslog: writer of unclean NTFS volumes, the fixtures of the $LogFile
replay host tests (src/kernel/fs/ntfs_fslog.c, a port of Linux v6.12
fs/ntfs3/fslog.c).

A sequence of volume states S0..Sn (images the CiukiOS write engine made
with tests/host/fs/ntfs_rw_harness.c from an mkntfs volume) becomes a
sequence of NTFS transactions T1..Tn: the metadata differences between
S(k-1) and Sk are described by NTFS log records the way NTFS logs them
(write-ahead: every metadata page change has a log record holding its redo
and undo data), and an LFS $LogFile is written for them after a checkpoint
taken at S0. A crash image is then built from S0: the log holds a durable
prefix of the records, every metadata unit (file record, index block,
bitmap cluster, system data sectors) holds any version whose log records
are durable, user data (which NTFS does not log) is written when its
transaction commits. The replay must then produce the last committed
state.

The on-disk formats follow the reader in fs/ntfs3/fslog.c (Linux v6.12.123,
https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/fs/ntfs3/fslog.c?h=v6.12.123):
RESTART_HDR/RESTART_AREA/CLIENT_REC (is_rst_page_hdr_valid,
is_rst_area_valid, is_client_area_valid), RECORD_PAGE_HDR/LFS_RECORD_HDR
(read_log_page, next_log_lsn, final_log_off, read_log_rec_buf,
last_log_lsn), LOG_REC_HDR (check_log_rec), the restart tables
(init_rsttbl, check_rstbl), NTFS_RESTART (read_rst_area) and the actions of
do_action. Log version 1.1, 4 KiB log pages, single-page I/O, no tail
copies (pages 2 and 3 stay 0xFF), as Windows XP and ntfs3's log_create.
Known limit: nothing here was produced by Windows; the fixtures are what
ntfs3's reader and replay accept (see docs/validation/fx-ntfslog.md).

Nothing in this module imports the production code.
SPDX-License-Identifier: GPL-2.0-only
"""
import struct

MASK48 = (1 << 48) - 1

# NTFS_LOG_OPERATION (fs/ntfs3/fslog.c).
NOOP, INIT_FRS, DEALLOC_FRS = 0x00, 0x02, 0x03
ADD_ROOT_ENTRY, DELETE_ROOT_ENTRY = 0x0C, 0x0D
UPDATE_RESIDENT, UPDATE_NONRESIDENT = 0x07, 0x08
SET_BITS, CLEAR_BITS = 0x15, 0x16
COMMIT, FORGET = 0x1A, 0x1B
OPEN_NONRESIDENT, OPEN_ATTR_DUMP, NAMES_DUMP = 0x1C, 0x1D, 0x1E
DIRTY_PAGES_DUMP, TRANSACTION_DUMP = 0x1F, 0x20

CLIENT_RECORD, CLIENT_RESTART = 1, 2
RECORD_HEADER = 0x30            # LFS_RECORD_HDR
PAGE = 4096                     # log page (DefaultLogPageSize)
DATA_OFF = 0x40                 # ALIGN(0x28 + 2 * (PAGE / 512 + 1), 8)
FIRST_PAGE = 4 * PAGE           # log version 1.x
RA_OFF = 0x30                   # ALIGN(0x1E + 2 * (PAGE / 512 + 1), 8)
TABLE_HEADER = 0x18             # RESTART_TABLE
TRANSACTION_ENTRY = 0x28
NO_CLIENT = 0xFFFF
ALLOCATED = 0xFFFFFFFF


def u16(p, o): return struct.unpack_from("<H", p, o)[0]
def u32(p, o): return struct.unpack_from("<I", p, o)[0]
def u64(p, o): return struct.unpack_from("<Q", p, o)[0]
def align8(n): return (n + 7) & ~7


def unfix(raw, magic):
    """The logical form of a multi-sector record (fixups reverted), or None
    when its signature or update sequence does not hold."""
    p = bytearray(raw)
    if p[:4] != magic: return None
    fo, fn = u16(p, 4), u16(p, 6)
    if fo & 1 or fn != len(p) // 512 + 1 or fo + 2 * fn > 512: return None
    for i in range(1, fn):
        if p[i * 512 - 2:i * 512] != p[fo:fo + 2]: return None
        p[i * 512 - 2:i * 512] = p[fo + 2 * i:fo + 2 * i + 2]
    return p


def refix(p, usn):
    """Fixups applied to a logical record with update sequence number usn."""
    p = bytearray(p); fo, fn = u16(p, 4), u16(p, 6)
    struct.pack_into("<H", p, fo, usn)
    for i in range(1, fn):
        p[fo + 2 * i:fo + 2 * i + 2] = p[i * 512 - 2:i * 512]
        p[i * 512 - 2:i * 512] = p[fo:fo + 2]
    return p


def masked(p):
    """A logical record or index block without the fields every write
    changes: the LSN and the update sequence array."""
    if p is None: return None
    q = bytearray(p); q[8:16] = bytes(8)
    fo, fn = u16(q, 4), u16(q, 6)
    q[fo:fo + 2 * fn] = bytes(2 * fn)
    return bytes(q)


def canon(p):
    """masked() of a file record without the bytes past its used size."""
    if p is None: return None
    q = bytearray(masked(p)); used = min(u32(q, 24), len(q))
    q[used:] = bytes(len(q) - used)
    return bytes(q)


def in_use(p):
    return p is not None and bool(u16(p, 22) & 1)


def runs(p, a):
    """(vcn, lcn or None, length) of a non-resident attribute segment."""
    pos = a + u16(p, a + 32); lcn = 0; vcn = u64(p, a + 16); out = []
    while p[pos]:
        ln, dn = p[pos] & 15, p[pos] >> 4; pos += 1
        length = int.from_bytes(p[pos:pos + ln], "little"); pos += ln
        if dn:
            lcn += int.from_bytes(p[pos:pos + dn], "little", signed=True); phys = lcn
        else: phys = None
        pos += dn; out.append((vcn, phys, length)); vcn += length
    return out


def attributes(p):
    """(offset, type, name, non_resident) of each attribute of a record."""
    off = u16(p, 20); out = []
    while off + 8 <= len(p) and u32(p, off) != 0xFFFFFFFF:
        length = u32(p, off + 4)
        if length < 24 or length % 8 or off + length > len(p): raise ValueError("attribute envelope")
        name = p[off + u16(p, off + 10):off + u16(p, off + 10) + 2 * p[off + 9]].decode("utf-16le")
        out.append((off, u32(p, off), name, bool(p[off + 8])))
        off += length
    return out


class Volume:
    """The layout facts of a volume image held in memory."""

    def __init__(self, data):
        self.d = bytearray(data); b = self.d
        self.sector = u16(b, 11); self.cluster = self.sector * b[13]
        self.cluster_bits = self.cluster.bit_length() - 1
        assert self.sector == 512, "fixtures use 512-byte sectors"
        self.mft_lcn, self.mirr_lcn = u64(b, 48), u64(b, 56)
        self.record_size = 1 << (256 - b[64]) if b[64] > 127 else b[64] * self.cluster
        p = unfix(b[self.mft_lcn * self.cluster:self.mft_lcn * self.cluster + self.record_size], b"FILE")
        assert p is not None
        a = next(o for o, t, n, nr in attributes(p) if t == 0x80 and not n)
        assert not any(t == 0x20 for _, t, _, _ in attributes(p)), "fixtures keep $MFT in one record"
        self.mft_runs = runs(p, a)
        self.records = u64(p, a + 48) // self.record_size
        self._attrs = None
        m = self.attrs().get((1, 0x80, ""))
        self.mirror_records = m["size"] // self.record_size if m else 4

    def physical(self, mapping, vbo, length):
        """Physical (offset, length) segments of a byte range of an attribute."""
        out = []
        while length:
            for vcn, lcn, n in mapping:
                lo, hi = vcn * self.cluster, (vcn + n) * self.cluster
                if lo <= vbo < hi:
                    assert lcn is not None
                    take = min(length, hi - vbo)
                    out.append((lcn * self.cluster + vbo - lo, take)); vbo += take; length -= take
                    break
            else:
                raise ValueError("range not mapped")
        return out

    def read(self, segments):
        return b"".join(bytes(self.d[o:o + n]) for o, n in segments)

    def record_segments(self, n):
        return self.physical(self.mft_runs, n * self.record_size, self.record_size)

    def record(self, n):
        """Logical record n, or None when it is not a valid FILE record."""
        if n >= self.records: return None
        return unfix(self.read(self.record_segments(n)), b"FILE")

    def attrs(self):
        """{(base record, type, name): attribute facts}: mapping of every
        non-resident attribute (all extents) and the index sizes."""
        if self._attrs is not None: return self._attrs
        out = {}
        for n in range(self.records):
            p = self.record(n)
            if p is None or not u16(p, 22) & 1: continue
            base = u64(p, 32) & MASK48 or n
            for a, t, name, nr in attributes(p):
                key = (base, t, name)
                e = out.setdefault(key, {"runs": [], "bpi": 0, "seq": None, "size": 0})
                if base == n: e["seq"] = u16(p, 16)
                if nr:
                    e["runs"] += runs(p, a)
                    if u64(p, a + 16) == 0: e["size"] = u64(p, a + 48)
                elif t == 0x90:
                    out.setdefault((base, 0xA0, name), {"runs": [], "bpi": 0, "seq": None, "size": 0})
                    out[(base, 0xA0, name)]["bpi"] = u32(p, a + u16(p, a + 20) + 8)
        for e in out.values(): e["runs"].sort()
        for (base, t, name), e in out.items():
            if e["seq"] is None and (base, 0x10, "") in out: e["seq"] = out[(base, 0x10, "")]["seq"]
        self._attrs = out
        return out

    def owners(self):
        """{lcn: (key, vcn)} of every cluster a non-resident attribute holds."""
        own = {}
        for key, e in self.attrs().items():
            for vcn, lcn, n in e["runs"]:
                if lcn is None: continue
                for k in range(n): own[lcn + k] = (key, vcn + k)
        return own

    def bitmap_bit(self, lcn):
        """Whether $Bitmap marks the cluster in use."""
        e = self.attrs()[(6, 0x80, "")]
        (o, _), = self.physical(e["runs"], lcn // 8, 1)
        return self.d[o] >> (lcn % 8) & 1


class Op:
    """One NTFS log record of a transaction: a LOG_REC_HDR action with its
    redo and undo data, and the disk unit it updates."""

    def __init__(self, redo_op, undo_op, redo=b"", undo=b"", key=None, vcn=0, cluster_off=0,
                 record_off=0, attr_off=0, lcns=(), unit=None, kind="raw"):
        self.redo_op, self.undo_op, self.redo, self.undo = redo_op, undo_op, bytes(redo), bytes(undo)
        self.key, self.vcn, self.cluster_off = key, vcn, cluster_off
        self.record_off, self.attr_off, self.lcns = record_off, attr_off, list(lcns)
        self.unit, self.kind = unit, kind      # unit: tuple of physical segments

    def client_data(self, target_attr):
        lcns = self.lcns
        head = 0x20 + 8 * max(1, len(lcns))
        redo_off = head; undo_off = align8(redo_off + len(self.redo))
        end = align8(undo_off + len(self.undo))
        out = bytearray(end)
        struct.pack_into("<HHHHHHHHHHHHQ", out, 0, self.redo_op, self.undo_op, redo_off, len(self.redo),
                         undo_off, len(self.undo), target_attr if self.key is not None else 0, len(lcns),
                         self.record_off, self.attr_off, self.cluster_off, 0, self.vcn)
        for i, lcn in enumerate(lcns): struct.pack_into("<Q", out, 0x20 + 8 * i, lcn)
        out[redo_off:redo_off + len(self.redo)] = self.redo
        out[undo_off:undo_off + len(self.undo)] = self.undo
        return bytes(out)


def _units_differ(P, N, segments):
    return P.read(segments) != N.read(segments)


def transaction_ops(P, N, fine=False, logical=False):
    """The log records of the metadata changes from P to N, and the user
    data writes NTFS does not log: (ops, data) where data is a list of
    (physical offset, new bytes, cluster free in P). fine: in-place
    resident value changes as UpdateResidentValue; logical: also an entry
    added to or deleted from an index root as AddIndexEntryRoot /
    DeleteIndexEntryRoot, and a new record's undo as
    DeallocateFileRecordSegment (undo actions that are not idempotent)."""
    ops, data = [], []
    pa, na = P.attrs(), N.attrs()
    mft = (0, 0x80, "")
    # 1. File records (InitializeFileRecordSegment with the whole record,
    #    as NTFS logs a new record; fine mode: in-place resident updates).
    for n in range(max(P.records, N.records)):
        seg = N.record_segments(n) if n < N.records else P.record_segments(n)
        if not _units_differ(P, N, seg): continue
        old, new = P.record(n), N.record(n)
        if new is None or canon(old) == canon(new): continue
        vbo = n * N.record_size
        vcn = vbo >> N.cluster_bits
        lcns = [lcn for lcn in _lcns(N, N.mft_runs, vcn, max(1, N.record_size >> N.cluster_bits))]
        base = dict(key=mft, vcn=vcn, cluster_off=(vbo - (vcn << N.cluster_bits)) >> 9, lcns=lcns,
                    unit=tuple(seg), kind="record")
        span = _resident_span(old, new) if fine and old is not None else None
        logical_ops = _root_entry_ops(old, new, base) if logical and in_use(old) and in_use(new) else None
        if logical_ops:
            ops += logical_ops
        elif logical and old is not None and not in_use(old) and in_use(new):
            ops.append(Op(INIT_FRS, DEALLOC_FRS, new, b"", **base))
        elif span:
            a, lo, hi = span
            ops.append(Op(UPDATE_RESIDENT, UPDATE_RESIDENT, new[lo:hi], old[lo:hi], record_off=a,
                          attr_off=lo - a, **base))
        elif old is not None and _deallocated(old, new):
            ops.append(Op(DEALLOC_FRS, INIT_FRS, b"", old, **base))
        else:
            ops.append(Op(INIT_FRS, INIT_FRS if old is not None else NOOP, new, old or b"", **base))
    # 2. Clusters of non-resident attributes.
    po, no = P.owners(), N.owners()
    total = len(N.d) // N.cluster
    seen_blocks = set()
    for c in range(total):
        lo = c * N.cluster
        if P.d[lo:lo + N.cluster] == N.d[lo:lo + N.cluster]: continue
        owner = no.get(c) or po.get(c)
        if owner is None:
            data.append((lo, bytes(N.d[lo:lo + N.cluster]), not P.bitmap_bit(c))); continue
        key, vcn = owner
        rno, t, name = key
        e = na.get(key) or pa[key]
        if key == mft or rno in (1, 2): continue          # records above; mirror; log
        if t == 0xB0 or key == (6, 0x80, ""):
            ops += _bitmap_ops(P, N, key, vcn, c)
        elif t == 0xA0:
            bpi = e["bpi"] or (pa.get(key) or {}).get("bpi") or 4096
            first = (vcn * N.cluster) // bpi * bpi
            for vbo in range(first, (vcn + 1) * N.cluster, bpi):
                if (key, vbo) in seen_blocks: continue
                seen_blocks.add((key, vbo))
                ops += _index_ops(P, N, key, e, vbo, bpi)
        elif t == 0x80 and rno >= 16:
            data.append((lo, bytes(N.d[lo:lo + N.cluster]), not P.bitmap_bit(c)))
        else:
            ops += _raw_ops(P, N, key, vcn, c)
    return ops, data


def _lcns(V, mapping, vcn, count):
    out = []
    for k in range(count):
        (o, _), = V.physical(mapping, (vcn + k) * V.cluster, 1)
        out.append(o // V.cluster)
    return out


def _deallocated(old, new):
    """new is old with the in-use flag cleared and the sequence advanced:
    the redo of DeallocateFileRecordSegment."""
    if not u16(old, 22) & 1 or u16(new, 22) & 1: return False
    q = bytearray(old); struct.pack_into("<H", q, 22, u16(old, 22) & ~1)
    struct.pack_into("<H", q, 16, (u16(old, 16) + 1) & 0xFFFF)
    return masked(q) == masked(new)


def _resident_span(old, new):
    """(attribute offset, first, end) when old and new differ only inside one
    resident attribute value of an unchanged layout, else None."""
    mo, mn = canon(old), canon(new)
    if u32(old, 24) != u32(new, 24) or u16(old, 20) != u16(new, 20): return None
    try: la, lb = attributes(old), attributes(new)
    except ValueError: return None
    if [(a, t, nm, nr) for a, t, nm, nr in la] != [(a, t, nm, nr) for a, t, nm, nr in lb]: return None
    diff = [i for i in range(len(mo)) if mo[i] != mn[i]]
    if not diff: return None
    lo, hi = diff[0], diff[-1] + 1
    for a, t, nm, nr in la:
        if nr or u32(old, a + 4) != u32(new, a + 4): continue
        vo, vl = u16(old, a + 20), u32(old, a + 16)
        if a + vo <= lo and hi <= a + vo + vl: return a, lo, hi
    return None


def _root_entries(p, a):
    """(offset, bytes) of the entries of the index root at attribute a."""
    hdr = a + u16(p, a + 20) + 16; e = hdr + u32(p, hdr); end = hdr + u32(p, hdr + 4); out = []
    while e + 16 <= end:
        size = u16(p, e + 8)
        if size < 16: return None
        out.append((e, bytes(p[e:e + size])))
        if u16(p, e + 12) & 2: return out
        e += size
    return None


def _root_add(p, a, ao, entry):
    """do_action AddIndexEntryRoot on a copy of record p."""
    q = bytearray(p); esize = len(entry); asize = u32(q, a + 4); used = u32(q, 24)
    if used + esize > len(q): return None
    q[a + asize + esize:used + esize] = q[a + asize:used]          # change_attr_size
    struct.pack_into("<I", q, 24, used + esize); struct.pack_into("<I", q, a + 4, asize + esize)
    hdr = a + u16(q, a + 20) + 16; hused = u32(q, hdr + 4); e1 = a + ao
    q[e1 + esize:hdr + hused + esize] = q[e1:hdr + hused]; q[e1:e1 + esize] = entry
    struct.pack_into("<I", q, a + 16, u32(q, a + 16) + esize)
    struct.pack_into("<I", q, hdr + 4, hused + esize); struct.pack_into("<I", q, hdr + 8, u32(q, hdr + 8) + esize)
    return q


def _root_delete(p, a, ao):
    """do_action DeleteIndexEntryRoot on a copy of record p."""
    q = bytearray(p); hdr = a + u16(q, a + 20) + 16; hused = u32(q, hdr + 4); e1 = a + ao; esize = u16(q, e1 + 8)
    q[e1:hdr + hused - esize] = q[e1 + esize:hdr + hused]
    struct.pack_into("<I", q, a + 16, u32(q, a + 16) - esize)
    struct.pack_into("<I", q, hdr + 4, hused - esize); struct.pack_into("<I", q, hdr + 8, u32(q, hdr + 8) - esize)
    asize = u32(q, a + 4); used = u32(q, 24)
    q[a + asize - esize:used - esize] = q[a + asize:used]          # change_attr_size
    struct.pack_into("<I", q, 24, used - esize); struct.pack_into("<I", q, a + 4, asize - esize)
    return q


def _root_entry_ops(old, new, base):
    """One entry added to or deleted from the $I30 index root (then the rest
    as one UpdateResidentValue), or None."""
    try: la, lb = attributes(old), attributes(new)
    except ValueError: return None
    ra = [a for a, t, nm, nr in la if t == 0x90 and nm == "$I30"]
    rb = [a for a, t, nm, nr in lb if t == 0x90 and nm == "$I30"]
    if len(ra) != 1 or ra != rb: return None
    a = ra[0]; eo, en = _root_entries(old, a), _root_entries(new, a)
    if eo is None or en is None or abs(len(eo) - len(en)) != 1: return None
    bo, bn = [b for _, b in eo], [b for _, b in en]
    if len(bn) > len(bo):
        i = next((k for k in range(len(bo)) if bo[k] != bn[k]), len(bo) - 1)
        if bn[:i] + bn[i + 1:] != bo: return None
        ao = eo[i][0] - a
        mid = _root_add(old, a, ao, bn[i])
        first = Op(ADD_ROOT_ENTRY, DELETE_ROOT_ENTRY, bn[i], b"", record_off=a, attr_off=ao, **base)
    else:
        i = next((k for k in range(len(bn)) if bo[k] != bn[k]), len(bn) - 1)
        if bo[:i] + bo[i + 1:] != bn: return None
        ao = eo[i][0] - a
        mid = _root_delete(old, a, ao)
        first = Op(DELETE_ROOT_ENTRY, ADD_ROOT_ENTRY, b"", bo[i], record_off=a, attr_off=ao, **base)
    if mid is None: return None
    if canon(mid) == canon(new): return [first]
    span = _resident_span(mid, new)
    if not span: return None
    sa, lo, hi = span
    return [first, Op(UPDATE_RESIDENT, UPDATE_RESIDENT, new[lo:hi], mid[lo:hi], record_off=sa, attr_off=lo - sa,
                      **base)]


def _bitmap_ops(P, N, key, vcn, c):
    """Set/ClearBitsInNonresidentBitMap ranges of one bitmap cluster."""
    lo = c * N.cluster; old, new = P.d[lo:lo + N.cluster], N.d[lo:lo + N.cluster]
    ops = []; bit = 0; nbits = N.cluster * 8
    while bit < nbits:
        o = old[bit >> 3] >> (bit & 7) & 1; n = new[bit >> 3] >> (bit & 7) & 1
        if o == n: bit += 1; continue
        start = bit
        while bit < nbits and (old[bit >> 3] >> (bit & 7) & 1) == o and (new[bit >> 3] >> (bit & 7) & 1) == n:
            bit += 1
        rng = struct.pack("<II", start, bit - start)
        ops.append(Op(SET_BITS if n else CLEAR_BITS, CLEAR_BITS if n else SET_BITS, rng, rng, key=key, vcn=vcn,
                      lcns=[c], unit=((lo, N.cluster),), kind="raw"))
    return ops


def _index_ops(P, N, key, e, vbo, bpi):
    """UpdateNonresidentValue with a whole index block (logical form)."""
    mapping = e["runs"] if key in N.attrs() else P.attrs()[key]["runs"]
    try: seg = N.physical(mapping, vbo, bpi)
    except ValueError: return []
    if not _units_differ(P, N, seg): return []
    old, new = unfix(P.read(seg), b"INDX"), unfix(N.read(seg), b"INDX")
    if new is not None and masked(old) == masked(new): return []
    vcn = vbo >> N.cluster_bits
    count = max(1, bpi >> N.cluster_bits)
    return [Op(UPDATE_NONRESIDENT, UPDATE_NONRESIDENT, new if new is not None else N.read(seg),
               old if old is not None else P.read(seg), key=key, vcn=vcn,
               cluster_off=(vbo - (vcn << N.cluster_bits)) >> 9, lcns=_lcns(N, mapping, vcn, count),
               unit=tuple(seg), kind="index")]


def _raw_ops(P, N, key, vcn, c):
    """UpdateNonresidentValue of the changed sectors of one cluster."""
    lo = c * N.cluster; ops = []; s = 0; n = N.cluster // 512
    while s < n:
        a = lo + s * 512
        if P.d[a:a + 512] == N.d[a:a + 512]: s += 1; continue
        first = s
        while s < n and P.d[lo + s * 512:lo + s * 512 + 512] != N.d[lo + s * 512:lo + s * 512 + 512]: s += 1
        a, b = lo + first * 512, lo + s * 512
        ops.append(Op(UPDATE_NONRESIDENT, UPDATE_NONRESIDENT, N.d[a:b], P.d[a:b], key=key, vcn=vcn,
                      cluster_off=first, lcns=[c], unit=((a, b - a),), kind="raw"))
    return ops


class Log:
    """An LFS log (version 1.1, 4 KiB pages, single-page I/O) of client
    records, laid out the way fs/ntfs3/fslog.c reads it."""

    def __init__(self, size, seq=1):
        self.l_size = size & ~(PAGE - 1)
        self.seq_bits = 67 - self.l_size.bit_length()
        self.data_bits = 64 - self.seq_bits
        self.seq = seq
        self.records = []           # (lsn, vbo, bytes with header)
        self.vbo = FIRST_PAGE + DATA_OFF

    def lsn(self, vbo): return (vbo >> 3) + (self.seq << self.data_bits)

    def append(self, record_type, transact_id, data, prev=0, undo_next=0, flags_extra=0):
        assert len(data) % 8 == 0
        total = RECORD_HEADER + len(data)
        if PAGE - (self.vbo % PAGE) < RECORD_HEADER:
            self.vbo = self.vbo - self.vbo % PAGE + PAGE + DATA_OFF
        assert self.vbo + total + PAGE < self.l_size, "fixture log too small"
        vbo = self.vbo; lsn = self.lsn(vbo)
        multi = (vbo % PAGE) + total > PAGE
        head = struct.pack("<QQQIHHIIH6x", lsn, prev, undo_next, len(data), 1, 0, record_type, transact_id,
                           1 if multi else 0)
        self.records.append((lsn, vbo, head + bytes(data)))
        end = self._end(vbo, total)          # offset after the last byte
        # The next record: after this one on its last page, or on the next
        # page when no header fits (next_log_lsn, final_log_off).
        nxt = align8(end)
        if PAGE - (nxt % PAGE) < RECORD_HEADER or nxt % PAGE == 0:
            nxt = (end - 1) - (end - 1) % PAGE + PAGE + DATA_OFF
        self.vbo = nxt
        return lsn

    def _end(self, vbo, total):
        room = PAGE - vbo % PAGE
        if total <= room: return vbo + total
        total -= room; page = vbo - vbo % PAGE
        while True:
            page += PAGE
            if total <= PAGE - DATA_OFF: return page + DATA_OFF + total
            total -= PAGE - DATA_OFF

    def pages(self, count=None):
        """{page offset: page bytes} of the log holding its first count
        records (all by default)."""
        recs = self.records if count is None else self.records[:count]
        content = {}       # page -> bytearray
        touch = {}         # page -> max lsn with bytes on the page
        ends = {}          # page -> lsn of the last record ending on it
        used = {}          # page -> end of the bytes written on it
        for lsn, vbo, raw in recs:
            pos = 0; at = vbo
            while pos < len(raw):
                page = at - at % PAGE
                buf = content.setdefault(page, bytearray(b"\xff" * PAGE))
                take = min(len(raw) - pos, PAGE - at % PAGE)
                buf[at % PAGE:at % PAGE + take] = raw[pos:pos + take]
                touch[page] = max(touch.get(page, 0), lsn)
                used[page] = align8(at % PAGE + take)
                pos += take
                if pos == len(raw): ends[page] = lsn
                at = page + PAGE + DATA_OFF
        out = {}
        for page, buf in content.items():
            head = bytearray(DATA_OFF)
            struct.pack_into("<4sHHQIHH", head, 0, b"RCRD", 0x28, PAGE // 512 + 1, touch[page],
                             1 if page in ends else 0, 1, 1)
            struct.pack_into("<HxxxxxxQ", head, 0x18, used[page], ends.get(page, 0))
            buf[:DATA_OFF] = head
            out[page] = bytes(refix(buf, 1 + (touch[page] & 0x7FFF)))
        return out

    def restart_page(self, current_lsn, last_len, client_oldest, restart_lsn, flags=1, open_count=1,
                     offset=0, clean=False):
        p = bytearray(PAGE)
        struct.pack_into("<4sHHQIIHHH", p, 0, b"RSTR", 0x1E, PAGE // 512 + 1, 0, PAGE, PAGE, RA_OFF, 1, 1)
        ra = RA_OFF
        struct.pack_into("<QHHHHIHHQIHHI", p, ra, current_lsn, 1, NO_CLIENT, NO_CLIENT if clean else 0,
                         flags | (2 if clean else 0), self.seq_bits, 0x40 + 0x60, 0x40, self.l_size, last_len,
                         RECORD_HEADER, DATA_OFF, open_count)
        cr = ra + 0x40
        struct.pack_into("<QQHHH6xI", p, cr, client_oldest, restart_lsn, NO_CLIENT, NO_CLIENT, 1, 8)
        p[cr + 0x20:cr + 0x28] = "NTFS".encode("utf-16le")
        return bytes(refix(p, 1))


def restart_table(entry_size, used, entries):
    """A RESTART_TABLE of used slots; entries maps slot -> entry bytes
    (without the leading next field, which marks them allocated); free
    slots are chained in order (init_rsttbl, free_rsttbl_idx)."""
    t = bytearray(TABLE_HEADER + entry_size * used)
    free = [s for s in range(used) if s not in entries]
    struct.pack_into("<HHH6xIII", t, 0, entry_size, used, len(entries), 0xFFFFFFFF,
                     TABLE_HEADER + free[0] * entry_size if free else 0,
                     TABLE_HEADER + free[-1] * entry_size if free else 0)
    for s, body in entries.items():
        o = TABLE_HEADER + s * entry_size
        struct.pack_into("<I", t, o, ALLOCATED); t[o + 4:o + 4 + len(body)] = body
    for i, s in enumerate(free):
        nxt = TABLE_HEADER + free[i + 1] * entry_size if i + 1 < len(free) else 0
        struct.pack_into("<I", t, TABLE_HEADER + s * entry_size, nxt)
    return bytes(t)


def open_attr_entry(major, key, seq, bpi, lsn=0):
    """OPEN_ATTR_ENRTY (version 1, 0x28 bytes) or OPEN_ATTR_ENRTY_32
    (version 0, 0x2C bytes), without the next field; dirty pages set."""
    rno, t, name = key; ref = rno | (seq or 0) << 48
    if major:
        return struct.pack("<IIBBBBQQQ", bpi, t, 1, 0, 0, 0, ref, lsn, 0)
    return struct.pack("<IQQBB2xIB3xII", 0, ref, lsn, 1, 0, t, 0, 0, bpi)


class Scenario:
    """A checkpoint at S0 followed by the transactions of S0..Sn."""

    def __init__(self, states, log_size, major=1, fine=False, forget=(), checkpoint_start=False,
                 opened_late=True, logical=False):
        self.states = [Volume(s) for s in states]
        self.major = major; self.entry = 0x28 if major else 0x2C
        self.log = Log(log_size)
        self.tx = []            # per transaction: dict(ops=[(Op, lsn)], commit=lsn, data=[...])
        self.keys = {}          # attribute key -> open attribute table slot
        S0 = self.states[0]
        plans = [transaction_ops(self.states[k - 1], self.states[k], fine, logical) for k in range(1, len(self.states))]
        # Attributes in the checkpoint's open attribute table: the system
        # ones; the others are opened by OpenNonresidentAttribute records
        # in the transaction that first needs them (opened_late).
        needed = []
        for ops, _ in plans:
            for op in ops:
                if op.key is not None and op.key not in needed: needed.append(op.key)
        early = [k for k in needed if not opened_late or k[0] < 16]
        self.slots = 2 + len(needed) + (len(needed) & 1)
        for i, key in enumerate(needed): self.keys[key] = i + 1     # slot 0 stays free
        dump = restart_table(self.entry, self.slots,
                             {self.keys[k]: self._entry(k, S0) for k in early})
        names = b"".join(struct.pack("<HH", self._target(k), 2 * len(k[2])) + k[2].encode("utf-16le")
                         for k in early if k[2]) + b"\0\0\0\0"
        dump_id = TABLE_HEADER + TRANSACTION_ENTRY * 63
        self.lsn_dump = self.log.append(CLIENT_RECORD, dump_id,
                                        Op(OPEN_ATTR_DUMP, NOOP, dump).client_data(0))
        # ATTR_NAME_ENTRY {open attribute offset, name bytes, name} up to a
        # zero entry, after the record header (check_attribute_names2).
        names_rec = Op(NAMES_DUMP, NOOP).client_data(0) + names
        names_rec += bytes(align8(len(names_rec)) - len(names_rec))
        self.lsn_names = self.log.append(CLIENT_RECORD, dump_id, names_rec)
        rst = struct.pack("<IIQQQQQIIII", major, 0, self.lsn_dump if checkpoint_start else 0, self.lsn_dump,
                          self.lsn_names, 0, 0, len(dump), len(names), 0, 0)
        self.lsn_restart = self.log.append(CLIENT_RESTART, 0, rst)
        opened = set(early)
        for k, (ops, data) in enumerate(plans):
            tid = TABLE_HEADER + TRANSACTION_ENTRY * k
            done = []; prev = 0
            for op in ops:
                if op.key is not None and op.key not in opened:
                    opened.add(op.key)
                    body = struct.pack("<I", ALLOCATED) + self._entry(op.key, self.states[k])
                    rec = Op(OPEN_NONRESIDENT, NOOP, body, op.key[2].encode("utf-16le"), key=op.key)
                    prev = self.log.append(CLIENT_RECORD, tid, rec.client_data(self._target(op.key)), prev, prev)
                lsn = self.log.append(CLIENT_RECORD, tid, op.client_data(self._target(op.key)), prev, prev)
                done.append((op, lsn)); prev = lsn
            commit = self.log.append(CLIENT_RECORD, tid, Op(COMMIT, NOOP).client_data(0), prev, prev)
            last = commit
            if k in forget:
                last = self.log.append(CLIENT_RECORD, tid, Op(FORGET, NOOP).client_data(0), commit, 0)
            self.tx.append({"ops": done, "commit": commit, "last": last, "data": data, "id": tid})
        logged = {o // S0.cluster for t in self.tx for op, _ in t["ops"] for o, n in op.unit
                  for o in range(o, o + n, 512)}
        written = {off // S0.cluster for t in self.tx for off, _, _ in t["data"]}
        # A cluster both logged and later reused for user data would need
        # DeleteDirtyClusters, which these fixtures do not write.
        assert not logged & written, "scenario reuses a logged cluster for data"

    def _target(self, key):
        return TABLE_HEADER + self.keys[key] * self.entry

    def _entry(self, key, V):
        a = V.attrs().get(key) or self.states[-1].attrs().get(key) or {}
        seq = a.get("seq")
        if seq is None:
            for S in self.states:
                seq = S.attrs().get(key, {}).get("seq")
                if seq is not None: break
        return open_attr_entry(self.major, key, seq, a.get("bpi", 0) if key[1] == 0xA0 else 0)

    def durable(self, count):
        """Index of the last transaction committed among the first count
        log records (-1: none), the highest durable LSN."""
        last = self.log.records[count - 1][0] if count else 0
        committed = -1
        for k, t in enumerate(self.tx):
            if t["commit"] <= last: committed = k
        return committed, last

    def crash(self, count, rng, flags=1, data_policy="committed", torn=False):
        """A crash image: the log's first count records durable (at least
        the checkpoint), every logged unit at a random version whose records
        are durable, user data of committed transactions written."""
        assert count >= 3
        S0 = self.states[0]; img = bytearray(S0.d)
        committed, last = self.durable(count)
        versions = {}        # unit -> [(lsn, bytes)]
        for k, t in enumerate(self.tx):
            Sk = self.states[k + 1]
            per = {}
            for op, lsn in t["ops"]: per[op.unit] = (max(lsn, per.get(op.unit, (0, ""))[0]), op.kind)
            for unit, (lsn, kind) in per.items():
                versions.setdefault(unit, []).append((lsn, _version(Sk, unit, lsn, kind)))
        for unit, vs in versions.items():
            eligible = [b for lsn, b in vs if lsn <= last]
            pick = rng.randrange(len(eligible) + 1)
            if pick: _write(img, unit, eligible[pick - 1])
        for k, t in enumerate(self.tx):
            for off, new, free in t["data"]:
                if k <= committed or (data_policy == "random" and k == committed + 1 and free and rng.random() < .5):
                    img[off:off + len(new)] = new
        # $MFTMirr holds the image's own first records (as after a flush).
        mirr = S0.mirr_lcn * S0.cluster
        img[mirr:mirr + S0.mirror_records * S0.record_size] = b"".join(
            bytes(img[o:o + n]) for r in range(S0.mirror_records) for o, n in S0.record_segments(r))
        self.write_log(img, count, flags=flags, torn=torn, rng=rng)
        return bytes(img), committed

    def write_log(self, img, count, flags=1, torn=False, rng=None):
        V = Volume(img)
        mapping = V.attrs()[(2, 0x80, "")]["runs"]
        size = V.attrs()[(2, 0x80, "")]["size"]
        for o, n in V.physical(mapping, 0, size): img[o:o + n] = b"\xff" * n
        rec = self.log.records
        current = rec[2][0]          # the restart area names the checkpoint
        page = self.log.restart_page(current, len(rec[2][2]) - RECORD_HEADER, self.lsn_dump, self.lsn_restart,
                                     flags=flags)
        for off in (0, PAGE): _put(V, img, mapping, off, page)
        pages = self.log.pages(count)
        for off, body in pages.items(): _put(V, img, mapping, off, body)
        if torn and count < len(rec):
            # The next page the log was writing: its first sectors new, the
            # rest still 0xFF (a torn write the update sequence exposes).
            later = self.log.pages(len(rec))
            fresh = [p for p in sorted(later) if p not in pages]
            if fresh:
                p = fresh[0]; cut = 512 * rng.randrange(1, PAGE // 512)
                _put(V, img, mapping, p, later[p][:cut] + b"\xff" * (PAGE - cut))


def _version(S, unit, lsn, kind):
    b = bytearray(S.read(unit))
    if kind in ("record", "index") and b[:4] in (b"FILE", b"INDX"): struct.pack_into("<Q", b, 8, lsn)
    return bytes(b)


def _write(img, unit, data):
    pos = 0
    for o, n in unit: img[o:o + n] = data[pos:pos + n]; pos += n


def _put(V, img, mapping, off, data):
    for o, n in V.physical(mapping, off, len(data)):
        img[o:o + n] = data[:n]; data = data[n:]


def volume_dirty(data):
    """Whether $Volume's $VOLUME_INFORMATION has the dirty flag (bit 0)."""
    V = Volume(data); p = V.record(3)
    a = next(a for a, t, _, nr in attributes(p) if t == 0x70 and not nr)
    return bool(u16(p, a + u16(p, a + 20) + 10) & 1)


def compare(result, expected, log_empty=True):
    """Differences between a replayed volume and the expected state, by
    meaning: file records in use and index blocks without LSNs, update
    sequences and bytes past the used size (a free record only free), every
    other cluster $Bitmap marks in use byte for byte, the $LogFile emptied
    (0xFF) unless log_empty is False, $MFTMirr equal to the volume's own
    records."""
    R, E = Volume(result), Volume(expected)
    out = []
    for n in range(E.records):
        r, e = R.record(n), E.record(n)
        if not in_use(e):
            if in_use(r): out.append("record %d in use" % n)
        elif canon(r) != canon(e): out.append("record %d differs" % n)
    ea = E.attrs(); own = E.owners()
    log = set(); mirr = set(); idx = {}
    for key, e in ea.items():
        for vcn, lcn, n in e["runs"]:
            if lcn is None: continue
            for k in range(n):
                if key == (2, 0x80, ""): log.add(lcn + k)
                elif key == (1, 0x80, ""): mirr.add(lcn + k)
    for c in range(len(E.d) // E.cluster):
        if not E.bitmap_bit(c): continue
        lo, hi = c * E.cluster, (c + 1) * E.cluster
        owner = own.get(c)
        if c in log:
            if log_empty and R.d[lo:hi] != b"\xff" * E.cluster: out.append("log cluster %d not emptied" % c)
            continue
        if owner and owner[0] == (0, 0x80, ""): continue
        if c in mirr: continue
        if owner and owner[0][1] == 0xA0:
            idx.setdefault(owner[0], set()).add(owner[1]); continue
        if R.d[lo:hi] != E.d[lo:hi]: out.append("cluster %d (%s) differs" % (c, owner))
    for key, vcns in idx.items():
        bpi = ea[key]["bpi"] or 4096
        for vbo in sorted({v * E.cluster // bpi * bpi for v in vcns}):
            seg = E.physical(ea[key]["runs"], vbo, bpi)
            a, b = unfix(R.read(seg), b"INDX"), unfix(E.read(seg), b"INDX")
            if b is None: continue
            if masked(a) != masked(b): out.append("index block %s @%d differs" % (key, vbo))
    mo = R.mirr_lcn * R.cluster
    for r in range(R.mirror_records):
        if R.d[mo + r * R.record_size:mo + (r + 1) * R.record_size] != R.read(R.record_segments(r)):
            out.append("$MFTMirr record %d differs from $MFT" % r)
    if R.d[:512] != E.d[:512]: out.append("boot sector differs")
    return out
